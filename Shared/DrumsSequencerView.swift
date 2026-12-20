//
//  DrumsSequencerView.swift
//  Oxo Drums — the Sequencer panel (DrumsL.Sequencer): 16 GATE rows (Pad 16
//  at the top down to Pad 1, name + M / S + one PAGE of 16 step cells), ONE
//  parameter lane for the selected pad (kind in a dropdown), the PATTERN row
//  (resolution, direction, Last A / P / L modes, CHORD MEMORY, x2 / 2 /
//  shift tools) and the PATTERNS row (16 patterns, quantized launch, length,
//  Copy / Swap / Clear). Swing + RESYNC + the scenes live in the SCENE BAR
//  above (DrumsSceneBar.swift), preset-wide.
//
//  Model = `DrumsStore.pattern` (the selected engine's current pattern),
//  edited optimistically and pushed to the engine through
//  `DrumsStore.hostedPatternEdit`. Cells are STATIC views whose colours
//  change (playhead included): no per-tick geometry, see Simple's AGENTS
//  "No per-tick SwiftUI geometry animation in the hosted mac editor".
//  Painting: one gesture surface over the whole gate grid (mac: the Geist
//  tools of DrumsGateGestures.swift — pencil, eraser, selection, move / copy,
//  lane value; iPad: the same edits through the toolbar's tools,
//  DrumsPadGateSurface.swift) and
//  one over the lane (drag = value from the pointer height, column from x).
//

import SwiftUI
#if os(macOS)
import AppKit
import UniformTypeIdentifiers
#endif

/// The rows' wash: the selected pad's row (`seq_row_selected_bg`) and the
/// HOVERED one (the same colour, much dimmer). Its own view: a hover move
/// re-renders these 16 rects only.
private struct DrumsRowWash: View {
    let drums: DrumsStore
    var rowHeight: CGFloat = DrumsL.Sequencer.rowHeight
    @Environment(\.oxoTheme) private var theme

    private typealias L = DrumsL.Sequencer
    static let hoverOpacity = 0.3

    var body: some View {
        let selected = drums.selectedPad, hovered = drums.hoveredPad
        let color = theme.color(.seqRowSelectedBg)
        ZStack(alignment: .topLeading) {
            ForEach(0..<L.rowCount, id: \.self) { row in
                let pad = L.pad(ofRow: row)
                Rectangle()
                    .fill(pad == selected ? color : pad == hovered ? color.opacity(Self.hoverOpacity) : Color.clear)
                    .oxoPlace(L.rowBand(row: row, rowHeight: rowHeight))
            }
        }
        .allowsHitTesting(false)
    }
}

#if os(macOS)
private final class DrumsRowHoverBox {
    let id = UUID()
    var onRow: (Int?) -> Void = { _ in }
}

/// The gate rows' HOVER (`DrumsStore.hoveredPad`): driven by the root
/// canvas pointer tracker (unscaled AppKit tracking area above `scaleEffect`,
/// so row hover works at every zoom factor with zero extra NSViewRepresentable).
private struct DrumsRowHoverTracker: View {
    let onRow: (Int?) -> Void
    @Environment(\.oxoTooltipCenter) private var center
    @State private var box = DrumsRowHoverBox()

    var body: some View {
        let _ = { box.onRow = onRow }()
        Color.clear
            .allowsHitTesting(false)
            .onAppear {
                guard let activeCenter = center else { return }
                activeCenter.setPointerObserver(id: box.id) { [box, weak activeCenter] event in
                    guard let event, activeCenter?.modalCovered != true, activeCenter?.dropdownOpen != true else {
                        box.onRow(nil)
                        return
                    }
                    let band = DrumsL.Sequencer.rowsBand.cgRect
                    guard band.contains(event.canvasPoint), band.height > 0 else {
                        box.onRow(nil)
                        return
                    }
                    let count = DrumsL.Sequencer.rowCount
                    let row = Int(((event.canvasPoint.y - band.minY) / band.height * CGFloat(count)).rounded(.down))
                    box.onRow((0..<count).contains(row) ? row : nil)
                }
            }
            .onDisappear {
                center?.removePointerObserver(id: box.id)
                box.onRow(nil)
            }
    }
}
#endif

struct DrumsSequencerPanel: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore

    var body: some View {
#if os(iOS)
        DrumsSequencerContent(store: store, drums: drums, laneOpen: drums.laneExpanded ? 1 : 0)
            .animation(.easeInOut(duration: DrumsPadL.browserAnimationSeconds), value: drums.laneExpanded)
#else
        DrumsSequencerContent(store: store, drums: drums, laneOpen: 1)
#endif
    }
}

private struct DrumsSequencerContent: View, Animatable {
    let store: SampleStore
    let drums: DrumsStore
    var laneOpen: CGFloat
    @Environment(\.oxoTheme) private var theme
#if os(macOS)
    /// A PATTERNS chip press became a system drag (`handOffPatternDrag`).
    @State private var patternHandedOff = false
    private static let patternDragThreshold: CGFloat = 3
#endif
#if os(iOS)
    private static let toggleOutlined = true
#else
    private static let toggleOutlined = false
#endif

    var animatableData: CGFloat {
        get { laneOpen }
        set { laneOpen = newValue }
    }

    private typealias L = DrumsL.Sequencer
    private var rowH: CGFloat { L.rowHeight(laneOpen: laneOpen) }

    var body: some View {
        let h = rowH
        ZStack(alignment: .topLeading) {
            RoundedRectangle(cornerRadius: OxoL.panelCornerRadius)
                .fill(theme.color(.seqBg))
                .oxoPlace(L.plate)
            // Wash under the grid: the selected pad's row (static rects whose
            // colour changes) and the hovered one, dimmer. The playhead is per
            // LANE (polymetric), drawn by CALayers under the cells (`playheadLayers`).
            DrumsRowWash(drums: drums, rowHeight: h)
            playheadLayers
            DrumsGateCanvas(pads: drums.pattern.pads, selectedPad: drums.selectedPad, selection: drums.selectedGateCells,
                            ghosts: drums.gateGhosts, viewport: drums.viewport, colors: DrumsGridColors(theme))
                .equatable()
                .oxoPlace(L.grid(rowHeight: h))
            ruler
            barCounter
            gateRows
            gateMarquee
            #if os(macOS)
            DrumsGateMouseSurface(drums: drums, selectedPadWaveCount: selectedPadWaveCount)
                .oxoPlace(L.grid)
            #else
            DrumsPadGateSurface(drums: drums)
                .oxoPlace(L.grid(rowHeight: h))
            #endif
            DrumsToggleColumnSurface(drums: drums, kind: .mute, rowHeight: h)
                .oxoPlace(L.muteColumn(rowHeight: h))
            DrumsToggleColumnSurface(drums: drums, kind: .solo, rowHeight: h)
                .oxoPlace(L.soloColumn(rowHeight: h))
            gateLastStepMarkers
            #if os(iOS)
            if laneOpen > 0.001 {
                let clip = L.laneClip(laneOpen: laneOpen)
                ZStack(alignment: .topLeading) {
                    lane
                    laneLastStepMarker
                }
                .offset(y: clip.y - L.laneY)
                .opacity(laneOpen)
                .allowsHitTesting(drums.laneExpanded)
                .mask(Rectangle().oxoPlace(clip))
            }
            #else
            lane
            laneLastStepMarker
            #endif
            toolsRow
            patternsRow
            #if os(macOS)
            DrumsRowHoverTracker { row in
                let pad = row.map(L.pad(ofRow:))
                if drums.hoveredPad != pad { drums.hoveredPad = pad }
            }
            .oxoPlace(L.rowsBand)
            .onDisappear { drums.hoveredPad = nil }
            ForEach(0..<L.rowCount, id: \.self) { row in
                RightClickCatcher { openRowMenu(L.pad(ofRow: row)) }
                    .oxoPlace(L.name(row: row))
            }
            ForEach(0..<DrumsStore.patternsPerEngine, id: \.self) { index in
                RightClickCatcher { openPatternMenu(index) }
                    .oxoPlace(L.patternButton(index))
            }
            #endif
        }
    }

    // MARK: Clipboard menus (the system pasteboard: another instance pastes too)

    /// A row name's menu: this pad's EVENTS (every lane) in the pattern
    /// shown. Selects the pad first (the pads' menu rule).
    private func openRowMenu(_ pad: Int) {
        drums.selectPad(pad)
        let items: [DropdownItem] = [
            DropdownItem(label: "Copy events", action: { drums.copyPadEventsToClipboard(pad) }),
            DropdownItem(label: "Paste events", action: { drums.pastePadEventsFromClipboard(pad) },
                         enabled: drums.canPasteSequencer(.padEvents)),
        ]
        store.dropdownSubmenu = nil
        store.dropdown = DropdownRequest(items: items, width: 170,
                                         anchor: .frame(L.name(row: L.row(ofPad: pad), rowHeight: L.rowHeight(for: drums)).cgRect))
    }

