//
//  OxoSimpleControls.swift
//  Shared between the standalone app and the AU extension.
//
//  Reusable controls matching the HTML prototype: knobs (vertical drag),
//  horizontal sliders (permille), 7-segment style value displays (vertical
//  drag), pads, LEDs, small buttons.
//
//  RULE: a control never decides where it sits nor (with the exception of the
//  intrinsically sized dials) how big it is — it fills the frame the layout
//  table hands it through `.oxoPlace(OxoL...)`. See OxoLayout.swift.
//

import SwiftUI
#if canImport(UIKit)
import UIKit
#else
import AppKit
#endif

// MARK: - Direct CALayer indicators

/// Hosts ONE CAShapeLayer written directly by `configure` (frame, colour,
/// hidden, path), never a SwiftUI view. Everything that moves WITHOUT the
/// mouse being over the plugin — knob pointers turned by a MIDI CC, the
/// modulation arc fed by the 30 Hz poll — draws through this: under the
/// hosted mac editor any SwiftUI geometry change (a view inserted or
/// removed, a `rotationEffect`, a Path) makes AppKit rebuild the key
/// window's cursor rects and reset the process-wide cursor; Ableton Live
/// keeps the plugin window key while the mouse is over its arrangement, so
/// its own cursors flickered on every CC tick (see `VoicePlayheadsOverlay`).
/// Never hit-tested. The mac host is NOT flipped (layer space is y-up there,
/// y-down on iOS): callers drawing asymmetric geometry use
/// `OxoLayerView.flipsY` / `yDownTransform`.
struct OxoLayerView {
    typealias Configure = ([CAShapeLayer], CGSize) -> Void
    let layerCount: Int
    let configure: Configure

    /// One shape layer (the common case).
    init(staged: Bool = true, _ configure: @escaping (CAShapeLayer, CGSize) -> Void) {
        layerCount = 1
        self.staged = staged
        self.configure = { layers, size in configure(layers[0], size) }
    }

    /// `layerCount` shape layers, back to front. `yDown` puts them in a
    /// container flipped to SwiftUI's y-down space on the mac, so `configure`
    /// can use SwiftUI coordinates directly (no `yDownTransform`).
    init(layerCount: Int, yDown: Bool = false, staged: Bool = true, configure: @escaping Configure) {
        self.layerCount = layerCount
        self.yDown = yDown
        self.staged = staged
        self.configure = configure
    }

    var yDown = false
    var staged = true

#if canImport(UIKit)
    static let flipsY = false
#else
    static let flipsY = true
#endif

    /// Maps a y-down (SwiftUI) path into the host layer's space.
    static func yDownTransform(_ size: CGSize) -> CGAffineTransform {
        flipsY ? CGAffineTransform(a: 1, b: 0, c: 0, d: -1, tx: 0, ty: size.height) : .identity
    }

    static let noActionKeys = ["position", "bounds", "hidden", "frame", "opacity", "backgroundColor",
                               "path", "strokeColor", "fillColor", "lineWidth", "cornerRadius",
                               "shadowOpacity", "shadowColor", "shadowRadius", "shadowPath", "mask",
                               "sublayers", "contentsScale", "string"]
    static let noActions: [String: CAAction] = Dictionary(uniqueKeysWithValues: noActionKeys.map { ($0, NSNull()) })

    /// `yDown`: a flipped container (see `init(layerCount:yDown:)`), returned
    /// so the host can keep its frame on the bounds.
    static func makeLayers(_ count: Int, in host: CALayer, yDown: Bool) -> (layers: [CAShapeLayer], container: CALayer?) {
        var container: CALayer?
        var parent = host
        if yDown {
            let group = CALayer()
            group.actions = noActions
            group.isGeometryFlipped = flipsY
            host.addSublayer(group)
            container = group
            parent = group
        }
        let layers = (0..<count).map { _ in
            let layer = CAShapeLayer()
            layer.actions = noActions
            parent.addSublayer(layer)
            return layer
        }
        return (layers, container)
    }

    static func apply(_ layers: [CAShapeLayer], container: CALayer?, size: CGSize, configure: Configure) {
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        container?.frame = CGRect(origin: .zero, size: size)
        configure(layers, size)
        CATransaction.commit()
    }

    static func cgColor(_ color: Color) -> CGColor {
#if canImport(UIKit)
        UIColor(color).cgColor
#else
        NSColor(color).cgColor
#endif
    }
}

#if canImport(UIKit)
extension OxoLayerView: UIViewRepresentable {
    final class Host: UIView {
        var shapes: [CAShapeLayer] = []
        var container: CALayer?
        var configure: Configure?

        override func layoutSubviews() {
            super.layoutSubviews()
            guard let configure else { return }
            OxoLayerView.apply(shapes, container: container, size: bounds.size, configure: configure)
        }
    }

    func makeUIView(context: Context) -> Host {
        let view = Host()
        view.isUserInteractionEnabled = false
        view.backgroundColor = .clear
        (view.shapes, view.container) = OxoLayerView.makeLayers(layerCount, in: view.layer, yDown: yDown)
        return view
    }

    func updateUIView(_ view: Host, context: Context) {
        view.configure = configure
        view.setNeedsLayout()
        view.layoutIfNeeded()
    }
}

extension View {
    func oxoLayerStage() -> some View { self }
    func oxoLayerOpacity(_ opacity: Double) -> some View { self.opacity(opacity) }
}
#else
/// Shared CALayer overlay stage for macOS: hosts all staged `OxoLayerView`
/// indicators (knobs, mini knobs, sliders, activity bars) inside ONE NSView
/// instead of ~35-50 separate `NSViewRepresentable`s (which multiplied
/// Sonoma's FocusBridge layout sort). Never hit-tested.
@MainActor
final class OxoLayerStage {
    final class Slot {
        let hostLayer = CALayer()
        var shapes: [CAShapeLayer] = []
        var flippedContainer: CALayer?
        var layerCount: Int = 0
        var yDown: Bool = false
        var globalRect: CGRect = .zero
        var localSize: CGSize = .zero
        var opacity: Float = 1
        var configure: OxoLayerView.Configure?

        init() {
            hostLayer.actions = OxoLayerView.noActions
        }

        func ensureLayers(count: Int, yDown: Bool) {
            guard shapes.count != count || self.yDown != yDown else { return }
            hostLayer.sublayers?.forEach { $0.removeFromSuperlayer() }
            self.layerCount = count
            self.yDown = yDown
            (shapes, flippedContainer) = OxoLayerView.makeLayers(count, in: hostLayer, yDown: yDown)
        }
    }

    weak var rootLayer: CALayer? {
        didSet {
            guard let rootLayer else { return }
            CATransaction.begin()
            CATransaction.setDisableActions(true)
            for slot in slots.values {
                if slot.hostLayer.superlayer !== rootLayer {
                    rootLayer.addSublayer(slot.hostLayer)
                }
                layoutAndApply(slot)
            }
            CATransaction.commit()
        }
    }

    private var stageGlobalRect: CGRect = .zero
    private var stageLocalSize: CGSize = .zero
    private var backingScale: CGFloat = 2
    private var slots: [ObjectIdentifier: Slot] = [:]

    func updateBackingScale(_ scale: CGFloat) {
        guard scale > 0, abs(scale - backingScale) > 0.01 else { return }
        backingScale = scale
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        for slot in slots.values { applyContentsScale(to: slot) }
        CATransaction.commit()
    }

    private func applyContentsScale(to slot: Slot) {
        let zoom = stageLocalSize.width > 0 && stageGlobalRect.width > 0
            ? max(stageGlobalRect.width / stageLocalSize.width, 1) : 1
        let target = backingScale * zoom
        for shape in slot.shapes where abs(shape.contentsScale - target) > 0.01 {
            shape.contentsScale = target
        }
    }

    func updateStageGeometry(global: CGRect, size: CGSize) {
        guard global != stageGlobalRect || size != stageLocalSize else { return }
        stageGlobalRect = global
        stageLocalSize = size
        relayoutAll()
    }

    func relayoutAll() {
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        for slot in slots.values { layoutAndApply(slot) }
        CATransaction.commit()
    }

    func register(_ slot: Slot) {
        slots[ObjectIdentifier(slot)] = slot
        if let rootLayer, slot.hostLayer.superlayer !== rootLayer {
            CATransaction.begin()
            CATransaction.setDisableActions(true)
            rootLayer.addSublayer(slot.hostLayer)
            CATransaction.commit()
        }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        layoutAndApply(slot)
        CATransaction.commit()
    }

    func unregister(_ slot: Slot) {
        slots.removeValue(forKey: ObjectIdentifier(slot))
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        slot.hostLayer.removeFromSuperlayer()
        CATransaction.commit()
    }

    func apply(_ slot: Slot) {
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        layoutAndApply(slot)
        CATransaction.commit()
    }

    private func layoutAndApply(_ slot: Slot) {
        guard slot.localSize.width > 0, slot.localSize.height > 0,
              stageGlobalRect.width > 0, stageGlobalRect.height > 0,
              stageLocalSize.width > 0, stageLocalSize.height > 0 else {
            slot.hostLayer.isHidden = true
            return
        }
        let sx = stageLocalSize.width / stageGlobalRect.width
        let sy = stageLocalSize.height / stageGlobalRect.height
        let x = (slot.globalRect.minX - stageGlobalRect.minX) * sx
        let yTop = (slot.globalRect.minY - stageGlobalRect.minY) * sy
        // StageView is UNFLIPPED (y-up, identical to the standalone
        // OxoLayerView.Host): Core Animation inherits `isGeometryFlipped` into
        // child layers, so keeping StageView unflipped guarantees every staged
        // slot sees the exact same y-up layer coordinate space (`yDown: false`
        // uses `yDownTransform`, `yDown: true` flips once via `makeLayers`).
        let rootH = (rootLayer?.bounds.height ?? 0) > 0 ? rootLayer!.bounds.height : stageLocalSize.height
        let y = rootH - yTop - slot.localSize.height
        slot.hostLayer.isHidden = false
        slot.hostLayer.opacity = slot.opacity
        slot.hostLayer.frame = CGRect(x: x, y: y, width: slot.localSize.width, height: slot.localSize.height)
        slot.flippedContainer?.frame = CGRect(origin: .zero, size: slot.localSize)
        applyContentsScale(to: slot)
        slot.configure?(slot.shapes, slot.localSize)
    }
}

private struct OxoLayerStageKey: EnvironmentKey {
    static let defaultValue: OxoLayerStage? = nil
}

private struct OxoLayerOpacityKey: EnvironmentKey {
    static let defaultValue: Float = 1
}

extension EnvironmentValues {
    var oxoLayerStage: OxoLayerStage? {
        get { self[OxoLayerStageKey.self] }
        set { self[OxoLayerStageKey.self] = newValue }
    }
    var oxoLayerOpacity: Float {
        get { self[OxoLayerOpacityKey.self] }
        set { self[OxoLayerOpacityKey.self] = newValue }
    }
}

