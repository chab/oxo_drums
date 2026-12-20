#include "TestFramework.hpp"

#include "../EngineCore/EngineCore.hpp"

#include <cmath>

using oxo::sampler::DecodeWavToMono;
using oxo::sampler::ImportChannel;
using oxo::sampler::ImportWavForSlot;
using oxo::sampler::MonoAudio;
using oxo::sampler::ResampleMono;
using oxo::sampler::SampleWaveCodec;

namespace {

void Append16(std::vector<std::uint8_t> &out, std::uint16_t value) {
    out.push_back((std::uint8_t)(value & 0xFF));
    out.push_back((std::uint8_t)((value >> 8) & 0xFF));
}
void Append32(std::vector<std::uint8_t> &out, std::uint32_t value) {
    out.push_back((std::uint8_t)(value & 0xFF));
    out.push_back((std::uint8_t)((value >> 8) & 0xFF));
    out.push_back((std::uint8_t)((value >> 16) & 0xFF));
    out.push_back((std::uint8_t)((value >> 24) & 0xFF));
}
void AppendTag(std::vector<std::uint8_t> &out, const char *tag) {
    out.insert(out.end(), tag, tag + 4);
}

// A WAV builder for the formats the importer claims to read.
std::vector<std::uint8_t> MakeWav(std::uint16_t format, std::uint16_t channels,
                                 std::uint16_t bitsPerSample, std::uint32_t sampleRate,
                                 const std::vector<std::uint8_t> &audio,
                                 bool extensible = false) {
    std::vector<std::uint8_t> wav;
    const std::uint32_t fmtSize = extensible ? 40u : 16u;
    AppendTag(wav, "RIFF");
    Append32(wav, (std::uint32_t)(20 + fmtSize + 8 + audio.size()));
    AppendTag(wav, "WAVE");
    AppendTag(wav, "fmt ");
    Append32(wav, fmtSize);
    Append16(wav, extensible ? 0xFFFE : format);
    Append16(wav, channels);
    Append32(wav, sampleRate);
    Append32(wav, sampleRate * channels * (bitsPerSample / 8u));
    Append16(wav, (std::uint16_t)(channels * (bitsPerSample / 8u)));
    Append16(wav, bitsPerSample);
    if (extensible) {
        Append16(wav, 22);          // cbSize
        Append16(wav, bitsPerSample); // valid bits
        Append32(wav, 0);           // channel mask
        Append16(wav, format);      // the GUID's first two bytes carry the format
        for (int i = 0; i < 14; ++i) wav.push_back(0);
    }
    AppendTag(wav, "data");
    Append32(wav, (std::uint32_t)audio.size());
    wav.insert(wav.end(), audio.begin(), audio.end());
    return wav;
}

std::vector<std::uint8_t> Int16Audio(const std::vector<std::int16_t> &samples) {
    std::vector<std::uint8_t> out;
    for (std::int16_t sample : samples) {
        Append16(out, (std::uint16_t)sample);
    }
    return out;
}

} // namespace

OXO_TEST(SampleImportOps_Decodes16BitStereo) {
    // Frames: (L, R) = (1.0, -1.0), (0.5, 0.5), (0, 0)
    const auto wav = MakeWav(1, 2, 16, 44100,
                             Int16Audio({32767, -32768, 16384, 16384, 0, 0}));
    const auto left = DecodeWavToMono(wav.data(), wav.size(), ImportChannel::kLeft);
    OXO_EXPECT(left.has_value());
    if (!left) return;
    OXO_EXPECT_EQ(left->samples.size(), (std::size_t)3);
    OXO_EXPECT_NEAR(left->sampleRate, 44100.0, 1e-9);
    OXO_EXPECT_NEAR(left->samples[0], 1.0f, 1e-4);
    OXO_EXPECT_NEAR(left->samples[1], 0.5f, 1e-4);

    const auto right = DecodeWavToMono(wav.data(), wav.size(), ImportChannel::kRight);
    OXO_EXPECT(right.has_value());
    if (!right) return;
    OXO_EXPECT_NEAR(right->samples[0], -1.0f, 1e-4);

    // MIX averages the channels: (1 + -1) / 2 = 0.
    const auto mix = DecodeWavToMono(wav.data(), wav.size(), ImportChannel::kMix);
    OXO_EXPECT(mix.has_value());
    if (!mix) return;
    OXO_EXPECT_NEAR(mix->samples[0], 0.0f, 1e-4);
    OXO_EXPECT_NEAR(mix->samples[1], 0.5f, 1e-4);
}

