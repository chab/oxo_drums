#pragma once

// PadSequencer: the step sequencer of ONE Oxo Drums engine (16 pad tracks,
// one pattern playing at a time), driving the steps core (`oxo::engine`:
// ConfigTimeline + RangeDriver + NoteReconciler) from the host transport.
//
// This is the render-side half of Oxo Sample's `Vst3PlayEngine` /
// `AppPlayEngine` adapters, ported to plain C++ with NO threading: the
// platform adapter owns the mailboxes and calls everything here from the
// audio thread. What is kept verbatim because it was hard-won in the
// parents (see their AGENTS.md): wall-beat continuity between blocks, host
// loop-wrap free-running (the pattern phase does not restart at the loop
// seam), transport start / relocate re-anchoring on the measure downbeat
// with a refire of the step in progress, resync at the next measure, and
// quantized pattern launches through timeline entries. Dropped: MIDI-out
// offsets (internal path, always 0), scenes (an Oxo Drums pattern IS the
// whole engine), the note pool (every pad step is a FIX note).
//
// Output: `OutEvents` in WALL beats for the block just processed; the
// DrumsPlayEngine turns them into pad triggers (PadNoteOn / PadNoteOff /
// SetPadControlModulation) at sample offsets.

#include <cmath>
#include <cstdint>
#include <limits>

#include "../StepsEngineCore/ConfigTimeline.hpp"
#include "../StepsEngineCore/EngineTypes.hpp"
#include "../StepsEngineCore/NoteReconciler.hpp"
#include "../StepsEngineCore/RangeDriver.hpp"
#include "../StepsEngineCore/TrackGenerator.hpp"

namespace oxo {
namespace drums {

// Legacy tie/legato overlap (kAppPlayTieLegatoOverlapSamples in the AU).
inline constexpr double kTieLegatoOverlapSamples = 64.0;

// Wall-beat continuity tolerance between process blocks. Cubase's
// projectTimeMusic carries ~1e-6-beat rounding jitter against our
// accumulated end beat (Live is exact); anything below this is treated as
// continuous playback, not a relocate. 1e-3 beats is ~0.5 ms at 120 BPM —
// far below any real transport jump.
inline constexpr double kWallContinuityToleranceBeats = 1.0e-3;

// A pattern launch is quantized to the next boundary of this grid, in
// beats: 4 = next bar (the default), 1 = next beat, 0.25 = next 16th, 0 =
// immediately (next block).
inline constexpr double kDefaultLaunchGridBeats = 4.0;

// Tracks that cannot produce a note under `config` (no active gate within
// lastStep). Only those tracks flush at a launch crossing: a pad that keeps
// playing in the new pattern hands its ringing note over (legato survives
// launches), a pad that falls silent is cut at the crossing.
inline std::uint32_t GateSilentTrackMask(const oxo::engine::ConfigSnapshot &config) {
    std::uint32_t mask = 0;
    const int trackCount = config.trackCount < oxo::engine::kTrackCount
        ? config.trackCount : oxo::engine::kTrackCount;
    for (int trackIndex = 0; trackIndex < trackCount; trackIndex++) {
        const oxo::engine::TrackConfig &track = config.tracks[trackIndex];
        int gateLastStep = track.stepCount;
        if (gateLastStep < 1) gateLastStep = 1;
        if (gateLastStep > oxo::engine::kStepCount) gateLastStep = oxo::engine::kStepCount;
        bool hasGate = false;
        for (int stepIndex = 0; stepIndex < gateLastStep; stepIndex++) {
            if (track.gateSteps[stepIndex] != 0) { hasGate = true; break; }
        }
        if (!hasGate) mask |= (1u << (std::uint32_t)trackIndex);
    }
    // Tracks beyond trackCount never play: flush them too.
    for (int trackIndex = trackCount; trackIndex < oxo::engine::kTrackCount; trackIndex++) {
        mask |= (1u << (std::uint32_t)trackIndex);
    }
    return mask;
}

class PadSequencer {
public:
    PadSequencer() {
        timeline_.Reset(liveConfig_);
    }