private struct OxoStageGeom: Equatable {
    let global: CGRect
    let size: CGSize
}

private struct OxoLayerStageView: NSViewRepresentable {
    let stage: OxoLayerStage

    func makeNSView(context: Context) -> StageView {
        let view = StageView()
        view.wantsLayer = true
        view.stage = stage
        stage.rootLayer = view.layer
        return view
    }

    func updateNSView(_ view: StageView, context: Context) {
        view.stage = stage
        if stage.rootLayer !== view.layer { stage.rootLayer = view.layer }
    }

    final class StageView: NSView {
        weak var stage: OxoLayerStage?
        override func hitTest(_ point: NSPoint) -> NSView? { nil }

        override func layout() {
            super.layout()
            stage?.relayoutAll()
        }

        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            if let backing = window?.backingScaleFactor, backing > 0 {
                stage?.updateBackingScale(backing)
            }
        }

        override func viewDidChangeBackingProperties() {
            super.viewDidChangeBackingProperties()
            if let backing = window?.backingScaleFactor, backing > 0 {
                stage?.updateBackingScale(backing)
            }
        }
    }
}

private struct OxoLayerStageModifier: ViewModifier {
    @State private var stage = OxoLayerStage()

    func body(content: Content) -> some View {
        content
            .environment(\.oxoLayerStage, stage)
            .onGeometryChange(for: OxoStageGeom.self) {
                OxoStageGeom(global: $0.frame(in: .global), size: $0.size)
            } action: { geom in
                stage.updateStageGeometry(global: geom.global, size: geom.size)
            }
            .overlay {
                OxoLayerStageView(stage: stage)
                    .allowsHitTesting(false)
            }
    }
}

private struct OxoLayerOpacityModifier: ViewModifier {
    let opacity: Double
    @Environment(\.oxoLayerOpacity) private var parentOpacity

    func body(content: Content) -> some View {
        content
            .opacity(opacity)
            .environment(\.oxoLayerOpacity, parentOpacity * Float(opacity))
    }
}

extension View {
    func oxoLayerStage() -> some View { modifier(OxoLayerStageModifier()) }
    func oxoLayerOpacity(_ opacity: Double) -> some View { modifier(OxoLayerOpacityModifier(opacity: opacity)) }
}

private struct OxoStagedLayerProxy: View {
    let stage: OxoLayerStage
    let layerCount: Int
    let yDown: Bool
    let configure: OxoLayerView.Configure
    @Environment(\.oxoLayerOpacity) private var layerOpacity
    @State private var slot = OxoLayerStage.Slot()

    var body: some View {
        let _ = {
            slot.ensureLayers(count: layerCount, yDown: yDown)
            slot.opacity = layerOpacity
            slot.configure = configure
            stage.apply(slot)
        }()
        Color.clear
            .allowsHitTesting(false)
            .onGeometryChange(for: OxoStageGeom.self) {
                OxoStageGeom(global: $0.frame(in: .global), size: $0.size)
            } action: { geom in
                slot.globalRect = geom.global
                slot.localSize = geom.size
                stage.register(slot)
            }
            .onAppear {
                if slot.localSize.width > 0 { stage.register(slot) }
            }
            .onDisappear { stage.unregister(slot) }
    }
}

private struct OxoDirectLayerRepresentable: NSViewRepresentable {
    let layerCount: Int
    let yDown: Bool
    let configure: OxoLayerView.Configure

    final class Host: NSView {
        var shapes: [CAShapeLayer] = []
        var container: CALayer?
        var configure: OxoLayerView.Configure?

        override func hitTest(_ point: NSPoint) -> NSView? { nil }

        override func layout() {
            super.layout()
            guard let configure else { return }
            OxoLayerView.apply(shapes, container: container, size: bounds.size, configure: configure)
        }
    }

    func makeNSView(context: Context) -> Host {
        let view = Host()
        view.wantsLayer = true
        (view.shapes, view.container) = OxoLayerView.makeLayers(layerCount, in: view.layer!, yDown: yDown)
        return view
    }

    func updateNSView(_ view: Host, context: Context) {
        view.configure = configure
        OxoLayerView.apply(view.shapes, container: view.container, size: view.bounds.size, configure: configure)
    }
}

extension OxoLayerView: View {
    var body: some View {
        OxoLayerViewBody(layerCount: layerCount, yDown: yDown, staged: staged, configure: configure)
    }
}

private struct OxoLayerViewBody: View {
    let layerCount: Int
    let yDown: Bool
    let staged: Bool
    let configure: OxoLayerView.Configure
    @Environment(\.oxoLayerStage) private var stage

    var body: some View {
        if staged, let stage {
            OxoStagedLayerProxy(stage: stage, layerCount: layerCount, yDown: yDown, configure: configure)
        } else {
            OxoDirectLayerRepresentable(layerCount: layerCount, yDown: yDown, configure: configure)
        }
    }
}
#endif

/// The glyph outlines of `text` in `font` as ONE path, y-DOWN (baseline at
/// y 0, glyphs above it in negative y flipped to positive), for drawing
/// labels with CAShapeLayers where a SwiftUI `Text` would move.
func oxoGlyphPath(_ text: String, font: OxoLayerReadout.PlatformFont) -> CGPath {
    let path = CGMutablePath()
    let attributed = NSAttributedString(string: text, attributes: [.font: font])
    let line = CTLineCreateWithAttributedString(attributed)
    for run in CTLineGetGlyphRuns(line) as? [CTRun] ?? [] {
        let count = CTRunGetGlyphCount(run)
        guard count > 0 else { continue }
        let runFont = font as CTFont
        var glyphs = [CGGlyph](repeating: 0, count: count)
        var positions = [CGPoint](repeating: .zero, count: count)
        CTRunGetGlyphs(run, CFRange(location: 0, length: count), &glyphs)
        CTRunGetPositions(run, CFRange(location: 0, length: count), &positions)
        for i in 0..<count {
            var t = CGAffineTransform(translationX: positions[i].x, y: 0).scaledBy(x: 1, y: -1)
            if let glyph = CTFontCreatePathForGlyph(runFont, glyphs[i], &t) { path.addPath(glyph) }
        }
    }
    return path
}

/// The pointer line of a dial as a CAShapeLayer path (see `OxoLayerView`):
/// a rounded rect hanging `inset` below 12 o'clock, rotated `degrees`
/// clockwise on screen about the dial centre. `size` is the dial's frame.
private func oxoDialPointerPath(size: CGSize, width: CGFloat, height: CGFloat,
                                inset: CGFloat, degrees: Double) -> CGPath {
    let c = CGPoint(x: size.width / 2, y: size.height / 2)
    let rect = CGRect(x: c.x - width / 2, y: inset, width: width, height: height)
    var t = CGAffineTransform(translationX: c.x, y: c.y)
        .rotated(by: CGFloat(degrees) * .pi / 180)
        .translatedBy(x: -c.x, y: -c.y)
        .concatenating(OxoLayerView.yDownTransform(size))
    return CGPath(roundedRect: rect, cornerWidth: 1, cornerHeight: 1, transform: &t)
}

/// "NAME value" readout as two CATextLayers in a FIXED frame, faded by
/// layer opacity — never inserted / removed / re-laid-out in SwiftUI. The
/// top bar's last-changed-control info shows up on the first MIDI CC tick
/// and leaves 3 s later; as a SwiftUI `if` + `.transition(.opacity)` each
/// of those two moments reset Ableton Live's cursor (see `OxoLayerView`).
/// The last strings stay in the layers while hidden so the fade-out shows
/// them. Both fonts are 8 pt, so one text height serves both.
struct OxoLayerReadout {
    var name: String
    var value: String
    var visible: Bool
    var nameColor: Color
    var valueColor: Color
    var fadeDuration: Double = 0.24

    static let fontSize: CGFloat = 8
    static let spacing: CGFloat = 5

#if canImport(UIKit)
    typealias PlatformFont = UIFont
    typealias PlatformView = UIView
#else
    typealias PlatformFont = NSFont
    typealias PlatformView = NSView
#endif

    static let nameFont = PlatformFont.systemFont(ofSize: fontSize, weight: .semibold)
    static let valueFont = PlatformFont.monospacedDigitSystemFont(ofSize: fontSize, weight: .semibold)

    class Host: PlatformView {
        let group = CALayer()
        let nameLayer = CATextLayer()
        let valueLayer = CATextLayer()
        var readout: OxoLayerReadout?
        private var shownVisible = true

        func setUp(in host: CALayer) {
            let noActions: [String: CAAction] = Dictionary(uniqueKeysWithValues:
                ["position", "bounds", "frame", "string", "foregroundColor", "contents", "contentsScale"]
                    .map { ($0, NSNull()) })
            for layer in [nameLayer, valueLayer] {
                layer.actions = noActions
                layer.isWrapped = false
                layer.truncationMode = .end
                layer.alignmentMode = .left
                group.addSublayer(layer)
            }
            group.actions = ["position": NSNull(), "bounds": NSNull(), "frame": NSNull()]
            host.addSublayer(group)
        }

        func apply(size: CGSize, scale: CGFloat) {
            guard let readout else { return }
            CATransaction.begin()
            CATransaction.setDisableActions(true)
            group.frame = CGRect(origin: .zero, size: size)
            let font = OxoLayerReadout.nameFont
            let textHeight = ceil(font.ascender - font.descender)
            let y = ((size.height - textHeight) / 2).rounded(.down)
            let nameWidth = ceil((readout.name as NSString).size(withAttributes: [.font: font]).width)
            let valueX = min(nameWidth + OxoLayerReadout.spacing, size.width)
            nameLayer.frame = CGRect(x: 0, y: y, width: min(nameWidth, size.width), height: textHeight)
            valueLayer.frame = CGRect(x: valueX, y: y, width: max(size.width - valueX, 0), height: textHeight)
            for layer in [nameLayer, valueLayer] { layer.contentsScale = scale }
            nameLayer.string = NSAttributedString(string: readout.name, attributes: [
                .font: font, .foregroundColor: OxoLayerView.cgColor(readout.nameColor)])
            valueLayer.string = NSAttributedString(string: readout.value, attributes: [
                .font: OxoLayerReadout.valueFont, .foregroundColor: OxoLayerView.cgColor(readout.valueColor)])
            CATransaction.commit()
            guard shownVisible != readout.visible else { return }
            shownVisible = readout.visible
            CATransaction.begin()
            CATransaction.setAnimationDuration(readout.fadeDuration)
            group.opacity = readout.visible ? 1 : 0
            CATransaction.commit()
        }
    }
}

#if canImport(UIKit)
extension OxoLayerReadout: UIViewRepresentable {
    final class UIHost: Host {
        override func layoutSubviews() {
            super.layoutSubviews()
            apply(size: bounds.size, scale: window?.screen.scale ?? traitCollection.displayScale)
        }
    }

    func makeUIView(context: Context) -> UIHost {
        let view = UIHost()
        view.isUserInteractionEnabled = false
        view.backgroundColor = .clear
        view.setUp(in: view.layer)
        return view
    }

