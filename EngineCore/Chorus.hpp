#pragma once

// Roland JUNO-60 chorus emulation (slot output effect, stereo).
//
// The original: the (mono) synth output feeds two MN3009 bucket-brigade
// delay lines, one per channel, through a 12 dB anti-alias low-pass; one
// triangle LFO clocks both, INVERTED for the right channel, and each
// channel's output is dry + delayed at about equal level. That opposite-phase
// pair is the whole stereo trick. Figures below are Andy Harman's hardware
// measurements (github.com/pendragon-andyh/Juno60):
//
//   mode   LFO       delay range           character
//   I      0.513 Hz  1.66 .. 5.35 ms       mild
//   II     0.863 Hz  1.66 .. 5.35 ms       deeper
//
// The unit's third setting (I+II: 9.75 Hz, 3.3 .. 3.7 ms, a fast shallow
// wobble) was tried and dropped — not wanted here (user decision).
//
// What is modelled: the LFO is a triangle driving the BBD CLOCK, and the
// delay is 1/clock, so the delay curve is the rounded "1/x of a triangle"
// the real unit has, not a pure triangle. The BBD's anti-alias low-pass is
// in front of the line and a matching one behind it (the recovery filter).
// Our source is already stereo (PAN / SPREAD), so each line is fed by ITS
// channel rather than a mono sum: a centred, unspread sample is exactly the
// Juno topology, a spread one keeps its width. Not modelled: BBD clock
// noise, companding, sample-rate distortion — the chips run at ~70 kHz, the
// audible part of that is the low-pass.
//
// Cost: per frame, one triangle, two Hermite reads, four one-pole filters.
// Mode changes glide the delay time (kChorusDelaySlewSeconds) and ON/OFF
// crossfades the wet gain (kChorusMixSlewSeconds), so a live toggle is
// click-free. `Active()` tells the engine when the OFF tail has faded so it
// can drop the effect from the block entirely.

#include <cmath>
#include <cstddef>
#include <vector>

#include "SamplerTypes.hpp"

namespace oxo {
namespace sampler {

// Ear-tune here.
inline constexpr double kChorusRateIHz = 0.513;
inline constexpr double kChorusRateIIHz = 0.863;
inline constexpr double kChorusDelayMinSeconds = 0.00166;
inline constexpr double kChorusDelayMaxSeconds = 0.00535;
// BBD anti-alias / recovery low-pass corner (two one-poles = 12 dB/oct).
inline constexpr double kChorusFilterHz = 10000.0;
// dry + wet at equal level like the unit; the pair is scaled so ON is about
// as loud as OFF on a sustained tone.
inline constexpr float kChorusDryGain = 0.78f;
inline constexpr float kChorusWetGain = 0.78f;
inline constexpr double kChorusDelaySlewSeconds = 0.02;
inline constexpr double kChorusMixSlewSeconds = 0.02;

class JunoChorus {
public:
    void Prepare(double sampleRate) {
        mSampleRate = sampleRate > 1000.0 ? sampleRate : 44100.0;
        // Longest delay + Hermite guard + slack for the slew overshoot-free path.
        const std::size_t length = (std::size_t)std::ceil(kChorusDelayMaxSeconds * mSampleRate) + 8;
        mLineL.assign(length, 0.0f);
        mLineR.assign(length, 0.0f);
        mWrite = 0;
        const double fc = kChorusFilterHz < mSampleRate * 0.45 ? kChorusFilterHz : mSampleRate * 0.45;
        mFilterK = (float)(1.0 - std::exp(-2.0 * 3.141592653589793 * fc / mSampleRate));
        mDelaySlewK = 1.0 - std::exp(-1.0 / (kChorusDelaySlewSeconds * mSampleRate));
        mMixSlewK = (float)(1.0 - std::exp(-1.0 / (kChorusMixSlewSeconds * mSampleRate)));
        Reset();
    }

    void Reset() {
        for (float &s : mLineL) s = 0.0f;
        for (float &s : mLineR) s = 0.0f;
        mWrite = 0;
        mPhase = 0.0;
        for (float &f : mPre) f = 0.0f;
        for (float &f : mPost) f = 0.0f;
        mDelaySmoothed[0] = mDelaySmoothed[1] = 0.0;
        mDelayInit = false;
        mMix = mMode == kChorusOff ? 0.0f : 1.0f;
    }

    void SetMode(int mode) {
        mode = ClampChorusMode(mode);
        if (mode == mMode) return;
        // Turning ON from OFF: the last mode's delay would glide in from
        // wherever it parked; start the new mode's curve straight away.
        if (mMode == kChorusOff) mDelayInit = false;
        mMode = mode;
    }

    int Mode() const { return mMode; }

    // True while the effect changes the output: ON, or OFF with the wet
    // crossfade still draining.
    bool Active() const { return mMode != kChorusOff || mMix > 0.0005f; }

