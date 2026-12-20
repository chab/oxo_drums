//
//  SampleLibrary.swift
//  OxoDrumsAudioUnit
//
//  The Browser (OXO DRUMS) browses three kinds of places:
//    Roots       — `DrumsLibrary.BrowserRoot`: the Factory library's
//                  {Samples,Presets,Tracks,Kits,Pads} (read-only, installed
//                  outside the bundle on the mac) and the user's
//                  User/{Presets,Tracks,Kits,Pads,Samples} + the packs
//                  (`listEntries(rootURL:)`).
//    Recordings  — writable, `<library>/User/Recordings` (the app-group
//                  container on iPad, so the app and the AU extension share
//                  it; a take's source folder, newest first).
//    Others      — security-scoped bookmarked folders added by the user.
//  Simple's Factory samples folder (`factoryURL`) is kept as a place the
//  bridge resolves; the bundle ships none.
//

import Foundation

enum SampleLibraryError: Error {
    case containerUnavailable
    case folderUnavailable
}

final class SampleLibrary {

    static let appGroupID = "group.com.oxo.music.oxodrums"
    static let factoryFolderName = "Factory"
    static let recordingsFolderName = "Recordings"
    /// Frame count to clip to, or nil when the audio already fits. Samples are
    /// embedded in presets and host sessions, and all instances of an AUv3
    /// share one process footprint, so a slot only takes so much.
    private static func lengthCap(_ frameCount: Int, sampleRate: Double) -> Int? {
        let cap = Int((Double(SamplePreset.maxSampleSeconds) * max(sampleRate, 1)).rounded())
        return frameCount > cap ? cap : nil
    }

    /// Extensions offered in the LOAD dialog (AVAudioFile-readable).
    static let audioFileExtensions: Set<String> = DrumsLibrary.audioFileExtensions
    /// OXO DRUMS: the documents (preset / kit / pad) and Geist files are
    /// browsed beside the audio files (own icons; a pick loads the kit into
    /// the selected engine, the pad into the selected pad, a preset
    /// replaces everything, a Geist file goes through the engine's importer).
    static let browsedFileExtensions: Set<String> =
        audioFileExtensions.union(DrumsStore.documentFileExtensions).union(DrumsStore.geistFileExtensions)

    private let fileManager = FileManager.default

    init() {
        removeLegacyContainerFactoryFolder()
    }

    var containerURL: URL? {
        OxoStorage.containerURL
    }

    /// Factory content is read in place, read-only, no runtime copy: the
    /// installed library on the mac, the appex bundle on iOS
    /// (`DrumsLibrary.factoryRootURL`).
    var factoryURL: URL? { DrumsLibrary.factoryRootURL }

    /// Factory used to be copied into the app-group container (and before
    /// that, synthesized there). Sweep the stale copy from old installs once;
    /// presets embed their audio, so nothing can reference these files.
    private func removeLegacyContainerFactoryFolder() {
        guard let url = containerURL?.appendingPathComponent(Self.factoryFolderName, isDirectory: true),
              fileManager.fileExists(atPath: url.path) else { return }
        try? fileManager.removeItem(at: url)
    }

    /// `<library>/User/Recordings` (OXO DRUMS: the takes live in the user's
    /// library, beside what references them).
    var recordingsURL: URL? { DrumsLibrary.recordingsURL }

    private func resolvedDirectoryURL(rootURL: URL, pathComponents: [String]) -> URL? {
        var url = rootURL
        for component in pathComponents {
            if component.isEmpty || component == "." || component == ".." {
                return nil
            }
            url.appendPathComponent(component, isDirectory: true)
        }
        return url
    }

    func resolveFileURLForLoadDialog(rootURL: URL, relativePath: String) -> URL? {
        resolvedFileURL(rootURL: rootURL, relativePath: relativePath)
    }

    private func resolvedFileURL(rootURL: URL, relativePath: String) -> URL? {
        let components = relativePath.split(separator: "/").map(String.init)
        guard !components.isEmpty else { return nil }

        var url = rootURL
        for component in components {
            if component.isEmpty || component == "." || component == ".." {
                return nil
            }
            url.appendPathComponent(component, isDirectory: false)
        }
        return url
    }

