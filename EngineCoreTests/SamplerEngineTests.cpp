#include "TestFramework.hpp"

#include <cmath>
#include <algorithm>
#include <cstdio>
#include <string>
#include <unistd.h>
#include <vector>

#include "../EngineCore/EngineCore.hpp"

using namespace oxo::sampler;

namespace {

// Ramp sample: samples[i] == i (easy to assert read positions).
std::vector<float> MakeRamp(int length) {
    std::vector<float> data((size_t)length);
    for (int i = 0; i < length; ++i) data[(size_t)i] = (float)i;
    return data;
}

SampleData MakeSampleData(const std::vector<float> &data, double rate) {
    SampleData sample;
    sample.samples = data.data();
    sample.length = (int)data.size();
    sample.channels = 1;
    sample.sampleRate = rate;
    sample.interpolation = kInterpNearest;
    return sample;
}

// Engine with one usable slot 0 on channel 1, hard-panned setup avoided:
// pan center, no spread, full level, instant attack. The voice filter chain
// is BYPASSED (the LPF ladder always runs otherwise) so playback, pitch and
// region assertions see the raw sample path; filter tests switch it back on.
EngineConfig MakeEngineConfig(int sampleLength) {
    EngineConfig config;
    config.voiceMode = kVoiceModeMulti;
    config.bypassVoiceFilters = true;
    for (int i = 0; i < kSlotCount; ++i) {
        config.slots[i].channel = i + 1;
        config.slots[i].key = 60 + i;
    }
    SlotConfig &slot = config.slots[0];
    slot.sampleLengthSmpl = sampleLength;
    slot.sampleStartSmpl = 0;
    slot.sampleEndSmpl = sampleLength;
    slot.envAttack = 0;
    slot.envRelease = 0;
    slot.outputPan = 50;
    slot.outputSpread = 0;
    slot.outputLevel = 100;
    return config;
}

constexpr float kCenterGain = 1.0f; // SPREAD 0 = unity (balance law, see PanGains)

// Frames after which the output gain smoother has fully settled at 44.1 kHz
// (15 time constants: residual < 1e-6 of the step). Derived from the tuning
// constant so ear-tuning kGainSmoothSeconds cannot break these tests.
constexpr int kGainSettleFrames = (int)(kGainSmoothSeconds * 44100.0 * 15.0);

} // namespace

// ---------------------------------------------------------------------------
// AmpEnvelope
// ---------------------------------------------------------------------------

OXO_TEST(EnvelopeInstantAttackSustainsAtOne) {
    AmpEnvelope env;
    env.Start(0.0, 100.0);
    OXO_EXPECT_EQ(env.Next(), 1.0f);
    OXO_EXPECT_EQ(env.Next(), 1.0f);
    OXO_EXPECT(!env.Done());
}

OXO_TEST(EnvelopeRcAttackIsConcaveAndPeaksAtTheAttackTime) {
    // RC charge toward kEnvAttackOvershoot: reaches 1 at attackSamples (+-1),
    // and is CONCAVE — the midpoint level is ~0.71, not 0.5.
    AmpEnvelope env;
    env.Start(1000.0, 0.0);
    OXO_EXPECT_NEAR(env.Next(), 0.0, 1e-12);
    double prev = 0.0;
    for (int i = 1; i < 500; ++i) {
        const double level = env.Next();
        OXO_EXPECT(level > prev);
        prev = level;
    }
    const double expectedMid = kEnvAttackOvershoot * (1.0 - std::sqrt((kEnvAttackOvershoot - 1.0) / kEnvAttackOvershoot));
    OXO_EXPECT_NEAR(env.Next(), expectedMid, 0.01); // sample 500 ~ 0.71
    for (int i = 501; i < 998; ++i) OXO_EXPECT(env.Next() < 1.0);
    for (int i = 998; i < 1002; ++i) env.Next();
    OXO_EXPECT_NEAR(env.Next(), 1.0, 1e-12); // sustains at 1
}

OXO_TEST(EnvelopeRcReleaseIsExponentialAndEndsBelowDoneLevel) {
    // Release = kEnvDecayReleaseTimeConstants time constants over
    // releaseSamples: level e^-3 at the knob time, constant ratio per sample,
    // no linear cliff; Done once below kEnvDoneLevel.
    AmpEnvelope env;
    env.Start(0.0, 300.0);
    env.Next();
    env.Release();
    OXO_EXPECT_NEAR(env.Next(), 1.0, 1e-12); // starts from the current level
    const double ratio = env.Next();          // one step
    OXO_EXPECT_NEAR(ratio, std::exp(-kEnvDecayReleaseTimeConstants / 300.0), 1e-6);
    for (int i = 2; i < 100; ++i) env.Next();
    OXO_EXPECT_NEAR(env.Next(), std::exp(-1.0), 1e-6); // one tau
    for (int i = 101; i < 300; ++i) env.Next();
    OXO_EXPECT_NEAR(env.Next(), std::exp(-3.0), 1e-6); // knob time: ~5%
    OXO_EXPECT(!env.Done());
    int n = 0;
    while (!env.Done() && n < 100000) { env.Next(); ++n; }
    OXO_EXPECT(env.Done());
    // -80 dB after ~9.2 tau = 921 samples from the release
    OXO_EXPECT(n > 600 && n < 640);
}

OXO_TEST(EnvelopeReleaseDuringAttackStartsFromCurrentLevel) {
    AmpEnvelope env;
    env.Start(1000.0, 300.0);
    for (int i = 0; i < 500; ++i) env.Next();
    const double before = env.Level();
    OXO_EXPECT(before > 0.5 && before < 1.0);
    env.Release();
    OXO_EXPECT_NEAR(env.Next(), before, 1e-12); // no jump
    OXO_EXPECT_NEAR(env.Next(), before * std::exp(-kEnvDecayReleaseTimeConstants / 300.0), 1e-6);
}

OXO_TEST(EnvelopeRcDecaysToSustainThenReleases) {
    // Decay discharges toward the sustain level: 5% of the distance left at
    // the knob time, then lands EXACTLY on sustain and holds.
    AmpEnvelope env;
    env.Start(0.0, 300.0, 0.5, 300.0);
    OXO_EXPECT_NEAR(env.Next(), 1.0, 1e-12); // attack skipped, decay starts
    OXO_EXPECT(env.Next() < 1.0);
    for (int i = 2; i < 300; ++i) env.Next();
    OXO_EXPECT_NEAR(env.Next(), 0.5 + 0.5 * std::exp(-3.0), 1e-6);
    for (int i = 0; i < 2000; ++i) env.Next();
    OXO_EXPECT_NEAR(env.Next(), 0.5, 1e-12); // sustain, exact
    OXO_EXPECT_NEAR(env.Next(), 0.5, 1e-12);
    env.Release();
    OXO_EXPECT_NEAR(env.Next(), 0.5, 1e-12);
    OXO_EXPECT_NEAR(env.Next(), 0.5 * std::exp(-kEnvDecayReleaseTimeConstants / 300.0), 1e-6);
}

OXO_TEST(EnvelopeFadeIsLinearFromTheCurrentLevel) {
    // MONO retrigger tail: straight line to 0 over fadeSamples, deaf to the
    // RELEASE knob from then on.
    AmpEnvelope env;
    env.Start(0.0, 0.0, 0.5, 300.0);
    env.Next();
    env.BeginFade(4.0);
    env.SetReleaseSamples(100000.0); // ignored
    OXO_EXPECT_NEAR(env.Next(), 0.5, 1e-12);
    OXO_EXPECT_NEAR(env.Next(), 0.375, 1e-12);
    OXO_EXPECT_NEAR(env.Next(), 0.25, 1e-12);
    OXO_EXPECT_NEAR(env.Next(), 0.125, 1e-12);
    OXO_EXPECT(env.Done());
    env.Release(); // no-op
    OXO_EXPECT_NEAR(env.Next(), 0.0, 1e-12);
}

OXO_TEST(EnvKnobToSecondsIsExponentialWithInstantZero) {
    const double lo = kEnvReleaseMinSeconds, hi = kEnvReleaseMaxSeconds;
    OXO_EXPECT_EQ(EnvKnobToSeconds(0, lo, hi), 0.0);
    OXO_EXPECT_NEAR(EnvKnobToSeconds(100, lo, hi), hi, 1e-9);
    OXO_EXPECT_NEAR(EnvKnobToSeconds(50, lo, hi), std::sqrt(lo * hi), 1e-9); // ~0.13 s
    // Equal ratios per step.
    const double r1 = EnvKnobToSeconds(20, lo, hi) / EnvKnobToSeconds(10, lo, hi);
    const double r2 = EnvKnobToSeconds(90, lo, hi) / EnvKnobToSeconds(80, lo, hi);
    OXO_EXPECT_NEAR(r1, r2, 1e-9);
    OXO_EXPECT(EnvKnobToSeconds(1, lo, hi) > lo);
    OXO_EXPECT(EnvKnobToSeconds(1, lo, hi) < 1.1 * lo);
    // Each stage has its own floor: ATTACK / DECAY start where the fast end
    // became usable, knob 0 is still instant.
    // ATTACK: instant at 0, a steeper exponential from 5 ms below the knee,
    // the DECAY law (same knob = same time) from the knee up, continuous.
    OXO_EXPECT_EQ(AttackKnobToSeconds(0), 0.0);
    OXO_EXPECT(AttackKnobToSeconds(1) > kEnvAttackMinSeconds);
    OXO_EXPECT(AttackKnobToSeconds(1) < 1.15 * kEnvAttackMinSeconds);
    for (int k = 2; k <= 100; ++k) OXO_EXPECT(AttackKnobToSeconds(k) > AttackKnobToSeconds(k - 1));
    for (int k = kEnvAttackKneeKnob; k <= 100; ++k) {
        OXO_EXPECT_NEAR(AttackKnobToSeconds(k), EnvKnobToSeconds(k, kEnvDecayMinSeconds, kEnvDecayMaxSeconds), 1e-12);
    }
    const double stepBelow = AttackKnobToSeconds(kEnvAttackKneeKnob) / AttackKnobToSeconds(kEnvAttackKneeKnob - 1);
    const double stepAbove = AttackKnobToSeconds(kEnvAttackKneeKnob + 1) / AttackKnobToSeconds(kEnvAttackKneeKnob);
    OXO_EXPECT(stepBelow > stepAbove); // steeper below the knee
    OXO_EXPECT(stepBelow < 1.12);      // but barely: no audible knee
    OXO_EXPECT_NEAR(EnvKnobToSeconds(100, kEnvDecayMinSeconds, kEnvDecayMaxSeconds), kEnvDecayMaxSeconds, 1e-9);
}

OXO_TEST(EnvelopeZeroReleaseCutsImmediately) {
    AmpEnvelope env;
    env.Start(0.0, 0.0);
    env.Next();
    env.Release();
    OXO_EXPECT(env.Done());
}

OXO_TEST(EnvelopeLiveSustainSlewsWhileHolding) {
    // SUSTAIN knob turned on a held note: the level ramps to the new value
    // over the slew length instead of stepping, both directions.
    AmpEnvelope env;
    env.Start(0.0, 0.0, 0.5, 4.0);
    OXO_EXPECT_NEAR(env.Next(), 0.5, 1e-12);
    env.SetSustainLevel(1.0, 4.0);
    OXO_EXPECT_NEAR(env.Next(), 0.5, 1e-6);
    OXO_EXPECT_NEAR(env.Next(), 0.625, 1e-6);
    OXO_EXPECT_NEAR(env.Next(), 0.75, 1e-6);
    OXO_EXPECT_NEAR(env.Next(), 0.875, 1e-6);
    OXO_EXPECT_NEAR(env.Next(), 1.0, 1e-6);
    OXO_EXPECT_NEAR(env.Next(), 1.0, 1e-6); // holds
    env.SetSustainLevel(0.0, 2.0);
    OXO_EXPECT_NEAR(env.Next(), 1.0, 1e-6);
    OXO_EXPECT_NEAR(env.Next(), 0.5, 1e-6);
    OXO_EXPECT_NEAR(env.Next(), 0.0, 1e-6);
    OXO_EXPECT(!env.Done()); // sustain at 0 is still a held note
    env.Release();
    OXO_EXPECT_NEAR(env.Next(), 0.0, 1e-6);
}

OXO_TEST(EnvelopeLiveSustainReaimsTheDecay) {
    // Mid-decay the RC re-aims at the new sustain (same rate, no step); a new
    // sustain above the current level slews up instead.
    AmpEnvelope env;
    env.Start(0.0, 300.0, 0.0, 4.0);
    const double k = 1.0 - std::exp(-kEnvDecayReleaseTimeConstants / 300.0);
    for (int i = 0; i < 100; ++i) env.Next();
    const double before = env.Level(); // ~e^-1
    OXO_EXPECT_NEAR(before, std::exp(-1.0), 1e-6);
    env.SetSustainLevel(0.2, 100.0); // below the level: the decay re-aims
    OXO_EXPECT_NEAR(env.Next(), before, 1e-6);
    OXO_EXPECT_NEAR(env.Next(), before + (0.2 - before) * k, 1e-6);
    for (int i = 0; i < 3000; ++i) env.Next();
    OXO_EXPECT_NEAR(env.Next(), 0.2, 1e-7);
    env.SetSustainLevel(0.6, 4.0); // above: slews up
    OXO_EXPECT_NEAR(env.Next(), 0.2, 1e-6);
    OXO_EXPECT_NEAR(env.Next(), 0.3, 1e-6);
}

// ---------------------------------------------------------------------------
// Voice render
// ---------------------------------------------------------------------------

OXO_TEST(VoiceRendersNearestNeighborWithGains) {
    std::vector<float> ramp = MakeRamp(100);
    SampleData sample = MakeSampleData(ramp, 44100.0);
    PlayRegion region;
    region.playStart = 10.0;
    region.playEnd = 20.0;

    Voice voice;
    voice.Start(sample, region, kLoopModeOff, 1.5, region.playStart, 0.0, 0.0, 1.0f, 0.5f, 0.25f);

    float outL[8] = {};
    float outR[8] = {};
    voice.RenderAdd(outL, outR, 8);
    // positions: 10, 11.5, 13, 14.5, 16, 17.5, 19 -> nearest (floor):
    // 10, 11, 13, 14, 16, 17, 19; 8th frame is past playEnd
    const float expected[] = {10, 11, 13, 14, 16, 17, 19, 0};
    for (int i = 0; i < 8; ++i) {
        OXO_EXPECT_NEAR(outL[i], expected[i] * 0.5f, 1e-6);
        OXO_EXPECT_NEAR(outR[i], expected[i] * 0.25f, 1e-6);
    }
    OXO_EXPECT(!voice.Active());
}

OXO_TEST(VoiceHermiteInterpolatesBetweenSamples) {
    std::vector<float> ramp = MakeRamp(100);
    SampleData sample = MakeSampleData(ramp, 44100.0);
    sample.interpolation = kInterpHermite;
    PlayRegion region;
    region.playStart = 10.0;
    region.playEnd = 12.0;

    Voice voice;
    voice.Start(sample, region, kLoopModeOff, 0.5, region.playStart, 0.0, 0.0, 1.0f, 1.0f, 1.0f);
    float outL[3] = {};
    float outR[3] = {};
    voice.RenderAdd(outL, outR, 3);
    OXO_EXPECT_NEAR(outL[0], 10.0f, 1e-5); // exact sample
    OXO_EXPECT(outL[1] > 10.0f && outL[1] < 11.0f); // between 10 and 11
    OXO_EXPECT_NEAR(outL[2], 11.0f, 1e-5);
}

OXO_TEST(VoiceHermiteWrapsTapsInsideForwardLoop) {
    // Cycle [0 .. 8) = triangle 0 1 2 3 4 3 2 1 (seamless wrap), followed by
    // a "next wavetable cycle" sitting at 100. The interpolator must never
    // reach it: on every pass, including the first one.
    std::vector<float> data = {0, 1, 2, 3, 4, 3, 2, 1, 100, 100, 100, 100, 100, 100, 100, 100};
    SampleData sample = MakeSampleData(data, 44100.0);
    sample.interpolation = kInterpHermite;
    PlayRegion region;
    region.playStart = 0.0;
    region.playEnd = 8.0;
    region.loopPoint = 0.0;
    region.loopMin = 0.0;
    region.loopMax = 8.0;
    region.loopEnabled = true;

    Voice voice;
    voice.Start(sample, region, kLoopModeForward, 0.5, 0.0, 0.0, 0.0, 1.0f, 1.0f, 1.0f);
    float outL[48] = {};
    float outR[48] = {};
    voice.RenderAdd(outL, outR, 48);
    for (int i = 0; i < 48; ++i) {
        OXO_EXPECT(outL[i] > -0.5f && outL[i] < 4.5f);
    }
    // pos 7.5: linear midpoint of 1 and 0 is 0.5; Hermite with the wrapped
    // neighbours (2 behind, 1 ahead) stays close to it.
    OXO_EXPECT_NEAR(outL[15], 0.5f, 0.2);
    OXO_EXPECT_NEAR(outL[31], 0.5f, 0.2);
}

OXO_TEST(VoiceStereoReadsInterleavedChannels) {
    std::vector<float> interleaved = {1.0f, -1.0f, 0.5f, -0.5f, 0.25f, -0.25f};
    SampleData sample;
    sample.samples = interleaved.data();
    sample.length = 3;
    sample.channels = 2;
    sample.sampleRate = 44100.0;
    sample.interpolation = kInterpNearest;
    PlayRegion region;
    region.playStart = 0.0;
    region.playEnd = 3.0;
    Voice voice;
    voice.Start(sample, region, kLoopModeOff, 1.0, 0.0, 0.0, 0.0, 1.0f, 1.0f, 1.0f);
    float outL[3] = {};
    float outR[3] = {};
    voice.RenderAdd(outL, outR, 3);
    OXO_EXPECT_NEAR(outL[0], 1.0f, 1e-6);
    OXO_EXPECT_NEAR(outR[0], -1.0f, 1e-6);
    OXO_EXPECT_NEAR(outL[1], 0.5f, 1e-6);
    OXO_EXPECT_NEAR(outR[1], -0.5f, 1e-6);
}

OXO_TEST(VoiceRenderAddsIntoExistingBuffer) {
    std::vector<float> ramp = MakeRamp(100);
    SampleData sample = MakeSampleData(ramp, 44100.0);
    PlayRegion region;
    region.playStart = 5.0;
    region.playEnd = 10.0;

    Voice voice;
    voice.Start(sample, region, kLoopModeOff, 1.0, region.playStart, 0.0, 0.0, 1.0f, 1.0f, 1.0f);

    float outL[2] = {100.0f, 100.0f};
    float outR[2] = {50.0f, 50.0f};
    voice.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[0], 105.0f, 1e-6);
    OXO_EXPECT_NEAR(outL[1], 106.0f, 1e-6);
    OXO_EXPECT_NEAR(outR[0], 55.0f, 1e-6);
    OXO_EXPECT_NEAR(outR[1], 56.0f, 1e-6);
}

