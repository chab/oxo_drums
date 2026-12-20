//
//  DrumsBrowserView.swift
//  Oxo Drums — the Browser panel (DrumsL.Browser): Simple's LOAD SAMPLE
//  dialog shrunk into the top-left zone and always visible. Two columns:
//  FOLDERS — four sections (`DrumsLibrary.BrowserSection`): FACTORY
//  (untitled: the installed library's Presets / Tracks / Kits / Pads /
//  Samples; Tracks = a new instance's place), USER (Presets / Tracks /
//  Kits / Pads / Samples / Recordings: the library, where the SAVE dialogs write),
//  PACKS (one row per `Packs/<pack>`, hidden when empty), FAVOURITES (the bookmarked
//  folders, ADD / x) — beside FILES (parent row,
//  sub-folders first, then the browsable files, names only; hidden
//  files and the documents' "<name>.samples" folders skipped).
//
//  Same store state as the dialog (`SampleStore.loadDialog*`). Each list has
//  a BOTTOM BAR (the title bars carry no buttons): FOLDERS: ADD; FILES:
//  AUTOLOAD (user pref) / preview level (while PREVIEW is on) / PREVIEW.
//  The FILES title bar is the exception: a REFRESH button before the title
//  (re-lists the folder) and a SEARCH field on the right = a name filter on
//  the listed rows (`SampleStore.browserSearch`, reset on a folder change).
//  A sub-folder opens on DOUBLE-CLICK (a click highlights). AUDIO: AUTOLOAD
//  on = a click LOADS the file into the SELECTED pad like a dialog pick
//  (settings kept, trim reset); off = a click selects (+ a load-free preview
//  while PREVIEW is on) and a DOUBLE-CLICK loads. A file row (mac) DRAGS onto a
//  pad (the hosting view's AppKit drop path, `dropTarget`) or onto the
//  waveform; Cmd-click / Shift-click select SEVERAL audio files (Finder's
//  gestures, `DrumsStore.browserExtraSelection`) and a drag of one of them
//  carries them all = the pad's ROUND-ROBIN set. DOCUMENTS have their own
//  icons: a `.oxdkit` / `.oxdpad` / `.oxs` follows the audio rules into the selected
//  engine / pad, a `.oxd` PRESET (replaces everything) and a Geist
//  file load on DOUBLE-CLICK only. RIGHT-CLICK (mac) on any row — a folder
//  of either column, a file — opens "Show in Finder" (a FILES sub-folder:
//  "Add to favourites" first; a FILES row outside Factory: "Move to trash"
//  last; iPad: a hold, "Delete" on a FILES file outside Factory). `prepareBrowser`
//  builds the lists once without presenting the dialog.
//

import SwiftUI
import UniformTypeIdentifiers
#if !canImport(UIKit)
import AppKit
#endif

struct DrumsBrowserPanel: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore
    @Environment(\.oxoTheme) private var theme
    /// The FILES rows dimmed: a background listing past its first beat.
    @State private var filesDimmed = false
#if !canImport(UIKit)
    @State private var folderPanelActive = false
    /// A favourite being dragged: its favourite index at the press.
    @State private var favouriteDragStart: Int?
    /// mac: the row whose AppKit mouse surface holds a press (`"file:"` +
    /// path / `"folder:"` + id): it wears the press tint until the release.
    @State private var pressedRow: String?
    @State private var filesScrollBox = DrumsBrowserScrollBox()
    @Environment(\.oxoTooltipCenter) private var tooltipCenter
#else
    /// iPad: ADD goes through the Files picker (`.fileImporter`).
    @State private var isFolderPickerPresented = false
#endif
#if os(iOS)
    /// iPAD: this window's zone values (`DrumsL.Browser` reads the published
    /// height): re-published here, and reading them re-lays the rects out
    /// when the window changes.
    @Environment(\.drumsPadZoneValues) private var zoneValues
#endif

    private typealias L = DrumsL.Browser
