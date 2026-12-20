// MIDI file -> pattern (DrumsCore/MidiImport.hpp). Fixtures: two 1-bar
// clips exported by Live (SMF 0, 96 PPQ): `live_clip.mid` = 60 every beat,
// 64 on 2 and 4, 69 every 16th (velocities 25 25 100 100); the other the
// same without 60.

#include "TestFramework.hpp"

#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

#include "../DrumsCore/MidiImport.hpp"

using namespace oxo::drums;

namespace {

std::array<int, kPadsPerEngine> DefaultKeys() {
    std::array<int, kPadsPerEngine> keys{};
    for (int pad = 0; pad < kPadsPerEngine; ++pad) keys[(std::size_t)pad] = oxo::sampler::DefaultPadKey(pad);
    return keys;
}

MidiImportResult ImportFixture(const std::string &name) {
    const std::optional<std::vector<std::uint8_t>> bytes = ReadFileBytes("fixtures/" + name);
    if (!bytes) return {};
    return ImportMidiPattern(bytes->data(), bytes->size(), DefaultKeys(), 0);
}

// A tiny SMF writer: one track per call of Track(), events at absolute ticks.
struct SmfBuilder {
    struct Event {
        long long tick;
        std::vector<std::uint8_t> bytes;
    };
    int ppq = 96;
    std::vector<std::vector<Event>> tracks{{}};

    SmfBuilder &Note(long long tick, int note, long long length, int velocity = 100, int channel = 0) {
        tracks.back().push_back({tick, {(std::uint8_t)(0x90 | channel), (std::uint8_t)note, (std::uint8_t)velocity}});
        tracks.back().push_back({tick + length, {(std::uint8_t)(0x80 | channel), (std::uint8_t)note, 64}});
        return *this;
    }
    SmfBuilder &TimeSignature(int numerator, int power) {
        tracks.back().push_back({0, {0xFF, 0x58, 4, (std::uint8_t)numerator, (std::uint8_t)power, 24, 8}});
        return *this;
    }
    SmfBuilder &Track() {
        tracks.push_back({});
        return *this;
    }
    static void Vlq(std::vector<std::uint8_t> &out, std::uint32_t value) {
        std::uint8_t buffer[4];
        int count = 0;
        do {
            buffer[count++] = value & 0x7F;
            value >>= 7;
        } while (value != 0);
        while (count-- > 0) out.push_back((std::uint8_t)(buffer[count] | (count > 0 ? 0x80 : 0)));
    }
    static void Be(std::vector<std::uint8_t> &out, std::uint32_t value, int bytes) {
        for (int i = bytes - 1; i >= 0; --i) out.push_back((std::uint8_t)(value >> (8 * i)));
    }
    std::vector<std::uint8_t> Bytes() const {
        std::vector<std::uint8_t> out = {'M', 'T', 'h', 'd'};
        Be(out, 6, 4);
        Be(out, tracks.size() > 1 ? 1 : 0, 2);
        Be(out, (std::uint32_t)tracks.size(), 2);
        Be(out, (std::uint32_t)ppq, 2);
        for (std::vector<Event> events : tracks) {
            std::stable_sort(events.begin(), events.end(), [](const Event &a, const Event &b) { return a.tick < b.tick; });
            std::vector<std::uint8_t> body;
            long long tick = 0;
            for (const Event &event : events) {
                Vlq(body, (std::uint32_t)(event.tick - tick));
                tick = event.tick;
                body.insert(body.end(), event.bytes.begin(), event.bytes.end());
            }
            body.insert(body.end(), {0x00, 0xFF, 0x2F, 0x00});
            out.insert(out.end(), {'M', 'T', 'r', 'k'});
            Be(out, (std::uint32_t)body.size(), 4);
            out.insert(out.end(), body.begin(), body.end());
        }
        return out;
    }
    MidiImportResult Import() const {
        const std::vector<std::uint8_t> bytes = Bytes();
        return ImportMidiPattern(bytes.data(), bytes.size(), DefaultKeys(), 3);
    }
};

const LaneDoc &Lane(const MidiImportResult &result, int pad, int lane) {
    return result.pattern.pads[(std::size_t)pad].lanes[(std::size_t)lane];
}

std::vector<int> GateSteps(const MidiImportResult &result, int pad) {
    std::vector<int> steps;
    const LaneDoc &gate = Lane(result, pad, kLaneGate);
    for (int s = 0; s < kStepCount; ++s) {
        if (gate.steps[(std::size_t)s] > 0) steps.push_back(s);
    }
    return steps;
}

} // namespace

