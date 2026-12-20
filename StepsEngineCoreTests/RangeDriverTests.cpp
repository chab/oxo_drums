#include "TestFramework.hpp"

#include "../StepsEngineCore/RangeDriver.hpp"

using oxo::engine::ConfigSnapshot;
using oxo::engine::ConfigTimeline;
using oxo::engine::NoteReconciler;
using oxo::engine::OutEvent;
using oxo::engine::OutEventKind;
using oxo::engine::OutEvents;
using oxo::engine::RangeDriverConfig;
using oxo::engine::TimelineEntry;
using oxo::engine::TrackConfig;
using oxo::engine::kStepCount;

namespace {

// Track 0, fix mode, gate on step 0 only, resolution 16 (1 bar = 4 beats,
// step 0 fires at beats 0, 4, 8...). rootNote identifies the config.
ConfigSnapshot MakeConfig(int rootNote, int trackCount = 1) {
    ConfigSnapshot config;
    config.trackCount = trackCount;
    for (int trackIndex = 0; trackIndex < trackCount; trackIndex++) {
        TrackConfig &track = config.tracks[trackIndex];
        for (int i = 0; i < kStepCount; i++) {
            track.fixSteps[i] = 1;
            track.velocitySteps[i] = 100;
            track.lengthSteps[i] = 100;
        }
        track.gateSteps[0] = 1;
        track.noteStepChordValues[0][0] = rootNote - 60 + trackIndex;
        track.channel = (std::uint8_t)trackIndex;
    }
    return config;
}

TimelineEntry MakeLaunchEntry(double beat, const ConfigSnapshot &config,
                              std::uint32_t flushTrackMask = 0) {
    TimelineEntry entry;
    entry.effectiveBeat = beat;
    entry.hasConfig = true;
    entry.flushTrackMask = flushTrackMask;
    entry.config = config;
    return entry;
}

TimelineEntry MakeResyncEntry(double beat) {
    TimelineEntry entry;
    entry.effectiveBeat = beat;
    entry.anchorReset = true;
    entry.flushTrackMask = 0xFFFFFFFFu; // resync flushes all tracks
    return entry;
}

bool EventIs(const OutEvent &event, OutEventKind kind, int note, double beat) {
    return event.kind == kind && (int)event.data1 == note &&
           std::fabs(event.beat - beat) < 1.0e-9;
}

int CountNoteOns(const OutEvents &out) {
    int count = 0;
    for (int i = 0; i < out.count; i++) {
        if (out.events[i].kind == OutEventKind::NoteOn) {
            count++;
        }
    }
    return count;
}

const OutEvent *FirstNoteOn(const OutEvents &out) {
    for (int i = 0; i < out.count; i++) {
        if (out.events[i].kind == OutEventKind::NoteOn) {
            return &out.events[i];
        }
    }
    return nullptr;
}

OutEvents &SharedOut() {
    static OutEvents out;
    out.Clear();
    return out;
}

} // namespace

OXO_TEST(LaunchSwitchesConfigAtTargetZeroOffset) {
    ConfigTimeline timeline;
    timeline.Reset(MakeConfig(60));
    OXO_EXPECT(timeline.Insert(MakeLaunchEntry(4.0, MakeConfig(72))));
    NoteReconciler reconciler;
    RangeDriverConfig driver;
    OutEvents &out = SharedOut();

    ProcessWallRange(timeline, reconciler, driver, 0.0, 4.0, out);
    const OutEvent *firstOn = FirstNoteOn(out);
    OXO_EXPECT(firstOn != nullptr && EventIs(*firstOn, OutEventKind::NoteOn, 60, 0.0));
    OXO_EXPECT_EQ(CountNoteOns(out), 1);

    out.Clear();
    ProcessWallRange(timeline, reconciler, driver, 4.0, 8.0, out);
    const OutEvent *secondOn = FirstNoteOn(out);
    OXO_EXPECT(secondOn != nullptr && EventIs(*secondOn, OutEventKind::NoteOn, 72, 4.0));
    OXO_EXPECT_EQ(CountNoteOns(out), 1);
}

