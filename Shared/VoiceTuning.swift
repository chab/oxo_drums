import Foundation

/// VOICE TUNING: per-voice "analog" trims, like a poly's voice-card
/// calibration. One row per engine voice (`kVoicesPerSlot` = 8), each with a
/// bipolar knob (-50...50, 0 = the preset's setting) for the LPF cutoff, the
/// pitch (DETUNE) and the ENV1 / ENV2 time scale (+ = faster). Laws and
/// reach live in `EngineCore/VoiceTuning.hpp`.
///
/// The TABLE is plugin-global: the factory one below (mirrors the C++
/// `kFactoryVoiceTuning`, keep both in sync) unless the user edited it in the
/// Voice tuning dialog (app-group defaults, all instances). HOW MUCH of it a
/// preset hears is the slot's ANALOG knob (`SampleSlot.analog`, preset
/// state, default 0 = inert).
struct VoiceTuningVoice: Codable, Equatable {
    var lpf = 0
    var detune = 0
    var env1 = 0
    var env2 = 0

    enum CodingKeys: String, CodingKey {
        case lpf, detune, env1, env2
    }

    var isNeutral: Bool { lpf == 0 && detune == 0 && env1 == 0 && env2 == 0 }
}

struct VoiceTuningSettings: Codable, Equatable {
    static let voiceCount = 8
    static let knobRange = -50...50
    /// Buffer layout of `EngineCore/VoiceTuning.hpp`: 4 ints per voice.
    static let engineBufferCount = voiceCount * 4

    /// The factory table (2026-09, picked by ear from a randomized spread).
    static let factory = VoiceTuningSettings(voices: [
        VoiceTuningVoice(lpf: 34, detune: -39, env1: 31, env2: 1),
        VoiceTuningVoice(lpf: 6, detune: 14, env1: -16, env2: 25),
        VoiceTuningVoice(lpf: -9, detune: -25, env1: -17, env2: 3),
        VoiceTuningVoice(lpf: 8, detune: 20, env1: 39, env2: -22),
        VoiceTuningVoice(lpf: 25, detune: 37, env1: 50, env2: -12),
        VoiceTuningVoice(lpf: -10, detune: 6, env1: -23, env2: 6),
        VoiceTuningVoice(lpf: -26, detune: 9, env1: 28, env2: -25),
        VoiceTuningVoice(lpf: 12, detune: 6, env1: 1, env2: 20),
    ])

    var voices = [VoiceTuningVoice](repeating: VoiceTuningVoice(), count: voiceCount)

    enum CodingKeys: String, CodingKey {
        case voices
    }

    /// Every knob at 0: the engine's bit-transparent path whatever ANALOG says.
    var isNeutral: Bool { voices.allSatisfy(\.isNeutral) }

    var engineBuffer: [Int32] {
        var values = [Int32]()
        for index in 0..<Self.voiceCount {
            let voice = index < voices.count ? voices[index] : VoiceTuningVoice()
            for knob in [voice.lpf, voice.detune, voice.env1, voice.env2] {
                values.append(Int32(knob.clamped(to: Self.knobRange)))
            }
        }
        return values
    }

    /// A plausible "aged poly" spread: every knob a random value within
    /// +-`spread`, the table's mean removed per column so the preset's own
    /// setting stays the centre of gravity.
    static func randomized(spread: Int = 12) -> VoiceTuningSettings {
        var settings = VoiceTuningSettings()
        var columns = (0..<4).map { _ in (0..<voiceCount).map { _ in Int.random(in: -spread...spread) } }
        for c in 0..<4 {
            let mean = Int((Double(columns[c].reduce(0, +)) / Double(voiceCount)).rounded())
            columns[c] = columns[c].map { ($0 - mean).clamped(to: knobRange) }
        }
        for v in 0..<voiceCount {
            settings.voices[v] = VoiceTuningVoice(lpf: columns[0][v], detune: columns[1][v],
                                                 env1: columns[2][v], env2: columns[3][v])
        }
        return settings
    }

    // MARK: - Persistence (app-group defaults, JSON; absent = factory)

    private static let defaultsKey = "voice_tuning_json_v2"

    static func load() -> VoiceTuningSettings {
        guard let json = OxoStorage.sharedDefaults.string(forKey: defaultsKey),
              let data = json.data(using: .utf8),
              var settings = try? JSONDecoder().decode(VoiceTuningSettings.self, from: data) else {
            return .factory
        }
        settings.voices = (0..<voiceCount).map { index in
            guard index < settings.voices.count else { return VoiceTuningVoice() }
            var voice = settings.voices[index]
            voice.lpf = voice.lpf.clamped(to: knobRange)
            voice.detune = voice.detune.clamped(to: knobRange)
            voice.env1 = voice.env1.clamped(to: knobRange)
            voice.env2 = voice.env2.clamped(to: knobRange)
            return voice
        }
        return settings
    }

    func save() {
        guard let data = try? JSONEncoder().encode(self),
              let json = String(data: data, encoding: .utf8) else { return }
        OxoStorage.sharedDefaults.set(json, forKey: Self.defaultsKey)
    }
}
