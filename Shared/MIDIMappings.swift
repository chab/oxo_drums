//
//  MIDIMappings.swift
//  Shared between the standalone app and the AU extension.
//
//  Global MIDI-learn CC mappings (element -> CC number, 0 = unassigned).
//  Plugin-global: NOT part of the preset. Persisted in the app-group
//  defaults, so the table survives app upgrades and is shared by every
//  plugin instance; deleting the app clears it. Nothing is mapped by
//  default: hosts/controllers replay controller state (mod wheel = 0) on
//  session load, so a factory mapping would silently reset parameters.
//
//  The rawValue order is the wire format of the engine's flat mapping
//  buffer AND the C++ MidiMapElement enum in EngineCore/MidiMap.hpp.
//  KEEP IN SYNC (alphabetical element ids).
//

import Foundation

enum MIDILearnElement: Int, CaseIterable, Codable {
    case coarse = 0
    case envAttack
    case envRelease
    case filterGain
    case filterHpf
    case filterLpf
    case fine
    case lfoDelay
    case lfoDepth
    case lfoRate
    case mute
    case octave
    case outputLevel
    case outputPan
    case outputSpread
    case sampleEndPm
    case sampleLoopPm
    case sampleStartPm
    case scene1
    case scene2
    case scene3
    case scene4
    case scene5
    case scene6
    case scene7
    case scene8
    case solo
    case envDecay
    case envSustain
    case filterEnv
    case filterLpfReso
    case filterKeyToLpf
    case filterBypass
    /// Capture switch (absolute, no slot field): CC >= 64 records, < 64
    /// stops. The host adapter acts on it; the UI only mirrors the state.
    case record
    /// Single-cycle wavetable POSITION: permille of the wave range, DERIVED
    /// from / written into the trim (`SampleSlot.wavePositionPermille`).
    case wavePosition
    /// TRIM START / TRIM END: permille of the whole file, DERIVED from / written
    /// into `sampleStartSmpl` / `sampleEndSmpl` (`SampleSlot.trimStartPermille`…).
    case trimStart
    case trimEnd
    /// SAMPLE DELAY: the knob POSITION (+-1000, cubic law), DERIVED from /
    /// written into `outputSampleDelay` (real samples).
    case sampleDelay
    /// ENV2, the filter's own ADSR (the mini knobs over the amp ADSR).
    case env2Attack
    case env2Decay
    case env2Sustain
    case env2Release
    /// The selected pad's mixer SEND FX A / B / C: KIT fields (the kit's
    /// `fx.sends`), not slot ones — the engine applies them and writes the
    /// document itself; the slot accessors below read 0 / write nothing.
    case sendA
    case sendB
    case sendC
    /// Global elements (always received whatever track/pad is selected).
    case masterOutput
    case track1Level
    case track2Level
    case track3Level
    case track4Level
    case track1Mute
    case track2Mute
    case track3Mute
    case track4Mute

    /// The 8 sequencer scene buttons: ABSOLUTE elements — no slot, and the
    /// CC's channel is ignored (one pad controller channel reaches all 8).
    /// The sampler engine only detects them; the sequencer does the launching.
    static let scenes: [MIDILearnElement] = [
        .scene1, .scene2, .scene3, .scene4, .scene5, .scene6, .scene7, .scene8,
    ]

    static func scene(_ index: Int) -> MIDILearnElement? {
        scenes.indices.contains(index) ? scenes[index] : nil
    }

    var sceneIndex: Int? {
        Self.scenes.firstIndex(of: self)
    }

    static let sends: [MIDILearnElement] = [.sendA, .sendB, .sendC]

    /// The send of FX `fx` (0 A .. 2 C).
    static func send(_ fx: Int) -> MIDILearnElement? {
        sends.indices.contains(fx) ? sends[fx] : nil
    }

    var isPadSend: Bool { Self.sends.contains(self) }

    static let trackLevels: [MIDILearnElement] = [
        .track1Level, .track2Level, .track3Level, .track4Level,
    ]

    static func trackLevel(_ engine: Int) -> MIDILearnElement? {
        trackLevels.indices.contains(engine) ? trackLevels[engine] : nil
    }

    static let trackMutes: [MIDILearnElement] = [
        .track1Mute, .track2Mute, .track3Mute, .track4Mute,
    ]

    static func trackMute(_ engine: Int) -> MIDILearnElement? {
        trackMutes.indices.contains(engine) ? trackMutes[engine] : nil
    }

