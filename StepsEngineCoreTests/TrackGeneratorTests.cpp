#include "TestFramework.hpp"

#include "../StepsEngineCore/TrackGenerator.hpp"

using oxo::engine::ConfigSnapshot;
using oxo::engine::GeneratedEvents;
using oxo::engine::GenerateTrackEvents;
using oxo::engine::StepLengthBeatsForResolution;
using oxo::engine::SwingDelayBeatsForRawStep;
using oxo::engine::TrackConfig;
using oxo::engine::kStepCount;

namespace {

// Track 0 in FIX mode (all fix steps set, chord values 0 -> middle C),
// velocity 100, length 100, resolution 16 (step = 0.25 beats). Gates off.
ConfigSnapshot MakeFixConfig() {
    ConfigSnapshot config;
    config.trackCount = 1;
    TrackConfig &track = config.tracks[0];
    for (int i = 0; i < kStepCount; i++) {
        track.fixSteps[i] = 1;
        track.velocitySteps[i] = 100;
        track.lengthSteps[i] = 100;
    }
    return config;
}

// Same but following the note pool (fix off) with pool {60, 64, 67}.
ConfigSnapshot MakePoolConfig() {
    ConfigSnapshot config = MakeFixConfig();
    TrackConfig &track = config.tracks[0];
    for (int i = 0; i < kStepCount; i++) {
        track.fixSteps[i] = 0;
    }
    config.notePool[0] = 60;
    config.notePool[1] = 64;
    config.notePool[2] = 67;
    config.notePoolCount = 3;
    return config;
}

GeneratedEvents &SharedEvents() {
    static GeneratedEvents events;
    events.Clear();
    return events;
}

} // namespace

OXO_TEST(NoEventsWithoutGates) {
    ConfigSnapshot config = MakeFixConfig();
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 4.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 0);
    OXO_EXPECT_EQ(events.ccIntentCount, 0);
    OXO_EXPECT_EQ(events.cutIntentCount, 0);
}

OXO_TEST(FixStepEmitsMiddleC) {
    ConfigSnapshot config = MakeFixConfig();
    config.tracks[0].gateSteps[0] = 1;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.0, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[0].durationBeats, 0.25, 1.0e-12);
    OXO_EXPECT_EQ(events.stepIntents[0].noteCount, 1);
    OXO_EXPECT_EQ((int)events.stepIntents[0].notes[0], 60);
    OXO_EXPECT_EQ((int)events.stepIntents[0].velocity, 100);
    OXO_EXPECT_EQ(events.stepIntents[0].stepGlobal, 0LL);
    OXO_EXPECT_EQ(events.stepIntents[0].tieMode, 0);
}

OXO_TEST(StepBeatsFollowResolution) {
    ConfigSnapshot config = MakeFixConfig();
    for (int i = 0; i < kStepCount; i++) {
        config.tracks[0].gateSteps[i] = 1;
    }
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 4);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.0, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[1].startBeat, 0.25, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[2].startBeat, 0.5, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[3].startBeat, 0.75, 1.0e-12);
}

OXO_TEST(StepLengthDecodesDottedAndTripletEncoding) {
    OXO_EXPECT_NEAR(StepLengthBeatsForResolution(16), 0.25, 1.0e-12);
    OXO_EXPECT_NEAR(StepLengthBeatsForResolution(116), 0.375, 1.0e-12);
    OXO_EXPECT_NEAR(StepLengthBeatsForResolution(216), 1.0 / 6.0, 1.0e-12);
    OXO_EXPECT_NEAR(StepLengthBeatsForResolution(1), 4.0, 1.0e-12);
    OXO_EXPECT_NEAR(StepLengthBeatsForResolution(101), 6.0, 1.0e-12);
    OXO_EXPECT_NEAR(StepLengthBeatsForResolution(201), 8.0 / 3.0, 1.0e-12);
    OXO_EXPECT_NEAR(StepLengthBeatsForResolution(232), 1.0 / 12.0, 1.0e-12);
    // Unknown modifier falls back to straight; base < 1 clamps to 1/1.
    OXO_EXPECT_NEAR(StepLengthBeatsForResolution(316), 0.25, 1.0e-12);
    OXO_EXPECT_NEAR(StepLengthBeatsForResolution(0), 4.0, 1.0e-12);
    OXO_EXPECT_NEAR(StepLengthBeatsForResolution(100), 6.0, 1.0e-12);
}

