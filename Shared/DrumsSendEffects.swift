//
//  DrumsSendEffects.swift
//  Oxo Drums — the mixer's SEND EFFECTS: one bank per KIT (track), FX A
//  REVERB (plate / spring), B DELAY (ping-pong), C PHASER; every pad sends to each
//  (its row's colour-coded knobs), every FX has a LEVEL and sends into the
//  two others. Engine side: EngineCore/SendEffects.hpp; the parameters
//  MIRROR SamplerTypes.hpp `kFxParamSpecs` BY INDEX (same order, ranges,
//  defaults) — change both together.
//

import SwiftUI
#if canImport(AppKit)
import AppKit
#endif

// MARK: - Parameters (mirror of kFxParamSpecs)

struct DrumsFxParamSpec: Equatable {
    let name: String
    let min: Int
    let max: Int
    let def: Int
    var range: ClosedRange<Int> { min...max }
}

enum DrumsFx: Int, CaseIterable, Identifiable {
    case reverb = 0, delay, phaser

    var id: Int { rawValue }
    static let count = 3
    static let paramCount = 11
    /// Shared: LEVEL (the return into the track), then the sends into the
    /// others (`sendTo + target`).
    static let levelParam = 0
    /// LEVEL: 0...levelUnity = gain 0...1 (linear), levelUnity...100 = a
    /// boost of 0...levelBoostDb (kFxLevelUnity / kFxLevelBoostDb).
    static let levelUnity = 80
    static let levelBoostDb = 12.0
    static let sendToParam = 1
    /// MUTE (0 / 1): the return silent, LEVEL kept (the chip over LEVEL).
    static let muteParam = 10

    var letter: String { ["A", "B", "C"][rawValue] }
    var title: String { ["Reverb", "Delay", "Modulation"][rawValue] }
    var color: Color { [Color(hex: 0x5394A7), Color(hex: 0x378971), Color(hex: 0xA1764C)][rawValue] }
    /// The other two, in order (the section's cross-send knobs).
    var others: [DrumsFx] { DrumsFx.allCases.filter { $0 != self } }

    var specs: [DrumsFxParamSpec] { Self.allSpecs[rawValue] }

    private static let allSpecs: [[DrumsFxParamSpec]] = [
        [.init(name: "LEVEL", min: 0, max: 100, def: DrumsFx.levelUnity), .init(name: "", min: 0, max: 0, def: 0),
         .init(name: "FX B", min: 0, max: 100, def: 0), .init(name: "FX C", min: 0, max: 100, def: 0),
         .init(name: "TYPE", min: 0, max: 1, def: 0), .init(name: "PREDELAY", min: 0, max: 250, def: 30),
         .init(name: "SIZE", min: 0, max: 100, def: 50), .init(name: "DECAY", min: 0, max: 100, def: 59),
         .init(name: "DAMP", min: 0, max: 100, def: 30), .init(name: "WIDTH", min: 0, max: 100, def: 100),
         .init(name: "MUTE", min: 0, max: 1, def: 0)],
        [.init(name: "LEVEL", min: 0, max: 100, def: DrumsFx.levelUnity), .init(name: "FX A", min: 0, max: 100, def: 0),
         .init(name: "", min: 0, max: 0, def: 0), .init(name: "FX C", min: 0, max: 100, def: 0),
         .init(name: "SYNC", min: 0, max: 1, def: 1), .init(name: "TIME", min: 0, max: DrumsFx.delayDivisions.count - 1, def: 10),
         .init(name: "TIME", min: 1, max: 2000, def: 300), .init(name: "FEEDBACK", min: 0, max: 100, def: 40),
         .init(name: "WIDTH", min: 0, max: 100, def: 100), .init(name: "TONE", min: 0, max: 100, def: 50),
         .init(name: "MUTE", min: 0, max: 1, def: 0)],
        [.init(name: "LEVEL", min: 0, max: 100, def: DrumsFx.levelUnity), .init(name: "FX A", min: 0, max: 100, def: 0),
         .init(name: "FX B", min: 0, max: 100, def: 0), .init(name: "", min: 0, max: 0, def: 0),
         .init(name: "STAGES", min: 1, max: 6, def: 4), .init(name: "FREQ", min: 0, max: 100, def: 50),
         .init(name: "FEEDBACK", min: -100, max: 100, def: 0), .init(name: "SPREAD", min: 0, max: 100, def: 0),
         .init(name: "RATE", min: 0, max: 100, def: 40), .init(name: "DEPTH", min: 0, max: 100, def: 50),
         .init(name: "MUTE", min: 0, max: 1, def: 0)],
    ]