OXO_TEST(MidiImportLiveClipLandsTheCWindowOnThePads) {
    const MidiImportResult result = ImportFixture("live_clip.mid");
    OXO_EXPECT(result.status == MidiImportStatus::kSuccess);
    OXO_EXPECT_EQ(result.transpose, -24); // 60 = our 36
    OXO_EXPECT_EQ(result.resolution, 16);
    OXO_EXPECT_EQ(result.bars, 1);
    OXO_EXPECT_EQ(result.steps, 16);
    OXO_EXPECT_EQ(result.skippedRange + result.skippedLength + result.merged, 0);
    OXO_EXPECT_EQ(result.placed, 4 + 2 + 16);
    OXO_EXPECT(GateSteps(result, 0) == std::vector<int>({0, 4, 8, 12}));
    OXO_EXPECT(GateSteps(result, 4) == std::vector<int>({4, 12}));
    OXO_EXPECT_EQ((int)GateSteps(result, 9).size(), 16);
    // Velocities as played, every note one step, no groove, every lane 16 long.
    const int accents[4] = {25, 25, 100, 100};
    for (int s = 0; s < 16; ++s) {
        OXO_EXPECT_EQ(Lane(result, 9, kLaneVelocity).steps[(std::size_t)s], accents[s % 4]);
        OXO_EXPECT_EQ(Lane(result, 9, kLaneGate).steps[(std::size_t)s], 1);
        OXO_EXPECT_EQ(Lane(result, 9, kLaneShift).steps[(std::size_t)s], 0);
    }
    for (const PadLanesDoc &pad : result.pattern.pads) {
        for (const LaneDoc &lane : pad.lanes) OXO_EXPECT_EQ(lane.lastStep, 16);
    }
    OXO_EXPECT_EQ(result.pattern.name, std::string("1"));
}

OXO_TEST(MidiImportClipWithoutItsCStillUsesTheCWindow) {
    const MidiImportResult result = ImportFixture("live_clip_no_kick.mid");
    OXO_EXPECT(result.status == MidiImportStatus::kSuccess);
    OXO_EXPECT_EQ(result.transpose, -24);
    OXO_EXPECT(GateSteps(result, 4) == std::vector<int>({4, 12})); // 64 -> pad 5
    OXO_EXPECT_EQ((int)GateSteps(result, 9).size(), 16);           // 69 -> pad 10
    OXO_EXPECT(GateSteps(result, 0).empty());
}

OXO_TEST(MidiImportWindowTieRules) {
    // Inside 36..51 and 48..63: offset 0 wins the tie.
    MidiImportResult result = SmfBuilder().Note(0, 48, 24).Note(24, 50, 24).Import();
    OXO_EXPECT_EQ(result.transpose, 0);
    OXO_EXPECT(GateSteps(result, 12) == std::vector<int>({0}));
    // Inside 48..63 and 60..75, not 36..51: the higher C.
    result = SmfBuilder().Note(0, 60, 24).Note(24, 63, 24).Import();
    OXO_EXPECT_EQ(result.transpose, -24);
    OXO_EXPECT(GateSteps(result, 0) == std::vector<int>({0}));
    // Most hits in 24..39 with one under 36: +12.
    result = SmfBuilder().Note(0, 24, 24).Note(24, 30, 24).Note(48, 38, 24).Import();
    OXO_EXPECT_EQ(result.transpose, 12);
    OXO_EXPECT(GateSteps(result, 0) == std::vector<int>({0}));
    // The window cannot hold them all: the rest is skipped.
    result = SmfBuilder().Note(0, 36, 24).Note(24, 37, 24).Note(48, 80, 24).Import();
    OXO_EXPECT_EQ(result.transpose, 0);
    OXO_EXPECT_EQ(result.skippedRange, 1);
    OXO_EXPECT_EQ(result.placed, 2);
}

