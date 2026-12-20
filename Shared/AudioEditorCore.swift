//
//  AudioEditorCore.swift
//  Audio editor — plugin-independent core.
//
//  The editor talks to its host through ONE small API (see AudioEditorModel
//  in AudioEditorView.swift); everything in this file is pure data with no
//  dependency on the plugin (no store, no theme enum, no layout table), so
//  the editor can be dropped into another plugin as is:
//
//    plugin → editor: `load(buffer)`, `playheads`, the theme colours
//    editor → plugin: `onAudioChanged(buffer)`, `onClose()`
//

import Accelerate
import Foundation
import SwiftUI

/// The audio the editor works on: interleaved float frames at a fixed rate.
/// Frames are the unit of every position (cursor, selection, playheads).
struct AudioEditorBuffer: Equatable {
    /// Interleaved, `frameCount * channels` values, -1...1 nominal (floats
    /// are never clipped by the editor; the host decides what to do above 0 dB).
    var samples: [Float]
    var channels: Int
    var sampleRate: Int

    init(samples: [Float] = [], channels: Int = 1, sampleRate: Int = 44100) {
        self.samples = samples
        self.channels = max(channels, 1)
        self.sampleRate = max(sampleRate, 1)
    }

    var frameCount: Int { samples.count / channels }
    var isEmpty: Bool { samples.isEmpty }
    var duration: Double { Double(frameCount) / Double(sampleRate) }
    var byteCount: Int { samples.count * MemoryLayout<Float>.size }

    func clampedFrame(_ frame: Int) -> Int { min(max(frame, 0), frameCount) }

    /// Clamps a frame range into the buffer; nil when it ends up empty.
    func clampedRange(_ range: Range<Int>) -> Range<Int>? {
        let lower = clampedFrame(range.lowerBound)
        let upper = clampedFrame(range.upperBound)
        return upper > lower ? lower..<upper : nil
    }
}

/// How an edit moved the frames, so the host can carry its own markers
/// (trim, loop points...) across a length change. `map` follows a frame
/// through the edit: material that survived keeps its position, a frame
/// inside removed material lands on the cut, one outside a trim lands on
/// the nearest end of the new buffer.
enum AudioEditorLengthChange: Equatable {
    /// Same length (gain, fades, silence, mono) — or unknown (undo / redo).
    case none
    case removed(Range<Int>)
    case inserted(at: Int, count: Int)
    case replaced(Range<Int>, withCount: Int)
    /// Only `Range` was kept (trim).
    case kept(Range<Int>)

    var isKnown: Bool { self != .none }

    func map(_ frame: Int, newFrameCount: Int) -> Int {
        let mapped: Int
        switch self {
        case .none:
            mapped = frame
        case .removed(let r):
            mapped = frame <= r.lowerBound ? frame : frame >= r.upperBound ? frame - r.count : r.lowerBound
        case .inserted(let at, let count):
            mapped = frame < at ? frame : frame + count
        case .replaced(let r, let count):
            mapped = frame <= r.lowerBound ? frame : frame >= r.upperBound ? frame - r.count + count : r.lowerBound
        case .kept(let r):
            mapped = frame - r.lowerBound
        }
        return min(max(mapped, 0), newFrameCount)
    }
}

/// Convert to Mono's choice (raw value = the stored preference).
enum AudioEditorMonoSource: String, CaseIterable {
    case left, right, mix

    var title: String {
        switch self {
        case .left: return "Left Channel"
        case .right: return "Right Channel"
        case .mix: return "Mix"
        }
    }
}

/// The plugin's live playheads, drawn over the wave (position in frames of
/// the CURRENT buffer) in the theme's `wave_playhead`. Purely visual; the
/// editor never moves them.
struct AudioEditorPlayhead: Equatable, Identifiable {
    var id: Int
    var frame: Double
}

