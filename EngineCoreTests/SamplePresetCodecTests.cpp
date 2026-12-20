#include "TestFramework.hpp"

#include "../EngineCore/SamplePresetCodec.hpp"
#include "../EngineCore/SampleWaveCodec.hpp"

using namespace oxo::sampler;

namespace {

std::vector<std::uint8_t> ToBytes(const std::string &s) {
    return std::vector<std::uint8_t>(s.begin(), s.end());
}

// Minimal but real combined document: wrapper + a one-slot SamplePreset with
// a hand-encoded base64 sample_data blob (matches SampleWaveCodecTests'
// reference WAV: [0, 100, -100, 32767, -32768, 1, -1] @ 32000 Hz, base64
// computed offline the same way Foundation's JSONEncoder would produce it
// for a Data field).
const char *kCombinedDocumentJson = R"JSON({
  "format_version": 1,
  "use_sequencer": false,
  "oxo_simple": {
    "format": "oxo_simple_preset",
    "version": 1,
    "master_output_db": -6,
    "name": "  Kick Test  ",
    "rec_input_mode": 1,
    "rec_input_level": 40,
    "rec_monitor_level": 20,
    "slot": {
      "sample_data": "UklGRjIAAABXQVZFZm10IBAAAAABAAEAAH0AAAD6AAACABAAZGF0YQ4AAAAAAGQAnP//fwCAAQD//w==",
      "output": "out_2",
      "channel": 3,
      "key": 61,
      "mute": true,
      "loop_mode": "forward",
      "coarse": 99,
      "sample_gain_db": -99,
      "voice_mode": "mono",
      "lfo_target": "lpf"
    }
  }
})JSON";

const char *kBareKitJson = R"JSON({"format": "oxo_simple_preset", "version": 1})JSON";
const char *kBareStepsJson = R"JSON({"tracks": []})JSON";

} // namespace

OXO_TEST(CombinedDocumentKindOf_Recognizes) {
    OXO_EXPECT(CombinedDocumentKindOf((const std::uint8_t *)kCombinedDocumentJson,
                                    std::strlen(kCombinedDocumentJson)) == CombinedDocumentKind::kCombined);
    const auto bareKit = ToBytes(kBareKitJson);
    OXO_EXPECT(CombinedDocumentKindOf(bareKit.data(), bareKit.size()) == CombinedDocumentKind::kBareSample);
    const auto bareSteps = ToBytes(kBareStepsJson);
    OXO_EXPECT(CombinedDocumentKindOf(bareSteps.data(), bareSteps.size()) == CombinedDocumentKind::kUnknown);
}

OXO_TEST(CombinedDocumentUseSequencer_ReadsFalseAndDefaultsTrue) {
    const auto combined = ToBytes(kCombinedDocumentJson);
    auto useSequencer = CombinedDocumentUseSequencer(combined.data(), combined.size());
    OXO_EXPECT(useSequencer.has_value());
    OXO_EXPECT_EQ(*useSequencer, false);

    const char *noKey = R"JSON({"oxo_simple": {"format": "oxo_simple_preset"}})JSON";
    const auto noKeyBytes = ToBytes(noKey);
    auto defaulted = CombinedDocumentUseSequencer(noKeyBytes.data(), noKeyBytes.size());
    OXO_EXPECT(defaulted.has_value());
    OXO_EXPECT_EQ(*defaulted, true);

    const auto bareKit = ToBytes(kBareKitJson);
    OXO_EXPECT(!CombinedDocumentUseSequencer(bareKit.data(), bareKit.size()).has_value());
}

OXO_TEST(CombinedDocumentSampleHalf_ExtractsSubObject) {
    const auto combined = ToBytes(kCombinedDocumentJson);
    auto half = CombinedDocumentSampleHalf(combined.data(), combined.size());
    OXO_EXPECT(half.has_value());
    if (!half) return;
    SamplePresetDoc preset;
    std::string unsupported;
    auto status = DecodeSamplePreset(half->data(), half->size(), preset, unsupported);
    OXO_EXPECT(status == SamplePresetDecodeStatus::kSuccess);
    OXO_EXPECT_EQ(preset.presetName, std::string("Kick Test"));
}

