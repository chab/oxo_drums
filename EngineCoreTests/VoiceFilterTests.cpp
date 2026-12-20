#include "TestFramework.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "../EngineCore/EngineCore.hpp"

using namespace oxo::sampler;

namespace {

constexpr double kRate = 44100.0;

VoiceFilterParams MakeParams(int hpf, int gain, int lpf, int hpfReso = 0, int lpfReso = 0) {
    VoiceFilterParams params;
    params.hpf = hpf;
    params.gain = gain;
    params.lpf = lpf * kFilterFineScale; // tests speak knob units, the field is x10
    params.hpfReso = hpfReso;
    params.lpfReso = lpfReso;
    params.sampleRate = kRate;
    return params;
}

// Feeds a sine through the chain and returns output RMS over the second half
// (the first half settles the filter state), normalized to the input
// amplitude. Response tests use a SMALL amplitude: the ladder saturates and
// a unit sine would measure distortion, not the filter shape.
double SineRms(VoiceFilterChain &chain, double freqHz, int frames, double amplitude = 1.0) {
    double sumSq = 0.0;
    int counted = 0;
    for (int i = 0; i < frames; ++i) {
        const float in = (float)(amplitude *
                                 std::sin(2.0 * 3.141592653589793 * freqHz * (double)i / kRate));
        const float out = chain.Process(in);
        if (i >= frames / 2) {
            sumSq += (double)out * (double)out;
            ++counted;
        }
    }
    return std::sqrt(sumSq / (double)counted) / amplitude;
}

constexpr double kUnitSineRms = 0.70710678;
constexpr double kLinearAmp = 0.05;

} // namespace

// ---------------------------------------------------------------------------
// Knob mappings
// ---------------------------------------------------------------------------

OXO_TEST(FilterKnobToHzEndpoints) {
    OXO_EXPECT_NEAR(HpfKnobToHz(0), kHpfMinHz, 1e-9);
    OXO_EXPECT_NEAR(HpfKnobToHz(100), kHpfMaxHz, 1e-6);
    OXO_EXPECT_NEAR(LpfKnobToHz(0), kLpfMinHz, 1e-9);
    OXO_EXPECT_NEAR(LpfKnobToHz(100), kLpfMaxHz, 1e-6);
    // Exponential: midpoint = geometric mean of the ends.
    OXO_EXPECT_NEAR(LpfKnobToHz(50), std::sqrt(kLpfMinHz * kLpfMaxHz), 1e-6);
}

OXO_TEST(FilterGainKnobMapping) {
    OXO_EXPECT_NEAR(FilterGainKnobToAmp(0), 1.0, 1e-12);
    OXO_EXPECT_NEAR(FilterGainKnobToAmp(100), std::pow(10.0, kFilterGainMaxDb / 20.0), 1e-9);
    OXO_EXPECT_NEAR(FilterGainKnobToAmp(50), std::pow(10.0, kFilterGainMaxDb / 40.0), 1e-9);
}

OXO_TEST(ResonanceKnobToQMapping) {
    OXO_EXPECT_NEAR(ResonanceKnobToQ(0, kHpfStageQ1), kHpfStageQ1, 1e-12);
    OXO_EXPECT_NEAR(ResonanceKnobToQ(100, kHpfStageQ1), kResonanceMaxQ, 1e-9);
}

OXO_TEST(LadderFeedbackMappingAndTanh) {
    OXO_EXPECT_NEAR(LadderFeedbackForKnob(0), 0.0, 1e-12);
    OXO_EXPECT_NEAR(LadderFeedbackForKnob(100), kLadderFeedbackMax, 1e-12);
    OXO_EXPECT(kLadderFeedbackMax > 4.0); // RES 100 self-oscillates
    // Rational tanh: odd, |t(x)| <= |x|, within 2.5% of the real thing over
    // the working range, continuous at the clamp.
    for (double x = -3.0; x <= 3.0; x += 0.125) {
        const double t = LadderTanh((float)x);
        OXO_EXPECT_NEAR(t, std::tanh(x), 0.025);
        OXO_EXPECT(std::fabs(t) <= std::fabs(x) + 1e-6);
        OXO_EXPECT_NEAR(LadderTanh((float)-x), -t, 1e-6);
    }
    OXO_EXPECT_NEAR(LadderTanh(2.9999f), 1.0, 1e-3);
    OXO_EXPECT_EQ(LadderTanh(50.0f), 1.0f);
}

// ---------------------------------------------------------------------------
// Chain bypass / drive
// ---------------------------------------------------------------------------

OXO_TEST(FilterChainUnconfiguredOrBypassedIsExactPassthrough) {
    // No SetParams yet (bare Voice tests) or the diagnostics bypass: the raw
    // sample path, no clip either.
    VoiceFilterChain fresh;
    OXO_EXPECT_EQ(fresh.Process(42.0f), 42.0f);
    OXO_EXPECT_EQ(fresh.Process(-3.5f), -3.5f);
    VoiceFilterChain bypassed;
    VoiceFilterParams params = MakeParams(60, 60, 40, 0, 80);
    params.bypass = true;
    bypassed.SetParams(params);
    OXO_EXPECT_EQ(bypassed.Process(42.0f), 42.0f);
    OXO_EXPECT_EQ(bypassed.Process(-3.5f), -3.5f);
}

