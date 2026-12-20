#pragma once

// In-memory encode/decode of the embedded sample format. HD: audio is kept
// at the SOURCE's rate and never requantized — the writer emits 32-bit float
// WAV (rate in the header), the reader takes any RIFF/WAVE PCM (8/16/24/32-bit
// int, 32/64-bit float, plain or EXTENSIBLE) so a file dropped straight from
// a DAW is embedded as is. Every embedded SampleSlot.sample_data blob goes
// through here, so the UI (waveform, trim) and the kernel (load) never touch
// files.
//
// Port of Shared/SampleWaveCodec.swift — keep the two in sync; this is the
// format Windows must decode without AVFoundation/Swift, since
// setState/LoadHostState pushes embedded samples straight into the kernel
// headless (see the "Windows VST3 port" section of AGENTS.md). The 16-bit
// WavData overload is kept for the legacy int16 writers (Windows editor,
// import ops).

#include <cstdint>
#include <cstring>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace oxo {
namespace sampler {

struct DecodedWaveSample {
    std::vector<float> samples; // -1...1, interleaved if channels == 2
    int sampleRate = 0;
    int channels = 1; // 1 or 2

    int FrameCount() const { return (int)(samples.size() / (std::size_t)(channels > 0 ? channels : 1)); }
};

class SampleWaveCodec {
public:
    // ---- Encoding --------------------------------------------------------

    // 32-bit float WAV, mono or stereo interleaved.
    static std::vector<std::uint8_t> WavData(const std::vector<float> &samples,
                                              int sampleRate, int channels = 1) {
        return Encode(reinterpret_cast<const std::uint8_t *>(samples.data()), samples.size() * 4,
                      sampleRate, channels, 3, 32);
    }

    // Legacy 16-bit PCM writer.
    static std::vector<std::uint8_t> WavData(const std::vector<int16_t> &samples,
                                              int sampleRate, int channels = 1) {
        return Encode(reinterpret_cast<const std::uint8_t *>(samples.data()), samples.size() * 2,
                      sampleRate, channels, 1, 16);
    }

    // ---- Decoding ----------------------------------------------------------

