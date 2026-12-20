//
//  SampleStore.swift
//  Shared between the standalone app and the AU extension.
//
//  Per-instance UI state + document owner. Every edit mutates the preset and
//  syncs the engine through the hosted bridge (set by AudioUnitViewController;
//  nil in the standalone UI-debug app, where edits are UI-only).
//

import Foundation
import Observation
#if canImport(UIKit)
import UIKit
#else
import AppKit
#endif

/// A folder entry shown in the LOAD dialog: the built-in Factory library or
/// a security-scoped bookmarked place (provided by the hosted bridge).
struct LoadDialogFolder: Identifiable, Equatable {
    let id: String
    let name: String
    let deletable: Bool
    let sizeBytes: Int64?
}

struct LoadDialogFileEntry: Identifiable, Equatable {
    let relativePath: String
    let name: String
    let isDirectory: Bool
    let sizeBytes: Int64?
    /// False for iCloud placeholders that only exist remotely: shown dimmed
    /// with a slashed-cloud icon and not tappable (loading would fail).
    var isDownloaded: Bool = true

    var id: String { relativePath }
}

enum PresetDialogMode {
    case load
    case save
}

struct PresetDialogFolder: Identifiable, Equatable {
    static let homeID = "__preset_home__"
    static let factoryID = "__preset_factory__"

    let id: String
    let name: String
    let folderName: String?
    let deletable: Bool

    static var home: PresetDialogFolder {
        PresetDialogFolder(id: homeID, name: PresetLibrary.section.rootLabel, folderName: nil, deletable: false)
    }

    /// Read-only bundle content (Shared/Resources/Presets), browsed with real
    /// subfolder navigation unlike the flat user folders. LOAD mode only.
    static var factory: PresetDialogFolder {
        PresetDialogFolder(id: factoryID, name: "Factory", folderName: nil, deletable: false)
    }
}

struct PresetDialogFileEntry: Identifiable, Equatable {
    let name: String
    /// Shown on the right of the row like in the LOAD dialog: preset files
    /// embed their audio, so their size is what the user actually cares about.
    let sizeBytes: Int64?
    /// Subfolder inside the Factory presets tree (user folders stay flat).
    var isDirectory = false

    var id: String { name }
}

enum RecInputMode: Int {
    case off = 0
    case on = 1
    case `self` = 2
    /// INPUT ON with the Rec gesture quantized to the host grid (kernel
    /// `kInputCaptureModeSync`): press arms the start, release arms the end.
    case sync = 3
    /// RESAMPLE with the Rec gesture quantized to the host grid (kernel
    /// `kInputCaptureModeSelfSync`).
    case selfSync = 4
    /// INPUT ON fed by a browser tab through the Oxo Bridge extension
    /// (desktop VST3 / AUv2 only, opt-in: `chromeInputAvailable`). 5 in every
    /// Oxo product.
    case chrome = 5

    var label: String {
        switch self {
        case .off: return "INPUT OFF"
        case .on: return "INPUT ON"
        case .self: return "RESAMPLE"
        case .sync: return "INPUT SYNC"
        case .selfSync: return "RESAMPLE SYNC"
        case .chrome: return "INPUT CHROME"
        }
    }

    var isEnabled: Bool {
        self != .off
    }

    /// Records the host's input bus (not the plugin's own output).
    var recordsInput: Bool {
        self == .on || self == .sync
    }

    /// Records the plugin's own MASTER output (MONITOR is meaningless).
    var recordsSelf: Bool {
        self == .self || self == .selfSync
    }

    /// The Rec gesture is quantized to the host grid (the kernel owns the take).
    var isSync: Bool {
        self == .sync || self == .selfSync
    }
}

/// INPUT SYNC grid, in quarter bars (kernel `setCaptureSyncQuantum`): one
/// bar, hard-coded (the kernel takes any 1...64 if a setting ever returns).
let kRecSyncQuantumQuarterBars = 4

/// Kernel `captureSyncState()` mirrored for the Rec button.
enum CaptureSyncState: Int {
    case idle = 0
    case armedStart = 1
    case recording = 2
    case armedStop = 3
}

/// A standard alert / confirm / prompt dialog, mirroring the prototype's JS
/// `alert` / `confirm` / `prompt`.
struct DialogRequest: Identifiable {
    enum Kind { case alert, confirm, prompt }
    let id = UUID()
    var kind: Kind
    var title: String
    var message: String? = nil
    var confirmLabel: String = "OK"
    var cancelLabel: String = "Cancel"
    var placeholder: String = ""
    var initialText: String = ""
    var promptRequiresNonEmptyInput: Bool = false
    var prefersFullscreen: Bool = false
    var prefersGlobalAccent: Bool = false
    var accentColorHexOverride: Int? = nil
    /// An optional checkbox under the message (`.confirm`) or the field
    /// (`.prompt`): when set, the confirm calls ITS action with the text and
    /// the box's state instead of `onConfirm`.
    /// A struct, not a closure property: `onConfirm` must stay the ONLY
    /// closure of the memberwise init (every `DialogRequest(...) { _ in }`
    /// trailing closure binds to it).
    var checkbox: Checkbox? = nil
    /// Called with the (trimmed) text field contents for `.prompt`, "" otherwise.
    var onConfirm: (String) -> Void = { _ in }

    struct Checkbox {
        var label: String
        var initial: Bool
        var onConfirm: (_ text: String, _ checked: Bool) -> Void
    }

    /// The confirm action (the button, RETURN): `checked` = the box's state
    /// (`SampleStore.dialogCheckboxChecked`).
    func fireConfirm(text: String, checked: Bool) {
        if let checkbox { checkbox.onConfirm(text, checked) } else { onConfirm(text) }
    }
}

/// One selectable row in a `DropdownRequest` (oxo_steps `DropdownItem`).
struct DropdownItem: Identifiable {
    let id = UUID()
    let label: String
    var active: Bool = false       // current preset → accent fill
    let action: () -> Void
    var onDelete: (() -> Void)? = nil   // trailing cross (preset list rows)
    var isSeparator: Bool = false
    /// Shown dimmed and inert (e.g. Paste with an empty slot clipboard): the
    /// row stays visible so the feature is discoverable.
    var enabled: Bool = true
    /// Optional trailing symbol for submenu-like rows.
    var trailingSystemImage: String? = nil
    /// True = close the dropdown before running `action` (normal row behavior).
    /// False = keep it open (used by rows that spawn a submenu panel).
    var closesDropdownOnTap: Bool = true
    /// Bright + an accent dot after the label: "this one is doing something"
    /// (Oxo Drums: a sequencer lane with steps off their default).
    var emphasized: Bool = false

    init(label: String,
         active: Bool = false,
         action: @escaping () -> Void,
         onDelete: (() -> Void)? = nil,
         isSeparator: Bool = false,
         enabled: Bool = true,
         trailingSystemImage: String? = nil,
         closesDropdownOnTap: Bool = true,
         emphasized: Bool = false) {
        self.label = label
        self.active = active
        self.action = action
        self.onDelete = onDelete
        self.isSeparator = isSeparator
        self.enabled = enabled
        self.trailingSystemImage = trailingSystemImage
        self.closesDropdownOnTap = closesDropdownOnTap
        self.emphasized = emphasized
    }
}

/// Which top-bar button a `DropdownRequest` opens under.
enum DropdownAnchor {
    case presets
    case menu
    /// The logo menu under the top-bar logo (macOS VST3/AUv2: window zoom +
    /// themes; iPad: themes). Left-aligned to the logo instead of
    /// right-aligned to the button.
    case logo
    /// Under an arbitrary field (Settings > Theme). The rect is in the dialog
    /// layer's coordinate space (`OxoDialogLayerSpace`); left edges line up.
    case frame(CGRect)
    /// To the RIGHT of a field, bottom edges lined up (the single-cycle
    /// picker: too tall for either side of the wave strip's button row).
    case beside(CGRect)
    /// OXO DRUMS: to the RIGHT of a canvas field (`.frame`'s space), top
    /// edges lined up (POSITION's "Spread on >").
    case right(CGRect)
}

/// A vertical list presented under a top-bar button (oxo_steps
/// `DropdownRequest`, vertical lists only): preset list or hamburger menu.
struct DropdownRequest: Identifiable {
    let id = UUID()
    var items: [DropdownItem]
    var width: CGFloat = 300
    var anchor: DropdownAnchor = .presets
    /// Items flow top-to-bottom into this many equal columns (short option
    /// lists that would otherwise scroll, e.g. the single-cycle picker).
    var columns = 1
    /// UNEVEN columns: the item count of each column, top-to-bottom (the
    /// lane picker's 8 / 6 / 6). Empty = `columns` equal ones.
    var columnSizes: [Int] = []
    /// Full-width rows under the columns (the single-cycle picker's
    /// "Current (N)").
    var footerItems: [DropdownItem] = []
    /// A `.frame` anchor measured in the dialog layer itself (a dialog's
    /// field), not on the canvas: never moved by `drumsCanvasToLayer`.
    var inLayerSpace = false
}

/// Side panel opened from a menu row (same visual style as `DropdownRequest`).
struct DropdownSubmenuRequest: Identifiable {
    let id = UUID()
    var sourceItemLabel: String
    var items: [DropdownItem]
    var width: CGFloat = 240
    /// Same as `DropdownRequest.columns` / `footerItems` (the pad menu's
    /// choke groups: two columns of 8 + OFF).
    var columns = 1
    var footerItems: [DropdownItem] = []
}

struct LastChangedControlInfo: Equatable {
    var name: String
    var value: String
}

@Observable
final class SampleStore {

    var preset = SamplePreset()
    var selectedSlotIndex = 0
    var copySourceSlotIndex: Int?
    var dialog: DialogRequest? {
        didSet { if dialog?.id != oldValue?.id { dialogCheckboxChecked = dialog?.checkbox?.initial ?? false } }
    }
    /// The open dialog's checkbox (`DialogRequest.checkbox`) state.
    var dialogCheckboxChecked = false
    var dropdown: DropdownRequest?
    var dropdownSubmenu: DropdownSubmenuRequest?
    var currentPresetName = ""       // last loaded/saved named preset
    var currentPresetFolderName: String?
    /// Set when the current preset came from the read-only Factory tree, to
    /// the subpath it was loaded from ([] at the root). It cannot ride on
    /// `currentPresetFolderName`, which stays nil for a factory preset so a
    /// later SAVE proposes Home; without it the LOAD dialog reopens on Home.
    var currentPresetFactoryPath: [String]?
    var isAboutPresented = false
    var isTipsPresented = false
    /// "MIDI IN Capture" — when ON, the whole host MIDI-IN stream
    /// (notes, CC, pitch bend) is redirected to the SELECTED ENGINE's channel
    /// (OXO DRUMS: engine N = channel N, `DrumsEngineBridge`), as if the
    /// keyboard's output channel had been switched (engine-side remap; the
    /// sequencer output and preview taps are untouched). A USER PREFERENCE
    /// (`midi_in_capture`), not preset state. Missing (first install) = ON.
    var midiInCaptureEnabled = OxoStorage.sharedDefaults.object(forKey: SampleStore.midiInCaptureDefaultsKey) == nil
        || OxoStorage.sharedDefaults.bool(forKey: SampleStore.midiInCaptureDefaultsKey)
    static let midiInCaptureDefaultsKey = "midi_in_capture"
#if os(iOS)
    /// iPAD: the PADS ORDER of the 8 x 2 grid (Settings). A user preference;
    /// mirrored into `DrumsPadL.padOrder`, which the geometry reads.
    var padLayoutOrder: DrumsPadOrder = SampleStore.persistedPadLayoutOrder() {
        didSet {
            DrumsPadL.padOrder = padLayoutOrder
            OxoStorage.sharedDefaults.set(padLayoutOrder.rawValue, forKey: Self.padLayoutOrderDefaultsKey)
        }
    }
    private static let padLayoutOrderDefaultsKey = "pad_layout_order"
    private static func persistedPadLayoutOrder() -> DrumsPadOrder {
        let order = OxoStorage.sharedDefaults.string(forKey: padLayoutOrderDefaultsKey).flatMap(DrumsPadOrder.init) ?? .halves
        DrumsPadL.padOrder = order
        return order
    }
#endif
    var isExportFolderPickerPresented = false
    var isPresetExportPickerPresented = false
    var presetExportTempURL: URL?
    var isSlotSampleSavePickerPresented = false
    var slotSampleSaveTempURL: URL?
    var isImportAllFolderPickerPresented = false
    var isImportOnePresetPickerPresented = false
    /// "Import all presets" asks WHERE before it asks WHAT: a shared preset
    /// pack lands in its own folder instead of littering Home. Home is always
    /// the default — the choice is per import, never remembered.
    var isImportAllDestinationPresented = false
    var importAllDestinationIsNewFolder = false
    var importAllNewFolderName = ""
    /// Confirmed destination, consumed by the source-folder picker result.
    /// nil = Home. The folder itself is only created once files land in it, so
    /// a cancelled picker leaves no empty folder behind.
    @ObservationIgnored private var importAllDestinationFolderName: String?
    var isLoadDialogPresented = false
    var isPresetDialogPresented = false
    var isWaveformDialogPresented = false
    /// An audio file is being dragged over the waveform (desktop drop
    /// highlight; the AppKit drag destination owns it).
    var isWaveformDropTargeted = false

    // MARK: - REC/input state (SESSION state riding on the preset)

    // Stored in `preset` so host sessions restore the REC section exactly,
    // but they are NOT document state: the preset-load path keeps the live
    // values, and the setters bypass the undo stack (see setRecInputMode).
    /// A stored INPUT CHROME reads as OFF while the feature is unavailable
    /// (iPad) or disabled in Settings: nothing records, nothing listens.
    var recInputMode: RecInputMode {
        let mode = RecInputMode(rawValue: preset.recInputMode) ?? .off
        return mode == .chrome && !chromeInputAvailable ? .off : mode
    }
    var recInputGain: Int { preset.recInputGain }
    var recMonitorLevel: Int { preset.recMonitorLevel }
    var recInputMeterDb: Float = -96
    /// Peak-hold for the meter: the highest level of the last
    /// `kMeterPeakHoldSeconds`, shown as a single held LED above the bar.
    var recInputMeterPeakDb: Float = -96
    @ObservationIgnored private var recInputMeterPeakTime: TimeInterval = 0
    static let kMeterPeakHoldSeconds: TimeInterval = 0.5
    var slotRecordActivity = Array(repeating: false, count: SamplePreset.slotCount)
    /// INPUT SYNC: what the kernel is doing with the Rec gesture (30 Hz
    /// poll). The Rec button draws from this whenever it is not idle — under
    /// SYNC the finger is long gone when the take actually starts / ends.
    var captureSyncState: CaptureSyncState = .idle
    var captureSyncPhase: Float = 0
    /// 0...1 position in the host's bar while a take runs (the pie in the
    /// "Recording..." pill), -1 = not recording / no host time (pie hidden).
    var captureBarPhase: Float = -1
    /// Slot 0 voice read positions in sample frames (-1 = silent), polled at
    /// 30 Hz for the waveform's voice playheads. Only the active ones.
    var voicePlayheads: [Float] = []

    /// True when this instance is the aumu (instrument) registration: it has
    /// no input bus, so INPUT ON can never record. Set by the AUVC bridge.
    var hostedIsInstrument = false

    var recInputEnabled: Bool { recInputMode.isEnabled }
    /// A take is being written right now (not merely armed): the waveform's
    /// "recording" badge. Under INPUT SYNC the kernel's state is the truth.
    var isRecordingTake: Bool {
        switch captureSyncState {
        case .recording, .armedStop: return true
        case .armedStart: return false
        case .idle: return !recInputMode.isSync && slotRecordActivity[selectedSlotIndex]
        }
    }
    var recMonitorInteractive: Bool { !recInputMode.recordsSelf }
    /// INPUT ON selected on the instrument AU: the meter zone shows an
    /// explanation instead of a level that can never move.
    var recInputUnavailableNotice: Bool { hostedIsInstrument && recInputMode.recordsInput }

    /// The VST3 / AUv2 bridge runs the localhost server INPUT CHROME needs.
    var hostedSupportsChromeInput = false
    /// Settings "Enable recording from Chrome extension (experimental)", user
    /// preference `chrome_input_enabled`, missing = OFF. OFF: the INPUT chip
    /// never offers CHROME and the engine's localhost server never runs.
    var chromeInputEnabled = SampleStore.chromeInputPreference {
        didSet {
            Self.appGroupDefaults.set(chromeInputEnabled, forKey: Self.chromeInputEnabledDefaultsKey)
            hostedSetChromeInputAllowed?(chromeInputEnabled)
            if !chromeInputEnabled { dropChromeInputMode() }
        }
    }
    static let chromeInputEnabledDefaultsKey = "chrome_input_enabled"
    static var chromeInputPreference: Bool {
        OxoStorage.sharedDefaults.bool(forKey: chromeInputEnabledDefaultsKey)
    }
    var chromeInputAvailable: Bool { hostedSupportsChromeInput && chromeInputEnabled }
    @ObservationIgnored var hostedSetChromeInputAllowed: ((Bool) -> Void)?
    /// Engine `chromeInputStatus` (30 Hz poll, INPUT CHROME only): 0 off,
    /// 1 port busy, 2 waiting for the extension, 3 connected without audio,
    /// 4 streaming, 5 disabled (another instance turned the preference OFF).
    var chromeInputStatus = 0
    /// INPUT CHROME without audio yet: the meter zone explains what is missing.
    var recInputChromeNotice: String? {
        guard recInputMode == .chrome else { return nil }
        switch chromeInputStatus {
        case 4: return nil
        case 1: return "PORT 47390 IS USED\nBY ANOTHER APP.\nRETRYING..."
        case 3: return "BROWSER CONNECTED.\nCLICK \"SEND THIS TAB\"\nIN OXO BRIDGE"
        default: return "WAITING FOR THE\nOXO BRIDGE BROWSER\nEXTENSION"
        }
    }

    // MARK: - LOAD dialog state

    /// Simple's Factory samples / Recordings folders: Factory samples is no
    /// longer a Browser row (OXO DRUMS, 2026-09-29), Recordings is again
    /// (`$LIBRARY/User/Recordings`, 2026-10-02); both stay the `sourceFolderID` of a
    /// take and places the bridge resolves.
    static let factoryFolderID = "factory"
    static let recordingsFolderID = "recordings"
    /// OXO DRUMS: the Browser's place on a new instance (`DrumsLibrary.BrowserRoot`).
    static var defaultBrowserFolderID: String {
        DrumsLibrary.BrowserRoot.factoryDemos.isShown
            ? DrumsLibrary.BrowserRoot.factoryDemos.rawValue
            : DrumsLibrary.BrowserRoot.factoryTracks.rawValue
    }

    static func normalizedDisplayFileName(_ raw: String) -> String {
        var name = raw
            .replacingOccurrences(of: "\\", with: "/")
            .trimmingCharacters(in: .whitespacesAndNewlines)
        guard !name.isEmpty else { return "" }
        name = (name as NSString).lastPathComponent
        name = (name as NSString).deletingPathExtension
            .trimmingCharacters(in: .whitespacesAndNewlines)
        guard !name.isEmpty else { return "" }
        return String(name.prefix(80))
    }

    /// OXO DRUMS: the Browser's fixed rows — FACTORY: Demos / Presets / Tracks /
    /// Kits / Pads / Samples (the installed library's folders) | USER: Demos / Presets
    /// / Tracks / Kits / Pads / Samples, Recordings (the takes) — Demos / Presets only
    /// when their folder exists (`BrowserRoot.isShown`) | PACKS: one row per
    /// `Packs/<pack>` folder — then the bookmarked folders (FAVOURITES,
    /// `refreshLoadDialogFolders`). Sections: `DrumsLibrary.BrowserSection`.
    private static var browserRootFolders: [LoadDialogFolder] {
        let roots = DrumsLibrary.BrowserRoot.allCases.filter(\.isShown).map {
            LoadDialogFolder(id: $0.rawValue, name: $0.title, deletable: false, sizeBytes: nil)
        }
        let packs = DrumsLibrary.installedPackNames().map {
            LoadDialogFolder(id: DrumsLibrary.packFolderID($0), name: $0, deletable: false, sizeBytes: nil)
        }
        return roots + [LoadDialogFolder(id: recordingsFolderID, name: DrumsLibrary.recordingsFolderName,
                                         deletable: false, sizeBytes: nil)] + packs
    }

    var loadDialogFolders: [LoadDialogFolder] = SampleStore.browserRootFolders
    /// OXO DRUMS: `prepareBrowser` ran once (the folder default above is
    /// never empty, so the bookmarked folders need an explicit first fetch).
    @ObservationIgnored var browserPrepared = false
    /// Takes old enough to be purged, refreshed with the folder list. Drives
    /// the PURGE offer on the Recordings row: the offer only ever shows up
    /// when it would actually delete something.
    var recordingsPurgeCandidates: (count: Int, bytes: Int64) = (0, 0)
    /// OXO DRUMS: never. Presets REFERENCE their recordings (nothing is
    /// embedded), so a purge would silence pads; the folder is the user's.
    var canPurgeRecordings: Bool { false }

    var loadDialogFiles: [LoadDialogFileEntry] = []
    /// OXO DRUMS: the Browser shows Factory and the library is not installed
    /// (the FILES column says so instead of listing nothing).
    var browserFactoryMissing = false
    var browserOxoFactoryInstalled = DrumsLibrary.oxoFactoryInstalled
    var browserShowFactoryBanner: Bool {
        browserInFactory && !browserOxoFactoryInstalled && browserEmptyMessage == nil
    }
    /// OXO DRUMS: what the FILES column says instead of listing nothing:
    /// the factory library is not installed, a search matched nothing, or a
    /// user-data folder (Recordings / Presets / Tracks / Kits / Pads, any
    /// depth) is empty — a first-time user learns where saves land.
    var browserEmptyMessage: String? {
        if browserFactoryMissing { return "Factory library is missing" }
        guard loadDialogFiles.isEmpty else { return nil }
        if !browserSearch.isEmpty { return "No matching files" }
        if loadDialogFolderID == DrumsLibrary.BrowserRoot.userSamples.rawValue {
            return loadDialogPathComponents.isEmpty ? "Copy your own samples here" : nil
        }
        let what: String
        switch loadDialogFolderID {
        case Self.recordingsFolderID: what = "recordings"
        case DrumsLibrary.BrowserRoot.userPresets.rawValue: what = "presets"
        case DrumsLibrary.BrowserRoot.userTracks.rawValue: what = "tracks"
        case DrumsLibrary.BrowserRoot.userKits.rawValue: what = "kits"
        case DrumsLibrary.BrowserRoot.userPads.rawValue: what = "pads"
        default: return nil
        }
        return what == "recordings" ? "Your recordings will be here" : "Your saved \(what) will be here"
    }
    /// OXO DRUMS: the Browser's FILES filter — `loadDialogFiles` keeps the
    /// rows whose name contains it (case / diacritic insensitive, sub-folders
    /// included). Empty = everything. Reset whenever the column changes
    /// folder (`refreshLoadDialogFiles`).
    private(set) var browserSearch = ""
    /// The search field is being edited (the view mirrors its focus here;
    /// false from outside = end the editing — Tab, `browserFocusFirstFile`).
    var browserSearchFocused = false
    @ObservationIgnored private var browserUnfilteredFiles: [LoadDialogFileEntry] = []
    /// A background listing is running (`refreshLoadDialogFilesInBackground`):
    /// the FILES rows on screen are the previous location's — the Browser
    /// keeps them inert and dims them after a beat.
    private(set) var browserListing = false
    @ObservationIgnored private var browserListGeneration = 0
    /// The location `browserUnfilteredFiles` lists ([folder id] + path).
    @ObservationIgnored private var browserListedLocation: [String] = []
    @ObservationIgnored private var browserSearchLocation: [String] = []
    var loadDialogFolderID = SampleStore.defaultBrowserFolderID
    var loadDialogPathComponents: [String] = []
    var loadDialogSelectedFile: String?
    /// Desktop only (Finder-style browsing): the folder row a single click
    /// highlighted, waiting for the double-click that opens it.
    var loadDialogHighlightedFolder: String?
    var loadDialogAudition = false
    /// OXO DRUMS browser AUTOLOAD: a file click loads it into the selected pad
    /// (the dialog's behaviour). OFF = a click only selects (+ a load-free
    /// preview while PREVIEW is on); a double-click loads. User preference.
    var browserAutoload = SampleStore.persistedBrowserAutoload() {
        didSet { Self.appGroupDefaults.set(browserAutoload, forKey: Self.browserAutoloadDefaultsKey) }
    }
    /// Settings "Show help tooltips" (the OPTIONAL tips, OxoHelpTips.swift).
    /// User preference `show_help_tooltips`, missing = ON.
    var showsHelpTooltips = OxoStorage.sharedDefaults.object(forKey: SampleStore.showsHelpTooltipsDefaultsKey) == nil
        || OxoStorage.sharedDefaults.bool(forKey: SampleStore.showsHelpTooltipsDefaultsKey) {
        didSet { Self.appGroupDefaults.set(showsHelpTooltips, forKey: Self.showsHelpTooltipsDefaultsKey) }
    }
    static let showsHelpTooltipsDefaultsKey = "show_help_tooltips"
    var waveformAuditionPlaying = false
    var waveformAuditionStartedAt: Date?
    /// "Single cycle" wavetable browsing (persisted per slot as
    /// `sampleSingleCycleSmpl`): index into `SampleSlot.singleCycleOptions`,
    /// nil for a free length lock ("Current (N)"). Non-OFF = TRIM START / END
    /// locked one cycle apart, snapped to cycles.
    var waveformSingleCycleIndex: Int? {
        SampleSlot.singleCycleOptions.firstIndex(of: selectedSlot.sampleSingleCycleSmpl)
    }
    /// Effective cycle in frames for the loaded file (divisor options resolved).
    var waveformSingleCycleLength: Int { selectedSlot.singleCycleSmpl }
    /// Free length lock in frames (0 = none): END = START + lock, pair slides.
    var waveformLockedTrimLength: Int { selectedSlot.lockedTrimLengthSmpl }
    /// MONITOR level of the audition path, shared by the LOAD and waveform
    /// dialogs: a linear amplitude knob where 100 = unity, like the REC
    /// monitor. Pure session state on this instance — a preview being too loud
    /// next to what the user plays is a monitoring matter, so it never enters a
    /// preset and is not persisted.
    ///
    /// Starts BELOW unity so the bar is visibly part-filled: a full bar looks
    /// like a decoration, a part-filled one invites the drag.
    var auditionMonitorLevel = SampleStore.auditionMonitorDefaultLevel
    /// BYPASS INDIVIDUAL OUTPUTS (menu): every slot mixes to MASTER while on,
    /// leaving each slot's OUTPUT setting alone. Pure monitoring state on this
    /// instance — "let me hear everything for a sec" when a preset routes to
    /// individual outs the session has no tracks for. Never saved (not in the
    /// preset, not in the host session) and switched OFF by every document
    /// load, so it can never explain away a silent slot later.
    var bypassIndividualOutputs = false
    /// Bumped by arrow-key navigation so the list scrolls the newly selected
    /// row into view; a plain tap must not scroll (the row is already visible).
    var loadDialogKeyboardRevealTick = 0
    var lastChangedControlInfo: LastChangedControlInfo?

    // MARK: - Preset dialog state

    var presetDialogMode: PresetDialogMode = .load
    var presetDialogFolders: [PresetDialogFolder] = [.home]
    var presetDialogFiles: [PresetDialogFileEntry] = []
    var presetDialogFolderID = PresetDialogFolder.homeID
    /// Position inside the Factory presets tree; always empty elsewhere.
    var presetDialogPathComponents: [String] = []
    var presetDialogSelectedFile: String?
    /// Desktop only: folder row highlighted by a single click, see
    /// `loadDialogHighlightedFolder`.
    var presetDialogHighlightedFolder: String?
    var presetDialogSaveName = ""
    /// See `loadDialogKeyboardRevealTick`.
    var presetDialogKeyboardRevealTick = 0

    var presetDialogIsSaveMode: Bool { presetDialogMode == .save }
    var presetDialogInFactory: Bool { presetDialogFolderID == PresetDialogFolder.factoryID }
    var canGoToPresetDialogParent: Bool { !presetDialogPathComponents.isEmpty }

    var canGoToLoadDialogParent: Bool { !loadDialogPathComponents.isEmpty }

    /// Second tap on the same file row within this window = double-tap
    /// (close). The first tap always selects immediately — no wait.
    private static let loadDialogDoubleTapWindow: TimeInterval = 0.35
    private static let presetDialogDoubleTapWindow: TimeInterval = 0.35
    /// Folder rows in the Browser / the dialogs' FILES column: `true` = the
    /// Finder behaviour, a single click only highlights
    /// (`loadDialogHighlightedFolder` / `presetDialogHighlightedFolder`), a
    /// DOUBLE-CLICK opens. `false` = Files-app style, one tap opens (OXO
    /// DRUMS since 2026-12: chevron rows, `clickFollowsFolderOpen`).
    static let dialogFoldersOpenOnDoubleTap = false
    private static let lastChangedControlFadeDelay: TimeInterval = 3
    @ObservationIgnored private var lastLoadDialogTapName: String?
    @ObservationIgnored private var lastLoadDialogTapDate = Date.distantPast
    @ObservationIgnored private var lastPresetDialogTapName: String?
    @ObservationIgnored private var lastPresetDialogTapDate = Date.distantPast
    @ObservationIgnored private var lastChangedControlToken: UInt64 = 0
    var slotMIDIActivity = Array(repeating: false, count: SamplePreset.slotCount)
    // Per-slot sequencer control-lane modulation (-50...+50), indexed by
    // `ControlTarget.engineCode - 1`. Display only: the kernel owns the real
    // values and this mirror is refreshed by the 30 Hz poll, exactly like
    // `slotMIDIActivity`. The knobs/sliders never move — the indicators do.
    var slotControlModulation = Array(
        repeating: Array(repeating: 0, count: ControlTarget.slotTargetCount),
        count: SamplePreset.slotCount)
    @ObservationIgnored private var slotMutePaintTarget: Bool?
    @ObservationIgnored private var slotMutePaintTouched: Set<Int> = []

