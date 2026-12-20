//
//  AudioEditorSpectral.swift
//  Spectral mode's engine: a gain MASK over time × frequency applied to the
//  STFT of the audio the mode started from (`State.original`), rendered
//  back into the buffer after each stroke — only around the columns the
//  stroke touched. Where the mask is 1 the original samples are copied as
//  they are, so untouched audio stays bit-exact. Plus the spectrogram the
//  view draws (`Analysis`, `image`) and the brush (`Stroke`).
//
//  Grid: columns of `columnFrames` frames (the STFT hop, wider on long
//  files) × `bands` log-spaced bands from `minFrequency` to Nyquist. The
//  STFT: periodic Hann, 75 % overlap (up to 97 % on short files, a smaller
//  window on very short ones: `Geometry`), analysis + synthesis windows
//  (their squares sum to `windowGain`), original phase kept, magnitudes ×
//  the mask (bilinear between columns and bands).
//

import Accelerate
import CoreGraphics
import Foundation

enum AudioEditorSpectral {
    static let bands = 256
    static let minFrequency = 40.0
    /// Long files get wider columns past this many (mask + spectrogram size).
    static let maxColumns = 24_000
    /// Short files get a finer grid (a smaller hop) up to this many columns.
    static let fineColumns = 4096
    /// Short files get a smaller window: at most 1 / this of the file.
    static let windowsPerFile = 6
    /// The accentuator at 100 %.
    static let maxBoostDb = 12.0
    /// The brush's full-strength share of its radius (soft edge beyond).
    static let brushCore = 0.6
    /// Spectrogram colours: black at the floor, white at the ceiling (dBFS
    /// per bin, a full-scale sine = 0).
    static let displayFloorDb: Float = -100
    static let displayCeilingDb: Float = -10

    struct Geometry: Equatable {
        let sampleRate: Int
        let frameCount: Int
        let fftSize: Int
        let hop: Int
        let columnFrames: Int
        let columns: Int

        init(frameCount: Int, sampleRate: Int) {
            self.sampleRate = sampleRate
            self.frameCount = frameCount
            // Short files trade low-end detail for timing: the window at most
            // a sixth of the file, down to a quarter of the usual one.
            let full = sampleRate > 100_000 ? 8192 : sampleRate > 50_000 ? 4096 : 2048
            var size = full
            while size > full / 4, size * AudioEditorSpectral.windowsPerFile > frameCount { size /= 2 }
            fftSize = size
            // The finest grid (up to 32 frames per window) that stays within
            // `fineColumns`; long files: 4 (75 % overlap).
            let overlap = [32, 16, 8].first { (frameCount + size / $0 - 1) / (size / $0) <= AudioEditorSpectral.fineColumns } ?? 4
            hop = size / overlap
            columnFrames = max(hop, (frameCount + AudioEditorSpectral.maxColumns - 1) / AudioEditorSpectral.maxColumns)
            columns = max((frameCount + columnFrames - 1) / columnFrames, 1)
        }

        /// Σ analysis × synthesis window over the overlapping frames (Hann²:
        /// 3/8 per frame of overlap).
        var windowGain: Float { Float(fftSize / hop) * 0.375 }

        var bins: Int { fftSize / 2 + 1 }
        var maxFrequency: Double { Double(sampleRate) / 2 }
        private var octaves: Double { max(log2(maxFrequency / AudioEditorSpectral.minFrequency), 1) }

        /// 0 (`minFrequency` and below) ... bands - 1 (Nyquist), fractional.
        func bandPosition(frequency f: Double) -> Double {
            guard f > AudioEditorSpectral.minFrequency else { return 0 }
            return min(log2(f / AudioEditorSpectral.minFrequency) / octaves, 1) * Double(AudioEditorSpectral.bands - 1)
        }

        func frequency(band p: Double) -> Double {
            AudioEditorSpectral.minFrequency * pow(2, p / Double(AudioEditorSpectral.bands - 1) * octaves)
        }

