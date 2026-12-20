//
//  DrumsEngineBridge.swift
//  Oxo Drums — the Swift side of one plugin instance, shared by the mac VST3
//  editor and the iPad AUv3 view controller. AU-side (not Shared/) because
//  the standalone app has no engine and must not compile it.
//
//  Owns the two stores (SampleStore = the Oxo Simple panel editing the
//  SELECTED pad, DrumsStore = the document's summary + view state), installs
//  every `hosted*` seam on them, and polls the engine at 30 Hz. Everything the
//  engine does is reached through `DrumsEngineInterface`, which the VST3
//  implements over its C hook table and the AU over the C++ kernel +
//  OxoDrumsDocumentEngine (C++ interop). Nothing here touches AppKit / UIKit:
//  windows, drops, key monitors stay with the platform holder.
//
//  Two-call blob protocol everywhere: the engine encodes into a cache and
//  reports the size, the caller copies it out (see the `*Data()` helpers).
//

import Foundation

// MARK: - The engine as the bridge sees it

/// Callback the engine pulls the panel's live one-slot preset through at
/// save time (so a save with an open editor carries the pending knob edits
/// without encoding megabytes of base64 on every edit).
typealias DrumsBlobProvider = () -> Data?

protocol DrumsEngineInterface: AnyObject {
    // ---- kernel: playback / audition / capture (Simple's AU surface) ----
    func slotPreviewNoteOn(slot: Int, note: Int)
    func slotPreviewNoteOff(slot: Int, note: Int)
    /// `followEditorLoop` = the audio editor's Play: loops while the editor's
    /// Loop toggle (stated by `setEditorMidiCaptureRange`) is ON, live.
    func auditionStart(slot: Int, start: Int, end: Int, gainDb: Int, followEditorLoop: Bool)
    func auditionStop()
    func previewSample(_ wav: Data)
    func setEditorMidiCaptureRange(start: Int, end: Int, loop: Bool)
    func readAnalyzer(point: Int, into dest: UnsafeMutablePointer<Float>, count: Int) -> Int
    func hostSampleRate() -> Double
    func eqLfoOctaves() -> Float
    func setAuditionMonitorKnob(_ knob: Int)
    func setBypassIndividualOutputs(_ bypass: Bool)
    func resetPitchBend()
    func setInputCaptureConfig(mode: Int, gain: Int, monitor: Int)
    /// INPUT CHROME (desktop VST3 / AUv2, OxoChromeAudioBridge.h): whether the
    /// engine has the localhost server, its status (hook `chromeInputStatus`),
    /// the process-wide user-preference switch and the streamed page's title.
    /// The AU has none of it (defaults below).
    var supportsChromeInput: Bool { get }
    func chromeInputStatus() -> Int
    func setChromeInputAllowed(_ allowed: Bool)
    func chromeSourceTitle() -> String?
    func setCaptureSyncQuantum(_ quarterBars: Int)
    func captureStart(slot: Int)
    func captureStop(slot: Int)
    func applyMidiMappings(_ values: [Int32])
    func applyVoiceTuning(_ values: [Int32])
    /// `inPlace` = the audio editor's edit: same format = no cut (kernel `loadSlotSample`).
    func loadSlotSample(slot: Int, samples: [Float], sampleRate: Double, channels: Int, inPlace: Bool)
    func applyConfig(_ values: [Int32])
    func padNoteOn(slot: Int, velocity: Int)
    func padNoteOff(slot: Int)
    func padStop(slot: Int)
    func setLiveStepRecord(_ on: Bool)
    /// PAD PLAY MODE (`DrumsPadPlayMode` raw value), pushed every poll.
    func setPadPlayMode(_ mode: Int32)
    func setMidiInCaptureChannel(_ zeroBasedOrMinus1: Int32)
    /// Host automation (VST3 only): a control move as a parameter GESTURE /
    /// a silent VALUE sync. The AU has no such parameters: no-ops.
    func sendParameterEdit(slot: Int, element: Int, value: Int)
    func syncParameterValue(slot: Int, element: Int, value: Int)

    // ---- kernel polls ----
    /// One 64-slot word of the activity mask (0 = slots 0..63, 1 = 64..127).
    func slotActivityMask(word: Int) -> UInt64
    func controlModulation(slot: Int, targetCode: Int) -> Int
    /// Any pad's (slot = engine * 16 + pad, no panel mapping): the mixer rings.
    func padControlModulation(slot: Int, targetCode: Int) -> Int
    func inputMeterDb() -> Float
    func captureSyncState() -> Int
    func captureSyncPhase() -> Float
    func captureBarPhase() -> Float
    func voicePlayheadPosition(voice: Int) -> Float
    func auditionPlayheadPosition() -> Float
    func popMidiCCChangeEvent() -> Int32
    func lastCCSeen() -> Int32
    func dequeueFinishedCaptureSlotIndex() -> Int32
    func finishedCaptureFrameCount() -> Int32
    func finishedCaptureChannelCount() -> Int32
    func finishedCaptureSampleRate() -> Double
    func copyFinishedCaptureFrames(into dest: UnsafeMutablePointer<Float>, capacity: Int) -> Int32
    func releaseFinishedCapture()
    func captureMaxFrames() -> Int32
    func playheadStep(engine: Int) -> Int32
    func launchProgress(engine: Int) -> Double
    func isResyncArmed() -> Bool
    func measureProgress() -> Double

    // ---- document (OxoDrumsDocumentEngine) ----
    func pushPresetBlob(_ simplePresetJSON: Data)
    func presetBlob() -> Data?
    func sessionThemeId() -> String?
    func setSessionThemeId(_ id: String?)
    func restoredBlobGeneration() -> UInt64
    func documentRevision() -> UInt64
    /// DecodeStatus as an int: 0 ok / 1 newer version / 2 malformed / 3 not ours.
    /// SAMPLE FILES: a document references its audio (DrumsCore/SampleFiles
    /// .hpp). `presetFolder` = the folder of the FILE the bytes come from /
    /// go to (its `$PRESET/...` refs), nil for a clipboard. Encoding a file
    /// is a persist point (edited audio gets its file under `$LIBRARY`);
    /// `consolidate` copies every sample into `<name>.samples` beside it.
    func loadDocument(_ data: Data, presetFolder: String?) -> Int32
    /// `$LIBRARY` of the sample refs = `OxoStorage.libraryURL` (the mac engine
    /// has the same default; re-stated on attach and on a location change).
    func setSampleDataFolder(_ path: String)
    /// Desktop: the engine picks the process's `$FACTORY` again (Oxo Factory
    /// installed / removed while the host runs); iPad: nothing.
    func repickSampleFactoryFolder()
    /// The importer's report JSON (see OxoDrumsDocumentEngine::ImportGeistFile).
    func importGeistFile(path: String) -> Data?
    func documentBlob(presetFolder: String?, consolidate: Bool) -> Data?
    /// EXPORT: a preset as a self-contained file for `exportFolder`, its
    /// samples copied into `<exportFolder>/<name>.samples`. `data` nil = the
    /// current preset, else a preset file read from `sourceFolder`. The
    /// document is not touched; nil = failed.
    func exportPreset(_ data: Data?, sourceFolder: String?, exportFolder: String, name: String) -> Data?
    func documentSummary() -> Data?
    func selectedSlot() -> Int
    func setSelectedPad(engine: Int, pad: Int)
    /// The sequencer's zoom / pan (saved with the preset, no revision bump).
    func setSequencerView(zoom: Double, center: Double)
    func clearPad(slot: Int)
    /// A file referenced in place (the engine reads WAV / AIFF); false = it
    /// cannot read it, convert and use `loadPadSample` / `addPadSampleLayer`.
    func loadPadSampleFile(slot: Int, path: String, append: Bool) -> Bool
    func loadPadSample(slot: Int, wav: Data, name: String)
    /// ROUND-ROBIN layers of a pad (see DocumentHost "ROUND-ROBIN layers").
    func addPadSampleLayer(slot: Int, wav: Data, name: String)
    func removePadSampleLayer(slot: Int, layer: Int)
    func clearPadSampleLayers(slot: Int)
    func setPadVisibleLayer(slot: Int, layer: Int)
    func swapPads(_ a: Int, _ b: Int)
    func copyPad(from: Int, to: Int)
    func initializeDocument()
    func documentIsDefault() -> Bool
    func setPadChokeGroup(slot: Int, group: Int)
    func renamePad(slot: Int, name: String)
    func renameEngine(engine: Int, name: String)
    func renameKit(engine: Int, name: String)
    func renameScene(scene: Int, name: String)
    func initializeEngine(engine: Int, scope: DrumsEngineInitScope)
    /// A track / pad / kit FILE (folder given; `name` = the typed name,
    /// becomes the track's / pad's / kit's) or the clipboard (nil folder).
    func engineDocument(engine: Int, presetFolder: String?, consolidate: Bool, name: String?) -> Data?
    /// A TRACK into `targetTrack` (-1 = the selected one): a `.oxdtrack`
    /// (`sourceTrack` ignored) or track `sourceTrack` of a `.oxd` preset.
    /// loadDocument's statuses.
    func loadTrack(_ data: Data, presetFolder: String?, sourceTrack: Int, targetTrack: Int) -> Int32
    /// A preset's tracks: `[{"name", "empty"} x4]` JSON (`[]` for anything else).
    func trackList(_ data: Data) -> Data?
    func padDocument(slot: Int, presetFolder: String?, consolidate: Bool, name: String?) -> Data?
    func kitDocument(engine: Int, presetFolder: String?, consolidate: Bool, name: String?) -> Data?
    func patternDocument(engine: Int) -> Data?
    /// The sequencer CLIPBOARDS: pattern `pattern` of `engine` (or pad
    /// `pad`'s lanes of it) as the clipboard document; the paste writes one
    /// back (one undo step). loadDocument's statuses.
    func sequencerClipboard(engine: Int, kind: DrumsSequencerClipboard, pattern: Int, pad: Int) -> Data?
    func pasteSequencerClipboard(_ data: Data, engine: Int, kind: DrumsSequencerClipboard, pattern: Int, pad: Int) -> Int32
    func patternEdit(engine: Int, command: Int, _ a: Int32, _ b: Int32, _ c: Int32, _ d: Int32, _ e: Int32) -> Int32
    func resolvePendingLaunches() -> Bool
    func drainRecordedHits() -> Bool
    func historyUndoDepth() -> Int
    func historyPushCount() -> Int
    func historyCanRedo() -> Bool
    func historyUndo() -> Bool
    func historyRedo() -> Bool
    func setBlobProvider(_ provider: DrumsBlobProvider?)
#if os(iOS)
    func laneExpandedByEngine() -> [Bool]
    func setLaneExpandedByEngine(_ flags: [Bool])
#endif
}