OXO_TEST(DecodeSamplePreset_FieldsAndClampsAndDefaults) {
    const auto combined = ToBytes(kCombinedDocumentJson);
    auto half = CombinedDocumentSampleHalf(combined.data(), combined.size());
    OXO_EXPECT(half.has_value());
    if (!half) return;

    SamplePresetDoc preset;
    std::string unsupported;
    auto status = DecodeSamplePreset(half->data(), half->size(), preset, unsupported);
    OXO_EXPECT(status == SamplePresetDecodeStatus::kSuccess);

    OXO_EXPECT_EQ(preset.mode, kVoiceModeMulti); // forced, never single
    OXO_EXPECT_EQ(preset.masterOutputDb, -6);
    OXO_EXPECT_EQ(preset.presetName, std::string("Kick Test")); // trimmed
    OXO_EXPECT_EQ(preset.recInputMode, 1);
    OXO_EXPECT_EQ(preset.recInputGain, 40);
    OXO_EXPECT_EQ(preset.recMonitorLevel, 20);

    const SamplePresetSlotDoc &slot0 = preset.slots[0];
    OXO_EXPECT_EQ(slot0.output, 2); // JSON "out_2"; engine SetConfig clamps to MASTER
    OXO_EXPECT_EQ(slot0.channel, 3);
    OXO_EXPECT_EQ(slot0.key, 61);
    OXO_EXPECT_EQ(slot0.mute, true);
    OXO_EXPECT_EQ(slot0.loopMode, kLoopModeForward);
    OXO_EXPECT_EQ(slot0.coarse, 12);         // clamped from 99
    OXO_EXPECT_EQ(slot0.sampleGainDb, -12);  // clamped from -99
    OXO_EXPECT_EQ(slot0.synthVoiceMode, kSynthVoiceModeMono);
    OXO_EXPECT_EQ(slot0.lfoTarget, 1); // "lpf"

    OXO_EXPECT_EQ((int)preset.slots.size(), kSlotCount);

    // The embedded sample decodes via SampleWaveCodec to the same 7 samples
    // used in SampleWaveCodecTests.
    OXO_EXPECT(!slot0.sampleData.empty());
    auto decodedWave = SampleWaveCodec::Decode(slot0.sampleData);
    OXO_EXPECT(decodedWave.has_value());
    if (decodedWave) {
        OXO_EXPECT_EQ(decodedWave->sampleRate, 32000);
        OXO_EXPECT_EQ(decodedWave->samples.size(), (std::size_t)7);
        OXO_EXPECT_EQ(decodedWave->samples[3], 32767.0f / 32768.0f);
        OXO_EXPECT_EQ(decodedWave->samples[4], -1.0f);
    }
}

// LPF / ENV are x10 fields under "_pm" keys; a preset from before the fine
// resolution carries the 0..100 keys, read scaled up. The "_pm" key wins.
OXO_TEST(DecodeSamplePreset_FilterFineKeysAndLegacyFallback) {
    auto decodeSlot = [](const char *json) {
        SamplePresetDoc preset;
        std::string unsupported;
        const std::string text = json;
        auto status = DecodeSamplePreset((const std::uint8_t *)text.data(), text.size(),
                                         preset, unsupported);
        OXO_EXPECT(status == SamplePresetDecodeStatus::kSuccess);
        return preset.slots[0];
    };
    const auto legacy = decodeSlot(R"JSON({"format": "oxo_simple_preset", "slot": {"filter_lpf": 37, "filter_env": 5}})JSON");
    OXO_EXPECT_EQ(legacy.filterLpf, 370);
    OXO_EXPECT_EQ(legacy.filterEnv, 50);

    const auto fine = decodeSlot(
        R"JSON({"format": "oxo_simple_preset", "slot": {"filter_lpf_pm": 371, "filter_lpf": 99, "filter_env_pm": 7}})JSON");
    OXO_EXPECT_EQ(fine.filterLpf, 371);
    OXO_EXPECT_EQ(fine.filterEnv, 7);

    const auto absent = decodeSlot(R"JSON({"format": "oxo_simple_preset", "slot": {}})JSON");
    OXO_EXPECT_EQ(absent.filterLpf, kFilterFineMax);
    OXO_EXPECT_EQ(absent.filterEnv, 0);

    // Encode writes the fine keys only.
    SamplePresetDoc doc;
    doc.slots[0].filterLpf = 123;
    const std::string encoded = EncodeSamplePreset(doc).dump();
    OXO_EXPECT(encoded.find("\"filter_lpf_pm\":123") != std::string::npos);
    OXO_EXPECT(encoded.find("\"filter_lpf\":") == std::string::npos);
}

