#pragma once

// Per-voice filter section:
//   HPF (24 dB/oct, 2 cascaded biquads, 4th-order Butterworth) -> GAIN/drive
//   (0..+24 dB, hard clip at +-1)
//   -> LPF (24 dB/oct, 2 cascaded biquads = an SH-101 style 4-pole ladder
//   with global feedback, see RESONANCE below).
//
// Knobs are the slot's raw 0..100 values. HPF knob 0 is TRUE bypass and GAIN
// knob 0 is unity WITHOUT the clip; the LPF ALWAYS RUNS (Oxo Simple: knob
// 100 = the ladder wide open at kLpfMaxHz, so RES, ENV and KEY keep working
// at the top of the knob and a modulation crossing 100 does not switch the
// filter in and out). Cutoffs map exponentially.
//
// The engine pushes VoiceFilterParams every render block so knob sweeps act
// on already-ringing voices; SetParams only recomputes coefficients when a
// value actually changed. The LPF base knob is SMOOTHED (~3 ms one-pole in
// knob units, same treatment as the voice output gains) because mapped-CC
// jumps stepped the coefficients mid-waveform and clicked; vel->LPF, ENV and
// LFO offsets ride on top unsmoothed (they have their own dynamics). The
// GAIN amp is smoothed the same way. HPF cutoff jumps are still
// hardware-style steps (revisit if sweeps click).
//
// HPF BYPASS BOUNDARIES ARE CROSSFADED (SectionFade). Keeping "knob at rest =
// true bypass" means a section is switched in and out of the signal path,
// and that is a discontinuity however transparent its settings are: on the
// way in the biquads have dead state (a 6th-order zero-state onset dips to
// ~9% of the signal and rings at the cutoff for ~20 samples - the click was
// up to 75% of peak on LPF 100 -> 99, loudest when the toggle lands near a
// waveform peak), on the way out the whole filtered-vs-dry difference
// vanishes in one sample. So each section fades dry<->filtered across its
// boundary; at rest it is still not processed at all, so an unused filter
// costs nothing.
//
// LPF = SH-101 VCF (Roland IR3109) EMULATION, `LadderFilter`. The chip is
// four cascaded OTA integrators: stage i charges its capacitor with
// gm * tanh(V[i-1] - V[i]) (the OTA's differential input saturates), so each
// stage is a one-pole at gm / (2 pi C) whose *difference* signal soft-clips,
// and the RESONANCE slider feeds the 4th stage back into the input
// (V0 = in - k * V4). Consequences the model keeps: 24 dB/oct; at k = 0 four
// coincident poles (-12 dB at the cutoff, not a Butterworth knee); DC gain
// 1 / (1 + k) = the SH-101's bass loss as resonance rises (half of it made
// up after the ladder, see kLadderBassCompAmount); self-oscillation
// once k passes 4, amplitude bounded by the tanh (the squelch); harmonics
// from the stage saturation when driven hard.
//
// Discretization (Huovilainen 2004 as in Csound's moogladder, OTA form):
// 2x oversampled forward integration, a cubic cutoff-tuning correction
// (fcr) and a quadratic resonance correction (acr) so the threshold stays
// at k = 4 across the range, and the feedback taken from the half-sample
// average of the output (delay compensation). Cost per channel-sample:
// 8 rational-tanh evaluations, always (no LPF bypass; HPF/GAIN at rest still
// cost nothing).
// The HPF keeps the older "raise the top stage's Q" scheme; its reso has no
// UI.

#include <algorithm>
#include <cmath>

#include "InlineHint.hpp"
#include "SamplerTypes.hpp"

