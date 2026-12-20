//
//  OxoWinDrumsModel.h
//  The Windows editor's Drums MODEL — the C++ twin of `Shared/DrumsStore
//  .swift`'s data half: the engine's SUMMARY (names, selection, per pad
//  has-sample / choke / key / M / S, scenes, pending launches), the selected
//  engine's current PATTERN (`PatternJSON`), the lane kinds (`LaneKind`
//  order of DrumsCore/DrumsDocument.hpp, mirrored BY INDEX) and the pure
//  helpers (playhead mapping, labels). Nothing here is the truth: every edit
//  is a hook into the engine, which bumps its revision; the editor re-reads.
//

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "../../../third_party/nlohmann_json/include/nlohmann/json.hpp"
#include "EngineCore/SamplePresetCodec.hpp"
#include "OxoWinDrumsLayout.h"

namespace oxo {
namespace vst3 {
namespace drumsmodel {

constexpr int kEngineCount = DL::kEngineCount;
constexpr int kPadsPerEngine = DL::kPadsPerEngine;
constexpr int kChokeGroupCount = 16;
constexpr int kStepCount = DL::kStepCount;
constexpr int kPatternsPerEngine = DL::kPatternsPerEngine;
constexpr int kStepsPerPage = DL::kStepsPerPage;
constexpr int kChordSlotCount = DL::kChordSlotCount;
constexpr int kChordMaxOffset = DL::kChordMaxOffset;
constexpr int kSceneCount = DL::kSceneCount;

// ---- Lanes (DrumsLaneKind) ---------------------------------------------------

enum LaneKind : int {
    kLaneGate = 0, kLaneVelocity, kLaneLength, kLanePitch, kLaneOctave, kLaneProbability,
    // 0 OFF, 1 HOLD (the note holds to the next gate), 2 LEGATO (overlap).
    kLaneHold,
    // SHIFT: -90..90 = hundredths of a step (the whole step plays later /
    // earlier). REPEATS: 1..4 hits inside the step's first step.
    kLaneShift, kLaneRepeats,
    // Modulation lanes: -100..100 offsets of the pad's knob, except POSITION
    // = the 1-based SLICE of the pad's single-cycle grid (0 = the trim's wave).
    kLaneStart, kLaneEnd, kLaneLoop, kLaneLoopMode, kLanePosition, kLaneSampleDelay, kLaneHpf, kLaneLpf,
    kLaneAttack1, kLaneDecay1, kLaneRelease1, kLaneAttack2, kLaneDecay2, kLaneRelease2, kLanePan, kLaneLevel,
    // The pad's mixer SEND A / B / C.
    kLaneSendA, kLaneSendB, kLaneSendC,
    kLaneCount
};

inline const char *LaneKey(int kind) {
    static const char *const kKeys[kLaneCount] = {
        "gate", "velocity", "length", "pitch", "octave", "probability", "hold", "shift", "repeats",
        "start", "end", "loop", "loop_mode", "position", "sample_delay", "hpf", "lpf",
        "attack1", "decay1", "release1", "attack2", "decay2", "release2", "pan", "level",
        "send_a", "send_b", "send_c"};
    return kind >= 0 && kind < kLaneCount ? kKeys[kind] : "";
}

inline const char *LaneLabel(int kind) {
    static const char *const kLabels[kLaneCount] = {
        "Gate", "Velocity", "Length", "Pitch", "Octave", "Probability", "Hold/Legato", "Shift", "Repeats",
        "START", "END", "LOOP", "LOOP MODE", "SLICE", "SAMPLE DELAY", "HPF", "LPF",
        "ATTACK1", "DECAY1", "RELEASE1", "ATTACK2", "DECAY2", "RELEASE2", "PAN", "LEVEL",
        "SEND FX A", "SEND FX B", "SEND FX C"};
    return kind >= 0 && kind < kLaneCount ? kLabels[kind] : "";
}

inline bool LaneIsModulation(int kind) { return kind >= kLaneStart; }
// Lanes whose value is a continuous offset the sampler can SLEW.
inline bool LaneIsSmoothable(int kind) {
    return LaneIsModulation(kind) && kind != kLanePosition && kind != kLaneLoopMode && kind != kLaneSampleDelay;
}
inline bool LaneIsToggle(int kind) { return kind == kLaneHold; }

struct LaneRange { int lo, hi; };
// `LaneRangeFor`: the codec's clamp.
inline LaneRange LaneRangeOf(int kind) {
    switch (kind) {
        case kLaneGate: return {0, kStepCount}; // 0 = no note, else its NOTE LENGTH in steps
        case kLaneVelocity: return {0, 127};
        case kLaneLength: return {0, 100};
        case kLanePitch: return {-12, 12};
        case kLaneOctave: return {-3, 3};
        case kLaneProbability: return {0, 8};
        case kLaneHold: return {0, 2};
        case kLaneShift: return {-90, 90};
        case kLaneRepeats: return {1, 4};
        case kLanePosition: return {0, 200};
        default: return {-100, 100};
    }
}
// The range the LANE shows and paints for a pad: POSITION spans the pad's
// slices (0 = the trim's wave, 1..N), no grid = 0 only.
inline LaneRange LaneRangeFor(int kind, int waveCount) {
    return kind == kLanePosition ? LaneRange{0, std::max(waveCount, 0)} : LaneRangeOf(kind);
}
inline bool LaneIsBipolar(int kind) { return LaneRangeOf(kind).lo < 0; }
inline int LaneDefault(int kind) {
    switch (kind) {
        case kLaneVelocity: return 100;
        case kLaneLength: return 75;
        case kLaneRepeats: return 1;
        default: return 0;
    }
}

// The step's value as the lane shows it above the bar.
inline std::string LaneValueLabel(int kind, int value) {
    switch (kind) {
        case kLaneGate: return value != 0 ? "ON" : "";
        case kLaneHold: { static const char *const k[] = {"", "HOLD", "LEG"}; return k[std::clamp(value, 0, 2)]; }
        case kLaneProbability: {
            static const char *const k[] = {"1/1", "1/2", "2/2", "1/4", "2/4", "3/4", "4/4", "1/8", "8/8"};
            return value >= 0 && value < 9 ? k[value] : std::to_string(value);
        }
        case kLaneVelocity:
        case kLaneLength: return std::to_string(value);
        case kLaneRepeats: return "x" + std::to_string(value);
        case kLanePosition: return value > 0 ? std::to_string(value) : "\xE2\x80\x93"; // en dash
        case kLaneLoopMode: {
            // +-25 per mode (the sampler's law): the step reads as a mode offset.
            const int modes = value > 0 ? (value + 12) / 25 : (value - 12) / 25;
            return modes > 0 ? "+" + std::to_string(modes) : std::to_string(modes);
        }
        default: return value > 0 ? "+" + std::to_string(value) : std::to_string(value);
    }
}

// The lanes offered by the parameter-lane dropdown, in its three columns
// (mac `DrumsLaneKind.parameterLaneColumns`: 11 / 6 / 10, top to bottom),
// flattened ROW-MAJOR for the DropdownList grid; -1 = an inert blank cell
// under a short column.
constexpr int kParameterLaneColumns = 3;
inline const std::vector<int> &ParameterLanes() {
    static const std::vector<int> kLanes = [] {
        const std::vector<int> columns[kParameterLaneColumns] = {
            {kLaneHold, kLaneVelocity, kLaneLength, kLaneShift, kLaneRepeats, kLanePitch, kLaneOctave, kLaneProbability,
             kLaneSendA, kLaneSendB, kLaneSendC},
            {kLaneStart, kLaneEnd, kLaneLoop, kLaneLoopMode, kLanePosition, kLaneSampleDelay},
            {kLaneHpf, kLaneLpf, kLaneAttack1, kLaneDecay1, kLaneRelease1, kLaneAttack2, kLaneDecay2, kLaneRelease2,
             kLanePan, kLaneLevel}};
        std::size_t rows = 0;
        for (const std::vector<int> &column : columns) rows = std::max(rows, column.size());
        std::vector<int> grid;
        for (std::size_t row = 0; row < rows; ++row) {
            for (const std::vector<int> &column : columns) grid.push_back(row < column.size() ? column[row] : -1);
        }
        return grid;
    }();
    return kLanes;
}

struct Lane {
    std::array<int, kStepCount> steps{};
    int lastStep = 16;
    int smooth = 0; // SMOOTH knob (0..100, 0 = instant), smoothable lanes only