    @ObservationIgnored private static let initSlotTemplate: SampleSlot = {
        let decoder = JSONDecoder()
        let bundle = Bundle(for: SampleStore.self)

        if let bundleURL = bundle.url(forResource: "init_slot", withExtension: "json"),
           let data = try? Data(contentsOf: bundleURL),
           let slot = try? decoder.decode(SampleSlot.self, from: data) {
            return slot
        }

        let sourceURL = URL(fileURLWithPath: #filePath)
            .deletingLastPathComponent()
            .deletingLastPathComponent()
            .appendingPathComponent("init_slot.json")

        if let data = try? Data(contentsOf: sourceURL),
           let slot = try? decoder.decode(SampleSlot.self, from: data) {
            return slot
        }

        return SampleSlot()
    }()
    @ObservationIgnored private var activeSlotCaptureIndexes: Set<Int> = []
    // Captures started by the MIDI-learned `record` element. Their takes land
    // without an undo step: a performer punching in from a controller would
    // otherwise flood the history with recordings.
    @ObservationIgnored private var midiStartedCaptureIndexes: Set<Int> = []

    // MARK: - Undo/redo

    // Snapshot-based: edits within `undoCoalesceInterval` of each other merge
    // into one undo step, so a knob/slider drag is a single step.
    private var undoStack: [SamplePreset] = []
    private var redoStack: [SamplePreset] = []
    @ObservationIgnored private var lastEditDate = Date.distantPast
    private static let undoCoalesceInterval: TimeInterval = 0.6
    private static let undoDepthLimit = 50

    // Audio the history retains ON TOP of the current preset. AUv3 extensions
    // share ONE ~360 MB footprint across every instance of the plugin in a
    // host, and one maxed-out instance already needs ~40 MB for its preset plus
    // the engine's decoded buffers, so the history only gets a small slice.
    // 32 MB is ~16 edits on 30 s takes; short samples never reach it (the
    // 50-step depth limit bites first).
    private static let historyByteLimit = 32_000_000
    private static let historyByteWarning = 16_000_000
    private static let historyByteCritical = 28_800_000 // 90%: trimming imminent

    enum HistorySizeLevel { case quiet, warning, critical }

    struct HistorySize {
        var bytes: Int
        var text: String
        var level: HistorySizeLevel
    }

    // SAMPLE-ERA seams: the topbar chips keep calling `undo()`/`canUndo`, but
    // with a coordinator installed they walk the MERGED timeline (both
    // halves). The coordinator itself uses `performUndo()`/`hasUndoSteps`,
    // which never re-enter the seam.
    @ObservationIgnored var drumsUndo: (() -> Void)?
    @ObservationIgnored var drumsRedo: (() -> Void)?
    @ObservationIgnored var drumsCanUndo: (() -> Bool)?
    @ObservationIgnored var drumsCanRedo: (() -> Bool)?

    var hasUndoSteps: Bool { !undoStack.isEmpty }
    var hasRedoSteps: Bool { !redoStack.isEmpty }

    var canUndo: Bool { drumsCanUndo?() ?? hasUndoSteps }
    var canRedo: Bool { drumsCanRedo?() ?? hasRedoSteps }
    var isCopyArmed: Bool { copySourceSlotIndex != nil }

    // Cost of BOTH history stacks, surfaced in the waveform dialog header once
    // it gets big. Audio blobs are COW-shared between snapshots, so each unique
    // sampleID counts once; blobs still referenced by the current preset cost
    // nothing extra (they are not freed by dropping steps) and are skipped.
    var historySize: HistorySize {
        let bytes = historyAudioBytes
        let level: HistorySizeLevel
        switch bytes {
        case Self.historyByteCritical...: level = .critical
        case Self.historyByteWarning...: level = .warning
        default: level = .quiet
        }
        return HistorySize(bytes: bytes, text: "undo/redo \(Self.formattedByteSize(bytes))", level: level)
    }

    private var historyAudioBytes: Int {
        var seen = Set<String>()
        if preset.slot.sampleData != nil { seen.insert(preset.slot.sampleID) }
        var bytes = 0
        for stack in [undoStack, redoStack] {
            for snapshot in stack {
                let slot = snapshot.slot
                guard let data = slot.sampleData, !data.isEmpty,
                      seen.insert(slot.sampleID).inserted else { continue }
                bytes += data.count
            }
        }
        return bytes
    }

    func requestClearHistoryPrompt() {
        dialog = DialogRequest(
            kind: .confirm,
            title: "Undo history",
            message: "Delete undo / redo history ?",
            confirmLabel: "Delete") { [weak self] _ in
                self?.clearHistory()
            }
    }

    func clearHistory() {
        undoStack.removeAll()
        redoStack.removeAll()
        lastEditDate = .distantPast
        drumsDidClearHistory?()
    }

    /// SAMPLE-ERA: tells the coordinator this half's history is gone, so the
    /// merged timeline can drop the matching markers instead of skipping them.
    @ObservationIgnored var drumsDidClearHistory: (() -> Void)?

    // Size of the preset document as saved to disk / handed to the host as
    // fullState (topbar label under the preset name). The embedded audio
    // dominates and inflates by 4/3 as base64, so it is estimated instead of
    // encoding megabytes on every view pass. The parameter JSON around it and
    // the sequencer half are encoded for real, but only when the AUDIO
    // changes (load/resample/trim/record/undo/preset load): the getter runs
    // on every preset mutation, knob drags included, and re-encoding tens of
    // KB per drag tick buys nothing — those parts move the total by bytes.
    var presetSizeText: String {
        var audioBytes = 0
        var signature = ""
        let count = preset.slot.sampleData?.count ?? 0
        audioBytes += ((count + 2) / 3) * 4
        signature += "\(preset.slot.sampleID):\(count);"
        if let cache = presetSizeCache, cache.signature == signature {
            return cache.text
        }
        var stripped = preset
        stripped.slot.sampleData = nil
        var bytes = audioBytes
        bytes += ((try? stripped.encodedJSON())?.count ?? 0)
        let text = Self.formattedByteSize(bytes)
        presetSizeCache = (signature, text)
        return text
    }

    @ObservationIgnored private var presetSizeCache: (signature: String, text: String)?

    /// Right-hand size column of the LOAD and PRESET dialog file rows.
    static func fileSizeLabel(bytes: Int64?) -> String? {
        guard let bytes else { return nil }
        let kb = max(0, Int((bytes + 1023) / 1024))
        if kb > 1000 {
            return String(format: "%.1f MB", Double(kb) / 1024.0)
        }
        return "\(kb) KB"
    }

    static func formattedByteSize(_ bytes: Int) -> String {
        bytes >= 1_000_000
            ? String(format: "%.1f MB", Double(bytes) / 1_000_000)
            : String(format: "%.0f KB", Double(bytes) / 1_000)
    }

    func undo() {
        if let drumsUndo { drumsUndo(); return }
        performUndo()
    }

    func redo() {
        if let drumsRedo { drumsRedo(); return }
        performRedo()
    }

    /// This half's own undo step (the pre-merge `undo()` body).
    func performUndo() {
        cancelCopyMode()
        guard let snapshot = undoStack.popLast() else { return }
        redoStack.append(preset)
        preset = withLiveInputConfig(snapshot)
        lastEditDate = .distantPast
        syncEngine()
    }

    /// This half's own redo step (the pre-merge `redo()` body).
    func performRedo() {
        cancelCopyMode()
        guard let snapshot = redoStack.popLast() else { return }
        undoStack.append(preset)
        preset = withLiveInputConfig(snapshot)
        lastEditDate = .distantPast
        syncEngine()
    }

    // REC input/monitor are SESSION state riding on the preset: history and
    // preset loads must never move them, so any snapshot being adopted gets
    // the live values re-injected first.
    private func withLiveInputConfig(_ snapshot: SamplePreset) -> SamplePreset {
        var adjusted = snapshot
        adjusted.recInputMode = preset.recInputMode
        adjusted.recInputGain = preset.recInputGain
        adjusted.recMonitorLevel = preset.recMonitorLevel
        adjusted.themeId = preset.themeId
        return adjusted
    }

    /// SAMPLE-ERA: fires when this half actually pushed an undo step, so the
    /// coordinator can keep ONE chronological timeline across both halves.
    /// Coalesced edits push nothing and fire nothing, which is what the single
    /// timeline wants too.
    @ObservationIgnored var drumsDidPushUndoStep: (() -> Void)?

    // Call BEFORE mutating the preset. `before`: the step's state when the
    // document already moved without one (a previewed edit), never coalesced.
    private func recordUndoSnapshot(before: SamplePreset? = nil) {
        let now = Date()
        if before != nil || now.timeIntervalSince(lastEditDate) > Self.undoCoalesceInterval {
            undoStack.append(before ?? preset)
            if undoStack.count > Self.undoDepthLimit {
                undoStack.removeFirst()
            }
            drumsDidPushUndoStep?()
        }
        redoStack.removeAll()
        lastEditDate = now
        trimHistoryToByteLimit()
    }

    // Blobs are shared between snapshots, so dropping one step can free
    // nothing: drop and re-measure until it fits. The newest undo step always
    // survives whatever it costs — the last action must stay undoable — so the
    // history can sit one oversized blob above the limit until the next edit.
    private func trimHistoryToByteLimit() {
        while historyAudioBytes > Self.historyByteLimit {
            if undoStack.count > 1 {
                undoStack.removeFirst()
            } else if !redoStack.isEmpty {
                redoStack.removeFirst() // furthest future first
            } else {
                return
            }
        }
    }

    // MARK: - Hosted bridge

    // Adopts the whole preset AU-side (updates fullState source, reloads
    // slots whose sampleID changed, pushes the engine config buffer).
    @ObservationIgnored var hostedAdoptPreset: ((SamplePreset) -> Void)?
    // Updates the engine's session theme id without touching the DSP kernel.
    @ObservationIgnored var hostedSetSessionThemeId: ((String?) -> Void)?
    @ObservationIgnored var hostedBeginSlotPreview: ((Int, Int) -> Void)?
    @ObservationIgnored var hostedEndSlotPreview: ((Int, Int) -> Void)?
    @ObservationIgnored private var activeSlotPreviewNotes: [Int: Int] = [:]

    // Runtime REC bridge (main thread UI -> AU render wiring).
    @ObservationIgnored var hostedSetInputCaptureConfig: ((Int, Int, Int) -> Void)?
    @ObservationIgnored var hostedSetCaptureSyncQuantum: ((Int) -> Void)?
    @ObservationIgnored var hostedBeginSlotCapture: ((Int) -> Void)?
    @ObservationIgnored var hostedEndSlotCapture: ((Int) -> Void)?

    // Raw file audition (LOAD dialog): plays the slot's sample data as-is,
    // bypassing the slot's synth settings. Start replaces any current one.
    @ObservationIgnored var hostedBeginAudition: ((Int) -> Void)?
    /// OXO DRUMS: the browser's load-free preview — a WAV blob played through
    /// the engine's audition path from its PREVIEW sample (no pad touched).
    @ObservationIgnored var hostedPreviewSampleData: ((Data) -> Void)?
    @ObservationIgnored var hostedEndAudition: (() -> Void)?
    /// OXO DRUMS: renames the SELECTED pad (the sample rename's "Rename pad
    /// too"); nil = no checkbox.
    @ObservationIgnored var hostedRenameSelectedPad: ((String) -> Void)?
    // Waveform dialog audition: same non-synth path, but bounded by START/END
    // and scaled by sample gain.
    @ObservationIgnored var hostedBeginWaveformAudition: ((Int, Int, Int, Int) -> Void)?
    @ObservationIgnored var hostedEndWaveformAudition: (() -> Void)?
    /// Audio editor Play: (slot, start, end) frames through the same raw
    /// path, looping while the editor's Loop is ON; stopped by
    /// `hostedEndWaveformAudition`.
    @ObservationIgnored var hostedBeginEditorPreview: ((Int, Int, Int) -> Void)?
    /// Audio editor MIDI capture: host notes play the audition over
    /// [start, end) frames, transposed from ROOT, instead of the sampler.
    /// end <= start = off; loop = repeats while held. Re-stated by
    /// `pollEditorMidiCapture`.
    @ObservationIgnored var hostedSetEditorMidiCaptureRange: ((Int, Int, Bool) -> Void)?
    /// EQ analyzer: the newest `count` mono frames of the output before (0)
    /// / after (1) the EQ into `dest`, returns the frames written; arms the
    /// engine tap. Polled by `pollEqAnalyzer` while the dialog shows it.
    @ObservationIgnored var hostedReadAnalyzer: ((Int, UnsafeMutablePointer<Float>, Int) -> Int)?
    @ObservationIgnored var hostedHostSampleRate: (() -> Double)?
    /// EQ LFO: band 3's current frequency offset in octaves (0 = off), so
    /// the dialog's curve moves with the sound. Polled with the analyzer.
    @ObservationIgnored var hostedEqLfoOctaves: (() -> Double)?
    /// MONITOR: output level of BOTH auditions, applied live by the engine so
    /// dragging the bar while a preview plays is audible immediately.
    @ObservationIgnored var hostedSetAuditionMonitorLevel: ((Int) -> Void)?
    /// BYPASS INDIVIDUAL OUTPUTS: runtime routing override, its own hook (and
    /// its own engine-side atomic) precisely because it must not travel with
    /// the document like a config push does.
    @ObservationIgnored var hostedSetBypassIndividualOutputs: ((Bool) -> Void)?
    /// Pitch bend is controller state, not document state: a LOADED preset must
    /// not inherit the wheel position the session happened to be in.
    @ObservationIgnored var hostedResetPitchBend: (() -> Void)?
    /// Window ZOOM presets (click menu on the OXO logo, macOS VST3/AUv2
    /// only — nil everywhere else): resize the host window to the given content
    /// width; the height is re-derived holder-side as the exact content fit.
    @ObservationIgnored var hostedRequestEditorZoom: ((Double) -> Void)?
    // LOAD dialog bridge (SampleLibrary lives AU-side; nil in the standalone
    // UI-debug app unless ContentView installs fakes).
    @ObservationIgnored var hostedListBookmarkedFolders: (() -> [LoadDialogFolder])?
    @ObservationIgnored var hostedListFolderFiles: ((String, [String]) -> [LoadDialogFileEntry]?)?
    @ObservationIgnored var hostedDeleteLoadDialogFile: ((String, String) -> Bool)?
    /// What a Recordings purge would delete / did delete (count, bytes).
    @ObservationIgnored var hostedRecordingsPurgePreview: (() -> (count: Int, bytes: Int64))?
    @ObservationIgnored var hostedPurgeRecordings: (() -> (count: Int, bytes: Int64))?
    @ObservationIgnored var hostedAddBookmarkedFolder: ((URL) -> LoadDialogFolder?)?
    @ObservationIgnored var hostedRemoveBookmarkedFolder: ((String) -> Void)?
    /// OXO DRUMS: the favourites' new order (bookmark ids), persisted.
    @ObservationIgnored var hostedReorderBookmarkedFolders: (([String]) -> Void)?
    /// (folderID, relativePath, channel) -> (embedded sample data, frame count).
    /// Converts external files in place and publishes nothing itself: the
    /// slot update + syncEngine round-trip loads the sample into the kernel.
    @ObservationIgnored var hostedImportSample: ((String, String) -> (sampleData: Data, frameCount: Int, truncated: Bool)?)?
    /// Drag & drop on the waveform (desktop): registers the dropped file's
    /// parent folder as a process-local place and returns its folder ID, so
    /// the drop goes through `hostedImportSample` like a LOAD dialog pick and
    /// the slot's "<" / ">" browse the file's neighbours. nil = no drop support.
    @ObservationIgnored var hostedRegisterDroppedFolder: ((URL) -> String?)?
    /// OXO DRUMS: the file URL behind a LOAD-dialog entry (folder id, relative
    /// path), for the Browser's drag onto a pad; nil = not a plain file (a
    /// folder that is gone).
    @ObservationIgnored var hostedLoadDialogFileURL: ((String, String) -> URL?)?
    /// OXO DRUMS: a Browser audio load (click / double-click / Return) takes
    /// the pad-drop path: the file lands in the selected pad, which is named
    /// after it, one undo step. nil = the panel's own load.
    @ObservationIgnored var hostedLoadBrowserSampleFile: ((URL) -> Void)?
    /// OXO DRUMS: the wave strip's "<" / ">" over the folder of the FILE
    /// behind the sample (`samplePath`, delta): the neighbour loads like a
    /// Browser load. false = that folder could not be listed or does not
    /// hold the file (the folder-ID browse below is tried).
    @ObservationIgnored var hostedLoadAdjacentSampleFile: ((String, Int) -> Bool)?
    /// OXO DRUMS: the directory URL of a Browser place (folder id, path
    /// components; [] = the root), for "Show in Finder".
    @ObservationIgnored var hostedLoadDialogDirectoryURL: ((String, [String]) -> URL?)?
    /// ROUND-ROBIN layers of the selected slot (OXO DRUMS, engine-owned: the
    /// bridge fills the names / visible index from the document summary).
    /// The wave strip's info line shows a `n/N` layer menu and `-` while
    /// there are several; `+` is the standalone's (hidden by
    /// `SimpleFeatures.showsSampleLayerAddButton`). The hooks: show layer i
    /// (+ make it the next to play), remove the visible one, add files.
    var sampleLayerNames: [String] = []
    var visibleSampleLayer = 0
    @ObservationIgnored var hostedSelectSampleLayer: ((Int) -> Void)?
    @ObservationIgnored var hostedRemoveSampleLayer: (() -> Void)?
    @ObservationIgnored var hostedAddSampleLayer: (() -> Void)?
    /// Pushes the global MIDI-learn table (flat CC-per-element buffer) to the
    /// engine. nil in the standalone UI-debug app.
    @ObservationIgnored var hostedApplyMIDIMappings: (([Int32]) -> Void)?

    // MARK: - Entitlement (free vs Full version)

    // Plugin-global IAP tier (app-group defaults, NOT preset state): the
    // standalone app writes it after purchase/restore, every plugin instance
    // re-reads it when its view (re)appears. Free tier = slot 1 only, gated
    // in the UI (UnlockOverlay); the engine is not restricted. iPad only:
    // the desktop plug-ins (VST3 / AUv2) are always the Full version.
    private(set) var entitlementTier = SampleStore.persistedEntitlementTier()

    var isProUnlocked: Bool { entitlementTier.isProUnlocked }
    var maxSlotCountAllowed: Int { entitlementTier.maxSlotCount }

    private static let entitlementTierDefaultsKey = "oxo.entitlementTier"

    /// Plugin-global preferences shared by the app and every AU instance
    /// (entitlement tier, first-run tips): survives updates, dies with the app.
    private static var appGroupDefaults: UserDefaults {
        OxoStorage.sharedDefaults
    }

    /// Desktop (VST3 / AUv2): always Full. iPad: nothing persisted yet = free
    /// in production. DEBUG builds start Pro
    /// instead: a run from Xcode wipes the app-group container, and re-clicking
    /// "Force Pro" before every test session is pure friction ("Force Free"
    /// still writes .free explicitly and sticks for the session). A live IAP
    /// sandbox test (-OxoIAPLiveTest) takes the production fallback: the Pro
    /// default is one of the shortcuts under test.
    static func persistedEntitlementTier() -> EntitlementTier {
#if OXO_VST3
        return .pro
#else
#if DEBUG
        let fallback = oxoIAPLiveTestEnabled ? EntitlementTier.free : EntitlementTier.pro
#else
        let fallback = EntitlementTier.free
#endif
        let raw = appGroupDefaults.string(forKey: entitlementTierDefaultsKey)
        return EntitlementTier(rawValue: raw ?? "") ?? fallback
#endif
    }

    static func persistEntitlementTier(_ tier: EntitlementTier) {
        appGroupDefaults.set(tier.rawValue, forKey: entitlementTierDefaultsKey)
    }

#if DEBUG
    /// DEBUG standalone-app launches call this so every debug session starts
    /// Pro: the tier persists in the app-group defaults, so a single "Force
    /// Free" click would otherwise shadow the Pro fallback forever. Clearing
    /// the key (not writing .pro) keeps the fallback logic authoritative.
    static func debugClearPersistedEntitlementTier() {
        appGroupDefaults.removeObject(forKey: entitlementTierDefaultsKey)
    }
#endif

    func refreshEntitlementTierFromPersistence() {
        let persisted = Self.persistedEntitlementTier()
        guard entitlementTier != persisted else { return }
        entitlementTier = persisted
        if selectedSlotIndex >= maxSlotCountAllowed {
            selectSlot(0)
        }
    }

    func requestUnlockRestorePrompt() {
        dialog = DialogRequest(
            kind: .alert,
            title: "Unlock Full version",
            message: "The free version edits the sampler on pad 1 of track 1 only. Open the Oxo Drums standalone app to unlock the Full version or restore your purchase.")
    }

    // MARK: - Settings dialog + knob theme (user preference, all instances)

    /// The theme JSON lives in a FILE (it can carry an image of a few MB):
    /// `<container>/PresetStorage/theme.json`. Missing or unreadable = the
    /// default preset. `knob_theme_json_v1` in sharedDefaults is the
    /// pre-image location, migrated once into the file.
    private static let knobThemeFileName = "theme.json"
    private static let knobThemeFolderName = "PresetStorage"
    private static let legacyKnobThemeDefaultsKey = "knob_theme_json_v1"
    static let maxThemeFileBytes = 20 * 1024 * 1024

    /// The theme in use and its image decoded once. Each instance owns its own
    /// theme (stored in host session state, never in preset files). `theme.json`
    /// is only the starting theme for NEW instances; picking a theme in another
    /// instance never overwrites this one.
    private struct ActiveTheme {
        var theme: OxoKnobTheme
        var image: CGImage?
    }
    private var activeTheme: ActiveTheme = SampleStore.loadActiveTheme()

    /// The active theme; painted by every themed control. Persisted as its
    /// full JSON (not the preset name) so a loaded custom theme survives.
    var knobTheme: OxoKnobTheme { activeTheme.theme }
    /// `knobTheme.backgroundImage` decoded.
    var knobBackgroundImage: CGImage? { activeTheme.image }
    /// Preset name the active theme paints like, nil = Custom.
    var knobThemePresetName: String? { OxoThemeLibrary.presetName(matching: knobTheme) }
    /// The USER theme on screen (Settings → Delete), nil = factory / custom.
    var deletableKnobTheme: OxoKnobTheme? {
        let preset = OxoThemeLibrary.preset(matching: knobTheme)
        return preset?.isUserTheme == true ? preset : nil
    }

    private(set) var isSettingsDialogPresented = false
    /// Last "Add..." / "Delete" failure, shown under the theme row.
    private(set) var settingsThemeErrorText: String?
    /// Theme file picker (Settings row): native picker -> parse -> apply.
    var isThemeFilePickerPresented = false

    func openSettingsDialog() {
        settingsThemeErrorText = nil
        isSettingsDialogPresented = true
    }

    func closeSettingsDialog() {
        isSettingsDialogPresented = false
    }

    func applyKnobThemePreset(_ theme: OxoKnobTheme) {
        setKnobTheme(theme)
    }

    func requestLoadThemeFile() {
        settingsThemeErrorText = nil
        isThemeFilePickerPresented = true
    }

    /// Settings → Add...: reads a theme file saved by the theme editor
    /// (lenient: unknown keys ignored, bad values defaulted), stores it in
    /// the user Themes folder as `<name>.json` and applies it. A failure
    /// shows inline and leaves the theme alone.
    func handleThemeFilePickerResult(_ result: Result<[URL], Error>) {
        isThemeFilePickerPresented = false
        switch result {
        case .success(let urls):
            guard let url = urls.first else { return }
            do {
                let read = try Self.readThemeFile(url)
                let theme = try OxoThemeLibrary.addUserTheme(text: read.text, theme: read.theme, sourceURL: url)
                setKnobTheme(theme)
                settingsThemeErrorText = nil
                showLastChangedControl(name: "THEME", value: theme.name ?? "")
            } catch {
                settingsThemeErrorText = error.localizedDescription
            }
        case .failure(let error):
            if isUserCancelled(error) { return }
            settingsThemeErrorText = error.localizedDescription
        }
    }

    /// Settings → Delete: asks, then removes the user theme on screen and
    /// falls back to the default theme. Factory themes are not deletable
    /// (`deletableKnobTheme` is nil, the button is disabled).
    func requestDeleteKnobTheme() {
        guard let theme = deletableKnobTheme else { return }
        settingsThemeErrorText = nil
        dialog = DialogRequest(
            kind: .confirm,
            title: "Delete theme \"\(theme.name ?? "")\"?",
            confirmLabel: "Delete",
            onConfirm: { [weak self] _ in
                guard let self else { return }
                do {
                    try OxoThemeLibrary.deleteUserTheme(theme)
                    setKnobTheme(OxoThemeLibrary.defaultTheme)
                } catch {
                    settingsThemeErrorText = error.localizedDescription
                }
            })
    }

    enum ThemeFileError: LocalizedError {
        case unreadable
        case tooLarge(bytes: Int)
        case notATheme

        var errorDescription: String? {
            switch self {
            case .unreadable: return "The selected file could not be read."
            case .tooLarge(let bytes): return "File is \(bytes / (1024 * 1024)) MB; the limit is \(SampleStore.maxThemeFileBytes / (1024 * 1024)) MB."
            case .notATheme: return "This file is not a valid Oxo theme."
            }
        }
    }

    private static func readThemeFile(_ source: URL) throws -> (text: String, theme: OxoKnobTheme) {
        let secured = source.startAccessingSecurityScopedResource()
        defer { if secured { source.stopAccessingSecurityScopedResource() } }
        guard let bytes = (try? source.resourceValues(forKeys: [.fileSizeKey]))?.fileSize else { throw ThemeFileError.unreadable }
        guard bytes <= maxThemeFileBytes else { throw ThemeFileError.tooLarge(bytes: bytes) }
        guard let text = try? String(contentsOf: source, encoding: .utf8) else { throw ThemeFileError.unreadable }
        // Lenient per key, but a JSON object with NO theme key at all (a
        // preset, some random file) is not a theme: applying it would just
        // paint the built-in default.
        let parsed = try OxoKnobTheme.parse(text)
        guard parsed.recognizedKeyCount > 0 else { throw ThemeFileError.notATheme }
        return (text, parsed.theme)
    }

    private func setKnobTheme(_ theme: OxoKnobTheme) {
        Self.writeThemeFile(theme.exportJSON())
        applyKnobTheme(theme)
    }

    /// Host session restore (or initial attach): a known library id puts that
    /// theme on THIS instance only (without touching `theme.json`). nil or an
    /// unknown id leaves the current theme and records its id on the engine so
    /// the next host save remembers it.
    func applySessionThemeId(_ themeId: String?) {
        applySessionTheme(themeId)
        preset.themeId = knobThemeId
        hostedSetSessionThemeId?(preset.themeId)
    }

    /// Host session restore: a known `theme_id` (factory first, then user
    /// themes) puts that library theme on THIS instance only (the default
    /// file is untouched). nil or an unknown id (a user theme from another
    /// machine) leaves the theme as it is.
    private func applySessionTheme(_ themeId: String?) {
        guard let themeId, let theme = OxoThemeLibrary.preset(withId: themeId) else { return }
        if !theme.paintsLike(activeTheme.theme) || activeTheme.theme.id != theme.id {
            applyKnobTheme(theme)
        }
    }

    /// Library id of the theme on screen, nil = custom. What the host state
    /// carries as the session theme id.
    private var knobThemeId: String? { OxoThemeLibrary.preset(matching: knobTheme)?.id }

    /// Re-decodes the image only when it changed. Keeps the session copy of
    /// the theme id current on the engine.
    private func applyKnobTheme(_ theme: OxoKnobTheme) {
        let image = theme.backgroundImage == activeTheme.theme.backgroundImage
            ? activeTheme.image : OxoBackgroundImage.decode(theme.backgroundImage)
        activeTheme = ActiveTheme(theme: theme, image: image)
        let id = knobThemeId
        if preset.themeId != id {
            preset.themeId = id
            hostedSetSessionThemeId?(id)
        }
    }

    private static func loadActiveTheme() -> ActiveTheme {
        let theme = storedKnobTheme()
        return ActiveTheme(theme: theme,
                           image: OxoBackgroundImage.decode(theme.backgroundImage))
    }

    // MARK: Theme file

    private static func themeFileURL() -> URL? {
        OxoStorage.containerURL?
            .appendingPathComponent(knobThemeFolderName, isDirectory: true)
            .appendingPathComponent(knobThemeFileName)
    }

    /// The stored JSON through the same lenient parser; unreadable or absent =
    /// the default preset. Migrates the pre-image sharedDefaults copy once.
    private static func storedKnobTheme() -> OxoKnobTheme {
        let fallback = OxoThemeLibrary.defaultTheme
        if let url = themeFileURL(), let json = try? String(contentsOf: url, encoding: .utf8) {
            return (try? OxoKnobTheme.parse(json, fallback: fallback))?.theme ?? fallback
        }
        if let json = OxoStorage.sharedDefaults.string(forKey: legacyKnobThemeDefaultsKey) {
            OxoStorage.sharedDefaults.removeObject(forKey: legacyKnobThemeDefaultsKey)
            if let theme = (try? OxoKnobTheme.parse(json, fallback: fallback))?.theme {
                writeThemeFile(theme.exportJSON())
                return theme
            }
        }
        return fallback
    }

    /// Atomic write (no-op when no container is available).
    private static func writeThemeFile(_ json: String) {
        guard let url = themeFileURL() else { return }
        do {
            try FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
            try json.data(using: .utf8)?.write(to: url, options: .atomic)
        } catch {
            NSLog("[SampleStore] theme.json not written: %@", error.localizedDescription)
        }
    }

    // MARK: - First-run tips

    // The tips panel explains what the embedded-audio design implies, so it has
    // to be seen ONCE, not on every editor open: "OK" silences it for the rest
    // of the host process (static, shared by every instance in that process),
    // "Don't show again" writes the app-group flag and is final, across
    // instances and future updates. Reachable again from the About dialog.
    private static let tipsDismissedDefaultsKey = "oxo.tipsDismissed"
    private static var tipsShownThisProcess = false

    /// Called by the AUVC once the store is wired up (startup preset included).
    func presentTipsIfNeeded() {
        guard !Self.appGroupDefaults.bool(forKey: Self.tipsDismissedDefaultsKey),
              !Self.tipsShownThisProcess else { return }
        Self.tipsShownThisProcess = true
        isTipsPresented = true
    }

    func presentTips() {
        isAboutPresented = false
        isTipsPresented = true
    }

    func dismissTips(forever: Bool) {
        if forever {
            Self.appGroupDefaults.set(true, forKey: Self.tipsDismissedDefaultsKey)
        }
        isTipsPresented = false
    }

    // MARK: - MIDI learn

    // Plugin-global CC table (app-group defaults, NOT preset state).
    private(set) var midiMappings = MIDIMappings.load()
    private(set) var isMIDILearnActive = false
    private(set) var midiLearnSelection: MIDILearnElement?

    func toggleMIDILearn() {
        if isMIDILearnActive {
            exitMIDILearn()
        } else {
            cancelCopyMode()
            isMIDILearnActive = true
            midiLearnSelection = nil
        }
    }

    /// Also called when the plugin UI disappears: learn mode never survives
    /// the editor.
    func exitMIDILearn() {
        isMIDILearnActive = false
        midiLearnSelection = nil
    }

    func midiLearnSelect(_ element: MIDILearnElement) {
        guard isMIDILearnActive else { return }
        midiLearnSelection = element
    }

    func midiLearnUnlearn(_ element: MIDILearnElement) {
        guard isMIDILearnActive else { return }
        guard midiMappings.cc(for: element) != 0 else { return }
        midiMappings.unlearn(element: element)
        midiMappings.save()
        pushMIDIMappingsToEngine()
        showLastChangedControl(name: "MIDI LEARN", value: "\(element.displayName) CLEARED")
    }

    /// A CC arrived at the engine (any channel): assign it to the selected
    /// element while learn mode is on. Re-learning replaces the previous CC.
    func applyIncomingCCSeen(cc: Int, channel: Int) {
        _ = channel
        guard isMIDILearnActive, let element = midiLearnSelection else { return }
        guard (1...127).contains(cc), midiMappings.cc(for: element) != cc else { return }
        midiMappings.learn(element: element, cc: cc)
        midiMappings.save()
        pushMIDIMappingsToEngine()
        showLastChangedControl(name: "MIDI LEARN", value: "\(element.displayName) = CC \(cc)")
    }

    /// A mapped CC moved a value engine-side: mirror it into the model. No
    /// undo snapshot (live performance gesture), NO syncEngine (the engine
    /// already has the value; the AU mirrored its fullState source) and NO
    /// readout — a CC sweep would hog the last-changed strip, the moving
    /// control is the feedback.
    func applyMappedCCChange(slotIndex: Int, element: MIDILearnElement, value: Int) {
        guard (0..<SamplePreset.slotCount).contains(slotIndex) else { return }
        if element == .record {
            // The kernel already started / stopped the capture on the CC;
            // mirror it so the Rec button lights and the finished take lands
            // through the normal path (activeSlotCaptureIndexes).
            let recording = value != 0
            guard slotRecordActivity[slotIndex] != recording else { return }
            slotRecordActivity[slotIndex] = recording
            if recording {
                activeSlotCaptureIndexes.insert(slotIndex)
                midiStartedCaptureIndexes.insert(slotIndex)
            } else {
                activeSlotCaptureIndexes.remove(slotIndex)
            }
            return
        }
        if element.isDerived {
            // POSITION / TRIM START / TRIM END: only a change of the trim
            // FRAMES is a change (the CC's permille rarely equals the trim's
            // own readback exactly).
            var slot = preset.slot
            guard element.applyDerived(value, to: &slot) else { return }
            preset.slot = slot
            return
        }
        guard element.value(in: preset.slot) != value else { return }
        element.apply(value, to: &preset.slot)
    }

    func pushMIDIMappingsToEngine() {
        hostedApplyMIDIMappings?(midiMappings.engineBuffer)
    }

    // MARK: - Voice tuning

    /// Per-voice analog trims (`VoiceTuningSettings`): a per-user table, app-group
    /// defaults like the MIDI map, NOT preset state, not undoable. Every edit
    /// is saved and pushed; the engine applies it to the next note-ons.
    private(set) var voiceTuning = VoiceTuningSettings.load()
    private(set) var isVoiceTuningPresented = false
    @ObservationIgnored var hostedApplyVoiceTuning: (([Int32]) -> Void)?

    func openVoiceTuning() {
        isVoiceTuningPresented = true
    }

    func closeVoiceTuning() {
        isVoiceTuningPresented = false
    }

    func setVoiceTuning(_ settings: VoiceTuningSettings) {
        guard settings != voiceTuning else { return }
        voiceTuning = settings
        settings.save()
        pushVoiceTuningToEngine()
    }

    func editVoiceTuning(_ edit: (inout VoiceTuningSettings) -> Void) {
        var settings = voiceTuning
        edit(&settings)
        setVoiceTuning(settings)
    }

    func pushVoiceTuningToEngine() {
        hostedApplyVoiceTuning?(voiceTuning.engineBuffer)
    }

    // MARK: - Selection

    var selectedSlot: SampleSlot {
        preset.slot
    }

    var canCopySelectedSlot: Bool {
        !selectedSlot.isEmpty
    }

    func setMasterOutputDb(_ value: Int) {
        let next = value.clamped(to: SamplePreset.masterOutputDbRange)
        guard preset.masterOutputDb != next else { return }
        recordUndoSnapshot()
        preset.masterOutputDb = next
        syncEngine()
    }

    func showLastChangedControl(name: String, value: String) {
        lastChangedControlInfo = LastChangedControlInfo(name: name, value: value)
        lastChangedControlToken &+= 1
        let token = lastChangedControlToken
        DispatchQueue.main.asyncAfter(deadline: .now() + Self.lastChangedControlFadeDelay) { [weak self] in
            guard let self else { return }
            guard self.lastChangedControlToken == token else { return }
            self.lastChangedControlInfo = nil
        }
    }

    func pushHostedInputConfig() {
        hostedSetInputCaptureConfig?(recInputMode.rawValue, recInputGain, recMonitorLevel)
        hostedSetCaptureSyncQuantum?(kRecSyncQuantumQuarterBars)
    }

    // Convenience toggle (a user preference, not preset state, not undoable):
    // route all host MIDI-IN to the selected engine's channel.
    func setMIDIInCaptureEnabled(_ enabled: Bool) {
        guard midiInCaptureEnabled != enabled else { return }
        midiInCaptureEnabled = enabled
        Self.appGroupDefaults.set(enabled, forKey: Self.midiInCaptureDefaultsKey)
        showLastChangedControl(name: "MIDI to selected track :", value: enabled ? "ON" : "OFF")
    }

    func toggleMIDIInCaptureEnabled() {
        setMIDIInCaptureEnabled(!midiInCaptureEnabled)
    }

    func setRecInputEnabled(_ enabled: Bool) {
        setRecInputMode(enabled ? .on : .off)
    }

    // INPUT OFF -> INPUT ON -> INPUT SYNC -> RESAMPLE -> RESAMPLE SYNC ->
    // (INPUT CHROME when enabled in Settings, desktop) -> OFF.
    func cycleRecInputMode() {
        switch recInputMode {
        case .off: setRecInputMode(.on)
        case .on: setRecInputMode(.sync)
        case .sync: setRecInputMode(.self)
        case .self: setRecInputMode(.selfSync)
        case .selfSync:
            // Another instance may have flipped the preference meanwhile.
            reloadChromeInputPreference()
            setRecInputMode(chromeInputAvailable ? .chrome : .off)
        case .chrome: setRecInputMode(.off)
        }
    }

    func applyChromeInputStatus(_ status: Int) {
        if chromeInputStatus != status { chromeInputStatus = status }
        // 5 = another instance turned the preference OFF: follow it.
        if status == 5 { reloadChromeInputPreference() }
    }

    func reloadChromeInputPreference() {
        let stored = Self.chromeInputPreference
        if chromeInputEnabled != stored { chromeInputEnabled = stored }
    }

    /// The preference went OFF while INPUT CHROME was on: back to INPUT OFF
    /// (`setRecInputMode` cannot, the getter already reads OFF).
    private func dropChromeInputMode() {
        guard preset.recInputMode == RecInputMode.chrome.rawValue else { return }
        preset.recInputMode = RecInputMode.off.rawValue
        endAllSlotCaptures()
        recInputMeterDb = -96
        syncEngine()
        pushHostedInputConfig()
    }

    // The three setters mutate the preset (so the host fullState carries the
    // values) but deliberately record NO undo snapshot: these are session
    // state, and undo moving live input or MONITOR would be as surprising as
    // a preset doing it. syncEngine keeps the AU-side fullState source fresh.
    func setRecInputMode(_ mode: RecInputMode) {
        guard recInputMode != mode else { return }
        preset.recInputMode = mode.rawValue
        if mode == .off {
            endAllSlotCaptures()
            recInputMeterDb = -96
        }
        syncEngine()
        pushHostedInputConfig()
    }

    func setRecInputGain(_ value: Int) {
        let next = value.clamped(to: 0...100)
        guard recInputGain != next else { return }
        preset.recInputGain = next
        syncEngine()
        pushHostedInputConfig()
    }

    func setRecMonitorLevel(_ value: Int) {
        let next = value.clamped(to: 0...100)
        guard recMonitorLevel != next else { return }
        preset.recMonitorLevel = next
        syncEngine()
        pushHostedInputConfig()
    }

    func beginSlotCapture(_ index: Int) {
        guard (0..<SamplePreset.slotCount).contains(index) else { return }
        guard recInputMode.isEnabled else { return }
        if slotRecordActivity[index] { return }
        cancelCopyMode()
        selectedSlotIndex = index
        slotRecordActivity[index] = true
        activeSlotCaptureIndexes.insert(index)
        midiStartedCaptureIndexes.remove(index)
        hostedBeginSlotCapture?(index)
    }

    /// INPUT SYNC Rec click (Ableton style): first click arms the start,
    /// the next one arms the end (or cancels a start still waiting). The
    /// KERNEL's state decides which: it may have refused a start (host
    /// stopped), in which case that click's bookkeeping is dropped here.
    func toggleSyncSlotCapture(_ index: Int) {
        guard (0..<SamplePreset.slotCount).contains(index) else { return }
        if captureSyncState != .idle {
            endSlotCapture(index)
        } else {
            slotRecordActivity[index] = false
            activeSlotCaptureIndexes.remove(index)
            beginSlotCapture(index)
        }
    }

    func endSlotCapture(_ index: Int) {
        guard (0..<SamplePreset.slotCount).contains(index) else { return }
        let wasActive = activeSlotCaptureIndexes.remove(index) != nil
        if slotRecordActivity[index] {
            slotRecordActivity[index] = false
        }
        guard wasActive else { return }
        hostedEndSlotCapture?(index)
    }

    func applyInputMeterDb(_ db: Float) {
        let next = recInputMode.isEnabled ? min(max(db, -96), 12) : -96
        if recInputMeterDb != next {
            recInputMeterDb = next
        }
        let now = Date.timeIntervalSinceReferenceDate
        var peak = recInputMeterPeakDb
        if next >= peak {
            peak = next
            recInputMeterPeakTime = now
        } else if now - recInputMeterPeakTime > Self.kMeterPeakHoldSeconds {
            peak = next
        }
        if recInputMeterPeakDb != peak {
            recInputMeterPeakDb = peak
        }
    }

    func applyCaptureSyncState(_ rawState: Int, phase: Float, barPhase: Float = -1) {
        let state = CaptureSyncState(rawValue: rawState) ?? .idle
        let nextPhase = state == .idle ? 0 : min(max(phase, 0), 1)
        let nextBarPhase: Float = barPhase < 0 ? -1 : min(barPhase, 1)
        // The kernel ended (or cancelled) a take by itself — grid step reached,
        // transport stopped: drop the UI's "capture in flight" bookkeeping so
        // the next Rec click starts a new one. A finished take clears it too,
        // this covers the empty / cancelled ones. Transition only: the tick
        // between a click and the kernel arming still reads idle.
        if captureSyncState != .idle && state == .idle {
            for index in activeSlotCaptureIndexes {
                slotRecordActivity[index] = false
            }
            activeSlotCaptureIndexes.removeAll()
        }
        if captureSyncState != state { captureSyncState = state }
        if captureSyncPhase != nextPhase { captureSyncPhase = nextPhase }
        if captureBarPhase != nextBarPhase { captureBarPhase = nextBarPhase }
    }

    /// `audition` = the raw audition's read position (-1 = silent): drawn
    /// only while the audio editor is up (its MIDI capture plays through
    /// the audition path); the strip estimates its own audition head.
    func applyVoicePlayheads(_ positions: [Float], audition: Float = -1) {
        var next = positions.filter { $0 >= 0 }
        if isAudioEditorPresented, audition >= 0 { next.append(audition) }
        if voicePlayheads != next {
            voicePlayheads = next
        }
        trackAudioEditorPreview(audition: audition)
    }

    /// `samplePath` (OXO DRUMS) = the take's file in the Recordings folder:
    /// the document references it (the panel hands it back to the engine
    /// through the slot's `sample_path`).
    func applyHostedRecordedSample(slotIndex: Int, sampleData: Data, sampleID: String, sourceFileName: String, frameCount: Int,
                                   hitCeiling: Bool = false, samplePath: String = "") {
        guard (0..<SamplePreset.slotCount).contains(slotIndex) else { return }
        activeSlotCaptureIndexes.remove(slotIndex)
        slotRecordActivity[slotIndex] = false
        let startedByMIDI = midiStartedCaptureIndexes.remove(slotIndex) != nil
        // Recording completion is a discrete user action: keep it as its own
        // undo step instead of coalescing into a nearby knob drag/edit. A
        // take punched in over MIDI is session material, not an edit: no step.
        if !startedByMIDI {
            lastEditDate = .distantPast
            recordUndoSnapshot()
        }

        // Same rule as Load (see SampleSlot.replaceAudio): relative settings
        // carry over to the new take, offsets and GAIN reset.
        preset.slot.replaceAudio(
            sampleData,
            sampleID: sampleID,
            frameCount: frameCount,
            sourceFolderID: Self.recordingsFolderID,
            sourceFileName: sourceFileName,
            displayFileName: Self.normalizedDisplayFileName(sourceFileName),
            samplePath: samplePath)

        if hitCeiling {
            dialog = DialogRequest(
                kind: .alert,
                title: "Recording stopped",
                message: "Samples are limited to \(SamplePreset.maxSampleSeconds) seconds.")
        }
    }

    func selectedSlotDefaultValue(_ keyPath: KeyPath<SampleSlot, Int>) -> Int {
        if keyPath == \SampleSlot.channel {
            return SamplePreset.defaultChannel
        }
        if keyPath == \SampleSlot.key {
            return SamplePreset.defaultKey
        }
        return Self.initSlotTemplate[keyPath: keyPath]
    }

    func resetSelectedSlotValueToDefault(_ keyPath: WritableKeyPath<SampleSlot, Int>) {
        let defaultValue = selectedSlotDefaultValue(keyPath)
        guard preset.slot[keyPath: keyPath] != defaultValue else { return }
        editSelectedSlot { $0[keyPath: keyPath] = defaultValue }
    }

    func toggleCopyMode() {
        if isCopyArmed {
            cancelCopyMode()
            return
        }
        guard canCopySelectedSlot else { return }
        copySourceSlotIndex = selectedSlotIndex
    }

    func cancelCopyMode() {
        copySourceSlotIndex = nil
    }

    func selectSlot(_ index: Int) {
        guard (0..<SamplePreset.slotCount).contains(index) else { return }
        guard index < maxSlotCountAllowed else {
            requestUnlockRestorePrompt()
            return
        }
        cancelCopyMode()
        selectedSlotIndex = index
    }

    func beginSlotPreview(_ index: Int) {
        guard (0..<SamplePreset.slotCount).contains(index) else { return }
        guard !preset.slot.isEmpty else { return }
        if activeSlotPreviewNotes[index] != nil { return }

        cancelCopyMode()
        // C3 (60): the top-bar play button auditions the sample as a note,
        // transposed like any MIDI note (rootKey = original pitch).
        let note = 60
        activeSlotPreviewNotes[index] = note
        hostedBeginSlotPreview?(index, note)
        drumsDidBeginSlotPreview?(index, note, preset.slot.channel)
    }

    func endSlotPreview(_ index: Int) {
        guard (0..<SamplePreset.slotCount).contains(index) else { return }
        guard let note = activeSlotPreviewNotes.removeValue(forKey: index) else { return }
        hostedEndSlotPreview?(index, note)
    }

    func beginSlotMutePaint(_ index: Int) {
        guard (0..<SamplePreset.slotCount).contains(index) else { return }
        cancelCopyMode()
        let target = !preset.slot.mute
        slotMutePaintTarget = target
        slotMutePaintTouched.removeAll(keepingCapacity: true)
        recordUndoSnapshot()
        continueSlotMutePaint(index)
    }

    func continueSlotMutePaint(_ index: Int) {
        guard (0..<SamplePreset.slotCount).contains(index) else { return }
        guard let target = slotMutePaintTarget else { return }
        guard slotMutePaintTouched.insert(index).inserted else { return }
        guard preset.slot.mute != target else { return }
        preset.slot.mute = target
        syncEngine()
    }

    func endSlotMutePaint() {
        slotMutePaintTarget = nil
        slotMutePaintTouched.removeAll(keepingCapacity: true)
    }

    // No minimum on-time here: the kernel's sticky latch already keeps a note
    // shorter than a poll tick lit for one full frame, which is enough to see
    // and short enough that fast passages still read as separate notes.
    func applySlotMIDIActivityMask(_ mask: Int) {
        for index in 0..<SamplePreset.slotCount {
            let isActive = (mask >> index) & 1 == 1
            if slotMIDIActivity[index] != isActive {
                slotMIDIActivity[index] = isActive
            }
        }
    }

    /// Flat kernel snapshot (slot-major, `ControlTarget.slotTargetCount` per
    /// slot), pushed by the same 30 Hz poll as the activity mask. Diffed
    /// before writing: an untouched table must not invalidate the sampler view
    /// 30 times a second.
    func applySlotControlModulation(_ values: [Int]) {
        let width = ControlTarget.slotTargetCount
        guard values.count == SamplePreset.slotCount * width else { return }
        for slot in 0..<SamplePreset.slotCount {
            for targetIndex in 0..<width {
                // -100...100 offsets; POSITION carries a slice number (0...200).
                let next = min(max(values[slot * width + targetIndex], -100), 200)
                if slotControlModulation[slot][targetIndex] != next {
                    slotControlModulation[slot][targetIndex] = next
                }
            }
        }
    }

    /// Live modulation on the SELECTED slot for one target, for the orange
    /// indicators. 0 = no modulation (the indicator hides).
    func selectedSlotControlModulation(_ target: ControlTarget) -> Int {
        guard target != .off else { return 0 }
        let slotIndex = min(max(selectedSlotIndex, 0), SamplePreset.slotCount - 1)
        let index = target.engineCode - 1
        guard (0..<ControlTarget.slotTargetCount).contains(index) else { return 0 }
        return slotControlModulation[slotIndex][index]
    }

    /// The loop mode the engine is actually playing on the selected slot when
    /// a control lane targets LOOP MODE, or nil when it plays the preset one.
    /// Discrete target: the offset is modes, not percent (see
    /// `ModulatedSlotConfig` — 25 per mode, the same rounding).
    func selectedSlotModulatedLoopMode() -> SlotLoopMode? {
        let modulation = selectedSlotControlModulation(.loopMode)
        guard modulation != 0 else { return nil }
        let offset = (modulation > 0 ? (modulation + 12) : (modulation - 12)) / 25
        let modes = SlotLoopMode.allCases
        let base = Int(selectedSlot.loopMode.engineValue)
        let modulated = modes[min(max(base + offset, 0), modes.count - 1)]
        return modulated == selectedSlot.loopMode ? nil : modulated
    }

    private func endAllSlotPreviews() {
        if activeSlotPreviewNotes.isEmpty { return }
        let notesBySlot = activeSlotPreviewNotes
        activeSlotPreviewNotes.removeAll()
        for (slotIndex, note) in notesBySlot {
            hostedEndSlotPreview?(slotIndex, note)
        }
    }

    private func endAllSlotCaptures() {
        if activeSlotCaptureIndexes.isEmpty { return }
        let captureIndexes = activeSlotCaptureIndexes
        activeSlotCaptureIndexes.removeAll()
        for slotIndex in captureIndexes {
            if slotRecordActivity[slotIndex] {
                slotRecordActivity[slotIndex] = false
            }
            hostedEndSlotCapture?(slotIndex)
        }
    }

    private func resetSlotMIDIActivity() {
        for index in 0..<SamplePreset.slotCount {
            if slotMIDIActivity[index] {
                slotMIDIActivity[index] = false
            }
        }
    }

    /// The kernel drops its modulation on transport stop / document swap; the
    /// indicators must not keep showing the last ring until the next poll.
    private func resetSlotControlModulation() {
        for slot in 0..<SamplePreset.slotCount {
            for targetIndex in 0..<ControlTarget.slotTargetCount
            where slotControlModulation[slot][targetIndex] != 0 {
                slotControlModulation[slot][targetIndex] = 0
            }
        }
    }

    func applyCopyTargetOrSelectSlot(_ index: Int) {
        guard (0..<SamplePreset.slotCount).contains(index) else { return }

        if let sourceIndex = copySourceSlotIndex {
            copySourceSlotIndex = nil
            guard (0..<SamplePreset.slotCount).contains(sourceIndex) else {
                selectedSlotIndex = index
                return
            }

            if sourceIndex != index {
                recordUndoSnapshot()
                let targetChannel = preset.slot.channel
                let targetKey = preset.slot.key
                let targetMute = preset.slot.mute
                let targetSolo = preset.slot.solo
                preset.slot = preset.slot
                preset.slot.channel = targetChannel
                preset.slot.key = targetKey
                preset.slot.mute = targetMute
                preset.slot.solo = targetSolo
                syncEngine()
                // SAMPLE-ERA: the copy carries the voice's patterns with it.
                drumsCopySlotTrack?(sourceIndex, index)
            }

            selectedSlotIndex = index
            return
        }

        selectedSlotIndex = index
    }

    // MARK: - Slot clipboard (menu Copy/Paste preset = the PAD clipboard)

    /// OXO DRUMS: the panel's Copy / Paste Preset are the pad menu's Copy /
    /// Paste pad on the SELECTED pad (the system pasteboard, type
    /// `com.oxo.music.pad`, shared with Oxo Simple) — the pad document is the
    /// whole slot (every round-robin layer), not the panel's one-layer view.
    @ObservationIgnored var drumsCopySelectedPad: (() -> Void)?
    @ObservationIgnored var drumsPasteSelectedPad: (() -> Void)?
    @ObservationIgnored var drumsCanPastePad: (() -> Bool)?

    /// OXO DRUMS: multi-pad sampler editing (`drumsMultiPadCount > 1`).
    /// Knobs/trim apply relative deltas and toggles apply absolute values across
    /// every selected pad through the engine in ONE undo step.
    var drumsMultiPadCount: Int = 1
    var isMultiPadEditing: Bool { drumsMultiPadCount > 1 }
    @ObservationIgnored var drumsBeginMultiPadGesture: (() -> Void)?
    @ObservationIgnored var drumsEndMultiPadGesture: (() -> Void)?
    @ObservationIgnored var drumsApplyMultiPadParam: ((_ param: DrumsPadParam, _ mode: DrumsPadParamMode, _ value: Int) -> Void)?

    func beginMultiPadParamGesture() {
        cancelCopyMode()
        drumsBeginMultiPadGesture?()
    }

    func endMultiPadParamGesture() {
        drumsEndMultiPadGesture?()
    }

    func applyMultiPadParam(_ param: DrumsPadParam, mode: DrumsPadParamMode, value: Int) {
        drumsApplyMultiPadParam?(param, mode, value)
    }

    /// Silent scalar sync from a freshly decoded engine slot (after engine
    /// Undo/Redo of a multi-pad edit): preserves audio data and panel undo stack.
    func adoptScalarParamsFromEngineSlot(_ source: SampleSlot) {
        var s = preset.slot
        s.sampleStartSmpl = source.sampleStartSmpl
        s.sampleEndSmpl = source.sampleEndSmpl
        s.sampleSingleCycleSmpl = source.sampleSingleCycleSmpl
        s.sampleStartPm = source.sampleStartPm
        s.sampleEndPm = source.sampleEndPm
        s.sampleLoopPm = source.sampleLoopPm
        s.sampleStartOffsetSmpl = source.sampleStartOffsetSmpl
        s.sampleEndOffsetSmpl = source.sampleEndOffsetSmpl
        s.sampleLoopOffsetSmpl = source.sampleLoopOffsetSmpl
        s.sampleGainDb = source.sampleGainDb
        s.loopMode = source.loopMode
        s.loopCrossfadePerc = source.loopCrossfadePerc
        s.randomStartPerc = source.randomStartPerc
        s.octave = source.octave
        s.coarse = source.coarse
        s.fine = source.fine
        s.portamentoTime = source.portamentoTime
        s.analog = source.analog
        s.synthVoiceMode = source.synthVoiceMode
        s.lfoRate = source.lfoRate
        s.lfoDepth = source.lfoDepth
        s.lfoTarget = source.lfoTarget
        s.lfoPhaseMode = source.lfoPhaseMode
        s.filterBypass = source.filterBypass
        s.filterHpf = source.filterHpf
        s.filterGain = source.filterGain
        s.filterLpf = source.filterLpf
        s.filterLpfReso = source.filterLpfReso
        s.filterLpfSlopeDb = source.filterLpfSlopeDb
        s.filterBassComp = source.filterBassComp
        s.filterKeyToLpf = source.filterKeyToLpf
        s.filterVelToEnv = source.filterVelToEnv
        s.filterEnv = source.filterEnv
        s.filterEnvSource = source.filterEnvSource
        s.oneShot = source.oneShot
        s.envAttack = source.envAttack
        s.envDecay = source.envDecay
        s.envSustain = source.envSustain
        s.envRelease = source.envRelease
        s.env2Attack = source.env2Attack
        s.env2Decay = source.env2Decay
        s.env2Sustain = source.env2Sustain
        s.env2Release = source.env2Release
        s.eq.on = source.eq.on
        s.chorusMode = source.chorusMode
        s.outputSpread = source.outputSpread
        s.outputPan = source.outputPan
        s.outputSampleDelay = source.outputSampleDelay
        s.velToLevel = source.velToLevel
        s.outputLevel = source.outputLevel
        s.output = source.output
        if preset.slot != s { preset.slot = s }
    }

    func copySelectedSlotToClipboard() {
        cancelCopyMode()
        drumsCopySelectedPad?()
        showLastChangedControl(name: "PAD COPIED", value: "\(selectedSlotIndex + 1)")
    }

    func pasteClipboardIntoSelectedSlot() {
        cancelCopyMode()
        guard drumsCanPastePad?() ?? false else {
            dialog = DialogRequest(kind: .alert, title: "Paste preset",
                                   message: "The preset clipboard is empty.")
            return
        }
        drumsPasteSelectedPad?()
        showLastChangedControl(name: "PAD PASTED", value: "\(selectedSlotIndex + 1)")
    }

    // MARK: - Edits

    func editSelectedSlot(_ mutate: (inout SampleSlot) -> Void) {
        cancelCopyMode()
        recordUndoSnapshot()
        mutate(&preset.slot)
        syncEngine()
    }

    func toggleVoiceMode() {
        cancelCopyMode()
        recordUndoSnapshot()
        preset.mode = preset.mode == .multi ? .single : .multi
        syncEngine()
    }

    /// At least one slot is solo'd. The SOLO button only ever shows the
    /// SELECTED slot (unlike MUTE, which has its own row under the pads), so
    /// a solo on any other slot is invisible: the top bar raises a global S
    /// while this holds.
    var anySlotSoloed: Bool { preset.slot.solo }

    /// The global S button: drop every solo at once, in ONE undo step. Also
    /// what hides the button (as does un-soloing the slots one by one).
    func clearAllSolos() {
        guard anySlotSoloed else { return }
        cancelCopyMode()
        recordUndoSnapshot()
        preset.slot.solo = false
        syncEngine()
        showLastChangedControl(name: "SOLO", value: "ALL OFF")
    }

    func cycleSelectedLoopMode() {
        editSelectedSlot { slot in
            switch slot.loopMode {
            case .off: slot.loopMode = .forward
            case .forward: slot.loopMode = .alternate
            case .alternate: slot.loopMode = .off
            }
        }
    }

    // MARK: - Standard dialogs

    func requestClearSelectedSlot() {
        cancelCopyMode()
        isLoadDialogPresented = false
        isWaveformDialogPresented = false
        // One slot: name the sample, not "slot 1".
        let name = selectedSlot.cosmeticFileName
        dialog = DialogRequest(
            kind: .confirm,
            title: "Clear sample",
            message: name.isEmpty ? "Clear the sample ?" : "Clear \"\(name)\" ?",
            confirmLabel: "Clear") { [weak self] _ in
                self?.clearSelectedSlotToInitTemplate()
            }
    }

    /// CLEAR = the SAMPLE half of the slot back to the init template (audio,
    /// trim, play points, offsets, GAIN, single cycle, loop settings). The
    /// SYNTH knobs and routing stay; menu > Initialize resets the whole plugin.
    func clearSelectedSlotToInitTemplate() {
        recordUndoSnapshot()
        let template = Self.initSlotTemplate
        var slot = preset.slot
        slot.sampleData = template.sampleData
        slot.sampleID = template.sampleID
        slot.samplePath = template.samplePath
        slot.sampleLengthSmpl = template.sampleLengthSmpl
        slot.sourceFolderID = template.sourceFolderID
        slot.sourceFileName = template.sourceFileName
        slot.displayFileName = template.displayFileName
        slot.sampleStartSmpl = template.sampleStartSmpl
        slot.sampleEndSmpl = template.sampleEndSmpl
        slot.sampleStartPm = template.sampleStartPm
        slot.sampleEndPm = template.sampleEndPm
        slot.sampleLoopPm = template.sampleLoopPm
        slot.sampleStartOffsetSmpl = template.sampleStartOffsetSmpl
        slot.sampleEndOffsetSmpl = template.sampleEndOffsetSmpl
        slot.sampleLoopOffsetSmpl = template.sampleLoopOffsetSmpl
        slot.sampleGainDb = template.sampleGainDb
        slot.sampleSingleCycleSmpl = template.sampleSingleCycleSmpl
        slot.loopMode = template.loopMode
        slot.loopCrossfadePerc = template.loopCrossfadePerc
        slot.randomStartPerc = template.randomStartPerc
        preset.slot = slot
        syncEngine()
        // SAMPLE-ERA: clearing the voice clears its track's patterns too.
        drumsClearSlotTrack?(selectedSlotIndex)
    }

    // MARK: - Oxo Drums document (TRANSITIONAL seams, roadmap step 6b)

    // The plugin's document of record is the C++ DrumsCore PresetDoc owned by
    // the engine; this store only edits the SELECTED pad as a one-slot Simple
    // preset. Until the Drums store replaces it, these two seams route the
    // Presets dialog to the engine: a library file that IS a Drums document
    // (.oxd / .oxdtrack / .oxdkit / .oxdpad / .oxs) is loaded by the engine, which then
    // hands the selected pad back through the restore poll; a Save encodes
    // the whole Drums preset (with this store's live edits merged in).

    /// Loads Drums document bytes into the engine. nil = "not a Drums
    /// document, decode it here as a Simple preset". `fileURL` = the file
    /// the bytes came from (the document's `$PRESET` sample refs hang from
    /// its folder), nil for a clipboard.
    var hostedLoadDrumsDocument: ((Data, _ fileURL: URL?) -> PresetLoadOutcome?)?
    /// The whole Drums preset as .oxd bytes, this store's document
    /// (the selected pad + name + master dB) merged first. `fileURL` = where
    /// the file goes (a persist point: edited audio gets its file);
    /// `consolidate` = copy every sample into "<name>.samples" beside it.
    var hostedEncodeDrumsDocument: ((SamplePreset, _ fileURL: URL?, _ consolidate: Bool) -> Data?)?
    /// OXO DRUMS: menu Export — a preset as a file for `exportFolder`, every
    /// sample copied into "<name>.samples" there (a consolidated save's
    /// layout) WITHOUT re-pointing the document. `file` nil = the current
    /// preset, else a library file's bytes + folder. nil = failed.
    var hostedExportDrumsPreset: ((_ file: (data: Data, folder: URL)?, _ exportFolder: URL, _ name: String) -> Data?)?

    // MARK: - Combined document (Oxo Drums)

    // SAMPLE-ERA: a document holds a kit AND its patterns, so every read and
    // write below goes through these two seams instead of the bare sampler
    // codec. The coordinator (Sample's coordinator) installs the hooks; with none set
    // the store behaves exactly like Oxo Drums, which keeps this file close
    // to the parent and keeps the standalone previews working.

    /// Returns the sequencer half to embed when this store encodes a document.
    var drumsEncodeStepsHalf: (() -> Data?)?
    /// Receives the sequencer half of a loaded document. Not called when the
    /// document carries none: a bare Oxo Drums preset swaps the kit and leaves
    /// the current patterns alone.
    var drumsLoadStepsHalf: ((Data) -> Void)?
    /// Decodes (without applying) the sequencer half, so `loadPresetOutcome`
    /// can refuse a document BEFORE touching either half (all-or-nothing —
    /// a half-loaded document must never be presented as a success and then
    /// re-saved). With no hook installed the half is applied unvalidated.
    var drumsValidateStepsHalf: ((Data) -> PresetLoadOutcome)?
    /// Fires when this half replaced its whole document (load, initialize,
    /// host restore) and therefore threw its undo history away.
    @ObservationIgnored var drumsDidReplaceDocument: (() -> Void)?

    /// UI mirror of `SequencerStore.useSequencer`, so the sampler topbar (this
    /// store's view) can show the state. The coordinator keeps it in sync;
    /// SOURCE OF TRUTH is the sequencer store. Write through the toggle below.
    var drumsSequencerEnabled: Bool = true
    /// Routes the topbar toggle to `SequencerStore.setUseSequencer(_:)`.
    @ObservationIgnored var drumsSetSequencerEnabled: ((Bool) -> Void)?

    /// Shared track settings (sequencer color + CC A/B) now persist in user
    /// preferences owned by the sequencer store. This store still routes the
    /// menu's Settings entry to open the dialog there.
    @ObservationIgnored var drumsOpenSettingsDialog: (() -> Void)?

    /// Slot i and track i are one voice: slot COPY mirrors all patterns onto
    /// the target slot's track, slot CLEAR resets the slot's track patterns.
    @ObservationIgnored var drumsCopySlotTrack: ((_ source: Int, _ target: Int) -> Void)?
    @ObservationIgnored var drumsClearSlotTrack: ((Int) -> Void)?
    /// Live step-record state mirror + toggle (the topbar "Rec" chip, shown
    /// only while the sequencer is ON). SOURCE OF TRUTH is the sequencer
    /// store; the coordinator keeps the mirror in sync.
    @ObservationIgnored var drumsExitLiveStepRecord: (() -> Void)?
    @ObservationIgnored var drumsToggleLiveStepRecord: (() -> Void)?
    var drumsLiveStepRecordEnabled: Bool = false
    /// Slot-title preview note-on bridge (sampler UI -> sequencer step record).
    @ObservationIgnored var drumsDidBeginSlotPreview: ((_ slotIndex: Int, _ note: Int, _ channel: Int) -> Void)?

    func drumsToggleSequencer() {
        drumsSetSequencerEnabled?(!drumsSequencerEnabled)
    }

    /// Serialize the document — the on-disk format for in-app presets (same
    /// Serialize the document for a FILE (library save, export). Sample JSON
    /// only, WITHOUT `theme_id`: browsing presets must never change the look.
    func encodedDocument(_ sample: SamplePreset) -> Data? {
        var document = sample
        document.themeId = nil
        return try? document.encodedJSON()
    }

    // MARK: - Preset library (save / load / delete)

    /// The HOST blob (VST3 state): same JSON plus `theme_id` of the theme on
    /// screen, so a session comes back the way it was left.
    func encodedPreset() -> Data? {
        var document = preset
        document.themeId = knobThemeId
        return try? document.encodedJSON()
    }

    @discardableResult
    func loadPreset(from data: Data, preservePresentedDialogs: Bool = false, preserveLiveInputConfig: Bool = false) -> Bool {
        loadPresetOutcome(from: data,
                          preservePresentedDialogs: preservePresentedDialogs,
                          preserveLiveInputConfig: preserveLiveInputConfig) == .success
    }

    /// Like `loadPreset(from:)` but reports WHY a load failed, so callers can
    /// distinguish "made with a newer app version" from corrupt data.
    /// ALL-OR-NOTHING: both present halves are validated before EITHER is
    /// applied — a document that half-loads would be presented as a success
    /// and then re-saved, destroying the half that did not decode. (A MISSING
    /// half is not a failure: a bare kit file or a half-only wrapper swaps
    /// its half and keeps the other. Bare Oxo Steps files are NOT accepted —
    /// steps preset compat was dropped 2026-08-09, they read as corrupt.)
    @discardableResult
    func loadPresetOutcome(from data: Data, preservePresentedDialogs: Bool = false, preserveLiveInputConfig: Bool = false,
                           fileURL: URL? = nil) -> PresetLoadOutcome {
        // A Drums document goes to the engine (which re-syncs this store's
        // view of the selected pad through the restore poll). NOT a Simple
        // preset: that is this store's OWN document — the engine's
        // `presetBlob()` on a restore — and the engine would take it as a
        // pad load and restore again, forever (an `.oxs` FILE / paste reaches
        // the engine through DrumsStore, never through here).
        if SampleDocumentTag.format(of: data) != SampleDocumentTag.simplePresetFormat,
           let outcome = hostedLoadDrumsDocument?(data, fileURL) {
            return outcome
        }
        do {
            let decoded = try SamplePreset.decode(from: data)
            loadPreset(decoded, preservePresentedDialogs: preservePresentedDialogs, preserveLiveInputConfig: preserveLiveInputConfig)
            syncEngine()
            return .success
        } catch SamplePresetParserError.unsupportedVersion(let version) {
            return .unsupportedVersion(version)
        } catch {
            return .corruptData
        }
    }

    func openPresetLoadDialog() {
        preparePresetDialog(mode: .load)
    }

    func openPresetSaveDialog() {
        preparePresetDialog(mode: .save)
        presetDialogSaveName = String(preset.presetName.prefix(30))
        if let existing = PresetLibrary.existingPresetName(matching: presetDialogSaveName,
                                                           in: selectedPresetDialogFolderName()) {
            presetDialogSelectedFile = existing
        } else {
            presetDialogSelectedFile = nil
        }
    }

    /// OXO DRUMS: the same dialog over the TRACKS / KITS / PADS section of
    /// the library (`User/Tracks`, `.../Kits`, `.../Pads`): a save
    /// writes the selected track / its kit / the selected pad (the bridge's
    /// `drumsSaveTrack` / `drumsSaveKit` / `drumsSavePad`). Loading is the
    /// Browser's.
    func openTrackSaveDialog(trackName: String) {
        openDocumentSaveDialog(library: .tracks, name: trackName)
    }

    func openKitSaveDialog(kitName: String) {
        openDocumentSaveDialog(library: .kits, name: kitName)
    }

    func openPadSaveDialog(padName: String) {
        openDocumentSaveDialog(library: .pads, name: padName)
    }

    private func openDocumentSaveDialog(library: PresetLibrary.Section, name: String) {
        preparePresetDialog(mode: .save, library: library)
        presetDialogSaveName = String(name.prefix(30))
        presetDialogSelectedFile = PresetLibrary.existingPresetName(matching: presetDialogSaveName,
                                                                    in: selectedPresetDialogFolderName())
    }

    /// The section the dialog shows; `PresetLibrary.section` follows it while
    /// the dialog is up and goes back to presets when it closes.
    private(set) var presetDialogLibrary: PresetLibrary.Section = .presets
    /// The track / kit / pad save: (name, library file, consolidate) -> written.
    @ObservationIgnored var drumsSaveTrack: ((_ name: String, _ fileURL: URL, _ consolidate: Bool) -> Bool)?
    @ObservationIgnored var drumsSaveKit: ((_ name: String, _ fileURL: URL, _ consolidate: Bool) -> Bool)?
    @ObservationIgnored var drumsSavePad: ((_ name: String, _ fileURL: URL, _ consolidate: Bool) -> Bool)?

    func closePresetDialog() {
        isPresetDialogPresented = false
        // Whatever the dialog wrote (a save, a new folder, a delete) shows in
        // the Browser at once if it is in the folder on screen.
        // A first preset save creates `User/Presets`: its row appears.
        if browserPrepared {
            refreshLoadDialogFolders()
            refreshLoadDialogFilesInBackground()
        }
        if presetDialogLibrary != .presets {
            presetDialogLibrary = .presets
            PresetLibrary.section = .presets
            // The kits view's folder / selection mean nothing to the presets view.
            presetDialogFolderID = PresetDialogFolder.homeID
            presetDialogPathComponents = []
            presetDialogSelectedFile = nil
        }
    }

    func refreshPresetDialogFolders() {
        let subfolders = PresetLibrary.folderNames().map { folderName in
            PresetDialogFolder(
                id: folderName,
                name: folderName,
                folderName: folderName,
                // Kits / pads only browse folders made in the OS: no delete either.
                deletable: presetDialogLibrary.offersNewFolder && PresetLibrary.folderIsEmpty(named: folderName))
        }
        // Factory is read-only: pointless as a save target, so hidden there
        // (and clamped away below when the dialog re-opens in save mode).
        let builtin: [PresetDialogFolder] = presetDialogIsSaveMode ? [.home] : [.home, .factory]
        presetDialogFolders = builtin + subfolders
        if !presetDialogFolders.contains(where: { $0.id == presetDialogFolderID }) {
            presetDialogFolderID = PresetDialogFolder.homeID
            presetDialogPathComponents = []
        }
    }

    func refreshPresetDialogFiles() {
        presetDialogHighlightedFolder = nil
        if presetDialogInFactory {
            presetDialogFiles = PresetLibrary.factoryEntries(pathComponents: presetDialogPathComponents)
        } else {
            presetDialogFiles = PresetLibrary.entries(in: selectedPresetDialogFolderName())
        }
        if let selected = presetDialogSelectedFile,
           !presetDialogFiles.contains(where: { $0.name.caseInsensitiveCompare(selected) == .orderedSame }) {
            presetDialogSelectedFile = nil
        }
    }

    func selectPresetDialogFolder(_ id: String) {
        guard presetDialogFolders.contains(where: { $0.id == id }) else { return }
        presetDialogFolderID = id
        presetDialogPathComponents = []
        presetDialogSelectedFile = nil
        lastPresetDialogTapName = nil
        lastPresetDialogTapDate = .distantPast
        refreshPresetDialogFiles()
    }

    func goToPresetDialogParentFolder() {
        guard !presetDialogPathComponents.isEmpty else { return }
        presetDialogPathComponents.removeLast()
        presetDialogSelectedFile = nil
        refreshPresetDialogFiles()
    }

    func requestCreatePresetDialogFolder() {
        dialog = DialogRequest(
            kind: .prompt,
            title: "New folder",
            message: "Folder name:",
            confirmLabel: "Create",
            placeholder: "Folder name",
            promptRequiresNonEmptyInput: true,
            prefersGlobalAccent: true) { [weak self] name in
                self?.finishCreatePresetDialogFolder(name)
            }
    }

    func requestDeletePresetDialogFolder(_ id: String) {
        guard id != PresetDialogFolder.homeID,
              let folder = presetDialogFolders.first(where: { $0.id == id }),
              let folderName = folder.folderName,
              folder.deletable else { return }
        dialog = DialogRequest(
            kind: .confirm,
            title: "Delete folder",
            message: "Delete folder \"\(folderName)\" ?",
            confirmLabel: "Delete",
            prefersGlobalAccent: true) { [weak self] _ in
                guard let self else { return }
                guard PresetLibrary.deleteFolder(named: folderName) else {
                    self.dialog = DialogRequest(
                        kind: .alert,
                        title: "Delete folder",
                        message: "Could not delete \"\(folderName)\".")
                    return
                }
                self.refreshPresetDialogFolders()
                self.refreshPresetDialogFiles()
            }
    }

    func requestDeletePresetDialogFile(_ name: String) {
        guard !presetDialogInFactory else { return }
        let folderName = selectedPresetDialogFolderName()
        let noun = presetDialogLibrary.noun
        // A consolidated save left a samples folder beside the file: it goes too.
        let samplesFolder = PresetLibrary.consolidatedSamplesFolderURL(named: name, in: folderName)
        let message = samplesFolder == nil
            ? "Delete \(noun) \"\(name)\" ?"
            : "Delete \(noun) \"\(name)\" and its folder \"\(samplesFolder!.lastPathComponent)\" ?"
        dialog = DialogRequest(
            kind: .confirm,
            title: "Delete \(noun)",
            message: message,
            confirmLabel: "Delete",
            prefersGlobalAccent: true) { [weak self] _ in
                guard let self else { return }
                guard PresetLibrary.delete(name, in: folderName) else {
                    self.dialog = DialogRequest(
                        kind: .alert,
                        title: "Delete \(noun)",
                        message: "Could not delete \"\(name)\".")
                    return
                }
                if self.presetDialogSelectedFile?.caseInsensitiveCompare(name) == .orderedSame {
                    self.presetDialogSelectedFile = nil
                }
                if self.currentPresetName.caseInsensitiveCompare(name) == .orderedSame,
                   self.currentPresetFactoryPath == nil,
                   Self.folderNamesMatch(self.currentPresetFolderName, folderName) {
                    self.currentPresetName = ""
                    self.currentPresetFolderName = nil
                }
                self.refreshPresetDialogFiles()
                self.refreshPresetDialogFolders()
            }
    }

    func selectPresetDialogFile(_ file: PresetDialogFileEntry) {
        guard !clickFollowsFolderOpen else { return }
        let now = Date()
        let isDoubleTap = lastPresetDialogTapName == file.name
            && now.timeIntervalSince(lastPresetDialogTapDate) < Self.presetDialogDoubleTapWindow
        lastPresetDialogTapName = file.name
        lastPresetDialogTapDate = now

        // Folders: see `dialogFoldersOpenOnDoubleTap`.
        if file.isDirectory {
            if Self.dialogFoldersOpenOnDoubleTap, !isDoubleTap {
                presetDialogHighlightedFolder = file.name
                return
            }
            presetDialogPathComponents.append(file.name)
            presetDialogSelectedFile = nil
            lastPresetDialogTapName = nil
            lastPresetDialogTapDate = .distantPast
            folderOpenDate = now
            refreshPresetDialogFiles()
            return
        }
        presetDialogHighlightedFolder = nil

        if presetDialogIsSaveMode {
            presetDialogSelectedFile = file.name
            presetDialogSaveName = file.name
            return
        }

        let folderName = selectedPresetDialogFolderName()
        let inFactory = presetDialogInFactory
        let pathComponents = presetDialogPathComponents

        do {
            // The file's folder is the `$PRESET` root of its sample refs.
            let fileURL = inFactory
                ? PresetLibrary.factoryFileURL(named: file.name, pathComponents: pathComponents)
                : PresetLibrary.fileURL(named: file.name, in: folderName)
            let data = fileURL.flatMap { try? Data(contentsOf: $0) }
            let outcome: PresetLoadOutcome
            if let data {
                outcome = loadPresetOutcome(from: data, preservePresentedDialogs: true, preserveLiveInputConfig: true,
                                            fileURL: fileURL)
            } else {
                outcome = .corruptData
            }
            guard outcome == .success else {
                let message: String
                if case .unsupportedVersion(let version) = outcome {
                    message = "\"\(file.name)\" was created with a newer version of Oxo Drums (file format \"\(version)\") and can't be loaded by this version. Please update the app to load it."
                } else {
                    message = "Could not load \"\(file.name)\"."
                }
                dialog = DialogRequest(
                    kind: .alert,
                    title: "Load \(presetDialogLibrary.noun)",
                    message: message)
                return
            }

            // A KIT / PAD went into the selected engine / pad: the preset's identity is untouched.
            if presetDialogLibrary != .presets {
                presetDialogSelectedFile = file.name
                if isDoubleTap { closePresetDialog() }
                return
            }
            preset.presetName = file.name
            currentPresetName = file.name
            // A factory preset has no library folder: a later SAVE proposes Home.
            currentPresetFolderName = inFactory ? nil : folderName
            currentPresetFactoryPath = inFactory ? pathComponents : nil
            presetDialogSelectedFile = file.name

            if isDoubleTap {
                closePresetDialog()
            }
        }
    }

    /// Arrow-key navigation in the PRESETS dialog; see
    /// `stepLoadDialogSelection(by:)`. Subfolders are skipped (stepping must
    /// not change folder); in SAVE mode this only re-aims the typed name.
    @discardableResult
    func stepPresetDialogSelection(by offset: Int) -> Bool {
        let files = presetDialogFiles.filter { !$0.isDirectory }
        guard !files.isEmpty else { return false }
        let index: Int
        if let selected = presetDialogSelectedFile,
           let current = files.firstIndex(where: {
               $0.name.caseInsensitiveCompare(selected) == .orderedSame
           }) {
            index = current + offset
            guard files.indices.contains(index) else { return true }
        } else {
            index = offset >= 0 ? 0 : files.count - 1
        }
        selectPresetDialogFile(files[index])
        lastPresetDialogTapName = nil
        lastPresetDialogTapDate = .distantPast
        presetDialogKeyboardRevealTick += 1
        return true
    }

    func confirmPresetDialogSave() {
        let trimmed = String(PresetLibrary.sanitizedTypedName(presetDialogSaveName).prefix(30))
        let title = "Save \(presetDialogLibrary.noun)"
        guard !trimmed.isEmpty else {
            dialog = DialogRequest(
                kind: .alert,
                title: title,
                message: "\(presetDialogLibrary.noun.capitalized) name cannot be empty.")
            return
        }
        presetDialogSaveName = trimmed

        let folderName = selectedPresetDialogFolderName()
        let existing = PresetLibrary.existingPresetName(matching: trimmed, in: folderName)
        let isOverwrite = existing != nil
        if !isOverwrite && PresetLibrary.totalPresetCount() >= PresetLibrary.maxPresetCount {
            dialog = DialogRequest(
                kind: .alert,
                title: title,
                message: "Max \(PresetLibrary.maxPresetCount) \(presetDialogLibrary.noun)s reached.")
            return
        }

        // Overwriting a case-variant ("ABC" over "ABc") keeps the name AS TYPED:
        // the user confirmed that target, so the last save wins the casing too.
        let targetName = trimmed
        if isOverwrite {
            dialog = DialogRequest(
                kind: .confirm,
                title: title,
                message: "overwrite ?",
                confirmLabel: "Overwrite",
                prefersGlobalAccent: true) { [weak self] _ in
                    self?.finishSavePresetDialog(with: targetName, folderName: folderName)
                }
            return
        }

        finishSavePresetDialog(with: targetName, folderName: folderName)
    }

    private func preparePresetDialog(mode: PresetDialogMode, library: PresetLibrary.Section = .presets) {
        cancelCopyMode()
        dropdown = nil
        closeLoadDialog()
        endWaveformAudition()
        isWaveformDialogPresented = false
        presetDialogMode = mode
        presetDialogLibrary = library
        PresetLibrary.section = library
        lastPresetDialogTapName = nil
        lastPresetDialogTapDate = .distantPast
        consolidateSamplesOnSave = OxoStorage.sharedDefaults.bool(forKey: library.consolidateDefaultsKey)
        // Open where the current preset lives, so browsing resumes where it
        // stopped; HOME when no file is loaded (refreshPresetDialogFolders
        // clamps unknown ids to HOME). SAVE mode always aims at a writable
        // folder, so it ignores the Factory position. The KITS section has no
        // current file: it opens at its root.
        let resumeInFactory = !currentPresetName.isEmpty && mode == .load && library == .presets
        let factoryPath = resumeInFactory ? currentPresetFactoryPath : nil
        presetDialogFolderID = currentPresetName.isEmpty || library != .presets
            ? PresetDialogFolder.homeID
            : (factoryPath != nil
                ? PresetDialogFolder.factoryID
                : (currentPresetFolderName ?? PresetDialogFolder.homeID))
        presetDialogPathComponents = factoryPath ?? []
        refreshPresetDialogFolders()
        refreshPresetDialogFiles()

        // Factory files are not in the library, so they are matched against the
        // listing (also drops the selection when an update removed the file).
        if library != .presets {
            presetDialogSelectedFile = nil
        } else if presetDialogInFactory {
            presetDialogSelectedFile = presetDialogFiles.first {
                !$0.isDirectory && $0.name.caseInsensitiveCompare(currentPresetName) == .orderedSame
            }?.name
        } else if let current = PresetLibrary.existingPresetName(matching: currentPresetName,
                                                                in: selectedPresetDialogFolderName()) {
            presetDialogSelectedFile = current
        } else {
            presetDialogSelectedFile = nil
        }

        isPresetDialogPresented = true
    }

    private func selectedPresetDialogFolderName() -> String? {
        presetDialogFolders.first(where: { $0.id == presetDialogFolderID })?.folderName
    }

    /// OXO DRUMS: the SAVE dialog's "Consolidate samples" box — copy every
    /// sample of the preset / kit into "<name>.samples" beside the file (a
    /// document otherwise REFERENCES its audio wherever it is). A user
    /// preference per section (`consolidate_presets` / `consolidate_kits`),
    /// re-read whenever the dialog opens.
    var consolidateSamplesOnSave = OxoStorage.sharedDefaults.bool(forKey: PresetLibrary.Section.presets.consolidateDefaultsKey)

    func setConsolidateSamplesOnSave(_ enabled: Bool) {
        consolidateSamplesOnSave = enabled
        Self.appGroupDefaults.set(enabled, forKey: presetDialogLibrary.consolidateDefaultsKey)
    }

    private func finishCreatePresetDialogFolder(_ name: String) {
        let trimmed = String(PresetLibrary.sanitizedTypedName(name).prefix(30))
        guard !trimmed.isEmpty else {
            dialog = DialogRequest(kind: .alert, title: "New folder", message: "Folder name cannot be empty.")
            return
        }
        if trimmed.caseInsensitiveCompare("Home") == .orderedSame
            || trimmed.caseInsensitiveCompare("Factory") == .orderedSame
            || trimmed.caseInsensitiveCompare(presetDialogLibrary.rootLabel) == .orderedSame
            || PresetLibrary.folderExists(named: trimmed) {
            dialog = DialogRequest(kind: .alert, title: "New folder", message: "already exists")
            return
        }
        guard PresetLibrary.createFolder(named: trimmed) else {
            dialog = DialogRequest(kind: .alert, title: "New folder", message: "Could not create folder.")
            return
        }
        refreshPresetDialogFolders()
        if let folder = presetDialogFolders.first(where: {
            $0.folderName?.caseInsensitiveCompare(trimmed) == .orderedSame
        }) {
            selectPresetDialogFolder(folder.id)
        } else {
            refreshPresetDialogFiles()
        }
    }

    @discardableResult
    private func finishSavePresetDialog(with name: String, folderName: String?) -> Bool {
        // OXO DRUMS: the TRACKS / KITS / PADS sections write the selected
        // track / its kit / the selected pad (the engine encodes it; this
        // store's document is not involved).
        if presetDialogLibrary != .presets {
            let noun = presetDialogLibrary.noun
            let save = presetDialogLibrary == .tracks ? drumsSaveTrack
                : presetDialogLibrary == .kits ? drumsSaveKit : drumsSavePad
            guard let fileURL = PresetLibrary.saveFileURL(for: name, in: folderName),
                  save?(name, fileURL, consolidateSamplesOnSave) == true else {
                dialog = DialogRequest(kind: .alert, title: "Save \(noun)", message: "Could not save \(noun).")
                return false
            }
            presetDialogSelectedFile = name
            refreshPresetDialogFiles()
            refreshPresetDialogFolders()
            closePresetDialog()
            return true
        }
        var nextPreset = preset
        nextPreset.presetName = name
        // OXO DRUMS: the file's folder is the `$PRESET` root of the sample
        // refs, so the destination is known BEFORE encoding; the dialog's
        // "Consolidate samples" box (a preference) copies them beside it.
        let fileURL = PresetLibrary.saveFileURL(for: name, in: folderName)
        guard let data = hostedEncodeDrumsDocument?(nextPreset, fileURL, consolidateSamplesOnSave)
                ?? encodedDocument(nextPreset) else {
            dialog = DialogRequest(kind: .alert, title: "Save preset", message: "Could not save preset.")
            return false
        }

        recordUndoSnapshot()
        preset = nextPreset
        syncEngine()
        guard PresetLibrary.save(name, in: folderName, data: data) else {
            dialog = DialogRequest(kind: .alert, title: "Save preset", message: "Could not save preset.")
            return false
        }

        currentPresetName = name
        currentPresetFolderName = folderName
        // Saved copy of a factory preset: it is a library file from now on.
        currentPresetFactoryPath = nil
        presetDialogSelectedFile = name

        refreshPresetDialogFiles()
        refreshPresetDialogFolders()
        closePresetDialog()
        return true
    }

    private static func folderNamesMatch(_ lhs: String?, _ rhs: String?) -> Bool {
        switch (lhs, rhs) {
        case (nil, nil):
            return true
        case let (l?, r?):
            return l.caseInsensitiveCompare(r) == .orderedSame
        default:
            return false
        }
    }

    // MARK: - Menu (initialize / default / export / import / about)

    /// The hamburger menu (oxo_steps top-bar menu, minus "Midi setup help").
    /// `uiSizeItems` = the logo menu's zoom steps (hosted mac only): listed
    /// as a "UI size" submenu before Settings, omitted when empty.
    func openMenuDropdown(uiSizeItems: [DropdownItem] = []) {
        cancelCopyMode()
        dropdownSubmenu = nil
        var items: [DropdownItem] = [
            DropdownItem(label: "Initialize") { [weak self] in self?.initializePreset() },
        ]
        items += [
            DropdownItem(label: "", action: {}, isSeparator: true),
            DropdownItem(label: "Copy Preset") { [weak self] in
                self?.copySelectedSlotToClipboard()
            },
            DropdownItem(
                label: "Paste Preset",
                action: { [weak self] in self?.pasteClipboardIntoSelectedSlot() },
                enabled: drumsCanPastePad?() ?? false),
            DropdownItem(label: "", action: {}, isSeparator: true),
            DropdownItem(
                label: isMIDILearnActive ? "Exit MIDI Learn" : "MIDI Learn",
                active: isMIDILearnActive) { [weak self] in self?.toggleMIDILearn() },
            DropdownItem(label: "", action: {}, isSeparator: true),
            // INDIVIDUAL OUTPUTS: a monitoring escape hatch, not document state
            // — switched off again by the next document load. Always listed
            // (Oxo Drums: the panel only sees the selected pad, and a kit with
            // routed pads must be audible before the DAW has aux tracks).
            DropdownItem(
                label: "Bypass individual outputs",
                active: bypassIndividualOutputs) { [weak self] in
                    self?.toggleBypassIndividualOutputs()
                },
            DropdownItem(label: "", action: {}, isSeparator: true),
        ]
        let exportImportItem = DropdownItem(
            label: "Export/Import",
            action: { [weak self] in
                self?.openExportImportSubmenu(sourceItemLabel: "Export/Import")
            },
            trailingSystemImage: "chevron.right",
            closesDropdownOnTap: false)
        items += [exportImportItem, DropdownItem(label: "", action: {}, isSeparator: true)]
        if !uiSizeItems.isEmpty {
            items.append(DropdownItem(
                label: "UI size",
                action: { [weak self] in
                    self?.dropdownSubmenu = DropdownSubmenuRequest(
                        sourceItemLabel: "UI size", items: uiSizeItems, width: 120)
                },
                trailingSystemImage: "chevron.right",
                closesDropdownOnTap: false))
        }
        items.append(DropdownItem(label: "Settings") { [weak self] in self?.openSettingsDialog() })
        #if OXO_VST3
        items.append(DropdownItem(label: "Check for updates...") { [weak self] in self?.checkForUpdates() })
        #endif
        items.append(DropdownItem(label: "About") { [weak self] in self?.isAboutPresented = true })
        dropdown = DropdownRequest(items: items, width: 200, anchor: .menu)
    }

    private func openExportImportSubmenu(sourceItemLabel: String) {
        var items: [DropdownItem] = [
            DropdownItem(label: "Export current preset") { [weak self] in
                self?.requestExportCurrentPreset()
            },
        ]
        items.append(DropdownItem(label: "Export all presets") { [weak self] in
            self?.requestExportAllPresets()
        })
        items += [
            DropdownItem(label: "", action: {}, isSeparator: true),
            DropdownItem(label: "Import one preset") { [weak self] in self?.requestImportOnePreset() },
            DropdownItem(label: "Import all presets") { [weak self] in self?.requestImportAllPresets() },
        ]
        dropdownSubmenu = DropdownSubmenuRequest(sourceItemLabel: sourceItemLabel, items: items, width: 220)
    }

    /// Reset to the bundled default document (oxo_steps `initializePreset`).
    /// SAMPLE-ERA: with a coordinator installed, the menu's Initialize resets
    /// BOTH halves; the coordinator resets this half via `performInitializePreset`.
    func initializePreset() {
        if let drumsInitializeDocument { drumsInitializeDocument(); return }
        performInitializePreset()
    }

    @ObservationIgnored var drumsInitializeDocument: (() -> Void)?
    /// OXO DRUMS: menu "Initialize track" = the selected engine back to a fresh
    /// instance's (shown only when installed).
    @ObservationIgnored var drumsInitializeEngine: (() -> Void)?
    /// SAMPLE-ERA: sequencer-only reset from the topbar menu (shown only while
    /// the sequencer is ON). The coordinator wires this to `SequencerStore`.
    @ObservationIgnored var drumsInitializeSequencerDocument: (() -> Void)?

    func initializeSequencerPreset() {
        drumsInitializeSequencerDocument?()
    }

    /// This half's own reset (the pre-merge `initializePreset` body).
    /// `recordUndoStep` is used by Oxo Drums so menu Initialize can be undone
    /// without changing the non-undoable semantics of preset loads/switches.
    func performInitializePreset(recordUndoStep: Bool = false) {
        if recordUndoStep {
            recordUndoSnapshot()
        }
        cancelCopyMode()
        currentPresetName = ""
        currentPresetFolderName = nil
        currentPresetFactoryPath = nil
        loadPreset(SamplePreset(),
                   preserveLiveInputConfig: true,
                   resetHistory: !recordUndoStep)
        loadInitializeFactoryToneIntoSlotOneIfAvailable()
        if recordUndoStep {
            lastEditDate = .distantPast
        }
        syncEngine()
    }

    private func loadInitializeFactoryToneIntoSlotOneIfAvailable() {
        guard let loaded = initializeFactoryToneSample() else { return }
        applyLoadedSample(
            sampleData: loaded.sampleData,
            frameCount: loaded.frameCount,
            sourceFolderID: Self.factoryFolderID,
            sourceFileName: loaded.relativePath,
            slotIndex: 0,
            recordUndo: false,
            syncEngineAfter: false)
    }

    private func initializeFactoryToneSample() -> (sampleData: Data, frameCount: Int, relativePath: String)? {
        let directCandidates = ["TONE.wav", "Tone.wav", "tone.wav"]
        for relativePath in directCandidates {
            if let loaded = hostedImportSample?(Self.factoryFolderID, relativePath) {
                return (loaded.sampleData, loaded.frameCount, relativePath)
            }
        }

        if let files = hostedListFolderFiles?(Self.factoryFolderID, []),
           let match = files.first(where: {
               !$0.isDirectory &&
               $0.name.caseInsensitiveCompare("TONE.wav") == .orderedSame
           }),
           let loaded = hostedImportSample?(Self.factoryFolderID, match.relativePath) {
            return (loaded.sampleData, loaded.frameCount, match.relativePath)
        }

        return nil
    }

    /// Load the saved "Default" preset for a fresh instance (oxo_steps
    /// startupPreset). Returns false when no Default exists.
    @discardableResult
    func loadStartupDefaultPresetIfAvailable() -> Bool {
        guard let fileURL = PresetLibrary.fileURL(named: PresetLibrary.defaultName, in: nil),
              let data = try? Data(contentsOf: fileURL),
              loadPresetOutcome(from: data, preserveLiveInputConfig: true, fileURL: fileURL) == .success else { return false }
        currentPresetName = PresetLibrary.defaultName
        currentPresetFolderName = nil
        currentPresetFactoryPath = nil
        return true
    }

    // MARK: - Export / import (samples live inside the preset JSON)

    // Batch export/import is a BEST-EFFORT loop: every per-item failure is
    // counted and reported at the end, never thrown, so one odd preset can
    // never cost the user the other 99. Only a failure that makes the whole
    // operation pointless (the picked folder is gone, the destination directory
    // cannot be created) still aborts, because nothing has been done yet.
    private struct ExportSummary {
        var exportedCount = 0
        var failedCount = 0
    }

    private struct ImportSummary {
        var importedCount = 0
        var renamedCount = 0
        var skippedCount = 0
        var failedCount = 0
        /// Valid presets left out because the library is full.
        var overflowCount = 0
        var samplesRestored = 0
        var createdFolderCount = 0
    }

    private struct ImportOneSummary {
        var finalName: String
        var wasRenamed: Bool
        var samplesRestored: Int
    }

    func requestExportAllPresets() {
        isExportFolderPickerPresented = true
    }

    /// Export the CURRENT document (unsaved edits included, so it does not have
    /// to be a library preset) through the iOS "Save to Files" sheet — the
    /// user picks the place and can rename there. The proposed name is the
    /// preset name, encoded exactly like an export-all file so a re-import
    /// derives the same library name. OXO DRUMS: staged with its samples in
    /// "<name>.samples" beside it (`presetExportSampleFolderURLs`), both go.
    func requestExportCurrentPreset() {
        cancelCopyMode()
        let name = currentPresetName.isEmpty ? preset.presetName : currentPresetName
        var exported = preset
        exported.presetName = name

        let folder = FileManager.default.temporaryDirectory
            .appendingPathComponent("PresetExport-\(UUID().uuidString)", isDirectory: true)
        do {
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            let data: Data?
            if let export = hostedExportDrumsPreset {
                data = export(nil, folder, name)
            } else {
                data = encodedDocument(exported)
            }
            guard let data else {
                try? FileManager.default.removeItem(at: folder)
                dialog = DialogRequest(kind: .alert,
                                       title: "Export preset",
                                       message: "Could not encode the current preset.")
                return
            }
            let fileURL = folder.appendingPathComponent(PresetLibrary.exportFileName(for: name))
            try data.write(to: fileURL, options: .atomic)
            presetExportTempURL = fileURL
            isPresetExportPickerPresented = true
        } catch {
            dialog = DialogRequest(kind: .alert,
                                   title: "Export preset",
                                   message: "Could not prepare the file. \(error.localizedDescription)")
        }
    }

    func handlePresetExportPickerResult(_ result: Result<[URL], Error>) {
        isPresetExportPickerPresented = false

        if case .failure(let error) = result, !isUserCancelled(error) {
            dialog = DialogRequest(kind: .alert,
                                   title: "Export preset",
                                   message: "Could not save the file. \(error.localizedDescription)")
        }
        cleanupPresetExportTemp()
    }

    /// What travels with the staged preset: its "<name>.samples" folder (the
    /// staging folder's other items).
    var presetExportSampleFolderURLs: [URL] {
        guard let fileURL = presetExportTempURL else { return [] }
        let items = (try? FileManager.default.contentsOfDirectory(
            at: fileURL.deletingLastPathComponent(), includingPropertiesForKeys: nil)) ?? []
        return items.filter { $0.lastPathComponent != fileURL.lastPathComponent }
    }

    /// Also called on sheet dismiss (swipe-down skips the picker delegate).
    func cleanupPresetExportTemp() {
        if let url = presetExportTempURL {
            try? FileManager.default.removeItem(at: url.deletingLastPathComponent())
        }
        presetExportTempURL = nil
    }

    // MARK: - Slot sample export (panel SAVE button)

    /// Panel SAVE: hand the slot's embedded audio to the iOS export picker
    /// ("Save to Files" sheet — the user renames/places it there, no extra
    /// dialog of ours). The blob is staged as a temp .wav seeded with the
    /// slot's display name. Baked "as heard" (see bakedExportWav); a blob
    /// the codec cannot read falls back to the raw bytes (old behavior).
    func requestSaveSelectedSlotSample() {
        cancelCopyMode()
        guard let data = selectedSlot.sampleData, !data.isEmpty else { return }
        let baked: Data
        if let decoded = SampleWaveCodec.decode(data) {
            baked = Self.bakedExportWav(samples: decoded.samples,
                                        sampleRate: decoded.sampleRate,
                                        channels: decoded.channels,
                                        gainDb: selectedSlot.sampleGainDb)
        } else {
            baked = data
        }
        presentSlotSampleSave(data: baked, fileName: selectedSlot.displayName)
    }

    /// Menu > Save selection as...: same "Save to Files" sheet, but only the
    /// audio between the TRIM START / TRIM END markers. Non-destructive — the
    /// slot keeps its full blob, unlike TRIM. Baked "as heard" (see
    /// bakedExportWav), like the panel SAVE.
    func requestSaveSelectedSlotSelection() {
        cancelCopyMode()
        endWaveformAudition()
        let bounds = normalizedSampleBounds(for: selectedSlot)
        guard bounds.totalLength > 0 else { return }
        guard let data = selectedSlot.sampleData,
              let decoded = SampleWaveCodec.decode(data) else {
            dialog = DialogRequest(kind: .alert,
                                   title: "Save selection",
                                   message: "Could not read the selected sample.")
            return
        }

        // Bounds are FRAMES; the buffer is interleaved (frames * channels).
        let channels = max(decoded.channels, 1)
        let total = decoded.samples.count / channels
        let start = bounds.start.clamped(to: 0...max(total - 1, 0))
        let end = bounds.end.clamped(to: min(start + 1, total)...total)
        guard end > start else { return }
        let slice = Array(decoded.samples[(start * channels)..<(end * channels)])
        let sliceData = Self.bakedExportWav(samples: slice,
                                            sampleRate: decoded.sampleRate,
                                            channels: channels,
                                            gainDb: selectedSlot.sampleGainDb)
        // Seeded with the slot name like the panel SAVE: the picker is where
        // the user names the file, and "BASS" is a better starting point than
        // a generated "oxo_drums_2".
        presentSlotSampleSave(data: sliceData, fileName: selectedSlot.displayName)
    }

    /// Audio editor drag handle: the EDITOR's buffer and selection (else its
    /// whole buffer), RAW — the slot GAIN is NOT baked in, the editor shows
    /// the pre-GAIN wave and has its own Gain op. Encoded in memory; the drag session writes it where the target asks (promise)
    /// or, for real-file-only hosts, into `<library>/User/Generated/Dragged
    /// Samples/` (`DrumsLibrary.draggedSamplesURL`: persistent, never swept).
    /// File name = the slot's display name (display || source || "sample"),
    /// the drag session de-duplicates / suffixes.
    static var draggedSamplesFolderURL: URL? { DrumsLibrary.draggedSamplesURL }

    /// Settings dialog: the whole LIBRARY's weight (User + Packs), so the
    /// user knows what a backup / a manual cleanup is worth — we never
    /// delete there. 0 when absent.
    static func localDataFolderBytes() -> Int {
        guard let root = OxoStorage.libraryURL,
              let files = FileManager.default.enumerator(
                at: root, includingPropertiesForKeys: [.fileSizeKey], options: .skipsHiddenFiles) else { return 0 }
        var total = 0
        for case let url as URL in files {
            total += (try? url.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0
        }
        return total
    }

    /// OXO DRUMS: the engine's `$LIBRARY` (DrumsEngineBridge): re-stated when
    /// the Settings move the library pointer.
    @ObservationIgnored var hostedSetLibraryFolder: ((URL) -> Void)?
    /// OXO DRUMS: the engine re-picks the process's `$FACTORY` (Oxo Factory
    /// or the free one, DrumsCore/SampleFiles.hpp).
    @ObservationIgnored var hostedRepickFactoryFolder: (() -> Void)?

    /// `$FACTORY` picked again, the engine's FIRST then the Swift twin: the
    /// engine is never behind the Browser (a free-factory row dropped on an
    /// engine already on the Oxo Factory still stores `$FACTORY`, through
    /// its fallback; the reverse would store an absolute path). Both are one
    /// value per process: every instance follows at once, other open
    /// Browsers show it at their next listing.
    func repickFactoryFolder() {
        hostedRepickFactoryFolder?()
        DrumsLibrary.repickFactoryRoot()
        browserOxoFactoryInstalled = DrumsLibrary.oxoFactoryInstalled
    }

    /// The library root shown in Settings (`OxoStorage.libraryURL`).
    var libraryLocationPath: String = OxoStorage.libraryURL?.path ?? ""
    var libraryLocationIsDefault: Bool = OxoStorage.libraryLocationOverride == nil

    #if os(macOS)
    /// Opens the library root (`~/Music/Oxo Music/Oxo Drums` by default) in Finder.
    func revealLocalDataFolder() {
        guard let root = OxoStorage.libraryURL else { return }
        NSWorkspace.shared.open(root)
    }

    /// Settings' "Library location": JUST SWITCHES the pointer (nothing is
    /// moved — the user moves the folders himself); nil = back to the
    /// default. The engine's `$LIBRARY` and the Browser follow at once;
    /// other open instances at their next editor open. Samples already
    /// loaded keep their absolute paths.
    func setLibraryLocation(_ url: URL?) {
        guard OxoStorage.setLibraryLocation(url) else {
            dialog = DialogRequest(kind: .alert, title: "Library location",
                                   message: "Could not save the library location.")
            return
        }
        libraryLocationIsDefault = OxoStorage.libraryLocationOverride == nil
        guard let library = OxoStorage.libraryURL else { return }
        libraryLocationPath = library.path
        hostedSetLibraryFolder?(library)
        refreshLoadDialogFolders()
        refreshLoadDialogFiles()
    }
    #endif

    func exportAudioEditorRangeForDrag(_ range: Range<Int>) -> AudioEditorDragExport? {
        let buffer = audioEditor.buffer
        let channels = buffer.channels
        guard let frames = buffer.clampedRange(range), !frames.isEmpty else { return nil }
        let slice = Array(buffer.samples[(frames.lowerBound * channels)..<(frames.upperBound * channels)])
        let data = SampleWaveCodec.wavData(samples: slice, sampleRate: buffer.sampleRate, channels: channels)
        return AudioEditorDragExport(fileName: "\(selectedSlot.displayName).wav", data: data,
                                     persistentFolder: Self.draggedSamplesFolderURL)
    }

    /// Export bake — "save what you hear": the slot's audio at its own rate
    /// (HD: nothing is resampled or requantized, the file is a float WAV) with
    /// the slot GAIN baked in (engine formula, pow(10, dB/20)). The synth
    /// settings (pitch, filter, envelope, loop...) are NOT — this is still
    /// the slot's sample, not a render.
    private static func bakedExportWav(samples: [Float], sampleRate: Int, channels: Int, gainDb: Int) -> Data {
        var out = samples
        if gainDb != 0 {
            let gain = Float(pow(10.0, Double(gainDb) / 20.0))
            out = out.map { $0 * gain }
        }
        return SampleWaveCodec.wavData(samples: out, sampleRate: sampleRate, channels: max(channels, 1))
    }

    private func presentSlotSampleSave(data: Data, fileName: String) {
        var name = fileName
        if !name.lowercased().hasSuffix(".wav") {
            name += ".wav"
        }
        let folder = FileManager.default.temporaryDirectory
            .appendingPathComponent("SlotSampleSave-\(UUID().uuidString)", isDirectory: true)
        do {
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            let fileURL = folder.appendingPathComponent(name)
            try data.write(to: fileURL, options: .atomic)
            slotSampleSaveTempURL = fileURL
            isSlotSampleSavePickerPresented = true
        } catch {
            dialog = DialogRequest(kind: .alert,
                                   title: "Save sample",
                                   message: "Could not prepare the file. \(error.localizedDescription)")
        }
    }

    func handleSlotSampleSavePickerResult(_ result: Result<[URL], Error>) {
        isSlotSampleSavePickerPresented = false

        if case .failure(let error) = result, !isUserCancelled(error) {
            dialog = DialogRequest(kind: .alert,
                                   title: "Save sample",
                                   message: "Could not save the file. \(error.localizedDescription)")
        }
        cleanupSlotSampleSaveTemp()
    }

    /// Also called on sheet dismiss (swipe-down skips the picker delegate).
    func cleanupSlotSampleSaveTemp() {
        if let url = slotSampleSaveTempURL {
            try? FileManager.default.removeItem(at: url.deletingLastPathComponent())
        }
        slotSampleSaveTempURL = nil
    }

    func handleExportFolderPickerResult(_ result: Result<[URL], Error>) {
        isExportFolderPickerPresented = false

        switch result {
        case .success(let urls):
            guard let baseFolderURL = urls.first else { return }
            do {
                let summary = try exportAllPresets(atBaseFolder: baseFolderURL)
                dialog = DialogRequest(kind: .alert,
                                       title: "Export presets",
                                       message: exportSuccessMessage(summary),
                                       prefersGlobalAccent: true)
            } catch {
                dialog = DialogRequest(kind: .alert,
                                       title: "Export presets",
                                       message: "Could not export presets. \(error.localizedDescription)")
            }
        case .failure(let error):
            if isUserCancelled(error) { return }
            dialog = DialogRequest(kind: .alert,
                                   title: "Export presets",
                                   message: "Could not open the selected folder. \(error.localizedDescription)")
        }
    }

    func requestImportAllPresets() {
        importAllDestinationIsNewFolder = false
        importAllNewFolderName = ""
        importAllDestinationFolderName = nil
        isImportAllDestinationPresented = true
    }

    /// Sanitized/clamped typed name, then resolved against the library: an
    /// existing folder OWNS its casing, so "NICK" targets the "Nick" that is
    /// already there instead of making a second folder (iOS containers are
    /// case-sensitive, macOS ones are not — one rule for both).
    var importAllNewFolderResolvedName: String {
        let typed = String(PresetLibrary.sanitizedTypedName(importAllNewFolderName).prefix(30))
        return PresetLibrary.canonicalFolderName(for: typed) ?? typed
    }

    /// The typed name is an existing folder: the import ADDS to it (no
    /// creation), which the note says out loud.
    var importAllNewFolderTargetsExistingFolder: Bool {
        guard importAllDestinationIsNewFolder else { return false }
        let name = importAllNewFolderResolvedName
        return !name.isEmpty && PresetLibrary.folderExists(named: name)
    }

    /// The two reserved names: "Home" is the option above, "Factory" is the
    /// read-only bundle tree. Both would collide with a virtual folder row.
    private var importAllNewFolderReservedName: Bool {
        let name = importAllNewFolderResolvedName
        return name.caseInsensitiveCompare("Home") == .orderedSame
            || name.caseInsensitiveCompare("Factory") == .orderedSame
    }

    /// Inline note under the New Folder field (nil = nothing to say). Blocking
    /// only for a reserved name; the "already exists" one is INFORMATIVE — an
    /// import into an existing folder is a normal thing to want.
    var importAllNewFolderNote: String? {
        guard importAllDestinationIsNewFolder, !importAllNewFolderResolvedName.isEmpty else { return nil }
        if importAllNewFolderReservedName {
            return "\"\(importAllNewFolderResolvedName)\" is a reserved name."
        }
        if importAllNewFolderTargetsExistingFolder {
            return "\"\(importAllNewFolderResolvedName)\" already exists — presets will be added to it."
        }
        return nil
    }

    var importAllNewFolderNoteIsBlocking: Bool {
        importAllDestinationIsNewFolder && importAllNewFolderReservedName
    }

    var canConfirmImportAllDestination: Bool {
        guard importAllDestinationIsNewFolder else { return true }
        return !importAllNewFolderResolvedName.isEmpty && !importAllNewFolderReservedName
    }

    func cancelImportAllDestination() {
        isImportAllDestinationPresented = false
        importAllDestinationIsNewFolder = false
        importAllNewFolderName = ""
        importAllDestinationFolderName = nil
    }

    func confirmImportAllDestination() {
        guard canConfirmImportAllDestination else { return }
        importAllDestinationFolderName = importAllDestinationIsNewFolder
            ? importAllNewFolderResolvedName
            : nil
        isImportAllDestinationPresented = false
        isImportAllFolderPickerPresented = true
    }

    func requestImportOnePreset() {
        isImportOnePresetPickerPresented = true
    }

    func handleImportAllFolderPickerResult(_ result: Result<[URL], Error>) {
        isImportAllFolderPickerPresented = false
        let destinationFolderName = importAllDestinationFolderName
        importAllDestinationFolderName = nil

        switch result {
        case .success(let urls):
            guard let folderURL = urls.first else { return }
            do {
                let summary = try importAllPresets(fromFolder: folderURL,
                                                  into: destinationFolderName)
                dialog = DialogRequest(kind: .alert,
                                       title: "Import presets",
                                       message: importAllSuccessMessage(summary),
                                       prefersGlobalAccent: true)
            } catch {
                dialog = DialogRequest(kind: .alert,
                                       title: "Import presets",
                                       message: "Could not import presets. \(error.localizedDescription)")
            }
        case .failure(let error):
            if isUserCancelled(error) { return }
            dialog = DialogRequest(kind: .alert,
                                   title: "Import presets",
                                   message: "Could not open the selected folder. \(error.localizedDescription)")
        }
    }

    func handleImportOnePresetPickerResult(_ result: Result<[URL], Error>) {
        isImportOnePresetPickerPresented = false

        switch result {
        case .success(let urls):
            guard let fileURL = urls.first else { return }
            do {
                let summary = try importOnePreset(fromFile: fileURL)
                let loaded = loadImportedPresetFromLibrary(named: summary.finalName)
                dialog = DialogRequest(kind: .alert,
                                       title: "Import preset",
                                       message: importOneSuccessMessage(summary, loaded: loaded),
                                       prefersGlobalAccent: true)
            } catch {
                dialog = DialogRequest(kind: .alert,
                                       title: "Import preset",
                                       message: "Could not import preset. \(error.localizedDescription)")
            }
        case .failure(let error):
            if isUserCancelled(error) { return }
            dialog = DialogRequest(kind: .alert,
                                   title: "Import preset",
                                   message: "Could not open the selected file. \(error.localizedDescription)")
        }
    }

    /// Steps `backupPresets`: every library preset in "<picked>/Oxo Drums
    /// Presets/", each with its samples (`exportPresets`). The library's
    /// single-level folders are mirrored as
    /// subdirectories (same percent-encoded names as the library files, so a
    /// re-import restores the original folder names).
    private func exportAllPresets(atBaseFolder baseFolderURL: URL) throws -> ExportSummary {
        let secured = baseFolderURL.startAccessingSecurityScopedResource()
        defer {
            if secured {
                baseFolderURL.stopAccessingSecurityScopedResource()
            }
        }

        guard (try? baseFolderURL.checkResourceIsReachable()) == true else {
            throw NSError(domain: NSCocoaErrorDomain,
                          code: NSFileNoSuchFileError,
                          userInfo: [NSLocalizedDescriptionKey: "Selected folder no longer exists."])
        }

        let fm = FileManager.default
        let destinationURL = baseFolderURL
            .appendingPathComponent("Oxo Drums Presets", isDirectory: true)

        try fm.createDirectory(at: destinationURL, withIntermediateDirectories: true)

        var summary = ExportSummary()
        exportPresets(in: nil, to: destinationURL, into: &summary)

        for folderName in PresetLibrary.folderNames() {
            let folderDestinationURL = destinationURL.appendingPathComponent(
                PresetLibrary.exportFolderName(for: folderName), isDirectory: true)
            do {
                try fm.createDirectory(at: folderDestinationURL, withIntermediateDirectories: true)
            } catch {
                // One unusable subfolder: report its presets as failed and move
                // on to the next one.
                summary.failedCount += PresetLibrary.names(in: folderName).count
                continue
            }
            exportPresets(in: folderName, to: folderDestinationURL, into: &summary)
        }
        return summary
    }

    /// `nil` = the export failed; no hook (a plain Simple build) = the bytes.
    private func exportedPresetData(_ source: Data, folder: URL, to exportFolder: URL, name: String) -> Data? {
        guard let export = hostedExportDrumsPreset else { return source }
        return export((source, folder), exportFolder, name)
    }

    /// OXO DRUMS: a library preset only REFERENCES its samples, so each one
    /// goes out with them: copied into "<name>.samples" beside the exported
    /// file (`hostedExportDrumsPreset`; a consolidated save's layout), the
    /// library file untouched.
    private func exportPresets(in libraryFolderName: String?,
                               to destinationURL: URL,
                               into summary: inout ExportSummary) {
        let fm = FileManager.default
        for name in PresetLibrary.names(in: libraryFolderName) {
            // A preset that cannot be read (file just deleted, I/O error) or
            // cannot be written (name clash with a directory, full disk, access
            // revoked mid-run) is counted and skipped, never fatal.
            guard let fileURL = PresetLibrary.fileURL(named: name, in: libraryFolderName),
                  let source = try? Data(contentsOf: fileURL),
                  let data = exportedPresetData(source, folder: fileURL.deletingLastPathComponent(),
                                                to: destinationURL, name: name) else {
                summary.failedCount += 1
                continue
            }
            let targetURL = destinationURL.appendingPathComponent(PresetLibrary.exportFileName(for: name))
            if fm.fileExists(atPath: targetURL.path) {
                try? fm.removeItem(at: targetURL)
            }
            do {
                try data.write(to: targetURL, options: .atomic)
                summary.exportedCount += 1
            } catch {
                summary.failedCount += 1
            }
        }
    }

    /// `destinationFolderName` nil = the parent behaviour (root files into
    /// Home, one level of source subfolders mirrored as library folders).
    /// Non-nil = everything goes into that ONE new folder: the library is
    /// single-level, so a source tree is FLATTENED into it.
    private func importAllPresets(fromFolder folderURL: URL,
                                  into destinationFolderName: String?) throws -> ImportSummary {
        let secured = folderURL.startAccessingSecurityScopedResource()
        defer {
            if secured {
                folderURL.stopAccessingSecurityScopedResource()
            }
        }

        guard (try? folderURL.checkResourceIsReachable()) == true else {
            throw NSError(domain: NSCocoaErrorDomain,
                          code: NSFileNoSuchFileError,
                          userInfo: [NSLocalizedDescriptionKey: "Selected folder no longer exists."])
        }

        var sourceFolderURL = folderURL
        if presetJSONFiles(in: sourceFolderURL).isEmpty {
            let fallback = folderURL.appendingPathComponent("Oxo Drums Presets", isDirectory: true)
            if (try? fallback.checkResourceIsReachable()) == true {
                sourceFolderURL = fallback
            }
        }

        var summary = ImportSummary()
        // Import never overwrites (a clashing name gets a "(imported)" suffix),
        // so every success adds one file: the room left in the library is a
        // plain budget counted down across folders. Counted ONCE — recounting
        // per file would list every directory again.
        var budget = max(0, PresetLibrary.maxPresetCount - PresetLibrary.totalPresetCount())

        if let destinationFolderName {
            // ONE importPresetFiles call for the whole flattened pack: it
            // carries the running name list, so two subfolders holding the
            // same preset name still get distinct "(imported)" names.
            let files = presetJSONFilesFlattened(in: sourceFolderURL)
            guard !files.isEmpty else { return summary }
            // Out of room: no point creating the folder, just report the files.
            guard budget > 0 else {
                summary.overflowCount += files.count
                return summary
            }
            if !PresetLibrary.folderExists(named: destinationFolderName) {
                guard PresetLibrary.createFolder(named: destinationFolderName) else {
                    summary.failedCount += files.count
                    return summary
                }
                summary.createdFolderCount += 1
            }
            let canonicalName = PresetLibrary.canonicalFolderName(for: destinationFolderName)
                ?? destinationFolderName
            importPresetFiles(files, into: canonicalName, budget: &budget, summary: &summary)
            return summary
        }

        importPresetFiles(presetJSONFiles(in: sourceFolderURL),
                          into: nil, budget: &budget, summary: &summary)

        // One level of subdirectories mirrors the library's single-level
        // folders; anything nested deeper is flattened INTO that folder.
        for subfolderURL in subfolderURLs(in: sourceFolderURL) {
            let files = presetJSONFilesFlattened(in: subfolderURL)
            guard !files.isEmpty else { continue }

            let rawName = subfolderURL.lastPathComponent
            let decodedName = (rawName.removingPercentEncoding ?? rawName)
                .trimmingCharacters(in: .whitespacesAndNewlines)
            guard !decodedName.isEmpty else { continue }
            let name = String(decodedName.prefix(30))

            // Out of room: no point creating the folder, just report the files.
            guard budget > 0 else {
                summary.overflowCount += files.count
                continue
            }

            if !PresetLibrary.folderExists(named: name) {
                guard PresetLibrary.createFolder(named: name) else {
                    summary.failedCount += files.count
                    continue
                }
                summary.createdFolderCount += 1
            }
            let canonicalName = PresetLibrary.canonicalFolderName(for: name) ?? name
            importPresetFiles(files, into: canonicalName, budget: &budget, summary: &summary)
        }

        return summary
    }

    private func importPresetFiles(_ fileURLs: [URL],
                                   into folderName: String?,
                                   budget: inout Int,
                                   summary: inout ImportSummary) {
        var existingNames = PresetLibrary.names(in: folderName)
        for fileURL in fileURLs {
            guard budget > 0 else {
                summary.overflowCount += 1
                continue
            }
            // An unreadable source file or a failed library write is counted
            // (`failedCount`) and the batch carries on; only `nil` — the file is
            // not preset JSON at all — counts as a skip.
            do {
                guard let result = try importPresetFile(fileURL,
                                                        into: folderName,
                                                        existingNames: &existingNames) else {
                    summary.skippedCount += 1
                    continue
                }
                summary.importedCount += 1
                budget -= 1
                if result.wasRenamed {
                    summary.renamedCount += 1
                }
                summary.samplesRestored += result.samplesRestored
            } catch {
                summary.failedCount += 1
            }
        }
    }

    private func importOnePreset(fromFile fileURL: URL) throws -> ImportOneSummary {
        let secured = fileURL.startAccessingSecurityScopedResource()
        defer {
            if secured {
                fileURL.stopAccessingSecurityScopedResource()
            }
        }

        guard (try? fileURL.checkResourceIsReachable()) == true else {
            throw NSError(domain: NSCocoaErrorDomain,
                          code: NSFileNoSuchFileError,
                          userInfo: [NSLocalizedDescriptionKey: "Selected file no longer exists."])
        }

        var existingNames = PresetLibrary.names()
        guard let result = try importPresetFile(fileURL,
                                                into: nil,
                                                existingNames: &existingNames,
                                                failOnInvalidJSON: true) else {
            throw NSError(domain: NSCocoaErrorDomain,
                          code: NSFileReadCorruptFileError,
                          userInfo: [NSLocalizedDescriptionKey: "Selected file is not a valid Oxo Drums preset."])
        }
        return result
    }

    /// "Import one preset" is an immediate take-over action: once the file is
    /// in the library, load it right away so the user hears/sees it at once.
    private func loadImportedPresetFromLibrary(named name: String) -> Bool {
        // The file's folder is the `$PRESET` root of its sample refs.
        guard let fileURL = PresetLibrary.fileURL(named: name, in: nil),
              let data = try? Data(contentsOf: fileURL),
              loadPresetOutcome(from: data, preserveLiveInputConfig: true, fileURL: fileURL) == .success else {
            return false
        }
        preset.presetName = name
        currentPresetName = name
        currentPresetFolderName = nil
        currentPresetFactoryPath = nil
        return true
    }

    /// OXO DRUMS: one `.oxd` into the library. Its samples (refs hanging from
    /// the SOURCE file's folder, e.g. an export's "<name>.samples") are
    /// copied into "<final name>.samples" beside the library file and the
    /// refs re-pointed there (the export seam, run from the source folder
    /// into the library one), so a renamed import keeps its samples.
    private func importPresetFile(_ fileURL: URL,
                                  into folderName: String?,
                                  existingNames: inout [String],
                                  failOnInvalidJSON: Bool = false) throws -> ImportOneSummary? {
        guard DrumsStore.documentFileKind(of: fileURL) == .preset else {
            if failOnInvalidJSON { throw Self.importError("Not an Oxo Drums preset (.\(DrumsStore.presetFileExtension)).") }
            return nil
        }
        let data = try Data(contentsOf: fileURL)
        let probe = try? JSONDecoder().decode(SampleDocumentTag.Probe.self, from: data)
        guard probe?.format == DrumsStore.presetFormat else {
            if failOnInvalidJSON { throw Self.importError("Selected file is not a valid Oxo Drums preset.") }
            return nil
        }
        if let version = probe?.version, version > DrumsStore.documentVersion {
            if failOnInvalidJSON {
                throw Self.importError("This preset was created with a newer version of Oxo Drums (file format \"\(version)\") and can't be imported by this version. Please update the app to import it.")
            }
            return nil
        }

        let rawStem = (fileURL.lastPathComponent as NSString).deletingPathExtension
        let decodedStem = rawStem.removingPercentEncoding ?? rawStem
        let fallback = "Imported preset"
        let baseName = decodedStem.trimmingCharacters(in: .whitespacesAndNewlines)
        let desiredName = baseName.isEmpty ? fallback : String(baseName.prefix(30))
        let finalName = resolvedImportName(for: desiredName, existingNames: existingNames)
        guard let targetURL = PresetLibrary.saveFileURL(for: finalName, in: folderName) else {
            throw Self.importError("Could not write \"\(finalName)\" to the library.")
        }
        guard let presetData = exportedPresetData(data, folder: fileURL.deletingLastPathComponent(),
                                                  to: targetURL.deletingLastPathComponent(), name: finalName) else {
            throw Self.importError("Selected file is not a valid Oxo Drums preset.")
        }
        guard PresetLibrary.save(finalName, in: folderName, data: presetData) else {
            throw Self.importError("Could not write \"\(finalName)\" to the library.")
        }
        existingNames.append(finalName)
        return ImportOneSummary(finalName: finalName,
                                wasRenamed: finalName.caseInsensitiveCompare(desiredName) != .orderedSame,
                                samplesRestored: Self.fileCount(in: PresetLibrary.consolidatedSamplesFolderURL(for: targetURL)))
    }

    private static func importError(_ message: String) -> NSError {
        NSError(domain: NSCocoaErrorDomain, code: NSFileReadCorruptFileError,
                userInfo: [NSLocalizedDescriptionKey: message])
    }

    private static func fileCount(in folderURL: URL) -> Int {
        guard let enumerator = FileManager.default.enumerator(at: folderURL, includingPropertiesForKeys: [.isRegularFileKey],
                                                              options: [.skipsHiddenFiles]) else { return 0 }
        return enumerator.compactMap { $0 as? URL }
            .filter { (try? $0.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile) == true }
            .count
    }

    private func exportSuccessMessage(_ summary: ExportSummary) -> String {
        if summary.exportedCount == 0 && summary.failedCount == 0 {
            return "No presets to export yet."
        }
        let label = summary.exportedCount == 1 ? "preset" : "presets"
        var lines = ["Exported \(summary.exportedCount) \(label), "
            + "each with its samples in \"<preset name>.samples\"."]
        if summary.failedCount > 0 {
            let failedLabel = summary.failedCount == 1 ? "preset" : "presets"
            lines.append("\(summary.failedCount) \(failedLabel) could not be written.")
        }
        return lines.joined(separator: "\n")
    }

    private func importAllSuccessMessage(_ summary: ImportSummary) -> String {
        if summary.importedCount == 0 && summary.skippedCount == 0
            && summary.failedCount == 0 && summary.overflowCount == 0 {
            return "No .\(DrumsStore.presetFileExtension) presets found."
        }

        let importedLabel = summary.importedCount == 1 ? "preset" : "presets"
        var lines = ["Imported \(summary.importedCount) \(importedLabel)."]
        if summary.createdFolderCount > 0 {
            let folderLabel = summary.createdFolderCount == 1 ? "folder" : "folders"
            lines.append("Created \(summary.createdFolderCount) \(folderLabel).")
        }
        if summary.renamedCount > 0 {
            let renamedLabel = summary.renamedCount == 1 ? "preset" : "preset"
            lines.append("Renamed \(summary.renamedCount) \(renamedLabel) to avoid duplicates.")
        }
        if summary.skippedCount > 0 {
            let skippedLabel = summary.skippedCount == 1 ? "file" : "files"
            lines.append("Skipped \(summary.skippedCount) invalid \(skippedLabel).")
        }
        if summary.failedCount > 0 {
            let failedLabel = summary.failedCount == 1 ? "file" : "files"
            lines.append("\(summary.failedCount) \(failedLabel) could not be read or written.")
        }
        if summary.overflowCount > 0 {
            let overflowLabel = summary.overflowCount == 1 ? "preset" : "presets"
            lines.append("Library full (max \(PresetLibrary.maxPresetCount)): "
                + "\(summary.overflowCount) \(overflowLabel) not imported.")
        }
        if summary.samplesRestored > 0 {
            let sampleLabel = summary.samplesRestored == 1 ? "file" : "files"
            lines.append("Restored \(summary.samplesRestored) sample \(sampleLabel).")
        }
        return lines.joined(separator: "\n")
    }

    private func importOneSuccessMessage(_ summary: ImportOneSummary, loaded: Bool) -> String {
        var lines: [String]
        if summary.wasRenamed {
            lines = ["Preset imported as \"\(summary.finalName)\" (name already existed)."]
        } else {
            lines = ["Preset \"\(summary.finalName)\" imported."]
        }
        if loaded {
            lines.append("Loaded now.")
        } else {
            lines.append("Imported, but could not be loaded.")
        }
        if summary.samplesRestored > 0 {
            let sampleLabel = summary.samplesRestored == 1 ? "file" : "files"
            lines.append("Restored \(summary.samplesRestored) sample \(sampleLabel).")
        }
        return lines.joined(separator: "\n")
    }

    private func resolvedImportName(for name: String, existingNames: [String]) -> String {
        if !containsPresetName(name, in: existingNames) {
            return name
        }

        let suffix = " (imported)"
        let base = String(name.prefix(max(0, 30 - suffix.count))).trimmingCharacters(in: .whitespaces)
        let firstCandidate = "\(base)\(suffix)"
        if !containsPresetName(firstCandidate, in: existingNames) {
            return firstCandidate
        }

        var n = 2
        while true {
            let numberedSuffix = " (imported \(n))"
            let numberedBase = String(name.prefix(max(0, 30 - numberedSuffix.count))).trimmingCharacters(in: .whitespaces)
            let candidate = "\(numberedBase)\(numberedSuffix)"
            if !containsPresetName(candidate, in: existingNames) {
                return candidate
            }
            n += 1
        }
    }

    private func containsPresetName(_ name: String, in existingNames: [String]) -> Bool {
        existingNames.contains { $0.caseInsensitiveCompare(name) == .orderedSame }
    }

    private func presetJSONFiles(in folderURL: URL) -> [URL] {
        let urls = (try? FileManager.default.contentsOfDirectory(
            at: folderURL,
            includingPropertiesForKeys: nil,
            options: [.skipsHiddenFiles]
        )) ?? []
        return urls
            .filter { DrumsStore.documentFileKind(of: $0) == .preset }
            .sorted { $0.lastPathComponent.localizedCaseInsensitiveCompare($1.lastPathComponent) == .orderedAscending }
    }

    /// Every preset JSON at or under `folderURL`. The library is single-level,
    /// so a deeper source tree can only be FLATTENED: whatever the nesting, the
    /// files land in the one library folder the caller picked. Without this the
    /// deep files were silently dropped — not imported, not even reported.
    /// Depth-capped: a symlinked directory can otherwise loop forever.
    private func presetJSONFilesFlattened(in folderURL: URL, depth: Int = 0) -> [URL] {
        guard depth <= 8 else { return [] }
        return presetJSONFiles(in: folderURL)
            + subfolderURLs(in: folderURL).flatMap {
                presetJSONFilesFlattened(in: $0, depth: depth + 1)
            }
    }

    private func subfolderURLs(in folderURL: URL) -> [URL] {
        let urls = (try? FileManager.default.contentsOfDirectory(
            at: folderURL,
            includingPropertiesForKeys: [.isDirectoryKey],
            options: [.skipsHiddenFiles]
        )) ?? []
        return urls
            .filter { (try? $0.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) ?? false }
            // A preset's "<name>.samples" travels with it, not a folder to import.
            .filter { !PresetLibrary.isConsolidatedSamplesFolderName($0.lastPathComponent) }
            .sorted { $0.lastPathComponent.localizedCaseInsensitiveCompare($1.lastPathComponent) == .orderedAscending }
    }

    private func isUserCancelled(_ error: Error) -> Bool {
        let ns = error as NSError
        return ns.domain == NSCocoaErrorDomain && ns.code == NSUserCancelledError
    }

    // MARK: - Host restore

    // Called by the AU after fullState restore (engine already up to date).
    // `preserveLiveInputConfig` splits the two natures of the REC fields:
    // a host session restore (default) APPLIES them — reopening AUM must
    // bring back live input and MONITOR exactly — while a document load
    // (library/factory/import/initialize) passes true and keeps the live
    // values: a preset must never flip live input or move MONITOR.
    func loadPreset(_ restored: SamplePreset,
                    preservePresentedDialogs: Bool = false,
                    preserveLiveInputConfig: Bool = false,
                    resetHistory: Bool = true) {
        cancelCopyMode()
        endAllSlotPreviews()
        endAllSlotCaptures()
        endSlotMutePaint()
        resetSlotMIDIActivity()
        resetSlotControlModulation()
        hostedResetPitchBend?()
        // The routing bypass is a "hear everything for a sec" helper, so it
        // never survives a document replacement: whatever comes in gets heard
        // the way it was saved, and a forgotten bypass cannot make a later
        // preset sound wrong.
        if bypassIndividualOutputs {
            bypassIndividualOutputs = false
            hostedSetBypassIndividualOutputs?(false)
        }
        if !preservePresentedDialogs {
            isLoadDialogPresented = false
            isPresetDialogPresented = false
            isWaveformDialogPresented = false
            waveformAuditionPlaying = false
            waveformAuditionStartedAt = nil
            hostedEndAudition?()
            hostedEndWaveformAudition?()
            dialog = nil
            dropdown = nil
            isAboutPresented = false
        }
        preset = preserveLiveInputConfig ? withLiveInputConfig(restored) : restored
        if recInputMode == .off {
            recInputMeterDb = -96
        }
        pushHostedInputConfig()
        // Theme is SESSION state like the REC values: only a host restore
        // (not a library / factory / import load) may change the look.
        if !preserveLiveInputConfig {
            applySessionTheme(restored.themeId)
        }
        preset.themeId = knobThemeId
        // The document no longer comes from a known library file (host restore,
        // initialize, ...). Callers that DO load/save a file re-set this right
        // after. Without it a stale name keeps a wrong row selected in the
        // preset dialog (e.g. the startup "Default" after a host restore).
        currentPresetName = ""
        currentPresetFolderName = nil
        currentPresetFactoryPath = nil
        if resetHistory {
            undoStack.removeAll()
            redoStack.removeAll()
            lastEditDate = .distantPast
        }
        if selectedSlotIndex >= SamplePreset.slotCount {
            selectedSlotIndex = 0
        }
        if resetHistory {
            // SAMPLE-ERA: this half just dropped its history, so the coordinator's
            // merged timeline has to drop with it.
            drumsDidReplaceDocument?()
        }
        if hostedPreservedStateBlob != nil {
            presentHostedPreservedStateDialog()
        }
    }

    // MARK: - Hosted-state preservation (forward compatibility)

    /// Set when a hosted state restore (AUv3 `fullState` / VST3 `setState`)
    /// could not be decoded — typically a project saved by a NEWER app
    /// version. While non-nil, the hosted adapters echo this original blob
    /// back to the host on save instead of the current document, so the
    /// newer-version data is never silently overwritten. Combined-document
    /// level (the whole wrapper blob), mirroring oxo_steps' machinery.
    private(set) var hostedPreservedStateBlob: Data? = nil

    /// Hosted adapters set this to resume persisting the current document
    /// after the user explicitly confirms the overwrite (VST3 uses it to
    /// re-push its blob; the AU clears its own preserved copy).
    @ObservationIgnored var hostedPreservedStateOverwriteConfirmed: (() -> Void)?

    private var hostedPreservedStateOutcome: PresetLoadOutcome = .corruptData

    /// Called by the hosted adapters when restoring host state fails: keeps
    /// the undecodable blob for echo-back and tells the user what happened.
    func handleHostedStateRestoreFailure(blob: Data, outcome: PresetLoadOutcome) {
        hostedPreservedStateBlob = blob
        hostedPreservedStateOutcome = outcome
        presentHostedPreservedStateDialog()
    }

    /// A later hosted restore that DID decode supersedes the preserved blob.
    func clearHostedPreservedState() {
        hostedPreservedStateBlob = nil
    }

    /// Shown on the failed restore, and again whenever the document is
    /// replaced (preset load / initialize) while preserve mode is active —
    /// `loadPreset(_:)` clears `dialog`, and the user needs to know their new
    /// document will NOT be saved into the host project until they confirm.
    func presentHostedPreservedStateDialog() {
        let message: String
        switch hostedPreservedStateOutcome {
        case .unsupportedVersion(let version):
            message = "This project was saved with a newer version of Oxo Drums (file format \"\(version)\") and can't be loaded by this version. "
                + "Its data is preserved: saving the project will keep it unchanged. "
                + "Please update Oxo Drums to load it."
        default:
            message = "The preset stored in this project could not be read. "
                + "Its data is preserved: saving the project will keep it unchanged. "
                + "You can replace it with the current state."
        }
        dialog = DialogRequest(kind: .confirm,
                               title: "Preset not loaded",
                               message: message,
                               confirmLabel: "Replace",
                               cancelLabel: "Keep",
                               prefersGlobalAccent: true,
                               onConfirm: { [weak self] _ in
                                   self?.confirmHostedPreservedStateOverwrite()
                               })
    }

    private func confirmHostedPreservedStateOverwrite() {
        hostedPreservedStateBlob = nil
        hostedPreservedStateOverwriteConfirmed?()
    }

    private func syncEngine() {
        hostedAdoptPreset?(preset)
    }

    // MARK: - LOAD dialog

    // MARK: - Waveform dialog

    func openWaveformDialog() {
        cancelCopyMode()
        closeLoadDialog()
        closePresetDialog()
        waveformAuditionPlaying = false
        waveformAuditionStartedAt = nil
        isWaveformDialogPresented = true
    }

    func closeWaveformDialog() {
        endWaveformAudition()
        isWaveformDialogPresented = false
    }

    func selectedSlotWaveformBounds() -> (totalLength: Int, start: Int, end: Int) {
        normalizedSampleBounds(for: selectedSlot)
    }

    func setWaveformSingleCycleIndex(_ index: Int) {
        setWaveformSingleCycleOption(
            SampleSlot.singleCycleOptions[index.clamped(to: 0...(SampleSlot.singleCycleOptions.count - 1))])
    }

    /// "Current (N)": locks the trim's present length, the trim itself stays.
    func lockWaveformTrimLength() {
        let bounds = normalizedSampleBounds(for: selectedSlot)
        let length = bounds.end - bounds.start
        guard length > 0 else { return }
        setWaveformSingleCycleOption(SampleSlot.freeLockOption(length: length))
    }

    private func setWaveformSingleCycleOption(_ next: Int) {
        guard next != selectedSlot.sampleSingleCycleSmpl else { return }
        // Entering wavetable mode snaps the current TRIM START to the nearest
        // whole wave in the same undo step as the mode change (a file shorter
        // than one cycle has no wave: the trim is left alone). A free length
        // lock has no grid: nothing moves.
        let start = normalizedSampleBounds(for: selectedSlot).start
        editSelectedSlot { slot in
            slot.sampleSingleCycleSmpl = next
            let cycle = slot.singleCycleSmpl
            if cycle > 0 {
                slot.setTrimToWave(Int((Double(start) / Double(cycle)).rounded()))
            }
        }
    }

    /// Wavetable mode: a raw TRIM START drag lands on the nearest whole wave
    /// (TRIM END = START + cycle).
    private func setSelectedSlotSingleCycleStart(_ value: Int) {
        let cycle = waveformSingleCycleLength
        guard cycle > 0 else { return }
        setSelectedSlotWaveIndex(Int((Double(value) / Double(cycle)).rounded()))
    }

    /// POSITION knob / mapped CC mirror: trim onto wave `index` (0-based).
    /// One undo step per sweep (time-coalesced like every knob).
    func setSelectedSlotWaveIndex(_ index: Int) {
        var slot = selectedSlot
        guard slot.setTrimToWave(index) else { return }
        editSelectedSlot { $0 = slot }
    }

    /// Free length lock: START lands where dragged (clamped so END fits),
    /// END follows at START + lock. One undo step per sweep.
    private func setSelectedSlotLockedTrimStart(_ value: Int) {
        var slot = selectedSlot
        guard slot.setLockedTrimStart(value) else { return }
        editSelectedSlot { $0 = slot }
    }

    func setSelectedSlotSampleStartSmpl(_ value: Int) {
        if waveformSingleCycleLength > 0 {
            setSelectedSlotSingleCycleStart(value)
            return
        }
        if waveformLockedTrimLength > 0 {
            setSelectedSlotLockedTrimStart(value)
            return
        }
        let bounds = normalizedSampleBounds(for: selectedSlot)
        guard bounds.totalLength > 0 else { return }
        let maxStart = max(0, bounds.end - 1)
        let next = value.clamped(to: 0...maxStart)
        guard next != bounds.start else { return }

        editSelectedSlot { slot in
            slot.sampleStartSmpl = next
            if slot.sampleEndSmpl <= slot.sampleStartSmpl {
                slot.sampleEndSmpl = min(bounds.totalLength, slot.sampleStartSmpl + 1)
            }
        }
    }

    func setSelectedSlotSampleEndSmpl(_ value: Int) {
        if waveformSingleCycleLength > 0 {
            setSelectedSlotSingleCycleStart(value - waveformSingleCycleLength)
            return
        }
        if waveformLockedTrimLength > 0 {
            setSelectedSlotLockedTrimStart(value - waveformLockedTrimLength)
            return
        }
        let bounds = normalizedSampleBounds(for: selectedSlot)
        guard bounds.totalLength > 0 else { return }
        let minEnd = min(bounds.totalLength, bounds.start + 1)
        let next = value.clamped(to: minEnd...bounds.totalLength)
        guard next != bounds.end else { return }

        editSelectedSlot { slot in
            slot.sampleEndSmpl = next
            if slot.sampleStartSmpl >= slot.sampleEndSmpl {
                slot.sampleStartSmpl = max(0, slot.sampleEndSmpl - 1)
            }
        }
    }

    func setSelectedSlotSampleStartSmplSilently(_ value: Int) {
        let bounds = normalizedSampleBounds(for: selectedSlot)
        guard bounds.totalLength > 0 else { return }
        if waveformSingleCycleLength > 0 {
            let cycle = waveformSingleCycleLength
            let waveCount = selectedSlot.waveCount
            let maxStart = max(0, bounds.totalLength - cycle)
            let clamped = value.clamped(to: 0...maxStart)
            let wave = waveCount > 0 ? Int((Double(clamped) / Double(cycle)).rounded()).clamped(to: 0...(waveCount - 1)) : 0
            let nextStart = wave * cycle
            preset.slot.sampleStartSmpl = nextStart
            preset.slot.sampleEndSmpl = nextStart + cycle
            return
        }
        if waveformLockedTrimLength > 0 {
            let lockLen = min(waveformLockedTrimLength, bounds.totalLength)
            let nextStart = value.clamped(to: 0...max(0, bounds.totalLength - lockLen))
            preset.slot.sampleStartSmpl = nextStart
            preset.slot.sampleEndSmpl = nextStart + lockLen
            return
        }
        let maxStart = max(0, bounds.end - 1)
        let next = value.clamped(to: 0...maxStart)
        preset.slot.sampleStartSmpl = next
        if preset.slot.sampleEndSmpl <= next {
            preset.slot.sampleEndSmpl = min(bounds.totalLength, next + 1)
        }
    }

    func setSelectedSlotSampleEndSmplSilently(_ value: Int) {
        let bounds = normalizedSampleBounds(for: selectedSlot)
        guard bounds.totalLength > 0 else { return }
        if waveformSingleCycleLength > 0 {
            setSelectedSlotSampleStartSmplSilently(value - waveformSingleCycleLength)
            return
        }
        if waveformLockedTrimLength > 0 {
            setSelectedSlotSampleStartSmplSilently(value - waveformLockedTrimLength)
            return
        }
        let minEnd = min(bounds.totalLength, bounds.start + 1)
        let next = value.clamped(to: minEnd...bounds.totalLength)
        preset.slot.sampleEndSmpl = next
        if preset.slot.sampleStartSmpl >= next {
            preset.slot.sampleStartSmpl = max(0, next - 1)
        }
    }

    func setSelectedSlotSampleOffset(_ keyPath: WritableKeyPath<SampleSlot, Int>, to value: Int) {
        guard preset.slot[keyPath: keyPath] != value else { return }
        editSelectedSlot { slot in
            slot[keyPath: keyPath] = value
        }
    }

    func setSelectedSlotSampleGainDb(_ value: Int) {
        let next = value.clamped(to: -12...12)
        guard preset.slot.sampleGainDb != next else { return }
        editSelectedSlot { slot in
            slot.sampleGainDb = next
        }
    }

    func setSelectedSlotDisplayFileName(_ value: String) {
        let next = Self.normalizedDisplayFileName(value)
        guard preset.slot.displayFileName != next else { return }
        editSelectedSlot { slot in
            slot.displayFileName = next
        }
    }

    /// Rename dialog for the sample name under the waveform strip. OXO DRUMS:
    /// "Rename pad too" (user pref, missing = ON) gives the selected pad the
    /// sample's new name as well (the name shown, so a cleared field = the
    /// file name for both).
    func requestRenameSelectedSample() {
        guard !selectedSlot.isEmpty else { return }
        var request = DialogRequest(
            kind: .prompt,
            title: "Rename sample",
            placeholder: "Sample name",
            initialText: selectedSlot.cosmeticFileName,
            prefersGlobalAccent: true) { [weak self] name in
                self?.setSelectedSlotDisplayFileName(name)
            }
        if hostedRenameSelectedPad != nil {
            request.checkbox = DialogRequest.Checkbox(label: "Rename pad too", initial: Self.persistedRenamePadWithSample()) { [weak self] name, renamePad in
                guard let self else { return }
                OxoStorage.sharedDefaults.set(renamePad, forKey: Self.renamePadWithSampleDefaultsKey)
                setSelectedSlotDisplayFileName(name)
                if renamePad { hostedRenameSelectedPad?(selectedSlot.cosmeticFileName) }
            }
        }
        dialog = request
    }

    private static let renamePadWithSampleDefaultsKey = "rename_pad_with_sample"
    private static func persistedRenamePadWithSample() -> Bool {
        let defaults = OxoStorage.sharedDefaults
        return defaults.object(forKey: renamePadWithSampleDefaultsKey) == nil || defaults.bool(forKey: renamePadWithSampleDefaultsKey)
    }

    func beginWaveformAudition() {
        let bounds = normalizedSampleBounds(for: selectedSlot)
        guard bounds.totalLength > 0 else { return }
        waveformAuditionPlaying = true
        waveformAuditionStartedAt = Date()
        hostedBeginWaveformAudition?(
            selectedSlotIndex,
            bounds.start,
            bounds.end,
            selectedSlot.sampleGainDb)
    }

    func endWaveformAudition() {
        guard waveformAuditionPlaying else { return }
        waveformAuditionPlaying = false
        waveformAuditionStartedAt = nil
        hostedEndWaveformAudition?()
    }

    // Pure data transformation on the embedded sample (the slot owns its
    // copy, so trimming can never affect another slot or preset). No confirm
    // dialog (undo covers it, like the LOFI buttons). Undoable like any
    // other slot edit; syncEngine reloads the kernel (sampleID changed).
    func trimSelectedSlotToBounds() {
        endWaveformAudition()
        let bounds = normalizedSampleBounds(for: selectedSlot)
        guard bounds.totalLength > 0 else { return }
        // Markers on the whole file: nothing to cut (no undo step).
        guard bounds.start > 0 || bounds.end < bounds.totalLength else { return }
        guard let data = selectedSlot.sampleData,
              let decoded = SampleWaveCodec.decode(data) else {
            dialog = DialogRequest(
                kind: .alert,
                title: "Trim failed",
                message: "Could not trim the selected sample.")
            return
        }

        // Bounds are FRAMES; the buffer is interleaved (frames * channels).
        let channels = max(decoded.channels, 1)
        let total = decoded.samples.count / channels
        let start = bounds.start.clamped(to: 0...max(total - 1, 0))
        let end = bounds.end.clamped(to: min(start + 1, total)...total)
        guard end > start else { return }
        let trimmed = Array(decoded.samples[(start * channels)..<(end * channels)])
        let trimmedData = SampleWaveCodec.wavData(samples: trimmed, sampleRate: decoded.sampleRate, channels: channels)
        let trimmedFrames = end - start

        editSelectedSlot { slot in
            slot.sampleData = trimmedData
            slot.sampleID = UUID().uuidString
            slot.sampleLengthSmpl = trimmedFrames
            slot.sampleStartSmpl = 0
            slot.sampleEndSmpl = trimmedFrames
            // START/END/LOOP are KEPT (same rule as loading a sample into a
            // slot): they are permille of the usable portion, so they stay
            // the same proportions of the trimmed audio. Only the absolute
            // fine-tune offsets reset — they were nudges against the old
            // sample positions, which the crop just shifted.
            slot.sampleStartOffsetSmpl = 0
            slot.sampleEndOffsetSmpl = 0
            slot.sampleLoopOffsetSmpl = 0
            if slot.singleCycleSmpl > trimmedFrames || slot.lockedTrimLengthSmpl > trimmedFrames {
                slot.sampleSingleCycleSmpl = 0
            }
        }
    }

    // MARK: Audio editor (EDIT)

    /// The full-size destructive editor (AudioEditorView). One model for
    /// the store's lifetime; `openAudioEditor` reloads it from the slot, so
    /// its own undo history lives for one editing session.
    let audioEditor = AudioEditorModel()
    private(set) var isAudioEditorPresented = false

    /// Opens on the slot's audio; the TRIM markers become the initial
    /// selection when they do not span the whole file (Trim in the editor =
    /// the old TRIM button), the cursor sits at the trim start.
    func openAudioEditor() {
        endWaveformAudition()
        stopAudioEditorPreview()
        guard let data = selectedSlot.sampleData,
              let decoded = SampleWaveCodec.decode(data),
              !decoded.samples.isEmpty else { return }
        let bounds = normalizedSampleBounds(for: selectedSlot)
        let wholeFile = bounds.start == 0 && bounds.end == bounds.totalLength
        audioEditor.load(
            AudioEditorBuffer(samples: decoded.samples, channels: decoded.channels, sampleRate: decoded.sampleRate),
            selection: wholeFile ? nil : bounds.start..<bounds.end,
            cursor: bounds.start)
        audioEditor.onAudioChanged = { [weak self] buffer, change in self?.applyAudioEditorBuffer(buffer, change) }
        audioEditor.onClose = { [weak self] in self?.closeAudioEditor() }
        audioEditor.onDragExport = { [weak self] range in self?.exportAudioEditorRangeForDrag(range) }
        audioEditor.midiCaptureEnabled = audioEditorMidiCaptureEnabled
        audioEditor.onMidiCaptureChanged = { [weak self] enabled in self?.setAudioEditorMidiCaptureEnabled(enabled) }
        audioEditor.loopEnabled = audioEditorLoopEnabled
        audioEditor.onLoopChanged = { [weak self] enabled in self?.setAudioEditorLoopEnabled(enabled) }
        audioEditor.onPreviewChanged = { [weak self] playing in self?.setAudioEditorPreview(playing) }
        audioEditor.onSpectralPreview = { [weak self] buffer in self?.previewAudioEditorBuffer(buffer) }
        if audioEditor.settingsDefaults == nil { audioEditor.settingsDefaults = Self.appGroupDefaults }
        audioEditorPreviewBase = nil
        isAudioEditorPresented = true
    }

    func closeAudioEditor() {
        stopAudioEditorPreview()
        isAudioEditorPresented = false
    }

    /// OXO DRUMS: the panel's slot now holds other audio (another pad /
    /// layer selected, a load, undo, a host restore): an open editor reloads
    /// on it, or closes on an empty pad (Windows `SyncAudioEditorToSlot`).
    func syncAudioEditorToSlot() {
        guard isAudioEditorPresented else { return }
        closeAudioEditor()
        openAudioEditor()
    }

    // MARK: EQ dialog

    /// The full-canvas 4-band EQ (EqView). One model for the store's
    /// lifetime; `openEq` reloads it from the slot, so its own undo history
    /// lives for one session. Every EQ edit is ALSO one step of the plugin's
    /// undo (`editSelectedSlot`), like the audio editor's.
    let eqEditor = EqModel()
    private(set) var isEqPresented = false

    func openEq() {
        eqEditor.load(selectedSlot.eq)
        eqEditor.onSettingsChanged = { [weak self] settings in self?.applyEqSettings(settings) }
        eqEditor.onClose = { [weak self] in self?.closeEq() }
        seedEqAnalyzer(eqEditor)
        isEqPresented = true
    }

    func closeEq() {
        isEqPresented = false
    }

    /// Analyzer IN / OUT are user preferences (all instances), seeded into
    /// the model on open and heard back from it. Missing = ON.
    private static let eqAnalyzerInKey = "eq_analyzer_in"
    private static let eqAnalyzerOutKey = "eq_analyzer_out"

    /// `model` = this store's EQ, or OXO DRUMS' track EQ (same preferences).
    func seedEqAnalyzer(_ model: EqModel) {
        model.analyzerIn = OxoStorage.sharedDefaults.object(forKey: Self.eqAnalyzerInKey) as? Bool ?? true
        model.analyzerOut = OxoStorage.sharedDefaults.object(forKey: Self.eqAnalyzerOutKey) as? Bool ?? true
        model.onAnalyzerChanged = { inOn, outOn in
            Self.appGroupDefaults.set(inOn, forKey: Self.eqAnalyzerInKey)
            Self.appGroupDefaults.set(outOn, forKey: Self.eqAnalyzerOutKey)
        }
        if let rate = hostedHostSampleRate?() { model.sampleRate = rate }
    }

    /// 30 Hz poll (both hosts): feeds the dialog's analyzer while it is up
    /// and shows a trace; nothing is read (so nothing is captured) otherwise.
    /// Also hands the dialog the EQ LFO's position while the LFO runs.
    @ObservationIgnored private var eqAnalyzerScratch = [Float](repeating: 0, count: EqAnalyzer.fftSize)

    func pollEqAnalyzer() {
        guard isEqPresented else { return }
        feedEqAnalyzer(eqEditor)
    }

    /// One poll tick into an open EQ `model` (this store's, or OXO DRUMS'
    /// track EQ: the engine's tap follows whichever the host aimed it at).
    func feedEqAnalyzer(_ model: EqModel) {
        model.refreshPasteAvailability()
        let lfoOctaves = model.settings.lfoDepth > 0 ? (hostedEqLfoOctaves?() ?? 0) : 0
        if lfoOctaves != model.lfoOctaves { model.lfoOctaves = lfoOctaves }
        guard model.analyzerIn || model.analyzerOut,
              let read = hostedReadAnalyzer else { return }
        let count = eqAnalyzerScratch.count
        for (point, wanted) in [(0, model.analyzerIn), (1, model.analyzerOut)] where wanted {
            let written = eqAnalyzerScratch.withUnsafeMutableBufferPointer { read(point, $0.baseAddress!, count) }
            guard written == count else { continue }
            model.pushAnalyzer(point == 0 ? .input : .output, samples: eqAnalyzerScratch)
        }
    }

    private func applyEqSettings(_ settings: EqSettings) {
        guard settings != selectedSlot.eq else { return }
        editSelectedSlot { $0.eq = settings }
    }

    // MARK: Audio editor MIDI capture

    /// User preference (all instances): while the editor is up and this is
    /// ON, MIDI notes play the selection (else the whole buffer) through the
    /// raw audition path, pitched from ROOT, instead of the sampler.
    private static let audioEditorMidiCaptureDefaultsKey = "audio_editor_midi_capture"
    private(set) var audioEditorMidiCaptureEnabled =
        OxoStorage.sharedDefaults.bool(forKey: SampleStore.audioEditorMidiCaptureDefaultsKey)

    func setAudioEditorMidiCaptureEnabled(_ enabled: Bool) {
        guard audioEditorMidiCaptureEnabled != enabled else { return }
        audioEditorMidiCaptureEnabled = enabled
        Self.appGroupDefaults.set(enabled, forKey: Self.audioEditorMidiCaptureDefaultsKey)
        if audioEditor.midiCaptureEnabled != enabled { audioEditor.midiCaptureEnabled = enabled }
    }

    /// Loop (user preference too): the MIDI-played range repeats while the
    /// key is held. Only meaningful with MIDI capture ON.
    private static let audioEditorLoopDefaultsKey = "audio_editor_loop"
    private(set) var audioEditorLoopEnabled =
        OxoStorage.sharedDefaults.bool(forKey: SampleStore.audioEditorLoopDefaultsKey)

    func setAudioEditorLoopEnabled(_ enabled: Bool) {
        guard audioEditorLoopEnabled != enabled else { return }
        audioEditorLoopEnabled = enabled
        Self.appGroupDefaults.set(enabled, forKey: Self.audioEditorLoopDefaultsKey)
        if audioEditor.loopEnabled != enabled { audioEditor.loopEnabled = enabled }
    }

    /// The range the engine should play, (0, 0) = capture off, + loop (also
    /// with capture off: the Play preview follows it).
    private var editorMidiCaptureRange: (start: Int, end: Int, loop: Bool) {
        guard isAudioEditorPresented else { return (0, 0, false) }
        guard audioEditorMidiCaptureEnabled, let range = audioEditor.activeRange else {
            return (0, 0, audioEditorLoopEnabled)
        }
        return (range.lowerBound, range.upperBound, audioEditorLoopEnabled)
    }
    @ObservationIgnored private var lastPushedEditorMidiCaptureRange: (start: Int, end: Int, loop: Bool)?

    /// 30 Hz poll (both platforms): re-states the range whenever the toggles,
    /// the editor's presence or its selection moved. Cheap: two atomic writes
    /// on change only.
    func pollEditorMidiCapture() {
        let range = editorMidiCaptureRange
        guard range != lastPushedEditorMidiCaptureRange ?? (-1, -1, false) else { return }
        lastPushedEditorMidiCaptureRange = range
        hostedSetEditorMidiCaptureRange?(range.start, range.end, range.loop)
    }

    // MARK: Audio editor Play

    /// Play: `activeRange` (the selection, else the whole file) RAW — none of
    /// the pad's synth settings — once to its end, or forever while Loop is
    /// ON (the engine follows the toggle live). Pressed again = stop.
    func setAudioEditorPreview(_ playing: Bool) {
        guard playing, isAudioEditorPresented, let range = audioEditor.activeRange else {
            stopAudioEditorPreview()
            return
        }
        endWaveformAudition()
        audioEditorPreviewSeenActive = false
        audioEditorPreviewIdleTicks = 0
        audioEditor.previewPlaying = true
        hostedBeginEditorPreview?(selectedSlotIndex, range.lowerBound, range.upperBound)
    }

    func stopAudioEditorPreview() {
        guard audioEditor.previewPlaying else { return }
        audioEditor.previewPlaying = false
        hostedEndWaveformAudition?()
    }

    @ObservationIgnored private var audioEditorPreviewSeenActive = false
    @ObservationIgnored private var audioEditorPreviewIdleTicks = 0

    /// 30 Hz poll: the button goes dark once the engine's audition ran out
    /// (or was replaced and ended). The ticks before the render thread took
    /// the request read silent too: a short grace covers them.
    private func trackAudioEditorPreview(audition: Float) {
        guard audioEditor.previewPlaying else { return }
        if audition >= 0 {
            audioEditorPreviewSeenActive = true
            return
        }
        audioEditorPreviewIdleTicks += 1
        if audioEditorPreviewSeenActive || audioEditorPreviewIdleTicks > 15 {
            audioEditor.previewPlaying = false
        }
    }

    /// Editor → slot: every edit (and the editor's own undo / redo) is one
    /// undoable slot edit, like TRIM / MONO were. Same length (gain, fades,
    /// silence, mono): the trim and play points stay. New length (cut /
    /// paste / trim): TRIM START / END follow their material through the
    /// editor's frame map (one marker's material gone → the cut, or the
    /// nearest end of the new file; the WHOLE trim gone → whole file); a
    /// whole-file trim stays whole; an unknown map (the
    /// editor's undo / redo) clamps. Fine offsets reset; a cycle / length
    /// lock the file can no longer hold drops to OFF.
    /// Spectral mode: the slot's audio while a stroke paints, heard by the
    /// voices and Play, WITHOUT an undo step: `audioEditorPreviewBase` keeps
    /// the document from before the stroke, the release's edit
    /// (`applyAudioEditorBuffer`) becomes ONE step from it. nil = the stroke
    /// was cancelled: the document goes back to that state.
    @ObservationIgnored private var audioEditorPreviewBase: SamplePreset?

    /// True while the editor's audio goes to the engine: the bridge loads it
    /// IN PLACE (same format = swapped under the playing voices and Play,
    /// no cut — painting in Spectral is heard live).
    @ObservationIgnored private(set) var isSyncingAudioEditorAudio = false

    private func syncAudioEditorAudio() {
        isSyncingAudioEditorAudio = true
        syncEngine()
        isSyncingAudioEditorAudio = false
    }

    private func previewAudioEditorBuffer(_ buffer: AudioEditorBuffer?) {
        guard let buffer else {
            if let base = audioEditorPreviewBase {
                preset = withLiveInputConfig(base)
                syncAudioEditorAudio()
            }
            audioEditorPreviewBase = nil
            return
        }
        guard !buffer.isEmpty, buffer.frameCount == selectedSlot.sampleLengthSmpl else { return }
        if audioEditorPreviewBase == nil { audioEditorPreviewBase = preset }
        let data = SampleWaveCodec.wavData(
            samples: buffer.samples, sampleRate: buffer.sampleRate, channels: buffer.channels)
        cancelCopyMode()
        preset.slot.sampleData = data
        preset.slot.sampleID = UUID().uuidString
        syncAudioEditorAudio()
    }

    private func applyAudioEditorBuffer(_ buffer: AudioEditorBuffer, _ change: AudioEditorLengthChange) {
        guard !buffer.isEmpty else { return }
        let newFrames = buffer.frameCount
        // Play keeps running over a same-length edit (heard live); a new
        // length leaves its range stale.
        if newFrames != selectedSlot.sampleLengthSmpl { stopAudioEditorPreview() }
        let data = SampleWaveCodec.wavData(
            samples: buffer.samples, sampleRate: buffer.sampleRate, channels: buffer.channels)
        let previewBase = audioEditorPreviewBase
        audioEditorPreviewBase = nil
        cancelCopyMode()
        recordUndoSnapshot(before: previewBase)
        let mutate: (inout SampleSlot) -> Void = { slot in
            let oldFrames = slot.sampleLengthSmpl
            let wholeTrim = slot.sampleStartSmpl <= 0 && slot.sampleEndSmpl >= oldFrames
            slot.sampleData = data
            slot.sampleID = UUID().uuidString
            slot.sampleLengthSmpl = newFrames
            guard newFrames != oldFrames else { return }
            if wholeTrim {
                slot.sampleStartSmpl = 0
                slot.sampleEndSmpl = newFrames
            } else {
                let start = change.map(slot.sampleStartSmpl, newFrameCount: newFrames)
                let end = change.map(slot.sampleEndSmpl, newFrameCount: newFrames)
                // Both markers on the same side (the whole trim was cut away
                // or trimmed off): nothing of it is left to point at, so the
                // trim becomes the whole new file — a one-frame sliver at the
                // edge was invisible and useless.
                if end <= start {
                    slot.sampleStartSmpl = 0
                    slot.sampleEndSmpl = newFrames
                } else {
                    slot.sampleStartSmpl = start.clamped(to: 0...max(newFrames - 1, 0))
                    slot.sampleEndSmpl = end.clamped(to: (slot.sampleStartSmpl + 1)...newFrames)
                }
            }
            slot.sampleStartOffsetSmpl = 0
            slot.sampleEndOffsetSmpl = 0
            slot.sampleLoopOffsetSmpl = 0
            if slot.singleCycleSmpl > newFrames || slot.lockedTrimLengthSmpl > newFrames {
                slot.sampleSingleCycleSmpl = 0
            }
        }
        mutate(&preset.slot)
        syncAudioEditorAudio()
    }

    // MARK: LOFI processing (waveform dialog)

    // Destructive resample of the embedded sample to a target rate: linear
    // interpolation with NO anti-alias pre-filter (the aliasing IS the
    // flavor). Markers scale with the buffer so the selection stays put.
    // Undoable like trim; syncEngine reloads the slot (new sampleID).
    func applyLofiResample(targetRateHz: Int) {
        applyLofiTransform { decoded in
            guard decoded.sampleRate != targetRateHz, targetRateHz > 0 else { return nil }
            let step = Double(decoded.sampleRate) / Double(targetRateHz)
            // Mono only (LOFI is not offered in Oxo Drums).
            guard decoded.channels <= 1 else { return nil }
            return (Self.lofiResample(decoded.samples, by: step), targetRateHz, 1)
        }
    }

    // MONO: average the two channels (destructive, undoable like trim).
    func convertSelectedSlotToMono() {
        applyLofiTransform { decoded in
            guard decoded.channels >= 2 else { return nil }
            var mixed = [Float]()
            mixed.reserveCapacity(decoded.samples.count / 2)
            var i = 0
            while i + 1 < decoded.samples.count {
                mixed.append((decoded.samples[i] + decoded.samples[i + 1]) * 0.5)
                i += 2
            }
            return (mixed, decoded.sampleRate, 1)
        }
    }

    /// The transform returns the new interleaved buffer, its rate and its
    /// channel count. Markers are FRAMES and scale by the frame ratio (1 for
    /// a channel-count change), so MONO leaves the selection where it was.
    private func applyLofiTransform(_ transform: (SampleWaveCodec.DecodedSample) -> ([Float], Int, Int)?) {
        endWaveformAudition()
        guard let data = selectedSlot.sampleData,
              let decoded = SampleWaveCodec.decode(data),
              !decoded.samples.isEmpty else {
            dialog = DialogRequest(
                kind: .alert,
                title: "Process failed",
                message: "Could not process the selected sample.")
            return
        }
        guard let (samples, newRate, channels) = transform(decoded), !samples.isEmpty else { return }

        let newData = SampleWaveCodec.wavData(samples: samples, sampleRate: newRate, channels: channels)
        let oldFrames = decoded.samples.count / max(decoded.channels, 1)
        let newFrames = samples.count / max(channels, 1)
        let ratio = Double(newFrames) / Double(max(oldFrames, 1))
        func scaled(_ value: Int) -> Int { Int((Double(value) * ratio).rounded()) }
        editSelectedSlot { slot in
            slot.sampleData = newData
            slot.sampleID = UUID().uuidString
            slot.sampleLengthSmpl = newFrames
            slot.sampleStartSmpl = scaled(slot.sampleStartSmpl).clamped(to: 0...newFrames)
            slot.sampleEndSmpl = scaled(slot.sampleEndSmpl).clamped(to: 0...newFrames)
            slot.sampleStartOffsetSmpl = scaled(slot.sampleStartOffsetSmpl)
            slot.sampleEndOffsetSmpl = scaled(slot.sampleEndOffsetSmpl)
            slot.sampleLoopOffsetSmpl = scaled(slot.sampleLoopOffsetSmpl)
        }
    }

    // Linear-interpolation read with STEP (>1 = downsample). No pre-filter.
    private static func lofiResample(_ samples: [Float], by step: Double) -> [Float] {
        guard step > 0, samples.count > 1 else { return samples }
        let newCount = max(Int(Double(samples.count) / step), 1)
        var out = [Float](repeating: 0, count: newCount)
        for i in 0..<newCount {
            let pos = Double(i) * step
            let index = min(Int(pos), samples.count - 1)
            let next = min(index + 1, samples.count - 1)
            let frac = Float(pos - Double(index))
            out[i] = samples[index] * (1.0 - frac) + samples[next] * frac
        }
        return out
    }

    private func normalizedSampleBounds(for slot: SampleSlot) -> (totalLength: Int, start: Int, end: Int) {
        let totalLength = max(slot.sampleLengthSmpl, 0)
        guard totalLength > 0 else {
            return (0, 0, 0)
        }

        var start = slot.sampleStartSmpl.clamped(to: 0...totalLength)
        var end = slot.sampleEndSmpl.clamped(to: 0...totalLength)

        if start >= totalLength {
            start = max(0, totalLength - 1)
        }
        if end <= start {
            end = min(totalLength, start + 1)
        }
        if end <= start {
            start = max(0, totalLength - 1)
            end = totalLength
        }

        return (totalLength, start, end)
    }

    // Opens on the slot's source folder/file when they still exist,
    // otherwise back at Factory with nothing selected. A neighbour that
    // cannot be read is skipped SILENTLY (the next one in that direction is
    // tried, all the way round); the alert is for a pick in the dialog,
    // where the user chose that file — here it would just block the browse.
    func loadAdjacentFile(delta: Int) {
        let slot = selectedSlot
        let isGenerated = slot.samplePath.contains("/User/Generated/")
        if !slot.samplePath.isEmpty, !isGenerated, hostedLoadAdjacentSampleFile?(slot.samplePath, delta) == true { return }
        guard !slot.sourceFolderID.isEmpty, !slot.sourceFileName.isEmpty else { return }
        loadDialogFolderID = slot.sourceFolderID
        loadDialogPathComponents = (slot.sourceFileName as NSString).deletingLastPathComponent
            .split(separator: "/")
            .map(String.init)
            .filter { !$0.isEmpty }
        refreshLoadDialogFiles()
        let files = loadDialogFiles.filter { !$0.isDirectory && $0.isDownloaded }
        guard !files.isEmpty else { return }
        let current = (slot.sourceFileName as NSString).lastPathComponent
        let names = files.map(\.name)
        guard let index = names.firstIndex(of: current) ?? names.firstIndex(of: slot.sourceFileName) else { return }
        for step in 1..<files.count {
            let next = files[(index + delta * step + files.count * step) % files.count]
            if loadLoadDialogFile(next, reportFailure: false) { return }
        }
    }

    /// A drop is refused while anything modal sits over the panel (a dialog
    /// owns the interaction) or a take is recording (it would land on top).
    /// The audio editor itself is a drop target (its wave replaces the
    /// panel's), its own dialogs are modal too.
    var acceptsSampleDrop: Bool { acceptsPadDrop && !isEqPresented }

    /// OXO DRUMS: a drop on a PAD / track tab. The audio editor and the EQ
    /// fill the sampler zone only: the pads around them stay targets.
    var acceptsPadDrop: Bool {
        hostedRegisterDroppedFolder != nil && hostedImportSample != nil
            && dialog == nil && !isLoadDialogPresented && !isPresetDialogPresented
            && !isWaveformDialogPresented && !isRecordingTake
            && !(isAudioEditorPresented && audioEditor.dialog != nil)
    }

    /// Audio file dropped on the waveform (Finder, a DAW's audio region):
    /// the SAME import as a LOAD dialog pick, through the file's parent folder
    /// registered as a process-local place. `remembersFolder` = the folder is
    /// the user's (Finder drop) and becomes the slot's source folder, so the
    /// slot's "<" / ">" step through its siblings; a DAW's promised file lands
    /// in a scratch folder of ours, which is not worth remembering.
    /// `trimFrames` = the dragged EVENT's range inside the file (Cubase's
    /// VST-XML regions): the whole file is loaded, TRIM lands on the event.
    /// With the audio editor up the drop reloads it on the new audio (fresh
    /// editor history; the load is one step of the slot's undo).
    func loadDroppedSampleFile(_ url: URL, remembersFolder: Bool, trimFrames: Range<Int>? = nil) {
        guard acceptsSampleDrop else { return }
        let fileName = url.lastPathComponent
        guard let folderID = hostedRegisterDroppedFolder?(url.deletingLastPathComponent()),
              let loaded = hostedImportSample?(folderID, fileName) else {
            dialog = DialogRequest(
                kind: .alert,
                title: "Load failed",
                message: "Could not load \"\(fileName)\".")
            return
        }
        applyLoadedSample(
            sampleData: loaded.sampleData,
            frameCount: loaded.frameCount,
            sourceFolderID: remembersFolder ? folderID : "",
            sourceFileName: fileName,
            slotIndex: selectedSlotIndex,
            recordUndo: true,
            syncEngineAfter: false,
            // OXO DRUMS: the document references the file (the engine keeps
            // it in place when it can read it); a clipped import is not the file.
            samplePath: loaded.truncated ? "" : url.path)
        let frames = loaded.frameCount
        if let trim = trimFrames, frames > 0 {
            let start = trim.lowerBound.clamped(to: 0...(frames - 1))
            let end = trim.upperBound.clamped(to: (start + 1)...frames)
            if start > 0 || end < frames {
                preset.slot.sampleStartSmpl = start
                preset.slot.sampleEndSmpl = end
            }
        }
        syncEngine()
        if isAudioEditorPresented { openAudioEditor() }
        if loaded.truncated {
            dialog = DialogRequest(
                kind: .alert,
                title: "Import truncated",
                message: "Samples are limited to \(SamplePreset.maxSampleSeconds) seconds: only the beginning of \"\(fileName)\" was loaded.")
        }
    }

    func openLoadDialog() {
        cancelCopyMode()
        closePresetDialog()
        endWaveformAudition()
        isWaveformDialogPresented = false
        lastLoadDialogTapName = nil
        refreshLoadDialogFolders()
        let slot = preset.slot
        if !slot.sourceFolderID.isEmpty,
           loadDialogFolders.contains(where: { $0.id == slot.sourceFolderID }) {
            loadDialogFolderID = slot.sourceFolderID
        } else {
            loadDialogFolderID = Self.defaultBrowserFolderID
        }
        loadDialogPathComponents = browserLandingPathComponents(loadDialogFolderID)
        refreshLoadDialogFiles()

        if loadDialogFolderID == slot.sourceFolderID {
            let sourcePath = slot.sourceFileName
            if sourcePath.contains("/") {
                let components = sourcePath.split(separator: "/").map(String.init)
                if components.count > 1 {
                    loadDialogPathComponents = Array(components.dropLast())
                    refreshLoadDialogFiles()
                }
            }

            if loadDialogFiles.contains(where: { !$0.isDirectory && $0.relativePath == sourcePath }) {
                loadDialogSelectedFile = sourcePath
            } else {
                loadDialogSelectedFile = nil
            }
        } else {
            loadDialogSelectedFile = nil
        }
        isLoadDialogPresented = true
    }

    /// OXO DRUMS: the always-visible Browser panel shows the LOAD dialog's
    /// folders + files without presenting the dialog: prepare the lists once
    /// (the first root selected, root path) and keep whatever the user
    /// browsed to.
    func prepareBrowser() {
        guard !browserPrepared else { return }
        browserPrepared = true
        refreshLoadDialogFolders()
        if !loadDialogFolders.contains(where: { $0.id == loadDialogFolderID }) {
            loadDialogFolderID = Self.defaultBrowserFolderID
        }
        loadDialogPathComponents = browserLandingPathComponents(loadDialogFolderID)
        loadDialogSelectedFile = nil
        refreshLoadDialogFilesInBackground()
    }

    /// The URL of a Browser file entry (drag payload).
    func browserFileURL(_ file: LoadDialogFileEntry) -> URL? {
        guard !file.isDirectory, file.isDownloaded else { return nil }
        return hostedLoadDialogFileURL?(loadDialogFolderID, file.relativePath)
    }

    /// The URL of ANY Browser row — a file, a sub-folder of the FILES column
    /// (`file`), or the current folder itself (nil) — for "Show in Finder".
    func browserEntryURL(_ file: LoadDialogFileEntry?) -> URL? {
        guard let file else { return hostedLoadDialogDirectoryURL?(loadDialogFolderID, loadDialogPathComponents) }
        guard file.isDirectory else { return browserFileURL(file) }
        return hostedLoadDialogDirectoryURL?(loadDialogFolderID, loadDialogPathComponents + [file.name])
    }

    /// OXO DRUMS: the Browser is inside the read-only Factory library:
    /// no Finder / favourites / trash there, only a preset's import menu.
    var browserInFactory: Bool { DrumsLibrary.BrowserRoot(rawValue: loadDialogFolderID)?.isFactory ?? false }
    /// "Move to trash" on a FILES row — anywhere but Factory.
    var canTrashBrowserEntries: Bool { !browserInFactory }
#if canImport(UIKit)
    /// iPad: no Trash — "Delete" removes for good (confirmed first).
    static let browserDiscardLabel = "Delete"
#else
    static let browserDiscardLabel = "Move to trash"
#endif

    /// The Browser's "Move to trash" (files and / or sub-folders of the FILES
    /// column — the right-clicked row, or the whole selection it belongs
    /// to), confirmed first: the system Trash, recoverable from there.
    /// iPad: "Delete" (files only, see the Browser), removed for good.
    /// `completion` gets the relative paths that went (the view drops them
    /// from its extra selection).
    /// A Drums document among them (`.oxd` / `.oxdtrack` / `.oxdkit` /
    /// `.oxdpad`) with a "<name>.samples" folder beside it (a consolidated
    /// save) adds an "Include consolidated samples" box: checked, the folder
    /// goes to the trash with its file.
    func requestTrashBrowserEntries(_ files: [LoadDialogFileEntry], completion: @escaping (Set<String>) -> Void) {
        guard canTrashBrowserEntries, !files.isEmpty else { return }
        let folders = files.filter(\.isDirectory).count
        let noun = folders == 0 ? (files.count == 1 ? "file" : "files")
            : folders == files.count ? (files.count == 1 ? "folder" : "folders") : "items"
        var samplesFolders: [String: URL] = [:] // file relativePath -> its consolidated folder
        for file in files {
            if let folder = consolidatedSamplesFolder(of: file) { samplesFolders[file.relativePath] = folder }
        }
        var request = DialogRequest(
            kind: .confirm,
            title: Self.browserDiscardLabel,
            message: "\(Self.browserDiscardLabel) \(files.count) \(noun) ?",
            confirmLabel: Self.browserDiscardLabel) { [weak self] _ in
                guard let self else { return }
                completion(self.trashBrowserEntries(files))
            }
        if !samplesFolders.isEmpty {
            request.checkbox = DialogRequest.Checkbox(label: "Include consolidated samples", initial: true) { [weak self] _, include in
                guard let self else { return }
                completion(self.trashBrowserEntries(files, samplesFolders: include ? samplesFolders : [:]))
            }
        }
        dialog = request
    }

    /// The consolidated samples folder beside a Drums document file, when
    /// there is one (Oxo Simple's `.oxs` embeds its audio: never).
    private func consolidatedSamplesFolder(of file: LoadDialogFileEntry) -> URL? {
        guard !file.isDirectory, let url = browserEntryURL(file) else { return nil }
        let ext = url.pathExtension.lowercased()
        guard ext != DrumsStore.simplePresetFileExtension, DrumsStore.documentFileKinds[ext] != nil else { return nil }
        let folder = PresetLibrary.consolidatedSamplesFolderURL(for: url)
        var isDirectory: ObjCBool = false
        return FileManager.default.fileExists(atPath: folder.path, isDirectory: &isDirectory) && isDirectory.boolValue
            ? folder : nil
    }

    private func trashBrowserEntries(_ files: [LoadDialogFileEntry], samplesFolders: [String: URL] = [:]) -> Set<String> {
        var trashed = Set<String>()
        var failed: [String] = []
        let discard: (URL) -> Bool = { url in
#if canImport(UIKit)
            (try? FileManager.default.removeItem(at: url)) != nil
#else
            (try? FileManager.default.trashItem(at: url, resultingItemURL: nil)) != nil
#endif
        }
        for file in files {
            guard let url = browserEntryURL(file), discard(url) else {
                failed.append(file.name)
                continue
            }
            trashed.insert(file.relativePath)
            // Its consolidated samples go only once the file itself went.
            if let folder = samplesFolders[file.relativePath], FileManager.default.fileExists(atPath: folder.path),
               !discard(folder) {
                failed.append(folder.lastPathComponent)
            }
        }
        if let selected = loadDialogSelectedFile, trashed.contains(selected) {
            loadDialogSelectedFile = nil
            stopLoadDialogAudition()
        }
        refreshLoadDialogFiles()
        if !failed.isEmpty {
#if canImport(UIKit)
            let what = failed.count == 1 ? "\"\(failed[0])\"" : "\(failed.count) items"
            dialog = DialogRequest(kind: .alert, title: "Delete failed", message: "Could not delete \(what).")
#else
            dialog = DialogRequest(
                kind: .alert,
                title: "Move to trash failed",
                message: failed.count == 1 ? "Could not move \"\(failed[0])\" to the trash."
                    : "Could not move \(failed.count) items to the trash.")
#endif
        }
        return trashed
    }

    /// The URL of a FOLDERS column row (its root).
    func browserFolderURL(_ folderID: String) -> URL? {
        hostedLoadDialogDirectoryURL?(folderID, [])
    }

    /// OXO DRUMS: a `.oxd` file loaded through the Browser / a drop
    /// (the engine took it): it is the preset from now on — the top bar
    /// shows its name and Save proposes its library folder (the root for a
    /// file outside the library).
    func notePresetFileLoaded(_ url: URL) {
        let name = PresetLibrary.decodedName(from: url.lastPathComponent)
        preset.presetName = name
        currentPresetName = name
        currentPresetFolderName = PresetLibrary.presetsLibraryFolderName(containing: url) ?? nil
        currentPresetFactoryPath = nil
    }

    /// The audition toggle survives close/reopen (it is a way of working, not
    /// a per-visit choice), but stays OFF on a fresh instance: it is store
    /// state, never written to the preset or the host session.
    func closeLoadDialog() {
        stopLoadDialogAudition()
        isLoadDialogPresented = false
    }

    func refreshLoadDialogFolders() {
        recordingsPurgeCandidates = hostedRecordingsPurgePreview?() ?? (0, 0)
        // Diffed: the host coming back in front re-lists it, mostly unchanged.
        let folders = Self.browserRootFolders + (hostedListBookmarkedFolders?() ?? [])
        if folders != loadDialogFolders { loadDialogFolders = folders }
        if loadDialogFolderID != browserOutsideFolderID,
           !loadDialogFolders.contains(where: { $0.id == loadDialogFolderID }) {
            loadDialogFolderID = Self.defaultBrowserFolderID
            loadDialogPathComponents = browserLandingPathComponents(loadDialogFolderID)
        }
    }

    /// OXO DRUMS: the refresh button and the host back in front (Finder may
    /// have added a pack / folder, an installer the Oxo Factory): `$FACTORY`
    /// re-picked, the FOLDERS, then the files off the main thread.
    func relistBrowser() {
        repickFactoryFolder()
        refreshLoadDialogFolders()
        refreshLoadDialogFilesInBackground()
    }

    /// Re-lists the current folder NOW (the store's own refreshes: a save, a
    /// delete, a take — callers read `loadDialogFiles` right after); an
    /// active search is re-applied, unless the folder changed. Supersedes a
    /// background listing.
    func refreshLoadDialogFiles() {
        browserListGeneration += 1
        browserListing = false
        let location = beginLoadDialogFilesRefresh()
        finishLoadDialogFilesRefresh(hostedListFolderFiles?(loadDialogFolderID, loadDialogPathComponents) ?? [],
                                     location: location)
    }

    /// The user's own navigation (a folder / parent / sub-folder pick, the
    /// refresh button) and the quiet re-lists (the host back in front, a
    /// SAVE dialog closing): the listing runs off the main thread. Another
    /// location shows at once (the highlight, the path) while the previous
    /// rows stay, inert (`browserListing`), until it lands; the location on
    /// screen re-listed is QUIET — no dim, the rows stay live (the click that
    /// brought the window to the front must land). A newer listing or a
    /// synchronous refresh supersedes it.
    func refreshLoadDialogFilesInBackground() {
        guard let list = hostedListFolderFiles else {
            refreshLoadDialogFiles()
            return
        }
        browserListGeneration += 1
        let generation = browserListGeneration
        let folderID = loadDialogFolderID, pathComponents = loadDialogPathComponents
        let location = beginLoadDialogFilesRefresh()
        browserListing = location != browserListedLocation
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            let files = list(folderID, pathComponents) ?? []
            DispatchQueue.main.async {
                guard let self, self.browserListGeneration == generation else { return }
                self.browserListing = false
                self.finishLoadDialogFilesRefresh(files, location: location)
            }
        }
    }

    /// A new location drops its search and its highlighted sub-folder.
    private func beginLoadDialogFilesRefresh() -> [String] {
        let location = [loadDialogFolderID] + loadDialogPathComponents
        if location != browserSearchLocation {
            browserSearchLocation = location
            browserSearch = ""
            loadDialogHighlightedFolder = nil
        }
        return location
    }

    private func finishLoadDialogFilesRefresh(_ files: [LoadDialogFileEntry], location: [String]) {
        browserUnfilteredFiles = files
        browserListedLocation = location
        if let highlighted = loadDialogHighlightedFolder,
           !files.contains(where: { $0.isDirectory && $0.relativePath == highlighted }) {
            loadDialogHighlightedFolder = nil
        }
        applyBrowserSearch()
        browserOxoFactoryInstalled = DrumsLibrary.oxoFactoryInstalled
        browserFactoryMissing = browserInFactory && !DrumsLibrary.factoryLibraryInstalled
    }

    func setBrowserSearch(_ text: String) {
        guard text != browserSearch else { return }
        browserSearch = text
        applyBrowserSearch()
    }

    private func applyBrowserSearch() {
        let term = browserSearch.trimmingCharacters(in: .whitespaces)
        loadDialogFiles = term.isEmpty ? browserUnfilteredFiles : browserUnfilteredFiles.filter {
            $0.name.range(of: term, options: [.caseInsensitive, .diacriticInsensitive]) != nil
        }
    }

    func selectLoadDialogFolder(_ id: String) {
        guard loadDialogFolders.contains(where: { $0.id == id }) else { return }
        browserOutsideFolderID = nil
        loadDialogFolderID = id
        loadDialogPathComponents = browserLandingPathComponents(id)
        loadDialogSelectedFile = nil
        refreshLoadDialogFilesInBackground()
    }

    /// OXO DRUMS: where a FOLDERS row lands. The Factory Tracks shortcut
    /// opens its folder's only sub-folder when it holds nothing else (one
    /// factory pack: `Tracks/MPC60`); the parent row still climbs to
    /// `Tracks`. Every other row: its root. Windows twin
    /// `EnterBrowserLandingFolder`.
    private func browserLandingPathComponents(_ folderID: String) -> [String] {
        guard folderID == DrumsLibrary.BrowserRoot.factoryTracks.rawValue,
              let url = DrumsLibrary.BrowserRoot.factoryTracks.url,
              let entries = try? FileManager.default.contentsOfDirectory(
                at: url, includingPropertiesForKeys: [.isDirectoryKey], options: [.skipsHiddenFiles]),
              entries.count == 1, let only = entries.first,
              (try? only.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true else { return [] }
        return [only.lastPathComponent]
    }

    func goToLoadDialogParentFolder() {
        guard !loadDialogPathComponents.isEmpty else { return }
        loadDialogPathComponents.removeLast()
        loadDialogSelectedFile = nil
        refreshLoadDialogFilesInBackground()
    }

    /// `select` false = the Browser's "Add to favourites": the row appears,
    /// the FILES column stays where it is.
    func addLoadDialogBookmarkedFolder(_ url: URL, select: Bool = true) {
        guard let folder = hostedAddBookmarkedFolder?(url) else { return }
        refreshLoadDialogFolders()
        if select { selectLoadDialogFolder(folder.id) }
    }

    /// OXO DRUMS: the Browser's place outside every FOLDERS row (`showInBrowser`
    /// on a file no row holds): a process-local folder at the volume root,
    /// browsed down to the file's folder — no FOLDERS row lit, the parent row
    /// climbs to "/" (any parent can then be added to favourites). nil = the
    /// Browser is on a FOLDERS row.
    @ObservationIgnored private var browserOutsideFolderID: String?

    /// Where `fileURL` sits in the Browser: the DEEPEST FOLDERS row holding
    /// its folder (a root, a pack, a favourite; a tie keeps the list's first)
    /// + the path below it. None (mac only, the iPad sees no folder outside
    /// its places): the volume root + the whole path. Symlinks resolved on
    /// both sides.
    func browserLocation(of fileURL: URL) -> (folderID: String, pathComponents: [String])? {
        let parts: (URL) -> [String] = { $0.standardizedFileURL.resolvingSymlinksInPath().pathComponents.filter { $0 != "/" } }
        let target = parts(fileURL.deletingLastPathComponent())
        var best: (folderID: String, depth: Int)?
        for folder in loadDialogFolders {
            guard let root = browserFolderURL(folder.id) else { continue }
            let rootParts = parts(root)
            guard rootParts.count > (best?.depth ?? -1), target.starts(with: rootParts) else { continue }
            best = (folder.id, rootParts.count)
        }
        if let best { return (best.folderID, Array(target.dropFirst(best.depth))) }
#if canImport(AppKit)
        guard let id = hostedRegisterDroppedFolder?(URL(fileURLWithPath: "/", isDirectory: true)) else { return nil }
        return (id, target)
#else
        return nil
#endif
    }

    /// OXO DRUMS pad menu "Show in Browser": the FILES column on the file's
    /// folder (`browserLocation`), the file selected and scrolled to, the
    /// search cleared. Nothing to show = nothing moves.
    func showInBrowser(_ fileURL: URL) {
        guard let location = browserLocation(of: fileURL) else { return }
        browserOutsideFolderID = loadDialogFolders.contains { $0.id == location.folderID } ? nil : location.folderID
        loadDialogFolderID = location.folderID
        loadDialogPathComponents = location.pathComponents
        browserSearch = ""
        browserKeyboardResetTaps()
        refreshLoadDialogFiles()
        let relativePath = (location.pathComponents + [fileURL.lastPathComponent]).joined(separator: "/")
        loadDialogSelectedFile = loadDialogFiles.contains { !$0.isDirectory && $0.relativePath == relativePath }
            ? relativePath : nil
        // After the view's own scroll-to-top for the new location.
        DispatchQueue.main.async { [weak self] in self?.loadDialogKeyboardRevealTick += 1 }
    }

    /// Only recorded takes can be deleted from here. Factory ships read-only
    /// in the bundle, and files in an added folder are the user's own
    /// documents: a sample browser has no business erasing them.
    func canDeleteLoadDialogFile(_ file: LoadDialogFileEntry) -> Bool {
        guard !file.isDirectory, file.isDownloaded else { return false }
        return loadDialogFolderID == Self.recordingsFolderID
    }

    func deleteLoadDialogFile(_ file: LoadDialogFileEntry) {
        guard canDeleteLoadDialogFile(file) else { return }
        guard let deleteFile = hostedDeleteLoadDialogFile else { return }
        let relativePath = file.relativePath
        guard deleteFile(loadDialogFolderID, relativePath) else {
            dialog = DialogRequest(
                kind: .alert,
                title: "Delete failed",
                message: "Could not delete \"\(file.name)\".")
            return
        }

        if loadDialogSelectedFile == relativePath {
            loadDialogSelectedFile = nil
            stopLoadDialogAudition()
        }

        refreshLoadDialogFiles()
        refreshLoadDialogFolders()
    }

    /// Recordings pile up unnoticed (a maxed-out take is ~1.9 MB and nothing
    /// ever removes them), so the LOAD dialog offers a purge of the older
    /// ones. The count and size are stated up front: the offer is only shown
    /// when there is something to delete, so it can never no-op.
    func requestPurgeRecordingsPrompt() {
        let candidates = recordingsPurgeCandidates
        guard candidates.count > 0 else { return }
        let takes = candidates.count == 1 ? "take" : "takes"
        dialog = DialogRequest(
            kind: .confirm,
            title: "Clean up recordings",
            message: "Delete \(candidates.count) \(takes) older than 1 week "
                + "(\(Self.megabyteLabel(candidates.bytes))) ? "
                + "Presets keep their own copy of the audio, so nothing you saved is affected.",
            confirmLabel: "Delete") { [weak self] _ in
                self?.purgeRecordings()
            }
    }

    private static func megabyteLabel(_ bytes: Int64) -> String {
        String(format: "%.1f MB", Double(max(0, bytes)) / (1024.0 * 1024.0))
    }

    private func purgeRecordings() {
        guard let purge = hostedPurgeRecordings else { return }
        let removed = purge()
        guard removed.count > 0 else {
            dialog = DialogRequest(
                kind: .alert,
                title: "Clean up failed",
                message: "Could not delete the recordings.")
            return
        }

        // The selected take may have just gone.
        if let selected = loadDialogSelectedFile,
           loadDialogFolderID == Self.recordingsFolderID,
           !(hostedListFolderFiles?(loadDialogFolderID, loadDialogPathComponents) ?? [])
               .contains(where: { $0.relativePath == selected }) {
            loadDialogSelectedFile = nil
            stopLoadDialogAudition()
        }
        refreshLoadDialogFiles()
        refreshLoadDialogFolders()
    }

    /// OXO DRUMS: a favourite's place among the favourites (the FOLDERS
    /// rows after the fixed roots), nil for a root.
    func favouriteFolderIndex(_ id: String) -> Int? {
        loadDialogFolders.filter(\.deletable).firstIndex { $0.id == id }
    }

    /// A FOLDERS drag: the favourite `id` moves to favourite slot `index`
    /// (clamped), LIVE — `commitFavouriteFolderOrder` persists at the drop.
    func moveFavouriteFolder(_ id: String, toFavouriteIndex index: Int) {
        guard let from = loadDialogFolders.firstIndex(where: { $0.id == id && $0.deletable }) else { return }
        let first = loadDialogFolders.firstIndex(where: \.deletable) ?? from
        let target = first + min(max(index, 0), loadDialogFolders.count - 1 - first)
        guard target != from else { return }
        loadDialogFolders.insert(loadDialogFolders.remove(at: from), at: target)
    }

    func commitFavouriteFolderOrder() {
        hostedReorderBookmarkedFolders?(loadDialogFolders.filter(\.deletable).map(\.id))
    }

    func removeLoadDialogBookmarkedFolder(_ id: String) {
        guard !DrumsLibrary.BrowserRoot.ids.contains(id), id != Self.recordingsFolderID else { return }
        hostedRemoveBookmarkedFolder?(id)
        let wasCurrent = loadDialogFolderID == id
        refreshLoadDialogFolders()
        if wasCurrent {
            loadDialogSelectedFile = nil
            refreshLoadDialogFiles()
        }
    }

    /// Tap on a file row: for folders, enters on the tap
    /// (`dialogFoldersOpenOnDoubleTap`). For files, selects + loads into the
    /// slot IMMEDIATELY (the first tap never waits for a possible second
    /// one). A second tap on the same row within the double-tap window
    /// closes the dialog.
    func selectLoadDialogFile(_ file: LoadDialogFileEntry) {
        guard !clickFollowsFolderOpen else { return }
        let relativePath = file.relativePath
        let now = Date()
        let isDoubleTap = lastLoadDialogTapName == relativePath
            && now.timeIntervalSince(lastLoadDialogTapDate) < Self.loadDialogDoubleTapWindow
        lastLoadDialogTapName = relativePath
        lastLoadDialogTapDate = now

        if file.isDirectory {
            if Self.dialogFoldersOpenOnDoubleTap, !isDoubleTap {
                loadDialogHighlightedFolder = relativePath
                return
            }
            loadDialogPathComponents.append(file.name)
            loadDialogSelectedFile = nil
            lastLoadDialogTapName = nil
            lastLoadDialogTapDate = .distantPast
            folderOpenDate = now
            refreshLoadDialogFilesInBackground()
            return
        }
        loadDialogHighlightedFolder = nil

        if isDoubleTap {
            closeLoadDialog()
            return
        }
        if loadDialogSelectedFile == relativePath {
            // Already loaded: just replay it.
            if loadDialogAudition { startLoadDialogAudition() }
            return
        }
        loadLoadDialogFile(file, reportFailure: true)
    }

    /// Loads a LOAD dialog file entry into the slot. Returns false when the
    /// file could not be read; `reportFailure` = show the alert (a tap in the
    /// dialog), false = stay silent (the "<" / ">" browse skips the file).
    @discardableResult
    private func loadLoadDialogFile(_ file: LoadDialogFileEntry, reportFailure: Bool) -> Bool {
        let relativePath = file.relativePath
        func failed() -> Bool {
            if reportFailure {
                dialog = DialogRequest(
                    kind: .alert,
                    title: "Load failed",
                    message: "Could not load \"\(file.name)\".")
            }
            return false
        }
        guard let loaded = hostedImportSample?(loadDialogFolderID, relativePath) else {
            // No bridge at all (UI-debug app): nothing to report either.
            return hostedImportSample == nil ? false : failed()
        }
        loadDialogSelectedFile = relativePath
        applyLoadedSample(sampleData: loaded.sampleData, frameCount: loaded.frameCount, sourceFileName: relativePath)
        if loadDialogAudition {
            startLoadDialogAudition()
        }
        if loaded.truncated {
            dialog = DialogRequest(
                kind: .alert,
                title: "Import truncated",
                message: "Samples are limited to \(SamplePreset.maxSampleSeconds) seconds: only the beginning of \"\(file.name)\" was loaded.")
        }
        return true
    }

    /// Arrow-key navigation in the LOAD SAMPLE dialog (VST3 editor only, where
    /// the bridge owns the key monitor): moves the selection one loadable file
    /// down (+1) or up (-1) and loads it, exactly like a single tap. Folders
    /// and iCloud placeholders are skipped — they are not loadable. Returns
    /// false when there is nothing to move to, so the caller can let the key
    /// event through to the host.
    @discardableResult
    func stepLoadDialogSelection(by offset: Int) -> Bool {
        let files = loadDialogFiles.filter { !$0.isDirectory && $0.isDownloaded }
        guard !files.isEmpty else { return false }
        let index: Int
        if let selected = loadDialogSelectedFile,
           let current = files.firstIndex(where: { $0.relativePath == selected }) {
            index = current + offset
            guard files.indices.contains(index) else { return true }
        } else {
            index = offset >= 0 ? 0 : files.count - 1
        }
        selectLoadDialogFile(files[index])
        // Keyboard stepping must never register as the first half of a
        // double-tap: the next tap on that row would close the dialog.
        lastLoadDialogTapName = nil
        lastLoadDialogTapDate = .distantPast
        loadDialogKeyboardRevealTick += 1
        return true
    }

    func toggleLoadDialogAudition() {
        loadDialogAudition.toggle()
        if loadDialogAudition {
            if loadDialogSelectedFile != nil {
                startLoadDialogAudition()
            }
        } else {
            stopLoadDialogAudition()
        }
    }

    // New sample into the selected slot: fresh full-file trims; synth,
    // routing and the relative START/END/LOOP sliders untouched.
    private func applyLoadedSample(
        sampleData: Data,
        frameCount: Int,
        sourceFileName: String,
        displayName: String? = nil
    ) {
        applyLoadedSample(
            sampleData: sampleData,
            frameCount: frameCount,
            sourceFolderID: loadDialogFolderID,
            sourceFileName: sourceFileName,
            slotIndex: selectedSlotIndex,
            recordUndo: true,
            syncEngineAfter: true,
            displayName: displayName)
    }

    private func applyLoadedSample(
        sampleData: Data,
        frameCount: Int,
        sourceFolderID: String,
        sourceFileName: String,
        slotIndex: Int,
        recordUndo: Bool,
        syncEngineAfter: Bool,
        displayName: String? = nil,
        samplePath: String? = nil
    ) {
        guard (0..<SamplePreset.slotCount).contains(slotIndex) else { return }
        if recordUndo {
            recordUndoSnapshot()
        }
        // OXO DRUMS: the file behind the audio (a LOAD-dialog pick resolves
        // through its folder), so the document can reference it in place.
        let path = samplePath ?? hostedLoadDialogFileURL?(sourceFolderID, sourceFileName)?.path ?? ""
        // A caller-supplied label is already a display name (it comes from
        // another slot): keep it verbatim, only the file-name case needs the
        // path/extension stripping.
        preset.slot.replaceAudio(
            sampleData,
            sampleID: UUID().uuidString,
            frameCount: frameCount,
            sourceFolderID: sourceFolderID,
            sourceFileName: sourceFileName,
            displayFileName: displayName.map { String($0.prefix(80)) }
                ?? Self.normalizedDisplayFileName(sourceFileName),
            samplePath: path)
        if syncEngineAfter {
            syncEngine()
        }
    }

    func setAuditionMonitorLevel(_ value: Int) {
        let next = value.clamped(to: 0...100)
        guard auditionMonitorLevel != next else { return }
        auditionMonitorLevel = next
        hostedSetAuditionMonitorLevel?(next)
    }

    /// Pushed once when a host installs the bridge: the engine outlives the
    /// editor, so a reopened editor must re-state its monitor level.
    func syncAuditionMonitorLevel() {
        hostedSetAuditionMonitorLevel?(auditionMonitorLevel)
    }

    // MARK: - Individual outputs

    /// Menu toggle. Not undoable and not a document edit: it changes what the
    /// user HEARS, not what the preset says.
    func toggleBypassIndividualOutputs() {
        bypassIndividualOutputs.toggle()
        hostedSetBypassIndividualOutputs?(bypassIndividualOutputs)
    }

    /// The engine outlives the editor (and starts with the bypass off), so a
    /// reopened editor re-states its own value on attach.
    func syncBypassIndividualOutputs() {
        hostedSetBypassIndividualOutputs?(bypassIndividualOutputs)
    }

    /// True while at least one slot leaves through an individual out — the menu
    /// entry is dead weight otherwise, and the state is worth showing.
    var usesIndividualOutputs: Bool {
        preset.slot.output != .master
    }

    /// -3 dB in the linear-amplitude knob below (10^(-3/20) ~= 0.71).
    nonisolated static let auditionMonitorDefaultLevel = 71

    /// Mirrors the engine-side taper (linear amplitude, 100 = unity).
    nonisolated static func auditionMonitorLabel(_ knob: Int) -> String {
        let clamped = knob.clamped(to: 0...100)
        guard clamped > 0 else { return "-inf dB" }
        guard clamped < 100 else { return "0.0 dB" }
        return String(format: "%.1f dB", 20.0 * log10(Double(clamped) / 100.0))
    }

    private func startLoadDialogAudition() {
        hostedBeginAudition?(selectedSlotIndex)
    }

    // MARK: - OXO DRUMS browser (AUTOLOAD / load-free PREVIEW)

    private static let browserAutoloadDefaultsKey = "oxo.browserAutoload"

    /// Missing = ON (the historic "a click loads" behaviour).
    private static func persistedBrowserAutoload() -> Bool {
        appGroupDefaults.object(forKey: browserAutoloadDefaultsKey) == nil
            || appGroupDefaults.bool(forKey: browserAutoloadDefaultsKey)
    }

    func toggleBrowserAutoload() {
        browserAutoload.toggle()
    }

    /// A browser file row pick. Folders behave like the dialog's (open on
    /// the click). AUTOLOAD on or a double-click = the dialog's pick (load
    /// into the selected pad, audition while PREVIEW is on); off = select +
    /// load-free preview.
    func browserSelectFile(_ file: LoadDialogFileEntry) {
        if file.isDirectory {
            selectLoadDialogFile(file)
            return
        }
        let relativePath = file.relativePath
        let isDoubleTap = browserRegisterTap(relativePath)
        loadDialogHighlightedFolder = nil

        if browserAutoload || isDoubleTap {
            if browserAutoload, !isDoubleTap, loadDialogSelectedFile == relativePath {
                // Already loaded: just replay it.
                if loadDialogAudition { startLoadDialogAudition() }
                return
            }
            loadBrowserFile(file)
            return
        }
        loadDialogSelectedFile = relativePath
        if loadDialogAudition { previewBrowserFile(file) }
    }

    private func loadBrowserFile(_ file: LoadDialogFileEntry) {
        guard let load = hostedLoadBrowserSampleFile, let url = browserFileURL(file) else {
            loadLoadDialogFile(file, reportFailure: true)
            return
        }
        loadDialogSelectedFile = file.relativePath
        load(url)
        if preset.slot.samplePath.isEmpty {
            preset.slot.sourceFolderID = loadDialogFolderID
            preset.slot.sourceFileName = file.relativePath
        }
        if loadDialogAudition { startLoadDialogAudition() }
    }

    // OXO DRUMS browser KEYBOARD (mac; the bridge routes the keys, the kind
    // rules live in `DrumsStore.browserKeyboard*`). The browser owns Up /
    // Down / Return ONCE a file row is selected; with no selection the keys
    // stay the host's.

    /// The selected file's row entry (nil = no selection, or a folder).
    var browserSelectedFileEntry: LoadDialogFileEntry? {
        guard let selected = loadDialogSelectedFile else { return nil }
        return loadDialogFiles.first { !$0.isDirectory && $0.relativePath == selected }
    }

    /// The file row `offset` rows from the selected one, folders skipped,
    /// EVERY file kind (audio, kits, Geist files). nil at the list's ends.
    func browserNeighbourFile(by offset: Int) -> LoadDialogFileEntry? {
        guard let selected = loadDialogSelectedFile else { return nil }
        let files = loadDialogFiles.filter { !$0.isDirectory }
        guard let current = files.firstIndex(where: { $0.relativePath == selected }) else { return nil }
        let index = current + offset
        return files.indices.contains(index) ? files[index] : nil
    }

    /// A keyboard pick of an AUDIO file: a click's rules without the tap
    /// history. `open` (Return) = a double-click: load into the selected pad;
    /// else AUTOLOAD on = load, off = select (+ preview while PREVIEW is on).
    func browserKeyboardPick(_ file: LoadDialogFileEntry, open: Bool) {
        browserKeyboardResetTaps()
        if open || browserAutoload {
            loadBrowserFile(file)
        } else {
            loadDialogSelectedFile = file.relativePath
            if loadDialogAudition { previewBrowserFile(file) }
        }
        loadDialogKeyboardRevealTick += 1
    }

    /// A keyboard pick of a non-audio file (kit, Geist): select only — the
    /// Drums side decides whether it loads.
    func browserKeyboardSelect(_ file: LoadDialogFileEntry) {
        browserKeyboardResetTaps()
        loadDialogSelectedFile = file.relativePath
        loadDialogKeyboardRevealTick += 1
    }

    private func browserKeyboardResetTaps() {
        loadDialogHighlightedFolder = nil
        lastLoadDialogTapName = nil
        lastLoadDialogTapDate = .distantPast
    }

    /// Registers a browser row tap; true when it completes a double-click.
    /// A click within a double-click of a folder opening (Browser, dialogs;
    /// the habit of double-clicking folders): ignored, it would hit the new
    /// listing's row.
    var clickFollowsFolderOpen: Bool {
        Date().timeIntervalSince(folderOpenDate) < Self.loadDialogDoubleTapWindow
    }
    @ObservationIgnored private var folderOpenDate: Date = .distantPast

    func browserRegisterTap(_ relativePath: String) -> Bool {
        let now = Date()
        let isDoubleTap = lastLoadDialogTapName == relativePath
            && now.timeIntervalSince(lastLoadDialogTapDate) < Self.loadDialogDoubleTapWindow
        lastLoadDialogTapName = relativePath
        lastLoadDialogTapDate = now
        return isDoubleTap
    }

    /// The browser's PREVIEW button: like the dialog's audition toggle, but
    /// with AUTOLOAD off the selected file is previewed load-free.
    func toggleBrowserPreview() {
        if loadDialogAudition || browserAutoload {
            toggleLoadDialogAudition()
            return
        }
        loadDialogAudition = true
        if let selected = loadDialogSelectedFile,
           let file = loadDialogFiles.first(where: { $0.relativePath == selected }) {
            previewBrowserFile(file)
        }
    }

    private func previewBrowserFile(_ file: LoadDialogFileEntry) {
        guard !file.isDirectory, file.isDownloaded else { return }
        guard let data = hostedImportSample?(loadDialogFolderID, file.relativePath)?.sampleData,
              !data.isEmpty else { return }
        hostedPreviewSampleData?(data)
    }

    private func stopLoadDialogAudition() {
        hostedEndAudition?()
    }
}

// MARK: - Display helpers

extension SampleSlot {
    /// Cosmetic sample name (editable) with a fallback to the loaded filename
    /// stem (no path, no extension).
    var cosmeticFileName: String {
        if !displayFileName.isEmpty {
            return displayFileName
        }
        if !sourceFileName.isEmpty {
            return SampleStore.normalizedDisplayFileName(sourceFileName)
        }
        if !samplePath.isEmpty {
            return SampleStore.normalizedDisplayFileName(samplePath)
        }
        return ""
    }

    var displayName: String {
        guard !isEmpty else { return "- EMPTY -" }
        if !cosmeticFileName.isEmpty {
            return cosmeticFileName
        }
        return "sample"
    }
}

extension SlotLoopMode {
    var buttonLabel: String {
        switch self {
        case .off: return "OFF"
        case .forward: return "FWD"
        case .alternate: return "ALT"
        }
    }
}

// MARK: - Preset library storage

/// Named preset blobs persisted as private app-group data (separate from the
/// host's `fullState`). Backs the top-bar "Presets" list and "Save" button.
/// Ported 1:1 from oxo_steps `PresetLibrary` (iOS path only).
enum PresetLibrary {
    static let defaultName = "Default"
    /// Why a cap at all: preset audio is EMBEDDED, so one maxed-out preset is
    /// ~15 MB of app-group storage (6 slots x 30 s, base64 in the JSON) and the
    /// user pays for it in device space and in their iCloud backup. On top of
    /// that both preset lists are flat scrolls with no search, so a few hundred
    /// entries is already the practical UI limit. Unbounded would not remove the
    /// failure, it would move it somewhere unreportable (a full disk mid-save).
    /// Raising it further means fixing the UI first, not the number: everything
    /// underneath is one directory listing per open (see `entries(in:)`).
    static let maxPresetCount = 1000

    // OXO DRUMS: the library has four SECTIONS with the same layout (a
    // root + one level of user folders): PRESETS (`User/Presets/
    // *.oxd`, see DrumsCore/DrumsDocument.hpp; the Geist importer
    // writes the same), TRACKS (`User/Tracks/*.oxdtrack`), KITS
    // (`User/Kits/*.oxdkit`) and PADS (`User/Pads/
    // *.oxdpad`) — the Browser's Presets / Tracks / Kits / Pads rows
    // (DrumsLibrary.BrowserRoot). The SAVE dialog serves all four:
    // `section` is the one it is showing (SampleStore.preparePresetDialog
    // sets it, closing resets it); every path below follows it. Only a
    // preset save offers NEW folder; kits / pads list the folders made in
    // the OS. LOADING is the Browser's (the dialog's load mode is unused).
    enum Section {
        case presets, tracks, kits, pads

        var folderName: String {
            switch self {
            case .presets: return "Presets"
            case .tracks: return "Tracks"
            case .kits: return "Kits"
            case .pads: return "Pads"
            }
        }
        var ext: String {
            switch self {
            case .presets: return DrumsStore.presetFileExtension
            case .tracks: return DrumsStore.trackFileExtension
            case .kits: return DrumsStore.kitFileExtension
            case .pads: return DrumsStore.padFileExtension
            }
        }
        /// The root row's label (the Browser's user row, the SAVE dialog's).
        var rootLabel: String { "My " + folderName }
        var noun: String {
            switch self {
            case .presets: return "preset"
            case .tracks: return "track"
            case .kits: return "kit"
            case .pads: return "pad"
            }
        }
        var hasFactory: Bool { self == .presets }
        var offersNewFolder: Bool { self == .presets }
        /// The SAVE dialog's "Consolidate samples" preference of the section.
        var consolidateDefaultsKey: String { "consolidate_" + folderName.lowercased() }
    }

    static var section: Section = .presets
    private static var folderName: String { section.folderName }
    private static var ext: String { section.ext }

    /// The shared container root (sample paths are relative to it).
    static var appGroupContainerURL: URL? {
        OxoStorage.containerURL
    }

    /// The file name used for one exported preset (same encoded stem as the
    /// library file, so a re-import derives the original name).
    static func exportFileName(for name: String) -> String {
        encodedFileStem(for: name) + "." + ext
    }

    /// The directory name used for one exported library folder (same encoding
    /// as the files, so a re-import derives the original folder name).
    static func exportFolderName(for name: String) -> String {
        encodedFileStem(for: name)
    }

    private static func storageRootURL() -> URL? {
        DrumsLibrary.userRootURL
    }

    private static func rootDirectoryURL(createIfNeeded: Bool) -> URL? {
        guard let root = storageRootURL() else { return nil }
        let dir = root.appendingPathComponent(folderName, isDirectory: true)
        let fm = FileManager.default
        let exists = fm.fileExists(atPath: dir.path)
        if !exists {
            guard createIfNeeded else { return nil }
            try? fm.createDirectory(at: dir, withIntermediateDirectories: true)
        }
        return dir
    }

    /// File-name escaping for library AND exported files. Percent-encoding is
    /// what keeps the round trip lossless (`decodedName` reverses it), but the
    /// escape set stays as SMALL as the file system allows: an exported preset
    /// is something the user reads in Files.app, and "Pad %28loop%29.json"
    /// looks broken. Deliberately still escaped: "/" and ":" (path separators),
    /// "%" (the escape character itself — without it a literal "%28" typed in a
    /// name would decode back as "("), and the characters that are illegal on
    /// the Windows/exFAT volumes an export may be copied to (* ? " < > | \).
    private static let allowedFileStemCharacters = CharacterSet.alphanumerics
        .union(CharacterSet(charactersIn: " -_()[]{}.,;!'&+=@#$^~"))

    /// Hand-rolled instead of `addingPercentEncoding`: that one escapes EVERY
    /// non-ASCII byte whatever the allowed set says, and "P%C3%A2d.json" for
    /// "Pâd" is exactly the noise this escaping is meant to avoid. Non-ASCII
    /// scalars pass through untouched (nothing outside ASCII is special to the
    /// file system) and `removingPercentEncoding` still reverses the result.
    private static func encodedFileStem(for name: String) -> String {
        var stem = ""
        for scalar in name.unicodeScalars {
            if scalar.value > 127 || allowedFileStemCharacters.contains(scalar) {
                stem.unicodeScalars.append(scalar)
            } else {
                for byte in String(scalar).utf8 {
                    stem += String(format: "%%%02X", byte)
                }
            }
        }
        // A leading dot would make the file hidden, and every listing skips
        // hidden files: the preset would silently disappear from the library.
        return stem.hasPrefix(".") ? "%2E" + stem.dropFirst() : stem
    }

    nonisolated static func decodedName(from filename: String) -> String {
        let stem = (filename as NSString).deletingPathExtension
        return stem.removingPercentEncoding ?? stem
    }

    /// OXO DRUMS: where a file loaded through the Browser sits in the
    /// PRESETS library — nil = not in it (a factory / bookmarked folder),
    /// `.some(nil)` = the root, `.some(name)` = one of its folders — so the
    /// top bar's Save proposes the right place.
    static func presetsLibraryFolderName(containing fileURL: URL) -> String?? {
        guard let root = DrumsLibrary.presetsURL?.standardizedFileURL.resolvingSymlinksInPath() else { return nil }
        let parent = fileURL.deletingLastPathComponent().standardizedFileURL.resolvingSymlinksInPath()
        if parent == root { return .some(nil) }
        guard parent.deletingLastPathComponent() == root else { return nil }
        return .some(folderDisplayName(parent))
    }

    /// A DIRECTORY name, decoded. Not `decodedName(from:)`: that one strips a
    /// path extension, which a folder called "808.old" does not have.
    nonisolated private static func folderDisplayName(_ url: URL) -> String {
        let raw = url.lastPathComponent
        return raw.removingPercentEncoding ?? raw
    }

    private static func creationDate(of url: URL) -> Date {
        (try? url.resourceValues(forKeys: [.creationDateKey]))?.creationDate ?? .distantPast
    }

    /// Case-variant directories ("Nick" and "nick") can coexist in the iOS
    /// container, which is case-SENSITIVE — not through this app (every
    /// create path compares case-insensitively), but a restored backup or a
    /// hand-copied library can hold a pair. The FIRST one created is the
    /// master: every spelling resolves to it and the library lists it alone.
    /// The others are not hidden data — they were already unreachable, since
    /// name lookups have always resolved to a single directory (until now,
    /// whichever one the file system happened to enumerate first).
    private static func masterFolderURLs(in rootURL: URL) -> [URL] {
        var masters: [String: URL] = [:]
        for url in folderURLs(in: rootURL) {
            let key = folderDisplayName(url).lowercased()
            if let current = masters[key], creationDate(of: current) <= creationDate(of: url) {
                continue
            }
            masters[key] = url
        }
        return masters.values.sorted {
            folderDisplayName($0).localizedCaseInsensitiveCompare(folderDisplayName($1)) == .orderedAscending
        }
    }

    private static func folderURL(named folderName: String?, createIfNeeded: Bool) -> URL? {
        guard let rootURL = rootDirectoryURL(createIfNeeded: createIfNeeded) else { return nil }
        let trimmed = folderName?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        guard !trimmed.isEmpty else { return rootURL }
        // Resolved by SCANNING, not by re-encoding (see existingFileURL).
        if let existing = masterFolderURLs(in: rootURL).first(where: {
            folderDisplayName($0).caseInsensitiveCompare(trimmed) == .orderedSame
        }) {
            return existing
        }
        guard createIfNeeded else { return nil }
        let url = rootURL.appendingPathComponent(encodedFileStem(for: trimmed), isDirectory: true)
        try? FileManager.default.createDirectory(at: url, withIntermediateDirectories: true)
        return url
    }

    /// Where a preset of that name WOULD be written.
    private static func fileURL(for name: String, in folderName: String?, createIfNeeded: Bool) -> URL? {
        guard let directoryURL = folderURL(named: folderName, createIfNeeded: createIfNeeded) else { return nil }
        return directoryURL
            .appendingPathComponent(encodedFileStem(for: name))
            .appendingPathExtension(ext)
    }

    /// The file that IS on disk for that name (case-insensitive, matching the
    /// `existingPresetName` rule). Resolved by SCANNING and decoding what is
    /// there, never by re-encoding the name: files written by older builds carry
    /// a different escaping (parentheses used to become "%28"), and they must
    /// stay loadable — and get REPLACED, not duplicated, on the next save.
    private static func existingFileURL(matching name: String, in folderName: String?) -> URL? {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty,
              let dir = folderURL(named: folderName, createIfNeeded: false) else { return nil }
        return fileURLs(in: dir).first {
            decodedName(from: $0.lastPathComponent).caseInsensitiveCompare(trimmed) == .orderedSame
        }
    }

    private static func fileURLs(in directoryURL: URL) -> [URL] {
        let urls = (try? FileManager.default.contentsOfDirectory(
            at: directoryURL,
            // Prefetched so `entries(in:)` reads sizes off the listing.
            includingPropertiesForKeys: [.fileSizeKey],
            options: [.skipsHiddenFiles]
        )) ?? []
        return urls
            .filter { $0.pathExtension.lowercased() == ext }
            .sorted { $0.lastPathComponent.localizedCaseInsensitiveCompare($1.lastPathComponent) == .orderedAscending }
    }

    private static func folderURLs(in rootURL: URL) -> [URL] {
        let urls = (try? FileManager.default.contentsOfDirectory(
            at: rootURL,
            includingPropertiesForKeys: [.isDirectoryKey],
            options: [.skipsHiddenFiles]
        )) ?? []
        return urls
            .filter { (try? $0.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) ?? false }
            // A consolidated save's "<name>.samples" folder is the document's.
            .filter { !isConsolidatedSamplesFolderName($0.lastPathComponent) }
            .sorted { $0.lastPathComponent.localizedCaseInsensitiveCompare($1.lastPathComponent) == .orderedAscending }
    }

    static func folderNames() -> [String] {
        guard let rootURL = rootDirectoryURL(createIfNeeded: false) else { return [] }
        return masterFolderURLs(in: rootURL).map(folderDisplayName)
    }

    static func folderExists(named name: String) -> Bool {
        folderNames().contains { $0.caseInsensitiveCompare(name) == .orderedSame }
    }

    /// The library's spelling of `name` (nil when no such folder). The folder
    /// that exists owns the casing: typing "NICK" targets the "Nick" that is
    /// already there instead of making a second folder.
    static func canonicalFolderName(for name: String) -> String? {
        folderNames().first { $0.caseInsensitiveCompare(name) == .orderedSame }
    }

    @discardableResult
    static func createFolder(named name: String) -> Bool {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return false }
        guard !folderExists(named: trimmed) else { return false }
        guard let rootURL = rootDirectoryURL(createIfNeeded: true) else { return false }
        let url = rootURL.appendingPathComponent(encodedFileStem(for: trimmed), isDirectory: true)
        do {
            try FileManager.default.createDirectory(at: url, withIntermediateDirectories: true)
            return true
        } catch {
            return false
        }
    }

    static func folderIsEmpty(named name: String) -> Bool {
        guard let url = folderURL(named: name, createIfNeeded: false) else { return true }
        let contents = (try? FileManager.default.contentsOfDirectory(
            at: url,
            includingPropertiesForKeys: nil,
            options: [.skipsHiddenFiles]
        )) ?? []
        return contents.isEmpty
    }

    @discardableResult
    static func deleteFolder(named name: String) -> Bool {
        guard folderExists(named: name), folderIsEmpty(named: name),
              let url = folderURL(named: name, createIfNeeded: false) else { return false }
        do {
            try FileManager.default.removeItem(at: url)
            return true
        } catch {
            return false
        }
    }

    static func names(in folderName: String?) -> [String] {
        guard let dir = folderURL(named: folderName, createIfNeeded: false) else { return [] }
        return fileURLs(in: dir)
            .map { decodedName(from: $0.lastPathComponent) }
            .sorted { $0.localizedCaseInsensitiveCompare($1) == .orderedAscending }
    }

    /// Names AND sizes out of ONE directory listing. The preset dialog used to
    /// ask for each size separately, and every one of those lookups listed the
    /// directory again: O(n²) main-thread work in an AUv3, ~20 ms at 100 presets
    /// but seconds at a thousand. Keep the single pass.
    static func entries(in folderName: String?) -> [PresetDialogFileEntry] {
        guard let dir = folderURL(named: folderName, createIfNeeded: false) else { return [] }
        return fileURLs(in: dir)
            .map { url in
                let size = (try? url.resourceValues(forKeys: [.fileSizeKey]))?.fileSize
                return PresetDialogFileEntry(name: decodedName(from: url.lastPathComponent),
                                             sizeBytes: size.map(Int64.init))
            }
            .sorted { $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending }
    }

    /// Applied to every name the user TYPES (preset and folder alike). Those
    /// names become file names, and a "/" or ":" would then have to be escaped,
    /// leaving a file that no longer reads like the name shown in the app. Fold
    /// them to "-" at the source instead of refusing the save.
    static func sanitizedTypedName(_ raw: String) -> String {
        let folded = String(raw.map { "/:".contains($0) ? "-" : $0 })
            .trimmingCharacters(in: .whitespacesAndNewlines)
        // Same reasoning for a leading dot: `encodedFileStem` would escape it to
        // keep the file visible, and the file name would stop matching the name.
        return folded.hasPrefix(".") ? "-" + folded.dropFirst() : folded
    }

    static func existingPresetName(matching name: String, in folderName: String?) -> String? {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return nil }
        return names(in: folderName).first {
            $0.caseInsensitiveCompare(trimmed) == .orderedSame
        }
    }

