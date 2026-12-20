//
//  DrumsStore.swift
//  Oxo Drums — the Swift side of the DOCUMENT (DrumsCore PresetDoc, owned by
//  the engine's C++ DocumentHost; see AGENTS.md "mac VST3").
//
//  The store keeps a cheap SUMMARY of the document (names, selection, per
//  pad has-sample / choke / key) as its model and the Drums view state; every
//  edit is a hook into the engine (`hosted*` closures, installed by the VST3
//  bridge), which mutates the document, pushes what changed into the kernel
//  and bumps its revision counter — the bridge's poll then hands a fresh
//  summary back through `applySummary`. Nothing here is the truth.
//
//  The Oxo Simple panel (SampleStore) edits the SELECTED pad; selecting a pad
//  goes through the bridge, which flushes the panel's edits into the old pad
//  first and reloads the panel from the new one.
//

import Foundation
import SwiftUI
#if os(macOS)
import AppKit
#else
import UIKit
#endif

/// The engine's report for a Geist file import (hook `importGeistFile`).
struct DrumsGeistImportResult {
    enum Status: Int { case success = 0, unreadable = 1, notGeist = 2, loadFailed = 3 }
    var status: Status
    /// "preset" / "kit" / "pad" ("" when the file was not recognized).
    var kind = ""
    /// The Geist file's folder (where missing samples should be put under).
    var folder = ""
    /// File names of the samples the engine could not find.
    var missingSamples: [String] = []
    /// File names found but in a format we cannot read (Geist's REX2 loops).
    var unsupportedSamples: [String] = []

    init(status: Status) { self.status = status }

    /// The engine's report JSON; nil when it does not parse.
    init?(json data: Data) {
        guard let object = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
              let status = Status(rawValue: object["status"] as? Int ?? -1) else { return nil }
        self.status = status
        kind = object["kind"] as? String ?? ""
        folder = object["folder"] as? String ?? ""
        missingSamples = object["missing"] as? [String] ?? []
        unsupportedSamples = object["unsupported"] as? [String] ?? []
    }
}

/// One track of a preset FILE (hook `trackList`): the Browser's "Import into
/// Track N" rows. `empty` = no sample, no step (greyed).
struct DrumsTrackListEntry: Equatable {
    var name: String
    var empty: Bool
}

/// What a track Initialize resets — the C++ `oxo::drums::EngineInitScope`
/// (the `initializeEngine` hook's `scope`), same raw values.
enum DrumsEngineInitScope: Int {
    case track = 0, sequencer, kit
}

/// One MIXER strip edit (the engine's `SetPadMix`).
struct DrumsPadMixEdit: Equatable {
    enum Field: Int { case level = 0, output }
    var pad: Int
    var field: Field
    var value: Int
}

struct DrumsPadInfo: Equatable {
    var name = ""
    var hasSample = false
    /// A sample FILE of the pad was not found when the document loaded (the
    /// ref is kept, the pad is silent): the cell says so.
    var missing = false
    var sampleBytes = 0
    /// Layer 0's FILE (absolute; "" = no sample / no file yet): "Show in Finder".
    var samplePath = ""
    var chokeGroup = 0
    var key = 36
    var mute = false
    var solo = false
    /// The MIXER strip: the slot's LEVEL (0..100) and OUTPUT (0 TRACK, 1..7 OUT n).
    var level = 100
    var output = 0
    /// ROUND-ROBIN layers: how many, which one the panel shows, the names
    /// (only sent with 2+ layers).
    var layerCount = 0
    var visibleLayer = 0
    var layerNames: [String] = []
}

// MARK: - Sequencer model (DrumsCore/DrumsDocument.hpp lanes, mirrored)

/// PAD PLAY MODE (the pads bar's first chip; C++ `oxo::drums::PadPlayMode`,
/// same raw values): host keys on the selected track's channel play the
/// SELECTED pad CHROMATICALLY, one note at a time (60 = the pad as tuned;
/// REC writes PITCH + OCTAVE). Session state, OFF at every editor open.
enum DrumsPadPlayMode: Int {
    case off = 0, chromatic
}

/// The lanes of a pad in a pattern (`LaneKind`), in the codec's ORDER (the
/// C++ enum indexes `lanes[]` by it — keep the two in step): the fixed
/// lanes, then one MODULATION lane per sampler control target, every one
/// live at once (a lane whose steps are all default emits nothing).
enum DrumsLaneKind: Int, CaseIterable, Identifiable {
    case gate = 0, velocity, length, pitch, octave, probability
    /// 0 OFF, 1 HOLD (the note holds to the next gate), 2 LEGATO (overlap):
    /// the steps core's tie lane, a 3-state toggle lane.
    case hold
    /// SHIFT: -90..90 = hundredths of a step, the whole step plays later /
    /// earlier. REPEATS: 1..4 hits inside the step's first step.
    case shift, repeats
    /// Modulation lanes: -100..100 offsets of the pad's knob, except
    /// `position` = the 1-based SLICE of the pad's single-cycle grid (0 = the
    /// trim's own wave) — the range follows the pad, see `range(waveCount:)`.
    /// `sendA` / `sendB` / `sendC` offset the pad's mixer sends.
    case start, end, loop, loopMode, position, sampleDelay, hpf, lpf, attack1, decay1, release1, attack2, decay2, release2, pan, level
    case sendA, sendB, sendC
    var id: Int { rawValue }

    var key: String {
        switch self {
        case .gate: return "gate"
        case .velocity: return "velocity"
        case .length: return "length"
        case .pitch: return "pitch"
        case .octave: return "octave"
        case .probability: return "probability"
        case .hold: return "hold"
        case .shift: return "shift"
        case .repeats: return "repeats"
        case .start: return "start"
        case .end: return "end"
        case .loop: return "loop"
        case .loopMode: return "loop_mode"
        case .position: return "position"
        case .sampleDelay: return "sample_delay"
        case .hpf: return "hpf"
        case .lpf: return "lpf"
        case .attack1: return "attack1"
        case .decay1: return "decay1"
        case .release1: return "release1"
        case .attack2: return "attack2"
        case .decay2: return "decay2"
        case .release2: return "release2"
        case .pan: return "pan"
        case .level: return "level"
        case .sendA: return "send_a"
        case .sendB: return "send_b"
        case .sendC: return "send_c"
        }
    }

    var label: String {
        switch self {
        case .gate: return "Gate"
        case .velocity: return "Velocity"
        case .length: return "Length"
        case .pitch: return "Pitch"
        case .octave: return "Octave"
        case .probability: return "Probability"
        case .hold: return "Hold/Legato"
        case .shift: return "Shift"
        case .repeats: return "Repeats"
        case .start: return "START"
        case .end: return "END"
        case .loop: return "LOOP"
        case .loopMode: return "LOOP MODE"
        case .position: return "SLICE"
        case .sampleDelay: return "SAMPLE DELAY"
        case .hpf: return "HPF"
        case .lpf: return "LPF"
        case .attack1: return "ATTACK1"
        case .decay1: return "DECAY1"
        case .release1: return "RELEASE1"
        case .attack2: return "ATTACK2"
        case .decay2: return "DECAY2"
        case .release2: return "RELEASE2"
        case .pan: return "PAN"
        case .level: return "LEVEL"
        case .sendA: return "SEND FX A"
        case .sendB: return "SEND FX B"
        case .sendC: return "SEND FX C"
        }
    }

    var isModulation: Bool { rawValue >= DrumsLaneKind.start.rawValue }

    /// Lanes whose value is a continuous offset the sampler can SLEW
    /// (`LaneIsSmoothable`): the modulation lanes minus the discrete ones.
    var isSmoothable: Bool {
        isModulation && self != .position && self != .loopMode && self != .sampleDelay
    }

    /// `LaneRangeFor`: min, max (the codec's clamp).
    var range: ClosedRange<Int> {
        switch self {
        case .gate: return 0...DrumsStore.stepCount // 0 = no note, else its NOTE LENGTH in steps
        case .velocity: return 0...127
        case .length: return 0...100
        case .pitch: return -12...12
        case .octave: return -3...3
        case .probability: return 0...8
        case .hold: return 0...2
        case .shift: return -90...90
        case .repeats: return 1...4
        case .position: return 0...200
        default: return -100...100
        }
    }

    /// The range the LANE shows and paints for a pad: POSITION spans the
    /// pad's slices (0 = the trim's wave, 1..N), no grid = 0 only.
    func range(waveCount: Int) -> ClosedRange<Int> {
        self == .position ? 0...max(waveCount, 0) : range
    }

    /// A toggle lane: a click cycles the step's states, no value bars.
    var isToggle: Bool { self == .hold }

    /// The step's value as the lane shows it above the bar (Steps' labels).
    func valueLabel(_ value: Int) -> String {
        switch self {
        case .gate: return value != 0 ? "ON" : ""
        case .hold: return ["", "HOLD", "LEG"][min(max(value, 0), 2)]
        case .probability:
            let labels = ["1/1", "1/2", "2/2", "1/4", "2/4", "3/4", "4/4", "1/8", "8/8"]
            return labels.indices.contains(value) ? labels[value] : "\(value)"
        case .velocity, .length: return "\(value)"
        case .repeats: return "x\(value)"
        case .position: return value > 0 ? "\(value)" : "–"
        case .loopMode:
            // ±25 per mode (the sampler's law): the step reads as a mode offset.
            let modes = value > 0 ? (value + 12) / 25 : (value - 12) / 25
            return modes > 0 ? "+\(modes)" : "\(modes)"
        default: return value > 0 ? "+\(value)" : "\(value)"
        }
    }

    var defaultValue: Int {
        switch self {
        case .velocity: return 100
        case .length: return 75
        case .repeats: return 1
        default: return 0
        }
    }

    /// Drawn from the centre line (negative values hang down).
    var isBipolar: Bool { range.lowerBound < 0 }

    /// The lanes offered by the parameter-lane dropdown (gate has its rows),
    /// one array per column: the fixed lanes, then the modulation lanes.
    static let parameterLaneColumns: [[DrumsLaneKind]] = [
        [.hold, .velocity, .length, .shift, .repeats, .pitch, .octave, .probability, .sendA, .sendB, .sendC],
        [.start, .end, .loop, .loopMode, .position, .sampleDelay],
        [.hpf, .lpf, .attack1, .decay1, .release1, .attack2, .decay2, .release2, .pan, .level],
    ]
}

struct DrumsLane: Equatable {
    var steps: [Int]
    var lastStep = 16
    /// SMOOTH knob (0..100, 0 = instant), smoothable lanes only.
    var smooth = 0

    init(kind: DrumsLaneKind) {
        steps = Array(repeating: kind.defaultValue, count: DrumsStore.stepCount)
    }
}

struct DrumsPadLanes: Equatable {
    var lanes: [DrumsLane] = DrumsLaneKind.allCases.map { DrumsLane(kind: $0) }
    /// CHORD MEMORY (`PadLanesDoc::chord`): one semitone offset per slot,
    /// 0 = unused; slots keep their place.
    var chord: [Int] = Array(repeating: 0, count: DrumsStore.chordSlotCount)

    var hasChord: Bool { chord.contains { $0 != 0 } }
    /// The Chord chip's label: "Chord" + the non-zero offsets in slot order ("Chord +3 +7 -12").
    var chordLabel: String {
        (["Chord"] + chord.filter { $0 != 0 }.map { $0 > 0 ? "+\($0)" : "\($0)" }).joined(separator: " ")
    }

    subscript(_ kind: DrumsLaneKind) -> DrumsLane {
        get { lanes[kind.rawValue] }
        set { lanes[kind.rawValue] = newValue }
    }

    /// "This lane is doing something": a step off the lane's default (the
    /// engine's `ModLaneIsLive`). A shortened last step alone changes nothing.
    func isUsed(_ kind: DrumsLaneKind) -> Bool {
        self[kind].steps.contains { $0 != kind.defaultValue }
    }
}

/// The selected engine's CURRENT pattern (the engine's `PatternJSON`).
struct DrumsPatternModel: Equatable {
    var index = 0
    var name = ""
    var resolution = 16
    var direction = 0
    var pads: [DrumsPadLanes] = Array(repeating: DrumsPadLanes(), count: DrumsStore.padsPerEngine)
}

/// What a click on a step cell does besides toggling / setting it.
enum DrumsLastStepMode { case off, allLanes, padLanes, currentLane }

/// The visible steps: `start` (fractional) .. `start + length`.
struct DrumsViewport: Equatable {
    var start: CGFloat
    var length: CGFloat

    func x(forStep step: CGFloat, width: CGFloat) -> CGFloat { (step - start) / length * width }
    func step(atX x: CGFloat, width: CGFloat) -> CGFloat { start + x / max(width, 1) * length }
    /// The whole step under x (may lie outside 0..63).
    func stepIndex(atX x: CGFloat, width: CGFloat) -> Int { Int(step(atX: x, width: width).rounded(.down)) }
    /// Every step at least partly visible.
    var visibleSteps: ClosedRange<Int> {
        let first = max(Int(start.rounded(.down)), 0)
        let last = min(Int((start + length).rounded(.up)) - 1, DrumsStore.stepCount - 1)
        return first...max(first, last)
    }
}

/// One gate grid cell (pad, global step 0..63).
struct DrumsGateCell: Hashable {
    var pad: Int
    var step: Int
}

/// A NOTE of the gate grid: its row (pad), first step and LENGTH in steps
/// (the gate cell's value; it covers `step ..< step + length`).
struct DrumsGateNote: Hashable {
    var pad: Int
    var step: Int
    var length: Int

    var cell: DrumsGateCell { DrumsGateCell(pad: pad, step: step) }
    var end: Int { step + length }
}

extension DrumsPatternModel {
    /// The first step of the note covering `step` on `pad` (its gate
    /// cell), nil off a note. Notes never overlap (the editor's rule).
    func noteStart(pad: Int, step: Int) -> Int? {
        guard pads.indices.contains(pad), (0..<DrumsStore.stepCount).contains(step) else { return nil }
        let gate = pads[pad][.gate].steps
        for start in stride(from: step, through: 0, by: -1) where gate[start] > 0 {
            return start + gate[start] > step ? start : nil
        }
        return nil
    }

    func note(pad: Int, step: Int) -> DrumsGateNote? {
        guard let start = noteStart(pad: pad, step: step) else { return nil }
        return DrumsGateNote(pad: pad, step: start, length: pads[pad][.gate].steps[start])
    }

