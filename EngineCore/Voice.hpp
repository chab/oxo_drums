#pragma once

// One playing voice: playhead + pitch LFO + filter chain + amp envelope +
// stereo gains over a mono or interleaved-stereo sample buffer.
// Interpolation is a property of the sample MODE:
//   HIFI  = cubic Hermite (4-point)
//   LOFI  = nearest-neighbor (S612 grit)
// Signal path per channel: read -> HPF -> gain/drive -> LPF -> env ->
// pan/level. The engine pushes filter/LFO params AND the play region every
// render block (live knob and slider sweeps act on ringing voices).
//
// A voice ends when its one-shot playhead runs out OR its envelope finishes
// after Release(). The adapter/pool is told via Active() turning false.

#include <cmath>

#include "AmpEnvelope.hpp"
#include "InlineHint.hpp"
#include "VoiceFilter.hpp"
#include "VoiceLfo.hpp"
#include "VoicePlayhead.hpp"

namespace oxo {
namespace sampler {

// Portamento glide state advances once per N samples (like the LPF modulation
// interval): the decay is an exp2 per update, not per sample.
inline constexpr int kGlideUpdateIntervalSamples = 16;
// Below this the glide is over: 1/100 semitone is far under audibility, and
// stopping keeps the multiplier exactly 1 afterwards.
inline constexpr double kGlideDoneSemitones = 0.01;

enum InterpolationMode : int {
    kInterpNearest = 0, // LOFI
    kInterpHermite = 1, // HIFI cubic 4-point
};

// Adapter-owned view of a loaded sample. Interleaved if channels == 2.
// `length` is the FRAME count. `sampleRate` is the FILE's rate.
struct SampleData {
    const float *samples = nullptr;
    int length = 0;
    int channels = 1; // 1 or 2
    double sampleRate = 0.0;
    int interpolation = kInterpHermite;

    SampleData() = default;
    SampleData(const float *s, int n, double rate)
        : samples(s), length(n), channels(1), sampleRate(rate), interpolation(kInterpNearest) {}
};

class Voice {
public:
    void Start(const SampleData &sample, const PlayRegion &region, int loopMode,
               double increment, double startPos,
               double attackSamples, double releaseSamples,
               float inputGain, float gainL, float gainR) {
        Start(sample, region, loopMode, increment, startPos,
              attackSamples, 0.0, 1.0, releaseSamples, inputGain, gainL, gainR);
    }

    void Start(const SampleData &sample, const PlayRegion &region, int loopMode,
               double increment, double startPos,
               double attackSamples, double decaySamples, double sustainLevel,
               double releaseSamples,
               float inputGain, float gainL, float gainR) {
        mSample = sample;
        mInputGain = inputGain;
        // Applied and target gains start equal: the attack envelope owns the
        // note-on transient, smoothing only shapes later gain CHANGES.
        mGainL = gainL;
        mGainR = gainR;
        mTargetGainL = gainL;
        mTargetGainR = gainR;
        mGainSmoothK = 1.0f;
        mHead.Start(region, loopMode, increment, startPos);
        mWaveOffsetFrames = 0.0;
        // ONE-SHOT: the amp ADSR is flat at 1 (the playhead ends the voice).
        if (mOneShot) mEnv.Start(0.0, 0.0, 1.0, releaseSamples);
        else mEnv.Start(attackSamples, decaySamples, sustainLevel, releaseSamples);
        mEnv2 = AmpEnvelope(); // silent until StartFilterEnv
        mFilter[0].Reset();
        mFilter[1].Reset();
        mLfo.Start();
        mGlideSemitones = 0.0;
        mGlideRatio = 1.0;
        mGlideDecay = 0.0;
        mGlideCounter = 0;
        mFading = false;
        mActive = mHead.Active() && mSample.samples != nullptr && mSample.length > 0;
    }

    // MONO retrigger tail: this voice is a copy of the note being cut and
    // only has to get out of the way — a short release from the CURRENT
    // level (pitch, playhead, filter state all kept, so nothing steps). The
    // engine stops pushing the RELEASE knob to a fading voice.
    void BeginFade(double fadeSamples) {
        mEnv.BeginFade(fadeSamples);
        mFading = true;
    }
    bool Fading() const { return mFading; }

