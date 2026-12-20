//
//  EqCore.swift
//  EQ — plugin-independent core.
//
//  A 4-band parametric EQ (low shelf, peak, peak, high shelf) the plugin
//  stores in its preset and edits through the full-canvas `EqView`. Like the
//  audio editor, nothing here knows the plugin (no store, no theme enum, no
//  layout table):
//
//    plugin → EQ: `load(settings)`, insert options, the theme colours
//    EQ → plugin: `onSettingsChanged(settings)`, `onInsertChanged`, `onClose()`
//
//  The response maths mirror the engine's RBJ biquads (EngineCore/Eq.hpp /
//  VoiceFilter.hpp BiquadSection) so the drawn curve IS what plays.
//

import Accelerate
import Foundation
import SwiftUI

/// Fixed band types by index.
enum EqBandKind: Equatable {
    case lowShelf, peak, highShelf

    var title: String {
        switch self {
        case .lowShelf: return "low shelf"
        case .peak: return "peak"
        case .highShelf: return "high shelf"
        }
    }
}

/// One band, real units. JSON keys `on`, `freq_hz`, `gain_db`, `q`.
struct EqBand: Codable, Equatable, Hashable {
    var on = false
    var freqHz: Double = 1000
    var gainDb: Double = 0
    var q: Double = EqSettings.shelfDefaultQ

    enum CodingKeys: String, CodingKey {
        case on
        case freqHz = "freq_hz"
        case gainDb = "gain_db"
        case q
    }

    init(on: Bool = false, freqHz: Double = 1000, gainDb: Double = 0, q: Double = EqSettings.shelfDefaultQ) {
        self.on = on
        self.freqHz = freqHz
        self.gainDb = gainDb
        self.q = q
    }

    /// Tolerant: a missing / bad key keeps the default, values are clamped.
    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        on = (try? c.decodeIfPresent(Bool.self, forKey: .on)) ?? false
        freqHz = (try? c.decodeIfPresent(Double.self, forKey: .freqHz)) ?? freqHz
        gainDb = (try? c.decodeIfPresent(Double.self, forKey: .gainDb)) ?? gainDb
        q = (try? c.decodeIfPresent(Double.self, forKey: .q)) ?? q
        clamp()
    }

    mutating func clamp() {
        freqHz = min(max(freqHz, EqSettings.freqRange.lowerBound), EqSettings.freqRange.upperBound)
        gainDb = min(max(gainDb, EqSettings.gainRange.lowerBound), EqSettings.gainRange.upperBound)
        q = min(max(q, EqSettings.qRange.lowerBound), EqSettings.qRange.upperBound)
        if !freqHz.isFinite { freqHz = 1000 }
        if !gainDb.isFinite { gainDb = 0 }
        if !q.isFinite { q = EqSettings.shelfDefaultQ }
    }
}

/// The LOW CUT (engine Eq.hpp): a 36 dB/oct Butterworth highpass before the
/// bands, its own ON and one frequency. JSON keys `on`, `freq_hz`.
struct EqLowCut: Codable, Equatable, Hashable {
    static let defaultFreqHz = 30.0
    /// The engine's three highpass sections (SamplerTypes.hpp kEqLowCutStageQ).
    static let stageQs = [0.5176380902050415, 0.7071067811865476, 1.9318516525781366]

    var on = false
    var freqHz = EqLowCut.defaultFreqHz

    enum CodingKeys: String, CodingKey {
        case on
        case freqHz = "freq_hz"
    }

    init(on: Bool = false, freqHz: Double = EqLowCut.defaultFreqHz) {
        self.on = on
        self.freqHz = freqHz
    }

    /// Tolerant: a missing / bad key keeps the default, the frequency is clamped.
    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        on = (try? c.decodeIfPresent(Bool.self, forKey: .on)) ?? false
        freqHz = (try? c.decodeIfPresent(Double.self, forKey: .freqHz)) ?? Self.defaultFreqHz
        clamp()
    }

    mutating func clamp() {
        if !freqHz.isFinite { freqHz = Self.defaultFreqHz }
        freqHz = min(max(freqHz, EqSettings.freqRange.lowerBound), EqSettings.freqRange.upperBound)
    }
}

