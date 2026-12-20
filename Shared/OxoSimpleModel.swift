//
//  OxoSimpleModel.swift
//  Shared between the standalone app and the AU extension.
//
//  Preset/document model. JSON shape mirrors the HTML prototype's
//  preset.json / example_slot.jsonc 1:1 (snake_case keys, loop_mode and
//  mode as strings). See example_slot.jsonc for full field semantics.
//

import Foundation
import UniformTypeIdentifiers

/// Running build, as "1.1 (3)". Stamped into every saved preset and read by
/// the About screen. Bundle(for:) instead of Bundle.main so the value is the
/// binary actually running (app or appex) whatever the host does.
enum OxoAppVersion {
    private final class BundleMarker {}

    static let label: String = {
        let info = Bundle(for: BundleMarker.self).infoDictionary ?? [:]
        let version = info["CFBundleShortVersionString"] as? String ?? "?"
        let build = info["CFBundleVersion"] as? String ?? "?"
        return "\(version) (\(build))"
    }()
}

enum SlotLoopMode: String, Codable, CaseIterable {
    case off
    case forward
    case alternate

    var engineValue: Int32 {
        switch self {
        case .off: return 0
        case .forward: return 1
        case .alternate: return 2
        }
    }
}

enum LfoPhaseMode: String, Codable, CaseIterable {
    case trig
    case free

    var engineValue: Int32 {
        switch self {
        case .trig: return 0
        case .free: return 1
        }
    }
}

enum LfoTarget: String, Codable, CaseIterable {
    case pitch
    case lpf
    case loop // loop point; slot-level, engine applies it in FREE phase mode only
    case phaseDistortion // phase distortion of the loop cycle (PWM on a square single cycle)
    case position // wavetable POSITION: read-side blend between neighbouring waves

    var engineValue: Int32 {
        switch self {
        case .pitch: return 0
        case .lpf: return 1
        case .loop: return 2
        case .phaseDistortion: return 3
        case .position: return 4
        }
    }
}

/// Where a slot leaves the plugin: MASTER or one of the individual stereo outs
/// (desktop multi-out, published on every platform). A string in the JSON so an
/// old app meeting a future "out_8" falls back to MASTER instead of pointing at
/// a bus that does not exist; missing key = MASTER (every pre-multi-out preset).
enum SlotOutput: String, Codable, CaseIterable {
    case master
    case out1 = "out_1"
    case out2 = "out_2"
    case out3 = "out_3"
    case out4 = "out_4"
    case out5 = "out_5"
    case out6 = "out_6"
    case out7 = "out_7"

    var engineValue: Int32 {
        switch self {
        case .master: return 0
        case .out1: return 1
        case .out2: return 2
        case .out3: return 3
        case .out4: return 4
        case .out5: return 5
        case .out6: return 6
        case .out7: return 7
        }
    }

    /// OXO DRUMS: `.master` reads TRACK — the pad goes through its track
    /// (the track's output and level, the mixer's track strip).
    var label: String {
        switch self {
        case .master: return "TRACK"
        default: return "OUT \(engineValue)"
        }
    }

    /// The toggle cycles: MASTER -> OUT 1 ... OUT 7 -> MASTER.
    var next: SlotOutput {
        let all = SlotOutput.allCases
        let index = all.firstIndex(of: self) ?? 0
        return all[(index + 1) % all.count]
    }
}

/// Per-slot polyphony. A string in the JSON on purpose: mono variants
/// (retrigger/legato rules) may follow, so "mono" can gain siblings without
/// breaking presets. Missing key = poly (the historic behaviour).
enum SynthVoiceMode: String, Codable, CaseIterable {
    case poly
    case mono

    var engineValue: Int32 {
        switch self {
        case .poly: return 0
        case .mono: return 1
        }
    }

    var label: String { rawValue.uppercased() }
}

/// The envelope the filter ENV amount knob (and VEL > ENV) sweep the LPF
/// with: ENV1 = the amp ADSR, ENV2 (the filter's own ADSR), or ENV2 upside
/// down (the attack closes the cutoff). An Int in the JSON
/// (`filter_env_source`), engine twin kFilterEnvSource* (SamplerTypes.hpp);
/// missing / unknown = ENV1.
enum FilterEnvSource: Int, Codable, CaseIterable {
    case env1 = 0
    case env2 = 1
    case env2Inverted = 2

    var engineValue: Int32 { Int32(rawValue) }

    /// The ENV amount knob's label: "ENV1" / "ENV2" / "-ENV2".
    var label: String {
        switch self {
        case .env1: return "ENV1"
        case .env2: return "ENV2"
        case .env2Inverted: return "-ENV2"
        }
    }

    /// The label tap cycles ENV1 -> ENV2 -> -ENV2 -> ENV1.
    var next: FilterEnvSource {
        FilterEnvSource(rawValue: (rawValue + 1) % Self.allCases.count) ?? .env1
    }
}

enum PresetVoiceMode: String, Codable, CaseIterable {
    case multi  // chromatic: any note on the slot's MIDI channel plays it
    case single // drum-pad: omni channel, per-slot trigger key

    var engineValue: Int32 {
        switch self {
        case .multi: return 0
        case .single: return 1
        }
    }
}

// MARK: - MIDI note names

/// Musical name of a MIDI note number, Yamaha convention (60 = C3).
func midiNoteName(_ note: Int) -> String {
    let names = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
    let index = ((note % 12) + 12) % 12
    let octave = Int(floor(Double(note) / 12)) - 2
    return "\(names[index])\(octave)"
}

// MARK: - Entitlement (free vs Full version, unlocked via IAP — oxo_steps pattern)

enum PresetLoadOutcome: Equatable {
    case success
    case unsupportedVersion(String)
    case corruptData
}

