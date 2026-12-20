//
//  OxoSimpleRootView.swift
//  Shared between the standalone app and the AU extension.
//
//  Main plugin UI. Fixed 1024x335 design space, scaled to fit the host window
//  while keeping proportions.
//
//  LAYOUT RULE: this file contains NO spacing, padding or stack-based
//  positioning. Every element is placed with `.oxoPlace(OxoL...)` at an
//  absolute rect taken from OxoLayout.swift (measured on the HTML prototype),
//  so moving one element can never disturb another.
//
//  Functional: slot select, voice mode, START/END/LOOP sliders, loop mode,
//  random-start + crossfade mini knobs, MIDI channel / root key scrubbers,
//  mute/solo, REC meter + INPUT toggle + INPUT/MONITOR knobs, red hold-to-
//  record trigger pads, all TUNE/LFO/FILTER/SHAPE/OUTPUT knobs, preset
//  save/load/delete + hamburger menu (oxo_steps-style top bar).
//

import CoreText
import Foundation
import ImageIO
import SwiftUI
import UniformTypeIdentifiers

#if canImport(UIKit)
import UIKit
#endif

#if canImport(UIKit)
private struct DocumentPicker: UIViewControllerRepresentable {
    let contentTypes: [UTType]
    let onComplete: (Result<[URL], Error>) -> Void

    func makeCoordinator() -> Coordinator {
        Coordinator(onComplete: onComplete)
    }

    func makeUIViewController(context: Context) -> UIDocumentPickerViewController {
        let picker = UIDocumentPickerViewController(forOpeningContentTypes: contentTypes, asCopy: false)
        picker.delegate = context.coordinator
        picker.allowsMultipleSelection = false
        return picker
    }

    func updateUIViewController(_ uiViewController: UIDocumentPickerViewController, context: Context) {}

    final class Coordinator: NSObject, UIDocumentPickerDelegate {
        let onComplete: (Result<[URL], Error>) -> Void

        init(onComplete: @escaping (Result<[URL], Error>) -> Void) {
            self.onComplete = onComplete
        }

        func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
            onComplete(.success(urls))
        }

        func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) {
            let error = NSError(domain: NSCocoaErrorDomain, code: NSUserCancelledError)
            onComplete(.failure(error))
        }
    }
}
#else
private struct DocumentPicker: View {
    let contentTypes: [UTType]
    let onComplete: (Result<[URL], Error>) -> Void
    @Environment(\.dismiss) private var dismiss
    @State private var panelPresented = false
    @State private var hostWindow: NSWindow?

    var body: some View {
        Color.clear
            .frame(width: 1, height: 1)
            .background {
                WindowAccessor { window in
                    if hostWindow == nil, let window {
                        hostWindow = window
                    }
                }
                .frame(width: 0, height: 0)
            }
            .onAppear {
                guard !panelPresented else { return }
                panelPresented = true
                // This view is commonly used as `.sheet` content. Dismiss that
                // placeholder immediately and present a native panel attached
                // to the host window, so no black rectangle can linger.
                DispatchQueue.main.async {
                    dismiss()
                    presentPanel()
                }
            }
    }

    private func presentPanel() {
        let panel = NSOpenPanel()
        panel.allowsMultipleSelection = false
        let wantsFolder = contentTypes.contains(.folder)
        panel.canChooseDirectories = wantsFolder
        panel.canChooseFiles = !wantsFolder
        if !wantsFolder {
            panel.allowedContentTypes = contentTypes
        }
        let completion: (NSApplication.ModalResponse) -> Void = { response in
            if response == .OK, !panel.urls.isEmpty {
                onComplete(.success(panel.urls))
            } else {
                onComplete(.failure(NSError(domain: NSCocoaErrorDomain, code: NSUserCancelledError)))
            }
        }
        if let hostWindow {
            panel.beginSheetModal(for: hostWindow, completionHandler: completion)
        } else if let activeWindow = NSApp.keyWindow ?? NSApp.mainWindow {
            panel.beginSheetModal(for: activeWindow, completionHandler: completion)
        } else {
            panel.begin(completionHandler: completion)
        }
    }
}
#endif

#if canImport(UIKit)
/// iOS "Save to Files" sheet: exports a staged temp file as a copy. The
/// filename field at the top of the sheet is editable, so the user names
/// the file the native way (we only seed the default).
private struct DocumentExportPicker: UIViewControllerRepresentable {
    let fileURL: URL
    /// Exported with it into the same place (a preset's "<name>.samples").
    var companionURLs: [URL] = []
    let onComplete: (Result<[URL], Error>) -> Void

    func makeCoordinator() -> DocumentPicker.Coordinator {
        DocumentPicker.Coordinator(onComplete: onComplete)
    }

    func makeUIViewController(context: Context) -> UIDocumentPickerViewController {
        let picker = UIDocumentPickerViewController(forExporting: [fileURL] + companionURLs, asCopy: true)
        picker.delegate = context.coordinator
        return picker
    }

    func updateUIViewController(_ uiViewController: UIDocumentPickerViewController, context: Context) {}
}
#else
private struct DocumentExportPicker: View {
    let fileURL: URL
    let onComplete: (Result<[URL], Error>) -> Void
    @Environment(\.dismiss) private var dismiss
    @State private var panelPresented = false
    @State private var hostWindow: NSWindow?

    var body: some View {
        Color.clear
            .frame(width: 1, height: 1)
            .background {
                WindowAccessor { window in
                    if hostWindow == nil, let window {
                        hostWindow = window
                    }
                }
                .frame(width: 0, height: 0)
            }
            .onAppear {
                guard !panelPresented else { return }
                panelPresented = true
                DispatchQueue.main.async {
                    dismiss()
                    presentPanel()
                }
            }
    }

    private func presentPanel() {
        let panel = NSSavePanel()
        panel.nameFieldStringValue = fileURL.lastPathComponent
        let completion: (NSApplication.ModalResponse) -> Void = { response in
            if response == .OK, let target = panel.url {
                do {
                    if FileManager.default.fileExists(atPath: target.path) {
                        try FileManager.default.removeItem(at: target)
                    }
                    try FileManager.default.copyItem(at: fileURL, to: target)
                    onComplete(.success([target]))
                } catch {
                    onComplete(.failure(error))
                }
            } else {
                onComplete(.failure(NSError(domain: NSCocoaErrorDomain, code: NSUserCancelledError)))
            }
        }
        if let hostWindow {
            panel.beginSheetModal(for: hostWindow, completionHandler: completion)
        } else if let activeWindow = NSApp.keyWindow ?? NSApp.mainWindow {
            panel.beginSheetModal(for: activeWindow, completionHandler: completion)
        } else {
            panel.begin(completionHandler: completion)
        }
    }
}
#endif

struct OxoSimpleRootView: View {
    @Bindable var store: SampleStore
    @Environment(\.displayScale) private var displayScale

    init(store: SampleStore) {
        self.store = store
        OxoTheme.applyUIKitAppearance()
    }

    var body: some View {
        GeometryReader { geo in
            // WIDTH-DRIVEN, like Oxo Sample's root: the panel always takes the
            // whole host width and its height follows (1024x335 aspect). A
            // shorter host clips the bottom instead of letterboxing the
            // right (Sample: sampler-only column, no scroll strips).
            let scale = Self.safeScale(geo.size.width / OxoTheme.appSize.width)
            // Device pixels per design point: everything placed through
            // `.oxoPlace` rounds its edges onto this grid, so 1pt borders land
            // on whole pixels instead of smearing across two.
            let grid = scale * displayScale
            let origin = geo.frame(in: .global).origin
            let contentHeight = Self.contentHeight(forWidth: geo.size.width)
            ZStack(alignment: .topLeading) {
                OxoTheme.bg.ignoresSafeArea()
                ZStack(alignment: .topLeading) {
                    OxoAppView(store: store)
                }
                .frame(width: OxoTheme.appSize.width, height: OxoTheme.appSize.height)
                .scaleEffect(scale, anchor: .topLeading)
                // Snapping inside the UI only pays off if its origin sits on a
                // whole device pixel too.
                .offset(
                    x: pixelAlignment(origin.x),
                    y: pixelAlignment(origin.y))
                .environment(\.oxoPixelGrid, grid)
                .environment(\.drumsHostedZoomScale, scale)
                .frame(width: geo.size.width, height: contentHeight, alignment: .topLeading)
            }
            // Explicit geometry size + topLeading: the fixed 1024pt child
            // widens the ZStack past a smaller window, and the default center
            // alignment would then push the top-left off-screen.
            .frame(width: geo.size.width, height: geo.size.height, alignment: .topLeading)
            .clipped()
        }
        .ignoresSafeArea(.keyboard, edges: .bottom)
        .overlay {
            // oxo_steps HostedFullscreenPrompt: the save-preset name prompt
            // replaces the whole UI with a big black overlay (unscaled).
            // Same deferred removal as the dialog layer (see DeferredDismissal).
            DeferredDismissal(store.dialog.flatMap { $0.kind == .prompt && $0.prefersFullscreen ? $0 : nil }) { request in
                FullscreenPrompt(store: store, request: request)
                    .id(request.id)
            }
        }
    }

    private static func safeScale(_ value: CGFloat) -> CGFloat {
        value.isFinite && value > 0 ? value : 1
    }

    /// Panel height at a given host width, with the same rounding as the
    /// body. Internal (not private): the VST3 editor bridge sizes the host
    /// window to fit the content.
    static func contentHeight(forWidth width: CGFloat) -> CGFloat {
        (OxoTheme.appSize.height * safeScale(width / OxoTheme.appSize.width)).rounded()
    }

    /// Shift (in points) that moves `position` onto a whole device pixel.
    private func pixelAlignment(_ position: CGFloat) -> CGFloat {
        guard displayScale > 0 else { return 0 }
        let pixels = position * displayScale
        return (pixels.rounded() - pixels) / displayScale
    }
}

// MARK: - App container

#if !canImport(UIKit)
private struct WindowAccessor: NSViewRepresentable {
    let onResolve: (NSWindow?) -> Void

    func makeNSView(context: Context) -> NSView {
        let view = NSView(frame: .zero)
        DispatchQueue.main.async {
            onResolve(view.window)
        }
        return view
    }

    func updateNSView(_ nsView: NSView, context: Context) {
        DispatchQueue.main.async {
            onResolve(nsView.window)
        }
    }
}
#endif

/// The Oxo Simple canvas (1024x335). OXO DRUMS: hosted as the bottom-right
/// PANEL of the Drums canvas with `showsTopBar` / `showsDialogLayer` off —
/// the Drums root draws the top bar (`OxoTopBar`, shifted) and hosts
/// `SamplerDialogLayer` over its whole canvas itself.
struct OxoAppView: View {
    @Bindable var store: SampleStore
    var showsTopBar = true
    var showsDialogLayer = true
    @State private var copyCancelPointerHandled = false
#if !canImport(UIKit)
    @State private var hostWindow: NSWindow?
    @State private var exportFolderPanelActive = false
    @State private var presetExportPanelActive = false
    @State private var importAllFolderPanelActive = false
    @State private var importOnePresetPanelActive = false
    @State private var slotSampleSavePanelActive = false
    @State private var themeFilePanelActive = false
#endif

    var body: some View {
        let theme = store.knobTheme
        ZStack(alignment: .topLeading) {
            // `bg`, not `panel` — the topbar strip and the panel surround
            // must match the canvas (one global background). OXO DRUMS:
            // embedded (no top bar) the Drums canvas paints both, and this
            // canvas' hidden top-bar band overlaps the sequencer's last rows,
            // so nothing is painted here then.
            if showsTopBar {
                theme.color(.bg)
                // The theme's background image, bottom-most over the base.
                if let image = store.knobBackgroundImage {
                    OxoBackgroundImageView(image: image)
                        .opacity(theme.number(.backgroundImageAlpha))
                }
            }
            // Top bar strip: transparent in the default theme (the canvas
            // shows through), a theme may paint it.
            if showsTopBar {
                theme.color(.topbarBg)
                    .oxoPlace(OxoRect(0, 0, OxoTheme.appSize.width, OxoL.panel.y))
            }
            chrome
            if showsTopBar {
                OxoTopBar(store: store)
            }
            OxoRecGroup(store: store)
            OxoWaveStrip(store: store)
            OxoControlsRow(store: store)
            if SimpleFeatures.showsUnlockOverlay && !store.isProUnlocked {
                UnlockOverlay(store: store)
            }
            if store.isMIDILearnActive {
                MidiLearnOverlay(store: store)
            }
            if showsDialogLayer {
                SamplerDialogLayer(store: store)
            }
        }
        .environment(\.oxoTheme, theme)
        .frame(width: OxoTheme.appSize.width, height: OxoTheme.appSize.height)
#if canImport(UIKit)
        .sheet(isPresented: $store.isExportFolderPickerPresented) {
            DocumentPicker(contentTypes: [.folder]) { result in
                store.handleExportFolderPickerResult(result)
            }
        }
        .sheet(
            isPresented: $store.isPresetExportPickerPresented,
            onDismiss: { store.cleanupPresetExportTemp() }
        ) {
            if let fileURL = store.presetExportTempURL {
                DocumentExportPicker(fileURL: fileURL, companionURLs: store.presetExportSampleFolderURLs) { result in
                    store.handlePresetExportPickerResult(result)
                }
            }
        }
        .sheet(
            isPresented: $store.isSlotSampleSavePickerPresented,
            onDismiss: { store.cleanupSlotSampleSaveTemp() }
        ) {
            if let fileURL = store.slotSampleSaveTempURL {
                DocumentExportPicker(fileURL: fileURL) { result in
                    store.handleSlotSampleSavePickerResult(result)
                }
            }
        }
#else
        .background {
            WindowAccessor { window in
                if hostWindow == nil, let window {
                    hostWindow = window
                }
            }
            .frame(width: 0, height: 0)
        }
        .onChange(of: store.isSlotSampleSavePickerPresented) { _, isPresented in
            guard isPresented,
                  let fileURL = store.slotSampleSaveTempURL else { return }
            presentSlotSampleSavePanel(fileURL: fileURL)
        }
        .onChange(of: store.isExportFolderPickerPresented) { _, isPresented in
            guard isPresented else { return }
            presentOpenPanel(chooseDirectories: true,
                             allowedContentTypes: nil,
                             isActive: $exportFolderPanelActive,
                             completion: store.handleExportFolderPickerResult)
        }
        .onChange(of: store.isPresetExportPickerPresented) { _, isPresented in
            guard isPresented,
                  let fileURL = store.presetExportTempURL else { return }
            presentPresetExportPanel(fileURL: fileURL)
        }
        .onChange(of: store.isImportAllFolderPickerPresented) { _, isPresented in
            guard isPresented else { return }
            presentOpenPanel(chooseDirectories: true,
                             allowedContentTypes: nil,
                             isActive: $importAllFolderPanelActive,
                             completion: store.handleImportAllFolderPickerResult)
        }
        .onChange(of: store.isImportOnePresetPickerPresented) { _, isPresented in
            guard isPresented else { return }
            presentOpenPanel(chooseDirectories: false,
                             allowedContentTypes: [drumsPresetType],
                             isActive: $importOnePresetPanelActive,
                             completion: store.handleImportOnePresetPickerResult)
        }
        .onChange(of: store.isThemeFilePickerPresented) { _, isPresented in
            guard isPresented else { return }
            presentOpenPanel(chooseDirectories: false,
                             allowedContentTypes: [.json],
                             isActive: $themeFilePanelActive,
                             completion: store.handleThemeFilePickerResult)
        }
#endif
#if canImport(UIKit)
        .sheet(isPresented: $store.isImportAllFolderPickerPresented) {
            DocumentPicker(contentTypes: [.folder]) { result in
                store.handleImportAllFolderPickerResult(result)
            }
        }
        .sheet(isPresented: $store.isImportOnePresetPickerPresented) {
            DocumentPicker(contentTypes: [drumsPresetType]) { result in
                store.handleImportOnePresetPickerResult(result)
            }
        }
        .sheet(isPresented: $store.isThemeFilePickerPresented) {
            DocumentPicker(contentTypes: [.json]) { result in
                store.handleThemeFilePickerResult(result)
            }
        }
#endif
        .simultaneousGesture(
            DragGesture(minimumDistance: 0)
                .onChanged { value in
                    if copyCancelPointerHandled { return }
                    copyCancelPointerHandled = true
                    guard store.isCopyArmed else { return }
                    let point = value.startLocation
                    guard !isCopyActionExempt(point) else { return }
                    store.cancelCopyMode()
                }
                .onEnded { _ in
                    copyCancelPointerHandled = false
                }
        )
    }

    /// `.oxd` (no declared UTI: the extension's dynamic type).
    private var drumsPresetType: UTType {
        UTType(filenameExtension: DrumsStore.presetFileExtension) ?? .data
    }

    private func isCopyActionExempt(_ point: CGPoint) -> Bool {
        if contains(point, in: OxoL.Sample.copyButton) { return true }
        for index in 0..<SamplePreset.slotCount where contains(point, in: OxoL.Slots.selectPad(index)) {
            return true
        }
        return false
    }

    private func contains(_ point: CGPoint, in rect: OxoRect) -> Bool {
        point.x >= rect.x && point.x <= rect.maxX && point.y >= rect.y && point.y <= rect.maxY
    }

#if !canImport(UIKit)
    private func presentOpenPanel(
        chooseDirectories: Bool,
        allowedContentTypes: [UTType]?,
        isActive: Binding<Bool>,
        completion: @escaping (Result<[URL], Error>) -> Void
    ) {
        guard !isActive.wrappedValue else { return }
        isActive.wrappedValue = true

        let panel = NSOpenPanel()
        panel.allowsMultipleSelection = false
        panel.canChooseDirectories = chooseDirectories
        panel.canChooseFiles = !chooseDirectories
        if let allowedContentTypes, !chooseDirectories {
            panel.allowedContentTypes = allowedContentTypes
        }
        let done: (NSApplication.ModalResponse) -> Void = { response in
            defer { isActive.wrappedValue = false }
            if response == .OK, !panel.urls.isEmpty {
                completion(.success(panel.urls))
            } else {
                completion(.failure(NSError(domain: NSCocoaErrorDomain, code: NSUserCancelledError)))
            }
        }

        if let hostWindow {
            panel.beginSheetModal(for: hostWindow, completionHandler: done)
        } else if let activeWindow = NSApp.keyWindow ?? NSApp.mainWindow {
            panel.beginSheetModal(for: activeWindow, completionHandler: done)
        } else {
            panel.begin(completionHandler: done)
        }
    }

    private func presentPresetExportPanel(fileURL: URL) {
        guard !presetExportPanelActive else { return }
        presetExportPanelActive = true

        let panel = NSSavePanel()
        panel.nameFieldStringValue = fileURL.lastPathComponent
        let done: (NSApplication.ModalResponse) -> Void = { response in
            defer { presetExportPanelActive = false }
            if response == .OK, let target = panel.url {
                do {
                    // The preset's "<name>.samples" goes beside it.
                    for item in [fileURL] + store.presetExportSampleFolderURLs {
                        let destination = item == fileURL ? target
                            : target.deletingLastPathComponent().appendingPathComponent(item.lastPathComponent)
                        if FileManager.default.fileExists(atPath: destination.path) {
                            try FileManager.default.removeItem(at: destination)
                        }
                        try FileManager.default.copyItem(at: item, to: destination)
                    }
                    store.handlePresetExportPickerResult(.success([target]))
                } catch {
                    store.handlePresetExportPickerResult(.failure(error))
                }
            } else {
                let cancelled = NSError(domain: NSCocoaErrorDomain, code: NSUserCancelledError)
                store.handlePresetExportPickerResult(.failure(cancelled))
            }
        }

        if let hostWindow {
            panel.beginSheetModal(for: hostWindow, completionHandler: done)
        } else if let activeWindow = NSApp.keyWindow ?? NSApp.mainWindow {
            panel.beginSheetModal(for: activeWindow, completionHandler: done)
        } else {
            panel.begin(completionHandler: done)
        }
    }

    private func presentSlotSampleSavePanel(fileURL: URL) {
        guard !slotSampleSavePanelActive else { return }
        slotSampleSavePanelActive = true

        let panel = NSSavePanel()
        panel.nameFieldStringValue = fileURL.lastPathComponent

        let completion: (NSApplication.ModalResponse) -> Void = { response in
            defer {
                slotSampleSavePanelActive = false
            }
            if response == .OK, let target = panel.url {
                do {
                    if FileManager.default.fileExists(atPath: target.path) {
                        try FileManager.default.removeItem(at: target)
                    }
                    try FileManager.default.copyItem(at: fileURL, to: target)
                    store.handleSlotSampleSavePickerResult(.success([target]))
                } catch {
                    store.handleSlotSampleSavePickerResult(.failure(error))
                }
            } else {
                let cancelled = NSError(domain: NSCocoaErrorDomain, code: NSUserCancelledError)
                store.handleSlotSampleSavePickerResult(.failure(cancelled))
            }
        }

        if let hostWindow {
            panel.beginSheetModal(for: hostWindow, completionHandler: completion)
        } else if let activeWindow = NSApp.keyWindow ?? NSApp.mainWindow {
            panel.beginSheetModal(for: activeWindow, completionHandler: completion)
        } else {
            panel.begin(completionHandler: completion)
        }
    }
#endif

    private var chrome: some View {
        // The plate is painted with `panel_bg` AS IS: its alpha is the
        // theme's only opacity control (a background image shows through
        // exactly as much as the author decided; no hidden factor).
        let theme = store.knobTheme
        return ZStack(alignment: .topLeading) {
            RoundedRectangle(cornerRadius: OxoL.panelCornerRadius)
                .fill(theme.color(.panelBg))
                .overlay(
                    RoundedRectangle(cornerRadius: OxoL.panelCornerRadius)
                        .strokeBorder(theme.color(.panelBorder), lineWidth: 1))
                .oxoPlace(OxoL.panel)
            ForEach(Array(OxoL.mainDividers.enumerated()), id: \.offset) { _, rect in
                Rectangle().fill(OxoTheme.border).oxoPlace(rect)
            }
        }
    }
}

// MARK: - Free-tier unlock overlay

/// Free version: a translucent rectangle covers the locked zone, swallows
/// every tap underneath and shows the unlock/restore prompt when tapped.
/// Simple's own use (`showsUnlockOverlay`) covers LFO / FILTER / ENV; Oxo
/// Drums (iPad) places it over its WHOLE sampler panel (`DrumsPadColumn`),
/// hence the `rect` parameter.
struct UnlockOverlay: View {
    @Bindable var store: SampleStore
    var rect: OxoRect = OxoL.unlockOverlay

    var body: some View {
        // Wash + outline in the panel's contrast colour (black on light
        // themes, white on dark ones) plus a neutral grey tint so the lock
        // reads on any theme (the white one included) while the knobs
        // underneath stay visible; the label sits on a chip-styled pill so
        // it is legible whatever is behind it.
        let theme = store.knobTheme
        let contrast = theme.contrastColor(.panelBg)
        Button(action: { store.requestUnlockRestorePrompt() }) {
            ZStack {
                RoundedRectangle(cornerRadius: 4)
                    .fill(contrast.opacity(0.26))
                    .overlay(
                        RoundedRectangle(cornerRadius: 4)
                            .fill(Color(white: 0.5).opacity(0.14)))
                    .overlay(
                        RoundedRectangle(cornerRadius: 4)
                            .strokeBorder(contrast.opacity(0.45), lineWidth: 1))
                Text("UNLOCK")
                    .font(.system(size: 14, weight: .semibold))
                    .kerning(2)
                    .foregroundStyle(theme.color(.chipText))
                    .padding(.horizontal, 14)
                    .padding(.vertical, 6)
                    .background(
                        RoundedRectangle(cornerRadius: 4)
                            .fill(theme.opaqueColor(.chipBg))
                            .overlay(
                                RoundedRectangle(cornerRadius: 4)
                                    .strokeBorder(theme.color(.chipBorder), lineWidth: 1)))
            }
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .oxoPlace(rect)
    }
}

// MARK: - MIDI learn overlay

/// Full-panel overlay shown while MIDI-learn mode is on. It swallows every
/// interaction with the panel (the top bar stays live so the hamburger menu
/// can stop learn mode) and draws one hotspot per learnable element:
/// - unlearned: dimmed `learn_color` border
/// - selected: bright border (waiting for a CC)
/// - learned: `learn_color` fill + CC number badge
/// A press selects, a double click unlearns (`MidiLearnHotspot`). The
/// mapping is plugin-global, so the hotspots are slot-independent (the
/// slot's MIDI channel does the routing).
private struct MidiLearnOverlay: View {
    @Bindable var store: SampleStore

    private static let elementRects: [(MIDILearnElement, OxoRect)] = [
        (.octave, OxoL.Controls.octaveKnob),
        (.coarse, OxoL.Controls.coarseKnob),
        (.fine, OxoL.Controls.fineKnob),
        (.lfoRate, OxoL.Controls.speedKnob),
        (.lfoDepth, OxoL.Controls.depthKnob),
        (.sampleStartPm, OxoL.Wave.startKnob),
        (.sampleEndPm, OxoL.Wave.endKnob),
        (.sampleLoopPm, OxoL.Wave.loopKnob),
        // Wave POSITION: learnable even with single cycle OFF (the CC is
        // simply inert until a cycle length is set).
        (.wavePosition, OxoL.Wave.wavePositionTrack),
        (.trimStart, OxoL.Wave.trimStartLearn),
        (.trimEnd, OxoL.Wave.trimEndLearn),
        (.filterHpf, OxoL.Controls.hpfKnob),
        (.filterGain, OxoL.Controls.gainKnob),
        (.filterLpf, OxoL.Controls.lpfKnob),
        (.filterLpfReso, OxoL.Controls.resoKnob),
        (.filterEnv, OxoL.Controls.envKnob),
        (.filterKeyToLpf, OxoL.Controls.lpfKeyKnob),
        (.filterBypass, OxoL.Controls.filterBypassToggle),
        (.record, OxoL.Rec.recordButton),
        (.envAttack, OxoL.Controls.attackKnob),
        (.envDecay, OxoL.Controls.decayKnob),
        (.envSustain, OxoL.Controls.sustainKnob),
        (.envRelease, OxoL.Controls.releaseKnob),
        (.env2Attack, OxoL.Controls.env2AttackKnob),
        (.env2Decay, OxoL.Controls.env2DecayKnob),
        (.env2Sustain, OxoL.Controls.env2SustainKnob),
        (.env2Release, OxoL.Controls.env2ReleaseKnob),
        (.outputSpread, OxoL.Controls.spreadKnob),
        (.outputPan, OxoL.Controls.panKnob),
        (.sampleDelay, OxoL.Controls.sampleDelayKnob),
        (.outputLevel, OxoL.Controls.levelKnob),
    ]

