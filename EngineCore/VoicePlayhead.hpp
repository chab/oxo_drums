#pragma once

// Playback-position state machine for one voice. Pure math: it never touches
// audio data. The voice render loop reads the sample at Taps() (interpolation
// / clamping to the file is the reader's job), then calls Advance() once per
// output sample.
//
// Phases:
//   Initial : playStart -> playEnd (reversed when playEnd < playStart)
//   Loop    : cycles the loop region [loopMin .. loopMax]
//             forward   = wrap around in the initial direction
//             alternate = ping-pong, reversing at each boundary
// One-shot (loop off / empty loop region) goes inactive at playEnd.
// Forward playback covers [playStart .. playEnd), reverse covers
// (playEnd .. playStart].
//
// SetRegion applies slider edits to a RINGING voice (S612-style live
// tweaking): boundaries move under the playhead and the next Advance()
// honors them.

#include <algorithm>
#include <cmath>

#include "SlotRegion.hpp"
#include "InlineHint.hpp"

namespace oxo {
namespace sampler {

// Phase distortion (PD): the loop cycle's midpoint is read at phase `w`
// instead of 0.5 (LFO depth 100 sweeps w over 0.5 ± kPhaseDistortionMaxSwing). Casio CZ
// style piecewise-linear phase map, applied on READ only: the playhead's
// own position is never touched, so the loop wrap, the wavetable carry and
// the crossfade seam are unchanged. Continuous in both the phase and `w`,
// so a live sweep never clicks — on a square cycle the kink IS the pulse
// edge. The compressed half is read up to 1/(1-w) times faster, hence the
// swing cap (aliasing on sharp material; ear-test before widening).
inline constexpr double kPhaseDistortionMaxSwing = 0.45;

inline double DistortCyclePhase(double phase, double w) {
    if (phase < w) return phase * (0.5 / w);
    return 0.5 + (phase - w) * (0.5 / (1.0 - w));
}

// Two read positions with gains: tap B is only used near the seam of a
// forward loop with crossfade, or around an alternate loop's turnarounds
// (equal power: gainA² + gainB² == 1). Tap B's position may sit
// outside the loop region (that is the point of the crossfade); the reader
// clamps to the usable portion.
//
// wrapLoop: tap A sits inside a running FORWARD loop, so the interpolator's
// neighbour frames must wrap inside [wrapMin .. wrapMax) instead of reading
// past the seam (a wavetable's next cycle, a click per period otherwise).
// Tap B is never wrapped: its whole point is to read across the seam.
struct PlayheadTaps {
    double posA = 0.0;
    double gainA = 1.0;
    double posB = 0.0;
    double gainB = 0.0;
    bool hasB = false;
    bool wrapLoop = false;
    int wrapMin = 0;
    int wrapMax = 0;
};

class VoicePlayhead {
public:
    // increment > 0: playback speed in source samples per output sample
    // (pitch ratio x rate compensation). startPos: RandomizedStart(...) or
    // region.playStart.
    void Start(const PlayRegion &region, int loopMode, double increment, double startPos) {
        mRegion = region;
        mLoopMode = ClampLoopMode(loopMode);
        mIncrement = increment > 0.0 ? increment : 0.0;
        mDirection = region.reverse ? -1.0 : 1.0;
        mPosition = startPos;
        mPhase = kPhaseInitial;

        if (mIncrement <= 0.0) {
            mPhase = kPhaseInactive;
            return;
        }
        // Degenerate playable portion: one-shot has nothing to play; loop
        // modes enter the loop region directly (happy accidents wanted).
        if (mPosition == mRegion.playEnd) {
            if (LoopUsable()) {
                mPhase = kPhaseLoop;
            } else {
                mPhase = kPhaseInactive;
            }
        }
    }