    func updateUIView(_ view: UIHost, context: Context) {
        view.readout = self
        view.setNeedsLayout()
        view.layoutIfNeeded()
    }
}
#else
extension OxoLayerReadout: NSViewRepresentable {
    final class NSHost: Host {
        override func hitTest(_ point: NSPoint) -> NSView? { nil }

        override func layout() {
            super.layout()
            apply(size: bounds.size, scale: window?.backingScaleFactor ?? 2)
        }

        override func viewDidChangeBackingProperties() {
            super.viewDidChangeBackingProperties()
            needsLayout = true
        }
    }

    func makeNSView(context: Context) -> NSHost {
        let view = NSHost()
        view.wantsLayer = true
        view.setUp(in: view.layer!)
        return view
    }

    func updateNSView(_ view: NSHost, context: Context) {
        view.readout = self
        view.apply(size: view.bounds.size, scale: view.window?.backingScaleFactor ?? 2)
    }
}
#endif

/// A single line of text segments as CATextLayers, packed against the
/// leading or trailing edge of a FIXED frame (see `OxoLayerView`): the
/// wave strip's info row (start / end / length…) changes on every trim
/// move — by CC or automation, mouse elsewhere — and as SwiftUI `Text`s
/// each digit change re-laid the row out and reset Live's cursor. Segments
/// are measured with the platform font; one text height serves the row.
struct OxoLayerTextRow {
    struct Segment {
        var text: String
        var color: Color
        /// Space before this segment (ignored for the first).
        var gapBefore: CGFloat = 0
    }

    var segments: [Segment]
    var font: OxoLayerReadout.PlatformFont
    var kerning: CGFloat = 0
    var trailing = true

    /// Row height for the SwiftUI frame.
    static func lineHeight(_ font: OxoLayerReadout.PlatformFont) -> CGFloat {
        ceil(font.ascender - font.descender)
    }

    class Host: OxoLayerReadout.PlatformView {
        var layers: [CATextLayer] = []
        var row: OxoLayerTextRow?

        private static let noActions: [String: CAAction] = Dictionary(uniqueKeysWithValues:
            ["position", "bounds", "frame", "string", "contents", "contentsScale", "hidden"]
                .map { ($0, NSNull()) })

        func hostLayer() -> CALayer {
#if canImport(UIKit)
            layer
#else
            layer!
#endif
        }

        func apply(size: CGSize, scale: CGFloat) {
            guard let row else { return }
            CATransaction.begin()
            CATransaction.setDisableActions(true)
            defer { CATransaction.commit() }
            while layers.count < row.segments.count {
                let layer = CATextLayer()
                layer.actions = Self.noActions
                layer.isWrapped = false
                layer.truncationMode = .none
                layer.alignmentMode = .left
                hostLayer().addSublayer(layer)
                layers.append(layer)
            }
            for (i, layer) in layers.enumerated() { layer.isHidden = i >= row.segments.count }
            let textHeight = OxoLayerTextRow.lineHeight(row.font)
            let y = ((size.height - textHeight) / 2).rounded(.down)
            let strings = row.segments.map { segment in
                NSAttributedString(string: segment.text, attributes: [
                    .font: row.font, .kern: row.kerning,
                    .foregroundColor: OxoLayerView.cgColor(segment.color)])
            }
            let widths = strings.map { ceil($0.size().width) }
            var total: CGFloat = 0
            for (i, w) in widths.enumerated() { total += w + (i == 0 ? 0 : row.segments[i].gapBefore) }
            var x = row.trailing ? size.width - total : 0
            for (i, layer) in layers.prefix(row.segments.count).enumerated() {
                if i > 0 { x += row.segments[i].gapBefore }
                layer.contentsScale = scale
                layer.frame = CGRect(x: x, y: y, width: widths[i], height: textHeight)
                layer.string = strings[i]
                x += widths[i]
            }
        }
    }
}

#if canImport(UIKit)
extension OxoLayerTextRow: UIViewRepresentable {
    final class UIHost: Host {
        override func layoutSubviews() {
            super.layoutSubviews()
            apply(size: bounds.size, scale: window?.screen.scale ?? traitCollection.displayScale)
        }
    }

    func makeUIView(context: Context) -> UIHost {
        let view = UIHost()
        view.isUserInteractionEnabled = false
        view.backgroundColor = .clear
        return view
    }

    func updateUIView(_ view: UIHost, context: Context) {
        view.row = self
        view.setNeedsLayout()
        view.layoutIfNeeded()
    }
}
#else
extension OxoLayerTextRow: NSViewRepresentable {
    final class NSHost: Host {
        override func hitTest(_ point: NSPoint) -> NSView? { nil }

        override func layout() {
            super.layout()
            apply(size: bounds.size, scale: window?.backingScaleFactor ?? 2)
        }

        override func viewDidChangeBackingProperties() {
            super.viewDidChangeBackingProperties()
            needsLayout = true
        }
    }

    func makeNSView(context: Context) -> NSHost {
        let view = NSHost()
        view.wantsLayer = true
        return view
    }

    func updateNSView(_ view: NSHost, context: Context) {
        view.row = self
        view.apply(size: view.bounds.size, scale: view.window?.backingScaleFactor ?? 2)
    }
}
#endif

// MARK: - Feel

enum OxoControlFeel {
    /// Vertical finger travel (design pt) that sweeps a knob from min to max.
    static let knobFullRangeTravel: CGFloat = 240
    /// Vertical finger travel (design pt) per step of a segment display.
    static let segTravelPerStep: CGFloat = 11
    /// Pointer dwell over a control before its readout shows (tooltip feel).
    static let readoutHoverDelay: TimeInterval = 0.5
}

/// Tooltip-style readout: `show()` fires once the pointer has rested over the
/// control for `OxoControlFeel.readoutHoverDelay`; leaving earlier cancels
/// it. Mouse / iPad pointer only — touch never hovers.
private struct OxoHoverReadoutModifier: ViewModifier {
    let show: () -> Void
    @State private var pending: DispatchWorkItem?

    func body(content: Content) -> some View {
        content.onHover { inside in
            pending?.cancel()
            pending = nil
            guard inside else { return }
            let item = DispatchWorkItem(block: show)
            pending = item
            DispatchQueue.main.asyncAfter(deadline: .now() + OxoControlFeel.readoutHoverDelay, execute: item)
        }
    }
}

extension View {
    func oxoHoverReadout(_ show: @escaping () -> Void) -> some View {
        modifier(OxoHoverReadoutModifier(show: show))
    }
}

/// Button style without the .plain press fade: hardware-like instant state
/// change, no cross-fade when the label or colours flip.
struct OxoInstantButtonStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
    }
}

/// Applies a state change with every implicit animation suppressed.
func withoutAnimation(_ changes: () -> Void) {
    var transaction = Transaction()
    transaction.disablesAnimations = true
    withTransaction(transaction, changes)
}

/// One-line browser-row label that computes its OWN tail ellipsis from the
/// measured slot width instead of trusting `lineLimit(1)`.
///
/// In the mac VST3 editor (Ableton, 2026-08-23) an over-long row name lays
/// out at its IDEAL width — `lineLimit(1)` never truncates and the row
/// overflows the pinned scroll content, centred, clipping the icon on the
/// left and pushing the size column out on the right. Not reproducible
/// outside the host (the same view truncates in a bare NSHostingView, both
/// archs, old SDK stamps), so the fix stops relying on SwiftUI's opinion:
/// a GeometryReader slot is fully flexible (it CANNOT overflow), and the
/// string is trimmed by hand with matching platform font metrics — the
/// Swift twin of the Windows editor's `EllipsizedToWidth` (OxoWinUi.h).
struct OxoEllipsizedRowText: View {
    let text: String
    let fontSize: CGFloat
    var weight: Font.Weight = .regular

    var body: some View {
        GeometryReader { geo in
            Text(Self.ellipsized(text, width: geo.size.width,
                                 fontSize: fontSize, weight: weight))
                .font(.system(size: fontSize, weight: weight))
                .lineLimit(1)
                .frame(width: geo.size.width, height: geo.size.height,
                       alignment: .leading)
        }
    }

    private static func ellipsized(_ text: String, width: CGFloat,
                                   fontSize: CGFloat, weight: Font.Weight) -> String {
        guard width > 0 else { return "" }
        // A hair under the slot: measurement and rendering can round apart.
        let available = width - 1.0
        if measure(text, fontSize: fontSize, weight: weight) <= available { return text }
        let ellipsis = "\u{2026}"
        let chars = Array(text)
        // Longest prefix whose "prefix…" fits (width grows with the prefix).
        var lo = 0
        var hi = chars.count - 1
        while lo < hi {
            let mid = (lo + hi + 1) / 2
            if measure(String(chars[0..<mid]) + ellipsis,
                       fontSize: fontSize, weight: weight) <= available {
                lo = mid
            } else {
                hi = mid - 1
            }
        }
        return String(chars[0..<lo]) + ellipsis
    }

    // Shared with OxoWrappedText below.
    static func measure(_ string: String, fontSize: CGFloat,
                        weight: Font.Weight) -> CGFloat {
#if canImport(UIKit)
        let font = UIFont.systemFont(ofSize: fontSize,
                                     weight: weight == .semibold ? .semibold : .regular)
#else
        let font = NSFont.systemFont(ofSize: fontSize,
                                     weight: weight == .semibold ? .semibold : .regular)
#endif
        return (string as NSString).size(withAttributes: [.font: font]).width
    }
}

/// Multi-line label that computes its OWN word wrap from an EXPLICIT width
/// instead of trusting the layout proposal — the paragraph twin of
/// `OxoEllipsizedRowText` above, same Ableton-hosted pathology (2026-08-31,
/// the import-destination dialog): in the mac editor under Live a wrapping
/// Text can lay out at its IDEAL single-line width as if the width proposal
/// never arrived, overflowing its fixed modal panel on both sides — while the
/// same build in Logic wraps fine, and it is not reproducible in a bare
/// NSHostingView. So nothing is left to SwiftUI's opinion: greedy word wrap
/// with platform font metrics, one single-line Text per line, every frame
/// explicit. Width is a required parameter on purpose — the caller knows its
/// panel geometry; measuring here would re-introduce a layout dependency.
struct OxoWrappedText: View {
    let text: String
    let width: CGFloat
    let fontSize: CGFloat
    var weight: Font.Weight = .regular

    var body: some View {
        // spacing 0: each line already carries the font's own line height,
        // which is what a single multi-line Text with default line spacing
        // stacks too.
        VStack(alignment: .leading, spacing: 0) {
            ForEach(Array(Self.wrapped(text, width: width, fontSize: fontSize,
                                       weight: weight).enumerated()),
                    id: \.offset) { _, line in
                Text(line)
                    .font(.system(size: fontSize, weight: weight))
                    .lineLimit(1)
                    .frame(width: width, alignment: .leading)
            }
        }
        .frame(width: width, alignment: .leading)
    }

