#include "TestFramework.hpp"

#include "../EngineCore/EngineCore.hpp"

using oxo::sampler::BakedExportSamples;
using oxo::sampler::LofiResample;
using oxo::sampler::NormalizedDisplayFileName;
using oxo::sampler::NormalizedSampleBounds;
using oxo::sampler::ScaledByBufferRatio;
using oxo::sampler::SliceSamples;

namespace {

// Edges on purpose: full scale both ways, off-12-bit-grid values, sign flips.
const std::vector<int16_t> kInput = {0,   1000,   -1000, 32767, -32768, 7,    -7,   24000,
                                     -24000, 15, 137,   -137,  4095,   -4096, 300, -300};

// REFERENCE OUTPUT produced by running Shared/SampleStore.swift's own
// `lofiResample` (copied verbatim into a scratch Swift script) over kInput.
// This is the parity contract: the mac keeps its Swift copy, so any drift in
// the rounding, the 12-bit snap or the output length shows up here.
const std::vector<int16_t> kSwiftStep2 = {0, -1008, -32768, 0, -24000, 144, 4096, 304};
const std::vector<int16_t> kSwiftStep32 = {0, 19664, 9600, 96, -2464};
// 2^(3/12) — the "SAVE RAM in the 80s" trick's step.
const std::vector<int16_t> kSwiftStepSaveRam = {0,      624, 11776, -4432, -7968, 0, 17504,
                                               -16208, 80,  -48,   3632,  -3744, 144};

void ExpectSamples(const std::vector<int16_t> &actual, const std::vector<int16_t> &expected) {
    OXO_EXPECT_EQ(actual.size(), expected.size());
    if (actual.size() != expected.size()) return;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        OXO_EXPECT_EQ(actual[i], expected[i]);
    }
}

} // namespace

OXO_TEST(SampleEditOps_LofiResampleMatchesSwift) {
    ExpectSamples(LofiResample(kInput, 2.0), kSwiftStep2);
    ExpectSamples(LofiResample(kInput, 3.2), kSwiftStep32);
    ExpectSamples(LofiResample(kInput, 1.189207115002721), kSwiftStepSaveRam);
}

// Every output sample must sit on the 12-bit grid: that snap IS the LOFI
// character, and dropping it would quietly turn the buttons into a plain
// resampler.
OXO_TEST(SampleEditOps_LofiResampleStaysOnThe12BitGrid) {
    const auto out = LofiResample(kInput, 1.7);
    OXO_EXPECT(!out.empty());
    for (int16_t value : out) {
        OXO_EXPECT_EQ(value % 16, 0);
    }
}

OXO_TEST(SampleEditOps_LofiResampleRejectsDegenerateInput) {
    ExpectSamples(LofiResample(kInput, 0.0), kInput);
    ExpectSamples(LofiResample(kInput, -1.0), kInput);
    const std::vector<int16_t> single = {123};
    ExpectSamples(LofiResample(single, 2.0), single);
    OXO_EXPECT(LofiResample({}, 2.0).empty());
}

// Upsampling is allowed (step < 1) and lengthens the buffer; the dialog only
// offers rates below the source, but the maths must not depend on that.
OXO_TEST(SampleEditOps_LofiResampleLengthFollowsStep) {
    OXO_EXPECT_EQ(LofiResample(kInput, 2.0).size(), (std::size_t)8);
    OXO_EXPECT_EQ(LofiResample(kInput, 0.5).size(), (std::size_t)32);
}

// REFERENCE OUTPUT from the same kind of scratch run of the Swift original
// (`SampleStore.bakedExportWav`'s sample maths) over kInput: 22050 Hz doubles
// nearest-neighbour to 44100, +6 dB clips full-scale values, -12 dB and the
// at/above-44.1 pass-through leave the length and rate alone.
OXO_TEST(SampleEditOps_BakedExportMatchesSwift) {
    const std::vector<int16_t> kSwiftUp22050 = {
        0,      0,      1000,   1000,   -1000,  -1000,  32767, 32767, -32768, -32768, 7,
        7,      -7,     -7,     24000,  24000,  -24000, -24000, 15,   15,     137,    137,
        -137,   -137,   4095,   4095,   -4096,  -4096,  300,   300,   -300,   -300};
    const std::vector<int16_t> kSwiftUp22050Gain6 = {
        0,      0,      1995,   1995,   -1995,  -1995,  32767, 32767, -32768, -32768, 14,
        14,     -14,    -14,    32767,  32767,  -32768, -32768, 30,   30,     273,    273,
        -273,   -273,   8171,   8171,   -8173,  -8173,  599,   599,   -599,   -599};
    const std::vector<int16_t> kSwiftFlatGainMinus12 = {
        0, 251, -251, 8231, -8231, 2, -2, 6029, -6029, 4, 34, -34, 1029, -1029, 75, -75};
    const std::vector<int16_t> kSwift48kGain6 = {
        0,   1995, -1995, 32767, -32768, 14,   -14,   32767,
        -32768, 30, 273,  -273,  8171,   -8173, 599,  -599};

    const auto up = BakedExportSamples(kInput, 22050, 0);
    OXO_EXPECT_EQ(up.sampleRate, 44100);
    ExpectSamples(up.samples, kSwiftUp22050);

    const auto upGain = BakedExportSamples(kInput, 22050, 6);
    OXO_EXPECT_EQ(upGain.sampleRate, 44100);
    ExpectSamples(upGain.samples, kSwiftUp22050Gain6);

    const auto flat = BakedExportSamples(kInput, 44100, -12);
    OXO_EXPECT_EQ(flat.sampleRate, 44100);
    ExpectSamples(flat.samples, kSwiftFlatGainMinus12);

    // Above 44.1 kHz the rate is kept, only gain applies.
    const auto hi = BakedExportSamples(kInput, 48000, 6);
    OXO_EXPECT_EQ(hi.sampleRate, 48000);
    ExpectSamples(hi.samples, kSwift48kGain6);

    // 8 kHz -> 44.1 kHz length follows round(n * 44100 / 8000).
    OXO_EXPECT_EQ(BakedExportSamples(kInput, 8000, 0).samples.size(), (std::size_t)88);

    // Identity: no resample, no gain.
    const auto plain = BakedExportSamples(kInput, 44100, 0);
    OXO_EXPECT_EQ(plain.sampleRate, 44100);
    ExpectSamples(plain.samples, kInput);

    OXO_EXPECT(BakedExportSamples({}, 22050, 6).samples.empty());
}

