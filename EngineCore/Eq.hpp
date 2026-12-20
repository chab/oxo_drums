#pragma once

// EQ: four biquad bands (RBJ prototypes, Vicanek-matched) on the slot output, BEFORE the sample delay (a linear
// section, so one instance per slot after the voice sum costs the same as
// per voice would have sounded). Band types are fixed by index: low shelf,
// peak, peak, high shelf (EqBandTypeForIndex). Both channels share the
// coefficients.
//
// Every parameter glides: frequency and Q in the log domain, gain in dB,
// one-pole over kEqSmoothSeconds on a kEqUpdateIntervalSamples cadence, so
// a knob drag or a mapped jump never steps the coefficients. A band that is
// OFF (or the whole EQ OFF) aims its gain at 0 dB; at 0 dB with no target
// the band is not run at all. After the bands, an OUTPUT gain (dB, same
// glide, follows the EQ's ON) makes up for what the bands took or gave.
// `Active()` is false once every band and the output gain rest at 0 dB:
// the engine then leaves the EQ out of the block, keeping the transparent
// path bit-exact.
//
// LOW CUT: a 36 dB/oct Butterworth highpass (three RBJ highpass sections,
// kEqLowCutStageQ) BEFORE the bands, its own ON (follows the EQ's) and one
// frequency, glided in the log domain like the bands. OFF aims it at
// kEqLowCutRestHz (inaudible: -0.0003 dB at 20 Hz) and, once there, it is
// not run at all — switching it ON / OFF is a quick sweep, never a click.
//
// EQ LFO: a FREE-RUNNING sine (never restarted by a note) on band 3's
// frequency, SPEED = EqLfoSpeedKnobToHz, DEPTH 100 = +-kEqLfoDepthMaxOctaves
// around the knob. Advanced on the same cadence as the glides and ADDED to
// the glided frequency (the glide stays a knob smoother, the LFO is exact),
// clamped into the EQ's range. It only runs while it can be heard: DEPTH > 0,
// EQ ON and band 3 running — otherwise no phase advance, no rebuild, zero
// cost. `LfoOctaves()` hands the UI the current offset for the drawn curve.

#include <cmath>

#include "SamplerTypes.hpp"
#include "VoiceFilter.hpp"
#include "VoiceLfo.hpp"

namespace oxo {
namespace sampler {

inline constexpr double kEqSmoothSeconds = 0.005;
inline constexpr int kEqUpdateIntervalSamples = 16;
// Distance to the target below which a glide is declared arrived.
inline constexpr double kEqArriveDb = 0.005;
inline constexpr double kEqArriveLog = 0.0005;
inline constexpr double kEqLowCutRestHz = 5.0;

inline double EqLfoSpeedKnobToHz(int knob) {
    const double normalized = (double)ClampInt(knob, 0, 100) / 100.0;
    return kEqLfoRateMinHz * std::pow(kEqLfoRateMaxHz / kEqLfoRateMinHz, normalized);
}

class StereoEq {
public:
    void Prepare(double sampleRate) {
        mSampleRate = sampleRate > 1000.0 ? sampleRate : 44100.0;
        mSmoothK = 1.0 - std::exp(-(double)kEqUpdateIntervalSamples /
                                  (kEqSmoothSeconds * mSampleRate));
        Reset();
    }

    // Snaps every band to its target and clears the filter state.
    void Reset() {
        for (int b = 0; b < kEqBandCount; ++b) {
            Band &band = mBands[b];
            band.freqLog = band.targetFreqLog;
            band.qLog = band.targetQLog;
            band.gainDb = band.targetGainDb;
            band.running = band.gainDb != 0.0;
            if (band.running) Rebuild(b);
            band.section[0].Reset();
            band.section[1].Reset();
        }
        mLowCut.freqLog = mLowCut.targetFreqLog;
        mLowCut.running = mLowCut.freqLog != kLowCutRestLog;
        if (mLowCut.running) RebuildLowCut();
        for (auto &stage : mLowCut.section) {
            stage[0].Reset();
            stage[1].Reset();
        }
        mOutGainDb = mTargetOutGainDb;
        mOutGain = (float)DbToGain(mOutGainDb);
        mCounter = 0;
        mLfoPhase = 0.0;
        mLfoOffsetLog = 0.0;
    }