        /// Column coordinate of a frame: column c's centre is c.
        func column(frame: Double) -> Double { frame / Double(columnFrames) - 0.5 }
    }

    /// Gains per cell, column-major (`column * bands + band`): 0 = silent,
    /// 1 = as recorded, up to +12 dB. Never changed once it is a state's
    /// (undo snapshots share it): a stroke paints a copy.
    final class Mask {
        let columns: Int
        var values: [Float]
        /// Every cell holds this value (nil = mixed).
        fileprivate(set) var uniform: Float?

        init(columns: Int, value: Float) {
            self.columns = columns
            values = [Float](repeating: value, count: columns * AudioEditorSpectral.bands)
            uniform = value
        }

        init(copying other: Mask) {
            columns = other.columns
            values = other.values
            uniform = other.uniform
        }

        var byteCount: Int { values.count * MemoryLayout<Float>.size }

        func updateUniform() {
            guard !values.isEmpty else { uniform = nil; return }
            uniform = vDSP.minimum(values) == vDSP.maximum(values) ? values[0] : nil
        }
    }

    /// One spectral session: the audio the mode started from, its mask, and
    /// the editor's buffer generation the mask was rendered into (out of
    /// step = the audio changed by other means: a new session starts from
    /// it). `id` names the session (its states share the spectrogram).
    struct State {
        let id: Int
        let original: AudioEditorBuffer
        let geometry: Geometry
        var mask: Mask
        var generation: Int

        private static var lastID = 0

        init(original: AudioEditorBuffer, generation: Int) {
            Self.lastID += 1
            id = Self.lastID
            self.original = original
            geometry = Geometry(frameCount: original.frameCount, sampleRate: original.sampleRate)
            mask = Mask(columns: geometry.columns, value: 1)
            self.generation = generation
        }
    }

    // MARK: Brushes

    enum Brush: String {
        case attenuate, accentuate
    }

    /// The highest gain a cell reaches.
    static let maxGain = Float(pow(10, maxBoostDb / 20))

    /// Below this a cell counts as SILENT (-60 dB): an accentuator pass
    /// brings it back to its original level instead of boosting it.
    static let silentGain: Float = 0.001
    /// The attenuator at 100 % on a soft edge (dB stacking needs a finite
    /// level): -96 dB, the core goes to true silence.
    static let floorGain = Float(pow(10, -96.0 / 20))

    /// What one PASS multiplies a cell's gain by at `intensity` % (passes
    /// stack in dB): the attenuator 1 - intensity (10 % = -0.9 dB per pass,
    /// 50 % = -6 dB, 100 % = silence), the accentuator 0 dB → +12 dB.
    static func factor(_ brush: Brush, intensity: Int) -> Float {
        let i = Float(min(max(intensity, 0), 100)) / 100
        switch brush {
        case .attenuate: return 1 - i
        case .accentuate: return pow(10, Float(maxBoostDb) * i / 20)
        }
    }

    /// One pass: "-6.0 dB", "-∞ dB", "+12.0 dB".
    static func levelText(_ brush: Brush, intensity: Int) -> String {
        let g = factor(brush, intensity: intensity)
        guard g > 0 else { return "-∞ dB" }
        let db = 20 * log10(Double(g))
        return abs(db) < 0.05 ? "0 dB" : String(format: "%+.1f dB", db)
    }

