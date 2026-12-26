//
//  DrumsGateGestures.swift
//  Oxo Drums — the gate grid's mouse tools (Geist's conventions). The C++
//  twin is `DrumsSequencerPanel`'s gate gestures (OxoWinDrumsSequencer.h).
//
//  NOTES have a LENGTH (the gate cell's value, in steps): every tool hits a
//  note on ANY cell it covers and acts on the whole note.
//  - Click = PENCIL: an empty cell gets a 1-step note, the drag adds notes
//    along the PRESSED row (existing notes stay, cells they cover are
//    skipped). A click on a note does nothing; press + drag = MOVE that note
//    (any direction, like a selection's move, Option = COPY; it is not
//    selected afterwards).
//  - With a selection, the FIRST click anywhere but on a selected note only
//    DESELECTS (no note, no move).
//  - Command + drag on a note = its value in the PARAMETER LANE shown
//    (`DrumsStore.laneKind`, vertical; a selected note = every selected
//    note's, relative; the lane's full range over ~127 points, at most 12
//    points a unit); a horizontal drag does nothing. POSITION = the
//    selected pad's notes only (the one slice grid known), none without one.
//  - NOTE LENGTH (Live's, no modifier): over a note's left / right EDGE the
//    cursor turns to a horizontal resize; press + drag sets the note's start / end on
//    the nearest step line (a selected note = every selected note, by the
//    same amount, stopping when one hits its limit). 1 step minimum, the
//    end stays inside the row's last step (a note already past it can only
//    shrink). The start carries the note's step values. The resize cursor
//    shows ONLY where a drag can change something (an edge with room);
//    elsewhere the note's middle tools apply. Command / Option over an edge
//    = the lane drag / copy, as in the middle.
//  - OVERLAP RULE (move, copy, resize — `DrumsPatternModel.placeNotes`): a
//    note starting inside a placed note goes, an earlier note running into
//    a later one ends at its start. During the drag those notes show as
//    dashed GHOSTS at their original span and come back if the drag goes
//    back.
//  - Right-click = ERASER: every note the drag crosses goes, on any row.
//  - Wheel = the VIEW (the ruler's zoom / pan, Live's gestures): Command +
//    vertical = ZOOM around the pointer (wheel away = in, natural scrolling
//    ignored), horizontal (trackpad swipe, Shift + wheel) = PAN, pinch =
//    zoom. Plain vertical does nothing (and never reaches the host).
//  - Shift-drag = SELECTION rectangle: the notes it touches TOGGLE their
//    selected flag (a second rectangle adds / removes); a Shift-CLICK (no
//    drag) on a note toggles that note, off a note clears the selection.
//    Shift + DOUBLE-click (on a note or an empty cell) = every note of that
//    row is added to the selection (as it was before the first click).
//  - With a selection: drag a selected note = MOVE the selection (whole
//    steps: every lane's value travels, the sources return to defaults),
//    Option held = COPY (the originals stay), right-click on a selected
//    note = DELETE the selection. The block moves on both axes, clamped
//    inside the pattern (the pointer's step is read inside the view).
//  - Columns follow the ruler's zoom / pan (`DrumsStore.viewport`).
//  - Last A / P / L armed: the press sets the last step, nothing else.
//  Every gesture is ONE undo step (`beginPatternGesture` .. `end`).
//

import SwiftUI
#if os(macOS)
import AppKit
#endif

final class DrumsGateGestureController {
    enum Button { case primary, secondary }

    struct Modifiers {
        var shift = false
        var option = false
        var command = false
        var control = false
    }

    enum Cursor: Equatable { case arrow, pencil, eraser, select, move, moveDrag, copy, velocity, resize(Edge) }

    /// The note edge a press grabs (resize).
    enum Edge { case start, end }

    private enum Mode {
        case idle
        /// The press was consumed (last-step mode, a selection deleted).
        case consumed(Cursor)
        case pencil(pad: Int, lastStep: Int)
        /// A press on a note (`cell` = its start), waiting for the drag to
        /// start its MOVE; `step` = the pressed step (the move's anchor).
        case notePress(cell: DrumsGateCell, step: Int, start: CGPoint)
        /// A Command press on a note, waiting for the drag's direction
        /// (vertical = `targets`' value in the lane shown, horizontal = nothing).
        case lanePress(targets: [DrumsGateCell], start: CGPoint)
        /// `targets` = the notes edited, with their `kind` value at the press.
        case laneDrag(kind: DrumsLaneKind, range: ClosedRange<Int>, targets: [(cell: DrumsGateCell, start: Int)],
                      startY: CGFloat)
        case eraser(last: CGPoint)
        /// `base` = the selection before the press; the rectangle's notes
        /// toggle it once the press travels (`dragged`).
        case marquee(start: CGPoint, base: Set<DrumsGateCell>, dragged: Bool)
        /// `select` = the moved notes are the selection afterwards (a
        /// selection's move; a lone note dragged stays unselected).
        case move(origin: DrumsPatternModel, sources: [DrumsGateCell], anchor: (row: Int, step: Int),
                  applied: (pads: Int, steps: Int, copy: Bool)?, select: Bool)
        /// A resize drag on `anchor`'s `edge`: every note of `targets`
        /// (their spans at the press) changes by the same `applied` steps.
        case resize(origin: DrumsPatternModel, targets: [DrumsGateNote], anchor: DrumsGateNote, edge: Edge,
                    applied: Int?, select: Bool)
    }

    private typealias L = DrumsL.Sequencer

    weak var drums: DrumsStore?
    /// Slices of the selected pad's grid (the POSITION lane's range).
    var selectedPadWaveCount = 0
    private var mode: Mode = .idle
    private var groupOpen = false
    /// The pointer over the grid (nil off it): a modifier pressed without a
    /// move re-reads the hover cursor here.
    var hoverPoint: CGPoint?

