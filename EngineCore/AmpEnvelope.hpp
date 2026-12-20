#pragma once

#include <cmath>

#include "InlineHint.hpp"

// Amp envelope, RC shaped like the analog chips it is modelled on (Roland
// IR3R01 in the SH-101 / Juno-6, Curtis CEM3310 in the Pro-One / Prophet-5):
// every stage is a one-pole `level += (target - level) * k`. Attack charges
// toward kAttackOvershoot and hands over to decay the moment it crosses 1
// (concave, midpoint at ~2/3 of the time); decay discharges toward the
// sustain level; release discharges toward 0 from the CURRENT level, a
// constant dB/s slope with no cliff at the end, done below kDoneLevel.
// Times are output samples (the engine maps 0..100 knobs): attack = the
// time to reach 1, decay / release = kDecayReleaseTimeConstants time
// constants (Roland's spec convention, ~95% of the travel). Sustain is 0..1.
// SUSTAIN and RELEASE are live on a ringing note (SetSustainLevel /
// SetReleaseSamples, pushed per block); ATTACK and DECAY are read at Start.
// BeginFade is the MONO retrigger tail: a short LINEAR fade to 0.

namespace oxo {
namespace sampler {

inline constexpr double kEnvAttackOvershoot = 1.2;
inline constexpr double kEnvDecayReleaseTimeConstants = 3.0;
inline constexpr double kEnvDoneLevel = 1e-4; // -80 dB

class AmpEnvelope {
public:
    void Start(double attackSamples, double decaySamples, double sustainLevel,
               double releaseSamples) {
        mReleaseSamples = releaseSamples;
        mSustainLevel = sustainLevel < 0.0 ? 0.0 : (sustainLevel > 1.0 ? 1.0 : sustainLevel);
        mLevel = 0.0;
        if (attackSamples < 1.0) {
            mLevel = 1.0;
            beginDecay(decaySamples);
        } else {
            // tau such that the charge toward the overshoot crosses 1 at attackSamples.
            const double tau = attackSamples / std::log(kEnvAttackOvershoot / (kEnvAttackOvershoot - 1.0));
            mAttackK = 1.0 - std::exp(-1.0 / tau);
            mDecaySamples = decaySamples;
            mPhase = kPhaseAttack;
        }
    }

    // Compatibility: AR (sustain 1, no decay).
    void Start(double attackSamples, double releaseSamples) {
        Start(attackSamples, 0.0, 1.0, releaseSamples);
    }

    void Release() {
        if (mPhase == kPhaseDone || mPhase == kPhaseFade) return;
        if (mReleaseSamples < 1.0) {
            mLevel = 0.0;
            mPhase = kPhaseDone;
            return;
        }
        mReleaseMul = DischargeMul(mReleaseSamples);
        mPhase = kPhaseRelease;
    }

    // Linear fade to 0 from the current level over fadeSamples (mono
    // retrigger tail); ignores the RELEASE knob from here on.
    void BeginFade(double fadeSamples) {
        if (mPhase == kPhaseDone) return;
        if (fadeSamples < 1.0) {
            mLevel = 0.0;
            mPhase = kPhaseDone;
            return;
        }
        mFadeStep = mLevel / fadeSamples;
        mPhase = kPhaseFade;
    }

    // Live SUSTAIN knob. Decay: the RC simply re-aims at the new target (a
    // target above the current level slews up instead, so a long decay does
    // not make the knob sluggish). Sustain: the level slews to the new value
    // over slewSamples (a short fixed linear ramp, fader-like, no step).
    // Attack / release / fade / done only remember it.
    void SetSustainLevel(double sustainLevel, double slewSamples) {
        sustainLevel = sustainLevel < 0.0 ? 0.0 : (sustainLevel > 1.0 ? 1.0 : sustainLevel);
        if (sustainLevel == mSustainLevel) return;
        mSustainLevel = sustainLevel;
        if (mPhase == kPhaseDecay) {
            if (mLevel <= mSustainLevel) beginSlew(slewSamples);
            return;
        }
        if (mPhase == kPhaseSustain || mPhase == kPhaseSlew) beginSlew(slewSamples);
    }

