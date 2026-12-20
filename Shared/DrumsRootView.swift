//
//  DrumsRootView.swift
//  Oxo Drums — the plugin's canvas (DrumsL): the Drums top bar (OXO logo,
//  preset name, the 4 engines with M / S, rec, Simple's chips), the Browser and Sequencer panels, the PADS panel and the Oxo Simple panel
//  at 100 % (SampleStore edits the selected pad).
//
//  Width-driven like Simple's root: the canvas scales to the host width, the
//  height follows (`contentHeight(forWidth:)` feeds the VST3 window fit).
//  Simple's dialog layer is hosted here over the WHOLE canvas, with the
//  panel offset in the environment so its top-bar / wave-strip anchors land.
//

import SwiftUI
import UniformTypeIdentifiers
#if canImport(UIKit)
import UIKit
#else
import AppKit
#endif

struct DrumsRootView: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore
    @Environment(\.displayScale) private var displayScale
#if !canImport(UIKit)
    @State private var tooltipCenter = OxoTooltipCenter()
#endif

    init(store: SampleStore, drums: DrumsStore) {
        self.store = store
        self.drums = drums
        OxoTheme.applyUIKitAppearance()
    }

    var body: some View {
#if os(iOS)
        // iPAD: the zoned layout (DrumsPadRootView.swift).
        DrumsPadRootView(store: store, drums: drums)
#else
        GeometryReader { geo in
            let scale = Self.safeScale(geo.size.width / DrumsL.canvas.w)
            let grid = scale * displayScale
            let origin = geo.frame(in: .global).origin
            let contentHeight = Self.contentHeight(forWidth: geo.size.width)
            ZStack(alignment: .topLeading) {
                OxoTheme.bg.ignoresSafeArea()
                DrumsCanvas(store: store, drums: drums, tooltipCenter: tooltipCenter)
                    .frame(width: DrumsL.canvas.w, height: DrumsL.canvas.h)
                    .scaleEffect(scale, anchor: .topLeading)
                    .offset(x: pixelAlignment(origin.x), y: pixelAlignment(origin.y))
                    .environment(\.oxoPixelGrid, grid)
                    .environment(\.drumsHostedZoomScale, scale)
                    .frame(width: geo.size.width, height: contentHeight, alignment: .topLeading)
                    .background(OxoTooltipAnchor(center: tooltipCenter))
            }
            .frame(width: geo.size.width, height: geo.size.height, alignment: .topLeading)
            .clipped()
        }
        .ignoresSafeArea(.keyboard, edges: .bottom)
        .overlay {
            // Simple's save-name prompt replaces the whole UI (unscaled).
            if let request = store.dialog, request.kind == .prompt, request.prefersFullscreen {
                SamplerFullscreenPrompt(store: store, request: request)
                    .id(request.id)
            }
        }
#endif
    }

    private static func safeScale(_ value: CGFloat) -> CGFloat {
        value.isFinite && value > 0 ? value : 1
    }

    /// Canvas height at a host width (the VST3 editor fits its window to it).
    static func contentHeight(forWidth width: CGFloat) -> CGFloat {
        (DrumsL.canvas.h * safeScale(width / DrumsL.canvas.w)).rounded()
    }

    private func pixelAlignment(_ position: CGFloat) -> CGFloat {
        guard displayScale > 0 else { return 0 }
        let pixels = position * displayScale
        return (pixels.rounded() - pixels) / displayScale
    }
}

// MARK: - Canvas

private struct DrumsCanvas: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore
#if !canImport(UIKit)
    let tooltipCenter: OxoTooltipCenter
#endif

    var body: some View {
        let theme = store.knobTheme
        ZStack(alignment: .topLeading) {
            ZStack(alignment: .topLeading) {
                theme.color(.bg)
                if let image = store.knobBackgroundImage {
                    OxoBackgroundImageView(image: image, canvas: DrumsL.canvas.size)
                        .opacity(theme.number(.backgroundImageAlpha))
                }
                theme.color(.topbarBg)
                    .oxoPlace(DrumsL.topBar)

                // Simple's top bar: right chips at the canvas edge, left group
                // shifted back to the canvas' left edge (see DrumsL.TopBar).
                OxoTopBar(store: store, leftGroupShift: DrumsL.TopBar.leftGroupShift,
                          presetNameRect: DrumsL.TopBar.presetName.offsetBy(dx: -DrumsL.TopBar.simpleBarX, dy: 0))
                    .frame(width: OxoL.app.w, height: OxoL.app.h)
                    .oxoPlace(OxoRect(DrumsL.TopBar.simpleBarX, 0, OxoL.app.w, OxoL.app.h), .topLeading)
                    .frame(width: DrumsL.canvas.w, height: DrumsL.topBar.h, alignment: .topLeading)
                    .clipped()

                DrumsEngineTabs(store: store, drums: drums)
                // Hidden in MIDI-learn mode: Simple's "Exit MIDI Learn" chip
                // covers undo / redo / Rec (`OxoTopBar.exitMIDILearnRect`).
                if !store.isMIDILearnActive {
                    DrumsRecButton(drums: drums)
                        .oxoPlace(DrumsL.TopBar.rec)
                }
                DrumsMidiInCaptureButton(store: store)
                    .oxoTooltip(OxoHelpTip.midiInCapture, optional: true)
                    .oxoPlace(DrumsL.TopBar.midiInCapture)

                DrumsMixerButton(drums: drums)
                    .oxoTooltip(OxoHelpTip.mixer, optional: true)
                    .oxoPlace(DrumsL.Engines.mixerButton)

                DrumsBrowserPanel(store: store, drums: drums)
                // The MIXER covers the scene bar too (its room for the FX).
                if drums.mixerVisible {
                    DrumsMixerPanel(store: store, drums: drums)
                } else {
                    DrumsSceneBar(store: store, drums: drums)
                    DrumsSequencerPanel(store: store, drums: drums)
                }

                DrumsPadsPanel(store: store, drums: drums)

                // The Oxo Simple panel at 100 %: its canvas, top bar and dialogs off.
                OxoAppView(store: store, showsTopBar: false, showsDialogLayer: false)
                    .oxoPlace(DrumsL.simplePanel)
            }
            .frame(width: DrumsL.canvas.w, height: DrumsL.canvas.h)
            .oxoLayerStage()

            // Simple's overlays over the WHOLE canvas; the panel offset tells
            // the dropdown host where the top-bar / wave anchors moved.
            SamplerDialogLayer(store: store)
                .frame(width: DrumsL.canvas.w, height: DrumsL.canvas.h)
                .environment(\.drumsSampleZoneLeadingInset, DrumsL.simpleOrigin.x)
                .environment(\.drumsSampleZoneTopInset, DrumsL.simpleOrigin.y)
                .environment(\.drumsTopBarLeftShift, DrumsL.TopBar.leftGroupShift)

            // The scene rename & init dialog (double-click on a scene chip),
            // the Drums' own modal, over everything.
            if let request = drums.sceneEditor {
                DrumsSceneEditorDialog(drums: drums, request: request)
                    .id(request.id)
                    .frame(width: DrumsL.canvas.w, height: DrumsL.canvas.h)
            }
            if drums.chordEditorOpen {
                DrumsChordMemoryDialog(store: store, drums: drums)
                    .frame(width: DrumsL.canvas.w, height: DrumsL.canvas.h)
            }
        }
        // Over everything, at the canvas' scale (OxoTooltip.swift).
        .oxoTooltipHost(
            showsOptionalTips: store.showsHelpTooltips,
            modalCovered: store.isLoadDialogPresented || store.isPresetDialogPresented
                || store.isSettingsDialogPresented || store.isVoiceTuningPresented
                || store.isAboutPresented || store.isTipsPresented
                || store.isImportAllDestinationPresented || store.dialog != nil
                || drums.sceneEditor != nil || drums.chordEditorOpen,
            dropdownOpen: store.dropdown != nil,
            occludedCanvasRect: (store.isAudioEditorPresented || store.isEqPresented)
                ? CGRect(x: DrumsL.samplerZone.x, y: DrumsL.samplerZone.y,
                         width: DrumsL.samplerZone.w, height: DrumsL.samplerZone.h)
                : nil,
            center: {
#if !canImport(UIKit)
                tooltipCenter
#else
                nil
#endif
            }())
        .environment(\.oxoTheme, theme)
        .frame(width: DrumsL.canvas.w, height: DrumsL.canvas.h)
#if canImport(UIKit)
        // Views laid out by SwiftUI (the Browser's scrolling rows) read their
        // canvas frame here to anchor a dropdown (the dialog layer covers the
        // canvas at its origin, so canvas coordinates ARE its).
        .coordinateSpace(name: DrumsCanvasSpace)
#endif
    }
}

