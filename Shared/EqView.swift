//
//  EqView.swift
//  EQ — the full-canvas 4-band EQ dialog (top bar, response graph with
//  draggable band handles, band strip: the LOW CUT's power + freq, then per
//  band power + freq / gain / Q knobs).
//
//  Plugin-independent: the host creates an `EqModel`, loads the preset's
//  `EqSettings` (`load`), hands over a theme and hears every change through
//  `onSettingsChanged` (ONE call per gesture step: a knob or handle drag
//  reports continuously but is ONE undo step, committed on release). The
//  EQ's undo / redo history is its own and dies with the dialog. Depends on
//  EqCore.swift (and AudioEditorTheme's colour helpers) only.
//
//  Graph pointer: drag = the nearest handle follows (frequency / gain), a
//  band that is OFF turns ON on the first move; Shift + drag (desktop) or a
//  double-tap-and-drag (touch) = frequency / Q; double-click a handle
//  (desktop) = band ON / OFF.
//

import SwiftUI
#if canImport(UIKit)
import UIKit
#else
import AppKit
#endif

/// Design metrics the host passes so the EQ's top bar matches its own.
struct EqLayout {
    var topBarHeight: CGFloat = 50
    var buttonHeight: CGFloat = 28
    var buttonGap: CGFloat = 7
    var buttonFontSize: CGFloat = 11
    var buttonPadding: CGFloat = 10
    var sideMargin: CGFloat = 10
    /// Band strip under the graph (titles + power + 3 knobs).
    var bandRowHeight: CGFloat = 74
    /// Right end of the band strip: the EQ's output GAIN knob.
    var gainColumnWidth: CGFloat = 96
    /// Left end of the band strip: the LOW CUT's power + frequency knob.
    var lowCutColumnWidth: CGFloat = 96
    /// dB labels column, right of the graph.
    var dbRulerWidth: CGFloat = 26
    var knobSize: CGFloat = 24
}

/// A band's three knobs, plus the LFO band's SPEED / DEPTH (EQ-level
/// values, shown in band 3's column).
enum EqBandParam: Hashable {
    case freq, gain, q, speed, depth

    var label: String {
        switch self {
        case .freq: return "freq."
        case .gain: return "gain"
        case .q: return "Q"
        case .speed: return "speed"
        case .depth: return "depth"
        }
    }

    var isLfo: Bool { self == .speed || self == .depth }

    /// What the value field opens with.
    func editText(_ band: EqBand) -> String {
        switch self {
        case .freq: return band.freqHz == band.freqHz.rounded() ? "\(Int(band.freqHz))" : String(format: "%.1f", band.freqHz)
        case .gain: return String(format: "%.1f", band.gainDb)
        case .q: return String(format: "%.2f", band.q)
        case .speed, .depth: return ""
        }
    }

    /// Knob law: freq and Q are LOG over their ranges, gain linear.
    func normalized(_ band: EqBand) -> Double {
        switch self {
        case .freq: return Self.logUnit(band.freqHz, EqSettings.freqRange)
        case .gain: return (band.gainDb - EqSettings.gainRange.lowerBound) / (EqSettings.gainRange.upperBound - EqSettings.gainRange.lowerBound)
        case .q: return Self.logUnit(band.q, EqSettings.qRange)
        case .speed, .depth: return 0
        }
    }

    func apply(normalized n: Double, to band: inout EqBand) {
        switch self {
        case .freq: band.freqHz = Self.logValue(n, EqSettings.freqRange)
        case .gain: band.gainDb = EqSettings.gainRange.lowerBound + n * (EqSettings.gainRange.upperBound - EqSettings.gainRange.lowerBound)
        case .q: band.q = Self.logValue(n, EqSettings.qRange)
        case .speed, .depth: break
        }
    }

    private static func logUnit(_ value: Double, _ range: ClosedRange<Double>) -> Double {
        (log(value) - log(range.lowerBound)) / (log(range.upperBound) - log(range.lowerBound))
    }

    private static func logValue(_ n: Double, _ range: ClosedRange<Double>) -> Double {
        exp(log(range.lowerBound) + n * (log(range.upperBound) - log(range.lowerBound)))
    }

    /// "1.2k" / "1200 Hz" / "+3" / "-4,5 dB" / "0.7" → a number, nil when unreadable.
    static func parse(_ text: String) -> Double? {
        var t = text.lowercased().replacingOccurrences(of: ",", with: ".")
        for unit in ["khz", "hz", "db"] { t = t.replacingOccurrences(of: unit, with: unit == "khz" ? "k" : "") }
        t = t.replacingOccurrences(of: " ", with: "").replacingOccurrences(of: "+", with: "")
        var scale = 1.0
        if t.hasSuffix("k") { scale = 1000; t.removeLast() }
        guard let value = Double(t) else { return nil }
        return value * scale
    }
}

/// A band knob, the LFO band's SPEED / DEPTH, (`band` -1) the EQ's output
/// GAIN knob or (`band` -2) the LOW CUT's frequency.
struct EqKnobID: Hashable {
    var band: Int
    var param: EqBandParam

    static let outputGain = EqKnobID(band: -1, param: .gain)
    static let lowCut = EqKnobID(band: -2, param: .freq)
    static let lfoSpeed = EqKnobID(band: EqSettings.lfoBand, param: .speed)
    static let lfoDepth = EqKnobID(band: EqSettings.lfoBand, param: .depth)
    var isOutputGain: Bool { band == -1 }
    var isLowCut: Bool { band == -2 }
    /// The band a gesture on this knob lights (none for GAIN / LOW CUT).
    var gestureBand: Int? { band >= 0 ? band : nil }

    /// SPEED / DEPTH: linear 0...100 knobs.
    func normalized(_ s: EqSettings) -> Double {
        switch param {
        case .speed: return Double(s.lfoSpeed) / 100
        case .depth: return Double(s.lfoDepth) / 100
        default:
            if isLowCut { return param.normalized(EqBand(freqHz: s.lowCut.freqHz)) }
            return isOutputGain ? Self.outGainUnit(s.gainDb) : param.normalized(s.bands[band])
        }
    }

    func apply(normalized n: Double, to s: inout EqSettings) {
        switch param {
        case .speed: s.lfoSpeed = Int((n * 100).rounded())
        case .depth: s.lfoDepth = Int((n * 100).rounded())
        default:
            if isOutputGain {
                s.gainDb = EqSettings.outGainRange.lowerBound + n * (EqSettings.outGainRange.upperBound - EqSettings.outGainRange.lowerBound)
            } else if isLowCut {
                var band = EqBand(freqHz: s.lowCut.freqHz)
                param.apply(normalized: n, to: &band)
                s.lowCut.freqHz = band.freqHz
            } else {
                param.apply(normalized: n, to: &s.bands[band])
            }
        }
    }

    func editText(_ s: EqSettings) -> String {
        switch param {
        case .speed: return "\(s.lfoSpeed)"
        case .depth: return "\(s.lfoDepth)"
        default:
            if isLowCut { return param.editText(EqBand(freqHz: s.lowCut.freqHz)) }
            return isOutputGain ? String(format: "%.1f", s.gainDb) : param.editText(s.bands[band])
        }
    }

