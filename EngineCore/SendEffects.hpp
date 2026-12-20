#pragma once

// OXO DRUMS SEND EFFECTS: the mixer's FX A (PLATE / SPRING reverb), B (PING-PONG
// delay) and C (PHASER, all-pass core), one bank per kit (= engine),
// parameters in SamplerTypes.hpp (KitFxConfig, kFxParamSpecs).
//
// SamplerEngine::RenderAddRouted sums every pad's sends into the bank's
// three inputs, then KitFx::Process runs the three PER SAMPLE and ADDS their
// RETURNS into the track's sum. CROSS SENDS (each FX into the two others):
// a later FX hears this sample's output of an earlier one, an earlier FX
// the previous sample's — one sample of delay at most, whatever the host
// block size; loops (A -> B -> A) are allowed, the inputs are clamped to
// +-kFxInputLimit so a runaway stays finite.
//
// SLEEP: an FX fed silence whose output stays below kFxSleepPeak (-120 dBFS)
// for its hold time (longer than its longest internal delay) stops running;
// its state is already that quiet, so nothing is cleared — the next input
// carries on from it. A bank with every FX asleep and no send costs nothing.

#include <algorithm>
#include <cmath>
#include <vector>

#include "AnalyzerTap.hpp"
#include "Eq.hpp"
#include "SamplerTypes.hpp"

namespace oxo {
namespace sampler {
namespace fx {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr float kFxSleepPeak = 1.0e-6f;
inline constexpr float kFxInputLimit = 8.0f;
inline constexpr double kDelayMaxSeconds = 4.0;
inline constexpr double kReverbPreDelayMaxMs = 250.0;

// A delay line, power-of-two sized. Read(d) = the sample written d writes
// ago (d >= 1: Read(1) is the last one), linear interpolation between.
class DelayLine {
public:
    void Allocate(int minSize) {
        int size = 16;
        while (size < minSize + 4) size <<= 1;
        buffer_.assign((std::size_t)size, 0.0f);
        mask_ = size - 1;
        pos_ = 0;
    }
    void Clear() { std::fill(buffer_.begin(), buffer_.end(), 0.0f); }
    int Size() const { return mask_ + 1; }
    float Read(double delay) const {
        const int whole = (int)delay;
        const float frac = (float)(delay - (double)whole);
        const float a = buffer_[(std::size_t)((pos_ - whole) & mask_)];
        const float b = buffer_[(std::size_t)((pos_ - whole - 1) & mask_)];
        return a + (b - a) * frac;
    }
    // Cubic (Catmull-Rom) read, delay >= 2: flat to far closer to Nyquist
    // than the linear one (a modulated line at a low rate).
    float ReadCubic(double delay) const {
        const int whole = (int)delay;
        const float t = (float)(delay - (double)whole);
        const float xm1 = buffer_[(std::size_t)((pos_ - whole + 1) & mask_)];
        const float x0 = buffer_[(std::size_t)((pos_ - whole) & mask_)];
        const float x1 = buffer_[(std::size_t)((pos_ - whole - 1) & mask_)];
        const float x2 = buffer_[(std::size_t)((pos_ - whole - 2) & mask_)];
        const float c1 = 0.5f * (x1 - xm1);
        const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
        const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        return ((c3 * t + c2) * t + c1) * t + x0;
    }
    void Write(float x) {
        buffer_[(std::size_t)pos_] = x;
        pos_ = (pos_ + 1) & mask_;
    }

private:
    std::vector<float> buffer_ = std::vector<float>(16, 0.0f);
    int mask_ = 15;
    int pos_ = 0;
};

// Schroeder all-pass on a line: (z^-N - g) / (1 - g z^-N).
inline float AllpassTick(DelayLine &line, double delay, float g, float x) {
    const float delayed = line.Read(delay);
    const float v = x + g * delayed;
    line.Write(v);
    return delayed - g * v;
}

// One-pole smoothing coefficient for a time constant.
inline double SmoothCoeff(double seconds, double sampleRate) {
    return 1.0 - std::exp(-1.0 / std::max(1.0, seconds * sampleRate));
}

// Bilinear one-pole, analog cutoff without prewarp (delay tone filter).
class OnePole {
public:
    void Set(double hz, bool highpass, double sampleRate) {
        const double k = kPi * hz / sampleRate;
        highpass_ = highpass;
        bypass_ = false;
        g_ = (float)((highpass ? 1.0 : k) / (1.0 + k));
        b_ = (float)((1.0 - k) / (1.0 + k));
    }
    void SetBypass() { bypass_ = true; }
    float Process(float x) {
        if (bypass_) return x;
        const float y = g_ * (highpass_ ? x - x1_ : x + x1_) + b_ * y1_;
        x1_ = x;
        y1_ = y;
        return y;
    }
    void Reset() { x1_ = y1_ = 0.0f; }

private:
    bool highpass_ = false, bypass_ = true;
    float g_ = 1.0f, b_ = 0.0f, x1_ = 0.0f, y1_ = 0.0f;
};

// ---- FX A: PLATE (Dattorro, "Effect Design Part 1", JAES 1997) --------------
// Mono in (L + R) / 2 -> pre-delay -> 80 Hz one-pole low cut -> 4 input
// diffusers -> the figure-eight tank (two modulated all-passes, damping,
// decay) -> 7 taps a side, then WIDTH (mid / side). SIZE scales every
// length (the paper's 29761 Hz figures x host rate / 29761 x 0.4..1.6),
// glided so a turn of the knob bends instead of clicking.
class PlateReverb {
public:
    static constexpr double kPaperRate = 29761.0;
    static constexpr double kSizeMin = 0.4;
    static constexpr double kSizeMax = 1.6;

