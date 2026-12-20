// Pattern -> MIDI file (DrumsCore/MidiExport.hpp): what the sequencer plays,
// read back through the importer's parser.

#include "TestFramework.hpp"

#include <cstdint>
#include <string>
#include <vector>

#include "../DrumsCore/MidiExport.hpp"
#include "../DrumsCore/MidiImport.hpp"

using namespace oxo::drums;

namespace {

constexpr long long kStep = kMidiExportTicksPerQuarter / 4; // a 1/16

std::array<int, kPadsPerEngine> Keys() {
    std::array<int, kPadsPerEngine> keys{};
    for (int pad = 0; pad < kPadsPerEngine; ++pad) keys[(std::size_t)pad] = oxo::sampler::DefaultPadKey(pad);
    return keys;
}

MidiFileData Export(const PatternDoc &pattern, int swing = 50, int channel = 1) {
    const std::vector<std::uint8_t> bytes = ExportMidiPattern(pattern, swing, Keys(), channel, "Track 1 Pattern 1");
    MidiFileData file;
    ParseMidiFile(bytes.data(), bytes.size(), file);
    return file;
}

std::vector<long long> Ticks(const MidiFileData &file, int note) {
    std::vector<long long> ticks;
    for (const MidiNote &n : file.notes) {
        if (n.note == note) ticks.push_back(n.tick);
    }
    return ticks;
}

LaneDoc &Lane(PatternDoc &pattern, int pad, int lane) { return pattern.pads[(std::size_t)pad].lanes[(std::size_t)lane]; }

// The end-of-track tick of an exported file (its last event).
long long EndTick(const PatternDoc &pattern) {
    const std::vector<std::uint8_t> bytes = ExportMidiPattern(pattern, 50, Keys(), 1, "");
    std::size_t pos = 22;
    long long tick = 0;
    while (pos < bytes.size()) {
        std::uint32_t delta = 0;
        while (bytes[pos] & 0x80) delta = (delta << 7) | (bytes[pos++] & 0x7F);
        delta = (delta << 7) | bytes[pos++];
        tick += delta;
        if (bytes[pos] == 0xFF) {
            const std::uint8_t type = bytes[pos + 1];
            const std::uint8_t length = bytes[pos + 2];
            if (type == 0x2F) return tick;
            pos += 3 + length;
        } else {
            pos += 3;
        }
    }
    return -1;
}

} // namespace

OXO_TEST(MidiExportRoundTripsTheLiveClip) {
    const std::optional<std::vector<std::uint8_t>> bytes = ReadFileBytes("fixtures/live_clip.mid");
    OXO_EXPECT(bytes.has_value());
    if (!bytes) return;
    const MidiImportResult imported = ImportMidiPattern(bytes->data(), bytes->size(), Keys(), 0);
    const std::vector<std::uint8_t> exported = ExportMidiPattern(imported.pattern, 50, Keys(), 3, "x");
    const MidiImportResult again = ImportMidiPattern(exported.data(), exported.size(), Keys(), 0);
    OXO_EXPECT(again.status == MidiImportStatus::kSuccess);
    OXO_EXPECT_EQ(again.transpose, 0);
    OXO_EXPECT_EQ(again.steps, 16);
    OXO_EXPECT_EQ(again.placed, imported.placed);
    OXO_EXPECT(detail::EncodePattern(again.pattern) == detail::EncodePattern(imported.pattern));
    // The track's channel, the pad keys, one 1/16 = LENGTH 75 % of a step.
    MidiFileData file;
    ParseMidiFile(exported.data(), exported.size(), file);
    OXO_EXPECT_EQ(file.notes.front().channel, 2);
    OXO_EXPECT_EQ(file.notes.front().note, 36);
    OXO_EXPECT_EQ(file.notes.front().lengthTicks, kStep * 3 / 4);
}