    explicit Lane(int kind = kLaneGate) { steps.fill(LaneDefault(kind)); }
    bool operator==(const Lane &o) const { return steps == o.steps && lastStep == o.lastStep && smooth == o.smooth; }
    bool operator!=(const Lane &o) const { return !(*this == o); }
};

struct PadLanes {
    std::array<Lane, kLaneCount> lanes;
    // CHORD MEMORY (`PadLanesDoc::chord`): one semitone offset per slot, 0 = unused.
    std::array<int, kChordSlotCount> chord{};

    PadLanes() {
        for (int kind = 0; kind < kLaneCount; ++kind) lanes[(std::size_t)kind] = Lane(kind);
    }
    Lane &operator[](int kind) { return lanes[(std::size_t)std::clamp(kind, 0, kLaneCount - 1)]; }
    const Lane &operator[](int kind) const { return lanes[(std::size_t)std::clamp(kind, 0, kLaneCount - 1)]; }
    // "This lane is doing something": a step off the lane's default (the
    // engine's `ModLaneIsLive`). A shortened last step alone changes nothing.
    bool IsUsed(int kind) const {
        const Lane &lane = (*this)[kind];
        const int def = LaneDefault(kind);
        return std::any_of(lane.steps.begin(), lane.steps.end(), [def](int v) { return v != def; });
    }
    bool HasChord() const { return std::any_of(chord.begin(), chord.end(), [](int v) { return v != 0; }); }
    // The Chord chip's label: "Chord" + the non-zero offsets in slot order ("Chord +3 +7 -12").
    std::string ChordLabel() const {
        std::string label = "Chord";
        for (int v : chord)
            if (v != 0) label += (v > 0 ? " +" : " ") + std::to_string(v);
        return label;
    }
    bool operator==(const PadLanes &o) const { return lanes == o.lanes && chord == o.chord; }
    bool operator!=(const PadLanes &o) const { return !(*this == o); }
};

// The selected engine's CURRENT pattern (the engine's `PatternJSON`).
struct Pattern {
    int index = 0;
    std::string name;
    int resolution = 16;
    int direction = 0;
    std::vector<PadLanes> pads = std::vector<PadLanes>((std::size_t)kPadsPerEngine);

    bool operator==(const Pattern &o) const {
        return index == o.index && name == o.name && resolution == o.resolution && direction == o.direction && pads == o.pads;
    }
    bool operator!=(const Pattern &o) const { return !(*this == o); }

