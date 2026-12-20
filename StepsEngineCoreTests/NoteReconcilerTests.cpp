#include "TestFramework.hpp"

#include "../StepsEngineCore/NoteReconciler.hpp"

using oxo::engine::CCIntent;
using oxo::engine::CutIntent;
using oxo::engine::NoteReconciler;
using oxo::engine::OutEvent;
using oxo::engine::OutEventKind;
using oxo::engine::OutEvents;
using oxo::engine::StepIntent;
using oxo::engine::kNoClampBeat;

namespace {

StepIntent MakeStep(double startBeat, double durationBeats, int tieMode,
                    std::initializer_list<int> notes, int trackIndex = 0) {
    StepIntent intent;
    intent.startBeat = startBeat;
    intent.durationBeats = durationBeats;
    intent.tieMode = tieMode;
    intent.trackIndex = trackIndex;
    intent.channel = 0;
    intent.velocity = 100;
    for (int note : notes) {
        intent.notes[intent.noteCount++] = (std::uint8_t)note;
    }
    return intent;
}

bool EventIs(const OutEvent &event, OutEventKind kind, int note, double beat) {
    return event.kind == kind && (int)event.data1 == note &&
           std::fabs(event.beat - beat) < 1.0e-9;
}

StepIntent WithPortamento(StepIntent intent, int cc = 18, int onValue = 127,
                          int offValue = 0, double delayBeats = 0.125) {
    intent.portamentoCC = (std::uint8_t)cc;
    intent.portamentoOnValue = (std::uint8_t)onValue;
    intent.portamentoOffValue = (std::uint8_t)offValue;
    intent.portamentoDelayBeats = delayBeats;
    return intent;
}

bool CCIs(const OutEvent &event, int controller, int value, double beat) {
    return event.kind == OutEventKind::CC && (int)event.data1 == controller &&
           (int)event.data2 == value && std::fabs(event.beat - beat) < 1.0e-9;
}

int CountCCs(const OutEvents &out) {
    int count = 0;
    for (int i = 0; i < out.count; i++) {
        if (out.events[i].kind == OutEventKind::CC) {
            count++;
        }
    }
    return count;
}

OutEvents &SharedOut() {
    static OutEvents out;
    out.Clear();
    return out;
}

} // namespace

OXO_TEST(NaturalNoteLifecyclePairsOnAndOff) {
    NoteReconciler reconciler;
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.2, 0, {60}), out);
    reconciler.EmitDueOffs(0, 1.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 2);
    OXO_EXPECT(EventIs(out.events[0], OutEventKind::NoteOn, 60, 0.0));
    OXO_EXPECT(EventIs(out.events[1], OutEventKind::NoteOff, 60, 0.2));
    OXO_EXPECT(!reconciler.HasActiveNotes(0));
}

OXO_TEST(ChordGroupTurnsOnAndOffTogether) {
    NoteReconciler reconciler;
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.2, 0, {60, 64, 67}), out);
    reconciler.EmitDueOffs(0, 1.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 6);
    OXO_EXPECT(EventIs(out.events[2], OutEventKind::NoteOn, 67, 0.0));
    OXO_EXPECT(EventIs(out.events[3], OutEventKind::NoteOff, 60, 0.2));
    OXO_EXPECT(EventIs(out.events[5], OutEventKind::NoteOff, 67, 0.2));
}

OXO_TEST(DueOffNotEmittedBeforeItsBeat) {
    NoteReconciler reconciler;
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.3, 0, {60}), out);
    reconciler.EmitDueOffs(0, 0.25, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 1);
    OXO_EXPECT(reconciler.HasActiveNotes(0));
}

OXO_TEST(NextGroupCutsUnfinishedNaturalNote) {
    // Swung previous step: natural off due after the next step's beat.
    NoteReconciler reconciler;
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.3, 0, {60}), out);
    reconciler.ProcessStepIntent(MakeStep(0.25, 0.2, 0, {64}), out);
    OXO_EXPECT_EQ(out.count, 3);
    OXO_EXPECT(EventIs(out.events[1], OutEventKind::NoteOff, 60, 0.25));
    OXO_EXPECT(EventIs(out.events[2], OutEventKind::NoteOn, 64, 0.25));
}

