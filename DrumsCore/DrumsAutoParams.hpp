#pragma once

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdint>

#include "../EngineCore/MidiMap.hpp"
#include "DrumsDocument.hpp"

namespace oxo {
namespace drums {

inline constexpr int kDrumsAutoScene = 0;
inline constexpr int kDrumsAutoMasterOutput = 1;
inline constexpr int kDrumsAutoSwing = 2;

inline constexpr int kDrumsAutoTrackBase = 3;
inline constexpr int kDrumsTrackFieldLevel = 0;
inline constexpr int kDrumsTrackFieldMute = 1;
inline constexpr int kDrumsTrackFieldSolo = 2;
inline constexpr int kDrumsTrackFieldPattern = 3;
inline constexpr int kDrumsAutoTrackFieldCount = 4;

inline constexpr int kDrumsAutoKitFxBase =
    kDrumsAutoTrackBase + kEngineCount * kDrumsAutoTrackFieldCount;
inline constexpr int kDrumsAutoParamCount =
    kDrumsAutoKitFxBase + kEngineCount * oxo::sampler::kFxCount * oxo::sampler::kFxParamCount;
inline constexpr int kDrumsAutoDirtyWordCount = (kDrumsAutoParamCount + 63) / 64;

inline constexpr int DrumsAutoTrackIndex(int engine, int field) {
    return kDrumsAutoTrackBase + engine * kDrumsAutoTrackFieldCount + field;
}

inline constexpr int DrumsAutoKitFxIndex(int engine, int fx, int param) {
    return kDrumsAutoKitFxBase
        + (engine * oxo::sampler::kFxCount + fx) * oxo::sampler::kFxParamCount + param;
}

inline constexpr bool IsDrumsAutoTrackParam(int index) {
    return index >= kDrumsAutoTrackBase && index < kDrumsAutoKitFxBase;
}

inline constexpr int DrumsAutoTrackEngine(int index) {
    return (index - kDrumsAutoTrackBase) / kDrumsAutoTrackFieldCount;
}

inline constexpr int DrumsAutoTrackField(int index) {
    return (index - kDrumsAutoTrackBase) % kDrumsAutoTrackFieldCount;
}

inline constexpr bool IsDrumsAutoKitFxParam(int index) {
    return index >= kDrumsAutoKitFxBase && index < kDrumsAutoParamCount;
}

inline constexpr int DrumsAutoKitFxEngine(int index) {
    return (index - kDrumsAutoKitFxBase) / (oxo::sampler::kFxCount * oxo::sampler::kFxParamCount);
}

inline constexpr int DrumsAutoKitFxSlot(int index) {
    return ((index - kDrumsAutoKitFxBase) / oxo::sampler::kFxParamCount) % oxo::sampler::kFxCount;
}

inline constexpr int DrumsAutoKitFxParam(int index) {
    return (index - kDrumsAutoKitFxBase) % oxo::sampler::kFxParamCount;
}

inline constexpr bool IsActiveDrumsAutoParam(int index) {
    if (index < 0 || index >= kDrumsAutoParamCount) return false;
    if (IsDrumsAutoKitFxParam(index)) {
        const int fx = DrumsAutoKitFxSlot(index);
        const int param = DrumsAutoKitFxParam(index);
        return oxo::sampler::kFxParamSpecs[fx][param].key[0] != '\0';
    }
    return true;
}

inline constexpr bool IsDrumsAutoEngineConfigParam(int index) {
    if (!IsActiveDrumsAutoParam(index)) return false;
    if (index == kDrumsAutoMasterOutput) return true;
    if (IsDrumsAutoTrackParam(index)) {
        const int field = DrumsAutoTrackField(index);
        return field == kDrumsTrackFieldLevel || field == kDrumsTrackFieldMute
            || field == kDrumsTrackFieldSolo;
    }
    return IsDrumsAutoKitFxParam(index);
}

inline constexpr bool IsDrumsAutoSequencerSwitchParam(int index) {
    if (index == kDrumsAutoScene) return true;
    return IsDrumsAutoTrackParam(index) && DrumsAutoTrackField(index) == kDrumsTrackFieldPattern;
}

struct DrumsAutoRange {
    int lo = 0;
    int hi = 0;
    int def = 0;
};

inline constexpr DrumsAutoRange DrumsAutoParamRange(int index) {
    if (!IsActiveDrumsAutoParam(index)) return {0, 0, 0};
    if (index == kDrumsAutoScene) return {0, kSceneCount - 1, 0};
    if (index == kDrumsAutoMasterOutput) {
        return {kMasterOutputDbMin, kMasterOutputDbMax, kDefaultMasterOutputDb};
    }
    if (index == kDrumsAutoSwing) return {50, 75, 50};
    if (IsDrumsAutoTrackParam(index)) {
        switch (DrumsAutoTrackField(index)) {
            case kDrumsTrackFieldLevel: return {kEngineLevelDbMin, kEngineLevelDbMax, 0};
            case kDrumsTrackFieldMute: return {0, 1, 0};
            case kDrumsTrackFieldSolo: return {0, 1, 0};
            case kDrumsTrackFieldPattern: return {0, kPatternsPerEngine - 1, 0};
            default: return {0, 0, 0};
        }
    }
    const oxo::sampler::FxParamSpec &spec =
        oxo::sampler::kFxParamSpecs[DrumsAutoKitFxSlot(index)][DrumsAutoKitFxParam(index)];
    return {spec.min, spec.max, spec.def};
}

inline int ClampDrumsAutoParam(int index, int value) {
    const DrumsAutoRange range = DrumsAutoParamRange(index);
    return oxo::sampler::ClampInt(value, range.lo, range.hi);
}

enum class DrumsAutoDisplayKind {
    Range,
    OnOff,
    ReverbType,
    DelaySync,
    DelayDivision,
    Scene,
    Pattern,
};

inline constexpr DrumsAutoDisplayKind DrumsAutoParamDisplayKind(int index) {
    if (index == kDrumsAutoScene) return DrumsAutoDisplayKind::Scene;
    if (IsDrumsAutoTrackParam(index)) {
        switch (DrumsAutoTrackField(index)) {
            case kDrumsTrackFieldMute:
            case kDrumsTrackFieldSolo:
                return DrumsAutoDisplayKind::OnOff;
            case kDrumsTrackFieldPattern:
                return DrumsAutoDisplayKind::Pattern;
            default:
                return DrumsAutoDisplayKind::Range;
        }
    }
    if (IsDrumsAutoKitFxParam(index)) {
        const int fx = DrumsAutoKitFxSlot(index);
        const int param = DrumsAutoKitFxParam(index);
        if (param == oxo::sampler::kFxParamMute) return DrumsAutoDisplayKind::OnOff;
        if (fx == oxo::sampler::kFxReverb && param == oxo::sampler::kReverbType) {
            return DrumsAutoDisplayKind::ReverbType;
        }
        if (fx == oxo::sampler::kFxDelay && param == oxo::sampler::kDelaySync) {
            return DrumsAutoDisplayKind::DelaySync;
        }
        if (fx == oxo::sampler::kFxDelay && param == oxo::sampler::kDelayDivision) {
            return DrumsAutoDisplayKind::DelayDivision;
        }
    }
    return DrumsAutoDisplayKind::Range;
}

inline const char *const kDrumsDelayDivisionLabels[oxo::sampler::kDelayDivisionCount] = {
    "1/64", "1/32T", "1/32", "1/16T", "1/32D", "1/16", "1/8T", "1/16D", "1/8",
    "1/4T", "1/8D", "1/4", "1/2T", "1/4D", "1/2", "1/2D", "1 bar"
};

inline const char *DrumsAutoParamUnits(int index) {
    if (index == kDrumsAutoMasterOutput) return "dB";
    if (index == kDrumsAutoSwing) return "%";
    if (IsDrumsAutoTrackParam(index) && DrumsAutoTrackField(index) == kDrumsTrackFieldLevel) {
        return "dB";
    }
    if (IsDrumsAutoKitFxParam(index)) {
        const int fx = DrumsAutoKitFxSlot(index);
        const int param = DrumsAutoKitFxParam(index);
        if (fx == oxo::sampler::kFxReverb && param == oxo::sampler::kReverbPreDelay) return "ms";
        if (fx == oxo::sampler::kFxDelay && param == oxo::sampler::kDelayTimeMs) return "ms";
        if ((fx == oxo::sampler::kFxReverb && param == oxo::sampler::kReverbWidth)
            || (fx == oxo::sampler::kFxDelay && (param == oxo::sampler::kDelayFeedback || param == oxo::sampler::kDelayWidth))
            || (fx == oxo::sampler::kFxPhaser && param == oxo::sampler::kPhaserFeedback)) {
            return "%";
        }
    }
    return "";
}

inline const char *DrumsAutoKitFxParamName(int fx, int param) {
    using namespace oxo::sampler;
    if (param == kFxParamLevel) return "LEVEL";
    if (param == kFxParamMute) return "MUTE";
    if (param >= kFxParamSendTo && param < kFxParamSendTo + kFxCount) {
        static const char *const kTo[kFxCount] = {"TO FX A", "TO FX B", "TO FX C"};
        return kTo[param - kFxParamSendTo];
    }
    static const char *const kNames[kFxCount][kFxParamCount] = {
        {"", "", "", "", "TYPE", "PREDELAY", "SIZE", "DECAY", "DAMP", "WIDTH", "MUTE"},
        {"", "", "", "", "SYNC", "TIME SYNC", "TIME MS", "FEEDBACK", "WIDTH", "TONE", "MUTE"},
        {"", "", "", "", "STAGES", "FREQ", "FEEDBACK", "SPREAD", "RATE", "DEPTH", "MUTE"},
    };
    if (fx < 0 || fx >= kFxCount || param < 0 || param >= kFxParamCount) return "";
    return kNames[fx][param];
}

inline void FormatDrumsAutoParamTitle(int index, char *out, std::size_t outSize) {
    if (out == nullptr || outSize == 0) return;
    out[0] = '\0';
    if (!IsActiveDrumsAutoParam(index)) return;
    if (index == kDrumsAutoScene) {
        std::snprintf(out, outSize, "SCENE");
        return;
    }
    if (index == kDrumsAutoMasterOutput) {
        std::snprintf(out, outSize, "MASTER LEVEL");
        return;
    }
    if (index == kDrumsAutoSwing) {
        std::snprintf(out, outSize, "SWING");
        return;
    }
    if (IsDrumsAutoTrackParam(index)) {
        static const char *const kTrackNames[kDrumsAutoTrackFieldCount] = {
            "LEVEL", "MUTE", "SOLO", "PATTERN"
        };
        std::snprintf(out, outSize, "TRACK %d %s",
                      DrumsAutoTrackEngine(index) + 1,
                      kTrackNames[DrumsAutoTrackField(index)]);
        return;
    }
    const int engine = DrumsAutoKitFxEngine(index);
    const int fx = DrumsAutoKitFxSlot(index);
    const int param = DrumsAutoKitFxParam(index);
    std::snprintf(out, outSize, "TRACK %d FX %c %s",
                  engine + 1, 'A' + fx, DrumsAutoKitFxParamName(fx, param));
}

inline int ReadDrumsAutoParam(const PresetDoc &doc, int index, const int *pendingPatterns = nullptr) {
    if (!IsActiveDrumsAutoParam(index)) return 0;
    if (index == kDrumsAutoScene) return oxo::sampler::ClampInt(doc.selectedScene, 0, kSceneCount - 1);
    if (index == kDrumsAutoMasterOutput) {
        return oxo::sampler::ClampInt(doc.masterOutputDb, kMasterOutputDbMin, kMasterOutputDbMax);
    }
    if (index == kDrumsAutoSwing) return oxo::sampler::ClampInt(doc.swingPercent, 50, 75);
    if (IsDrumsAutoTrackParam(index)) {
        const int engine = DrumsAutoTrackEngine(index);
        const EngineDoc &e = doc.engines[(std::size_t)engine];
        switch (DrumsAutoTrackField(index)) {
            case kDrumsTrackFieldLevel:
                return oxo::sampler::ClampInt(e.levelDb, kEngineLevelDbMin, kEngineLevelDbMax);
            case kDrumsTrackFieldMute: return e.mute ? 1 : 0;
            case kDrumsTrackFieldSolo: return e.solo ? 1 : 0;
            case kDrumsTrackFieldPattern: {
                const int pat = (pendingPatterns != nullptr && pendingPatterns[engine] >= 0)
                    ? pendingPatterns[engine] : e.currentPattern;
                return oxo::sampler::ClampInt(pat, 0, kPatternsPerEngine - 1);
            }
            default: return 0;
        }
    }
    const int engine = DrumsAutoKitFxEngine(index);
    const int fx = DrumsAutoKitFxSlot(index);
    const int param = DrumsAutoKitFxParam(index);
    return oxo::sampler::ClampFxParam(fx, param, doc.engines[(std::size_t)engine].kit.fx.params[fx][param]);
}

inline bool WriteDrumsAutoParamToEngineConfig(oxo::sampler::EngineConfig &config, int index, int value) {
    if (!IsDrumsAutoEngineConfigParam(index)) return false;
    value = ClampDrumsAutoParam(index, value);
    if (index == kDrumsAutoMasterOutput) {
        if (config.masterOutputDb == value) return false;
        config.masterOutputDb = value;
        return true;
    }
    if (IsDrumsAutoTrackParam(index)) {
        const int engine = DrumsAutoTrackEngine(index);
        switch (DrumsAutoTrackField(index)) {
            case kDrumsTrackFieldLevel:
                if (config.engineLevelDb[engine] == value) return false;
                config.engineLevelDb[engine] = value;
                return true;
            case kDrumsTrackFieldMute: {
                const bool mute = value != 0;
                if (config.engineMute[engine] == mute) return false;
                config.engineMute[engine] = mute;
                return true;
            }
            case kDrumsTrackFieldSolo: {
                const bool solo = value != 0;
                if (config.engineSolo[engine] == solo) return false;
                config.engineSolo[engine] = solo;
                return true;
            }
            default: return false;
        }
    }
    const int engine = DrumsAutoKitFxEngine(index);
    const int fx = DrumsAutoKitFxSlot(index);
    const int param = DrumsAutoKitFxParam(index);
    int &stored = config.engineFx[engine].params[fx][param];
    if (stored == value) return false;
    stored = value;
    return true;
}

inline int ReadDrumsAutoParamFromEngineConfig(const oxo::sampler::EngineConfig &config, int index) {
    if (!IsDrumsAutoEngineConfigParam(index)) return 0;
    if (index == kDrumsAutoMasterOutput) return config.masterOutputDb;
    if (IsDrumsAutoTrackParam(index)) {
        const int engine = DrumsAutoTrackEngine(index);
        switch (DrumsAutoTrackField(index)) {
            case kDrumsTrackFieldLevel: return config.engineLevelDb[engine];
            case kDrumsTrackFieldMute: return config.engineMute[engine] ? 1 : 0;
            case kDrumsTrackFieldSolo: return config.engineSolo[engine] ? 1 : 0;
            default: return 0;
        }
    }
    return config.engineFx[DrumsAutoKitFxEngine(index)].params[DrumsAutoKitFxSlot(index)][DrumsAutoKitFxParam(index)];
}

struct DrumsAutoChange {
    int index = 0;
    int value = 0;
};

struct DrumsRecentAutomation {
    long long sampleTime[kDrumsAutoParamCount] = {};
    int value[kDrumsAutoParamCount] = {};
    bool seen[kDrumsAutoParamCount] = {};