    void SetConfig(bool on, const EqBandConfig *bands, int outGainDeciDb = 0,
                   int lfoSpeed = kEqLfoSpeedDefault, int lfoDepth = 0, bool lowCutOn = false,
                   int lowCutFreqDeciHz = kEqLowCutDefaultFreqDeciHz) {
        mLowCut.targetFreqLog = on && lowCutOn
            ? std::log((double)ClampInt(lowCutFreqDeciHz, kEqFreqMinDeciHz, kEqFreqMaxDeciHz) / 10.0)
            : kLowCutRestLog;
        mTargetOutGainDb = on ? (double)ClampInt(outGainDeciDb, -kEqOutGainMaxDeciDb, kEqOutGainMaxDeciDb) / 10.0 : 0.0;
        mLfoIncrement = EqLfoSpeedKnobToHz(lfoSpeed) * (double)kEqUpdateIntervalSamples / mSampleRate;
        mLfoDepthLog = on ? (double)ClampInt(lfoDepth, 0, 100) / 100.0 * kEqLfoDepthMaxOctaves * kLn2 : 0.0;
        for (int b = 0; b < kEqBandCount; ++b) {
            const EqBandConfig &config = bands[b];
            Band &band = mBands[b];
            band.targetFreqLog = std::log((double)ClampInt(config.freqDeciHz, kEqFreqMinDeciHz, kEqFreqMaxDeciHz) / 10.0);
            band.targetQLog = std::log((double)ClampInt(config.qMilli, kEqQMinMilli, kEqQMaxMilli) / 1000.0);
            band.targetGainDb = (on && config.on)
                ? (double)ClampInt(config.gainDeciDb, -kEqGainMaxDeciDb, kEqGainMaxDeciDb) / 10.0
                : 0.0;
            // A band at rest follows frequency / Q instantly: nothing to hear.
            if (!band.running && band.gainDb == 0.0) {
                band.freqLog = band.targetFreqLog;
                band.qLog = band.targetQLog;
            }
        }
    }

    // True while any band is running (has gain, or is still gliding to 0),
    // or the output gain is off 0 dB / still gliding there.
    bool Active() const {
        if (mOutGainDb != 0.0 || mTargetOutGainDb != 0.0) return true;
        if (mLowCut.running || mLowCut.targetFreqLog != kLowCutRestLog) return true;
        for (const Band &band : mBands) {
            if (band.running || band.targetGainDb != 0.0) return true;
        }
        return false;
    }

    // UI: the LFO's current offset of band 3's frequency in octaves (0 when
    // the LFO is not running).
    double LfoOctaves() const { return mLfoOffsetLog / kLn2; }

    void Process(float *left, float *right, int frames) {
        for (int i = 0; i < frames; ++i) {
            if (mCounter <= 0) {
                Advance();
                mCounter = kEqUpdateIntervalSamples;
            }
            --mCounter;
            float l = left[i];
            float r = right[i];
            if (mLowCut.running) {
                for (auto &stage : mLowCut.section) {
                    l = stage[0].Process(l);
                    r = stage[1].Process(r);
                }
            }
            for (Band &band : mBands) {
                if (!band.running) continue;
                l = band.section[0].Process(l);
                r = band.section[1].Process(r);
            }
            if (mOutGainDb != 0.0) {
                l *= mOutGain;
                r *= mOutGain;
            }
            left[i] = l;
            right[i] = r;
        }
    }

private:
    struct Band {
        BiquadSection section[2];
        double freqLog = std::log(1000.0);
        double qLog = std::log(0.707);
        double gainDb = 0.0;
        double targetFreqLog = std::log(1000.0);
        double targetQLog = std::log(0.707);
        double targetGainDb = 0.0;
        bool running = false;
    };

    struct LowCut {
        BiquadSection section[kEqLowCutStageCount][2];
        double freqLog = std::log(kEqLowCutRestHz);
        double targetFreqLog = std::log(kEqLowCutRestHz);
        bool running = false;
    };

    void Advance() {
        if (mLowCut.running || mLowCut.targetFreqLog != kLowCutRestLog) {
            if (!mLowCut.running) {
                // (Re)entering from rest: clean state, swept up from the rest frequency.
                for (auto &stage : mLowCut.section) {
                    stage[0].Reset();
                    stage[1].Reset();
                }
                mLowCut.running = true;
                RebuildLowCut();
            }
            if (Glide(mLowCut.freqLog, mLowCut.targetFreqLog, kEqArriveLog)) RebuildLowCut();
            if (mLowCut.freqLog == kLowCutRestLog && mLowCut.targetFreqLog == kLowCutRestLog) mLowCut.running = false;
        }
        // The LFO ticks only while band 3 is (about to be) heard.
        const Band &lfoBand = mBands[kEqLfoBand];
        double lfoOffset = 0.0;
        if (mLfoDepthLog > 0.0 && (lfoBand.running || lfoBand.targetGainDb != 0.0)) {
            mLfoPhase += mLfoIncrement;
            if (mLfoPhase >= 1.0) mLfoPhase -= std::floor(mLfoPhase);
            lfoOffset = std::sin(2.0 * 3.141592653589793 * mLfoPhase) * mLfoDepthLog;
        }
        for (int b = 0; b < kEqBandCount; ++b) {
            Band &band = mBands[b];
            const bool wantsRun = band.targetGainDb != 0.0 || band.gainDb != 0.0;
            if (!wantsRun) {
                if (b == kEqLfoBand) mLfoOffsetLog = lfoOffset;
                continue;
            }
            if (!band.running) {
                // (Re)entering from rest: identity coefficients, clean state.
                band.section[0].Reset();
                band.section[1].Reset();
                band.running = true;
            }
            bool moved = false;
            moved |= Glide(band.gainDb, band.targetGainDb, kEqArriveDb);
            moved |= Glide(band.freqLog, band.targetFreqLog, kEqArriveLog);
            moved |= Glide(band.qLog, band.targetQLog, kEqArriveLog);
            if (b == kEqLfoBand && lfoOffset != mLfoOffsetLog) {
                mLfoOffsetLog = lfoOffset;
                moved = true;
            }
            if (moved) Rebuild(b);
            if (band.gainDb == 0.0 && band.targetGainDb == 0.0) band.running = false;
        }
        if (Glide(mOutGainDb, mTargetOutGainDb, kEqArriveDb)) mOutGain = (float)DbToGain(mOutGainDb);
    }

