//
//  OxoTooltip.swift
//  App-drawn tooltips (Windows twin: `winui::TooltipView`).
//
//  One HOST per canvas (`.oxoTooltipHost()`: the center in the environment,
//  the bubble drawn over everything, hit-testing off) and any number of
//  sources: `.oxoTooltip(text)` always, `.oxoTruncationTooltip(text, ...)`
//  only while the Text it decorates is cut (`lineLimit(1)` + truncation —
//  the full width is measured once, when the pointer enters).
//
//  Timing (the browsers' "tooltip mode"): the first tip waits 0.5 s; while
//  WARM — a tip on screen, or one closed less than 5 s ago — the next shows
//  at once. A click, a scroll or a key hides the tip, and its source stays
//  quiet until the pointer leaves it.
//
//  Every source says whether it is OPTIONAL (a help hint the user may turn
//  off) or not (it shows something the UI cannot: a cut name).
//  `OxoTooltipCenter.showsOptionalTips` is the switch, driven by Settings >
//  "Show help tooltips" (`oxoTooltipHost(showsOptionalTips:)`); the iPad
//  never shows them (no setting there yet). The help texts live in
//  OxoHelpTips.swift.
//

import SwiftUI
#if canImport(UIKit)
import UIKit
#else
import AppKit
#endif

@MainActor @Observable
final class OxoTooltipCenter {
    struct Tip: Equatable {
        let owner: UUID
        let text: String
        /// The pointer when the tip was asked for, in the host's space.
        let location: CGPoint
        let optional: Bool
    }

    static let initialDelay: Duration = .milliseconds(500)
    static let warmWindow: TimeInterval = 5
    static let coordinateSpace = "OxoTooltipSpace"

    private(set) var tip: Tip?
    /// Off = the OPTIONAL tips never show (Settings > "Show help tooltips").
    var showsOptionalTips = true {
        didSet { if !showsOptionalTips, tip?.optional == true { dismiss() } }
    }
    @ObservationIgnored private var pending: Task<Void, Never>?
    @ObservationIgnored private var pendingOwner: UUID?
    @ObservationIgnored private var warmUntil = Date.distantPast
    @ObservationIgnored private var silenced: UUID?
#if !canImport(UIKit)
    @ObservationIgnored private var eventMonitor: Any?
#endif

    func hoverBegan(_ next: Tip) {
        guard silenced != next.owner, showsOptionalTips || !next.optional else { return }
        cancelPending()
        if tip != nil || Date() < warmUntil {
            show(next)
            return
        }
        pendingOwner = next.owner
        pending = Task { [weak self] in
            try? await Task.sleep(for: Self.initialDelay)
            guard !Task.isCancelled else { return }
            self?.show(next)
        }
    }

    func hoverEnded(owner: UUID) {
        if silenced == owner { silenced = nil }
        if pendingOwner == owner { cancelPending() }
        if tip?.owner == owner { hide() }
    }

    /// A click / scroll / key: the tip goes, its source stays quiet until
    /// the pointer leaves it.
    func dismiss() {
        silenced = tip?.owner ?? pendingOwner
        cancelPending()
        if tip != nil { hide() }
    }

    private func show(_ next: Tip) {
        pending = nil
        pendingOwner = nil
        tip = next
#if !canImport(UIKit)
        if eventMonitor == nil {
            eventMonitor = NSEvent.addLocalMonitorForEvents(
                matching: [.leftMouseDown, .rightMouseDown, .otherMouseDown, .scrollWheel, .keyDown]) { [weak self] event in
                    MainActor.assumeIsolated { self?.dismiss() }
                    return event
                }
        }
#endif
    }

    private func hide() {
        tip = nil
        warmUntil = Date().addingTimeInterval(Self.warmWindow)
#if !canImport(UIKit)
        if let monitor = eventMonitor {
            NSEvent.removeMonitor(monitor)
            eventMonitor = nil
        }
#endif
    }

    private func cancelPending() {
        pending?.cancel()
        pending = nil
        pendingOwner = nil
    }

#if !canImport(UIKit)
    struct Zone {
        let owner: UUID
        var globalRect: CGRect
        var localWidth: CGFloat
        var clipCanvasRect: CGRect?
        var text: String
        var font: (size: CGFloat, weight: Font.Weight)?
        var optional: Bool
        var layer: Int
        var order: Int
    }