#if !canImport(UIKit)
    private static let factoryBannerImage: NSImage? = {
        let url = Bundle(for: SampleStore.self).url(forResource: "oxo_factory_banner", withExtension: "png")
            ?? URL(fileURLWithPath: #filePath).deletingLastPathComponent()
                .appendingPathComponent("Resources/oxo_factory_banner.png")
        return NSImage(contentsOf: url)
    }()
    private static let factoryBannerURL = URL(string: "https://oxo-music.com/products/oxo_drums")!
#endif

    var body: some View {
#if os(iOS)
        let _ = zoneValues?.publish()
#endif
        ZStack(alignment: .topLeading) {
            RoundedRectangle(cornerRadius: OxoL.panelCornerRadius)
                .fill(theme.color(.browserBg))
                .oxoPlace(L.foldersColumn)
            RoundedRectangle(cornerRadius: OxoL.panelCornerRadius)
                .fill(theme.color(.browserBg))
                .oxoPlace(L.filesColumn)

            header(title: "FOLDERS", showLibraryIcon: true) { EmptyView() }
                .oxoPlace(L.foldersHeader)
            footer {
                DrumsBrowserChip(label: "ADD", width: 30 * L.chipScale, height: 14 * L.chipScale) { addFolder() }
                    .oxoTooltip(OxoHelpTip.browserAdd, optional: true)
                Spacer(minLength: 0)
            }
            .oxoPlace(L.foldersFooter)

            ScrollView(.vertical, showsIndicators: false) {
                VStack(spacing: 0) {
                    ForEach(DrumsLibrary.BrowserSection.allCases, id: \.self) { section in
                        let folders = store.loadDialogFolders.filter {
                            DrumsLibrary.BrowserSection.of(folderID: $0.id, deletable: $0.deletable) == section
                        }
                        if section != .packs || !folders.isEmpty {
                            if section != .factory { sectionTitle(section, empty: folders.isEmpty) }
                            ForEach(folders) { folder in
                                folderRow(folder)
                            }
                        }
                    }
                }
                .frame(maxWidth: .infinity)
                .drumsBrowserVerticalOnly()
            }
            .scrollBounceBehavior(.basedOnSize, axes: .horizontal)
#if !canImport(UIKit)
            .environment(\.oxoMacClipCanvasRect, CGRect(x: L.folders.x, y: L.folders.y, width: L.folders.w, height: L.folders.h))
#endif
            .oxoPlace(L.folders)

            // iPad: no folder name beside FILES (no room next to the search field).
#if os(iOS)
            let filesSubtitle = ""
#else
            let filesSubtitle = store.loadDialogPathComponents.last ?? ""
#endif
            header(title: "FILES", subtitle: filesSubtitle,
                   onRefresh: { store.relistBrowser() }) {
                // The search field's room (it is placed on its own, in the corner).
                Color.clear.frame(width: L.searchFieldWidth - (L.sideMargin - L.searchFieldInset), height: 1)
            }
            .oxoPlace(L.filesHeader)
            DrumsBrowserSearchField(text: Binding(get: { store.browserSearch },
                                                  set: { store.setBrowserSearch($0) }),
                                    isEditing: $store.browserSearchFocused)
                .oxoPlace(L.searchField)
            footer {
                DrumsBrowserChip(label: "AUTOLOAD", lit: store.browserAutoload, width: 60 * L.chipScale, height: 14 * L.chipScale) {
                    store.toggleBrowserAutoload()
                }
                .oxoTooltip(OxoHelpTip.browserAutoload, optional: true)
                Spacer(minLength: 0)
                // Only while previewing: with the preview off the level is
                // dead weight next to the button.
                if store.loadDialogAudition {
                    OxoAuditionMonitorBar(
                        level: Binding(get: { store.auditionMonitorLevel },
                                       set: { store.setAuditionMonitorLevel($0) }),
                        width: 40, height: 10)
                }
                DrumsBrowserChip(systemImage: "speaker.wave.2.fill", lit: store.loadDialogAudition,
                                 width: 22 * L.chipScale, height: 14 * L.chipScale) {
                    store.toggleBrowserPreview()
                }
            }
            .oxoPlace(L.filesFooter)

            fileRow(label: "..", icon: .parent, selected: false,
                    enabled: store.canGoToLoadDialogParent, url: nil,
                    showInFinder: { store.browserEntryURL(nil) }) {
                store.goToLoadDialogParentFolder()
            }
            .oxoPlace(L.parentRow)

            ScrollViewReader { proxy in
                ScrollView(.vertical, showsIndicators: false) {
                    // LAZY: only the rows in view are built (each carries
                    // AppKit surfaces on mac — a 600-file folder built them
                    // all before the click even showed).
                    LazyVStack(spacing: 0) {
                        ForEach(store.loadDialogFiles) { file in
                            fileRow(
                                label: file.name,
                                icon: Self.icon(for: file),
                                selected: file.isDirectory
                                    ? store.loadDialogHighlightedFolder == file.relativePath
                                    : isSelected(file),
                                enabled: file.isDownloaded,
                                url: store.browserFileURL(file),
                                entry: file,
                                useMacListSurface: true,
                                dragURLs: { store.browserListing ? [] : dragURLs(for: file) },
                                showInFinder: { store.browserListing ? nil : store.browserEntryURL(file) }) {
                                // A background listing: these rows are the
                                // previous location's — inert (no menu, no drag
                                // either, see above).
                                guard !store.browserListing else { return }
                                pick(file)
                            }
                            .id(file.relativePath)
                        }
#if !canImport(UIKit)
                        if store.browserShowFactoryBanner, let banner = Self.factoryBannerImage {
                            Image(nsImage: banner)
                                .resizable()
                                .interpolation(.high)
                                .frame(width: L.factoryBannerWidth, height: L.factoryBannerHeight)
                                .opacity(pressedRow == "factoryBanner" ? 0.82 : 1)
                                .padding(.top, L.factoryBannerTopMargin)
                                .padding(.bottom, L.factoryBannerBottomMargin)
                                .allowsHitTesting(false)
                        }
#endif
                    }
                    .frame(maxWidth: .infinity)
#if !canImport(UIKit)
                    .drumsBrowserVerticalOnly(capturing: filesScrollBox)
#else
                    .drumsBrowserVerticalOnly()
#endif
                }
                .scrollBounceBehavior(.basedOnSize, axes: .horizontal)
#if !canImport(UIKit)
                .overlay {
                    DrumsBrowserFilesSurface(
                        scrollBox: filesScrollBox,
                        files: store.loadDialogFiles,
                        isListing: store.browserListing,
                        passthroughAll: store.dropdown != nil,
                        showFactoryBanner: store.browserShowFactoryBanner && Self.factoryBannerImage != nil,
                        tooltipCenter: tooltipCenter,
                        dragURLs: { file in
                            guard store.browserFileURL(file) != nil else { return [] }
                            return dragURLs(for: file)
                        },
                        onPress: { id in withoutAnimation { pressedRow = id } },
                        onClick: { file in
                            guard !store.browserListing else { return }
                            withoutAnimation { pick(file) }
                        },
                        onFactoryBanner: { NSWorkspace.shared.open(Self.factoryBannerURL) })
                }
                .overlay {
                    RightClickCatcher(canvasAction: { canvasPt in
                        guard !store.browserListing,
                              let index = filesScrollBox.rowIndex(forCanvasY: canvasPt.y, count: store.loadDialogFiles.count) else { return }
                        let file = store.loadDialogFiles[index]
                        openRowMenu(url: store.browserEntryURL(file), entry: file, inFactory: store.browserInFactory,
                                    anchor: CGRect(x: canvasPt.x, y: canvasPt.y - 6, width: 0, height: 0))
                    })
                }
#endif
                // A background listing: the previous folder's rows stay,
                // inert, and dim after a beat (a fast folder never flashes).
                // INERT through the row actions, NOT `.allowsHitTesting`:
                // the rows were seen dead to clicks after a listing landed
                // (Factory Presets <-> Tracks: the same two folders, same ids,
                // so nothing under the toggle re-rendered — suspected cause).
                .opacity(filesDimmed ? 0.75 : 1)
                .task(id: store.browserListing) {
                    guard store.browserListing else {
                        withAnimation(.easeOut(duration: 0.1)) { filesDimmed = false }
                        return
                    }
                    try? await Task.sleep(for: .milliseconds(150))
                    guard !Task.isCancelled else { return }
                    withAnimation(.easeIn(duration: 0.2)) { filesDimmed = true }
                }
                .overlay(alignment: .top) {
                    if let message = store.browserEmptyMessage {
                        Text(message)
                            .font(.system(size: 11, weight: .regular))
                            .foregroundStyle(theme.color(.browserText).opacity(0.6))
                            .frame(maxWidth: .infinity)
                            .frame(height: L.rowHeight)
                            .allowsHitTesting(false)
                    }
                }
                // Arrow-key stepping: reveal the new row with the smallest scroll.
                .onChange(of: store.loadDialogKeyboardRevealTick) {
                    if let selected = store.loadDialogSelectedFile { proxy.scrollTo(selected) }
                }
                .onChange(of: store.loadDialogFolderID) { scrollToTop(proxy); clearExtraSelection() }
                .onChange(of: store.loadDialogPathComponents) { scrollToTop(proxy); clearExtraSelection() }
                .onChange(of: store.browserSearch) { scrollToTop(proxy) }
            }
            .oxoPlace(L.files)
        }
        .onAppear { store.prepareBrowser() }
        // Back from another app (Finder / Files edits): a quiet re-list.
#if canImport(UIKit)
        .onReceive(NotificationCenter.default.publisher(for: .NSExtensionHostDidBecomeActive)) { _ in
            relistOnActivation()
        }
#else
        .background(DrumsBrowserActivationObserver { relistOnActivation() })
#endif
#if canImport(UIKit)
        .fileImporter(isPresented: $isFolderPickerPresented, allowedContentTypes: [.folder],
                      allowsMultipleSelection: false) { result in
            if case .success(let urls) = result, let url = urls.first { store.addLoadDialogBookmarkedFolder(url) }
        }
#endif
    }

    private func relistOnActivation() {
        guard store.browserPrepared else { return }
        store.relistBrowser()
    }

    private func scrollToTop(_ proxy: ScrollViewProxy) {
        if let first = store.loadDialogFiles.first { proxy.scrollTo(first.relativePath, anchor: .top) }
    }

    private static func fileExtension(_ file: LoadDialogFileEntry) -> String {
        (file.name as NSString).pathExtension.lowercased()
    }

    /// The Drums document a file row is (nil = audio, Geist, a folder).
    private static func documentKind(_ file: LoadDialogFileEntry) -> DrumsStore.DocumentFileKind? {
        guard !file.isDirectory else { return nil }
        return DrumsStore.documentFileKind(ofExtension: fileExtension(file))
    }

    private static func isGeist(_ file: LoadDialogFileEntry) -> Bool {
        !file.isDirectory && DrumsStore.geistFileExtensions.contains(fileExtension(file))
    }

    /// A preset file row: a `.oxd`, or a Geist `.geist` preset.
    private static func isPresetFile(_ file: LoadDialogFileEntry) -> Bool {
        documentKind(file) == .preset || (!file.isDirectory && fileExtension(file) == DrumsStore.geistPresetFileExtension)
    }

#if os(iOS) && DEBUG
    private static func isOtherFile(_ file: LoadDialogFileEntry) -> Bool {
        !file.isDirectory && file.isDownloaded && documentKind(file) == nil && !isGeist(file)
            && !DrumsLibrary.audioFileExtensions.contains(fileExtension(file))
    }
#endif

    private static func isAudio(_ file: LoadDialogFileEntry) -> Bool {
#if os(iOS) && DEBUG
        if isOtherFile(file) { return false }
#endif
        return !file.isDirectory && file.isDownloaded && documentKind(file) == nil && !isGeist(file)
    }

    private static func icon(for file: LoadDialogFileEntry) -> RowIcon {
        if file.isDirectory { return .folder }
        if !file.isDownloaded { return .cloud }
        switch documentKind(file) {
        case .preset: return .preset
        case .track: return .track
        case .kit: return .kit
        case .pad: return .pad
        case nil:
#if os(iOS) && DEBUG
            if isOtherFile(file) { return .other }
#endif
            return isGeist(file) ? .kit : .audio
        }
    }

    // MARK: Multi-selection (Finder's gestures, audio files only)

    private func isSelected(_ file: LoadDialogFileEntry) -> Bool {
        store.loadDialogSelectedFile == file.relativePath || drums.browserExtraSelection.contains(file.relativePath)
    }

    private func clearExtraSelection() {
        if !drums.browserExtraSelection.isEmpty { drums.browserExtraSelection = [] }
        drums.browserSelectionAnchor = nil
    }

    /// Every selected audio file in LIST order (the round-robin order).
    private var selectedAudioFiles: [LoadDialogFileEntry] {
        store.loadDialogFiles.filter { Self.isAudio($0) && isSelected($0) }
    }

    /// The URLs a drag of `file` carries: the whole selection when the row
    /// is part of a multi-selection, else just the file.
    private func dragURLs(for file: LoadDialogFileEntry) -> [URL] {
        guard Self.isAudio(file), isSelected(file) else { return [store.browserFileURL(file)].compactMap { $0 } }
        let urls = selectedAudioFiles.compactMap { store.browserFileURL($0) }
        return urls.count > 1 ? urls : [store.browserFileURL(file)].compactMap { $0 }
    }

    /// Cmd-click: toggle the file in the set (the anchor moves to it).
    private func toggleSelection(_ file: LoadDialogFileEntry) {
        let path = file.relativePath
        if store.loadDialogSelectedFile == path {
            // The primary leaves: the next selected one (if any) takes over.
            store.loadDialogSelectedFile = drums.browserExtraSelection.min()
            if let next = store.loadDialogSelectedFile { drums.browserExtraSelection.remove(next) }
        } else if drums.browserExtraSelection.contains(path) {
            drums.browserExtraSelection.remove(path)
        } else if store.loadDialogSelectedFile == nil {
            store.loadDialogSelectedFile = path
        } else {
            drums.browserExtraSelection.insert(path)
        }
        drums.browserSelectionAnchor = path
        store.loadDialogHighlightedFolder = nil
    }

    /// Shift-click: select the audio files between the anchor (the last
    /// plain / Cmd click, else the primary) and the clicked one.
    private func extendSelection(to file: LoadDialogFileEntry) {
        let audio = store.loadDialogFiles.filter { Self.isAudio($0) }
        let anchor = drums.browserSelectionAnchor ?? store.loadDialogSelectedFile
        guard let to = audio.firstIndex(where: { $0.relativePath == file.relativePath }) else { return }
        let from = anchor.flatMap { a in audio.firstIndex(where: { $0.relativePath == a }) } ?? to
        var range = Set(audio[min(from, to)...max(from, to)].map(\.relativePath))
        let primary = store.loadDialogSelectedFile.flatMap { range.contains($0) ? $0 : nil }
            ?? audio[min(from, to)].relativePath
        store.loadDialogSelectedFile = primary
        range.remove(primary)
        drums.browserExtraSelection = range
        if drums.browserSelectionAnchor == nil { drums.browserSelectionAnchor = anchor ?? file.relativePath }
        store.loadDialogHighlightedFolder = nil
    }

    private static var commandHeld: Bool {
#if canImport(AppKit)
        NSEvent.modifierFlags.contains(.command)
#else
        false
#endif
    }

    private static var shiftHeld: Bool {
#if canImport(AppKit)
        NSEvent.modifierFlags.contains(.shift)
#else
        false
#endif
    }

    /// A row pick. Audio: the store's AUTOLOAD / double-click rules; with
    /// Cmd / Shift held the click only edits the multi-selection (no load,
    /// no preview). A Drums document (preset / track / kit / pad): the same
    /// rules (`DrumsStore.loadDocumentFile`), except that with AUTOLOAD on
    /// the second click of a double-click does not load it again (every
    /// load is an undo step). A Geist file: a DOUBLE-CLICK imports it
    /// (`requestGeistImport`).
    private func pick(_ file: LoadDialogFileEntry) {
        guard !store.clickFollowsFolderOpen else { return }
        let document = Self.documentKind(file)
        guard document != nil || Self.isGeist(file) else {
#if os(iOS) && DEBUG
            if Self.isOtherFile(file) {
                clearExtraSelection()
                store.loadDialogHighlightedFolder = nil
                store.loadDialogSelectedFile = file.relativePath
                return
            }
#endif
            if Self.isAudio(file) {
                if Self.commandHeld { toggleSelection(file); return }
                if Self.shiftHeld { extendSelection(to: file); return }
            }
            clearExtraSelection()
            store.browserSelectFile(file)
            drums.browserSelectionAnchor = file.isDirectory ? nil : file.relativePath
            return
        }
        clearExtraSelection()
        let isDoubleTap = store.browserRegisterTap(file.relativePath)
        store.loadDialogHighlightedFolder = nil
        store.loadDialogSelectedFile = file.relativePath
        guard let url = store.browserFileURL(file) else { return }
        if document != nil {
            if store.browserAutoload != isDoubleTap { drums.loadDocumentFile(url, intoPad: nil, panel: store) }
        } else if isDoubleTap {
            drums.requestGeistImport(url, panel: store)
        }
    }

    // MARK: Row menu

    /// The row's context menu: the app's own dropdown under `anchor` (mac:
    /// a zero-size rect at the cursor, the host's gap taken back; iPad: the
    /// held row). `entry`: a FILES row — a sub-folder gets "Add to
    /// favourites" first (bookmarks it as a FOLDERS row, the listing stays
    /// put), any row "Move to trash" last, after a divider. `inFactory` (the
    /// Factory row, anything browsed inside it — the read-only installed
    /// library): the same menu WITHOUT "Move to trash". iPad: the track
    /// loads + "Delete" (FILES rows outside Factory, files only — no Trash
    /// there, gone for good once confirmed); no menu without them.
    private func openRowMenu(url: URL?, entry: LoadDialogFileEntry? = nil, inFactory: Bool, anchor: CGRect) {
        guard let url else { return }
        var items: [DropdownItem] = []
#if canImport(UIKit)
        if let entry, entry.isDownloaded { items += trackMenuItems(for: entry, url: url) }
        if let entry, !inFactory, Self.isDeletable(entry) {
            let targets = isSelected(entry) ? store.loadDialogFiles.filter { isSelected($0) && Self.isDeletable($0) } : [entry]
            items.append(DropdownItem(label: SampleStore.browserDiscardLabel, action: {
                store.requestTrashBrowserEntries(targets) { deleted in
                    withoutAnimation { drums.browserExtraSelection.subtract(deleted) }
                }
            }))
        }
        if items.last?.isSeparator == true { items.removeLast() }
        guard !items.isEmpty else { return }
#else
        if entry?.isDirectory == true {
            items.append(DropdownItem(label: "Add to favourites", action: {
                withoutAnimation { store.addLoadDialogBookmarkedFolder(url, select: false) }
            }))
        }
        if let entry, entry.isDownloaded { items += trackMenuItems(for: entry, url: url) }
        items.append(DropdownItem(label: "Show in Finder", action: { NSWorkspace.shared.activateFileViewerSelecting([url]) }))
        if let entry, !inFactory {
            items.append(DropdownItem(label: "", action: {}, isSeparator: true))
            // A row of the selection trashes the whole selection.
            let targets = isSelected(entry) ? store.loadDialogFiles.filter { isSelected($0) } : [entry]
            items.append(DropdownItem(label: SampleStore.browserDiscardLabel, action: {
                store.requestTrashBrowserEntries(targets) { trashed in
                    withoutAnimation { drums.browserExtraSelection.subtract(trashed) }
                }
            }))
        }
#endif
        store.dropdownSubmenu = nil
        store.dropdown = DropdownRequest(items: items, width: 170, anchor: .frame(anchor))
    }

    /// The rows `trackMenuItems` has something for (iPad: they open a menu
    /// on a hold instead of dragging).
    private static func hasTrackMenu(_ entry: LoadDialogFileEntry) -> Bool {
        switch documentKind(entry) {
        case .track, .preset: return true
        default: return !entry.isDirectory && fileExtension(entry) == DrumsStore.geistPresetFileExtension
        }
    }

#if canImport(UIKit)
    /// iPad "Delete": a FILE row (a sub-folder never — no Trash to undo it).
    private static func isDeletable(_ entry: LoadDialogFileEntry) -> Bool {
        !entry.isDirectory && entry.isDownloaded
    }
#endif

    /// TRACKS (a kit + its 16 patterns): a `.oxdtrack` row offers "Load
    /// into ▸ Track 1..4", a `.oxd` preset row "Import into Track N ▸" (N =
    /// the selected track) listing the preset's own tracks, a `.geist`
    /// preset row the same over its 8 engines (empty = no sample, greyed).
    /// The submenus load at once (undoable).
    private func trackMenuItems(for entry: LoadDialogFileEntry, url: URL) -> [DropdownItem] {
        let submenu: (String, [DropdownItem]) -> DropdownItem = { label, rows in
            DropdownItem(label: label, action: {
                store.dropdownSubmenu = DropdownSubmenuRequest(sourceItemLabel: label, items: rows, width: 180)
            }, trailingSystemImage: "chevron.right", closesDropdownOnTap: false)
        }
        switch Self.documentKind(entry) {
        case .track:
            let rows = (0..<DrumsStore.engineCount).map { track in
                DropdownItem(label: DrumsStore.trackLabel(track, name: drums.engineLabel(track)),
                             active: track == drums.selectedEngine, action: {
                    withoutAnimation { drums.loadTrackFile(url, sourceTrack: -1, intoTrack: track) }
                })
            }
            return [submenu("Load into", rows), DropdownItem(label: "", action: {}, isSeparator: true)]
        case .preset:
            return importItems(url: url, submenu: submenu) { source, name in DrumsStore.trackLabel(source, name: name) }
        default:
            // A Geist PRESET: its 8 engines, any one into the selected track.
            guard !entry.isDirectory, Self.fileExtension(entry) == DrumsStore.geistPresetFileExtension else { return [] }
            return importItems(url: url, submenu: submenu) { source, name in DrumsStore.geistEngineLabel(source, name: name) }
        }
    }

    /// "Import into Track N ▸" over a preset file's tracks (a `.oxd`'s or a
    /// `.geist`'s engines), empty ones greyed.
    private func importItems(url: URL, submenu: (String, [DropdownItem]) -> DropdownItem,
                             label: (Int, String) -> String) -> [DropdownItem] {
        let target = drums.selectedEngine
        let rows = drums.presetTrackList(url).enumerated().map { source, track in
            DropdownItem(label: label(source, track.name), action: {
                withoutAnimation { drums.loadTrackFile(url, sourceTrack: source, intoTrack: target) }
            }, enabled: !track.empty)
        }
        guard !rows.isEmpty else { return [] }
        return [submenu("Import into Track \(target + 1)", rows), DropdownItem(label: "", action: {}, isSeparator: true)]
    }

    // MARK: Rows

    /// `onRefresh`: a refresh icon before the title, icon + title = ONE
    /// button (FILES). A title bar does nothing else: it takes its taps
    /// (iPad: they reached HIDE BROWSER above it, the button's touch slop).
    private func header<Actions: View>(title: String, subtitle: String = "", showLibraryIcon: Bool = false,
                                       onRefresh: (() -> Void)? = nil,
                                       @ViewBuilder actions: () -> Actions) -> some View {
        let titleText = Text(title)
            .font(.system(size: 8, weight: .bold))
            .kerning(1.2)
            .foregroundStyle(theme.color(.browserText).opacity(0.7))
        return HStack(spacing: 6) {
            // The refresh icon sits in the rows' icon column, so the title
            // lines up with the names below.
            if let onRefresh {
                Button(action: { withoutAnimation(onRefresh) }) {
                    HStack(spacing: 0) {
                        Image(systemName: "arrow.clockwise")
                            .font(.system(size: 7, weight: .semibold))
                            .foregroundStyle(theme.color(.browserText).opacity(0.6))
                            .frame(width: L.iconColumnWidth, alignment: .leading)
                        titleText
                    }
                    .frame(height: 14)
                    .contentShape(Rectangle())
                }
                .buttonStyle(DrumsBrowserPressStyle(inset: EdgeInsets(top: 0, leading: -4, bottom: 0, trailing: -4)))
            } else if showLibraryIcon {
                HStack(spacing: 5) {
                    DrumsBrowserLibraryIcon(color: theme.color(.browserText).opacity(0.6))
                    titleText
                }
            } else {
                titleText
            }
            if !subtitle.isEmpty {
                Text(subtitle)
                    .font(.system(size: 8, weight: .regular))
                    .foregroundStyle(theme.color(.browserText).opacity(0.5))
                    .lineLimit(1)
                    .truncationMode(.head)
            }
            Spacer(minLength: 0)
            actions()
        }
        .padding(.horizontal, L.sideMargin)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .background { Color.clear.contentShape(Rectangle()).onTapGesture {} }
        .overlay(alignment: .bottom) {
            Rectangle().fill(theme.color(.browserLine)).frame(height: 1)
        }
    }

    /// The bottom bar: the title bar's chrome with the line on top, buttons
    /// aligned left.
    private func footer<Actions: View>(@ViewBuilder actions: () -> Actions) -> some View {
        HStack(spacing: 6) {
            actions()
        }
        .padding(.horizontal, L.sideMargin)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .overlay(alignment: .top) {
            Rectangle().fill(theme.color(.browserLine)).frame(height: 1)
        }
    }

    /// A FOLDERS section's title (USER / PACKS / FAVOURITES; FACTORY has
    /// none, an empty PACKS is not shown), the column title's type, dimmed;
    /// an empty FAVOURITES says what goes there. PACKS right-click: "Show in
    /// Finder" on the Packs folder (where a pack is copied to install it).
    private func sectionTitle(_ section: DrumsLibrary.BrowserSection, empty: Bool) -> some View {
        let hint: String? = empty && section == .favourites ? "Add a folder" : nil
        return VStack(spacing: 0) {
            HStack(spacing: 0) {
                Text(section.title)
                    .font(.system(size: 8, weight: .bold))
                    .kerning(1.2)
                    .foregroundStyle(theme.color(.browserText).opacity(0.55))
                Spacer(minLength: 0)
            }
            .padding(.horizontal, L.sideMargin)
            .frame(height: L.rowHeight)
            .background(theme.color(.browserText).opacity(0.05))
            .overlay(alignment: .bottom) {
                Rectangle().fill(theme.color(.browserLine)).frame(height: 1)
            }
            if let hint {
                HStack(spacing: 0) {
                    Text(hint)
                        .font(.system(size: 11))
                        .foregroundStyle(theme.color(.browserText).opacity(0.4))
                    Spacer(minLength: 0)
                }
                .padding(.horizontal, L.sideMargin)
                .frame(height: L.rowHeight)
                .overlay(alignment: .bottom) {
                    Rectangle().fill(theme.color(.browserLine)).frame(height: 1)
                }
                .contentShape(Rectangle())
                .onTapGesture { if section == .favourites { addFolder() } }
            }
        }
        .contentShape(Rectangle())
        .modifier(DrumsBrowserRowMenu { anchor in
            guard section == .packs else { return }
            openRowMenu(url: OxoStorage.packsURL, inFactory: false, anchor: anchor)
        })
    }

    /// A FOLDERS row (the fixed roots, the packs, then the bookmarks).
    private func folderRow(_ folder: LoadDialogFolder) -> some View {
        let selected = store.loadDialogFolderID == folder.id
        return Button(action: { withoutAnimation { store.selectLoadDialogFolder(folder.id) } }) {
            HStack(spacing: 4) {
                Text(folder.name)
                    .font(.system(size: 11, weight: selected ? .semibold : .regular))
                    .lineLimit(1)
                    .truncationMode(.middle)
                    .oxoTruncationTooltip(folder.name, size: 11, weight: selected ? .semibold : .regular, optional: false)
                Spacer(minLength: 0)
                if folder.deletable {
                    Button(action: { withoutAnimation { store.removeLoadDialogBookmarkedFolder(folder.id) } }) {
                        Image(systemName: "xmark")
                            .font(.system(size: 7, weight: .medium))
                            .frame(width: 14, height: 14)
                            .contentShape(Rectangle())
                    }
                    .buttonStyle(OxoInstantButtonStyle())
                }
            }
            .foregroundStyle(theme.color(selected ? .accentText : .browserText))
            .padding(.horizontal, L.sideMargin)
            .frame(maxWidth: .infinity)
            .frame(height: L.rowHeight)
            .background {
                if selected { theme.color(.accent) }
            }
            .overlay(alignment: .bottom) {
                Rectangle().fill(theme.color(.browserLine)).frame(height: 1)
            }
            .contentShape(Rectangle())
        }
        .buttonStyle(DrumsBrowserPressStyle())
#if !canImport(UIKit)
        // FAVOURITES re-sort by drag (mac): the row's mouse is an AppKit
        // surface — a click still selects, a press that travels moves the
        // row through the favourites (live), the drop persists the order.
        // The x stays the Button's (the surface stops short of it).
        .overlay {
            if folder.deletable {
                HStack(spacing: 0) {
                    DrumsBrowserReorderMouse(
                        onPress: { pressed in withoutAnimation { pressedRow = pressed ? "folder:" + folder.id : nil } },
                        onClick: { withoutAnimation { store.selectLoadDialogFolder(folder.id) } },
                        onBegin: { favouriteDragStart = store.favouriteFolderIndex(folder.id) },
                        onMove: { rows in
                            guard let start = favouriteDragStart else { return }
                            withoutAnimation { store.moveFavouriteFolder(folder.id, toFavouriteIndex: start + rows) }
                        },
                        onEnd: {
                            if favouriteDragStart != nil { store.commitFavouriteFolderOrder() }
                            favouriteDragStart = nil
                        })
                    Color.clear.frame(width: L.sideMargin + 18).allowsHitTesting(false)
                }
                .background { if pressedRow == "folder:" + folder.id { DrumsBrowserPressTint() } }
            }
        }
#endif
        .modifier(DrumsBrowserRowMenu { anchor in
            openRowMenu(url: store.browserFolderURL(folder.id),
                        inFactory: DrumsLibrary.BrowserRoot(rawValue: folder.id)?.isFactory ?? false, anchor: anchor)
        })
    }

    private enum RowIcon {
        case parent, folder, audio, cloud, preset, track, kit, pad
#if os(iOS) && DEBUG
        case other
#endif
    }

    @ViewBuilder
    private func fileRow(label: String, icon: RowIcon, selected: Bool, enabled: Bool,
                         url: URL?, entry: LoadDialogFileEntry? = nil,
                         useMacListSurface: Bool = false,
                         dragURLs: @escaping () -> [URL] = { [] },
                         showInFinder: @escaping () -> URL?,
                         action: @escaping () -> Void) -> some View {
        let fg = theme.color(selected ? .accentText : .browserText).opacity(icon == .parent ? 0.6 : 1)
#if !canImport(UIKit)
        if useMacListSurface {
            let pressID = "file:" + (entry?.relativePath ?? label)
            HStack(spacing: 0) {
                Group {
                    switch icon {
                    case .parent: Text("←").font(.system(size: 9, weight: .semibold))
                    case .folder: Image(systemName: "folder.fill").font(.system(size: 8, weight: .semibold))
                    case .cloud: Image(systemName: "icloud.slash").font(.system(size: 8, weight: .semibold))
                    case .audio: DrumsBrowserWaveIcon(color: fg.opacity(0.7))
                    case .preset: Image(systemName: "square.stack.3d.up.fill").font(.system(size: 8, weight: .semibold))
                    case .track: Image(systemName: "square.split.2x1.fill").font(.system(size: 8, weight: .semibold))
                    case .kit: Image(systemName: "square.grid.2x2.fill").font(.system(size: 8, weight: .semibold))
                    case .pad: Image(systemName: "square.fill").font(.system(size: 8, weight: .semibold))
                    }
                }
                .frame(width: L.iconColumnWidth, alignment: .leading)
                Text(label)
                    .font(.system(size: 11, weight: .regular))
                    .lineLimit(1)
                    .truncationMode(.middle)
                Spacer(minLength: 0)
                if icon == .folder {
                    Image(systemName: "chevron.right")
                        .font(.system(size: 8, weight: .semibold))
                        .opacity(0.5)
                        .padding(.leading, 4)
                }
            }
            .foregroundStyle(fg)
            .padding(.horizontal, L.sideMargin)
            .frame(maxWidth: .infinity)
            .frame(height: L.rowHeight)
            .background {
                if selected {
                    theme.color(.accent)
                } else if pressedRow == pressID {
                    DrumsBrowserPressTint()
                }
            }
            .overlay(alignment: .bottom) {
                Rectangle().fill(theme.color(.browserLine)).frame(height: 1)
            }
            .opacity(enabled ? 1 : 0.45)
        } else {
            let row = Button(action: { withoutAnimation { action() } }) {
                HStack(spacing: 0) {
                    Group {
                        switch icon {
                        case .parent: Text("←").font(.system(size: 9, weight: .semibold))
                        case .folder: Image(systemName: "folder.fill").font(.system(size: 8, weight: .semibold))
                        case .cloud: Image(systemName: "icloud.slash").font(.system(size: 8, weight: .semibold))
                        case .audio: DrumsBrowserWaveIcon(color: fg.opacity(0.7))
                        case .preset: Image(systemName: "square.stack.3d.up.fill").font(.system(size: 8, weight: .semibold))
                        case .track: Image(systemName: "square.split.2x1.fill").font(.system(size: 8, weight: .semibold))
                        case .kit: Image(systemName: "square.grid.2x2.fill").font(.system(size: 8, weight: .semibold))
                        case .pad: Image(systemName: "square.fill").font(.system(size: 8, weight: .semibold))
                        }
                    }
                    .frame(width: L.iconColumnWidth, alignment: .leading)
                    Text(label)
                        .font(.system(size: 11, weight: .regular))
                        .lineLimit(1)
                        .truncationMode(.middle)
                        .oxoTruncationTooltip(label, size: 11, optional: false)
                    Spacer(minLength: 0)
                }
                .foregroundStyle(fg)
                .padding(.horizontal, L.sideMargin)
                .frame(maxWidth: .infinity)
                .frame(height: L.rowHeight)
                .background(selected ? theme.color(.accent) : .clear)
                .overlay(alignment: .bottom) {
                    Rectangle().fill(theme.color(.browserLine)).frame(height: 1)
                }
                .contentShape(Rectangle())
            }
            .buttonStyle(DrumsBrowserPressStyle())
            .opacity(enabled ? 1 : 0.45)
            .allowsHitTesting(enabled)
            row.modifier(DrumsBrowserRowMenu(holds: false) { anchor in
                openRowMenu(url: showInFinder(), entry: entry, inFactory: store.browserInFactory, anchor: anchor)
            })
        }
#else
        let row = Button(action: {
            // The release of the hold that opened the row menu (its backdrop
            // keeps any other tap off the rows).
            guard store.dropdown == nil else { return }
            withoutAnimation { action() }
        }) {
            HStack(spacing: 0) {
                Group {
                    switch icon {
                    case .parent: Text("←").font(.system(size: 9, weight: .semibold))
                    case .folder: Image(systemName: "folder.fill").font(.system(size: 8, weight: .semibold))
                    case .cloud: Image(systemName: "icloud.slash").font(.system(size: 8, weight: .semibold))
                    case .audio: DrumsBrowserWaveIcon(color: fg.opacity(0.7))
                    case .preset: Image(systemName: "square.stack.3d.up.fill").font(.system(size: 8, weight: .semibold))
                    case .track: Image(systemName: "square.split.2x1.fill").font(.system(size: 8, weight: .semibold))
                    case .kit: Image(systemName: "square.grid.2x2.fill").font(.system(size: 8, weight: .semibold))
                    case .pad: Image(systemName: "square.fill").font(.system(size: 8, weight: .semibold))
#if os(iOS) && DEBUG
                    case .other: Image(systemName: "doc").font(.system(size: 8, weight: .semibold))
#endif
                    }
                }
                .frame(width: L.iconColumnWidth, alignment: .leading)
                Text(label)
                    .font(.system(size: 11, weight: .regular))
                    .lineLimit(1)
                    .truncationMode(.middle)
                    .oxoTruncationTooltip(label, size: 11, optional: false)
                Spacer(minLength: 0)
                if icon == .folder {
                    // A sub-folder opens on the click.
                    Image(systemName: "chevron.right")
                        .font(.system(size: 8, weight: .semibold))
                        .opacity(0.5)
                        .padding(.leading, 4)
                }
            }
            .foregroundStyle(fg)
            .padding(.horizontal, L.sideMargin)
            .frame(maxWidth: .infinity)
            .frame(height: L.rowHeight)
            .background(selected ? theme.color(.accent) : .clear)
            .overlay(alignment: .bottom) {
                Rectangle().fill(theme.color(.browserLine)).frame(height: 1)
            }
            .contentShape(Rectangle())
        }
        .buttonStyle(DrumsBrowserPressStyle())
        .opacity(enabled ? 1 : 0.45)
        .allowsHitTesting(enabled)
        let holds = entry.map { Self.hasTrackMenu($0) || (!store.browserInFactory && Self.isDeletable($0)) } ?? false
        let menu = DrumsBrowserRowMenu(holds: holds) { anchor in
            openRowMenu(url: showInFinder(), entry: entry, inFactory: store.browserInFactory, anchor: anchor)
        }
        row.modifier(menu)
#endif
    }

    // MARK: ADD folder

    private func addFolder() {
#if !canImport(UIKit)
        guard !folderPanelActive else { return }
        folderPanelActive = true
        let panel = NSOpenPanel()
        panel.canChooseDirectories = true
        panel.canChooseFiles = false
        panel.allowsMultipleSelection = false
        let done: (NSApplication.ModalResponse) -> Void = { response in
            folderPanelActive = false
            if response == .OK, let url = panel.urls.first { store.addLoadDialogBookmarkedFolder(url) }
        }
        if let window = NSApp.keyWindow ?? NSApp.mainWindow {
            panel.beginSheetModal(for: window, completionHandler: done)
        } else {
            panel.begin(completionHandler: done)
        }
#else
        isFolderPickerPresented = true
#endif
    }
}