OXO_TEST(DottedResolutionStepBeats) {
    ConfigSnapshot config = MakeFixConfig();
    config.tracks[0].resolution = 116; // 1/16D = 0.375 beats per step
    for (int i = 0; i < kStepCount; i++) {
        config.tracks[0].gateSteps[i] = 1;
    }
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.5, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 4);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.0, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[1].startBeat, 0.375, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[2].startBeat, 0.75, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[3].startBeat, 1.125, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[0].durationBeats, 0.375, 1.0e-12);
}

OXO_TEST(TripletResolutionStepBeats) {
    ConfigSnapshot config = MakeFixConfig();
    config.tracks[0].resolution = 216; // 1/16T = 1/6 beats per step
    for (int i = 0; i < kStepCount; i++) {
        config.tracks[0].gateSteps[i] = 1;
    }
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 6);
    for (int i = 0; i < 6; i++) {
        OXO_EXPECT_NEAR(events.stepIntents[i].startBeat, (double)i / 6.0, 1.0e-12);
    }
    OXO_EXPECT_NEAR(events.stepIntents[0].durationBeats, 1.0 / 6.0, 1.0e-12);
}

OXO_TEST(SwingIgnoresDottedAndTripletResolutions) {
    OXO_EXPECT_NEAR(SwingDelayBeatsForRawStep(1, 16, 75), 0.125, 1.0e-12);
    OXO_EXPECT_NEAR(SwingDelayBeatsForRawStep(1, 116, 75), 0.0, 1.0e-12);
    OXO_EXPECT_NEAR(SwingDelayBeatsForRawStep(1, 216, 75), 0.0, 1.0e-12);
}

OXO_TEST(EmptyNotePoolProducesNoNotes) {
    ConfigSnapshot config = MakePoolConfig();
    config.notePoolCount = 0;
    config.tracks[0].gateSteps[0] = 1;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 0);
}

OXO_TEST(NotePoolInRangeIndexPicksPoolNote) {
    ConfigSnapshot config = MakePoolConfig();
    config.tracks[0].gateSteps[0] = 1;
    config.tracks[0].noteStepChordValues[0][0] = 1;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_EQ((int)events.stepIntents[0].notes[0], 64);
}

OXO_TEST(FillModeCircularWrapsPool) {
    ConfigSnapshot config = MakePoolConfig();
    config.tracks[0].fillMode = oxo::engine::kFillModeCircular;
    config.tracks[0].gateSteps[0] = 1;
    config.tracks[0].noteStepChordValues[0][0] = 3;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_EQ((int)events.stepIntents[0].notes[0], 60);
}

OXO_TEST(FillModeOctUpShiftsWrappedNotes) {
    ConfigSnapshot config = MakePoolConfig();
    config.tracks[0].fillMode = oxo::engine::kFillModeCircularOctUp;
    config.tracks[0].gateSteps[0] = 1;
    config.tracks[0].noteStepChordValues[0][0] = 3;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_EQ((int)events.stepIntents[0].notes[0], 72);
}

OXO_TEST(FillModeOctDownShiftsWrappedNotes) {
    ConfigSnapshot config = MakePoolConfig();
    config.tracks[0].fillMode = oxo::engine::kFillModeCircularOctDown;
    config.tracks[0].gateSteps[0] = 1;
    config.tracks[0].noteStepChordValues[0][0] = 3;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_EQ((int)events.stepIntents[0].notes[0], 48);
}

OXO_TEST(FillModeEmptySkipsWrappedNotes) {
    ConfigSnapshot config = MakePoolConfig();
    config.tracks[0].fillMode = oxo::engine::kFillModeEmpty;
    config.tracks[0].gateSteps[0] = 1;
    config.tracks[0].noteStepChordValues[0][0] = 3;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 0);
}

OXO_TEST(OctaveLaneAndTrackTransformsShiftNote) {
    ConfigSnapshot config = MakeFixConfig();
    TrackConfig &track = config.tracks[0];
    track.gateSteps[0] = 1;
    track.octaveSteps[0] = 1;
    track.trackOctave = 1;
    track.trackTranspose = 7;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_EQ((int)events.stepIntents[0].notes[0], 60 + 12 + 12 + 7);
}

