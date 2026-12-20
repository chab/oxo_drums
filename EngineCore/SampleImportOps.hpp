#pragma once

// Importing an ARBITRARY audio file into a slot, in portable C++.
//
// The mac does this with AVFoundation (`SampleFileIO.loadMonoRaw` +
// `AVAudioConverter`, driven by `SampleLibrary.importSample`), which Windows
// has no equivalent of. The PIPELINE is the mac's, step for step:
//
//   read mono (mix / left / right)  ->  clip to maxSeconds AT THE SOURCE RATE
//   ->  resample to 32 kHz  ->  12-bit quantize  ->  minimal mono WAV
//
// Clipping before the resample is deliberate on both sides: resampling ten
// minutes of audio to keep thirty seconds of it would cost minutes of float
// buffers for nothing.
//
// TWO honest differences from the mac, both documented at their site:
//   - FORMAT SUPPORT is RIFF/WAVE only (PCM 8/16/24/32-bit, IEEE float
//     32/64-bit, any channel count, WAVE_FORMAT_EXTENSIBLE). AVAudioFile also
//     reads aiff/caf/mp3/m4a/flac; those need a codec Windows does not ship.
//   - the RESAMPLER is a box-filtered linear interpolator, not Apple's. It
//     pre-averages when downsampling (which is what keeps 44.1 kHz material
//     from aliasing into the 32 kHz library rate) but it is not the same
//     filter, so a file imported on Windows is CLOSE to, not identical with,
//     the same file imported on a mac. Presets stay compatible either way —
//     what lands in the document is a plain WAV.

#include "SampleQuant.hpp"
#include "SampleWaveCodec.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

