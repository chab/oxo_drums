import SwiftUI

struct OxoPresetDialogHost: View {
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
                    .onTapGesture { store.closePresetDialog() }
                OxoPresetDialog(store: store, availableHeight: proxy.size.height)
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


private struct OxoPresetDialog: View {
    @Environment(\.oxoTheme) private var theme
    @Bindable var store: SampleStore
    let availableHeight: CGFloat
    @FocusState private var saveNameFocused: Bool

    private static let minDialogHeight = OxoTheme.appSize.height * 0.9

    private var dialogHeight: CGFloat {
        max(Self.minDialogHeight, availableHeight * 0.75)
    }

    private var titleColor: Color {
        theme.dialogText.opacity(0.85)
    }

    private var canConfirmSave: Bool {
        !store.presetDialogSaveName.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
    }

    /// Only pop the iOS keyboard when the name still needs typing: an already
    /// named preset is usually just re-saved, and the keyboard gets in the way.
    /// On the desktop (VST3/AU) focus costs nothing, so the name field is
    /// always ready to type over.
    private var shouldFocusSaveName: Bool {
#if os(macOS)
        return true
#else
        let name = store.presetDialogSaveName.trimmingCharacters(in: .whitespacesAndNewlines)
        return name.isEmpty
            || name.caseInsensitiveCompare(SamplePreset.defaultPresetName) == .orderedSame
#endif
    }

    var body: some View {
        VStack(spacing: 8) {
            header
            bodyPanels
        }
        .padding(8)
        .frame(width: OxoTheme.appSize.width * 0.8, height: dialogHeight)
        .background(theme.dialogBg)
        .overlay(
            RoundedRectangle(cornerRadius: 4)
                .strokeBorder(theme.dialogBorder, lineWidth: 1))
        .clipShape(RoundedRectangle(cornerRadius: 4))
        .shadow(color: .black.opacity(0.5), radius: 18, y: 10)
        // Focus set in the SAME turn as the field appearing is dropped (the
        // text field is not in the responder chain yet — hosted mac plugin
        // windows never took it): hop like the name-prompt layer does.
        .onAppear {
            if store.presetDialogIsSaveMode && shouldFocusSaveName {
                DispatchQueue.main.async { saveNameFocused = true }
            }
        }
        .onChange(of: store.presetDialogMode) {
            let wanted = store.presetDialogIsSaveMode && shouldFocusSaveName
            DispatchQueue.main.async { saveNameFocused = wanted }
        }
    }

    private var header: some View {
        HStack(spacing: 12) {
            if store.presetDialogIsSaveMode {
                saveHeaderContent
            } else {
                Text("LOAD \(noun)")
                    .font(.system(size: 10.6, weight: .bold))
                    .kerning(1.3)
                    .foregroundStyle(titleColor)
            }
            Spacer(minLength: 0)
            if store.presetDialogIsSaveMode {
                saveButton
            }
            closeButton
        }
        .frame(height: 30)
        .padding(.horizontal, 10)
    }

    /// OXO DRUMS: the dialog serves the PRESETS and the KITS section of the
    /// library (SampleStore.presetDialogLibrary).
    private var noun: String { store.presetDialogLibrary.noun.uppercased() }

    private var saveHeaderContent: some View {
        HStack(spacing: 10) {
            Text("SAVE \(noun) AS")
                .font(.system(size: 10.6, weight: .bold))
                .kerning(1.3)
                .foregroundStyle(titleColor)

            ZStack(alignment: .trailing) {
                TextField("\(store.presetDialogLibrary.noun.capitalized) name", text: $store.presetDialogSaveName)
                    .textFieldStyle(.plain)
                    .focused($saveNameFocused)
                    .submitLabel(.done)
                    .onSubmit { store.confirmPresetDialogSave() }
                    .font(.system(size: 12.5, weight: .semibold))
                    .foregroundStyle(theme.dialogText)
                    .padding(.leading, 10)
                    .padding(.trailing, store.presetDialogSaveName.isEmpty ? 10 : 30)
                    .frame(width: 206, height: 30)
                    .background(theme.dialogFieldBg)
                    .overlay(
                        RoundedRectangle(cornerRadius: 4)
                            .strokeBorder(theme.dialogBorder, lineWidth: 1))
                    .clipShape(RoundedRectangle(cornerRadius: 4))

                if !store.presetDialogSaveName.isEmpty {
                    Button {
                        store.presetDialogSaveName = ""
                        saveNameFocused = true
                    } label: {
                        Image(systemName: "xmark.circle.fill")
                            .font(.system(size: 12, weight: .semibold))
                            .foregroundStyle(theme.dialogMutedText)
                            .frame(width: 18, height: 18)
                    }
                    .buttonStyle(.plain)
                    .padding(.trailing, 7)
                }
            }

            consolidateToggle
                // Clear of the name field's clear-cross: close enough to
                // mis-tap without this gap.
                .padding(.leading, 25)
        }
    }