OXO_TEST(FilterChainDefaultIsWideOpenNotBypassed) {
    // LPF 100 = the ladder at kLpfMaxHz, always in the path: a DC step
    // climbs in (zero state at note start) and settles exactly (OTA steady
    // state), lows pass within a fraction of a dB, and RES still does
    // something up here.
    VoiceFilterChain chain;
    chain.SetParams(MakeParams(0, 0, 100));
    OXO_EXPECT(chain.Process(0.25f) < 0.25f);
    float out = 0.0f;
    for (int i = 0; i < 4096; ++i) out = chain.Process(0.25f);
    OXO_EXPECT_NEAR(out, 0.25f, 1e-4);
    chain.Reset();
    const double rms = SineRms(chain, 1000.0, 16384, kLinearAmp);
    OXO_EXPECT_NEAR(rms, kUnitSineRms, 0.01);
    VoiceFilterChain resonant;
    resonant.SetParams(MakeParams(0, 0, 100, 0, 100));
    double latePeak = 0.0;
    for (int i = 0; i < 8192; ++i) {
        const double mag = std::fabs((double)resonant.Process(i == 0 ? 0.01f : 0.0f));
        if (i >= 6000 && mag > latePeak) latePeak = mag;
    }
    OXO_EXPECT(latePeak > 0.05); // whistles at the top of the range too
}

OXO_TEST(FilterChainGainBoostsWithoutFilters) {
    VoiceFilterChain chain;
    chain.SetParams(MakeParams(0, 50, 100));
    const float expected = (float)(0.1 * FilterGainKnobToAmp(50));
    float out = 0.0f;
    for (int i = 0; i < 4096; ++i) out = chain.Process(0.1f);
    OXO_EXPECT_NEAR(out, expected, 1e-4);
}

OXO_TEST(FilterChainDriveHardClips) {
    VoiceFilterChain chain;
    chain.SetParams(MakeParams(0, 100, 100)); // +24 dB
    float out = 0.0f;
    for (int i = 0; i < 4096; ++i) out = chain.Process(0.5f);
    OXO_EXPECT_NEAR(out, 1.0f, 1e-4);
    for (int i = 0; i < 4096; ++i) out = chain.Process(-0.5f);
    OXO_EXPECT_NEAR(out, -1.0f, 1e-4);
    // Below the clip point the boost is linear.
    const float expected = (float)(0.01 * FilterGainKnobToAmp(100));
    for (int i = 0; i < 4096; ++i) out = chain.Process(0.01f);
    OXO_EXPECT_NEAR(out, expected, 1e-4);
}

// ---------------------------------------------------------------------------
// Frequency response
// ---------------------------------------------------------------------------

OXO_TEST(HpfBlocksDcAndPassesHighs) {
    VoiceFilterChain chain;
    chain.SetParams(MakeParams(50, 0, 100)); // ~400 Hz cutoff
    // DC decays away.
    float out = 0.0f;
    for (int i = 0; i < 8192; ++i) out = chain.Process(1.0f);
    OXO_EXPECT(std::fabs(out) < 0.01f);
    // Well above cutoff (and well under the open LPF) passes ~unchanged.
    chain.Reset();
    const double rms = SineRms(chain, 2000.0, 8192, kLinearAmp);
    OXO_EXPECT_NEAR(rms, kUnitSineRms, 0.03);
}

OXO_TEST(HpfSlopeIs24DbPerOctave) {
    VoiceFilterChain chain;
    const double cutoff = HpfKnobToHz(50);
    chain.SetParams(MakeParams(50, 0, 100));
    // One octave below cutoff: 4th-order Butterworth ~= -24 dB.
    const double rms = SineRms(chain, cutoff / 2.0, 16384);
    const double db = 20.0 * std::log10(rms / kUnitSineRms);
    OXO_EXPECT(db < -20.0);
    OXO_EXPECT(db > -28.0);
}

OXO_TEST(LpfPassesDcAndLows) {
    VoiceFilterChain chain;
    chain.SetParams(MakeParams(0, 0, 65)); // ~1789 Hz cutoff
    // DC gain is 1 (an OTA one-pole's steady state has zero difference, so
    // the tanh cannot bend it).
    float out = 0.0f;
    for (int i = 0; i < 8192; ++i) out = chain.Process(1.0f);
    OXO_EXPECT_NEAR(out, 1.0f, 0.01);
    // Well below cutoff passes ~unchanged.
    chain.Reset();
    const double rms = SineRms(chain, 100.0, 16384, kLinearAmp);
    OXO_EXPECT_NEAR(rms, kUnitSineRms, 0.02);
}