    /// File ordering inside a folder. Directories always sort by name first.
    enum FileSort {
        case nameAscending
        /// Newest first. Recording names start with the SLOT number, so
        /// sorting them by name would group takes by slot, not by date.
        case newestFirst
    }

    /// OXO DRUMS: a Browser root (`DrumsLibrary.BrowserRoot.url`): sub-folders
    /// first, then the browsable files, hidden files and the documents'
    /// "<name>.samples" folders skipped; nil = the folder is not there (a
    /// factory tree the bundle does not ship).
    func listEntries(rootURL: URL, pathComponents: [String]) -> [LoadDialogFileEntry]? {
        listEntries(rootURL: rootURL, pathComponents: pathComponents, fileSort: .nameAscending,
                    hidesConsolidatedFolders: true)
    }

#if os(iOS) && DEBUG
    func listAllEntries(rootURL: URL, pathComponents: [String]) -> [LoadDialogFileEntry]? {
        listEntries(rootURL: rootURL, pathComponents: pathComponents, fileSort: .nameAscending,
                    hidesConsolidatedFolders: false, allFiles: true)
    }
#endif

    /// The directory behind a Browser path under `rootURL` (Show in Finder).
    func directoryURL(rootURL: URL, pathComponents: [String]) -> URL? {
        resolvedDirectoryURL(rootURL: rootURL, pathComponents: pathComponents)
    }

    private func listEntries(
        rootURL: URL,
        pathComponents: [String],
        fileSort: FileSort,
        hidesConsolidatedFolders: Bool = false,
        allFiles: Bool = false
    ) -> [LoadDialogFileEntry]? {
        guard let directoryURL = resolvedDirectoryURL(rootURL: rootURL, pathComponents: pathComponents) else {
            return nil
        }
        // Only query iCloud downloading status when the directory itself lives
        // in iCloud/FileProvider: avoids per-entry FileProvider heuristics on
        // local Factory / User / Pack folders.
        let isUbiquitousDirectory = fileManager.isUbiquitousItem(at: directoryURL)
        var keys: [URLResourceKey] = [.isDirectoryKey, .fileSizeKey]
        if isUbiquitousDirectory { keys.append(.ubiquitousItemDownloadingStatusKey) }
        if fileSort == .newestFirst { keys.append(.contentModificationDateKey) }
        let keySet = Set(keys)
        guard let contents = try? fileManager.contentsOfDirectory(
            at: directoryURL,
            includingPropertiesForKeys: keys,
            options: [.skipsHiddenFiles]
        ) else {
            return nil
        }

        var directories: [LoadDialogFileEntry] = []
        var files: [(entry: LoadDialogFileEntry, modified: Date)] = []
        for url in contents {
            let values = try? url.resourceValues(forKeys: keySet)
            let isDirectory = values?.isDirectory ?? false
            let name = url.lastPathComponent
            let relativeParts = pathComponents + [name]
            let relativePath = relativeParts.joined(separator: "/")

            if isDirectory {
                if hidesConsolidatedFolders, PresetLibrary.isConsolidatedSamplesFolderName(name) { continue }
                // No size: measuring one meant walking the whole sub-tree
                // (a pack root = every file of the pack) for a figure no
                // list shows any more.
                directories.append(
                    LoadDialogFileEntry(
                        relativePath: relativePath,
                        name: name,
                        isDirectory: true,
                        sizeBytes: nil)
                )
                continue
            }

            if !allFiles {
                guard Self.browsedFileExtensions.contains(url.pathExtension.lowercased()) else { continue }
            }
            let isDownloaded: Bool
            if isUbiquitousDirectory {
                let downloadingStatus = values?.ubiquitousItemDownloadingStatus
                isDownloaded = downloadingStatus == nil
                    || downloadingStatus == .current
                    || downloadingStatus == .downloaded
            } else {
                isDownloaded = true
            }
            files.append((
                LoadDialogFileEntry(
                    relativePath: relativePath,
                    name: name,
                    isDirectory: false,
                    sizeBytes: Int64(values?.fileSize ?? 0),
                    isDownloaded: isDownloaded),
                fileSort == .newestFirst ? (values?.contentModificationDate ?? .distantPast) : .distantPast
            ))
        }

        directories.sort { $0.name.localizedStandardCompare($1.name) == .orderedAscending }
        switch fileSort {
        case .nameAscending:
            files.sort { $0.entry.name.localizedStandardCompare($1.entry.name) == .orderedAscending }
        case .newestFirst:
            // Same-second takes keep a stable order through the name fallback.
            files.sort {
                $0.modified == $1.modified
                    ? $0.entry.name.localizedStandardCompare($1.entry.name) == .orderedDescending
                    : $0.modified > $1.modified
            }
        }
        return directories + files.map(\.entry)
    }