/// The Drums canvas' coordinate space (`DrumsL.canvas`, see DrumsCanvas).
let DrumsCanvasSpace = "DrumsCanvasSpace"

// MARK: - Engine tabs (M S [1] ... M S [4], in the top bar)

/// The four engines in the top bar: a tab (click = select) with a tiny
/// square M on its left (outlined: its click area; no track SOLO — 4
/// tracks, mute the others) and the ENGINE LEVEL knob on its right. ONE
/// gesture surface covers the row, so a press on M (or Option-click
/// anywhere in the group) toggles the engine's mute and a horizontal drag
/// paints that value across the engines it crosses — the sequencer
/// columns' gesture. The tabs and toggles are display only (hit-testing off). A DOUBLE-CLICK on a
/// tab renames the engine; right-click (mac) / touch-and-hold (iPad) opens
/// the TRACK menu (an engine is a "track" in the UI): Rename / Copy / Paste /
/// Save track as / Initialize. The MIXER shows the same row elsewhere, in its
/// own geometry (`row`).
struct DrumsEngineTabs: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore
    var row: DrumsL.TrackRow = DrumsL.Engines.row

    private var L: DrumsL.TrackRow { row }

    var body: some View {
        ForEach(0..<DrumsStore.engineCount, id: \.self) { engine in
            let info = drums.engines[engine]
            DrumsTinyToggle(kind: .mute, on: info.mute, outlined: true, fontSize: 10)
                .oxoPlace(L.mute(engine))
            DrumsEngineTab(name: drums.engineLabel(engine),
                           selected: drums.selectedEngine == engine,
                           audible: !info.mute,
                           dropTarget: drums.dropTargetTrack == engine)
                .oxoPlace(L.tab(engine))
        }
        DrumsEngineActivityLayers(sounding: (0..<DrumsStore.engineCount).map { drums.isSounding(engine: $0) }, row: row)
        DrumsEngineTabsSurface(drums: drums, row: row, onRename: renameEngine, onMenu: openEngineMenu)
            .oxoPlace(L.surface)
        // ENGINE LEVEL: the master volume's knob after each tab (over the
        // surface, so it owns its drag); no label, the readout names it.
        ForEach(0..<DrumsStore.engineCount, id: \.self) { engine in
            TopBarVolumeKnob(value: drums.engines[engine].levelDb, onReadout: { db in
                store.showLastChangedControl(name: "TRACK \(engine + 1) LEVEL", value: OxoTopBar.masterOutputLabel(db))
            }) { next in
                withoutAnimation {
                    drums.setLevel(engine: engine, db: next)
                    store.showLastChangedControl(name: "TRACK \(engine + 1) LEVEL", value: OxoTopBar.masterOutputLabel(next))
                }
            }
            .oxoPlace(L.level(engine))
        }
#if !canImport(UIKit)
        ForEach(0..<DrumsStore.engineCount, id: \.self) { engine in
            RightClickCatcher { openEngineMenu(engine) }
                .oxoPlace(L.tab(engine))
        }
#endif
        if store.isMIDILearnActive {
            ForEach(0..<DrumsStore.engineCount, id: \.self) { engine in
                if let mute = MIDILearnElement.trackMute(engine) {
                    MidiLearnHotspot(store: store, element: mute)
                        .oxoPlace(L.mute(engine).insetBy(dx: -2, dy: -2))
                }
                if let level = MIDILearnElement.trackLevel(engine) {
                    MidiLearnHotspot(store: store, element: level)
                        .oxoPlace(L.level(engine).insetBy(dx: -2, dy: -2))
                }
            }
        }
    }

    private func renameEngine(_ engine: Int) {
        store.dialog = DialogRequest(
            kind: .prompt,
            title: "Rename track",
            placeholder: "Track name",
            initialText: drums.engineLabel(engine),
            promptRequiresNonEmptyInput: true,
            prefersGlobalAccent: true) { name in
                drums.renameEngine(engine, to: name)
            }
    }

    /// The menu selects the track first (Copy / Paste / Save / Initialize
    /// act on the track under the pointer either way).
    private func openEngineMenu(_ engine: Int) {
        drums.selectEngine(engine)
        let rect = L.tab(engine)
        let items: [DropdownItem] = [
            DropdownItem(label: "Rename...", action: { renameEngine(engine) }),
            DropdownItem(label: "", action: {}, isSeparator: true),
            // The system pasteboard: another track, another instance.
            DropdownItem(label: "Copy track", action: { drums.copyEngineToClipboard(engine) }),
            DropdownItem(label: "Paste track", action: { drums.pasteEngineFromClipboard(engine) },
                         enabled: drums.canPasteEngine),
            // The TRACKS section of the library (`.oxdtrack`, loaded through
            // the Browser): the kit + its 16 patterns.
            DropdownItem(label: "Save track as...", action: { store.openTrackSaveDialog(trackName: drums.engineLabel(engine)) }),
            DropdownItem(label: "", action: {}, isSeparator: true),
            DropdownItem(label: "Initialize patterns", action: { drums.requestInitializeEngine(engine, scope: .sequencer, panel: store) }),
            DropdownItem(label: "Initialize kit", action: { drums.requestInitializeEngine(engine, scope: .kit, panel: store) }),
            DropdownItem(label: "Initialize track", action: { drums.requestInitializeEngine(engine, panel: store) }),
        ]
        store.dropdownSubmenu = nil
        store.dropdown = DropdownRequest(items: items, width: 170,
                                         anchor: .frame(CGRect(x: rect.x, y: rect.y, width: rect.w, height: rect.h)))
    }
}

/// The engine chip: OxoTopBarButton's look, lit in the accent pair when
/// selected, its label dimmed while the engine is muted. ACTIVITY: the pad cells' line (`pad_activity`,
/// same size) under the name while one of its pads sounds (the 30 Hz
/// activity poll) — drawn by `DrumsEngineActivityLayers`.
private struct DrumsEngineTab: View {
    let name: String
    let selected: Bool
    let audible: Bool
    /// A `.oxdtrack` is being dragged over it: the pad cells' drop ring.
    var dropTarget = false
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        // 9 pt; a name that does not fit drops to 7 pt (then truncates).
        ViewThatFits(in: .horizontal) {
            Text(name).font(.system(size: 9, weight: .bold)).lineLimit(1).fixedSize()
            Text(name).font(.system(size: 7, weight: .bold)).lineLimit(1).truncationMode(.tail)
        }
            .padding(.horizontal, 6)
            .foregroundStyle(theme.color(selected ? .accentText : .topbarButtonText).opacity(audible ? 1 : 0.4))
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .background(theme.color(selected ? .accent : .topbarButtonBg))
            .overlay(
                RoundedRectangle(cornerRadius: theme.topbarButtonRadius)
                    .strokeBorder(theme.color(dropTarget ? (selected ? .accentText : .accent)
                                              : (selected ? .accent : .topbarButtonBorder)),
                                  lineWidth: dropTarget ? 2 : 1))
            .clipShape(RoundedRectangle(cornerRadius: theme.topbarButtonRadius))
            .allowsHitTesting(false)
    }
}