    /// Travel (design points) before a press on a note picks its direction.
    private static let directionThreshold: CGFloat = 3
    /// Command drag: the lane's span over this many design points of
    /// vertical travel (velocity = 1 a point), never under `lanePointsPerUnitMax`
    /// points a unit (a short range stays steerable).
    private static let lanePointsPerSpan: CGFloat = 127
    private static let lanePointsPerUnitMax: CGFloat = 12
    /// Resize: the width (design points) of a note's edge zones: a fifth
    /// of a column within 6..12, never over a third of the note (its
    /// middle stays a plain pointer).
    private static let edgeZone: CGFloat = 6
    private static let edgeZoneMax: CGFloat = 12
    /// The selection a Shift-CLICK found (before its toggle), for the press
    /// right after it: the second click of a Shift + double-click.
    private var shiftClickBase: Set<DrumsGateCell>?
    /// iPAD resize: added to the finger's x, so the grabbed edge follows the
    /// finger's TRAVEL (not its position). 0 on the mac.
    private var resizeOffsetX: CGFloat = 0

    var isActive: Bool {
        if case .idle = mode { return false }
        return true
    }

    // MARK: Geometry (grid-local design points)

    private var currentRowHeight: CGFloat {
        if let drums { return L.rowHeight(for: drums) }
        return L.rowHeight
    }

    /// The step under x through the view (may lie outside the pattern).
    private func step(atX x: CGFloat, in drums: DrumsStore) -> Int {
        drums.viewport.stepIndex(atX: x, width: L.gridWidth)
    }
    private func row(atY y: CGFloat) -> Int { Int((y / currentRowHeight).rounded(.down)) }

    private func cell(at point: CGPoint, in drums: DrumsStore) -> DrumsGateCell? {
        let step = step(atX: point.x, in: drums), row = row(atY: point.y)
        guard point.x >= 0, point.x < L.gridWidth, (0..<DrumsStore.stepCount).contains(step),
              (0..<L.rowCount).contains(row) else { return nil }
        return DrumsGateCell(pad: L.pad(ofRow: row), step: step)
    }

    /// The note covering the cell under the point.
    private func note(at point: CGPoint, in drums: DrumsStore) -> DrumsGateNote? {
        guard let cell = cell(at: point, in: drums) else { return nil }
        return drums.note(pad: cell.pad, step: cell.step)
    }

    /// The step under x, the pointer held inside the view (and the pattern).
    private func clampedStep(atX x: CGFloat, in drums: DrumsStore) -> Int {
        let visible = drums.viewport.visibleSteps
        return min(max(step(atX: min(max(x, 0), L.gridWidth - 0.01), in: drums), visible.lowerBound), visible.upperBound)
    }

    /// The step LINE nearest to x (a note edge snaps there), x held inside
    /// the view.
    private func nearestBoundary(atX x: CGFloat, in drums: DrumsStore) -> Int {
        let step = drums.viewport.step(atX: min(max(x, 0), L.gridWidth), width: L.gridWidth)
        return min(max(Int(step.rounded()), 0), DrumsStore.stepCount)
    }

    /// What a plain press at the point resizes: the note edge under it
    /// (the zones at both ends of the bar, the middle stays a plain
    /// pointer) and the notes that follow (the selection when the note is
    /// selected). Nil when that edge has no room to move (a 1-step note's
    /// start at step 0, its end at the row's limit...): the resize cursor
    /// shows exactly where a drag changes something.
    private func resizeGrab(at point: CGPoint, in drums: DrumsStore)
        -> (note: DrumsGateNote, edge: Edge, targets: [DrumsGateNote], selected: Bool)? {
        guard let note = note(at: point, in: drums) else { return nil }
        let viewport = drums.viewport
        let x0 = viewport.x(forStep: CGFloat(note.step), width: L.gridWidth)
        let x1 = viewport.x(forStep: CGFloat(min(note.end, DrumsStore.stepCount)), width: L.gridWidth)
        let column = L.gridWidth / max(viewport.length, 1)
        let zone = min(max(Self.edgeZone, column * 0.2), Self.edgeZoneMax, (x1 - x0) / 3)
        let edge: Edge
        if point.x <= x0 + zone { edge = .start } else if point.x >= x1 - zone { edge = .end } else { return nil }
        let selection = drums.selectedGateCells
        let selected = selection.contains(note.cell)
        let targets = selected
            ? selection.compactMap { drums.gate(pad: $0.pad, step: $0.step) ? drums.note(pad: $0.pad, step: $0.step) : nil }
            : [note]
        let range = Self.resizeRange(targets, edge: edge, in: drums.pattern)
        guard range.lowerBound < 0 || range.upperBound > 0 else { return nil }
        return (note, edge, targets, selected)
    }

    /// The deltas (steps) a resize of `targets`' `edge` may take: 1 step
    /// minimum, the start inside the pattern, the end inside the row's last
    /// step (a note already past it may only shrink). Always holds 0.
    private static func resizeRange(_ targets: [DrumsGateNote], edge: Edge, in pattern: DrumsPatternModel) -> ClosedRange<Int> {
        let low: Int, high: Int
        switch edge {
        case .end:
            low = targets.map { 1 - $0.length }.max() ?? 0
            high = targets.map { max(pattern.noteEndLimit(pad: $0.pad, step: $0.step), $0.end) - $0.end }.min() ?? 0
        case .start:
            low = -(targets.map(\.step).min() ?? 0)
            high = targets.map { $0.length - 1 }.min() ?? 0
        }
        return min(low, 0)...max(high, 0)
    }

    // MARK: Cursor

