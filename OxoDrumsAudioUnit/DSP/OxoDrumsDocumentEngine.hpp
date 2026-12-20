#pragma once

// The Drums DOCUMENT side of a plugin instance, shared by the mac VST3
// (OxoDrumsVst3Engine derives from it) and the iPad AUv3 (the Swift AU owns
// one over its kernel, through C++ interop): the DocumentHost (preset of
// record + live 64-pad config), every pad / sequencer / history operation
// the editors call, the host state chunk ('OXDR' + the .oxodrums JSON +
// an editor size tail) with PRESERVE MODE, the two revision counters the
// editors poll, and the TRANSITIONAL Simple-panel blob protocol (the panel
// still speaks a one-slot Simple preset for the SELECTED pad).
//
// Threading: every method runs on a non-audio thread and takes stateMutex_;
// the kernel is only reached through its own mailboxes / atomics. Nothing
// here knows about VST3 or AudioToolbox beyond the kernel.
//
// Swift C++ interop shape (same rules as the kernel): the state lives in ONE
// heap box behind a shared_ptr so the class is copyable — Swift stores a
// copy, the AU's render side never sees it; methods take / return primitives
// and raw byte pointers (a std::string or a reference return would be
// dropped by the importer). The two-call protocol "size() encodes into a
// cache, copy() hands it out" is what the Swift side reads.

#include <algorithm>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "OxoDrumsAudioUnitDSPKernel.hpp"
#include "OxoDrumsDocumentHost.hpp"
#include "OxoDrumsPatternCommand.h"
#include "../../DrumsCore/GeistSampleLocator.hpp"
#include "../../DrumsCore/MidiImport.hpp"

// Oxo Drums's OWN chunk magic ('OXDR'): a Sample session ('OXSP') must never
// be mistaken for a Simple one (new product, no compat) and vice versa.
// Layout: [magic][version][blobLength][preset blob][editor width][height].
inline constexpr std::uint32_t kOxoDrumsHostStateMagic = 0x4F584452; // 'OXDR'
inline constexpr std::uint32_t kOxoDrumsHostStateVersion = 1;

class OxoDrumsDocumentEngine {
public:
    // `kernel` must outlive this object (the VST3 engine owns both; the AU
    // keeps its kernel and this side by side for its whole life).
    explicit OxoDrumsDocumentEngine(OxoDrumsAudioUnitDSPKernel *kernel)
        : kernel_(kernel), s_(std::make_shared<State>()) {}

    OxoDrumsAudioUnitDSPKernel &Kernel() { return *kernel_; }
    oxo::drums::DocumentHost &Document() { return *s_->document; }

    // ---- TRANSITIONAL Simple-panel blob protocol ----------------------------
    // PushPresetBlob / the blob provider hand the panel's one-slot Simple
    // preset JSON in (merged into the SELECTED pad), PresetBlobSize /
    // CopyPresetBlob hand the selected pad out as one.

    void PushPresetBlob(const std::uint8_t *bytes, int length) {
        if (bytes == nullptr || length <= 0) return;
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        s_->document->MergeSimplePreset(bytes, (std::size_t)length, s_->lastPanelMasterOutputDb);
        s_->lastPanelMasterOutputDb = s_->document->MasterOutputDb();
    }

    int PresetBlobSize() {
        SyncKernelEdits(/*includePanelSlot*/ true); // the panel (re)loads from the document
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        const std::string json = s_->document->SimplePresetJSON();
        s_->lastPanelMasterOutputDb = s_->document->MasterOutputDb();
        s_->simpleViewCache.assign(json.begin(), json.end());
        return (int)s_->simpleViewCache.size();
    }

    int CopyPresetBlob(std::uint8_t *dst, int capacity) {
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        return CopyOut(s_->simpleViewCache, dst, capacity);
    }

    // ---- TRANSITIONAL panel slot mapping -------------------------------------
    // The copied Simple panel addresses "slot 0": every slot-addressed call
    // it makes maps that to the document's SELECTED pad (a real slot index
    // passes through), and its 80-int config buffer is patched into the
    // live 64-pad one. Both adapters route the panel through these so the
    // mapping lives in one place.

    int PanelSlot(int slot) { return slot == 0 ? SelectedSlot() : slot; }

    // The panel's sample lands on the round-robin layer it shows (the
    // document catches up at MergeSimplePreset, same rule). `inPlace` = the
    // audio editor's edit (heard without a cut, kernel `loadSlotSample`).
    void PanelLoadSlotSample(int slot, const float *samples, int length, double rate, int channels, bool inPlace) {
        const int target = PanelSlot(slot);
        kernel_->loadSlotSample(target, samples, length, rate, channels, s_->document->VisibleLayer(target), inPlace);
    }

    void PanelApplyConfig(const std::int32_t *values, int count) {
        if (count == oxo::drums::DocumentHost::kSimpleBufferCount) {
            bool reportMaster = false;
            int newMaster = 0;
            void (*drumsEdit)(void *, int, int) = nullptr;
            void *drumsContext = nullptr;
            {
                std::lock_guard<std::mutex> lock(s_->stateMutex);
                const int panelMaster = oxo::sampler::ClampInt(
                    values[1], oxo::drums::kMasterOutputDbMin, oxo::drums::kMasterOutputDbMax);
                const bool masterMoved = s_->lastPanelMasterOutputDb != std::numeric_limits<int>::min()
                    && panelMaster != s_->lastPanelMasterOutputDb;
                const auto &full = s_->document->PatchSelectedPadConfig(values, masterMoved);
                kernel_->applyConfig(full.data(), (int32_t)full.size());
                if (masterMoved) {
                    s_->lastPanelMasterOutputDb = panelMaster;
                    s_->reportedDrumsParams[(std::size_t)oxo::drums::kDrumsAutoMasterOutput] = panelMaster;
                    if (s_->drumsParameterEdit != nullptr) {
                        reportMaster = true;
                        newMaster = panelMaster;
                        drumsEdit = s_->drumsParameterEdit;
                        drumsContext = s_->drumsParameterSinkContext;
                    }
                } else if (s_->lastPanelMasterOutputDb == std::numeric_limits<int>::min()) {
                    s_->lastPanelMasterOutputDb = s_->document->MasterOutputDb();
                }
            }
            if (reportMaster) drumsEdit(drumsContext, oxo::drums::kDrumsAutoMasterOutput, newMaster);
            return;
        }
        kernel_->applyConfig(values, count);
    }

    void PanelSlotPreviewNoteOn(int slot, int note) { kernel_->queueSlotPreviewNoteOn(PanelSlot(slot), note); }
    void PanelSlotPreviewNoteOff(int slot, int note) { kernel_->queueSlotPreviewNoteOff(PanelSlot(slot), note); }
    void PanelAuditionStart(int slot, int start, int end, int gainDb, bool followEditorLoop) {
        kernel_->queueAuditionStart(PanelSlot(slot), start, end, gainDb, followEditorLoop);
    }
    void PanelCaptureStart(int slot) { kernel_->queueInputCaptureStart(PanelSlot(slot)); }
    void PanelCaptureStop(int slot) { kernel_->queueInputCaptureStop(PanelSlot(slot)); }
    int PanelControlModulation(int slot, int targetCode) {
        return kernel_->controlModulationValue(PanelSlot(slot), targetCode);
    }

    // Packed ((slot * 64 + element) << 12 | value + 2048): a change on the
    // selected pad is the panel's "slot 0"; other pads' (automation echoes)
    // pass through and the panel ignores them. The PAD SENDS (kit fields the
    // panel does not hold) are skipped: SyncKernelEdits brings them, and the
    // drained queue (-1) runs it — the editors drain every poll.
    int PanelPopMidiCCChangeEvent() {
        while (true) {
            const int32_t encoded = kernel_->popMidiCCChangeEvent();
            if (encoded < 0) {
                SyncKernelEdits();
                return encoded;
            }
            const int32_t key = encoded >> 12;
            const int32_t slot = key / 64;
            if (oxo::sampler::IsPadSendMidiMapElement(key % 64)) continue;
            if (slot != (int32_t)SelectedSlot()) return encoded;
            return ((key % 64) << 12) | (encoded & 0xFFF);
        }
    }