OXO_TEST(LpfSlopeIs24DbPerOctave) {
    VoiceFilterChain chain;
    const double cutoff = LpfKnobToHz(50);
    chain.SetParams(MakeParams(0, 0, 50));
    // One octave above cutoff: four coincident poles = (1/sqrt 5)^4 ~= -28 dB
    // (a 36 dB/oct Butterworth would reach ~-36 dB, a 12 dB/oct ~-12 dB).
    const double rms = SineRms(chain, cutoff * 2.0, 16384, kLinearAmp);
    const double db = 20.0 * std::log10(rms / kUnitSineRms);
    OXO_EXPECT(db < -25.0);
    OXO_EXPECT(db > -31.0);
    // At the cutoff itself: the SH-101 knee, 4 x -3 dB.
    chain.Reset();
    const double cutRms = SineRms(chain, cutoff, 16384, kLinearAmp);
    const double cutDb = 20.0 * std::log10(cutRms / kUnitSineRms);
    OXO_EXPECT(cutDb < -10.0);
    OXO_EXPECT(cutDb > -14.0);
}

OXO_TEST(LpfSlopeTapsEarlierStages) {
    // 18 / 12 dB take the output from stage 3 / 2 of the same ladder: one
    // octave above the cutoff ~ -21 / -14 dB (three / two coincident poles),
    // at the cutoff -9 / -6 dB. The feedback loop is untouched, so RES 0
    // DC gain stays exactly 1 at every slope.
    const double cutoff = LpfKnobToHz(50);
    const int slopes[3] = {kLpfSlope24, kLpfSlope18, kLpfSlope12};
    const double expectOctave[3] = {-28.0, -21.0, -14.0};
    const double expectCut[3] = {-12.0, -9.0, -6.0};
    for (int i = 0; i < 3; ++i) {
        VoiceFilterChain chain;
        VoiceFilterParams params = MakeParams(0, 0, 50);
        params.lpfSlopeDb = slopes[i];
        chain.SetParams(params);
        const double rms = SineRms(chain, cutoff * 2.0, 16384, kLinearAmp);
        OXO_EXPECT_NEAR(20.0 * std::log10(rms / kUnitSineRms), expectOctave[i], 3.0);
        chain.Reset();
        const double cutRms = SineRms(chain, cutoff, 16384, kLinearAmp);
        OXO_EXPECT_NEAR(20.0 * std::log10(cutRms / kUnitSineRms), expectCut[i], 2.0);
        chain.Reset();
        float out = 0.0f;
        for (int n = 0; n < 8192; ++n) out = chain.Process(0.25f);
        OXO_EXPECT_NEAR(out, 0.25f, 1e-4);
    }
    // Anything else reads as 24 dB.
    OXO_EXPECT_EQ(ClampLpfSlopeDb(6), kLpfSlope24);
    OXO_EXPECT_EQ(ClampLpfSlopeDb(0), kLpfSlope24);
    OXO_EXPECT_EQ(ClampLpfSlopeDb(kLpfSlope12), kLpfSlope12);
    OXO_EXPECT_EQ(ClampLpfSlopeDb(kLpfSlopeBp), kLpfSlopeBp);
}

OXO_TEST(BpFilterBandpassAndSineShaper) {
    // BP taps 2 * (V4 - V2) through sin(1.4 * x): rejects DC, rolls off
    // +6 dB/oct below cutoff and -12 dB/oct above, boosts at cutoff with RES,
    // and bounds/folds loud signals in [-1, 1] in both 1x and 2x HQ paths.
    const double cutoff = LpfKnobToHz(50);
    auto makeBp = [](int reso, bool hq) {
        VoiceFilterParams p = MakeParams(0, 0, 50);
        p.lpfSlopeDb = kLpfSlopeBp;
        p.lpfReso = reso;
        p.highQuality = hq;
        return p;
    };

    // DC is completely rejected.
    {
        VoiceFilterChain chain;
        chain.SetParams(makeBp(0, true));
        float out = 0.0f;
        for (int n = 0; n < 8192; ++n) out = chain.Process(0.5f);
        OXO_EXPECT_NEAR(out, 0.0f, 1e-4);
    }

    // Linear-regime slopes & passband gain (small input keeps sin(1.4*x) ~ 1.4*x).
    auto dbAt = [&](double hz, int reso, bool hq) {
        VoiceFilterChain chain;
        chain.SetParams(makeBp(reso, hq));
        const double rms = SineRms(chain, hz, 16384, kLinearAmp);
        return 20.0 * std::log10(rms / kUnitSineRms);
    };
    const double passDb = dbAt(cutoff * 0.6, 0, true);
    const double lo1Db = dbAt(cutoff * 0.25, 0, true);
    const double lo2Db = dbAt(cutoff * 0.125, 0, true);
    const double hi1Db = dbAt(cutoff * 2.0, 0, true);
    const double hi2Db = dbAt(cutoff * 4.0, 0, true);
    OXO_EXPECT_NEAR(passDb, 5.5, 1.5);
    OXO_EXPECT_NEAR(lo1Db - lo2Db, 6.0, 1.0);
    OXO_EXPECT_NEAR(hi1Db - hi2Db, 12.0, 1.5);

    // Resonance boosts at cutoff and deepens the LF stopband.
    const double resCutDb = dbAt(cutoff, 70, true);
    const double zeroCutDb = dbAt(cutoff, 0, true);
    OXO_EXPECT(resCutDb > zeroCutDb + 8.0);
    OXO_EXPECT(dbAt(cutoff * 0.125, 70, true) < lo2Db - 6.0);

    // Loud drive stays strictly bounded in [-1, 1] and folds (output peak < linear scale).
    for (bool hq : {false, true}) {
        VoiceFilterChain chain;
        chain.SetParams(makeBp(70, hq));
        float peak = 0.0f;
        for (int n = 0; n < 8192; ++n) {
            const float s = (float)std::sin(2.0 * 3.141592653589793 * cutoff * (double)n / kRate);
            const float y = chain.Process(s);
            if (std::fabs(y) > peak) peak = std::fabs(y);
        }
        OXO_EXPECT(peak <= 1.0f + 1e-6f);
        OXO_EXPECT(peak > 0.7f);
    }
}