/// The FILES header's search (a filter on the listed rows): very dim while
/// empty, accent-filled while a filter is on. The magnifier becomes a clear
/// button while there is text. A click anywhere outside it ends the editing.
private struct DrumsBrowserSearchField: View {
    @Binding var text: String
    /// Mirrors the focus; set false from outside = end the editing (Tab).
    @Binding var isEditing: Bool
    @Environment(\.oxoTheme) private var theme
    @FocusState private var focused: Bool
#if os(macOS)
    @State private var outsideClickMonitor: Any?
#endif

    private typealias L = DrumsL.Browser

    var body: some View {
        let active = !text.isEmpty
        let fg = theme.color(active ? .accentText : .browserText)
        let shape = Capsule()
        HStack(spacing: 2) {
            TextField("", text: $text)
                .textFieldStyle(.plain)
                .focused($focused)
                .autocorrectionDisabled()
#if canImport(UIKit)
                .textInputAutocapitalization(.never)
#endif
                .font(.system(size: L.searchFontSize))
                .foregroundStyle(fg)
#if os(macOS)
                // The AppKit field editor draws ~1 px higher than the idle
                // NSTextField text (OxoWaveformDialog's name field): nudge
                // the focused state down for a stable baseline.
                .offset(y: focused ? 1 : 0)
#endif
            Button(action: { withoutAnimation { if active { text = "" } else { focused = true } } }) {
                Image(systemName: active ? "xmark.circle.fill" : "magnifyingglass")
                    .font(.system(size: 9, weight: .semibold))
                    .foregroundStyle(fg.opacity(active ? 0.9 : 0.35))
                    .frame(width: 14, height: L.searchFieldHeight)
                    .contentShape(Rectangle())
            }
            .buttonStyle(OxoInstantButtonStyle())
        }
        .padding(.leading, 8)
        .padding(.trailing, 3)
        .frame(width: L.searchFieldWidth, height: L.searchFieldHeight)
        .background(active ? theme.color(.accent) : theme.color(.browserText).opacity(focused ? 0.1 : 0.05))
        .clipShape(shape)
        .contentShape(shape)
        .onTapGesture { focused = true }
        .onChange(of: focused) {
            isEditing = focused
#if os(macOS)
            watchOutsideClicks(focused)
#endif
        }
        .onChange(of: isEditing) { if !isEditing { focused = false } }
        .onDisappear {
            isEditing = false
#if os(macOS)
            watchOutsideClicks(false)
#endif
        }
    }

#if os(macOS)
    /// SwiftUI keeps a mac text field focused through clicks on views that
    /// never take the keyboard (every custom control of the editor): while
    /// editing, a press anywhere outside the field — another window
    /// included — ends it.
    private func watchOutsideClicks(_ on: Bool) {
        if let monitor = outsideClickMonitor {
            NSEvent.removeMonitor(monitor)
            outsideClickMonitor = nil
        }
        guard on else { return }
        outsideClickMonitor = NSEvent.addLocalMonitorForEvents(matching: [.leftMouseDown, .rightMouseDown, .otherMouseDown]) { event in
            let inside: Bool = {
                guard let editor = event.window?.firstResponder as? NSTextView,
                      let field = sequence(first: editor as NSView, next: { $0.superview }).first(where: { $0 is NSTextField })
                else { return false }
                return field.bounds.contains(field.convert(event.locationInWindow, from: nil))
            }()
            if !inside { focused = false }
            return event
        }
    }
#endif
}