    /// One brush stroke: paints a copy of the mask. INCREMENTAL per PASS:
    /// a pass over a cell = the run of consecutive dabs covering it (the
    /// brush resting or wiggling on it stays one pass); each pass
    /// multiplies the cell by `factor` ^ its strongest touch (dB × touch;
    /// at most `maxGain`). Leaving the cell and coming back, in the same
    /// stroke or a new one, applies it again. An accentuator pass over a
    /// SILENT cell brings it back to touch × its original level instead.
    /// Soft edge: full strength up to `brushCore` × the radius, a cosine
    /// fall-off after.
    final class Stroke {
        let base: Mask
        let mask: Mask
        let brush: Brush
        let factor: Float
        /// The strongest touch of the cell's current pass.
        private var coverage: [Float]
        /// The cell's current pass revives it (accentuator on silence).
        private var reviving: [Bool]
        /// The last dab that covered the cell (-2 = none): not the previous
        /// dab = a new pass.
        private var lastDab: [Int32]
        private var dabCount: Int32 = 0
        /// Columns painted so far.
        private(set) var dirty: ClosedRange<Int>?
        /// Columns painted since the last `takePending` (the live preview).
        private(set) var pending: ClosedRange<Int>?
        /// Last dab position (view points), for the dabs in between.
        var lastPoint: CGPoint?

        init(base: Mask, brush: Brush, factor: Float) {
            self.base = base
            mask = Mask(copying: base)
            // Painted from the first dab on: the base's "all one value" must
            // not reach a render of the stroke (a live preview renders it
            // before the release re-measures it; after Clear, the shortcut
            // rendered the painted columns as silence).
            mask.uniform = nil
            self.brush = brush
            self.factor = factor
            coverage = [Float](repeating: 0, count: base.values.count)
            reviving = [Bool](repeating: false, count: base.values.count)
            lastDab = [Int32](repeating: -2, count: base.values.count)
        }

        /// A dab centred on column `cx`, band `by`; radii in cells.
        func dab(column cx: Double, band by: Double, radiusColumns rc: Double, radiusBands rb: Double) {
            let bands = AudioEditorSpectral.bands
            let c0 = max(Int(floor(cx - rc)), 0), c1 = min(Int(ceil(cx + rc)), mask.columns - 1)
            let b0 = max(Int(floor(by - rb)), 0), b1 = min(Int(ceil(by + rb)), bands - 1)
            let n = dabCount
            dabCount += 1
            guard c0 <= c1, b0 <= b1 else { return }
            let accentuate = brush == .accentuate, toSilence = factor == 0
            let logFactor = log(max(factor, AudioEditorSpectral.floorGain))
            let maxGain = AudioEditorSpectral.maxGain, silent = AudioEditorSpectral.silentGain
            var touched = false
            mask.values.withUnsafeMutableBufferPointer { dst in
                coverage.withUnsafeMutableBufferPointer { cov in
                    lastDab.withUnsafeMutableBufferPointer { last in
                        reviving.withUnsafeMutableBufferPointer { revive in
                            for c in c0...c1 {
                                let dc = (Double(c) - cx) / rc
                                for b in b0...b1 {
                                    let db = (Double(b) - by) / rb
                                    let d = (dc * dc + db * db).squareRoot()
                                    guard d < 1 else { continue }
                                    let core = AudioEditorSpectral.brushCore
                                    let w = Float(d <= core ? 1 : 0.5 + 0.5 * cos(.pi * (d - core) / (1 - core)))
                                    let i = c * bands + b
                                    if last[i] != n - 1 {
                                        cov[i] = 0
                                        revive[i] = accentuate && dst[i] < silent
                                    }
                                    last[i] = n
                                    guard w > cov[i] else { continue }
                                    if revive[i] {
                                        dst[i] = max(dst[i], w)
                                    } else {
                                        // Only the part of the touch this pass has
                                        // not given yet: the products make
                                        // factor ^ the strongest touch.
                                        dst[i] = min(dst[i] * exp(logFactor * (w - cov[i])), maxGain)
                                        if toSilence, w >= 1 { dst[i] = 0 }
                                    }
                                    cov[i] = w
                                    touched = true
                                }
                            }
                        }
                    }
                }
            }
            guard touched else { return }
            dirty = dirty.map { min($0.lowerBound, c0)...max($0.upperBound, c1) } ?? c0...c1
            pending = pending.map { min($0.lowerBound, c0)...max($0.upperBound, c1) } ?? c0...c1
        }

        /// The columns painted since the last call (nil = none).
        func takePending() -> ClosedRange<Int>? {
            defer { pending = nil }
            return pending
        }
    }

