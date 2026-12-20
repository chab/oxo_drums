#include "TestFramework.hpp"

#include <cmath>
#include <vector>

#include "../EngineCore/EngineCore.hpp"
#include "../EngineCore/SamplePresetCodec.hpp"

using namespace oxo::sampler;

namespace {

constexpr double kRate = 48000.0;

// A stereo pair with DIFFERENT content per channel so a swap would show.
void FillPair(std::vector<float> &l, std::vector<float> &r, int frames, int offset = 0) {
    l.assign((size_t)frames, 0.0f);
    r.assign((size_t)frames, 0.0f);
    for (int i = 0; i < frames; ++i) {
        const int n = i + offset;
        l[(size_t)i] = (float)std::sin(2.0 * 3.141592653589793 * 220.0 * n / kRate) * 0.5f;
        r[(size_t)i] = (float)std::sin(2.0 * 3.141592653589793 * 330.0 * n / kRate) * 0.4f;
    }
}

// Process `total` frames in blocks of 256 as the engine would.
void ProcessBlocks(SampleDelay &delay, std::vector<float> &l, std::vector<float> &r) {
    const int total = (int)l.size();
    for (int start = 0; start < total; start += 256) {
        const int frames = std::min(256, total - start);
        delay.Process(l.data() + start, r.data() + start, frames);
    }
}

} // namespace

OXO_TEST(SampleDelayZeroIsInactiveAndExactBypass) {
    SampleDelay delay;
    delay.Prepare(kRate);
    OXO_EXPECT(!delay.Active());
    std::vector<float> l, r;
    FillPair(l, r, 2048);
    const std::vector<float> refL = l, refR = r;
    ProcessBlocks(delay, l, r);
    for (size_t i = 0; i < refL.size(); ++i) {
        OXO_EXPECT(l[i] == refL[i]);
        OXO_EXPECT(r[i] == refR[i]);
    }
}

OXO_TEST(SampleDelayPositiveShiftsRightOnlyByWholeSamples) {
    SampleDelay delay;
    delay.Prepare(kRate);
    delay.SetDelay(37);
    OXO_EXPECT(delay.Active());
    OXO_EXPECT_EQ(delay.Delay(), 37);
    // Let the change fade settle on silence first (fresh line = zeros).
    std::vector<float> l(4096, 0.0f), r(4096, 0.0f);
    ProcessBlocks(delay, l, r);
    FillPair(l, r, 4096);
    const std::vector<float> refL = l, refR = r;
    ProcessBlocks(delay, l, r);
    for (size_t i = 0; i < refL.size(); ++i) OXO_EXPECT(l[i] == refL[i]);
    for (size_t i = 37; i < refR.size(); ++i) OXO_EXPECT(r[i] == refR[i - 37]);
}

OXO_TEST(SampleDelayNegativeShiftsLeftOnly) {
    SampleDelay delay;
    delay.Prepare(kRate);
    delay.SetDelay(-12);
    std::vector<float> l(4096, 0.0f), r(4096, 0.0f);
    ProcessBlocks(delay, l, r);
    FillPair(l, r, 4096);
    const std::vector<float> refL = l, refR = r;
    ProcessBlocks(delay, l, r);
    for (size_t i = 0; i < refR.size(); ++i) OXO_EXPECT(r[i] == refR[i]);
    for (size_t i = 12; i < refL.size(); ++i) OXO_EXPECT(l[i] == refL[i - 12]);
}

OXO_TEST(SampleDelayChangeFadesWithoutStepThenSettles) {
    SampleDelay delay;
    delay.Prepare(kRate);
    delay.SetDelay(20);
    std::vector<float> l, r;
    FillPair(l, r, 8192);
    ProcessBlocks(delay, l, r);
    // Jump 20 -> 80 on a running tone: no frame may differ from its
    // neighbour by more than the tone's own slope (a hard tap jump would).
    delay.SetDelay(80);
    FillPair(l, r, 8192, 8192);
    ProcessBlocks(delay, l, r);
    const double maxSlope = 2.0 * 3.141592653589793 * 330.0 / kRate * 0.4 * 1.5;
    for (size_t i = 1; i < r.size(); ++i) {
        OXO_EXPECT(std::fabs(r[i] - r[i - 1]) <= maxSlope + 1e-4);
    }
    // Settled: the right channel is the source 80 frames back.
    FillPair(l, r, 4096, 16384);
    const std::vector<float> refR = r;
    ProcessBlocks(delay, l, r);
    for (size_t i = 80; i < refR.size(); ++i) OXO_EXPECT(std::fabs(r[i] - refR[i - 80]) < 1e-6f);
    OXO_EXPECT_EQ(delay.Delay(), 80);
}

OXO_TEST(SampleDelayBackToZeroDrainsThenGoesInactive) {
    SampleDelay delay;
    delay.Prepare(kRate);
    delay.SetDelay(50);
    std::vector<float> l, r;
    FillPair(l, r, 2048);
    ProcessBlocks(delay, l, r);
    delay.SetDelay(0);
    OXO_EXPECT(delay.Active()); // fade toward the dry tap still running
    FillPair(l, r, 2048);
    ProcessBlocks(delay, l, r);  // 43 ms >> 5 ms fade
    OXO_EXPECT(!delay.Active());
}