    // `applyPattern`: the codec's pattern object + "index".
    static bool Parse(const std::string &json, Pattern &out) {
        const nlohmann::json object = nlohmann::json::parse(json, nullptr, false);
        if (object.is_discarded() || !object.is_object()) return false;
        Pattern next;
        if (object.contains("index") && object["index"].is_number_integer()) {
            next.index = std::clamp(object["index"].get<int>(), 0, kPatternsPerEngine - 1);
        }
        if (object.contains("name") && object["name"].is_string()) next.name = object["name"].get<std::string>();
        if (object.contains("resolution") && object["resolution"].is_number_integer()) next.resolution = object["resolution"].get<int>();
        if (object.contains("direction") && object["direction"].is_number_integer()) next.direction = object["direction"].get<int>();
        if (object.contains("pads") && object["pads"].is_array()) {
            const nlohmann::json &pads = object["pads"];
            for (std::size_t padIndex = 0; padIndex < pads.size() && padIndex < (std::size_t)kPadsPerEngine; ++padIndex) {
                const nlohmann::json &padObject = pads[padIndex];
                if (!padObject.is_object()) continue;
                PadLanes lanes;
                for (int kind = 0; kind < kLaneCount; ++kind) {
                    const char *key = LaneKey(kind);
                    if (!padObject.contains(key) || !padObject[key].is_object()) continue;
                    const nlohmann::json &laneObject = padObject[key];
                    Lane lane(kind);
                    if (laneObject.contains("last_step") && laneObject["last_step"].is_number_integer()) {
                        lane.lastStep = std::clamp(laneObject["last_step"].get<int>(), 1, kStepCount);
                    }
                    if (laneObject.contains("smooth") && laneObject["smooth"].is_number_integer()) {
                        lane.smooth = std::clamp(laneObject["smooth"].get<int>(), 0, 100);
                    }
                    if (laneObject.contains("steps") && laneObject["steps"].is_array()) {
                        const nlohmann::json &steps = laneObject["steps"];
                        for (std::size_t step = 0; step < steps.size() && step < (std::size_t)kStepCount; ++step) {
                            if (steps[step].is_number_integer()) lane.steps[step] = steps[step].get<int>();
                        }
                    }
                    lanes[kind] = lane;
                }
                if (padObject.contains("chord") && padObject["chord"].is_array()) {
                    const nlohmann::json &chord = padObject["chord"];
                    for (std::size_t slot = 0; slot < chord.size() && slot < (std::size_t)kChordSlotCount; ++slot) {
                        if (chord[slot].is_number_integer()) {
                            lanes.chord[slot] = std::clamp(chord[slot].get<int>(), -kChordMaxOffset, kChordMaxOffset);
                        }
                    }
                }
                next.pads[padIndex] = lanes;
            }
        }
        out = std::move(next);
        return true;
    }
};

// ---- Notes (Shared `DrumsGateNote` / DrumsPatternModel's note helpers) ---------
// A NOTE of the gate grid: its row (pad), first step and LENGTH in steps (the
// gate cell's value; it covers step .. step + length - 1). Notes never overlap.
struct GateNote {
    int pad = 0;
    int step = 0;
    int length = 1;
    int End() const { return step + length; }
    bool operator==(const GateNote &o) const { return pad == o.pad && step == o.step && length == o.length; }
    bool operator!=(const GateNote &o) const { return !(*this == o); }
};

// The note covering (pad, step): false off a note.
inline bool NoteAt(const Pattern &pattern, int pad, int step, GateNote &out) {
    if (pad < 0 || pad >= (int)pattern.pads.size() || step < 0 || step >= kStepCount) return false;
    const auto &gate = pattern.pads[(std::size_t)pad][kLaneGate].steps;
    for (int start = step; start >= 0; --start) {
        const int length = gate[(std::size_t)start];
        if (length <= 0) continue;
        if (start + length <= step) return false;
        out = GateNote{pad, start, length};
        return true;
    }
    return false;
}

inline std::vector<GateNote> NotesOf(const Pattern &pattern, int pad) {
    std::vector<GateNote> notes;
    const auto &gate = pattern.pads[(std::size_t)pad][kLaneGate].steps;
    for (int step = 0; step < kStepCount; ++step) {
        if (gate[(std::size_t)step] > 0) notes.push_back(GateNote{pad, step, gate[(std::size_t)step]});
    }
    return notes;
}

// The longest end a note starting at `step` may take while RESIZED: the row's
// last step (past it — the faded wash — the grid's end).
inline int NoteEndLimit(const Pattern &pattern, int pad, int step) {
    const int lastStep = pattern.pads[(std::size_t)pad][kLaneGate].lastStep;
    return step < lastStep ? lastStep : kStepCount;
}

// `placed` notes written over the pattern's GATE lanes (a move or a resize;
// their sources already lifted), the OVERLAP RULE applied: a note starting
// inside a placed note goes, an earlier note running into a later one ends at
// its start. Returns the notes removed or cut (their original spans: the
// grid's ghosts). Other lanes untouched.
inline std::vector<GateNote> PlaceNotes(Pattern &pattern, const std::vector<GateNote> &placed) {
    std::vector<GateNote> ghosts;
    std::vector<int> pads;
    for (const GateNote &note : placed) {
        if (std::find(pads.begin(), pads.end(), note.pad) == pads.end()) pads.push_back(note.pad);
    }
    for (const int pad : pads) {
        struct Entry { GateNote note; bool placed; };
        std::vector<Entry> kept;
        for (const GateNote &note : NotesOf(pattern, pad)) {
            const bool covered = std::any_of(placed.begin(), placed.end(), [&](const GateNote &p) {
                return p.pad == pad && note.step >= p.step && note.step < p.End();
            });
            if (covered) ghosts.push_back(note);
            else kept.push_back({note, false});
        }
        for (const GateNote &note : placed) {
            if (note.pad == pad) kept.push_back({note, true});
        }
        std::stable_sort(kept.begin(), kept.end(), [](const Entry &a, const Entry &b) { return a.note.step < b.note.step; });
        for (std::size_t i = 0; i + 1 < kept.size(); ++i) {
            if (kept[i].note.End() <= kept[i + 1].note.step) continue;
            if (!kept[i].placed) ghosts.push_back(kept[i].note);
            kept[i].note.length = kept[i + 1].note.step - kept[i].note.step;
        }
        auto &gate = pattern.pads[(std::size_t)pad][kLaneGate].steps;
        gate.fill(0);
        for (const Entry &entry : kept) {
            if (entry.note.length > 0) gate[(std::size_t)entry.note.step] = entry.note.length;
        }
    }
    return ghosts;
}

// ---- Summary (DocumentHost::SummaryJSON) ---------------------------------------

struct PadInfo {
    std::string name;
    bool hasSample = false;
    // A sample FILE of the pad was not found when the document loaded (the
    // ref is kept, the pad is silent): the cell says so.
    bool missing = false;
    int sampleBytes = 0;
    // Layer 0's FILE (absolute UTF-8; empty = no sample / no file yet): the
    // pad menu's "Show in Explorer".
    std::string samplePath;
    int chokeGroup = 0;
    int key = 36;
    bool mute = false;
    bool solo = false;
    // The MIXER strip: the slot's LEVEL (0..100) and OUTPUT (0 TRACK, 1..7 OUT n).
    int level = 100;
    int output = 0;
    // ROUND-ROBIN layers: how many, which one the panel shows, the names
    // (only sent with 2+ layers).
    int layerCount = 0;
    int visibleLayer = 0;
    std::vector<std::string> layerNames;
};

struct EngineInfo {
    std::string name;
    int midiChannel = 1;
    bool mute = false;
    bool solo = false;
    int levelDb = 0; // -48..12
    int output = 0;  // the MIXER's track output: 0 MASTER, 1..7 OUT n
    oxo::sampler::EqConfig eq; // the MIXER's TRACK EQ (document units)
    int currentPattern = 0;
    int pendingPattern = -1;
    int patternEventsMask = 0;
    std::string kitName;
    oxo::sampler::KitFxConfig fx; // the MIXER's SEND EFFECTS + the pads' sends (summary `fx`)
    std::vector<PadInfo> pads = std::vector<PadInfo>((std::size_t)kPadsPerEngine);
};

struct SceneInfo {
    std::string name;
    std::array<int, kEngineCount> patterns{};
};

inline std::string DefaultEngineName(int engine) { return "Track " + std::to_string(engine + 1); } // kEngineNames
inline std::string DefaultSceneName(int scene) { return "Scene " + std::to_string(scene + 1); }
inline constexpr const char *kDefaultKitName = "New Kit"; // oxo::drums::kDefaultKitName
inline constexpr const char *kDefaultPresetName = "New Preset";

inline std::string TrimmedName(const std::string &name) {
    const std::size_t first = name.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? std::string() : name.substr(first, name.find_last_not_of(" \t\r\n") - first + 1);
}

struct Summary {
    std::string presetName = "New Preset";
    bool sequencerOn = true;
    int selectedEngine = 0;
    int selectedPad = 0;
    int masterOutputDb = -6;
    int swing = 50;
    int swingOffer = 0; // a loaded track's swing the engine OFFERS (50 = OFF, 0 = none): the scene bar's chip
    int selectedScene = 0;
    int pendingScene = -1;
    // The document's sequencer view; adopted only when `viewGeneration`
    // moved (a whole document arrived), -1 = not received yet.
    double sequencerZoom = 4.0;
    double sequencerCenter = 8.0;
    long long viewGeneration = -1;
    std::array<SceneInfo, kSceneCount> scenes;
    std::vector<std::string> missingSamples;
    std::array<EngineInfo, kEngineCount> engines;