    void Prepare(double sampleRate) {
        sampleRate_ = sampleRate > 0.0 ? sampleRate : 44100.0;
        rateScale_ = sampleRate_ / kPaperRate;
        const double most = rateScale_ * kSizeMax;
        preDelay_.Allocate((int)(sampleRate_ * kReverbPreDelayMaxMs / 1000.0) + 4);
        for (int i = 0; i < 4; ++i) inputDiffusers_[i].Allocate((int)(kInputDiffuserLength[i] * most) + 4);
        for (int s = 0; s < 2; ++s) {
            tankAllpass1_[s].Allocate((int)((kTankAllpass1Length[s] + 2 * kExcursion) * most) + 4);
            tankDelay1_[s].Allocate((int)(kTankDelay1Length[s] * most) + 4);
            tankAllpass2_[s].Allocate((int)(kTankAllpass2Length[s] * most) + 4);
            tankDelay2_[s].Allocate((int)(kTankDelay2Length[s] * most) + 4);
        }
        lowCutCoeff_ = (float)SmoothCoeff(1.0 / (2.0 * kPi * 80.0), sampleRate_);
        glideCoeff_ = SmoothCoeff(0.08, sampleRate_);
        lfoIncrement_ = 1.0 / sampleRate_;
        size_ = -1.0;
        preDelaySamples_ = -1.0;
        Clear();
    }

    void Clear() {
        preDelay_.Clear();
        for (DelayLine &line : inputDiffusers_) line.Clear();
        for (int s = 0; s < 2; ++s) {
            tankAllpass1_[s].Clear();
            tankDelay1_[s].Clear();
            tankAllpass2_[s].Clear();
            tankDelay2_[s].Clear();
            damp_[s] = 0.0f;
            tankOut_[s] = 0.0f;
        }
        lowCut_ = 0.0f;
    }

    // DECAY = RT60, 0.2 s .. 20 s (2 s at 50): the tank gain per pass from
    // the loop's length at that SIZE (4 decay gains per round trip).
    static double DecaySeconds(int decay) { return 0.2 * std::pow(100.0, (double)decay / 100.0); }
    static double SizeFactor(int size) { return kSizeMin + (kSizeMax - kSizeMin) * (double)size / 100.0; }

    void Set(const int *params) {
        sizeTarget_ = SizeFactor(params[kReverbSize]);
        preDelayTarget_ = (double)params[kReverbPreDelay] / 1000.0 * sampleRate_;
        const double loopSeconds = kLoopLength * sizeTarget_ / kPaperRate;
        decay_ = (float)std::clamp(std::pow(10.0, -3.0 * loopSeconds / (4.0 * DecaySeconds(params[kReverbDecay]))),
                                   0.05, 0.97);
        dampCoeff_ = (float)(0.9 * (double)params[kReverbDamp] / 100.0);
        width_ = (float)params[kReverbWidth] / 100.0f;
        decayDiffusion2_ = std::clamp(decay_ + 0.15f, 0.25f, 0.5f);
        if (size_ < 0.0) size_ = sizeTarget_;
        if (preDelaySamples_ < 0.0) preDelaySamples_ = preDelayTarget_;
    }

    double HoldSeconds() const { return 0.5 + kReverbPreDelayMaxMs / 1000.0; }

    void Tick(float inL, float inR, float &outL, float &outR) {
        size_ += (sizeTarget_ - size_) * glideCoeff_;
        preDelaySamples_ += (preDelayTarget_ - preDelaySamples_) * glideCoeff_;
        const double scale = rateScale_ * size_;

        preDelay_.Write(0.5f * (inL + inR));
        float x = preDelay_.Read(1.0 + preDelaySamples_);
        lowCut_ += lowCutCoeff_ * (x - lowCut_);
        x -= lowCut_;
        for (int i = 0; i < 4; ++i) {
            x = AllpassTick(inputDiffusers_[i], kInputDiffuserLength[i] * scale, kInputDiffusion[i], x);
        }

        lfoPhase_ += lfoIncrement_;
        if (lfoPhase_ >= 1.0) lfoPhase_ -= 1.0;
        const double excursion = kExcursion * rateScale_;
        const double modulation[2] = {std::sin(2.0 * kPi * lfoPhase_) * excursion,
                                      std::cos(2.0 * kPi * lfoPhase_) * excursion};
        const float feedback[2] = {tankOut_[1], tankOut_[0]};
        for (int s = 0; s < 2; ++s) {
            float y = x + decay_ * feedback[s];
            y = AllpassTick(tankAllpass1_[s], (kTankAllpass1Length[s] + kExcursion) * scale + modulation[s],
                            -kDecayDiffusion1, y);
            const float delayed = tankDelay1_[s].Read(kTankDelay1Length[s] * scale);
            tankDelay1_[s].Write(y);
            damp_[s] = delayed * (1.0f - dampCoeff_) + damp_[s] * dampCoeff_;
            y = AllpassTick(tankAllpass2_[s], kTankAllpass2Length[s] * scale, decayDiffusion2_, damp_[s] * decay_);
            tankOut_[s] = tankDelay2_[s].Read(kTankDelay2Length[s] * scale);
            tankDelay2_[s].Write(y);
        }

        // The paper's taps: the left output reads mostly the RIGHT half
        // (and the right the left), every tap inside its line's length.
        auto tap = [scale](const DelayLine &line, double at) { return line.Read(1.0 + at * scale); };
        const float left = 0.6f * (tap(tankDelay1_[1], 266) + tap(tankDelay1_[1], 2974) - tap(tankAllpass2_[1], 1913)
                                   + tap(tankDelay2_[1], 1996) - tap(tankDelay1_[0], 1990) - tap(tankAllpass2_[0], 187)
                                   - tap(tankDelay2_[0], 1066));
        const float right = 0.6f * (tap(tankDelay1_[0], 353) + tap(tankDelay1_[0], 3627) - tap(tankAllpass2_[0], 1228)
                                    + tap(tankDelay2_[0], 2673) - tap(tankDelay1_[1], 2111) - tap(tankAllpass2_[1], 335)
                                    - tap(tankDelay2_[1], 121));
        const float mid = 0.5f * (left + right), side = 0.5f * (left - right) * width_;
        outL = mid + side;
        outR = mid - side;
    }

private:
    static constexpr double kInputDiffuserLength[4] = {142, 107, 379, 277};
    static constexpr float kInputDiffusion[4] = {0.75f, 0.75f, 0.625f, 0.625f};
    static constexpr double kTankAllpass1Length[2] = {672, 908};
    static constexpr double kTankDelay1Length[2] = {4453, 4217};
    static constexpr double kTankAllpass2Length[2] = {1800, 2656};
    static constexpr double kTankDelay2Length[2] = {3720, 3163};
    static constexpr double kExcursion = 16;
    // One trip round the figure eight: both halves' four lengths.
    static constexpr double kLoopLength = 672 + 4453 + 1800 + 3720 + 908 + 4217 + 2656 + 3163;
    static constexpr float kDecayDiffusion1 = 0.7f;