OXO_TEST(OutputChordAddsIntervalsAndDedupes) {
    ConfigSnapshot config = MakeFixConfig();
    TrackConfig &track = config.tracks[0];
    track.gateSteps[0] = 1;
    track.outputChordCount = 3;
    track.outputChordIntervals[0] = 4;
    track.outputChordIntervals[1] = 7;
    track.outputChordIntervals[2] = 0; // duplicate of root, dropped
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_EQ(events.stepIntents[0].noteCount, 3);
    OXO_EXPECT_EQ((int)events.stepIntents[0].notes[0], 60);
    OXO_EXPECT_EQ((int)events.stepIntents[0].notes[1], 64);
    OXO_EXPECT_EQ((int)events.stepIntents[0].notes[2], 67);
}

// OXO DRUMS: kStepChordNoteLimit 1 (a pad's chord = outputChordIntervals):
// a larger per-step count clamps to the one note.
OXO_TEST(StepChordIsOneNote) {
    ConfigSnapshot config = MakeFixConfig();
    TrackConfig &track = config.tracks[0];
    track.gateSteps[0] = 1;
    track.noteStepChordCounts[0] = 2;
    track.noteStepChordValues[0][0] = 4;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_EQ(events.stepIntents[0].noteCount, 1);
    OXO_EXPECT_EQ((int)events.stepIntents[0].notes[0], 64);
}

OXO_TEST(ZeroVelocitySuppressesNoteButKeepsCC) {
    ConfigSnapshot config = MakeFixConfig();
    TrackConfig &track = config.tracks[0];
    track.gateSteps[0] = 1;
    track.velocitySteps[0] = 0;
    track.ccSteps[0][0] = 65;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 0);
    OXO_EXPECT_EQ(events.ccIntentCount, 1);
    OXO_EXPECT_EQ((int)events.ccIntents[0].value, 64);
}

OXO_TEST(ZeroLengthActsAsOnePercentGate) {
    ConfigSnapshot config = MakeFixConfig();
    config.tracks[0].gateSteps[0] = 1;
    config.tracks[0].lengthSteps[0] = 0;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_NEAR(events.stepIntents[0].durationBeats, 0.0025, 1.0e-12);
}

OXO_TEST(LengthLaneScalesDuration) {
    ConfigSnapshot config = MakeFixConfig();
    config.tracks[0].gateSteps[0] = 1;
    config.tracks[0].lengthSteps[0] = 50;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_NEAR(events.stepIntents[0].durationBeats, 0.125, 1.0e-12);
}

OXO_TEST(TieModeMarksOpenEndedGroup) {
    ConfigSnapshot config = MakeFixConfig();
    config.tracks[0].gateSteps[0] = 1;
    config.tracks[0].tieSteps[0] = 1;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_EQ(events.stepIntents[0].tieMode, 1);
    OXO_EXPECT_NEAR(events.stepIntents[0].durationBeats, 0.0, 1.0e-12);
}

OXO_TEST(ProbabilityHalfCyclesByGateLoop) {
    ConfigSnapshot config = MakeFixConfig();
    config.tracks[0].gateSteps[0] = 1;
    config.tracks[0].probabilitySteps[0] = 1; // 1/2 slot A: loops 0, 2, ...
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 8.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.0, 1.0e-12);

    config.tracks[0].probabilitySteps[0] = 2; // 1/2 slot B: loops 1, 3, ...
    events.Clear();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 8.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 4.0, 1.0e-12);
}

OXO_TEST(ProbabilityCyclesByGateLoopWhenPatternIsShorter) {
    ConfigSnapshot config = MakeFixConfig();
    TrackConfig &track = config.tracks[0];
    track.stepCount = 8; // 2-beat pattern at 1/16 resolution
    track.probabilityStepCount = 8;
    track.gateSteps[0] = 1;
    track.probabilitySteps[0] = 3; // 1/4 slot A: loops 0, 4, ...

    GeneratedEvents &events = SharedEvents();
    events.Clear();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 16.0, false, events);

    OXO_EXPECT_EQ(events.stepIntentCount, 2);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.0, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[1].startBeat, 8.0, 1.0e-12);
}

