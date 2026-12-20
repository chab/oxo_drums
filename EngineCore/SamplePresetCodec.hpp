#pragma once

// Portable C++ decode of the Oxo Simple document: Sample's combined-document
// wrapper ({"oxo_simple":..., "oxo_steps":..., "use_sequencer":...}) and the
// SamplePreset JSON inside it. Byte-for-byte mirror of the read paths in
// Shared/DrumsPreset.swift and Shared/OxoSimpleModel.swift/
// Shared/EngineConfigBuffer.swift — keep in sync.
//
// This is the piece Windows needs to headlessly restore a preset without
// Swift/Foundation: setState -> DecodeSamplePreset -> EncodeConfigBuffer ->
// EngineCore/ConfigBuffer.hpp's (already-portable) DecodeConfigBuffer, plus
// SampleWaveCodec for each slot's embedded sample. See the "Windows VST3
// port" section of AGENTS.md.
//
// Write paths (encode/combine) are NOT ported: on Windows, getState just
// re-saves whatever blob setState last loaded verbatim (no editor exists to
// produce new bytes), so only decode is needed for this phase.

#include <array>
#include <cstdint>
#include <istream>
#include <optional>
#include <streambuf>
#include <string>
#include <vector>

#include "ConfigBuffer.hpp"
#include "SamplerTypes.hpp"
#include <nlohmann/json.hpp>

namespace oxo {
namespace sampler {

// ---- CombinedDocument (wrapper) -----------------------------------------------

enum class CombinedDocumentKind {
    kCombined,
    kBareSample,
    kUnknown,
};

namespace detail {

inline std::optional<nlohmann::json> ParseJsonObject(const std::uint8_t *data, std::size_t length) {
    if (data == nullptr || length == 0) return std::nullopt;
    nlohmann::json parsed = nlohmann::json::parse(data, data + length, nullptr, /*allow_exceptions*/ false);
    if (parsed.is_discarded() || !parsed.is_object()) return std::nullopt;
    return parsed;
}

// Base64 (standard alphabet, '=' padding) decode. The only field carried as
// Data in the JSON is sample_data, which Foundation's JSONDecoder always
// base64-encodes for a `Data` field.
inline const std::array<std::int8_t, 256> &Base64DecodeTable() {
    static const std::array<std::int8_t, 256> table = [] {
        std::array<std::int8_t, 256> built{};
        for (auto &entry : built) entry = -1;
        const char *alphabet =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; i < 64; ++i) built[(unsigned char)alphabet[i]] = (std::int8_t)i;
        return built;
    }();
    return table;
}

inline std::optional<std::vector<std::uint8_t>> Base64Decode(const std::string &input) {
    const auto &kTable = Base64DecodeTable();

    std::vector<std::uint8_t> out;
    out.reserve(input.size() / 4 * 3);
    int bitBuffer = 0;
    int bitCount = 0;
    for (char rawChar : input) {
        if (rawChar == '=' || rawChar == '\n' || rawChar == '\r' || rawChar == ' ') continue;
        const std::int8_t value = kTable[(unsigned char)rawChar];
        if (value < 0) return std::nullopt;
        bitBuffer = (bitBuffer << 6) | value;
        bitCount += 6;
        if (bitCount >= 8) {
            bitCount -= 8;
            out.push_back((std::uint8_t)((bitBuffer >> bitCount) & 0xFF));
        }
    }
    return out;
}

inline std::string Base64Encode(const std::vector<std::uint8_t> &input) {
    static const char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((input.size() + 2) / 3) * 4);
    std::size_t i = 0;
    std::size_t len = input.size();
    while (len >= 3) {
        std::uint32_t triple = (input[i] << 16) | (input[i + 1] << 8) | input[i + 2];
        out.push_back(alphabet[(triple >> 18) & 0x3F]);
        out.push_back(alphabet[(triple >> 12) & 0x3F]);
        out.push_back(alphabet[(triple >> 6) & 0x3F]);
        out.push_back(alphabet[triple & 0x3F]);
        i += 3;
        len -= 3;
    }
    if (len == 1) {
        std::uint32_t triple = input[i] << 16;
        out.push_back(alphabet[(triple >> 18) & 0x3F]);
        out.push_back(alphabet[(triple >> 12) & 0x3F]);
        out.push_back('=');
        out.push_back('=');
    } else if (len == 2) {
        std::uint32_t triple = (input[i] << 16) | (input[i + 1] << 8);
        out.push_back(alphabet[(triple >> 18) & 0x3F]);
        out.push_back(alphabet[(triple >> 12) & 0x3F]);
        out.push_back(alphabet[(triple >> 6) & 0x3F]);
        out.push_back('=');
    }
    return out;
}

template <typename T>
inline T ClampedValue(T value, T lo, T hi) {
    return value < lo ? lo : (value > hi ? hi : value);
}

} // namespace detail

inline CombinedDocumentKind CombinedDocumentKindOf(const std::uint8_t *data, std::size_t length) {
    auto object = detail::ParseJsonObject(data, length);
    if (!object) return CombinedDocumentKind::kUnknown;
    if (object->contains("oxo_simple") || object->contains("oxo_steps")) {
        return CombinedDocumentKind::kCombined;
    }
    if (object->contains("format") && (*object)["format"].is_string()) {
        const std::string format = (*object)["format"].get<std::string>();
        if (format == "oxo_simple_preset" || format == "oxo_drums_pad") {
            return CombinedDocumentKind::kBareSample;
        }
    }
    return CombinedDocumentKind::kUnknown;
}

// The sampler half's raw JSON bytes, or nullopt when the data carries no kit
// (a combined wrapper saved without one, or unrecognized data).
inline std::optional<std::vector<std::uint8_t>> CombinedDocumentSampleHalf(const std::uint8_t *data,
                                                                         std::size_t length) {
    const CombinedDocumentKind kind = CombinedDocumentKindOf(data, length);
    if (kind == CombinedDocumentKind::kUnknown) return std::nullopt;
    if (kind == CombinedDocumentKind::kBareSample) {
        return std::vector<std::uint8_t>(data, data + length);
    }
    auto object = detail::ParseJsonObject(data, length);
    if (!object || !object->contains("oxo_simple")) return std::nullopt;
    const std::string dumped = (*object)["oxo_simple"].dump();
    return std::vector<std::uint8_t>(dumped.begin(), dumped.end());
}

