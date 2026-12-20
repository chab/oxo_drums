#pragma once

#include "SamplerTypes.hpp"

// Global MIDI-learn CC mappings (element -> CC number, 0 = unassigned).
// The mapping is plugin-global (not per preset, not per slot): a learned CC
// drives the SAME element on every slot, targeted through the slot's MIDI
// channel field (both MULTI and SINGLE modes). CC values are absolute
// (0..127) and scale linearly onto the element's full range. Nothing is
// mapped by default (see MidiCCMappings).
//
// SWITCH ELEMENTS (MUTE / SOLO) are `bool` on SlotConfig and carry range
// {0, 1}, so the linear scaling above already thresholds them at CC 64
// ((cc * 1 + 63) / 127 flips exactly there) — no special case needed.
//
// ABSOLUTE ELEMENTS (the 8 sequencer SCENE buttons) are the exception to
// everything above: they address no slot and no SlotConfig field, and their
// CC's channel is IGNORED (one pad controller channel must reach all 8). The
// sampler engine only DETECTS them (SceneLaunchForCC) — the platform layer
// hands the press to the steps engine, which owns scene launching.

namespace oxo {
namespace sampler {

// Order is the wire format of the adapter's flat mapping buffer AND the
// Swift MIDILearnElement enum. KEEP IN SYNC (alphabetical element ids).
enum MidiMapElement : int {
    kMidiMapCoarse = 0,    // "coarse"
    kMidiMapEnvAttack,     // "env1_attack"
    kMidiMapEnvRelease,    // "env1_release"
    kMidiMapFilterGain,    // "filter_gain"
    kMidiMapFilterHpf,     // "filter_hpf"
    kMidiMapFilterLpf,     // "filter_lpf"
    kMidiMapFine,          // "fine"
    kMidiMapLfoDelay,      // "lfo_delay"
    kMidiMapLfoDepth,      // "lfo_depth"
    kMidiMapLfoRate,       // "lfo_rate"
    kMidiMapMute,          // "mute"      (switch)
    kMidiMapOctave,        // "octave"
    kMidiMapOutputLevel,   // "output_level"
    kMidiMapOutputPan,     // "output_pan"
    kMidiMapOutputSpread,  // "output_spread"
    kMidiMapSampleEndPm,   // "sample_end_pm"
    kMidiMapSampleLoopPm,  // "sample_loop_pm"
    kMidiMapSampleStartPm, // "sample_start_pm"
    kMidiMapScene1,        // "scene_1"   (absolute)
    kMidiMapScene2,        // "scene_2"   (absolute)
    kMidiMapScene3,        // "scene_3"   (absolute)
    kMidiMapScene4,        // "scene_4"   (absolute)
    kMidiMapScene5,        // "scene_5"   (absolute)
    kMidiMapScene6,        // "scene_6"   (absolute)
    kMidiMapScene7,        // "scene_7"   (absolute)
    kMidiMapScene8,        // "scene_8"   (absolute)
    kMidiMapSolo,          // "solo"      (switch)
    kMidiMapEnvDecay,      // "env1_decay"
    kMidiMapEnvSustain,    // "env1_sustain"
    kMidiMapFilterEnv,     // "filter_env"
    kMidiMapFilterLpfReso, // "filter_lpf_reso"
    kMidiMapFilterKeyToLpf, // "filter_key_to_lpf"
    kMidiMapFilterBypass,  // "filter_bypass" (switch)
    kMidiMapRecord,        // "record"    (absolute switch: >= 64 records, < 64 stops)
    kMidiMapWavePosition,  // "wave_position" (derived: permille of the wave count -> trim)
    kMidiMapTrimStart,     // "trim_start" (derived: permille of the file -> sampleStartSmpl)
    kMidiMapTrimEnd,       // "trim_end"   (derived: permille of the file -> sampleEndSmpl)
    kMidiMapSampleDelay,   // "output_sample_delay" (derived: knob POSITION -1000..1000 -> samples, cubic)
    kMidiMapEnv2Attack,    // "env2_attack"
    kMidiMapEnv2Decay,     // "env2_decay"
    kMidiMapEnv2Sustain,   // "env2_sustain"
    kMidiMapEnv2Release,   // "env2_release"
    kMidiMapSendA,         // "send_a"    (pad send: the kit's FX, not a slot field)
    kMidiMapSendB,         // "send_b"
    kMidiMapSendC,         // "send_c"
    kMidiMapMasterOutput,  // "master_output" (global: master volume -48..12 dB)
    kMidiMapTrack1Level,   // "track_1_level" (global: track 1..4 level -48..12 dB)
    kMidiMapTrack2Level,   // "track_2_level"
    kMidiMapTrack3Level,   // "track_3_level"
    kMidiMapTrack4Level,   // "track_4_level"
    kMidiMapTrack1Mute,    // "track_1_mute"  (global switch: >= 64 muted, < 64 unmuted)
    kMidiMapTrack2Mute,    // "track_2_mute"
    kMidiMapTrack3Mute,    // "track_3_mute"
    kMidiMapTrack4Mute,    // "track_4_mute"
    kMidiMapElementCount,
};

// Stable persistence key per element — `MIDILearnElement.id` on the Swift
// side. That is what the mac writes into its `midi_mappings_v1` app-group
// defaults dictionary and what the Windows editor writes into
// `midi_mappings.json`, so the two files stay readable by each other. KEEP IN
// SYNC with the enum above (the comments there are these strings).
inline const char *MidiMapElementId(int element) {
    switch (element) {
        case kMidiMapCoarse: return "coarse";
        case kMidiMapEnvAttack: return "env1_attack";
        case kMidiMapEnvRelease: return "env1_release";
        case kMidiMapFilterGain: return "filter_gain";
        case kMidiMapFilterHpf: return "filter_hpf";
        case kMidiMapFilterLpf: return "filter_lpf";
        case kMidiMapFine: return "fine";
        case kMidiMapLfoDelay: return "lfo_delay";
        case kMidiMapLfoDepth: return "lfo_depth";
        case kMidiMapLfoRate: return "lfo_rate";
        case kMidiMapMute: return "mute";
        case kMidiMapOctave: return "octave";
        case kMidiMapOutputLevel: return "output_level";
        case kMidiMapOutputPan: return "output_pan";
        case kMidiMapOutputSpread: return "output_spread";
        case kMidiMapSampleEndPm: return "sample_end_pm";
        case kMidiMapSampleLoopPm: return "sample_loop_pm";
        case kMidiMapSampleStartPm: return "sample_start_pm";
        case kMidiMapScene1: return "scene_1";
        case kMidiMapScene2: return "scene_2";
        case kMidiMapScene3: return "scene_3";
        case kMidiMapScene4: return "scene_4";
        case kMidiMapScene5: return "scene_5";
        case kMidiMapScene6: return "scene_6";
        case kMidiMapScene7: return "scene_7";
        case kMidiMapScene8: return "scene_8";
        case kMidiMapSolo: return "solo";
        case kMidiMapEnvDecay: return "env1_decay";
        case kMidiMapEnvSustain: return "env1_sustain";
        case kMidiMapFilterEnv: return "filter_env";
        case kMidiMapFilterLpfReso: return "filter_lpf_reso";
        case kMidiMapFilterKeyToLpf: return "filter_key_to_lpf";
        case kMidiMapFilterBypass: return "filter_bypass";
        case kMidiMapRecord: return "record";
        case kMidiMapWavePosition: return "wave_position";
        case kMidiMapTrimStart: return "trim_start";
        case kMidiMapTrimEnd: return "trim_end";
        case kMidiMapSampleDelay: return "output_sample_delay";
        case kMidiMapEnv2Attack: return "env2_attack";
        case kMidiMapEnv2Decay: return "env2_decay";
        case kMidiMapEnv2Sustain: return "env2_sustain";
        case kMidiMapEnv2Release: return "env2_release";
        case kMidiMapSendA: return "send_a";
        case kMidiMapSendB: return "send_b";
        case kMidiMapSendC: return "send_c";
        case kMidiMapMasterOutput: return "master_output";
        case kMidiMapTrack1Level: return "track_1_level";
        case kMidiMapTrack2Level: return "track_2_level";
        case kMidiMapTrack3Level: return "track_3_level";
        case kMidiMapTrack4Level: return "track_4_level";
        case kMidiMapTrack1Mute: return "track_1_mute";
        case kMidiMapTrack2Mute: return "track_2_mute";
        case kMidiMapTrack3Mute: return "track_3_mute";
        case kMidiMapTrack4Mute: return "track_4_mute";
        default: return "";
    }
}

// Short UI name per element, the one the manual-edit control wears (so a
// mapped move reads like a knob move in the "last changed" strip). Also the
// VST3 automation parameter title — see OxoSimpleParamIDs.h. The mac's own copy is `MIDILearnElement.displayName`.
inline const char *MidiMapElementDisplayName(int element) {
    switch (element) {
        case kMidiMapCoarse: return "COARSE";
        case kMidiMapEnvAttack: return "ENV1 ATTACK";
        case kMidiMapEnvRelease: return "ENV1 RELEASE";
        case kMidiMapFilterGain: return "GAIN";
        case kMidiMapFilterHpf: return "HPF";
        case kMidiMapFilterLpf: return "LPF";
        case kMidiMapFine: return "FINE";
        case kMidiMapLfoDelay: return "DELAY";
        case kMidiMapLfoDepth: return "DEPTH";
        case kMidiMapLfoRate: return "SPEED";
        case kMidiMapMute: return "MUTE";
        case kMidiMapOctave: return "OCTAVE";
        case kMidiMapOutputLevel: return "LEVEL";
        case kMidiMapOutputPan: return "PAN";
        case kMidiMapOutputSpread: return "SPREAD";
        case kMidiMapSampleEndPm: return "END";
        case kMidiMapSampleLoopPm: return "LOOP";
        case kMidiMapSampleStartPm: return "START";
        case kMidiMapScene1: return "SCENE 1";
        case kMidiMapScene2: return "SCENE 2";
        case kMidiMapScene3: return "SCENE 3";
        case kMidiMapScene4: return "SCENE 4";
        case kMidiMapScene5: return "SCENE 5";
        case kMidiMapScene6: return "SCENE 6";
        case kMidiMapScene7: return "SCENE 7";
        case kMidiMapScene8: return "SCENE 8";
        case kMidiMapSolo: return "SOLO";
        case kMidiMapEnvDecay: return "ENV1 DECAY";
        case kMidiMapEnvSustain: return "ENV1 SUSTAIN";
        case kMidiMapFilterEnv: return "ENV AMOUNT";
        case kMidiMapFilterLpfReso: return "RES";
        case kMidiMapFilterKeyToLpf: return "KEY > LPF";
        case kMidiMapFilterBypass: return "FILTER";
        case kMidiMapRecord: return "REC";
        case kMidiMapWavePosition: return "SLICE";
        case kMidiMapTrimStart: return "TRIM START";
        case kMidiMapTrimEnd: return "TRIM END";
        case kMidiMapSampleDelay: return "SAMPLE DELAY";
        case kMidiMapEnv2Attack: return "ENV2 ATTACK";
        case kMidiMapEnv2Decay: return "ENV2 DECAY";
        case kMidiMapEnv2Sustain: return "ENV2 SUSTAIN";
        case kMidiMapEnv2Release: return "ENV2 RELEASE";
        case kMidiMapSendA: return "SEND FX A";
        case kMidiMapSendB: return "SEND FX B";
        case kMidiMapSendC: return "SEND FX C";
        case kMidiMapMasterOutput: return "VOLUME";
        case kMidiMapTrack1Level: return "TRACK 1 LEVEL";
        case kMidiMapTrack2Level: return "TRACK 2 LEVEL";
        case kMidiMapTrack3Level: return "TRACK 3 LEVEL";
        case kMidiMapTrack4Level: return "TRACK 4 LEVEL";
        case kMidiMapTrack1Mute: return "TRACK 1 MUTE";
        case kMidiMapTrack2Mute: return "TRACK 2 MUTE";
        case kMidiMapTrack3Mute: return "TRACK 3 MUTE";
        case kMidiMapTrack4Mute: return "TRACK 4 MUTE";
        default: return "";
    }
}

struct MidiCCMappings {
    // CC number per element, 0 = unassigned (CC 0 / Bank Select can't be
    // learned). NO factory assignments: hosts/controllers replay controller
    // state (e.g. mod wheel = 0) on session load, so any default mapping
    // would silently reset the mapped parameter.
    int cc[kMidiMapElementCount] = {};
};

inline MidiCCMappings DefaultMidiCCMappings() {
    return MidiCCMappings{};
}

struct MidiMapRange {
    int lo = 0;
    int hi = 0;
};

inline MidiMapRange RangeForMidiMapElement(int element) {
    switch (element) {
        case kMidiMapCoarse: return {-12, 12};
        case kMidiMapEnvAttack: return {0, 100};
        case kMidiMapEnvRelease: return {0, 100};
        case kMidiMapFilterGain: return {0, 100};
        case kMidiMapFilterHpf: return {0, 100};
        case kMidiMapFilterLpf: return {0, kFilterFineMax};
        case kMidiMapFine: return {-50, 50};
        case kMidiMapLfoDelay: return {0, 100};
        case kMidiMapLfoDepth: return {0, 100};
        case kMidiMapLfoRate: return {0, 100};
        case kMidiMapMute: return {0, 1};
        case kMidiMapOctave: return {-2, 2};
        case kMidiMapOutputLevel: return {0, 100};
        case kMidiMapOutputPan: return {0, 100};
        case kMidiMapOutputSpread: return {-50, 50};
        case kMidiMapSampleEndPm: return {0, 1000};
        case kMidiMapSampleLoopPm: return {0, 1000};
        case kMidiMapSampleStartPm: return {0, 1000};
        case kMidiMapSolo: return {0, 1};
        case kMidiMapEnvDecay: return {0, 100};
        case kMidiMapEnvSustain: return {0, 100};
        case kMidiMapFilterEnv: return {0, kFilterFineMax};
        case kMidiMapFilterLpfReso: return {0, 100};
        case kMidiMapFilterKeyToLpf: return {0, 100};
        case kMidiMapFilterBypass: return {0, 1};
        case kMidiMapRecord: return {0, 1};
        case kMidiMapWavePosition: return {0, 1000};
        case kMidiMapTrimStart: return {0, 1000};
        case kMidiMapTrimEnd: return {0, 1000};
        case kMidiMapSampleDelay: return {-kSampleDelayKnobPositionMax, kSampleDelayKnobPositionMax};
        case kMidiMapEnv2Attack: return {0, 100};
        case kMidiMapEnv2Decay: return {0, 100};
        case kMidiMapEnv2Sustain: return {0, 100};
        case kMidiMapEnv2Release: return {0, 100};
        case kMidiMapSendA: return {0, 100};
        case kMidiMapSendB: return {0, 100};
        case kMidiMapSendC: return {0, 100};
        case kMidiMapMasterOutput: return {-48, 12};
        case kMidiMapTrack1Level:
        case kMidiMapTrack2Level:
        case kMidiMapTrack3Level:
        case kMidiMapTrack4Level: return {-48, 12};
        case kMidiMapTrack1Mute:
        case kMidiMapTrack2Mute:
        case kMidiMapTrack3Mute:
        case kMidiMapTrack4Mute: return {0, 1};
        default:
            // Scenes are momentary switches: {0, 1} thresholds the press at
            // CC 64 like MUTE / SOLO.
            if (element >= kMidiMapScene1 && element <= kMidiMapScene8) return {0, 1};
            return {0, 0};
    }
}

inline constexpr int kMidiMapSceneCount = 8;

inline constexpr bool IsSceneMidiMapElement(int element) {
    return element >= kMidiMapScene1 && element <= kMidiMapScene8;
}

inline constexpr bool IsTrackLevelMidiMapElement(int element) {
    return element >= kMidiMapTrack1Level && element <= kMidiMapTrack4Level;
}

inline constexpr int TrackLevelEngineForMidiMapElement(int element) {
    return IsTrackLevelMidiMapElement(element) ? element - kMidiMapTrack1Level : -1;
}

inline constexpr int MidiMapElementForTrackLevel(int engine) {
    return (engine >= 0 && engine < kEngineCount) ? kMidiMapTrack1Level + engine : -1;
}

inline constexpr bool IsTrackMuteMidiMapElement(int element) {
    return element >= kMidiMapTrack1Mute && element <= kMidiMapTrack4Mute;
}

inline constexpr int TrackMuteEngineForMidiMapElement(int element) {
    return IsTrackMuteMidiMapElement(element) ? element - kMidiMapTrack1Mute : -1;
}

inline constexpr int MidiMapElementForTrackMute(int engine) {
    return (engine >= 0 && engine < kEngineCount) ? kMidiMapTrack1Mute + engine : -1;
}

inline constexpr bool IsGlobalConfigMidiMapElement(int element) {
    return element == kMidiMapMasterOutput || IsTrackLevelMidiMapElement(element)
        || IsTrackMuteMidiMapElement(element);
}

inline constexpr bool IsGlobalMidiMapElement(int element) {
    return IsSceneMidiMapElement(element) || IsGlobalConfigMidiMapElement(element);
}

// Elements that own no slot field: global elements (scenes, track volume/mute,
// master volume) and RECORD (the capture switch). All channel-agnostic.
inline constexpr bool IsAbsoluteMidiMapElement(int element) {
    return IsGlobalMidiMapElement(element) || element == kMidiMapRecord;
}

// PAD SENDS (Oxo Drums' mixer SEND FX A / B / C): per pad, but held by the
// pad's KIT (EngineConfig::engineFx[engine].sends[pad][fx]), not by its
// SlotConfig — written through the config-level accessors below.
inline constexpr bool IsPadSendMidiMapElement(int element) {
    return element >= kMidiMapSendA && element <= kMidiMapSendC;
}

inline constexpr int PadSendFxForMidiMapElement(int element) {
    return IsPadSendMidiMapElement(element) ? element - kMidiMapSendA : -1;
}

inline constexpr int SceneIndexForMidiMapElement(int element) {
    return IsSceneMidiMapElement(element) ? element - kMidiMapScene1 : -1;
}


inline constexpr int MidiMapElementForSceneIndex(int sceneIndex) {
    return (sceneIndex >= 0 && sceneIndex < kMidiMapSceneCount)
        ? kMidiMapScene1 + sceneIndex
        : -1;
}

// Absolute CC pickup: 0..127 -> [lo..hi], linear, rounded to nearest.
inline int ScaledValueForCC(int element, int cc7) {
    const MidiMapRange range = RangeForMidiMapElement(element);
    const int value = ClampInt(cc7, 0, 127);
    const long span = (long)range.hi - (long)range.lo;
    return range.lo + (int)((value * span + 63) / 127);
}

// Which scene an incoming CC launches: the lowest scene mapped to `ccNumber`
// whose scaled value reads as a PRESS (cc7 >= 64) — a release launches
// nothing, and the CC's channel is deliberately not consulted. -1 = none.
inline int SceneLaunchForCC(const MidiCCMappings &mappings, int ccNumber, int cc7) {
    if (ccNumber <= 0 || ccNumber > 127) return -1;
    for (int scene = 0; scene < kMidiMapSceneCount; ++scene) {
        const int element = MidiMapElementForSceneIndex(scene);
        if (mappings.cc[element] != ccNumber) continue;
        if (ScaledValueForCC(element, cc7) == 0) continue;
        return scene;
    }
    return -1;
}

// Rising-edge scene press (Oxo Steps convention): fires once when a CC crosses
// < 64 -> >= 64 (release ignored; held pad / swept knob won't re-fire).
inline int SceneLaunchForCCEdge(const MidiCCMappings &mappings, int ccNumber, int prevCC7, int cc7) {
    if (prevCC7 >= 64 || cc7 < 64) return -1;
    return SceneLaunchForCC(mappings, ccNumber, cc7);
}

// RECORD switch state for an incoming CC: 1 = start capturing, 0 = stop,
// -1 = the CC is not the RECORD mapping. Channel deliberately ignored.
inline int RecordSwitchForCC(const MidiCCMappings &mappings, int ccNumber, int cc7) {
    if (ccNumber <= 0 || ccNumber > 127) return -1;
    if (mappings.cc[kMidiMapRecord] != ccNumber) return -1;
    return ScaledValueForCC(kMidiMapRecord, cc7);
}

inline int &SlotFieldForMidiMapElement(SlotConfig &slot, int element) {
    switch (element) {
        case kMidiMapCoarse: return slot.coarse;
        case kMidiMapEnvAttack: return slot.envAttack;
        case kMidiMapEnvRelease: return slot.envRelease;
        case kMidiMapFilterGain: return slot.filterGain;
        case kMidiMapFilterHpf: return slot.filterHpf;
        case kMidiMapFilterLpf: return slot.filterLpf;
        case kMidiMapFine: return slot.fine;
        case kMidiMapLfoDelay: return slot.lfoDelay;
        case kMidiMapLfoDepth: return slot.lfoDepth;
        case kMidiMapLfoRate: return slot.lfoRate;
        case kMidiMapOctave: return slot.octave;
        case kMidiMapOutputLevel: return slot.outputLevel;
        case kMidiMapOutputPan: return slot.outputPan;
        case kMidiMapOutputSpread: return slot.outputSpread;
        case kMidiMapSampleEndPm: return slot.sampleEndPm;
        case kMidiMapSampleLoopPm: return slot.sampleLoopPm;
        case kMidiMapSampleStartPm: return slot.sampleStartPm;
        case kMidiMapEnvDecay: return slot.envDecay;
        case kMidiMapEnvSustain: return slot.envSustain;
        case kMidiMapFilterEnv: return slot.filterEnv;
        case kMidiMapFilterLpfReso: return slot.filterLpfReso;
        case kMidiMapFilterKeyToLpf: return slot.filterKeyToLpf;
        case kMidiMapEnv2Attack: return slot.env2Attack;
        case kMidiMapEnv2Decay: return slot.env2Decay;
        case kMidiMapEnv2Sustain: return slot.env2Sustain;
        case kMidiMapEnv2Release: return slot.env2Release;
        default: return slot.coarse;
    }
}

// MUTE / SOLO are `bool` on SlotConfig, so they cannot travel through
// SlotFieldForMidiMapElement's `int&`. nullptr = not a switch element.
inline bool *SlotSwitchFieldForMidiMapElement(SlotConfig &slot, int element) {
    switch (element) {
        case kMidiMapMute: return &slot.mute;
        case kMidiMapSolo: return &slot.solo;
        case kMidiMapFilterBypass: return &slot.filterBypass;
        default: return nullptr;
    }
}

inline bool IsSwitchMidiMapElement(int element) {
    return element == kMidiMapMute || element == kMidiMapSolo ||
           element == kMidiMapFilterBypass;
}

// The element's 0/1 reads as the control's state as the user sees it: FILTER
// is ON at 1 (CC >= 64) while its slot field stores the BYPASS, so that one is
// stored inverted.
inline bool IsInvertedSwitchMidiMapElement(int element) {
    return element == kMidiMapFilterBypass;
}

inline bool SwitchFieldValueForMidiMapElement(int element, int value) {
    return (value != 0) != IsInvertedSwitchMidiMapElement(element);
}

inline int MidiMapElementValueForSwitchField(int element, bool field) {
    return (field != IsInvertedSwitchMidiMapElement(element)) ? 1 : 0;
}

// ---- WAVE POSITION (single-cycle wavetable browsing) ------------------------
//
// The trim [sampleStartSmpl, sampleEndSmpl) IS the truth; POSITION is derived
// from it. Whole cycles only: a partial tail cycle is not a wave.
//
// Third encoding of sampleSingleCycleSmpl: a FREE length lock ("Current (N)"),
// option = -(kSingleCycleFreeLockBase + N). END = START + N, no wave grid,
// the pair slides freely. Swift twins: SampleSlot.singleCycleFreeLockBase,
// freeLockLength, lockedTrimLengthSmpl, setLockedTrimStart.
inline constexpr int kSingleCycleFreeLockBase = 1 << 24;

// N of a free lock option, 0 for every other encoding.
inline int SingleCycleFreeLockLength(int option) {
    return option < -kSingleCycleFreeLockBase ? -option - kSingleCycleFreeLockBase : 0;
}

// Effective cycle in frames for THIS file: a positive option is the length
// itself, a negative one -N splits the file into N waves. 0 = OFF / no file /
// free lock. Swift twin: SampleSlot.singleCycleFrames.
inline int SingleCycleFrames(int option, int sampleLengthSmpl) {
    if (option > 0) return option;
    if (SingleCycleFreeLockLength(option) > 0) return 0;
    if (option < 0 && sampleLengthSmpl > 0) return sampleLengthSmpl / -option;
    return 0;
}

// Free length lock in frames for THIS file (0 = none / file too short).
inline int LockedTrimLength(const SlotConfig &slot) {
    const int lock = SingleCycleFreeLockLength(slot.sampleSingleCycleSmpl);
    return lock > 0 && lock <= slot.sampleLengthSmpl ? lock : 0;
}

// Free lock: START = `start` clamped so END fits, END = START + lock.
// false = no lock or already there.
inline bool SetSlotLockedTrimStart(SlotConfig &slot, int start) {
    const int lock = LockedTrimLength(slot);
    if (lock <= 0) return false;
    const int next = ClampInt(start, 0, slot.sampleLengthSmpl - lock);
    if (next == slot.sampleStartSmpl && next + lock == slot.sampleEndSmpl) return false;
    slot.sampleStartSmpl = next;
    slot.sampleEndSmpl = next + lock;
    return true;
}

inline int WaveCountForSlot(int sampleLengthSmpl, int singleCycleOption) {
    const int cycle = SingleCycleFrames(singleCycleOption, sampleLengthSmpl);
    if (cycle <= 0 || sampleLengthSmpl <= 0) return 0;
    return sampleLengthSmpl / cycle;
}

// Permille of the wave range (0 = first wave, 1000 = last) -> wave index.
inline int WaveIndexForPermille(int permille, int waveCount) {
    if (waveCount <= 1) return 0;
    const long scaled = (long)ClampInt(permille, 0, 1000) * (waveCount - 1);
    return (int)((scaled + 500) / 1000);
}

// Wave the trim sits on (0-based), from TRIM START. Swift twin: `waveIndex`.
inline int WaveIndexForSlot(const SlotConfig &slot) {
    const int waveCount = WaveCountForSlot(slot.sampleLengthSmpl, slot.sampleSingleCycleSmpl);
    if (waveCount <= 0) return 0;
    const int cycle = SingleCycleFrames(slot.sampleSingleCycleSmpl, slot.sampleLengthSmpl);
    return ClampInt(slot.sampleStartSmpl / cycle, 0, waveCount - 1);
}

// New audio under the slot's single-cycle option (a load, a take): call
// with the OLD audio's length / trim still in `slot`; sets the new length
// and the trim. The option is KEPT (a wavetable folder shares one format)
// and so is the POSITION, as a permille of the wave range: the trim lands
// on that wave of the new file. A free lock that fits starts at 0. A cycle
// / lock the new file cannot hold falls back to OFF (trim = whole file).
// `Slot` = SlotConfig or SamplePresetSlotDoc. Swift twin (Oxo Simple's
// rule): SampleSlot.replaceAudio.
template <typename Slot>
inline void PlaceTrimOnNewAudio(Slot &slot, int newLength) {
    const int option = slot.sampleSingleCycleSmpl;
    const int oldCount = WaveCountForSlot(slot.sampleLengthSmpl, option);
    int permille = 0;
    if (oldCount > 1) {
        const int wave = ClampInt(slot.sampleStartSmpl / SingleCycleFrames(option, slot.sampleLengthSmpl), 0, oldCount - 1);
        permille = (wave * 1000 + (oldCount - 1) / 2) / (oldCount - 1);
    }
    const int length = newLength > 0 ? newLength : 0;
    const int count = WaveCountForSlot(length, option);
    const int lock = SingleCycleFreeLockLength(option);
    slot.sampleLengthSmpl = length;
    slot.sampleStartSmpl = 0;
    slot.sampleEndSmpl = length;
    if (count > 0) {
        const int cycle = SingleCycleFrames(option, length);
        slot.sampleStartSmpl = WaveIndexForPermille(permille, count) * cycle;
        slot.sampleEndSmpl = slot.sampleStartSmpl + cycle;
    } else if (lock > 0 && lock <= length) {
        slot.sampleEndSmpl = lock;
    } else {
        slot.sampleSingleCycleSmpl = 0;
    }
}

// POSITION as the MIDI element / host parameter sees it: permille of the
// wave range (inverse of WaveIndexForPermille). Swift twin:
// `wavePositionPermille`.
inline int WavePositionPermilleForSlot(const SlotConfig &slot) {
    const int waveCount = WaveCountForSlot(slot.sampleLengthSmpl, slot.sampleSingleCycleSmpl);
    if (waveCount <= 1) return 0;
    return (WaveIndexForSlot(slot) * 1000 + (waveCount - 1) / 2) / (waveCount - 1);
}

// Places the trim on wave `waveIndex`. false = not in wavetable mode or the
// trim already sits there (mirrors the "only report changes" contract).
inline bool SetSlotTrimToWave(SlotConfig &slot, int waveIndex) {
    const int waveCount = WaveCountForSlot(slot.sampleLengthSmpl, slot.sampleSingleCycleSmpl);
    if (waveCount <= 0) return false;
    const int cycle = SingleCycleFrames(slot.sampleSingleCycleSmpl, slot.sampleLengthSmpl);
    const int index = ClampInt(waveIndex, 0, waveCount - 1);
    const int start = index * cycle;
    const int end = start + cycle;
    if (slot.sampleStartSmpl == start && slot.sampleEndSmpl == end) return false;
    slot.sampleStartSmpl = start;
    slot.sampleEndSmpl = end;
    return true;
}

// ---- TRIM START / TRIM END as MIDI elements ---------------------------------
//
// Permille of the whole FILE (0 = first frame, 1000 = sampleLengthSmpl); the
// frames stay the truth. Mirrors the Swift trim setters
// (`setSelectedSlotSampleStartSmpl` / `...EndSmpl`): the moved marker pushes
// the other one to keep at least one frame, and while single cycle is ON the
// markers only ever land on whole waves (START picks the nearest wave, END
// the wave that ends nearest); under a free length lock the moved marker
// drags the other along. Swift twins: `SampleSlot.trimStartPermille`,
// `trimEndPermille`, `setTrimStartPermille`, `setTrimEndPermille`.
inline int PermilleOfFrames(int frames, int sampleLengthSmpl) {
    if (sampleLengthSmpl <= 0) return 0;
    const long scaled = (long)ClampInt(frames, 0, sampleLengthSmpl) * 1000;
    return (int)((scaled + sampleLengthSmpl / 2) / sampleLengthSmpl);
}

inline int FramesForPermille(int permille, int sampleLengthSmpl) {
    if (sampleLengthSmpl <= 0) return 0;
    const long scaled = (long)ClampInt(permille, 0, 1000) * sampleLengthSmpl;
    return (int)((scaled + 500) / 1000);
}

inline bool SetSlotTrimStartPermille(SlotConfig &slot, int permille) {
    const int length = slot.sampleLengthSmpl;
    if (length <= 0) return false;
    const int frame = FramesForPermille(permille, length);
    const int cycle = SingleCycleFrames(slot.sampleSingleCycleSmpl, length);
    if (cycle > 0) return SetSlotTrimToWave(slot, (frame + cycle / 2) / cycle);
    if (LockedTrimLength(slot) > 0) return SetSlotLockedTrimStart(slot, frame);
    const int start = ClampInt(frame, 0, length - 1);
    if (start == slot.sampleStartSmpl) return false;
    slot.sampleStartSmpl = start;
    if (slot.sampleEndSmpl <= start) slot.sampleEndSmpl = start + 1;
    return true;
}

inline bool SetSlotTrimEndPermille(SlotConfig &slot, int permille) {
    const int length = slot.sampleLengthSmpl;
    if (length <= 0) return false;
    const int frame = FramesForPermille(permille, length);
    const int cycle = SingleCycleFrames(slot.sampleSingleCycleSmpl, length);
    if (cycle > 0) return SetSlotTrimToWave(slot, (frame - cycle + cycle / 2) / cycle);
    const int lock = LockedTrimLength(slot);
    if (lock > 0) return SetSlotLockedTrimStart(slot, frame - lock);
    const int end = ClampInt(frame, 1, length);
    if (end == slot.sampleEndSmpl) return false;
    slot.sampleEndSmpl = end;
    if (slot.sampleStartSmpl >= end) slot.sampleStartSmpl = end - 1;
    return true;
}

// Elements whose value is not a slot field verbatim: POSITION and the two
// trim markers (views of the trim), and SAMPLE DELAY (a knob position, the
// cubic law's inverse of the stored samples).
inline constexpr bool IsDerivedMidiMapElement(int element) {
    return element == kMidiMapWavePosition || element == kMidiMapTrimStart ||
           element == kMidiMapTrimEnd || element == kMidiMapSampleDelay;
}

inline int ReadDerivedMidiMapElement(const SlotConfig &slot, int element) {
    switch (element) {
        case kMidiMapWavePosition: return WavePositionPermilleForSlot(slot);
        case kMidiMapTrimStart: return PermilleOfFrames(slot.sampleStartSmpl, slot.sampleLengthSmpl);
        case kMidiMapTrimEnd: return PermilleOfFrames(slot.sampleEndSmpl, slot.sampleLengthSmpl);
        case kMidiMapSampleDelay: return KnobPositionForSampleDelay(slot.outputSampleDelay);
        default: return 0;
    }
}

// false = not a derived element, or the stored value did not move (the
// trim's FRAMES, the delay's SAMPLES).
inline bool WriteDerivedMidiMapElement(SlotConfig &slot, int element, int value) {
    switch (element) {
        case kMidiMapWavePosition: {
            const int waveCount = WaveCountForSlot(slot.sampleLengthSmpl, slot.sampleSingleCycleSmpl);
            return SetSlotTrimToWave(slot, WaveIndexForPermille(value, waveCount));
        }
        case kMidiMapTrimStart: return SetSlotTrimStartPermille(slot, value);
        case kMidiMapTrimEnd: return SetSlotTrimEndPermille(slot, value);
        case kMidiMapSampleDelay: {
            const int samples = SampleDelayForKnobPosition(value);
            if (samples == slot.outputSampleDelay) return false;
            slot.outputSampleDelay = samples;
            return true;
        }
        default: return false;
    }
}

// Writes the element's value into the slot, whatever the field's type.
// Returns false when the field already held it — the callers report only
// actual changes.
inline bool WriteSlotFieldForMidiMapElement(SlotConfig &slot, int element, int value) {
    // Absolute elements and the pad sends own no slot field (and must never
    // fall through to SlotFieldForMidiMapElement's `slot.coarse` default).
    if (IsAbsoluteMidiMapElement(element) || IsPadSendMidiMapElement(element)) return false;
    if (IsDerivedMidiMapElement(element)) return WriteDerivedMidiMapElement(slot, element, value);
    if (bool *switchField = SlotSwitchFieldForMidiMapElement(slot, element)) {
        const bool on = SwitchFieldValueForMidiMapElement(element, value);
        if (*switchField == on) return false;
        *switchField = on;
        return true;
    }
    int &field = SlotFieldForMidiMapElement(slot, element);
    if (field == value) return false;
    field = value;
    return true;
}

// Reads the element's value from the slot, whatever the field's type
// (switches as 0/1, POSITION derived from the trim, absolute elements 0).
// The read twin of WriteSlotFieldForMidiMapElement.
inline int ReadSlotFieldForMidiMapElement(const SlotConfig &slot, int element) {
    if (IsAbsoluteMidiMapElement(element) || IsPadSendMidiMapElement(element)) return 0;
    if (IsDerivedMidiMapElement(element)) return ReadDerivedMidiMapElement(slot, element);
    SlotConfig copy = slot; // the field accessors are non-const; plain ints, cheap
    if (const bool *switchField = SlotSwitchFieldForMidiMapElement(copy, element)) {
        return MidiMapElementValueForSwitchField(element, *switchField);
    }
    return SlotFieldForMidiMapElement(copy, element);
}

// The element's field for slot `slotIndex` anywhere in the config: the pad
// sends in the slot's kit, everything else in the slot. Same contract as the
// slot-level pair above.
inline bool WriteConfigFieldForMidiMapElement(EngineConfig &config, int slotIndex, int element, int value) {
    if (slotIndex < 0 || slotIndex >= kSlotCount) return false;
    const int fx = PadSendFxForMidiMapElement(element);
    if (fx < 0) return WriteSlotFieldForMidiMapElement(config.slots[slotIndex], element, value);
    int &send = config.engineFx[SlotEngine(slotIndex)].sends[SlotPad(slotIndex)][fx];
    if (send == value) return false;
    send = value;
    return true;
}

inline int ReadConfigFieldForMidiMapElement(const EngineConfig &config, int slotIndex, int element) {
    if (slotIndex < 0 || slotIndex >= kSlotCount) return 0;
    const int fx = PadSendFxForMidiMapElement(element);
    if (fx < 0) return ReadSlotFieldForMidiMapElement(config.slots[slotIndex], element);
    return config.engineFx[SlotEngine(slotIndex)].sends[SlotPad(slotIndex)][fx];
}

struct MidiMapChange {
    int slotIndex = 0;
    int element = 0;
    int value = 0;
};

// ApplyMappedCC target: every slot (Oxo Simple's omni behaviour).
inline constexpr int kMidiMapAllSlots = -1;

// Applies one incoming CC to `targetSlot` — Oxo Drums drives the SELECTED
// pad, the one the panel shows — or to every slot (kMidiMapAllSlots) for
// every element mapped to that CC. Channel is ignored (omni). Writes only
// values that actually change and reports them in outChanges (capacity
// kSlotCount * kMidiMapElementCount). Returns the number of changes.
inline int ApplyMappedCC(EngineConfig &config, const MidiCCMappings &mappings,
                         int channel, int ccNumber, int cc7,
                         MidiMapChange *outChanges, int targetSlot = kMidiMapAllSlots) {
    (void)channel;
    if (ccNumber <= 0 || ccNumber > 127) return 0;
    if (targetSlot >= kSlotCount) return 0;
    const int first = targetSlot < 0 ? 0 : targetSlot;
    const int last = targetSlot < 0 ? kSlotCount - 1 : targetSlot;
    int count = 0;
    for (int element = 0; element < kMidiMapElementCount; ++element) {
        if (mappings.cc[element] != ccNumber) continue;
        if (IsAbsoluteMidiMapElement(element)) continue; // see SceneLaunchForCC
        const int value = ScaledValueForCC(element, cc7);
        for (int slotIndex = first; slotIndex <= last; ++slotIndex) {
            if (!WriteConfigFieldForMidiMapElement(config, slotIndex, element, value)) continue;
            outChanges[count++] = {slotIndex, element, value};
        }
    }
    return count;
}

// A full config push (UI knob drag -> adoptPreset -> mailbox) carries the
// UI's copy of every field, which lags the render thread's CC stream by up
// to one UI poll (~33 ms) — long enough to audibly stomp a fast CC gate
// sequence mid-transition. Fix: the render thread remembers the last CC it
// applied per element and re-asserts RECENT values right after adopting a
// pushed config, so an active CC stream always wins. Values older than the
// window expire, so manual UI edits of a mapped element win once the
// controller goes quiet.
inline constexpr double kMidiMapReassertSeconds = 2.0;

// Last CC seen per mapped element (render-owned; times are host samples).
struct MidiMapRecentCC {
    long long sampleTime[kMidiMapElementCount] = {};
    int cc7[kMidiMapElementCount] = {};
    int channel[kMidiMapElementCount] = {};
    bool seen[kMidiMapElementCount] = {};