    double sampleRate_ = 44100.0;
    double rateScale_ = 1.0;
    DelayLine preDelay_;
    DelayLine inputDiffusers_[4];
    DelayLine tankAllpass1_[2], tankDelay1_[2], tankAllpass2_[2], tankDelay2_[2];
    float damp_[2] = {}, tankOut_[2] = {};
    float lowCut_ = 0.0f, lowCutCoeff_ = 0.0f;
    double size_ = -1.0, sizeTarget_ = 1.0;
    double preDelaySamples_ = -1.0, preDelayTarget_ = 0.0;
    double glideCoeff_ = 0.001;
    double lfoPhase_ = 0.0, lfoIncrement_ = 0.0;
    float decay_ = 0.6f, dampCoeff_ = 0.3f, width_ = 1.0f, decayDiffusion2_ = 0.5f;
};

// A Butterworth lowpass of order 2 x N (RBJ sections, transposed direct
// form II, double state: it runs at tiny normalized cutoffs at 192 kHz).
template <int N>
class ButterworthLowpass {
public:
    void Set(double hz, double sampleRate) {
        const double w = 2.0 * kPi * std::clamp(hz, 10.0, 0.45 * sampleRate) / sampleRate;
        const double cosW = std::cos(w), sinW = std::sin(w);
        for (int k = 0; k < N; ++k) {
            // Pole pair k of the order-2N prototype: Q = 1 / (2 sin((2k + 1) pi / 4N)).
            const double q = 1.0 / (2.0 * std::sin((2.0 * k + 1.0) * kPi / (4.0 * N)));
            const double alpha = sinW / (2.0 * q);
            const double a0 = 1.0 + alpha;
            Section &s = sections_[k];
            s.b0 = (1.0 - cosW) / 2.0 / a0;
            s.b1 = (1.0 - cosW) / a0;
            s.b2 = s.b0;
            s.a1 = -2.0 * cosW / a0;
            s.a2 = (1.0 - alpha) / a0;
        }
    }
    void Reset() {
        for (Section &s : sections_) s.z1 = s.z2 = 0.0;
    }
    float Process(float in) {
        double x = in;
        for (Section &s : sections_) {
            const double y = s.b0 * x + s.z1;
            s.z1 = s.b1 * x - s.a1 * y + s.z2;
            s.z2 = s.b2 * x - s.a2 * y;
            x = y;
        }
        return (float)x;
    }

private:
    struct Section {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0, z1 = 0.0, z2 = 0.0;
    };
    Section sections_[N];
};

// ---- FX A: SPRING (Välimäki, Parker & Abel, "Parametric Spring
// Reverberation Effect", JAES 2010; Parker, "Efficient Dispersion
// Generation Structures for Spring Reverb Emulation", EURASIP JASP 2011) --
// Mono in -> pre-delay -> 40 Hz DC block, then the paper's two chirp loops:
// - C_lf, one per SPRING (2, the left / right outputs, the second 13 %
//   longer like a two-spring tank): the low chirps below the transition
//   frequency Fc. A loop of kLowSections INTERPOLATED STRETCHED ALL-PASSES
//   (a1 + Afd z^-K1) / (1 + a1 Afd z^-K1), stretch K = fs / 2 Fc (K1 whole
//   samples + a first-order fractional all-pass Afd for the rest), a long
//   delay line (one round trip of the spring, Td, randomly modulated for the
//   paper's smearing, one pre-echo tap) and the loop gain g_lf (negative:
//   each reflection flips). The output = the line's middle (the far end of
//   the spring). Nothing above Fc exists there, so (Parker) the loop runs at
//   fs / D (D whole, >= 3.4 Fc after it): an 8th-order Butterworth before
//   the decimation, the same after the zero-stuffing (also the paper's
//   Hlow). 100 sections at fs / 3 = a third of the paper's cost.
// - C_hf, shared: the faint full-band chirps (low frequencies late), a chain
//   of first-order all-passes in a shorter loop, at the host rate.
// SIZE = Td (28 ms .. 112 ms, the paper's 56 ms at 50), DECAY = RT60 (the
// plate's law: g_lf from Td), DAMP = a one-pole lowpass in both loops (and
// the high chirps' level), WIDTH = mid / side of the two springs.
class SpringReverb {
public:
    static constexpr double kTransitionHz = 4300.0; // Fc (Leem Pro KA-1210)
    static constexpr int kSprings = 2;
    static constexpr int kLowSections = 100;        // M_low
    static constexpr float kLowCoeff = 0.62f;        // a1
    static constexpr int kHighSections = 32;
    static constexpr double kHighStageDelay = 6.0;   // samples at 44.1 kHz per high section at DC (a = -0.71)
    static constexpr double kSecondSpring = 1.13;
    static constexpr double kHighLoop = 0.62;        // the high chirps' round trip, x Td
    static constexpr double kModulationSeconds = 0.0003;
    static constexpr float kPreEchoGain = 0.12f;
    static constexpr float kHighLevel = 0.1f;
    static constexpr float kOutputGain = 1.0f;

    static double RoundTripSeconds(int size) { return 0.028 * std::pow(4.0, (double)size / 100.0); }

