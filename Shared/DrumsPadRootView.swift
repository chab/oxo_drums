//
//  DrumsPadRootView.swift
//  Oxo Drums — iPAD ONLY: the root view (`DrumsRootView` hands over to it on
//  iOS; the plug-in keeps its one scaled canvas). Tuning: `DrumsPadL`.
//
//    +--------------------------------------------------+
//    | top bar (full width, fixed)                      |
//    +-----------+------------------------------------+-+
//    | Browser   | scene bar / sequencer / sampler    |s|  the column: the
//    | (fixed,   | (scaled to the width left, clipped,|t|  width left at its
//    |  closed = |  scrolled by the strip)            |r|  scale, scrolled by
//    |  the      |                                    |i|  the strip (one
//    |  TOOLBAR) |                                    |p|  finger)
//    +-----------+------------------------------------+-+
//    | pads bar  | pads 8 x 2 (fixed)                   |
//
//  Browser closed: the TOOLBAR (">" + the gate grid's tools), a fixed width
//  (`DrumsPadL.toolbarWidth`); scrolls when the window is too short.
//    +--------------------------------------------------+
//
//  Every zone shows ITS part of the `DrumsL` canvas (the panels keep their
//  canvas coordinates: gestures, `DrumsCanvasSpace` frames and dropdown
//  anchors stay canvas points). The dialog layer covers the window at its
//  own scale; `DrumsPadZoneMap` moves canvas anchors onto it.
//

#if os(iOS)
import SwiftUI
import UIKit