OXO_TEST(VoiceCrossfadeBlendsTwoTaps) {
    std::vector<float> ramp = MakeRamp(100);
    SampleData sample = MakeSampleData(ramp, 44100.0);
    // Forward loop [10 .. 20), crossfade 4.
    PlayRegion region;
    region.playStart = 0.0;
    region.playEnd = 20.0;
    region.loopPoint = 10.0;
    region.loopMin = 10.0;
    region.loopMax = 20.0;
    region.loopEnabled = true;
    region.crossfadeSmpl = 4.0;

    Voice voice;
    // Start inside the loop phase by walking over the seam once: start at 19.
    voice.Start(sample, region, kLoopModeForward, 1.0, 19.0, 0.0, 0.0, 1.0f, 1.0f, 1.0f);
    float outL[10] = {};
    float outR[10] = {};
    voice.RenderAdd(outL, outR, 10);
    // frame 0: pos 19 (initial phase) now also crossfades to the post-wrap tap
    // (fade 0.75, equal power): 19*cos(0.75*pi/2) + 9*sin(0.75*pi/2)
    // frames 1..: loop phase 10,11,...,17 (17 = distToSeam 3 -> fade 0.25:
    //   17*cos(0.25*pi/2) + 7*sin(0.25*pi/2))
    const double q = 1.5707963267948966;
    OXO_EXPECT_NEAR(outL[0], 19.0 * std::cos(0.75 * q) + 9.0 * std::sin(0.75 * q), 1e-5);
    OXO_EXPECT_NEAR(outL[1], 10.0f, 1e-6);
    OXO_EXPECT_NEAR(outL[7], 16.0f, 1e-6); // pos 16, distToSeam 4 -> no fade
    OXO_EXPECT_NEAR(outL[8], 17.0 * std::cos(0.25 * q) + 7.0 * std::sin(0.25 * q), 1e-5); // pos 17 blended
}

OXO_TEST(VoiceReleaseFadesAndFrees) {
    std::vector<float> ramp = MakeRamp(1000);
    for (auto &v : ramp) v = 1.0f; // constant signal
    SampleData sample = MakeSampleData(ramp, 44100.0);
    PlayRegion region;
    region.playStart = 0.0;
    region.playEnd = 1000.0;

    Voice voice;
    voice.Start(sample, region, kLoopModeOff, 1.0, 0.0, 0.0, 4.0, 1.0f, 1.0f, 1.0f);
    float outL[2] = {};
    float outR[2] = {};
    voice.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[1], 1.0f, 1e-6);

    voice.Release();
    float fadeL[64] = {};
    float fadeR[64] = {};
    voice.RenderAdd(fadeL, fadeR, 64);
    const float mul = (float)std::exp(-kEnvDecayReleaseTimeConstants / 4.0);
    OXO_EXPECT_NEAR(fadeL[0], 1.0f, 1e-6);
    OXO_EXPECT_NEAR(fadeL[1], mul, 1e-6);
    OXO_EXPECT_NEAR(fadeL[2], mul * mul, 1e-6);
    OXO_EXPECT_NEAR(fadeL[3], mul * mul * mul, 1e-6);
    // -80 dB after 9.2 tau = ~13 samples, then the voice frees.
    OXO_EXPECT_NEAR(fadeL[20], 0.0f, 1e-6);
    OXO_EXPECT(!voice.Active());
}

OXO_TEST(VoiceOutputGainChangesAreSmoothed) {
    std::vector<float> ones(100, 1.0f);
    SampleData sample = MakeSampleData(ones, 44100.0);
    PlayRegion region;
    region.playStart = 0.0;
    region.playEnd = 100.0;

    Voice voice;
    voice.Start(sample, region, kLoopModeOff, 1.0, 0.0, 0.0, 0.0, 1.0f, 1.0f, 1.0f);
    float outL[2] = {};
    float outR[2] = {};
    voice.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[1], 1.0f, 1e-6);

    // One-pole with k = 0.5 halves the distance to the new target per sample.
    voice.SetOutputGains(0.0f, 0.0f, 0.5f);
    float rampL[4] = {};
    float rampR[4] = {};
    voice.RenderAdd(rampL, rampR, 4);
    OXO_EXPECT_NEAR(rampL[0], 0.5f, 1e-6);
    OXO_EXPECT_NEAR(rampL[1], 0.25f, 1e-6);
    OXO_EXPECT_NEAR(rampL[2], 0.125f, 1e-6);
    OXO_EXPECT_NEAR(rampL[3], 0.0625f, 1e-6);
    OXO_EXPECT_NEAR(rampR[3], 0.0625f, 1e-6);
}

// ---------------------------------------------------------------------------
// SamplerEngine
// ---------------------------------------------------------------------------

OXO_TEST(EngineNoteOnRendersSlotSample) {
    std::vector<float> ramp = MakeRamp(100);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(100));
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));

    engine.NoteOn(0, 60); // channel 1, root pitch -> increment 1
    float outL[4] = {};
    float outR[4] = {};
    engine.RenderAdd(outL, outR, 4);
    for (int i = 0; i < 4; ++i) {
        OXO_EXPECT_NEAR(outL[i], (float)i * kCenterGain, 1e-5);
        OXO_EXPECT_NEAR(outR[i], (float)i * kCenterGain, 1e-5);
    }
}

// THE HD promise: a stereo sample at the host's rate, played at ROOT with
// velocity 127 on a FRESH default slot (nothing touched but the length
// fields), comes out bit-for-bit. Guards the defaults (FILTER OFF, GAIN 0,
// ATTACK 0, SUSTAIN 100, LEVEL 100, PAN centre, SPREAD 0 = unity)
// and the Hermite read at integer positions.
OXO_TEST(EngineDefaultSlotIsBitTransparentAtRoot) {
    const int frames = 2048;
    std::vector<float> interleaved((size_t)frames * 2);
    std::uint32_t rng = 12345u;
    for (auto &v : interleaved) {
        rng = rng * 1664525u + 1013904223u;
        v = (float)(rng >> 8) / 8388608.0f - 1.0f; // white noise in [-1, 1)
    }
    SampleData sample;
    sample.samples = interleaved.data();
    sample.length = frames;
    sample.channels = 2;
    sample.sampleRate = 48000.0;
    sample.interpolation = kInterpHermite;

    EngineConfig config;
    config.slots[0].sampleLengthSmpl = frames;
    config.slots[0].sampleEndSmpl = frames;
    SamplerEngine engine;
    engine.SetHostSampleRate(48000.0);
    engine.SetConfig(config);
    engine.SetSlotSample(0, sample);

    engine.NoteOn(0, config.slots[0].key, 127);
    std::vector<float> outL((size_t)frames, 0.0f);
    std::vector<float> outR((size_t)frames, 0.0f);
    engine.RenderAdd(outL.data(), outR.data(), frames);
    int mismatchesL = 0, mismatchesR = 0, firstMismatch = -1;
    float peakIn = 0.0f, peakOut = 0.0f;
    for (int i = 0; i < frames; ++i) {
        const float inL = interleaved[(size_t)i * 2], inR = interleaved[(size_t)i * 2 + 1];
        if (outL[(size_t)i] != inL) { ++mismatchesL; if (firstMismatch < 0) firstMismatch = i; }
        if (outR[(size_t)i] != inR) { ++mismatchesR; if (firstMismatch < 0) firstMismatch = i; }
        peakIn = std::max(peakIn, std::max(std::fabs(inL), std::fabs(inR)));
        peakOut = std::max(peakOut, std::max(std::fabs(outL[(size_t)i]), std::fabs(outR[(size_t)i])));
    }
    const int mismatches = mismatchesL + mismatchesR;

    // Promo-friendly report (green checks on a terminal, plain otherwise).
    const bool tty = isatty(1);
    const char *ok = tty ? "\033[32m\xE2\x9C\x94\033[0m" : "[ok]";
    const char *bad = tty ? "\033[31m\xE2\x9C\x98\033[0m" : "[!!]";
    const char *dim = tty ? "\033[2m" : "", *reset = tty ? "\033[0m" : "";
    std::printf("\n  Oxo Simple - transparency test\n");
    std::printf("  %ssource : %d stereo frames, 32-bit float noise, 48 kHz\n", dim, frames);
    std::printf("  played : root note, velocity 127, fresh slot (filter off, gain 0)%s\n\n", reset);
    std::printf("  %s  bits in == bits out     %d / %d samples identical\n",
                mismatches == 0 ? ok : bad, frames * 2 - mismatches, frames * 2);
    std::printf("  %s  gain                    unity, peak in %.6f = peak out %.6f\n",
                peakIn == peakOut ? ok : bad, peakIn, peakOut);
    std::printf("  %s  stereo                  left and right untouched (%d left, %d right samples differ)\n",
                mismatchesL + mismatchesR == 0 ? ok : bad, mismatchesL, mismatchesR);
    const std::string phaseNote = firstMismatch < 0 ? "" : " - first difference at frame " + std::to_string(firstMismatch);
    std::printf("  %s  phase                   sample-aligned, zero delay%s\n\n",
                firstMismatch < 0 ? ok : bad, phaseNote.c_str());
    OXO_EXPECT_EQ(mismatches, 0);
}

OXO_TEST(EngineLevelJumpRampsInsteadOfStepping) {
    const int sampleLength = kGainSettleFrames + 128;
    std::vector<float> ones((size_t)sampleLength, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(sampleLength));
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60);
    float outL[64] = {};
    float outR[64] = {};
    engine.RenderAdd(outL, outR, 64);
    OXO_EXPECT_NEAR(outL[63], kCenterGain, 1e-4);

    // Mapped-CC style in-place LEVEL cut 100 -> 0 while the note rings.
    engine.MutableConfig().slots[0].outputLevel = 0;
    std::vector<float> cutL((size_t)kGainSettleFrames, 0.0f);
    std::vector<float> cutR((size_t)kGainSettleFrames, 0.0f);
    engine.RenderAdd(cutL.data(), cutR.data(), kGainSettleFrames);
    // No step: the first frame is still near the previous level...
    OXO_EXPECT(cutL[0] > kCenterGain * 0.9f);
    // ...the ramp only ever falls...
    for (int i = 1; i < kGainSettleFrames; ++i) {
        OXO_EXPECT(cutL[(size_t)i] <= cutL[(size_t)i - 1] + 1e-7f);
    }
    // ...and once settled it is effectively silent.
    OXO_EXPECT(cutL[(size_t)kGainSettleFrames - 1] < 0.001f);
}

OXO_TEST(EngineFileRateCompensation) {
    std::vector<float> ramp = MakeRamp(100);
    SamplerEngine engine;
    engine.SetHostSampleRate(48000.0);
    engine.SetConfig(MakeEngineConfig(100));
    // 24 kHz file at a 48 kHz host: increment 0.5, nearest-neighbor doubles.
    engine.SetSlotSample(0, MakeSampleData(ramp, 24000.0));

    engine.NoteOn(0, 60);
    float outL[6] = {};
    float outR[6] = {};
    engine.RenderAdd(outL, outR, 6);
    const float expected[] = {0, 0, 1, 1, 2, 2};
    for (int i = 0; i < 6; ++i) {
        OXO_EXPECT_NEAR(outL[i], expected[i] * kCenterGain, 1e-5);
    }
}

OXO_TEST(EngineChromaticPitchInMultiMode) {
    std::vector<float> ramp = MakeRamp(100);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(100));
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));

    engine.NoteOn(0, 72); // octave above root -> increment 2
    float outL[4] = {};
    float outR[4] = {};
    engine.RenderAdd(outL, outR, 4);
    const float expected[] = {0, 2, 4, 6};
    for (int i = 0; i < 4; ++i) {
        OXO_EXPECT_NEAR(outL[i], expected[i] * kCenterGain, 1e-5);
    }
}

OXO_TEST(EngineNoteOffReleasesVoices) {
    std::vector<float> data(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].envRelease = 0; // instant cut on note-off
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.NoteOn(0, 60);
    float outL[2] = {};
    float outR[2] = {};
    engine.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[0], kCenterGain, 1e-5);

    engine.NoteOff(0, 60);
    float tailL[2] = {};
    float tailR[2] = {};
    engine.RenderAdd(tailL, tailR, 2);
    OXO_EXPECT_NEAR(tailL[0], 0.0f, 1e-6);
    OXO_EXPECT_NEAR(tailL[1], 0.0f, 1e-6);
}

// Editing the routing while a note is held must not orphan the voice: the
// note-off arrives on the channel/key the note-on used, not the edited one.
OXO_TEST(EngineNoteOffReleasesAfterTheSlotChannelMoved) {
    std::vector<float> data(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].envRelease = 0;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.NoteOn(0, 60); // wire channel 0 == slot channel 1
    float outL[2] = {};
    float outR[2] = {};
    engine.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[0], kCenterGain, 1e-5);

    // The user turns the MIDI CHANNEL knob while the key is still down.
    engine.MutableConfig().slots[0].channel = 5;
    engine.NoteOff(0, 60);
    float tailL[2] = {};
    float tailR[2] = {};
    engine.RenderAdd(tailL, tailR, 2);
    OXO_EXPECT_NEAR(tailL[0], 0.0f, 1e-6);
    OXO_EXPECT_NEAR(tailL[1], 0.0f, 1e-6);
}

OXO_TEST(EngineNoteOffReleasesAfterTheSlotKeyMoved) {
    std::vector<float> data(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.voiceMode = kVoiceModeSingle; // drum-pad: routed by engine channel + slot key
    config.engineChannel[0] = kMidiChannelOmni;
    config.slots[0].key = 60;
    config.slots[0].envRelease = 0;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.NoteOn(3, 60); // omni engine: any channel
    float outL[2] = {};
    float outR[2] = {};
    engine.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[0], kCenterGain, 1e-5);

    // The user turns the KEY knob while the pad is still held.
    engine.MutableConfig().slots[0].key = 65;
    engine.NoteOff(3, 60);
    float tailL[2] = {};
    float tailR[2] = {};
    engine.RenderAdd(tailL, tailR, 2);
    OXO_EXPECT_NEAR(tailL[0], 0.0f, 1e-6);
    OXO_EXPECT_NEAR(tailL[1], 0.0f, 1e-6);
}

// A note-off must not release a voice held on another channel (MULTI).
#if kSlotCount > 1
OXO_TEST(EngineNoteOffLeavesOtherChannelsHeld) {
    std::vector<float> data(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].envRelease = 0;
    // Slot 1 answers channel 2 with the same audio, hard-panned right so the
    // two slots can be told apart in the mix.
    config.slots[0].outputPan = 0;
    config.slots[1] = config.slots[0];
    config.slots[1].channel = 2;
    config.slots[1].outputPan = 100;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));
    engine.SetSlotSample(1, MakeSampleData(data, 44100.0));

    engine.NoteOn(0, 60);
    engine.NoteOn(1, 60);
    engine.NoteOff(0, 60); // release channel 1 only
    float outL[2] = {};
    float outR[2] = {};
    engine.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[0], 0.0f, 1e-6);        // slot 0 gone
    OXO_EXPECT_NEAR(outR[0], kCenterGain, 1e-5); // slot 1 still held
}
#endif

// ---------------------------------------------------------------------------
// Sustain pedal (CC 64)
// ---------------------------------------------------------------------------

// Pedal down: a note-off keeps its voice ringing; pedal up releases it.
OXO_TEST(EngineSustainHoldsNoteOffUntilPedalUp) {
    std::vector<float> data(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].envRelease = 0; // instant cut on actual release
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.NoteOn(0, 60);
    engine.SetSustain(0, true);
    engine.NoteOff(0, 60);
    float outL[2] = {};
    float outR[2] = {};
    engine.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[0], kCenterGain, 1e-5); // still ringing

    engine.SetSustain(0, false);
    float tailL[2] = {};
    float tailR[2] = {};
    engine.RenderAdd(tailL, tailR, 2);
    OXO_EXPECT_NEAR(tailL[0], 0.0f, 1e-6);
}

// Notes pressed WHILE the pedal is down sustain too.
OXO_TEST(EngineSustainCatchesNotesPressedWhileDown) {
    std::vector<float> data(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].envRelease = 0;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.SetSustain(0, true);
    engine.NoteOn(0, 60); // pressed while pedal already down
    engine.NoteOff(0, 60);
    float outL[2] = {};
    float outR[2] = {};
    engine.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[0], kCenterGain, 1e-5);

    engine.SetSustain(0, false);
    float tailL[2] = {};
    float tailR[2] = {};
    engine.RenderAdd(tailL, tailR, 2);
    OXO_EXPECT_NEAR(tailL[0], 0.0f, 1e-6);
}

// Sustain is per channel: a pedal on channel 1 must not hold channel 2's
// notes (the sequencer's tracks live on their own channels).
#if kSlotCount > 1
OXO_TEST(EngineSustainIsPerChannel) {
    std::vector<float> data(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].envRelease = 0;
    config.slots[0].outputPan = 0; // slot 0 hard left
    config.slots[1] = config.slots[0];
    config.slots[1].channel = 2;
    config.slots[1].outputPan = 100; // slot 1 hard right
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));
    engine.SetSlotSample(1, MakeSampleData(data, 44100.0));

    engine.SetSustain(0, true); // pedal on channel 1 only
    engine.NoteOn(0, 60);
    engine.NoteOn(1, 60);
    engine.NoteOff(0, 60);
    engine.NoteOff(1, 60);
    float outL[2] = {};
    float outR[2] = {};
    engine.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[0], kCenterGain, 1e-5); // ch 1 sustained
    OXO_EXPECT_NEAR(outR[0], 0.0f, 1e-6);        // ch 2 released normally
}
#endif

// Pedal up while the key is STILL held: the voice keeps ringing until its
// own note-off arrives.
OXO_TEST(EngineSustainUpLeavesHeldKeysRinging) {
    std::vector<float> data(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].envRelease = 0;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.SetSustain(0, true);
    engine.NoteOn(0, 60);
    engine.NoteOff(0, 60); // sustained
    engine.NoteOn(0, 60);  // re-struck, key now physically down
    engine.SetSustain(0, false);
    float outL[2] = {};
    float outR[2] = {};
    engine.RenderAdd(outL, outR, 2);
    OXO_EXPECT(outL[0] > 0.0f); // key still held: not silenced

    engine.NoteOff(0, 60);
    float tailL[2] = {};
    float tailR[2] = {};
    engine.RenderAdd(tailL, tailR, 2);
    OXO_EXPECT_NEAR(tailL[0], 0.0f, 1e-6);
}