/// Every colour the editor paints with, one JSON key each: the plugin's theme
/// file carries them as the nested `audio_editor` object (`AudioEditorTheme
/// .jsonKey`), the SAME set for every plugin that embeds the editor, so a
/// theme's editor look travels between them. `rawValue` = the JSON key,
/// `defaultValue` = RGBA 0xRRGGBBAA of the built-in look (a missing key
/// paints like that). Order = export order.
enum AudioEditorThemeColor: String, CaseIterable {
    // Top bar: mode toggle (MIDI capture), undo / redo / Close
    case topbarBg = "topbar_bg"
    case topbarButtonBg = "topbar_button_bg", topbarButtonBorder = "topbar_button_border"
    case topbarButtonText = "topbar_button_text"
    // Top bar: the actions (Cut, Copy, ...) + the dialog steppers / OK
    case topbarActionBg = "topbar_action_bg", topbarActionBorder = "topbar_action_border"
    case topbarActionText = "topbar_action_text"
    // Accent: a mode toggle that is ON (MIDI capture, Loop) and any top-bar
    // button while it is held down (bg / text-glyph). Defaults = the
    // button colours inverted.
    case accentBg = "accent_bg", accentFg = "accent_fg"
    // Time + level rulers
    case rulerBg = "ruler_bg", rulerText = "ruler_text"
    // Waveform: lanes, dB grid lines, selection wash, cursor line, live playheads
    case waveBg = "wave_bg", waveFg = "wave_fg", waveGrid = "wave_grid"
    case waveSelection = "wave_selection", waveCursor = "wave_cursor", wavePlayhead = "wave_playhead"
    // Cursor / Start / End / Length readout, bottom-right of the wave
    case infoText = "info_text"
    // Gain / Normalize / 950 panel
    case dialogBg = "dialog_bg", dialogText = "dialog_text"

    var jsonKey: String { rawValue }

    var defaultValue: UInt32 {
        switch self {
        case .topbarBg: return 0x101113FF
        case .topbarButtonBg: return 0x101113FF
        case .topbarButtonBorder: return 0x232323FF
        case .topbarButtonText: return 0x6B6B70FF
        case .topbarActionBg: return 0x1D1F27FF
        case .topbarActionBorder: return 0x00000000
        case .topbarActionText: return 0x7F8592FF
        case .accentBg: return 0x6B6B70FF
        case .accentFg: return 0x101113FF
        case .rulerBg: return 0x1D1F27FF
        case .rulerText: return 0x8A929EFF
        case .waveBg: return 0x090B0DFF
        case .waveFg: return 0xFFFFFFFF
        case .waveGrid: return 0xFFFFFF12
        case .waveSelection: return 0x5C84C04D
        case .waveCursor: return 0xE0504AFF
        case .wavePlayhead: return 0x969CA647
        case .infoText: return 0x8A929EB3
        case .dialogBg: return 0x101113FF
        case .dialogText: return 0x6B6B70FF
        }
    }
}

/// The editor's palette, built from `AudioEditorThemeColor` values (RGBA
/// 0xRRGGBBAA; a missing key = its default) plus the button radius the host
/// hands over. `topbarBg` and `waveBg` are forced OPAQUE — the editor covers
/// the whole plugin and nothing may show through.
struct AudioEditorTheme: Equatable {
    /// Name of the nested object in a plugin theme file.
    static let jsonKey = "audio_editor"

    var colors: [AudioEditorThemeColor: UInt32]
    /// Corner radius of the top-bar buttons (design points).
    var buttonRadius: CGFloat = 2

    init(colors: [AudioEditorThemeColor: UInt32] = [:], buttonRadius: CGFloat = 2) {
        self.colors = colors
        self.buttonRadius = buttonRadius
    }

    func rgba(_ key: AudioEditorThemeColor) -> UInt32 { colors[key] ?? key.defaultValue }
    func color(_ key: AudioEditorThemeColor) -> Color { Self.color(rgba: rgba(key)) }
    private func opaque(_ key: AudioEditorThemeColor) -> Color { Self.color(rgba: rgba(key) | 0xFF) }

    /// 0xRRGGBBAA → Color (own helper: no dependency on the host's extensions).
    static func color(rgba: UInt32) -> Color {
        Color(red: Double((rgba >> 24) & 0xFF) / 255, green: Double((rgba >> 16) & 0xFF) / 255,
              blue: Double((rgba >> 8) & 0xFF) / 255, opacity: Double(rgba & 0xFF) / 255)
    }