    void Prepare(double sampleRate) {
        sampleRate_ = sampleRate > 0.0 ? sampleRate : 44100.0;
        decimation_ = std::max(1, (int)(sampleRate_ / (3.4 * kTransitionHz)));
        lowRate_ = sampleRate_ / decimation_;
        const double stretch = lowRate_ / (2.0 * kTransitionHz);
        stretchWhole_ = std::clamp((int)std::lround(stretch) - 1, 1, 3);
        const double fraction = stretch - (double)stretchWhole_;
        fractionCoeff_ = (float)((1.0 - fraction) / (1.0 + fraction));
        // The cascade's delay at DC (it adds to the line's for one round trip).
        cascadeDelay_ = kLowSections * stretch * (1.0 - kLowCoeff) / (1.0 + kLowCoeff);
        const double longest = RoundTripSeconds(100) * kSecondSpring;
        for (DelayLine &line : lowLines_) line.Allocate((int)((longest + 2.0 * kModulationSeconds) * lowRate_) + 8);
        ring_.assign((std::size_t)(kSprings * kLowSections * 4), 0.0f);
        fraction_.assign((std::size_t)(kSprings * kLowSections * 2), 0.0f);
        highLine_.Allocate((int)(longest * kHighLoop * sampleRate_) + 8);
        preDelay_.Allocate((int)(sampleRate_ * kReverbPreDelayMaxMs / 1000.0) + 4);
        const double tau = kHighStageDelay * sampleRate_ / 44100.0;
        highCoeff_ = (float)((1.0 - tau) / (1.0 + tau));
        antiAlias_.Set(std::min(1.2 * kTransitionHz, 0.42 * lowRate_), sampleRate_);
        for (auto &filter : reconstruct_) filter.Set(std::min(1.1 * kTransitionHz, 0.4 * lowRate_), sampleRate_);
        dcCoeff_ = (float)SmoothCoeff(1.0 / (2.0 * kPi * 40.0), sampleRate_);
        glideCoeff_ = SmoothCoeff(0.08, sampleRate_);
        modulationSmooth_ = (float)SmoothCoeff(0.05, lowRate_);
        roundTrip_ = -1.0;
        preDelaySamples_ = -1.0;
        Clear();
    }

    void Clear() {
        preDelay_.Clear();
        for (DelayLine &line : lowLines_) line.Clear();
        highLine_.Clear();
        antiAlias_.Reset();
        for (auto &filter : reconstruct_) filter.Reset();
        std::fill(ring_.begin(), ring_.end(), 0.0f);
        std::fill(fraction_.begin(), fraction_.end(), 0.0f);
        for (int s = 0; s < kSprings; ++s) {
            lowFeedback_[s] = lowOut_[s] = 0.0f;
            lowDamp_[s].Reset();
            modulation_[s] = modulationTarget_[s] = 0.0f;
        }
        for (int i = 0; i < kHighSections; ++i) highIn_[i] = highOut_[i] = 0.0f;
        highFeedback_ = 0.0f;
        highDamp_.Reset();
        dc_ = 0.0f;
        phase_ = 0;
        ringPos_ = 0;
    }

    void Set(const int *params) {
        roundTripTarget_ = RoundTripSeconds(params[kReverbSize]);
        if (roundTrip_ < 0.0) roundTrip_ = roundTripTarget_;
        preDelayTarget_ = (double)params[kReverbPreDelay] / 1000.0 * sampleRate_;
        if (preDelaySamples_ < 0.0) preDelaySamples_ = preDelayTarget_;
        rt60_ = PlateReverb::DecaySeconds(params[kReverbDecay]);
        const int damp = params[kReverbDamp];
        if (damp <= 0) {
            for (OnePole &filter : lowDamp_) filter.SetBypass();
            highDamp_.SetBypass();
        } else {
            const double hz = 20000.0 * std::pow(300.0 / 20000.0, (double)damp / 100.0);
            for (OnePole &filter : lowDamp_) filter.Set(std::min(hz, 0.45 * lowRate_), false, lowRate_);
            highDamp_.Set(std::min(hz, 0.45 * sampleRate_), false, sampleRate_);
        }
        highLevel_ = kHighLevel * (1.0f - 0.7f * (float)damp / 100.0f);
        width_ = (float)params[kReverbWidth] / 100.0f;
        UpdateGains();
    }

    double HoldSeconds() const { return 0.75 + kReverbPreDelayMaxMs / 1000.0; }

    void Tick(float inL, float inR, float &outL, float &outR) {
        if (std::fabs(roundTrip_ - roundTripTarget_) > 1.0e-9) {
            roundTrip_ += (roundTripTarget_ - roundTrip_) * glideCoeff_;
            UpdateGains();
        }
        preDelaySamples_ += (preDelayTarget_ - preDelaySamples_) * glideCoeff_;
        preDelay_.Write(0.5f * (inL + inR));
        float x = preDelay_.Read(1.0 + preDelaySamples_);
        dc_ += dcCoeff_ * (x - dc_);
        x -= dc_;

        // C_lf at fs / D: one tick per D host samples, zero-stuffed back.
        const float low = antiAlias_.Process(x);
        if (phase_ == 0) TickLow(low);
        const float gain = phase_ == 0 ? (float)decimation_ : 0.0f;
        const float left = reconstruct_[0].Process(gain * lowOut_[0]);
        const float right = reconstruct_[1].Process(gain * lowOut_[1]);
        if (++phase_ >= decimation_) phase_ = 0;

        // C_hf at the host rate.
        float y = x + highGain_ * highFeedback_;
        for (int i = 0; i < kHighSections; ++i) {
            const float o = highCoeff_ * y + highIn_[i] - highCoeff_ * highOut_[i];
            highIn_[i] = y;
            highOut_[i] = o;
            y = o;
        }
        highLine_.Write(highDamp_.Process(y));
        highFeedback_ = highLine_.Read(highDelay_);
        const float highL = highLine_.Read(0.5 * highDelay_);
        const float highR = highLine_.Read(0.31 * highDelay_);

        const float l = kOutputGain * (left + highLevel_ * highL);
        const float r = kOutputGain * (right - highLevel_ * highR);
        const float mid = 0.5f * (l + r), side = 0.5f * (l - r) * width_;
        outL = mid + side;
        outR = mid - side;
    }

private:
    void UpdateGains() {
        for (int s = 0; s < kSprings; ++s) {
            const double trip = roundTrip_ * (s == 0 ? 1.0 : kSecondSpring);
            lowDelay_[s] = std::max(4.0, trip * lowRate_ - cascadeDelay_);
            lowGain_[s] = (float)-std::min(0.97, std::pow(10.0, -3.0 * trip / rt60_));
        }
        const double highTrip = roundTrip_ * kHighLoop;
        highDelay_ = std::max(2.0, highTrip * sampleRate_);
        // The high chirps die ~30 % faster (Gamper, Parker & Välimäki 2011).
        highGain_ = (float)-std::min(0.95, std::pow(10.0, -3.0 * highTrip / (0.77 * rt60_)));
    }

