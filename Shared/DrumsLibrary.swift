//
//  DrumsLibrary.swift
//  Oxo Drums — the user's library of presets, tracks, kits and pads, and
//  the Browser's fixed places.
//
//  USER files live in the LIBRARY (`OxoStorage.libraryURL`: the Settings'
//  "Library location", default ~/Music/Oxo Music/Oxo Drums; the app-group
//  container on iPad): `User/Presets/*.oxd`, `User/Tracks/*.oxdtrack`,
//  `User/Kits/*.oxdkit`, `User/Pads/*.oxdpad`, `User/Samples` (the user's
//  own audio), `User/Recordings` (takes) — the SAVE dialogs write there
//  (`PresetLibrary`, one section each; a preset save can create a
//  sub-folder, tracks / kits / pads only browse the ones made in the OS).
//  `User/Generated/{Processed,Imported,Dragged Samples}` = audio the app
//  wrote (never listed). PACKS: `Packs/<pack>/` — any folder copied there
//  is a pack, whatever is inside is its business (one Browser row each).
//  FACTORY files: read-only, `<factory>/{Samples,Presets,Tracks,Kits,Pads}`.
//  TWO factories (sources `Shared/Resources/Factory` = the FREE starter,
//  `Shared/Resources/Oxo Factory` = the PAID content, a superset): on the
//  mac they are NOT in the plugin bundle (the AUv2 embeds its own copy of
//  the VST3, the content would ship twice): the INSTALLERS put them in
//  `/Library/Application Support/Oxo Music/Oxo Drums/{Factory,Oxo Factory}`
//  (the plug-in's installer the free one, the content installer the paid
//  one), shared by both plug-ins (a dev machine symlinks those paths to the
//  repo folders); `factoryRootURL` = the Oxo Factory when installed, else
//  the free one — never both. On iPad the Oxo Factory stays in the appex
//  bundle (the IAP unlocks the panel, not content). Factory documents
//  reference the shared `<factory>/Samples`
//  as `$FACTORY/...` (DrumsCore/SampleFiles.hpp, `DefaultFactoryFolder` =
//  the same path); everything in the library is `$LIBRARY/...`.
//
//  The Browser's FOLDERS column has four SECTIONS (`BrowserSection`):
//  FACTORY (untitled: Demos / Presets / Tracks / Kits / Pads / Samples of
//  the factory library), USER
//  (Demos / Presets / Tracks / Kits / Pads / Samples, Recordings =
//  `SampleStore.recordingsFolderID`, not a BrowserRoot; Demos / Presets
//  only when the folder exists, `BrowserRoot.isShown`), PACKS (one row per pack,
//  `packFolderID`; hidden when none is installed), FAVOURITES (the
//  bookmarked folders).
//

import Foundation

enum DrumsLibrary {
    private static let freeFactoryFolderName = "Factory"
    private static let oxoFactoryFolderName = "Oxo Factory"
    static let samplesFolderName = "Samples"
    /// Preset documents (`.oxd`) like `Presets`, a row of its own.
    static let demosFolderName = "Demos"
    static let recordingsFolderName = "Recordings"
    static let draggedSamplesFolderName = "Dragged Samples"
    static let audioFileExtensions: Set<String> = [
        "wav", "aif", "aiff", "aifc", "caf", "mp3", "m4a", "mp4", "aac", "flac",
    ]

    /// The user's `User` root in the library (created).
    static var userRootURL: URL? { OxoStorage.userURL }

    /// The factory library (`$FACTORY`): on the mac the installed `Oxo
    /// Factory` when its `Samples` folder exists, else the free `Factory`
    /// (C++ `PickFactoryFolder`), re-picked with the engine's at every
    /// Browser relist and editor open (`repickFactoryRoot`: an install while
    /// the host runs shows without a restart); on iOS `Resources/Oxo Factory`
    /// of the bundle this code runs in (the appex; Bundle.main would be the
    /// HOST), fixed. It may not be there (`factoryLibraryInstalled`).
    /// SYMLINK RESOLVED (a dev machine links it to the repo):
    /// `contentsOfDirectory(at:)` does not follow a link to a directory
    /// ("Not a directory"). The engine's `$FACTORY` matches the real path too.
    static var factoryRootURL: URL? {
        factoryRootLock.lock(); defer { factoryRootLock.unlock() }
        return pickedFactory.url
    }

    static var oxoFactoryInstalled: Bool {
        factoryRootLock.lock(); defer { factoryRootLock.unlock() }
        return pickedFactory.paid
    }