    static func totalPresetCount() -> Int {
        guard let rootURL = rootDirectoryURL(createIfNeeded: false) else { return 0 }
        let rootCount = fileURLs(in: rootURL).count
        let childCount = masterFolderURLs(in: rootURL)
            .reduce(0) { partial, folderURL in
                partial + fileURLs(in: folderURL).count
            }
        return rootCount + childCount
    }

    static func names() -> [String] {
        names(in: nil)
    }

    static func fileURLs() -> [URL] {
        guard let dir = folderURL(named: nil, createIfNeeded: false) else { return [] }
        return fileURLs(in: dir)
    }

    static func data(named name: String, in folderName: String?) -> Data? {
        guard let url = existingFileURL(matching: name, in: folderName) else { return nil }
        return try? Data(contentsOf: url)
    }

    static func data(named name: String) -> Data? {
        data(named: name, in: nil)
    }

    /// OXO DRUMS: the library file itself (its folder is the `$PRESET` root
    /// of the document's sample refs, see DrumsCore/SampleFiles.hpp). The
    /// file that IS there for a load; where a save WOULD write (folder
    /// created) for a save.
    static func fileURL(named name: String, in folderName: String?) -> URL? {
        existingFileURL(matching: name, in: folderName)
    }

    static func saveFileURL(for name: String, in folderName: String?) -> URL? {
        fileURL(for: name, in: folderName, createIfNeeded: true)
    }