    // One decimated sample through both springs.
    void TickLow(float x) {
        const double depth = kModulationSeconds * lowRate_;
        if (--modulationCountdown_ <= 0) {
            modulationCountdown_ = 64;
            for (float &target : modulationTarget_) target = NextRandom();
        }
        const float a1 = kLowCoeff, a2 = fractionCoeff_;
        const int readPos = (ringPos_ - stretchWhole_) & 3;
        const int writePos = ringPos_ & 3;
        // Both springs' chains in one loop (two independent serial chains:
        // twice the work per section's latency).
        float y0 = x + lowGain_[0] * lowFeedback_[0];
        float y1 = x + lowGain_[1] * lowFeedback_[1];
        float *ring = ring_.data();
        float *fraction = fraction_.data();
        for (int i = 0; i < kLowSections; ++i, ring += 8, fraction += 4) {
            const float u0 = ring[readPos], u1 = ring[4 + readPos];
            const float g0 = a2 * u0 + fraction[0] - a2 * fraction[1];
            const float g1 = a2 * u1 + fraction[2] - a2 * fraction[3];
            fraction[0] = u0;
            fraction[1] = g0;
            fraction[2] = u1;
            fraction[3] = g1;
            const float w0 = y0 - a1 * g0, w1 = y1 - a1 * g1;
            ring[writePos] = w0;
            ring[4 + writePos] = w1;
            y0 = a1 * w0 + g0;
            y1 = a1 * w1 + g1;
        }
        const float chain[kSprings] = {y0, y1};
        for (int s = 0; s < kSprings; ++s) {
            modulation_[s] += (modulationTarget_[s] - modulation_[s]) * modulationSmooth_;
            DelayLine &line = lowLines_[s];
            line.Write(lowDamp_[s].Process(chain[s]));
            const double delay = lowDelay_[s] + depth * (1.0 + (double)modulation_[s]);
            // The round trip + a pre-echo, normalized: the loop gain stays |g_lf|.
            lowFeedback_[s] = (line.ReadCubic(std::max(2.0, delay))
                               + kPreEchoGain * line.ReadCubic(std::max(2.0, delay * (6.0 / 7.0))))
                * (1.0f / (1.0f + kPreEchoGain));
            lowOut_[s] = line.ReadCubic(std::max(2.0, 0.5 * delay));
        }
        ++ringPos_;
    }

    float NextRandom() {
        random_ = random_ * 1664525u + 1013904223u;
        return (float)((double)(random_ >> 8) / 16777216.0 * 2.0 - 1.0);
    }

    double sampleRate_ = 44100.0, lowRate_ = 14700.0;
    int decimation_ = 3, phase_ = 0;
    int stretchWhole_ = 1, ringPos_ = 0;
    float fractionCoeff_ = 0.0f;
    double cascadeDelay_ = 0.0;
    DelayLine preDelay_;
    double preDelaySamples_ = -1.0, preDelayTarget_ = 0.0;
    float dc_ = 0.0f, dcCoeff_ = 0.0f;
    ButterworthLowpass<4> antiAlias_;
    ButterworthLowpass<4> reconstruct_[kSprings];
    // Per section, per spring: the stretch's last 4 inputs; the fractional
    // all-pass's previous input / output.
    std::vector<float> ring_ = std::vector<float>((std::size_t)(kSprings * kLowSections * 4), 0.0f);
    std::vector<float> fraction_ = std::vector<float>((std::size_t)(kSprings * kLowSections * 2), 0.0f);
    DelayLine lowLines_[kSprings];
    OnePole lowDamp_[kSprings];
    double lowDelay_[kSprings] = {};
    float lowGain_[kSprings] = {};
    float lowFeedback_[kSprings] = {}, lowOut_[kSprings] = {};
    float modulation_[kSprings] = {}, modulationTarget_[kSprings] = {};
    float modulationSmooth_ = 0.01f;
    int modulationCountdown_ = 0;
    std::uint32_t random_ = 0x5EED5EEDu;
    float highCoeff_ = -0.6f;
    float highIn_[kHighSections] = {}, highOut_[kHighSections] = {};
    DelayLine highLine_;
    OnePole highDamp_;
    double highDelay_ = 1.0;
    float highGain_ = 0.0f, highFeedback_ = 0.0f, highLevel_ = kHighLevel;
    double roundTrip_ = -1.0, roundTripTarget_ = 0.056, rt60_ = 2.0;
    double glideCoeff_ = 0.001;
    float width_ = 1.0f;
};

// ---- FX B: PING-PONG DELAY ---------------------------------------------------
// The input's mono sum enters the LEFT line; the left echo feeds the right
// line, the right echo feeds back into the left (x FEEDBACK per round trip).
// TONE = a one-pole in the echo path (50 flat, below = lowpass 20 kHz ..
// 300 Hz, above = highpass 20 Hz .. 4 kHz); WIDTH = the echoes' mid / side
// (0 mono .. 100 hard left / right). TIME = a tempo division (SYNC) or
// milliseconds, glided like tape (45 ms).
// FEEDBACK EQ (KitFxConfig::delayEq, the track EQ's StereoEq): after TONE,
// on both echoes (left = the left line's, right = the right's), so every
// repeat goes through it again. While it runs, the echoes are soft-limited
// at +6 dBFS (SoftLimit): a boost can push the loop over unity, it then
// self-oscillates at that ceiling like a tape echo instead of running away.
// Off = the plain loop, bit for bit.
class PingPongDelay {
public:
    void Prepare(double sampleRate) {
        sampleRate_ = sampleRate > 0.0 ? sampleRate : 44100.0;
        const int size = (int)(sampleRate_ * kDelayMaxSeconds) + 8;
        lines_[0].Allocate(size);
        lines_[1].Allocate(size);
        maxDelay_ = (double)size;
        glideCoeff_ = SmoothCoeff(0.045, sampleRate_);
        time_ = -1.0;
        eq_.Prepare(sampleRate_);
        Clear();
    }