    // The values the KERNEL applied to itself (mapped CCs, host automation,
    // their re-asserts) into the DOCUMENT, so a save / a config rebuild keeps
    // them with or without an editor (the kernel's latest-value table, not
    // the change mailbox, which drops when nobody drains). Without
    // `includePanelSlot`, an open editor's panel keeps the selected pad's
    // slot fields (it mirrors them from the mailbox, RULE U5); its sends are
    // written. Then the HOST PARAMETER mirror (VST3, `SetParameterSinks`):
    // every slot value the kernel moved, and the pad sends as the document
    // now holds them (a send changed by anything but a user edit: CC,
    // automation, undo, a load), as silent value syncs. Any non-audio thread
    // (the editor poll, the VST3 controller's timer, the host's save).
    void SyncKernelEdits(bool includePanelSlot = false, bool syncController = true) {
        std::vector<oxo::drums::DocumentHost::ElementEdit> edits;
        kernel_->drainElementEdits([&edits](int slot, int element, int value) {
            edits.push_back({slot, element, value});
        });
        std::vector<oxo::drums::DrumsAutoChange> drumsEdits;
        kernel_->drainDrumsEdits([&drumsEdits](int index, int value) {
            drumsEdits.push_back({index, value});
        });
        int sceneRequest = -1;
        while (true) {
            const int32_t s = kernel_->popSceneLaunchRequest();
            if (s < 0) break;
            sceneRequest = (int)s;
        }
        std::vector<oxo::drums::DocumentHost::ElementEdit> mirror;
        std::vector<oxo::drums::DrumsAutoChange> drumsMirror;
        void (*elementSync)(void *, int, int, int) = nullptr;
        void *elementContext = nullptr;
        void (*drumsSync)(void *, int, int) = nullptr;
        void *drumsContext = nullptr;
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            if (!edits.empty() && !s_->preservedBlob) {
                const bool panelOpen = s_->blobProviderContext != nullptr && !includePanelSlot;
                changed = s_->document->ApplyKernelElementEdits(edits, panelOpen ? SelectedSlot() : -1) || changed;
            }
            if (!drumsEdits.empty() && !s_->preservedBlob) {
                std::uint32_t patternSwitchMask = 0;
                if (s_->document->ApplyKernelDrumsEdits(drumsEdits, patternSwitchMask)) {
                    s_->lastPanelMasterOutputDb = s_->document->MasterOutputDb();
                    changed = true;
                }
                if (patternSwitchMask != 0) {
                    for (int e = 0; e < oxo::sampler::kEngineCount; ++e) {
                        if ((patternSwitchMask & (1u << (std::uint32_t)e)) == 0) continue;
                        kernel_->cancelPatternLaunch(e);
                        kernel_->applyPatternSnapshot(e, *s_->document->EngineSnapshot(e));
                        kernel_->setCurrentPattern(e, s_->document->CurrentPattern(e));
                    }
                    kernel_->setCurrentScene(s_->document->SelectedScene());
                }
            }
            if (sceneRequest >= 0 && !s_->preservedBlob) {
                std::uint32_t applied[oxo::sampler::kEngineCount];
                std::uint32_t cancelled[oxo::sampler::kEngineCount];
                for (int i = 0; i < oxo::sampler::kEngineCount; ++i) {
                    applied[i] = kernel_->launchesApplied(i);
                    cancelled[i] = kernel_->launchesCancelled(i);
                    if (s_->document->ResolvePending(i, applied[i], cancelled[i])) changed = true;
                }
                if (s_->document->SelectScene(sceneRequest, applied, cancelled)) {
                    for (int i = 0; i < oxo::sampler::kEngineCount; ++i) {
                        const int pending = s_->document->PendingPattern(i);
                        if (pending >= 0) {
                            kernel_->armPatternLaunch(i, *s_->document->PatternSnapshot(i, pending),
                                                      s_->document->PendingLaunchGrid(i));
                        } else {
                            kernel_->cancelPatternLaunch(i);
                        }
                        kernel_->setCurrentPattern(i, pending >= 0 ? pending : s_->document->CurrentPattern(i));
                    }
                    kernel_->setCurrentScene(s_->document->SelectedScene());
                    changed = true;
                }
            }
            if (syncController && s_->parameterSync != nullptr) {
                elementSync = s_->parameterSync;
                elementContext = s_->parameterSinkContext;
                for (const auto &edit : edits) {
                    if (!oxo::sampler::IsPadSendMidiMapElement(edit.element)) mirror.push_back(edit);
                }
                const auto sends = s_->document->AllPadSends();
                for (int slot = 0; slot < oxo::sampler::kSlotCount; ++slot) {
                    for (int fx = 0; fx < oxo::sampler::kFxCount; ++fx) {
                        int &reported = s_->reportedSends[(std::size_t)slot][(std::size_t)fx];
                        const int value = sends[(std::size_t)slot][(std::size_t)fx];
                        if (reported == value) continue;
                        reported = value;
                        mirror.push_back({slot, oxo::sampler::kMidiMapSendA + fx, value});
                    }
                }
            }
            if (syncController && s_->drumsParameterSync != nullptr) {
                drumsSync = s_->drumsParameterSync;
                drumsContext = s_->drumsParameterSinkContext;
                const auto values = s_->document->AllDrumsAutoParams();
                for (int index = 0; index < oxo::drums::kDrumsAutoParamCount; ++index) {
                    if (!oxo::drums::IsActiveDrumsAutoParam(index)) continue;
                    int &reported = s_->reportedDrumsParams[(std::size_t)index];
                    const int value = values[(std::size_t)index];
                    if (reported == value) continue;
                    reported = value;
                    drumsMirror.push_back({index, value});
                }
            }
        }
        if (changed) s_->documentRevision.fetch_add(1, std::memory_order_release);
        for (const auto &edit : mirror) elementSync(elementContext, edit.slot, edit.element, edit.value);
        for (const auto &edit : drumsMirror) drumsSync(drumsContext, edit.index, edit.value);
    }

    // VST3: where the element parameters go — `edit` = a USER edit the host
    // must record (a mixer SEND knob, PatternEdit), `sync` = a silent value
    // (SyncKernelEdits). Real slot indexes. nullptr = no host parameters (AU).
    void SetParameterSinks(void *context, void (*edit)(void *, int, int, int), void (*sync)(void *, int, int, int)) {
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        s_->parameterSinkContext = context;
        s_->parameterEdit = edit;
        s_->parameterSync = sync;
    }

    void SetDrumsParameterSinks(void *context, void (*edit)(void *, int, int), void (*sync)(void *, int, int)) {
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        s_->drumsParameterSinkContext = context;
        s_->drumsParameterEdit = edit;
        s_->drumsParameterSync = sync;
    }

    // The panel knows one slot: a take that landed on the selected pad is
    // its "slot 0"; one on another pad (selection moved mid-take) is reported
    // as is and dropped by the panel — the kernel plays it.
    int PanelDequeueFinishedCaptureSlotIndex() {
        const int32_t slot = kernel_->dequeueFinishedCaptureSlotIndex();
        return slot >= 0 && slot == (int32_t)SelectedSlot() ? 0 : slot;
    }

    // ---- the Drums document (Presets load / save, any non-audio thread) ----

    // Loads a Drums document (preset / kit / pad, see DocumentHost::Load) and
    // pushes what changed into the kernel. Success leaves preserve mode and
    // bumps the restored generation, so an open editor re-reads its view.
    // Returns the DecodeStatus as an int (0 ok, 1 newer version, 2
    // malformed, 3 wrong kind) — the Swift side reads it that way.
    // `presetFolder` = the folder of the file the bytes came from (its
    // `$PRESET` sample refs hang from it); empty / null for a clipboard.
    int LoadDocumentBytes(const std::uint8_t *bytes, int length, const char *presetFolder = nullptr) {
        return (int)LoadDocument(bytes, length, presetFolder != nullptr ? std::string(presetFolder) : std::string());
    }

    // `$LIBRARY` of the sample refs (SampleFiles.hpp) = the library root: the
    // iPad AU's app-group container; the mac computes its own default and
    // the editor re-states it (a Library location change).
    void SetSampleDataFolder(const char *folder) {
        if (folder == nullptr) return;
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        s_->document->SetDataFolder(folder);
    }

    // `$FACTORY` of the sample refs: the iPad appex's `Resources/Oxo Factory`;
    // the desktop default is the installed library (DefaultFactoryFolder).
    void SetSampleFactoryFolder(const char *folder) {
        if (folder == nullptr) return;
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        s_->document->SetFactoryFolder(folder);
    }

    // Desktop: picks the process's `$FACTORY` again (the editors' Browser
    // relist), true when it changed. Every instance follows: DocumentHost
    // reads it at each use.
    bool RepickSampleFactoryFolder() { return oxo::drums::RepickDefaultFactoryFolder(); }

    // `padEvents`: Paste pad w/ events (DocumentHost::Load).
    oxo::drums::DecodeStatus LoadDocument(const std::uint8_t *bytes, int length, const std::string &presetFolder = {},
                                          bool padEvents = false) {
        if (bytes == nullptr || length <= 0) return oxo::drums::DecodeStatus::kMalformed;
        std::unique_lock<std::mutex> lock(s_->stateMutex);
        const oxo::drums::DocumentHost::LoadResult result =
            s_->document->Load(bytes, (std::size_t)length, presetFolder, true, padEvents);
        return FinishLoad(result, std::move(lock));
    }

    // A TRACK into track `targetEngine` (-1 = the selected one): a `.oxdtrack`
    // (`sourceEngine` ignored), track `sourceEngine` of a `.oxd` preset
    // (DocumentHost::LoadTrack), or engine `sourceEngine` of a `.geist`
    // preset (the XML text: converted here, samples looked up under
    // `presetFolder`; the ones not found join the missing report). Same
    // status ints as LoadDocumentBytes.
    int LoadTrackBytes(const std::uint8_t *bytes, int length, const char *presetFolder, int sourceEngine,
                       int targetEngine) {
        if (bytes == nullptr || length <= 0) return (int)oxo::drums::DecodeStatus::kMalformed;
        const std::string folder = presetFolder != nullptr ? std::string(presetFolder) : std::string();
        if (LooksLikeXml(bytes, length)) {
            const int target = targetEngine >= 0 ? targetEngine : SelectedSlot() / oxo::sampler::kPadsPerEngine;
            oxo::geist::ImportReport report;
            std::optional<oxo::drums::EngineDoc> engine = oxo::geist::ConvertGeistEngine(
                std::string((const char *)bytes, (std::size_t)length), folder, sourceEngine, target, report);
            if (!engine) return (int)oxo::drums::DecodeStatus::kWrongKind;
            std::vector<std::string> missing = report.missingSamples;
            missing.insert(missing.end(), report.unsupportedSamples.begin(), report.unsupportedSamples.end());
            std::unique_lock<std::mutex> lock(s_->stateMutex);
            const oxo::drums::DocumentHost::LoadResult result =
                s_->document->LoadEngine(std::move(*engine), target, folder, missing);
            return (int)FinishLoad(result, std::move(lock));
        }
        std::unique_lock<std::mutex> lock(s_->stateMutex);
        const oxo::drums::DocumentHost::LoadResult result = s_->document->LoadTrack(
            bytes, (std::size_t)length, folder, sourceEngine, targetEngine);
        return (int)FinishLoad(result, std::move(lock));
    }

    // A preset's tracks for the Browser's import menu: a `.oxd`'s
    // (oxo::drums::PresetTrackList, [{"name", "empty"} x4]) or a `.geist`'s
    // engines (oxo::geist::GeistEngineList, x8, "" = unnamed) as JSON into
    // the document cache (copyDocumentBlob reads it), "[]" for anything else.
    int TrackListSize(const std::uint8_t *bytes, int length) {
        nlohmann::json list = nlohmann::json::array();
        if (bytes != nullptr && length > 0) {
            const std::string text((const char *)bytes, (std::size_t)length);
            if (LooksLikeXml(bytes, length)) {
                list = oxo::geist::GeistEngineListOf(text);
            } else if (std::optional<nlohmann::json> parsed = oxo::drums::ParseDocument(text)) {
                list = oxo::drums::PresetTrackList(*parsed);
            }
        }
        const std::string text = list.dump();
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        s_->documentCache.assign(text.begin(), text.end());
        return (int)s_->documentCache.size();
    }