    /// OXO DRUMS: the "<name>.samples" folder a consolidated save puts
    /// beside the file; it follows the file on rename / delete.
    static func consolidatedSamplesFolderURL(for fileURL: URL) -> URL {
        let name = decodedName(from: fileURL.lastPathComponent)
        return fileURL.deletingLastPathComponent()
            .appendingPathComponent(consolidatedSamplesFolderName(for: name), isDirectory: true)
    }

    /// `<name>.samples` with the engine's file-stem rule (DrumsCore/
    /// SampleFiles.hpp SanitizeFileStem): path separators and the characters
    /// common file systems refuse become "-", trailing blanks / dots go.
    static func consolidatedSamplesFolderName(for documentName: String) -> String {
        var stem = ""
        for scalar in documentName.unicodeScalars {
            if scalar.value < 32 || "/\\:*?\"<>|".unicodeScalars.contains(scalar) {
                stem.append("-")
            } else {
                stem.unicodeScalars.append(scalar)
            }
        }
        while let last = stem.last, last == " " || last == "." { stem.removeLast() }
        while stem.first == " " { stem.removeFirst() }
        return (stem.isEmpty ? "sample" : stem) + consolidatedSamplesFolderSuffix
    }

    /// Every "<name>.samples" folder ends with this: the SAVE dialog's
    /// FOLDERS column and the Browser hide them (they are a document's, not
    /// places to save into).
    nonisolated static let consolidatedSamplesFolderSuffix = ".samples"