    // The engine swapped this sample's memory for audio of the SAME format
    // (SamplerEngine::ReplaceSlotSampleAudio): play on from the new one.
    void RebindSample(const float *from, const SampleData &to) {
        if (mSample.samples == from) mSample = to;
    }

    // Portamento (MONO legato): retune the RUNNING voice — sample position,
    // envelope and filter state are all kept — and glide there from whatever
    // pitch is sounding right now. The offset is tracked in SEMITONES and
    // decayed by a one-pole, i.e. an RC lag on the pitch "CV" like an SH-101,
    // so the glide takes the same time whatever the interval. decayPerUpdate
    // of 0 (portamento off) lands on the new pitch immediately.
    void GlideToIncrement(double increment, double decayPerUpdate) {
        if (increment <= 0.0) return;
        const double sounding = mHead.Increment() * mGlideRatio;
        mHead.SetIncrement(increment);
        mGlideCounter = 0;
        mGlideDecay = decayPerUpdate;
        if (decayPerUpdate <= 0.0 || sounding <= 0.0) {
            mGlideSemitones = 0.0;
            mGlideRatio = 1.0;
            return;
        }
        mGlideRatio = sounding / increment;
        mGlideSemitones = 12.0 * std::log2(mGlideRatio);
    }

    bool Gliding() const { return mGlideSemitones != 0.0; }
    // Sounding pitch minus the target, in semitones (0 once the glide is
    // over): KEY > LPF follows it so the cutoff slews with the pitch, one
    // "keyboard CV" through one portamento lag like the SH-101.
    double GlideSemitones() const { return mGlideSemitones; }

    // ENV2, the filter's own ADSR: started right after Start (same note-on),
    // released with the amp envelope, SUSTAIN / RELEASE live like the amp's.
    // It never ends the voice (the amp envelope and the playhead do).
    void StartFilterEnv(double attackSamples, double decaySamples, double sustainLevel,
                        double releaseSamples) {
        mEnv2.Start(attackSamples, decaySamples, sustainLevel, releaseSamples);
    }

    // ONE-SHOT (SlotConfig.oneShot; set before Start, refreshed per block so
    // the label acts on ringing voices): note-off is ignored, the hit plays
    // to its end — unless the pad LOOPS, then it stops on a short fixed fade
    // (`loopReleaseSamples`). ENV2 is never released: it runs A-D-S over
    // the hit and dies with the voice.
    void SetOneShot(bool oneShot, double loopReleaseSamples) {
        mOneShot = oneShot;
        mOneShotLoopReleaseSamples = loopReleaseSamples;
    }
    bool OneShot() const { return mOneShot; }

    void Release() {
        if (mOneShot) {
            if (mHead.LoopUsable()) BeginFade(mOneShotLoopReleaseSamples);
            return;
        }
        mEnv.Release();
        mEnv2.Release();
    }
    void SetReleaseSamples(double releaseSamples) { if (!mOneShot) mEnv.SetReleaseSamples(releaseSamples); }
    void SetSustainLevel(double level, double slewSamples) { if (!mOneShot) mEnv.SetSustainLevel(level, slewSamples); }
    void SetFilterEnvReleaseSamples(double releaseSamples) { mEnv2.SetReleaseSamples(releaseSamples); }
    void SetFilterEnvSustainLevel(double level, double slewSamples) { mEnv2.SetSustainLevel(level, slewSamples); }

    // Immediate stop (all-notes-off / config teardown).
    void Kill() { mActive = false; }

    bool Active() const { return mActive; }
    // Current read position in the sample file (UI playheads): the head plus
    // the LFO POS wave offset of the last read, so the playhead is SEEN
    // scanning the table even though the head itself never leaves its wave.
    double PlayheadPosition() const { return mHead.Position() + mWaveOffsetFrames; }