    /// The host's AppKit stand-in (`OxoTooltipAnchor`) and its SwiftUI frames:
    /// a window point -> canvas coordinates or SwiftUI `.global` coordinates
    /// (the canvas may be scaled and offset inside a host window).
    struct CursorZone {
        let owner: UUID
        var globalRect: CGRect
        var layer: Int
        var order: Int
        var onMove: (CGPoint) -> NSCursor?
        var onExit: () -> Void
    }

    @ObservationIgnored weak var anchor: NSView?
    @ObservationIgnored var hostSize: CGSize = .zero
    @ObservationIgnored var hostGlobalFrame: CGRect = .zero
    @ObservationIgnored var modalCovered = false {
        didSet {
            if modalCovered {
                clearHovered()
                clearCursorHover()
            }
        }
    }
    @ObservationIgnored var dropdownOpen = false {
        didSet {
            if dropdownOpen {
                clearHovered()
                clearCursorHover()
            }
        }
    }
    @ObservationIgnored var occludedCanvasRect: CGRect?
    @ObservationIgnored private var zones: [UUID: Zone] = [:]
    @ObservationIgnored private var cursorZones: [UUID: CursorZone] = [:]
    @ObservationIgnored private var nextZoneOrder = 0
    @ObservationIgnored private var hoveredOwner: UUID?
    @ObservationIgnored private var externalOwner: UUID?
    @ObservationIgnored private var activeCursorOwner: UUID?
    @ObservationIgnored private var pointerObservers: [UUID: ((windowPoint: CGPoint, canvasPoint: CGPoint)?) -> Void] = [:]
    @ObservationIgnored private(set) var pointerInside = false
    @ObservationIgnored private var lastPointerTimestamp: TimeInterval = -1

    func setPointerObserver(id: UUID, _ handler: @escaping ((windowPoint: CGPoint, canvasPoint: CGPoint)?) -> Void) {
        pointerObservers[id] = handler
    }

    func removePointerObserver(id: UUID) {
        pointerObservers.removeValue(forKey: id)
    }

    func updateCursorZone(owner: UUID, globalRect: CGRect, layer: Int,
                          onMove: @escaping (CGPoint) -> NSCursor?, onExit: @escaping () -> Void) {
        let order = cursorZones[owner]?.order ?? { nextZoneOrder += 1; return nextZoneOrder }()
        cursorZones[owner] = CursorZone(owner: owner, globalRect: globalRect, layer: layer,
                                        order: order, onMove: onMove, onExit: onExit)
    }

    func removeCursorZone(owner: UUID) {
        cursorZones.removeValue(forKey: owner)
        if activeCursorOwner == owner {
            activeCursorOwner = nil
            NSCursor.arrow.set()
        }
    }

    var canvasScale: CGFloat {
        guard hostSize.width > 0, hostGlobalFrame.width > 0 else { return 1 }
        return hostGlobalFrame.width / hostSize.width
    }

    func hostPoint(fromWindow point: CGPoint) -> CGPoint? {
        guard let anchor, anchor.window != nil, anchor.bounds.width > 0, anchor.bounds.height > 0 else { return nil }
        let local = anchor.convert(point, from: nil) // flipped: y grows downwards like SwiftUI
        return CGPoint(x: local.x * hostSize.width / anchor.bounds.width,
                       y: local.y * hostSize.height / anchor.bounds.height)
    }

    func globalPoint(fromWindow point: CGPoint) -> CGPoint? {
        guard let anchor, anchor.window != nil,
              anchor.bounds.width > 0, anchor.bounds.height > 0,
              hostGlobalFrame.width > 0, hostGlobalFrame.height > 0 else { return nil }
        let local = anchor.convert(point, from: nil)
        return CGPoint(x: hostGlobalFrame.minX + local.x * hostGlobalFrame.width / anchor.bounds.width,
                       y: hostGlobalFrame.minY + local.y * hostGlobalFrame.height / anchor.bounds.height)
    }