OXO_TEST(SampleDelaySurvivesConfigBufferAndClamps) {
    EngineConfig config;
    std::int32_t values[kConfigBufferCount] = {};
    values[kConfigHeaderCount + 52] = -64;
    OXO_EXPECT(DecodeConfigBuffer(values, kConfigBufferCount, config));
    OXO_EXPECT_EQ(config.slots[0].outputSampleDelay, -64);
    config.slots[0].outputSampleDelay = 100000;
    SanitizeSlotConfig(config.slots[0]);
    OXO_EXPECT_EQ(config.slots[0].outputSampleDelay, kSampleDelayMaxSamples);
    OXO_EXPECT_EQ(ClampSampleDelay(-100000), -kSampleDelayMaxSamples);
}

OXO_TEST(SampleDelayKnobLawIsCubicAndRoundTrips) {
    OXO_EXPECT_EQ(SampleDelayForKnobPosition(0), 0);
    OXO_EXPECT_EQ(SampleDelayForKnobPosition(1000), kSampleDelayMaxSamples);
    OXO_EXPECT_EQ(SampleDelayForKnobPosition(-1000), -kSampleDelayMaxSamples);
    OXO_EXPECT_EQ(SampleDelayForKnobPosition(500), kSampleDelayMaxSamples / 8);
    OXO_EXPECT_EQ(SampleDelayForKnobPosition(40), 0); // dead zone around 0
    OXO_EXPECT(SampleDelayForKnobPosition(44) >= 1);
    // Position -> samples -> position lands within the rounding of the law.
    for (int position = -1000; position <= 1000; position += 7) {
        const int samples = SampleDelayForKnobPosition(position);
        const int back = KnobPositionForSampleDelay(samples);
        OXO_EXPECT_EQ(SampleDelayForKnobPosition(back), samples);
    }
    OXO_EXPECT_EQ(KnobPositionForSampleDelay(kSampleDelayMaxSamples), 1000);
    OXO_EXPECT_EQ(KnobPositionForSampleDelay(0), 0);
}

OXO_TEST(SampleDelayMidiMapElementIsDerivedThroughTheKnobLaw) {
    OXO_EXPECT(IsDerivedMidiMapElement(kMidiMapSampleDelay));
    const MidiMapRange range = RangeForMidiMapElement(kMidiMapSampleDelay);
    OXO_EXPECT_EQ(range.lo, -1000);
    OXO_EXPECT_EQ(range.hi, 1000);
    SlotConfig slot;
    // CC 127 -> position 1000 -> full delay right; CC 0 -> full left.
    OXO_EXPECT(WriteSlotFieldForMidiMapElement(slot, kMidiMapSampleDelay, ScaledValueForCC(kMidiMapSampleDelay, 127)));
    OXO_EXPECT_EQ(slot.outputSampleDelay, kSampleDelayMaxSamples);
    OXO_EXPECT(WriteSlotFieldForMidiMapElement(slot, kMidiMapSampleDelay, ScaledValueForCC(kMidiMapSampleDelay, 0)));
    OXO_EXPECT_EQ(slot.outputSampleDelay, -kSampleDelayMaxSamples);
    // Two positions that share a sample count: the second write is no change.
    OXO_EXPECT(WriteSlotFieldForMidiMapElement(slot, kMidiMapSampleDelay, 50));
    const int samples = slot.outputSampleDelay;
    OXO_EXPECT(!WriteSlotFieldForMidiMapElement(slot, kMidiMapSampleDelay, 51));
    OXO_EXPECT_EQ(slot.outputSampleDelay, samples);
    OXO_EXPECT_EQ(ReadSlotFieldForMidiMapElement(slot, kMidiMapSampleDelay), KnobPositionForSampleDelay(samples));
}

OXO_TEST(SampleDelayPresetJsonRoundTrip) {
    SamplePresetDoc preset;
    preset.slots[0].outputSampleDelay = 33;
    const nlohmann::json json = EncodeSamplePreset(preset);
    OXO_EXPECT_EQ(json["slot"]["output_sample_delay"].get<int>(), 33);
    const std::string text = json.dump();
    SamplePresetDoc decoded;
    std::string error;
    OXO_EXPECT(DecodeSamplePreset((const std::uint8_t *)text.data(), text.size(), decoded, error)
               == SamplePresetDecodeStatus::kSuccess);
    OXO_EXPECT_EQ(decoded.slots[0].outputSampleDelay, 33);
    const auto buffer = EncodeConfigBuffer(decoded);
    EngineConfig config;
    OXO_EXPECT(DecodeConfigBuffer(buffer.data(), (std::int32_t)buffer.size(), config));
    OXO_EXPECT_EQ(config.slots[0].outputSampleDelay, 33);
}