OXO_TEST(MidiImportKeepsTheGrooveInShift) {
    // 16ths, the off-beats 6 ticks late (25% of a step), one 1 tick early.
    SmfBuilder smf;
    for (int s = 0; s < 16; ++s) smf.Note(s * 24 + (s % 2 == 1 ? 6 : 0), 42, 12);
    smf.Note(4 * 96 - 1, 36, 12); // just before the loop end: wraps to step 1
    MidiImportResult result = smf.Import();
    OXO_EXPECT_EQ(result.resolution, 16); // swung 16ths stay 1/16
    OXO_EXPECT_EQ(result.bars, 1);
    OXO_EXPECT_EQ(Lane(result, 6, kLaneShift).steps[1], 25);
    OXO_EXPECT_EQ(Lane(result, 6, kLaneShift).steps[2], 0);
    OXO_EXPECT(GateSteps(result, 0) == std::vector<int>({0}));
    OXO_EXPECT_EQ(Lane(result, 0, kLaneShift).steps[0], -4);
    // 1 tick of 24 = 4%: kept; under the threshold (3%): none.
    result = SmfBuilder().Note(0, 36, 12).Note(48, 36, 12).Note(97, 38, 12).Import();
    OXO_EXPECT_EQ(Lane(result, 2, kLaneShift).steps[4], 4);
    SmfBuilder fine;
    fine.ppq = 960;
    fine.Note(0, 36, 120).Note(240 * 4 + 5, 38, 120);
    result = fine.Import();
    OXO_EXPECT_EQ(Lane(result, 2, kLaneShift).steps[4], 0); // 5 ticks of 240 = 2%
}

OXO_TEST(MidiImportInfersTripletsAndThirtySeconds) {
    SmfBuilder triplets;
    for (int s = 0; s < 12; ++s) triplets.Note(s * 32, 42, 16); // 1/8T over one bar at 96 PPQ
    MidiImportResult result = triplets.Import();
    OXO_EXPECT_EQ(result.resolution, 216);
    OXO_EXPECT_EQ(result.steps, 24); // a bar of 1/16T
    OXO_EXPECT_EQ((int)GateSteps(result, 6).size(), 12);
    OXO_EXPECT_EQ(GateSteps(result, 6)[1], 2);

    SmfBuilder rolls;
    for (int s = 0; s < 32; ++s) rolls.Note(s * 12, 38, 6); // 1/32 over one bar
    rolls.Note(4 * 96, 36, 12);                              // + bar 2, bar 5: 1/32 = 4 bars max
    rolls.Note(16 * 96, 36, 12);
    result = rolls.Import();
    OXO_EXPECT_EQ(result.resolution, 32);
    OXO_EXPECT_EQ(result.bars, 4);
    OXO_EXPECT_EQ(result.steps, 128);
    OXO_EXPECT_EQ(result.skippedLength, 1);
    OXO_EXPECT_EQ((int)GateSteps(result, 2).size(), 32);

    // One flam in a 1/16 clip keeps 1/16 (the louder hit holds the step).
    SmfBuilder flam;
    for (int s = 0; s < 16; ++s) flam.Note(s * 24, 42, 12, 80);
    flam.Note(12, 42, 6, 120);
    result = flam.Import();
    OXO_EXPECT_EQ(result.resolution, 16);
    OXO_EXPECT_EQ(result.merged, 1);
    OXO_EXPECT_EQ(Lane(result, 6, kLaneVelocity).steps[0], 80);
    OXO_EXPECT_EQ(Lane(result, 6, kLaneVelocity).steps[1], 120); // 12 ticks = half a step: rounds up
}

