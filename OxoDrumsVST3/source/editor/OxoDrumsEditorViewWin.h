#pragma once

#include "../OxoDrumsVst3Engine.h"
#include "EngineCore/SamplePresetCodec.hpp"
#include "OxoWinAudioEditor.h"
#include "OxoWinDrumsBrowser.h"
#include "OxoWinDrumsLayout.h"
#include "OxoWinDrumsMixer.h"
#include "OxoWinDrumsModel.h"
#include "OxoWinDrumsPads.h"
#include "OxoWinDrumsSequencer.h"
#include "OxoWinEq.h"
#include "OxoWinStorage.h"
#include "OxoWinSimpleUi.h"
#include "OxoWinTheme.h"
#include "OxoWinUi.h"
#include "OxoWinUpdateCheck.h"
#if defined(__linux__)
#include "OxoLinuxPlatform.h"
#include "OxoLinuxXdnd.h"
#include "vstgui/lib/platform/iplatformframe.h"
#endif
#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"
#include "public.sdk/source/vst/vstguieditor.h"
#include "vstgui/lib/controls/ctextedit.h"

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace oxo {
namespace vst3 {

class OxoDrumsVst3Engine;

// VSTGUI-based editor for Windows (and optionally mac, via the Cocoa backend,
// as a dev shortcut). Mirrors the mac SwiftUI editor's C++ contract:
// a CPluginView that opens a CFrame and talks to the engine through
// OxoVst3EngineHooks. Theme + custom controls live in OxoWinUi.h.
//
// OXO DRUMS: the 1360 x 853 Drums canvas (OxoWinDrumsLayout.h) — the Drums
// top bar with the ENGINE TABS, the BROWSER, the SCENE BAR, the SEQUENCER,
// the PADS and the Oxo Simple PANEL (Simple's 1024 x 335 canvas at 100 %,
// offset to `DL::kSimpleOrigin`). The panel half is Oxo Simple's Windows
// editor: its model (`samplePreset_`) is the SELECTED PAD handed out by the
// engine as a one-slot Simple preset (`presetBlobSize` / `copyPresetBlob`),
// pushed back with `pushPresetBlob` BEFORE every document edit that rebuilds
// the kernel's config (`PushPresetBlobNow`, the mac bridge's rule) and
// re-adopted whenever the engine bumps `restoredBlobGeneration` (a pad
// selection, a load, undo). The Drums half (`drums_`) is the engine's
// SUMMARY + the selected engine's current PATTERN, re-read on every
// `documentRevision` bump; its edits are hooks into the engine.
class OxoDrumsEditorViewWin : public Steinberg::Vst::VSTGUIEditor,
                                public VSTGUI::IControlListener,
                                public oxo::vst3::winui::IReadoutListener,
                                public oxo::vst3::winui::IMultiPadControlListener,
                                public VSTGUI::IKeyboardHook,
                                public Steinberg::IPlugViewContentScaleSupport {
public:
    explicit OxoDrumsEditorViewWin(Steinberg::Vst::EditController* controller,
                                     OxoDrumsVst3Engine* engine);

    // DPI: without this interface a high-DPI host bitmap-stretches the
    // 96-dpi rendering (pixelated everything). The layout stays in DESIGN
    // units; `rect` (the host window) is design * contentScale_, and the
    // CFrame maps between the two via setZoom. VSTGUIEditor does NOT
    // implement it (only vstgui's VST3Editor does), hence the mirror here.
    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID iid,
                                                 void** obj) SMTG_OVERRIDE;
    Steinberg::uint32 PLUGIN_API addRef() SMTG_OVERRIDE { return VSTGUIEditor::addRef(); }
    Steinberg::uint32 PLUGIN_API release() SMTG_OVERRIDE { return VSTGUIEditor::release(); }
    Steinberg::tresult PLUGIN_API setContentScaleFactor(ScaleFactor factor) SMTG_OVERRIDE;

    // Steinberg::Vst::VSTGUIEditor
    bool PLUGIN_API open(void* parent,
                         const VSTGUI::PlatformType& platformType) SMTG_OVERRIDE;
    void PLUGIN_API close() SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API attached(void* parent,
                                           Steinberg::FIDString type) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API removed() SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API onSize(Steinberg::ViewRect* newSize) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API canResize() SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API checkSizeConstraint(Steinberg::ViewRect* rect) SMTG_OVERRIDE;

    void valueChanged(VSTGUI::CControl* pControl) SMTG_OVERRIDE;
    void controlBeginEdit(VSTGUI::CControl* pControl) SMTG_OVERRIDE;
    void controlEndEdit(VSTGUI::CControl* pControl) SMTG_OVERRIDE;
    // winui::IReadoutListener: a press or a pointer dwell on a value control
    // shows its CURRENT value in the last-changed strip without editing it.
    void controlReadout(VSTGUI::CControl* pControl) SMTG_OVERRIDE;
    bool controlDoubleClickReset(VSTGUI::CControl* pControl, int defaultValue) SMTG_OVERRIDE;
    bool controlWheelNudge(VSTGUI::CControl* pControl, int steps) SMTG_OVERRIDE;

    // VSTGUI::IKeyboardHook — the Settings > Shortcuts table, then ESCAPE
    // (closes the topmost dialog), RETURN (fires its primary button), the
    // Browser's arrows / Tab. Everything else is left unconsumed so the host
    // keeps its own shortcuts (play...).
    void onKeyboardEvent(VSTGUI::KeyboardEvent& event, VSTGUI::CFrame* frame) SMTG_OVERRIDE;

private:
    // The topmost open overlay, closed / confirmed. Both answer false when
    // nothing is open (the key then belongs to the host).
    bool CloseTopmostDialog();
    // UP / DOWN in the LOAD SAMPLE and PRESET browsers: move one loadable row
    // and load it (mac `stepLoadDialogSelection` / `stepPresetDialogSelection`).
    bool StepBrowserSelection(int offset);
    bool StepPresetBrowserSelection(int offset);
    bool ConfirmTopmostDialog();
    // The Settings > Shortcuts table (Record, Undo, Redo; + Ctrl+Y = Redo):
    // true = it was one (consumed).
    bool HandleShortcut(const VSTGUI::KeyboardEvent& event);
    // A parked CTextEdit owns the caret while a dialog is up: committing it
    // first is what makes RETURN save the name that is actually on screen.
    void CommitFocusedTextEdit();

    void onIdle();
    // pendingWidth (optional) = the physical width asked for, -1 if the host
    // refused: onSize tells that resize from the host's own.
    void requestHostResize(double width, double height, int* pendingWidth = nullptr);
    void SaveUserZoom(double zoom);
    void SavePendingEditorWidth(bool now);
    // Wraps the frame's drop target so a document (.oxs / .oxdpad) dropped
    // ANYWHERE on the editor loads; audio drops keep their own targets.
    void InstallDocumentDropTarget();
    void LoadDefaultModel();
    void AdoptEngineState();
    void LoadSamplesIntoEngine();
    // `inPlace` = the audio editor's edit: same format = no cut (kernel `loadSlotSample`).
    void LoadSlotSampleIntoEngine(int slot, bool inPlace = false);
    void ClearSelectedSlot();
    // The document as the host / a preset file stores it: the bare
    // SamplePreset JSON. `hostBlob` adds `theme_id` (the state chunk carries
    // the session's theme; preset files never do).
    std::string BuildDocumentJSON(bool hostBlob) const;
    void ApplySampleConfigToEngine();

    // ---- Undo / redo -------------------------------------------------------
    //
    // Snapshot-based like the mac's `SampleStore`.
    //
    // Snapshots are taken AFTER the edit (`CommitHistory` sits on the write
    // chokepoint, `ApplySampleConfigToEngine`) and the stack is a list of
    // STATES with a cursor: undo = step the cursor
    // back and restore, redo = forward. That way no mutation site needs a
    // "record before you touch it" call, and one missed site cannot corrupt
    // the timeline — it just makes an edit non-undoable.
    struct HistoryEntry {
        // `sample` carries NO audio: the blobs live in `audio`, shared by
        // pointer between snapshots (the mac gets this from Data's COW), so a
        // 40 MB kit costs one copy, not one per step.
        oxo::sampler::SamplePresetDoc sample;
        std::array<std::shared_ptr<const std::vector<std::uint8_t>>,
                   (std::size_t)oxo::sampler::kSlotCount> audio;
        // The round-robin layers' blobs (`sampleLayers[k].sampleData`), shared
        // the same way; `sample`'s layers carry no audio either.
        std::array<std::vector<std::shared_ptr<const std::vector<std::uint8_t>>>,
                   (std::size_t)oxo::sampler::kSlotCount> layerAudio;
    };
    // The mac surfaces these two in the WAVEFORM (EDIT) dialog header — a
    // readout that appears at half the budget and clears the history when
    // tapped. That dialog is not ported yet, so nothing calls them; they live
    // here so porting it is wiring, not new model work.
    enum class HistorySizeLevel { kQuiet, kWarning, kCritical };
    std::size_t HistoryAudioBytes() const;
    std::string HistorySizeText() const;
    HistorySizeLevel HistorySizeLevelNow() const;
    void ClearHistory();

    HistoryEntry CaptureHistoryEntry();
    void RestoreHistoryEntry(const HistoryEntry &entry);
    void CommitHistory();
    void ResetHistory();
    void TrimHistory();
    void UndoEdit();
    void RedoEdit();
    void RefreshUndoRedoChips();
    bool CanUndo() const { return historyIndex_ > 0; }
    bool CanRedo() const { return historyIndex_ + 1 < history_.size(); }
    // RAII guard for the paths that must NOT land in the history: adoption,
    // document loads and the restore itself.
    struct HistoryPause {
        explicit HistoryPause(OxoDrumsEditorViewWin &owner) : owner_(owner) {
            ++owner_.historyPaused_;
        }
        ~HistoryPause() { --owner_.historyPaused_; }
        OxoDrumsEditorViewWin &owner_;
    };

    // UI construction / refresh (layout in BuildUi, model -> views in the
    // Refresh* functions; no view mutates the model outside valueChanged /
    // the dialog callbacks).
    void BuildUi();
    void BuildTopBar();
    void BuildSamplerPanel();
    void BuildDrumsPanels();
    void RefreshAll();
    void RefreshTopBar();
    // ---- OXO DRUMS: the document half ------------------------------------------
    //
    // The engine owns the document; this side keeps its SUMMARY and the
    // selected engine's PATTERN (`drums_`) and re-reads them after every
    // edit it makes (and on every revision bump it notices at idle).
    void RefreshDocumentSummary();
    void RefreshPattern();
    // After an engine-side edit: the summary, the pattern, and the panel
    // when the selected pad's slot changed (mac `adoptEngineDocumentChanges`).
    void AdoptEngineDocumentChanges();
    // The panel's pending edits into the selected pad NOW (before any edit
    // that rebuilds the config from the document).
    void PushPresetBlobNow();
    // The engine's selected pad into the panel (a selection, a load, undo):
    // the panel's history resets (mac `restorePresetFromEngine`).
    void RestorePresetFromEngine();
    void RefreshDrumsPanels();
    void RefreshBrowser();
    void PollDrums();
    // The Simple-shaped config buffer of the panel's slot ([mode, master dB]
    // + the 80 slot fields the engine's PatchSelectedPadConfig reads).
    std::vector<std::int32_t> EncodePanelConfigBuffer() const;
    // One pattern command into the engine (OxoDrumsPatternCommand).
    void PatternEdit(int engine, int command, int a = 0, int b = 0, int c = 0, int d = 0, int e = 0);
    void PatternEditSelected(int command, int a = 0, int b = 0, int c = 0, int d = 0, int e = 0);
    void SetChordOffset(int slot, int offset);
    // Engine-side document bytes (the two-call protocol): nullopt = none.
    std::optional<std::vector<std::uint8_t>> CopyDocumentCache(int size) const;
    std::optional<std::vector<std::uint8_t>> PadDocumentBytes(int slot, const char *folder, bool consolidate, const char *name);
    std::optional<std::vector<std::uint8_t>> KitDocumentBytes(int engine, const char *folder, bool consolidate, const char *name);
    std::optional<std::vector<std::uint8_t>> PresetDocumentBytes(const char *folder, bool consolidate);
    // Menu Export: `source` NULL = the current preset, else a preset file's
    // bytes read from `sourceFolder`; samples into `<exportFolder>/<name>.samples`.
    std::optional<std::vector<std::uint8_t>> ExportPresetBytes(const std::vector<std::uint8_t> *source,
                                                               const char *sourceFolder, const char *exportFolder,
                                                               const char *name);
    std::optional<std::vector<std::uint8_t>> EngineDocumentBytes(int engine, const char *folder, bool consolidate, const char *name);
    // Pads
    void SelectPad(int engine, int pad);
    void SelectEngine(int engine);
    void PressPad(int pad, int velocity, bool silent);
    void ReleasePad(int pad);
    void StartPressNote(int pad, int velocity);
    void EndPressNote(int pad);
    void TogglePadTrigger();
    void TogglePadSelection(int pad);
    void SetPadSelection(std::uint16_t mask, bool finalize);
    void ClearPadSelection();
    void ClearPad(int pad);
    void ClearPads(std::uint16_t mask);
    void StopPads(std::uint16_t mask);
    void BeginMultiPadParamGesture();
    void EndMultiPadParamGesture();
    void EditPadsParamMask(std::uint16_t mask, int param, int mode, int value);
    void EditSelectedPadsParam(int param, int mode, int value);
    void ToggleSelectedEqPower();
    void BeginMultiTrimGesture(bool isStart);
    void EndMultiTrimGesture();
    void WriteFocusedSlotControlSilent(std::int32_t tag, int intValue);
    void OpenPadMenu(int pad, const VSTGUI::CRect &cell);
    void OpenChokeSubmenu(int parentIndex);
    void OnChokeSubmenuSelection(int index);
    void RenamePad(int pad);
    void RenameKit(int engine);
    // `withSequences`: + the pad's lanes in the track's 16 patterns (the
    // same pad clipboard file; Paste pad brings what it holds).
    void CopyPadToClipboard(int pad, bool withEvents = false);
    void PastePadFromClipboard(int pad, bool withEvents = false);
    // Audio files onto a pad: ONE clears any existing layers and replaces the
    // pad's sample; SEVERAL rebuild the round-robin set (mac `loadFiles`).
    bool LoadFilesIntoPad(int slot, const std::vector<std::string> &paths);
    void LoadFilesIntoPadAndAdopt(int pad, const std::vector<std::string> &paths);
    // PAD DRAG (a press that travels): the pad's `.oxdpad` as a system drag;
    // a drop on a pad of THIS editor swaps / copies (Alt), elsewhere it is the
    // file (another instance, Oxo Simple, Explorer).
    void BeginPadDrag(int pad);
    void EndPadDrag();
    bool HandleOwnPadDrop(const VSTGUI::CPoint &where, bool copy);
    bool UpdateOwnPadDragTarget(const VSTGUI::CPoint &where, bool copy);
    // Engine tabs
    void RenameEngine(int engine);
    void OpenEngineMenu(int engine, const VSTGUI::CRect &tab);
    void CopyEngineToClipboard(int engine);
    void PasteEngineFromClipboard(int engine);
    // The sequencer CLIPBOARDS (mac DrumsSequencerPanel `openRowMenu` /
    // `openPatternMenu`): a row name's menu (the pattern shown + the pad's
    // sequence), a pattern chip's (that pattern). `kind` =
    // OxoDrumsSequencerClipboard; files under the storage root.
    void OpenSequencerRowMenu(int pad, const VSTGUI::CRect &anchor);
    void OpenPatternMenu(int index, const VSTGUI::CRect &anchor);
    void CopySequencerClipboard(int kind, int pattern, int pad);
    void PasteSequencerClipboard(int kind, int pattern, int pad);
    void RunImportMidiDialog(int pattern);
    bool ImportMidiFile(const std::filesystem::path &file, int pattern);
    std::optional<std::vector<std::uint8_t>> PatternMidiBytes(int pattern);
    std::string PatternMidiFileName(int pattern) const;
    void RunExportMidiDialog(int pattern);
    void BeginPatternDrag(int pattern);
    void EndPatternDrag();
    int OwnPatternDragTarget(const VSTGUI::CPoint &where) const;
    bool UpdateOwnPatternDragTarget(const VSTGUI::CPoint &where);
    bool HandleOwnPatternDrop(const VSTGUI::CPoint &where, bool copy);
    void RequestInitializeEngine(int engine, int scope = oxo::drums::kEngineInitTrack);
    void SetEngineLevel(int engine, int db);
    // MIXER (mac DrumsMixerView.swift): shown over the sequencer, the track
    // OUTPUT, the pad strips' OUTPUT / LEVEL / M / S on `MixTargets` (the
    // selection when the strip is in it); a LEVEL drag holds one EditGroup.
    void SetMixerVisible(bool visible);
    // The sequencer or the mixer (its panel, track row) shown — the views
    // BuildDrumsPanels made, nothing else.
    void ApplyMixerVisibility();
    void SetTrackOutput(int engine, int output);
    std::vector<int> MixTargets(int pad) const;
    void ApplyPadMix(int field, const std::vector<std::pair<int, int>> &edits);
    // A row knob (0 LEVEL, 1..3 the SEND to FX A..C; mac `DrumsMixKnob`).
    void BeginMixKnob(int knob, int pad);
    void ChangeMixKnob(int pad, int value);
    void EndMixKnob();
    void NudgeMixKnob(int knob, int pad, int steps);
    void ResetMixKnob(int knob, int pad);
    void SetMixKnobValues(int knob, const std::vector<std::pair<int, int>> &edits);
    void ShowMixKnobReadout(int knob, int pad, int value);
    void ApplyPadSends(int fx, const std::vector<std::pair<int, int>> &edits);
    // SEND EFFECTS (mac DrumsSendEffects.swift): one parameter of the
    // selected track's kit (`SetKitFx`), the knob views laid over the
    // mixer's FX sections, kept in step with the summary.
    void SetKitFx(int fx, int param, int value);
    void BuildFxControls();
    void SyncFxControls();
    bool BeginMixToggle(int pad, bool mute);
    void PaintMixToggle(int pad, bool mute, bool on);
    void OpenMixerOutputMenu(int engine, int pad, const VSTGUI::CRect &anchor);
    // After an undo / redo: the selected pad's level / output from the summary.
    void SyncPanelPadMixFromSummary();
    void SyncPanelSlotParamsFromEngine();
    // TRACK EQ (mac DrumsStore track EQ): a track's EQ button opens its EQ
    // over the strips (the track selected, the Simple panel's EQ closed — one
    // analyzer); the open track's button closes it; Alt = ON / OFF. Follows
    // the selected track; every edit = SetEngineEq / SetEngineEqBand (one
    // undo step per drag / per whole-EQ change).
    void OpenTrackEq(int engine);
    void CloseTrackEq();
    void ToggleTrackEqPower(int engine);
    void ApplyTrackEqSettings(int engine, const oxo::sampler::EqConfig &next);
    // After a summary read: retarget on a track change, follow the document.
    void SyncTrackEq();
    // DELAY FEEDBACK EQ (mac DrumsStore delay EQ): FX B's EQ button opens
    // the kit's feedback EQ over the strips AND the FX (the mixer's width);
    // the track EQ's rules, its own commands (SetDelayEq / ...Band /
    // ...LowCut). One mixer EQ at a time.
    void OpenDelayEq(int engine);
    void CloseDelayEq();
    void ToggleDelayEqPower(int engine);
    void ApplyDelayEqSettings(int engine, const oxo::sampler::EqConfig &next);
    void SyncDelayEq();
    std::string DelayEqTitle(int engine) const;
    // The commands moving `current` to `next` (a track EQ's or a delay EQ's
    // trio), one EditGroup for several; `current` takes `next`.
    void SendEqCommands(int engine, const oxo::sampler::EqConfig &next, oxo::sampler::EqConfig &current, int mainCommand,
                        int lowCutCommand, int bandCommand);
    // The mixer EQs' shared wiring: analyzer preferences, clipboard, rate.
    void PrepareMixerEq(winui::EqModel &model);
    // Sequencer
    void SetGate(int pad, int step, bool on);
    void SetLaneValue(int pad, int lane, int step, int value);
    void WriteCell(int pad, int lane, int step, int value);
    void SpreadSlices(int pad, int count, int steps);
    void OpenSpreadDropdown(const VSTGUI::CRect &anchor);
    void EditGroup(int phase);
    void SetGateCursor(int cursor);
    void ApplyLastStepMode(int pad, int lane, int lastStep);
    void SetLastStep(int pad, int lane, int lastStep);
    void SetPatternLastStep(int lastStep);
    void OpenLaneKindDropdown(const VSTGUI::CRect &anchor);
    void OpenResolutionDropdown(const VSTGUI::CRect &anchor);
    void OpenDirectionDropdown(const VSTGUI::CRect &anchor);
    void OpenLaunchGridDropdown(const VSTGUI::CRect &anchor, bool scenes);
    void TapPattern(int index);
    void RequestClearPattern();
    void RequestClearPattern(int index);
    void TapScene(int scene);
    void DropScene(int source, int target, bool copy);
    void OpenSceneEditor(int scene);
    void ConfirmSceneEditor();
    void SetSwing(int percent);
    void ToggleSequencer();
    void ToggleLiveRecord();
    void Resync();
    void ToggleMidiInCapture();
    // Live step record / pending launches / playhead, polled.
    // Browser (the LOAD dialog's state, always visible)
    struct BrowserRoot {
        std::string id;              // "factory_tracks" / "recordings" / "user_presets" / ... / the bookmark's path
        std::string name;
        std::filesystem::path path;
        bool deletable = false;
        int section = 0;             // 0 FACTORY, 1 USER, 2 PACKS, 3 FAVOURITES (mac `DrumsLibrary.BrowserSection`)
    };
    struct BrowserFile {
        std::string name;            // the file / folder name
        std::filesystem::path path;
        bool isDirectory = false;
    };
    void RebuildBrowserRoots();
    // A place just picked (empty sub-path): Factory Tracks opens its only
    // sub-folder when it holds nothing else (mac `browserLandingPathComponents`).
    void EnterBrowserLandingFolder();
    // The FILES listing: synchronous for the editor's own refreshes (a save,
    // a trash, a take), off the UI thread for the user's navigation (a folder
    // / parent / sub-folder pick, the refresh button: the highlight shows at
    // once, the old rows stay inert and dim after a beat, onIdle adopts the
    // result — mac `refreshLoadDialogFilesInBackground`). A synchronous
    // rebuild supersedes a running one.
    void RebuildBrowserFiles();
    void RebuildBrowserFilesAsync();
    void RelistBrowser();
    void RepickFactoryFolder();
    void PollBrowserListing();
    void BeginBrowserFilesRefresh(const std::filesystem::path &directory);
    bool BrowserListsNewestFirst() const;
    // Free of editor state (it runs on the worker).
    static std::vector<BrowserFile> ListBrowserDirectory(const std::filesystem::path &directory, bool newestFirst);
    // SEARCH (mac `browserSearch`): `browserFiles_` = the listing filtered
    // by name; reset on a folder change (RebuildBrowserFiles).
    void ApplyBrowserSearch();
    void SetBrowserSearch(const std::string &text);
    void SyncBrowserSearchEdit();
    std::filesystem::path BrowserCurrentDirectory() const;
    void SelectBrowserFolder(int index);
    void RemoveBrowserFolder(int index);
    void AddBrowserFolder();
    void MoveBrowserFavourite(int from, int to);
    void SaveBrowserFavouriteOrder();
    void AddBrowserFavourite(const std::string &path);
    void OpenBrowserTrackSubmenu();
    void OnBrowserTrackSubmenuSelection(int index);
    void RequestTrashBrowserEntries();
    // `samplesFolders[i]` (empty = none) = target i's consolidated folder, trashed with it.
    void TrashBrowserEntries(const std::vector<BrowserFile> &targets,
                             const std::vector<std::filesystem::path> &samplesFolders);
    void GoToBrowserParent();
    // The pad menu's "Show in Browser" (mac `SampleStore.showInBrowser`).
    void ShowInBrowser(const std::filesystem::path &file);
    void PickBrowserFile(int index, int modifiers);
    void BrowserToggleSelection(int index);
    void BrowserExtendSelection(int index);
    void ClearBrowserExtraSelection();
    bool BrowserIsAudio(const BrowserFile &file) const;
    std::vector<std::string> BrowserDragPaths(int index) const;
    void BeginBrowserDrag(int index);
    void OpenBrowserRowMenu(int folder, int file, const VSTGUI::CPoint &point);
    void StartBrowserPreview(const std::filesystem::path &path);
    void ToggleBrowserAutoload();
    void ToggleBrowserPreview();
    bool StepBrowserFileSelection(int offset);
    bool OpenBrowserSelection();
    void BrowserKeyboardPick(int index, bool viaReturn);
    // Documents: a Drums file (preset / kit / pad / .oxs) or a Geist file.
    bool LoadDrumsDocumentFile(const std::filesystem::path &path);
    bool LoadDrumsDocumentBytes(const std::vector<std::uint8_t> &bytes, const std::filesystem::path *file, const std::string &label,
                                bool padEvents = false);
    void ImportGeistFile(const std::filesystem::path &path);
    void ReportMissingDocumentSamples();
    // TRACKS: a `.oxdtrack` / a preset's track into a track, a preset's tracks.
    struct TrackListEntry {
        std::string name;
        bool empty = true;
    };
    bool LoadTrackFile(const std::filesystem::path &path, int sourceTrack, int targetTrack);
    std::vector<TrackListEntry> PresetTrackList(const std::filesystem::path &path);
    static std::string TrackMenuLabel(int track, const std::string &name);
    // The SAVE dialog's section (presets / tracks / kits / pads) and its save.
    void OpenSaveDialog(storage::DocumentKind kind, const std::string &proposedName);
    bool ConsolidatePreference() const;
    void SetConsolidatePreference(bool on);
    // Pad clipboard / engine clipboard files (OxoWinStorage).
    // Free tier: the whole sampler panel locked except pad 1 of engine 1.
    // The sequencer lanes' live offsets on the SELECTED pad (mac
    // `selectedSlotControlModulation`): the orange knob arcs, slider bars and
    // the loop mode chip's label. `panelModulation_` is polled at 30 Hz.
    void ApplyPanelModulation();
    // VOICE TUNING (EngineCore/VoiceTuning.hpp): the plugin-global trim table
    // (`voice_tuning.json`, factory when absent) the slot's ANALOG knob
    // scales; pushed to the kernel at open and on every edit.
    void OpenVoiceTuningDialog();
    void SetVoiceTuning(const oxo::sampler::VoiceTuningConfig &tuning);
    void PushVoiceTuning();
    void RefreshVoiceTuningChip();
    void CycleFilterEnvSource();
    void ToggleOneShot();
    // ---- EQ (top-bar EQ chip, mac `EqHost` / `openEq`) ------------------------
    //
    // The full-canvas 4-band EQ (OxoWinEq.h). ONE model for the editor's
    // lifetime (survives a theme RebuildUi); `OpenEq` reloads it from the
    // slot, so its own undo history lives for one session. Every EQ edit is
    // ALSO one step of the plugin's undo (`ApplyEqSettings`), like the audio
    // editor's; the panel's undo / a preset load flow back through `SyncEq`.
    void OpenEq();
    bool CloseEqIfOpen();
    void ApplyEqSettings(const winui::EqSettings &settings);
    void SyncEqToSlot();
    // 30 Hz: feeds the dialog's analyzer while it shows a trace (arms the
    // engine tap); nothing is read otherwise.
    void PollEqAnalyzer();
    void FeedEqAnalyzer(winui::EqModel &model, winui::EqView &view);
    void SetEqAnalyzerPreferences(bool inOn, bool outOn);
    void RefreshSlotSection();
    // AUTOMATION: user control moves reported to the host as real parameter
    // gestures (`silent` adopts the values without telling it — document loads).
    void ReportParameterEdits(bool silent);
    // Anchored option lists. ONE overlay view serves them all, so the opener
    // records what it opened and `OnDropdownSelection` routes the answer back.
    enum class DropdownKind {
        kNone,
        kMenu,
        kZoom,
        kSingleCycle,
        kTheme,
        kLayer,
        // OXO DRUMS
        kLaneKind,
        kResolution,
        kDirection,
        kSpread,
        kLaunchGrid,
        kSceneLaunchGrid,
        kPadMenu,
        kEngineMenu,
        kSequencerMenu,
        kBrowserRowMenu,
        kMixerOutput
    };
    // Capture (the Rec button): INPUT ON holds, INPUT SYNC clicks
    // (`toggleSyncSlotCapture`); the kernel's sync state drives the chip.
    void BeginSlotCapture();
    void EndSlotCapture();
    void ToggleSyncSlotCapture();
    void PollCaptureSync();
    void RefreshRecButton();
    // Theme plumbing (see the members below).
    void SetTheme(const wintheme::Theme &theme);
    void ApplySessionTheme(const std::string &themeId);
    std::string ThemeId() const;
    void ApplyThemeToUi(bool rebuild);
    void RebuildUi();
    void DecodeBackgroundBitmap();
    // Window zoom presets (click on the logo): sets userZoom_ directly,
    // active row = the step nearest the current zoom.
    void OpenZoomMenu();
    int NearestZoomStep() const;
    void ApplyZoomStep(int step);
    // Menu > "UI size": the zoom steps alone, as a submenu.
    void OpenUiSizeSubmenu();
    void OnDropdownSelection(int index);
    // The hamburger menu (mac `openMenuDropdown`) and the actions only it
    // offers: Initialize, the preset CLIPBOARD, MIDI learn, Export/Import and
    // About. `menuActions_` maps the rows the menu actually built to them, so
    // conditional rows cannot shift an index.
    enum class MenuAction {
        kNone,
        kInitialize,
        kInitializeEngine,
        kSaveSelection,
        kCopySlot,
        kPasteSlot,
        kMidiLearn,
        kBypassOutputs,
        kExportImport,
        kUiSize,
        kSettings,
        kCheckForUpdates,
        kAbout,
    };
    // The pad / engine / browser-row menus share the one dropdown; their
    // rows are rebuilt per open, so each keeps its own action list.
    enum class PadMenuAction { kNone, kClear, kInitializeKit, kRename, kReveal, kShowInBrowser, kCopy, kPaste, kCopyWithEvents, kPasteWithEvents, kChoke, kSavePad, kSaveKit, kStop };
    enum class EngineMenuAction { kNone, kRename, kCopy, kPaste, kSave, kInitializeSequencer, kInitializeKit, kInitialize };
    enum class SequencerMenuAction { kNone, kCopyPattern, kPastePattern, kClearPattern, kCopyPadEvents, kPastePadEvents, kImportMidi, kExportMidi };
    // The Export/Import submenu's own rows (mac `DropdownSubmenuRequest`; here
    // the one dropdown re-opens with these instead of a side panel).
    enum class ExportImportAction {
        kNone,
        kExportCurrent,
        kExportAll,
        kImportOne,
        kImportAll,
    };
    void OpenMenuDropdown();
    void InitializeDocument();
    void CopySelectedSlotToClipboard();
    void PasteClipboardIntoSelectedSlot();
    void ShowAboutDialog();
    // Menu > Check for updates... (mac `SampleStore.checkForUpdates`):
    // releases.json fetched in the background, polled by onIdle.
    void CheckForUpdates();
    void UpdateCheckArrived();
    // SETTINGS dialog (menu > Settings, mac `SettingsDialog`): the Theme row —
    // preset dropdown / Custom, Add... (a theme file from the web editor),
    // Delete (user themes only).
    void OpenSettingsDialog();
    // A drop on a pad / track tab is taken (mac `acceptsPadDrop`): no modal
    // dialog, no take recording; an open audio editor / EQ does not block it.
    bool PadDropAccepted() const;
    // Settings "Show help tooltips": flips the OPTIONAL tips (a preference).
    void ToggleHelpTooltips();
    // Settings "Enable recording from Chrome extension": flips + saves the
    // preference, pushes the engine's process-wide switch.
    void ToggleChromeInput();
    // INPUT CHROME while the preference is OFF -> INPUT OFF (idle tick).
    void DropChromeInputMode();
    // Hands every help-tip source its text (OxoWinHelpTips.h) and the tooltip
    // view; after BuildUi made both.
    void AttachHelpTips();
    void PresentTipsIfNeeded();
    void ShowTipsDialog();
    void RefreshSettingsLibraryRow();
    void RunLibraryLocationDialog();
    void ApplyLibraryLocation(const std::filesystem::path &folder);
    void RefreshSettingsThemeRow();
    void OpenThemeDropdown(const VSTGUI::CRect &anchor);
    void RunAddThemeDialog();
    void RequestDeleteTheme();

    // ---- MIDI learn --------------------------------------------------------
    //
    // The global CC table (`midi_mappings.json`, plugin-global, NEVER preset
    // state) plus the mac's learn mode: the overlay claims the sampler panel,
    // a hotspot selects, the next CC that reaches the engine is assigned, a
    // double click unlearns. The KERNEL applies mapped CCs itself (so they
    // work with the editor closed); the editor only mirrors the moves back
    // into the document.
    void ToggleMIDILearn();
    void ExitMIDILearn();
    void SelectMIDILearnElement(int element);
    void UnlearnMIDILearnElement(int element);
    // A CC arrived at the engine, any channel (mac `applyIncomingCCSeen`).
    void ApplyIncomingCCSeen(int cc, int channel);
    void PushMIDIMappings();
    void RefreshMIDILearnViews();
    // Mapped CC edits the kernel already applied to itself: mirror them into
    // the document, NO undo step and NO config push (mac
    // `applyMappedCCChange`).
    void PollMappedCCChanges();
    // Latest-wins "a CC arrived" token, the learn assignment's only trigger.
    void PollLastCCSeen();

    // ---- Export / import ---------------------------------------------------
    //
    // mac `openExportImportSubmenu`: the current document out as one file, the
    // whole library out as a tree, one file in, a whole tree in. Preset files
    // are `.oxs` (JSON) on both platforms and carry their audio, so an export
    // is a COPY — no repacking, and nothing to keep in sync but the layout:
    //   <picked>/Oxo Simple Presets/<encoded preset>.oxs
    //   <picked>/Oxo Simple Presets/<encoded folder>/<encoded preset>.oxs
    //   <picked>/Oxo Simple Presets/samples/[<folder>/]<preset>/<slot>.wav
    // Batch runs are BEST-EFFORT: every per-item failure is counted and
    // reported at the end, never thrown, so one odd file cannot cost the user
    // the other 99.
    void OpenExportImportSubmenu();
    void OnExportImportSubmenuSelection(int index);
    enum class FileDialogMode { kOpenFile, kSaveFile, kSelectDirectory };
    struct FileDialogFilter {
        std::string label;
        std::string ext;
    };
    void RunFileDialog(FileDialogMode mode, const std::string &title, const std::string &initialDir,
                       const std::string &defaultName, const std::vector<FileDialogFilter> &filters,
                       std::function<void(const std::filesystem::path &)> onChosen);
    void RunExportCurrentPresetDialog();
    void RunExportAllPresetsDialog();
    void RunImportOnePresetDialog();
    void RunImportAllPresetsDialog();

    struct ExportSummary {
        int exportedCount = 0;
        int failedCount = 0;
    };
    struct ImportSummary {
        int importedCount = 0;
        int renamedCount = 0;
        int skippedCount = 0;
        int failedCount = 0;
        int overflowCount = 0; // valid presets left out because the library is full
        int samplesRestored = 0;
        int createdFolderCount = 0;
    };
    struct ImportOneOutcome {
        std::string finalName;
        bool wasRenamed = false;
        int samplesRestored = 0;
    };
    ExportSummary ExportAllPresetsTo(const std::filesystem::path &baseFolder,
                                     std::string &error);
    void ExportPresetsIn(const std::filesystem::path &libraryFolder,
                         const std::filesystem::path &destination, ExportSummary &summary);
    // `destinationFolder` empty = the mac's Home behaviour (root files into
    // Home, ONE level of source subfolders mirrored as library folders).
    // Non-empty = everything into that one folder: the library is
    // single-level, so a deeper source tree is FLATTENED into it.
    ImportSummary ImportAllPresetsFrom(const std::filesystem::path &sourceFolder,
                                       const std::string &destinationFolder,
                                       std::string &error);
    void ImportPresetFiles(const std::vector<std::filesystem::path> &files,
                           const std::string &folderStem, int &budget,
                           std::vector<std::string> &existingNames, ImportSummary &summary);
    // One file into the library. `outcome` is only filled on success; `error`
    // only worded when `reportErrors` (the single-file import, where the user
    // picked THIS file and deserves to know why it was refused).
    bool ImportPresetFile(const std::filesystem::path &file, const std::string &folderStem,
                          std::vector<std::string> &existingNames, bool reportErrors,
                          ImportOneOutcome &outcome, std::string &error);
    std::string ResolvedImportName(const std::string &desired,
                                   const std::vector<std::string> &existingNames) const;
    std::vector<std::string> PresetNamesIn(const std::string &folderStem) const;
    std::string ExportSuccessMessage(const ExportSummary &summary) const;
    std::string ImportAllSuccessMessage(const ImportSummary &summary) const;
    std::string ImportOneSuccessMessage(const ImportOneOutcome &outcome, bool loaded) const;
    // The widest window the user may drag to (the canvas is FIXED and resize
    // is an aspect-locked zoom).
    double MaxUserZoom() const;
    // The canvas height, defined in the .cpp where the design constants live.
    double DesignHeight() const;
    void PushRecInputConfig();
    void RunSaveDialog();
    void RunLoadDialog();
    // ONE load path for every source (file dialog, library browser, ...).
    bool LoadDocumentFromFile(const std::filesystem::path &path);
    // One "Missing samples" alert for a pad whose referenced files are gone.
    void ReportMissingSamples(int count);
    // Preset library browser (Presets = LOAD, Save = SAVE; one view).
    std::filesystem::path CurrentPresetFolder() const;
    void OpenPresetBrowser(winui::PresetBrowser::Mode mode);
    void ClosePresetBrowser();
    void RefreshPresetBrowser(bool reopen);
    void SelectPresetFolder(int index);
    void PickPresetFromBrowser(int index);
    void DeletePresetFromBrowser(int index);
    void CreatePresetFolder();
    void DeletePresetFolder(int index);
    void GoToPresetFactoryParent();
    // Sampling (the Rec button): the kernel queues a finished take, this
    // drains it and turns it into the slot's new sample. HD: float at the
    // host's rate, interleaved `channels` (1 or 2), never resampled.
    void PollFinishedCaptures();
    void ApplyFinishedCapture(int slotIndex, const std::vector<float> &samples, int channels,
                              double sampleRate, bool hitCeiling);

    // A file into the SELECTED pad (every source shares the rule).
    void ImportSampleIntoSelectedSlot(const std::filesystem::path &path);
    void ImportSampleFromPath(const std::filesystem::path &path, const std::string &sourceFolderID);
    // Files dropped on the waveform (mac `loadDroppedSampleFiles`): one file
    // clears layers and replaces the sample, several rebuild the round-robin set.
    void ImportDroppedSampleFiles(const std::vector<std::string> &paths);
    // A WAV / AIFF read into a RIFF blob for the engine (anything else fails).
    bool ReadSampleFileBlob(const std::filesystem::path &path, std::vector<std::uint8_t> &wav, int &frameCount, bool &truncated);

    // ---- Round-robin sample layers (mac SampleStore "Round-robin sample layers")
    //
    // A slot holds up to kMaxSampleLayers buffers under ONE set of settings;
    // the panel SHOWS one of them (`visibleSampleLayer_`, session state): the
    // waveform, the info line, EDIT, a LOAD / take / `-` all act on it. The
    // document keeps layer 0 in the slot's own fields and layers 1.. in
    // `sampleLayers`; the few audio writes go through `EditSlotLayer` (the
    // mac's `presenting` / `merge` pair as a swap), every read through the
    // `VisibleLayer*` accessors.
    int VisibleSampleLayer() const;
    int SelectedSlotLayerCount() const;
    std::vector<std::string> SelectedSlotLayerNames() const;
    const std::vector<std::uint8_t> &VisibleLayerData() const;
    const std::string &VisibleLayerSampleID() const;
    // Tells the kernel which layer the panel shows (playheads, a take, the
    // audition) and, with the flag, that the slot's next trigger plays it.
    // The layer menu / `-` on the wave strip's info line: OXO DRUMS keeps the
    // layer set ENGINE-SIDE (the panel shows the visible layer as its slot;
    // the summary carries the count / names), so these are hooks.
    void OpenLayerMenu(const VSTGUI::CRect &chipRect);
    void SelectSampleLayer(int layer);
    void RemoveVisibleSampleLayer();
    // Slot SAVE: the slot's own audio out to a WAV.
    void RunSlotSampleSaveDialog();

    // Modal dialogs (mac `DialogRequest`): the confirm layer this editor did
    // without until now, so CLEAR / delete can ask first like the mac instead
    // of arming a second click.
    void ShowAlert(const std::string &title, const std::string &message);
    void AskConfirm(const std::string &title, const std::string &message,
                    const std::string &confirmLabel, std::function<void()> onConfirm);
    // The same with a checkbox under the message; `onConfirm` gets its state.
    void AskConfirm(const std::string &title, const std::string &message, const std::string &confirmLabel,
                    const std::string &checkboxLabel, bool checked, std::function<void(bool)> onConfirm);
    // `requiresText` false = an EMPTY answer is a valid one (the import-all
    // destination, where empty means Home).
    void AskPrompt(const std::string &title, const std::string &message,
                   const std::string &confirmLabel, const std::string &initialText,
                   std::function<void(const std::string &)> onConfirm,
                   bool requiresText = true);
    // The same with a checkbox under the field; `onConfirm` gets its state.
    void AskPrompt(const std::string &title, const std::string &confirmLabel, const std::string &initialText,
                   const std::string &checkboxLabel, bool checked,
                   std::function<void(const std::string &, bool)> onConfirm, bool requiresText);
    void CloseModalDialog();
    void SyncModalDialogField();

    // Last-changed readout under the wordmark (mac `showLastChangedControl`):
    // ONE naming/formatting table instead of the mac's per-call-site strings.
    void ShowLastChanged(const std::string &name, const std::string &value);
    void ShowLastChangedForTag(std::int32_t tag, int intValue);
    // The readout of a CONTROL's value (its position, not the document's
    // field): the knob table, the trim / mini set, VOLUME, the REC knobs,
    // SAMPLE DELAY, GAIN, POSITION. Shared by valueChanged and the readout.
    void ShowControlReadout(std::int32_t tag, int intValue);

    // The waveform strip: the model -> view refresh (bounds, play points,
    // X-FADE ramps, info line), the decode for display, the trim setters and
    // the destructive ops (all of them undoable like any other slot edit).
    void RefreshWaveform();
    void LoadWaveformSamples();
    void PollVoicePlayheads();
    void RequestRenameSelectedSample();
    void OpenSingleCycleDropdown();
    void SetWaveformSingleCycleOption(int option);
    void LockWaveformTrimLength();
    void SetSelectedSlotWaveIndex(int index);
    // Wave row `<` / `>`: the neighbouring file of the folder the sample came
    // from (mac `loadAdjacentFile`).
    void LoadAdjacentFile(int delta);
    oxo::sampler::SampleEditBounds SelectedSlotBounds() const;
    // mac `setSelectedSlotSampleStartSmpl` / `...EndSmpl`: wavetable mode
    // snaps to whole waves, a free lock drags the pair, else the plain clamp.
    void SetSelectedSlotStartSample(int sample);
    void SetSelectedSlotEndSample(int sample);
    void SetSelectedSlotGainDb(int db);
    void SetSelectedSlotDisplayFileName(const std::string &name);
    void BeginWaveformAudition();
    void EndWaveformAudition();
    void SetAuditionMonitorLevel(int level);
    // ---- Audio editor (EDIT, mac `SampleStore` "Audio editor") -----------------
    //
    // The full-size destructive editor (OxoWinAudioEditor.h). ONE model for
    // the editor's lifetime (it survives a theme RebuildUi); `OpenAudioEditor`
    // reloads it from the slot, so its own undo history lives for one editing
    // session. Every edit lands in the slot as one undoable slot edit
    // (`ApplyAudioEditorBuffer`), the TRIM markers following the frame map.
    void OpenAudioEditor();
    void CloseAudioEditor();
    // TRIM on the wave row (mac `trimSelectedSlotToBounds`).
    void TrimSelectedSlotToBounds();
    void ApplyAudioEditorBuffer(const winui::AudioEditorBuffer &buffer,
                                const winui::AudioEditorLengthChange &change);
    // Spectral mode (mac `previewAudioEditorBuffer`): the slot's audio while a
    // stroke paints, heard by the voices and Play, with NO history step; the
    // release's `ApplyAudioEditorBuffer` then becomes ONE step from the state
    // before the stroke (`audioEditorPreviewed_`). nullptr = the stroke was
    // cancelled: back to the editor's audio.
    void PreviewAudioEditorBuffer(const winui::AudioEditorBuffer *buffer);
    // The brushes' settings + the Mono source (preferences, all instances).
    void SaveAudioEditorSettings();
    // The slot's audio changed under an open editor (drop, LOAD, undo, host
    // restore): reload it on the new sample, or close it when the slot emptied.
    void SyncAudioEditorToSlot();
    // 30 Hz: the range the engine should play from MIDI while the editor is up
    // with capture ON, re-stated on change only (mac `pollEditorMidiCapture`).
    void PollEditorMidiCapture();
    void SetAudioEditorMidiCaptureEnabled(bool enabled);
    void SetAudioEditorLoopEnabled(bool enabled);
    // Play (mac `setAudioEditorPreview` / `stopAudioEditorPreview`): the
    // editor's range RAW, once or looping with Loop ON; the 30 Hz poll darkens
    // the button once the audition ran out (`TrackAudioEditorPreview`).
    void SetAudioEditorPreview(bool playing);
    void StopAudioEditorPreview();
    void TrackAudioEditorPreview(float audition);
    void RunSaveSelectionDialog();
    std::optional<winui::AudioEditorDragExport> AudioEditorDragExportFor(winui::FrameRange range);
    std::string SelectedSlotCosmeticFileName() const;

    // SAVE mode: the name field (a platform CTextEdit parked over the panel),
    // the Default shortcut, and the write itself.
    void SyncPresetNameField();
    std::string TypedPresetName() const;
    void AimPresetSaveAtDefault();
    void ConfirmPresetSave();
    oxo::sampler::SamplePresetSlotDoc &selectedSlot();
    const oxo::sampler::SamplePresetSlotDoc &selectedSlot() const;
    // mac SampleStore.presetSizeText: audio estimated (base64 inflation),
    // the rest encoded for real, cached on the slots' audio signature.
    std::string PresetSizeText();

    OxoDrumsVst3Engine* engine_ = nullptr;
    OxoVst3EngineHooks hooks_{};
    // ---- OXO DRUMS members ------------------------------------------------------
    drumsmodel::UiState drums_;
    std::uint64_t lastDocumentRevision_ = ~(std::uint64_t)0;
    // The summary's `sequencer_view_generation` last adopted (-1 = none yet).
    long long adoptedViewGeneration_ = -1;
    int patternEngine_ = -1;
    // A gate grid gesture holds an engine EditGroup open: its cell edits
    // re-read the pattern at the next flush / end, not one by one.
    bool editGroupOpen_ = false;
    // The gate grid's custom cursors (VSTGUI has no eraser and maps
    // kCursorCopy to the arrow on Windows); created on first use.
    void* gatePencilCursor_ = nullptr;
    void* gateMoveCursor_ = nullptr;
    void* gateMoveDragCursor_ = nullptr;
    void* gateEraserCursor_ = nullptr;
    void* gateCopyCursor_ = nullptr;
    void* gateResizeStartCursor_ = nullptr;
    void* gateResizeEndCursor_ = nullptr;
    void* gateZoomCursor_ = nullptr;
    void* gateFileDragCursor_ = nullptr;
    void* gateFileCopyCursor_ = nullptr;
    winui::DrumsPadsPanel* padsPanel_ = nullptr;
    winui::DrumsSequencerPanel* sequencerPanel_ = nullptr;
    winui::DrumsSceneBar* sceneBar_ = nullptr;
    winui::DrumsEngineTabs* engineTabs_ = nullptr;
    winui::DrumsBrowserPanel* browserPanel_ = nullptr;
    winui::MiniKnob* engineLevelKnobs_[drumsmodel::kEngineCount] = {};
    // MIXER: its panel, the track row's second tabs + level knobs, the top
    // bar chip; the output menu's target (`mixerMenuEngine_` >= 0 = a track,
    // else `mixerMenuPad_`), a LEVEL drag's start values (-1 = not a target).
    winui::DrumsMixerPanel* mixerPanel_ = nullptr;
    winui::DrumsEngineTabs* mixerEngineTabs_ = nullptr;
    winui::MiniKnob* mixerEngineLevelKnobs_[drumsmodel::kEngineCount] = {};
    winui::TopBarChip* mixerChip_ = nullptr;
    int mixerMenuEngine_ = -1;
    int mixerMenuPad_ = -1;
    std::array<int, drumsmodel::kPadsPerEngine> mixerLevelStarts_{};
    int mixerKnob_ = -1; // the row knob a drag edits (0 LEVEL, 1..3 a SEND), -1 = none
    bool padMixGestureOpen_ = false;
    // The FX sections' knobs: [fx][knob index] (kFxKnobParams order) and the
    // two cross sends [fx][slot].
    winui::Knob* fxKnobs_[oxo::sampler::kFxCount][8] = {};
    winui::MiniKnob* fxCrossKnobs_[oxo::sampler::kFxCount][2] = {};
    int fxDelayTimeSync_ = -1; // the delay TIME knob's mode as built (1 division, 0 ms)
    winui::TopBarChip* recChip_ = nullptr;
    winui::TopBarChip* midiInChip_ = nullptr;
    winui::WaveButton* eqWaveButton_ = nullptr;
    bool midiInCapture_ = true;
    bool bypassIndividualOutputs_ = false;
    // UNIFIED HISTORY (DrumsStore "ONE timeline over two stacks"): the panel's
    // own snapshot steps and the engine's document steps walk as one by
    // ORDER; a marker can outlive its step (the panel's history resets, the
    // engine trims): stale ones are skipped.
    enum class HistoryHalf { kPanel, kEngine };
    std::vector<HistoryHalf> undoMarkers_;
    std::vector<HistoryHalf> redoMarkers_;
    int knownEnginePushCount_ = 0;
    void PushUndoMarker(HistoryHalf half);
    void NoteEngineEdit();
    void DropPanelMarkers();
    bool CanUndoUnified() const;
    bool CanRedoUnified() const;
    void UndoUnified();
    void RedoUnified();
    // The panel's visible layer / layer names come from the SUMMARY.
    int SummaryLayerCount() const;
    int SummaryVisibleLayer() const;
    // Browser state
    std::vector<BrowserRoot> browserRoots_;
    int browserFolder_ = 0;
    // Non-empty = the Browser outside every place (`ShowInBrowser` on a file
    // no place holds): the drive root, `browserFolder_` -1 (no row lit), the
    // sub-path down to the file's folder (mac `browserOutsideFolderID`).
    std::filesystem::path browserOutsideRoot_;
    std::vector<std::string> browserSubPath_;
    std::vector<BrowserFile> browserFiles_;
    std::vector<BrowserFile> browserUnfilteredFiles_;
    // The background listing (RebuildBrowserFilesAsync): the newest job is
    // `browserListJob_`; every worker is joined once done (or at close, so
    // no thread outlives the editor's code).
    struct BrowserListJob {
        std::filesystem::path directory;
        bool relocating = false;     // another folder than the one on screen
        std::atomic<bool> done{false};
        std::vector<BrowserFile> files;
    };
    struct BrowserListWorker {
        std::shared_ptr<BrowserListJob> job;
        std::thread thread;
    };
    std::shared_ptr<BrowserListJob> browserListJob_;
    std::vector<BrowserListWorker> browserListWorkers_;
    double browserListStartMs_ = 0.0;
    std::filesystem::path browserListedDirectory_; // what `browserUnfilteredFiles_` lists
    // Windows: this process' window was the foreground one at the last idle
    // tick (a return = the host back in front — Explorer may have changed
    // the folder: a quiet re-list).
    bool processInFront_ = true;
    // Shift / Ctrl / Alt as last polled (onIdle): a change re-reads the gate
    // grid's cursor without a mouse move (Ctrl over a note edge = resize).
    int gateModifierBits_ = 0;
    std::string browserSearch_;
    std::string browserSearchLocation_;     // the folder the search belongs to
    bool browserSearchFocused_ = false;
    winui::DrumsBrowserSearchEdit* browserSearchEdit_ = nullptr;
    std::string browserSelectedFile_;       // relative path in the current folder
    std::string browserHighlightedFolder_;  // a sub-folder row clicked once
    std::set<std::string> browserExtraSelection_;
    std::string browserSelectionAnchor_;
    bool browserAutoload_ = true;
    bool browserPreview_ = false;
    bool showHelpTooltips_ = true;
    // Settings "Enable recording from Chrome extension (experimental)"
    // (preference `chrome_input_enabled`, default OFF).
    bool chromeInputEnabled_ = false;
    // Help tips over drawn chips (registered on the frame while open).
    winui::HelpTipZones helpTipZones_;
    // The panel of the user's last click in the editor (mac `focusZone`):
    // the Browser's keys (UP / DOWN, RETURN) only act while it is the
    // Browser. Fed by a frame mouse observer, BEFORE the click is dispatched.
    enum class FocusZone { kNone, kTopBar, kBrowser, kSequencer, kPads, kSampler };
    struct ClickObserver : VSTGUI::IMouseObserver {
        std::function<void(const VSTGUI::CPoint &)> onMouseDown;
        void onMouseEntered(VSTGUI::CView *, VSTGUI::CFrame *) override {}
        void onMouseExited(VSTGUI::CView *, VSTGUI::CFrame *) override {}
        void onMouseEvent(VSTGUI::MouseEvent &event, VSTGUI::CFrame *) override {
            if (event.type == VSTGUI::EventType::MouseDown && onMouseDown) onMouseDown(event.mousePosition);
        }
    };
#if defined(__linux__)
    struct LinuxDragObserver : VSTGUI::IMouseObserver {
        VSTGUI::SharedPointer<VSTGUI::IDataPackage> package;
        std::function<void()> onEnd;
        std::function<void(VSTGUI::DragOperation, bool outside)> onCursor;
        oxo::lx::XdndSource xdnd;
        VSTGUI::CPoint lastPhysPos;
        VSTGUI::Modifiers lastModifiers;
        bool active = false;
        bool inFrame = false;
        bool entered = false;

        bool Active() const { return active; }

        bool Begin(VSTGUI::CFrame *f, VSTGUI::SharedPointer<VSTGUI::IDataPackage> pkg,
                   const std::vector<std::string> &paths, std::function<void()> endCb,
                   std::function<void(VSTGUI::DragOperation, bool outside)> cursorCb = {}) {
            if (f == nullptr || !pkg || active) return false;
            package = std::move(pkg);
            onEnd = std::move(endCb);
            onCursor = std::move(cursorCb);
            active = true;
            inFrame = true;
            entered = false;
            xdnd.Start(paths);
            VSTGUI::CPoint pos;
            VSTGUI::Modifiers mods;
            if (auto *platform = f->getPlatformFrame()) {
                platform->getCurrentMousePosition(pos);
                platform->getCurrentModifiers(mods);
            }
            lastPhysPos = pos;
            lastModifiers = mods;
            if (auto target = f->getDropTarget()) {
                VSTGUI::DragEventData data{package.get(), pos, mods};
                const auto op = target->onDragEnter(data);
                entered = true;
                UpdateCursor(f, op, false);
            }
            return true;
        }

        void ModifiersChanged(VSTGUI::CFrame *f, VSTGUI::Modifiers mods) {
            if (!active || !inFrame || !entered || f == nullptr) return;
            lastModifiers = mods;
            if (auto target = f->getDropTarget()) {
                const auto op = target->onDragMove(VSTGUI::DragEventData{package.get(), lastPhysPos, mods});
                UpdateCursor(f, op, false);
            }
        }

        void Cancel(VSTGUI::CFrame *f) {
            if (!active) return;
            if (f != nullptr && entered) {
                if (auto target = f->getDropTarget()) {
                    target->onDragLeave(VSTGUI::DragEventData{package.get(), lastPhysPos, lastModifiers});
                }
            }
            xdnd.Cancel();
            Finish(f);
        }

        void Poll() { xdnd.Poll(); }

        void onMouseEntered(VSTGUI::CView *, VSTGUI::CFrame *) override {}
        void onMouseExited(VSTGUI::CView *, VSTGUI::CFrame *) override {}
        void onMouseEvent(VSTGUI::MouseEvent &event, VSTGUI::CFrame *f) override {
            if (!active || f == nullptr) return;
            if (event.type == VSTGUI::EventType::MouseMove) {
                event.consumed = true;
                // CFrame::dispatchMouseMoveEvent passes design coords to mouse
                // observers; convert back to physical frame pixels so every
                // IDropTarget receives the same coordinate space as Win32/XDnD.
                VSTGUI::CPoint phys = event.mousePosition;
                f->getTransform().transform(phys);
                lastPhysPos = phys;
                lastModifiers = event.modifiers;
                const bool inside = phys.x >= 0.0 && phys.y >= 0.0 &&
                                    phys.x <= f->getWidth() && phys.y <= f->getHeight();
                auto target = f->getDropTarget();
                VSTGUI::DragEventData data{package.get(), phys, event.modifiers};
                if (inside) {
                    if (!inFrame) {
                        xdnd.LeaveExternal();
                        inFrame = true;
                        entered = false;
                    }
                    VSTGUI::DragOperation op = VSTGUI::DragOperation::None;
                    if (target) {
                        if (!entered) {
                            op = target->onDragEnter(data);
                            entered = true;
                        } else {
                            op = target->onDragMove(data);
                        }
                    }
                    UpdateCursor(f, op, false);
                } else {
                    if (inFrame) {
                        if (target && entered) target->onDragLeave(data);
                        inFrame = false;
                        entered = false;
                    }
                    const bool accepted = xdnd.UpdateExternal();
                    UpdateCursor(f, accepted ? VSTGUI::DragOperation::Copy : VSTGUI::DragOperation::None, true);
                }
            } else if (event.type == VSTGUI::EventType::MouseUp) {
                event.consumed = true;
                // CFrame::dispatchMouseUpEvent passes physical frame pixels
                // straight to mouse observers (without inverse-transforming).
                const VSTGUI::CPoint phys = event.mousePosition;
                lastPhysPos = phys;
                lastModifiers = event.modifiers;
                const bool inside = phys.x >= 0.0 && phys.y >= 0.0 &&
                                    phys.x <= f->getWidth() && phys.y <= f->getHeight();
                if (inside && inFrame) {
                    if (auto target = f->getDropTarget()) {
                        target->onDrop(VSTGUI::DragEventData{package.get(), phys, event.modifiers});
                    }
                    xdnd.Cancel();
                } else {
                    if (inFrame && entered) {
                        if (auto target = f->getDropTarget()) {
                            target->onDragLeave(VSTGUI::DragEventData{package.get(), phys, event.modifiers});
                        }
                    }
                    xdnd.DropExternal();
                }
                Finish(f);
            } else if (event.type == VSTGUI::EventType::MouseCancel) {
                event.consumed = true;
                Cancel(f);
            }
        }

    private:
        void UpdateCursor(VSTGUI::CFrame *f, VSTGUI::DragOperation op, bool outside) const {
            if (onCursor) {
                onCursor(op, outside);
                return;
            }
            if (op == VSTGUI::DragOperation::Copy) f->setCursor(VSTGUI::kCursorCopy);
            else if (op == VSTGUI::DragOperation::Move) f->setCursor(VSTGUI::kCursorSizeAll);
            else f->setCursor(VSTGUI::kCursorNotAllowed);
        }

        void Finish(VSTGUI::CFrame *f) {
            if (f != nullptr) f->setCursor(VSTGUI::kCursorDefault);
            active = false;
            inFrame = false;
            entered = false;
            package = nullptr;
            onCursor = nullptr;
            auto cb = std::move(onEnd);
            onEnd = nullptr;
            if (cb) cb();
        }
    };
    LinuxDragObserver linuxDrag_;
    bool StartLinuxDrag(VSTGUI::SharedPointer<VSTGUI::IDataPackage> package,
                        const std::vector<std::string> &paths, std::function<void()> onEnd,
                        std::function<void(VSTGUI::DragOperation, bool outside)> onCursor = {});
#endif
    ClickObserver clickObserver_;
    FocusZone focusZone_ = FocusZone::kNone;
    void NoteClick(const VSTGUI::CPoint &point);
    std::string browserTapName_;
    double browserTapMs_ = 0.0;
    double folderOpenMs_ = -1.0e9; // the last sub-folder opened by a click (Browser, preset dialog)
    std::vector<std::string> browserRowMenuPaths_;
    // The row menu's rows (rebuilt per open, separators = kNone).
    enum class BrowserRowAction { kNone, kFavourite, kTrackSubmenu, kReveal, kTrash };
    std::vector<BrowserRowAction> browserRowMenuActions_;
    // The row menu's TRACK submenu: the row it hangs off (-1 = none) and,
    // while it is up, one (source track, destination track) per row.
    int browserTrackMenuIndex_ = -1;
    std::vector<std::pair<int, int>> browserTrackSubmenu_;
    std::vector<BrowserFile> browserTrashTargets_; // the row, or the selection it belongs to
    // Pad drag (a system drag of the pad's `.oxdpad`, see BeginPadDrag).
    int padDragSource_ = -1;
    std::filesystem::path padDragFile_;
    // PATTERNS chip drag (a system drag of the pattern as a `.mid`, see
    // BeginPatternDrag).
    int patternDragSource_ = -1;
    // Slot whose note a pad / mixer press started (-1 = the press only
    // selected): its release sends the note-off.
    int pressNoteSlot_ = -1;
    // The pad / engine menus' row -> action maps and their target.
    std::vector<PadMenuAction> padMenuActions_;
    std::vector<EngineMenuAction> engineMenuActions_;
    int menuPad_ = -1;
    std::uint16_t menuPadMask_ = 0;
    int menuEngine_ = -1;
    // Multi-pad sampler drag / trim gesture state.
    std::int32_t multiDragTag_ = -1;
    int multiDragStartValue_ = 0;
    bool multiParamGestureOpen_ = false;
    bool multiTrimGestureOpen_ = false;
    int multiTrimAnchorSample_ = 0;
    int multiTrimAnchorLength_ = 0;
    std::vector<SequencerMenuAction> sequencerMenuActions_;
    int menuSequencerPattern_ = 0;
    int menuSequencerPad_ = 0;
    // The scene rename & init dialog (double-click on a scene chip).
    winui::DrumsSceneDialog* sceneDialog_ = nullptr;
    winui::DrumsChordDialog* chordDialog_ = nullptr;
    int sceneDialogScene_ = -1;
    // SAVE dialog section (the top bar's Save = presets; the pad menu's
    // "Save pad as" / "Save kit as" = pads / kits).
    storage::DocumentKind saveKind_ = storage::DocumentKind::kPreset;
    // The preset FILE loaded last (the top bar's Save proposes its name;
    // the preset's `$PRESET` root).
    std::filesystem::path currentPresetFile_;
    // Host DPI scale and the user's window zoom (aspect-locked corner drag).
    // The design canvas is FIXED at kDesignWidth x kDesignHeight; physical
    // host sizes are design * userZoom_ * contentScale_ (CFrame::setZoom
    // maps drawing/mouse). The stored editor size (state-chunk SIZE tail,
    // shared with mac) is design * userZoom_ (logical, DPI-independent).
    double contentScale_ = 1.0;
    // The DEFAULT zoom, i.e. the window a brand new instance opens at. At 1.0
    // the 1360 x 853 canvas already fills a 1080p desktop cleanly with host
    // chrome (1.1 overflowed <1080p work areas and clipped the bottom controls).
    // Only a new instance before the user ever resized sees it (the constructor
    // overwrites it from the `oxo.editorWidth` preference, then from
    // GetLastEditorSize), so existing sessions keep their windows.
    double userZoom_ = 1.0;
    double totalZoom() const { return contentScale_ * userZoom_; }
    // EDITOR SIZE: per instance in the session (chunk size tail) + the
    // user's last width (preference `oxo.editorWidth`, a new instance's
    // start). Both follow the USER's resizes only (see onSize).
    int requestedWidth_ = -1;         // our zoom menu's resize (physical px), saved when applied
    double requestedZoom_ = 1.0;      // its zoom
    int scaleResizeWidth_ = -1;       // a resize for a new scale factor: nothing saved
    double sizeSettledAtMs_ = 0.0;    // host resizes before it are the host's own
    int pendingPreferenceWidth_ = 0;  // `oxo.editorWidth` to write, 0 = none
    double pendingPreferenceAtMs_ = 0.0;
    VSTGUI::CVSTGUITimer* idleTimer_ = nullptr;
    double inputMeterDb_ = -96.0;

    // Model (adopted from the engine on open; pushed only on user edits).
    oxo::sampler::SamplePresetDoc samplePreset_;
    std::uint64_t adoptedBlobGeneration_ = 0;
    std::string blobProviderCache_;
    // ONE slot, always selected (`kSlotCount` = 1); kept as a variable so the
    // slot-indexed hooks read the same way as on the mac.
    int selectedSlot_ = 0;
    // Attach cannot resize (no plugFrame yet), so the FIRST idle tick asks
    // for the design-fit window.
    bool initialSizeSynced_ = false;

    // Frame index 0: bg + the theme's background image + the top-bar strip.
    winui::Background* background_ = nullptr;

    // Top bar (OxoL.TopBar geometry)
    winui::PlayButton* playButton_ = nullptr;
    // Read-only (mac: it used to open the preset dialog and got hit by mistake).
    VSTGUI::CTextLabel* presetNameLabel_ = nullptr;
    VSTGUI::CTextLabel* presetSizeLabel_ = nullptr;
    winui::MiniKnob* volumeKnob_ = nullptr;
    winui::LastChangedLabel* lastChangedLabel_ = nullptr;
    // 0 = nothing showing; else the ms stamp the readout fades at.
    double lastChangedHideAtMs_ = 0.0;
    winui::TopBarChip* undoChip_ = nullptr;
    winui::TopBarChip* redoChip_ = nullptr;
    winui::TopBarChip* eqChip_ = nullptr;
    winui::TopBarChip* presetsChip_ = nullptr;
    winui::TopBarChip* saveChip_ = nullptr;
    winui::TopBarChip* menuChip_ = nullptr;
    // Red "Exit MIDI Learn" chip, shown only in learn mode (mac
    // `exitMIDILearnButton`) — the menu row's twin.
    winui::TopBarChip* exitMidiLearnChip_ = nullptr;
    std::string presetSizeSignature_;
    std::string presetSizeText_;

    // REC group (meter / INPUT chip / INPUT + MONITOR knobs / Rec button)
    winui::RecMeter* recMeter_ = nullptr;
    winui::InputToggle* inputToggle_ = nullptr;
    winui::Knob* recInputKnob_ = nullptr;
    winui::Knob* recMonitorKnob_ = nullptr;
    winui::RecButton* recButton_ = nullptr;
    // Input meter peak hold (mac `recInputMeterPeakDb`): the top level of the
    // last half second, and when it was reached.
    double inputMeterPeakDb_ = -96.0;
    double inputMeterPeakAtMs_ = 0.0;
    // INPUT ON: the Rec button is held (the take runs while it is).
    bool recHeld_ = false;
    // Kernel INPUT SYNC state (CaptureSyncState) + 0...1 grid phase, polled.
    int captureSyncState_ = 0;
    double captureSyncPhase_ = 0.0;
    // 0...1 position in the host's bar while recording, -1 = none (pie hidden).
    double captureBarPhase_ = -1.0;

    // Wave strip: the always-on waveform block, the button row under it, the
    // START / END / LOOP knobs in PAN's column with their minis.
    winui::InlineWaveform* waveform_ = nullptr;
    winui::RecordingBadge* recordingBadge_ = nullptr;
    winui::WaveButton* editButton_ = nullptr;
    winui::WaveButton* trimButton_ = nullptr;
    winui::GainField* gainField_ = nullptr;
    winui::DropdownField* singleCycleField_ = nullptr;
    winui::HSlider* wavePositionSlider_ = nullptr; // wavetable mode only
    winui::WaveButton* clearButton_ = nullptr;
    winui::WaveButton* loadButton_ = nullptr;
    winui::WaveButton* prevButton_ = nullptr;
    winui::WaveButton* nextButton_ = nullptr;
    // Index = target code - 1 (`ControlTarget.engineCode`, SamplerEngine::kControlTargetCount).
    std::array<int, 20> panelModulation_{};
    int panelWaveCount_ = 0; // the selected pad's wave count (the SLICE bar)
    winui::Knob* startKnob_ = nullptr;
    winui::Knob* endKnob_ = nullptr;
    winui::Knob* loopKnob_ = nullptr;
    winui::MiniKnob* randomKnob_ = nullptr;
    winui::Chip* loopModeChip_ = nullptr;
    winui::MiniKnob* xfadeKnob_ = nullptr;
    winui::Caption* xfadeLabel_ = nullptr;

    // Controls row
    winui::SegDisplay* rootSeg_ = nullptr;
    winui::Chip* voiceModeChip_ = nullptr;
    winui::Chip* voiceCountChip_ = nullptr;
    winui::MiniKnob* portamentoKnob_ = nullptr;
    winui::Chip* lfoTargetChip_ = nullptr;
    winui::Chip* filterBypassChip_ = nullptr;
    winui::Chip* lpfSlopeChip_ = nullptr;
    winui::MiniKnob* lpfKeyKnob_ = nullptr;
    winui::MiniKnob* bassCompKnob_ = nullptr; // TEMP tuning door
    winui::MiniKnob* envVelKnob_ = nullptr;
    // ENV2 (the filter's own ADSR) over the amp ADSR, dim while the ENV
    // amount knob follows ENV1; its label strip is the source switch.
    winui::MiniKnob* env2Knobs_[4] = {};
    winui::MiniKnob* analogKnob_ = nullptr;
    winui::Chip* chorusChip_ = nullptr;
    winui::MiniKnob* velLevelKnob_ = nullptr;
    winui::MiniKnob* sampleDelayKnob_ = nullptr;
    // Big knobs in kKnobSpecs order (see the .cpp): tags 6000+index, fields
    // via SlotKnobField.
    static constexpr int kKnobCount = 17;
    winui::Knob* knobs_[kKnobCount] = {};
    // The ENV group title: reads "ENV" / "ONE-SHOT", a click toggles.
    winui::GroupLabel* envGroupLabel_ = nullptr;

    winui::PresetBrowser* presetBrowser_ = nullptr;
    // SAVE mode's name field: a real platform edit control parked over the
    // browser's header hole, so caret / selection / clipboard are the OS's.
    VSTGUI::CTextEdit* presetNameEdit_ = nullptr;
    // LOAD SAMPLE dialog + its browsing state: the folder list (index 0 =
    // Factory when present, then the user's own), the sub-path inside the
    // selected folder, and the row -> path mapping of the current listing.
    // Simple's LOAD SAMPLE dialog is not built in Drums (the Browser is it);
    // the pointer stays null and the dialog checks fall through.
    winui::LoadSampleDialog* loadDialog_ = nullptr;
    static constexpr double kLoadDialogDoubleTapMs = 350.0;
    // Same contract in the PRESET browser: click loads, double click loads and
    // closes (`PickPresetFromBrowser`).
    std::string presetTapName_;
    double presetTapMs_ = 0.0;
    // About dialog (menu > About, mac `AboutDialog`).
    winui::AboutDialog* aboutDialog_ = nullptr;
    winui::TipsDialog* tipsDialog_ = nullptr;
    // The confirm/prompt layer and the prompt's field (same CTextEdit trick).
    winui::ModalDialog* modalDialog_ = nullptr;
#if defined(_WIN32) || defined(__linux__)
    update::HttpGet updateCheck_;
#endif
#if defined(__linux__)
    oxo::lx::Dialogs linuxDialogs_;
    winui::LinuxDialogVeil* linuxDialogVeil_ = nullptr;
#endif
    // The "Checking…" dialog is the one on screen (its result replaces it).
    bool updateCheckDialogOpen_ = false;
    VSTGUI::CTextEdit* modalPromptEdit_ = nullptr;
    bool modalPromptRequiresText_ = false;
    winui::SettingsDialog* settingsDialog_ = nullptr;
    winui::VoiceTuningDialog* voiceTuningDialog_ = nullptr;
    oxo::sampler::VoiceTuningConfig voiceTuning_;
    std::string settingsThemeError_;
    std::vector<wintheme::Theme> themeMenuThemes_;
    // The decoded buffer the waveform draws, and what it was decoded from
    // (slot | sampleID | length — mac `currentWaveformSourceKey`).
    std::string waveformSourceKey_;
    // The LOAD dialog's audition (the engine's RAW preview over the trim).
    bool waveformAuditionPlaying_ = false;
    // MONITOR level of the audition path (mac `auditionMonitorLevel`):
    // session state, never saved.
    int auditionMonitorLevel_ = 71;
    // Audio editor: the model (owned here), its view (rebuilt with the UI),
    // the slot sample id it was loaded from (SyncAudioEditorToSlot), the two
    // user preferences it mirrors (preferences.json) and the last range pushed
    // to the kernel.
    winui::AudioEditorModel audioEditor_;
    winui::EqModel eq_;
    winui::EqView* eqView_ = nullptr;
    // The mixer's TRACK EQ (DL::Mixer::kEq) and the engine the analyzer tap
    // was last aimed at (-1 = the selected pad, -2 = never: re-stated).
    winui::EqModel trackEq_;
    winui::EqView* trackEqView_ = nullptr;
    // The mixer's DELAY FEEDBACK EQ (DL::Mixer::kDelayEq). The analyzer
    // target: a track EQ = its engine, a delay EQ = kEngineCount + engine.
    winui::EqModel delayEq_;
    winui::EqView* delayEqView_ = nullptr;
    int lastEqAnalyzerTrack_ = -2;
    std::vector<float> eqAnalyzerScratch_;
    winui::AudioEditorView* audioEditorView_ = nullptr;
    std::string audioEditorSourceID_;
    bool audioEditorMidiCaptureEnabled_ = false;
    bool audioEditorLoopEnabled_ = false;
    bool audioEditorPreviewed_ = false;
    struct EditorMidiCaptureRange {
        int start = -1, end = -1;
        bool loop = false;
        bool operator==(const EditorMidiCaptureRange &o) const { return start == o.start && end == o.end && loop == o.loop; }
    };
    EditorMidiCaptureRange lastPushedEditorMidiCaptureRange_;
    bool audioEditorPreviewSeenActive_ = false;
    int audioEditorPreviewIdleTicks_ = 0;

    // ---- Theme (mac `SampleStore` knob theme, `OxoWinTheme.h`) -------------
    //
    // `theme_` is what this editor paints with; `winui::T` is refreshed from
    // it on every idle tick and before every background draw (see
    // winui::Background). The colours the views COPY at build time make a
    // theme change a full `RebuildUi`, deferred to the idle tick. Each
    // instance owns its own theme (saved in the host chunk's session theme
    // tail, never in .oxd files); `<root>/PresetStorage/theme.json` is only
    // the starting default for new instances.
    wintheme::Theme theme_ = wintheme::BuiltinDefault();
    bool uiRebuildPending_ = false;
    VSTGUI::SharedPointer<VSTGUI::CBitmap> backgroundBitmap_;
    // The zoom menu (logo click) lists the themes beside the zoom steps; rows
    // past the steps map to `zoomMenuThemes_`.
    std::vector<wintheme::Theme> zoomMenuThemes_;
    // Undo timeline: states, the cursor into them, the coalescing clock and
    // the pause counter (see HistoryPause). `audioRefs_`/`audioRefIds_` mirror
    // the live slots' audio so a snapshot can share the blob instead of
    // copying it.
    std::vector<HistoryEntry> history_;
    std::size_t historyIndex_ = 0;
    double lastHistoryCommitMs_ = 0.0;
    int historyPaused_ = 0;
    std::array<std::shared_ptr<const std::vector<std::uint8_t>>,
               (std::size_t)oxo::sampler::kSlotCount> audioRefs_;
    std::array<std::string, (std::size_t)oxo::sampler::kSlotCount> audioRefIds_;
    // The same sharing per round-robin layer, keyed on the layer's sample id.
    struct LayerAudioRef {
        std::string sampleID;
        std::shared_ptr<const std::vector<std::uint8_t>> data;
    };
    std::array<std::vector<LayerAudioRef>, (std::size_t)oxo::sampler::kSlotCount> layerAudioRefs_;
    // mac SampleStore: 0.6 s coalescing (a knob drag is ONE step), 50 steps,
    // and 32 MB of audio held by the history on top of the current preset.
    static constexpr double kHistoryCoalesceMs = 600.0;
    static constexpr std::size_t kHistoryDepthLimit = 50;
    static constexpr std::size_t kHistoryAudioByteLimit = 32000000;
    static constexpr std::size_t kHistoryAudioByteWarning = 16000000;
    static constexpr std::size_t kHistoryAudioByteCritical = 28800000; // 90%

    // Which dialog the one browser view is showing, and whether the Save
    // button is waiting for the second (confirming) click on an overwrite.
    winui::PresetBrowser::Mode presetMode_ = winui::PresetBrowser::Mode::kLoad;
    bool overwriteArmed_ = false;
    // mac: `String(preset.presetName.prefix(30))`.
    static constexpr std::size_t kPresetNameMaxLength = 30;
    // Library navigation: the folder being browsed ("" = Home), the folders
    // offered, and the files of the current folder (row index -> path).
    std::string presetFolder_;
    // FACTORY presets: a read-only TREE in the bundle, so it needs a sub-path
    // of its own (the user library is flat per folder).
    bool presetInFactory_ = false;
    std::vector<std::string> presetFactorySubPath_;
    std::vector<std::string> presetFolders_;
    std::vector<oxo::vst3::storage::PresetEntry> presetFiles_;
    winui::DropdownList* dropdown_ = nullptr;
    // The app-drawn tooltips, over everything (BuildUi adds it last).
    winui::TooltipView* tooltip_ = nullptr;
    std::vector<MenuAction> menuActions_;
    std::vector<ExportImportAction> exportImportActions_;
    // Which menu row the Export/Import submenu hangs off (the menu is rebuilt
    // each time and conditional rows shift the index).
    int exportImportMenuIndex_ = -1;
    // Same for the "UI size" submenu (the logo menu's zoom steps); true while
    // it is the submenu a pick answers to.
    int uiSizeMenuIndex_ = -1;
    bool uiSizeSubmenuOpen_ = false;
    // The menu's preset clipboard is a FILE (`storage::SlotClipboardPath`), not
    // a member: it must cross plugin instances and outlive the editor, like
    // the mac's. Audio included.
    // MIDI learn: the persisted CC-per-element table, the mode (never
    // persisted — learn mode does not survive the editor, like the mac's) and
    // the armed element.
    winui::MidiLearnOverlay* midiLearnOverlay_ = nullptr;
    winui::MidiLearnOverlay* mixerLearnOverlay_ = nullptr; // the selected pad's mixer sends
    winui::MidiLearnOverlay* globalLearnOverlay_ = nullptr; // scenes, track mute/level, master volume
    std::vector<std::int32_t> midiMappings_;
    // AUTOMATION: the element values the host has already been told about
    // (see ReportParameterEdits). Seeded by the silent pass at adoption,
    // before any edit can happen.
    std::array<std::array<int, (std::size_t)oxo::sampler::kMidiMapElementCount>,
               (std::size_t)oxo::sampler::kSlotCount> reportedElementValues_{};
    static constexpr std::size_t kMaxReportedParameterEdits = 2;
    bool midiLearnActive_ = false;
    int midiLearnSelection_ = -1;
    std::int32_t lastCCSeenToken_ = 0;
    DropdownKind dropdownKind_ = DropdownKind::kNone;
};

} // namespace vst3
} // namespace oxo