    func updateZone(owner: UUID, globalRect: CGRect, localWidth: CGFloat,
                    clipCanvasRect: CGRect?, text: String,
                    font: (size: CGFloat, weight: Font.Weight)?,
                    optional: Bool, layer: Int) {
        let order = zones[owner]?.order ?? { nextZoneOrder += 1; return nextZoneOrder }()
        zones[owner] = Zone(owner: owner, globalRect: globalRect, localWidth: localWidth,
                            clipCanvasRect: clipCanvasRect, text: text, font: font,
                            optional: optional, layer: layer, order: order)
    }

    func updateZoneText(owner: UUID, text: String) {
        zones[owner]?.text = text
    }

    func removeZone(owner: UUID) {
        zones.removeValue(forKey: owner)
        if hoveredOwner == owner {
            hoveredOwner = nil
            hoverEnded(owner: owner)
        }
    }

    func pointerMoved(windowPoint: CGPoint, timestamp: TimeInterval = -1) {
        if timestamp >= 0, timestamp == lastPointerTimestamp { return }
        if timestamp >= 0 { lastPointerTimestamp = timestamp }
        guard let globalPt = globalPoint(fromWindow: windowPoint),
              let canvasPt = hostPoint(fromWindow: windowPoint) else {
            pointerExited()
            return
        }
        pointerInside = true
        for observer in pointerObservers.values {
            observer((windowPoint: windowPoint, canvasPoint: canvasPt))
        }
        updateCursorHover(globalPt: globalPt, canvasPt: canvasPt)
        if externalOwner != nil { return }
        var best: Zone?
        for zone in zones.values {
            guard zone.globalRect.width > 0, zone.globalRect.height > 0,
                  zone.globalRect.contains(globalPt) else { continue }
            if (modalCovered || dropdownOpen) && zone.layer == 0 { continue }
            if zone.layer == 0, let occluded = occludedCanvasRect, occluded.contains(canvasPt) { continue }
            if let clip = zone.clipCanvasRect, !clip.contains(canvasPt) { continue }
            if let cur = best {
                if zone.layer > cur.layer
                    || (zone.layer == cur.layer && (zone.globalRect.width * zone.globalRect.height < cur.globalRect.width * cur.globalRect.height
                        || (zone.globalRect.width * zone.globalRect.height == cur.globalRect.width * cur.globalRect.height && zone.order > cur.order))) {
                    best = zone
                }
            } else {
                best = zone
            }
        }
        if best?.owner == hoveredOwner { return }
        if let old = hoveredOwner {
            hoveredOwner = nil
            hoverEnded(owner: old)
        }
        guard let zone = best, !zone.text.isEmpty else { return }
        if let font = zone.font {
            guard OxoTextMetrics.width(of: zone.text, size: font.size, weight: font.weight) > zone.localWidth + 1 else { return }
        }
        hoveredOwner = zone.owner
        hoverBegan(.init(owner: zone.owner, text: zone.text, location: canvasPt, optional: zone.optional))
    }

    func pointerExited() {
        guard pointerInside || hoveredOwner != nil || externalOwner != nil || activeCursorOwner != nil else { return }
        pointerInside = false
        lastPointerTimestamp = -1
        clearCursorHover()
        for observer in pointerObservers.values {
            observer(nil)
        }
        clearHovered()
    }

    func clearCursorHover() {
        guard let old = activeCursorOwner else { return }
        activeCursorOwner = nil
        cursorZones[old]?.onExit()
        NSCursor.arrow.set()
    }

    private func updateCursorHover(globalPt: CGPoint, canvasPt: CGPoint) {
        guard NSApp.isActive, let window = anchor?.window, window.isVisible, window.attachedSheet == nil else {
            clearCursorHover()
            return
        }
        var best: CursorZone?
        for zone in cursorZones.values {
            guard zone.globalRect.width > 0, zone.globalRect.height > 0,
                  zone.globalRect.contains(globalPt) else { continue }
            if (modalCovered || dropdownOpen) && zone.layer == 0 { continue }
            if zone.layer == 0, let occluded = occludedCanvasRect, occluded.contains(canvasPt) { continue }
            if let cur = best {
                let area = zone.globalRect.width * zone.globalRect.height
                let curArea = cur.globalRect.width * cur.globalRect.height
                if zone.layer > cur.layer
                    || (zone.layer == cur.layer && (area < curArea || (area == curArea && zone.order > cur.order))) {
                    best = zone
                }
            } else {
                best = zone
            }
        }
        let previous = activeCursorOwner
        if previous != best?.owner {
            if let previous { cursorZones[previous]?.onExit() }
            activeCursorOwner = best?.owner
        }
        guard let zone = best else {
            if previous != nil { NSCursor.arrow.set() }
            return
        }
        let scale = max(canvasScale, 0.001)
        let local = CGPoint(x: (globalPt.x - zone.globalRect.minX) / scale,
                            y: (globalPt.y - zone.globalRect.minY) / scale)
        if let cursor = zone.onMove(local) {
            cursor.set()
        }
    }

