// The Oxo Drums document: preset / kit / pad JSON codec and the conversions
// to the sampler config and the per-engine pattern snapshots.

#include "TestFramework.hpp"

#include <string>
#include <vector>

#include "../DrumsCore/DrumsDocument.hpp"
#include "../DrumsCore/DrumsPlayEngine.hpp"
#include "../EngineCore/SampleWaveCodec.hpp"

using namespace oxo::drums;

OXO_TEST(DefaultPresetRoundTripsThroughJSON) {
    const PresetDoc preset = MakeDefaultPreset();
    OXO_EXPECT_EQ(preset.engines[2].name, std::string("Track 3"));
    OXO_EXPECT_EQ(preset.engines[3].midiChannel, 4);
    OXO_EXPECT_EQ(preset.engines[0].kit.pads[5].slot.key, 41);
    OXO_EXPECT_EQ(preset.engines[0].patterns[15].name, std::string("16"));

    const std::string text = EncodePresetJSON(preset);
    PresetDoc decoded;
    OXO_EXPECT(DecodePresetJSON(text, decoded) == DecodeStatus::kSuccess);
    OXO_EXPECT_EQ(EncodePresetJSON(decoded), text); // byte-identical re-encode
    OXO_EXPECT_EQ(decoded.engines[1].kit.pads[15].slot.key, 51);
    OXO_EXPECT_EQ(decoded.engines[0].patterns[3].pads[7].lanes[kLaneVelocity].steps[63], 100);
    OXO_EXPECT_EQ(decoded.engines[0].patterns[3].pads[7].lanes[kLaneLength].lastStep, 16);
    OXO_EXPECT(decoded.sequencerOn);
    OXO_EXPECT_EQ(decoded.launchGridSixteenths, 0);
    // Default lanes are omitted: a fresh preset stays small.
    OXO_EXPECT(text.find("\"velocity\"") == std::string::npos);
    OXO_EXPECT(text.find("\"gate\"") == std::string::npos);
}

OXO_TEST(LanesEncodeSparselyAndPadWithDefaults) {
    PresetDoc preset = MakeDefaultPreset();
    PadLanesDoc &pad = preset.engines[0].patterns[0].pads[2];
    pad.lanes[kLaneGate].steps[3] = 1;
    pad.lanes[kLaneGate].lastStep = 32;
    pad.lanes[kLaneVelocity].steps[0] = 127; // value 100 = default elsewhere
    pad.lanes[kLanePitch].lastStep = 8;      // last step alone makes a lane non-default
    pad.lanes[kLaneLoop].steps[1] = -40;
    pad.lanes[kLanePosition].steps[2] = 7;
    pad.lanes[kLaneHpf].smooth = 45; // smooth alone makes a lane non-default
    pad.lanes[kLaneShift].steps[4] = -45;
    pad.lanes[kLaneRepeats].steps[2] = 4; // value 1 = default elsewhere
    pad.lanes[kLaneRepeats].steps[5] = 9; // sanitized on decode -> 4

    const nlohmann::json j = EncodePreset(preset);
    const nlohmann::json &padJson = j["engines"][0]["patterns"][0]["pads"][2];
    OXO_EXPECT_EQ((int)padJson["gate"]["steps"].size(), 4);
    OXO_EXPECT_EQ(padJson["gate"]["last_step"].get<int>(), 32);
    OXO_EXPECT_EQ((int)padJson["velocity"]["steps"].size(), 1);
    OXO_EXPECT_EQ((int)padJson["pitch"]["steps"].size(), 0);
    OXO_EXPECT_EQ(padJson["pitch"]["last_step"].get<int>(), 8);
    OXO_EXPECT(!padJson.contains("length"));
    OXO_EXPECT_EQ((int)padJson["loop"]["steps"].size(), 2);
    OXO_EXPECT_EQ((int)padJson["position"]["steps"].size(), 3);
    OXO_EXPECT(!padJson.contains("start")); // an unused modulation lane costs nothing
    OXO_EXPECT_EQ(padJson["hpf"]["smooth"].get<int>(), 45);
    OXO_EXPECT(!padJson["loop"].contains("smooth"));
    OXO_EXPECT_EQ((int)padJson["shift"]["steps"].size(), 5);
    OXO_EXPECT_EQ((int)padJson["repeats"]["steps"].size(), 6);
    OXO_EXPECT_EQ(padJson["repeats"]["steps"][0].get<int>(), 1);
    OXO_EXPECT_EQ((int)j["engines"][0]["patterns"][0]["pads"][3].size(), 0); // untouched pad = {}

    PresetDoc decoded;
    OXO_EXPECT(DecodePreset(j, decoded) == DecodeStatus::kSuccess);
    const PadLanesDoc &back = decoded.engines[0].patterns[0].pads[2];
    OXO_EXPECT_EQ(back.lanes[kLaneGate].steps[3], 1);
    OXO_EXPECT_EQ(back.lanes[kLaneGate].steps[4], 0);
    OXO_EXPECT_EQ(back.lanes[kLaneGate].lastStep, 32);
    OXO_EXPECT_EQ(back.lanes[kLaneVelocity].steps[0], 127);
    OXO_EXPECT_EQ(back.lanes[kLaneVelocity].steps[1], 100); // padded with the default
    OXO_EXPECT_EQ(back.lanes[kLaneLoop].steps[1], -40);
    OXO_EXPECT_EQ(back.lanes[kLanePosition].steps[2], 7);
    OXO_EXPECT_EQ(back.lanes[kLaneHpf].smooth, 45);
    OXO_EXPECT_EQ(back.lanes[kLaneShift].steps[4], -45);
    OXO_EXPECT_EQ(back.lanes[kLaneShift].steps[0], 0);
    OXO_EXPECT_EQ(back.lanes[kLaneRepeats].steps[2], 4);
    OXO_EXPECT_EQ(back.lanes[kLaneRepeats].steps[5], 4);
    OXO_EXPECT_EQ(back.lanes[kLaneRepeats].steps[9], 1); // padded with the default
}