// The steps half's raw JSON bytes, verbatim (the wrapper rule: never
// re-encode a half you don't understand). nullopt when absent. Used by the
// Windows editor to carry the steps half through save/getState unchanged
// until a C++ StepsPreset JSON codec exists (phase 3 gap).
inline std::optional<std::vector<std::uint8_t>> CombinedDocumentStepsHalf(const std::uint8_t *data,
                                                                        std::size_t length) {
    if (CombinedDocumentKindOf(data, length) != CombinedDocumentKind::kCombined) return std::nullopt;
    auto object = detail::ParseJsonObject(data, length);
    if (!object || !object->contains("oxo_steps")) return std::nullopt;
    const std::string dumped = (*object)["oxo_steps"].dump();
    return std::vector<std::uint8_t>(dumped.begin(), dumped.end());
}

// The wrapper's own schema gate (`CombinedDocument.formatVersion`): nullopt when
// the data is not a combined wrapper or carries no version, else the number. A
// value ABOVE kCombinedDocumentFormatVersion means a newer app wrote it, and the
// wrapper must be refused whole rather than re-encoded with its unknown
// wrapper-level keys dropped.
inline constexpr int kCombinedDocumentFormatVersion = 1;

inline std::optional<int> CombinedDocumentFormatVersion(const std::uint8_t *data,
                                                     std::size_t length) {
    if (CombinedDocumentKindOf(data, length) != CombinedDocumentKind::kCombined) return std::nullopt;
    auto object = detail::ParseJsonObject(data, length);
    if (!object || !object->contains("format_version")) return std::nullopt;
    if (!(*object)["format_version"].is_number_integer()) return std::nullopt;
    return (*object)["format_version"].get<int>();
}

// nullopt when the data is not a combined wrapper; a wrapper without the key
// reads as true (documents predating it).
inline std::optional<bool> CombinedDocumentUseSequencer(const std::uint8_t *data, std::size_t length) {
    if (CombinedDocumentKindOf(data, length) != CombinedDocumentKind::kCombined) return std::nullopt;
    auto object = detail::ParseJsonObject(data, length);
    if (!object) return std::nullopt;
    if (!object->contains("use_sequencer") || !(*object)["use_sequencer"].is_boolean()) return true;
    return (*object)["use_sequencer"].get<bool>();
}

// ---- SamplePreset -----------------------------------------------------------

inline constexpr int kSamplePresetMasterOutputDbMin = -48;
inline constexpr int kSamplePresetMasterOutputDbMax = 12;

// One ROUND-ROBIN layer beyond the slot's own sample (see
// SamplePresetSlotDoc::sampleLayers): its audio + identity, nothing else —
// every setting is the slot's.
struct SampleLayerDoc {
    std::string sampleID;
    std::string samplePath;  // OXO DRUMS: the file behind the audio (see DrumsCore/SampleFiles.hpp), empty = none
    std::string sampleHash;  // OXO DRUMS: BLAKE2b-128 of `sampleData`, the audio's identity
    std::string sourceFileName;
    std::string displayFileName;
    std::vector<std::uint8_t> sampleData; // a WAV blob like the slot's
    // OXO DRUMS (in-memory only, never serialized): unbacked audio from an
    // external import materializes to `User/Generated/Imported` at persist
    // time (edits go to `User/Generated/Processed`).
    bool materializeToImported = false;
};

struct SamplePresetSlotDoc {
    // UI-only metadata (carried in the preset, ignored by the DSP config buffer).
    std::string sampleID;
    // OXO DRUMS: the FILE behind the audio — absolute in memory, tokenized
    // (`$DATA/`, `$PRESET/`) in a Drums document (DrumsCore/SampleFiles.hpp);
    // empty = the audio has no file yet (a destructive edit) or none at all.
    // Oxo Simple used the key for its pre-embedding container-relative paths.
    std::string samplePath;
    std::string sampleHash; // OXO DRUMS: BLAKE2b-128 of `sampleData`
    std::string sourceFolderID;
    std::string sourceFileName;
    std::string displayFileName;
    std::vector<std::uint8_t> sampleData; // raw decoded bytes (still a WAV blob - see SampleWaveCodec)
    bool materializeToImported = false; // in-memory only (see SampleLayerDoc)
    // ROUND-ROBIN layers 1..kMaxSampleLayers-1 (layer 0 = the fields above):
    // JSON `sample_layers`, omitted when empty so a single-sample slot's
    // document is unchanged. The set plays under the slot's one trim.
    std::vector<SampleLayerDoc> sampleLayers;
    int sampleLengthSmpl = 0;
    int sampleStartSmpl = 0;
    int sampleEndSmpl = 0;
    int sampleStartPm = 0;
    int sampleEndPm = 1000;
    int sampleLoopPm = 0;
    int sampleStartOffsetSmpl = 0;
    int sampleEndOffsetSmpl = 0;
    int sampleLoopOffsetSmpl = 0;
    int sampleGainDb = 0;
    int sampleSingleCycleSmpl = 0; // wavetable browsing helper, UI only (0 = OFF)
    int loopMode = kLoopModeOff;
    int loopCrossfadePerc = 0;
    int randomStartPerc = 0;
    bool mute = false;
    bool solo = false;
    int rootKey = 60;
    int octave = 0;
    int coarse = 0;
    int fine = 0;
    int lfoRate = 18;
    int lfoDepth = 0;
    int lfoDelay = 0;
    int lfoTarget = 0;    // LfoTarget: pitch=0, lpf=1, loop=2, phaseDistortion=3, position=4
    int lfoPhaseMode = 1; // LfoPhaseMode: trig=0, free=1 (Swift default is .free)
    int filterHpf = 0;
    int filterGain = 0;
    int filterLpf = kFilterFineMax; // x10 knob units, JSON filter_lpf_pm
    int filterVelToEnv = 0;
    int filterHpfReso = 0;
    int filterLpfReso = 0;
    int envAttack = 0;
    int envDecay = 50;
    int envSustain = 100;
    int envRelease = 50;
    int filterEnv = 0; // x10 knob units, JSON filter_env_pm
    int filterKeyToLpf = 0;
    int filterEnvSource = kFilterEnvSourceAmp; // ENV knob's envelope: 0 ENV, 1 ENV2, 2 -ENV2
    int env2Attack = 0;
    int env2Decay = 40;
    int env2Sustain = 0;
    int env2Release = 40;
    bool filterBypass = true; // FILTER OFF by default (transparent playback)
    int chorusMode = 0; // JUNO-60 chorus: 0 OFF, 1 I, 2 II
    int filterLpfSlopeDb = kLpfSlope24; // 24 / 18 / 12 dB/oct
    bool eqOn = false; // 4-band output EQ, JSON "eq" object (real units)
    EqBandConfig eqBands[kEqBandCount] = {
        {false, kEqDefaultFreqDeciHz[0], 0, kEqDefaultQMilli[0]},
        {false, kEqDefaultFreqDeciHz[1], 0, kEqDefaultQMilli[1]},
        {false, kEqDefaultFreqDeciHz[2], 0, kEqDefaultQMilli[2]},
        {false, kEqDefaultFreqDeciHz[3], 0, kEqDefaultQMilli[3]},
    };
    int eqGainDeciDb = 0; // EQ output gain, 1/10 dB, JSON eq "gain_db"
    int eqLfoSpeed = kEqLfoSpeedDefault; // EQ LFO (band 3 frequency), JSON eq "lfo_speed" 0..100
    int eqLfoDepth = 0; // JSON eq "lfo_depth" 0..100, 0 = off
    bool eqLowCutOn = false; // JSON eq "low_cut" {"on", "freq_hz"}
    int eqLowCutFreqDeciHz = kEqLowCutDefaultFreqDeciHz;
    int filterBassComp = 10; // TEMP: ladder bass make-up 0..100
    int analog = 0; // ANALOG: VOICE TUNING amount 0..100
    bool filterHighQuality = false; // ladder HQ at every RES
    int polyVoiceCount = kPolyVoiceCountDefault; // POLY voices 4 / 6 / 8
    int outputSpread = 0;
    int outputPan = 50;
    int outputLevel = 100;
    int outputSampleDelay = 0; // signed host samples, > 0 delays RIGHT
    int velToLevel = 50;
    int synthVoiceMode = kSynthVoiceModePoly;
    int portamentoTime = 0;
    int chokeGroup = 0; // 0 = none, 1..kChokeGroupCount
    bool oneShot = false; // ENV group title ONE-SHOT: amp ADSR bypassed, note-off ignored (JSON one_shot)
    int output = kOutputMaster; // SlotOutput: master=0, out_1..out_7 = 1..7
    int channel = 1;
    int key = 60;
};