struct DrumsPadRootView: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore
    @Environment(\.displayScale) private var displayScale
    /// Session only: the Browser starts open.
    @State private var browserOpen = DrumsPadRootView.debugStart("OXO_DEBUG_BROWSER_CLOSED") == nil
    /// The mixer folded an open Browser away: closing it reopens the Browser,
    /// unless the user opened / hid it in between.
    @State private var reopenBrowserAfterMixer = false
    /// The column's scroll position in DESIGN points: the same content stays
    /// on top when the column's scale changes (Browser open / closed).
    @State private var scrollY = CGFloat(Double(DrumsPadRootView.debugStart("OXO_DEBUG_SCROLL") ?? "") ?? 0)

    /// DEBUG screenshots (simulator launch env): `OXO_DEBUG_BROWSER_CLOSED=1`,
    /// `OXO_DEBUG_SCROLL=<design points>`, `OXO_DEBUG_MIXER=1`. Release: always nil.
    private static func debugStart(_ key: String) -> String? {
#if DEBUG
        ProcessInfo.processInfo.environment[key]
#else
        nil
#endif
    }

    var body: some View {
        GeometryReader { geo in
            let g = DrumsPadGeometry(size: geo.size, browserOpen: browserOpen)
            let _ = g.zoneValues.publish()
            let scroll = min(max(0, scrollY), g.maxScroll)
            let map = DrumsPadZoneMap(geometry: g, scrollY: scroll)
            let theme = store.knobTheme
            ZStack(alignment: .topLeading) {
                theme.color(.bg).ignoresSafeArea()
                if let image = store.knobBackgroundImage {
                    OxoBackgroundImageView(image: image, canvas: geo.size)
                        .opacity(theme.number(.backgroundImageAlpha))
                }

                // SEQUENCER + SAMPLER (scrolled).
                DrumsPadZone(visible: map.columnVisible, scale: g.columnScale) {
                    DrumsPadColumn(store: store, drums: drums)
                }
                .offset(x: g.leftWidth, y: g.middleY)

                // BROWSER: pushed out to the left (its right edge on the
                // column's left edge) while the bar fades in.
                DrumsPadZone(visible: DrumsL.browser, scale: g.browserScale) {
                    DrumsPadBrowserHeader { userSetBrowserOpen(false) }
                        .oxoPlace(DrumsL.Browser.hideHeader)
                    DrumsBrowserPanel(store: store, drums: drums)
                }
                .frame(width: g.leftWidth, height: g.middleHeight, alignment: .topTrailing)
                .clipped()
                .opacity(browserOpen ? 1 : 0)
                .allowsHitTesting(browserOpen)
                .offset(y: g.middleY)
                DrumsPadToolbar(drums: drums) { userSetBrowserOpen(true) }
                    .frame(width: g.leftWidth, height: g.middleHeight)
                    .clipped()
                    .opacity(browserOpen ? 0 : 1)
                    .allowsHitTesting(!browserOpen)
                    .offset(y: g.middleY)

                if g.maxScroll > 0 {
                    DrumsPadScrollStrip(viewportHeight: g.middleHeight,
                                        contentHeight: DrumsL.column.h * g.columnScale,
                                        offset: Binding(get: { scroll * g.columnScale },
                                                        set: { scrollY = $0 / g.columnScale }))
                        .frame(width: DrumsPadL.scrollStripWidth, height: g.middleHeight)
                        .offset(x: g.size.width - DrumsPadL.scrollStripWidth, y: g.middleY)
                }

                // PADS (fixed, bottom). Keyed by the order and the zone's
                // height: the cells move.
                DrumsPadZone(visible: DrumsL.pads, scale: g.topScale) {
                    DrumsPadsPanel(store: store, drums: drums)
                }
                .id("\(store.padLayoutOrder.rawValue)/\(Int(g.padsDesignHeight.rounded()))")
                .offset(y: g.size.height - g.padsHeight)

                // TOP BAR (fixed).
                DrumsPadZone(visible: DrumsL.topBar, scale: g.topScale) {
                    DrumsPadTopBar(store: store, drums: drums)
                }

                // Dialogs, dropdowns, the scene editor: over the window.
                DrumsPadOverlays(store: store, drums: drums, layerSize: g.layerSize)
                    .frame(width: g.layerSize.width, height: g.layerSize.height)
                    .scaleEffect(g.layerScale, anchor: .topLeading)
                    .frame(width: g.size.width, height: g.size.height, alignment: .topLeading)
                    .environment(\.drumsCanvasToLayer, DrumsCanvasToLayer(map: map.toLayer))
            }
            .environment(\.oxoTheme, theme)
            .environment(\.drumsHostedZoomScale, g.topScale)
            .environment(\.drumsPadZoneValues, g.zoneValues)
            .frame(width: geo.size.width, height: geo.size.height, alignment: .topLeading)
            .clipped()
        }
        // The bottom inset (home indicator) is used too: AUM maximized left
        // an empty strip there.
        .ignoresSafeArea(.container, edges: .bottom)
        .ignoresSafeArea(.keyboard, edges: .bottom)
        // Opening the mixer folds the Browser away (as HIDE BROWSER does);
        // closing it brings back what was there.
        .onChange(of: drums.mixerVisible) { _, visible in
            if visible {
                reopenBrowserAfterMixer = browserOpen
                if browserOpen { setBrowserOpen(false) }
            } else {
                if reopenBrowserAfterMixer && !browserOpen { setBrowserOpen(true) }
                reopenBrowserAfterMixer = false
            }
        }
#if DEBUG
        .onAppear {
            debugOpenDropdown()
        }
#endif
        .overlay {
            // Simple's save-name prompt replaces the whole UI (unscaled).
            if let request = store.dialog, request.kind == .prompt, request.prefersFullscreen {
                SamplerFullscreenPrompt(store: store, request: request)
                    .id(request.id)
            }
        }
    }