let kFreeTierSlotLimit = 1
let kProUnlockProductID = "com.oxo.music.oxodrums.pro_unlock"
let kEntitlementAppGroupIdentifier = "group.com.oxo.music.oxodrums"

/// Sequencer control-lane targets (kept so the kernel modulation table and
/// UI orange indicators stay wired; Simple has no sequencer to drive them).
enum ControlTarget: String, CaseIterable, Codable {
    case off
    case start
    case end
    case loop
    case loopMode = "loop_mode"
    case hpf
    case lpf
    case attack
    case release
    case pan
    case level
    case fine
    case sampleDelay = "sample_delay" // OXO DRUMS: the sequencer's modulation lanes
    case position                     // OXO DRUMS: the SLICE of the single-cycle grid (1-based, 0 = the trim's)
    case attack2                      // OXO DRUMS: ENV2 attack
    case decay                        // OXO DRUMS: ENV1 decay
    case decay2                       // OXO DRUMS: ENV2 decay
    case release2                     // OXO DRUMS: ENV2 release
    case sendA = "send_a"             // OXO DRUMS: the pad's mixer SEND A / B / C
    case sendB = "send_b"
    case sendC = "send_c"

    /// = the kernel's `kControlTargetCount` (the modulation mirror's width).
    static let slotTargetCount = ControlTarget.allCases.count - 1

    var engineCode: Int {
        switch self {
        case .off: return 0
        case .start: return 1
        case .end: return 2
        case .loop: return 3
        case .hpf: return 4
        case .lpf: return 5
        case .attack: return 6
        case .release: return 7
        case .pan: return 8
        case .level: return 9
        case .loopMode: return 10
        case .fine: return 11
        case .sampleDelay: return 12
        case .position: return 13
        case .attack2: return 14
        case .decay: return 15
        case .decay2: return 16
        case .release2: return 17
        case .sendA: return 18
        case .sendB: return 19
        case .sendC: return 20
        }
    }
}

// IAP LIVE (SANDBOX) TEST SWITCH. DEBUG builds normally shortcut the whole
// entitlement machinery — Pro fallback tier, swallowed StoreKit errors, Force
// Free/Pro hooks — so an Xcode run is usable with no App Store Connect behind
// it. That also makes it impossible to reproduce what App Review sees. Launch
// the app with `-OxoIAPLiveTest` (scheme > Run > Arguments Passed On Launch;
// a bare flag or the `-OxoIAPLiveTest YES` defaults pair both count) and every
// shortcut is off: the production path runs verbatim. A
// dev-signed build talks to the StoreKit SANDBOX, so a Sandbox Apple Account
// (Settings > Developer) is all that is needed; clear its purchase history in
// App Store Connect (Users and Access > Sandbox) to re-test the first buy.
let kOxoIAPLiveTestDefaultsKey = "OxoIAPLiveTest"

#if DEBUG
/// True when this process was launched with the flag. `UserDefaults` only sees
/// it as a `-key value` PAIR, so the bare `-OxoIAPLiveTest` row (the obvious
/// thing to type in the scheme editor) is matched against argv as well.
var oxoIAPLiveTestLaunchArgument: Bool {
    if UserDefaults.standard.bool(forKey: kOxoIAPLiveTestDefaultsKey) { return true }
    return ProcessInfo.processInfo.arguments.contains("-\(kOxoIAPLiveTestDefaultsKey)")
}
#endif

/// Always false in Release: production IS the live path.
var oxoIAPLiveTestEnabled: Bool {
#if DEBUG
    // Launch argument (app process) or the app-group mirror below (AU
    // extension — a separate process, it gets no launch arguments).
    if oxoIAPLiveTestLaunchArgument { return true }
    return OxoStorage.sharedDefaults.bool(forKey: kOxoIAPLiveTestDefaultsKey)
#else
    return false
#endif
}

#if DEBUG
/// Called once at app launch: mirrors the launch argument into the app group so
/// plugin instances drop their DEBUG shortcuts too (free tier really gates
/// slots 2-6 while the test runs). The argument is authoritative — launching
/// without it clears the mirror.
func oxoPersistIAPLiveTestFlag(_ enabled: Bool) {
    OxoStorage.sharedDefaults.set(enabled, forKey: kOxoIAPLiveTestDefaultsKey)
}
#endif

enum EntitlementTier: String, Codable {
    case free
    case pro

    var maxSlotCount: Int {
        switch self {
        case .free:
            return kFreeTierSlotLimit
        case .pro:
            return SamplePreset.slotCount
        }
    }

    var isProUnlocked: Bool {
        self == .pro
    }
}

struct SampleSlot: Codable, Equatable {
    // SAMPLE properties
    // The audio itself travels INSIDE the preset (float WAV at the source's
    // own rate, see SampleWaveCodec). No file references: presets and host sessions
    // are self-contained, and the library folders can be purged freely.
    var sampleData: Data? = nil
    // Cheap change token: regenerated whenever sampleData is replaced, so
    // the AU can skip kernel reloads without comparing blobs.
    var sampleID: String = ""
    // Legacy library-relative path: decoded for old presets/envelopes so
    // their files can be embedded on import; new saves write it empty.
    var samplePath: String = ""
    var sampleLengthSmpl: Int = 0

    // Where the LOAD dialog picked the sample from (folder ID "factory" or
    // a bookmark ID + file name there): reopens the dialog on this spot.
    var sourceFolderID: String = ""
    var sourceFileName: String = ""
    // Cosmetic user-editable label shown in the UI and used as SAVE seed.
    // Independent from sourceFileName (which remains for LOAD dialog reopen).
    var displayFileName: String = ""

    // USABLE portion (waveform dialog trim markers)
    var sampleStartSmpl: Int = 0
    var sampleEndSmpl: Int = 0