    // Records for every element mapped to this CC, regardless of slot
    // channel match: the pushed config may re-target slots later.
    void Record(const MidiCCMappings &mappings, int ccChannel, int ccNumber,
                int ccValue, long long now) {
        if (ccNumber <= 0 || ccNumber > 127) return;
        for (int element = 0; element < kMidiMapElementCount; ++element) {
            if (mappings.cc[element] != ccNumber) continue;
            sampleTime[element] = now;
            cc7[element] = ccValue;
            channel[element] = ccChannel;
            seen[element] = true;
        }
    }

    // Call when the mapping table is replaced: recorded values refer to the
    // old element->CC assignments.
    void Clear() {
        for (int element = 0; element < kMidiMapElementCount; ++element) {
            seen[element] = false;
        }
    }
};

// Re-applies recent CC values on top of a freshly adopted config. Same
// change-reporting contract as ApplyMappedCC. `targetSlot` = ApplyMappedCC's:
// the one slot the CCs drive (Oxo Drums: the selected pad), or
// kMidiMapAllSlots = every slot whose MIDI channel is the CC's.
inline int ReassertRecentCCs(EngineConfig &config, const MidiCCMappings &mappings,
                             const MidiMapRecentCC &recent, long long now,
                             long long windowSamples, MidiMapChange *outChanges,
                             int targetSlot = kMidiMapAllSlots) {
    if (targetSlot >= kSlotCount) return 0;
    const int first = targetSlot < 0 ? 0 : targetSlot;
    const int last = targetSlot < 0 ? kSlotCount - 1 : targetSlot;
    int count = 0;
    for (int element = 0; element < kMidiMapElementCount; ++element) {
        if (!recent.seen[element]) continue;
        if (mappings.cc[element] <= 0) continue;
        if (IsAbsoluteMidiMapElement(element)) continue; // no slot field to hold
        if (now - recent.sampleTime[element] > windowSamples) continue;
        const int value = ScaledValueForCC(element, recent.cc7[element]);
        for (int slotIndex = first; slotIndex <= last; ++slotIndex) {
            if (targetSlot < 0 && config.slots[slotIndex].channel - 1 != recent.channel[element]) continue;
            if (!WriteConfigFieldForMidiMapElement(config, slotIndex, element, value)) continue;
            outChanges[count++] = {slotIndex, element, value};
        }
    }
    return count;
}

// ---- Host automation (VST3 element parameters) ------------------------------
//
// Every learnable per-slot element is also a VST3 parameter, one per (slot,
// element) — see OxoSimpleParamIDs.h. The value lands on the SAME slot field a
// mapped CC writes, so it needs the same protection from a stale config push,
// with two differences: the target is ONE slot (the parameter names it, no
// channel routing) and the value is the element's NATIVE value, never a
// 7-bit CC — the parameter's stepCount is the element's own range, so
// automating START/END/LOOP keeps all 1000 steps.
struct MidiMapRecentAutomation {
    long long sampleTime[kSlotCount][kMidiMapElementCount] = {};
    int value[kSlotCount][kMidiMapElementCount] = {};
    bool seen[kSlotCount][kMidiMapElementCount] = {};