OXO_TEST(DecodeGatesOnFormatAndVersionAndSanitizes) {
    PresetDoc preset;
    OXO_EXPECT(DecodePresetJSON("not json", preset) == DecodeStatus::kMalformed);
    OXO_EXPECT(DecodePresetJSON("[1, 2]", preset) == DecodeStatus::kMalformed);
    OXO_EXPECT(DecodePresetJSON("{\"slots\": []}", preset) == DecodeStatus::kWrongKind);
    OXO_EXPECT(DecodePresetJSON("{\"format\": \"oxo_drums_kit\", \"version\": 1}", preset) == DecodeStatus::kWrongKind);
    OXO_EXPECT(DecodePresetJSON("{\"format\": \"oxo_drums_preset\", \"version\": 2}", preset) == DecodeStatus::kUnsupportedVersion);

    // Minimal valid document = the default preset with overrides, clamped.
    const std::string text =
        "{\"format\": \"oxo_drums_preset\", \"version\": 1, \"name\": \"X\", \"swing\": 99,"
        " \"launch_grid\": -4, \"selected_engine\": 9,"
        " \"engines\": [{\"midi_channel\": 40, \"current_pattern\": 77,"
        "   \"patterns\": [{\"pads\": [{\"gate\": {\"steps\": [1, 500], \"last_step\": 900},"
        "                              \"velocity\": {\"steps\": [300]}}]}]}]}";
    OXO_EXPECT(DecodePresetJSON(text, preset) == DecodeStatus::kSuccess);
    OXO_EXPECT_EQ(preset.name, std::string("X"));
    OXO_EXPECT_EQ(preset.swingPercent, 75);
    OXO_EXPECT_EQ(preset.launchGridSixteenths, 0);
    OXO_EXPECT_EQ(preset.selectedEngine, kEngineCount - 1);
    OXO_EXPECT_EQ(preset.engines[0].midiChannel, 16);
    OXO_EXPECT_EQ(preset.engines[0].currentPattern, 15);
    OXO_EXPECT_EQ(preset.engines[0].patterns[0].pads[0].lanes[kLaneGate].steps[1], kStepCount); // a note length, clamped
    OXO_EXPECT_EQ(preset.engines[0].patterns[0].pads[0].lanes[kLaneGate].lastStep, kStepCount);
    OXO_EXPECT_EQ(preset.engines[0].patterns[0].pads[0].lanes[kLaneVelocity].steps[0], 127);
    // Everything not in the file is the default.
    OXO_EXPECT_EQ(preset.engines[1].midiChannel, 2);
    OXO_EXPECT_EQ(preset.engines[0].kit.pads[0].slot.key, 36);
    OXO_EXPECT_EQ(preset.engines[0].patterns[1].name, std::string("2"));

    // Scenes default to "engine e plays pattern 1" with Sample's names.
    OXO_EXPECT_EQ(preset.scenes[7].name, std::string("Scene 8"));
    OXO_EXPECT_EQ(preset.scenes[3].patterns[2], 0);
    OXO_EXPECT_EQ(preset.sceneLaunchGridSixteenths, 16);
    OXO_EXPECT_EQ(preset.selectedScene, 0);

    OXO_EXPECT(DocumentKindOf(*ParseDocument(text)) == DocumentKind::kPreset);
    OXO_EXPECT(DocumentKindOf(*ParseDocument("{\"format\": \"oxo_drums_pad\"}")) == DocumentKind::kPad);
    OXO_EXPECT(DocumentKindOf(*ParseDocument("{\"format\": \"oxo_drums_kit\"}")) == DocumentKind::kKit);
    OXO_EXPECT(DocumentKindOf(*ParseDocument("{\"x\": 1}")) == DocumentKind::kUnknown);
}

OXO_TEST(ScenesRoundTripAndClamp) {
    PresetDoc preset = MakeDefaultPreset();
    preset.scenes[2].name = "Drop";
    preset.scenes[2].patterns = {3, 0, 15, 7};
    preset.selectedScene = 2;
    preset.sceneLaunchGridSixteenths = 4;
    PresetDoc decoded;
    OXO_EXPECT(DecodePresetJSON(EncodePresetJSON(preset), decoded) == DecodeStatus::kSuccess);
    OXO_EXPECT_EQ(decoded.scenes[2].name, std::string("Drop"));
    OXO_EXPECT_EQ(decoded.scenes[2].patterns[2], 15);
    OXO_EXPECT_EQ(decoded.scenes[2].patterns[3], 7);
    OXO_EXPECT_EQ(decoded.selectedScene, 2);
    OXO_EXPECT_EQ(decoded.sceneLaunchGridSixteenths, 4);
    OXO_EXPECT_EQ(decoded.scenes[0].name, std::string("Scene 1"));

    // Sparse / out-of-range scenes: padded with defaults, clamped.
    const std::string text =
        "{\"format\": \"oxo_drums_preset\", \"version\": 1, \"selected_scene\": 40, \"scene_launch_grid\": 99,"
        " \"scenes\": [{\"name\": \"A\", \"patterns\": [99, -1]}]}";
    OXO_EXPECT(DecodePresetJSON(text, decoded) == DecodeStatus::kSuccess);
    OXO_EXPECT_EQ(decoded.selectedScene, kSceneCount - 1);
    OXO_EXPECT_EQ(decoded.sceneLaunchGridSixteenths, 64);
    OXO_EXPECT_EQ(decoded.scenes[0].name, std::string("A"));
    OXO_EXPECT_EQ(decoded.scenes[0].patterns[0], kPatternsPerEngine - 1);
    OXO_EXPECT_EQ(decoded.scenes[0].patterns[1], 0);
    OXO_EXPECT_EQ(decoded.scenes[0].patterns[2], 0);
    OXO_EXPECT_EQ(decoded.scenes[1].name, std::string("Scene 2"));
}

OXO_TEST(PresetCarriesTheSequencerView) {
    PresetDoc preset = MakeDefaultPreset();
    OXO_EXPECT(preset.sequencerZoom == kSequencerZoomDefault);
    OXO_EXPECT(preset.sequencerCenter == kSequencerCenterDefault);
    preset.sequencerZoom = 2.0;
    preset.sequencerCenter = 40.0;
    PresetDoc decoded;
    OXO_EXPECT(DecodePresetJSON(EncodePresetJSON(preset), decoded) == DecodeStatus::kSuccess);
    OXO_EXPECT(decoded.sequencerZoom == 2.0);
    OXO_EXPECT(decoded.sequencerCenter == 40.0);

    // Missing = the default view; out of range = clamped, the centre kept
    // inside the pattern for the clamped zoom.
    OXO_EXPECT(DecodePresetJSON("{\"format\": \"oxo_drums_preset\", \"version\": 1}", decoded) == DecodeStatus::kSuccess);
    OXO_EXPECT(decoded.sequencerZoom == kSequencerZoomDefault);
    OXO_EXPECT(decoded.sequencerCenter == kSequencerCenterDefault);
    OXO_EXPECT(DecodePresetJSON("{\"format\": \"oxo_drums_preset\", \"version\": 1,"
                                " \"sequencer_zoom\": 99, \"sequencer_center\": 0}", decoded) == DecodeStatus::kSuccess);
    OXO_EXPECT(decoded.sequencerZoom == kSequencerZoomMax);
    OXO_EXPECT(decoded.sequencerCenter == 4.0);
    OXO_EXPECT(DecodePresetJSON("{\"format\": \"oxo_drums_preset\", \"version\": 1,"
                                " \"sequencer_zoom\": 0.25, \"sequencer_center\": 50}", decoded) == DecodeStatus::kSuccess);
    OXO_EXPECT(decoded.sequencerZoom == 1.0);
    OXO_EXPECT(decoded.sequencerCenter == 64.0);

    // The FILE's zoom = 64 / visible steps whatever kStepCount: 4 = 16 steps
    // (a 64-step-era file keeps its view), written back the same.
    OXO_EXPECT(DecodePresetJSON("{\"format\": \"oxo_drums_preset\", \"version\": 1,"
                                " \"sequencer_zoom\": 4, \"sequencer_center\": 8}", decoded) == DecodeStatus::kSuccess);
    OXO_EXPECT(kStepCount / decoded.sequencerZoom == 16.0);
    OXO_EXPECT(decoded.sequencerZoom == kSequencerZoomDefault);
    OXO_EXPECT(EncodePreset(decoded)["sequencer_zoom"].get<double>() == 4.0);
}