/// The engine tabs' ACTIVITY lines (the pad cells' line, 3 pt above each
/// tab's bottom) = 4 CALayers shown / hidden directly (see
/// `DrumsPadsPanel.activityLayers`: a SwiftUI fill toggle flickered Live).
private struct DrumsEngineActivityLayers: View {
    let sounding: [Bool]
    let row: DrumsL.TrackRow
    @Environment(\.oxoTheme) private var theme

    private var L: DrumsL.TrackRow { row }

    var body: some View {
        let sounding = self.sounding
        let color = OxoLayerView.cgColor(theme.color(.padActivity))
        let surface = L.surface
        OxoLayerView(layerCount: DrumsStore.engineCount, yDown: true) { layers, _ in
            for engine in 0..<DrumsStore.engineCount {
                let layer = layers[engine]
                layer.isHidden = !sounding[engine]
                guard sounding[engine] else { continue }
                let tab = L.tab(engine)
                layer.frame = CGRect(x: tab.x - surface.x + (tab.w - DrumsL.Pads.activityWidth) / 2,
                                     y: tab.y - surface.y + tab.h - 5,
                                     width: DrumsL.Pads.activityWidth, height: 2)
                layer.cornerRadius = 1
                layer.backgroundColor = color
            }
        }
        .oxoPlace(L.surface)
    }
}

/// The engine tabs' one gesture: what the press lands on (M / the tab)
/// and the modifier held (Option = mute, mac only) pick the MODE; select
/// happens on the press, mute paints the pressed
/// engine's NEW value across every engine the drag crosses. A second tab
/// press within `doubleClickSeconds` = rename; on iPad a tab held still
/// for `menuHoldSeconds` = the engine menu (the pads' touch-and-hold).
private struct DrumsEngineTabsSurface: View {
    @Bindable var drums: DrumsStore
    let row: DrumsL.TrackRow
    let onRename: (Int) -> Void
    let onMenu: (Int) -> Void
    @State private var mode: Mode?
    @State private var paintValue = false
    @State private var lastEngine: Int?
    @State private var lastTabPress: (engine: Int, time: Date)?
    @State private var holdTimer: DispatchWorkItem?

    private enum Mode { case select, mute }
    private var L: DrumsL.TrackRow { row }
    private static let doubleClickSeconds = 0.35
    private static let menuHoldSeconds = 0.5
    private static let holdMoveTolerance: CGFloat = 8

    var body: some View {
        Color.clear
            .contentShape(Rectangle())
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { value in
                        guard let engine = L.engine(atX: value.location.x) else { return }
                        let current = mode ?? begin(engine: engine, at: value.startLocation)
                        if hypot(value.translation.width, value.translation.height) > Self.holdMoveTolerance {
                            cancelHoldMenu()
                        }
                        guard current != .select, lastEngine != engine else { return }
                        lastEngine = engine
                        apply(current, to: engine)
                    }
                    .onEnded { _ in
                        cancelHoldMenu()
                        mode = nil
                        lastEngine = nil
                    }
            )
    }

    private func begin(engine: Int, at point: CGPoint) -> Mode {
        let picked: Mode
        if Self.optionHeld { picked = .mute }
        else {
            switch L.part(at: point) {
            case .mute: picked = .mute
            case .tab: picked = .select
            }
        }
        mode = picked
        switch picked {
        case .select:
            drums.selectEngine(engine)
            let now = Date()
            if let last = lastTabPress, last.engine == engine,
               now.timeIntervalSince(last.time) < Self.doubleClickSeconds {
                lastTabPress = nil
                onRename(engine)
            } else {
                lastTabPress = (engine, now)
                armHoldMenu(engine)
            }
        case .mute: paintValue = !drums.engines[engine].mute
        }
        return picked
    }

#if canImport(UIKit)
    /// Touch-and-hold = the engine menu; the timer only fires while the
    /// finger is still down and has not moved.
    private func armHoldMenu(_ engine: Int) {
        cancelHoldMenu()
        let work = DispatchWorkItem {
            guard mode == .select else { return }
            UIImpactFeedbackGenerator(style: .medium).impactOccurred()
            lastTabPress = nil
            onMenu(engine)
        }
        holdTimer = work
        DispatchQueue.main.asyncAfter(deadline: .now() + Self.menuHoldSeconds, execute: work)
    }
#else
    private func armHoldMenu(_ engine: Int) {}
#endif

    private func cancelHoldMenu() {
        holdTimer?.cancel()
        holdTimer = nil
    }

    private func apply(_ mode: Mode, to engine: Int) {
        switch mode {
        case .mute: drums.setMute(engine: engine, paintValue)
        case .select: break
        }
    }

    private static var optionHeld: Bool {
        #if canImport(AppKit)
        NSEvent.modifierFlags.contains(.option)
        #else
        false
        #endif
    }
}

// MARK: - REC (live step record)

/// Sample's Rec chip: a dot + "Rec", lit red while recording (the lit state
/// IS the exit affordance). Pad presses and host notes then write GATE steps.
struct DrumsRecButton: View {
    @Bindable var drums: DrumsStore
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        let active = drums.liveRecord
        OxoTopBarButton(action: { drums.toggleLiveRecord() }, lit: active) {
            HStack(spacing: 5) {
                Circle()
                    .fill(active ? theme.color(.buttonLitText) : theme.color(.topbarButtonText).opacity(0.7))
                    .frame(width: 7, height: 7)
                Text("Rec")
                    .font(.system(size: 12, weight: .semibold))
                    .lineLimit(1)
            }
        }
    }
}

// MARK: - MIDI IN Capture

/// Sample's keyboard chip: lit like Rec while ON (both mean "input is being
/// redirected somewhere non-obvious"). ON = every host MIDI-IN note lands on
/// the SELECTED ENGINE whatever channel the keyboard sends (live playing and
/// the REC chip's step record alike); a user preference (`SampleStore`).
struct DrumsMidiInCaptureButton: View {
    @Bindable var store: SampleStore

    var body: some View {
        OxoTopBarButton(action: { withoutAnimation { store.toggleMIDIInCaptureEnabled() } },
                        lit: store.midiInCaptureEnabled) {
            TopBarKeyboardIcon()
        }
    }
}

// MARK: - Pad play mode

/// The PADS BAR's PAD PLAY MODE chip (`DrumsPadPlayMode`): a click toggles
/// OFF <-> CHROMATIC. The keyboard glyph, lit like the top bar's MIDI IN
/// capture (`button_lit_*`) while CHROMATIC.
private struct DrumsPadPlayModeChip: View {
    @Bindable var drums: DrumsStore
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        let lit = drums.padPlayMode != .off
        Button(action: { withoutAnimation { drums.padPlayMode = lit ? .off : .chromatic } }) {
            TopBarKeyboardIcon(small: true)
                .foregroundStyle(theme.color(lit ? .buttonLitText : .seqButtonText))
                .frame(width: DrumsL.Pads.playModeChipWidth, height: DrumsL.Pads.barHeight)
                .background(theme.color(lit ? .buttonLitBg : .seqButtonBg))
                .clipShape(RoundedRectangle(cornerRadius: 2))
        }
        .buttonStyle(OxoInstantButtonStyle())
    }
}