/// The FILES title's refresh button and every FOLDERS / FILES row: a tint
/// over the label while pressed (the action fires on release, a release
/// outside cancels), so a press shows before its release. `inset` grows the
/// tint past the label. mac rows under an AppKit mouse surface wear the
/// same tint from `pressedRow`.
private struct DrumsBrowserPressStyle: ButtonStyle {
    var inset = EdgeInsets()

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .overlay {
                if configuration.isPressed { DrumsBrowserPressTint().padding(inset) }
            }
            .animation(nil, value: configuration.isPressed)
    }
}

/// The press tint (over the label: a selected row shows it too).
private struct DrumsBrowserPressTint: View {
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        RoundedRectangle(cornerRadius: 2)
            .fill(theme.color(.browserText).opacity(0.15))
            .allowsHitTesting(false)
    }
}

/// A bottom-bar chip: a text label or a symbol, lit (accent) when `lit`.
/// Also the PADS BAR's chips.
struct DrumsBrowserChip: View {
    var label: String = ""
    var systemImage: String? = nil
    var lit = false
    var width: CGFloat = 30
    /// The glyph / label grow with it (iPad finger-sized chips).
    var height: CGFloat = 14
    let action: () -> Void
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        Button(action: { withoutAnimation(action) }) {
            Group {
                if let systemImage {
                    Image(systemName: systemImage).font(.system(size: 8 * height / 14, weight: .semibold))
                } else {
                    Text(label).font(.system(size: 7 * height / 14, weight: .bold)).kerning(0.8)
                }
            }
            .foregroundStyle(theme.color(lit ? .accentText : .seqButtonText))
            .frame(width: width, height: height)
            .background(theme.color(lit ? .accent : .seqButtonBg))
            .clipShape(RoundedRectangle(cornerRadius: 2))
        }
        .buttonStyle(OxoInstantButtonStyle())
    }
}