    // Own parameter indices (kReverb* / kDelay* / kPhaser*).
    /// kReverbTypePlate / kReverbTypeSpring.
    static let reverbTypePlate = 0, reverbTypeSpring = 1
    static let reverbType = 4, reverbPreDelay = 5, reverbSize = 6, reverbDecay = 7, reverbDamp = 8, reverbWidth = 9
    static let delaySync = 4, delayDivision = 5, delayTimeMs = 6, delayFeedback = 7, delayWidth = 8, delayTone = 9
    static let phaserStages = 4, phaserFreq = 5, phaserFeedback = 6, phaserSpread = 7, phaserRate = 8, phaserDepth = 9

    /// kDelayDivisionBeats' names.
    static let delayDivisions = ["1/64", "1/32T", "1/32", "1/16T", "1/32D", "1/16", "1/8T", "1/16D", "1/8",
                                 "1/4T", "1/8D", "1/4", "1/2T", "1/4D", "1/2", "1/2D", "1 bar"]

    /// FEEDBACK's slot in the delay's `knobParams` (its EQ button sits over it).
    static let delayFeedbackKnobIndex = 1

    /// The section's big knobs, left to right (LEVEL last).
    var knobParams: [Int] {
        switch self {
        case .reverb: return [Self.reverbPreDelay, Self.reverbSize, Self.reverbDecay, Self.reverbDamp, Self.reverbWidth, Self.levelParam]
        case .delay: return [Self.delayTimeMs, Self.delayFeedback, Self.delayWidth, Self.delayTone, Self.levelParam]
        case .phaser: return [Self.phaserStages, Self.phaserFreq, Self.phaserFeedback, Self.phaserSpread, Self.phaserRate,
                              Self.phaserDepth, Self.levelParam]
        }
    }

    /// The readout of `param` at `value`, in the engine's units.
    func label(_ param: Int, _ value: Int) -> String {
        if param == Self.levelParam { return Self.levelLabel(value) }
        if param == Self.muteParam { return value != 0 ? "ON" : "OFF" }
        if (Self.sendToParam..<Self.sendToParam + Self.count).contains(param) { return "\(value)" }
        switch (self, param) {
        case (.reverb, Self.reverbType): return value == Self.reverbTypeSpring ? "SPRING" : "PLATE"
        case (.reverb, Self.reverbPreDelay): return "\(value) ms"
        case (.reverb, Self.reverbDecay):
            return String(format: "%.1f s", 0.2 * pow(100.0, Double(value) / 100.0))
        case (.reverb, Self.reverbWidth), (.delay, Self.delayWidth), (.delay, Self.delayFeedback): return "\(value)%"
        case (.delay, Self.delaySync): return value != 0 ? "SYNC" : "FREE"
        case (.delay, Self.delayDivision): return Self.delayDivisions[min(max(value, 0), Self.delayDivisions.count - 1)]
        case (.delay, Self.delayTimeMs): return "\(value) ms"
        case (.delay, Self.delayTone):
            if value == 50 { return "FLAT" }
            if value < 50 { return "LP " + Self.hz(20000 * pow(300.0 / 20000, Double(50 - value) / 50)) }
            return "HP " + Self.hz(20 * pow(4000.0 / 20, Double(value - 50) / 50))
        case (.phaser, Self.phaserFreq): return Self.hz(1271 * pow(2, Double(value - 50) / 50 * 3.3))
        case (.phaser, Self.phaserFeedback): return value > 0 ? "+\(value)%" : "\(value)%"
        case (.phaser, Self.phaserRate):
            return String(format: "%.2f Hz", 0.6418 * pow(2, (1.27 * Double(value) - 64) / 12.9))
        case (.phaser, Self.phaserDepth): return String(format: "%.1f oct", 0.02625 * 1.27 * Double(value))
        default: return "\(value)"
        }
    }