#if DEBUG
    /// `OXO_DEBUG_DROPDOWN=pad|lane|browser|track|menu|wave`: a test menu
    /// under that element (the zone mapping, checked on a screenshot).
    private func debugOpenDropdown() {
        if Self.debugStart("OXO_DEBUG_NOTES") != nil {
            // A few notes, two selected, SELECT lit: the tools' look.
            for (pad, step, length) in [(0, 0, 1), (0, 4, 2), (1, 8, 1), (2, 2, 3), (3, 12, 1)] {
                drums.writeCell(pad: pad, lane: .gate, step: step, value: length)
            }
            drums.setGateSelection([DrumsGateCell(pad: 0, step: 4), DrumsGateCell(pad: 2, step: 2)])
            drums.gateTool = .select
        }
        if Self.debugStart("OXO_DEBUG_LANE_OPEN") != nil || Self.debugStart("OXO_DEBUG_DROPDOWN") == "lane" {
            drums.laneExpanded = true
        }
        if Self.debugStart("OXO_DEBUG_MIXER") != nil {
            // The mixer open, a few sends up: its rows' and FX's look.
            drums.mixerVisible = true
            for (pad, fx, value) in [(0, 0, 60), (1, 1, 40), (2, 2, 100), (5, 0, 25)] { drums.engines[0].fx.sends[pad][fx] = value }
        }
        guard let which = Self.debugStart("OXO_DEBUG_DROPDOWN") else { return }
        let anchor: DropdownAnchor
        switch which {
        case "pad": anchor = .frame(DrumsL.Pads.cell(5).cgRect)
        case "lane": anchor = .frame(DrumsL.Sequencer.laneKindField.cgRect)
        case "browser": anchor = .frame(DrumsL.Browser.filesHeader.cgRect)
        case "menu": anchor = .menu
        case "wave": anchor = .beside(CGRect(x: OxoL.Wave.block.x + 70, y: OxoL.Wave.block.maxY - 12, width: 40, height: 12))
        default: anchor = .frame(DrumsL.Engines.tab(1).cgRect)
        }
        let items = (1...4).map { DropdownItem(label: "Debug \(which) \($0)", action: {}) }
        DispatchQueue.main.asyncAfter(deadline: .now() + 1) {
            store.dropdown = DropdownRequest(items: items, width: 170, anchor: anchor)
        }
    }
#endif

    /// HIDE BROWSER / the toolbar's open: the user's choice wins over the
    /// mixer's memory.
    private func userSetBrowserOpen(_ open: Bool) {
        reopenBrowserAfterMixer = false
        setBrowserOpen(open)
    }

    private func setBrowserOpen(_ open: Bool) {
        withAnimation(.easeInOut(duration: DrumsPadL.browserAnimationSeconds)) {
            browserOpen = open
        }
    }
}

// MARK: - Geometry

/// Every zone's place on screen for a window size (see the file header).
struct DrumsPadGeometry {
    let size: CGSize
    /// Top bar and pads: the full canvas width on the window's.
    let topScale: CGFloat
    let topHeight: CGFloat
    let padsHeight: CGFloat
    /// Design: the pads zone's height.
    let padsDesignHeight: CGFloat
    /// The room between the top bar and the pads (Browser, column, strip).
    let middleY: CGFloat
    let middleHeight: CGFloat
    /// The Browser (open) or its bar (closed).
    let leftWidth: CGFloat
    let browserScale: CGFloat
    let browserDesignHeight: CGFloat
    /// The column: the width left beside the Browser and the strip.
    let columnScale: CGFloat
    let columnVisibleHeight: CGFloat
    /// The dialog layer: `DrumsPadL.dialogScale`, smaller on a narrow window.
    let layerScale: CGFloat