OXO_TEST(LaunchHandsHeldTieOverAtCrossing) {
    // Unmasked crossing (flushTrackMask 0 = flush nothing): the held tie
    // note is NOT cut by the launch; the armed config's first gate releases
    // it via the normal group handover.
    ConfigSnapshot base = MakeConfig(60);
    base.tracks[0].tieSteps[0] = 1; // note 60 held from beat 0
    ConfigTimeline timeline;
    timeline.Reset(base);
    OXO_EXPECT(timeline.Insert(MakeLaunchEntry(4.0, MakeConfig(72))));
    NoteReconciler reconciler;
    RangeDriverConfig driver;
    OutEvents &out = SharedOut();

    ProcessWallRange(timeline, reconciler, driver, 0.0, 4.0, out);
    OXO_EXPECT_EQ(out.count, 1); // held: on(60)@0 only

    out.Clear();
    ProcessWallRange(timeline, reconciler, driver, 4.0, 8.0, out);
    OXO_EXPECT(out.count >= 2);
    OXO_EXPECT(EventIs(out.events[0], OutEventKind::NoteOff, 60, 4.0)); // group handover
    OXO_EXPECT(EventIs(out.events[1], OutEventKind::NoteOn, 72, 4.0));
}

OXO_TEST(LegatoSurvivesLaunchCrossingWhenUnmasked) {
    // The user-facing contract: switching to a pattern whose gate lane is
    // audible must not interrupt a legato-held note. The new pattern's first
    // gate takes over with the legato overlap (on before off).
    ConfigSnapshot base = MakeConfig(60);
    base.tracks[0].tieSteps[0] = 2; // legato hold from beat 0
    ConfigTimeline timeline;
    timeline.Reset(base);
    OXO_EXPECT(timeline.Insert(MakeLaunchEntry(4.0, MakeConfig(72))));
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(0.05);
    RangeDriverConfig driver;
    OutEvents &out = SharedOut();

    ProcessWallRange(timeline, reconciler, driver, 0.0, 4.0, out);
    OXO_EXPECT_EQ(out.count, 1); // held across the launch-free range

    out.Clear();
    ProcessWallRange(timeline, reconciler, driver, 4.0, 8.0, out);
    OXO_EXPECT(out.count >= 2);
    OXO_EXPECT(EventIs(out.events[0], OutEventKind::NoteOn, 72, 4.0)); // no cut at 4.0
    bool foundOverlapOff = false;
    for (int i = 1; i < out.count; i++) {
        if (EventIs(out.events[i], OutEventKind::NoteOff, 60, 4.05)) {
            foundOverlapOff = true;
        }
    }
    OXO_EXPECT(foundOverlapOff);
}

OXO_TEST(NegativeOffsetPlaysArmedConfigEarly) {
    // The launch pre-apply behavior: at -125 ms (0.25 beats at 120 BPM) the
    // armed config's first step emits BEFORE the wall-time target, from the
    // armed data (this was the "missing first step" bug in the legacy path).
    ConfigTimeline timeline;
    timeline.Reset(MakeConfig(60));
    OXO_EXPECT(timeline.Insert(MakeLaunchEntry(4.0, MakeConfig(72))));
    NoteReconciler reconciler;
    RangeDriverConfig driver;
    driver.midiOutOffsetMsByTrack[0] = -125;
    OutEvents &out = SharedOut();

    ProcessWallRange(timeline, reconciler, driver, 0.0, 3.5, out);
    out.Clear();
    ProcessWallRange(timeline, reconciler, driver, 3.5, 4.0, out);
    const OutEvent *on = FirstNoteOn(out);
    OXO_EXPECT(on != nullptr && EventIs(*on, OutEventKind::NoteOn, 72, 3.75));
    OXO_EXPECT_EQ(CountNoteOns(out), 1);
}

OXO_TEST(PositiveOffsetKeepsOldConfigUntilCrossing) {
    // Legacy compromise now fixed: a +125 ms track still plays OLD config
    // data between the wall target and its own crossing, then switches.
    ConfigSnapshot base = MakeConfig(60);
    base.tracks[0].gateSteps[15] = 1; // also fires at musical 3.75, 7.75...
    base.tracks[0].noteStepChordValues[15][0] = 0;
    ConfigTimeline timeline;
    timeline.Reset(base);
    OXO_EXPECT(timeline.Insert(MakeLaunchEntry(4.0, MakeConfig(72))));
    NoteReconciler reconciler;
    RangeDriverConfig driver;
    driver.midiOutOffsetMsByTrack[0] = 125;
    OutEvents &out = SharedOut();

    ProcessWallRange(timeline, reconciler, driver, 0.0, 4.0, out);
    out.Clear();
    // Wall [4.0, 4.5) = musical [3.75, 4.25): old step 15 at musical 3.75
    // emits at wall 4.0 with OLD data; armed step 0 at musical 4.0 emits at
    // wall 4.25 with NEW data.
    ProcessWallRange(timeline, reconciler, driver, 4.0, 4.5, out);
    OXO_EXPECT_EQ(CountNoteOns(out), 2);
    const OutEvent *oldOn = FirstNoteOn(out);
    OXO_EXPECT(oldOn != nullptr && EventIs(*oldOn, OutEventKind::NoteOn, 60, 4.0));
    bool foundNewOn = false;
    for (int i = 0; i < out.count; i++) {
        if (EventIs(out.events[i], OutEventKind::NoteOn, 72, 4.25)) {
            foundNewOn = true;
        }
    }
    OXO_EXPECT(foundNewOn);
}