// ENV2 + the ENV knob's source: absent (every preset before ENV2) = the amp
// ADSR and the ENV2 defaults; an unknown source falls back to the amp; the
// fields survive encode -> decode -> config buffer.
OXO_TEST(DecodeSamplePreset_FilterEnvSourceAndEnv2) {
    auto decodeSlot = [](const std::string &text) {
        SamplePresetDoc preset;
        std::string unsupported;
        auto status = DecodeSamplePreset((const std::uint8_t *)text.data(), text.size(),
                                         preset, unsupported);
        OXO_EXPECT(status == SamplePresetDecodeStatus::kSuccess);
        return preset.slots[0];
    };
    const auto absent = decodeSlot(R"JSON({"format": "oxo_simple_preset", "slot": {}})JSON");
    OXO_EXPECT_EQ(absent.filterEnvSource, kFilterEnvSourceAmp);
    OXO_EXPECT_EQ(absent.env2Attack, 0);
    OXO_EXPECT_EQ(absent.env2Decay, 40);
    OXO_EXPECT_EQ(absent.env2Sustain, 0);
    OXO_EXPECT_EQ(absent.env2Release, 40);

    OXO_EXPECT_EQ(decodeSlot(R"JSON({"format": "oxo_simple_preset", "slot": {"filter_env_source": 9}})JSON").filterEnvSource,
                  kFilterEnvSourceAmp);

    // The amp ADSR is ENV1: `env1_*` keys, the old `env_*` ones are not read.
    const auto env1 = decodeSlot(R"JSON({"format": "oxo_simple_preset", "slot": {"env1_attack": 12, "env1_decay": 13,
        "env1_sustain": 14, "env1_release": 15, "env_attack": 99}})JSON");
    OXO_EXPECT_EQ(env1.envAttack, 12);
    OXO_EXPECT_EQ(env1.envDecay, 13);
    OXO_EXPECT_EQ(env1.envSustain, 14);
    OXO_EXPECT_EQ(env1.envRelease, 15);
    const std::string written = EncodeSamplePreset(SamplePresetDoc{}).dump();
    OXO_EXPECT(written.find("\"env1_release\":") != std::string::npos);
    OXO_EXPECT(written.find("\"env_release\":") == std::string::npos);

    SamplePresetDoc doc;
    doc.slots[0].filterEnvSource = kFilterEnvSourceEnv2Inverted;
    doc.slots[0].env2Attack = 11;
    doc.slots[0].env2Decay = 22;
    doc.slots[0].env2Sustain = 33;
    doc.slots[0].env2Release = 44;
    const auto slot = decodeSlot(EncodeSamplePreset(doc).dump());
    OXO_EXPECT_EQ(slot.filterEnvSource, kFilterEnvSourceEnv2Inverted);
    OXO_EXPECT_EQ(slot.env2Attack, 11);
    OXO_EXPECT_EQ(slot.env2Decay, 22);
    OXO_EXPECT_EQ(slot.env2Sustain, 33);
    OXO_EXPECT_EQ(slot.env2Release, 44);

    EngineConfig config;
    const auto buffer = EncodeConfigBuffer(doc);
    OXO_EXPECT(DecodeConfigBuffer(buffer.data(), (std::int32_t)buffer.size(), config));
    OXO_EXPECT_EQ(config.slots[0].filterEnvSource, kFilterEnvSourceEnv2Inverted);
    OXO_EXPECT_EQ(config.slots[0].env2Decay, 22);
    OXO_EXPECT_EQ(config.slots[0].env2Release, 44);
}