    init(size: CGSize, browserOpen: Bool) {
        self.size = size
        topScale = Self.safe(size.width / DrumsL.canvasWidth)
        topHeight = DrumsL.topBarHeight * topScale
        padsDesignHeight = Self.padsDesignHeight(size: size, topScale: topScale)
        padsHeight = padsDesignHeight * topScale
        middleY = topHeight
        middleHeight = max(1, size.height - topHeight - padsHeight)
        leftWidth = browserOpen ? DrumsPadL.browserWidth : DrumsPadL.toolbarWidth
        browserScale = DrumsPadL.browserScale
        browserDesignHeight = middleHeight / browserScale
        columnScale = Self.safe((size.width - leftWidth - DrumsPadL.scrollStripWidth) / DrumsL.column.w)
        columnVisibleHeight = middleHeight / columnScale
        layerScale = Self.safe(min(DrumsPadL.dialogScale, size.width / DrumsPadL.dialogMinWidth))
    }

    /// Design points the column scrolls by.
    var maxScroll: CGFloat { max(0, DrumsL.column.h - columnVisibleHeight) }
    var layerSize: CGSize { CGSize(width: size.width / layerScale, height: size.height / layerScale) }

    /// The live values `DrumsL` reads (the Browser's and the pads zone's
    /// heights).
    var zoneValues: DrumsPadZoneValues {
        DrumsPadZoneValues(browserDesignHeight: browserDesignHeight, padsHeight: padsDesignHeight)
    }

    private static func safe(_ value: CGFloat) -> CGFloat { value.isFinite && value > 0 ? value : 1 }

    /// The pads zone (design): `padsMinHeight`, grown by the room the column
    /// leaves under it with the Browser CLOSED (the widest column, the
    /// tallest content: opening the Browser never resizes the pads), a cell
    /// at most `padsMaxCellAspect` times as tall as it is wide.
    private static func padsDesignHeight(size: CGSize, topScale: CGFloat) -> CGFloat {
        let minHeight = DrumsPadL.padsMinHeight
        let columnScale = safe((size.width - DrumsPadL.toolbarWidth - DrumsPadL.scrollStripWidth) / DrumsL.column.w)
        let spare = size.height - (DrumsL.topBarHeight + minHeight) * topScale - DrumsL.column.h * columnScale
        let pads = DrumsL.Pads.self
        let maxHeight = pads.cellWidth * DrumsPadL.padsMaxCellAspect * CGFloat(pads.rows)
            + pads.gap * CGFloat(pads.rows - 1) + pads.margin * 2
        let height = min(minHeight + max(0, spare) / topScale, maxHeight)
        return height.isFinite ? max(minHeight, height) : minHeight
    }
}

/// Canvas rect -> dialog layer rect: the zone holding the rect's centre
/// (top bar, Browser, column, pads — distinct canvas rects) places it at
/// that zone's scale and scroll.
struct DrumsPadZoneMap {
    let geometry: DrumsPadGeometry
    let scrollY: CGFloat

    var columnVisible: OxoRect {
        let column = DrumsL.column
        return OxoRect(column.x, column.y + scrollY, column.w, geometry.columnVisibleHeight)
    }

    /// (canvas rect shown, scale, screen origin) of the zone holding `point`.
    private func zone(at point: CGPoint) -> (visible: OxoRect, scale: CGFloat, origin: CGPoint) {
        let g = geometry
        if DrumsL.pads.cgRect.contains(point) {
            return (DrumsL.pads, g.topScale, CGPoint(x: 0, y: g.size.height - g.padsHeight))
        }
        if DrumsL.column.cgRect.contains(point) {
            return (columnVisible, g.columnScale, CGPoint(x: g.leftWidth, y: g.middleY))
        }
        if DrumsL.browser.cgRect.contains(point) {
            // The open Browser's right edge sits on the column's left edge.
            let x = g.leftWidth - DrumsL.browser.w * g.browserScale
            return (DrumsL.browser, g.browserScale, CGPoint(x: x, y: g.middleY))
        }
        return (DrumsL.topBar, g.topScale, .zero)
    }