    private static func outGainUnit(_ db: Double) -> Double {
        (db - EqSettings.outGainRange.lowerBound) / (EqSettings.outGainRange.upperBound - EqSettings.outGainRange.lowerBound)
    }
}

/// Knob frames in the panel's coordinate space (the wheel router's hit zones).
private struct EqKnobFramesKey: PreferenceKey {
    static let defaultValue: [EqKnobID: CGRect] = [:]
    static func reduce(value: inout [EqKnobID: CGRect], nextValue: () -> [EqKnobID: CGRect]) {
        value.merge(nextValue()) { $1 }
    }
}

// MARK: - Model

@Observable
final class EqModel {
    private(set) var settings = EqSettings()
    /// Where the plugin inserts the EQ, as segment titles ("Pre-Filter",
    /// "Post-Filter"); empty = the plugin has one place, nothing shown.
    var insertOptions: [String] = []
    private(set) var insertIndex = 0
    /// What the EQ sits on, centred in the top bar (e.g. a track's name);
    /// empty = nothing shown. Insert segments, when there are some, win.
    var title = ""
    /// Display only: ±dB of the graph (session state).
    var dbRange = EqGrid.defaultDbRange
    /// For the drawn curve (the engine filters at the host's rate).
    var sampleRate = 48000.0
    /// The EQ LFO's current offset of band 3's frequency (octaves), fed by
    /// the host's poll while the LFO runs: the curve moves with the sound.
    var lfoOctaves = 0.0

    /// Band whose handle / knob is being dragged (readout + lit handle).
    private(set) var activeBand: Int?
    /// The output GAIN knob is being dragged (readout).
    private(set) var activeGain = false
    /// The LOW CUT's handle / knob is being dragged (readout + lit handle).
    private(set) var activeLowCut = false

    @ObservationIgnored var onSettingsChanged: ((EqSettings) -> Void)?
    @ObservationIgnored var onInsertChanged: ((Int) -> Void)?
    @ObservationIgnored var onClose: (() -> Void)?

    /// Analyzer (top bar "Analyzer  In  Out"): which traces show. The host
    /// seeds both (user preferences), hears every flip, and feeds
    /// `pushAnalyzer` at its poll rate while either is ON.
    var analyzerIn = false { didSet { analyzerFlipped() } }
    var analyzerOut = false { didSet { analyzerFlipped() } }
    @ObservationIgnored var onAnalyzerChanged: ((Bool, Bool) -> Void)?
    @ObservationIgnored let analyzer = EqAnalyzer()
    /// Bumped per push so the graph redraws (the analyzer itself is not observed).
    private(set) var analyzerRevision = 0

    private func analyzerFlipped() {
        if !analyzerIn { analyzer.reset(.input) }
        if !analyzerOut { analyzer.reset(.output) }
        onAnalyzerChanged?(analyzerIn, analyzerOut)
    }

    func pushAnalyzer(_ point: EqAnalyzer.Point, samples: [Float]) {
        analyzer.push(point, samples: samples)
        analyzerRevision &+= 1
    }

    private var undoStack: [EqSettings] = []
    private var redoStack: [EqSettings] = []
    private static let undoDepthLimit = 64
    @ObservationIgnored private var gestureStart: EqSettings?

    /// Host → EQ on open: fresh history.
    func load(_ settings: EqSettings, insertIndex: Int = 0) {
        self.settings = settings
        self.insertIndex = insertIndex
        undoStack.removeAll()
        redoStack.removeAll()
        gestureStart = nil
        activeBand = nil
        activeGain = false
        activeLowCut = false
        pasteboardChangeCount = -1
        refreshPasteAvailability()
    }

    /// Host → EQ while open (the plugin's own undo, a preset load): follow
    /// without a history entry.
    func sync(_ settings: EqSettings) {
        guard settings != self.settings else { return }
        self.settings = settings
    }

    func syncInsert(_ index: Int) { insertIndex = index }

    var canUndo: Bool { !undoStack.isEmpty }
    var canRedo: Bool { !redoStack.isEmpty }

    func undo() {
        guard let previous = undoStack.popLast() else { return }
        redoStack.append(settings)
        settings = previous
        onSettingsChanged?(settings)
    }

    func redo() {
        guard let next = redoStack.popLast() else { return }
        undoStack.append(settings)
        settings = next
        onSettingsChanged?(settings)
    }

    func close() { onClose?() }

    // MARK: Clipboard

    /// Paste lights up while the system pasteboard carries an EQ. Refreshed
    /// on open and by the host's poll (`refreshPasteAvailability`), so a copy
    /// made in another instance / app shows here without a reopen.
    private(set) var canPaste = false
    @ObservationIgnored private var pasteboardChangeCount = -1

    func refreshPasteAvailability() {
        let count = EqClipboard.changeCount
        guard count != pasteboardChangeCount else { return }
        pasteboardChangeCount = count
        let available = EqClipboard.hasContent
        if available != canPaste { canPaste = available }
    }

    func copyToClipboard() {
        guard EqClipboard.write(settings) else { return }
        refreshPasteAvailability()
    }

    /// The whole EQ (ON / OFF, bands, gain, LFO) replaced: one history step.
    func pasteFromClipboard() {
        guard var pasted = EqClipboard.read() else { return }
        for i in pasted.bands.indices { pasted.bands[i].clamp() }
        pasted.clampGain()
        apply { $0 = pasted }
    }

    // MARK: Edits

    /// A discrete change: one history step.
    private func apply(_ edit: (inout EqSettings) -> Void) {
        var next = settings
        edit(&next)
        guard next != settings else { return }
        push(settings)
        settings = next
        onSettingsChanged?(settings)
    }

    private func push(_ snapshot: EqSettings) {
        undoStack.append(snapshot)
        if undoStack.count > Self.undoDepthLimit { undoStack.removeFirst() }
        redoStack.removeAll()
    }

    /// A continuous change (drag): `beginGesture` once, `update` per event,
    /// `endGesture` on release = one history step if anything moved.
    func beginGesture(band: Int?, outputGain: Bool = false, lowCut: Bool = false) {
        if gestureStart == nil { gestureStart = settings }
        activeBand = band
        activeGain = outputGain
        activeLowCut = lowCut
    }

    func update(_ edit: (inout EqSettings) -> Void) {
        var next = settings
        edit(&next)
        for i in next.bands.indices { next.bands[i].clamp() }
        next.clampGain()
        guard next != settings else { return }
        settings = next
        onSettingsChanged?(settings)
    }

    func endGesture() {
        if let start = gestureStart, start != settings { push(start) }
        gestureStart = nil
        activeBand = nil
        activeGain = false
        activeLowCut = false
    }