    void Record(int slotIndex, int element, int nativeValue, long long now) {
        if (slotIndex < 0 || slotIndex >= kSlotCount) return;
        if (element < 0 || element >= kMidiMapElementCount) return;
        sampleTime[slotIndex][element] = now;
        value[slotIndex][element] = nativeValue;
        seen[slotIndex][element] = true;
    }

    void Clear() {
        for (int slotIndex = 0; slotIndex < kSlotCount; ++slotIndex) {
            for (int element = 0; element < kMidiMapElementCount; ++element) {
                seen[slotIndex][element] = false;
            }
        }
    }
};

// Re-applies recent automation values on top of a freshly adopted config.
// Same change-reporting contract as ApplyMappedCC.
inline int ReassertRecentAutomation(EngineConfig &config,
                                    const MidiMapRecentAutomation &recent, long long now,
                                    long long windowSamples, MidiMapChange *outChanges) {
    int count = 0;
    for (int slotIndex = 0; slotIndex < kSlotCount; ++slotIndex) {
        for (int element = 0; element < kMidiMapElementCount; ++element) {
            if (!recent.seen[slotIndex][element]) continue;
            if (IsAbsoluteMidiMapElement(element)) continue;
            if (now - recent.sampleTime[slotIndex][element] > windowSamples) continue;
            const int value = recent.value[slotIndex][element];
            // Derived elements are lossy permille views of the trim frames:
            // a config whose readback already equals the value holds it (more
            // exactly than the permille could), so do not snap it to the grid.
            if (IsDerivedMidiMapElement(element)
                && ReadDerivedMidiMapElement(config.slots[slotIndex], element) == value) {
                continue;
            }
            if (!WriteConfigFieldForMidiMapElement(config, slotIndex, element, value)) continue;
            outChanges[count++] = {slotIndex, element, value};
        }
    }
    return count;
}

// ---- Editor edit echoes -----------------------------------------------------
//
// A VST3 host hands every editor performEdit back to the processor as a
// parameter change: indistinguishable from automation, and LATE while the
// transport runs (Live and Logic queue it behind their automation pass, so it
// can land a block or more after the config push that carried the newer
// value). Applied as automation, the echo of the value BEFORE the last drag
// step overwrites the field, is mirrored to the UI and yanks the knob back —
// the "something fights my mouse" symptom, and a double-click reset that
// does not stick. The editor therefore announces every value it sends the
// host, and the render thread swallows the first parameter change carrying
// it, together with the older pending values the host may have coalesced
// away. A value that was never announced is real automation.
struct MidiMapPendingEchoes {
    static constexpr int kDepth = 16;
    int value[kSlotCount][kMidiMapElementCount][kDepth] = {};
    int head[kSlotCount][kMidiMapElementCount] = {};
    int count[kSlotCount][kMidiMapElementCount] = {};