    // Live region/mode update: keeps the current position and phase, so the
    // playhead simply runs into the new boundaries. Direction follows the
    // region's reverse flag except while ping-ponging (alternate loop owns
    // its direction). Loop turned OFF drops back to the initial phase and
    // finishes at playEnd like a one-shot; an EMPTY loop region (loop point
    // dragged exactly onto the end point) instead parks at loopMin so the
    // voice survives a slider ride-through and resumes when it re-opens.
    //
    // Wavetable browsing moves the WHOLE loop by multiples of its own length
    // (the trim steps by single cycles): a looping playhead left outside the
    // moved loop is carried along by whole loop lengths, so its phase inside
    // the cycle is untouched and the step is click-free in both directions.
    // Any other live edit (loop length changed) keeps the run-into behaviour.
    void SetRegion(const PlayRegion &region, int loopMode) {
        if (mPhase == kPhaseInactive) return;
        const double previousLoopLen = mRegion.loopMax - mRegion.loopMin;
        const double loopLen = region.loopMax - region.loopMin;
        if (mPhase == kPhaseLoop && loopLen > 0.0 && loopLen == previousLoopLen &&
            (mPosition < region.loopMin || mPosition >= region.loopMax)) {
            const double shift = std::floor((mPosition - region.loopMin) / loopLen) * loopLen;
            mPosition -= shift;
        }
        mRegion = region;
        mLoopMode = ClampLoopMode(loopMode);
        if (!(mPhase == kPhaseLoop && mLoopMode == kLoopModeAlternate)) {
            mDirection = region.reverse ? -1.0 : 1.0;
        }
        if (mPhase == kPhaseLoop && mLoopMode == kLoopModeOff) {
            mPhase = kPhaseInitial;
        }
    }

    bool Active() const { return mPhase != kPhaseInactive; }
    double Position() const { return mPosition; }
    void SetPosition(double position) { mPosition = position; }
    double Increment() const { return mIncrement; }
    double Direction() const { return mDirection; }
    // True when the loop would keep this head alive past the END (a loop
    // mode is on and the region's loop points make sense).
    bool LoopUsable() const {
        return mLoopMode != kLoopModeOff && mRegion.loopEnabled &&
               (mRegion.loopMax - mRegion.loopMin) > 0.0;
    }