    func togglePower() { apply { $0.on.toggle() } }
    /// The LOW CUT switched ON switches the EQ ON too, like a band.
    func toggleLowCut() {
        apply { s in
            s.lowCut.on.toggle()
            if s.lowCut.on { s.on = true }
        }
    }
    /// Switching a band ON while the EQ is OFF switches the EQ ON too (the
    /// user wants to hear it); a graph drag on an OFF band does the same.
    func toggleBand(_ band: Int) {
        apply { s in
            s.bands[band].on.toggle()
            if s.bands[band].on { s.on = true }
        }
    }

    /// Every band back to its defaults (OFF, default freq, 0 dB, default Q),
    /// the LOW CUT OFF at its default, the output gain to 0 dB and the LFO
    /// off; the EQ's own ON / OFF is left alone.
    func resetAll() {
        apply { s in
            s.bands = EqSettings.defaultBands
            s.lowCut = EqLowCut()
            s.gainDb = 0
            s.lfoSpeed = EqSettings.lfoSpeedDefault
            s.lfoDepth = 0
        }
    }
    var isDefault: Bool {
        settings.bands == EqSettings.defaultBands && settings.gainDb == 0 && settings.lowCut == EqLowCut()
            && settings.lfoSpeed == EqSettings.lfoSpeedDefault && settings.lfoDepth == 0
    }

    /// One knob's value typed in (its value field): one history step.
    func set(_ id: EqKnobID, to value: Double) {
        guard value.isFinite else { return }
        apply { s in
            if id.isOutputGain {
                s.gainDb = value
                s.clampGain()
                return
            }
            if id.isLowCut {
                s.lowCut.freqHz = value
                s.lowCut.clamp()
                return
            }
            switch id.param {
            case .freq: s.bands[id.band].freqHz = value
            case .gain: s.bands[id.band].gainDb = value
            case .q: s.bands[id.band].q = value
            case .speed: s.lfoSpeed = Int(value.rounded())
            case .depth: s.lfoDepth = Int(value.rounded())
            }
            s.bands[id.band].clamp()
            s.clampGain()
        }
    }

    func setInsert(_ index: Int) {
        guard index != insertIndex, insertOptions.indices.contains(index) else { return }
        insertIndex = index
        onInsertChanged?(index)
    }

    func cycleDbRange() {
        let ranges = EqGrid.dbRanges
        let i = ranges.firstIndex(of: dbRange) ?? 1
        dbRange = ranges[(i + 1) % ranges.count]
    }
}

// MARK: - View

struct EqView: View {
    @Bindable var model: EqModel
    let theme: EqTheme
    var layout = EqLayout()

    var body: some View {
        GeometryReader { geo in
            let graphH = max(geo.size.height - layout.topBarHeight - layout.bandRowHeight, 1)
            ZStack(alignment: .topLeading) {
                theme.topbarBg
                #if os(macOS)
                // Every wheel over the panel ends here (never under it, on
                // the plugin's knobs): the plot turns it into Q, a knob into
                // its value, anywhere else it is simply swallowed.
                EqWheelProbe { point, deltaY in wheel(at: point, deltaY: deltaY, size: geo.size, graphHeight: graphH) }
                    .frame(width: geo.size.width, height: geo.size.height)
                #endif
                topBar
                    .frame(width: geo.size.width, height: layout.topBarHeight)
                graph(width: geo.size.width, height: graphH)
                    .frame(width: geo.size.width, height: graphH)
                    .offset(y: layout.topBarHeight)
                bandStrip(width: geo.size.width)
                    .frame(width: geo.size.width, height: layout.bandRowHeight)
                    .offset(y: layout.topBarHeight + graphH)
            }
            .coordinateSpace(name: Self.space)
            .onPreferenceChange(EqKnobFramesKey.self) { knobFrames = $0 }
        }
    }

    private static let space = "EqView"
    /// Knob hit zones in the panel's space, for the wheel (preference-fed).
    @State private var knobFrames: [EqKnobID: CGRect] = [:]

    // MARK: Top bar

    private var topBar: some View {
        ZStack {
            HStack(spacing: layout.buttonGap) {
                general(enabled: true, active: model.settings.on, action: { model.togglePower() }) { _ in
                    Image(systemName: "power").font(.system(size: layout.buttonFontSize + 1, weight: .bold))
                }
                general(enabled: !model.isDefault, action: { model.resetAll() }) { _ in
                    Text("Reset").font(.system(size: layout.buttonFontSize, weight: .semibold))
                }
                Text("Analyzer")
                    .font(.system(size: layout.buttonFontSize, weight: .semibold))
                    .foregroundStyle(theme.topbarButtonText)
                    .fixedSize()
                    .padding(.leading, layout.buttonGap * 1.5)
                general(enabled: true, active: model.analyzerIn, action: { model.analyzerIn.toggle() }) { _ in
                    Text("In").font(.system(size: layout.buttonFontSize, weight: .semibold))
                }
                general(enabled: true, active: model.analyzerOut, action: { model.analyzerOut.toggle() }) { _ in
                    Text("Out").font(.system(size: layout.buttonFontSize, weight: .semibold))
                }
                Spacer(minLength: 0)
                general(enabled: true, action: { model.copyToClipboard() }) { _ in
                    Text("Copy").font(.system(size: layout.buttonFontSize, weight: .semibold))
                }
                general(enabled: model.canPaste, action: { model.pasteFromClipboard() }) { _ in
                    Text("Paste").font(.system(size: layout.buttonFontSize, weight: .semibold))
                }
                .padding(.trailing, layout.buttonGap * 1.5)
                general(enabled: model.canUndo, action: { model.undo() }) { _ in
                    Image(systemName: "arrow.uturn.backward").font(.system(size: layout.buttonFontSize + 1, weight: .semibold))
                }
                general(enabled: model.canRedo, action: { model.redo() }) { _ in
                    Image(systemName: "arrow.uturn.forward").font(.system(size: layout.buttonFontSize + 1, weight: .semibold))
                }
                general(enabled: true, action: { model.close() }) { _ in
                    HStack(spacing: 5) {
                        Image(systemName: "xmark").font(.system(size: layout.buttonFontSize - 2, weight: .bold))
                        Text("Close").font(.system(size: layout.buttonFontSize, weight: .semibold))
                    }
                }
            }
            if !model.insertOptions.isEmpty {
                HStack(spacing: layout.buttonGap) {
                    ForEach(Array(model.insertOptions.enumerated()), id: \.offset) { index, title in
                        general(enabled: true, active: index == model.insertIndex, action: { model.setInsert(index) }) { _ in
                            Text(title).font(.system(size: layout.buttonFontSize, weight: .semibold))
                        }
                    }
                }
            } else if !model.title.isEmpty {
                Text(model.title)
                    .font(.system(size: layout.buttonFontSize, weight: .semibold))
                    .foregroundStyle(theme.graphText)
                    .lineLimit(1)
                    .allowsHitTesting(false)
            }
        }
        .padding(.horizontal, layout.sideMargin)
        .frame(height: layout.buttonHeight)
        .frame(maxHeight: .infinity, alignment: .center)
    }