    static func wrapped(_ text: String, width: CGFloat,
                        fontSize: CGFloat, weight: Font.Weight) -> [String] {
        guard width > 0 else { return [text] }
        // A hair under the slot, like the ellipsis twin: measurement and
        // rendering can round apart.
        let available = width - 1.0
        var lines: [String] = []
        var current = ""
        for word in text.split(separator: " ", omittingEmptySubsequences: true) {
            let candidate = current.isEmpty ? String(word) : current + " " + word
            if OxoEllipsizedRowText.measure(candidate, fontSize: fontSize,
                                            weight: weight) <= available {
                current = candidate
            } else {
                if !current.isEmpty { lines.append(current) }
                // A single word wider than the slot keeps its own line and
                // overflows trailing - does not happen with real copy, and
                // clipping beats an infinite split loop.
                current = String(word)
            }
        }
        if !current.isEmpty { lines.append(current) }
        return lines.isEmpty ? [""] : lines
    }
}

private func oxoShiftPrecisionDragFactor() -> CGFloat {
#if !canImport(UIKit)
    NSEvent.modifierFlags.contains(.shift) ? 8 : 1
#else
    1
#endif
}

private func oxoShiftPrecisionWheelFactor() -> Double {
#if !canImport(UIKit)
    NSEvent.modifierFlags.contains(.shift) ? 6 : 1
#else
    1
#endif
}

private func oxoNormalWheelSlowFactor() -> Double {
#if !canImport(UIKit)
    // Keep Shift-wheel precision exactly as-is; only slow normal wheel.
    NSEvent.modifierFlags.contains(.shift) ? 1 : 2.0
#else
    1
#endif
}

/// Which layer a wheel-driven control lives on: 0 = the panel, 1 = the
/// dialog layer over it. The panel's monitors were installed first and see
/// every scroll in their window bounds even under a dialog, so while a
/// dialog is up (`OxoWheelGate`) layer-0 monitors in that window stand down
/// and layer-1 controls (a dialog's MONITOR bar) keep working.
private struct OxoWheelLayerKey: EnvironmentKey {
    static let defaultValue = 0
}

extension EnvironmentValues {
    var oxoWheelLayer: Int {
        get { self[OxoWheelLayerKey.self] }
        set { self[OxoWheelLayerKey.self] = newValue }
    }
}

#if !canImport(UIKit)
enum OxoMacWheelGate {
    fileprivate static var suppressedWindows = Set<ObjectIdentifier>()

    static func isSuppressed(_ window: NSWindow?) -> Bool {
        window.map { suppressedWindows.contains(ObjectIdentifier($0)) } ?? false
    }
}

/// Invisible; put it in the dialog layer. While `active`, the panel-layer
/// wheel monitors of ITS window let every scroll pass (per window, so an
/// instance's dialog never mutes another instance's knobs).
struct OxoWheelGate: NSViewRepresentable {
    let active: Bool

    final class GateView: NSView {
        var active = false { didSet { sync() } }
        private weak var registered: NSWindow?

        override func hitTest(_ point: NSPoint) -> NSView? { nil }
        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            sync()
        }

        func sync() {
            if let old = registered, old !== window || !active {
                OxoMacWheelGate.suppressedWindows.remove(ObjectIdentifier(old))
                registered = nil
            }
            if active, let window {
                OxoMacWheelGate.suppressedWindows.insert(ObjectIdentifier(window))
                registered = window
            }
        }

        deinit {
            if let old = registered { OxoMacWheelGate.suppressedWindows.remove(ObjectIdentifier(old)) }
        }
    }

    func makeNSView(context: Context) -> GateView {
        let view = GateView(frame: .zero)
        view.active = active
        return view
    }

    func updateNSView(_ view: GateView, context: Context) { view.active = active }
}

@MainActor
private final class MacWheelRouter {
    static let shared = MacWheelRouter()

    final class Target {
        weak var center: OxoTooltipCenter?
        var globalRect: CGRect = .zero
        var layer = 0
        var onWheel: ((NSEvent) -> Bool)?
    }

    private var targets: [ObjectIdentifier: Target] = [:]
    private weak var momentumOwner: Target?
    private var monitor: Any?

    func register(_ target: Target) {
        targets[ObjectIdentifier(target)] = target
        installIfNeeded()
    }

    func unregister(_ target: Target) {
        targets.removeValue(forKey: ObjectIdentifier(target))
        if momentumOwner === target { momentumOwner = nil }
        if targets.isEmpty, let monitor {
            NSEvent.removeMonitor(monitor)
            self.monitor = nil
        }
    }

    private func installIfNeeded() {
        guard monitor == nil else { return }
        monitor = NSEvent.addLocalMonitorForEvents(matching: .scrollWheel) { [weak self] event in
            MainActor.assumeIsolated { self?.handle(event) ?? event }
        }
    }

    private func handle(_ event: NSEvent) -> NSEvent? {
        if !event.momentumPhase.isEmpty {
            guard let owner = momentumOwner,
                  let window = owner.center?.anchor?.window, event.window === window else { return event }
            if owner.layer == 0, OxoMacWheelGate.isSuppressed(window) { return event }
            if event.momentumPhase.contains(.ended) || event.momentumPhase.contains(.cancelled) {
                momentumOwner = nil
            }
            guard let onWheel = owner.onWheel else { return event }
            return onWheel(event) ? nil : event
        }
        momentumOwner = nil
        guard let eventWindow = event.window else { return event }
        let suppressed = OxoMacWheelGate.isSuppressed(eventWindow)
        var cachedPoints: [ObjectIdentifier: CGPoint] = [:]
        var best: Target?
        for target in targets.values {
            guard let center = target.center, center.anchor?.window === eventWindow else { continue }
            if target.layer == 0 && suppressed { continue }
            let cid = ObjectIdentifier(center)
            let pt: CGPoint
            if let existing = cachedPoints[cid] {
                pt = existing
            } else if let computed = center.globalPoint(fromWindow: event.locationInWindow) {
                cachedPoints[cid] = computed
                pt = computed
            } else {
                continue
            }
            guard target.globalRect.width > 0, target.globalRect.height > 0,
                  target.globalRect.contains(pt) else { continue }
            if let cur = best {
                if target.layer > cur.layer
                    || (target.layer == cur.layer && target.globalRect.width * target.globalRect.height < cur.globalRect.width * cur.globalRect.height) {
                    best = target
                }
            } else {
                best = target
            }
        }
        guard let hit = best, let onWheel = hit.onWheel else { return event }
        momentumOwner = hit
        return onWheel(event) ? nil : event
    }
}

private struct MacMouseWheelModifier: ViewModifier {
    let onWheel: (NSEvent) -> Bool
    @State private var target = MacWheelRouter.Target()
    @Environment(\.oxoTooltipCenter) private var center
    @Environment(\.oxoWheelLayer) private var layer

    func body(content: Content) -> some View {
        let _ = {
            target.center = center
            target.layer = layer
            target.onWheel = onWheel
        }()
        content
            .onGeometryChange(for: CGRect.self) { $0.frame(in: .global) } action: { rect in
                target.globalRect = rect
                MacWheelRouter.shared.register(target)
            }
            .onAppear {
                if target.globalRect != .zero { MacWheelRouter.shared.register(target) }
            }
            .onDisappear { MacWheelRouter.shared.unregister(target) }
    }
}

extension View {
    func onMacMouseWheel(_ onWheel: @escaping (NSEvent) -> Bool) -> some View {
        modifier(MacMouseWheelModifier(onWheel: onWheel))
    }
}

extension NSEvent {
    /// The vertical wheel delta in the DEVICE's direction: the plugin ignores
    /// natural scrolling (Live's rule), wheel away / fingers up = positive.
    /// Every custom wheel (values, zooms) reads this; native lists do not.
    var oxoDeviceDeltaY: CGFloat { isDirectionInvertedFromDevice ? -scrollingDeltaY : scrollingDeltaY }
}

/// Wheel points -> whole steps of a `stepCount`-step control, the knobs'
/// throw (Shift = precision); the fractional remainder carries between events.
func oxoWheelSteps(deltaY: CGFloat, stepCount: Int, remainder: inout Double) -> Int {
    let slowFactor = oxoShiftPrecisionWheelFactor() * oxoNormalWheelSlowFactor()
    let stepsPerPoint = Double(stepCount)
        / Double(OxoControlFeel.knobFullRangeTravel * 3)
        / slowFactor
    let rawDelta = Double(deltaY) * stepsPerPoint + remainder
    let wholeSteps = Int(rawDelta.rounded(.towardZero))
    remainder = rawDelta - Double(wholeSteps)
    return wholeSteps
}
#endif

// MARK: - Knob (28.8pt, CSS .knob-dial)

struct OxoKnob: View {
    let label: String
    @Binding var value: Int
    let range: ClosedRange<Int>
    let color: Color
    /// Pointer line on the disc (theme "dial" colour).
    var pointerColor: Color = Color(hex: 0x101012)
    var markerCount: Int = 11
    /// Sequencer control-lane offset in the knob's own units. The dial does
    /// NOT move (the preset value is what the user set); an orange arc from
    /// the dial position to the modulated position shows what the engine is
    /// actually playing. 0 = no modulation, no arc.
    var modulation: Int = 0
    var onInteractionBegan: (() -> Void)? = nil
    /// The readout: every value change, plus the CURRENT value on press and
    /// after a pointer dwell (`oxoHoverReadout`), so a click or a hover shows
    /// the setting without moving it.
    var onValueChanged: ((Int) -> Void)? = nil
    var onDoubleTap: (() -> Void)? = nil
    /// Multi-pad relative editing callbacks (Oxo Drums): when set, drag
    /// deltas / wheel nudges propagate to every selected pad in one undo step.
    var onDragBegan: (() -> Void)? = nil
    var onDragDelta: ((Int) -> Void)? = nil
    var onDragEnded: (() -> Void)? = nil
    var onWheelDelta: ((Int) -> Void)? = nil
    /// Underlined label = the label itself is a button (filter ENV source).
    var labelUnderlined = false

    @Environment(\.oxoTheme) private var theme
    @State private var dragStartValue: Int?
    @State private var dragLastHeight: CGFloat = 0
    @State private var dragOffset: Double = 0
    @State private var wheelRemainder: Double = 0

    private var normalized: Double {
        normalized(for: value)
    }

    private func normalized(for raw: Int) -> Double {
        Double(raw - range.lowerBound) / Double(max(range.count - 1, 1))
    }

    private var modulatedNormalized: Double {
        normalized(for: (value + modulation).clamped(to: range))
    }

    /// Knob travel is -140°...+140° measured from 12 o'clock; SwiftUI arcs
    /// measure from 3 o'clock, hence the -90.
    private static func dialAngle(_ normalized: Double) -> Double {
        -140.0 + 280.0 * normalized - 90.0
    }

    var body: some View {
        VStack(spacing: 8) {
            Text(label)
                .underline(labelUnderlined)
                .font(.system(size: 7.9, weight: .semibold))
                .kerning(0.9)
                .foregroundStyle(theme.color(.knobLabel))
                .fixedSize()
                .frame(height: 10)
            dial
        }
        .frame(width: OxoL.Controls.knobCellSize.width, height: OxoL.Controls.knobCellSize.height)
    }