    // MARK: FFT

    final class FFT {
        let size: Int
        let log2n: vDSP_Length
        let setup: FFTSetup
        /// Periodic Hann.
        let window: [Float]

        init(size: Int) {
            self.size = size
            log2n = vDSP_Length(log2(Double(size)).rounded())
            setup = vDSP_create_fftsetup(log2n, FFTRadix(kFFTRadix2))!
            var w = [Float](repeating: 0, count: size)
            vDSP_hann_window(&w, vDSP_Length(size), Int32(vDSP_HANN_DENORM))
            window = w
        }

        deinit { vDSP_destroy_fftsetup(setup) }
    }

    /// Per-thread work buffers. `frame` = n real samples; the transform is
    /// vDSP's packed real format (DC in real[0], Nyquist in imag[0]).
    private final class Scratch {
        let n: Int
        let frame: UnsafeMutablePointer<Float>
        let real: UnsafeMutablePointer<Float>
        let imag: UnsafeMutablePointer<Float>
        let bins: UnsafeMutablePointer<Float>
        let bandValues: UnsafeMutablePointer<Float>

        init(n: Int) {
            self.n = n
            frame = .allocate(capacity: n)
            real = .allocate(capacity: n / 2)
            imag = .allocate(capacity: n / 2)
            bins = .allocate(capacity: n / 2 + 1)
            bandValues = .allocate(capacity: AudioEditorSpectral.bands)
            frame.initialize(repeating: 0, count: n)
            real.initialize(repeating: 0, count: n / 2)
            imag.initialize(repeating: 0, count: n / 2)
            bins.initialize(repeating: 0, count: n / 2 + 1)
            bandValues.initialize(repeating: 0, count: AudioEditorSpectral.bands)
        }

        deinit {
            frame.deallocate(); real.deallocate(); imag.deallocate(); bins.deallocate(); bandValues.deallocate()
        }

        /// Forward FFT of `frame` (scaled ×2 by vDSP).
        func forward(_ fft: FFT) {
            var split = DSPSplitComplex(realp: real, imagp: imag)
            frame.withMemoryRebound(to: DSPComplex.self, capacity: n / 2) { vDSP_ctoz($0, 2, &split, 1, vDSP_Length(n / 2)) }
            vDSP_fft_zrip(fft.setup, &split, 1, fft.log2n, FFTDirection(FFT_FORWARD))
        }

        /// Inverse into `frame` (forward + inverse = ×2n).
        func inverse(_ fft: FFT) {
            var split = DSPSplitComplex(realp: real, imagp: imag)
            vDSP_fft_zrip(fft.setup, &split, 1, fft.log2n, FFTDirection(FFT_INVERSE))
            frame.withMemoryRebound(to: DSPComplex.self, capacity: n / 2) { vDSP_ztoc(&split, 1, $0, 2, vDSP_Length(n / 2)) }
        }

        /// One channel of `samples` around `start`, windowed (zeros outside
        /// the file).
        func load(_ samples: UnsafeBufferPointer<Float>, channels: Int, channel: Int, frames: Int, start: Int, window: [Float]) {
            for i in 0..<n {
                let f = start + i
                frame[i] = f >= 0 && f < frames ? samples[f * channels + channel] * window[i] : 0
            }
        }
    }

    /// Per bin: the band under it and the weight of the next one.
    private static func binBands(_ g: Geometry) -> [(band: Int, weight: Float)] {
        (0..<g.bins).map { k in
            let p = g.bandPosition(frequency: Double(k) * Double(g.sampleRate) / Double(g.fftSize))
            let i = min(Int(p), bands - 2)
            return (i, Float(p - Double(i)))
        }
    }

    // MARK: Render

