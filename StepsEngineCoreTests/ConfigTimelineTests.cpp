#include "TestFramework.hpp"

#include "../StepsEngineCore/ConfigTimeline.hpp"

using oxo::engine::ConfigSnapshot;
using oxo::engine::ConfigTimeline;
using oxo::engine::TimelineEntry;

namespace {

// swingPercent doubles as a marker to tell snapshots apart in tests.
ConfigSnapshot MakeSnapshot(int marker) {
    ConfigSnapshot snapshot;
    snapshot.swingPercent = marker;
    return snapshot;
}

TimelineEntry MakeConfigEntry(double beat, int marker) {
    TimelineEntry entry;
    entry.effectiveBeat = beat;
    entry.hasConfig = true;
    entry.config = MakeSnapshot(marker);
    return entry;
}

TimelineEntry MakeAnchorEntry(double beat) {
    TimelineEntry entry;
    entry.effectiveBeat = beat;
    entry.anchorReset = true;
    return entry;
}

ConfigTimeline MakeTimeline(int baseMarker) {
    ConfigTimeline timeline;
    timeline.Reset(MakeSnapshot(baseMarker));
    return timeline;
}

} // namespace

OXO_TEST(ConfigAtBeatReturnsBaseWithoutEntries) {
    ConfigTimeline timeline = MakeTimeline(1);
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(0.0).swingPercent, 1);
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(1000.0).swingPercent, 1);
    OXO_EXPECT_EQ(timeline.EntryCount(), 0);
}

OXO_TEST(ConfigAtBeatIsInclusiveAtEffectiveBeat) {
    ConfigTimeline timeline = MakeTimeline(1);
    OXO_EXPECT(timeline.Insert(MakeConfigEntry(4.0, 2)));
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(3.999).swingPercent, 1);
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(4.0).swingPercent, 2);
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(9.0).swingPercent, 2);
}

OXO_TEST(ConfigAtBeatPicksLatestApplicableEntry) {
    ConfigTimeline timeline = MakeTimeline(1);
    OXO_EXPECT(timeline.Insert(MakeConfigEntry(4.0, 2)));
    OXO_EXPECT(timeline.Insert(MakeConfigEntry(8.0, 3)));
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(2.0).swingPercent, 1);
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(6.0).swingPercent, 2);
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(8.0).swingPercent, 3);
}

OXO_TEST(InsertKeepsEntriesSortedByBeat) {
    ConfigTimeline timeline = MakeTimeline(1);
    OXO_EXPECT(timeline.Insert(MakeConfigEntry(8.0, 3)));
    OXO_EXPECT(timeline.Insert(MakeConfigEntry(4.0, 2)));
    OXO_EXPECT_EQ(timeline.EntryCount(), 2);
    OXO_EXPECT_NEAR(timeline.EntryAt(0).effectiveBeat, 4.0, 1.0e-12);
    OXO_EXPECT_NEAR(timeline.EntryAt(1).effectiveBeat, 8.0, 1.0e-12);
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(6.0).swingPercent, 2);
}

OXO_TEST(SameBeatEntriesApplyInInsertionOrder) {
    ConfigTimeline timeline = MakeTimeline(1);
    OXO_EXPECT(timeline.Insert(MakeConfigEntry(4.0, 2)));
    OXO_EXPECT(timeline.Insert(MakeConfigEntry(4.0, 3)));
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(4.0).swingPercent, 3);
}

OXO_TEST(InsertRejectsWhenFull) {
    ConfigTimeline timeline = MakeTimeline(1);
    for (int i = 0; i < oxo::engine::kTimelineEntryLimit; i++) {
        OXO_EXPECT(timeline.Insert(MakeConfigEntry(4.0 + i, 10 + i)));
    }
    OXO_EXPECT(!timeline.Insert(MakeConfigEntry(100.0, 99)));
    OXO_EXPECT_EQ(timeline.EntryCount(), oxo::engine::kTimelineEntryLimit);
}

OXO_TEST(AnchorBeatTracksResets) {
    ConfigTimeline timeline = MakeTimeline(1);
    OXO_EXPECT(timeline.Insert(MakeAnchorEntry(4.0)));
    OXO_EXPECT_NEAR(timeline.AnchorBeatAt(3.0), 0.0, 1.0e-12);
    OXO_EXPECT_NEAR(timeline.AnchorBeatAt(4.0), 4.0, 1.0e-12);
    OXO_EXPECT_NEAR(timeline.AnchorBeatAt(100.0), 4.0, 1.0e-12);
}