    func notes(pad: Int) -> [DrumsGateNote] {
        pads[pad][.gate].steps.enumerated().compactMap { step, length in
            length > 0 ? DrumsGateNote(pad: pad, step: step, length: length) : nil
        }
    }

    /// The longest end a note starting at `step` may take while RESIZED:
    /// the row's last step (past it — the faded wash — the grid's end).
    func noteEndLimit(pad: Int, step: Int) -> Int {
        let lastStep = pads[pad][.gate].lastStep
        return step < lastStep ? lastStep : DrumsStore.stepCount
    }

    /// `placed` notes written over this pattern's GATE lanes (a move or a
    /// resize; their sources already lifted), the OVERLAP RULE applied: a
    /// note starting inside a placed note goes, an earlier note running
    /// into a later one ends at its start. Returns the notes removed or cut
    /// (their original spans: the editor's ghosts). Other lanes untouched.
    @discardableResult
    mutating func placeNotes(_ placed: [DrumsGateNote]) -> [DrumsGateNote] {
        var ghosts: [DrumsGateNote] = []
        for pad in Set(placed.map(\.pad)) {
            let mine = placed.filter { $0.pad == pad }
            var kept: [(note: DrumsGateNote, placed: Bool)] = []
            for note in notes(pad: pad) {
                if mine.contains(where: { note.step >= $0.step && note.step < $0.end }) {
                    ghosts.append(note)
                } else {
                    kept.append((note, false))
                }
            }
            kept += mine.map { ($0, true) }
            kept.sort { $0.note.step < $1.note.step }
            for i in kept.indices.dropLast() where kept[i].note.end > kept[i + 1].note.step {
                if !kept[i].placed { ghosts.append(kept[i].note) }
                kept[i].note.length = kept[i + 1].note.step - kept[i].note.step
            }
            var gate = Array(repeating: 0, count: DrumsStore.stepCount)
            for entry in kept where entry.note.length > 0 { gate[entry.note.step] = entry.note.length }
            pads[pad][.gate].steps = gate
        }
        return ghosts
    }
}

/// The gate grid's selected notes and what they were drawn on.
struct DrumsGateSelection: Equatable {
    struct Context: Equatable {
        var engine = -1
        var pattern = -1
    }
    var context = Context()
    var cells: Set<DrumsGateCell> = []
}

/// Copy / Swap armed on the patterns row (or the scene bar): the next
/// pattern (scene) button is the target.
enum DrumsPatternTool { case none, copy, swap }

/// One scene of the summary: the pattern every engine plays (Sample's
/// scenes, per engine here).
struct DrumsSceneInfo: Equatable {
    var name = ""
    var patterns: [Int] = Array(repeating: 0, count: DrumsStore.engineCount)
}

/// The scene rename & init dialog (a double-click on a scene chip): the
/// name field and the optional "every engine on pattern p" pick.
struct DrumsSceneEditorRequest: Identifiable {
    let id = UUID()
    let scene: Int
    var name: String
    var pattern: Int?
}

/// The engine's pattern commands — MIRRORS `OxoDrumsPatternCommand` in
/// OxoDrumsVST3/source/editor/OxoVst3Bridge.h (same order, same args). Kept
/// as a Swift enum so Shared/ does not depend on the VST3 bridge header.
enum DrumsPatternCommand: Int {
    case setStep = 0, setLaneLastStep, setPatternLastStep, setResolution, setDirection
    case select, copy, swap, clear, shift, double, halve
    case setSwing, setSequencerOn, setLaunchGrid, resync, setPadMute, setPadSolo
    case setEngineMute, setEngineSolo
    case resetLane
    case setEngineLevel
    case selectScene, copyScene, swapScene, setScenePatterns, setSceneLaunchGrid
    case setLaneSmooth
    case editGroup
    case setEngineOutput, setPadMix
    case setNote
    case setEngineEq, setEngineEqBand, setEqAnalyzerTrack
    case setEngineEqLowCut
    case dismissSwingOffer
    case setPadSend, setKitFx
    case setDelayEq, setDelayEqBand, setDelayEqLowCut
    case setPadChord
    case dismissMissingSamples
    case padsParamGesture
    case editPadsParam
    case clearPads
}

/// Multi-pad sampler parameters — MIRRORS `OxoDrumsPadParam` (OxoDrumsPatternCommand.h).
enum DrumsPadParam: Int {
    case sampleGainDb = 0
    case startPm, endPm, loopPm, randomStart, loopCrossfade
    case octave, coarse, fine, portamento, analog
    case lfoRate, lfoDepth
    case filterHpf, filterGain, filterLpf, filterLpfReso, filterBassComp, filterKeyToLpf, filterVelToEnv, filterEnv
    case envAttack, envDecay, envSustain, envRelease
    case env2Attack, env2Decay, env2Sustain, env2Release
    case outputSpread, outputPan, outputSampleDelay, velToLevel, outputLevel
    case trimStartRatio, trimEndRatio
    case loopMode, synthVoiceMode, lfoTarget, filterBypass, filterLpfSlopeDb, filterEnvSource, oneShot, chorusMode, eqOn
    case chokeGroup

    static let trimRatioScale = 100_000
}

/// Multi-pad edit mode — MIRRORS `OxoDrumsPadParamMode` (OxoDrumsPatternCommand.h).
enum DrumsPadParamMode: Int {
    case absolute = 0
    case relativeFromGesture = 1
    case relativeNudge = 2
}

/// The sequencer CLIPBOARDS — MIRRORS `OxoDrumsSequencerClipboard`
/// (OxoDrumsPatternCommand.h). The system pasteboard (another instance
/// pastes it too); every copy replaces the whole pasteboard.
/// - `pattern`: a whole pattern (`oxo_drums_pattern`).
/// - `padEvents`: one pad's EVENTS = every lane of it in the pattern shown
///   (`oxo_drums_pad_events`; shapes: DrumsDocument.hpp `PadEventsDoc`).
/// - `padWithEvents`: the PAD document + `events`, on the PAD type (Oxo
///   Simple reads the pad). "Copy pad w/ events" writes it AND `padEvents`
///   in one pasteboard item: Paste pad / Paste events / Paste pad w/ events
///   all work after it, and both types present = that copy (`canPastePadWithEvents`).
/// - `midiFile`: PASTE only — a Standard MIDI File's bytes replace the
///   pattern (`importMidiFile`); the result packs a status + the notes left
///   out (`OxoDrumsMidiImportResult`).
enum DrumsSequencerClipboard: Int {
    case pattern = 0, padEvents, padWithEvents, midiFile

    var pasteboardTypeName: String {
        switch self {
        case .pattern: return "com.oxo.music.oxodrums.pattern"
        case .padEvents: return "com.oxo.music.oxodrums.padevents"
        case .padWithEvents: return DrumsStore.padPasteboardTypeName
        case .midiFile: return DrumsStore.midiTypeIdentifier
        }
    }
}

struct DrumsEngineInfo: Equatable {
    var name = ""
    var midiChannel = 1
    /// The engine tabs' M / S (EngineDoc mute / solo).
    var mute = false
    var solo = false
    /// The ENGINE LEVEL knob after the tab (EngineDoc level_db, -48..12).
    var levelDb = 0
    /// The MIXER's track output (EngineDoc output): 0 MASTER, 1..7 OUT n.
    var output = 0
    /// The MIXER's TRACK EQ (EngineDoc eq), in the document's integer units
    /// (`DrumsStore.quantizedEq`).
    var eq = EqSettings()
    var currentPattern = 0
    /// A pattern switch waiting for its launch boundary (-1 = none): the
    /// document's `current_pattern` follows the ENGINE (Oxo Steps' model).
    var pendingPattern = -1
    /// Bit i = pattern i has at least one gate on (the PATTERNS row's
    /// presence lines); the current pattern reads its live model instead.
    var patternEventsMask = 0
    var kitName = ""
    /// The kit's SEND EFFECTS + every pad's sends (KitDoc `fx`).
    var fx = DrumsKitFx()
    var pads: [DrumsPadInfo] = Array(repeating: DrumsPadInfo(), count: DrumsStore.padsPerEngine)
}

@Observable
final class DrumsStore {
    static let engineCount = 4
    static let padsPerEngine = 16
    static let chokeGroupCount = 16
    static let stepCount = 128
    static let patternsPerEngine = 16
    static let stepsPerPage = 16
    /// CHORD MEMORY: `kPadChordSlotCount` offsets of +/- `kPadChordMaxOffset`.
    static let chordSlotCount = 3
    static let chordMaxOffset = 12
    /// Document file extensions (lower case): `.oxd` = a preset (the 4
    /// tracks), `.oxdtrack` = a track (a kit + its 16 patterns), `.oxdkit` = a
    /// kit (16 pads, no sequencer), `.oxdpad` = a pad, and Oxo Simple's
    /// `.oxs` = a pad too (the same JSON with the audio embedded instead of
    /// referenced — it lands in `$LIBRARY/User/Generated/Imported`).
    static let trackFileExtension = "oxdtrack"
    static let kitFileExtension = "oxdkit"
    static let padFileExtension = "oxdpad"
    static let presetFileExtension = "oxd"
    static let simplePresetFileExtension = "oxs"
    /// A preset document's tag (DrumsCore/DrumsDocument.hpp `kPresetFormat`,
    /// `kDocumentVersion`).
    static let presetFormat = "oxo_drums_preset"
    static let documentVersion = 1
    /// What a document file is, from its extension.
    enum DocumentFileKind { case preset, track, kit, pad }
    /// TEMPORARY (2026-09-30): the pre-rename extensions still list and load
    /// so the existing library can be re-saved; delete once that is done.
    static let legacyDocumentFileKinds: [String: DocumentFileKind] = ["oxodrums": .preset, "oxokit": .kit, "oxopad": .pad]
    static let documentFileKinds: [String: DocumentFileKind] = [
        presetFileExtension: .preset, trackFileExtension: .track, kitFileExtension: .kit, padFileExtension: .pad,
        simplePresetFileExtension: .pad,
    ].merging(legacyDocumentFileKinds) { current, _ in current }
    static var documentFileExtensions: Set<String> { Set(documentFileKinds.keys) }
    static func documentFileKind(ofExtension ext: String) -> DocumentFileKind? { documentFileKinds[ext.lowercased()] }
    static func documentFileKind(of url: URL) -> DocumentFileKind? { documentFileKind(ofExtension: url.pathExtension) }
    static func isDocumentFile(_ url: URL) -> Bool { documentFileKind(of: url) != nil }
    /// FXpansion Geist files, imported live (DrumsCore/GeistImport.hpp):
    /// preset / kit / pad, loaded like the matching Drums document.
    static let geistPresetFileExtension = "geist"
    static let geistFileExtensions: Set<String> = [geistPresetFileExtension, "geistkit", "geistpad"]
    static func isGeistFile(_ url: URL) -> Bool { geistFileExtensions.contains(url.pathExtension.lowercased()) }
    /// Standard MIDI Files: imported into a pattern (`importMidiFile`).
    static let midiFileExtensions: Set<String> = ["mid", "midi", "smf"]
    static let midiTypeIdentifier = "public.midi-audio"
    static func isMidiFile(_ url: URL) -> Bool { midiFileExtensions.contains(url.pathExtension.lowercased()) }

    // MARK: Model (the engine's summary)

    var presetName = "New Preset"
    var sequencerOn = true
    var selectedEngine = 0 {
        didSet { if selectedEngine != oldValue { retargetTrackEq(); retargetDelayEq() } }
    }
    var selectedPad = 0
    var engines: [DrumsEngineInfo] = (0..<DrumsStore.engineCount).map { index in
        var engine = DrumsEngineInfo()
        engine.name = DrumsStore.defaultEngineName(index)
        engine.midiChannel = index + 1
        for pad in 0..<DrumsStore.padsPerEngine {
            engine.pads[pad].name = "Pad \(pad + 1)"
            engine.pads[pad].key = 36 + pad
        }
        return engine
    }

    var masterOutputDb = SamplePreset.defaultMasterOutputDb
    var swing = 50
    /// A loaded track's swing the engine OFFERS (50 = OFF, 0 = none): the scene bar's
    /// chip (`DocumentHost::AdoptEngineLocked`'s TRACK SWING rule).
    var swingOffer = 0
    /// The two LAUNCH GRIDS (patterns / scenes) are USER PREFERENCES
    /// (`launch_grid` / `scene_launch_grid` in the shared defaults): a
    /// preset / kit / pad load never moves them (the engine keeps its own
    /// across `Load`, see `DocumentHost::AdoptPresetLocked`), the bridge
    /// pushes them into the engine at attach (`pushLaunchGridPreferences`).
    static let launchGridDefaultsKey = "launch_grid"
    static let sceneLaunchGridDefaultsKey = "scene_launch_grid"
    private static func launchGridPreference(_ key: String, default fallback: Int) -> Int {
        OxoStorage.sharedDefaults.object(forKey: key) as? Int ?? fallback
    }
    var launchGridSixteenths = DrumsStore.launchGridPreference(DrumsStore.launchGridDefaultsKey, default: 0)

    /// SCENES (the scene bar): 8 maps "engine e plays pattern p", the
    /// selected one (a hand-picked pattern is stored into it), the one whose
    /// launch some engine still waits on (-1 = none, its chip shows the
    /// fill), the scene bar's own launch grid.
    static let sceneCount = 8
    var scenes: [DrumsSceneInfo] = (0..<DrumsStore.sceneCount).map { index in
        var scene = DrumsSceneInfo()
        scene.name = DrumsStore.defaultSceneName(index)
        return scene
    }
    var selectedScene = 0
    var pendingScene = -1
    var sceneLaunchGridSixteenths = DrumsStore.launchGridPreference(DrumsStore.sceneLaunchGridDefaultsKey, default: 16)
    /// The pending scene's launch fill: the furthest engine still waiting
    /// (0..1), -1 when none. Polled by the bridge.
    var sceneLaunchProgress = -1.0
    /// Copy / Swap armed on the scene bar: the next scene chip is the target.
    var sceneTool: DrumsPatternTool = .none
    /// SCENE CHIP DRAG (in the view, no file): the chip being dragged and
    /// the chip under the pointer (other than it), ringed (`dropScene`).
    var sceneDragSource: Int?
    var dropTargetScene: Int?
    /// The scene rename & init dialog, when open.
    var sceneEditor: DrumsSceneEditorRequest?
    /// The CHORD MEMORY dialog (the selected pad in the pattern shown), when open.
    var chordEditorOpen = false