/// The whole EQ as stored in a preset: `{"on": bool, "gain_db": number,
/// "lfo_speed": int, "lfo_depth": int, "low_cut": EqLowCut, "bands": [4 x EqBand]}` — `gain_db`
/// is the OUTPUT gain after the bands (make-up for what they took or gave;
/// the drawn curve moves with it). The LFO (engine Eq.hpp): a free-running
/// sine on band `lfoBand`'s frequency, SPEED = Eq.hpp EqLfoSpeedKnobToHz,
/// DEPTH 100 = ±`lfoDepthMaxOctaves` around the knob, 0 = off. Where the EQ
/// sits in the plugin's chain is the plugin's business (see
/// `EqModel.insertOptions`), not part of this object.
struct EqSettings: Codable, Equatable, Hashable {
    static let bandCount = 4
    static let freqRange: ClosedRange<Double> = 20...20000
    static let gainRange: ClosedRange<Double> = -20...20
    static let qRange: ClosedRange<Double> = 0.1...10
    static let outGainRange: ClosedRange<Double> = -12...12
    static let lfoBand = 2
    static let lfoDepthMaxOctaves = 2.0
    static let lfoSpeedDefault = 18
    /// Q conventions (engine SamplerTypes.hpp): a SHELF Q is RBJ's (0.707 =
    /// no resonant bump), a PEAK Q is Pro-Q's = RBJ x sqrt 2 (RBJ = Pro-Q /
    /// sqrt 2), so "Q 1" is the bell users know from there.
    static let shelfDefaultQ = 0.707
    static let peakDefaultQ = 1.0
    static let peakQToRbj = 1 / 2.0.squareRoot()
    static let defaultFreqs: [Double] = [80, 300, 3000, 8000]
    static func defaultQ(of band: Int) -> Double { kind(of: band) == .peak ? peakDefaultQ : shelfDefaultQ }

    var on = false
    var gainDb: Double = 0
    var lfoSpeed = EqSettings.lfoSpeedDefault
    var lfoDepth = 0
    var lowCut = EqLowCut()
    var bands: [EqBand] = EqSettings.defaultBands

    enum CodingKeys: String, CodingKey {
        case on
        case gainDb = "gain_db"
        case lfoSpeed = "lfo_speed"
        case lfoDepth = "lfo_depth"
        case lowCut = "low_cut"
        case bands
    }

    static var defaultBands: [EqBand] {
        (0..<bandCount).map { EqBand(freqHz: defaultFreqs[$0], q: defaultQ(of: $0)) }
    }

    static func kind(of band: Int) -> EqBandKind {
        band <= 0 ? .lowShelf : band >= bandCount - 1 ? .highShelf : .peak
    }