    // Tolerant chunk walk over a RIFF/WAVE blob. Integer PCM is scaled to
    // -1...1 (full scale = 2^(bits-1)); a source with more than two channels
    // keeps its first two.
    static std::optional<DecodedWaveSample> Decode(const std::uint8_t *data, std::size_t length) {
        if (data == nullptr || length < 44) {
            return std::nullopt;
        }

        auto u16 = [data](std::size_t offset) -> unsigned {
            return (unsigned)data[offset] | ((unsigned)data[offset + 1] << 8);
        };
        auto u32 = [data](std::size_t offset) -> std::uint32_t {
            return (std::uint32_t)data[offset]
                | ((std::uint32_t)data[offset + 1] << 8)
                | ((std::uint32_t)data[offset + 2] << 16)
                | ((std::uint32_t)data[offset + 3] << 24);
        };
        auto tag = [data](std::size_t offset) -> std::string {
            return std::string(reinterpret_cast<const char *>(data) + offset, 4);
        };

        if (tag(0) != "RIFF" || tag(8) != "WAVE") {
            return std::nullopt;
        }

        int sampleRate = 0;
        int sourceChannels = 0;
        unsigned bitsPerSample = 0;
        bool isFloat = false;
        bool formatValid = false;
        std::size_t pcmStart = 0;
        std::size_t pcmSize = 0;
        bool havePcm = false;

        std::size_t offset = 12;
        while (offset + 8 <= length) {
            const std::string chunkID = tag(offset);
            const std::uint32_t chunkSize = u32(offset + 4);
            const std::size_t bodyStart = offset + 8;
            if (bodyStart + chunkSize > length) {
                break;
            }

            if (chunkID == "fmt " && chunkSize >= 16) {
                unsigned audioFormat = u16(bodyStart);
                sourceChannels = (int)u16(bodyStart + 2);
                sampleRate = (int)u32(bodyStart + 4);
                bitsPerSample = u16(bodyStart + 14);
                // WAVE_FORMAT_EXTENSIBLE hides the real format in the
                // sub-format GUID's first two bytes.
                if (audioFormat == 0xFFFE && chunkSize >= 40) audioFormat = u16(bodyStart + 24);
                isFloat = audioFormat == 3;
                const bool intBits = bitsPerSample == 8 || bitsPerSample == 16 || bitsPerSample == 24 ||
                                     bitsPerSample == 32;
                const bool floatBits = bitsPerSample == 32 || bitsPerSample == 64;
                formatValid = sourceChannels >= 1 &&
                              ((audioFormat == 1 && intBits) || (isFloat && floatBits));
            } else if (chunkID == "data") {
                pcmStart = bodyStart;
                pcmSize = chunkSize;
                havePcm = true;
            }

            // Chunks are word-aligned.
            offset = bodyStart + chunkSize + (chunkSize % 2);
        }

        if (!formatValid || sampleRate <= 0 || !havePcm || pcmSize == 0) {
            return std::nullopt;
        }

        const std::size_t bytesPerValue = bitsPerSample / 8;
        const std::size_t frameBytes = bytesPerValue * (std::size_t)sourceChannels;
        const std::size_t frames = pcmSize / frameBytes;
        if (frames == 0) {
            return std::nullopt;
        }
        const int channels = sourceChannels > 2 ? 2 : sourceChannels;

        auto valueAt = [&](std::size_t byteOffset) -> float {
            const std::uint8_t *p = data + byteOffset;
            if (isFloat) {
                if (bitsPerSample == 64) {
                    double value = 0.0;
                    std::memcpy(&value, p, 8);
                    return (float)value;
                }
                float value = 0.0f;
                std::memcpy(&value, p, 4);
                return value;
            }
            switch (bitsPerSample) {
                case 8: return ((float)p[0] - 128.0f) / 128.0f; // unsigned, 128 = silence
                case 16: return (float)(std::int16_t)u16(byteOffset) / 32768.0f;
                case 24: {
                    std::int32_t value = (std::int32_t)((std::uint32_t)p[0] << 8 |
                                                        (std::uint32_t)p[1] << 16 |
                                                        (std::uint32_t)p[2] << 24);
                    value >>= 8;
                    return (float)value / 8388608.0f;
                }
                default: return (float)((double)(std::int32_t)u32(byteOffset) / 2147483648.0);
            }
        };

        DecodedWaveSample decoded;
        decoded.sampleRate = sampleRate;
        decoded.channels = channels;
        decoded.samples.resize(frames * (std::size_t)channels);
        for (std::size_t frame = 0; frame < frames; ++frame) {
            const std::size_t frameStart = pcmStart + frame * frameBytes;
            for (int channel = 0; channel < channels; ++channel) {
                decoded.samples[frame * (std::size_t)channels + (std::size_t)channel] =
                    valueAt(frameStart + (std::size_t)channel * bytesPerValue);
            }
        }
        return decoded;
    }

    static std::optional<DecodedWaveSample> Decode(const std::vector<std::uint8_t> &data) {
        return Decode(data.data(), data.size());
    }

    // Frames in a RIFF/WAVE blob from its header alone (no sample decode):
    // the round-robin layers' lengths are read this way on every UI pass
    // (Swift twin `SampleWaveCodec.frameCount`). 0 = not a WAV.
    static int FrameCount(const std::uint8_t *data, std::size_t length) {
        if (data == nullptr || length < 44) return 0;
        auto u16 = [data](std::size_t offset) -> unsigned {
            return (unsigned)data[offset] | ((unsigned)data[offset + 1] << 8);
        };
        auto u32 = [data](std::size_t offset) -> std::uint32_t {
            return (std::uint32_t)data[offset] | ((std::uint32_t)data[offset + 1] << 8)
                | ((std::uint32_t)data[offset + 2] << 16) | ((std::uint32_t)data[offset + 3] << 24);
        };
        if (std::memcmp(data, "RIFF", 4) != 0 || std::memcmp(data + 8, "WAVE", 4) != 0) return 0;
        unsigned channels = 0, bitsPerSample = 0;
        std::size_t dataBytes = 0;
        std::size_t offset = 12;
        while (offset + 8 <= length) {
            const std::uint32_t chunkSize = u32(offset + 4);
            const std::size_t bodyStart = offset + 8;
            if (bodyStart + chunkSize > length) break;
            if (std::memcmp(data + offset, "fmt ", 4) == 0 && chunkSize >= 16) {
                channels = u16(bodyStart + 2);
                bitsPerSample = u16(bodyStart + 14);
            } else if (std::memcmp(data + offset, "data", 4) == 0) {
                dataBytes = chunkSize;
            }
            offset = bodyStart + chunkSize + (chunkSize % 2);
        }
        const std::size_t frameBytes = (std::size_t)(bitsPerSample / 8) * channels;
        return frameBytes > 0 ? (int)(dataBytes / frameBytes) : 0;
    }
    static int FrameCount(const std::vector<std::uint8_t> &data) {
        return FrameCount(data.data(), data.size());
    }