    // PLAYABLE portion (UI sliders, permille of the usable portion)
    var sampleStartPm: Int = 0
    var sampleEndPm: Int = 1000
    var sampleLoopPm: Int = 0

    // Fine-tune offsets (samples, applied after the permille translation)
    var sampleStartOffsetSmpl: Int = 0
    var sampleEndOffsetSmpl: Int = 0
    var sampleLoopOffsetSmpl: Int = 0
    var sampleGainDb: Int = 0
    // Wavetable browsing: single-cycle length in frames (0 = OFF), or a
    // NEGATIVE divisor -N = the file split into N equal waves (see
    // `singleCycleSmpl`). Non-zero locks TRIM END = TRIM START + cycle and
    // snaps TRIM START to cycles. Third encoding, "Current (N)": a FREE
    // length lock `-(singleCycleFreeLockBase + N)` — END = START + N, no
    // wave grid, the pair slides freely (see `lockedTrimLengthSmpl`).
    var sampleSingleCycleSmpl: Int = 0

    var loopMode: SlotLoopMode = .off
    var loopCrossfadePerc: Int = 0
    var randomStartPerc: Int = 0

    // SYNTH properties (0..100 knob positions unless noted)
    var mute: Bool = false
    var solo: Bool = false
    var rootKey: Int = 60
    var octave: Int = 0
    var coarse: Int = 0
    var fine: Int = 0
    var lfoRate: Int = 18
    var lfoDepth: Int = 0
    var lfoDelay: Int = 0
    var lfoTarget: LfoTarget = .pitch
    var lfoPhaseMode: LfoPhaseMode = .free
    var filterHpf: Int = 0
    var filterGain: Int = 0
    /// LPF and ENV > LPF are stored x10 (0...filterFineMax, like the play
    /// points' permille): a whole knob unit is ~120 cents of cutoff, audible
    /// as stairs under automation with resonance up. Engine twin
    /// `kFilterFineScale` / `FilterFineToKnob`.
    var filterLpf: Int = SampleSlot.filterFineMax
    var filterVelToEnv: Int = 0
    var filterHpfReso: Int = 0 // no UI yet: reserved resonance, 0 = Butterworth
    var filterLpfReso: Int = 0 // no UI yet: reserved resonance, 0 = Butterworth
    var envAttack: Int = 0
    var envDecay: Int = 50
    var envSustain: Int = 100
    var envRelease: Int = 50
    var filterEnv: Int = 0 // x10 knob units, see filterLpf
    var filterKeyToLpf: Int = 0
    var filterEnvSource: FilterEnvSource = .env1 // ENV amount knob's envelope (label tap: ENV1 / ENV2 / -ENV2)
    // ENV2: the filter's own ADSR (mini knobs over the amp ADSR, same laws).
    var env2Attack: Int = 0
    var env2Decay: Int = 40
    var env2Sustain: Int = 0
    var env2Release: Int = 40
    var filterBypass: Bool = true // FILTER OFF by default: a fresh slot plays transparent
    /// ONE-SHOT (the ENV group title, a tap toggles): ENV1 out of the path and
    /// note-off ignored — the hit plays to its end (a looping pad still stops
    /// on note-off); ENV2 runs A-D-S, its RELEASE never sounds. JSON `one_shot`.
    var oneShot: Bool = false
    var chorusMode: Int = 0 // JUNO-60 chorus on the output: 0 OFF, 1 I, 2 II
    var filterLpfSlopeDb: Int = 24 // LPF slope 24 / 18 / 12 dB/oct (ladder output tap)
    var eq = EqSettings() // 4-band EQ on the output before the sample delay (EqCore.swift, engine Eq.hpp)
    var filterBassComp: Int = 10 // TEMP tuning door: ladder bass make-up 0..100, 100 = kLadderBassCompAmount
    var filterHighQuality: Bool = false // ladder HQ at every RES (OFF = RES > 50 only)
    var analog: Int = 0 // ANALOG 0..100: how much of the VOICE TUNING table the preset hears (VoiceTuning.swift)
    var polyVoiceCount: Int = SampleSlot.polyVoiceCountDefault // POLY voices 4 / 6 / 8 (MONO ignores it)
    var outputSpread: Int = 0 // bipolar -50..50: alternating stereo spread
    var outputPan: Int = 50
    var outputLevel: Int = 100
    /// SAMPLE DELAY: one side of the slot output delayed by this many HOST
    /// samples, > 0 = RIGHT, < 0 = LEFT, 0 = off. Stored as REAL samples
    /// (not a knob position) so the knob's range / law can change later;
    /// the knob reaches `sampleDelayRange`, the engine accepts more.
    var outputSampleDelay: Int = 0
    var velToLevel: Int = 50 // 0 = full level (no dynamics), 100 = full velocity curve
    var synthVoiceMode: SynthVoiceMode = .poly // per-slot polyphony
    var portamentoTime: Int = 0 // 0..100 glide time, 0 = off (MONO + MULTI only)
    var output: SlotOutput = .master // MASTER or an individual stereo out

    // VOICE routing
    var channel: Int = 1 // MULTI mode: chromatic on this channel, 1..16
    var key: Int = 60    // SINGLE mode trigger note, 0..127

