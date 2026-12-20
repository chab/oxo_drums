//
//  WaveformSamplesView.swift
//  The wave picture: min/max columns, or the interpolated line + sample
//  points once zoomed past one sample per half point. Shared by the panel
//  strip (OxoWaveformDialog) and the audio editor (AudioEditorView); it has
//  no dependency beyond the `drumsHostedZoomScale` environment key.
//

import SwiftUI

struct WaveformSamplesView: View {
    let samples: [Float]
    let startSample: CGFloat
    let endSample: CGFloat
    let gainLinear: CGFloat
    /// Wave colour (alpha included); the interpolated line and the sample
    /// points are drawn dimmer relative to it.
    let color: Color

    @Environment(\.displayScale) private var displayScale
    @Environment(\.drumsHostedZoomScale) private var hostedZoomScale

    // Single crossover, in SCREEN points per sample: below it the min/max columns still
    // have samples to aggregate, above it they would break into specks so the
    // interpolated line takes over. The sample points start fading in at the
    // SAME spacing, so there is never a "line only" zoom band — keep both sides
    // driven by this one value.
    static let sampleLineCrossoverSpacing: Double = 0.5
    // Extra pixels per sample over which the sample points ramp from invisible
    // (at the crossover, where they would merge into the line) to fully drawn.
    static let samplePointRampSpacing: Double = 1.5

    // EXPERIMENT (branch exp/lcd_wave): old-sampler LCD look. The wave is a
    // solid body from the centre line to the signal, quantised to a grid of
    // `lcdCell` pt cells at every zoom. Off = the line + dots / min-max
    // columns below.
    static let lcdLook = false
    static let lcdCell: CGFloat = 2

    // The whole UI is laid out at the design size and scaled by the root's
    // scaleEffect; a Canvas is rasterised at its LAYOUT size, so at 200 % it
    // would be a stretched 100 % bitmap. The canvas is therefore laid out at
    // the SCREEN size and scaled back down: net transform 1, one rasterised
    // pixel per device pixel at every plugin size. Inside the canvas, `size`
    // is in screen points and `displayScale` is the device pixel density.
    var body: some View {
        GeometryReader { geo in
            let s = max(hostedZoomScale, 0.01)
            canvas
                .frame(width: geo.size.width * s, height: geo.size.height * s)
                .scaleEffect(1 / s, anchor: .topLeading)
        }
    }

    private var canvas: some View {
        Canvas { context, size in
            guard !samples.isEmpty else { return }
            if Self.lcdLook {
                drawLcdBody(context: &context, size: size)
                return
            }
            guard let drawing = WaveformDrawing.build(
                samples: samples, startSample: startSample, endSample: endSample,
                gainLinear: gainLinear, size: size, pixelScale: max(displayScale, 1)) else { return }
            context.stroke(Path(drawing.stroke), with: .color(color.opacity(drawing.strokeOpacity)),
                           lineWidth: drawing.strokeWidth)
            if let dots = drawing.dots {
                context.fill(Path(dots), with: .color(color.opacity(drawing.dotsOpacity)))
            }
        }
    }
}

/// The wave picture as CGPaths, shared by the Canvas above and the
/// CAShapeLayer twin below. `size` is the drawing area in the coordinate
/// space the paths are built in, `pixelScale` its device pixels per unit.
enum WaveformDrawing {
    struct Paths {
        var stroke: CGPath
        var strokeWidth: CGFloat
        var strokeOpacity: Double
        var dots: CGPath?
        var dotsOpacity: Double
    }