// HeldSlotsMask (activity LED) shows a sustained voice as held: it is
// pool-derived state and the pool entry stays Held while sustaining.
OXO_TEST(EngineSustainKeepsHeldSlotsMaskLit) {
    std::vector<float> data(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(1000));
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.SetSustain(0, true);
    engine.NoteOn(0, 60);
    engine.NoteOff(0, 60);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1); // sustained = still held
    engine.SetSustain(0, false);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0);
}

// Transport stop while sustaining: KillAllNotes cuts the voices and forgets
// the sustained set, but the PEDAL state survives (still physically down),
// so notes played after the stop sustain again.
OXO_TEST(EngineSustainSurvivesKillAllNotes) {
    std::vector<float> data(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].envRelease = 0;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.SetSustain(0, true);
    engine.NoteOn(0, 60);
    engine.NoteOff(0, 60);
    engine.KillAllNotes();
    float outL[2] = {};
    float outR[2] = {};
    engine.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[0], 0.0f, 1e-6); // stop cut the sustained voice

    OXO_EXPECT(engine.SustainDown(0)); // pedal still down
    engine.NoteOn(0, 62);
    engine.NoteOff(0, 62);
    float nextL[2] = {};
    float nextR[2] = {};
    engine.RenderAdd(nextL, nextR, 2);
    OXO_EXPECT_NEAR(nextL[0], kCenterGain, 1e-5); // sustains again
}

// All Notes Off (CC 123): gentle per-channel release.
#if kSlotCount > 1
OXO_TEST(EngineAllNotesOffReleasesOnlyItsChannel) {
    std::vector<float> data(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].envRelease = 0;
    config.slots[0].outputPan = 0; // left
    config.slots[1] = config.slots[0];
    config.slots[1].channel = 2;
    config.slots[1].outputPan = 100; // right
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));
    engine.SetSlotSample(1, MakeSampleData(data, 44100.0));

    engine.NoteOn(0, 60);
    engine.NoteOn(1, 60);
    engine.AllNotesOff(0);
    float outL[2] = {};
    float outR[2] = {};
    engine.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[0], 0.0f, 1e-6);        // ch1 released
    OXO_EXPECT_NEAR(outR[0], kCenterGain, 1e-5); // ch2 still ringing
}
#endif

// MIDI-standard behavior: All Notes Off respects sustain state. With Hold 1
// down the note remains sustained, and only releases when the pedal comes up.
OXO_TEST(EngineAllNotesOffRespectsSustain) {
    std::vector<float> data(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].envRelease = 0;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.SetSustain(0, true);
    engine.NoteOn(0, 60);
    engine.NoteOff(0, 60); // sustained
    engine.AllNotesOff(0);
    float outL[2] = {};
    float outR[2] = {};
    engine.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[0], kCenterGain, 1e-5); // still sustained

    engine.SetSustain(0, false);
    float tailL[2] = {};
    float tailR[2] = {};
    engine.RenderAdd(tailL, tailR, 2);
    OXO_EXPECT_NEAR(tailL[0], 0.0f, 1e-6);
}

// All Sound Off (CC 120): immediate per-channel kill (no release tail).
#if kSlotCount > 1
OXO_TEST(EngineAllSoundOffKillsOnlyItsChannelImmediately) {
    std::vector<float> data(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].envRelease = 100; // release would ring for long
    config.slots[0].outputPan = 0;    // left
    config.slots[1] = config.slots[0];
    config.slots[1].channel = 2;
    config.slots[1].outputPan = 100;  // right
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));
    engine.SetSlotSample(1, MakeSampleData(data, 44100.0));

    engine.NoteOn(0, 60);
    engine.NoteOn(1, 60);
    engine.AllSoundOff(0);
    float outL[2] = {};
    float outR[2] = {};
    engine.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[0], 0.0f, 1e-6);        // ch1 killed now
    OXO_EXPECT_NEAR(outR[0], kCenterGain, 1e-5); // ch2 unaffected
}
#endif

OXO_TEST(EngineKillAllNotesSilencesEveryVoice) {
    std::vector<float> data(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].envRelease = 100; // long tail: a release would still ring
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.NoteOn(0, 60);
    float outL[2] = {};
    float outR[2] = {};
    engine.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[0], kCenterGain, 1e-5);

    engine.KillAllNotes();
    float tailL[2] = {};
    float tailR[2] = {};
    engine.RenderAdd(tailL, tailR, 2);
    OXO_EXPECT_NEAR(tailL[0], 0.0f, 1e-6);
}

// ---------------------------------------------------------------------------
// Sequencer control-lane modulation (Control A/B targets)
// ---------------------------------------------------------------------------

// The wire value is `mod + 100` because the steps lane stores `mod + 101`
// and the steps core emits `lane - 1`. Getting this offset wrong is silent:
// it mistunes every step and drops one end of the range (-50 arrived as 0
// and was rejected as "no event" until this was pinned down, in the ±50
// era).
OXO_TEST(ControlModulationWireCodecCoversTheWholeRange) {
    int mod = 999;
    OXO_EXPECT(DecodeControlModulationWireValue(0, mod));
    OXO_EXPECT_EQ(mod, -100);
    OXO_EXPECT(DecodeControlModulationWireValue(100, mod));
    OXO_EXPECT_EQ(mod, 0);
    OXO_EXPECT(DecodeControlModulationWireValue(200, mod));
    OXO_EXPECT_EQ(mod, 100);

    // Anything outside the emitted 0...200 window is not a control event.
    OXO_EXPECT(!DecodeControlModulationWireValue(201, mod));
    OXO_EXPECT(!DecodeControlModulationWireValue(255, mod));
    OXO_EXPECT(!DecodeControlModulationWireValue(-1, mod));
}

// Mirrors the Swift encoder in SequencerStore.encodeControlLaneSteps, the
// `lane - 1` the steps core applies and its bit-6-into-the-controller split
// (AssignCCLaneWireValue), so the three hops are checked together.
OXO_TEST(ControlModulationSurvivesTheFullEncodeDecodeRoundTrip) {
    for (int step = -100; step <= 100; ++step) {
        const int laneValue = step + 101;         // Swift encoder
        const int wireValue = laneValue - 1;      // TrackGenerator emit
        // AssignCCLaneWireValue: bit 7 of the wire value rides bit 6 of the
        // controller byte; the adapters reassemble before decoding.
        const int ccValue = wireValue >= 128 ? wireValue - 128 : wireValue;
        const bool highBank = wireValue >= 128;
        OXO_EXPECT(ccValue >= 0 && ccValue <= 127);
        const int reassembled = ccValue + (highBank ? 128 : 0);
        int decoded = 999;
        OXO_EXPECT(DecodeControlModulationWireValue(reassembled, decoded));
        OXO_EXPECT_EQ(decoded, step);
    }
}

#if kSlotCount > 1
OXO_TEST(EngineControlModulationRoutesByChannelAndClamps) {
    SamplerEngine engine;
    EngineConfig config = MakeEngineConfig(100);
    config.slots[1].channel = 2;
    engine.SetConfig(config);

    // Target 5 = LPF, on channel index 1 (wire channel 2) -> slot 1 only.
    engine.SetControlModulation(1, 5, 30);
    OXO_EXPECT_EQ(engine.ControlModulation(1, 5), 30);
    OXO_EXPECT_EQ(engine.ControlModulation(0, 5), 0);

    // Out-of-range values clamp; unknown targets are ignored.
    engine.SetControlModulation(1, 5, 900);
    OXO_EXPECT_EQ(engine.ControlModulation(1, 5), 100);
    engine.SetControlModulation(1, 5, -900);
    OXO_EXPECT_EQ(engine.ControlModulation(1, 5), -100);
    engine.SetControlModulation(1, 0, 20);
    engine.SetControlModulation(1, 99, 20);
    OXO_EXPECT_EQ(engine.ControlModulation(1, 0), 0);
    OXO_EXPECT_EQ(engine.ControlModulation(1, 99), 0);
}
#endif

OXO_TEST(EngineControlModulationResetsOnTransportStopAndHardStop) {
    SamplerEngine engine;
    engine.SetConfig(MakeEngineConfig(100));

    engine.SetControlModulation(0, 9, 25); // LEVEL on slot 0
    OXO_EXPECT_EQ(engine.ControlModulation(0, 9), 25);
    engine.KillAllNotes();
    OXO_EXPECT_EQ(engine.ControlModulation(0, 9), 0);

    engine.SetControlModulation(0, 9, -25);
    engine.HardStop();
    OXO_EXPECT_EQ(engine.ControlModulation(0, 9), 0);
}

// Active-target masks are STATE applied every buffer: any modulation cell
// whose channel mask bit is missing is zeroed, so a stale in-flight control
// event (retarget / preset load / sequencer off) survives at most one buffer.
#if kSlotCount > 1
OXO_TEST(EngineControlTargetMasksSweepUnaddressedCells) {
    SamplerEngine engine;
    EngineConfig config = MakeEngineConfig(100);
    config.slots[1].channel = 2;
    engine.SetConfig(config);

    engine.SetControlModulation(0, 5, 30);  // LPF on wire channel 1 -> slot 0
    engine.SetControlModulation(0, 11, -20); // FINE on slot 0
    engine.SetControlModulation(1, 4, 15);  // HPF on wire channel 2 -> slot 1

    // Channel 1 keeps LPF only; channel 2 keeps nothing.
    std::uint16_t masks[16] = {};
    masks[0] = (std::uint16_t)(1u << (5 - 1));
    engine.ApplyControlTargetMasks(masks);
    OXO_EXPECT_EQ(engine.ControlModulation(0, 5), 30);
    OXO_EXPECT_EQ(engine.ControlModulation(0, 11), 0);
    OXO_EXPECT_EQ(engine.ControlModulation(1, 4), 0);

    // Empty masks (sequencer off) clear everything.
    std::uint16_t empty[16] = {};
    engine.ApplyControlTargetMasks(empty);
    OXO_EXPECT_EQ(engine.ControlModulation(0, 5), 0);

    // A mask on the WRONG channel does not protect the cell: slot 1 listens
    // on channel 2, so a channel-1 HPF bit is not its.
    engine.SetControlModulation(1, 4, 15);
    std::uint16_t wrongChannel[16] = {};
    wrongChannel[0] = (std::uint16_t)(1u << (4 - 1));
    engine.ApplyControlTargetMasks(wrongChannel);
    OXO_EXPECT_EQ(engine.ControlModulation(1, 4), 0);
    engine.SetControlModulation(1, 4, 15);
    std::uint16_t rightChannel[16] = {};
    rightChannel[1] = (std::uint16_t)(1u << (4 - 1));
    engine.ApplyControlTargetMasks(rightChannel);
    OXO_EXPECT_EQ(engine.ControlModulation(1, 4), 15);
}
#endif

// LEVEL is a "live" target: it must reach voices that are ALREADY ringing,
// not only the ones started after the modulation arrived.
OXO_TEST(EngineControlModulationLevelAffectsRingingVoice) {
    // Long enough for TWO settle windows (warm-up + post-modulation ramp),
    // or the one-shot would simply end and the assert would read silence.
    const int sampleLength = 2 * kGainSettleFrames + 128;
    std::vector<float> ones((size_t)sampleLength, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(sampleLength));
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60);
    std::vector<float> warmL((size_t)kGainSettleFrames, 0.0f);
    std::vector<float> warmR((size_t)kGainSettleFrames, 0.0f);
    engine.RenderAdd(warmL.data(), warmR.data(), kGainSettleFrames);
    OXO_EXPECT_NEAR(warmL[(size_t)kGainSettleFrames - 1], kCenterGain, 1e-4);

    // LEVEL -50 -> knob 100 becomes 50: half the gain, preset untouched.
    engine.SetControlModulation(0, 9, -50);
    std::vector<float> cutL((size_t)kGainSettleFrames, 0.0f);
    std::vector<float> cutR((size_t)kGainSettleFrames, 0.0f);
    engine.RenderAdd(cutL.data(), cutR.data(), kGainSettleFrames);
    OXO_EXPECT_NEAR(cutL[(size_t)kGainSettleFrames - 1], kCenterGain * 0.5f, 1e-4);
    OXO_EXPECT_EQ(engine.Config().slots[0].outputLevel, 100);
}

// LOOP MODE is the one DISCRETE target: the step sweeps the whole OFF/FWD/ALT
// range at 25 per mode, so ALT is reachable from a slot set to OFF. A one-shot
// that has run past its end is silent; the same slot looping is not.
OXO_TEST(EngineControlModulationLoopModeTurnsLoopingOn) {
    const int sampleLength = 64;
    std::vector<float> ones((size_t)sampleLength, 1.0f);
    auto renderTail = [&](int modulation) {
        SamplerEngine engine;
        engine.SetHostSampleRate(44100.0);
        EngineConfig config = MakeEngineConfig(sampleLength);
        config.slots[0].loopMode = kLoopModeOff;
        engine.SetConfig(config);
        engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));
        if (modulation != 0) {
            engine.SetControlModulation(0, 10, modulation); // LOOP MODE, slot 0
        }
        engine.NoteOn(0, 60);
        std::vector<float> outL((size_t)sampleLength * 4, 0.0f);
        std::vector<float> outR((size_t)sampleLength * 4, 0.0f);
        engine.RenderAdd(outL.data(), outR.data(), sampleLength * 4);
        // Preset state is never touched by a control lane.
        OXO_EXPECT_EQ(engine.Config().slots[0].loopMode, (int)kLoopModeOff);
        return outL[(size_t)sampleLength * 4 - 1];
    };

    OXO_EXPECT_NEAR(renderTail(0), 0.0f, 1e-6);      // one-shot ended
    OXO_EXPECT(renderTail(25) > 0.1f);               // +25 -> FWD
    OXO_EXPECT(renderTail(50) > 0.1f);               // +50 -> ALT
    OXO_EXPECT(renderTail(100) > 0.1f);              // +100 -> past ALT, clamps
    OXO_EXPECT_NEAR(renderTail(-100), 0.0f, 1e-6);   // already OFF, clamps
}

// A slot set to ALT can be pulled back to OFF by a negative step, and the
// rounding boundary (below half a mode) must not move the mode at all.
OXO_TEST(EngineControlModulationLoopModeRoundsAndClamps) {
    const int sampleLength = 64;
    std::vector<float> ones((size_t)sampleLength, 1.0f);
    auto renderTail = [&](int baseMode, int modulation) {
        SamplerEngine engine;
        engine.SetHostSampleRate(44100.0);
        EngineConfig config = MakeEngineConfig(sampleLength);
        config.slots[0].loopMode = baseMode;
        engine.SetConfig(config);
        engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));
        if (modulation != 0) {
            engine.SetControlModulation(0, 10, modulation);
        }
        engine.NoteOn(0, 60);
        std::vector<float> outL((size_t)sampleLength * 4, 0.0f);
        std::vector<float> outR((size_t)sampleLength * 4, 0.0f);
        engine.RenderAdd(outL.data(), outR.data(), sampleLength * 4);
        return outL[(size_t)sampleLength * 4 - 1];
    };

    OXO_EXPECT(renderTail(kLoopModeAlternate, 0) > 0.1f);
    OXO_EXPECT(renderTail(kLoopModeAlternate, 12) > 0.1f);   // below half: no move
    OXO_EXPECT_NEAR(renderTail(kLoopModeAlternate, -50), 0.0f, 1e-6);
    OXO_EXPECT_NEAR(renderTail(kLoopModeForward, -25), 0.0f, 1e-6);
    OXO_EXPECT(renderTail(kLoopModeForward, -12) > 0.1f);    // below half: no move
}

// FINE is the one BIPOLAR target: the step adds 1:1 in cents (a +37 step must
// sound EXACTLY like the FINE knob at +37), clamping in -50..+50 instead of
// the unipolar 0..100 the other add-style targets use.
OXO_TEST(EngineControlModulationFineMatchesTheKnob) {
    const int sampleLength = 4000;
    const std::vector<float> ramp = MakeRamp(sampleLength);
    auto render = [&](int knobFine, int modulation) {
        SamplerEngine engine;
        engine.SetHostSampleRate(44100.0);
        EngineConfig config = MakeEngineConfig(sampleLength);
        config.slots[0].fine = knobFine;
        engine.SetConfig(config);
        engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));
        if (modulation != 0) {
            engine.SetControlModulation(0, 11, modulation); // FINE, slot 0
        }
        engine.NoteOn(0, 60);
        std::vector<float> outL(256, 0.0f);
        std::vector<float> outR(256, 0.0f);
        engine.RenderAdd(outL.data(), outR.data(), 256);
        // Preset state is never touched by a control lane.
        OXO_EXPECT_EQ(engine.Config().slots[0].fine, knobFine);
        return outL;
    };

    const std::vector<float> knob = render(37, 0);
    const std::vector<float> modulated = render(0, 37);
    OXO_EXPECT(knob == modulated);
    // The modulation detunes at all (same read speed would render equal).
    OXO_EXPECT(render(0, 0) != modulated);
    // Bipolar clamp: knob -30 with step -50 pins at the -50 cents floor,
    // and a ±100 step saturates at the knob's rails from anywhere.
    OXO_EXPECT(render(-30, -50) == render(-50, 0));
    OXO_EXPECT(render(-50, 100) == render(50, 0));
    OXO_EXPECT(render(0, -100) == render(-50, 0));
}

// The UI preview is held by a finger, not by the MIDI stream. It plays a
// fixed C3, which is ALSO what a sequencer track emits at the default pitch
// offset, and note-offs scan every slot's pool — so an omni preview voice was
// released by any track's note-off, on any slot ("hold SAMPLE 2 while the
// sequencer plays track 1 and the preview cuts instantly").
#if kSlotCount > 1
OXO_TEST(EnginePreviewSurvivesForeignNoteOff) {
    std::vector<float> data(4000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(4000);
    config.slots[1].sampleLengthSmpl = 4000;
    config.slots[1].sampleStartSmpl = 0;
    config.slots[1].sampleEndSmpl = 4000;
    config.slots[1].envAttack = 0;
    config.slots[1].outputLevel = 100;
    config.slots[1].outputPan = 50;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));
    engine.SetSlotSample(1, MakeSampleData(data, 44100.0));

    engine.TriggerSlot(1, 60);          // hold SAMPLE 2
    engine.NoteOn(0, 60);               // track 1 (wire channel 1) -> slot 0
    engine.NoteOff(0, 60);

    float outL[8] = {};
    float outR[8] = {};
    engine.RenderAdd(outL, outR, 8);
    OXO_EXPECT(outL[0] > 0.0f);
    OXO_EXPECT(engine.HeldSlotsMask().Word(0) & (1 << 1));

    // The finger still owns it: its own release is what ends the voice.
    engine.ReleaseSlot(1, 60);
    OXO_EXPECT((engine.HeldSlotsMask().Word(0) & (1 << 1)) == 0);
}
#endif

