#pragma once

// The Oxo Drums DOCUMENT: preset (4 engines) / kit (16 pads) / pad, its
// JSON codec, and the two conversions the instrument consumes — the
// sampler's `EngineConfig` and one `ConfigSnapshot` per engine pattern.
//
// Schema v1 (unreleased: keys may change without a bump). All three files
// are plain JSON objects tagged by `format`:
//
//   pad    { "format": "oxo_drums_pad", "version": 1, "name", "slot": {...} }
//          `slot` = Oxo Simple's slot object verbatim (SamplePresetCodec
//          EncodeSlot / DecodeSlotObject): every synth parameter, `key`,
//          `choke_group`. A pad file IS an Oxo Simple preset's slot with a
//          name around it — EXCEPT for the audio: a Drums document
//          REFERENCES its samples (`sample_path` = `$LIBRARY/...`, `$PRESET/...`
//          or an absolute path, + `sample_hash`, per layer; see
//          SampleFiles.hpp) and omits `sample_data` for every layer that
//          has a file. `sample_data` (base64 WAV) is still READ (an Oxo
//          Simple paste, a clipboard, an older file) and written only for
//          audio that could not be given a file.
//   kit    { "format": "oxo_drums_kit", "version": 1, "name", "pads": [pad x16],
//            "fx" (the mixer's SEND EFFECTS + the pads' sends, EncodeKitFx;
//            omitted while fresh) }
//   track  { "format": "oxo_drums_track", "version": 1, ...engine } — one
//          preset engine on its own, a TRACK in the UI (the track clipboard:
//          copy / paste across tracks and instances, and the `.oxdtrack`
//          file). Loading one keeps the destination's MIDI channel, level
//          and output. + "swing" = the preset's swing when it was saved /
//          copied (50 = OFF, as meaningful as any other: a straight
//          groove): the groove travels with its track (DocumentHost's
//          TRACK SWING rule). Absent = unknown (an older file, a Geist
//          export): the load leaves the swing alone.
//   preset { "format": "oxo_drums_preset", "version": 1, "name",
//            "sequencer_on", "swing", "launch_grid", "master_output_db",
//            "selected_engine", "selected_pad",
//            "scene_launch_grid", "selected_scene",
//            "sequencer_zoom", "sequencer_center" (the sequencer's view),
//            "scenes": [ { "name", "patterns": [pattern index x4] } x8 ],
//            "engines": [ { "name", "midi_channel", "mute", "solo", "level_db",
//                           "output" (0 MASTER, 1..7 OUT n: the track's
//                           TRACK-routed pads), "current_pattern",
//                           "kit": kit, "patterns": [pattern x16] } x4 ] }
//   scene  = "engine e plays pattern p" for the four engines (Oxo Sample's
//            scenes): selecting one launches every engine's pattern on the
//            SCENE launch grid; a pattern selected by hand is stored into the
//            selected scene at once.
//   pattern { "name", "resolution", "direction",
//             "pads": [ { "gate": lane, "velocity": lane, "length": lane,
//                         "pitch": lane, "octave": lane, "probability": lane,
//                         "hold": lane,
//                         MODULATION lanes, one per sampler control target
//                         (ModLaneTargetCode), -100..100 offsets of the pad's
//                         knob: "start", "end", "loop", "loop_mode",
//                         "sample_delay", "hpf", "lpf", "attack1", "decay1",
//                         "release1", "attack2", "decay2", "release2", "pan",
//                         "level", "send_a", "send_b", "send_c" (the kit
//                         mixer's SEND A / B / C); and "position" = the 1-based SLICE
//                         of the pad's single-cycle grid (0 = the trim's) } x16 ] }
//   lane    { "last_step", "steps": [...], "smooth" (continuous modulation
//           lanes: 0..100 slew, omitted at 0) } — `steps` is written up to the
//           last NON-DEFAULT value and padded with the lane's default on
//           read; a lane entirely at its default is omitted (so a pad only
//           pays for the modulation lanes it uses). Every lane keeps its own
//           last step (polymetric, like Oxo Steps). A "gate" step = the
//           NOTE LENGTH in steps (0 = no note; see NoteSoundingLength).
//
// Pattern-major on purpose (an Oxo Drums pattern is the whole engine's 16
// pads); nothing of Oxo Steps' / Sample's preset schema is reused.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <istream>
#include <memory>
#include <optional>
#include <streambuf>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "../EngineCore/EngineCore.hpp"
#include "../EngineCore/SamplePresetCodec.hpp"
#include "../StepsEngineCore/EngineTypes.hpp"
#include "../StepsEngineCore/TrackGenerator.hpp"
#include "MasterOutput.hpp"
#include "PadPlayMode.hpp"
#include "SampleFiles.hpp"

