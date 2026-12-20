//
//  OxoKnobTheme.swift
//  UI colour themes: 10 (body, dial) colour slots + one slot index per big
//  knob, plus one colour per themed panel element (`OxoThemeColor`). Themes
//  travel as JSON files (version 1, flat keys, optional embedded background
//  image) between the web theme editor and the plugin; the built-in presets
//  are the `<n>.<Name>.json` files in `Resources/Themes` (`n` = order, shown
//  as `Name`); user themes are `<name>.json` files added from Settings.
//

import Foundation
import SwiftUI

/// The 22 themed big knobs. `rawValue` is the JSON key suffix
/// (`knob_<rawValue>`). The top-bar volume and the mini knobs are not themed.
enum OxoThemedKnob: String, CaseIterable {
    case input, monitor
    case start, end, loop
    case octave, coarse, fine
    case speed, depth
    case hpf, gain, lpf, res, env
    case attack, decay, sustain, release
    case spread, pan, level

    var jsonKey: String { "knob_\(rawValue)" }
}

/// Every themed panel element that is not a big knob. `rawValue` is the JSON
/// key; `defaultValue` is the colour the "default" preset paints it (RGBA
/// packed 0xRRGGBBAA, the plugin's original hard-coded palette). The order
/// here is the JSON export order.
enum OxoThemeColor: String, CaseIterable {
    // Layout
    case bg, panelBg = "panel_bg", panelBorder = "panel_border", topbarBg = "topbar_bg"
    // Top bar
    case topbarLogo = "topbar_logo", topbarPlay = "topbar_play"
    case topbarText = "topbar_text", topbarTextAccent = "topbar_text_accent"
    case topbarButtonBg = "topbar_button_bg", topbarButtonBorder = "topbar_button_border"
    case topbarButtonText = "topbar_button_text"
    // Group labels (TUNE, LFO, ...): text + lines
    case groupLabel = "group_label"
    // Big knobs (bodies / dials are the slots)
    case knobRing = "knob_ring", knobOuterRing = "knob_outer_ring", knobTicks = "knob_ticks", knobLabel = "knob_label"
    // Sequencer control-lane modulation indicator (knob arc / slider line / chip label)
    case knobModulation = "knob_modulation"
    // Mini knobs (+ the top-bar volume knob)
    case miniKnobBody = "mini_knob_body", miniKnobBorder = "mini_knob_border"
    case miniKnobDial = "mini_knob_dial", miniKnobLabel = "mini_knob_label"
    // Chips: MONO / PITCH / ON / CHORUS / FWD
    case chipBg = "chip_bg", chipBorder = "chip_border", chipText = "chip_text"
    // INPUT ON/OFF chip
    case inputChipBorder = "input_chip_border", inputChipDot = "input_chip_dot"
    case inputChipOn = "input_chip_on", inputChipTextOn = "input_chip_text_on"
    case inputChipTextOff = "input_chip_text_off"
    // Wave-row buttons (Mono / Trim / GAIN / cycle / Clear / Load / < / >) + Rec
    case buttonBg = "button_bg", buttonText = "button_text"
    case buttonPressedBg = "button_pressed_bg", buttonPressedText = "button_pressed_text"
    case buttonLitBg = "button_lit_bg", buttonLitText = "button_lit_text"
    // OXO DRUMS: the M / S toggles ON (sequencer rows, engine bar) — Oxo Sample's pair
    case muteActive = "mute_active", soloActive = "solo_active"
    case recDot = "rec_dot"
    // Input meter
    case meterOff = "meter_off", meterLow = "meter_low", meterMid = "meter_mid", meterHigh = "meter_high"
    // ROOT 7-segment display
    case segBg = "seg_bg", segBorder = "seg_border", segText = "seg_text"
    // Waveform strip
    case waveBg = "wave_bg", waveBgSelected = "wave_bg_selected"
    case waveFg = "wave_fg", waveFgSelected = "wave_fg_selected"
    case waveCenterLine = "wave_center_line", waveTrim = "wave_trim"
    case wavePlayPoints = "wave_play_points"
    case waveVoicePlayhead = "wave_voice_playhead"
    case waveInfoLabel = "wave_info_label", waveInfoValue = "wave_info_value"
    case waveSampleName = "wave_sample_name"
    // POSITION slider
    case sliderTrack = "slider_track", sliderTrackLine = "slider_track_line", sliderTrackBorder = "slider_track_border"
    case sliderHandle = "slider_handle"
    case sliderHandleBorder = "slider_handle_border", sliderLed = "slider_led", sliderRuler = "slider_ruler"
    // OXO DRUMS: the selected engine tab / folder / page / pattern (beige)
    case accent, accentText = "accent_text"
    // OXO DRUMS: Browser panel
    case browserBg = "browser_bg", browserText = "browser_text", browserLine = "browser_line"
    // OXO DRUMS: Sequencer panel (grid lines / active steps carry their own
    // alpha in code: `seq_grid` at two opacities, `seq_step_active` by velocity)
    case seqBg = "seq_bg", seqGrid = "seq_grid", seqStepActive = "seq_step_active"
    /// The parameter LANE's bars / blocks (its own colour, so a lane event
    /// never reads as a gate).
    case seqLaneEvent = "seq_lane_event"
    /// The LAST STEP marker: a 2 pt line at every lane's last step (gate
    /// rows + the parameter lane) when it falls on the visible page.
    case seqLastStep = "seq_last_step"
    /// The gate grid's SELECTION: the selection rectangle (outline + a
    /// light wash) and the selected notes.
    case seqSelection = "seq_selection"
    case seqLabels = "seq_labels", seqPlayheadBg = "seq_playhead_bg", seqRowSelectedBg = "seq_row_selected_bg"
    case seqRowSelectedFg = "seq_row_selected_fg"
    case seqButtonBg = "seq_button_bg", seqButtonText = "seq_button_text"
    // OXO DRUMS: Pads panel
    case padBg = "pad_bg", padBorder = "pad_border", padLabel = "pad_label"
    case padSelectedBg = "pad_selected_bg", padSelectedLabel = "pad_selected_label"
    /// The activity line at a pad's bottom while it sounds.
    case padActivity = "pad_activity"
    /// The same line while the pad is silent.
    case padActivityIdle = "pad_activity_idle"