OXO_TEST(LpfStagesSaturateWhenDriven) {
    // The OTA inputs soft-clip: a loud sine through the ladder comes out
    // compressed relative to a quiet one (same shape, less than proportional
    // level), where a linear filter would scale exactly.
    VoiceFilterChain quiet, loud;
    quiet.SetParams(MakeParams(0, 0, 50));
    loud.SetParams(MakeParams(0, 0, 50));
    const double cutoff = LpfKnobToHz(50);
    const double quietRms = SineRms(quiet, cutoff, 16384, kLinearAmp);
    const double loudRms = SineRms(loud, cutoff, 16384, 1.0);
    OXO_EXPECT(loudRms < quietRms * 0.97);
    OXO_EXPECT(loudRms > quietRms * 0.5); // compression, not a mute
}

OXO_TEST(LpfKnobJumpRampsCutoffInsteadOfStepping) {
    VoiceFilterChain chain;
    chain.SetParams(MakeParams(0, 0, 100)); // wide open, settled
    // Prime some signal so this mirrors a ringing voice (small: linear).
    auto sineAt = [](int i) {
        return (float)(0.1 * std::sin(2.0 * 3.141592653589793 * 8000.0 * (double)i / kRate));
    };
    for (int i = 0; i < 64; ++i) chain.Process(sineAt(i));

    // Mapped-CC style jump: LPF 100 -> 0 mid-signal. The smoothed base knob
    // keeps the cutoff nearly open right after the jump and fully closed once
    // the ramp settles; an instant coefficient step would kill the 8 kHz sine
    // within the first frames.
    chain.SetParams(MakeParams(0, 0, 0));
    double earlySumSq = 0.0;
    double lateSumSq = 0.0;
    for (int n = 0; n < 3000; ++n) {
        const float out = chain.Process(sineAt(64 + n));
        if (n < 16) earlySumSq += (double)out * (double)out;
        if (n >= 2000) lateSumSq += (double)out * (double)out;
    }
    OXO_EXPECT(std::sqrt(earlySumSq / 16.0) > 0.02);
    OXO_EXPECT(std::sqrt(lateSumSq / 1000.0) < 1e-4);
}

OXO_TEST(LpfFirstParamsSnapWithoutRamp) {
    // A fresh voice must start AT its configured cutoff (note starts are owned
    // by the amp attack), not sweep down from the bypass default.
    VoiceFilterChain chain;
    chain.SetParams(MakeParams(0, 0, 0)); // 200 Hz from the first sample
    double sumSq = 0.0;
    for (int i = 0; i < 48; ++i) {
        const float out = chain.Process(
            (float)std::sin(2.0 * 3.141592653589793 * 8000.0 * (double)i / kRate));
        if (i >= 16) sumSq += (double)out * (double)out;
    }
    OXO_EXPECT(std::sqrt(sumSq / 32.0) < 0.05);
}

// ---------------------------------------------------------------------------
// Bypass boundaries (SectionFade)
// ---------------------------------------------------------------------------

namespace {

constexpr double kStepTestFreq = 110.0;
constexpr double kStepTestAmp = 0.25;

// Slope of the bare test sine: the floor any transition should stay near.
double SineSlope(double amp = kStepTestAmp) {
    return amp * 2.0 * 3.141592653589793 * kStepTestFreq / kRate;
}

// Worst sample-to-sample output step after a mid-note knob change, feeding a
// steady sine (i.e. a ringing voice). Switching a section into or out of the
// chain used to jump by up to 48 slopes here - dead biquad state on the way
// in, the whole filtered-vs-dry difference on the way out - which is the
// click these fades exist to remove (see VoiceFilter.hpp).
double WorstStepAcrossChange(const VoiceFilterParams &before,
                             const VoiceFilterParams &after,
                             double amp = kStepTestAmp) {
    VoiceFilterChain chain;
    double phase = 0.0;
    float prev = 0.0f;
    double worst = 0.0;
    const int change = 4000;
    const int total = 12000;
    for (int i = 0; i < total; ++i) {
        chain.SetParams(i < change ? before : after);
        const float in = (float)(amp * std::sin(phase));
        phase += 2.0 * 3.141592653589793 * kStepTestFreq / kRate;
        const float out = chain.Process(in);
        const double step = std::fabs((double)out - (double)prev);
        prev = out;
        if (i >= change && step > worst) worst = step;
    }
    return worst;
}

} // namespace