OXO_TEST(PadAndKitFilesCarryTheSlotAndItsAudio) {
    std::vector<float> click = {0.0f, 0.5f, -0.5f, 0.25f};
    PadDoc pad = MakeDefaultPad(4);
    pad.name = "Snare";
    pad.slot.key = 40;
    pad.slot.chokeGroup = 2;
    pad.slot.filterBypass = false;
    pad.slot.filterLpf = 400;
    pad.slot.displayFileName = "snare.wav";
    pad.slot.sampleData = oxo::sampler::SampleWaveCodec::WavData(click, 48000, 1);
    pad.slot.sampleLengthSmpl = 4;
    pad.slot.sampleEndSmpl = 4;

    const nlohmann::json j = EncodePad(pad);
    OXO_EXPECT_EQ(j["format"].get<std::string>(), std::string(kPadFormat));
    OXO_EXPECT_EQ(j["slot"]["choke_group"].get<int>(), 2);
    PadDoc back;
    OXO_EXPECT(DecodePad(j, back) == DecodeStatus::kSuccess);
    OXO_EXPECT_EQ(back.name, std::string("Snare"));
    OXO_EXPECT_EQ(back.slot.key, 40);
    OXO_EXPECT_EQ(back.slot.chokeGroup, 2);
    OXO_EXPECT_EQ(back.slot.filterLpf, 400);
    OXO_EXPECT(!back.slot.filterBypass);
    OXO_EXPECT(back.slot.sampleData == pad.slot.sampleData);
    auto decoded = oxo::sampler::SampleWaveCodec::Decode(back.slot.sampleData.data(), back.slot.sampleData.size());
    OXO_EXPECT(decoded.has_value());
    OXO_EXPECT_EQ(decoded->sampleRate, 48000);
    OXO_EXPECT_NEAR(decoded->samples[1], 0.5f, 1e-7);
    // A pad file is not a kit file.
    KitDoc kit;
    OXO_EXPECT(DecodeKit(j, kit) == DecodeStatus::kWrongKind);

    // An Oxo Simple preset (.oxs) IS a pad: same shape, Simple's tag, audio
    // embedded; its session keys are ignored. A newer Simple version is refused.
    nlohmann::json simple = j;
    simple["format"] = kSimplePresetFormat;
    simple["master_output_db"] = -6;
    OXO_EXPECT(DocumentKindOf(simple) == DocumentKind::kPad);
    PadDoc fromSimple;
    OXO_EXPECT(DecodePad(simple, fromSimple) == DecodeStatus::kSuccess);
    OXO_EXPECT_EQ(fromSimple.name, std::string("Snare"));
    OXO_EXPECT(fromSimple.slot.sampleData == pad.slot.sampleData);
    simple["version"] = 2;
    OXO_EXPECT(DecodePad(simple, fromSimple) == DecodeStatus::kUnsupportedVersion);

    KitDoc source = MakeDefaultKit();
    source.name = "909";
    source.pads[4] = pad;
    const nlohmann::json kitJson = EncodeKit(source);
    OXO_EXPECT(DecodeKit(kitJson, kit) == DecodeStatus::kSuccess);
    OXO_EXPECT_EQ(kit.name, std::string("909"));
    OXO_EXPECT_EQ(kit.pads[4].name, std::string("Snare"));
    OXO_EXPECT_EQ(kit.pads[4].slot.key, 40);
    OXO_EXPECT_EQ(kit.pads[5].name, std::string("Pad 6"));
    OXO_EXPECT_EQ(kit.pads[5].slot.key, 41);
}

// The pads are read IN PLACE (no copy of their audio at each mixer edit):
// the buffer equals the one of a SamplePresetDoc holding copies of them.
OXO_TEST(BuildConfigBufferMatchesTheCopiedSlotsEncoding) {
    PresetDoc preset = MakeDefaultPreset();
    preset.masterOutputDb = -3;
    preset.engines[2].kit.fx.sends[4][1] = 37;
    for (int engine = 0; engine < kEngineCount; ++engine) {
        for (int pad = 0; pad < kPadsPerEngine; ++pad) {
            auto &slot = preset.engines[(std::size_t)engine].kit.pads[(std::size_t)pad].slot;
            slot.outputLevel = (engine * 16 + pad) % 101;
            slot.coarse = pad - 8;
            slot.sampleData.assign(16, 1);
            slot.sampleLayers.resize(2);
        }
    }
    oxo::sampler::SamplePresetDoc copied;
    copied.mode = oxo::sampler::kVoiceModeSingle;
    copied.masterOutputDb = preset.masterOutputDb;
    for (int engine = 0; engine < kEngineCount; ++engine) {
        const EngineDoc &engineDoc = preset.engines[(std::size_t)engine];
        copied.engineChannel[(std::size_t)engine] = engineDoc.midiChannel;
        copied.engineMute[(std::size_t)engine] = engineDoc.mute;
        copied.engineSolo[(std::size_t)engine] = engineDoc.solo;
        copied.engineLevelDb[(std::size_t)engine] = engineDoc.levelDb;
        copied.engineOutput[(std::size_t)engine] = engineDoc.output;
        copied.engineEq[(std::size_t)engine] = engineDoc.eq;
        copied.engineFx[(std::size_t)engine] = engineDoc.kit.fx;
        for (int pad = 0; pad < kPadsPerEngine; ++pad) {
            copied.slots[(std::size_t)oxo::sampler::SlotIndexFor(engine, pad)] = engineDoc.kit.pads[(std::size_t)pad].slot;
        }
    }
    OXO_EXPECT(BuildConfigBuffer(preset) == oxo::sampler::EncodeConfigBuffer(copied));
}

OXO_TEST(BuildEngineConfigLaysPadsOutBySlotAndKeepsEngineChannels) {
    PresetDoc preset = MakeDefaultPreset();
    preset.masterOutputDb = -6;
    preset.engines[1].midiChannel = oxo::sampler::kMidiChannelOmni;
    preset.engines[2].midiChannel = 10;
    PadDoc &pad = preset.engines[1].kit.pads[2];
    pad.slot.key = 99;
    pad.slot.chokeGroup = 7;
    pad.slot.outputLevel = 42;
    pad.slot.sampleLengthSmpl = 500;
    pad.slot.sampleEndSmpl = 500;

    const oxo::sampler::EngineConfig config = BuildEngineConfig(preset);
    OXO_EXPECT_EQ(config.voiceMode, (int)oxo::sampler::kVoiceModeSingle);
    OXO_EXPECT_EQ(config.masterOutputDb, -6);
    OXO_EXPECT_EQ(config.engineChannel[0], 1);
    OXO_EXPECT_EQ(config.engineChannel[1], oxo::sampler::kMidiChannelOmni);
    OXO_EXPECT_EQ(config.engineChannel[2], 10);
    const oxo::sampler::SlotConfig &slot = config.slots[oxo::sampler::SlotIndexFor(1, 2)];
    OXO_EXPECT_EQ(slot.key, 99);
    OXO_EXPECT_EQ(slot.chokeGroup, 7);
    OXO_EXPECT_EQ(slot.outputLevel, 42);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 500);
    OXO_EXPECT_EQ(config.slots[oxo::sampler::SlotIndexFor(3, 15)].key, 51);
    OXO_EXPECT_EQ(config.slots[0].chokeGroup, 0);
    // Fresh pads keep the transparency defaults.
    OXO_EXPECT(config.slots[0].filterBypass);
    OXO_EXPECT_EQ(config.slots[0].envSustain, 100);
    OXO_EXPECT_EQ(config.slots[0].outputLevel, 100);
}