    func hoverCursor(at point: CGPoint, modifiers: Modifiers) -> Cursor {
        guard let drums, drums.lastStepMode == .off, cell(at: point, in: drums) != nil else { return .arrow }
        if modifiers.shift { return .select }
        if !modifiers.command && !modifiers.option, let grab = resizeGrab(at: point, in: drums) { return .resize(grab.edge) }
        guard let note = note(at: point, in: drums) else {
            if modifiers.command || modifiers.option || hasVisibleSelection(drums) { return .arrow }
            return .pencil
        }
        let selected = drums.selectedGateCells.contains(note.cell)
        // A press with a selection elsewhere only deselects.
        if !selected && hasVisibleSelection(drums) { return .arrow }
        if modifiers.command { return .velocity }
        return modifiers.option ? .copy : .move
    }

    func dragCursor(modifiers: Modifiers) -> Cursor {
        switch mode {
        case .idle: return .arrow
        case .pencil: return .pencil
        case .notePress: return modifiers.option ? .copy : .moveDrag
        case .lanePress: return .velocity
        case .consumed(let cursor): return cursor
        case .laneDrag: return .velocity
        case .eraser: return .eraser
        case .marquee: return .select
        case .move: return modifiers.option ? .copy : .moveDrag
        case .resize(_, _, _, let edge, _, _): return .resize(edge)
        }
    }

    // MARK: Events

    /// `clickCount` = the press's click count (2 = the second of a double-click).
    func down(_ button: Button, at point: CGPoint, modifiers: Modifiers, clickCount: Int = 1) {
        guard let drums else { return }
        endGesture()
        let previousShiftClickBase = shiftClickBase
        shiftClickBase = nil
        guard let cell = cell(at: point, in: drums) else { return }
        let hit = drums.note(pad: cell.pad, step: cell.step)
        let selection = drums.selectedGateCells
        if button == .secondary {
            if let hit, selection.contains(hit.cell) {
                beginGroup()
                for selected in selection { drums.writeCell(pad: selected.pad, lane: .gate, step: selected.step, value: 0) }
                drums.clearGateSelection()
                mode = .consumed(.eraser)
            } else {
                drums.clearGateSelection()
                beginGroup()
                if let hit { drums.writeCell(pad: hit.pad, lane: .gate, step: hit.step, value: 0) }
                mode = .eraser(last: point)
            }
            flush()
            return
        }
        if drums.lastStepMode != .off {
            drums.setGate(pad: cell.pad, step: cell.step, on: true) // the armed mode takes the press
            mode = .consumed(.arrow)
            return
        }
        // Shift + DOUBLE-click = every note of the pressed row joins the
        // selection the first click found (its toggle undone).
        if modifiers.shift && clickCount >= 2 {
            let base = previousShiftClickBase ?? drums.selectedGateCells
            drums.setGateSelection(base.union(drums.pattern.notes(pad: cell.pad).map(\.cell)))
            mode = .consumed(.select)
            return
        }
        if modifiers.shift {
            mode = .marquee(start: point, base: drums.selectedGateCells, dragged: false)
            return
        }
        let selectedNotes = selection.filter { drums.gate(pad: $0.pad, step: $0.step) }
        if !modifiers.command && !modifiers.option, let grab = resizeGrab(at: point, in: drums) {
            if !grab.selected { drums.clearGateSelection() }
            beginGroup()
            mode = .resize(origin: drums.pattern, targets: grab.targets, anchor: grab.note, edge: grab.edge,
                           applied: nil, select: grab.selected)
            return
        }
        if let hit, selection.contains(hit.cell) {
            if modifiers.command {
                mode = .lanePress(targets: Array(selectedNotes), start: point)
                return
            }
            beginGroup()
            mode = .move(origin: drums.pattern, sources: Array(selectedNotes),
                         anchor: (row(atY: point.y), cell.step), applied: nil, select: true)
            return
        }
        // The first click with a selection elsewhere only deselects.
        if !selectedNotes.isEmpty {
            drums.clearGateSelection()
            mode = .consumed(.arrow)
            return
        }
        drums.clearGateSelection()
        if let hit {
            mode = modifiers.command ? .lanePress(targets: [hit.cell], start: point)
                : .notePress(cell: hit.cell, step: cell.step, start: point)
            return
        }
        beginGroup()
        drums.writeCell(pad: cell.pad, lane: .gate, step: cell.step, value: 1)
        flush()
        mode = .pencil(pad: cell.pad, lastStep: cell.step)
    }