    /// OXO DRUMS: "Consolidate samples" (the "Default" shortcut's place) —
    /// the save copies every sample into "<name>.samples" beside the file;
    /// off, the file references the samples where they are. A preference
    /// per section, remembered.
    private var consolidateToggle: some View {
        Button(action: {
            withoutAnimation {
                store.setConsolidateSamplesOnSave(!store.consolidateSamplesOnSave)
            }
        }) {
            HStack(spacing: 6) {
                Image(systemName: store.consolidateSamplesOnSave ? "checkmark.square.fill" : "square")
                    .font(.system(size: 12, weight: .semibold))
                    .foregroundStyle(store.consolidateSamplesOnSave ? theme.dialogAccent : theme.dialogMutedText)
                Text("Consolidate samples")
                    .font(.system(size: 10.6, weight: .semibold))
                    .kerning(0.9)
                    .foregroundStyle(theme.dialogMutedText)
            }
            .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
        .help("Copy every sample of the \(store.presetDialogLibrary.noun) into a \"<name>.samples\" folder beside the file")
    }

    private var saveButton: some View {
        Button(action: { store.confirmPresetDialogSave() }) {
            HStack(spacing: 10) {
                Image(systemName: "checkmark")
                    .font(.system(size: 9, weight: .semibold))
                Text("Save")
                    .font(.system(size: 11.2, weight: .semibold))
            }
            .foregroundStyle(theme.dialogAccentText)
            .padding(.horizontal, 16)
            .frame(minWidth: 81, minHeight: 30)
            .background(theme.dialogAccent)
            .clipShape(RoundedRectangle(cornerRadius: 3))
        }
        .buttonStyle(.plain)
        .opacity(canConfirmSave ? 1 : 0.55)
        .allowsHitTesting(canConfirmSave)
    }

    private var closeButton: some View {
        Button(action: { store.closePresetDialog() }) {
            HStack(spacing: 10) {
                Image(systemName: "xmark")
                    .font(.system(size: 9, weight: .semibold))
                Text("close")
                    .font(.system(size: 11.2, weight: .semibold))
            }
            .foregroundStyle(theme.dialogButtonText)
            .padding(.horizontal, 16)
            .frame(minWidth: 81, minHeight: 30)
            .background(theme.dialogButtonBg)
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
                    .strokeBorder(theme.dialogLine, lineWidth: 1))
            .clipShape(RoundedRectangle(cornerRadius: 4))
        }
    }