#if os(iOS)
/// iPAD PADS BAR chip: glyph + label, finger-sized. Lit like the plug-in's
/// chips: CHROMATIC = `button_lit_*` (the MIDI IN capture look), TRIGGER =
/// the accent.
private struct DrumsPadBarChip<Icon: View>: View {
    enum LitStyle { case button, accent }
    let label: String
    let lit: Bool
    let litStyle: LitStyle
    var height: CGFloat = 34
    let action: () -> Void
    @ViewBuilder let icon: Icon
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        let text = theme.color(lit ? (litStyle == .button ? .buttonLitText : .accentText) : .seqButtonText)
        let fill = theme.color(lit ? (litStyle == .button ? .buttonLitBg : .accent) : .seqButtonBg)
        Button(action: { withoutAnimation(action) }) {
            HStack(spacing: 8) {
                icon
                Text(label)
                    .font(.system(size: 11, weight: .bold))
                    .kerning(1)
            }
            .foregroundStyle(text)
            .frame(width: DrumsL.Pads.barWidth, height: height)
            .background(fill)
            .clipShape(RoundedRectangle(cornerRadius: 3))
            .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
    }
}
#endif

// MARK: - Zone placeholders (Browser / Sequencer land in 6e / 6f)

private struct DrumsZonePlaceholder: View {
    let title: String
    let rect: OxoRect
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        RoundedRectangle(cornerRadius: OxoL.panelCornerRadius)
            .fill(theme.color(.panelBg))
            .overlay(
                RoundedRectangle(cornerRadius: OxoL.panelCornerRadius)
                    .strokeBorder(theme.color(.panelBorder), lineWidth: 1))
            .overlay(
                Text(title)
                    .font(.system(size: 11, weight: .semibold))
                    .kerning(2)
                    .foregroundStyle(theme.color(.groupLabel).opacity(0.5)))
            .oxoPlace(rect)
    }
}

// MARK: - Activity lines

/// One ACTIVITY line per pad (the pads panel, the mixer's strips): a 2 pt
/// CALayer per pad at `line(pad)` (canvas rect) inside `area`, in
/// `pad_activity` while it sounds and `pad_activity_idle` otherwise.
struct DrumsActivityLayers: View {
    let sounding: [Bool]
    let area: OxoRect
    let line: (Int) -> OxoRect
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        let sounding = self.sounding, area = self.area, line = self.line
        let active = OxoLayerView.cgColor(theme.color(.padActivity))
        let idle = OxoLayerView.cgColor(theme.color(.padActivityIdle))
        return OxoLayerView(layerCount: sounding.count, yDown: true) { layers, _ in
            for pad in sounding.indices {
                let layer = layers[pad]
                let rect = line(pad)
                layer.frame = CGRect(x: rect.x - area.x, y: rect.y - area.y, width: rect.w, height: rect.h)
                layer.cornerRadius = 1
                layer.backgroundColor = sounding[pad] ? active : idle
            }
        }
        .oxoPlace(area)
    }
}

// MARK: - Pads panel

struct DrumsPadsPanel: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore
    @Environment(\.oxoTheme) private var theme
#if os(iOS)
    /// iPAD: this window's layout, re-published before the cells read it
    /// (see `DrumsPadZoneValues`).
    @Environment(\.drumsPadZoneValues) private var zoneValues
#endif

    var body: some View {
#if os(iOS)
        let _ = zoneValues?.publish()
#endif
        ZStack(alignment: .topLeading) {
            DrumsPadsMarqueeBackground(drums: drums)
                .oxoPlace(DrumsL.pads)
#if os(iOS)
            padsSide
                .oxoPlace(DrumsL.Pads.bar)
#else
            padsBar
                .oxoPlace(DrumsL.Pads.bar)
#endif
            ForEach(0..<DrumsStore.padsPerEngine, id: \.self) { pad in
                DrumsPadCell(drums: drums, pad: pad) { location in
                    openPadMenu(pad, at: location)
                }
                .oxoPlace(DrumsL.Pads.cell(pad))
            }
            activityLayers
            if let marquee = drums.padsMarquee {
                let selectionColor = theme.color(.seqSelection)
                Rectangle()
                    .fill(selectionColor.opacity(0.14))
                    .overlay(Rectangle().strokeBorder(selectionColor, lineWidth: 1))
                    .frame(width: max(marquee.width, 1), height: max(marquee.height, 1))
                    .position(x: marquee.midX, y: marquee.midY)
                    .allowsHitTesting(false)
            }
        }
    }

    /// The PADS BAR over the grid: PAD PLAY MODE (keyboard glyph, see
    /// `DrumsPadPlayModeChip`), TRIGGER SAMPLE (the browser's speaker,
    /// lit = a pad press plays the pad; off = select only), left-aligned
    /// with the grid; the KIT NAME right-aligned (the waveform's sample name
    /// look, click = rename).
    private var padsBar: some View {
        HStack(spacing: 6) {
            DrumsPadPlayModeChip(drums: drums)
                .oxoTooltip(OxoHelpTip.chromatic, optional: true)
            DrumsBrowserChip(systemImage: "speaker.wave.2.fill", lit: drums.padTriggerOnPress,
                             width: DrumsL.Pads.triggerChipWidth) {
                drums.padTriggerOnPress.toggle()
            }
            .oxoTooltip(OxoHelpTip.padTrigger, optional: true)
            if drums.isMultiPadSelected {
                let selectionColor = theme.color(.seqSelection)
                Button(action: { drums.clearPadSelection() }) {
                    Text("\(drums.padSelection.count) PADS")
                        .font(.system(size: 7.4, weight: .bold).monospacedDigit())
                        .kerning(0.5)
                        .foregroundStyle(selectionColor)
                        .padding(.horizontal, 5)
                        .frame(height: DrumsL.Pads.barHeight)
                        .background(selectionColor.opacity(0.14))
                        .overlay(RoundedRectangle(cornerRadius: 2).strokeBorder(selectionColor, lineWidth: 1))
                        .clipShape(RoundedRectangle(cornerRadius: 2))
                }
                .buttonStyle(.plain)
            }
            Spacer(minLength: 0)
            Button(action: renameKit) {
                Text(drums.kitLabel(drums.selectedEngine))
                    .font(.system(size: 8.6, weight: .medium).monospacedDigit())
                    .kerning(0.35)
                    .lineLimit(1)
                    .truncationMode(.tail)
                    .foregroundStyle(theme.color(.waveSampleName))
                    .contentShape(Rectangle().inset(by: -3))
            }
            .buttonStyle(.plain)
        }
        .frame(width: DrumsL.Pads.bar.w, height: DrumsL.Pads.bar.h)
    }

