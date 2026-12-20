#include "TestFramework.hpp"

#include <cmath>
#include <vector>

#include "../EngineCore/EngineCore.hpp"
#include "../EngineCore/SamplePresetCodec.hpp"

using namespace oxo::sampler;

namespace {

constexpr double kRate = 48000.0;

void DefaultBands(EqBandConfig *bands) {
    for (int b = 0; b < kEqBandCount; ++b) {
        bands[b] = EqBandConfig{false, kEqDefaultFreqDeciHz[b], 0, kEqDefaultQMilli[b]};
    }
}

// Steady-state RMS of a sine through the EQ (run through settle first so the
// glides have landed), relative to the input sine's RMS, in dB.
double GainDb(StereoEq &eq, double freq) {
    const int frames = 16384;
    std::vector<float> l(frames), r(frames);
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < frames; ++i) {
            l[(size_t)i] = r[(size_t)i] =
                (float)std::sin(2.0 * 3.141592653589793 * freq * (i + pass * frames) / kRate) * 0.5f;
        }
        eq.Process(l.data(), r.data(), frames);
    }
    double sum = 0.0;
    for (int i = frames / 2; i < frames; ++i) sum += (double)l[(size_t)i] * l[(size_t)i];
    const double rms = std::sqrt(sum / (frames / 2));
    return 20.0 * std::log10(rms / (0.5 / std::sqrt(2.0)));
}

bool Decode(const std::string &json, SamplePresetDoc &out) {
    std::string unsupported;
    return DecodeSamplePreset((const std::uint8_t *)json.data(), json.size(), out, unsupported)
        == SamplePresetDecodeStatus::kSuccess;
}

} // namespace

OXO_TEST(EqOffIsInactiveAndExactBypass) {
    StereoEq eq;
    eq.Prepare(kRate);
    EqBandConfig bands[kEqBandCount];
    DefaultBands(bands);
    // Bands with gain but the EQ OFF, and ON bands at 0 dB: still nothing.
    bands[1].on = true;
    bands[1].gainDeciDb = 120;
    bands[2].on = true;
    eq.SetConfig(false, bands);
    OXO_EXPECT(!eq.Active());
    bands[1].gainDeciDb = 0;
    eq.SetConfig(true, bands);
    OXO_EXPECT(!eq.Active());
    std::vector<float> l(2048), r(2048);
    for (int i = 0; i < 2048; ++i) { l[(size_t)i] = (float)std::sin(0.01 * i); r[(size_t)i] = -l[(size_t)i]; }
    const std::vector<float> refL = l, refR = r;
    eq.Process(l.data(), r.data(), 2048);
    for (size_t i = 0; i < refL.size(); ++i) {
        OXO_EXPECT(l[i] == refL[i]);
        OXO_EXPECT(r[i] == refR[i]);
    }
}

OXO_TEST(EqBandsShapeTheSpectrumAsRbjSays) {
    EqBandConfig bands[kEqBandCount];
    DefaultBands(bands);
    // Peak at 1 kHz +12 dB, Q 2: full boost at the centre, ~nothing at 100 Hz.
    bands[1].on = true;
    bands[1].freqDeciHz = 10000;
    bands[1].gainDeciDb = 120;
    bands[1].qMilli = 2000;
    {
        StereoEq eq;
        eq.Prepare(kRate);
        eq.SetConfig(true, bands);
        OXO_EXPECT(eq.Active());
        OXO_EXPECT_NEAR(GainDb(eq, 1000.0), 12.0, 0.3);
        OXO_EXPECT_NEAR(GainDb(eq, 100.0), 0.0, 0.3);
    }
    // Low shelf -6 dB at 100 Hz: -6 dB at 20 Hz, -3 dB at the corner, flat at 2 kHz.
    DefaultBands(bands);
    bands[0].on = true;
    bands[0].freqDeciHz = 1000;
    bands[0].gainDeciDb = -60;
    {
        StereoEq eq;
        eq.Prepare(kRate);
        eq.SetConfig(true, bands);
        OXO_EXPECT_NEAR(GainDb(eq, 20.0), -6.0, 0.4);
        OXO_EXPECT_NEAR(GainDb(eq, 100.0), -3.0, 0.4);
        OXO_EXPECT_NEAR(GainDb(eq, 2000.0), 0.0, 0.3);
    }
    // High shelf +6 dB at 3 kHz: +3 dB at the corner, +6 dB at 15 kHz.
    DefaultBands(bands);
    bands[3].on = true;
    bands[3].freqDeciHz = 30000;
    bands[3].gainDeciDb = 60;
    {
        StereoEq eq;
        eq.Prepare(kRate);
        eq.SetConfig(true, bands);
        OXO_EXPECT_NEAR(GainDb(eq, 3000.0), 3.0, 0.4);
        OXO_EXPECT_NEAR(GainDb(eq, 15000.0), 6.0, 0.4);
        OXO_EXPECT_NEAR(GainDb(eq, 300.0), 0.0, 0.3);
    }
}