    void Clear() {
        lines_[0].Clear();
        lines_[1].Clear();
        tone_[0].Reset();
        tone_[1].Reset();
        eq_.Reset();
    }

    static double DelaySeconds(const int *params, double tempo) {
        if (params[kDelaySync] != 0) {
            const int division = ClampInt(params[kDelayDivision], 0, kDelayDivisionCount - 1);
            return kDelayDivisionBeats[division] * 60.0 / std::max(tempo > 0.0 ? tempo : 120.0, 20.0);
        }
        return (double)ClampInt(params[kDelayTimeMs], 1, 2000) / 1000.0;
    }

    void Set(const int *params, double tempo, const EqConfig &eq) {
        // OFF and at rest: SetConfig would only move rest targets (set in
        // full the block it turns on); skip its logs.
        if (eq.on || eq_.Active()) {
            eq_.SetConfig(eq.on, eq.bands, eq.gainDeciDb, eq.lfoSpeed, eq.lfoDepth, eq.lowCutOn, eq.lowCutFreqDeciHz);
        }
        timeTarget_ = std::clamp(DelaySeconds(params, tempo) * sampleRate_, 1.0, maxDelay_);
        if (time_ < 0.0) time_ = timeTarget_;
        feedback_ = 0.98f * (float)params[kDelayFeedback] / 100.0f;
        width_ = (float)params[kDelayWidth] / 100.0f;
        const int tone = params[kDelayTone];
        for (OnePole &filter : tone_) {
            if (tone == 50) filter.SetBypass();
            else if (tone < 50) filter.Set(20000.0 * std::pow(300.0 / 20000.0, (50.0 - tone) / 50.0), false, sampleRate_);
            else filter.Set(20.0 * std::pow(4000.0 / 20.0, (tone - 50.0) / 50.0), true, sampleRate_);
        }
        hold_ = timeTarget_ / sampleRate_ + 0.3;
    }

    double HoldSeconds() const { return hold_; }

    // The analyzer (the EQ dialog open on this delay): the echoes before /
    // after the EQ; nullptr = not tapped.
    void SetTap(AnalyzerTap *tap) { tap_ = tap; }
    double EqLfoOctaves() const { return eq_.LfoOctaves(); }

    static float SoftLimit(float x) {
        const float a = std::fabs(x);
        return a <= 1.0f ? x : std::copysign(2.0f - 1.0f / a, x);
    }

    void Tick(float inL, float inR, float &outL, float &outR) {
        time_ += (timeTarget_ - time_) * glideCoeff_;
        float left = tone_[0].Process(lines_[0].Read(time_));
        float right = tone_[1].Process(lines_[1].Read(time_));
        if (tap_ != nullptr) tap_->Write(kAnalyzerTapIn, &left, &right, 1);
        if (eq_.Active()) {
            eq_.Process(&left, &right, 1);
            left = SoftLimit(left);
            right = SoftLimit(right);
        }
        if (tap_ != nullptr) tap_->Write(kAnalyzerTapOut, &left, &right, 1);
        lines_[0].Write(0.5f * (inL + inR) + feedback_ * right);
        lines_[1].Write(left);
        const float mid = 0.5f * (left + right), side = 0.5f * (left - right) * width_;
        outL = mid + side;
        outR = mid - side;
    }

private:
    double sampleRate_ = 44100.0;
    DelayLine lines_[2];
    OnePole tone_[2];
    StereoEq eq_;
    AnalyzerTap *tap_ = nullptr;
    double maxDelay_ = 1.0, time_ = -1.0, timeTarget_ = 1.0, glideCoeff_ = 0.001, hold_ = 0.5;
    float feedback_ = 0.0f, width_ = 1.0f;
};

// ---- FX C: PHASER ------------------------------------------------------------
// STAGES notches = 2 x STAGES identical first-order all-passes (2 / 4 / 8 / 12
// stages = 1 / 2 / 4 / 6 notches), coefficient from t = pi f / fs (unprewarped),
// feedback k = 0.99 x FEEDBACK / 100 from the chain's output into its input.
// Stage frequency = FREQ's centre (1271 Hz at 50, +-3.3 octaves) x 2^(sweep +
// spread offset): the sweep is a free-running triangle in octaves, +-DEPTH
// (0.02625 octaves per ctl1 unit, ctl1 = 1.27 x DEPTH) at RATE (0.6418 Hz x
// 2^((ctl2 - 64) / 12.9), ctl2 = 1.27 x RATE); SPREAD spaces the notch pairs
// over up to 2 octaves. The RETURN is the WET chain only: the notches form
// where it meets the pad's dry signal in the track sum, so the SEND level is
// the phaser's mix. Coefficients every 8 samples.
class Phaser {
public:
    static constexpr int kMaxStages = 6;
    static constexpr int kControlInterval = 8;

    void Prepare(double sampleRate) {
        sampleRate_ = sampleRate > 0.0 ? sampleRate : 44100.0;
        Clear();
    }

    void Clear() {
        for (auto &channel : state_) {
            for (float &s : channel) s = 0.0f;
        }
        feedbackState_[0] = feedbackState_[1] = 0.0f;
        countdown_ = 0;
    }

    static double CentreHz(int freq) { return 1271.0 * std::exp2((double)(freq - 50) / 50.0 * 3.3); }
    static double RateHz(int rate) { return 0.6418 * std::exp2((1.27 * (double)rate - 64.0) / 12.9); }
    static double DepthOctaves(int depth) { return 0.02625 * 1.27 * (double)depth; }