OXO_TEST(ResyncReanchorsStepNumbering) {
    ConfigTimeline timeline;
    timeline.Reset(MakeConfig(60));
    OXO_EXPECT(timeline.Insert(MakeResyncEntry(6.0))); // mid-bar resync
    NoteReconciler reconciler;
    RangeDriverConfig driver;
    OutEvents &out = SharedOut();

    ProcessWallRange(timeline, reconciler, driver, 4.0, 6.0, out);
    const OutEvent *barOn = FirstNoteOn(out);
    OXO_EXPECT(barOn != nullptr && EventIs(*barOn, OutEventKind::NoteOn, 60, 4.0));

    out.Clear();
    // Step numbering restarts at 6.0: step 0 fires there instead of at 8.0.
    ProcessWallRange(timeline, reconciler, driver, 6.0, 8.0, out);
    const OutEvent *resyncOn = FirstNoteOn(out);
    OXO_EXPECT(resyncOn != nullptr && EventIs(*resyncOn, OutEventKind::NoteOn, 60, 6.0));
    OXO_EXPECT_EQ(CountNoteOns(out), 1);
}

OXO_TEST(NegativeOffsetResyncFiresFirstStepEarly) {
    // The resync pre-apply behavior: the re-anchored step 0 emits |offset|
    // before the wall-time resync target.
    ConfigTimeline timeline;
    timeline.Reset(MakeConfig(60));
    OXO_EXPECT(timeline.Insert(MakeResyncEntry(8.0)));
    NoteReconciler reconciler;
    RangeDriverConfig driver;
    driver.midiOutOffsetMsByTrack[0] = -125;
    OutEvents &out = SharedOut();

    ProcessWallRange(timeline, reconciler, driver, 7.0, 7.5, out);
    out.Clear();
    ProcessWallRange(timeline, reconciler, driver, 7.5, 8.0, out);
    const OutEvent *on = FirstNoteOn(out);
    OXO_EXPECT(on != nullptr && EventIs(*on, OutEventKind::NoteOn, 60, 7.75));
    OXO_EXPECT_EQ(CountNoteOns(out), 1);
}

OXO_TEST(PatternMaskFlushesOnlyMaskedTracks) {
    ConfigSnapshot base = MakeConfig(60, 2);
    base.tracks[0].tieSteps[0] = 1; // track 0 holds note 60
    base.tracks[1].tieSteps[0] = 1; // track 1 holds note 61
    ConfigTimeline timeline;
    timeline.Reset(base);
    ConfigSnapshot armed = MakeConfig(72, 2);
    armed.tracks[0].gateSteps[0] = 0; // silent pattern
    armed.tracks[1].gateSteps[0] = 0;
    OXO_EXPECT(timeline.Insert(MakeLaunchEntry(4.0, armed, 0x2))); // track 1 only
    NoteReconciler reconciler;
    RangeDriverConfig driver;
    OutEvents &out = SharedOut();

    ProcessWallRange(timeline, reconciler, driver, 0.0, 4.0, out);
    out.Clear();
    ProcessWallRange(timeline, reconciler, driver, 4.0, 8.0, out);
    OXO_EXPECT_EQ(out.count, 1);
    OXO_EXPECT(EventIs(out.events[0], OutEventKind::NoteOff, 61, 4.0));
    OXO_EXPECT(reconciler.HasActiveNotes(0)); // unmasked track keeps ringing
    OXO_EXPECT(!reconciler.HasActiveNotes(1));
}

OXO_TEST(RetriggerAtRangeStartRefiresCurrentStep) {
    ConfigTimeline timeline;
    timeline.Reset(MakeConfig(60));
    NoteReconciler reconciler;
    RangeDriverConfig driver;
    driver.retriggerAtRangeStart = true;
    OutEvents &out = SharedOut();

    ProcessWallRange(timeline, reconciler, driver, 0.1, 1.0, out);
    const OutEvent *on = FirstNoteOn(out);
    OXO_EXPECT(on != nullptr && EventIs(*on, OutEventKind::NoteOn, 60, 0.1));
    OXO_EXPECT_EQ(CountNoteOns(out), 1);
}