OXO_TEST(EqBandsDoNotCrampTowardNyquist) {
    // Matched (Vicanek) design: a peak at 8 kHz keeps its octave symmetry
    // and the analog gain at Nyquist; a bilinear biquad would be several dB
    // narrower on the high side and fall back to 0 dB at 24 kHz.
    EqBandConfig bands[kEqBandCount];
    DefaultBands(bands);
    bands[1].on = true;
    bands[1].freqDeciHz = 80000;
    bands[1].gainDeciDb = 120;
    bands[1].qMilli = 1000; // Pro-Q 1 = RBJ 0.707
    StereoEq eq;
    eq.Prepare(kRate);
    eq.SetConfig(true, bands);
    OXO_EXPECT_NEAR(GainDb(eq, 8000.0), 12.0, 0.3);
    const double below = GainDb(eq, 8000.0 / std::sqrt(2.0));
    const double above = GainDb(eq, 8000.0 * std::sqrt(2.0));
    OXO_EXPECT_NEAR(below, above, 0.5);
    // Analog magnitude of (s^2 + A/Q s + 1) / (s^2 + 1/(A Q) s + 1) at W = 23/8.
    const double A = std::pow(10.0, 12.0 / 40.0), Q = 1.0 * kEqPeakQToRbj, W = 23000.0 / 8000.0;
    const double num = (1 - W * W) * (1 - W * W) + (A / Q * W) * (A / Q * W);
    const double den = (1 - W * W) * (1 - W * W) + (W / (A * Q)) * (W / (A * Q));
    OXO_EXPECT_NEAR(GainDb(eq, 23000.0), 10.0 * std::log10(num / den), 0.5);
    // The high shelf holds its plateau up to the top instead of overshooting.
    DefaultBands(bands);
    bands[3].on = true;
    bands[3].freqDeciHz = 80000;
    bands[3].gainDeciDb = 60;
    StereoEq shelf;
    shelf.Prepare(kRate);
    shelf.SetConfig(true, bands);
    OXO_EXPECT_NEAR(GainDb(shelf, 8000.0), 3.0, 0.4);
    OXO_EXPECT_NEAR(GainDb(shelf, 20000.0), 5.9, 0.4);
}

OXO_TEST(EqSwitchingOffGlidesToRestThenLeavesThePath) {
    StereoEq eq;
    eq.Prepare(kRate);
    EqBandConfig bands[kEqBandCount];
    DefaultBands(bands);
    bands[2].on = true;
    bands[2].gainDeciDb = 100;
    eq.SetConfig(true, bands);
    std::vector<float> l(4096, 0.25f), r(4096, 0.25f);
    eq.Process(l.data(), r.data(), 4096);
    OXO_EXPECT(eq.Active());
    // OFF: still active while the gain glides down, then at rest.
    eq.SetConfig(false, bands);
    OXO_EXPECT(eq.Active());
    for (int pass = 0; pass < 8; ++pass) eq.Process(l.data(), r.data(), 4096);
    OXO_EXPECT(!eq.Active());
    // A glide never jumps: consecutive output samples on a DC input stay
    // within a small step of each other.
    eq.SetConfig(true, bands);
    std::vector<float> dcL(8192, 0.25f), dcR(8192, 0.25f);
    eq.Process(dcL.data(), dcR.data(), 8192);
    for (size_t i = 1; i < dcL.size(); ++i) {
        OXO_EXPECT(std::fabs(dcL[i] - dcL[i - 1]) < 0.01f);
    }
}