namespace oxo {
namespace drums {

using oxo::sampler::kEngineCount;
using oxo::sampler::kPadsPerEngine;
using oxo::engine::kStepCount;

inline constexpr int kPatternsPerEngine = 16;
inline constexpr int kSceneCount = 8;
inline constexpr int kDocumentVersion = 1;
inline constexpr const char *kPresetFormat = "oxo_drums_preset";
inline constexpr const char *kKitFormat = "oxo_drums_kit";
inline constexpr const char *kPadFormat = "oxo_drums_pad";
// An engine on its own = a TRACK in the UI (the code keeps "engine").
inline constexpr const char *kEngineFormat = "oxo_drums_track";
// The sequencer's CLIPBOARDS (never files, never loaded as documents:
// DocumentKindOf = kUnknown): one PATTERN, one pad's EVENTS (see
// PadEventsDoc).
inline constexpr const char *kPatternFormat = "oxo_drums_pattern";
inline constexpr const char *kPadEventsFormat = "oxo_drums_pad_events";
// Oxo Simple's preset tag (`.oxs`): the pad's twin, audio embedded. Decoded
// wherever a pad is (Load, drop, paste, the Browser).
inline constexpr const char *kSimplePresetFormat = oxo::sampler::kSimplePresetFormat;
// Default engine names: "Track 1".."Track 4" (an engine is a TRACK in the
// UI; a fresh instance / Initialize speaks the user's language at once).
inline constexpr const char *kEngineNames[kEngineCount] = {"Track 1", "Track 2", "Track 3", "Track 4"};
// A fresh kit's name (Initialize, a new instance). "Save kit as..." treats it
// as unnamed and proposes the track's / the preset's name instead.
inline constexpr const char *kDefaultKitName = "New Kit";
// ENGINE LEVEL range (dB), the master output's.
inline constexpr int kEngineLevelDbMin = -48;
inline constexpr int kEngineLevelDbMax = 12;

// Launch grid (`launch_grid`) in 16ths: 16 = next bar, 4 = next beat, 1 =
// next 16th, 0 = immediately.
inline constexpr int kDefaultLaunchGridSixteenths = 0;
inline constexpr int kDefaultSceneLaunchGridSixteenths = 16;

// The sequencer's ZOOM / PAN (`sequencer_zoom` / `sequencer_center`, the
// UI's `DrumsStore.viewZoom` / `viewCenter`): zoom 1 = all kStepCount steps
// .. kSequencerZoomMax = 8 steps, center = the step in the middle of the
// view, kept inside the pattern. View state saved with the preset: not
// undoable, ignored by IsDefault. A fresh preset shows 16 steps from step 1.
// THE FILE's `sequencer_zoom` = kSequencerZoomFileSteps / visible steps
// (= the zoom of the 64-step days), whatever kStepCount: a saved view keeps
// its width when the step count changes (`EncodeSequencerZoom` /
// `DecodeSequencerZoom`). The summary JSON to the editors carries the
// in-memory zoom.
inline constexpr double kSequencerZoomMax = (double)kStepCount / 8.0;
inline constexpr double kSequencerZoomDefault = (double)kStepCount / 16.0;
inline constexpr double kSequencerZoomFileSteps = 64.0;
inline double EncodeSequencerZoom(double zoom) { return zoom * kSequencerZoomFileSteps / (double)kStepCount; }
inline double DecodeSequencerZoom(double fileZoom) { return fileZoom * (double)kStepCount / kSequencerZoomFileSteps; }
inline constexpr double kSequencerCenterDefault = 8.0;

// The Swift twin (`DrumsLaneKind`, DrumsStore.swift) indexes lanes by this
// order — keep the two in step.
enum LaneKind : int {
    kLaneGate = 0,
    kLaneVelocity,
    kLaneLength,
    kLanePitch,
    kLaneOctave,
    kLaneProbability,
    kLaneHold,      // 0 OFF, 1 HOLD (tie: off at the next gate), 2 LEGATO (overlap) — the core's tie lane
    kLaneShift,     // -90..90 = hundredths of a step: the whole step (note + modulation) plays later / earlier
    kLaneRepeats,   // 1..4 hits inside the step's first step (step / X apart), the last one sustains the note
    // MODULATION lanes (kLaneModFirst..): one per sampler control target,
    // every one live at once, each riding its own CC lane of the steps core.
    kLaneStart,
    kLaneEnd,
    kLaneLoop,
    kLaneLoopMode,
    kLanePosition,  // SLICE 1..N of the single-cycle grid, 0 = the trim's (not an offset)
    kLaneSampleDelay,
    kLaneHpf,
    kLaneLpf,
    kLaneAttack1,
    kLaneDecay1,
    kLaneRelease1,
    kLaneAttack2,
    kLaneDecay2,
    kLaneRelease2,
    kLanePan,
    kLaneLevel,
    kLaneSendA,     // SEND A / B / C: offsets of the pad's mixer sends (KitFxConfig::sends)
    kLaneSendB,
    kLaneSendC,
    kLaneKindCount,
};

inline constexpr int kLaneModFirst = kLaneStart;
inline constexpr int kModLaneCount = kLaneKindCount - kLaneModFirst;
static_assert(kModLaneCount == oxo::engine::kCCLaneCount, "one steps-core CC lane per modulation lane");

inline bool IsModLane(int kind) { return kind >= kLaneModFirst && kind < kLaneKindCount; }

// The sampler control-target code (SamplerEngine, 1-based) a modulation
// lane addresses; 0 for the fixed lanes.
inline int ModLaneTargetCode(int kind) {
    switch (kind) {
        case kLaneStart: return 1;
        case kLaneEnd: return 2;
        case kLaneLoop: return 3;
        case kLaneHpf: return 4;
        case kLaneLpf: return 5;
        case kLaneAttack1: return 6;
        case kLanePan: return 8;
        case kLaneLevel: return 9;
        case kLaneLoopMode: return 10;
        case kLaneSampleDelay: return 12;
        case kLanePosition: return oxo::sampler::SamplerEngine::kControlTargetPositionCode;
        case kLaneAttack2: return 14;
        case kLaneDecay1: return 15;
        case kLaneDecay2: return 16;
        case kLaneRelease1: return 7;
        case kLaneRelease2: return 17;
        case kLaneSendA: return oxo::sampler::SamplerEngine::kControlTargetSendFirstCode;
        case kLaneSendB: return oxo::sampler::SamplerEngine::kControlTargetSendFirstCode + 1;
        case kLaneSendC: return oxo::sampler::SamplerEngine::kControlTargetSendFirstCode + 2;
        default: return 0;
    }
}

inline const char *LaneKey(int kind) {
    switch (kind) {
        case kLaneGate: return "gate";
        case kLaneVelocity: return "velocity";
        case kLaneLength: return "length";
        case kLanePitch: return "pitch";
        case kLaneOctave: return "octave";
        case kLaneProbability: return "probability";
        case kLaneHold: return "hold";
        case kLaneShift: return "shift";
        case kLaneRepeats: return "repeats";
        case kLaneStart: return "start";
        case kLaneEnd: return "end";
        case kLaneLoop: return "loop";
        case kLaneLoopMode: return "loop_mode";
        case kLanePosition: return "position";
        case kLaneSampleDelay: return "sample_delay";
        case kLaneHpf: return "hpf";
        case kLaneLpf: return "lpf";
        case kLaneAttack1: return "attack1";
        case kLaneDecay1: return "decay1";
        case kLaneRelease1: return "release1";
        case kLaneAttack2: return "attack2";
        case kLaneDecay2: return "decay2";
        case kLaneRelease2: return "release2";
        case kLanePan: return "pan";
        case kLaneLevel: return "level";
        case kLaneSendA: return "send_a";
        case kLaneSendB: return "send_b";
        case kLaneSendC: return "send_c";
        default: return "";
    }
}

struct LaneRange {
    int min;
    int max;
    int defaultValue;
};

inline LaneRange LaneRangeFor(int kind) {
    switch (kind) {
        case kLaneVelocity: return {0, 127, 100};
        case kLaneLength: return {0, 100, 75};
        case kLanePitch: return {-12, 12, 0};
        case kLaneOctave: return {-3, 3, 0};
        case kLaneProbability: return {0, 8, 0};
        case kLaneHold: return {0, 2, 0};
        case kLaneShift: return {-oxo::engine::kShiftStepMax, oxo::engine::kShiftStepMax, 0};
        case kLaneRepeats: return {1, oxo::engine::kRepeatsMax, 1};
        case kLanePosition: return {0, oxo::sampler::SamplerEngine::kSliceMax, 0};
        default:
            if (IsModLane(kind)) return {-100, 100, 0};
            return {0, kStepCount, 0}; // gate: 0 = no note, else the NOTE LENGTH in steps
    }
}

struct LaneDoc {
    std::array<int, kStepCount> steps{};
    int lastStep = oxo::engine::kDefaultStepCount;
    // SMOOTH (JSON `smooth`, 0..100, 0 = instant): the slew the sampler puts
    // on this lane's offset. Continuous modulation lanes only
    // (LaneIsSmoothable); ignored elsewhere.
    int smooth = 0;
};

// NOTE LENGTH: a GATE lane cell holds 0 (no note) or the note's length in
// steps (1..kStepCount, the cells it covers from its own). It sounds (length - 1)
// steps + the LENGTH lane's % of its last step (HOLD / LEGATO still win).
// The row's last step bounds it: a note never sounds past it (a length
// left longer by a shortened last step is kept, the editor draws the cut
// part faded). 0 when the cell holds no note or lies past the last step.
inline int NoteSoundingLength(const LaneDoc &gate, int step) {
    const int lastStep = oxo::sampler::ClampInt(gate.lastStep, 1, kStepCount);
    if (step < 0 || step >= lastStep) return 0;
    const int length = gate.steps[(std::size_t)step];
    return length <= 0 ? 0 : std::min(length, lastStep - step);
}

// The lanes whose value is a continuous offset the sampler can slew: not
// the note lanes, not the discrete targets (POSITION, LOOP MODE, SAMPLE
// DELAY).
inline bool LaneIsSmoothable(int kind) {
    return IsModLane(kind) && kind != kLanePosition && kind != kLaneLoopMode && kind != kLaneSampleDelay;
}

// CHORD MEMORY (Oxo Sample's, per pattern AND pad): up to three semitone
// offsets (root + 3 = a pad's kVoicesPerSlot, nothing stolen), each non-zero one adds a note on top of every note the
// sequencer plays on the pad (after PITCH / OCTAVE). Slots keep their
// place (0 = unused), so the dialog's sliders read back as they were set.
// JSON `chord` (three ints) on the pad object, omitted while all zero.
inline constexpr int kPadChordSlotCount = 3;
inline constexpr int kPadChordMaxOffset = 12;

struct PadLanesDoc {
    std::array<LaneDoc, kLaneKindCount> lanes{};
    std::array<int, kPadChordSlotCount> chord{};
};

inline bool PadHasChord(const PadLanesDoc &pad) {
    for (int offset : pad.chord) {
        if (offset != 0) return true;
    }
    return false;
}

// Semitones -> the PITCH / OCTAVE pair a take writes: PITCH alone up to an
// octave either side (48..72 never touch OCTAVE); past it OCTAVE = the
// whole octaves toward zero and PITCH the rest (73 = +1 / +1, 84 = +2 / 0,
// 47 = -1 / -1; 108 = +3 / +12).
inline void ChromaticLaneValues(int semitones, int &pitch, int &octave) {
    semitones = oxo::sampler::ClampInt(semitones, -kPadPlayMaxSemitones, kPadPlayMaxSemitones);
    octave = std::abs(semitones) <= 12 ? 0 : oxo::sampler::ClampInt(semitones / 12, -3, 3);
    pitch = semitones - 12 * octave;
}

// One recorded value into `lane` at GATE cell `step`. A lane never used
// (every cell default) stays untouched by a default value: an unused lane
// costs nothing. A lane SHORTER than the gate row is first stretched to the
// row's last step (its cells repeated), so the value lands on the cell the
// note plays with. True when the lane changed.
inline bool WriteRecordedLaneValue(PadLanesDoc &lanes, int lane, int step, int value) {
    if (lane <= kLaneGate || lane >= kLaneKindCount || step < 0 || step >= kStepCount) return false;
    LaneDoc &laneDoc = lanes.lanes[(std::size_t)lane];
    const LaneRange range = LaneRangeFor(lane);
    value = oxo::sampler::ClampInt(value, range.min, range.max);
    const bool unused = std::all_of(laneDoc.steps.begin(), laneDoc.steps.end(),
                                    [&](int cell) { return cell == range.defaultValue; });
    if (unused && value == range.defaultValue) return false;
    bool changed = false;
    const int rowLast = oxo::sampler::ClampInt(lanes.lanes[kLaneGate].lastStep, 1, kStepCount);
    const int laneLast = oxo::sampler::ClampInt(laneDoc.lastStep, 1, kStepCount);
    if (laneLast < rowLast) {
        for (int s = laneLast; s < rowLast; ++s) laneDoc.steps[(std::size_t)s] = laneDoc.steps[(std::size_t)(s % laneLast)];
        laneDoc.lastStep = rowLast;
        changed = true;
    }
    if (laneDoc.steps[(std::size_t)step] != value) {
        laneDoc.steps[(std::size_t)step] = value;
        changed = true;
    }
    return changed;
}

// A PAD PLAY MODE take's value at GATE cell `step`: CHROMATIC = semitones
// from 60 (PITCH + OCTAVE). kPadPlayOff = a plain hit, nothing written.
inline bool RecordPlayedNote(PadLanesDoc &lanes, int step, int mode, int value) {
    if (mode != kPadPlayChromatic) return false;
    int pitch = 0, octave = 0;
    ChromaticLaneValues(value, pitch, octave);
    const bool wrotePitch = WriteRecordedLaneValue(lanes, kLanePitch, step, pitch);
    return WriteRecordedLaneValue(lanes, kLaneOctave, step, octave) || wrotePitch;
}

// Patterns and their pads live on the HEAP (vectors, always exactly
// kPadsPerEngine / kPatternsPerEngine long once built by MakeDefault* or a
// decoder): a preset holds 4 x 16 x 16 x 25 lanes of 128 steps, ~13 MB, which
// by value blew the stack. Never index a default-constructed PatternDoc /
// EngineDoc — build them through MakeDefaultPattern / MakeDefaultEngine.
struct PatternDoc {
    std::string name;
    int resolution = 16;
    int direction = oxo::engine::kPatternDirectionForward;
    std::vector<PadLanesDoc> pads; // kPadsPerEngine
};

struct PadDoc {
    std::string name;
    oxo::sampler::SamplePresetSlotDoc slot;
};

struct KitDoc {
    std::string name;
    std::array<PadDoc, kPadsPerEngine> pads{};
    // The mixer's SEND EFFECTS + every pad's sends (by POSITION in the kit:
    // a pad FILE load keeps the place's sends; a pad copy / paste brings the
    // source's, PadDocumentSends). JSON `fx`, omitted while fresh.
    oxo::sampler::KitFxConfig fx;
};

struct EngineDoc {
    std::string name;
    int midiChannel = 1; // 1..16, kMidiChannelOmni = any
    bool mute = false;   // the track's M (EngineConfig::engineMute)
    // No UI since 2026-11-21 (4 tracks: mute the others): SanitizePreset
    // folds a stored / imported track solo into the others' mutes.
    bool solo = false;
    int levelDb = 0;     // the ENGINE LEVEL knob, -48..12 (EngineConfig::engineLevelDb)
    int output = 0;      // the mixer's track output, 0 MASTER / 1..7 OUT n (EngineConfig::engineOutput)
    oxo::sampler::EqConfig eq; // the mixer's TRACK EQ (EngineConfig::engineEq), JSON `eq` = a slot's `eq` object
    int currentPattern = 0;
    KitDoc kit;
    std::vector<PatternDoc> patterns; // kPatternsPerEngine
};

// A scene: the pattern every engine plays (Oxo Sample's "track i plays
// pattern j" map, here per engine). Always complete — no "keep" entries.
struct SceneDoc {
    std::string name;
    std::array<int, kEngineCount> patterns{};
};

struct PresetDoc {
    std::string name = "New Preset";
    bool sequencerOn = true;
    int swingPercent = 50;
    int launchGridSixteenths = kDefaultLaunchGridSixteenths;
    int sceneLaunchGridSixteenths = kDefaultSceneLaunchGridSixteenths; // the scene bar's own grid
    int masterOutputDb = kDefaultMasterOutputDb; // MasterOutput.hpp
    int selectedEngine = 0;
    int selectedPad = 0;
    int selectedScene = 0;
    double sequencerZoom = kSequencerZoomDefault;
    double sequencerCenter = kSequencerCenterDefault;
    std::array<SceneDoc, kSceneCount> scenes{};
    std::array<EngineDoc, kEngineCount> engines{};
};

enum class DocumentKind { kPreset, kKit, kPad, kEngine, kUnknown };

enum class DecodeStatus { kSuccess, kUnsupportedVersion, kMalformed, kWrongKind };

// ---- defaults ----------------------------------------------------------------

inline LaneDoc MakeDefaultLane(int kind) {
    LaneDoc lane;
    lane.steps.fill(LaneRangeFor(kind).defaultValue);
    return lane;
}

inline PadLanesDoc MakeDefaultPadLanes() {
    PadLanesDoc pad;
    for (int kind = 0; kind < kLaneKindCount; ++kind) pad.lanes[(std::size_t)kind] = MakeDefaultLane(kind);
    return pad;
}

inline PatternDoc MakeDefaultPattern(int index) {
    PatternDoc pattern;
    pattern.name = std::to_string(index + 1);
    pattern.pads.assign((std::size_t)kPadsPerEngine, MakeDefaultPadLanes());
    return pattern;
}

// A fresh pad: Simple's fresh slot (bit-transparent at root) listening on
// the GM drum note of its position, MONO (a drum pad retriggers, it does
// not layer — POLY is the opt-in for crashes and the like), ONE-SHOT (a hit
// plays through, note length ignored — ENV is the opt-in).
inline PadDoc MakeDefaultPad(int pad) {
    PadDoc doc;
    doc.name = "Pad " + std::to_string(pad + 1);
    doc.slot.key = oxo::sampler::DefaultPadKey(pad);
    doc.slot.channel = 1;
    doc.slot.synthVoiceMode = oxo::sampler::kSynthVoiceModeMono;
    doc.slot.oneShot = true;
    return doc;
}

inline KitDoc MakeDefaultKit() {
    KitDoc kit;
    kit.name = kDefaultKitName;
    for (int pad = 0; pad < kPadsPerEngine; ++pad) kit.pads[(std::size_t)pad] = MakeDefaultPad(pad);
    return kit;
}

inline EngineDoc MakeDefaultEngine(int engine) {
    EngineDoc doc;
    engine = oxo::sampler::ClampInt(engine, 0, kEngineCount - 1);
    doc.name = kEngineNames[engine];
    doc.midiChannel = engine + 1;
    doc.kit = MakeDefaultKit();
    doc.patterns.reserve((std::size_t)kPatternsPerEngine);
    for (int i = 0; i < kPatternsPerEngine; ++i) doc.patterns.push_back(MakeDefaultPattern(i));
    return doc;
}

// A fresh scene: every engine on pattern 1 (a complete map, so switching
// scenes is always deterministic).
inline SceneDoc MakeDefaultScene(int scene) {
    SceneDoc doc;
    doc.name = "Scene " + std::to_string(oxo::sampler::ClampInt(scene, 0, kSceneCount - 1) + 1);
    return doc;
}

inline PresetDoc MakeDefaultPreset() {
    PresetDoc preset;
    for (int engine = 0; engine < kEngineCount; ++engine) {
        preset.engines[(std::size_t)engine] = MakeDefaultEngine(engine);
    }
    for (int scene = 0; scene < kSceneCount; ++scene) preset.scenes[(std::size_t)scene] = MakeDefaultScene(scene);
    return preset;
}

// ---- sanitize ------------------------------------------------------------------

inline void SanitizeLane(LaneDoc &lane, int kind) {
    const LaneRange range = LaneRangeFor(kind);
    for (int &value : lane.steps) value = oxo::sampler::ClampInt(value, range.min, range.max);
    lane.lastStep = oxo::sampler::ClampInt(lane.lastStep, 1, kStepCount);
    lane.smooth = LaneIsSmoothable(kind) ? oxo::sampler::ClampInt(lane.smooth, 0, 100) : 0;
}

inline void SanitizePattern(PatternDoc &pattern) {
    if (pattern.resolution < 1) pattern.resolution = 16;
    pattern.direction = oxo::engine::ClampPatternDirection(pattern.direction);
    if (pattern.pads.size() != (std::size_t)kPadsPerEngine) pattern.pads.resize((std::size_t)kPadsPerEngine, MakeDefaultPadLanes());
    for (PadLanesDoc &pad : pattern.pads) {
        for (int kind = 0; kind < kLaneKindCount; ++kind) SanitizeLane(pad.lanes[(std::size_t)kind], kind);
    }
}

inline void SanitizeEngine(EngineDoc &engine) {
    engine.midiChannel = oxo::sampler::ClampEngineChannel(engine.midiChannel);
    engine.solo = false;
    engine.levelDb = oxo::sampler::ClampInt(engine.levelDb, kEngineLevelDbMin, kEngineLevelDbMax);
    engine.output = oxo::sampler::ClampInt(engine.output, oxo::sampler::kOutputMaster, oxo::sampler::kIndividualOutputCount);
    oxo::sampler::SanitizeEqConfig(engine.eq);
    oxo::sampler::SanitizeKitFx(engine.kit.fx);
    engine.currentPattern = oxo::sampler::ClampInt(engine.currentPattern, 0, kPatternsPerEngine - 1);
    while (engine.patterns.size() < (std::size_t)kPatternsPerEngine) {
        engine.patterns.push_back(MakeDefaultPattern((int)engine.patterns.size()));
    }
    engine.patterns.resize((std::size_t)kPatternsPerEngine);
    for (PatternDoc &pattern : engine.patterns) SanitizePattern(pattern);
}

// Zoom clamped to 1..kSequencerZoomMax, the view's centre kept inside the
// pattern (a non-finite value = the default).
inline void SanitizeSequencerView(double &zoom, double &center) {
    if (!std::isfinite(zoom)) zoom = kSequencerZoomDefault;
    if (!std::isfinite(center)) center = kSequencerCenterDefault;
    zoom = std::clamp(zoom, 1.0, kSequencerZoomMax);
    const double half = (double)kStepCount / zoom / 2.0;
    center = std::clamp(center, half, (double)kStepCount - half);
}

inline void SanitizePreset(PresetDoc &preset) {
    preset.swingPercent = oxo::sampler::ClampInt(preset.swingPercent, 50, 75);
    preset.launchGridSixteenths = oxo::sampler::ClampInt(preset.launchGridSixteenths, 0, 64);
    preset.masterOutputDb = oxo::sampler::ClampInt(preset.masterOutputDb, kMasterOutputDbMin, kMasterOutputDbMax);
    preset.selectedEngine = oxo::sampler::ClampInt(preset.selectedEngine, 0, kEngineCount - 1);
    preset.selectedPad = oxo::sampler::ClampInt(preset.selectedPad, 0, kPadsPerEngine - 1);
    preset.sceneLaunchGridSixteenths = oxo::sampler::ClampInt(preset.sceneLaunchGridSixteenths, 0, 64);
    preset.selectedScene = oxo::sampler::ClampInt(preset.selectedScene, 0, kSceneCount - 1);
    SanitizeSequencerView(preset.sequencerZoom, preset.sequencerCenter);
    for (SceneDoc &scene : preset.scenes) {
        for (int &pattern : scene.patterns) pattern = oxo::sampler::ClampInt(pattern, 0, kPatternsPerEngine - 1);
    }
    bool anySolo = false;
    for (const EngineDoc &engine : preset.engines) anySolo = anySolo || engine.solo;
    if (anySolo) {
        for (EngineDoc &engine : preset.engines) engine.mute = !engine.solo;
    }
    for (EngineDoc &engine : preset.engines) SanitizeEngine(engine);
}

// ---- sample layers as files (see SampleFiles.hpp) ---------------------------------

// One round-robin layer of a slot by reference: layer 0 = the slot's own
// fields, layers 1.. = `sampleLayers`.
struct SampleLayerRef {
    std::vector<std::uint8_t> *data = nullptr;
    std::string *path = nullptr;   // absolute in memory, empty = no file behind the audio
    std::string *hash = nullptr;
    std::string *sampleID = nullptr;
    std::string *sourceFileName = nullptr;
    std::string *displayFileName = nullptr;
    bool *materializeToImported = nullptr;
};

inline std::vector<SampleLayerRef> SampleLayerRefs(oxo::sampler::SamplePresetSlotDoc &s) {
    std::vector<SampleLayerRef> refs;
    refs.push_back({&s.sampleData, &s.samplePath, &s.sampleHash, &s.sampleID, &s.sourceFileName, &s.displayFileName,
                    &s.materializeToImported});
    for (oxo::sampler::SampleLayerDoc &l : s.sampleLayers) {
        refs.push_back({&l.sampleData, &l.samplePath, &l.sampleHash, &l.sampleID, &l.sourceFileName, &l.displayFileName,
                        &l.materializeToImported});
    }
    return refs;
}

// A layer whose file could not be found: it keeps its ref (a re-save
// preserves it) but has no audio.
inline bool SampleLayerMissing(const std::vector<std::uint8_t> &data, const std::string &path) {
    return data.empty() && !path.empty();
}

// Audio with no file behind it yet (a destructive edit, a blob that could
// not be written): what a persist point materializes.
inline bool SampleLayerUnbacked(const std::vector<std::uint8_t> &data, const std::string &path) {
    return !data.empty() && path.empty();
}

template <typename Fn>
inline void ForEachPad(KitDoc &kit, Fn fn) {
    for (PadDoc &pad : kit.pads) fn(pad);
}

template <typename Fn>
inline void ForEachPad(EngineDoc &engine, Fn fn) {
    ForEachPad(engine.kit, fn);
}

template <typename Fn>
inline void ForEachPad(PresetDoc &preset, Fn fn) {
    for (EngineDoc &engine : preset.engines) ForEachPad(engine.kit, fn);
}

template <typename Fn>
inline void ForEachPad(PadDoc &pad, Fn fn) {
    fn(pad);
}

// How a document is written. The roots tokenize the refs (`$LIBRARY/`,
// `$PRESET/`; an empty preset root = the host chunk / a clipboard: refs
// under the data folder still tokenize, the rest stay absolute).
struct DocumentEncodeOptions {
    SampleRoots roots;
    // A file / the host state writes a backed layer as its ref ONLY. The
    // clipboard writes ref AND audio, so a paste in another instance (or on
    // another machine) has the bytes even when the path is not there.
    bool omitBackedAudio = true;
};

// ---- JSON ------------------------------------------------------------------------

namespace detail {

using oxo::sampler::detail::ReadBool;
using oxo::sampler::detail::ReadInt;
using oxo::sampler::detail::ReadString;

// Any JSON number (an integer too); else `outValue` untouched.
inline void ReadNumber(const nlohmann::json &object, const char *key, double &outValue) {
    if (object.contains(key) && object[key].is_number()) outValue = object[key].get<double>();
}

inline nlohmann::json EncodeLane(const LaneDoc &lane, int kind) {
    const int defaultValue = LaneRangeFor(kind).defaultValue;
    int lastNonDefault = -1;
    for (int i = 0; i < kStepCount; ++i) {
        if (lane.steps[(std::size_t)i] != defaultValue) lastNonDefault = i;
    }
    nlohmann::json j;
    j["last_step"] = lane.lastStep;
    nlohmann::json steps = nlohmann::json::array();
    for (int i = 0; i <= lastNonDefault; ++i) steps.push_back(lane.steps[(std::size_t)i]);
    j["steps"] = steps;
    if (lane.smooth != 0) j["smooth"] = lane.smooth;
    return j;
}

inline bool LaneIsDefault(const LaneDoc &lane, int kind) {
    const int defaultValue = LaneRangeFor(kind).defaultValue;
    if (lane.lastStep != oxo::engine::kDefaultStepCount) return false;
    if (lane.smooth != 0) return false;
    for (int value : lane.steps) {
        if (value != defaultValue) return false;
    }
    return true;
}

inline void DecodeLane(const nlohmann::json &object, LaneDoc &lane, int kind) {
    lane = MakeDefaultLane(kind);
    if (!object.is_object()) return;
    ReadInt(object, "last_step", lane.lastStep);
    ReadInt(object, "smooth", lane.smooth);
    if (object.contains("steps") && object["steps"].is_array()) {
        const nlohmann::json &steps = object["steps"];
        const std::size_t count = std::min(steps.size(), (std::size_t)kStepCount);
        for (std::size_t i = 0; i < count; ++i) {
            if (steps[i].is_number_integer()) lane.steps[i] = steps[i].get<int>();
        }
    }
}

inline nlohmann::json EncodePadLanes(const PadLanesDoc &pad) {
    nlohmann::json j = nlohmann::json::object();
    for (int kind = 0; kind < kLaneKindCount; ++kind) {
        const LaneDoc &lane = pad.lanes[(std::size_t)kind];
        if (LaneIsDefault(lane, kind)) continue;
        j[LaneKey(kind)] = EncodeLane(lane, kind);
    }
    if (PadHasChord(pad)) j["chord"] = pad.chord;
    return j;
}

inline void DecodePadLanes(const nlohmann::json &object, PadLanesDoc &pad) {
    pad = MakeDefaultPadLanes();
    if (!object.is_object()) return;
    for (int kind = 0; kind < kLaneKindCount; ++kind) {
        const char *key = LaneKey(kind);
        if (object.contains(key)) DecodeLane(object[key], pad.lanes[(std::size_t)kind], kind);
    }
    if (object.contains("chord") && object["chord"].is_array()) {
        const nlohmann::json &chord = object["chord"];
        const std::size_t count = std::min(chord.size(), (std::size_t)kPadChordSlotCount);
        for (std::size_t i = 0; i < count; ++i) {
            if (!chord[i].is_number_integer()) continue;
            pad.chord[i] = oxo::sampler::ClampInt(chord[i].get<int>(), -kPadChordMaxOffset, kPadChordMaxOffset);
        }
    }
}

inline nlohmann::json EncodePattern(const PatternDoc &pattern) {
    nlohmann::json j;
    j["name"] = pattern.name;
    j["resolution"] = pattern.resolution;
    j["direction"] = pattern.direction;
    nlohmann::json pads = nlohmann::json::array();
    for (const PadLanesDoc &pad : pattern.pads) pads.push_back(EncodePadLanes(pad));
    j["pads"] = pads;
    return j;
}

inline void DecodePattern(const nlohmann::json &object, PatternDoc &pattern, int index) {
    pattern = MakeDefaultPattern(index);
    if (!object.is_object()) return;
    ReadString(object, "name", pattern.name);
    ReadInt(object, "resolution", pattern.resolution);
    ReadInt(object, "direction", pattern.direction);
    if (object.contains("pads") && object["pads"].is_array()) {
        const nlohmann::json &pads = object["pads"];
        const std::size_t count = std::min(pads.size(), (std::size_t)kPadsPerEngine);
        for (std::size_t i = 0; i < count; ++i) DecodePadLanes(pads[i], pattern.pads[i]);
    }
}

// Simple's slot object with the Drums sample rules applied: `sample_path`
// tokenized, `sample_data` dropped for a layer that has a file (unless the
// options keep it). A layer with no file keeps its blob (an edit that could
// not be written; the reader materializes it).
inline nlohmann::json EncodeSlotForDocument(const oxo::sampler::SamplePresetSlotDoc &slot,
                                            const DocumentEncodeOptions &options) {
    auto dropsAudio = [&options](const std::string &path) { return !path.empty() && options.omitBackedAudio; };
    bool strip = dropsAudio(slot.samplePath);
    for (const oxo::sampler::SampleLayerDoc &layer : slot.sampleLayers) strip = strip || dropsAudio(layer.samplePath);
    nlohmann::json j;
    if (strip) {
        // Base64 of a blob that is dropped right after is the encoder's
        // dominant cost (a preset = tens of MB of audio): encode a copy
        // with the dropped layers' bytes removed instead.
        oxo::sampler::SamplePresetSlotDoc stripped = slot;
        if (dropsAudio(stripped.samplePath)) stripped.sampleData.clear();
        for (oxo::sampler::SampleLayerDoc &layer : stripped.sampleLayers) {
            if (dropsAudio(layer.samplePath)) layer.sampleData.clear();
        }
        j = oxo::sampler::EncodeSlot(stripped);
    } else {
        j = oxo::sampler::EncodeSlot(slot);
    }
    auto reference = [&](nlohmann::json &node, const std::string &path) {
        if (path.empty()) return;
        node["sample_path"] = MakeSampleRef(path, options.roots);
        if (options.omitBackedAudio) node.erase("sample_data");
    };
    reference(j, slot.samplePath);
    if (j.contains("sample_layers") && j["sample_layers"].is_array()) {
        nlohmann::json &layers = j["sample_layers"];
        for (std::size_t i = 0; i < layers.size() && i < slot.sampleLayers.size(); ++i) {
            reference(layers[i], slot.sampleLayers[i].samplePath);
        }
    }
    return j;
}

inline nlohmann::json EncodePadBody(const PadDoc &pad, const DocumentEncodeOptions &options) {
    nlohmann::json j;
    j["name"] = pad.name;
    j["slot"] = EncodeSlotForDocument(pad.slot, options);
    return j;
}

inline void DecodePadBody(const nlohmann::json &object, PadDoc &pad, int index) {
    pad = MakeDefaultPad(index);
    if (!object.is_object()) return;
    ReadString(object, "name", pad.name);
    if (object.contains("slot") && object["slot"].is_object()) {
        oxo::sampler::DecodeSlotObject(object["slot"], pad.slot);
    }
}

// The kit's SEND EFFECTS: `{"sends": [[a, b, c] x16], "reverb": {...},
// "delay": {..., "eq": {...}}, "phaser": {...}}`, keys = kFxParamSpecs'
// (tolerant: a missing key = its default, out-of-range values clamped);
// the delay's FEEDBACK EQ = the track EQ's object, written once it differs
// from a fresh one.
inline nlohmann::json EncodeKitFx(const oxo::sampler::KitFxConfig &fx) {
    nlohmann::json j;
    nlohmann::json sends = nlohmann::json::array();
    for (const auto &pad : fx.sends) sends.push_back(nlohmann::json::array({pad[0], pad[1], pad[2]}));
    j["sends"] = sends;
    for (int f = 0; f < oxo::sampler::kFxCount; ++f) {
        nlohmann::json params;
        for (int p = 0; p < oxo::sampler::kFxParamCount; ++p) {
            const char *key = oxo::sampler::kFxParamSpecs[f][p].key;
            if (key[0] != '\0') params[key] = fx.params[f][p];
        }
        if (f == oxo::sampler::kFxDelay && fx.delayEq != oxo::sampler::EqConfig{}) {
            params["eq"] = oxo::sampler::detail::EncodeEq(fx.delayEq.on, fx.delayEq.bands, fx.delayEq.gainDeciDb,
                                                          fx.delayEq.lfoSpeed, fx.delayEq.lfoDepth, fx.delayEq.lowCutOn,
                                                          fx.delayEq.lowCutFreqDeciHz);
        }
        j[oxo::sampler::kFxJsonKeys[f]] = params;
    }
    return j;
}

inline void DecodeKitFx(const nlohmann::json &object, oxo::sampler::KitFxConfig &fx) {
    fx = oxo::sampler::KitFxConfig{};
    if (!object.is_object()) return;
    if (object.contains("sends") && object["sends"].is_array()) {
        const nlohmann::json &sends = object["sends"];
        for (std::size_t pad = 0; pad < sends.size() && pad < (std::size_t)kPadsPerEngine; ++pad) {
            if (!sends[pad].is_array()) continue;
            for (std::size_t f = 0; f < sends[pad].size() && f < (std::size_t)oxo::sampler::kFxCount; ++f) {
                if (sends[pad][f].is_number_integer()) fx.sends[pad][f] = sends[pad][f].get<int>();
            }
        }
    }
    for (int f = 0; f < oxo::sampler::kFxCount; ++f) {
        const char *name = oxo::sampler::kFxJsonKeys[f];
        if (!object.contains(name) || !object[name].is_object()) continue;
        const nlohmann::json &params = object[name];
        for (int p = 0; p < oxo::sampler::kFxParamCount; ++p) {
            const char *key = oxo::sampler::kFxParamSpecs[f][p].key;
            if (key[0] != '\0') ReadInt(params, key, fx.params[f][p]);
        }
        if (f == oxo::sampler::kFxDelay) {
            oxo::sampler::EqConfig &eq = fx.delayEq;
            oxo::sampler::detail::ReadEq(params, eq.on, eq.bands, eq.gainDeciDb, eq.lfoSpeed, eq.lfoDepth, eq.lowCutOn,
                                         eq.lowCutFreqDeciHz);
        }
    }
    oxo::sampler::SanitizeKitFx(fx);
}

inline nlohmann::json EncodeKitBody(const KitDoc &kit, const DocumentEncodeOptions &options) {
    nlohmann::json j;
    j["name"] = kit.name;
    nlohmann::json pads = nlohmann::json::array();
    for (const PadDoc &pad : kit.pads) pads.push_back(EncodePadBody(pad, options));
    j["pads"] = pads;
    if (kit.fx != oxo::sampler::KitFxConfig{}) j["fx"] = EncodeKitFx(kit.fx);
    return j;
}

inline void DecodeKitBody(const nlohmann::json &object, KitDoc &kit) {
    kit = MakeDefaultKit();
    if (!object.is_object()) return;
    ReadString(object, "name", kit.name);
    if (object.contains("pads") && object["pads"].is_array()) {
        const nlohmann::json &pads = object["pads"];
        const std::size_t count = std::min(pads.size(), (std::size_t)kPadsPerEngine);
        for (std::size_t i = 0; i < count; ++i) DecodePadBody(pads[i], kit.pads[i], (int)i);
    }
    if (object.contains("fx")) DecodeKitFx(object["fx"], kit.fx);
}

// The TRACK EQ = Simple's slot `eq` object (one codec: SamplePresetCodec).
inline nlohmann::json EncodeTrackEq(const oxo::sampler::EqConfig &eq) {
    return oxo::sampler::detail::EncodeEq(eq.on, eq.bands, eq.gainDeciDb, eq.lfoSpeed, eq.lfoDepth, eq.lowCutOn,
                                          eq.lowCutFreqDeciHz);
}

// Reads `object["eq"]` (missing = a fresh EQ, the codec is tolerant).
inline void DecodeTrackEq(const nlohmann::json &object, oxo::sampler::EqConfig &eq) {
    eq = oxo::sampler::EqConfig{};
    oxo::sampler::detail::ReadEq(object, eq.on, eq.bands, eq.gainDeciDb, eq.lfoSpeed, eq.lfoDepth, eq.lowCutOn,
                                 eq.lowCutFreqDeciHz);
}

inline nlohmann::json EncodeEngine(const EngineDoc &engine, const DocumentEncodeOptions &options) {
    nlohmann::json j;
    j["name"] = engine.name;
    j["midi_channel"] = engine.midiChannel;
    j["mute"] = engine.mute;
    j["solo"] = engine.solo;
    j["level_db"] = engine.levelDb;
    j["output"] = engine.output;
    // The TRACK EQ: written only once it differs from a fresh one.
    if (engine.eq != oxo::sampler::EqConfig{}) j["eq"] = EncodeTrackEq(engine.eq);
    j["current_pattern"] = engine.currentPattern;
    j["kit"] = EncodeKitBody(engine.kit, options);
    nlohmann::json patterns = nlohmann::json::array();
    for (const PatternDoc &pattern : engine.patterns) patterns.push_back(EncodePattern(pattern));
    j["patterns"] = patterns;
    return j;
}

inline void DecodeEngine(const nlohmann::json &object, EngineDoc &engine, int index) {
    engine = MakeDefaultEngine(index);
    if (!object.is_object()) return;
    ReadString(object, "name", engine.name);
    ReadInt(object, "midi_channel", engine.midiChannel);
    ReadBool(object, "mute", engine.mute);
    ReadBool(object, "solo", engine.solo);
    ReadInt(object, "level_db", engine.levelDb);
    ReadInt(object, "output", engine.output);
    DecodeTrackEq(object, engine.eq);
    ReadInt(object, "current_pattern", engine.currentPattern);
    if (object.contains("kit")) DecodeKitBody(object["kit"], engine.kit);
    if (object.contains("patterns") && object["patterns"].is_array()) {
        const nlohmann::json &patterns = object["patterns"];
        const std::size_t count = std::min(patterns.size(), (std::size_t)kPatternsPerEngine);
        for (std::size_t i = 0; i < count; ++i) DecodePattern(patterns[i], engine.patterns[i], (int)i);
    }
}

inline void Tag(nlohmann::json &j, const char *format) {
    j["format"] = format;
    j["version"] = kDocumentVersion;
}

// Format tag + version gate shared by the three decoders.
inline DecodeStatus CheckHeader(const nlohmann::json &object, const char *format) {
    if (!object.is_object()) return DecodeStatus::kMalformed;
    if (!object.contains("format") || !object["format"].is_string()) return DecodeStatus::kWrongKind;
    if (object["format"].get<std::string>() != format) return DecodeStatus::kWrongKind;
    int version = 0;
    ReadInt(object, "version", version);
    if (version > kDocumentVersion) return DecodeStatus::kUnsupportedVersion;
    return DecodeStatus::kSuccess;
}

} // namespace detail

inline DocumentKind DocumentKindOf(const nlohmann::json &object) {
    if (!object.is_object() || !object.contains("format") || !object["format"].is_string()) {
        return DocumentKind::kUnknown;
    }
    const std::string format = object["format"].get<std::string>();
    if (format == kPresetFormat) return DocumentKind::kPreset;
    if (format == kKitFormat) return DocumentKind::kKit;
    if (format == kPadFormat || format == kSimplePresetFormat) return DocumentKind::kPad;
    if (format == kEngineFormat) return DocumentKind::kEngine;
    return DocumentKind::kUnknown;
}

inline std::optional<nlohmann::json> ParseDocument(const std::string &text) {
    nlohmann::json parsed = nlohmann::json::parse(text, nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) return std::nullopt;
    return parsed;
}

inline nlohmann::json EncodePad(const PadDoc &pad, const DocumentEncodeOptions &options = {}) {
    nlohmann::json j = detail::EncodePadBody(pad, options);
    detail::Tag(j, kPadFormat);
    return j;
}

// A pad document, OR an Oxo Simple preset (`.oxs`): the same `{name, slot}`
// shape under Simple's tag, audio embedded (`sample_data`, no `sample_path`)
// — ResolveSamples keeps the bytes and the next persist point writes them to
// `$LIBRARY/User/Generated/Imported/`. Simple's session keys (master dB, REC) are ignored.
inline DecodeStatus DecodePad(const nlohmann::json &object, PadDoc &pad) {
    DecodeStatus status = detail::CheckHeader(object, kPadFormat);
    if (status == DecodeStatus::kWrongKind) status = detail::CheckHeader(object, kSimplePresetFormat);
    if (status != DecodeStatus::kSuccess) return status;
    detail::DecodePadBody(object, pad, 0);
    return DecodeStatus::kSuccess;
}

inline nlohmann::json EncodeKit(const KitDoc &kit, const DocumentEncodeOptions &options = {}) {
    nlohmann::json j = detail::EncodeKitBody(kit, options);
    detail::Tag(j, kKitFormat);
    return j;
}

inline DecodeStatus DecodeKit(const nlohmann::json &object, KitDoc &kit) {
    const DecodeStatus status = detail::CheckHeader(object, kKitFormat);
    if (status != DecodeStatus::kSuccess) return status;
    detail::DecodeKitBody(object, kit);
    return DecodeStatus::kSuccess;
}

// One engine as a document (the track clipboard / `.oxdtrack`). `index` only
// names the defaults a sparse file falls back to. `swingPercent` = the
// preset's swing (50 = OFF), < 0 = unknown: no key.
inline nlohmann::json EncodeEngineDocument(const EngineDoc &engine, const DocumentEncodeOptions &options = {},
                                           int swingPercent = -1) {
    nlohmann::json j = detail::EncodeEngine(engine, options);
    if (swingPercent >= 0) j["swing"] = oxo::sampler::ClampInt(swingPercent, 50, 75);
    detail::Tag(j, kEngineFormat);
    return j;
}

// A track document's swing: 50 (OFF)..75, -1 = none (no key: unknown).
inline int TrackSwing(const nlohmann::json &object) {
    if (!object.is_object() || !object.contains("swing") || !object["swing"].is_number()) return -1;
    int swing = 50;
    detail::ReadInt(object, "swing", swing);
    return oxo::sampler::ClampInt(swing, 50, 75);
}

inline DecodeStatus DecodeEngineDocument(const nlohmann::json &object, EngineDoc &engine, int index = 0) {
    const DecodeStatus status = detail::CheckHeader(object, kEngineFormat);
    if (status != DecodeStatus::kSuccess) return status;
    detail::DecodeEngine(object, engine, index);
    SanitizeEngine(engine);
    return DecodeStatus::kSuccess;
}

// The PATTERN clipboard: the pattern object + the tag. `index` only names
// the defaults a sparse one falls back to.
inline nlohmann::json EncodePatternDocument(const PatternDoc &pattern) {
    nlohmann::json j = detail::EncodePattern(pattern);
    detail::Tag(j, kPatternFormat);
    return j;
}

inline DecodeStatus DecodePatternDocument(const nlohmann::json &object, PatternDoc &pattern, int index = 0) {
    const DecodeStatus status = detail::CheckHeader(object, kPatternFormat);
    if (status != DecodeStatus::kSuccess) return status;
    detail::DecodePattern(object, pattern, index);
    SanitizePattern(pattern);
    return DecodeStatus::kSuccess;
}

// ---- pad EVENTS (the clipboards' payload) ------------------------------------
// A pad's EVENTS in one pattern = EVERY lane of the pad there (gate, velocity,
// length, pitch, octave, probability, hold, the 12 modulation lanes; last
// steps, smooth) + its CHORD MEMORY. ONE JSON shape wherever they travel:
//   "events": [ {"pattern": 0..15 (optional), "lanes": <one pad object of a
//               pattern's `pads`>}, ... ]
// No `pattern` = RELATIVE: copied from the pattern shown, pasted into the
// destination's shown pattern (all today's copies: ONE such entry). With
// `pattern` = absolute, pasted by index (room for a future "events in all
// patterns" = 16 entries). Carried by:
//   - the EVENTS clipboard `oxo_drums_pad_events` = `{events}` + the tag
//     (Copy events; Copy pad w/ events writes it too);
//   - the PAD clipboard (`oxo_drums_pad`) + `events` (Copy pad w/ events;
//     only Paste pad w/ events reads it; Oxo Simple ignores the key).
struct PadEventsDoc {
    int pattern = -1; // -1 = the pattern shown
    PadLanesDoc lanes = MakeDefaultPadLanes();
};

inline nlohmann::json EncodePadEvents(const std::vector<PadEventsDoc> &events) {
    nlohmann::json list = nlohmann::json::array();
    for (const PadEventsDoc &entry : events) {
        nlohmann::json j;
        if (entry.pattern >= 0) j["pattern"] = oxo::sampler::ClampInt(entry.pattern, 0, kPatternsPerEngine - 1);
        j["lanes"] = detail::EncodePadLanes(entry.lanes);
        list.push_back(j);
    }
    return list;
}

// An `events` array (entries sanitized, at most kPatternsPerEngine, the
// non-objects skipped); nullopt when not an array or nothing usable.
inline std::optional<std::vector<PadEventsDoc>> DecodePadEvents(const nlohmann::json &list) {
    if (!list.is_array()) return std::nullopt;
    std::vector<PadEventsDoc> events;
    for (const nlohmann::json &item : list) {
        if (!item.is_object() || (int)events.size() >= kPatternsPerEngine) continue;
        PadEventsDoc entry;
        if (item.contains("pattern") && item["pattern"].is_number_integer()) {
            entry.pattern = oxo::sampler::ClampInt(item["pattern"].get<int>(), 0, kPatternsPerEngine - 1);
        }
        detail::DecodePadLanes(item.contains("lanes") ? item["lanes"] : nlohmann::json(), entry.lanes);
        for (int kind = 0; kind < kLaneKindCount; ++kind) SanitizeLane(entry.lanes.lanes[(std::size_t)kind], kind);
        events.push_back(std::move(entry));
    }
    if (events.empty()) return std::nullopt;
    return events;
}

// The patterns `events` write into (`shownPattern` for the relative
// entries), each once, in entry order.
inline std::vector<int> PadEventsPatterns(const std::vector<PadEventsDoc> &events, int shownPattern) {
    std::vector<int> patterns;
    for (const PadEventsDoc &entry : events) {
        const int pattern = oxo::sampler::ClampInt(entry.pattern < 0 ? shownPattern : entry.pattern, 0, kPatternsPerEngine - 1);
        if (std::find(patterns.begin(), patterns.end(), pattern) == patterns.end()) patterns.push_back(pattern);
    }
    return patterns;
}

// Writes `events` into pad `pad`'s lanes of `engine`; true when something
// changed. A later entry for the same pattern wins.
inline bool ApplyPadEvents(EngineDoc &engine, int pad, const std::vector<PadEventsDoc> &events, int shownPattern) {
    const std::size_t index = (std::size_t)oxo::sampler::ClampInt(pad, 0, kPadsPerEngine - 1);
    bool changed = false;
    for (const PadEventsDoc &entry : events) {
        const int pattern = oxo::sampler::ClampInt(entry.pattern < 0 ? shownPattern : entry.pattern, 0, kPatternsPerEngine - 1);
        PadLanesDoc &target = engine.patterns[(std::size_t)pattern].pads[index];
        if (detail::EncodePadLanes(target) == detail::EncodePadLanes(entry.lanes)) continue;
        target = entry.lanes;
        changed = true;
    }
    return changed;
}

// The EVENTS clipboard document.
inline nlohmann::json EncodePadEventsDocument(const std::vector<PadEventsDoc> &events) {
    nlohmann::json j;
    j["events"] = EncodePadEvents(events);
    detail::Tag(j, kPadEventsFormat);
    return j;
}

// `kMalformed` when the tag is right but no event entry is usable.
inline DecodeStatus DecodePadEventsDocument(const nlohmann::json &object, std::vector<PadEventsDoc> &events) {
    const DecodeStatus status = detail::CheckHeader(object, kPadEventsFormat);
    if (status != DecodeStatus::kSuccess) return status;
    std::optional<std::vector<PadEventsDoc>> decoded =
        DecodePadEvents(object.contains("events") ? object["events"] : nlohmann::json());
    if (!decoded) return DecodeStatus::kMalformed;
    events = std::move(*decoded);
    return DecodeStatus::kSuccess;
}

// A PAD document + `events` (Copy pad w/ events).
inline void AddPadEvents(nlohmann::json &padDocument, const std::vector<PadEventsDoc> &events) {
    padDocument["events"] = EncodePadEvents(events);
}

// A pad document's `events`; nullopt when it has none.
inline std::optional<std::vector<PadEventsDoc>> PadDocumentEvents(const nlohmann::json &padDocument) {
    if (!padDocument.is_object() || !padDocument.contains("events")) return std::nullopt;
    return DecodePadEvents(padDocument["events"]);
}

// A pad's MIXER SENDS (its row of the kit's `fx.sends`) on the PAD CLIPBOARD
// document: `"sends": [a, b, c]` (kFxCount values, 0..100). Copy pad / Copy
// pad w/ events / a pad drag write them, a paste applies them to the
// destination's place. Pad FILES never carry them (a pad file load keeps the
// place's sends); Oxo Simple ignores the key.
using PadSends = std::array<int, oxo::sampler::kFxCount>;

inline void AddPadSends(nlohmann::json &padDocument, const int (&sends)[oxo::sampler::kFxCount]) {
    nlohmann::json list = nlohmann::json::array();
    for (int f = 0; f < oxo::sampler::kFxCount; ++f) list.push_back(oxo::sampler::ClampInt(sends[f], 0, 100));
    padDocument["sends"] = std::move(list);
}

// A pad document's `sends` (missing / non-integer entries = 0, clamped);
// nullopt when it has none (not an array).
inline std::optional<PadSends> PadDocumentSends(const nlohmann::json &padDocument) {
    if (!padDocument.is_object() || !padDocument.contains("sends") || !padDocument["sends"].is_array()) return std::nullopt;
    const nlohmann::json &list = padDocument["sends"];
    PadSends sends{};
    for (std::size_t f = 0; f < list.size() && f < sends.size(); ++f) {
        if (list[f].is_number_integer()) sends[f] = oxo::sampler::ClampInt(list[f].get<int>(), 0, 100);
    }
    return sends;
}

// A PRESET's tracks for the Browser's "Import into Track N" menu, read off
// the raw JSON (no audio decoded): [{"name", "empty"} x kEngineCount],
// `empty` = no pad has a sample (file or embedded) and no pattern has a
// gate. Empty array when `object` is not a preset.
inline nlohmann::json PresetTrackList(const nlohmann::json &object) {
    nlohmann::json list = nlohmann::json::array();
    if (DocumentKindOf(object) != DocumentKind::kPreset) return list;
    const auto nonEmptyString = [](const nlohmann::json &o, const char *key) {
        return o.is_object() && o.contains(key) && o[key].is_string() && !o[key].get_ref<const std::string &>().empty();
    };
    const nlohmann::json empty = nlohmann::json::object();
    const nlohmann::json &engines = object.contains("engines") && object["engines"].is_array() ? object["engines"] : empty;
    for (int e = 0; e < kEngineCount; ++e) {
        const nlohmann::json &engine = engines.is_array() && (std::size_t)e < engines.size() ? engines[(std::size_t)e] : empty;
        std::string name = kEngineNames[e];
        if (engine.is_object()) detail::ReadString(engine, "name", name);
        bool hasContent = false;
        if (engine.is_object() && engine.contains("kit") && engine["kit"].is_object() &&
            engine["kit"].contains("pads") && engine["kit"]["pads"].is_array()) {
            for (const nlohmann::json &pad : engine["kit"]["pads"]) {
                if (!pad.is_object() || !pad.contains("slot")) continue;
                const nlohmann::json &slot = pad["slot"];
                if (nonEmptyString(slot, "sample_path") || nonEmptyString(slot, "sample_data")) { hasContent = true; break; }
            }
        }
        if (!hasContent && engine.is_object() && engine.contains("patterns") && engine["patterns"].is_array()) {
            for (const nlohmann::json &pattern : engine["patterns"]) {
                if (!pattern.is_object() || !pattern.contains("pads") || !pattern["pads"].is_array()) continue;
                for (const nlohmann::json &pad : pattern["pads"]) {
                    if (!pad.is_object() || !pad.contains("gate") || !pad["gate"].is_object()) continue;
                    const nlohmann::json &gate = pad["gate"];
                    if (!gate.contains("steps") || !gate["steps"].is_array()) continue;
                    for (const nlohmann::json &step : gate["steps"]) {
                        if (step.is_number() && step.get<double>() != 0) { hasContent = true; break; }
                    }
                    if (hasContent) break;
                }
                if (hasContent) break;
            }
        }
        list.push_back({{"name", name}, {"empty", !hasContent}});
    }
    return list;
}

inline nlohmann::json EncodePreset(const PresetDoc &preset, const DocumentEncodeOptions &options = {}) {
    nlohmann::json j;
    detail::Tag(j, kPresetFormat);
    j["name"] = preset.name;
    j["sequencer_on"] = preset.sequencerOn;
    j["swing"] = preset.swingPercent;
    j["launch_grid"] = preset.launchGridSixteenths;
    j["master_output_db"] = preset.masterOutputDb;
    j["selected_engine"] = preset.selectedEngine;
    j["selected_pad"] = preset.selectedPad;
    j["scene_launch_grid"] = preset.sceneLaunchGridSixteenths;
    j["selected_scene"] = preset.selectedScene;
    // Three decimals: a tidy file, far below a visible difference.
    j["sequencer_zoom"] = std::round(EncodeSequencerZoom(preset.sequencerZoom) * 1000.0) / 1000.0;
    j["sequencer_center"] = std::round(preset.sequencerCenter * 1000.0) / 1000.0;
    nlohmann::json scenes = nlohmann::json::array();
    for (const SceneDoc &scene : preset.scenes) {
        nlohmann::json s;
        s["name"] = scene.name;
        s["patterns"] = scene.patterns;
        scenes.push_back(s);
    }
    j["scenes"] = scenes;
    nlohmann::json engines = nlohmann::json::array();
    for (const EngineDoc &engine : preset.engines) engines.push_back(detail::EncodeEngine(engine, options));
    j["engines"] = engines;
    return j;
}

namespace detail {

inline void DecodeScene(const nlohmann::json &object, SceneDoc &scene) {
    if (!object.is_object()) return;
    ReadString(object, "name", scene.name);
    if (object.contains("patterns") && object["patterns"].is_array()) {
        const nlohmann::json &patterns = object["patterns"];
        const std::size_t count = std::min(patterns.size(), (std::size_t)kEngineCount);
        for (std::size_t i = 0; i < count; ++i) {
            if (patterns[i].is_number_integer()) scene.patterns[i] = patterns[i].get<int>();
        }
    }
}

} // namespace detail

// Tolerant like the parents' decoders: unknown keys are ignored, a missing
// key keeps its default, a short array is padded with defaults. Only the
// header can fail. The result is sanitized.
inline DecodeStatus DecodePreset(const nlohmann::json &object, PresetDoc &preset) {
    const DecodeStatus status = detail::CheckHeader(object, kPresetFormat);
    if (status != DecodeStatus::kSuccess) return status;
    preset = MakeDefaultPreset();
    detail::ReadString(object, "name", preset.name);
    detail::ReadBool(object, "sequencer_on", preset.sequencerOn);
    detail::ReadInt(object, "swing", preset.swingPercent);
    detail::ReadInt(object, "launch_grid", preset.launchGridSixteenths);
    detail::ReadInt(object, "master_output_db", preset.masterOutputDb);
    detail::ReadInt(object, "selected_engine", preset.selectedEngine);
    detail::ReadInt(object, "selected_pad", preset.selectedPad);
    detail::ReadInt(object, "scene_launch_grid", preset.sceneLaunchGridSixteenths);
    detail::ReadInt(object, "selected_scene", preset.selectedScene);
    double fileZoom = EncodeSequencerZoom(preset.sequencerZoom);
    detail::ReadNumber(object, "sequencer_zoom", fileZoom);
    preset.sequencerZoom = DecodeSequencerZoom(fileZoom);
    detail::ReadNumber(object, "sequencer_center", preset.sequencerCenter);
    if (object.contains("scenes") && object["scenes"].is_array()) {
        const nlohmann::json &scenes = object["scenes"];
        const std::size_t count = std::min(scenes.size(), (std::size_t)kSceneCount);
        for (std::size_t i = 0; i < count; ++i) detail::DecodeScene(scenes[i], preset.scenes[i]);
    }
    if (object.contains("engines") && object["engines"].is_array()) {
        const nlohmann::json &engines = object["engines"];
        const std::size_t count = std::min(engines.size(), (std::size_t)kEngineCount);
        for (std::size_t i = 0; i < count; ++i) detail::DecodeEngine(engines[i], preset.engines[i], (int)i);
    }
    SanitizePreset(preset);
    return DecodeStatus::kSuccess;
}

inline std::string EncodePresetJSON(const PresetDoc &preset, int indent = -1,
                                    const DocumentEncodeOptions &options = {}) {
    return EncodePreset(preset, options).dump(indent);
}

inline DecodeStatus DecodePresetJSON(const std::string &text, PresetDoc &preset) {
    std::optional<nlohmann::json> parsed = ParseDocument(text);
    if (!parsed) return DecodeStatus::kMalformed;
    return DecodePreset(*parsed, preset);
}

// ---- sample files: resolve on read, materialize / consolidate on write ------------

struct SampleFileReport {
    std::vector<std::string> missing; // file names (or refs) with no file found, each once
    int read = 0;                     // layers whose audio came from their file
    int found = 0;                    // ...found by name after the ref failed
    int materialized = 0;             // blobs written to a file
    int failed = 0;                   // blobs that could not be written (stay unbacked)

