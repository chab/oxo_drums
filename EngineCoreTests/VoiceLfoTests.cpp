#include "TestFramework.hpp"

#include <cmath>
#include <vector>

#include "../EngineCore/EngineCore.hpp"

using namespace oxo::sampler;

namespace {

constexpr double kRate = 44100.0;

VoiceLfoParams MakeParams(int rate, int depth, int delay, int target = kLfoTargetPitch) {
    VoiceLfoParams params;
    params.rate = rate;
    params.depth = depth;
    params.delay = delay;
    params.target = target;
    params.sampleRate = kRate;
    return params;
}

// Max |scale - 1| over a window of samples.
double MaxDeviation(VoiceLfo &lfo, int samples) {
    double maxDev = 0.0;
    for (int i = 0; i < samples; ++i) {
        const double dev = std::fabs(lfo.NextFrame().pitchScale - 1.0);
        if (dev > maxDev) maxDev = dev;
    }
    return maxDev;
}

} // namespace

// ---------------------------------------------------------------------------
// Knob mappings
// ---------------------------------------------------------------------------

OXO_TEST(LfoRateKnobToHzEndpoints) {
    OXO_EXPECT_NEAR(LfoRateKnobToHz(0), kLfoRateMinHz, 1e-9);
    OXO_EXPECT_NEAR(LfoRateKnobToHz(100), kLfoRateMaxHz, 1e-6);
    // Exponential: midpoint = geometric mean of the ends.
    OXO_EXPECT_NEAR(LfoRateKnobToHz(50), std::sqrt(kLfoRateMinHz * kLfoRateMaxHz), 1e-6);
}

OXO_TEST(LfoDepthAndDelayKnobsAreLinear) {
    OXO_EXPECT_NEAR(LfoDepthKnobToCents(0), 0.0, 1e-12);
    OXO_EXPECT_NEAR(LfoDepthKnobToCents(50), kLfoDepthMaxCents / 2.0, 1e-9);
    OXO_EXPECT_NEAR(LfoDepthKnobToCents(100), kLfoDepthMaxCents, 1e-9);
    OXO_EXPECT_NEAR(LfoDelayKnobToSeconds(0), 0.0, 1e-12);
    OXO_EXPECT_NEAR(LfoDelayKnobToSeconds(50), kLfoDelayMaxSeconds / 2.0, 1e-9);
    OXO_EXPECT_NEAR(LfoDelayKnobToSeconds(100), kLfoDelayMaxSeconds, 1e-9);
}

// ---------------------------------------------------------------------------
// VoiceLfo unit
// ---------------------------------------------------------------------------

OXO_TEST(LfoDepthZeroIsExactBypass) {
    VoiceLfo lfo;
    lfo.Start();
    lfo.SetParams(MakeParams(100, 0, 0));
    for (int i = 0; i < 1000; ++i) {
        const VoiceLfoFrame frame = lfo.NextFrame();
        OXO_EXPECT_EQ(frame.pitchScale, 1.0);
        OXO_EXPECT_EQ(frame.lpfBipolar, 0.0);
    }
}

OXO_TEST(LfoSineSwingsToDepthBounds) {
    VoiceLfo lfo;
    lfo.Start();
    lfo.SetParams(MakeParams(100, 100, 0)); // 25 Hz, full depth, no delay
    // Phase restarts at note-on: first sample is sin(0) = no modulation.
    OXO_EXPECT_NEAR(lfo.NextFrame().pitchScale, 1.0, 1e-12);
    // Over two full cycles the scale must reach both depth bounds.
    const int period = (int)std::lround(kRate / kLfoRateMaxHz);
    double maxScale = 0.0;
    double minScale = 10.0;
    for (int i = 0; i < 2 * period; ++i) {
        const double scale = lfo.NextFrame().pitchScale;
        if (scale > maxScale) maxScale = scale;
        if (scale < minScale) minScale = scale;
    }
    const double bound = std::exp2(kLfoDepthMaxCents / 1200.0);
    OXO_EXPECT_NEAR(maxScale, bound, 1e-4);
    OXO_EXPECT_NEAR(minScale, 1.0 / bound, 1e-4);
}