struct SamplePresetDoc {
    // SINGLE mode was migrated away (2026-08-09, SAMPLE-ERA): every decode
    // forces multi, mirroring SamplePreset.decode(from:)'s post-decode line.
    int mode = kVoiceModeMulti;
    int masterOutputDb = 0;
    std::array<int, kEngineCount> engineChannel{1, 2, 3, 4}; // host MIDI channel per engine, 0 = omni
    // ENGINE mute / solo — config-buffer transit only (the Drums preset stores
    // them per engine; this codec's JSON never carries them).
    std::array<bool, kEngineCount> engineMute{};
    std::array<bool, kEngineCount> engineSolo{};
    std::array<int, kEngineCount> engineLevelDb{};
    std::array<int, kEngineCount> engineOutput{};
    std::array<EqConfig, kEngineCount> engineEq{}; // the TRACK EQs (config transit only, like the above)
    std::array<KitFxConfig, kEngineCount> engineFx{}; // the kits' SEND EFFECTS (config transit only)
    std::string presetName = "New Preset";
    std::array<SamplePresetSlotDoc, kSlotCount> slots{};
    int recInputMode = 0;
    int recInputGain = 0;
    int recMonitorLevel = 0;
    // Library id of the theme the screen paints like — SESSION state like the
    // REC fields: the HOST blob carries it (`theme_id`), preset FILES never do
    // (the editors strip it), applied on host restore alone. Empty = none.
    std::string themeId;
    // Write-only build stamp; ignored by decode.
    std::string savedBy;
};

// ---- Document tags -----------------------------------------------------------
//
// Every Oxo document is a JSON object tagged `format` (which kind) + `version`
// (integer schema gate: a NEWER version than ours is refused whole, an older
// one decodes tolerantly). The Oxo Simple preset (.oxs) and the Oxo Drums pad
// (.oxdpad) share ONE shape — `{format, version, name, slot}` (+ Simple's
// master / REC / theme session keys) — and differ only in the audio: the
// preset EMBEDS `sample_data`, the pad REFERENCES `sample_path`. Both tags
// decode here; the extension says what the writer intended. Mirrors
// oxo_simple's EngineCore/SamplePresetCodec.hpp.
inline constexpr const char *kSimplePresetFormat = "oxo_simple_preset";
inline constexpr const char *kDrumsPadFormat = "oxo_drums_pad";
inline constexpr int kSimplePresetVersion = 1;

enum class SamplePresetDecodeStatus {
    kSuccess,
    kUnsupportedVersion,
    kWrongKind, // not a Simple preset / Drums pad (missing or foreign `format`)
    kMalformed,
};

// The `format` tag of any Oxo document, empty when absent / not an object.
inline std::string DocumentFormatOf(const std::uint8_t *data, std::size_t length) {
    auto object = detail::ParseJsonObject(data, length);
    if (!object || !object->contains("format") || !(*object)["format"].is_string()) return {};
    return (*object)["format"].get<std::string>();
}