    var jsonKey: String { rawValue }

    var defaultValue: UInt32 {
        switch self {
        case .bg: return 0x101113FF
        case .panelBg: return 0x141518FF
        case .panelBorder: return 0x8A8F981F
        case .topbarBg: return 0x00000000
        case .topbarLogo: return 0x8B846899
        case .topbarPlay: return 0xCFC19EFF
        case .topbarText: return 0x6B6B70FF
        case .topbarTextAccent: return 0x607594FF
        case .topbarButtonBg: return 0x1C1C20FF
        case .topbarButtonBorder: return 0x232323FF
        case .topbarButtonText: return 0x6B6B70FF
        case .groupLabel: return 0x8A8F9880
        case .knobRing: return 0x101012FF
        case .knobOuterRing: return 0x8A8F981A
        case .knobTicks: return 0x7F848B4D
        case .knobLabel: return 0x6E7480FF
        case .knobModulation: return 0xE0A15EFF
        case .miniKnobBody: return 0x121418FF
        case .miniKnobBorder: return 0x4A555DFF
        case .miniKnobDial: return 0x8AC8D4FF
        case .miniKnobLabel: return 0x8A8F98B8
        case .chipBg: return 0x16181CFF
        case .chipBorder: return 0x6E748061
        case .chipText: return 0x6E7480FF
        case .inputChipBorder: return 0x2C313CFF
        case .inputChipDot: return 0x4A4F58FF
        case .inputChipOn: return 0x4A2B2BFF
        case .inputChipTextOn: return 0x9A9EA5FF
        case .inputChipTextOff: return 0x6E7480FF
        case .buttonBg: return 0x1D1F27FF
        case .buttonText: return 0x7F8592FF
        case .buttonPressedBg: return 0xBCB6A3FF
        case .buttonPressedText: return 0x101012FF
        case .buttonLitBg: return 0x632926FF
        case .buttonLitText: return 0xF2DEDEFF
        case .muteActive: return 0xCB585BFF
        case .soloActive: return 0xE0D152FF
        case .recDot: return 0xB8433DFF
        case .meterOff: return 0x23262BFF
        case .meterLow: return 0x48A35AFF
        case .meterMid: return 0xD9A441FF
        case .meterHigh: return 0xCF4C47FF
        case .segBg: return 0x160F10FF
        case .segBorder: return 0x191314FF
        case .segText: return 0xFF4A4399
        case .waveBg: return 0x090B0DFF
        case .waveBgSelected: return 0x0F1214FF
        case .waveFg: return 0xFFFFFF21
        case .waveFgSelected: return 0xFFFFFF56
        case .waveCenterLine: return 0x6F768157
        case .waveTrim: return 0xEBEEF3EB
        case .wavePlayPoints: return 0xA878E8FF
        case .waveVoicePlayhead: return 0x969CA647
        case .waveInfoLabel: return 0x8A929E73
        case .waveInfoValue: return 0xB4BCC899
        case .waveSampleName: return 0x8A929E73
        case .sliderTrack: return 0x060709FF
        case .sliderTrackLine: return 0x0F1418FF
        case .sliderTrackBorder: return 0x8A8F981A
        case .sliderHandle: return 0x11161AFF
        case .sliderHandleBorder: return 0x212D3BFF
        case .sliderLed: return 0x8DCFD8FF
        case .sliderRuler: return 0x8BCFD7FF
        case .accent: return 0xC4C0B4FF
        case .accentText: return 0x141517FF
        case .browserBg: return 0x1B1C1FFF
        case .browserText: return 0xA9A9ACFF
        case .browserLine: return 0xFFFFFF0F
        case .seqBg: return 0x1B1C1FFF
        case .seqGrid: return 0x000000FF
        case .seqStepActive: return 0x000000FF
        case .seqLaneEvent: return 0x6F86A8FF
        case .seqLastStep: return 0xE8412AFF
        case .seqSelection: return 0xE8B04AFF
        case .seqLabels: return 0xD6D6D8FF
        case .seqPlayheadBg: return 0x3A3B3EFF
        case .seqRowSelectedBg: return 0x2A2B2EFF
        case .seqRowSelectedFg: return 0xD6D6D8FF
        case .seqButtonBg: return 0x26272AFF
        case .seqButtonText: return 0xB4B4B8FF
        case .padBg: return 0x1E1F22FF
        case .padBorder: return 0x2E2F33FF
        case .padLabel: return 0xC2C2C4FF
        case .padSelectedBg: return 0x34363BFF
        case .padSelectedLabel: return 0xECECEEFF
        case .padActivity: return 0x8DCFD8FF
        case .padActivityIdle: return 0x37393EFF
        }
    }
}