    /// `size` = a compact square-ish chip (its own height, no padding unless
    /// `padding` says otherwise); nil = a top-bar button.
    private func general<Label: View>(enabled: Bool, active: Bool = false, size: CGFloat? = nil,
                                      padding: CGFloat? = nil,
                                      action perform: @escaping () -> Void,
                                      @ViewBuilder label: @escaping (Color) -> Label) -> some View {
        EqButton(enabled: enabled, bg: theme.topbarButtonBg, text: theme.topbarButtonText,
                 border: theme.topbarButtonBorder, accentBg: theme.accentBg, accentFg: theme.accentFg,
                 active: active, radius: theme.buttonRadius, height: size ?? layout.buttonHeight,
                 padding: padding ?? (size == nil ? layout.buttonPadding : 0), minWidth: size,
                 action: perform, label: label)
    }

    // MARK: Graph

    @State private var drag: GraphDrag?
    @State private var lastTapEnd: Date?
    @State private var lastTapBand: Int?

    /// The graph's handles: the LOW CUT (`lowCutNode`, numbered 1) then the
    /// bands 0..3 (numbered 2..5). A drag / tap / wheel names one by this.
    private static let lowCutNode = -1
    private static let graphNodes = [lowCutNode] + Array(0..<EqSettings.bandCount)

    private struct GraphDrag {
        var band: Int
        var start: EqBand
        var qMode: Bool
        var moved = false
        var lastTranslation: CGSize = .zero
        var freqLog: Double
        var gainDb: Double
        var qLog: Double
    }

    private func graph(width: CGFloat, height: CGFloat) -> some View {
        let plotW = max(width - layout.dbRulerWidth, 1)
        let grid = EqGrid(width: plotW, height: height, dbRange: model.dbRange)
        let settings = model.settings
        return ZStack(alignment: .topLeading) {
            theme.graphBg
            gridLines(grid, height: height)
            analyzerWashes(grid, height: height)
            curves(grid, settings: settings)
            handles(grid, settings: settings)
            dbRuler(grid, height: height)
                .frame(width: layout.dbRulerWidth, height: height)
                .offset(x: plotW)
            readout(grid, settings: settings)
            dbRangeChip
                .frame(width: Self.dbRangeChipWidth, alignment: .trailing)
                .offset(x: plotW - Self.dbRangeChipWidth - 4, y: 6)
        }
        .frame(width: width, height: height)
        .clipped()
        .contentShape(Rectangle())
        .gesture(graphGesture(grid))
        .simultaneousGesture(TapGesture(count: 2).onEnded {
            // Desktop only: on touch the second tap starts a Q drag, the
            // band's power button does the switching.
            guard Self.isDesktop, let band = lastTapBand else { return }
            band == Self.lowCutNode ? model.toggleLowCut() : model.toggleBand(band)
        })
    }

    private static var isDesktop: Bool {
        #if os(macOS)
        true
        #else
        false
        #endif
    }

    private func gridLines(_ grid: EqGrid, height: CGFloat) -> some View {
        ZStack(alignment: .topLeading) {
            Path { path in
                for hz in EqGrid.minorHz {
                    let x = grid.x(hz: hz).rounded() + 0.5
                    path.move(to: CGPoint(x: x, y: 0))
                    path.addLine(to: CGPoint(x: x, y: height))
                }
                for db in grid.dbLines {
                    let y = grid.y(db: db).rounded() + 0.5
                    path.move(to: CGPoint(x: 0, y: y))
                    path.addLine(to: CGPoint(x: grid.width, y: y))
                }
            }
            .stroke(theme.graphGrid.opacity(0.5), lineWidth: 1)
            Path { path in
                for hz in EqGrid.labeledHz {
                    let x = grid.x(hz: hz).rounded() + 0.5
                    path.move(to: CGPoint(x: x, y: 0))
                    path.addLine(to: CGPoint(x: x, y: height))
                }
            }
            .stroke(theme.graphGrid, lineWidth: 1)
            Path { path in
                let y = grid.y(db: 0).rounded() + 0.5
                path.move(to: CGPoint(x: 0, y: y))
                path.addLine(to: CGPoint(x: grid.width, y: y))
            }
            .stroke(theme.zeroLine, lineWidth: 1)
            ForEach(EqGrid.labeledHz.dropLast(), id: \.self) { hz in
                Text(EqGrid.label(hz: hz))
                    .font(.system(size: 8.5, weight: .medium).monospacedDigit())
                    .foregroundStyle(theme.graphText)
                    .fixedSize()
                    .offset(x: grid.x(hz: hz) + 3, y: height - 13)
            }
        }
        .allowsHitTesting(false)
    }

    private func dbRuler(_ grid: EqGrid, height: CGFloat) -> some View {
        ZStack(alignment: .topLeading) {
            theme.graphBg
            Text("dB")
                .font(.system(size: 8, weight: .semibold))
                .foregroundStyle(theme.graphText)
                .fixedSize()
                .offset(x: 4, y: 3)
            ForEach(grid.dbLines + [0], id: \.self) { db in
                Text(db == 0 ? "0" : "\(db > 0 ? "+" : "")\(Int(db))")
                    .font(.system(size: 8.5, weight: .medium).monospacedDigit())
                    .foregroundStyle(theme.graphText)
                    .fixedSize()
                    .frame(height: 10)
                    .offset(x: 4, y: grid.y(db: db) - 5)
            }
        }
        .allowsHitTesting(false)
    }

    /// The analyzer traces as filled washes, 0 dBFS at the top of the plot,
    /// `EqAnalyzer.floorDb` at the bottom (their own scale, not the EQ's dB).
    private func analyzerWashes(_ grid: EqGrid, height: CGFloat) -> some View {
        let step: CGFloat = 2
        let count = Int(grid.width / step) + 1
        let xs = (0...count).map { CGFloat($0) * step }
        _ = model.analyzerRevision // redraw per push
        func wash(_ point: EqAnalyzer.Point, _ color: Color) -> AnyView? {
            guard let dbs = model.analyzer.curve(point, grid: grid, xs: xs, sampleRate: model.sampleRate) else { return nil }
            return AnyView(Path { path in
                path.move(to: CGPoint(x: 0, y: height))
                for (i, x) in xs.enumerated() {
                    path.addLine(to: CGPoint(x: x, y: CGFloat(-dbs[i] / EqAnalyzer.floorDb) * height))
                }
                path.addLine(to: CGPoint(x: xs.last ?? 0, y: height))
                path.closeSubpath()
            }.fill(color))
        }
        return ZStack(alignment: .topLeading) {
            if model.analyzerIn, let v = wash(.input, theme.analyzerIn) { v }
            if model.analyzerOut, let v = wash(.output, theme.analyzerOut) { v }
        }
        .allowsHitTesting(false)
    }

