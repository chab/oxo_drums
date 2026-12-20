#pragma once

// DocumentHost: the plugin's DOCUMENT OF RECORD (DrumsCore/DrumsDocument.hpp
// PresetDoc) and its two faces:
//
//  1. Document -> kernel (ApplyToKernel): pad audio into the sample mailboxes,
//     the 64-pad config buffer, one pattern snapshot per engine, the
//     sequencer flag. Used by the headless host restore (setState), by a
//     Presets load and by every later editor.
//  2. TRANSITIONAL (roadmap step 6b-6d): the copied Oxo Simple panel still
//     speaks Simple's 1-slot SamplePreset JSON + 80-int config buffer. The
//     host translates: `SimplePresetJSON()` shows the SELECTED pad as a
//     Simple preset, `MergeSimplePreset` takes the panel's edits back into
//     that pad (the pad's KEY / channel / choke group are the document's,
//     the panel never sees them), `PatchSelectedPadConfig` turns the panel's
//     live buffer into the full one. Dies with the Drums store.
//  3. HISTORY (undo / redo) of the DOCUMENT-level edits: every sequencer
//     edit (PatternEdit), kit / pad file loads, pad clears and sample loads.
//     Targeted entries (the patterns an edit touched + the engine's
//     sequencer fields, or one kit / one pad), never a whole-preset copy:
//     a preset's audio can weigh tens of MB. Time-coalesced (a drag = one
//     step), depth 50, audio byte budget. The Simple panel's per-knob edits
//     of the selected pad keep Simple's own stack; the Swift side merges
//     both timelines by ORDER (DrumsStore markers, Sample's model). A
//     preset load clears this history.
//
// Not thread-safe by itself beyond `mutex_`: every method locks. Callers are
// the plugin's main thread and the host's getState / setState thread; the
// kernel calls inside are its main-thread mailboxes.

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../../DrumsCore/DrumsAutoParams.hpp"
#include "../../DrumsCore/DrumsDocument.hpp"
#include "../../DrumsCore/MidiExport.hpp"
#include "../../DrumsCore/MidiMapDocument.hpp"
#include "../../EngineCore/SampleWaveCodec.hpp"
#include "OxoDrumsAudioUnitDSPKernel.hpp"
#include "OxoDrumsPatternCommand.h"

namespace oxo {
namespace drums {

// What the track menu's Initialize entries reset (DocumentHost::
// InitializeEngine; the `initializeEngine` hook's `scope`, Swift
// `DrumsEngineInitScope` mirrors it).
enum EngineInitScope : int {
    kEngineInitTrack = 0,
    kEngineInitSequencer = 1,
    kEngineInitKit = 2,
};

class DocumentHost {
public:
    struct LoadResult {
        DecodeStatus status = DecodeStatus::kMalformed;
        DocumentKind kind = DocumentKind::kUnknown;
        // Pads whose audio the load replaced (bit = slot index); with
        // `patterns` / `config` these are what ApplyToKernel needs to push.
        oxo::sampler::SlotMask sampleSlotMask;
        bool patterns = false;
    };

    DocumentHost()
        : doc_(MakeDefaultPreset()), dataFolder_(DefaultDataFolder()) {
        // A new instance re-picks the process's `$FACTORY` (an Oxo Factory
        // installed since the host started).
        RepickDefaultFactoryFolder();
        RebuildLiveConfig();
    }

    // ---- sample files (DrumsCore/SampleFiles.hpp) ------------------------------
    // The document REFERENCES its audio. `$LIBRARY` = the DATA folder = the
    // user's content library root (`User/`, `Packs/`): the desktop default
    // is computed here (the Settings' library location, else ~/Music/Oxo
    // Music/Oxo Drums) and re-stated by the editor; the iPad AU hands its
    // app-group container over before anything is restored.
    // `$FACTORY` likewise: the installed library on desktop (the process's
    // current pick, DefaultFactoryFolder), the appex bundle's
    // `Resources/Oxo Factory` handed over on iPad.
    void SetDataFolder(const std::string &folder) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!folder.empty()) dataFolder_ = folder;
    }