    init() {}

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        on = (try? c.decodeIfPresent(Bool.self, forKey: .on)) ?? false
        gainDb = (try? c.decodeIfPresent(Double.self, forKey: .gainDb)) ?? 0
        lfoSpeed = (try? c.decodeIfPresent(Int.self, forKey: .lfoSpeed)) ?? Self.lfoSpeedDefault
        lfoDepth = (try? c.decodeIfPresent(Int.self, forKey: .lfoDepth)) ?? 0
        lowCut = (try? c.decodeIfPresent(EqLowCut.self, forKey: .lowCut)) ?? EqLowCut()
        clampGain()
        var decoded = (try? c.decodeIfPresent([EqBand].self, forKey: .bands)) ?? []
        let defaults = Self.defaultBands
        if decoded.count > Self.bandCount { decoded.removeLast(decoded.count - Self.bandCount) }
        while decoded.count < Self.bandCount { decoded.append(defaults[decoded.count]) }
        bands = decoded
    }

    mutating func clampGain() {
        if !gainDb.isFinite { gainDb = 0 }
        gainDb = min(max(gainDb, Self.outGainRange.lowerBound), Self.outGainRange.upperBound)
        lfoSpeed = min(max(lfoSpeed, 0), 100)
        lfoDepth = min(max(lfoDepth, 0), 100)
        lowCut.clamp()
    }

    /// Nothing audible: OFF, or every band OFF / at 0 dB and no output gain.
    var isTransparent: Bool {
        !on || (gainDb == 0 && !lowCut.on && bands.allSatisfy { !$0.on || $0.gainDb == 0 })
    }

    /// Band `band`'s frequency as it plays right now: `lfoBand` rides the LFO
    /// (`lfoOctaves` = the engine's current offset), the others are their knob.
    func playingFreqHz(band: Int, lfoOctaves: Double) -> Double {
        let hz = bands[band].freqHz
        guard band == Self.lfoBand, lfoOctaves != 0 else { return hz }
        return min(max(hz * pow(2, lfoOctaves), Self.freqRange.lowerBound), Self.freqRange.upperBound)
    }
}

// MARK: - Response

/// Biquad coefficients + magnitude, the engine's maths verbatim: RBJ's
/// analog prototypes matched to the digital grid the Vicanek way
/// (VoiceFilter.hpp `BiquadSection::SetMatched`) — poles by impulse
/// invariance, zeros fitted to the ANALOG magnitude at DC, the centre and
/// Nyquist, so nothing cramps toward Nyquist.
struct EqBiquad {
    var b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0

    /// Cutoff / centre are clamped to 45 % of the rate like the engine.
    init(kind: EqBandKind, freqHz: Double, gainDb: Double, q: Double, sampleRate: Double) {
        let rate = sampleRate > 0 ? sampleRate : 44100
        let f = min(max(freqHz, 1), rate * 0.45)
        let w0 = 2 * Double.pi * f / rate
        let a = pow(10, gainDb / 40)
        let sqrtA = sqrt(a)
        let q = max(kind == .peak ? q * EqSettings.peakQToRbj : q, 0.01)
        // H(s) = (n2 s^2 + n1 s + n0) / (s^2 + d1 s + d0), s in units of w0.
        let n2: Double, n1: Double, n0: Double, d1: Double, d0: Double
        switch kind {
        case .lowShelf: (n2, n1, n0, d1, d0) = (1, sqrtA / q, a, 1 / (sqrtA * q), 1 / a)
        case .highShelf: (n2, n1, n0, d1, d0) = (a * a, a * sqrtA / q, a, sqrtA / q, a)
        case .peak: (n2, n1, n0, d1, d0) = (1, a / q, 1, 1 / (a * q), 1)
        }
        let sqrtD0 = sqrt(d0)
        let wp = w0 * sqrtD0, zeta = d1 / (2 * sqrtD0)
        let e = exp(-zeta * wp)
        a2 = e * e
        a1 = zeta < 1 ? -2 * e * cos(wp * sqrt(1 - zeta * zeta)) : -2 * e * cosh(wp * sqrt(zeta * zeta - 1))
        let A0 = (1 + a1 + a2) * (1 + a1 + a2), A1 = (1 - a1 + a2) * (1 - a1 + a2), A2 = -4 * a2
        func analogMag2(_ W: Double) -> Double {
            let num = (n0 - n2 * W * W) * (n0 - n2 * W * W) + (n1 * W) * (n1 * W)
            let den = (d0 - W * W) * (d0 - W * W) + (d1 * W) * (d1 * W)
            return num / den
        }
        let phi1 = sin(w0 / 2) * sin(w0 / 2), phi0 = 1 - phi1, phi2 = 4 * phi0 * phi1
        let B0 = A0 * analogMag2(0), B1 = A1 * analogMag2(Double.pi / w0)
        let B2 = (analogMag2(1) * (A0 * phi0 + A1 * phi1 + A2 * phi2) - B0 * phi0 - B1 * phi1) / phi2
        let sqrtB0 = sqrt(B0), sqrtB1 = sqrt(B1)
        let W = 0.5 * (sqrtB0 + sqrtB1)
        b0 = 0.5 * (W + sqrt(max(W * W + B2, 0)))
        b1 = 0.5 * (sqrtB0 - sqrtB1)
        b2 = W - b0
    }