    /// Sample the response every 2 pt; the summed curve gets a wash to 0 dB.
    private func curves(_ grid: EqGrid, settings: EqSettings) -> some View {
        let step: CGFloat = 2
        let count = Int(grid.width / step) + 1
        let xs = (0...count).map { CGFloat($0) * step }
        let rate = model.sampleRate
        // Band 3 is drawn where the LFO has it right now (the handle stays on the knob).
        let lfo = settings.lfoDepth > 0 ? model.lfoOctaves : 0
        return ZStack(alignment: .topLeading) {
            if settings.on, settings.lowCut.on {
                Path { path in
                    for (i, x) in xs.enumerated() {
                        let y = grid.y(db: EqResponse.lowCutDb(settings, at: grid.hz(x: x), sampleRate: rate))
                        i == 0 ? path.move(to: CGPoint(x: x, y: y)) : path.addLine(to: CGPoint(x: x, y: y))
                    }
                }
                .stroke(theme.bandCurve, lineWidth: 1)
            }
            if settings.on {
                ForEach(0..<EqSettings.bandCount, id: \.self) { band in
                    if settings.bands[band].on, settings.bands[band].gainDb != 0 {
                        Path { path in
                            for (i, x) in xs.enumerated() {
                                let y = grid.y(db: EqResponse.bandDb(settings, band: band, at: grid.hz(x: x), sampleRate: rate, lfoOctaves: lfo))
                                i == 0 ? path.move(to: CGPoint(x: x, y: y)) : path.addLine(to: CGPoint(x: x, y: y))
                            }
                        }
                        .stroke(theme.bandCurve, lineWidth: 1)
                    }
                }
            }
            let total = xs.map { grid.y(db: EqResponse.totalDb(settings, at: grid.hz(x: $0), sampleRate: rate, lfoOctaves: lfo)) }
            Path { path in
                let zero = grid.y(db: 0)
                path.move(to: CGPoint(x: 0, y: zero))
                for (i, x) in xs.enumerated() { path.addLine(to: CGPoint(x: x, y: total[i])) }
                path.addLine(to: CGPoint(x: xs.last ?? 0, y: zero))
                path.closeSubpath()
            }
            .fill(theme.curveFill)
            Path { path in
                for (i, x) in xs.enumerated() {
                    i == 0 ? path.move(to: CGPoint(x: x, y: total[i])) : path.addLine(to: CGPoint(x: x, y: total[i]))
                }
            }
            .stroke(theme.curve, style: StrokeStyle(lineWidth: 1, lineJoin: .round))
            .opacity(settings.on ? 1 : 0.4)
        }
        .allowsHitTesting(false)
    }

    private func handles(_ grid: EqGrid, settings: EqSettings) -> some View {
        ZStack(alignment: .topLeading) {
            ForEach(Self.graphNodes, id: \.self) { node in
                let lowCut = node == Self.lowCutNode
                let on = (lowCut ? settings.lowCut.on : settings.bands[node].on) && settings.on
                let p = handlePoint(grid, settings: settings, band: node)
                let active = lowCut ? model.activeLowCut : model.activeBand == node
                Circle()
                    .fill(active ? theme.nodeActive : on ? theme.node : theme.nodeOff)
                    .frame(width: 9, height: 9)
                    .overlay(Circle().strokeBorder(theme.graphBg, lineWidth: 1))
                    .opacity(on ? 1 : 0.55)
                    .position(p)
                Text("\(lowCut ? 1 : node + 2)")
                    .font(.system(size: 8, weight: .bold).monospacedDigit())
                    .foregroundStyle(theme.graphText)
                    .fixedSize()
                    .position(x: p.x, y: p.y - 11)
                    .opacity(on ? 1 : 0.55)
            }
        }
        .allowsHitTesting(false)
    }

    /// A handle rides on the summed curve's offset: its band gain plus the
    /// output gain (while the EQ is ON), so the whole picture moves together.
    /// The LOW CUT's (`lowCutNode`) has no gain: at its frequency on the
    /// output gain's line.
    private func handlePoint(_ grid: EqGrid, settings: EqSettings, band: Int) -> CGPoint {
        let output = settings.on ? settings.gainDb : 0
        let hz: Double
        let db: Double
        if band == Self.lowCutNode {
            hz = settings.lowCut.freqHz
            db = output
        } else {
            let b = settings.bands[band]
            hz = b.freqHz
            db = (b.on ? b.gainDb : 0) + output
        }
        return CGPoint(x: min(max(grid.x(hz: hz), 4), grid.width - 4),
                       y: min(max(grid.y(db: db), 4), grid.height - 4))
    }

    /// Knob the pointer rests on (desktop hover) or the last one tapped
    /// (touch): its values show in the readout while nothing is dragged.
    @State private var hoverKnob: EqKnobID?

    /// Readout, bottom-right of the plot (above the frequency labels): the
    /// dragged band / output gain, else the hovered or last tapped knob.
    private func readout(_ grid: EqGrid, settings: EqSettings) -> some View {
        // An LFO knob under the pointer / being dragged reads out as the LFO,
        // not as its band.
        let lfoHover = hoverKnob.flatMap { $0.param.isLfo && (model.activeBand ?? $0.band) == $0.band ? $0 : nil }
        let target: EqKnobID? = lfoHover
            ?? model.activeBand.map { EqKnobID(band: $0, param: .gain) }
            ?? (model.activeGain ? .outputGain : model.activeLowCut ? .lowCut : hoverKnob)
        return Group {
            if let target {
                if target.isOutputGain {
                    readoutText("GAIN   \(EqGrid.readout(db: settings.gainDb))")
                } else if target.isLowCut {
                    readoutText("LOW CUT   \(EqGrid.readout(hz: settings.lowCut.freqHz))   36 dB/oct")
                } else if target.param.isLfo {
                    readoutText("LFO   speed \(settings.lfoSpeed)   depth \(settings.lfoDepth)")
                } else {
                    let b = settings.bands[target.band]
                    readoutText("\(EqGrid.readout(hz: b.freqHz))   \(EqGrid.readout(db: b.gainDb))   \(EqGrid.readout(q: b.q))")
                }
            }
        }
        .frame(width: grid.width, height: grid.height, alignment: .bottomTrailing)
        .allowsHitTesting(false)
    }

    private func readoutText(_ text: String) -> some View {
        Text(text)
            .font(.system(size: 10, weight: .medium).monospacedDigit())
            .foregroundStyle(theme.infoText)
            .fixedSize()
            .padding(.trailing, 8)
            .padding(.bottom, 18)
    }

    /// "20dB" chip, top-right of the plot: cycles the display range.
    private static let dbRangeChipWidth: CGFloat = 48
    private var dbRangeChip: some View {
        general(enabled: true, size: 20, padding: 7, action: { model.cycleDbRange() }) { _ in
            Text("\(Int(model.dbRange))dB").font(.system(size: 8, weight: .semibold).monospacedDigit())
        }
    }