namespace oxo {
namespace sampler {

// Knob -> cutoff mapping ends (exponential between them).
inline constexpr double kHpfMinHz = 20.0;
inline constexpr double kHpfMaxHz = 8000.0;
inline constexpr double kLpfMinHz = 20.0;    // SH-101: knob 0 = closed; ~10 knob units/octave
inline constexpr double kLpfMaxHz = 20000.0; // SH-101: above the audio band

inline constexpr double kFilterGainMaxDb = 24.0;

inline constexpr double kResonanceMaxQ = 10.0;

// Ladder feedback at RES 100, linear in the knob. 4.0 is the
// self-oscillation threshold, so the top ~11% of the knob whistles like the
// SH-101's slider does (its last quarter or so).
inline constexpr double kLadderFeedbackMax = 4.5;
// tanh scale of the OTA input: 1.0 = a full-scale (+-1) difference sits at
// tanh(1). Raise for more stage saturation, lower for a cleaner filter.
inline constexpr float kLadderSaturation = 1.0f;
inline constexpr int kLadderOversample = 2;

// 4th-order Butterworth Q spread (poles paired by angle pi/8, 3pi/8).
inline constexpr double kHpfStageQ0 = 0.5411961001461970;
inline constexpr double kHpfStageQ1 = 1.3065629648763766;

// LPF modulation (LFO target = LPF, velocity->LPF and ENV offsets) updates
// coefficients every N samples rather than every sample to keep CPU bounded.
inline constexpr int kLpfModUpdateIntervalSamples = 16;

// LPF base-knob smoothing time constant (see the header comment). Knob-domain
// smoothing = log-Hz sweeps, advanced once per update interval. Ear-tuned
// alongside kGainSmoothSeconds (SamplerEngine.hpp).
inline constexpr double kLpfKnobSmoothSeconds = 0.003;

// GAIN/drive amp smoothing, per sample. Same reason and feel as the voice
// output gains (kGainSmoothSeconds, SamplerEngine.hpp): a knob or mapped-CC
// jump would otherwise step the amp mid-waveform.
inline constexpr double kDriveGainSmoothSeconds = 0.003;

// Bypass-boundary crossfade length (see the header comment). Long enough to
// bury a 6th-order onset transient (~20 samples), short enough that flipping
// a filter in still feels immediate.
inline constexpr double kSectionFadeSeconds = 0.004;

// Cutoffs are clamped below Nyquist for stability at low host rates.
inline constexpr double kMaxCutoffRateFraction = 0.45;

inline double HpfKnobToHz(int knob) {
    const double normalized = (double)ClampInt(knob, 0, 100) / 100.0;
    return kHpfMinHz * std::pow(kHpfMaxHz / kHpfMinHz, normalized);
}

inline double LpfKnobToHz(double knob) {
    if (knob < 0.0) knob = 0.0;
    if (knob > 100.0) knob = 100.0;
    return kLpfMinHz * std::pow(kLpfMaxHz / kLpfMinHz, knob / 100.0);
}
inline double LpfKnobToHz(int knob) { return LpfKnobToHz((double)knob); }

// The LPF knob is exponential over log2(kLpfMaxHz / kLpfMinHz) octaves, so
// this many knob units move the cutoff by one octave.
inline const double kLpfKnobUnitsPerOctave = 100.0 / std::log2(kLpfMaxHz / kLpfMinHz);

// KEY > LPF at knob 100 moves the cutoff this many octaves per octave played
// above the pivot (knob 50 = 1:1 tracking, which on a pitched sample only keeps
// the timbre constant across the keyboard; above that high notes open up).
inline constexpr double kLpfKeyTrackMaxRatio = 2.0;
// KEY > LPF pivots on a FIXED note, not the sample's rootKey: at this key the
// cutoff is exactly the LPF knob, below it tracks down, above it opens. A
// 2048-frame wavetable has its root around MIDI 17, so tracking against the
// root put every playable note 2-3 octaves up. 58 = the middle of the keys
// people actually play (bass-heavy), not the theoretical 60.
inline constexpr int kLpfKeyTrackPivotNote = 58;

inline double FilterGainKnobToAmp(int knob) {
    const double normalized = (double)ClampInt(knob, 0, 100) / 100.0;
    return std::pow(10.0, normalized * kFilterGainMaxDb / 20.0);
}

inline double ResonanceKnobToQ(int knob, double baseQ) {
    const double normalized = (double)ClampInt(knob, 0, 100) / 100.0;
    return baseQ * std::pow(kResonanceMaxQ / baseQ, normalized);
}

inline double LadderFeedbackForKnob(int resoKnob) {
    return kLadderFeedbackMax * (double)ClampInt(resoKnob, 0, 100) / 100.0;
}

// tanh on the cheap: Pade [3/2], exact at 0, continuous at the +-3 clamp
// (3 * 36 / 108 = 1). Odd, monotonic, |t(x)| <= |x|.
OXO_ALWAYS_INLINE float LadderTanh(float x) {
    if (x > 3.0f) x = 3.0f;
    else if (x < -3.0f) x = -3.0f;
    const float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

// RESONANCE BASS COMPENSATION. The ladder's passband gain is 1/(1+k), so
// RES drains the bass. Part of that loss is made up AFTER the ladder,
// output * (1 + c*k) with c up to 0.25 (post gain keeps the stage
// saturation drive stock; the price is a louder self-oscillation,
// accepted). 0.5 was the first ear-tuned value; anything past 0.25 proved
// unusable, so the knob's 0..100 now spans the usable half.
inline constexpr float kLadderBassCompAmount = 0.25f;
// The make-up stops growing once RES passes this knob position: above it k
// only feeds the resonance peak / self-oscillation, which needs no help.
// At c = 0.25 the ceiling is 1 + 0.25 * 2.25 = +3.9 dB.
inline constexpr int kLadderBassCompResoCapKnob = 50;
// TEMPORARY ear-tuning door: SlotConfig::filterBassComp (0..100) scales the
// amount, 100 = kLadderBassCompAmount, 0 = the pure ladder (1/(1+k) bass
// loss). Once the sweet spot is found, fold it into kLadderBassCompAmount
// (new = kLadderBassCompAmount * knob / 100) and drop the knob.
inline constexpr int kLadderBassCompDefaultKnob = 10;

inline float LadderBassCompAmountForKnob(int knob) {
    return kLadderBassCompAmount * (float)ClampInt(knob, 0, 100) / 100.0f;
}

// Two ladder qualities, picked per voice from the RES knob against a
// threshold the preset's HQ switch (SlotConfig::filterHighQuality) moves:
//   RES <= threshold: no oversampling, tanh on the input stage only
//        (stages 2-4 linear; the one nonlinearity still pins the
//        self-oscillation), ~1/4 of the HQ cost. The Huovilainen
//        corrections (fitted for 2x) are approximate and the tanh
//        harmonics alias above ~fs/4 - inaudible without resonance.
//   RES >  threshold: 2x oversampled, tanh on all four stages (the
//        reference model). The resonant regime is where the base-rate
//        aliasing turns harsh, and HQ makes it creamy.
// HQ OFF: threshold = kLadderAutoHighQualityResoKnob. HQ ON: threshold =
// kLadderAlwaysHighQualityResoKnob (-1), i.e. every RES value is HQ.
// The states are shared, so a live RES move across the threshold (or an
// HQ flip) is a soft timbre change, not a click.
inline constexpr int kLadderAutoHighQualityResoKnob = 50;
inline constexpr int kLadderAlwaysHighQualityResoKnob = -1;

inline int LadderHighQualityResoThreshold(bool highQuality) {
    return highQuality ? kLadderAlwaysHighQualityResoKnob : kLadderAutoHighQualityResoKnob;
}

// The IR3109 ladder, one channel. See the header comment.
class LadderFilter {
public:
    void SetCoefficients(double cutoffHz, double feedback, double sampleRate) {
        const double rate = sampleRate > 0.0 ? sampleRate : 44100.0;
        double cutoff = cutoffHz;
        const double maxCutoff = rate * kMaxCutoffRateFraction;
        if (cutoff > maxCutoff) cutoff = maxCutoff;
        if (cutoff < 1.0) cutoff = 1.0;
        const double fc = cutoff / rate;
        const double fc2 = fc * fc;
        // Huovilainen's corrections for the forward integrator: cutoff
        // tuning (fcr) and resonance threshold (acr) vs normalized fc.
        const double fcr = 1.8730 * fc2 * fc + 0.4955 * fc2 - 0.6490 * fc + 0.9988;
        const double acr = -3.9364 * fc2 + 1.8409 * fc + 0.9968;
        if (mHighQuality) {
            mG = (float)(1.0 - std::exp(-2.0 * 3.141592653589793 *
                                        (fc / (double)kLadderOversample) * fcr));
        } else {
            // Integrator gain at the base rate (low RES).
            mG1x = (float)(1.0 - std::exp(-2.0 * 3.141592653589793 * fc * fcr));
        }
        mK = (float)(feedback * acr);
        // Frozen above kLadderBassCompResoCapKnob (on the corrected k, so
        // the ceiling follows the same acr as the feedback itself).
        const float cappedK = std::min(mK, (float)(LadderFeedbackForKnob(kLadderBassCompResoCapKnob) * acr));
        mBassComp = 1.0f + mBassCompAmount * cappedK;
    }

    // Bass compensation knob 0..100, see kLadderBassCompDefaultKnob. Call
    // before SetCoefficients (the make-up is baked there).
    void SetBassCompKnob(int knob) {
        mBassCompAmount = LadderBassCompAmountForKnob(knob);
    }

    // RES knob (0..100) against the HQ switch's threshold picks the quality,
    // see LadderHighQualityResoThreshold.
    void SetResonanceKnob(int resoKnob, bool highQuality) {
        mHighQuality = resoKnob > LadderHighQualityResoThreshold(highQuality);
    }

    // SLOPE = which stage the output is tapped from (pole mixing, the
    // cheap way): the feedback loop always closes around all four stages,
    // so RES, the self-oscillation threshold and the bass loss are
    // identical at every slope; only the roll-off above the cutoff changes
    // (6 dB/oct per stage) and the dip at the cutoff with it (-6/-9/-12 dB
    // at k = 0). 24 dB is bit-identical to the fixed ladder. BP taps
    // 2 * (V4 - V2) (+6 dB/oct below, -12 dB/oct above) into sin(1.4 * x).
    void SetSlopeDb(int slopeDb) {
        if (slopeDb == kLpfSlopeBp) {
            mTap = kTapBp;
        } else {
            mTap = slopeDb == kLpfSlope12 ? 1 : (slopeDb == kLpfSlope18 ? 2 : 3);
        }
    }

    void Reset() {
        for (int i = 0; i < 4; ++i) mStage[i] = 0.0f;
        mPrevOut = 0.0f;
        mHalfOut = 0.0f;
    }

    OXO_ALWAYS_INLINE float Process(float in) {
        if (mHighQuality) {
            float s0 = mStage[0], s1 = mStage[1], s2 = mStage[2], s3 = mStage[3];
            float prev = mPrevOut, half = mHalfOut;
            const float g = mG, k = mK;
            if (mTap != kTapBp) {
                for (int os = 0; os < kLadderOversample; ++os) {
                    const float input = in - k * half;
                    s0 += g * Saturate(input - s0);
                    s1 += g * Saturate(s0 - s1);
                    s2 += g * Saturate(s1 - s2);
                    s3 += g * Saturate(s2 - s3);
                    half = 0.5f * (s3 + prev);
                    prev = s3;
                }
                mStage[0] = s0; mStage[1] = s1; mStage[2] = s2; mStage[3] = s3;
                mPrevOut = prev; mHalfOut = half;
                // 12 / 18 dB: the earlier stage straight (its half-sample average
                // would only matter for the feedback phase, which stays on stage 4).
                return (mTap == 3 ? half : mStage[mTap]) * mBassComp;
            }
            float bpAcc = 0.0f;
            for (int os = 0; os < kLadderOversample; ++os) {
                const float input = in - k * half;
                s0 += g * Saturate(input - s0);
                s1 += g * Saturate(s0 - s1);
                s2 += g * Saturate(s1 - s2);
                s3 += g * Saturate(s2 - s3);
                half = 0.5f * (s3 + prev);
                prev = s3;
                bpAcc += std::sin(kBpShaperDrive * 2.0f * (s3 - s1));
            }
            mStage[0] = s0; mStage[1] = s1; mStage[2] = s2; mStage[3] = s3;
            mPrevOut = prev; mHalfOut = half;
            return bpAcc * (1.0f / (float)kLadderOversample);
        } else {
            const float g = mG1x;
            float s0 = mStage[0], s1 = mStage[1], s2 = mStage[2], s3 = mStage[3];
            const float input = in - mK * mHalfOut;
            s0 += g * Saturate(input - s0);
            s1 += g * (s0 - s1);
            s2 += g * (s1 - s2);
            s3 += g * (s2 - s3);
            mHalfOut = 0.5f * (s3 + mPrevOut);
            mPrevOut = s3;
            mStage[0] = s0; mStage[1] = s1; mStage[2] = s2; mStage[3] = s3;
            if (mTap == kTapBp) {
                return std::sin(kBpShaperDrive * 2.0f * (s3 - s1));
            }
            // At the base rate the half-sample average is a zero at Nyquist
            // (-3 dB at ~11 kHz, -6 dB at 15 kHz): keep it for the feedback
            // phase, but take the output from the tapped stage directly.
            return mStage[mTap] * mBassComp;
        }
    }

    bool HighQuality() const { return mHighQuality; }
    bool IsBandpass() const { return mTap == kTapBp; }

    void CopyCoefficientsFrom(const LadderFilter &other) {
        mG = other.mG;
        mG1x = other.mG1x;
        mK = other.mK;
        mBassCompAmount = other.mBassCompAmount;
        mBassComp = other.mBassComp;
        mHighQuality = other.mHighQuality;
        mTap = other.mTap;
    }

    OXO_ALWAYS_INLINE float Process1xNonBp(float in) {
        const float g = mG1x;
        float s0 = mStage[0], s1 = mStage[1], s2 = mStage[2], s3 = mStage[3];
        const float input = in - mK * mHalfOut;
        s0 += g * Saturate(input - s0);
        s1 += g * (s0 - s1);
        s2 += g * (s1 - s2);
        s3 += g * (s2 - s3);
        mHalfOut = 0.5f * (s3 + mPrevOut);
        mPrevOut = s3;
        mStage[0] = s0; mStage[1] = s1; mStage[2] = s2; mStage[3] = s3;
        return mStage[mTap] * mBassComp;
    }

    OXO_ALWAYS_INLINE float ProcessHQNonBp(float in) {
        float s0 = mStage[0], s1 = mStage[1], s2 = mStage[2], s3 = mStage[3];
        float prev = mPrevOut, half = mHalfOut;
        const float g = mG, k = mK;
        for (int os = 0; os < kLadderOversample; ++os) {
            const float input = in - k * half;
            s0 += g * Saturate(input - s0);
            s1 += g * Saturate(s0 - s1);
            s2 += g * Saturate(s1 - s2);
            s3 += g * Saturate(s2 - s3);
            half = 0.5f * (s3 + prev);
            prev = s3;
        }
        mStage[0] = s0; mStage[1] = s1; mStage[2] = s2; mStage[3] = s3;
        mPrevOut = prev; mHalfOut = half;
        return (mTap == 3 ? half : mStage[mTap]) * mBassComp;
    }

    static OXO_ALWAYS_INLINE void ProcessPair1xNonBp(LadderFilter &l, LadderFilter &r,
                                                     float &inL, float &inR) {
        const float g = l.mG1x, k = l.mK, comp = l.mBassComp;
        float l0 = l.mStage[0], l1 = l.mStage[1], l2 = l.mStage[2], l3 = l.mStage[3];
        float r0 = r.mStage[0], r1 = r.mStage[1], r2 = r.mStage[2], r3 = r.mStage[3];
        const float inputL = inL - k * l.mHalfOut;
        const float inputR = inR - k * r.mHalfOut;
        l0 += g * Saturate(inputL - l0);
        r0 += g * Saturate(inputR - r0);
        l1 += g * (l0 - l1);
        r1 += g * (r0 - r1);
        l2 += g * (l1 - l2);
        r2 += g * (r1 - r2);
        l3 += g * (l2 - l3);
        r3 += g * (r2 - r3);
        l.mHalfOut = 0.5f * (l3 + l.mPrevOut);
        r.mHalfOut = 0.5f * (r3 + r.mPrevOut);
        l.mPrevOut = l3;
        r.mPrevOut = r3;
        l.mStage[0] = l0; l.mStage[1] = l1; l.mStage[2] = l2; l.mStage[3] = l3;
        r.mStage[0] = r0; r.mStage[1] = r1; r.mStage[2] = r2; r.mStage[3] = r3;
        inL = l.mStage[l.mTap] * comp;
        inR = r.mStage[r.mTap] * comp;
    }

    static OXO_ALWAYS_INLINE void ProcessPairHQNonBp(LadderFilter &l, LadderFilter &r,
                                                     float &inL, float &inR) {
        float l0 = l.mStage[0], l1 = l.mStage[1], l2 = l.mStage[2], l3 = l.mStage[3];
        float lp = l.mPrevOut, lh = l.mHalfOut;
        float r0 = r.mStage[0], r1 = r.mStage[1], r2 = r.mStage[2], r3 = r.mStage[3];
        float rp = r.mPrevOut, rh = r.mHalfOut;
        const float g = l.mG, k = l.mK, comp = l.mBassComp;
        for (int os = 0; os < kLadderOversample; ++os) {
            const float inputL = inL - k * lh;
            const float inputR = inR - k * rh;
            l0 += g * Saturate(inputL - l0);
            r0 += g * Saturate(inputR - r0);
            l1 += g * Saturate(l0 - l1);
            r1 += g * Saturate(r0 - r1);
            l2 += g * Saturate(l1 - l2);
            r2 += g * Saturate(r1 - r2);
            l3 += g * Saturate(l2 - l3);
            r3 += g * Saturate(r2 - r3);
            lh = 0.5f * (l3 + lp);
            rh = 0.5f * (r3 + rp);
            lp = l3;
            rp = r3;
        }
        l.mStage[0] = l0; l.mStage[1] = l1; l.mStage[2] = l2; l.mStage[3] = l3;
        l.mPrevOut = lp; l.mHalfOut = lh;
        r.mStage[0] = r0; r.mStage[1] = r1; r.mStage[2] = r2; r.mStage[3] = r3;
        r.mPrevOut = rp; r.mHalfOut = rh;
        inL = (l.mTap == 3 ? lh : l.mStage[l.mTap]) * comp;
        inR = (r.mTap == 3 ? rh : r.mStage[r.mTap]) * comp;
    }

    float Feedback() const { return mK; }

private:
    static constexpr int kTapBp = -1;
    static constexpr float kBpShaperDrive = 1.4f;

    static OXO_ALWAYS_INLINE float Saturate(float difference) {
        return LadderTanh(difference * kLadderSaturation) / kLadderSaturation;
    }

    float mG = 0.0f;      // integrator gain per oversampled step (HQ)
    float mG1x = 0.0f;    // integrator gain per base-rate step (low RES)
    float mK = 0.0f;      // corrected feedback
    float mBassCompAmount = kLadderBassCompAmount; // c in 1 + c*k (SetBassCompKnob)
    float mBassComp = 1.0f; // 1 + mBassCompAmount * k, output make-up
    bool mHighQuality = false; // RES above the threshold: 2x, four tanh
    int mTap = 3;         // output stage index: -1 = BP, 1 = 12 dB, 2 = 18 dB, 3 = 24 dB
    float mStage[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float mPrevOut = 0.0f;
    float mHalfOut = 0.0f;
};

// Everything a voice's filter chain depends on; the engine builds one per
// slot per render block (FilterParamsForSlot) and pushes it to each voice.
struct VoiceFilterParams {
    int hpf = 0;      // 0 = bypass
    int gain = 0;     // 0 = unity, no clip
    int lpf = kFilterFineMax; // x10 knob units (FilterFineToKnob), 1000 = wide open
    int envToLpf = 0; // amp envelope -> LPF amount, knob units
    int velToEnv = 0; // velocity -> ENV amount (adds to envToLpf per voice)
    int keyToLpf = 0; // keyboard tracking amount, 0..100
    int lfoDepth = 0;
    int lfoTarget = kLfoTargetPitch;
    int hpfReso = 0;  // 0 = Butterworth
    int lpfReso = 0;  // 0 = no feedback
    int lpfSlopeDb = kLpfSlope24; // 24 / 18 / 12, ladder output tap
    int bassComp = kLadderBassCompDefaultKnob; // TEMP: ladder bass make-up 0..100
    bool highQuality = false; // ladder HQ at every RES (else RES > 50 only)
    double sampleRate = 44100.0;
    // Whole section out of the path: the slot's FILTER toggle, or the
    // diagnostics EngineConfig::bypassVoiceFilters. Crossfaded in Process.
    bool bypass = false;

    bool operator==(const VoiceFilterParams &other) const {
        return bypass == other.bypass &&
               hpf == other.hpf && gain == other.gain && lpf == other.lpf &&
               envToLpf == other.envToLpf && velToEnv == other.velToEnv &&
               keyToLpf == other.keyToLpf &&
               lfoDepth == other.lfoDepth &&
               lfoTarget == other.lfoTarget &&
               hpfReso == other.hpfReso && lpfReso == other.lpfReso &&
               lpfSlopeDb == other.lpfSlopeDb &&
               bassComp == other.bassComp &&
               highQuality == other.highQuality &&
               sampleRate == other.sampleRate;
    }
    bool operator!=(const VoiceFilterParams &other) const { return !(*this == other); }
};

inline VoiceFilterParams FilterParamsForSlot(const SlotConfig &slot, double hostSampleRate) {
    VoiceFilterParams params;
    params.hpf = slot.filterHpf;
    params.gain = slot.filterGain;
    params.lpf = slot.filterLpf;
    params.envToLpf = slot.filterEnv;
    params.velToEnv = slot.filterVelToEnv;
    params.keyToLpf = slot.filterKeyToLpf;
    params.bypass = slot.filterBypass;
    params.lfoDepth = slot.lfoDepth;
    params.lfoTarget = slot.lfoTarget;
    params.hpfReso = slot.filterHpfReso;
    params.lpfReso = slot.filterLpfReso;
    params.lpfSlopeDb = slot.filterLpfSlopeDb;
    params.bassComp = slot.filterBassComp;
    params.highQuality = slot.filterHighQuality;
    params.sampleRate = hostSampleRate;
    return params;
}

// One RBJ-cookbook biquad section, transposed direct form II, double state.
class BiquadSection {
public:
    void SetLowpass(double cutoffHz, double q, double sampleRate) {
        double b0, b1, b2;
        const double w0 = Omega(cutoffHz, sampleRate);
        const double cosw0 = std::cos(w0);
        b0 = (1.0 - cosw0) * 0.5;
        b1 = 1.0 - cosw0;
        b2 = (1.0 - cosw0) * 0.5;
        Normalize(b0, b1, b2, w0, q);
    }

    void SetHighpass(double cutoffHz, double q, double sampleRate) {
        double b0, b1, b2;
        const double w0 = Omega(cutoffHz, sampleRate);
        const double cosw0 = std::cos(w0);
        b0 = (1.0 + cosw0) * 0.5;
        b1 = -(1.0 + cosw0);
        b2 = (1.0 + cosw0) * 0.5;
        Normalize(b0, b1, b2, w0, q);
    }

    // Vicanek, "Matched Second Order Digital Filters" (2016), generalised to
    // any 2nd-order analog prototype H(s) = (n2 s^2 + n1 s + n0) / (s^2 + d1 s
    // + d0) with s in units of w0 = 2 pi freqHz / rate: the poles come from
    // impulse invariance, the zeros are chosen so |H| equals the ANALOG
    // magnitude at DC, at freqHz and at Nyquist. Unlike the bilinear (RBJ)
    // designs this does not cramp toward Nyquist: a peak at 8 kHz keeps its
    // octave symmetry, a high shelf its plateau. The EQ's bands use it.
    void SetMatched(double n2, double n1, double n0, double d1, double d0,
                    double freqHz, double sampleRate) {
        const double w0 = Omega(freqHz, sampleRate);
        const double sqrtD0 = std::sqrt(d0);
        const double wp = w0 * sqrtD0;              // pole natural frequency
        const double zeta = d1 / (2.0 * sqrtD0);    // pole damping
        const double e = std::exp(-zeta * wp);
        mA2 = e * e;
        mA1 = zeta < 1.0 ? -2.0 * e * std::cos(wp * std::sqrt(1.0 - zeta * zeta))
                         : -2.0 * e * std::cosh(wp * std::sqrt(zeta * zeta - 1.0));
        const double A0 = (1.0 + mA1 + mA2) * (1.0 + mA1 + mA2);
        const double A1 = (1.0 - mA1 + mA2) * (1.0 - mA1 + mA2);
        const double A2 = -4.0 * mA2;
        auto analogMag2 = [&](double W) {
            const double num = (n0 - n2 * W * W) * (n0 - n2 * W * W) + (n1 * W) * (n1 * W);
            const double den = (d0 - W * W) * (d0 - W * W) + (d1 * W) * (d1 * W);
            return num / den;
        };
        const double phi1 = std::sin(w0 * 0.5) * std::sin(w0 * 0.5);
        const double phi0 = 1.0 - phi1;
        const double phi2 = 4.0 * phi0 * phi1;
        const double B0 = A0 * analogMag2(0.0);
        const double B1 = A1 * analogMag2(3.141592653589793 / w0);
        const double B2 = (analogMag2(1.0) * (A0 * phi0 + A1 * phi1 + A2 * phi2) - B0 * phi0 - B1 * phi1) / phi2;
        const double sqrtB0 = std::sqrt(B0), sqrtB1 = std::sqrt(B1);
        const double W = 0.5 * (sqrtB0 + sqrtB1);
        mB0 = 0.5 * (W + std::sqrt(std::max(W * W + B2, 0.0)));
        mB1 = 0.5 * (sqrtB0 - sqrtB1);
        mB2 = W - mB0;
    }

    void Reset() {
        mZ1 = 0.0;
        mZ2 = 0.0;
    }

    // Loads the state this section would hold if it had been fed a constant
    // `x` forever, i.e. the steady state that outputs x again (LOWPASS ONLY -
    // a highpass settles to 0 out, so priming one this way would zero the
    // signal). Used when the LPF enters the chain: for anything slow next to
    // the cutoff the filter then continues the waveform instead of restarting
    // from silence. Derived from this form's recurrence with y == x.
    void PrimeLowpassDc(double x) {
        mZ1 = (mB1 + mB2 - mA1 - mA2) * x;
        mZ2 = (mB2 - mA2) * x;
    }

    OXO_ALWAYS_INLINE float Process(float in) {
        const double x = (double)in;
        const double y = mB0 * x + mZ1;
        mZ1 = mB1 * x - mA1 * y + mZ2;
        mZ2 = mB2 * x - mA2 * y;
        return (float)y;
    }

private:
    static double Omega(double cutoffHz, double sampleRate) {
        const double rate = sampleRate > 0.0 ? sampleRate : 44100.0;
        double cutoff = cutoffHz;
        const double maxCutoff = rate * kMaxCutoffRateFraction;
        if (cutoff > maxCutoff) cutoff = maxCutoff;
        if (cutoff < 1.0) cutoff = 1.0;
        return 2.0 * 3.141592653589793 * cutoff / rate;
    }

    void Normalize(double b0, double b1, double b2, double w0, double q) {
        const double safeQ = q > 0.01 ? q : 0.01;
        const double alpha = std::sin(w0) / (2.0 * safeQ);
        const double a0 = 1.0 + alpha;
        mB0 = b0 / a0;
        mB1 = b1 / a0;
        mB2 = b2 / a0;
        mA1 = (-2.0 * std::cos(w0)) / a0;
        mA2 = (1.0 - alpha) / a0;
    }

    double mB0 = 0.0, mB1 = 0.0, mB2 = 0.0;
    double mA1 = 0.0, mA2 = 0.0;
    double mZ1 = 0.0, mZ2 = 0.0;
};

// Dry/filtered crossfade for one section's bypass boundary. mix 0 = dry AND
// the section is not run at all (a knob at rest costs nothing), 1 = fully
// filtered. Fresh voices snap: a note start is owned by the amp attack, so it
// begins at its configured settings with no fade.
class SectionFade {
public:
    void SetSampleRate(double sampleRate) {
        const double rate = sampleRate > 0.0 ? sampleRate : 44100.0;
        const double frames = kSectionFadeSeconds * rate;
        mStep = frames > 1.0 ? (float)(1.0 / frames) : 1.0f;
    }

    void Snap(bool wanted) { mMix = wanted ? 1.0f : 0.0f; }

    // Run the section while it is wanted or still fading out.
    bool Processing(bool wanted) const { return wanted || mMix > 0.0f; }

    // True on the sample a fade-in begins: the section's state is dead and
    // wants priming (or clearing) before it contributes.
    bool Entering() const { return mMix <= 0.0f; }

    OXO_ALWAYS_INLINE float Advance(bool wanted) {
        mMix += wanted ? mStep : -mStep;
        if (mMix > 1.0f) mMix = 1.0f;
        else if (mMix < 0.0f) mMix = 0.0f;
        return mMix;
    }

    float Mix() const { return mMix; }

private:
    float mMix = 0.0f;
    float mStep = 1.0f;
};

class VoiceFilterChain {
public:
    // Clears the filter state (note start); coefficients are kept and will
    // be refreshed by the engine's per-block SetParams anyway. The ladder
    // starts from silence like the analog one at power-on: an abrupt sample
    // start is a step INTO the filter (and rings it), not a primed DC.
    void Reset() {
        for (int i = 0; i < 2; ++i) mHpf[i].Reset();
        mLpf.Reset();
        mLpfModUpdateCounter = 0;
        mLpfModOffsetKnob = 0.0;
        mLpfEnvOffsetKnob = 0.0;
        mLpfKeyOffsetKnob = 0.0;
        // A fresh note starts AT its cutoff and gain, fully in or out of the
        // chain (the amp attack owns onsets); the knob smoothing and the
        // boundary fades only shape later knob CHANGES.
        mSnapToParams = true;
        if (mHaveParams) SnapSections();
    }

    void SetParams(const VoiceFilterParams &params) {
        if (mHaveParams && params == mParams) {
            if (mSnapToParams) SnapSections();
            return;
        }
        mParams = params;
        mHaveParams = true;

        mHpfActive = params.hpf > 0;
        if (mHpfActive) {
            const double cutoff = HpfKnobToHz(params.hpf);
            mHpf[0].SetHighpass(cutoff, kHpfStageQ0, params.sampleRate);
            mHpf[1].SetHighpass(cutoff,
                               ResonanceKnobToQ(params.hpfReso, kHpfStageQ1),
                               params.sampleRate);
        }
        // Knob 0 deliberately leaves the coefficients alone: the section keeps
        // filtering at its last cutoff while it fades out of the chain.

        mDriveActive = params.gain > 0;
        mDriveTargetGain = (float)FilterGainKnobToAmp(params.gain);
        mDriveGainSmoothK = params.sampleRate > 0.0
            ? (float)(1.0 - std::exp(-1.0 /
                                     (kDriveGainSmoothSeconds * params.sampleRate)))
            : 1.0f;

        mLpfBaseKnob = FilterFineToKnob(params.lpf);
        mLpfKnobSmoothK = params.sampleRate > 0.0
            ? 1.0 - std::exp(-(double)kLpfModUpdateIntervalSamples /
                             (kLpfKnobSmoothSeconds * params.sampleRate))
            : 1.0;
        mLpfModTarget = params.lfoTarget == kLfoTargetLpf;
        // VEL > ENV adds to the per-voice ENV amount, so the env path must
        // stay live with the ENV knob at 0 (it was gated on ENV alone, which
        // is why velocity seemed to need ENV already up).
        mLpfEnvActive = params.envToLpf > 0 || params.velToEnv > 0;
        mLpfKeyActive = params.keyToLpf > 0;
        mLpfModUpdateCounter = 0;
        mHpfFade.SetSampleRate(params.sampleRate);
        mBypassFade.SetSampleRate(params.sampleRate);
        if (mSnapToParams) SnapSections();
        mLpfEffectiveKnob = ClampKnob(mLpfSmoothedKnob);
        RebuildLpfSections(mLpfEffectiveKnob);
    }

    // LPF knob offset in "knob units" (-100..+100), usually from the LFO.
    // Ignored unless lfoTarget == LPF.
    void SetLpfModulationOffset(double offsetKnob) {
        if (offsetKnob > 100.0) offsetKnob = 100.0;
        if (offsetKnob < -100.0) offsetKnob = -100.0;
        mLpfModOffsetKnob = offsetKnob;
    }


    // LPF offset from the ENV knob's envelope in knob units (-100..+100:
    // negative = -ENV2 closing it), pushed per sample like the LFO offset;
    // applied whenever the slot's ENV amount is above 0, independent of the
    // LFO target.
    void SetLpfEnvOffset(double offsetKnob) {
        if (offsetKnob > 100.0) offsetKnob = 100.0;
        if (offsetKnob < -100.0) offsetKnob = -100.0;
        mLpfEnvOffsetKnob = offsetKnob;
    }

    // KEY > LPF: cutoff offset from the voice's key relative to the root, in
    // knob units (bipolar, notes below the root close the filter). Fixed
    // for the voice's life; the engine re-pushes it per block so the amount
    // knob acts on ringing voices.
    // Where the cutoff currently sits (base + ENV + KEY + LFO), knob units.
    // Diagnostics / tests.
    double LpfEffectiveKnob() const { return mLpfEffectiveKnob; }

    void SetLpfKeyOffset(double offsetKnob) {
        if (offsetKnob > 100.0) offsetKnob = 100.0;
        if (offsetKnob < -100.0) offsetKnob = -100.0;
        if (offsetKnob != mLpfKeyOffsetKnob) {
            mLpfKeyOffsetKnob = offsetKnob;
            mLpfModUpdateCounter = 0;
        }
    }

    // Process returns its input untouched (and changes no state) until the
    // next SetParams: unconfigured, or FILTER OFF with the fade landed.
    bool Transparent() const { return !mHaveParams || (mParams.bypass && mBypassFade.Mix() >= 1.0f); }

    bool DirectLpfReady() const {
        return mHaveParams && !mParams.bypass && mBypassFade.Mix() <= 0.0f &&
               !mHpfFade.Processing(mHpfActive) && !mDriveActive && mGain == 1.0f &&
               !mLpf.IsBandpass();
    }

    bool LpfHighQuality() const { return mLpf.HighQuality(); }

    OXO_ALWAYS_INLINE bool LpfNeedsModUpdateNow() const {
        const bool keyActive = mLpfKeyActive || mLpfKeyOffsetKnob != 0.0;
        const bool lpfNeedsDynamicRebuild =
            mLpfModTarget || mLpfEnvActive || keyActive ||
            mLpfSmoothedKnob != mLpfBaseKnob;
        return lpfNeedsDynamicRebuild && mLpfModUpdateCounter <= 0;
    }

    OXO_ALWAYS_INLINE bool StepLpfModulation() {
        const bool keyActive = mLpfKeyActive || mLpfKeyOffsetKnob != 0.0;
        const bool lpfNeedsDynamicRebuild =
            mLpfModTarget || mLpfEnvActive || keyActive ||
            mLpfSmoothedKnob != mLpfBaseKnob;
        bool rebuilt = false;
        if (lpfNeedsDynamicRebuild) {
            if (mLpfModUpdateCounter <= 0) {
                if (mLpfSmoothedKnob != mLpfBaseKnob) {
                    mLpfSmoothedKnob +=
                        mLpfKnobSmoothK * (mLpfBaseKnob - mLpfSmoothedKnob);
                    if (std::fabs(mLpfSmoothedKnob - mLpfBaseKnob) < 0.01) {
                        mLpfSmoothedKnob = mLpfBaseKnob;
                    }
                }
                double targetKnob = mLpfSmoothedKnob;
                if (mLpfEnvActive) targetKnob += mLpfEnvOffsetKnob;
                if (keyActive) targetKnob += mLpfKeyOffsetKnob;
                if (mLpfModTarget) targetKnob += mLpfModOffsetKnob;
                mLpfEffectiveKnob = ClampKnob(targetKnob);
                if (std::fabs(mLpfEffectiveKnob - mLpfCurrentKnob) >= kLpfRebuildEpsilonKnob) {
                    RebuildLpfSections(mLpfEffectiveKnob);
                    rebuilt = true;
                }
                mLpfModUpdateCounter = kLpfModUpdateIntervalSamples;
            }
            --mLpfModUpdateCounter;
        }
        return rebuilt;
    }

    OXO_ALWAYS_INLINE void SyncLpfModulationFrom(const VoiceFilterChain &other) {
        mLpfSmoothedKnob = other.mLpfSmoothedKnob;
        mLpfEffectiveKnob = other.mLpfEffectiveKnob;
        mLpfCurrentKnob = other.mLpfCurrentKnob;
        mLpfModUpdateCounter = other.mLpfModUpdateCounter;
        mLpf.CopyCoefficientsFrom(other.mLpf);
    }

    OXO_ALWAYS_INLINE float ProcessDirectLpf(float value) {
        StepLpfModulation();
        return mLpf.HighQuality() ? mLpf.ProcessHQNonBp(value) : mLpf.Process1xNonBp(value);
    }

    static OXO_ALWAYS_INLINE void ProcessDirectLpfStereo(VoiceFilterChain &l, VoiceFilterChain &r,
                                                         float &inL, float &inR) {
        const bool needsSync = l.LpfNeedsModUpdateNow();
        l.StepLpfModulation();
        if (needsSync) {
            r.SyncLpfModulationFrom(l);
        } else {
            r.mLpfModUpdateCounter = l.mLpfModUpdateCounter;
        }
        if (l.mLpf.HighQuality()) {
            LadderFilter::ProcessPairHQNonBp(l.mLpf, r.mLpf, inL, inR);
        } else {
            LadderFilter::ProcessPair1xNonBp(l.mLpf, r.mLpf, inL, inR);
        }
    }

    OXO_ALWAYS_INLINE float Process(float value) {
        // Unconfigured (no SetParams yet): the raw sample path.
        if (!mHaveParams) return value;
        // FILTER OFF: once the crossfade has landed on dry the section costs
        // nothing; toggling mid-note fades between filtered and dry so the
        // switch itself never steps the waveform.
        const bool bypass = mParams.bypass;
        if (bypass && mBypassFade.Mix() >= 1.0f) return value;
        const float dry = value;
        const float wet = ProcessSections(value);
        if (bypass || mBypassFade.Mix() > 0.0f) {
            return wet + (dry - wet) * mBypassFade.Advance(bypass);
        }
        return wet;
    }

private:
    OXO_ALWAYS_INLINE float ProcessSections(float value) {
        if (mHpfFade.Processing(mHpfActive)) {
            if (mHpfFade.Entering()) {
                // Dead state on the way in - a highpass cannot be primed (its
                // steady state is zero out), so it starts from silence and the
                // fade covers the settling.
                mHpf[0].Reset();
                mHpf[1].Reset();
            }
            const float dry = value;
            float wet = mHpf[0].Process(value);
            wet = mHpf[1].Process(wet);
            value = dry + (wet - dry) * mHpfFade.Advance(mHpfActive);
        }
        if (mDriveActive || mGain != 1.0f) {
            if (mGain != mDriveTargetGain) {
                mGain += mDriveGainSmoothK * (mDriveTargetGain - mGain);
                // Land exactly: knob 0 only becomes an exact passthrough (and
                // stops costing CPU) once the amp is 1.0 on the nose.
                if (std::fabs(mDriveTargetGain - mGain) < mDriveTargetGain * 1e-4f) {
                    mGain = mDriveTargetGain;
                }
            }
            value *= mGain;
            if (value > 1.0f) value = 1.0f;
            else if (value < -1.0f) value = -1.0f;
        }
        // The ladder always runs. Coefficients follow the smoothed knob plus
        // the offsets, rebuilt every kLpfModUpdateIntervalSamples while any of
        // them can move.
        // KEY > LPF off still leaves a per-voice VOICE TUNING trim in the
        // key offset: any non-zero offset counts.
        const bool keyActive = mLpfKeyActive || mLpfKeyOffsetKnob != 0.0;
        const bool lpfNeedsDynamicRebuild =
            mLpfModTarget || mLpfEnvActive || keyActive ||
            mLpfSmoothedKnob != mLpfBaseKnob;
        if (lpfNeedsDynamicRebuild) {
            if (mLpfModUpdateCounter <= 0) {
                if (mLpfSmoothedKnob != mLpfBaseKnob) {
                    mLpfSmoothedKnob +=
                        mLpfKnobSmoothK * (mLpfBaseKnob - mLpfSmoothedKnob);
                    // Land exactly once within a hair of the target so the
                    // ramp (and the dynamic rebuilds) actually finish.
                    if (std::fabs(mLpfSmoothedKnob - mLpfBaseKnob) < 0.01) {
                        mLpfSmoothedKnob = mLpfBaseKnob;
                    }
                }
                double targetKnob = mLpfSmoothedKnob;
                if (mLpfEnvActive) {
                    targetKnob += mLpfEnvOffsetKnob;
                }
                if (keyActive) {
                    targetKnob += mLpfKeyOffsetKnob;
                }
                if (mLpfModTarget) {
                    targetKnob += mLpfModOffsetKnob;
                }
                // Fractional knob units: at ~15 units per octave a whole-unit
                // grid would step the cutoff by ~80 cents, which detunes a
                // self-oscillating filter played through KEY > LPF.
                mLpfEffectiveKnob = ClampKnob(targetKnob);
                if (std::fabs(mLpfEffectiveKnob - mLpfCurrentKnob) >= kLpfRebuildEpsilonKnob) {
                    RebuildLpfSections(mLpfEffectiveKnob);
                }
                mLpfModUpdateCounter = kLpfModUpdateIntervalSamples;
            }
            --mLpfModUpdateCounter;
        }
        value = mLpf.Process(value);
        return value;
    }

    // Applies the current params instantly: no knob ramp, no boundary fade.
    void SnapSections() {
        mLpfSmoothedKnob = mLpfBaseKnob;
        mLpfEffectiveKnob = mLpfBaseKnob;
        mHpfFade.Snap(mHpfActive);
        mBypassFade.Snap(mParams.bypass);
        mGain = mDriveTargetGain;
        mSnapToParams = false;
    }

    static double ClampKnob(double knob) {
        return knob < 0.0 ? 0.0 : (knob > 100.0 ? 100.0 : knob);
    }

    void RebuildLpfSections(double knob) {
        mLpf.SetBassCompKnob(mParams.bassComp);
        mLpf.SetResonanceKnob(mParams.lpfReso, mParams.highQuality);
        mLpf.SetCoefficients(LpfKnobToHz(knob),
                             LadderFeedbackForKnob(mParams.lpfReso),
                             mParams.sampleRate);
        mLpf.SetSlopeDb(mParams.lpfSlopeDb);
        mLpfCurrentKnob = knob;
    }

    VoiceFilterParams mParams;
    bool mHaveParams = false;
    BiquadSection mHpf[2];
    LadderFilter mLpf;
    SectionFade mHpfFade;
    SectionFade mBypassFade; // mix 1 = dry (FILTER OFF)
    float mGain = 1.0f;
    float mDriveTargetGain = 1.0f;
    float mDriveGainSmoothK = 1.0f;
    double mLpfBaseKnob = 100.0; // knob units 0..100 (x10 field / kFilterFineScale)
    double mLpfCurrentKnob = -1.0;
    double mLpfEffectiveKnob = 100.0; // smoothed base + ENV/KEY/LFO offsets, 0..100
    // Smallest cutoff move worth a coefficient rebuild (~1 cent).
    static constexpr double kLpfRebuildEpsilonKnob = 0.002;
    // (mLpfCurrentKnob starts out of range so the first SetParams builds)
    int mLpfModUpdateCounter = 0;
    double mLpfModOffsetKnob = 0.0;
    double mLpfEnvOffsetKnob = 0.0;
    double mLpfKeyOffsetKnob = 0.0;
    double mLpfSmoothedKnob = 100.0;
    double mLpfKnobSmoothK = 1.0;
    bool mSnapToParams = true;
    bool mHpfActive = false;
    bool mDriveActive = false;
    bool mLpfModTarget = false;
    bool mLpfEnvActive = false;
    bool mLpfKeyActive = false;
};

} // namespace sampler
} // namespace oxo