    func drag(to point: CGPoint, modifiers: Modifiers) {
        guard let drums else { return }
        switch mode {
        case .idle, .consumed:
            return
        case .pencil(let pad, let lastStep):
            mode = .pencil(pad: pad, lastStep: paintRow(pad: pad, from: lastStep, toX: point.x, in: drums))
        case .eraser(let last):
            eraseAlong(from: last, to: point, in: drums)
            mode = .eraser(last: point)
        case .notePress(let cell, let step, let start):
            guard Self.travelled(from: start, to: point) else { return }
            beginGroup()
            mode = .move(origin: drums.pattern, sources: [cell], anchor: (row(atY: start.y), step),
                         applied: nil, select: false)
            drag(to: point, modifiers: modifiers)
        case .lanePress(var targets, let start):
            guard Self.travelled(from: start, to: point) else { return }
            guard abs(point.y - start.y) >= abs(point.x - start.x) else {
                mode = .consumed(.arrow) // Command + horizontal: nothing
                return
            }
            let kind = drums.laneKind
            // Velocity keeps a note audible (0 = silent); POSITION spans the
            // selected pad's slices, the only grid known here.
            let range = kind == .velocity ? 1...127 : kind.range(waveCount: selectedPadWaveCount)
            if kind == .position { targets = range.upperBound > 0 ? targets.filter { $0.pad == drums.selectedPad } : [] }
            guard !targets.isEmpty else {
                mode = .consumed(.velocity)
                return
            }
            beginGroup()
            mode = .laneDrag(kind: kind, range: range, targets: targets.map {
                ($0, drums.laneValue(pad: $0.pad, lane: kind, step: $0.step))
            }, startY: start.y)
            drag(to: point, modifiers: modifiers)
        case .laneDrag(let kind, let range, let targets, let startY):
            let span = CGFloat(range.upperBound - range.lowerBound)
            let perPoint = max(span / Self.lanePointsPerSpan, 1 / Self.lanePointsPerUnitMax)
            let delta = Int(((startY - point.y) * perPoint).rounded())
            for target in targets {
                drums.writeCell(pad: target.cell.pad, lane: kind, step: target.cell.step,
                                value: min(max(target.start + delta, range.lowerBound), range.upperBound))
            }
            flush()
        case .marquee(let start, let base, let dragged):
            guard dragged || Self.travelled(from: start, to: point) else { return }
            mode = .marquee(start: start, base: base, dragged: true)
            updateMarquee(to: point, from: start, base: base)
        case .move(let origin, let sources, let anchor, let applied, let select):
            guard !sources.isEmpty else { return }
            // Rows grow downwards, pads upwards.
            var dPad = anchor.row - row(atY: point.y)
            var dStep = clampedStep(atX: point.x, in: drums) - anchor.step
            let pads = sources.map(\.pad), steps = sources.map(\.step)
            let ends = sources.map { min($0.step + max(origin.pads[$0.pad][.gate].steps[$0.step], 1), DrumsStore.stepCount) }
            dPad = min(max(dPad, -(pads.min() ?? 0)), DrumsStore.padsPerEngine - 1 - (pads.max() ?? 0))
            dStep = min(max(dStep, -(steps.min() ?? 0)), DrumsStore.stepCount - (ends.max() ?? 1))
            let copy = modifiers.option
            if let applied, applied.pads == dPad, applied.steps == dStep, applied.copy == copy { return }
            var target = origin
            if !copy {
                for source in sources {
                    for kind in DrumsLaneKind.allCases {
                        target.pads[source.pad][kind].steps[source.step] = kind.defaultValue
                    }
                }
            }
            for source in sources {
                for kind in DrumsLaneKind.allCases where kind != .gate {
                    target.pads[source.pad + dPad][kind].steps[source.step + dStep] =
                        origin.pads[source.pad][kind].steps[source.step]
                }
            }
            setGhosts(target.placeNotes(sources.map {
                DrumsGateNote(pad: $0.pad + dPad, step: $0.step + dStep, length: origin.pads[$0.pad][.gate].steps[$0.step])
            }))
            drums.writeCells(from: target)
            flush()
            if select {
                drums.setGateSelection(Set(sources.map { DrumsGateCell(pad: $0.pad + dPad, step: $0.step + dStep) }))
            }
            mode = .move(origin: origin, sources: sources, anchor: anchor, applied: (dPad, dStep, copy), select: select)
        case .resize(let origin, let targets, let anchor, let edge, let applied, let select):
            guard !targets.isEmpty else { return }
            let boundary = nearestBoundary(atX: point.x + resizeOffsetX, in: drums)
            let range = Self.resizeRange(targets, edge: edge, in: origin)
            let delta = min(max(boundary - (edge == .end ? anchor.end : anchor.step), range.lowerBound), range.upperBound)
            if delta == applied { return }
            var target = origin
            let placed = targets.map {
                edge == .end ? DrumsGateNote(pad: $0.pad, step: $0.step, length: $0.length + delta)
                    : DrumsGateNote(pad: $0.pad, step: $0.step + delta, length: $0.length - delta)
            }
            // The resized notes leave the base; a moved start carries its
            // step's values (every lane, like a move).
            for note in targets {
                let kinds = edge == .start && delta != 0 ? DrumsLaneKind.allCases : [.gate]
                for kind in kinds { target.pads[note.pad][kind].steps[note.step] = kind.defaultValue }
            }
            if edge == .start && delta != 0 {
                for note in targets {
                    for kind in DrumsLaneKind.allCases where kind != .gate {
                        target.pads[note.pad][kind].steps[note.step + delta] = origin.pads[note.pad][kind].steps[note.step]
                    }
                }
            }
            setGhosts(target.placeNotes(placed))
            drums.writeCells(from: target)
            flush()
            if select { drums.setGateSelection(Set(placed.map(\.cell))) }
            mode = .resize(origin: origin, targets: targets, anchor: anchor, edge: edge, applied: delta, select: select)
        }
    }

    func up() {
        // A Shift-CLICK (the press never travelled): on a note = toggle its
        // selected flag, off a note = clear the selection.
        if case .marquee(let start, let base, false) = mode, let drums {
            shiftClickBase = base
            if let note = note(at: start, in: drums) {
                drums.setGateSelection(base.symmetricDifference([note.cell]))
            } else {
                drums.clearGateSelection()
            }
        }
        endGesture()
    }

    private static func travelled(from start: CGPoint, to point: CGPoint) -> Bool {
        max(abs(point.x - start.x), abs(point.y - start.y)) >= directionThreshold
    }

    /// A selection the user can see: selected cells that still hold a note.
    private func hasVisibleSelection(_ drums: DrumsStore) -> Bool {
        drums.selectedGateCells.contains { drums.gate(pad: $0.pad, step: $0.step) }
    }

    /// Wheel over the grid (points, vertical in the device's direction): the
    /// ruler's wheel, its vertical (zoom) only with Command. Always handled
    /// over the grid; a drag owns it.
    func wheel(at point: CGPoint, deltaX: CGFloat, deltaY: CGFloat, modifiers: Modifiers) -> Bool {
        guard let drums, !isActive else { return isActive }
        drums.rulerWheel(deltaX: deltaX, deltaY: modifiers.command ? deltaY : 0, x: point.x, width: L.gridWidth)
        return true
    }

