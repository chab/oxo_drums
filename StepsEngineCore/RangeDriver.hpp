#pragma once

// RangeDriver: processes one wall-time beat range by combining ConfigTimeline
// lookups, pure per-track generation and the NoteReconciler. This replaces
// the legacy ProcessAppPlayBeatRange launch/resync special cases (pre-apply
// masks, scoped config swaps): every track transitions at its own crossing
// (entryBeat + offsetBeats in wall time) via plain timeline lookups.
//
// Per-track MIDI out offset semantics: a track with offset `off` beats reads
// the musical domain at (wallBeat - off). All emitted OutEvent beats are in
// WALL time (musical beat + off), ready for sample conversion.
//
// Improvement over legacy (intentional): positive-offset tracks now read the
// OLD config until their crossing and flush there, instead of the legacy
// flush-at-target + immediate live-config switch ("positive-offset tracks
// play the last |offset| of the old pattern with new-config data").
//
// Caller contract:
// - Ranges must tile per driver instance (start inclusive, end exclusive).
// - The adapter owns timeline commits: CommitUpTo(wallBeat - maxPositive
//   OffsetBeats) so entries outlive every track's crossing.
// - OutEvents are ordered per track (tracks processed 0..N); the adapter
//   must preserve emission order for events at equal sample times.

#include "EngineTypes.hpp"
#include "ConfigTimeline.hpp"
#include "TrackGenerator.hpp"
#include "NoteReconciler.hpp"

#include <memory>