OXO_TEST(LpfBypassBoundaryDoesNotStep) {
    // 100 -> 99 is the worst case: the cutoff barely moves (15.3 kHz, nothing
    // to hear) so the only thing the ear gets is the switch itself.
    OXO_EXPECT(WorstStepAcrossChange(MakeParams(0, 0, 100), MakeParams(0, 0, 99)) <
               2.0 * SineSlope());
    OXO_EXPECT(WorstStepAcrossChange(MakeParams(0, 0, 99), MakeParams(0, 0, 100)) <
               2.0 * SineSlope());
    // A big move sweeps AND crosses the boundary.
    OXO_EXPECT(WorstStepAcrossChange(MakeParams(0, 0, 100), MakeParams(0, 0, 40)) <
               3.0 * SineSlope());
    // Small moves off the boundary keep the residual of the coefficient steps
    // an ordinary sweep makes (100 -> 95 must stay in the same class as the
    // fully-engaged 95 -> 90, not the 9 slopes the hard switch used to add).
    const double sweepStep =
        WorstStepAcrossChange(MakeParams(0, 0, 95), MakeParams(0, 0, 90));
    OXO_EXPECT(WorstStepAcrossChange(MakeParams(0, 0, 100), MakeParams(0, 0, 95)) <
               2.0 * sweepStep);
}

OXO_TEST(FilterBypassToggleCrossfadesAndThenCostsNothing) {
    // FILTER OFF mid-note: the switch fades from filtered to dry over
    // kSectionFadeSeconds (no step), then the dry path is bit-exact.
    VoiceFilterParams on = MakeParams(60, 60, 30, 0, 80);
    VoiceFilterParams off = on;
    off.bypass = true;
    OXO_EXPECT(WorstStepAcrossChange(on, off) < 3.0 * SineSlope());
    OXO_EXPECT(WorstStepAcrossChange(off, on) < 3.0 * SineSlope());
    VoiceFilterChain chain;
    chain.SetParams(on);
    for (int i = 0; i < 512; ++i) chain.Process(0.3f);
    chain.SetParams(off);
    for (int i = 0; i < 4096; ++i) chain.Process(0.3f);
    OXO_EXPECT_EQ(chain.Process(42.0f), 42.0f);
    OXO_EXPECT_EQ(chain.Process(-3.5f), -3.5f);
    // Fresh voice with the toggle already OFF: dry from the first sample.
    VoiceFilterChain fresh;
    fresh.SetParams(off);
    OXO_EXPECT_EQ(fresh.Process(0.7f), 0.7f);
}

OXO_TEST(HpfBypassBoundaryDoesNotStep) {
    OXO_EXPECT(WorstStepAcrossChange(MakeParams(0, 0, 100), MakeParams(100, 0, 100)) <
               2.0 * SineSlope());
    OXO_EXPECT(WorstStepAcrossChange(MakeParams(40, 0, 100), MakeParams(0, 0, 100)) <
               2.0 * SineSlope());
    OXO_EXPECT(WorstStepAcrossChange(MakeParams(0, 0, 100), MakeParams(40, 0, 100)) <
               2.0 * SineSlope());
}

OXO_TEST(DriveGainRampsInsteadOfStepping) {
    // The boosted sine's own slope is the floor here (the gain multiplies it).
    const double amp = 0.02; // stays under the clip at +12 dB
    const double boosted = SineSlope(amp) * FilterGainKnobToAmp(50);
    OXO_EXPECT(WorstStepAcrossChange(MakeParams(0, 0, 100), MakeParams(0, 50, 100), amp) <
               1.5 * boosted);
    OXO_EXPECT(WorstStepAcrossChange(MakeParams(0, 50, 100), MakeParams(0, 0, 100), amp) <
               1.5 * boosted);
}

OXO_TEST(HpfAndDriveAtRestLeaveDcExact) {
    // Once HPF and GAIN have faded out only the (open) ladder remains, and a
    // settled DC goes through it untouched.
    VoiceFilterChain chain;
    chain.SetParams(MakeParams(60, 60, 40));
    for (int i = 0; i < 512; ++i) chain.Process(0.3f);
    chain.SetParams(MakeParams(0, 0, 100));
    float out = 0.0f;
    for (int i = 0; i < 8192; ++i) out = chain.Process(0.3f);
    OXO_EXPECT_NEAR(out, 0.3f, 1e-4);
}