    void Set(const int *params) {
        stages_ = ClampInt(params[kPhaserStages], 1, kMaxStages);
        centreOctave_ = std::log2(CentreHz(params[kPhaserFreq]));
        feedback_ = (float)(0.99 * (double)params[kPhaserFeedback] / 100.0);
        spread_ = 2.0 * (double)params[kPhaserSpread] / 100.0;
        depth_ = DepthOctaves(params[kPhaserDepth]);
        lfoIncrement_ = RateHz(params[kPhaserRate]) / sampleRate_;
    }

    double HoldSeconds() const { return 0.5; }

    void Tick(float inL, float inR, float &outL, float &outR) {
        if (countdown_ <= 0) UpdateCoefficients();
        --countdown_;
        lfoPhase_ += lfoIncrement_;
        if (lfoPhase_ >= 1.0) lfoPhase_ -= std::floor(lfoPhase_);
        const float in[2] = {inL, inR};
        float out[2];
        for (int ch = 0; ch < 2; ++ch) {
            float y = in[ch] + feedback_ * feedbackState_[ch];
            float *state = state_[ch];
            for (int stage = 0; stage < stages_; ++stage) {
                const float a = coeff_[stage];
                for (int k = 0; k < 2; ++k) {
                    float &s = state[stage * 2 + k];
                    const float o = a * y + s;
                    s = y - a * o;
                    y = o;
                }
            }
            feedbackState_[ch] = y;
            out[ch] = y;
        }
        outL = out[0];
        outR = out[1];
    }

private:
    void UpdateCoefficients() {
        countdown_ = kControlInterval;
        const double triangle = 1.0 - 4.0 * std::fabs(lfoPhase_ - 0.5); // -1 at the phase origin
        const double sweep = centreOctave_ + depth_ * triangle;
        for (int stage = 0; stage < stages_; ++stage) {
            const double offset = stages_ > 1 ? spread_ * ((double)stage / (double)(stages_ - 1) - 0.5) : 0.0;
            const double hz = std::clamp(std::exp2(sweep + offset), 20.0, 0.45 * sampleRate_);
            const double t = kPi * hz / sampleRate_;
            coeff_[stage] = (float)((t - 1.0) / (t + 1.0));
        }
    }

    double sampleRate_ = 44100.0;
    int stages_ = 4;
    double centreOctave_ = 10.3, spread_ = 0.0, depth_ = 1.0;
    double lfoPhase_ = 0.0, lfoIncrement_ = 0.0;
    float feedback_ = 0.0f;
    float coeff_[kMaxStages] = {};
    float state_[2][kMaxStages * 2] = {};
    float feedbackState_[2] = {};
    int countdown_ = 0;
};

} // namespace fx

// ---- the bank -------------------------------------------------------------------

class KitFx {
public:
    void Prepare(double sampleRate) {
        sampleRate_ = sampleRate > 0.0 ? sampleRate : 44100.0;
        reverb_.Prepare(sampleRate_);
        spring_.Prepare(sampleRate_);
        delay_.Prepare(sampleRate_);
        phaser_.Prepare(sampleRate_);
        gainCoeff_ = (float)fx::SmoothCoeff(0.005, sampleRate_);
        typeCoeff_ = (float)fx::SmoothCoeff(0.01, sampleRate_);
        Reset();
    }

    // Silence now (host reset): lines cleared, every FX asleep.
    void Reset() {
        ClearReverb();
        delay_.Clear();
        phaser_.Clear();
        for (int f = 0; f < kFxCount; ++f) {
            asleep_[f] = true;
            quietFrames_[f] = 0;
            previous_[f][0] = previous_[f][1] = 0.0f;
        }
    }

    bool Awake() const { return !asleep_[0] || !asleep_[1] || !asleep_[2]; }

    // The analyzer on the delay's FEEDBACK EQ (this block; nullptr = off).
    void SetDelayEqTap(AnalyzerTap *tap) { delay_.SetTap(tap); }
    double DelayEqLfoOctaves() const { return delay_.EqLfoOctaves(); }
    bool Asleep(int f) const { return f < 0 || f >= kFxCount || asleep_[f]; }

    // Per block: the kit's FX (sanitized) and the host tempo (DELAY SYNC).
    void SetConfig(const KitFxConfig &config, double tempo) {
        reverb_.Set(config.params[kFxReverb]);
        spring_.Set(config.params[kFxReverb]);
        springTarget_ = config.params[kFxReverb][kReverbType] == kReverbTypeSpring ? 1.0f : 0.0f;
        delay_.Set(config.params[kFxDelay], tempo, config.delayEq);
        phaser_.Set(config.params[kFxPhaser]);
        for (int f = 0; f < kFxCount; ++f) {
            returnTarget_[f] = config.params[f][kFxParamMute] != 0 ? 0.0f : (float)FxLevelGain(config.params[f][kFxParamLevel]);
            for (int t = 0; t < kFxCount; ++t) {
                crossTarget_[f][t] = t == f ? 0.0f : (float)config.params[f][kFxParamSendTo + t] / 100.0f;
            }
        }
    }