    /// Trackpad pinch: the ruler's (`scale` since the pinch began, nil = ended).
    func magnify(scale: CGFloat?, at point: CGPoint) {
        guard let drums, !isActive else { return }
        if let scale { drums.rulerMagnify(scale: scale, x: point.x, width: L.gridWidth) } else { drums.rulerMagnifyEnded() }
    }

    // MARK: Helpers

    /// Pencil along one row: a 1-step note on every free step between the
    /// last one and the pointer's (a fast drag skips columns; cells a note
    /// covers stay). Returns the new last step.
    private func paintRow(pad: Int, from lastStep: Int, toX x: CGFloat, in drums: DrumsStore) -> Int {
        let step = clampedStep(atX: x, in: drums)
        guard step != lastStep else { return lastStep }
        let direction = step > lastStep ? 1 : -1
        for target in stride(from: lastStep + direction, through: step, by: direction)
        where drums.note(pad: pad, step: target) == nil {
            drums.writeCell(pad: pad, lane: .gate, step: target, value: 1)
        }
        flush()
        return step
    }

    /// Eraser: every note the pointer's segment crosses (sampled finer than
    /// a cell, so a fast diagonal drag misses none), on any row.
    private func eraseAlong(from start: CGPoint, to end: CGPoint, in drums: DrumsStore) {
        let spacing = min(L.gridWidth / drums.viewport.length, currentRowHeight) / 3
        let count = max(Int((hypot(end.x - start.x, end.y - start.y) / spacing).rounded(.up)), 1)
        var erased = false
        for index in 1...count {
            let t = CGFloat(index) / CGFloat(count)
            let point = CGPoint(x: start.x + (end.x - start.x) * t, y: start.y + (end.y - start.y) * t)
            guard let note = note(at: point, in: drums) else { continue }
            drums.writeCell(pad: note.pad, lane: .gate, step: note.step, value: 0)
            erased = true
        }
        if erased { flush() }
    }

    /// The rectangle from `start` to `point` (clamped to the grid) toggles
    /// the selected flag of every note it touches (any cell of it), over
    /// `base`.
    private func updateMarquee(to point: CGPoint, from start: CGPoint, base: Set<DrumsGateCell>) {
        guard let drums else { return }
        let bounds = CGRect(x: 0, y: 0, width: L.gridWidth, height: currentRowHeight * CGFloat(L.rowCount))
        let clamp = { (p: CGPoint) in
            CGPoint(x: min(max(p.x, 0), bounds.maxX), y: min(max(p.y, 0), bounds.maxY))
        }
        let a = clamp(start), b = clamp(point)
        let rect = CGRect(x: min(a.x, b.x), y: min(a.y, b.y), width: abs(a.x - b.x), height: abs(a.y - b.y))
        drums.gateMarquee = rect
        let rowOf = { (y: CGFloat) in min(max(self.row(atY: y), 0), L.rowCount - 1) }
        let steps = clampedStep(atX: rect.minX, in: drums)...clampedStep(atX: rect.maxX, in: drums)
        let rows = rowOf(rect.minY)...rowOf(rect.maxY)
        var cells = Set<DrumsGateCell>()
        for row in rows {
            let pad = L.pad(ofRow: row)
            for step in steps {
                if let note = drums.note(pad: pad, step: step) { cells.insert(note.cell) }
            }
        }
        drums.setGateSelection(base.symmetricDifference(cells))
    }

    private func setGhosts(_ ghosts: [DrumsGateNote]) {
        if drums?.gateGhosts != ghosts { drums?.gateGhosts = ghosts }
    }

    private func beginGroup() {
        guard !groupOpen else { return }
        groupOpen = true
        drums?.beginPatternGesture()
    }

    private func flush() {
        if groupOpen { drums?.flushPatternGesture() }
    }

    private func endGesture() {
        if case .marquee = mode { drums?.gateMarquee = nil }
        setGhosts([])
        mode = .idle
        resizeOffsetX = 0
        if groupOpen {
            groupOpen = false
            drums?.endPatternGesture()
        }
    }
}

#if os(macOS)
/// The gate grid's mouse surface on the mac: left AND right buttons (SwiftUI
/// gestures see no right drag) with their modifiers, into the controller.
/// The cursor during a drag is set here; the hover cursor by SwiftUI's
/// hover (the editor sits under the root's scaleEffect — see the audio
/// editor's cursor note), and by a local flags monitor while the pointer is
/// over the grid (Control / Shift... pressed without a move). Points are
/// mapped to grid design points through the view's bounds, whatever scale
/// AppKit reports.
private final class DrumsGateCursorBox {
    let id = UUID()
    var globalRect: CGRect = .zero
    var layer = 0
}

struct DrumsGateMouseSurface: View {
    @Bindable var drums: DrumsStore
    /// The selected pad's slices (the Simple panel's slot).
    let selectedPadWaveCount: Int
    @State private var controller = DrumsGateGestureController()
    @Environment(\.oxoTooltipCenter) private var center
    @Environment(\.oxoWheelLayer) private var layer
    @State private var cursorBox = DrumsGateCursorBox()

    private typealias L = DrumsL.Sequencer

    var body: some View {
        let _ = {
            controller.drums = drums
            cursorBox.layer = layer
        }()
        if let center {
            DrumsGateMouseView(drums: drums, selectedPadWaveCount: selectedPadWaveCount, controller: controller)
                .onGeometryChange(for: CGRect.self) { $0.frame(in: .global) } action: { rect in
                    cursorBox.globalRect = rect
                    registerCursorZone(in: center)
                }
                .onAppear {
                    if cursorBox.globalRect != .zero { registerCursorZone(in: center) }
                }
                .onDisappear {
                    center.removeCursorZone(owner: cursorBox.id)
                    controller.hoverPoint = nil
                }
        } else {
            DrumsGateMouseView(drums: drums, selectedPadWaveCount: selectedPadWaveCount, controller: controller)
                .onContinuousHover(coordinateSpace: .local) { phase in
                    guard !controller.isActive else { return }
                    switch phase {
                    case .active(let point):
                        controller.drums = drums
                        controller.hoverPoint = point
                        Self.cursor(controller.hoverCursor(at: point, modifiers: .current)).set()
                    case .ended:
                        controller.hoverPoint = nil
                        NSCursor.arrow.set()
                    }
                }
        }
    }