/// Non-colour theme values, in design points. Corner radii: 0 = square, up
/// to half the control's height (a pill). Same JSON rules as the colours.
enum OxoThemeNumber: String, CaseIterable {
    case buttonRadius = "button_radius"
    case topbarButtonRadius = "topbar_button_radius"
    /// The sequencer's chips (patterns, pages, lane dropdown...).
    case seqButtonRadius = "seq_button_radius"
    /// Opacity of `background_image` (0...1).
    case backgroundImageAlpha = "background_image_alpha"

    var jsonKey: String { rawValue }

    var defaultValue: Double {
        switch self {
        case .buttonRadius: return Double(OxoL.Wave.buttonCornerRadius)
        case .topbarButtonRadius: return Double(OxoTheme.topBarCornerRadius)
        case .seqButtonRadius: return 3
        case .backgroundImageAlpha: return 1
        }
    }

    var range: ClosedRange<Double> {
        switch self {
        case .buttonRadius: return 0...Double(OxoL.Wave.buttonHeight / 2)
        case .topbarButtonRadius: return 0...Double(OxoL.TopBar.undo.h / 2)
        case .seqButtonRadius: return 0...Double(DrumsL.Sequencer.rowChipHeight / 2)
        case .backgroundImageAlpha: return 0...1
        }
    }
}

/// A theme image: the PNG/JPEG file bytes, carried in the JSON as
/// `data:image/png;base64,...` (or `image/jpeg`), key `background_image`
/// (behind the whole UI, at `background_image_alpha`). Decoding to pixels is
/// `OxoBackgroundImage.decode`.
struct OxoThemeImage: Equatable {
    static let jsonKey = "background_image"
    static let mimeTypes = ["image/png", "image/jpeg"]

    let data: Data
    let mimeType: String

    var dataURL: String { "data:\(mimeType);base64,\(data.base64EncodedString())" }

    /// nil for anything that is not a base64 PNG/JPEG data URL.
    init?(dataURL text: String) {
        guard text.hasPrefix("data:"), let comma = text.firstIndex(of: ",") else { return nil }
        let header = String(text[text.index(text.startIndex, offsetBy: 5)..<comma])
        guard header.hasSuffix(";base64") else { return nil }
        let mime = String(header.dropLast(7))
        guard Self.mimeTypes.contains(mime),
              let data = Data(base64Encoded: String(text[text.index(after: comma)...]), options: .ignoreUnknownCharacters),
              !data.isEmpty else { return nil }
        self.data = data
        self.mimeType = mime
    }

    init(data: Data, mimeType: String) {
        self.data = data
        self.mimeType = mimeType
    }
}

struct OxoKnobTheme: Equatable {
    static let slotCount = 10
    static let formatVersion = 1