    /// A PATTERNS chip's menu: that pattern (no switch).
    private func openPatternMenu(_ index: Int) {
        var items: [DropdownItem] = [
            DropdownItem(label: "Copy pattern", action: { drums.copyPatternToClipboard(index) }),
            DropdownItem(label: "Paste pattern", action: { drums.pastePatternFromClipboard(index) },
                         enabled: drums.canPasteSequencer(.pattern)),
            DropdownItem(label: "Clear pattern", action: { requestClearPattern(index) }),
        ]
#if os(macOS)
        items += [
            DropdownItem(label: "", action: {}, isSeparator: true),
            DropdownItem(label: "Import MIDI file...", action: { chooseMidiFile(intoPattern: index) }),
            DropdownItem(label: "Export MIDI file...", action: { exportMidiFile(index) },
                         enabled: drums.patternHasEvents(index)),
        ]
#endif
        store.dropdownSubmenu = nil
        store.dropdown = DropdownRequest(items: items, width: 150, anchor: .frame(L.patternButton(index).cgRect))
    }

#if os(macOS)
    /// "Import MIDI file...": the OS panel, then the file REPLACES pattern
    /// `index` (`DrumsStore.importMidiFile`).
    private func chooseMidiFile(intoPattern index: Int) {
        let panel = NSOpenPanel()
        panel.canChooseDirectories = false
        panel.canChooseFiles = true
        panel.allowsMultipleSelection = false
        panel.allowedContentTypes = [.midi]
        panel.message = "Import into pattern \(index + 1)"
        let done: (NSApplication.ModalResponse) -> Void = { response in
            guard response == .OK, let url = panel.urls.first else { return }
            drums.importMidiFile(url, intoPattern: index)
        }
        if let window = NSApp.keyWindow ?? NSApp.mainWindow {
            panel.beginSheetModal(for: window, completionHandler: done)
        } else {
            panel.begin(completionHandler: done)
        }
    }

    /// "Export MIDI file...": pattern `index` as a MIDI file (what the
    /// sequencer plays, `DrumsStore.patternMidiData`) where the user says.
    private func exportMidiFile(_ index: Int) {
        let panel = NSSavePanel()
        panel.allowedContentTypes = [.midi]
        panel.nameFieldStringValue = drums.patternMidiFileName(index)
        panel.message = "Export pattern \(index + 1)"
        let done: (NSApplication.ModalResponse) -> Void = { response in
            guard response == .OK, let url = panel.url else { return }
            guard let data = drums.patternMidiData(index), (try? data.write(to: url, options: .atomic)) != nil else {
                store.dialog = DialogRequest(kind: .alert, title: "Export MIDI file",
                                             message: "The file could not be written.")
                return
            }
        }
        if let window = NSApp.keyWindow ?? NSApp.mainWindow {
            panel.beginSheetModal(for: window, completionHandler: done)
        } else {
            panel.begin(completionHandler: done)
        }
    }

    /// The press on chip `index` moved: a SYSTEM drag of the pattern
    /// (`DrumsPatternDragSession`). Our window swaps / copies on another chip
    /// (the VST3 hosting view); out of it the pattern is a `.mid`. AppKit owns
    /// the pointer from here: SwiftUI may never see the mouse-up, so
    /// `patternHandedOff` swallows what it still reports for this press.
    private func handOffPatternDrag(_ index: Int) {
        guard let event = NSApp.currentEvent, event.type == .leftMouseDragged,
              let view = event.window?.contentView else { return }
        patternHandedOff = true
        drums.patternDragSource = index
        let session = DrumsPatternDragSession(fileName: drums.patternMidiFileName(index), sourcePattern: index,
                                              window: event.window,
                                              makeData: { [drums] in drums.patternMidiData(index) }) { [drums] in
            patternHandedOff = false
            drums.patternDragSource = nil
            drums.dropTargetPattern = nil
        }
        let point = view.convert(event.locationInWindow, from: nil)
        let item = NSDraggingItem(pasteboardWriter: session)
        let iconSize: CGFloat = 32
        item.setDraggingFrame(NSRect(x: point.x - iconSize / 2, y: point.y - iconSize / 2,
                                     width: iconSize, height: iconSize),
                              contents: DrumsPatternDragSession.icon)
        view.beginDraggingSession(with: [item], event: event, source: session)
    }
#endif

    // MARK: Playhead

    /// The PLAYHEAD = CALayers moved directly: one per gate row, one for the
    /// parameter lane, one page dot — never a SwiftUI view. A cell whose
    /// playhead colour switched per step flickered Ableton Live's cursor
    /// (bisected with chips 2026-09-28; Sample found the same for its steps
    /// playhead — see the `OxoLayerView` rule). The values are read HERE, in
    /// body, so the panel refreshes per step; the cells never see them.
    private var playheadLayers: some View {
        // The step's visible span in the grid (x from `gridX`, clipped).
        let view = drums.viewport, width = L.gridWidth
        let span = { (step: Int?) -> (x: CGFloat, w: CGFloat)? in
            guard let step else { return nil }
            let x0 = max(view.x(forStep: CGFloat(step), width: width), 0)
            let x1 = min(view.x(forStep: CGFloat(step + 1), width: width), width)
            return x1 > x0 ? (x0, x1 - x0) : nil
        }
        let gateSpans = (0..<L.rowCount).map { span(drums.playheadStep(pad: L.pad(ofRow: $0), lane: .gate)) }
        let laneSpan = span(drums.playheadStep(pad: drums.selectedPad, lane: drums.laneKind))
        let playheadColor = OxoLayerView.cgColor(theme.color(.seqPlayheadBg))
        let local = { Self.plateLocal($0) }
        let h = rowH
        let open = laneOpen
        return OxoLayerView(layerCount: L.rowCount + 1, yDown: true, staged: false) { layers, _ in
            for row in 0..<L.rowCount {
                let layer = layers[row]
                if let span = gateSpans[row] {
                    layer.isHidden = false
                    layer.frame = local(OxoRect(L.gridX + span.x, L.rowsY + CGFloat(row) * h, span.w, h))
                    layer.backgroundColor = playheadColor
                } else {
                    layer.isHidden = true
                }
            }
            let lane = layers[L.rowCount]
#if os(iOS)
            if let span = laneSpan, open > 0.001 {
                let clip = L.laneClip(laneOpen: open)
                lane.isHidden = false
                lane.frame = local(OxoRect(L.gridX + span.x, clip.y, span.w, clip.h))
                lane.backgroundColor = playheadColor
                lane.opacity = Float(open)
            } else {
                lane.isHidden = true
            }
#else
            if let span = laneSpan {
                lane.isHidden = false
                lane.frame = local(OxoRect(L.gridX + span.x, L.laneY, span.w, L.laneHeight))
                lane.backgroundColor = playheadColor
            } else {
                lane.isHidden = true
            }
#endif
        }
        .oxoPlace(L.plate)
    }

    /// A canvas rect in the plate's (the layer views') coordinates.
    private static func plateLocal(_ rect: OxoRect) -> CGRect {
        CGRect(x: rect.x - L.plate.x, y: rect.y - L.plate.y, width: rect.w, height: rect.h)
    }

    // MARK: Ruler

    /// The step numbers, and THE zoom / pan control (the audio editor's
    /// ruler, same code and speeds): drag down / up = zoom in / out around
    /// the pressed step (sideways = pan), wheel = zoom (dy) / pan (dx),
    /// pinch = zoom, double-click = fit the longest last step; the
    /// magnifying glass on hover. Its hit area spans the gap above the rows.
    private var ruler: some View {
        let width = L.gridWidth
        return ZStack(alignment: .topLeading) {
            DrumsRulerLabels(viewport: drums.viewport, color: theme.color(.seqLabels).opacity(0.7))
                .equatable()
                .oxoPlace(L.ruler)
            // A hint that the ruler zooms: fixed, the labels scroll under it.
            Image(systemName: "magnifyingglass")
                .font(.system(size: 8.5, weight: .medium))
                .foregroundStyle(theme.color(.seqLabels).opacity(0.28))
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .allowsHitTesting(false)
                .oxoPlace(L.rulerGlass)
            AudioEditorPointerBridge(
                cursor: .zoom, edgeXs: [],
                onDown: { p in drums.rulerPointerDown(x: p.x, y: p.y, width: width) },
                onDrag: { p in drums.rulerPointerDragged(x: p.x, y: p.y, width: width) },
                onUp: { drums.rulerPointerUp() },
                onCancel: { drums.rulerPointerUp() },
                onWheel: { dx, dy, p in drums.rulerWheel(deltaX: dx, deltaY: dy, x: p.x, width: width) },
                onMagnify: { scale, p in drums.rulerMagnify(scale: scale, x: p.x, width: width) },
                onMagnifyEnd: { drums.rulerMagnifyEnded() },
                onDoubleClick: { _ in drums.fitViewToPattern() })
                .audioEditorCursor(.zoom)
                .oxoPlace(L.rulerHit)
        }
    }