namespace oxo {
namespace sampler {

// The library rate every imported sample lands at
// (`SampleLibrary.factorySampleRate`).
inline constexpr int kImportSampleRate = 44100;
// `SamplePreset.maxSampleSeconds`: a slot's audio is embedded in the preset AND
// in the host session, and every AUv3 instance shares one footprint.
inline constexpr int kImportMaxSeconds = 30;

// Which channel(s) of the source become the mono sample
// (`SampleFileIO.ChannelSelection`).
enum class ImportChannel { kMix, kLeft, kRight };

struct MonoAudio {
    std::vector<float> samples;
    double sampleRate = 0.0;
};

struct ImportedSample {
    std::vector<std::uint8_t> wav; // library format, ready for the document
    int frameCount = 0;
    bool truncated = false;        // hit the length cap
};

namespace detail {

inline std::uint16_t ReadU16(const std::uint8_t *data) {
    return (std::uint16_t)((std::uint16_t)data[0] | ((std::uint16_t)data[1] << 8));
}
inline std::uint32_t ReadU32(const std::uint8_t *data) {
    return (std::uint32_t)data[0] | ((std::uint32_t)data[1] << 8) |
           ((std::uint32_t)data[2] << 16) | ((std::uint32_t)data[3] << 24);
}

// One interleaved frame's channel value, whatever the container holds.
inline float SampleAt(const std::uint8_t *data, std::size_t index, std::uint16_t bitsPerSample,
                      bool isFloat) {
    if (isFloat) {
        if (bitsPerSample == 64) {
            std::uint64_t bits = 0;
            std::memcpy(&bits, data + index * 8, 8);
            double value = 0.0;
            std::memcpy(&value, &bits, 8);
            return (float)value;
        }
        float value = 0.0f;
        std::memcpy(&value, data + index * 4, 4);
        return value;
    }
    switch (bitsPerSample) {
        case 8: {
            // 8-bit PCM is UNSIGNED, 128 = silence.
            return ((float)data[index] - 128.0f) / 128.0f;
        }
        case 16: {
            const std::int16_t value = (std::int16_t)ReadU16(data + index * 2);
            return (float)value / 32768.0f;
        }
        case 24: {
            const std::uint8_t *p = data + index * 3;
            std::int32_t value = (std::int32_t)((std::uint32_t)p[0] << 8 |
                                                (std::uint32_t)p[1] << 16 |
                                                (std::uint32_t)p[2] << 24);
            value >>= 8; // sign-extend the 24-bit value
            return (float)value / 8388608.0f;
        }
        case 32: {
            const std::int32_t value = (std::int32_t)ReadU32(data + index * 4);
            return (float)((double)value / 2147483648.0);
        }
        default: return 0.0f;
    }
}

} // namespace detail

// RIFF/WAVE -> mono floats at the file's NATIVE rate, un-quantized (the mac
// quantizes after resampling, so this must not).
inline std::optional<MonoAudio> DecodeWavToMono(const std::uint8_t *data, std::size_t length,
                                                ImportChannel channel) {
    if (data == nullptr || length < 44) return std::nullopt;
    if (std::memcmp(data, "RIFF", 4) != 0 || std::memcmp(data + 8, "WAVE", 4) != 0) {
        return std::nullopt;
    }
    std::uint16_t format = 0;
    std::uint16_t channels = 0;
    std::uint16_t bitsPerSample = 0;
    std::uint32_t sampleRate = 0;
    const std::uint8_t *audio = nullptr;
    std::size_t audioBytes = 0;
    std::size_t offset = 12;
    while (offset + 8 <= length) {
        const std::uint8_t *id = data + offset;
        const std::uint32_t chunkSize = detail::ReadU32(data + offset + 4);
        const std::size_t body = offset + 8;
        if (body > length) break;
        const std::size_t available = std::min((std::size_t)chunkSize, length - body);
        if (std::memcmp(id, "fmt ", 4) == 0 && available >= 16) {
            format = detail::ReadU16(data + body);
            channels = detail::ReadU16(data + body + 2);
            sampleRate = detail::ReadU32(data + body + 4);
            bitsPerSample = detail::ReadU16(data + body + 14);
            // WAVE_FORMAT_EXTENSIBLE hides the real format in the GUID's first
            // two bytes (1 = PCM, 3 = float).
            if (format == 0xFFFE && available >= 40) {
                format = detail::ReadU16(data + body + 24);
            }
        } else if (std::memcmp(id, "data", 4) == 0) {
            audio = data + body;
            audioBytes = available;
        }
        offset = body + chunkSize + (chunkSize & 1u); // chunks are word-aligned
    }
    if (audio == nullptr || channels == 0 || sampleRate == 0) return std::nullopt;
    const bool isFloat = format == 3;
    if (format != 1 && !isFloat) return std::nullopt;
    if (bitsPerSample != 8 && bitsPerSample != 16 && bitsPerSample != 24 &&
        bitsPerSample != 32 && !(isFloat && bitsPerSample == 64)) {
        return std::nullopt;
    }
    const std::size_t bytesPerSample = (std::size_t)bitsPerSample / 8;
    const std::size_t frames = audioBytes / (bytesPerSample * (std::size_t)channels);
    if (frames == 0) return std::nullopt;

    MonoAudio mono;
    mono.sampleRate = (double)sampleRate;
    mono.samples.resize(frames, 0.0f);
    if (channel == ImportChannel::kMix) {
        const float gain = 1.0f / (float)channels;
        for (std::size_t frame = 0; frame < frames; ++frame) {
            float sum = 0.0f;
            for (std::uint16_t c = 0; c < channels; ++c) {
                sum += detail::SampleAt(audio, frame * channels + c, bitsPerSample, isFloat);
            }
            mono.samples[frame] = sum * gain;
        }
    } else {
        // RIGHT falls back to channel 0 on a mono file, like the mac.
        const std::size_t index =
            channel == ImportChannel::kRight ? std::min<std::size_t>(1, channels - 1) : 0;
        for (std::size_t frame = 0; frame < frames; ++frame) {
            mono.samples[frame] =
                detail::SampleAt(audio, frame * channels + index, bitsPerSample, isFloat);
        }
    }
    return mono;
}

// Mono resample to `targetRate`. Linear interpolation, plus a box average over
// the source span of each output sample when DOWNsampling — without it, 44.1 or
// 48 kHz material folds its top octave back into the 32 kHz library rate as
// aliasing (the LOFI grain is supposed to come from the 12-bit step, not from
// import artefacts).
inline float Sinc(float x) {
    if (x == 0.0f) return 1.0f;
    const float pix = 3.14159265358979323846f * x;
    return std::sin(pix) / pix;
}

inline float Lanczos(float x, int a) {
    if (x <= -a || x >= a) return 0.0f;
    return Sinc(x) * Sinc(x / (float)a);
}

// Windowed-sinc (Lanczos-8) resample. Used for HIFI 44.1 import so
// downsampling anti-aliases instead of Sample's box-filter drop.
inline MonoAudio ResampleMonoSinc(const MonoAudio &input, double targetRate) {
    MonoAudio out;
    out.sampleRate = targetRate;
    if (input.samples.empty() || input.sampleRate <= 0.0 || targetRate <= 0.0) return out;
    const std::size_t count = input.samples.size();
    if (std::fabs(input.sampleRate - targetRate) < 0.5) {
        out.samples = input.samples;
        return out;
    }
    const double step = input.sampleRate / targetRate;
    const std::size_t outCount = std::max((std::size_t)1, (std::size_t)std::lround((double)count / step));
    out.samples.resize(outCount, 0.0f);
    constexpr int kA = 8;
    for (std::size_t i = 0; i < outCount; ++i) {
        const double pos = (double)i * step;
        const int center = (int)std::floor(pos);
        double acc = 0.0;
        double wsum = 0.0;
        for (int k = -kA + 1; k <= kA; ++k) {
            const int at = center + k;
            if (at < 0 || (std::size_t)at >= count) continue;
            const float w = Lanczos((float)(pos - (double)at), kA);
            acc += (double)input.samples[(std::size_t)at] * (double)w;
            wsum += (double)w;
        }
        out.samples[i] = (float)(wsum > 1e-12 ? acc / wsum : 0.0);
    }
    return out;
}

inline MonoAudio ResampleMono(const MonoAudio &input, double targetRate) {
    if (input.samples.empty() || input.sampleRate <= 0.0 || targetRate <= 0.0) return input;
    if (std::abs(input.sampleRate - targetRate) < 0.5) return input;
    const double step = input.sampleRate / targetRate;
    const std::size_t count = input.samples.size();
    const std::size_t outCount =
        (std::size_t)std::max(1.0, std::ceil((double)count / step));
    MonoAudio out;
    out.sampleRate = targetRate;
    out.samples.resize(outCount, 0.0f);
    const int window = step > 1.0 ? (int)std::floor(step) : 1;
    for (std::size_t i = 0; i < outCount; ++i) {
        const double pos = (double)i * step;
        const std::size_t index = std::min((std::size_t)pos, count - 1);
        if (window <= 1) {
            const std::size_t next = std::min(index + 1, count - 1);
            const double frac = pos - (double)index;
            out.samples[i] = (float)((double)input.samples[index] * (1.0 - frac) +
                                     (double)input.samples[next] * frac);
            continue;
        }
        double sum = 0.0;
        int taken = 0;
        for (int k = 0; k < window; ++k) {
            const std::size_t at = index + (std::size_t)k;
            if (at >= count) break;
            sum += (double)input.samples[at];
            ++taken;
        }
        out.samples[i] = (float)(taken > 0 ? sum / (double)taken : 0.0);
    }
    return out;
}

// The whole import (mac `SampleLibrary.importSample`): mono, clipped,
// resampled, quantized, wrapped in the library's own WAV.
inline std::optional<ImportedSample> ImportWavForSlot(const std::uint8_t *data,
                                                      std::size_t length, ImportChannel channel,
                                                      int maxSeconds = kImportMaxSeconds,
                                                      int targetRate = kImportSampleRate) {
    auto mono = DecodeWavToMono(data, length, channel);
    if (!mono) return std::nullopt;
    const auto lengthCap = [&](std::size_t frames, double rate) -> std::optional<std::size_t> {
        const std::size_t cap =
            (std::size_t)std::lround((double)maxSeconds * std::max(rate, 1.0));
        return frames > cap ? std::optional<std::size_t>(cap) : std::nullopt;
    };
    bool truncated = false;
    if (auto cap = lengthCap(mono->samples.size(), mono->sampleRate)) {
        mono->samples.resize(*cap);
        truncated = true;
    }
    MonoAudio converted = ResampleMonoSinc(*mono, (double)targetRate);
    std::vector<std::int16_t> quantized;
    quantized.reserve(converted.samples.size());
    for (float sample : converted.samples) {
        float s = sample;
        if (s > 1.0f) s = 1.0f;
        if (s < -1.0f) s = -1.0f;
        quantized.push_back((std::int16_t)std::lround(s * 32767.0f));
    }
    // The rate conversion rounds up: shave the odd extra frame.
    if (auto overshoot = lengthCap(quantized.size(), (double)targetRate)) {
        quantized.resize(*overshoot);
    }
    if (quantized.empty()) return std::nullopt;
    ImportedSample imported;
    imported.frameCount = (int)quantized.size();
    imported.truncated = truncated;
    imported.wav = SampleWaveCodec::WavData(quantized, targetRate);
    return imported;
}

} // namespace sampler
} // namespace oxo