OXO_TEST(DecodeSamplePreset_AnalogDefaultsToZeroAndRoundTrips) {
    // ANALOG (VOICE TUNING amount): absent = 0 = transparent; JSON "analog",
    // last slot field of the config buffer.
    auto decodeSlot = [](const std::string &text) {
        SamplePresetDoc preset;
        std::string unsupported;
        auto status = DecodeSamplePreset((const std::uint8_t *)text.data(), text.size(),
                                         preset, unsupported);
        OXO_EXPECT(status == SamplePresetDecodeStatus::kSuccess);
        return preset.slots[0];
    };
    OXO_EXPECT_EQ(decodeSlot(R"JSON({"format": "oxo_simple_preset", "slot": {}})JSON").analog, 0);
    SamplePresetDoc doc;
    doc.slots[0].analog = 37;
    OXO_EXPECT_EQ(decodeSlot(EncodeSamplePreset(doc).dump()).analog, 37);
    EngineConfig config;
    const auto buffer = EncodeConfigBuffer(doc);
    OXO_EXPECT_EQ((int)buffer.size(), kConfigBufferCount);
    OXO_EXPECT(DecodeConfigBuffer(buffer.data(), (std::int32_t)buffer.size(), config));
    OXO_EXPECT_EQ(config.slots[0].analog, 37);
}

OXO_TEST(DecodeSamplePreset_UnsupportedVersionRejected) {
    const char *future = R"JSON({"format": "oxo_simple_preset", "version": 2})JSON";
    const auto bytes = ToBytes(future);
    SamplePresetDoc preset;
    std::string unsupported;
    auto status = DecodeSamplePreset(bytes.data(), bytes.size(), preset, unsupported);
    OXO_EXPECT(status == SamplePresetDecodeStatus::kUnsupportedVersion);
    OXO_EXPECT_EQ(unsupported, std::string("2"));
}

// An Oxo Drums PAD is the same document under its own tag: it decodes here
// (a missing `version` reads as 1). Anything else tagged — or untagged, like a
// pre-tag Simple preset — is the wrong kind, not a malformed file.
OXO_TEST(DecodeSamplePreset_DrumsPadTagAcceptedOthersWrongKind) {
    const char *pad = R"JSON({"format": "oxo_drums_pad", "master_output_db": 3})JSON";
    const auto bytes = ToBytes(pad);
    SamplePresetDoc preset;
    std::string unsupported;
    auto status = DecodeSamplePreset(bytes.data(), bytes.size(), preset, unsupported);
    OXO_EXPECT(status == SamplePresetDecodeStatus::kSuccess);
    OXO_EXPECT_EQ(preset.masterOutputDb, 3);

    const auto kit = ToBytes(R"JSON({"format": "oxo_drums_kit", "version": 1})JSON");
    OXO_EXPECT(DecodeSamplePreset(kit.data(), kit.size(), preset, unsupported)
               == SamplePresetDecodeStatus::kWrongKind);
    const auto untagged = ToBytes(R"JSON({"slots": [{}], "version": "v1"})JSON");
    OXO_EXPECT(DecodeSamplePreset(untagged.data(), untagged.size(), preset, unsupported)
               == SamplePresetDecodeStatus::kWrongKind);
    OXO_EXPECT_EQ(DocumentFormatOf(kit.data(), kit.size()), std::string("oxo_drums_kit"));

    const nlohmann::json json = EncodeSamplePreset(preset);
    OXO_EXPECT_EQ(json["format"].get<std::string>(), std::string("oxo_simple_preset"));
    OXO_EXPECT_EQ(json["version"].get<int>(), 1);
    OXO_EXPECT(json.contains("slot") && !json.contains("slots") && !json.contains("preset_name"));
}