OXO_TEST(MidiImportLengthsBarsAndSignature) {
    // Lengths to the nearest step, cut by the pad's next note; 10 bars -> 8.
    MidiImportResult result = SmfBuilder()
                                  .Note(0, 36, 24 * 3 + 10)
                                  .Note(24 * 2, 38, 2)
                                  .Note(24 * 8, 36, 24 * 20)
                                  .Note(24 * 10, 36, 24)
                                  .Note(9 * 384, 40, 24)
                                  .Import();
    OXO_EXPECT_EQ(Lane(result, 0, kLaneGate).steps[0], 3);
    OXO_EXPECT_EQ(Lane(result, 2, kLaneGate).steps[2], 1);
    OXO_EXPECT_EQ(Lane(result, 0, kLaneGate).steps[8], 2);
    OXO_EXPECT_EQ(result.bars, 8);
    OXO_EXPECT_EQ(result.steps, 128);
    OXO_EXPECT_EQ(result.skippedLength, 1);
    // 3/4: 12 steps a bar; a 2-bar clip = 24.
    result = SmfBuilder().TimeSignature(3, 2).Note(0, 36, 24).Note(288 + 24, 38, 24).Import();
    OXO_EXPECT_EQ(result.bars, 2);
    OXO_EXPECT_EQ(result.steps, 24);
    // Several tracks (SMF 1) and channels merge.
    result = SmfBuilder().Note(0, 36, 24).Track().Note(24, 38, 24, 100, 9).Import();
    OXO_EXPECT_EQ(result.placed, 2);
    OXO_EXPECT(GateSteps(result, 2) == std::vector<int>({1}));
}

OXO_TEST(MidiImportRejectsWhatItCannotRead) {
    const std::uint8_t junk[] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 0, 0};
    OXO_EXPECT(ImportMidiPattern(junk, sizeof junk, DefaultKeys(), 0).status == MidiImportStatus::kNotMidi);
    SmfBuilder smpte;
    smpte.ppq = 0xE728; // -25 fps, 40 ticks a frame
    smpte.Note(0, 36, 24);
    OXO_EXPECT(smpte.Import().status == MidiImportStatus::kUnsupported);
    OXO_EXPECT(SmfBuilder().Import().status == MidiImportStatus::kNoNotes);
    // Running status, a note-on at velocity 0 = note-off, a truncated track.
    std::vector<std::uint8_t> bytes = SmfBuilder().Bytes();
    bytes.resize(bytes.size() - 4); // drop the end of track
    const std::uint8_t body[] = {0x00, 0x90, 36, 100, 0x18, 38, 90, 0x0C, 36, 0, 0x0C, 38, 0};
    bytes.insert(bytes.end(), body, body + sizeof body);
    const std::size_t lengthAt = 14 + 4;
    const std::uint32_t length = (std::uint32_t)(bytes.size() - lengthAt - 4);
    for (int i = 0; i < 4; ++i) bytes[lengthAt + (std::size_t)i] = (std::uint8_t)(length >> (8 * (3 - i)));
    const MidiImportResult result = ImportMidiPattern(bytes.data(), bytes.size(), DefaultKeys(), 0);
    OXO_EXPECT(result.status == MidiImportStatus::kSuccess);
    OXO_EXPECT(GateSteps(result, 0) == std::vector<int>({0}));
    OXO_EXPECT(GateSteps(result, 2) == std::vector<int>({1}));
    OXO_EXPECT_EQ(Lane(result, 0, kLaneGate).steps[0], 2); // 36 ticks = 1.5 steps
    OXO_EXPECT_EQ(Lane(result, 2, kLaneVelocity).steps[1], 90);
}