    private func foldersPanel(width: CGFloat) -> some View {
        VStack(spacing: 0) {
            sectionHeader(title: "FOLDERS") {
                // OXO DRUMS: a preset save can make a folder; kits / pads
                // only browse the ones made in the OS.
                if store.presetDialogLibrary.offersNewFolder {
                    Button(action: { store.requestCreatePresetDialogFolder() }) {
                        Text("NEW")
                            .font(.system(size: 10.2, weight: .bold))
                            .kerning(0.9)
                            .foregroundStyle(theme.dialogButtonText)
                            .frame(minWidth: 42, minHeight: 24)
                            .background(theme.dialogButtonBg)
                            .clipShape(RoundedRectangle(cornerRadius: 2))
                    }
                    .buttonStyle(.plain)
                }
            }
            ScrollViewReader { proxy in
                ScrollView(.vertical, showsIndicators: false) {
                    VStack(spacing: 0) {
                        ForEach(store.presetDialogFolders) { folder in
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
                .onAppear {
                    proxy.scrollTo(store.presetDialogFolderID, anchor: .center)
                }
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        }
        .overlay(alignment: .trailing) {
            Rectangle()
                .fill(theme.dialogLine)
                .frame(width: 1)
        }
    }

    private func filesPanel(width: CGFloat) -> some View {
        VStack(spacing: 0) {
            sectionHeader(
                title: "FILES",
                subtitle: store.presetDialogPathComponents.joined(separator: "/"),
                subtitleAction: store.canGoToPresetDialogParent
                    ? { store.goToPresetDialogParentFolder() }
                    : nil
            ) {
                EmptyView()
            }

            // Pinned OUTSIDE the scroll: deep in a long folder the way back
            // up must stay reachable without scrolling to the top.
            if store.presetDialogInFactory {
                parentRow
            }

            ScrollViewReader { proxy in
                ScrollView(.vertical, showsIndicators: false) {
                    VStack(spacing: 0) {
                        if store.presetDialogFiles.isEmpty {
                            emptyFileRow
                        } else {
                            ForEach(store.presetDialogFiles) { file in
                                fileRow(file)
                                    .id(file.id)
                            }
                        }
                    }
                    // Same width pin as FOLDERS: macOS ScrollView ideal-width
                    // proposal would defeat the rows' lineLimit(1).
                    .frame(width: width)
                }
                // Jump (not animate) to the preselected preset on open: with a
                // long list it sits below the fold, and the dialog opens on the
                // loaded preset precisely so the user can see it.
                .onAppear {
                    scrollToSelectedFile(proxy)
                }
                // The dialog can switch LOAD <-> SAVE while presented, which
                // re-aims the selection without a fresh onAppear.
                .onChange(of: store.presetDialogMode) {
                    scrollToSelectedFile(proxy)
                }
                // Switching folder normally starts at the top, but a selection
                // can come with it (the "Default" shortcut aims at Home + a
                // file); showing that wins over the top of the list.
                // Arrow-key stepping: reveal the new row with the smallest
                // possible scroll (no anchor), so the list only moves when the
                // selection would leave the viewport.
                .onChange(of: store.presetDialogKeyboardRevealTick) {
                    guard let selected = store.presetDialogSelectedFile,
                          let match = store.presetDialogFiles.first(where: {
                              $0.name.caseInsensitiveCompare(selected) == .orderedSame
                          }) else { return }
                    proxy.scrollTo(match.id)
                }
                .onChange(of: store.presetDialogFolderID) {
                    if store.presetDialogSelectedFile != nil {
                        scrollToSelectedFile(proxy)
                    } else if let first = store.presetDialogFiles.first {
                        proxy.scrollTo(first.id, anchor: .top)
                    }
                }
                .onChange(of: store.presetDialogPathComponents) {
                    if let first = store.presetDialogFiles.first {
                        proxy.scrollTo(first.id, anchor: .top)
                    }
                }
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        }
    }

    private func scrollToSelectedFile(_ proxy: ScrollViewProxy) {
        guard let selected = store.presetDialogSelectedFile,
              let match = store.presetDialogFiles.first(where: {
                  $0.name.caseInsensitiveCompare(selected) == .orderedSame
              }) else { return }
        proxy.scrollTo(match.id, anchor: .center)
    }

    /// Same look as the LOAD sample dialog's "..." row: dimmed and inert at
    /// the Factory root, steps one level up anywhere deeper.
    private var parentRow: some View {
        let enabled = store.canGoToPresetDialogParent
        return Button(action: {
            withoutAnimation {
                store.goToPresetDialogParentFolder()
            }
        }) {
            HStack(spacing: 0) {
                Text("←")
                    .font(.system(size: 13, weight: .semibold))
                    .frame(width: 24, alignment: .leading)
                Text("..")
                    .lineLimit(1)
                    .frame(maxWidth: .infinity, alignment: .leading)
            }
            .font(.system(size: 12, weight: .regular))
            .foregroundStyle(theme.dialogText.opacity(enabled ? 0.9 : 0.35))
            .padding(.horizontal, 10)
            .frame(maxWidth: .infinity)
            .frame(height: 30)
            .overlay(alignment: .bottom) {
                Rectangle()
                    .fill(theme.dialogLine)
                    .frame(height: 1)
            }
            .contentShape(Rectangle())
        }
        .frame(maxWidth: .infinity)
        .buttonStyle(OxoInstantButtonStyle())
        .allowsHitTesting(enabled)
    }

    private var emptyFileRow: some View {
        HStack {
            Text("No \(store.presetDialogLibrary.noun)s")
                .font(.system(size: 12, weight: .regular))
                .foregroundStyle(theme.dialogMutedText)
            Spacer(minLength: 0)
        }
        .padding(.horizontal, 10)
        .frame(maxWidth: .infinity)
        .frame(height: 30)
        .overlay(alignment: .bottom) {
            Rectangle()
                .fill(theme.dialogLine)
                .frame(height: 1)
        }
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
                .font(.system(size: 9.5, weight: .bold))
                .kerning(1.2)
                .foregroundStyle(theme.dialogText.opacity(0.7))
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
                            .foregroundStyle(theme.dialogMutedText)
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
                        .foregroundStyle(theme.dialogMutedText)
                        .lineLimit(1)
                        .truncationMode(.head)
                        .padding(.leading, 4)
                }
            }
            Spacer(minLength: 0)
            actions()
        }
        .frame(height: 32)
        .padding(.horizontal, 10)
        .overlay(alignment: .bottom) {
            Rectangle()
                .fill(theme.dialogLine)
                .frame(height: 1)
        }
    }

    private func folderRow(_ folder: PresetDialogFolder) -> some View {
        let selected = store.presetDialogFolderID == folder.id
        return Button(action: {
            withoutAnimation {
                store.selectPresetDialogFolder(folder.id)
            }
        }) {
            HStack(spacing: 8) {
                OxoEllipsizedRowText(text: folder.name, fontSize: 12,
                                     weight: selected ? .semibold : .regular)
                if folder.deletable {
                    Button(action: {
                        withoutAnimation {
                            store.requestDeletePresetDialogFolder(folder.id)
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
                             ? theme.dialogAccentText
                             : theme.dialogText)
            .padding(.horizontal, 12)
            .frame(maxWidth: .infinity)
            .frame(height: 30)
            .background(selected ? theme.dialogAccent : .clear)
            .overlay(alignment: .bottom) {
                Rectangle()
                    .fill(theme.dialogLine)
                    .frame(height: 1)
            }
            .contentShape(Rectangle())
        }
        .frame(maxWidth: .infinity)
        .buttonStyle(OxoInstantButtonStyle())
    }

    private func fileRow(_ file: PresetDialogFileEntry) -> some View {
        let isSelected = file.isDirectory
            ? store.presetDialogHighlightedFolder == file.name
            : store.presetDialogSelectedFile?.caseInsensitiveCompare(file.name) == .orderedSame
        return Button(action: {
            withoutAnimation {
                store.selectPresetDialogFile(file)
            }
        }) {
            HStack(spacing: 0) {
                Image(systemName: file.isDirectory ? "folder.fill" : "doc")
                    .font(.system(size: 12, weight: .semibold))
                    .foregroundStyle(isSelected
                                     ? theme.dialogAccentText
                                     : theme.dialogText)
                    .frame(width: 24, alignment: .leading)

                OxoEllipsizedRowText(text: file.name, fontSize: 12)

                // Factory content is read-only: no delete affordance there.
                if !file.isDirectory && !store.presetDialogInFactory {
                    Button(action: {
                        withoutAnimation {
                            store.requestDeletePresetDialogFile(file.name)
                        }
                    }) {
                        Image(systemName: "xmark")
                            .font(.system(size: 10, weight: .medium))
                            .foregroundStyle(Color(red: 196 / 255, green: 124 / 255, blue: 124 / 255).opacity(0.95))
                            .frame(width: 16, height: 16, alignment: .center)
                            .contentShape(Rectangle())
                    }
                    .buttonStyle(OxoInstantButtonStyle())
                    .frame(width: 28, alignment: .trailing)
                }

                // Same column geometry as the LOAD dialog rows.
                Group {
                    if file.isDirectory {
                        // A folder opens on the click.
                        Image(systemName: "chevron.right")
                            .font(.system(size: 10, weight: .semibold))
                            .opacity(0.5)
                    } else {
                        Text(SampleStore.fileSizeLabel(bytes: file.sizeBytes) ?? "")
                            .font(.system(size: 9.5, weight: .regular))
                            .foregroundStyle(isSelected
                                             ? theme.dialogAccentText.opacity(0.7)
                                             : theme.dialogMutedText)
                    }
                }
                .frame(width: 62, alignment: .trailing)
            }
            .font(.system(size: 12, weight: .regular))
            .foregroundStyle(
                isSelected
                ? theme.dialogAccentText
                : theme.dialogText)
            .padding(.horizontal, 10)
            .frame(maxWidth: .infinity)
            .frame(height: 30)
            .background(isSelected ? theme.dialogAccent : .clear)
            .overlay(alignment: .bottom) {
                Rectangle()
                    .fill(theme.dialogLine)
                    .frame(height: 1)
            }
            .contentShape(Rectangle())
        }
        .frame(maxWidth: .infinity)
        .buttonStyle(OxoInstantButtonStyle())
    }
}