extension DrumsEngineInterface {
    func sendParameterEdit(slot: Int, element: Int, value: Int) {}
    func syncParameterValue(slot: Int, element: Int, value: Int) {}
    var supportsChromeInput: Bool { false }
    func chromeInputStatus() -> Int { 0 }
    func setChromeInputAllowed(_ allowed: Bool) {}
    func chromeSourceTitle() -> String? { nil }
}

// MARK: - The bridge

final class DrumsEngineBridge {
    /// The Oxo Simple panel's store: edits the SELECTED pad (see DrumsStore).
    let store = SampleStore()
    /// The Drums document's Swift side (summary + view state), one per instance.
    let drums = DrumsStore()
    let engine: DrumsEngineInterface
    private let sampleLibrary = SampleLibrary()

    private var lastDocumentRevision: UInt64 = UInt64.max
    /// The engine whose pattern `drums.pattern` holds (-1 = none yet): the
    /// store selects optimistically, so the summary cannot be compared
    /// against it to spot an engine change.
    private var patternEngine = -1
    private var pollTimer: Timer?
    private var previousSampleIDs: [String]
    private var lastCCSeenToken: Int32 = 0
    private var lastRestoredGeneration: UInt64 = 0
    /// AUTOMATION: the element values the host has already been told about
    /// (see reportParameterEdits).
    private var reportedElementValues: [[Int]] =
        Array(repeating: Array(repeating: Int.min, count: MIDILearnElement.allCases.count),
              count: SamplePreset.slotCount)
    /// The panel's elements with a per-slot parameter: everything but the
    /// scene buttons and the pad sends (kit fields: the document engine
    /// reports those itself, `SyncKernelEdits` / `PatternEdit`).
    private static let automatableElements: [MIDILearnElement] =
        MIDILearnElement.allCases.filter { $0.sceneIndex == nil && !$0.isPadSend }
    private static let maxReportedParameterEdits = 2
    private(set) var isInvalidated = false
    /// True while the store is being loaded FROM the engine's own blob
    /// (editor open, project revert): the kernel already holds those exact
    /// samples and config, so adoptPreset must not re-push them —
    /// LoadSlotSample kills the slot's voices and would cut held notes.
    private var isRestoringFromEngine = false
    /// A MIXER level drag holds one engine EditGroup open (see hostedPadMixGesture).
    private var padMixGestureOpen = false
    /// The panel's blob went in during the open pattern gesture (a SEND /
    /// kit FX knob drag): once is enough, the panel cannot change meanwhile.
    private var panelPushedInPatternGesture = false
    /// The engine the analyzer tap follows (the mixer's open TRACK EQ, -1 =
    /// the selected pad) as last told to the engine; -2 = never told (the
    /// first poll re-states it: an editor reopened over a stale target).
    private var lastEqAnalyzerTrack = -2

    private static let captureFileDateFormatter: DateFormatter = {
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.timeZone = TimeZone.current
        formatter.dateFormat = "yyyyMMdd-HHmmss" // the engine's materialized files use the same stamp
        return formatter
    }()

    /// The pad's name with the characters a file name cannot hold replaced
    /// (the engine's SanitizeFileStem rule).
    private static func fileStem(forPadName name: String) -> String {
        var stem = name.map { "/\\:*?\"<>|".contains($0) || ($0.asciiValue ?? 32) < 32 ? "-" : String($0) }.joined()
        while let last = stem.last, last == " " || last == "." { stem.removeLast() }
        while stem.first == " " { stem.removeFirst() }
        return stem.isEmpty ? "sample" : stem
    }

    /// Wires both stores to the engine. The caller adds its platform seams
    /// (zoom / window fit, drops) and then calls `start()`.
    init(engine: DrumsEngineInterface, isInstrument: Bool) {
        self.engine = engine
        self.previousSampleIDs = Array(repeating: "", count: SamplePreset.slotCount)
        store.hostedIsInstrument = isInstrument
        store.hostedSupportsChromeInput = engine.supportsChromeInput
        wireStore()
        // The user confirmed "Replace" in the preserve-mode dialog: push the
        // live document over the preserved engine blob (the push is a no-op
        // while preserve mode is active, see pushPresetBlobNow).
        store.hostedPreservedStateOverwriteConfirmed = { [weak self] in
            self?.pushPresetBlobNow()
        }
        // Install the document/selection/history seams BEFORE any load, so
        // the first save already carries both halves.
        wireDrumsStore()
    }

    /// The engine ALWAYS holds a document (a default one at least), so the
    /// panel always has a selected pad to show. Loads it, re-states the
    /// session settings and starts the poll.
    func start() {
        restorePresetFromEngine()
        store.applySessionThemeId(engine.sessionThemeId())
        refreshDocumentSummary()
        refreshPattern()
        lastRestoredGeneration = engine.restoredBlobGeneration()
        reportMissingSamples()
        store.pushHostedInputConfig()
        store.pushMIDIMappingsToEngine()
        store.pushVoiceTuningToEngine()
        store.presentTipsIfNeeded()
        installBlobProvider()
        startPolling()
    }

    // MARK: Store wiring