// A 2-bar pattern: every note with the same value plays in the same loop,
// whichever bar it sits in (bar-based cycles silenced the second bar's).
OXO_TEST(ProbabilityTreatsEveryNoteOfALongPatternAlike) {
    ConfigSnapshot config = MakeFixConfig();
    TrackConfig &track = config.tracks[0];
    track.stepCount = 32;
    track.probabilityStepCount = 32;
    track.gateSteps[4] = 1;
    track.gateSteps[20] = 1;
    track.probabilitySteps[4] = 3;  // 1/4
    track.probabilitySteps[20] = 3; // 1/4

    GeneratedEvents &events = SharedEvents();
    events.Clear();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 64.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 4);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 1.0, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[1].startBeat, 5.0, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[2].startBeat, 33.0, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[3].startBeat, 37.0, 1.0e-12);

    track.probabilitySteps[20] = 4; // 2/4: the second loop only
    events.Clear();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 32.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 2);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 1.0, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[1].startBeat, 13.0, 1.0e-12);
}

OXO_TEST(ProbabilityEighthCyclesFirstAndLastBar) {
    ConfigSnapshot config = MakeFixConfig();
    config.tracks[0].gateSteps[0] = 1;
    config.tracks[0].probabilitySteps[0] = 7; // 1/8: loops 1, 9, ...
    GeneratedEvents &events = SharedEvents();
    events.Clear();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 64.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 2);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.0, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[1].startBeat, 32.0, 1.0e-12);

    config.tracks[0].probabilitySteps[0] = 8; // 8/8: loops 8, 16, ...
    events.Clear();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 64.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 2);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 28.0, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[1].startBeat, 60.0, 1.0e-12);
}

OXO_TEST(SwingDelaysOffbeatSteps) {
    ConfigSnapshot config = MakeFixConfig();
    config.swingPercent = 75;
    for (int i = 0; i < kStepCount; i++) {
        config.tracks[0].gateSteps[i] = 1;
    }
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 4);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.0, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[1].startBeat, 0.375, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[2].startBeat, 0.5, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[3].startBeat, 0.875, 1.0e-12);
}

OXO_TEST(SwungStepFiresInRangeContainingSwungBeat) {
    ConfigSnapshot config = MakeFixConfig();
    config.swingPercent = 75;
    config.tracks[0].gateSteps[1] = 1; // nominal 0.25, swung 0.375
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 0.3, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 0);
    events.Clear();
    GenerateTrackEvents(config, 0, 0.0, 0.3, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.375, 1.0e-12);
}

OXO_TEST(MutedTrackEmitsCutsOnly) {
    ConfigSnapshot config = MakeFixConfig();
    TrackConfig &track = config.tracks[0];
    track.mute = true;
    track.gateSteps[0] = 1;
    track.ccSteps[0][0] = 65;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 0);
    OXO_EXPECT_EQ(events.ccIntentCount, 0);
    OXO_EXPECT_EQ(events.cutIntentCount, 4);
    OXO_EXPECT_NEAR(events.cutIntents[0].beat, 0.0, 1.0e-12);
    OXO_EXPECT_NEAR(events.cutIntents[3].beat, 0.75, 1.0e-12);
}

OXO_TEST(CCLanesEmitWithoutGate) {
    ConfigSnapshot config = MakeFixConfig();
    TrackConfig &track = config.tracks[0];
    track.ccSteps[0][0] = 1;    // lane value 1 -> wire value 0
    track.ccSteps[1][2] = 128;  // lane value 128 -> wire value 127
    track.ccNumber[0] = 20;
    track.ccNumber[1] = 21;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 0);
    OXO_EXPECT_EQ(events.ccIntentCount, 2);
    OXO_EXPECT_EQ((int)events.ccIntents[0].controller, 20);
    OXO_EXPECT_EQ((int)events.ccIntents[0].value, 0);
    OXO_EXPECT_NEAR(events.ccIntents[0].beat, 0.0, 1.0e-12);
    OXO_EXPECT_EQ((int)events.ccIntents[1].controller, 21);
    OXO_EXPECT_EQ((int)events.ccIntents[1].value, 127);
    OXO_EXPECT_NEAR(events.ccIntents[1].beat, 0.5, 1.0e-12);
}