    // Called by the engine before each RenderAdd; cheap when nothing changed.
    void SetFilterParams(const VoiceFilterParams &params) {
        mFilter[0].SetParams(params);
        mFilter[1].SetParams(params);
    }
    // ENV amount (0..100 knob units) and the envelope it scales
    // (kFilterEnvSource*): AMP = the amp ADSR, ENV2 = the filter's own,
    // ENV2 inverted = the same ADSR pulling the cutoff DOWN.
    void SetLpfEnvAmount(double amountKnob, int source = kFilterEnvSourceAmp) {
        mLpfEnvFromEnv2 = source != kFilterEnvSourceAmp;
        mLpfEnvAmount = source == kFilterEnvSourceEnv2Inverted ? -amountKnob : amountKnob;
    }
    // KEY > LPF: offset for the TARGET key in knob units, plus the knob units
    // one semitone is worth so a portamento glide moves the cutoff with the
    // sounding pitch (refreshed at the glide rate, not just per block).
    void SetLpfKeyOffset(double targetOffsetKnob, double knobUnitsPerSemitone = 0.0) {
        mLpfKeyTargetKnob = targetOffsetKnob;
        mLpfKeyUnitsPerSemitone = knobUnitsPerSemitone;
        PushLpfKeyOffset();
    }
    float EnvLevel() const { return mEnv.Level(); }
    double LpfEffectiveKnob() const { return mFilter[0].LpfEffectiveKnob(); }
    void SetLfoParams(const VoiceLfoParams &params) { mLfo.SetParams(params); }
    void SetRegion(const PlayRegion &region, int loopMode) { mHead.SetRegion(region, loopMode); }
    // ROUND-ROBIN: which of the slot's sample layers this voice reads (set
    // before Start; copied along with the voice on a tail hand-over). The
    // engine resolves the play region against THAT layer's length and the UI
    // filters playheads by it.
    void SetLayer(int layer) { mLayer = layer; }
    int Layer() const { return mLayer; }
    // Wave grid the trim sits on (LFO POS target): cycle in frames (0 = no
    // grid, target inert), the wave the trim is on and the file's wave count.
    void SetWaveGrid(int cycleFrames, int waveIndex, int waveCount) {
        mWaveCycle = cycleFrames > 0 && waveCount > 1 ? cycleFrames : 0;
        mWaveIndex = waveIndex;
        mWaveCount = waveCount;
    }
    // Pitch-bend wheel as a rate multiplier, pushed every render block like the
    // filter/LFO params so the wheel bends ringing voices.
    void SetPitchBendRatio(double ratio) { mPitchBendRatio = ratio > 0.0 ? ratio : 1.0; }
    // Gains are smoothed toward the target with a per-sample one-pole
    // (smoothK = 1 -> instant). A LEVEL/PAN jump — mapped-CC gate sequences,
    // UI knob drags — would otherwise step the gain mid-waveform and click.
    void SetOutputGains(float gainL, float gainR, float smoothK = 1.0f) {
        mTargetGainL = gainL;
        mTargetGainR = gainR;
        mGainSmoothK = smoothK;
    }

    // Static wavetable POSITION offset (-1..1), summed with the LFO's
    // per-frame position. Unused by Oxo Drums (its POSITION lane is a SLICE,
    // below); kept for the wave-blend read path.
    void SetPositionOffsetBipolar(double bipolar) { mPositionOffsetBipolar = bipolar; }
    // SLICE (Oxo Drums' sequencer POSITION lane): the 1-based wave of the
    // single-cycle grid this voice plays, CAPTURED at note-on so a ringing
    // hit keeps its slice when the next step lands. 0 = the trim's own wave.
    // The engine resolves the voice's region from it every block.
    void SetSlice(int slice) { mSlice = slice > 0 ? slice : 0; }
    int Slice() const { return mSlice; }

