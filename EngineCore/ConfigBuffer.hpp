#pragma once

// Flat int32 config buffer: the UI/store side (Swift) encodes the preset
// into this layout, the kernel decodes it into an EngineConfig. Keep the
// field order in sync with Shared/EngineConfigBuffer.swift.
//
// Layout:
//   [0]                 voiceMode (0 = multi, 1 = single)
//   [1]                 masterOutputDb (-48...+12)
//   [2 .. 2+kEngineCount)  engineChannel per engine (0 = omni, 1..16)
//   [kConfigEngineMuteField .. +kEngineCount)  engineMute per engine (0 / 1)
//   [kConfigEngineSoloField .. +kEngineCount)  engineSolo per engine (0 / 1)
//   [kConfigEngineLevelField .. +kEngineCount) engineLevelDb per engine (-48...+12)
//   [kConfigEngineOutputField .. +kEngineCount) engineOutput per engine (0 MASTER, 1..7 OUT n)
//   [kConfigEngineEqField + e*kConfigEngineEqFieldCount + f]  engineEq per engine:
//       on, gain 1/10 dB, lfo speed, lfo depth, then 4 bands x (on, freq 1/10 Hz, gain 1/10 dB, Q 1/1000),
//       then the LOW CUT (on, freq 1/10 Hz)
//   [kConfigEngineFxField + e*kConfigEngineFxFieldCount + f]  engineFx per engine (the kit's SEND
//       EFFECTS): 16 pads x 3 sends, then 3 FX x kFxParamCount params (KitFxConfig order), then
//       the delay's FEEDBACK EQ (kConfigEngineEqFieldCount fields, the track EQ's layout)
//   [kConfigHeaderCount + slot*kConfigSlotFieldCount + f]   slot fields, f as in DecodeConfigBuffer below
//
// SetConfig sanitizes after decode, so out-of-range values are safe.

#include <cstdint>

#include "SamplerTypes.hpp"