// Same slot, same note: a sequencer note-off must not steal the preview's
// voice either (they are separate voices on a poly slot).
OXO_TEST(EnginePreviewSurvivesNoteOffOnItsOwnSlot) {
    std::vector<float> data(4000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(4000));
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.TriggerSlot(0, 60);
    engine.NoteOn(0, 60);
    engine.NoteOff(0, 60);
    OXO_EXPECT(engine.HeldSlotsMask().Word(0) & 1);

    engine.ReleaseSlot(0, 60);
    OXO_EXPECT((engine.HeldSlotsMask().Word(0) & 1) == 0);
}

OXO_TEST(EngineLevelAndPanApply) {
    std::vector<float> data(100, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(100);
    config.slots[0].outputLevel = 50;
    config.slots[0].outputPan = 0; // hard left
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.NoteOn(0, 60);
    float outL[1] = {};
    float outR[1] = {};
    engine.RenderAdd(outL, outR, 1);
    OXO_EXPECT_NEAR(outL[0], 0.5f * kCenterGain, 1e-5);
    OXO_EXPECT_NEAR(outR[0], 0.0f, 1e-5);
}

OXO_TEST(EngineLevelDbTrimsEveryPadOfItsEngineOnly) {
    std::vector<float> data(100, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(100);
    config.engineLevelDb[0] = -6;
    config.slots[0].outputPan = 0;
    const int pad2 = SlotIndexFor(1, 0); // engine 2's first pad: same voice, untrimmed
    config.slots[pad2] = config.slots[0];
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));
    engine.SetSlotSample(pad2, MakeSampleData(data, 44100.0));

    engine.PadNoteOn(0, 127);
    float outL[1] = {};
    float outR[1] = {};
    engine.RenderAdd(outL, outR, 1);
    const float expectedGain = (float)std::pow(10.0, -6.0 / 20.0);
    OXO_EXPECT_NEAR(outL[0], expectedGain * kCenterGain, 1e-5);
    engine.KillAllNotes();
    outL[0] = 0.0f;
    engine.PadNoteOn(pad2, 127);
    engine.RenderAdd(outL, outR, 1);
    OXO_EXPECT_NEAR(outL[0], kCenterGain, 1e-5);
}

OXO_TEST(EngineSampleGainDbAppliesBeforeOutputStage) {
    std::vector<float> data(100, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(100);
    config.slots[0].sampleGainDb = 6;
    config.slots[0].outputPan = 0; // keep expected amplitude on left only
    config.slots[0].outputLevel = 100;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.NoteOn(0, 60);
    float outL[1] = {};
    float outR[1] = {};
    engine.RenderAdd(outL, outR, 1);
    const float expectedGain = (float)std::pow(10.0, 6.0 / 20.0);
    OXO_EXPECT_NEAR(outL[0], expectedGain * kCenterGain, 1e-5);
    OXO_EXPECT_NEAR(outR[0], 0.0f, 1e-5);
}

OXO_TEST(VelocityGainCurveMatchesTargets) {
    OXO_EXPECT_NEAR(VelocityGainFromMidiValue(127), 1.0f, 1e-6);
    const float expectedLow = (float)std::pow(10.0, -18.0 / 20.0);
    OXO_EXPECT_NEAR(VelocityGainFromMidiValue(1), expectedLow, 0.003f);
    OXO_EXPECT_NEAR(VelocityGainFromMidiValue(0), VelocityGainFromMidiValue(1), 1e-6);
    OXO_EXPECT_NEAR(VelocityGainFromMidiValue(200), 1.0f, 1e-6);
    OXO_EXPECT(VelocityGainFromMidiValue(32) < VelocityGainFromMidiValue(96));
}

OXO_TEST(EngineVelocityScalesOutputLevel) {
    std::vector<float> data(100, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(100);
    config.slots[0].outputPan = 0; // hard left for easy scalar asserts
    config.slots[0].velToLevel = 100; // full velocity curve, independent of the default
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.NoteOn(0, 60, 127);
    float fullL[1] = {};
    float fullR[1] = {};
    engine.RenderAdd(fullL, fullR, 1);
    OXO_EXPECT_NEAR(fullL[0], kCenterGain, 1e-5);
    OXO_EXPECT_NEAR(fullR[0], 0.0f, 1e-5);

    engine.HardStop();
    engine.NoteOn(0, 60, 1);
    float softL[1] = {};
    float softR[1] = {};
    engine.RenderAdd(softL, softR, 1);
    OXO_EXPECT_NEAR(softL[0], VelocityGainFromMidiValue(1) * kCenterGain, 1e-5);
    OXO_EXPECT_NEAR(softR[0], 0.0f, 1e-5);
    OXO_EXPECT(softL[0] < fullL[0]);
}

OXO_TEST(EngineVelToLevelScalesVelocityDynamics) {
    // 0 = full level regardless of velocity, 100 = full curve, in between =
    // dB attenuation scaled linearly. Changes apply to ringing voices.
    OXO_EXPECT_NEAR(VelocityLevelGain(0.5f, 100), 0.5f, 1e-6);
    OXO_EXPECT_NEAR(VelocityLevelGain(0.5f, 0), 1.0f, 1e-6);
    OXO_EXPECT_NEAR(VelocityLevelGain(0.25f, 50), 0.5f, 1e-6);

    const int sampleLength = kGainSettleFrames + 128;
    std::vector<float> data((size_t)sampleLength, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(sampleLength);
    config.slots[0].outputPan = 0;
    config.slots[0].velToLevel = 0;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.NoteOn(0, 60, 1);
    float outL[1] = {};
    float outR[1] = {};
    engine.RenderAdd(outL, outR, 1);
    OXO_EXPECT_NEAR(outL[0], kCenterGain, 1e-5);

    // Turning the knob up while the voice rings restores the dynamics once
    // the gain smoother has settled.
    config.slots[0].velToLevel = 100;
    engine.SetConfig(config);
    std::vector<float> dimL((size_t)kGainSettleFrames, 0.0f);
    std::vector<float> dimR((size_t)kGainSettleFrames, 0.0f);
    engine.RenderAdd(dimL.data(), dimR.data(), kGainSettleFrames);
    OXO_EXPECT_NEAR(dimL[(size_t)kGainSettleFrames - 1],
                    VelocityGainFromMidiValue(1) * kCenterGain, 1e-5);
}

OXO_TEST(EngineVelocityToEnvScalesFilterEnvPerVoice) {
    // VEL > ENV adds to the filter ENV amount: with ENV at 0 a hard note
    // still opens the LPF more than a soft one at 100; at 0 velocity does
    // nothing to the filter.
    std::vector<float> alternating(512);
    for (int i = 0; i < 512; ++i) {
        alternating[(size_t)i] = (i & 1) != 0 ? -1.0f : 1.0f;
    }

    auto normalizedAbsLeft = [&](int velToEnv, int velocity) {
        SamplerEngine engine;
        engine.SetHostSampleRate(44100.0);
        EngineConfig config = MakeEngineConfig(512);
        config.slots[0].outputPan = 0;
        config.slots[0].velToLevel = 100; // the normalisation below assumes the full curve
        config.bypassVoiceFilters = false;
        config.slots[0].filterBypass = false;
        config.slots[0].filterLpf = 20 * kFilterFineScale;
        config.slots[0].filterEnv = 0; // VEL alone must open the filter
        config.slots[0].filterVelToEnv = velToEnv;
        config.slots[0].envAttack = 0;
        config.slots[0].envSustain = 100;
        engine.SetConfig(config);
        engine.SetSlotSample(0, MakeSampleData(alternating, 44100.0));
        engine.NoteOn(0, 60, velocity);
        float outL[128] = {};
        float outR[128] = {};
        engine.RenderAdd(outL, outR, 128);
        double sumAbs = 0.0;
        for (int i = 0; i < 128; ++i) {
            sumAbs += outL[i] >= 0.0f ? (double)outL[i] : (double)-outL[i];
        }
        return sumAbs / (double)VelocityGainFromMidiValue(velocity);
    };

    const double softScaled = normalizedAbsLeft(100, 24);
    const double hardScaled = normalizedAbsLeft(100, 127);
    OXO_EXPECT(hardScaled > softScaled * 1.2);

    const double softFlat = normalizedAbsLeft(0, 24);
    const double hardFlat = normalizedAbsLeft(0, 127);
    OXO_EXPECT_NEAR(softFlat, hardFlat, hardFlat * 0.02);
}

OXO_TEST(EngineFilterEnvOpensLpfWithLfoOnPitch) {
    // ENV amount must act on its own: the LFO target stays PITCH (it used to
    // ride the LFO->LPF offset, which the chain ignores unless target = LPF).
    std::vector<float> alternating(8192);
    for (int i = 0; i < 8192; ++i) {
        alternating[(size_t)i] = (i & 1) != 0 ? -1.0f : 1.0f;
    }

    auto energyWithEnv = [&](int envAmount) {
        SamplerEngine engine;
        engine.SetHostSampleRate(44100.0);
        EngineConfig config = MakeEngineConfig(8192);
        config.bypassVoiceFilters = false;
        config.slots[0].filterBypass = false;
        config.slots[0].outputPan = 0;
        config.slots[0].filterLpf = 10 * kFilterFineScale;
        config.slots[0].filterEnv = envAmount * kFilterFineScale;
        config.slots[0].lfoTarget = kLfoTargetPitch;
        config.slots[0].envAttack = 0;
        config.slots[0].envDecay = 0;
        config.slots[0].envSustain = 100;
        engine.SetConfig(config);
        engine.SetSlotSample(0, MakeSampleData(alternating, 44100.0));
        engine.NoteOn(0, 60, 127);
        std::vector<float> outL(1024, 0.0f), outR(1024, 0.0f);
        engine.RenderAdd(outL.data(), outR.data(), (int)outL.size());
        double sumAbs = 0.0;
        for (int i = 256; i < 1024; ++i) sumAbs += std::fabs((double)outL[(size_t)i]);
        return sumAbs;
    };

    const double closed = energyWithEnv(0);
    const double opened = energyWithEnv(100); // sustain 1 -> LPF 10 + 100 = open
    OXO_EXPECT(opened > closed * 5.0);
}

OXO_TEST(EngineKeyTrackOpensLpfAboveRootClosesBelow) {
    // KEY > LPF 100: a note N octaves above the FIXED pivot
    // (kLpfKeyTrackPivotNote, not the sample's rootKey) moves the cutoff up
    // N * kLpfKeyTrackMaxRatio octaves (kLpfKnobUnitsPerOctave knob units
    // each), below closes it.
    // A DC sample keeps the test independent of the pitch change itself.
    std::vector<float> dc(16384, 0.5f);
    auto tailLevel = [&](int note, int keyTrack) {
        SamplerEngine engine;
        engine.SetHostSampleRate(44100.0);
        EngineConfig config = MakeEngineConfig((int)dc.size());
        config.bypassVoiceFilters = false;
        config.slots[0].filterBypass = false;
        config.slots[0].outputPan = 0;
        config.slots[0].rootKey = 17; // a wavetable's root: must NOT be the pivot
        config.slots[0].filterLpf = 30 * kFilterFineScale;
        config.slots[0].filterLpfReso = 0;
        config.slots[0].filterKeyToLpf = keyTrack;
        config.slots[0].envAttack = 0;
        config.slots[0].envSustain = 100;
        engine.SetConfig(config);
        engine.SetSlotSample(0, MakeSampleData(dc, 44100.0));
        engine.NoteOn(0, note, 127);
        // DC through a ladder: the settling speed IS the cutoff, so measure how
        // far the output has climbed after a fixed short time.
        std::vector<float> outL(16, 0.0f), outR(16, 0.0f);
        engine.RenderAdd(outL.data(), outR.data(), (int)outL.size());
        return (double)outL.back();
    };
    const int pivot = kLpfKeyTrackPivotNote;
    const double root = tailLevel(pivot, 100);
    const double twoUp = tailLevel(pivot + 24, 100);
    const double twoDown = tailLevel(pivot - 24, 100);
    const double offTwoUp = tailLevel(pivot + 24, 0);
    OXO_EXPECT(twoUp > root * 1.3);      // cutoff opened: settles faster
    OXO_EXPECT(twoDown < root * 0.7);    // cutoff closed: settles slower
    OXO_EXPECT_NEAR(offTwoUp, root, root * 0.02); // amount 0 = no tracking
}

OXO_TEST(EngineSpreadAlternatesByNoteOnOrder) {
    std::vector<float> data(100, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(100);
    config.slots[0].outputSpread = 50;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    // 1st note-on: hard LEFT.
    engine.NoteOn(0, 60);
    float oddL[128] = {}, oddR[128] = {};
    engine.RenderAdd(oddL, oddR, 128); // one-shot finishes at frame 100
    OXO_EXPECT_NEAR(oddL[0], 1.0f, 1e-5);
    OXO_EXPECT_NEAR(oddR[0], 0.0f, 1e-5);

    // 2nd note-on reuses the SAME (finished) pool voice, but note-on ORDER
    // decides the side: hard RIGHT.
    engine.NoteOn(0, 60);
    float evenL[1] = {}, evenR[1] = {};
    engine.RenderAdd(evenL, evenR, 1);
    OXO_EXPECT_NEAR(evenL[0], 0.0f, 1e-5);
    OXO_EXPECT_NEAR(evenR[0], 1.0f, 1e-5);

    // HardStop resets the parity: next note-on is odd (LEFT) again.
    engine.HardStop();
    engine.NoteOn(0, 60);
    float resetL[1] = {}, resetR[1] = {};
    engine.RenderAdd(resetL, resetR, 1);
    OXO_EXPECT_NEAR(resetL[0], 1.0f, 1e-5);
    OXO_EXPECT_NEAR(resetR[0], 0.0f, 1e-5);
}

OXO_TEST(EngineNegativeSpreadMirrorsSides) {
    std::vector<float> data(100, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(100);
    config.slots[0].outputSpread = -50;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    // 1st note-on: hard RIGHT (inverse of positive spread).
    engine.NoteOn(0, 60);
    float outL[1] = {}, outR[1] = {};
    engine.RenderAdd(outL, outR, 1);
    OXO_EXPECT_NEAR(outL[0], 0.0f, 1e-5);
    OXO_EXPECT_NEAR(outR[0], 1.0f, 1e-5);
}

OXO_TEST(EngineSpreadIsProgressive) {
    std::vector<float> data(100, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(100);
    config.slots[0].outputSpread = 20;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    // 1st note-on: pan 50 - 20 = 30, balance-law gains.
    engine.NoteOn(0, 60);
    float outL[1] = {}, outR[1] = {};
    engine.RenderAdd(outL, outR, 1);
    float gainL = 0.0f, gainR = 0.0f;
    PanGains(30, gainL, gainR);
    OXO_EXPECT_NEAR(outL[0], gainL, 1e-5);
    OXO_EXPECT_NEAR(outR[0], gainR, 1e-5);
}

OXO_TEST(EnginePostPanMutesOppositeSpreadSide) {
    std::vector<float> data(100, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(100);
    config.slots[0].outputSpread = 50;
    config.slots[0].outputPan = 0; // hard-left post stage
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    // 1st note-on: spread places it on LEFT, post-pan keeps it.
    engine.NoteOn(0, 60);
    float oddL[128] = {}, oddR[128] = {};
    engine.RenderAdd(oddL, oddR, 128);
    OXO_EXPECT_NEAR(oddL[0], 1.0f, 1e-5);
    OXO_EXPECT_NEAR(oddR[0], 0.0f, 1e-5);

    // 2nd note-on: spread places it on RIGHT, post-pan mutes it.
    engine.NoteOn(0, 60);
    float evenL[1] = {}, evenR[1] = {};
    engine.RenderAdd(evenL, evenR, 1);
    OXO_EXPECT_NEAR(evenL[0], 0.0f, 1e-5);
    OXO_EXPECT_NEAR(evenR[0], 0.0f, 1e-5);
}

OXO_TEST(EngineSpreadClampsToBipolarRange) {
    EngineConfig config;
    config.slots[0].outputSpread = 100; // legacy 0..100 preset value
    SamplerEngine engine;
    engine.SetConfig(config);
    OXO_EXPECT_EQ(engine.Config().slots[0].outputSpread, 50);
    config.slots[0].outputSpread = -80;
    engine.SetConfig(config);
    OXO_EXPECT_EQ(engine.Config().slots[0].outputSpread, -50);
}

OXO_TEST(EngineHardStopSilencesEverything) {
    std::vector<float> data(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(1000));
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.NoteOn(0, 60);
    engine.HardStop();
    float outL[2] = {};
    float outR[2] = {};
    engine.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[0], 0.0f, 1e-6);
    OXO_EXPECT_NEAR(outL[1], 0.0f, 1e-6);
}

OXO_TEST(EngineIgnoresSlotsWithoutSampleData) {
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(100)); // config says usable audio...
    // ...but no SetSlotSample: must stay silent, no crash.
    engine.NoteOn(0, 60);
    float outL[2] = {};
    float outR[2] = {};
    engine.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[0], 0.0f, 1e-6);
}

OXO_TEST(EngineLoadSlotSampleKillsVoicesAndResetsRegion) {
    std::vector<float> oldData(1000, 1.0f);
    std::vector<float> newRamp = MakeRamp(50);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].sampleStartSmpl = 100; // trimmed usable portion
    config.slots[0].sampleEndSmpl = 900;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(oldData, 44100.0));

    engine.NoteOn(0, 60);
    engine.LoadSlotSample(0, MakeSampleData(newRamp, 44100.0));

    // Old voice is gone; usable portion covers the whole new file.
    float outL[3] = {};
    float outR[3] = {};
    engine.RenderAdd(outL, outR, 3);
    OXO_EXPECT_NEAR(outL[0], 0.0f, 1e-6);
    OXO_EXPECT_EQ(engine.Config().slots[0].sampleStartSmpl, 0);
    OXO_EXPECT_EQ(engine.Config().slots[0].sampleEndSmpl, 50);

    engine.NoteOn(0, 60);
    float newL[3] = {};
    float newR[3] = {};
    engine.RenderAdd(newL, newR, 3);
    for (int i = 0; i < 3; ++i) {
        OXO_EXPECT_NEAR(newL[i], (float)i * kCenterGain, 1e-5);
    }
}

OXO_TEST(EngineReplaceSlotSampleAudioKeepsVoicesAuditionAndTrim) {
    std::vector<float> ones(1000, 1.0f);
    std::vector<float> halves(1000, 0.5f);
    std::vector<float> shorter(500, 0.25f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].sampleStartSmpl = 100;
    config.slots[0].sampleEndSmpl = 900;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60);
    float outL[3] = {};
    float outR[3] = {};
    engine.RenderAdd(outL, outR, 3);
    OXO_EXPECT_NEAR(outL[2], kCenterGain, 1e-5);

    // Same format: the running voice plays on from the new memory.
    engine.ReplaceSlotSampleAudio(0, 0, MakeSampleData(halves, 44100.0));
    float nextL[3] = {};
    float nextR[3] = {};
    engine.RenderAdd(nextL, nextR, 3);
    for (int i = 0; i < 3; ++i) OXO_EXPECT_NEAR(nextL[i], 0.5f * kCenterGain, 1e-5);
    OXO_EXPECT_EQ(engine.Config().slots[0].sampleStartSmpl, 100);
    OXO_EXPECT_EQ(engine.Config().slots[0].sampleEndSmpl, 900);

    // Another length: a full load (voices killed).
    engine.ReplaceSlotSampleAudio(0, 0, MakeSampleData(shorter, 44100.0));
    float goneL[3] = {};
    float goneR[3] = {};
    engine.RenderAdd(goneL, goneR, 3);
    OXO_EXPECT_NEAR(goneL[0], 0.0f, 1e-6);

    SamplerEngine audition;
    audition.SetHostSampleRate(44100.0);
    audition.SetConfig(MakeEngineConfig(1000));
    audition.SetSlotSample(0, MakeSampleData(ones, 44100.0));
    audition.StartAudition(0);
    float aL[4] = {};
    float aR[4] = {};
    audition.RenderAdd(aL, aR, 4);
    audition.ReplaceSlotSampleAudio(0, 0, MakeSampleData(halves, 44100.0));
    OXO_EXPECT(audition.AuditionActive());
    float bL[2] = {};
    float bR[2] = {};
    audition.RenderAdd(bL, bR, 2);
    OXO_EXPECT_NEAR(bL[0], 0.5f * kAuditionGain, 1e-6);
}

OXO_TEST(EngineLiveRegionEditAffectsRingingVoice) {
    std::vector<float> ramp = MakeRamp(100);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(100);
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));

    engine.NoteOn(0, 60);
    float outL[4] = {};
    float outR[4] = {};
    engine.RenderAdd(outL, outR, 4); // positions 0..3

    // END pulled down to 6% mid-note: the ringing voice must stop there
    // without waiting for a new note-on (S612-style live slider).
    config.slots[0].sampleEndPm = 60; // playEnd = 6
    engine.SetConfig(config);
    float liveL[4] = {};
    float liveR[4] = {};
    engine.RenderAdd(liveL, liveR, 4);
    OXO_EXPECT_NEAR(liveL[0], 4.0f * kCenterGain, 1e-5);
    OXO_EXPECT_NEAR(liveL[1], 5.0f * kCenterGain, 1e-5);
    OXO_EXPECT_NEAR(liveL[2], 0.0f, 1e-6); // past the new playEnd
    OXO_EXPECT_NEAR(liveL[3], 0.0f, 1e-6);
}

