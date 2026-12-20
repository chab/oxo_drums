#pragma once

// Pure per-track event generation, ported from the legacy engine
// (EmitAppPlayStep / ProcessAppPlayTrackBeatRange in OxoStepsAudioUnit.mm).
//
// (config, anchorBeat, trackIndex, beatRange) -> intents in musical time.
// No mutable state: a step fires in the range containing its swung beat, so
// contiguous non-overlapping ranges emit every step exactly once (this
// replaces the legacy appPlayLastStepGlobalByTrack dedup). Range convention:
// start inclusive, end exclusive.
//
// The legacy probability lane is a deterministic cycle (1/2 A/B, 1/4 A-D),
// so no RNG is required for pure re-evaluation. OXO DRUMS: it cycles on the
// track's GATE LOOPS (`GateLoopIndex`), not on bars.

#include "EngineTypes.hpp"

#include <algorithm>
#include <cmath>

namespace oxo {
namespace engine {

// Largest possible swing delay: (75 - 50) / 200 beats.
inline constexpr double kMaxSwingDelayBeats = 0.125;

inline constexpr int kGeneratedStepIntentLimit = 128;
inline constexpr int kGeneratedCCIntentLimit = kGeneratedStepIntentLimit * kCCLaneCount;
inline constexpr int kGeneratedCutIntentLimit = 128;

struct GeneratedEvents {
    int stepIntentCount = 0;
    StepIntent stepIntents[kGeneratedStepIntentLimit];
    int ccIntentCount = 0;
    CCIntent ccIntents[kGeneratedCCIntentLimit];
    int cutIntentCount = 0;
    CutIntent cutIntents[kGeneratedCutIntentLimit];
    bool overflowed = false;

    void Clear() {
        stepIntentCount = 0;
        ccIntentCount = 0;
        cutIntentCount = 0;
        overflowed = false;
    }

    void Append(const StepIntent &intent) {
        if (stepIntentCount >= kGeneratedStepIntentLimit) {
            overflowed = true;
            return;
        }
        stepIntents[stepIntentCount++] = intent;
    }

    void Append(const CCIntent &intent) {
        if (ccIntentCount >= kGeneratedCCIntentLimit) {
            overflowed = true;
            return;
        }
        ccIntents[ccIntentCount++] = intent;
    }