    /// Stable persistence key (the MIDI_MAPPINGS hash key).
    var id: String {
        switch self {
        case .coarse: return "coarse"
        case .envAttack: return "env1_attack"
        case .envRelease: return "env1_release"
        case .filterGain: return "filter_gain"
        case .filterHpf: return "filter_hpf"
        case .filterLpf: return "filter_lpf"
        case .fine: return "fine"
        case .lfoDelay: return "lfo_delay"
        case .lfoDepth: return "lfo_depth"
        case .lfoRate: return "lfo_rate"
        case .mute: return "mute"
        case .octave: return "octave"
        case .outputLevel: return "output_level"
        case .outputPan: return "output_pan"
        case .outputSpread: return "output_spread"
        case .sampleEndPm: return "sample_end_pm"
        case .sampleLoopPm: return "sample_loop_pm"
        case .sampleStartPm: return "sample_start_pm"
        case .scene1: return "scene_1"
        case .scene2: return "scene_2"
        case .scene3: return "scene_3"
        case .scene4: return "scene_4"
        case .scene5: return "scene_5"
        case .scene6: return "scene_6"
        case .scene7: return "scene_7"
        case .scene8: return "scene_8"
        case .solo: return "solo"
        case .envDecay: return "env1_decay"
        case .envSustain: return "env1_sustain"
        case .filterEnv: return "filter_env"
        case .filterLpfReso: return "filter_lpf_reso"
        case .filterKeyToLpf: return "filter_key_to_lpf"
        case .filterBypass: return "filter_bypass"
        case .record: return "record"
        case .wavePosition: return "wave_position"
        case .trimStart: return "trim_start"
        case .trimEnd: return "trim_end"
        case .sampleDelay: return "output_sample_delay"
        case .env2Attack: return "env2_attack"
        case .env2Decay: return "env2_decay"
        case .env2Sustain: return "env2_sustain"
        case .env2Release: return "env2_release"
        case .sendA: return "send_a"
        case .sendB: return "send_b"
        case .sendC: return "send_c"
        case .masterOutput: return "master_output"
        case .track1Level: return "track_1_level"
        case .track2Level: return "track_2_level"
        case .track3Level: return "track_3_level"
        case .track4Level: return "track_4_level"
        case .track1Mute: return "track_1_mute"
        case .track2Mute: return "track_2_mute"
        case .track3Mute: return "track_3_mute"
        case .track4Mute: return "track_4_mute"
        }
    }

    /// "Last changed" strip label, matching the manual-edit names.
    var displayName: String {
        switch self {
        case .coarse: return "COARSE"
        case .envAttack: return "ENV1 ATTACK"
        case .envRelease: return "ENV1 RELEASE"
        case .filterGain: return "GAIN"
        case .filterHpf: return "HPF"
        case .filterLpf: return "LPF"
        case .fine: return "FINE"
        case .lfoDelay: return "DELAY"
        case .lfoDepth: return "DEPTH"
        case .lfoRate: return "SPEED"
        case .mute: return "MUTE"
        case .octave: return "OCTAVE"
        case .outputLevel: return "LEVEL"
        case .outputPan: return "PAN"
        case .outputSpread: return "SPREAD"
        case .sampleEndPm: return "END"
        case .sampleLoopPm: return "LOOP"
        case .sampleStartPm: return "START"
        case .solo: return "SOLO"
        case .envDecay: return "ENV1 DECAY"
        case .envSustain: return "ENV1 SUSTAIN"
        case .filterEnv: return "ENV AMOUNT"
        case .filterLpfReso: return "RES"
        case .filterKeyToLpf: return "KEY > LPF"
        case .filterBypass: return "FILTER"
        case .record: return "REC"
        case .wavePosition: return "SLICE"
        case .trimStart: return "TRIM START"
        case .trimEnd: return "TRIM END"
        case .sampleDelay: return "SAMPLE DELAY"
        case .env2Attack: return "ENV2 ATTACK"
        case .env2Decay: return "ENV2 DECAY"
        case .env2Sustain: return "ENV2 SUSTAIN"
        case .env2Release: return "ENV2 RELEASE"
        case .sendA: return "SEND FX A"
        case .sendB: return "SEND FX B"
        case .sendC: return "SEND FX C"
        case .masterOutput: return "VOLUME"
        case .track1Level: return "TRACK 1 LEVEL"
        case .track2Level: return "TRACK 2 LEVEL"
        case .track3Level: return "TRACK 3 LEVEL"
        case .track4Level: return "TRACK 4 LEVEL"
        case .track1Mute: return "TRACK 1 MUTE"
        case .track2Mute: return "TRACK 2 MUTE"
        case .track3Mute: return "TRACK 3 MUTE"
        case .track4Mute: return "TRACK 4 MUTE"
        case .scene1, .scene2, .scene3, .scene4, .scene5, .scene6, .scene7, .scene8:
            return "SCENE \((sceneIndex ?? 0) + 1)"
        }
    }