OXO_TEST(LfoDelayRampsDepthFromZero) {
    VoiceLfo lfo;
    lfo.Start();
    lfo.SetParams(MakeParams(100, 100, 100)); // full delay = 2 s ramp
    const double fullDev = std::exp2(kLfoDepthMaxCents / 1200.0) - 1.0;
    const int quarter = (int)std::lround(kLfoDelayMaxSeconds * kRate / 4.0);
    // First quarter of the ramp: deviation stays near <= 25% of full depth.
    const double early = MaxDeviation(lfo, quarter);
    OXO_EXPECT(early < fullDev * 0.30);
    // Skip to past the ramp end: full depth restored.
    MaxDeviation(lfo, 4 * quarter);
    const double late = MaxDeviation(lfo, quarter);
    OXO_EXPECT(late > fullDev * 0.95);
}

OXO_TEST(LfoParamChangeKeepsRampTiming) {
    // Depth turned up mid-note: the delay ramp counts from note-on, not from
    // the knob change (time advances even while depth is 0).
    VoiceLfo lfo;
    lfo.Start();
    lfo.SetParams(MakeParams(100, 0, 100));
    const int rampSamples = (int)std::lround(kLfoDelayMaxSeconds * kRate);
    OXO_EXPECT_NEAR(MaxDeviation(lfo, rampSamples), 0.0, 1e-12);
    lfo.SetParams(MakeParams(100, 100, 100));
    const double fullDev = std::exp2(kLfoDepthMaxCents / 1200.0) - 1.0;
    const int period = (int)std::lround(kRate / kLfoRateMaxHz);
    OXO_EXPECT(MaxDeviation(lfo, 2 * period) > fullDev * 0.95);
}

OXO_TEST(LfoLpfTargetIsBipolarAndPitchBypassed) {
    VoiceLfo lfo;
    lfo.Start();
    lfo.SetParams(MakeParams(100, 100, 0, kLfoTargetLpf));
    OXO_EXPECT_NEAR(lfo.NextFrame().pitchScale, 1.0, 1e-12);

    const int period = (int)std::lround(kRate / kLfoRateMaxHz);
    double maxBipolar = -10.0;
    double minBipolar = 10.0;
    for (int i = 0; i < 2 * period; ++i) {
        const VoiceLfoFrame frame = lfo.NextFrame();
        if (frame.lpfBipolar > maxBipolar) maxBipolar = frame.lpfBipolar;
        if (frame.lpfBipolar < minBipolar) minBipolar = frame.lpfBipolar;
        OXO_EXPECT_NEAR(frame.pitchScale, 1.0, 1e-12);
    }
    OXO_EXPECT_NEAR(maxBipolar, 1.0, 1e-4);
    OXO_EXPECT_NEAR(minBipolar, -1.0, 1e-4);
}

// ---------------------------------------------------------------------------
// Playhead rate scale
// ---------------------------------------------------------------------------

OXO_TEST(PlayheadAdvanceHonorsRateScale) {
    PlayRegion region;
    region.playStart = 0.0;
    region.playEnd = 100.0;
    VoicePlayhead head;
    head.Start(region, kLoopModeOff, 1.0, region.playStart);
    head.Advance(0.5);
    OXO_EXPECT_EQ(head.Position(), 0.5);
    head.Advance(2.0);
    OXO_EXPECT_EQ(head.Position(), 2.5);
    head.Advance(); // default = unscaled
    OXO_EXPECT_EQ(head.Position(), 3.5);
}

// ---------------------------------------------------------------------------
// Engine integration
// ---------------------------------------------------------------------------