OXO_TEST(EngineLivePanAndLevelAffectRingingVoice) {
    const int sampleLength = kGainSettleFrames + 128;
    std::vector<float> ones((size_t)sampleLength, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(sampleLength);
    config.slots[0].outputPan = 50;
    config.slots[0].outputLevel = 100;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60);
    float baseL[1] = {};
    float baseR[1] = {};
    engine.RenderAdd(baseL, baseR, 1);
    OXO_EXPECT_NEAR(baseL[0], kCenterGain, 1e-5);
    OXO_EXPECT_NEAR(baseR[0], kCenterGain, 1e-5);

    // While the voice rings, move the slot mixer controls. The applied gain
    // ramps there through the smoother; assert after it has settled.
    config.slots[0].outputPan = 0;
    config.slots[0].outputLevel = 40;
    engine.SetConfig(config);

    std::vector<float> movedL((size_t)kGainSettleFrames, 0.0f);
    std::vector<float> movedR((size_t)kGainSettleFrames, 0.0f);
    engine.RenderAdd(movedL.data(), movedR.data(), kGainSettleFrames);
    OXO_EXPECT_NEAR(movedL[(size_t)kGainSettleFrames - 1], 0.4f * kCenterGain, 1e-5);
    OXO_EXPECT_NEAR(movedR[(size_t)kGainSettleFrames - 1], 0.0f, 1e-5);
}

// ---------------------------------------------------------------------------
// Held-slots mask (activity LEDs)
// ---------------------------------------------------------------------------

OXO_TEST(HeldSlotsMaskFollowsNoteOnOff) {
    std::vector<float> ones(2000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(2000));
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0);
    engine.NoteOn(0, 60);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1);
    engine.NoteOff(0, 60);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0); // released, no longer held
}

OXO_TEST(HeldSlotsMaskSurvivesSameNoteOverlap) {
    // The old event-counter LED leaked here: two overlapping note-ons on the
    // same key, then ONE off releases BOTH voices -> 2 on-events vs 1
    // off-event = LED stuck forever. The mask is derived state: clean.
    std::vector<float> ones(2000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(2000));
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60);
    engine.NoteOn(0, 60);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1);
    engine.NoteOff(0, 60);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0);
}

OXO_TEST(HeldSlotsMaskClearsWhenOneShotFinishesUnderHeldKey) {
    // A one-shot that plays out while the key is still down frees its voice
    // (the later note-off finds nothing) — another counter leak. The mask
    // reports "sound", so it clears at the finish.
    std::vector<float> ones(64, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(64));
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1);
    float outL[128] = {};
    float outR[128] = {};
    engine.RenderAdd(outL, outR, 128); // plays past the one-shot's end
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0);
    engine.NoteOff(0, 60); // stale off: still clean
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0);
}

OXO_TEST(HeldSlotsMaskClearsOnKillAllNotes) {
    std::vector<float> ones(2000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(2000));
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60);
    engine.NoteOn(0, 62); // two held notes; the old path sent ONE off/slot
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1);
    engine.KillAllNotes();
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0);
}

// ---------------------------------------------------------------------------
// Per-slot POLY / MONO
// ---------------------------------------------------------------------------

OXO_TEST(PolySlotStacksVoices) {
    std::vector<float> ones(4000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(4000)); // poly by default
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60);
    engine.NoteOn(0, 60); // second voice on the same key
    float outL[1] = {};
    float outR[1] = {};
    engine.RenderAdd(outL, outR, 1);
    // Two voices at center gain add up.
    OXO_EXPECT_NEAR(outL[0], 2.0f * kCenterGain, 1e-5);
}

OXO_TEST(MonoSlotPlaysOneVoiceOnly) {
    std::vector<float> ones(4000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(4000);
    config.slots[0].synthVoiceMode = kSynthVoiceModeMono;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    // Three overlapping triggers, same key and different keys: once the
    // retrigger fade tails are gone (5 ms), still one voice.
    engine.NoteOn(0, 60);
    engine.NoteOn(0, 60);
    engine.NoteOn(0, 64);
    float outL[512] = {};
    float outR[512] = {};
    engine.RenderAdd(outL, outR, 512);
    OXO_EXPECT_NEAR(outL[511], kCenterGain, 1e-5);
}

OXO_TEST(MonoSlotKillsLeftoverVoicesFromPolySwitch) {
    // Held keys in POLY, then MONO: the next trigger must leave exactly one
    // voice sounding, not the stack that was already ringing.
    std::vector<float> ones(4000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(4000);
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60);
    engine.NoteOn(0, 62);
    engine.NoteOn(0, 64);
    config.slots[0].synthVoiceMode = kSynthVoiceModeMono;
    engine.SetConfig(config);

    // The leftovers on voices 1 and 2 are killed outright; voice 0 itself is
    // handed over as one 5 ms fade tail (the mono retrigger path).
    engine.NoteOn(0, 65);
    float outL[512] = {};
    float outR[512] = {};
    engine.RenderAdd(outL, outR, 512);
    OXO_EXPECT(outL[0] < 2.0f * kCenterGain + 1e-4f); // new note + ONE tail
    OXO_EXPECT_NEAR(outL[511], kCenterGain, 1e-5);
}

OXO_TEST(MonoSlotNoteOffReleasesTheLastTrigger) {
    // Voice 0 is re-triggered in place, so its pool entry must carry the LAST
    // note: an off for it releases, and the stale first note must not.
    std::vector<float> ones(4000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(4000);
    config.slots[0].synthVoiceMode = kSynthVoiceModeMono;
    config.slots[0].envRelease = 0; // instant release
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60);
    engine.NoteOn(0, 64);
    engine.NoteOff(0, 60); // stale key: voice 0 now holds 64
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1);
    engine.NoteOff(0, 64);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0);
    // Only the 5 ms fade tail of the first note is left, then silence.
    float outL[512] = {};
    float outR[512] = {};
    engine.RenderAdd(outL, outR, 512);
    OXO_EXPECT_NEAR(outL[511], 0.0f, 1e-6);
}

OXO_TEST(MonoRetriggerFadesTheOldNoteInsteadOfCutting) {
    // A retrigger used to restart voice 0 in place: playhead, level and
    // filter state all stepped on one sample. Now the old note is copied to
    // a spare voice and faded over kMonoRetriggerFadeSeconds from its
    // current level while the new note starts clean.
    std::vector<float> ones(40000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(40000);
    config.slots[0].synthVoiceMode = kSynthVoiceModeMono;
    config.slots[0].envRelease = 100; // the tail must NOT take this release
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60);
    float warm[64] = {};
    engine.RenderAdd(warm, warm, 64);

    engine.NoteOn(0, 64);
    const int fadeFrames = (int)(kMonoRetriggerFadeSeconds * 44100.0); // 220
    float outL[512] = {};
    float outR[512] = {};
    engine.RenderAdd(outL, outR, 512);
    // First frame: new note at full level plus the tail still (almost) full.
    OXO_EXPECT_NEAR(outL[0], 2.0f * kCenterGain, 0.02f);
    // The tail falls linearly: no step anywhere, monotonic down to the new
    // note alone within the fade time.
    for (int i = 1; i < fadeFrames; ++i) {
        OXO_EXPECT(outL[i] <= outL[i - 1] + 1e-6f);
        OXO_EXPECT(outL[i - 1] - outL[i] < 2.0f * kCenterGain / (float)fadeFrames + 1e-4f);
    }
    OXO_EXPECT_NEAR(outL[fadeFrames + 2], kCenterGain, 1e-5);
    OXO_EXPECT_NEAR(outL[511], kCenterGain, 1e-5);
}

OXO_TEST(MonoRetriggerDuringReleaseFadesFromTheCurrentLevel) {
    // The user's case: RELEASE ringing, a new note comes in. The tail picks
    // up wherever the release had got to and finishes within the fade time;
    // the new note is unaffected by the stale note-off that follows.
    std::vector<float> ones(40000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(40000);
    config.slots[0].synthVoiceMode = kSynthVoiceModeMono;
    config.slots[0].envRelease = 50;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60);
    engine.NoteOff(0, 60);
    float warmL[2048] = {};
    float warmR[2048] = {};
    engine.RenderAdd(warmL, warmR, 2048); // well into the release
    const float releasing = warmL[2047];
    OXO_EXPECT(releasing > 0.0f && releasing < kCenterGain);

    engine.NoteOn(0, 64);
    engine.NoteOff(0, 60); // stale: must not touch the tail nor the new note
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1);
    float outL[512] = {};
    float outR[512] = {};
    engine.RenderAdd(outL, outR, 512);
    OXO_EXPECT_NEAR(outL[0], kCenterGain + releasing, 0.02f);
    OXO_EXPECT_NEAR(outL[511], kCenterGain, 1e-5);
}

OXO_TEST(PolyStealFadesTheStolenVoiceOnATail) {
    // All kVoicesPerSlot voices held on a constant sample; one more note-on
    // steals the oldest. It used to restart in place (level 1 -> 0 -> 1 with
    // a zeroed filter: a click). Now the stolen note is copied to a steal
    // tail and fades linearly over kMonoRetriggerFadeSeconds while the new
    // note starts on its index: the sum goes N+1 -> N with no step.
    std::vector<float> ones(40000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(40000);
    config.slots[0].envRelease = 100;
    config.slots[0].polyVoiceCount = kVoicesPerSlot; // use the whole pool
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    for (int i = 0; i < kVoicesPerSlot; ++i) engine.NoteOn(0, 60 + i);
    float warm[64] = {};
    engine.RenderAdd(warm, warm, 64);

    engine.NoteOn(0, 80); // steals note 60 (oldest held)
    const int fadeFrames = (int)(kMonoRetriggerFadeSeconds * 44100.0); // 220
    const float n = (float)kVoicesPerSlot * kCenterGain;
    float outL[512] = {};
    float outR[512] = {};
    engine.RenderAdd(outL, outR, 512);
    OXO_EXPECT_NEAR(outL[0], n + kCenterGain, 0.02f);
    for (int i = 1; i < fadeFrames; ++i) {
        OXO_EXPECT(outL[i] <= outL[i - 1] + 1e-5f);
        OXO_EXPECT(outL[i - 1] - outL[i] < kCenterGain / (float)fadeFrames + 1e-4f);
    }
    OXO_EXPECT_NEAR(outL[fadeFrames + 2], n, 1e-4);
    OXO_EXPECT_NEAR(outL[511], n, 1e-4);

    // The stolen note's late note-off finds nothing; the others still release.
    engine.NoteOff(0, 60);
    engine.NoteOff(0, 80);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1);
}

OXO_TEST(PolyVoiceCountCapsTheVoicesANoteOnMayUse) {
    // voice_count 2 on a 4-voice pool: the 3rd note steals the oldest of
    // the two (on a tail), voices 2..3 are never touched. A bad value
    // sanitizes to the default; MONO ignores the count.
    std::vector<float> ones(40000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(40000);
    config.slots[0].envRelease = 100;
    config.slots[0].polyVoiceCount = 2;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    for (int i = 0; i < 3; ++i) engine.NoteOn(0, 60 + i);
    float outL[512] = {};
    float outR[512] = {};
    engine.RenderAdd(outL, outR, 512);
    // 2 held + the stolen one fading: 3 at the first frame, 2 once the tail is gone.
    OXO_EXPECT_NEAR(outL[0], 3.0f * kCenterGain, 0.02f);
    OXO_EXPECT_NEAR(outL[511], 2.0f * kCenterGain, 1e-4);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1);
    // Note 60 was stolen: its note-off finds nothing; the other two release.
    for (int i = 0; i < 3; ++i) engine.NoteOff(0, 60 + i);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0);

    config.slots[0].polyVoiceCount = 7;
    engine.SetConfig(config);
    OXO_EXPECT_EQ(engine.Config().slots[0].polyVoiceCount, kPolyVoiceCountDefault);
    OXO_EXPECT_EQ(ClampPolyVoiceCount(kVoicesPerSlot), kVoicesPerSlot);
    OXO_EXPECT_EQ(ClampPolyVoiceCount(1), 1);
    OXO_EXPECT_EQ(ClampPolyVoiceCount(0), kPolyVoiceCountDefault);
}

OXO_TEST(PolyStealWithNoFreeTailRestartsInPlace) {
    // More steals than tails inside one fade: the extra steal falls back to
    // the in-place restart (no crash, the new note still plays).
    std::vector<float> ones(40000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(40000);
    config.slots[0].envRelease = 100;
    config.slots[0].polyVoiceCount = kVoicesPerSlot;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    for (int i = 0; i < kVoicesPerSlot + kStealTailVoicesPerSlot + 2; ++i) engine.NoteOn(0, 40 + i);
    float outL[64] = {};
    float outR[64] = {};
    engine.RenderAdd(outL, outR, 64);
    // kVoicesPerSlot new notes at full level + kStealTailVoicesPerSlot tails
    // starting their fade.
    OXO_EXPECT_NEAR(outL[0], (float)(kVoicesPerSlot + kStealTailVoicesPerSlot) * kCenterGain, 0.05f);
    OXO_EXPECT(outL[63] < outL[0]);
}

// ---------------------------------------------------------------------------
// Pitch bend (fixed +-7 semitones, MIDI norm routing)
// ---------------------------------------------------------------------------

OXO_TEST(PitchBendRatioFollowsTheWheel) {
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    engine.SetConfig(config); // MULTI, slot i on channel i+1

    OXO_EXPECT_NEAR((float)engine.PitchBendRatioForSlot(0), 1.0f, 1e-6);
    engine.PitchBend(0, 1.0); // channel 1 wheel fully up
    OXO_EXPECT_NEAR((float)engine.PitchBendRatioForSlot(0),
                    (float)std::pow(2.0, kPitchBendSemitones / 12.0), 1e-6);
    engine.PitchBend(0, -1.0);
    OXO_EXPECT_NEAR((float)engine.PitchBendRatioForSlot(0),
                    (float)std::pow(2.0, -kPitchBendSemitones / 12.0), 1e-6);
    // Out-of-range values are clamped, never extrapolated.
    engine.PitchBend(0, 4.0);
    OXO_EXPECT_NEAR((float)engine.PitchBendRatioForSlot(0),
                    (float)std::pow(2.0, kPitchBendSemitones / 12.0), 1e-6);
}

OXO_TEST(PitchBendIsOmni) {
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    engine.SetConfig(config);

    engine.PitchBend(1, 1.0); // any channel bends the one slot
    OXO_EXPECT(engine.PitchBendRatioForSlot(0) > 1.4);
}

OXO_TEST(PitchBendBendsRingingVoices) {
    // The wheel is pushed to the voices every render block, so a bend moved
    // mid-note changes the playback rate of the sounding voice.
    std::vector<float> ramp = MakeRamp(40000);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(40000));
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));

    engine.NoteOn(0, 60);
    std::vector<float> plainL(512, 0.0f), plainR(512, 0.0f);
    engine.RenderAdd(plainL.data(), plainR.data(), 512);
    const double plainRate = ((double)plainL[511] - (double)plainL[0]) / 511.0 / kCenterGain;

    engine.PitchBend(0, 1.0);
    std::vector<float> bentL(512, 0.0f), bentR(512, 0.0f);
    engine.RenderAdd(bentL.data(), bentR.data(), 512);
    const double bentRate = ((double)bentL[511] - (double)bentL[0]) / 511.0 / kCenterGain;

    OXO_EXPECT_NEAR((float)plainRate, 1.0f, 0.02f);
    OXO_EXPECT_NEAR((float)bentRate, (float)std::pow(2.0, kPitchBendSemitones / 12.0), 0.02f);
}

OXO_TEST(PitchBendResetsOnPresetLoad) {
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(1000));

    engine.PitchBend(0, 1.0);
    OXO_EXPECT(engine.PitchBendRatioForSlot(0) > 1.4);
    engine.ResetPitchBend();
    OXO_EXPECT_NEAR((float)engine.PitchBendRatioForSlot(0), 1.0f, 1e-6);
}