    // In place, stereo. Buffers may alias (mono host): then only L is used.
    void Process(float *left, float *right, int frames) {
        if (left == nullptr || frames <= 0 || mLineL.empty()) return;
        if (right == nullptr || right == left) right = left;
        const int length = (int)mLineL.size();
        const double rateHz = mMode == kChorusII ? kChorusRateIIHz : kChorusRateIHz;
        // Clock-domain ends: delay = 1 / clock, clock swings linearly.
        const double clockLo = 1.0 / kChorusDelayMaxSeconds;
        const double clockHi = 1.0 / kChorusDelayMinSeconds;
        const double phaseInc = rateHz / mSampleRate;
        const float mixTarget = mMode == kChorusOff ? 0.0f : 1.0f;
        const double maxDelaySamples = (double)(length - 4);

        for (int i = 0; i < frames; ++i) {
            // Triangle 0..1..0 over the period; right channel inverted.
            const double tri = mPhase < 0.5 ? mPhase * 2.0 : 2.0 - mPhase * 2.0;
            mPhase += phaseInc;
            if (mPhase >= 1.0) mPhase -= 1.0;
            const double targetL = 1.0 / (clockLo + (clockHi - clockLo) * tri) * mSampleRate;
            const double targetR = 1.0 / (clockLo + (clockHi - clockLo) * (1.0 - tri)) * mSampleRate;
            if (!mDelayInit) {
                mDelaySmoothed[0] = targetL;
                mDelaySmoothed[1] = targetR;
                mDelayInit = true;
            } else {
                mDelaySmoothed[0] += (targetL - mDelaySmoothed[0]) * mDelaySlewK;
                mDelaySmoothed[1] += (targetR - mDelaySmoothed[1]) * mDelaySlewK;
            }

            // Anti-alias low-pass (2 x one-pole) into the lines.
            const float inL = left[i];
            const float inR = right[i];
            mPre[0] += (inL - mPre[0]) * mFilterK;
            mPre[1] += (mPre[0] - mPre[1]) * mFilterK;
            mPre[2] += (inR - mPre[2]) * mFilterK;
            mPre[3] += (mPre[2] - mPre[3]) * mFilterK;
            mLineL[(std::size_t)mWrite] = mPre[1];
            mLineR[(std::size_t)mWrite] = mPre[3];

            float wetL = Read(mLineL, length, ClampDelay(mDelaySmoothed[0], maxDelaySamples));
            float wetR = Read(mLineR, length, ClampDelay(mDelaySmoothed[1], maxDelaySamples));
            // Recovery low-pass (2 x one-pole) out of the lines.
            mPost[0] += (wetL - mPost[0]) * mFilterK;
            mPost[1] += (mPost[0] - mPost[1]) * mFilterK;
            mPost[2] += (wetR - mPost[2]) * mFilterK;
            mPost[3] += (mPost[2] - mPost[3]) * mFilterK;
            wetL = mPost[1];
            wetR = mPost[3];

            mMix += (mixTarget - mMix) * mMixSlewK;
            // mix 0 = untouched dry (exact bypass), mix 1 = the unit's blend.
            const float dry = 1.0f + (kChorusDryGain - 1.0f) * mMix;
            const float wet = kChorusWetGain * mMix;
            left[i] = inL * dry + wetL * wet;
            right[i] = inR * dry + wetR * wet;

            if (++mWrite >= length) mWrite = 0;
        }
    }

private:
    static double ClampDelay(double samples, double maxSamples) {
        if (samples < 2.0) return 2.0;
        if (samples > maxSamples) return maxSamples;
        return samples;
    }

    // 4-point Hermite read `delay` samples behind the write head (just
    // written). Same interpolator family as the voice path.
    float Read(const std::vector<float> &line, int length, double delay) const {
        double readPos = (double)mWrite - delay;
        while (readPos < 0.0) readPos += (double)length;
        const int i1 = (int)readPos;
        const float t = (float)(readPos - (double)i1);
        const int i0 = i1 == 0 ? length - 1 : i1 - 1;
        const int i2 = i1 + 1 >= length ? i1 + 1 - length : i1 + 1;
        const int i3 = i2 + 1 >= length ? i2 + 1 - length : i2 + 1;
        const float y0 = line[(std::size_t)i0], y1 = line[(std::size_t)i1];
        const float y2 = line[(std::size_t)i2], y3 = line[(std::size_t)i3];
        const float c1 = 0.5f * (y2 - y0);
        const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
        const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * t + c2) * t + c1) * t + y1;
    }

    double mSampleRate = 44100.0;
    std::vector<float> mLineL;
    std::vector<float> mLineR;
    int mWrite = 0;
    int mMode = kChorusOff;
    double mPhase = 0.0;
    float mFilterK = 0.5f;
    float mPre[4] = {};
    float mPost[4] = {};
    double mDelaySlewK = 0.01;
    double mDelaySmoothed[2] = {};
    bool mDelayInit = false;
    float mMixSlewK = 0.01f;
    float mMix = 0.0f;
};

} // namespace sampler
} // namespace oxo