    // ---- configuration (audio thread) --------------------------------------

    // Immediate config change (an edit of the playing pattern): the base
    // config swaps at once, armed launches stay armed.
    void SetConfig(const oxo::engine::ConfigSnapshot &config) {
        liveConfig_ = config;
        ++configRevision_;
        timelineDirty_ = true;
    }

    void SetSwingPercent(int percent) {
        percent = oxo::sampler::ClampInt(percent, 50, 75);
        if (liveConfig_.swingPercent != percent) {
            liveConfig_.swingPercent = percent;
            ++configRevision_;
            timelineDirty_ = true;
        }
        if (launch_.armed) launch_.config.swingPercent = percent;
    }

    const oxo::engine::ConfigSnapshot &Config() const { return liveConfig_; }
    // Bumped whenever Config() changes (an edit, a launch applied): what is
    // derived from it (control masks, SMOOTH table) is recomputed then only.
    std::uint64_t ConfigRevision() const { return configRevision_; }

    // Arms `config` (the pattern to switch to) at the next boundary of
    // `gridBeats` after the current wall position. Replaces any armed
    // launch. With the transport stopped it applies at once (a stopped
    // engine has no "next bar").
    void ArmLaunch(const oxo::engine::ConfigSnapshot &config, double gridBeats = kDefaultLaunchGridBeats) {
        if (!wasPlaying_) {
            SetConfig(config);
            ++launchesApplied_;
            return;
        }
        // A replacing ArmLaunch is NOT a cancellation: the document re-arms
        // a pending switch when its target pattern is edited.
        launch_.config = config;
        launch_.flushTrackMask = GateSilentTrackMask(config);
        launch_.gridBeats = gridBeats > 0.0 ? gridBeats : 0.0;
        launch_.targetBeat = -1.0; // resolved on the next ProcessRange
        launch_.armed = true;
        timelineDirty_ = true;
    }

    void CancelLaunch() {
        if (!launch_.armed) return;
        ClearLaunch();
        ++launchesCancelled_;
        timelineDirty_ = true;
    }

    bool LaunchArmed() const { return launch_.armed; }

    // Launch OUTCOME counters for the document: every ArmLaunch ends up in
    // exactly one of them — APPLIED (the config went live: at its boundary,
    // or at once with the transport stopped) or CANCELLED (a stop,
    // CancelLaunch, a runtime reset — NOT a replacing ArmLaunch). The
    // document keeps a pattern switch PENDING until one of them moves.
    std::uint32_t LaunchesApplied() const { return launchesApplied_; }
    std::uint32_t LaunchesCancelled() const { return launchesCancelled_; }

    // UI: how far an armed launch is from its boundary, 0..1 (-1 = none).
    // 0 until the target is resolved by the next ProcessRange.
    double LaunchProgress() const {
        if (!launch_.armed) return -1.0;
        if (launch_.targetBeat < 0.0 || launch_.gridBeats <= 0.0 || !hasLastWallEndBeat_) return 0.0;
        const double progress = 1.0 - (launch_.targetBeat - lastWallEndBeat_) / launch_.gridBeats;
        return progress < 0.0 ? 0.0 : (progress > 1.0 ? 1.0 : progress);
    }

    // Resync: re-anchor step 1 to the next measure downbeat (every track
    // flushed there). Stays armed across a stop.
    void ArmResync() {
        resyncArmed_ = true;
        resyncTargetBeat_ = -1.0;
        timelineDirty_ = true;
    }

    bool ResyncArmed() const { return resyncArmed_; }

    // ---- transport (audio thread) ------------------------------------------

    // Full runtime reset (host setActive / instance reset). Keeps the config.
    void ResetRuntime() {
        reconciler_.Reset();
        if (launch_.armed) ++launchesCancelled_;
        ClearLaunch();
        resyncArmed_ = false;
        resyncTargetBeat_ = -1.0;
        timeline_.Reset(liveConfig_);
        timelineDirty_ = false;
        hasLastWallEndBeat_ = false;
        wasPlaying_ = false;
        outEvents_.Clear();
        playheadStep_ = -1;
        playheadGlobalStep_ = kNoPlayhead;
    }