private:
    // A document decoded in memory (the Geist importer), see DocumentHost::
    // LoadPreset / LoadKit / LoadPad. C++-only (rvalue of a C++-only type).
    oxo::drums::DecodeStatus LoadGeistDocument(oxo::geist::GeistDocument &&doc) {
        std::unique_lock<std::mutex> lock(s_->stateMutex);
        oxo::drums::DocumentHost::LoadResult result;
        switch (doc.kind) {
            case oxo::geist::GeistFileKind::kPreset: result = s_->document->LoadPreset(std::move(*doc.preset)); break;
            case oxo::geist::GeistFileKind::kKit: result = s_->document->LoadKit(std::move(*doc.kit)); break;
            case oxo::geist::GeistFileKind::kPad: result = s_->document->LoadPad(std::move(*doc.pad)); break;
            default: return oxo::drums::DecodeStatus::kWrongKind;
        }
        return FinishLoad(result, std::move(lock));
    }

    // The second half of a load, `lock` = stateMutex held: pushes the change
    // into the kernel, then bumps the revision counters (lock released).
    oxo::drums::DecodeStatus FinishLoad(const oxo::drums::DocumentHost::LoadResult &result,
                                        std::unique_lock<std::mutex> lock) {
        if (result.status != oxo::drums::DecodeStatus::kSuccess) return result.status;
        s_->preservedBlob = false;
        s_->presetBlob.clear();
        if (result.patterns) {
            for (int e = 0; e < oxo::sampler::kEngineCount; ++e) kernel_->cancelPatternLaunch(e);
        }
        s_->document->ApplyToKernel(*kernel_, result.sampleSlotMask, result.patterns);
        // A preset starts on the next bar's step 1 (a kit / track / pad
        // keeps the running phase).
        if (result.kind == oxo::drums::DocumentKind::kPreset) kernel_->armResyncIfPlaying();
        lock.unlock();
        SyncUiSlot();
        s_->documentRevision.fetch_add(1, std::memory_order_release);
        s_->restoredBlobGeneration.fetch_add(1, std::memory_order_release);
        return result.status;
    }