    /// `current` (= the original through the previous mask) with the audio
    /// around `columns` rebuilt from the original through `mask`.
    static func render(_ state: State, mask: Mask, columns: ClosedRange<Int>, into current: AudioEditorBuffer) -> AudioEditorBuffer {
        let g = state.geometry, original = state.original
        let n = g.fftSize, hop = g.hop, cf = Double(g.columnFrames), frames = original.frameCount, ch = original.channels
        guard frames > 0, frames == current.frameCount, ch == current.channels, mask.columns == g.columns else { return current }
        func start(_ m: Int) -> Int { m * hop - (n - hop) }
        let lastFrame = (frames + n - 1) / hop - 1
        // Frame m's centre (start + n/2) reads the columns either side of it:
        // the frames whose pair touches `columns` changed.
        let centreShift = Double(n / 2 - hop)
        let lo = columns.lowerBound <= 0 ? 0
            : max(0, Int(ceil(((Double(columns.lowerBound) - 0.5) * cf + centreShift) / Double(hop))))
        let hi = columns.upperBound >= g.columns - 1 ? lastFrame
            : min(lastFrame, Int(ceil(((Double(columns.upperBound) + 1.5) * cf + centreShift) / Double(hop))) - 1)
        guard lo <= hi else { return current }
        // The samples those frames reach, and every frame reaching them.
        let region = max(start(lo), 0)..<min(start(hi) + n, frames)
        let mA = max(0, Int(floor(Double(region.lowerBound - hop) / Double(hop))) + 1)
        let mB = min(lastFrame, Int(ceil(Double(region.upperBound + n - hop) / Double(hop))) - 1)
        let spanLo = start(mA), spanLen = start(mB) + n - spanLo

        func pair(_ m: Int) -> (Int, Int, Float) {
            let u = g.column(frame: Double(start(m) + n / 2))
            guard u > 0 else { return (0, 0, 0) }
            let c = Int(u)
            guard c < g.columns - 1 else { return (g.columns - 1, g.columns - 1, 0) }
            return (c, c + 1, Float(u - Double(c)))
        }
        let bands = Self.bands
        let maskValues = mask.values
        // Columns all 1 (identity) / all 0 (silence), over the ones in play.
        let (cLo, _, _) = pair(mA), (cHiA, cHiB, _) = pair(mB)
        let cHi = max(cHiA, cHiB)
        var ones = [Bool](repeating: false, count: g.columns), zeros = ones
        if let uniform = mask.uniform {
            for c in cLo...cHi { ones[c] = uniform == 1; zeros[c] = uniform == 0 }
        } else {
            maskValues.withUnsafeBufferPointer { v in
                for c in cLo...cHi {
                    let column = UnsafeBufferPointer(rebasing: v[(c * bands)..<((c + 1) * bands)])
                    let lowest = vDSP.minimum(column), highest = vDSP.maximum(column)
                    ones[c] = lowest == 1 && highest == 1
                    zeros[c] = lowest == 0 && highest == 0
                }
            }
        }
        let isOne = ones, isZero = zeros

        let fft = FFT(size: n)
        let window = fft.window
        let synthesis = window.map { $0 / Float(2 * n) }
        let squared = window.map { $0 * $0 }
        let table = binBands(g)
        final class Part {
            var lo = 0, len = 0
            var acc: [Float] = []
            var touched: [Int32] = []
        }
        let count = mB - mA + 1
        let tasks = max(1, min(ProcessInfo.processInfo.activeProcessorCount, count / 16))
        let chunk = (count + tasks - 1) / tasks
        let parts = (0..<tasks).map { _ in Part() }
        original.samples.withUnsafeBufferPointer { x in
            maskValues.withUnsafeBufferPointer { mv in
                DispatchQueue.concurrentPerform(iterations: tasks) { t in
                    let first = mA + t * chunk, last = min(mB, first + chunk - 1)
                    guard first <= last else { return }
                    let part = parts[t]
                    let plo = start(first), plen = start(last) + n - plo
                    var acc = [Float](repeating: 0, count: plen * ch)
                    var touched = [Int32](repeating: 0, count: plen + 1)
                    let s = Scratch(n: n)
                    for m in first...last {
                        let (a, b, w) = pair(m)
                        let one = isOne[a] && (w == 0 || isOne[b]), zero = isZero[a] && (w == 0 || isZero[b])
                        let s0 = start(m), off = s0 - plo
                        if one {
                            for c in 0..<ch {
                                for i in 0..<n {
                                    let f = s0 + i
                                    if f >= 0 && f < frames { acc[c * plen + off + i] += x[f * ch + c] * squared[i] }
                                }
                            }
                            continue
                        }
                        touched[off] += 1
                        touched[off + n] -= 1
                        if zero { continue }
                        for j in 0..<bands {
                            let va = mv[a * bands + j], vb = mv[b * bands + j]
                            s.bandValues[j] = va + (vb - va) * w
                        }
                        for k in 0..<table.count {
                            let (j, t) = table[k]
                            s.bins[k] = s.bandValues[j] + (s.bandValues[j + 1] - s.bandValues[j]) * t
                        }
                        for c in 0..<ch {
                            s.load(x, channels: ch, channel: c, frames: frames, start: s0, window: window)
                            s.forward(fft)
                            s.real[0] *= s.bins[0]
                            s.imag[0] *= s.bins[n / 2]
                            vDSP_vmul(s.real + 1, 1, s.bins + 1, 1, s.real + 1, 1, vDSP_Length(n / 2 - 1))
                            vDSP_vmul(s.imag + 1, 1, s.bins + 1, 1, s.imag + 1, 1, vDSP_Length(n / 2 - 1))
                            s.inverse(fft)
                            for i in 0..<n { acc[c * plen + off + i] += s.frame[i] * synthesis[i] }
                        }
                    }
                    part.lo = plo
                    part.len = plen
                    part.acc = acc
                    part.touched = touched
                }
            }
        }
        var acc = [Float](repeating: 0, count: spanLen * ch)
        var touched = [Int32](repeating: 0, count: spanLen + 1)
        for part in parts where part.len > 0 {
            let off = part.lo - spanLo
            for c in 0..<ch {
                for i in 0..<part.len { acc[c * spanLen + off + i] += part.acc[c * part.len + i] }
            }
            for i in 0...part.len { touched[off + i] += part.touched[i] }
        }
        var out = current.samples
        let windowGain = g.windowGain
        out.withUnsafeMutableBufferPointer { o in
            original.samples.withUnsafeBufferPointer { x in
                var cover: Int32 = 0
                for i in 0..<(region.lowerBound - spanLo) { cover += touched[i] }
                for f in region {
                    let local = f - spanLo
                    cover += touched[local]
                    for c in 0..<ch {
                        o[f * ch + c] = cover > 0 ? acc[c * spanLen + local] / windowGain : x[f * ch + c]
                    }
                }
            }
        }
        return AudioEditorBuffer(samples: out, channels: ch, sampleRate: current.sampleRate)
    }