    // Transport stopped: flush note-offs into the out events (beat 0 =
    // "now") exactly once per stop; armed launches are cancelled (they
    // only exist while the transport runs), resync stays armed.
    void ProcessStopped() {
        outEvents_.Clear();
        if (wasPlaying_) {
            reconciler_.FlushAll(0.0, outEvents_);
            wasPlaying_ = false;
            if (launch_.armed) ++launchesCancelled_;
            ClearLaunch();
            timeline_.ClearPending();
            timelineDirty_ = true;
        }
        hasLastWallEndBeat_ = false;
        playheadStep_ = -1;
        playheadGlobalStep_ = kNoPlayhead;
    }

    // Transport playing: process [startBeat, startBeat + beatsPerBuffer).
    // Emitted OutEvent beats are wall beats >= startBeat.
    void ProcessRange(double tempoBPM, double startBeat, double beatsPerBuffer,
                      double sampleRate, double measureLengthBeats) {
        outEvents_.Clear();
        if (measureLengthBeats <= 0.0) measureLengthBeats = 4.0;

        // Resolve the armed targets (next grid / measure boundary) once.
        if (launch_.armed && launch_.targetBeat < 0.0) {
            launch_.targetBeat = launch_.gridBeats > 0.0
                ? (std::floor(startBeat / launch_.gridBeats) + 1.0) * launch_.gridBeats
                : startBeat;
            timelineDirty_ = true;
        }
        if (resyncArmed_ && resyncTargetBeat_ < 0.0) {
            resyncTargetBeat_ = (std::floor(startBeat / measureLengthBeats) + 1.0) * measureLengthBeats;
            timelineDirty_ = true;
        }

        const bool wrappedBackward = hasLastWallEndBeat_
            && (startBeat + kWallContinuityToleranceBeats < lastWallEndBeat_);
        const double wrapCatchupUpperBeat = lastWallEndBeat_ + measureLengthBeats + 1.0e-9;

        // Consume armed states whose crossing has been processed (or that a
        // host loop wrap carried past).
        if (launch_.armed && launch_.targetBeat >= 0.0 &&
            (startBeat > launch_.targetBeat + 1.0e-9
             || (wrappedBackward && launch_.targetBeat > startBeat + 1.0e-9
                 && launch_.targetBeat <= wrapCatchupUpperBeat))) {
            liveConfig_ = launch_.config;
            ++configRevision_;
            ClearLaunch();
            ++launchesApplied_;
            timelineDirty_ = true;
        }
        bool resyncConsumedAtWrap = false;
        if (resyncArmed_ && resyncTargetBeat_ >= 0.0 &&
            (startBeat > resyncTargetBeat_ + 1.0e-9
             || (wrappedBackward && resyncTargetBeat_ > startBeat + 1.0e-9
                 && resyncTargetBeat_ <= wrapCatchupUpperBeat))) {
            resyncArmed_ = false;
            resyncTargetBeat_ = -1.0;
            resyncConsumedAtWrap = wrappedBackward;
            timelineDirty_ = true;
        }
        timeline_.CommitUpTo(startBeat - 1.0e-3);
        if (timelineDirty_) SyncTimeline();

        // Transport start / relocate: flush and refire the step in progress
        // at the range start — the step grid is WALL-quantized, so a range
        // that opens mid-step would otherwise never emit it. A host loop
        // wrap is handled as continuity instead (see below). Sub-tolerance
        // mismatches are host rounding jitter: snap the range start to the
        // previous end so blocks stay gap- and overlap-free.
        bool retriggerAtRangeStart = false;
        double rangeStartBeat = startBeat;
        if (!hasLastWallEndBeat_ ||
            std::fabs(startBeat - lastWallEndBeat_) > kWallContinuityToleranceBeats) {
            if (wrappedBackward && !resyncConsumedAtWrap) {
                // Host loop wrap (cycle mode): shift the anchor back by the
                // wrap amount so the pattern phase free-runs across the seam.
                // Wrap amounts within tolerance of whole measures snap to
                // them (host rounding). A resync consumed at the wrap takes
                // the downbeat branch instead: resync explicitly re-aligns
                // step 1 to the host bar.
                double wrapShiftBeats = lastWallEndBeat_ - startBeat;
                const double snappedShift =
                    std::floor(wrapShiftBeats / measureLengthBeats + 0.5) * measureLengthBeats;
                if (snappedShift > 0.0 &&
                    std::fabs(wrapShiftBeats - snappedShift) <= kWallContinuityToleranceBeats) {
                    wrapShiftBeats = snappedShift;
                }
                timeline_.SetCommittedAnchorBeat(timeline_.CommittedAnchorBeat() - wrapShiftBeats);
                timeline_.SetCommittedStartBeat(timeline_.CommittedStartBeat() - wrapShiftBeats);
                // The phase is CONTINUOUS across the seam: notes in flight are
                // not cut, their pending offs move back with the wall clock.
                reconciler_.ShiftPendingBeats(wrapShiftBeats);
                // Continuity in shifted coordinates: carry on from where the
                // last range stopped, mapped through the shift (Live's short
                // overshooting block already emitted the loop-start step;
                // Cubase's straddling block emitted it at its true offset).
                // Only a host that SKIPS material we never rendered needs the
                // step refired at the range start.
                const double continuationBeat = lastWallEndBeat_ - wrapShiftBeats;
                if (continuationBeat > rangeStartBeat) {
                    rangeStartBeat = continuationBeat;
                } else if (continuationBeat < rangeStartBeat - kWallContinuityToleranceBeats) {
                    retriggerAtRangeStart = true;
                }
            } else {
                reconciler_.FlushAll(startBeat, outEvents_);
                retriggerAtRangeStart = true;
                // Transport start / relocate / resync-at-wrap: re-anchor step
                // numbering to the current measure downbeat (ignore absolute
                // song position; sync on host measures). Landing beats within
                // tolerance of a boundary snap to it (host rounding).
                const double nearestBoundary =
                    std::floor(startBeat / measureLengthBeats + 0.5) * measureLengthBeats;
                const double anchorBeat =
                    std::fabs(startBeat - nearestBoundary) <= kWallContinuityToleranceBeats
                        ? nearestBoundary
                        : std::floor(startBeat / measureLengthBeats) * measureLengthBeats;
                timeline_.SetCommittedAnchorBeat(anchorBeat);
                // SHIFT / REPEATS ownership: a jump owes nothing to a launch
                // committed before it (the refire covers the range start).
                timeline_.SetCommittedStartBeat(-oxo::engine::kTimelineUnboundedBeat);
                if (rangeStartBeat < anchorBeat) rangeStartBeat = anchorBeat;
            }
        } else {
            rangeStartBeat = lastWallEndBeat_;
        }

        oxo::engine::RangeDriverConfig driverConfig;
        driverConfig.tempoBPM = tempoBPM;
        driverConfig.retriggerAtRangeStart = retriggerAtRangeStart;
        if (sampleRate > 0.0 && tempoBPM > 0.0) {
            reconciler_.SetLegatoOverlapBeats((kTieLegatoOverlapSamples / sampleRate) * (tempoBPM / 60.0));
        }

        // The range is NOT clamped to the host's loop end: under the free-run
        // wrap, material past it is phase-identical to the loop start, so a
        // block straddling the seam emits those steps at their true sample
        // offsets.
        double endBeat = startBeat + beatsPerBuffer;
        if (endBeat < rangeStartBeat) endBeat = rangeStartBeat;
        oxo::engine::ProcessWallRange(timeline_, reconciler_, driverConfig,
                                      rangeStartBeat, endBeat, outEvents_, generated_);

        lastWallEndBeat_ = endBeat;
        hasLastWallEndBeat_ = true;
        wasPlaying_ = true;
        UpdatePlayhead(startBeat);
    }