namespace detail {

inline int DefaultChannelForSlot(int slotIndex) {
    return ClampedValue(slotIndex + 1, 1, 16);
}
inline int DefaultKeyForSlot(int slotIndex) {
    return ClampedValue(slotIndex + 60, 0, 127);
}

inline int EngineValueForLoopMode(const std::string &raw) {
    if (raw == "forward") return kLoopModeForward;
    if (raw == "alternate") return kLoopModeAlternate;
    return kLoopModeOff;
}
inline int EngineValueForLfoTarget(const std::string &raw) {
    if (raw == "lpf") return 1;
    if (raw == "loop") return 2;
    // Swift writes its enum raw value ("phaseDistortion"); the snake_case
    // spelling is kept as an alias.
    if (raw == "phaseDistortion" || raw == "phase_distortion") return 3;
    if (raw == "position") return 4;
    return 0; // pitch
}
inline int EngineValueForLfoPhaseMode(const std::string &raw) {
    return raw == "trig" ? 0 : 1; // default free
}
inline int EngineValueForSynthVoiceMode(const std::string &raw) {
    return raw == "mono" ? kSynthVoiceModeMono : kSynthVoiceModePoly;
}
inline int EngineValueForSlotOutput(const std::string &raw) {
    if (raw == "out_1") return 1;
    if (raw == "out_2") return 2;
    if (raw == "out_3") return 3;
    if (raw == "out_4") return 4;
    if (raw == "out_5") return 5;
    if (raw == "out_6") return 6;
    if (raw == "out_7") return 7;
    return kOutputMaster; // "master" and any unrecognized value (future out_8, etc.)
}

inline std::string StringForLoopMode(int mode) {
    if (mode == kLoopModeForward) return "forward";
    if (mode == kLoopModeAlternate) return "alternate";
    return "off";
}
inline std::string StringForLfoTarget(int target) {
    if (target == 1) return "lpf";
    if (target == 2) return "loop";
    if (target == 3) return "phaseDistortion";
    if (target == 4) return "position";
    return "pitch";
}
inline std::string StringForLfoPhaseMode(int mode) {
    return mode == 0 ? "trig" : "free";
}
inline std::string StringForSynthVoiceMode(int mode) {
    return mode == kSynthVoiceModeMono ? "mono" : "poly";
}
inline std::string StringForSlotOutput(int output) {
    switch (output) {
        case 1: return "out_1";
        case 2: return "out_2";
        case 3: return "out_3";
        case 4: return "out_4";
        case 5: return "out_5";
        case 6: return "out_6";
        case 7: return "out_7";
        default: return "master";
    }
}

// Tolerant per-key read: missing key or wrong JSON type keeps `outValue`
// untouched, mirroring the Swift `read<T>` helper's `try?` semantics.
template <typename T>
inline void ReadInt(const nlohmann::json &object, const char *key, T &outValue) {
    if (!object.contains(key)) return;
    const nlohmann::json &value = object[key];
    if (value.is_number_integer() || value.is_number_unsigned()) {
        outValue = (T)value.get<long long>();
    }
}
// LPF / ENV x10 fields: the "_pm" key wins; a preset written before the
// fine resolution carries the 0..100 key, scaled up. Mirrors Swift
// SampleSlot.init(from:) (LegacyCodingKeys).
inline void ReadFilterFine(const nlohmann::json &object, const char *fineKey,
                           const char *legacyKey, int &outValue) {
    if (object.contains(fineKey)) {
        ReadInt(object, fineKey, outValue);
        return;
    }
    int legacy = -1;
    ReadInt(object, legacyKey, legacy);
    if (legacy >= 0) outValue = legacy * kFilterFineScale;
}
inline void ReadBool(const nlohmann::json &object, const char *key, bool &outValue) {
    if (object.contains(key) && object[key].is_boolean()) {
        outValue = object[key].get<bool>();
    }
}
// Real-unit number stored scaled to an integer (EQ: Hz x10, dB x10, Q x1000).
inline void ReadScaled(const nlohmann::json &object, const char *key, double scale, int &outValue) {
    if (object.contains(key) && object[key].is_number()) {
        outValue = (int)std::lround(object[key].get<double>() * scale);
    }
}
// Mirrors Swift EqSettings(from:): {"on": bool, "gain_db": number,
// "lfo_speed": int, "lfo_depth": int, "low_cut": {on, freq_hz},
// "bands": [{on, freq_hz, gain_db, q} x4]}; missing object / key / band
// keeps the defaults.
inline void ReadEq(const nlohmann::json &object, bool &on, EqBandConfig *bands, int &gainDeciDb,
                   int &lfoSpeed, int &lfoDepth, bool &lowCutOn, int &lowCutFreqDeciHz) {
    if (!object.contains("eq") || !object["eq"].is_object()) return;
    const nlohmann::json &eq = object["eq"];
    ReadBool(eq, "on", on);
    if (eq.contains("low_cut") && eq["low_cut"].is_object()) {
        ReadBool(eq["low_cut"], "on", lowCutOn);
        ReadScaled(eq["low_cut"], "freq_hz", 10.0, lowCutFreqDeciHz);
        lowCutFreqDeciHz = ClampInt(lowCutFreqDeciHz, kEqFreqMinDeciHz, kEqFreqMaxDeciHz);
    }
    ReadScaled(eq, "gain_db", 10.0, gainDeciDb);
    gainDeciDb = ClampInt(gainDeciDb, -kEqOutGainMaxDeciDb, kEqOutGainMaxDeciDb);
    ReadInt(eq, "lfo_speed", lfoSpeed);
    ReadInt(eq, "lfo_depth", lfoDepth);
    lfoSpeed = ClampInt(lfoSpeed, 0, 100);
    lfoDepth = ClampInt(lfoDepth, 0, 100);
    if (!eq.contains("bands") || !eq["bands"].is_array()) return;
    const nlohmann::json &array = eq["bands"];
    for (int b = 0; b < kEqBandCount && b < (int)array.size(); ++b) {
        if (!array[b].is_object()) continue;
        ReadBool(array[b], "on", bands[b].on);
        ReadScaled(array[b], "freq_hz", 10.0, bands[b].freqDeciHz);
        ReadScaled(array[b], "gain_db", 10.0, bands[b].gainDeciDb);
        ReadScaled(array[b], "q", 1000.0, bands[b].qMilli);
        SanitizeEqBand(bands[b]);
    }
}
inline nlohmann::json EncodeEq(bool on, const EqBandConfig *bands, int gainDeciDb,
                               int lfoSpeed, int lfoDepth, bool lowCutOn, int lowCutFreqDeciHz) {
    nlohmann::json eq;
    eq["on"] = on;
    eq["gain_db"] = (double)gainDeciDb / 10.0;
    eq["lfo_speed"] = lfoSpeed;
    eq["lfo_depth"] = lfoDepth;
    nlohmann::json lowCut;
    lowCut["on"] = lowCutOn;
    lowCut["freq_hz"] = (double)lowCutFreqDeciHz / 10.0;
    eq["low_cut"] = lowCut;
    nlohmann::json array = nlohmann::json::array();
    for (int b = 0; b < kEqBandCount; ++b) {
        nlohmann::json band;
        band["on"] = bands[b].on;
        band["freq_hz"] = (double)bands[b].freqDeciHz / 10.0;
        band["gain_db"] = (double)bands[b].gainDeciDb / 10.0;
        band["q"] = (double)bands[b].qMilli / 1000.0;
        array.push_back(band);
    }
    eq["bands"] = array;
    return eq;
}
inline void ReadString(const nlohmann::json &object, const char *key, std::string &outValue) {
    if (object.contains(key) && object[key].is_string()) {
        outValue = object[key].get<std::string>();
    }
}
inline void ReadEnumString(const nlohmann::json &object, const char *key, int &outValue,
                           int (*mapper)(const std::string &)) {
    if (object.contains(key) && object[key].is_string()) {
        outValue = mapper(object[key].get<std::string>());
    }
}

inline void DecodeSlot(const nlohmann::json &object, SamplePresetSlotDoc &slot) {
    ReadString(object, "sample_id", slot.sampleID);
    ReadString(object, "sample_path", slot.samplePath);
    ReadString(object, "sample_hash", slot.sampleHash);
    ReadString(object, "source_folder_id", slot.sourceFolderID);
    ReadString(object, "source_file_name", slot.sourceFileName);
    ReadString(object, "display_file_name", slot.displayFileName);
    if (object.contains("sample_data") && object["sample_data"].is_string()) {
        if (auto decoded = Base64Decode(object["sample_data"].get<std::string>())) {
            slot.sampleData = std::move(*decoded);
        }
    }
    slot.sampleLayers.clear();
    if (object.contains("sample_layers") && object["sample_layers"].is_array()) {
        for (const nlohmann::json &item : object["sample_layers"]) {
            if (!item.is_object() || (int)slot.sampleLayers.size() >= kMaxSampleLayers - 1) break;
            SampleLayerDoc layer;
            ReadString(item, "sample_id", layer.sampleID);
            ReadString(item, "sample_path", layer.samplePath);
            ReadString(item, "sample_hash", layer.sampleHash);
            ReadString(item, "source_file_name", layer.sourceFileName);
            ReadString(item, "display_file_name", layer.displayFileName);
            if (item.contains("sample_data") && item["sample_data"].is_string()) {
                if (auto decoded = Base64Decode(item["sample_data"].get<std::string>())) {
                    layer.sampleData = std::move(*decoded);
                }
            }
            // A hole ends the set; a referenced layer (audio to be read from
            // its file) is not a hole.
            if (layer.sampleData.empty() && layer.samplePath.empty()) break;
            slot.sampleLayers.push_back(std::move(layer));
        }
    }
    ReadInt(object, "sample_length_smpl", slot.sampleLengthSmpl);
    ReadInt(object, "sample_start_smpl", slot.sampleStartSmpl);
    ReadInt(object, "sample_end_smpl", slot.sampleEndSmpl);
    ReadInt(object, "sample_start_pm", slot.sampleStartPm);
    ReadInt(object, "sample_end_pm", slot.sampleEndPm);
    ReadInt(object, "sample_loop_pm", slot.sampleLoopPm);
    ReadInt(object, "sample_start_offset_smpl", slot.sampleStartOffsetSmpl);
    ReadInt(object, "sample_end_offset_smpl", slot.sampleEndOffsetSmpl);
    ReadInt(object, "sample_loop_offset_smpl", slot.sampleLoopOffsetSmpl);
    ReadInt(object, "sample_gain_db", slot.sampleGainDb);
    ReadInt(object, "sample_single_cycle_smpl", slot.sampleSingleCycleSmpl);
    ReadEnumString(object, "loop_mode", slot.loopMode, EngineValueForLoopMode);
    ReadInt(object, "loop_crossfade_perc", slot.loopCrossfadePerc);
    ReadInt(object, "random_start_perc", slot.randomStartPerc);
    ReadBool(object, "mute", slot.mute);
    ReadBool(object, "solo", slot.solo);
    ReadInt(object, "root_key", slot.rootKey);
    ReadInt(object, "octave", slot.octave);
    ReadInt(object, "coarse", slot.coarse);
    ReadInt(object, "fine", slot.fine);
    ReadInt(object, "lfo_rate", slot.lfoRate);
    ReadInt(object, "lfo_depth", slot.lfoDepth);
    ReadInt(object, "lfo_delay", slot.lfoDelay);
    ReadEnumString(object, "lfo_target", slot.lfoTarget, EngineValueForLfoTarget);
    ReadEnumString(object, "lfo_phase_mode", slot.lfoPhaseMode, EngineValueForLfoPhaseMode);
    ReadInt(object, "filter_hpf", slot.filterHpf);
    ReadInt(object, "filter_gain", slot.filterGain);
    ReadFilterFine(object, "filter_lpf_pm", "filter_lpf", slot.filterLpf);
    ReadInt(object, "filter_vel_to_env", slot.filterVelToEnv);
    ReadInt(object, "filter_hpf_reso", slot.filterHpfReso);
    ReadInt(object, "filter_lpf_reso", slot.filterLpfReso);
    ReadInt(object, "env1_attack", slot.envAttack);
    ReadInt(object, "env1_decay", slot.envDecay);
    ReadInt(object, "env1_sustain", slot.envSustain);
    ReadInt(object, "env1_release", slot.envRelease);
    ReadFilterFine(object, "filter_env_pm", "filter_env", slot.filterEnv);
    ReadInt(object, "filter_key_to_lpf", slot.filterKeyToLpf);
    ReadInt(object, "filter_env_source", slot.filterEnvSource);
    ReadInt(object, "env2_attack", slot.env2Attack);
    ReadInt(object, "env2_decay", slot.env2Decay);
    ReadInt(object, "env2_sustain", slot.env2Sustain);
    ReadInt(object, "env2_release", slot.env2Release);
    ReadBool(object, "filter_bypass", slot.filterBypass);
    ReadInt(object, "chorus_mode", slot.chorusMode);
    ReadInt(object, "filter_lpf_slope_db", slot.filterLpfSlopeDb);
    ReadEq(object, slot.eqOn, slot.eqBands, slot.eqGainDeciDb, slot.eqLfoSpeed, slot.eqLfoDepth,
           slot.eqLowCutOn, slot.eqLowCutFreqDeciHz);
    ReadInt(object, "filter_bass_comp", slot.filterBassComp);
    ReadInt(object, "analog", slot.analog);
    ReadBool(object, "filter_hq", slot.filterHighQuality);
    ReadInt(object, "voice_count", slot.polyVoiceCount);
    ReadInt(object, "output_spread", slot.outputSpread);
    ReadInt(object, "output_pan", slot.outputPan);
    ReadInt(object, "output_level", slot.outputLevel);
    ReadInt(object, "output_sample_delay", slot.outputSampleDelay);
    ReadInt(object, "vel_to_level", slot.velToLevel);
    ReadEnumString(object, "voice_mode", slot.synthVoiceMode, EngineValueForSynthVoiceMode);
    ReadInt(object, "portamento_time", slot.portamentoTime);
    ReadInt(object, "choke_group", slot.chokeGroup);
    ReadBool(object, "one_shot", slot.oneShot);
    ReadEnumString(object, "output", slot.output, EngineValueForSlotOutput);
    ReadInt(object, "channel", slot.channel);
    ReadInt(object, "key", slot.key);

    slot.coarse = ClampedValue(slot.coarse, -12, 12);
    slot.sampleGainDb = ClampedValue(slot.sampleGainDb, -12, 12);
    slot.filterEnvSource = ClampFilterEnvSource(slot.filterEnvSource);
}

} // namespace detail