    private func graphGesture(_ grid: EqGrid) -> some Gesture {
        DragGesture(minimumDistance: 0)
            .onChanged { gesture in
                if drag == nil {
                    let band = nearestBand(grid, to: gesture.startLocation)
                    // Touch: a second press right after a tap = Q mode.
                    let quick = lastTapEnd.map { Date().timeIntervalSince($0) < 0.4 } ?? false
                    // The LOW CUT moves as a gain-less band (frequency only).
                    let b = band == Self.lowCutNode ? EqBand(freqHz: model.settings.lowCut.freqHz) : model.settings.bands[band]
                    drag = GraphDrag(band: band, start: b, qMode: quick || shiftHeld(),
                                     freqLog: log(b.freqHz), gainDb: b.gainDb, qLog: log(b.q))
                    lastTapBand = band
                    hoverKnob = nil
                    if band == Self.lowCutNode {
                        model.beginGesture(band: nil, lowCut: true)
                    } else {
                        model.beginGesture(band: band)
                    }
                }
                guard var d = drag else { return }
                let t = gesture.translation
                let dx = t.width - d.lastTranslation.width
                let dy = t.height - d.lastTranslation.height
                d.lastTranslation = t
                if !d.moved, abs(t.width) < 2, abs(t.height) < 2 { drag = d; return }
                d.moved = true
                let fine = fineFactor()
                let logSpan = log(EqSettings.freqRange.upperBound) - log(EqSettings.freqRange.lowerBound)
                d.freqLog += Double(dx / grid.width) * logSpan / fine
                if d.qMode || shiftHeld() {
                    // 240 pt of travel sweeps the whole Q range (0.1 ... 10).
                    d.qLog += Double(-dy) * (log(EqSettings.qRange.upperBound) - log(EqSettings.qRange.lowerBound)) / 240 / fine
                } else {
                    d.gainDb += (grid.db(y: dy) - grid.db(y: 0)) / fine
                }
                let dd = d
                model.update { s in
                    s.on = true
                    if dd.band == Self.lowCutNode {
                        s.lowCut.on = true
                        s.lowCut.freqHz = exp(dd.freqLog)
                        s.lowCut.clamp()
                        return
                    }
                    s.bands[dd.band].on = true
                    s.bands[dd.band].freqHz = exp(dd.freqLog)
                    s.bands[dd.band].q = exp(dd.qLog)
                    if !(dd.qMode || shiftHeld()) { s.bands[dd.band].gainDb = dd.gainDb }
                }
                // Keep the accumulators inside the ranges so a long drag past
                // the edge comes back at once.
                d.freqLog = min(max(d.freqLog, log(EqSettings.freqRange.lowerBound)), log(EqSettings.freqRange.upperBound))
                d.qLog = min(max(d.qLog, log(EqSettings.qRange.lowerBound)), log(EqSettings.qRange.upperBound))
                d.gainDb = min(max(d.gainDb, EqSettings.gainRange.lowerBound), EqSettings.gainRange.upperBound)
                drag = d
            }
            .onEnded { _ in
                lastTapEnd = drag?.moved == true ? nil : Date()
                drag = nil
                model.endGesture()
            }
    }

    #if os(macOS)
    @State private var wheelEndTask: Task<Void, Never>?
    private enum WheelTarget: Equatable {
        case q(band: Int)
        case knob(EqKnobID)
    }
    @State private var wheelTarget: WheelTarget?

    /// One wheel burst = one history step: the target is picked on the
    /// first event and kept until 350 ms pass without one. Over the plot,
    /// 900 pt of wheel sweep the nearest band's Q range; over a knob, the
    /// panel knobs' law (full range over 720 pt, halved). Shift = 6x finer.
    private func wheel(at point: CGPoint, deltaY: CGFloat, size: CGSize, graphHeight: CGFloat) {
        guard deltaY != 0 else { return }
        if wheelTarget == nil {
            let plot = CGRect(x: 0, y: layout.topBarHeight, width: size.width - layout.dbRulerWidth, height: graphHeight)
            if let hit = knobFrames.first(where: { $0.value.insetBy(dx: -6, dy: -6).contains(point) }) {
                wheelTarget = .knob(hit.key)
                model.beginGesture(band: hit.key.gestureBand, outputGain: hit.key.isOutputGain, lowCut: hit.key.isLowCut)
            } else if plot.contains(point) {
                let grid = EqGrid(width: plot.width, height: plot.height, dbRange: model.dbRange)
                let band = nearestBand(grid, to: CGPoint(x: point.x - plot.minX, y: point.y - plot.minY))
                // The LOW CUT has no Q (fixed 36 dB/oct): nothing to turn.
                guard band != Self.lowCutNode else { return }
                wheelTarget = .q(band: band)
                model.beginGesture(band: band)
            } else {
                return // swallowed, nothing to turn
            }
        }
        let fine = NSEvent.modifierFlags.contains(.shift) ? 6.0 : 1.0
        switch wheelTarget {
        case .q(let band):
            let logSpan = log(EqSettings.qRange.upperBound) - log(EqSettings.qRange.lowerBound)
            let factor = exp(Double(deltaY) * logSpan / 900 / fine)
            model.update { s in s.bands[band].q *= factor }
        case .knob(let id):
            let delta = Double(deltaY) / (EqKnob.fullRangeTravel * 3) / (fine * 2)
            model.update { s in id.apply(normalized: min(max(id.normalized(s) + delta, 0), 1), to: &s) }
        case nil:
            return
        }
        wheelEndTask?.cancel()
        wheelEndTask = Task { @MainActor in
            try? await Task.sleep(for: .milliseconds(350))
            guard !Task.isCancelled else { return }
            wheelTarget = nil
            model.endGesture()
        }
    }
    #endif

    /// The nearest graph handle: a band, or `lowCutNode`.
    private func nearestBand(_ grid: EqGrid, to point: CGPoint) -> Int {
        var best = 0
        var bestDistance = CGFloat.infinity
        for band in Self.graphNodes {
            let p = handlePoint(grid, settings: model.settings, band: band)
            let d = hypot(p.x - point.x, p.y - point.y)
            if d < bestDistance { bestDistance = d; best = band }
        }
        return best
    }

    private func shiftHeld() -> Bool {
        #if os(macOS)
        NSEvent.modifierFlags.contains(.shift)
        #else
        false
        #endif
    }

    /// Alt / Option = 8x finer (Shift is taken by the Q mode).
    private func fineFactor() -> Double {
        #if os(macOS)
        NSEvent.modifierFlags.contains(.option) ? 8 : 1
        #else
        1
        #endif
    }

    // MARK: Value entry

    /// Double-click on a knob: a small field above it to type the value
    /// (Return commits, Escape / losing focus cancels). Accepts "1.2k",
    /// "+3", "-4.5", ",", trailing units.
    private struct ValueEntry: Equatable {
        var id: EqKnobID
        var text: String
    }
    @State private var valueEntry: ValueEntry?
    @FocusState private var valueEntryFocused: Bool

    private func openValueEntry(_ id: EqKnobID) {
        valueEntry = ValueEntry(id: id, text: id.editText(model.settings))
        DispatchQueue.main.async { valueEntryFocused = true }
    }

    private func commitValueEntry() {
        guard let entry = valueEntry else { return }
        if let value = EqBandParam.parse(entry.text) { model.set(entry.id, to: value) }
        valueEntry = nil
    }