    // MARK: Bar counter

    /// The selected pad's gate loop the PROBABILITY lane is in ("3/4", "–/4"
    /// stopped), dimmed like an empty pad's name; a click switches the 4- /
    /// 8-loop cycle.
    private var barCounter: some View {
        Button(action: { drums.toggleBarCounterCycle() }) {
            Text(drums.barCounterLabel)
                .font(.system(size: 9, weight: .semibold).monospacedDigit())
                .foregroundStyle(theme.color(.seqLabels).opacity(0.45))
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .leading)
                .padding(.leading, 6)
                .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .oxoPlace(L.barCounter)
    }

    // MARK: Gate rows

    private var gateRows: some View {
        let h = rowH
        return ForEach(0..<L.rowCount, id: \.self) { row in
            let pad = L.pad(ofRow: row)
            let info = drums.pad(pad)
            let selected = drums.selectedPad == pad
            Button(action: {
                #if os(iOS)
                guard store.dropdown == nil else { return }
                #endif
                drums.selectPad(pad)
            }) {
                Text(info.name)
                    .font(.system(size: 9.5, weight: selected ? .bold : .medium))
                    .lineLimit(1)
                    .foregroundStyle(selected ? theme.color(.seqRowSelectedFg)
                                     : theme.color(.seqLabels).opacity(info.hasSample ? 1 : 0.45))
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .leading)
                    .padding(.leading, 6)
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            #if os(iOS)
            .simultaneousGesture(LongPressGesture(minimumDuration: 0.5).onEnded { _ in
                UIImpactFeedbackGenerator(style: .medium).impactOccurred()
                openRowMenu(pad)
            })
            #endif
            .oxoPlace(L.name(row: row, rowHeight: h))
            DrumsTinyToggle(kind: .mute, on: info.mute, outlined: Self.toggleOutlined)
                .oxoPlace(L.mute(row: row, rowHeight: h))
            DrumsTinyToggle(kind: .solo, on: info.solo, outlined: Self.toggleOutlined)
                .oxoPlace(L.solo(row: row, rowHeight: h))
        }
    }

    // MARK: Selection rectangle

    /// The Shift-drag rectangle: a `seq_selection` outline over a light wash.
    @ViewBuilder private var gateMarquee: some View {
        if let rect = drums.gateMarquee {
            let color = theme.color(.seqSelection)
            Rectangle()
                .fill(color.opacity(0.12))
                .overlay(Rectangle().strokeBorder(color, lineWidth: 1))
                .allowsHitTesting(false)
                .oxoPlace(OxoRect(L.gridX + rect.minX, L.rowsY + rect.minY, max(rect.width, 1), max(rect.height, 1)))
        }
    }

    // MARK: Last step markers

    /// Every lane's LAST STEP (the gate of each row, the parameter lane of
    /// the selected pad): a 2 pt `seq_last_step` line on the boundary after
    /// the last step, when that boundary is in view (a lane that ends left
    /// of the view shows nothing — its cells are all "beyond").
    private func lastStepMarkerX(_ lastStep: Int) -> CGFloat? {
        let width = L.gridWidth
        let x = drums.viewport.x(forStep: CGFloat(lastStep), width: width)
        guard x > 0.001, x <= width + 0.001 else { return nil }
        return L.gridX + x - 1
    }

    private var gateLastStepMarkers: some View {
        let color = theme.color(.seqLastStep)
        let h = rowH
        return ZStack(alignment: .topLeading) {
            ForEach(0..<L.rowCount, id: \.self) { row in
                if let x = lastStepMarkerX(drums.pattern.pads[L.pad(ofRow: row)][.gate].lastStep) {
                    Rectangle().fill(color)
                        .oxoPlace(OxoRect(x, L.rowsY + CGFloat(row) * h, 2, h))
                }
            }
        }
        .allowsHitTesting(false)
    }

    @ViewBuilder private var laneLastStepMarker: some View {
        if let x = lastStepMarkerX(drums.pattern.pads[drums.selectedPad][drums.laneKind].lastStep) {
            Rectangle().fill(theme.color(.seqLastStep))
                .oxoPlace(OxoRect(x, L.laneArea.y, 2, L.laneArea.h))
                .allowsHitTesting(false)
        }
    }

    // MARK: Parameter lane

    private var lane: some View {
        let pad = drums.selectedPad
        let kind = drums.laneKind
        let lanes = drums.pattern.pads[pad]
        // POSITION spans the selected pad's slices (the Simple panel's slot
        // IS the selected pad); no grid = the lane is inert and says so.
        let waveCount = selectedPadWaveCount
        let label = kind == .position ? (waveCount > 0 ? "SLICE /\(waveCount)" : "NO DIVISION") : kind.label
        return ZStack(alignment: .topLeading) {
            DrumsSeqChip(label: label, presence: lanes.isUsed(kind), trailing: "chevron.down") { openLaneKindDropdown() }
                .oxoPlace(L.laneKindField)
            if kind.isSmoothable {
                DrumsRowLabel("SMOOTH").oxoPlace(L.laneSmoothLabel)
                DrumsSmoothKnob(store: store, drums: drums, pad: pad, kind: kind, value: lanes[kind].smooth)
                    .oxoPlace(L.laneSmoothKnob)
            }
            if kind == .position && waveCount > 0 {
                Button(action: { openSpreadDropdown(pad: pad, count: waveCount) }) {
                    HStack(spacing: 4) {
                        Text("Spread on")
                            .font(.system(size: 9, weight: .semibold))
                            .kerning(0.5)
                        Image(systemName: "chevron.right")
                            .font(.system(size: 7, weight: .bold))
                    }
                    .foregroundStyle(theme.color(.seqLabels).opacity(0.75))
                    .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .leading)
                    .padding(.leading, 2)
                    .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .oxoPlace(L.laneSliceSpread)
            }
            DrumsLaneCanvas(kind: kind, range: kind.range(waveCount: waveCount), lane: lanes[kind],
                            gate: lanes[.gate], viewport: drums.viewport, colors: DrumsGridColors(theme))
                .equatable()
                .oxoPlace(L.laneArea)
            DrumsLaneSurface(drums: drums, range: kind.range(waveCount: waveCount))
                .oxoPlace(L.laneArea)
        }
    }

#if os(iOS)
    private var selectedPadHasUsedParameterLane: Bool {
        let lanes = drums.pattern.pads[drums.selectedPad]
        return DrumsLaneKind.allCases.contains { $0 != .gate && lanes.isUsed($0) }
    }
#endif

    /// Slices of the selected pad's single-cycle grid (0 = Division OFF).
    private var selectedPadWaveCount: Int { store.selectedSlot.waveCount }

    /// One dropdown, three columns: the fixed lanes, then every modulation
    /// target. A lane with steps off their default is BOLD ("doing
    /// something"); POSITION is greyed while the pad has no grid (the
    /// sampler hides its slider then too).
    private func openLaneKindDropdown() {
        let lanes = drums.pattern.pads[drums.selectedPad]
        let hasGrid = selectedPadWaveCount > 0
        let columns = DrumsLaneKind.parameterLaneColumns
        let items = columns.joined().map { kind in
            DropdownItem(label: kind.label, active: kind == drums.laneKind,
                         action: { drums.laneKind = kind },
                         enabled: kind != .position || hasGrid,
                         emphasized: lanes.isUsed(kind))
        }
        store.dropdownSubmenu = nil
        store.dropdown = DropdownRequest(items: items, width: 420, anchor: .frame(L.laneKindField.cgRect),
                                         columns: columns.count, columnSizes: columns.map(\.count))
    }

    // MARK: PATTERN row (the shown pattern's settings + tools)