    func hoverExternal(owner: UUID, text: String, optional: Bool, windowPoint: CGPoint) {
        if let old = hoveredOwner {
            hoveredOwner = nil
            hoverEnded(owner: old)
        }
        if modalCovered || dropdownOpen {
            endExternal(owner: owner)
            return
        }
        if externalOwner == owner { return }
        if let prev = externalOwner {
            externalOwner = nil
            hoverEnded(owner: prev)
        }
        guard !text.isEmpty, let canvasPt = hostPoint(fromWindow: windowPoint) else { return }
        externalOwner = owner
        hoverBegan(.init(owner: owner, text: text, location: canvasPt, optional: optional))
    }

    func endExternal(owner: UUID? = nil) {
        guard let cur = externalOwner, owner == nil || owner == cur else { return }
        externalOwner = nil
        hoverEnded(owner: cur)
    }

    private func clearHovered() {
        if let old = hoveredOwner {
            hoveredOwner = nil
            hoverEnded(owner: old)
        }
        if let ext = externalOwner {
            externalOwner = nil
            hoverEnded(owner: ext)
        }
    }
#endif
}

private struct OxoTooltipCenterKey: EnvironmentKey {
    static let defaultValue: OxoTooltipCenter? = nil
}

#if !canImport(UIKit)
private struct OxoMacClipCanvasRectKey: EnvironmentKey {
    static let defaultValue: CGRect? = nil
}
#endif

extension EnvironmentValues {
    var oxoTooltipCenter: OxoTooltipCenter? {
        get { self[OxoTooltipCenterKey.self] }
        set { self[OxoTooltipCenterKey.self] = newValue }
    }
#if !canImport(UIKit)
    var oxoMacClipCanvasRect: CGRect? {
        get { self[OxoMacClipCanvasRectKey.self] }
        set { self[OxoMacClipCanvasRectKey.self] = newValue }
    }
#endif
}

extension View {
    /// The canvas that draws the tips of every source inside it;
    /// `showsOptionalTips` = the user's "Show help tooltips" (mac only).
    func oxoTooltipHost(showsOptionalTips: Bool, modalCovered: Bool = false, dropdownOpen: Bool = false,
                        occludedCanvasRect: CGRect? = nil, center: OxoTooltipCenter? = nil) -> some View {
        modifier(OxoTooltipHost(showsOptionalTips: showsOptionalTips, modalCovered: modalCovered,
                                dropdownOpen: dropdownOpen, occludedCanvasRect: occludedCanvasRect,
                                externalCenter: center))
    }

    /// A tip with `text` on hover. `optional`: a hint the user may turn off
    /// (`OxoTooltipCenter.showsOptionalTips`).
    func oxoTooltip(_ text: String, optional: Bool) -> some View {
        modifier(OxoTooltipSource(text: text, font: nil, optional: optional))
    }

    /// A tip with the FULL `text` while the decorated one-line Text is cut;
    /// `size` / `weight` = its system font.
    func oxoTruncationTooltip(_ text: String, size: CGFloat, weight: Font.Weight = .regular,
                              optional: Bool) -> some View {
        modifier(OxoTooltipSource(text: text, font: (size, weight), optional: optional))
    }
}

/// System-font text widths (what a one-line `Text` would need).
enum OxoTextMetrics {
    static func width(of text: String, size: CGFloat, weight: Font.Weight) -> CGFloat {
#if canImport(UIKit)
        let font = UIFont.systemFont(ofSize: size, weight: platformWeight(weight))
#else
        let font = NSFont.systemFont(ofSize: size, weight: platformWeight(weight))
#endif
        return ceil((text as NSString).size(withAttributes: [.font: font]).width)
    }

#if canImport(UIKit)
    private typealias PlatformWeight = UIFont.Weight
#else
    private typealias PlatformWeight = NSFont.Weight
#endif

