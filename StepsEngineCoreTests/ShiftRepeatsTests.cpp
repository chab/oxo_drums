// OXO DRUMS: the SHIFT and REPEATS lanes (TrackGenerator + the RangeDriver's
// ownership spans).

#include "TestFramework.hpp"

#include "../StepsEngineCore/RangeDriver.hpp"

using oxo::engine::ConfigSnapshot;
using oxo::engine::ConfigTimeline;
using oxo::engine::GeneratedEvents;
using oxo::engine::GenerateTrackEvents;
using oxo::engine::NoteReconciler;
using oxo::engine::OutEventKind;
using oxo::engine::OutEvents;
using oxo::engine::RangeDriverConfig;
using oxo::engine::TimelineEntry;
using oxo::engine::TrackConfig;
using oxo::engine::kStepCount;

namespace {

// Track 0, FIX notes at 60, velocity 100, length 100, 1/16 (0.25 beats).
ConfigSnapshot MakeConfig(int rootNote = 60) {
    ConfigSnapshot config;
    config.trackCount = 1;
    TrackConfig &track = config.tracks[0];
    for (int i = 0; i < kStepCount; i++) {
        track.fixSteps[i] = 1;
        track.velocitySteps[i] = 100;
        track.lengthSteps[i] = 100;
        track.noteStepChordValues[i][0] = rootNote - 60;
    }
    track.ccNumber[0] = 0;
    track.ccNumber[1] = 0;
    return config;
}

GeneratedEvents &Events() {
    static GeneratedEvents events;
    events.Clear();
    return events;
}

void Generate(const ConfigSnapshot &config, double start, double end, GeneratedEvents &events,
              bool retrigger = false, double ownStart = -oxo::engine::kTimelineUnboundedBeat,
              double ownEnd = oxo::engine::kTimelineUnboundedBeat, double anchor = 0.0) {
    GenerateTrackEvents(config, 0, anchor, start, end, retrigger, events, ownStart, ownEnd);
}

} // namespace

OXO_TEST(ShiftLateMovesTheWholeStep) {
    ConfigSnapshot config = MakeConfig();
    TrackConfig &track = config.tracks[0];
    track.gateSteps[1] = 1;
    track.shiftSteps[1] = 50;
    track.ccNumber[0] = 1;
    track.ccSteps[0][1] = 51;
    GeneratedEvents &events = Events();
    Generate(config, 0.0, 1.0, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.375, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[0].durationBeats, 0.25, 1.0e-12);
    OXO_EXPECT_EQ(events.ccIntentCount, 1);
    OXO_EXPECT_NEAR(events.ccIntents[0].beat, 0.375, 1.0e-12);
}

OXO_TEST(ShiftEarlyFiresInThePreviousRange) {
    ConfigSnapshot config = MakeConfig();
    config.tracks[0].gateSteps[4] = 1;
    config.tracks[0].shiftSteps[4] = -40;
    GeneratedEvents &events = Events();
    Generate(config, 0.0, 1.0, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.9, 1.0e-12);
    OXO_EXPECT_EQ(events.stepIntents[0].stepGlobal, 4LL);
    GeneratedEvents &next = Events();
    Generate(config, 1.0, 2.0, next);
    OXO_EXPECT_EQ(next.stepIntentCount, 0);
}

OXO_TEST(ShiftedStepsComeOutInBeatOrder) {
    ConfigSnapshot config = MakeConfig();
    TrackConfig &track = config.tracks[0];
    track.gateSteps[1] = 1;
    track.shiftSteps[1] = 90;  // 0.475
    track.gateSteps[2] = 1;
    track.shiftSteps[2] = -90; // 0.275
    GeneratedEvents &events = Events();
    Generate(config, 0.0, 1.0, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 2);
    OXO_EXPECT_EQ(events.stepIntents[0].stepGlobal, 2LL);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.275, 1.0e-12);
    OXO_EXPECT_EQ(events.stepIntents[1].stepGlobal, 1LL);
    OXO_EXPECT_NEAR(events.stepIntents[1].startBeat, 0.475, 1.0e-12);
}

OXO_TEST(ShiftEarlyClampsOntoTheOwnershipStart) {
    ConfigSnapshot config = MakeConfig();
    config.tracks[0].gateSteps[0] = 1;
    config.tracks[0].shiftSteps[0] = -50;
    // The span starting at 4: its step 0 fires ON the start, not before.
    GeneratedEvents &before = Events();
    Generate(config, 3.0, 4.0, before, false, -oxo::engine::kTimelineUnboundedBeat, 4.0);
    OXO_EXPECT_EQ(before.stepIntentCount, 0);
    GeneratedEvents &events = Events();
    Generate(config, 4.0, 5.0, events, false, 4.0);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 4.0, 1.0e-12);
    // Inside the span, the next loop's step 0 plays early for real.
    GeneratedEvents &loop = Events();
    Generate(config, 7.0, 8.0, loop, false, 4.0);
    OXO_EXPECT_EQ(loop.stepIntentCount, 1);
    OXO_EXPECT_NEAR(loop.stepIntents[0].startBeat, 7.875, 1.0e-12);
}

OXO_TEST(ShiftLateHitPastTheOwnershipEndIsDropped) {
    ConfigSnapshot config = MakeConfig();
    config.tracks[0].gateSteps[1] = 1;
    config.tracks[0].shiftSteps[1] = 60; // 0.4
    GeneratedEvents &events = Events();
    Generate(config, 0.0, 1.0, events, false, -oxo::engine::kTimelineUnboundedBeat, 0.3);
    OXO_EXPECT_EQ(events.stepIntentCount, 0);
}