    int PlainInteriorRun(int maxFrames, double rateScale, int sampleLength, double &outStep) const {
        if (mPhase == kPhaseInactive || maxFrames <= 0 || sampleLength < 4 ||
            mIncrement <= 0.0 || rateScale <= 0.0) {
            return 0;
        }
        const double step = mDirection * mIncrement * rateScale;
        if (step == 0.0) return 0;
        outStep = step;

        double lo = 1.0;
        double hi = (double)(sampleLength - 2);
        const bool forward = step > 0.0;

        if (!LoopUsable()) {
            if (mPhase == kPhaseLoop) return 0;
            if (forward) hi = std::min(hi, mRegion.playEnd);
            else lo = std::max(lo, mRegion.playEnd);
        } else if (mLoopMode == kLoopModeAlternate) {
            if (mPhase == kPhaseInitial) {
                if (forward) {
                    hi = std::min(hi, mRegion.playEnd);
                    if (mRegion.playEnd == mRegion.loopMax) {
                        hi = std::min(hi, mRegion.loopMax - mRegion.altCrossfadeAtMaxSmpl);
                    }
                } else {
                    lo = std::max(lo, mRegion.playEnd);
                    if (mRegion.playEnd == mRegion.loopMin) {
                        lo = std::max(lo, mRegion.loopMin + mRegion.altCrossfadeAtMinSmpl);
                    }
                }
            } else {
                lo = std::max(lo, mRegion.loopMin + mRegion.altCrossfadeAtMinSmpl);
                hi = std::min(hi, mRegion.loopMax - mRegion.altCrossfadeAtMaxSmpl);
            }
        } else if (mLoopMode == kLoopModeForward) {
            const bool willWrap = mPhase == kPhaseLoop || mRegion.playEnd == mRegion.loopMax;
            if (mPhase == kPhaseInitial) {
                if (forward) hi = std::min(hi, mRegion.playEnd);
                else lo = std::max(lo, mRegion.playEnd);
                if (!mRegion.crossfadeAfterSeam && mRegion.crossfadeSmpl > 0.0) {
                    if (forward) hi = std::min(hi, mRegion.loopMax - mRegion.crossfadeSmpl);
                    else lo = std::max(lo, mRegion.loopMin + mRegion.crossfadeSmpl);
                }
                if (willWrap) {
                    if (mPosition < mRegion.loopMin) {
                        if (forward) hi = std::min(hi, mRegion.loopMin);
                    } else if (mPosition >= mRegion.loopMax) {
                        if (!forward) lo = std::max(lo, mRegion.loopMax);
                    } else {
                        lo = std::max(lo, (double)((int)mRegion.loopMin + 1));
                        hi = std::min(hi, (double)((int)mRegion.loopMax - 2));
                    }
                }
            } else {
                lo = std::max(lo, (double)((int)mRegion.loopMin + 1));
                hi = std::min(hi, (double)((int)mRegion.loopMax - 2));
                if (mRegion.crossfadeSmpl > 0.0) {
                    if (mRegion.crossfadeAfterSeam) {
                        if (forward) lo = std::max(lo, mRegion.loopMin + mRegion.crossfadeSmpl);
                        else hi = std::min(hi, mRegion.loopMax - mRegion.crossfadeSmpl);
                    } else {
                        if (forward) hi = std::min(hi, mRegion.loopMax - mRegion.crossfadeSmpl);
                        else lo = std::max(lo, mRegion.loopMin + mRegion.crossfadeSmpl);
                    }
                }
            }
        }

        lo += 1e-6;
        hi -= 1e-6;
        if (mPosition < lo || mPosition >= hi) return 0;

        int n = forward
            ? (int)std::floor((hi - mPosition) / step)
            : (int)std::floor((mPosition - lo) / (-step));
        if (n <= 0) return 0;
        if (n > maxFrames) n = maxFrames;
        return n;
    }

    // Retune a RUNNING playhead (portamento target change): position, phase and
    // direction are kept — only the speed changes.
    void SetIncrement(double increment) {
        if (increment > 0.0) mIncrement = increment;
    }