    private static func platformWeight(_ weight: Font.Weight) -> PlatformWeight {
        switch weight {
        case .ultraLight: return .ultraLight
        case .thin: return .thin
        case .light: return .light
        case .medium: return .medium
        case .semibold: return .semibold
        case .bold: return .bold
        case .heavy: return .heavy
        case .black: return .black
        default: return .regular
        }
    }
}

// MARK: - Sources

/// Per source: its identity, the decorated view's width and the hover
/// edge. A reference so the measuring never re-renders the row.
private final class OxoTooltipTracker {
    let owner = UUID()
    var width: CGFloat = 0
    var hovering = false
}

#if !canImport(UIKit)
private struct OxoTooltipGeom: Equatable {
    let global: CGRect
    let width: CGFloat
}

private struct OxoHostGeom: Equatable {
    let global: CGRect
    let size: CGSize
}
#endif

private struct OxoTooltipSource: ViewModifier {
    let text: String
    /// nil = always; else the font the decorated Text is drawn with.
    let font: (size: CGFloat, weight: Font.Weight)?
    let optional: Bool
    @Environment(\.oxoTooltipCenter) private var center
#if !canImport(UIKit)
    @Environment(\.oxoWheelLayer) private var wheelLayer
    @Environment(\.oxoMacClipCanvasRect) private var clipCanvasRect
#endif
    @State private var tracker = OxoTooltipTracker()

    func body(content: Content) -> some View {
        if let center {
#if canImport(UIKit)
            content
                .onGeometryChange(for: CGFloat.self) { $0.size.width } action: { tracker.width = $0 }
                .onContinuousHover(coordinateSpace: .named(OxoTooltipCenter.coordinateSpace)) { phase in
                    switch phase {
                    case .active(let location): entered(at: location, center: center)
                    case .ended: exited(center: center)
                    }
                }
                .onDisappear { exited(center: center) }
#else
            content
                .onGeometryChange(for: OxoTooltipGeom.self) {
                    OxoTooltipGeom(global: $0.frame(in: .global), width: $0.size.width)
                } action: { geom in
                    tracker.width = geom.width
                    center.updateZone(owner: tracker.owner, globalRect: geom.global, localWidth: geom.width,
                                      clipCanvasRect: clipCanvasRect, text: text, font: font,
                                      optional: optional, layer: wheelLayer)
                }
                .onChange(of: text) {
                    center.updateZoneText(owner: tracker.owner, text: text)
                }
                .onDisappear { center.removeZone(owner: tracker.owner) }
#endif
        } else {
            content
        }
    }

#if canImport(UIKit)
    private func entered(at location: CGPoint, center: OxoTooltipCenter) {
        guard !tracker.hovering else { return }
        tracker.hovering = true
        guard !text.isEmpty, isCut else { return }
        center.hoverBegan(.init(owner: tracker.owner, text: text, location: location, optional: optional))
    }

    private func exited(center: OxoTooltipCenter) {
        tracker.hovering = false
        center.hoverEnded(owner: tracker.owner)
    }

    private var isCut: Bool {
        guard let font else { return true }
        return OxoTextMetrics.width(of: text, size: font.size, weight: font.weight) > tracker.width + 1
    }
#endif
}

// MARK: - Host

private struct OxoTooltipHost: ViewModifier {
    let showsOptionalTips: Bool
    let modalCovered: Bool
    let dropdownOpen: Bool
    let occludedCanvasRect: CGRect?
    let externalCenter: OxoTooltipCenter?
    @State private var ownedCenter = OxoTooltipCenter()

    private var center: OxoTooltipCenter { externalCenter ?? ownedCenter }