    static func build(samples: [Float], startSample: CGFloat, endSample: CGFloat, gainLinear: CGFloat,
                      size: CGSize, pixelScale: CGFloat) -> Paths? {
        guard !samples.isEmpty else { return nil }
        // Min/max columns are one DEVICE pixel wide, not one point: a
        // 1 pt column on Retina is two pixels, which halves the horizontal
        // resolution and fattens every peak into a slab.
        let pixel = 1 / pixelScale
        let width = max(Int((size.width * pixelScale).rounded(.down)), 1)
        let totalSamples = samples.count
        let clampedStart = max(0, min(totalSamples - 1, Int(startSample.rounded(.down))))
        let clampedEnd = max(clampedStart + 1, min(totalSamples, Int(endSample.rounded(.up))))
        let visibleCount = clampedEnd - clampedStart
        guard visibleCount > 0 else { return nil }

        let halfHeight = size.height * 0.5
        let path = CGMutablePath()

        // With only a few samples per pixel the min/max columns break up
        // into disconnected specks, so join the samples with a line. That
        // line is interpolated, not measured: it stays dimmer than the real
        // sample points, which are only drawn once they are far enough
        // apart to read as points.
        let span = max(Double(endSample - startSample), 1)
        let scale = Double(size.width) / span
        if scale >= WaveformSamplesView.sampleLineCrossoverSpacing {
            let first = max(0, clampedStart - 1)
            let last = min(totalSamples - 1, clampedEnd)
            var points: [CGPoint] = []
            points.reserveCapacity(last - first + 1)
            for sampleIndex in first...last {
                let value = CGFloat(max(-1, min(1, CGFloat(samples[sampleIndex]) * gainLinear)))
                let point = CGPoint(x: CGFloat((Double(sampleIndex) - Double(startSample)) * scale),
                                    y: halfHeight - value * halfHeight)
                points.append(point)
                if points.count == 1 {
                    path.move(to: point)
                } else {
                    path.addLine(to: point)
                }
            }
            // The line is the only thing drawn right after the crossover,
            // so it keeps the columns' full colour there; it dims as the
            // measured sample points take over.
            let dotRamp = min(max((scale - WaveformSamplesView.sampleLineCrossoverSpacing)
                                  / WaveformSamplesView.samplePointRampSpacing, 0), 1)
            var dots: CGMutablePath?
            if dotRamp > 0 {
                let side = CGFloat(1 + 0.5 * dotRamp)
                let half = side * 0.5
                let d = CGMutablePath()
                for point in points {
                    d.addRect(CGRect(x: point.x - half, y: point.y - half, width: side, height: side))
                }
                dots = d
            }
            return Paths(stroke: path, strokeWidth: 1, strokeOpacity: 1 - 0.6 * dotRamp,
                         dots: dots, dotsOpacity: dotRamp)
        }

        // Each column is stretched to overlap its neighbour's range so
        // fast material never tears into disconnected specks.
        var previousMin: Float = 0
        var previousMax: Float = 0
        for x in 0..<width {
            let t0 = Double(x) / Double(width)
            let t1 = Double(x + 1) / Double(width)
            let s0 = clampedStart + Int((Double(visibleCount) * t0).rounded(.down))
            let s1 = min(clampedEnd, max(s0 + 1, clampedStart + Int((Double(visibleCount) * t1).rounded(.down))))

            var minValue: Float = 1
            var maxValue: Float = -1
            for sampleIndex in s0..<s1 {
                let value = Float(max(-1, min(1, CGFloat(samples[sampleIndex]) * gainLinear)))
                if value < minValue { minValue = value }
                if value > maxValue { maxValue = value }
            }

            var drawMin = minValue
            var drawMax = maxValue
            if x > 0 {
                if drawMin > previousMax { drawMin = previousMax }
                if drawMax < previousMin { drawMax = previousMin }
            }
            previousMin = minValue
            previousMax = maxValue

            let top = halfHeight - CGFloat(drawMax) * halfHeight
            let bottom = halfHeight - CGFloat(drawMin) * halfHeight
            let xPos = (CGFloat(x) + 0.5) * pixel
            path.move(to: CGPoint(x: xPos, y: top))
            path.addLine(to: CGPoint(x: xPos, y: bottom))
        }
        return Paths(stroke: path, strokeWidth: pixel, strokeOpacity: 1, dots: nil, dotsOpacity: 0)
    }
}

/// The wave picture as CAShapeLayers, for the panel strip (see
/// `OxoLayerView`): a trim move by CC / automation must not touch SwiftUI
/// geometry, and the strip's selected-colour copy was a Canvas under a
/// moving `.mask`. Here the mask is a CALayer (`maskX`, points, nil = none)
/// and the paths are rebuilt ONLY when the picture itself changes (samples,
/// viewport, gain, size, scale) — a trim move only re-frames the mask.
/// Rendered at device resolution like the Canvas: paths are built in
/// layout points with device-pixel columns, `contentsScale` follows the
/// screen × hosted zoom.
struct WaveformSamplesLayerView {
    let samples: [Float]
    let startSample: CGFloat
    let endSample: CGFloat
    let gainLinear: CGFloat
    let color: Color
    var maskX: ClosedRange<CGFloat>? = nil

    @Environment(\.displayScale) private var displayScale
    @Environment(\.drumsHostedZoomScale) private var hostedZoomScale

    private var pixelScale: CGFloat { max(displayScale, 1) * max(hostedZoomScale, 0.01) }

    private struct PictureKey: Equatable {
        var base: UnsafeRawPointer?
        var count: Int
        var start: CGFloat
        var end: CGFloat
        var gain: CGFloat
        var size: CGSize
        var pixelScale: CGFloat
    }

    class Host: OxoLayerReadout.PlatformView {
        let group = CALayer()
        let stroke = CAShapeLayer()
        let dots = CAShapeLayer()
        let maskLayer = CALayer()
        var view: WaveformSamplesLayerView?
        private var pictureKey: PictureKey?

        func setUp(in host: CALayer) {
            group.actions = OxoLayerView.noActions
            group.isGeometryFlipped = OxoLayerView.flipsY
            for layer in [stroke, dots] {
                layer.actions = OxoLayerView.noActions
                group.addSublayer(layer)
            }
            stroke.fillColor = nil
            dots.strokeColor = nil
            maskLayer.actions = OxoLayerView.noActions
            maskLayer.backgroundColor = CGColor(gray: 0, alpha: 1)
            host.addSublayer(group)
        }