// Mirrors Simple's SamplePreset.decode(from:): the tag first (`format` must
// be the Simple preset's or the Drums pad's, `version` above ours is
// refused), then tolerant-decodes every field with defaults into slot 0 (the
// other config slots keep their per-index defaults) and forces mode to multi
// (the SINGLE-mode migration). `outUnsupportedVersion` is filled only on
// kUnsupportedVersion.
inline SamplePresetDecodeStatus DecodeSamplePreset(const std::uint8_t *data, std::size_t length,
                                                    SamplePresetDoc &out,
                                                    std::string &outUnsupportedVersion) {
    auto object = detail::ParseJsonObject(data, length);
    if (!object) return SamplePresetDecodeStatus::kMalformed;

    if (!object->contains("format") || !(*object)["format"].is_string()) {
        return SamplePresetDecodeStatus::kWrongKind;
    }
    const std::string format = (*object)["format"].get<std::string>();
    if (format != kSimplePresetFormat && format != kDrumsPadFormat) {
        return SamplePresetDecodeStatus::kWrongKind;
    }
    if (object->contains("version") && (*object)["version"].is_number_integer()
        && (*object)["version"].get<int>() > kSimplePresetVersion) {
        outUnsupportedVersion = std::to_string((*object)["version"].get<int>());
        return SamplePresetDecodeStatus::kUnsupportedVersion;
    }

    out = SamplePresetDoc{};
    for (int i = 0; i < kSlotCount; ++i) {
        out.slots[(std::size_t)i].channel = detail::DefaultChannelForSlot(i);
        out.slots[(std::size_t)i].key = detail::DefaultKeyForSlot(i);
    }

    if (object->contains("master_output_db") && (*object)["master_output_db"].is_number_integer()) {
        out.masterOutputDb = detail::ClampedValue((*object)["master_output_db"].get<int>(),
                                                   kSamplePresetMasterOutputDbMin,
                                                   kSamplePresetMasterOutputDbMax);
    }
    if (object->contains("name") && (*object)["name"].is_string()) {
        std::string name = (*object)["name"].get<std::string>();
        // Trim ASCII whitespace (matches .trimmingCharacters(in: .whitespacesAndNewlines)
        // closely enough for the preset-name use case: display text, not user data
        // that would carry exotic Unicode whitespace).
        const auto isSpace = [](unsigned char c) { return std::isspace(c) != 0; };
        std::size_t begin = 0, end = name.size();
        while (begin < end && isSpace((unsigned char)name[begin])) ++begin;
        while (end > begin && isSpace((unsigned char)name[end - 1])) --end;
        name = name.substr(begin, end - begin);
        if (!name.empty()) out.presetName = name;
    }
    if (object->contains("rec_input_mode") && (*object)["rec_input_mode"].is_number_integer()) {
        out.recInputMode = detail::ClampedValue((*object)["rec_input_mode"].get<int>(), 0, 5);
    }
    if (object->contains("rec_input_level") && (*object)["rec_input_level"].is_number_integer()) {
        out.recInputGain = detail::ClampedValue((*object)["rec_input_level"].get<int>(), 0, 100);
    }
    if (object->contains("rec_monitor_level") && (*object)["rec_monitor_level"].is_number_integer()) {
        out.recMonitorLevel = detail::ClampedValue((*object)["rec_monitor_level"].get<int>(), 0, 100);
    }
    if (object->contains("theme_id") && (*object)["theme_id"].is_string()) {
        out.themeId = (*object)["theme_id"].get<std::string>();
    }
    if (object->contains("slot") && (*object)["slot"].is_object()) {
        detail::DecodeSlot((*object)["slot"], out.slots[0]);
    }

    // SAMPLE-ERA: SINGLE mode no longer exists in the merged product; force
    // multi regardless of what the file says (SamplePreset.decode(from:)).
    out.mode = kVoiceModeMulti;
    return SamplePresetDecodeStatus::kSuccess;
}

