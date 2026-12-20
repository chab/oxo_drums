#pragma once

// Core POD types shared by the pure engine core. Constants and layout are
// ported 1:1 from the legacy engine in OxoStepsAudioUnit.mm (AppPlay*), but
// reorganized per track instead of parallel arrays.

#include <cstdint>

namespace oxo {
namespace engine {

inline constexpr int kStepCount = 128; // Oxo Drums (parents: 64)
inline constexpr int kDefaultStepCount = 16;
inline constexpr int kTrackCount = 16; // Oxo Drums: one track per pad of an engine
// Oxo Drums: CC lanes per track (was ccA / ccB = 2), one per sampler
// control target the sequencer offers. Lane 0 keeps the parents' "ccA"
// semantics in the tests.
inline constexpr int kCCLaneCount = 19;
inline constexpr int kNotePoolMax = 128;
inline constexpr int kChordIntervalLimit = 16;
inline constexpr int kTrackActiveNoteLimit = kChordIntervalLimit + 1;
// OXO DRUMS: one note per step (parents: kTrackActiveNoteLimit). A pad's
// chord rides `outputChordIntervals`; per-step chords were never filled
// past note 0, and [kStepCount][17] was a third of every TrackConfig.
inline constexpr int kStepChordNoteLimit = 1;
inline constexpr int kMIDIOutOffsetMsLimit = 200;
// OXO DRUMS: SHIFT lane (hundredths of a step, +-kShiftStepMax: a step
// never reaches its neighbour's tick) and REPEATS lane (1..kRepeatsMax hits
// inside the step).
inline constexpr int kShiftStepMax = 90;
inline constexpr int kRepeatsMax = 4;
// OXO DRUMS: "no ownership bound" (ConfigTimeline::ConfigStartAt /
// NextChangeAfter, GenerateTrackEvents).
inline constexpr double kTimelineUnboundedBeat = 1.0e300;

enum FillMode : int {
    kFillModeEmpty = 0,
    kFillModeCircular = 1,
    kFillModeCircularOctUp = 2,
    kFillModeCircularOctDown = 3,
};

// Pattern playback direction. Every direction maps the monotonic step
// counter inside EACH lane's own active window (see DirectedLaneIndex), so
// polymetric lanes keep their full range. Random is a deterministic hash of
// (stepGlobal, trackIndex) shared by all lanes of one tick, so pure range
// re-evaluation and the UI playhead stay in sync. Smart-random emits a
// deterministic no-repeat permutation inside each lane window block.
enum PatternDirection : int {
    kPatternDirectionForward = 0,
    kPatternDirectionBackward = 1,
    kPatternDirectionPingPong = 2,
    kPatternDirectionPingPong2 = 3,
    kPatternDirectionRandom = 4,
    kPatternDirectionSmartRandom = 5,
};

inline int ClampPatternDirection(int direction) {
    if (direction < kPatternDirectionForward || direction > kPatternDirectionSmartRandom) {
        return kPatternDirectionForward;
    }
    return direction;
}

inline int ClampMIDIOutOffsetMs(int offsetMs) {
    if (offsetMs < -kMIDIOutOffsetMsLimit) {
        return -kMIDIOutOffsetMsLimit;
    }
    if (offsetMs > kMIDIOutOffsetMsLimit) {
        return kMIDIOutOffsetMsLimit;
    }
    return offsetMs;
}

struct TrackConfig {
    int resolution = 16;
    int direction = kPatternDirectionForward;
    int stepCount = kDefaultStepCount;
    int tieStepCount = kDefaultStepCount;
    int notesStepCount = kDefaultStepCount;
    int octaveStepCount = kDefaultStepCount;
    int velocityStepCount = kDefaultStepCount;
    int lengthStepCount = kDefaultStepCount;
    int probabilityStepCount = kDefaultStepCount;
    int shiftStepCount = kDefaultStepCount;
    int repeatsStepCount = kDefaultStepCount;
    int ccStepCount[kCCLaneCount] = {
        kDefaultStepCount, kDefaultStepCount, kDefaultStepCount, kDefaultStepCount,
        kDefaultStepCount, kDefaultStepCount, kDefaultStepCount, kDefaultStepCount,
        kDefaultStepCount, kDefaultStepCount, kDefaultStepCount, kDefaultStepCount,
        kDefaultStepCount, kDefaultStepCount, kDefaultStepCount, kDefaultStepCount,
        kDefaultStepCount, kDefaultStepCount, kDefaultStepCount};
    std::uint8_t channel = 0;
    bool mute = false;
    // Controller number per CC lane; 0 = the lane emits nothing.
    std::uint8_t ccNumber[kCCLaneCount] = {1, 2};
    // Oxo Drums: SMOOTH (slew) per CC lane, 0..100 knob, 0 = instant. Not
    // used by the generator (the receiver slews); carried with the pattern
    // so it follows pattern switches like everything else.
    std::uint8_t ccSmooth[kCCLaneCount] = {};
    std::uint8_t portamentoCCNumber = 0; // 0 = feature off, 1-127 = CC number
    std::uint8_t portamentoOnValue = 127;
    std::uint8_t portamentoOffValue = 0;
    int fillMode = kFillModeCircular;
    int trackOctave = 0;
    int trackTranspose = 0;
    int outputChordCount = 0;
    int outputChordIntervals[kChordIntervalLimit] = {};
    int gateSteps[kStepCount] = {}; // 0 off, else the note length in steps (Oxo Drums; 1 = one step)
    int tieSteps[kStepCount] = {};
    int notesSteps[kStepCount] = {};
    int noteStepChordCounts[kStepCount] = {};
    int noteStepChordValues[kStepCount][kStepChordNoteLimit] = {};
    int fixSteps[kStepCount] = {};
    int octaveSteps[kStepCount] = {};
    int velocitySteps[kStepCount] = {};
    int lengthSteps[kStepCount] = {};
    int probabilitySteps[kStepCount] = {};
    // OXO DRUMS: the step's whole tick (CCs + note) moves by shift / 100
    // steps; repeats N (0 / 1 = one hit) = N hits a step / N apart, the
    // last one carrying the note's extra length and its tie mode.
    int shiftSteps[kStepCount] = {};
    int repeatsSteps[kStepCount] = {};
    int ccSteps[kCCLaneCount][kStepCount] = {};
};

struct ConfigSnapshot {
    int trackCount = 1;
    TrackConfig tracks[kTrackCount];
    int notePool[kNotePoolMax] = {};
    int notePoolCount = 0;
    int swingPercent = 50;
};

// Musical-time output of pure generation. Sample-time conversion happens in
// the adapter; the NoteReconciler owns note-on/off pairing and flushes.
// One StepIntent = the note group started by one gate step (legacy tracks
// active notes per track as one group, so tie/legato handover is group-wise).
struct StepIntent {
    double startBeat = 0.0;
    // Natural gate length (stepLength * length% / 100). 0 when tieMode > 0:
    // the group stays open until the track's next note group starts.
    double durationBeats = 0.0;
    long long stepGlobal = 0;
    int trackIndex = 0;
    std::uint8_t channel = 0;
    std::uint8_t velocity = 100;
    int tieMode = 0; // 0 normal, 1 tie (off at next group), 2 legato (overlap)
    // Portamento-switch CC config stamped from TrackConfig (0 = feature off).
    // The delayed ON/OFF sends fire at startBeat + portamentoDelayBeats
    // (90% of a step at the track's resolution).
    std::uint8_t portamentoCC = 0;
    std::uint8_t portamentoOnValue = 127;
    std::uint8_t portamentoOffValue = 0;
    double portamentoDelayBeats = 0.0;
    int noteCount = 0;
    std::uint8_t notes[kTrackActiveNoteLimit] = {};
};

struct CCIntent {
    double beat = 0.0;
    int trackIndex = 0;
    std::uint8_t channel = 0;
    std::uint8_t controller = 0;
    std::uint8_t value = 0;
};

// Muted tracks stop their active notes at every step tick (legacy behavior);
// the reconciler ignores cuts when nothing is active.
struct CutIntent {
    double beat = 0.0;
    int trackIndex = 0;
};

} // namespace engine
} // namespace oxo