    /// RESYNC armed in the engine (every sequencer re-anchors step 1 on the
    /// next downbeat) + the transport's position in the current bar (0..1):
    /// the top-bar button's progress fill. Polled by the bridge.
    var resyncArmed = false
    var measureProgress = 0.0

    /// The selected engine's current pattern.
    var pattern = DrumsPatternModel()
    /// The engine's MONOTONIC step counter (nil = stopped); every lane maps
    /// it onto its own length through `playheadStep(pad:lane:)`.
    var playheadGlobalStep: Int?
    /// The bar counter's cycle (4 or 8 bars): a click on it switches.
    /// Session state, not saved.
    var barCounterCycle = 4

    /// The counter over the pad names: the 4/4 BAR the sequencer is in
    /// (from its anchor, at the pattern's resolution), "3/4", "–/8" when
    /// stopped.
    var barCounterLabel: String {
        guard let global = playheadGlobalStep else { return "–/\(barCounterCycle)" }
        return "\(Self.modulo(Self.barIndex(global, resolution: pattern.resolution), barCounterCycle) + 1)/\(barCounterCycle)"
    }

    /// The 4/4 bar global step `global` falls in at `resolution` (1/16D:
    /// 10.67 steps a bar, exact through the ratio).
    static func barIndex(_ global: Int, resolution: Int) -> Int {
        let base = max(1, resolution % 100), modifier = resolution / 100
        let (num, den) = modifier == 1 ? (2, 3) : modifier == 2 ? (3, 2) : (1, 1)
        return floorDiv(global * den, base * num)
    }

    func toggleBarCounterCycle() { barCounterCycle = barCounterCycle == 4 ? 8 : 4 }
    /// A quantized pattern switch waiting for its boundary: 0..1 (the PENDING
    /// pattern button's fill), -1 when none. Polled by the bridge.
    var launchProgress = -1.0

    /// LIVE STEP RECORD (top bar REC): pad hits — pad presses, host notes —
    /// become GATE steps of the current pattern, quantized by the engine.
    var liveRecord = false

    // Sequencer view state: the zoom / pan of the steps (`viewport`).
    var viewZoom: CGFloat = CGFloat(DrumsStore.stepCount) / CGFloat(DrumsStore.stepsPerPage)
    var viewCenter: CGFloat = CGFloat(DrumsStore.stepsPerPage) / 2
    /// The summary's `sequencer_view_generation` last adopted (nil = none yet).
    @ObservationIgnored private var adoptedViewGeneration: Int?
    @ObservationIgnored var rulerDrag: (anchorStep: CGFloat, startZoom: CGFloat, start: CGPoint, moved: Bool)?
    @ObservationIgnored var rulerMagnifyStartZoom: CGFloat?
    var laneKind: DrumsLaneKind = .velocity
    var lastStepMode: DrumsLastStepMode = .off
    var patternTool: DrumsPatternTool = .none
    /// The gate grid's selection (`selectedGateCells` reads it) and the
    /// selection rectangle being drawn (grid-local design points).
    var gateSelection = DrumsGateSelection()
    var gateMarquee: CGRect?
    /// The gate row under the pointer (name through grid): a dim twin of the
    /// selected row's wash. mac only (a tracking area); nil = none.
    var hoveredPad: Int?
    /// The notes a move / resize in progress removes or cuts, drawn faded
    /// at their original span (they come back if the drag goes back).
    var gateGhosts: [DrumsGateNote] = []
#if os(iOS)
    /// iPAD: the gate grid's TOOL (the toolbar; session only).
    var gateTool: DrumsGateTool = .draw
    /// iPAD: whether each track's parameter lane is expanded (default
    /// collapsed on new instances; remembered per track in the host session).
    var laneExpandedByEngine: [Bool] = Array(repeating: false, count: DrumsStore.engineCount)
    var laneExpanded: Bool {
        get { laneExpandedByEngine[selectedEngine] }
        set {
            guard laneExpandedByEngine[selectedEngine] != newValue else { return }
            laneExpandedByEngine[selectedEngine] = newValue
            hostedSetLaneExpanded?(laneExpandedByEngine)
        }
    }
#endif
    /// A gate grid gesture holds an engine EditGroup open.
    @ObservationIgnored private(set) var patternGestureOpen = false

    /// MIXER (DrumsMixerView.swift): shown over the sequencer (top bar
    /// button, view state). PAD SELECTION is shared between Pads and Mixer
    /// (they mirror each other; empty = single focused `selectedPad`).
    var mixerVisible = false
    var padSelection: Set<Int> = [] {
        didSet {
            if padSelection != oldValue {
                onPadSelectionChanged?(activePadSelection.count)
            }
        }
    }
    var mixerMarquee: CGRect?
    var padsMarquee: CGRect?
#if os(iOS)
    /// iPAD: SELECT mode chip in the Pads panel (taps toggle pads in the
    /// selection without triggering; drag sweeps a marquee).
    var padSelectMode = false
#endif
    @ObservationIgnored var onPadSelectionChanged: ((Int) -> Void)?
    var isMultiPadSelected: Bool { padSelection.count > 1 }
    var activePadSelection: Set<Int> { padSelection.count > 1 ? padSelection : [selectedPad] }
    var activePadSelectionMask: Int { activePadSelection.reduce(0) { $0 | (1 << $1) } }
    /// A row knob drag (LEVEL or a SEND): the knob and every target's start value.
    @ObservationIgnored var mixerKnobGesture: (knob: DrumsMixKnob, starts: [Int: Int])?
    /// The mixer's TRACK EQ (view state): the engine whose EQ covers the pad
    /// strips (nil = the strips), and the dialog's model (its own undo lives
    /// for one opening; every edit is ALSO an engine undo step).
    var trackEqEngine: Int?
    let trackEq = EqModel()
    /// FX B's FEEDBACK EQ (view state, same rules): the engine whose kit's
    /// delay EQ covers the strips and the FX (nil = closed). One mixer EQ at
    /// a time: opening one closes the other.
    var delayEqEngine: Int?
    let delayEq = EqModel()

    /// Pads sounding since the last poll (bit = engine * 16 + pad), in
    /// 64-slot words (word 0 = slots 0..63, 1 = 64..127).
    static let activityWordCount = (DrumsStore.engineCount * DrumsStore.padsPerEngine + 63) / 64
    var activityWords: [UInt64] = Array(repeating: 0, count: DrumsStore.activityWordCount)
    /// The selected track's live lane modulation per pad, `DrumsMixKnob.all`
    /// order (LEVEL, SEND A..C): the mixer rows' orange rings. Polled.
    var padMixModulation: [[Int]] = Array(repeating: Array(repeating: 0, count: DrumsMixKnob.all.count),
                                          count: DrumsStore.padsPerEngine)
    /// Pad the pointer is holding down (drawn pressed), if any.
    var pressedPad: Int?
    /// Slot whose note a pad / mixer press started (nil = the press only
    /// selected): its release sends the note-off.
    @ObservationIgnored var pressNoteSlot: Int?
    /// PADS BAR "trigger sample": a pad press plays the pad as well as
    /// selecting it. OFF = select only (Cmd-click always does). User
    /// preference, missing = ON.
    var padTriggerOnPress = DrumsStore.persistedPadTriggerOnPress() {
        didSet { OxoStorage.sharedDefaults.set(padTriggerOnPress, forKey: Self.padTriggerDefaultsKey) }
    }
    /// PADS BAR keyboard chip (`DrumsPadPlayMode`); the bridge's poll
    /// pushes it.
    var padPlayMode: DrumsPadPlayMode = .off
    private static let padTriggerDefaultsKey = "oxo.padTriggerOnPress"
    private static func persistedPadTriggerOnPress() -> Bool {
        let defaults = OxoStorage.sharedDefaults
        return defaults.object(forKey: padTriggerDefaultsKey) == nil || defaults.bool(forKey: padTriggerDefaultsKey)
    }
    /// Sample FILES the last document load could not find (file names; the
    /// summary's `missing_samples`) — the bridge reports them once per load.
    var missingSamples: [String] = []
    /// Pad a file is being dragged over (drop target highlight), if any.
    var dropTargetPad: Int?
    /// Track tab a `.oxdtrack` is being dragged over (drop target highlight).
    var dropTargetTrack: Int?
    /// Pattern a `.mid` dragged over the sequencer would replace (its
    /// PATTERNS chip lit): the chip under the pointer, else the pattern shown.
    var dropTargetPattern: Int?
    /// BROWSER MULTI-SELECTION (Finder's gestures): the audio files selected
    /// BESIDES the store's `loadDialogSelectedFile` (Cmd-click toggles,
    /// Shift-click extends from `browserSelectionAnchor`), relative paths in
    /// the current folder. A drag of a selected row carries the whole set
    /// (in list order) = the pad's ROUND-ROBIN layers; cleared by a plain
    /// click and on a folder change.
    var browserExtraSelection: Set<String> = []
    var browserSelectionAnchor: String?
    /// PAD DRAG (click + hold + move): the pad being moved, the pad under
    /// the pointer, and the mode — SWAP (default) or COPY (Option held,
    /// toggled live). `dropTargetPad` doubles as the target highlight.
    var padDragSource: Int?
    var padDragCopy = false
    static let padDragThreshold: CGFloat = 12

    /// The document's default (`kEngineNames`): "Track 1".."Track 4".
    static func defaultEngineName(_ engine: Int) -> String { "Track \(engine + 1)" }
    func engineLabel(_ engine: Int) -> String {
        let name = engines[engine].name
        return name.isEmpty ? Self.defaultEngineName(engine) : name
    }
    /// The document's default scene names: Scene 1..8.
    static func defaultSceneName(_ scene: Int) -> String { "Scene \(scene + 1)" }
    func sceneLabel(_ scene: Int) -> String {
        let name = scenes[scene].name
        return name.isEmpty ? Self.defaultSceneName(scene) : name
    }

    var selectedSlot: Int { selectedEngine * Self.padsPerEngine + selectedPad }
    var currentEngine: DrumsEngineInfo { engines[selectedEngine] }

    func pad(_ index: Int) -> DrumsPadInfo { engines[selectedEngine].pads[index] }
    func slot(engine: Int, pad: Int) -> Int { engine * Self.padsPerEngine + pad }
    func isSounding(pad: Int) -> Bool { isSounding(slot: slot(engine: selectedEngine, pad: pad)) }
    func isSounding(slot: Int) -> Bool {
        guard slot >= 0, slot / 64 < activityWords.count else { return false }
        return (activityWords[slot / 64] >> UInt64(slot % 64)) & 1 == 1
    }
    /// Any pad of the engine sounding (the engine bar's activity).
    func isSounding(engine: Int) -> Bool {
        (0..<Self.padsPerEngine).contains { isSounding(slot: slot(engine: engine, pad: $0)) }
    }

    // MARK: Engine hooks (installed by the platform bridge)

