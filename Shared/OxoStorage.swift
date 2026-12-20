//
//  OxoStorage.swift
//  Shared storage roots, platform-switched.
//
//  Two roots:
//  - SUPPORT (`containerURL`): technical files — themes, prefs,
//    clipboards, the library location. macOS: ~/Library/Application
//    Support/Oxo Music/Oxo Drums; iOS: the app group container.
//  - LIBRARY (`libraryURL`, the engine's `$LIBRARY` / "data folder"): the
//    user's CONTENT — `User/{Presets,Tracks,Kits,Pads,Samples,Recordings,
//    Generated/{Processed,Imported,Dragged Samples}}` and `Packs/<pack>/`.
//    macOS: the Settings' "Library location" (`library_location.txt` in
//    the support folder, read by the C++ DefaultDataFolder too so a
//    headless restore agrees), else ~/Music/Oxo Music/Oxo Drums; iOS: the
//    app group container (the appex can read nothing else).
//  Defaults: app-group defaults on iOS (shared between the standalone app
//  and every plugin instance), a plain suite on macOS — there is no app
//  group outside the App Store sandbox.
//

import Foundation

enum OxoStorage {
    static let appGroupID = "group.com.oxo.music.oxodrums"

    /// The SUPPORT root (themes, clipboards, library location).
    static var containerURL: URL? {
        #if os(macOS)
        guard let support = FileManager.default.urls(
            for: .applicationSupportDirectory, in: .userDomainMask).first else { return nil }
        let root = support
            .appendingPathComponent("Oxo Music", isDirectory: true)
            .appendingPathComponent("Oxo Drums", isDirectory: true)
        try? FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        return root
        #else
        return FileManager.default.containerURL(forSecurityApplicationGroupIdentifier: appGroupID)
        #endif
    }

    // MARK: Library

    /// DrumsCore/SampleFiles.hpp `kLibraryLocationFile`.
    static let libraryLocationFileName = "library_location.txt"
    static let userFolderName = "User"
    static let packsFolderName = "Packs"
    static let generatedFolderName = "Generated"

    /// `~/Music/Oxo Music/Oxo Drums` (macOS), the container (iOS).
    static var defaultLibraryURL: URL? {
        #if os(macOS)
        guard let music = FileManager.default.urls(for: .musicDirectory, in: .userDomainMask).first else { return nil }
        return music
            .appendingPathComponent("Oxo Music", isDirectory: true)
            .appendingPathComponent("Oxo Drums", isDirectory: true)
        #else
        return containerURL
        #endif
    }

    /// The location the user chose in Settings, nil = the default. Same
    /// parse as the engine's `LibraryLocationOverride` (trimmed, absolute).
    static var libraryLocationOverride: URL? {
        #if os(macOS)
        guard let file = containerURL?.appendingPathComponent(libraryLocationFileName),
              let text = try? String(contentsOf: file, encoding: .utf8) else { return nil }
        let path = text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard path.hasPrefix("/") else { return nil }
        return URL(fileURLWithPath: path, isDirectory: true).standardizedFileURL
        #else
        return nil
        #endif
    }

    /// JUST SWITCHES the pointer (nothing is moved): nil / the default =
    /// the file goes. False when the file could not be written.
    @discardableResult
    static func setLibraryLocation(_ url: URL?) -> Bool {
        #if os(macOS)
        guard let file = containerURL?.appendingPathComponent(libraryLocationFileName) else { return false }
        guard let chosen = url?.standardizedFileURL,
              chosen.path != defaultLibraryURL?.standardizedFileURL.path else {
            try? FileManager.default.removeItem(at: file)
            return true
        }
        return (try? chosen.path.write(to: file, atomically: true, encoding: .utf8)) != nil
        #else
        return false
        #endif
    }

    /// The LIBRARY root (created).
    static var libraryURL: URL? {
        guard let root = libraryLocationOverride ?? defaultLibraryURL else { return nil }
        try? FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
        return root
    }

    /// `<library>/User` (created).
    static var userURL: URL? { libraryFolder(userFolderName) }

    /// `<library>/Packs` (created): one sub-folder per pack, whatever is
    /// inside is the pack's business.
    static var packsURL: URL? { libraryFolder(packsFolderName) }

    /// `<library>/User/Generated` (created): audio the app wrote for the
    /// user (Processed, Imported, Dragged Samples) — referenced by documents
    /// and DAW projects, never swept.
    static var generatedURL: URL? { libraryFolder(userFolderName + "/" + generatedFolderName) }

    private static func libraryFolder(_ relative: String) -> URL? {
        guard let root = libraryURL else { return nil }
        let url = root.appendingPathComponent(relative, isDirectory: true)
        try? FileManager.default.createDirectory(at: url, withIntermediateDirectories: true)
        return url
    }

    /// Defaults shared across instances (MIDI mappings, tips flag, tier).
    static var sharedDefaults: UserDefaults {
        #if os(macOS)
        return UserDefaults(suiteName: "com.oxo.music.oxodrums") ?? .standard
        #else
        return UserDefaults(suiteName: appGroupID) ?? .standard
        #endif
    }
}