    void Append(const CutIntent &intent) {
        if (cutIntentCount >= kGeneratedCutIntentLimit) {
            overflowed = true;
            return;
        }
        cutIntents[cutIntentCount++] = intent;
    }
};

inline int ClampInt(int value, int low, int high) {
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

inline int PositiveModulo(long long value, int modulus) {
    if (modulus <= 0) {
        return 0;
    }
    long long remainder = value % (long long)modulus;
    return (int)(remainder >= 0 ? remainder : remainder + modulus);
}

inline long long FloorDiv(long long value, int divisor) {
    if (divisor <= 0) {
        return 0;
    }
    long long quotient = value / (long long)divisor;
    long long remainder = value % (long long)divisor;
    if (remainder != 0 && remainder < 0) {
        quotient -= 1;
    }
    return quotient;
}

inline int ClampVelocity(int value) { return ClampInt(value, 0, 127); }
inline int ClampSwingPercent(int value) { return ClampInt(value, 50, 75); }
inline int ClampTrackOctave(int value) { return ClampInt(value, -3, 3); }
inline int ClampTrackTranspose(int value) { return ClampInt(value, -12, 12); }
// OXO SAMPLE divergence: control lanes are ±100, so lane values are
// "wire value + 1" over wire 0..200 (0 stays "emit nothing") — one bit too
// wide for a CC data byte. The emit splits bit 7 of the wire value into
// BIT 6 OF THE CONTROLLER byte (target codes are 1..11, so 65..75 is the
// high bank); the decoder is DecodeControlModulationWireValue in the
// sampler's EngineCore. The parent clamps 0..128 (CC 0..127 absolute).
inline int ClampCCLaneStepValue(int value) { return ClampInt(value, 0, 201); }

inline void AssignCCLaneWireValue(int wireValue, std::uint8_t baseController,
                                  std::uint8_t &outController, std::uint8_t &outValue) {
    if (wireValue >= 128) {
        outController = (std::uint8_t)((baseController | 0x40) & 0x7F);
        outValue = (std::uint8_t)((wireValue - 128) & 0x7F);
    } else {
        outController = (std::uint8_t)(baseController & 0x7F);
        outValue = (std::uint8_t)(wireValue & 0x7F);
    }
}
inline int ClampProbabilityMode(int value) { return ClampInt(value, 0, 8); }
inline int ClampLengthPercent(int value) { return ClampInt(value, 0, 100); }
inline int ClampTieStepMode(int value) { return ClampInt(value, 0, 2); }

// Track resolution encoding: hundreds digit = modifier (0 = straight,
// 1 = dotted, 2 = triplet), remainder = base division. 16 = 1/16,
// 116 = 1/16D (1.5x step length), 216 = 1/16T (2/3x step length).
// Unknown modifiers fall back to straight; base clamps to >= 1.
inline int ResolutionBaseDivision(int resolution) {
    int base = resolution % 100;
    return base < 1 ? 1 : base;
}

inline int ResolutionModifier(int resolution) {
    int modifier = resolution / 100;
    return (modifier < 1 || modifier > 2) ? 0 : modifier;
}

inline double StepLengthBeatsForResolution(int resolution) {
    double straight = 4.0 / (double)ResolutionBaseDivision(resolution);
    switch (ResolutionModifier(resolution)) {
        case 1:
            return straight * 1.5;
        case 2:
            return straight * (2.0 / 3.0);
        default:
            return straight;
    }
}

inline double SwingDelayBeatsForRawStep(long long rawStepGlobal,
                                        int resolution,
                                        int swingPercent) {
    int clampedSwing = ClampSwingPercent(swingPercent);
    if (clampedSwing <= 50) {
        return 0.0;
    }

    // Swing works on the straight 1/32 tick grid; dotted/triplet steps never
    // land on it, so those tracks are unaffected.
    if (ResolutionModifier(resolution) != 0) {
        return 0.0;
    }
    int clampedResolution = ResolutionBaseDivision(resolution);
    if (32 % clampedResolution != 0) {
        return 0.0;
    }

    long long ticksPerStep = (long long)(32 / clampedResolution);
    long long stepTick = rawStepGlobal * ticksPerStep;
    int tickInQuarter = (int)(stepTick % 4);
    if (tickInQuarter < 0) {
        tickInQuarter += 4;
    }

    if (tickInQuarter != 2) {
        return 0.0;
    }

    return (double)(clampedSwing - 50) / 200.0;
}

// Deterministic pseudo-random draw for one step tick (SplitMix64 finalizer),
// keyed by (stepGlobal, trackIndex) so tracks diverge but every re-evaluation
// of the same tick lands on the same draw. Returned as a non-negative
// position: each lane's own modulo yields a uniform index inside that lane's
// window (lanes share the draw, so equal-length windows stay coherent). The
// Swift UI mirrors this exact hash for playhead display.
inline std::uint64_t SplitMix64Finalize(std::uint64_t value) {
    std::uint64_t z = value;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z = z ^ (z >> 31);
    return z;
}

inline long long RandomStepPosition(long long stepGlobal, int trackIndex) {
    std::uint64_t z = (std::uint64_t)stepGlobal
        + 0x9E3779B97F4A7C15ull * (std::uint64_t)(trackIndex + 1);
    z = SplitMix64Finalize(z);
    return (long long)(z & 0x7FFFFFFFFFFFFFFFull);
}

// Smart-random direction: each lane window of size N is split into N-step
// blocks. Every block emits a deterministic permutation of [0, N), then the
// next block reshuffles deterministically. No state is stored, so split-range
// re-evaluation reproduces the exact sequence.
inline int SmartRandomLaneIndex(long long stepGlobal,
                                int laneStepCount,
                                int trackIndex) {
    if (laneStepCount < 1) {
        laneStepCount = 1;
    }

    long long block = FloorDiv(stepGlobal, laneStepCount);
    int indexInBlock = PositiveModulo(stepGlobal, laneStepCount);
    std::uint64_t blockSeed = (std::uint64_t)block
        + 0x9E3779B97F4A7C15ull * (std::uint64_t)(trackIndex + 1)
        + 0xD1B54A32D192ED03ull * (std::uint64_t)(laneStepCount + 1);

    struct RankedIndex {
        std::uint64_t key;
        int index;
    };

    RankedIndex ranked[kStepCount];
    for (int i = 0; i < laneStepCount; i++) {
        std::uint64_t itemSeed = blockSeed + 0x94D049BB133111EBull * (std::uint64_t)(i + 1);
        ranked[i].key = SplitMix64Finalize(itemSeed);
        ranked[i].index = i;
    }

    std::sort(ranked,
              ranked + laneStepCount,
              [](const RankedIndex &a, const RankedIndex &b) {
                  if (a.key != b.key) {
                      return a.key < b.key;
                  }
                  return a.index < b.index;
              });

    return ranked[indexInBlock].index;
}

// Maps the monotonic step counter onto one lane's step index. EVERY
// direction runs its mapping inside the lane's OWN active window
// [0, laneStepCount), so polymetric lanes keep their full range in all
// directions and lanes with equal windows stay coherent. Forward is the
// plain modulo (byte-identical to pre-direction behavior); random shares
// one draw per tick across all lanes of the track.
inline int DirectedLaneIndex(long long stepGlobal,
                             int laneStepCount,
                             int direction,
                             int trackIndex) {
    if (laneStepCount < 1) {
        laneStepCount = 1;
    }
    switch (ClampPatternDirection(direction)) {
        case kPatternDirectionBackward:
            return laneStepCount - 1 - PositiveModulo(stepGlobal, laneStepCount);
        case kPatternDirectionPingPong: {
            if (laneStepCount < 2) {
                return 0;
            }
            int period = 2 * laneStepCount - 2;
            int phase = PositiveModulo(stepGlobal, period);
            return phase < laneStepCount ? phase : period - phase;
        }
        case kPatternDirectionPingPong2: {
            int period = 2 * laneStepCount;
            int phase = PositiveModulo(stepGlobal, period);
            return phase < laneStepCount ? phase : period - 1 - phase;
        }
        case kPatternDirectionRandom:
            return (int)(RandomStepPosition(stepGlobal, trackIndex)
                         % (long long)laneStepCount);
        case kPatternDirectionSmartRandom:
            return SmartRandomLaneIndex(stepGlobal, laneStepCount, trackIndex);
        default:
            return PositiveModulo(stepGlobal, laneStepCount);
    }
}

// OXO DRUMS: the GATE LOOP `stepGlobal` is in (0-based, anchor-relative):
// one loop = one full run of the gate lane's window in the pattern's
// direction (ping-pong = there and back), what the probability lane cycles
// on. The UI's probability counter mirrors it.
inline long long GateLoopIndex(long long stepGlobal, int gateStepCount, int direction) {
    long long period = gateStepCount < 1 ? 1 : gateStepCount;
    switch (ClampPatternDirection(direction)) {
        case kPatternDirectionPingPong: period = period < 2 ? 1 : 2 * period - 2; break;
        case kPatternDirectionPingPong2: period *= 2; break;
        default: break;
    }
    const long long r = stepGlobal % period;
    return (stepGlobal - (r < 0 ? r + period : r)) / period;
}

inline bool ProbabilityAllowsGate(long long gateLoopIndex, int probabilityValue) {
    int mode = ClampProbabilityMode(probabilityValue);
    if (mode == 0) {
        return true;
    }

    int cycleLength = 1;
    int cycleSlot = 0;
    switch (mode) {
        case 1:
            cycleLength = 2;
            cycleSlot = 0;
            break;
        case 2:
            cycleLength = 2;
            cycleSlot = 1;
            break;
        case 3:
            cycleLength = 4;
            cycleSlot = 0;
            break;
        case 4:
            cycleLength = 4;
            cycleSlot = 1;
            break;
        case 5:
            cycleLength = 4;
            cycleSlot = 2;
            break;
        case 6:
            cycleLength = 4;
            cycleSlot = 3;
            break;
        // OXO DRUMS: 1/8 and 8/8 (first / last loop of an 8-loop cycle).
        case 7:
            cycleLength = 8;
            cycleSlot = 0;
            break;
        case 8:
            cycleLength = 8;
            cycleSlot = 7;
            break;
        default:
            return true;
    }

    // OXO DRUMS: probability cycles on gate loops, so every note of the
    // pattern behaves alike wherever it sits. Resync re-anchors stepGlobal,
    // so the cycle restarts there.
    int loopSlot = (int)(gateLoopIndex % (long long)cycleLength);
    if (loopSlot < 0) {
        loopSlot += cycleLength;
    }
    return loopSlot == cycleSlot;
}

inline bool NoteForStepValue(const ConfigSnapshot &config,
                             int stepValue,
                             bool followInputNotes,
                             int fillMode,
                             std::uint8_t *outNote) {
    if (outNote == nullptr) {
        return false;
    }

    int noteValue = 0;
    if (followInputNotes) {
        if (config.notePoolCount <= 0) {
            return false;
        }

        int poolIndex = PositiveModulo(stepValue, config.notePoolCount);
        int poolNote = config.notePool[poolIndex];

        if (stepValue >= 0 && stepValue < config.notePoolCount) {
            noteValue = poolNote;
        } else {
            switch (fillMode) {
                case kFillModeEmpty:
                    return false;
                case kFillModeCircular:
                    noteValue = poolNote;
                    break;
                case kFillModeCircularOctUp: {
                    long long octaveCycles = FloorDiv((long long)stepValue, config.notePoolCount);
                    if (octaveCycles < 0) {
                        octaveCycles = 0;
                    }
                    noteValue = poolNote + (int)(octaveCycles * 12);
                    break;
                }
                case kFillModeCircularOctDown: {
                    long long octaveCycles = FloorDiv((long long)stepValue, config.notePoolCount);
                    if (octaveCycles < 0) {
                        octaveCycles = 0;
                    }
                    noteValue = poolNote - (int)(octaveCycles * 12);
                    break;
                }
                default:
                    noteValue = poolNote;
                    break;
            }
        }
    } else {
        noteValue = 60 + stepValue;
    }

    if (noteValue < 0 || noteValue > 127) {
        return false;
    }
    *outNote = (std::uint8_t)noteValue;
    return true;
}

// OXO DRUMS: the SHIFT (beats, the step's whole tick moves) and REPEATS
// (hits, >= 1) of global step `stepGlobal`, each lane on its own
// polymetric window.
inline double StepShiftBeats(const TrackConfig &track, int trackIndex, long long stepGlobal, double stepLengthBeats) {
    const int count = track.shiftStepCount < 1 ? 1 : track.shiftStepCount;
    const int index = DirectedLaneIndex(stepGlobal, count, ClampPatternDirection(track.direction), trackIndex);
    const int shift = ClampInt(track.shiftSteps[index], -kShiftStepMax, kShiftStepMax);
    return shift == 0 ? 0.0 : stepLengthBeats * (double)shift / 100.0;
}

inline int StepRepeats(const TrackConfig &track, int trackIndex, long long stepGlobal) {
    const int count = track.repeatsStepCount < 1 ? 1 : track.repeatsStepCount;
    const int index = DirectedLaneIndex(stepGlobal, count, ClampPatternDirection(track.direction), trackIndex);
    return ClampInt(track.repeatsSteps[index], 1, kRepeatsMax);
}

// Stable in-place insertion sort by beat (the arrays are nearly sorted:
// only SHIFT / REPEATS / a refire move entries). No allocation.
template <typename T, typename BeatOf>
inline void SortByBeat(T *items, int begin, int end, BeatOf beatOf) {
    for (int i = begin + 1; i < end; ++i) {
        T item = items[i];
        int j = i;
        while (j > begin && beatOf(items[j - 1]) > beatOf(item)) {
            items[j] = items[j - 1];
            --j;
        }
        items[j] = item;
    }
}

// One step tick for one track, ported 1:1 from legacy EmitAppPlayStep.
// OXO DRUMS: one HIT of `hitCount` (REPEATS): the CC lanes go out with
// `withCCs` (the step's first hit), every hit but the last is a plain
// sub-step note (LENGTH% of step / hitCount, no tie), the last one carries
// the note's extra steps and the tie mode.
inline void AppendTrackStepEvents(const ConfigSnapshot &config,
                                  int trackIndex,
                                  long long stepGlobal,
                                  double emitBeat,
                                  double stepLengthBeats,
                                  GeneratedEvents &out,
                                  int hitIndex = 0,
                                  int hitCount = 1,
                                  bool withCCs = true) {
    if (trackIndex < 0 || trackIndex >= kTrackCount) {
        return;
    }
    const TrackConfig &track = config.tracks[trackIndex];

    int stepCount = track.stepCount < 1 ? 1 : track.stepCount;
    int tieStepCount = track.tieStepCount < 1 ? 1 : track.tieStepCount;
    int notesStepCount = track.notesStepCount < 1 ? 1 : track.notesStepCount;
    int octaveStepCount = track.octaveStepCount < 1 ? 1 : track.octaveStepCount;
    int velocityStepCount = track.velocityStepCount < 1 ? 1 : track.velocityStepCount;
    int lengthStepCount = track.lengthStepCount < 1 ? 1 : track.lengthStepCount;
    int probabilityStepCount = track.probabilityStepCount < 1 ? 1 : track.probabilityStepCount;
    std::uint8_t channel = track.channel & 0x0F;

    int direction = ClampPatternDirection(track.direction);
    int stepIndex = DirectedLaneIndex(stepGlobal, stepCount, direction, trackIndex);
    int notesStepIndex = DirectedLaneIndex(stepGlobal, notesStepCount, direction, trackIndex);
    int tieStepIndex = DirectedLaneIndex(stepGlobal, tieStepCount, direction, trackIndex);
    int octaveStepIndex = DirectedLaneIndex(stepGlobal, octaveStepCount, direction, trackIndex);
    int velocityStepIndex = DirectedLaneIndex(stepGlobal, velocityStepCount, direction, trackIndex);
    int lengthStepIndex = DirectedLaneIndex(stepGlobal, lengthStepCount, direction, trackIndex);
    int probabilityStepIndex = DirectedLaneIndex(stepGlobal, probabilityStepCount, direction, trackIndex);

    if (track.mute) {
        CutIntent cut;
        cut.beat = emitBeat;
        cut.trackIndex = trackIndex;
        out.Append(cut);
        return;
    }

    // CC lanes, in lane order, each on its own polymetric window. A lane
    // with controller 0 is OFF (Oxo Drums: a target the pattern never
    // addresses), step value 0 = no event.
    for (int lane = 0; withCCs && lane < kCCLaneCount; ++lane) {
        if (track.ccNumber[lane] == 0) continue;
        int ccStepCount = track.ccStepCount[lane] < 1 ? 1 : track.ccStepCount[lane];
        int ccStepIndex = DirectedLaneIndex(stepGlobal, ccStepCount, direction, trackIndex);
        int ccStepValue = ClampCCLaneStepValue(track.ccSteps[lane][ccStepIndex]);
        if (ccStepValue <= 0) continue;
        CCIntent cc;
        cc.beat = emitBeat;
        cc.trackIndex = trackIndex;
        cc.channel = channel;
        AssignCCLaneWireValue(ccStepValue - 1, track.ccNumber[lane], cc.controller, cc.value);
        out.Append(cc);
    }

    if (track.gateSteps[stepIndex] == 0) {
        return;
    }

    int probabilityStep = ClampProbabilityMode(track.probabilitySteps[probabilityStepIndex]);
    if (!ProbabilityAllowsGate(GateLoopIndex(stepGlobal, stepCount, direction), probabilityStep)) {
        return;
    }

    if (hitCount < 1) hitCount = 1;
    const bool lastHit = hitIndex >= hitCount - 1;
    int noteStepChordCount = ClampInt(track.noteStepChordCounts[notesStepIndex], 1, kStepChordNoteLimit);
    int tieStepMode = lastHit ? ClampTieStepMode(track.tieSteps[tieStepIndex]) : 0;
    int octaveStep = track.octaveSteps[octaveStepIndex];
    int velocityStep = ClampVelocity(track.velocitySteps[velocityStepIndex]);
    int lengthStep = ClampLengthPercent(track.lengthSteps[lengthStepIndex]);
    if (velocityStep <= 0) {
        return;
    }
    octaveStep = ClampInt(octaveStep, -3, 3);

    StepIntent intent;
    intent.startBeat = emitBeat;
    intent.stepGlobal = stepGlobal;
    intent.trackIndex = trackIndex;
    intent.channel = channel;
    intent.velocity = (std::uint8_t)velocityStep;
    intent.tieMode = tieStepMode;
    intent.portamentoCC = track.portamentoCCNumber <= 127 ? track.portamentoCCNumber : 0;
    intent.portamentoOnValue = track.portamentoOnValue & 0x7F;
    intent.portamentoOffValue = track.portamentoOffValue & 0x7F;
    intent.portamentoDelayBeats = stepLengthBeats * 0.9;

    auto appendUnique = [&intent](int candidate) {
        if (intent.noteCount >= kTrackActiveNoteLimit) {
            return;
        }
        std::uint8_t noteValue = (std::uint8_t)ClampInt(candidate, 0, 127);
        for (int i = 0; i < intent.noteCount; i++) {
            if (intent.notes[i] == noteValue) {
                return;
            }
        }
        intent.notes[intent.noteCount] = noteValue;
        intent.noteCount += 1;
    };

    int outputChordCount = ClampInt(track.outputChordCount, 0, kChordIntervalLimit);

    for (int chordNoteIndex = 0; chordNoteIndex < noteStepChordCount; chordNoteIndex++) {
        int noteStep = track.noteStepChordValues[notesStepIndex][chordNoteIndex];
        std::uint8_t note = 0;
        bool followInputNotes = track.fixSteps[notesStepIndex] == 0;
        if (!NoteForStepValue(config, noteStep, followInputNotes, track.fillMode, &note)) {
            continue;
        }

        int shiftedNote = (int)note + (octaveStep * 12);
        if (shiftedNote < 0 || shiftedNote > 127) {
            continue;
        }

        int transformedRoot = shiftedNote
            + (ClampTrackOctave(track.trackOctave) * 12)
            + ClampTrackTranspose(track.trackTranspose);
        appendUnique(transformedRoot);
        for (int intervalIndex = 0; intervalIndex < outputChordCount; intervalIndex++) {
            appendUnique(transformedRoot + track.outputChordIntervals[intervalIndex]);
        }
    }

    if (intent.noteCount == 0) {
        return;
    }

    if (tieStepMode > 0) {
        intent.durationBeats = 0.0;
    } else {
        // LENGTH lane 0% still emits a very short gate instead of silence.
        const int effectiveLengthStep = lengthStep <= 0 ? 1 : lengthStep;
        // Oxo Drums NOTE LENGTH: a gate value N > 1 = a note covering N steps,
        // sounding N - 1 whole steps + LENGTH% of its last one.
        // REPEATS: LENGTH% applies to the hit's sub-step; only the last hit
        // sustains the note's extra steps.
        const int noteSteps = lastHit ? ClampInt(track.gateSteps[stepIndex], 1, kStepCount) : 1;
        const double hitLengthBeats = stepLengthBeats / (double)hitCount;
        intent.durationBeats = stepLengthBeats * (double)(noteSteps - 1)
            + (hitLengthBeats * (double)effectiveLengthStep) / 100.0;
    }
    out.Append(intent);
}

// Appends every step of `trackIndex` whose swung beat falls in
// [rangeStartBeat, rangeEndBeat). Step numbering (lane indices, probability
// loops) is relative to anchorBeat, matching the legacy resync re-anchor
// (stepOffset = floor(anchorBeat / stepLength)); swing stays wall-aligned
// (computed on the unanchored raw step).
//
// retriggerStepAtRangeStart reproduces the legacy "current step (re)fires
// when entering a range" behavior for transport jumps and re-anchors: if the
// step containing rangeStartBeat already fired (swung beat before the range),
// it is emitted again at rangeStartBeat.
//
// OXO DRUMS — SHIFT / REPEATS: a step's hits sit at its swung beat + SHIFT,
// then step / REPEATS apart; a hit fires in the range containing ITS beat
// (the walk looks one step ahead for early shifts, two back for late shifts
// and repeats). OWNERSHIP [ownStartBeat, ownEndBeat) = the span this config
// rules (ConfigTimeline::ConfigStartAt / NextChangeAfter): a step belongs
// here when its unshifted beat does; an early hit is clamped onto the span's
// start, a hit at / past its end is dropped — the outgoing pattern never
// plays the incoming one's steps and vice versa. On a retrigger, the hits
// of the steps in progress that fall before the range collapse into ONE hit
// at the range start (the latest one), the rest play on time. Zero shift +
// one repeat = the legacy walk exactly.
// OXO DRUMS: AppendTrackStepEvents appends nothing for ANY step of this
// track (not muted, every reachable gate step off, no CC lane with a step
// to send): GenerateTrackEvents skips its step walk. Most of a kit's 64
// tracks are empty, and the walk ran for each of them every render call.
inline bool TrackEmitsNothing(const TrackConfig &track) {
    if (track.mute) return false;
    const int gateCount = ClampInt(track.stepCount, 1, kStepCount);
    for (int step = 0; step < gateCount; ++step) {
        if (track.gateSteps[step] != 0) return false;
    }
    for (int lane = 0; lane < kCCLaneCount; ++lane) {
        if (track.ccNumber[lane] == 0) continue;
        const int ccCount = ClampInt(track.ccStepCount[lane], 1, kStepCount);
        for (int step = 0; step < ccCount; ++step) {
            if (ClampCCLaneStepValue(track.ccSteps[lane][step]) > 0) return false;
        }
    }
    return true;
}

inline void GenerateTrackEvents(const ConfigSnapshot &config,
                                int trackIndex,
                                double anchorBeat,
                                double rangeStartBeat,
                                double rangeEndBeat,
                                bool retriggerStepAtRangeStart,
                                GeneratedEvents &out,
                                double ownStartBeat = -kTimelineUnboundedBeat,
                                double ownEndBeat = kTimelineUnboundedBeat) {
    if (trackIndex < 0 || trackIndex >= kTrackCount || trackIndex >= config.trackCount) {
        return;
    }
    if (rangeEndBeat <= rangeStartBeat) {
        return;
    }

    const TrackConfig &track = config.tracks[trackIndex];
    if (TrackEmitsNothing(track)) {
        return;
    }
    int resolution = track.resolution;
    double stepLengthBeats = StepLengthBeatsForResolution(resolution);
    long long anchorStepOffset = (long long)std::floor(anchorBeat / stepLengthBeats);
    const int stepBegin = out.stepIntentCount, ccBegin = out.ccIntentCount, cutBegin = out.cutIntentCount;

    const long long rawCurrent = (long long)std::floor(rangeStartBeat / stepLengthBeats);
    long long refireRaw = rawCurrent - 1;
    int refireHit = -1, refireHitCount = 1;
    bool hitAtRangeStart = false;

    long long rawFirst = (long long)std::floor((rangeStartBeat - kMaxSwingDelayBeats) / stepLengthBeats) - 2;
    long long rawLast = (long long)std::floor(rangeEndBeat / stepLengthBeats) + 1;
    for (long long rawStepGlobal = rawFirst; rawStepGlobal <= rawLast; rawStepGlobal++) {
        double swungBeat = (double)rawStepGlobal * stepLengthBeats
            + SwingDelayBeatsForRawStep(rawStepGlobal, resolution, config.swingPercent);
        if (swungBeat >= ownEndBeat) continue;
        const bool refireCandidate = retriggerStepAtRangeStart && rawStepGlobal >= rawCurrent;
        if (swungBeat < ownStartBeat - 1.0e-9 && !(refireCandidate && rawStepGlobal == rawCurrent)) continue;
        const long long stepGlobal = rawStepGlobal - anchorStepOffset;
        double firstHitBeat = swungBeat + StepShiftBeats(track, trackIndex, stepGlobal, stepLengthBeats);
        if (firstHitBeat < ownStartBeat) firstHitBeat = ownStartBeat;
        const int hitCount = StepRepeats(track, trackIndex, stepGlobal);
        const double hitStrideBeats = stepLengthBeats / (double)hitCount;
        for (int hit = 0; hit < hitCount; ++hit) {
            const double hitBeat = firstHitBeat + hitStrideBeats * (double)hit;
            if (hitBeat >= ownEndBeat || hitBeat >= rangeEndBeat) break;
            if (hitBeat < rangeStartBeat) {
                if (refireCandidate && rawStepGlobal >= refireRaw) {
                    refireRaw = rawStepGlobal;
                    refireHit = hit;
                    refireHitCount = hitCount;
                }
                continue;
            }
            if (hitBeat == rangeStartBeat) hitAtRangeStart = true;
            AppendTrackStepEvents(config, trackIndex, stepGlobal, hitBeat, stepLengthBeats,
                                  out, hit, hitCount, hit == 0);
        }
    }
    if (refireHit >= 0 && !hitAtRangeStart) {
        AppendTrackStepEvents(config, trackIndex, refireRaw - anchorStepOffset, rangeStartBeat, stepLengthBeats,
                              out, refireHit, refireHitCount, true);
    }

    SortByBeat(out.stepIntents, stepBegin, out.stepIntentCount, [](const StepIntent &e) { return e.startBeat; });
    SortByBeat(out.ccIntents, ccBegin, out.ccIntentCount, [](const CCIntent &e) { return e.beat; });
    SortByBeat(out.cutIntents, cutBegin, out.cutIntentCount, [](const CutIntent &e) { return e.beat; });
}

} // namespace engine
} // namespace oxo