    private var toolsRow: some View {
        ZStack(alignment: .topLeading) {
            DrumsRowLabel("PATTERN").oxoPlace(L.toolsLabel)
            #if os(iOS)
            DrumsLaneToggleButton(lit: drums.laneExpanded, presence: selectedPadHasUsedParameterLane) {
                drums.laneExpanded.toggle()
            }
            .oxoPlace(L.laneToggle)
            #endif
            lastStepChip("Last A", mode: .allLanes, tip: OxoHelpTip.lastStepAll).oxoPlace(L.lastAll)
            lastStepChip("Last P", mode: .padLanes, tip: OxoHelpTip.lastStepPad).oxoPlace(L.lastPad)
            lastStepChip("Last L", mode: .currentLane, tip: OxoHelpTip.lastStepLane).oxoPlace(L.lastLane)
            DrumsSeqChip(label: drums.pattern.pads[drums.selectedPad].chordLabel, lit: drums.pattern.pads[drums.selectedPad].hasChord) {
                drums.chordEditorOpen = true
            }
            .oxoTooltip(OxoHelpTip.chordMemory, optional: true)
            .oxoPlace(L.chord)
            DrumsSeqChip(label: DrumsStore.resolutionLabel(drums.pattern.resolution), trailing: "chevron.down") {
                openResolutionDropdown()
            }
            .oxoTooltip(OxoHelpTip.resolution, optional: true)
            .oxoPlace(L.resolution)

            DrumsSeqChip(label: DrumsStore.directionLabels[min(max(drums.pattern.direction, 0), DrumsStore.directionLabels.count - 1)],
                         trailing: "chevron.down") { openDirectionDropdown() }
                .oxoTooltip(OxoHelpTip.direction, optional: true)
                .oxoPlace(L.direction)
            DrumsSeqChip(label: "x2") { drums.doublePattern() }
                .oxoTooltip(OxoHelpTip.doublePattern, optional: true).oxoPlace(L.double)
            DrumsSeqChip(label: "/2") { drums.halvePattern() }
                .oxoTooltip(OxoHelpTip.halvePattern, optional: true).oxoPlace(L.halve)
            DrumsSeqChip(label: "←") { drums.shiftPattern(-1) }
                .oxoTooltip(OxoHelpTip.shiftLeft, optional: true).oxoPlace(L.shiftLeft)
            DrumsSeqChip(label: "→") { drums.shiftPattern(1) }
                .oxoTooltip(OxoHelpTip.shiftRight, optional: true).oxoPlace(L.shiftRight)
        }
    }

    /// POSITION's "Spread on >": 1, 2, 3, 4, 6 or 8 bars at the pattern's resolution, on
    /// the label's right. A bar count that is not a whole number of steps,
    /// holds fewer steps than slices or more than the pattern is dimmed.
    private func openSpreadDropdown(pad: Int, count: Int) {
        let resolution = drums.pattern.resolution
        let items = DrumsStore.spreadBars.map { bars in
            let steps = DrumsStore.steps(bars: bars, resolution: resolution)
            return DropdownItem(label: bars == 1 ? "1 bar" : "\(bars) bars", action: {
                if let steps { drums.spreadSlices(pad: pad, count: count, steps: steps) }
            }, enabled: steps.map { count <= $0 && $0 <= DrumsStore.stepCount } ?? false)
        }
        store.dropdownSubmenu = nil
        store.dropdown = DropdownRequest(items: items, width: 80, anchor: .right(L.laneSliceSpread.cgRect))
    }

    /// 6 x 3 grid (straight / dotted / triplet rows). The dropdown fills its
    /// columns top-to-bottom, so the row-major list goes in column by column.
    private func openResolutionDropdown() {
        let all = DrumsStore.resolutions, columns = DrumsStore.resolutionColumns
        let rows = all.count / columns
        let items = (0..<columns).flatMap { column in (0..<rows).map { all[$0 * columns + column] } }.map { resolution in
            DropdownItem(label: DrumsStore.resolutionLabel(resolution), active: resolution == drums.pattern.resolution) {
                drums.setResolution(resolution)
            }
        }
        store.dropdownSubmenu = nil
        store.dropdown = DropdownRequest(items: items, width: 420, anchor: .frame(L.resolution.cgRect), columns: columns)
    }

    private func openDirectionDropdown() {
        let items = DrumsStore.directionLabels.enumerated().map { index, label in
            DropdownItem(label: label, active: index == drums.pattern.direction) { drums.setDirection(index) }
        }
        store.dropdownSubmenu = nil
        store.dropdown = DropdownRequest(items: items, width: 100, anchor: .frame(L.direction.cgRect))
    }

    /// Last A / P / L: armed until a step takes the press. The grid cannot
    /// show the target, so the armed chip itself BLINKS at 2 Hz (Copy / Swap's).
    private func lastStepChip(_ label: String, mode: DrumsLastStepMode, tip: String) -> some View {
        let armed = drums.lastStepMode == mode
        return TimelineView(.periodic(from: .now, by: 0.5)) { timeline in
            let dimmed = armed && Int((timeline.date.timeIntervalSinceReferenceDate * 2).rounded(.down)).isMultiple(of: 2)
            DrumsSeqChip(label: label, lit: armed) {
                drums.lastStepMode = armed ? .off : mode
            }
            .opacity(dimmed ? 0.45 : 1)
        }
        .oxoTooltip(tip, optional: true)
    }

    // MARK: PATTERNS row

    /// Copy / Swap armed: the candidate targets (every other pattern) and
    /// the armed tool BLINK at 2 Hz until the next pattern button takes the
    /// action (Sample's scene-row idiom). A PENDING pattern (selected, waiting
    /// for its launch boundary) shows the LAUNCH fill; the playing one stays
    /// lit until the engine switches, then the document follows.
    private var patternsRow: some View {
        TimelineView(.periodic(from: .now, by: 0.5)) { timeline in
            let armed = drums.patternTool != .none
            let dimmed = armed && Int((timeline.date.timeIntervalSinceReferenceDate * 2).rounded(.down)).isMultiple(of: 2)
            ZStack(alignment: .topLeading) {
                DrumsRowLabel("PATTERNS").oxoPlace(L.patternsLabel)
                ForEach(0..<DrumsStore.patternsPerEngine, id: \.self) { index in
                    let current = drums.pattern.index == index
                    let pending = drums.pendingPattern == index
                    DrumsSeqChip(label: "\(index + 1)", lit: current, presence: drums.patternHasEvents(index),
                                 progress: pending ? max(drums.launchProgress, 0) : nil) {
                        #if os(iOS)
                        // The release of the hold that opened the menu (its
                        // backdrop keeps any other tap off the chips).
                        guard store.dropdown == nil else { return }
                        #endif
                        drums.tapPattern(index)
                    }
                    #if os(iOS)
                    // Touch-and-hold = the pattern menu (mac: right-click),
                    // the track tab's 0.5 s.
                    .simultaneousGesture(LongPressGesture(minimumDuration: 0.5).onEnded { _ in
                        UIImpactFeedbackGenerator(style: .medium).impactOccurred()
                        openPatternMenu(index)
                    })
                    #endif
                    #if os(macOS)
                    // Click = the button (on release); press + move = a
                    // PATTERN DRAG (`handOffPatternDrag`), never a switch.
                    .highPriorityGesture(
                        DragGesture(minimumDistance: 0)
                            .onChanged { value in
                                guard !patternHandedOff,
                                      hypot(value.translation.width, value.translation.height) >= Self.patternDragThreshold
                                else { return }
                                handOffPatternDrag(index)
                            }
                            .onEnded { _ in
                                if patternHandedOff { patternHandedOff = false; return }
                                drums.tapPattern(index)
                            }
                    )
                    .opacity(drums.patternDragSource == index ? 0.6 : 1)
                    #endif
                    .opacity(dimmed && !current ? 0.45 : 1)
                    .overlay {
                        // A `.mid` dragged over the sequencer: the pattern it replaces.
                        if drums.dropTargetPattern == index {
                            RoundedRectangle(cornerRadius: theme.seqButtonRadius)
                                .strokeBorder(theme.color(.accent), lineWidth: 2)
                                .allowsHitTesting(false)
                        }
                    }
                    .oxoPlace(L.patternButton(index))
                }
                DrumsSeqChip(label: DrumsStore.launchGridLabel(drums.launchGridSixteenths), trailing: "chevron.down") {
                    openLaunchGridDropdown()
                }
                .oxoTooltip(OxoHelpTip.patternLaunchGrid, optional: true)
                .oxoPlace(L.length)
                DrumsSeqChip(label: "Copy", lit: drums.patternTool == .copy) { drums.armPatternTool(.copy) }
                    .opacity(dimmed && drums.patternTool == .copy ? 0.45 : 1)
                    .oxoPlace(L.copy)
                DrumsSeqChip(label: "Swap", lit: drums.patternTool == .swap) { drums.armPatternTool(.swap) }
                    .opacity(dimmed && drums.patternTool == .swap ? 0.45 : 1)
                    .oxoPlace(L.swap)
                DrumsSeqChip(label: "Clear") { requestClearPattern() }
                    .oxoPlace(L.clear)
            }
        }
    }

    /// LAUNCH QUANTIZATION (not the pattern length): the next pattern
    /// selected waits for this boundary before it plays.
    private func openLaunchGridDropdown() {
        let items = DrumsStore.launchGrids.map { grid in
            DropdownItem(label: DrumsStore.launchGridLabel(grid), active: grid == drums.launchGridSixteenths) {
                drums.setLaunchGrid(grid)
            }
        }
        store.dropdownSubmenu = nil
        store.dropdown = DropdownRequest(items: items, width: 100, anchor: .frame(L.length.cgRect))
    }

    private func requestClearPattern() { requestClearPattern(drums.pattern.index) }

    private func requestClearPattern(_ index: Int) {
        drums.patternTool = .none
        store.dialog = DialogRequest(
            kind: .confirm,
            title: "Clear pattern",
            message: "Clear pattern \(index + 1) ?",
            confirmLabel: "Clear") { _ in drums.clearPattern(index) }
    }
}

