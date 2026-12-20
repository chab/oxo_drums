#pragma once

// SAMPLE DELAY: one channel of the slot output delayed by a whole number of
// host samples (Logic's "Sample Delay", one side only). Positive = RIGHT
// delayed, negative = LEFT, 0 = off. Up to about 2 ms (100 samples at 48k)
// that is the interaural-time-difference / small-Haas zone: a mono sample
// gets width without a chorus, at the price of the usual comb when the
// pair is summed back to mono (first notch at rate / (2 x delay)).
//
// The preset stores the REAL sample count, never a knob position, so the
// knob's range or law can change later without touching old presets. The
// value is in HOST samples like Logic's — a preset is a little narrower at
// 96k than at 48k; accepted, the effect is small.
//
// A live change crossfades from the old tap to the new one over
// kSampleDelayFadeSeconds (an integer delay jump would click); a change
// arriving mid-fade waits for the fade to finish, so a knob drag steps at
// most every fade. `Active()` is false once the delay is 0 and no fade is
// pending — the engine then leaves the effect out of the block, keeping
// the transparent path bit-exact.

#include <cmath>
#include <cstddef>
#include <vector>

#include "SamplerTypes.hpp"

namespace oxo {
namespace sampler {

inline constexpr double kSampleDelayFadeSeconds = 0.005;

class SampleDelay {
public:
    void Prepare(double sampleRate) {
        const double rate = sampleRate > 1000.0 ? sampleRate : 44100.0;
        mFadeLength = (int)std::lround(kSampleDelayFadeSeconds * rate);
        if (mFadeLength < 1) mFadeLength = 1;
        // Power of two >= max delay + 1 so the read index wraps with a mask.
        std::size_t length = 1;
        while (length < (std::size_t)kSampleDelayMaxSamples + 1) length <<= 1;
        mLineL.assign(length, 0.0f);
        mLineR.assign(length, 0.0f);
        mMask = length - 1;
        Reset();
    }

    void Reset() {
        for (float &s : mLineL) s = 0.0f;
        for (float &s : mLineR) s = 0.0f;
        mWrite = 0;
        mCurrent = mTarget = mPending;
        mFadePos = mFadeLength;
    }

    // Signed host samples: > 0 delays RIGHT, < 0 delays LEFT.
    void SetDelay(int samples) {
        mPending = ClampSampleDelay(samples);
        if (mFadePos < mFadeLength) return; // mid-fade: picked up when it ends
        if (mPending == mTarget) return;
        mCurrent = mTarget;
        mTarget = mPending;
        mFadePos = 0;
    }

    int Delay() const { return mTarget; }

    // True while the effect changes the output: a non-zero delay, or a
    // fade toward 0 still running.
    bool Active() const {
        return mTarget != 0 || mPending != 0 || mFadePos < mFadeLength;
    }

    // In place. Writes both channels into the lines every frame so a sign
    // flip (left <-> right) has history to read from.
    void Process(float *left, float *right, int frames) {
        if (mLineL.empty()) return;
        for (int i = 0; i < frames; ++i) {
            mLineL[mWrite] = left[i];
            mLineR[mWrite] = right[i];
            if (mFadePos < mFadeLength) {
                const float t = (float)(mFadePos + 1) / (float)mFadeLength;
                const float fromL = Read(mLineL, LeftDelay(mCurrent));
                const float fromR = Read(mLineR, RightDelay(mCurrent));
                const float toL = Read(mLineL, LeftDelay(mTarget));
                const float toR = Read(mLineR, RightDelay(mTarget));
                left[i] = fromL + (toL - fromL) * t;
                right[i] = fromR + (toR - fromR) * t;
                if (++mFadePos >= mFadeLength) {
                    mCurrent = mTarget;
                    if (mPending != mTarget) {
                        mTarget = mPending;
                        mFadePos = 0;
                    }
                }
            } else {
                left[i] = Read(mLineL, LeftDelay(mTarget));
                right[i] = Read(mLineR, RightDelay(mTarget));
            }
            mWrite = (mWrite + 1) & mMask;
        }
    }

private:
    static int LeftDelay(int signedDelay) { return signedDelay < 0 ? -signedDelay : 0; }
    static int RightDelay(int signedDelay) { return signedDelay > 0 ? signedDelay : 0; }

    float Read(const std::vector<float> &line, int delay) const {
        return line[(mWrite - (std::size_t)delay) & mMask];
    }

    std::vector<float> mLineL;
    std::vector<float> mLineR;
    std::size_t mMask = 0;
    std::size_t mWrite = 0;
    int mCurrent = 0; // tap being faded out
    int mTarget = 0;  // tap being faded in / held
    int mPending = 0; // last SetDelay, applied when the running fade ends
    int mFadePos = 0;
    int mFadeLength = 1;
};

} // namespace sampler
} // namespace oxo