    // phaseDistortionBipolar: -1..+1 phase-distortion amount (LFO PD target), 0 = none.
    // Only acts while the position sits inside a usable loop region.
    OXO_ALWAYS_INLINE PlayheadTaps Taps(double phaseDistortionBipolar = 0.0) const {
        PlayheadTaps taps;
        taps.posA = mPosition;
        if (!LoopUsable()) return taps;
        const double loopLen = mRegion.loopMax - mRegion.loopMin;
        if (phaseDistortionBipolar != 0.0 && mPosition >= mRegion.loopMin && mPosition < mRegion.loopMax) {
            const double w = 0.5 + std::fmin(std::fmax(phaseDistortionBipolar, -1.0), 1.0) * kPhaseDistortionMaxSwing;
            const double phase = (mPosition - mRegion.loopMin) / loopLen;
            taps.posA = mRegion.loopMin + DistortCyclePhase(phase, w) * loopLen;
        }
        if (mLoopMode == kLoopModeAlternate) {
            AlternateTaps(taps);
            return taps;
        }
        if (mLoopMode != kLoopModeForward) return taps;
        // First pass counts too when the playable portion ends at the seam
        // (single cycle): what follows loopMax on the way in IS loopMin.
        const bool willWrap = mPhase == kPhaseLoop || mRegion.playEnd == mRegion.loopMax;
        if (willWrap && taps.posA >= mRegion.loopMin && taps.posA < mRegion.loopMax) {
            taps.wrapMin = (int)mRegion.loopMin;
            taps.wrapMax = (int)mRegion.loopMax;
            taps.wrapLoop = taps.wrapMax - taps.wrapMin > 0;
        }
        if (mRegion.crossfadeSmpl <= 0.0) return taps;
        // `fade` = how far into the blend we are (0 = all tap A, 1 = all tap
        // B). Tap B is the same moment of the OTHER side of the seam, one
        // loop length away, so both taps are continuous through the wrap.
        double fade = 0.0;
        if (mRegion.crossfadeAfterSeam) {
            // Blend after the wrap only: on the first pass the loop start is
            // just the start, nothing was playing before it.
            if (mPhase != kPhaseLoop) return taps;
            const double distFromSeam = (mDirection > 0.0) ? (mPosition - mRegion.loopMin)
                                                           : (mRegion.loopMax - mPosition);
            if (distFromSeam >= mRegion.crossfadeSmpl) return taps;
            // Tap B (the material past the loop end) fades OUT, tap A in.
            fade = 1.0 - distFromSeam / mRegion.crossfadeSmpl;
            taps.posB = (mDirection > 0.0) ? (taps.posA + loopLen) : (taps.posA - loopLen);
        } else {
            // Distance to the wrap seam in the travel direction.
            const double distToSeam = (mDirection > 0.0) ? (mRegion.loopMax - mPosition)
                                                         : (mPosition - mRegion.loopMin);
            if (distToSeam >= mRegion.crossfadeSmpl) return taps;
            fade = 1.0 - distToSeam / mRegion.crossfadeSmpl;
            taps.posB = (mDirection > 0.0) ? (taps.posA - loopLen) : (taps.posA + loopLen);
        }
        // Equal-power curve: a linear blend of two signals that are not in
        // phase dips up to -3 dB at the middle (the loop "breathes" at every
        // seam, as if faded against silence). cos/sin keeps the power
        // constant; only perfectly correlated material gains a little there.
        const double angle = fade * 1.5707963267948966; // pi/2
        taps.gainA = std::cos(angle);
        taps.gainB = std::sin(angle);
        taps.hasB = true;
        return taps;
    }

    // rateScale: per-sample multiplier on the increment (pitch LFO); 1 = none.
    OXO_ALWAYS_INLINE void Advance(double rateScale = 1.0) {
        if (mPhase == kPhaseInactive) return;
        mPosition += mDirection * mIncrement * rateScale;

        if (mPhase == kPhaseInitial) {
            const bool pastEnd = (mDirection > 0.0) ? (mPosition >= mRegion.playEnd)
                                                    : (mPosition <= mRegion.playEnd);
            if (!pastEnd) return;
            if (!LoopUsable()) {
                mPhase = kPhaseInactive;
                return;
            }
            mPhase = kPhaseLoop;
        }

        if (mPhase == kPhaseLoop) {
            if (mLoopMode == kLoopModeAlternate) {
                Reflect();
            } else {
                Wrap();
            }
        }
    }

private:
    enum Phase { kPhaseInactive, kPhaseInitial, kPhaseLoop };