    // The events of the last ProcessRange / ProcessStopped, wall beats.
    const oxo::engine::OutEvents &Events() const { return outEvents_; }

    bool Playing() const { return wasPlaying_; }

    // Current step (0-based, in the GATE lane's grid of track 0) at the last
    // processed block start, -1 when stopped. UI playhead.
    int PlayheadStep() const { return playheadStep_; }

    // The monotonic step counter the generator maps onto every lane
    // (`DirectedLaneIndex(stepGlobal, laneStepCount, direction, track)`),
    // anchor-relative like the events'; `kNoPlayhead` when stopped. A UI
    // that mirrors the mapping shows each POLYMETRIC lane's own step (and,
    // through `GateLoopIndex`, the gate loop the probability lane is on).
    static constexpr long long kNoPlayhead = std::numeric_limits<long long>::min();
    long long PlayheadGlobalStep() const { return playheadGlobalStep_; }

    // LIVE STEP RECORD: the NEAREST step boundary to wall `beat` on the
    // playing config's grid — the anchor-relative global step (the same
    // numbering as PlayheadGlobalStep, feed it to DirectedLaneIndex) and the
    // boundary's wall beat (a write must wait until the engine rendered
    // past it, or the fresh step sounds right after the live hit). False
    // while stopped.
    bool QuantizeBeat(double beat, long long &globalStep, double &boundaryBeat, double *stepBeats = nullptr) const {
        if (!wasPlaying_) return false;
        const oxo::engine::ConfigSnapshot &config = timeline_.ConfigAtBeat(beat);
        if (config.trackCount <= 0) return false;
        const double anchorBeat = timeline_.AnchorBeatAt(beat);
        const double stepLengthBeats =
            oxo::engine::StepLengthBeatsForResolution(config.tracks[0].resolution);
        const long long nearest = (long long)std::floor(beat / stepLengthBeats + 0.5);
        const long long stepOffset = (long long)std::floor(anchorBeat / stepLengthBeats);
        globalStep = nearest - stepOffset;
        boundaryBeat = (double)nearest * stepLengthBeats;
        if (stepBeats != nullptr) *stepBeats = stepLengthBeats;
        return true;
    }