    private func registerCursorZone(in center: OxoTooltipCenter) {
        let controller = self.controller
        let drums = self.drums
        center.updateCursorZone(owner: cursorBox.id, globalRect: cursorBox.globalRect, layer: cursorBox.layer,
                                onMove: { point in
                                    guard !controller.isActive else { return nil }
                                    controller.drums = drums
                                    controller.hoverPoint = point
                                    return Self.cursor(controller.hoverCursor(at: point, modifiers: .current))
                                },
                                onExit: {
                                    controller.hoverPoint = nil
                                })
    }

    static func cursor(_ cursor: DrumsGateGestureController.Cursor) -> NSCursor {
        switch cursor {
        case .arrow: return .arrow
        case .pencil: return pencilCursor
        case .eraser: return eraserCursor
        case .select: return .crosshair
        case .move: return .openHand
        case .moveDrag: return .closedHand
        case .copy: return .dragCopy
        case .velocity: return .resizeUpDown
        case .resize(.start): return resizeStartCursor
        case .resize(.end): return resizeEndCursor
        }
    }

    static let pencilCursor: NSCursor = {
        let size = CGSize(width: 20, height: 20)
        let image = NSImage(size: size, flipped: false) { rect in
            guard let symbol = NSImage(systemSymbolName: "pencil", accessibilityDescription: nil)?
                .withSymbolConfiguration(.init(pointSize: 15, weight: .bold)) else { return false }
            let inset = rect.insetBy(dx: 1.5, dy: 1.5)
            let outline = symbol.tinted(.black)
            for dx in [-1.0, 1.0] {
                for dy in [-1.0, 1.0] {
                    outline.draw(in: inset.offsetBy(dx: dx, dy: dy), from: .zero, operation: .sourceOver, fraction: 0.85)
                }
            }
            symbol.tinted(.white).draw(in: inset, from: .zero, operation: .sourceOver, fraction: 1)
            return true
        }
        return NSCursor(image: image, hotSpot: NSPoint(x: 3, y: 17))
    }()

    static let resizeStartCursor = bracketCursor(end: false)
    static let resizeEndCursor = bracketCursor(end: true)

    /// NOTE LENGTH (Live's): "[" over a note's start, "]" over its end,
    /// black with a white outline, hot spot on the bracket's bar (= the
    /// edge it moves).
    private static func bracketCursor(end: Bool) -> NSCursor {
        let size = CGSize(width: 12, height: 18)
        let bar: CGFloat = end ? 8 : 4
        let tip: CGFloat = end ? 4 : 8
        let image = NSImage(size: size, flipped: true) { _ in
            let path = NSBezierPath()
            path.move(to: NSPoint(x: tip, y: 3))
            path.line(to: NSPoint(x: bar, y: 3))
            path.line(to: NSPoint(x: bar, y: 15))
            path.line(to: NSPoint(x: tip, y: 15))
            path.lineCapStyle = .square
            path.lineJoinStyle = .miter
            NSColor.white.setStroke()
            path.lineWidth = 4
            path.stroke()
            NSColor.black.setStroke()
            path.lineWidth = 2
            path.stroke()
            return true
        }
        return NSCursor(image: image, hotSpot: NSPoint(x: bar, y: 9))
    }

    /// AppKit has no eraser cursor: the SF Symbol, white with a dark
    /// outline (the audio editor's zoom cursor recipe), hot spot at the tip.
    static let eraserCursor: NSCursor = {
        let size = CGSize(width: 20, height: 20)
        let image = NSImage(size: size, flipped: false) { rect in
            guard let symbol = NSImage(systemSymbolName: "eraser.fill", accessibilityDescription: nil)?
                .withSymbolConfiguration(.init(pointSize: 14, weight: .bold)) else { return false }
            let inset = rect.insetBy(dx: 1.5, dy: 1.5)
            let outline = symbol.tinted(.black)
            for dx in [-1.0, 1.0] {
                for dy in [-1.0, 1.0] {
                    outline.draw(in: inset.offsetBy(dx: dx, dy: dy), from: .zero, operation: .sourceOver, fraction: 0.85)
                }
            }
            symbol.tinted(.white).draw(in: inset, from: .zero, operation: .sourceOver, fraction: 1)
            return true
        }
        return NSCursor(image: image, hotSpot: NSPoint(x: 4, y: 16))
    }()
}

extension DrumsGateGestureController.Modifiers {
    init(_ flags: NSEvent.ModifierFlags) {
        self.init(shift: flags.contains(.shift), option: flags.contains(.option), command: flags.contains(.command),
                  control: flags.contains(.control))
    }

    static var current: Self { Self(NSEvent.modifierFlags) }
}

private struct DrumsGateMouseView: NSViewRepresentable {
    let drums: DrumsStore
    let selectedPadWaveCount: Int
    let controller: DrumsGateGestureController

    func makeNSView(context: Context) -> Host {
        let view = Host(frame: .zero)
        view.controller = controller
        controller.drums = drums
        controller.selectedPadWaveCount = selectedPadWaveCount
        return view
    }

    func updateNSView(_ view: Host, context: Context) {
        view.controller = controller
        controller.drums = drums
        controller.selectedPadWaveCount = selectedPadWaveCount
    }

    static func dismantleNSView(_ view: Host, coordinator: ()) {
        view.controller?.up()
    }

