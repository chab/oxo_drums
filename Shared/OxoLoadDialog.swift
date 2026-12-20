import SwiftUI
import UniformTypeIdentifiers

struct OxoLoadDialogHost: View {
    @Bindable var store: SampleStore
    @StateObject private var keyboard = OxoKeyboardObserver()

    var body: some View {
        GeometryReader { proxy in
            let dialogHeight = max(OxoTheme.appSize.height * 0.9, proxy.size.height * 0.75)
            let offsetY = OxoDialogVerticalPlacement.centerOffset(
                availableHeight: proxy.size.height,
                dialogHeight: dialogHeight,
                keyboardHeight: keyboard.height)
            ZStack {
                Color.black.opacity(0.8)
                    .ignoresSafeArea()
                    .onTapGesture { store.closeLoadDialog() }
                OxoLoadDialog(store: store, availableHeight: proxy.size.height)
                    .offset(y: offsetY)
            }
        }
        // SAMPLE-ERA: fills the dialog layer (the visible viewport), which the
        // drums root sizes — a fixed canvas frame would ignore the window.
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .transition(.opacity)
        .animation(.easeOut(duration: 0.2), value: keyboard.height)
    }
}

private struct OxoLoadDialog: View {
    @Bindable var store: SampleStore
    let availableHeight: CGFloat

    @State private var isFolderPickerPresented = false

    private static let minDialogHeight = OxoTheme.appSize.height * 0.9

    private var dialogHeight: CGFloat {
        max(Self.minDialogHeight, availableHeight * 0.75)
    }

    var body: some View {
        VStack(spacing: 8) {
            header
            bodyPanels
        }
        .padding(8)
        .frame(width: OxoTheme.appSize.width * 0.8, height: dialogHeight)
        .background(Color(hex: 0x141518))
        .overlay(
            RoundedRectangle(cornerRadius: 4)
                .strokeBorder(Color(red: 124 / 255, green: 132 / 255, blue: 144 / 255).opacity(0.4), lineWidth: 1))
        .clipShape(RoundedRectangle(cornerRadius: 4))
        .shadow(color: .black.opacity(0.5), radius: 18, y: 10)
        .fileImporter(
            isPresented: $isFolderPickerPresented,
            allowedContentTypes: [.folder],
            allowsMultipleSelection: false) { result in
            if case .success(let urls) = result, let url = urls.first {
                store.addLoadDialogBookmarkedFolder(url)
            }
        }
    }

    private var header: some View {
        HStack {
            Text("LOAD SAMPLE \(store.selectedSlotIndex + 1)")
                .font(.system(size: 10.6, weight: .bold))
                .kerning(1.3)
                .foregroundStyle(Color(red: 219 / 255, green: 223 / 255, blue: 230 / 255).opacity(0.85))
            Spacer(minLength: 0)
            // Only while previewing: with audition off the level is dead
            // weight next to the title.
            if store.loadDialogAudition {
                OxoAuditionMonitorBar(level: Binding(
                    get: { store.auditionMonitorLevel },
                    set: { store.setAuditionMonitorLevel($0) }))
                // Keeps the drag well clear of the close button.
                .padding(.trailing, 18)
            }
            closeButton
        }
        .frame(height: 36)
        .padding(.horizontal, 10)
    }

    private var closeButton: some View {
        Button(action: { store.closeLoadDialog() }) {
            HStack(spacing: 10) {
                Image(systemName: "xmark")
                    .font(.system(size: 9, weight: .semibold))
                Text("close")
                    .font(.system(size: 11.2, weight: .semibold))
            }
            .foregroundStyle(Color(hex: 0x7F8592))
            .padding(.horizontal, 16)
            .frame(minWidth: 81, minHeight: 30)
            .background(Color(hex: 0x1D1F27))
            .clipShape(RoundedRectangle(cornerRadius: 3))
        }
        .buttonStyle(.plain)
    }

    private var bodyPanels: some View {
        GeometryReader { geo in
            let leftWidth = floor(geo.size.width * 0.4)
            let rightWidth = max(geo.size.width - leftWidth, 0)
            HStack(spacing: 0) {
                foldersPanel(width: leftWidth)
                    .frame(width: leftWidth)
                filesPanel(width: rightWidth)
                    .frame(width: rightWidth)
            }
            .frame(width: geo.size.width, height: geo.size.height)
            .overlay(
                RoundedRectangle(cornerRadius: 4)
                    .strokeBorder(OxoTheme.border, lineWidth: 1))
            .clipShape(RoundedRectangle(cornerRadius: 4))
        }
    }