    func body(content: Content) -> some View {
        let active = center
        content
            .environment(\.oxoTooltipCenter, active)
#if canImport(UIKit)
            .onAppear { active.showsOptionalTips = false }
#else
            .onChange(of: showsOptionalTips, initial: true) { active.showsOptionalTips = showsOptionalTips }
            .onChange(of: modalCovered, initial: true) { active.modalCovered = modalCovered }
            .onChange(of: dropdownOpen, initial: true) { active.dropdownOpen = dropdownOpen }
            .onChange(of: occludedCanvasRect, initial: true) { active.occludedCanvasRect = occludedCanvasRect }
            .background {
                if externalCenter == nil {
                    OxoTooltipAnchor(center: active)
                }
            }
            .onGeometryChange(for: OxoHostGeom.self) {
                OxoHostGeom(global: $0.frame(in: .global), size: $0.size)
            } action: { geom in
                active.hostGlobalFrame = geom.global
                active.hostSize = geom.size
            }
#endif
            .overlay(alignment: .topLeading) {
                OxoTooltipLayer(center: active)
                    .allowsHitTesting(false)
            }
#if canImport(UIKit)
            .coordinateSpace(name: OxoTooltipCenter.coordinateSpace)
#endif
    }
}

#if !canImport(UIKit)
/// Single app-local `.mouseMoved` fallback shared across all open plugin
/// windows: when a host's floating plugin window loses NSTrackingArea delivery
/// (e.g. ordered out mid-mouseDown via hidesOnDeactivate and ordered back in
/// during an activating click on the host's main window), `acceptsMouseMovedEvents`
/// plus this monitor keeps hover tooltips, row wash, and cursors alive.
@MainActor
private final class MacPointerRouter {
    static let shared = MacPointerRouter()

    private struct Entry {
        weak var center: OxoTooltipCenter?
    }

    private var entries: [ObjectIdentifier: Entry] = [:]
    private var monitor: Any?

    func register(_ center: OxoTooltipCenter) {
        entries[ObjectIdentifier(center)] = Entry(center: center)
        if monitor == nil {
            monitor = NSEvent.addLocalMonitorForEvents(matching: .mouseMoved) { [weak self] event in
                let ts = event.timestamp
                MainActor.assumeIsolated { self?.handleMouseMoved(timestamp: ts) }
                return event
            }
        }
    }

    func unregister(_ center: OxoTooltipCenter) {
        entries.removeValue(forKey: ObjectIdentifier(center))
        prune()
    }

    private func prune() {
        entries = entries.filter { $0.value.center != nil }
        if entries.isEmpty, let monitor {
            NSEvent.removeMonitor(monitor)
            self.monitor = nil
        }
    }

    private func handleMouseMoved(timestamp: TimeInterval) {
        let screenPt = NSEvent.mouseLocation
        var anyFrameHit = false
        var live: [OxoTooltipCenter] = []
        live.reserveCapacity(entries.count)
        for entry in entries.values {
            guard let center = entry.center else { continue }
            live.append(center)
            if let window = center.anchor?.window, window.isVisible, window.frame.contains(screenPt) {
                anyFrameHit = true
            }
        }
        if live.count != entries.count { prune() }
        guard anyFrameHit else {
            for center in live where center.pointerInside { center.pointerExited() }
            return
        }
        let topWindowNumber = NSWindow.windowNumber(at: screenPt, belowWindowWithWindowNumber: 0)
        for center in live {
            guard let anchor = center.anchor, let window = anchor.window,
                  window.isVisible, window.windowNumber == topWindowNumber else {
                if center.pointerInside { center.pointerExited() }
                continue
            }
            let windowPt = window.convertPoint(fromScreen: screenPt)
            if anchor.bounds.contains(anchor.convert(windowPt, from: nil)) {
                center.pointerMoved(windowPoint: windowPt, timestamp: timestamp)
            } else if center.pointerInside {
                center.pointerExited()
            }
        }
    }
}

/// The host's frame as an AppKit view (flipped, never hit): converts window
/// points to canvas/global space and owns the single canvas-wide tracking area
/// that drives macOS hover tooltips (no per-source NSViewRepresentable).
struct OxoTooltipAnchor: NSViewRepresentable {
    let center: OxoTooltipCenter

    func makeNSView(context: Context) -> AnchorView {
        let view = AnchorView()
        view.attach(center: center)
        return view
    }

    func updateNSView(_ view: AnchorView, context: Context) {
        view.attach(center: center)
    }

    static func dismantleNSView(_ view: AnchorView, coordinator: ()) {
        view.detach()
    }

    final class AnchorView: NSView {
        weak var center: OxoTooltipCenter?
        private var observers: [NSObjectProtocol] = []