public:

    // A Geist file (.geist / .geistkit / .geistpad, DrumsCore/GeistImport.hpp)
    // converted and loaded like the matching Drums document (preset replaces
    // all, kit -> selected engine, pad -> selected pad). Samples not at their
    // recorded path are looked up by name under the file's folder. Leaves a
    // report JSON in the document cache and returns its size:
    // {"status": 0 ok / 1 unreadable / 2 not a Geist file / 3 load failed,
    //  "kind": "preset" | "kit" | "pad", "folder": the file's folder,
    //  "missing": [sample file names not found],
    //  "unsupported": [sample file names found but unreadable, e.g. .rx2]}.
    int ImportGeistFile(const char *path) {
        using nlohmann::json;
        json out;
        out["status"] = 1;
        out["missing"] = json::array();
        out["unsupported"] = json::array();
        std::string kind;
        if (path != nullptr && *path != '\0') {
            const std::string file = path;
            out["folder"] = oxo::geist::ParentFolder(file);
            oxo::geist::ImportReport report;
            std::optional<oxo::geist::GeistDocument> converted = oxo::geist::ConvertGeistDocumentAt(file, report);
            if (!converted) {
                out["status"] = oxo::geist::ReadFileBytes(file) ? 2 : 1;
            } else {
                kind = converted->kind == oxo::geist::GeistFileKind::kPreset ? "preset"
                     : converted->kind == oxo::geist::GeistFileKind::kKit ? "kit" : "pad";
                const oxo::drums::DecodeStatus status = LoadGeistDocument(std::move(*converted));
                out["status"] = status == oxo::drums::DecodeStatus::kSuccess ? 0 : 3;
                out["missing"] = report.missingSamples;
                out["unsupported"] = report.unsupportedSamples;
            }
        }
        out["kind"] = kind;
        const std::string text = out.dump();
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        s_->documentCache.assign(text.begin(), text.end());
        return (int)s_->documentCache.size();
    }

    // The document as a .oxodrums file: size first (encodes), then copy.
    // `presetFolder` = where the file goes (sample refs tokenize against
    // it; a persist point: unbacked audio is written, see DocumentHost::
    // EncodePresetJSON), `consolidate` = copy every sample beside it.
    int DocumentBlobSize(const char *presetFolder = nullptr, bool consolidate = false) {
        ResolvePendingLaunches();
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        const std::string json = s_->document->EncodePresetJSON(
            presetFolder != nullptr ? std::string(presetFolder) : std::string(), consolidate);
        s_->documentCache.assign(json.begin(), json.end());
        return (int)s_->documentCache.size();
    }

    // EXPORT (DocumentHost::ExportPresetJSON): `bytes` NULL = the current
    // preset, else a preset file read from `sourceFolder`; its samples are
    // copied into `<exportFolder>/<name>.samples`. Size first (0 = failed),
    // then CopyDocumentBlob. The document is not touched.
    int ExportPresetSize(const std::uint8_t *bytes, int length, const char *sourceFolder, const char *exportFolder,
                         const char *name) {
        if (bytes == nullptr) ResolvePendingLaunches();
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        const std::string json = s_->document->ExportPresetJSON(
            bytes != nullptr && length > 0 ? std::string((const char *)bytes, (std::size_t)length) : std::string(),
            sourceFolder != nullptr ? std::string(sourceFolder) : std::string(),
            exportFolder != nullptr ? std::string(exportFolder) : std::string(),
            name != nullptr ? std::string(name) : std::string());
        s_->documentCache.assign(json.begin(), json.end());
        return (int)s_->documentCache.size();
    }

    int CopyDocumentBlob(std::uint8_t *dst, int capacity) {
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        return CopyOut(s_->documentCache, dst, capacity);
    }

    int SelectedSlot() { return s_->document->SelectedSlotIndex(); }

    // The kernel's own copy of the selection (render thread reads it), with
    // the round-robin layer the panel shows.
    void SyncUiSlot() {
        const int slot = SelectedSlot();
        kernel_->setUiSlot((int32_t)slot, (int32_t)s_->document->VisibleLayer(slot));
    }

    // ---- pads (Drums UI) -----------------------------------------------------
    // Two revision counters drive the editor's polls: `DocumentRevision`
    // bumps on ANY document change (the Drums store re-reads its summary),
    // `RestoredBlobGeneration` only when the SELECTED pad's slot changed
    // (the Simple panel reloads its one-slot view).

    std::uint64_t DocumentRevision() const { return s_->documentRevision.load(std::memory_order_acquire); }

    // Bumped on every setState restore / selected-pad change: the editor
    // bridge compares it to know when to reload the panel's pad.
    std::uint64_t RestoredBlobGeneration() const {
        return s_->restoredBlobGeneration.load(std::memory_order_acquire);
    }

    int SummarySize() {
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        const std::string json = s_->document->SummaryJSON();
        s_->lastPanelMasterOutputDb = s_->document->MasterOutputDb();
        s_->summaryCache.assign(json.begin(), json.end());
        return (int)s_->summaryCache.size();
    }

    int CopySummary(std::uint8_t *dst, int capacity) {
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        return CopyOut(s_->summaryCache, dst, capacity);
    }

    // The editor pushes the panel's preset (PushPresetBlob) BEFORE selecting,
    // so the old pad keeps its edits; the new pad then arrives through the
    // restore poll.
    void SetSelectedPad(int engine, int pad) {
        bool moved = false;
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            moved = s_->document->SetSelectedPad(engine, pad);
        }
        if (!moved) return;
        SyncUiSlot();
        s_->documentRevision.fetch_add(1, std::memory_order_release);
        s_->restoredBlobGeneration.fetch_add(1, std::memory_order_release);
    }

    // The sequencer's zoom / pan (saved with the preset). Called per ruler
    // move: no revision bump, the UI already shows it.
    void SetSequencerView(double zoom, double center) {
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        s_->document->SetSequencerView(zoom, center);
    }

    void ClearPad(int slot) {
        oxo::sampler::SlotMask mask;
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            mask = s_->document->ClearPad(slot);
            if (mask.Any()) s_->document->ApplyToKernel(*kernel_, mask, false);
        }
        NotePadEdit(mask);
    }

    // Replaces the pad's audio, clearing any round-robin layers
    // (DocumentHost::LoadPadSample); the pad's next trigger plays it.
    void LoadPadSample(int slot, const std::uint8_t *wav, int length, const char *name) {
        LayerEdit(slot, [&](oxo::drums::DocumentHost &document) {
            return document.LoadPadSample(slot, wav, (std::size_t)std::max(length, 0),
                                          name != nullptr ? std::string(name) : std::string());
        });
    }

    // A FILE dropped on a pad, referenced in place (DocumentHost::
    // LoadPadSampleFile). Returns 0 when the document cannot read it (the
    // caller converts and falls back to LoadPadSample). `append` = a new
    // round-robin layer (subsequent files of a multi-file drop).
    int LoadPadSampleFile(int slot, const char *path, bool append) {
        if (path == nullptr || *path == '\0') return 0;
        const std::string file = path;
        bool loaded = false;
        LayerEdit(slot, [&](oxo::drums::DocumentHost &document) {
            const oxo::sampler::SlotMask mask = append ? document.AddPadSampleLayerFile(slot, file)
                                                       : document.LoadPadSampleFile(slot, file);
            loaded = mask.Any();
            return mask;
        });
        return loaded ? 1 : 0;
    }

    // ---- ROUND-ROBIN layers (DocumentHost "ROUND-ROBIN layers") ----

    // The panel's layer menu: show `layer`, and make it the pad's next
    // trigger. The panel reloads its view (generation bump) when it moved.
    void SetPadVisibleLayer(int slot, int layer) {
        bool moved = false;
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            moved = s_->document->SetVisibleLayer(slot, layer);
        }
        kernel_->setUiSlot((int32_t)SelectedSlot(), (int32_t)s_->document->VisibleLayer(SelectedSlot()),
                           slot == SelectedSlot());
        if (moved) NotePadEdit(oxo::sampler::SlotMask::Of(slot));
    }

    void AddPadSampleLayer(int slot, const std::uint8_t *wav, int length, const char *name) {
        LayerEdit(slot, [&](oxo::drums::DocumentHost &document) {
            return document.AddPadSampleLayer(slot, wav, (std::size_t)std::max(length, 0),
                                              name != nullptr ? std::string(name) : std::string());
        });
    }

    void RemovePadSampleLayer(int slot, int layer) {
        LayerEdit(slot, [&](oxo::drums::DocumentHost &document) { return document.RemovePadSampleLayer(slot, layer); });
    }

    void ClearPadSampleLayers(int slot) {
        LayerEdit(slot, [&](oxo::drums::DocumentHost &document) { return document.ClearPadSampleLayers(slot); });
    }

    // The browser's load-free PREVIEW: a WAV blob decoded here and played by
    // the kernel's audition path from its own preview sample (no pad touched).
    void PreviewSample(const std::uint8_t *wav, int length) {
        if (wav == nullptr || length <= 0) return;
        const std::optional<oxo::sampler::DecodedWaveSample> decoded =
            oxo::sampler::SampleWaveCodec::Decode(wav, (std::size_t)length);
        if (!decoded || decoded->samples.empty()) return;
        kernel_->loadPreviewSample(decoded->samples.data(), (int32_t)decoded->samples.size(),
                                   (double)decoded->sampleRate, decoded->channels);
        kernel_->queueAuditionStart(oxo::sampler::kPreviewSlot, 0, decoded->FrameCount(), 0);
    }

    void SwapPads(int a, int b) {
        oxo::sampler::SlotMask mask;
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            mask = s_->document->SwapPads(a, b);
            if (mask.Any()) s_->document->ApplyToKernel(*kernel_, mask, false);
        }
        NotePadEdit(mask);
    }

    void CopyPad(int from, int to) {
        oxo::sampler::SlotMask mask;
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            mask = s_->document->CopyPad(from, to);
            if (mask.Any()) s_->document->ApplyToKernel(*kernel_, mask, false);
        }
        NotePadEdit(mask);
    }

    // Menu INITIALIZE: a fresh instance's document, everything re-pushed.
    void InitializeDocument() {
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            s_->document->Initialize();
            s_->preservedBlob = false;
            s_->presetBlob.clear();
            for (int e = 0; e < oxo::sampler::kEngineCount; ++e) kernel_->cancelPatternLaunch(e);
            s_->document->ApplyToKernel(*kernel_, oxo::sampler::SlotMask::All(), true);
        }
        SyncUiSlot();
        s_->documentRevision.fetch_add(1, std::memory_order_release);
        s_->restoredBlobGeneration.fetch_add(1, std::memory_order_release);
    }

    bool DocumentIsDefault() { return s_->document->IsDefault(); }

    // Engine menu / top menu INITIALIZE (undoable, one step), `scope` =
    // oxo::drums::EngineInitScope: the whole track (pads, patterns, name,
    // channel, M / S back to a fresh instance's), its sequencer (patterns)
    // or its kit (pads).
    void InitializeEngine(int engine, int scope) {
        const bool kit = scope != oxo::drums::kEngineInitSequencer;
        const bool patterns = scope != oxo::drums::kEngineInitKit;
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            if (!s_->document->InitializeEngine(engine, scope)) return;
            if (patterns) kernel_->cancelPatternLaunch(engine);
            s_->document->ApplyToKernel(*kernel_, kit ? oxo::sampler::SlotMask::OfEngine(engine) : oxo::sampler::SlotMask{},
                                        patterns);
        }
        if (!kit) {
            s_->documentRevision.fetch_add(1, std::memory_order_release);
            return;
        }
        SyncUiSlot();
        NotePadEdit(oxo::sampler::SlotMask::OfEngine(engine));
    }

    void RenameEngine(int engine, const char *name) {
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            if (!s_->document->RenameEngine(engine, name != nullptr ? std::string(name) : std::string())) return;
        }
        s_->documentRevision.fetch_add(1, std::memory_order_release);
    }

    void RenameKit(int engine, const char *name) {
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            if (!s_->document->RenameKit(engine, name != nullptr ? std::string(name) : std::string())) return;
        }
        s_->documentRevision.fetch_add(1, std::memory_order_release);
    }

    // The scene dialog's rename (its pattern init goes through PatternEdit).
    void RenameScene(int scene, const char *name) {
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            if (!s_->document->RenameScene(scene, name != nullptr ? std::string(name) : std::string())) return;
        }
        s_->documentRevision.fetch_add(1, std::memory_order_release);
    }

    // A TRACK FILE (`.oxdtrack`) when `presetFolder` names its folder
    // (persist point, optional consolidation, `name` = the typed name), the
    // track clipboard otherwise.
    int EngineDocumentSize(int engine, const char *presetFolder = nullptr, bool consolidate = false,
                           const char *name = nullptr) {
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        const std::string json = s_->document->EncodeEngineJSON(
            engine, presetFolder != nullptr ? std::string(presetFolder) : std::string(), consolidate,
            name != nullptr ? std::string(name) : std::string());
        s_->documentCache.assign(json.begin(), json.end());
        if (presetFolder != nullptr) s_->documentRevision.fetch_add(1, std::memory_order_release); // the track's name may have changed
        return (int)s_->documentCache.size();
    }

    void SetPadChokeGroup(int slot, int group) {
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            if (!s_->document->SetPadChokeGroup(slot, group)) return;
            s_->document->ApplyToKernel(*kernel_, {}, false);
        }
        NotePadEdit(oxo::sampler::SlotMask::Of(slot));
    }

    void RenamePad(int slot, const char *name) {
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            if (!s_->document->RenamePad(slot, name != nullptr ? std::string(name) : std::string())) return;
        }
        s_->documentRevision.fetch_add(1, std::memory_order_release);
    }

    // ---- sequencer (Drums UI) -----------------------------------------------

    int PatternDocumentSize(int engine) {
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        const std::string json = s_->document->PatternJSON(engine);
        s_->documentCache.assign(json.begin(), json.end());
        return (int)s_->documentCache.size();
    }

    // The sequencer CLIPBOARDS (OxoDrumsSequencerClipboard): pattern
    // `pattern` of `engine`, or pad `pad`'s events in it, or pad `pad` with
    // its events in it, as the clipboard document into the document cache
    // (copyDocumentBlob reads it).
    int SequencerClipboardSize(int engine, int kind, int pattern, int pad) {
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        if (kind == OxoDrumsClipboardMidiFile) { // the pattern as a MIDI file (MidiExport.hpp)
            s_->documentCache = s_->document->PatternMidi(engine, pattern);
            return (int)s_->documentCache.size();
        }
        const std::string json = kind == OxoDrumsClipboardPadEvents
            ? s_->document->PadEventsClipboardJSON(engine, pattern, pad)
            : kind == OxoDrumsClipboardPadWithEvents ? s_->document->PadWithEventsClipboardJSON(engine, pattern, pad)
            : s_->document->PatternClipboardJSON(engine, pattern);
        s_->documentCache.assign(json.begin(), json.end());
        return (int)s_->documentCache.size();
    }

    // Their PASTE into the same place (`pattern` = the one shown: the
    // events' relative entries land there): one undo step, the engine's
    // snapshot pushed when a written pattern plays (re-armed when it is the
    // pending one). DecodeStatus ints (kWrongKind = the other clipboard / not
    // one). A pad w/ events is a PAD load into the SELECTED pad (the caller
    // selects `pad` first; `engine` / `pattern` unused: its track's current
    // pattern), see DocumentHost::Load's `padEvents`. A MIDI FILE replaces
    // pattern `pattern` (MidiImport.hpp): OxoDrumsMidiImportResult packing.
    int PasteSequencerClipboard(int engine, int kind, int pattern, int pad, const std::uint8_t *bytes, int length) {
        using oxo::drums::DecodeStatus;
        const bool midi = kind == OxoDrumsClipboardMidiFile;
        if (bytes == nullptr || length <= 0) {
            return midi ? (int)oxo::drums::MidiImportStatus::kNotMidi : (int)DecodeStatus::kMalformed;
        }
        if (kind == OxoDrumsClipboardPadWithEvents) return (int)LoadDocument(bytes, length, {}, true);
        engine = oxo::sampler::ClampInt(engine, 0, oxo::sampler::kEngineCount - 1);
        pattern = oxo::sampler::ClampInt(pattern, 0, oxo::drums::kPatternsPerEngine - 1);
        oxo::drums::PatternDoc patternDoc;
        std::vector<oxo::drums::PadEventsDoc> events;
        int result = 0;
        if (midi) {
            oxo::drums::MidiImportResult imported =
                oxo::drums::ImportMidiPattern(bytes, (std::size_t)length, s_->document->PadKeys(engine), pattern);
            if (imported.status != oxo::drums::MidiImportStatus::kSuccess) return (int)imported.status;
            patternDoc = std::move(imported.pattern);
            result = OxoDrumsMidiImportResult(0, imported.skippedRange + imported.skippedLength);
        } else {
            const std::optional<nlohmann::json> parsed =
                oxo::drums::ParseDocument(std::string((const char *)bytes, (std::size_t)length));
            if (!parsed) return (int)DecodeStatus::kMalformed;
            const DecodeStatus status = kind == OxoDrumsClipboardPadEvents
                ? oxo::drums::DecodePadEventsDocument(*parsed, events)
                : oxo::drums::DecodePatternDocument(*parsed, patternDoc, pattern);
            if (status != DecodeStatus::kSuccess) return (int)status;
        }
        const std::vector<int> written =
            kind == OxoDrumsClipboardPadEvents ? oxo::drums::PadEventsPatterns(events, pattern) : std::vector<int>{pattern};
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            FlushDeferredPushesLocked();
            oxo::drums::DocumentHost &doc = *s_->document;
            oxo::drums::DocumentHost::HistoryEntry before = doc.CaptureSequencerState(engine, written);
            changed = kind == OxoDrumsClipboardPadEvents ? doc.SetPadEvents(engine, pattern, pad, events)
                                                         : doc.SetPattern(engine, pattern, std::move(patternDoc));
            if (changed) {
                doc.PushHistory(std::move(before), -1);
                OxoDrumsAudioUnitDSPKernel &kernel = *kernel_;
                const int pending = doc.PendingPattern(engine);
                const bool pendingWritten = std::find(written.begin(), written.end(), pending) != written.end();
                if (pending >= 0 && pendingWritten) {
                    kernel.armPatternLaunch(engine, *doc.PatternSnapshot(engine, pending), doc.PendingLaunchGrid(engine));
                }
                const int current = doc.CurrentPattern(engine);
                if (std::find(written.begin(), written.end(), current) != written.end()) {
                    kernel.applyPatternSnapshot(engine, *doc.EngineSnapshot(engine));
                }
            }
        }
        if (changed) s_->documentRevision.fetch_add(1, std::memory_order_release);
        return result;
    }

    // One pattern command (OxoDrumsPatternCommand.h).
    // Returns bit 0 = the document changed, bit 1 = a NEW undo step was
    // pushed (coalesced edits change the document without one).
    int PatternEdit(int engine, int command, int a, int b, int c, int d, int e) {
        using oxo::drums::DocumentHost;
        if (command == OxoDrumsPatternEditGroup) {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            FlushDeferredPushesLocked();
            if (a == OxoDrumsEditGroupBegin) {
                s_->document->BeginHistoryGroup();
                s_->editGroupOpen = true;
            } else if (a == OxoDrumsEditGroupEnd) {
                s_->document->EndHistoryGroup();
                s_->editGroupOpen = false;
            }
            return 0;
        }
        if (command == OxoDrumsPatternPadsParamGesture) {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            FlushDeferredPushesLocked();
            if (a == 0) {
                s_->document->BeginPadParamGesture(engine);
                s_->editGroupOpen = true;
            } else {
                s_->document->EndPadParamGesture();
                s_->editGroupOpen = false;
            }
            return 0;
        }
        if (command == OxoDrumsPatternClearPads) {
            oxo::sampler::SlotMask mask;
            {
                std::lock_guard<std::mutex> lock(s_->stateMutex);
                mask = s_->document->ClearPads(engine, (std::uint16_t)(a & 0xFFFF));
                if (mask.Any()) s_->document->ApplyToKernel(*kernel_, mask, false);
            }
            if (mask.Any()) {
                NotePadEdit(mask);
                return 3;
            }
            return 0;
        }
        bool changed = false;
        bool pushedStep = false;
        bool pushEngine = false;   // the engine's playing pattern changed: SetConfig
        bool pushAll = false;      // every engine (swing)
        bool launch = false;       // a pattern switch: ArmLaunch
        bool launchAll = false;    // a scene switch: every engine's pending re-armed / cancelled
        oxo::drums::DocumentHost::ElementEdit userParameterEdit{-1, 0, 0}; // a mixer SEND knob
        oxo::drums::DrumsAutoChange userDrumsEdit{-1, 0}; // mixer / FX / swing / pattern / scene
        void (*elementEditSink)(void *, int, int, int) = nullptr;
        void *elementEditContext = nullptr;
        void (*drumsEditSink)(void *, int, int) = nullptr;
        void *drumsEditContext = nullptr;
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            DocumentHost &doc = *s_->document;
            OxoDrumsAudioUnitDSPKernel &kernel = *kernel_;
            auto reportDrumsUserEdit = [&](int index, int value) {
                if (!oxo::drums::IsActiveDrumsAutoParam(index)) return;
                value = oxo::drums::ClampDrumsAutoParam(index, value);
                s_->reportedDrumsParams[(std::size_t)index] = value;
                if (s_->drumsParameterEdit != nullptr) {
                    userDrumsEdit = {index, value};
                    drumsEditSink = s_->drumsParameterEdit;
                    drumsEditContext = s_->drumsParameterSinkContext;
                }
            };
            const int current = doc.CurrentPattern(engine);
            auto edited = [&](int pattern) { pushEngine = pattern == current || pattern < 0; };
            // The kernel's launch counters of every engine (a scene arms them all).
            std::uint32_t applied[oxo::sampler::kEngineCount];
            std::uint32_t cancelled[oxo::sampler::kEngineCount];
            for (int i = 0; i < oxo::sampler::kEngineCount; ++i) {
                applied[i] = kernel.launchesApplied(i);
                cancelled[i] = kernel.launchesCancelled(i);
            }
            // Arms (or cancels) the kernel launch of every engine from the
            // document's pending state after a scene command.
            auto syncLaunches = [&]() {
                for (int i = 0; i < oxo::sampler::kEngineCount; ++i) {
                    const int pending = doc.PendingPattern(i);
                    if (pending >= 0) kernel.armPatternLaunch(i, *doc.PatternSnapshot(i, pending), doc.PendingLaunchGrid(i));
                    else kernel.cancelPatternLaunch(i);
                }
            };
            // HISTORY: the state the command is about to touch, captured
            // first; pushed only when the edit changed something. Drags
            // (steps, swing) coalesce on (command, engine, pattern).
            // On the heap: an entry is ~55 KB and every `before = Capture...`
            // would be its own stack temporary at -O0 (iOS main thread: 1 MB).
            std::unique_ptr<DocumentHost::HistoryEntry> before;
            auto captureSequencer = [&](std::initializer_list<int> patterns) {
                before.reset(new DocumentHost::HistoryEntry(doc.CaptureSequencerState(engine, patterns)));
            };
            int coalesceKey = -1;
            // Inside a gesture whose step is already pushed, a cell edit
            // needs no capture (it merges) nor an immediate snapshot push.
            const bool grouped = s_->editGroupOpen
                && (command == OxoDrumsPatternSetStep || command == OxoDrumsPatternSetNote);
            const bool groupHasStep = grouped && doc.HistoryGroupHasStep();
            switch (groupHasStep ? -1 : command) {
                case OxoDrumsPatternSetStep:
                case OxoDrumsPatternSetNote: // coalesces WITH SetStep (a live take = one step)
                case OxoDrumsPatternSetLaneSmooth:
                case OxoDrumsPatternSetPadChord: {
                    const int key = command == OxoDrumsPatternSetNote ? (int)OxoDrumsPatternSetStep : command;
                    captureSequencer({a});
                    coalesceKey = (key * 8 + engine) * 32 + oxo::sampler::ClampInt(a, 0, 31);
                    break;
                }
                case OxoDrumsPatternSetLaneLastStep:
                case OxoDrumsPatternSetPatternLastStep:
                case OxoDrumsPatternSetResolution:
                case OxoDrumsPatternSetDirection:
                case OxoDrumsPatternClear:
                case OxoDrumsPatternShift:
                case OxoDrumsPatternDouble:
                case OxoDrumsPatternHalve:
                case OxoDrumsPatternResetLane:
                    captureSequencer({a}); break;
                case OxoDrumsPatternCopy:
                    captureSequencer({b}); break;
                case OxoDrumsPatternSwap:
                    captureSequencer({a, b}); break;
                case OxoDrumsPatternSetSequencerOn:
                case OxoDrumsPatternSetLaunchGrid:
                case OxoDrumsPatternSetPadMute:
                case OxoDrumsPatternSetPadSolo:
                case OxoDrumsPatternSetEngineMute:
                case OxoDrumsPatternSetEngineSolo:
                case OxoDrumsPatternSetEngineOutput:
                    captureSequencer({}); break;
                case OxoDrumsPatternSetPadMix:
                    before.reset(new DocumentHost::HistoryEntry(doc.CaptureMixState(engine)));
                    coalesceKey = (command * 8 + engine) * 2 + (b != 0 ? 1 : 0);
                    break;
                case OxoDrumsPatternSetSwing:
                case OxoDrumsPatternSetEngineLevel:
                    captureSequencer({});
                    coalesceKey = command * 8 + engine;
                    break;
                case OxoDrumsPatternSetEngineEq:
                case OxoDrumsPatternSetEngineEqBand:
                case OxoDrumsPatternSetEngineEqLowCut:
                    captureSequencer({});
                    coalesceKey = OxoDrumsPatternSetEngineEq * 8 + engine; // the EQ's two commands = one drag
                    break;
                case OxoDrumsPatternSetPadSend:
                    captureSequencer({});
                    coalesceKey = (command * 8 + engine) * 4 + oxo::sampler::ClampInt(b, 0, 3);
                    break;
                case OxoDrumsPatternSetDelayEq:
                case OxoDrumsPatternSetDelayEqBand:
                case OxoDrumsPatternSetDelayEqLowCut:
                    captureSequencer({});
                    coalesceKey = OxoDrumsPatternSetDelayEq * 8 + engine; // one drag, like the track EQ's
                    break;
                case OxoDrumsPatternSetKitFx:
                    captureSequencer({});
                    coalesceKey = ((command * 8 + engine) * 4 + oxo::sampler::ClampInt(a, 0, 3)) * 16
                        + oxo::sampler::ClampInt(b, 0, 15);
                    break;
                case OxoDrumsPatternEditPadsParam:
                    before.reset(new DocumentHost::HistoryEntry(doc.CapturePadParamsState(engine)));
                    coalesceKey = (c == OxoDrumsPadParamRelativeNudge)
                        ? (command * 8 + engine) * 64 + oxo::sampler::ClampInt(b, 0, 63)
                        : -1;
                    break;
                default:
                    break;
            }
            switch (command) {
                case OxoDrumsPatternSetStep:
                    changed = doc.SetStep(engine, a, b, c, d, e); edited(a); break;
                case OxoDrumsPatternSetNote:
                    changed = doc.SetNote(engine, a, b, c, d);
                    if (e != 0) {
                        changed = doc.RecordPlayedNote(engine, a, b, c, OxoDrumsPlayedNoteMode(e), OxoDrumsPlayedNoteValue(e))
                            || changed;
                    }
                    edited(a);
                    break;
                case OxoDrumsPatternSetLaneSmooth:
                    changed = doc.SetLaneSmooth(engine, a, b, c, d); edited(a); break;
                case OxoDrumsPatternSetPadChord:
                    changed = doc.SetPadChord(engine, a, b, c, d); edited(a); break;
                case OxoDrumsPatternSetLaneLastStep:
                    changed = doc.SetLaneLastStep(engine, a, b, c, d); edited(a); break;
                case OxoDrumsPatternSetPatternLastStep:
                    changed = doc.SetPatternLastStep(engine, a, b); edited(a); break;
                case OxoDrumsPatternSetResolution:
                    changed = doc.SetPatternResolution(engine, a, b); edited(a); break;
                case OxoDrumsPatternSetDirection:
                    changed = doc.SetPatternDirection(engine, a, b); edited(a); break;
                case OxoDrumsPatternSelect:
                    // PENDING until the sequencer switches (ResolvePendingLaunches);
                    // the kernel is armed with the TARGET pattern's snapshot.
                    changed = doc.SelectPattern(engine, a, kernel.launchesApplied(engine),
                                                kernel.launchesCancelled(engine));
                    if (changed) {
                        const int pending = doc.PendingPattern(engine);
                        if (pending >= 0) launch = true;
                        else kernel.cancelPatternLaunch(engine); // back to the playing pattern
                        const int target = pending >= 0 ? pending : doc.CurrentPattern(engine);
                        kernel.setCurrentPattern(engine, target);
                        reportDrumsUserEdit(oxo::drums::DrumsAutoTrackIndex(engine, oxo::drums::kDrumsTrackFieldPattern), target);
                    }
                    break;
                case OxoDrumsPatternCopy:
                    changed = doc.CopyPattern(engine, a, b); edited(b); break;
                case OxoDrumsPatternSwap:
                    changed = doc.SwapPattern(engine, a, b); pushEngine = a == current || b == current; break;
                case OxoDrumsPatternClear:
                    changed = doc.ClearPattern(engine, a); edited(a); break;
                case OxoDrumsPatternShift:
                    changed = doc.ShiftPattern(engine, a, b); edited(a); break;
                case OxoDrumsPatternDouble:
                    changed = doc.DoublePattern(engine, a); edited(a); break;
                case OxoDrumsPatternHalve:
                    changed = doc.HalvePattern(engine, a); edited(a); break;
                case OxoDrumsPatternSetSwing:
                    changed = doc.SetSwing(a); pushAll = changed;
                    if (changed) reportDrumsUserEdit(oxo::drums::kDrumsAutoSwing, a);
                    break;
                case OxoDrumsPatternSetSequencerOn:
                    changed = doc.SetSequencerOn(a != 0);
                    if (changed) kernel.setSequencerEnabled(a != 0);
                    break;
                case OxoDrumsPatternSetLaunchGrid:
                    changed = doc.SetLaunchGrid(a); break;
                case OxoDrumsPatternResync:
                    kernel.armResync(); break;
                case OxoDrumsPatternSetPadMute:
                    changed = doc.SetPadMute(oxo::sampler::SlotIndexFor(engine, a), b != 0);
                    if (changed) doc.ApplyToKernel(kernel, {}, false);
                    break;
                case OxoDrumsPatternSetPadSolo:
                    changed = doc.SetPadSolo(oxo::sampler::SlotIndexFor(engine, a), b != 0);
                    if (changed) doc.ApplyToKernel(kernel, {}, false);
                    break;
                case OxoDrumsPatternSetEngineMute:
                    changed = doc.SetEngineMute(engine, a != 0);
                    if (changed) {
                        doc.ApplyToKernel(kernel, {}, false);
                        reportDrumsUserEdit(oxo::drums::DrumsAutoTrackIndex(engine, oxo::drums::kDrumsTrackFieldMute), a != 0 ? 1 : 0);
                    }
                    break;
                case OxoDrumsPatternSetEngineSolo:
                    changed = doc.SetEngineSolo(engine, a != 0);
                    if (changed) {
                        doc.ApplyToKernel(kernel, {}, false);
                        reportDrumsUserEdit(oxo::drums::DrumsAutoTrackIndex(engine, oxo::drums::kDrumsTrackFieldSolo), a != 0 ? 1 : 0);
                    }
                    break;
                case OxoDrumsPatternSetEngineLevel:
                    changed = doc.SetEngineLevel(engine, a);
                    if (changed) {
                        doc.ApplyToKernel(kernel, {}, false);
                        reportDrumsUserEdit(oxo::drums::DrumsAutoTrackIndex(engine, oxo::drums::kDrumsTrackFieldLevel), a);
                    }
                    break;
                case OxoDrumsPatternSetEngineOutput:
                    changed = doc.SetEngineOutput(engine, a);
                    if (changed) doc.ApplyToKernel(kernel, {}, false);
                    break;
                case OxoDrumsPatternSetPadMix:
                    changed = doc.SetPadMix(oxo::sampler::SlotIndexFor(engine, a), b, c);
                    if (changed) doc.ApplyToKernel(kernel, {}, false);
                    break;
                case OxoDrumsPatternSetEngineEq:
                    changed = doc.SetEngineEq(engine, a != 0, b, c, d);
                    if (changed) doc.ApplyToKernel(kernel, {}, false);
                    break;
                case OxoDrumsPatternSetEngineEqBand:
                    changed = doc.SetEngineEqBand(engine, a, b != 0, c, d, e);
                    if (changed) doc.ApplyToKernel(kernel, {}, false);
                    break;
                case OxoDrumsPatternSetEngineEqLowCut:
                    changed = doc.SetEngineEqLowCut(engine, a != 0, b);
                    if (changed) doc.ApplyToKernel(kernel, {}, false);
                    break;
                case OxoDrumsPatternSetPadSend:
                    changed = doc.SetPadSend(oxo::sampler::SlotIndexFor(engine, a), b, c);
                    if (changed) {
                        doc.ApplyToKernel(kernel, {}, false);
                        // A USER edit: the host records it (after the lock).
                        if (s_->parameterEdit != nullptr && b >= 0 && b < oxo::sampler::kFxCount) {
                            const int slot = oxo::sampler::SlotIndexFor(engine, a);
                            const int value = doc.AllPadSends()[(std::size_t)slot][(std::size_t)b];
                            s_->reportedSends[(std::size_t)slot][(std::size_t)b] = value;
                            userParameterEdit = {slot, oxo::sampler::kMidiMapSendA + b, value};
                            elementEditSink = s_->parameterEdit;
                            elementEditContext = s_->parameterSinkContext;
                        }
                    }
                    break;
                case OxoDrumsPatternSetKitFx:
                    changed = doc.SetKitFx(engine, a, b, c);
                    if (changed) {
                        doc.ApplyToKernel(kernel, {}, false);
                        reportDrumsUserEdit(oxo::drums::DrumsAutoKitFxIndex(engine, a, b), c);
                    }
                    break;
                case OxoDrumsPatternSetDelayEq:
                    changed = doc.SetDelayEq(engine, a != 0, b, c, d);
                    if (changed) doc.ApplyToKernel(kernel, {}, false);
                    break;
                case OxoDrumsPatternSetDelayEqBand:
                    changed = doc.SetDelayEqBand(engine, a, b != 0, c, d, e);
                    if (changed) doc.ApplyToKernel(kernel, {}, false);
                    break;
                case OxoDrumsPatternSetDelayEqLowCut:
                    changed = doc.SetDelayEqLowCut(engine, a != 0, b);
                    if (changed) doc.ApplyToKernel(kernel, {}, false);
                    break;
                case OxoDrumsPatternSetEqAnalyzerTrack:
                    kernel.setAnalyzerTrack(a == 2 ? oxo::sampler::kEngineCount + engine : a != 0 ? engine : -1); break;
                case OxoDrumsPatternResetLane:
                    changed = doc.ResetLane(engine, a, b, c); edited(a); break;
                // SCENES (preset-level, not undoable — like pattern selection).
                case OxoDrumsPatternSelectScene:
                    changed = doc.SelectScene(a, applied, cancelled); launchAll = changed;
                    if (changed) {
                        const int scene = doc.SelectedScene();
                        kernel.setCurrentScene(scene);
                        for (int i = 0; i < oxo::sampler::kEngineCount; ++i) {
                            const int pending = doc.PendingPattern(i);
                            kernel.setCurrentPattern(i, pending >= 0 ? pending : doc.CurrentPattern(i));
                        }
                        reportDrumsUserEdit(oxo::drums::kDrumsAutoScene, scene);
                    }
                    break;
                case OxoDrumsPatternCopyScene:
                    changed = doc.CopyScene(a, b); break;
                case OxoDrumsPatternSwapScene:
                    changed = doc.SwapScene(a, b); break;
                case OxoDrumsPatternSetScenePatterns:
                    changed = doc.SetScenePatterns(a, b, applied, cancelled); launchAll = changed; break;
                case OxoDrumsPatternSetSceneLaunchGrid:
                    changed = doc.SetSceneLaunchGrid(a); break;
                case OxoDrumsPatternDismissSwingOffer:
                    changed = doc.DismissSwingOffer(); break;
                case OxoDrumsPatternDismissMissingSamples:
                    changed = doc.DismissMissingSamples(); break;
                case OxoDrumsPatternEditPadsParam:
                    changed = doc.EditPadsParam(engine, (std::uint16_t)(a & 0xFFFF), b, c, d);
                    if (changed) doc.ApplyToKernel(kernel, {}, false);
                    break;
                default:
                    break;
            }
            if (changed && before) pushedStep = doc.PushHistory(std::move(*before), coalesceKey);
            if (changed && grouped) {
                s_->deferredPush[engine] = s_->deferredPush[engine] || pushEngine;
                s_->deferredRearm[engine] = s_->deferredRearm[engine] || a == doc.PendingPattern(engine);
            } else if (changed) {
                // An edit of the PENDING pattern: re-arm so the switch lands
                // with the edit (same boundary, no cancellation counted).
                auto rearmPending = [&](int eng) {
                    const int pending = doc.PendingPattern(eng);
                    if (pending >= 0) kernel.armPatternLaunch(eng, *doc.PatternSnapshot(eng, pending), doc.PendingLaunchGrid(eng));
                };
                const bool patternCommand = (command <= OxoDrumsPatternHalve && command != OxoDrumsPatternSelect)
                    || command == OxoDrumsPatternResetLane || command == OxoDrumsPatternSetNote;
                if (pushAll) {
                    for (int i = 0; i < oxo::sampler::kEngineCount; ++i) rearmPending(i);
                } else if (patternCommand && (a == doc.PendingPattern(engine)
                           || ((command == OxoDrumsPatternCopy || command == OxoDrumsPatternSwap)
                               && b == doc.PendingPattern(engine)))) {
                    rearmPending(engine);
                }
                if (pushAll) {
                    for (int i = 0; i < oxo::sampler::kEngineCount; ++i) kernel.applyPatternSnapshot(i, *doc.EngineSnapshot(i));
                } else if (launchAll) {
                    syncLaunches();
                } else if (launch) {
                    kernel.armPatternLaunch(engine, *doc.PatternSnapshot(engine, doc.PendingPattern(engine)),
                                            doc.PendingLaunchGrid(engine));
                } else if (pushEngine) {
                    kernel.applyPatternSnapshot(engine, *doc.EngineSnapshot(engine));
                }
            }
        }
        if (changed) s_->documentRevision.fetch_add(1, std::memory_order_release);
        if (userParameterEdit.slot >= 0) {
            elementEditSink(elementEditContext, userParameterEdit.slot, userParameterEdit.element,
                            userParameterEdit.value);
        }
        if (userDrumsEdit.index >= 0) {
            drumsEditSink(drumsEditContext, userDrumsEdit.index, userDrumsEdit.value);
        }
        return (changed ? 1 : 0) | (pushedStep ? 2 : 0);
    }

    // LIVE STEP RECORD: the kernel's quantized pad hits become GATE notes
    // of the engine's current pattern (history: coalesced like a drag); a
    // held hit's LENGTH updates (it grows while held, the release sets it)
    // re-write the same note.
    // Called from the editor's poll. Returns true when a step was written.
    bool DrainRecordedHits() {
        bool wrote = false;
        OxoDrumsAudioUnitDSPKernel::RecordedHit hit;
        while (kernel_->popRecordedHit(hit)) {
            const int pattern = s_->document->CurrentPattern(hit.engine);
            const int step = s_->document->GateLaneStep(hit.engine, hit.pad, (long long)hit.globalStep);
            const int played = hit.playMode != oxo::drums::kPadPlayOff ? OxoDrumsPlayedNote(hit.playMode, hit.playValue) : 0;
            wrote = (PatternEdit(hit.engine, OxoDrumsPatternSetNote, pattern, hit.pad, step, std::max(hit.length, 1), played) & 1) != 0
                || wrote;
        }
        return wrote;
    }

    // PENDING pattern switches (Oxo Steps' model, see DocumentHost::
    // SelectPattern): the document's current pattern follows the ENGINE.
    // Called from the editor's poll (30 Hz) and before every document read
    // (headless: getState), so `current_pattern` is right whoever asks.
    // Returns true when a switch was committed or dropped (revision bumped).
    bool ResolvePendingLaunches() {
        bool changed = false;
        for (int e = 0; e < oxo::sampler::kEngineCount; ++e) {
            if (s_->document->ResolvePending(e, kernel_->launchesApplied(e), kernel_->launchesCancelled(e))) {
                kernel_->setCurrentPattern(e, s_->document->CurrentPattern(e));
                changed = true;
            }
        }
        if (changed) s_->documentRevision.fetch_add(1, std::memory_order_release);
        return changed;
    }

    // ---- document history (see DocumentHost "HISTORY") ----------------------
    // Undo / redo of the engine-side steps: the touched patterns, the
    // engine's sequencer fields, a kit / pad. Everything the step could have
    // moved is re-pushed: every engine's snapshot (swing is preset-wide), the
    // sequencer flag, the audio of a restored kit / pad and the config.
    int HistoryUndoDepth() { return s_->document->UndoDepth(); }
    int HistoryPushCount() { return (int)s_->document->HistoryPushCount(); }
    bool HistoryCanRedo() { return s_->document->CanRedo(); }

    bool HistoryUndo() { return ApplyHistory(s_->document->Undo()); }
    bool HistoryRedo() { return ApplyHistory(s_->document->Redo()); }

    // A pad FILE when `presetFolder` names its folder (persist point,
    // optional consolidation), the pad clipboard otherwise.
    int PadDocumentSize(int slot, const char *presetFolder = nullptr, bool consolidate = false,
                        const char *name = nullptr) {
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        const std::string json = s_->document->EncodePadJSON(
            slot, presetFolder != nullptr ? std::string(presetFolder) : std::string(), consolidate,
            name != nullptr ? std::string(name) : std::string());
        s_->documentCache.assign(json.begin(), json.end());
        if (presetFolder != nullptr) s_->documentRevision.fetch_add(1, std::memory_order_release); // the pad's name may have changed
        return (int)s_->documentCache.size();
    }

    // A kit FILE when `presetFolder` names its folder (persist point,
    // optional consolidation), the kit clipboard otherwise.
    int KitDocumentSize(int engine, const char *presetFolder = nullptr, bool consolidate = false,
                        const char *name = nullptr) {
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        const std::string json = s_->document->EncodeKitJSON(
            engine, presetFolder != nullptr ? std::string(presetFolder) : std::string(), consolidate,
            name != nullptr ? std::string(name) : std::string());
        s_->documentCache.assign(json.begin(), json.end());
        s_->documentRevision.fetch_add(1, std::memory_order_release); // the kit's name may have changed
        return (int)s_->documentCache.size();
    }

    // While an editor is open, the panel's blob is pulled lazily at save time
    // (encoding megabytes of base64 on every edit would be far too slow).
    void SetBlobProvider(void *context,
                         int32_t (*size)(void *),
                         int32_t (*copy)(void *, std::uint8_t *, int32_t)) {
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        s_->blobProviderContext = context;
        s_->blobProviderSize = size;
        s_->blobProviderCopy = copy;
    }

    // ---- editor size tail (the VST3's window; the AU never sets it) --------
    void SetLastEditorSize(double width, double height) {
        s_->lastEditorWidth = width;
        s_->lastEditorHeight = height;
    }
    bool GetLastEditorSize(double &width, double &height) const {
        if (s_->lastEditorWidth <= 0.0 || s_->lastEditorHeight <= 0.0) return false;
        width = s_->lastEditorWidth;
        height = s_->lastEditorHeight;
        return true;
    }

    // Per-instance session theme library id (host state only, never in .oxd files).
    void SetSessionThemeId(const char *id) {
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        s_->sessionThemeId = id != nullptr ? id : "";
    }

    int SessionThemeIdSize() const {
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        return (int)s_->sessionThemeId.size();
    }

    int CopySessionThemeId(std::uint8_t *dst, int capacity) const {
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        if (dst == nullptr || capacity <= 0 || s_->sessionThemeId.empty()) return 0;
        const int n = std::min((int)s_->sessionThemeId.size(), capacity);
        std::memcpy(dst, s_->sessionThemeId.data(), (std::size_t)n);
        return n;
    }

    // ---- host state chunk -----------------------------------------------------
    // Little-endian words: [magic][version][blobLength][blob bytes][w][h][themeLen][theme bytes].
    void SaveHostState(std::vector<std::uint8_t> &out) {
        out.clear();
        ResolvePendingLaunches();
        SyncKernelEdits();
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        std::vector<std::uint8_t> encoded;
        if (!s_->preservedBlob) {
            // An open editor: pull its live Simple preset and merge it into
            // the selected pad before encoding.
            if (s_->blobProviderContext != nullptr && s_->blobProviderSize != nullptr
                && s_->blobProviderCopy != nullptr) {
                const int32_t size = s_->blobProviderSize(s_->blobProviderContext);
                if (size > 0) {
                    std::vector<std::uint8_t> simple((std::size_t)size);
                    const int32_t copied = s_->blobProviderCopy(s_->blobProviderContext, simple.data(), size);
                    if (copied > 0) {
                        s_->document->MergeSimplePreset(simple.data(), (std::size_t)copied, s_->lastPanelMasterOutputDb);
                        s_->lastPanelMasterOutputDb = s_->document->MasterOutputDb();
                    }
                }
            }
            const std::string json = s_->document->EncodePresetJSON();
            encoded.assign(json.begin(), json.end());
        }
        const std::vector<std::uint8_t> &blob = s_->preservedBlob ? s_->presetBlob : encoded;
        auto push32 = [&out](std::uint32_t value) {
            out.push_back((std::uint8_t)(value & 0xFF));
            out.push_back((std::uint8_t)((value >> 8) & 0xFF));
            out.push_back((std::uint8_t)((value >> 16) & 0xFF));
            out.push_back((std::uint8_t)((value >> 24) & 0xFF));
        };
        push32(kOxoDrumsHostStateMagic);
        push32(kOxoDrumsHostStateVersion);
        push32((std::uint32_t)blob.size());
        out.insert(out.end(), blob.begin(), blob.end());
        // Editor window SIZE tail ([width][height], 0 = unknown).
        // Deliberately NOT in the document blob: a preset must never resize
        // the window, and the AU has no business with a VST3 window. Only
        // the size — the POSITION stays the host's call, so a session opened
        // on a smaller display cannot place the window off-screen.
        push32(s_->lastEditorWidth > 0.0 ? (std::uint32_t)std::lround(s_->lastEditorWidth) : 0);
        push32(s_->lastEditorHeight > 0.0 ? (std::uint32_t)std::lround(s_->lastEditorHeight) : 0);
        // Per-instance session theme library id tail ([length][UTF-8 bytes]):
        // kept outside the .oxd document blob so presets never carry a theme.
        push32((std::uint32_t)s_->sessionThemeId.size());
        out.insert(out.end(), s_->sessionThemeId.begin(), s_->sessionThemeId.end());
    }

    // Swift-facing pair: size (encodes into the document cache) then copy.
    int HostStateSize() {
        std::vector<std::uint8_t> out;
        SaveHostState(out);
        std::lock_guard<std::mutex> lock(s_->stateMutex);
        s_->documentCache = std::move(out);
        return (int)s_->documentCache.size();
    }

    bool LoadHostState(const std::uint8_t *bytes, std::size_t length) {
        if (bytes == nullptr || length < 12) return false;
        auto read32 = [bytes](std::size_t offset) -> std::uint32_t {
            return (std::uint32_t)bytes[offset]
                | ((std::uint32_t)bytes[offset + 1] << 8)
                | ((std::uint32_t)bytes[offset + 2] << 16)
                | ((std::uint32_t)bytes[offset + 3] << 24);
        };
        if (read32(0) != kOxoDrumsHostStateMagic) return false;
        const std::uint32_t blobLength = read32(8);
        if (12 + (std::size_t)blobLength > length) return false;
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            s_->presetBlob.assign(bytes + 12, bytes + 12 + blobLength);
            // Headless restore: the session plays without the editor ever
            // opening. Anything that is not a Drums preset stays preserved.
            const oxo::drums::DocumentHost::LoadResult result =
                s_->document->Load(s_->presetBlob.data(), s_->presetBlob.size(), {}, /*undoable*/ false);
            s_->preservedBlob = !(result.status == oxo::drums::DecodeStatus::kSuccess
                                  && result.kind == oxo::drums::DocumentKind::kPreset);
            if (!s_->preservedBlob) {
                s_->presetBlob.clear();
                s_->document->ApplyToKernel(*kernel_, oxo::sampler::SlotMask::All(), true);
            }
        }
        SyncUiSlot();
        s_->documentRevision.fetch_add(1, std::memory_order_release);
        std::size_t cursor = 12 + (std::size_t)blobLength;
        // Editor window size tail (absent in chunks saved before it existed).
        if (cursor + 8 <= length) {
            const std::uint32_t width = read32(cursor);
            const std::uint32_t height = read32(cursor + 4);
            if (width > 0 && height > 0) SetLastEditorSize((double)width, (double)height);
            cursor += 8;
        }
        // Session theme library id tail (absent in older chunks).
        std::string restoredThemeId;
        if (cursor + 4 <= length) {
            const std::uint32_t themeLen = read32(cursor);
            cursor += 4;
            if (cursor + themeLen <= length) {
                restoredThemeId.assign(reinterpret_cast<const char *>(bytes + cursor), themeLen);
            }
        }
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            s_->sessionThemeId = std::move(restoredThemeId);
        }
        s_->restoredBlobGeneration.fetch_add(1, std::memory_order_release);
        return true;
    }

    bool LoadHostStateBytes(const std::uint8_t *bytes, int length) {
        return length > 0 && LoadHostState(bytes, (std::size_t)length);
    }

    // True while an undecodable host chunk is being echoed back verbatim.
    bool IsPreservingHostState() const { return s_->preservedBlob; }

