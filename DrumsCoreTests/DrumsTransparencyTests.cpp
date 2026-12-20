// THE HD promise, end to end on the Drums path: a sample at the host's rate
// on a FRESH pad of a fresh preset (MakeDefaultPreset -> BuildEngineConfig,
// the plugin's own conversion: SINGLE mode, MONO, ONE-SHOT, the pad's GM
// note, track LEVEL 0 dB), hit at velocity 127, comes out of MASTER
// through the kernel's master fader (ApplyMasterOutputGain): bit-for-bit at
// MASTER 0 dB, an EXACT half at the default -6 dB (MasterOutput.hpp). Mono
// (L = R = the sample) and stereo, the hit from host MIDI and from a
// sequencer step, ONE-SHOT and ENV.

#include "TestFramework.hpp"

#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <unistd.h>
#include <vector>

#include "../DrumsCore/DrumsDocument.hpp"
#include "../DrumsCore/DrumsPlayEngine.hpp"
#include "../DrumsCore/MasterOutput.hpp"

using namespace oxo::drums;

namespace {

constexpr double kTransparencyRate = 48000.0;
constexpr int kTransparencyFrames = 2048;
constexpr int kTransparencyBlock = 512;

struct TransparencyResult {
    int mismatches = 0; // frames where L or R differs
    int firstMismatch = -1;
    float peakIn = 0.0f;
    float peakOut = 0.0f;
};

TransparencyResult PlayFreshPad(int channels, bool fromSequencer, bool oneShot, int masterDb) {
    std::vector<float> data((std::size_t)kTransparencyFrames * (std::size_t)channels);
    std::uint32_t rng = 12345u;
    for (float &v : data) {
        rng = rng * 1664525u + 1013904223u;
        v = (float)(rng >> 8) / 8388608.0f - 1.0f; // white noise in [-1, 1)
    }
    PresetDoc preset = MakeDefaultPreset();
    preset.masterOutputDb = masterDb;
    oxo::sampler::SamplePresetSlotDoc &slot = preset.engines[0].kit.pads[0].slot;
    slot.sampleLengthSmpl = kTransparencyFrames;
    slot.sampleEndSmpl = kTransparencyFrames;
    slot.oneShot = oneShot;
    PatternDoc &pattern = preset.engines[0].patterns[0];
    pattern.pads[0].lanes[kLaneGate].steps[0] = 1;
    pattern.pads[0].lanes[kLaneVelocity].steps.fill(127);
    pattern.pads[0].lanes[kLaneLength].steps.fill(100);

    auto engine = std::make_unique<DrumsPlayEngine>();
    engine->SetHostSampleRate(kTransparencyRate);
    engine->Sampler().SetConfig(BuildEngineConfig(preset));
    oxo::sampler::SampleData sample;
    sample.samples = data.data();
    sample.length = kTransparencyFrames;
    sample.channels = channels;
    sample.sampleRate = kTransparencyRate;
    sample.interpolation = oxo::sampler::kInterpHermite;
    engine->Sampler().SetSlotSample(0, sample);
    if (fromSequencer) engine->Sequencer(0).SetConfig(BuildEngineSnapshot(preset, 0));
    engine->SetSequencerEnabled(fromSequencer);

    std::vector<float> outL((std::size_t)kTransparencyFrames), outR((std::size_t)kTransparencyFrames);
    const HostMidiEvent hit{0, 0x90, (std::uint8_t)slot.key, 127}; // track 1 = channel 1
    Transport transport;
    transport.playing = fromSequencer;
    transport.tempoBPM = 120.0;
    for (int at = 0; at < kTransparencyFrames; at += kTransparencyBlock) {
        const bool sendHit = !fromSequencer && at == 0;
        engine->Process(transport, sendHit ? &hit : nullptr, sendHit ? 1 : 0, outL.data() + at, outR.data() + at,
                        kTransparencyBlock);
        ApplyMasterOutputGain(outL.data() + at, outR.data() + at, kTransparencyBlock, preset.masterOutputDb);
        transport.positionBeats += (double)kTransparencyBlock / kTransparencyRate * (transport.tempoBPM / 60.0);
    }

    const float expectedGain = MasterOutputGain(masterDb);
    TransparencyResult result;
    for (int i = 0; i < kTransparencyFrames; ++i) {
        const float inL = data[(std::size_t)i * (std::size_t)channels] * expectedGain;
        const float inR = data[(std::size_t)i * (std::size_t)channels + (std::size_t)(channels - 1)] * expectedGain;
        if (outL[(std::size_t)i] != inL || outR[(std::size_t)i] != inR) {
            ++result.mismatches;
            if (result.firstMismatch < 0) result.firstMismatch = i;
        }
        result.peakIn = std::max(result.peakIn, std::max(std::fabs(inL), std::fabs(inR)));
        result.peakOut = std::max(result.peakOut, std::max(std::fabs(outL[(std::size_t)i]), std::fabs(outR[(std::size_t)i])));
    }
    return result;
}

} // namespace

OXO_TEST(DrumsFreshPadIsBitTransparent) {
    const bool tty = isatty(1);
    const char *ok = tty ? "\033[32m\xE2\x9C\x94\033[0m" : "[ok]";
    const char *bad = tty ? "\033[31m\xE2\x9C\x98\033[0m" : "[!!]";
    const char *dim = tty ? "\033[2m" : "", *reset = tty ? "\033[0m" : "";
    std::printf("\n  Oxo Drums - transparency test\n");
    std::printf("  %ssource : %d frames, 32-bit float noise, 48 kHz, mono and stereo\n", dim, kTransparencyFrames);
    std::printf("  played : fresh pad (filter off, gain 0, EQ / chorus off), velocity 127, MASTER out\n");
    std::printf("  master : 0 dB = the source bit for bit, default %+d dB = the source x %.1f exactly%s\n\n",
                kDefaultMasterOutputDb, MasterOutputGain(kDefaultMasterOutputDb), reset);
    OXO_EXPECT_EQ(MakeDefaultPreset().masterOutputDb, kDefaultMasterOutputDb);
    OXO_EXPECT(MasterOutputGain(kDefaultMasterOutputDb) == 0.5f);
    OXO_EXPECT(MasterOutputGain(0) == 1.0f);
    for (int masterDb : {0, kDefaultMasterOutputDb}) {
        for (int channels : {1, 2}) {
            for (bool fromSequencer : {false, true}) {
                for (bool oneShot : {true, false}) {
                    const TransparencyResult r = PlayFreshPad(channels, fromSequencer, oneShot, masterDb);
                    const std::string note = r.firstMismatch < 0 ? "" : " - first difference at frame " + std::to_string(r.firstMismatch);
                    std::printf("  %s  %+3d dB  %-6s %-9s %-8s  %d / %d frames identical, peak expected %.6f = out %.6f%s\n",
                                r.mismatches == 0 && r.peakIn == r.peakOut ? ok : bad, masterDb,
                                channels == 1 ? "mono" : "stereo", fromSequencer ? "sequencer" : "host MIDI",
                                oneShot ? "ONE-SHOT" : "ENV", kTransparencyFrames - r.mismatches, kTransparencyFrames,
                                r.peakIn, r.peakOut, note.c_str());
                    OXO_EXPECT_EQ(r.mismatches, 0);
                }
            }
        }
    }
    std::printf("\n");
}