    final class Host: NSView {
        var controller: DrumsGateGestureController?
        private var button: DrumsGateGestureController.Button?

        private typealias L = DrumsL.Sequencer

        override var isFlipped: Bool { true }
        override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

        private func point(_ event: NSEvent) -> CGPoint {
            let local = convert(event.locationInWindow, from: nil)
            let sx = bounds.width > 0 ? L.grid.w / bounds.width : 1
            let sy = bounds.height > 0 ? L.grid.h / bounds.height : 1
            return CGPoint(x: local.x * sx, y: local.y * sy)
        }

        private func press(_ button: DrumsGateGestureController.Button, _ event: NSEvent) {
            guard let controller else { return }
            self.button = button
            let modifiers = DrumsGateGestureController.Modifiers(event.modifierFlags)
            controller.down(button, at: point(event), modifiers: modifiers, clickCount: event.clickCount)
            DrumsGateMouseSurface.cursor(controller.dragCursor(modifiers: modifiers)).set()
        }

        private func move(_ button: DrumsGateGestureController.Button, _ event: NSEvent) {
            guard let controller, self.button == button else { return }
            let modifiers = DrumsGateGestureController.Modifiers(event.modifierFlags)
            controller.drag(to: point(event), modifiers: modifiers)
            DrumsGateMouseSurface.cursor(controller.dragCursor(modifiers: modifiers)).set()
        }

        private func release(_ button: DrumsGateGestureController.Button, _ event: NSEvent) {
            guard let controller, self.button == button else { return }
            self.button = nil
            controller.up()
            let modifiers = DrumsGateGestureController.Modifiers(event.modifierFlags)
            let p = point(event)
            controller.hoverPoint = bounds.contains(convert(event.locationInWindow, from: nil)) ? p : nil
            DrumsGateMouseSurface.cursor(controller.hoverCursor(at: p, modifiers: modifiers)).set()
        }

        // Control-click is NOT a right-click here: Control-click = a plain click.
        override func mouseDown(with event: NSEvent) { press(.primary, event) }
        override func mouseDragged(with event: NSEvent) { move(button ?? .primary, event) }
        override func mouseUp(with event: NSEvent) { release(button ?? .primary, event) }
        override func rightMouseDown(with event: NSEvent) { press(.secondary, event) }
        override func rightMouseDragged(with event: NSEvent) { move(.secondary, event) }
        override func rightMouseUp(with event: NSEvent) { release(.secondary, event) }

        /// A mouse wheel reports LINES: one = this many points (the Windows
        /// editor's detent).
        private static let pointsPerWheelLine: CGFloat = 40

        override func scrollWheel(with event: NSEvent) {
            let scale = event.hasPreciseScrollingDeltas ? 1 : Self.pointsPerWheelLine
            guard let controller, button == nil,
                  controller.wheel(at: point(event), deltaX: event.scrollingDeltaX * scale,
                                   deltaY: event.oxoDeviceDeltaY * scale, modifiers: .init(event.modifierFlags))
            else { return super.scrollWheel(with: event) }
        }

        // AppKit reports a pinch per increment: accumulated since it began.
        private var magnifyScale: CGFloat = 1

        override func magnify(with event: NSEvent) {
            guard let controller, button == nil else { return }
            switch event.phase {
            case .began:
                magnifyScale = 1
                fallthrough
            case .changed:
                magnifyScale *= 1 + event.magnification
                controller.magnify(scale: magnifyScale, at: point(event))
            case .ended, .cancelled:
                controller.magnify(scale: nil, at: point(event))
            default:
                break
            }
        }

        // A modifier pressed / released re-reads the cursor at once: Option
        // mid-drag flips move <-> copy, Control over a note edge shows the
        // resize. A LOCAL MONITOR (this view is rarely first responder),
        // live while the view is in a window.
        private var flagsMonitor: Any?

        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            if let flagsMonitor { NSEvent.removeMonitor(flagsMonitor) }
            flagsMonitor = nil
            guard window != nil else { return }
            flagsMonitor = NSEvent.addLocalMonitorForEvents(matching: .flagsChanged) { [weak self] event in
                self?.modifiersChanged(event.modifierFlags)
                return event
            }
        }

        private func modifiersChanged(_ flags: NSEvent.ModifierFlags) {
            guard let controller else { return }
            let modifiers = DrumsGateGestureController.Modifiers(flags)
            if controller.isActive {
                DrumsGateMouseSurface.cursor(controller.dragCursor(modifiers: modifiers)).set()
            } else if NSApp.isActive, window?.isVisible == true, window?.attachedSheet == nil,
                      let point = controller.hoverPoint {
                DrumsGateMouseSurface.cursor(controller.hoverCursor(at: point, modifiers: modifiers)).set()
            }
        }
    }
}
#endif

#if os(iOS)
// MARK: - iPad touch entry points (`DrumsPadGateSurface`)

/// The iPad's TOOLS (the toolbar) stand in for the mac's buttons and
/// modifiers; every entry starts a gesture the usual `drag` / `up` carry on.
extension DrumsGateGestureController {
    func touchNote(at point: CGPoint) -> DrumsGateNote? {
        guard let drums else { return nil }
        return note(at: point, in: drums)
    }

    func touchCell(at point: CGPoint) -> DrumsGateCell? {
        guard let drums else { return nil }
        return cell(at: point, in: drums)
    }

    func touchIsSelected(_ note: DrumsGateNote) -> Bool {
        drums?.selectedGateCells.contains(note.cell) ?? false
    }

    /// DRAW on an empty cell: a 1-step note (the selection cleared), the
    /// drag adds notes along the row (the pencil).
    func touchBeginPencil(at point: CGPoint) {
        guard let drums, let cell = cell(at: point, in: drums) else { return }
        endGesture()
        drums.clearGateSelection()
        beginGroup()
        drums.writeCell(pad: cell.pad, lane: .gate, step: cell.step, value: 1)
        flush()
        mode = .pencil(pad: cell.pad, lastStep: cell.step)
    }