// ---------------------------------------------------------------------------
// Portamento (MONO, legato only; MULTI notes and the SINGLE pad path)
// ---------------------------------------------------------------------------

namespace {

// Mono slot on a long ramp sample: out[k] == floor(position) * kCenterGain, so
// the playback RATE (and thus the sounding pitch) is measurable.
EngineConfig MakePortamentoConfig(int sampleLength, int portamentoTime) {
    EngineConfig config = MakeEngineConfig(sampleLength);
    config.slots[0].synthVoiceMode = kSynthVoiceModeMono;
    config.slots[0].portamentoTime = portamentoTime;
    return config;
}

// Average source samples per output sample over the whole rendered block.
// Floor-quantized reads make a short window imprecise, so blocks are long.
double MeasuredRate(const std::vector<float> &out) {
    const size_t last = out.size() - 1;
    return ((double)out[last] - (double)out[0]) / (double)last / (double)kCenterGain;
}

std::vector<float> RenderMono(SamplerEngine &engine, int frames) {
    std::vector<float> outL((size_t)frames, 0.0f);
    std::vector<float> outR((size_t)frames, 0.0f);
    engine.RenderAdd(outL.data(), outR.data(), frames);
    return outL;
}

} // namespace

OXO_TEST(PortamentoLegatoKeepsThePlayheadAndGlidesFromTheOldPitch) {
    std::vector<float> ramp = MakeRamp(40000);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakePortamentoConfig(40000, 40));
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));

    engine.NoteOn(0, 60); // root: rate 1.0
    RenderMono(engine, 512);

    engine.NoteOn(0, 72); // legato, one octave up: target rate 2.0
    std::vector<float> glideStart = RenderMono(engine, 512);
    // The sample did NOT restart: reading continues from where it was.
    OXO_EXPECT(glideStart[0] > 500.0f * kCenterGain);
    // And it is still near the OLD pitch, not the new one.
    OXO_EXPECT(MeasuredRate(glideStart) < 1.3);
}

OXO_TEST(PortamentoReachesTheTargetPitch) {
    std::vector<float> ramp = MakeRamp(120000);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakePortamentoConfig(120000, 20)); // 0.08 s glide
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));

    engine.NoteOn(0, 60);
    RenderMono(engine, 256);
    engine.NoteOn(0, 72);
    // 10 time constants: the remaining offset is far below audibility.
    const int settleFrames = (int)(PortamentoKnobToSeconds(20) /
                                   kPortamentoTimeConstantDivisor * 44100.0 * 10.0);
    RenderMono(engine, settleFrames);
    OXO_EXPECT_NEAR((float)MeasuredRate(RenderMono(engine, 512)), 2.0f, 0.02f);
}

OXO_TEST(PortamentoTimeIsConstantWhateverTheInterval) {
    // RC lag on the pitch CV: a 1-semitone and a 12-semitone glide are the same
    // FRACTION of the way there after the same time (the big one just moves
    // faster) — the SH-101 behaviour, not a fixed rate in semitones/second.
    auto remainingFraction = [](int targetNote) {
        std::vector<float> ramp = MakeRamp(200000);
        SamplerEngine engine;
        engine.SetHostSampleRate(44100.0);
        engine.SetConfig(MakePortamentoConfig(200000, 60));
        engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));

        engine.NoteOn(0, 60);
        RenderMono(engine, 256);
        engine.NoteOn(0, targetNote);
        // One time constant in: ~63% covered whatever the interval.
        const int tauFrames = (int)(PortamentoKnobToSeconds(60) /
                                    kPortamentoTimeConstantDivisor * 44100.0);
        RenderMono(engine, tauFrames);
        const double targetRate = std::pow(2.0, (double)(targetNote - 60) / 12.0);
        const double rate = MeasuredRate(RenderMono(engine, 2048));
        // Remaining distance in semitones, as a fraction of the interval.
        return (12.0 * std::log2(rate / targetRate)) / (double)(60 - targetNote);
    };

    const double smallInterval = remainingFraction(61);
    const double bigInterval = remainingFraction(72);
    OXO_EXPECT_NEAR((float)smallInterval, (float)bigInterval, 0.05f);
}

OXO_TEST(PortamentoIgnoresDetachedNotes) {
    // Key released before the next one: SH-101 "auto" snaps instead of gliding,
    // so the sample retriggers from the start.
    std::vector<float> ramp = MakeRamp(40000);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakePortamentoConfig(40000, 40);
    config.slots[0].envRelease = 0; // instant release: the voice frees at once
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));

    engine.NoteOn(0, 60);
    RenderMono(engine, 512);
    engine.NoteOff(0, 60);
    RenderMono(engine, 8); // let the voice retire

    engine.NoteOn(0, 72);
    std::vector<float> after = RenderMono(engine, 512);
    OXO_EXPECT_NEAR(after[0], 0.0f, 1e-6);        // restarted
    OXO_EXPECT_NEAR((float)MeasuredRate(after), 2.0f, 0.02f); // at the new pitch
}

OXO_TEST(PortamentoOffRetriggersInstead) {
    std::vector<float> ramp = MakeRamp(40000);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakePortamentoConfig(40000, 0)); // knob 0 = bypassed
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));

    engine.NoteOn(0, 60);
    RenderMono(engine, 512);
    engine.NoteOn(0, 72);
    // Retriggered from the start: frame 0 is the new note (ramp 0) plus the
    // 5 ms fade tail of the old one (ramp ~512), so measure once the tail is
    // gone.
    RenderMono(engine, 256);
    std::vector<float> after = RenderMono(engine, 512);
    OXO_EXPECT_NEAR(after[0], 2.0f * 256.0f * kCenterGain, 2.0f); // pos 512 at 2x
    OXO_EXPECT_NEAR((float)MeasuredRate(after), 2.0f, 0.02f);
}

OXO_TEST(PortamentoGlidesKeyTrackingWithThePitch) {
    // KEY > LPF on a legato note: the cutoff follows the sounding pitch
    // through the same lag as the glide (one keyboard CV, SH-101 style) —
    // it neither stays at the first key nor steps to the new one.
    std::vector<float> ramp = MakeRamp(200000);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakePortamentoConfig(200000, 40);
    config.bypassVoiceFilters = false;
    config.slots[0].filterBypass = false;
    config.slots[0].rootKey = 60;
    config.slots[0].filterLpf = 30 * kFilterFineScale;
    config.slots[0].filterKeyToLpf = 50; // 1:1
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));

    engine.NoteOn(0, kLpfKeyTrackPivotNote); // at the pivot the cutoff IS the knob
    RenderMono(engine, 512);
    const double atRoot = engine.VoiceLpfEffectiveKnob(0, kMonoVoiceIndex);
    OXO_EXPECT_NEAR((float)atRoot, 30.0f, 0.01f);

    engine.NoteOn(0, kLpfKeyTrackPivotNote + 12); // legato, one octave up
    RenderMono(engine, 512);
    const double early = engine.VoiceLpfEffectiveKnob(0, kMonoVoiceIndex);
    const double target = 30.0 + kLpfKnobUnitsPerOctave;
    OXO_EXPECT(early > atRoot + 0.5);   // already moving...
    OXO_EXPECT(early < target - 0.5);   // ...but not there yet

    const int settleFrames = (int)(PortamentoKnobToSeconds(40) /
                                   kPortamentoTimeConstantDivisor * 44100.0 * 10.0);
    RenderMono(engine, settleFrames);
    OXO_EXPECT_NEAR((float)engine.VoiceLpfEffectiveKnob(0, kMonoVoiceIndex), (float)target, 0.05f);
}

namespace {

// LPF 60, ENV 30, a flat amp ADSR (sustain 100, long release) and ENV2 as
// given: where the cutoff sits tells which envelope the ENV knob follows.
EngineConfig MakeFilterEnvSourceConfig(int source, int env2Decay, int env2Sustain, int env2Release) {
    EngineConfig config = MakeEngineConfig(200000);
    config.bypassVoiceFilters = false;
    config.slots[0].filterBypass = false;
    config.slots[0].synthVoiceMode = kSynthVoiceModeMono;
    config.slots[0].filterLpf = 60 * kFilterFineScale;
    config.slots[0].filterEnv = 30 * kFilterFineScale;
    config.slots[0].envAttack = 0;
    config.slots[0].envSustain = 100;
    config.slots[0].envRelease = 100;
    config.slots[0].filterEnvSource = source;
    config.slots[0].env2Attack = 0;
    config.slots[0].env2Decay = env2Decay;
    config.slots[0].env2Sustain = env2Sustain;
    config.slots[0].env2Release = env2Release;
    return config;
}

} // namespace

OXO_TEST(EngineFilterEnvSourcePicksAmpEnv2OrInvertedEnv2) {
    std::vector<float> ramp = MakeRamp(200000);
    // {early, late} effective LPF knob: 64 frames after the note-on, then
    // 3 s in (ENV2 decay 50 = 0.5 s, long gone).
    auto cutoffs = [&](int source) {
        SamplerEngine engine;
        engine.SetHostSampleRate(44100.0);
        engine.SetConfig(MakeFilterEnvSourceConfig(source, 50, 0, 40));
        engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));
        engine.NoteOn(0, kLpfKeyTrackPivotNote, 127);
        RenderMono(engine, 64);
        const double early = engine.VoiceLpfEffectiveKnob(0, kMonoVoiceIndex);
        RenderMono(engine, 3 * 44100);
        return std::pair<double, double>(early, engine.VoiceLpfEffectiveKnob(0, kMonoVoiceIndex));
    };

    const auto amp = cutoffs(kFilterEnvSourceAmp); // flat amp sustain: LPF + ENV all along
    OXO_EXPECT_NEAR((float)amp.first, 90.0f, 0.1f);
    OXO_EXPECT_NEAR((float)amp.second, 90.0f, 0.1f);

    const auto env2 = cutoffs(kFilterEnvSourceEnv2); // opens, decays to sustain 0
    OXO_EXPECT_NEAR((float)env2.first, 90.0f, 1.0f);
    OXO_EXPECT_NEAR((float)env2.second, 60.0f, 0.1f);

    const auto inverted = cutoffs(kFilterEnvSourceEnv2Inverted); // closes, comes back
    OXO_EXPECT_NEAR((float)inverted.first, 30.0f, 1.0f);
    OXO_EXPECT_NEAR((float)inverted.second, 60.0f, 0.1f);
}

OXO_TEST(EngineFilterEnv2ReleasesWithTheNoteOff) {
    // ENV2 sustain 100, release 0: the note-off drops the cutoff back to the
    // knob at once while the amp's 8 s release is still ringing.
    std::vector<float> ramp = MakeRamp(200000);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeFilterEnvSourceConfig(kFilterEnvSourceEnv2, 50, 100, 0));
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));
    engine.NoteOn(0, kLpfKeyTrackPivotNote, 127);
    RenderMono(engine, 512);
    OXO_EXPECT_NEAR((float)engine.VoiceLpfEffectiveKnob(0, kMonoVoiceIndex), 90.0f, 0.1f);
    engine.NoteOff(0, kLpfKeyTrackPivotNote);
    RenderMono(engine, 64);
    OXO_EXPECT_NEAR((float)engine.VoiceLpfEffectiveKnob(0, kMonoVoiceIndex), 60.0f, 0.1f);
}

OXO_TEST(EngineFilterEnv2KnobsAreInertOnTheAmpSource) {
    // Every preset before ENV2 plays the amp source: whatever ENV2 holds, the
    // output is sample-identical.
    std::vector<float> ramp = MakeRamp(200000);
    auto render = [&](int env2Decay, int env2Sustain, int env2Release) {
        SamplerEngine engine;
        engine.SetHostSampleRate(44100.0);
        EngineConfig config = MakeFilterEnvSourceConfig(kFilterEnvSourceAmp, env2Decay, env2Sustain, env2Release);
        config.slots[0].envDecay = 40;
        config.slots[0].envSustain = 30;
        config.slots[0].envRelease = 30;
        config.slots[0].filterLpfReso = 60;
        engine.SetConfig(config);
        engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));
        engine.NoteOn(0, kLpfKeyTrackPivotNote, 90);
        std::vector<float> out = RenderMono(engine, 4096);
        engine.NoteOff(0, kLpfKeyTrackPivotNote);
        std::vector<float> tail = RenderMono(engine, 4096);
        out.insert(out.end(), tail.begin(), tail.end());
        return out;
    };
    const std::vector<float> a = render(0, 100, 0);
    const std::vector<float> b = render(90, 0, 90);
    OXO_EXPECT(a == b);
}

OXO_TEST(PortamentoNeedsMono) {
    std::vector<float> ramp = MakeRamp(40000);

    // POLY slot: legato stacks voices, no glide.
    {
        SamplerEngine engine;
        engine.SetHostSampleRate(44100.0);
        EngineConfig config = MakePortamentoConfig(40000, 40);
        config.slots[0].synthVoiceMode = kSynthVoiceModePoly;
        engine.SetConfig(config);
        engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));
        engine.NoteOn(0, 60);
        RenderMono(engine, 512);
        engine.NoteOn(0, 72);
        std::vector<float> after = RenderMono(engine, 4);
        // Two voices sound: the new one starts at position 0, the old keeps
        // going, so the sum is well above the old voice alone.
        OXO_EXPECT(after[0] > 500.0f * kCenterGain);
    }

}

OXO_TEST(PortamentoGlidesThePadPathInSingleMode) {
    // Oxo Drums: a LEGATO step (the next PadNoteOn before the previous off)
    // on a MONO pad slides to the PITCH lane's new offset (303 slide).
    std::vector<float> ramp = MakeRamp(40000);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakePortamentoConfig(40000, 40);
    config.voiceMode = kVoiceModeSingle;
    config.slots[0].key = 36;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));

    engine.PadNoteOn(0, 100, 0); // plays 60 against root 60: rate 1.0
    std::vector<float> first = RenderMono(engine, 512);
    const double baseRate = MeasuredRate(first); // pad level / velocity scale it
    engine.PadNoteOn(0, 100, 12); // legato, one octave up: target rate 2.0
    engine.PadNoteOff(0, 0);      // the previous step's off: the pool moved on
    std::vector<float> glideStart = RenderMono(engine, 512);
    OXO_EXPECT(glideStart[0] > first[511]);                // no restart
    OXO_EXPECT(MeasuredRate(glideStart) < 1.3 * baseRate); // still near the old pitch
    OXO_EXPECT(MeasuredRate(glideStart) > baseRate);       // ...and moving up
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1); // the old off missed it
    engine.PadNoteOff(0, 12);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0);
}

// ---------------------------------------------------------------------------
// MIDI activity mask (slot activity indicator): note GATES, not sound
// ---------------------------------------------------------------------------

OXO_TEST(MidiActivityMaskFollowsNoteGate) {
    std::vector<float> ones(2000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(2000));
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    OXO_EXPECT((engine.MidiActivityMask().Word(0) & 1) == 0);
    engine.NoteOn(0, 60);
    OXO_EXPECT(engine.MidiActivityMask().Word(0) & 1);
    engine.NoteOff(0, 60);
    OXO_EXPECT((engine.MidiActivityMask().Word(0) & 1) == 0);
}

OXO_TEST(MidiActivityMaskLightsEmptySlot) {
    // The reported bug: no sample (or a cleared slot) meant no voice, so the
    // old pool-derived mask stayed dark even though the notes arrive.
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(0); // slot 0 has no usable audio
    engine.SetConfig(config);

    engine.NoteOn(0, 60);
    OXO_EXPECT(engine.MidiActivityMask().Word(0) & 1);
    engine.NoteOff(0, 60);
    OXO_EXPECT((engine.MidiActivityMask().Word(0) & 1) == 0);
}

OXO_TEST(MidiActivityMaskHoldsThroughFinishedOneShot) {
    // The other half of the bug: a short one-shot frees its voice long before
    // the key comes up, so the bar blinked for a fraction of a poll interval.
    std::vector<float> ones(64, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(64));
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60);
    float outL[128] = {};
    float outR[128] = {};
    engine.RenderAdd(outL, outR, 128); // plays past the one-shot's end
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0); // no sound left
    OXO_EXPECT(engine.MidiActivityMask().Word(0) & 1); // key still down
    engine.NoteOff(0, 60);
    OXO_EXPECT((engine.MidiActivityMask().Word(0) & 1) == 0);
}

OXO_TEST(MidiActivityMaskRespectsMuteAndSolo) {
    std::vector<float> ones(2000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(2000);
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60);
    OXO_EXPECT(engine.MidiActivityMask().Word(0) & 1);

    // Muting while the note is held goes dark: the slot is not listening.
    config.slots[0].mute = true;
    engine.SetConfig(config);
    OXO_EXPECT((engine.MidiActivityMask().Word(0) & 1) == 0);

    config.slots[0].mute = false;
    engine.SetConfig(config);
    OXO_EXPECT(engine.MidiActivityMask().Word(0) & 1);
}

#if kSlotCount > 1
OXO_TEST(MidiActivityMaskFollowsChannelAndKeyEdits) {
    std::vector<float> ones(2000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(2000);
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60); // channel 1 = slot 0 in MULTI
    OXO_EXPECT(engine.MidiActivityMask().Word(0) & 1);

    // Moving slot 1 onto channel 1 lights it as well (derived from config).
    config.slots[1].channel = 1;
    engine.SetConfig(config);
    OXO_EXPECT_EQ(engine.MidiActivityMask().Word(0), 1 | 2);

    // SINGLE routes by key, omni: only the slot whose KEY is 60.
    config.voiceMode = kVoiceModeSingle;
    config.slots[0].key = 62;
    config.slots[1].key = 60;
    engine.SetConfig(config);
    OXO_EXPECT_EQ(engine.MidiActivityMask().Word(0), (std::uint64_t)2);
}
#endif

OXO_TEST(MidiActivityMaskClearsOnKillAllNotes) {
    std::vector<float> ones(2000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(2000));
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60);
    engine.NoteOn(0, 62);
    OXO_EXPECT(engine.MidiActivityMask().Word(0) & 1);
    engine.KillAllNotes();
    OXO_EXPECT((engine.MidiActivityMask().Word(0) & 1) == 0);
}

OXO_TEST(MidiActivityMaskLightsSlotPreview) {
    std::vector<float> ones(2000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(2000));
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.TriggerSlot(0, 60);
    OXO_EXPECT(engine.MidiActivityMask().Word(0) & 1);
    engine.ReleaseSlot(0, 60);
    OXO_EXPECT((engine.MidiActivityMask().Word(0) & 1) == 0);
}