    Summary() {
        for (int e = 0; e < kEngineCount; ++e) {
            EngineInfo &engine = engines[(std::size_t)e];
            engine.name = DefaultEngineName(e);
            engine.midiChannel = e + 1;
            for (int pad = 0; pad < kPadsPerEngine; ++pad) {
                engine.pads[(std::size_t)pad].name = "Pad " + std::to_string(pad + 1);
                engine.pads[(std::size_t)pad].key = 36 + pad;
            }
        }
        for (int s = 0; s < kSceneCount; ++s) scenes[(std::size_t)s].name = DefaultSceneName(s);
    }

    int SelectedSlot() const { return selectedEngine * kPadsPerEngine + selectedPad; }
    static int Slot(int engine, int pad) { return engine * kPadsPerEngine + pad; }
    const EngineInfo &CurrentEngine() const { return engines[(std::size_t)std::clamp(selectedEngine, 0, kEngineCount - 1)]; }
    const PadInfo &Pad(int pad) const { return CurrentEngine().pads[(std::size_t)std::clamp(pad, 0, kPadsPerEngine - 1)]; }
    std::string EngineLabel(int engine) const {
        const std::string &name = engines[(std::size_t)std::clamp(engine, 0, kEngineCount - 1)].name;
        return name.empty() ? DefaultEngineName(engine) : name;
    }
    std::string SceneLabel(int scene) const {
        const std::string &name = scenes[(std::size_t)std::clamp(scene, 0, kSceneCount - 1)].name;
        return name.empty() ? DefaultSceneName(scene) : name;
    }
    // The kit name over the pads ("New Kit" when the kit has none).
    std::string KitLabel(int engine) const {
        const std::string name = TrimmedName(engines[(std::size_t)std::clamp(engine, 0, kEngineCount - 1)].kitName);
        return name.empty() ? std::string(kDefaultKitName) : name;
    }
    // "Save kit as..." (mac `proposedKitSaveName`): the first real name of the
    // kit (not "New Kit"), the track (not "Track n"), the preset (not "New
    // Preset"); "New Kit" when none has one.
    std::string ProposedKitSaveName(int engine, const std::string &panelPresetName) const {
        engine = std::clamp(engine, 0, kEngineCount - 1);
        const std::string kit = TrimmedName(engines[(std::size_t)engine].kitName);
        if (!kit.empty() && kit != kDefaultKitName) return kit;
        const std::string track = TrimmedName(engines[(std::size_t)engine].name);
        if (!track.empty() && track != DefaultEngineName(engine) && track != std::to_string(engine + 1)) return track;
        const std::string preset = TrimmedName(panelPresetName);
        if (!preset.empty() && preset != kDefaultPresetName) return preset;
        return kDefaultKitName;
    }
    // `applySummary`: tolerant, missing keys keep the previous values.
    bool Apply(const std::string &json) {
        const nlohmann::json object = nlohmann::json::parse(json, nullptr, false);
        if (object.is_discarded() || !object.is_object()) return false;
        auto readString = [](const nlohmann::json &o, const char *key, std::string &target) {
            if (o.contains(key) && o[key].is_string()) target = o[key].get<std::string>();
        };
        auto readInt = [](const nlohmann::json &o, const char *key, int &target) {
            if (o.contains(key) && o[key].is_number_integer()) target = o[key].get<int>();
        };
        auto readBool = [](const nlohmann::json &o, const char *key, bool &target) {
            if (o.contains(key) && o[key].is_boolean()) target = o[key].get<bool>();
        };
        readString(object, "name", presetName);
        readBool(object, "sequencer_on", sequencerOn);
        readInt(object, "selected_engine", selectedEngine);
        selectedEngine = std::clamp(selectedEngine, 0, kEngineCount - 1);
        readInt(object, "selected_pad", selectedPad);
        selectedPad = std::clamp(selectedPad, 0, kPadsPerEngine - 1);
        readInt(object, "master_output_db", masterOutputDb);
        masterOutputDb = std::clamp(masterOutputDb, -48, 12);
        readInt(object, "swing", swing);
        swingOffer = 0;
        readInt(object, "swing_offer", swingOffer);
        // `launch_grid` / `scene_launch_grid` are NOT read: user preferences.
        readInt(object, "selected_scene", selectedScene);
        selectedScene = std::clamp(selectedScene, 0, kSceneCount - 1);
        readInt(object, "pending_scene", pendingScene);
        if (object.contains("sequencer_zoom") && object["sequencer_zoom"].is_number()) {
            sequencerZoom = object["sequencer_zoom"].get<double>();
        }
        if (object.contains("sequencer_center") && object["sequencer_center"].is_number()) {
            sequencerCenter = object["sequencer_center"].get<double>();
        }
        if (object.contains("sequencer_view_generation") && object["sequencer_view_generation"].is_number_integer()) {
            viewGeneration = object["sequencer_view_generation"].get<long long>();
        }
        if (object.contains("scenes") && object["scenes"].is_array()) {
            const nlohmann::json &list = object["scenes"];
            for (std::size_t i = 0; i < list.size() && i < (std::size_t)kSceneCount; ++i) {
                if (!list[i].is_object()) continue;
                readString(list[i], "name", scenes[i].name);
                if (list[i].contains("patterns") && list[i]["patterns"].is_array()
                    && list[i]["patterns"].size() == (std::size_t)kEngineCount) {
                    for (std::size_t e = 0; e < (std::size_t)kEngineCount; ++e) {
                        if (list[i]["patterns"][e].is_number_integer()) scenes[i].patterns[e] = list[i]["patterns"][e].get<int>();
                    }
                }
            }
        }
        if (object.contains("missing_samples") && object["missing_samples"].is_array()) {
            missingSamples.clear();
            for (const auto &entry : object["missing_samples"]) {
                if (entry.is_string()) missingSamples.push_back(entry.get<std::string>());
            }
        }
        if (!object.contains("engines") || !object["engines"].is_array()) return true;
        const nlohmann::json &list = object["engines"];
        for (std::size_t i = 0; i < list.size() && i < (std::size_t)kEngineCount; ++i) {
            const nlohmann::json &e = list[i];
            if (!e.is_object()) continue;
            EngineInfo &engine = engines[i];
            readString(e, "name", engine.name);
            readInt(e, "midi_channel", engine.midiChannel);
            readBool(e, "mute", engine.mute);
            readBool(e, "solo", engine.solo);
            readInt(e, "level_db", engine.levelDb);
            readInt(e, "output", engine.output);
            if (e.contains("eq")) {
                engine.eq = oxo::sampler::EqConfig{};
                oxo::sampler::detail::ReadEq(e, engine.eq.on, engine.eq.bands, engine.eq.gainDeciDb,
                                             engine.eq.lfoSpeed, engine.eq.lfoDepth, engine.eq.lowCutOn,
                                             engine.eq.lowCutFreqDeciHz);
            }
            readInt(e, "current_pattern", engine.currentPattern);
            readInt(e, "pending_pattern", engine.pendingPattern);
            readInt(e, "pattern_events", engine.patternEventsMask);
            readString(e, "kit_name", engine.kitName);
            if (e.contains("fx") && e["fx"].is_object()) {
                const nlohmann::json &fx = e["fx"];
                if (fx.contains("sends") && fx["sends"].is_array()) {
                    for (std::size_t p = 0; p < fx["sends"].size() && p < (std::size_t)kPadsPerEngine; ++p) {
                        const nlohmann::json &row = fx["sends"][p];
                        for (std::size_t f = 0; row.is_array() && f < row.size() && f < (std::size_t)oxo::sampler::kFxCount; ++f) {
                            if (row[f].is_number_integer()) engine.fx.sends[p][f] = row[f].get<int>();
                        }
                    }
                }
                if (fx.contains("eq")) {
                    oxo::sampler::EqConfig &eq = engine.fx.delayEq;
                    eq = oxo::sampler::EqConfig{};
                    oxo::sampler::detail::ReadEq(fx, eq.on, eq.bands, eq.gainDeciDb, eq.lfoSpeed, eq.lfoDepth, eq.lowCutOn,
                                                 eq.lowCutFreqDeciHz);
                }
                if (fx.contains("params") && fx["params"].is_array()) {
                    for (std::size_t f = 0; f < fx["params"].size() && f < (std::size_t)oxo::sampler::kFxCount; ++f) {
                        const nlohmann::json &row = fx["params"][f];
                        for (std::size_t p = 0; row.is_array() && p < row.size() && p < (std::size_t)oxo::sampler::kFxParamCount; ++p) {
                            if (row[p].is_number_integer()) engine.fx.params[f][p] = row[p].get<int>();
                        }
                    }
                }
            }
            if (!e.contains("pads") || !e["pads"].is_array()) continue;
            const nlohmann::json &pads = e["pads"];
            for (std::size_t p = 0; p < pads.size() && p < (std::size_t)kPadsPerEngine; ++p) {
                const nlohmann::json &po = pads[p];
                if (!po.is_object()) continue;
                PadInfo &pad = engine.pads[p];
                readString(po, "name", pad.name);
                readBool(po, "has_sample", pad.hasSample);
                readBool(po, "missing", pad.missing);
                readInt(po, "sample_bytes", pad.sampleBytes);
                readString(po, "sample_path", pad.samplePath);
                readInt(po, "choke_group", pad.chokeGroup);
                readInt(po, "key", pad.key);
                readBool(po, "mute", pad.mute);
                readBool(po, "solo", pad.solo);
                readInt(po, "level", pad.level);
                readInt(po, "output", pad.output);
                readInt(po, "layer_count", pad.layerCount);
                readInt(po, "visible_layer", pad.visibleLayer);
                pad.layerNames.clear();
                if (po.contains("layers") && po["layers"].is_array()) {
                    for (const auto &name : po["layers"]) {
                        if (name.is_string()) pad.layerNames.push_back(name.get<std::string>());
                    }
                }
            }
        }
        return true;
    }
};

// ---- Labels / tables ------------------------------------------------------------

// Launch quantization choices, in 16ths (0 = switch now).
inline const std::vector<int> &LaunchGrids() {
    static const std::vector<int> kGrids = {0, 4, 16, 32, 64};
    return kGrids;
}
inline std::string LaunchGridLabel(int sixteenths) {
    switch (sixteenths) {
        case 0: return "Now";
        case 4: return "1 beat";
        case 16: return "1 bar";
        default:
            return sixteenths % 16 == 0 ? std::to_string(sixteenths / 16) + " bars"
                                        : std::to_string(sixteenths) + "/16";
    }
}

inline std::string ResolutionLabel(int resolution) {
    const int base = resolution % 100;
    const int modifier = resolution / 100;
    return "1/" + std::to_string(base) + (modifier == 1 ? "D" : modifier == 2 ? "T" : "");
}
// Steps of `bars` 4/4 bars at a pattern `resolution`; 0 = not a whole number
// of steps (1/16D: 10.67 a bar). Mac `DrumsStore.steps(bars:resolution:)`.
// POSITION's "Spread on >" bar counts (mac `DrumsStore.spreadBars`).
inline constexpr int kSpreadBars[] = {1, 2, 3, 4, 6, 8};
inline constexpr int kSpreadBarCount = 6;
inline int StepsForBars(int bars, int resolution) {
    const int base = resolution % 100, modifier = resolution / 100;
    const int num = modifier == 1 ? 2 : modifier == 2 ? 3 : 1;
    const int den = modifier == 1 ? 3 : modifier == 2 ? 2 : 1;
    const int product = bars * base * num;
    return product % den == 0 ? product / den : 0;
}
// Oxo Sample's 18 divisions, row-major in kResolutionColumns: straight,
// dotted, triplet rows, finest first (mac `DrumsStore.resolutions`).
inline constexpr int kResolutionColumns = 6;
inline const std::vector<int> &Resolutions() {
    static const std::vector<int> kResolutions = {32, 16, 8, 4, 2, 1,
                                                  132, 116, 108, 104, 102, 101,
                                                  232, 216, 208, 204, 202, 201};
    return kResolutions;
}
inline const std::vector<std::string> &DirectionLabels() {
    static const std::vector<std::string> kLabels = {
        "\xE2\x86\x92", "\xE2\x86\x90", "\xE2\x86\x94", "\xE2\x86\x94" "2", "RND", "RND+"};
    return kLabels;
}

// Velocity for a press at `y` inside a cell of height `height`: 127 at the
// top edge down to ~30 at the bottom.
inline int VelocityForPress(double y, double height) {
    if (height <= 0) return 100;
    const double fraction = 1.0 - std::clamp(y / height, 0.0, 1.0);
    return (int)std::lround(30.0 + fraction * 97.0);
}

// ---- Playhead (polymetric: one per lane) ----------------------------------------
// MIRRORS `oxo::engine::DirectedLaneIndex` on the engine's monotonic counter.

namespace detail {
inline long long Modulo(long long value, long long count) {
    const long long r = value % count;
    return r < 0 ? r + count : r;
}
inline long long FloorDiv(long long value, long long count) { return (value - Modulo(value, count)) / count; }
inline std::uint64_t SplitMix64Finalize(std::uint64_t value) {
    std::uint64_t z = value;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}
inline long long RandomStepPosition(long long global, int track) {
    const std::uint64_t z = SplitMix64Finalize((std::uint64_t)global + 0x9E3779B97F4A7C15ULL * (std::uint64_t)(track + 1));
    return (long long)(z & 0x7FFFFFFFFFFFFFFFULL);
}
inline int SmartRandomLaneIndex(long long global, int count, int track) {
    const long long block = FloorDiv(global, count);
    const int indexInBlock = (int)Modulo(global, count);
    const std::uint64_t blockSeed = (std::uint64_t)block
        + 0x9E3779B97F4A7C15ULL * (std::uint64_t)(track + 1)
        + 0xD1B54A32D192ED03ULL * (std::uint64_t)(count + 1);
    std::vector<std::pair<std::uint64_t, int>> ranked;
    ranked.reserve((std::size_t)count);
    for (int i = 0; i < count; ++i) {
        ranked.emplace_back(SplitMix64Finalize(blockSeed + 0x94D049BB133111EBULL * (std::uint64_t)(i + 1)), i);
    }
    std::sort(ranked.begin(), ranked.end());
    return ranked[(std::size_t)indexInBlock].second;
}
} // namespace detail

inline int DirectedLaneIndex(long long global, int rawCount, int direction, int track) {
    const int count = std::max(1, rawCount);
    switch (direction) {
        case 1: return count - 1 - (int)detail::Modulo(global, count);
        case 2: {
            if (count < 2) return 0;
            const int period = 2 * count - 2;
            const int phase = (int)detail::Modulo(global, period);
            return phase < count ? phase : period - phase;
        }
        case 3: {
            const int period = 2 * count;
            const int phase = (int)detail::Modulo(global, period);
            return phase < count ? phase : period - 1 - phase;
        }
        case 4: return (int)detail::Modulo(detail::RandomStepPosition(global, track), count);
        case 5: return detail::SmartRandomLaneIndex(global, count, track);
        default: return (int)detail::Modulo(global, count);
    }
}

// The 4/4 bar global step `global` falls in at `resolution` (exact through
// the ratio). Mac `DrumsStore.barIndex(_:resolution:)`.
inline long long BarIndex(long long global, int resolution) {
    const int base = std::max(1, resolution % 100), modifier = resolution / 100;
    const int num = modifier == 1 ? 2 : modifier == 2 ? 3 : 1;
    const int den = modifier == 1 ? 3 : modifier == 2 ? 2 : 1;
    return detail::FloorDiv(global * den, (long long)base * num);
}

// ---- The editor's Drums view state (the panels read it at draw time) ---------------

enum class LastStepMode { kOff, kAllLanes, kPadLanes, kCurrentLane };
enum class PatternTool { kNone, kCopy, kSwap };

// The visible steps: `start` (fractional) .. `start + length` (Shared
// `DrumsViewport`); x is relative to the grid's left edge.
struct Viewport {
    double start = 0.0;
    double length = 16.0;