    enum CodingKeys: String, CodingKey {
        case sampleData = "sample_data"
        case sampleID = "sample_id"
        case samplePath = "sample_path"
        case sampleLengthSmpl = "sample_length_smpl"
        case sourceFolderID = "source_folder_id"
        case sourceFileName = "source_file_name"
        case displayFileName = "display_file_name"
        case sampleStartSmpl = "sample_start_smpl"
        case sampleEndSmpl = "sample_end_smpl"
        case sampleStartPm = "sample_start_pm"
        case sampleEndPm = "sample_end_pm"
        case sampleLoopPm = "sample_loop_pm"
        case sampleStartOffsetSmpl = "sample_start_offset_smpl"
        case sampleEndOffsetSmpl = "sample_end_offset_smpl"
        case sampleLoopOffsetSmpl = "sample_loop_offset_smpl"
        case sampleGainDb = "sample_gain_db"
        case sampleSingleCycleSmpl = "sample_single_cycle_smpl"
        case loopMode = "loop_mode"
        case loopCrossfadePerc = "loop_crossfade_perc"
        case randomStartPerc = "random_start_perc"
        case mute, solo, channel, key
        case rootKey = "root_key"
        case octave, coarse, fine
        case lfoRate = "lfo_rate"
        case lfoDepth = "lfo_depth"
        case lfoDelay = "lfo_delay"
        case lfoTarget = "lfo_target"
        case lfoPhaseMode = "lfo_phase_mode"
        case filterHpf = "filter_hpf"
        case filterGain = "filter_gain"
        case filterLpf = "filter_lpf_pm"
        case filterVelToEnv = "filter_vel_to_env"
        case filterHpfReso = "filter_hpf_reso"
        case filterLpfReso = "filter_lpf_reso"
        case envAttack = "env1_attack"
        case envDecay = "env1_decay"
        case envSustain = "env1_sustain"
        case envRelease = "env1_release"
        case filterEnv = "filter_env_pm"
        case filterKeyToLpf = "filter_key_to_lpf"
        case filterEnvSource = "filter_env_source"
        case env2Attack = "env2_attack"
        case env2Decay = "env2_decay"
        case env2Sustain = "env2_sustain"
        case env2Release = "env2_release"
        case filterBypass = "filter_bypass"
        case oneShot = "one_shot"
        case chorusMode = "chorus_mode"
        case filterLpfSlopeDb = "filter_lpf_slope_db"
        case eq
        case filterBassComp = "filter_bass_comp"
        case filterHighQuality = "filter_hq"
        case analog
        case polyVoiceCount = "voice_count"
        case outputSpread = "output_spread"
        case outputPan = "output_pan"
        case outputLevel = "output_level"
        case outputSampleDelay = "output_sample_delay"
        case velToLevel = "vel_to_level"
        case synthVoiceMode = "voice_mode"
        case portamentoTime = "portamento_time"
        case output
    }

    /// Individual stereo outs the plugin publishes next to MASTER.
    static let individualOutputCount = SlotOutput.allCases.count - 1
    /// `sampleSingleCycleSmpl` picker values, in field order: OFF, fixed
    /// lengths, then divisors (-N = file / N). The picker's "Current (N)"
    /// row stores a free length lock instead (`freeLockOption`).
    static let singleCycleOptions = [0, 256, 512, 1024, 2048, 4096, -64, -32, -16, -8, -4, -2]
    /// Free length lock encoding: option = -(base + N). Mirrors
    /// EngineCore/MidiMap.hpp kSingleCycleFreeLockBase.
    static let singleCycleFreeLockBase = 1 << 24

    static func freeLockOption(length: Int) -> Int { -(singleCycleFreeLockBase + length) }

    /// N of a free lock option, 0 for every other encoding.
    static func freeLockLength(_ option: Int) -> Int {
        option < -singleCycleFreeLockBase ? -option - singleCycleFreeLockBase : 0
    }

    static func isValidSingleCycleOption(_ option: Int) -> Bool {
        singleCycleOptions.contains(option) || freeLockLength(option) > 0
    }
    /// Sentinel `filterLpfSlopeDb` value for the BP filter mode (engine `kLpfSlopeBp`).
    static let lpfSlopeBp = -1
    /// Legal `filterLpfSlopeDb` values, in chip order (tap cycles through them).
    static let lpfSlopeOptions = [24, 18, 12, lpfSlopeBp]
    static func lpfSlopeChipLabel(_ slope: Int) -> String {
        slope == lpfSlopeBp ? "BP" : "\(slope) dB"
    }
    static func lpfSlopeReadout(_ slope: Int) -> String {
        slope == lpfSlopeBp ? "BP" : "\(slope) dB/oct"
    }
    /// Legal `polyVoiceCount` values, in chip order (tap cycles through them);
    /// mirrors the engine's ClampPolyVoiceCount / kPolyVoiceCountDefault.
    static let polyVoiceCountOptions = [4, 6, 8]
    static let polyVoiceCountDefault = 6
    /// SAMPLE DELAY reach in host samples, both the knob's and the engine
    /// line's (kSampleDelayMaxSamples; decode clamps to it). 6000 = 125 ms
    /// at 48k, echo territory.
    static let sampleDelayEngineMax = 6000
    /// LPF / ENV > LPF fine resolution (engine kFilterFineScale / kFilterFineMax).
    static let filterFineScale = 10
    static let filterFineMax = 100 * filterFineScale
    /// Legacy 0..100 keys of the LPF / ENV fields, read (x10) when the
    /// `_pm` key is absent — presets written before the fine resolution.
    private enum LegacyCodingKeys: String, CodingKey {
        case filterLpf = "filter_lpf"
        case filterEnv = "filter_env"
    }
    /// The mini knob does not drive the samples 1:1: it drives a POSITION in
    /// this range through a CUBIC law, `samples = max * (pos / 1000)^3`. The
    /// Haas zone (1..50 samples) then spans the first quarter of the travel
    /// and the echo end the last, on a 14 pt knob with 240 pt of travel:
    /// 5 -> 10 samples is ~24 positions (3 pt, 24 pt with Shift), a dead
    /// zone of ~44 positions (5 pt) sits around 0 like a detent.
    static let sampleDelayKnobRange = -1000...1000

    static func sampleDelaySamples(knobPosition: Int) -> Int {
        let unit = Double(knobPosition) / Double(sampleDelayKnobRange.upperBound)
        return Int((Double(sampleDelayEngineMax) * unit * unit * unit).rounded())
    }