    /// LEVEL in dB: 0 dB at `levelUnity`, the boost above (FxLevelGain).
    static func levelLabel(_ value: Int) -> String {
        guard value > 0 else { return "-inf dB" }
        let level = min(value, 100)
        let gain = level <= levelUnity ? Double(level) / Double(levelUnity)
            : pow(10, levelBoostDb * Double(level - levelUnity) / Double(100 - levelUnity) / 20)
        let db = 20 * log10(gain)
        return abs(db) < 0.05 ? "0.0 dB" : String(format: "%+.1f dB", db)
    }

    private static func hz(_ value: Double) -> String {
        value >= 1000 ? String(format: "%.1f kHz", value / 1000) : String(format: "%.0f Hz", value)
    }

    /// FREE delay TIME: knob position 0...1000 <-> 1...2000 ms (exponential).
    static let delayTimeKnobMax = 1000
    static func delayTimeMs(knob: Int) -> Int {
        Int(pow(2000.0, Double(min(max(knob, 0), delayTimeKnobMax)) / Double(delayTimeKnobMax)).rounded()).clamped(to: 1...2000)
    }
    static func delayTimeKnob(ms: Int) -> Int {
        Int((Double(delayTimeKnobMax) * log(Double(max(ms, 1))) / log(2000.0)).rounded()).clamped(to: 0...delayTimeKnobMax)
    }
}

/// A kit's SEND EFFECTS as the summary reads them (`engines[].fx`).
struct DrumsKitFx: Equatable {
    var sends: [[Int]] = Array(repeating: Array(repeating: 0, count: DrumsFx.count), count: DrumsStore.padsPerEngine)
    var params: [[Int]] = DrumsFx.allCases.map { $0.specs.map(\.def) }
    /// FX B's FEEDBACK EQ (`fx.eq`, the track EQ's object).
    var delayEq = EqSettings()

    func send(pad: Int, fx: Int) -> Int {
        guard sends.indices.contains(pad), sends[pad].indices.contains(fx) else { return 0 }
        return sends[pad][fx]
    }

    func param(_ fx: DrumsFx, _ param: Int) -> Int {
        guard params.indices.contains(fx.rawValue), params[fx.rawValue].indices.contains(param) else { return 0 }
        return params[fx.rawValue][param]
    }

    mutating func adopt(_ object: [String: Any]) {
        if let rows = object["sends"] as? [[Int]] {
            for (pad, row) in rows.prefix(DrumsStore.padsPerEngine).enumerated() {
                for (fx, value) in row.prefix(DrumsFx.count).enumerated() { sends[pad][fx] = value }
            }
        }
        if let rows = object["params"] as? [[Int]] {
            for (fx, row) in rows.prefix(DrumsFx.count).enumerated() {
                for (param, value) in row.prefix(DrumsFx.paramCount).enumerated() { params[fx][param] = value }
            }
        }
        if let eqObject = object["eq"], let eqData = try? JSONSerialization.data(withJSONObject: eqObject),
           let eq = try? JSONDecoder().decode(EqSettings.self, from: eqData) {
            delayEq = eq
        }
    }
}

// MARK: - Store: edits

extension DrumsStore {
    var kitFx: DrumsKitFx { engines[selectedEngine].fx }

    /// One FX parameter of the selected track's kit (`SetKitFx`; a drag
    /// coalesces in the engine's history).
    func setKitFx(_ fx: DrumsFx, _ param: Int, _ value: Int) {
        let value = value.clamped(to: fx.specs[param].range)
        guard engines[selectedEngine].fx.params[fx.rawValue][param] != value else { return }
        engines[selectedEngine].fx.params[fx.rawValue][param] = value
        hostedPatternEdit?(selectedEngine, DrumsPatternCommand.setKitFx.rawValue, [fx.rawValue, param, value])
    }