    var body: some View {
        ZStack(alignment: .topLeading) {
            Color.black.opacity(0.001)
                .contentShape(Rectangle())
                .onTapGesture {}
                .oxoPlace(OxoL.panel)
            ForEach(Self.elementRects, id: \.0) { element, rect in
                hotspot(element: element, rect: rect)
            }
        }
    }

    private func hotspot(element: MIDILearnElement, rect: OxoRect) -> some View {
        MidiLearnHotspot(store: store, element: element)
            .oxoPlace(rect.insetBy(dx: -3, dy: -3))
    }
}

/// One learn hotspot, sized by whatever places it: dimmed border = unlearned,
/// bright 2pt border = armed and waiting for a CC, learn-colour fill + CC badge
/// = learned. A press selects AT ONCE, a double click unlearns and the
/// element stays selected (the Windows overlay's rule). Not
/// `.onTapGesture(count: 2)` + `.onTapGesture`: SwiftUI then holds every
/// single tap for the double-click interval (0.5 s by default) first.
/// Shared by the sampler panel's rect-table overlay above and the steps
/// half's scene row (Sample's scene row),
/// whose buttons are laid out by an HStack and so carry theirs individually.
struct MidiLearnHotspot: View {
    @Bindable var store: SampleStore
    let element: MIDILearnElement
    /// This hotspot's last selecting press.
    @State private var lastPress: Date?
    @State private var pressing = false

    private static var doubleClickInterval: TimeInterval {
        #if canImport(UIKit)
        return 0.35
        #else
        return NSEvent.doubleClickInterval
        #endif
    }

    var body: some View {
        let cc = store.midiMappings.cc(for: element)
        let learned = cc != 0
        let selected = store.midiLearnSelection == element
        return ZStack {
            RoundedRectangle(cornerRadius: 4)
                .fill(learned ? OxoTheme.midiLearn.opacity(0.4) : Color.clear)
            RoundedRectangle(cornerRadius: 4)
                .strokeBorder(
                    OxoTheme.midiLearn.opacity(selected ? 1 : 0.5),
                    lineWidth: selected ? 2 : 1)
            if learned {
                Text("\(cc)")
                    .font(.system(size: 9, weight: .bold))
                    .foregroundStyle(.white)
                    .padding(.horizontal, 3)
                    .padding(.vertical, 1)
                    .background(
                        RoundedRectangle(cornerRadius: 2.4)
                            .fill(OxoTheme.midiLearn)
                            .overlay(
                                RoundedRectangle(cornerRadius: 2.4)
                                    .strokeBorder(.white.opacity(0.75), lineWidth: 1)))
            }
        }
        .contentShape(Rectangle())
        .gesture(DragGesture(minimumDistance: 0)
            .onChanged { _ in
                guard !pressing else { return }
                pressing = true
                press()
            }
            .onEnded { _ in pressing = false })
    }

    private func press() {
        let now = Date()
        store.midiLearnSelect(element)
        if let last = lastPress, now.timeIntervalSince(last) < Self.doubleClickInterval {
            lastPress = nil
            store.midiLearnUnlearn(element)
        } else {
            lastPress = now
        }
    }
}

// MARK: - Standard dialog host (alert / confirm / prompt)

private struct StandardDialogHeightPreferenceKey: PreferenceKey {
    static var defaultValue: CGFloat = 0

    static func reduce(value: inout CGFloat, nextValue: () -> CGFloat) {
        value = max(value, nextValue())
    }
}

private struct DialogHost: View {
    @Bindable var store: SampleStore
    /// The request as a value, not `store.dialog` (see DeferredDismissal).
    let request: DialogRequest
    @StateObject private var keyboard = OxoKeyboardObserver()
    @State private var standardDialogHeight: CGFloat = 220

    var body: some View {
        GeometryReader { proxy in
            let offsetY = OxoDialogVerticalPlacement.centerOffset(
                availableHeight: proxy.size.height,
                dialogHeight: standardDialogHeight,
                keyboardHeight: keyboard.height)
            ZStack {
                Color.black.opacity(0.55)
                    .ignoresSafeArea()
                    .onTapGesture { store.dialog = nil }
                StandardDialog(store: store, request: request)
                    .id(request.id)
                    .background(
                        GeometryReader { dialogGeo in
                            Color.clear.preference(
                                key: StandardDialogHeightPreferenceKey.self,
                                value: dialogGeo.size.height)
                        }
                    )
                    .onPreferenceChange(StandardDialogHeightPreferenceKey.self) { height in
                        guard height > 0 else { return }
                        standardDialogHeight = height
                    }
                    .offset(y: offsetY)
            }
        }
        .transition(.opacity)
        .animation(.easeOut(duration: 0.2), value: keyboard.height)
    }
}

private struct StandardDialog: View {
    @Environment(\.oxoTheme) private var theme
    @Bindable var store: SampleStore
    let request: DialogRequest
    @State private var text: String = ""
    @FocusState private var fieldFocused: Bool

    private var dialogAccent: Color {
        if request.prefersGlobalAccent { return theme.dialogAccent }
        if let colorHex = request.accentColorHexOverride {
            return Color(hex: UInt32(truncatingIfNeeded: colorHex))
        }
        return theme.dialogAccent
    }

    private var canConfirm: Bool {
        if request.kind != .prompt { return true }
        if !request.promptRequiresNonEmptyInput { return true }
        return !text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
    }