    // MARK: Spectrogram

    /// The original's level per cell (loudest channel), for drawing.
    final class Analysis {
        let stateID: Int
        let columns: Int
        /// Column-major, 0 = -120 dBFS or less ... 255 = 0 dBFS.
        let levels: [UInt8]

        init(stateID: Int, columns: Int, levels: [UInt8]) {
            self.stateID = stateID
            self.columns = columns
            self.levels = levels
        }

        static func db(_ level: UInt8) -> Float { Float(level) / 255 * 120 - 120 }
    }

    /// One FFT per column, centred on it (off the main thread: a minute of
    /// stereo is ~6000 transforms).
    static func analyze(_ state: State) -> Analysis {
        let g = state.geometry, buffer = state.original
        let n = g.fftSize, ch = buffer.channels, frames = buffer.frameCount, columns = g.columns
        let fft = FFT(size: n)
        let binHz = Double(g.sampleRate) / Double(n)
        // Per band: the bins inside it (max), or where to interpolate when
        // it is narrower than a bin.
        let bandBins: [(lo: Int, hi: Int, at: Double)] = (0..<bands).map { j in
            let below = g.frequency(band: Double(j) - 0.5), above = g.frequency(band: Double(j) + 0.5)
            return (max(Int(ceil(below / binHz)), 0), min(Int(floor(above / binHz)), g.bins - 1),
                    g.frequency(band: Double(j)) / binHz)
        }
        let fullScale = Float(n / 2)
        let tasks = max(1, min(ProcessInfo.processInfo.activeProcessorCount, columns / 32))
        let chunk = (columns + tasks - 1) / tasks
        let levels = [UInt8](unsafeUninitializedCapacity: columns * bands) { out, initialized in
            let base = out.baseAddress!
            buffer.samples.withUnsafeBufferPointer { x in
                DispatchQueue.concurrentPerform(iterations: tasks) { t in
                    let s = Scratch(n: n)
                    let magnitudes = UnsafeMutablePointer<Float>.allocate(capacity: n / 2 + 1)
                    defer { magnitudes.deallocate() }
                    for column in (t * chunk)..<min(columns, (t + 1) * chunk) {
                        let start = Int((Double(column) + 0.5) * Double(g.columnFrames)) - n / 2
                        magnitudes.initialize(repeating: 0, count: n / 2 + 1)
                        for c in 0..<ch {
                            s.load(x, channels: ch, channel: c, frames: frames, start: start, window: fft.window)
                            s.forward(fft)
                            magnitudes[0] = max(magnitudes[0], abs(s.real[0]))
                            magnitudes[n / 2] = max(magnitudes[n / 2], abs(s.imag[0]))
                            for k in 1..<(n / 2) {
                                let re = s.real[k], im = s.imag[k]
                                magnitudes[k] = max(magnitudes[k], (re * re + im * im).squareRoot())
                            }
                        }
                        for j in 0..<bands {
                            let bb = bandBins[j]
                            var v: Float = 0
                            if bb.hi >= bb.lo {
                                for k in bb.lo...bb.hi { v = max(v, magnitudes[k]) }
                            } else {
                                let k = min(Int(bb.at), n / 2 - 1), w = Float(bb.at - Double(k))
                                v = magnitudes[k] + (magnitudes[k + 1] - magnitudes[k]) * w
                            }
                            let db = 20 * log10(max(v / fullScale, 1e-7))
                            base[column * bands + j] = UInt8(min(max((db + 120) / 120 * 255, 0), 255).rounded())
                        }
                    }
                }
            }
            initialized = columns * bands
        }
        return Analysis(stateID: state.id, columns: columns, levels: levels)
    }