    nonisolated static func isConsolidatedSamplesFolderName(_ name: String) -> Bool {
        name.lowercased().hasSuffix(consolidatedSamplesFolderSuffix)
    }

    @discardableResult
    static func save(_ name: String, in folderName: String?, data: Data) -> Bool {
        guard let url = fileURL(for: name, in: folderName, createIfNeeded: true) else { return false }
        // Drop the file that is there under a DIFFERENT spelling of the same
        // name, or the library would show the preset twice. Two ways to get
        // there: a case-only rename ("ABC" over "ABc" — the container volume is
        // case-insensitive, so the write lands on the same file but leaves the
        // old directory entry), and an older build's escaping ("%28" vs "(").
        if let existingURL = existingFileURL(matching: name, in: folderName),
           existingURL.lastPathComponent != url.lastPathComponent {
            try? FileManager.default.removeItem(at: existingURL)
        }
        do {
            try data.write(to: url, options: .atomic)
            return true
        } catch {
            return false
        }
    }

    @discardableResult
    static func save(_ name: String, data: Data) -> Bool {
        save(name, in: nil, data: data)
    }

    /// OXO DRUMS: the "<name>.samples" folder a consolidated save left
    /// beside the file, when there is one (the delete confirm names it).
    static func consolidatedSamplesFolderURL(named name: String, in folderName: String?) -> URL? {
        guard let url = existingFileURL(matching: name, in: folderName) else { return nil }
        let folder = consolidatedSamplesFolderURL(for: url)
        var isDirectory: ObjCBool = false
        return FileManager.default.fileExists(atPath: folder.path, isDirectory: &isDirectory) && isDirectory.boolValue
            ? folder : nil
    }