OXO_TEST(SampleEditOps_NormalizedSampleBounds) {
    // No audio: everything is zero and the dialog draws nothing.
    const auto empty = NormalizedSampleBounds(0, 10, 20);
    OXO_EXPECT_EQ(empty.totalLength, 0);
    OXO_EXPECT_EQ(empty.start, 0);
    OXO_EXPECT_EQ(empty.end, 0);

    const auto plain = NormalizedSampleBounds(100, 10, 90);
    OXO_EXPECT_EQ(plain.totalLength, 100);
    OXO_EXPECT_EQ(plain.start, 10);
    OXO_EXPECT_EQ(plain.end, 90);

    // Out of range both ways.
    const auto clamped = NormalizedSampleBounds(100, -5, 500);
    OXO_EXPECT_EQ(clamped.start, 0);
    OXO_EXPECT_EQ(clamped.end, 100);

    // start AT the end of the buffer: it steps back one sample and end follows.
    const auto atEnd = NormalizedSampleBounds(100, 100, 100);
    OXO_EXPECT_EQ(atEnd.start, 99);
    OXO_EXPECT_EQ(atEnd.end, 100);

    // Inverted markers: end is pushed one past start.
    const auto inverted = NormalizedSampleBounds(100, 60, 20);
    OXO_EXPECT_EQ(inverted.start, 60);
    OXO_EXPECT_EQ(inverted.end, 61);

    // A one-sample buffer still yields a usable [0, 1) window.
    const auto tiny = NormalizedSampleBounds(1, 1, 1);
    OXO_EXPECT_EQ(tiny.start, 0);
    OXO_EXPECT_EQ(tiny.end, 1);
}

OXO_TEST(SampleEditOps_SliceSamples) {
    ExpectSamples(SliceSamples(kInput, 2, 5), {-1000, 32767, -32768});
    // Clamps like the Swift trim: past the end, inverted, and empty input.
    ExpectSamples(SliceSamples(kInput, 14, 999), {300, -300});
    OXO_EXPECT_EQ(SliceSamples(kInput, 9, 9).size(), (std::size_t)1);
    OXO_EXPECT(SliceSamples({}, 0, 4).empty());
    // A whole-buffer slice is the buffer.
    ExpectSamples(SliceSamples(kInput, 0, (int)kInput.size()), kInput);
}

OXO_TEST(SampleEditOps_ScaledByBufferRatio) {
    OXO_EXPECT_EQ(ScaledByBufferRatio(100, 0.5), 50);
    OXO_EXPECT_EQ(ScaledByBufferRatio(101, 0.5), 51); // .5 rounds away from zero, like Swift
    OXO_EXPECT_EQ(ScaledByBufferRatio(0, 0.25), 0);
    OXO_EXPECT_EQ(ScaledByBufferRatio(1000, 1.0), 1000);
}

// Reference strings from the same scratch run of the Swift original.
OXO_TEST(SampleEditOps_NormalizedDisplayFileNameMatchesSwift) {
    OXO_EXPECT(NormalizedDisplayFileName("/Users/me/Sounds/Kick 01.wav") == "Kick 01");
    OXO_EXPECT(NormalizedDisplayFileName("C:\\Samples\\Snare.WAV") == "Snare");
    OXO_EXPECT(NormalizedDisplayFileName("  padded name.aif  ") == "padded name");
    OXO_EXPECT(NormalizedDisplayFileName(".hidden") == ".hidden");
    OXO_EXPECT(NormalizedDisplayFileName("no-extension") == "no-extension");
    OXO_EXPECT(NormalizedDisplayFileName("a.b.c.wav") == "a.b.c");
    OXO_EXPECT(NormalizedDisplayFileName("").empty());
    OXO_EXPECT(NormalizedDisplayFileName("   ").empty());
}

OXO_TEST(SampleEditOps_NormalizedDisplayFileNameCapsAt80) {
    const std::string longName(200, 'x');
    OXO_EXPECT_EQ(NormalizedDisplayFileName(longName).size(), (std::size_t)80);
}