    static func sampleDelayKnobPosition(samples: Int) -> Int {
        let unit = Double(samples) / Double(sampleDelayEngineMax)
        return Int((Double(sampleDelayKnobRange.upperBound) * cbrt(unit)).rounded())
            .clamped(to: sampleDelayKnobRange)
    }

    /// "32 R" / "12 L" / "OFF": which side is late, by how many samples.
    static func sampleDelayLabel(_ samples: Int) -> String {
        if samples == 0 { return "OFF" }
        return "\(abs(samples)) \(samples > 0 ? "R" : "L")"
    }

    /// Chip text for an option: "OFF", "2048", "/16"; a free lock reads
    /// "Length" (the lock icon + the word says what is locked, the frame
    /// count is under the waveform anyway).
    static func singleCycleLabel(_ option: Int) -> String {
        if option == 0 { return "OFF" }
        if freeLockLength(option) > 0 { return "Length" }
        return option > 0 ? "\(option)" : "/\(-option)"
    }

    /// Effective cycle length in frames for THIS file (0 = OFF / too short /
    /// free lock). Mirrors EngineCore/MidiMap.hpp SingleCycleFrames.
    static func singleCycleFrames(_ option: Int, sampleLengthSmpl: Int) -> Int {
        if option > 0 { return option }
        if freeLockLength(option) > 0 { return 0 }
        if option < 0, sampleLengthSmpl > 0 { return sampleLengthSmpl / -option }
        return 0
    }
    var singleCycleSmpl: Int { Self.singleCycleFrames(sampleSingleCycleSmpl, sampleLengthSmpl: sampleLengthSmpl) }

    /// Free length lock in frames for THIS file (0 = none / file too short).
    /// Mirrors MidiMap.hpp LockedTrimLength.
    var lockedTrimLengthSmpl: Int {
        let lock = Self.freeLockLength(sampleSingleCycleSmpl)
        return lock > 0 && lock <= sampleLengthSmpl ? lock : 0
    }

    /// Free lock: slides the pair so START = `start` (clamped to the file),
    /// END = START + lock. false = no lock or already there.
    @discardableResult
    mutating func setLockedTrimStart(_ start: Int) -> Bool {
        let lock = lockedTrimLengthSmpl
        guard lock > 0 else { return false }
        let next = start.clamped(to: 0...(sampleLengthSmpl - lock))
        guard next != sampleStartSmpl || next + lock != sampleEndSmpl else { return false }
        sampleStartSmpl = next
        sampleEndSmpl = next + lock
        return true
    }

    init() {}

    // Tolerant decode: missing keys keep their defaults (forward-compatible
    // presets, same policy as oxo_steps).
    init(from decoder: Decoder) throws {
        let container = try decoder.container(keyedBy: CodingKeys.self)
        func read<T: Decodable>(_ key: CodingKeys, _ value: inout T) {
            if let decoded = try? container.decodeIfPresent(T.self, forKey: key), let decoded = decoded as T? {
                value = decoded
            }
        }
        // x10 fields: the `_pm` key wins, else the legacy 0..100 key scaled up.
        let legacy = try? decoder.container(keyedBy: LegacyCodingKeys.self)
        func readFine(_ key: CodingKeys, _ legacyKey: LegacyCodingKeys, _ value: inout Int) {
            if let fine = try? container.decodeIfPresent(Int.self, forKey: key) {
                value = fine
            } else if let coarse = try? legacy?.decodeIfPresent(Int.self, forKey: legacyKey) {
                value = coarse * SampleSlot.filterFineScale
            }
        }
        read(.sampleData, &sampleData)
        read(.sampleID, &sampleID)
        read(.samplePath, &samplePath)
        read(.sampleLengthSmpl, &sampleLengthSmpl)
        read(.sourceFolderID, &sourceFolderID)
        read(.sourceFileName, &sourceFileName)
        read(.displayFileName, &displayFileName)
        read(.sampleStartSmpl, &sampleStartSmpl)
        read(.sampleEndSmpl, &sampleEndSmpl)
        read(.sampleStartPm, &sampleStartPm)
        read(.sampleEndPm, &sampleEndPm)
        read(.sampleLoopPm, &sampleLoopPm)
        read(.sampleStartOffsetSmpl, &sampleStartOffsetSmpl)
        read(.sampleEndOffsetSmpl, &sampleEndOffsetSmpl)
        read(.sampleLoopOffsetSmpl, &sampleLoopOffsetSmpl)
        read(.sampleGainDb, &sampleGainDb)
        read(.sampleSingleCycleSmpl, &sampleSingleCycleSmpl)
        read(.loopMode, &loopMode)
        read(.loopCrossfadePerc, &loopCrossfadePerc)
        read(.randomStartPerc, &randomStartPerc)
        read(.mute, &mute)
        read(.solo, &solo)
        read(.rootKey, &rootKey)
        read(.octave, &octave)
        read(.coarse, &coarse)
        read(.fine, &fine)
        read(.lfoRate, &lfoRate)
        read(.lfoDepth, &lfoDepth)
        read(.lfoDelay, &lfoDelay)
        read(.lfoTarget, &lfoTarget)
        read(.lfoPhaseMode, &lfoPhaseMode)
        read(.filterHpf, &filterHpf)
        read(.filterGain, &filterGain)
        readFine(.filterLpf, .filterLpf, &filterLpf)
        read(.filterVelToEnv, &filterVelToEnv)
        read(.filterHpfReso, &filterHpfReso)
        read(.filterLpfReso, &filterLpfReso)
        read(.envAttack, &envAttack)
        read(.envDecay, &envDecay)
        read(.envSustain, &envSustain)
        read(.envRelease, &envRelease)
        readFine(.filterEnv, .filterEnv, &filterEnv)
        read(.filterKeyToLpf, &filterKeyToLpf)
        read(.filterEnvSource, &filterEnvSource)
        read(.env2Attack, &env2Attack)
        read(.env2Decay, &env2Decay)
        read(.env2Sustain, &env2Sustain)
        read(.env2Release, &env2Release)
        read(.filterBypass, &filterBypass)
        read(.oneShot, &oneShot)
        read(.chorusMode, &chorusMode)
        read(.filterLpfSlopeDb, &filterLpfSlopeDb)
        read(.eq, &eq)
        read(.filterBassComp, &filterBassComp)
        read(.filterHighQuality, &filterHighQuality)
        read(.analog, &analog)
        read(.polyVoiceCount, &polyVoiceCount)
        read(.outputSpread, &outputSpread)
        read(.outputPan, &outputPan)
        read(.outputLevel, &outputLevel)
        read(.outputSampleDelay, &outputSampleDelay)
        read(.velToLevel, &velToLevel)
        read(.synthVoiceMode, &synthVoiceMode)
        read(.portamentoTime, &portamentoTime)
        read(.output, &output)
        read(.channel, &channel)
        read(.key, &key)

        coarse = min(max(coarse, -12), 12)
        chorusMode = min(max(chorusMode, 0), 2)
        if !SampleSlot.lpfSlopeOptions.contains(filterLpfSlopeDb) { filterLpfSlopeDb = 24 }
        if !SampleSlot.polyVoiceCountOptions.contains(polyVoiceCount) { polyVoiceCount = SampleSlot.polyVoiceCountDefault }
        outputSampleDelay = outputSampleDelay.clamped(to: -SampleSlot.sampleDelayEngineMax...SampleSlot.sampleDelayEngineMax)
        sampleGainDb = min(max(sampleGainDb, -12), 12)
        analog = analog.clamped(to: 0...100)
        if !SampleSlot.isValidSingleCycleOption(sampleSingleCycleSmpl) {
            sampleSingleCycleSmpl = 0
        }
        if sampleID.isEmpty, !(sampleData?.isEmpty ?? true) {
            sampleID = UUID().uuidString
        }
    }