    /// Picks `factoryRootURL` again (mac); true when it changed.
    @discardableResult
    static func repickFactoryRoot() -> Bool {
#if os(macOS)
        let picked = pickFactoryRoot()
        factoryRootLock.lock(); defer { factoryRootLock.unlock() }
        guard picked.url != pickedFactory.url || picked.paid != pickedFactory.paid else { return false }
        pickedFactory = picked
        return true
#else
        return false
#endif
    }

    private static let factoryRootLock = NSLock()
    private static var pickedFactory: (url: URL?, paid: Bool) = pickFactoryRoot()

    private static func pickFactoryRoot() -> (url: URL?, paid: Bool) {
#if os(macOS)
        let parent = URL(fileURLWithPath: "/Library/Application Support/Oxo Music/Oxo Drums", isDirectory: true)
        let paid = parent.appendingPathComponent(oxoFactoryFolderName, isDirectory: true)
        var isDirectory: ObjCBool = false
        let paidInstalled = FileManager.default.fileExists(
            atPath: paid.appendingPathComponent(samplesFolderName).path, isDirectory: &isDirectory) && isDirectory.boolValue
        let url = (paidInstalled ? paid : parent.appendingPathComponent(freeFactoryFolderName, isDirectory: true))
            .resolvingSymlinksInPath()
        return (url, paidInstalled)
#else
        let url = Bundle(for: SampleStore.self).resourceURL?
            .appendingPathComponent(oxoFactoryFolderName, isDirectory: true)
        return (url, true)
#endif
    }

    /// The factory folder exists (a symlink to one counts).
    static var factoryLibraryInstalled: Bool {
        guard let url = factoryRootURL else { return false }
        var isDirectory: ObjCBool = false
        return FileManager.default.fileExists(atPath: url.path, isDirectory: &isDirectory) && isDirectory.boolValue
    }

    /// NOT created: the PRESETS row shows only when the folder exists
    /// (the first save creates it, `PresetLibrary`).
    static var presetsURL: URL? {
        userRootURL?.appendingPathComponent(PresetLibrary.Section.presets.folderName, isDirectory: true)
    }
    static var tracksURL: URL? { userFolderURL(.tracks) }
    static var kitsURL: URL? { userFolderURL(.kits) }
    static var padsURL: URL? { userFolderURL(.pads) }

    private static func userFolderURL(_ section: PresetLibrary.Section) -> URL? {
        userFolderURL(named: section.folderName)
    }

    /// `User/<name>` (created).
    static func userFolderURL(named name: String) -> URL? {
        guard let root = userRootURL else { return nil }
        let url = root.appendingPathComponent(name, isDirectory: true)
        try? FileManager.default.createDirectory(at: url, withIntermediateDirectories: true)
        return url
    }

    /// `User/Recordings` (created): the takes.
    static var recordingsURL: URL? { userFolderURL(named: recordingsFolderName) }

    /// `User/Generated/Dragged Samples`: the audio editor's drag-out files.
    /// NOT a temp folder — Live / Reaper / Bitwig reference a dropped file
    /// in place until the user collects it, so it is never swept by us.
    static var draggedSamplesURL: URL? {
        OxoStorage.generatedURL?.appendingPathComponent(draggedSamplesFolderName, isDirectory: true)
    }

    // MARK: Packs

    /// A pack's FOLDERS row id: `pack:<folder name>`.
    static let packFolderIDPrefix = "pack:"

    static func packFolderID(_ packName: String) -> String { packFolderIDPrefix + packName }

    static func packName(fromFolderID id: String) -> String? {
        id.hasPrefix(packFolderIDPrefix) ? String(id.dropFirst(packFolderIDPrefix.count)) : nil
    }

    /// The folder behind a pack row (nil = not a pack id / no library).
    static func packURL(folderID id: String) -> URL? {
        guard let name = packName(fromFolderID: id), !name.isEmpty, !name.contains("/") else { return nil }
        return OxoStorage.packsURL?.appendingPathComponent(name, isDirectory: true)
    }

    /// The installed packs: every visible sub-folder of `Packs`, by name.
    static func installedPackNames() -> [String] {
        guard let packs = OxoStorage.packsURL,
              let urls = try? FileManager.default.contentsOfDirectory(
                at: packs, includingPropertiesForKeys: [.isDirectoryKey], options: [.skipsHiddenFiles]) else { return [] }
        return urls
            .filter { (try? $0.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) ?? false }
            .map(\.lastPathComponent)
            .sorted { $0.localizedCaseInsensitiveCompare($1) == .orderedAscending }
    }