OXO_TEST(LpfResonancePeaksAtCutoff) {
    const double cutoff = LpfKnobToHz(50);
    VoiceFilterChain flat;
    flat.SetParams(MakeParams(0, 0, 50, 0, 0));
    const double flatRms = SineRms(flat, cutoff, 16384, kLinearAmp);
    // The ladder's peak sits a little UNDER the nominal cutoff (the resonant
    // pole pair has |s| < 1 at high k) and is narrow at k 3.6, so probe a
    // band and take the loudest.
    double resoRms = 0.0;
    for (double ratio = 0.88; ratio <= 1.02; ratio += 0.02) {
        VoiceFilterChain resonant;
        resonant.SetParams(MakeParams(0, 0, 50, 0, 80)); // k 3.6, below self-osc
        resoRms = std::max(resoRms, SineRms(resonant, cutoff * ratio, 32768, kLinearAmp));
    }
    OXO_EXPECT(resoRms > flatRms * 10.0); // aggressive: >= +20 dB over RES 0
    OXO_EXPECT(resoRms > kUnitSineRms);   // and above unity
    // Bass loss with feedback (ladder character): DC settles near 1/(1+k),
    // a quarter made up by the output compensation at knob 100:
    // (1 + 0.25k)/(1 + k) ~ 0.48 at k 2.25 (0.31 uncompensated).
    VoiceFilterParams full = MakeParams(0, 0, 50, 0, 50); // k 2.25
    full.bassComp = 100;
    VoiceFilterChain dc;
    dc.SetParams(full);
    float out = 0.0f;
    for (int i = 0; i < 32768; ++i) out = dc.Process(1.0f);
    OXO_EXPECT(out < 0.56);
    OXO_EXPECT(out > 0.40);
    // The make-up freezes at RES 50 (k 2.25): at RES 80 (k 3.6) the DC is
    // (1 + 0.25 * 2.25)/(1 + 3.6) ~ 0.34, not (1 + 0.25 * 3.6)/4.6 ~ 0.41.
    VoiceFilterParams capped = MakeParams(0, 0, 50, 0, 80);
    capped.bassComp = 100;
    VoiceFilterChain cappedDc;
    cappedDc.SetParams(capped);
    for (int i = 0; i < 32768; ++i) out = cappedDc.Process(1.0f);
    OXO_EXPECT_NEAR(out, 0.340f, 0.025);
    // Default knob 10: barely any make-up, (1 + 0.025 * 2.25)/3.25 ~ 0.325.
    VoiceFilterChain stock;
    stock.SetParams(MakeParams(0, 0, 50, 0, 50));
    for (int i = 0; i < 32768; ++i) out = stock.Process(1.0f);
    OXO_EXPECT_NEAR(out, 0.325f, 0.025);
}

OXO_TEST(LpfHighQualityModeResonatesAndCompensatesAlike) {
    // The HQ path (2x, four saturated stages, RES above the threshold):
    // same peak / bass behaviour as the lean low-RES path within tolerance,
    // so crossing the threshold is a CPU-vs-air change, not a different
    // filter.
    const double cutoff = LpfKnobToHz(50);
    VoiceFilterChain flat;
    flat.SetParams(MakeParams(0, 0, 50, 0, 0));
    const double flatRms = SineRms(flat, cutoff, 16384, kLinearAmp);
    double resoRms = 0.0;
    for (double ratio = 0.88; ratio <= 1.02; ratio += 0.02) {
        VoiceFilterChain resonant;
        resonant.SetParams(MakeParams(0, 0, 50, 0, 80));
        resoRms = std::max(resoRms, SineRms(resonant, cutoff * ratio, 32768, kLinearAmp));
    }
    VoiceFilterParams full = MakeParams(0, 0, 50, 0, 60); // k 2.7
    full.bassComp = 100;
    VoiceFilterChain dc;
    dc.SetParams(full);
    float out = 0.0f;
    for (int i = 0; i < 32768; ++i) out = dc.Process(1.0f);
    OXO_EXPECT(resoRms > flatRms * 10.0);
    OXO_EXPECT(out < 0.52); // (1 + 0.25 * 2.25)/3.7 ~ 0.42, make-up capped at RES 50
    OXO_EXPECT(out > 0.35);
}

OXO_TEST(LpfHighResonanceDecaysBelowThreshold) {
    // RES 80 (k 3.6) rings long after an impulse, then dies.
    VoiceFilterChain chain;
    chain.SetParams(MakeParams(0, 0, 50, 0, 80));
    double earlyPeak = 0.0, latePeak = 0.0;
    for (int i = 0; i < 88200; ++i) {
        const float out = chain.Process(i == 0 ? 0.5f : 0.0f);
        const double mag = std::fabs((double)out);
        if (i < 2000 && mag > earlyPeak) earlyPeak = mag;
        if (i >= 80000 && mag > latePeak) latePeak = mag;
    }
    OXO_EXPECT(earlyPeak > 0.005);
    OXO_EXPECT(latePeak < earlyPeak * 1e-2);
}

OXO_TEST(LpfFullResonanceSelfOscillatesBounded) {
    // RES 100 (k 4.5): a nudge starts a sustained oscillation at the cutoff
    // whose amplitude the OTA saturation pins to a sane level (the SH-101
    // whistle), instead of decaying or blowing up.
    VoiceFilterChain chain;
    chain.SetParams(MakeParams(0, 0, 50, 0, 100));
    double latePeak = 0.0;
    double lateSumSq = 0.0;
    int lateCount = 0;
    for (int i = 0; i < 44100; ++i) {
        const float out = chain.Process(i == 0 ? 0.01f : 0.0f);
        OXO_EXPECT(std::isfinite(out));
        if (i >= 40000) {
            const double mag = std::fabs((double)out);
            if (mag > latePeak) latePeak = mag;
            lateSumSq += (double)out * (double)out;
            ++lateCount;
        }
    }
    OXO_EXPECT(latePeak > 0.1);
    OXO_EXPECT(latePeak < 2.5);
    OXO_EXPECT(std::sqrt(lateSumSq / (double)lateCount) > 0.05);
}