OXO_TEST(LateOffFromPreviousRangeClampsToRangeStart) {
    NoteReconciler reconciler;
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.2, 0, {60}), out);
    reconciler.EmitDueOffs(0, 1.0, 0.5, out);
    OXO_EXPECT_EQ(out.count, 2);
    OXO_EXPECT(EventIs(out.events[1], OutEventKind::NoteOff, 60, 0.5));
}

OXO_TEST(TieHoldsUntilNextGroupStarts) {
    NoteReconciler reconciler;
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.0, 1, {60}), out);
    reconciler.EmitDueOffs(0, 0.4, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 1); // no off while tied
    reconciler.ProcessStepIntent(MakeStep(0.5, 0.2, 0, {64}), out);
    OXO_EXPECT_EQ(out.count, 3);
    OXO_EXPECT(EventIs(out.events[1], OutEventKind::NoteOff, 60, 0.5));
    OXO_EXPECT(EventIs(out.events[2], OutEventKind::NoteOn, 64, 0.5));
}

OXO_TEST(LegatoGroupOverlapsNextGroup) {
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(0.01);
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.0, 2, {60}), out);
    reconciler.ProcessStepIntent(MakeStep(0.5, 0.2, 0, {64}), out);
    OXO_EXPECT_EQ(out.count, 2);
    OXO_EXPECT(EventIs(out.events[1], OutEventKind::NoteOn, 64, 0.5)); // no off yet
    reconciler.EmitDueOffs(0, 1.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 4);
    OXO_EXPECT(EventIs(out.events[2], OutEventKind::NoteOff, 60, 0.51));
    OXO_EXPECT(EventIs(out.events[3], OutEventKind::NoteOff, 64, 0.7));
}

OXO_TEST(LegatoChainReleasesGroupsInOrder) {
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(0.01);
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.0, 2, {60}), out);
    reconciler.ProcessStepIntent(MakeStep(0.25, 0.0, 2, {64}), out);
    reconciler.ProcessStepIntent(MakeStep(0.5, 0.2, 0, {67}), out);
    reconciler.EmitDueOffs(0, 1.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 6);
    OXO_EXPECT(EventIs(out.events[0], OutEventKind::NoteOn, 60, 0.0));
    OXO_EXPECT(EventIs(out.events[1], OutEventKind::NoteOn, 64, 0.25));
    OXO_EXPECT(EventIs(out.events[2], OutEventKind::NoteOff, 60, 0.26));
    OXO_EXPECT(EventIs(out.events[3], OutEventKind::NoteOn, 67, 0.5));
    OXO_EXPECT(EventIs(out.events[4], OutEventKind::NoteOff, 64, 0.51));
    OXO_EXPECT(EventIs(out.events[5], OutEventKind::NoteOff, 67, 0.7));
}

OXO_TEST(LegatoIntoSameNoteHoldsWithoutRetrigger) {
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(0.01);
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.0, 2, {60}), out);
    reconciler.ProcessStepIntent(MakeStep(0.5, 0.2, 0, {60}), out);
    reconciler.EmitDueOffs(0, 1.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 2);
    OXO_EXPECT(EventIs(out.events[0], OutEventKind::NoteOn, 60, 0.0));
    OXO_EXPECT(EventIs(out.events[1], OutEventKind::NoteOff, 60, 0.7));
    OXO_EXPECT(!reconciler.HasActiveNotes(0));
}

OXO_TEST(LegatoPartialChordCarriesSharedNotes) {
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(0.01);
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.0, 2, {60, 64}), out);
    reconciler.ProcessStepIntent(MakeStep(0.5, 0.2, 0, {60, 67}), out);
    reconciler.EmitDueOffs(0, 1.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 6);
    OXO_EXPECT(EventIs(out.events[0], OutEventKind::NoteOn, 60, 0.0));
    OXO_EXPECT(EventIs(out.events[1], OutEventKind::NoteOn, 64, 0.0));
    OXO_EXPECT(EventIs(out.events[2], OutEventKind::NoteOn, 67, 0.5));
    OXO_EXPECT(EventIs(out.events[3], OutEventKind::NoteOff, 64, 0.51));
    OXO_EXPECT(EventIs(out.events[4], OutEventKind::NoteOff, 60, 0.7));
    OXO_EXPECT(EventIs(out.events[5], OutEventKind::NoteOff, 67, 0.7));
}