    // ---- AIFF (import only) ---------------------------------------------------
    // AIFF / AIFF-C: FORM + COMM (channels, frames, bits, 80-bit rate,
    // AIFC compression: NONE / twos = big-endian int, sowt = little-endian
    // int, fl32 / FL32 / fl64 = float) + SSND (offset, block size). The
    // embedded document format stays WAV: callers re-encode (WavData). A
    // source with more than two channels keeps its first two.
    static bool IsAiff(const std::uint8_t *data, std::size_t length) {
        return data != nullptr && length >= 12 && std::memcmp(data, "FORM", 4) == 0
            && (std::memcmp(data + 8, "AIFF", 4) == 0 || std::memcmp(data + 8, "AIFC", 4) == 0);
    }

    static std::optional<DecodedWaveSample> DecodeAiff(const std::uint8_t *data, std::size_t length) {
        if (!IsAiff(data, length)) return std::nullopt;
        auto be16 = [data](std::size_t o) -> unsigned { return ((unsigned)data[o] << 8) | (unsigned)data[o + 1]; };
        auto be32 = [data](std::size_t o) -> std::uint32_t {
            return ((std::uint32_t)data[o] << 24) | ((std::uint32_t)data[o + 1] << 16)
                | ((std::uint32_t)data[o + 2] << 8) | (std::uint32_t)data[o + 3];
        };
        const bool aifc = std::memcmp(data + 8, "AIFC", 4) == 0;
        int sourceChannels = 0;
        std::uint32_t frames = 0;
        unsigned bits = 0;
        double sampleRate = 0.0;
        std::string compression = "NONE";
        std::size_t pcmStart = 0, pcmSize = 0;
        bool haveComm = false, havePcm = false;
        std::size_t offset = 12;
        while (offset + 8 <= length) {
            const std::string id(reinterpret_cast<const char *>(data) + offset, 4);
            const std::uint32_t size = be32(offset + 4);
            const std::size_t body = offset + 8;
            if (body + size > length) break;
            if (id == "COMM" && size >= 18) {
                sourceChannels = (int)be16(body);
                frames = be32(body + 2);
                bits = be16(body + 6);
                // 80-bit IEEE extended: sign/exponent (15 bits, bias 16383) + 64-bit mantissa.
                const unsigned exponent = be16(body + 8) & 0x7FFF;
                const std::uint64_t mantissa = ((std::uint64_t)be32(body + 10) << 32) | be32(body + 14);
                if (exponent != 0 && mantissa != 0) {
                    sampleRate = std::ldexp((double)mantissa, (int)exponent - 16383 - 63);
                }
                if (aifc && size >= 22) compression.assign(reinterpret_cast<const char *>(data) + body + 18, 4);
                haveComm = true;
            } else if (id == "SSND" && size >= 8) {
                const std::uint32_t dataOffset = be32(body);
                pcmStart = body + 8 + dataOffset;
                pcmSize = size >= 8 + dataOffset ? size - 8 - dataOffset : 0;
                havePcm = true;
            }
            offset = body + size + (size % 2);
        }
        const bool littleEndian = compression == "sowt";
        const bool isFloat = compression == "fl32" || compression == "FL32" || compression == "fl64" || compression == "FL64";
        const bool knownCompression = littleEndian || isFloat || compression == "NONE" || compression == "twos";
        if (!haveComm || !havePcm || !knownCompression || sourceChannels < 1 || sampleRate <= 0.0) return std::nullopt;
        if (isFloat) bits = (compression == "fl64" || compression == "FL64") ? 64 : 32;
        if (bits != 8 && bits != 16 && bits != 24 && bits != 32 && bits != 64) return std::nullopt;
        const std::size_t bytesPerValue = bits / 8;
        const std::size_t frameBytes = bytesPerValue * (std::size_t)sourceChannels;
        if (frameBytes == 0 || pcmStart + pcmSize > length) return std::nullopt;
        std::size_t frameCount = std::min<std::size_t>(frames, pcmSize / frameBytes);
        if (frameCount == 0) return std::nullopt;
        const int channels = sourceChannels > 2 ? 2 : sourceChannels;

        auto valueAt = [&](std::size_t o) -> float {
            const std::uint8_t *p = data + o;
            if (isFloat) {
                std::uint8_t bytes[8];
                for (std::size_t i = 0; i < bytesPerValue; ++i) bytes[i] = littleEndian ? p[i] : p[bytesPerValue - 1 - i];
                if (bits == 64) { double v; std::memcpy(&v, bytes, 8); return (float)v; }
                float v; std::memcpy(&v, bytes, 4); return v;
            }
            std::int32_t v = 0;
            for (std::size_t i = 0; i < bytesPerValue; ++i) {
                const std::uint8_t byte = littleEndian ? p[bytesPerValue - 1 - i] : p[i];
                v = (v << 8) | byte;
            }
            const int shift = 32 - (int)bits;
            v = (std::int32_t)((std::uint32_t)v << shift) >> shift; // sign-extend
            return (float)v / (float)(1u << (bits - 1));
        };

        DecodedWaveSample decoded;
        decoded.sampleRate = (int)std::lround(sampleRate);
        decoded.channels = channels;
        decoded.samples.resize(frameCount * (std::size_t)channels);
        for (std::size_t frame = 0; frame < frameCount; ++frame) {
            const std::size_t base = pcmStart + frame * frameBytes;
            for (int c = 0; c < channels; ++c) {
                decoded.samples[frame * (std::size_t)channels + (std::size_t)c] = valueAt(base + (std::size_t)c * bytesPerValue);
            }
        }
        return decoded;
    }