    private var dial: some View {
        let marks = max(markerCount, 2)
        let angleStep = 280.0 / Double(marks - 1)
        return ZStack {
            // Dot ring over the -140..140 travel, at
            // radius 18 with the ::before scale(1.04) applied.
            ForEach(0..<marks, id: \.self) { i in
                let angle = Angle(degrees: -140.0 + angleStep * Double(i))
                Circle()
                    .fill(theme.color(.knobTicks))
                    .frame(width: 1.04, height: 1.04)
                    .offset(y: -18 * 1.04)
                    .rotationEffect(angle)
            }
            Circle()
                .fill(color)
                .overlay(Circle().strokeBorder(theme.color(.knobRing), lineWidth: 2.4))
                .overlay(Circle().stroke(theme.color(.knobOuterRing), lineWidth: 1).padding(-1))
                .frame(width: 28.8, height: 28.8)
            pointerAndModulation
        }
        .frame(width: 28.8, height: 28.8)
        .contentShape(Circle().scale(1.4))
        .oxoHoverReadout { onValueChanged?(value) }
        .gesture(
            DragGesture(minimumDistance: 0)
                .onChanged { gesture in
                    if dragStartValue == nil {
                        dragStartValue = value
                        dragLastHeight = 0
                        dragOffset = 0
                        onInteractionBegan?()
                        onDragBegan?()
                        onValueChanged?(value)
                    }
                    guard let start = dragStartValue else { return }
                    // Incremental: only the move since the last event is
                    // scaled by the CURRENT precision factor, so pressing or
                    // releasing Shift mid-drag changes the rate, not the
                    // position (rescaling the whole translation jumped).
                    let height = gesture.translation.height
                    let travel = -(height - dragLastHeight)
                        / (OxoControlFeel.knobFullRangeTravel * oxoShiftPrecisionDragFactor())
                    dragLastHeight = height
                    dragOffset += travel * Double(range.count - 1)
                    let next = (start + Int(dragOffset.rounded())).clamped(to: range)
                    if next != value {
                        value = next
                        onDragDelta?(next - start)
                        onValueChanged?(next)
                    }
                }
                .onEnded { _ in
                    if dragStartValue != nil {
                        dragStartValue = nil
                        onDragEnded?()
                    }
                }
        )
        .simultaneousGesture(
            TapGesture(count: 2)
                .onEnded {
                    if dragStartValue != nil {
                        dragStartValue = nil
                        onDragEnded?()
                    }
                    onInteractionBegan?()
                    onDoubleTap?()
                }
        )
#if !canImport(UIKit)
        .onMacMouseWheel { event in
            handleWheel(deltaY: event.oxoDeviceDeltaY)
            return true
        }
#endif
    }

#if !canImport(UIKit)
    private func handleWheel(deltaY: CGFloat) {
        let slowFactor = oxoShiftPrecisionWheelFactor() * oxoNormalWheelSlowFactor()
        let stepsPerPoint = Double(range.count - 1)
            / Double(OxoControlFeel.knobFullRangeTravel * 3)
            / slowFactor
        let rawDelta = Double(deltaY) * stepsPerPoint + wheelRemainder
        let wholeSteps = Int(rawDelta.rounded(.towardZero))
        wheelRemainder = rawDelta - Double(wholeSteps)
        guard wholeSteps != 0 else { return }
        onInteractionBegan?()
        let next = (value + wholeSteps).clamped(to: range)
        if let onWheelDelta {
            if next != value { value = next }
            onWheelDelta(wholeSteps)
            onValueChanged?(next)
            return
        }
        guard next != value else { return }
        value = next
        onValueChanged?(next)
    }
#endif

    /// The dial's pointer line + orange modulation arc in ONE `OxoLayerView`
    /// (`layerCount: 2`): halves the live `NSViewRepresentable` count for knobs
    /// while keeping both on CAShapeLayers (no SwiftUI geometry churn on CC /
    /// 30 Hz ticks).
    private var pointerAndModulation: some View {
        let degrees = -140.0 + 280.0 * normalized
        let pColor = OxoLayerView.cgColor(pointerColor)
        let modulation = self.modulation
        let from = Self.dialAngle(normalized)
        let to = Self.dialAngle(modulatedNormalized)
        let mColor = OxoLayerView.cgColor(theme.color(.knobModulation))
        return OxoLayerView(layerCount: 2) { layers, size in
            let pLayer = layers[0]
            pLayer.frame = CGRect(origin: .zero, size: size)
            pLayer.path = oxoDialPointerPath(size: size, width: 1.6, height: 7.2,
                                             inset: 2.4 + 1.6, degrees: degrees)
            pLayer.fillColor = pColor
            pLayer.strokeColor = nil

            let mLayer = layers[1]
            mLayer.frame = CGRect(origin: .zero, size: size)
            mLayer.isHidden = modulation == 0
            guard modulation != 0 else { return }
            let sign: CGFloat = OxoLayerView.flipsY ? -1 : 1
            let start = sign * CGFloat(min(from, to)) * .pi / 180
            let end = sign * CGFloat(max(from, to)) * .pi / 180
            let path = CGMutablePath()
            path.addArc(center: CGPoint(x: size.width / 2, y: size.height / 2),
                        radius: 18 * 1.04,
                        startAngle: min(start, end), endAngle: max(start, end),
                        clockwise: false)
            mLayer.path = path
            mLayer.fillColor = nil
            mLayer.strokeColor = mColor
            mLayer.lineWidth = 1.6
            mLayer.lineCap = .round
        }
        .frame(width: 28.8, height: 28.8)
        .allowsHitTesting(false)
    }
}

// MARK: - Mini knob (14pt, CSS .mini-knob)

struct OxoMiniKnob: View {
    @Binding var value: Int
    let range: ClosedRange<Int>
    var dimmed = false
    /// Body colour instead of the theme's (Oxo Drums: the FX colours).
    var tint: Color? = nil
    var onInteractionBegan: (() -> Void)? = nil
    var onValueChanged: ((Int) -> Void)? = nil
    var onDoubleTap: (() -> Void)? = nil
    var onDragBegan: (() -> Void)? = nil
    var onDragDelta: ((Int) -> Void)? = nil
    var onDragEnded: (() -> Void)? = nil
    var onWheelDelta: ((Int) -> Void)? = nil

    @Environment(\.oxoTheme) private var theme
    @State private var dragStartValue: Int?
    @State private var dragLastHeight: CGFloat = 0
    @State private var dragOffset: Double = 0
    @State private var wheelRemainder: Double = 0

    private var normalized: Double {
        Double(value - range.lowerBound) / Double(max(range.count - 1, 1))
    }

    var body: some View {
        Circle()
            .fill(tint ?? theme.color(.miniKnobBody))
            .overlay(Circle().strokeBorder(theme.color(.miniKnobBorder), lineWidth: 1))
            .overlay(Circle().strokeBorder(Color(hex: 0x20272D), lineWidth: 1).padding(1))
            // Same padding-box inset as the big knob (1px border here). A
            // CAShapeLayer like the big knob's pointer (see `OxoLayerView`).
            .overlay(pointer)
            .contentShape(Circle().scale(2.0))
            .oxoHoverReadout { onValueChanged?(value) }
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { gesture in
                        if dragStartValue == nil {
                            dragStartValue = value
                            dragLastHeight = 0
                            dragOffset = 0
                            onInteractionBegan?()
                            onDragBegan?()
                            onValueChanged?(value)
                        }
                        guard let start = dragStartValue else { return }
                        // Incremental: only the move since the last event is
                        // scaled by the CURRENT precision factor, so pressing or
                        // releasing Shift mid-drag changes the rate, not the
                        // position (rescaling the whole translation jumped).
                        let height = gesture.translation.height
                        let travel = -(height - dragLastHeight)
                            / (OxoControlFeel.knobFullRangeTravel * oxoShiftPrecisionDragFactor())
                        dragLastHeight = height
                        dragOffset += travel * Double(range.count - 1)
                        let next = (start + Int(dragOffset.rounded())).clamped(to: range)
                        if next != value {
                            value = next
                            onDragDelta?(next - start)
                            onValueChanged?(next)
                        }
                    }
                    .onEnded { _ in
                        if dragStartValue != nil {
                            dragStartValue = nil
                            onDragEnded?()
                        }
                    }
            )
            .simultaneousGesture(
                TapGesture(count: 2)
                    .onEnded {
                        if dragStartValue != nil {
                            dragStartValue = nil
                            onDragEnded?()
                        }
                        onInteractionBegan?()
                        onDoubleTap?()
                    }
            )
#if !canImport(UIKit)
            .onMacMouseWheel { event in
                handleWheel(deltaY: event.oxoDeviceDeltaY)
                return true
            }
#endif
            .oxoLayerOpacity(dimmed ? 0.35 : 1)
    }

    private var pointer: some View {
        let degrees = -140.0 + 280.0 * normalized
        let color = OxoLayerView.cgColor(theme.color(.miniKnobDial))
        return OxoLayerView { layer, size in
            layer.frame = CGRect(origin: .zero, size: size)
            layer.path = oxoDialPointerPath(size: size, width: 1.2, height: 4,
                                            inset: 1 + 1.6, degrees: degrees)
            layer.fillColor = color
            layer.strokeColor = nil
        }
        .allowsHitTesting(false)
    }

#if !canImport(UIKit)
    private func handleWheel(deltaY: CGFloat) {
        let slowFactor = oxoShiftPrecisionWheelFactor() * oxoNormalWheelSlowFactor()
        let stepsPerPoint = Double(range.count - 1)
            / Double(OxoControlFeel.knobFullRangeTravel * 3)
            / slowFactor
        let rawDelta = Double(deltaY) * stepsPerPoint + wheelRemainder
        let wholeSteps = Int(rawDelta.rounded(.towardZero))
        wheelRemainder = rawDelta - Double(wholeSteps)
        guard wholeSteps != 0 else { return }
        onInteractionBegan?()
        let next = (value + wholeSteps).clamped(to: range)
        if let onWheelDelta {
            if next != value { value = next }
            onWheelDelta(wholeSteps)
            onValueChanged?(next)
            return
        }
        guard next != value else { return }
        value = next
        onValueChanged?(next)
    }
#endif
}

// Label sitting above a mini knob (CSS .slider-mini-label).
struct OxoMiniKnobLabel: View {
    let label: String
    var dimmed = false
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        Text(label)
            .font(.system(size: 7.2, weight: .semibold))
            .kerning(0.6)
            .textCase(.uppercase)
            .foregroundStyle(theme.color(.miniKnobLabel))
            .fixedSize()
            .opacity(dimmed ? 0.35 : 1)
    }
}

// MARK: - Horizontal slider (CSS .hslider, permille 0..1000)