    private func folderSizeBytes(at directoryURL: URL) -> Int64 {
        let keys: [URLResourceKey] = [.isRegularFileKey, .fileSizeKey]
        guard let enumerator = fileManager.enumerator(
            at: directoryURL,
            includingPropertiesForKeys: keys,
            options: [.skipsHiddenFiles],
            errorHandler: nil
        ) else {
            return 0
        }

        var totalSize: Int64 = 0
        for case let fileURL as URL in enumerator {
            guard let values = try? fileURL.resourceValues(forKeys: Set(keys)) else { continue }
            guard values.isRegularFile == true else { continue }
            totalSize += Int64(values.fileSize ?? 0)
        }
        return max(0, totalSize)
    }

    private func ensureDirectoryAndMeasureSize(_ directoryURL: URL?) -> Int64 {
        guard let directoryURL else { return 0 }
        try? fileManager.createDirectory(at: directoryURL, withIntermediateDirectories: true)
        return folderSizeBytes(at: directoryURL)
    }

    func factoryFolderSizeBytes() -> Int64 {
        guard let factoryURL else { return 0 }
        return folderSizeBytes(at: factoryURL)
    }

    func recordingsFolderSizeBytes() -> Int64 {
        ensureDirectoryAndMeasureSize(recordingsURL)
    }

    func listFactoryEntries(pathComponents: [String]) -> [LoadDialogFileEntry]? {
        guard let factoryURL else { return nil }
        return listEntries(rootURL: factoryURL, pathComponents: pathComponents)
    }

    func listRecordingsEntries(pathComponents: [String]) -> [LoadDialogFileEntry]? {
        guard let recordingsURL else { return nil }
        try? fileManager.createDirectory(at: recordingsURL, withIntermediateDirectories: true)
        // Takes are browsed newest first: the last thing recorded is what the
        // user is looking for.
        return listEntries(rootURL: recordingsURL, pathComponents: pathComponents, fileSort: .newestFirst)
    }

    /// Recordings only: Factory ships read-only in the bundle and added
    /// folders hold the user's own documents.
    func deleteFileInLoadDialogFolder(_ folderID: String, relativePath: String) -> Bool {
        guard folderID == SampleStore.recordingsFolderID else { return false }
        guard let rootURL = recordingsURL,
              let fileURL = resolvedFileURL(rootURL: rootURL, relativePath: relativePath) else {
            return false
        }

        var isDirectory: ObjCBool = false
        guard fileManager.fileExists(atPath: fileURL.path, isDirectory: &isDirectory), !isDirectory.boolValue else {
            return false
        }

        do {
            try fileManager.removeItem(at: fileURL)
            return true
        } catch {
            return false
        }
    }

    // MARK: - Recordings purge

    /// Takes kept before a purge offer applies. Age comes from the
    /// modification date, the same source the newest-first listing uses.
    static let recordingsPurgeAge: TimeInterval = 7 * 24 * 60 * 60