OXO_TEST(EngineDocumentRoundTripsOneEngine) {
    PresetDoc preset = MakeDefaultPreset();
    EngineDoc &engine = preset.engines[2];
    engine.name = "Kicks";
    engine.mute = true;
    engine.currentPattern = 5;
    engine.kit.pads[3].name = "BD";
    engine.kit.pads[3].slot.outputLevel = 42;
    engine.patterns[5].pads[3].lanes[kLaneGate].steps[0] = 1;
    const nlohmann::json j = EncodeEngineDocument(engine);
    OXO_EXPECT_EQ(j["format"].get<std::string>(), std::string(kEngineFormat));
    OXO_EXPECT(DocumentKindOf(j) == DocumentKind::kEngine);
    EngineDoc decoded;
    OXO_EXPECT(DecodeEngineDocument(j, decoded, 3) == DecodeStatus::kSuccess);
    OXO_EXPECT_EQ(decoded.name, std::string("Kicks"));
    OXO_EXPECT(decoded.mute && !decoded.solo);
    OXO_EXPECT_EQ(decoded.currentPattern, 5);
    OXO_EXPECT_EQ(decoded.kit.pads[3].name, std::string("BD"));
    OXO_EXPECT_EQ(decoded.kit.pads[3].slot.outputLevel, 42);
    OXO_EXPECT_EQ((int)decoded.patterns.size(), kPatternsPerEngine);
    OXO_EXPECT_EQ(decoded.patterns[5].pads[3].lanes[kLaneGate].steps[0], 1);
    // The wrong kind is refused; a sparse engine falls back to index defaults.
    OXO_EXPECT(DecodeEngineDocument(EncodePad(engine.kit.pads[3]), decoded, 0) == DecodeStatus::kWrongKind);
    nlohmann::json sparse = {{"format", kEngineFormat}, {"version", 1}};
    OXO_EXPECT(DecodeEngineDocument(sparse, decoded, 3) == DecodeStatus::kSuccess);
    OXO_EXPECT_EQ(decoded.name, std::string("Track 4"));
    OXO_EXPECT_EQ(decoded.midiChannel, 4);
    // The TRACK tag (the UI's name for an engine); the old engine tag is gone.
    OXO_EXPECT_EQ(std::string(kEngineFormat), std::string("oxo_drums_track"));
    nlohmann::json old = j;
    old["format"] = "oxo_drums_engine";
    OXO_EXPECT(DocumentKindOf(old) == DocumentKind::kUnknown);
    OXO_EXPECT(DecodeEngineDocument(old, decoded, 0) == DecodeStatus::kWrongKind);
}

OXO_TEST(EngineDocumentCarriesTheSwing) {
    const EngineDoc engine = MakeDefaultPreset().engines[0];
    // Unknown (a Geist export, an older file) = no key, -1 on read.
    const nlohmann::json unknown = EncodeEngineDocument(engine);
    OXO_EXPECT(!unknown.contains("swing"));
    OXO_EXPECT_EQ(TrackSwing(unknown), -1);
    // OFF is a groove like any other: written, read back as 50.
    const nlohmann::json off = EncodeEngineDocument(engine, {}, 50);
    OXO_EXPECT_EQ(off["swing"].get<int>(), 50);
    OXO_EXPECT_EQ(TrackSwing(off), 50);
    const nlohmann::json on = EncodeEngineDocument(engine, {}, 62);
    OXO_EXPECT_EQ(on["swing"].get<int>(), 62);
    OXO_EXPECT_EQ(TrackSwing(on), 62);
    EngineDoc decoded;
    OXO_EXPECT(DecodeEngineDocument(on, decoded, 0) == DecodeStatus::kSuccess);
    // Clamped both ways.
    OXO_EXPECT_EQ(TrackSwing(EncodeEngineDocument(engine, {}, 90)), 75);
    nlohmann::json low = on;
    low["swing"] = 10;
    OXO_EXPECT_EQ(TrackSwing(low), 50);
}

OXO_TEST(SequencerClipboardsRoundTripPatternAndPadEvents) {
    PatternDoc pattern = MakeDefaultPattern(4);
    pattern.name = "Groove";
    pattern.resolution = 8;
    pattern.direction = 1;
    pattern.pads[2].lanes[kLaneGate].steps[3] = 2;
    pattern.pads[2].lanes[kLaneVelocity].steps[3] = 90;
    pattern.pads[2].lanes[kLaneVelocity].lastStep = 12;
    pattern.pads[9].lanes[kLaneModFirst].smooth = 40;
    const nlohmann::json pj = EncodePatternDocument(pattern);
    OXO_EXPECT_EQ(pj["format"].get<std::string>(), std::string(kPatternFormat));
    OXO_EXPECT(DocumentKindOf(pj) == DocumentKind::kUnknown); // never loads as a document
    PatternDoc decoded;
    OXO_EXPECT(DecodePatternDocument(pj, decoded, 0) == DecodeStatus::kSuccess);
    OXO_EXPECT_EQ(decoded.name, std::string("Groove"));
    OXO_EXPECT_EQ(decoded.resolution, 8);
    OXO_EXPECT_EQ(decoded.direction, 1);
    OXO_EXPECT_EQ((int)decoded.pads.size(), kPadsPerEngine);
    OXO_EXPECT_EQ(decoded.pads[2].lanes[kLaneGate].steps[3], 2);
    OXO_EXPECT_EQ(decoded.pads[2].lanes[kLaneVelocity].steps[3], 90);
    OXO_EXPECT_EQ(decoded.pads[2].lanes[kLaneVelocity].lastStep, 12);
    OXO_EXPECT_EQ(decoded.pads[9].lanes[kLaneModFirst].smooth, 40);

    PadEventsDoc copied;
    copied.lanes = pattern.pads[2];
    const nlohmann::json sj = EncodePadEventsDocument({copied});
    OXO_EXPECT_EQ(sj["format"].get<std::string>(), std::string(kPadEventsFormat));
    OXO_EXPECT(DocumentKindOf(sj) == DocumentKind::kUnknown);
    OXO_EXPECT(!sj["events"][0].contains("pattern")); // relative: the shown pattern
    std::vector<PadEventsDoc> events;
    OXO_EXPECT(DecodePadEventsDocument(sj, events) == DecodeStatus::kSuccess);
    OXO_EXPECT_EQ((int)events.size(), 1);
    OXO_EXPECT_EQ(events[0].pattern, -1);
    OXO_EXPECT_EQ(events[0].lanes.lanes[kLaneGate].steps[3], 2);
    OXO_EXPECT_EQ(events[0].lanes.lanes[kLaneVelocity].steps[3], 90);
    OXO_EXPECT_EQ(events[0].lanes.lanes[kLaneVelocity].lastStep, 12);
    // Out-of-range values are clamped; the kinds never cross; newer = refused.
    nlohmann::json wild = sj;
    wild["events"][0]["lanes"]["velocity"]["steps"][0] = 999;
    OXO_EXPECT(DecodePadEventsDocument(wild, events) == DecodeStatus::kSuccess);
    OXO_EXPECT_EQ(events[0].lanes.lanes[kLaneVelocity].steps[0], 127);
    nlohmann::json none = sj;
    none["events"] = nlohmann::json::array();
    OXO_EXPECT(DecodePadEventsDocument(none, events) == DecodeStatus::kMalformed);
    OXO_EXPECT(DecodePadEventsDocument(pj, events) == DecodeStatus::kWrongKind);
    OXO_EXPECT(DecodePatternDocument(sj, decoded, 0) == DecodeStatus::kWrongKind);
    nlohmann::json newer = pj;
    newer["version"] = kDocumentVersion + 1;
    OXO_EXPECT(DecodePatternDocument(newer, decoded, 0) == DecodeStatus::kUnsupportedVersion);
}