    double X(double step, double width) const { return (step - start) / length * width; }
    double StepAt(double x, double width) const { return start + x / std::max(width, 1.0) * length; }
    int StepIndexAt(double x, double width) const { return (int)std::floor(StepAt(x, width)); }
    // Every step at least partly visible.
    int FirstVisible() const { return std::max((int)std::floor(start), 0); }
    int LastVisible() const { return std::max(FirstVisible(), std::min((int)std::ceil(start + length) - 1, kStepCount - 1)); }
};

// The sequencer's ZOOM / PAN (Shared `DrumsStore.viewport`, the audio
// editor's model in steps): `zoom` 1 = all 128 steps .. 16 = 8 steps, `center` =
// the middle step, kept inside the pattern. View state SAVED WITH THE PRESET
// (`sequencer_zoom` / `sequencer_center`): the ruler drives it, every move
// goes to the engine (`setSequencerView`), a loaded document's comes back
// through the summary (`Summary::viewGeneration`).
constexpr double kMinVisibleSteps = 8.0;
constexpr double kMaxViewZoom = (double)kStepCount / kMinVisibleSteps;

struct ViewState {
    double zoom = (double)kStepCount / kStepsPerPage; // a new instance: 16 steps from step 1
    double center = kStepsPerPage / 2.0;