extension OxoRect {
    var cgRect: CGRect { CGRect(x: x, y: y, width: w, height: h) }
}

// MARK: - Drawn grid

/// The theme colours the drawn grid uses (Equatable inputs of the canvases).
private struct DrumsGridColors: Equatable {
    var grid: Color
    /// The selected row's extra lines (`seq_row_selected_fg`: the colour the
    /// row's name reads in, so it contrasts with `seq_row_selected_bg`).
    var selectedRowGrid: Color
    var stepActive: Color
    var selection: Color
    var laneEvent: Color
    var labels: Color
    var laneBarLabels: Color?

    init(_ theme: OxoKnobTheme) {
        grid = theme.color(.seqGrid)
        selectedRowGrid = theme.color(.seqRowSelectedFg)
        stepActive = theme.color(.seqStepActive)
        selection = theme.color(.seqSelection)
        laneEvent = theme.color(.seqLaneEvent)
        labels = theme.color(.seqLabels)
        laneBarLabels = Self.contrastingBarLabel(theme)
    }

    private static func relativeLuminance(_ rgba: UInt32) -> Double {
        func linear(_ shift: UInt32) -> Double {
            let c = Double((rgba >> shift) & 0xFF) / 255
            return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4)
        }
        return 0.2126 * linear(24) + 0.7152 * linear(16) + 0.0722 * linear(8)
    }

    private static func contrastingBarLabel(_ theme: OxoKnobTheme) -> Color? {
        let seqBg = OxoKnobTheme.composite(theme.rgba(.seqBg), over: theme.rgba(.bg))
        let bar = OxoKnobTheme.composite(theme.rgba(.seqLaneEvent), over: seqBg)
        let barLum = relativeLuminance(bar)
        let labelLum = relativeLuminance(OxoKnobTheme.composite(theme.rgba(.seqLabels), over: bar))
        let contrast = (max(barLum, labelLum) + 0.05) / (min(barLum, labelLum) + 0.05)
        if contrast >= 3.5 { return nil }
        return Color(rgba: barLum > 0.179 ? 0x141517FF : 0xF5F7FAFF)
    }
}

private enum DrumsGridDrawing {
    /// Three strengths: steps (and the row lines), beats (every 4 steps,
    /// and the grid's edges), bars (every 16 steps).
    static let stepAlpha = 0.3
    static let beatAlpha = 0.6
    static let barAlpha = 1.0
    /// The selected row's lines, drawn AGAIN over its band in
    /// `seq_row_selected_fg` at these alphas x this: `seq_grid` can be
    /// the row's own colour (gray on gray).
    static let selectedRowScale = 0.25

    /// Thin `seq_grid` lines between rows and visible steps, the beats and
    /// the bars stronger, on whole pixels.
    static func lines(in context: inout GraphicsContext, size: CGSize, rows: Int, viewport: DrumsViewport, color: Color,
                      scale: Double = 1) {
        let w = size.width, h = size.height, rowH = h / CGFloat(rows)
        var minor = Path(), beats = Path(), bars = Path()
        for row in 0...rows {
            let y = min((CGFloat(row) * rowH).rounded() + 0.5, h - 0.5)
            minor.move(to: CGPoint(x: 0, y: y)); minor.addLine(to: CGPoint(x: w, y: y))
        }
        let vertical = { (path: inout Path, x: CGFloat) in
            path.move(to: CGPoint(x: x, y: 0)); path.addLine(to: CGPoint(x: x, y: h))
        }
        vertical(&beats, 0.5)
        vertical(&beats, w - 0.5)
        let first = Int(viewport.start.rounded(.up)), last = Int((viewport.start + viewport.length).rounded(.down))
        if first <= last {
            for step in first...last {
                let x = viewport.x(forStep: CGFloat(step), width: w).rounded() + 0.5
                guard x > 1.5, x < w - 1.5 else { continue }
                if step % 16 == 0 { vertical(&bars, x) } else if step % 4 == 0 { vertical(&beats, x) } else { vertical(&minor, x) }
            }
        }
        context.stroke(minor, with: .color(color.opacity(stepAlpha * scale)), lineWidth: 1)
        context.stroke(beats, with: .color(color.opacity(beatAlpha * scale)), lineWidth: 1)
        context.stroke(bars, with: .color(color.opacity(barAlpha * scale)), lineWidth: 1)
    }

    /// A step's x span in a `width`-wide area.
    static func span(_ step: Int, _ viewport: DrumsViewport, _ width: CGFloat) -> (x0: CGFloat, x1: CGFloat) {
        (viewport.x(forStep: CGFloat(step), width: width), viewport.x(forStep: CGFloat(step + 1), width: width))
    }
}

/// The gate grid, DRAWN (one view, not a SwiftUI view per cell: a zoom moves
/// every column at once — see the hosted-editor geometry rule): the lines,
/// the wash past each row's last step, the NOTES (`seq_step_active`,
/// `seq_selection` when selected) as one bar over the cells each covers
/// (narrower insets as columns shrink), their opacity following the
/// VELOCITY lane, the drag's ghosts (`DrumsStore.gateGhosts`). Equatable:
/// the panel's body runs per playhead step, this redraws only on change.
private struct DrumsGateCanvas: View, Equatable {
    let pads: [DrumsPadLanes]
    let selectedPad: Int
    let selection: Set<DrumsGateCell>
    let ghosts: [DrumsGateNote]
    let viewport: DrumsViewport
    let colors: DrumsGridColors

    private typealias L = DrumsL.Sequencer

    var body: some View {
        Canvas { context, size in
            context.clip(to: Path(CGRect(origin: .zero, size: size)))
            DrumsGridDrawing.lines(in: &context, size: size, rows: L.rowCount, viewport: viewport, color: colors.grid)
            let rowH = size.height / CGFloat(L.rowCount)
            if let row = (0..<L.rowCount).first(where: { L.pad(ofRow: $0) == selectedPad }) {
                // Its top and bottom lines included (whole pixels).
                let top = (CGFloat(row) * rowH).rounded(), bottom = (CGFloat(row + 1) * rowH).rounded() + 1
                var band = context
                band.clip(to: Path(CGRect(x: 0, y: top, width: size.width, height: bottom - top)))
                DrumsGridDrawing.lines(in: &band, size: size, rows: L.rowCount, viewport: viewport,
                                       color: colors.selectedRowGrid, scale: DrumsGridDrawing.selectedRowScale)
            }
            let visible = viewport.visibleSteps
            let cellW = size.width / max(viewport.length, 1)
            let inset = min(L.stepInsetX, cellW * 0.15)
            for row in 0..<L.rowCount {
                let pad = L.pad(ofRow: row)
                let gate = pads[pad][.gate], velocity = pads[pad][.velocity]
                let y = CGFloat(row) * rowH
                for step in visible where step >= gate.lastStep {
                    let (x0, x1) = DrumsGridDrawing.span(step, viewport, size.width)
                    context.fill(Path(CGRect(x: x0, y: y, width: x1 - x0, height: rowH)), with: .color(colors.grid.opacity(0.18)))
                }
                // NOTES: one bar over the steps each covers; the part past
                // the row's last step (not heard) faded.
                for step in 0...visible.upperBound where gate.steps[step] > 0 {
                    let end = min(step + gate.steps[step], DrumsStore.stepCount)
                    guard end > visible.lowerBound else { continue }
                    let unit = Double(min(max(velocity.steps[step], 0), 127)) / 127
                    let alpha = 0.3 + 0.7 * unit
                    let color = selection.contains(DrumsGateCell(pad: pad, step: step)) ? colors.selection : colors.stepActive
                    let x0 = viewport.x(forStep: CGFloat(step), width: size.width) + inset
                    let x1 = viewport.x(forStep: CGFloat(end), width: size.width) - inset
                    let block = CGRect(x: x0, y: y + L.stepInsetY, width: max(x1 - x0, 1), height: rowH - L.stepInsetY * 2)
                    let heard = min(end, max(gate.lastStep, step))
                    if heard >= end {
                        context.fill(Path(roundedRect: block, cornerRadius: 2), with: .color(color.opacity(alpha)))
                    } else {
                        let cut = viewport.x(forStep: CGFloat(heard), width: size.width)
                        let bar = Path(roundedRect: block, cornerRadius: 2)
                        var loud = context, faded = context
                        loud.clip(to: Path(CGRect(x: block.minX, y: block.minY, width: max(cut - block.minX, 0), height: block.height)))
                        faded.clip(to: Path(CGRect(x: cut, y: block.minY, width: max(block.maxX - cut, 0), height: block.height)))
                        loud.fill(bar, with: .color(color.opacity(alpha)))
                        faded.fill(bar, with: .color(color.opacity(alpha * 0.3)))
                    }
                    // REPEATS: the note's first step split by dimmed lines.
                    let repeats = min(max(pads[pad][.repeats].steps[step], 1), DrumsLaneKind.repeats.range.upperBound)
                    if repeats > 1 {
                        let s0 = viewport.x(forStep: CGFloat(step), width: size.width)
                        let s1 = viewport.x(forStep: CGFloat(step + 1), width: size.width)
                        var cut = context
                        cut.blendMode = .destinationOut
                        for k in 1..<repeats {
                            let x = s0 + (s1 - s0) * CGFloat(k) / CGFloat(repeats)
                            guard x > block.minX + 1, x < block.maxX - 1 else { continue }
                            cut.fill(Path(CGRect(x: x - 0.5, y: block.minY, width: 1, height: block.height)),
                                     with: .color(.black.opacity(0.6)))
                        }
                    }
                }
            }
            // Notes a drag in progress removes / cuts: outlines at their span.
            for ghost in ghosts {
                guard let row = (0..<L.rowCount).first(where: { L.pad(ofRow: $0) == ghost.pad }) else { continue }
                let x0 = viewport.x(forStep: CGFloat(ghost.step), width: size.width) + inset
                let x1 = viewport.x(forStep: CGFloat(min(ghost.end, DrumsStore.stepCount)), width: size.width) - inset
                let block = CGRect(x: x0, y: CGFloat(row) * rowH + L.stepInsetY, width: max(x1 - x0, 1),
                                   height: rowH - L.stepInsetY * 2).insetBy(dx: 0.5, dy: 0.5)
                context.stroke(Path(roundedRect: block, cornerRadius: 2), with: .color(colors.stepActive.opacity(0.45)),
                               style: StrokeStyle(lineWidth: 1, dash: [2, 2]))
            }
        }
        .allowsHitTesting(false)
    }
}