OXO_TEST(PadClipboardCarriesTheMixerSends) {
    EngineDoc engine = MakeDefaultEngine(0);
    engine.kit.fx.sends[5][oxo::sampler::kFxReverb] = 31;
    engine.kit.fx.sends[5][oxo::sampler::kFxPhaser] = 100;
    nlohmann::json j = EncodePad(engine.kit.pads[5]);
    OXO_EXPECT(!PadDocumentSends(j).has_value()); // a pad file has none
    AddPadSends(j, engine.kit.fx.sends[5]);
    OXO_EXPECT(DocumentKindOf(j) == DocumentKind::kPad);
    PadDoc pad;
    OXO_EXPECT(DecodePad(j, pad) == DecodeStatus::kSuccess);
    std::optional<PadSends> sends = PadDocumentSends(j);
    OXO_EXPECT(sends.has_value());
    OXO_EXPECT_EQ((*sends)[oxo::sampler::kFxDelay], 0);
    OXO_EXPECT_EQ((*sends)[oxo::sampler::kFxReverb], 31);
    OXO_EXPECT_EQ((*sends)[oxo::sampler::kFxPhaser], 100);
    // Tolerant: short / junk entries = 0, out of range clamped.
    j["sends"] = nlohmann::json::array({250, "x"});
    sends = PadDocumentSends(j);
    OXO_EXPECT(sends.has_value());
    OXO_EXPECT_EQ((*sends)[0], 100);
    OXO_EXPECT_EQ((*sends)[1], 0);
    OXO_EXPECT_EQ((*sends)[2], 0);
    j["sends"] = 12;
    OXO_EXPECT(!PadDocumentSends(j).has_value());
}

OXO_TEST(PadWithEventsCarriesTheLanesOfOnePattern) {
    EngineDoc engine = MakeDefaultEngine(0);
    engine.kit.pads[5].name = "SD";
    LaneDoc &gate = engine.patterns[3].pads[5].lanes[kLaneGate];
    gate.steps[8] = 3;
    gate.lastStep = 12;
    engine.patterns[3].pads[5].lanes[kLaneVelocity].lastStep = 7;
    nlohmann::json j = EncodePad(engine.kit.pads[5]);
    OXO_EXPECT(!PadDocumentEvents(j).has_value()); // a plain pad has none
    PadEventsDoc copied;
    copied.lanes = engine.patterns[3].pads[5];
    AddPadEvents(j, {copied});
    OXO_EXPECT(DocumentKindOf(j) == DocumentKind::kPad); // still a pad document
    PadDoc pad;
    OXO_EXPECT(DecodePad(j, pad) == DecodeStatus::kSuccess);
    OXO_EXPECT_EQ(pad.name, std::string("SD"));
    const std::optional<std::vector<PadEventsDoc>> events = PadDocumentEvents(j);
    OXO_EXPECT(events.has_value());
    OXO_EXPECT_EQ((int)events->size(), 1);
    OXO_EXPECT_EQ((*events)[0].lanes.lanes[kLaneGate].steps[8], 3);
    OXO_EXPECT_EQ((*events)[0].lanes.lanes[kLaneGate].lastStep, 12);
    OXO_EXPECT_EQ((*events)[0].lanes.lanes[kLaneVelocity].lastStep, 7);
    // All-default lanes still carry (an empty `lanes`): they CLEAR the destination's.
    AddPadEvents(j, {PadEventsDoc{}});
    OXO_EXPECT(PadDocumentEvents(j).has_value());
    // Not an array / empty: no events.
    j["events"] = nlohmann::json::object();
    OXO_EXPECT(!PadDocumentEvents(j).has_value());
    j["events"] = nlohmann::json::array();
    OXO_EXPECT(!PadDocumentEvents(j).has_value());
}

OXO_TEST(PadEventsPasteRelativeIntoTheShownPatternAbsoluteByIndex) {
    EngineDoc source = MakeDefaultEngine(0);
    source.patterns[2].pads[3].lanes[kLaneGate].steps[0] = 1;
    source.patterns[2].pads[3].lanes[kLaneGate].lastStep = 12;
    source.patterns[9].pads[3].lanes[kLaneGate].steps[4] = 2;
    // Relative (today's copies): the source's shown pattern 3 -> the destination's shown 6.
    PadEventsDoc relative;
    relative.lanes = source.patterns[2].pads[3];
    EngineDoc target = MakeDefaultEngine(1);
    target.patterns[5].pads[7].lanes[kLaneGate].lastStep = 32;
    target.patterns[0].pads[7].lanes[kLaneGate].steps[1] = 1;
    std::optional<std::vector<PadEventsDoc>> decoded = DecodePadEvents(EncodePadEvents({relative}));
    OXO_EXPECT(decoded.has_value());
    OXO_EXPECT(PadEventsPatterns(*decoded, 5) == std::vector<int>{5});
    OXO_EXPECT(ApplyPadEvents(target, 7, *decoded, 5));
    OXO_EXPECT_EQ(target.patterns[5].pads[7].lanes[kLaneGate].steps[0], 1);
    OXO_EXPECT_EQ(target.patterns[5].pads[7].lanes[kLaneGate].lastStep, 12);
    OXO_EXPECT_EQ(target.patterns[0].pads[7].lanes[kLaneGate].steps[1], 1); // untouched
    OXO_EXPECT(!ApplyPadEvents(target, 7, *decoded, 5));                     // same again: no change
    // Absolute (a future "all patterns" copy): by index, whatever is shown.
    std::vector<PadEventsDoc> all;
    for (int p = 0; p < kPatternsPerEngine; ++p) {
        PadEventsDoc entry;
        entry.pattern = p;
        entry.lanes = source.patterns[(std::size_t)p].pads[3];
        all.push_back(entry);
    }
    decoded = DecodePadEvents(EncodePadEvents(all));
    OXO_EXPECT(decoded.has_value());
    OXO_EXPECT_EQ((int)decoded->size(), kPatternsPerEngine);
    OXO_EXPECT_EQ((int)PadEventsPatterns(*decoded, 5).size(), kPatternsPerEngine);
    EngineDoc byIndex = MakeDefaultEngine(1);
    OXO_EXPECT(ApplyPadEvents(byIndex, 7, *decoded, 5));
    OXO_EXPECT_EQ(byIndex.patterns[2].pads[7].lanes[kLaneGate].steps[0], 1);
    OXO_EXPECT_EQ(byIndex.patterns[9].pads[7].lanes[kLaneGate].steps[4], 2);
    OXO_EXPECT_EQ(byIndex.patterns[5].pads[7].lanes[kLaneGate].steps[0], 0);
}

OXO_TEST(PresetTrackListNamesTracksAndFlagsEmptyOnes) {
    PresetDoc preset = MakeDefaultPreset();
    preset.engines[0].name = "Kick Funk";
    preset.engines[1].kit.pads[2].slot.samplePath = "/samples/hat.wav"; // a sample, no steps
    preset.engines[3].patterns[7].pads[0].lanes[kLaneGate].steps[12] = 1; // steps, no sample
    const nlohmann::json list = PresetTrackList(EncodePreset(preset));
    OXO_EXPECT_EQ((int)list.size(), kEngineCount);
    OXO_EXPECT_EQ(list[0]["name"].get<std::string>(), std::string("Kick Funk"));
    OXO_EXPECT(list[0]["empty"].get<bool>());
    OXO_EXPECT(!list[1]["empty"].get<bool>());
    OXO_EXPECT_EQ(list[2]["name"].get<std::string>(), std::string("Track 3"));
    OXO_EXPECT(list[2]["empty"].get<bool>());
    OXO_EXPECT(!list[3]["empty"].get<bool>());
    // Not a preset: no tracks.
    OXO_EXPECT(PresetTrackList(EncodeEngineDocument(preset.engines[0])).empty());
    OXO_EXPECT(PresetTrackList(nlohmann::json::object()).empty());
}