    // ADDS into outL/outR. When externalLfoFrames is non-null, those frames
    // drive modulation instead of this voice's internal LFO output;
    // `externalLfoNeutral` = they are all the neutral frame (so a null
    // pointer + externalLfoNeutral=true skips building the FREE-LFO buffer).
    void RenderAdd(float *outL, float *outR, int frames,
                   const VoiceLfoFrame *externalLfoFrames = nullptr, bool externalLfoNeutral = false) {
        if (!mActive) return;
        const bool monoSample = mSample.channels < 2;
        const bool lfoNeutral = externalLfoFrames != nullptr
            ? externalLfoNeutral
            : (externalLfoNeutral || mLfo.Neutral());
        const bool noWaveOffset = mPositionOffsetBipolar == 0.0 || mWaveCycle <= 0;
        if (lfoNeutral && !Gliding() && noWaveOffset) {
            const bool advanceInternalLfo = externalLfoFrames == nullptr && !externalLfoNeutral;
            const bool filterTransparent = mFilter[0].Transparent() &&
                (monoSample || mFilterMonoShortcut || mFilter[1].Transparent());
            if (!monoSample && mFilterMonoShortcut) {
                mFilter[1] = mFilter[0];
                mFilterMonoShortcut = false;
            } else if (monoSample) {
                mFilterMonoShortcut = true;
            }
            if (filterTransparent) {
                if (monoSample) RenderNeutralBlock<true, false>(outL, outR, frames, advanceInternalLfo);
                else RenderNeutralBlock<false, false>(outL, outR, frames, advanceInternalLfo);
                return;
            }
            if (monoSample) RenderNeutralBlock<true, true>(outL, outR, frames, advanceInternalLfo);
            else RenderNeutralBlock<false, true>(outL, outR, frames, advanceInternalLfo);
            return;
        }
        const bool filterTransparent = mFilter[0].Transparent() &&
            (monoSample || mFilterMonoShortcut || mFilter[1].Transparent());
        if (!monoSample && mFilterMonoShortcut) {
            mFilter[1] = mFilter[0];
            mFilterMonoShortcut = false;
        } else if (monoSample) {
            mFilterMonoShortcut = true;
        }
        const bool directLpf = !filterTransparent &&
            mFilter[0].DirectLpfReady() && (monoSample || mFilter[1].DirectLpfReady());
        for (int frame = 0; frame < frames; ++frame) {
            if (!mHead.Active() || mEnv.Done()) {
                mActive = false;
                return;
            }
            const VoiceLfoFrame lfo = externalLfoFrames != nullptr
                ? externalLfoFrames[frame]
                : (externalLfoNeutral ? VoiceLfoFrame() : mLfo.NextFrame());
            const PlayheadTaps taps = mHead.Taps(lfo.phaseDistortionBipolar);
            float left = 0.0f, right = 0.0f;
            ReadWaveBlend(taps, lfo.positionBipolar + mPositionOffsetBipolar, left, right);
            if (!filterTransparent) {
                const double envOffset = mLpfEnvAmount *
                    (double)(mLpfEnvFromEnv2 ? mEnv2.Level() : mEnv.Level());
                mEnv2.Next();
                mFilter[0].SetLpfModulationOffset(lfo.lpfBipolar * 100.0);
                mFilter[0].SetLpfEnvOffset(envOffset);
                if (!monoSample) {
                    mFilter[1].SetLpfModulationOffset(lfo.lpfBipolar * 100.0);
                    mFilter[1].SetLpfEnvOffset(envOffset);
                }
                left *= mInputGain;
                right *= mInputGain;
                if (monoSample) {
                    left = directLpf ? mFilter[0].ProcessDirectLpf(left) : mFilter[0].Process(left);
                    right = left;
                } else if (directLpf) {
                    VoiceFilterChain::ProcessDirectLpfStereo(mFilter[0], mFilter[1], left, right);
                } else {
                    left = mFilter[0].Process(left);
                    right = mFilter[1].Process(right);
                }
            } else {
                mEnv2.Next();
                left *= mInputGain;
                right = monoSample ? left : (right * mInputGain);
            }
            const float env = mEnv.Next();
            left *= env;
            right *= env;
            mGainL += mGainSmoothK * (mTargetGainL - mGainL);
            mGainR += mGainSmoothK * (mTargetGainR - mGainR);
            outL[frame] += left * mGainL;
            outR[frame] += right * mGainR;
            mHead.Advance(lfo.pitchScale * mGlideRatio * mPitchBendRatio);
            AdvanceGlide();
        }
    }

private:
    static OXO_ALWAYS_INLINE float Hermite4(const float *s, int i1, float t) {
        const float x0 = s[i1 - 1];
        const float x1 = s[i1];
        const float x2 = s[i1 + 1];
        const float x3 = s[i1 + 2];
        const float c1 = 0.5f * (x2 - x0);
        const float c2 = x0 - 2.5f * x1 + 2.0f * x2 - 0.5f * x3;
        const float c3 = 1.5f * (x1 - x2) + 0.5f * (x3 - x0);
        return ((c3 * t + c2) * t + c1) * t + x1;
    }