    var isEmpty: Bool { sampleData?.isEmpty ?? true }

    // MARK: Single-cycle wavetable browsing (mirrors EngineCore/MidiMap.hpp:
    // WaveCountForSlot / WaveIndexForPermille / SetSlotTrimToWave). The trim
    // IS the truth; POSITION is derived from it.

    /// Whole cycles in the file (a partial tail is not a wave); 0 = OFF/empty.
    var waveCount: Int {
        let cycle = singleCycleSmpl
        guard cycle > 0, sampleLengthSmpl > 0 else { return 0 }
        return sampleLengthSmpl / cycle
    }

    /// Wave the trim sits on (0-based), from TRIM START.
    var waveIndex: Int {
        guard waveCount > 0 else { return 0 }
        return (sampleStartSmpl / singleCycleSmpl).clamped(to: 0...(waveCount - 1))
    }

    /// POSITION as the MIDI element sees it: permille of the wave range.
    var wavePositionPermille: Int {
        let count = waveCount
        guard count > 1 else { return 0 }
        return (waveIndex * 1000 + (count - 1) / 2) / (count - 1)
    }

    /// "12/57" for the last-changed strip.
    var wavePositionLabel: String { "\(waveIndex + 1)/\(max(waveCount, 1))" }

    static func waveIndex(forPermille permille: Int, waveCount: Int) -> Int {
        guard waveCount > 1 else { return 0 }
        return (permille.clamped(to: 0...1000) * (waveCount - 1) + 500) / 1000
    }

    /// Places the trim on `index` (clamped). false = OFF or already there.
    @discardableResult
    mutating func setTrimToWave(_ index: Int) -> Bool {
        let count = waveCount
        guard count > 0 else { return false }
        let cycle = singleCycleSmpl
        let start = index.clamped(to: 0...(count - 1)) * cycle
        let end = start + cycle
        guard start != sampleStartSmpl || end != sampleEndSmpl else { return false }
        sampleStartSmpl = start
        sampleEndSmpl = end
        return true
    }

    // MARK: TRIM START / TRIM END as MIDI elements (mirrors MidiMap.hpp:
    // PermilleOfFrames / FramesForPermille / SetSlotTrimStartPermille /
    // SetSlotTrimEndPermille). Permille of the whole FILE; the moved marker
    // pushes the other to keep one frame, and while single cycle is ON the
    // markers land on whole waves — the same rules as the store's setters.

    static func permille(ofFrames frames: Int, length: Int) -> Int {
        guard length > 0 else { return 0 }
        return (frames.clamped(to: 0...length) * 1000 + length / 2) / length
    }

    static func frames(forPermille permille: Int, length: Int) -> Int {
        guard length > 0 else { return 0 }
        return (permille.clamped(to: 0...1000) * length + 500) / 1000
    }

    var trimStartPermille: Int { Self.permille(ofFrames: sampleStartSmpl, length: sampleLengthSmpl) }
    var trimEndPermille: Int { Self.permille(ofFrames: sampleEndSmpl, length: sampleLengthSmpl) }

    @discardableResult
    mutating func setTrimStartPermille(_ permille: Int) -> Bool {
        let length = sampleLengthSmpl
        guard length > 0 else { return false }
        let frame = Self.frames(forPermille: permille, length: length)
        let cycle = singleCycleSmpl
        if cycle > 0 { return setTrimToWave((frame + cycle / 2) / cycle) }
        if lockedTrimLengthSmpl > 0 { return setLockedTrimStart(frame) }
        let start = frame.clamped(to: 0...(length - 1))
        guard start != sampleStartSmpl else { return false }
        sampleStartSmpl = start
        if sampleEndSmpl <= start { sampleEndSmpl = start + 1 }
        return true
    }