// OXO SAMPLE divergence: lane values above 128 (wire values 128..200, the
// ±100 control lanes' upper half) set BIT 6 OF THE CONTROLLER byte and
// subtract 128 from the data byte, so both stay 7-bit clean.
OXO_TEST(CCLaneWireValueSplitsHighBankIntoControllerBit6) {
    ConfigSnapshot config = MakeFixConfig();
    TrackConfig &track = config.tracks[0];
    track.ccSteps[0][0] = 129;  // lane 129 -> wire 128 -> high bank, value 0
    track.ccSteps[1][0] = 201;  // lane 201 -> wire 200 -> high bank, value 72
    track.ccNumber[0] = 5;
    track.ccNumber[1] = 11;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 0.25, false, events);
    OXO_EXPECT_EQ(events.ccIntentCount, 2);
    OXO_EXPECT_EQ((int)events.ccIntents[0].controller, 5 | 0x40);
    OXO_EXPECT_EQ((int)events.ccIntents[0].value, 0);
    OXO_EXPECT_EQ((int)events.ccIntents[1].controller, 11 | 0x40);
    OXO_EXPECT_EQ((int)events.ccIntents[1].value, 72);

    // The low-bank boundary stays untouched: wire 127 rides controller 5.
    events.Clear();
    track.ccSteps[0][0] = 128;
    track.ccSteps[1][0] = 0;
    GenerateTrackEvents(config, 0, 0.0, 0.0, 0.25, false, events);
    OXO_EXPECT_EQ(events.ccIntentCount, 1);
    OXO_EXPECT_EQ((int)events.ccIntents[0].controller, 5);
    OXO_EXPECT_EQ((int)events.ccIntents[0].value, 127);

    // Out-of-range lane values clamp to 201 instead of overflowing.
    events.Clear();
    track.ccSteps[0][0] = 999;
    GenerateTrackEvents(config, 0, 0.0, 0.0, 0.25, false, events);
    OXO_EXPECT_EQ(events.ccIntentCount, 1);
    OXO_EXPECT_EQ((int)events.ccIntents[0].controller, 5 | 0x40);
    OXO_EXPECT_EQ((int)events.ccIntents[0].value, 72);
}

OXO_TEST(RetriggerEmitsCurrentStepAtRangeStart) {
    ConfigSnapshot config = MakeFixConfig();
    config.tracks[0].gateSteps[0] = 1;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.1, 0.25, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 0);
    events.Clear();
    GenerateTrackEvents(config, 0, 0.0, 0.1, 0.25, true, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.1, 1.0e-12);
    OXO_EXPECT_EQ(events.stepIntents[0].stepGlobal, 0LL);
}

OXO_TEST(RetriggerDoesNotDuplicateStepInsideRange) {
    ConfigSnapshot config = MakeFixConfig();
    config.tracks[0].gateSteps[0] = 1;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 0.25, true, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.0, 1.0e-12);
}

OXO_TEST(AnchorOffsetsStepNumbering) {
    ConfigSnapshot config = MakeFixConfig();
    config.tracks[0].gateSteps[0] = 1;
    GeneratedEvents &events = SharedEvents();
    // Anchor at beat 1: step 0 sits at beat 1; raw step 0 becomes index 12.
    GenerateTrackEvents(config, 0, 1.0, 0.0, 2.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 1.0, 1.0e-12);
    OXO_EXPECT_EQ(events.stepIntents[0].stepGlobal, 0LL);
}

OXO_TEST(LaneLengthsCycleIndependently) {
    ConfigSnapshot config = MakeFixConfig();
    TrackConfig &track = config.tracks[0];
    track.gateSteps[4] = 1;
    track.noteStepChordValues[0][0] = 0; // fix: 60
    track.noteStepChordValues[4][0] = 5; // fix: 65
    GeneratedEvents &events = SharedEvents();
    // Notes lane cut to 4 steps: step 4 reads notes index 0 -> 60.
    track.notesStepCount = 4;
    GenerateTrackEvents(config, 0, 0.0, 0.0, 4.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_EQ((int)events.stepIntents[0].notes[0], 60);
    // Full-length notes lane: step 4 reads notes index 4 -> 65.
    track.notesStepCount = kStepCount;
    events.Clear();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 4.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
    OXO_EXPECT_EQ((int)events.stepIntents[0].notes[0], 65);
}

OXO_TEST(LaneWindowLongerThan16DoesNotWrapAt16) {
    ConfigSnapshot config = MakeFixConfig();
    TrackConfig &track = config.tracks[0];
    track.stepCount = 24;
    track.tieStepCount = 24;
    track.notesStepCount = 24;
    track.octaveStepCount = 24;
    track.velocityStepCount = 24;
    track.lengthStepCount = 24;
    track.probabilityStepCount = 24;
    track.ccStepCount[0] = 24;
    track.ccStepCount[1] = 24;
    track.gateSteps[4] = 1;
    track.gateSteps[20] = 1;
    track.noteStepChordValues[4][0] = 4;   // 64 at beat 1.0
    track.noteStepChordValues[20][0] = 9;  // 69 at beat 5.0

    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 6.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 2);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 1.0, 1.0e-12);
    OXO_EXPECT_EQ((int)events.stepIntents[0].notes[0], 64);
    OXO_EXPECT_NEAR(events.stepIntents[1].startBeat, 5.0, 1.0e-12);
    OXO_EXPECT_EQ((int)events.stepIntents[1].notes[0], 69);
}