    /// The engine's RBJ highpass (VoiceFilter.hpp `BiquadSection::SetHighpass`):
    /// one of the LOW CUT's sections.
    static func highpass(freqHz: Double, q: Double, sampleRate: Double) -> EqBiquad {
        let rate = sampleRate > 0 ? sampleRate : 44100
        let w0 = 2 * Double.pi * min(max(freqHz, 1), rate * 0.45) / rate
        let cosw0 = cos(w0), alpha = sin(w0) / (2 * max(q, 0.01)), a0 = 1 + alpha
        var biquad = EqBiquad()
        biquad.b0 = (1 + cosw0) / 2 / a0
        biquad.b1 = -(1 + cosw0) / a0
        biquad.b2 = biquad.b0
        biquad.a1 = -2 * cosw0 / a0
        biquad.a2 = (1 - alpha) / a0
        return biquad
    }

    private init() {}

    /// |H(e^jw)| in dB at `hz`.
    func magnitudeDb(at hz: Double, sampleRate: Double) -> Double {
        let w = 2 * Double.pi * hz / sampleRate
        let c1 = cos(w), s1 = sin(w), c2 = cos(2 * w), s2 = sin(2 * w)
        let nr = b0 + b1 * c1 + b2 * c2, ni = b1 * s1 + b2 * s2
        let dr = 1 + a1 * c1 + a2 * c2, di = a1 * s1 + a2 * s2
        let num = nr * nr + ni * ni, den = dr * dr + di * di
        guard num > 0, den > 0 else { return 0 }
        return 10 * log10(num / den)
    }
}

enum EqResponse {
    /// One band's curve in dB (0 when the band is OFF); `lfoOctaves` moves
    /// the LFO band's centre the way the engine plays it.
    static func bandDb(_ settings: EqSettings, band: Int, at hz: Double, sampleRate: Double,
                       lfoOctaves: Double = 0) -> Double {
        let b = settings.bands[band]
        guard b.on, b.gainDb != 0 else { return 0 }
        return EqBiquad(kind: EqSettings.kind(of: band),
                        freqHz: settings.playingFreqHz(band: band, lfoOctaves: lfoOctaves),
                        gainDb: b.gainDb, q: b.q,
                        sampleRate: sampleRate).magnitudeDb(at: hz, sampleRate: sampleRate)
    }

    /// The LOW CUT's curve in dB (0 when OFF): its three sections summed.
    static func lowCutDb(_ settings: EqSettings, at hz: Double, sampleRate: Double) -> Double {
        guard settings.lowCut.on else { return 0 }
        return EqLowCut.stageQs.reduce(0) {
            $0 + EqBiquad.highpass(freqHz: settings.lowCut.freqHz, q: $1, sampleRate: sampleRate)
                .magnitudeDb(at: hz, sampleRate: sampleRate)
        }
    }

    /// The summed curve plus the output gain (EQ OFF = flat).
    static func totalDb(_ settings: EqSettings, at hz: Double, sampleRate: Double, lfoOctaves: Double = 0) -> Double {
        guard settings.on else { return 0 }
        return (0..<EqSettings.bandCount).reduce(settings.gainDb + lowCutDb(settings, at: hz, sampleRate: sampleRate)) {
            $0 + bandDb(settings, band: $1, at: hz, sampleRate: sampleRate, lfoOctaves: lfoOctaves)
        }
    }
}

// MARK: - Grid maths

/// Log frequency axis over `freqRange`, linear dB axis over ±`dbRange`.
struct EqGrid {
    var width: CGFloat
    var height: CGFloat
    var dbRange: Double