    @discardableResult
    static func delete(_ name: String, in folderName: String?) -> Bool {
        guard let url = existingFileURL(matching: name, in: folderName) else { return false }
        do {
            // The consolidated samples go with the file (nothing else can
            // reference them: they were copied for this document alone).
            if let samples = consolidatedSamplesFolderURL(named: name, in: folderName) {
                try FileManager.default.removeItem(at: samples)
            }
            try FileManager.default.removeItem(at: url)
            return true
        } catch {
            return false
        }
    }

    static func delete(_ name: String) {
        _ = delete(name, in: nil)
    }

    // MARK: - Factory presets (read-only, the installed Factory library)

    /// OXO DRUMS: the Factory library's `Presets` (DrumsLibrary.factoryRootURL,
    /// the Browser's "Presets" row): what is in the repo folder is exactly
    /// what the Factory row shows. File names are used as-is (no
    /// percent-encoding round trip): factory presets are authored, not
    /// saved through the dialog. The dialog's LOAD mode is unused since the
    /// Browser loads (2026-09-29); kept for the resume-in-Factory bookkeeping.
    private static var factoryRootURL: URL? {
        guard section.hasFactory else { return nil }
        return DrumsLibrary.factoryRootURL?.appendingPathComponent(section.folderName, isDirectory: true)
    }