    static double DbToGain(double db) { return std::pow(10.0, db / 20.0); }

    bool Glide(double &value, double target, double arrive) {
        if (value == target) return false;
        value += mSmoothK * (target - value);
        if (std::fabs(value - target) < arrive) value = target;
        return true;
    }

    void Rebuild(int b) {
        Band &band = mBands[b];
        double freqLog = band.freqLog;
        if (b == kEqLfoBand && mLfoOffsetLog != 0.0) {
            freqLog += mLfoOffsetLog;
            if (freqLog < kLogFreqMin) freqLog = kLogFreqMin;
            if (freqLog > kLogFreqMax) freqLog = kLogFreqMax;
        }
        const double hz = std::exp(freqLog);
        // Peaks store a Pro-Q Q (SamplerTypes.hpp kEqPeakQToRbj).
        const double q = std::exp(band.qLog) * (EqBandTypeForIndex(b) == kEqBandPeak ? kEqPeakQToRbj : 1.0);
        // RBJ's analog prototypes (A = 10^(dB/40)), matched to the digital
        // grid by BiquadSection::SetMatched instead of the bilinear transform.
        const double a = std::pow(10.0, band.gainDb / 40.0);
        const double sqrtA = std::sqrt(a);
        double n2, n1, n0, d1, d0;
        switch (EqBandTypeForIndex(b)) {
            case kEqBandLowShelf: // A (s^2 + sqrtA/Q s + A) / (A s^2 + sqrtA/Q s + 1)
                n2 = 1.0; n1 = sqrtA / q; n0 = a; d1 = 1.0 / (sqrtA * q); d0 = 1.0 / a; break;
            case kEqBandHighShelf: // A (A s^2 + sqrtA/Q s + 1) / (s^2 + sqrtA/Q s + A)
                n2 = a * a; n1 = a * sqrtA / q; n0 = a; d1 = sqrtA / q; d0 = a; break;
            default: // (s^2 + A/Q s + 1) / (s^2 + 1/(A Q) s + 1)
                n2 = 1.0; n1 = a / q; n0 = 1.0; d1 = 1.0 / (a * q); d0 = 1.0; break;
        }
        for (BiquadSection &section : band.section) {
            section.SetMatched(n2, n1, n0, d1, d0, hz, mSampleRate);
        }
    }

    void RebuildLowCut() {
        const double hz = std::exp(mLowCut.freqLog);
        for (int k = 0; k < kEqLowCutStageCount; ++k) {
            for (BiquadSection &section : mLowCut.section[k]) section.SetHighpass(hz, kEqLowCutStageQ[k], mSampleRate);
        }
    }

    static constexpr double kLn2 = 0.6931471805599453;
    static inline const double kLowCutRestLog = std::log(kEqLowCutRestHz);
    static inline const double kLogFreqMin = std::log((double)kEqFreqMinDeciHz / 10.0);
    static inline const double kLogFreqMax = std::log((double)kEqFreqMaxDeciHz / 10.0);

    Band mBands[kEqBandCount];
    LowCut mLowCut;
    double mLfoPhase = 0.0;      // 0..1, free running
    double mLfoIncrement = 0.0;  // phase per Advance (kEqUpdateIntervalSamples)
    double mLfoDepthLog = 0.0;   // DEPTH in log-frequency units (octaves x ln 2); 0 = off
    double mLfoOffsetLog = 0.0;  // the offset the coefficients were built with
    double mOutGainDb = 0.0;
    double mTargetOutGainDb = 0.0;
    float mOutGain = 1.0f;
    double mSampleRate = 44100.0;
    double mSmoothK = 1.0;
    int mCounter = 0;
};

} // namespace sampler
} // namespace oxo