OXO_TEST(TrackBeyondTrackCountIsSilent) {
    ConfigSnapshot config = MakeFixConfig();
    config.tracks[1] = config.tracks[0];
    config.tracks[1].gateSteps[0] = 1;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 1, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 0);
    config.trackCount = 2;
    GenerateTrackEvents(config, 1, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 1);
}

// Fix config with a 4-step gate window where step i emits note 60 + i, so the
// emitted pitch identifies the position that played.
static ConfigSnapshot MakeDirectionConfig(int direction) {
    ConfigSnapshot config = MakeFixConfig();
    TrackConfig &track = config.tracks[0];
    track.direction = direction;
    track.stepCount = 4;
    track.tieStepCount = 4;
    track.notesStepCount = 4;
    track.octaveStepCount = 4;
    track.velocityStepCount = 4;
    track.lengthStepCount = 4;
    track.probabilityStepCount = 4;
    track.ccStepCount[0] = 4;
    track.ccStepCount[1] = 4;
    for (int i = 0; i < 4; i++) {
        track.gateSteps[i] = 1;
        track.noteStepChordValues[i][0] = i;
    }
    return config;
}

OXO_TEST(BackwardStartsAtLastStepAndDecrements) {
    ConfigSnapshot config = MakeDirectionConfig(oxo::engine::kPatternDirectionBackward);
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 2.0, false, events);
    // Ticks 0..7 -> positions 3 2 1 0 3 2 1 0.
    OXO_EXPECT_EQ(events.stepIntentCount, 8);
    const int expected[8] = { 63, 62, 61, 60, 63, 62, 61, 60 };
    for (int i = 0; i < 8; i++) {
        OXO_EXPECT_EQ((int)events.stepIntents[i].notes[0], expected[i]);
    }
}

OXO_TEST(PingPongPlaysEndsOnce) {
    ConfigSnapshot config = MakeDirectionConfig(oxo::engine::kPatternDirectionPingPong);
    GeneratedEvents &events = SharedEvents();
    // Period 2N-2 = 6: positions 0 1 2 3 2 1 | 0 1 ...
    GenerateTrackEvents(config, 0, 0.0, 0.0, 2.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 8);
    const int expected[8] = { 60, 61, 62, 63, 62, 61, 60, 61 };
    for (int i = 0; i < 8; i++) {
        OXO_EXPECT_EQ((int)events.stepIntents[i].notes[0], expected[i]);
    }
}

OXO_TEST(PingPong2PlaysEndsTwice) {
    ConfigSnapshot config = MakeDirectionConfig(oxo::engine::kPatternDirectionPingPong2);
    GeneratedEvents &events = SharedEvents();
    // Period 2N = 8: positions 0 1 2 3 3 2 1 0 | 0 1 ...
    GenerateTrackEvents(config, 0, 0.0, 0.0, 2.5, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 10);
    const int expected[10] = { 60, 61, 62, 63, 63, 62, 61, 60, 60, 61 };
    for (int i = 0; i < 10; i++) {
        OXO_EXPECT_EQ((int)events.stepIntents[i].notes[0], expected[i]);
    }
}

OXO_TEST(RandomStaysInGateWindowAndIsDeterministic) {
    ConfigSnapshot config = MakeDirectionConfig(oxo::engine::kPatternDirectionRandom);
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 4.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 16);
    int firstPass[16] = {};
    bool sawVariation = false;
    for (int i = 0; i < 16; i++) {
        int note = (int)events.stepIntents[i].notes[0];
        OXO_EXPECT(note >= 60 && note <= 63);
        firstPass[i] = note;
        if (note != firstPass[0]) {
            sawVariation = true;
        }
    }
    OXO_EXPECT(sawVariation);

    // Re-evaluating in split ranges reproduces the exact same sequence.
    events.Clear();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.3, false, events);
    GenerateTrackEvents(config, 0, 0.0, 1.3, 4.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 16);
    for (int i = 0; i < 16; i++) {
        OXO_EXPECT_EQ((int)events.stepIntents[i].notes[0], firstPass[i]);
    }
}