// The TRACK EQ: Simple's slot `eq` object under the engine, omitted while
// fresh, sanitized on decode, carried to EngineConfig::engineEq.
OXO_TEST(TrackEqRoundTripsAndReachesTheConfig) {
    PresetDoc preset = MakeDefaultPreset();
    OXO_EXPECT(!EncodePreset(preset)["engines"][0].contains("eq"));
    oxo::sampler::EqConfig &eq = preset.engines[2].eq;
    eq.on = true;
    eq.gainDeciDb = -35;
    eq.lfoDepth = 40;
    eq.bands[1] = {true, 12345, 61, 2500};
    eq.bands[3].gainDeciDb = 999; // clamped to +20 dB on decode
    PresetDoc decoded;
    OXO_EXPECT(DecodePresetJSON(EncodePresetJSON(preset), decoded) == DecodeStatus::kSuccess);
    const oxo::sampler::EqConfig &back = decoded.engines[2].eq;
    OXO_EXPECT(back.on);
    OXO_EXPECT_EQ(back.gainDeciDb, -35);
    OXO_EXPECT_EQ(back.lfoDepth, 40);
    OXO_EXPECT(back.bands[1] == (oxo::sampler::EqBandConfig{true, 12345, 61, 2500}));
    OXO_EXPECT_EQ(back.bands[3].gainDeciDb, oxo::sampler::kEqGainMaxDeciDb);
    OXO_EXPECT(decoded.engines[0].eq == oxo::sampler::EqConfig{});
    const oxo::sampler::EngineConfig config = BuildEngineConfig(decoded);
    OXO_EXPECT(config.engineEq[2] == back);
    OXO_EXPECT(config.engineEq[1] == oxo::sampler::EqConfig{});
    // A track file carries it too.
    EngineDoc engine;
    OXO_EXPECT(DecodeEngineDocument(EncodeEngineDocument(decoded.engines[2]), engine) == DecodeStatus::kSuccess);
    OXO_EXPECT(engine.eq == back);
}

// The kit's SEND EFFECTS: `fx` under the kit, omitted while fresh, clamped
// on decode, carried by kit / track / preset files and into EngineConfig.
OXO_TEST(KitFxRoundTripsAndReachesTheConfig) {
    PresetDoc preset = MakeDefaultPreset();
    OXO_EXPECT(!EncodePreset(preset)["engines"][0]["kit"].contains("fx"));
    oxo::sampler::KitFxConfig &fx = preset.engines[1].kit.fx;
    fx.sends[3][oxo::sampler::kFxReverb] = 70;
    fx.sends[15][oxo::sampler::kFxPhaser] = 101; // clamped to 100
    fx.params[oxo::sampler::kFxDelay][oxo::sampler::kDelayTimeMs] = 777;
    fx.params[oxo::sampler::kFxPhaser][oxo::sampler::kPhaserStages] = 9; // clamped to 6
    fx.params[oxo::sampler::kFxReverb][oxo::sampler::kFxParamSendTo + oxo::sampler::kFxPhaser] = 33;
    fx.params[oxo::sampler::kFxPhaser][oxo::sampler::kFxParamMute] = 1;
    fx.delayEq.on = true;
    fx.delayEq.bands[3] = {true, 52000, -90, 707};
    fx.delayEq.lowCutOn = true;
    const nlohmann::json kitJson = EncodePreset(preset)["engines"][1]["kit"];
    OXO_EXPECT(kitJson["fx"]["delay"].contains("eq"));
    OXO_EXPECT(!kitJson["fx"]["reverb"].contains("eq"));
    OXO_EXPECT(kitJson.contains("fx"));
    OXO_EXPECT_EQ(kitJson["fx"]["delay"]["time_ms"].get<int>(), 777);
    OXO_EXPECT_EQ(kitJson["fx"]["reverb"]["to_phaser"].get<int>(), 33);
    OXO_EXPECT_EQ(kitJson["fx"]["phaser"]["mute"].get<int>(), 1);
    OXO_EXPECT(!kitJson["fx"]["reverb"].contains(""));
    PresetDoc decoded;
    OXO_EXPECT(DecodePresetJSON(EncodePresetJSON(preset), decoded) == DecodeStatus::kSuccess);
    const oxo::sampler::KitFxConfig &back = decoded.engines[1].kit.fx;
    OXO_EXPECT_EQ(back.sends[3][oxo::sampler::kFxReverb], 70);
    OXO_EXPECT_EQ(back.params[oxo::sampler::kFxPhaser][oxo::sampler::kFxParamMute], 1);
    OXO_EXPECT_EQ(back.sends[15][oxo::sampler::kFxPhaser], 100);
    OXO_EXPECT_EQ(back.params[oxo::sampler::kFxDelay][oxo::sampler::kDelayTimeMs], 777);
    OXO_EXPECT_EQ(back.params[oxo::sampler::kFxPhaser][oxo::sampler::kPhaserStages], 6);
    OXO_EXPECT(back.delayEq == fx.delayEq);
    OXO_EXPECT(decoded.engines[0].kit.fx == oxo::sampler::KitFxConfig{});
    const oxo::sampler::EngineConfig config = BuildEngineConfig(decoded);
    OXO_EXPECT(config.engineFx[1] == back);
    OXO_EXPECT(config.engineFx[2] == oxo::sampler::KitFxConfig{});
    // A kit file and a track file carry them.
    KitDoc kit;
    OXO_EXPECT(DecodeKit(EncodeKit(decoded.engines[1].kit), kit) == DecodeStatus::kSuccess);
    OXO_EXPECT(kit.fx == back);
    EngineDoc engine;
    OXO_EXPECT(DecodeEngineDocument(EncodeEngineDocument(decoded.engines[1]), engine) == DecodeStatus::kSuccess);
    OXO_EXPECT(engine.kit.fx == back);
    // A sparse object: missing keys = defaults.
    oxo::sampler::KitFxConfig sparse;
    detail::DecodeKitFx(nlohmann::json::parse(R"({"delay": {"feedback": 12}})"), sparse);
    oxo::sampler::KitFxConfig expected;
    expected.params[oxo::sampler::kFxDelay][oxo::sampler::kDelayFeedback] = 12;
    OXO_EXPECT(sparse == expected);
}

// No track SOLO in the UI: a stored one folds into the others' mutes.
OXO_TEST(EngineMuteRoundTripsAndATrackSoloFoldsIntoMutes) {
    PresetDoc preset = MakeDefaultPreset();
    OXO_EXPECT_EQ((int)preset.engines.size(), 4);
    OXO_EXPECT_EQ(preset.engines[3].name, std::string("Track 4"));
    OXO_EXPECT_EQ(preset.engines[3].midiChannel, 4);
    preset.engines[1].mute = true;
    preset.engines[2].solo = true;
    preset.engines[0].levelDb = -6;
    preset.engines[3].levelDb = 99; // clamped to +12 on decode
    preset.engines[2].output = 5;
    preset.engines[1].output = 42; // clamped to OUT 7 on decode
    PresetDoc decoded;
    OXO_EXPECT(DecodePresetJSON(EncodePresetJSON(preset), decoded) == DecodeStatus::kSuccess);
    OXO_EXPECT_EQ(decoded.engines[2].output, 5);
    OXO_EXPECT_EQ(decoded.engines[1].output, 7);
    OXO_EXPECT_EQ(decoded.engines[0].output, 0);
    OXO_EXPECT_EQ(BuildEngineConfig(decoded).engineOutput[2], 5);
    OXO_EXPECT_EQ(decoded.engines[0].levelDb, -6);
    OXO_EXPECT_EQ(decoded.engines[3].levelDb, kEngineLevelDbMax);
    for (int e = 0; e < kEngineCount; ++e) {
        OXO_EXPECT(!decoded.engines[(std::size_t)e].solo);
        OXO_EXPECT_EQ(decoded.engines[(std::size_t)e].mute, e != 2);
    }
    const oxo::sampler::EngineConfig config = BuildEngineConfig(decoded);
    OXO_EXPECT(config.engineMute[1] && !config.engineMute[2]);
    OXO_EXPECT(!config.engineSolo[2]);
    OXO_EXPECT_EQ(config.engineChannel[3], 4);
    OXO_EXPECT_EQ(config.engineLevelDb[0], -6);
    OXO_EXPECT_EQ(config.engineLevelDb[3], 12);
    // Only the soloed engine's pads are audible.
    OXO_EXPECT(oxo::sampler::SlotAudible(config, oxo::sampler::SlotIndexFor(2, 3)));
    OXO_EXPECT(!oxo::sampler::SlotAudible(config, oxo::sampler::SlotIndexFor(0, 3)));
}