    func toLayer(_ rect: CGRect) -> CGRect {
        let zone = zone(at: CGPoint(x: rect.midX, y: rect.midY))
        let k = zone.scale / geometry.layerScale
        let originX = zone.origin.x / geometry.layerScale, originY = zone.origin.y / geometry.layerScale
        return CGRect(x: originX + (rect.minX - zone.visible.x) * k,
                      y: originY + (rect.minY - zone.visible.y) * k,
                      width: rect.width * k, height: rect.height * k)
    }
}

// MARK: - Zone

/// One zone: the canvas rect `visible` at `scale`, laid out from its
/// top-left (the caller offsets it). The content is placed in CANVAS
/// coordinates (`oxoPlace`), like on the plug-in's canvas.
private struct DrumsPadZone<Content: View>: View {
    let visible: OxoRect
    let scale: CGFloat
    @ViewBuilder let content: Content
    @Environment(\.displayScale) private var displayScale

    var body: some View {
        ZStack(alignment: .topLeading) {
            content
        }
        .frame(width: DrumsL.canvas.w, height: DrumsL.canvas.h, alignment: .topLeading)
        .coordinateSpace(name: DrumsCanvasSpace)
        .offset(x: -visible.x, y: -visible.y)
        .frame(width: visible.w, height: visible.h, alignment: .topLeading)
        .clipped()
        .contentShape(Rectangle())
        .environment(\.oxoPixelGrid, scale * displayScale)
        .scaleEffect(scale, anchor: .topLeading)
        .frame(width: visible.w * scale, height: visible.h * scale, alignment: .topLeading)
    }
}

// MARK: - Zone contents

/// The top bar's pieces (the plug-in canvas' first rows).
private struct DrumsPadTopBar: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        theme.color(.topbarBg)
            .oxoPlace(DrumsL.topBar)
        OxoTopBar(store: store, leftGroupShift: DrumsL.TopBar.leftGroupShift,
                  presetNameRect: DrumsL.TopBar.presetName.offsetBy(dx: -DrumsL.TopBar.simpleBarX, dy: 0))
            .frame(width: OxoL.app.w, height: OxoL.app.h)
            .oxoPlace(OxoRect(DrumsL.TopBar.simpleBarX, 0, OxoL.app.w, OxoL.app.h), .topLeading)
            .frame(width: DrumsL.canvas.w, height: DrumsL.topBar.h, alignment: .topLeading)
            .clipped()
        DrumsEngineTabs(store: store, drums: drums)
        if !store.isMIDILearnActive {
            DrumsRecButton(drums: drums)
                .oxoPlace(DrumsL.TopBar.rec)
        }
        DrumsMidiInCaptureButton(store: store)
            .oxoPlace(DrumsL.TopBar.midiInCapture)
        DrumsMixerButton(drums: drums)
            .oxoPlace(DrumsL.Engines.mixerButton)
    }
}

/// The scrolled column: scene bar, sequencer (or mixer), the Simple panel,
/// and the audio editor / EQ over the sampler zone.
private struct DrumsPadColumn: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore

    var body: some View {
        // The MIXER covers the scene bar too (its room for the FX).
        if drums.mixerVisible {
            DrumsMixerPanel(store: store, drums: drums)
        } else {
            DrumsSceneBar(store: store, drums: drums)
            DrumsSequencerPanel(store: store, drums: drums)
        }
        OxoAppView(store: store, showsTopBar: false, showsDialogLayer: false)
            .oxoPlace(DrumsL.simplePanel)
        if !store.isProUnlocked && !drums.selectedPadIsFreeTierPad {
            UnlockOverlay(store: store, rect: DrumsL.simple(OxoL.panel))
        }
        SamplerDialogLayer(store: store, parts: .zoneEditors)
            .frame(width: DrumsL.canvas.w, height: DrumsL.canvas.h)
    }
}