#if os(iOS)
    /// iPAD: the PADS BAR under the open Browser (left of the grid): the
    /// kit name on top (tap = rename), PREVIEW over CHROMATIC as big
    /// labelled chips at the bottom.
    private var padsSide: some View {
        VStack(alignment: .leading, spacing: 4) {
            Text("KIT")
                .font(.system(size: 10, weight: .bold))
                .kerning(1.2)
                .foregroundStyle(theme.color(.groupLabel))
            Button(action: renameKit) {
                Text(drums.kitLabel(drums.selectedEngine))
                    .font(.system(size: 20, weight: .semibold))
                    .lineLimit(2)
                    .minimumScaleFactor(0.7)
                    .multilineTextAlignment(.leading)
                    .foregroundStyle(theme.color(.waveSampleName))
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            Spacer(minLength: 0)
            DrumsPadBarChip(
                label: drums.isMultiPadSelected ? "SELECT (\(drums.padSelection.count))" : "SELECT",
                lit: drums.padSelectMode,
                litStyle: .button) {
                drums.padSelectMode.toggle()
                if !drums.padSelectMode { drums.clearPadSelection() }
            } icon: {
                Image(systemName: "square.dashed").font(.system(size: 13, weight: .semibold))
            }
            .padding(.bottom, 4)
            DrumsPadBarChip(label: "PREVIEW", lit: drums.padTriggerOnPress, litStyle: .accent) {
                drums.padTriggerOnPress.toggle()
            } icon: {
                Image(systemName: "speaker.wave.2.fill").font(.system(size: 13, weight: .semibold))
            }
            .padding(.bottom, 4)
            DrumsPadBarChip(label: "CHROMATIC", lit: drums.padPlayMode != .off, litStyle: .button) {
                drums.padPlayMode = drums.padPlayMode != .off ? .off : .chromatic
            } icon: {
                TopBarKeyboardIcon().scaleEffect(1.2)
            }
        }
        .frame(width: DrumsL.Pads.bar.w, height: DrumsL.Pads.bar.h, alignment: .topLeading)
    }
#endif

    private func renameKit() {
        let engine = drums.selectedEngine
        store.dialog = DialogRequest(
            kind: .prompt,
            title: "Rename kit",
            placeholder: "Kit name",
            initialText: drums.kitLabel(engine),
            promptRequiresNonEmptyInput: true,
            prefersGlobalAccent: true) { name in
                drums.renameKit(engine, to: name)
            }
    }

    /// The pads' ACTIVITY lines (centred at each cell's bottom: `pad_activity`
    /// while the pad sounds, `pad_activity_idle` otherwise) = 16 CALayers
    /// recoloured directly, never a SwiftUI view: a per-pad fill toggle fed
    /// by the 30 Hz poll flickered Ableton Live's cursor (bisected with chips
    /// 2026-09-28; the `OxoLayerView` rule).
    private var activityLayers: some View {
        DrumsActivityLayers(sounding: (0..<DrumsStore.padsPerEngine).map { drums.isSounding(pad: $0) },
                            area: DrumsL.pads) { pad in
            let cell = DrumsL.Pads.cell(pad)
            return OxoRect(cell.x + (cell.w - DrumsL.Pads.activityWidth) / 2, cell.y + cell.h - 12,
                           DrumsL.Pads.activityWidth, 2)
        }
    }

    // MARK: Context menu (the app's own dropdown, like every other menu)

    private func openPadMenu(_ pad: Int, at rect: OxoRect) {
        let targets = drums.preparePadContextMenu(pad)
        let multi = targets.count > 1
        let info = drums.pad(pad)
        let anyClearable = targets.contains { drums.pad($0).hasSample || drums.pad($0).missing }
        let kitName = drums.proposedKitSaveName(drums.selectedEngine, presetName: store.preset.presetName)
        let commonChoke = drums.commonChokeGroup(for: targets)
        let chokeLabel = "Choke group: " + (commonChoke.map { $0 == 0 ? "OFF" : String($0) } ?? "MIXED")
        var items: [DropdownItem] = [
            DropdownItem(label: "Rename pad...", action: { drums.requestRenamePad(pad, panel: store) },
                         enabled: !multi),
            DropdownItem(label: "", action: {}, isSeparator: true),
            // The system pasteboard: another engine, another instance; Paste
            // also takes Oxo Simple's "Copy Preset" (a pad IS a Simple slot).
            DropdownItem(label: "Copy pad", action: { drums.copyPadToClipboard(pad) },
                         enabled: !multi && info.hasSample),
            DropdownItem(label: "Paste pad", action: { drums.pastePadFromClipboard(pad) },
                         enabled: !multi && drums.canPastePad),
            DropdownItem(label: "", action: {}, isSeparator: true),
            // + the pad's EVENTS (every lane) in the pattern shown, pasted
            // into the pattern shown (DrumsSequencerClipboard).
            DropdownItem(label: "Copy pad w/ events", action: { drums.copyPadWithEventsToClipboard(pad) },
                         enabled: !multi && info.hasSample),
            DropdownItem(label: "Paste pad w/ events", action: { drums.pastePadWithEventsFromClipboard(pad) },
                         enabled: !multi && drums.canPastePadWithEvents),
            DropdownItem(label: "", action: {}, isSeparator: true),
            // The PADS / KITS sections of the library, in the Presets dialog
            // (no OS panel): a save writes the pad / the selected engine's
            // kit — with its samples copied beside it when "Consolidate
            // samples" is on. Loading is the Browser's (My Pads / My Kits).
            DropdownItem(label: "Save pad as...", action: { store.openPadSaveDialog(padName: info.name) },
                         enabled: !multi && info.hasSample),
            DropdownItem(label: "Save kit as...", action: { store.openKitSaveDialog(kitName: kitName) }),
        ]
#if canImport(AppKit)
        // Layer 0's file (greyed: no sample, or audio with no file yet).
        let samplePath = info.samplePath
        items.append(DropdownItem(label: "Show in Finder", action: {
            NSWorkspace.shared.activateFileViewerSelecting([URL(fileURLWithPath: samplePath)])
        }, enabled: !multi && info.hasSample && !samplePath.isEmpty))
#endif
        // The Browser on that file's folder (`SampleStore.showInBrowser`).
        let sampleURL = URL(fileURLWithPath: info.samplePath)
        items.append(DropdownItem(label: "Show in Browser", action: {
            drums.browserExtraSelection = []
            withoutAnimation { store.showInBrowser(sampleURL) }
        }, enabled: !multi && info.hasSample && !info.samplePath.isEmpty && store.browserLocation(of: sampleURL) != nil))
        items += [
            DropdownItem(label: "", action: {}, isSeparator: true),
            DropdownItem(label: multi ? "Initialize \(targets.count) pads" : "Initialize pad",
                         action: { drums.clearPads(targets) }, enabled: anyClearable),
            DropdownItem(label: "Initialize kit", action: {
                drums.requestInitializeEngine(drums.selectedEngine, scope: .kit, panel: store)
            }),
            DropdownItem(label: chokeLabel, action: { openChokeSubmenu(targets, sourceItemLabel: chokeLabel) },
                         trailingSystemImage: "chevron.right", closesDropdownOnTap: false),
            DropdownItem(label: "", action: {}, isSeparator: true),
            DropdownItem(label: "Stop playing", action: { drums.stopPads(targets) }),
        ]
        store.dropdownSubmenu = nil
        store.dropdown = DropdownRequest(items: items, width: 190,
                                         anchor: .frame(CGRect(x: rect.x, y: rect.y, width: rect.w, height: rect.h)))
    }

    /// The pad menu's side panel (opens on hover): two columns of 8 + OFF.
    private func openChokeSubmenu(_ targets: [Int], sourceItemLabel: String) {
        let current = drums.commonChokeGroup(for: targets)
        let items = (0...DrumsStore.chokeGroupCount).map { group in
            DropdownItem(label: group == 0 ? "OFF" : "Group \(group)", active: current == group) {
                drums.setChokeGroup(group, forPads: targets)
            }
        }
        store.dropdownSubmenu = DropdownSubmenuRequest(sourceItemLabel: sourceItemLabel, items: Array(items.dropFirst()),
                                                       width: 200, columns: 2, footerItems: [items[0]])
    }
}

private struct DrumsPadsMarqueeBackground: View {
    @Bindable var drums: DrumsStore
    @State private var press: (start: CGPoint, base: Set<Int>, dragged: Bool)?

    private static let dragThreshold: CGFloat = 3