/// The row's context menu, `open(anchor)` in canvas coordinates
/// (`DrumsCanvasSpace`). mac: a right / control click, the anchor = a
/// zero-size rect at the CURSOR. iPad (only where `holds`): a
/// touch-and-hold of `holdSeconds` without moving (the track tab's), the
/// anchor = the row — a SIMULTANEOUS long press, so the row's tap and the
/// list's scroll (a move cancels the hold) keep working.
private struct DrumsBrowserRowMenu: ViewModifier {
    var holds = false
    let open: (CGRect) -> Void
#if canImport(UIKit)
    /// The row's canvas frame, read at the hold (a plain box: the scroll
    /// moves it every frame, nothing re-renders for it).
    @State private var frame = FrameBox()
    private static let holdSeconds = 0.5

    private final class FrameBox { var rect = CGRect.zero }
#endif

    func body(content: Content) -> some View {
#if canImport(UIKit)
        if holds {
            content
                .onGeometryChange(for: CGRect.self) { $0.frame(in: .named(DrumsCanvasSpace)) } action: { frame.rect = $0 }
                .simultaneousGesture(LongPressGesture(minimumDuration: Self.holdSeconds).onEnded { _ in
                    UIImpactFeedbackGenerator(style: .medium).impactOccurred()
                    open(frame.rect)
                })
        } else {
            content
        }
#else
        content.overlay {
            RightClickCatcher(canvasAction: { point in
                open(CGRect(x: point.x, y: point.y - 6, width: 0, height: 0))
            })
        }
#endif
    }
}