OXO_TEST(LegatoSameNoteAcrossChannelChangeRetriggers) {
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(0.01);
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.0, 2, {60}), out);
    StepIntent second = MakeStep(0.5, 0.2, 0, {60});
    second.channel = 1;
    reconciler.ProcessStepIntent(second, out);
    reconciler.EmitDueOffs(0, 1.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 4);
    OXO_EXPECT(EventIs(out.events[1], OutEventKind::NoteOn, 60, 0.5));
    OXO_EXPECT(EventIs(out.events[2], OutEventKind::NoteOff, 60, 0.51));
    OXO_EXPECT_EQ((int)out.events[2].channel, 0);
    OXO_EXPECT(EventIs(out.events[3], OutEventKind::NoteOff, 60, 0.7));
    OXO_EXPECT_EQ((int)out.events[3].channel, 1);
}

OXO_TEST(LegatoSameNoteChainReleasesAtPitchChange) {
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(0.01);
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.0, 2, {60}), out);
    reconciler.ProcessStepIntent(MakeStep(0.25, 0.0, 2, {60}), out);
    reconciler.ProcessStepIntent(MakeStep(0.5, 0.2, 0, {64}), out);
    reconciler.EmitDueOffs(0, 1.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 4);
    OXO_EXPECT(EventIs(out.events[0], OutEventKind::NoteOn, 60, 0.0));
    OXO_EXPECT(EventIs(out.events[1], OutEventKind::NoteOn, 64, 0.5));
    OXO_EXPECT(EventIs(out.events[2], OutEventKind::NoteOff, 60, 0.51));
    OXO_EXPECT(EventIs(out.events[3], OutEventKind::NoteOff, 64, 0.7));
}

OXO_TEST(StalePendingLegatoReleasedAtNextHandover) {
    // Overlap longer than the step: the old pending group is released at the
    // next handover instead of overlapping forever (legacy behavior).
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(1.0);
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.0, 2, {60}), out);
    reconciler.ProcessStepIntent(MakeStep(0.25, 0.0, 2, {64}), out);
    reconciler.ProcessStepIntent(MakeStep(0.5, 0.2, 0, {67}), out);
    OXO_EXPECT_EQ(out.count, 4);
    OXO_EXPECT(EventIs(out.events[2], OutEventKind::NoteOff, 60, 0.5));
    OXO_EXPECT(EventIs(out.events[3], OutEventKind::NoteOn, 67, 0.5));
}

OXO_TEST(CutStopsTiedNote) {
    NoteReconciler reconciler;
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.0, 1, {60}), out);
    CutIntent cut;
    cut.beat = 0.5;
    cut.trackIndex = 0;
    reconciler.ProcessCutIntent(cut, out);
    OXO_EXPECT_EQ(out.count, 2);
    OXO_EXPECT(EventIs(out.events[1], OutEventKind::NoteOff, 60, 0.5));
    OXO_EXPECT(!reconciler.HasActiveNotes(0));
}

OXO_TEST(CutOnSilentTrackEmitsNothing) {
    NoteReconciler reconciler;
    OutEvents &out = SharedOut();
    CutIntent cut;
    cut.beat = 0.5;
    cut.trackIndex = 0;
    reconciler.ProcessCutIntent(cut, out);
    OXO_EXPECT_EQ(out.count, 0);
}

OXO_TEST(FlushTrackStopsActiveAndPendingLegato) {
    // Stop mid-note with both an active group and a pending legato group.
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(1.0);
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.0, 2, {60}), out);
    reconciler.ProcessStepIntent(MakeStep(0.25, 0.0, 1, {64}), out);
    reconciler.FlushTrack(0, 0.3, out);
    OXO_EXPECT_EQ(out.count, 4);
    OXO_EXPECT(EventIs(out.events[2], OutEventKind::NoteOff, 64, 0.3)); // active group
    OXO_EXPECT(EventIs(out.events[3], OutEventKind::NoteOff, 60, 0.3)); // pending legato
    OXO_EXPECT(!reconciler.HasActiveNotes(0));
    reconciler.EmitDueOffs(0, 10.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 4); // nothing left behind
}