    var body: some View {
        Color.clear
            .contentShape(Rectangle())
            .gesture(
                DragGesture(minimumDistance: 0, coordinateSpace: .local)
                    .onChanged { value in
                        let start = CGPoint(x: DrumsL.pads.x + value.startLocation.x,
                                            y: DrumsL.pads.y + value.startLocation.y)
                        let currentPoint = CGPoint(x: DrumsL.pads.x + value.location.x,
                                                   y: DrumsL.pads.y + value.location.y)
                        if press == nil {
                            guard selectionGestureActive else { return }
                            press = (start, drums.padSelection, false)
                        }
                        guard var state = press else { return }
                        let travel = max(abs(currentPoint.x - state.start.x), abs(currentPoint.y - state.start.y))
                        guard state.dragged || travel >= Self.dragThreshold else { return }
                        state.dragged = true
                        press = state
                        let rect = CGRect(x: min(state.start.x, currentPoint.x), y: min(state.start.y, currentPoint.y),
                                          width: abs(currentPoint.x - state.start.x),
                                          height: abs(currentPoint.y - state.start.y))
                        drums.padsMarquee = rect
                        let touched = Set((0..<DrumsStore.padsPerEngine).filter {
                            DrumsL.Pads.cell($0).cgRect.intersects(rect)
                        })
                        drums.setPadSelection(state.base.symmetricDifference(touched), finalize: false)
                    }
                    .onEnded { _ in
                        defer {
                            press = nil
                            drums.padsMarquee = nil
                        }
                        guard let state = press else {
                            if !selectionGestureActive { drums.clearPadSelection() }
                            return
                        }
                        if state.dragged {
                            drums.setPadSelection(drums.padSelection, finalize: true)
                        }
                    }
            )
    }

    private var selectionGestureActive: Bool {
#if os(iOS)
        drums.padSelectMode
#else
        NSEvent.modifierFlags.contains(.shift)
#endif
    }
}

/// One pad: press = trigger at a velocity from the press height (top =
/// loud) AND select; Shift-click / Shift-drag (desktop) or SELECT mode
/// (iPad) = multi-selection mirrored with the Mixer; right-click /
/// control-click (mac) or a TAP on the selected pad's MENU button (iPad)
/// = the pad menu.
private struct DrumsPadCell: View {
    @Bindable var drums: DrumsStore
    let pad: Int
    let onContextMenu: (OxoRect) -> Void
    @Environment(\.oxoTheme) private var theme
    @State private var pressing = false
    @State private var dragging = false
    @State private var selectPress: (start: CGPoint, base: Set<Int>, dragged: Bool)?
#if !canImport(UIKit)
    /// The press became a SYSTEM drag (`handOffPadDrag`): AppKit owns the
    /// pointer until the session ends; events SwiftUI still reports for
    /// this press are stale.
    @State private var handedOff = false
#endif
#if os(iOS)
    /// iPAD: the 8 x 2 cells are about twice the plug-in's.
    private static let fontScale: CGFloat = 1.4
    private static let marqueeThreshold: CGFloat = 6
#else
    private static let fontScale: CGFloat = 1
    private static let marqueeThreshold: CGFloat = 3
#endif

    var body: some View {
        let info = drums.pad(pad)
        let selected = drums.selectedPad == pad
        let inSelection = drums.padSelection.contains(pad)
        let pressed = drums.pressedPad == pad
        let dropTarget = drums.dropTargetPad == pad
        let rect = DrumsL.Pads.cell(pad)
        let selectionColor = theme.color(.seqSelection)
        ZStack(alignment: .topLeading) {
            let label = labelColor(selected: selected, pressed: pressed)
            RoundedRectangle(cornerRadius: DrumsL.Pads.cornerRadius)
                .fill(theme.color(pressed ? .accent : (selected ? .padSelectedBg : .padBg)))
                .overlay {
                    if inSelection {
                        RoundedRectangle(cornerRadius: DrumsL.Pads.cornerRadius)
                            .fill(selectionColor.opacity(0.14))
                    }
                }
                .overlay(
                    RoundedRectangle(cornerRadius: DrumsL.Pads.cornerRadius)
                        .strokeBorder(
                            dropTarget ? theme.color(.accent) : (inSelection ? selectionColor : theme.color(.padBorder)),
                            lineWidth: dropTarget ? 2 : (inSelection ? 1.5 : 1)))
            VStack(spacing: 3) {
                Text("\(pad + 1)")
                    .font(.system(size: 11 * Self.fontScale, weight: .semibold))
                    .foregroundStyle(label)
                // ROUND-ROBIN: the layer count as an exponent ("Snare³"),
                // never truncated away by a long name.
                HStack(alignment: .top, spacing: 0.5) {
                    Text(info.name)
                        .font(.system(size: 8 * Self.fontScale, weight: .regular))
                        .lineLimit(1)
                    if info.layerCount > 1 {
                        Text("\(info.layerCount)")
                            .font(.system(size: 6 * Self.fontScale, weight: .semibold).monospacedDigit())
                            .fixedSize()
                            .offset(y: -1.5)
                    }
                }
                .foregroundStyle(label.opacity(0.7))
                // A sample FILE the load could not find: the pad says so.
                if info.missing {
                    Text("missing file")
                        .font(.system(size: 7 * Self.fontScale, weight: .semibold))
                        .foregroundStyle(theme.color(.muteActive))
                }
            }
            .frame(width: rect.w - 8, height: rect.h - 14, alignment: .center)
            .offset(x: 4, y: 2)
            .allowsHitTesting(false)
            // The ACTIVITY line is a layer over the panel (`activityLayers`).
        }
        // An EMPTY pad: the whole cell dimmed (it still selects / drops).
        .opacity(info.hasSample || info.missing || pressed || dropTarget || inSelection ? 1 : 0.45)
        // The pad being MOVED: lifted a little.
        .opacity(drums.padDragSource == pad ? 0.6 : 1)
        .contentShape(Rectangle())
        .gesture(
            DragGesture(minimumDistance: 0)
                .onChanged { value in
#if !canImport(UIKit)
                    if handedOff { return }
#endif
                    if selectPress == nil && !pressing {
                        if selectionGestureActive {
                            let start = CGPoint(x: rect.x + value.startLocation.x, y: rect.y + value.startLocation.y)
                            selectPress = (start, drums.padSelection, false)
                        } else {
                            pressing = true
                            drums.pressPad(pad, velocity: DrumsStore.velocity(forPressAt: value.startLocation.y, cellHeight: rect.h),
                                           silent: commandHeld)
                        }
                    }
                    if var state = selectPress {
                        let cur = CGPoint(x: rect.x + value.location.x, y: rect.y + value.location.y)
                        let travel = max(abs(cur.x - state.start.x), abs(cur.y - state.start.y))
                        guard state.dragged || travel >= Self.marqueeThreshold else { return }
                        state.dragged = true
                        selectPress = state
                        let box = CGRect(x: min(state.start.x, cur.x), y: min(state.start.y, cur.y),
                                         width: abs(cur.x - state.start.x), height: abs(cur.y - state.start.y))
                        drums.padsMarquee = box
                        let touched = Set((0..<DrumsStore.padsPerEngine).filter {
                            DrumsL.Pads.cell($0).cgRect.intersects(box)
                        })
                        drums.setPadSelection(state.base.symmetricDifference(touched), finalize: false)
                        return
                    }
#if !canImport(UIKit)
                    guard hypot(value.translation.width, value.translation.height) >= Self.macPadDragThreshold else { return }
                    handOffPadDrag(name: info.name)
#else
                    if !dragging {
                        guard hypot(value.translation.width, value.translation.height) >= DrumsStore.padDragThreshold
                        else { return }
                        dragging = true
                        drums.beginPadDrag(pad)
                    }
                    let canvasPoint = CGPoint(x: rect.x + value.location.x, y: rect.y + value.location.y)
                    drums.updatePadDrag(target: DrumsL.Pads.pad(at: canvasPoint), copy: false)
#endif
                }
                .onEnded { _ in
                    if let state = selectPress {
                        selectPress = nil
                        drums.padsMarquee = nil
                        if state.dragged {
                            drums.setPadSelection(drums.padSelection, finalize: true)
                        } else {
                            drums.togglePadSelection(pad)
                        }
                        return
                    }
#if !canImport(UIKit)
                    if handedOff { handedOff = false; return }
#endif
                    pressing = false
                    drums.releasePad(pad)
                    guard dragging else { return }
                    dragging = false
                    drums.endPadDrag()
                }
        )
#if !canImport(UIKit)
        .overlay(
            RightClickCatcher { onContextMenu(rect) }
        )
#else
        // Outside the press gesture: a tap here opens the menu, plays nothing.
        .overlay(alignment: .bottomLeading) {
            if selected {
                DrumsPadMenuButton(color: labelColor(selected: selected, pressed: pressed).opacity(0.7)) {
                    onContextMenu(rect)
                }
            }
        }
#endif
    }