    /// Display ranges the dB chip cycles through.
    static let dbRanges: [Double] = [6, 12, 20, 30]
    static let defaultDbRange = 20.0

    private var logMin: Double { log(EqSettings.freqRange.lowerBound) }
    private var logMax: Double { log(EqSettings.freqRange.upperBound) }

    func x(hz: Double) -> CGFloat {
        CGFloat((log(max(hz, 1)) - logMin) / (logMax - logMin)) * width
    }

    func hz(x: CGFloat) -> Double {
        let unit = Double(min(max(x, 0), width) / max(width, 1))
        return exp(logMin + unit * (logMax - logMin))
    }

    func y(db: Double) -> CGFloat {
        CGFloat(0.5 - db / (2 * dbRange)) * height
    }

    func db(y: CGFloat) -> Double {
        (0.5 - Double(y / max(height, 1))) * 2 * dbRange
    }

    /// Frequencies that get a label, then the minor lines (1-2-3-5 ... per decade).
    static let labeledHz: [Double] = [20, 30, 50, 100, 200, 300, 500, 1000, 2000, 3000, 5000, 10000, 20000]
    static var minorHz: [Double] {
        var out: [Double] = []
        for decade in [10.0, 100.0, 1000.0, 10000.0] {
            for m in 2...9 { out.append(decade * Double(m)) }
        }
        return out.filter { EqSettings.freqRange.contains($0) && !labeledHz.contains($0) }
    }

    /// dB lines: every `step` inside the range, 0 excluded (the zero line is
    /// its own colour) and the ±range edges too (half clipped).
    var dbLines: [Double] {
        let step: Double = dbRange <= 6 ? 1 : dbRange <= 12 ? 3 : dbRange <= 20 ? 5 : 10
        var out: [Double] = []
        var v = step
        while v < dbRange - 1e-9 { out.append(v); out.append(-v); v += step }
        return out
    }

    static func label(hz: Double) -> String {
        if hz >= 1000 {
            let k = hz / 1000
            return k == k.rounded() ? "\(Int(k))k" : String(format: "%.1fk", k)
        }
        return "\(Int(hz.rounded()))"
    }

    /// Readout: "82 Hz" / "1.2 kHz" / "12.5 kHz".
    static func readout(hz: Double) -> String {
        if hz >= 10000 { return String(format: "%.1f kHz", hz / 1000) }
        if hz >= 1000 { return String(format: "%.2f kHz", hz / 1000) }
        if hz >= 100 { return "\(Int(hz.rounded())) Hz" }
        return String(format: "%.1f Hz", hz)
    }

    static func readout(db: Double) -> String {
        String(format: "%@%.1f dB", db >= 0 ? "+" : "", db)
    }

    static func readout(q: Double) -> String {
        q >= 10 ? "Q 10" : String(format: "Q %.2f", q)
    }
}

// MARK: - Analyzer

/// Spectrum of the signal before / after the EQ, fed by the host at its
/// poll rate with the newest `fftSize` mono frames of each point
/// (apQualizr-style defaults: 4k resolution, medium decay, 3 dB/oct tilt so
/// pink material reads flat). Time smoothing is per bin: a rise is quick, a
/// fall eases out. `curve(grid:xs:)` resamples the bins onto plot
/// pixels (interpolated where bins are sparse, peak-held where dense).
final class EqAnalyzer {
    enum Point: Int { case input = 0, output = 1 }

    static let fftSize = 4096
    /// Per-bin ballistics, fraction of the distance closed per push (~30 Hz):
    /// a rise takes half, a fall eases out slowly ("med", a touch calmer).
    static let attack: Float = 0.5
    static let release: Float = 0.08
    static let tiltDbPerOctave = 3.0
    /// Display floor (0 dBFS at the top of the plot).
    static let floorDb = 90.0