    private static func factoryDirectoryURL(pathComponents: [String]) -> URL? {
        guard var url = factoryRootURL else { return nil }
        for component in pathComponents {
            guard !component.isEmpty, component != ".", component != "..",
                  !component.contains("/") else { return nil }
            url.appendPathComponent(component, isDirectory: true)
        }
        return url
    }

    /// Directories first, then presets, both name-sorted (same ordering as
    /// the LOAD sample dialog).
    static func factoryEntries(pathComponents: [String]) -> [PresetDialogFileEntry] {
        guard let directoryURL = factoryDirectoryURL(pathComponents: pathComponents) else { return [] }
        let keys: [URLResourceKey] = [.isDirectoryKey, .fileSizeKey]
        let urls = (try? FileManager.default.contentsOfDirectory(
            at: directoryURL,
            includingPropertiesForKeys: keys,
            options: [.skipsHiddenFiles]
        )) ?? []

        var directories: [PresetDialogFileEntry] = []
        var files: [PresetDialogFileEntry] = []
        for url in urls {
            let values = try? url.resourceValues(forKeys: Set(keys))
            if values?.isDirectory == true {
                directories.append(PresetDialogFileEntry(
                    name: url.lastPathComponent, sizeBytes: nil, isDirectory: true))
            } else if url.pathExtension.lowercased() == ext {
                files.append(PresetDialogFileEntry(
                    name: url.deletingPathExtension().lastPathComponent,
                    sizeBytes: (values?.fileSize).map(Int64.init)))
            }
        }
        let byName: (PresetDialogFileEntry, PresetDialogFileEntry) -> Bool = {
            $0.name.localizedCaseInsensitiveCompare($1.name) == .orderedAscending
        }
        return directories.sorted(by: byName) + files.sorted(by: byName)
    }

    static func factoryFileURL(named name: String, pathComponents: [String]) -> URL? {
        guard !name.isEmpty, !name.contains("/"), name != ".", name != "..",
              let directoryURL = factoryDirectoryURL(pathComponents: pathComponents) else { return nil }
        return directoryURL
            .appendingPathComponent(name)
            .appendingPathExtension(ext)
    }

    static func factoryData(named name: String, pathComponents: [String]) -> Data? {
        factoryFileURL(named: name, pathComponents: pathComponents).flatMap { try? Data(contentsOf: $0) }
    }
}