    // An explicit factory (iPad bundle, tools) is the only one: no fallback.
    void SetFactoryFolder(const std::string &folder) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!folder.empty()) explicitFactoryFolder_ = folder;
    }

    std::string DataFolder() {
        std::lock_guard<std::mutex> lock(mutex_);
        return dataFolder_;
    }

    // The samples the last Load could not find (file names), for the UI.
    std::vector<std::string> MissingSamples() {
        std::lock_guard<std::mutex> lock(mutex_);
        return lastReport_.missing;
    }

    // ---- document ------------------------------------------------------------

    // A Drums document of any kind: a PRESET replaces the whole document, a
    // KIT the selected engine's kit, a PAD the selected pad. Nothing changes
    // on failure. `kWrongKind` = not a Drums document at all. `presetFolder`
    // = the folder of the FILE the bytes came from (`$PRESET` refs hang from
    // it); empty for the host state / a clipboard. Sample files are read
    // here (ResolveSamples): a missing one leaves its pad silent, never
    // fails the load.
    // `undoable` false = a host session restore: the history is reset instead
    // of gaining a step (a fresh session must not open with one).
    // `padEvents` = Paste pad w/ events: only a PAD document WITH `events`
    // (else kWrongKind, nothing changed), its events written too; any other
    // load ignores a pad's `events`.
    LoadResult Load(const std::uint8_t *bytes, std::size_t length, const std::string &presetFolder = {},
                    bool undoable = true, bool padEvents = false) {
        LoadResult result;
        std::optional<nlohmann::json> parsed =
            ParseDocument(std::string((const char *)bytes, length));
        if (!parsed) return result;
        result.kind = DocumentKindOf(*parsed);
        std::optional<std::vector<PadEventsDoc>> events;
        std::optional<PadSends> sends;
        if (result.kind == DocumentKind::kPad) sends = PadDocumentSends(*parsed);
        if (padEvents) {
            if (result.kind == DocumentKind::kPad) events = PadDocumentEvents(*parsed);
            if (!events) {
                result.status = DecodeStatus::kWrongKind;
                return result;
            }
        }
        std::lock_guard<std::mutex> lock(mutex_);
        const SampleRoots roots = RootsLocked(presetFolder);
        switch (result.kind) {
            case DocumentKind::kPreset: {
                auto preset = std::make_unique<PresetDoc>();
                result.status = DecodePreset(*parsed, *preset);
                if (result.status != DecodeStatus::kSuccess) return result;
                AdoptPresetLocked(std::move(*preset), roots, result, undoable);
                break;
            }
            case DocumentKind::kKit: {
                KitDoc kit;
                result.status = DecodeKit(*parsed, kit);
                if (result.status != DecodeStatus::kSuccess) return result;
                AdoptKitLocked(std::move(kit), roots, result);
                break;
            }
            case DocumentKind::kPad: {
                PadDoc pad;
                result.status = DecodePad(*parsed, pad);
                if (result.status != DecodeStatus::kSuccess) return result;
                AdoptPadLocked(std::move(pad), roots, result, events ? &*events : nullptr, sends ? &*sends : nullptr);
                break;
            }
            case DocumentKind::kEngine: {
                // The track clipboard / a `.oxdtrack`: lands in the SELECTED
                // engine (AdoptEngineLocked's rules).
                const int engine = oxo::sampler::ClampInt(doc_.selectedEngine, 0, kEngineCount - 1);
                EngineDoc pasted;
                result.status = DecodeEngineDocument(*parsed, pasted, engine);
                if (result.status != DecodeStatus::kSuccess) return result;
                AdoptEngineLocked(std::move(pasted), engine, roots, result, TrackSwing(*parsed));
                break;
            }
            default:
                result.status = DecodeStatus::kWrongKind;
                return result;
        }
        RebuildLiveConfig();
        return result;
    }

    // A TRACK into engine `targetEngine` (-1 = the selected one): the bytes
    // are a track document (`.oxdtrack`, the clipboard; `sourceEngine`
    // ignored) or a PRESET whose engine `sourceEngine` is taken (the
    // Browser's "Import into Track N"). `presetFolder` = the folder of the
    // FILE (the source's `$PRESET` refs hang from it). AdoptEngineLocked's
    // rules; one undo step. `kWrongKind` for any other document.
    LoadResult LoadTrack(const std::uint8_t *bytes, std::size_t length, const std::string &presetFolder,
                         int sourceEngine, int targetEngine) {
        LoadResult result;
        std::optional<nlohmann::json> parsed = ParseDocument(std::string((const char *)bytes, length));
        if (!parsed) return result;
        result.kind = DocumentKind::kEngine;
        std::lock_guard<std::mutex> lock(mutex_);
        const int target = oxo::sampler::ClampInt(targetEngine < 0 ? doc_.selectedEngine : targetEngine, 0, kEngineCount - 1);
        EngineDoc engine;
        int swing = -1;
        switch (DocumentKindOf(*parsed)) {
            case DocumentKind::kEngine:
                result.status = DecodeEngineDocument(*parsed, engine, target);
                swing = TrackSwing(*parsed);
                break;
            case DocumentKind::kPreset: {
                if (sourceEngine < 0 || sourceEngine >= kEngineCount) {
                    result.status = DecodeStatus::kMalformed;
                    return result;
                }
                auto preset = std::make_unique<PresetDoc>();
                result.status = DecodePreset(*parsed, *preset);
                if (result.status == DecodeStatus::kSuccess) engine = std::move(preset->engines[(std::size_t)sourceEngine]);
                swing = preset->swingPercent;
                break;
            }
            default:
                result.status = DecodeStatus::kWrongKind;
                break;
        }
        if (result.status != DecodeStatus::kSuccess) return result;
        AdoptEngineLocked(std::move(engine), target, RootsLocked(presetFolder), result, swing);
        RebuildLiveConfig();
        return result;
    }

    // A track DECODED ELSEWHERE (one engine of a Geist preset) into engine
    // `targetEngine` (-1 = the selected one): AdoptEngineLocked's rules.
    // `extraMissing` = sample names the converter could not find / read,
    // reported with the load's own missing files.
    LoadResult LoadEngine(EngineDoc &&engine, int targetEngine, const std::string &presetFolder,
                          const std::vector<std::string> &extraMissing = {}) {
        LoadResult result;
        result.kind = DocumentKind::kEngine;
        result.status = DecodeStatus::kSuccess;
        std::lock_guard<std::mutex> lock(mutex_);
        const int target = oxo::sampler::ClampInt(targetEngine < 0 ? doc_.selectedEngine : targetEngine, 0, kEngineCount - 1);
        AdoptEngineLocked(std::move(engine), target, RootsLocked(presetFolder), result);
        for (const std::string &name : extraMissing) {
            if (std::find(lastReport_.missing.begin(), lastReport_.missing.end(), name) == lastReport_.missing.end()) {
                lastReport_.missing.push_back(name);
            }
        }
        RebuildLiveConfig();
        return result;
    }

    // A document DECODED ELSEWHERE (the Geist importer: its audio is already
    // in memory, so ResolveSamples only checks the refs) — the same rules as
    // Load's three file kinds. `presetFolder` as in Load.
    LoadResult LoadPreset(PresetDoc &&preset, const std::string &presetFolder = {}) {
        LoadResult result;
        result.kind = DocumentKind::kPreset;
        result.status = DecodeStatus::kSuccess;
        std::lock_guard<std::mutex> lock(mutex_);
        AdoptPresetLocked(std::move(preset), RootsLocked(presetFolder), result);
        RebuildLiveConfig();
        return result;
    }

    LoadResult LoadKit(KitDoc &&kit, const std::string &presetFolder = {}) {
        LoadResult result;
        result.kind = DocumentKind::kKit;
        result.status = DecodeStatus::kSuccess;
        std::lock_guard<std::mutex> lock(mutex_);
        AdoptKitLocked(std::move(kit), RootsLocked(presetFolder), result);
        RebuildLiveConfig();
        return result;
    }

    LoadResult LoadPad(PadDoc &&pad, const std::string &presetFolder = {}) {
        LoadResult result;
        result.kind = DocumentKind::kPad;
        result.status = DecodeStatus::kSuccess;
        std::lock_guard<std::mutex> lock(mutex_);
        AdoptPadLocked(std::move(pad), RootsLocked(presetFolder), result);
        RebuildLiveConfig();
        return result;
    }

    // The preset for a FILE (`presetFolder` = where it is written; `$PRESET`
    // refs hang from it) or the HOST STATE (empty folder). A persist point:
    // audio with no file yet is written first (`$LIBRARY/User/Generated/Processed`; with
    // `consolidate`, everything goes into `<presetFolder>/<name>.samples`
    // and the document points at the copies from now on). A blob that
    // could not be written stays embedded, so the document never loses
    // audio.
    std::string EncodePresetJSON(const std::string &presetFolder = {}, bool consolidate = false) {
        std::lock_guard<std::mutex> lock(mutex_);
        PersistSamplesLocked(doc_, presetFolder, consolidate, doc_.name);
        return oxo::drums::EncodePresetJSON(doc_, -1, FileEncodeOptionsLocked(presetFolder));
    }

    // EXPORT (menu Export/Import): a preset as a self-contained FILE for
    // `exportFolder` — every sample copied into `<exportFolder>/<name>.samples`
    // (a consolidated save's layout), the refs pointing there. Works on a
    // COPY: the document keeps its refs. `json` empty = the current preset,
    // else a preset file's bytes (its `$PRESET` refs hang from
    // `sourceFolder`). `name` (non-empty) = the exported preset's name. Empty
    // result = not a preset / malformed.
    std::string ExportPresetJSON(const std::string &json, const std::string &sourceFolder,
                                 const std::string &exportFolder, const std::string &name) {
        if (exportFolder.empty()) return {};
        auto preset = std::make_unique<PresetDoc>(); // heap: a whole preset is big
        std::lock_guard<std::mutex> lock(mutex_);
        if (json.empty()) {
            *preset = doc_;
        } else {
            if (DecodePresetJSON(json, *preset) != DecodeStatus::kSuccess) return {};
            ResolveSamples(*preset, RootsLocked(sourceFolder));
        }
        if (!name.empty()) preset->name = name;
        ConsolidateSamples(*preset, ConsolidatedSamplesFolder(exportFolder, preset->name), RootsLocked(exportFolder));
        return oxo::drums::EncodePresetJSON(*preset, -1, FileEncodeOptionsLocked(exportFolder));
    }

    // Pushes the document into the kernel's mailboxes: the pads in
    // `sampleSlotMask` (audio, or a clear for an empty pad), always the
    // config, the four pattern snapshots + the sequencer flag when
    // `patterns`. Samples BEFORE the config on purpose (mailbox order: the
    // config's trims win over LoadSlotSample's whole-file reset).
    void ApplyToKernel(OxoDrumsAudioUnitDSPKernel &kernel, const oxo::sampler::SlotMask &sampleSlotMask, bool patterns) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (int engine = 0; engine < kEngineCount; ++engine) {
            const EngineDoc &engineDoc = doc_.engines[(std::size_t)engine];
            for (int pad = 0; pad < kPadsPerEngine; ++pad) {
                const int slot = oxo::sampler::SlotIndexFor(engine, pad);
                if (!sampleSlotMask.Test(slot)) continue;
                LoadPadAudio(kernel, slot, engineDoc.kit.pads[(std::size_t)pad].slot);
            }
        }
        kernel.applyConfig(liveConfig_.data(), (int32_t)liveConfig_.size());
        if (patterns) {
            for (int engine = 0; engine < kEngineCount; ++engine) {
                kernel.applyPatternSnapshot(engine, *NewEngineSnapshot(doc_, engine));
                const int effective = pendingPattern_[engine] >= 0 ? pendingPattern_[engine]
                    : ClampPattern(doc_.engines[(std::size_t)engine].currentPattern);
                kernel.setCurrentPattern(engine, effective);
            }
            kernel.setCurrentScene(doc_.selectedScene);
            kernel.setSequencerEnabled(doc_.sequencerOn);
        }
    }

    int SelectedSlotIndex() {
        std::lock_guard<std::mutex> lock(mutex_);
        return SelectedSlot(doc_);
    }

    // ---- pads (the Pads panel / top bar) --------------------------------------
    // Every edit returns the slot mask ApplyToKernel needs (0 = nothing to
    // push); the caller decides what else to refresh (see the VST3 engine's
    // two revision counters).

    // Small JSON the Drums UI keeps as its model: selection, engine names /
    // channels / current patterns, per pad name / has_sample / choke_group /
    // sample_bytes. Cheap (no audio).
    std::string SummaryJSON() {
        std::lock_guard<std::mutex> lock(mutex_);
        nlohmann::json j;
        j["name"] = doc_.name;
        j["sequencer_on"] = doc_.sequencerOn;
        j["selected_engine"] = doc_.selectedEngine;
        j["selected_pad"] = doc_.selectedPad;
        j["master_output_db"] = doc_.masterOutputDb;
        j["swing"] = doc_.swingPercent;
        j["launch_grid"] = doc_.launchGridSixteenths;
        j["scene_launch_grid"] = doc_.sceneLaunchGridSixteenths;
        j["selected_scene"] = doc_.selectedScene;
        j["pending_scene"] = pendingScene_; // -1 = none (a scene launch still waiting on some engine)
        j["swing_offer"] = swingOffer_;     // 0 = none (the TRACK SWING rule, AdoptEngineLocked)
        // The sequencer's view: the UI adopts it only when the generation
        // moved (a whole document arrived); its own moves come back in
        // through SetSequencerView.
        j["sequencer_zoom"] = doc_.sequencerZoom;
        j["sequencer_center"] = doc_.sequencerCenter;
        j["sequencer_view_generation"] = viewGeneration_;
        nlohmann::json scenes = nlohmann::json::array();
        for (const SceneDoc &scene : doc_.scenes) {
            nlohmann::json s;
            s["name"] = scene.name;
            s["patterns"] = scene.patterns;
            scenes.push_back(s);
        }
        j["scenes"] = scenes;
        j["missing_samples"] = lastReport_.missing; // file names the last load could not find
        nlohmann::json engines = nlohmann::json::array();
        for (std::size_t i = 0; i < doc_.engines.size(); ++i) {
            const EngineDoc &engine = doc_.engines[i];
            nlohmann::json e;
            e["name"] = engine.name;
            e["midi_channel"] = engine.midiChannel;
            e["mute"] = engine.mute;
            e["solo"] = engine.solo;
            e["level_db"] = engine.levelDb;
            e["output"] = engine.output;
            e["eq"] = detail::EncodeTrackEq(engine.eq);
            e["current_pattern"] = engine.currentPattern;
            e["pending_pattern"] = pendingPattern_[i]; // -1 = none
            // Bit p = pattern p has a gate on (the PATTERNS row's presence lines).
            int patternEvents = 0;
            for (std::size_t p = 0; p < engine.patterns.size(); ++p) {
                for (const PadLanesDoc &lanes : engine.patterns[p].pads) {
                    const auto &gate = lanes.lanes[kLaneGate].steps;
                    if (std::any_of(gate.begin(), gate.end(), [](int v) { return v != 0; })) {
                        patternEvents |= 1 << p;
                        break;
                    }
                }
            }
            e["pattern_events"] = patternEvents;
            e["kit_name"] = engine.kit.name;
            // The mixer's SEND EFFECTS: per pad [A, B, C] sends, per FX its
            // kFxParamCount params (KitFxConfig order), `eq` = the delay's
            // FEEDBACK EQ (the track `eq`'s object).
            {
                nlohmann::json fx;
                nlohmann::json sends = nlohmann::json::array();
                for (const auto &pad : engine.kit.fx.sends) sends.push_back(nlohmann::json::array({pad[0], pad[1], pad[2]}));
                fx["sends"] = std::move(sends);
                nlohmann::json params = nlohmann::json::array();
                for (const auto &values : engine.kit.fx.params) {
                    params.push_back(std::vector<int>(std::begin(values), std::end(values)));
                }
                fx["params"] = std::move(params);
                fx["eq"] = detail::EncodeTrackEq(engine.kit.fx.delayEq);
                e["fx"] = std::move(fx);
            }
            nlohmann::json pads = nlohmann::json::array();
            for (std::size_t padIndex = 0; padIndex < engine.kit.pads.size(); ++padIndex) {
                const PadDoc &pad = engine.kit.pads[padIndex];
                nlohmann::json p;
                p["name"] = pad.name;
                p["has_sample"] = !pad.slot.sampleData.empty();
                p["sample_bytes"] = pad.slot.sampleData.size();
                // FILES: a layer whose file was not found (the pad shows it),
                // and the visible layer's file for the strip.
                bool missing = false;
                for (const SampleLayerRef &layer : SampleLayerRefs(const_cast<oxo::sampler::SamplePresetSlotDoc &>(pad.slot))) {
                    if (SampleLayerMissing(*layer.data, *layer.path)) missing = true;
                }
                p["missing"] = missing;
                // Layer 0's FILE (absolute, empty = unbacked): the pad menu's
                // "Show in Finder / Explorer".
                p["sample_path"] = pad.slot.sampleData.empty() ? std::string() : pad.slot.samplePath;
                // ROUND-ROBIN: the set's size, the layer the panel shows and
                // the layer names (the panel's layer menu) when there are several.
                const int slot = oxo::sampler::SlotIndexFor((int)i, (int)padIndex);
                const int layerCount = LayerCountOf(pad.slot);
                p["layer_count"] = layerCount;
                p["visible_layer"] = VisibleLayerLocked(slot);
                if (layerCount > 1) {
                    nlohmann::json names = nlohmann::json::array();
                    for (int layer = 0; layer < layerCount; ++layer) {
                        const LayerView view = ViewOf(pad.slot, layer);
                        names.push_back(view.displayFileName->empty() ? *view.sourceFileName : *view.displayFileName);
                    }
                    p["layers"] = std::move(names);
                }
                p["choke_group"] = pad.slot.chokeGroup;
                p["key"] = pad.slot.key;
                p["mute"] = pad.slot.mute;
                p["solo"] = pad.slot.solo;
                // The mixer's strip: LEVEL 0..100, OUTPUT 0 TRACK / 1..7 OUT n.
                p["level"] = pad.slot.outputLevel;
                p["output"] = pad.slot.output;
                pads.push_back(p);
            }
            e["pads"] = pads;
            engines.push_back(e);
        }
        j["engines"] = engines;
        return j.dump();
    }

    // Returns true when the selection actually moved.
    bool SetSelectedPad(int engine, int pad) {
        std::lock_guard<std::mutex> lock(mutex_);
        engine = oxo::sampler::ClampInt(engine, 0, kEngineCount - 1);
        pad = oxo::sampler::ClampInt(pad, 0, kPadsPerEngine - 1);
        if (doc_.selectedEngine == engine && doc_.selectedPad == pad) return false;
        doc_.selectedEngine = engine;
        doc_.selectedPad = pad;
        return true;
    }

    // The sequencer's zoom / pan as the UI shows it (saved with the preset;
    // not an undo step, no revision bump: nothing to re-read).
    void SetSequencerView(double zoom, double center) {
        std::lock_guard<std::mutex> lock(mutex_);
        SanitizeSequencerView(zoom, center);
        doc_.sequencerZoom = zoom;
        doc_.sequencerCenter = center;
    }

    // Empty pad: default slot, default name; its place in the kit (key,
    // channel, choke) is kept.
    oxo::sampler::SlotMask ClearPad(int slot) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (slot < 0 || slot >= kSlotCount) return {};
        PadDoc &pad = PadAt(slot);
        // A MISSING sample (a ref with no file) is something to clear too.
        if (pad.slot.sampleData.empty() && pad.slot.samplePath.empty()
            && pad.name == MakeDefaultPad(oxo::sampler::SlotPad(slot)).name) return {};
        PushHistoryLocked(CapturePadLocked(slot), -1);
        ClearPadSlotLocked(slot);
        RebuildLiveConfig();
        return oxo::sampler::SlotMask::Of(slot);
    }

    oxo::sampler::SlotMask ClearPads(int engine, std::uint16_t padMask) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (engine < 0 || engine >= kEngineCount || padMask == 0) return {};
        std::vector<int> slots;
        for (int pad = 0; pad < kPadsPerEngine; ++pad) {
            if (((padMask >> pad) & 1u) == 0) continue;
            const int slot = oxo::sampler::SlotIndexFor(engine, pad);
            const PadDoc &doc = PadAt(slot);
            if (doc.slot.sampleData.empty() && doc.slot.samplePath.empty()
                && doc.name == MakeDefaultPad(pad).name) continue;
            slots.push_back(slot);
        }
        if (slots.empty()) return {};
        HistoryEntry entry = CaptureSequencerLocked(engine);
        for (int slot : slots) entry.pads.emplace_back(slot, PadAt(slot));
        PushHistoryLocked(std::move(entry), -1);
        oxo::sampler::SlotMask mask;
        for (int slot : slots) {
            ClearPadSlotLocked(slot);
            mask |= oxo::sampler::SlotMask::Of(slot);
        }
        RebuildLiveConfig();
        return mask;
    }

    // A WAV blob (any RIFF the codec reads, embedded AS IS) becomes the pad's
    // audio, `SampleSlot.replaceAudio`'s rules: sample-count offsets + GAIN
    // reset, START / END / LOOP permille kept, the trim = the whole file or,
    // under a single-cycle option, the same POSITION (permille of the wave
    // range) / the lock from 0 (`PlaceTrimOnNewAudio`; OFF when the file
    // holds none). `name` = the
    // pad's new name (file stem) and display name; empty = keep the pad name.
    // ROUND-ROBIN: loading one sample always clears any existing layers so
    // the pad becomes a single-sample pad again (visible layer 0).
    // FILES: `path` = the file the blob IS (the layer references it, see
    // LoadPadSampleFile); empty = a blob with no file (a converted mp3, a
    // clipboard), written to `$LIBRARY/User/Generated/Imported` right away.
    oxo::sampler::SlotMask LoadPadSample(int slot, const std::uint8_t *wav, std::size_t length, const std::string &name,
                                         const std::string &path = {}) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (slot < 0 || slot >= kSlotCount || wav == nullptr || length == 0) return {};
        const std::optional<oxo::sampler::DecodedWaveSample> decoded =
            oxo::sampler::SampleWaveCodec::Decode(wav, length);
        if (!decoded || decoded->samples.empty()) return {};
        PushHistoryLocked(CapturePadLocked(slot), kLayerEditCoalesceBase + slot);
        PadDoc &pad = PadAt(slot);
        oxo::sampler::SamplePresetSlotDoc &s = pad.slot;
        std::vector<std::uint8_t> data(wav, wav + length);
        const std::string hash = Blake2b128Hex(data);
        bool materializeToImported = false;
        const std::string file = ImportedPathLocked(data, path, name.empty() ? pad.name : name, materializeToImported);
        s.sampleLayers.clear();
        visibleLayer_[(std::size_t)slot] = 0;
        s.sampleData = std::move(data);
        s.sampleID = NextSampleID(slot);
        s.samplePath = file;
        s.sampleHash = hash;
        s.materializeToImported = materializeToImported;
        s.sourceFolderID.clear();
        s.sourceFileName = name;
        s.displayFileName = name;
        if (!name.empty()) pad.name = name;
        oxo::sampler::PlaceTrimOnNewAudio(s, decoded->FrameCount());
        s.sampleStartOffsetSmpl = 0;
        s.sampleEndOffsetSmpl = 0;
        s.sampleLoopOffsetSmpl = 0;
        s.sampleGainDb = 0;
        RebuildLiveConfig();
        return oxo::sampler::SlotMask::Of(slot);
    }

    // A file dropped on a pad: read HERE (ReadSampleFile: WAV as is, AIFF
    // converted) so the layer can reference it in place. Empty mask = not a
    // file this document can reference (the caller converts it into a blob
    // and calls LoadPadSample / AddPadSampleLayer without a path).
    oxo::sampler::SlotMask LoadPadSampleFile(int slot, const std::string &path) {
        const std::optional<SampleFileAudio> audio = ReadSampleFile(path);
        if (!audio) return {};
        return LoadPadSample(slot, audio->wav.data(), audio->wav.size(), PathStem(path), path);
    }

    oxo::sampler::SlotMask AddPadSampleLayerFile(int slot, const std::string &path) {
        const std::optional<SampleFileAudio> audio = ReadSampleFile(path);
        if (!audio) return {};
        return AddPadSampleLayer(slot, audio->wav.data(), audio->wav.size(), PathStem(path), path);
    }

    // ---- ROUND-ROBIN layers (see SamplePresetSlotDoc::sampleLayers) ----
    // Layer 0 = the pad's sample, layers 1.. = `sampleLayers`. The VISIBLE
    // layer (session state, per pad) is the one the panel shows / "-"
    // removes; picking one also makes it the pad's next trigger (the caller
    // tells the kernel).

    int PadLayerCount(int slot) {
        std::lock_guard<std::mutex> lock(mutex_);
        return slot < 0 || slot >= kSlotCount ? 0 : LayerCountOf(PadAt(slot).slot);
    }

    int VisibleLayer(int slot) {
        std::lock_guard<std::mutex> lock(mutex_);
        return slot < 0 || slot >= kSlotCount ? 0 : VisibleLayerLocked(slot);
    }

    // Returns true when the visible layer actually changed.
    bool SetVisibleLayer(int slot, int layer) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (slot < 0 || slot >= kSlotCount) return false;
        const int clamped = oxo::sampler::ClampInt(layer, 0, std::max(LayerCountOf(PadAt(slot).slot) - 1, 0));
        if (clamped == VisibleLayerLocked(slot)) return false;
        visibleLayer_[(std::size_t)slot] = clamped;
        return true;
    }

    // Appends a layer (multi-file drop); an EMPTY pad takes it as its sample
    // instead. Full set (kMaxSampleLayers) = nothing happens. The new layer
    // becomes the visible one.
    oxo::sampler::SlotMask AddPadSampleLayer(int slot, const std::uint8_t *wav, std::size_t length, const std::string &name,
                                             const std::string &path = {}) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (slot < 0 || slot >= kSlotCount || wav == nullptr || length == 0) return {};
            PadDoc &pad = PadAt(slot);
            oxo::sampler::SamplePresetSlotDoc &s = pad.slot;
            const int count = LayerCountOf(s);
            if (count >= oxo::sampler::kMaxSampleLayers) return {};
            if (count > 0) {
                if (!oxo::sampler::SampleWaveCodec::Decode(wav, length)) return {};
                PushHistoryLocked(CapturePadLocked(slot), kLayerEditCoalesceBase + slot);
                oxo::sampler::SampleLayerDoc layer;
                layer.sampleData.assign(wav, wav + length);
                layer.sampleID = NextSampleID(slot);
                layer.sampleHash = Blake2b128Hex(layer.sampleData);
                layer.samplePath = ImportedPathLocked(layer.sampleData, path, name.empty() ? pad.name : name,
                                                      layer.materializeToImported);
                layer.sourceFileName = name;
                layer.displayFileName = name;
                s.sampleLayers.push_back(std::move(layer));
                visibleLayer_[(std::size_t)slot] = count;
                return oxo::sampler::SlotMask::Of(slot);
            }
        }
        return LoadPadSample(slot, wav, length, name, path);
    }

    // Removes layer `layer` (-1 = the visible one). Removing layer 0
    // promotes layer 1 (its audio and names become the pad's; the trim
    // stays). The last layer of a pad is not removable here (that is a pad
    // clear). The visible layer moves to the one now at that index.
    oxo::sampler::SlotMask RemovePadSampleLayer(int slot, int layer) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (slot < 0 || slot >= kSlotCount) return {};
        oxo::sampler::SamplePresetSlotDoc &s = PadAt(slot).slot;
        const int count = LayerCountOf(s);
        if (layer < 0) layer = VisibleLayerLocked(slot);
        if (count < 2 || layer >= count) return {};
        PushHistoryLocked(CapturePadLocked(slot), -1);
        if (layer == 0) {
            oxo::sampler::SampleLayerDoc first = std::move(s.sampleLayers.front());
            s.sampleLayers.erase(s.sampleLayers.begin());
            s.sampleData = std::move(first.sampleData);
            s.sampleID = std::move(first.sampleID);
            s.sourceFileName = std::move(first.sourceFileName);
            s.displayFileName = std::move(first.displayFileName);
            s.samplePath = std::move(first.samplePath);
            s.sampleHash = std::move(first.sampleHash);
            s.materializeToImported = first.materializeToImported;
            s.sourceFolderID.clear();
        } else {
            s.sampleLayers.erase(s.sampleLayers.begin() + (layer - 1));
        }
        visibleLayer_[(std::size_t)slot] = std::min(layer, count - 2);
        RebuildLiveConfig();
        return oxo::sampler::SlotMask::Of(slot);
    }

    // Drops layers 1.. (a multi-file drop rebuilds the set from scratch).
    oxo::sampler::SlotMask ClearPadSampleLayers(int slot) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (slot < 0 || slot >= kSlotCount) return {};
        oxo::sampler::SamplePresetSlotDoc &s = PadAt(slot).slot;
        if (s.sampleLayers.empty()) return {};
        PushHistoryLocked(CapturePadLocked(slot), kLayerEditCoalesceBase + slot);
        s.sampleLayers.clear();
        visibleLayer_[(std::size_t)slot] = 0;
        return oxo::sampler::SlotMask::Of(slot);
    }

    // Pad drag & drop. The SOUND moves (name, slot settings, audio, choke
    // group); a pad's KEY and channel are its place in the kit and stay.
    // Sequences are untouched (they address positions). Cross-engine legal.
    oxo::sampler::SlotMask SwapPads(int a, int b) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (a < 0 || a >= kSlotCount || b < 0 || b >= kSlotCount || a == b) return {};
        PushHistoryLocked(CapturePadsLocked(a, b), -1);
        PadDoc &padA = PadAt(a);
        PadDoc &padB = PadAt(b);
        const int keyA = padA.slot.key, channelA = padA.slot.channel;
        const int keyB = padB.slot.key, channelB = padB.slot.channel;
        std::swap(padA, padB);
        std::swap(visibleLayer_[(std::size_t)a], visibleLayer_[(std::size_t)b]);
        padA.slot.key = keyA; padA.slot.channel = channelA;
        padB.slot.key = keyB; padB.slot.channel = channelB;
        RebuildLiveConfig();
        return oxo::sampler::SlotMask::Of(a) | oxo::sampler::SlotMask::Of(b);
    }

    oxo::sampler::SlotMask CopyPad(int from, int to) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (from < 0 || from >= kSlotCount || to < 0 || to >= kSlotCount || from == to) return {};
        PushHistoryLocked(CapturePadLocked(to), -1);
        PadDoc copy = PadAt(from);
        copy.slot.key = PadAt(to).slot.key;
        copy.slot.channel = PadAt(to).slot.channel;
        PadAt(to) = std::move(copy);
        std::copy_n(PadSendsAt(from), oxo::sampler::kFxCount, PadSendsAt(to));
        visibleLayer_[(std::size_t)to] = 0;
        RebuildLiveConfig();
        return oxo::sampler::SlotMask::Of(to);
    }

    // Menu INITIALIZE: the document of a fresh instance. Undoable (a whole
    // preset step), like a preset load.
    void Initialize() {
        std::lock_guard<std::mutex> lock(mutex_);
        PushHistoryLocked(CapturePresetLocked(), -1);
        ClearPendingLocked();
        swingOffer_ = 0;
        lastReport_ = {};
        auto next = std::make_unique<PresetDoc>(MakeDefaultPreset());
        KeepLaunchGrids(*next);
        doc_ = std::move(*next);
        ++viewGeneration_;
        visibleLayer_.fill(0);
        RebuildLiveConfig();
    }

    // The two LAUNCH GRIDS are USER PREFERENCES (the UI stores them, pushes
    // them at attach): a document replacing the current one keeps ours.
    void KeepLaunchGrids(PresetDoc &next) const {
        next.launchGridSixteenths = doc_.launchGridSixteenths;
        next.sceneLaunchGridSixteenths = doc_.sceneLaunchGridSixteenths;
    }

    // True when nothing but the selection differs from a fresh instance
    // (Initialize needs no confirmation then).
    bool IsDefault() {
        std::lock_guard<std::mutex> lock(mutex_);
        auto probe = std::make_unique<PresetDoc>(doc_);
        auto fresh = std::make_unique<PresetDoc>(MakeDefaultPreset());
        probe->selectedEngine = fresh->selectedEngine;
        probe->selectedPad = fresh->selectedPad;
        probe->launchGridSixteenths = fresh->launchGridSixteenths;
        probe->sceneLaunchGridSixteenths = fresh->sceneLaunchGridSixteenths;
        probe->sequencerZoom = fresh->sequencerZoom;
        probe->sequencerCenter = fresh->sequencerCenter;
        return EncodePreset(*probe) == EncodePreset(*fresh);
    }

    bool SetPadChokeGroup(int slot, int group) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (slot < 0 || slot >= kSlotCount) return false;
        PadAt(slot).slot.chokeGroup = oxo::sampler::ClampInt(group, 0, oxo::sampler::kChokeGroupCount);
        RebuildLiveConfig();
        return true;
    }

    bool RenamePad(int slot, const std::string &name) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (slot < 0 || slot >= kSlotCount) return false;
        PadAt(slot).name = name;
        return true;
    }

    bool RenameEngine(int engine, const std::string &name) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (engine < 0 || engine >= kEngineCount) return false;
        doc_.engines[(std::size_t)engine].name = name;
        return true;
    }

    // The kit name over the pads (click = rename); not undoable, like a track's.
    bool RenameKit(int engine, const std::string &name) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (engine < 0 || engine >= kEngineCount) return false;
        doc_.engines[(std::size_t)engine].kit.name = name;
        return true;
    }

    // Engine menu / top menu INITIALIZE ENGINE, undoable as ONE step (a
    // whole-engine capture), `scope` (EngineInitScope):
    // - kEngineInitTrack: the engine of a fresh instance (MIDI channel included);
    // - kEngineInitSequencer: its 16 patterns + current pattern only;
    // - kEngineInitKit: its kit only (16 empty pads, "New Kit").
    bool InitializeEngine(int engine, int scope) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (engine < 0 || engine >= kEngineCount) return false;
        PushHistoryLocked(CaptureEngineLocked(engine), -1);
        EngineDoc &target = doc_.engines[(std::size_t)engine];
        EngineDoc fresh = MakeDefaultEngine(engine);
        if (scope != kEngineInitKit) DropPendingLocked(engine);
        if (scope == kEngineInitSequencer) {
            target.patterns = std::move(fresh.patterns);
            target.currentPattern = fresh.currentPattern;
        } else {
            if (scope == kEngineInitKit) target.kit = std::move(fresh.kit);
            else target = std::move(fresh);
            for (int pad = 0; pad < kPadsPerEngine; ++pad) {
                visibleLayer_[(std::size_t)oxo::sampler::SlotIndexFor(engine, pad)] = 0;
            }
        }
        RebuildLiveConfig();
        return true;
    }

    // The TRACK clipboard (empty `presetFolder`: refs AND audio, a paste
    // elsewhere has the bytes even when the file is not there), or a TRACK
    // FILE (`.oxdtrack`, `presetFolder` = its folder): the kit file's persist
    // rules, `name` = the name typed in the save dialog, which becomes the
    // track's. `withSwing` false = the swing is unknown (a Geist export):
    // no key, its load leaves the swing alone.
    std::string EncodeEngineJSON(int engine, const std::string &presetFolder = {}, bool consolidate = false,
                                 const std::string &name = {}, bool withSwing = true) {
        std::lock_guard<std::mutex> lock(mutex_);
        EngineDoc &doc = doc_.engines[(std::size_t)oxo::sampler::ClampInt(engine, 0, kEngineCount - 1)];
        const int swing = withSwing ? doc_.swingPercent : -1;
        if (presetFolder.empty()) return EncodeEngineDocument(doc, ClipboardEncodeOptionsLocked(), swing).dump();
        if (!name.empty()) doc.name = name;
        PersistSamplesLocked(doc, presetFolder, consolidate, doc.name);
        return EncodeEngineDocument(doc, FileEncodeOptionsLocked(presetFolder), swing).dump();
    }

    // The pad CLIPBOARD (empty `presetFolder`), or a PAD FILE (`.oxdpad`,
    // `presetFolder` = its folder): the kit file's persist rules, `name` =
    // the name typed in the save dialog, which becomes the pad's.
    std::string EncodePadJSON(int slot, const std::string &presetFolder = {}, bool consolidate = false,
                              const std::string &name = {}) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (slot < 0 || slot >= kSlotCount) return {};
        PadDoc &pad = PadAt(slot);
        if (presetFolder.empty()) {
            nlohmann::json j = EncodePad(pad, ClipboardEncodeOptionsLocked());
            AddPadSends(j, PadSendsAt(slot));
            return j.dump();
        }
        if (!name.empty()) pad.name = name;
        PersistSamplesLocked(pad, presetFolder, consolidate, pad.name);
        return EncodePad(pad, FileEncodeOptionsLocked(presetFolder)).dump();
    }

    // A KIT FILE (`presetFolder` = where it is written, `consolidate` =
    // copy its samples into `<kit name>.samples` beside it), same persist
    // rules as EncodePresetJSON. An empty folder = the clipboard.
    // `name` (a file save) = the name typed in the save dialog: it becomes
    // the kit's.
    std::string EncodeKitJSON(int engine, const std::string &presetFolder = {}, bool consolidate = false,
                              const std::string &name = {}) {
        std::lock_guard<std::mutex> lock(mutex_);
        KitDoc &kit = doc_.engines[(std::size_t)oxo::sampler::ClampInt(engine, 0, kEngineCount - 1)].kit;
        if (presetFolder.empty()) return EncodeKit(kit, ClipboardEncodeOptionsLocked()).dump();
        if (!name.empty()) kit.name = name;
        PersistSamplesLocked(kit, presetFolder, consolidate, kit.name);
        return EncodeKit(kit, FileEncodeOptionsLocked(presetFolder)).dump();
    }

    // ---- patterns (the Sequencer panel) ------------------------------------
    // Edits return true when something changed; the caller pushes the
    // engine's snapshot (`EngineSnapshot`) when the edited pattern is the
    // one playing. Indices are clamped, values clamped to the lane's range.

    // The engine's CURRENT pattern as the codec's pattern object (+ "index").
    std::string PatternJSON(int engine) {
        std::lock_guard<std::mutex> lock(mutex_);
        const EngineDoc &engineDoc = doc_.engines[(std::size_t)ClampEngine(engine)];
        const int index = ClampPattern(engineDoc.currentPattern);
        nlohmann::json j = detail::EncodePattern(engineDoc.patterns[(std::size_t)index]);
        j["index"] = index;
        return j.dump();
    }

    // Heap snapshots (NewEngineSnapshot): callers pass `*EngineSnapshot(i)`.
    std::unique_ptr<oxo::engine::ConfigSnapshot> EngineSnapshot(int engine) {
        std::lock_guard<std::mutex> lock(mutex_);
        return NewEngineSnapshot(doc_, ClampEngine(engine));
    }

    double LaunchGrid() {
        std::lock_guard<std::mutex> lock(mutex_);
        return LaunchGridBeats(doc_);
    }

    int CurrentPattern(int engine) {
        std::lock_guard<std::mutex> lock(mutex_);
        return ClampPattern(doc_.engines[(std::size_t)ClampEngine(engine)].currentPattern);
    }

    bool SetStep(int engine, int pattern, int pad, int lane, int step, int value) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (lane < 0 || lane >= kLaneKindCount || step < 0 || step >= kStepCount) return false;
        LaneDoc &laneDoc = Lanes(engine, pattern, pad).lanes[(std::size_t)lane];
        const LaneRange range = LaneRangeFor(lane);
        value = oxo::sampler::ClampInt(value, range.min, range.max);
        if (laneDoc.steps[(std::size_t)step] == value) return false;
        laneDoc.steps[(std::size_t)step] = value;
        return true;
    }

    // A GATE note of `length` steps at `step` (NOTE LENGTH), the row's
    // overlap rule applied: the length clamps to the row's last step, an
    // earlier note covering `step` now ends there, the note starts it covers
    // go (their other lanes stay, like the eraser).
    bool SetNote(int engine, int pattern, int pad, int step, int length) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (step < 0 || step >= kStepCount) return false;
        LaneDoc &gate = Lanes(engine, pattern, pad).lanes[kLaneGate];
        const int lastStep = oxo::sampler::ClampInt(gate.lastStep, 1, kStepCount);
        length = oxo::sampler::ClampInt(length, 1, std::max(lastStep - step, 1));
        bool changed = false;
        auto write = [&](int s, int value) {
            if (gate.steps[(std::size_t)s] == value) return;
            gate.steps[(std::size_t)s] = value;
            changed = true;
        };
        for (int s = step - 1; s >= 0; --s) {
            const int previous = gate.steps[(std::size_t)s];
            if (previous <= 0) continue;
            if (s + previous > step) write(s, step - s);
            break;
        }
        for (int s = step + 1; s < std::min(step + length, kStepCount); ++s) write(s, 0);
        write(step, length);
        return changed;
    }

    // A PAD PLAY MODE take's played value at its GATE cell (PITCH + OCTAVE,
    // see oxo::drums::RecordPlayedNote).
    bool RecordPlayedNote(int engine, int pattern, int pad, int step, int mode, int value) {
        std::lock_guard<std::mutex> lock(mutex_);
        return oxo::drums::RecordPlayedNote(Lanes(engine, pattern, pad), step, mode, value);
    }

    // Every step of the lane back to its default value (its last step stays).
    bool ResetLane(int engine, int pattern, int pad, int lane) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (lane < 0 || lane >= kLaneKindCount) return false;
        LaneDoc &laneDoc = Lanes(engine, pattern, pad).lanes[(std::size_t)lane];
        const int value = LaneRangeFor(lane).defaultValue;
        bool changed = false;
        for (int &step : laneDoc.steps) {
            if (step != value) { step = value; changed = true; }
        }
        return changed;
    }

    // The lane's SMOOTH knob (0..100); false on a non-smoothable lane.
    bool SetLaneSmooth(int engine, int pattern, int pad, int lane, int smooth) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!LaneIsSmoothable(lane)) return false;
        LaneDoc &laneDoc = Lanes(engine, pattern, pad).lanes[(std::size_t)lane];
        smooth = oxo::sampler::ClampInt(smooth, 0, 100);
        if (laneDoc.smooth == smooth) return false;
        laneDoc.smooth = smooth;
        return true;
    }

    // One CHORD MEMORY slot (0..2) of the pad in `pattern`: -12..12 semitones, 0 = unused.
    bool SetPadChord(int engine, int pattern, int pad, int slot, int offset) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (slot < 0 || slot >= kPadChordSlotCount) return false;
        int &target = Lanes(engine, pattern, pad).chord[(std::size_t)slot];
        offset = oxo::sampler::ClampInt(offset, -kPadChordMaxOffset, kPadChordMaxOffset);
        if (target == offset) return false;
        target = offset;
        return true;
    }

    // `lane` < 0 = every lane of the pad ("Last P").
    bool SetLaneLastStep(int engine, int pattern, int pad, int lane, int lastStep) {
        std::lock_guard<std::mutex> lock(mutex_);
        lastStep = oxo::sampler::ClampInt(lastStep, 1, kStepCount);
        PadLanesDoc &lanes = Lanes(engine, pattern, pad);
        bool changed = false;
        for (int kind = 0; kind < kLaneKindCount; ++kind) {
            if (lane >= 0 && kind != lane) continue;
            LaneDoc &laneDoc = lanes.lanes[(std::size_t)kind];
            if (laneDoc.lastStep != lastStep) { laneDoc.lastStep = lastStep; changed = true; }
        }
        return changed;
    }

    // Every lane of every pad ("pattern length").
    bool SetPatternLastStep(int engine, int pattern, int lastStep) {
        bool changed = false;
        for (int pad = 0; pad < kPadsPerEngine; ++pad) changed |= SetLaneLastStep(engine, pattern, pad, -1, lastStep);
        return changed;
    }

    bool SetPatternResolution(int engine, int pattern, int resolution) {
        std::lock_guard<std::mutex> lock(mutex_);
        PatternDoc &doc = Pattern(engine, pattern);
        if (resolution < 1) resolution = 16;
        if (doc.resolution == resolution) return false;
        doc.resolution = resolution;
        return true;
    }

    bool SetPatternDirection(int engine, int pattern, int direction) {
        std::lock_guard<std::mutex> lock(mutex_);
        PatternDoc &doc = Pattern(engine, pattern);
        direction = oxo::engine::ClampPatternDirection(direction);
        if (doc.direction == direction) return false;
        doc.direction = direction;
        return true;
    }

    // The engine's playing pattern (the UI's too). True when it moved.
    // PATTERN SWITCH = a PENDING selection (Oxo Steps' model): the document's
    // `current_pattern` only moves when the ENGINE switches — at the launch
    // boundary, or at once with the transport stopped. `SelectPattern`
    // records the target and the launch counters at arm time; the caller
    // arms the kernel (`PatternSnapshot(engine, pattern)`); `ResolvePending`
    // (called from the editor's poll and before every document read) commits
    // it once the sequencer reports the launch APPLIED, drops it once
    // CANCELLED (a stop). Returns true when something visible changed.
    // A pattern picked BY HAND is also stored into the selected scene (a
    // scene = the pattern every engine plays), Sample's auto-store rule.
    bool SelectPattern(int engine, int pattern, std::uint32_t launchesApplied, std::uint32_t launchesCancelled) {
        std::lock_guard<std::mutex> lock(mutex_);
        const int e = ClampEngine(engine);
        pattern = ClampPattern(pattern);
        int &stored = doc_.scenes[(std::size_t)doc_.selectedScene].patterns[(std::size_t)e];
        const bool sceneChanged = stored != pattern;
        stored = pattern;
        return ArmPatternLocked(e, pattern, doc_.launchGridSixteenths, launchesApplied, launchesCancelled) || sceneChanged;
    }

    // ---- SCENES (the scene bar) ------------------------------------------------
    // Selecting a scene arms EVERY engine whose current pattern differs, on
    // the SCENE launch grid (the caller arms the kernel per engine: see
    // `PendingPattern` / `PendingLaunchGrid`; an engine already on the
    // scene's pattern drops any pending switch it had). `pendingScene_`
    // shows the launch fill until the last engine has switched.
    // `launchesApplied` / `launchesCancelled` = the kernel counters per engine.
    // Returns true when something visible changed.
    bool SelectScene(int scene, const std::uint32_t *launchesApplied, const std::uint32_t *launchesCancelled) {
        std::lock_guard<std::mutex> lock(mutex_);
        return SelectSceneLocked(scene, launchesApplied, launchesCancelled);
    }

    int SelectedScene() {
        std::lock_guard<std::mutex> lock(mutex_);
        return doc_.selectedScene;
    }

    int PendingScene() {
        std::lock_guard<std::mutex> lock(mutex_);
        return pendingScene_;
    }

    // Scene bar Copy: the selected scene (patterns AND name) over `to`; the
    // caller then selects `to`. Swap: the two scenes trade places.
    bool CopyScene(int from, int to) {
        std::lock_guard<std::mutex> lock(mutex_);
        from = ClampScene(from);
        to = ClampScene(to);
        if (from == to) return false;
        doc_.scenes[(std::size_t)to] = doc_.scenes[(std::size_t)from];
        return true;
    }

    bool SwapScene(int a, int b) {
        std::lock_guard<std::mutex> lock(mutex_);
        a = ClampScene(a);
        b = ClampScene(b);
        if (a == b) return false;
        std::swap(doc_.scenes[(std::size_t)a], doc_.scenes[(std::size_t)b]);
        return true;
    }

    // The scene dialog's "set this scene's patterns to": every engine of
    // `scene` on `pattern`. The SELECTED scene re-arms (the caller passes
    // the counters, as for SelectScene; nullptr = do not arm).
    bool SetScenePatterns(int scene, int pattern, const std::uint32_t *launchesApplied,
                          const std::uint32_t *launchesCancelled) {
        std::lock_guard<std::mutex> lock(mutex_);
        scene = ClampScene(scene);
        pattern = ClampPattern(pattern);
        bool changed = false;
        for (int &p : doc_.scenes[(std::size_t)scene].patterns) {
            changed = changed || p != pattern;
            p = pattern;
        }
        if (scene == doc_.selectedScene && launchesApplied != nullptr && launchesCancelled != nullptr) {
            changed = SelectSceneLocked(scene, launchesApplied, launchesCancelled) || changed;
        }
        return changed;
    }

    bool RenameScene(int scene, const std::string &name) {
        std::lock_guard<std::mutex> lock(mutex_);
        SceneDoc &doc = doc_.scenes[(std::size_t)ClampScene(scene)];
        if (doc.name == name) return false;
        doc.name = name;
        return true;
    }

    bool SetSceneLaunchGrid(int sixteenths) {
        std::lock_guard<std::mutex> lock(mutex_);
        sixteenths = oxo::sampler::ClampInt(sixteenths, 0, 64);
        if (doc_.sceneLaunchGridSixteenths == sixteenths) return false;
        doc_.sceneLaunchGridSixteenths = sixteenths;
        return true;
    }

    // The grid (beats) an engine's pending switch was armed with — a scene
    // launch uses the scene grid, a pattern click the pattern grid; a re-arm
    // (an edit of the pending pattern) must keep it.
    double PendingLaunchGrid(int engine) {
        std::lock_guard<std::mutex> lock(mutex_);
        return (double)pendingGridSixteenths_[(std::size_t)ClampEngine(engine)] * 0.25;
    }

    // Live step record: the GATE lane cell a global step lands on for `pad`
    // in the engine's CURRENT pattern (its own last step, the pattern's
    // direction — the polymetric mapping the playhead uses).
    int GateLaneStep(int engine, int pad, long long globalStep) {
        std::lock_guard<std::mutex> lock(mutex_);
        const int e = ClampEngine(engine);
        const PatternDoc &pattern = Pattern(e, doc_.engines[(std::size_t)e].currentPattern);
        const PadLanesDoc &lanes = pattern.pads[(std::size_t)oxo::sampler::ClampInt(pad, 0, kPadsPerEngine - 1)];
        return oxo::engine::DirectedLaneIndex(globalStep, lanes.lanes[kLaneGate].lastStep, pattern.direction, pad);
    }

    int PendingPattern(int engine) {
        std::lock_guard<std::mutex> lock(mutex_);
        return pendingPattern_[(std::size_t)ClampEngine(engine)];
    }

    // Returns true when the engine's pending selection was committed or
    // dropped (the document changed: bump the revision).
    bool ResolvePending(int engine, std::uint32_t launchesApplied, std::uint32_t launchesCancelled) {
        std::lock_guard<std::mutex> lock(mutex_);
        const std::size_t e = (std::size_t)ClampEngine(engine);
        if (pendingPattern_[e] < 0) return false;
        if (launchesApplied != launchBaseApplied_[e]) {
            doc_.engines[e].currentPattern = pendingPattern_[e];
        } else if (launchesCancelled == launchBaseCancelled_[e]) {
            return false;
        }
        DropPendingLocked((int)e); // the scene launch is over once no engine waits any more
        return true;
    }

    void ClearPendingPatterns() {
        std::lock_guard<std::mutex> lock(mutex_);
        ClearPendingLocked();
    }

    std::unique_ptr<oxo::engine::ConfigSnapshot> PatternSnapshot(int engine, int pattern) {
        std::lock_guard<std::mutex> lock(mutex_);
        return NewPatternSnapshot(Pattern(engine, pattern), doc_.swingPercent);
    }

    bool CopyPattern(int engine, int from, int to) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (ClampPattern(from) == ClampPattern(to)) return false;
        PatternDoc copy = Pattern(engine, from);
        copy.name = Pattern(engine, to).name;
        Pattern(engine, to) = std::move(copy);
        return true;
    }

    // The sequencer CLIPBOARDS: a pattern / one pad's EVENTS in a pattern as
    // their tagged documents (EncodePatternDocument / EncodePadEventsDocument).
    std::string PatternClipboardJSON(int engine, int pattern) {
        std::lock_guard<std::mutex> lock(mutex_);
        return EncodePatternDocument(Pattern(engine, pattern)).dump();
    }

    // Pad `pad`'s events in pattern `pattern` (the one shown) as ONE
    // RELATIVE entry: they paste into the destination's shown pattern.
    std::string PadEventsClipboardJSON(int engine, int pattern, int pad) {
        std::lock_guard<std::mutex> lock(mutex_);
        return EncodePadEventsDocument(ShownPadEventsLocked(engine, pattern, pad)).dump();
    }

    // "Copy pad w/ events": the pad CLIPBOARD + `events` (as above);
    // pasted by Paste pad w/ events only.
    std::string PadWithEventsClipboardJSON(int engine, int pattern, int pad) {
        std::lock_guard<std::mutex> lock(mutex_);
        const int slot = oxo::sampler::SlotIndexFor(ClampEngine(engine), oxo::sampler::ClampInt(pad, 0, kPadsPerEngine - 1));
        nlohmann::json j = EncodePad(PadAt(slot), ClipboardEncodeOptionsLocked());
        AddPadSends(j, PadSendsAt(slot));
        AddPadEvents(j, ShownPadEventsLocked(engine, pattern, pad));
        return j.dump();
    }

    // Paste events: into pad `pad` of `engine`, the relative entries into
    // `shownPattern`. False when nothing changed.
    bool SetPadEvents(int engine, int shownPattern, int pad, const std::vector<PadEventsDoc> &events) {
        std::lock_guard<std::mutex> lock(mutex_);
        return ApplyPadEvents(doc_.engines[(std::size_t)ClampEngine(engine)], pad, events, ClampPattern(shownPattern));
    }

    // The `slot.key` of every pad of `engine` (a MIDI file import's notes).
    std::array<int, kPadsPerEngine> PadKeys(int engine) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::array<int, kPadsPerEngine> keys{};
        const KitDoc &kit = doc_.engines[(std::size_t)ClampEngine(engine)].kit;
        for (int pad = 0; pad < kPadsPerEngine; ++pad) keys[(std::size_t)pad] = kit.pads[(std::size_t)pad].slot.key;
        return keys;
    }

    // Pattern `pattern` of `engine` as a Standard MIDI File (MidiExport.hpp):
    // the preset's swing, the pads' keys, the track's channel (omni -> 1),
    // named "<track> Pattern <n>".
    std::vector<std::uint8_t> PatternMidi(int engine, int pattern) {
        std::lock_guard<std::mutex> lock(mutex_);
        const EngineDoc &engineDoc = doc_.engines[(std::size_t)ClampEngine(engine)];
        std::array<int, kPadsPerEngine> keys{};
        for (int pad = 0; pad < kPadsPerEngine; ++pad) keys[(std::size_t)pad] = engineDoc.kit.pads[(std::size_t)pad].slot.key;
        const int channel = engineDoc.midiChannel == oxo::sampler::kMidiChannelOmni ? 1 : engineDoc.midiChannel;
        const std::string name = (engineDoc.name.empty() ? std::string(kEngineNames[ClampEngine(engine)]) : engineDoc.name) +
                                 " Pattern " + std::to_string(ClampPattern(pattern) + 1);
        return ExportMidiPattern(Pattern(engine, pattern), doc_.swingPercent, keys, channel, name);
    }

    // Their PASTE (decoded by the caller): the pattern keeps its name (like
    // CopyPattern). False when nothing changed.
    bool SetPattern(int engine, int pattern, PatternDoc source) {
        std::lock_guard<std::mutex> lock(mutex_);
        PatternDoc &target = Pattern(engine, pattern);
        source.name = target.name;
        if (detail::EncodePattern(source) == detail::EncodePattern(target)) return false;
        target = std::move(source);
        return true;
    }

    bool SwapPattern(int engine, int a, int b) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (ClampPattern(a) == ClampPattern(b)) return false;
        std::swap(Pattern(engine, a), Pattern(engine, b));
        return true;
    }

    bool ClearPattern(int engine, int pattern) {
        std::lock_guard<std::mutex> lock(mutex_);
        PatternDoc &doc = Pattern(engine, pattern);
        PatternDoc fresh = MakeDefaultPattern(ClampPattern(pattern));
        fresh.name = doc.name;
        doc = std::move(fresh);
        return true;
    }

    // Rotates every lane of every pad by `delta` steps inside its own last step.
    bool ShiftPattern(int engine, int pattern, int delta) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (delta == 0) return false;
        for (PadLanesDoc &pad : Pattern(engine, pattern).pads) {
            for (LaneDoc &lane : pad.lanes) {
                const int n = oxo::sampler::ClampInt(lane.lastStep, 1, kStepCount);
                std::array<int, kStepCount> rotated = lane.steps;
                for (int i = 0; i < n; ++i) rotated[(std::size_t)(((i + delta) % n + n) % n)] = lane.steps[(std::size_t)i];
                lane.steps = rotated;
            }
        }
        return true;
    }

    // x2: every lane's first `last` steps repeated after them, last step
    // doubled (cap kStepCount). /2: last step halved (steps kept).
    bool DoublePattern(int engine, int pattern) {
        std::lock_guard<std::mutex> lock(mutex_);
        bool changed = false;
        for (PadLanesDoc &pad : Pattern(engine, pattern).pads) {
            for (LaneDoc &lane : pad.lanes) {
                const int n = oxo::sampler::ClampInt(lane.lastStep, 1, kStepCount);
                if (n * 2 > kStepCount) continue;
                for (int i = 0; i < n; ++i) lane.steps[(std::size_t)(n + i)] = lane.steps[(std::size_t)i];
                lane.lastStep = n * 2;
                changed = true;
            }
        }
        return changed;
    }

    bool HalvePattern(int engine, int pattern) {
        std::lock_guard<std::mutex> lock(mutex_);
        bool changed = false;
        for (PadLanesDoc &pad : Pattern(engine, pattern).pads) {
            for (LaneDoc &lane : pad.lanes) {
                if (lane.lastStep < 2) continue;
                lane.lastStep /= 2;
                changed = true;
            }
        }
        return changed;
    }

    // Any swing change answers a pending track swing offer.
    bool SetSwing(int percent) {
        std::lock_guard<std::mutex> lock(mutex_);
        percent = oxo::sampler::ClampInt(percent, 50, 75);
        if (doc_.swingPercent == percent) return false;
        doc_.swingPercent = percent;
        swingOffer_ = 0;
        return true;
    }

    // The scene bar's offer chip, dismissed (session state: no history).
    bool DismissSwingOffer() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (swingOffer_ == 0) return false;
        swingOffer_ = 0;
        return true;
    }

    // Clears `missing_samples` once an editor has reported it (session state:
    // no history).
    bool DismissMissingSamples() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (lastReport_.missing.empty()) return false;
        lastReport_.missing.clear();
        return true;
    }

    bool SetSequencerOn(bool on) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (doc_.sequencerOn == on) return false;
        doc_.sequencerOn = on;
        return true;
    }

    bool SetLaunchGrid(int sixteenths) {
        std::lock_guard<std::mutex> lock(mutex_);
        sixteenths = oxo::sampler::ClampInt(sixteenths, 0, 64);
        if (doc_.launchGridSixteenths == sixteenths) return false;
        doc_.launchGridSixteenths = sixteenths;
        return true;
    }

    // Mute / solo live in the pad's slot (the sampler skips inaudible pads).
    bool SetPadMute(int slot, bool mute) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (slot < 0 || slot >= kSlotCount || PadAt(slot).slot.mute == mute) return false;
        PadAt(slot).slot.mute = mute;
        RebuildLiveConfig();
        return true;
    }

    bool SetPadSolo(int slot, bool solo) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (slot < 0 || slot >= kSlotCount || PadAt(slot).slot.solo == solo) return false;
        PadAt(slot).slot.solo = solo;
        RebuildLiveConfig();
        return true;
    }

    // ENGINE mute / solo (the engine bar's M / S): EngineDoc fields, pushed
    // through the config header (EngineConfig::engineMute / engineSolo).
    bool SetEngineMute(int engine, bool mute) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (engine < 0 || engine >= kEngineCount || doc_.engines[(std::size_t)engine].mute == mute) return false;
        doc_.engines[(std::size_t)engine].mute = mute;
        RebuildLiveConfig();
        return true;
    }

    bool SetEngineSolo(int engine, bool solo) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (engine < 0 || engine >= kEngineCount || doc_.engines[(std::size_t)engine].solo == solo) return false;
        doc_.engines[(std::size_t)engine].solo = solo;
        RebuildLiveConfig();
        return true;
    }

    // ENGINE LEVEL (the top bar's knob after each tab): EngineDoc::levelDb,
    // pushed through the config header (EngineConfig::engineLevelDb).
    bool SetEngineLevel(int engine, int levelDb) {
        std::lock_guard<std::mutex> lock(mutex_);
        levelDb = oxo::sampler::ClampInt(levelDb, kEngineLevelDbMin, kEngineLevelDbMax);
        if (engine < 0 || engine >= kEngineCount || doc_.engines[(std::size_t)engine].levelDb == levelDb) return false;
        doc_.engines[(std::size_t)engine].levelDb = levelDb;
        RebuildLiveConfig();
        return true;
    }

    // MIXER: the TRACK OUTPUT (where the engine's TRACK-routed pads leave,
    // 0 MASTER / 1..7 OUT n) and a pad's strip (kPadMixLevel 0..100 /
    // kPadMixOutput 0 TRACK / 1..7 OUT n) — slot fields the Simple panel
    // also edits for the SELECTED pad (the caller merges the panel first
    // and hands it the new values after).
    static constexpr int kPadMixLevel = 0;
    static constexpr int kPadMixOutput = 1;

    bool SetEngineOutput(int engine, int output) {
        std::lock_guard<std::mutex> lock(mutex_);
        output = oxo::sampler::ClampInt(output, oxo::sampler::kOutputMaster, oxo::sampler::kIndividualOutputCount);
        if (engine < 0 || engine >= kEngineCount || doc_.engines[(std::size_t)engine].output == output) return false;
        doc_.engines[(std::size_t)engine].output = output;
        RebuildLiveConfig();
        return true;
    }

    // MIXER: the TRACK EQ (EngineDoc::eq), its ON / output gain / LFO, then
    // one band at a time (5 ints per pattern command); sanitized here.
    bool SetEngineEq(int engine, bool on, int gainDeciDb, int lfoSpeed, int lfoDepth) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (engine < 0 || engine >= kEngineCount) return false;
        oxo::sampler::EqConfig next = doc_.engines[(std::size_t)engine].eq;
        next.on = on;
        next.gainDeciDb = gainDeciDb;
        next.lfoSpeed = lfoSpeed;
        next.lfoDepth = lfoDepth;
        return StoreEngineEqLocked(engine, next);
    }

    bool SetEngineEqBand(int engine, int band, bool on, int freqDeciHz, int gainDeciDb, int qMilli) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (engine < 0 || engine >= kEngineCount || band < 0 || band >= oxo::sampler::kEqBandCount) return false;
        oxo::sampler::EqConfig next = doc_.engines[(std::size_t)engine].eq;
        next.bands[band] = {on, freqDeciHz, gainDeciDb, qMilli};
        return StoreEngineEqLocked(engine, next);
    }

    bool SetEngineEqLowCut(int engine, bool on, int freqDeciHz) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (engine < 0 || engine >= kEngineCount) return false;
        oxo::sampler::EqConfig next = doc_.engines[(std::size_t)engine].eq;
        next.lowCutOn = on;
        next.lowCutFreqDeciHz = freqDeciHz;
        return StoreEngineEqLocked(engine, next);
    }

    // MIXER: a pad's SEND to its kit's FX (0..100), and one FX parameter
    // (KitFxConfig: fx 0..2, kFxParamSpecs' index); clamped here.
    bool SetPadSend(int slot, int fx, int value) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (slot < 0 || slot >= kSlotCount || fx < 0 || fx >= oxo::sampler::kFxCount) return false;
        int &stored = doc_.engines[(std::size_t)oxo::sampler::SlotEngine(slot)]
                          .kit.fx.sends[oxo::sampler::SlotPad(slot)][fx];
        value = oxo::sampler::ClampInt(value, 0, 100);
        if (stored == value) return false;
        stored = value;
        RebuildLiveConfig();
        return true;
    }

    // Values the KERNEL applied to itself (mapped CCs, host automation, see
    // OxoDrumsAudioUnitDSPKernel::drainElementEdits) mirrored into the
    // document: a pad's slot field or its kit send. `panelSlot` = the pad an
    // open editor's panel owns (RULE U5: its blob merge brings its slot
    // fields; its sends are still written), -1 = none. No history step, no
    // config push (the kernel already plays them). True when anything moved.
    struct ElementEdit {
        int slot = 0;
        int element = 0;
        int value = 0;
    };
    bool ApplyKernelElementEdits(const std::vector<ElementEdit> &edits, int panelSlot) {
        std::lock_guard<std::mutex> lock(mutex_);
        bool changed = false;
        for (const ElementEdit &edit : edits) {
            if (edit.slot < 0 || edit.slot >= kSlotCount) continue;
            const int fx = oxo::sampler::PadSendFxForMidiMapElement(edit.element);
            if (fx >= 0) {
                int &stored = doc_.engines[(std::size_t)oxo::sampler::SlotEngine(edit.slot)]
                                  .kit.fx.sends[oxo::sampler::SlotPad(edit.slot)][fx];
                const int value = oxo::sampler::ClampInt(edit.value, 0, 100);
                if (stored == value) continue;
                stored = value;
                changed = true;
            } else if (edit.slot != panelSlot) {
                changed = WriteMidiLearnSlotField(PadAt(edit.slot).slot, edit.element, edit.value) || changed;
            }
        }
        if (changed) RebuildLiveConfig();
        return changed;
    }

    // Every pad's [A, B, C] sends (slot order).
    std::array<std::array<int, oxo::sampler::kFxCount>, kSlotCount> AllPadSends() {
        std::lock_guard<std::mutex> lock(mutex_);
        std::array<std::array<int, oxo::sampler::kFxCount>, kSlotCount> sends{};
        for (int slot = 0; slot < kSlotCount; ++slot) {
            for (int fx = 0; fx < oxo::sampler::kFxCount; ++fx) {
                sends[(std::size_t)slot][(std::size_t)fx] = doc_.engines[(std::size_t)oxo::sampler::SlotEngine(slot)]
                                                                 .kit.fx.sends[oxo::sampler::SlotPad(slot)][fx];
            }
        }
        return sends;
    }

    int MasterOutputDb() {
        std::lock_guard<std::mutex> lock(mutex_);
        return oxo::sampler::ClampInt(doc_.masterOutputDb, kMasterOutputDbMin, kMasterOutputDbMax);
    }

    std::array<int, kDrumsAutoParamCount> AllDrumsAutoParams() {
        std::lock_guard<std::mutex> lock(mutex_);
        std::array<int, kDrumsAutoParamCount> values{};
        for (int i = 0; i < kDrumsAutoParamCount; ++i) {
            values[(std::size_t)i] = ReadDrumsAutoParam(doc_, i, pendingPattern_);
        }
        return values;
    }

    bool ApplyKernelDrumsEdits(const std::vector<DrumsAutoChange> &edits, std::uint32_t &outPatternSwitchMask) {
        std::lock_guard<std::mutex> lock(mutex_);
        outPatternSwitchMask = 0;
        bool changed = false;
        bool configChanged = false;
        for (const DrumsAutoChange &edit : edits) {
            const int index = edit.index;
            if (!IsActiveDrumsAutoParam(index)) continue;
            const int value = ClampDrumsAutoParam(index, edit.value);
            if (index == kDrumsAutoMasterOutput) {
                if (doc_.masterOutputDb != value) {
                    doc_.masterOutputDb = value;
                    changed = configChanged = true;
                }
            } else if (index == kDrumsAutoSwing) {
                if (doc_.swingPercent != value) {
                    doc_.swingPercent = value;
                    changed = true;
                }
            } else if (index == kDrumsAutoScene) {
                if (doc_.selectedScene != value || pendingScene_ >= 0) {
                    doc_.selectedScene = value;
                    pendingScene_ = -1;
                    const SceneDoc &target = doc_.scenes[(std::size_t)value];
                    for (int e = 0; e < kEngineCount; ++e) {
                        const int p = ClampPattern(target.patterns[(std::size_t)e]);
                        if (doc_.engines[(std::size_t)e].currentPattern != p || pendingPattern_[e] >= 0) {
                            doc_.engines[(std::size_t)e].currentPattern = p;
                            pendingPattern_[e] = -1;
                            outPatternSwitchMask |= (1u << (std::uint32_t)e);
                        }
                    }
                    changed = true;
                }
            } else if (IsDrumsAutoTrackParam(index)) {
                const int e = DrumsAutoTrackEngine(index);
                EngineDoc &eng = doc_.engines[(std::size_t)e];
                switch (DrumsAutoTrackField(index)) {
                    case kDrumsTrackFieldLevel:
                        if (eng.levelDb != value) {
                            eng.levelDb = value;
                            changed = configChanged = true;
                        }
                        break;
                    case kDrumsTrackFieldMute: {
                        const bool m = value != 0;
                        if (eng.mute != m) {
                            eng.mute = m;
                            changed = configChanged = true;
                        }
                        break;
                    }
                    case kDrumsTrackFieldSolo: {
                        const bool s = value != 0;
                        if (eng.solo != s) {
                            eng.solo = s;
                            changed = configChanged = true;
                        }
                        break;
                    }
                    case kDrumsTrackFieldPattern:
                        if (eng.currentPattern != value || pendingPattern_[e] >= 0) {
                            eng.currentPattern = value;
                            pendingPattern_[e] = -1;
                            bool anyPending = false;
                            for (int i = 0; i < kEngineCount; ++i) anyPending = anyPending || pendingPattern_[i] >= 0;
                            if (!anyPending) pendingScene_ = -1;
                            outPatternSwitchMask |= (1u << (std::uint32_t)e);
                            changed = true;
                        }
                        break;
                    default:
                        break;
                }
            } else if (IsDrumsAutoKitFxParam(index)) {
                const int e = DrumsAutoKitFxEngine(index);
                const int fx = DrumsAutoKitFxSlot(index);
                const int param = DrumsAutoKitFxParam(index);
                int &stored = doc_.engines[(std::size_t)e].kit.fx.params[fx][param];
                if (stored != value) {
                    stored = value;
                    changed = configChanged = true;
                }
            }
        }
        if (configChanged) RebuildLiveConfig();
        return changed;
    }

    bool SetKitFx(int engine, int fx, int param, int value) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (engine < 0 || engine >= kEngineCount || fx < 0 || fx >= oxo::sampler::kFxCount || param < 0
            || param >= oxo::sampler::kFxParamCount || oxo::sampler::kFxParamSpecs[fx][param].key[0] == '\0') {
            return false;
        }
        int &stored = doc_.engines[(std::size_t)engine].kit.fx.params[fx][param];
        value = oxo::sampler::ClampFxParam(fx, param, value);
        if (stored == value) return false;
        stored = value;
        RebuildLiveConfig();
        return true;
    }

    // MIXER: the kit's DELAY FEEDBACK EQ (KitFxConfig::delayEq), the track
    // EQ's three commands; sanitized here.
    bool SetDelayEq(int engine, bool on, int gainDeciDb, int lfoSpeed, int lfoDepth) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (engine < 0 || engine >= kEngineCount) return false;
        oxo::sampler::EqConfig next = doc_.engines[(std::size_t)engine].kit.fx.delayEq;
        next.on = on;
        next.gainDeciDb = gainDeciDb;
        next.lfoSpeed = lfoSpeed;
        next.lfoDepth = lfoDepth;
        return StoreDelayEqLocked(engine, next);
    }

    bool SetDelayEqBand(int engine, int band, bool on, int freqDeciHz, int gainDeciDb, int qMilli) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (engine < 0 || engine >= kEngineCount || band < 0 || band >= oxo::sampler::kEqBandCount) return false;
        oxo::sampler::EqConfig next = doc_.engines[(std::size_t)engine].kit.fx.delayEq;
        next.bands[band] = {on, freqDeciHz, gainDeciDb, qMilli};
        return StoreDelayEqLocked(engine, next);
    }

    bool SetDelayEqLowCut(int engine, bool on, int freqDeciHz) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (engine < 0 || engine >= kEngineCount) return false;
        oxo::sampler::EqConfig next = doc_.engines[(std::size_t)engine].kit.fx.delayEq;
        next.lowCutOn = on;
        next.lowCutFreqDeciHz = freqDeciHz;
        return StoreDelayEqLocked(engine, next);
    }

    bool SetPadMix(int slot, int field, int value) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (slot < 0 || slot >= kSlotCount) return false;
        auto &target = PadAt(slot).slot;
        int &stored = field == kPadMixOutput ? target.output : target.outputLevel;
        value = field == kPadMixOutput
            ? oxo::sampler::ClampInt(value, oxo::sampler::kOutputMaster, oxo::sampler::kIndividualOutputCount)
            : oxo::sampler::ClampInt(value, 0, 100);
        if (stored == value) return false;
        stored = value;
        RebuildLiveConfig();
        return true;
    }

    // ---- MULTI-PAD SAMPLER EDITS (knobs, toggles, trim %, choke) -------------

    // Lightweight scalar snapshot of one pad's sampler params (no audio blobs):
    // used both for gesture baselines (no clamping drift) and undo entries.
    struct PadParamSnapshot {
        int sampleStartSmpl = 0, sampleEndSmpl = 0, sampleSingleCycleSmpl = 0;
        int sampleStartPm = 0, sampleEndPm = 1000, sampleLoopPm = 0;
        int sampleStartOffsetSmpl = 0, sampleEndOffsetSmpl = 0, sampleLoopOffsetSmpl = 0;
        int sampleGainDb = 0, loopMode = 0, loopCrossfadePerc = 0, randomStartPerc = 0;
        int octave = 0, coarse = 0, fine = 0, portamentoTime = 0, analog = 0, synthVoiceMode = 0;
        int lfoRate = 18, lfoDepth = 0, lfoTarget = 0, lfoPhaseMode = 1;
        bool filterBypass = true;
        int filterHpf = 0, filterGain = 0, filterLpf = oxo::sampler::kFilterFineMax, filterLpfReso = 0;
        int filterLpfSlopeDb = oxo::sampler::kLpfSlope24, filterBassComp = 10;
        int filterKeyToLpf = 0, filterVelToEnv = 0, filterEnv = 0, filterEnvSource = 0;
        bool oneShot = false;
        int envAttack = 0, envDecay = 50, envSustain = 100, envRelease = 50;
        int env2Attack = 0, env2Decay = 40, env2Sustain = 0, env2Release = 40;
        bool eqOn = false;
        int chorusMode = 0;
        int outputSpread = 0, outputPan = 50, outputSampleDelay = 0, velToLevel = 50, outputLevel = 100, output = 0;
        int chokeGroup = 0;

        static PadParamSnapshot Capture(const oxo::sampler::SamplePresetSlotDoc &s) {
            PadParamSnapshot p;
            p.sampleStartSmpl = s.sampleStartSmpl; p.sampleEndSmpl = s.sampleEndSmpl;
            p.sampleSingleCycleSmpl = s.sampleSingleCycleSmpl;
            p.sampleStartPm = s.sampleStartPm; p.sampleEndPm = s.sampleEndPm; p.sampleLoopPm = s.sampleLoopPm;
            p.sampleStartOffsetSmpl = s.sampleStartOffsetSmpl; p.sampleEndOffsetSmpl = s.sampleEndOffsetSmpl;
            p.sampleLoopOffsetSmpl = s.sampleLoopOffsetSmpl;
            p.sampleGainDb = s.sampleGainDb; p.loopMode = s.loopMode;
            p.loopCrossfadePerc = s.loopCrossfadePerc; p.randomStartPerc = s.randomStartPerc;
            p.octave = s.octave; p.coarse = s.coarse; p.fine = s.fine;
            p.portamentoTime = s.portamentoTime; p.analog = s.analog; p.synthVoiceMode = s.synthVoiceMode;
            p.lfoRate = s.lfoRate; p.lfoDepth = s.lfoDepth; p.lfoTarget = s.lfoTarget; p.lfoPhaseMode = s.lfoPhaseMode;
            p.filterBypass = s.filterBypass; p.filterHpf = s.filterHpf; p.filterGain = s.filterGain;
            p.filterLpf = s.filterLpf; p.filterLpfReso = s.filterLpfReso; p.filterLpfSlopeDb = s.filterLpfSlopeDb;
            p.filterBassComp = s.filterBassComp; p.filterKeyToLpf = s.filterKeyToLpf;
            p.filterVelToEnv = s.filterVelToEnv; p.filterEnv = s.filterEnv; p.filterEnvSource = s.filterEnvSource;
            p.oneShot = s.oneShot;
            p.envAttack = s.envAttack; p.envDecay = s.envDecay; p.envSustain = s.envSustain; p.envRelease = s.envRelease;
            p.env2Attack = s.env2Attack; p.env2Decay = s.env2Decay; p.env2Sustain = s.env2Sustain; p.env2Release = s.env2Release;
            p.eqOn = s.eqOn; p.chorusMode = s.chorusMode;
            p.outputSpread = s.outputSpread; p.outputPan = s.outputPan; p.outputSampleDelay = s.outputSampleDelay;
            p.velToLevel = s.velToLevel; p.outputLevel = s.outputLevel; p.output = s.output;
            p.chokeGroup = s.chokeGroup;
            return p;
        }

        void Restore(oxo::sampler::SamplePresetSlotDoc &s) const {
            s.sampleStartSmpl = sampleStartSmpl; s.sampleEndSmpl = sampleEndSmpl;
            s.sampleSingleCycleSmpl = sampleSingleCycleSmpl;
            s.sampleStartPm = sampleStartPm; s.sampleEndPm = sampleEndPm; s.sampleLoopPm = sampleLoopPm;
            s.sampleStartOffsetSmpl = sampleStartOffsetSmpl; s.sampleEndOffsetSmpl = sampleEndOffsetSmpl;
            s.sampleLoopOffsetSmpl = sampleLoopOffsetSmpl;
            s.sampleGainDb = sampleGainDb; s.loopMode = loopMode;
            s.loopCrossfadePerc = loopCrossfadePerc; s.randomStartPerc = randomStartPerc;
            s.octave = octave; s.coarse = coarse; s.fine = fine;
            s.portamentoTime = portamentoTime; s.analog = analog; s.synthVoiceMode = synthVoiceMode;
            s.lfoRate = lfoRate; s.lfoDepth = lfoDepth; s.lfoTarget = lfoTarget; s.lfoPhaseMode = lfoPhaseMode;
            s.filterBypass = filterBypass; s.filterHpf = filterHpf; s.filterGain = filterGain;
            s.filterLpf = filterLpf; s.filterLpfReso = filterLpfReso; s.filterLpfSlopeDb = filterLpfSlopeDb;
            s.filterBassComp = filterBassComp; s.filterKeyToLpf = filterKeyToLpf;
            s.filterVelToEnv = filterVelToEnv; s.filterEnv = filterEnv; s.filterEnvSource = filterEnvSource;
            s.oneShot = oneShot;
            s.envAttack = envAttack; s.envDecay = envDecay; s.envSustain = envSustain; s.envRelease = envRelease;
            s.env2Attack = env2Attack; s.env2Decay = env2Decay; s.env2Sustain = env2Sustain; s.env2Release = env2Release;
            s.eqOn = eqOn; s.chorusMode = chorusMode;
            s.outputSpread = outputSpread; s.outputPan = outputPan; s.outputSampleDelay = outputSampleDelay;
            s.velToLevel = velToLevel; s.outputLevel = outputLevel; s.output = output;
            s.chokeGroup = chokeGroup;
        }
    };

    void BeginPadParamGesture(int engine) {
        std::lock_guard<std::mutex> lock(mutex_);
        engine = ClampEngine(engine);
        padParamGestureEngine_ = engine;
        padParamGesture_ = std::make_unique<std::array<PadParamSnapshot, kPadsPerEngine>>();
        const KitDoc &kit = doc_.engines[(std::size_t)engine].kit;
        for (int pad = 0; pad < kPadsPerEngine; ++pad) {
            (*padParamGesture_)[(std::size_t)pad] = PadParamSnapshot::Capture(kit.pads[(std::size_t)pad].slot);
        }
        historyGroup_ = HistoryGroup::kOpen;
    }

    void EndPadParamGesture() {
        std::lock_guard<std::mutex> lock(mutex_);
        padParamGesture_.reset();
        padParamGestureEngine_ = -1;
        historyGroup_ = HistoryGroup::kClosed;
        lastPush_ = {};
    }

    bool EditPadsParam(int engine, std::uint16_t padMask, int param, int mode, int value) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (engine < 0 || engine >= kEngineCount || padMask == 0) return false;
        const bool useGesture = mode == OxoDrumsPadParamRelativeFromGesture
            && padParamGesture_ != nullptr && padParamGestureEngine_ == engine;
        const bool isRelative = mode == OxoDrumsPadParamRelativeFromGesture || mode == OxoDrumsPadParamRelativeNudge;
        bool anyChanged = false;
        KitDoc &kit = doc_.engines[(std::size_t)engine].kit;
        for (int pad = 0; pad < kPadsPerEngine; ++pad) {
            if (((padMask >> pad) & 1u) == 0) continue;
            oxo::sampler::SamplePresetSlotDoc &slot = kit.pads[(std::size_t)pad].slot;
            const PadParamSnapshot base = useGesture ? (*padParamGesture_)[(std::size_t)pad]
                                                     : PadParamSnapshot::Capture(slot);
            if (ApplyPadParam(slot, base, param, isRelative, value)) anyChanged = true;
        }
        if (anyChanged) RebuildLiveConfig();
        return anyChanged;
    }

    // ---- HISTORY (undo / redo of document-level edits) -----------------------

    // One undo step. `patterns` = the touched patterns of `engine` as they
    // were BEFORE the edit; the sequencer fields always ride along (cheap),
    // `kit` / `pad` only for the loads / clears that replace them.
    struct HistoryEntry {
        int engine = 0;
        std::vector<std::pair<int, PatternDoc>> patterns;
        int currentPattern = 0;
        int swing = 50;
        int launchGrid = kDefaultLaunchGridSixteenths;
        bool sequencerOn = true;
        std::uint16_t muteMask = 0;
        std::uint16_t soloMask = 0;
        std::uint8_t engineMuteMask = 0; // all engines (global, like swing)
        std::uint8_t engineSoloMask = 0;
        std::array<int, kEngineCount> engineLevelDb{};
        std::array<int, kEngineCount> engineOutput{};
        std::array<oxo::sampler::EqConfig, kEngineCount> engineEq{}; // the TRACK EQs (cheap, always captured)
        std::array<oxo::sampler::KitFxConfig, kEngineCount> kitFx{}; // the kits' SEND EFFECTS (same)
        // MIXER steps only: the engine's pads' (level, output). Panel-owned
        // fields for the selected pad, so never restored by another step
        // (its capture may predate the panel's last merge).
        std::optional<std::array<std::array<int, 2>, kPadsPerEngine>> padMix;
        std::unique_ptr<std::array<PadParamSnapshot, kPadsPerEngine>> padParams;
        std::unique_ptr<KitDoc> kit;
        std::unique_ptr<EngineDoc> wholeEngine;      // engine paste / initialize: the engine before
        std::unique_ptr<PresetDoc> wholePreset;      // preset load / initialize: the whole document before
        std::vector<std::pair<int, PadDoc>> pads;  // (slot, pad before): loads / clears / swaps / copies
        int coalesceKey = -1;
        std::chrono::steady_clock::time_point time{};
    };

    // What the caller must push into the kernel after an undo / redo.
    struct HistoryApply {
        bool performed = false;
        int engine = 0;
        oxo::sampler::SlotMask sampleSlotMask; // kit / pad audio to (re)load
        bool sequencerOn = true;
        bool wholePreset = false; // the whole document changed (every engine, the selection)
        bool padParamsRestored = false;
    };

    static constexpr int kHistoryDepth = 50;
    static constexpr std::size_t kHistoryAudioByteLimit = 64u * 1024u * 1024u;
    static constexpr double kHistoryCoalesceSeconds = 0.6;

    // The sequencer state a PatternEdit is about to touch: call BEFORE the
    // edit, hand the entry to PushHistory once the edit reports a change.
    HistoryEntry CaptureSequencerState(int engine, std::initializer_list<int> patterns) {
        return CaptureSequencerState(engine, std::vector<int>(patterns));
    }

    HistoryEntry CaptureSequencerState(int engine, const std::vector<int> &patterns) {
        std::lock_guard<std::mutex> lock(mutex_);
        HistoryEntry entry = CaptureSequencerLocked(engine);
        for (int pattern : patterns) {
            if (pattern < 0) continue;
            const int clamped = ClampPattern(pattern);
            bool seen = false;
            for (const auto &pair : entry.patterns) seen = seen || pair.first == clamped;
            if (!seen) entry.patterns.emplace_back(clamped, Pattern(engine, clamped));
        }
        return entry;
    }

    // A MIXER pad edit's "before": the sequencer state + every pad's mix of `engine`.
    HistoryEntry CaptureMixState(int engine) {
        std::lock_guard<std::mutex> lock(mutex_);
        return CaptureMixLocked(engine);
    }

    HistoryEntry CapturePadParamsState(int engine) {
        std::lock_guard<std::mutex> lock(mutex_);
        return CapturePadParamsLocked(engine);
    }

    // Pushes an undo step (redo cleared). Entries with the same non-negative
    // `coalesceKey` within kHistoryCoalesceSeconds of the previous push merge
    // into it (a drag = one step). Returns true when a NEW step was pushed.
    bool PushHistory(HistoryEntry entry, int coalesceKey) {
        std::lock_guard<std::mutex> lock(mutex_);
        return PushHistoryLocked(std::move(entry), coalesceKey);
    }

    // HISTORY GROUP (a sequencer mouse gesture = ONE undo step, however long
    // it lasts): while open, the first push lands normally and every later
    // one merges into it whatever its key / timing. Undo / redo / a reset
    // close it.
    void BeginHistoryGroup() {
        std::lock_guard<std::mutex> lock(mutex_);
        historyGroup_ = HistoryGroup::kOpen;
    }
    void EndHistoryGroup() {
        std::lock_guard<std::mutex> lock(mutex_);
        historyGroup_ = HistoryGroup::kClosed;
        lastPush_ = {};
    }
    bool HistoryGroupOpen() { std::lock_guard<std::mutex> lock(mutex_); return historyGroup_ != HistoryGroup::kClosed; }
    // The group already holds its "before": later edits need no capture.
    bool HistoryGroupHasStep() { std::lock_guard<std::mutex> lock(mutex_); return historyGroup_ == HistoryGroup::kOpenWithStep; }

    int UndoDepth() { std::lock_guard<std::mutex> lock(mutex_); return (int)undo_.size(); }
    // Every NEW step ever pushed (undo / redo / trims leave it alone): the
    // editors' "new engine step?" test. The depth cannot tell — a full stack
    // (kHistoryDepth) or an audio-budget trim keeps / shrinks it on a push.
    std::uint32_t HistoryPushCount() { std::lock_guard<std::mutex> lock(mutex_); return historyPushes_; }
    bool CanRedo() { std::lock_guard<std::mutex> lock(mutex_); return !redo_.empty(); }

    HistoryApply Undo() {
        std::lock_guard<std::mutex> lock(mutex_);
        historyGroup_ = HistoryGroup::kClosed;
        padParamGesture_.reset();
        padParamGestureEngine_ = -1;
        if (undo_.empty()) return {};
        HistoryEntry entry = std::move(undo_.back());
        undo_.pop_back();
        redo_.push_back(CaptureLike(entry));
        lastPush_ = {};
        return RestoreLocked(entry);
    }

    HistoryApply Redo() {
        std::lock_guard<std::mutex> lock(mutex_);
        historyGroup_ = HistoryGroup::kClosed;
        padParamGesture_.reset();
        padParamGestureEngine_ = -1;
        if (redo_.empty()) return {};
        HistoryEntry entry = std::move(redo_.back());
        redo_.pop_back();
        undo_.push_back(CaptureLike(entry));
        lastPush_ = {};
        return RestoreLocked(entry);
    }

    // ---- TRANSITIONAL: the Oxo Simple panel ---------------------------------

    // The selected pad as a one-slot Simple preset (what the copied panel /
    // store can load). Name = the preset's, master dB = the preset's.
    // ROUND-ROBIN: the panel sees the VISIBLE layer as the slot's sample
    // (audio, id, names, its own length, the trim clamped into it); the
    // other layers never travel (MergeSimplePreset keeps the pad's).
    std::string SimplePresetJSON() {
        std::lock_guard<std::mutex> lock(mutex_);
        auto simple = std::make_unique<oxo::sampler::SamplePresetDoc>();
        simple->presetName = doc_.name;
        simple->masterOutputDb = doc_.masterOutputDb;
        const int slotIndex = SelectedSlot(doc_);
        const oxo::sampler::SamplePresetSlotDoc &source = SelectedPad(doc_).slot;
        oxo::sampler::SamplePresetSlotDoc &view = simple->slots[0];
        view = source;
        view.sampleLayers.clear();
        const int layer = VisibleLayerLocked(slotIndex);
        handedTrim_ = HandedTrim{slotIndex, layer, source.sampleStartSmpl, source.sampleEndSmpl, source.sampleLengthSmpl};
        if (layer > 0) {
            const LayerView l = ViewOf(source, layer);
            view.sampleData = *l.sampleData;
            view.sampleID = *l.sampleID;
            view.sourceFileName = *l.sourceFileName;
            view.displayFileName = *l.displayFileName;
            view.samplePath = *l.samplePath; // the layer's FILE (absolute); the panel echoes it
            view.sampleHash = *l.sampleHash;
            view.sourceFolderID.clear();
        }
        if (!source.sampleLayers.empty()) {
            const int frames = FrameCountOf(*ViewOf(source, layer).sampleData);
            if (frames > 0 && frames != view.sampleLengthSmpl) {
                view.sampleLengthSmpl = frames;
                view.sampleEndSmpl = std::min(view.sampleEndSmpl, frames);
                view.sampleStartSmpl = std::min(view.sampleStartSmpl, std::max(view.sampleEndSmpl - 1, 0));
                if (view.sampleSingleCycleSmpl > frames) view.sampleSingleCycleSmpl = 0;
            }
            handedTrim_.start = view.sampleStartSmpl;
            handedTrim_.end = view.sampleEndSmpl;
            handedTrim_.length = view.sampleLengthSmpl;
        }
        return oxo::sampler::EncodeSamplePreset(*simple).dump(); // `slot` = slot 0 = the pad
    }

    // The panel's document (a Simple preset JSON) back into the selected pad:
    // slot 0 replaces the pad's slot except for what the panel does not own
    // (KEY, channel, choke group, MUTE / SOLO = the sequencer's M / S); the
    // preset name and master dB follow. ROUND-ROBIN: the pad's layer set is
    // the document's — the panel's audio goes to the VISIBLE layer, and only
    // when it is a NEW sample (id changed: a load, a take); a trim echoed
    // back exactly as handed (a shorter layer's clamp) restores the stored one.
    // Returns false (nothing changed) for anything that is not a Simple preset.
    bool MergeSimplePreset(const std::uint8_t *bytes, std::size_t length,
                           int lastPanelMaster = std::numeric_limits<int>::min()) {
        auto simple = std::make_unique<oxo::sampler::SamplePresetDoc>();
        std::string unsupported;
        if (oxo::sampler::DecodeSamplePreset(bytes, length, *simple, unsupported)
            != oxo::sampler::SamplePresetDecodeStatus::kSuccess) {
            return false;
        }
        std::lock_guard<std::mutex> lock(mutex_);
        const int slotIndex = SelectedSlot(doc_);
        PadDoc &pad = SelectedPad(doc_);
        oxo::sampler::SamplePresetSlotDoc slot = std::move(simple->slots[0]);
        slot.key = pad.slot.key;
        slot.channel = pad.slot.channel;
        slot.chokeGroup = pad.slot.chokeGroup;
        slot.mute = pad.slot.mute;
        slot.solo = pad.slot.solo;
        const int layer = VisibleLayerLocked(slotIndex);
        const LayerView handed = ViewOf(pad.slot, layer);
        const bool newSample = slot.sampleID != *handed.sampleID;
        // FILES: what stands behind the panel's audio (see PanelAudioBackingLocked).
        std::string path = *handed.samplePath;
        std::string hash = *handed.sampleHash;
        bool materializeToImported = *handed.materializeToImported;
        if (newSample && !slot.sampleData.empty()) {
            PanelAudioBackingLocked(slot, handed, pad.name, path, hash, materializeToImported);
        }
        if (!pad.slot.sampleLayers.empty()) {
            slot.sampleLayers = std::move(pad.slot.sampleLayers);
            if (newSample && slot.sampleData.empty()) {
                // The panel cleared its slot: the visible layer leaves the set.
                if (layer > 0) {
                    slot.sampleLayers.erase(slot.sampleLayers.begin() + (layer - 1));
                    slot.sampleData = pad.slot.sampleData;
                    slot.sampleID = pad.slot.sampleID;
                    slot.samplePath = pad.slot.samplePath;
                    slot.sampleHash = pad.slot.sampleHash;
                    slot.materializeToImported = pad.slot.materializeToImported;
                    slot.sourceFileName = pad.slot.sourceFileName;
                    slot.displayFileName = pad.slot.displayFileName;
                } else if (!slot.sampleLayers.empty()) {
                    oxo::sampler::SampleLayerDoc first = std::move(slot.sampleLayers.front());
                    slot.sampleLayers.erase(slot.sampleLayers.begin());
                    slot.sampleData = std::move(first.sampleData);
                    slot.sampleID = std::move(first.sampleID);
                    slot.samplePath = std::move(first.samplePath);
                    slot.sampleHash = std::move(first.sampleHash);
                    slot.materializeToImported = first.materializeToImported;
                    slot.sourceFileName = std::move(first.sourceFileName);
                    slot.displayFileName = std::move(first.displayFileName);
                }
            } else if (layer > 0) {
                oxo::sampler::SampleLayerDoc &l = slot.sampleLayers[(std::size_t)layer - 1];
                if (newSample) {
                    l.sampleData = std::move(slot.sampleData);
                    l.sampleID = slot.sampleID;
                    l.samplePath = path;
                    l.sampleHash = hash;
                    l.materializeToImported = materializeToImported;
                    l.sourceFileName = slot.sourceFileName;
                }
                // The panel shows this layer's name: a rename under the
                // waveform is the layer's too.
                l.displayFileName = slot.displayFileName;
                // Layer 0's identity is the pad's, whatever the panel showed.
                slot.sampleData = pad.slot.sampleData;
                slot.sampleID = pad.slot.sampleID;
                slot.samplePath = pad.slot.samplePath;
                slot.sampleHash = pad.slot.sampleHash;
                slot.materializeToImported = pad.slot.materializeToImported;
                slot.sourceFolderID = pad.slot.sourceFolderID;
                slot.sourceFileName = pad.slot.sourceFileName;
                slot.displayFileName = pad.slot.displayFileName;
            } else {
                if (!newSample) slot.sampleData = std::move(pad.slot.sampleData); // same bytes, spare the copy
                const bool cleared = slot.sampleData.empty() && newSample;
                slot.samplePath = cleared ? std::string() : path;
                slot.sampleHash = cleared ? std::string() : hash;
                slot.materializeToImported = cleared ? false : materializeToImported;
            }
            if (!newSample && handedTrim_.slot == slotIndex && handedTrim_.layer == layer
                && slot.sampleStartSmpl == handedTrim_.start && slot.sampleEndSmpl == handedTrim_.end
                && slot.sampleLengthSmpl == handedTrim_.length) {
                slot.sampleStartSmpl = pad.slot.sampleStartSmpl;
                slot.sampleEndSmpl = pad.slot.sampleEndSmpl;
                slot.sampleLengthSmpl = pad.slot.sampleLengthSmpl;
                slot.sampleSingleCycleSmpl = pad.slot.sampleSingleCycleSmpl;
            }
        } else {
            // One layer: the panel's slot IS the pad's; the file behind it is
            // ours to decide (the panel only echoes what it was handed). A
            // missing pad (`!newSample`, empty audio, non-empty ref) keeps its
            // ref and hash.
            const bool cleared = slot.sampleData.empty() && newSample;
            slot.samplePath = cleared ? std::string() : path;
            slot.sampleHash = cleared ? std::string() : hash;
            slot.materializeToImported = cleared ? false : materializeToImported;
        }
        pad.slot = std::move(slot);
        doc_.name = simple->presetName;
        if (lastPanelMaster == std::numeric_limits<int>::min() || simple->masterOutputDb != lastPanelMaster) {
            doc_.masterOutputDb = oxo::sampler::ClampInt(simple->masterOutputDb, kMasterOutputDbMin, kMasterOutputDbMax);
        }
        RebuildLiveConfig();
        return true;
    }

    // The panel's live 84-int buffer ([mode, master dB] + 82 slot fields, see
    // Shared/EngineConfigBuffer.swift) patched into the selected pad of the
    // live 64-pad buffer; channel / key / mute / solo stay the pad's. Returns
    // the buffer to push. Config-level only: the document catches up at
    // MergeSimplePreset. The panel has no choke field (kConfigChokeGroupField
    // 77 is the pad's): its fields from 77 (ONE-SHOT, EQ LFO speed / depth,
    // EQ LOW CUT on / freq) are the engine's shifted by one (78..82).
    static constexpr int kSimpleSlotFieldCount = 82;
    static constexpr int kSimpleBufferCount = 2 + kSimpleSlotFieldCount;
    static constexpr int kSimpleMuteField = 13;
    static constexpr int kSimpleSoloField = 14;
    static constexpr int kSimpleChannelField = 35;
    static constexpr int kSimpleKeyField = 36;
    static constexpr int kSimpleOneShotField = 77;

    static bool IsPadOwnedField(int field) {
        return field == kSimpleMuteField || field == kSimpleSoloField
            || field == kSimpleChannelField || field == kSimpleKeyField;
    }
    static int EngineFieldFor(int simpleField) {
        return simpleField >= kSimpleOneShotField ? simpleField + 1 : simpleField;
    }

    const std::array<std::int32_t, oxo::sampler::kConfigBufferCount> &
    PatchSelectedPadConfig(const std::int32_t *simple, bool updateMaster = true) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (updateMaster) {
            doc_.masterOutputDb = oxo::sampler::ClampInt(simple[1], kMasterOutputDbMin, kMasterOutputDbMax);
        }
        liveConfig_[1] = doc_.masterOutputDb;
        std::int32_t *pad = liveConfig_.data() + oxo::sampler::kConfigHeaderCount
            + SelectedSlot(doc_) * oxo::sampler::kConfigSlotFieldCount;
        for (int field = 0; field < kSimpleSlotFieldCount; ++field) {
            if (IsPadOwnedField(field)) continue;
            pad[EngineFieldFor(field)] = simple[2 + field];
        }
        return liveConfig_;
    }