    private let log2n = vDSP_Length(log2(Double(EqAnalyzer.fftSize)))
    private let setup: FFTSetup
    private let window: [Float]
    private var real = [Float](repeating: 0, count: EqAnalyzer.fftSize / 2)
    private var imag = [Float](repeating: 0, count: EqAnalyzer.fftSize / 2)
    private var windowed = [Float](repeating: 0, count: EqAnalyzer.fftSize)
    private var power = [Float](repeating: 0, count: EqAnalyzer.fftSize / 2)
    /// Smoothed magnitude in dB per bin, per point (bins 1 ..< N/2).
    private(set) var spectrumDb: [[Float]] = Array(repeating: [Float](repeating: -200, count: EqAnalyzer.fftSize / 2), count: 2)
    private(set) var hasData = [false, false]

    init() {
        setup = vDSP_create_fftsetup(log2n, FFTRadix(kFFTRadix2))!
        var w = [Float](repeating: 0, count: EqAnalyzer.fftSize)
        vDSP_hann_window(&w, vDSP_Length(EqAnalyzer.fftSize), Int32(vDSP_HANN_NORM))
        window = w
    }

    deinit { vDSP_destroy_fftsetup(setup) }

    func reset(_ point: Point) {
        spectrumDb[point.rawValue] = [Float](repeating: -200, count: EqAnalyzer.fftSize / 2)
        hasData[point.rawValue] = false
    }

    /// `samples.count` must be `fftSize`.
    func push(_ point: Point, samples: [Float]) {
        let n = EqAnalyzer.fftSize
        guard samples.count == n else { return }
        vDSP_vmul(samples, 1, window, 1, &windowed, 1, vDSP_Length(n))
        let half = n / 2
        real.withUnsafeMutableBufferPointer { re in
            imag.withUnsafeMutableBufferPointer { im in
                var split = DSPSplitComplex(realp: re.baseAddress!, imagp: im.baseAddress!)
                windowed.withUnsafeBufferPointer { src in
                    src.baseAddress!.withMemoryRebound(to: DSPComplex.self, capacity: half) {
                        vDSP_ctoz($0, 2, &split, 1, vDSP_Length(half))
                    }
                }
                vDSP_fft_zrip(setup, &split, 1, log2n, FFTDirection(kFFTDirection_Forward))
                vDSP_zvmags(&split, 1, &power, 1, vDSP_Length(half))
            }
        }
        // zrip scales by 2 and the normalised Hann (x sqrt(8/3)) sums to
        // 0.8165 N: |X| = 0.8165 N for a full-scale sine, power = 2/3 N^2 —
        // one gain so that sine reads 0 dB at its bin.
        let scale = 1 / (Float(n) * Float(n) * 2 / 3)
        var out = spectrumDb[point.rawValue]
        let attack = EqAnalyzer.attack, release = EqAnalyzer.release
        for bin in 1..<half {
            let db = 10 * log10f(max(power[bin] * scale, 1e-20))
            let previous = out[bin]
            out[bin] = previous + (db - previous) * (db >= previous ? attack : release)
        }
        spectrumDb[point.rawValue] = out
        hasData[point.rawValue] = true
    }

    /// dB (tilted) at each plot x, or nil when the point has no data yet.
    func curve(_ point: Point, grid: EqGrid, xs: [CGFloat], sampleRate: Double) -> [Double]? {
        guard hasData[point.rawValue] else { return nil }
        let bins = spectrumDb[point.rawValue]
        let half = EqAnalyzer.fftSize / 2
        let binHz = sampleRate / Double(EqAnalyzer.fftSize)
        var out = [Double](repeating: -EqAnalyzer.floorDb, count: xs.count)
        for (i, x) in xs.enumerated() {
            let hz = grid.hz(x: x)
            let lo = grid.hz(x: x - 1), hi = grid.hz(x: x + 1)
            let b0 = Int(lo / binHz), b1 = Int(hi / binHz)
            var db: Double
            if b1 - b0 >= 2 {
                var peak: Float = -200
                for b in max(b0, 1)...min(b1, half - 1) { peak = max(peak, bins[b]) }
                db = Double(peak)
            } else {
                let position = hz / binHz
                let b = Int(position)
                let t = Float(position - Double(b))
                let a = bins[min(max(b, 1), half - 1)], c = bins[min(max(b + 1, 1), half - 1)]
                db = Double(a + (c - a) * t)
            }
            db += EqAnalyzer.tiltDbPerOctave * log2(max(hz, 1) / 1000)
            out[i] = max(db, -EqAnalyzer.floorDb)
        }
        return out
    }
}