    Viewport Port() const {
        const double z = std::clamp(zoom, 1.0, kMaxViewZoom);
        const double length = (double)kStepCount / z;
        return Viewport{std::clamp(center - length / 2.0, 0.0, (double)kStepCount - length), length};
    }
    void Set(double nextZoom, double nextCenter) {
        zoom = std::clamp(nextZoom, 1.0, kMaxViewZoom);
        const double length = (double)kStepCount / zoom;
        center = std::clamp(nextCenter, length / 2.0, (double)kStepCount - length / 2.0);
    }
    // The zoom, keeping `step` under `x`.
    void SetZoomKeeping(double nextZoom, double step, double x, double width) {
        const double z = std::clamp(nextZoom, 1.0, kMaxViewZoom);
        const double length = (double)kStepCount / z;
        Set(z, step - x / std::max(width, 1.0) * length + length / 2.0);
    }
    void ZoomBy(double factor, double anchorX, double width) {
        SetZoomKeeping(zoom * factor, Port().StepAt(anchorX, width), anchorX, width);
    }
    // Scrolls by `dx` points (content follows the pointer).
    void Pan(double dx, double width) {
        const Viewport v = Port();
        Set(zoom, v.start + v.length / 2.0 - dx / std::max(width, 1.0) * v.length);
    }
    // Ruler double-click: step 1 .. the longest last step (8 at least).
    void Fit(int longestLastStep) {
        const double length = std::max((double)longestLastStep, kMinVisibleSteps);
        Set((double)kStepCount / length, length / 2.0);
    }
};

struct UiState {
    Summary summary;
    Pattern pattern;
    // Sequencer view state
    ViewState view;
    int laneKind = kLaneVelocity;
    LastStepMode lastStepMode = LastStepMode::kOff;
    PatternTool patternTool = PatternTool::kNone;
    PatternTool sceneTool = PatternTool::kNone;
    // The two LAUNCH GRIDS (user preferences, 16ths; 0 = now).
    int launchGrid = 0;
    int sceneLaunchGrid = 16;
    // Polled
    bool hasPlayhead = false;
    long long playheadGlobalStep = 0;
    // The bar counter's cycle: 4 or 8 bars (a click switches, not saved).
    int barCounterCycle = 4;
    double launchProgress = -1.0;
    double sceneLaunchProgress = -1.0;
    bool resyncArmed = false;
    double measureProgress = 0.0;
    std::uint64_t activityWord = 0; // bit = engine * 16 + pad
    bool liveRecord = false;
    // MIXER (mac DrumsStore `mixerVisible` / `mixerSelection`): shown over
    // the sequencer, its pad selection (bit = pad of the selected engine),
    // and the SELECTED pad's live LEVEL / OUTPUT (the Simple panel's, which
    // the summary only catches at the next merge) the strips read.
    bool mixerVisible = false;
    std::uint16_t mixerSelection = 0;
    int trackEqEngine = -1; // the mixer's open TRACK EQ (mac `trackEqEngine`), -1 = the strips
    int delayEqEngine = -1; // the mixer's open DELAY FEEDBACK EQ (mac `delayEqEngine`), -1 = closed
    bool MixerEqOpen() const { return trackEqEngine >= 0 || delayEqEngine >= 0; }
    int selectedPadLevel = 100;
    int selectedPadOutput = 0;
    int MixLevel(int pad) const { return pad == summary.selectedPad ? selectedPadLevel : summary.Pad(pad).level; }
    int MixOutput(int pad) const { return pad == summary.selectedPad ? selectedPadOutput : summary.Pad(pad).output; }
    bool InMixerSelection(int pad) const { return pad >= 0 && pad < 16 && ((mixerSelection >> pad) & 1u) != 0; }
    int SelectedPadCount() const {
        int n = 0;
        for (int p = 0; p < kPadsPerEngine; ++p) if ((mixerSelection >> p) & 1u) ++n;
        return n;
    }
    bool IsMultiPadSelected() const { return SelectedPadCount() > 1; }
    std::uint16_t ActivePadSelectionMask() const {
        return IsMultiPadSelected() ? mixerSelection : (std::uint16_t)(1u << std::clamp(summary.selectedPad, 0, kPadsPerEngine - 1));
    }
    // A row knob (mac `DrumsMixKnob`): 0 LEVEL, 1..3 the SEND to FX A..C.
    int MixKnobValue(int knob, int pad) const {
        if (knob <= 0) return MixLevel(pad);
        return summary.CurrentEngine().fx.sends[(std::size_t)std::clamp(pad, 0, kPadsPerEngine - 1)][std::clamp(knob - 1, 0, 2)];
    }
    const oxo::sampler::KitFxConfig &KitFx() const { return summary.CurrentEngine().fx; }
    // The selected track's live lane offsets per pad and row knob (mac
    // `padMixModulation`): the orange rings. Polled at 30 Hz.
    static constexpr int kMixKnobCount = 1 + oxo::sampler::kFxCount;
    // The lane target code of row knob `knob` (LEVEL 9, SEND A..C 18..20).
    static constexpr int MixKnobTargetCode(int knob) { return knob <= 0 ? 9 : 17 + knob; }
    std::array<std::array<int, kMixKnobCount>, kPadsPerEngine> padMixModulation{};
    int MixModulation(int knob, int pad) const {
        return padMixModulation[(std::size_t)std::clamp(pad, 0, kPadsPerEngine - 1)][(std::size_t)std::clamp(knob, 0, kMixKnobCount - 1)];
    }
    // Pads
    int pressedPad = -1;
    int dropTargetPad = -1;
    int dropTargetTrack = -1; // the track tab a `.oxdtrack` is dragged over
    int dropTargetPattern = -1; // the pattern a `.mid` dragged over the sequencer replaces / a chip drag's target
    int patternDragSource = -1; // the PATTERNS chip being dragged (dimmed)
    int padDragSource = -1;
    bool padDragCopy = false;
    bool padTriggerOnPress = true;
    // PAD PLAY MODE (oxo::drums::PadPlayMode, the pads bar's keyboard chip):
    // 0 OFF, 1 CHROMATIC. Session state, pushed by the editor's poll.
    int padPlayMode = 0;
    // Slices of the selected pad's single-cycle grid (0 = Division OFF): the
    // POSITION lane's range.
    int selectedPadWaveCount = 0;