namespace oxo {
namespace engine {

inline constexpr double kHugeBeat = 1.0e300;

struct RangeDriverConfig {
    int midiOutOffsetMsByTrack[kTrackCount] = {};
    double tempoBPM = 120.0;
    // Transport (re)start / position jump: refire the step containing the
    // range start on every track (legacy lastStepGlobal = LLONG_MIN).
    bool retriggerAtRangeStart = false;
};

// Feeds one segment's generated intents to the reconciler in beat order.
// At equal beats: cut, then CC, then step (legacy emits CC before note-ons
// inside a step tick; muted ticks produce only cuts).
inline void FeedGeneratedEvents(const GeneratedEvents &generated,
                                double offsetBeats,
                                NoteReconciler &reconciler,
                                OutEvents &out) {
    if (generated.overflowed) {
        out.overflowed = true;
    }
    int cutIndex = 0;
    int ccIndex = 0;
    int stepIndex = 0;
    while (cutIndex < generated.cutIntentCount ||
           ccIndex < generated.ccIntentCount ||
           stepIndex < generated.stepIntentCount) {
        double cutBeat = cutIndex < generated.cutIntentCount
            ? generated.cutIntents[cutIndex].beat : kHugeBeat;
        double ccBeat = ccIndex < generated.ccIntentCount
            ? generated.ccIntents[ccIndex].beat : kHugeBeat;
        double stepBeat = stepIndex < generated.stepIntentCount
            ? generated.stepIntents[stepIndex].startBeat : kHugeBeat;

        if (cutBeat <= ccBeat && cutBeat <= stepBeat) {
            CutIntent cut = generated.cutIntents[cutIndex++];
            cut.beat += offsetBeats;
            reconciler.ProcessCutIntent(cut, out);
        } else if (ccBeat <= stepBeat) {
            CCIntent cc = generated.ccIntents[ccIndex++];
            cc.beat += offsetBeats;
            reconciler.EmitDueOffs(cc.trackIndex, cc.beat, kNoClampBeat, out);
            reconciler.ProcessCCIntent(cc, out);
        } else {
            StepIntent step = generated.stepIntents[stepIndex++];
            step.startBeat += offsetBeats;
            reconciler.ProcessStepIntent(step, out);
        }
    }
}

inline void ProcessTrackSegment(const ConfigTimeline &timeline,
                                int trackIndex,
                                double offsetBeats,
                                double segStartMusicalBeat,
                                double segEndMusicalBeat,
                                bool retriggerAtSegmentStart,
                                NoteReconciler &reconciler,
                                OutEvents &out,
                                GeneratedEvents &generated) {
    if (segEndMusicalBeat <= segStartMusicalBeat) {
        return;
    }
    const ConfigSnapshot &config = timeline.ConfigAtBeat(segStartMusicalBeat);
    double anchorBeat = timeline.AnchorBeatAt(segStartMusicalBeat);
    generated.Clear();
    // OXO DRUMS: the config's ownership span bounds SHIFT / REPEATS hits.
    GenerateTrackEvents(config, trackIndex, anchorBeat,
                        segStartMusicalBeat, segEndMusicalBeat,
                        retriggerAtSegmentStart, generated,
                        timeline.ConfigStartAt(segStartMusicalBeat),
                        timeline.NextChangeAfter(segStartMusicalBeat));
    FeedGeneratedEvents(generated, offsetBeats, reconciler, out);
}

inline void ProcessWallRange(const ConfigTimeline &timeline,
                             NoteReconciler &reconciler,
                             const RangeDriverConfig &driver,
                             double wallStartBeat,
                             double wallEndBeat,
                             OutEvents &out,
                             GeneratedEvents &scratch) {
    if (wallEndBeat <= wallStartBeat) {
        return;
    }

    for (int trackIndex = 0; trackIndex < kTrackCount; trackIndex++) {
        double offsetBeats =
            ((double)ClampMIDIOutOffsetMs(driver.midiOutOffsetMsByTrack[trackIndex]) / 1000.0)
            * (driver.tempoBPM / 60.0);
        double shiftedStartBeat = wallStartBeat - offsetBeats;
        double shiftedEndBeat = wallEndBeat - offsetBeats;

        // Late offs from a previous range emit at the range start (legacy
        // minimumSampleTime clamp).
        reconciler.EmitDueOffs(trackIndex, wallStartBeat, wallStartBeat, out);

        double segStartBeat = shiftedStartBeat;
        bool retrigger = driver.retriggerAtRangeStart;

        for (int entryIndex = 0; entryIndex < timeline.EntryCount(); entryIndex++) {
            const TimelineEntry &entry = timeline.EntryAt(entryIndex);
            if (entry.effectiveBeat < shiftedStartBeat) {
                continue; // crossed in a previous range
            }
            if (entry.effectiveBeat >= shiftedEndBeat) {
                break; // crosses in a later range
            }

            ProcessTrackSegment(timeline, trackIndex, offsetBeats,
                                segStartBeat, entry.effectiveBeat,
                                retrigger, reconciler, out, scratch);
            if (entry.effectiveBeat > segStartBeat) {
                segStartBeat = entry.effectiveBeat;
                retrigger = false;
            }

            // Crossing: flush this track's notes at its wall-time crossing
            // only when the entry masks it (0 = flush nothing). Unmasked
            // tracks keep ringing notes; the reconciler finishes or hands
            // them over to the new config's intents (legato survives
            // launches). Resync entries use an all-ones mask.
            bool affectsTrack =
                (entry.flushTrackMask & (1u << (std::uint32_t)trackIndex)) != 0;
            if (affectsTrack) {
                reconciler.FlushTrack(trackIndex, entry.effectiveBeat + offsetBeats, out);
            }
            if (entry.anchorReset) {
                retrigger = true; // refire step 0 even at non-step-aligned targets
            }
        }

        ProcessTrackSegment(timeline, trackIndex, offsetBeats,
                            segStartBeat, shiftedEndBeat,
                            retrigger, reconciler, out, scratch);

        // Offs due inside (or exactly at the end of) this range emit now;
        // an off at exactly wallEndBeat lands at the same wall moment as it
        // would at the next range start.
        reconciler.EmitDueOffs(trackIndex, wallEndBeat, kNoClampBeat, out);
    }
}

// OXO DRUMS: GeneratedEvents is ~50 KB with value-initialized arrays; built
// per track per block it was most of the playing CPU. The audio thread
// passes a long-lived scratch (PadSequencer); this form ALLOCATES (tests).
inline void ProcessWallRange(const ConfigTimeline &timeline,
                             NoteReconciler &reconciler,
                             const RangeDriverConfig &driver,
                             double wallStartBeat,
                             double wallEndBeat,
                             OutEvents &out) {
    auto scratch = std::make_unique<GeneratedEvents>();
    ProcessWallRange(timeline, reconciler, driver, wallStartBeat, wallEndBeat, out, *scratch);
}

} // namespace engine
} // namespace oxo