    void Push(int slotIndex, int element, int v) {
        if (slotIndex < 0 || slotIndex >= kSlotCount) return;
        if (element < 0 || element >= kMidiMapElementCount) return;
        int &h = head[slotIndex][element];
        int &c = count[slotIndex][element];
        if (c == kDepth) { // full: the oldest echo is not coming any more
            h = (h + 1) % kDepth;
            --c;
        }
        value[slotIndex][element][(h + c) % kDepth] = v;
        ++c;
    }

    // True when v was pending; it and every older pending value are dropped.
    bool Consume(int slotIndex, int element, int v) {
        if (slotIndex < 0 || slotIndex >= kSlotCount) return false;
        if (element < 0 || element >= kMidiMapElementCount) return false;
        int &h = head[slotIndex][element];
        int &c = count[slotIndex][element];
        for (int i = 0; i < c; ++i) {
            if (value[slotIndex][element][(h + i) % kDepth] != v) continue;
            h = (h + i + 1) % kDepth;
            c -= i + 1;
            return true;
        }
        return false;
    }

    void Clear() {
        for (int slotIndex = 0; slotIndex < kSlotCount; ++slotIndex) {
            for (int element = 0; element < kMidiMapElementCount; ++element) {
                count[slotIndex][element] = 0;
            }
        }
    }
};

} // namespace sampler
} // namespace oxo