    void Record(int index, int nativeValue, long long now) {
        if (!IsActiveDrumsAutoParam(index)) return;
        sampleTime[index] = now;
        value[index] = nativeValue;
        seen[index] = true;
    }

    void Clear() {
        for (int i = 0; i < kDrumsAutoParamCount; ++i) seen[i] = false;
    }

    bool RecentValue(int index, long long now, long long windowSamples, int &outValue) const {
        if (!IsActiveDrumsAutoParam(index) || !seen[index]) return false;
        if (now - sampleTime[index] > windowSamples) return false;
        outValue = value[index];
        return true;
    }
};

inline int ReassertRecentDrumsConfigAutomation(oxo::sampler::EngineConfig &config,
                                               const DrumsRecentAutomation &recent,
                                               long long now, long long windowSamples,
                                               DrumsAutoChange *outChanges) {
    int count = 0;
    for (int i = 0; i < kDrumsAutoParamCount; ++i) {
        if (!IsDrumsAutoEngineConfigParam(i)) continue;
        int v = 0;
        if (!recent.RecentValue(i, now, windowSamples, v)) continue;
        if (!WriteDrumsAutoParamToEngineConfig(config, i, v)) continue;
        if (outChanges != nullptr) outChanges[count] = {i, v};
        ++count;
    }
    return count;
}

struct DrumsPendingEchoes {
    static constexpr int kDepth = 16;
    int value[kDrumsAutoParamCount][kDepth] = {};
    int head[kDrumsAutoParamCount] = {};
    int count[kDrumsAutoParamCount] = {};