private struct DrumsBrowserLibraryIcon: View {
    let color: Color

    var body: some View {
        Path { path in
            for x in [1.0, 3.2, 5.4] as [CGFloat] {
                path.move(to: CGPoint(x: x, y: 0.5))
                path.addLine(to: CGPoint(x: x, y: 7.5))
            }
            path.move(to: CGPoint(x: 7.2, y: 0.65))
            path.addLine(to: CGPoint(x: 9.2, y: 7.35))
        }
        .stroke(color, style: StrokeStyle(lineWidth: 1.1, lineCap: .butt))
        .frame(width: 10, height: 8)
    }
}

private struct DrumsBrowserWaveIcon: View {
    let color: Color
    private let bars: [CGFloat] = [3, 6, 9, 5, 9, 6, 3]

    var body: some View {
        HStack(spacing: 1) {
            ForEach(Array(bars.enumerated()), id: \.offset) { _, height in
                Rectangle().fill(color).frame(width: 1, height: height)
            }
        }
        .frame(width: 13, height: 10)
    }
}

#if !canImport(UIKit)
/// A favourite FOLDERS row's mouse (mac): press + release = `onClick`; a
/// press that travels = a re-sort drag, `onMove(rows)` = the pointer's
/// offset from the press in WHOLE rows (down = +), measured in window
/// coordinates so the row moving under the pointer does not feed back.
/// The press is tracked by a local event MONITOR until the release: the
/// live re-sort may re-host this view mid-drag. The closed hand shows from
/// the press (click and hold) to the release.
private struct DrumsBrowserReorderMouse: NSViewRepresentable {
    /// true at the press, false once it drags or ends.
    let onPress: (Bool) -> Void
    let onClick: () -> Void
    let onBegin: () -> Void
    let onMove: (Int) -> Void
    let onEnd: () -> Void

    func makeNSView(context: Context) -> MouseView {
        let view = MouseView()
        update(view)
        return view
    }

    func updateNSView(_ view: MouseView, context: Context) { update(view) }

