// Geist import against the three real files in fixtures/ (the samples they
// point at are not in the repo: audio is injected through the FileReader).

#include "TestFramework.hpp"

#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "../DrumsCore/GeistImport.hpp"

using namespace oxo::geist;

namespace {

std::string ReadFixture(const char *name) {
    std::ifstream in(std::string("fixtures/") + name, std::ios::in | std::ios::binary);
    if (!in.is_open()) return {};
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// A reader that serves the same synthetic WAV for every path ending in
// .wav (mono 44.1k, `frames` frames of 0.5) and nothing else.
ImportOptions OptionsWithWav(int frames, const std::string &root = "/lib") {
    ImportOptions options;
    options.samplesRoot = root;
    options.readFile = [frames](const std::string &path) -> std::optional<std::vector<std::uint8_t>> {
        if (path.size() < 4 || path.substr(path.size() - 4) != ".wav") return std::nullopt;
        std::vector<float> data((std::size_t)frames, 0.5f);
        return oxo::sampler::SampleWaveCodec::WavData(data, 44100, 1);
    };
    return options;
}

ImportOptions OptionsMissing() {
    ImportOptions options;
    options.readFile = [](const std::string &) -> std::optional<std::vector<std::uint8_t>> { return std::nullopt; };
    return options;
}

bool HasNote(const ImportReport &report, const std::string &fragment) {
    for (const std::string &note : report.notes) {
        if (note.find(fragment) != std::string::npos) return true;
    }
    return false;
}

} // namespace

OXO_TEST(TinyXmlReadsElementsAttributesAndEntities) {
    const std::string text =
        "<?xml version=\"1.0\"?>\n<!-- c -->\n<root a=\"1\">\n"
        "  <Pad name='Pad0' Gain=\"0.5\" Label=\"Tom &amp; Snare &lt;x&gt; &#65;\"/>\n"
        "  <Layer name=\"L\"><FixedString name=\"LayerName\" string=\"kick\" /></Layer>\n"
        "  text ignored\n</root>";
    std::optional<XmlNode> root = ParseXml(text);
    OXO_EXPECT(root.has_value());
    OXO_EXPECT_EQ(root->tag, std::string("root"));
    OXO_EXPECT_EQ(root->AttributeOr("a", ""), std::string("1"));
    OXO_EXPECT_EQ((int)root->children.size(), 2);
    const XmlNode *pad = root->Child("Pad");
    OXO_EXPECT(pad != nullptr);
    OXO_EXPECT_EQ(pad->AttributeOr("Gain", ""), std::string("0.5"));
    OXO_EXPECT_EQ(pad->AttributeOr("Label", ""), std::string("Tom & Snare <x> A"));
    OXO_EXPECT(pad->Attribute("Missing") == nullptr);
    const XmlNode *layer = root->Child("Layer", "L");
    OXO_EXPECT(layer != nullptr);
    OXO_EXPECT_EQ(layer->Child("FixedString", "LayerName")->AttributeOr("string", ""), std::string("kick"));
    OXO_EXPECT(!ParseXml("<root><a></root>").has_value());
    OXO_EXPECT(!ParseXml("nope").has_value());
}

// One tuning attribute -> one knob, 0.5 = centre, no folding across them.
OXO_TEST(GeistTuningMapsOneAttributeToOneKnob) {
    auto pad = [](const char *tuning) {
        const std::string xml = std::string("<root><Pad name=\"Pad0\"><Layer name=\"Layer0\" ") + tuning +
            " AudioFileName=\"k.wav\"/></Pad></root>";
        ImportReport report;
        std::optional<PadDoc> doc = ImportPadFile(*ParseXml(xml), OptionsWithWav(10), report);
        return doc->slot;
    };
    auto a = pad("CoarseTune=\"0.55\" FineTune=\"0.5\"");
    OXO_EXPECT_EQ(a.octave, 0);
    OXO_EXPECT_EQ(a.coarse, 1);
    OXO_EXPECT_EQ(a.fine, 0);
    auto b = pad("Octave=\"0.9950000047683716\" CoarseTune=\"0.5600000023841858\" FineTune=\"0.3299999833106995\"");
    OXO_EXPECT_EQ(b.octave, 2); // +4 clamped to our +2
    OXO_EXPECT_EQ(b.coarse, 1);
    OXO_EXPECT_EQ(b.fine, -34);
    auto c = pad("CoarseTune=\"0\" FineTune=\"1\"");
    OXO_EXPECT_EQ(c.octave, 0); // -12 st stays COARSE, never becomes an octave
    OXO_EXPECT_EQ(c.coarse, -12);
    OXO_EXPECT_EQ(c.fine, 50); // +100 cents clamped
}

OXO_TEST(GeistHelpersMapUnitsAsDocumented) {
    OXO_EXPECT_NEAR(detail::FaderAmplitude(detail::kGeistUnityGain), 1.0, 1e-5);
    OXO_EXPECT_NEAR(detail::FaderAmplitude(1.0), 2.0, 1e-12);
    OXO_EXPECT_NEAR(detail::AmplitudeToDb(0.5), -6.0206, 1e-3);
    OXO_EXPECT_EQ(detail::TrailingInt("Group 3"), 3);
    OXO_EXPECT_EQ(detail::TrailingInt("Track12"), 12);
    OXO_EXPECT_EQ(detail::TrailingInt("Self"), 0);
    OXO_EXPECT_EQ(detail::ResolutionFromGeist("1/16", 16), 16);
    OXO_EXPECT_EQ(detail::ResolutionFromGeist("1/8T", 16), 208);
    OXO_EXPECT_EQ(detail::ResolutionFromGeist("1/32.", 16), 132);
    OXO_EXPECT_EQ(detail::ResolutionFromGeist("weird", 16), 16);
    OXO_EXPECT_EQ(detail::JoinPath("/lib", "a/b.wav"), std::string("/lib/a/b.wav"));
    OXO_EXPECT_EQ(detail::JoinPath("/lib/", "a.wav"), std::string("/lib/a.wav"));
    OXO_EXPECT(detail::IsAbsolutePath("/Users/x/a.wav"));
    OXO_EXPECT(detail::IsAbsolutePath("C:\\a.wav"));
    OXO_EXPECT(!detail::IsAbsolutePath("RAW/a.wav"));
}

OXO_TEST(PadFileImportsAllLayersAsRoundRobin) {
    const std::string text = ReadFixture("pad.geistpad");
    OXO_EXPECT(!text.empty());
    std::optional<XmlNode> root = ParseXml(text);
    OXO_EXPECT(root.has_value());
    OXO_EXPECT(KindOf(*root) == GeistFileKind::kPad);

    // Missing audio: the pad keeps its settings, the report says so.
    ImportReport report;
    std::optional<PadDoc> pad = ImportPadFile(*root, OptionsMissing(), report);
    OXO_EXPECT(pad.has_value());
    OXO_EXPECT_EQ(pad->name, std::string("BD-A5"));
    OXO_EXPECT_EQ(report.layersDropped, 0); // 8 layers = kMaxSampleLayers, all kept
    OXO_EXPECT_EQ(report.samplesMissing, 8);
    OXO_EXPECT(pad->slot.sampleLayers.empty());
    OXO_EXPECT_EQ(pad->slot.sampleLengthSmpl, 0);
    OXO_EXPECT_EQ(pad->slot.chokeGroup, 0); // CutMode Self
    OXO_EXPECT_EQ(pad->slot.outputPan, 50);
    OXO_EXPECT_EQ(pad->slot.outputLevel, 100); // every fader at 0.793701 = unity
    OXO_EXPECT_EQ(pad->slot.velToLevel, 100);
    OXO_EXPECT_EQ(pad->slot.sampleGainDb, 0);
    OXO_EXPECT(pad->slot.filterBypass); // FilterActive 0
    OXO_EXPECT_EQ(pad->slot.envDecay, 2);
    OXO_EXPECT_EQ(pad->slot.envSustain, 100);
    OXO_EXPECT_EQ(pad->slot.envRelease, 24);
    OXO_EXPECT_EQ(pad->slot.key, 36); // default for pad 0
    OXO_EXPECT_EQ(pad->slot.sourceFileName, std::string("cr78_bass_acc5_rr0.wav"));
    OXO_EXPECT(HasNote(report, "8 layers (Random)"));
    OXO_EXPECT(HasNote(report, "/Users/example/Samples/CR-78/cr78_bass_acc5_rr0.wav")); // absolute path used as-is

    // With audio: embedded as-is, markers clamp to the real length.
    ImportReport report2;
    pad = ImportPadFile(*root, OptionsWithWav(5000), report2);
    OXO_EXPECT_EQ(report2.samplesEmbedded, 8);
    OXO_EXPECT_EQ(pad->slot.sampleLengthSmpl, 5000);
    OXO_EXPECT_EQ(pad->slot.sampleStartSmpl, 0);
    OXO_EXPECT_EQ(pad->slot.sampleEndSmpl, 5000); // EndSample 8820 clamped
    OXO_EXPECT(!pad->slot.sampleData.empty());
    // Layers 1..7 = the round-robin set, in file order, audio only.
    OXO_EXPECT_EQ((int)pad->slot.sampleLayers.size(), 7);
    OXO_EXPECT_EQ(pad->slot.sampleLayers[0].sourceFileName, std::string("cr78_bass_acc5_rr1.wav"));
    OXO_EXPECT_EQ(pad->slot.sampleLayers[6].displayFileName, std::string("cr78_bass_acc5_rr7"));
    OXO_EXPECT(!pad->slot.sampleLayers[3].sampleData.empty());
    const nlohmann::json j = oxo::drums::EncodePad(*pad);
    PadDoc back;
    OXO_EXPECT(oxo::drums::DecodePad(j, back) == oxo::drums::DecodeStatus::kSuccess);
    OXO_EXPECT_EQ(back.slot.sampleEndSmpl, 5000);
    OXO_EXPECT_EQ((int)back.slot.sampleLayers.size(), 7);
    OXO_EXPECT(back.slot.sampleLayers[6].sampleData == pad->slot.sampleLayers[6].sampleData);
}

OXO_TEST(KitFileImportsSixteenPads) {
    const std::string text = ReadFixture("kit.geistkit");
    OXO_EXPECT(!text.empty());
    std::optional<XmlNode> root = ParseXml(text);
    OXO_EXPECT(root.has_value());
    OXO_EXPECT(KindOf(*root) == GeistFileKind::kKit);
    ImportReport report;
    std::optional<KitDoc> kit = ImportKitFile(*root, OptionsWithWav(1000), report);
    OXO_EXPECT(kit.has_value());
    OXO_EXPECT_EQ(report.padsImported, 16);
    OXO_EXPECT_EQ(kit->pads[0].name, std::string("Pad 1"));
    OXO_EXPECT_EQ(kit->pads[15].name, std::string("Pad 16"));
    OXO_EXPECT_EQ(kit->pads[15].slot.key, 51);
    OXO_EXPECT_EQ(kit->pads[0].slot.velToLevel, 100);
    OXO_EXPECT_EQ(kit->pads[15].slot.velToLevel, 100);
    OXO_EXPECT(report.samplesEmbedded > 0);
    OXO_EXPECT_EQ(report.padsDropped, 0);
}

OXO_TEST(PresetFileImportsEnginesWithPatterns) {
    const std::string text = ReadFixture("preset.geist");
    OXO_EXPECT(!text.empty());
    std::optional<XmlNode> root = ParseXml(text);
    OXO_EXPECT(root.has_value());
    OXO_EXPECT(KindOf(*root) == GeistFileKind::kPreset);
    ImportReport report;
    std::optional<PresetDoc> preset = ImportPresetFile(*root, OptionsWithWav(2000), report, "Geist Demo");
    OXO_EXPECT(preset.has_value());
    OXO_EXPECT_EQ(preset->name, std::string("Geist Demo"));
    // 5 Geist engines hold samples: Geist engine N -> our engine N, the
    // engine-level Mute comes along; the 5th does not fit (4 engines).
    OXO_EXPECT_EQ(preset->engines[0].name, std::string("909"));
    OXO_EXPECT_EQ(preset->engines[1].name, std::string("cr8000"));
    OXO_EXPECT_EQ(preset->engines[2].name, std::string("fx reverse"));
    OXO_EXPECT_EQ(preset->engines[3].name, std::string("string"));
    OXO_EXPECT(!preset->engines[0].mute && preset->engines[1].mute && preset->engines[3].mute);
    OXO_EXPECT(!preset->engines[0].solo && !preset->engines[1].solo);
    OXO_EXPECT_EQ(report.enginesDropped, 1);
    OXO_EXPECT_EQ(preset->engines[0].midiChannel, 1);
    OXO_EXPECT_EQ(preset->engines[1].midiChannel, 2);
    OXO_EXPECT_EQ(preset->engines[0].currentPattern, 2);
    OXO_EXPECT_EQ(preset->engines[0].kit.name, std::string("909"));
    OXO_EXPECT_EQ(preset->engines[0].kit.pads[0].name, std::string("P1 RAW_BD_909_1"));
    OXO_EXPECT_EQ(preset->engines[0].kit.pads[0].slot.sourceFileName, std::string("RAW_BD_909_1.wav"));
    // The injected reader serves bytes for paths that are not files: the
    // layer is unbacked (a real import references the library file).
    OXO_EXPECT_EQ(preset->engines[0].kit.pads[0].slot.samplePath, std::string());
    OXO_EXPECT(!preset->engines[0].kit.pads[0].slot.sampleHash.empty());
    OXO_EXPECT(HasNote(report, "/lib/RAW_TR909/RAW_BD_909_1.wav") == false); // found, no missing note
    OXO_EXPECT_EQ(preset->engines[0].kit.pads[0].slot.sampleLengthSmpl, 2000);
    // Pad 0: FilterActive, FilterType 0.22, Cutoff 0.21 -> NOT imported, filter OFF.
    OXO_EXPECT(preset->engines[0].kit.pads[0].slot.filterBypass);
    OXO_EXPECT(HasNote(report, "Geist filter not imported"));
    // Its level: pad 0.668 x layer mixer 0.7937 x voice 0.5487 (cubic) < unity.
    OXO_EXPECT(preset->engines[0].kit.pads[0].slot.outputLevel < 60);
    OXO_EXPECT_EQ(preset->engines[0].kit.pads[0].slot.sampleGainDb, 0);
    // Pad 7: filter OFF too, CoarseTune 0.535 -> +1 st (+-12).
    OXO_EXPECT(preset->engines[0].kit.pads[7].slot.filterBypass);
    OXO_EXPECT_EQ(preset->engines[0].kit.pads[7].slot.coarse, 1);
    // AIFF is not readable yet: reported, pad empty.
    OXO_EXPECT(HasNote(report, "bd outkast808.aif"));
    OXO_EXPECT_EQ(preset->engines[0].kit.pads[5].slot.sampleLengthSmpl, 0);

    // Pattern 1 of engine A: Track0 = pad 0 with steps 0, 4 (vel 0.745 ->
    // 95), 8, 12 (0.65 -> 83) and more beyond the 16-step length; Track2
    // (pad 2) steps 7 and 23, muted per pattern (dropped, noted).
    const oxo::drums::PatternDoc &pattern = preset->engines[0].patterns[0];
    OXO_EXPECT_EQ(pattern.name, std::string("Pattern 1"));
    OXO_EXPECT_EQ(pattern.resolution, 16);
    const oxo::drums::PadLanesDoc &pad0 = pattern.pads[0];
    OXO_EXPECT_EQ(pad0.lanes[oxo::drums::kLaneGate].lastStep, 16);
    OXO_EXPECT_EQ(pad0.lanes[oxo::drums::kLaneGate].steps[0], 1);
    OXO_EXPECT_EQ(pad0.lanes[oxo::drums::kLaneGate].steps[1], 0);
    OXO_EXPECT_EQ(pad0.lanes[oxo::drums::kLaneGate].steps[4], 1);
    OXO_EXPECT_EQ(pad0.lanes[oxo::drums::kLaneGate].steps[56], 1);
    OXO_EXPECT_EQ(pad0.lanes[oxo::drums::kLaneVelocity].steps[0], 127);
    OXO_EXPECT_EQ(pad0.lanes[oxo::drums::kLaneVelocity].steps[4], 95);
    OXO_EXPECT_EQ(pad0.lanes[oxo::drums::kLaneVelocity].steps[12], 83);
    OXO_EXPECT_EQ(pattern.pads[2].lanes[oxo::drums::kLaneGate].steps[7], 1);
    OXO_EXPECT_EQ(pattern.pads[1].lanes[oxo::drums::kLaneGate].steps[7], 0);
    OXO_EXPECT(HasNote(report, "track mute"));
    OXO_EXPECT_EQ(report.patternsImported, 6);   // the dropped 5th engine's pattern is not counted
    // Untouched patterns keep their defaults.
    OXO_EXPECT_EQ(preset->engines[0].patterns[5].name, std::string("6"));
    OXO_EXPECT_EQ(preset->masterOutputDb, oxo::drums::kDefaultMasterOutputDb); // 0.79285 ~ unity = our default
    OXO_EXPECT_NEAR(preset->sequencerZoom, (double)oxo::drums::kStepCount / 64.0, 1e-9);
    OXO_EXPECT_NEAR(preset->sequencerCenter, 32.0, 1e-9);

    // The result is a valid Oxo Drums document that survives the codec and
    // converts for the instrument.
    const std::string json = oxo::drums::EncodePresetJSON(*preset);
    oxo::drums::PresetDoc back;
    OXO_EXPECT(oxo::drums::DecodePresetJSON(json, back) == oxo::drums::DecodeStatus::kSuccess);
    OXO_EXPECT_NEAR(back.sequencerZoom, (double)oxo::drums::kStepCount / 64.0, 1e-9);
    OXO_EXPECT_NEAR(back.sequencerCenter, 32.0, 1e-9);
    OXO_EXPECT(back.engines[0].kit.pads[0].slot.filterBypass);
    const oxo::engine::ConfigSnapshot snapshot =
        oxo::drums::BuildPatternSnapshot(back.engines[0].patterns[0], back.swingPercent); // current is pattern 3
    OXO_EXPECT_EQ(snapshot.tracks[0].gateSteps[4], 1);
    OXO_EXPECT_EQ(snapshot.tracks[0].velocitySteps[4], 95);
    const oxo::sampler::EngineConfig config = oxo::drums::BuildEngineConfig(back);
    OXO_EXPECT(config.slots[0].filterBypass);
    OXO_EXPECT_EQ(config.slots[oxo::sampler::SlotIndexFor(1, 0)].key, 36);
}

namespace {
// Pad `index` of a kit whose pad holds `body` (attributes + children of
// the <Pad>), imported with audio.
PadDoc ImportPadXml(const std::string &body, int index = 0, ImportReport *out = nullptr) {
    const std::string xml = "<root><Pad name=\"Pad0\" " + body + "</Pad></root>";
    ImportReport report;
    PadDoc pad = ImportPad(*ParseXml(xml)->Child("Pad"), index, OptionsWithWav(10), report);
    if (out != nullptr) *out = report;
    return pad;
}
} // namespace

// seq_preset.geist (Geist 3): pad 1, REPEATS 4 on step 3 (0.4533 of 1..8),
// SHIFT +0.71 step on step 5 (0.8533 of -1..+1).
OXO_TEST(GeistShiftAndRepeatsLanesImport) {
    const std::string text = ReadFixture("seq_preset.geist");
    OXO_EXPECT(!text.empty());
    std::optional<XmlNode> root = ParseXml(text);
    OXO_EXPECT(root.has_value());
    ImportReport report;
    std::optional<PresetDoc> preset = ImportPresetFile(*root, OptionsWithWav(2000), report, "Seq");
    OXO_EXPECT(preset.has_value());
    const oxo::drums::PadLanesDoc &pad = preset->engines[0].patterns[0].pads[0];
    OXO_EXPECT_EQ(pad.lanes[oxo::drums::kLaneRepeats].steps[2], 4);
    OXO_EXPECT_EQ(pad.lanes[oxo::drums::kLaneRepeats].steps[3], 1);
    OXO_EXPECT_EQ(pad.lanes[oxo::drums::kLaneShift].steps[4], 71);
    OXO_EXPECT_EQ(pad.lanes[oxo::drums::kLaneShift].steps[3], 0);
    // Geist 1..8 -> ours clamps at 4; Shift +-1 step -> +-90%.
    const PatternDoc clamped = ImportPattern(*ParseXml(
        "<StepPattern PatternSteps=\"16\"><Track name=\"Track0\">"
        "<Step name=\"S0\" State=\"true\" Repeats=\"1\" Shift=\"0\"/>"
        "<Step name=\"S1\" State=\"true\" Repeats=\"0.15\" Shift=\"1\"/>"
        "</Track></StepPattern>"), 0, report);
    OXO_EXPECT_EQ(clamped.pads[0].lanes[oxo::drums::kLaneRepeats].steps[0], 4);
    OXO_EXPECT_EQ(clamped.pads[0].lanes[oxo::drums::kLaneRepeats].steps[1], 2);
    OXO_EXPECT_EQ(clamped.pads[0].lanes[oxo::drums::kLaneShift].steps[0], -90);
    OXO_EXPECT_EQ(clamped.pads[0].lanes[oxo::drums::kLaneShift].steps[1], 90);
    OXO_EXPECT(HasNote(report, "more than 4 repeats"));
}

OXO_TEST(GeistCoarsePitchLaneImports) {
    ImportReport report;
    const PatternDoc pattern = ImportPattern(*ParseXml(
        "<StepPattern PatternSteps=\"16\"><Track name=\"Track0\">"
        "<Step name=\"S0\" State=\"true\" CoarsePitch=\"0\"/>"
        "<Step name=\"S1\" State=\"true\" CoarsePitch=\"0.4166666865348816\"/>"
        "<Step name=\"S2\" State=\"true\"/>"
        "<Step name=\"S3\" State=\"true\" CoarsePitch=\"0.5\"/>"
        "<Step name=\"S4\" State=\"true\" CoarsePitch=\"0.625\"/>"
        "<Step name=\"S5\" State=\"true\" CoarsePitch=\"0.7083333134651184\"/>"
        "<Step name=\"S6\" State=\"true\" CoarsePitch=\"1\"/>"
        "<Step name=\"S7\" State=\"true\" CoarsePitch=\"-3.288950935991299e+25\"/>"
        "<Step name=\"S8\" State=\"true\" CoarsePitch=\"1.5\"/>"
        "</Track></StepPattern>"), 0, report);
    const oxo::drums::LaneDoc &pitch = pattern.pads[0].lanes[oxo::drums::kLanePitch];
    OXO_EXPECT_EQ(pitch.steps[0], -12);
    OXO_EXPECT_EQ(pitch.steps[1], -2);
    OXO_EXPECT_EQ(pitch.steps[2], 0);
    OXO_EXPECT_EQ(pitch.steps[3], 0);
    OXO_EXPECT_EQ(pitch.steps[4], 3);
    OXO_EXPECT_EQ(pitch.steps[5], 5);
    OXO_EXPECT_EQ(pitch.steps[6], 12);
    OXO_EXPECT_EQ(pitch.steps[7], 0);
    OXO_EXPECT_EQ(pitch.steps[8], 0);
    const oxo::engine::ConfigSnapshot snapshot = oxo::drums::BuildPatternSnapshot(pattern, 50);
    OXO_EXPECT_EQ(snapshot.tracks[0].notesSteps[0], -12);
    OXO_EXPECT_EQ(snapshot.tracks[0].notesSteps[4], 3);
    OXO_EXPECT_EQ(snapshot.tracks[0].noteStepChordValues[5][0], 5);
}

OXO_TEST(GeistFilterIsNotImported) {
    ImportReport report;
    const PadDoc pad = ImportPadXml(
        "><Layer name=\"Layer0\" AudioFileName=\"k.wav\" FilterActive=\"1\" FilterType=\"0\" Cutoff=\"0.2\""
        " Resonance=\"0.5\" FilterDrive=\"0.9\"/>", 0, &report);
    OXO_EXPECT(pad.slot.filterBypass);
    const PadDoc fresh = oxo::drums::MakeDefaultPad(0);
    OXO_EXPECT_EQ(pad.slot.filterLpf, fresh.slot.filterLpf);
    OXO_EXPECT_EQ(pad.slot.filterLpfReso, fresh.slot.filterLpfReso);
    OXO_EXPECT_EQ(pad.slot.filterGain, fresh.slot.filterGain);
    OXO_EXPECT(HasNote(report, "Geist filter not imported"));
}

// The layer mixer counts ONCE. Geist 3 (test_gain.geist): VoiceGain 0.5 =
// the pad's Gain knob at -12.04 dB, LayerGain 0.7137 = the layer mixer at
// -2.77 dB -> -14.81 dB. Geist 2: the mixer written as Gain AND LayerGain.
OXO_TEST(GeistLayerMixerGainCountsOnce) {
    OXO_EXPECT_NEAR(detail::AmplitudeToDb(detail::FaderAmplitude(0.5)), -12.04, 0.01);
    OXO_EXPECT_NEAR(detail::AmplitudeToDb(detail::FaderAmplitude(0.713700532913208)), -2.77, 0.01);
    const PadDoc geist3 = ImportPadXml(
        "><Layer name=\"Layer0\" AudioFileName=\"k.wav\" LayerGain=\"0.713700532913208\" VoiceGain=\"0.5\"/>");
    OXO_EXPECT_EQ(geist3.slot.outputLevel, 18); // 10^(-14.81/20)
    const PadDoc geist2 = ImportPadXml(
        "><Layer name=\"Layer0\" AudioFileName=\"k.wav\" Gain=\"0.629961\" LayerGain=\"0.629961\"/>");
    OXO_EXPECT_EQ(geist2.slot.outputLevel, 50); // -6 dB, not -12
    const PadDoc gainOnly = ImportPadXml("><Layer name=\"Layer0\" AudioFileName=\"k.wav\" Gain=\"0.629961\"/>");
    OXO_EXPECT_EQ(gainOnly.slot.outputLevel, 50);
}

OXO_TEST(GeistVelocitySplitKeepsTheVelocity100Layer) {
    const std::string layers =
        "<Layer name=\"Layer0\" AudioFileName=\"soft.wav\" CoarseTune=\"0.25\">"
        "<LayerVelocitySplit name=\"VelocitySplit\" LowPoint=\"0\" LowTurn=\"0\" HighTurn=\"63\" Highest=\"63\"/></Layer>"
        "<Layer name=\"Layer1\" AudioFileName=\"loud.wav\" CoarseTune=\"0.75\">"
        "<LayerVelocitySplit name=\"VelocitySplit\" LowPoint=\"64\" LowTurn=\"64\" HighTurn=\"127\" Highest=\"127\"/></Layer>";
    ImportReport report;
    const PadDoc split = ImportPadXml("PadMode=\"Velocity split\">" + layers, 0, &report);
    OXO_EXPECT_EQ(split.slot.sourceFileName, std::string("loud.wav"));
    OXO_EXPECT(split.slot.sampleLayers.empty());
    OXO_EXPECT_EQ(split.slot.coarse, 6); // the kept layer's settings
    OXO_EXPECT_EQ(report.layersDropped, 1);
    // No split range holds 100: Layer0.
    const PadDoc low = ImportPadXml(
        "PadMode=\"Velocity split\"><Layer name=\"Layer0\" AudioFileName=\"a.wav\"><LayerVelocitySplit LowPoint=\"0\" Highest=\"40\"/></Layer>"
        "<Layer name=\"Layer1\" AudioFileName=\"b.wav\"><LayerVelocitySplit LowPoint=\"41\" Highest=\"90\"/></Layer>");
    OXO_EXPECT_EQ(low.slot.sourceFileName, std::string("a.wav"));
    // Any other mode: the round-robin set.
    const PadDoc robin = ImportPadXml("PadMode=\"Round robin\">" + layers);
    OXO_EXPECT_EQ(robin.slot.sourceFileName, std::string("soft.wav"));
    OXO_EXPECT_EQ((int)robin.slot.sampleLayers.size(), 1);
}

OXO_TEST(GeistCutModesMapOntoChokeGroups) {
    OXO_EXPECT_EQ(detail::ChokeGroupFromCutMode("Engine group 1", 0), 1);
    OXO_EXPECT_EQ(detail::ChokeGroupFromCutMode("Engine group 2", 9), 2);
    OXO_EXPECT_EQ(detail::ChokeGroupFromCutMode("Global group 1", 0), 3);
    OXO_EXPECT_EQ(detail::ChokeGroupFromCutMode("Global group 2", 0), 4);
    OXO_EXPECT_EQ(detail::ChokeGroupFromCutMode("Pad type", 0), 5);  // row 1 = pads 0..3
    OXO_EXPECT_EQ(detail::ChokeGroupFromCutMode("Pad type", 3), 5);
    OXO_EXPECT_EQ(detail::ChokeGroupFromCutMode("Pad type", 4), 6);
    OXO_EXPECT_EQ(detail::ChokeGroupFromCutMode("Pad type", 15), 8);
    OXO_EXPECT_EQ(detail::ChokeGroupFromCutMode("Self + Other", 2), 9);
    OXO_EXPECT_EQ(detail::ChokeGroupFromCutMode("By other pads", 11), 9);
    OXO_EXPECT_EQ(detail::ChokeGroupFromCutMode("Self", 0), 0);
    OXO_EXPECT_EQ(detail::ChokeGroupFromCutMode("Pad", 0), 0);
    OXO_EXPECT_EQ(detail::ChokeGroupFromCutMode("Not cut", 0), 0);
    OXO_EXPECT_EQ(detail::ChokeGroupFromCutMode("", 0), 0);
    // Through a pad: the layer's CutMode, the pad's place in the kit.
    OXO_EXPECT_EQ(ImportPadXml("><Layer name=\"Layer0\" AudioFileName=\"k.wav\" CutMode=\"Pad type\"/>", 13).slot.chokeGroup, 8);
    OXO_EXPECT_EQ(ImportPadXml("><Layer name=\"Layer0\" AudioFileName=\"k.wav\" CutMode=\"Engine group 1\"/>", 9).slot.chokeGroup, 1);
}

OXO_TEST(GeistPresetZoomFitsLongestLastStep) {
    auto importPreset = [](const std::string &enginesXml) {
        ImportReport report;
        return ImportPresetFile(*ParseXml("<root>" + enginesXml + "</root>"), OptionsWithWav(10), report, "Z");
    };
    const std::string pad = "<Pad name=\"Pad0\"><Layer name=\"Layer0\" AudioFileName=\"k.wav\"/></Pad>";
    const std::string eng16 = "<Engine>" + pad + "<StepPattern PatternSteps=\"16\"/></Engine>";

    const std::optional<PresetDoc> trackLong = importPreset(
        "<Engine>" + pad + "<StepPattern PatternSteps=\"16\"><Track name=\"Track0\" TrackLength=\"48\"/></StepPattern></Engine>");
    OXO_EXPECT(trackLong.has_value());
    OXO_EXPECT_NEAR(trackLong->sequencerZoom, (double)oxo::drums::kStepCount / 48.0, 1e-9);
    OXO_EXPECT_NEAR(trackLong->sequencerCenter, 24.0, 1e-9);

    const std::optional<PresetDoc> twelve = importPreset(
        "<Engine>" + pad + "<StepPattern PatternSteps=\"12\"/></Engine>");
    OXO_EXPECT(twelve.has_value());
    OXO_EXPECT_NEAR(twelve->sequencerZoom, (double)oxo::drums::kStepCount / 12.0, 1e-9);
    OXO_EXPECT_NEAR(twelve->sequencerCenter, 6.0, 1e-9);

    const std::optional<PresetDoc> tiny = importPreset(
        "<Engine>" + pad + "<StepPattern PatternSteps=\"4\"/></Engine>");
    OXO_EXPECT(tiny.has_value());
    OXO_EXPECT_NEAR(tiny->sequencerZoom, oxo::drums::kSequencerZoomMax, 1e-9);
    OXO_EXPECT_NEAR(tiny->sequencerCenter, 4.0, 1e-9);

    const std::optional<PresetDoc> droppedEngine = importPreset(
        eng16 + eng16 + eng16 + eng16 +
        "<Engine>" + pad + "<StepPattern PatternSteps=\"64\"/></Engine>");
    OXO_EXPECT(droppedEngine.has_value());
    OXO_EXPECT_NEAR(droppedEngine->sequencerZoom, oxo::drums::kSequencerZoomDefault, 1e-9);
    OXO_EXPECT_NEAR(droppedEngine->sequencerCenter, oxo::drums::kSequencerCenterDefault, 1e-9);

    const std::optional<PresetDoc> noPatterns = importPreset("<Engine>" + pad + "</Engine>");
    OXO_EXPECT(noPatterns.has_value());
    OXO_EXPECT_NEAR(noPatterns->sequencerZoom, oxo::drums::kSequencerZoomDefault, 1e-9);
    OXO_EXPECT_NEAR(noPatterns->sequencerCenter, oxo::drums::kSequencerCenterDefault, 1e-9);
}