    var body: some View {
        ModalPanel(width: 360) {
            ModalHeader(title: request.title, onClose: { store.dialog = nil })

            if let message = request.message {
                Text(message)
                    .font(.system(size: 13))
                    .foregroundStyle(theme.dialogMutedText)
                    .fixedSize(horizontal: false, vertical: true)
            }

            if request.kind != .prompt { checkboxRow }

            if request.kind == .prompt {
                ZStack(alignment: .trailing) {
                    TextField(request.placeholder, text: $text)
                        .textFieldStyle(.plain)
                        .focused($fieldFocused)
                        .submitLabel(.done)
                        .onSubmit(confirm)
                        .font(.system(size: 14))
                        .foregroundStyle(theme.dialogText)
                        .padding(.leading, 10)
                        .padding(.trailing, text.isEmpty ? 10 : 30)
                        .frame(height: 32)
                        .background(theme.dialogFieldBg)
                        .overlay(RoundedRectangle(cornerRadius: 4).stroke(theme.dialogBorder, lineWidth: 1))
                        .clipShape(RoundedRectangle(cornerRadius: 4))

                    if !text.isEmpty {
                        Button {
                            text = ""
                            fieldFocused = true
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
                // A prompt's box sits under its field ("Rename pad too").
                checkboxRow
            }

            HStack(spacing: 16) {
                Spacer()
                if request.kind != .alert {
                    ModalActionButtonLabeled(title: request.cancelLabel,
                                             accent: dialogAccent,
                                             pressHighlight: true) {
                        store.dialog = nil
                    }
                }
                ModalActionButtonLabeled(title: request.confirmLabel,
                                         accent: dialogAccent,
                                         accentFill: true,
                                         enabled: canConfirm,
                                         action: confirm)
            }
            .padding(.top, 4)
        }
        .onAppear {
            text = request.initialText
            if request.kind == .prompt {
                DispatchQueue.main.async { fieldFocused = true }
            }
        }
    }

    @ViewBuilder private var checkboxRow: some View {
        if let checkboxLabel = request.checkbox?.label {
            // The SAVE dialog's "Consolidate samples" box, at message size.
            let checked = store.dialogCheckboxChecked
            Button(action: { store.dialogCheckboxChecked.toggle() }) {
                HStack(spacing: 6) {
                    Image(systemName: checked ? "checkmark.square.fill" : "square")
                        .font(.system(size: 13, weight: .semibold))
                        .foregroundStyle(checked ? dialogAccent : theme.dialogMutedText)
                    Text(checkboxLabel)
                        .font(.system(size: 13))
                        .foregroundStyle(theme.dialogMutedText)
                }
                .contentShape(Rectangle())
            }
            .buttonStyle(OxoInstantButtonStyle())
        }
    }

    private func confirm() {
        if !canConfirm { return }
        let value = request.kind == .prompt ? text.trimmingCharacters(in: .whitespacesAndNewlines) : ""
        let request = request
        let checked = store.dialogCheckboxChecked
        store.dialog = nil
        request.fireConfirm(text: value, checked: checked)
    }
}

/// The save-preset name prompt, copied 1:1 from oxo_steps
/// `HostedFullscreenPrompt` (big black overlay, white input, Cancel/Save).
private struct FullscreenPrompt: View {
    @Bindable var store: SampleStore
    let request: DialogRequest
    @State private var text: String = ""
    @FocusState private var fieldFocused: Bool

    private var canConfirm: Bool {
        if request.kind != .prompt { return true }
        if !request.promptRequiresNonEmptyInput { return true }
        return !text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
    }

    var body: some View {
        ZStack {
            Color.black.opacity(0.78)
                .ignoresSafeArea()

            VStack(spacing: 18) {
                Text(request.title)
                    .font(.system(size: 28, weight: .semibold))
                    .foregroundStyle(OxoTheme.topBarText)

                if let message = request.message {
                    Text(message)
                        .font(.system(size: 14))
                        .foregroundStyle(OxoTheme.topBarMuted)
                }

                TextField(request.placeholder, text: $text)
                    .textFieldStyle(.plain)
                    .focused($fieldFocused)
                    .submitLabel(.done)
                    .onSubmit(confirm)
                    .font(.system(size: 20, weight: .medium))
                    .foregroundColor(.black)
                    .padding(.horizontal, 14)
                    .frame(height: 50)
                    .frame(maxWidth: 560)
                    .background(Color.white)
                    .clipShape(RoundedRectangle(cornerRadius: 6))

                HStack(spacing: 16) {
                    if request.kind != .alert {
                        ModalActionButtonLabeled(title: request.cancelLabel,
                                                 accent: OxoTheme.topBarAccent,
                                                 pressHighlight: true) {
                            store.dialog = nil
                        }
                    }
                    ModalActionButtonLabeled(title: request.confirmLabel,
                                             accent: OxoTheme.topBarAccent,
                                             accentFill: true,
                                             enabled: canConfirm,
                                             action: confirm)
                }
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
            .padding(.top, 28)
            .padding(.horizontal, 22)
        }
        .onAppear {
            text = request.initialText
            DispatchQueue.main.async { fieldFocused = true }
        }
    }

    private func confirm() {
        if !canConfirm { return }
        let value = text
        let onConfirm = request.onConfirm
        store.dialog = nil
        onConfirm(value)
    }
}

// MARK: - About dialog (oxo_steps AboutModal)

private struct AboutHost: View {
    @Bindable var store: SampleStore

    var body: some View {
        ZStack {
            Color.black.opacity(0.55)
                .onTapGesture { store.isAboutPresented = false }
            AboutDialog(store: store)
        }
        .transition(.opacity)
    }
}

private struct AboutDialog: View {
    @Environment(\.oxoTheme) private var theme
    @Bindable var store: SampleStore

    private var versionBuildLabel: String {
        "version \(OxoAppVersion.label)"
    }

    var body: some View {
        ModalPanel(width: 380) {
            ModalHeader(title: "About", onClose: { store.isAboutPresented = false })

            VStack(spacing: 16) {
                Text("oxo")
                    .font(.system(size: 31, weight: .bold))
                    .tracking(11)
                    .foregroundStyle(theme.dialogText)

                VStack(spacing: 4) {
                    Text("Website")
                        .font(.system(size: 11, weight: .semibold))
                        .foregroundStyle(theme.dialogMutedText)
                    Link("oxo-music.com",
                         destination: URL(string: "https://oxo-music.com")!)
                        .font(.system(size: 13, weight: .semibold))
                }

                VStack(spacing: 4) {
                    Text("Manual")
                        .font(.system(size: 11, weight: .semibold))
                        .foregroundStyle(theme.dialogMutedText)
                    Link("oxo-music.com/products/oxo_drums/",
                         destination: URL(string: "https://oxo-music.com/products/oxo_drums/")!)
                        .font(.system(size: 13, weight: .semibold))
                }

                VStack(spacing: 4) {
                    Text("Support")
                        .font(.system(size: 11, weight: .semibold))
                        .foregroundStyle(theme.dialogMutedText)
                    Text("contact@oxo-music.com")
                        .font(.system(size: 13, weight: .semibold))
                        .foregroundStyle(theme.dialogText)
                }
            }
            .frame(maxWidth: .infinity)
            // Pull the wordmark up against the header: the panel's row spacing
            // plus the 31pt font's own top bearing read as a hole there.
            .padding(.top, -8)

            // The only way back to the first-run tips once they have been
            // dismissed for good: deliberately quiet, it must not compete with
            // the three links above.
            Button(action: { store.presentTips() }) {
                Text("Show the tips panel")
                    .font(.system(size: 10, weight: .medium))
                    .foregroundStyle(theme.dialogMutedText)
                    .underline()
                    .padding(.vertical, 3)
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain)

            HStack {
                Text(versionBuildLabel)
                    .font(.system(size: 10, weight: .medium))
                    .foregroundStyle(theme.dialogMutedText)
                    .opacity(0.8)
                Spacer(minLength: 0)
#if !OXO_VST3
                // iPad: the IAP tier (the desktop plug-ins are always Full).
                Text(store.isProUnlocked ? "Full version unlocked" : "Free version (pad 1 of track 1 editable)")
                    .font(.system(size: 10, weight: .medium))
                    .foregroundStyle(store.isProUnlocked ? .green : .red)
                    .multilineTextAlignment(.trailing)
                    .opacity(0.8)
#endif
            }
        }
    }
}

// MARK: - First-run tips dialog

/// Shown over everything on the first UI open (see `SampleStore` "First-run
/// tips"). No close cross and no tap-to-dismiss backdrop: the two buttons are
/// the only way out, so the choice between "for now" and "for good" is explicit.
private struct TipsHost: View {
    @Bindable var store: SampleStore

    var body: some View {
        GeometryReader { proxy in
            // Keep the original 900pt design width on roomy hosts, but clamp to
            // the visible viewport so the tips text always has a real wrap width.
            let panelWidth = min(900, max(320, proxy.size.width - 32))
            ZStack {
                Color.black.opacity(0.72)
                // The picture takes what the texts and buttons leave.
                TipsDialog(store: store, panelWidth: panelWidth,
                           maxImageHeight: max(120, proxy.size.height - 32 - 270))
            }
        }
        .transition(.opacity)
    }
}

private struct TipsDialog: View {
    @Environment(\.oxoTheme) private var theme
    @Bindable var store: SampleStore
    let panelWidth: CGFloat
    /// Left of the buttons: where the tips live once dismissed (About's link).
    static let reopenHint = "You can reopen this dialog anytime from menu > About"
    let maxImageHeight: CGFloat

    /// OXO DRUMS: the sequencer gestures (desktop) / the tools (iPad), then
    /// a picture of them (`Shared/Resources/Tips/start_*.png`). Windows twin:
    /// `OxoDrumsEditorViewWin::ShowTipsDialog` — EDIT BOTH.
    private static let lines: [String] = {
        #if os(macOS)
        return ["SHIFT + mouse = selection",
                "SHIFT + double-click note = select all notes on row",
                "Right-click = delete note (or selection)",
                "ALT + drag note (or selection) = copy",
                "CMD + drag up/down on note (or selection) = change the current param lane (velocity, length, etc.)"]
        #else
        return ["Click on \"HIDE BROWSER\" to expand the sequencer and show the sequencer tools."]
        #endif
    }()

    /// The picture's width in the text column: desktop half (centered), the
    /// iPad's annotated screenshot full.
    #if os(macOS)
    private static let imageWidthFraction: CGFloat = 0.5
    #else
    private static let imageWidthFraction: CGFloat = 1
    #endif

    /// The texts' orange = the pictured selection's.
    static let lineColor = Color(red: 0xE2 / 255.0, green: 0xA6 / 255.0, blue: 0x5C / 255.0)

    private static let image: CGImage? = {
        #if os(macOS)
        let name = "start_desktop"
        #else
        let name = "start_ipad"
        #endif
        let url = Bundle(for: SampleStore.self).url(forResource: name, withExtension: "png")
            ?? URL(fileURLWithPath: #filePath).deletingLastPathComponent()
                .appendingPathComponent("Resources/Tips/\(name).png")
        guard let source = CGImageSourceCreateWithURL(url as CFURL, nil) else { return nil }
        return CGImageSourceCreateImageAtIndex(source, 0, nil)
    }()

    private var platformImage: Image? {
        guard let image = Self.image else { return nil }
        #if canImport(UIKit)
        return Image(uiImage: UIImage(cgImage: image))
        #else
        return Image(nsImage: NSImage(cgImage: image, size: CGSize(width: image.width, height: image.height)))
        #endif
    }

    var body: some View {
        ModalPanel(width: panelWidth) {
            ModalHeader(title: "Getting started")
            // Explicit wrap width avoids NS text-measure edge cases at some
            // host scales where the first glyphs can be clipped.
            let tipTextWidth = max(panelWidth - 36, 220)

            VStack(alignment: .leading, spacing: 12) {
                ForEach(Self.lines, id: \.self) { line in
                    Text(line)
                        .font(.system(size: 15, weight: .semibold))
                        .foregroundStyle(Self.lineColor)
                        .fixedSize(horizontal: false, vertical: true)
                        .frame(width: tipTextWidth, alignment: .leading)
                        .multilineTextAlignment(.leading)
                }
            }

            if let platformImage, let image = Self.image {
                // Exact size from the picture's ratio: a max-height frame
                // would reserve the whole cap.
                let aspect = CGFloat(image.width) / CGFloat(image.height)
                let imageWidth = min(tipTextWidth * Self.imageWidthFraction, maxImageHeight * aspect)
                platformImage
                    .resizable()
                    .interpolation(.high)
                    .frame(width: imageWidth, height: imageWidth / aspect)
                    .clipShape(RoundedRectangle(cornerRadius: 4))
                    .frame(width: tipTextWidth)
            }

            HStack(spacing: 16) {
                Spacer()
                Text(Self.reopenHint)
                    .font(.system(size: 12).italic())
                    .multilineTextAlignment(.trailing)
                    .foregroundStyle(theme.dialogMutedText)
                ModalActionButtonLabeled(title: "Don't show again",
                                         pressHighlight: true) {
                    store.dismissTips(forever: true)
                }
                ModalActionButtonLabeled(title: "OK", accentFill: true) {
                    store.dismissTips(forever: false)
                }
            }
        }
    }
}

// MARK: - Preset dropdown (load / delete list under the Presets button)

/// Presents `store.dropdown` under the Presets button over a dimmed,
/// tap-to-dismiss backdrop (oxo_steps `DropdownHost`, vertical list only).
/// Positioned absolutely in the design space (no anchor preferences needed).
private struct PresetDropdownHost: View {
    @Bindable var store: SampleStore
    /// The request and its side panel as values, not `store.dropdown` /
    /// `store.dropdownSubmenu` (see DeferredDismissal).
    let request: DropdownRequest
    let submenu: DropdownSubmenuRequest?
    // SAMPLE-ERA: the dialog layer spans the whole window and the sampler zone
    // may be centred inside it, so the topbar anchors shift by this inset and
    // the height budget comes from the actual layer, not a fixed canvas.
    @Environment(\.drumsSampleZoneLeadingInset) private var sampleZoneInset
    @Environment(\.drumsTopBarLeftShift) private var topBarLeftShift
    @Environment(\.drumsSampleZoneTopInset) private var sampleZoneTopInset
    @Environment(\.drumsCanvasToLayer) private var canvasToLayer

    private let gap: CGFloat = 6
    private let bottomMargin: CGFloat = 8

    /// A canvas rect in the layer (OXO DRUMS iPad: the zones' scales and
    /// scroll; identity on the plug-in).
    private func layerRect(_ rect: CGRect) -> CGRect { canvasToLayer.map(rect) }

    /// The anchor's field in the layer: `.frame` as given (moved unless
    /// `inLayerSpace`), `.beside` from Simple's canvas, the top-bar buttons
    /// from their `OxoL` rects.
    private func anchorRect(for request: DropdownRequest) -> CGRect {
        switch request.anchor {
        case .logo:
            return layerRect(OxoL.TopBar.logo.cgRect.offsetBy(dx: sampleZoneInset + topBarLeftShift, dy: 0))
        case .menu:
            return layerRect(OxoL.TopBar.menu.cgRect.offsetBy(dx: sampleZoneInset, dy: 0))
        case .presets:
            return layerRect(OxoL.TopBar.presets.cgRect.offsetBy(dx: sampleZoneInset, dy: 0))
        case .frame(let rect), .right(let rect):
            return request.inLayerSpace ? rect : layerRect(rect)
        case .beside(let rect):
            // OXO DRUMS: the wave strip anchors in Simple's canvas coordinates.
            return layerRect(rect.offsetBy(dx: sampleZoneInset, dy: sampleZoneTopInset))
        }
    }

    /// Where the panel goes and how tall it may be. `.frame` anchors flip
    /// ABOVE their field when the list does not fit below and there is more
    /// room above (the wave strip's single-cycle picker sits low on the
    /// canvas); the top-bar anchors always hang down.
    private func placement(for request: DropdownRequest,
                           layerHeight: CGFloat) -> (origin: CGPoint, maxHeight: CGFloat) {
        let below = origin(for: request)
        let roomBelow = layerHeight - below.y - bottomMargin
        let wanted = PresetDropdownPanel.estimatedContentHeight(for: request)
        if case .beside = request.anchor {
            // Bottom edge on the field's, pushed up/down only as far as the
            // layer forces; scrolls only if taller than the whole layer.
            let rect = anchorRect(for: request)
            let maxHeight = layerHeight - 2 * bottomMargin
            let height = min(wanted, maxHeight)
            let y = min(max(rect.maxY - height, bottomMargin), layerHeight - height - bottomMargin)
            return (CGPoint(x: below.x, y: y), maxHeight)
        }
        if case .right = request.anchor {
            // Top edge on the field's, pushed up only as far as the layer forces.
            let maxHeight = layerHeight - 2 * bottomMargin
            let height = min(wanted, maxHeight)
            return (CGPoint(x: below.x, y: max(min(below.y, layerHeight - height - bottomMargin), bottomMargin)), maxHeight)
        }
        if case .frame = request.anchor {
            let rect = anchorRect(for: request)
            let roomAbove = rect.minY - gap - bottomMargin
            if wanted > roomBelow, roomAbove > roomBelow {
                // A scrolling panel is its maxHeight plus the 3pt padding on
                // each side; a fitting one is exactly `wanted`.
                let height = min(wanted, roomAbove)
                let drawn = wanted > roomAbove ? height + 6 : height
                return (CGPoint(x: rect.minX, y: rect.minY - gap - drawn), height)
            }
        }
        return (below, max(60, roomBelow))
    }

    private func origin(for request: DropdownRequest) -> CGPoint {
        let rect = anchorRect(for: request)
        switch request.anchor {
        case .logo, .frame:
            // Reads as hanging off the logo: left edges line up.
            return CGPoint(x: rect.minX, y: rect.maxY + gap)
        case .menu, .presets:
            return CGPoint(x: rect.maxX - request.width, y: rect.maxY + gap)
        case .beside, .right:
            return CGPoint(x: rect.maxX + gap, y: rect.minY)
        }
    }

    var body: some View {
        GeometryReader { proxy in
            ZStack(alignment: .topLeading) {
                // OXO DRUMS: a light scrim (0.1) — a menu must not black out
                // the panels it acts on.
                Color.black.opacity(0.1)
                    .onTapGesture {
                        store.dropdown = nil
                        store.dropdownSubmenu = nil
                    }
#if !canImport(UIKit)
                    // A right-click closes the menu too AND reaches what is
                    // under the cursor: another pad / track tab / Browser
                    // row opens its own menu at once (RightClickCatcher).
                    .overlay {
                        RightClickCatcher(passThrough: true) {
                            store.dropdown = nil
                            store.dropdownSubmenu = nil
                        }
                    }
#endif
                let place = placement(for: request, layerHeight: proxy.size.height)
                PresetDropdownPanel(store: store,
                                    request: request,
                                    submenu: submenu,
                                    maxHeight: place.maxHeight,
                                    layerFrame: CGRect(x: -place.origin.x, y: -place.origin.y,
                                                       width: proxy.size.width, height: proxy.size.height))
                    .frame(width: request.width, alignment: .leading)
                    .offset(x: place.origin.x, y: place.origin.y)
            }
        }
        .transition(.opacity)
    }
}

/// The black option-list panel (oxo_steps `DropdownPanel`, preset rows).
private struct PresetDropdownPanel: View {
    @Environment(\.oxoTheme) private var theme
    private static let panelCoordinateSpace = "PresetDropdownPanelSpace"
    @Bindable var store: SampleStore
    let request: DropdownRequest
    let submenu: DropdownSubmenuRequest?
    var maxHeight: CGFloat
    /// The dialog layer in this panel's coordinates (the submenu stays in it).
    var layerFrame: CGRect
    private static let layerMargin: CGFloat = 8
    @State private var optionFrames: [String: CGRect] = [:]
    /// The row under the pointer (desktop menus): it wears the pressed look,
    /// and a submenu row opens its side panel on hover.
    @State private var hoveredItemID: UUID?

    // The menu has to fit under the button inside the window (`maxHeight`
    // comes from the dialog layer's real size — the 27pt row was sized for
    // the parent's 335pt budget and stays as a good finger target). Rows
    // carry an EXPLICIT height (not vertical padding) so this arithmetic
    // matches what is drawn and the panel never scrolls when it does not
    // have to.
    static let rowHeight: CGFloat = 29
    /// 1pt rule + 1pt vertical padding each side (see `option(_:)`).
    private static let separatorHeight: CGFloat = 3
    private static let rowSpacing: CGFloat = 1

    static func estimatedContentHeight(for items: [DropdownItem]) -> CGFloat {
        let itemCount = CGFloat(items.count)
        guard itemCount > 0 else { return 0 }
        let separators = CGFloat(items.filter(\.isSeparator).count)
        let rows = itemCount - separators
        return rows * rowHeight + separators * separatorHeight
            + (itemCount - 1) * rowSpacing + 6
    }

    /// Multi-column requests: the tallest column decides, footer rows add up.
    static func estimatedContentHeight(for request: DropdownRequest) -> CGFloat {
        estimatedContentHeight(for: request.items, columns: request.columns, sizes: request.columnSizes,
                               footerItems: request.footerItems)
    }

    static func estimatedContentHeight(for items: [DropdownItem], columns count: Int, sizes: [Int] = [],
                                       footerItems: [DropdownItem]) -> CGFloat {
        let columnsHeight = columns(of: items, count: count, sizes: sizes).map { estimatedContentHeight(for: $0) }.max() ?? 0
        guard !footerItems.isEmpty else { return columnsHeight }
        return columnsHeight + rowSpacing + estimatedContentHeight(for: footerItems) - 6
    }

    /// Items split top-to-bottom into `count` equal columns, or into columns
    /// of `sizes` items each when given.
    static func columns(of items: [DropdownItem], count: Int, sizes: [Int] = []) -> [[DropdownItem]] {
        if !sizes.isEmpty {
            var start = 0
            return sizes.compactMap { size in
                let end = min(start + max(size, 0), items.count)
                defer { start = end }
                return end > start ? Array(items[start..<end]) : nil
            }
        }
        let count = max(1, count)
        guard count > 1, !items.isEmpty else { return [items] }
        let perColumn = (items.count + count - 1) / count
        return stride(from: 0, to: items.count, by: perColumn).map {
            Array(items[$0..<min($0 + perColumn, items.count)])
        }
    }

    var body: some View {
        dropdownPanel(contentHeight: Self.estimatedContentHeight(for: request), maxHeight: maxHeight) {
            columnsView(Self.columns(of: request.items, count: request.columns, sizes: request.columnSizes),
                        footerItems: request.footerItems, inSubmenu: false)
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .overlay(alignment: .topLeading) {
            if let submenu,
               let sourceFrame = optionFrames[submenu.sourceItemLabel] {
                // Left of the menu (right when the layer has no room there),
                // level with its row, slid up to fit inside the layer.
                let wanted = Self.estimatedContentHeight(for: submenu.items, columns: submenu.columns,
                                                         footerItems: submenu.footerItems)
                let room = max(60, layerFrame.height - 2 * Self.layerMargin)
                let height = min(wanted, room)
                let drawn = wanted > room ? height + 6 : height
                let submenuX = -submenu.width >= layerFrame.minX + Self.layerMargin ? -submenu.width : request.width
                let submenuY = max(layerFrame.minY + Self.layerMargin,
                                   min(sourceFrame.minY, layerFrame.maxY - Self.layerMargin - drawn))
                dropdownPanel(contentHeight: wanted, maxHeight: height) {
                    columnsView(Self.columns(of: submenu.items, count: submenu.columns),
                                footerItems: submenu.footerItems, inSubmenu: true)
                }
                .frame(width: submenu.width)
                .offset(x: submenuX, y: submenuY)
            }
        }
        .coordinateSpace(name: Self.panelCoordinateSpace)
        .onPreferenceChange(DropdownItemFrameKey.self) { optionFrames = $0 }
    }

    @ViewBuilder
    private func dropdownPanel<Content: View>(contentHeight: CGFloat,
                                              maxHeight: CGFloat,
                                              @ViewBuilder content: () -> Content) -> some View {
        Group {
            if contentHeight > maxHeight {
                ScrollView(.vertical, showsIndicators: false) {
                    content()
                }
                .frame(maxHeight: maxHeight)
            } else {
                content()
            }
        }
        .padding(3)
        .background(theme.dialogBg)
        .overlay(RoundedRectangle(cornerRadius: 5).stroke(theme.dialogBorder, lineWidth: 1))
        .clipShape(RoundedRectangle(cornerRadius: 5))
        .shadow(color: .black.opacity(0.6), radius: 12, x: 0, y: 8)
    }

    private func columnsView(_ columns: [[DropdownItem]], footerItems: [DropdownItem], inSubmenu: Bool) -> some View {
        VStack(spacing: Self.rowSpacing) {
            HStack(alignment: .top, spacing: Self.rowSpacing) {
                ForEach(Array(columns.enumerated()), id: \.offset) { _, items in
                    VStack(spacing: Self.rowSpacing) {
                        ForEach(items) { option($0, inSubmenu: inSubmenu) }
                    }
                    .frame(maxWidth: .infinity, alignment: .leading)
                }
            }
            ForEach(footerItems) { option($0, inSubmenu: inSubmenu) }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
    }

    @ViewBuilder
    private func option(_ item: DropdownItem, inSubmenu: Bool) -> some View {
        if item.isSeparator {
            Rectangle()
                .fill(theme.dialogBorder)
                .frame(height: 1)
                .padding(.horizontal, 8)
                .padding(.vertical, 1)
        } else {
            optionRow(item, inSubmenu: inSubmenu)
        }
    }

    /// Desktop menus: the hovered row lights up; on the MAIN list, hovering
    /// a submenu row opens its side panel (no click), any other row closes
    /// the open one.
    private func hoverChanged(_ item: DropdownItem, inside: Bool, inSubmenu: Bool) {
        guard inside else {
            if hoveredItemID == item.id { hoveredItemID = nil }
            return
        }
        hoveredItemID = item.id
        guard !inSubmenu, item.enabled else { return }
        var transaction = Transaction()
        transaction.disablesAnimations = true
        withTransaction(transaction) {
            if !item.closesDropdownOnTap {
                if store.dropdownSubmenu?.sourceItemLabel != item.label { item.action() }
            } else if store.dropdownSubmenu != nil {
                store.dropdownSubmenu = nil
            }
        }
    }

    private func optionRow(_ item: DropdownItem, inSubmenu: Bool) -> some View {
        HStack(spacing: 8) {
            Button {
                if item.closesDropdownOnTap {
                    store.dropdown = nil
                    store.dropdownSubmenu = nil
                }
                if item.closesDropdownOnTap {
                    item.action()
                } else {
                    // Opening a submenu should feel like a mode switch, not a
                    // layout tween on the parent row.
                    var transaction = Transaction()
                    transaction.disablesAnimations = true
                    withTransaction(transaction) {
                        item.action()
                    }
                }
            } label: {
                HStack(spacing: 8) {
                    // Top-bar button size: these rows are finger targets, and
                    // a smaller label was easy to mis-tap.
                    Text(item.label)
                        .font(.system(size: 12, weight: .semibold))
                        .lineLimit(1)
                        .truncationMode(.tail)
                    // OXO DRUMS: an accent dot right after the label = "this
                    // one is doing something" (a bold weight alone was easy
                    // to miss among a column of capitals).
                    if item.emphasized {
                        Circle()
                            .fill(item.active ? theme.dialogAccentText : theme.dialogAccent)
                            .frame(width: 6, height: 6)
                    }
                    Spacer(minLength: 0)
                    if let trailingSystemImage = item.trailingSystemImage {
                        Image(systemName: trailingSystemImage)
                            .font(.system(size: 10, weight: .semibold))
                            .foregroundStyle(theme.dialogMutedText.opacity(0.85))
                    }
                }
                .padding(.horizontal, 10)
                .frame(height: Self.rowHeight)
                .frame(maxWidth: .infinity, alignment: .leading)
                .contentShape(Rectangle())
            }
            .buttonStyle(DropdownRowButtonStyle(active: item.active, emphasized: item.emphasized,
                                                hovered: item.enabled && hoveredItemID == item.id))
            .disabled(!item.enabled)
            .opacity(item.enabled ? 1 : 0.35)

            if let onDelete = item.onDelete {
                Button {
                    store.dropdown = nil
                    store.dropdownSubmenu = nil
                    onDelete()
                } label: {
                    Image(systemName: "xmark")
                        .font(.system(size: 9, weight: .bold))
                        .foregroundStyle(item.active ? theme.dialogAccentText : theme.dialogMutedText)
                        .frame(width: 16, height: 16)
                        .padding(4)
                        .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .padding(.trailing, 3)
            }
        }
        .background(item.active ? theme.dialogAccent : Color.clear)
        .clipShape(RoundedRectangle(cornerRadius: 4))
        .onHover { hoverChanged(item, inside: $0, inSubmenu: inSubmenu) }
        .background(
            GeometryReader { proxy in
                Color.clear.preference(
                    key: DropdownItemFrameKey.self,
                    value: [item.label: proxy.frame(in: .named(Self.panelCoordinateSpace))]
                )
            }
        )
    }

}

private struct DropdownItemFrameKey: PreferenceKey {
    static var defaultValue: [String: CGRect] = [:]

    static func reduce(value: inout [String: CGRect], nextValue: () -> [String: CGRect]) {
        value.merge(nextValue(), uniquingKeysWith: { _, new in new })
    }
}

/// Menu row feel: an ACTIVE row (MIDI Learn), a row under the finger and (OXO
/// DRUMS, desktop) the row under the pointer all wear the global accent (the
/// LOAD-dialog selection beige), so you can see which row you hit before
/// letting go. `animation(nil,…)` keeps it
/// hardware-like — no fade in or out, same rule as `OxoInstantButtonStyle`.
/// The label sets no colour of its own, so the style owns it in both states.
private struct DropdownRowButtonStyle: ButtonStyle {
    @Environment(\.oxoTheme) private var theme
    let active: Bool
    var emphasized = false
    var hovered = false

    func makeBody(configuration: Configuration) -> some View {
        let lit = configuration.isPressed || hovered
        let highlighted = active || lit
        return configuration.label
            .foregroundStyle(highlighted ? theme.dialogAccentText : theme.dialogText.opacity(emphasized ? 1 : 0.8))
            .background(lit ? theme.dialogAccent : Color.clear)
            .clipShape(RoundedRectangle(cornerRadius: 4))
            .animation(nil, value: configuration.isPressed)
    }
}

struct ModalPanel<Content: View>: View { // OXO DRUMS: internal, the scene dialog reuses the chrome
    @Environment(\.oxoTheme) private var theme
    var width: CGFloat
    var background: Color? = nil
    var borderColor: Color? = nil
    @ViewBuilder var content: () -> Content

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            content()
        }
        .padding(18)
        .frame(width: width)
        .background(background ?? theme.dialogBg)
        .overlay(RoundedRectangle(cornerRadius: 10).stroke(borderColor ?? theme.dialogBorder, lineWidth: 1))
        .clipShape(RoundedRectangle(cornerRadius: 10))
    }
}

struct ModalHeader: View { // OXO DRUMS: internal, the scene dialog reuses the chrome
    @Environment(\.oxoTheme) private var theme
    let title: String
    /// OXO DRUMS: a text action after the title, in the accent (chord memory's Reset).
    var inlineActionTitle: String? = nil
    var onInlineAction: (() -> Void)? = nil
    var onClose: (() -> Void)? = nil

    var body: some View {
        HStack {
            Text(title)
                .font(.system(size: 13, weight: .bold))
                .foregroundStyle(theme.dialogText)
            if let inlineActionTitle, let onInlineAction {
                Button(action: onInlineAction) {
                    Text(inlineActionTitle)
                        .font(.system(size: 11, weight: .semibold))
                        .foregroundStyle(theme.dialogAccent)
                        .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .padding(.leading, 6)
            }
            Spacer()
            if let onClose {
                ModalCloseButton(action: onClose)
            }
        }
    }
}

private struct ModalCloseButton: View {
    @Environment(\.oxoTheme) private var theme
    let action: () -> Void
    @GestureState private var pressing = false

    var body: some View {
        Button(action: action) {
            HStack(spacing: 6) {
                Image(systemName: "xmark")
                    .font(.system(size: 12, weight: .bold))
                Text("close")
                    .font(.system(size: 13, weight: .semibold))
            }
            .foregroundStyle(pressing ? theme.dialogAccentText : theme.dialogButtonText)
            .padding(.horizontal, 12)
            .frame(height: 30)
            .background(pressing ? theme.dialogAccent : theme.dialogButtonBg)
            .overlay(RoundedRectangle(cornerRadius: 4).stroke(theme.dialogBorder, lineWidth: 1))
            .clipShape(RoundedRectangle(cornerRadius: 4))
        }
        .buttonStyle(.plain)
        .simultaneousGesture(
            DragGesture(minimumDistance: 0)
                .updating($pressing) { _, state, _ in state = true }
        )
    }
}

struct ModalActionButtonLabeled: View { // OXO DRUMS: internal, the scene dialog reuses the chrome
    @Environment(\.oxoTheme) private var theme
    let title: String
    var accent: Color? = nil
    var accentFill: Bool = false
    var enabled: Bool = true
    var pressHighlight: Bool = false
    /// Fixed width (column-aligned button groups); nil = hug the title.
    var width: CGFloat? = nil
    let action: () -> Void
    @GestureState private var pressing = false

    var body: some View {
        let highlighted = enabled && (accentFill || (pressHighlight && pressing))
        Button(action: {
            guard enabled else { return }
            action()
        }) {
            Text(title)
                .font(.system(size: 12, weight: .bold))
                .lineLimit(1)
                .foregroundStyle((highlighted ? theme.dialogAccentText : theme.dialogButtonText).opacity(enabled ? 1 : 0.5))
                .padding(.horizontal, 16)
                .frame(width: width, height: 30)
                .background(highlighted ? (accent ?? theme.dialogAccent).opacity(enabled ? 1 : 0.4) : theme.dialogButtonBg.opacity(enabled ? 1 : 0.6))
                .overlay(RoundedRectangle(cornerRadius: 4).stroke(theme.dialogBorder, lineWidth: 1))
                .clipShape(RoundedRectangle(cornerRadius: 4))
        }
        .buttonStyle(.plain)
        .allowsHitTesting(enabled)
        .modifier(OxoVst3DefaultActionModifier(enabled: accentFill && enabled))
        .simultaneousGesture(
            DragGesture(minimumDistance: 0)
                .updating($pressing) { _, state, _ in state = true }
        )
    }
}

private struct OxoVst3DefaultActionModifier: ViewModifier {
    let enabled: Bool

    @ViewBuilder
    func body(content: Content) -> some View {
#if OXO_VST3
        if enabled {
            content.keyboardShortcut(.defaultAction)
        } else {
            content
        }
#else
        content
#endif
    }
}

// MARK: - Top bar

struct OxoTopBar: View {
    @Bindable var store: SampleStore
    /// OXO DRUMS: the bar is placed at the Simple panel's x offset so the
    /// right-hand chips (and their dropdown anchors, which ride
    /// `drumsSampleZoneLeadingInset`) land at the canvas' right edge; the LEFT
    /// group (logo, play, preset name / size, readout) is shifted back by this
    /// much to the canvas' left edge. The `.logo` dropdown anchor follows it
    /// through `drumsTopBarLeftShift`.
    var leftGroupShift: CGFloat = 0
    /// OXO DRUMS: the preset name rect in THIS bar's coordinates (Drums puts
    /// it over the Browser's FILES column); nil = Simple's. No size line.
    var presetNameRect: OxoRect? = nil
    /// Last readout shown, kept for `lastChangedInfo`'s fade-out.
    @State private var lastShownChangedInfo: LastChangedControlInfo?
#if !canImport(UIKit)
    @Environment(\.drumsHostedZoomScale) private var hostedZoomScale
#endif

    /// OXO DRUMS: the Presets chip's slot is closed (the Browser loads), and
    /// the EQ chip's the same way when the EQ button lives on the wave row
    /// (everything left of Save slides right).
    private var eqSlotShift: CGFloat {
        DrumsL.TopBar.presetsSlotShift + (SimpleFeatures.eqButtonOnWaveRow ? OxoL.TopBar.eq.w + 10 : 0)
    }
    /// OXO DRUMS: the VOICE TUNING chip's slot closes too.
    private var tuningSlotShift: CGFloat {
        (SimpleFeatures.showsVoiceTuningButton ? 0 : OxoL.TopBar.voiceTuning.w + 10) + eqSlotShift
    }
    /// OXO DRUMS: the Drums REC + MIDI IN CAPTURE chips sit between Presets and redo
    /// (`DrumsL.TopBar`), so redo / undo / volume / exit-learn slide LEFT by
    /// their width on top of the closed slots' shift right.
    private var recSlotShift: CGFloat {
        tuningSlotShift - DrumsL.TopBar.insertedChipsWidth
    }
    /// OXO DRUMS: the "Exit MIDI Learn" chip spans undo + redo + the Drums
    /// REC chip (all three hidden in learn mode), in this bar's coordinates.
    private var exitMIDILearnRect: OxoRect {
        let x = OxoL.TopBar.undo.x + recSlotShift
        let right = DrumsL.TopBar.rec.x + DrumsL.TopBar.rec.w - DrumsL.TopBar.simpleBarX
        return OxoRect(x, OxoL.TopBar.undo.y, right - x, OxoL.TopBar.undo.h)
    }

#if !canImport(UIKit)
    /// Window zoom presets (click on the logo, macOS VST3/AUv2): percent
    /// of the Drums canvas width (1360), 25% steps from 50% (680pt, the
    /// editor's floor) to 150%, plus 115% (a laptop-friendly in-between).
    private static let hostedZoomStepsPercent = [50, 75, 100, 115, 125, 150]

    /// The step the active row sits on: nearest to the live window scale (the
    /// window is freely resizable, so the current scale rarely IS a step).
    private var nearestHostedZoomPercent: Int {
        Self.hostedZoomStepsPercent.min {
            abs(CGFloat($0) / 100 - hostedZoomScale) < abs(CGFloat($1) / 100 - hostedZoomScale)
        } ?? 100
    }

    /// The zoom steps as dropdown rows (the logo menu's left column and the
    /// hamburger's "UI size" submenu); empty when the host gives no resize.
    private func hostedZoomItems() -> [DropdownItem] {
        guard let requestZoom = store.hostedRequestEditorZoom else { return [] }
        let current = nearestHostedZoomPercent
        return Self.hostedZoomStepsPercent.map { percent in
            DropdownItem(label: "\(percent)%", active: percent == current) {
                // OXO DRUMS: percent of the Drums canvas width (the Simple
                // panel is at 100 % inside it).
                requestZoom(Double(OxoTheme.canvasSize.width * CGFloat(percent) / 100))
            }
        }
    }

    /// Opens the zoom list in the app's own dropdown (the one the Presets and
    /// hamburger buttons use), so it looks and behaves the same in every host.
    /// Two columns like the single-cycle picker: zoom steps left, the theme
    /// library (factory + user folder, same list as Settings) right. The
    /// dropdown splits its items evenly, so the shorter column is padded
    /// with blank inert rows.
    private func openHostedZoomDropdown() {
        var zooms = hostedZoomItems()
        guard !zooms.isEmpty else { return }
        var themes = themeItems()
        let rows = max(zooms.count, themes.count)
        let blank = { DropdownItem(label: "", action: {}, enabled: false) }
        zooms += (zooms.count..<rows).map { _ in blank() }
        themes += (themes.count..<rows).map { _ in blank() }
        store.dropdownSubmenu = nil
        store.dropdown = DropdownRequest(items: zooms + themes, width: 260, anchor: .logo, columns: 2)
    }
#else
    /// iPAD: the logo menu = the theme library alone (the host owns the
    /// window size, no zoom steps).
    private func openThemeDropdown() {
        store.dropdownSubmenu = nil
        store.dropdown = DropdownRequest(items: themeItems(), width: 180, anchor: .logo)
    }
#endif

    /// The theme library (factory + user folder, same list as Settings) as
    /// dropdown rows, the current one lit.
    private func themeItems() -> [DropdownItem] {
        let activeThemeName = store.knobThemePresetName
        return OxoThemeLibrary.presets.map { theme in
            let name = theme.name ?? "untitled"
            return DropdownItem(label: name, active: activeThemeName == name) {
                store.applyKnobThemePreset(theme)
            }
        }
    }

    var body: some View {
        ZStack(alignment: .topLeading) {
            OxoLogoMark(color: store.knobTheme.color(.topbarLogo))
                .frame(width: OxoL.TopBar.logoMark.w, height: OxoL.TopBar.logoMark.h)
                .offset(x: OxoL.TopBar.logoMark.x - OxoL.TopBar.logo.x,
                        y: OxoL.TopBar.logoMark.midY - OxoL.TopBar.logo.midY)
                .oxoPlace(OxoL.TopBar.logo, .leading)
                .offset(x: leftGroupShift)

#if !canImport(UIKit)
            // Zoom / theme dropdown, on a plain click: the host owns the
            // resize (holder computes the exact content-fit height for the
            // width). Also the ONLY size control in Logic Pro, which gives
            // AUv2 windows no chrome. The hit zone is the whole `logo` rect
            // (95 x 40), not just the drawn wordmark. Press + release inside
            // the rect, not `onTapGesture`: a tap is cancelled by the
            // slightest mouse travel, which made clicks drop in hosts.
            Color.clear
                .frame(width: OxoL.TopBar.logo.w, height: OxoL.TopBar.logo.h)
                .contentShape(Rectangle())
                .gesture(
                    DragGesture(minimumDistance: 0)
                        .onEnded { value in
                            let rect = CGRect(x: 0, y: 0, width: OxoL.TopBar.logo.w, height: OxoL.TopBar.logo.h)
                            if rect.contains(value.location) { openHostedZoomDropdown() }
                        }
                )
                .oxoPlace(OxoL.TopBar.logo)
                .offset(x: leftGroupShift)
#else
            // iPAD: a tap on the logo = the theme menu (under the play
            // button's wider touch zone when that button is shown).
            Color.clear
                .frame(width: OxoL.TopBar.logo.w, height: OxoL.TopBar.logo.h)
                .contentShape(Rectangle())
                .onTapGesture { openThemeDropdown() }
                .oxoPlace(OxoL.TopBar.logo)
                .offset(x: leftGroupShift)
#endif

            if SimpleFeatures.showsTopBarPlayButton {
#if canImport(UIKit)
                // AUv3: the logo is inert (no zoom dropdown), so the whole logo +
                // play span is the button. The triangle stays at `play`, which
                // shares the zone's trailing edge.
                TopBarPlayButton(store: store)
                    .oxoPlace(OxoL.TopBar.playTouch)
                    .offset(x: leftGroupShift)
#else
                TopBarPlayButton(store: store)
                    .oxoPlace(OxoL.TopBar.play)
                    .offset(x: leftGroupShift)
#endif
            }

            // MIDI IN Capture: redirect ALL host MIDI-IN notes to the selected
            // slot's channel (host MIDI only; sequencer/preview are untouched).
            lastChangedInfo
                .oxoPlace(OxoL.TopBar.lastChangedInfo, .leading)
                .offset(x: leftGroupShift)

            presetNameLabel
                .oxoPlace(presetNameRect ?? OxoL.TopBar.presetName, .leading)
                .offset(x: presetNameRect == nil ? leftGroupShift : 0)

            TopBarVolumeKnob(value: store.preset.masterOutputDb,
                             centerDb: SamplePreset.defaultMasterOutputDb, onReadout: { db in
                store.showLastChangedControl(name: "VOLUME", value: Self.masterOutputLabel(db))
            }) { next in
                withoutAnimation {
                    store.setMasterOutputDb(next)
                    store.showLastChangedControl(name: "VOLUME", value: Self.masterOutputLabel(next))
                }
            }
            .oxoTooltip(OxoHelpTip.masterVolume, optional: true)
            .oxoPlace(OxoL.TopBar.volume)
            .offset(x: recSlotShift)

            if store.isMIDILearnActive {
                MidiLearnHotspot(store: store, element: .masterOutput)
                    .oxoPlace(OxoL.TopBar.volume)
                    .offset(x: recSlotShift)
            }

            if SimpleFeatures.showsTopBarSoloIndicator, store.anySlotSoloed {
                clearSolosButton
                    .oxoPlace(OxoL.TopBar.soloClear)
                    // Same shift as the exit chip it hides under: their right
                    // edges must stay flush in both Rec-slot states.
                    .offset(x: recSlotShift)
            }

            if store.isMIDILearnActive {
                // OXO DRUMS: the exit chip COVERS undo / redo / Rec (hidden
                // meanwhile): from undo's shifted left edge to Rec's right
                // edge (the gap before Presets).
                exitMIDILearnButton
                    .oxoPlace(exitMIDILearnRect)
            } else {
                OxoTopBarButton(action: { store.undo() }) {
                    Image(systemName: "arrow.uturn.backward")
                        .font(.system(size: 14, weight: .semibold))
                        .opacity(store.canUndo ? 1 : 0.35)
                }
                .oxoPlace(OxoL.TopBar.undo)
                .offset(x: recSlotShift)

                OxoTopBarButton(action: { store.redo() }) {
                    Image(systemName: "arrow.uturn.forward")
                        .font(.system(size: 14, weight: .semibold))
                        .opacity(store.canRedo ? 1 : 0.35)
                }
                .oxoPlace(OxoL.TopBar.redo)
                .offset(x: recSlotShift)
            }

            if SimpleFeatures.showsVoiceTuningButton {
                voiceTuningButton
                    .oxoPlace(OxoL.TopBar.voiceTuning)
                    .offset(x: eqSlotShift)
            }

            if !SimpleFeatures.eqButtonOnWaveRow {
                eqButton
                    .oxoPlace(OxoL.TopBar.eq)
                    .offset(x: DrumsL.TopBar.presetsSlotShift)
            }

            // OXO DRUMS: no "Presets" button — presets load through the
            // Browser (`OxoL.TopBar.presets` stays a layout anchor).
            OxoTopBarButton(action: { store.openPresetSaveDialog() }) {
                HStack(spacing: 6) {
                    TopBarFloppyDiskIcon()
                        .frame(width: 12, height: 12)
                    Text("Save")
                        .font(.system(size: 12, weight: .semibold))
                        .lineLimit(1)
                }
            }
            .oxoPlace(OxoL.TopBar.save)

            OxoTopBarButton(action: {
#if canImport(UIKit)
                store.openMenuDropdown()
#else
                store.openMenuDropdown(uiSizeItems: hostedZoomItems())
#endif
            }) {
                Image(systemName: "line.3.horizontal")
                    .font(.system(size: 14, weight: .semibold))
            }
            .oxoPlace(OxoL.TopBar.menu)
        }
    }

    /// Yellow chip shown only while a slot is solo'd — the SOLO button in the
    /// controls row belongs to the SELECTED slot, so a solo elsewhere is
    /// otherwise invisible. Click = un-solo every slot, which hides it again
    /// (so does clearing the solos one by one).
    private var clearSolosButton: some View {
        Button(action: { withoutAnimation { store.clearAllSolos() } }) {
            Text("S")
                .font(.system(size: 12, weight: .bold))
                .foregroundStyle(Color(hex: 0x131417))
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(OxoTheme.soloActive)
                .overlay(
                    RoundedRectangle(cornerRadius: store.knobTheme.topbarButtonRadius)
                        .strokeBorder(OxoTheme.soloActive, lineWidth: 1))
                .clipShape(RoundedRectangle(cornerRadius: store.knobTheme.topbarButtonRadius))
        }
        .buttonStyle(.plain)
    }

    /// Opens the full-canvas EQ dialog (`EqHost`); lit (the single-cycle
    /// chip's red) while the preset's EQ is ON. Option-click (desktop) =
    /// EQ ON / OFF without opening it.
    private var eqButton: some View {
        let on = store.selectedSlot.eq.on
        return OxoTopBarButton(action: {
            #if !canImport(UIKit)
            if NSEvent.modifierFlags.contains(.option) {
                let on = !store.selectedSlot.eq.on
                withoutAnimation { store.editSelectedSlot { $0.eq.on = on } }
                store.showLastChangedControl(name: "EQ", value: on ? "ON" : "OFF")
                return
            }
            #endif
            store.openEq()
        }, lit: on) {
            Text("EQ").font(.system(size: 12, weight: .semibold))
        }
    }

    /// Opens the VOICE TUNING dialog (per-voice analog trims, a per-user
    /// table); lit while the preset hears it (ANALOG > 0 and a non-zero trim).
    private var voiceTuningButton: some View {
        let live = !store.voiceTuning.isNeutral && store.selectedSlot.analog > 0
        return OxoTopBarButton(action: { store.openVoiceTuning() }, lit: live) {
            TopBarTuningForkIcon()
                .frame(width: 18, height: 16)
        }
    }

    /// Red chip shown only in MIDI-learn mode; mirrors the menu entry.
    private var exitMIDILearnButton: some View {
        Button(action: { store.exitMIDILearn() }) {
            Text("Exit MIDI Learn")
                .font(.system(size: 12, weight: .semibold))
                .lineLimit(1)
                .foregroundStyle(Color(hex: 0xF2DEDE))
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(OxoTheme.recButton)
                .overlay(
                    RoundedRectangle(cornerRadius: store.knobTheme.topbarButtonRadius)
                        .strokeBorder(OxoTheme.muteActive.opacity(0.8), lineWidth: 1))
                .clipShape(RoundedRectangle(cornerRadius: store.knobTheme.topbarButtonRadius))
        }
        .buttonStyle(.plain)
    }

    /// Live step-record toggle: shaped like every other topbar chip, red dot
    /// icon, red background while recording (replaces the old "Exit
    /// Recording" chip — the active state IS the exit affordance now).
    private var recButton: some View {
        let active = store.drumsLiveStepRecordEnabled
        // Instant flip, same convention as the Sequencer toggle: the mirror
        // write lands synchronously through the coordinator's sink, so the
        // suppressed transaction covers it.
        return Button(action: { withoutAnimation { store.drumsToggleLiveStepRecord?() } }) {
            HStack(spacing: 6) {
                Circle()
                    .fill(active ? Color.white : OxoTheme.muteActive.opacity(0.7))
                    .frame(width: 8, height: 8)
                Text("Rec")
                    .font(.system(size: 12, weight: .semibold))
                    .lineLimit(1)
            }
            .foregroundStyle(active ? Color(hex: 0xF2DEDE) : OxoTheme.topBarMuted)
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .background(active ? OxoTheme.recButton : OxoTheme.topBarStep)
            .overlay(
                RoundedRectangle(cornerRadius: store.knobTheme.topbarButtonRadius)
                    .strokeBorder(active ? OxoTheme.muteActive.opacity(0.8) : OxoTheme.topBarBorder,
                                  lineWidth: 1))
            .clipShape(RoundedRectangle(cornerRadius: store.knobTheme.topbarButtonRadius))
        }
        .buttonStyle(.plain)
    }

    /// Read-only: it used to open the preset dialog, but sits right next to
    /// the preset arrows and got hit by mistake. Presets opens the dialog.
    private var presetNameLabel: some View {
        Text(store.preset.presetName)
            .font(.system(size: 12, weight: .semibold))
            .foregroundStyle(store.knobTheme.color(.topbarText))
            .lineLimit(1)
            .truncationMode(.tail)
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .leading)
            .allowsHitTesting(false)
    }

    /// CATextLayers in a fixed frame (see `OxoLayerReadout`): a MIDI CC
    /// brings this in and a timer takes it out, and either as a SwiftUI
    /// insertion flickered Ableton Live's cursor. The last strings are kept
    /// so the fade-out still shows them.
    private var lastChangedInfo: some View {
        let info = store.lastChangedControlInfo ?? lastShownChangedInfo
        return OxoLayerReadout(name: info?.name ?? "", value: info?.value ?? "",
                               visible: store.lastChangedControlInfo != nil,
                               nameColor: store.knobTheme.color(.topbarText),
                               valueColor: store.knobTheme.color(.topbarTextAccent))
            .allowsHitTesting(false)
            .onChange(of: store.lastChangedControlInfo) { _, next in
                if let next { lastShownChangedInfo = next }
            }
    }

    /// OXO DRUMS: also the ENGINE LEVEL knobs' readout (DrumsEngineTabs).
    static func masterOutputLabel(_ value: Int) -> String {
        String(format: "%+d dB", value)
    }
}

/// Play triangle next to the wordmark: hold = note on at ROOT (velocity 100,
/// `SamplerEngine::TriggerSlot`), release = note off. Oxo Sample's SAMPLE-title
/// press, moved to the top bar since Simple has no title plate.
private struct TopBarPlayButton: View {
    @Bindable var store: SampleStore
    @GestureState private var pressing = false
    @State private var previewing = false

    private func endPreview() {
        guard previewing else { return }
        previewing = false
        store.endSlotPreview(store.selectedSlotIndex)
    }

    var body: some View {
        OxoSimplePreviewGlyph(color: store.knobTheme.color(.topbarPlay))
            .frame(width: OxoL.TopBar.playGlyphSize, height: OxoL.TopBar.playGlyphSize)
            .opacity(pressing ? 0.8 : (store.selectedSlot.isEmpty ? 0.12 : 0.3))
            // The triangle sits centred in `play` whatever the hit zone is
            // (AUv3 widens it leftwards over the logo; both end at play.maxX).
            .padding(.trailing, (OxoL.TopBar.play.w - OxoL.TopBar.playGlyphSize) / 2)
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .trailing)
            .contentShape(Rectangle())
            .gesture(
                DragGesture(minimumDistance: 0)
                    .updating($pressing) { _, state, _ in state = true }
                    .onChanged { _ in
                        guard !previewing else { return }
                        previewing = true
                        store.beginSlotPreview(store.selectedSlotIndex)
                    }
                    .onEnded { _ in endPreview() }
            )
            .onDisappear { endPreview() }
    }
}

/// Tuning fork with two sound arcs a side (the VOICE TUNING chip). Stroke
/// inherits the chip's foreground; the arcs are drawn lighter.
private struct TopBarTuningForkIcon: View {
    var body: some View {
        GeometryReader { geo in
            // 24 x 24 design grid, fork centred at x 12.
            let s = min(geo.size.width, geo.size.height) / 24
            let ox = (geo.size.width - 24 * s) / 2
            let oy = (geo.size.height - 24 * s) / 2
            let pt = { (x: CGFloat, y: CGFloat) in CGPoint(x: ox + x * s, y: oy + y * s) }
            let line = StrokeStyle(lineWidth: 2 * s, lineCap: .round, lineJoin: .round)

            Path { p in
                // Prongs: down each side, round bottom, up the other side.
                p.move(to: pt(9, 2))
                p.addLine(to: pt(9, 10))
                p.addQuadCurve(to: pt(15, 10), control: pt(12, 15))
                p.addLine(to: pt(15, 2))
                // Stem + ball.
                p.move(to: pt(12, 13))
                p.addLine(to: pt(12, 20))
            }
            .stroke(style: line)
            Circle()
                .frame(width: 3.6 * s, height: 3.6 * s)
                .position(pt(12, 21))

            // Sound arcs: inner short, outer taller, both sides.
            Path { p in
                for side in [CGFloat(-1), 1] {
                    let cx: CGFloat = 12
                    p.move(to: pt(cx + side * 5, 5))
                    p.addQuadCurve(to: pt(cx + side * 5, 11), control: pt(cx + side * 7.2, 8))
                    p.move(to: pt(cx + side * 8, 3.5))
                    p.addQuadCurve(to: pt(cx + side * 8, 12.5), control: pt(cx + side * 11.5, 8))
                }
            }
            .stroke(style: StrokeStyle(lineWidth: 1.4 * s, lineCap: .round))
            .opacity(0.55)
        }
    }
}

/// Oxo Sample's MIDI IN Capture glyph: 3 outlined white keys + 2 filled
/// black keys, square corners, drawn in the chip's foreground colour
/// (OXO DRUMS: `DrumsMidiInCaptureButton`).
struct TopBarKeyboardIcon: View {
    // ALL geometry is integral: the two separators must sit at the same
    // subpixel phase, else one renders visibly thinner than the other
    // (13/3 = 4.33 vs 8.67 was the bug). Frame 13x11, 1pt strokes,
    // separators at x=4/x=8, black keys centred on them.
    // OXO DRUMS: `small` = the pads bar's chip (10x8, separators at x=3/6,
    // the speaker glyph's size beside it).
    var small = false
    private var iconWidth: CGFloat { small ? 10 : 13 }
    private var iconHeight: CGFloat { small ? 8 : 11 }
    private let line: CGFloat = 1
    private let blackKeyWidth: CGFloat = 2
    private var blackKeyHeight: CGFloat { small ? 4 : 6 }
    private var separators: [CGFloat] { small ? [3, 6] : [4, 8] }

    var body: some View {
        let innerInset = line
        let innerHeight = iconHeight - innerInset * 2
        ZStack(alignment: .topLeading) {
            // strokeBorder draws INSIDE the frame (stroke straddles it).
            Rectangle()
                .strokeBorder(lineWidth: line)

            ForEach(separators, id: \.self) { separatorX in
                Rectangle()
                    .frame(width: line, height: innerHeight)
                    .offset(x: separatorX, y: innerInset)
            }

            // Black keys, centred on each separator line.
            ForEach(separators, id: \.self) { separatorX in
                Rectangle()
                    .frame(width: blackKeyWidth, height: blackKeyHeight)
                    .offset(x: separatorX - (blackKeyWidth - line) / 2, y: innerInset)
            }
        }
        .frame(width: iconWidth, height: iconHeight)
    }
}

/// Copied 1:1 from oxo_steps `FloppyDiskIcon` (stroke inherits the chip's
/// muted foreground).
private struct TopBarFloppyDiskIcon: View {
    var body: some View {
        GeometryReader { geo in
            let sx = geo.size.width / 24
            let sy = geo.size.height / 24
            let scale = CGPoint(x: sx, y: sy)

            Path { p in
                p.move(to: CGPoint(x: 5 * scale.x, y: 3 * scale.y))
                p.addLine(to: CGPoint(x: 16 * scale.x, y: 3 * scale.y))
                p.addLine(to: CGPoint(x: 19 * scale.x, y: 6 * scale.y))
                p.addLine(to: CGPoint(x: 19 * scale.x, y: 19 * scale.y))
                p.addQuadCurve(to: CGPoint(x: 17 * scale.x, y: 21 * scale.y),
                               control: CGPoint(x: 19 * scale.x, y: 21 * scale.y))
                p.addLine(to: CGPoint(x: 5 * scale.x, y: 21 * scale.y))
                p.addQuadCurve(to: CGPoint(x: 3 * scale.x, y: 19 * scale.y),
                               control: CGPoint(x: 3 * scale.x, y: 21 * scale.y))
                p.addLine(to: CGPoint(x: 3 * scale.x, y: 5 * scale.y))
                p.addQuadCurve(to: CGPoint(x: 5 * scale.x, y: 3 * scale.y),
                               control: CGPoint(x: 3 * scale.x, y: 3 * scale.y))
                p.closeSubpath()
            }
            .stroke(style: StrokeStyle(lineWidth: 2 * min(sx, sy), lineCap: .round, lineJoin: .round))

            Path { p in
                p.move(to: CGPoint(x: 8 * scale.x, y: 3 * scale.y))
                p.addLine(to: CGPoint(x: 8 * scale.x, y: 9 * scale.y))
                p.addLine(to: CGPoint(x: 15 * scale.x, y: 9 * scale.y))
                p.addLine(to: CGPoint(x: 15 * scale.x, y: 3 * scale.y))
            }
            .stroke(style: StrokeStyle(lineWidth: 2 * min(sx, sy), lineCap: .round, lineJoin: .round))

            Path { p in
                p.move(to: CGPoint(x: 7 * scale.x, y: 21 * scale.y))
                p.addLine(to: CGPoint(x: 7 * scale.x, y: 14 * scale.y))
                p.addLine(to: CGPoint(x: 17 * scale.x, y: 14 * scale.y))
                p.addLine(to: CGPoint(x: 17 * scale.x, y: 21 * scale.y))
            }
            .stroke(style: StrokeStyle(lineWidth: 2 * min(sx, sy), lineCap: .round, lineJoin: .round))
        }
        .aspectRatio(1, contentMode: .fit)
    }
}

/// OXO DRUMS: internal — the top bar's ENGINE LEVEL knobs are this knob too.
struct TopBarVolumeKnob: View {
    let value: Int
    /// The value at mid-travel and the double-click reset: the master's
    /// `SamplePreset.defaultMasterOutputDb`, a track level's 0.
    var centerDb: Int = 0
    /// The CURRENT value's readout on a press and after a pointer dwell
    /// (the sampler knobs' `oxoHoverReadout`), nothing edited.
    var onReadout: ((Int) -> Void)? = nil
    let onChange: (Int) -> Void

    @Environment(\.oxoTheme) private var theme
    @State private var dragStartNorm: Double?
    @State private var dragDisplayNorm: Double?
    @State private var wheelRemainder: Double = 0

    private static let minDb = SamplePreset.masterOutputDbRange.lowerBound
    private static let maxDb = SamplePreset.masterOutputDbRange.upperBound

    private let size: CGFloat = 16
    private let dragSensitivity: CGFloat = 0.005

    // centerDb sits at mid-travel: the lower half fades minDb...centerDb on
    // a square-root curve (the near-silent deep range is crossed quickly),
    // the upper half boosts centerDb...maxDb linearly.
    private func dbValue(forNormalized norm: Double) -> Int {
        let clamped = min(max(norm, 0), 1)
        let center = Double(centerDb)
        let db: Double
        if clamped <= 0.5 {
            let t = clamped * 2
            db = center + (Double(Self.minDb) - center) * (1 - t.squareRoot())
        } else {
            let t = (clamped - 0.5) * 2
            db = center + (Double(Self.maxDb) - center) * t
        }
        return Int(db.rounded())
    }

    private func normalized(forDb db: Int) -> Double {
        if db <= centerDb {
            let f = 1 - Double(db - centerDb) / Double(Self.minDb - centerDb)
            return 0.5 * f * f
        }
        return 0.5 + 0.5 * Double(db - centerDb) / Double(Self.maxDb - centerDb)
    }

    private var displayedNorm: Double {
        min(max(dragDisplayNorm ?? normalized(forDb: value), 0), 1)
    }

    var body: some View {
        Circle()
            .fill(theme.color(.miniKnobBody))
            .overlay(Circle().strokeBorder(theme.color(.miniKnobBorder), lineWidth: 1))
            .overlay(Circle().strokeBorder(Color(hex: 0x20272D), lineWidth: 1).padding(1))
            .overlay(alignment: .top) {
                RoundedRectangle(cornerRadius: 1)
                    .fill(theme.color(.miniKnobDial))
                    .frame(width: 1.2, height: 4)
                    .offset(y: 1 + 1.6)
            }
            .rotationEffect(.degrees(-140.0 + 280.0 * displayedNorm))
            .frame(width: size, height: size)
            .contentShape(Circle().scale(2.0))
            .opacity(0.95)
            .shadow(color: Color.black.opacity(0.2), radius: 0.8, y: 0.3)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .center)
        .contentShape(Rectangle())
        .oxoHoverReadout { onReadout?(value) }
        .gesture(
            DragGesture(minimumDistance: 0)
                .onChanged { drag in
                    if dragStartNorm == nil {
                        dragStartNorm = normalized(forDb: value)
                        onReadout?(value)
                    }
                    guard drag.translation != .zero else { return }
                    let start = dragStartNorm ?? normalized(forDb: value)
                    let delta = Double(-drag.translation.height * dragSensitivity)
                    let nextNorm = min(max(start + delta, 0), 1)
                    dragDisplayNorm = nextNorm
                    onChange(dbValue(forNormalized: nextNorm))
                }
                .onEnded { _ in
                    dragStartNorm = nil
                    dragDisplayNorm = nil
                }
        )
        .simultaneousGesture(
            TapGesture(count: 2)
                .onEnded {
                    dragStartNorm = nil
                    dragDisplayNorm = nil
                    onChange(centerDb)
                }
        )
#if !canImport(UIKit)
        .onMacMouseWheel { event in
            let range = SamplePreset.masterOutputDbRange
            let steps = oxoWheelSteps(deltaY: event.oxoDeviceDeltaY, stepCount: range.count - 1, remainder: &wheelRemainder)
            let next = (value + steps).clamped(to: range)
            if next != value { onChange(next) }
            return true
        }
#endif
    }
}

// MARK: - Rec group (meter / input toggle / input + monitor knobs)

private struct OxoRecGroup: View {
    @Bindable var store: SampleStore
    // Rec button finger still down (see recordButton).
    @State private var recPadHeld = false
    // Rec button size, for the INPUT SYNC click test (release inside).
    @State private var recPadSize: CGSize = .zero

    private static let meterThresholds: [Float] = [-15, -8, -5, -3, 0, 3, 5]
    /// The scale is VU-style, not dBFS: displayed 0 sits this far BELOW digital
    /// full scale, so riding peaks to 0 (the analog habit) leaves real headroom
    /// and the red zone maps onto actual clipping instead of being it. Display
    /// only — the capture path records the true level.
    private static let meterCalibrationDb: Float = 4
    /// Lit colour per LED: green x4, amber, red x2.
    private static let barColors: [OxoThemeColor] = [
        .meterLow, .meterLow, .meterLow, .meterLow, .meterMid, .meterHigh, .meterHigh,
    ]

    var body: some View {
        ZStack(alignment: .topLeading) {
            if store.recInputUnavailableNotice {
                // Instrument AU: no input bus, INPUT ON can never meter or
                // record — explain instead of showing a dead level display.
                instrumentInputNotice.oxoPlace(OxoL.Rec.inputNotice)
            } else if let chromeNotice = store.recInputChromeNotice {
                // INPUT CHROME without audio: say what the bridge is waiting for.
                recNoticeText(chromeNotice).oxoPlace(OxoL.Rec.inputNotice)
            } else {
                ForEach(0..<OxoL.Rec.meterBarCount, id: \.self) { index in
                    meterBar(index)
                }
            }

            inputToggle.oxoPlace(OxoL.Rec.inputToggle)

            OxoKnob(
                label: "INPUT",
                value: inputGainBinding,
                range: 0...100,
                color: store.knobTheme.body(for: .input),
                pointerColor: store.knobTheme.dial(for: .input),
                onInteractionBegan: onAnyInteraction,
                onValueChanged: { store.showLastChangedControl(name: "REC INPUT", value: Self.inputGainLabel($0)) },
                onDoubleTap: {
                    store.setRecInputGain(0)
                    store.showLastChangedControl(name: "REC INPUT", value: Self.inputGainLabel(0))
                })
                .oxoPlace(OxoL.Rec.knobInput)
            recordButton
                .oxoPlace(OxoL.Rec.recordButton)
            OxoKnob(
                label: "MONITOR",
                value: monitorLevelBinding,
                range: 0...100,
                color: store.knobTheme.body(for: .monitor),
                pointerColor: store.knobTheme.dial(for: .monitor),
                onInteractionBegan: onAnyInteraction,
                onValueChanged: { store.showLastChangedControl(name: "MONITOR INPUT", value: Self.monitorLevelLabel($0)) },
                onDoubleTap: {
                    store.setRecMonitorLevel(0)
                    store.showLastChangedControl(name: "MONITOR INPUT", value: Self.monitorLevelLabel(0))
                })
                .oxoPlace(OxoL.Rec.knobMonitor)
                .oxoLayerOpacity(store.recMonitorInteractive ? 1 : 0.45)
                .allowsHitTesting(store.recMonitorInteractive)
        }
    }

    private var instrumentInputNotice: some View {
        recNoticeText("AU INSTRUMENT\nCANNOT RECORD.\nINSERT AS AN EFFECT")
    }

    private func recNoticeText(_ text: String) -> some View {
        // Three explicit lines (the column is 115pt: a longer line wraps and
        // the advice falls off the bottom); `lineLimit` pins it.
        Text(text)
            .font(.system(size: 7.2, weight: .semibold))
            .kerning(0.4)
            .foregroundStyle(Color(hex: 0x9CA0A3))
            .multilineTextAlignment(.center)
            .lineLimit(3)
            .lineSpacing(2)
            .minimumScaleFactor(0.85)
            .padding(.horizontal, 3)
            .frame(maxWidth: .infinity, maxHeight: .infinity)
    }

    /// Bare LED segment: lit colour or the dark unlit fill (mockup, no well,
    /// no scale). The lit colours run green -> amber -> red like the old bars.
    private func meterBar(_ index: Int) -> some View {
        let displayDb = store.recInputMeterDb + Self.meterCalibrationDb
        // Peak hold: the top LED reached in the last half second stays lit
        // on its own above the falling bar (hardware LED meter style).
        let peakDb = store.recInputMeterPeakDb + Self.meterCalibrationDb
        let peakIndex = Self.meterThresholds.lastIndex { peakDb >= $0 }
        let on = store.recInputEnabled && (displayDb >= Self.meterThresholds[index] || peakIndex == index)
        let rect = OxoRect(
            OxoL.Rec.meterBars.x + OxoL.Rec.meterBarStride * CGFloat(index),
            OxoL.Rec.meterBars.y,
            OxoL.Rec.meterBarWidth,
            OxoL.Rec.meterBars.h)
        return RoundedRectangle(cornerRadius: 1)
            .fill(store.knobTheme.color(on ? Self.barColors[index] : .meterOff))
            .opacity(store.recInputEnabled ? 1 : 0.45)
            .oxoPlace(rect)
    }

    private var inputToggle: some View {
        Button {
            store.cancelCopyMode()
            withoutAnimation { store.cycleRecInputMode() }
        } label: {
            let inputEnabled = store.recInputEnabled
            let theme = store.knobTheme
            HStack(spacing: 6) {
                Circle()
                    .fill(theme.color(inputEnabled ? .inputChipOn : .inputChipDot))
                    .frame(width: 7, height: 7)
                Text(store.recInputMode.label)
                    .font(.system(size: 8.6, weight: inputEnabled ? .semibold : .regular))
                    .kerning(0.7)
                    .foregroundStyle(theme.color(inputEnabled ? .inputChipTextOn : .inputChipTextOff))
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .overlay(
                RoundedRectangle(cornerRadius: 1.6)
                    .strokeBorder(theme.color(inputEnabled ? .inputChipOn : .inputChipBorder), lineWidth: 1))
            .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
    }


    private var inputGainBinding: Binding<Int> {
        Binding(
            get: { store.recInputGain },
            set: { store.setRecInputGain($0) })
    }

    private var monitorLevelBinding: Binding<Int> {
        Binding(
            get: { store.recMonitorLevel },
            set: { store.setRecMonitorLevel($0) })
    }

    private var onAnyInteraction: () -> Void {
        store.cancelCopyMode
    }

    /// Mirrors `setInputCaptureGainKnob` in the DSP kernel: knob 0 mutes,
    /// 1...50 maps linearly onto -48...0 dB, 50...100 onto 0...+12 dB.
    private static func inputGainLabel(_ knob: Int) -> String {
        let clamped = knob.clamped(to: 0...100)
        guard clamped > 0 else { return "-inf dB" }
        let db: Double
        if clamped <= 50 {
            db = -48.0 + Double(clamped - 1) / 49.0 * 48.0
        } else {
            db = Double(clamped - 50) / 50.0 * 12.0
        }
        return String(format: "%+.1f dB", db)
    }

    /// Mirrors `setInputMonitorKnob` in the DSP kernel: knob is a linear
    /// amplitude scale where 100 = unity.
    private static func monitorLevelLabel(_ knob: Int) -> String {
        let clamped = knob.clamped(to: 0...100)
        guard clamped > 0 else { return "-inf dB" }
        let db = 20.0 * log10(Double(clamped) / 100.0)
        return String(format: "%.1f dB", db)
    }

    /// Press-and-hold capture button, same chrome as the wave-row buttons:
    /// "Rec" + red dot; the whole chip turns red (Exit MIDI Learn red) while
    /// a take is running. Under INPUT SYNC the kernel owns the timing, so the
    /// chip follows `captureSyncState`: armed to start = red sweeping in from
    /// the left over the grid step, armed to stop = grey sweeping in over the
    /// remaining take.
    private var recordButton: some View {
        let index = store.selectedSlotIndex
        let syncMode = store.recInputMode.isSync
        let syncState = store.captureSyncState
        let phase = CGFloat(store.captureSyncPhase)
        // INPUT SYNC: the kernel owns the take, the chip shows ITS state only
        // (the store's flag flips on the click, a tick before the kernel arms).
        let recording = syncState == .idle ? (!syncMode && store.slotRecordActivity[index]) : syncState != .armedStart
        // Fraction of the chip painted red, left to right.
        let redFraction: CGFloat
        switch syncState {
        case .armedStart: redFraction = phase
        case .armedStop: redFraction = 1 - phase
        case .recording: redFraction = 1
        case .idle: redFraction = recording ? 1 : 0
        }
        let lit = syncState == .armedStop ? phase < 0.5 : (syncState == .armedStart ? phase > 0.5 : recording)
        let theme = store.knobTheme
        return HStack(spacing: 8) {
            Circle()
                .fill(lit ? theme.color(.buttonLitText) : theme.color(.recDot))
                .frame(width: 9, height: 9)
            Text("Rec")
                .font(.system(size: 10, weight: .semibold))
                .lineLimit(1)
        }
        .foregroundStyle(theme.color(lit ? .buttonLitText : .buttonText))
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .background(
            GeometryReader { proxy in
                ZStack(alignment: syncState == .armedStop ? .trailing : .leading) {
                    theme.color(.buttonBg)
                    theme.color(.buttonLitBg)
                        .frame(width: proxy.size.width * min(max(redFraction, 0), 1))
                }
                .onChange(of: proxy.size, initial: true) { _, size in recPadSize = size }
            })
        .clipShape(RoundedRectangle(cornerRadius: theme.buttonRadius))
        .contentShape(Rectangle())
        .opacity(store.recInputEnabled ? 1 : 0.38)
        .allowsHitTesting(store.recInputEnabled)
        .simultaneousGesture(
            DragGesture(minimumDistance: 0)
                .onChanged { _ in
                    // onChanged repeats while the finger slides, and a take
                    // can end on its own at the length ceiling: only the first
                    // event of a press may start a capture, or moving the
                    // finger restarts the one that just ended.
                    guard !recPadHeld else { return }
                    recPadHeld = true
                    store.cancelCopyMode()
                    // INPUT SYNC acts on the CLICK (release inside), below.
                    if !syncMode { store.beginSlotCapture(index) }
                }
                .onEnded { value in
                    recPadHeld = false
                    if syncMode {
                        // A press released outside the chip is not a click.
                        guard CGRect(origin: .zero, size: recPadSize).contains(value.location) else { return }
                        store.toggleSyncSlotCapture(index)
                    } else {
                        store.endSlotCapture(index)
                    }
                }
        )
        .onDisappear {
            recPadHeld = false
            if !syncMode { store.endSlotCapture(index) }
        }
    }
}

// MARK: - Slots (6 columns: LED, beige pad, MIDI indicator, LED, red pad, M)

private struct OxoSlotsGroup: View {
    @Bindable var store: SampleStore
    @State private var mutePaintStarted = false
    // REC pads whose finger is still down (a Set: two pads can be held at once).
    @State private var heldRecPads: Set<Int> = []

    var body: some View {
        ZStack(alignment: .topLeading) {
            ForEach(0..<SamplePreset.slotCount, id: \.self) { index in
                let selected = store.selectedSlotIndex == index
                let blinking = store.isCopyArmed
                OxoLED(isOn: selected).oxoPlace(OxoL.Slots.selectLED(index))
                slotSelectPad(index, selected: selected, blinking: blinking)
                OxoLED(isOn: store.slotRecordActivity[index]).oxoPlace(OxoL.Slots.triggerLED(index))
                OxoPad(fill: OxoTheme.recButton, stroke: OxoTheme.recButtonBorder) {
                    store.cancelCopyMode()
                }
                .oxoPlace(OxoL.Slots.triggerPad(index))
                .opacity(store.recInputEnabled ? 1 : 0.38)
                .allowsHitTesting(store.recInputEnabled)
                .simultaneousGesture(
                    DragGesture(minimumDistance: 0)
                        .onChanged { _ in
                            // onChanged repeats while the finger slides, and a
                            // take can end on its own at the length ceiling: only
                            // the first event of a press may start a capture, or
                            // moving the finger restarts the one that just ended.
                            guard heldRecPads.insert(index).inserted else { return }
                            store.beginSlotCapture(index)
                        }
                        .onEnded { _ in
                            heldRecPads.remove(index)
                            store.endSlotCapture(index)
                        }
                )
                .onDisappear {
                    heldRecPads.remove(index)
                    store.endSlotCapture(index)
                }
                muteButton(index)
                    .oxoPlace(OxoL.Slots.muteButton(index))
            }
        }
        .onDisappear {
            mutePaintStarted = false
            store.endSlotMutePaint()
        }
    }

    private func slotSelectPad(_ index: Int, selected: Bool, blinking: Bool) -> some View {
        OxoPad(
            fill: OxoTheme.beige,
            stroke: Color(hex: 0x7D7866),
            isActive: selected,
            activeStroke: Color(hex: 0xD7D0BB),
            isBlinking: blinking) {
            store.applyCopyTargetOrSelectSlot(index)
        }
        .overlay {
            Text("\(index + 1)")
                .font(.system(size: 10, weight: .semibold))
                .foregroundStyle(
                    selected
                        ? Color(hex: 0x131417).opacity(0.95)
                        : Color(hex: 0x2A2D33).opacity(0.8))
                .allowsHitTesting(false)
        }
        .oxoPlace(OxoL.Slots.selectPad(index))
    }

    private func muteButton(_ index: Int) -> some View {
        OxoMSButton(
            label: "M",
            isActive: store.preset.slot.mute,
            activeColor: OxoTheme.muteActive) {}
            .simultaneousGesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { value in
                        let globalX = OxoL.Slots.muteButton(index).x + value.location.x
                        guard let paintIndex = mutePaintIndex(globalX: globalX) else { return }
                        if !mutePaintStarted {
                            mutePaintStarted = true
                            store.beginSlotMutePaint(paintIndex)
                        } else {
                            store.continueSlotMutePaint(paintIndex)
                        }
                    }
                    .onEnded { _ in
                        mutePaintStarted = false
                        store.endSlotMutePaint()
                    }
            )
    }

    private func mutePaintIndex(globalX: CGFloat) -> Int? {
        let localX = globalX - OxoL.Slots.firstX
        guard localX >= 0, localX <= OxoL.Slots.muteDragZone.w else { return nil }
        let rawIndex = Int((localX / OxoL.Slots.stride).rounded(.down))
        return rawIndex.clamped(to: 0...(SamplePreset.slotCount - 1))
    }
}

/// Strip-row dropdown field: `WaveformGainField`'s strip chrome (fill, text,
/// optional lit tint, leading icon) with a single down chevron; a tap runs
/// `onTap`, which opens the shared dropdown.
private struct WaveStripDropdownField: View {
    let text: String
    var iconSystemName: String? = nil
    var activeTint: (fill: Color, text: Color)? = nil
    let onTap: () -> Void
    @Environment(\.oxoTheme) private var theme

    private var fillColor: Color { activeTint?.fill ?? theme.color(.buttonBg) }
    private var textColor: Color { activeTint?.text ?? theme.color(.buttonText) }

    var body: some View {
        Button(action: onTap) {
            HStack(spacing: 6) {
                if let iconSystemName {
                    Image(systemName: iconSystemName)
                        .font(.system(size: 9, weight: .semibold))
                }
                Text(text)
                    .font(.system(size: 10, weight: .semibold).monospacedDigit())
                    .lineLimit(1)
                Image(systemName: "chevron.down")
                    .font(.system(size: 7.0, weight: .bold))
                    .opacity(0.9)
            }
            .foregroundStyle(textColor)
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .background(fillColor)
            .clipShape(RoundedRectangle(cornerRadius: theme.buttonRadius))
            .contentShape(Rectangle().inset(by: -2))
        }
        .buttonStyle(.plain)
    }
}

/// Clockwise wedge from 12 o'clock, `phase` 0...1 of a full disc.
private struct RecordingPie: Shape {
    var phase: CGFloat

    func path(in rect: CGRect) -> Path {
        var path = Path()
        guard phase > 0 else { return path }
        let center = CGPoint(x: rect.midX, y: rect.midY)
        path.move(to: center)
        path.addArc(center: center, radius: min(rect.width, rect.height) / 2,
                    startAngle: .degrees(-90), endAngle: .degrees(-90 + 360 * Double(min(phase, 1))),
                    clockwise: false)
        path.closeSubpath()
        return path
    }
}

private struct OxoWaveStrip: View {
    @Bindable var store: SampleStore

    /// "Recording..." over the wave while a take is running: a big lit-button
    /// pill in the theme's colours, slightly translucent so the wave shows
    /// through.
    private var recordingBadge: some View {
        let text = store.knobTheme.color(.buttonLitText)
        return HStack(spacing: 14) {
            // Bar progress pie (one turn = one host bar), Ableton clip style.
            // Hidden when the host gives no time (phase < 0) and outside
            // INPUT SYNC: a manual take is not tied to the grid.
            if store.recInputMode.isSync && store.captureBarPhase >= 0 {
                ZStack {
                    Circle().strokeBorder(text, lineWidth: 1.5)
                    RecordingPie(phase: CGFloat(store.captureBarPhase))
                        .fill(text)
                        .padding(3)
                }
                .frame(width: 26, height: 26)
            }
            Text("Recording...")
                .font(.system(size: 22, weight: .medium))
                .kerning(1.4)
        }
        .foregroundStyle(text)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .background(store.knobTheme.color(.buttonLitBg).opacity(0.9))
        .clipShape(RoundedRectangle(cornerRadius: 10))
        .allowsHitTesting(false)
    }

    var body: some View {
        let multi = store.isMultiPadEditing
        ZStack(alignment: .topLeading) {
            OxoInlineWaveform(store: store, waveformHeight: OxoL.Wave.areaHeight)
                .oxoPlace(OxoL.Wave.block, .top)
            if store.isWaveformDropTargeted {
                RoundedRectangle(cornerRadius: 2)
                    .strokeBorder(store.knobTheme.color(.buttonLitBg), lineWidth: 2)
                    .background(store.knobTheme.color(.buttonLitBg).opacity(0.15))
                    .allowsHitTesting(false)
                    .oxoPlace(OxoL.Wave.block.with(h: OxoL.Wave.areaHeight))
            }
            if store.isRecordingTake {
                recordingBadge
                    .oxoPlace(OxoL.Wave.recordingBadge)
            }
            waveButton("Edit", dimmed: store.selectedSlot.isEmpty || multi) { store.openAudioEditor() }
                .oxoPlace(OxoL.Wave.edit)
            waveButton("Trim", dimmed: store.selectedSlot.isEmpty || multi) { store.trimSelectedSlotToBounds() }
                .oxoPlace(OxoL.Wave.trim)
            WaveformGainField(
                value: store.selectedSlot.sampleGainDb,
                showsLabel: false,
                fieldHeight: OxoL.Wave.buttonHeight,
                cornerRadius: store.knobTheme.buttonRadius,
                stripStyle: true,
                onDragBegan: multi ? { store.beginMultiPadParamGesture() } : nil,
                onDragDelta: multi ? { store.applyMultiPadParam(.sampleGainDb, mode: .relativeFromGesture, value: $0) } : nil,
                onDragEnded: multi ? { store.endMultiPadParamGesture() } : nil,
                onDoubleTapReset: multi ? {
                    store.preset.slot.sampleGainDb = 0
                    store.applyMultiPadParam(.sampleGainDb, mode: .absolute, value: 0)
                } : nil) { next in
                if multi { store.preset.slot.sampleGainDb = next }
                else { store.setSelectedSlotSampleGainDb(next) }
            }
            .oxoPlace(OxoL.Wave.gain)
            WaveStripDropdownField(
                text: SampleSlot.singleCycleLabel(store.selectedSlot.sampleSingleCycleSmpl),
                iconSystemName: store.selectedSlot.sampleSingleCycleSmpl != 0 ? "lock.fill" : "lock.open",
                activeTint: store.selectedSlot.sampleSingleCycleSmpl != 0
                    ? (store.knobTheme.color(.buttonLitBg), store.knobTheme.color(.buttonLitText)) : nil) {
                openSingleCycleDropdown()
            }
            .opacity(multi ? 0.35 : 1)
            .allowsHitTesting(!multi)
            .oxoPlace(OxoL.Wave.singleCycle)
            // POSITION: Sample's START slider chrome, only while browsing a
            // wavetable. Permille of the wave range like the MIDI element;
            // the slider writes the trim (the truth) and reads back the
            // wave's own permille, so the handle snaps wave to wave and
            // marker drags / mapped CCs move it too.
            if store.selectedSlot.waveCount > 0 {
                OxoHSlider(
                    permille: Binding(
                        get: { store.selectedSlot.wavePositionPermille },
                        set: { store.setSelectedSlotWaveIndex(
                            SampleSlot.waveIndex(forPermille: $0, waveCount: store.selectedSlot.waveCount)) }),
                    // OXO DRUMS: the sequencer's POSITION lane = the SLICE
                    // the next hit plays (1-based, absolute), marked as an
                    // offset from the handle's wave like START's.
                    modulationPermille: positionSliceModulationPermille,
                    onInteractionBegan: store.cancelCopyMode,
                    onValueChanged: { _ in
                        store.showLastChangedControl(name: "SLICE", value: store.selectedSlot.wavePositionLabel)
                    })
                    .opacity(multi ? 0.35 : 1)
                    .allowsHitTesting(!multi)
                    .oxoPlace(OxoL.Wave.wavePositionTrack)
            }
            if SimpleFeatures.showsWaveClearLoadButtons {
                waveButton("Clear", dimmed: false) { store.requestClearSelectedSlot() }
                    .oxoPlace(OxoL.Wave.clear)
                waveButton("Load", dimmed: false) { store.openLoadDialog() }
                    .oxoPlace(OxoL.Wave.load)
            }
            if SimpleFeatures.eqButtonOnWaveRow {
                // The top bar's EQ button (open; Option-click on the mac /
                // touch-and-hold on the iPad = ON / OFF without opening),
                // lit while the EQ is ON, in LOAD's place.
                let toggleEq = {
                    let on = !store.selectedSlot.eq.on
                    withoutAnimation {
                        if store.isMultiPadEditing {
                            store.preset.slot.eq.on = on
                            store.applyMultiPadParam(.eqOn, mode: .absolute, value: on ? 1 : 0)
                        } else {
                            store.editSelectedSlot { $0.eq.on = on }
                        }
                    }
                    store.showLastChangedControl(name: "EQ", value: on ? "ON" : "OFF")
                }
                waveButton("EQ", dimmed: false, lit: store.selectedSlot.eq.on) {
                    #if !canImport(UIKit)
                    if NSEvent.modifierFlags.contains(.option) {
                        toggleEq()
                        return
                    }
                    #endif
                    guard !store.isMultiPadEditing else { return }
                    store.openEq()
                }
                .opacity(multi && !store.selectedSlot.eq.on ? 0.45 : 1)
                #if canImport(UIKit)
                // High priority: a completed hold cancels the tap underneath;
                // a short tap still falls through to the button.
                .highPriorityGesture(LongPressGesture(minimumDuration: 0.5).onEnded { _ in toggleEq() })
                #endif
                .oxoPlace(OxoL.Wave.load)
            }
            waveButton("<", dimmed: multi) { store.loadAdjacentFile(delta: -1) }
                .oxoPlace(OxoL.Wave.prev)
            waveButton(">", dimmed: multi) { store.loadAdjacentFile(delta: 1) }
                .oxoPlace(OxoL.Wave.next)
            knob("START", \.sampleStartPm, .startPm, OxoL.Wave.startKnob, themed: .start, modTarget: .start)
            knob("END", \.sampleEndPm, .endPm, OxoL.Wave.endKnob, themed: .end, modTarget: .end)
            knob("LOOP", \.sampleLoopPm, .loopPm, OxoL.Wave.loopKnob, themed: .loop, modTarget: .loop, dimmed: loopOff)
            // Sample's slider-row accessories, unchanged.
            OxoMiniKnobLabel(label: "Random").oxoPlace(OxoL.Wave.randomLabel)
            miniKnob(\.randomStartPerc, .randomStart, name: "RANDOM START")
                .oxoPlace(OxoL.Wave.randomKnob)
            OxoSliderActionButton(
                label: store.selectedSlot.loopMode.buttonLabel,
                isActiveMode: !loopOff,
                modulatedLabel: store.selectedSlotModulatedLoopMode()?.buttonLabel) {
                // Label + border + the dimmed LOOP knob all flip together: no
                // implicit animation, or the toggle looks like it lags.
                withoutAnimation {
                    if store.isMultiPadEditing {
                        let next: SlotLoopMode = switch store.selectedSlot.loopMode {
                        case .off: .forward
                        case .forward: .alternate
                        case .alternate: .off
                        }
                        store.preset.slot.loopMode = next
                        store.applyMultiPadParam(.loopMode, mode: .absolute, value: Int(next.engineValue))
                    } else {
                        store.cycleSelectedLoopMode()
                    }
                }
                store.showLastChangedControl(name: "LOOP MODE",
                                             value: store.selectedSlot.loopMode.buttonLabel)
            }
            .oxoPlace(OxoL.Wave.loopMode)
            OxoMiniKnobLabel(label: "X-fade", dimmed: loopOff).oxoPlace(OxoL.Wave.xfadeLabel)
            miniKnob(\.loopCrossfadePerc, .loopCrossfade, name: "X-FADE", dimmed: loopOff)
                .oxoPlace(OxoL.Wave.xfadeKnob)
        }
    }

    /// Single-cycle picker: the shared dropdown anchored to the field (the
    /// dialog layer shares the design canvas, so the OxoL rect is the
    /// anchor), two columns of six — fixed lengths left, divisors right —
    /// each as wide as the field, the current option lit. A full-width
    /// "Length (N)" row underneath locks the trim's present length without a
    /// wave grid (the pair slides freely). Too tall for either side of the
    /// button row, so it opens to the RIGHT of the field.
    private func openSingleCycleDropdown() {
        let current = store.waveformSingleCycleIndex
        let items = SampleSlot.singleCycleOptions.enumerated().map { index, option in
            DropdownItem(label: SampleSlot.singleCycleLabel(option), active: index == current) {
                store.setWaveformSingleCycleIndex(index)
            }
        }
        let bounds = store.selectedSlotWaveformBounds()
        let length = max(bounds.end - bounds.start, 0)
        let footer = [DropdownItem(label: "Length (\(length))",
                                   active: store.waveformLockedTrimLength > 0,
                                   action: { store.lockWaveformTrimLength() },
                                   enabled: length > 0)]
        let r = OxoL.Wave.singleCycle
        store.dropdown = DropdownRequest(items: items, width: r.w * 2 + 7,
                                         anchor: .beside(CGRect(x: r.x, y: r.y, width: r.w, height: r.h)),
                                         columns: 2, footerItems: footer)
    }

    private var loopOff: Bool { store.selectedSlot.loopMode == .off }

    private func slotBinding(_ keyPath: WritableKeyPath<SampleSlot, Int>) -> Binding<Int> {
        Binding(
            get: { store.preset.slot[keyPath: keyPath] },
            set: { newValue in
                if store.isMultiPadEditing { store.preset.slot[keyPath: keyPath] = newValue }
                else { store.editSelectedSlot { $0[keyPath: keyPath] = newValue } }
            })
    }

    private func waveButton(_ title: String, dimmed: Bool, lit: Bool = false,
                            action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Text(title)
                .font(.system(size: 10, weight: .semibold))
                .lineLimit(1)
                .opacity(dimmed ? 0.35 : 1)
        }
        .buttonStyle(WaveStripButtonStyle(lit: lit))
        .allowsHitTesting(!dimmed)
    }

    /// START / END / LOOP: permille knobs standing in for Sample's sliders —
    /// same percent readout, double-tap reset and control-lane ring.
    private func knob(_ label: String, _ keyPath: WritableKeyPath<SampleSlot, Int>, _ param: DrumsPadParam,
                      _ rect: OxoRect, themed: OxoThemedKnob, modTarget: ControlTarget, dimmed: Bool = false) -> some View {
        let multi = store.isMultiPadEditing
        return OxoKnob(
            label: label,
            value: slotBinding(keyPath),
            range: 0...1000,
            color: store.knobTheme.body(for: themed),
            pointerColor: store.knobTheme.dial(for: themed),
            modulation: store.selectedSlotControlModulation(modTarget) * 10,
            onInteractionBegan: store.cancelCopyMode,
            onValueChanged: { store.showLastChangedControl(name: label, value: Self.permilleLabel($0)) },
            onDoubleTap: {
                if store.isMultiPadEditing {
                    let def = store.selectedSlotDefaultValue(keyPath)
                    store.preset.slot[keyPath: keyPath] = def
                    store.applyMultiPadParam(param, mode: .absolute, value: def)
                } else {
                    store.resetSelectedSlotValueToDefault(keyPath)
                }
                store.showLastChangedControl(name: label,
                                             value: Self.permilleLabel(store.selectedSlot[keyPath: keyPath]))
            },
            onDragBegan: multi ? { store.beginMultiPadParamGesture() } : nil,
            onDragDelta: multi ? { store.applyMultiPadParam(param, mode: .relativeFromGesture, value: $0) } : nil,
            onDragEnded: multi ? { store.endMultiPadParamGesture() } : nil,
            onWheelDelta: multi ? { store.applyMultiPadParam(param, mode: .relativeNudge, value: $0) } : nil)
            .oxoLayerOpacity(dimmed ? 0.35 : 1)
            .oxoPlace(rect)
    }

    private func miniKnob(_ keyPath: WritableKeyPath<SampleSlot, Int>, _ param: DrumsPadParam,
                          name: String, dimmed: Bool = false) -> some View {
        let multi = store.isMultiPadEditing
        return OxoMiniKnob(
            value: slotBinding(keyPath),
            range: 0...100,
            dimmed: dimmed,
            onInteractionBegan: store.cancelCopyMode,
            onValueChanged: { store.showLastChangedControl(name: name, value: "\($0)") },
            onDoubleTap: {
                if store.isMultiPadEditing {
                    let def = store.selectedSlotDefaultValue(keyPath)
                    store.preset.slot[keyPath: keyPath] = def
                    store.applyMultiPadParam(param, mode: .absolute, value: def)
                } else {
                    store.resetSelectedSlotValueToDefault(keyPath)
                }
                store.showLastChangedControl(name: name, value: "\(store.selectedSlot[keyPath: keyPath])")
            },
            onDragBegan: multi ? { store.beginMultiPadParamGesture() } : nil,
            onDragDelta: multi ? { store.applyMultiPadParam(param, mode: .relativeFromGesture, value: $0) } : nil,
            onDragEnded: multi ? { store.endMultiPadParamGesture() } : nil,
            onWheelDelta: multi ? { store.applyMultiPadParam(param, mode: .relativeNudge, value: $0) } : nil)
    }

    private static func permilleLabel(_ pm: Int) -> String {
        String(format: "%.1f%%", Double(pm) / 10)
    }

    /// The POSITION slider's orange mark: the sequencer's slice (absolute,
    /// 1-based; 0 = none) as a permille offset from the handle's wave.
    private var positionSliceModulationPermille: Int {
        let slice = store.selectedSlotControlModulation(.position)
        let waveCount = store.selectedSlot.waveCount
        guard slice > 0, waveCount > 1 else { return 0 }
        let slicePermille = (min(slice, waveCount) - 1) * 1000 / (waveCount - 1)
        return slicePermille - store.selectedSlot.wavePositionPermille
    }
}

/// The waveform dialog's button chrome (WaveformButtonStyle), filling the
/// placed rect: flat chip, lit in the accent colour while the finger is down
/// so a destructive action always shows it fired.
struct WaveStripButtonStyle: ButtonStyle {
    /// ON state (the wave-row EQ button): the lit pair, like the chips.
    var lit = false
    @Environment(\.oxoTheme) private var theme

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .foregroundStyle(theme.color(configuration.isPressed ? .buttonPressedText : (lit ? .buttonLitText : .buttonText)))
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .background(theme.color(configuration.isPressed ? .buttonPressedBg : (lit ? .buttonLitBg : .buttonBg)))
            .clipShape(RoundedRectangle(cornerRadius: theme.buttonRadius))
            // Hit target 2pt past the chrome on every side (row gaps are 6pt):
            // a click whose hot spot lands just outside the border still fires.
            .contentShape(Rectangle().inset(by: -2))
    }
}

// MARK: - Sample group (model label, name, COPY/CLEAR/LOAD/SAVE)

private struct OxoSimpleGroup: View {
    @Bindable var store: SampleStore
    @GestureState private var sampleTitlePressing = false
    // Slot the title press started on: selecting another slot with a second
    // finger re-renders this view, and releasing must still stop the note that
    // is actually playing, not whatever is selected by then.
    @State private var previewingSlotIndex: Int?

    // Mirrors the html prototype's `.sample-model-label.is-recording`:
    // outer 1.5px rgba(255,111,119,0.9), inner 0.8px rgba(255,74,82,0.72),
    // opacity square-wave 0.5/0.2 with `steps(1)` at --rec-blink-speed (0.5s).
    private static let recordingOuterStroke = Color(hex: 0xFF6F77).opacity(0.9)
    private static let recordingInnerStroke = Color(hex: 0xFF4A52).opacity(0.72)
    private static let blinkPeriod: TimeInterval = 0.5

    private func endTitlePreview() {
        guard let index = previewingSlotIndex else { return }
        previewingSlotIndex = nil
        store.endSlotPreview(index)
    }

    /// Hard 0.5/0.2 square-wave derived from wall-clock time; stateless, so it
    /// cannot outlive the recording (unlike a `.repeatForever` animation).
    private static func blinkOpacity(at date: Date) -> Double {
        let phase = date.timeIntervalSinceReferenceDate
            .truncatingRemainder(dividingBy: blinkPeriod) / blinkPeriod
        return phase < 0.5 ? 0.5 : 0.2
    }

    var body: some View {
        let selectedIndex = store.selectedSlotIndex
        let recording = store.slotRecordActivity.contains(true)
        ZStack(alignment: .topLeading) {
            TimelineView(.animation(minimumInterval: 1.0 / 30.0, paused: !recording)) { timeline in
                HStack(spacing: OxoL.Sample.modelPlayIconGap) {
                    OxoSimplePreviewGlyph(
                        color: recording ? Self.recordingOuterStroke
                                         : OxoTheme.modelLabelStroke.opacity(0.2))
                        .frame(width: OxoL.Sample.modelPlayIconSize,
                               height: OxoL.Sample.modelPlayIconSize)
                        .offset(y: 2)
                    OxoOutlinedModelLabel(
                        text: "SAMPLE \(store.selectedSlotIndex + 1)",
                        fontSize: OxoL.Sample.modelFontSize,
                        outerStroke: recording ? Self.recordingOuterStroke
                                               : OxoTheme.modelLabelStroke.opacity(0.45),
                        innerStroke: recording ? Self.recordingInnerStroke
                                               : OxoTheme.modelLabelStroke.opacity(0.28))
                }
                    // Keep "SAMPLE X" at its intrinsic width so the slot digit
                    // never truncates under host resize / fractional scaling.
                    .fixedSize(horizontal: true, vertical: false)
                    // Optical baseline tune vs the slot separator line.
                    .offset(y: -1)
                    .opacity(recording ? Self.blinkOpacity(at: timeline.date)
                                       : (sampleTitlePressing ? 0.8 : 0.5))
            }
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .leading)
                .contentShape(Rectangle())
                .gesture(
                    DragGesture(minimumDistance: 0)
                        .updating($sampleTitlePressing) { _, state, _ in
                            state = true
                        }
                        .onChanged { _ in
                            guard previewingSlotIndex == nil else { return }
                            previewingSlotIndex = selectedIndex
                            store.beginSlotPreview(selectedIndex)
                        }
                        .onEnded { _ in
                            endTitlePreview()
                        }
                )
                .onDisappear {
                    endTitlePreview()
                }
                // Anchor the LEADING edge: "SAMPLE n" lines up with the sample
                // name below it, the icon hangs off to its left, and neither
                // moves when the slot digit's width changes (right-anchoring
                // shifted the icon per slot).
                .oxoPlace(OxoL.Sample.modelLabelRow, .leading)

            Text(store.selectedSlot.displayName)
                .font(.system(size: 11.5))
                .kerning(0.5)
                .foregroundStyle(OxoTheme.text.opacity(0.7))
                .lineLimit(1)
                .oxoPlace(OxoL.Sample.nameZone.with(w: OxoL.Sample.nameZone.w - OxoL.Sample.editButton.w - 8), .leading)

            sampleEditButton
                .oxoPlace(OxoL.Sample.editButton)

            Button(action: { store.openWaveformDialog() }) {
                Color.clear
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .oxoPlace(OxoL.Sample.nameZone)

            OxoLoadButton(
                label: "COPY", fill: OxoTheme.loadBtnBlue, stroke: OxoTheme.loadBtnBlueBorder,
                textColor: Color(hex: 0x101D29),
                enabled: store.canCopySelectedSlot,
                isArmed: store.isCopyArmed) {
                store.toggleCopyMode()
            }
                .oxoPlace(OxoL.Sample.copyButton)
            OxoLoadButton(
                label: "CLEAR", fill: OxoTheme.loadBtnBlue, stroke: OxoTheme.loadBtnBlueBorder,
                textColor: Color(hex: 0x101D29),
                enabled: store.canCopySelectedSlot) {
                store.requestClearSelectedSlot()
            }
                .oxoPlace(OxoL.Sample.clearButton)
            OxoLoadButton(
                label: "LOAD", fill: OxoTheme.loadBtnGray, stroke: OxoTheme.loadBtnGrayBorder,
                textColor: Color(hex: 0x191A1B)) {
                store.openLoadDialog()
            }
                .oxoPlace(OxoL.Sample.loadButton)
            OxoLoadButton(
                label: "SAVE", fill: OxoTheme.loadBtnRed, stroke: OxoTheme.loadBtnRedBorder,
                textColor: Color(hex: 0x2A0F10),
                enabled: store.canCopySelectedSlot) {
                store.requestSaveSelectedSlotSample()
            }
                .oxoPlace(OxoL.Sample.saveButton)
        }
    }

    private var sampleEditButton: some View {
        Text("EDIT")
            .font(.system(size: 7.9, weight: .bold))
            .kerning(0.6)
            .foregroundStyle(OxoTheme.muted.opacity(0.95))
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .background(OxoTheme.step)
            .overlay(
                RoundedRectangle(cornerRadius: 1.6)
                    .strokeBorder(OxoTheme.border, lineWidth: 1))
            .clipShape(RoundedRectangle(cornerRadius: 1.6))
    }
}

// MARK: - Sliders group (START / END / LOOP)

private struct OxoSlidersGroup: View {
    @Bindable var store: SampleStore

    var body: some View {
        let loopOff = store.selectedSlot.loopMode == .off
        ZStack(alignment: .topLeading) {
            sliderLabel("START", dimmed: false).oxoPlace(OxoL.Sliders.startLabel, .leading)
            OxoHSlider(
                permille: slotBinding(\.sampleStartPm),
                modulationPermille: modulationPermille(.start),
                onInteractionBegan: store.cancelCopyMode,
                onValueChanged: { store.showLastChangedControl(name: "START", value: Self.permilleLabel($0)) })
                .oxoPlace(OxoL.Sliders.startTrack)
            OxoMiniKnobLabel(label: "Random").oxoPlace(OxoL.Sliders.randomLabel)
            OxoMiniKnob(
                value: slotBinding(\.randomStartPerc),
                range: 0...100,
                onInteractionBegan: store.cancelCopyMode,
                onValueChanged: { store.showLastChangedControl(name: "RANDOM START", value: "\($0)") },
                onDoubleTap: {
                    store.resetSelectedSlotValueToDefault(\.randomStartPerc)
                    store.showLastChangedControl(name: "RANDOM START", value: "\(store.selectedSlot.randomStartPerc)")
                })
                .oxoPlace(OxoL.Sliders.randomKnob)

            sliderLabel("END", dimmed: false).oxoPlace(OxoL.Sliders.endLabel, .leading)
            OxoHSlider(
                permille: slotBinding(\.sampleEndPm),
                modulationPermille: modulationPermille(.end),
                onInteractionBegan: store.cancelCopyMode,
                onValueChanged: { store.showLastChangedControl(name: "END", value: Self.permilleLabel($0)) })
                .oxoPlace(OxoL.Sliders.endTrack)
            OxoSliderActionButton(
                label: store.selectedSlot.loopMode.buttonLabel,
                isActiveMode: !loopOff,
                modulatedLabel: store.selectedSlotModulatedLoopMode()?.buttonLabel) {
                // Label + border + the dimmed LOOP row all flip together: no
                // implicit animation, or the toggle looks like it lags.
                withoutAnimation {
                    store.cycleSelectedLoopMode()
                }
            }
            .oxoPlace(OxoL.Sliders.loopModeButton)

            sliderLabel("LOOP", dimmed: loopOff).oxoPlace(OxoL.Sliders.loopLabel, .leading)
            OxoHSlider(
                permille: slotBinding(\.sampleLoopPm),
                dimmed: loopOff,
                modulationPermille: modulationPermille(.loop),
                onInteractionBegan: store.cancelCopyMode,
                onValueChanged: { store.showLastChangedControl(name: "LOOP", value: Self.permilleLabel($0)) })
                .oxoPlace(OxoL.Sliders.loopTrack)
            OxoMiniKnobLabel(label: "X-fade", dimmed: loopOff).oxoPlace(OxoL.Sliders.xfadeLabel)
            OxoMiniKnob(
                value: slotBinding(\.loopCrossfadePerc), range: 0...100, dimmed: loopOff,
                onInteractionBegan: store.cancelCopyMode,
                onValueChanged: { store.showLastChangedControl(name: "X-FADE", value: "\($0)") },
                onDoubleTap: {
                    store.resetSelectedSlotValueToDefault(\.loopCrossfadePerc)
                    store.showLastChangedControl(name: "X-FADE", value: "\(store.selectedSlot.loopCrossfadePerc)")
                })
                .oxoPlace(OxoL.Sliders.xfadeKnob)
        }
    }

    private static func permilleLabel(_ pm: Int) -> String {
        String(format: "%.1f%%", Double(pm) / 10)
    }

    /// The sliders are permille (0...1000) while a control lane step is
    /// -50...+50 percent of the range, hence the x10.
    private func modulationPermille(_ target: ControlTarget) -> Int {
        store.selectedSlotControlModulation(target) * 10
    }

    private func sliderLabel(_ text: String, dimmed: Bool) -> some View {
        Text(text)
            .font(.system(size: 8.9, weight: .bold))
            .kerning(0.7)
            .foregroundStyle(OxoTheme.sliderLabel)
            .opacity(dimmed ? 0.2 : 1)
    }

    private func slotBinding<T>(_ keyPath: WritableKeyPath<SampleSlot, T>) -> Binding<T> {
        Binding(
            get: { store.preset.slot[keyPath: keyPath] },
            set: { newValue in store.editSelectedSlot { $0[keyPath: keyPath] = newValue } })
    }
}

// MARK: - Controls row (MIDI / TUNE / LFO / FILTER / SHAPE / OUTPUT)

private struct OxoControlsRow: View {
    @Bindable var store: SampleStore

    var body: some View {
        ZStack(alignment: .topLeading) {
            tuneGroup
            OxoGroupLabel(label: "LFO").oxoPlace(OxoL.Controls.lfoLabel)
            knob("SPEED", \.lfoRate, .lfoRate, 0...100, .speed, OxoL.Controls.speedKnob)
            lfoTargetToggle.oxoPlace(OxoL.Controls.lfoTargetToggle)
            knob("DEPTH", \.lfoDepth, .lfoDepth, 0...100, .depth, OxoL.Controls.depthKnob)

            OxoGroupLabel(label: "FILTER").oxoPlace(OxoL.Controls.filterLabel)
            filterBypassToggle.oxoPlace(OxoL.Controls.filterBypassToggle)
            // FILTER OFF: the whole section dims (still editable, the values
            // are kept for when it comes back).
            Group {
                knob("HPF", \.filterHpf, .filterHpf, 0...100, .hpf, OxoL.Controls.hpfKnob, modTarget: .hpf)
                knob("GAIN", \.filterGain, .filterGain, 0...100, .gain, OxoL.Controls.gainKnob)
                lpfSlopeToggle.oxoPlace(OxoL.Controls.lpfSlopeToggle)
                if SimpleFeatures.showsVelocityMiniKnobs {
                    // VEL > ENV feeds whichever envelope the ENV label picked.
                    let velName = "VEL > \(store.selectedSlot.filterEnvSource.label)"
                    multiMiniKnob(\.filterVelToEnv, .filterVelToEnv, name: velName)
                        .oxoTooltip(OxoHelpTip.velocityToEnv, optional: true)
                        .oxoPlace(OxoL.Controls.envVelKnob)
                }
                knob("LPF", \.filterLpf, .filterLpf, 0...SampleSlot.filterFineMax, .lpf, OxoL.Controls.lpfKnob, modTarget: .lpf, fine: true)
                knob("RES", \.filterLpfReso, .filterLpfReso, 0...100, .res, OxoL.Controls.resoKnob)
                // TEMP debug: ladder bass compensation 0 (pure ladder) .. 100 (kLadderBassCompAmount).
                multiMiniKnob(\.filterBassComp, .filterBassComp, name: "BASS COMP")
                    .opacity(store.selectedSlot.filterLpfSlopeDb == SampleSlot.lpfSlopeBp ? 0.35 : 1)
                    .oxoTooltip(OxoHelpTip.bassCompensation, optional: true)
                    .oxoPlace(OxoL.Controls.bassCompKnob)
                multiMiniKnob(\.filterKeyToLpf, .filterKeyToLpf, name: "KEY > LPF")
                    .oxoTooltip(OxoHelpTip.lpfKeyTracking, optional: true)
                    .oxoPlace(OxoL.Controls.lpfKeyKnob)
                knob(store.selectedSlot.filterEnvSource.label, \.filterEnv, .filterEnv, 0...SampleSlot.filterFineMax,
                     .env, OxoL.Controls.envKnob, fine: true, labelUnderlined: true)
                envSourceToggle.oxoPlace(OxoL.Controls.envSourceLabel)
            }
            .oxoLayerOpacity(store.selectedSlot.filterBypass ? 0.45 : 1)

            // The group title is the ENV / ONE-SHOT switch (OXO DRUMS).
            OxoGroupLabel(label: store.selectedSlot.oneShot ? "ONE-SHOT" : "ENV", underlined: true)
                .oxoPlace(OxoL.Controls.shapeLabel)
            oneShotToggle.oxoPlace(OxoL.Controls.shapeLabel)
            env2MiniKnob("ENV2 ATTACK", \.env2Attack, .env2Attack, OxoL.Controls.env2AttackKnob, tip: OxoHelpTip.env2Attack)
            env2MiniKnob("ENV2 DECAY", \.env2Decay, .env2Decay, OxoL.Controls.env2DecayKnob, tip: OxoHelpTip.env2Decay)
            env2MiniKnob("ENV2 SUSTAIN", \.env2Sustain, .env2Sustain, OxoL.Controls.env2SustainKnob, tip: OxoHelpTip.env2Sustain)
            // ONE-SHOT: ENV2 is never released (the voice ends with the sample).
            env2MiniKnob("ENV2 RELEASE", \.env2Release, .env2Release, OxoL.Controls.env2ReleaseKnob, tip: OxoHelpTip.env2Release,
                         inert: store.selectedSlot.oneShot)
            // ENV1 = the amp ADSR: the readout names it, the dial labels stay short.
            // ONE-SHOT takes it out of the path: the section dims (still
            // editable, the values are kept for when ENV comes back).
            Group {
                knob("ATTACK", \.envAttack, .envAttack, 0...100, .attack, OxoL.Controls.attackKnob, modTarget: .attack, readoutName: "ENV1 ATTACK")
                knob("DECAY", \.envDecay, .envDecay, 0...100, .decay, OxoL.Controls.decayKnob, modTarget: .decay, readoutName: "ENV1 DECAY")
                knob("SUSTAIN", \.envSustain, .envSustain, 0...100, .sustain, OxoL.Controls.sustainKnob, readoutName: "ENV1 SUSTAIN")
                knob("RELEASE", \.envRelease, .envRelease, 0...100, .release, OxoL.Controls.releaseKnob, modTarget: .release, readoutName: "ENV1 RELEASE")
            }
            .oxoLayerOpacity(store.selectedSlot.oneShot ? 0.45 : 1)

            OxoGroupLabel(label: "OUTPUT").oxoPlace(OxoL.Controls.outputLabel)
            chorusToggle.oxoPlace(OxoL.Controls.chorusToggle)
            knob("SPREAD", \.outputSpread, .outputSpread, -50...50, .spread, OxoL.Controls.spreadKnob)
            knob("PAN", \.outputPan, .outputPan, 0...100, .pan, OxoL.Controls.panKnob, modTarget: .pan)
            // SAMPLE DELAY, no label: the readout says what it is. The knob
            // drives a position, the cubic law turns it into samples.
            let multi = store.isMultiPadEditing
            OxoMiniKnob(
                value: sampleDelayKnobBinding,
                range: SampleSlot.sampleDelayKnobRange,
                onInteractionBegan: store.cancelCopyMode,
                onValueChanged: { _ in
                    store.showLastChangedControl(name: "SAMPLE DELAY",
                                                 value: Self.sampleDelayLabel(store.selectedSlot.outputSampleDelay))
                },
                onDoubleTap: {
                    if store.isMultiPadEditing {
                        store.preset.slot.outputSampleDelay = 0
                        store.applyMultiPadParam(.outputSampleDelay, mode: .absolute, value: 0)
                    } else {
                        store.resetSelectedSlotValueToDefault(\.outputSampleDelay)
                    }
                    store.showLastChangedControl(name: "SAMPLE DELAY",
                                                 value: Self.sampleDelayLabel(store.selectedSlot.outputSampleDelay))
                },
                onDragBegan: multi ? { store.beginMultiPadParamGesture() } : nil,
                onDragDelta: multi ? { store.applyMultiPadParam(.outputSampleDelay, mode: .relativeFromGesture, value: $0) } : nil,
                onDragEnded: multi ? { store.endMultiPadParamGesture() } : nil,
                onWheelDelta: multi ? { store.applyMultiPadParam(.outputSampleDelay, mode: .relativeNudge, value: $0) } : nil)
                .oxoTooltip(OxoHelpTip.sampleDelay, optional: true)
                .oxoPlace(OxoL.Controls.sampleDelayKnob)
            if SimpleFeatures.showsVelocityMiniKnobs {
                multiMiniKnob(\.velToLevel, .velToLevel, name: "VEL > LEVEL")
                    .oxoTooltip(OxoHelpTip.velocityToLevel, optional: true)
                    .oxoPlace(OxoL.Controls.levelVelKnob)
            }
            knob("LEVEL", \.outputLevel, .outputLevel, 0...100, .level, OxoL.Controls.levelKnob, modTarget: .level)
        }
    }

    // MULTI: per-slot MIDI channel. SINGLE: per-slot trigger key (the 2-digit
    // display clamps to 1..99, like the prototype).
    private var midiGroup: some View {
        ZStack(alignment: .topLeading) {
            OxoGroupLabel(label: "MIDI").oxoPlace(OxoL.Controls.midiLabel)
            Group {
                if store.preset.mode == .multi {
                    OxoSegDisplay(
                        value: slotBinding(\.channel), range: 1...16, big: true,
                        onInteractionBegan: store.cancelCopyMode,
                        onValueChanged: { store.showLastChangedControl(name: "MIDI CHANNEL", value: "\($0)") },
                        onDoubleTap: {
                            store.resetSelectedSlotValueToDefault(\.channel)
                            store.showLastChangedControl(name: "MIDI CHANNEL", value: "\(store.selectedSlot.channel)")
                        })
                } else {
                    OxoSegDisplay(
                        value: clampedKeyBinding, range: 1...99, big: true,
                        onInteractionBegan: store.cancelCopyMode,
                        onValueChanged: { store.showLastChangedControl(name: "MIDI KEY", value: "\($0)") },
                        onDoubleTap: {
                            store.resetSelectedSlotValueToDefault(\.key)
                            store.showLastChangedControl(name: "MIDI KEY", value: "\(store.selectedSlot.key.clamped(to: 1...99))")
                        })
                }
            }
            .oxoPlace(OxoL.Controls.midiSeg)
            controlLabel(
                store.preset.mode == .multi
                    ? "CHANNEL"
                    : "KEY (\(midiNoteName(store.selectedSlot.key.clamped(to: 1...99))))")
                .oxoPlace(OxoL.Controls.midiSegLabel)
            OxoMSButton(
                label: "MUTE", isActive: store.selectedSlot.mute,
                activeColor: OxoTheme.muteActive) {
                withoutAnimation { store.editSelectedSlot { $0.mute.toggle() } }
            }
            .oxoPlace(OxoL.Controls.muteButton)
            OxoMSButton(
                label: "SOLO", isActive: store.selectedSlot.solo,
                activeColor: OxoTheme.soloActive) {
                withoutAnimation { store.editSelectedSlot { $0.solo.toggle() } }
            }
            .oxoPlace(OxoL.Controls.soloButton)
        }
    }

    private var tuneGroup: some View {
        // SINGLE (drum-pad) mode ignores ROOT: the display mirrors the trigger
        // KEY, dimmed and non-interactive. rootKey stays in the preset untouched.
        let rootDisabled = store.preset.mode == .single
        return ZStack(alignment: .topLeading) {
            OxoGroupLabel(label: "TUNE").oxoPlace(OxoL.Controls.tuneLabel)
            controlLabel("ROOT").oxoPlace(OxoL.Controls.rootLabel)
            OxoSegDisplay(
                value: rootDisabled
                    ? .constant(store.selectedSlot.key.clamped(to: 1...99))
                    : slotBinding(\.rootKey),
                range: 1...99,
                onInteractionBegan: store.cancelCopyMode,
                onValueChanged: { store.showLastChangedControl(name: "ROOT", value: "\($0)") },
                onDoubleTap: {
                    store.resetSelectedSlotValueToDefault(\.rootKey)
                    store.showLastChangedControl(name: "ROOT", value: "\(store.selectedSlot.rootKey)")
                })
                .opacity(rootDisabled ? 0.35 : 1)
                .allowsHitTesting(!rootDisabled)
                .oxoPlace(OxoL.Controls.rootSeg)
            synthVoiceModeToggle.oxoPlace(OxoL.Controls.voiceModeToggle)
            // Portamento only does anything on a MONO slot: glide needs one voice
            // (Drums pads: LEGATO steps + the PITCH lane). The engine gates it
            // on mono too, so on a POLY slot the knob is hidden, not just dimmed.
            if SimpleFeatures.showsPortamentoKnob, store.selectedSlot.synthVoiceMode == .mono {
                multiMiniKnob(\.portamentoTime, .portamento, name: "PORTAMENTO")
                    .oxoTooltip(OxoHelpTip.portamento, optional: true)
                    .oxoPlace(OxoL.Controls.portamentoKnob)
            }
            // POLY: the same spot holds the voice count (4 / 6 / 8).
            if SimpleFeatures.showsPolyVoiceCount, store.selectedSlot.synthVoiceMode == .poly {
                voiceCountToggle.oxoPlace(OxoL.Controls.voiceCountToggle)
            }
            knob("OCTAVE", \.octave, .octave, -2...2, .octave, OxoL.Controls.octaveKnob, markerCount: 5)
            knob("COARSE", \.coarse, .coarse, -12...12, .coarse, OxoL.Controls.coarseKnob)
            knob("FINE", \.fine, .fine, -50...50, .fine, OxoL.Controls.fineKnob, modTarget: .fine)
            // ANALOG: how much of the VOICE TUNING table (top-bar fork chip)
            // this preset hears. 0 = the transparent path.
            multiMiniKnob(\.analog, .analog, name: "ANALOG")
                .oxoTooltip(OxoHelpTip.analog, optional: true)
                .oxoPlace(OxoL.Controls.analogKnob)
        }
    }

    private func multiSlotBinding(_ keyPath: WritableKeyPath<SampleSlot, Int>) -> Binding<Int> {
        Binding(
            get: { store.preset.slot[keyPath: keyPath] },
            set: { newValue in
                if store.isMultiPadEditing { store.preset.slot[keyPath: keyPath] = newValue }
                else { store.editSelectedSlot { $0[keyPath: keyPath] = newValue } }
            })
    }

    private func multiMiniKnob(
        _ keyPath: WritableKeyPath<SampleSlot, Int>, _ param: DrumsPadParam,
        name: String, dimmed: Bool = false
    ) -> some View {
        let multi = store.isMultiPadEditing
        return OxoMiniKnob(
            value: multiSlotBinding(keyPath),
            range: 0...100,
            dimmed: dimmed,
            onInteractionBegan: store.cancelCopyMode,
            onValueChanged: { store.showLastChangedControl(name: name, value: "\($0)") },
            onDoubleTap: {
                if store.isMultiPadEditing {
                    let def = store.selectedSlotDefaultValue(keyPath)
                    store.preset.slot[keyPath: keyPath] = def
                    store.applyMultiPadParam(param, mode: .absolute, value: def)
                } else {
                    store.resetSelectedSlotValueToDefault(keyPath)
                }
                store.showLastChangedControl(name: name, value: "\(store.selectedSlot[keyPath: keyPath])")
            },
            onDragBegan: multi ? { store.beginMultiPadParamGesture() } : nil,
            onDragDelta: multi ? { store.applyMultiPadParam(param, mode: .relativeFromGesture, value: $0) } : nil,
            onDragEnded: multi ? { store.endMultiPadParamGesture() } : nil,
            onWheelDelta: multi ? { store.applyMultiPadParam(param, mode: .relativeNudge, value: $0) } : nil)
    }

    private func knob(
        _ label: String, _ keyPath: WritableKeyPath<SampleSlot, Int>, _ param: DrumsPadParam,
        _ range: ClosedRange<Int>, _ themed: OxoThemedKnob, _ rect: OxoRect,
        markerCount: Int = 11,
        modTarget: ControlTarget = .off,
        fine: Bool = false,
        readoutName: String? = nil,
        labelUnderlined: Bool = false
    ) -> some View {
        // `fine`: the field is x10 knob units (LPF, ENV > LPF); the readout
        // shows one decimal and a control-lane step is 10 field units.
        let readout: (Int) -> String = fine ? { Self.fineLabel($0) } : { "\($0)" }
        let name = readoutName ?? label
        let multi = store.isMultiPadEditing
        return OxoKnob(
            label: label,
            value: multiSlotBinding(keyPath),
            range: range,
            color: store.knobTheme.body(for: themed),
            pointerColor: store.knobTheme.dial(for: themed),
            markerCount: markerCount,
            modulation: store.selectedSlotControlModulation(modTarget) * (fine ? SampleSlot.filterFineScale : 1),
            onInteractionBegan: store.cancelCopyMode,
            onValueChanged: { store.showLastChangedControl(name: name, value: readout($0)) },
            onDoubleTap: {
                if store.isMultiPadEditing {
                    let def = store.selectedSlotDefaultValue(keyPath)
                    store.preset.slot[keyPath: keyPath] = def
                    store.applyMultiPadParam(param, mode: .absolute, value: def)
                } else {
                    store.resetSelectedSlotValueToDefault(keyPath)
                }
                store.showLastChangedControl(name: name, value: readout(store.selectedSlot[keyPath: keyPath]))
            },
            onDragBegan: multi ? { store.beginMultiPadParamGesture() } : nil,
            onDragDelta: multi ? { store.applyMultiPadParam(param, mode: .relativeFromGesture, value: $0) } : nil,
            onDragEnded: multi ? { store.endMultiPadParamGesture() } : nil,
            onWheelDelta: multi ? { store.applyMultiPadParam(param, mode: .relativeNudge, value: $0) } : nil,
            labelUnderlined: labelUnderlined)
            .oxoPlace(rect)
    }

    /// ENV2 stage mini knob (over the ENV1 stage it mirrors). Dim while the
    /// ENV amount knob follows ENV1 (still editable, like X-fade with LOOP OFF).
    private func env2MiniKnob(
        _ name: String, _ keyPath: WritableKeyPath<SampleSlot, Int>, _ param: DrumsPadParam,
        _ rect: OxoRect, tip: String, inert: Bool = false
    ) -> some View {
        multiMiniKnob(keyPath, param, name: name, dimmed: inert || store.selectedSlot.filterEnvSource == .env1)
            .oxoTooltip(tip, optional: true)
            .oxoPlace(rect)
    }

    /// The filter ENV amount knob's LABEL is the source switch: a tap cycles
    /// ENV1 (amp ADSR) -> ENV2 -> -ENV2 (ENV2 inverted). Transparent over the
    /// knob's own label, which already reads the current source.
    private var envSourceToggle: some View {
        Button {
            store.cancelCopyMode()
            let next = store.selectedSlot.filterEnvSource.next
            withoutAnimation {
                if store.isMultiPadEditing {
                    store.preset.slot.filterEnvSource = next
                    store.applyMultiPadParam(.filterEnvSource, mode: .absolute, value: Int(next.engineValue))
                } else {
                    store.editSelectedSlot { $0.filterEnvSource = next }
                }
            }
            store.showLastChangedControl(name: "FILTER ENV", value: next.label)
        } label: {
            Color.clear.contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
    }

    /// The ENV group title is the ONE-SHOT switch: a tap toggles the pad
    /// between the amp ADSR and a play-to-the-end hit. Transparent over the
    /// title, which already reads the current mode.
    private var oneShotToggle: some View {
        Button {
            store.cancelCopyMode()
            let next = !store.selectedSlot.oneShot
            withoutAnimation {
                if store.isMultiPadEditing {
                    store.preset.slot.oneShot = next
                    store.applyMultiPadParam(.oneShot, mode: .absolute, value: next ? 1 : 0)
                } else {
                    store.editSelectedSlot { $0.oneShot = next }
                }
            }
            store.showLastChangedControl(name: "ENV MODE", value: next ? "ONE-SHOT" : "ENV")
        } label: {
            Color.clear.contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
    }

    private static func fineLabel(_ fine: Int) -> String {
        String(format: "%.1f", Double(fine) / Double(SampleSlot.filterFineScale))
    }

    // Cycles PITCH -> LPF -> LOOP -> PD -> POS. LOOP is slot-level and only driven
    // in FREE phase mode (the engine leaves it inert in TRIG, which is per-voice),
    // so the label dims — but stays tappable — when LOOP meets TRIG. POS only
    // joins the cycle while the POSITION slider is shown (a wave grid exists);
    // a preset that arrives on POS without one dims the same way.
    private var lfoTargetToggle: some View {
        let hasWaveGrid = store.selectedSlot.waveCount > 0
        let inert = (store.selectedSlot.lfoTarget == .loop &&
            store.selectedSlot.lfoPhaseMode == .trig) ||
            (store.selectedSlot.lfoTarget == .position && !hasWaveGrid)
        return Button {
            store.cancelCopyMode()
            let next: LfoTarget
            switch store.selectedSlot.lfoTarget {
            case .pitch: next = .lpf
            case .lpf: next = .loop
            case .loop: next = .phaseDistortion
            case .phaseDistortion: next = hasWaveGrid ? .position : .pitch
            case .position: next = .pitch
            }
            withoutAnimation {
                if store.isMultiPadEditing {
                    store.preset.slot.lfoTarget = next
                    store.applyMultiPadParam(.lfoTarget, mode: .absolute, value: Int(next.engineValue))
                } else {
                    store.editSelectedSlot { $0.lfoTarget = next }
                }
            }
            store.showLastChangedControl(name: "LFO TARGET", value: Self.lfoTargetLabel(next))
        } label: {
            chipLabel(Self.lfoTargetLabel(store.selectedSlot.lfoTarget), textOpacity: inert ? 0.35 : 1)
        }
        .buttonStyle(OxoInstantButtonStyle())
    }

    /// The small themed chip chrome (MONO / PITCH / ON).
    private func chipLabel(_ text: String, textOpacity: Double = 1) -> some View {
        let theme = store.knobTheme
        return Text(text)
            .font(.system(size: 7.2, weight: .semibold))
            .kerning(0.7)
            .foregroundStyle(theme.color(.chipText).opacity(textOpacity))
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .background(theme.color(.chipBg))
            .overlay(
                RoundedRectangle(cornerRadius: 1.8)
                    .strokeBorder(theme.color(.chipBorder), lineWidth: 1))
            .clipShape(RoundedRectangle(cornerRadius: 1.8))
    }

    private static func lfoTargetLabel(_ target: LfoTarget) -> String {
        switch target {
        case .pitch: return "PITCH"
        case .lpf: return "LPF"
        case .loop: return "LOOP"
        case .phaseDistortion: return "PD"
        case .position: return "POS"
        }
    }

    // Whole FILTER section in or out of the voice path (over HPF). Same chip
    // as POLY/MONO; the engine crossfades the switch so it is click-free on
    // ringing voices, and OFF costs no filter CPU at all.
    private var filterBypassToggle: some View {
        Button {
            store.cancelCopyMode()
            let next = !store.selectedSlot.filterBypass
            withoutAnimation {
                if store.isMultiPadEditing {
                    store.preset.slot.filterBypass = next
                    store.applyMultiPadParam(.filterBypass, mode: .absolute, value: next ? 1 : 0)
                } else {
                    store.editSelectedSlot { $0.filterBypass = next }
                }
            }
            store.showLastChangedControl(name: "FILTER", value: next ? "OFF" : "ON")
        } label: {
            chipLabel(store.selectedSlot.filterBypass ? "OFF" : "ON", textOpacity: store.selectedSlot.filterBypass ? 0.35 : 1)
        }
        .buttonStyle(OxoInstantButtonStyle())
    }

    // LPF slope / filter type (over GAIN): tap cycles 24 -> 18 -> 12 -> BP.
    // Engine side it is only the ladder's output tap, so the switch is click-free.
    private var lpfSlopeToggle: some View {
        let slope = store.selectedSlot.filterLpfSlopeDb
        return Button {
            store.cancelCopyMode()
            let options = SampleSlot.lpfSlopeOptions
            let next = options[((options.firstIndex(of: slope) ?? 0) + 1) % options.count]
            withoutAnimation {
                if store.isMultiPadEditing {
                    store.preset.slot.filterLpfSlopeDb = next
                    store.applyMultiPadParam(.filterLpfSlopeDb, mode: .absolute, value: next)
                } else {
                    store.editSelectedSlot { $0.filterLpfSlopeDb = next }
                }
            }
            store.showLastChangedControl(name: "FILTER TYPE", value: SampleSlot.lpfSlopeReadout(next))
        } label: {
            chipLabel(SampleSlot.lpfSlopeChipLabel(slope))
        }
        .buttonStyle(OxoInstantButtonStyle())
    }

    // POLY voice count (over COARSE, where PORTAMENTO sits when MONO): tap
    // cycles 4 -> 6 -> 8 -> 4. Fewer voices = earlier stealing = fewer
    // release tails rendering, i.e. less CPU on long pads.
    private var voiceCountToggle: some View {
        let count = store.selectedSlot.polyVoiceCount
        return Button {
            store.cancelCopyMode()
            let options = SampleSlot.polyVoiceCountOptions
            let index = options.firstIndex(of: count) ?? 1
            let next = options[(index + 1) % options.count]
            withoutAnimation {
                store.editSelectedSlot { $0.polyVoiceCount = next }
            }
            store.showLastChangedControl(name: "VOICES", value: "\(next)")
        } label: {
            chipLabel("\(count) v.")
        }
        .buttonStyle(OxoInstantButtonStyle())
    }

    private static func sampleDelayLabel(_ samples: Int) -> String {
        SampleSlot.sampleDelayLabel(samples)
    }

    /// Knob position <-> stored samples through the cubic law. Several
    /// positions round to the same sample count near 0, so the setter only
    /// edits (undo step + engine push) when the samples actually change.
    private var sampleDelayKnobBinding: Binding<Int> {
        Binding(
            get: { SampleSlot.sampleDelayKnobPosition(samples: store.selectedSlot.outputSampleDelay) },
            set: { position in
                let samples = SampleSlot.sampleDelaySamples(knobPosition: position)
                guard samples != store.selectedSlot.outputSampleDelay else { return }
                if store.isMultiPadEditing { store.preset.slot.outputSampleDelay = samples }
                else { store.editSelectedSlot { $0.outputSampleDelay = samples } }
            })
    }

    // Per-slot polyphony: tap flips POLY <-> MONO (sits over OCTAVE, since it
    // is what makes PORTAMENTO next to it meaningful).
    private var synthVoiceModeToggle: some View {
        Button {
            store.cancelCopyMode()
            let next: SynthVoiceMode = store.selectedSlot.synthVoiceMode == .poly ? .mono : .poly
            withoutAnimation {
                if store.isMultiPadEditing {
                    store.preset.slot.synthVoiceMode = next
                    store.applyMultiPadParam(.synthVoiceMode, mode: .absolute, value: Int(next.engineValue))
                } else {
                    store.editSelectedSlot { $0.synthVoiceMode = next }
                }
            }
            store.showLastChangedControl(name: "VOICE MODE", value: SimpleFeatures.voiceModeLabel(next))
        } label: {
            chipLabel(SimpleFeatures.voiceModeLabel(store.selectedSlot.synthVoiceMode))
        }
        .buttonStyle(OxoInstantButtonStyle())
    }

    // JUNO-60 chorus on the slot output (over SPREAD): tap cycles
    // OFF -> I -> II -> OFF. Dim while OFF.
    private var chorusToggle: some View {
        let mode = store.selectedSlot.chorusMode
        return Button {
            store.cancelCopyMode()
            let next = (mode + 1) % 3
            withoutAnimation {
                if store.isMultiPadEditing {
                    store.preset.slot.chorusMode = next
                    store.applyMultiPadParam(.chorusMode, mode: .absolute, value: next)
                } else {
                    store.editSelectedSlot { $0.chorusMode = next }
                }
            }
            store.showLastChangedControl(name: "CHORUS", value: Self.chorusModeLabel(next))
        } label: {
            chipLabel(mode == 0 ? "CHORUS" : "CHR \(Self.chorusModeLabel(mode))", textOpacity: mode == 0 ? 0.35 : 1)
        }
        .buttonStyle(OxoInstantButtonStyle())
    }

    private static func chorusModeLabel(_ mode: Int) -> String {
        switch mode {
        case 1: return "I"
        case 2: return "II"
        default: return "OFF"
        }
    }

    private var lfoPhaseToggle: some View {
        Button {
            store.cancelCopyMode()
            let next: LfoPhaseMode = store.selectedSlot.lfoPhaseMode == .trig ? .free : .trig
            withoutAnimation {
                store.editSelectedSlot { $0.lfoPhaseMode = next }
            }
            store.showLastChangedControl(name: "LFO MODE", value: next == .free ? "FREE" : "RETRIG")
        } label: {
            Text(store.selectedSlot.lfoPhaseMode == .free ? "FREE" : "RETRIG")
                .font(.system(size: 7.2, weight: .semibold))
                .kerning(0.7)
                .foregroundStyle(OxoTheme.muted)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(OxoTheme.step)
                .overlay(
                    RoundedRectangle(cornerRadius: 1.8)
                        .strokeBorder(OxoTheme.muted.opacity(0.38), lineWidth: 1))
                .clipShape(RoundedRectangle(cornerRadius: 1.8))
        }
        .buttonStyle(OxoInstantButtonStyle())
    }

    private func controlLabel(_ text: String) -> some View {
        Text(text)
            .font(.system(size: 7.9, weight: .semibold))
            .kerning(0.9)
            .foregroundStyle(store.knobTheme.color(.knobLabel))
            .fixedSize()
    }

    // Model keys are 0..127, but the 2-digit display edits within 1..99
    // (prototype behavior).
    private var clampedKeyBinding: Binding<Int> {
        Binding(
            get: { store.selectedSlot.key.clamped(to: 1...99) },
            set: { newValue in store.editSelectedSlot { $0.key = newValue } })
    }

    private func slotBinding<T>(_ keyPath: WritableKeyPath<SampleSlot, T>) -> Binding<T> {
        Binding(
            get: { store.preset.slot[keyPath: keyPath] },
            set: { newValue in store.editSelectedSlot { $0[keyPath: keyPath] = newValue } })
    }
}

// MARK: - Outlined model label (CSS .sample-model-label, double outline)

/// Dim play triangle left of the SAMPLE label: the only hint that pressing the
/// title auditions the selected slot (users were not discovering it).
private struct OxoSimplePreviewGlyph: View {
    let color: Color

    var body: some View {
        GeometryReader { proxy in
            let w = proxy.size.width
            let h = proxy.size.height
            Path { p in
                p.move(to: CGPoint(x: 0, y: 0))
                p.addLine(to: CGPoint(x: w, y: h / 2))
                p.addLine(to: CGPoint(x: 0, y: h))
                p.closeSubpath()
            }
            .fill(color)
        }
    }
}

/// The plate, stroked from the CoreText GLYPH PATH — no UILabel/NSTextField.
///
/// Both label classes draw with `.byClipping` and are sized by SwiftUI's
/// measurement of a UI/NSViewRepresentable; whenever that measurement came out
/// short of the drawn glyphs the slot digit silently vanished. It survived a
/// trailing bleed, a `usesSingleLineMode` detour, right-anchoring the plate and
/// finally an explicitly MEASURED frame — the mac VST3 still clipped inside a
/// host window. A path cannot: we measure the very thing we draw, and this is
/// also what the Windows editor does (`winui::ModelTitle`, `createTextPath`),
/// so all three platforms now render the plate the same way.
private struct OxoOutlinedModelLabel: View {
    let text: String
    let fontSize: CGFloat
    var outerStroke: Color = OxoTheme.modelLabelStroke.opacity(0.45)
    var innerStroke: Color = OxoTheme.modelLabelStroke.opacity(0.28)
    /// Room for the 1.5 stroke, which paints beyond the glyph advance.
    private let trailingBleed: CGFloat = 6

    var body: some View {
        let glyphs = OxoModelLabelGlyphs(text: text, fontSize: fontSize,
                                         trailingBleed: trailingBleed)
        Canvas { context, _ in
            context.stroke(glyphs.path, with: .color(outerStroke),
                           style: StrokeStyle(lineWidth: 1.5))
            context.stroke(glyphs.path, with: .color(innerStroke),
                           style: StrokeStyle(lineWidth: 0.8))
        }
        .frame(width: glyphs.size.width, height: glyphs.size.height)
    }
}

/// Glyph path + box of one plate string, laid out exactly like the label it
/// replaces so nothing moves: glyph origin at x = 0, baseline at the font's
/// ascent, box = ascent + descent tall and the advance + `trailingBleed` wide
/// (`.kern` is the design's letter spacing, `fontSize * 0.07`).
private struct OxoModelLabelGlyphs {
    let path: Path
    let size: CGSize

    init(text: String, fontSize: CGFloat, trailingBleed: CGFloat) {
        OxoTheme.registerFonts()
        let font = CTFontCreateWithName("Michroma" as CFString, fontSize, nil)
        let line = CTLineCreateWithAttributedString(NSAttributedString(
            string: text,
            attributes: [
                kCTFontAttributeName as NSAttributedString.Key: font,
                kCTKernAttributeName as NSAttributedString.Key: fontSize * 0.07,
            ]))
        let ascent = CTFontGetAscent(font)
        let descent = CTFontGetDescent(font)
        let advance = CTLineGetTypographicBounds(line, nil, nil, nil)
        let glyphPath = CGMutablePath()
        for run in (CTLineGetGlyphRuns(line) as? [CTRun] ?? []) {
            let count = CTRunGetGlyphCount(run)
            guard count > 0 else { continue }
            var glyphs = [CGGlyph](repeating: 0, count: count)
            var positions = [CGPoint](repeating: .zero, count: count)
            CTRunGetGlyphs(run, CFRangeMake(0, count), &glyphs)
            CTRunGetPositions(run, CFRangeMake(0, count), &positions)
            // One font attribute in, so every run carries it — no need to read
            // the run's own font back out (and no fallback to worry about: the
            // string is ASCII, and a missing Michroma makes CTFontCreateWithName
            // return ONE substitute for the whole line).
            for i in 0..<count {
                guard let glyph = CTFontCreatePathForGlyph(font, glyphs[i], nil) else { continue }
                // CoreText glyph paths are y-up around the baseline; flip them
                // into SwiftUI's y-down box.
                glyphPath.addPath(glyph, transform:
                    CGAffineTransform(translationX: positions[i].x, y: ascent)
                        .scaledBy(x: 1, y: -1))
            }
        }
        path = Path(glyphPath)
        size = CGSize(width: advance.rounded(.up) + trailingBleed,
                      height: (ascent + descent).rounded(.up))
    }
}

// MARK: - Oxo Drums
//
// Appended block, nothing above was restructured: the sampler views are all
// `private` to this file, so the drums canvas reaches them from here and an
// oxo_drums diff still applies to everything before this line.

/// The sampler half as it appears in Oxo Drums: the Oxo Drums 1024x335 canvas,
/// unchanged, minus its dialog layer (see `SamplerDialogLayer`).
struct SamplerPanel: View {
    @Bindable var store: SampleStore

    var body: some View {
        OxoAppView(store: store)
    }
}

/// Every sampler modal, lifted out of `OxoAppView` so Sample's root view can
/// host it over the FULL canvas. Inside the panel a dialog would be centred on
/// the plugin's top third and clipped by the sampler zone.
///
/// Layer order is the parent's: overlays first, then dialogs, dropdown last but
/// one, the standard dialog on top.
struct SamplerDialogLayer: View {
    @Bindable var store: SampleStore
    /// OXO DRUMS iPAD: the audio editor and the EQ fill the SAMPLER ZONE
    /// (`zoneEditors`, hosted in the scrolled column with it); everything
    /// else covers the window (`overlays`). The plug-in shows `all` at once.
    enum Parts { case all, zoneEditors, overlays }
    var parts: Parts = .all

    private var showsZoneEditors: Bool { parts != .overlays }
    private var showsOverlays: Bool { parts != .zoneEditors }

    /// Anything of this layer on screen: the panel's wheel-driven controls
    /// under it must not turn (mac, `OxoWheelGate`); the layer's own
    /// (a dialog's MONITOR bar) keep working through `oxoWheelLayer` 1.
    private var anyPresented: Bool {
        store.isAudioEditorPresented || store.isEqPresented || store.isLoadDialogPresented
            || store.isPresetDialogPresented || store.isSettingsDialogPresented || store.isVoiceTuningPresented
            || store.dropdown != nil || store.isAboutPresented || store.isTipsPresented
            || store.isImportAllDestinationPresented
            || store.dialog != nil
    }

    var body: some View {
        ZStack(alignment: .topLeading) {
            #if !canImport(UIKit)
            OxoWheelGate(active: anyPresented)
                .frame(width: 0, height: 0)
            #endif
            // Full canvas, opaque: replaces the panel while open. Below the
            // standard dialog so an alert can still land on top.
            if showsZoneEditors {
                DeferredDismissal(store.isAudioEditorPresented) {
                    AudioEditorHost(store: store)
                }
                DeferredDismissal(store.isEqPresented) {
                    EqHost(store: store)
                }
            }
            if showsOverlays {
                overlays
            }
        }
        .coordinateSpace(name: OxoDialogLayerSpace)
        .environment(\.oxoWheelLayer, 1)
    }

    @ViewBuilder private var overlays: some View {
        DeferredDismissal(store.isLoadDialogPresented) {
            OxoLoadDialogHost(store: store)
        }
        DeferredDismissal(store.isPresetDialogPresented) {
            OxoPresetDialogHost(store: store)
        }
        // Before the dropdown: its Theme picker opens over it.
        DeferredDismissal(store.isSettingsDialogPresented) {
            SettingsDialogHost(store: store)
        }
        DeferredDismissal(store.isVoiceTuningPresented) {
            VoiceTuningDialogHost(store: store)
        }
        DeferredDismissal(store.dropdown.map { DropdownSnapshot(request: $0, submenu: store.dropdownSubmenu) }) {
            PresetDropdownHost(store: store, request: $0.request, submenu: $0.submenu)
        }
        DeferredDismissal(store.isAboutPresented) {
            AboutHost(store: store)
        }
        DeferredDismissal(store.isTipsPresented) {
            TipsHost(store: store)
        }
        DeferredDismissal(store.isImportAllDestinationPresented) {
            ImportDestinationDialogHost(store: store)
        }
        DeferredDismissal(store.dialog.flatMap { $0.kind == .prompt && $0.prefersFullscreen ? nil : $0 }) {
            DialogHost(store: store, request: $0)
        }
    }
}

/// The dropdown and its side panel, frozen together (see DeferredDismissal).
private struct DropdownSnapshot: Identifiable {
    var request: DropdownRequest
    var submenu: DropdownSubmenuRequest?
    var id: String { "\(request.id)/\(submenu?.id.uuidString ?? "")" }
}

/// `if let value { content(value) }`, except that the content leaves the tree
/// one runloop turn AFTER `value` turns nil, still fed the LAST value (it
/// appears / changes immediately).
///
/// Live and Cubase (mac VST3 and AUv2 alike; Logic is fine): when an overlay
/// is removed INSIDE the click that dismissed it — a dropdown row, a dialog's
/// Close, the dim backdrop — SwiftUI's next mouseDown is still resolved
/// against the vanished overlay and the button under the pointer never
/// fires, so the first click after every menu / dialog needed a second one.
/// Verified 2026-09 with an NSEvent trace: AppKit delivers the click to the
/// hosting view and a root-level gesture sees it, only the hit target is
/// stale. Letting the mouseUp finish before the removal is the whole fix; the
/// one-turn linger is invisible. The hosts take their request as a VALUE (not
/// through the store) so the lingering turn still draws the old overlay.
private struct DeferredDismissal<Value: Identifiable, Content: View>: View {
    let value: Value?
    @ViewBuilder let content: (Value) -> Content
    @State private var lingering: Value?
    @State private var generation = 0

    init(_ value: Value?, @ViewBuilder content: @escaping (Value) -> Content) {
        self.value = value
        self.content = content
    }

    /// `true` while presented: the Bool form for the flag-driven hosts, which
    /// read the store themselves and guard their own optionals.
    init(_ isPresented: Bool, @ViewBuilder content: @escaping () -> Content) where Value == PresentedFlag {
        self.value = isPresented ? PresentedFlag() : nil
        self.content = { _ in content() }
    }

    var body: some View {
        ZStack(alignment: .topLeading) {
            if let shown = value ?? lingering {
                content(shown)
            }
        }
        .onChange(of: value?.id, initial: true) { _, id in
            generation += 1
            if id != nil {
                lingering = value
            } else {
                let token = generation
                DispatchQueue.main.async {
                    if generation == token { lingering = nil }
                }
            }
        }
    }
}

private struct PresentedFlag: Identifiable {
    var id: Bool { true }
}

// MARK: - Audio editor host

/// Oxo Drums's side of the audio editor API: hands the editor the theme's
/// own `audio_editor` palette, sizes its top bar like the plugin's, and
/// feeds it the live voice playheads. Audio flows the other way through the
/// store (`openAudioEditor` / `applyAudioEditorBuffer`).
struct AudioEditorHost: View {
    @Bindable var store: SampleStore
    @Environment(\.oxoTheme) private var theme

    /// The plugin's own top bar geometry (50 pt bar, 28 pt chips): a 22 pt
    /// chip was too small a finger target on the iPad.
    private static let layout = AudioEditorLayout(
        topBarHeight: OxoL.panel.y.rounded(),
        buttonHeight: OxoL.TopBar.menu.h,
        sideMargin: OxoTheme.appSize.width - OxoL.TopBar.menu.maxX)

    /// Audio drop target while the editor is up (the desktop drag destination
    /// asks): everything under the top bar, rulers included, in design points.
    /// OXO DRUMS: the editor (and the EQ) fill the sampler zone only — the
    /// browser, sequencer and pads stay usable around them.
    static let canvasRect = DrumsL.samplerZone
    static let dropZone = OxoRect(
        canvasRect.x, canvasRect.y + layout.topBarHeight, canvasRect.w, canvasRect.h - layout.topBarHeight)

    var body: some View {
        ZStack(alignment: .topLeading) {
            AudioEditorView(model: store.audioEditor, theme: theme.audioEditorTheme, layout: Self.layout)
                .oxoPlace(Self.canvasRect)
            if store.isWaveformDropTargeted {
                RoundedRectangle(cornerRadius: 2)
                    .strokeBorder(store.knobTheme.color(.buttonLitBg), lineWidth: 2)
                    .background(store.knobTheme.color(.buttonLitBg).opacity(0.15))
                    .allowsHitTesting(false)
                    .oxoPlace(Self.dropZone)
            }
        }
        .onAppear { pushPlayheads() }
        .onChange(of: store.voicePlayheads) { pushPlayheads() }
    }

    private func pushPlayheads() {
        store.audioEditor.playheads = store.voicePlayheads.enumerated().map { index, position in
            AudioEditorPlayhead(id: index, frame: Double(position))
        }
    }
}

// MARK: - EQ host

/// Oxo Drums's side of the EQ API: hands the dialog the theme's own `eq`
/// palette, sizes its top bar like the plugin's, and keeps the model in
/// step with the slot when the preset changes under it (the plugin's undo,
/// a preset load). Edits flow the other way through the store (`openEq`).
/// Oxo Drums has ONE insert point (before the sample delay): no insert segments.
struct EqHost: View {
    @Bindable var store: SampleStore
    @Environment(\.oxoTheme) private var theme

    static let layout = EqLayout(
        topBarHeight: OxoL.panel.y.rounded(),
        buttonHeight: OxoL.TopBar.menu.h,
        sideMargin: OxoTheme.appSize.width - OxoL.TopBar.menu.maxX)

    var body: some View {
        EqView(model: store.eqEditor, theme: theme.eqTheme, layout: Self.layout)
            .oxoPlace(AudioEditorHost.canvasRect)
            .onChange(of: store.selectedSlot.eq) { _, eq in store.eqEditor.sync(eq) }
    }
}

/// Named coordinate space of the dialog layer: `DropdownAnchor.frame` rects
/// are measured in it, so a dropdown can hang under a dialog field.
let OxoDialogLayerSpace = "OxoDialogLayerSpace"

/// The unscaled fullscreen name prompt, which `OxoSimpleRootView` puts outside
/// the design space. Same treatment in the drums root.
struct SamplerFullscreenPrompt: View {
    @Bindable var store: SampleStore
    let request: DialogRequest

    var body: some View {
        FullscreenPrompt(store: store, request: request)
    }
}

// MARK: - Import-all destination dialog

/// Asked BEFORE the source-folder picker (see `requestImportAllPresets`):
/// Home, or one new folder for the whole pack. Same backdrop/keyboard
/// placement machinery as `DialogHost`; the panel is deliberately short so it
/// fits the 335pt sequencer-OFF canvas.
private struct ImportDestinationDialogHost: View {
    @Bindable var store: SampleStore
    @StateObject private var keyboard = OxoKeyboardObserver()
    @State private var dialogHeight: CGFloat = 260

    var body: some View {
        GeometryReader { proxy in
            let offsetY = OxoDialogVerticalPlacement.centerOffset(
                availableHeight: proxy.size.height,
                dialogHeight: dialogHeight,
                keyboardHeight: keyboard.height)
            ZStack {
                Color.black.opacity(0.55)
                    .ignoresSafeArea()
                    .onTapGesture { store.cancelImportAllDestination() }
                ImportDestinationDialog(store: store)
                    .background(
                        GeometryReader { dialogGeo in
                            Color.clear.preference(
                                key: StandardDialogHeightPreferenceKey.self,
                                value: dialogGeo.size.height)
                        }
                    )
                    .onPreferenceChange(StandardDialogHeightPreferenceKey.self) { height in
                        guard height > 0 else { return }
                        dialogHeight = height
                    }
                    .offset(y: offsetY)
            }
        }
        .transition(.opacity)
        .animation(.easeOut(duration: 0.2), value: keyboard.height)
    }
}

private struct ImportDestinationDialog: View {
    @Environment(\.oxoTheme) private var theme
    @Bindable var store: SampleStore
    @FocusState private var fieldFocused: Bool

    // EXPLICIT text widths, derived from the panel constants: under Live the
    // hosted mac editor can lay wrapping Texts out at their IDEAL single-line
    // width as if the proposal never arrived (the OxoEllipsizedRowText
    // pathology, here overflowing the panel on both sides while Logic renders
    // the same build fine), so the comments go through OxoWrappedText and
    // nothing in this dialog depends on a width proposal.
    private static let panelWidth: CGFloat = 420
    /// Panel width minus ModalPanel's 18pt padding per side.
    private static let contentWidth: CGFloat = panelWidth - 36
    /// Content minus the 18pt radio circle + 10pt gap of a choice row (the
    /// name field and note share the column through their 28pt leading pad).
    private static let textColumnWidth: CGFloat = contentWidth - 28

    private var isNewFolder: Bool { store.importAllDestinationIsNewFolder }

    var body: some View {
        ModalPanel(width: Self.panelWidth) {
            ModalHeader(title: "Import all presets",
                        onClose: { store.cancelImportAllDestination() })

            VStack(alignment: .leading, spacing: 10) {
                choiceRow(title: "Home",
                          comment: "Presets are imported into your HOME folder. First-level subfolders are created as well.",
                          selected: !isNewFolder) {
                    store.importAllDestinationIsNewFolder = false
                    fieldFocused = false
                }

                choiceRow(title: "New folder",
                          comment: "Presets are imported into a new folder. Presets found in subfolders are flattened into it.",
                          selected: isNewFolder) {
                    store.importAllDestinationIsNewFolder = true
                    DispatchQueue.main.async { fieldFocused = true }
                }

                nameField
                    .padding(.leading, 28)

                if let note = store.importAllNewFolderNote {
                    OxoWrappedText(text: note, width: Self.textColumnWidth,
                                   fontSize: 11)
                        .foregroundStyle(store.importAllNewFolderNoteIsBlocking
                                         ? theme.dialogAccent
                                         : theme.dialogMutedText)
                        .padding(.leading, 28)
                }
            }

            HStack(spacing: 16) {
                Spacer()
                ModalActionButtonLabeled(title: "Cancel", pressHighlight: true) {
                    store.cancelImportAllDestination()
                }
                ModalActionButtonLabeled(title: "OK",
                                         accentFill: true,
                                         enabled: store.canConfirmImportAllDestination) {
                    store.confirmImportAllDestination()
                }
            }
            .padding(.top, 2)
        }
    }

    private var nameField: some View {
        TextField("Folder name", text: $store.importAllNewFolderName)
            .textFieldStyle(.plain)
            .focused($fieldFocused)
            .submitLabel(.done)
            .onSubmit { store.confirmImportAllDestination() }
            .disabled(!isNewFolder)
            .font(.system(size: 14))
            .foregroundStyle(isNewFolder ? theme.dialogText : theme.dialogMutedText)
            .padding(.horizontal, 10)
            .frame(width: Self.textColumnWidth, height: 32)
            .background(theme.dialogFieldBg.opacity(isNewFolder ? 1 : 0.5))
            .overlay(RoundedRectangle(cornerRadius: 4)
                .stroke(theme.dialogBorder.opacity(isNewFolder ? 1 : 0.5), lineWidth: 1))
            .clipShape(RoundedRectangle(cornerRadius: 4))
    }

    private func choiceRow(title: String,
                           comment: String,
                           selected: Bool,
                           action: @escaping () -> Void) -> some View {
        Button(action: action) {
            HStack(alignment: .top, spacing: 10) {
                ZStack {
                    Circle().stroke(theme.dialogBorder, lineWidth: 1)
                    if selected {
                        Circle().fill(theme.dialogAccent).padding(4)
                    }
                }
                .frame(width: 18, height: 18)
                .padding(.top, 1)

                VStack(alignment: .leading, spacing: 3) {
                    Text(title)
                        .font(.system(size: 13, weight: .semibold))
                        .foregroundStyle(theme.dialogText)
                        .frame(width: Self.textColumnWidth, alignment: .leading)
                    OxoWrappedText(text: comment, width: Self.textColumnWidth,
                                   fontSize: 11)
                        .foregroundStyle(theme.dialogMutedText)
                }
            }
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
    }
}

// MARK: - Settings dialog (menu > Settings): knob theme

/// Plugin-wide settings (user preferences shared by every instance): the
/// colour theme (preset picker, Add... a theme file to the user's Themes
/// folder, Delete the user theme on screen).
private struct SettingsDialogHost: View {
    @Bindable var store: SampleStore

    var body: some View {
        GeometryReader { proxy in
            let offsetY = OxoDialogVerticalPlacement.centerOffset(
                availableHeight: proxy.size.height,
                dialogHeight: 250,
                keyboardHeight: 0)
            ZStack {
                Color.black.opacity(0.55)
                    .ignoresSafeArea()
                    .onTapGesture { store.closeSettingsDialog() }
                SettingsDialog(store: store)
                    .offset(y: offsetY)
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .transition(.opacity)
    }
}

private struct SettingsDialog: View {
    @Environment(\.oxoTheme) private var theme
    @Bindable var store: SampleStore
    @State private var themeFieldFrame: CGRect = .zero

    private let themeFieldWidth: CGFloat = 260
    private let buttonWidth: CGFloat = 104

    var body: some View {
        ModalPanel(width: 730) {
            #if os(macOS)
            ModalHeader(title: "Settings", onClose: { store.closeSettingsDialog() })
            tabBar
            // Both tabs laid out, the hidden one transparent: the panel keeps
            // the taller one's size, a tab switch never moves it.
            ZStack(alignment: .topLeading) {
                generalTab
                    .opacity(tab == .general ? 1 : 0)
                    .allowsHitTesting(tab == .general)
                DrumsShortcutsPane()
                    .opacity(tab == .shortcuts ? 1 : 0)
                    .allowsHitTesting(tab == .shortcuts)
            }
            #else
            ModalHeader(title: "Settings", onClose: { store.closeSettingsDialog() })
                .padding(.bottom, 10)
            generalTab
            #endif
        }
        #if os(macOS)
        .onDisappear { DrumsShortcutRecorder.shared.recording = nil }
        #endif
    }

    #if os(macOS)
    private enum Tab: String, CaseIterable {
        case general = "General"
        case shortcuts = "Shortcuts"

        var symbol: String {
            switch self {
            case .general: return "gearshape"
            case .shortcuts: return "keyboard"
            }
        }
    }

    @State private var tab: Tab = .general

    /// Oxo Audio Editor's Settings toolbar: icon over label, the open tab
    /// on a field plate in the accent colour.
    private var tabBar: some View {
        VStack(spacing: 10) {
            HStack(spacing: 6) {
                ForEach(Tab.allCases, id: \.self) { item in
                    let selected = tab == item
                    Button(action: {
                        withoutAnimation {
                            tab = item
                            DrumsShortcutRecorder.shared.recording = nil
                            DrumsShortcutRecorder.shared.notice = nil
                        }
                    }) {
                        VStack(spacing: 3) {
                            Image(systemName: item.symbol)
                                .font(.system(size: 17))
                                .frame(height: 20)
                            Text(item.rawValue)
                                .font(.system(size: 11, weight: .semibold))
                        }
                        .foregroundStyle(selected ? theme.dialogAccent : theme.dialogMutedText)
                        .frame(width: 84, height: 50)
                        .background(RoundedRectangle(cornerRadius: 7).fill(selected ? theme.dialogFieldBg : Color.clear))
                        .overlay(RoundedRectangle(cornerRadius: 7).stroke(selected ? theme.dialogBorder : Color.clear, lineWidth: 1))
                        .contentShape(Rectangle())
                    }
                    .buttonStyle(OxoInstantButtonStyle())
                }
            }
            .frame(maxWidth: .infinity)
            Rectangle()
                .fill(theme.dialogLine)
                .frame(height: 1)
        }
        .padding(.top, -6)
    }
    #endif

    private var generalTab: some View {
        VStack(alignment: .leading, spacing: 14) {
            #if os(macOS)
            // The OPTIONAL tooltips (OxoHelpTips.swift); the iPad has none.
            VStack(alignment: .leading, spacing: 10) {
                settingsCheckbox("Show help tooltips", checked: store.showsHelpTooltips) {
                    store.showsHelpTooltips.toggle()
                }
                if store.hostedSupportsChromeInput {
                    // INPUT CHROME: OFF = no CHROME in the INPUT cycle, no server.
                    HStack(spacing: 0) {
                        settingsCheckbox("Enable recording from Chrome extension",
                                         checked: store.chromeInputEnabled) {
                            store.chromeInputEnabled.toggle()
                        }
                        Text(" (experimental -> [https://github.com/chab/oxo_chrome_extension.git](https://github.com/chab/oxo_chrome_extension.git))")
                            .font(.system(size: 12, weight: .semibold))
                            .foregroundStyle(theme.dialogText)
                            .lineLimit(1)
                            .fixedSize()
                    }
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding(.bottom, 8)
            #endif

            // Label / dropdown / button, then a note spanning the panel.
            // Plain stacks, not a Grid: a wrapping Text in a spanning
            // GridRow reports its one-line width and blows the panel open.
            HStack(spacing: 16) {
                settingsLabel("Theme")
                themeField
                Spacer(minLength: 0)
                ModalActionButtonLabeled(title: "Add...", pressHighlight: true, width: buttonWidth) {
                    store.requestLoadThemeFile()
                }
                // Only a user theme goes: factory themes stay.
                ModalActionButtonLabeled(title: "Delete", enabled: store.deletableKnobTheme != nil,
                                         pressHighlight: true, width: buttonWidth) {
                    store.requestDeleteKnobTheme()
                }
            }
            VStack(alignment: .leading, spacing: 6) {
                Text("Create your own theme on the [theme editor](https://oxo-music.com/products/oxo_drums/theme_editor), save it as a file on your device and add it here.")
                    .font(.system(size: 10.5))
                    .foregroundStyle(theme.dialogMutedText)
                    .fixedSize(horizontal: false, vertical: true)
                if let error = store.settingsThemeErrorText {
                    Text(error)
                        .font(.system(size: 11))
                        .foregroundStyle(theme.dialogAccent)
                        .fixedSize(horizontal: false, vertical: true)
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding(.top, -4)

            #if os(iOS)
            // OXO DRUMS iPAD: the 8 x 2 pads grid's order.
            HStack(spacing: 16) {
                settingsLabel("Pads order")
                ForEach(DrumsPadOrder.allCases, id: \.self) { order in
                    ModalActionButtonLabeled(title: order.label, accentFill: store.padLayoutOrder == order,
                                             width: buttonWidth) {
                        store.padLayoutOrder = order
                    }
                }
                Spacer(minLength: 0)
            }
            .padding(.top, 12)
            Text("Halves: 5-8 over 1-4 (the 4 x 4 grid split in two). Rows: 9-16 over 1-8.")
                .font(.system(size: 10.5))
                .foregroundStyle(theme.dialogMutedText)
                .fixedSize(horizontal: false, vertical: true)
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(.top, -4)
            #endif

            #if os(macOS)
            // OXO DRUMS: the content LIBRARY (User + Packs). Changing it only
            // switches the pointer: nothing is moved.
            HStack(spacing: 16) {
                settingsLabel("Library")
                Text(store.libraryLocationPath)
                    .font(.system(size: 11))
                    .foregroundStyle(theme.dialogText)
                    .lineLimit(1)
                    .truncationMode(.middle)
                    .help(store.libraryLocationPath)
                    .padding(.horizontal, 8)
                    .frame(width: themeFieldWidth, height: 26, alignment: .leading)
                    .overlay(RoundedRectangle(cornerRadius: 4).stroke(theme.dialogBorder, lineWidth: 1))
                Spacer(minLength: 0)
                ModalActionButtonLabeled(title: "Change...", pressHighlight: true, width: buttonWidth) {
                    chooseLibraryLocation()
                }
                ModalActionButtonLabeled(title: "Default", enabled: !store.libraryLocationIsDefault,
                                         pressHighlight: true, width: buttonWidth) {
                    store.setLibraryLocation(nil)
                    localDataBytes = SampleStore.localDataFolderBytes()
                }
            }
            .padding(.top, 12)
            Text("Your presets, tracks, kits, pads, samples, recordings and packs. Changing it moves nothing: move the folder yourself first.")
                .font(.system(size: 10.5))
                .foregroundStyle(theme.dialogMutedText)
                .fixedSize(horizontal: false, vertical: true)
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(.top, -4)
            // Nothing is ever deleted there by us, the user cleans up from
            // Finder.
            Button(action: { store.revealLocalDataFolder() }) {
                Text("Open library folder (\(localDataSizeLabel))")
                    .font(.system(size: 10.5, weight: .medium))
                    .foregroundStyle(theme.dialogMutedText)
                    .underline()
                    .padding(.vertical, 3)
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .frame(maxWidth: .infinity, alignment: .leading)
            .padding(.top, 8)
            .onAppear { localDataBytes = SampleStore.localDataFolderBytes() }
            #endif
        }
    }

    #if os(macOS)
    @State private var localDataBytes = 0
    @State private var libraryPanelActive = false

    private func settingsCheckbox(_ title: String, checked: Bool, toggle: @escaping () -> Void) -> some View {
        Button(action: { withoutAnimation { toggle() } }) {
            HStack(spacing: 8) {
                Image(systemName: checked ? "checkmark.square.fill" : "square")
                    .font(.system(size: 13, weight: .semibold))
                    .foregroundStyle(checked ? theme.dialogAccent : theme.dialogMutedText)
                Text(title)
                    .font(.system(size: 12, weight: .semibold))
                    .foregroundStyle(theme.dialogText)
            }
            .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
    }

    private var localDataSizeLabel: String {
        ByteCountFormatter.string(fromByteCount: Int64(localDataBytes), countStyle: .file)
    }

    /// "Change...": a folder picker opened on the current library.
    private func chooseLibraryLocation() {
        guard !libraryPanelActive else { return }
        libraryPanelActive = true
        let panel = NSOpenPanel()
        panel.canChooseDirectories = true
        panel.canChooseFiles = false
        panel.canCreateDirectories = true
        panel.allowsMultipleSelection = false
        panel.prompt = "Choose"
        panel.message = "Choose the Oxo Drums library folder"
        panel.directoryURL = OxoStorage.libraryURL
        let done: (NSApplication.ModalResponse) -> Void = { response in
            libraryPanelActive = false
            guard response == .OK, let url = panel.urls.first else { return }
            store.setLibraryLocation(url)
            localDataBytes = SampleStore.localDataFolderBytes()
        }
        if let window = NSApp.keyWindow ?? NSApp.mainWindow {
            panel.beginSheetModal(for: window, completionHandler: done)
        } else {
            panel.begin(completionHandler: done)
        }
    }
    #endif

    private func settingsLabel(_ text: String) -> some View {
        Text(text)
            .font(.system(size: 12, weight: .semibold))
            .foregroundStyle(theme.dialogText)
    }

    /// Dropdown field: active preset name, or "Custom" when the theme was
    /// pasted / matches no preset. Opens the shared dropdown under itself.
    private var themeField: some View {
        Button(action: openThemeDropdown) {
            HStack(spacing: 8) {
                Text(store.knobThemePresetName ?? "Custom")
                    .font(.system(size: 12, weight: .semibold))
                    .lineLimit(1)
                Spacer(minLength: 0)
                Image(systemName: "chevron.down")
                    .font(.system(size: 10, weight: .bold))
            }
            .foregroundStyle(theme.dialogText)
            .padding(.horizontal, 12)
            .frame(width: themeFieldWidth, height: 30)
            .background(theme.dialogFieldBg)
            .overlay(RoundedRectangle(cornerRadius: 4).stroke(theme.dialogBorder, lineWidth: 1))
            .clipShape(RoundedRectangle(cornerRadius: 4))
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .background(
            GeometryReader { proxy in
                Color.clear.preference(key: SettingsThemeFieldFrameKey.self,
                                       value: proxy.frame(in: .named(OxoDialogLayerSpace)))
            })
        .onPreferenceChange(SettingsThemeFieldFrameKey.self) { themeFieldFrame = $0 }
    }

    private func openThemeDropdown() {
        let activeName = store.knobThemePresetName
        var items = OxoThemeLibrary.presets.map { preset in
            let name = preset.name ?? "untitled"
            return DropdownItem(label: name, active: activeName == name) {
                store.applyKnobThemePreset(preset)
            }
        }
        if activeName == nil {
            items.append(DropdownItem(label: "Custom", active: true, action: {}))
        }
        store.dropdown = DropdownRequest(items: items, width: themeFieldWidth, anchor: .frame(themeFieldFrame),
                                         inLayerSpace: true)
    }
}

// MARK: - Voice tuning dialog

/// VOICE TUNING: the per-voice analog trims (`VoiceTuningSettings`, a
/// per-user table). Same backdrop / placement as Settings; the 8 voices sit
/// in two 4-row blocks so the panel fits the 335pt canvas.
private struct VoiceTuningDialogHost: View {
    @Bindable var store: SampleStore

    var body: some View {
        GeometryReader { proxy in
            let offsetY = OxoDialogVerticalPlacement.centerOffset(
                availableHeight: proxy.size.height,
                dialogHeight: 265,
                keyboardHeight: 0)
            ZStack {
                Color.black.opacity(0.55)
                    .ignoresSafeArea()
                    .onTapGesture { store.closeVoiceTuning() }
                VoiceTuningDialog(store: store)
                    .offset(y: offsetY)
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .transition(.opacity)
    }
}

private struct VoiceTuningDialog: View {
    @Environment(\.oxoTheme) private var theme
    @Bindable var store: SampleStore

    private static let columns: [(label: String, keyPath: WritableKeyPath<VoiceTuningVoice, Int>)] = [
        ("LPF", \.lpf), ("DETUNE", \.detune), ("ENV1", \.env1), ("ENV2", \.env2),
    ]
    private let knobSize: CGFloat = 16
    private let cellWidth: CGFloat = 62
    private let rowHeight: CGFloat = 26
    private let voiceLabelWidth: CGFloat = 18

    var body: some View {
        ModalPanel(width: 720) {
            // Title bar: the table actions sit left of Close.
            HStack(spacing: 10) {
                Text("Voice tuning")
                    .font(.system(size: 13, weight: .bold))
                    .foregroundStyle(theme.dialogText)
                Spacer()
                ModalActionButtonLabeled(title: "Random", pressHighlight: true) {
                    store.setVoiceTuning(.randomized())
                }
                ModalActionButtonLabeled(title: "Zero", enabled: !store.voiceTuning.isNeutral,
                                         pressHighlight: true) {
                    store.setVoiceTuning(VoiceTuningSettings())
                }
                ModalActionButtonLabeled(title: "Factory", enabled: store.voiceTuning != .factory,
                                         pressHighlight: true) {
                    store.setVoiceTuning(.factory)
                }
                ModalCloseButton(action: { store.closeVoiceTuning() })
                    .padding(.leading, 8)
            }

            Text("Per-voice trims; the preset's ANALOG knob (over FINE) sets how much of them it hears. + = higher cutoff, sharper, faster envelope.")
                .font(.system(size: 10.5))
                .foregroundStyle(theme.dialogMutedText)
                .lineLimit(1)
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(.top, -4)

            HStack(alignment: .top, spacing: 28) {
                voiceBlock(0..<4)
                voiceBlock(4..<8)
            }
            .frame(maxWidth: .infinity, alignment: .center)
        }
    }

    private func voiceBlock(_ voices: Range<Int>) -> some View {
        VStack(alignment: .leading, spacing: 0) {
            HStack(spacing: 0) {
                Color.clear.frame(width: voiceLabelWidth, height: 12)
                ForEach(Self.columns.indices, id: \.self) { index in
                    Text(Self.columns[index].label)
                        .font(.system(size: 7.2, weight: .semibold))
                        .kerning(0.6)
                        .foregroundStyle(theme.dialogMutedText)
                        .frame(width: cellWidth, alignment: .leading)
                }
            }
            ForEach(voices, id: \.self) { voice in
                HStack(spacing: 0) {
                    Text("\(voice + 1)")
                        .font(.system(size: 12, weight: .bold))
                        .foregroundStyle(theme.dialogText)
                        .frame(width: voiceLabelWidth, alignment: .leading)
                    ForEach(Self.columns.indices, id: \.self) { index in
                        trimCell(voice: voice, column: Self.columns[index])
                    }
                }
                .frame(height: rowHeight)
            }
        }
    }

    private func trimCell(voice: Int, column: (label: String, keyPath: WritableKeyPath<VoiceTuningVoice, Int>)) -> some View {
        let value = store.voiceTuning.voices[voice][keyPath: column.keyPath]
        let name = "VOICE \(voice + 1) \(column.label)"
        return HStack(spacing: 6) {
            OxoMiniKnob(
                value: Binding(
                    get: { store.voiceTuning.voices[voice][keyPath: column.keyPath] },
                    set: { next in store.editVoiceTuning { $0.voices[voice][keyPath: column.keyPath] = next } }),
                range: VoiceTuningSettings.knobRange,
                onValueChanged: { store.showLastChangedControl(name: name, value: Self.signed($0)) },
                onDoubleTap: {
                    store.editVoiceTuning { $0.voices[voice][keyPath: column.keyPath] = 0 }
                    store.showLastChangedControl(name: name, value: "0")
                })
                .frame(width: knobSize, height: knobSize)
            Text(Self.signed(value))
                .font(.system(size: 10, weight: .medium).monospacedDigit())
                .foregroundStyle(value == 0 ? theme.dialogMutedText : theme.dialogText)
        }
        .frame(width: cellWidth, alignment: .leading)
    }

    private static func signed(_ value: Int) -> String {
        value > 0 ? "+\(value)" : "\(value)"
    }
}

private struct SettingsThemeFieldFrameKey: PreferenceKey {
    static let defaultValue: CGRect = .zero
    static func reduce(value: inout CGRect, nextValue: () -> CGRect) { value = nextValue() }
}

