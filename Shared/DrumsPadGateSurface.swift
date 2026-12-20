//
//  DrumsPadGateSurface.swift
//  Oxo Drums — iPAD ONLY: the gate grid's touch surface. The TOOL
//  (`DrumsStore.gateTool`, the toolbar) picks what a finger does; the edits
//  are the mac's (`DrumsGateGestureController`, its iPad entry points).
//
//  - DRAW (the VST's pencil): tap = add a note (empty cell) / remove the
//    note; drag from an empty cell = paint notes along the row; drag from a
//    note's EDGE = resize that edge (zones of `touchEdgeZone` points, none
//    on a note under `touchEdgeMinWidth`: pinch-zoom first), from its
//    middle = MOVE it; a selected note = the whole selection. HOLD
//    (`holdSeconds`, still) on an empty cell = a new note, the next move
//    stretches it (right = its end, left = its start).
//  - SELECT: drag from a selected note = MOVE the selection; drag elsewhere
//    = rectangle (toggles); tap = toggle the note / clear off a note;
//    double-tap = every note of the row joins the selection.
//  - DELETE: tap = the note (a selected one = the selection); drag = erase
//    on any row.
//  - Two fingers (any tool) = the VIEW: pinch = zoom around the fingers,
//    pan = scroll. A second finger cancels a press that wrote nothing yet:
//    nothing is written before the press is a tap, a drag or a hold.
//  - Last A / P / L armed: the press sets the last step.
//  Every gesture is ONE undo step (the controller's group).
//

#if os(iOS)
import SwiftUI
import UIKit

struct DrumsPadGateSurface: UIViewRepresentable {
    let drums: DrumsStore

    func makeUIView(context: Context) -> TouchView {
        let view = TouchView()
        view.drums = drums
        return view
    }

    func updateUIView(_ view: TouchView, context: Context) {
        view.drums = drums
    }

    final class TouchView: UIView, UIGestureRecognizerDelegate {
        var drums: DrumsStore? {
            didSet { controller.drums = drums }
        }

        private typealias L = DrumsL.Sequencer
        private let controller = DrumsGateGestureController()

        private enum Phase {
            case idle
            /// Down, nothing written: a tap, a drag or a hold decides.
            case pending
            /// DRAW hold recognised: the next horizontal move picks the edge.
            case holdArmed
            /// A controller gesture runs (`drag` / `up`).
            case active
            /// Ignored until the finger lifts (a last-step press, a second
            /// finger came).
            case ignored
        }

        private var phase = Phase.idle
        private var touch: UITouch?
        private var start = CGPoint.zero
        private var holdTimer: Timer?
        private var lastTap: (time: TimeInterval, point: CGPoint)?
        private var lastPan: CGPoint?

        /// Travel (design points) that makes a press a drag.
        private static let dragThreshold: CGFloat = 4
        private static let holdSeconds: TimeInterval = 0.4
        private static let doubleTapSeconds: TimeInterval = 0.3

        override init(frame: CGRect) {
            super.init(frame: frame)
            isMultipleTouchEnabled = true
            backgroundColor = .clear
            let pinch = UIPinchGestureRecognizer(target: self, action: #selector(onPinch(_:)))
            let pan = UIPanGestureRecognizer(target: self, action: #selector(onPan(_:)))
            pan.minimumNumberOfTouches = 2
            pan.maximumNumberOfTouches = 2
            for recognizer in [pinch, pan] as [UIGestureRecognizer] {
                recognizer.delegate = self
                addGestureRecognizer(recognizer)
            }
        }

        required init?(coder: NSCoder) { nil }

        func gestureRecognizer(_ gestureRecognizer: UIGestureRecognizer,
                               shouldRecognizeSimultaneouslyWith other: UIGestureRecognizer) -> Bool { true }

        private var tool: DrumsGateTool { drums?.gateTool ?? .draw }

        // MARK: One finger

        override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
            guard touch == nil, let first = touches.first, (event?.allTouches?.count ?? 1) == 1 else {
                // A second finger: the view gestures take over.
                cancelPress()
                return
            }
            touch = first
            start = first.location(in: self)
            guard let drums, controller.touchCell(at: start) != nil else {
                phase = .ignored
                return
            }
            if drums.lastStepMode != .off {
                controller.touchLastStep(at: start)
                phase = .ignored
                return
            }
            phase = .pending
            if tool == .draw, controller.touchNote(at: start) == nil {
                holdTimer = Timer.scheduledTimer(withTimeInterval: Self.holdSeconds, repeats: false) { [weak self] _ in
                    self?.holdRecognised()
                }
            }
        }

        override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
            guard let touch, touches.contains(touch) else { return }
            let point = touch.location(in: self)
            switch phase {
            case .pending:
                guard travelled(point) else { return }
                holdTimer?.invalidate()
                beginDrag()
                controller.drag(to: point, modifiers: .init())
                phase = .active
            case .holdArmed:
                let dx = point.x - start.x
                guard abs(dx) >= Self.dragThreshold else { return }
                controller.touchBeginResize(at: start, edge: dx > 0 ? .end : .start, fingerX: start.x)
                controller.drag(to: point, modifiers: .init())
                phase = .active
            case .active:
                controller.drag(to: point, modifiers: .init())
            case .idle, .ignored:
                break
            }
        }