    @ObservationIgnored var hostedSelectPad: ((_ engine: Int, _ pad: Int) -> Void)?
    @ObservationIgnored var hostedSetSequencerView: ((_ zoom: Double, _ center: Double) -> Void)?
#if os(iOS)
    @ObservationIgnored var hostedSetLaneExpanded: ((_ flags: [Bool]) -> Void)?
#endif
    @ObservationIgnored var hostedPadNoteOn: ((_ slot: Int, _ velocity: Int) -> Void)?
    @ObservationIgnored var hostedPadNoteOff: ((_ slot: Int) -> Void)?
    @ObservationIgnored var hostedPadStop: ((_ slot: Int) -> Void)?
    @ObservationIgnored var hostedClearPad: ((_ slot: Int) -> Void)?
    @ObservationIgnored var hostedLoadPadFile: ((_ slot: Int, _ url: URL) -> Bool)?
    /// ROUND-ROBIN layers: a set REBUILT from several files (a multi-file
    /// drop); the visible layer removed; layer `layer` shown (and next to
    /// play).
    @ObservationIgnored var hostedLoadPadFiles: ((_ slot: Int, _ urls: [URL]) -> Void)?
    @ObservationIgnored var hostedRemovePadSampleLayer: ((_ slot: Int) -> Void)?
    @ObservationIgnored var hostedSetPadVisibleLayer: ((_ slot: Int, _ layer: Int) -> Void)?
    @ObservationIgnored var hostedSetPadChokeGroup: ((_ slot: Int, _ group: Int) -> Void)?
    @ObservationIgnored var hostedRenamePad: ((_ slot: Int, _ name: String) -> Void)?
    /// TRACK menu (an engine = a TRACK in the UI): rename (double-click on
    /// the tab), initialize (undoable), the track as `oxo_drums_track` bytes
    /// (the track clipboard).
    @ObservationIgnored var hostedRenameEngine: ((_ engine: Int, _ name: String) -> Void)?
    /// The kit name over the pads (click = rename).
    @ObservationIgnored var hostedRenameKit: ((_ engine: Int, _ name: String) -> Void)?
    @ObservationIgnored var hostedInitializeEngine: ((_ engine: Int, _ scope: DrumsEngineInitScope) -> Void)?
    /// SCENE dialog: rename (the pattern init is a pattern command).
    @ObservationIgnored var hostedRenameScene: ((_ scene: Int, _ name: String) -> Void)?
    @ObservationIgnored var hostedEngineDocumentData: ((_ engine: Int) -> Data?)?
    /// A track FILE into track `targetTrack`: a `.oxdtrack`, or track
    /// `sourceTrack` of a `.oxd` preset (keeps the destination's channel and
    /// level, mute / solo off; undoable). False = nothing loaded (alerted).
    @ObservationIgnored var hostedLoadTrack: ((_ url: URL, _ sourceTrack: Int, _ targetTrack: Int) -> Bool)?
    /// A preset file's tracks (name + empty flag), for the import menu.
    @ObservationIgnored var hostedPresetTrackList: ((_ url: URL) -> [DrumsTrackListEntry])?
    /// A .oxdpad / .oxdkit / .oxd (or .oxs) file into the selected pad / engine / all.
    @ObservationIgnored var hostedLoadDocumentFile: ((_ url: URL) -> Bool)?
    /// The same from bytes (the pad clipboard).
    @ObservationIgnored var hostedLoadDocumentData: ((_ data: Data) -> Bool)?
    /// A Geist file converted + loaded by the engine; nil = the hook is absent.
    @ObservationIgnored var hostedImportGeistFile: ((_ url: URL) -> DrumsGeistImportResult?)?
    /// A pad as `.oxdpad` bytes (the pad clipboard).
    @ObservationIgnored var hostedPadDocumentData: ((_ slot: Int) -> Data?)?
    /// Pad drag & drop (sound only; key / channel stay with the place).
    @ObservationIgnored var hostedSwapPads: ((_ slotA: Int, _ slotB: Int) -> Void)?
    @ObservationIgnored var hostedCopyPad: ((_ from: Int, _ to: Int) -> Void)?
    /// Menu INITIALIZE (a fresh instance's document) + "is it still one?".
    @ObservationIgnored var hostedInitializeDocument: (() -> Void)?
    @ObservationIgnored var hostedDocumentIsDefault: (() -> Bool)?
    /// A track / kit / pad FILE at `url` (a persist point; `consolidate`
    /// copies its samples into "<name>.samples" beside it); `name` = the
    /// typed name.
    @ObservationIgnored var hostedSaveTrackFile: ((_ engine: Int, _ url: URL, _ consolidate: Bool, _ name: String) -> Bool)?
    @ObservationIgnored var hostedSaveKitFile: ((_ engine: Int, _ url: URL, _ consolidate: Bool, _ name: String) -> Bool)?
    @ObservationIgnored var hostedSavePadFile: ((_ slot: Int, _ url: URL, _ consolidate: Bool, _ name: String) -> Bool)?
    /// One `DrumsPatternCommand` (= the engine's OxoDrumsPatternCommand) with its arguments.
    @ObservationIgnored var hostedPatternEdit: ((_ engine: Int, _ command: Int, _ args: [Int]) -> Void)?
    /// The sequencer CLIPBOARDS: pattern `pattern` of `engine` (or pad
    /// `pad`'s lanes of it) as the clipboard document; the paste writes one
    /// back there (one undo step; false = nothing pasted, alerted).
    @ObservationIgnored var hostedSequencerClipboard: ((_ engine: Int, _ kind: DrumsSequencerClipboard, _ pattern: Int, _ pad: Int) -> Data?)?
    @ObservationIgnored var hostedPasteSequencerClipboard: ((_ data: Data, _ engine: Int, _ kind: DrumsSequencerClipboard, _ pattern: Int, _ pad: Int) -> Bool)?
    /// MIXER pad strips: `SetPadMix` edits of `engine`'s pads in ONE undo
    /// step (the panel merged first, handed the selected pad's new values
    /// after); a gesture (a LEVEL drag) holds the step open between
    /// `true` and `false`.
    @ObservationIgnored var hostedPadMix: ((_ engine: Int, _ edits: [DrumsPadMixEdit]) -> Void)?
    @ObservationIgnored var hostedPadMixGesture: ((_ begin: Bool) -> Void)?
    /// Multi-pad sampler / context-menu actions (`OxoDrumsPatternPadsParamGesture`,
    /// `OxoDrumsPatternEditPadsParam`, `OxoDrumsPatternClearPads`).
    @ObservationIgnored var hostedPadsParamGesture: ((_ engine: Int, _ begin: Bool) -> Void)?
    @ObservationIgnored var hostedEditPadsParam: ((_ engine: Int, _ padMask: Int, _ param: DrumsPadParam, _ mode: DrumsPadParamMode, _ value: Int) -> Void)?
    @ObservationIgnored var hostedClearPads: ((_ engine: Int, _ padMask: Int) -> Void)?
    /// The engine-side document history (DocumentHost "HISTORY"): undo depth,
    /// redo availability, one step each way (false = nothing to do).
    @ObservationIgnored var hostedSetLiveStepRecord: ((Bool) -> Void)?
    @ObservationIgnored var hostedHistoryUndoDepth: (() -> Int)?
    /// Every new engine step ever pushed (`DocumentHost::HistoryPushCount`).
    @ObservationIgnored var hostedHistoryPushCount: (() -> Int)?
    @ObservationIgnored var hostedHistoryCanRedo: (() -> Bool)?
    @ObservationIgnored var hostedHistoryUndo: (() -> Bool)?
    @ObservationIgnored var hostedHistoryRedo: (() -> Bool)?

    // MARK: History (ONE timeline over two stacks)

    // The Simple panel keeps its own snapshot history of the SELECTED pad's
    // slot (Simple's `SampleStore`, reset on every pad selection); the
    // engine keeps the document-level steps (sequencer edits, kit / pad
    // loads and clears). Neither is merged with the other — what this adds
    // is the ORDER, so the top bar's one pair of chips walks both as one
    // (Sample's coordinator model). A marker can outlive its step (the
    // panel's history resets, the engine trims): stale ones are skipped.

    enum HistoryHalf: Equatable { case panel, engine }
    private var undoMarkers: [HistoryHalf] = []
    private var redoMarkers: [HistoryHalf] = []
    /// The engine's push count after the last edit this store saw: a change
    /// means a new engine step (coalesced edits push none). NOT the depth: a
    /// full stack (50) or an audio-budget trim keeps / shrinks it on a push.
    @ObservationIgnored private var knownEnginePushCount = 0

    func pushUndoMarker(_ half: HistoryHalf) {
        undoMarkers.append(half)
        redoMarkers.removeAll()
    }

    /// The hooks are installed: steps pushed before this editor get no marker.
    func syncEngineHistoryBaseline() {
        knownEnginePushCount = hostedHistoryPushCount?() ?? 0
    }

    /// After any engine-side edit: a new engine step gets its marker.
    func noteEngineEdit() {
        let pushes = hostedHistoryPushCount?() ?? 0
        if pushes != knownEnginePushCount { pushUndoMarker(.engine) }
        if (hostedHistoryUndoDepth?() ?? 0) == 0 { undoMarkers.removeAll { $0 == .engine } }
        knownEnginePushCount = pushes
    }

    /// The panel dropped its history (a pad selection, a clear): its markers go.
    func dropPanelMarkers() {
        undoMarkers.removeAll { $0 == .panel }
        redoMarkers.removeAll { $0 == .panel }
    }

    func canUndo(panel: SampleStore) -> Bool {
        undoMarkers.contains(.panel) && panel.hasUndoSteps
            || undoMarkers.contains(.engine) && (hostedHistoryUndoDepth?() ?? 0) > 0
    }

    func canRedo(panel: SampleStore) -> Bool {
        redoMarkers.contains(.panel) && panel.hasRedoSteps
            || redoMarkers.contains(.engine) && (hostedHistoryCanRedo?() ?? false)
    }

    func undo(panel: SampleStore) {
        while let marker = undoMarkers.popLast() {
            switch marker {
            case .panel where panel.hasUndoSteps:
                panel.performUndo()
            case .engine where (hostedHistoryUndoDepth?() ?? 0) > 0:
                guard hostedHistoryUndo?() == true else { continue }
            default:
                continue
            }
            redoMarkers.append(marker)
            return
        }
    }

    func redo(panel: SampleStore) {
        while let marker = redoMarkers.popLast() {
            switch marker {
            case .panel where panel.hasRedoSteps:
                panel.performRedo()
            case .engine where hostedHistoryCanRedo?() == true:
                guard hostedHistoryRedo?() == true else { continue }
            default:
                continue
            }
            undoMarkers.append(marker)
            return
        }
    }

    // MARK: Summary