        override init(frame frameRect: NSRect) {
            super.init(frame: frameRect)
            addTrackingArea(NSTrackingArea(
                rect: .zero,
                options: [.mouseEnteredAndExited, .mouseMoved, .activeAlways, .inVisibleRect],
                owner: self))
        }

        required init?(coder: NSCoder) { nil }

        deinit {
            observers.forEach(NotificationCenter.default.removeObserver)
            let center = self.center
            Task { @MainActor in
                if let center { MacPointerRouter.shared.unregister(center) }
            }
        }

        func attach(center newCenter: OxoTooltipCenter) {
            if let old = center, old !== newCenter {
                MacPointerRouter.shared.unregister(old)
            }
            center = newCenter
            newCenter.anchor = self
            if window != nil {
                MacPointerRouter.shared.register(newCenter)
            }
        }

        func detach() {
            observers.forEach(NotificationCenter.default.removeObserver)
            observers = []
            if let center {
                center.pointerExited()
                MacPointerRouter.shared.unregister(center)
            }
        }

        private static func refreshMouseMovedDelivery(on window: NSWindow?) {
            guard let window else { return }
            window.acceptsMouseMovedEvents = false
            window.acceptsMouseMovedEvents = true
        }

        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            observers.forEach(NotificationCenter.default.removeObserver)
            observers = []
            guard let window else {
                if let center {
                    center.pointerExited()
                    MacPointerRouter.shared.unregister(center)
                }
                return
            }
            Self.refreshMouseMovedDelivery(on: window)
            if let center {
                center.anchor = self
                MacPointerRouter.shared.register(center)
            }
            let nc = NotificationCenter.default
            observers.append(nc.addObserver(forName: NSWindow.didBecomeKeyNotification, object: window, queue: .main) { [weak window] _ in
                MainActor.assumeIsolated { Self.refreshMouseMovedDelivery(on: window) }
            })
            observers.append(nc.addObserver(forName: NSApplication.didBecomeActiveNotification, object: nil, queue: .main) { [weak window] _ in
                MainActor.assumeIsolated { Self.refreshMouseMovedDelivery(on: window) }
            })
            observers.append(nc.addObserver(forName: NSApplication.didResignActiveNotification, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.center?.pointerExited() }
            })
        }

        override var isFlipped: Bool { true }
        override func hitTest(_ point: NSPoint) -> NSView? { nil }
        override func mouseEntered(with event: NSEvent) { center?.pointerMoved(windowPoint: event.locationInWindow, timestamp: event.timestamp) }
        override func mouseMoved(with event: NSEvent) { center?.pointerMoved(windowPoint: event.locationInWindow, timestamp: event.timestamp) }
        override func mouseExited(with event: NSEvent) { center?.pointerExited() }
    }
}
#endif

/// The bubble: below-right of the pointer, kept inside the host (above the
/// pointer when there is no room below). The dialogs' colours.
private struct OxoTooltipLayer: View {
    let center: OxoTooltipCenter
    @Environment(\.oxoTheme) private var theme
    @State private var bubbleSize: CGSize = .zero

    private static let margin: CGFloat = 4

    var body: some View {
        GeometryReader { proxy in
            if let tip = center.tip {
                Text(tip.text)
                    .font(.system(size: 10))
                    .foregroundStyle(theme.dialogText)
                    .lineLimit(1)
                    .fixedSize()
                    .padding(.horizontal, 6)
                    .padding(.vertical, 3)
                    .background(theme.dialogBg)
                    .overlay(RoundedRectangle(cornerRadius: 4).stroke(theme.dialogBorder, lineWidth: 1))
                    .clipShape(RoundedRectangle(cornerRadius: 4))
                    .shadow(color: .black.opacity(0.35), radius: 4, x: 0, y: 2)
                    .onGeometryChange(for: CGSize.self) { $0.size } action: { bubbleSize = $0 }
                    .offset(origin(for: tip.location, in: proxy.size))
            }
        }
    }

    private func origin(for pointer: CGPoint, in bounds: CGSize) -> CGSize {
        let m = Self.margin
        let x = min(max(m, pointer.x + 10), bounds.width - bubbleSize.width - m)
        var y = pointer.y + 18
        if y + bubbleSize.height > bounds.height - m { y = pointer.y - bubbleSize.height - 6 }
        return CGSize(width: max(m, x), height: max(m, y))
    }
}