OXO_TEST(LpfQualityFollowsResonanceKnob) {
    // The RES threshold switches ladder paths: one knob step across it
    // changes the output far more than one step within either regime (the
    // 2x / four-tanh path vs the base-rate one), and the switch is live on
    // a running chain without a discontinuity.
    auto render = [](int reso) {
        VoiceFilterChain chain;
        chain.SetParams(MakeParams(0, 0, 60, 0, reso));
        std::vector<float> out((size_t)4096);
        for (int i = 0; i < 4096; ++i) out[(size_t)i] = chain.Process((float)std::sin(0.3 * i) * 0.5f);
        return out;
    };
    auto maxDiff = [](const std::vector<float> &a, const std::vector<float> &b) {
        double d = 0.0;
        for (size_t i = 0; i < a.size(); ++i) d = std::max(d, (double)std::fabs(a[i] - b[i]));
        return d;
    };
    const int t = kLadderAutoHighQualityResoKnob;
    const double within = std::max(maxDiff(render(t - 1), render(t)), maxDiff(render(t + 1), render(t + 2)));
    const double across = maxDiff(render(t), render(t + 1));
    OXO_EXPECT(across > within * 3.0);

    VoiceFilterChain live;
    live.SetParams(MakeParams(0, 0, 60, 0, t));
    float previous = 0.0f;
    double steadyStep = 0.0; // largest sample-to-sample step of the signal itself
    for (int i = 0; i < 2048; ++i) {
        const float out = live.Process((float)std::sin(0.3 * i) * 0.5f);
        if (i >= 1024) steadyStep = std::max(steadyStep, (double)std::fabs(out - previous));
        previous = out;
    }
    live.SetParams(MakeParams(0, 0, 60, 0, t + 1));
    const float first = live.Process((float)std::sin(0.3 * 2048) * 0.5f);
    OXO_EXPECT(std::fabs(first - previous) < steadyStep * 1.5);
}

OXO_TEST(LpfHighQualitySwitchMovesTheResonanceThreshold) {
    // The preset HQ switch keeps the RES trigger but drops its threshold
    // below 0: ON = the HQ path at every RES (0 included); above the auto
    // threshold both settings are already HQ and bit-identical.
    auto render = [](int reso, bool hq) {
        VoiceFilterChain chain;
        VoiceFilterParams params = MakeParams(0, 0, 60, 0, reso);
        params.highQuality = hq;
        chain.SetParams(params);
        std::vector<float> out((size_t)4096);
        for (int i = 0; i < 4096; ++i) out[(size_t)i] = chain.Process((float)std::sin(0.3 * i) * 0.5f);
        return out;
    };
    auto maxDiff = [](const std::vector<float> &a, const std::vector<float> &b) {
        double d = 0.0;
        for (size_t i = 0; i < a.size(); ++i) d = std::max(d, (double)std::fabs(a[i] - b[i]));
        return d;
    };
    OXO_EXPECT_EQ(LadderHighQualityResoThreshold(false), kLadderAutoHighQualityResoKnob);
    OXO_EXPECT(LadderHighQualityResoThreshold(true) < 0);
    const int t = kLadderAutoHighQualityResoKnob;
    OXO_EXPECT(maxDiff(render(0, false), render(0, true)) > 1e-4);
    OXO_EXPECT(maxDiff(render(t, false), render(t, true)) > 1e-4);
    OXO_EXPECT_EQ(maxDiff(render(t + 1, false), render(t + 1, true)), 0.0);
    OXO_EXPECT_EQ(maxDiff(render(100, false), render(100, true)), 0.0);

    SlotConfig slot;
    slot.filterHighQuality = true;
    OXO_EXPECT(FilterParamsForSlot(slot, 44100.0).highQuality);
    OXO_EXPECT(FilterParamsForSlot(slot, 44100.0) != FilterParamsForSlot(SlotConfig{}, 44100.0));
}

OXO_TEST(LpfKeyOffsetTracksSelfOscillationInSemitones) {
    // The SH-101 trick: KEY > LPF 100 + self-oscillation = a playable tone.
    // One semitone of key offset (kLpfKnobUnitsPerOctave / 12 knob units)
    // must move the whistle by a semitone, so the cutoff has to follow
    // fractional knob units (a whole-unit grid = ~80 cent steps).
    auto whistleHz = [](double keyOffsetKnob) {
        VoiceFilterChain chain;
        VoiceFilterParams params = MakeParams(0, 0, 54, 0, 100); // ~1789 Hz
        params.keyToLpf = 100;
        chain.SetParams(params);
        chain.SetLpfKeyOffset(keyOffsetKnob);
        for (int i = 0; i < 30000; ++i) chain.Process(i == 0 ? 0.01f : 0.0f);
        // Frequency from zero crossings over one second.
        int crossings = 0;
        float previous = chain.Process(0.0f);
        for (int i = 0; i < 44100; ++i) {
            const float out = chain.Process(0.0f);
            if ((previous < 0.0f) != (out < 0.0f)) ++crossings;
            previous = out;
        }
        return (double)crossings / 2.0;
    };
    const double base = whistleHz(0.0);
    const double semitoneUp = whistleHz(kLpfKnobUnitsPerOctave / 12.0);
    const double octaveUp = whistleHz(kLpfKnobUnitsPerOctave);
    OXO_EXPECT(base > 500.0);
    // Within ~10 cents of a semitone (ratio 1.0595). The octave lands ~30
    // cents short: the discretised ladder's oscillation frequency lags the
    // set cutoff as it rises (the analog drifts too) — accepted, ear-tune
    // item, not a grid artefact.
    OXO_EXPECT_NEAR(semitoneUp / base, std::pow(2.0, 1.0 / 12.0), 0.007);
    OXO_EXPECT_NEAR(octaveUp / base, 2.0, 0.06);
}