namespace oxo {
namespace sampler {

inline constexpr int kConfigEngineChannelField = 2;
inline constexpr int kConfigEngineMuteField = kConfigEngineChannelField + kEngineCount; // 6
inline constexpr int kConfigEngineSoloField = kConfigEngineMuteField + kEngineCount;    // 10
inline constexpr int kConfigEngineLevelField = kConfigEngineSoloField + kEngineCount;   // 14
inline constexpr int kConfigEngineOutputField = kConfigEngineLevelField + kEngineCount; // 18
inline constexpr int kConfigEngineEqField = kConfigEngineOutputField + kEngineCount;    // 22
inline constexpr int kConfigEngineEqFieldCount = 4 + kEqBandCount * 4 + 2;             // 22
inline constexpr int kConfigEngineFxField = kConfigEngineEqField + kEngineCount * kConfigEngineEqFieldCount; // 110
inline constexpr int kConfigEngineFxFieldCount =
    kPadsPerEngine * kFxCount + kFxCount * kFxParamCount + kConfigEngineEqFieldCount; // 103
inline constexpr int kConfigHeaderCount = kConfigEngineFxField + kEngineCount * kConfigEngineFxFieldCount; // 522
inline constexpr int kConfigSlotFieldCount = 83;
inline constexpr int kConfigBufferCount = kConfigHeaderCount + kSlotCount * kConfigSlotFieldCount; // 5834
inline constexpr int kConfigChokeGroupField = 77;
inline constexpr int kConfigOneShotField = 78;
// EQ LFO on band 3's frequency: SPEED / DEPTH knobs 0..100.
inline constexpr int kConfigEqLfoSpeedField = 79;
inline constexpr int kConfigEqLfoDepthField = 80;
// EQ LOW CUT: ON / frequency (1/10 Hz).
inline constexpr int kConfigEqLowCutOnField = 81;
inline constexpr int kConfigEqLowCutFreqField = 82;
// EQ bands: 4 fields each (on, freq 1/10 Hz, gain 1/10 dB, Q 1/1000) from this slot field.
inline constexpr int kConfigEqBandsField = 54;
inline constexpr int kConfigEqBandFieldCount = 4;
// Filter ENV source + ENV2 ADSR, after the EQ bands.
inline constexpr int kConfigFilterEnvSourceField = kConfigEqBandsField + kEqBandCount * kConfigEqBandFieldCount; // 70

// One EQ's kConfigEngineEqFieldCount fields (a track EQ, the delay's
// feedback EQ): on, gain, lfo speed / depth, the bands, the low cut.
inline void DecodeEqFields(const std::int32_t *q, EqConfig &eq) {
    eq.on = q[0] != 0;
    eq.gainDeciDb = (int)q[1];
    eq.lfoSpeed = (int)q[2];
    eq.lfoDepth = (int)q[3];
    for (int b = 0; b < kEqBandCount; ++b) {
        const std::int32_t *band = q + 4 + b * 4;
        eq.bands[b].on = band[0] != 0;
        eq.bands[b].freqDeciHz = (int)band[1];
        eq.bands[b].gainDeciDb = (int)band[2];
        eq.bands[b].qMilli = (int)band[3];
    }
    eq.lowCutOn = q[4 + kEqBandCount * 4] != 0;
    eq.lowCutFreqDeciHz = (int)q[4 + kEqBandCount * 4 + 1];
}

// Returns false (and leaves config untouched) if the buffer is malformed.
inline bool DecodeConfigBuffer(const std::int32_t *values, std::int32_t count, EngineConfig &config) {
    if (values == nullptr || count != kConfigBufferCount) return false;
    config.voiceMode = (int)values[0];
    config.masterOutputDb = (int)values[1];
    for (int e = 0; e < kEngineCount; ++e) {
        config.engineChannel[e] = (int)values[kConfigEngineChannelField + e];
        config.engineMute[e] = values[kConfigEngineMuteField + e] != 0;
        config.engineSolo[e] = values[kConfigEngineSoloField + e] != 0;
        config.engineLevelDb[e] = (int)values[kConfigEngineLevelField + e];
        config.engineOutput[e] = (int)values[kConfigEngineOutputField + e];
        DecodeEqFields(values + kConfigEngineEqField + e * kConfigEngineEqFieldCount, config.engineEq[e]);
        const std::int32_t *x = values + kConfigEngineFxField + e * kConfigEngineFxFieldCount;
        KitFxConfig &fx = config.engineFx[e];
        for (int pad = 0; pad < kPadsPerEngine; ++pad) {
            for (int f = 0; f < kFxCount; ++f) fx.sends[pad][f] = (int)*x++;
        }
        for (int f = 0; f < kFxCount; ++f) {
            for (int p = 0; p < kFxParamCount; ++p) fx.params[f][p] = (int)*x++;
        }
        DecodeEqFields(x, fx.delayEq);
    }
    for (int slot = 0; slot < kSlotCount; ++slot) {
        const std::int32_t *v = values + kConfigHeaderCount + slot * kConfigSlotFieldCount;
        SlotConfig &s = config.slots[slot];
        s.sampleLengthSmpl = (int)v[0];
        s.sampleStartSmpl = (int)v[1];
        s.sampleEndSmpl = (int)v[2];
        s.sampleStartPm = (int)v[3];
        s.sampleEndPm = (int)v[4];
        s.sampleLoopPm = (int)v[5];
        s.sampleStartOffsetSmpl = (int)v[6];
        s.sampleEndOffsetSmpl = (int)v[7];
        s.sampleLoopOffsetSmpl = (int)v[8];
        s.sampleGainDb = (int)v[9];
        s.loopMode = (int)v[10];
        s.loopCrossfadePerc = (int)v[11];
        s.randomStartPerc = (int)v[12];
        s.mute = v[13] != 0;
        s.solo = v[14] != 0;
        s.rootKey = (int)v[15];
        s.octave = (int)v[16];
        s.coarse = (int)v[17];
        s.fine = (int)v[18];
        s.lfoRate = (int)v[19];
        s.lfoDepth = (int)v[20];
        s.lfoDelay = (int)v[21];
        s.lfoTarget = (int)v[22];
        s.lfoPhaseMode = (int)v[23];
        s.filterHpf = (int)v[24];
        s.filterGain = (int)v[25];
        s.filterLpf = (int)v[26];
        s.filterVelToEnv = (int)v[27];
        s.filterHpfReso = (int)v[28];
        s.filterLpfReso = (int)v[29];
        s.envAttack = (int)v[30];
        s.envRelease = (int)v[31];
        s.outputSpread = (int)v[32];
        s.outputPan = (int)v[33];
        s.outputLevel = (int)v[34];
        s.channel = (int)v[35];
        s.key = (int)v[36];
        s.velToLevel = (int)v[37];
        s.synthVoiceMode = (int)v[38];
        s.portamentoTime = (int)v[39];
        s.output = (int)v[40];
        s.envDecay = (int)v[41];
        s.envSustain = (int)v[42];
        s.filterEnv = (int)v[43];
        s.filterKeyToLpf = (int)v[44];
        s.filterBypass = v[45] != 0;
        s.sampleSingleCycleSmpl = (int)v[46];
        s.chorusMode = (int)v[47];
        s.filterLpfSlopeDb = (int)v[48];
        s.eqOn = v[49] != 0;
        s.filterHighQuality = v[50] != 0;
        s.polyVoiceCount = (int)v[51];
        s.outputSampleDelay = (int)v[52];
        s.filterBassComp = (int)v[53];
        for (int b = 0; b < kEqBandCount; ++b) {
            const std::int32_t *e = v + kConfigEqBandsField + b * kConfigEqBandFieldCount;
            s.eqBands[b].on = e[0] != 0;
            s.eqBands[b].freqDeciHz = (int)e[1];
            s.eqBands[b].gainDeciDb = (int)e[2];
            s.eqBands[b].qMilli = (int)e[3];
        }
        s.filterEnvSource = (int)v[kConfigFilterEnvSourceField];
        s.env2Attack = (int)v[kConfigFilterEnvSourceField + 1];
        s.env2Decay = (int)v[kConfigFilterEnvSourceField + 2];
        s.env2Sustain = (int)v[kConfigFilterEnvSourceField + 3];
        s.env2Release = (int)v[kConfigFilterEnvSourceField + 4];
        s.analog = (int)v[kConfigFilterEnvSourceField + 5];
        s.eqGainDeciDb = (int)v[kConfigFilterEnvSourceField + 6];
        s.chokeGroup = (int)v[kConfigChokeGroupField];
        s.oneShot = v[kConfigOneShotField] != 0;
        s.eqLfoSpeed = (int)v[kConfigEqLfoSpeedField];
        s.eqLfoDepth = (int)v[kConfigEqLfoDepthField];
        s.eqLowCutOn = v[kConfigEqLowCutOnField] != 0;
        s.eqLowCutFreqDeciHz = (int)v[kConfigEqLowCutFreqField];
    }
    return true;
}

} // namespace sampler
} // namespace oxo