OXO_TEST(BuildPatternSnapshotMapsLanesOntoTheStepsCore) {
    PresetDoc preset = MakeDefaultPreset();
    preset.swingPercent = 60;
    PatternDoc &pattern = preset.engines[0].patterns[2];
    pattern.resolution = 8;
    pattern.direction = oxo::engine::kPatternDirectionBackward;
    PadLanesDoc &pad = pattern.pads[5];
    pad.lanes[kLaneGate].steps[0] = 1;
    pad.lanes[kLaneGate].lastStep = 12;
    pad.lanes[kLaneVelocity].steps[0] = 90;
    pad.lanes[kLaneLength].steps[0] = 30;
    pad.lanes[kLanePitch].steps[0] = -5;
    pad.lanes[kLaneOctave].steps[0] = 1;
    pad.lanes[kLaneProbability].steps[0] = 2;
    pad.lanes[kLaneProbability].lastStep = 3;
    pad.lanes[kLaneShift].steps[0] = -30;
    pad.lanes[kLaneShift].lastStep = 5;
    pad.lanes[kLaneRepeats].steps[0] = 3;
    pad.lanes[kLaneLoop].steps[0] = 40;    // a live offset lane: target 3
    pad.lanes[kLaneLoop].smooth = 30;
    pad.lanes[kLanePosition].steps[0] = 5; // a live slice lane: target 13, wire = slice
    pad.lanes[kLanePosition].lastStep = 4;
    pad.lanes[kLanePosition].smooth = 30;  // not smoothable: dropped
    pad.lanes[kLaneSendC].steps[1] = -20;  // SEND C: target 20
    // START untouched: OFF (controller 0, nothing emitted).
    preset.engines[0].currentPattern = 2;

    const oxo::engine::ConfigSnapshot snapshot = BuildEngineSnapshot(preset, 0);
    OXO_EXPECT_EQ(snapshot.trackCount, 16);
    OXO_EXPECT_EQ(snapshot.swingPercent, 60);
    OXO_EXPECT_EQ(snapshot.notePoolCount, 0);
    const oxo::engine::TrackConfig &track = snapshot.tracks[5];
    OXO_EXPECT_EQ(track.resolution, 8);
    OXO_EXPECT_EQ(track.direction, (int)oxo::engine::kPatternDirectionBackward);
    OXO_EXPECT_EQ(track.stepCount, 12);
    OXO_EXPECT_EQ(track.probabilityStepCount, 3);
    OXO_EXPECT_EQ(track.velocityStepCount, 16);
    OXO_EXPECT_EQ(track.gateSteps[0], 1);
    OXO_EXPECT_EQ(track.gateSteps[1], 0);
    OXO_EXPECT_EQ(track.fixSteps[0], 1);
    OXO_EXPECT_EQ(track.noteStepChordCounts[0], 1);
    OXO_EXPECT_EQ(track.noteStepChordValues[0][0], -5);
    OXO_EXPECT_EQ(track.octaveSteps[0], 1);
    OXO_EXPECT_EQ(track.velocitySteps[0], 90);
    OXO_EXPECT_EQ(track.lengthSteps[0], 30);
    OXO_EXPECT_EQ(track.lengthSteps[1], 75);
    OXO_EXPECT_EQ(track.probabilitySteps[0], 2);
    OXO_EXPECT_EQ(track.shiftSteps[0], -30);
    OXO_EXPECT_EQ(track.shiftStepCount, 5);
    OXO_EXPECT_EQ(track.repeatsSteps[0], 3);
    OXO_EXPECT_EQ(track.repeatsSteps[1], 1);
    OXO_EXPECT_EQ(track.repeatsStepCount, 16);
    const int loopCc = kLaneLoop - kLaneModFirst;
    const int positionCc = kLanePosition - kLaneModFirst;
    const int startCc = kLaneStart - kLaneModFirst;
    OXO_EXPECT_EQ((int)track.ccNumber[loopCc], 3);
    OXO_EXPECT_EQ(track.ccSteps[loopCc][0], 141);
    OXO_EXPECT_EQ(track.ccSteps[loopCc][1], 101); // default 0 on a live lane = centre, not silence
    OXO_EXPECT_EQ((int)track.ccNumber[positionCc], oxo::sampler::SamplerEngine::kControlTargetPositionCode);
    OXO_EXPECT_EQ(track.ccSteps[positionCc][0], 6); // slice 5 -> wire 5
    OXO_EXPECT_EQ(track.ccSteps[positionCc][1], 1); // slice 0 -> wire 0 = the trim's wave, explicit
    OXO_EXPECT_EQ(track.ccStepCount[positionCc], 4);
    OXO_EXPECT_EQ((int)track.ccSmooth[loopCc], 30);
    OXO_EXPECT_EQ((int)track.ccSmooth[positionCc], 0);
    OXO_EXPECT_EQ((int)track.ccNumber[startCc], 0);
    const int sendCc = kLaneSendC - kLaneModFirst;
    OXO_EXPECT_EQ((int)track.ccNumber[sendCc], 20);
    OXO_EXPECT_EQ(track.ccSteps[sendCc][0], 101);
    OXO_EXPECT_EQ(track.ccSteps[sendCc][1], 81);
    OXO_EXPECT_EQ(track.ccSteps[startCc][0], 0);
    OXO_EXPECT(!track.mute);
    OXO_EXPECT_EQ(snapshot.tracks[4].gateSteps[0], 0);
    OXO_EXPECT_NEAR(LaunchGridBeats(preset), 0.0, 1e-12);
    preset.launchGridSixteenths = 16;
    OXO_EXPECT_NEAR(LaunchGridBeats(preset), 4.0, 1e-12);
}

OXO_TEST(PadChordMemoryRoundTripsAndReachesTheSnapshot) {
    PresetDoc preset = MakeDefaultPreset();
    PatternDoc &pattern = preset.engines[0].patterns[0];
    pattern.pads[3].chord = {0, 7, -5};
    const nlohmann::json pj = EncodePatternDocument(pattern);
    OXO_EXPECT(pj["pads"][3].contains("chord"));
    OXO_EXPECT(!pj["pads"][2].contains("chord")); // all zero: omitted
    PatternDoc decoded;
    OXO_EXPECT(DecodePatternDocument(pj, decoded, 0) == DecodeStatus::kSuccess);
    OXO_EXPECT(decoded.pads[3].chord == (std::array<int, kPadChordSlotCount>{0, 7, -5})); // slots keep their place
    OXO_EXPECT(!PadHasChord(decoded.pads[2]));

    nlohmann::json wild = pj;
    wild["pads"][3]["chord"] = nlohmann::json::array({30, -30, "x", 4, 9});
    OXO_EXPECT(DecodePatternDocument(wild, decoded, 0) == DecodeStatus::kSuccess);
    OXO_EXPECT(decoded.pads[3].chord == (std::array<int, kPadChordSlotCount>{12, -12, 0})); // past 3: ignored

    const oxo::engine::ConfigSnapshot snapshot = BuildEngineSnapshot(preset, 0);
    OXO_EXPECT_EQ(snapshot.tracks[3].outputChordCount, 2); // the zeros skipped
    OXO_EXPECT_EQ(snapshot.tracks[3].outputChordIntervals[0], 7);
    OXO_EXPECT_EQ(snapshot.tracks[3].outputChordIntervals[1], -5);
    OXO_EXPECT_EQ(snapshot.tracks[2].outputChordCount, 0);
}