    private var valueEntryField: some View {
        TextField("", text: Binding(get: { valueEntry?.text ?? "" }, set: { valueEntry?.text = $0 }))
            .textFieldStyle(.plain)
            .font(.system(size: 10, weight: .medium).monospacedDigit())
            .multilineTextAlignment(.center)
            .foregroundStyle(theme.topbarButtonText)
            .focused($valueEntryFocused)
            .onSubmit { commitValueEntry() }
            .onChange(of: valueEntryFocused) { _, focused in if !focused { valueEntry = nil } }
            #if os(macOS)
            .onExitCommand { valueEntry = nil }
            #else
            .keyboardType(.numbersAndPunctuation)
            #endif
            .frame(width: 56, height: 18)
            .background(theme.topbarButtonBg)
            .overlay(RoundedRectangle(cornerRadius: theme.buttonRadius).strokeBorder(theme.accentBg, lineWidth: 1))
            .clipShape(RoundedRectangle(cornerRadius: theme.buttonRadius))
    }

    // MARK: Band strip

    /// The LOW CUT column on the left, four band columns, the output GAIN
    /// column at the right end. The LFO band's column is wider by its two
    /// extra knobs (SPEED / DEPTH), the others share what is left.
    private static let bandKnobGap: CGFloat = 14
    private func bandColumnWidth(_ band: Int, width: CGFloat) -> CGFloat {
        let lfoExtra = 2 * (layout.knobSize + Self.bandKnobGap)
        let base = max(width - layout.lowCutColumnWidth - layout.gainColumnWidth - lfoExtra, 1) / CGFloat(EqSettings.bandCount)
        return band == EqSettings.lfoBand ? base + lfoExtra : base
    }

    private func bandStrip(width: CGFloat) -> some View {
        ZStack(alignment: .topLeading) {
            theme.bandBg
            HStack(spacing: 0) {
                lowCutColumn
                    .frame(width: layout.lowCutColumnWidth)
                ForEach(0..<EqSettings.bandCount, id: \.self) { band in
                    bandColumn(band)
                        .frame(width: bandColumnWidth(band, width: width))
                }
                gainColumn
                    .frame(width: layout.gainColumnWidth)
            }
        }
    }

    /// A title hanging over a knob (centred on it, not on the row).
    private func columnTitle(_ text: String) -> some View {
        Text(text)
            .font(.system(size: 8.5, weight: .semibold))
            .kerning(0.6)
            .foregroundStyle(theme.bandTitle)
            .fixedSize()
    }

    private func bandColumn(_ band: Int) -> some View {
        let b = model.settings.bands[band]
        let dim = !(b.on && model.settings.on)
        let gainID = EqKnobID(band: band, param: .gain)
        return VStack(spacing: 0) {
            HStack(alignment: .top, spacing: Self.bandKnobGap) {
                general(enabled: true, active: b.on, size: 18, action: { model.toggleBand(band) }) { _ in
                    Image(systemName: "power").font(.system(size: 9, weight: .bold))
                }
                .padding(.top, 3)
                knob(EqKnobID(band: band, param: .freq), dim: dim)
                knob(gainID, dim: dim)
                    .overlay(alignment: .top) {
                        // The value field opens where the title sits: step aside.
                        if valueEntry?.id != gainID { columnTitle(EqSettings.kind(of: band).title).offset(y: -15) }
                    }
                knob(EqKnobID(band: band, param: .q), dim: dim)
                if band == EqSettings.lfoBand {
                    knob(.lfoSpeed, dim: dim)
                    knob(.lfoDepth, dim: dim)
                }
            }
        }
        .padding(.top, 26)
    }

    /// The LOW CUT (36 dB/oct): power + frequency, dim while it or the EQ is OFF.
    private var lowCutColumn: some View {
        let lowCut = model.settings.lowCut
        return VStack(spacing: 0) {
            HStack(alignment: .top, spacing: Self.bandKnobGap) {
                general(enabled: true, active: lowCut.on, size: 18, action: { model.toggleLowCut() }) { _ in
                    Image(systemName: "power").font(.system(size: 9, weight: .bold))
                }
                .padding(.top, 3)
                knob(.lowCut, dim: !(lowCut.on && model.settings.on))
                    .overlay(alignment: .top) {
                        if valueEntry?.id != .lowCut { columnTitle("low cut").offset(y: -15) }
                    }
            }
        }
        .padding(.top, 26)
    }

    /// The EQ's output gain (±12 dB), after the bands: dim while the EQ is OFF.
    private var gainColumn: some View {
        VStack(spacing: 0) {
            knob(.outputGain, dim: !model.settings.on)
                .overlay(alignment: .top) {
                    if valueEntry?.id != .outputGain { columnTitle("output").offset(y: -15) }
                }
        }
        .padding(.top, 26)
    }

    private func knob(_ id: EqKnobID, dim: Bool) -> some View {
        let editing = valueEntry?.id == id
        let lfo = id.param.isLfo
        return VStack(spacing: 3) {
            EqKnob(normalized: id.normalized(model.settings), size: layout.knobSize,
                   body: lfo ? theme.lfoKnobBody : theme.knobBody,
                   dial: lfo ? theme.lfoKnobDial : theme.knobDial, ring: theme.knobRing,
                   onBegin: {
                       hoverKnob = id // a plain tap leaves the readout on this knob
                       model.beginGesture(band: id.gestureBand, outputGain: id.isOutputGain, lowCut: id.isLowCut)
                   },
                   onChange: { n in model.update { id.apply(normalized: n, to: &$0) } },
                   onEnd: { model.endGesture() },
                   onDoubleTap: { openValueEntry(id) })
            Text(id.param.label)
                .font(.system(size: 8, weight: .semibold))
                .foregroundStyle(theme.knobLabel)
                .fixedSize()
        }
        .opacity(dim ? 0.45 : 1)
        .contentShape(Rectangle())
        .onHover { inside in
            if inside { hoverKnob = id } else if hoverKnob == id { hoverKnob = nil }
        }
        .background(GeometryReader { geo in
            Color.clear.preference(key: EqKnobFramesKey.self, value: [id: geo.frame(in: .named(Self.space))])
        })
        .overlay(alignment: .top) {
            if editing { valueEntryField.offset(y: -24) }
        }
        .zIndex(editing ? 1 : 0)
    }
}

// MARK: - Knob

/// A small self-contained dial over a normalized 0...1 value: vertical drag
/// (240 pt = full range, Shift = 8x finer on the desktop), double-tap =
/// `onDoubleTap` (reset). The caller maps the normalized value to its law.
private struct EqKnob: View {
    let normalized: Double
    let size: CGFloat
    let body_: Color
    let dial: Color
    let ring: Color
    let onBegin: () -> Void
    let onChange: (Double) -> Void
    let onEnd: () -> Void
    let onDoubleTap: () -> Void

    init(normalized: Double, size: CGFloat, body: Color, dial: Color, ring: Color,
         onBegin: @escaping () -> Void, onChange: @escaping (Double) -> Void,
         onEnd: @escaping () -> Void, onDoubleTap: @escaping () -> Void) {
        self.normalized = normalized
        self.size = size
        self.body_ = body
        self.dial = dial
        self.ring = ring
        self.onBegin = onBegin
        self.onChange = onChange
        self.onEnd = onEnd
        self.onDoubleTap = onDoubleTap
    }