    void SetReleaseSamples(double releaseSamples) {
        if (releaseSamples == mReleaseSamples) return;
        mReleaseSamples = releaseSamples;
        if (mPhase != kPhaseRelease) return;
        if (mReleaseSamples < 1.0) {
            mLevel = 0.0;
            mPhase = kPhaseDone;
            return;
        }
        mReleaseMul = DischargeMul(mReleaseSamples);
    }

    bool Done() const { return mPhase == kPhaseDone; }
    bool Idle() const { return mPhase == kPhaseSustain || mPhase == kPhaseDone; }
    float Level() const { return (float)mLevel; }

    OXO_ALWAYS_INLINE float Next() {
        const float level = (float)mLevel;
        switch (mPhase) {
            case kPhaseAttack:
                mLevel += (kEnvAttackOvershoot - mLevel) * mAttackK;
                if (mLevel >= 1.0) {
                    mLevel = 1.0;
                    beginDecay(mDecaySamples);
                }
                break;
            case kPhaseDecay:
                mLevel += (mSustainLevel - mLevel) * mDecayK;
                if (mLevel - mSustainLevel < kEnvDoneLevel) {
                    mLevel = mSustainLevel;
                    mPhase = kPhaseSustain;
                }
                break;
            case kPhaseRelease:
                mLevel *= mReleaseMul;
                if (mLevel < kEnvDoneLevel) {
                    mLevel = 0.0;
                    mPhase = kPhaseDone;
                }
                break;
            case kPhaseFade:
                mLevel -= mFadeStep;
                if (mLevel <= 0.0) {
                    mLevel = 0.0;
                    mPhase = kPhaseDone;
                }
                break;
            case kPhaseSlew:
                mLevel += mSlewStep;
                if ((mSlewStep >= 0.0 && mLevel >= mSustainLevel) ||
                    (mSlewStep < 0.0 && mLevel <= mSustainLevel)) {
                    mLevel = mSustainLevel;
                    mPhase = kPhaseSustain;
                }
                break;
            case kPhaseSustain:
            case kPhaseDone:
                break;
        }
        return level;
    }

private:
    // Per-sample multiplier of a discharge that spends
    // kEnvDecayReleaseTimeConstants time constants over `samples`.
    static double DischargeMul(double samples) {
        return std::exp(-kEnvDecayReleaseTimeConstants / samples);
    }

    void beginDecay(double decaySamples) {
        if (decaySamples < 1.0 || mSustainLevel >= 1.0) {
            mLevel = mSustainLevel;
            mPhase = kPhaseSustain;
            return;
        }
        mDecayK = 1.0 - DischargeMul(decaySamples);
        mPhase = kPhaseDecay;
    }

    void beginSlew(double slewSamples) {
        if (slewSamples < 1.0) {
            mLevel = mSustainLevel;
            mPhase = kPhaseSustain;
            return;
        }
        mSlewStep = (mSustainLevel - mLevel) / slewSamples;
        mPhase = kPhaseSlew;
    }

    enum Phase { kPhaseAttack, kPhaseDecay, kPhaseSustain, kPhaseSlew, kPhaseRelease, kPhaseFade, kPhaseDone };

    Phase mPhase = kPhaseDone;
    double mLevel = 0.0;
    double mAttackK = 0.0;
    double mDecayK = 0.0;
    double mDecaySamples = 0.0;
    double mSustainLevel = 1.0;
    double mReleaseMul = 0.0;
    double mReleaseSamples = 0.0;
    double mFadeStep = 0.0;
    double mSlewStep = 0.0;
};

} // namespace sampler
} // namespace oxo