// ---- EngineConfigBuffer -----------------------------------------------------

// Mirrors Shared/EngineConfigBuffer.swift's encode(_:) exactly - field order
// MUST match EngineCore/ConfigBuffer.hpp's DecodeConfigBuffer.
// OXO DRUMS: slot `s` = `slotAt(s)` (a `const SamplePresetSlotDoc &`), so the
// document's pads are read in place — copying them into `preset.slots`
// copied every pad's audio (all its round-robin layers) at each mixer edit.
template <typename SlotAt>
inline std::array<std::int32_t, kConfigBufferCount> EncodeConfigBuffer(const SamplePresetDoc &preset, SlotAt slotAt) {
    std::array<std::int32_t, kConfigBufferCount> values{};
    std::size_t i = 0;
    values[i++] = (std::int32_t)preset.mode;
    values[i++] = (std::int32_t)preset.masterOutputDb;
    for (int channel : preset.engineChannel) values[i++] = (std::int32_t)channel;
    for (bool mute : preset.engineMute) values[i++] = mute ? 1 : 0;
    for (bool solo : preset.engineSolo) values[i++] = solo ? 1 : 0;
    for (int level : preset.engineLevelDb) values[i++] = (std::int32_t)level;
    for (int output : preset.engineOutput) values[i++] = (std::int32_t)output;
    // An EQ's fields (ConfigBuffer.hpp DecodeEqFields).
    auto eqFields = [&values, &i](const EqConfig &eq) {
        values[i++] = eq.on ? 1 : 0;
        values[i++] = (std::int32_t)eq.gainDeciDb;
        values[i++] = (std::int32_t)eq.lfoSpeed;
        values[i++] = (std::int32_t)eq.lfoDepth;
        for (const EqBandConfig &band : eq.bands) {
            values[i++] = band.on ? 1 : 0;
            values[i++] = (std::int32_t)band.freqDeciHz;
            values[i++] = (std::int32_t)band.gainDeciDb;
            values[i++] = (std::int32_t)band.qMilli;
        }
        values[i++] = eq.lowCutOn ? 1 : 0;
        values[i++] = (std::int32_t)eq.lowCutFreqDeciHz;
    };
    for (const EqConfig &eq : preset.engineEq) eqFields(eq);
    for (const KitFxConfig &fx : preset.engineFx) {
        for (const auto &pad : fx.sends) {
            for (int send : pad) values[i++] = (std::int32_t)send;
        }
        for (const auto &params : fx.params) {
            for (int value : params) values[i++] = (std::int32_t)value;
        }
        eqFields(fx.delayEq);
    }
    for (int slotIndex = 0; slotIndex < kSlotCount; ++slotIndex) {
        const SamplePresetSlotDoc &slot = slotAt(slotIndex);
        values[i++] = (std::int32_t)slot.sampleLengthSmpl;
        values[i++] = (std::int32_t)slot.sampleStartSmpl;
        values[i++] = (std::int32_t)slot.sampleEndSmpl;
        values[i++] = (std::int32_t)slot.sampleStartPm;
        values[i++] = (std::int32_t)slot.sampleEndPm;
        values[i++] = (std::int32_t)slot.sampleLoopPm;
        values[i++] = (std::int32_t)slot.sampleStartOffsetSmpl;
        values[i++] = (std::int32_t)slot.sampleEndOffsetSmpl;
        values[i++] = (std::int32_t)slot.sampleLoopOffsetSmpl;
        values[i++] = (std::int32_t)slot.sampleGainDb;
        values[i++] = (std::int32_t)slot.loopMode;
        values[i++] = (std::int32_t)slot.loopCrossfadePerc;
        values[i++] = (std::int32_t)slot.randomStartPerc;
        values[i++] = slot.mute ? 1 : 0;
        values[i++] = slot.solo ? 1 : 0;
        values[i++] = (std::int32_t)slot.rootKey;
        values[i++] = (std::int32_t)slot.octave;
        values[i++] = (std::int32_t)slot.coarse;
        values[i++] = (std::int32_t)slot.fine;
        values[i++] = (std::int32_t)slot.lfoRate;
        values[i++] = (std::int32_t)slot.lfoDepth;
        values[i++] = (std::int32_t)slot.lfoDelay;
        values[i++] = (std::int32_t)slot.lfoTarget;
        values[i++] = (std::int32_t)slot.lfoPhaseMode;
        values[i++] = (std::int32_t)slot.filterHpf;
        values[i++] = (std::int32_t)slot.filterGain;
        values[i++] = (std::int32_t)slot.filterLpf;
        values[i++] = (std::int32_t)slot.filterVelToEnv;
        values[i++] = (std::int32_t)slot.filterHpfReso;
        values[i++] = (std::int32_t)slot.filterLpfReso;
        values[i++] = (std::int32_t)slot.envAttack;
        values[i++] = (std::int32_t)slot.envRelease;
        values[i++] = (std::int32_t)slot.outputSpread;
        values[i++] = (std::int32_t)slot.outputPan;
        values[i++] = (std::int32_t)slot.outputLevel;
        values[i++] = (std::int32_t)slot.channel;
        values[i++] = (std::int32_t)slot.key;
        values[i++] = (std::int32_t)slot.velToLevel;
        values[i++] = (std::int32_t)slot.synthVoiceMode;
        values[i++] = (std::int32_t)slot.portamentoTime;
        values[i++] = (std::int32_t)slot.output;
        values[i++] = (std::int32_t)slot.envDecay;
        values[i++] = (std::int32_t)slot.envSustain;
        values[i++] = (std::int32_t)slot.filterEnv;
        values[i++] = (std::int32_t)slot.filterKeyToLpf;
        values[i++] = slot.filterBypass ? 1 : 0;
        values[i++] = (std::int32_t)slot.sampleSingleCycleSmpl;
        values[i++] = (std::int32_t)slot.chorusMode;
        values[i++] = (std::int32_t)slot.filterLpfSlopeDb;
        values[i++] = slot.eqOn ? 1 : 0;
        values[i++] = slot.filterHighQuality ? 1 : 0;
        values[i++] = (std::int32_t)slot.polyVoiceCount;
        values[i++] = (std::int32_t)slot.outputSampleDelay;
        values[i++] = (std::int32_t)slot.filterBassComp;
        for (const EqBandConfig &band : slot.eqBands) {
            values[i++] = band.on ? 1 : 0;
            values[i++] = (std::int32_t)band.freqDeciHz;
            values[i++] = (std::int32_t)band.gainDeciDb;
            values[i++] = (std::int32_t)band.qMilli;
        }
        values[i++] = (std::int32_t)slot.filterEnvSource;
        values[i++] = (std::int32_t)slot.env2Attack;
        values[i++] = (std::int32_t)slot.env2Decay;
        values[i++] = (std::int32_t)slot.env2Sustain;
        values[i++] = (std::int32_t)slot.env2Release;
        values[i++] = (std::int32_t)slot.analog;
        values[i++] = (std::int32_t)slot.eqGainDeciDb;
        values[i++] = (std::int32_t)slot.chokeGroup;
        values[i++] = slot.oneShot ? 1 : 0;
        values[i++] = (std::int32_t)slot.eqLfoSpeed;
        values[i++] = (std::int32_t)slot.eqLfoDepth;
        values[i++] = slot.eqLowCutOn ? 1 : 0;
        values[i++] = (std::int32_t)slot.eqLowCutFreqDeciHz;
    }
    return values;
}