    /// Spectrogram colours, dark to light (an "inferno"-like ramp).
    private static let palette: [(UInt8, UInt8, UInt8)] = {
        let stops: [(Float, Float, Float, Float)] = [
            (0, 0, 0, 4), (0.15, 31, 12, 72), (0.3, 85, 15, 109), (0.45, 136, 34, 106), (0.6, 186, 54, 85),
            (0.72, 227, 89, 51), (0.84, 249, 140, 10), (0.93, 249, 201, 50), (1, 252, 255, 164),
        ]
        return (0..<256).map { i in
            let t = Float(i) / 255
            let k = min(stops.lastIndex { $0.0 <= t } ?? 0, stops.count - 2)
            let a = stops[k], b = stops[k + 1], w = (t - a.0) / (b.0 - a.0)
            func mix(_ x: Float, _ y: Float) -> UInt8 { UInt8((x + (y - x) * w).rounded()) }
            return (mix(a.1, b.1), mix(a.2, b.2), mix(a.3, b.3))
        }
    }()

    /// Brightness of the original under a lowered mask: what was taken out
    /// stays visible, to paint it back.
    static let ghostBrightness: Float = 0.3

    /// The view's spectrogram, `width` × `height` pixels (top = Nyquist):
    /// the original's levels through the mask, over a dim ghost of the
    /// original. Zoomed out, a pixel column takes its columns' loudest
    /// level and their mean gain.
    static func image(analysis: Analysis, mask: Mask, geometry g: Geometry, startFrame: Double, frameLength: Double,
                      width: Int, height: Int) -> CGImage? {
        guard width > 0, height > 0, analysis.columns == mask.columns, frameLength > 0 else { return nil }
        let bands = Self.bands, columns = mask.columns, cf = Double(g.columnFrames)
        let floorDb = displayFloorDb, range = displayCeilingDb - displayFloorDb
        let rows: [(Int, Float)] = (0..<height).map { y in
            let p = (1 - (Double(y) + 0.5) / Double(height)) * Double(bands - 1)
            let j = min(max(Int(p), 0), bands - 2)
            return (j, Float(p - Double(j)))
        }
        var pixels = [UInt8](repeating: 255, count: width * height * 4)
        var level = [Float](repeating: 0, count: bands), gainDb = level
        let palette = Self.palette
        let reduces = frameLength / Double(width) >= cf * 1.5
        func index(_ db: Float) -> Int { Int(min(max((db - floorDb) / range, 0), 1) * 255) }
        analysis.levels.withUnsafeBufferPointer { lv in
            mask.values.withUnsafeBufferPointer { mv in
                pixels.withUnsafeMutableBufferPointer { px in
                    for x in 0..<width {
                        let f0 = startFrame + Double(x) * frameLength / Double(width)
                        let f1 = f0 + frameLength / Double(width)
                        let ca = min(max(Int(f0 / cf), 0), columns - 1)
                        let cb = min(max(Int(ceil(f1 / cf)) - 1, ca), columns - 1)
                        if reduces, cb > ca {
                            for j in 0..<bands {
                                var top: UInt8 = 0, sum: Float = 0
                                for c in ca...cb { top = max(top, lv[c * bands + j]); sum += mv[c * bands + j] }
                                level[j] = Analysis.db(top)
                                let m = sum / Float(cb - ca + 1)
                                gainDb[j] = m > 1e-10 ? 20 * log10(m) : -200
                            }
                        } else {
                            let u = g.column(frame: (f0 + f1) / 2)
                            let c0 = min(max(Int(floor(u)), 0), columns - 1), c1 = min(c0 + 1, columns - 1)
                            let w = Float(min(max(u - Double(c0), 0), 1))
                            for j in 0..<bands {
                                let la = Analysis.db(lv[c0 * bands + j]), lb = Analysis.db(lv[c1 * bands + j])
                                level[j] = la + (lb - la) * w
                                let ma = mv[c0 * bands + j], mb = mv[c1 * bands + j]
                                let m = ma + (mb - ma) * w
                                gainDb[j] = m > 1e-10 ? 20 * log10(m) : -200
                            }
                        }
                        for y in 0..<height {
                            let (j, t) = rows[y]
                            let l = level[j] + (level[j + 1] - level[j]) * t
                            let gdb = gainDb[j] + (gainDb[j + 1] - gainDb[j]) * t
                            var color = palette[index(l + gdb)]
                            if gdb < 0 {
                                let ghost = palette[index(l)]
                                color = (max(color.0, UInt8(Float(ghost.0) * ghostBrightness)),
                                         max(color.1, UInt8(Float(ghost.1) * ghostBrightness)),
                                         max(color.2, UInt8(Float(ghost.2) * ghostBrightness)))
                            }
                            let p = (y * width + x) * 4
                            px[p] = color.0
                            px[p + 1] = color.1
                            px[p + 2] = color.2
                        }
                    }
                }
            }
        }
        guard let provider = CGDataProvider(data: Data(pixels) as CFData) else { return nil }
        return CGImage(width: width, height: height, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: width * 4,
                       space: CGColorSpace(name: CGColorSpace.sRGB) ?? CGColorSpaceCreateDeviceRGB(),
                       bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue),
                       provider: provider, decode: nil, shouldInterpolate: true, intent: .defaultIntent)
    }
}