OXO_TEST(EqOutputGainFollowsTheBandsAndTheSwitch) {
    // +6 dB output gain alone: the EQ is active and every frequency rises
    // 6 dB; with a -6 dB shelf under it the shelf region reads flat again.
    StereoEq eq;
    eq.Prepare(kRate);
    EqBandConfig bands[kEqBandCount];
    DefaultBands(bands);
    eq.SetConfig(true, bands, 60);
    OXO_EXPECT(eq.Active());
    OXO_EXPECT_NEAR(GainDb(eq, 100.0), 6.0, 0.1);
    OXO_EXPECT_NEAR(GainDb(eq, 5000.0), 6.0, 0.1);
    bands[0].on = true;
    bands[0].freqDeciHz = 1000;
    bands[0].gainDeciDb = -60;
    eq.SetConfig(true, bands, 60);
    OXO_EXPECT_NEAR(GainDb(eq, 20.0), 0.0, 0.4);
    OXO_EXPECT_NEAR(GainDb(eq, 2000.0), 6.0, 0.3);
    // Out of range clamps to +-12 dB.
    DefaultBands(bands);
    eq.SetConfig(true, bands, 400);
    OXO_EXPECT_NEAR(GainDb(eq, 1000.0), 12.0, 0.1);
    // EQ OFF: the gain glides to 0 dB and the EQ leaves the path.
    eq.SetConfig(false, bands, 60);
    OXO_EXPECT(eq.Active());
    std::vector<float> l(4096, 0.25f), r(4096, 0.25f);
    for (int pass = 0; pass < 8; ++pass) eq.Process(l.data(), r.data(), 4096);
    OXO_EXPECT(!eq.Active());
    // At rest = the exact bypass.
    std::fill(l.begin(), l.end(), 0.25f);
    std::fill(r.begin(), r.end(), 0.25f);
    eq.Process(l.data(), r.data(), 4096);
    for (float v : l) OXO_EXPECT(v == 0.25f);
}

OXO_TEST(AnalyzerTapCapturesOnlyWhileArmedAndSplitsAroundTheEq) {
    // A 1 kHz sine slot played at ROOT through a +12 dB peak at 1 kHz: the
    // IN tap is the raw sine, the OUT tap is ~4x louder. Nothing lands in
    // the rings until a Read armed the tap.
    const int frames = 8192;
    std::vector<float> mono((size_t)frames);
    for (int i = 0; i < frames; ++i) mono[(size_t)i] = 0.25f * (float)std::sin(2.0 * 3.141592653589793 * 1000.0 * i / kRate);
    SampleData sample;
    sample.samples = mono.data();
    sample.length = frames;
    sample.channels = 1;
    sample.sampleRate = kRate;
    sample.interpolation = kInterpHermite;
    EngineConfig config;
    config.slots[0].sampleLengthSmpl = frames;
    config.slots[0].sampleEndSmpl = frames;
    config.slots[0].eqOn = true;
    config.slots[0].eqBands[1] = EqBandConfig{true, 10000, 120, 1000};
    SamplerEngine engine;
    engine.SetHostSampleRate(kRate);
    engine.SetConfig(config);
    engine.SetSlotSample(0, sample);
    engine.NoteOn(0, config.slots[0].key, 127);
    std::vector<float> outL(4096, 0.0f), outR(4096, 0.0f);
    engine.RenderAdd(outL.data(), outR.data(), 4096);
    std::vector<float> tapIn(2048), tapOut(2048);
    OXO_EXPECT_EQ(engine.ReadAnalyzer(kAnalyzerTapIn, tapIn.data(), 2048), 2048);
    for (float v : tapIn) OXO_EXPECT(v == 0.0f); // not armed during that block
    std::fill(outL.begin(), outL.end(), 0.0f);
    std::fill(outR.begin(), outR.end(), 0.0f);
    engine.RenderAdd(outL.data(), outR.data(), 4096); // armed by the read above
    engine.ReadAnalyzer(kAnalyzerTapIn, tapIn.data(), 2048);
    engine.ReadAnalyzer(kAnalyzerTapOut, tapOut.data(), 2048);
    double rmsIn = 0.0, rmsOut = 0.0;
    for (int i = 0; i < 2048; ++i) { rmsIn += tapIn[(size_t)i] * tapIn[(size_t)i]; rmsOut += tapOut[(size_t)i] * tapOut[(size_t)i]; }
    rmsIn = std::sqrt(rmsIn / 2048); rmsOut = std::sqrt(rmsOut / 2048);
    OXO_EXPECT_NEAR(rmsIn, 0.25 / std::sqrt(2.0), 0.01);
    OXO_EXPECT_NEAR(20.0 * std::log10(rmsOut / rmsIn), 12.0, 0.5);
}