    private var selectionGestureActive: Bool {
#if os(iOS)
        drums.padSelectMode
#else
        NSEvent.modifierFlags.contains(.shift)
#endif
    }

#if !canImport(UIKit)
    private var commandHeld: Bool { NSEvent.modifierFlags.contains(.command) }
    private static let macPadDragThreshold: CGFloat = 3

    /// The pad drag = a SYSTEM drag of the pad's document — the pad
    /// clipboard's `.oxdpad` bytes (audio embedded), written lazily to a temp
    /// file the first time a target reads the URL. Our own window recognises
    /// the session (`DrumsPadDragSession.sourcePad`, see the VST3 hosting
    /// view) and SWAPS / COPIES pads without touching the file; an Oxo
    /// Simple instance's editor, another Drums instance's pad or the Finder
    /// take the file. AppKit tracks the pointer from here; SwiftUI may never
    /// see the mouse-up, so the press state is reset now, `handedOff`
    /// swallows whatever it still reports, and the pad's note-off comes with
    /// the session's end (like the release used to).
    private func handOffPadDrag(name: String) {
        guard let event = NSApp.currentEvent, event.type == .leftMouseDragged,
              let view = event.window?.contentView,
              let data = drums.hostedPadDocumentData?(drums.slot(engine: drums.selectedEngine, pad: pad)) else { return }
        handedOff = true
        pressing = false
        drums.beginPadDrag(pad)
        let stem = (name.isEmpty ? "Pad \(pad + 1)" : name)
            .replacingOccurrences(of: "/", with: "-").replacingOccurrences(of: ":", with: "-")
        let session = DrumsPadDragSession(data: data, fileName: "\(stem).\(DrumsStore.padFileExtension)",
                                          sourcePad: pad, window: event.window) { [drums, pad] in
            handedOff = false
            drums.releasePad(pad)
            drums.cancelPadDrag()
        }
        let point = view.convert(event.locationInWindow, from: nil)
        let item = NSDraggingItem(pasteboardWriter: session)
        let iconSize: CGFloat = 32
        item.setDraggingFrame(NSRect(x: point.x - iconSize / 2, y: point.y - iconSize / 2,
                                     width: iconSize, height: iconSize),
                              contents: DrumsPadDragSession.icon)
        view.beginDraggingSession(with: [item], event: event, source: session)
    }
#else
    private var commandHeld: Bool { false }
#endif

    private func labelColor(selected: Bool, pressed: Bool) -> Color {
        theme.color(pressed ? .accentText : (selected ? .padSelectedLabel : .padLabel))
    }
}

#if os(iOS)
/// iPAD: the selected pad's MENU button (three lines, bottom-left, level
/// with the activity line) = the pad menu on a tap. Hit area = the corner
/// (`hitWidth` x `hitHeight`), canvas points.
private struct DrumsPadMenuButton: View {
    let color: Color
    let action: () -> Void
    private static let lineWidth: CGFloat = 12
    private static let lineHeight: CGFloat = 1.2
    private static let lineSpacing: CGFloat = 2
    private static let inset = CGSize(width: 7, height: 5)
    private static let hitWidth: CGFloat = 36
    private static let hitHeight: CGFloat = 30

    var body: some View {
        Button(action: action) {
            VStack(spacing: Self.lineSpacing) {
                ForEach(0..<3, id: \.self) { _ in
                    Capsule().fill(color).frame(width: Self.lineWidth, height: Self.lineHeight)
                }
            }
            .padding(.leading, Self.inset.width)
            .padding(.bottom, Self.inset.height)
            .frame(width: Self.hitWidth, height: Self.hitHeight, alignment: .bottomLeading)
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
    }
}
#endif

#if !canImport(UIKit)
/// One pad drag = one session (see `DrumsPadCell.handOffPadDrag`): the pad
/// document offered as `.fileURL` plus the legacy `NSFilenamesPboardType`,
/// both produced LAZILY (`.promised`) — the `.oxdpad` is written to the temp
/// folder on the first request; a drag that dies in the void, or lands on
/// a pad of its OWN window (the hosting view checks `sourcePad` / `window`
/// before it reads the pasteboard), writes nothing. The receiver reads the
/// bytes at the drop (Simple embeds the audio, Drums materializes it under
/// `$LIBRARY/User/Generated/Imported`), so the file need not outlive it. Operations: MOVE
/// (the in-window swap; a foreign target that only takes `.copy` still
/// gets it) and COPY (Option — AppKit narrows the mask to `.copy`, the
/// destination reads it as "copy the pad"). Kept alive by `current` until
/// the session ends.
final class DrumsPadDragSession: DrumsFileDragSession {
    static let icon = NSWorkspace.shared.icon(for: UTType(filenameExtension: DrumsStore.padFileExtension) ?? .data)

    /// The dragged pad of the SELECTED engine.
    let sourcePad: Int

    init(data: Data, fileName: String, sourcePad: Int, window: NSWindow?, onEnd: @escaping () -> Void) {
        self.sourcePad = sourcePad
        super.init(fileName: fileName, folderName: "OxoDrumsPadDrag", window: window, makeData: { data }, onEnd: onEnd)
    }
}

/// One PATTERNS chip drag (`DrumsSequencerPanel.handOffPatternDrag`): the
/// pattern as a MIDI file (`DrumsStore.patternMidiData`, made only when a
/// target reads it). Its own window SWAPS / COPIES (Option) patterns on a
/// chip without the file; out of the window it is a `.mid` (a DAW track,
/// the Finder, another instance's sequencer).
final class DrumsPatternDragSession: DrumsFileDragSession {
    static let icon = NSWorkspace.shared.icon(for: .midi)

    /// The dragged pattern of the SELECTED engine.
    let sourcePattern: Int

    init(fileName: String, sourcePattern: Int, window: NSWindow?, makeData: @escaping () -> Data?,
         onEnd: @escaping () -> Void) {
        self.sourcePattern = sourcePattern
        super.init(fileName: fileName, folderName: "OxoDrumsPatternDrag", window: window, makeData: makeData, onEnd: onEnd)
    }
}

/// A drag of a file made on demand (pad / pattern sessions): `.fileURL` +
/// the legacy `NSFilenamesPboardType`, both `.promised` — written once to a
/// temp folder on the first request. MOVE + COPY operations.
class DrumsFileDragSession: NSObject, NSPasteboardWriting, NSDraggingSource {
    private static let legacyFilenames = NSPasteboard.PasteboardType("NSFilenamesPboardType")
    private static var current: DrumsFileDragSession?

    /// The window the drag came from.
    private(set) weak var window: NSWindow?
    private let makeData: () -> Data?
    private let fileName: String
    private let folderName: String
    private let onEnd: () -> Void
    private var fileURL: URL?

    init(fileName: String, folderName: String, window: NSWindow?, makeData: @escaping () -> Data?,
         onEnd: @escaping () -> Void) {
        self.makeData = makeData
        self.fileName = fileName
        self.folderName = folderName
        self.window = window
        self.onEnd = onEnd
        super.init()
        Self.current = self
    }