    static OXO_ALWAYS_INLINE void Hermite4Stereo(const float *s, int i1, float t,
                                                 float &left, float &right) {
        const float *p = s + i1 * 2;
        const float l0 = p[-2], r0 = p[-1];
        const float l1 = p[0],  r1 = p[1];
        const float l2 = p[2],  r2 = p[3];
        const float l3 = p[4],  r3 = p[5];
        const float c1L = 0.5f * (l2 - l0);
        const float c2L = l0 - 2.5f * l1 + 2.0f * l2 - 0.5f * l3;
        const float c3L = 1.5f * (l1 - l2) + 0.5f * (l3 - l0);
        left = ((c3L * t + c2L) * t + c1L) * t + l1;
        const float c1R = 0.5f * (r2 - r0);
        const float c2R = r0 - 2.5f * r1 + 2.0f * r2 - 0.5f * r3;
        const float c3R = 1.5f * (r1 - r2) + 0.5f * (r3 - r0);
        right = ((c3R * t + c2R) * t + c1R) * t + r1;
    }

    template <bool Mono, bool FilterOn>
    void RenderNeutralBlock(float *outL, float *outR, int frames, bool advanceInternalLfo) {
        mWaveOffsetFrames = 0.0;
        if (FilterOn) {
            mFilter[0].SetLpfModulationOffset(0.0);
            if (!Mono) mFilter[1].SetLpfModulationOffset(0.0);
        }
        const bool directLpf = FilterOn && mFilter[0].DirectLpfReady() && (Mono || mFilter[1].DirectLpfReady());
        const double rateScale = mPitchBendRatio;
        const float inputGain = mInputGain;
        const float *samples = mSample.samples;
        const int sampleLength = mSample.length;
        const bool cubic = mSample.interpolation != kInterpNearest;
        const bool lpfEnvActive = FilterOn && mLpfEnvAmount != 0.0;
        const bool lpfEnvFromEnv2 = mLpfEnvFromEnv2;
        const double lpfEnvAmount = mLpfEnvAmount;
        if (FilterOn && !lpfEnvActive) {
            mFilter[0].SetLpfEnvOffset(0.0);
            if (!Mono) mFilter[1].SetLpfEnvOffset(0.0);
        }

        int frame = 0;
        while (frame < frames) {
            if (!mHead.Active() || mEnv.Done()) {
                mActive = false;
                return;
            }
            double step = 0.0;
            const int run = mHead.PlainInteriorRun(frames - frame, rateScale, sampleLength, step);
            if (run > 0) {
                double pos = mHead.Position();
                const int end = frame + run;
                float gL = mGainL, gR = mGainR;
                const float tL = mTargetGainL, tR = mTargetGainR, gK = mGainSmoothK;
                const bool gainSettled = (gL == tL && gR == tR);
                const bool env2Idle = mEnv2.Idle();
                const bool canFastInterior = !FilterOn && cubic && gainSettled;
                if (canFastInterior) {
                    if (!env2Idle) {
                        for (int k = frame; k < end; ++k) mEnv2.Next();
                    }
                    if (advanceInternalLfo) {
                        for (int k = frame; k < end; ++k) mLfo.Skip();
                    }
                    for (; frame < end; ++frame) {
                        if (mEnv.Done()) {
                            mHead.SetPosition(pos);
                            mActive = false;
                            return;
                        }
                        const int i1 = (int)pos;
                        const float t = (float)(pos - (double)i1);
                        const float env = mEnv.Next();
                        if (Mono) {
                            const float s = (Hermite4(samples, i1, t) * inputGain) * env;
                            outL[frame] += s * gL;
                            outR[frame] += s * gR;
                        } else {
                            float l, r;
                            Hermite4Stereo(samples, i1, t, l, r);
                            outL[frame] += ((l * inputGain) * env) * gL;
                            outR[frame] += ((r * inputGain) * env) * gR;
                        }
                        pos += step;
                    }
                } else {
                    for (; frame < end; ++frame) {
                        if (mEnv.Done()) {
                            mHead.SetPosition(pos);
                            mGainL = gL;
                            mGainR = gR;
                            mActive = false;
                            return;
                        }
                        if (advanceInternalLfo) mLfo.Skip();
                        const int i1 = (int)pos;
                        float left, right;
                        if (cubic) {
                            const float t = (float)(pos - (double)i1);
                            if (Mono) {
                                left = Hermite4(samples, i1, t);
                                right = left;
                            } else {
                                Hermite4Stereo(samples, i1, t, left, right);
                            }
                        } else {
                            if (Mono) {
                                left = samples[i1];
                                right = left;
                            } else {
                                left = samples[i1 * 2];
                                right = samples[i1 * 2 + 1];
                            }
                        }
                        if (FilterOn) {
                            if (lpfEnvActive) {
                                const double envOffset = lpfEnvAmount *
                                    (double)(lpfEnvFromEnv2 ? mEnv2.Level() : mEnv.Level());
                                mFilter[0].SetLpfEnvOffset(envOffset);
                                if (!Mono) mFilter[1].SetLpfEnvOffset(envOffset);
                            }
                            if (!env2Idle) mEnv2.Next();
                            left *= inputGain;
                            if (Mono) {
                                left = directLpf ? mFilter[0].ProcessDirectLpf(left) : mFilter[0].Process(left);
                                right = left;
                            } else {
                                right *= inputGain;
                                if (directLpf) {
                                    VoiceFilterChain::ProcessDirectLpfStereo(mFilter[0], mFilter[1], left, right);
                                } else {
                                    left = mFilter[0].Process(left);
                                    right = mFilter[1].Process(right);
                                }
                            }
                        } else {
                            if (!env2Idle) mEnv2.Next();
                            left *= inputGain;
                            right = Mono ? left : (right * inputGain);
                        }
                        const float env = mEnv.Next();
                        if (!gainSettled) {
                            gL += gK * (tL - gL);
                            gR += gK * (tR - gR);
                        }
                        outL[frame] += (left * env) * gL;
                        outR[frame] += (right * env) * gR;
                        pos += step;
                    }
                    mGainL = gL;
                    mGainR = gR;
                }
                mHead.SetPosition(pos);
                continue;
            }

            if (advanceInternalLfo) mLfo.Skip();
            const PlayheadTaps taps = mHead.Taps(0.0);
            float left = 0.0f, right = 0.0f;
            ReadTaps(taps, 0, left, right);
            if (FilterOn) {
                if (lpfEnvActive) {
                    const double envOffset = lpfEnvAmount *
                        (double)(lpfEnvFromEnv2 ? mEnv2.Level() : mEnv.Level());
                    mFilter[0].SetLpfEnvOffset(envOffset);
                    if (!Mono) mFilter[1].SetLpfEnvOffset(envOffset);
                }
                mEnv2.Next();
                left *= inputGain;
                if (Mono) {
                    left = directLpf ? mFilter[0].ProcessDirectLpf(left) : mFilter[0].Process(left);
                    right = left;
                } else {
                    right *= inputGain;
                    if (directLpf) {
                        VoiceFilterChain::ProcessDirectLpfStereo(mFilter[0], mFilter[1], left, right);
                    } else {
                        left = mFilter[0].Process(left);
                        right = mFilter[1].Process(right);
                    }
                }
            } else {
                mEnv2.Next();
                left *= inputGain;
                right = Mono ? left : (right * inputGain);
            }
            const float env = mEnv.Next();
            left *= env;
            right *= env;
            mGainL += mGainSmoothK * (mTargetGainL - mGainL);
            mGainR += mGainSmoothK * (mTargetGainR - mGainR);
            outL[frame] += left * mGainL;
            outR[frame] += right * mGainR;
            mHead.Advance(rateScale);
            ++frame;
        }
    }