OXO_TEST(RandomDrawsUniformIndexPerLaneWindow) {
    ConfigSnapshot config = MakeDirectionConfig(oxo::engine::kPatternDirectionRandom);
    TrackConfig &track = config.tracks[0];
    // Notes window 3 inside gate window 4: the shared per-tick draw is taken
    // modulo EACH lane's own window, not gate-position mod lane count.
    track.notesStepCount = 3;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 4.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 16);
    for (int i = 0; i < 16; i++) {
        long long draw = oxo::engine::RandomStepPosition(events.stepIntents[i].stepGlobal, 0);
        int expectedNote = 60 + (int)(draw % 3);
        OXO_EXPECT_EQ((int)events.stepIntents[i].notes[0], expectedNote);
    }
}

OXO_TEST(RandomRespectsGateLane) {
    ConfigSnapshot config = MakeDirectionConfig(oxo::engine::kPatternDirectionRandom);
    TrackConfig &track = config.tracks[0];
    track.gateSteps[1] = 0;
    track.gateSteps[2] = 0;
    track.gateSteps[3] = 0;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 8.0, false, events);
    OXO_EXPECT(events.stepIntentCount > 0);
    for (int i = 0; i < events.stepIntentCount; i++) {
        OXO_EXPECT_EQ((int)events.stepIntents[i].notes[0], 60);
    }
}

OXO_TEST(SmartRandomExhaustsLaneWindowPerBlock) {
    ConfigSnapshot config = MakeDirectionConfig(oxo::engine::kPatternDirectionSmartRandom);
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 4.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 16);

    for (int block = 0; block < 4; block++) {
        bool seen[4] = { false, false, false, false };
        for (int i = 0; i < 4; i++) {
            int note = (int)events.stepIntents[block * 4 + i].notes[0];
            int index = note - 60;
            OXO_EXPECT(index >= 0 && index < 4);
            OXO_EXPECT(!seen[index]);
            seen[index] = true;
        }
    }
}

OXO_TEST(SmartRandomStaysDeterministicAcrossSplitRanges) {
    ConfigSnapshot config = MakeDirectionConfig(oxo::engine::kPatternDirectionSmartRandom);
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 4.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 16);
    int firstPass[16] = {};
    for (int i = 0; i < 16; i++) {
        firstPass[i] = (int)events.stepIntents[i].notes[0];
    }

    events.Clear();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.3, false, events);
    GenerateTrackEvents(config, 0, 0.0, 1.3, 4.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 16);
    for (int i = 0; i < 16; i++) {
        OXO_EXPECT_EQ((int)events.stepIntents[i].notes[0], firstPass[i]);
    }
}

OXO_TEST(SmartRandomUsesLaneWindowPermutation) {
    ConfigSnapshot config = MakeDirectionConfig(oxo::engine::kPatternDirectionSmartRandom);
    TrackConfig &track = config.tracks[0];
    // Notes window 3 inside gate window 4: smart-random permutation runs in
    // EACH lane's own window.
    track.notesStepCount = 3;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 4.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 16);
    for (int i = 0; i < 16; i++) {
        int laneIndex = oxo::engine::SmartRandomLaneIndex(events.stepIntents[i].stepGlobal, 3, 0);
        int expectedNote = 60 + laneIndex;
        OXO_EXPECT_EQ((int)events.stepIntents[i].notes[0], expectedNote);
    }
}

OXO_TEST(PingPongProbabilityFollowsGateLoop) {
    ConfigSnapshot config = MakeDirectionConfig(oxo::engine::kPatternDirectionPingPong);
    TrackConfig &track = config.tracks[0];
    track.gateSteps[1] = 0;
    track.gateSteps[2] = 0;
    track.gateSteps[3] = 0;
    track.probabilitySteps[0] = 1; // 1/2 slot A: loops 0, 2, ...
    GeneratedEvents &events = SharedEvents();
    // One ping-pong loop = there and back (6 steps = 1.5 beats): position 0
    // plays once per loop, loops 0 and 2 admitted.
    GenerateTrackEvents(config, 0, 0.0, 0.0, 4.5, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 2);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.0, 1.0e-12);
    OXO_EXPECT_NEAR(events.stepIntents[1].startBeat, 3.0, 1.0e-12);
}