    private func wireStore() {
        let engine = self.engine

        // The adoptPreset flow: slots whose sampleID changed get their
        // embedded audio decoded into the kernel, then the config follows
        // (mailbox order guarantees the preset's trims win).
        store.hostedAdoptPreset = { [weak self] preset in
            self?.adoptPreset(preset)
        }
        store.hostedSetSessionThemeId = { id in
            engine.setSessionThemeId(id)
        }
        // OXO DRUMS document seams (TRANSITIONAL, see SampleStore): a Drums
        // file goes to the engine, which applies it and hands the selected
        // pad back as this store's one-slot preset.
        store.hostedLoadDrumsDocument = { [weak self] data, fileURL in
            self?.loadDrumsDocument(data, fileURL: fileURL)
        }
        store.hostedEncodeDrumsDocument = { [weak self] preset, fileURL, consolidate in
            self?.encodeDrumsDocument(merging: preset, fileURL: fileURL, consolidate: consolidate)
        }
        // Menu Export: the current preset (the panel merged first) or a
        // library file, its samples copied beside the export.
        store.hostedExportDrumsPreset = { [weak self] file, exportFolder, name in
            guard let self, !isInvalidated else { return nil }
            if file == nil { pushPresetBlobNow() }
            return engine.exportPreset(file?.data, sourceFolder: file?.folder.path,
                                       exportFolder: exportFolder.path, name: name)
        }
        // `$LIBRARY` of the sample refs = the library root (Settings: a
        // location change re-states it through the same seam).
        store.hostedSetLibraryFolder = { url in engine.setSampleDataFolder(url.path) }
        if let library = OxoStorage.libraryURL { engine.setSampleDataFolder(library.path) }
        // `$FACTORY`: re-picked with the Swift twin at every Browser relist
        // and editor open (SampleStore.repickFactoryFolder).
        store.hostedRepickFactoryFolder = { engine.repickSampleFactoryFolder() }
        store.repickFactoryFolder()
        store.hostedBeginSlotPreview = { slot, note in
            engine.slotPreviewNoteOn(slot: slot, note: note)
        }
        store.hostedEndSlotPreview = { slot, note in
            engine.slotPreviewNoteOff(slot: slot, note: note)
        }
        store.hostedBeginAudition = { [weak self] slot in
            guard let self, (0..<SamplePreset.slotCount).contains(slot) else { return }
            let frameCount = max(0, self.store.preset.slot.sampleLengthSmpl)
            engine.auditionStart(slot: slot, start: 0, end: frameCount, gainDb: 0, followEditorLoop: false)
        }
        store.hostedEndAudition = {
            engine.auditionStop()
        }
        store.hostedPreviewSampleData = { data in
            engine.previewSample(data)
        }
        store.hostedBeginWaveformAudition = { [weak self] slot, start, end, gainDb in
            guard let self, (0..<SamplePreset.slotCount).contains(slot) else { return }
            let frameCount = max(0, self.store.preset.slot.sampleLengthSmpl)
            let clampedStart = min(max(start, 0), max(frameCount - 1, 0))
            let clampedEnd = min(max(end, clampedStart + 1), frameCount)
            let clampedGain = min(max(gainDb, -12), 12)
            engine.auditionStart(slot: slot, start: clampedStart, end: clampedEnd, gainDb: clampedGain, followEditorLoop: false)
        }
        store.hostedEndWaveformAudition = {
            engine.auditionStop()
        }
        store.hostedBeginEditorPreview = { slot, start, end in
            engine.auditionStart(slot: slot, start: start, end: end, gainDb: 0, followEditorLoop: true)
        }
        store.hostedSetEditorMidiCaptureRange = { start, end, loop in
            engine.setEditorMidiCaptureRange(start: start, end: end, loop: loop)
        }
        store.hostedReadAnalyzer = { point, dest, count in
            engine.readAnalyzer(point: point, into: dest, count: count)
        }
        store.hostedHostSampleRate = { engine.hostSampleRate() }
        store.hostedEqLfoOctaves = { Double(engine.eqLfoOctaves()) }
        store.hostedSetAuditionMonitorLevel = { level in
            engine.setAuditionMonitorKnob(level)
        }
        // The engine outlives the editor: re-state the level on every attach.
        store.syncAuditionMonitorLevel()
        store.hostedSetBypassIndividualOutputs = { bypass in
            engine.setBypassIndividualOutputs(bypass)
        }
        store.syncBypassIndividualOutputs()
        store.hostedResetPitchBend = {
            engine.resetPitchBend()
        }
        store.hostedSetInputCaptureConfig = { mode, gain, monitor in
            engine.setInputCaptureConfig(mode: mode, gain: gain, monitor: monitor)
        }
        // INPUT CHROME's process-wide switch = the user preference, re-read and
        // re-stated at every open (another instance may have changed it).
        store.hostedSetChromeInputAllowed = { allowed in
            engine.setChromeInputAllowed(allowed)
        }
        if engine.supportsChromeInput {
            store.reloadChromeInputPreference()
            engine.setChromeInputAllowed(store.chromeInputEnabled)
        }
        store.hostedSetCaptureSyncQuantum = { quarterBars in
            engine.setCaptureSyncQuantum(quarterBars)
        }
        store.hostedBeginSlotCapture = { slot in
            engine.captureStart(slot: slot)
        }
        store.hostedEndSlotCapture = { slot in
            engine.captureStop(slot: slot)
        }
        store.hostedApplyMIDIMappings = { values in
            engine.applyMidiMappings(values)
        }
        store.hostedApplyVoiceTuning = { values in
            engine.applyVoiceTuning(values)
        }

        // LOAD dialog / Browser: folder/file browsing + import through
        // SampleLibrary (the library resolves each platform's paths through
        // OxoStorage).
        let library = self.sampleLibrary
        // The places with a plain root: the Browser's fixed rows, the packs,
        // Simple's Factory samples and Recordings (a take's source folder).
        // nil = a bookmarked / transient folder (security-scoped, the
        // library's).
        let privateRoot: (String) -> URL? = { folderID in
            if let root = DrumsLibrary.BrowserRoot(rawValue: folderID) { return root.url }
            if let pack = DrumsLibrary.packURL(folderID: folderID) { return pack }
            switch folderID {
            case SampleStore.factoryFolderID: return library.factoryURL
            case SampleStore.recordingsFolderID: return library.recordingsURL
            default: return nil
            }
        }
        store.hostedListBookmarkedFolders = {
            library.bookmarkedFolders().map {
                LoadDialogFolder(id: $0.id, name: $0.name, deletable: true, sizeBytes: nil)
            }
        }
        store.hostedListFolderFiles = { folderID, pathComponents in
            if folderID == SampleStore.recordingsFolderID {
                return library.listRecordingsEntries(pathComponents: pathComponents)
            }
#if os(iOS) && DEBUG
            if folderID == DrumsLibrary.BrowserRoot.debugStorage.rawValue, let root = privateRoot(folderID) {
                return library.listAllEntries(rootURL: root, pathComponents: pathComponents)
            }
#endif
            if let root = privateRoot(folderID) {
                return library.listEntries(rootURL: root, pathComponents: pathComponents)
            }
            return library.listEntries(inBookmarkedFolder: folderID, pathComponents: pathComponents)
        }
        store.hostedDeleteLoadDialogFile = { folderID, relativePath in
            library.deleteFileInLoadDialogFolder(folderID, relativePath: relativePath)
        }
        store.hostedRecordingsPurgePreview = { library.recordingsPurgePreview() }
        store.hostedPurgeRecordings = { library.purgeRecordings() }
        store.hostedAddBookmarkedFolder = { url in
            library.addBookmarkedFolder(url).map {
                LoadDialogFolder(id: $0.id, name: $0.name, deletable: true, sizeBytes: nil)
            }
        }
        store.hostedRemoveBookmarkedFolder = { folderID in
            library.removeBookmarkedFolder(id: folderID)
        }
        store.hostedReorderBookmarkedFolders = { ids in
            library.reorderBookmarkedFolders(ids)
        }
        store.hostedImportSample = { folderID, relativePath in
            if let root = privateRoot(folderID) {
                guard let url = library.resolveFileURLForLoadDialog(rootURL: root, relativePath: relativePath) else { return nil }
                return try? SampleLibrary.embeddedSampleData(fileURL: url)
            }
            return try? library.importSample(fromBookmarkedFolder: folderID, relativePath: relativePath)
        }
        store.hostedRegisterDroppedFolder = { url in
            library.registerTransientFolder(url).id
        }
        store.hostedLoadDialogFileURL = { folderID, relativePath in
            if let root = privateRoot(folderID) {
                return library.resolveFileURLForLoadDialog(rootURL: root, relativePath: relativePath)
            }
            return library.fileURL(inBookmarkedFolder: folderID, relativePath: relativePath)
        }
        store.hostedLoadDialogDirectoryURL = { folderID, pathComponents in
            if let root = privateRoot(folderID) {
                return library.directoryURL(rootURL: root, pathComponents: pathComponents)
            }
            return library.directoryURL(inBookmarkedFolder: folderID, pathComponents: pathComponents)
        }
    }

    // MARK: Drums store (pads / engine tabs -> the engine's document)