protected:
    bool ApplyHistory(oxo::drums::DocumentHost::HistoryApply apply) {
        if (!apply.performed) return false;
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            // The restored pattern plays, no pending switch.
            if (apply.wholePreset) {
                for (int e = 0; e < oxo::sampler::kEngineCount; ++e) kernel_->cancelPatternLaunch(e);
            } else {
                kernel_->cancelPatternLaunch(apply.engine);
            }
            s_->document->ApplyToKernel(*kernel_, apply.sampleSlotMask, true);
            kernel_->setSequencerEnabled(apply.sequencerOn);
        }
        if (apply.wholePreset) SyncUiSlot(); // the selection came back with the document
        s_->documentRevision.fetch_add(1, std::memory_order_release);
        if (apply.sampleSlotMask.Any()) NotePadEdit(apply.sampleSlotMask);
        return true;
    }

    // A round-robin edit of one pad: the document, its audio into the
    // kernel, the UI layer in step (the visible layer may have moved).
    template <typename Edit>
    void LayerEdit(int slot, Edit edit) {
        oxo::sampler::SlotMask mask;
        {
            std::lock_guard<std::mutex> lock(s_->stateMutex);
            mask = edit(*s_->document);
            if (mask.Any()) s_->document->ApplyToKernel(*kernel_, mask, false);
        }
        if (mask.None()) return;
        if (slot == SelectedSlot()) {
            kernel_->setUiSlot((int32_t)slot, (int32_t)s_->document->VisibleLayer(slot), true);
        }
        NotePadEdit(mask);
    }

    // A pad edit landed: every editor refreshes; the Simple panel only when
    // its (selected) pad was touched.
    void NotePadEdit(const oxo::sampler::SlotMask &slotMask) {
        if (slotMask.None()) return;
        s_->documentRevision.fetch_add(1, std::memory_order_release);
        if (slotMask.Test(SelectedSlot())) {
            s_->restoredBlobGeneration.fetch_add(1, std::memory_order_release);
        }
    }

    // A Geist file is XML (its first non-blank byte is '<'); every Drums
    // document is JSON.
    static bool LooksLikeXml(const std::uint8_t *bytes, int length) {
        for (int i = 0; i < length; ++i) {
            const unsigned char c = bytes[i];
            if (c == 0xEF || c == 0xBB || c == 0xBF || std::isspace(c)) continue; // UTF-8 BOM, blanks
            return c == '<';
        }
        return false;
    }

    static int CopyOut(const std::vector<std::uint8_t> &source, std::uint8_t *dst, int capacity) {
        if (dst == nullptr || capacity <= 0 || source.empty()) return 0;
        const int copyCount = std::min((int)source.size(), capacity);
        std::memcpy(dst, source.data(), (std::size_t)copyCount);
        return copyCount;
    }

    std::mutex &StateMutex() { return s_->stateMutex; }