    // MARK: Browser

    /// The FOLDERS column's titled sections, in order.
    enum BrowserSection: CaseIterable {
        case factory, user, packs, favourites

        var title: String {
            switch self {
            case .factory: return "FACTORY"
            case .user: return "USER"
            case .packs: return "PACKS"
            case .favourites: return "FAVOURITES"
            }
        }

        /// The section a FOLDERS row belongs to (a bookmark = deletable).
        static func of(folderID id: String, deletable: Bool) -> BrowserSection {
            if deletable { return .favourites }
            if packName(fromFolderID: id) != nil { return .packs }
#if os(iOS) && DEBUG
            if id == BrowserRoot.debugStorage.rawValue { return .factory }
#endif
            if BrowserRoot(rawValue: id)?.isFactory == true { return .factory }
            return .user
        }
    }

    /// The Browser's fixed places, in list order: the factory library's
    /// Demos / Presets / Tracks / Kits / Pads / Samples (`Factory/<folder>`,
    /// read-only; Tracks = a new instance's place), then the user's Demos /
    /// Presets / Tracks / Kits / Pads / Samples (Recordings follows,
    /// `SampleStore.recordingsFolderID`). Demos / Presets: listed only when
    /// the folder exists (`isShown`), never created by the listing.
    /// The two sections share the row names. The raw value is the
    /// `LoadDialogFolder.id` (never a bookmark's UUID).
    enum BrowserRoot: String, CaseIterable {
        case factoryDemos = "factory_demos"
        case factoryPresets = "factory_presets"
        case factoryTracks = "factory_tracks"
        case factoryKits = "factory_kits"
        case factoryPads = "factory_pads"
        case factorySamples = "factory_samples"
#if os(iOS) && DEBUG
        case debugStorage = "debug_storage"
#endif
        case userDemos = "user_demos"
        case userPresets = "user_presets"
        case userTracks = "user_tracks"
        case userKits = "user_kits"
        case userPads = "user_pads"
        case userSamples = "user_samples"

        /// The document section of the row (nil = a Samples row).
        var section: PresetLibrary.Section? {
            switch self {
            case .factoryDemos, .userDemos, .factoryPresets, .userPresets: return .presets
            case .factoryTracks, .userTracks: return .tracks
            case .factoryKits, .userKits: return .kits
            case .factoryPads, .userPads: return .pads
            case .factorySamples, .userSamples: return nil
#if os(iOS) && DEBUG
            case .debugStorage: return nil
#endif
            }
        }

        /// Inside the read-only factory library.
        var isFactory: Bool {
            switch self {
            case .factoryDemos, .factoryPresets, .factoryTracks, .factoryKits, .factoryPads, .factorySamples: return true
            case .userDemos, .userPresets, .userTracks, .userKits, .userPads, .userSamples: return false
#if os(iOS) && DEBUG
            case .debugStorage: return false
#endif
            }
        }

        /// Demos / Presets: a row only when the folder exists.
        var isOptional: Bool {
            switch self {
            case .factoryDemos, .userDemos, .factoryPresets, .userPresets: return true
            default: return false
            }
        }

        var title: String {
            switch self {
            case .factoryDemos, .userDemos: return demosFolderName
#if os(iOS) && DEBUG
            case .debugStorage: return "Storage"
#endif
            default: return section?.folderName ?? samplesFolderName
            }
        }

        /// The row's folder; an optional row's is never created here.
        var url: URL? {
#if os(iOS) && DEBUG
            if self == .debugStorage { return OxoStorage.containerURL }
#endif
            if isFactory { return DrumsLibrary.factoryRootURL?.appendingPathComponent(title, isDirectory: true) }
            if isOptional { return DrumsLibrary.userRootURL?.appendingPathComponent(title, isDirectory: true) }
            return DrumsLibrary.userFolderURL(named: title)
        }

        /// Listed in the FOLDERS column: always, an optional row when its
        /// folder exists (a symlink to one counts).
        var isShown: Bool {
            guard isOptional else { return true }
            guard let url else { return false }
            var isDirectory: ObjCBool = false
            return FileManager.default.fileExists(atPath: url.path, isDirectory: &isDirectory) && isDirectory.boolValue
        }

        static let ids: Set<String> = Set(allCases.map(\.rawValue))
    }
}