    private func update(_ view: MouseView) {
        view.onPress = onPress
        view.onClick = onClick
        view.onBegin = onBegin
        view.onMove = onMove
        view.onEnd = onEnd
    }

    final class MouseView: NSView {
        var onPress: (Bool) -> Void = { _ in }
        var onClick: () -> Void = {}
        var onBegin: () -> Void = {}
        var onMove: (Int) -> Void = { _ in }
        var onEnd: () -> Void = {}
        private static let dragThreshold: CGFloat = 3

        override var acceptsFirstResponder: Bool { false }
        override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

        override func mouseDown(with event: NSEvent) {
            let startY = event.locationInWindow.y
            let rowHeight = max(convert(bounds, to: nil).height, 1)
            let onPress = onPress, onClick = onClick, onBegin = onBegin, onMove = onMove, onEnd = onEnd
            var dragging = false
            var monitor: Any?
            NSCursor.closedHand.push()
            onPress(true)
            monitor = NSEvent.addLocalMonitorForEvents(matching: [.leftMouseDragged, .leftMouseUp]) { [weak self] event in
                let travel = startY - event.locationInWindow.y // window y grows upwards
                if event.type == .leftMouseDragged {
                    if !dragging, abs(travel) >= Self.dragThreshold {
                        dragging = true
                        onPress(false)
                        onBegin()
                    }
                    if dragging { onMove(Int((travel / rowHeight).rounded())) }
                    return event
                }
                if let monitor { NSEvent.removeMonitor(monitor) }
                monitor = nil
                NSCursor.pop()
                onPress(false)
                if dragging {
                    onEnd()
                } else if let self, self.window != nil,
                          self.bounds.contains(self.convert(event.locationInWindow, from: nil)) {
                    onClick()
                }
                return event
            }
        }

        // The monitor owns the press until the release.
        override func mouseDragged(with event: NSEvent) {}
        override func mouseUp(with event: NSEvent) {}
    }
}

private final class DrumsBrowserScrollBox {
    weak var scrollView: NSScrollView?

    func rowIndex(forWindowPoint point: CGPoint, count: Int) -> Int? {
        guard count > 0, let sv = scrollView, let doc = sv.documentView else { return nil }
        let clip = sv.contentView
        let ptInClip = clip.convert(point, from: nil)
        guard clip.bounds.contains(ptInClip), clip.bounds.height > 0 else { return nil }
        let ptInDoc = doc.convert(point, from: nil)
        let yInDoc = doc.isFlipped ? ptInDoc.y : (doc.bounds.height - ptInDoc.y)
        let scale = clip.bounds.height / DrumsL.Browser.files.h
        let idx = Int(floor((yInDoc / max(scale, 0.001)) / DrumsL.Browser.rowHeight))
        return idx >= 0 && idx < count ? idx : nil
    }

    func rowIndex(forCanvasY canvasY: CGFloat, count: Int) -> Int? {
        guard count > 0, let sv = scrollView else { return nil }
        let clip = sv.contentView
        guard clip.bounds.height > 0 else { return nil }
        let scale = clip.bounds.height / DrumsL.Browser.files.h
        let scrollOffset: CGFloat
        if let doc = sv.documentView, !doc.isFlipped {
            scrollOffset = max(0, (doc.bounds.height - clip.bounds.maxY) / max(scale, 0.001))
        } else {
            scrollOffset = max(0, clip.bounds.origin.y / max(scale, 0.001))
        }
        let localY = canvasY - DrumsL.Browser.files.y
        guard localY >= 0, localY < DrumsL.Browser.files.h else { return nil }
        let idx = Int(floor((scrollOffset + localY) / DrumsL.Browser.rowHeight))
        return idx >= 0 && idx < count ? idx : nil
    }

    func isInFactoryBanner(windowPoint point: CGPoint, fileCount: Int) -> Bool {
        guard let sv = scrollView, let doc = sv.documentView else { return false }
        let clip = sv.contentView
        let ptInClip = clip.convert(point, from: nil)
        guard clip.bounds.contains(ptInClip), clip.bounds.height > 0 else { return false }
        let ptInDoc = doc.convert(point, from: nil)
        let yInDoc = doc.isFlipped ? ptInDoc.y : (doc.bounds.height - ptInDoc.y)
        let scale = max(clip.bounds.height / DrumsL.Browser.files.h, 0.001)
        let xDesign = ptInDoc.x / scale
        let yDesign = yInDoc / scale
        let L = DrumsL.Browser.self
        let bannerTop = CGFloat(fileCount) * L.rowHeight + L.factoryBannerTopMargin
        let bannerX = (L.files.w - L.factoryBannerWidth) / 2
        return xDesign >= bannerX && xDesign <= bannerX + L.factoryBannerWidth
            && yDesign >= bannerTop && yDesign <= bannerTop + L.factoryBannerHeight
    }
}

extension View {
    /// The Browser lists scroll VERTICALLY only: a horizontal trackpad swipe
    /// no longer rubber-bands them sideways (nothing to see there).
    /// `scrollBounceBehavior` alone did not stop AppKit's elasticity.
    fileprivate func drumsBrowserVerticalOnly(capturing box: DrumsBrowserScrollBox? = nil) -> some View {
        background(DrumsBrowserVerticalOnly(scrollBox: box))
    }
}

/// Inside a ScrollView's content: its NSScrollView gets no horizontal
/// elasticity / scroller. Never hit.
private struct DrumsBrowserVerticalOnly: NSViewRepresentable {
    var scrollBox: DrumsBrowserScrollBox? = nil

    func makeNSView(context: Context) -> ProbeView {
        let view = ProbeView()
        view.scrollBox = scrollBox
        return view
    }
    func updateNSView(_ view: ProbeView, context: Context) {
        view.scrollBox = scrollBox
        view.apply()
    }

    final class ProbeView: NSView {
        var scrollBox: DrumsBrowserScrollBox?

        override func hitTest(_ point: NSPoint) -> NSView? { nil }
        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            apply()
        }

        func apply() {
            guard let scrollView = enclosingScrollView else { return }
            scrollBox?.scrollView = scrollView
            if scrollView.horizontalScrollElasticity != .none { scrollView.horizontalScrollElasticity = .none }
            if scrollView.hasHorizontalScroller { scrollView.hasHorizontalScroller = false }
        }
    }
}

/// The host back in front (another app was used — Finder may have changed a
/// folder), or this plug-in's window taking the keyboard (a sandboxed
/// plug-in process never becomes the active app): `onActivate`. Never hit.
private struct DrumsBrowserActivationObserver: NSViewRepresentable {
    let onActivate: () -> Void

    func makeNSView(context: Context) -> ObserverView {
        let view = ObserverView()
        view.onActivate = onActivate
        return view
    }

    func updateNSView(_ view: ObserverView, context: Context) { view.onActivate = onActivate }

    final class ObserverView: NSView {
        var onActivate: () -> Void = {}
        private var observers: [NSObjectProtocol] = []
        private var lastFiredAt: CFAbsoluteTime = 0
        private static let coalesceWindow: CFAbsoluteTime = 0.25

        override func hitTest(_ point: NSPoint) -> NSView? { nil }

        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            observers.forEach(NotificationCenter.default.removeObserver)
            observers = []
            guard let window else { return }
            // Skip the initial didBecomeKey fired right as the editor opens
            // (prepareBrowser just listed), and coalesce back-to-back
            // didBecomeActive + didBecomeKey into a single quiet relist.
            lastFiredAt = CFAbsoluteTimeGetCurrent()
            let center = NotificationCenter.default
            let fire: (Notification) -> Void = { [weak self] _ in
                MainActor.assumeIsolated {
                    guard let self else { return }
                    let now = CFAbsoluteTimeGetCurrent()
                    guard now - self.lastFiredAt >= Self.coalesceWindow else { return }
                    self.lastFiredAt = now
                    self.onActivate()
                }
            }
            observers.append(center.addObserver(forName: NSApplication.didBecomeActiveNotification, object: nil,
                                                queue: .main, using: fire))
            observers.append(center.addObserver(forName: NSWindow.didBecomeKeyNotification, object: window,
                                                queue: .main, using: fire))
        }

        deinit { observers.forEach(NotificationCenter.default.removeObserver) }
    }
}

/// Single AppKit mouse surface over the FILES viewport on macOS: handles row
/// clicks, press tint, multi-file drags, and truncation tooltips without
/// mounting per-row NSViewRepresentables (which caused Sonoma's FocusBridge
/// layout stall on scroll). Scroll wheel events forward directly to the
/// enclosing FILES NSScrollView.
private struct DrumsBrowserFilesSurface: NSViewRepresentable {
    let scrollBox: DrumsBrowserScrollBox
    let files: [LoadDialogFileEntry]
    let isListing: Bool
    let passthroughAll: Bool
    let showFactoryBanner: Bool
    let tooltipCenter: OxoTooltipCenter?
    let dragURLs: (LoadDialogFileEntry) -> [URL]
    let onPress: (String?) -> Void
    let onClick: (LoadDialogFileEntry) -> Void
    let onFactoryBanner: () -> Void