    OXO_ALWAYS_INLINE void AdvanceGlide() {
        if (mGlideSemitones == 0.0) return;
        if (++mGlideCounter < kGlideUpdateIntervalSamples) return;
        mGlideCounter = 0;
        mGlideSemitones *= mGlideDecay;
        if (mGlideSemitones > -kGlideDoneSemitones && mGlideSemitones < kGlideDoneSemitones) {
            mGlideSemitones = 0.0;
            mGlideRatio = 1.0;
        } else {
            mGlideRatio = std::exp2(mGlideSemitones / 12.0);
        }
        if (mLpfKeyUnitsPerSemitone != 0.0) PushLpfKeyOffset();
    }

    void PushLpfKeyOffset() {
        const double offset = mLpfKeyTargetKnob + mLpfKeyUnitsPerSemitone * mGlideSemitones;
        mFilter[0].SetLpfKeyOffset(offset);
        mFilter[1].SetLpfKeyOffset(offset);
    }

    int ClampFrame(int index) const {
        if (index < 0) return 0;
        if (index >= mSample.length) return mSample.length - 1;
        return index;
    }

    float ChannelAt(int frame, int channel) const {
        const int ch = mSample.channels >= 2 ? channel : 0;
        return mSample.samples[ClampFrame(frame) * (mSample.channels >= 2 ? 2 : 1) + ch];
    }