        func apply(size: CGSize, pixelScale: CGFloat) {
            guard let view else { return }
            CATransaction.begin()
            CATransaction.setDisableActions(true)
            defer { CATransaction.commit() }
            group.frame = CGRect(origin: .zero, size: size)
            for layer in [stroke, dots] {
                layer.frame = group.bounds
                layer.contentsScale = pixelScale
            }
            let key = view.samples.withUnsafeBufferPointer { buffer in
                PictureKey(base: UnsafeRawPointer(buffer.baseAddress), count: buffer.count,
                           start: view.startSample, end: view.endSample, gain: view.gainLinear,
                           size: size, pixelScale: pixelScale)
            }
            let base = OxoLayerView.cgColor(view.color)
            if key != pictureKey {
                pictureKey = key
                let drawing = WaveformDrawing.build(
                    samples: view.samples, startSample: view.startSample, endSample: view.endSample,
                    gainLinear: view.gainLinear, size: size, pixelScale: pixelScale)
                stroke.path = drawing?.stroke
                stroke.lineWidth = drawing?.strokeWidth ?? 1
                stroke.opacity = Float(drawing?.strokeOpacity ?? 1)
                dots.path = drawing?.dots
                dots.opacity = Float(drawing?.dotsOpacity ?? 0)
            }
            stroke.strokeColor = base
            dots.fillColor = base
            if let range = view.maskX {
                maskLayer.frame = CGRect(x: range.lowerBound, y: 0,
                                         width: max(range.upperBound - range.lowerBound, 0), height: size.height)
                if group.mask !== maskLayer { group.mask = maskLayer }
            } else if group.mask != nil {
                group.mask = nil
            }
        }
    }
}

#if canImport(UIKit)
extension WaveformSamplesLayerView: UIViewRepresentable {
    final class UIHost: Host {
        var pixelScale: CGFloat = 2

        override func layoutSubviews() {
            super.layoutSubviews()
            apply(size: bounds.size, pixelScale: pixelScale)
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
        view.view = self
        view.pixelScale = pixelScale
        view.setNeedsLayout()
        view.layoutIfNeeded()
    }
}
#else
extension WaveformSamplesLayerView: NSViewRepresentable {
    final class NSHost: Host {
        var pixelScale: CGFloat = 2

        override func hitTest(_ point: NSPoint) -> NSView? { nil }

        override func layout() {
            super.layout()
            apply(size: bounds.size, pixelScale: pixelScale)
        }
    }

    func makeNSView(context: Context) -> NSHost {
        let view = NSHost()
        view.wantsLayer = true
        view.setUp(in: view.layer!)
        return view
    }

    func updateNSView(_ view: NSHost, context: Context) {
        view.view = self
        view.pixelScale = pixelScale
        view.apply(size: view.bounds.size, pixelScale: pixelScale)
    }
}
#endif

extension WaveformSamplesView {

    /// One filled rect per cell column, from the centre row to the signal's
    /// min / max in that column (aggregated when several samples share the
    /// column, linearly interpolated when the column falls between two), so
    /// the body stays solid and stair-stepped at every zoom.
    private func drawLcdBody(context: inout GraphicsContext, size: CGSize) {
        let cell = Self.lcdCell
        let columns = max(Int((size.width / cell).rounded(.down)), 1)
        let rows = max(Int((size.height / cell).rounded(.down)), 2)
        let centreRow = CGFloat(rows) * 0.5
        let totalSamples = samples.count
        let span = max(Double(endSample - startSample), 1)
        let samplesPerColumn = span / Double(columns)

        func value(at index: Int) -> CGFloat {
            let clamped = max(0, min(totalSamples - 1, index))
            return max(-1, min(1, CGFloat(samples[clamped]) * gainLinear))
        }

        var body = Path()
        for column in 0..<columns {
            let position0 = Double(startSample) + Double(column) * samplesPerColumn
            let position1 = position0 + samplesPerColumn
            let first = Int(position0.rounded(.up))
            let last = Int(position1.rounded(.up)) - 1
            var lo: CGFloat = 0
            var hi: CGFloat = 0
            if first <= last, last >= 0, first < totalSamples {
                lo = 1; hi = -1
                for sampleIndex in max(first, 0)...min(last, totalSamples - 1) {
                    let v = value(at: sampleIndex)
                    lo = min(lo, v); hi = max(hi, v)
                }
            } else {
                let mid = (position0 + position1) * 0.5
                let base = Int(mid.rounded(.down))
                let t = CGFloat(mid - Double(base))
                let v = value(at: base) * (1 - t) + value(at: base + 1) * t
                lo = v; hi = v
            }
            // The body always touches the centre; rows are quantised so the
            // edge is a staircase, never an anti-aliased slope.
            let topRow = min(centreRow, (centreRow - hi * centreRow).rounded(.down))
            let bottomRow = max(centreRow, (centreRow - lo * centreRow).rounded(.up))
            body.addRect(CGRect(x: CGFloat(column) * cell, y: topRow * cell,
                                width: cell, height: max(bottomRow - topRow, 1) * cell))
        }
        context.fill(body, with: .color(color))
    }
}