OXO_TEST(EqRoundTripsThroughPresetJsonAndConfigBuffer) {
    SamplePresetDoc doc;
    doc.slots[0].eqOn = true;
    doc.slots[0].eqBands[0] = EqBandConfig{true, 825, -45, 1200};
    doc.slots[0].eqBands[3] = EqBandConfig{false, 123450, 200, 100};
    doc.slots[0].eqGainDeciDb = -35;
    doc.slots[0].eqLfoSpeed = 63;
    doc.slots[0].eqLfoDepth = 40;
    const std::string json = EncodeSamplePresetJSON(doc);
    SamplePresetDoc back;
    OXO_EXPECT(Decode(json, back));
    OXO_EXPECT(back.slots[0].eqOn);
    OXO_EXPECT_EQ(back.slots[0].eqGainDeciDb, -35);
    OXO_EXPECT_EQ(back.slots[0].eqLfoSpeed, 63);
    OXO_EXPECT_EQ(back.slots[0].eqLfoDepth, 40);
    OXO_EXPECT(back.slots[0].eqBands[0] == doc.slots[0].eqBands[0]);
    OXO_EXPECT(back.slots[0].eqBands[3] == doc.slots[0].eqBands[3]);
    OXO_EXPECT(back.slots[0].eqBands[1] == doc.slots[0].eqBands[1]);
    // A preset without the object keeps the defaults.
    SamplePresetDoc plain;
    OXO_EXPECT(Decode("{\"format\":\"oxo_simple_preset\",\"slot\":{}}", plain));
    OXO_EXPECT(!plain.slots[0].eqOn);
    OXO_EXPECT_EQ(plain.slots[0].eqGainDeciDb, 0);
    OXO_EXPECT_EQ(plain.slots[0].eqLfoSpeed, kEqLfoSpeedDefault);
    OXO_EXPECT_EQ(plain.slots[0].eqLfoDepth, 0);
    OXO_EXPECT_EQ(plain.slots[0].eqBands[2].freqDeciHz, kEqDefaultFreqDeciHz[2]);
    OXO_EXPECT_EQ(plain.slots[0].eqBands[2].qMilli, kEqQPeakDefaultMilli);
    OXO_EXPECT_EQ(plain.slots[0].eqBands[3].qMilli, kEqQShelfDefaultMilli);
    // Config buffer: the engine sees the same fields.
    const auto values = EncodeConfigBuffer(doc);
    EngineConfig config;
    OXO_EXPECT(DecodeConfigBuffer(values.data(), (std::int32_t)values.size(), config));
    OXO_EXPECT(config.slots[0].eqOn);
    OXO_EXPECT_EQ(config.slots[0].eqGainDeciDb, -35);
    OXO_EXPECT_EQ(config.slots[0].eqLfoSpeed, 63);
    OXO_EXPECT_EQ(config.slots[0].eqLfoDepth, 40);
    OXO_EXPECT(config.slots[0].eqBands[0] == doc.slots[0].eqBands[0]);
    OXO_EXPECT(config.slots[0].eqBands[3] == doc.slots[0].eqBands[3]);
    // Sanitize clamps a wild band (and the output gain / LFO knobs) into range.
    config.slots[0].eqBands[3].qMilli = 50000;
    config.slots[0].eqBands[3].freqDeciHz = 1;
    config.slots[0].eqGainDeciDb = -900;
    config.slots[0].eqLfoDepth = 250;
    SanitizeSlotConfig(config.slots[0]);
    OXO_EXPECT_EQ(config.slots[0].eqBands[3].qMilli, kEqQMaxMilli);
    OXO_EXPECT_EQ(config.slots[0].eqBands[3].freqDeciHz, kEqFreqMinDeciHz);
    OXO_EXPECT_EQ(config.slots[0].eqGainDeciDb, -kEqOutGainMaxDeciDb);
    OXO_EXPECT_EQ(config.slots[0].eqLfoDepth, 100);
}