    /// Pad sends (`SetPadSend`), several = ONE undo step unless a gesture
    /// already holds one open.
    func applyPadSends(fx: Int, _ values: [(pad: Int, value: Int)]) {
        let changed = values.filter { engines[selectedEngine].fx.send(pad: $0.pad, fx: fx) != $0.value }
        guard !changed.isEmpty else { return }
        let grouped = changed.count > 1 && mixerKnobGesture == nil
        if grouped { beginPatternGesture() }
        for edit in changed {
            engines[selectedEngine].fx.sends[edit.pad][fx] = edit.value
            hostedPatternEdit?(selectedEngine, DrumsPatternCommand.setPadSend.rawValue, [edit.pad, fx, edit.value])
        }
        if grouped { endPatternGesture() }
    }
}

// MARK: - FX sections

/// The three stacked FX sections right of the pad rows (DrumsL.Mixer.fx*):
/// a title bar, the sampler's knobs in the FX colour, the switch chips
/// (TYPE over PREDELAY, SYNC over TIME) and the two cross sends.
struct DrumsFxSections: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore

    var body: some View {
        ForEach(DrumsFx.allCases) { fx in
            DrumsFxSection(store: store, drums: drums, fx: fx)
        }
    }
}

private struct DrumsFxSection: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore
    let fx: DrumsFx
    @Environment(\.oxoTheme) private var theme

    private typealias L = DrumsL.Mixer

    var body: some View {
        ZStack(alignment: .topLeading) {
            title
            ForEach(Array(fx.knobParams.enumerated()), id: \.offset) { index, param in
                knob(param, index: index)
            }
            switch fx {
            case .reverb: typeChip
            case .delay:
                syncChip
                feedbackEqButton
            case .phaser: EmptyView()
            }
            muteChip
            ForEach(Array(fx.others.enumerated()), id: \.offset) { slot, target in
                crossSend(target, slot: slot)
            }
        }
    }

    private var title: some View {
        let rect = L.fxTitle(fx.rawValue)
        return HStack(spacing: 7) {
            Rectangle().fill(fx.color).frame(width: 3)
            Text("FX \(fx.letter) - \(fx.title)")
                .font(.system(size: 9.5, weight: .semibold))
                .kerning(0.6)
                .foregroundStyle(theme.color(.seqLabels))
            Spacer(minLength: 0)
        }
        .frame(width: rect.w, height: rect.h)
        .background(theme.color(.seqButtonBg))
        .clipShape(RoundedRectangle(cornerRadius: 2))
        .allowsHitTesting(false)
        .oxoPlace(rect)
    }

    private func readout(_ param: Int, _ value: Int) {
        let name = param == DrumsFx.delayTimeMs && fx == .delay ? "TIME" : fx.specs[param].name
        store.showLastChangedControl(name: "FX \(fx.letter) \(name)", value: fx.label(param, value))
    }

    /// A big knob; the delay's TIME follows SYNC (a division, or ms through
    /// the exponential knob law).
    @ViewBuilder private func knob(_ param: Int, index: Int) -> some View {
        let rect = L.fxKnob(fx.rawValue, index)
        if fx == .phaser && param == DrumsFx.phaserStages {
            stagesMenu(index: index, rect: rect)
        } else if fx == .delay && param == DrumsFx.delayTimeMs {
            if drums.kitFx.param(.delay, DrumsFx.delaySync) != 0 {
                bigKnob(label: "TIME", param: DrumsFx.delayDivision, rect: rect)
            } else {
                OxoKnob(
                    label: "TIME",
                    value: Binding(
                        get: { DrumsFx.delayTimeKnob(ms: drums.kitFx.param(.delay, DrumsFx.delayTimeMs)) },
                        set: { drums.setKitFx(.delay, DrumsFx.delayTimeMs, DrumsFx.delayTimeMs(knob: $0)) }),
                    range: 0...DrumsFx.delayTimeKnobMax,
                    color: fx.color,
                    onValueChanged: { readout(DrumsFx.delayTimeMs, DrumsFx.delayTimeMs(knob: $0)) },
                    onDoubleTap: {
                        let def = fx.specs[DrumsFx.delayTimeMs].def
                        drums.setKitFx(.delay, DrumsFx.delayTimeMs, def)
                        readout(DrumsFx.delayTimeMs, def)
                    })
                    .oxoPlace(rect)
            }
        } else {
            bigKnob(label: fx.specs[param].name, param: param, rect: rect)
        }
    }

    /// The phaser's STAGES as a menu (Phazor's 3 x 2 grid): the knob label
    /// on top, a cell per stage count, the selected one in the FX colour.
    private func stagesMenu(index: Int, rect: OxoRect) -> some View {
        let param = DrumsFx.phaserStages
        let current = drums.kitFx.param(.phaser, param)
        return ZStack(alignment: .topLeading) {
            Text("STAGES")
                .font(.system(size: 7.9, weight: .semibold))
                .kerning(0.9)
                .foregroundStyle(theme.color(.knobLabel))
                .fixedSize()
                .frame(width: rect.w, height: 10)
                .oxoPlace(OxoRect(rect.x, rect.y, rect.w, 10))
            ForEach(1...6, id: \.self) { stage in
                let lit = stage == current
                Button(action: {
                    withoutAnimation { drums.setKitFx(.phaser, param, stage) }
                    readout(param, stage)
                }) {
                    Text("\(stage)")
                        .font(.system(size: 8, weight: .bold).monospacedDigit())
                        .foregroundStyle(lit ? Color(hex: 0x101012) : theme.color(.chipText).opacity(0.75))
                        .frame(maxWidth: .infinity, maxHeight: .infinity)
                        .background(lit ? fx.color : theme.color(.chipBg))
                        .overlay(RoundedRectangle(cornerRadius: 1.8).strokeBorder(theme.color(.chipBorder), lineWidth: 1))
                        .clipShape(RoundedRectangle(cornerRadius: 1.8))
                        .contentShape(Rectangle())
                }
                .buttonStyle(OxoInstantButtonStyle())
                .oxoHoverReadout { readout(param, current) }
                .oxoPlace(L.fxStagesCell(fx.rawValue, index, stage: stage))
            }
        }
    }

    private func bigKnob(label: String, param: Int, rect: OxoRect) -> some View {
        let spec = fx.specs[param]
        return OxoKnob(
            label: label,
            value: Binding(get: { drums.kitFx.param(fx, param) }, set: { drums.setKitFx(fx, param, $0) }),
            range: spec.range,
            color: fx.color,
            markerCount: spec.range.count <= 11 ? spec.range.count : 11,
            onValueChanged: { readout(param, $0) },
            onDoubleTap: {
                drums.setKitFx(fx, param, spec.def)
                readout(param, spec.def)
            })
            .oxoPlace(rect)
    }

    /// REVERB TYPE (the CHORUS chip's look): a click flips PLATE / SPRING.
    private var typeChip: some View {
        let type = drums.kitFx.param(.reverb, DrumsFx.reverbType)
        return DrumsFxChip(label: fx.label(DrumsFx.reverbType, type), lit: true) {
            let next = type == DrumsFx.reverbTypeSpring ? DrumsFx.reverbTypePlate : DrumsFx.reverbTypeSpring
            drums.setKitFx(.reverb, DrumsFx.reverbType, next)
            readout(DrumsFx.reverbType, next)
        }
        .oxoPlace(L.fxChip(fx.rawValue, over: 0))
    }

    /// DELAY SYNC: TIME in tempo divisions (lit) or milliseconds.
    private var syncChip: some View {
        let sync = drums.kitFx.param(.delay, DrumsFx.delaySync) != 0
        return DrumsFxChip(label: "SYNC", lit: sync) {
            drums.setKitFx(.delay, DrumsFx.delaySync, sync ? 0 : 1)
            readout(DrumsFx.delaySync, sync ? 0 : 1)
        }
        .oxoPlace(L.fxChip(fx.rawValue, over: 0))
    }

    /// MUTE over LEVEL (the SYNC chip's look, `mute_active` while ON).
    private var muteChip: some View {
        let mute = drums.kitFx.param(fx, DrumsFx.muteParam) != 0
        return DrumsFxChip(label: "MUTE", lit: mute, litFill: theme.color(.muteActive)) {
            drums.setKitFx(fx, DrumsFx.muteParam, mute ? 0 : 1)
            readout(DrumsFx.muteParam, mute ? 0 : 1)
        }
        .oxoPlace(L.fxChip(fx.rawValue, over: fx.knobParams.count - 1))
    }

    /// FEEDBACK EQ (the track EQ button's look, over FEEDBACK): click =
    /// open the kit's delay EQ, Option-click (iPad: hold) = ON / OFF; lit
    /// while ON.
    private var feedbackEqButton: some View {
        let engine = drums.selectedEngine
        let toggle = {
            withoutAnimation { drums.toggleDelayEqPower(engine) }
            store.showLastChangedControl(name: "FX B EQ", value: drums.engines[engine].fx.delayEq.on ? "ON" : "OFF")
        }
        return Button(action: {
            #if !canImport(UIKit)
            if NSEvent.modifierFlags.contains(.option) {
                toggle()
                return
            }
            #endif
            withoutAnimation { drums.openDelayEq(engine, panel: store) }
        }) {
            Text("EQ")
                .font(.system(size: 7.2, weight: .semibold))
                .kerning(0.4)
                .lineLimit(1)
        }
        .buttonStyle(WaveStripButtonStyle(lit: drums.kitFx.delayEq.on))
        #if canImport(UIKit)
        .highPriorityGesture(LongPressGesture(minimumDuration: 0.5).onEnded { _ in toggle() })
        #endif
        .oxoPlace(L.fxEqButton(fx.rawValue, over: DrumsFx.delayFeedbackKnobIndex))
    }

    /// The send from this FX into `target`: its label + a mini knob in the
    /// TARGET's colour.
    private func crossSend(_ target: DrumsFx, slot: Int) -> some View {
        let param = DrumsFx.sendToParam + target.rawValue
        let rect = L.fxCross(fx.rawValue, slot: slot)
        return VStack(spacing: 4) {
            Text("FX \(target.letter)")
                .font(.system(size: 7.2, weight: .semibold))
                .kerning(0.6)
                .foregroundStyle(target.color)
                .fixedSize()
            OxoMiniKnob(
                value: Binding(get: { drums.kitFx.param(fx, param) }, set: { drums.setKitFx(fx, param, $0) }),
                range: 0...100,
                tint: target.color,
                onValueChanged: { store.showLastChangedControl(name: "FX \(fx.letter) > FX \(target.letter)", value: "\($0)") },
                onDoubleTap: {
                    drums.setKitFx(fx, param, 0)
                    store.showLastChangedControl(name: "FX \(fx.letter) > FX \(target.letter)", value: "0")
                })
                .frame(width: L.fxCrossKnobSize, height: L.fxCrossKnobSize)
        }
        .frame(width: rect.w, height: rect.h, alignment: .top)
        .oxoPlace(rect)
    }
}

/// The sampler's switch chip (CHORUS / FILTER ON look): dim label while
/// off; with `litFill`, ON = that fill + `accent_text` (MUTE).
private struct DrumsFxChip: View {
    let label: String
    let lit: Bool
    var litFill: Color? = nil
    let action: () -> Void
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        Button(action: { withoutAnimation(action) }) {
            Text(label)
                .font(.system(size: 7.2, weight: .semibold))
                .kerning(0.7)
                .foregroundStyle(lit && litFill != nil ? theme.color(.accentText) : theme.color(.chipText).opacity(lit ? 1 : 0.35))
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(lit ? litFill ?? theme.color(.chipBg) : theme.color(.chipBg))
                .overlay(RoundedRectangle(cornerRadius: 1.8).strokeBorder(theme.color(.chipBorder), lineWidth: 1))
                .clipShape(RoundedRectangle(cornerRadius: 1.8))
                .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
    }
}