/// The parameter lane, DRAWN like the gate grid: bars from the bottom (or
/// the centre for bipolar lanes), HOLD blocks / LEGATO arcs on the toggle
/// lane, the wash past its last step, the step's value under the bar while
/// a column is wide enough to read it.
private struct DrumsLaneCanvas: View, Equatable {
    let kind: DrumsLaneKind
    /// The lane's range for THIS pad (`range(waveCount:)`).
    let range: ClosedRange<Int>
    let lane: DrumsLane
    let gate: DrumsLane
    let viewport: DrumsViewport
    let colors: DrumsGridColors

    private typealias L = DrumsL.Sequencer
    private static let valueFont = Font.system(size: 7.5, weight: .semibold).monospacedDigit()

    private enum LabelLayout { case none, across, upright }

    /// One layout for EVERY step, from the widest value the lane can take (a
    /// new value never flips the lane): across while it fits a column, else
    /// rotated 90° (reading upwards) while it fits the lane's height and a
    /// line fits the column, else none.
    private func labelLayout(_ context: GraphicsContext, stepWidth: CGFloat, height: CGFloat) -> LabelLayout {
        guard !kind.isToggle else { return .none }
        let values = range.count <= 32 ? Array(range) : [range.lowerBound, range.upperBound]
        let sizes = values.map {
            context.resolve(Text(kind.valueLabel($0)).font(Self.valueFont)).measure(in: CGSize(width: 1000, height: 100))
        }
        let width = sizes.map(\.width).max() ?? 0, lineHeight = sizes.map(\.height).max() ?? 0
        if stepWidth >= width + 4 { return .across }
        return stepWidth >= lineHeight && height >= width + 6 ? .upright : .none
    }

    var body: some View {
        Canvas { context, size in
            context.clip(to: Path(CGRect(origin: .zero, size: size)))
            DrumsGridDrawing.lines(in: &context, size: size, rows: 1, viewport: viewport, color: colors.grid)
            let h = size.height
            let layout = labelLayout(context, stepWidth: size.width / viewport.length, height: h)
            for step in viewport.visibleSteps {
                let (x0, x1) = DrumsGridDrawing.span(step, viewport, size.width)
                let w = x1 - x0
                let value = lane.steps[step], on = gate.steps[step] != 0, beyond = step >= lane.lastStep
                if beyond {
                    context.fill(Path(CGRect(x: x0, y: 0, width: w, height: h)), with: .color(colors.grid.opacity(0.18)))
                }
                let bar = colors.laneEvent.opacity((on ? 1 : 0.12) * (beyond ? 0.3 : 1))
                let inset = min(L.laneInsetX, w * 0.15)
                if kind.isToggle {
                    // HOLD = a filled block (a gate cell's look), LEGATO = an
                    // arc bridging into the next step (Sample's lane).
                    if value == 1 {
                        let block = CGRect(x: x0 + inset, y: h * 0.3, width: w - inset * 2, height: h * 0.4)
                        context.fill(Path(roundedRect: block, cornerRadius: 2), with: .color(bar))
                    } else if value == 2 {
                        var arc = Path()
                        arc.move(to: CGPoint(x: x0 + inset, y: h * 0.62))
                        arc.addQuadCurve(to: CGPoint(x: x1 - inset, y: h * 0.62), control: CGPoint(x: x0 + w / 2, y: h * 0.38))
                        context.stroke(arc, with: .color(bar), style: StrokeStyle(lineWidth: 2, lineCap: .round))
                    }
                    continue
                }
                var barRect: CGRect?
                if kind.isBipolar {
                    let centre = h / 2
                    let extent = range.upperBound > 0 ? CGFloat(value) / CGFloat(range.upperBound) * (centre - 2) : 0
                    context.fill(Path(CGRect(x: x0, y: centre - 1, width: w, height: 1)), with: .color(colors.grid.opacity(0.5)))
                    let height = max(abs(extent), value == 0 ? 0 : 1)
                    if height > 0 {
                        let top = extent >= 0 ? centre - height : centre
                        let rect = CGRect(x: x0 + inset, y: top, width: w - inset * 2, height: height)
                        barRect = rect
                        context.fill(Path(rect), with: .color(bar))
                    }
                } else {
                    let span = CGFloat(range.upperBound - range.lowerBound)
                    let unit = span > 0 ? CGFloat(value - range.lowerBound) / span : 0
                    let height = max(unit * (h - 2), value > range.lowerBound ? 1 : 0)
                    if height > 0 {
                        let rect = CGRect(x: x0 + inset, y: h - 1 - height, width: w - inset * 2, height: height)
                        barRect = rect
                        context.fill(Path(rect), with: .color(bar))
                    }
                }
                // The step's value, small, at the cell's bottom.
                guard layout != .none else { continue }
                let drawLabel = { (ctx: inout GraphicsContext, color: Color) in
                    let label = Text(kind.valueLabel(value))
                        .font(Self.valueFont)
                        .foregroundColor(color)
                    if layout == .across {
                        ctx.draw(label, at: CGPoint(x: x0 + w / 2, y: h - 2), anchor: .bottom)
                    } else {
                        ctx.drawLayer { upright in
                            upright.translateBy(x: x0 + w / 2, y: h - 3)
                            upright.rotate(by: .degrees(-90))
                            upright.draw(label, at: .zero, anchor: .leading)
                        }
                    }
                }
                if on, !beyond, let rect = barRect, let barLabel = colors.laneBarLabels {
                    var outside = context
                    outside.clip(to: Path(rect), options: .inverse)
                    drawLabel(&outside, colors.labels.opacity(0.9))
                    var inside = context
                    inside.clip(to: Path(rect))
                    drawLabel(&inside, barLabel.opacity(0.9))
                } else {
                    drawLabel(&context, colors.labels.opacity(on ? 0.9 : 0.25))
                }
            }
        }
        .allowsHitTesting(false)
    }
}

/// The ruler's step numbers: every beat (every 2 beats when too dense).
private struct DrumsRulerLabels: View, Equatable {
    let viewport: DrumsViewport
    let color: Color

    private typealias L = DrumsL.Sequencer

    var body: some View {
        Canvas { context, size in
            context.clip(to: Path(CGRect(origin: .zero, size: size)))
            let beatWidth = size.width / viewport.length * 4
            let every = beatWidth >= 24 ? 4 : 8
            for step in viewport.visibleSteps where step % every == 0 {
                let x = viewport.x(forStep: CGFloat(step), width: size.width) + L.stepInsetX
                let label = Text("\(step + 1)").font(.system(size: 9, weight: .semibold)).foregroundColor(color)
                context.draw(label, at: CGPoint(x: x, y: size.height / 2), anchor: .leading)
            }
        }
        .allowsHitTesting(false)
    }
}

// MARK: - Gesture surfaces

/// One drag surface over an M or S column: the pressed row toggles, the
/// drag paints that value down / up the rows it crosses.
private struct DrumsToggleColumnSurface: View {
    enum Kind { case mute, solo }

    @Bindable var drums: DrumsStore
    let kind: Kind
    var rowHeight: CGFloat = DrumsL.Sequencer.rowHeight
    @State private var paintValue: Bool?
    @State private var lastPad: Int?

    private typealias L = DrumsL.Sequencer