    @discardableResult
    mutating func setTrimEndPermille(_ permille: Int) -> Bool {
        let length = sampleLengthSmpl
        guard length > 0 else { return false }
        let frame = Self.frames(forPermille: permille, length: length)
        let cycle = singleCycleSmpl
        if cycle > 0 { return setTrimToWave((frame - cycle + cycle / 2) / cycle) }
        let lock = lockedTrimLengthSmpl
        if lock > 0 { return setLockedTrimStart(frame - lock) }
        let end = frame.clamped(to: 1...length)
        guard end != sampleEndSmpl else { return false }
        sampleEndSmpl = end
        if sampleStartSmpl >= end { sampleStartSmpl = end - 1 }
        return true
    }

    /// New audio in the slot (Load or a finished recording). Everything
    /// relative carries over: START / END / LOOP (permille of the trim), the
    /// single-cycle length (a divisor is relative by nature, a fixed length is
    /// the wavetable format the folder is in) and the POSITION as a permille
    /// of the wave range. What was tied to the OLD audio resets: sample-count
    /// fine offsets and GAIN. A cycle (or free length lock) the new file
    /// cannot hold falls back to OFF (whole file = trim); a lock that fits
    /// keeps its length from the file start.
    mutating func replaceAudio(
        _ data: Data?,
        sampleID: String,
        frameCount: Int,
        sourceFolderID: String,
        sourceFileName: String,
        displayFileName: String,
        samplePath: String = ""   // OXO DRUMS: the file behind the audio (absolute), see the engine's sample refs
    ) {
        let positionPermille = wavePositionPermille
        sampleData = data
        self.sampleID = sampleID
        self.samplePath = samplePath
        sampleLengthSmpl = max(0, frameCount)
        self.sourceFolderID = sourceFolderID
        self.sourceFileName = sourceFileName
        self.displayFileName = displayFileName
        sampleStartSmpl = 0
        sampleEndSmpl = sampleLengthSmpl
        sampleStartOffsetSmpl = 0
        sampleEndOffsetSmpl = 0
        sampleLoopOffsetSmpl = 0
        sampleGainDb = 0
        let count = waveCount
        if count > 0 {
            setTrimToWave(Self.waveIndex(forPermille: positionPermille, waveCount: count))
        } else if lockedTrimLengthSmpl > 0 {
            setLockedTrimStart(0)
        } else {
            sampleSingleCycleSmpl = 0
        }
    }
}

/// The document TAG every Oxo file carries: `format` (which kind) + `version`
/// (integer schema gate). The Oxo Simple preset (`.oxs`) and the Oxo Drums pad
/// (`.oxdpad`) share ONE shape — `{format, version, name, slot}` (+ Simple's
/// session keys) — and differ only in the audio: the preset EMBEDS
/// `sample_data`, the pad REFERENCES `sample_path` (resolved into bytes by
/// Oxo Drums' DocumentHost before the panel sees it). Both tags load here.
/// RULE: any schema change MUST bump `version` — same-version additions get
/// silently stripped when an old app re-saves the file. Mirrors
/// EngineCore/SamplePresetCodec.hpp (`kSimplePresetFormat`...).
enum SampleDocumentTag {
    static let simplePresetFormat = "oxo_simple_preset"
    static let drumsPadFormat = "oxo_drums_pad"
    static let version = 1
    static let acceptedFormats: Set<String> = [simplePresetFormat, drumsPadFormat]

    /// The `format` of any JSON document, nil when absent.
    static func format(of data: Data) -> String? {
        (try? JSONDecoder().decode(Probe.self, from: data))?.format
    }

    struct Probe: Decodable {
        var format: String?
        var version: Int?
    }

    /// File extensions and their UTIs (declared in the app / appex / VST3
    /// Info.plists: `.oxs` exported, `.oxdpad` imported from Oxo Drums).
    static let presetExtension = "oxs"
    static let drumsPadExtension = "oxdpad"
    static let presetTypeIdentifier = "com.oxo.music.oxs"
    static let drumsPadTypeIdentifier = "com.oxo.music.oxdpad"
    static var presetType: UTType { UTType(presetTypeIdentifier) ?? UTType(filenameExtension: presetExtension) ?? .json }
    static var drumsPadType: UTType { UTType(drumsPadTypeIdentifier) ?? UTType(filenameExtension: drumsPadExtension) ?? .json }
    /// What the OS pickers offer: both documents.
    static var openableTypes: [UTType] { [presetType, drumsPadType] }
}

enum SamplePresetParserError: Error {
    case unsupportedVersion(String)
    /// Not a Simple preset / Drums pad: another Oxo document or random JSON.
    case wrongKind
}

struct SamplePreset: Codable, Equatable {
    /// The engine's `kSlotCount`: the document holds ONE slot (`slot`), the
    /// kernel API still indexes it (slot 0).
    static let slotCount = 1
    static let voicesPerSlot = 8 // engine kVoicesPerSlot
    static let masterOutputDbRange = -48...12
    /// KEEP IN SYNC with `kDefaultMasterOutputDb` (DrumsCore/MasterOutput.hpp):
    /// a fresh preset's master and the knob's centre / double-click.
    static let defaultMasterOutputDb = -6
    static let defaultPresetName = "New Preset"
    /// Longest audio a slot holds: the recorder stops there, load/import clips
    /// there, and the user-facing messages quote it.
    /// KEEP IN SYNC with `kCaptureMaxSeconds` in the DSP kernel.
    static let maxSampleSeconds = 30

    /// The slot's defaults (channel 1, key 60): the single source for new
    /// presets and the double-tap reset.
    static let defaultChannel = 1
    static let defaultKey = 60