/// Everything that covers the window: Simple's dialogs and dropdowns, the
/// scene editor.
private struct DrumsPadOverlays: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore
    let layerSize: CGSize

    var body: some View {
        ZStack(alignment: .topLeading) {
            SamplerDialogLayer(store: store, parts: .overlays)
                .frame(width: layerSize.width, height: layerSize.height)
                .environment(\.drumsSampleZoneLeadingInset, DrumsL.simpleOrigin.x)
                .environment(\.drumsSampleZoneTopInset, DrumsL.simpleOrigin.y)
                .environment(\.drumsTopBarLeftShift, DrumsL.TopBar.leftGroupShift)
            if let request = drums.sceneEditor {
                DrumsSceneEditorDialog(drums: drums, request: request)
                    .id(request.id)
                    .frame(width: layerSize.width, height: layerSize.height)
            }
            if drums.chordEditorOpen {
                DrumsChordMemoryDialog(store: store, drums: drums)
                    .frame(width: layerSize.width, height: layerSize.height)
            }
        }
    }
}

// MARK: - Browser header / bar

/// "< HIDE BROWSER" over the FOLDERS / FILES columns (Browser zone, canvas
/// coordinates): folds the Browser into its bar.
private struct DrumsPadBrowserHeader: View {
    let action: () -> Void
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        Button(action: action) {
            HStack(spacing: 6) {
                Image(systemName: "chevron.left")
                    .font(.system(size: 10, weight: .bold))
                Text("HIDE BROWSER")
                    .font(.system(size: 10, weight: .bold))
                    .kerning(1.2)
                Spacer(minLength: 0)
            }
            .foregroundStyle(theme.color(.groupLabel))
            .padding(.leading, 4)
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .leading)
            .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
    }
}

/// The closed Browser = the TOOLBAR: ">" on top (opens the Browser), the
/// gate grid's tools in the middle (`DrumsGateTool`, lit = the current
/// one), then CLONE (the selection copied after itself, then SELECT).
private struct DrumsPadToolbar: View {
    @Bindable var drums: DrumsStore
    let openBrowser: () -> Void
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        // A window too short for the centred layout: ">" on top, the tools
        // under it, scrolled (they would spill over the top bar otherwise).
        ViewThatFits(in: .vertical) {
            VStack(spacing: 0) {
                openButton
                Spacer(minLength: 0)
                tools
                Spacer(minLength: 0)
                // Balances the ">" row: the tools sit in the middle.
                Color.clear.frame(height: 44)
            }
            ScrollView(.vertical, showsIndicators: false) {
                VStack(spacing: 0) {
                    openButton
                    tools
                        .padding(.bottom, DrumsPadL.toolbarPadding)
                }
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .top)
        .background(theme.color(.browserBg).opacity(0.6))
    }