    // Neighbour frame for the interpolator: inside a running forward loop the
    // index wraps around the loop seam (the loop is the whole signal there).
    static int WrapFrame(int index, const PlayheadTaps &wrap) {
        if (!wrap.wrapLoop) return index;
        const int len = wrap.wrapMax - wrap.wrapMin;
        if (index >= wrap.wrapMax) return index - len;
        if (index < wrap.wrapMin) return index + len;
        return index;
    }

    OXO_ALWAYS_INLINE float InterpolateChannel(double position, const PlayheadTaps &wrap, int channel) const {
        if (mSample.interpolation == kInterpNearest) {
            return ChannelAt((int)position, channel);
        }
        const int i1 = (int)position;
        const float t = (float)(position - (double)i1);
        const float x0 = ChannelAt(WrapFrame(i1 - 1, wrap), channel);
        const float x1 = ChannelAt(i1, channel);
        const float x2 = ChannelAt(WrapFrame(i1 + 1, wrap), channel);
        const float x3 = ChannelAt(WrapFrame(i1 + 2, wrap), channel);
        const float c1 = 0.5f * (x2 - x0);
        const float c2 = x0 - 2.5f * x1 + 2.0f * x2 - 0.5f * x3;
        const float c3 = 1.5f * (x1 - x2) + 0.5f * (x3 - x0);
        return ((c3 * t + c2) * t + c1) * t + x1;
    }

    OXO_ALWAYS_INLINE void ReadStereo(double position, const PlayheadTaps &wrap, float &left, float &right) const {
        if (mSample.interpolation != kInterpNearest) {
            const int i1 = (int)position;
            const bool safeInterior = i1 >= 1 && i1 + 2 < mSample.length &&
                (!wrap.wrapLoop || (i1 - 1 >= wrap.wrapMin && i1 + 2 < wrap.wrapMax));
            if (safeInterior) {
                const float t = (float)(position - (double)i1);
                if (mSample.channels < 2) {
                    left = Hermite4(mSample.samples, i1, t);
                    right = left;
                } else {
                    Hermite4Stereo(mSample.samples, i1, t, left, right);
                }
                return;
            }
        }
        left = InterpolateChannel(position, wrap, 0);
        right = mSample.channels >= 2 ? InterpolateChannel(position, wrap, 1) : left;
    }

    // Both playhead taps (A, and B across the seam) read `shiftFrames` away
    // from where the playhead says: the same moment of ANOTHER wave of the
    // grid when the shift is a whole number of cycles. The wrap bounds move
    // along, so the interpolator wraps at the shifted wave's own seam.
    OXO_ALWAYS_INLINE void ReadTaps(const PlayheadTaps &taps, int shiftFrames, float &left, float &right) const {
        PlayheadTaps shifted = taps;
        shifted.wrapMin += shiftFrames;
        shifted.wrapMax += shiftFrames;
        ReadStereo(taps.posA + shiftFrames, shifted, left, right);
        left *= (float)taps.gainA;
        right *= (float)taps.gainA;
        if (taps.hasB) {
            float leftB = 0.0f, rightB = 0.0f;
            ReadStereo(taps.posB + shiftFrames, PlayheadTaps(), leftB, rightB);
            left += leftB * (float)taps.gainB;
            right += rightB * (float)taps.gainB;
        }
    }