    // Bit (code-1) of outMaskByTrack[t] = "a live control lane addresses
    // target `code` on pad t". The sampler sweeps un-addressed modulation
    // cells against these every buffer (stuck-mod protection). Muted tracks
    // emit no CC events, so they contribute nothing.
    void ComputeControlTargetMasks(std::uint32_t outMaskByTrack[oxo::engine::kTrackCount]) const {
        for (int t = 0; t < oxo::engine::kTrackCount; ++t) outMaskByTrack[t] = 0;
        const int trackCount = liveConfig_.trackCount < oxo::engine::kTrackCount
            ? liveConfig_.trackCount : oxo::engine::kTrackCount;
        for (int trackIndex = 0; trackIndex < trackCount; ++trackIndex) {
            const oxo::engine::TrackConfig &track = liveConfig_.tracks[trackIndex];
            if (track.mute) continue;
            for (int lane = 0; lane < oxo::engine::kCCLaneCount; ++lane) {
                const int code = track.ccNumber[lane];
                if (code >= 1 && code <= 32) outMaskByTrack[trackIndex] |= 1u << (code - 1);
            }
        }
    }

    // outSmooth[t][code - 1] = the SMOOTH knob (0..100) of the live lane
    // addressing target `code` on pad t, 0 elsewhere. Same walk as the
    // masks: the sampler slews its modulation cells with these.
    static constexpr int kSmoothTargetCount = 32;
    void ComputeControlSmooth(std::uint8_t outSmooth[oxo::engine::kTrackCount][kSmoothTargetCount]) const {
        for (int t = 0; t < oxo::engine::kTrackCount; ++t) {
            for (int c = 0; c < kSmoothTargetCount; ++c) outSmooth[t][c] = 0;
        }
        const int trackCount = liveConfig_.trackCount < oxo::engine::kTrackCount
            ? liveConfig_.trackCount : oxo::engine::kTrackCount;
        for (int trackIndex = 0; trackIndex < trackCount; ++trackIndex) {
            const oxo::engine::TrackConfig &track = liveConfig_.tracks[trackIndex];
            for (int lane = 0; lane < oxo::engine::kCCLaneCount; ++lane) {
                const int code = track.ccNumber[lane];
                if (code >= 1 && code <= kSmoothTargetCount) outSmooth[trackIndex][code - 1] = track.ccSmooth[lane];
            }
        }
    }

private:
    struct ScheduledLaunch {
        oxo::engine::ConfigSnapshot config;
        double targetBeat = -1.0;
        double gridBeats = kDefaultLaunchGridBeats;
        std::uint32_t flushTrackMask = 0;
        bool armed = false;
    };