// The view is sized to the TRACK rect only; handle and ruler are overlays that
// intentionally draw outside those bounds (like the CSS absolute children), so
// they never influence layout.
struct OxoHSlider: View {
    @Binding var permille: Int
    var dimmed = false
    /// Sequencer control-lane offset in permille. The handle does NOT move; a
    /// fine orange line behind it marks the modulated position (0 = hidden).
    var modulationPermille: Int = 0
    var onInteractionBegan: (() -> Void)? = nil
    var onValueChanged: ((Int) -> Void)? = nil
    @Environment(\.oxoTheme) private var theme
    @State private var isDragging = false
    @State private var dragStartPermille: Int?
    @State private var wheelRemainder: Double = 0

    var body: some View {
        GeometryReader { geo in
            let width = geo.size.width
            RoundedRectangle(cornerRadius: 1)
                .fill(theme.color(.sliderTrack))
                .overlay(RoundedRectangle(cornerRadius: 1).strokeBorder(theme.color(.sliderTrackBorder), lineWidth: 1))
                .overlay(Rectangle().fill(theme.color(.sliderTrackLine)).frame(height: 1))
                .overlay(alignment: .topLeading) { ruler(width: width, trackHeight: geo.size.height) }
                // Behind the handle on purpose: the user's own position stays
                // the readable one, the modulation is a hint next to it.
                .overlay(alignment: .topLeading) { handleAndModulation(width: width, trackHeight: geo.size.height) }
                .oxoLayerOpacity(dimmed ? 0.7 : 1)
                .contentShape(Rectangle().inset(by: -6))
                .oxoHoverReadout { onValueChanged?(permille) }
                .gesture(
                    DragGesture(minimumDistance: 0)
                        .onChanged { gesture in
                            if !isDragging {
                                isDragging = true
                                dragStartPermille = permille
                                onInteractionBegan?()
                                onValueChanged?(permille)
                            }
                            let next: Int
                            if oxoShiftPrecisionDragFactor() > 1, let start = dragStartPermille {
                                let shiftTravel = Double(gesture.translation.width)
                                    / Double(OxoControlFeel.knobFullRangeTravel * 8)
                                next = (start + Int((shiftTravel * 1000).rounded())).clamped(to: 0...1000)
                            } else {
                                let fraction = gesture.location.x / max(width, 1)
                                next = Int((fraction * 1000).rounded()).clamped(to: 0...1000)
                            }
                            if next != permille {
                                permille = next
                                onValueChanged?(next)
                            }
                        }
                        .onEnded { _ in
                            isDragging = false
                            dragStartPermille = nil
                        }
                )
#if !canImport(UIKit)
                .onMacMouseWheel { event in
                    handleWheel(deltaY: event.oxoDeviceDeltaY)
                    return true
                }
#endif
        }
    }

#if !canImport(UIKit)
    private func handleWheel(deltaY: CGFloat) {
        // Match knob feel with a slower throw.
        let slowFactor = oxoShiftPrecisionWheelFactor() * oxoNormalWheelSlowFactor()
        let stepsPerPoint = 1000.0
            / Double(OxoControlFeel.knobFullRangeTravel * 3)
            / slowFactor
        let rawDelta = Double(deltaY) * stepsPerPoint + wheelRemainder
        let wholeSteps = Int(rawDelta.rounded(.towardZero))
        wheelRemainder = rawDelta - Double(wholeSteps)
        guard wholeSteps != 0 else { return }
        onInteractionBegan?()
        let next = (permille + wholeSteps).clamped(to: 0...1000)
        guard next != permille else { return }
        permille = next
        onValueChanged?(next)
    }
#endif

    /// Modulation bar (behind) + horizontal cap (body, border, glowing LED)
    /// in ONE `OxoLayerView` (`layerCount: 4`).
    private func handleAndModulation(width: CGFloat, trackHeight: CGFloat) -> some View {
        let handleW = OxoL.Sliders.handleSize.width
        let handleH = OxoL.Sliders.handleSize.height
        let travel: CGFloat = max(width - handleW, 0)
        let x: CGFloat = CGFloat(permille) / 1000.0 * travel
        let y: CGFloat = (trackHeight - handleH) / 2
        let body = OxoLayerView.cgColor(theme.color(.sliderHandle))
        let border = OxoLayerView.cgColor(theme.color(.sliderHandleBorder))
        let led = OxoLayerView.cgColor(theme.color(.sliderLed))
        let ledOpacity: Float = dimmed ? 0.3 : 1
        let modulation = modulationPermille
        let modulated = (permille + modulation).clamped(to: 0...1000)
        let from = CGFloat(permille) / 1000.0 * travel + handleW / 2
        let to = CGFloat(modulated) / 1000.0 * travel + handleW / 2
        let barHeight: CGFloat = 2
        let modColor = OxoLayerView.cgColor(theme.color(.knobModulation))
        return OxoLayerView(layerCount: 4) { layers, size in
            var t = OxoLayerView.yDownTransform(size)
            for layer in layers { layer.frame = CGRect(origin: .zero, size: size) }
            layers[0].isHidden = modulation == 0
            if modulation != 0 {
                let bar = CGRect(x: min(from, to), y: (trackHeight - barHeight) / 2,
                                 width: abs(to - from), height: barHeight)
                let corner = min(barHeight / 2, bar.width / 2)
                layers[0].path = CGPath(roundedRect: bar, cornerWidth: corner, cornerHeight: corner, transform: &t)
                layers[0].fillColor = modColor
                layers[0].strokeColor = nil
            }
            let cap = CGRect(x: x, y: y, width: handleW, height: handleH)
            layers[1].path = CGPath(roundedRect: cap, cornerWidth: 1, cornerHeight: 1, transform: &t)
            layers[1].fillColor = body
            layers[1].strokeColor = nil
            layers[2].path = CGPath(roundedRect: cap.insetBy(dx: 0.5, dy: 0.5),
                                    cornerWidth: 1, cornerHeight: 1, transform: &t)
            layers[2].fillColor = nil
            layers[2].strokeColor = border
            layers[2].lineWidth = 1
            let stripe = CGRect(x: cap.midX - handleW / 8, y: cap.minY + 1, width: handleW / 4, height: handleH - 2)
            layers[3].path = CGPath(roundedRect: stripe, cornerWidth: 1, cornerHeight: 1, transform: &t)
            layers[3].fillColor = led
            layers[3].strokeColor = nil
            layers[3].opacity = ledOpacity
            layers[3].shadowColor = led
            layers[3].shadowOpacity = 0.3
            layers[3].shadowRadius = 4
            layers[3].shadowOffset = .zero
        }
        .frame(width: width, height: trackHeight)
        .allowsHitTesting(false)
    }

    private func ruler(width: CGFloat, trackHeight: CGFloat) -> some View {
        Canvas { context, size in
            let steps = 20
            for i in 0...steps {
                let x = size.width * CGFloat(i) / CGFloat(steps)
                let major = i % 2 == 0
                let height: CGFloat = major ? size.height : size.height * 0.55
                let opacity = major ? 0.35 : 0.16
                var path = Path()
                path.move(to: CGPoint(x: x, y: 0))
                path.addLine(to: CGPoint(x: x, y: height))
                context.stroke(path, with: .color(theme.color(.sliderRuler).opacity(opacity)), lineWidth: 1)
            }
        }
        .frame(width: max(width - 6.78, 0), height: 6.39)
        .offset(x: 3.4, y: trackHeight + 2.59)
    }

}

// MARK: - Segment display (CSS .seg / .seg-display, vertical drag scrubber)

struct OxoSegDisplay: View {
    @Binding var value: Int
    let range: ClosedRange<Int>
    var big = false
    var onInteractionBegan: (() -> Void)? = nil
    var onValueChanged: ((Int) -> Void)? = nil
    var onDoubleTap: (() -> Void)? = nil

    @Environment(\.oxoTheme) private var theme
    @State private var dragStartValue: Int?
    @State private var wheelRemainder: Double = 0

    /// Extra space between the two digits. Kerning is also applied after the
    /// last digit, so the text is nudged back by half of it to stay centred.
    private var digitSpacing: CGFloat { big ? 1.8 : 1.0 }

    /// RGB scaled by `factor`, alpha untouched (0xRRGGBBAA).
    private static func darkened(_ rgba: UInt32, by factor: Double) -> UInt32 {
        func channel(_ shift: UInt32) -> UInt32 { UInt32(Double((rgba >> shift) & 0xFF) * factor) << shift }
        return channel(24) | channel(16) | channel(8) | (rgba & 0xFF)
    }

    var body: some View {
        let segText = theme.color(.segText)
        // Self-contained: no translucency over the panel, so the display
        // reads the same on a light theme. The theme colour is the centre;
        // the edge falls off to a darker shade of it (alpha kept).
        let segBg = theme.rgba(.segBg)
        ZStack {
            RoundedRectangle(cornerRadius: 1.6)
                .fill(
                    RadialGradient(
                        colors: [Color(rgba: segBg), Color(rgba: Self.darkened(segBg, by: 0.65))],
                        center: UnitPoint(x: 0.5, y: 0.45),
                        startRadius: 0,
                        endRadius: big ? 34 : 20))
                .overlay(RoundedRectangle(cornerRadius: 1.6).strokeBorder(theme.color(.segBorder), lineWidth: 1))
            // Ghost segments + value
            Text("88")
                .foregroundStyle(segText.opacity(0.08))
                .kerning(digitSpacing)
                .offset(x: digitSpacing / 2)
            Text(String(format: "%02d", value))
                .foregroundStyle(segText)
                .shadow(color: segText.opacity(0.42), radius: 2.4)
                .kerning(digitSpacing)
                .offset(x: digitSpacing / 2)
        }
        .font(OxoTheme.segFont(size: big ? 16.6 : 9))
        .contentShape(Rectangle())
        .oxoHoverReadout { onValueChanged?(value) }
        .gesture(
            DragGesture(minimumDistance: 0)
                .onChanged { gesture in
                    if dragStartValue == nil {
                        dragStartValue = value
                        onInteractionBegan?()
                        onValueChanged?(value)
                    }
                    guard let start = dragStartValue, gesture.translation != .zero else { return }
                    let offset = -gesture.translation.height / OxoControlFeel.segTravelPerStep
                    let next = (start + Int(offset.rounded())).clamped(to: range)
                    if next != value {
                        value = next
                        onValueChanged?(next)
                    }
                }
                .onEnded { _ in dragStartValue = nil }
        )
        .simultaneousGesture(
            TapGesture(count: 2)
                .onEnded {
                    dragStartValue = nil
                    onInteractionBegan?()
                    onDoubleTap?()
                }
        )
#if !canImport(UIKit)
        .onMacMouseWheel { event in
            handleWheel(deltaY: event.oxoDeviceDeltaY)
            return true
        }
#endif
    }

#if !canImport(UIKit)
    private func handleWheel(deltaY: CGFloat) {
        let rawDelta = Double(deltaY) / Double(OxoControlFeel.segTravelPerStep * 3) + wheelRemainder
        let wholeSteps = Int(rawDelta.rounded(.towardZero))
        wheelRemainder = rawDelta - Double(wholeSteps)
        guard wholeSteps != 0 else { return }
        onInteractionBegan?()
        let next = (value + wholeSteps).clamped(to: range)
        guard next != value else { return }
        value = next
        onValueChanged?(next)
    }
#endif
}