inline std::array<std::int32_t, kConfigBufferCount> EncodeConfigBuffer(const SamplePresetDoc &preset) {
    return EncodeConfigBuffer(preset, [&preset](int slot) -> const SamplePresetSlotDoc & {
        return preset.slots[(std::size_t)slot];
    });
}

// ---- EncodeSamplePreset -----------------------------------------------------

inline nlohmann::json EncodeSlot(const SamplePresetSlotDoc &slot) {
    nlohmann::json j;
    j["channel"] = slot.channel;
    j["coarse"] = slot.coarse;
    j["display_file_name"] = slot.displayFileName;
    j["env1_attack"] = slot.envAttack;
    j["env1_decay"] = slot.envDecay;
    j["env1_sustain"] = slot.envSustain;
    j["env1_release"] = slot.envRelease;
    j["env2_attack"] = slot.env2Attack;
    j["env2_decay"] = slot.env2Decay;
    j["env2_sustain"] = slot.env2Sustain;
    j["env2_release"] = slot.env2Release;
    j["filter_env_pm"] = slot.filterEnv;
    j["filter_env_source"] = slot.filterEnvSource;
    j["filter_key_to_lpf"] = slot.filterKeyToLpf;
    j["filter_bypass"] = slot.filterBypass;
    j["chorus_mode"] = slot.chorusMode;
    j["filter_lpf_slope_db"] = slot.filterLpfSlopeDb;
    j["eq"] = detail::EncodeEq(slot.eqOn, slot.eqBands, slot.eqGainDeciDb, slot.eqLfoSpeed, slot.eqLfoDepth,
                               slot.eqLowCutOn, slot.eqLowCutFreqDeciHz);
    j["filter_bass_comp"] = slot.filterBassComp;
    j["analog"] = slot.analog;
    j["filter_hq"] = slot.filterHighQuality;
    j["voice_count"] = slot.polyVoiceCount;
    j["fine"] = slot.fine;
    j["filter_gain"] = slot.filterGain;
    j["filter_hpf"] = slot.filterHpf;
    j["filter_hpf_reso"] = slot.filterHpfReso;
    j["filter_lpf_pm"] = slot.filterLpf;
    j["filter_lpf_reso"] = slot.filterLpfReso;
    j["filter_vel_to_env"] = slot.filterVelToEnv;
    j["key"] = slot.key;
    j["lfo_delay"] = slot.lfoDelay;
    j["lfo_depth"] = slot.lfoDepth;
    j["lfo_phase_mode"] = detail::StringForLfoPhaseMode(slot.lfoPhaseMode);
    j["lfo_rate"] = slot.lfoRate;
    j["lfo_target"] = detail::StringForLfoTarget(slot.lfoTarget);
    j["loop_crossfade_perc"] = slot.loopCrossfadePerc;
    j["loop_mode"] = detail::StringForLoopMode(slot.loopMode);
    j["mute"] = slot.mute;
    j["octave"] = slot.octave;
    j["output"] = detail::StringForSlotOutput(slot.output);
    j["output_level"] = slot.outputLevel;
    j["output_pan"] = slot.outputPan;
    j["output_sample_delay"] = slot.outputSampleDelay;
    j["output_spread"] = slot.outputSpread;
    j["portamento_time"] = slot.portamentoTime;
    j["choke_group"] = slot.chokeGroup;
    j["one_shot"] = slot.oneShot;
    j["random_start_perc"] = slot.randomStartPerc;
    j["root_key"] = slot.rootKey;
    j["sample_data"] = detail::Base64Encode(slot.sampleData);
    if (!slot.sampleLayers.empty()) {
        nlohmann::json layers = nlohmann::json::array();
        for (const SampleLayerDoc &layer : slot.sampleLayers) {
            nlohmann::json l;
            l["sample_id"] = layer.sampleID;
            if (!layer.samplePath.empty()) l["sample_path"] = layer.samplePath;
            if (!layer.sampleHash.empty()) l["sample_hash"] = layer.sampleHash;
            l["source_file_name"] = layer.sourceFileName;
            l["display_file_name"] = layer.displayFileName;
            l["sample_data"] = detail::Base64Encode(layer.sampleData);
            layers.push_back(std::move(l));
        }
        j["sample_layers"] = std::move(layers);
    }
    j["sample_end_offset_smpl"] = slot.sampleEndOffsetSmpl;
    j["sample_end_pm"] = slot.sampleEndPm;
    j["sample_end_smpl"] = slot.sampleEndSmpl;
    j["sample_gain_db"] = slot.sampleGainDb;
    if (!slot.sampleHash.empty()) j["sample_hash"] = slot.sampleHash;
    j["sample_length_smpl"] = slot.sampleLengthSmpl;
    j["sample_loop_offset_smpl"] = slot.sampleLoopOffsetSmpl;
    j["sample_loop_pm"] = slot.sampleLoopPm;
    j["sample_path"] = slot.samplePath;
    j["sample_single_cycle_smpl"] = slot.sampleSingleCycleSmpl;
    j["sample_start_offset_smpl"] = slot.sampleStartOffsetSmpl;
    j["sample_start_pm"] = slot.sampleStartPm;
    j["sample_start_smpl"] = slot.sampleStartSmpl;
    j["sample_id"] = slot.sampleID;
    j["solo"] = slot.solo;
    j["source_file_name"] = slot.sourceFileName;
    j["source_folder_id"] = slot.sourceFolderID;
    j["vel_to_level"] = slot.velToLevel;
    j["voice_mode"] = detail::StringForSynthVoiceMode(slot.synthVoiceMode);
    return j;
}