OXO_TEST(LpfSelfOscillationStopsWhenResonanceDrops) {
    // Live knob move mid-whistle: back below the threshold the tone dies.
    VoiceFilterChain chain;
    chain.SetParams(MakeParams(0, 0, 50, 0, 100));
    for (int i = 0; i < 20000; ++i) chain.Process(i == 0 ? 0.01f : 0.0f);
    chain.SetParams(MakeParams(0, 0, 50, 0, 40));
    double latePeak = 0.0;
    for (int i = 0; i < 44100; ++i) {
        const double mag = std::fabs((double)chain.Process(0.0f));
        if (i >= 40000 && mag > latePeak) latePeak = mag;
    }
    OXO_EXPECT(latePeak < 1e-3);
}

// ---------------------------------------------------------------------------
// Engine integration
// ---------------------------------------------------------------------------

namespace {

EngineConfig MakeDcEngineConfig(int sampleLength) {
    EngineConfig config;
    config.voiceMode = kVoiceModeMulti;
    for (int i = 0; i < kSlotCount; ++i) {
        config.slots[i].channel = i + 1;
        config.slots[i].key = 60 + i;
    }
    SlotConfig &slot = config.slots[0];
    slot.sampleLengthSmpl = sampleLength;
    slot.sampleStartSmpl = 0;
    slot.sampleEndSmpl = sampleLength;
    slot.envAttack = 0;
    slot.envRelease = 0;
    slot.outputPan = 50;
    slot.outputSpread = 0;
    slot.outputLevel = 100;
    slot.filterBypass = false; // FILTER ON (the default slot is OFF)
    return config;
}

constexpr float kCenterGain = 1.0f; // SPREAD 0 = unity (balance law)

} // namespace

OXO_TEST(EngineHpfFiltersVoiceOutput) {
    std::vector<float> dc((size_t)32768, 0.1f);
    SamplerEngine engine;
    engine.SetHostSampleRate(kRate);
    EngineConfig config = MakeDcEngineConfig((int)dc.size());
    config.slots[0].filterHpf = 50;
    engine.SetConfig(config);
    engine.SetSlotSample(0, SampleData{dc.data(), (int)dc.size(), kRate});

    engine.NoteOn(0, 60);
    std::vector<float> outL(8192, 0.0f), outR(8192, 0.0f);
    engine.RenderAdd(outL.data(), outR.data(), (int)outL.size());
    // DC input: the HPF kills it after the initial transient.
    OXO_EXPECT(std::fabs(outL.front()) > 0.01f);
    OXO_EXPECT(std::fabs(outL.back()) < 0.001f);
}

OXO_TEST(EngineFilterKnobActsOnRingingVoice) {
    std::vector<float> dc((size_t)32768, 0.1f);
    SamplerEngine engine;
    engine.SetHostSampleRate(kRate);
    EngineConfig config = MakeDcEngineConfig((int)dc.size());
    engine.SetConfig(config);
    engine.SetSlotSample(0, SampleData{dc.data(), (int)dc.size(), kRate});

    engine.NoteOn(0, 60);
    // The open ladder settles onto the DC within a few ms (no bypass, so a
    // note start climbs from zero state rather than stepping).
    std::vector<float> outL(256, 0.0f), outR(256, 0.0f);
    engine.RenderAdd(outL.data(), outR.data(), (int)outL.size());
    OXO_EXPECT(outL[0] < 0.1f * kCenterGain);
    OXO_EXPECT_NEAR(outL.back(), 0.1f * kCenterGain, 1e-5);

    // Turning the gain knob mid-note boosts the already-playing voice - over a
    // few ms, not in one sample (the amp is smoothed like the output gains, so
    // a knob or mapped-CC jump cannot step the waveform).
    config.slots[0].filterGain = 50;
    engine.SetConfig(config);
    std::vector<float> boostL(2048, 0.0f), boostR(2048, 0.0f);
    engine.RenderAdd(boostL.data(), boostR.data(), (int)boostL.size());
    const float expected = (float)(0.1 * FilterGainKnobToAmp(50)) * kCenterGain;
    OXO_EXPECT_NEAR(boostL.front(), 0.1f * kCenterGain, 0.01f);
    OXO_EXPECT_NEAR(boostL.back(), expected, 1e-5);
}