OXO_TEST(TransportStartFiresAnEarlyFirstStepAtTheStart) {
    ConfigSnapshot config = MakeConfig();
    config.tracks[0].gateSteps[0] = 1;
    config.tracks[0].shiftSteps[0] = -30;
    GeneratedEvents &events = Events();
    Generate(config, 0.0, 1.0, events, true);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.0, 1.0e-12);
    OXO_EXPECT_EQ(events.stepIntents[0].stepGlobal, 0LL);
}

OXO_TEST(RepeatsSplitTheStepAndTheLastHitSustains) {
    ConfigSnapshot config = MakeConfig();
    TrackConfig &track = config.tracks[0];
    track.gateSteps[0] = 2; // a 2-step note
    track.repeatsSteps[0] = 4;
    track.tieSteps[0] = 1;  // HOLD: only the last hit holds
    track.ccNumber[0] = 1;
    track.ccSteps[0][0] = 51;
    GeneratedEvents &events = Events();
    Generate(config, 0.0, 1.0, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 4);
    for (int hit = 0; hit < 4; ++hit) {
        OXO_EXPECT_NEAR(events.stepIntents[hit].startBeat, 0.0625 * hit, 1.0e-12);
    }
    for (int hit = 0; hit < 3; ++hit) {
        OXO_EXPECT_NEAR(events.stepIntents[hit].durationBeats, 0.0625, 1.0e-12);
        OXO_EXPECT_EQ(events.stepIntents[hit].tieMode, 0);
    }
    OXO_EXPECT_EQ(events.stepIntents[3].tieMode, 1);
    OXO_EXPECT_EQ(events.ccIntentCount, 1);
}

OXO_TEST(RepeatsLastHitCarriesTheNoteLength) {
    ConfigSnapshot config = MakeConfig();
    config.tracks[0].gateSteps[0] = 2;
    config.tracks[0].repeatsSteps[0] = 2;
    GeneratedEvents &events = Events();
    Generate(config, 0.0, 1.0, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 2);
    OXO_EXPECT_NEAR(events.stepIntents[0].durationBeats, 0.125, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[1].startBeat, 0.125, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[1].durationBeats, 0.25 + 0.125, 1.0e-12);
}

OXO_TEST(RepeatsSpanRangesOnce) {
    ConfigSnapshot config = MakeConfig();
    config.tracks[0].gateSteps[0] = 1;
    config.tracks[0].repeatsSteps[0] = 4;
    config.tracks[0].shiftSteps[0] = 20; // hits at 0.05, 0.1125, 0.175, 0.2375
    int total = 0;
    for (double start = 0.0; start < 1.0; start += 0.1) {
        GeneratedEvents &events = Events();
        Generate(config, start, start + 0.1, events);
        total += events.stepIntentCount;
    }
    OXO_EXPECT_EQ(total, 4);
}

OXO_TEST(RetriggerCollapsesPastHitsIntoOne) {
    ConfigSnapshot config = MakeConfig();
    config.tracks[0].gateSteps[0] = 1;
    config.tracks[0].repeatsSteps[0] = 4; // 0, 0.0625 past; 0.125, 0.1875 ahead
    GeneratedEvents &events = Events();
    Generate(config, 0.1, 0.25, events, true);
    OXO_EXPECT_EQ(events.stepIntentCount, 3);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.1, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[1].startBeat, 0.125, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[2].startBeat, 0.1875, 1.0e-12);
}

OXO_TEST(RetriggerPrefersTheEarlyNextStep) {
    ConfigSnapshot config = MakeConfig();
    config.tracks[0].gateSteps[0] = 1;
    config.tracks[0].gateSteps[1] = 1;
    config.tracks[0].shiftSteps[1] = -40; // 0.15, before the 0.2 start
    GeneratedEvents &events = Events();
    Generate(config, 0.2, 0.5, events, true);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.2, 1.0e-12);
    OXO_EXPECT_EQ(events.stepIntents[0].stepGlobal, 1LL);
}

// A launch at beat 4: the outgoing pattern never plays the incoming one's
// early step 0, the incoming one fires it ON the boundary, then loops early.
OXO_TEST(LaunchBoundaryOwnsShiftedSteps) {
    ConfigSnapshot a = MakeConfig(60);
    a.tracks[0].gateSteps[0] = 1;
    a.tracks[0].shiftSteps[0] = -50;
    ConfigSnapshot b = MakeConfig(72);
    b.tracks[0].gateSteps[0] = 1;
    b.tracks[0].shiftSteps[0] = -50;
    static ConfigTimeline timeline;
    timeline.Reset(a);
    static TimelineEntry entry;
    entry.effectiveBeat = 4.0;
    entry.hasConfig = true;
    entry.config = b;
    OXO_EXPECT(timeline.Insert(entry));
    NoteReconciler reconciler;
    RangeDriverConfig driver;
    static OutEvents out;
    int aOns = 0, bOns = 0;
    double bBeats[4] = {};
    for (double start = 0.5; start < 8.0; start += 0.5) {
        out.Clear();
        oxo::engine::ProcessWallRange(timeline, reconciler, driver, start, start + 0.5, out);
        for (int i = 0; i < out.count; i++) {
            if (out.events[i].kind != OutEventKind::NoteOn) continue;
            if (out.events[i].data1 == 60) ++aOns;
            if (out.events[i].data1 == 72 && bOns < 4) bBeats[bOns++] = out.events[i].beat;
        }
    }
    OXO_EXPECT_EQ(aOns, 0);
    OXO_EXPECT_EQ(bOns, 2);
    OXO_EXPECT_NEAR(bBeats[0], 4.0, 1.0e-9);
    OXO_EXPECT_NEAR(bBeats[1], 7.875, 1.0e-9);
}