    var name: String?
    /// Library id = the file stem of the theme file the theme came from
    /// (`0.Light` for `0.Light.json`, `Nice one` for a user theme; what the
    /// host blob stores as `theme_id`); nil for a loaded/custom theme. Set
    /// from the file name by the library; the persisted `theme.json` alone
    /// carries it as `library_id`, so two presets painting the same colours
    /// (a user theme later shipped as a factory one) stay told apart.
    var id: String?
    static let libraryIdJSONKey = "library_id"
    /// true for a file in the user's Themes folder (deletable), false for a
    /// factory theme or a loaded/custom theme.
    var isUserTheme = false
    /// Background image behind the whole UI; nil = none.
    var backgroundImage: OxoThemeImage?
    /// 10 body colours, RGB packed 0xRRGGBB, index 0 = slot 1.
    var bodies: [UInt32]
    /// 10 pointer colours, same packing.
    var dials: [UInt32]
    /// Slot (1...10) per knob.
    var slots: [OxoThemedKnob: Int]
    /// One RGBA (0xRRGGBBAA) per themed element; missing = its default.
    var colors: [OxoThemeColor: UInt32] = [:]
    /// Numeric keys (`OxoThemeNumber`); missing = its default.
    var numbers: [OxoThemeNumber: Double] = [:]
    /// The audio editor's own palette, the nested `audio_editor` object
    /// (`AudioEditorThemeColor`, shared by every plugin embedding the
    /// editor); missing = its default.
    var audioEditorColors: [AudioEditorThemeColor: UInt32] = [:]
    /// The EQ dialog's own palette, the nested `eq` object (`EqThemeColor`,
    /// same rule as the audio editor's); missing = its default.
    var eqColors: [EqThemeColor: UInt32] = [:]

    /// The editor's theme: its colours + the plugin's top-bar button radius.
    var audioEditorTheme: AudioEditorTheme {
        AudioEditorTheme(colors: audioEditorColors, buttonRadius: topbarButtonRadius)
    }

    var eqTheme: EqTheme {
        EqTheme(colors: eqColors, buttonRadius: topbarButtonRadius)
    }

    func number(_ key: OxoThemeNumber) -> Double { numbers[key] ?? key.defaultValue }
    /// Wave-row buttons (Mono ... `>`, GAIN, cycle, Rec).
    var buttonRadius: Double { number(.buttonRadius) }
    /// Every top-bar chip (undo / redo / Presets / Save / menu).
    var topbarButtonRadius: Double { number(.topbarButtonRadius) }
    /// The sequencer's chips.
    var seqButtonRadius: Double { number(.seqButtonRadius) }

    func body(for knob: OxoThemedKnob) -> Color { Color(hex: bodies[slotIndex(knob)]) }
    func dial(for knob: OxoThemedKnob) -> Color { Color(hex: dials[slotIndex(knob)]) }