// The EQ LFO: free running on band 3's frequency, inert at DEPTH 0 / EQ OFF
// / band 3 silent, and bounded by DEPTH once it runs.
OXO_TEST(EqLfoMovesBandThreeOnlyWhileAudible) {
    StereoEq eq;
    eq.Prepare(kRate);
    EqBandConfig bands[kEqBandCount];
    DefaultBands(bands);
    bands[kEqLfoBand].on = true;
    bands[kEqLfoBand].gainDeciDb = 120;
    std::vector<float> l(4096, 0.0f), r(4096, 0.0f);
    // DEPTH 0: never moves. EQ OFF with depth: never moves. Band 3 at rest: never moves.
    eq.SetConfig(true, bands, 0, 50, 0);
    eq.Process(l.data(), r.data(), 4096);
    OXO_EXPECT_EQ(eq.LfoOctaves(), 0.0);
    eq.SetConfig(false, bands, 0, 50, 100);
    eq.Process(l.data(), r.data(), 4096);
    eq.Process(l.data(), r.data(), 4096);
    OXO_EXPECT_EQ(eq.LfoOctaves(), 0.0);
    bands[kEqLfoBand].gainDeciDb = 0;
    eq.SetConfig(true, bands, 0, 50, 100);
    eq.Process(l.data(), r.data(), 4096);
    eq.Process(l.data(), r.data(), 4096);
    OXO_EXPECT_EQ(eq.LfoOctaves(), 0.0);
    // Live: SPEED 100 = 25 Hz, so a 4096-frame block at 48 kHz spans ~2
    // cycles — the offset is visited on both sides of 0 and never past DEPTH.
    bands[kEqLfoBand].gainDeciDb = 120;
    eq.SetConfig(true, bands, 0, 100, 50);
    double lo = 0.0, hi = 0.0;
    for (int i = 0; i < 64; ++i) {
        eq.Process(l.data(), r.data(), 64);
        lo = std::min(lo, eq.LfoOctaves());
        hi = std::max(hi, eq.LfoOctaves());
    }
    const double maxOctaves = 0.5 * kEqLfoDepthMaxOctaves;
    OXO_EXPECT(lo < -0.9 * maxOctaves);
    OXO_EXPECT(hi > 0.9 * maxOctaves);
    OXO_EXPECT(lo >= -maxOctaves - 1e-9);
    OXO_EXPECT(hi <= maxOctaves + 1e-9);
    // The engine hands the slot's LFO out for the dialog's curve.
    SamplerEngine engine;
    engine.SetHostSampleRate(kRate);
    OXO_EXPECT_EQ(engine.EqLfoOctaves(0), 0.0);
    OXO_EXPECT_EQ(engine.EqLfoOctaves(-1), 0.0);
}

// LOW CUT: a 36 dB/oct Butterworth highpass — -3 dB at the cutoff, ~-36 dB
// an octave below, flat above; OFF (or the EQ OFF) = not run at all; OFF
// again sweeps away and the EQ goes back to rest.
OXO_TEST(EqLowCutIsA36DbPerOctaveButterworthHighpass) {
    EqBandConfig bands[kEqBandCount];
    DefaultBands(bands);
    {
        StereoEq eq;
        eq.Prepare(kRate);
        eq.SetConfig(false, bands, 0, kEqLfoSpeedDefault, 0, true, 2000);
        OXO_EXPECT(!eq.Active()); // the EQ's ON gates it
    }
    auto gainAt = [&](double freq) {
        StereoEq eq;
        eq.Prepare(kRate);
        eq.SetConfig(true, bands, 0, kEqLfoSpeedDefault, 0, true, 2000); // 200 Hz
        OXO_EXPECT(eq.Active());
        return GainDb(eq, freq);
    };
    OXO_EXPECT_NEAR(gainAt(200.0), -3.01, 0.3);
    OXO_EXPECT_NEAR(gainAt(100.0), -36.1, 1.5);
    OXO_EXPECT_NEAR(gainAt(2000.0), 0.0, 0.05);

    StereoEq eq;
    eq.Prepare(kRate);
    eq.SetConfig(true, bands, 0, kEqLfoSpeedDefault, 0, true, 2000);
    OXO_EXPECT(GainDb(eq, 100.0) < -30.0);
    eq.SetConfig(true, bands, 0, kEqLfoSpeedDefault, 0, false, 2000);
    OXO_EXPECT_NEAR(GainDb(eq, 100.0), 0.0, 0.05);
    OXO_EXPECT(!eq.Active());
}

OXO_TEST(EqLowCutRoundTripsThroughTheSlotJson) {
    SamplePresetDoc doc;
    doc.slots[0].eqLowCutOn = true;
    doc.slots[0].eqLowCutFreqDeciHz = 1234;
    SamplePresetDoc decoded;
    OXO_EXPECT(Decode(EncodeSamplePresetJSON(doc), decoded));
    OXO_EXPECT(decoded.slots[0].eqLowCutOn);
    OXO_EXPECT_EQ(decoded.slots[0].eqLowCutFreqDeciHz, 1234);
    // A fresh slot: OFF at the default frequency.
    SamplePresetDoc fresh;
    OXO_EXPECT(Decode(EncodeSamplePresetJSON(SamplePresetDoc{}), fresh));
    OXO_EXPECT(!fresh.slots[0].eqLowCutOn);
    OXO_EXPECT_EQ(fresh.slots[0].eqLowCutFreqDeciHz, kEqLowCutDefaultFreqDeciHz);
}