OXO_TEST(FlushTracksHonorsMask) {
    NoteReconciler reconciler;
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.0, 1, {60}, 0), out);
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.0, 1, {64}, 1), out);
    reconciler.FlushTracks(0x2, 0.5, out);
    OXO_EXPECT_EQ(out.count, 3);
    OXO_EXPECT(EventIs(out.events[2], OutEventKind::NoteOff, 64, 0.5));
    OXO_EXPECT(reconciler.HasActiveNotes(0));
    OXO_EXPECT(!reconciler.HasActiveNotes(1));
}

OXO_TEST(FlushAllStopsEveryTrack) {
    NoteReconciler reconciler;
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.0, 1, {60}, 0), out);
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.0, 1, {64}, 2), out);
    reconciler.FlushAll(0.5, out);
    OXO_EXPECT_EQ(out.count, 4);
    OXO_EXPECT(!reconciler.HasActiveNotes(0));
    OXO_EXPECT(!reconciler.HasActiveNotes(2));
}

OXO_TEST(TracksAreIndependent) {
    NoteReconciler reconciler;
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.0, 1, {60}, 0), out);
    reconciler.ProcessStepIntent(MakeStep(0.25, 0.2, 0, {64}, 1), out);
    OXO_EXPECT_EQ(out.count, 2);
    reconciler.EmitDueOffs(1, 1.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 3);
    OXO_EXPECT(EventIs(out.events[2], OutEventKind::NoteOff, 64, 0.45));
    OXO_EXPECT(reconciler.HasActiveNotes(0));
}

OXO_TEST(CCIntentPassesThrough) {
    NoteReconciler reconciler;
    OutEvents &out = SharedOut();
    CCIntent cc;
    cc.beat = 0.25;
    cc.trackIndex = 0;
    cc.channel = 3;
    cc.controller = 20;
    cc.value = 90;
    reconciler.ProcessCCIntent(cc, out);
    OXO_EXPECT_EQ(out.count, 1);
    OXO_EXPECT_EQ((int)out.events[0].kind, (int)OutEventKind::CC);
    OXO_EXPECT_EQ((int)out.events[0].channel, 3);
    OXO_EXPECT_EQ((int)out.events[0].data1, 20);
    OXO_EXPECT_EQ((int)out.events[0].data2, 90);
}

OXO_TEST(ResetDropsStateWithoutEvents) {
    NoteReconciler reconciler;
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(MakeStep(0.0, 0.0, 1, {60}), out);
    reconciler.Reset();
    OXO_EXPECT(!reconciler.HasActiveNotes(0));
    reconciler.EmitDueOffs(0, 10.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 1); // only the original note-on
}

OXO_TEST(PortamentoOnSendsHalfStepAfterLegatoStep) {
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(0.01);
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(WithPortamento(MakeStep(0.0, 0.0, 2, {60})), out);
    reconciler.EmitDueOffs(0, 0.1, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 1); // ON not due yet
    reconciler.EmitDueOffs(0, 0.2, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 2);
    OXO_EXPECT(CCIs(out.events[1], 18, 127, 0.125));
}

OXO_TEST(PortamentoOffSendsHalfStepAfterSlideTarget) {
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(0.01);
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(WithPortamento(MakeStep(0.0, 0.0, 2, {60})), out);
    reconciler.ProcessStepIntent(WithPortamento(MakeStep(0.25, 0.2, 0, {64})), out);
    reconciler.EmitDueOffs(0, 1.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 6);
    OXO_EXPECT(EventIs(out.events[0], OutEventKind::NoteOn, 60, 0.0));
    OXO_EXPECT(CCIs(out.events[1], 18, 127, 0.125));
    OXO_EXPECT(EventIs(out.events[2], OutEventKind::NoteOn, 64, 0.25));
    OXO_EXPECT(EventIs(out.events[3], OutEventKind::NoteOff, 60, 0.26));
    OXO_EXPECT(CCIs(out.events[4], 18, 0, 0.375));
    OXO_EXPECT(EventIs(out.events[5], OutEventKind::NoteOff, 64, 0.45));
}