    func rgba(_ element: OxoThemeColor) -> UInt32 { colors[element] ?? element.defaultValue }
    func color(_ element: OxoThemeColor) -> Color { Color(rgba: rgba(element)) }
    /// Same colour forced opaque (for chrome that must hide what is under it).
    func opaqueColor(_ element: OxoThemeColor) -> Color { Color(rgba: rgba(element) | 0xFF) }
    /// Black on a light element, white on a dark one (for washes / outlines
    /// that must read on any theme). Alpha is ignored.
    func contrastColor(_ element: OxoThemeColor) -> Color {
        let v = rgba(element)
        let r = Double((v >> 24) & 0xFF), g = Double((v >> 16) & 0xFF), b = Double((v >> 8) & 0xFF)
        let luma = (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255
        return luma > 0.5 ? .black : .white
    }

    private func slotIndex(_ knob: OxoThemedKnob) -> Int {
        ((slots[knob] ?? 1) - 1).clamped(to: 0...(Self.slotCount - 1))
    }

    /// Colour equality only: two themes that paint everything the same are the
    /// same theme regardless of `name` (used for the preset <-> Custom match).
    func paintsLike(_ other: OxoKnobTheme) -> Bool {
        bodies == other.bodies && dials == other.dials && slots == other.slots
            && backgroundImage == other.backgroundImage
            && OxoThemeNumber.allCases.allSatisfy { number($0) == other.number($0) }
            && OxoThemeColor.allCases.allSatisfy { rgba($0) == other.rgba($0) }
            && audioEditorTheme == other.audioEditorTheme
            && eqTheme == other.eqTheme
    }

    // MARK: - OXO DRUMS: dialog / menu chrome

    /// Every dialog, menu and dropdown wears the BROWSER's look (the theme's
    /// `browser_*` keys, its `accent` for the selection / confirm button,
    /// the sequencer chips' colours for plain buttons) instead of Simple's
    /// fixed dark-and-beige, so they follow the theme like the panels do.
    /// `browser_bg` laid over `bg`, opaque: the Browser sits on the canvas,
    /// a dialog floats over everything and must hide it.
    var dialogBg: Color { Color(rgba: Self.composite(rgba(.browserBg), over: rgba(.bg))) }
    var dialogText: Color { color(.browserText) }
    var dialogMutedText: Color { color(.browserText).opacity(0.6) }
    /// Row separators (faint, like the Browser's).
    var dialogLine: Color { color(.browserLine) }
    /// The dialog's edge / a field's border: visible on any theme.
    var dialogBorder: Color { contrastColor(.browserBg).opacity(0.16) }
    var dialogFieldBg: Color { opaqueColor(.bg) }
    var dialogButtonBg: Color { color(.seqButtonBg) }
    var dialogButtonText: Color { color(.seqButtonText) }
    var dialogAccent: Color { color(.accent) }
    var dialogAccentText: Color { color(.accentText) }

    /// `fg` (RRGGBBAA) alpha-blended over `bg`; the result is opaque.
    static func composite(_ fg: UInt32, over bg: UInt32) -> UInt32 {
        let a = Double(fg & 0xFF) / 255
        func channel(_ shift: UInt32) -> UInt32 {
            let f = Double((fg >> shift) & 0xFF), b = Double((bg >> shift) & 0xFF)
            return UInt32((a * f + (1 - a) * b).rounded()) & 0xFF
        }
        return (channel(24) << 24) | (channel(16) << 16) | (channel(8) << 8) | 0xFF
    }

    /// Hard-coded copy of the "default" preset: the floor when every theme file is
    /// missing or unreadable, and the per-key fallback for lenient parsing.
    /// Element colours are the `OxoThemeColor` defaults.
    static let builtinDefault = OxoKnobTheme(
        name: "default",
        bodies: [0xE0A15E, 0xBCB6A3, 0x8C79A7, 0x6E7179, 0x64A5B6,
                 0x429984, 0x8DCFD8, 0xC96B6B, 0xD4C26A, 0xE8E6DF],
        dials: Array(repeating: 0x141517, count: slotCount),
        slots: [
            .input: 1, .monitor: 2,
            .start: 3, .end: 3, .loop: 3,
            .octave: 4, .coarse: 4, .fine: 4,
            .speed: 5, .depth: 5,
            .hpf: 6, .gain: 6, .lpf: 6, .res: 6, .env: 6,
            .attack: 5, .decay: 5, .sustain: 5, .release: 5,
            .spread: 2, .pan: 2, .level: 2,
        ])

    // MARK: - JSON

    enum ParseError: LocalizedError {
        case notJSON
        case notAnObject

        var errorDescription: String? {
            switch self {
            case .notJSON: return "Not valid JSON."
            case .notAnObject: return "Expected a JSON object (or { \"theme\": { ... } })."
            }
        }
    }

    struct ParseResult {
        var theme: OxoKnobTheme
        /// Keys that were missing or invalid and fell back to the default.
        var skippedKeys: [String]
        /// Theme keys present with a valid value. 0 = a JSON object that is
        /// not a theme at all (every value came from the fallback).
        var recognizedKeyCount: Int
    }

    /// Lenient decode: unknown keys ignored, bad/missing values fall back to
    /// `fallback` per key, any `version` accepted. Only non-JSON / non-object
    /// input is rejected.
    static func parse(_ text: String, fallback: OxoKnobTheme = .builtinDefault) throws -> ParseResult {
        guard let data = text.data(using: .utf8),
              let root = try? JSONSerialization.jsonObject(with: data) else {
            throw ParseError.notJSON
        }
        guard let object = root as? [String: Any] else { throw ParseError.notAnObject }
        return parse(object: object, fallback: fallback)
    }

    static func parse(object root: [String: Any], fallback: OxoKnobTheme = .builtinDefault) -> ParseResult {
        let object = (root["theme"] as? [String: Any]) ?? root
        var theme = fallback
        var skipped: [String] = []
        var recognized = 0
        theme.name = object["name"] as? String
        theme.id = object[libraryIdJSONKey] as? String

        for slot in 1...slotCount {
            let bodyKey = "color\(slot)", dialKey = "dial\(slot)"
            if let rgb = Self.rgb(from: object[bodyKey]) { theme.bodies[slot - 1] = rgb; recognized += 1 } else { skipped.append(bodyKey) }
            if let rgb = Self.rgb(from: object[dialKey]) { theme.dials[slot - 1] = rgb; recognized += 1 } else { skipped.append(dialKey) }
        }
        for knob in OxoThemedKnob.allCases {
            if let slot = Self.slot(from: object[knob.jsonKey]) {
                theme.slots[knob] = slot
                recognized += 1
            } else {
                skipped.append(knob.jsonKey)
            }
        }
        for element in OxoThemeColor.allCases {
            if let rgba = Self.rgba(from: object[element.jsonKey]) {
                theme.colors[element] = rgba
                recognized += 1
            } else {
                theme.colors[element] = fallback.rgba(element)
                skipped.append(element.jsonKey)
            }
        }
        for key in OxoThemeNumber.allCases {
            if let value = Self.number(from: object[key.jsonKey]) {
                theme.numbers[key] = min(max(value, key.range.lowerBound), key.range.upperBound)
                recognized += 1
            } else {
                theme.numbers[key] = fallback.number(key)
                skipped.append(key.jsonKey)
            }
        }
        let editor = AudioEditorTheme.parse(object: object[AudioEditorTheme.jsonKey],
                                            fallback: fallback.audioEditorColors)
        theme.audioEditorColors = editor.colors
        skipped += editor.skipped
        recognized += editor.recognized
        let eq = EqTheme.parse(object: object[EqTheme.jsonKey], fallback: fallback.eqColors)
        theme.eqColors = eq.colors
        skipped += eq.skipped
        recognized += eq.recognized
        // No image is a valid theme: an absent key means none, only a
        // malformed value falls back (to the fallback's image) and is reported.
        func parseImage(_ key: String, into image: inout OxoThemeImage?) {
            guard let value = object[key] else { image = nil; return }
            if let text = value as? String, let parsed = OxoThemeImage(dataURL: text) {
                image = parsed
                recognized += 1
            } else {
                skipped.append(key)
            }
        }
        parseImage(OxoThemeImage.jsonKey, into: &theme.backgroundImage)
        if !skipped.isEmpty {
            NSLog("[OxoKnobTheme] defaulted keys: %@", skipped.joined(separator: ", "))
        }
        return ParseResult(theme: theme, skippedKeys: skipped, recognizedKeyCount: recognized)
    }

    /// `{ "theme": { "version": 1, ... } }`, keys in the editor's order.
    func exportJSON() -> String {
        var lines: [String] = ["  \"theme\": {", "    \"version\": \(Self.formatVersion),"]
        if let name { lines.append("    \"name\": \(Self.jsonString(name)),") }
        if let id { lines.append("    \"\(Self.libraryIdJSONKey)\": \(Self.jsonString(id)),") }
        for slot in 1...Self.slotCount { lines.append("    \"color\(slot)\": \"\(Self.hexString(bodies[slot - 1]))\",") }
        for slot in 1...Self.slotCount { lines.append("    \"dial\(slot)\": \"\(Self.hexString(dials[slot - 1]))\",") }
        for knob in OxoThemedKnob.allCases { lines.append("    \"\(knob.jsonKey)\": \(slots[knob] ?? 1),") }
        for element in OxoThemeColor.allCases {
            lines.append("    \"\(element.jsonKey)\": \"\(Self.hexString(rgba: rgba(element)))\",")
        }
        for key in OxoThemeNumber.allCases {
            lines.append("    \"\(key.jsonKey)\": \(Self.numberString(number(key))),")
        }
        lines += AudioEditorTheme.exportLines(audioEditorColors, indent: "    ")
        lines += EqTheme.exportLines(eqColors, indent: "    ")
        if let backgroundImage {
            lines.append("    \"\(OxoThemeImage.jsonKey)\": \"\(backgroundImage.dataURL)\",")
        }
        lines[lines.count - 1].removeLast()
        lines.append("  }")
        return "{\n" + lines.joined(separator: "\n") + "\n}"
    }

    private static func rgb(from value: Any?) -> UInt32? {
        guard var text = value as? String else { return nil }
        text = text.trimmingCharacters(in: .whitespaces)
        guard text.hasPrefix("#") else { return nil }
        text.removeFirst()
        guard text.count == 6, let rgb = UInt32(text, radix: 16) else { return nil }
        return rgb
    }

    /// `#rrggbb` (opaque) or `#rrggbbaa`, packed 0xRRGGBBAA.
    private static func rgba(from value: Any?) -> UInt32? {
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

    private static func number(from value: Any?) -> Double? {
        if let int = value as? Int { return Double(int) }
        if let double = value as? Double, double.isFinite { return double }
        return nil
    }

    /// `2` for whole values, `2.5` otherwise.
    private static func numberString(_ value: Double) -> String {
        value == value.rounded() ? String(Int(value)) : String(value)
    }

    /// Short form when opaque, so a theme without transparency stays `#rrggbb`.
    private static func hexString(rgba: UInt32) -> String {
        rgba & 0xFF == 0xFF
            ? String(format: "#%06x", rgba >> 8)
            : String(format: "#%08x", rgba)
    }

    private static func slot(from value: Any?) -> Int? {
        let slot: Int
        if let int = value as? Int { slot = int }
        else if let double = value as? Double, double == double.rounded() { slot = Int(double) }
        else { return nil }
        return (1...slotCount).contains(slot) ? slot : nil
    }

    private static func hexString(_ rgb: UInt32) -> String {
        String(format: "#%06x", rgb & 0xFFFFFF)
    }

    private static func jsonString(_ text: String) -> String {
        let data = try? JSONSerialization.data(withJSONObject: [text])
        let array = data.flatMap { String(data: $0, encoding: .utf8) } ?? "[\"\"]"
        return String(array.dropFirst().dropLast())
    }
}

// MARK: - Presets (theme files)

enum OxoThemeLibrary {
    /// The built-in presets: every theme file bundled from
    /// `Shared/Resources/Themes`, named `<nn>.<Name>.json` — the list is in
    /// FILE NAME order (like the folder), so the digits sort them and the
    /// first is the default theme on a fresh install; displayed as `Name`
    /// (the file name wins over the JSON's own `name`), `id` = the whole
    /// stem `<nn>.<Name>`. Falls back to the hard-coded default alone when
    /// none is found.
    static let factoryPresets: [OxoKnobTheme] = {
        // Only the numbered files: the bundle root holds other JSON too.
        let urls = (Bundle(for: SampleStore.self).urls(forResourcesWithExtension: "json", subdirectory: nil) ?? [])
            .filter { presetFileStem($0.deletingPathExtension().lastPathComponent).numbered }
        let themes = loadThemes(from: urls, isUser: false)
        if themes.isEmpty {
            NSLog("[OxoKnobTheme] no theme file in the bundle, using the built-in default only")
            return [.builtinDefault]
        }
        return themes
    }()

    /// Factory presets first, then the user's own themes (Settings → Add...
    /// copies a theme file into `userThemesFolderURL` as `<name>.json`),
    /// so a lookup by id or name finds the factory theme first.
    static var presets: [OxoKnobTheme] { factoryPresets + userPresets() }

    static var defaultTheme: OxoKnobTheme { factoryPresets.first ?? .builtinDefault }

    /// The preset the theme IS: the one carrying its `id` when it still
    /// paints the same, otherwise the first that paints like it (a theme
    /// file loaded from elsewhere, an id whose file went away). nil = Custom.
    static func preset(matching theme: OxoKnobTheme) -> OxoKnobTheme? {
        let all = presets
        if let id = theme.id, let byId = all.first(where: { $0.id == id }), byId.paintsLike(theme) {
            return byId
        }
        return all.first { $0.paintsLike(theme) }
    }

    /// Name of the preset the theme paints like, nil = Custom.
    static func presetName(matching theme: OxoKnobTheme) -> String? {
        preset(matching: theme)?.name
    }

    /// The preset whose file stem is `id` (the host blob's `theme_id`),
    /// factory first; nil = unknown (a user theme from another machine).
    static func preset(withId id: String) -> OxoKnobTheme? {
        presets.first { $0.id == id }
    }

    /// File stem → (numbered, display name): a leading `<digits>.` is
    /// dropped from the name (`00.Light` → "Light"); it only marks the file
    /// as a factory theme, the ORDER is the plain file name.
    static func presetFileStem(_ stem: String) -> (numbered: Bool, name: String) {
        if let dot = stem.firstIndex(of: "."), dot > stem.startIndex,
           dot < stem.index(before: stem.endIndex),
           stem[..<dot].allSatisfy(\.isNumber) {
            return (true, String(stem[stem.index(after: dot)...]))
        }
        return (false, stem)
    }

    static var userThemesFolderURL: URL? {
        OxoStorage.containerURL?.appendingPathComponent("Themes", isDirectory: true)
    }

    // MARK: User themes (rescanned when the folder's listing changes)

    private struct UserScan {
        var signature: [String]
        var themes: [OxoKnobTheme]
    }
    private static var userScan: UserScan?
    private static let userScanLock = NSLock()

    private static func userPresets() -> [OxoKnobTheme] {
        guard let folder = userThemesFolderURL else { return [] }
        let fm = FileManager.default
        // Created on first use so mac users find the folder next to PresetStorage.
        try? fm.createDirectory(at: folder, withIntermediateDirectories: true)
        let urls = (try? fm.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.contentModificationDateKey]))?
            .filter { $0.pathExtension.lowercased() == "json" } ?? []
        let signature = urls.map { url in
            let date = (try? url.resourceValues(forKeys: [.contentModificationDateKey]))?.contentModificationDate
            return "\(url.lastPathComponent)|\(date?.timeIntervalSinceReferenceDate ?? 0)"
        }.sorted()
        userScanLock.lock(); defer { userScanLock.unlock() }
        if let cached = userScan, cached.signature == signature { return cached.themes }
        let themes = loadThemes(from: urls, isUser: true)
        userScan = UserScan(signature: signature, themes: themes)
        return themes
    }