    // Interleaved float samples (-1...1) for the kernel load.
    static std::vector<float> FloatSamples(const DecodedWaveSample &decoded) {
        return decoded.samples;
    }

private:
    static std::vector<std::uint8_t> Encode(const std::uint8_t *bytes, std::size_t dataSize,
                                            int sampleRate, int channels, std::uint16_t format,
                                            std::uint16_t bitsPerSample) {
        if (channels != 1 && channels != 2) channels = 1;
        std::vector<std::uint8_t> wav;
        wav.reserve(44 + dataSize);

        auto appendStr = [&wav](const char *value) {
            wav.insert(wav.end(), value, value + std::strlen(value));
        };
        auto append32 = [&wav](std::uint32_t value) {
            wav.push_back((std::uint8_t)(value & 0xFF));
            wav.push_back((std::uint8_t)((value >> 8) & 0xFF));
            wav.push_back((std::uint8_t)((value >> 16) & 0xFF));
            wav.push_back((std::uint8_t)((value >> 24) & 0xFF));
        };
        auto append16 = [&wav](std::uint16_t value) {
            wav.push_back((std::uint8_t)(value & 0xFF));
            wav.push_back((std::uint8_t)((value >> 8) & 0xFF));
        };

        const int blockAlign = channels * (int)(bitsPerSample / 8);
        appendStr("RIFF");
        append32((std::uint32_t)(36 + dataSize));
        appendStr("WAVE");
        appendStr("fmt ");
        append32(16);
        append16(format);
        append16((std::uint16_t)channels);
        append32((std::uint32_t)sampleRate);
        append32((std::uint32_t)(sampleRate * blockAlign));
        append16((std::uint16_t)blockAlign);
        append16(bitsPerSample);
        appendStr("data");
        append32((std::uint32_t)dataSize);
        if (dataSize > 0 && bytes != nullptr) {
            wav.insert(wav.end(), bytes, bytes + dataSize);
        }
        return wav;
    }
};

} // namespace sampler
} // namespace oxo