OXO_TEST(ConfigBufferDecodeRoundTrip) {
    // Encode by hand in the documented layout, decode, spot-check fields.
    std::int32_t values[kConfigBufferCount] = {};
    values[0] = 1; // single mode
    values[1] = -12; // master output dB
    for (int slot = 0; slot < kSlotCount; ++slot) {
        std::int32_t *v = values + kConfigHeaderCount + slot * kConfigSlotFieldCount;
        v[0] = 15000;          // sampleLengthSmpl
        v[1] = 400;            // sampleStartSmpl
        v[2] = 15000;          // sampleEndSmpl
        v[3] = 209;            // sampleStartPm
        v[4] = 916;            // sampleEndPm
        v[5] = 563;            // sampleLoopPm
        v[9] = 3;              // sampleGainDb
        v[10] = 1;             // loopMode forward
        v[11] = 32;            // loopCrossfadePerc
        v[13] = 0;             // mute
        v[15] = 60;            // rootKey
        v[22] = 1;             // lfoTarget = LPF
        v[23] = 1;             // lfoPhaseMode = FREE
        v[24] = 25;            // filterHpf
        v[25] = 40;            // filterGain
        v[26] = 800;           // filterLpf (x10)
        v[27] = 57;            // filterVelToEnv
        v[28] = 11;            // filterHpfReso
        v[29] = 12;            // filterLpfReso
        v[30] = 0;             // envAttack
        v[31] = 18;            // envRelease
        v[32] = 23;            // outputSpread
        v[33] = 69;            // outputPan
        v[34] = 100;           // outputLevel
        v[35] = slot + 1;      // channel
        v[36] = 60 + slot;     // key
        v[37] = 63;            // velToLevel
        v[38] = 0;             // synthVoiceMode poly
        v[39] = 44;            // portamentoTime
        v[51] = 4;             // polyVoiceCount
        v[70] = 2;             // filterEnvSource = -ENV2
        v[71] = 7;             // env2Attack
        v[72] = 33;            // env2Decay
        v[73] = 44;            // env2Sustain
        v[74] = 55;            // env2Release
        v[76] = -45;           // eqGainDeciDb
    }

    EngineConfig config;
    OXO_EXPECT(DecodeConfigBuffer(values, kConfigBufferCount, config));
    OXO_EXPECT_EQ(kConfigFilterEnvSourceField, 70);
    OXO_EXPECT_EQ(config.slots[0].filterEnvSource, (int)kFilterEnvSourceEnv2Inverted);
    OXO_EXPECT_EQ(config.slots[0].env2Attack, 7);
    OXO_EXPECT_EQ(config.slots[0].env2Decay, 33);
    OXO_EXPECT_EQ(config.slots[0].env2Sustain, 44);
    OXO_EXPECT_EQ(config.slots[0].env2Release, 55);
    OXO_EXPECT_EQ(config.slots[0].eqGainDeciDb, -45);
    OXO_EXPECT_EQ(config.slots[0].polyVoiceCount, 4);
    OXO_EXPECT_EQ(config.voiceMode, (int)kVoiceModeSingle);
    OXO_EXPECT_EQ(config.masterOutputDb, -12);
    OXO_EXPECT_EQ(config.slots[0].sampleStartPm, 209);
    OXO_EXPECT_EQ(config.slots[0].sampleGainDb, 3);
    OXO_EXPECT_EQ(config.slots[0].loopMode, (int)kLoopModeForward);
    OXO_EXPECT_EQ(config.slots[0].loopCrossfadePerc, 32);
    OXO_EXPECT_EQ(config.slots[0].lfoTarget, (int)kLfoTargetLpf);
    OXO_EXPECT_EQ(config.slots[0].lfoPhaseMode, (int)kLfoPhaseModeFree);
    OXO_EXPECT(!config.slots[0].mute);
    OXO_EXPECT_EQ(config.slots[0].channel, 1);
    OXO_EXPECT_EQ(config.slots[0].key, 60);
    OXO_EXPECT_EQ(config.slots[0].outputPan, 69);
    OXO_EXPECT_EQ(config.slots[0].filterHpf, 25);
    OXO_EXPECT_EQ(config.slots[0].filterGain, 40);
    OXO_EXPECT_EQ(config.slots[0].filterLpf, 800);
    OXO_EXPECT_EQ(config.slots[0].filterVelToEnv, 57);
    OXO_EXPECT_EQ(config.slots[0].filterHpfReso, 11);
    OXO_EXPECT_EQ(config.slots[0].filterLpfReso, 12);
    OXO_EXPECT_EQ(config.slots[0].velToLevel, 63);
    OXO_EXPECT_EQ(config.slots[0].synthVoiceMode, (int)kSynthVoiceModePoly);
    OXO_EXPECT_EQ(config.slots[0].portamentoTime, 44);

    // Malformed sizes are rejected.
    OXO_EXPECT(!DecodeConfigBuffer(values, kConfigBufferCount - 1, config));
    OXO_EXPECT(!DecodeConfigBuffer(nullptr, kConfigBufferCount, config));
}

OXO_TEST(ConfigBufferDecodedValuesSanitizeThroughSetConfig) {
    std::int32_t values[kConfigBufferCount] = {};
    values[0] = 99; // invalid voice mode -> engine keeps it (routing treats non-multi as single)
    values[1] = 99; // clamps to +12 dB
    std::int32_t *v = values + kConfigHeaderCount;
    v[0] = 1000; // length
    v[2] = 5000; // end beyond length -> clamps to 1000
    v[9] = 99;   // sample gain clamps to +12 dB
    v[10] = 7;   // invalid loop mode -> off

    EngineConfig config;
    OXO_EXPECT(DecodeConfigBuffer(values, kConfigBufferCount, config));
    SamplerEngine engine;
    engine.SetConfig(config);
    OXO_EXPECT_EQ(engine.Config().masterOutputDb, 12);
    OXO_EXPECT_EQ(engine.Config().slots[0].sampleEndSmpl, 1000);
    OXO_EXPECT_EQ(engine.Config().slots[0].sampleGainDb, 12);
    OXO_EXPECT_EQ(engine.Config().slots[0].loopMode, (int)kLoopModeOff);
    OXO_EXPECT_EQ(engine.Config().slots[0].channel, 1); // 0 clamps to 1
}

OXO_TEST(EngineRandomStartIsDeterministicWithSeed) {
    std::vector<float> ramp = MakeRamp(1000);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].randomStartPerc = 100;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));
    engine.SeedRandom(42);

    engine.NoteOn(0, 60);
    float outL[1] = {};
    float outR[1] = {};
    engine.RenderAdd(outL, outR, 1);
    const float first = outL[0];
    OXO_EXPECT(first > 0.0f); // start moved toward play_end

    // Same seed -> same start.
    engine.HardStop();
    engine.SeedRandom(42);
    engine.NoteOn(0, 60);
    float againL[1] = {};
    float againR[1] = {};
    engine.RenderAdd(againL, againR, 1);
    OXO_EXPECT_NEAR(againL[0], first, 1e-6);
}

// ---------------------------------------------------------------------------
// Raw audition (LOAD dialog preview)
// ---------------------------------------------------------------------------

OXO_TEST(AuditionPlaysRawFileIgnoringSlotSynthSettings) {
    std::vector<float> ramp = MakeRamp(16);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    // Settings that would mangle normal playback: trimmed region, loop,
    // slow attack, pitch shift, low level, hard-left pan, mute.
    EngineConfig config = MakeEngineConfig(16);
    config.slots[0].sampleStartPm = 500;
    config.slots[0].sampleEndPm = 750;
    config.slots[0].loopMode = kLoopModeForward;
    config.slots[0].envAttack = 100;
    config.slots[0].octave = 2;
    config.slots[0].coarse = 7;
    config.slots[0].outputLevel = 10;
    config.slots[0].outputPan = 0;
    config.slots[0].mute = true;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));

    engine.StartAudition(0);
    OXO_EXPECT(engine.AuditionActive());
    float outL[20] = {};
    float outR[20] = {};
    engine.RenderAdd(outL, outR, 20);
    for (int i = 0; i < 16; ++i) {
        OXO_EXPECT_NEAR(outL[i], (float)i * kAuditionGain, 1e-5);
        OXO_EXPECT_NEAR(outR[i], (float)i * kAuditionGain, 1e-5);
    }
    // One-shot: whole file exactly once, then silence.
    OXO_EXPECT_NEAR(outL[16], 0.0f, 1e-6);
    OXO_EXPECT(!engine.AuditionActive());
}

// A stereo file is interleaved: the audition must step one FRAME (two
// values) per output sample, or it plays at half speed as mono.
OXO_TEST(AuditionReadsStereoFramesAtFullSpeed) {
    const int frames = 16;
    std::vector<float> interleaved((size_t)frames * 2);
    for (int i = 0; i < frames; ++i) {
        interleaved[(size_t)i * 2] = (float)i;            // L = frame index
        interleaved[(size_t)i * 2 + 1] = (float)(100 + i); // R = 100 + frame index
    }
    SampleData sample = MakeSampleData(interleaved, 44100.0);
    sample.length = frames;
    sample.channels = 2;
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(frames));
    engine.SetSlotSample(0, sample);

    engine.StartAudition(0);
    float outL[20] = {};
    float outR[20] = {};
    engine.RenderAdd(outL, outR, 20);
    for (int i = 0; i < frames; ++i) {
        OXO_EXPECT_NEAR(outL[i], (float)i * kAuditionGain, 1e-4);
        OXO_EXPECT_NEAR(outR[i], (float)(100 + i) * kAuditionGain, 1e-4);
    }
    OXO_EXPECT_NEAR(outL[16], 0.0f, 1e-6);
    OXO_EXPECT(!engine.AuditionActive());
}

OXO_TEST(AuditionCompensatesFileRate) {
    std::vector<float> ramp = MakeRamp(100);
    SamplerEngine engine;
    engine.SetHostSampleRate(48000.0);
    engine.SetConfig(MakeEngineConfig(100));
    engine.SetSlotSample(0, MakeSampleData(ramp, 24000.0)); // half rate -> step 0.5

    engine.StartAudition(0);
    float outL[4] = {};
    float outR[4] = {};
    engine.RenderAdd(outL, outR, 4);
    OXO_EXPECT_NEAR(outL[0], 0.0f * kAuditionGain, 1e-6);
    OXO_EXPECT_NEAR(outL[2], 1.0f * kAuditionGain, 1e-6);
    OXO_EXPECT_NEAR(outL[3], 1.5f * kAuditionGain, 1e-6); // Hermite, like a HIFI pad, not a nearest read
}

OXO_TEST(AuditionStopsImmediately) {
    std::vector<float> data(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(1000));
    engine.SetSlotSample(0, MakeSampleData(data, 44100.0));

    engine.StartAudition(0);
    float outL[4] = {};
    float outR[4] = {};
    engine.RenderAdd(outL, outR, 4);
    OXO_EXPECT(engine.AuditionActive());

    engine.StopAudition();
    OXO_EXPECT(!engine.AuditionActive());
    float tailL[4] = {};
    float tailR[4] = {};
    engine.RenderAdd(tailL, tailR, 4);
    OXO_EXPECT_NEAR(tailL[0], 0.0f, 1e-6); // no release tail
}

// Audio editor MIDI capture: an octave up reads the range at twice the speed
// (Hermite, exact on a linear ramp), stops at the range end.
OXO_TEST(AuditionTransposedReadsRangeAtRate) {
    std::vector<float> ramp = MakeRamp(100);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(100));
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));

    engine.StartAudition(0, 10, 30, 0, 2.0);
    OXO_EXPECT_NEAR((float)engine.AuditionPlayheadPosition(), 10.0f, 1e-6);
    float outL[16] = {};
    float outR[16] = {};
    engine.RenderAdd(outL, outR, 16);
    for (int i = 0; i < 10; ++i) {
        OXO_EXPECT_NEAR(outL[i], (float)(10 + 2 * i) * kAuditionGain, 1e-4);
        OXO_EXPECT_NEAR(outR[i], outL[i], 1e-6);
    }
    OXO_EXPECT_NEAR(outL[10], 0.0f, 1e-6);
    OXO_EXPECT(!engine.AuditionActive());
    OXO_EXPECT_NEAR((float)engine.AuditionPlayheadPosition(), -1.0f, 1e-6);
}

// Editor Loop: the range wraps at its end and keeps going until released.
OXO_TEST(AuditionLoopWrapsAtRangeEnd) {
    std::vector<float> ramp = MakeRamp(100);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(100));
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));

    engine.StartAudition(0, 10, 14, 0, 1.0, /*loop=*/true);
    float outL[10] = {};
    float outR[10] = {};
    engine.RenderAdd(outL, outR, 10);
    const float expected[10] = {10, 11, 12, 13, 10, 11, 12, 13, 10, 11};
    for (int i = 0; i < 10; ++i) OXO_EXPECT_NEAR(outL[i], expected[i] * kAuditionGain, 1e-5);
    OXO_EXPECT(engine.AuditionActive());
    engine.StopAudition();
    OXO_EXPECT(!engine.AuditionActive());
}

// Note-off of a MIDI-played audition fades over kAuditionReleaseSeconds
// instead of cutting; StopAudition keeps its dead cut (test above).
OXO_TEST(AuditionReleaseFadesOut) {
    std::vector<float> ones(4000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(4000));
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.StartAudition(0, 0, 4000, 0, 1.5);
    float outL[8] = {};
    float outR[8] = {};
    engine.RenderAdd(outL, outR, 8);
    engine.ReleaseAudition();
    OXO_EXPECT(engine.AuditionActive());
    const int fadeFrames = (int)(kAuditionReleaseSeconds * 44100.0);
    std::vector<float> tailL((size_t)fadeFrames + 8, 0.0f), tailR((size_t)fadeFrames + 8, 0.0f);
    engine.RenderAdd(tailL.data(), tailR.data(), fadeFrames + 8);
    OXO_EXPECT_NEAR(tailL[0], kAuditionGain, 1e-4);
    OXO_EXPECT(tailL[fadeFrames / 2] > 0.3f && tailL[fadeFrames / 2] < 0.7f);
    OXO_EXPECT_NEAR(tailL[(size_t)fadeFrames + 4], 0.0f, 1e-6);
    OXO_EXPECT(!engine.AuditionActive());
}

OXO_TEST(AuditionRestartReplacesAndLoadStopsIt) {
    std::vector<float> ones(1000, 1.0f);
    std::vector<float> ramp = MakeRamp(1000);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(1000));
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.StartAudition(0);
    float outL[8] = {};
    float outR[8] = {};
    engine.RenderAdd(outL, outR, 8);

    // Restart rewinds to the file start (single audition, latest wins).
    engine.StartAudition(0);
    float againL[2] = {};
    float againR[2] = {};
    engine.RenderAdd(againL, againR, 2);
    OXO_EXPECT_NEAR(againL[0], 1.0f * kAuditionGain, 1e-6);

    // Loading a new sample into the auditioned slot stops the audition
    // (old memory may be freed right after the swap).
    engine.LoadSlotSample(0, MakeSampleData(ramp, 44100.0));
    OXO_EXPECT(!engine.AuditionActive());
}

OXO_TEST(AuditionMonitorGainScalesAndAppliesMidPreview) {
    std::vector<float> ones(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(1000));
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.SetAuditionMonitorGain(0.5f);
    engine.StartAudition(0);
    float outL[2] = {};
    float outR[2] = {};
    engine.RenderAdd(outL, outR, 2);
    OXO_EXPECT_NEAR(outL[0], kAuditionGain * 0.5f, 1e-6);
    OXO_EXPECT_NEAR(outR[0], kAuditionGain * 0.5f, 1e-6);

    // Moving MONITOR lands on the preview already playing (no restart).
    engine.SetAuditionMonitorGain(0.25f);
    float nextL[2] = {};
    float nextR[2] = {};
    engine.RenderAdd(nextL, nextR, 2);
    OXO_EXPECT_NEAR(nextL[0], kAuditionGain * 0.25f, 1e-6);

    // Out-of-range values clamp; silence stays silent but keeps playing.
    engine.SetAuditionMonitorGain(-1.0f);
    float mutedL[2] = {};
    float mutedR[2] = {};
    engine.RenderAdd(mutedL, mutedR, 2);
    OXO_EXPECT_NEAR(mutedL[0], 0.0f, 1e-6);
    OXO_EXPECT(engine.AuditionActive());

    engine.SetAuditionMonitorGain(4.0f);
    float unityL[2] = {};
    float unityR[2] = {};
    engine.RenderAdd(unityL, unityR, 2);
    OXO_EXPECT_NEAR(unityL[0], kAuditionGain, 1e-6);
}

OXO_TEST(AuditionMonitorGainSurvivesStartAndDoesNotTouchVoices) {
    std::vector<float> ones(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    // MONITOR is listening level, not document state: a fresh audition keeps
    // it, and a normal voice is never scaled by it.
    engine.SetAuditionMonitorGain(0.5f);
    engine.StartAudition(0);
    float auditionL[2] = {};
    float auditionR[2] = {};
    engine.RenderAdd(auditionL, auditionR, 2);
    OXO_EXPECT_NEAR(auditionL[0], kAuditionGain * 0.5f, 1e-6);

    engine.StopAudition();
    engine.NoteOn(0, 60, 127);
    float voiceL[2] = {};
    float voiceR[2] = {};
    engine.RenderAdd(voiceL, voiceR, 2);
    OXO_EXPECT(voiceL[0] > kAuditionGain * 0.5f);
}

OXO_TEST(AuditionEmptySlotDoesNotStart) {
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(0));
    engine.StartAudition(0);
    OXO_EXPECT(!engine.AuditionActive());
    engine.StartAudition(-1);
    OXO_EXPECT(!engine.AuditionActive());
}

// ---------------------------------------------------------------------------
// Individual outputs (MASTER + OUT 1..7)
// ---------------------------------------------------------------------------

#if kSlotCount > 1
namespace {

// Two slots on channels 1/2 sharing one full-scale sample, ready to be routed
// to different buses.
EngineConfig MakeTwoSlotOutputConfig(int sampleLength) {
    EngineConfig config = MakeEngineConfig(sampleLength);
    SlotConfig &second = config.slots[1];
    second.sampleLengthSmpl = sampleLength;
    second.sampleStartSmpl = 0;
    second.sampleEndSmpl = sampleLength;
    second.envAttack = 0;
    second.envRelease = 0;
    second.outputPan = 50;
    second.outputSpread = 0;
    second.outputLevel = 100;
    return config;
}

struct BusBuffers {
    std::vector<float> left[kOutputBusCount];
    std::vector<float> right[kOutputBusCount];
    StereoOutput outputs[kOutputBusCount];

    explicit BusBuffers(int frames) {
        for (int bus = 0; bus < kOutputBusCount; ++bus) {
            left[bus].assign((size_t)frames, 0.0f);
            right[bus].assign((size_t)frames, 0.0f);
            outputs[bus].left = left[bus].data();
            outputs[bus].right = right[bus].data();
        }
    }
};

} // namespace
#endif