    /// Top-level takes past the age limit. Subfolders are left alone: we never
    /// create any, so anything nested there was put there deliberately.
    private func recordingsPurgeCandidates() -> [(url: URL, sizeBytes: Int64)] {
        guard let recordingsURL else { return [] }
        let keys: [URLResourceKey] = [.isRegularFileKey, .fileSizeKey, .contentModificationDateKey]
        guard let contents = try? fileManager.contentsOfDirectory(
            at: recordingsURL,
            includingPropertiesForKeys: keys,
            options: [.skipsHiddenFiles]
        ) else {
            return []
        }

        let cutoff = Date().addingTimeInterval(-Self.recordingsPurgeAge)
        return contents.compactMap { url in
            guard let values = try? url.resourceValues(forKeys: Set(keys)),
                  values.isRegularFile == true,
                  let modified = values.contentModificationDate,
                  modified < cutoff else { return nil }
            return (url, Int64(values.fileSize ?? 0))
        }
    }

    /// What a purge would remove right now, for the LOAD dialog offer.
    func recordingsPurgePreview() -> (count: Int, bytes: Int64) {
        let candidates = recordingsPurgeCandidates()
        return (candidates.count, candidates.reduce(0) { $0 + $1.sizeBytes })
    }

    /// Deletes those takes and reports what actually went. Presets embed their
    /// own audio, so this never invalidates saved state.
    func purgeRecordings() -> (count: Int, bytes: Int64) {
        var count = 0
        var bytes: Int64 = 0
        for candidate in recordingsPurgeCandidates() {
            guard (try? fileManager.removeItem(at: candidate.url)) != nil else { continue }
            count += 1
            bytes += candidate.sizeBytes
        }
        return (count, bytes)
    }

    func listRecordings() throws -> [URL] {
        guard let recordingsURL else { return [] }
        try fileManager.createDirectory(at: recordingsURL, withIntermediateDirectories: true)
        let contents = try fileManager.contentsOfDirectory(
            at: recordingsURL, includingPropertiesForKeys: nil, options: [.skipsHiddenFiles])
        return contents
            .filter { $0.pathExtension.lowercased() == "wav" }
            .sorted { $0.lastPathComponent.localizedStandardCompare($1.lastPathComponent) == .orderedAscending }
    }

    // MARK: - Bookmarked folders (LOAD dialog places)

    // Persisted in the app-group defaults so the app and every AU instance
    // share the same folder list across sessions. Each entry stores a
    // security-scoped bookmark to a folder picked in the document picker.
    struct BookmarkedFolder {
        let id: String
        let name: String
    }

    private static let bookmarksDefaultsKey = "oxoBookmarkedFolders"

    private var defaults: UserDefaults? {
        OxoStorage.sharedDefaults
    }

    private func rawBookmarks() -> [[String: Any]] {
        defaults?.array(forKey: Self.bookmarksDefaultsKey) as? [[String: Any]] ?? []
    }

    private func saveRawBookmarks(_ raw: [[String: Any]]) {
        defaults?.set(raw, forKey: Self.bookmarksDefaultsKey)
    }

    func bookmarkedFolders() -> [BookmarkedFolder] {
        rawBookmarks().compactMap { entry in
            guard let id = entry["id"] as? String, let name = entry["name"] as? String else { return nil }
            return BookmarkedFolder(id: id, name: name)
        }
    }

    /// Bookmarks a folder URL fresh out of the document picker. Re-adding an
    /// already-bookmarked folder refreshes its entry instead of duplicating.
    func addBookmarkedFolder(_ url: URL) -> BookmarkedFolder? {
        let accessed = url.startAccessingSecurityScopedResource()
        defer { if accessed { url.stopAccessingSecurityScopedResource() } }
        guard let bookmark = try? url.bookmarkData(options: [], includingResourceValuesForKeys: nil, relativeTo: nil) else {
            return nil
        }

        var raw = rawBookmarks()
        let path = url.standardizedFileURL.path
        raw.removeAll { ($0["path"] as? String) == path }
        let folder = BookmarkedFolder(id: UUID().uuidString, name: url.lastPathComponent)
        raw.append(["id": folder.id, "name": folder.name, "path": path, "bookmark": bookmark])
        saveRawBookmarks(raw)
        return folder
    }