    /// Settings → Add...: the theme file's text lands in the user folder as
    /// `<json name>.json` (the source file name when the JSON has no name),
    /// replacing a user theme of the same name. Returns the stored theme.
    static func addUserTheme(text: String, theme: OxoKnobTheme, sourceURL: URL) throws -> OxoKnobTheme {
        guard let folder = userThemesFolderURL else { throw CocoaError(.fileNoSuchFile) }
        let raw = (theme.name ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        let stem = userFileStem(raw.isEmpty ? sourceURL.deletingPathExtension().lastPathComponent : raw)
        let fm = FileManager.default
        try fm.createDirectory(at: folder, withIntermediateDirectories: true)
        try text.data(using: .utf8)?.write(to: folder.appendingPathComponent(stem + ".json"), options: .atomic)
        var stored = theme
        stored.name = presetFileStem(stem).name
        stored.id = stem
        stored.isUserTheme = true
        return stored
    }

    /// Removes a user theme's file; factory / custom themes are left alone.
    static func deleteUserTheme(_ theme: OxoKnobTheme) throws {
        guard theme.isUserTheme, let id = theme.id, let folder = userThemesFolderURL else { return }
        try FileManager.default.removeItem(at: folder.appendingPathComponent(id + ".json"))
    }

    /// A safe file stem: path separators and control characters dropped, no
    /// leading dot (hidden file), "theme" when nothing is left.
    private static func userFileStem(_ name: String) -> String {
        var allowed = CharacterSet.controlCharacters
        allowed.insert(charactersIn: "/\\:")
        let cleaned = String(name.unicodeScalars.filter { !allowed.contains($0) })
            .trimmingCharacters(in: .whitespacesAndNewlines)
            .drop { $0 == "." }
        return cleaned.isEmpty ? "theme" : String(cleaned.prefix(120))
    }

    private static func loadThemes(from urls: [URL], isUser: Bool) -> [OxoKnobTheme] {
        // Folder order: the file name, case-insensitive like the Finder.
        let files = urls.map { url -> (name: String, stem: String, url: URL) in
            let stem = url.deletingPathExtension().lastPathComponent
            return (presetFileStem(stem).name, stem, url)
        }.sorted { $0.stem.localizedCaseInsensitiveCompare($1.stem) == .orderedAscending }
        return files.compactMap { file -> OxoKnobTheme? in
            guard let text = try? String(contentsOf: file.url, encoding: .utf8),
                  let parsed = try? OxoKnobTheme.parse(text), parsed.recognizedKeyCount > 0 else {
                NSLog("[OxoKnobTheme] theme file unreadable, skipped: %@", file.url.lastPathComponent)
                return nil
            }
            var theme = parsed.theme
            theme.name = file.name
            theme.id = file.stem
            theme.isUserTheme = isUser
            return theme
        }
    }
}

// MARK: - Environment

/// The active theme, injected once at the panel root (`store.knobTheme`) and
/// read by every themed control, so a theme change repaints the whole panel.
private struct OxoThemeKey: EnvironmentKey {
    static let defaultValue: OxoKnobTheme = .builtinDefault
}

extension EnvironmentValues {
    var oxoTheme: OxoKnobTheme {
        get { self[OxoThemeKey.self] }
        set { self[OxoThemeKey.self] = newValue }
    }
}

extension Color {
    /// 0xRRGGBBAA.
    init(rgba: UInt32) {
        self.init(
            red: Double((rgba >> 24) & 0xFF) / 255.0,
            green: Double((rgba >> 16) & 0xFF) / 255.0,
            blue: Double((rgba >> 8) & 0xFF) / 255.0,
            opacity: Double(rgba & 0xFF) / 255.0)
    }
}