    // = `launch_ = ScheduledLaunch{}` without the ~230 KB stack temporary
    // (the iOS audio thread's stack is small); `config` is only read while
    // armed, ArmLaunch rewrites it.
    void ClearLaunch() {
        launch_.targetBeat = -1.0;
        launch_.gridBeats = kDefaultLaunchGridBeats;
        launch_.flushTrackMask = 0;
        launch_.armed = false;
    }

    // Rebuild the timeline pending set: base = live config, committed anchor
    // preserved, then the armed launch and the resync as entries.
    void SyncTimeline() {
        timeline_.SetBaseConfig(liveConfig_);
        timeline_.ClearPending();
        if (launch_.armed && launch_.targetBeat >= 0.0) {
            if (oxo::engine::TimelineEntry *entry = timeline_.InsertSlot(launch_.targetBeat)) {
                entry->hasConfig = true;
                entry->flushTrackMask = launch_.flushTrackMask;
                entry->config = launch_.config;
            }
        }
        if (resyncArmed_ && resyncTargetBeat_ >= 0.0) {
            if (oxo::engine::TimelineEntry *entry = timeline_.InsertSlot(resyncTargetBeat_)) {
                entry->anchorReset = true;
                entry->flushTrackMask = 0xFFFFFFFFu;
            }
        }
        timelineDirty_ = false;
    }

    void UpdatePlayhead(double startBeat) {
        const oxo::engine::ConfigSnapshot &config = timeline_.ConfigAtBeat(startBeat);
        if (config.trackCount <= 0) {
            playheadStep_ = -1;
            playheadGlobalStep_ = kNoPlayhead;
            return;
        }
        const double anchorBeat = timeline_.AnchorBeatAt(startBeat);
        const double stepLengthBeats =
            oxo::engine::StepLengthBeatsForResolution(config.tracks[0].resolution);
        const long long rawStepGlobal = (long long)std::floor(startBeat / stepLengthBeats);
        const long long stepOffset = (long long)std::floor(anchorBeat / stepLengthBeats);
        const int stepCount = config.tracks[0].stepCount > 0 ? config.tracks[0].stepCount : 1;
        const long long step = rawStepGlobal - stepOffset;
        playheadStep_ = (int)(((step % stepCount) + stepCount) % stepCount);
        playheadGlobalStep_ = step;
    }

    oxo::engine::ConfigSnapshot liveConfig_;
    std::uint64_t configRevision_ = 0;
    oxo::engine::ConfigTimeline timeline_;
    oxo::engine::NoteReconciler reconciler_;
    oxo::engine::OutEvents outEvents_;
    oxo::engine::GeneratedEvents generated_; // ProcessWallRange scratch
    ScheduledLaunch launch_;
    std::uint32_t launchesApplied_ = 0;
    std::uint32_t launchesCancelled_ = 0;
    bool resyncArmed_ = false;
    double resyncTargetBeat_ = -1.0;
    bool timelineDirty_ = false;
    double lastWallEndBeat_ = 0.0;
    bool hasLastWallEndBeat_ = false;
    bool wasPlaying_ = false;
    int playheadStep_ = -1;
    long long playheadGlobalStep_ = kNoPlayhead;
};

} // namespace drums
} // namespace oxo