OXO_TEST(EncodeConfigBuffer_MatchesDecodeConfigBufferRoundTrip) {
    const auto combined = ToBytes(kCombinedDocumentJson);
    auto half = CombinedDocumentSampleHalf(combined.data(), combined.size());
    OXO_EXPECT(half.has_value());
    if (!half) return;
    SamplePresetDoc preset;
    std::string unsupported;
    DecodeSamplePreset(half->data(), half->size(), preset, unsupported);

    const auto buffer = EncodeConfigBuffer(preset);
    OXO_EXPECT_EQ((int)buffer.size(), kConfigBufferCount);

    EngineConfig config;
    const bool ok = DecodeConfigBuffer(buffer.data(), (std::int32_t)buffer.size(), config);
    OXO_EXPECT(ok);
    OXO_EXPECT_EQ(config.masterOutputDb, -6);
    OXO_EXPECT_EQ(config.slots[0].output, 2);
    OXO_EXPECT_EQ(config.slots[0].channel, 3);
    OXO_EXPECT_EQ(config.slots[0].key, 61);
    OXO_EXPECT_EQ(config.slots[0].mute, true);
    OXO_EXPECT_EQ(config.slots[0].coarse, 12);
    OXO_EXPECT_EQ(config.slots[0].filterHighQuality, false);

    preset.slots[0].filterHighQuality = true;
    const auto hqBuffer = EncodeConfigBuffer(preset);
    OXO_EXPECT(DecodeConfigBuffer(hqBuffer.data(), (std::int32_t)hqBuffer.size(), config));
    OXO_EXPECT_EQ(config.slots[0].filterHighQuality, true);
    const auto json = EncodeSamplePreset(preset);
    OXO_EXPECT(json["slot"]["filter_hq"].get<bool>());

    // voice_count: absent in the fixture -> default 6; round-trips through
    // the buffer and the JSON.
    OXO_EXPECT_EQ(config.slots[0].polyVoiceCount, kPolyVoiceCountDefault);
    OXO_EXPECT_EQ(json["slot"]["voice_count"].get<int>(), kPolyVoiceCountDefault);
    preset.slots[0].polyVoiceCount = 4;
    const auto vcBuffer = EncodeConfigBuffer(preset);
    OXO_EXPECT(DecodeConfigBuffer(vcBuffer.data(), (std::int32_t)vcBuffer.size(), config));
    OXO_EXPECT_EQ(config.slots[0].polyVoiceCount, 4);
    OXO_EXPECT_EQ(EncodeSamplePreset(preset)["slot"]["voice_count"].get<int>(), 4);
}

OXO_TEST(DecodeSamplePreset_MalformedJsonRejected) {
    const char *garbage = "{not json";
    SamplePresetDoc preset;
    std::string unsupported;
    auto status = DecodeSamplePreset((const std::uint8_t *)garbage, std::strlen(garbage), preset, unsupported);
    OXO_EXPECT(status == SamplePresetDecodeStatus::kMalformed);
}

OXO_TEST(EncodeSamplePreset_RoundTrip) {
    const auto combined = ToBytes(kCombinedDocumentJson);
    auto half = CombinedDocumentSampleHalf(combined.data(), combined.size());
    OXO_EXPECT(half.has_value());
    if (!half) return;
    SamplePresetDoc original;
    std::string unsupported;
    OXO_EXPECT(DecodeSamplePreset(half->data(), half->size(), original, unsupported)
               == SamplePresetDecodeStatus::kSuccess);

    const std::string encoded = EncodeSamplePresetJSON(original);
    const auto encodedBytes = ToBytes(encoded);
    SamplePresetDoc roundTrip;
    auto status2 = DecodeSamplePreset(encodedBytes.data(), encodedBytes.size(), roundTrip, unsupported);
    OXO_EXPECT(status2 == SamplePresetDecodeStatus::kSuccess);
    OXO_EXPECT_EQ(roundTrip.masterOutputDb, original.masterOutputDb);
    OXO_EXPECT_EQ(roundTrip.presetName, original.presetName);
    OXO_EXPECT_EQ(roundTrip.slots[0].output, original.slots[0].output);
    OXO_EXPECT_EQ(roundTrip.slots[0].loopMode, original.slots[0].loopMode);
    OXO_EXPECT_EQ(roundTrip.slots[0].lfoTarget, original.slots[0].lfoTarget);
    OXO_EXPECT_EQ(roundTrip.slots[0].synthVoiceMode, original.slots[0].synthVoiceMode);
    OXO_EXPECT_EQ(roundTrip.slots[0].sampleData.size(), original.slots[0].sampleData.size());
}