OXO_TEST(AnchorEntryDoesNotChangeConfig) {
    ConfigTimeline timeline = MakeTimeline(1);
    OXO_EXPECT(timeline.Insert(MakeAnchorEntry(4.0)));
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(4.0).swingPercent, 1);
}

OXO_TEST(CommitUpToFoldsConfigAndAnchorIntoBase) {
    ConfigTimeline timeline = MakeTimeline(1);
    OXO_EXPECT(timeline.Insert(MakeConfigEntry(4.0, 2)));
    OXO_EXPECT(timeline.Insert(MakeAnchorEntry(8.0)));
    OXO_EXPECT(timeline.Insert(MakeConfigEntry(12.0, 3)));

    timeline.CommitUpTo(8.0);

    OXO_EXPECT_EQ(timeline.EntryCount(), 1);
    OXO_EXPECT_EQ(timeline.BaseConfig().swingPercent, 2);
    OXO_EXPECT_NEAR(timeline.CommittedAnchorBeat(), 8.0, 1.0e-12);
    // Lookups agree with the pre-commit timeline.
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(9.0).swingPercent, 2);
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(12.0).swingPercent, 3);
    OXO_EXPECT_NEAR(timeline.AnchorBeatAt(9.0), 8.0, 1.0e-12);
}

OXO_TEST(RemoveAtDropsSingleEntry) {
    ConfigTimeline timeline = MakeTimeline(1);
    OXO_EXPECT(timeline.Insert(MakeConfigEntry(4.0, 2)));
    OXO_EXPECT(timeline.Insert(MakeConfigEntry(8.0, 3)));
    OXO_EXPECT(timeline.RemoveAt(0));
    OXO_EXPECT_EQ(timeline.EntryCount(), 1);
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(6.0).swingPercent, 1);
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(8.0).swingPercent, 3);
    OXO_EXPECT(!timeline.RemoveAt(5));
}

OXO_TEST(ClearPendingKeepsCommittedState) {
    ConfigTimeline timeline = MakeTimeline(1);
    OXO_EXPECT(timeline.Insert(MakeConfigEntry(4.0, 2)));
    timeline.CommitUpTo(4.0);
    OXO_EXPECT(timeline.Insert(MakeConfigEntry(8.0, 3)));
    timeline.ClearPending();
    OXO_EXPECT_EQ(timeline.EntryCount(), 0);
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(100.0).swingPercent, 2);
}

OXO_TEST(SetCommittedAnchorBeatMovesAnchorBothWays) {
    ConfigTimeline timeline = MakeTimeline(1);
    // Forward (transport start past song start).
    timeline.SetCommittedAnchorBeat(8.0);
    OXO_EXPECT_NEAR(timeline.CommittedAnchorBeat(), 8.0, 1.0e-12);
    OXO_EXPECT_NEAR(timeline.AnchorBeatAt(9.0), 8.0, 1.0e-12);
    // Backward (host loop wrap re-anchors to an earlier measure).
    timeline.SetCommittedAnchorBeat(4.0);
    OXO_EXPECT_NEAR(timeline.AnchorBeatAt(9.0), 4.0, 1.0e-12);
    // Pending anchor resets still win once crossed.
    OXO_EXPECT(timeline.Insert(MakeAnchorEntry(12.0)));
    OXO_EXPECT_NEAR(timeline.AnchorBeatAt(11.0), 4.0, 1.0e-12);
    OXO_EXPECT_NEAR(timeline.AnchorBeatAt(12.0), 12.0, 1.0e-12);
}

OXO_TEST(SetBaseConfigKeepsPendingEntries) {
    ConfigTimeline timeline = MakeTimeline(1);
    OXO_EXPECT(timeline.Insert(MakeConfigEntry(8.0, 3)));
    timeline.SetBaseConfig(MakeSnapshot(5));
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(0.0).swingPercent, 5);
    OXO_EXPECT_EQ(timeline.ConfigAtBeat(8.0).swingPercent, 3);
}