// MARK: - Theme

/// Every colour the EQ paints with, one JSON key each: the plugin's theme
/// file carries them as the nested `eq` object (`EqTheme.jsonKey`), the SAME
/// set for every plugin embedding the EQ. `rawValue` = the JSON key,
/// `defaultValue` = RGBA 0xRRGGBBAA of the built-in look.
enum EqThemeColor: String, CaseIterable {
    // Top bar: power toggle, insert segments, undo / redo / Close, band power buttons
    case topbarBg = "topbar_bg"
    case topbarButtonBg = "topbar_button_bg", topbarButtonBorder = "topbar_button_border"
    case topbarButtonText = "topbar_button_text"
    // Accent: a toggle that is ON (EQ power, a band's power, the selected
    // insert) and any button while held down (bg / text-glyph).
    case accentBg = "accent_bg", accentFg = "accent_fg"
    // Graph: background, frequency / dB grid, their labels, the 0 dB line
    case graphBg = "graph_bg", graphGrid = "graph_grid", graphText = "graph_text", zeroLine = "zero_line"
    // Curves: the summed response (line + wash to 0 dB), the thin per-band curves
    case curve = "curve", curveFill = "curve_fill", bandCurve = "band_curve"
    // Band handles: ON, OFF (dimmed), the one being dragged
    case node = "node", nodeOff = "node_off", nodeActive = "node_active"
    // Readout while dragging (freq / gain / Q), bottom-right of the graph
    case infoText = "info_text"
    // Analyzer washes: the signal before the EQ, after it
    case analyzerIn = "analyzer_in", analyzerOut = "analyzer_out"
    // Band strip under the graph: background, band titles, knobs
    case bandBg = "band_bg", bandTitle = "band_title"
    case knobBody = "knob_body", knobDial = "knob_dial", knobRing = "knob_ring", knobLabel = "knob_label"
    // Band 3's LFO knobs (SPEED / DEPTH): their own body / pointer, same ring
    case lfoKnobBody = "lfo_knob_body", lfoKnobDial = "lfo_knob_dial"

    var jsonKey: String { rawValue }

    var defaultValue: UInt32 {
        switch self {
        case .topbarBg: return 0x101113FF
        case .topbarButtonBg: return 0x101113FF
        case .topbarButtonBorder: return 0x232323FF
        case .topbarButtonText: return 0x6B6B70FF
        case .accentBg: return 0x6B6B70FF
        case .accentFg: return 0x101113FF
        case .graphBg: return 0x090B0DFF
        case .graphGrid: return 0xFFFFFF12
        case .graphText: return 0x8A929EFF
        case .zeroLine: return 0xE0504A80
        case .curve: return 0xFFFFFFFF
        case .curveFill: return 0xFFFFFF1A
        case .bandCurve: return 0x5C84C099
        case .node: return 0xFFFFFFFF
        case .nodeOff: return 0x6B6B70FF
        case .nodeActive: return 0xE0504AFF
        case .infoText: return 0x8A929EB3
        case .analyzerIn: return 0xE0A15E66
        case .analyzerOut: return 0x5C84C080
        case .bandBg: return 0x1D1F27FF
        case .bandTitle: return 0x8A929EFF
        case .knobBody: return 0x6E7179FF
        case .knobDial: return 0x141517FF
        case .knobRing: return 0x000000FF
        case .knobLabel: return 0x8A929EFF
        case .lfoKnobBody: return 0x5C84C0FF
        case .lfoKnobDial: return 0x141517FF
        }
    }
}