    private func wireDrumsStore() {
        let engine = self.engine
        drums.hostedSelectPad = { [weak self] engineIndex, pad in
            guard let self, !isInvalidated else { return }
            // The panel's edits belong to the pad it was showing: merge them
            // into the document BEFORE the selection moves, then reload the
            // panel from the newly selected pad.
            pushPresetBlobNow()
            engine.setSelectedPad(engine: engineIndex, pad: pad)
            adoptEngineDocumentChanges()
        }
        drums.hostedSetSequencerView = { [weak self] zoom, center in
            guard let self, !isInvalidated else { return }
            engine.setSequencerView(zoom: zoom, center: center)
        }
#if os(iOS)
        drums.laneExpandedByEngine = engine.laneExpandedByEngine()
        drums.hostedSetLaneExpanded = { [weak self] flags in
            guard let self, !isInvalidated else { return }
            engine.setLaneExpandedByEngine(flags)
        }
#endif
        drums.hostedPadNoteOn = { slot, velocity in
            engine.padNoteOn(slot: slot, velocity: velocity)
        }
        drums.hostedPadNoteOff = { slot in
            engine.padNoteOff(slot: slot)
        }
        drums.hostedPadStop = { slot in
            engine.padStop(slot: slot)
        }
        // EVERY document edit that rebuilds the kernel's 64-pad config from
        // the document must see the panel's pending edits first
        // (pushPresetBlobNow): the panel's live knob patches only exist in
        // the kernel until merged, and a rebuild from the document — a mute
        // on ANOTHER pad, a choke group, a load — would revert the selected
        // pad's tune / release / ... to the document's values.
        drums.hostedClearPad = { [weak self] slot in
            guard let self, !isInvalidated else { return }
            pushPresetBlobNow()
            engine.clearPad(slot: slot)
            adoptEngineDocumentChanges()
        }
        // A file onto a pad: REFERENCED in place when the engine reads it
        // (WAV / AIFF, `loadPadSampleFile`); anything else (mp3, flac, caf,
        // ...) is converted here into a WAV blob the engine writes to
        // `$LIBRARY/User/Generated/Imported`. The ones that read neither way are reported once.
        // Returns false when nothing landed.
        let sampleLibrary = self.sampleLibrary
        let loadFile: (_ slot: Int, _ url: URL, _ append: Bool) -> Bool = { slot, url, append in
            sampleLibrary.withBookmarkedFolderAccess(containing: url) {
                if engine.loadPadSampleFile(slot: slot, path: url.path, append: append) { return true }
                guard let embedded = try? SampleLibrary.embeddedSampleData(fileURL: url) else { return false }
                let name = url.deletingPathExtension().lastPathComponent
                if append {
                    engine.addPadSampleLayer(slot: slot, wav: embedded.sampleData, name: name)
                } else {
                    engine.loadPadSample(slot: slot, wav: embedded.sampleData, name: name)
                }
                return true
            }
        }
        let loadFiles: (_ slot: Int, _ urls: [URL]) -> Bool = { [weak self] slot, urls in
            guard let self else { return false }
            var landed = false
            var failed: [String] = []
            for url in urls {
                if loadFile(slot, url, landed) {
                    landed = true
                } else {
                    failed.append(url.lastPathComponent)
                }
            }
            if !failed.isEmpty {
                store.dialog = DialogRequest(kind: .alert, title: "Load sample",
                                             message: "Could not read \"\(failed.joined(separator: "\", \""))\".")
            }
            return landed
        }
        drums.hostedLoadPadFile = { [weak self] slot, url in
            guard let self, !isInvalidated else { return false }
            pushPresetBlobNow()
            guard loadFiles(slot, [url]) else { return false }
            adoptEngineDocumentChanges()
            return true
        }
        store.hostedLoadBrowserSampleFile = { [weak self] url in
            guard let self else { return }
            _ = drums.hostedLoadPadFile?(drums.selectedSlot, url)
        }
        // Wave strip "<" / ">" (Windows `LoadAdjacentFile`): the folder of the
        // file behind the visible layer, listed in the Browser's order; the
        // neighbour takes the Browser's load path (pad named after it); one
        // that cannot be read is skipped silently, all the way round.
        store.hostedLoadAdjacentSampleFile = { [weak self] path, delta in
            guard let self, !isInvalidated else { return false }
            let current = URL(fileURLWithPath: path)
            guard let entries = try? FileManager.default.contentsOfDirectory(
                at: current.deletingLastPathComponent(), includingPropertiesForKeys: [.isDirectoryKey],
                options: .skipsHiddenFiles) else { return false }
            let files = entries
                .filter {
                    SampleLibrary.audioFileExtensions.contains($0.pathExtension.lowercased())
                        && (try? $0.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) != true
                }
                .sorted { $0.lastPathComponent.localizedStandardCompare($1.lastPathComponent) == .orderedAscending }
            guard let index = files.firstIndex(where: { $0.lastPathComponent == current.lastPathComponent }) else {
                return false
            }
            pushPresetBlobNow()
            let slot = drums.selectedSlot
            let count = files.count
            for step in 1..<count {
                if loadFile(slot, files[((index + delta * step) % count + count) % count], false) {
                    adoptEngineDocumentChanges()
                    break
                }
            }
            return true
        }
        // ROUND-ROBIN: a multi-file drop rebuilds the set (the first file
        // clears existing layers and replaces layer 0, the rest are appended —
        // one undo step, coalesced engine-side).
        drums.hostedLoadPadFiles = { [weak self] slot, urls in
            guard let self, !isInvalidated else { return }
            pushPresetBlobNow()
            if loadFiles(slot, urls) { adoptEngineDocumentChanges() }
        }
        drums.hostedRemovePadSampleLayer = { [weak self] slot in
            guard let self, !isInvalidated else { return }
            pushPresetBlobNow()
            engine.removePadSampleLayer(slot: slot, layer: -1)
            adoptEngineDocumentChanges()
        }
        drums.hostedSetPadVisibleLayer = { [weak self] slot, layer in
            guard let self, !isInvalidated else { return }
            // The panel's edits belong to the layer it was showing (same
            // pad, but its sample id / trim view change with the layer).
            pushPresetBlobNow()
            engine.setPadVisibleLayer(slot: slot, layer: layer)
            adoptEngineDocumentChanges()
        }
        // The Simple panel's layer chips act on the selected pad.
        store.hostedSelectSampleLayer = { [weak self] layer in
            guard let self else { return }
            drums.hostedSetPadVisibleLayer?(drums.selectedSlot, layer)
        }
        store.hostedRemoveSampleLayer = { [weak self] in
            guard let self else { return }
            drums.hostedRemovePadSampleLayer?(drums.selectedSlot)
        }
        drums.hostedSetPadChokeGroup = { [weak self] slot, group in
            guard let self, !isInvalidated else { return }
            pushPresetBlobNow()
            engine.setPadChokeGroup(slot: slot, group: group)
            adoptEngineDocumentChanges()
        }
        drums.hostedRenamePad = { [weak self] slot, name in
            engine.renamePad(slot: slot, name: name)
            self?.adoptEngineDocumentChanges()
        }
        store.hostedRenameSelectedPad = { [weak self] name in
            guard let self, !isInvalidated else { return }
            drums.renamePad(drums.selectedPad, to: name)
        }
        // `url` = the file the bytes came from (the `$PRESET` root of its
        // sample refs), nil for the clipboard. Straight to the engine (as on
        // Windows): an Oxo Simple preset is a PAD there, while the store
        // would take it as its own panel document (preset name included).
        // `padEvents` = Paste pad w/ events (a pad document WITH `events`).
        let loadDocumentData: (Data, URL?, String, Bool) -> Bool = { [weak self] data, url, label, padEvents in
            guard let self, !isInvalidated else { return false }
            pushPresetBlobNow()
            let outcome = loadDrumsDocument(data, fileURL: url, padEvents: padEvents) ?? .corruptData
            if outcome != .success {
                store.dialog = DialogRequest(kind: .alert, title: "Load",
                                             message: "Could not load \"\(label)\".")
            }
            adoptEngineDocumentChanges()
            return outcome == .success
        }
        drums.hostedLoadDocumentFile = { url in
            sampleLibrary.withBookmarkedFolderAccess(containing: url) {
                guard let data = try? Data(contentsOf: url) else { return false }
                return loadDocumentData(data, url, url.lastPathComponent, false)
            }
        }
        drums.hostedLoadDocumentData = { data in loadDocumentData(data, nil, "the clipboard", false) }
        drums.hostedImportGeistFile = { [weak self] url in
            guard let self, !isInvalidated else { return nil }
            pushPresetBlobNow()
            let result = sampleLibrary.withBookmarkedFolderAccess(containing: url) {
                engine.importGeistFile(path: url.path).flatMap(DrumsGeistImportResult.init(json:))
                    ?? DrumsGeistImportResult(status: .loadFailed)
            }
            // The engine bumped the restored generation: the panel reloads the
            // selected pad (history reset), the store re-reads the summary.
            if result.status == .success {
                adoptEngineDocumentChanges()
                refreshPattern()
            }
            return result
        }
        drums.hostedRenameEngine = { [weak self] index, name in
            engine.renameEngine(engine: index, name: name)
            self?.adoptEngineDocumentChanges()
        }
        drums.hostedRenameKit = { [weak self] index, name in
            engine.renameKit(engine: index, name: name)
            self?.adoptEngineDocumentChanges()
        }
        drums.hostedRenameScene = { [weak self] scene, name in
            engine.renameScene(scene: scene, name: name)
            self?.adoptEngineDocumentChanges()
        }
        drums.hostedInitializeEngine = { [weak self] index, scope in
            guard let self, !isInvalidated else { return }
            pushPresetBlobNow()
            engine.initializeEngine(engine: index, scope: scope)
            adoptEngineDocumentChanges()
            refreshPattern()
        }
        drums.hostedEngineDocumentData = { [weak self] index in
            guard let self, !isInvalidated else { return nil }
            if index == drums.selectedEngine { pushPresetBlobNow() }
            return engine.engineDocument(engine: index, presetFolder: nil, consolidate: false, name: nil)
        }
        // A track into a track (the Browser's "Load into" / "Import into", a
        // drop on a track tab): `url` = the file (its folder = the `$PRESET`
        // root of the source's refs), `sourceTrack` = the preset's track.
        drums.hostedLoadTrack = { [weak self] url, sourceTrack, targetTrack in
            guard let self, !isInvalidated else { return false }
            let status: Int32? = sampleLibrary.withBookmarkedFolderAccess(containing: url) {
                guard let data = try? Data(contentsOf: url) else { return nil }
                self.pushPresetBlobNow()
                return engine.loadTrack(data, presetFolder: url.deletingLastPathComponent().path,
                                        sourceTrack: sourceTrack, targetTrack: targetTrack)
            }
            guard let status else { return false }
            guard status == 0 else {
                store.dialog = DialogRequest(kind: .alert, title: "Load track",
                                             message: status == 1
                                                 ? "\"\(url.lastPathComponent)\" was saved by a newer version of Oxo Drums."
                                                 : "Could not load \"\(url.lastPathComponent)\".")
                return false
            }
            adoptEngineDocumentChanges()
            refreshPattern()
            reportMissingSamples()
            return true
        }
        drums.hostedPresetTrackList = { [weak self] url in
            guard let self, !isInvalidated else { return [] }
            let list: [[String: Any]]? = sampleLibrary.withBookmarkedFolderAccess(containing: url) {
                guard let data = try? Data(contentsOf: url),
                      let json = engine.trackList(data) else { return nil }
                return try? JSONSerialization.jsonObject(with: json) as? [[String: Any]]
            }
            guard let list else { return [] }
            return list.map { DrumsTrackListEntry(name: $0["name"] as? String ?? "", empty: $0["empty"] as? Bool ?? true) }
        }
        drums.hostedPadDocumentData = { [weak self] slot in
            guard let self, !isInvalidated else { return nil }
            if slot == engine.selectedSlot() { pushPresetBlobNow() }
            return engine.padDocument(slot: slot, presetFolder: nil, consolidate: false, name: nil)
        }
        drums.hostedSwapPads = { [weak self] a, b in
            guard let self, !isInvalidated else { return }
            pushPresetBlobNow()
            engine.swapPads(a, b)
            adoptEngineDocumentChanges()
        }
        drums.hostedCopyPad = { [weak self] from, to in
            guard let self, !isInvalidated else { return }
            pushPresetBlobNow()
            engine.copyPad(from: from, to: to)
            adoptEngineDocumentChanges()
        }
        drums.hostedDocumentIsDefault = { [weak self] in
            guard let self, !isInvalidated else { return true }
            // The panel's pending edits count too.
            pushPresetBlobNow()
            return engine.documentIsDefault()
        }
        drums.hostedInitializeDocument = { [weak self] in
            guard let self, !isInvalidated else { return }
            engine.initializeDocument()
            adoptEngineDocumentChanges()
            refreshPattern()
        }
        store.drumsInitializeDocument = { [weak self] in
            guard let self else { return }
            drums.requestInitialize(panel: store)
        }
        store.drumsInitializeEngine = { [weak self] in
            guard let self else { return }
            drums.requestInitializeEngine(drums.selectedEngine, panel: store)
        }
        drums.hostedSequencerClipboard = { [weak self] engineIndex, kind, pattern, pad in
            guard let self, !isInvalidated else { return nil }
            // A pad copy: the panel's pending edits belong to the selected pad.
            if kind == .padWithEvents, drums.slot(engine: engineIndex, pad: pad) == engine.selectedSlot() {
                pushPresetBlobNow()
            }
            return engine.sequencerClipboard(engine: engineIndex, kind: kind, pattern: pattern, pad: pad)
        }
        drums.hostedPasteSequencerClipboard = { [weak self] data, engineIndex, kind, pattern, pad in
            guard let self, !isInvalidated else { return false }
            // A pad load (into the selected pad: the store selected it).
            if kind == .padWithEvents { return loadDocumentData(data, nil, "the clipboard", true) }
            let status = engine.pasteSequencerClipboard(data, engine: engineIndex, kind: kind, pattern: pattern, pad: pad)
            // A MIDI file (OxoDrumsMidiImportResult): status in the low
            // byte, the notes left out above.
            if kind == .midiFile {
                let skipped = Int(status >> 8)
                let message: String? = switch status & 0xFF {
                case 0: skipped == 0 ? nil : "\(skipped) note\(skipped == 1 ? " was" : "s were") left out: no pad "
                    + "for \(skipped == 1 ? "it" : "them"), or past the pattern's 8 bars / 128 steps."
                case 2: "The file counts SMPTE time, which Oxo Drums cannot read."
                case 3: "The file holds no note for the pads."
                default: "This is not a MIDI file."
                }
                if let message { store.dialog = DialogRequest(kind: .alert, title: "Import MIDI file", message: message) }
                guard status & 0xFF == 0 else { return false }
                drums.noteEngineEdit()
                refreshDocumentSummary()
                refreshPattern()
                return true
            }
            guard status == 0 else {
                let pattern = kind == .pattern
                store.dialog = DialogRequest(kind: .alert, title: pattern ? "Paste pattern" : "Paste events",
                                             message: status == 1
                                                 ? "The \(pattern ? "pattern was" : "events were") copied by a newer version of Oxo Drums."
                                                 : "The clipboard holds no \(pattern ? "pattern" : "events").")
                return false
            }
            drums.noteEngineEdit()
            refreshDocumentSummary()
            refreshPattern()
            return true
        }
        drums.hostedPatternEdit = { [weak self] engineIndex, command, args in
            guard let self, !isInvalidated else { return }
            let a = args.map(Int32.init) + Array(repeating: Int32(0), count: max(0, 5 - args.count))
            // Mute / solo live in the pad's SLOT: the engine rebuilds the
            // config from the document — the panel's edits go in first.
            let configRebuilders: Set<Int> = [
                DrumsPatternCommand.setPadMute.rawValue, DrumsPatternCommand.setPadSolo.rawValue,
                DrumsPatternCommand.setEngineMute.rawValue, DrumsPatternCommand.setEngineSolo.rawValue,
                DrumsPatternCommand.setEngineLevel.rawValue, DrumsPatternCommand.setEngineOutput.rawValue,
                DrumsPatternCommand.setEngineEq.rawValue, DrumsPatternCommand.setEngineEqBand.rawValue,
                DrumsPatternCommand.setEngineEqLowCut.rawValue,
                DrumsPatternCommand.setPadSend.rawValue, DrumsPatternCommand.setKitFx.rawValue,
                DrumsPatternCommand.setDelayEq.rawValue, DrumsPatternCommand.setDelayEqBand.rawValue,
                DrumsPatternCommand.setDelayEqLowCut.rawValue,
            ]
            if command == DrumsPatternCommand.editGroup.rawValue { panelPushedInPatternGesture = false }
            if configRebuilders.contains(command), !(drums.patternGestureOpen && panelPushedInPatternGesture) {
                pushPresetBlobNow()
                panelPushedInPatternGesture = drums.patternGestureOpen
            }
            _ = engine.patternEdit(engine: engineIndex, command: command, a[0], a[1], a[2], a[3], a[4])
            // A grid gesture's cell edits (a move writes hundreds per pointer
            // event) re-read at its next flush / end, not one by one.
            if drums.patternGestureOpen && command == DrumsPatternCommand.setStep.rawValue { return }
            // The engine already holds the edit; keep the summary (mute /
            // solo / current pattern) and the pattern in step now, not at
            // the next poll.
            drums.noteEngineEdit()
            refreshDocumentSummary()
            refreshPattern()
        }
        // MIXER pad strips: LEVEL / OUTPUT are slot fields the Simple panel
        // owns for the SELECTED pad — its pending edits are merged first (once
        // per gesture), the engine edits the document (several pads = one
        // undo step), then the panel takes the selected pad's new values
        // silently (no push, no panel undo step: the document has them).
        let editGroup = { (phase: Int32) in
            _ = engine.patternEdit(engine: 0, command: DrumsPatternCommand.editGroup.rawValue, phase, 0, 0, 0, 0)
        }
        drums.hostedPadMixGesture = { [weak self] begin in
            guard let self, !isInvalidated, begin != padMixGestureOpen else { return }
            if begin { pushPresetBlobNow() }
            padMixGestureOpen = begin
            editGroup(begin ? 0 : 2)
            if !begin { drums.noteEngineEdit() }
        }
        drums.hostedPadMix = { [weak self] engineIndex, edits in
            guard let self, !isInvalidated, !edits.isEmpty else { return }
            let grouped = !padMixGestureOpen && edits.count > 1
            if !padMixGestureOpen { pushPresetBlobNow() }
            if grouped { editGroup(0) }
            for edit in edits {
                _ = engine.patternEdit(engine: engineIndex, command: DrumsPatternCommand.setPadMix.rawValue,
                                       Int32(edit.pad), Int32(edit.field.rawValue), Int32(edit.value), 0, 0)
            }
            if grouped { editGroup(2) }
            if engineIndex == drums.selectedEngine {
                for edit in edits where edit.pad == drums.selectedPad { setPanelPadMix(edit.field, edit.value) }
            }
            drums.noteEngineEdit()
            refreshDocumentSummary()
        }
        // MULTI-PAD SAMPLER EDITS (knobs, toggles, trim %, choke, clear):
        // mirror the selection count onto SampleStore and route batch edits
        // through DocumentHost's `EditPadsParam` / `ClearPads` in ONE undo step.
        drums.onPadSelectionChanged = { [weak store] count in
            guard let store, store.drumsMultiPadCount != count else { return }
            store.drumsMultiPadCount = count
        }
        store.drumsMultiPadCount = drums.activePadSelection.count
        var multiPadParamGestureOpen = false
        drums.hostedPadsParamGesture = { [weak self] engineIndex, begin in
            guard let self, !isInvalidated, begin != multiPadParamGestureOpen else { return }
            if begin { pushPresetBlobNow() }
            multiPadParamGestureOpen = begin
            _ = engine.patternEdit(engine: engineIndex,
                                   command: DrumsPatternCommand.padsParamGesture.rawValue,
                                   begin ? 0 : 1, 0, 0, 0, 0)
            if !begin {
                drums.noteEngineEdit()
                refreshDocumentSummary()
            }
        }
        drums.hostedEditPadsParam = { [weak self] engineIndex, padMask, param, mode, value in
            guard let self, !isInvalidated, padMask != 0 else { return }
            if !multiPadParamGestureOpen { pushPresetBlobNow() }
            _ = engine.patternEdit(engine: engineIndex,
                                   command: DrumsPatternCommand.editPadsParam.rawValue,
                                   Int32(padMask), Int32(param.rawValue), Int32(mode.rawValue), Int32(value), 0)
            if !multiPadParamGestureOpen {
                drums.noteEngineEdit()
                refreshDocumentSummary()
            } else if param == .outputLevel {
                refreshDocumentSummary()
            }
        }
        drums.hostedClearPads = { [weak self] engineIndex, padMask in
            guard let self, !isInvalidated, padMask != 0 else { return }
            pushPresetBlobNow()
            _ = engine.patternEdit(engine: engineIndex,
                                   command: DrumsPatternCommand.clearPads.rawValue,
                                   Int32(padMask), 0, 0, 0, 0)
            adoptEngineDocumentChanges()
        }
        store.drumsBeginMultiPadGesture = { [weak drums] in
            guard let drums, drums.isMultiPadSelected else { return }
            drums.hostedPadsParamGesture?(drums.selectedEngine, true)
        }
        store.drumsEndMultiPadGesture = { [weak drums] in
            guard let drums else { return }
            drums.hostedPadsParamGesture?(drums.selectedEngine, false)
        }
        store.drumsApplyMultiPadParam = { [weak drums] param, mode, value in
            guard let drums, drums.isMultiPadSelected else { return }
            drums.hostedEditPadsParam?(drums.selectedEngine, drums.activePadSelectionMask, param, mode, value)
        }
        // The launch grids are user preferences: the engine adopts ours
        // (and keeps them across every Load from now on).
        drums.pushLaunchGridPreferences()
        // HISTORY: the engine's document steps + the panel's slot steps walk
        // as ONE timeline (DrumsStore markers); the top bar's chips call the
        // panel store, which routes here through Simple's coordinator seams.
        drums.hostedSetLiveStepRecord = { [weak self] on in
            guard let self, !isInvalidated else { return }
            engine.setLiveStepRecord(on)
        }
        drums.hostedHistoryUndoDepth = { [weak self] in
            guard let self, !isInvalidated else { return 0 }
            return engine.historyUndoDepth()
        }
        drums.hostedHistoryPushCount = { [weak self] in
            guard let self, !isInvalidated else { return 0 }
            return engine.historyPushCount()
        }
        drums.syncEngineHistoryBaseline()
        drums.hostedHistoryCanRedo = { [weak self] in
            guard let self, !isInvalidated else { return false }
            return engine.historyCanRedo()
        }
        drums.hostedHistoryUndo = { [weak self] in
            guard let self, !isInvalidated else { return false }
            // The panel's pending edits belong to the document as it is now.
            pushPresetBlobNow()
            let done = engine.historyUndo()
            adoptEngineDocumentChanges()
            refreshPattern()
            syncPanelSlotParamsFromEngine()
            return done
        }
        drums.hostedHistoryRedo = { [weak self] in
            guard let self, !isInvalidated else { return false }
            pushPresetBlobNow()
            let done = engine.historyRedo()
            adoptEngineDocumentChanges()
            refreshPattern()
            syncPanelSlotParamsFromEngine()
            return done
        }
        store.drumsDidPushUndoStep = { [weak drums] in drums?.pushUndoMarker(.panel) }
        store.drumsDidClearHistory = { [weak drums] in drums?.dropPanelMarkers() }
        store.drumsDidReplaceDocument = { [weak drums] in drums?.dropPanelMarkers() }
        store.drumsUndo = { [weak self] in
            guard let self else { return }
            drums.undo(panel: store)
        }
        store.drumsRedo = { [weak self] in
            guard let self else { return }
            drums.redo(panel: store)
        }
        store.drumsCanUndo = { [weak self] in
            guard let self else { return false }
            return drums.canUndo(panel: store)
        }
        store.drumsCanRedo = { [weak self] in
            guard let self else { return false }
            return drums.canRedo(panel: store)
        }
        // The panel menu's Copy / Paste Preset = the pad clipboard on the
        // selected pad (the whole slot, every layer, shared with Oxo Simple).
        store.drumsCopySelectedPad = { [weak drums] in
            guard let drums else { return }
            drums.copyPadToClipboard(drums.selectedPad)
        }
        store.drumsPasteSelectedPad = { [weak drums] in
            guard let drums else { return }
            drums.pastePadFromClipboard(drums.selectedPad)
        }
        store.drumsCanPastePad = { [weak drums] in drums?.canPastePad ?? false }
        // A kit FILE: the file's folder is the `$PRESET` root of its refs, a
        // persist point (edited audio gets its file); `consolidate` copies
        // the kit's samples into "<kit>.samples" beside it.
        drums.hostedSaveKitFile = { [weak self] engineIndex, url, consolidate, name in
            guard let self, !isInvalidated else { return false }
            pushPresetBlobNow()
            guard let data = engine.kitDocument(engine: engineIndex, presetFolder: url.deletingLastPathComponent().path,
                                                consolidate: consolidate, name: name) else { return false }
            try? FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
            let written = (try? data.write(to: url, options: .atomic)) != nil
            adoptEngineDocumentChanges() // the kit took the typed name
            return written
        }
        // A track FILE (`.oxdtrack`): the same rules for the whole track.
        drums.hostedSaveTrackFile = { [weak self] engineIndex, url, consolidate, name in
            guard let self, !isInvalidated else { return false }
            pushPresetBlobNow()
            guard let data = engine.engineDocument(engine: engineIndex, presetFolder: url.deletingLastPathComponent().path,
                                                   consolidate: consolidate, name: name) else { return false }
            try? FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
            let written = (try? data.write(to: url, options: .atomic)) != nil
            adoptEngineDocumentChanges() // the track took the typed name
            return written
        }
        // A pad FILE (`.oxdpad`): the same rules for the one pad.
        drums.hostedSavePadFile = { [weak self] slot, url, consolidate, name in
            guard let self, !isInvalidated else { return false }
            pushPresetBlobNow()
            guard let data = engine.padDocument(slot: slot, presetFolder: url.deletingLastPathComponent().path,
                                                consolidate: consolidate, name: name) else { return false }
            try? FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
            let written = (try? data.write(to: url, options: .atomic)) != nil
            adoptEngineDocumentChanges() // the pad took the typed name
            return written
        }
        // The Presets dialog's TRACKS / KITS / PADS sections save the selected
        // track / its kit / the selected pad.
        store.drumsSaveTrack = { [weak self] name, url, consolidate in
            guard let self else { return false }
            return drums.hostedSaveTrackFile?(drums.selectedEngine, url, consolidate, name) ?? false
        }
        store.drumsSaveKit = { [weak self] name, url, consolidate in
            guard let self else { return false }
            return drums.hostedSaveKitFile?(drums.selectedEngine, url, consolidate, name) ?? false
        }
        store.drumsSavePad = { [weak self] name, url, consolidate in
            guard let self else { return false }
            return drums.hostedSavePadFile?(drums.selectedSlot, url, consolidate, name) ?? false
        }
    }

    /// A MIXER value of the selected pad into the panel, silently (the
    /// document already has it; the panel's next merge carries it as is).
    private func setPanelPadMix(_ field: DrumsPadMixEdit.Field, _ value: Int) {
        switch field {
        case .level:
            if store.preset.slot.outputLevel != value { store.preset.slot.outputLevel = value }
        case .output:
            let output = SlotOutput.allCases[min(max(value, 0), SlotOutput.allCases.count - 1)]
            if store.preset.slot.output != output { store.preset.slot.output = output }
        }
    }

    /// After an undo / redo (the panel merged first, so the document is the
    /// truth): a mixer or multi-pad step may have moved any scalar param of
    /// the selected pad.
    private func syncPanelSlotParamsFromEngine() {
        let pad = drums.pad(drums.selectedPad)
        setPanelPadMix(.level, pad.level)
        setPanelPadMix(.output, pad.output)
        guard let blob = engine.presetBlob(),
              let decoded = try? SamplePreset.decode(from: blob) else { return }
        store.adoptScalarParamsFromEngineSlot(decoded.slot)
    }

    /// The document changed under us (an edit through the Drums store, a
    /// load): re-read the summary, and the panel's pad when its slot changed.
    func adoptEngineDocumentChanges() {
        drums.noteEngineEdit()
        refreshDocumentSummary()
        let generation = engine.restoredBlobGeneration()
        if generation != lastRestoredGeneration {
            lastRestoredGeneration = generation
            restorePresetFromEngine()
        }
    }

    /// The selected engine's current pattern (the engine's PatternJSON).
    func refreshPattern() {
        guard let data = engine.patternDocument(engine: drums.selectedEngine) else { return }
        patternEngine = drums.selectedEngine
        drums.applyPattern(data)
    }

    func refreshDocumentSummary() {
        // A revision bump = the document changed (a load, an edit, undo):
        // the pattern shown must follow too — this stamps the revision the
        // poll compares against, so nobody else would notice.
        let revision = engine.documentRevision()
        let documentMoved = revision != lastDocumentRevision
        lastDocumentRevision = revision
        guard let data = engine.documentSummary() else { return }
        drums.applySummary(data)
        if store.preset.masterOutputDb != drums.masterOutputDb {
            store.preset.masterOutputDb = drums.masterOutputDb
        }
        // The panel's round-robin chips: the selected pad's layers.
        let pad = drums.pad(drums.selectedPad)
        let names = pad.layerCount > 1 ? pad.layerNames : (pad.hasSample ? [pad.name] : [])
        if store.sampleLayerNames != names { store.sampleLayerNames = names }
        if store.visibleSampleLayer != pad.visibleLayer { store.visibleSampleLayer = pad.visibleLayer }
        // The pattern shown belongs to the selected engine, as the document is now.
        if documentMoved || drums.selectedEngine != patternEngine { refreshPattern() }
    }

    // MARK: adoptPreset (UI edit -> engine)

    private func adoptPreset(_ preset: SamplePreset) {
        guard !isInvalidated else { return }
        // Engine restore: the kernel ALREADY holds these exact samples and
        // config (the headless apply ran, or a previous editor session pushed
        // its edits live). Re-pushing would only KillSlotVoices per slot and
        // cut held notes on editor open / project revert. Record the IDs so
        // the NEXT real edit diffs against the restored document, and push
        // nothing.
        if isRestoringFromEngine {
            for slot in 0..<SamplePreset.slotCount {
                previousSampleIDs[slot] = preset.slot.sampleID
            }
            reportParameterEdits(preset, silent: true)
            return
        }
        for slot in 0..<SamplePreset.slotCount {
            let slotState = preset.slot
            guard slotState.sampleID != previousSampleIDs[slot] else { continue }
            previousSampleIDs[slot] = slotState.sampleID
            guard let data = slotState.sampleData, !data.isEmpty else { continue }
            loadSlotSample(slot: slot, fromEmbedded: data)
        }
        pushConfig(preset)
        reportParameterEdits(preset, silent: false)
    }

    /// Automation RECORDING (VST3): a control the user moves has to reach the
    /// host as a parameter gesture, and the shared UI drives the store, not
    /// parameters — so this diffs the document against what the host was last
    /// told. A DOCUMENT-SCALE change (preset load, Initialize, slot
    /// clear/paste, restore) moves many values at once and is adopted
    /// SILENTLY: "host wins" on load, and a load must never write a hundred
    /// parameter changes into a host that may be recording automation. Two
    /// values at a time is the cut — no single control edit moves more.
    /// Everything else still reaches the controller as a silent VALUE sync
    /// (Live saves the controller's values with the set and pushes them back).
    private func reportParameterEdits(_ preset: SamplePreset, silent: Bool) {
        var changes: [(slot: Int, element: MIDILearnElement, value: Int)] = []
        for slot in 0..<SamplePreset.slotCount {
            for element in Self.automatableElements {
                let value = element.value(in: preset.slot)
                guard reportedElementValues[slot][element.rawValue] != value else { continue }
                reportedElementValues[slot][element.rawValue] = value
                changes.append((slot, element, value))
            }
        }
        let asEdits = !silent && changes.count <= Self.maxReportedParameterEdits
        for change in changes {
            if asEdits { engine.sendParameterEdit(slot: change.slot, element: change.element.rawValue, value: change.value) }
            else { engine.syncParameterValue(slot: change.slot, element: change.element.rawValue, value: change.value) }
        }
    }

    private func loadSlotSample(slot: Int, fromEmbedded data: Data) {
        guard let decoded = SampleWaveCodec.decode(data) else {
            NSLog("OxoDrums: undecodable embedded sample for slot %d", slot)
            return
        }
        engine.loadSlotSample(slot: slot, samples: SampleWaveCodec.floatSamples(decoded),
                              sampleRate: Double(decoded.sampleRate), channels: decoded.channels,
                              inPlace: store.isSyncingAudioEditorAudio)
    }

    private func pushConfig(_ preset: SamplePreset) {
        engine.applyConfig(EngineConfigBuffer.encode(preset))
    }

    // MARK: Oxo Drums document (TRANSITIONAL seams)

    /// nil = not a Drums document (the store decodes it as a Simple preset).
    /// `fileURL` = the file the bytes came from (its folder = the `$PRESET`
    /// root of the sample refs), nil for a clipboard. `padEvents` = Paste
    /// pad w/ events (only a pad document WITH events, see DrumsSequencerClipboard).
    private func loadDrumsDocument(_ data: Data, fileURL: URL?, padEvents: Bool = false) -> PresetLoadOutcome? {
        let status = padEvents
            ? engine.pasteSequencerClipboard(data, engine: drums.selectedEngine, kind: .padWithEvents,
                                             pattern: drums.pattern.index, pad: drums.selectedPad)
            : engine.loadDocument(data, presetFolder: fileURL?.deletingLastPathComponent().path)
        switch status {
        case 0:
            // The engine applied it and bumped the generation: adopt the
            // selected pad now (the poll would, one tick later).
            lastRestoredGeneration = engine.restoredBlobGeneration()
            restorePresetFromEngine()
            reportMissingSamples()
            return .success
        case 1: return .unsupportedVersion("newer")
        case 2: return .corruptData
        default: return nil
        }
    }

    /// A document loaded with sample files it could not find: say which,
    /// once (the pads show "missing file" too; the refs survive a re-save).
    private func reportMissingSamples() {
        refreshDocumentSummary()
        let missing = drums.missingSamples
        guard !missing.isEmpty else { return }
        _ = engine.patternEdit(engine: 0, command: DrumsPatternCommand.dismissMissingSamples.rawValue, 0, 0, 0, 0, 0)
        drums.missingSamples = []
        lastDocumentRevision = engine.documentRevision()
        let shown = missing.prefix(8).map { "\"\($0)\"" }.joined(separator: ", ")
        let more = missing.count > 8 ? " and \(missing.count - 8) more" : ""
        store.dialog = DialogRequest(
            kind: .alert,
            title: "Missing samples",
            message: "\(missing.count == 1 ? "This sample file was" : "These sample files were") not found: \(shown)\(more). "
                + "The pads stay silent; the references are kept.")
    }

    /// The whole Drums preset as .oxodrums bytes, `preset` (this store's
    /// selected-pad document, with the Save name) merged in first. `fileURL`
    /// = where the file goes (nil = a clipboard), `consolidate` = copy the
    /// samples beside it.
    private func encodeDrumsDocument(merging preset: SamplePreset, fileURL: URL?, consolidate: Bool) -> Data? {
        var merged = preset
        merged.themeId = nil
        guard let simple = try? merged.encodedJSON() else { return nil }
        engine.pushPresetBlob(simple)
        return engine.documentBlob(presetFolder: fileURL?.deletingLastPathComponent().path, consolidate: consolidate)
    }

    // MARK: Host state (blob provider + restore)

    private func installBlobProvider() {
        engine.setBlobProvider { [weak self] in
            guard let self, !isInvalidated else { return nil }
            // A blob we failed to restore (saved by a newer app version) is
            // served back VERBATIM so a host save cannot destroy it.
            return store.hostedPreservedStateBlob ?? store.encodedPreset()
        }
    }

    /// The panel's live one-slot preset merged into the selected pad NOW
    /// (every document edit that rebuilds the config calls this first).
    func pushPresetBlobNow() {
        // A blob we failed to restore (saved by a newer app version) stays in
        // the engine untouched: pushing now would overwrite it with the
        // current document. Resumes once the user confirms the overwrite.
        guard store.hostedPreservedStateBlob == nil else { return }
        guard let data = store.encodedPreset() else { return }
        engine.pushPresetBlob(data)
    }

    /// The engine's document (a session restore, a previous editor session)
    /// into the panel: loadPreset(from:) syncs the engine through
    /// hostedAdoptPreset, so the kernel gets the samples too.
    @discardableResult
    func restorePresetFromEngine() -> Bool {
        guard let blob = engine.presetBlob(), !blob.isEmpty else { return false }
        // Cleared up front: a restore that decodes supersedes any previously
        // preserved blob; a failing one re-preserves. On failure return true
        // anyway — the engine DID hold a session blob, and the startup
        // Default must not paper over the Replace/Keep dialog.
        store.clearHostedPreservedState()
        // Sample ids are per pad / layer and the editor's own edits reach the
        // document under theirs: a different id = other audio for the editor.
        let shownSampleID = store.preset.slot.sampleID
        isRestoringFromEngine = true
        // The REC trio (input mode / level, monitor) is not in the document:
        // the blob always says OFF / 0, so the live values carry over to
        // whichever pad comes in (a pad selection, any track).
        let outcome = store.loadPresetOutcome(from: blob, preserveLiveInputConfig: true)
        isRestoringFromEngine = false
        if outcome != .success {
            store.handleHostedStateRestoreFailure(blob: blob, outcome: outcome)
        } else if store.preset.slot.sampleID != shownSampleID {
            store.syncAudioEditorToSlot()
        }
#if os(iOS)
        let expanded = engine.laneExpandedByEngine()
        if drums.laneExpandedByEngine != expanded { drums.laneExpandedByEngine = expanded }
#endif
        return true
    }

    // MARK: 30 Hz poll

    private func startPolling() {
        let timer = Timer(timeInterval: 1.0 / 30.0, repeats: true) { [weak self] _ in
            self?.poll()
        }
        // .common: VST3 hosts keep the run loop in event-tracking mode while
        // the mouse is down, which starves .default timers (oxo_steps rule).
        RunLoop.main.add(timer, forMode: .common)
        pollTimer = timer
    }

    private func poll() {
        guard !isInvalidated else { return }
        let engine = self.engine

        // Host setState while the editor is open (project revert / preset
        // change): reload the store from the restored blob.
        let generation = engine.restoredBlobGeneration()
        if generation != lastRestoredGeneration {
            lastRestoredGeneration = generation
            restorePresetFromEngine()
            store.applySessionThemeId(engine.sessionThemeId())
            reportMissingSamples()
        }

        // Pending pattern switches the sequencers settled: the document's
        // current pattern follows (a revision bump, picked up right below).
        _ = engine.resolvePendingLaunches()
        // Live step record: quantized pad hits -> gate steps (same bump).
        if drums.liveRecord, engine.drainRecordedHits() { drums.noteEngineEdit() }
        // A document change made without this editor's knowledge (host
        // restore, another path): refresh the pads' summary.
        if engine.documentRevision() != lastDocumentRevision {
            refreshDocumentSummary()
            refreshPattern()
        }
        let step = engine.playheadStep(engine: drums.selectedEngine)
        let stepValue: Int? = drums.sequencerOn && step != Int32.min ? Int(step) : nil
        if drums.playheadGlobalStep != stepValue { drums.playheadGlobalStep = stepValue }
        let progress = engine.launchProgress(engine: drums.selectedEngine)
        let progressValue = progress < 0 ? -1.0 : progress
        if drums.launchProgress != progressValue { drums.launchProgress = progressValue }
        // The pending SCENE's fill = the engine furthest from its boundary
        // (the smallest progress) among those still waiting.
        var sceneProgress = -1.0
        if drums.pendingScene >= 0 {
            for e in 0..<DrumsStore.engineCount where drums.engines[e].pendingPattern >= 0 {
                let p = engine.launchProgress(engine: e)
                if p >= 0 { sceneProgress = sceneProgress < 0 ? p : min(sceneProgress, p) }
            }
        }
        if drums.sceneLaunchProgress != sceneProgress { drums.sceneLaunchProgress = sceneProgress }
        let armed = engine.isResyncArmed()
        if drums.resyncArmed != armed { drums.resyncArmed = armed }
        let measure = armed ? engine.measureProgress() : 0
        if drums.measureProgress != measure { drums.measureProgress = measure }
        let words = (0..<DrumsStore.activityWordCount).map { engine.slotActivityMask(word: $0) }
        if drums.activityWords != words { drums.activityWords = words }
        // The panel's one slot is the SELECTED pad.
        store.applySlotMIDIActivityMask(drums.isSounding(slot: drums.selectedSlot) ? 1 : 0)
        // Sequencer control-lane modulation -> the orange indicators
        // (republished state, never events).
        let width = ControlTarget.slotTargetCount
        var values = [Int](repeating: 0, count: SamplePreset.slotCount * width)
        for slot in 0..<SamplePreset.slotCount {
            for targetIndex in 0..<width {
                values[slot * width + targetIndex] = engine.controlModulation(slot: slot, targetCode: targetIndex + 1)
            }
        }
        store.applySlotControlModulation(values)
        // The MIXER rows' LEVEL / SEND rings: the selected track's pads.
        let mixModulation = (0..<DrumsStore.padsPerEngine).map { pad in
            DrumsMixKnob.all.map {
                engine.padControlModulation(slot: drums.slot(engine: drums.selectedEngine, pad: pad),
                                            targetCode: $0.modulationTarget.engineCode)
            }
        }
        if drums.padMixModulation != mixModulation { drums.padMixModulation = mixModulation }
        store.applyInputMeterDb(engine.inputMeterDb())
        if store.recInputMode == .chrome {
            store.applyChromeInputStatus(engine.chromeInputStatus())
        }
        store.applyCaptureSyncState(engine.captureSyncState(), phase: engine.captureSyncPhase(),
                                    barPhase: engine.captureBarPhase())
        store.applyVoicePlayheads((0..<SamplePreset.voicesPerSlot).map { engine.voicePlayheadPosition(voice: $0) },
                                  audition: engine.auditionPlayheadPosition())
        store.pollEditorMidiCapture()
        // The open mixer EQ takes the analyzer: flag 1 = a track EQ, 2 = a kit's delay EQ.
        let eqAnalyzerTrack = drums.eqAnalyzerTarget
        if eqAnalyzerTrack != lastEqAnalyzerTrack {
            lastEqAnalyzerTrack = eqAnalyzerTrack
            let count = DrumsStore.engineCount
            _ = engine.patternEdit(engine: max(eqAnalyzerTrack, 0) % count,
                                   command: DrumsPatternCommand.setEqAnalyzerTrack.rawValue,
                                   eqAnalyzerTrack < 0 ? 0 : (eqAnalyzerTrack >= count ? 2 : 1), 0, 0, 0, 0)
        }
        store.pollEqAnalyzer()
        drums.pollTrackEq(panel: store)
        // MIDI IN Capture: keep the engine remap channel in sync with the
        // toggle AND the selected ENGINE (cheap atomic write per tick). Engine
        // N listens on channel N (`EngineDoc.midiChannel`), so the host stream
        // — live playing AND the REC chip's step record — lands on its pads
        // whatever the keyboard's channel.
        let captureChannel: Int32 = store.midiInCaptureEnabled
            ? Int32((drums.engines[drums.selectedEngine].midiChannel - 1).clamped(to: 0...15))
            : -1
        engine.setMidiInCaptureChannel(captureChannel)
        engine.setPadPlayMode(Int32(drums.padPlayMode.rawValue))
        // Mapped CC edits the engine already applied to itself: mirror them
        // into the UI model WITHOUT re-pushing the config.
        while true {
            let encoded = Int(engine.popMidiCCChangeEvent())
            if encoded < 0 { break }
            let key = encoded >> 12
            let slotIndex = key / 64
            let value = (encoded & 0xFFF) - 2048
            guard (0..<SamplePreset.slotCount).contains(slotIndex),
                  let element = MIDILearnElement(rawValue: key % 64) else { continue }
            store.applyMappedCCChange(slotIndex: slotIndex, element: element, value: value)
        }
        if engine.documentRevision() != lastDocumentRevision {
            refreshDocumentSummary()
            refreshPattern()
        }
        let seen = engine.lastCCSeen()
        if seen != lastCCSeenToken {
            lastCCSeenToken = seen
            if seen != 0 {
                store.applyIncomingCCSeen(cc: Int(seen & 0x7F), channel: Int((seen >> 8) & 0x0F))
            }
        }
        while consumeFinishedSlotCapture() {
            continue
        }
    }

    private func consumeFinishedSlotCapture() -> Bool {
        let slotIndex = Int(engine.dequeueFinishedCaptureSlotIndex())
        guard slotIndex >= 0 else { return false }

        let frameCount = max(0, Int(engine.finishedCaptureFrameCount()))
        guard frameCount > 0 else {
            engine.releaseFinishedCapture()
            return true
        }

        let channels = max(1, Int(engine.finishedCaptureChannelCount()))
        let sampleRate = max(1, Int(engine.finishedCaptureSampleRate().rounded()))
        var pcm = [Float](repeating: 0, count: frameCount)
        let copied = pcm.withUnsafeMutableBufferPointer { buffer -> Int in
            guard let base = buffer.baseAddress else { return 0 }
            return Int(engine.copyFinishedCaptureFrames(into: base, capacity: buffer.count))
        }
        engine.releaseFinishedCapture()

        guard copied > 0 else { return true }
        if copied < pcm.count {
            pcm.removeLast(pcm.count - copied)
        }
        // The kernel ends a take by itself once it fills up, so a take sitting
        // exactly on the ceiling is one the user did not choose to stop.
        let hitCeiling = pcm.count / channels >= Int(engine.captureMaxFrames())
        applyFinishedSlotCapture(slotIndex: slotIndex, pcm: pcm, channels: channels,
                                 sampleRate: sampleRate, hitCeiling: hitCeiling)
        return true
    }

    private func applyFinishedSlotCapture(slotIndex: Int, pcm: [Float], channels: Int, sampleRate: Int, hitCeiling: Bool) {
        guard (0..<SamplePreset.slotCount).contains(slotIndex), !pcm.isEmpty else { return }

        let wavData = SampleWaveCodec.wavData(samples: pcm, sampleRate: sampleRate, channels: channels)
        let sampleID = UUID().uuidString

        // The take's FILE: `$LIBRARY/User/Recordings/<yyyyMMdd-HHmmss> <pad name>.wav`
        // (a ` -2` suffix when the second is taken). The document references
        // it — the recording IS this file, nothing is embedded.
        var fileName = ""
        var filePath = ""
        if let recordingsURL = SampleLibrary().recordingsURL {
            try? FileManager.default.createDirectory(at: recordingsURL, withIntermediateDirectories: true)
            // INPUT CHROME: the streamed page names the take, not the pad.
            let source = store.recInputMode == .chrome ? engine.chromeSourceTitle().map { String($0.prefix(80)) } : nil
            let stem = "\(Self.captureFileDateFormatter.string(from: Date())) \(Self.fileStem(forPadName: source ?? drums.pad(drums.selectedPad).name))"
            var url = recordingsURL.appendingPathComponent(stem).appendingPathExtension("wav")
            var n = 2
            while FileManager.default.fileExists(atPath: url.path) {
                url = recordingsURL.appendingPathComponent("\(stem) -\(n)").appendingPathExtension("wav")
                n += 1
            }
            if (try? wavData.write(to: url, options: .atomic)) != nil {
                fileName = url.lastPathComponent
                filePath = url.path
            }
        }
        if fileName.isEmpty { fileName = "REC \(Self.captureFileDateFormatter.string(from: Date())).wav" }

        // The kernel already holds the captured audio in the slot: register
        // the new sampleID BEFORE the store update so adoptPreset does not
        // pointlessly reload it, then push the updated config.
        previousSampleIDs[slotIndex] = sampleID
        store.applyHostedRecordedSample(
            slotIndex: slotIndex,
            sampleData: wavData,
            sampleID: sampleID,
            sourceFileName: fileName,
            frameCount: pcm.count / channels,
            hitCeiling: hitCeiling,
            samplePath: filePath)
        pushConfig(store.preset)
    }

    // MARK: Teardown

    /// Severs every path into the engine (a late timer tick or closure must
    /// never touch a freed engine — the oxo_steps session-switch SIGABRT
    /// rule). The panel's pending edits are pushed first.
    func invalidate() {
        guard !isInvalidated else { return }
        pushPresetBlobNow()
        engine.setBlobProvider(nil)
        isInvalidated = true
        pollTimer?.invalidate()
        pollTimer = nil
        store.exitMIDILearn()
        store.hostedPreservedStateOverwriteConfirmed = nil
        store.hostedAdoptPreset = nil
        store.hostedSetSessionThemeId = nil
        store.hostedBeginSlotPreview = nil
        store.hostedEndSlotPreview = nil
        store.hostedBeginAudition = nil
        store.hostedPreviewSampleData = nil
        store.hostedEndAudition = nil
        store.hostedBeginWaveformAudition = nil
        store.hostedEndWaveformAudition = nil
        store.hostedBeginEditorPreview = nil
        store.hostedSetEditorMidiCaptureRange = nil
        store.hostedReadAnalyzer = nil
        store.hostedHostSampleRate = nil
        store.hostedEqLfoOctaves = nil
        store.hostedSetAuditionMonitorLevel = nil
        store.hostedSetBypassIndividualOutputs = nil
        store.hostedResetPitchBend = nil
        store.hostedRequestEditorZoom = nil
        store.hostedSetInputCaptureConfig = nil
        store.hostedSetChromeInputAllowed = nil
        store.hostedSetCaptureSyncQuantum = nil
        store.hostedBeginSlotCapture = nil
        store.hostedEndSlotCapture = nil
        store.hostedApplyMIDIMappings = nil
        store.hostedApplyVoiceTuning = nil
        store.hostedListBookmarkedFolders = nil
        store.hostedListFolderFiles = nil
        store.hostedDeleteLoadDialogFile = nil
        store.hostedRecordingsPurgePreview = nil
        store.hostedPurgeRecordings = nil
        store.hostedAddBookmarkedFolder = nil
        store.hostedRemoveBookmarkedFolder = nil
        store.hostedReorderBookmarkedFolders = nil
        store.hostedImportSample = nil
        store.hostedRegisterDroppedFolder = nil
        store.hostedLoadDialogFileURL = nil
        store.hostedLoadBrowserSampleFile = nil
        store.hostedLoadAdjacentSampleFile = nil
        store.hostedLoadDialogDirectoryURL = nil
    }
}