    /// The slot field an element drives. MUTE / SOLO are `Bool` on the slot
    /// while every value crossing the engine boundary is an Int (their engine
    /// range is {0, 1}, so a mapped CC thresholds at 64) — read and write
    /// through `value(in:)` / `apply(_:to:)` instead of key-pathing directly.
    private enum Target {
        case int(WritableKeyPath<SampleSlot, Int>)
        case bool(WritableKeyPath<SampleSlot, Bool>)
        /// A switch whose slot field stores the OPPOSITE of what the user
        /// sees: FILTER reads ON at 1 (CC >= 64) but the field is the bypass.
        case invertedBool(WritableKeyPath<SampleSlot, Bool>)
        /// No slot field at all: the scene buttons (the sequencer acts on
        /// them), REC, the pad sends (kit fields).
        case absolute
        /// Computed from several slot fields (POSITION / TRIM START / TRIM
        /// END <-> the trim). Read and written through `derivedValue(in:)` /
        /// `applyDerived(_:to:)`.
        case derived
    }

    private var target: Target {
        switch self {
        case .coarse: return .int(\.coarse)
        case .envAttack: return .int(\.envAttack)
        case .envRelease: return .int(\.envRelease)
        case .filterGain: return .int(\.filterGain)
        case .filterHpf: return .int(\.filterHpf)
        case .filterLpf: return .int(\.filterLpf)
        case .fine: return .int(\.fine)
        case .lfoDelay: return .int(\.lfoDelay)
        case .lfoDepth: return .int(\.lfoDepth)
        case .lfoRate: return .int(\.lfoRate)
        case .mute: return .bool(\.mute)
        case .octave: return .int(\.octave)
        case .outputLevel: return .int(\.outputLevel)
        case .outputPan: return .int(\.outputPan)
        case .outputSpread: return .int(\.outputSpread)
        case .sampleEndPm: return .int(\.sampleEndPm)
        case .sampleLoopPm: return .int(\.sampleLoopPm)
        case .sampleStartPm: return .int(\.sampleStartPm)
        case .solo: return .bool(\.solo)
        case .envDecay: return .int(\.envDecay)
        case .envSustain: return .int(\.envSustain)
        case .filterEnv: return .int(\.filterEnv)
        case .filterLpfReso: return .int(\.filterLpfReso)
        case .filterKeyToLpf: return .int(\.filterKeyToLpf)
        case .filterBypass: return .invertedBool(\.filterBypass)
        case .env2Attack: return .int(\.env2Attack)
        case .env2Decay: return .int(\.env2Decay)
        case .env2Sustain: return .int(\.env2Sustain)
        case .env2Release: return .int(\.env2Release)
        case .record, .scene1, .scene2, .scene3, .scene4, .scene5, .scene6, .scene7, .scene8,
             .sendA, .sendB, .sendC,
             .masterOutput, .track1Level, .track2Level, .track3Level, .track4Level,
             .track1Mute, .track2Mute, .track3Mute, .track4Mute:
            return .absolute
        case .wavePosition, .trimStart, .trimEnd, .sampleDelay: return .derived
        }
    }

    func value(in slot: SampleSlot) -> Int {
        switch target {
        case .int(let keyPath): return slot[keyPath: keyPath]
        case .bool(let keyPath): return slot[keyPath: keyPath] ? 1 : 0
        case .invertedBool(let keyPath): return slot[keyPath: keyPath] ? 0 : 1
        case .absolute: return 0
        case .derived: return derivedValue(in: slot)
        }
    }

    func apply(_ value: Int, to slot: inout SampleSlot) {
        switch target {
        case .int(let keyPath): slot[keyPath: keyPath] = value
        case .bool(let keyPath): slot[keyPath: keyPath] = value != 0
        case .invertedBool(let keyPath): slot[keyPath: keyPath] = value == 0
        case .absolute: break
        case .derived: applyDerived(value, to: &slot)
        }
    }