    func makeNSView(context: Context) -> SurfaceView {
        let view = SurfaceView()
        updateNSView(view, context: context)
        return view
    }

    func updateNSView(_ view: SurfaceView, context: Context) {
        view.scrollBox = scrollBox
        view.files = files
        view.isListing = isListing
        view.passthroughAll = passthroughAll
        view.showFactoryBanner = showFactoryBanner
        view.tooltipCenter = tooltipCenter
        view.dragURLs = dragURLs
        view.onPress = onPress
        view.onClick = onClick
        view.onFactoryBanner = onFactoryBanner
        view.syncPointerObserver()
        if !showFactoryBanner { view.resetBannerHover() }
    }

    static func dismantleNSView(_ view: SurfaceView, coordinator: ()) {
        view.unregisterPointerObserver()
        view.clearHover()
    }

    final class SurfaceView: NSView, NSDraggingSource {
        var scrollBox: DrumsBrowserScrollBox?
        var files: [LoadDialogFileEntry] = []
        var isListing = false
        var passthroughAll = false
        var showFactoryBanner = false
        weak var tooltipCenter: OxoTooltipCenter?
        var dragURLs: (LoadDialogFileEntry) -> [URL] = { _ in [] }
        var onPress: (String?) -> Void = { _ in }
        var onClick: (LoadDialogFileEntry) -> Void = { _ in }
        var onFactoryBanner: () -> Void = {}

        private var pressIndex: Int?
        private var pressLocation: CGPoint?
        private var pressingBanner = false
        private var hoveringBanner = false
        private var dragging = false
        private var hoveredPath: String?
        private var hoveredOwner = UUID()
        private let pointerObserverID = UUID()
        private weak var registeredCenter: OxoTooltipCenter?
        private static let dragThreshold: CGFloat = 4

        deinit {
            let center = registeredCenter
            let id = pointerObserverID
            Task { @MainActor in center?.removePointerObserver(id: id) }
        }

        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            if window == nil {
                unregisterPointerObserver()
                clearHover()
            } else {
                syncPointerObserver()
            }
        }

        func syncPointerObserver() {
            if registeredCenter === tooltipCenter { return }
            unregisterPointerObserver()
            guard let center = tooltipCenter else { return }
            registeredCenter = center
            center.setPointerObserver(id: pointerObserverID) { [weak self] event in
                guard let self else { return }
                if let event {
                    self.updateHover(event.windowPoint)
                } else {
                    self.clearHover()
                }
            }
        }

        func unregisterPointerObserver() {
            registeredCenter?.removePointerObserver(id: pointerObserverID)
            registeredCenter = nil
        }

        override var acceptsFirstResponder: Bool { false }
        override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

        override func hitTest(_ point: NSPoint) -> NSView? {
            if passthroughAll || tooltipCenter?.modalCovered == true { return nil }
            if let event = NSApp.currentEvent {
                let secondary = event.type == .rightMouseDown
                    || (event.type == .leftMouseDown && event.modifierFlags.contains(.control))
                if secondary { return nil }
            }
            return bounds.contains(convert(point, from: superview)) ? self : nil
        }

        override func scrollWheel(with event: NSEvent) {
            clearHover()
            if let sv = scrollBox?.scrollView {
                sv.scrollWheel(with: event)
            } else {
                super.scrollWheel(with: event)
            }
        }

        private func row(at windowPoint: CGPoint) -> (index: Int, file: LoadDialogFileEntry)? {
            guard let idx = scrollBox?.rowIndex(forWindowPoint: windowPoint, count: files.count) else { return nil }
            return (idx, files[idx])
        }

        private func isInBanner(_ windowPoint: CGPoint) -> Bool {
            showFactoryBanner && !isListing
                && (scrollBox?.isInFactoryBanner(windowPoint: windowPoint, fileCount: files.count) ?? false)
        }

        func resetBannerHover() {
            guard hoveringBanner else { return }
            hoveringBanner = false
            NSCursor.arrow.set()
        }

        override func mouseDown(with event: NSEvent) {
            if isInBanner(event.locationInWindow) {
                pressingBanner = true
                pressIndex = nil
                pressLocation = nil
                dragging = false
                onPress("factoryBanner")
                return
            }
            pressingBanner = false
            guard !isListing, let hit = row(at: event.locationInWindow), hit.file.isDownloaded else {
                pressIndex = nil
                pressLocation = nil
                return
            }
            pressIndex = hit.index
            pressLocation = convert(event.locationInWindow, from: nil)
            dragging = false
            onPress("file:" + hit.file.relativePath)
        }

        override func mouseDragged(with event: NSEvent) {
            if pressingBanner { return }
            guard !dragging, let idx = pressIndex, idx < files.count, let start = pressLocation else { return }
            let point = convert(event.locationInWindow, from: nil)
            guard hypot(point.x - start.x, point.y - start.y) >= Self.dragThreshold else { return }
            let urls = dragURLs(files[idx])
            guard !urls.isEmpty else { return }
            dragging = true
            onPress(nil)
            let items = urls.enumerated().map { index, url -> NSDraggingItem in
                let item = NSDraggingItem(pasteboardWriter: url as NSURL)
                let icon = NSWorkspace.shared.icon(forFile: url.path)
                let size: CGFloat = 24
                let offset = CGFloat(min(index, 4)) * 3
                item.setDraggingFrame(CGRect(x: point.x - size / 2 + offset, y: point.y - size / 2 - offset, width: size, height: size),
                                      contents: icon)
                return item
            }
            beginDraggingSession(with: items, event: event, source: self)
        }

        override func mouseUp(with event: NSEvent) {
            if pressingBanner {
                pressingBanner = false
                onPress(nil)
                if isInBanner(event.locationInWindow) { onFactoryBanner() }
                return
            }
            let idx = pressIndex
            let wasDragging = dragging
            pressIndex = nil
            pressLocation = nil
            dragging = false
            onPress(nil)
            guard !wasDragging, let idx, idx < files.count, !isListing else { return }
            if let hit = row(at: event.locationInWindow), hit.index == idx {
                onClick(files[idx])
            }
        }

        private func updateHover(_ windowPoint: CGPoint) {
            guard !passthroughAll, tooltipCenter?.modalCovered != true, tooltipCenter?.dropdownOpen != true,
                  window != nil, bounds.contains(convert(windowPoint, from: nil)) else {
                clearHover()
                return
            }
            let overBanner = isInBanner(windowPoint)
            if overBanner != hoveringBanner {
                hoveringBanner = overBanner
                (overBanner ? NSCursor.pointingHand : NSCursor.arrow).set()
            }
            if overBanner {
                clearTooltip()
                return
            }
            guard let center = tooltipCenter else { return }
            guard let hit = row(at: windowPoint) else {
                clearTooltip()
                return
            }
            let file = hit.file
            let L = DrumsL.Browser.self
            let available = L.files.w - 2 * L.sideMargin - L.iconColumnWidth - (file.isDirectory ? 12 : 0)
            guard OxoTextMetrics.width(of: file.name, size: 11, weight: .regular) > available + 1 else {
                clearTooltip()
                return
            }
            if hoveredPath != file.relativePath {
                hoveredPath = file.relativePath
                hoveredOwner = UUID()
            }
            center.hoverExternal(owner: hoveredOwner, text: file.name, optional: false, windowPoint: windowPoint)
        }

        private func clearTooltip() {
            guard hoveredPath != nil else { return }
            hoveredPath = nil
            tooltipCenter?.endExternal(owner: hoveredOwner)
        }

        func clearHover() {
            clearTooltip()
            resetBannerHover()
        }

        func draggingSession(_ session: NSDraggingSession, sourceOperationMaskFor context: NSDraggingContext) -> NSDragOperation {
            context == .withinApplication ? .copy : []
        }

        func draggingSession(_ session: NSDraggingSession, endedAt screenPoint: NSPoint, operation: NSDragOperation) {
            dragging = false
            pressIndex = nil
            pressLocation = nil
        }
    }
}
#endif

#if canImport(UIKit)
extension View {
    /// mac only (AppKit's horizontal elasticity); iPad = `scrollBounceBehavior`.
    func drumsBrowserVerticalOnly() -> some View { self }
}
#endif