    void AddMissing(const std::string &name) {
        if (std::find(missing.begin(), missing.end(), name) == missing.end()) missing.push_back(name);
    }
};

namespace detail {

// A decoded slot -> its audio in memory. Every layer: a ref is EXPANDED
// (absolute from here on) and its file read when the blob is not there
// (a missing `.flac` / `.wav` falls back on the same stem in
// another of those formats, `ExistingSampleFile`; a `$FACTORY` ref then
// tries the free factory, `FactoryFallbackFile`; else searched by name,
// hash-checked, when the ref points nowhere: the document's folder, then
// the factory, `FactorySampleIndex` — a `$FACTORY` ref also by name +
// length, the factory reorganized since); a blob
// with no file gets one in `$LIBRARY/User/Generated/Imported` (a paste, an older document,
// a converted drop). Missing = ref kept, audio empty. The hash is
// (re)computed for audio that came from a file.
inline void ResolveSlotSamples(oxo::sampler::SamplePresetSlotDoc &s, const std::string &padName,
                               const SampleRoots &roots, FactorySampleIndex &factory, SampleFileReport &report) {
    bool first = true;
    for (SampleLayerRef layer : SampleLayerRefs(s)) {
        std::string &path = *layer.path;
        std::vector<std::uint8_t> &data = *layer.data;
        const std::string ref = path;
        bool fromFile = false;
        if (!ref.empty()) {
            std::string absolute = ExpandSampleRef(ref, roots);
            if (const std::string sibling = ExistingSampleFile(absolute); !sibling.empty()) absolute = sibling;
            else if (const std::string free = FactoryFallbackFile(ref, roots); !free.empty()) absolute = free;
            if (!FileExists(absolute)) {
                const std::string name = layer.sourceFileName->empty() ? PathBasename(ref) : *layer.sourceFileName;
                std::string found = FindSampleByName(name, *layer.hash, roots);
                if (found.empty()) {
                    const std::string token = std::string(kFactoryToken) + "/";
                    const std::string movedFrom = ref.compare(0, token.size(), token) == 0 ? ref.substr(token.size()) : std::string();
                    found = factory.Find({PathBasename(ref), name}, *layer.hash, movedFrom, first ? s.sampleLengthSmpl : 0);
                }
                if (!found.empty()) {
                    absolute = found;
                    ++report.found;
                }
            }
            if (FileExists(absolute)) {
                path = absolute;
                if (data.empty()) {
                    if (std::optional<SampleFileAudio> audio = ReadSampleFile(absolute)) {
                        data = std::move(audio->wav);
                        fromFile = true;
                        ++report.read;
                    } else {
                        report.AddMissing(PathBasename(absolute));
                    }
                }
#if defined(__APPLE__) && TARGET_OS_IPHONE
                // iOS: never retain an external path outside `$LIBRARY` /
                // `$FACTORY`; materialize into `$LIBRARY/User/Generated/Imported`
                // at the next persist point instead.
                if (!data.empty() && !IsSandboxSamplePath(path, roots)) {
                    path.clear();
                    *layer.materializeToImported = true;
                }
#endif
            } else if (data.empty()) {
                // Nothing to play; the ref survives a re-save.
                path = absolute.empty() ? ref : absolute;
                report.AddMissing(layer.sourceFileName->empty() ? PathBasename(ref) : *layer.sourceFileName);
            } else {
                path.clear(); // a clipboard's bytes from elsewhere: a file below
#if defined(__APPLE__) && TARGET_OS_IPHONE
                *layer.materializeToImported = true;
#endif
            }
        }
        if (SampleLayerUnbacked(data, path)) {
#if defined(__APPLE__) && TARGET_OS_IPHONE
            *layer.materializeToImported = true;
#else
            const std::string stem = layer.sourceFileName->empty() ? padName : PathStem(*layer.sourceFileName);
            const std::string written = MaterializeSample(data, roots, kImportedFolder, stem);
            if (written.empty()) ++report.failed; else { path = written; ++report.materialized; }
#endif
        }
        if (!data.empty() && (fromFile || layer.hash->empty())) *layer.hash = Blake2b128Hex(data);
        if (first && fromFile) {
            // The file may have changed since the document was written: the
            // trim must fit what is there now.
            const std::optional<oxo::sampler::DecodedWaveSample> decoded =
                oxo::sampler::SampleWaveCodec::Decode(data.data(), data.size());
            const int frames = decoded ? decoded->FrameCount() : 0;
            if (frames > 0 && frames != s.sampleLengthSmpl) {
                s.sampleLengthSmpl = frames;
                s.sampleEndSmpl = oxo::sampler::ClampInt(s.sampleEndSmpl, 1, frames);
                s.sampleStartSmpl = oxo::sampler::ClampInt(s.sampleStartSmpl, 0, s.sampleEndSmpl - 1);
                if (s.sampleSingleCycleSmpl > frames) s.sampleSingleCycleSmpl = 0;
            }
        }
        first = false;
    }
}

} // namespace detail

template <typename Doc>
inline SampleFileReport ResolveSamples(Doc &doc, const SampleRoots &roots) {
    SampleFileReport report;
    FactorySampleIndex factory(roots.factory);
    ForEachPad(doc, [&](PadDoc &pad) { detail::ResolveSlotSamples(pad.slot, pad.name, roots, factory, report); });
    return report;
}

// A persist point (a file save, the host's getState): every layer with
// audio but no file gets one in `$LIBRARY/User/Generated/Processed` (a
// destructive edit since the last persist) or `$LIBRARY/User/Generated/Imported`
// (a deferred external import on iOS). A failure leaves the layer unbacked —
// the encoder then writes its blob, so nothing is lost.
template <typename Doc>
inline SampleFileReport MaterializeUnbackedSamples(Doc &doc, const SampleRoots &roots) {
    SampleFileReport report;
    ForEachPad(doc, [&](PadDoc &pad) {
        for (SampleLayerRef layer : SampleLayerRefs(pad.slot)) {
            if (!SampleLayerUnbacked(*layer.data, *layer.path)) continue;
            const char *folder = *layer.materializeToImported ? kImportedFolder : kProcessedFolder;
            const std::string stem = !layer.displayFileName->empty() ? *layer.displayFileName
                                   : !layer.sourceFileName->empty() ? PathStem(*layer.sourceFileName)
                                   : pad.name;
            const std::string written = MaterializeSample(*layer.data, roots, folder, stem);
            if (written.empty()) { ++report.failed; continue; }
            *layer.path = written;
            *layer.hash = Blake2b128Hex(*layer.data);
            *layer.materializeToImported = false;
            ++report.materialized;
        }
    });
    return report;
}

// "Consolidate samples": every sample of the document copied into
// `folder` (absolute; `<document folder>/<name>.samples`), the layers
// re-pointed at the copies — the copies are the document's samples from
// now on. A copy is named after what the waveform shows: the sample's
// DISPLAY name (the user's rename), else its source file's, else the file's
// own — one the app wrote under `$LIBRARY/User/Generated` (`roots.data`)
// loses the timestamp / ` -N` it was given (`MaterializedSampleStem`) —,
// else the pad's. It keeps the file's format; a blob is a WAV.
// Deduped on the hash: the same hit on five pads = ONE file; a copy
// already there from an earlier consolidate is reused. A name taken by
// different audio gets a `-1`, `-2`... suffix — unless the file there is
// stale (nothing in the document points at it: it is replaced). Unbacked
// audio is written straight into the folder. Missing layers stay missing.
// The folder ends up CLEAN: every file in it the document no longer points
// at (a sample replaced, cleared) is removed — the folder belongs to this
// document.
template <typename Doc>
inline SampleFileReport ConsolidateSamples(Doc &doc, const std::string &folder, const SampleRoots &roots = {}) {
    SampleFileReport report;
    std::vector<std::pair<std::string, std::string>> byHash; // hash -> path in `folder`
    std::vector<std::string> referenced;                      // every path in `folder` the document keeps
    std::vector<std::string> taken;                           // every path the document points at, before + after
    ForEachPad(doc, [&taken](PadDoc &pad) {
        for (SampleLayerRef layer : SampleLayerRefs(pad.slot)) if (!layer.path->empty()) taken.push_back(*layer.path);
    });
    auto contains = [](const std::vector<std::string> &paths, const std::string &path) {
        for (const std::string &p : paths) if (SamePathIgnoringCase(p, path)) return true;
        return false;
    };
    auto known = [&byHash](const std::string &hash) -> const std::string * {
        for (const auto &pair : byHash) if (pair.first == hash) return &pair.second;
        return nullptr;
    };
    auto hashOfFile = [](const std::string &path) -> std::string {
        const std::optional<SampleFileAudio> audio = ReadSampleFile(path);
        return audio ? Blake2b128Hex(audio->wav) : std::string();
    };
    std::error_code ec;
    std::filesystem::create_directories(FsPath(folder), ec);
    ForEachPad(doc, [&](PadDoc &pad) {
        for (SampleLayerRef layer : SampleLayerRefs(pad.slot)) {
            std::vector<std::uint8_t> &data = *layer.data;
            std::string &path = *layer.path;
            if (data.empty()) { if (!path.empty()) referenced.push_back(path); continue; }
            if (layer.hash->empty()) *layer.hash = Blake2b128Hex(data);
            if (const std::string *existing = known(*layer.hash)) { path = *existing; continue; }
            const bool backed = FileExists(path);
            // Named like the waveform; the file's format kept, a blob is a WAV.
            std::string name = *layer.displayFileName;
            if (name.empty()) name = PathStem(PathBasename(*layer.sourceFileName));
            if (name.empty() && backed) {
                name = PathStem(PathBasename(path));
                if (IsGeneratedSamplePath(path, roots)) name = MaterializedSampleStem(name);
            }
            if (name.empty()) name = pad.name;
            const std::string stem = SanitizeFileStem(name);
            std::string ext = backed ? PathExtension(PathBasename(path)) : std::string("wav");
            if (ext.empty()) ext = "wav";
            // The first free name: in place, absent, the same audio, or stale.
            std::string destination;
            bool present = false; // `destination` already holds this audio
            bool stale = false;   // `destination` holds a file nothing points at
            for (int n = 0; n < 10000; ++n) {
                destination = JoinPath(folder, (n == 0 ? stem : stem + "-" + std::to_string(n)) + "." + ext);
                if (destination == path || !FileExists(destination)) break;
                if (hashOfFile(destination) == *layer.hash) { present = true; break; }
                if (!contains(taken, destination)) { stale = true; break; }
            }
            if (destination == path) { // already consolidated in place
                byHash.emplace_back(*layer.hash, path);
                referenced.push_back(path);
                continue;
            }
            if (stale) { std::filesystem::remove(FsPath(destination), ec); ec.clear(); }
            bool ok = false;
            if (present) {
                ok = true;
            } else if (backed) {
                ok = std::filesystem::copy_file(FsPath(path), FsPath(destination), ec) && !ec;
                ec.clear();
            } else {
                ok = WriteFileBytes(destination, data);
            }
            if (!ok) { ++report.failed; continue; }
            path = destination;
            byHash.emplace_back(*layer.hash, destination);
            referenced.push_back(destination);
            taken.push_back(destination);
            ++report.materialized;
        }
    });
    // The sweep: regular files of the folder itself (no recursion) the
    // document does not reference any more.
    for (const std::filesystem::directory_entry &entry : std::filesystem::directory_iterator(FsPath(folder), ec)) {
        if (!entry.is_regular_file(ec)) continue;
        if (contains(referenced, JoinPath(folder, PathString(entry.path().filename())))) continue;
        std::filesystem::remove(entry.path(), ec);
        ec.clear();
    }
    return report;
}

// The consolidated folder of a document: `<folder>/<name>.samples`.
inline std::string ConsolidatedSamplesFolder(const std::string &documentFolder, const std::string &documentName) {
    return JoinPath(documentFolder, SanitizeFileStem(documentName) + kConsolidatedFolderSuffix);
}

// ---- conversions to the instrument ------------------------------------------------

// The sampler's config for the whole preset: pad (e, p) = slot e*16+p, the
// engines' MIDI channels, SINGLE (pad) mode. Goes through Simple's config
// buffer so the 78 slot fields have ONE encoder.
inline std::array<std::int32_t, oxo::sampler::kConfigBufferCount> BuildConfigBuffer(const PresetDoc &preset) {
    oxo::sampler::SamplePresetDoc sampleDoc;
    sampleDoc.mode = oxo::sampler::kVoiceModeSingle;
    sampleDoc.masterOutputDb = preset.masterOutputDb;
    for (int engine = 0; engine < kEngineCount; ++engine) {
        const EngineDoc &engineDoc = preset.engines[(std::size_t)engine];
        sampleDoc.engineChannel[(std::size_t)engine] = engineDoc.midiChannel;
        sampleDoc.engineMute[(std::size_t)engine] = engineDoc.mute;
        sampleDoc.engineSolo[(std::size_t)engine] = engineDoc.solo;
        sampleDoc.engineLevelDb[(std::size_t)engine] = engineDoc.levelDb;
        sampleDoc.engineOutput[(std::size_t)engine] = engineDoc.output;
        sampleDoc.engineEq[(std::size_t)engine] = engineDoc.eq;
        sampleDoc.engineFx[(std::size_t)engine] = engineDoc.kit.fx;
    }
    // The pads in place: no copy of their audio (see EncodeConfigBuffer).
    return oxo::sampler::EncodeConfigBuffer(sampleDoc, [&preset](int slot) -> const oxo::sampler::SamplePresetSlotDoc & {
        return preset.engines[(std::size_t)oxo::sampler::SlotEngine(slot)]
            .kit.pads[(std::size_t)oxo::sampler::SlotPad(slot)].slot;
    });
}

inline oxo::sampler::EngineConfig BuildEngineConfig(const PresetDoc &preset) {
    const std::array<std::int32_t, oxo::sampler::kConfigBufferCount> buffer = BuildConfigBuffer(preset);
    oxo::sampler::EngineConfig config;
    (void)oxo::sampler::DecodeConfigBuffer(buffer.data(), (std::int32_t)buffer.size(), config);
    return config;
}

// The selected pad as a sampler slot index (session state of the preset).
inline int SelectedSlot(const PresetDoc &preset) {
    return oxo::sampler::SlotIndexFor(oxo::sampler::ClampInt(preset.selectedEngine, 0, kEngineCount - 1),
                                      oxo::sampler::ClampInt(preset.selectedPad, 0, kPadsPerEngine - 1));
}

inline PadDoc &SelectedPad(PresetDoc &preset) {
    return preset.engines[(std::size_t)oxo::sampler::ClampInt(preset.selectedEngine, 0, kEngineCount - 1)]
        .kit.pads[(std::size_t)oxo::sampler::ClampInt(preset.selectedPad, 0, kPadsPerEngine - 1)];
}

inline const PadDoc &SelectedPad(const PresetDoc &preset) {
    return preset.engines[(std::size_t)oxo::sampler::ClampInt(preset.selectedEngine, 0, kEngineCount - 1)]
        .kit.pads[(std::size_t)oxo::sampler::ClampInt(preset.selectedPad, 0, kPadsPerEngine - 1)];
}

// Modulation-lane step -> the core's lane value (the core emits value - 1
// as the wire, 0 = no event). An offset lane: value + 101 (-100 -> 1, 0 ->
// 101 = an explicit "back to centre", +100 -> 201), decoded by
// DecodeControlModulationWireValue on the sampler side. POSITION: the slice
// itself + 1 (slice 0 -> wire 0 = "the trim's wave", also explicit, so the
// previous step's slice does not stick).
inline int EncodeModLaneStep(int kind, int value) {
    if (kind == kLanePosition) return oxo::sampler::ClampInt(value, 0, oxo::sampler::SamplerEngine::kSliceMax) + 1;
    return oxo::sampler::ClampInt(value, -100, 100) + 101;
}

// A modulation lane is LIVE (feeds the sampler, holds its mask bit) when
// any step is off its default; an untouched lane is OFF: controller 0,
// nothing emitted.
inline bool ModLaneIsLive(const LaneDoc &lane, int kind) {
    const int defaultValue = LaneRangeFor(kind).defaultValue;
    for (int value : lane.steps) {
        if (value != defaultValue) return true;
    }
    return false;
}

// One engine pattern -> the steps core's snapshot: 16 tracks, every step a
// FIX note at 60 + PITCH lane (+ OCTAVE x 12 through the octave lane),
// polymetric last steps, the modulation lanes on the core's CC lanes (lane
// kind - kLaneModFirst) with the target code as the controller number (0 =
// OFF for an unused lane). Pad mute/solo stay with the sampler (PadNoteOn
// skips inaudible pads), so track.mute is never set here.
inline void FillPatternSnapshot(const PatternDoc &pattern, int swingPercent, oxo::engine::ConfigSnapshot &config) {
    static_assert(std::is_trivially_destructible_v<oxo::engine::ConfigSnapshot>);
    new (&config) oxo::engine::ConfigSnapshot();
    config.trackCount = kPadsPerEngine;
    config.swingPercent = oxo::sampler::ClampInt(swingPercent, 50, 75);
    config.notePoolCount = 0;
    const PadLanesDoc defaultLanes = MakeDefaultPadLanes();
    for (int pad = 0; pad < kPadsPerEngine; ++pad) {
        const PadLanesDoc &lanes = (std::size_t)pad < pattern.pads.size() ? pattern.pads[(std::size_t)pad] : defaultLanes;
        oxo::engine::TrackConfig &track = config.tracks[pad];
        track.resolution = pattern.resolution > 0 ? pattern.resolution : 16;
        track.direction = pattern.direction;
        track.channel = 0;
        track.mute = false;
        track.portamentoCCNumber = 0;
        track.fillMode = oxo::engine::kFillModeEmpty;
        track.trackOctave = 0;
        track.trackTranspose = 0;
        track.outputChordCount = 0;
        for (int offset : lanes.chord) {
            if (offset != 0) track.outputChordIntervals[track.outputChordCount++] = offset;
        }

        const LaneDoc &gate = lanes.lanes[kLaneGate];
        const LaneDoc &velocity = lanes.lanes[kLaneVelocity];
        const LaneDoc &length = lanes.lanes[kLaneLength];
        const LaneDoc &pitch = lanes.lanes[kLanePitch];
        const LaneDoc &octave = lanes.lanes[kLaneOctave];
        const LaneDoc &probability = lanes.lanes[kLaneProbability];
        const LaneDoc &hold = lanes.lanes[kLaneHold];
        const LaneDoc &shift = lanes.lanes[kLaneShift];
        const LaneDoc &repeats = lanes.lanes[kLaneRepeats];

        track.stepCount = gate.lastStep;
        track.tieStepCount = hold.lastStep;
        track.shiftStepCount = shift.lastStep;
        track.repeatsStepCount = repeats.lastStep;
        track.notesStepCount = pitch.lastStep;
        track.octaveStepCount = octave.lastStep;
        track.velocityStepCount = velocity.lastStep;
        track.lengthStepCount = length.lastStep;
        track.probabilityStepCount = probability.lastStep;

        for (int kind = kLaneModFirst; kind < kLaneKindCount; ++kind) {
            const int cc = kind - kLaneModFirst;
            const LaneDoc &lane = lanes.lanes[(std::size_t)kind];
            const bool live = ModLaneIsLive(lane, kind);
            track.ccNumber[cc] = live ? (std::uint8_t)ModLaneTargetCode(kind) : 0;
            track.ccSmooth[cc] = LaneIsSmoothable(kind) ? (std::uint8_t)oxo::sampler::ClampInt(lane.smooth, 0, 100) : 0;
            track.ccStepCount[cc] = lane.lastStep;
            for (int step = 0; step < kStepCount; ++step) {
                track.ccSteps[cc][step] = live ? EncodeModLaneStep(kind, lane.steps[(std::size_t)step]) : 0;
            }
        }

        for (int step = 0; step < kStepCount; ++step) {
            const std::size_t s = (std::size_t)step;
            track.gateSteps[step] = NoteSoundingLength(gate, step);
            track.tieSteps[step] = hold.steps[s];
            track.fixSteps[step] = 1;
            track.notesSteps[step] = pitch.steps[s];
            track.noteStepChordCounts[step] = 1;
            for (int n = 0; n < oxo::engine::kStepChordNoteLimit; ++n) {
                track.noteStepChordValues[step][n] = pitch.steps[s];
            }
            track.octaveSteps[step] = octave.steps[s];
            track.velocitySteps[step] = velocity.steps[s];
            track.lengthSteps[step] = length.steps[s];
            track.probabilitySteps[step] = probability.steps[s];
            track.shiftSteps[step] = shift.steps[s];
            track.repeatsSteps[step] = repeats.steps[s];
        }
    }
}

inline oxo::engine::ConfigSnapshot BuildPatternSnapshot(const PatternDoc &pattern, int swingPercent) {
    oxo::engine::ConfigSnapshot config;
    FillPatternSnapshot(pattern, swingPercent, config);
    return config;
}

inline oxo::engine::ConfigSnapshot BuildEngineSnapshot(const PresetDoc &preset, int engine) {
    const EngineDoc &engineDoc = preset.engines[(std::size_t)oxo::sampler::ClampInt(engine, 0, kEngineCount - 1)];
    if (engineDoc.patterns.empty()) return BuildPatternSnapshot(MakeDefaultPattern(0), preset.swingPercent);
    const int pattern = oxo::sampler::ClampInt(engineDoc.currentPattern, 0, (int)engineDoc.patterns.size() - 1);
    return BuildPatternSnapshot(engineDoc.patterns[(std::size_t)pattern], preset.swingPercent);
}

// The same snapshots ON THE HEAP: a ConfigSnapshot is ~258 KB, and by-value
// temporaries overflow 1 MB main-thread stacks (iOS AUv3 appex and Windows
// DAWs, where MSVC inlines multiple return paths without NRVO). Allocate on
// the heap first and fill in place so zero ConfigSnapshot bytes hit the stack.
inline std::unique_ptr<oxo::engine::ConfigSnapshot> NewPatternSnapshot(const PatternDoc &pattern, int swingPercent) {
    auto snapshot = std::make_unique<oxo::engine::ConfigSnapshot>();
    FillPatternSnapshot(pattern, swingPercent, *snapshot);
    return snapshot;
}

inline std::unique_ptr<oxo::engine::ConfigSnapshot> NewEngineSnapshot(const PresetDoc &preset, int engine) {
    const EngineDoc &engineDoc = preset.engines[(std::size_t)oxo::sampler::ClampInt(engine, 0, kEngineCount - 1)];
    if (engineDoc.patterns.empty()) return NewPatternSnapshot(MakeDefaultPattern(0), preset.swingPercent);
    const int pattern = oxo::sampler::ClampInt(engineDoc.currentPattern, 0, (int)engineDoc.patterns.size() - 1);
    return NewPatternSnapshot(engineDoc.patterns[(std::size_t)pattern], preset.swingPercent);
}

// Launch grid in beats for PadSequencer::ArmLaunch.
inline double LaunchGridBeats(const PresetDoc &preset) {
    return (double)oxo::sampler::ClampInt(preset.launchGridSixteenths, 0, 64) * 0.25;
}

inline double SceneLaunchGridBeats(const PresetDoc &preset) {
    return (double)oxo::sampler::ClampInt(preset.sceneLaunchGridSixteenths, 0, 64) * 0.25;
}

} // namespace drums
} // namespace oxo