private:
    void RebuildLiveConfig() { liveConfig_ = BuildConfigBuffer(doc_); }

    bool StoreEngineEqLocked(int engine, oxo::sampler::EqConfig eq) {
        oxo::sampler::SanitizeEqConfig(eq);
        oxo::sampler::EqConfig &stored = doc_.engines[(std::size_t)engine].eq;
        if (stored == eq) return false;
        stored = eq;
        RebuildLiveConfig();
        return true;
    }

    bool StoreDelayEqLocked(int engine, oxo::sampler::EqConfig eq) {
        oxo::sampler::SanitizeEqConfig(eq);
        oxo::sampler::EqConfig &stored = doc_.engines[(std::size_t)engine].kit.fx.delayEq;
        if (stored == eq) return false;
        stored = eq;
        RebuildLiveConfig();
        return true;
    }

    // ---- load internals (mutex_ held): a decoded document becomes the
    // document of record, samples resolved against `roots` ----

    // A preset load is an undo step (the whole document before): browsing
    // presets over an unsaved one is one Cmd-Z from safe. A host restore
    // (`undoable` false) resets the history instead.
    void AdoptPresetLocked(PresetDoc &&preset, const SampleRoots &roots, LoadResult &result, bool undoable = true) {
        lastReport_ = ResolveSamples(preset, roots);
        if (undoable) {
            PushHistoryLocked(CapturePresetLocked(), -1);
        } else {
            undo_.clear();
            redo_.clear();
            lastPush_ = {};
            historyGroup_ = HistoryGroup::kClosed;
        }
        ClearPendingLocked();
        swingOffer_ = 0;
        KeepLaunchGrids(preset);
        doc_ = std::move(preset);
        ++viewGeneration_;
        visibleLayer_.fill(0);
        result.sampleSlotMask = oxo::sampler::SlotMask::All();
        result.patterns = true;
    }

    void AdoptKitLocked(KitDoc &&kit, const SampleRoots &roots, LoadResult &result) {
        lastReport_ = ResolveSamples(kit, roots);
        const int engine = oxo::sampler::ClampInt(doc_.selectedEngine, 0, kEngineCount - 1);
        PushHistoryLocked(CaptureKitLocked(engine), -1);
        doc_.engines[(std::size_t)engine].kit = std::move(kit);
        result.sampleSlotMask = oxo::sampler::SlotMask::OfEngine(engine);
    }

    // A TRACK into `engine`: its kit, patterns, current pattern, name and EQ;
    // the MIDI channel, level and output are the place's (the destination's),
    // mute / solo start OFF. One undo step.
    // TRACK SWING: `trackSwing` = the swing it was saved with (50 = OFF, a
    // groove like any other; < 0 = unknown: nothing happens). The other
    // tracks empty (no note in any pattern) = the track IS the groove:
    // applied, in the load's undo step. Else only OFFERED (the scene bar's
    // chip, `swingOffer_`): applying it would move every playing track.
    void AdoptEngineLocked(EngineDoc &&incoming, int engine, const SampleRoots &roots, LoadResult &result,
                           int trackSwing = -1) {
        lastReport_ = ResolveSamples(incoming, roots);
        const EngineDoc &current = doc_.engines[(std::size_t)engine];
        incoming.midiChannel = current.midiChannel;
        incoming.levelDb = current.levelDb;
        incoming.output = current.output;
        incoming.mute = false;
        incoming.solo = false;
        PushHistoryLocked(CaptureEngineLocked(engine), -1);
        DropPendingLocked(engine);
        doc_.engines[(std::size_t)engine] = std::move(incoming);
        result.sampleSlotMask = oxo::sampler::SlotMask::OfEngine(engine);
        result.patterns = true;
        swingOffer_ = 0;
        if (trackSwing < 0) return;
        trackSwing = oxo::sampler::ClampInt(trackSwing, 50, 75);
        if (trackSwing == doc_.swingPercent) return;
        bool othersEmpty = true;
        for (int e = 0; e < kEngineCount && othersEmpty; ++e) {
            othersEmpty = e == engine || !EngineHasNotes(doc_.engines[(std::size_t)e]);
        }
        if (othersEmpty) doc_.swingPercent = trackSwing;
        else swingOffer_ = trackSwing;
    }

    static bool EngineHasNotes(const EngineDoc &engine) {
        for (const PatternDoc &pattern : engine.patterns) {
            for (const PadLanesDoc &lanes : pattern.pads) {
                const auto &gate = lanes.lanes[kLaneGate].steps;
                if (std::any_of(gate.begin(), gate.end(), [](int v) { return v != 0; })) return true;
            }
        }
        return false;
    }

    std::vector<PadEventsDoc> ShownPadEventsLocked(int engine, int pattern, int pad) {
        PadEventsDoc entry;
        entry.lanes = Lanes(engine, pattern, pad);
        return {entry};
    }

    // `events` (Paste pad w/ events): into the selected pad's lanes, the
    // relative entries into its track's CURRENT pattern (the one shown), in
    // the same undo step; the engine's pending switch drops (a track paste's
    // rule). `sends` (a pad clipboard's): the place's mixer sends, same step
    // (the history captures every kit's FX).
    void AdoptPadLocked(PadDoc &&pad, const SampleRoots &roots, LoadResult &result,
                        const std::vector<PadEventsDoc> *events = nullptr, const PadSends *sends = nullptr) {
        lastReport_ = ResolveSamples(pad, roots);
        // A pad file carries no key / choke of its own place in a kit.
        const PadDoc &current = SelectedPad(doc_);
        pad.slot.key = current.slot.key;
        pad.slot.channel = current.slot.channel;
        pad.slot.chokeGroup = current.slot.chokeGroup;
        const int slot = SelectedSlot(doc_);
        const int engine = oxo::sampler::SlotEngine(slot);
        const int shown = ClampPattern(doc_.engines[(std::size_t)engine].currentPattern);
        HistoryEntry before = CapturePadLocked(slot);
        if (events) {
            for (int pattern : PadEventsPatterns(*events, shown)) before.patterns.emplace_back(pattern, Pattern(engine, pattern));
        }
        PushHistoryLocked(std::move(before), -1);
        SelectedPad(doc_) = std::move(pad);
        if (sends) std::copy(sends->begin(), sends->end(), PadSendsAt(slot));
        result.sampleSlotMask = oxo::sampler::SlotMask::Of(slot);
        if (events) {
            ApplyPadEvents(doc_.engines[(std::size_t)engine], slot - engine * kPadsPerEngine, *events, shown);
            DropPendingLocked(engine);
            result.patterns = true;
        }
    }

    // ---- history internals (mutex_ held) ----

    HistoryEntry CaptureSequencerLocked(int engine) {
        HistoryEntry entry;
        entry.engine = ClampEngine(engine);
        const EngineDoc &engineDoc = doc_.engines[(std::size_t)entry.engine];
        entry.currentPattern = engineDoc.currentPattern;
        entry.swing = doc_.swingPercent;
        entry.launchGrid = doc_.launchGridSixteenths;
        entry.sequencerOn = doc_.sequencerOn;
        for (int pad = 0; pad < kPadsPerEngine; ++pad) {
            const auto &slot = engineDoc.kit.pads[(std::size_t)pad].slot;
            if (slot.mute) entry.muteMask |= (std::uint16_t)(1u << pad);
            if (slot.solo) entry.soloMask |= (std::uint16_t)(1u << pad);
        }
        for (int e = 0; e < kEngineCount; ++e) {
            if (doc_.engines[(std::size_t)e].mute) entry.engineMuteMask |= (std::uint8_t)(1u << e);
            if (doc_.engines[(std::size_t)e].solo) entry.engineSoloMask |= (std::uint8_t)(1u << e);
            entry.engineLevelDb[(std::size_t)e] = doc_.engines[(std::size_t)e].levelDb;
            entry.engineOutput[(std::size_t)e] = doc_.engines[(std::size_t)e].output;
            entry.engineEq[(std::size_t)e] = doc_.engines[(std::size_t)e].eq;
            entry.kitFx[(std::size_t)e] = doc_.engines[(std::size_t)e].kit.fx;
        }
        return entry;
    }

    HistoryEntry CaptureMixLocked(int engine) {
        HistoryEntry entry = CaptureSequencerLocked(engine);
        std::array<std::array<int, 2>, kPadsPerEngine> mix{};
        for (int pad = 0; pad < kPadsPerEngine; ++pad) {
            const auto &slot = doc_.engines[(std::size_t)entry.engine].kit.pads[(std::size_t)pad].slot;
            mix[(std::size_t)pad] = {slot.outputLevel, slot.output};
        }
        entry.padMix = mix;
        return entry;
    }

    HistoryEntry CapturePadParamsLocked(int engine) {
        HistoryEntry entry = CaptureSequencerLocked(engine);
        entry.padParams = std::make_unique<std::array<PadParamSnapshot, kPadsPerEngine>>();
        const KitDoc &kit = doc_.engines[(std::size_t)entry.engine].kit;
        for (int pad = 0; pad < kPadsPerEngine; ++pad) {
            (*entry.padParams)[(std::size_t)pad] = PadParamSnapshot::Capture(kit.pads[(std::size_t)pad].slot);
        }
        return entry;
    }

    HistoryEntry CaptureKitLocked(int engine) {
        HistoryEntry entry = CaptureSequencerLocked(engine);
        entry.kit = std::make_unique<KitDoc>(doc_.engines[(std::size_t)entry.engine].kit);
        return entry;
    }

    HistoryEntry CaptureEngineLocked(int engine) {
        HistoryEntry entry = CaptureSequencerLocked(engine);
        entry.wholeEngine = std::make_unique<EngineDoc>(doc_.engines[(std::size_t)entry.engine]);
        return entry;
    }

    HistoryEntry CapturePresetLocked() {
        HistoryEntry entry = CaptureSequencerLocked(doc_.selectedEngine);
        entry.wholePreset = std::make_unique<PresetDoc>(doc_);
        return entry;
    }

    HistoryEntry CapturePadLocked(int slot) {
        HistoryEntry entry = CaptureSequencerLocked(oxo::sampler::SlotEngine(slot));
        entry.pads.emplace_back(slot, PadAt(slot));
        return entry;
    }

    HistoryEntry CapturePadsLocked(int slotA, int slotB) {
        HistoryEntry entry = CapturePadLocked(slotA);
        if (slotB != slotA) entry.pads.emplace_back(slotB, PadAt(slotB));
        return entry;
    }

    // The CURRENT state in the shape of `entry` (same engine, same pattern
    // indices, kit / pad if it has them): the inverse step.
    HistoryEntry CaptureLike(const HistoryEntry &entry) {
        if (entry.wholePreset) return CapturePresetLocked();
        HistoryEntry current = entry.wholeEngine ? CaptureEngineLocked(entry.engine)
                             : entry.kit ? CaptureKitLocked(entry.engine)
                             : entry.padParams ? CapturePadParamsLocked(entry.engine)
                             : entry.padMix ? CaptureMixLocked(entry.engine) : CaptureSequencerLocked(entry.engine);
        for (const auto &pair : entry.pads) current.pads.emplace_back(pair.first, PadAt(pair.first));
        for (const auto &pair : entry.patterns) current.patterns.emplace_back(pair.first, Pattern(entry.engine, pair.first));
        return current;
    }

    HistoryApply RestoreLocked(HistoryEntry &entry) {
        HistoryApply apply;
        apply.performed = true;
        swingOffer_ = 0;
        apply.engine = entry.engine;
        if (entry.wholePreset) {
            // The whole document swaps back (selection included); the launch
            // grids stay ours, as on any document replacing the current one.
            ClearPendingLocked();
            KeepLaunchGrids(*entry.wholePreset);
            doc_ = std::move(*entry.wholePreset);
            ++viewGeneration_;
            visibleLayer_.fill(0);
            apply.sampleSlotMask = oxo::sampler::SlotMask::All();
            apply.sequencerOn = doc_.sequencerOn;
            apply.wholePreset = true;
            RebuildLiveConfig();
            return apply;
        }
        DropPendingLocked(entry.engine);
        EngineDoc &engineDoc = doc_.engines[(std::size_t)entry.engine];
        for (auto &pair : entry.patterns) Pattern(entry.engine, pair.first) = std::move(pair.second);
        engineDoc.currentPattern = ClampPattern(entry.currentPattern);
        doc_.swingPercent = entry.swing;
        // `entry.launchGrid` is NOT restored: a user preference, not history.
        doc_.sequencerOn = entry.sequencerOn;
        for (int pad = 0; pad < kPadsPerEngine; ++pad) {
            auto &slot = engineDoc.kit.pads[(std::size_t)pad].slot;
            slot.mute = (entry.muteMask >> pad) & 1u;
            slot.solo = (entry.soloMask >> pad) & 1u;
        }
        for (int e = 0; e < kEngineCount; ++e) {
            doc_.engines[(std::size_t)e].mute = (entry.engineMuteMask >> e) & 1u;
            doc_.engines[(std::size_t)e].solo = (entry.engineSoloMask >> e) & 1u;
            doc_.engines[(std::size_t)e].levelDb = entry.engineLevelDb[(std::size_t)e];
            doc_.engines[(std::size_t)e].output = entry.engineOutput[(std::size_t)e];
            doc_.engines[(std::size_t)e].eq = entry.engineEq[(std::size_t)e];
            doc_.engines[(std::size_t)e].kit.fx = entry.kitFx[(std::size_t)e];
        }
        if (entry.padMix) {
            for (int pad = 0; pad < kPadsPerEngine; ++pad) {
                auto &slot = engineDoc.kit.pads[(std::size_t)pad].slot;
                slot.outputLevel = (*entry.padMix)[(std::size_t)pad][0];
                slot.output = (*entry.padMix)[(std::size_t)pad][1];
            }
        }
        if (entry.padParams) {
            for (int pad = 0; pad < kPadsPerEngine; ++pad) {
                (*entry.padParams)[(std::size_t)pad].Restore(engineDoc.kit.pads[(std::size_t)pad].slot);
            }
            apply.padParamsRestored = true;
        }
        if (entry.kit) {
            engineDoc.kit = std::move(*entry.kit);
            apply.sampleSlotMask |= oxo::sampler::SlotMask::OfEngine(entry.engine);
        }
        if (entry.wholeEngine) {
            engineDoc = std::move(*entry.wholeEngine);
            apply.sampleSlotMask |= oxo::sampler::SlotMask::OfEngine(entry.engine);
        }
        for (auto &pair : entry.pads) {
            PadAt(pair.first) = std::move(pair.second);
            apply.sampleSlotMask |= oxo::sampler::SlotMask::Of(pair.first);
        }
        apply.sequencerOn = doc_.sequencerOn;
        RebuildLiveConfig();
        return apply;
    }

    bool PushHistoryLocked(HistoryEntry entry, int coalesceKey) {
        const auto now = std::chrono::steady_clock::now();
        redo_.clear();
        if (historyGroup_ == HistoryGroup::kOpenWithStep && !undo_.empty()) {
            lastPush_ = now;
            return false; // merged into the gesture's step
        }
        if (coalesceKey >= 0 && !undo_.empty() && undo_.back().coalesceKey == coalesceKey
            && historyGroup_ == HistoryGroup::kClosed
            && std::chrono::duration<double>(now - lastPush_).count() < kHistoryCoalesceSeconds) {
            lastPush_ = now;
            return false; // merged into the previous step (its "before" stands)
        }
        if (historyGroup_ == HistoryGroup::kOpen) {
            historyGroup_ = HistoryGroup::kOpenWithStep;
            coalesceKey = -1; // nothing after the gesture merges into it
        }
        entry.coalesceKey = coalesceKey;
        entry.time = now;
        undo_.push_back(std::move(entry));
        lastPush_ = now;
        ++historyPushes_;
        while ((int)undo_.size() > kHistoryDepth) undo_.pop_front();
        // The newest step always survives, whatever it weighs.
        while (undo_.size() > 1 && HistoryAudioBytes() > kHistoryAudioByteLimit) undo_.pop_front();
        return true;
    }

    void ClearPendingLocked() {
        for (int &pending : pendingPattern_) pending = -1;
        pendingScene_ = -1;
    }

    // One engine's pending switch dropped (paste / initialize / undo of that
    // engine); a scene launch it was the last to wait on is over too.
    void DropPendingLocked(int engine) {
        pendingPattern_[(std::size_t)ClampEngine(engine)] = -1;
        if (std::all_of(std::begin(pendingPattern_), std::end(pendingPattern_), [](int p) { return p < 0; })) {
            pendingScene_ = -1;
        }
    }

    static int ClampScene(int scene) { return oxo::sampler::ClampInt(scene, 0, kSceneCount - 1); }

    // The pending-switch core shared by a pattern click and a scene launch:
    // records the target (or drops the pending switch when the target is
    // the playing pattern) with the grid it is armed on and the launch
    // counters at arm time. True when something visible changed.
    bool ArmPatternLocked(int e, int pattern, int gridSixteenths, std::uint32_t launchesApplied,
                          std::uint32_t launchesCancelled) {
        if (doc_.engines[(std::size_t)e].currentPattern == pattern) {
            // Back to the playing pattern: a pending switch is dropped.
            if (pendingPattern_[(std::size_t)e] < 0) return false;
            pendingPattern_[(std::size_t)e] = -1;
            return true;
        }
        pendingPattern_[(std::size_t)e] = pattern;
        pendingGridSixteenths_[(std::size_t)e] = gridSixteenths;
        launchBaseApplied_[(std::size_t)e] = launchesApplied;
        launchBaseCancelled_[(std::size_t)e] = launchesCancelled;
        return true;
    }

    bool SelectSceneLocked(int scene, const std::uint32_t *launchesApplied, const std::uint32_t *launchesCancelled) {
        scene = ClampScene(scene);
        bool changed = doc_.selectedScene != scene;
        doc_.selectedScene = scene;
        const SceneDoc &target = doc_.scenes[(std::size_t)scene];
        bool anyPending = false;
        for (int e = 0; e < kEngineCount; ++e) {
            changed = ArmPatternLocked(e, ClampPattern(target.patterns[(std::size_t)e]), doc_.sceneLaunchGridSixteenths,
                                       launchesApplied[e], launchesCancelled[e]) || changed;
            anyPending = anyPending || pendingPattern_[e] >= 0;
        }
        pendingScene_ = anyPending ? scene : -1;
        return changed;
    }

    static std::size_t EntryAudioBytes(const HistoryEntry &entry) {
        std::size_t bytes = 0;
        if (entry.kit) for (const PadDoc &pad : entry.kit->pads) bytes += pad.slot.sampleData.size();
        if (entry.wholeEngine) for (const PadDoc &pad : entry.wholeEngine->kit.pads) bytes += pad.slot.sampleData.size();
        if (entry.wholePreset) {
            for (const EngineDoc &engine : entry.wholePreset->engines) {
                for (const PadDoc &pad : engine.kit.pads) bytes += pad.slot.sampleData.size();
            }
        }
        for (const auto &pair : entry.pads) bytes += pair.second.slot.sampleData.size();
        return bytes;
    }

    std::size_t HistoryAudioBytes() const {
        std::size_t bytes = 0;
        for (const HistoryEntry &entry : undo_) bytes += EntryAudioBytes(entry);
        for (const HistoryEntry &entry : redo_) bytes += EntryAudioBytes(entry);
        return bytes;
    }

    static int ClampEngine(int engine) { return oxo::sampler::ClampInt(engine, 0, kEngineCount - 1); }
    static int ClampPattern(int pattern) { return oxo::sampler::ClampInt(pattern, 0, kPatternsPerEngine - 1); }

    PatternDoc &Pattern(int engine, int pattern) {
        return doc_.engines[(std::size_t)ClampEngine(engine)].patterns[(std::size_t)ClampPattern(pattern)];
    }

    PadLanesDoc &Lanes(int engine, int pattern, int pad) {
        return Pattern(engine, pattern).pads[(std::size_t)oxo::sampler::ClampInt(pad, 0, kPadsPerEngine - 1)];
    }

    // ---- sample files internals (mutex_ held) ----

    SampleRoots RootsLocked(const std::string &presetFolder) const {
        if (!explicitFactoryFolder_.empty()) return SampleRoots{dataFolder_, presetFolder, explicitFactoryFolder_, {}};
        const std::string factory = DefaultFactoryFolder();
        return SampleRoots{dataFolder_, presetFolder, factory, FactoryFallbackFolder(factory)};
    }

    DocumentEncodeOptions FileEncodeOptionsLocked(const std::string &presetFolder) const {
        DocumentEncodeOptions options;
        options.roots = RootsLocked(presetFolder);
        return options;
    }

    DocumentEncodeOptions ClipboardEncodeOptionsLocked() const {
        DocumentEncodeOptions options = FileEncodeOptionsLocked({});
        options.omitBackedAudio = false;
        return options;
    }

    // A persist point: consolidate when asked, then give every unbacked
    // layer a file in `$LIBRARY/User/Generated/Processed`.
    template <typename Doc>
    void PersistSamplesLocked(Doc &doc, const std::string &presetFolder, bool consolidate, const std::string &name) {
        if (consolidate && !presetFolder.empty()) {
            ConsolidateSamples(doc, ConsolidatedSamplesFolder(presetFolder, name), RootsLocked(presetFolder));
        }
        MaterializeUnbackedSamples(doc, RootsLocked(presetFolder));
    }

    // The file behind a blob that just arrived: the one it was read from
    // (`path`), else a fresh `$LIBRARY/User/Generated/Imported` file (empty when it could not
    // be written: the blob stays unbacked and travels embedded).
    // On iOS, external files (outside `$LIBRARY` / `$FACTORY`) and converted
    // blobs stay unbacked while browsing (zero files written on AUTOLOAD) and
    // materialize into `$LIBRARY/User/Generated/Imported` at the next persist point.
    std::string ImportedPathLocked(const std::vector<std::uint8_t> &wav, const std::string &path,
                                   const std::string &stem, bool &materializeToImported) const {
        const SampleRoots roots = RootsLocked({});
#if defined(__APPLE__) && TARGET_OS_IPHONE
        if (!path.empty() && FileExists(path) && IsSandboxSamplePath(path, roots)) {
            materializeToImported = false;
            return path;
        }
        materializeToImported = true;
        return {};
#else
        materializeToImported = false;
        if (!path.empty() && FileExists(path)) return path;
        return MaterializeSample(wav, roots, kImportedFolder, stem);
#endif
    }

    // ---- round-robin internals (mutex_ held) ----

    static constexpr int kLayerEditCoalesceBase = 100000; // + slot: a multi-file drop = one undo step

    static int LayerCountOf(const oxo::sampler::SamplePresetSlotDoc &s) {
        return s.sampleData.empty() ? 0 : 1 + (int)s.sampleLayers.size();
    }

    int VisibleLayerLocked(int slot) {
        const int count = LayerCountOf(PadAt(slot).slot);
        return oxo::sampler::ClampInt(visibleLayer_[(std::size_t)slot], 0, std::max(count - 1, 0));
    }

    std::string NextSampleID(int slot) {
        return "pad" + std::to_string(slot) + "-" + std::to_string(++sampleSerial_);
    }

    // The visible layer's audio + identity as the panel's one slot.
    struct LayerView {
        const std::vector<std::uint8_t> *sampleData = nullptr;
        const std::string *sampleID = nullptr;
        const std::string *samplePath = nullptr;
        const std::string *sampleHash = nullptr;
        const std::string *sourceFileName = nullptr;
        const std::string *displayFileName = nullptr;
        const bool *materializeToImported = nullptr;
    };
    static LayerView ViewOf(const oxo::sampler::SamplePresetSlotDoc &s, int layer) {
        LayerView view;
        if (layer > 0 && layer <= (int)s.sampleLayers.size()) {
            const oxo::sampler::SampleLayerDoc &l = s.sampleLayers[(std::size_t)layer - 1];
            view.sampleData = &l.sampleData;
            view.sampleID = &l.sampleID;
            view.samplePath = &l.samplePath;
            view.sampleHash = &l.sampleHash;
            view.sourceFileName = &l.sourceFileName;
            view.displayFileName = &l.displayFileName;
            view.materializeToImported = &l.materializeToImported;
        } else {
            view.sampleData = &s.sampleData;
            view.sampleID = &s.sampleID;
            view.samplePath = &s.samplePath;
            view.sampleHash = &s.sampleHash;
            view.sourceFileName = &s.sourceFileName;
            view.displayFileName = &s.displayFileName;
            view.materializeToImported = &s.materializeToImported;
        }
        return view;
    }

    // The panel handed back NEW audio for the visible layer. What file
    // stands behind it:
    //   * the same bytes as before (hash unchanged: a reload of the same
    //     take, an undo back to it) -> the layer's file stays;
    //   * `sample_path` names a file this document can read and it is not
    //     the one the layer already had -> a LOAD: that file (in place,
    //     except on iOS where paths outside `$LIBRARY`/`$FACTORY` stay
    //     unbacked until persist);
    //   * the layer had audio and the panel kept its file name -> a
    //     destructive EDIT (trim, mono, the audio editor): no file until the
    //     next persist point writes it to `$LIBRARY/User/Generated/Processed`;
    //   * anything else (a Simple slot paste, a load without a path) -> an
    //     IMPORT, written to `$LIBRARY/User/Generated/Imported` now (or at
    //     persist on iOS).
    void PanelAudioBackingLocked(const oxo::sampler::SamplePresetSlotDoc &panel, const LayerView &handed,
                                 const std::string &padName, std::string &path, std::string &hash,
                                 bool &materializeToImported) {
        const std::string newHash = Blake2b128Hex(panel.sampleData);
        if (newHash == *handed.sampleHash && !handed.samplePath->empty()) return;
        hash = newHash;
        if (!panel.samplePath.empty() && panel.samplePath != *handed.samplePath
            && ReadSampleFile(panel.samplePath).has_value()) {
#if defined(__APPLE__) && TARGET_OS_IPHONE
            if (IsSandboxSamplePath(panel.samplePath, RootsLocked({}))) {
                path = panel.samplePath;
                materializeToImported = false;
                return;
            }
#else
            path = panel.samplePath;
            materializeToImported = false;
            return;
#endif
        }
        const bool edit = !handed.sampleData->empty() && panel.sourceFileName == *handed.sourceFileName;
        if (edit) {
            path.clear();
            materializeToImported = false;
            return;
        }
#if defined(__APPLE__) && TARGET_OS_IPHONE
        path.clear();
        materializeToImported = true;
#else
        const std::string stem = panel.sourceFileName.empty() ? padName : PathStem(panel.sourceFileName);
        path = MaterializeSample(panel.sampleData, RootsLocked({}), kImportedFolder, stem);
        materializeToImported = false;
#endif
    }

    static int FrameCountOf(const std::vector<std::uint8_t> &wav) {
        if (wav.empty()) return 0;
        const std::optional<oxo::sampler::DecodedWaveSample> decoded =
            oxo::sampler::SampleWaveCodec::Decode(wav.data(), wav.size());
        return decoded ? decoded->FrameCount() : 0;
    }

    void ClearPadSlotLocked(int slot) {
        PadDoc &pad = PadAt(slot);
        PadDoc fresh = MakeDefaultPad(oxo::sampler::SlotPad(slot));
        fresh.slot.key = pad.slot.key;
        fresh.slot.channel = pad.slot.channel;
        fresh.slot.chokeGroup = pad.slot.chokeGroup;
        pad = std::move(fresh);
        visibleLayer_[(std::size_t)slot] = 0;
    }

    static bool ApplyPadParam(oxo::sampler::SamplePresetSlotDoc &slot, const PadParamSnapshot &base,
                              int param, bool isRelative, int value) {
        auto editInt = [&](int &field, int baseVal, int lo, int hi) -> bool {
            const int next = oxo::sampler::ClampInt(isRelative ? baseVal + value : value, lo, hi);
            if (field == next) return false;
            field = next;
            return true;
        };
        auto editBool = [&](bool &field, bool next) -> bool {
            if (field == next) return false;
            field = next;
            return true;
        };
        switch (param) {
            case OxoDrumsPadParamSampleGainDb: return editInt(slot.sampleGainDb, base.sampleGainDb, -12, 12);
            case OxoDrumsPadParamStartPm: return editInt(slot.sampleStartPm, base.sampleStartPm, 0, 1000);
            case OxoDrumsPadParamEndPm: return editInt(slot.sampleEndPm, base.sampleEndPm, 0, 1000);
            case OxoDrumsPadParamLoopPm: return editInt(slot.sampleLoopPm, base.sampleLoopPm, 0, 1000);
            case OxoDrumsPadParamRandomStart: return editInt(slot.randomStartPerc, base.randomStartPerc, 0, 100);
            case OxoDrumsPadParamLoopCrossfade: return editInt(slot.loopCrossfadePerc, base.loopCrossfadePerc, 0, 100);
            case OxoDrumsPadParamOctave: return editInt(slot.octave, base.octave, -2, 2);
            case OxoDrumsPadParamCoarse: return editInt(slot.coarse, base.coarse, -12, 12);
            case OxoDrumsPadParamFine: return editInt(slot.fine, base.fine, -50, 50);
            case OxoDrumsPadParamPortamento: return editInt(slot.portamentoTime, base.portamentoTime, 0, 100);
            case OxoDrumsPadParamAnalog: return editInt(slot.analog, base.analog, 0, 100);
            case OxoDrumsPadParamLfoRate: return editInt(slot.lfoRate, base.lfoRate, 0, 100);
            case OxoDrumsPadParamLfoDepth: return editInt(slot.lfoDepth, base.lfoDepth, 0, 100);
            case OxoDrumsPadParamFilterHpf: return editInt(slot.filterHpf, base.filterHpf, 0, 100);
            case OxoDrumsPadParamFilterGain: return editInt(slot.filterGain, base.filterGain, 0, 100);
            case OxoDrumsPadParamFilterLpf: return editInt(slot.filterLpf, base.filterLpf, 0, oxo::sampler::kFilterFineMax);
            case OxoDrumsPadParamFilterLpfReso: return editInt(slot.filterLpfReso, base.filterLpfReso, 0, 100);
            case OxoDrumsPadParamFilterBassComp: return editInt(slot.filterBassComp, base.filterBassComp, 0, 100);
            case OxoDrumsPadParamFilterKeyToLpf: return editInt(slot.filterKeyToLpf, base.filterKeyToLpf, 0, 100);
            case OxoDrumsPadParamFilterVelToEnv: return editInt(slot.filterVelToEnv, base.filterVelToEnv, 0, 100);
            case OxoDrumsPadParamFilterEnv: return editInt(slot.filterEnv, base.filterEnv, 0, oxo::sampler::kFilterFineMax);
            case OxoDrumsPadParamEnvAttack: return editInt(slot.envAttack, base.envAttack, 0, 100);
            case OxoDrumsPadParamEnvDecay: return editInt(slot.envDecay, base.envDecay, 0, 100);
            case OxoDrumsPadParamEnvSustain: return editInt(slot.envSustain, base.envSustain, 0, 100);
            case OxoDrumsPadParamEnvRelease: return editInt(slot.envRelease, base.envRelease, 0, 100);
            case OxoDrumsPadParamEnv2Attack: return editInt(slot.env2Attack, base.env2Attack, 0, 100);
            case OxoDrumsPadParamEnv2Decay: return editInt(slot.env2Decay, base.env2Decay, 0, 100);
            case OxoDrumsPadParamEnv2Sustain: return editInt(slot.env2Sustain, base.env2Sustain, 0, 100);
            case OxoDrumsPadParamEnv2Release: return editInt(slot.env2Release, base.env2Release, 0, 100);
            case OxoDrumsPadParamOutputSpread: return editInt(slot.outputSpread, base.outputSpread, -50, 50);
            case OxoDrumsPadParamOutputPan: return editInt(slot.outputPan, base.outputPan, 0, 100);
            case OxoDrumsPadParamOutputSampleDelay: {
                const int basePos = oxo::sampler::KnobPositionForSampleDelay(base.outputSampleDelay);
                const int maxPos = oxo::sampler::kSampleDelayKnobPositionMax;
                const int nextPos = oxo::sampler::ClampInt(isRelative ? basePos + value : value, -maxPos, maxPos);
                const int nextSamples = oxo::sampler::SampleDelayForKnobPosition(nextPos);
                if (slot.outputSampleDelay == nextSamples) return false;
                slot.outputSampleDelay = nextSamples;
                return true;
            }
            case OxoDrumsPadParamVelToLevel: return editInt(slot.velToLevel, base.velToLevel, 0, 100);
            case OxoDrumsPadParamOutputLevel: return editInt(slot.outputLevel, base.outputLevel, 0, 100);
            case OxoDrumsPadParamTrimStartRatio:
            case OxoDrumsPadParamTrimEndRatio: {
                const int len = slot.sampleLengthSmpl;
                if (len <= 1) return false;
                const int baseEnd = base.sampleEndSmpl > 0 ? oxo::sampler::ClampInt(base.sampleEndSmpl, 1, len) : len;
                const int baseStart = oxo::sampler::ClampInt(base.sampleStartSmpl, 0, std::max(baseEnd - 1, 0));
                const int deltaSmpl = (int)std::llround((double)value * (double)len / (double)OXO_DRUMS_TRIM_RATIO_SCALE);
                int nextStart = baseStart;
                int nextEnd = baseEnd;
                const int option = slot.sampleSingleCycleSmpl;
                const int waveCount = oxo::sampler::WaveCountForSlot(len, option);
                const int freeLock = oxo::sampler::SingleCycleFreeLockLength(option);
                if (waveCount > 0) {
                    const int cycle = oxo::sampler::SingleCycleFrames(option, len);
                    const int shifted = oxo::sampler::ClampInt(baseStart + deltaSmpl, 0, std::max(len - cycle, 0));
                    const int wave = oxo::sampler::ClampInt((int)std::llround((double)shifted / (double)cycle), 0, waveCount - 1);
                    nextStart = wave * cycle;
                    nextEnd = nextStart + cycle;
                } else if (freeLock > 0 && freeLock <= len) {
                    nextStart = oxo::sampler::ClampInt(baseStart + deltaSmpl, 0, std::max(len - freeLock, 0));
                    nextEnd = nextStart + freeLock;
                } else if (param == OxoDrumsPadParamTrimStartRatio) {
                    nextStart = oxo::sampler::ClampInt(baseStart + deltaSmpl, 0, std::max(baseEnd - 1, 0));
                } else {
                    nextEnd = oxo::sampler::ClampInt(baseEnd + deltaSmpl, std::min(baseStart + 1, len), len);
                }
                if (slot.sampleStartSmpl == nextStart && slot.sampleEndSmpl == nextEnd) return false;
                slot.sampleStartSmpl = nextStart;
                slot.sampleEndSmpl = nextEnd;
                return true;
            }
            case OxoDrumsPadParamLoopMode:
                return editInt(slot.loopMode, base.loopMode, oxo::sampler::kLoopModeOff, oxo::sampler::kLoopModeAlternate);
            case OxoDrumsPadParamSynthVoiceMode: {
                const int next = value != 0 ? oxo::sampler::kSynthVoiceModeMono : oxo::sampler::kSynthVoiceModePoly;
                if (slot.synthVoiceMode == next) return false;
                slot.synthVoiceMode = next;
                return true;
            }
            case OxoDrumsPadParamLfoTarget:
                return editInt(slot.lfoTarget, base.lfoTarget, 0, 4);
            case OxoDrumsPadParamFilterBypass:
                return editBool(slot.filterBypass, value != 0);
            case OxoDrumsPadParamFilterLpfSlopeDb: {
                const int next = (value == oxo::sampler::kLpfSlope18 || value == oxo::sampler::kLpfSlope12
                                  || value == oxo::sampler::kLpfSlopeBp)
                    ? value : oxo::sampler::kLpfSlope24;
                if (slot.filterLpfSlopeDb == next) return false;
                slot.filterLpfSlopeDb = next;
                return true;
            }
            case OxoDrumsPadParamFilterEnvSource:
                return editInt(slot.filterEnvSource, base.filterEnvSource, 0, 2);
            case OxoDrumsPadParamOneShot:
                return editBool(slot.oneShot, value != 0);
            case OxoDrumsPadParamChorusMode:
                return editInt(slot.chorusMode, base.chorusMode, 0, 2);
            case OxoDrumsPadParamEqOn:
                return editBool(slot.eqOn, value != 0);
            case OxoDrumsPadParamChokeGroup:
                return editInt(slot.chokeGroup, base.chokeGroup, 0, oxo::sampler::kChokeGroupCount);
            default:
                return false;
        }
    }

    PadDoc &PadAt(int slot) {
        return doc_.engines[(std::size_t)oxo::sampler::SlotEngine(slot)]
            .kit.pads[(std::size_t)oxo::sampler::SlotPad(slot)];
    }

    // The pad's MIXER SENDS (its row of its kit's `fx.sends`).
    int (&PadSendsAt(int slot))[oxo::sampler::kFxCount] {
        return doc_.engines[(std::size_t)oxo::sampler::SlotEngine(slot)].kit.fx.sends[oxo::sampler::SlotPad(slot)];
    }

    // Every round-robin layer of the pad into its kernel box: audio, or a
    // clear for the layers the pad does not have (the set is exactly what
    // the document says; a pad without audio clears all of them).
    static void LoadPadAudio(OxoDrumsAudioUnitDSPKernel &kernel, int slot,
                             const oxo::sampler::SamplePresetSlotDoc &slotDoc) {
        const int count = LayerCountOf(slotDoc);
        for (int layer = 0; layer < oxo::sampler::kMaxSampleLayers; ++layer) {
            const std::vector<std::uint8_t> *wav = layer < count ? ViewOf(slotDoc, layer).sampleData : nullptr;
            std::optional<oxo::sampler::DecodedWaveSample> decoded;
            if (wav != nullptr && !wav->empty()) decoded = oxo::sampler::SampleWaveCodec::Decode(wav->data(), wav->size());
            if (!decoded || decoded->samples.empty()) {
                kernel.clearSlotSample(slot, layer);
                continue;
            }
            kernel.loadSlotSample(slot, decoded->samples.data(), (int32_t)decoded->samples.size(),
                                  (double)decoded->sampleRate, decoded->channels, layer);
        }
    }

    std::mutex mutex_;
    PresetDoc doc_;
    // `$LIBRARY` / `$FACTORY` (SampleFiles.hpp) and what the last Load could
    // not find.
    std::string dataFolder_;
    std::string explicitFactoryFolder_; // SetFactoryFolder; empty = DefaultFactoryFolder
    SampleFileReport lastReport_;
    // Per pad, the round-robin layer the panel shows (session state, clamped
    // on read so a shrunk set never points past its end).
    std::array<int, kSlotCount> visibleLayer_ = {};
    // What SimplePresetJSON handed the panel for the visible layer's trim:
    // MergeSimplePreset restores the stored values when the panel sends
    // them back unchanged (a shorter layer's clamp must not rewrite the
    // pad's trim).
    struct HandedTrim { int slot = -1; int layer = 0; int start = 0; int end = 0; int length = 0; } handedTrim_;
    // The kernel-level view of the document (the 64-pad config buffer),
    // rebuilt on every document change and patched live by the panel.
    std::array<std::int32_t, oxo::sampler::kConfigBufferCount> liveConfig_{};
    unsigned long sampleSerial_ = 0;
    int pendingPattern_[kEngineCount] = {-1, -1, -1, -1};
    int pendingGridSixteenths_[kEngineCount] = {};
    int pendingScene_ = -1; // a scene launch some engine still waits on
    int swingOffer_ = 0;    // a loaded track's swing, offered (0 = none; session only)
    // Bumps whenever a WHOLE document replaces ours (load, host restore,
    // Initialize, undo / redo of those): the UI then adopts its sequencer view.
    std::uint64_t viewGeneration_ = 0;
    std::uint32_t launchBaseApplied_[kEngineCount] = {};
    std::uint32_t launchBaseCancelled_[kEngineCount] = {};
    std::deque<HistoryEntry> undo_;
    std::deque<HistoryEntry> redo_;
    std::chrono::steady_clock::time_point lastPush_{};
    std::uint32_t historyPushes_ = 0;
    enum class HistoryGroup { kClosed, kOpen, kOpenWithStep };
    HistoryGroup historyGroup_ = HistoryGroup::kClosed;
    std::unique_ptr<std::array<PadParamSnapshot, kPadsPerEngine>> padParamGesture_;
    int padParamGestureEngine_ = -1;
};

} // namespace drums
} // namespace oxo