private:
    struct State {
        std::unique_ptr<oxo::drums::DocumentHost> document = std::make_unique<oxo::drums::DocumentHost>();
        std::mutex stateMutex;
        // Preserve mode: the undecodable host chunk, echoed verbatim (else empty).
        std::vector<std::uint8_t> presetBlob;
        bool preservedBlob = false;
        std::vector<std::uint8_t> simpleViewCache;
        std::vector<std::uint8_t> documentCache;
        std::vector<std::uint8_t> summaryCache;
        std::atomic<std::uint64_t> documentRevision{0};
        std::atomic<std::uint64_t> restoredBlobGeneration{0};
        void *blobProviderContext = nullptr;
        int32_t (*blobProviderSize)(void *) = nullptr;
        int32_t (*blobProviderCopy)(void *, std::uint8_t *, int32_t) = nullptr;
        double lastEditorWidth = 0.0;
        double lastEditorHeight = 0.0;
        std::string sessionThemeId;
        // Host parameter sinks (SetParameterSinks) and the pad sends they
        // were last told (INT_MIN = never: the first sync states them all).
        void *parameterSinkContext = nullptr;
        void (*parameterEdit)(void *, int, int, int) = nullptr;
        void (*parameterSync)(void *, int, int, int) = nullptr;
        std::array<std::array<int, oxo::sampler::kFxCount>, oxo::sampler::kSlotCount> reportedSends = MakeUnreportedSends();
        void *drumsParameterSinkContext = nullptr;
        void (*drumsParameterEdit)(void *, int, int) = nullptr;
        void (*drumsParameterSync)(void *, int, int) = nullptr;
        std::array<int, oxo::drums::kDrumsAutoParamCount> reportedDrumsParams = MakeUnreportedDrumsParams();
        int lastPanelMasterOutputDb = std::numeric_limits<int>::min();
        // EditGroup (a sequencer mouse gesture): SetStep's snapshot pushes
        // wait for the next flush / end.
        bool editGroupOpen = false;
        bool deferredPush[oxo::sampler::kEngineCount] = {};
        bool deferredRearm[oxo::sampler::kEngineCount] = {};
    };

    static std::array<std::array<int, oxo::sampler::kFxCount>, oxo::sampler::kSlotCount> MakeUnreportedSends() {
        std::array<std::array<int, oxo::sampler::kFxCount>, oxo::sampler::kSlotCount> sends{};
        for (auto &pad : sends) pad.fill(std::numeric_limits<int>::min());
        return sends;
    }

    static std::array<int, oxo::drums::kDrumsAutoParamCount> MakeUnreportedDrumsParams() {
        std::array<int, oxo::drums::kDrumsAutoParamCount> values{};
        values.fill(std::numeric_limits<int>::min());
        return values;
    }

    // Under stateMutex: the snapshot pushes an open EditGroup held back.
    void FlushDeferredPushesLocked() {
        oxo::drums::DocumentHost &doc = *s_->document;
        for (int i = 0; i < oxo::sampler::kEngineCount; ++i) {
            const int pending = doc.PendingPattern(i);
            if (s_->deferredRearm[i] && pending >= 0) {
                kernel_->armPatternLaunch(i, *doc.PatternSnapshot(i, pending), doc.PendingLaunchGrid(i));
            }
            if (s_->deferredPush[i]) kernel_->applyPatternSnapshot(i, *doc.EngineSnapshot(i));
            s_->deferredPush[i] = false;
            s_->deferredRearm[i] = false;
        }
    }

    OxoDrumsAudioUnitDSPKernel *kernel_;
    std::shared_ptr<State> s_;
};