    bool IsSounding(int slot) const { return slot >= 0 && slot < 64 && ((activityWord >> slot) & 1u) != 0; }
    bool IsSoundingPad(int pad) const { return IsSounding(Summary::Slot(summary.selectedEngine, pad)); }
    bool IsSoundingEngine(int engine) const {
        for (int pad = 0; pad < kPadsPerEngine; ++pad) if (IsSounding(Summary::Slot(engine, pad))) return true;
        return false;
    }
    // The longest last step of any lane of any pad (the ruler's "fit all").
    int LongestLastStep() const {
        int longest = 1;
        for (const PadLanes &lanes : pattern.pads) {
            for (int kind = 0; kind < kLaneCount; ++kind) longest = std::max(longest, lanes[kind].lastStep);
        }
        return longest;
    }
    // The step a lane is on now (0-based inside its own `lastStep` window),
    // -1 when stopped.
    int PlayheadStep(int pad, int lane) const {
        if (!hasPlayhead || pad < 0 || pad >= (int)pattern.pads.size()) return -1;
        return DirectedLaneIndex(playheadGlobalStep, pattern.pads[(std::size_t)pad][lane].lastStep, pattern.direction, pad);
    }
    // The counter over the pad names: the 4/4 BAR the sequencer is in (from
    // its anchor, at the pattern's resolution), "3/4", "–/8" when stopped.
    // Mac `DrumsStore.barCounterLabel`.
    std::string BarCounterLabel() const {
        const std::string bar = hasPlayhead
            ? std::to_string((int)detail::Modulo(BarIndex(playheadGlobalStep, pattern.resolution),
                                                 barCounterCycle) + 1)
            : "\xE2\x80\x93"; // en dash
        return bar + "/" + std::to_string(barCounterCycle);
    }
    bool Gate(int pad, int step) const { return pattern.pads[(std::size_t)pad][kLaneGate].steps[(std::size_t)step] != 0; }
    bool PatternHasEvents(int engine, int index) const {
        if (engine == summary.selectedEngine && index == pattern.index) {
            for (const PadLanes &lanes : pattern.pads) {
                const auto &gate = lanes[kLaneGate].steps;
                if (std::any_of(gate.begin(), gate.end(), [](int v) { return v != 0; })) return true;
            }
            return false;
        }
        return (summary.engines[(std::size_t)std::clamp(engine, 0, kEngineCount - 1)].patternEventsMask & (1 << index)) != 0;
    }
    bool PatternHasEvents(int index) const { return PatternHasEvents(summary.selectedEngine, index); }
    bool SceneHasEvents(int scene) const {
        const SceneInfo &info = summary.scenes[(std::size_t)std::clamp(scene, 0, kSceneCount - 1)];
        for (int e = 0; e < kEngineCount; ++e) if (PatternHasEvents(e, info.patterns[(std::size_t)e])) return true;
        return false;
    }
    int PendingPattern() const { return summary.CurrentEngine().pendingPattern; }
};

} // namespace drumsmodel
} // namespace vst3
} // namespace oxo