/// The EQ's palette (RGBA 0xRRGGBBAA per key; a missing key = its default)
/// plus the button radius the host hands over. `topbarBg`, `graphBg` and
/// `bandBg` are forced OPAQUE — the EQ covers the whole plugin.
struct EqTheme: Equatable {
    static let jsonKey = "eq"

    var colors: [EqThemeColor: UInt32]
    var buttonRadius: CGFloat = 2

    init(colors: [EqThemeColor: UInt32] = [:], buttonRadius: CGFloat = 2) {
        self.colors = colors
        self.buttonRadius = buttonRadius
    }

    func rgba(_ key: EqThemeColor) -> UInt32 { colors[key] ?? key.defaultValue }
    func color(_ key: EqThemeColor) -> Color { AudioEditorTheme.color(rgba: rgba(key)) }
    private func opaque(_ key: EqThemeColor) -> Color { AudioEditorTheme.color(rgba: rgba(key) | 0xFF) }

    /// Lenient decode of the nested `eq` object (see AudioEditorTheme.parse).
    static func parse(object: Any?, fallback: [EqThemeColor: UInt32] = [:])
        -> (colors: [EqThemeColor: UInt32], skipped: [String], recognized: Int) {
        let dict = object as? [String: Any] ?? [:]
        var colors: [EqThemeColor: UInt32] = [:]
        var skipped: [String] = []
        var recognized = 0
        for key in EqThemeColor.allCases {
            if let rgba = AudioEditorTheme.rgba(from: dict[key.jsonKey]) {
                colors[key] = rgba
                recognized += 1
            } else {
                colors[key] = fallback[key] ?? key.defaultValue
                skipped.append("\(jsonKey).\(key.jsonKey)")
            }
        }
        return (colors, skipped, recognized)
    }

    static func exportLines(_ colors: [EqThemeColor: UInt32], indent: String) -> [String] {
        var lines = ["\(indent)\"\(jsonKey)\": {"]
        for key in EqThemeColor.allCases {
            let value = AudioEditorTheme.hexString(rgba: colors[key] ?? key.defaultValue)
            lines.append("\(indent)  \"\(key.jsonKey)\": \"\(value)\",")
        }
        lines[lines.count - 1].removeLast()
        lines.append("\(indent)},")
        return lines
    }

    var topbarBg: Color { opaque(.topbarBg) }
    var topbarButtonBg: Color { color(.topbarButtonBg) }
    var topbarButtonBorder: Color { color(.topbarButtonBorder) }
    var topbarButtonText: Color { color(.topbarButtonText) }
    var accentBg: Color { color(.accentBg) }
    var accentFg: Color { color(.accentFg) }
    var graphBg: Color { opaque(.graphBg) }
    var graphGrid: Color { color(.graphGrid) }
    var graphText: Color { color(.graphText) }
    var zeroLine: Color { color(.zeroLine) }
    var curve: Color { color(.curve) }
    var curveFill: Color { color(.curveFill) }
    var bandCurve: Color { color(.bandCurve) }
    var node: Color { color(.node) }
    var nodeOff: Color { color(.nodeOff) }
    var nodeActive: Color { color(.nodeActive) }
    var infoText: Color { color(.infoText) }
    var analyzerIn: Color { color(.analyzerIn) }
    var analyzerOut: Color { color(.analyzerOut) }
    var bandBg: Color { opaque(.bandBg) }
    var bandTitle: Color { color(.bandTitle) }
    var knobBody: Color { color(.knobBody) }
    var knobDial: Color { color(.knobDial) }
    var knobRing: Color { color(.knobRing) }
    var knobLabel: Color { color(.knobLabel) }
    var lfoKnobBody: Color { color(.lfoKnobBody) }
    var lfoKnobDial: Color { color(.lfoKnobDial) }

    static let standard = EqTheme()
}