// RIGHT on a mono file falls back to channel 0 instead of failing (mac
// `min(1, channelCount - 1)`).
OXO_TEST(SampleImportOps_RightChannelFallsBackOnMono) {
    const auto wav = MakeWav(1, 1, 16, 32000, Int16Audio({16384, -16384}));
    const auto right = DecodeWavToMono(wav.data(), wav.size(), ImportChannel::kRight);
    OXO_EXPECT(right.has_value());
    if (!right) return;
    OXO_EXPECT_NEAR(right->samples[0], 0.5f, 1e-4);
}

OXO_TEST(SampleImportOps_Decodes8BitUnsigned) {
    // 8-bit PCM is unsigned with 128 as silence.
    const auto wav = MakeWav(1, 1, 8, 22050, {128, 255, 0});
    const auto mono = DecodeWavToMono(wav.data(), wav.size(), ImportChannel::kMix);
    OXO_EXPECT(mono.has_value());
    if (!mono) return;
    OXO_EXPECT_NEAR(mono->samples[0], 0.0f, 1e-4);
    OXO_EXPECT_NEAR(mono->samples[1], 0.9922f, 1e-3);
    OXO_EXPECT_NEAR(mono->samples[2], -1.0f, 1e-4);
}

OXO_TEST(SampleImportOps_Decodes24Bit) {
    // 0x7FFFFF = full positive, 0x800000 = full negative, 0 = silence.
    const std::vector<std::uint8_t> audio = {0xFF, 0xFF, 0x7F, 0x00, 0x00, 0x80, 0, 0, 0};
    const auto wav = MakeWav(1, 1, 24, 48000, audio);
    const auto mono = DecodeWavToMono(wav.data(), wav.size(), ImportChannel::kMix);
    OXO_EXPECT(mono.has_value());
    if (!mono) return;
    OXO_EXPECT_EQ(mono->samples.size(), (std::size_t)3);
    OXO_EXPECT_NEAR(mono->samples[0], 1.0f, 1e-3);
    OXO_EXPECT_NEAR(mono->samples[1], -1.0f, 1e-3);
    OXO_EXPECT_NEAR(mono->samples[2], 0.0f, 1e-6);
}

OXO_TEST(SampleImportOps_DecodesFloat32AndExtensible) {
    std::vector<std::uint8_t> audio;
    for (float value : {0.25f, -0.75f}) {
        std::uint8_t bytes[4];
        std::memcpy(bytes, &value, 4);
        audio.insert(audio.end(), bytes, bytes + 4);
    }
    const auto plain = MakeWav(3, 1, 32, 32000, audio);
    const auto mono = DecodeWavToMono(plain.data(), plain.size(), ImportChannel::kMix);
    OXO_EXPECT(mono.has_value());
    if (mono) {
        OXO_EXPECT_NEAR(mono->samples[0], 0.25f, 1e-6);
        OXO_EXPECT_NEAR(mono->samples[1], -0.75f, 1e-6);
    }
    // WAVE_FORMAT_EXTENSIBLE wrapping the same float data.
    const auto extensible = MakeWav(3, 1, 32, 32000, audio, /*extensible*/ true);
    const auto wrapped = DecodeWavToMono(extensible.data(), extensible.size(),
                                        ImportChannel::kMix);
    OXO_EXPECT(wrapped.has_value());
    if (wrapped) OXO_EXPECT_NEAR(wrapped->samples[0], 0.25f, 1e-6);
}

OXO_TEST(SampleImportOps_RejectsNonWavAndEmptyData) {
    const std::vector<std::uint8_t> garbage(64, 0xAB);
    OXO_EXPECT(!DecodeWavToMono(garbage.data(), garbage.size(), ImportChannel::kMix).has_value());
    OXO_EXPECT(!DecodeWavToMono(nullptr, 0, ImportChannel::kMix).has_value());
    // A well-formed header with no frames is not a sample.
    const auto empty = MakeWav(1, 1, 16, 32000, {});
    OXO_EXPECT(!DecodeWavToMono(empty.data(), empty.size(), ImportChannel::kMix).has_value());
    // An unsupported bit depth (e.g. 12-bit packed) is refused, not guessed at.
    const auto odd = MakeWav(1, 1, 12, 32000, {1, 2, 3, 4});
    OXO_EXPECT(!DecodeWavToMono(odd.data(), odd.size(), ImportChannel::kMix).has_value());
}