OXO_TEST(NoteLengthsReachTheSnapshotClampedToTheLastStep) {
    PresetDoc preset = MakeDefaultPreset();
    LaneDoc &gate = preset.engines[0].patterns[0].pads[3].lanes[kLaneGate];
    gate.lastStep = 12;
    gate.steps[2] = 4;   // fits: 2..5
    gate.steps[8] = 10;  // past the last step: sounds 8..11 only
    gate.steps[13] = 2;  // past the last step: silent
    const oxo::engine::TrackConfig &track = BuildEngineSnapshot(preset, 0).tracks[3];
    OXO_EXPECT_EQ(track.gateSteps[2], 4);
    OXO_EXPECT_EQ(track.gateSteps[8], 4);
    OXO_EXPECT_EQ(track.gateSteps[13], 0);

    // The length survives the JSON; out-of-range values clamp to 64.
    gate.steps[0] = 64;
    PresetDoc back;
    OXO_EXPECT(DecodePresetJSON(EncodePresetJSON(preset), back) == DecodeStatus::kSuccess);
    OXO_EXPECT_EQ(back.engines[0].patterns[0].pads[3].lanes[kLaneGate].steps[2], 4);
    OXO_EXPECT_EQ(back.engines[0].patterns[0].pads[3].lanes[kLaneGate].steps[0], 64);
}

OXO_TEST(PadPlayModeMapsKeysToLaneValues) {
    // CHROMATIC: PITCH alone up to an octave either side, then OCTAVE.
    const int cases[][3] = {{60, 0, 0}, {59, -1, 0}, {72, 12, 0}, {48, -12, 0}, {73, 1, 1}, {84, 0, 2},
                            {47, -1, -1}, {36, 0, -2}, {108, 12, 3}, {12, -12, -3}, {120, 12, 3}, {0, -12, -3}};
    for (const auto &c : cases) {
        int pitch = 99, octave = 99;
        ChromaticLaneValues(ChromaticSemitones(c[0]), pitch, octave);
        OXO_EXPECT_EQ(pitch, c[1]);
        OXO_EXPECT_EQ(octave, c[2]);
    }
}

OXO_TEST(RecordPlayedNoteWritesTheTakesLanes) {
    PresetDoc preset = MakeDefaultPreset();
    PadLanesDoc &lanes = preset.engines[0].patterns[0].pads[2];
    LaneDoc &gate = lanes.lanes[kLaneGate];
    LaneDoc &pitch = lanes.lanes[kLanePitch];
    LaneDoc &octave = lanes.lanes[kLaneOctave];
    gate.lastStep = 32;

    // Note 60 into unused lanes: nothing (an unused lane costs nothing).
    OXO_EXPECT(!RecordPlayedNote(lanes, 3, kPadPlayChromatic, 0));
    OXO_EXPECT_EQ(pitch.lastStep, 16);

    // A shorter PITCH lane is stretched to the row (cells repeated) before
    // the value lands on the gate cell; OCTAVE stays unused.
    pitch.steps[1] = 5;
    OXO_EXPECT(RecordPlayedNote(lanes, 20, kPadPlayChromatic, 2));
    OXO_EXPECT_EQ(pitch.lastStep, 32);
    OXO_EXPECT_EQ(pitch.steps[17], 5);
    OXO_EXPECT_EQ(pitch.steps[20], 2);
    OXO_EXPECT_EQ(octave.lastStep, 16);
    OXO_EXPECT_EQ(octave.steps[20], 0);

    // Past an octave: OCTAVE comes alive; back to 60 resets both cells.
    OXO_EXPECT(RecordPlayedNote(lanes, 4, kPadPlayChromatic, 13));
    OXO_EXPECT_EQ(pitch.steps[4], 1);
    OXO_EXPECT_EQ(octave.steps[4], 1);
    OXO_EXPECT_EQ(octave.lastStep, 32);
    OXO_EXPECT(RecordPlayedNote(lanes, 4, kPadPlayChromatic, 0));
    OXO_EXPECT_EQ(pitch.steps[4], 0);
    OXO_EXPECT_EQ(octave.steps[4], 0);
    OXO_EXPECT(!RecordPlayedNote(lanes, 4, kPadPlayChromatic, 0));

    // A plain hit writes nothing.
    OXO_EXPECT(!RecordPlayedNote(lanes, 6, kPadPlayOff, 3));
}

OXO_TEST(DocumentDrivesTheInstrumentEndToEnd) {
    // A preset with a click on engine B pad 1, kick pattern on step 0 and
    // 8, played through the document conversions alone.
    std::vector<float> ones(20000, 1.0f); // ends before beat 1, still held after one block
    PresetDoc preset = MakeDefaultPreset();
    PadDoc &pad = preset.engines[1].kit.pads[1];
    pad.slot.sampleData = oxo::sampler::SampleWaveCodec::WavData(ones, 44100, 1);
    pad.slot.sampleLengthSmpl = 20000;
    pad.slot.sampleEndSmpl = 20000;
    pad.slot.oneShot = false;
    pad.slot.envRelease = 0;
    pad.slot.velToLevel = 0;
    PatternDoc &pattern = preset.engines[1].patterns[0];
    pattern.pads[1].lanes[kLaneGate].steps[0] = 1;
    pattern.pads[1].lanes[kLaneGate].steps[8] = 1;

    DrumsPlayEngine engine;
    engine.SetHostSampleRate(44100.0);
    oxo::sampler::EngineConfig config = BuildEngineConfig(preset);
    config.bypassVoiceFilters = true;
    engine.Sampler().SetConfig(config);
    const auto decoded = oxo::sampler::SampleWaveCodec::Decode(pad.slot.sampleData.data(), pad.slot.sampleData.size());
    OXO_EXPECT(decoded.has_value());
    oxo::sampler::SampleData sample;
    sample.samples = decoded->samples.data();
    sample.length = decoded->FrameCount();
    sample.channels = decoded->channels;
    sample.sampleRate = (double)decoded->sampleRate;
    sample.interpolation = oxo::sampler::kInterpNearest;
    engine.Sampler().SetSlotSample(oxo::sampler::SlotIndexFor(1, 1), sample);
    for (int e = 0; e < kEngineCount; ++e) engine.Sequencer(e).SetConfig(BuildEngineSnapshot(preset, e));
    engine.SetSequencerEnabled(preset.sequencerOn);

    Transport transport;
    transport.playing = true;
    transport.tempoBPM = 120.0;
    std::vector<float> l(512), r(512);
    engine.Process(transport, nullptr, 0, l.data(), r.data(), 512);
    OXO_EXPECT_NEAR(l[0], 1.0f, 1e-5);
    OXO_EXPECT_NEAR(l[511], 1.0f, 1e-5);
    OXO_EXPECT_EQ(engine.Sampler().HeldSlotsMask().Word(0), (std::uint64_t)1 << oxo::sampler::SlotIndexFor(1, 1));
    // Step 8 = two beats = 44100 samples: nothing until then.
    std::vector<float> silence(4096), sr(4096);
    transport.positionBeats = 1.0;
    engine.Process(transport, nullptr, 0, silence.data(), sr.data(), 4096);
    OXO_EXPECT_NEAR(silence[0], 0.0f, 1e-6);
    OXO_EXPECT_NEAR(silence[4095], 0.0f, 1e-6);
}