        override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
            guard let touch, touches.contains(touch) else { return }
            if case .pending = phase { tap() }
            finish()
        }

        override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
            guard let touch, touches.contains(touch) else { return }
            finish()
        }

        private func travelled(_ point: CGPoint) -> Bool {
            max(abs(point.x - start.x), abs(point.y - start.y)) >= Self.dragThreshold
        }

        /// The press became a drag: the tool's gesture from the press point.
        private func beginDrag() {
            switch tool {
            case .draw:
                if controller.touchNote(at: start) == nil {
                    controller.touchBeginPencil(at: start)
                } else if let edge = controller.touchEdge(at: start, pointsPerUnit: pointsPerUnit) {
                    controller.touchBeginResize(at: start, edge: edge, fingerX: start.x)
                } else {
                    controller.touchBeginNoteMove(at: start)
                }
            case .select:
                if let note = controller.touchNote(at: start), controller.touchIsSelected(note) {
                    controller.touchBeginMove(at: start)
                } else {
                    controller.touchBeginMarquee(at: start)
                }
            case .delete:
                controller.touchBeginDelete(at: start)
            }
        }

        /// The press lifted without travelling.
        private func tap() {
            holdTimer?.invalidate()
            switch tool {
            case .draw:
                if controller.touchNote(at: start) != nil {
                    controller.touchRemoveNote(at: start)
                } else {
                    controller.touchBeginPencil(at: start)
                }
            case .select:
                let now = ProcessInfo.processInfo.systemUptime
                let rowH = drums.map { L.rowHeight(for: $0) } ?? L.rowHeight
                let double = lastTap.map {
                    now - $0.time < Self.doubleTapSeconds && abs($0.point.y - start.y) < rowH / 2
                } ?? false
                controller.touchBeginMarquee(at: start, doubleTap: double)
                lastTap = double ? nil : (now, start)
            case .delete:
                controller.touchBeginDelete(at: start)
            }
            controller.up()
        }

        /// Screen points per grid point (the zones' scale).
        private var pointsPerUnit: CGFloat {
            convert(CGRect(x: 0, y: 0, width: 100, height: 100), to: nil).width / 100
        }

        /// DRAW: the finger held still on an empty cell: a note appears,
        /// the next horizontal move picks the edge it stretches.
        private func holdRecognised() {
            guard case .pending = phase, tool == .draw, controller.touchNote(at: start) == nil else { return }
            controller.touchCreateNote(at: start)
            UIImpactFeedbackGenerator(style: .medium).impactOccurred()
            phase = .holdArmed
        }

        private func finish() {
            holdTimer?.invalidate()
            holdTimer = nil
            switch phase {
            case .active, .holdArmed: controller.up()
            case .idle, .pending, .ignored: break
            }
            phase = .idle
            touch = nil
        }

        /// A second finger: a press that wrote nothing is dropped, a running
        /// gesture ends where it is.
        private func cancelPress() {
            holdTimer?.invalidate()
            holdTimer = nil
            switch phase {
            case .active, .holdArmed: controller.up()
            case .idle, .pending, .ignored: break
            }
            if touch != nil { phase = .ignored }
        }

        // MARK: Two fingers (the view)

        @objc private func onPinch(_ recognizer: UIPinchGestureRecognizer) {
            guard let drums else { return }
            switch recognizer.state {
            case .began, .changed:
                cancelPress()
                drums.rulerMagnify(scale: recognizer.scale, x: recognizer.location(in: self).x, width: L.gridWidth)
            case .ended, .cancelled, .failed:
                drums.rulerMagnifyEnded()
            default:
                break
            }
        }

        @objc private func onPan(_ recognizer: UIPanGestureRecognizer) {
            guard let drums else { return }
            let point = recognizer.location(in: self)
            switch recognizer.state {
            case .began:
                cancelPress()
                lastPan = point
            case .changed:
                // The touches' centroid jumps when one finger lifts: only
                // while both are down.
                if recognizer.numberOfTouches == 2, let last = lastPan {
                    drums.rulerWheel(deltaX: point.x - last.x, deltaY: 0, x: point.x, width: L.gridWidth)
                }
                lastPan = point
            default:
                lastPan = nil
            }
        }
    }
}
#endif