    /// DRAW, a tap on a note: it goes (wherever the tap lands in it).
    func touchRemoveNote(at point: CGPoint) {
        guard let drums, let note = note(at: point, in: drums) else { return }
        endGesture()
        beginGroup()
        drums.writeCell(pad: note.pad, lane: .gate, step: note.step, value: 0)
        drums.setGateSelection(drums.selectedGateCells.subtracting([note.cell]))
        flush()
    }

    /// Touch EDGE zones (screen points): at most a third of the note, none
    /// on a note narrower than `touchEdgeMinWidth` (it only moves).
    static let touchEdgeZone: CGFloat = 14
    static let touchEdgeMinWidth: CGFloat = 30

    /// DRAW: the edge of the note under `point` a drag resizes (the VST's
    /// edge zones, finger-sized: `pointsPerUnit` = screen points per grid
    /// point); nil = the middle, a narrow note or an edge with no room.
    func touchEdge(at point: CGPoint, pointsPerUnit: CGFloat) -> Edge? {
        guard let drums, pointsPerUnit > 0, let note = note(at: point, in: drums) else { return nil }
        let viewport = drums.viewport
        let x0 = viewport.x(forStep: CGFloat(note.step), width: L.gridWidth)
        let x1 = viewport.x(forStep: CGFloat(min(note.end, DrumsStore.stepCount)), width: L.gridWidth)
        let screenWidth = (x1 - x0) * pointsPerUnit
        guard screenWidth >= Self.touchEdgeMinWidth else { return nil }
        let zone = min(Self.touchEdgeZone, screenWidth / 3) / pointsPerUnit
        let edge: Edge
        if point.x <= x0 + zone { edge = .start } else if point.x >= x1 - zone { edge = .end } else { return nil }
        let selection = drums.selectedGateCells
        let targets = selection.contains(note.cell)
            ? selection.compactMap { drums.gate(pad: $0.pad, step: $0.step) ? drums.note(pad: $0.pad, step: $0.step) : nil }
            : [note]
        let range = Self.resizeRange(targets, edge: edge, in: drums.pattern)
        return range.lowerBound < 0 || range.upperBound > 0 ? edge : nil
    }

    /// DRAW, a drag from a note's middle: MOVE it (a selected note = the
    /// selection; a lone note stays unselected).
    func touchBeginNoteMove(at point: CGPoint) {
        guard let drums, let cell = cell(at: point, in: drums), let note = drums.note(pad: cell.pad, step: cell.step) else { return }
        if drums.selectedGateCells.contains(note.cell) {
            touchBeginMove(at: point)
            return
        }
        endGesture()
        drums.clearGateSelection()
        beginGroup()
        mode = .move(origin: drums.pattern, sources: [note.cell], anchor: (row(atY: point.y), cell.step),
                     applied: nil, select: false)
    }

    /// HOLD on an empty cell: a 1-step note there (then `touchBeginResize`
    /// stretches it, same undo step).
    func touchCreateNote(at point: CGPoint) {
        guard let drums, let cell = cell(at: point, in: drums) else { return }
        endGesture()
        drums.clearGateSelection()
        beginGroup()
        drums.writeCell(pad: cell.pad, lane: .gate, step: cell.step, value: 1)
        flush()
    }

    /// HOLD then move: the `edge` of the note under `point` (every selected
    /// note when it is selected) follows the finger's travel from `fingerX`.
    func touchBeginResize(at point: CGPoint, edge: Edge, fingerX: CGFloat) {
        guard let drums, let note = note(at: point, in: drums) else { return }
        let selection = drums.selectedGateCells
        let selected = selection.contains(note.cell)
        if !selected { drums.clearGateSelection() }
        let targets = selected
            ? selection.compactMap { drums.gate(pad: $0.pad, step: $0.step) ? drums.note(pad: $0.pad, step: $0.step) : nil }
            : [note]
        let edgeStep = edge == .end ? min(note.end, DrumsStore.stepCount) : note.step
        resizeOffsetX = drums.viewport.x(forStep: CGFloat(edgeStep), width: L.gridWidth) - fingerX
        beginGroup()
        mode = .resize(origin: drums.pattern, targets: targets, anchor: note, edge: edge, applied: nil, select: selected)
    }

    /// SELECT, a press off the selection: the rectangle (a tap = toggle the
    /// note / clear off a note); `doubleTap` = the pressed row's notes join
    /// the selection.
    func touchBeginMarquee(at point: CGPoint, doubleTap: Bool = false) {
        down(.primary, at: point, modifiers: Modifiers(shift: true), clickCount: doubleTap ? 2 : 1)
    }

    /// SELECT, a press on a selected note: the drag MOVES the selection.
    func touchBeginMove(at point: CGPoint) {
        guard let drums, let cell = cell(at: point, in: drums) else { return }
        endGesture()
        let sources = drums.selectedGateCells.filter { drums.gate(pad: $0.pad, step: $0.step) }
        guard !sources.isEmpty else { return }
        beginGroup()
        mode = .move(origin: drums.pattern, sources: Array(sources), anchor: (row(atY: point.y), cell.step),
                     applied: nil, select: true)
    }

    /// DELETE: a selected note = the selection, another note = that note
    /// (the selection cleared); the drag erases on any row.
    func touchBeginDelete(at point: CGPoint) {
        down(.secondary, at: point, modifiers: Modifiers())
    }

    /// Last A / P / L armed: the press sets the last step (nothing else).
    func touchLastStep(at point: CGPoint) {
        down(.primary, at: point, modifiers: Modifiers())
        up()
    }
}
#endif