// MARK: - Pads + LEDs (CSS .pad / .slot-led)

struct OxoPad: View {
    let fill: Color
    let stroke: Color
    var isActive = false
    var activeStroke: Color = .clear
    var isBlinking = false
    let action: () -> Void

    @Environment(\.oxoPixelGrid) private var grid

    var body: some View {
        Group {
            if isBlinking {
                TimelineView(.animation(minimumInterval: 0.275, paused: false)) { context in
                    padButton
                        .opacity(copyBlinkOpacity(at: context.date))
                }
            } else {
                padButton
            }
        }
    }

    private var padButton: some View {
        Button(action: action) {
            RoundedRectangle(cornerRadius: 3.2)
                .fill(fill)
                .overlay(
                    RoundedRectangle(cornerRadius: 3.2)
                        .strokeBorder(
                            isActive ? activeStroke : stroke,
                            lineWidth: oxoSnapStroke(1, grid: grid)))
                .shadow(
                    color: isActive ? Color(red: 210 / 255, green: 199 / 255, blue: 169 / 255).opacity(0.38) : .clear,
                    radius: 1)
        }
        .buttonStyle(.plain)
    }

    private func copyBlinkOpacity(at date: Date) -> Double {
        let period = 0.55
        let phase = date.timeIntervalSinceReferenceDate.truncatingRemainder(dividingBy: period)
        return phase < (period * 0.5) ? 1.0 : 0.46
    }
}

struct OxoLED: View {
    var isOn = false

    var body: some View {
        RoundedRectangle(cornerRadius: isOn ? 1 : 2)
            .fill(isOn ? AnyShapeStyle(ledOnGradient) : AnyShapeStyle(Color(hex: 0x2C0F10)))
            .overlay(RoundedRectangle(cornerRadius: 2).strokeBorder(Color(hex: 0x170809), lineWidth: isOn ? 0 : 1))
            .shadow(color: isOn ? Color(red: 1, green: 70 / 255, blue: 74 / 255).opacity(0.65) : .clear, radius: 2.5)
            .frame(width: 16, height: 4)
            .opacity(isOn ? 1 : 0.7)
    }

    private var ledOnGradient: LinearGradient {
        LinearGradient(colors: [Color(hex: 0xFF6F77), Color(hex: 0xC8292F)], startPoint: .top, endPoint: .bottom)
    }
}

// MARK: - Small buttons

// CSS .ms-btn (MUTE/SOLO)
struct OxoMSButton: View {
    let label: String
    let isActive: Bool
    let activeColor: Color
    var activeBorderColor: Color = Color(hex: 0x0F1012)
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            Text(label)
                .font(.system(size: 8.4, weight: .bold))
                .kerning(0.7)
                .foregroundStyle(isActive ? Color(hex: 0x111111) : OxoTheme.muted)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(isActive ? activeColor : OxoTheme.step)
                .overlay(
                    RoundedRectangle(cornerRadius: 2)
                        .strokeBorder(isActive ? activeBorderColor : OxoTheme.border, lineWidth: 1))
                .clipShape(RoundedRectangle(cornerRadius: 2))
        }
        .buttonStyle(OxoInstantButtonStyle())
    }
}

// CSS .load-btn (COPY/CLEAR/LOAD/SAVE)
struct OxoLoadButton: View {
    let label: String
    let fill: Color
    let stroke: Color
    let textColor: Color
    var enabled = true
    var isArmed = false
    let action: () -> Void

    // Disabled: same dimmed chip as before, but the dark tinted label is
    // replaced by a light gray one so it stays readable through the dimming.
    private static let disabledText = Color(hex: 0x76797D)

    var body: some View {
        Button(action: action) {
            Text(label)
                .font(.system(size: 7.9, weight: .bold))
                .kerning(0.6)
                .lineLimit(1)
                .fixedSize()
                .foregroundStyle(enabled ? textColor : Self.disabledText)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(fill)
                .overlay(
                    RoundedRectangle(cornerRadius: 2.4)
                        .fill(Color.white.opacity(isArmed ? 0.08 : 0)))
                .overlay(RoundedRectangle(cornerRadius: 2.4).strokeBorder(stroke, lineWidth: 1))
                .clipShape(RoundedRectangle(cornerRadius: 2.4))
        }
        .buttonStyle(.plain)
        .opacity(enabled ? 1 : 0.42)
        .disabled(!enabled)
    }
}

// oxo_steps top-bar chip (PillButton/IconButtonLabel visuals)
struct OxoTopBarButton<Content: View>: View {
    let action: () -> Void
    /// ON state: the wave-row buttons' lit pair (`button_lit_bg` / `_text`,
    /// the single-cycle chip's red), border in the same colour.
    var lit = false
    /// OXO DRUMS: lit in the `accent` / `accent_text` pair instead (engine tabs).
    var accentLit = false
    @ViewBuilder let content: Content
    @Environment(\.oxoTheme) private var theme

    private var litBg: OxoThemeColor { accentLit ? .accent : .buttonLitBg }
    private var litText: OxoThemeColor { accentLit ? .accentText : .buttonLitText }

    var body: some View {
        Button(action: action) {
            content
                .foregroundStyle(theme.color(lit ? litText : .topbarButtonText))
                // The label must NOT be individually hit-testable: one flat
                // shape below covers chip + glyph, so a click anywhere in the
                // chip (including exactly on the icon/text pixels) triggers.
                .allowsHitTesting(false)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(theme.color(lit ? litBg : .topbarButtonBg))
                .overlay(
                    RoundedRectangle(cornerRadius: theme.topbarButtonRadius)
                        .strokeBorder(theme.color(lit ? litBg : .topbarButtonBorder), lineWidth: 1))
                .clipShape(RoundedRectangle(cornerRadius: theme.topbarButtonRadius))
                .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
    }
}

// CSS .slider-action-btn (loop mode)
struct OxoSliderActionButton: View {
    let label: String
    let isActiveMode: Bool
    /// Sequencer control-lane override of a DISCRETE control (loop mode): the
    /// label shows what the engine plays, in the modulation colour, while the
    /// preset value stays what the user set. nil = no modulation.
    var modulatedLabel: String? = nil
    let action: () -> Void
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        Button(action: action) {
            // Same state language as the CHORUS / FILTER chips: OFF = dim label.
            Text(modulatedLabel ?? label)
                .font(.system(size: 8.9, weight: .bold))
                .foregroundStyle(modulatedLabel != nil ? theme.color(.knobModulation)
                                 : theme.color(.chipText).opacity(isActiveMode ? 1 : 0.35))
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(theme.color(.chipBg))
                .overlay(
                    RoundedRectangle(cornerRadius: 1.6)
                        .strokeBorder(theme.color(.chipBorder), lineWidth: 1))
                .clipShape(RoundedRectangle(cornerRadius: 1.6))
        }
        // The label IS the state (OFF/FWD/ALT): .plain cross-fades it on every
        // press, which reads as lag on a hardware-style toggle.
        .buttonStyle(OxoInstantButtonStyle())
    }
}

// MARK: - Group label (CSS .panel-group-label: --- LABEL ---)

struct OxoGroupLabel: View {
    let label: String
    /// A clickable title (the ENV / ONE-SHOT switch) reads underlined, like
    /// the filter's ENV source label.
    var underlined = false
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        HStack(spacing: 6.4) {
            line
            Text(label)
                .font(.system(size: 7.2, weight: .semibold))
                .kerning(1.15)
                .underline(underlined)
                .foregroundStyle(theme.color(.groupLabel))
                .fixedSize()
            line
        }
    }

    private var line: some View {
        Rectangle()
            .fill(theme.color(.groupLabel))
            .frame(height: 1)
            .frame(minWidth: 7, maxWidth: .infinity)
    }
}

// MARK: - Audition monitor bar (LOAD dialog header + waveform dialog)

/// MONITOR: listening level of the sample auditions, so a preview can sit
/// under what the user is playing instead of jumping out of the mix. Both
/// dialogs show the same control on the same store value.
///
/// Deliberately quiet: no label, just a track with the dB value read out
/// inside it. The readout is drawn in difference blend so it stays legible
/// over both the filled (light) and empty (dark) halves at any level.
/// Relative drag on both axes — sideways along the track, or vertically with
/// the knobs' up-is-louder feel (a stray click must not throw the level
/// across the track) — wheel with the knobs' slow feel, double-tap restores
/// the -3 dB default.
///
/// Takes a BINDING, like the knobs and sliders: the wheel monitor's closure is
/// only refreshed on hover changes, so a captured value would go stale mid
/// gesture and every tick would spring back to where the scroll started.
struct OxoAuditionMonitorBar: View {
    @Binding var level: Int
    /// Defaults to the waveform dialog's PLAY button width.
    var width: CGFloat = 78
    var height: CGFloat = 16
    /// true when a gesture takes the bar, false when it lets go. Hosts that
    /// auto-hide the bar hold it up for as long as this is true, so it never
    /// fades out under the finger.
    var onInteracting: ((Bool) -> Void)? = nil
    @Environment(\.oxoTheme) private var theme

    @State private var dragStartLevel: Int?
    @State private var dragMoved = false
    @State private var lastTapEndTime: Date?
    @State private var wheelRemainder: Double = 0

    /// Points of horizontal travel for the whole 0...100 range.
    private static let fullRangeTravel: CGFloat = 150