OXO_TEST(PortamentoStaysOnThroughLegatoRun) {
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(0.01);
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(WithPortamento(MakeStep(0.0, 0.0, 2, {60})), out);
    reconciler.ProcessStepIntent(WithPortamento(MakeStep(0.25, 0.0, 2, {62})), out);
    reconciler.ProcessStepIntent(WithPortamento(MakeStep(0.5, 0.2, 0, {64})), out);
    reconciler.EmitDueOffs(0, 2.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 8);
    OXO_EXPECT_EQ(CountCCs(out), 2); // one ON, one OFF for the whole run
    OXO_EXPECT(CCIs(out.events[1], 18, 127, 0.125));
    OXO_EXPECT(CCIs(out.events[6], 18, 0, 0.625));
}

OXO_TEST(FlushSendsPortamentoOffAfterOnWentOut) {
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(0.01);
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(WithPortamento(MakeStep(0.0, 0.0, 2, {60})), out);
    reconciler.EmitDueOffs(0, 0.2, kNoClampBeat, out);
    reconciler.FlushTrack(0, 0.3, out);
    OXO_EXPECT_EQ(out.count, 4);
    OXO_EXPECT(EventIs(out.events[2], OutEventKind::NoteOff, 60, 0.3));
    OXO_EXPECT(CCIs(out.events[3], 18, 0, 0.3));
    reconciler.EmitDueOffs(0, 10.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 4); // nothing left behind
}

OXO_TEST(FlushCancelsUnsentPortamentoOnSilently) {
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(0.01);
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(WithPortamento(MakeStep(0.0, 0.0, 2, {60})), out);
    reconciler.FlushTrack(0, 0.05, out); // before the ON is due
    OXO_EXPECT_EQ(out.count, 2);
    OXO_EXPECT_EQ(CountCCs(out), 0);
    reconciler.EmitDueOffs(0, 10.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(out.count, 2);
}

OXO_TEST(CutSendsPortamentoOffAfterOnWentOut) {
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(0.01);
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(WithPortamento(MakeStep(0.0, 0.0, 2, {60})), out);
    reconciler.EmitDueOffs(0, 0.2, kNoClampBeat, out);
    CutIntent cut;
    cut.beat = 0.3;
    cut.trackIndex = 0;
    reconciler.ProcessCutIntent(cut, out);
    OXO_EXPECT_EQ(out.count, 4);
    OXO_EXPECT(EventIs(out.events[2], OutEventKind::NoteOff, 60, 0.3));
    OXO_EXPECT(CCIs(out.events[3], 18, 0, 0.3));
}

OXO_TEST(PortamentoOffAddressesLatchedChannel) {
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(0.01);
    OutEvents &out = SharedOut();
    StepIntent first = WithPortamento(MakeStep(0.0, 0.0, 2, {60}));
    first.channel = 2;
    reconciler.ProcessStepIntent(first, out);
    StepIntent second = WithPortamento(MakeStep(0.25, 0.2, 0, {64}));
    second.channel = 5;
    reconciler.ProcessStepIntent(second, out);
    reconciler.EmitDueOffs(0, 1.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(CountCCs(out), 2);
    OXO_EXPECT(CCIs(out.events[1], 18, 127, 0.125));
    OXO_EXPECT_EQ((int)out.events[1].channel, 2);
    OXO_EXPECT(CCIs(out.events[4], 18, 0, 0.375));
    OXO_EXPECT_EQ((int)out.events[4].channel, 2); // ON went to channel 2
}

OXO_TEST(PortamentoOffStillSentWhenFeatureDisabledAtTarget) {
    NoteReconciler reconciler;
    reconciler.SetLegatoOverlapBeats(0.01);
    OutEvents &out = SharedOut();
    reconciler.ProcessStepIntent(WithPortamento(MakeStep(0.0, 0.0, 2, {60})), out);
    StepIntent target = MakeStep(0.25, 0.2, 0, {64}); // portamentoCC = 0
    target.portamentoDelayBeats = 0.125;
    reconciler.ProcessStepIntent(target, out);
    reconciler.EmitDueOffs(0, 1.0, kNoClampBeat, out);
    OXO_EXPECT_EQ(CountCCs(out), 2);
    OXO_EXPECT(CCIs(out.events[4], 18, 0, 0.375)); // latched controller
}