OXO_TEST(LaunchAndResyncAtSameBeatApplyTogether) {
    ConfigTimeline timeline;
    timeline.Reset(MakeConfig(60));
    OXO_EXPECT(timeline.Insert(MakeLaunchEntry(4.0, MakeConfig(72))));
    OXO_EXPECT(timeline.Insert(MakeResyncEntry(4.0)));
    NoteReconciler reconciler;
    RangeDriverConfig driver;
    OutEvents &out = SharedOut();

    ProcessWallRange(timeline, reconciler, driver, 0.0, 4.0, out);
    out.Clear();
    ProcessWallRange(timeline, reconciler, driver, 4.0, 8.0, out);
    const OutEvent *on = FirstNoteOn(out);
    OXO_EXPECT(on != nullptr && EventIs(*on, OutEventKind::NoteOn, 72, 4.0));
    OXO_EXPECT_EQ(CountNoteOns(out), 1); // no duplicate from the double entry
}

OXO_TEST(PortamentoCCSendsCrossRangeBoundaries) {
    // Legato on step 0 slides into step 1: ON 90% of a step (0.225 at 1/16)
    // after the legato step, OFF 90% of a step after the slide target, both
    // emitted in whichever range contains their beat.
    ConfigSnapshot base = MakeConfig(60);
    base.tracks[0].tieSteps[0] = 2;
    base.tracks[0].gateSteps[1] = 1;
    base.tracks[0].noteStepChordValues[1][0] = 4; // note 64
    base.tracks[0].portamentoCCNumber = 18;
    base.tracks[0].portamentoOnValue = 127;
    base.tracks[0].portamentoOffValue = 0;
    ConfigTimeline timeline;
    timeline.Reset(base);
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(0.01);
    RangeDriverConfig driver;
    OutEvents &out = SharedOut();

    ProcessWallRange(timeline, reconciler, driver, 0.0, 0.2, out);
    OXO_EXPECT_EQ(out.count, 1); // on(60)@0 only, ON not due yet

    out.Clear();
    ProcessWallRange(timeline, reconciler, driver, 0.2, 0.24, out);
    OXO_EXPECT_EQ(out.count, 1);
    OXO_EXPECT_EQ((int)out.events[0].kind, (int)OutEventKind::CC);
    OXO_EXPECT_EQ((int)out.events[0].data1, 18);
    OXO_EXPECT_EQ((int)out.events[0].data2, 127);
    OXO_EXPECT(std::fabs(out.events[0].beat - 0.225) < 1.0e-9);

    out.Clear();
    ProcessWallRange(timeline, reconciler, driver, 0.24, 0.5, out);
    OXO_EXPECT_EQ(out.count, 4);
    OXO_EXPECT(EventIs(out.events[0], OutEventKind::NoteOn, 64, 0.25));
    OXO_EXPECT(EventIs(out.events[1], OutEventKind::NoteOff, 60, 0.26));
    OXO_EXPECT_EQ((int)out.events[2].kind, (int)OutEventKind::CC);
    OXO_EXPECT_EQ((int)out.events[2].data2, 0);
    OXO_EXPECT(std::fabs(out.events[2].beat - 0.475) < 1.0e-9);
    OXO_EXPECT(EventIs(out.events[3], OutEventKind::NoteOff, 64, 0.5));
}

OXO_TEST(CommittedTimelineKeepsBehavior) {
    // Lookups agree before/after CommitUpTo: committing must not change
    // what later ranges play.
    ConfigTimeline timeline;
    timeline.Reset(MakeConfig(60));
    OXO_EXPECT(timeline.Insert(MakeLaunchEntry(4.0, MakeConfig(72))));
    OXO_EXPECT(timeline.Insert(MakeResyncEntry(6.0)));
    NoteReconciler reconciler;
    RangeDriverConfig driver;
    OutEvents &out = SharedOut();

    ProcessWallRange(timeline, reconciler, driver, 0.0, 5.0, out);
    timeline.CommitUpTo(5.0);
    OXO_EXPECT_EQ(timeline.EntryCount(), 1);

    out.Clear();
    ProcessWallRange(timeline, reconciler, driver, 5.0, 8.0, out);
    const OutEvent *on = FirstNoteOn(out);
    OXO_EXPECT(on != nullptr && EventIs(*on, OutEventKind::NoteOn, 72, 6.0));
    OXO_EXPECT_EQ(CountNoteOns(out), 1);
}