// Chunks the importer does not know (LIST, cue, ...) must be skipped, including
// the odd-sized ones that carry a pad byte.
OXO_TEST(SampleImportOps_SkipsUnknownChunks) {
    std::vector<std::uint8_t> wav;
    const std::vector<std::uint8_t> audio = Int16Audio({16384, -16384});
    AppendTag(wav, "RIFF");
    Append32(wav, 0); // size is not trusted by the walk
    AppendTag(wav, "WAVE");
    AppendTag(wav, "LIST");
    Append32(wav, 3);
    wav.push_back('I');
    wav.push_back('N');
    wav.push_back('F');
    wav.push_back(0); // pad byte for the odd size
    AppendTag(wav, "fmt ");
    Append32(wav, 16);
    Append16(wav, 1);
    Append16(wav, 1);
    Append32(wav, 32000);
    Append32(wav, 64000);
    Append16(wav, 2);
    Append16(wav, 16);
    AppendTag(wav, "data");
    Append32(wav, (std::uint32_t)audio.size());
    wav.insert(wav.end(), audio.begin(), audio.end());

    const auto mono = DecodeWavToMono(wav.data(), wav.size(), ImportChannel::kMix);
    OXO_EXPECT(mono.has_value());
    if (!mono) return;
    OXO_EXPECT_EQ(mono->samples.size(), (std::size_t)2);
    OXO_EXPECT_NEAR(mono->samples[0], 0.5f, 1e-4);
}

OXO_TEST(SampleImportOps_ResampleLengthAndPassthrough) {
    MonoAudio input;
    input.sampleRate = 64000.0;
    input.samples.assign(640, 0.5f);
    const MonoAudio down = ResampleMono(input, 32000.0);
    OXO_EXPECT_NEAR(down.sampleRate, 32000.0, 1e-9);
    OXO_EXPECT_EQ(down.samples.size(), (std::size_t)320);
    // A constant signal must survive the box filter untouched.
    OXO_EXPECT_NEAR(down.samples[10], 0.5f, 1e-6);
    // Same rate in and out: the buffer is handed back as-is.
    const MonoAudio same = ResampleMono(input, 64000.0);
    OXO_EXPECT_EQ(same.samples.size(), input.samples.size());
}

// Downsampling must AVERAGE, not just pick: an alternating +1/-1 signal (at
// Nyquist) has to collapse towards silence instead of folding down as a loud
// low tone.
OXO_TEST(SampleImportOps_DownsampleFiltersNyquist) {
    MonoAudio input;
    input.sampleRate = 64000.0;
    input.samples.resize(512);
    for (std::size_t i = 0; i < input.samples.size(); ++i) {
        input.samples[i] = (i % 2 == 0) ? 1.0f : -1.0f;
    }
    const MonoAudio down = ResampleMono(input, 32000.0);
    float peak = 0.0f;
    for (float sample : down.samples) peak = std::max(peak, std::abs(sample));
    OXO_EXPECT(peak < 0.1f);
}

OXO_TEST(SampleImportOps_ImportProducesLibraryFormat) {
    // 1 kHz-ish ramp at 48 kHz, stereo, 16-bit.
    std::vector<std::int16_t> interleaved;
    for (int frame = 0; frame < 4800; ++frame) {
        const std::int16_t value = (std::int16_t)(frame % 1000 * 30);
        interleaved.push_back(value);
        interleaved.push_back((std::int16_t)-value);
    }
    const auto wav = MakeWav(1, 2, 16, 48000, Int16Audio(interleaved));
    const auto imported = ImportWavForSlot(wav.data(), wav.size(), ImportChannel::kLeft);
    OXO_EXPECT(imported.has_value());
    if (!imported) return;
    OXO_EXPECT(!imported->truncated);
    // 4800 frames at 48 kHz = 0.1 s -> 4410 frames at 44.1 kHz.
    OXO_EXPECT_EQ(imported->frameCount, 4410);
    const auto decoded = SampleWaveCodec::Decode(imported->wav);
    OXO_EXPECT(decoded.has_value());
    if (!decoded) return;
    OXO_EXPECT_EQ(decoded->sampleRate, 44100);
    OXO_EXPECT_EQ(decoded->samples.size(), (std::size_t)4410);
}

// The cap is applied AT THE SOURCE RATE (before resampling) and reported, like
// the mac's "Import truncated" alert.
OXO_TEST(SampleImportOps_ImportClipsToMaxSeconds) {
    const int sourceRate = 8000;
    const int seconds = 3;
    std::vector<std::int16_t> samples((std::size_t)(sourceRate * seconds), 1024);
    const auto wav = MakeWav(1, 1, 16, (std::uint32_t)sourceRate, Int16Audio(samples));
    const auto imported =
        ImportWavForSlot(wav.data(), wav.size(), ImportChannel::kMix, /*maxSeconds*/ 1);
    OXO_EXPECT(imported.has_value());
    if (!imported) return;
    OXO_EXPECT(imported->truncated);
    // One second at the 44.1 kHz library rate, never more.
    OXO_EXPECT_EQ(imported->frameCount, 44100);
}

OXO_TEST(SampleImportOps_ImportRejectsUnreadableFile) {
    const std::vector<std::uint8_t> garbage(128, 0x00);
    OXO_EXPECT(
        !ImportWavForSlot(garbage.data(), garbage.size(), ImportChannel::kMix).has_value());
}