namespace {

EngineConfig MakeRampEngineConfig(int sampleLength) {
    EngineConfig config;
    config.voiceMode = kVoiceModeMulti;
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

} // namespace

OXO_TEST(EngineLfoModulatesPlaybackRate) {
    // Sample values = position ramp, so the rendered output exposes the
    // playhead position; with the LFO the read positions must diverge from
    // the unmodulated voice within the first LFO half-cycle.
    const int length = 1 << 16;
    std::vector<float> ramp((size_t)length);
    for (int i = 0; i < length; ++i) ramp[i] = (float)i / (float)length;

    SamplerEngine plain;
    SamplerEngine wobbly;
    EngineConfig config = MakeRampEngineConfig(length);
    plain.SetHostSampleRate(kRate);
    plain.SetConfig(config);
    plain.SetSlotSample(0, SampleData{ramp.data(), length, kRate});
    config.slots[0].lfoRate = 100;
    config.slots[0].lfoDepth = 100;
    wobbly.SetHostSampleRate(kRate);
    wobbly.SetConfig(config);
    wobbly.SetSlotSample(0, SampleData{ramp.data(), length, kRate});

    plain.NoteOn(0, 60);
    wobbly.NoteOn(0, 60);
    const int frames = (int)std::lround(kRate / kLfoRateMaxHz / 2.0);
    std::vector<float> plainL((size_t)frames, 0.0f), plainR((size_t)frames, 0.0f);
    std::vector<float> wobblyL((size_t)frames, 0.0f), wobblyR((size_t)frames, 0.0f);
    plain.RenderAdd(plainL.data(), plainR.data(), frames);
    wobbly.RenderAdd(wobblyL.data(), wobblyR.data(), frames);

    float maxDiff = 0.0f;
    for (int i = 0; i < frames; ++i) {
        const float diff = std::fabs(plainL[(size_t)i] - wobblyL[(size_t)i]);
        if (diff > maxDiff) maxDiff = diff;
    }
    OXO_EXPECT(maxDiff > 1e-5f);
}

OXO_TEST(EngineLfoKnobActsOnRingingVoice) {
    const int length = 1 << 16;
    std::vector<float> ramp((size_t)length);
    for (int i = 0; i < length; ++i) ramp[i] = (float)i / (float)length;

    SamplerEngine engine;
    engine.SetHostSampleRate(kRate);
    EngineConfig config = MakeRampEngineConfig(length);
    engine.SetConfig(config);
    engine.SetSlotSample(0, SampleData{ramp.data(), length, kRate});

    engine.NoteOn(0, 60);
    const int frames = 512;
    std::vector<float> outL((size_t)frames, 0.0f), outR((size_t)frames, 0.0f);
    engine.RenderAdd(outL.data(), outR.data(), frames);

    // Turning depth up mid-note bends the already-playing voice: the read
    // positions drift away from the plain 1-sample-per-frame ramp.
    config.slots[0].lfoRate = 100;
    config.slots[0].lfoDepth = 100;
    engine.SetConfig(config);
    const int quarter = (int)std::lround(kRate / kLfoRateMaxHz / 4.0);
    std::vector<float> modL((size_t)quarter, 0.0f), modR((size_t)quarter, 0.0f);
    engine.RenderAdd(modL.data(), modR.data(), quarter);
    const float kCenterGain = 1.0f; // SPREAD 0 = unity (balance law)
    const float plainStep = kCenterGain / (float)length;
    const float drift = modL[(size_t)quarter - 1] - modL[0];
    const float plainDrift = (float)(quarter - 1) * plainStep;
    OXO_EXPECT(std::fabs(drift - plainDrift) > plainStep * 5.0f);
}

OXO_TEST(EngineTrigLfoRetriggersOnNewNote) {
    const int length = 1 << 14;
    std::vector<float> ramp((size_t)length);
    for (int i = 0; i < length; ++i) ramp[i] = (float)i / (float)length;

    SamplerEngine engine;
    engine.SetHostSampleRate(kRate);
    EngineConfig config = MakeRampEngineConfig(length);
    config.slots[0].lfoRate = 100;
    config.slots[0].lfoDepth = 100;
    config.slots[0].lfoPhaseMode = kLfoPhaseModeTrig;
    engine.SetConfig(config);
    engine.SetSlotSample(0, SampleData{ramp.data(), length, kRate});

    const int burstFrames = 96;
    engine.NoteOn(0, 60);
    std::vector<float> firstL((size_t)burstFrames, 0.0f), firstR((size_t)burstFrames, 0.0f);
    engine.RenderAdd(firstL.data(), firstR.data(), burstFrames);

    engine.ReleaseAll();
    float releaseL[8] = {}, releaseR[8] = {};
    engine.RenderAdd(releaseL, releaseR, 8);
    float gapL[257] = {}, gapR[257] = {};
    engine.RenderAdd(gapL, gapR, 257);

    engine.NoteOn(0, 60);
    std::vector<float> secondL((size_t)burstFrames, 0.0f), secondR((size_t)burstFrames, 0.0f);
    engine.RenderAdd(secondL.data(), secondR.data(), burstFrames);

    float maxDiff = 0.0f;
    for (int i = 0; i < burstFrames; ++i) {
        const float diff = std::fabs(secondL[(size_t)i] - firstL[(size_t)i]);
        if (diff > maxDiff) maxDiff = diff;
    }
    OXO_EXPECT(maxDiff < 1e-6f);
}

OXO_TEST(EngineFreeLfoDoesNotRetriggerOnNewNote) {
    const int length = 1 << 14;
    std::vector<float> ramp((size_t)length);
    for (int i = 0; i < length; ++i) ramp[i] = (float)i / (float)length;

    SamplerEngine engine;
    engine.SetHostSampleRate(kRate);
    EngineConfig config = MakeRampEngineConfig(length);
    config.slots[0].lfoRate = 100;
    config.slots[0].lfoDepth = 100;
    config.slots[0].lfoPhaseMode = kLfoPhaseModeFree;
    engine.SetConfig(config);
    engine.SetSlotSample(0, SampleData{ramp.data(), length, kRate});

    const int burstFrames = 96;
    engine.NoteOn(0, 60);
    std::vector<float> firstL((size_t)burstFrames, 0.0f), firstR((size_t)burstFrames, 0.0f);
    engine.RenderAdd(firstL.data(), firstR.data(), burstFrames);

    engine.ReleaseAll();
    float releaseL[8] = {}, releaseR[8] = {};
    engine.RenderAdd(releaseL, releaseR, 8);
    float gapL[257] = {}, gapR[257] = {};
    engine.RenderAdd(gapL, gapR, 257);

    engine.NoteOn(0, 60);
    std::vector<float> secondL((size_t)burstFrames, 0.0f), secondR((size_t)burstFrames, 0.0f);
    engine.RenderAdd(secondL.data(), secondR.data(), burstFrames);

    float maxDiff = 0.0f;
    for (int i = 0; i < burstFrames; ++i) {
        const float diff = std::fabs(secondL[(size_t)i] - firstL[(size_t)i]);
        if (diff > maxDiff) maxDiff = diff;
    }
    OXO_EXPECT(maxDiff > 1e-4f);
}

OXO_TEST(EngineFreeLfoDelayIsIgnored) {
    const int length = 1 << 14;
    std::vector<float> ramp((size_t)length);
    for (int i = 0; i < length; ++i) ramp[i] = (float)i / (float)length;

    EngineConfig zeroDelay = MakeRampEngineConfig(length);
    zeroDelay.slots[0].lfoRate = 100;
    zeroDelay.slots[0].lfoDepth = 100;
    zeroDelay.slots[0].lfoDelay = 0;
    zeroDelay.slots[0].lfoPhaseMode = kLfoPhaseModeFree;

    EngineConfig fullDelay = zeroDelay;
    fullDelay.slots[0].lfoDelay = 100;

    SamplerEngine fast;
    SamplerEngine slow;
    fast.SetHostSampleRate(kRate);
    slow.SetHostSampleRate(kRate);
    fast.SetConfig(zeroDelay);
    slow.SetConfig(fullDelay);
    fast.SetSlotSample(0, SampleData{ramp.data(), length, kRate});
    slow.SetSlotSample(0, SampleData{ramp.data(), length, kRate});

    const int frames = 256;
    fast.NoteOn(0, 60);
    slow.NoteOn(0, 60);
    std::vector<float> fastL((size_t)frames, 0.0f), fastR((size_t)frames, 0.0f);
    std::vector<float> slowL((size_t)frames, 0.0f), slowR((size_t)frames, 0.0f);
    fast.RenderAdd(fastL.data(), fastR.data(), frames);
    slow.RenderAdd(slowL.data(), slowR.data(), frames);

    float maxDiff = 0.0f;
    for (int i = 0; i < frames; ++i) {
        const float diff = std::fabs(fastL[(size_t)i] - slowL[(size_t)i]);
        if (diff > maxDiff) maxDiff = diff;
    }
    OXO_EXPECT(maxDiff < 1e-6f);
}

// ---------------------------------------------------------------------------
// LOOP target (slot-level, FREE phase mode only)
// ---------------------------------------------------------------------------

OXO_TEST(LfoLoopTargetFramesAreNeutral) {
    // The per-voice LFO never carries the loop target: pitch and LPF stay
    // untouched at full depth (the engine applies the loop offset itself).
    VoiceLfo lfo;
    lfo.Start();
    lfo.SetParams(MakeParams(100, 100, 0, kLfoTargetLoop));
    const int period = (int)std::lround(kRate / kLfoRateMaxHz);
    for (int i = 0; i < 2 * period; ++i) {
        const VoiceLfoFrame frame = lfo.NextFrame();
        OXO_EXPECT_EQ(frame.pitchScale, 1.0);
        OXO_EXPECT_EQ(frame.lpfBipolar, 0.0);
    }
}

namespace {

// Ramp sample with a forward loop over the back half; rendered in small
// blocks so the block-rate loop offset gets a chance to move.
void RenderLoopTargetOutput(int lfoDepth, int lfoPhaseMode, std::vector<float> &outL) {
    const int length = 2048;
    std::vector<float> ramp((size_t)length);
    for (int i = 0; i < length; ++i) ramp[i] = (float)i / (float)length;

    SamplerEngine engine;
    engine.SetHostSampleRate(kRate);
    EngineConfig config = MakeRampEngineConfig(length);
    config.slots[0].loopMode = kLoopModeForward;
    config.slots[0].sampleLoopPm = 500;
    config.slots[0].lfoRate = 100;
    config.slots[0].lfoDepth = lfoDepth;
    config.slots[0].lfoTarget = kLfoTargetLoop;
    config.slots[0].lfoPhaseMode = lfoPhaseMode;
    engine.SetConfig(config);
    engine.SetSlotSample(0, SampleData{ramp.data(), length, kRate});

    engine.NoteOn(0, 60);
    const int block = 256;
    const int blocks = 16; // 4096 frames: through the initial phase + loops
    outL.assign((size_t)(block * blocks), 0.0f);
    std::vector<float> outR((size_t)(block * blocks), 0.0f);
    for (int b = 0; b < blocks; ++b) {
        engine.RenderAdd(outL.data() + b * block, outR.data() + b * block, block);
    }
}

} // namespace

OXO_TEST(EngineFreeLfoLoopTargetMovesLoopPoint) {
    std::vector<float> plain, wobbly;
    RenderLoopTargetOutput(0, kLfoPhaseModeFree, plain);
    RenderLoopTargetOutput(100, kLfoPhaseModeFree, wobbly);
    float maxDiff = 0.0f;
    for (size_t i = 0; i < plain.size(); ++i) {
        const float diff = std::fabs(plain[i] - wobbly[i]);
        if (diff > maxDiff) maxDiff = diff;
    }
    OXO_EXPECT(maxDiff > 1e-4f);
}

OXO_TEST(EngineTrigLfoLoopTargetIsInert) {
    // TRIG is per-voice while the loop point is per-slot: the target is
    // deliberately inert there (user decision), so full depth = no depth.
    std::vector<float> plain, wobbly;
    RenderLoopTargetOutput(0, kLfoPhaseModeTrig, plain);
    RenderLoopTargetOutput(100, kLfoPhaseModeTrig, wobbly);
    float maxDiff = 0.0f;
    for (size_t i = 0; i < plain.size(); ++i) {
        const float diff = std::fabs(plain[i] - wobbly[i]);
        if (diff > maxDiff) maxDiff = diff;
    }
    OXO_EXPECT(maxDiff < 1e-6f);
}

namespace {

// Four-wave "wavetable" (each wave a distinct DC level) looped as a single
// cycle; sampleSingleCycleSmpl picks the wave grid (0 = no grid).
void RenderPositionTargetOutput(int lfoDepth, int singleCycle, std::vector<float> &outL,
                                double *minPlayhead = nullptr, double *maxPlayhead = nullptr) {
    const int cycle = 256;
    const int waves = 4;
    const int length = cycle * waves;
    std::vector<float> table((size_t)length);
    for (int i = 0; i < length; ++i) table[(size_t)i] = 0.2f * (float)(1 + i / cycle);

    SamplerEngine engine;
    engine.SetHostSampleRate(kRate);
    EngineConfig config = MakeRampEngineConfig(length);
    SlotConfig &slot = config.slots[0];
    slot.sampleSingleCycleSmpl = singleCycle;
    slot.sampleStartSmpl = cycle; // wave 1 of 0..3
    slot.sampleEndSmpl = 2 * cycle;
    slot.loopMode = kLoopModeForward;
    slot.sampleLoopPm = 0;
    slot.lfoRate = 100;
    slot.lfoDepth = lfoDepth;
    slot.lfoTarget = kLfoTargetPosition;
    slot.lfoPhaseMode = kLfoPhaseModeFree;
    engine.SetConfig(config);
    engine.SetSlotSample(0, SampleData{table.data(), length, kRate});

    engine.NoteOn(0, 60);
    const int block = 256;
    const int blocks = 16;
    outL.assign((size_t)(block * blocks), 0.0f);
    std::vector<float> outR((size_t)(block * blocks), 0.0f);
    if (minPlayhead != nullptr) *minPlayhead = 1e9;
    if (maxPlayhead != nullptr) *maxPlayhead = -1e9;
    for (int b = 0; b < blocks; ++b) {
        engine.RenderAdd(outL.data() + b * block, outR.data() + b * block, block);
        const double head = engine.VoicePlayheadPosition(0, 0);
        if (minPlayhead != nullptr) *minPlayhead = std::fmin(*minPlayhead, head);
        if (maxPlayhead != nullptr) *maxPlayhead = std::fmax(*maxPlayhead, head);
    }
}

float MaxAbsDiff(const std::vector<float> &a, const std::vector<float> &b) {
    float maxDiff = 0.0f;
    for (size_t i = 0; i < a.size() && i < b.size(); ++i) {
        const float diff = std::fabs(a[i] - b[i]);
        if (diff > maxDiff) maxDiff = diff;
    }
    return maxDiff;
}

} // namespace

OXO_TEST(EngineFreeLfoPositionTargetMovesTheWave) {
    std::vector<float> plain, swept;
    double plainMin, plainMax, sweptMin, sweptMax;
    RenderPositionTargetOutput(0, 256, plain, &plainMin, &plainMax);
    RenderPositionTargetOutput(100, 256, swept, &sweptMin, &sweptMax);
    OXO_EXPECT(MaxAbsDiff(plain, swept) > 0.1f); // reached another DC level
    // The UI playhead follows the read: inside wave 1 at depth 0, scanning
    // the table (and never outside the file) at full depth.
    OXO_EXPECT(plainMin >= 256.0 && plainMax < 512.0);
    OXO_EXPECT(sweptMin < 256.0 && sweptMax >= 512.0);
    OXO_EXPECT(sweptMin >= 0.0 && sweptMax < 1024.0);
    // The trim itself stays at wave 1 for the whole take at depth 0.
    for (size_t i = (size_t)kRate / 100; i < plain.size(); ++i) {
        OXO_EXPECT(std::fabs(plain[i] - 0.4f) < 1e-3f);
    }
    // Read-side interpolation between neighbouring waves: the sweep is
    // CONTINUOUS (a stepped wave switch jumped a whole 0.2 level per step).
    float maxStep = 0.0f;
    for (size_t i = (size_t)kRate / 100 + 1; i < swept.size(); ++i) {
        maxStep = std::fmax(maxStep, std::fabs(swept[i] - swept[i - 1]));
    }
    OXO_EXPECT(maxStep < 0.01f);
    // Never reads outside the file's waves: levels stay within 0.2..0.8.
    for (size_t i = (size_t)kRate / 100; i < swept.size(); ++i) {
        OXO_EXPECT(swept[i] > 0.2f - 1e-3f && swept[i] < 0.8f + 1e-3f);
    }
}

OXO_TEST(EngineLfoPositionTargetIsInertWithoutWaveGrid) {
    // Single cycle OFF = no POSITION slider = the target does nothing.
    std::vector<float> plain, swept;
    RenderPositionTargetOutput(0, 0, plain);
    RenderPositionTargetOutput(100, 0, swept);
    OXO_EXPECT(MaxAbsDiff(plain, swept) < 1e-6f);
}

OXO_TEST(LfoPositionTargetFramesLeavePitchLpfAndPdNeutral) {
    VoiceLfo lfo;
    lfo.Start();
    lfo.SetParams(MakeParams(100, 100, 0, kLfoTargetPosition));
    const int period = (int)std::lround(kRate / kLfoRateMaxHz);
    double maxPos = 0.0;
    for (int i = 0; i < 2 * period; ++i) {
        const VoiceLfoFrame frame = lfo.NextFrame();
        OXO_EXPECT_EQ(frame.pitchScale, 1.0);
        OXO_EXPECT_EQ(frame.lpfBipolar, 0.0);
        OXO_EXPECT_EQ(frame.phaseDistortionBipolar, 0.0);
        maxPos = std::fmax(maxPos, std::fabs(frame.positionBipolar));
    }
    OXO_EXPECT(maxPos > 0.99); // per-voice (TRIG) path carries the offset too
}

// ---------------------------------------------------------------------------
// PD target (phase distortion of the loop cycle)
// ---------------------------------------------------------------------------

OXO_TEST(DistortCyclePhaseIsIdentityAtHalfAndMovesTheMidpoint) {
    for (int i = 0; i < 100; ++i) {
        const double p = i / 100.0;
        OXO_EXPECT_NEAR(DistortCyclePhase(p, 0.5), p, 1e-12);
    }
    // The cycle's midpoint is read when the playhead reaches phase w.
    OXO_EXPECT_NEAR(DistortCyclePhase(0.75, 0.75), 0.5, 1e-12);
    OXO_EXPECT_NEAR(DistortCyclePhase(0.25, 0.25), 0.5, 1e-12);
    // Endpoints are pinned, the map stays monotonic and continuous.
    for (double w : {0.05, 0.3, 0.7, 0.95}) {
        OXO_EXPECT_NEAR(DistortCyclePhase(0.0, w), 0.0, 1e-12);
        double previous = -1.0;
        for (int i = 0; i < 1000; ++i) {
            const double f = DistortCyclePhase(i / 1000.0, w);
            OXO_EXPECT(f > previous);
            OXO_EXPECT(f >= 0.0 && f < 1.0);
            previous = f;
        }
        OXO_EXPECT_NEAR(DistortCyclePhase(w - 1e-9, w), DistortCyclePhase(w + 1e-9, w), 1e-7);
    }
}

OXO_TEST(LfoPhaseDistortionTargetFramesLeavePitchAndLpfNeutral) {
    VoiceLfo lfo;
    lfo.Start();
    lfo.SetParams(MakeParams(100, 100, 0, kLfoTargetPhaseDistortion));
    const int period = (int)std::lround(kRate / kLfoRateMaxHz);
    double maxPd = 0.0;
    for (int i = 0; i < 2 * period; ++i) {
        const VoiceLfoFrame frame = lfo.NextFrame();
        OXO_EXPECT_EQ(frame.pitchScale, 1.0);
        OXO_EXPECT_EQ(frame.lpfBipolar, 0.0);
        maxPd = std::fmax(maxPd, std::fabs(frame.phaseDistortionBipolar));
    }
    OXO_EXPECT_NEAR(maxPd, 1.0, 1e-3);
}

OXO_TEST(PlayheadPhaseDistortionTapsWarpTheLoopCycle) {
    // Square-friendly check on the playhead alone: over one loop cycle, count
    // how many reads land in the cycle's first half. pd 0 = half of them;
    // pd +1 (w = 0.95) = 95 %, pd -1 (w = 0.05) = 5 %.
    PlayRegion region;
    region.playStart = 0.0;
    region.playEnd = 1000.0;
    region.loopPoint = 0.0;
    region.loopEnabled = true;
    region.loopMin = 0.0;
    region.loopMax = 1000.0;
    for (double pd : {0.0, 1.0, -1.0}) {
        VoicePlayhead head;
        head.Start(region, kLoopModeForward, 1.0, 0.0);
        int firstHalf = 0;
        for (int i = 0; i < 1000; ++i) {
            const PlayheadTaps taps = head.Taps(pd);
            OXO_EXPECT(taps.posA >= 0.0 && taps.posA < 1000.0);
            if (taps.posA < 500.0) ++firstHalf;
            head.Advance();
        }
        const int expected = (int)std::lround((0.5 + pd * kPhaseDistortionMaxSwing) * 1000.0);
        OXO_EXPECT(std::abs(firstHalf - expected) <= 1);
    }
}

OXO_TEST(PlayheadPhaseDistortionTapsIgnoreOneShots) {
    PlayRegion region;
    region.playStart = 0.0;
    region.playEnd = 1000.0;
    VoicePlayhead head;
    head.Start(region, kLoopModeOff, 1.0, 0.0);
    for (int i = 0; i < 100; ++i) {
        OXO_EXPECT_EQ(head.Taps(1.0).posA, head.Position());
        head.Advance();
    }
}

namespace {

// Square single cycle (64 frames, +1 then -1) looped whole, rendered through
// the engine: the PWM target at depth 0 must be a true no-op.
void RenderSquareLoop(int lfoDepth, int lfoTarget, std::vector<float> &outL) {
    const int cycle = 64;
    const int length = cycle * 4;
    std::vector<float> square((size_t)length);
    for (int i = 0; i < length; ++i) square[i] = (i % cycle) < cycle / 2 ? 1.0f : -1.0f;

    SamplerEngine engine;
    engine.SetHostSampleRate(kRate);
    EngineConfig config = MakeRampEngineConfig(length);
    config.slots[0].sampleEndSmpl = cycle; // trim = one cycle
    config.slots[0].loopMode = kLoopModeForward;
    config.slots[0].sampleLoopPm = 0;
    config.slots[0].lfoDepth = lfoDepth;
    config.slots[0].lfoTarget = lfoTarget;
    config.slots[0].lfoPhaseMode = kLfoPhaseModeFree;
    engine.SetConfig(config);
    engine.SetSlotSample(0, SampleData{square.data(), length, kRate});

    engine.NoteOn(0, 60);
    outL.assign((size_t)(cycle * 8), 0.0f);
    std::vector<float> outR(outL.size(), 0.0f);
    engine.RenderAdd(outL.data(), outR.data(), (int)outL.size());
}

} // namespace

OXO_TEST(EnginePhaseDistortionTargetAtDepthZeroIsBitIdentical) {
    std::vector<float> pitchTarget, pdTarget;
    RenderSquareLoop(0, kLfoTargetPitch, pitchTarget);
    RenderSquareLoop(0, kLfoTargetPhaseDistortion, pdTarget);
    for (size_t i = 0; i < pitchTarget.size(); ++i) {
        OXO_EXPECT_EQ(pitchTarget[i], pdTarget[i]);
    }
}

OXO_TEST(EnginePhaseDistortionTargetAtFullDepthChangesTheOutput) {
    std::vector<float> plain, pd;
    RenderSquareLoop(0, kLfoTargetPhaseDistortion, plain);
    RenderSquareLoop(100, kLfoTargetPhaseDistortion, pd);
    float maxDiff = 0.0f;
    for (size_t i = 0; i < plain.size(); ++i) {
        maxDiff = std::fmax(maxDiff, std::fabs(plain[i] - pd[i]));
    }
    OXO_EXPECT(maxDiff > 1e-3f);
}