    // `sendL[f]` / `sendR[f]` = FX f's input this block (nullptr = silent);
    // the returns are ADDED into outL / outR.
    void Process(float *const *sendL, float *const *sendR, float *outL, float *outR, int frames) {
        if (frames <= 0) return;
        bool fed[kFxCount] = {};
        bool run[kFxCount] = {};
        for (int f = 0; f < kFxCount; ++f) {
            if (sendL[f] != nullptr) {
                for (int i = 0; i < frames && !fed[f]; ++i) fed[f] = sendL[f][i] != 0.0f || sendR[f][i] != 0.0f;
            }
            run[f] = !asleep_[f] || fed[f];
        }
        // A running FX wakes the ones it sends into.
        for (int pass = 0; pass < 2; ++pass) {
            for (int f = 0; f < kFxCount; ++f) {
                if (!run[f]) continue;
                for (int t = 0; t < kFxCount; ++t) {
                    if (t != f && (crossTarget_[f][t] > 0.0f || cross_[f][t] > 0.0f)) run[t] = true;
                }
            }
        }
        if (!run[0] && !run[1] && !run[2]) return;
        for (int f = 0; f < kFxCount; ++f) {
            if (run[f] && asleep_[f]) {
                asleep_[f] = false;
                if (f == kFxReverb) springMix_ = springTarget_; // from silence: no crossfade
                quietFrames_[f] = 0;
                previous_[f][0] = previous_[f][1] = 0.0f;
            }
        }
        float inPeak[kFxCount] = {}, outPeak[kFxCount] = {};
        for (int i = 0; i < frames; ++i) {
            float current[kFxCount][2] = {};
            for (int f = 0; f < kFxCount; ++f) {
                returns_[f] += (returnTarget_[f] - returns_[f]) * gainCoeff_;
                for (int t = 0; t < kFxCount; ++t) cross_[f][t] += (crossTarget_[f][t] - cross_[f][t]) * gainCoeff_;
            }
            for (int f = 0; f < kFxCount; ++f) {
                if (!run[f]) continue;
                float l = sendL[f] != nullptr ? sendL[f][i] : 0.0f;
                float r = sendR[f] != nullptr ? sendR[f][i] : 0.0f;
                for (int s = 0; s < kFxCount; ++s) {
                    if (s == f || !run[s]) continue;
                    const float g = cross_[s][f];
                    if (g == 0.0f) continue;
                    const float *source = s < f ? current[s] : previous_[s];
                    l += g * source[0];
                    r += g * source[1];
                }
                l = std::clamp(l, -fx::kFxInputLimit, fx::kFxInputLimit);
                r = std::clamp(r, -fx::kFxInputLimit, fx::kFxInputLimit);
                inPeak[f] = std::max(inPeak[f], std::max(std::fabs(l), std::fabs(r)));
                float yl = 0.0f, yr = 0.0f;
                switch (f) {
                    case kFxReverb: TickReverb(l, r, yl, yr); break;
                    case kFxDelay: delay_.Tick(l, r, yl, yr); break;
                    default: phaser_.Tick(l, r, yl, yr); break;
                }
                current[f][0] = yl;
                current[f][1] = yr;
                outPeak[f] = std::max(outPeak[f], std::max(std::fabs(yl), std::fabs(yr)));
                outL[i] += returns_[f] * yl;
                outR[i] += returns_[f] * yr;
            }
            for (int f = 0; f < kFxCount; ++f) {
                previous_[f][0] = current[f][0];
                previous_[f][1] = current[f][1];
            }
        }
        for (int f = 0; f < kFxCount; ++f) {
            if (!run[f]) continue;
            // A NaN / runaway (it cannot pass the input clamp, but a state
            // can still blow up): that FX starts over.
            if (!(outPeak[f] < 1.0e6f)) {
                ClearFx(f);
                continue;
            }
            if (inPeak[f] < fx::kFxSleepPeak && outPeak[f] < fx::kFxSleepPeak) {
                quietFrames_[f] += frames;
                if ((double)quietFrames_[f] >= HoldSeconds(f) * sampleRate_) {
                    asleep_[f] = true;
                    previous_[f][0] = previous_[f][1] = 0.0f;
                }
            } else {
                quietFrames_[f] = 0;
            }
        }
    }

private:
    // TYPE: the plate and the spring crossfade (10 ms) on a switch; the one
    // fading in starts from silence, the one at rest does not run.
    void TickReverb(float l, float r, float &outL, float &outR) {
        if (springMix_ != springTarget_) {
            springMix_ += (springTarget_ - springMix_) * typeCoeff_;
            if (std::fabs(springTarget_ - springMix_) < 1.0e-4f) springMix_ = springTarget_;
        }
        float pl = 0.0f, pr = 0.0f, sl = 0.0f, sr = 0.0f;
        if (springMix_ < 1.0f) {
            if (!plateRunning_) reverb_.Clear();
            plateRunning_ = true;
            reverb_.Tick(l, r, pl, pr);
        } else {
            plateRunning_ = false;
        }
        if (springMix_ > 0.0f) {
            if (!springRunning_) spring_.Clear();
            springRunning_ = true;
            spring_.Tick(l, r, sl, sr);
        } else {
            springRunning_ = false;
        }
        outL = pl + (sl - pl) * springMix_;
        outR = pr + (sr - pr) * springMix_;
    }

    void ClearReverb() {
        reverb_.Clear();
        spring_.Clear();
        springMix_ = springTarget_;
        plateRunning_ = springMix_ < 1.0f;
        springRunning_ = springMix_ > 0.0f;
    }

    double HoldSeconds(int f) const {
        switch (f) {
            case kFxReverb: return std::max(reverb_.HoldSeconds(), spring_.HoldSeconds());
            case kFxDelay: return delay_.HoldSeconds();
            default: return phaser_.HoldSeconds();
        }
    }

    void ClearFx(int f) {
        switch (f) {
            case kFxReverb: ClearReverb(); break;
            case kFxDelay: delay_.Clear(); break;
            default: phaser_.Clear(); break;
        }
        asleep_[f] = true;
        quietFrames_[f] = 0;
        previous_[f][0] = previous_[f][1] = 0.0f;
    }

    double sampleRate_ = 44100.0;
    fx::PlateReverb reverb_;
    fx::SpringReverb spring_;
    float springMix_ = 0.0f, springTarget_ = 0.0f, typeCoeff_ = 0.01f;
    bool plateRunning_ = true, springRunning_ = false;
    fx::PingPongDelay delay_;
    fx::Phaser phaser_;
    bool asleep_[kFxCount] = {true, true, true};
    int quietFrames_[kFxCount] = {};
    float previous_[kFxCount][2] = {};
    float returns_[kFxCount] = {};
    float returnTarget_[kFxCount] = {};
    float cross_[kFxCount][kFxCount] = {};
    float crossTarget_[kFxCount][kFxCount] = {};
    float gainCoeff_ = 0.01f;
};

} // namespace sampler
} // namespace oxo
