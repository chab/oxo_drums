#pragma once

#include <cmath>
#include <cstdint>

#include "SamplerTypes.hpp"

namespace oxo {
namespace sampler {

// VOICE TUNING: per-voice "analog" offsets, like a poly's voice-card
// calibration trims. Each of the kVoicesPerSlot voices carries a bipolar
// knob (-50..50, 0 = the preset's setting) for the LPF cutoff, the pitch
// (DETUNE), the ENV1 and the ENV2 time scale. The TABLE is plugin-global
// (factory values below, a per-user override the UI pushes like the MIDI
// map); HOW MUCH of it a preset hears is the slot's ANALOG knob (0..100,
// `SlotConfig::analog`, default 0 = inert = the bit-transparent path).
inline constexpr int kVoiceTuningParamCount = 4;
inline constexpr int kVoiceTuningLpf = 0;
inline constexpr int kVoiceTuningDetune = 1;
inline constexpr int kVoiceTuningEnv1 = 2;
inline constexpr int kVoiceTuningEnv2 = 3;
inline constexpr int kVoiceTuningKnobMax = 50;
// Buffer: voice0 (lpf, detune, env1, env2), voice1 ..., voice3 ...
inline constexpr int kVoiceTuningBufferCount = kVoicesPerSlot * kVoiceTuningParamCount; // 16

// Full-knob reach (+-50 at ANALOG 100). Ear-tune. Analog spreads are a few
// % of these, the range leaves headroom for effect.
// LPF: knob units on the effective cutoff (~10 units = one octave).
inline constexpr double kVoiceTuningLpfKnobUnitsAtMax = 10.0;
// DETUNE: cents on the played pitch.
inline constexpr double kVoiceTuningDetuneCentsAtMax = 15.0;
// ENV: octaves of TIME, + = faster (x0.5 at +50, x2 at -50). Sustain is a
// level, untouched; a 0 stage stays 0.
inline constexpr double kVoiceTuningEnvOctavesAtMax = 1.0;

// The factory table (Oxo Simple's first four voices, 2026-09, picked by
// ear from a randomized spread; a Swift `VoiceTuningSettings.factory` must
// mirror it — keep both in sync).
inline constexpr int kFactoryVoiceTuning[kVoicesPerSlot][kVoiceTuningParamCount] = {
    // lpf, detune, env1, env2
    { 34, -39,  31,   1},
    {  6,  14, -16,  25},
    { -9, -25, -17,   3},
    {  8,  20,  39, -22},
};

struct VoiceTuningConfig {
    int values[kVoicesPerSlot][kVoiceTuningParamCount] = {};

    VoiceTuningConfig() {
        for (int v = 0; v < kVoicesPerSlot; ++v) {
            for (int p = 0; p < kVoiceTuningParamCount; ++p) values[v][p] = kFactoryVoiceTuning[v][p];
        }
    }

    // Any non-zero trim: with ANALOG > 0 the table is audible and the POLY
    // allocator goes round-robin.
    bool Active() const {
        for (int v = 0; v < kVoicesPerSlot; ++v) {
            for (int p = 0; p < kVoiceTuningParamCount; ++p) {
                if (values[v][p] != 0) return true;
            }
        }
        return false;
    }

    // -1..1: the voice's knob scaled by the slot's ANALOG amount (0..100).
    double Unit(int voice, int param, int amount) const {
        if (voice < 0 || voice >= kVoicesPerSlot || param < 0 || param >= kVoiceTuningParamCount) return 0.0;
        const int knob = ClampInt(values[voice][param], -kVoiceTuningKnobMax, kVoiceTuningKnobMax);
        return (double)knob / (double)kVoiceTuningKnobMax * (double)ClampInt(amount, 0, 100) / 100.0;
    }

    double LpfOffsetKnob(int voice, int amount) const {
        return Unit(voice, kVoiceTuningLpf, amount) * kVoiceTuningLpfKnobUnitsAtMax;
    }
    double DetuneRatio(int voice, int amount) const {
        const double unit = Unit(voice, kVoiceTuningDetune, amount);
        return unit == 0.0 ? 1.0 : std::pow(2.0, unit * kVoiceTuningDetuneCentsAtMax / 1200.0);
    }
    double Env1TimeScale(int voice, int amount) const { return EnvTimeScale(Unit(voice, kVoiceTuningEnv1, amount)); }
    double Env2TimeScale(int voice, int amount) const { return EnvTimeScale(Unit(voice, kVoiceTuningEnv2, amount)); }

    static double EnvTimeScale(double unit) {
        return unit == 0.0 ? 1.0 : std::pow(2.0, -unit * kVoiceTuningEnvOctavesAtMax);
    }
};

// Returns false (config untouched) on a malformed buffer.
inline bool DecodeVoiceTuningBuffer(const std::int32_t *values, std::int32_t count, VoiceTuningConfig &config) {
    if (values == nullptr || count != kVoiceTuningBufferCount) return false;
    for (int v = 0; v < kVoicesPerSlot; ++v) {
        for (int p = 0; p < kVoiceTuningParamCount; ++p) {
            config.values[v][p] = ClampInt((int)values[v * kVoiceTuningParamCount + p],
                                           -kVoiceTuningKnobMax, kVoiceTuningKnobMax);
        }
    }
    return true;
}

} // namespace sampler
} // namespace oxo
