#pragma once

// Per-voice sine LFO. One exclusive target per slot:
//   - PITCH: vibrato, modulates playhead rate by 2^(cents/1200)
//   - LPF  : bipolar cutoff modulation around the base LPF knob
//   - LOOP : NOT handled here — the loop point is slot state, so the engine
//            applies it itself at block rate from the slot's FREE phase
//            (SamplerEngine::RenderAdd); frames stay neutral, and in TRIG
//            mode the target is deliberately inert.
//   - PD   : bipolar phase-distortion amount; the voice warps its read
//            position inside the loop cycle (VoicePlayhead::Taps), so a
//            square single cycle becomes a pulse of moving width.
//
// Knobs are the slot's raw 0..100 values:
//   SPEED : exponential kLfoRateMinHz..kLfoRateMaxHz
//   DEPTH : linear amount (pitch mode max = kLfoDepthMaxCents)
//   DELAY : linear 0..kLfoDelayMaxSeconds fade-in of DEPTH after note-on
//
// Phase and the delay ramp restart at note-on (Start). The engine pushes
// VoiceLfoParams every render block so knob sweeps act on already-ringing
// voices; SetParams keeps phase/ramp continuity, only derived values change.

#include <cmath>

#include "InlineHint.hpp"
#include "SamplerTypes.hpp"

namespace oxo {
namespace sampler {

// Knob mapping ends (tune by ear later, like the filter cutoffs).
inline constexpr double kLfoRateMinHz = 0.05;
inline constexpr double kLfoRateMaxHz = 25.0;
inline constexpr double kLfoDepthMaxCents = 100.0;
inline constexpr double kLfoDelayMaxSeconds = 2.0;

// Tabulated (the same expression per knob value): the FREE LFO of every
// pad, idle ones included, reads it each render block.
inline double LfoRateKnobToHz(int knob) {
    struct Table {
        double hz[101];
        Table() {
            for (int k = 0; k <= 100; ++k) {
                const double normalized = (double)k / 100.0;
                hz[k] = kLfoRateMinHz * std::pow(kLfoRateMaxHz / kLfoRateMinHz, normalized);
            }
        }
    };
    static const Table table;
    return table.hz[ClampInt(knob, 0, 100)];
}

inline double LfoDepthKnobToCents(int knob) {
    return (double)ClampInt(knob, 0, 100) / 100.0 * kLfoDepthMaxCents;
}

inline double LfoDelayKnobToSeconds(int knob) {
    return (double)ClampInt(knob, 0, 100) / 100.0 * kLfoDelayMaxSeconds;
}

// Everything a voice's LFO depends on; the engine builds one per slot per
// render block (LfoParamsForSlot) and pushes it to each voice.
struct VoiceLfoParams {
    int rate = 18;
    int depth = 0; // 0 = off
    int delay = 0;
    int target = kLfoTargetPitch;
    double sampleRate = 44100.0;

    bool operator==(const VoiceLfoParams &other) const {
        return rate == other.rate && depth == other.depth && delay == other.delay &&
               target == other.target &&
               sampleRate == other.sampleRate;
    }
    bool operator!=(const VoiceLfoParams &other) const { return !(*this == other); }
};

inline VoiceLfoParams LfoParamsForSlot(const SlotConfig &slot, double hostSampleRate) {
    VoiceLfoParams params;
    params.rate = slot.lfoRate;
    params.depth = slot.lfoDepth;
    params.delay = slot.lfoDelay;
    params.target = slot.lfoTarget;
    params.sampleRate = hostSampleRate;
    return params;
}

struct VoiceLfoFrame {
    double pitchScale = 1.0;
    double lpfBipolar = 0.0; // -1..+1 scaled by DEPTH+DELAY ramp
    double phaseDistortionBipolar = 0.0; // -1..+1 scaled by DEPTH+DELAY ramp (PD target)
    double positionBipolar = 0.0; // -1..+1 scaled by DEPTH+DELAY ramp (POS target, wave offset)
};

class VoiceLfo {
public:
    // Note-on: phase and delay ramp restart.
    void Start() {
        mPhase = 0.0;
        mElapsedSamples = 0.0;
    }

    void SetParams(const VoiceLfoParams &params) {
        if (mHaveParams && params == mParams) return;
        mParams = params;
        mHaveParams = true;

        const double rate = params.sampleRate > 0.0 ? params.sampleRate : 44100.0;
        mPhaseIncrement = LfoRateKnobToHz(params.rate) / rate;
        mDepthUnit = (double)ClampInt(params.depth, 0, 100) / 100.0;
        mDelaySamples = LfoDelayKnobToSeconds(params.delay) * rate;
        mTarget = ClampLfoTarget(params.target);
    }

    // NextFrame would return the neutral frame whatever the phase (depth 0,
    // or the LOOP target the engine applies itself): Skip() is enough.
    bool Neutral() const { return mDepthUnit <= 0.0 || mTarget == kLfoTargetLoop; }

    // NextFrame's time advance alone (same arithmetic, so a later depth
    // change finds the same phase / delay ramp).
    OXO_ALWAYS_INLINE void Skip() {
        mPhase += mPhaseIncrement;
        if (mPhase >= 1.0) mPhase -= std::floor(mPhase);
        mElapsedSamples += 1.0;
    }

    // Per-sample output; advances phase and delay ramp every call.
    // Depth 0 is an exact bypass, but time still advances so a depth change
    // mid-note keeps phase/delay continuity.
    OXO_ALWAYS_INLINE VoiceLfoFrame NextFrame() {
        VoiceLfoFrame out;
        const double phase = mPhase;
        const double elapsed = mElapsedSamples;
        mPhase += mPhaseIncrement;
        if (mPhase >= 1.0) mPhase -= std::floor(mPhase);
        mElapsedSamples += 1.0;

        if (mDepthUnit <= 0.0) return out;
        double ramp = 1.0;
        if (mDelaySamples > 0.0 && elapsed < mDelaySamples) {
            ramp = elapsed / mDelaySamples;
        }
        const double bipolar = std::sin(2.0 * 3.141592653589793 * phase) * mDepthUnit * ramp;
        if (mTarget == kLfoTargetLpf) {
            out.lpfBipolar = bipolar;
            return out;
        }
        if (mTarget == kLfoTargetPhaseDistortion) {
            out.phaseDistortionBipolar = bipolar;
            return out;
        }
        if (mTarget == kLfoTargetPosition) {
            out.positionBipolar = bipolar;
            return out;
        }
        if (mTarget != kLfoTargetPitch) return out; // LOOP: engine-applied, FREE only
        const double cents = bipolar * kLfoDepthMaxCents;
        out.pitchScale = std::exp2(cents / 1200.0);
        return out;
    }

private:
    VoiceLfoParams mParams;
    bool mHaveParams = false;
    double mPhaseIncrement = 0.0;
    double mDepthUnit = 0.0;
    double mDelaySamples = 0.0;
    double mPhase = 0.0;
    double mElapsedSamples = 0.0;
    int mTarget = kLfoTargetPitch;
};

} // namespace sampler
} // namespace oxo