    var mode: PresetVoiceMode = .multi
    var masterOutputDb: Int = SamplePreset.defaultMasterOutputDb
    var presetName: String = SamplePreset.defaultPresetName
    var slot: SampleSlot

    // SESSION state, not document state: written on every encode so host
    // sessions (AU fullState / VST3 blob) restore the REC section exactly,
    // but IGNORED by the library/factory/import preset-load path, which keeps
    // the live values (a preset must never flip live input or move MONITOR).
    // Defaults reproduce the pre-1.3 fixed startup state: OFF / 0 / 0.
    var recInputMode: Int = 0      // 0 = off, 1 = input, 2 = resample, 3 = input sync (host grid), 4 = resample sync, 5 = browser tab (INPUT CHROME)
    var recInputGain: Int = 0      // 0...100 knob position
    var recMonitorLevel: Int = 0   // 0...100 knob position

    /// SESSION state like the REC values above: the UI theme on screen, as the
    /// library id (the theme file's stem, `0.Light` / `Nice one`,
    /// `OxoThemeLibrary`). Only the ID travels, never the theme itself (it can
    /// carry an image). Written into the HOST blob only — preset FILES never
    /// carry it, so browsing presets keeps the look — and applied on host
    /// restore alone. nil = custom theme / no information: leave the theme.
    var themeId: String?

    enum CodingKeys: String, CodingKey {
        case format
        case version
        case masterOutputDb = "master_output_db"
        case presetName = "name"
        case slot
        case savedBy = "saved_by"
        case recInputMode = "rec_input_mode"
        case recInputGain = "rec_input_level"
        case recMonitorLevel = "rec_monitor_level"
        case themeId = "theme_id"
    }

    init() {
        slot = SampleSlot()
        slot.channel = Self.defaultChannel
        slot.key = Self.defaultKey
    }

    init(from decoder: Decoder) throws {
        self.init()
        let container = try decoder.container(keyedBy: CodingKeys.self)
        if let decodedDb = (try? container.decodeIfPresent(Int.self, forKey: .masterOutputDb)) ?? nil {
            masterOutputDb = min(max(decodedDb, Self.masterOutputDbRange.lowerBound), Self.masterOutputDbRange.upperBound)
        }
        if let decodedName = (try? container.decodeIfPresent(String.self, forKey: .presetName)) ?? nil {
            let trimmedName = decodedName.trimmingCharacters(in: .whitespacesAndNewlines)
            if !trimmedName.isEmpty {
                presetName = trimmedName
            }
        }
        if let decodedInputMode = (try? container.decodeIfPresent(Int.self, forKey: .recInputMode)) ?? nil {
            recInputMode = decodedInputMode.clamped(to: 0...5)
        }
        if let decodedInputGain = (try? container.decodeIfPresent(Int.self, forKey: .recInputGain)) ?? nil {
            recInputGain = decodedInputGain.clamped(to: 0...100)
        }
        if let decodedMonitorLevel = (try? container.decodeIfPresent(Int.self, forKey: .recMonitorLevel)) ?? nil {
            recMonitorLevel = decodedMonitorLevel.clamped(to: 0...100)
        }
        themeId = (try? container.decodeIfPresent(String.self, forKey: .themeId)) ?? nil
        if let decodedSlot = (try? container.decodeIfPresent(SampleSlot.self, forKey: .slot)) ?? nil {
            slot = decodedSlot
        }
    }

    /// WRITE-ONLY build stamp: `saved_by` is re-stamped with the RUNNING build
    /// on every encode and never decoded back into the model. It answers "which
    /// binary wrote these bytes" when a user sends a preset for debugging — and
    /// since this JSON is also the host fullState, sessions carry it too.
    /// Deliberately not a stored property: SamplePreset is Equatable, and a
    /// version field would join the synthesized == and make untouched presets
    /// compare as changed across builds.
    func encode(to encoder: Encoder) throws {
        var container = encoder.container(keyedBy: CodingKeys.self)
        try container.encode(SampleDocumentTag.simplePresetFormat, forKey: .format)
        // Like `saved_by`, the tag is write-only on the model (Equatable rule
        // above): the gate lives in `decode(from:)`.
        try container.encode(SampleDocumentTag.version, forKey: .version)
        try container.encode(presetName, forKey: .presetName)
        try container.encode(masterOutputDb, forKey: .masterOutputDb)
        try container.encode(slot, forKey: .slot)
        try container.encode(recInputMode, forKey: .recInputMode)
        try container.encode(recInputGain, forKey: .recInputGain)
        try container.encode(recMonitorLevel, forKey: .recMonitorLevel)
        try container.encodeIfPresent(themeId, forKey: .themeId)
        try container.encode(OxoAppVersion.label, forKey: .savedBy)
    }

    // MARK: - JSON

    /// The tag gate: not one of our two formats = `wrongKind`, a `version`
    /// above ours = `unsupportedVersion` (a NEWER app wrote it — the keyed
    /// decode would silently drop whatever that version added). A missing
    /// `version` reads as 1.
    static func checkTag(of data: Data) throws {
        let probe = try JSONDecoder().decode(SampleDocumentTag.Probe.self, from: data)
        guard let format = probe.format, SampleDocumentTag.acceptedFormats.contains(format) else {
            throw SamplePresetParserError.wrongKind
        }
        if let version = probe.version, version > SampleDocumentTag.version {
            throw SamplePresetParserError.unsupportedVersion(String(version))
        }
    }

    static func decode(from data: Data) throws -> SamplePreset {
        try checkTag(of: data)
        var preset = try JSONDecoder().decode(SamplePreset.self, from: data)
        preset.mode = .multi
        return preset
    }

    func encodedJSON() throws -> Data {
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.prettyPrinted, .sortedKeys]
        return try encoder.encode(self)
    }
}