OXO_TEST(GateLoopIndexFollowsDirection) {
    using oxo::engine::GateLoopIndex;
    OXO_EXPECT_EQ(GateLoopIndex(0, 16, oxo::engine::kPatternDirectionForward), 0);
    OXO_EXPECT_EQ(GateLoopIndex(15, 16, oxo::engine::kPatternDirectionForward), 0);
    OXO_EXPECT_EQ(GateLoopIndex(16, 16, oxo::engine::kPatternDirectionBackward), 1);
    OXO_EXPECT_EQ(GateLoopIndex(-1, 16, oxo::engine::kPatternDirectionForward), -1);
    OXO_EXPECT_EQ(GateLoopIndex(5, 4, oxo::engine::kPatternDirectionPingPong), 0);
    OXO_EXPECT_EQ(GateLoopIndex(6, 4, oxo::engine::kPatternDirectionPingPong), 1);
    OXO_EXPECT_EQ(GateLoopIndex(7, 4, oxo::engine::kPatternDirectionPingPong2), 0);
    OXO_EXPECT_EQ(GateLoopIndex(8, 4, oxo::engine::kPatternDirectionPingPong2), 1);
    OXO_EXPECT_EQ(GateLoopIndex(3, 1, oxo::engine::kPatternDirectionPingPong), 3);
}

OXO_TEST(BackwardRunsEachLaneInItsOwnWindow) {
    ConfigSnapshot config = MakeDirectionConfig(oxo::engine::kPatternDirectionBackward);
    TrackConfig &track = config.tracks[0];
    // Notes lane cut to 3 steps: it runs ITS OWN backward loop 2 1 0 2...
    // (not gate-position mod 3).
    track.notesStepCount = 3;
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 4);
    const int expected[4] = { 62, 61, 60, 62 };
    for (int i = 0; i < 4; i++) {
        OXO_EXPECT_EQ((int)events.stepIntents[i].notes[0], expected[i]);
    }
}

// The user-visible case: a lane window LARGER than the gate window must use
// its full range (and start at its own last step on transport start).
OXO_TEST(BackwardUsesFullLaneWindowLargerThanGate) {
    ConfigSnapshot config = MakeDirectionConfig(oxo::engine::kPatternDirectionBackward);
    TrackConfig &track = config.tracks[0];
    track.stepCount = 2; // gate window 2, notes window stays 4
    GeneratedEvents &events = SharedEvents();
    GenerateTrackEvents(config, 0, 0.0, 0.0, 1.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 4);
    // Notes index 3 2 1 0: the first tick reads the notes lane's LAST step.
    const int expected[4] = { 63, 62, 61, 60 };
    for (int i = 0; i < 4; i++) {
        OXO_EXPECT_EQ((int)events.stepIntents[i].notes[0], expected[i]);
    }
}

// FIX has no window of its own: it is read at the NOTES index, so a fixed
// step stays glued to its NOTES step under any direction.
OXO_TEST(FixLaneFollowsNotesIndexUnderDirection) {
    ConfigSnapshot config = MakeDirectionConfig(oxo::engine::kPatternDirectionBackward);
    TrackConfig &track = config.tracks[0];
    config.notePoolCount = 0;       // empty pool: pool-following steps are silent
    track.notesStepCount = 3;       // polymetric NOTES window inside gate window 4
    for (int i = 0; i < 4; i++) {
        track.fixSteps[i] = 0;
    }
    track.fixSteps[2] = 1;          // only NOTES index 2 is fixed
    track.noteStepChordValues[2][0] = 5; // fixed note 65
    GeneratedEvents &events = SharedEvents();
    // Backward notes loop 2 1 0: index 2 plays at ticks 0, 3, 6 -> beats
    // 0.0, 0.75, 1.5; every other tick is silent (empty pool).
    GenerateTrackEvents(config, 0, 0.0, 0.0, 2.0, false, events);
    OXO_EXPECT_EQ(events.stepIntentCount, 3);
    OXO_EXPECT_NEAR(events.stepIntents[0].startBeat, 0.0, 1.0e-12);
    OXO_EXPECT_EQ((int)events.stepIntents[0].notes[0], 65);
    OXO_EXPECT_NEAR(events.stepIntents[1].startBeat, 0.75, 1.0e-12);
    OXO_EXPECT_EQ((int)events.stepIntents[1].notes[0], 65);
    OXO_EXPECT_NEAR(events.stepIntents[2].startBeat, 1.5, 1.0e-12);
    OXO_EXPECT_EQ((int)events.stepIntents[2].notes[0], 65);
}