    /// The engine's `DocumentHost::SummaryJSON`.
    func applySummary(_ data: Data) {
        guard let object = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return }
        if let name = object["name"] as? String { presetName = name }
        if let on = object["sequencer_on"] as? Bool { sequencerOn = on }
        if let engine = object["selected_engine"] as? Int { selectedEngine = min(max(engine, 0), Self.engineCount - 1) }
        if let pad = object["selected_pad"] as? Int { selectedPad = min(max(pad, 0), Self.padsPerEngine - 1) }
        if let db = object["master_output_db"] as? Int {
            masterOutputDb = min(max(db, SamplePreset.masterOutputDbRange.lowerBound),
                                 SamplePreset.masterOutputDbRange.upperBound)
        }
        if let value = object["swing"] as? Int { swing = value }
        swingOffer = object["swing_offer"] as? Int ?? 0
        // `launch_grid` / `scene_launch_grid` are NOT read: user preferences
        // (the engine mirrors ours, `pushLaunchGridPreferences`).
        if let scene = object["selected_scene"] as? Int { selectedScene = min(max(scene, 0), Self.sceneCount - 1) }
        if let scene = object["pending_scene"] as? Int { pendingScene = scene }
        // The sequencer's view comes from the document only when a WHOLE one
        // arrived (load, restore, Initialize, their undo); ours goes back
        // through `hostedSetSequencerView` at every move.
        if let generation = object["sequencer_view_generation"] as? Int, generation != adoptedViewGeneration,
           let zoom = object["sequencer_zoom"] as? Double, let center = object["sequencer_center"] as? Double {
            adoptedViewGeneration = generation
            if CGFloat(zoom) != viewZoom { viewZoom = CGFloat(zoom) }
            if CGFloat(center) != viewCenter { viewCenter = CGFloat(center) }
        }
        if let sceneObjects = object["scenes"] as? [[String: Any]] {
            var nextScenes = scenes
            for (index, sceneObject) in sceneObjects.prefix(Self.sceneCount).enumerated() {
                if let name = sceneObject["name"] as? String { nextScenes[index].name = name }
                if let patterns = sceneObject["patterns"] as? [Int], patterns.count == Self.engineCount {
                    nextScenes[index].patterns = patterns
                }
            }
            if nextScenes != scenes { scenes = nextScenes }
        }
        if let missing = object["missing_samples"] as? [String] { missingSamples = missing }
        guard let engineObjects = object["engines"] as? [[String: Any]] else { return }
        var next = engines
        for (index, engineObject) in engineObjects.prefix(Self.engineCount).enumerated() {
            var engine = next[index]
            if let name = engineObject["name"] as? String { engine.name = name }
            if let channel = engineObject["midi_channel"] as? Int { engine.midiChannel = channel }
            if let mute = engineObject["mute"] as? Bool { engine.mute = mute }
            if let solo = engineObject["solo"] as? Bool { engine.solo = solo }
            if let level = engineObject["level_db"] as? Int { engine.levelDb = level }
            if let output = engineObject["output"] as? Int { engine.output = output }
            if let eqObject = engineObject["eq"], let eqData = try? JSONSerialization.data(withJSONObject: eqObject),
               let eq = try? JSONDecoder().decode(EqSettings.self, from: eqData) {
                engine.eq = eq
            }
            if let pattern = engineObject["current_pattern"] as? Int { engine.currentPattern = pattern }
            if let pattern = engineObject["pending_pattern"] as? Int { engine.pendingPattern = pattern }
            if let mask = engineObject["pattern_events"] as? Int { engine.patternEventsMask = mask }
            if let kitName = engineObject["kit_name"] as? String { engine.kitName = kitName }
            if let fxObject = engineObject["fx"] as? [String: Any] { engine.fx.adopt(fxObject) }
            if let padObjects = engineObject["pads"] as? [[String: Any]] {
                for (padIndex, padObject) in padObjects.prefix(Self.padsPerEngine).enumerated() {
                    var pad = engine.pads[padIndex]
                    if let name = padObject["name"] as? String { pad.name = name }
                    if let has = padObject["has_sample"] as? Bool { pad.hasSample = has }
                    if let missing = padObject["missing"] as? Bool { pad.missing = missing }
                    if let bytes = padObject["sample_bytes"] as? Int { pad.sampleBytes = bytes }
                    if let path = padObject["sample_path"] as? String { pad.samplePath = path }
                    if let choke = padObject["choke_group"] as? Int { pad.chokeGroup = choke }
                    if let key = padObject["key"] as? Int { pad.key = key }
                    if let mute = padObject["mute"] as? Bool { pad.mute = mute }
                    if let solo = padObject["solo"] as? Bool { pad.solo = solo }
                    if let level = padObject["level"] as? Int { pad.level = level }
                    if let output = padObject["output"] as? Int { pad.output = output }
                    if let count = padObject["layer_count"] as? Int { pad.layerCount = count }
                    if let visible = padObject["visible_layer"] as? Int { pad.visibleLayer = visible }
                    pad.layerNames = padObject["layers"] as? [String] ?? []
                    engine.pads[padIndex] = pad
                }
            }
            next[index] = engine
        }
        if next != engines { engines = next }
    }

    /// FREE TIER (iPad only): everything works except the sampler panel, which is
    /// editable on PAD 1 of ENGINE 1 only — every other selection shows the
    /// UNLOCK overlay over the whole panel (`DrumsPadColumn`).
    var selectedPadIsFreeTierPad: Bool { selectedEngine == 0 && selectedPad == 0 }

    // MARK: Actions

    /// Engine tab: shows that engine's kit; the selected pad keeps its index.
    func selectEngine(_ engine: Int) {
        guard engine != selectedEngine else { return }
        padSelection = []
        select(engine: engine, pad: selectedPad)
    }

    func selectPad(_ pad: Int, preservingSelection: Bool = false) {
        if !preservingSelection && !padSelection.isEmpty { padSelection = [] }
        select(engine: selectedEngine, pad: pad)
    }

    func clearPadSelection() {
        if !padSelection.isEmpty { padSelection = [] }
    }

    /// Shift-click (desktop) / SELECT-mode tap (iPad): first toggle seeds with
    /// the currently focused pad so {focused, clicked} are selected together;
    /// dropping back to 1 pad focuses it and returns to clean single-pad mode.
    func togglePadSelection(_ pad: Int) {
        let pad = min(max(pad, 0), Self.padsPerEngine - 1)
        var next = padSelection
        if next.isEmpty {
            guard pad != selectedPad else { return }
            next = [selectedPad, pad]
            padSelection = next
            selectPad(pad, preservingSelection: true)
            return
        }
        if next.contains(pad) {
            next.remove(pad)
            if next.count <= 1 {
                let focus = next.first ?? selectedPad
                padSelection = []
                selectPad(focus, preservingSelection: true)
            } else {
                padSelection = next
                if pad == selectedPad, let fallback = next.min() {
                    selectPad(fallback, preservingSelection: true)
                }
            }
        } else {
            next.insert(pad)
            padSelection = next
            selectPad(pad, preservingSelection: true)
        }
    }

    /// Marquee selection update (`finalize: false` live while dragging, `true`
    /// on pointer release to normalize 1-pad selections and keep focus inside).
    func setPadSelection(_ next: Set<Int>, finalize: Bool) {
        if !finalize {
            padSelection = next
            return
        }
        if next.count <= 1 {
            padSelection = []
            if let only = next.first { selectPad(only, preservingSelection: true) }
        } else {
            padSelection = next
            if !next.contains(selectedPad), let focus = next.min() {
                selectPad(focus, preservingSelection: true)
            }
        }
    }

    /// Right-click on a pad: if already part of a multi-selection, keeps the
    /// selection and focuses this pad; otherwise selects this pad alone.
    func preparePadContextMenu(_ pad: Int) -> [Int] {
        if isMultiPadSelected && padSelection.contains(pad) {
            selectPad(pad, preservingSelection: true)
            return padSelection.sorted()
        }
        selectPad(pad)
        return [pad]
    }

    private func select(engine: Int, pad: Int) {
        let engine = min(max(engine, 0), Self.engineCount - 1)
        let pad = min(max(pad, 0), Self.padsPerEngine - 1)
        guard engine != selectedEngine || pad != selectedPad else { return }
        // Optimistic: the summary poll confirms.
        selectedEngine = engine
        selectedPad = pad
        hostedSelectPad?(engine, pad)
    }

    /// Pad press: velocity from where the finger landed (top = loud), and the
    /// pad becomes the selected one.
    /// `silent` (Cmd-click) or "trigger sample" OFF: select only, no trigger.
    func pressPad(_ pad: Int, velocity: Int, silent: Bool = false) {
        pressedPad = pad
        selectPad(pad)
        guard !silent, padTriggerOnPress else { return }
        startPressNote(pad, velocity: velocity)
    }

    /// The release ends only the note its press started: a select-only press
    /// sends nothing, so a pad still sounding (sequencer, MIDI) plays on.
    func releasePad(_ pad: Int) {
        if pressedPad == pad { pressedPad = nil }
        guard let slot = pressNoteSlot, slot % Self.padsPerEngine == pad else { return }
        pressNoteSlot = nil
        hostedPadNoteOff?(slot)
    }

    /// Pad menu "Stop playing": cuts the pad (a long one-shot plays to its
    /// end otherwise), whatever started it.
    func stopPad(_ pad: Int) {
        hostedPadStop?(slot(engine: selectedEngine, pad: pad))
    }

    func stopPads(_ pads: [Int]) {
        for pad in pads { stopPad(pad) }
    }

    func startPressNote(_ pad: Int, velocity: Int) {
        let slot = slot(engine: selectedEngine, pad: pad)
        pressNoteSlot = slot
        hostedPadNoteOn?(slot, min(max(velocity, 1), 127))
    }

    func clearPad(_ pad: Int) {
        hostedClearPad?(slot(engine: selectedEngine, pad: pad))
    }

    func clearPads(_ pads: [Int]) {
        guard pads.count > 1 else {
            if let only = pads.first { clearPad(only) }
            return
        }
        let mask = pads.reduce(0) { $0 | (1 << $1) }
        hostedClearPads?(selectedEngine, mask)
    }

    // MARK: Pad drag (swap / copy)

    func beginPadDrag(_ pad: Int) {
        padDragSource = pad
        padDragCopy = false
        if pressedPad == pad { pressedPad = nil }
    }

    /// The pointer moved: the pad under it (nil = none / the source) and the
    /// live Option state.
    func updatePadDrag(target: Int?, copy: Bool) {
        guard let source = padDragSource else { return }
        let next = target == source ? nil : target
        if dropTargetPad != next { dropTargetPad = next }
        if padDragCopy != copy { padDragCopy = copy }
    }

    /// The drag ended elsewhere (mac: the system drag session is over, the
    /// drop — if any — already happened): nothing moves, the states clear.
    func cancelPadDrag() {
        padDragSource = nil
        dropTargetPad = nil
        padDragCopy = false
    }

    /// Release: SWAP the two pads or COPY the source over the target.
    func endPadDrag() {
        defer {
            padDragSource = nil
            dropTargetPad = nil
            padDragCopy = false
        }
        guard let source = padDragSource, let target = dropTargetPad, target != source else { return }
        let from = slot(engine: selectedEngine, pad: source)
        let to = slot(engine: selectedEngine, pad: target)
        if padDragCopy { hostedCopyPad?(from, to) } else { hostedSwapPads?(from, to) }
        selectPad(target)
    }

    // MARK: Pad clipboard (the system pasteboard: another engine, another instance, Oxo Simple)

    /// The pad document's pasteboard type: `.oxdpad` bytes with the audio
    /// EMBEDDED for the trip. ONE type shared with Oxo Simple's "Copy preset"
    /// (an `oxo_simple_preset` document, same shape): a Simple slot pastes
    /// onto a pad and a pad pastes into Simple.
    static let padPasteboardTypeName = "com.oxo.music.pad"

    func copyPadToClipboard(_ pad: Int) {
        guard let data = hostedPadDocumentData?(slot(engine: selectedEngine, pad: pad)) else { return }
        Self.writePasteboard([(Self.padPasteboardTypeName, data)])
    }

    /// ONE pasteboard item carrying every (type, bytes) pair; whatever the
    /// pasteboard held before is gone.
    private static func writePasteboard(_ items: [(type: String, data: Data)]) {
#if os(macOS)
        let pasteboard = NSPasteboard.general
        pasteboard.clearContents()
        for item in items { pasteboard.setData(item.data, forType: NSPasteboard.PasteboardType(item.type)) }
#else
        UIPasteboard.general.setItems([Dictionary(items.map { ($0.type, $0.data as Any) }, uniquingKeysWith: { a, _ in a })])
#endif
    }

    private static var pasteboardPadData: Data? {
#if os(macOS)
        NSPasteboard.general.data(forType: NSPasteboard.PasteboardType(padPasteboardTypeName))
#else
        UIPasteboard.general.data(forPasteboardType: padPasteboardTypeName)
#endif
    }

    /// The pad + its events in the pattern shown: the PAD type (with
    /// `events`) and the EVENTS type, one pasteboard item.
    func copyPadWithEventsToClipboard(_ pad: Int) {
        guard let padData = hostedSequencerClipboard?(selectedEngine, .padWithEvents, pattern.index, pad),
              let eventsData = hostedSequencerClipboard?(selectedEngine, .padEvents, pattern.index, pad) else { return }
        Self.writePasteboard([(Self.padPasteboardTypeName, padData),
                              (DrumsSequencerClipboard.padEvents.pasteboardTypeName, eventsData)])
    }

    /// Something to paste: a pad or an Oxo Simple preset on the pasteboard.
    var canPastePad: Bool { Self.pasteboardPadData != nil }

    /// A "Copy pad w/ events" on the pasteboard (both its types: any other
    /// copy replaces the whole pasteboard).
    var canPastePadWithEvents: Bool { canPastePad && canPasteSequencer(.padEvents) }

    /// Pastes the PAD into `pad` (selected first, the pad document loads into
    /// the SELECTED pad; a Simple preset loads as a pad, its embedded audio
    /// goes to `$LIBRARY/User/Generated/Imported`); events on the clipboard
    /// are ignored.
    func pastePadFromClipboard(_ pad: Int) {
        selectPad(pad)
        guard let data = Self.pasteboardPadData else { return }
        _ = hostedLoadDocumentData?(data)
    }

    /// The pad AND its events: the events into the selected track's pattern
    /// shown. One undo step.
    func pastePadWithEventsFromClipboard(_ pad: Int) {
        selectPad(pad)
        pasteSequencer(.padWithEvents, pattern: pattern.index, pad: pad)
    }

    // MARK: Initialize (menu)

    /// Everything back to a fresh instance; asks first unless the document
    /// still is one (selection aside).
    func requestInitialize(panel: SampleStore) {
        if hostedDocumentIsDefault?() ?? false {
            hostedInitializeDocument?()
            return
        }
        panel.dialog = DialogRequest(
            kind: .confirm,
            title: "Initialize",
            message: "Reset every track, kit and pattern to a new instance ?",
            confirmLabel: "Initialize") { [weak self] _ in self?.hostedInitializeDocument?() }
    }

    @discardableResult
    func loadFile(_ url: URL, intoPad pad: Int) -> Bool {
        hostedLoadPadFile?(slot(engine: selectedEngine, pad: pad), url) ?? false
    }

    /// Audio files dropped on a pad (or the waveform = the selected pad).
    /// ONE file clears any existing layers and replaces the pad's sample;
    /// SEVERAL rebuild the pad's round-robin set from them.
    func loadFiles(_ urls: [URL], intoPad pad: Int) {
        let slot = slot(engine: selectedEngine, pad: pad)
        if urls.count > 1 {
            hostedLoadPadFiles?(slot, urls)
        } else if let url = urls.first {
            _ = hostedLoadPadFile?(slot, url)
        }
    }

    // MARK: Document files (the Browser / a drop)

    /// A Drums document file picked in the Browser / dropped: a `.oxdpad`
    /// into `pad` (nil = the selected pad), a `.oxdkit` / `.oxdtrack` into
    /// the selected track, a `.oxd` PRESET replaces everything (and becomes
    /// the preset the top bar's Save proposes). Undoable through the
    /// document history. False when nothing loaded (the bridge alerted).
    @discardableResult
    func loadDocumentFile(_ url: URL, intoPad pad: Int?, panel: SampleStore) -> Bool {
        guard let kind = Self.documentFileKind(of: url) else { return false }
        if kind == .track { return loadTrackFile(url, sourceTrack: -1, intoTrack: selectedEngine) }
        if kind == .pad, let pad, pad != selectedPad { selectPad(pad) }
        guard hostedLoadDocumentFile?(url) == true else { return false }
        if kind == .preset { panel.notePresetFileLoaded(url) }
        return true
    }

    // MARK: Tracks (a kit + its 16 patterns)

    /// A `.oxdtrack` (`sourceTrack` -1) or track `sourceTrack` of a `.oxd`
    /// preset into track `track` — the Browser's "Load into" / "Import
    /// into", a drop on a track tab. The destination keeps its MIDI channel
    /// and level, mute / solo start off; one undo step.
    @discardableResult
    func loadTrackFile(_ url: URL, sourceTrack: Int, intoTrack track: Int) -> Bool {
        guard (0..<Self.engineCount).contains(track) else { return false }
        return hostedLoadTrack?(url, sourceTrack, track) ?? false
    }

    /// A preset file's tracks, for the Browser's import menu (empty when the
    /// file is not a preset).
    func presetTrackList(_ url: URL) -> [DrumsTrackListEntry] { hostedPresetTrackList?(url) ?? [] }

    /// A track's menu label: "Track 2", or "2. Hats" when it has its own
    /// name (a default name — "Track 2", or the pre-2026-10 bare "2" — is
    /// the plain label).
    static func trackLabel(_ track: Int, name: String) -> String {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        let isDefault = trimmed.isEmpty || trimmed == "\(track + 1)" || trimmed == defaultEngineName(track)
        return isDefault ? defaultEngineName(track) : "\(track + 1). \(trimmed)"
    }

    /// A Geist engine's import-menu label: "3. 909", or "Engine 3" unnamed.
    static func geistEngineLabel(_ engine: Int, name: String) -> String {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        return trimmed.isEmpty ? "Engine \(engine + 1)" : "\(engine + 1). \(trimmed)"
    }

    /// The document's fresh kit name (`kDefaultKitName`).
    static let defaultKitName = "New Kit"

    /// The kit name over the pads ("New Kit" when the kit has none).
    func kitLabel(_ engine: Int) -> String {
        let name = engines[engine].kitName.trimmingCharacters(in: .whitespacesAndNewlines)
        return name.isEmpty ? Self.defaultKitName : name
    }

    /// "Save kit as..." proposes the first real name of: the kit (not "New
    /// Kit"), the track (not "Track n"), the preset (not "New Preset");
    /// "New Kit" when none has one.
    func proposedKitSaveName(_ engine: Int, presetName: String) -> String {
        let trimmed = { (name: String) in name.trimmingCharacters(in: .whitespacesAndNewlines) }
        let kit = trimmed(engines[engine].kitName)
        if !kit.isEmpty, kit != Self.defaultKitName { return kit }
        let track = trimmed(engines[engine].name)
        if !track.isEmpty, track != Self.defaultEngineName(engine), track != "\(engine + 1)" { return track }
        let preset = trimmed(presetName)
        if !preset.isEmpty, preset != SamplePreset.defaultPresetName { return preset }
        return Self.defaultKitName
    }

    // MARK: Geist import

    /// A Geist file picked in the browser / dropped: a `.geist` PRESET replaces
    /// the whole document (not undoable; no confirmation for now — an
    /// "edited" flag would be needed to ask only when it matters), a
    /// `.geistkit` the selected engine's kit, a `.geistpad` the selected pad.
    /// Samples the engine could not find are listed afterwards with the
    /// folder to put them under.
    func requestGeistImport(_ url: URL, panel: SampleStore) {
        guard Self.isGeistFile(url) else { return }
        importGeistFile(url, panel: panel)
    }

    // MARK: Browser keyboard (mac: the VST3 bridge routes the keys)

    /// Up / Down arrow: the previous / next file row of ANY kind, picked
    /// with a single click's rules (audio: AUTOLOAD / PREVIEW; a Drums
    /// document: loads with AUTOLOAD on; Geist: select only). True when
    /// consumed — i.e. a file is selected, even at the list's ends.
    func browserStepSelection(by offset: Int, panel: SampleStore) -> Bool {
        guard panel.browserSelectedFileEntry != nil else { return false }
        if let file = panel.browserNeighbourFile(by: offset) { browserKeyboardPick(file, panel: panel, viaReturn: false) }
        return true
    }

    /// Return: a DOUBLE-CLICK on the selected file row (audio -> the pad,
    /// kit -> the engine, Geist -> import). True when consumed.
    func browserOpenSelection(panel: SampleStore) -> Bool {
        guard let file = panel.browserSelectedFileEntry else { return false }
        browserKeyboardPick(file, panel: panel, viaReturn: true)
        return true
    }

    /// Tab in the search field: the editing ends and the FILES list takes
    /// the keyboard on its FIRST file row (sub-folders skipped), picked like
    /// an arrow step — Up / Down / Return go on from there. An empty list:
    /// only the editing ends.
    func browserFocusFirstFile(panel: SampleStore) {
        panel.browserSearchFocused = false
        guard !panel.browserListing, let first = panel.loadDialogFiles.first(where: { !$0.isDirectory }) else { return }
        browserKeyboardPick(first, panel: panel, viaReturn: false)
    }

    private func browserKeyboardPick(_ file: LoadDialogFileEntry, panel: SampleStore, viaReturn: Bool) {
        // A step drops the multi-selection: one file moves.
        browserExtraSelection = []
        browserSelectionAnchor = file.relativePath
        let ext = (file.name as NSString).pathExtension.lowercased()
        if Self.documentFileKind(ofExtension: ext) != nil {
            panel.browserKeyboardSelect(file)
            if viaReturn || panel.browserAutoload, let url = panel.browserFileURL(file) {
                loadDocumentFile(url, intoPad: nil, panel: panel)
            }
        } else if Self.geistFileExtensions.contains(ext) {
            panel.browserKeyboardSelect(file)
            if viaReturn, let url = panel.browserFileURL(file) { requestGeistImport(url, panel: panel) }
        } else {
            panel.browserKeyboardPick(file, open: viaReturn)
        }
    }

    private func importGeistFile(_ url: URL, panel: SampleStore) {
        guard let result = hostedImportGeistFile?(url) else { return }
        switch result.status {
        case .success:
            var lines: [String] = []
            let missing = result.missingSamples.count
            if missing > 0 {
                let folder = result.folder.isEmpty ? url.deletingLastPathComponent().path : result.folder
                lines.append("Missing \(missing) sample\(missing == 1 ? "" : "s"), please put the samples in a sub-folder of "
                    + "\"\(folder)\" (any name, e.g. \"samples\") and load the file again: "
                    + result.missingSamples.joined(separator: ", "))
            }
            let unsupported = result.unsupportedSamples.count
            if unsupported > 0 {
                // Geist's REX2 sliced loops (one .rx2 spread over many pads):
                // a proprietary compressed format Oxo Drums cannot read.
                lines.append("\(unsupported) file\(unsupported == 1 ? "" : "s") in a format Oxo Drums cannot read "
                    + "(REX2 loops are not supported), the pads using them stay empty: "
                    + result.unsupportedSamples.joined(separator: ", "))
            }
            guard !lines.isEmpty else { return }
            panel.dialog = DialogRequest(kind: .alert, title: "Geist import", message: lines.joined(separator: "\n\n"))
        case .unreadable, .notGeist:
            panel.dialog = DialogRequest(kind: .alert, title: "Geist import",
                                         message: "\"\(url.lastPathComponent)\" is not a Geist preset, kit or pad file.")
        case .loadFailed:
            panel.dialog = DialogRequest(kind: .alert, title: "Geist import",
                                         message: "Could not load \"\(url.lastPathComponent)\".")
        }
    }

    func setChokeGroup(_ group: Int, forPad pad: Int) {
        setChokeGroup(group, forPads: [pad])
    }

    func setChokeGroup(_ group: Int, forPads pads: [Int]) {
        let clamped = min(max(group, 0), Self.chokeGroupCount)
        let mask = pads.reduce(0) { $0 | (1 << $1) }
        guard mask != 0 else { return }
        if let edit = hostedEditPadsParam {
            edit(selectedEngine, mask, .chokeGroup, .absolute, clamped)
        } else if pads.count == 1, let only = pads.first {
            hostedSetPadChokeGroup?(slot(engine: selectedEngine, pad: only), clamped)
        }
    }

    func commonChokeGroup(for pads: [Int]) -> Int? {
        guard let first = pads.first else { return nil }
        let group = pad(first).chokeGroup
        return pads.allSatisfy { pad($0).chokeGroup == group } ? group : nil
    }

    func renamePad(_ pad: Int, to name: String) {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return }
        hostedRenamePad?(slot(engine: selectedEngine, pad: pad), trimmed)
    }

    /// "Rename pad..." (pad menu, sequencer row menu): the name prompt.
    func requestRenamePad(_ pad: Int, panel: SampleStore) {
        panel.dialog = DialogRequest(
            kind: .prompt,
            title: "Rename pad",
            placeholder: "Pad name",
            initialText: self.pad(pad).name,
            promptRequiresNonEmptyInput: true,
            prefersGlobalAccent: true) { [weak self] name in
                self?.renamePad(pad, to: name)
            }
    }

    // MARK: Engine menu (double-click = rename; right-click = copy / paste / initialize)

    func renameEngine(_ engine: Int, to name: String) {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard (0..<Self.engineCount).contains(engine), !trimmed.isEmpty else { return }
        engines[engine].name = trimmed
        hostedRenameEngine?(engine, trimmed)
    }

    func renameKit(_ engine: Int, to name: String) {
        let trimmed = name.trimmingCharacters(in: .whitespacesAndNewlines)
        guard (0..<Self.engineCount).contains(engine), !trimmed.isEmpty else { return }
        engines[engine].kitName = trimmed
        hostedRenameKit?(engine, trimmed)
    }

    /// The track document's pasteboard type (`oxo_drums_track` JSON).
    static let enginePasteboardTypeName = "com.oxo.music.oxodrums.track"

    func copyEngineToClipboard(_ engine: Int) {
        guard let data = hostedEngineDocumentData?(engine) else { return }
#if os(macOS)
        let pasteboard = NSPasteboard.general
        pasteboard.clearContents()
        pasteboard.setData(data, forType: NSPasteboard.PasteboardType(Self.enginePasteboardTypeName))
#else
        UIPasteboard.general.setData(data, forPasteboardType: Self.enginePasteboardTypeName)
#endif
    }

    private static var pasteboardEngineData: Data? {
#if os(macOS)
        NSPasteboard.general.data(forType: NSPasteboard.PasteboardType(enginePasteboardTypeName))
#else
        UIPasteboard.general.data(forPasteboardType: enginePasteboardTypeName)
#endif
    }

    var canPasteEngine: Bool { Self.pasteboardEngineData != nil }

    /// Pastes into `engine` (selected first: a track document loads into
    /// the SELECTED track, its MIDI channel and level stay). Another
    /// instance's copy works the same (the system pasteboard).
    func pasteEngineFromClipboard(_ engine: Int) {
        guard let data = Self.pasteboardEngineData else { return }
        selectEngine(engine)
        _ = hostedLoadDocumentData?(data)
    }

    // MARK: Sequencer clipboards

    /// Pattern `index` of the selected track (the PATTERNS chips' menu, the
    /// row names' menu = the pattern shown).
    func copyPatternToClipboard(_ index: Int) { copySequencer(.pattern, pattern: index, pad: 0) }
    func pastePatternFromClipboard(_ index: Int) { pasteSequencer(.pattern, pattern: index, pad: 0) }
    /// `pad`'s EVENTS (every lane) in the pattern shown; the paste writes
    /// them into the pattern shown.
    func copyPadEventsToClipboard(_ pad: Int) { copySequencer(.padEvents, pattern: pattern.index, pad: pad) }
    func pastePadEventsFromClipboard(_ pad: Int) { pasteSequencer(.padEvents, pattern: pattern.index, pad: pad) }

    func canPasteSequencer(_ kind: DrumsSequencerClipboard) -> Bool { Self.pasteboardData(kind) != nil }

    /// Pattern `index` of the selected track as a Standard MIDI File = what
    /// the sequencer plays (DrumsCore/MidiExport.hpp): "Export MIDI
    /// file...", a PATTERNS chip dragged out of the window.
    func patternMidiData(_ index: Int) -> Data? { hostedSequencerClipboard?(selectedEngine, .midiFile, index, 0) }

    /// "Track 1 Pattern 5.mid" (the track's name, file-safe).
    func patternMidiFileName(_ index: Int) -> String {
        let stem = "\(engineLabel(selectedEngine)) Pattern \(index + 1)"
            .replacingOccurrences(of: "/", with: "-").replacingOccurrences(of: ":", with: "-")
        return "\(stem).mid"
    }

    /// The PATTERNS chip being dragged (dimmed meanwhile; mac).
    var patternDragSource: Int?

    /// A PATTERNS chip dropped on another one: SWAP, or COPY (`copy`). A swap
    /// touching the pattern shown selects the other one (launch-quantized),
    /// so the playing content follows its chip; a copy selects nothing.
    func dropPattern(_ source: Int, onto target: Int, copy: Bool) {
        guard source != target else { return }
        patternTool = .none
        if copy {
            edit(.copy, source, target)
            return
        }
        edit(.swap, source, target)
        if source == pattern.index { edit(.select, target) } else if target == pattern.index { edit(.select, source) }
    }

    /// A Standard MIDI File REPLACES pattern `index` of the selected track
    /// (the PATTERNS chips' menu "Import MIDI file...", a `.mid` dropped on
    /// the sequencer = the pattern shown, on a PATTERNS chip = that one):
    /// DrumsCore/MidiImport.hpp, one undo step. False when nothing landed.
    @discardableResult
    func importMidiFile(_ url: URL, intoPattern index: Int) -> Bool {
        let scoped = url.startAccessingSecurityScopedResource()
        defer { if scoped { url.stopAccessingSecurityScopedResource() } }
        guard let data = try? Data(contentsOf: url) else { return false }
        return hostedPasteSequencerClipboard?(data, selectedEngine, .midiFile, index, 0) ?? false
    }

    private func copySequencer(_ kind: DrumsSequencerClipboard, pattern: Int, pad: Int) {
        guard let data = hostedSequencerClipboard?(selectedEngine, kind, pattern, pad) else { return }
        Self.writePasteboard([(kind.pasteboardTypeName, data)])
    }

    private func pasteSequencer(_ kind: DrumsSequencerClipboard, pattern: Int, pad: Int) {
        guard let data = Self.pasteboardData(kind) else { return }
        _ = hostedPasteSequencerClipboard?(data, selectedEngine, kind, pattern, pad)
    }

    private static func pasteboardData(_ kind: DrumsSequencerClipboard) -> Data? {
#if os(macOS)
        NSPasteboard.general.data(forType: NSPasteboard.PasteboardType(kind.pasteboardTypeName))
#else
        UIPasteboard.general.data(forPasteboardType: kind.pasteboardTypeName)
#endif
    }

    /// Track menu / top menu "Initialize track", track menu "Initialize
    /// sequencer" / "Initialize kit", pad menu "Initialize kit": asks first,
    /// always (one track is cheap to check but the confirm is the pattern
    /// CLEAR's). Undoable, one step.
    func requestInitializeEngine(_ engine: Int, scope: DrumsEngineInitScope = .track, panel: SampleStore) {
        guard (0..<Self.engineCount).contains(engine) else { return }
        let label = engineLabel(engine)
        let (title, message): (String, String) = switch scope {
        case .track: ("Initialize track", "Reset track \(label) — its kit, patterns, name and channel — to a new instance's ?")
        case .sequencer: ("Initialize patterns", "Clear the 16 patterns of track \(label) ? Its kit stays.")
        case .kit: ("Initialize kit", "Empty the 16 pads of track \(label) ? Its patterns stay.")
        }
        panel.dialog = DialogRequest(
            kind: .confirm,
            title: title,
            message: message,
            confirmLabel: "Initialize") { [weak self] _ in self?.hostedInitializeEngine?(engine, scope) }
    }

    /// Velocity for a press at `y` inside a cell of height `height`:
    /// 127 at the top edge down to ~30 at the bottom.
    static func velocity(forPressAt y: CGFloat, cellHeight height: CGFloat) -> Int {
        guard height > 0 else { return 100 }
        let fraction = 1 - min(max(y / height, 0), 1)
        return Int((30 + fraction * 97).rounded())
    }
}