    // LFO POS target = wavetable position modulation, read-side only: the
    // playhead keeps its position inside the trim's wave, the read is taken
    // `offset` waves away (depth 100 = ±the whole wave range, clamped to the
    // file's waves) and blended LINEARLY between the two neighbouring waves
    // like a PPG / Serum table scan — continuous in the offset, so a sweep
    // never steps or clicks. offset 0 (depth 0, no grid) = the plain read.
    OXO_ALWAYS_INLINE void ReadWaveBlend(const PlayheadTaps &taps, double positionBipolar,
                       float &left, float &right) {
        if (positionBipolar == 0.0 || mWaveCycle <= 0) {
            mWaveOffsetFrames = 0.0;
            ReadTaps(taps, 0, left, right);
            return;
        }
        const double range = (double)(mWaveCount - 1);
        double offset = std::fmin(std::fmax(positionBipolar, -1.0), 1.0) * range;
        offset = std::fmin(std::fmax(offset, -(double)mWaveIndex), range - (double)mWaveIndex);
        mWaveOffsetFrames = offset * (double)mWaveCycle;
        const double lower = std::floor(offset);
        const float frac = (float)(offset - lower);
        ReadTaps(taps, (int)lower * mWaveCycle, left, right);
        if (frac <= 0.0f) return;
        float leftUp = 0.0f, rightUp = 0.0f;
        ReadTaps(taps, ((int)lower + 1) * mWaveCycle, leftUp, rightUp);
        left += (leftUp - left) * frac;
        right += (rightUp - right) * frac;
    }

    SampleData mSample;
    int mLayer = 0;
    VoicePlayhead mHead;
    VoiceLfo mLfo;
    VoiceFilterChain mFilter[2];
    bool mFilterMonoShortcut = false;
    AmpEnvelope mEnv;
    AmpEnvelope mEnv2;            // filter ENV2 (StartFilterEnv)
    float mInputGain = 1.0f;
    float mGainL = 1.0f;
    float mGainR = 1.0f;
    float mTargetGainL = 1.0f;
    float mTargetGainR = 1.0f;
    float mGainSmoothK = 1.0f;
    double mGlideSemitones = 0.0; // offset from the target pitch, 0 = arrived
    double mGlideRatio = 1.0;     // exp2(mGlideSemitones / 12), applied to the rate
    double mGlideDecay = 0.0;     // one-pole factor per glide update
    int mGlideCounter = 0;
    double mPitchBendRatio = 1.0; // wheel, refreshed per block by the engine
    double mLpfEnvAmount = 0.0;   // -100..100, envelope -> LPF (negative = -ENV2)
    bool mLpfEnvFromEnv2 = false; // ENV knob follows ENV2, not the amp ADSR
    double mLpfKeyTargetKnob = 0.0;     // KEY > LPF offset of the target key
    double mLpfKeyUnitsPerSemitone = 0.0; // KEY > LPF scale for the glide offset
    bool mFading = false;         // mono retrigger tail (see BeginFade)
    bool mOneShot = false;        // amp ADSR bypassed, note-off ignored (SetOneShot)
    double mOneShotLoopReleaseSamples = 0.0; // a looping one-shot's note-off fade
    int mWaveCycle = 0;           // wave grid for the LFO POS target (SetWaveGrid)
    int mWaveIndex = 0;
    int mWaveCount = 0;
    double mWaveOffsetFrames = 0.0; // last read's POS offset, for the UI playhead
    double mPositionOffsetBipolar = 0.0; // static wave-blend offset (SetPositionOffsetBipolar)
    int mSlice = 0;               // 1-based grid wave captured at note-on (SetSlice), 0 = trim's
    bool mActive = false;
};

} // namespace sampler
} // namespace oxo