    /// The Browser's favourites re-sorted (a FOLDERS drag): `ids` = the new
    /// order; an entry missing from it keeps its place at the end.
    func reorderBookmarkedFolders(_ ids: [String]) {
        let raw = rawBookmarks()
        let rank = Dictionary(ids.enumerated().map { ($1, $0) }, uniquingKeysWith: { first, _ in first })
        let sorted = raw.enumerated().sorted { a, b in
            let ra = (a.element["id"] as? String).flatMap { rank[$0] } ?? ids.count + a.offset
            let rb = (b.element["id"] as? String).flatMap { rank[$0] } ?? ids.count + b.offset
            return ra < rb
        }.map(\.element)
        saveRawBookmarks(sorted)
    }

    func removeBookmarkedFolder(id: String) {
        var raw = rawBookmarks()
        raw.removeAll { ($0["id"] as? String) == id }
        saveRawBookmarks(raw)
    }

    /// Folders known for THIS process only: the parent folder of a sample
    /// dropped on the waveform. They answer to the same folder-ID API as the
    /// bookmarked places (listing, import), so the slot's "<" / ">" work over
    /// the dropped file's neighbours, but they are never persisted nor shown
    /// in the LOAD dialog: a drag out of a DAW may come from anywhere.
    /// Locked: the Browser lists off the main thread.
    private var transientFolders: [String: URL] = [:]
    private let transientFoldersLock = NSLock()

    func registerTransientFolder(_ url: URL) -> BookmarkedFolder {
        let standardized = url.standardizedFileURL
        transientFoldersLock.lock()
        defer { transientFoldersLock.unlock() }
        if let existing = transientFolders.first(where: { $0.value == standardized }) {
            return BookmarkedFolder(id: existing.key, name: standardized.lastPathComponent)
        }
        let folder = BookmarkedFolder(id: UUID().uuidString, name: standardized.lastPathComponent)
        transientFolders[folder.id] = standardized
        return folder
    }

    private func transientFolder(_ id: String) -> URL? {
        transientFoldersLock.lock()
        defer { transientFoldersLock.unlock() }
        return transientFolders[id]
    }

    /// Resolves a bookmarked folder to a URL, refreshing stale bookmark data
    /// in place. Callers wrap file access in start/stopAccessing themselves.
    /// OXO DRUMS: the file behind a LOAD-dialog entry of a bookmarked / transient
    /// folder (the Browser drags it onto a pad). nil when the folder is gone.
    func fileURL(inBookmarkedFolder id: String, relativePath: String) -> URL? {
        guard let folderURL = resolveBookmarkedFolderURL(id: id) else { return nil }
        return resolveFileURLForLoadDialog(rootURL: folderURL, relativePath: relativePath)
    }

    /// A sub-folder of a bookmarked / transient folder ([] = the folder).
    func directoryURL(inBookmarkedFolder id: String, pathComponents: [String]) -> URL? {
        guard let folderURL = resolveBookmarkedFolderURL(id: id) else { return nil }
        return resolvedDirectoryURL(rootURL: folderURL, pathComponents: pathComponents)
    }

    private func resolveBookmarkedFolderURL(id: String) -> URL? {
        if let transient = transientFolder(id) { return transient }
        var raw = rawBookmarks()
        guard let index = raw.firstIndex(where: { ($0["id"] as? String) == id }),
              let bookmark = raw[index]["bookmark"] as? Data else { return nil }
        var stale = false
        guard let url = try? URL(resolvingBookmarkData: bookmark, options: [], relativeTo: nil, bookmarkDataIsStale: &stale) else {
            return nil
        }
        if stale {
            let accessed = url.startAccessingSecurityScopedResource()
            if let refreshed = try? url.bookmarkData(options: [], includingResourceValuesForKeys: nil, relativeTo: nil) {
                raw[index]["bookmark"] = refreshed
                saveRawBookmarks(raw)
            }
            if accessed { url.stopAccessingSecurityScopedResource() }
        }
        return url
    }