    var body: some View {
        Color.clear
            .contentShape(Rectangle())
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { value in
                        let row = Int(value.location.y / rowHeight)
                        guard (0..<L.rowCount).contains(row) else { return }
                        let pad = L.pad(ofRow: row)
                        if paintValue == nil {
                            paintValue = !current(pad)
                        }
                        guard lastPad != pad, let paint = paintValue else { return }
                        lastPad = pad
                        if current(pad) != paint { set(pad, paint) }
                    }
                    .onEnded { _ in
                        paintValue = nil
                        lastPad = nil
                    }
            )
    }

    private func current(_ pad: Int) -> Bool {
        kind == .mute ? drums.pad(pad).mute : drums.pad(pad).solo
    }

    private func set(_ pad: Int, _ on: Bool) {
        if kind == .mute { drums.setMute(pad: pad, on) } else { drums.setSolo(pad: pad, on) }
    }
}

/// One drag surface over the parameter lane: the column under x gets the
/// value read from the pointer height (top = max, bottom = min; bipolar
/// lanes centre on 0). Sample's clicks on top of the paint: a DOUBLE click
/// returns the step to the lane's default (hitting it by dragging is near
/// impossible, and it is the value wanted most often), a TRIPLE click
/// resets the WHOLE lane — each lands on top of the previous click's paint.
/// SELECTION: a press on a SELECTED note's step (the selected pad's) edits
/// EVERY selected note instead, relative — each keeps its value at the
/// press plus the pressed note's change (the grid's Command drag; toggle
/// lanes: all take the pressed note's next state, a double click = all
/// back to the default); vertical only, one undo step. POSITION: the
/// selected pad's notes only (the one slice grid known).
private struct DrumsLaneSurface: View {
    @Bindable var drums: DrumsStore
    /// The lane's range for the selected pad (`range(waveCount:)`).
    let range: ClosedRange<Int>
    @State private var dragging = false
    /// Toggle lanes: the pressed cell's NEXT state, painted across the drag.
    @State private var paintValue: Int?
    @State private var lastStep: Int?
    /// The multi-click counter: presses on the SAME step within `multiClickSeconds`.
    @State private var lastPress: (step: Int, time: Date, count: Int)?
    /// A selection's relative edit: every target's value at the press, and
    /// the pressed note's.
    @State private var relative: (targets: [(cell: DrumsGateCell, start: Int)], base: Int)?

    private typealias L = DrumsL.Sequencer
    private static let multiClickSeconds = 0.4

    /// 1 / 2 / 3 for this press (the count wraps after a triple).
    private func registerPress(step: Int) -> Int {
        let now = Date()
        var count = 1
        if let last = lastPress, last.step == step, now.timeIntervalSince(last.time) < Self.multiClickSeconds {
            count = last.count % 3 + 1
        }
        lastPress = (step, now, count)
        return count
    }

    var body: some View {
        Color.clear
            .contentShape(Rectangle())
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { value in
                        let x = value.location.x
                        let step = drums.viewport.stepIndex(atX: x, width: L.gridWidth)
                        guard x >= 0, x < L.gridWidth, (0..<DrumsStore.stepCount).contains(step) else { return }
                        if drums.lastStepMode != .off {
                            guard !dragging else { return }
                            dragging = true
                            drums.setLaneValue(pad: drums.selectedPad, lane: drums.laneKind, step: step, value: 0)
                            return
                        }
                        let pressing = !dragging
                        let press = dragging ? 0 : registerPress(step: step)
                        dragging = true
                        let kind = drums.laneKind
                        if pressing, drums.gate(pad: drums.selectedPad, step: step),
                           drums.isGateSelected(pad: drums.selectedPad, step: step) {
                            beginRelative(kind: kind, step: step)
                        }
                        if relative != nil {
                            editRelative(kind: kind, y: value.location.y, press: press)
                            return
                        }
                        if kind.isToggle {
                            let current = drums.laneValue(pad: drums.selectedPad, lane: kind, step: step)
                            let paint = paintValue ?? (current + 1) % (kind.range.upperBound + 1)
                            paintValue = paint
                            guard lastStep != step else { return }
                            lastStep = step
                            drums.setLaneValue(pad: drums.selectedPad, lane: kind, step: step, value: paint)
                            return
                        }
                        let unit = 1 - min(max(value.location.y / L.laneHeight, 0), 1)
                        let raw = CGFloat(range.lowerBound) + unit * CGFloat(range.upperBound - range.lowerBound)
                        drums.setLaneValue(pad: drums.selectedPad, lane: kind, step: step, value: Int(raw.rounded()))
                        // The double / triple click's reset lands on top of the paint.
                        if press == 2 {
                            drums.setLaneValue(pad: drums.selectedPad, lane: kind, step: step, value: kind.defaultValue)
                        } else if press == 3 {
                            drums.resetLane(pad: drums.selectedPad, lane: kind)
                        }
                    }
                    .onEnded { _ in
                        dragging = false
                        paintValue = nil
                        lastStep = nil
                        if relative != nil {
                            relative = nil
                            drums.endPatternGesture()
                        }
                    }
            )
    }

    private func beginRelative(kind: DrumsLaneKind, step: Int) {
        let pad = drums.selectedPad
        let notes = drums.selectedGateNotes.filter { kind != .position || $0.pad == pad }
        relative = (notes.map { ($0.cell, drums.laneValue(pad: $0.pad, lane: kind, step: $0.step)) },
                    drums.laneValue(pad: pad, lane: kind, step: step))
        drums.beginPatternGesture()
    }

    /// The selection's values: the pressed note's change (from the pointer
    /// height) added to each target's own; a double click = the default.
    private func editRelative(kind: DrumsLaneKind, y: CGFloat, press: Int) {
        guard let relative else { return }
        // Velocity keeps every note audible (the grid's Command drag).
        let low = kind == .velocity ? max(range.lowerBound, 1) : range.lowerBound
        let value: (Int) -> Int
        if press == 2 {
            value = { _ in kind.defaultValue }
        } else if kind.isToggle {
            guard press > 0 else { return }
            let next = (relative.base + 1) % (kind.range.upperBound + 1)
            value = { _ in next }
        } else {
            let unit = 1 - min(max(y / L.laneHeight, 0), 1)
            let raw = Int((CGFloat(range.lowerBound) + unit * CGFloat(range.upperBound - range.lowerBound)).rounded())
            let delta = raw - relative.base
            value = { min(max($0 + delta, low), range.upperBound) }
        }
        for target in relative.targets {
            drums.writeCell(pad: target.cell.pad, lane: kind, step: target.cell.step, value: value(target.start))
        }
        if press == 3 { drums.resetLane(pad: drums.selectedPad, lane: kind) }
        drums.flushPatternGesture()
    }
}

// MARK: - Small chrome

private struct DrumsSeqChip: View {
    let label: String
    var lit = false
    /// "There are events here" (a gate on): Sample's presence line at the
    /// chip's bottom, in the accent (hidden under a lit chip's fill).
    var presence = false
    var trailing: String? = nil
    /// 0..1 = a launch fill grows from the left over the idle background.
    var progress: Double? = nil
    let action: () -> Void
    @Environment(\.oxoTheme) private var theme

    private static let presenceHeight: CGFloat = 1
    private static let presenceInsetX: CGFloat = 3

    init(label: String, lit: Bool = false, presence: Bool = false, trailing: String? = nil,
         progress: Double? = nil, action: @escaping () -> Void) {
        self.label = label
        self.lit = lit
        self.presence = presence
        self.trailing = trailing
        self.progress = progress
        self.action = action
    }

    var body: some View {
        let labelColor = theme.color(lit ? .accentText : .seqButtonText)
        Button(action: action) {
            HStack(spacing: 4) {
                Text(label)
                    .font(.system(size: 10, weight: .semibold))
                    .lineLimit(1)
                if let trailing {
                    Image(systemName: trailing).font(.system(size: 7, weight: .bold))
                }
            }
            .foregroundStyle(labelColor)
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .background {
                if let progress {
                    ZStack(alignment: .leading) {
                        theme.color(.seqButtonBg)
                        GeometryReader { proxy in
                            theme.color(.accent).frame(width: proxy.size.width * min(max(progress, 0), 1))
                        }
                    }
                } else {
                    theme.color(lit ? .accent : .seqButtonBg)
                }
            }
            .overlay(alignment: .bottom) {
                if presence {
                    Rectangle()
                        .fill(theme.color(.accent))
                        .frame(height: Self.presenceHeight)
                        .padding(.horizontal, Self.presenceInsetX)
                }
            }
            .clipShape(RoundedRectangle(cornerRadius: theme.seqButtonRadius))
            .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
    }
}

#if os(iOS)
/// iPAD: parameter-lane collapse / expand toggle right of "PATTERN" (4
/// ascending bars, matching `DrumsSeqChip` chrome).
private struct DrumsLaneToggleButton: View {
    let lit: Bool
    var presence = false
    let action: () -> Void
    @Environment(\.oxoTheme) private var theme