    // ALTERNATE X-FADE: rounds the turnaround. A reflection is continuous in
    // value but its slope flips sign (a cusp, a soft click per bounce). In the
    // window before AND after a boundary E the output blends the INCOMING
    // path continued straight through E with the OUTGOING (reflected) path
    // extended backwards — two smooth signals, so the blend is smooth. Tap B
    // is the mirror 2E - posA, the material just beyond the boundary. Equal
    // power over the whole window: approaching, phi runs 0 -> pi/4 with
    // gainA = cos (playhead = incoming path); leaving, pi/4 -> pi/2 with
    // gainA = sin (playhead = reflected path). At E both taps coincide at
    // 0.707: continuous through the bounce. First pass: only the approach to
    // playEnd counts (that is where the first bounce happens).
    OXO_ALWAYS_INLINE void AlternateTaps(PlayheadTaps &taps) const {
        double boundary = 0.0;
        double fadeLen = 0.0;
        double dist = 0.0;
        bool leaving = false;
        const double toMax = mRegion.loopMax - mPosition;
        const double fromMin = mPosition - mRegion.loopMin;
        if (mDirection > 0.0) {
            if (mPhase != kPhaseLoop && mRegion.playEnd != mRegion.loopMax) return;
            if (toMax < mRegion.altCrossfadeAtMaxSmpl) {
                boundary = mRegion.loopMax; fadeLen = mRegion.altCrossfadeAtMaxSmpl; dist = toMax;
            } else if (mPhase == kPhaseLoop && fromMin < mRegion.altCrossfadeAtMinSmpl) {
                boundary = mRegion.loopMin; fadeLen = mRegion.altCrossfadeAtMinSmpl; dist = fromMin;
                leaving = true;
            } else {
                return;
            }
        } else {
            if (mPhase != kPhaseLoop && mRegion.playEnd != mRegion.loopMin) return;
            if (fromMin < mRegion.altCrossfadeAtMinSmpl) {
                boundary = mRegion.loopMin; fadeLen = mRegion.altCrossfadeAtMinSmpl; dist = fromMin;
            } else if (mPhase == kPhaseLoop && toMax < mRegion.altCrossfadeAtMaxSmpl) {
                boundary = mRegion.loopMax; fadeLen = mRegion.altCrossfadeAtMaxSmpl; dist = toMax;
                leaving = true;
            } else {
                return;
            }
        }
        if (fadeLen <= 0.0 || dist < 0.0) return;
        const double quarter = 0.78539816339744831; // pi/4
        const double phi = leaving ? quarter * (1.0 + dist / fadeLen)
                                   : quarter * (1.0 - dist / fadeLen);
        taps.posB = 2.0 * boundary - taps.posA;
        taps.gainA = leaving ? std::sin(phi) : std::cos(phi);
        taps.gainB = leaving ? std::cos(phi) : std::sin(phi);
        taps.hasB = true;
    }

    OXO_ALWAYS_INLINE void Wrap() {
        const double loopLen = mRegion.loopMax - mRegion.loopMin;
        if (loopLen <= 0.0) { // empty loop region: park (no fmod-by-zero NaN)
            mPosition = mRegion.loopMin;
            return;
        }
        if (mDirection > 0.0 && mPosition >= mRegion.loopMax) {
            mPosition = mRegion.loopMin + std::fmod(mPosition - mRegion.loopMax, loopLen);
        } else if (mDirection < 0.0 && mPosition <= mRegion.loopMin) {
            mPosition = mRegion.loopMax - std::fmod(mRegion.loopMin - mPosition, loopLen);
        }
    }

    OXO_ALWAYS_INLINE void Reflect() {
        if (mRegion.loopMax - mRegion.loopMin <= 0.0) { // empty region: park
            mPosition = mRegion.loopMin;
            return;
        }
        // Bounded: increments are far smaller than typical loop regions,
        // but stay safe for absurd pitch ratios.
        for (int guard = 0; guard < 8; ++guard) {
            if (mDirection > 0.0 && mPosition > mRegion.loopMax) {
                mPosition = mRegion.loopMax - (mPosition - mRegion.loopMax);
                mDirection = -1.0;
            } else if (mDirection < 0.0 && mPosition < mRegion.loopMin) {
                mPosition = mRegion.loopMin + (mRegion.loopMin - mPosition);
                mDirection = 1.0;
            } else {
                return;
            }
        }
        mPosition = std::fmin(std::fmax(mPosition, mRegion.loopMin), mRegion.loopMax);
    }

    PlayRegion mRegion;
    int mLoopMode = kLoopModeOff;
    double mIncrement = 0.0;
    double mDirection = 1.0;
    double mPosition = 0.0;
    Phase mPhase = kPhaseInactive;
};

} // namespace sampler
} // namespace oxo