// MARK: - Sequencer

extension DrumsStore {
    /// The engine's `PatternJSON` (the codec's pattern object + "index").
    func applyPattern(_ data: Data) {
        guard let object = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return }
        var next = DrumsPatternModel()
        if let index = object["index"] as? Int { next.index = min(max(index, 0), Self.patternsPerEngine - 1) }
        if let name = object["name"] as? String { next.name = name }
        if let resolution = object["resolution"] as? Int { next.resolution = resolution }
        if let direction = object["direction"] as? Int { next.direction = direction }
        if let pads = object["pads"] as? [[String: Any]] {
            for (padIndex, padObject) in pads.prefix(Self.padsPerEngine).enumerated() {
                var lanes = DrumsPadLanes()
                for kind in DrumsLaneKind.allCases {
                    guard let laneObject = padObject[kind.key] as? [String: Any] else { continue }
                    var lane = DrumsLane(kind: kind)
                    if let last = laneObject["last_step"] as? Int { lane.lastStep = min(max(last, 1), Self.stepCount) }
                    if let smooth = laneObject["smooth"] as? Int { lane.smooth = min(max(smooth, 0), 100) }
                    if let steps = laneObject["steps"] as? [Int] {
                        for (step, value) in steps.prefix(Self.stepCount).enumerated() { lane.steps[step] = value }
                    }
                    lanes[kind] = lane
                }
                if let chord = padObject["chord"] as? [Int] {
                    for (slot, offset) in chord.prefix(Self.chordSlotCount).enumerated() {
                        lanes.chord[slot] = min(max(offset, -Self.chordMaxOffset), Self.chordMaxOffset)
                    }
                }
                next.pads[padIndex] = lanes
            }
        }
        if next != pattern { pattern = next }
    }

    private func edit(_ command: DrumsPatternCommand, _ args: Int...) {
        hostedPatternEdit?(selectedEngine, command.rawValue, args)
    }

    // MARK: Steps

    func gate(pad: Int, step: Int) -> Bool { pattern.pads[pad][.gate].steps[step] != 0 }

    /// The note covering the cell (its start, length), nil off a note.
    func note(pad: Int, step: Int) -> DrumsGateNote? { pattern.note(pad: pad, step: step) }

    func setGate(pad: Int, step: Int, on: Bool) {
        guard (0..<Self.padsPerEngine).contains(pad), (0..<Self.stepCount).contains(step) else { return }
        if lastStepMode != .off {
            applyLastStepMode(pad: pad, lane: .gate, lastStep: step + 1)
            return
        }
        let value = on ? 1 : 0
        guard pattern.pads[pad][.gate].steps[step] != value else { return }
        pattern.pads[pad][.gate].steps[step] = value
        edit(.setStep, pattern.index, pad, DrumsLaneKind.gate.rawValue, step, value)
    }

    func laneValue(pad: Int, lane: DrumsLaneKind, step: Int) -> Int { pattern.pads[pad][lane].steps[step] }

    func setLaneValue(pad: Int, lane: DrumsLaneKind, step: Int, value: Int) {
        guard (0..<Self.padsPerEngine).contains(pad), (0..<Self.stepCount).contains(step) else { return }
        if lastStepMode != .off {
            applyLastStepMode(pad: pad, lane: lane, lastStep: step + 1)
            return
        }
        let clamped = min(max(value, lane.range.lowerBound), lane.range.upperBound)
        guard pattern.pads[pad][lane].steps[step] != clamped else { return }
        pattern.pads[pad][lane].steps[step] = clamped
        edit(.setStep, pattern.index, pad, lane.rawValue, step, clamped)
    }

    /// The lane's SMOOTH knob (slew, 0..100); coalesced into one history
    /// step per drag by the engine.
    func setLaneSmooth(pad: Int, lane: DrumsLaneKind, value: Int) {
        guard (0..<Self.padsPerEngine).contains(pad), lane.isSmoothable else { return }
        let clamped = min(max(value, 0), 100)
        guard pattern.pads[pad][lane].smooth != clamped else { return }
        pattern.pads[pad][lane].smooth = clamped
        edit(.setLaneSmooth, pattern.index, pad, lane.rawValue, clamped)
    }

    /// One CHORD MEMORY slot of the pad in the pattern shown; a drag =
    /// one history step (the engine coalesces).
    func setChordOffset(pad: Int, slot: Int, offset: Int) {
        guard (0..<Self.padsPerEngine).contains(pad), (0..<Self.chordSlotCount).contains(slot) else { return }
        let clamped = min(max(offset, -Self.chordMaxOffset), Self.chordMaxOffset)
        guard pattern.pads[pad].chord[slot] != clamped else { return }
        pattern.pads[pad].chord[slot] = clamped
        edit(.setPadChord, pattern.index, pad, slot, clamped)
    }

    func resetChord(pad: Int) {
        for slot in 0..<Self.chordSlotCount { setChordOffset(pad: pad, slot: slot, offset: 0) }
    }

    /// Every step of the lane back to its default (a triple click on the
    /// parameter lane); one history step in the engine.
    func resetLane(pad: Int, lane: DrumsLaneKind) {
        guard (0..<Self.padsPerEngine).contains(pad) else { return }
        let steps = Array(repeating: lane.defaultValue, count: Self.stepCount)
        guard pattern.pads[pad][lane].steps != steps else { return }
        pattern.pads[pad][lane].steps = steps
        edit(.resetLane, pattern.index, pad, lane.rawValue)
    }

    /// POSITION's "Spread on N bars": the pad plays its `count` slices in a
    /// row over the first `steps` steps — slice k on the k-th of `count`
    /// evenly spread steps (rounded), each note held up to the next one, the
    /// other notes of those steps cleared, every lane of the pad `steps`
    /// long. One undo step.
    func spreadSlices(pad: Int, count: Int, steps: Int) {
        guard (0..<Self.padsPerEngine).contains(pad), count > 0, count <= steps, steps <= Self.stepCount else { return }
        let starts = (0...count).map { ($0 * steps * 2 + count) / (count * 2) }
        var gates = Array(repeating: 0, count: steps)
        for slice in 0..<count { gates[starts[slice]] = starts[slice + 1] - starts[slice] }
        beginPatternGesture()
        for step in 0..<steps { writeCell(pad: pad, lane: .gate, step: step, value: gates[step]) }
        for slice in 0..<count { writeCell(pad: pad, lane: .position, step: starts[slice], value: slice + 1) }
        setLastStep(pad: pad, lane: nil, lastStep: steps)
        endPatternGesture()
    }

    /// POSITION's "Spread on >" bar counts.
    static let spreadBars = [1, 2, 3, 4, 6, 8]

    /// Steps of `bars` 4/4 bars at a pattern `resolution`; nil = not a whole
    /// number of steps (1/16D: 10.67 a bar).
    static func steps(bars: Int, resolution: Int) -> Int? {
        let base = resolution % 100, modifier = resolution / 100
        let (num, den) = modifier == 1 ? (2, 3) : modifier == 2 ? (3, 2) : (1, 1)
        let product = bars * base * num
        return product % den == 0 ? product / den : nil
    }

    // MARK: Gate grid gestures (DrumsGateGestures.swift)

    /// A sequencer mouse gesture = ONE undo step (engine `EditGroup`): the
    /// cell edits between begin and end merge, their snapshot pushes and
    /// the bridge's pattern re-reads wait for `flushPatternGesture`.
    func beginPatternGesture() {
        if patternGestureOpen { endPatternGesture() }
        patternGestureOpen = true
        edit(.editGroup, 0)
    }

    func flushPatternGesture() {
        guard patternGestureOpen else { return }
        edit(.editGroup, 1)
    }

    func endPatternGesture() {
        guard patternGestureOpen else { return }
        patternGestureOpen = false
        edit(.editGroup, 2)
    }

    /// One cell written as is (no last-step mode; the lane's clamp).
    func writeCell(pad: Int, lane: DrumsLaneKind, step: Int, value: Int) {
        guard (0..<Self.padsPerEngine).contains(pad), (0..<Self.stepCount).contains(step) else { return }
        let clamped = min(max(value, lane.range.lowerBound), lane.range.upperBound)
        guard pattern.pads[pad][lane].steps[step] != clamped else { return }
        pattern.pads[pad][lane].steps[step] = clamped
        edit(.setStep, pattern.index, pad, lane.rawValue, step, clamped)
    }

    /// Every step cell where `target` differs from the model (a move / copy
    /// recomputed from its origin each pointer event).
    func writeCells(from target: DrumsPatternModel) {
        for pad in 0..<Self.padsPerEngine {
            for kind in DrumsLaneKind.allCases {
                let wanted = target.pads[pad][kind].steps
                guard wanted != pattern.pads[pad][kind].steps else { continue }
                for step in 0..<Self.stepCount where wanted[step] != pattern.pads[pad][kind].steps[step] {
                    writeCell(pad: pad, lane: kind, step: step, value: wanted[step])
                }
            }
        }
    }

    /// The gate grid's selected notes (another engine or pattern = none:
    /// the selection belongs to what it was drawn on).
    var selectedGateCells: Set<DrumsGateCell> {
        let context = DrumsGateSelection.Context(engine: selectedEngine, pattern: pattern.index)
        return gateSelection.context == context ? gateSelection.cells : []
    }

    func isGateSelected(pad: Int, step: Int) -> Bool {
        selectedGateCells.contains(DrumsGateCell(pad: pad, step: step))
    }

    func setGateSelection(_ cells: Set<DrumsGateCell>) {
        let next = DrumsGateSelection(
            context: .init(engine: selectedEngine, pattern: pattern.index), cells: cells)
        if next != gateSelection { gateSelection = next }
    }

    func clearGateSelection() {
        if !gateSelection.cells.isEmpty { gateSelection = DrumsGateSelection() }
    }

    /// The selection's notes still on the grid.
    var selectedGateNotes: [DrumsGateNote] {
        selectedGateCells.compactMap { gate(pad: $0.pad, step: $0.step) ? note(pad: $0.pad, step: $0.step) : nil }
    }

    /// CLONE: the selection copied right after itself (offset = its span,
    /// earliest start to latest end, every row), every lane's values with
    /// it, the overlap rule applied; what does not fit the 128 steps is
    /// dropped (a note running past the end is cut there). The clones are
    /// the selection afterwards. One undo step. False = nothing cloned.
    @discardableResult
    func cloneGateSelection() -> Bool {
        let sources = selectedGateNotes
        guard let first = sources.map(\.step).min(), let last = sources.map(\.end).max() else { return false }
        let offset = last - first
        let fitting = sources.filter { $0.step + offset < Self.stepCount }
        guard offset > 0, !fitting.isEmpty else { return false }
        var target = pattern
        for source in fitting {
            for kind in DrumsLaneKind.allCases where kind != .gate {
                target.pads[source.pad][kind].steps[source.step + offset] = pattern.pads[source.pad][kind].steps[source.step]
            }
        }
        let clones = fitting.map {
            DrumsGateNote(pad: $0.pad, step: $0.step + offset, length: min($0.length, Self.stepCount - ($0.step + offset)))
        }
        target.placeNotes(clones)
        beginPatternGesture()
        writeCells(from: target)
        endPatternGesture()
        setGateSelection(Set(clones.map(\.cell)))
        return true
    }

    // MARK: Presence ("there are events here": a gate on)

    /// A pattern of the selected engine holds a gate on: the current one
    /// from its live model (edited optimistically), the others from the
    /// summary's `pattern_events` mask.
    func patternHasEvents(_ index: Int) -> Bool {
        if index == pattern.index {
            return pattern.pads.contains { $0[.gate].steps.contains { $0 != 0 } }
        }
        return engines[selectedEngine].patternEventsMask & (1 << index) != 0
    }

    /// A pattern of ANY engine holds a gate on (the selected engine's rules).
    func patternHasEvents(engine: Int, index: Int) -> Bool {
        if engine == selectedEngine { return patternHasEvents(index) }
        return engines[engine].patternEventsMask & (1 << index) != 0
    }

    /// A scene references at least one present pattern (the scene chips'
    /// presence lines).
    func sceneHasEvents(_ scene: Int) -> Bool {
        scenes[scene].patterns.enumerated().contains { patternHasEvents(engine: $0.offset, index: $0.element) }
    }

    /// The armed LAST mode consumed by a cell click: LAST A = every lane of
    /// EVERY pad (the pattern length), LAST P = every lane of the clicked
    /// pad, LAST L = the clicked lane only (a pad's gate row or the
    /// parameter lane = the selected pad's). One shot.
    private func applyLastStepMode(pad: Int, lane: DrumsLaneKind, lastStep: Int) {
        switch lastStepMode {
        case .allLanes: setPatternLastStep(lastStep)
        case .padLanes: setLastStep(pad: pad, lane: nil, lastStep: lastStep)
        case .currentLane: setLastStep(pad: pad, lane: lane, lastStep: lastStep)
        case .off: break
        }
        lastStepMode = .off
    }

    /// `lane` nil = every lane of the pad.
    func setLastStep(pad: Int, lane: DrumsLaneKind?, lastStep: Int) {
        let last = min(max(lastStep, 1), Self.stepCount)
        for kind in DrumsLaneKind.allCases where lane == nil || lane == kind {
            pattern.pads[pad][kind].lastStep = last
        }
        edit(.setLaneLastStep, pattern.index, pad, lane?.rawValue ?? -1, last)
    }

    /// "Pattern length": every lane of every pad.
    func setPatternLastStep(_ lastStep: Int) {
        let last = min(max(lastStep, 1), Self.stepCount)
        for pad in pattern.pads.indices {
            for kind in DrumsLaneKind.allCases { pattern.pads[pad][kind].lastStep = last }
        }
        edit(.setPatternLastStep, pattern.index, last)
    }

    /// The gate lane's last step, the row's visible length.
    func gateLastStep(pad: Int) -> Int { pattern.pads[pad][.gate].lastStep }

    func setResolution(_ resolution: Int) {
        pattern.resolution = resolution
        edit(.setResolution, pattern.index, resolution)
    }

    func setDirection(_ direction: Int) {
        pattern.direction = direction
        edit(.setDirection, pattern.index, direction)
    }

    // MARK: Patterns row

    /// The selected engine's pending pattern switch, nil when none.
    var pendingPattern: Int? {
        let pending = engines[selectedEngine].pendingPattern
        return pending >= 0 ? pending : nil
    }

    /// A pattern button: the armed tool's target, else a (quantized) switch
    /// — PENDING until the engine reaches the launch boundary; tapping the
    /// playing pattern again drops a pending switch.
    func tapPattern(_ index: Int) {
        let index = min(max(index, 0), Self.patternsPerEngine - 1)
        switch patternTool {
        // Copy / Swap then SELECT the target (launch-quantized), as if it
        // had been clicked right after.
        case .copy:
            patternTool = .none
            edit(.copy, pattern.index, index)
            if index != pattern.index { edit(.select, index) }
        case .swap:
            patternTool = .none
            edit(.swap, pattern.index, index)
            if index != pattern.index { edit(.select, index) }
        case .none:
            guard index != pattern.index || pendingPattern != nil else { return }
            edit(.select, index)
        }
    }

    func armPatternTool(_ tool: DrumsPatternTool) {
        patternTool = patternTool == tool ? .none : tool
    }

    func clearPattern(_ index: Int) {
        patternTool = .none
        edit(.clear, index)
    }

    /// Launch quantization choices, in 16ths (0 = switch now).
    static let launchGrids = [0, 4, 16, 32, 64]
    static func launchGridLabel(_ sixteenths: Int) -> String {
        switch sixteenths {
        case 0: return "Now"
        case 4: return "1 beat"
        case 16: return "1 bar"
        default: return sixteenths % 16 == 0 ? "\(sixteenths / 16) bars" : "\(sixteenths)/16"
        }
    }

    func shiftPattern(_ delta: Int) { edit(.shift, pattern.index, delta) }
    /// The view follows (the ruler's FIT): the pattern re-reads at once.
    func doublePattern() {
        edit(.double, pattern.index)
        fitViewToPattern()
    }
    func halvePattern() { edit(.halve, pattern.index) }

    /// Preset-wide (every engine); a drag calls this per pointer move, so
    /// only a CHANGED value reaches the engine (each push = 4 snapshots).
    func setSwing(_ percent: Int) {
        let clamped = min(max(percent, 50), 75)
        guard clamped != swing else { return }
        swing = clamped
        swingOffer = 0
        edit(.setSwing, swing)
    }

    /// The scene bar's track swing chip: apply (= SWING, one undo step) or
    /// dismiss.
    func applySwingOffer() {
        if swingOffer >= 50 { setSwing(swingOffer) }
    }
    static func swingLabel(_ swing: Int) -> String { swing <= 50 ? "OFF" : "\(swing)%" }
    func dismissSwingOffer() {
        guard swingOffer != 0 else { return }
        swingOffer = 0
        edit(.dismissSwingOffer)
    }

    func setLaunchGrid(_ sixteenths: Int) {
        launchGridSixteenths = sixteenths
        OxoStorage.sharedDefaults.set(sixteenths, forKey: Self.launchGridDefaultsKey)
        edit(.setLaunchGrid, sixteenths)
    }

    /// Both launch grids into the engine (bridge attach: the engine's
    /// document starts at the defaults, ours at the user's preferences).
    func pushLaunchGridPreferences() {
        edit(.setLaunchGrid, launchGridSixteenths)
        edit(.setSceneLaunchGrid, sceneLaunchGridSixteenths)
    }

    // MARK: Scene bar

    /// The pending scene (a launch some engine still waits on), nil when none.
    var pendingSceneIndex: Int? { pendingScene >= 0 ? pendingScene : nil }

    /// A scene chip: the armed tool's target (Copy / Swap, then the target is
    /// selected as if clicked), else the scene is SELECTED = every engine
    /// whose pattern differs is armed on the scene launch grid. Selecting
    /// the selected scene again re-arms it (a hand-picked pattern since is
    /// already stored into it, so nothing moves).
    func tapScene(_ index: Int) {
        let index = min(max(index, 0), Self.sceneCount - 1)
        switch sceneTool {
        case .copy:
            sceneTool = .none
            edit(.copyScene, selectedScene, index)
            edit(.selectScene, index)
        case .swap:
            sceneTool = .none
            edit(.swapScene, selectedScene, index)
            edit(.selectScene, index)
        case .none:
            selectedScene = index
            edit(.selectScene, index)
        }
    }

    func armSceneTool(_ tool: DrumsPatternTool) {
        sceneTool = sceneTool == tool ? .none : tool
    }

    /// A scene chip dropped on another one: SWAP, or COPY (`copy`). The
    /// selected scene's content keeps playing: a swap touching it selects
    /// the other chip (same patterns, nothing moves); a copy OVER it re-arms
    /// it (its new patterns launch on the scene grid).
    func dropScene(_ source: Int, onto target: Int, copy: Bool) {
        guard source != target else { return }
        sceneTool = .none
        let selected = selectedScene
        if copy {
            edit(.copyScene, source, target)
            if target == selected { edit(.selectScene, target) }
            return
        }
        edit(.swapScene, source, target)
        let follow = source == selected ? target : target == selected ? source : nil
        if let follow {
            selectedScene = follow
            edit(.selectScene, follow)
        }
    }

    func setSceneLaunchGrid(_ sixteenths: Int) {
        sceneLaunchGridSixteenths = sixteenths
        OxoStorage.sharedDefaults.set(sixteenths, forKey: Self.sceneLaunchGridDefaultsKey)
        edit(.setSceneLaunchGrid, sixteenths)
    }

    /// Double-click on a scene chip: the rename & init dialog.
    func openSceneEditor(_ scene: Int) {
        sceneTool = .none
        sceneEditor = DrumsSceneEditorRequest(scene: scene, name: sceneLabel(scene))
    }

    /// The dialog's OK: the name (trimmed, non-empty) and, when a pattern
    /// was picked, every engine of the scene on it (the selected scene
    /// re-arms in the engine).
    func confirmSceneEditor() {
        guard let request = sceneEditor else { return }
        sceneEditor = nil
        let trimmed = request.name.trimmingCharacters(in: .whitespacesAndNewlines)
        if !trimmed.isEmpty, trimmed != scenes[request.scene].name {
            scenes[request.scene].name = trimmed
            hostedRenameScene?(request.scene, trimmed)
        }
        if let pattern = request.pattern {
            scenes[request.scene].patterns = Array(repeating: pattern, count: Self.engineCount)
            edit(.setScenePatterns, request.scene, pattern)
        }
    }

    func toggleSequencer() {
        sequencerOn.toggle()
        edit(.setSequencerOn, sequencerOn ? 1 : 0)
    }

    func toggleLiveRecord() {
        liveRecord.toggle()
        hostedSetLiveStepRecord?(liveRecord)
    }

    /// One shot: armed until the next downbeat consumes it (the bridge's
    /// poll clears `resyncArmed`); a second press while armed is a no-op.
    func resync() {
        guard !resyncArmed else { return }
        resyncArmed = true
        edit(.resync)
    }

    func setMute(pad: Int, _ mute: Bool) {
        engines[selectedEngine].pads[pad].mute = mute
        edit(.setPadMute, pad, mute ? 1 : 0)
    }

    func setSolo(pad: Int, _ solo: Bool) {
        engines[selectedEngine].pads[pad].solo = solo
        edit(.setPadSolo, pad, solo ? 1 : 0)
    }

    /// ENGINE mute (the track's M, Option-click on a tab): the target is the
    /// engine itself, whichever is selected. No track solo (4 tracks).
    func setMute(engine: Int, _ mute: Bool) {
        guard (0..<Self.engineCount).contains(engine), engines[engine].mute != mute else { return }
        engines[engine].mute = mute
        hostedPatternEdit?(engine, DrumsPatternCommand.setEngineMute.rawValue, [mute ? 1 : 0])
    }

    /// ENGINE LEVEL (the knob after each tab, -48..12 dB): coalesced in the
    /// history like SWING, so a drag is one undo step.
    static let engineLevelDbRange = -48...12
    func setLevel(engine: Int, db: Int) {
        let db = min(max(db, Self.engineLevelDbRange.lowerBound), Self.engineLevelDbRange.upperBound)
        guard (0..<Self.engineCount).contains(engine), engines[engine].levelDb != db else { return }
        engines[engine].levelDb = db
        hostedPatternEdit?(engine, DrumsPatternCommand.setEngineLevel.rawValue, [db])
    }

    // MARK: Sequencer view (zoom / pan on the ruler)

    // The audio editor's viewport (`AudioEditorModel`) in steps: `viewZoom`
    // 1 = all `stepCount` steps .. 16 = 8 (`minVisibleSteps`; a new instance
    // shows 16, zoom 8), `viewCenter` = the step at the middle. View state
    // SAVED WITH THE PRESET (`sequencer_zoom` / `sequencer_center`; the FILE
    // stores 64 / visible steps, C++ `EncodeSequencerZoom`, the summary this
    // zoom): every move goes to the engine's document, `applySummary` adopts
    // a loaded one.
    static let minVisibleSteps: CGFloat = 8
    static var maxViewZoom: CGFloat { CGFloat(stepCount) / minVisibleSteps }

    var viewport: DrumsViewport {
        let zoom = min(max(viewZoom, 1), Self.maxViewZoom)
        let length = CGFloat(Self.stepCount) / zoom
        let start = min(max(viewCenter - length / 2, 0), CGFloat(Self.stepCount) - length)
        return DrumsViewport(start: start, length: length)
    }

    /// Multiplies the zoom, keeping the step under `anchorX` in place.
    func zoomView(by factor: CGFloat, anchorX: CGFloat, width: CGFloat) {
        setViewZoom(viewZoom * factor, keeping: viewport.step(atX: anchorX, width: width), atX: anchorX, width: width)
    }

    func setViewZoom(_ next: CGFloat, keeping step: CGFloat, atX x: CGFloat, width: CGFloat) {
        let zoom = min(max(next, 1), Self.maxViewZoom)
        let length = CGFloat(Self.stepCount) / zoom
        setView(zoom: zoom, center: step - x / max(width, 1) * length + length / 2)
    }

    /// Scrolls by `dx` points (content follows the pointer).
    func panView(byPoints dx: CGFloat, width: CGFloat) {
        let view = viewport
        setView(zoom: viewZoom, center: view.start + view.length / 2 - dx / max(width, 1) * view.length)
    }

    /// The centre kept inside the pattern, so a pan past an end does not
    /// bank travel that the next pan back must undo first.
    private func setView(zoom: CGFloat, center: CGFloat) {
        let length = CGFloat(Self.stepCount) / zoom
        let clamped = min(max(center, length / 2), CGFloat(Self.stepCount) - length / 2)
        guard zoom != viewZoom || clamped != viewCenter else { return }
        if zoom != viewZoom { viewZoom = zoom }
        if clamped != viewCenter { viewCenter = clamped }
        hostedSetSequencerView?(Double(zoom), Double(clamped))
    }

    /// Ruler double-click "fit all": from step 1 to the longest last step of
    /// any lane of any pad (`minVisibleSteps` at least).
    func fitViewToPattern() {
        let longest = pattern.pads.map { $0.lanes.map(\.lastStep).max() ?? 16 }.max() ?? 16
        let length = max(CGFloat(longest), Self.minVisibleSteps)
        setView(zoom: CGFloat(Self.stepCount) / length, center: length / 2)
    }

    // The ruler's drag (the audio editor's): down = zoom in, up = out, the
    // pressed step stays under the pointer (so sideways = pan).
    func rulerPointerDown(x: CGFloat, y: CGFloat, width: CGFloat) {
        rulerDrag = (viewport.step(atX: x, width: width), viewZoom, CGPoint(x: x, y: y), false)
    }

    func rulerPointerDragged(x: CGFloat, y: CGFloat, width: CGFloat) {
        guard var drag = rulerDrag else { return }
        if !drag.moved, hypot(x - drag.start.x, y - drag.start.y) < 3 { return }
        drag.moved = true
        rulerDrag = drag
        let next = drag.startZoom * pow(2, (y - drag.start.y) / AudioEditorModel.dragZoomPointsPerDouble)
        setViewZoom(next, keeping: drag.anchorStep, atX: x, width: width)
    }

    func rulerPointerUp() { rulerDrag = nil }

    /// Scroll deltas in points: dy zooms around the pointer, dx pans.
    func rulerWheel(deltaX: CGFloat, deltaY: CGFloat, x: CGFloat, width: CGFloat) {
        if deltaY != 0 { zoomView(by: pow(2, deltaY / AudioEditorModel.wheelZoomPointsPerDouble), anchorX: x, width: width) }
        if deltaX != 0 { panView(byPoints: deltaX, width: width) }
    }

    func rulerMagnify(scale: CGFloat, x: CGFloat, width: CGFloat) {
        if rulerMagnifyStartZoom == nil { rulerMagnifyStartZoom = viewZoom }
        setViewZoom((rulerMagnifyStartZoom ?? viewZoom) * scale, keeping: viewport.step(atX: x, width: width),
                    atX: x, width: width)
    }

    func rulerMagnifyEnded() { rulerMagnifyStartZoom = nil }

    // MARK: Playhead (polymetric: one per lane)

    /// The step a lane is on now (0-based inside its own `lastStep` window),
    /// nil when stopped. MIRRORS `oxo::engine::DirectedLaneIndex` on the
    /// engine's monotonic counter — track index = pad.
    func playheadStep(pad: Int, lane: DrumsLaneKind) -> Int? {
        guard let global = playheadGlobalStep, pattern.pads.indices.contains(pad) else { return nil }
        return Self.directedLaneIndex(global, count: pattern.pads[pad][lane].lastStep,
                                      direction: pattern.direction, track: pad)
    }

    static func directedLaneIndex(_ global: Int, count rawCount: Int, direction: Int, track: Int) -> Int {
        let count = max(1, rawCount)
        switch direction {
        case 1: return count - 1 - modulo(global, count)
        case 2:
            guard count >= 2 else { return 0 }
            let period = 2 * count - 2
            let phase = modulo(global, period)
            return phase < count ? phase : period - phase
        case 3:
            let period = 2 * count
            let phase = modulo(global, period)
            return phase < count ? phase : period - 1 - phase
        case 4: return modulo(randomStepPosition(global, track: track), count)
        case 5: return smartRandomLaneIndex(global, count: count, track: track)
        default: return modulo(global, count)
        }
    }

    private static func modulo(_ value: Int, _ count: Int) -> Int {
        let r = value % count
        return r < 0 ? r + count : r
    }

    private static func floorDiv(_ value: Int, _ count: Int) -> Int {
        (value - modulo(value, count)) / count
    }

    /// `oxo::engine::RandomStepPosition`: one shared non-negative draw per tick.
    private static func randomStepPosition(_ global: Int, track: Int) -> Int {
        let z = splitMix64Finalize(UInt64(bitPattern: Int64(global)) &+ (0x9E3779B97F4A7C15 &* UInt64(track + 1)))
        return Int(z & 0x7FFF_FFFF_FFFF_FFFF)
    }

    /// `oxo::engine::SmartRandomLaneIndex`: a deterministic permutation per
    /// N-step block.
    private static func smartRandomLaneIndex(_ global: Int, count: Int, track: Int) -> Int {
        let block = floorDiv(global, count)
        let indexInBlock = modulo(global, count)
        let blockSeed = UInt64(bitPattern: Int64(block))
            &+ (0x9E3779B97F4A7C15 &* UInt64(track + 1))
            &+ (0xD1B54A32D192ED03 &* UInt64(count + 1))
        var ranked: [(key: UInt64, index: Int)] = []
        ranked.reserveCapacity(count)
        for i in 0..<count {
            let itemSeed: UInt64 = blockSeed &+ (0x94D049BB133111EB &* UInt64(i + 1))
            ranked.append((key: splitMix64Finalize(itemSeed), index: i))
        }
        ranked.sort { lhs, rhs in
            if lhs.key != rhs.key { return lhs.key < rhs.key }
            return lhs.index < rhs.index
        }
        return ranked[indexInBlock].index
    }

    private static func splitMix64Finalize(_ value: UInt64) -> UInt64 {
        var z = value
        z = (z ^ (z >> 30)) &* 0xBF58476D1CE4E5B9
        z = (z ^ (z >> 27)) &* 0x94D049BB133111EB
        return z ^ (z >> 31)
    }

    static func resolutionLabel(_ resolution: Int) -> String {
        let base = resolution % 100
        let modifier = resolution / 100
        return "1/\(base)" + (modifier == 1 ? "D" : modifier == 2 ? "T" : "")
    }

    /// Oxo Sample's 18 divisions, row-major in `resolutionColumns`: straight,
    /// dotted, triplet rows, finest first.
    static let resolutions = [32, 16, 8, 4, 2, 1,
                              132, 116, 108, 104, 102, 101,
                              232, 216, 208, 204, 202, 201]
    static let resolutionColumns = 6

    static let directionLabels = ["→", "←", "↔", "↔2", "RND", "RND+"]
}