    var isDerived: Bool {
        if case .derived = target { return true }
        return false
    }

    private func derivedValue(in slot: SampleSlot) -> Int {
        switch self {
        case .wavePosition: return slot.wavePositionPermille
        case .trimStart: return slot.trimStartPermille
        case .trimEnd: return slot.trimEndPermille
        case .sampleDelay: return SampleSlot.sampleDelayKnobPosition(samples: slot.outputSampleDelay)
        default: return 0
        }
    }

    /// false = not derived, or the stored value did not move (a CC's permille
    /// rarely equals the trim's own readback exactly, so the FRAMES decide;
    /// several delay knob positions share a sample count, so the SAMPLES do).
    @discardableResult
    func applyDerived(_ value: Int, to slot: inout SampleSlot) -> Bool {
        switch self {
        case .wavePosition:
            return slot.setTrimToWave(SampleSlot.waveIndex(forPermille: value, waveCount: slot.waveCount))
        case .trimStart: return slot.setTrimStartPermille(value)
        case .trimEnd: return slot.setTrimEndPermille(value)
        case .sampleDelay:
            let samples = SampleSlot.sampleDelaySamples(knobPosition: value)
            guard samples != slot.outputSampleDelay else { return false }
            slot.outputSampleDelay = samples
            return true
        default: return false
        }
    }

    /// "Last changed" strip value for a derived move, from the slot it landed in.
    func derivedDisplayValue(in slot: SampleSlot) -> String {
        switch self {
        case .wavePosition: return slot.wavePositionLabel
        case .trimStart: return "\(slot.sampleStartSmpl)"
        case .trimEnd: return "\(slot.sampleEndSmpl)"
        case .sampleDelay: return SampleSlot.sampleDelayLabel(slot.outputSampleDelay)
        default: return ""
        }
    }

    /// "Last changed" strip value for a mapped move.
    func displayValue(_ value: Int) -> String {
        switch target {
        case .int:
            // LPF / ENV are x10 fields: read out in knob units, one decimal.
            if self == .filterLpf || self == .filterEnv {
                return String(format: "%.1f", Double(value) / Double(SampleSlot.filterFineScale))
            }
            return "\(value)"
        case .bool, .invertedBool: return value != 0 ? "ON" : "OFF"
        case .derived: return "\(value)"
        case .absolute:
            if self == .record { return value != 0 ? "ON" : "OFF" }
            if isPadSend { return "\(value)" }
            return value != 0 ? "LAUNCH" : "—"
        }
    }
}

/// Element -> CC table with app-group persistence and the engine buffer
/// encoding. Value 0 = unassigned; CC 0 (Bank Select) can't be learned.
struct MIDIMappings: Equatable {
    private(set) var ccByElement: [MIDILearnElement: Int]

    static let appGroupID = "group.com.oxo.music.oxodrums"
    static let defaultsKey = "midi_mappings_v1"

    /// First-install default: nothing learned.
    static var factoryDefault: MIDIMappings {
        MIDIMappings(ccByElement: [:])
    }

    func cc(for element: MIDILearnElement) -> Int {
        ccByElement[element] ?? 0
    }

    mutating func learn(element: MIDILearnElement, cc: Int) {
        guard (1...127).contains(cc) else { return }
        ccByElement[element] = cc
    }

    mutating func unlearn(element: MIDILearnElement) {
        ccByElement.removeValue(forKey: element)
    }

    /// Flat buffer for the kernel: one CC per element, enum order.
    var engineBuffer: [Int32] {
        MIDILearnElement.allCases.map { Int32(cc(for: $0)) }
    }

    // MARK: - Persistence (app-group defaults)

    static func load() -> MIDIMappings {
        guard let stored = OxoStorage.sharedDefaults.dictionary(forKey: defaultsKey) as? [String: Int] else {
            return .factoryDefault
        }
        var mappings = MIDIMappings(ccByElement: [:])
        for element in MIDILearnElement.allCases {
            if let cc = stored[element.id], (1...127).contains(cc) {
                mappings.ccByElement[element] = cc
            }
        }
        return mappings
    }

    func save() {
        let defaults = OxoStorage.sharedDefaults
        var stored: [String: Int] = [:]
        for element in MIDILearnElement.allCases {
            stored[element.id] = cc(for: element)
        }
        defaults.set(stored, forKey: Self.defaultsKey)
    }
}