    private var openButton: some View {
        Button(action: openBrowser) {
            Image(systemName: "chevron.right")
                .font(.system(size: 16, weight: .bold))
                .foregroundStyle(theme.color(.groupLabel))
                .frame(maxWidth: .infinity, minHeight: 44)
                .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
    }

    private var tools: some View {
        VStack(spacing: DrumsPadL.toolbarSpacing) {
            recButton
            mixerButton
                .padding(.bottom, DrumsPadL.toolbarGroupSpacing - DrumsPadL.toolbarSpacing)
            ForEach(DrumsGateTool.allCases, id: \.self) { tool in
                toolButton(tool.systemImage, lit: drums.gateTool == tool, enabled: true) {
                    drums.gateTool = tool
                }
            }
            toolButton("plus.square.on.square", lit: false, enabled: !drums.selectedGateNotes.isEmpty) {
                if drums.cloneGateSelection() { drums.gateTool = .select }
            }
            .padding(.top, DrumsPadL.toolbarSpacing)
        }
    }

    private var recButton: some View {
        let active = drums.liveRecord
        return Button(action: { withoutAnimation { drums.toggleLiveRecord() } }) {
            HStack(spacing: 5) {
                Circle()
                    .fill(active ? theme.color(.buttonLitText) : theme.color(.seqButtonText).opacity(0.7))
                    .frame(width: 8, height: 8)
                Text("Rec")
                    .font(.system(size: 13, weight: .semibold))
                    .lineLimit(1)
            }
            .foregroundStyle(theme.color(active ? .buttonLitText : .seqButtonText))
            .frame(width: DrumsPadL.toolbarButtonWidth, height: DrumsPadL.toolbarButtonHeight)
            .background(theme.color(active ? .buttonLitBg : .seqButtonBg))
            .clipShape(RoundedRectangle(cornerRadius: 4))
            .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
    }

    private var mixerButton: some View {
        let active = drums.mixerVisible
        return Button(action: { withoutAnimation { drums.toggleMixer() } }) {
            Image(systemName: "slider.vertical.3")
                .font(.system(size: 18, weight: .semibold))
                .foregroundStyle(theme.color(active ? .buttonLitText : .seqButtonText))
                .frame(width: DrumsPadL.toolbarButtonWidth, height: DrumsPadL.toolbarButtonHeight)
                .background(theme.color(active ? .buttonLitBg : .seqButtonBg))
                .clipShape(RoundedRectangle(cornerRadius: 4))
                .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
    }

    private func toolButton(_ systemImage: String, lit: Bool, enabled: Bool,
                            action: @escaping () -> Void) -> some View {
        Button(action: { withoutAnimation(action) }) {
            Image(systemName: systemImage)
                .font(.system(size: 18, weight: .semibold))
                .foregroundStyle(theme.color(lit ? .accentText : .seqButtonText))
                .frame(width: DrumsPadL.toolbarButtonWidth, height: DrumsPadL.toolbarButtonHeight)
                .background(theme.color(lit ? .accent : .seqButtonBg))
                .clipShape(RoundedRectangle(cornerRadius: 4))
                .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
        .disabled(!enabled)
        .opacity(enabled ? 1 : 0.35)
    }
}

// MARK: - Scroll strip

/// Oxo Sample's side scroll zone (`DrumsScrollBar`): no handle — a swipe
/// grabs the column 1:1, like dragging the background itself (drag down =
/// content moves down), in a strip where no panel gesture can steal it.
/// Invisible: the background shows.
private struct DrumsPadScrollStrip: View {
    let viewportHeight: CGFloat
    let contentHeight: CGFloat
    /// Screen points (0 = top).
    @Binding var offset: CGFloat
    @State private var dragStartOffset: CGFloat?
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        let maxOffset = max(0, contentHeight - viewportHeight)
        // A real backing layer: transparent areas may drop gestures.
        ZStack {
            Color.white.opacity(0.001)
            gripIcon
                .opacity(0.55)
                .offset(y: maxOffset / 2 - offset)
                .allowsHitTesting(false)
        }
        .clipped()
        .contentShape(Rectangle())
        .gesture(
            DragGesture(minimumDistance: 0)
                .onChanged { value in
                    if dragStartOffset == nil { dragStartOffset = min(max(0, offset), maxOffset) }
                    guard maxOffset > 0, let start = dragStartOffset else { return }
                    offset = min(max(0, start - value.translation.height), maxOffset)
                }
                .onEnded { value in
                    defer { dragStartOffset = nil }
                    guard maxOffset > 0, let start = dragStartOffset else { return }
                    // Momentum toward where the flick was heading, eased
                    // out, clamped (no rubber band).
                    let projected = min(max(0, start - value.predictedEndTranslation.height), maxOffset)
                    withAnimation(.easeOut(duration: 0.45)) {
                        offset = projected
                    }
                }
        )
    }

    private var gripIcon: some View {
        VStack(spacing: 5) {
            ForEach(0..<4, id: \.self) { _ in
                HStack(spacing: 5) {
                    Circle().frame(width: 3, height: 3)
                    Circle().frame(width: 3, height: 3)
                }
            }
        }
        .foregroundStyle(theme.color(.groupLabel))
    }
}

#endif