    /// Folder/file entries inside a bookmarked folder/path.
    /// Directories are listed first, then audio files, both sorted by name.
    func listEntries(inBookmarkedFolder id: String, pathComponents: [String]) -> [LoadDialogFileEntry]? {
        guard let url = resolveBookmarkedFolderURL(id: id) else { return nil }
        let accessed = url.startAccessingSecurityScopedResource()
        defer { if accessed { url.stopAccessingSecurityScopedResource() } }
        return listEntries(rootURL: url, pathComponents: pathComponents)
    }

#if os(iOS)
    /// Unlocks the bookmarked Favourite folder containing `url` (if any) for
    /// the duration of `body` so a Browser pick of a sample or document inside
    /// a Favourite folder can be read into memory on iOS.
    func withBookmarkedFolderAccess<R>(containing url: URL, _ body: () -> R) -> R {
        let target = url.standardizedFileURL.resolvingSymlinksInPath().path
        var accessed: URL?
        for folder in bookmarkedFolders() {
            guard let root = resolveBookmarkedFolderURL(id: folder.id) else { continue }
            let rootPath = root.standardizedFileURL.resolvingSymlinksInPath().path
            let prefix = rootPath.hasSuffix("/") ? rootPath : rootPath + "/"
            if target == rootPath || target.hasPrefix(prefix) {
                if root.startAccessingSecurityScopedResource() { accessed = root }
                break
            }
        }
        defer { accessed?.stopAccessingSecurityScopedResource() }
        return body()
    }
#else
    func withBookmarkedFolderAccess<R>(containing url: URL, _ body: () -> R) -> R {
        body()
    }
#endif

    // MARK: - Import (convert into the library format, data-first)

    /// Reads any audio file into the embedded sample format, AS IS: a WAV
    /// the codec reads (any PCM depth, any rate) is embedded byte for byte
    /// when it fits, anything else goes through AVAudioFile at its native
    /// rate. HD rule: nothing is resampled or requantized — the sample keeps
    /// the rate it came with and the engine steps against the host rate.
    static func embeddedSampleData(fileURL: URL) throws -> (sampleData: Data, frameCount: Int, truncated: Bool) {
        if let raw = try? Data(contentsOf: fileURL),
           let decoded = SampleWaveCodec.decode(raw) {
            let channels = max(decoded.channels, 1)
            let frames = decoded.samples.count / channels
            guard let cap = lengthCap(frames, sampleRate: Double(decoded.sampleRate)) else {
                return (raw, frames, false)
            }
            let clipped = Array(decoded.samples[0..<(cap * channels)])
            return (SampleWaveCodec.wavData(samples: clipped, sampleRate: decoded.sampleRate, channels: channels), cap, true)
        }
        var sample = try SampleFileIO.loadRaw(url: fileURL)
        let cap = lengthCap(sample.frameCount, sampleRate: sample.sampleRate)
        if let cap { sample.samples = Array(sample.samples[0..<(cap * sample.channels)]) }
        let data = SampleWaveCodec.wavData(samples: sample.samples, sampleRate: max(1, Int(sample.sampleRate.rounded())),
                                           channels: sample.channels)
        return (data, sample.frameCount, cap != nil)
    }

    /// An external file from a bookmarked folder as embedded data (same rule
    /// as `embeddedSampleData`). Nothing is written to disk: the preset owns
    /// the audio, so a copy in the container would only be an unreferenced
    /// cache.
    func importSample(
        fromBookmarkedFolder id: String,
        relativePath: String
    ) throws -> (sampleData: Data, frameCount: Int, truncated: Bool) {
        guard let folderURL = resolveBookmarkedFolderURL(id: id) else { throw SampleLibraryError.folderUnavailable }

        let accessed = folderURL.startAccessingSecurityScopedResource()
        defer { if accessed { folderURL.stopAccessingSecurityScopedResource() } }

        guard let sourceURL = resolvedFileURL(rootURL: folderURL, relativePath: relativePath) else {
            throw SampleLibraryError.folderUnavailable
        }
        return try Self.embeddedSampleData(fileURL: sourceURL)
    }
}