OXO_TEST(MidiExportBakesSwingShiftRepeatsAndHold) {
    PatternDoc pattern = MakeDefaultPattern(0);
    for (int s = 0; s < 4; ++s) Lane(pattern, 6, kLaneGate).steps[(std::size_t)s] = 1;
    // Swing 66: the off-beat 16ths 0.08 beat late.
    MidiFileData file = Export(pattern, 66);
    OXO_EXPECT(Ticks(file, 42) == std::vector<long long>({0, kStep + 77, 2 * kStep, 3 * kStep + 77}));

    pattern = MakeDefaultPattern(0);
    Lane(pattern, 0, kLaneGate).steps[0] = 1;
    Lane(pattern, 0, kLaneShift).steps[0] = -50; // early: lands before the loop's end
    Lane(pattern, 1, kLaneGate).steps[4] = 1;
    Lane(pattern, 1, kLaneRepeats).steps[4] = 2;
    Lane(pattern, 2, kLaneGate).steps[0] = 1;
    Lane(pattern, 2, kLaneGate).steps[8] = 1;
    Lane(pattern, 2, kLaneHold).steps[0] = 1;
    Lane(pattern, 2, kLaneHold).steps[8] = 1;
    Lane(pattern, 3, kLaneGate).steps[0] = 3;               // a 3-step note: 2 steps + 75 %
    Lane(pattern, 4, kLaneGate).steps[0] = 1;
    Lane(pattern, 4, kLaneProbability).steps[0] = 1;        // 1/2: exported all the same
    file = Export(pattern);
    OXO_EXPECT(Ticks(file, 36) == std::vector<long long>({16 * kStep - kStep / 2}));
    OXO_EXPECT(Ticks(file, 37) == std::vector<long long>({4 * kStep, 4 * kStep + kStep / 2}));
    OXO_EXPECT(Ticks(file, 38) == std::vector<long long>({0, 8 * kStep}));
    for (const MidiNote &n : file.notes) {
        if (n.note == 37) OXO_EXPECT_EQ(n.lengthTicks, kStep / 2 * 3 / 4);
        if (n.note == 38 && n.tick == 0) OXO_EXPECT_EQ(n.lengthTicks, 8 * kStep); // HOLD: to the next note
        if (n.note == 38 && n.tick > 0) OXO_EXPECT_EQ(n.lengthTicks, 8 * kStep);  // ... cut at the loop's end
        if (n.note == 39) OXO_EXPECT_EQ(n.lengthTicks, 2 * kStep + kStep * 3 / 4);
        if (n.note == 36) OXO_EXPECT_EQ(n.lengthTicks, kStep / 2);              // cut at the loop's end
    }
    OXO_EXPECT_EQ((int)Ticks(file, 40).size(), 1);
}

OXO_TEST(MidiExportCoversOneFullPolymetricCycle) {
    PatternDoc pattern = MakeDefaultPattern(0);
    Lane(pattern, 0, kLaneGate).steps[0] = 1;
    for (LaneDoc &lane : pattern.pads[0].lanes) lane.lastStep = 12;
    Lane(pattern, 1, kLaneGate).steps[0] = 1;
    const MidiFileData file = Export(pattern);
    OXO_EXPECT(Ticks(file, 36) == std::vector<long long>({0, 12 * kStep, 24 * kStep, 36 * kStep}));
    OXO_EXPECT(Ticks(file, 37) == std::vector<long long>({0, 16 * kStep, 32 * kStep}));
    OXO_EXPECT_EQ(EndTick(pattern), 48 * kStep);
    // Past 16 bars: the longest gate row only.
    for (LaneDoc &lane : pattern.pads[0].lanes) lane.lastStep = 63;
    for (LaneDoc &lane : pattern.pads[1].lanes) lane.lastStep = 64;
    OXO_EXPECT_EQ(EndTick(pattern), 64 * kStep);
    // Nothing to play: the pattern's length, no note.
    const PatternDoc empty = MakeDefaultPattern(0);
    OXO_EXPECT(Export(empty).notes.empty());
    OXO_EXPECT_EQ(EndTick(empty), 16 * kStep);
}

OXO_TEST(MidiExportFollowsDirectionAndResolution) {
    PatternDoc pattern = MakeDefaultPattern(0);
    pattern.direction = oxo::engine::kPatternDirectionBackward;
    Lane(pattern, 0, kLaneGate).steps[0] = 1;
    MidiFileData file = Export(pattern);
    OXO_EXPECT(Ticks(file, 36) == std::vector<long long>({15 * kStep}));
    pattern.direction = oxo::engine::kPatternDirectionPingPong; // 30-step period
    Lane(pattern, 0, kLaneGate).steps[0] = 0;
    Lane(pattern, 0, kLaneGate).steps[15] = 1;
    file = Export(pattern);
    OXO_EXPECT(Ticks(file, 36) == std::vector<long long>({15 * kStep}));
    OXO_EXPECT_EQ(EndTick(pattern), 30 * kStep);
    pattern = MakeDefaultPattern(0);
    pattern.resolution = 216; // 1/16T: a step = 160 ticks
    Lane(pattern, 0, kLaneGate).steps[2] = 1;
    file = Export(pattern);
    OXO_EXPECT(Ticks(file, 36) == std::vector<long long>({320}));
}