    private func foldersPanel(width: CGFloat) -> some View {
        VStack(spacing: 0) {
            sectionHeader(title: "FOLDERS") {
                Button(action: { isFolderPickerPresented = true }) {
                    Text("ADD")
                        .font(.system(size: 10.2, weight: .bold))
                        .kerning(0.9)
                        .foregroundStyle(Color(hex: 0x7F8592))
                        .frame(minWidth: 42, minHeight: 24)
                        .background(Color(hex: 0x1A1D25))
                        .clipShape(RoundedRectangle(cornerRadius: 2))
                }
                .buttonStyle(.plain)
            }
            ScrollViewReader { proxy in
                ScrollView(.vertical, showsIndicators: false) {
                    VStack(spacing: 0) {
                        ForEach(store.loadDialogFolders) { folder in
                            folderRow(folder)
                                .id(folder.id)
                        }
                    }
                    // Pinned to the measured panel width: on macOS (the VST3/
                    // AUv2 editor) a vertical ScrollView proposes its content's
                    // IDEAL width, so without this the rows lay out as wide as
                    // the longest name and lineLimit(1) never truncates — the
                    // overflow is just clipped at the dialog edge. On iOS the
                    // proposal already is the viewport width (no-op there).
                    .frame(width: width)
                }
                // Jump (not animate) to the preselected folder on open: it
                // may sit below the fold.
                .onAppear {
                    proxy.scrollTo(store.loadDialogFolderID, anchor: .center)
                }
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        }
        .overlay(alignment: .trailing) {
            Rectangle()
                .fill(Color(red: 118 / 255, green: 126 / 255, blue: 136 / 255).opacity(0.2))
                .frame(width: 1)
        }
    }

    private func filesPanel(width: CGFloat) -> some View {
        VStack(spacing: 0) {
            sectionHeader(
                title: "FILES",
                subtitle: store.loadDialogPathComponents.joined(separator: "/"),
                subtitleAction: store.canGoToLoadDialogParent
                    ? { store.goToLoadDialogParentFolder() }
                    : nil
            ) {
                HStack(spacing: 6) {
                    Button(action: {
                        withoutAnimation {
                            store.toggleLoadDialogAudition()
                        }
                    }) {
                        Image(systemName: "speaker.wave.2.fill")
                            .font(.system(size: 11, weight: .semibold))
                            .foregroundStyle(store.loadDialogAudition ? Color(hex: 0x101012) : Color(hex: 0x7F8592))
                            .frame(width: 29, height: 24)
                            .background(store.loadDialogAudition ? OxoTheme.beige : Color(hex: 0x1A1D25))
                            .overlay(
                                RoundedRectangle(cornerRadius: 2)
                                    .strokeBorder(Color(red: 99 / 255, green: 109 / 255, blue: 120 / 255).opacity(0.55), lineWidth: 1))
                            .clipShape(RoundedRectangle(cornerRadius: 2))
                    }
                    .buttonStyle(OxoInstantButtonStyle())
                }
            }

            // Pinned OUTSIDE the scroll: deep in a long folder the way back
            // up must stay reachable without scrolling to the top.
            fileRow(
                label: "..",
                isParent: true,
                isDirectory: true,
                isSelected: false,
                isDownloaded: true,
                sizeText: nil,
                deleteAction: nil,
                action: store.canGoToLoadDialogParent
                    ? { store.goToLoadDialogParentFolder() }
                    : nil)

            ScrollViewReader { proxy in
                ScrollView(.vertical, showsIndicators: false) {
                    VStack(spacing: 0) {
                        ForEach(store.loadDialogFiles) { file in
                            let rowLabel = file.isDirectory
                                ? "\(file.name) \(folderSizeLabel(bytes: file.sizeBytes))"
                                : file.name
                            fileRow(
                                label: rowLabel,
                                isParent: false,
                                isDirectory: file.isDirectory,
                                isSelected: file.isDirectory
                                    ? store.loadDialogHighlightedFolder == file.relativePath
                                    : store.loadDialogSelectedFile == file.relativePath,
                                isDownloaded: file.isDownloaded,
                                sizeText: file.isDirectory ? nil : fileSizeLabel(bytes: file.sizeBytes),
                                deleteAction: store.canDeleteLoadDialogFile(file)
                                    ? { store.deleteLoadDialogFile(file) }
                                    : nil,
                                action: file.isDownloaded ? { store.selectLoadDialogFile(file) } : nil)
                                .id(file.relativePath)
                        }
                    }
                    // Same width pin as FOLDERS: macOS ScrollView ideal-width
                    // proposal would defeat the rows' lineLimit(1).
                    .frame(width: width)
                }
                // Jump to the preselected file on open; snap back to the top
                // when browsing into another folder.
                .onAppear {
                    if let selected = store.loadDialogSelectedFile {
                        proxy.scrollTo(selected, anchor: .center)
                    }
                }
                // Arrow-key stepping: reveal the new row with the smallest
                // possible scroll (no anchor), so the list only moves when the
                // selection would leave the viewport.
                .onChange(of: store.loadDialogKeyboardRevealTick) {
                    if let selected = store.loadDialogSelectedFile {
                        proxy.scrollTo(selected)
                    }
                }
                .onChange(of: store.loadDialogFolderID) {
                    scrollToTop(proxy)
                }
                .onChange(of: store.loadDialogPathComponents) {
                    scrollToTop(proxy)
                }
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        }
    }

    private func scrollToTop(_ proxy: ScrollViewProxy) {
        if let first = store.loadDialogFiles.first {
            proxy.scrollTo(first.relativePath, anchor: .top)
        }
    }

    private func fileSizeLabel(bytes: Int64?) -> String? {
        SampleStore.fileSizeLabel(bytes: bytes)
    }

    private func folderSizeLabel(bytes: Int64?) -> String {
        guard let bytes else { return "" }
        let mb = Double(max(0, bytes)) / (1024.0 * 1024.0)
        return String(format: "(%.1f MB)", mb)
    }

    private func folderListTitle(_ folder: LoadDialogFolder) -> String {
        if folder.id == SampleStore.factoryFolderID
            || folder.id == SampleStore.recordingsFolderID {
            return "\(folder.name) \(folderSizeLabel(bytes: folder.sizeBytes))"
        }
        return folder.name
    }

    @ViewBuilder
    private func sectionHeader<Actions: View>(
        title: String,
        subtitle: String = "",
        subtitleAction: (() -> Void)? = nil,
        @ViewBuilder actions: () -> Actions
    ) -> some View {
        HStack {
            Text(title)
                .font(.system(size: 11, weight: .bold))
                .kerning(1)
                .foregroundStyle(Color(red: 199 / 255, green: 205 / 255, blue: 214 / 255).opacity(0.92))
            if !subtitle.isEmpty {
                if let subtitleAction {
                    Button(action: {
                        withoutAnimation {
                            subtitleAction()
                        }
                    }) {
                        // Current sub-folder; the accent blue of the preset size.
                        Text(subtitle)
                            .font(.system(size: 10, weight: .semibold))
                            .foregroundStyle(OxoTheme.topBarAccent.opacity(0.75))
                            .lineLimit(1)
                            .truncationMode(.head)
                            .padding(.leading, 4)
                            // Slightly larger touch target around the label.
                            .padding(.vertical, 6)
                            .padding(.trailing, 8)
                            .contentShape(Rectangle())
                    }
                    .buttonStyle(OxoInstantButtonStyle())
                } else {
                    // Current sub-folder; the accent blue of the preset size.
                    Text(subtitle)
                        .font(.system(size: 10, weight: .semibold))
                        .foregroundStyle(OxoTheme.topBarAccent.opacity(0.75))
                        .lineLimit(1)
                        .truncationMode(.head)
                        .padding(.leading, 4)
                }
            }
            Spacer(minLength: 0)
            actions()
        }
        .frame(height: 40)
        .padding(.horizontal, 10)
        .background(Color(red: 10 / 255, green: 12 / 255, blue: 15 / 255).opacity(0.5))
        .overlay(alignment: .bottom) {
            Rectangle()
                .fill(Color(red: 118 / 255, green: 126 / 255, blue: 136 / 255).opacity(0.22))
                .frame(height: 1)
        }
    }

    private func folderRow(_ folder: LoadDialogFolder) -> some View {
        let selected = store.loadDialogFolderID == folder.id
        return Button(action: {
            withoutAnimation {
                store.selectLoadDialogFolder(folder.id)
            }
        }) {
            HStack(spacing: 8) {
                OxoEllipsizedRowText(text: folderListTitle(folder), fontSize: 14.4,
                                     weight: selected ? .semibold : .regular)
                if folder.id == SampleStore.recordingsFolderID, store.canPurgeRecordings {
                    Button(action: {
                        withoutAnimation {
                            store.requestPurgeRecordingsPrompt()
                        }
                    }) {
                        Text("clean up")
                            .font(.system(size: 11, weight: .semibold))
                            .foregroundStyle(Color(red: 196 / 255, green: 124 / 255, blue: 124 / 255).opacity(0.95))
                            .frame(height: 16)
                            .contentShape(Rectangle())
                    }
                    .buttonStyle(OxoInstantButtonStyle())
                }
                if folder.deletable {
                    Button(action: {
                        withoutAnimation {
                            store.removeLoadDialogBookmarkedFolder(folder.id)
                        }
                    }) {
                        Image(systemName: "xmark")
                            .font(.system(size: 10, weight: .medium))
                            .frame(width: 16, height: 16)
                            .contentShape(Rectangle())
                    }
                    .buttonStyle(OxoInstantButtonStyle())
                }
            }
            .font(.system(size: 14.4, weight: selected ? .semibold : .regular))
            .foregroundStyle(selected
                             ? Color(red: 33 / 255, green: 30 / 255, blue: 20 / 255).opacity(0.96)
                             : Color(red: 188 / 255, green: 194 / 255, blue: 203 / 255).opacity(0.85))
            .padding(.horizontal, 12)
            .frame(maxWidth: .infinity)
            .frame(height: 36)
            .background(selected ? OxoTheme.beige : .clear)
            .overlay(alignment: .bottom) {
                Rectangle()
                    .fill(Color(red: 104 / 255, green: 112 / 255, blue: 122 / 255).opacity(0.16))
                    .frame(height: 1)
            }
            .contentShape(Rectangle())
        }
        .frame(maxWidth: .infinity)
        .buttonStyle(OxoInstantButtonStyle())
    }

    @ViewBuilder
    private func fileRow(
        label: String,
        isParent: Bool,
        isDirectory: Bool,
        isSelected: Bool,
        isDownloaded: Bool,
        sizeText: String?,
        deleteAction: (() -> Void)?,
        action: (() -> Void)?
    ) -> some View {
        Button(action: {
            withoutAnimation { action?() }
        }) {
            HStack(spacing: 0) {
                Group {
                    if isParent {
                        Text("←")
                            .font(.system(size: 13, weight: .semibold))
                    } else if isDirectory {
                        Image(systemName: "folder.fill")
                            .font(.system(size: 12, weight: .semibold))
                    } else if !isDownloaded {
                        Image(systemName: "icloud.slash")
                            .font(.system(size: 12, weight: .semibold))
                    } else {
                        OxoWaveformRowIcon(color: isSelected
                                           ? Color(red: 33 / 255, green: 30 / 255, blue: 20 / 255).opacity(0.96)
                                           : Color(red: 171 / 255, green: 179 / 255, blue: 192 / 255).opacity(0.9))
                    }
                }
                .frame(width: 24, alignment: .leading)

                OxoEllipsizedRowText(text: label, fontSize: 14.4)

                if !isParent, !isDirectory, let deleteAction {
                    Button(action: {
                        withoutAnimation {
                            deleteAction()
                        }
                    }) {
                        Image(systemName: "xmark")
                            .font(.system(size: 10, weight: .medium))
                            .foregroundStyle(Color(red: 196 / 255, green: 124 / 255, blue: 124 / 255).opacity(0.95))
                            .frame(width: 28, height: 16, alignment: .trailing)
                            .contentShape(Rectangle())
                    }
                    .buttonStyle(OxoInstantButtonStyle())
                }

                Group {
                    if isDirectory {
                        // A folder opens on the tap.
                        Image(systemName: "chevron.right")
                            .font(.system(size: 11, weight: .semibold))
                            .opacity(0.5)
                    } else {
                        Text(sizeText ?? "")
                            .font(.system(size: 11.2, weight: .regular))
                            .foregroundStyle(Color(red: 133 / 255, green: 142 / 255, blue: 153 / 255).opacity(0.88))
                    }
                }
                .frame(width: 62, alignment: .trailing)
            }
            .font(.system(size: 14.4, weight: .regular))
            .foregroundStyle(
                isSelected
                ? Color(red: 33 / 255, green: 30 / 255, blue: 20 / 255).opacity(0.96)
                : isParent
                    ? Color(red: 133 / 255, green: 142 / 255, blue: 153 / 255).opacity(0.9)
                    : Color(red: 184 / 255, green: 190 / 255, blue: 200 / 255).opacity(0.9))
            .padding(.horizontal, 10)
            .frame(maxWidth: .infinity)
            .frame(height: 36)
            .background(isSelected ? OxoTheme.beige : .clear)
            .overlay(alignment: .bottom) {
                Rectangle()
                    .fill(Color(red: 104 / 255, green: 112 / 255, blue: 122 / 255).opacity(0.14))
                    .frame(height: 1)
            }
            .contentShape(Rectangle())
        }
        .frame(maxWidth: .infinity)
        .opacity(action == nil ? 0.55 : 1)
        .allowsHitTesting(action != nil)
        .buttonStyle(OxoInstantButtonStyle())
    }

}

private struct OxoWaveformRowIcon: View {
    let color: Color

    private let barHeights: [CGFloat] = [4, 8, 11, 6, 11, 8, 4]

    var body: some View {
        HStack(spacing: 1) {
            ForEach(Array(barHeights.enumerated()), id: \.offset) { _, height in
                Rectangle()
                    .fill(color)
                    .frame(width: 1, height: height)
            }
        }
        .frame(width: 13, height: 13, alignment: .center)
    }
}