    var body: some View {
        let fraction = CGFloat(level.clamped(to: 0...100)) / 100.0
        return ZStack {
            RoundedRectangle(cornerRadius: 2)
                .fill(Color(hex: 0x0E1013))
                .overlay(alignment: .leading) {
                    RoundedRectangle(cornerRadius: 2)
                        .fill(theme.color(.accent))
                        .frame(width: fraction > 0 ? max(width * fraction, 2) : 0)
                }
                .overlay(
                    RoundedRectangle(cornerRadius: 2)
                        .strokeBorder(Color(red: 99 / 255, green: 109 / 255, blue: 120 / 255).opacity(0.35), lineWidth: 1))

            Text(SampleStore.auditionMonitorLabel(level))
                .font(.system(size: 8.6, weight: .semibold).monospacedDigit())
                .kerning(0.2)
                .lineLimit(1)
                // ONE fixed grey for the whole readout: light enough for the
                // dark empty half, dark enough for the accent-filled half. A
                // blend mode would make the digits change colour mid-drag,
                // which reads as a glitch.
                .foregroundStyle(Color(hex: 0x333436))
        }
        .frame(width: width, height: height)
        // Generous hit area: the bar is small, and in the LOAD header it sits
        // next to the close button.
        .contentShape(Rectangle().inset(by: -6))
        .gesture(
            DragGesture(minimumDistance: 0)
                .onChanged { drag in
                    let start = dragStartLevel ?? level
                    if dragStartLevel == nil {
                        dragStartLevel = start
                        onInteracting?(true)
                    }
                    // Both axes work: sideways along the bar, or the knobs'
                    // up-is-louder vertical throw — whichever the hand does.
                    let travel = drag.translation.width / Self.fullRangeTravel
                        - drag.translation.height / OxoControlFeel.knobFullRangeTravel
                    let steps = Int((travel * 100).rounded())
                    guard steps != 0 else { return }
                    dragMoved = true
                    let next = (start + steps).clamped(to: 0...100)
                    if next != level { level = next }
                }
                .onEnded { _ in
                    dragStartLevel = nil
                    onInteracting?(false)
                    if dragMoved {
                        dragMoved = false
                        lastTapEndTime = nil
                        return
                    }
                    let now = Date()
                    if let lastTapEndTime, now.timeIntervalSince(lastTapEndTime) < 0.35 {
                        self.lastTapEndTime = nil
                        let reset = SampleStore.auditionMonitorDefaultLevel
                        guard level != reset else { return }
                        level = reset
                    } else {
                        lastTapEndTime = now
                    }
                }
        )
#if !canImport(UIKit)
        .onMacMouseWheel { event in
            handleWheel(deltaY: event.oxoDeviceDeltaY)
            return true
        }
#endif
    }

#if !canImport(UIKit)
    /// Same throw as the knobs and the horizontal sliders.
    private func handleWheel(deltaY: CGFloat) {
        let slowFactor = oxoShiftPrecisionWheelFactor() * oxoNormalWheelSlowFactor()
        let stepsPerPoint = 100.0
            / Double(OxoControlFeel.knobFullRangeTravel * 3)
            / slowFactor
        let rawDelta = Double(deltaY) * stepsPerPoint + wheelRemainder
        let wholeSteps = Int(rawDelta.rounded(.towardZero))
        wheelRemainder = rawDelta - Double(wholeSteps)
        guard wholeSteps != 0 else { return }
        let next = (level + wholeSteps).clamped(to: 0...100)
        guard next != level else { return }
        level = next
        // A wheel gesture has no end event: each tick counts as one touch, so
        // an auto-hiding host restarts its countdown from the last tick.
        onInteracting?(true)
        onInteracting?(false)
    }
#endif
}

// MARK: - Utilities

extension Int {
    // Pure math: `nonisolated` so nonisolated helpers can clamp too
    // (SWIFT_DEFAULT_ACTOR_ISOLATION = MainActor would otherwise isolate it).
    nonisolated func clamped(to range: ClosedRange<Int>) -> Int {
        Swift.min(Swift.max(self, range.lowerBound), range.upperBound)
    }
}

// MARK: - Logo

/// The OXO wordmark: the artwork's SVG path (Shared/Resources/oxo_logo.svg,
/// one stroked outline: outer + inner contour of each O and the X polygon)
/// embedded as geometry and stroked in the theme colour, so it is the exact
/// mark at any window zoom with no bitmap. Fills the frame it is given,
/// keeping the artwork's aspect (`OxoLogoMark.aspect`), leading-aligned.
struct OxoLogoMark: View {
    var color: Color = OxoTheme.logo

    // From the SVG: path bounds 0...3032.23 x 0...781.25, stroke 56.14,
    // miter joins. The drawn extent adds half a stroke on every side.
    private static let pathWidth: CGFloat = 3032.23 + letterGap * 2
    private static let pathHeight: CGFloat = 781.25
    private static let strokeWidth: CGFloat = 56.14
    /// Extra tracking between the three letters, in path units (the artwork
    /// sets the X ~94 units from each O; this adds to that).
    private static let letterGap: CGFloat = 120
    static let aspect: CGFloat = (pathWidth + strokeWidth) / (pathHeight + strokeWidth)

    private static let pathData = """
M362.79 781.25 Q252.93 781.25 182.13 766.36 Q111.33 751.46 71.53 711.43 Q31.74 671.39 15.87 596.19 Q0.00 521.00 0.00 400.39 L0.00 380.86 Q0.00 281.25 9.77 213.62 Q19.53 146.00 43.46 103.52 Q67.38 61.04 108.64 38.57 Q149.90 16.11 212.40 8.06 Q274.90 0.00 362.79 0.00 L559.57 0.00 Q647.46 0.00 709.96 8.06 Q772.46 16.11 813.72 38.57 Q854.98 61.04 878.91 103.52 Q902.83 146.00 912.60 213.62 Q922.36 281.25 922.36 380.86 L922.36 400.39 Q922.36 521.00 906.49 596.19 Q890.62 671.39 850.83 711.43 Q811.04 751.46 740.23 766.36 Q669.43 781.25 559.57 781.25 Z M362.79 700.20 L559.57 700.20 Q629.39 700.20 677.25 695.31 Q725.10 690.43 755.13 674.32 Q785.16 658.20 801.03 625.49 Q816.89 592.77 822.75 538.09 Q828.61 483.40 828.61 400.39 L828.61 380.86 Q828.61 294.92 822.75 239.26 Q816.89 183.59 801.03 151.37 Q785.16 119.14 755.13 104.25 Q725.10 89.36 677.25 85.21 Q629.39 81.05 559.57 81.05 L362.79 81.05 Q292.97 81.05 245.12 85.21 Q197.27 89.36 167.24 104.25 Q137.21 119.14 121.34 151.37 Q105.47 183.59 99.61 239.26 Q93.75 294.92 93.75 380.86 L93.75 400.39 Q93.75 483.40 99.61 538.09 Q105.47 592.77 121.34 625.49 Q137.21 658.20 167.24 674.32 Q197.27 690.43 245.12 695.31 Q292.97 700.20 362.79 700.20 Z M1016.11 765.62 L1442.38 370.12 L1047.36 15.62 L1180.18 15.62 L1507.32 309.57 L1824.22 15.62 L1957.03 15.62 L1575.20 370.12 L2016.11 765.62 L1883.30 765.62 L1509.77 430.66 L1148.93 765.62 Z M2472.66 781.25 Q2362.79 781.25 2291.99 766.36 Q2221.19 751.46 2181.40 711.43 Q2141.60 671.39 2125.73 596.19 Q2109.86 521.00 2109.86 400.39 L2109.86 380.86 Q2109.86 281.25 2119.63 213.62 Q2129.39 146.00 2153.32 103.52 Q2177.25 61.04 2218.51 38.57 Q2259.77 16.11 2322.27 8.06 Q2384.77 0.00 2472.66 0.00 L2669.43 0.00 Q2757.32 0.00 2819.82 8.06 Q2882.32 16.11 2923.58 38.57 Q2964.84 61.04 2988.77 103.52 Q3012.70 146.00 3022.46 213.62 Q3032.23 281.25 3032.23 380.86 L3032.23 400.39 Q3032.23 521.00 3016.36 596.19 Q3000.49 671.39 2960.69 711.43 Q2920.90 751.46 2850.10 766.36 Q2779.30 781.25 2669.43 781.25 Z M2472.66 700.20 L2669.43 700.20 Q2739.26 700.20 2787.11 695.31 Q2834.96 690.43 2864.99 674.32 Q2895.02 658.20 2910.89 625.49 Q2926.76 592.77 2932.62 538.09 Q2938.48 483.40 2938.48 400.39 L2938.48 380.86 Q2938.48 294.92 2932.62 239.26 Q2926.76 183.59 2910.89 151.37 Q2895.02 119.14 2864.99 104.25 Q2834.96 89.36 2787.11 85.21 Q2739.26 81.05 2669.43 81.05 L2472.66 81.05 Q2402.83 81.05 2354.98 85.21 Q2307.13 89.36 2277.10 104.25 Q2247.07 119.14 2231.20 151.37 Q2215.33 183.59 2209.47 239.26 Q2203.61 294.92 2203.61 380.86 L2203.61 400.39 Q2203.61 483.40 2209.47 538.09 Q2215.33 592.77 2231.20 625.49 Q2247.07 658.20 2277.10 674.32 Q2307.13 690.43 2354.98 695.31 Q2402.83 700.20 2472.66 700.20 Z
"""

    /// The artwork with the letters spread: each `M` starts a contour; the
    /// contour's letter follows from its first x (O < X < O in the source).
    private static let artwork: Path = {
        var path = Path()
        for contour in pathData.split(separator: "M") where !contour.trimmingCharacters(in: .whitespaces).isEmpty {
            let firstX = Double(contour.trimmingCharacters(in: .whitespaces).split(separator: " ").first ?? "") ?? 0
            let letter: CGFloat = firstX < 1000 ? 0 : (firstX < 2100 ? 1 : 2)
            path.addPath(OxoSvgPath.parse("M" + contour)
                .applying(CGAffineTransform(translationX: letter * letterGap, y: 0)))
        }
        return path
    }()

    var body: some View {
        GeometryReader { geo in
            let drawnHeight = min(geo.size.height, geo.size.width / Self.aspect)
            let scale = drawnHeight / (Self.pathHeight + Self.strokeWidth)
            let transform = CGAffineTransform(translationX: Self.strokeWidth / 2, y: Self.strokeWidth / 2)
                .concatenating(CGAffineTransform(scaleX: scale, y: scale))
            Self.artwork
                .applying(transform)
                .stroke(color, style: StrokeStyle(lineWidth: Self.strokeWidth * scale,
                                                  lineJoin: .miter, miterLimit: 10))
                .frame(width: geo.size.width, height: geo.size.height, alignment: .leading)
        }
    }
}

/// Minimal SVG path-data reader for the wordmark: absolute M / L / Q / Z only
/// (all the artwork uses). Not a general SVG parser.
private enum OxoSvgPath {
    static func parse(_ data: String) -> Path {
        var path = Path()
        var numbers: [CGFloat] = []
        var command: Character = "M"
        func flush() {
            var i = 0
            while i < numbers.count {
                switch command {
                case "M":
                    path.move(to: CGPoint(x: numbers[i], y: numbers[i + 1])); i += 2
                    command = "L" // subsequent pairs after M are implicit lineTo
                case "L":
                    path.addLine(to: CGPoint(x: numbers[i], y: numbers[i + 1])); i += 2
                case "Q":
                    guard i + 3 < numbers.count else { i = numbers.count; break }
                    path.addQuadCurve(to: CGPoint(x: numbers[i + 2], y: numbers[i + 3]),
                                      control: CGPoint(x: numbers[i], y: numbers[i + 1]))
                    i += 4
                default:
                    i = numbers.count
                }
            }
            numbers.removeAll(keepingCapacity: true)
        }
        var token = ""
        func flushToken() {
            if let value = Double(token) { numbers.append(CGFloat(value)) }
            token = ""
        }
        for ch in data {
            switch ch {
            case "M", "L", "Q", "Z":
                flushToken()
                flush()
                if ch == "Z" { path.closeSubpath() } else { command = ch }
            case " ", ",", "\n", "\t":
                flushToken()
            default:
                token.append(ch)
            }
        }
        flushToken()
        flush()
        return path
    }
}