    void Push(int index, int v) {
        if (!IsActiveDrumsAutoParam(index)) return;
        int &h = head[index];
        int &c = count[index];
        if (c == kDepth) {
            h = (h + 1) % kDepth;
            --c;
        }
        value[index][(h + c) % kDepth] = v;
        ++c;
    }

    bool Consume(int index, int v) {
        if (!IsActiveDrumsAutoParam(index)) return false;
        int &h = head[index];
        int &c = count[index];
        for (int i = 0; i < c; ++i) {
            if (value[index][(h + i) % kDepth] == v) {
                h = (h + i + 1) % kDepth;
                c -= i + 1;
                return true;
            }
        }
        return false;
    }

    void Clear() {
        for (int i = 0; i < kDrumsAutoParamCount; ++i) head[i] = count[i] = 0;
    }
};

// Global MIDI-learn elements that directly drive EngineConfig fields
// (Master Volume, Track 1..4 Level, Track 1..4 Mute). -1 for everything else.
inline constexpr int DrumsAutoIndexForGlobalMidiMapElement(int element) {
    if (element == oxo::sampler::kMidiMapMasterOutput) return kDrumsAutoMasterOutput;
    const int levelEngine = oxo::sampler::TrackLevelEngineForMidiMapElement(element);
    if (levelEngine >= 0) return DrumsAutoTrackIndex(levelEngine, kDrumsTrackFieldLevel);
    const int muteEngine = oxo::sampler::TrackMuteEngineForMidiMapElement(element);
    if (muteEngine >= 0) return DrumsAutoTrackIndex(muteEngine, kDrumsTrackFieldMute);
    return -1;
}

// Applies one incoming CC to every matching global config element (channel and
// selected pad ignored). Writes only changed values and reports them in
// outChanges (capacity kMidiMapElementCount).
inline int ApplyGlobalMappedCC(oxo::sampler::EngineConfig &config,
                               const oxo::sampler::MidiCCMappings &mappings,
                               int ccNumber, int cc7,
                               DrumsAutoChange *outChanges) {
    if (ccNumber <= 0 || ccNumber > 127) return 0;
    int count = 0;
    for (int element = 0; element < oxo::sampler::kMidiMapElementCount; ++element) {
        if (mappings.cc[element] != ccNumber) continue;
        const int autoIndex = DrumsAutoIndexForGlobalMidiMapElement(element);
        if (autoIndex < 0) continue;
        const int value = oxo::sampler::ScaledValueForCC(element, cc7);
        if (!WriteDrumsAutoParamToEngineConfig(config, autoIndex, value)) continue;
        if (outChanges != nullptr) outChanges[count] = {autoIndex, value};
        ++count;
    }
    return count;
}

// Re-applies recent global CC values on top of a freshly adopted config push.
inline int ReassertRecentGlobalCCs(oxo::sampler::EngineConfig &config,
                                   const oxo::sampler::MidiCCMappings &mappings,
                                   const oxo::sampler::MidiMapRecentCC &recent,
                                   long long now, long long windowSamples,
                                   DrumsAutoChange *outChanges) {
    int count = 0;
    for (int element = 0; element < oxo::sampler::kMidiMapElementCount; ++element) {
        if (!recent.seen[element]) continue;
        if (mappings.cc[element] <= 0) continue;
        const int autoIndex = DrumsAutoIndexForGlobalMidiMapElement(element);
        if (autoIndex < 0) continue;
        if (now - recent.sampleTime[element] > windowSamples) continue;
        const int value = oxo::sampler::ScaledValueForCC(element, recent.cc7[element]);
        if (!WriteDrumsAutoParamToEngineConfig(config, autoIndex, value)) continue;
        if (outChanges != nullptr) outChanges[count] = {autoIndex, value};
        ++count;
    }
    return count;
}

} // namespace drums
} // namespace oxo