    /// `#rrggbb` / `#rrggbbaa` → 0xRRGGBBAA, nil for anything else.
    static func rgba(from value: Any?) -> UInt32? {
        guard var text = value as? String else { return nil }
        text = text.trimmingCharacters(in: .whitespaces)
        guard text.hasPrefix("#") else { return nil }
        text.removeFirst()
        guard let hex = UInt32(text, radix: 16) else { return nil }
        switch text.count {
        case 6: return hex << 8 | 0xFF
        case 8: return hex
        default: return nil
        }
    }

    /// Short form when opaque.
    static func hexString(rgba: UInt32) -> String {
        rgba & 0xFF == 0xFF ? String(format: "#%06x", rgba >> 8) : String(format: "#%08x", rgba)
    }

    /// Lenient decode of the nested `audio_editor` object: a missing / bad
    /// key falls back to `fallback` (and is reported in `skipped` by JSON
    /// key). `recognized` counts the valid ones.
    static func parse(object: Any?, fallback: [AudioEditorThemeColor: UInt32] = [:])
        -> (colors: [AudioEditorThemeColor: UInt32], skipped: [String], recognized: Int) {
        let dict = object as? [String: Any] ?? [:]
        var colors: [AudioEditorThemeColor: UInt32] = [:]
        var skipped: [String] = []
        var recognized = 0
        for key in AudioEditorThemeColor.allCases {
            if let rgba = rgba(from: dict[key.jsonKey]) {
                colors[key] = rgba
                recognized += 1
            } else {
                colors[key] = fallback[key] ?? key.defaultValue
                skipped.append("\(jsonKey).\(key.jsonKey)")
            }
        }
        return (colors, skipped, recognized)
    }