    private static let barHeights: [CGFloat] = [3.5, 6, 8.5, 11]

    var body: some View {
        let fg = theme.color(lit ? .accentText : .seqButtonText)
        Button(action: action) {
            HStack(alignment: .bottom, spacing: 2) {
                ForEach(0..<Self.barHeights.count, id: \.self) { index in
                    Rectangle()
                        .fill(fg)
                        .frame(width: 2.5, height: Self.barHeights[index])
                }
            }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .background(theme.color(lit ? .accent : .seqButtonBg))
            .overlay(alignment: .bottom) {
                if presence && !lit {
                    Rectangle()
                        .fill(theme.color(.accent))
                        .frame(height: 1)
                        .padding(.horizontal, 3)
                }
            }
            .clipShape(RoundedRectangle(cornerRadius: theme.seqButtonRadius))
            .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
    }
}
#endif

/// The M / S state of one row (display only: `DrumsToggleColumnSurface`
/// takes the clicks so a drag paints several rows). ON = `mute_active` /
/// `solo_active` (Oxo Sample's pair); shared with the engine bar.
struct DrumsTinyToggle: View {
    enum Kind { case mute, solo }

    let kind: Kind
    let on: Bool
    /// A very dim border (the mixer's: shows the button's size).
    var outlined = false
    var fontSize: CGFloat = 8
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        Text(kind == .mute ? "M" : "S")
            .font(.system(size: fontSize, weight: .bold))
            .foregroundStyle(theme.color(on ? .accentText : .seqLabels).opacity(on ? 1 : 0.85))
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .background(on ? theme.color(kind == .mute ? .muteActive : .soloActive) : Color.clear)
            .overlay {
                if outlined {
                    RoundedRectangle(cornerRadius: 2).strokeBorder(theme.color(.seqLabels).opacity(0.18), lineWidth: 1)
                }
            }
            .clipShape(RoundedRectangle(cornerRadius: 2))
            .allowsHitTesting(false)
    }
}

private struct DrumsRowLabel: View {
    let text: String
    @Environment(\.oxoTheme) private var theme

    init(_ text: String) { self.text = text }

    var body: some View {
        Text(text)
            .font(.system(size: 8.5, weight: .semibold))
            .kerning(1.5)
            .foregroundStyle(theme.color(.seqLabels).opacity(0.55))
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .leading)
            .padding(.leading, 2)
    }
}

/// The lane's SMOOTH mini knob (the scene bar's swing knob chrome): 0..100
/// slew on a 270-degree arc, vertical drag, double-click = 0. The value
/// shows under the arc while it is on.
private struct DrumsSmoothKnob: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore
    let pad: Int
    let kind: DrumsLaneKind
    let value: Int
    @Environment(\.oxoTheme) private var theme
    @State private var dragStart: Double?
    @State private var dragDisplay: Double?
    @State private var wheelRemainder: Double = 0

    private let size: CGFloat = 15
    private let lineWidth: CGFloat = 1.6
    private let dragSensitivity: CGFloat = 0.6

    private var normalized: CGFloat { CGFloat(min(max(dragDisplay ?? Double(value), 0), 100) / 100) }

    /// The last-changed readout: every change, the current value on a press
    /// and after a pointer dwell (the sampler knobs' rule).
    private func showReadout(_ smooth: Int) {
        store.showLastChangedControl(name: "SMOOTH", value: "\(smooth)")
    }

    private func set(_ smooth: Int) {
        guard smooth != value else { return }
        drums.setLaneSmooth(pad: pad, lane: kind, value: smooth)
        showReadout(smooth)
    }

    var body: some View {
        VStack(spacing: 1) {
            ZStack {
                Circle()
                    .trim(from: 0.125, to: 0.875)
                    .stroke(theme.color(.knobOuterRing), style: StrokeStyle(lineWidth: lineWidth, lineCap: .round))
                    .rotationEffect(.degrees(90))
                Circle()
                    .trim(from: 0.125, to: 0.125 + 0.75 * normalized)
                    .stroke(theme.color(.accent), style: StrokeStyle(lineWidth: lineWidth, lineCap: .round))
                    .rotationEffect(.degrees(90))
                Rectangle()
                    .fill(theme.color(.topbarText))
                    .frame(width: 1.5, height: 4)
                    .offset(y: -(size * 0.22))
                    .rotationEffect(.degrees(-135 + Double(normalized) * 270))
            }
            .frame(width: size, height: size)
            Text(value == 0 ? " " : "\(value)")
                .font(.system(size: 7, weight: .semibold))
                .foregroundStyle(theme.color(.seqLabels).opacity(0.55))
                .lineLimit(1)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .contentShape(Rectangle())
        .oxoHoverReadout { showReadout(value) }
        .gesture(
            DragGesture(minimumDistance: 0)
                .onChanged { drag in
                    if dragStart == nil {
                        dragStart = Double(value)
                        showReadout(value)
                    }
                    let next = min(max((dragStart ?? Double(value)) - Double(drag.translation.height * dragSensitivity), 0), 100)
                    dragDisplay = next
                    set(Int(next.rounded()))
                }
                .onEnded { _ in
                    dragStart = nil
                    dragDisplay = nil
                }
        )
        .simultaneousGesture(TapGesture(count: 2).onEnded { set(0) })
#if !canImport(UIKit)
        .onMacMouseWheel { event in
            let steps = oxoWheelSteps(deltaY: event.oxoDeviceDeltaY, stepCount: 100, remainder: &wheelRemainder)
            set(min(max(value + steps, 0), 100))
            return true
        }
#endif
    }
}

// MARK: - CHORD MEMORY dialog

/// Oxo Sample's chord memory for the SELECTED pad in the pattern shown:
/// three semitone offsets (-12..+12, 0 = unused), each added to every note
/// the sequencer plays on the pad. Sliders drawn like the parameter lane
/// (solid bars from the centre); a drag writes through (one history step).
/// Reads the live model, so undo / a pad or pattern switch show through.
struct DrumsChordMemoryDialog: View {
    @Environment(\.oxoTheme) private var theme
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore

    var body: some View {
        let pad = drums.selectedPad
        let chord = drums.pattern.pads[pad].chord
        ZStack {
            Color.black.opacity(0.55)
                .onTapGesture { drums.chordEditorOpen = false }
            ModalPanel(width: 300) {
                ModalHeader(title: "Chord memory", inlineActionTitle: "Reset",
                            onInlineAction: { drums.resetChord(pad: pad) },
                            onClose: { drums.chordEditorOpen = false })
                HStack(spacing: 10) {
                    ForEach(0..<DrumsStore.chordSlotCount, id: \.self) { slot in
                        DrumsChordSlider(value: chord[slot]) { drums.setChordOffset(pad: pad, slot: slot, offset: $0) }
                    }
                }
                .frame(height: 190)
                VStack(alignment: .leading, spacing: 4) {
                    Text("\(drums.pad(pad).name), pattern \(drums.pattern.index + 1)")
                        .font(.system(size: 12))
                        .foregroundStyle(theme.dialogMutedText)
                    if store.selectedSlot.synthVoiceMode == .mono {
                        Text("MONO pad: only one note sounds")
                            .font(.system(size: 12))
                            .foregroundStyle(theme.dialogMutedText.opacity(0.78))
                    }
                }
            }
        }
    }
}

private struct DrumsChordSlider: View {
    @Environment(\.oxoTheme) private var theme
    let value: Int
    let onChange: (Int) -> Void
    private let limit = DrumsStore.chordMaxOffset

    var body: some View {
        let bar = theme.color(.seqLaneEvent)
        VStack(spacing: 6) {
            Text(value > 0 ? "+\(value)" : "\(value)")
                .font(.system(size: 13, weight: .semibold).monospacedDigit())
                .foregroundStyle(value != 0 ? bar : theme.dialogMutedText)
            GeometryReader { geo in
                let half = geo.size.height / 2
                let barHeight = CGFloat(abs(value)) / CGFloat(limit) * (half - 2)
                ZStack(alignment: .top) {
                    Rectangle().fill(theme.dialogFieldBg)
                    Rectangle().fill(theme.dialogBorder).frame(height: 1).offset(y: half - 0.5)
                    if value != 0 {
                        Rectangle().fill(bar)
                            .frame(width: max(geo.size.width - 8, 1), height: barHeight)
                            .offset(y: value > 0 ? half - barHeight : half)
                    }
                }
                .overlay(Rectangle().stroke(theme.dialogBorder, lineWidth: 1))
                .contentShape(Rectangle())
                .gesture(
                    DragGesture(minimumDistance: 0)
                        .onChanged { drag in
                            let ratio = min(max(1 - drag.location.y / max(geo.size.height, 1), 0), 1)
                            onChange(Int((Double(-limit) + ratio * Double(2 * limit)).rounded()))
                        }
                )
            }
        }
    }
}