#if kSlotCount > 1
OXO_TEST(SlotOutputRoutesToItsIndividualBus) {
    std::vector<float> ones(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeTwoSlotOutputConfig(1000);
    config.slots[0].output = kOutputMaster;
    config.slots[1].output = 3; // OUT 3
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));
    engine.SetSlotSample(1, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60, 127); // slot 0 -> MASTER
    engine.NoteOn(1, 60, 127); // slot 1 -> OUT 3

    BusBuffers buses(4);
    engine.RenderAdd(buses.outputs, kOutputBusCount, 4);

    OXO_EXPECT(buses.left[kOutputMaster][0] > 0.0f);
    OXO_EXPECT(buses.left[3][0] > 0.0f);
    // Nothing bleeds into the buses nobody was routed to.
    OXO_EXPECT_NEAR(buses.left[1][0], 0.0f, 1e-9);
    OXO_EXPECT_NEAR(buses.left[2][0], 0.0f, 1e-9);
    OXO_EXPECT_NEAR(buses.left[4][0], 0.0f, 1e-9);
    OXO_EXPECT_NEAR(buses.left[5][0], 0.0f, 1e-9);
}
#endif

#if kSlotCount > 1
OXO_TEST(BypassIndividualOutsFoldsEverythingToMaster) {
    std::vector<float> ones(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeTwoSlotOutputConfig(1000);
    config.slots[0].output = 1;
    config.slots[1].output = 5;
    config.bypassIndividualOuts = true;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));
    engine.SetSlotSample(1, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60, 127);
    engine.NoteOn(1, 60, 127);

    BusBuffers buses(4);
    engine.RenderAdd(buses.outputs, kOutputBusCount, 4);

    OXO_EXPECT(buses.left[kOutputMaster][0] > 0.0f);
    for (int bus = 1; bus < kOutputBusCount; ++bus) {
        OXO_EXPECT_NEAR(buses.left[bus][0], 0.0f, 1e-9);
    }
    // The per-slot routing is a document value: bypass must not rewrite it.
    OXO_EXPECT_EQ(engine.Config().slots[0].output, 1);
    OXO_EXPECT_EQ(engine.Config().slots[1].output, 5);
}
#endif

// OXO DRUMS mixer: a TRACK pad (output 0) follows its engine's output and
// level; a pad on OUT n skips the engine level.
OXO_TEST(TrackPadsFollowEngineOutputAndLevelDirectOutsSkipIt) {
    std::vector<float> ones(100, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(100);
    config.slots[1] = config.slots[0];
    config.slots[0].output = kOutputMaster; // TRACK
    config.slots[1].output = 2;
    config.engineOutput[0] = 4;
    config.engineLevelDb[0] = -6;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));
    engine.SetSlotSample(1, MakeSampleData(ones, 44100.0));

    engine.PadNoteOn(0, 127);
    engine.PadNoteOn(1, 127);
    float left[kOutputBusCount] = {};
    float right[kOutputBusCount] = {};
    StereoOutput outputs[kOutputBusCount];
    for (int bus = 0; bus < kOutputBusCount; ++bus) outputs[bus] = StereoOutput{&left[bus], &right[bus]};
    engine.RenderAdd(outputs, kOutputBusCount, 1);

    const float trimmed = (float)std::pow(10.0, -6.0 / 20.0);
    OXO_EXPECT(left[2] > 0.0f);
    OXO_EXPECT_NEAR(left[kOutputMaster], 0.0f, 1e-9);
    OXO_EXPECT_NEAR(left[4], left[2] * trimmed, 1e-5);
}

// Every bus of a routed render, `frames` long (RenderTo fills them).
struct TrackEqBuses {
    std::vector<float> left[kOutputBusCount];
    std::vector<float> right[kOutputBusCount];

    void RenderTo(SamplerEngine &engine, int frames) {
        StereoOutput outputs[kOutputBusCount];
        for (int bus = 0; bus < kOutputBusCount; ++bus) {
            left[bus].assign((size_t)frames, 0.0f);
            right[bus].assign((size_t)frames, 0.0f);
            outputs[bus] = StereoOutput{left[bus].data(), right[bus].data()};
        }
        engine.RenderAdd(outputs, kOutputBusCount, frames);
    }
};

// OXO DRUMS track EQ: the engine's EQ shapes its TRACK pads (on the
// engine's bus), a pad on OUT n skips it; OFF = no change at all.
OXO_TEST(TrackEqShapesTrackPadsOnlyDirectOutsSkipIt) {
    const int frames = 4096;
    std::vector<float> ones((std::size_t)frames, 1.0f);
    auto render = [&](bool eqOn) {
        SamplerEngine engine;
        engine.SetHostSampleRate(44100.0);
        EngineConfig config = MakeEngineConfig(frames);
        config.slots[1] = config.slots[0];
        config.slots[0].output = kOutputMaster; // TRACK
        config.slots[1].output = 2;
        config.engineOutput[0] = 4;
        config.engineEq[0].on = eqOn;
        config.engineEq[0].gainDeciDb = -60; // output gain only: -6 dB once glided
        engine.SetConfig(config);
        engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));
        engine.SetSlotSample(1, MakeSampleData(ones, 44100.0));
        engine.PadNoteOn(0, 127);
        engine.PadNoteOn(1, 127);
        TrackEqBuses buses;
        buses.RenderTo(engine, frames);
        return buses;
    };
    const TrackEqBuses off = render(false);
    const TrackEqBuses on = render(true);
    const std::size_t tail = (std::size_t)frames - 100;
    OXO_EXPECT(off.left[4][tail] > 0.0f);
    OXO_EXPECT_NEAR(off.left[4][tail], off.left[2][tail], 1e-6);
    OXO_EXPECT_NEAR(on.left[2][tail], off.left[2][tail], 1e-9);
    OXO_EXPECT_NEAR(on.left[4][tail], off.left[4][tail] * (float)std::pow(10.0, -6.0 / 20.0), 1e-4);
    OXO_EXPECT_NEAR(on.left[kOutputMaster][tail], 0.0f, 1e-9);
}

// The analyzer follows the track EQ while the mixer's EQ shows it: the
// engine's TRACK sum before / after the EQ, not the selected pad.
OXO_TEST(AnalyzerTapsTheTrackEqBusWhenAsked) {
    const int frames = 2048;
    std::vector<float> ones((std::size_t)frames, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(frames);
    config.slots[kPadsPerEngine] = config.slots[0]; // engine 1, pad 0: TRACK
    config.slots[kPadsPerEngine].output = kOutputMaster;
    engine.SetConfig(config);
    engine.SetSlotSample(kPadsPerEngine, MakeSampleData(ones, 44100.0));
    engine.SetAnalyzerSlot(0);
    engine.SetAnalyzerTrack(1);
    std::vector<float> read((std::size_t)frames, 0.0f);
    engine.ReadAnalyzer(kAnalyzerTapIn, read.data(), frames); // arms the tap
    engine.PadNoteOn(kPadsPerEngine, 127);
    TrackEqBuses buses;
    buses.RenderTo(engine, frames);
    OXO_EXPECT_EQ(engine.ReadAnalyzer(kAnalyzerTapOut, read.data(), frames), frames);
    OXO_EXPECT(std::abs(read.back()) > 0.0f);
}

#if kSlotCount > 1
OXO_TEST(SlotRoutedToUnpulledBusIsSilentButStillRetiresItsVoice) {
    std::vector<float> ramp = MakeRamp(8);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(8);
    config.slots[0].output = 2; // OUT 2
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));

    engine.NoteOn(0, 60, 127);

    // Host pulls MASTER only: the slot's own bus does not exist.
    BusBuffers buses(64);
    StereoOutput masterOnly[1] = {buses.outputs[kOutputMaster]};
    engine.RenderAdd(masterOnly, 1, 64);

    for (int frame = 0; frame < 64; ++frame) {
        OXO_EXPECT_NEAR(buses.left[kOutputMaster][(size_t)frame], 0.0f, 1e-9);
    }
    // The one-shot played out into the discard sink, so the slot is free again
    // instead of holding a voice forever.
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0) & 1, 0);
}
#endif

#if kSlotCount > 1
OXO_TEST(TwoPointerRenderAddIgnoresIndividualRouting) {
    std::vector<float> ones(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].output = 4;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.NoteOn(0, 60, 127);
    float outL[4] = {};
    float outR[4] = {};
    engine.RenderAdd(outL, outR, 4);
    OXO_EXPECT(outL[0] > 0.0f);
}
#endif

#if kSlotCount > 1
OXO_TEST(AuditionAlwaysPlaysOnMaster) {
    std::vector<float> ones(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(1000);
    config.slots[0].output = 2;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));

    engine.StartAudition(0);
    BusBuffers buses(4);
    engine.RenderAdd(buses.outputs, kOutputBusCount, 4);
    OXO_EXPECT_NEAR(buses.left[kOutputMaster][0], kAuditionGain, 1e-6);
    OXO_EXPECT_NEAR(buses.left[2][0], 0.0f, 1e-9);
}
#endif

OXO_TEST(SlotOutputClampsToPublishedBusRange) {
    EngineConfig config;
    config.slots[0].output = 99;
    SamplerEngine engine;
    engine.SetConfig(config);
    OXO_EXPECT_EQ(engine.Config().slots[0].output, kIndividualOutputCount);
    config.slots[0].output = -3;
    engine.SetConfig(config);
    OXO_EXPECT_EQ(engine.Config().slots[0].output, kOutputMaster);
}

// ---------------------------------------------------------------------------
// VOICE TUNING (VoiceTuning.hpp)
// ---------------------------------------------------------------------------

namespace {

// An all-zero table (the engine defaults to the factory one).
VoiceTuningConfig MakeVoiceTuning() {
    VoiceTuningConfig tuning;
    for (auto &voice : tuning.values) {
        for (int &knob : voice) knob = 0;
    }
    return tuning;
}

// Voice index that reads the sample right now (poly, all voices free but
// one): -1 when none.
int SoleActiveVoice(const SamplerEngine &engine) {
    int found = -1;
    for (int v = 0; v < kVoicesPerSlot; ++v) {
        if (engine.VoicePlayheadPosition(0, v) >= 0.0) found = v;
    }
    return found;
}

} // namespace

OXO_TEST(VoiceTuningBufferRoundTripsAndClamps) {
    // A fresh config IS the factory table.
    OXO_EXPECT_EQ(VoiceTuningConfig().values[0][kVoiceTuningDetune], kFactoryVoiceTuning[0][kVoiceTuningDetune]);
    OXO_EXPECT(VoiceTuningConfig().Active());
    OXO_EXPECT(!MakeVoiceTuning().Active());

    std::int32_t values[kVoiceTuningBufferCount] = {};
    values[2 * kVoiceTuningParamCount + kVoiceTuningDetune] = 20;
    values[3 * kVoiceTuningParamCount + kVoiceTuningEnv1] = -99; // clamps to -50
    VoiceTuningConfig tuning;
    OXO_EXPECT(DecodeVoiceTuningBuffer(values, kVoiceTuningBufferCount, tuning));
    OXO_EXPECT_EQ(tuning.values[0][kVoiceTuningLpf], 0); // the buffer replaces the factory table
    OXO_EXPECT_EQ(tuning.values[2][kVoiceTuningDetune], 20);
    OXO_EXPECT_EQ(tuning.values[3][kVoiceTuningEnv1], -kVoiceTuningKnobMax);
    OXO_EXPECT(tuning.Active());
    OXO_EXPECT(!DecodeVoiceTuningBuffer(values, kVoiceTuningBufferCount - 1, tuning));
    // The laws at full knob / ANALOG 100.
    OXO_EXPECT_NEAR(tuning.DetuneRatio(2, 100), std::pow(2.0, 0.4 * kVoiceTuningDetuneCentsAtMax / 1200.0), 1e-12);
    OXO_EXPECT_NEAR(tuning.Env1TimeScale(3, 100), std::pow(2.0, kVoiceTuningEnvOctavesAtMax), 1e-12); // -50 = slower
    OXO_EXPECT_NEAR(tuning.Env1TimeScale(0, 100), 1.0, 1e-12);
    // ANALOG 0 = inert whatever the table holds.
    OXO_EXPECT_NEAR(tuning.DetuneRatio(2, 0), 1.0, 1e-12);
    OXO_EXPECT_NEAR(tuning.LpfOffsetKnob(2, 0), 0.0, 1e-12);
}

OXO_TEST(VoiceTuningInactiveKeepsLowestFreeAllocation) {
    // ANALOG 0 (the default) with the factory table: a staccato line always
    // lands on voice 0 (the historical allocator, bit-identical behaviour).
    std::vector<float> ramp = MakeRamp(40000);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakeEngineConfig(40000));
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));
    for (int n = 0; n < 3; ++n) {
        engine.NoteOn(0, 60);
        RenderMono(engine, 64);
        OXO_EXPECT_EQ(SoleActiveVoice(engine), 0);
        engine.NoteOff(0, 60); // RELEASE 0: the voice is gone within the block
        RenderMono(engine, 256);
        OXO_EXPECT_EQ(SoleActiveVoice(engine), -1);
    }
}

OXO_TEST(VoiceTuningActiveAllocatesRoundRobin) {
    std::vector<float> ramp = MakeRamp(40000);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakeEngineConfig(40000);
    config.slots[0].polyVoiceCount = 4;
    config.slots[0].analog = 30;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));
    VoiceTuningConfig tuning = MakeVoiceTuning();
    tuning.values[3][kVoiceTuningLpf] = 5;
    engine.SetVoiceTuning(tuning);
    // Staccato: each note finds every voice free, yet walks 0, 1, 2, 3, 0.
    for (int n = 0; n < 5; ++n) {
        engine.NoteOn(0, 60);
        RenderMono(engine, 64);
        OXO_EXPECT_EQ(SoleActiveVoice(engine), n % 4);
        engine.NoteOff(0, 60);
        RenderMono(engine, 256);
    }
}

OXO_TEST(VoiceTuningDetuneShiftsTheVoicesPitch) {
    std::vector<float> ramp = MakeRamp(200000);
    auto rateFor = [&](int detuneKnob, int amount) {
        SamplerEngine engine;
        engine.SetHostSampleRate(44100.0);
        EngineConfig config = MakeEngineConfig(200000);
        config.slots[0].analog = amount;
        engine.SetConfig(config);
        engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));
        VoiceTuningConfig tuning = MakeVoiceTuning();
        tuning.values[0][kVoiceTuningDetune] = detuneKnob;
        engine.SetVoiceTuning(tuning);
        engine.NoteOn(0, 60);
        return MeasuredRate(RenderMono(engine, 20000));
    };
    OXO_EXPECT_NEAR(rateFor(0, 100), 1.0, 1e-3);
    OXO_EXPECT_NEAR(rateFor(50, 0), 1.0, 1e-3); // ANALOG 0 mutes the table
    const double expected = std::pow(2.0, kVoiceTuningDetuneCentsAtMax / 1200.0);
    OXO_EXPECT_NEAR(rateFor(50, 100), expected, 1e-3);
    OXO_EXPECT_NEAR(rateFor(-50, 100), 1.0 / expected, 1e-3);
    OXO_EXPECT_NEAR(rateFor(50, 50), std::sqrt(expected), 1e-3);
}

OXO_TEST(VoiceTuningEnv1ScalesAttackAndRelease) {
    // + = faster: the attack crosses 1 in half the knob time at +50, the
    // release (pushed per block) discharges in half the time too.
    std::vector<float> ones(200000, 1.0f);
    auto envAt = [&](int env1Knob, int attackKnob, int releaseKnob, int frames, bool released) {
        SamplerEngine engine;
        engine.SetHostSampleRate(44100.0);
        EngineConfig config = MakeEngineConfig(200000);
        config.slots[0].envAttack = attackKnob;
        config.slots[0].envRelease = releaseKnob;
        config.slots[0].analog = 100;
        engine.SetConfig(config);
        engine.SetSlotSample(0, MakeSampleData(ones, 44100.0));
        VoiceTuningConfig tuning = MakeVoiceTuning();
        tuning.values[0][kVoiceTuningEnv1] = env1Knob;
        engine.SetVoiceTuning(tuning);
        engine.NoteOn(0, 60);
        if (released) {
            RenderMono(engine, 64);
            engine.NoteOff(0, 60);
        }
        std::vector<float> out = RenderMono(engine, frames);
        return out.back();
    };
    // ATTACK 50 = 0.5 s = 22050 samples; at +50 it crosses 1 at ~11025.
    const int halfAttack = (int)(AttackKnobToSeconds(50) * 44100.0 / 2.0);
    OXO_EXPECT(envAt(0, 50, 0, halfAttack + 64, false) < 0.9f);
    OXO_EXPECT_NEAR(envAt(50, 50, 0, halfAttack + 64, false), 1.0, 1e-3);
    // RELEASE 50 ~ 0.13 s: after one knob time the level is e^-3 at +0 and
    // e^-6 at +50 (3 tau over half the time).
    const int releaseFrames = (int)(EnvKnobToSeconds(50, kEnvReleaseMinSeconds, kEnvReleaseMaxSeconds) * 44100.0);
    OXO_EXPECT_NEAR(envAt(0, 0, 50, releaseFrames, true), std::exp(-3.0), 2e-3);
    OXO_EXPECT_NEAR(envAt(50, 0, 50, releaseFrames, true), std::exp(-6.0), 2e-3);
}

OXO_TEST(VoiceTuningLpfTrimMovesTheEffectiveCutoff) {
    std::vector<float> ramp = MakeRamp(4000);
    auto knobFor = [&](int lpfKnob) {
        SamplerEngine engine;
        engine.SetHostSampleRate(44100.0);
        EngineConfig config = MakeEngineConfig(4000);
        config.bypassVoiceFilters = false;
        config.slots[0].filterBypass = false;
        config.slots[0].filterLpf = 50 * kFilterFineScale;
        config.slots[0].analog = 100;
        engine.SetConfig(config);
        engine.SetSlotSample(0, MakeSampleData(ramp, 44100.0));
        VoiceTuningConfig tuning = MakeVoiceTuning();
        tuning.values[0][kVoiceTuningLpf] = lpfKnob;
        engine.SetVoiceTuning(tuning);
        engine.NoteOn(0, kLpfKeyTrackPivotNote);
        RenderMono(engine, 512);
        return engine.VoiceLpfEffectiveKnob(0, 0);
    };
    const double base = knobFor(0);
    OXO_EXPECT_NEAR(base, 50.0, 0.5);
    OXO_EXPECT_NEAR(knobFor(50) - base, kVoiceTuningLpfKnobUnitsAtMax, 0.5);
    OXO_EXPECT_NEAR(knobFor(-25) - base, -kVoiceTuningLpfKnobUnitsAtMax / 2.0, 0.5);
}