    /// The nested object's lines for a hand-written JSON export
    /// (`indent` = the key's indentation).
    static func exportLines(_ colors: [AudioEditorThemeColor: UInt32], indent: String) -> [String] {
        var lines = ["\(indent)\"\(jsonKey)\": {"]
        for key in AudioEditorThemeColor.allCases {
            let value = hexString(rgba: colors[key] ?? key.defaultValue)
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
    var topbarActionBg: Color { color(.topbarActionBg) }
    var topbarActionBorder: Color { color(.topbarActionBorder) }
    var topbarActionText: Color { color(.topbarActionText) }
    var accentBg: Color { color(.accentBg) }
    var accentFg: Color { color(.accentFg) }
    var rulerBg: Color { color(.rulerBg) }
    var rulerText: Color { color(.rulerText) }
    var waveBg: Color { opaque(.waveBg) }
    var waveFg: Color { color(.waveFg) }
    var waveGrid: Color { color(.waveGrid) }
    var waveSelection: Color { color(.waveSelection) }
    var waveCursor: Color { color(.waveCursor) }
    var wavePlayhead: Color { color(.wavePlayhead) }
    var infoText: Color { color(.infoText) }
    var dialogBg: Color { color(.dialogBg) }
    var dialogText: Color { color(.dialogText) }

    /// The built-in look (every key at its default).
    static let standard = AudioEditorTheme()
}

// MARK: - Edit operations

/// Pure functions on interleaved buffers. Every range is in FRAMES of the
/// input buffer; the caller (AudioEditorModel) clamps and decides what the
/// selection / cursor become afterwards.
enum AudioEditorOps {
    /// Frames `range` of `buffer` as a new buffer (same channels / rate).
    static func slice(_ buffer: AudioEditorBuffer, _ range: Range<Int>) -> AudioEditorBuffer {
        let c = buffer.channels
        return AudioEditorBuffer(
            samples: Array(buffer.samples[(range.lowerBound * c)..<(range.upperBound * c)]),
            channels: c, sampleRate: buffer.sampleRate)
    }

    /// `buffer` without frames `range`.
    static func removing(_ buffer: AudioEditorBuffer, _ range: Range<Int>) -> AudioEditorBuffer {
        var out = buffer
        let c = buffer.channels
        out.samples.removeSubrange((range.lowerBound * c)..<(range.upperBound * c))
        return out
    }

    /// `clip` inserted before frame `frame`, converted to `buffer`'s channel
    /// count first (mono → both channels, stereo → the average).
    static func inserting(_ buffer: AudioEditorBuffer, _ clip: AudioEditorBuffer, at frame: Int) -> AudioEditorBuffer {
        var out = buffer
        let converted = withChannels(clip, buffer.channels)
        out.samples.insert(contentsOf: converted.samples, at: buffer.clampedFrame(frame) * buffer.channels)
        return out
    }

    /// Only frames `range` kept.
    static func trimmed(_ buffer: AudioEditorBuffer, to range: Range<Int>) -> AudioEditorBuffer {
        slice(buffer, range)
    }

    /// The whole buffer folded to one channel: the first / second channel
    /// alone, or the average of all of them.
    static func mono(_ buffer: AudioEditorBuffer, _ source: AudioEditorMonoSource) -> AudioEditorBuffer {
        let c = buffer.channels
        guard c > 1 else { return buffer }
        let channel: Int
        switch source {
        case .mix: return withChannels(buffer, 1)
        case .left: channel = 0
        case .right: channel = 1
        }
        let samples = (0..<buffer.frameCount).map { buffer.samples[$0 * c + channel] }
        return AudioEditorBuffer(samples: samples, channels: 1, sampleRate: buffer.sampleRate)
    }

    static func withChannels(_ buffer: AudioEditorBuffer, _ channels: Int) -> AudioEditorBuffer {
        let from = buffer.channels
        guard from != channels else { return buffer }
        let frames = buffer.frameCount
        var out = [Float](repeating: 0, count: frames * channels)
        let scale = 1 / Float(from)
        for f in 0..<frames {
            var sum: Float = 0
            for ch in 0..<from { sum += buffer.samples[f * from + ch] }
            let value = sum * scale
            for ch in 0..<channels { out[f * channels + ch] = value }
        }
        return AudioEditorBuffer(samples: out, channels: channels, sampleRate: buffer.sampleRate)
    }

    static func gain(_ buffer: AudioEditorBuffer, _ range: Range<Int>, db: Double) -> AudioEditorBuffer {
        let linear = Float(pow(10, db / 20))
        return mapping(buffer, range) { $0 * linear }
    }

    /// Peak of `range` (absolute, over every channel); 0 for silence.
    static func peak(_ buffer: AudioEditorBuffer, _ range: Range<Int>) -> Float {
        let c = buffer.channels
        var peak: Float = 0
        for value in buffer.samples[(range.lowerBound * c)..<(range.upperBound * c)] {
            peak = max(peak, abs(value))
        }
        return peak
    }

    /// Scales `range` so its peak lands at `maxDb`. Silence is left alone.
    static func normalized(_ buffer: AudioEditorBuffer, _ range: Range<Int>, maxDb: Double) -> AudioEditorBuffer {
        let p = peak(buffer, range)
        guard p > 0 else { return buffer }
        let factor = Float(pow(10, maxDb / 20)) / p
        return mapping(buffer, range) { $0 * factor }
    }

    static func silenced(_ buffer: AudioEditorBuffer, _ range: Range<Int>) -> AudioEditorBuffer {
        mapping(buffer, range) { _ in 0 }
    }

    /// The range's frames in reverse order (channels stay in place).
    static func reversed(_ buffer: AudioEditorBuffer, _ range: Range<Int>) -> AudioEditorBuffer {
        var out = buffer
        let c = buffer.channels
        let lo = range.lowerBound, hi = range.upperBound
        for i in 0..<(range.count / 2) {
            for ch in 0..<c {
                out.samples.swapAt((lo + i) * c + ch, (hi - 1 - i) * c + ch)
            }
        }
        return out
    }

    /// Fades follow a quarter-sine (equal-power) curve: gentle at the loud
    /// end, so a fade-out dies away instead of dropping like a linear ramp,
    /// and still reaches exactly 0 / 1 at the boundaries.
    static func fadeIn(_ buffer: AudioEditorBuffer, _ range: Range<Int>) -> AudioEditorBuffer {
        faded(buffer, range) { t in Float(sin(t * .pi / 2)) }
    }

    static func fadeOut(_ buffer: AudioEditorBuffer, _ range: Range<Int>) -> AudioEditorBuffer {
        faded(buffer, range) { t in Float(cos(t * .pi / 2)) }
    }

    // MARK: Akai S-series cyclic time-stretch ("TS")

    static let stretchTimeRange = 25...400
    static let stretchCycleRange = 50...8000
    static let stretchCycleDefault = 1000
    static let stretchSemitoneRange = -12...12
    static let stretchCentRange = -100...100

    /// Pitch ratio for a semitone + cents pair (both clamped to their knob ranges).
    static func stretchPitchRatio(semitones: Int, cents: Int) -> Double {
        pow(2, (Double(clamp(semitones, stretchSemitoneRange)) + Double(clamp(cents, stretchCentRange)) / 100) / 12)
    }
    /// Splice overlap as a fraction of the cycle: short and linear, so the
    /// seam stays audible (the point of the effect) yet sums to unity.
    static let stretchCrossfadeFraction = 0.25

    /// The S950 / S1000 stretch, reconstructed from what is documented
    /// (nothing official exists — see Roucos & Wilgus SOLA, and the Akai
    /// manuals for the control surface): SOLA WITHOUT the similarity search.
    /// The source is read in fixed `cycle`-frame grains placed on a rigid
    /// output grid (hop = cycle − overlap); the source start of each grain
    /// advances by hop / timeFactor, so cycles get repeated (stretch) or
    /// dropped (compress) and the periodic splice at fs / hop IS the metallic
    /// flutter — Akai's D-TIME: long cycles tremolo, short ones ring. Pitch
    /// is a resampled (linear) read inside each grain, independent of the
    /// length, like Akaizer's TRANSPOSE. Every channel shares the schedule.
    static func timeStretched(_ buffer: AudioEditorBuffer, _ range: Range<Int>,
                              timePercent: Int, cycle: Int, semitones: Int, cents: Int = 0) -> AudioEditorBuffer {
        let c = buffer.channels
        let inFrames = range.count
        guard inFrames > 1 else { return buffer }
        let factor = Double(clamp(timePercent, stretchTimeRange)) / 100
        let pitch = stretchPitchRatio(semitones: semitones, cents: cents)
        let cycleFrames = max(min(clamp(cycle, stretchCycleRange), inFrames), 8)
        let overlap = max(1, min(Int((Double(cycleFrames) * stretchCrossfadeFraction).rounded()), cycleFrames / 2))
        let hop = cycleFrames - overlap
        let outFrames = max(1, Int((Double(inFrames) * factor).rounded()))
        var out = [Float](repeating: 0, count: outFrames * c)
        let source = Array(buffer.samples[(range.lowerBound * c)..<(range.upperBound * c)])

        func read(_ position: Double, _ ch: Int) -> Float {
            guard position >= 0, position < Double(inFrames - 1) else { return 0 }
            let i0 = Int(position)
            let frac = Float(position - Double(i0))
            return source[i0 * c + ch] * (1 - frac) + source[(i0 + 1) * c + ch] * frac
        }

        var cycleStart = 0.0
        var outPos = 0
        while outPos < outFrames && cycleStart < Double(inFrames) {
            for n in 0..<cycleFrames {
                let o = outPos + n
                guard o < outFrames else { break }
                // Complementary linear splice: fade-out + fade-in sum to 1
                // (the first grain has nothing to splice into: no fade-in).
                var w: Float = 1
                if n < overlap, outPos > 0 {
                    w = (Float(n) + 0.5) / Float(overlap)
                } else if n >= cycleFrames - overlap {
                    w = (Float(overlap - (n - (cycleFrames - overlap))) - 0.5) / Float(overlap)
                }
                let position = cycleStart + Double(n) * pitch
                for ch in 0..<c { out[o * c + ch] += read(position, ch) * w }
            }
            outPos += hop
            cycleStart += Double(hop) / factor
        }
        var result = buffer
        result.samples.replaceSubrange((range.lowerBound * c)..<(range.upperBound * c), with: out)
        return result
    }

    // MARK: Clean time-stretch / pitch-shift ("TS" mode Clean)

    /// WSOLA window (Roucos & Wilgus SOLA WITH the similarity search the
    /// 950 skipped): 40 ms grains, 50 % Hann overlap-add, the source start
    /// of every grain searched ±10 ms around its nominal position for the
    /// best waveform match with the natural continuation of the previous
    /// grain, so periods line up and nothing flutters. Transients stay
    /// sharp (no spectral smearing); dense polyphonic material can get a
    /// little phasy at extreme ratios — the classic trade-off vs a vocoder.
    static let cleanStretchWindowSeconds = 0.040
    static let cleanStretchSearchSeconds = 0.010

    /// Pitch and length independent: the range is first resampled by
    /// 2^(st / 12) (Hermite — the pitch, its length changes with it), then
    /// WSOLA brings the result to `timePercent` of the ORIGINAL length.
    /// Identity at 100 % / 0 st. Every channel shares the grain schedule
    /// (searched on the mono mix) so the stereo image holds.
    static func cleanStretched(_ buffer: AudioEditorBuffer, _ range: Range<Int>,
                               timePercent: Int, semitones: Int, cents: Int = 0) -> AudioEditorBuffer {
        let c = buffer.channels
        let inFrames = range.count
        let factor = Double(clamp(timePercent, stretchTimeRange)) / 100
        let rate = stretchPitchRatio(semitones: semitones, cents: cents)
        guard inFrames > 1, factor != 1 || rate != 1 else { return buffer }

        var lanes: [[Float]] = (0..<c).map { ch in
            (0..<inFrames).map { buffer.samples[(range.lowerBound + $0) * c + ch] }
        }
        if rate != 1 { lanes = lanes.map { resampled($0, rate: rate) } }
        let outFrames = max(1, Int((Double(inFrames) * factor).rounded()))
        let stretched = lanes[0].count == outFrames ? lanes : wsola(lanes, outFrames: outFrames, sampleRate: buffer.sampleRate)

        var out = [Float](repeating: 0, count: outFrames * c)
        for ch in 0..<c {
            for f in 0..<outFrames { out[f * c + ch] = stretched[ch][f] }
        }
        var result = buffer
        result.samples.replaceSubrange((range.lowerBound * c)..<(range.upperBound * c), with: out)
        return result
    }

    /// 4-point Hermite resample at `rate` source frames per output frame
    /// (rate 2 = an octave up, half the length).
    static func resampled(_ lane: [Float], rate: Double) -> [Float] {
        let n = lane.count
        guard n > 1, rate > 0 else { return lane }
        let m = max(1, Int((Double(n) / rate).rounded()))
        func at(_ i: Int) -> Float { lane[min(max(i, 0), n - 1)] }
        return (0..<m).map { k in
            let p = Double(k) * rate
            let i1 = Int(p)
            let t = Float(p - Double(i1))
            let x0 = at(i1 - 1), x1 = at(i1), x2 = at(i1 + 1), x3 = at(i1 + 2)
            let c1 = 0.5 * (x2 - x0)
            let c2 = x0 - 2.5 * x1 + 2 * x2 - 0.5 * x3
            let c3 = 1.5 * (x1 - x2) + 0.5 * (x3 - x0)
            return ((c3 * t + c2) * t + c1) * t + x1
        }
    }

    /// WSOLA of `lanes` (equal length) to `outFrames`. The grain search runs
    /// on the mono mix with vDSP dot products, coarse (step 4) then fine.
    static func wsola(_ lanes: [[Float]], outFrames: Int, sampleRate: Int) -> [[Float]] {
        let inFrames = lanes[0].count
        let c = lanes.count
        guard inFrames > 1, outFrames > 0 else { return lanes.map { _ in [Float](repeating: 0, count: outFrames) } }
        let window = max(16, min(inFrames, Int(Double(sampleRate) * cleanStretchWindowSeconds) & ~1))
        let hopOut = window / 2
        let search = max(1, min(Int(Double(sampleRate) * cleanStretchSearchSeconds), inFrames / 2))
        let hopIn = Double(hopOut) * Double(inFrames) / Double(outFrames)
        let maxStart = inFrames - window
        let hann: [Float] = (0..<window).map { Float(0.5 - 0.5 * cos(2 * Double.pi * Double($0) / Double(window))) }

        var mono = lanes[0]
        if c > 1 {
            for ch in 1..<c { vDSP.add(mono, lanes[ch], result: &mono) }
            mono = vDSP.multiply(1 / Float(c), mono)
        }
        /// Normalised cross-correlation of the candidate at `start` with
        /// the reference at `ref`, window frames each.
        func score(_ start: Int, _ ref: Int) -> Float {
            var dot: Float = 0, energy: Float = 0
            mono.withUnsafeBufferPointer { p in
                vDSP_dotpr(p.baseAddress! + start, 1, p.baseAddress! + ref, 1, &dot, vDSP_Length(window))
                vDSP_dotpr(p.baseAddress! + start, 1, p.baseAddress! + start, 1, &energy, vDSP_Length(window))
            }
            return dot / (sqrt(energy) + 1e-9)
        }

        var out = lanes.map { _ in [Float](repeating: 0, count: outFrames) }
        var weight = [Float](repeating: 0, count: outFrames)
        var previous = 0
        var k = 0
        while k * hopOut < outFrames {
            let nominal = min(max(Int((Double(k) * hopIn).rounded()), 0), maxStart)
            var start = nominal
            let ref = previous + hopOut
            if k > 0, ref + window <= inFrames {
                let low = max(nominal - search, 0), high = min(nominal + search, maxStart)
                var best = -Float.greatestFiniteMagnitude
                var candidate = low
                while candidate <= high {                       // coarse
                    let s = score(candidate, ref)
                    if s > best { best = s; start = candidate }
                    candidate += 4
                }
                for fine in max(start - 3, low)...min(start + 3, high) where fine != start {   // fine
                    let s = score(fine, ref)
                    if s > best { best = s; start = fine }
                }
            }
            previous = start
            let y = k * hopOut
            let count = min(window, outFrames - y)
            for n in 0..<count {
                let w = hann[n]
                weight[y + n] += w
                for ch in 0..<c { out[ch][y + n] += lanes[ch][start + n] * w }
            }
            k += 1
        }
        // Normalise by the summed window: the interior sums to 1 already,
        // the edges see one grain only (a single grain divided by its own
        // window is exact, however small). Frame 0 has weight 0: the grain
        // starts at source 0, copy it.
        for f in 0..<outFrames where weight[f] > 0 && weight[f] < 0.999 {
            for ch in 0..<c { out[ch][f] /= weight[f] }
        }
        if weight[0] == 0 { for ch in 0..<c { out[ch][0] = lanes[ch][0] } }
        return out
    }

    /// Akai's AUTO-D: the cycle that is a whole number of periods of the
    /// material (pitch-synchronous grains splice cleanly — the "Mono" case).
    /// Normalised autocorrelation of the first ~0.2 s of the range over lags
    /// 1 ms … 25 ms (40 Hz … 1 kHz); the period is multiplied up to the
    /// multiple nearest the 1000-frame default. Falls back to the default when
    /// nothing periodic stands out.
    static func autoCycle(_ buffer: AudioEditorBuffer, _ range: Range<Int>) -> Int {
        let c = buffer.channels
        let rate = Double(buffer.sampleRate)
        let analysisFrames = min(range.count, Int(rate * 0.2))
        let minLag = max(Int(rate / 1000), 8)
        let maxLag = min(Int(rate / 40), analysisFrames / 2)
        guard maxLag > minLag else { return stretchCycleDefault }
        var mono = [Float](repeating: 0, count: analysisFrames)
        for f in 0..<analysisFrames {
            var sum: Float = 0
            for ch in 0..<c { sum += buffer.samples[(range.lowerBound + f) * c + ch] }
            mono[f] = sum / Float(c)
        }
        var energy: Double = 0
        for v in mono { energy += Double(v * v) }
        guard energy > 1e-9 else { return stretchCycleDefault }
        var scores = [Double](repeating: 0, count: maxLag + 1)
        var best = 0.0
        for lag in minLag...maxLag {
            var sum = 0.0
            var i = 0
            while i + lag < analysisFrames {
                sum += Double(mono[i] * mono[i + lag])
                i += 1
            }
            scores[lag] = sum / energy * Double(analysisFrames) / Double(analysisFrames - lag)
            best = max(best, scores[lag])
        }
        // The fundamental, not an octave below it: the first PEAK that
        // correlates almost as well as the best one.
        guard best > 0.3 else { return stretchCycleDefault }
        let threshold = best * 0.9
        let isPeak: (Int) -> Bool = { lag in
            scores[lag] >= threshold && scores[lag] >= scores[lag - 1] && scores[lag] >= scores[lag + 1]
        }
        guard let bestLag = ((minLag + 1)..<maxLag).first(where: isPeak) else { return stretchCycleDefault }
        let ratio: Double = Double(stretchCycleDefault) / Double(bestLag)
        let multiple: Int = max(1, Int(ratio.rounded()))
        let cycle: Int = bestLag * multiple
        return clamp(cycle, stretchCycleRange)
    }

    private static func clamp(_ value: Int, _ range: ClosedRange<Int>) -> Int {
        min(max(value, range.lowerBound), range.upperBound)
    }

    private static func faded(_ buffer: AudioEditorBuffer, _ range: Range<Int>,
                              _ curve: (Double) -> Float) -> AudioEditorBuffer {
        var out = buffer
        let c = buffer.channels
        let length = max(range.count - 1, 1)
        for (i, f) in range.enumerated() {
            let g = curve(Double(i) / Double(length))
            for ch in 0..<c { out.samples[f * c + ch] *= g }
        }
        return out
    }

    private static func mapping(_ buffer: AudioEditorBuffer, _ range: Range<Int>,
                                _ transform: (Float) -> Float) -> AudioEditorBuffer {
        var out = buffer
        let c = buffer.channels
        for i in (range.lowerBound * c)..<(range.upperBound * c) {
            out.samples[i] = transform(out.samples[i])
        }
        return out
    }
}

// MARK: - Rulers

/// Unit of the time ruler and the position readout (a click on the ruler
/// toggles).
enum AudioEditorTimeUnit: Equatable {
    case seconds
    case samples

    /// Position readout: "1.234 s" / "54321".
    func format(frames: Double, sampleRate: Int) -> String {
        switch self {
        case .seconds: return String(format: "%.3f s", frames / Double(max(sampleRate, 1)))
        case .samples: return String(format: "%.0f", frames)
        }
    }
}

/// Tick spacing for the time ruler: the smallest "nice" step (1 / 2 / 5 ×
/// 10ⁿ units) that keeps labelled ticks at least `minLabelSpacing` points
/// apart, and how many minor ticks sit between two labels. Units are
/// seconds or samples (steps below one sample are never offered).
struct AudioEditorTimeGrid {
    var major: Double
    var minorDivisions: Int

    init(visibleUnits: Double, width: CGFloat, minLabelSpacing: CGFloat = 90, wholeUnits: Bool = false) {
        let target = max(visibleUnits * Double(minLabelSpacing / max(width, 1)), wholeUnits ? 1 : 1e-6)
        var step = pow(10, floor(log10(target)))
        var divisions = 5
        for (factor, div) in [(1.0, 5), (2.0, 4), (5.0, 5), (10.0, 5)] {
            if step * factor >= target { step *= factor; divisions = div; break }
        }
        major = step
        minorDivisions = wholeUnits ? min(divisions, Int(step)) : divisions
    }

    /// "200 ms" below a second, "1.2 s" from there: the label shows only the
    /// digits the step needs.
    static func label(seconds: Double, step: Double) -> String {
        if abs(seconds) < 1e-9 { return "0 s" }
        if step < 1 && seconds < 1 {
            // Rounded to 1/1000 ms first: 3 × 0.1 s is 300.00000000000006.
            let ms = (seconds * 1_000_000).rounded() / 1000
            return ms == ms.rounded() ? String(format: "%.0f ms", ms) : String(format: "%.1f ms", ms)
        }
        let decimals = step >= 1 ? 0 : min(max(Int(ceil(-log10(step))), 0), 3)
        return String(format: "%.\(decimals)f s", seconds)
    }

    static func label(samples: Double) -> String {
        String(format: "%.0f", samples)
    }
}

/// dB marks of the level ruler, top half of a lane (mirrored below the
/// centre line): 0 dB at the lane's edge, then where amplitude 10^(dB/20)
/// lands towards the centre, dropping marks that would crowd the previous one.
enum AudioEditorLevelGrid {
    static let candidates: [Double] = [0, -3, -6, -9, -12]

    /// (dB, offset from the lane centre in points, 0...halfHeight).
    static func marks(halfHeight: CGFloat, minSpacing: CGFloat = 6) -> [(db: Double, offset: CGFloat)] {
        var result: [(db: Double, offset: CGFloat)] = []
        var lastOffset = CGFloat.greatestFiniteMagnitude
        for db in candidates {
            let offset = CGFloat(pow(10, db / 20)) * halfHeight
            guard lastOffset - offset >= minSpacing || result.isEmpty else { continue }
            guard offset >= minSpacing * 0.5 else { break }
            result.append((db, offset))
            lastOffset = offset
        }
        return result
    }
}