    @State private var dragValue: Double?
    @State private var lastHeight: CGFloat = 0

    static let fullRangeTravel: CGFloat = 240

    var body: some View {
        let clamped = min(max(normalized, 0), 1)
        let degrees = -140.0 + 280.0 * clamped
        return ZStack {
            Circle()
                .fill(body_)
                .overlay(Circle().strokeBorder(ring, lineWidth: 2))
            RoundedRectangle(cornerRadius: 0.8)
                .fill(dial)
                .frame(width: 1.6, height: size * 0.28)
                .offset(y: -size * 0.5 + 3.5 + size * 0.14)
                .rotationEffect(.degrees(degrees))
        }
        .frame(width: size, height: size)
        .contentShape(Circle().scale(1.5))
        .gesture(
            DragGesture(minimumDistance: 0)
                .onChanged { gesture in
                    if dragValue == nil {
                        dragValue = clamped
                        lastHeight = 0
                        onBegin()
                    }
                    guard var value = dragValue else { return }
                    let height = gesture.translation.height
                    value -= Double((height - lastHeight) / (Self.fullRangeTravel * precision()))
                    lastHeight = height
                    value = min(max(value, 0), 1)
                    dragValue = value
                    onChange(value)
                }
                .onEnded { _ in
                    dragValue = nil
                    onEnd()
                }
        )
        .simultaneousGesture(TapGesture(count: 2).onEnded {
            dragValue = nil
            onDoubleTap()
        })
    }

    private func precision() -> CGFloat {
        #if os(macOS)
        NSEvent.modifierFlags.contains(.shift) ? 8 : 1
        #else
        1
        #endif
    }
}

// MARK: - Wheel probe (mac)

#if os(macOS)
/// Invisible AppKit view over the plot that hears scroll wheels through a
/// local event monitor (bounds-checked per event) and never hit-tests, so
/// SwiftUI keeps every click and drag. Reports the pointer in its own
/// y-down coordinates.
private final class EqWheelProbeView: NSView {
    var onWheel: ((CGPoint, CGFloat) -> Void)?
    private var monitor: Any?

    override var isFlipped: Bool { true }
    override func hitTest(_ point: NSPoint) -> NSView? { nil }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        guard monitor == nil, window != nil else { return }
        monitor = NSEvent.addLocalMonitorForEvents(matching: .scrollWheel) { [weak self] event in
            guard let self, let window = self.window, event.window === window else { return event }
            let point = self.convert(event.locationInWindow, from: nil)
            guard self.bounds.contains(point) else { return event }
            self.onWheel?(point, event.oxoDeviceDeltaY)
            return nil
        }
    }

    deinit {
        if let monitor { NSEvent.removeMonitor(monitor) }
    }
}

private struct EqWheelProbe: NSViewRepresentable {
    let onWheel: (CGPoint, CGFloat) -> Void

    func makeNSView(context: Context) -> EqWheelProbeView {
        let view = EqWheelProbeView(frame: .zero)
        view.onWheel = onWheel
        return view
    }

    func updateNSView(_ view: EqWheelProbeView, context: Context) { view.onWheel = onWheel }
}
#endif

// MARK: - Button

/// The audio editor's chip, kept private there: outlined, filled with the
/// accent while ON or held.
private struct EqButton<Label: View>: View {
    let enabled: Bool
    let bg: Color
    let text: Color
    let border: Color
    let accentBg: Color
    let accentFg: Color
    var active = false
    let radius: CGFloat
    let height: CGFloat
    let padding: CGFloat
    var minWidth: CGFloat? = nil
    let action: () -> Void
    @ViewBuilder let label: (Color) -> Label

    var body: some View {
        Button(action: action) { EmptyView() }
            .buttonStyle(Style(button: self))
            .opacity(enabled ? 1 : 0.35)
            .disabled(!enabled)
    }

    private struct Style: ButtonStyle {
        let button: EqButton

        func makeBody(configuration: Configuration) -> some View {
            let lit = button.active || configuration.isPressed
            let text = lit ? button.accentFg : button.text
            button.label(text)
                .foregroundStyle(text)
                .lineLimit(1)
                .fixedSize()
                .allowsHitTesting(false)
                .padding(.horizontal, button.padding)
                .frame(minWidth: button.minWidth)
                .frame(height: button.height)
                .background(lit ? button.accentBg : button.bg)
                .overlay(RoundedRectangle(cornerRadius: button.radius)
                    .strokeBorder(lit ? button.accentBg : button.border, lineWidth: 1))
                .clipShape(RoundedRectangle(cornerRadius: button.radius))
                .contentShape(Rectangle())
        }
    }
}

// MARK: - Clipboard

/// The EQ clipboard = the SYSTEM pasteboard, type `com.oxo.music.eq`:
/// `{"format": "oxo_eq", "version": 1, "eq": <EqSettings JSON>}` — the
/// slot's own `eq` object, so an EQ copied in Oxo Simple pastes in Oxo Drums
/// and back, across instances and hosts. (Windows: a shared FILE, `Oxo
/// Music/Clipboard/eq.json`, same bytes.) A newer version / foreign format
/// reads as nothing.
enum EqClipboard {
    static let pasteboardTypeName = "com.oxo.music.eq"
    static let format = "oxo_eq"
    static let version = 1

    private struct Document: Codable {
        var format: String
        var version: Int
        var eq: EqSettings
    }

    /// Cheap change counter (reading it never triggers the iOS paste prompt).
    static var changeCount: Int {
#if os(macOS)
        NSPasteboard.general.changeCount
#else
        UIPasteboard.general.changeCount
#endif
    }

    /// The type is present (no read: no iOS paste prompt).
    static var hasContent: Bool {
#if os(macOS)
        NSPasteboard.general.availableType(from: [NSPasteboard.PasteboardType(pasteboardTypeName)]) != nil
#else
        UIPasteboard.general.contains(pasteboardTypes: [pasteboardTypeName])
#endif
    }

    static func write(_ settings: EqSettings) -> Bool {
        guard let data = try? JSONEncoder().encode(Document(format: format, version: version, eq: settings)) else {
            return false
        }
#if os(macOS)
        let pasteboard = NSPasteboard.general
        pasteboard.clearContents()
        return pasteboard.setData(data, forType: NSPasteboard.PasteboardType(pasteboardTypeName))
#else
        UIPasteboard.general.setData(data, forPasteboardType: pasteboardTypeName)
        return true
#endif
    }

    static func read() -> EqSettings? {
#if os(macOS)
        let data = NSPasteboard.general.data(forType: NSPasteboard.PasteboardType(pasteboardTypeName))
#else
        let data = UIPasteboard.general.data(forPasteboardType: pasteboardTypeName)
#endif
        guard let data, let document = try? JSONDecoder().decode(Document.self, from: data),
              document.format == format, document.version <= version else { return nil }
        return document.eq
    }
}