// Public counterpart of EncodeSlot, for one slot on its own (the menu's slot
// clipboard). Tolerant like every decoder here: unknown keys are ignored and a
// missing key keeps the default, so there is nothing to fail on.
inline void DecodeSlotObject(const nlohmann::json &object, SamplePresetSlotDoc &slot) {
    detail::DecodeSlot(object, slot);
}

// The Oxo Simple preset object: `format` / `version` tag, `name`, the session
// keys and slot 0 as `slot` (the other config slots are engine transit only —
// in Oxo Drums this is the panel's document for the SELECTED pad).
inline nlohmann::json EncodeSamplePreset(const SamplePresetDoc &preset) {
    nlohmann::json j;
    j["format"] = kSimplePresetFormat;
    j["version"] = kSimplePresetVersion;
    j["name"] = preset.presetName;
    j["master_output_db"] = preset.masterOutputDb;
    j["rec_input_level"] = preset.recInputGain;
    j["rec_input_mode"] = preset.recInputMode;
    j["rec_monitor_level"] = preset.recMonitorLevel;
    if (!preset.themeId.empty()) j["theme_id"] = preset.themeId;
    j["saved_by"] = preset.savedBy.empty() ? "" : preset.savedBy;
    j["slot"] = EncodeSlot(preset.slots[0]);
    return j;
}

// Convenience: dump with a formatting that matches Swift's
// [.prettyPrinted, .sortedKeys] as closely as practical for golden testing.
inline std::string EncodeSamplePresetJSON(const SamplePresetDoc &preset) {
    return EncodeSamplePreset(preset).dump(4, ' ', false,
                                            nlohmann::json::error_handler_t::strict);
}

// ---- CombinedDocument (wrapper) encode ----------------------------------------

// Wraps already-encoded halves (or just one). Missing halves are omitted.
// `format_version` is always 1.
inline nlohmann::json EncodeCombinedDocument(
        const std::optional<std::string> &sampleHalfJSON,
        const std::optional<std::string> &stepsHalfJSON,
        const std::optional<bool> useSequencer = std::nullopt,
        const std::optional<int> sequencerColorHex = std::nullopt,
        const std::optional<int> ccA = std::nullopt,
        const std::optional<int> ccB = std::nullopt) {
    nlohmann::json wrapper = nlohmann::json::object();
    if (sampleHalfJSON) {
        auto half = nlohmann::json::parse(*sampleHalfJSON, nullptr, false);
        if (!half.is_discarded()) {
            wrapper["oxo_simple"] = std::move(half);
        }
    }
    if (stepsHalfJSON) {
        auto half = nlohmann::json::parse(*stepsHalfJSON, nullptr, false);
        if (!half.is_discarded()) {
            wrapper["oxo_steps"] = std::move(half);
        }
    }
    if (useSequencer) wrapper["use_sequencer"] = *useSequencer;
    if (sequencerColorHex) wrapper["sequencer_color"] = *sequencerColorHex;
    if (ccA) wrapper["cc_a"] = *ccA;
    if (ccB) wrapper["cc_b"] = *ccB;
    wrapper["format_version"] = 1;
    return wrapper;
}

inline std::string EncodeCombinedDocumentJSON(
        const std::optional<std::string> &sampleHalfJSON,
        const std::optional<std::string> &stepsHalfJSON,
        const std::optional<bool> useSequencer = std::nullopt,
        const std::optional<int> sequencerColorHex = std::nullopt,
        const std::optional<int> ccA = std::nullopt,
        const std::optional<int> ccB = std::nullopt) {
    return EncodeCombinedDocument(sampleHalfJSON, stepsHalfJSON, useSequencer,
                               sequencerColorHex, ccA, ccB)
        .dump(4, ' ', false, nlohmann::json::error_handler_t::strict);
}

} // namespace sampler
} // namespace oxo