    /// The drag came from `window`: this very instance.
    func isOwn(_ window: NSWindow?) -> Bool { window != nil && self.window === window }

    func writableTypes(for pasteboard: NSPasteboard) -> [NSPasteboard.PasteboardType] {
        [.fileURL, Self.legacyFilenames]
    }

    func writingOptions(forType type: NSPasteboard.PasteboardType,
                        pasteboard: NSPasteboard) -> NSPasteboard.WritingOptions {
        .promised
    }

    func pasteboardPropertyList(forType type: NSPasteboard.PasteboardType) -> Any? {
        switch type {
        case .fileURL: return (writtenFileURL() as NSURL?)?.pasteboardPropertyList(forType: type)
        case Self.legacyFilenames: return writtenFileURL().map { [$0.path] }
        default: return nil
        }
    }

    /// Written once per session, on the first request of either type.
    private func writtenFileURL() -> URL? {
        if let fileURL { return fileURL }
        let folder = FileManager.default.temporaryDirectory.appendingPathComponent(folderName, isDirectory: true)
        let url = folder.appendingPathComponent(fileName)
        do {
            guard let data = makeData() else { return nil }
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            try data.write(to: url, options: .atomic)
            fileURL = url
        } catch {
            fileURL = nil
        }
        return fileURL
    }

    func draggingSession(_ session: NSDraggingSession, sourceOperationMaskFor context: NSDraggingContext) -> NSDragOperation {
        [.move, .copy]
    }

    func draggingSession(_ session: NSDraggingSession, endedAt screenPoint: NSPoint, operation: NSDragOperation) {
        onEnd()
        if Self.current === self { Self.current = nil }
    }
}

/// Catches right / control clicks over a SwiftUI view and lets every other
/// event through to the SwiftUI gestures underneath (hitTest = nil). Shared
/// with the Browser's rows; the action gets the click's point in the view's
/// SwiftUI coordinates (y down) for a menu at the cursor.
/// PASS-THROUGH (`passThrough: true`, the dropdown's backdrop): its action
/// runs (closes the menu), then the right-click goes on to the catcher
/// UNDER the cursor — another pad / track tab / Browser row opens its own
/// menu at once. AppKit never hit-tests those under a SwiftUI backdrop, so
/// the live catchers are tracked here and the topmost visible one fires.
@MainActor
private final class MacRightClickRouter {
    static let shared = MacRightClickRouter()

    final class Target {
        weak var center: OxoTooltipCenter?
        var globalRect: CGRect = .zero
        var clipCanvasRect: CGRect?
        var layer = 0
        var passThrough = false
        var action: ((_ local: CGPoint, _ canvas: CGPoint) -> Void)?
    }

    private var targets: [ObjectIdentifier: Target] = [:]
    private var monitor: Any?

    func register(_ target: Target) {
        targets[ObjectIdentifier(target)] = target
        if monitor == nil {
            monitor = NSEvent.addLocalMonitorForEvents(matching: [.rightMouseDown, .leftMouseDown]) { [weak self] event in
                MainActor.assumeIsolated { self?.handle(event) ?? event }
            }
        }
    }

    func unregister(_ target: Target) {
        targets.removeValue(forKey: ObjectIdentifier(target))
        if targets.isEmpty, let monitor {
            NSEvent.removeMonitor(monitor)
            self.monitor = nil
        }
    }

    private func handle(_ event: NSEvent) -> NSEvent? {
        let secondary = event.type == .rightMouseDown
            || (event.type == .leftMouseDown && event.modifierFlags.contains(.control))
        guard secondary, let eventWindow = event.window else { return event }

        var cachedGlobal: [ObjectIdentifier: CGPoint] = [:]
        var cachedCanvas: [ObjectIdentifier: CGPoint] = [:]

        func points(for center: OxoTooltipCenter) -> (global: CGPoint, canvas: CGPoint)? {
            let cid = ObjectIdentifier(center)
            if let g = cachedGlobal[cid], let c = cachedCanvas[cid] { return (g, c) }
            guard let g = center.globalPoint(fromWindow: event.locationInWindow),
                  let c = center.hostPoint(fromWindow: event.locationInWindow) else { return nil }
            cachedGlobal[cid] = g
            cachedCanvas[cid] = c
            return (g, c)
        }

        func invoke(_ target: Target, globalPt: CGPoint, canvasPt: CGPoint, scale: CGFloat) {
            let s = max(scale, 0.001)
            let local = CGPoint(x: (globalPt.x - target.globalRect.minX) / s,
                                y: (globalPt.y - target.globalRect.minY) / s)
            target.action?(local, canvasPt)
        }

        func bestTarget(passThroughOnly: Bool) -> (Target, CGPoint, CGPoint, CGFloat)? {
            var best: (target: Target, global: CGPoint, canvas: CGPoint, scale: CGFloat)?
            for target in targets.values {
                guard target.passThrough == passThroughOnly,
                      let center = target.center, center.anchor?.window === eventWindow,
                      target.globalRect.width > 0, target.globalRect.height > 0,
                      let pts = points(for: center),
                      target.globalRect.contains(pts.global) else { continue }
                if !passThroughOnly {
                    if center.modalCovered && target.layer == 0 { continue }
                    if let clip = target.clipCanvasRect, !clip.contains(pts.canvas) { continue }
                }
                if let cur = best {
                    let area = target.globalRect.width * target.globalRect.height
                    let curArea = cur.target.globalRect.width * cur.target.globalRect.height
                    if target.layer > cur.target.layer || (target.layer == cur.target.layer && area < curArea) {
                        best = (target, pts.global, pts.canvas, center.canvasScale)
                    }
                } else {
                    best = (target, pts.global, pts.canvas, center.canvasScale)
                }
            }
            return best
        }

        if let pass = bestTarget(passThroughOnly: true) {
            invoke(pass.0, globalPt: pass.1, canvasPt: pass.2, scale: pass.3)
            if let under = bestTarget(passThroughOnly: false) {
                invoke(under.0, globalPt: under.1, canvasPt: under.2, scale: under.3)
            }
            return nil
        }

        if let hit = bestTarget(passThroughOnly: false) {
            invoke(hit.0, globalPt: hit.1, canvasPt: hit.2, scale: hit.3)
            return nil
        }
        return event
    }
}

struct RightClickCatcher: View {
    let action: (_ local: CGPoint, _ canvas: CGPoint) -> Void
    var passThrough = false

    @State private var target = MacRightClickRouter.Target()
    @Environment(\.oxoTooltipCenter) private var center
    @Environment(\.oxoWheelLayer) private var layer
    @Environment(\.oxoMacClipCanvasRect) private var clipCanvasRect

    init(action: @escaping (CGPoint) -> Void) { self.action = { local, _ in action(local) } }
    init(canvasAction: @escaping (CGPoint) -> Void) { self.action = { _, canvas in canvasAction(canvas) } }
    init(action: @escaping () -> Void) { self.action = { _, _ in action() } }
    init(passThrough: Bool, action: @escaping () -> Void) {
        self.action = { _, _ in action() }
        self.passThrough = passThrough
    }

    var body: some View {
        let _ = {
            target.center = center
            target.clipCanvasRect = clipCanvasRect
            target.layer = layer
            target.passThrough = passThrough
            target.action = action
        }()
        Color.clear
            .allowsHitTesting(false)
            .onGeometryChange(for: CGRect.self) { $0.frame(in: .global) } action: { rect in
                target.globalRect = rect
                MacRightClickRouter.shared.register(target)
            }
            .onAppear {
                if target.globalRect != .zero { MacRightClickRouter.shared.register(target) }
            }
            .onDisappear { MacRightClickRouter.shared.unregister(target) }
    }
}
#endif
