// One engine of a Geist preset as an Oxo Drums track (the Browser's "Import
// into Track N" on a `.geist`): the engine list and the conversion.

#include "TestFramework.hpp"

#include <string>

#include "../DrumsCore/GeistSampleLocator.hpp"

using namespace oxo::drums;

namespace {
const char *kGeistPreset =
    "<root>"
    "<Engine name=\"Engine0\" Name=\"909\"><Pad name=\"Pad0\"><Layer name=\"Layer0\" AudioFileName=\"kick.wav\"/></Pad></Engine>"
    "<Engine name=\"Engine1\" Name=\"None\"/>"
    "<Engine name=\"Engine2\" Name=\"Steps only\"><Pad name=\"Pad0\"/></Engine>"
    "<Engine name=\"Engine3\"><Pad name=\"Pad0\"><Layer name=\"Layer0\" AudioFileName=\"snare.wav\"/></Pad></Engine>"
    "</root>";
}

OXO_TEST(GeistEngineListNamesEveryEngineAndFlagsTheEmptyOnes) {
    const nlohmann::json list = oxo::geist::GeistEngineListOf(kGeistPreset);
    OXO_EXPECT_EQ((int)list.size(), 4);
    OXO_EXPECT_EQ(list[0]["name"].get<std::string>(), std::string("909"));
    OXO_EXPECT(!list[0]["empty"].get<bool>());
    OXO_EXPECT_EQ(list[1]["name"].get<std::string>(), std::string("")); // "None" = unnamed
    OXO_EXPECT(list[1]["empty"].get<bool>());
    OXO_EXPECT(list[2]["empty"].get<bool>()); // pads without a sample layer
    OXO_EXPECT(!list[3]["empty"].get<bool>());
    // Not a Geist preset: no engines.
    OXO_EXPECT(oxo::geist::GeistEngineListOf("<root><Pad name=\"Pad0\"/></root>").empty());
    OXO_EXPECT(oxo::geist::GeistEngineListOf("{}").empty());
}

OXO_TEST(GeistEngineConvertsAsTheTargetTrack) {
    oxo::geist::ImportReport report;
    std::optional<EngineDoc> engine = oxo::geist::ConvertGeistEngine(kGeistPreset, "/nonexistent", 3, 1, report);
    OXO_EXPECT(engine.has_value());
    OXO_EXPECT_EQ(engine->name, std::string("Track 2")); // unnamed: the target's default
    OXO_EXPECT_EQ(engine->midiChannel, 2);
    OXO_EXPECT_EQ((int)engine->patterns.size(), kPatternsPerEngine);
    OXO_EXPECT_EQ((int)report.missingSamples.size(), 1);
    OXO_EXPECT_EQ(report.missingSamples[0], std::string("snare.wav"));
    engine = oxo::geist::ConvertGeistEngine(kGeistPreset, "", 0, 0, report);
    OXO_EXPECT(engine.has_value());
    OXO_EXPECT_EQ(engine->name, std::string("909"));
    OXO_EXPECT(!oxo::geist::ConvertGeistEngine(kGeistPreset, "", 4, 0, report).has_value());
    OXO_EXPECT(!oxo::geist::ConvertGeistEngine("{}", "", 0, 0, report).has_value());
}
