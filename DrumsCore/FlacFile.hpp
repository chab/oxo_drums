#pragma once

// FLAC sample files: a `.flac` is decoded to the document's usual WAV blob
// (ToWav), PCM at the stream's own depth, so the samples are exactly the
// source WAV's (SampleWaveCodec::Decode gives the same floats, bit for bit).
//
// Header-only. dr_flac (public domain, DrumsCore/vendor) is compiled into
// every translation unit that includes this, with internal linkage.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

#ifndef dr_flac_h
#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_WCHAR
#define DRFLAC_API static
#define DRFLAC_PRIVATE static
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-function"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#pragma warning(disable : 4505)
#endif
#include "vendor/dr_flac.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif
#endif

namespace oxo {
namespace drums {
namespace flac {

inline bool IsFlacData(const std::uint8_t *data, std::size_t size) {
    return data != nullptr && size >= 4 && std::memcmp(data, "fLaC", 4) == 0;
}

namespace detail {

inline void PutU32(std::vector<std::uint8_t> &out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back((std::uint8_t)(v >> (8 * i)));
}

inline void PutU16(std::vector<std::uint8_t> &out, std::uint16_t v) {
    out.push_back((std::uint8_t)v);
    out.push_back((std::uint8_t)(v >> 8));
}

} // namespace detail

// PCM WAV at the stream's container depth (8 / 16 / 24 / 32 bits; a 12- or
// 20-bit stream is left-justified in the next one up, its scale unchanged),
// first two channels. nullopt = not a FLAC dr_flac decodes.
inline std::optional<std::vector<std::uint8_t>> ToWav(const std::uint8_t *data, std::size_t size) {
    if (!IsFlacData(data, size)) return std::nullopt;
    drflac *flac = drflac_open_memory(data, size, nullptr);
    if (flac == nullptr) return std::nullopt;
    const unsigned sourceChannels = flac->channels;
    const unsigned rate = flac->sampleRate;
    const unsigned bits = flac->bitsPerSample;
    if (sourceChannels == 0 || rate == 0 || bits == 0 || bits > 32) {
        drflac_close(flac);
        return std::nullopt;
    }
    const unsigned channels = sourceChannels > 2 ? 2 : sourceChannels;
    const unsigned container = bits <= 8 ? 8 : bits <= 16 ? 16 : bits <= 24 ? 24 : 32;
    const unsigned bytesPerValue = container / 8;
    const unsigned shift = 32 - container;

    std::vector<std::uint8_t> wav;
    const std::uint64_t knownFrames = flac->totalPCMFrameCount;
    if (knownFrames > 0) wav.reserve(44 + (std::size_t)(knownFrames * channels * bytesPerValue) + 1);
    wav.resize(44);
    constexpr drflac_uint64 kChunk = 4096;
    std::vector<drflac_int32> pcm((std::size_t)(kChunk * sourceChannels));
    std::uint64_t frames = 0;
    for (;;) {
        const drflac_uint64 read = drflac_read_pcm_frames_s32(flac, kChunk, pcm.data());
        if (read == 0) break;
        for (drflac_uint64 f = 0; f < read; ++f) {
            for (unsigned c = 0; c < channels; ++c) {
                const std::uint32_t v = (std::uint32_t)pcm[(std::size_t)(f * sourceChannels + c)] >> shift;
                if (container == 8) {
                    wav.push_back((std::uint8_t)(v + 128u));
                } else {
                    for (unsigned b = 0; b < bytesPerValue; ++b) wav.push_back((std::uint8_t)(v >> (8 * b)));
                }
            }
        }
        frames += read;
    }
    drflac_close(flac);
    if (frames == 0) return std::nullopt;

    const std::uint32_t dataSize = (std::uint32_t)(wav.size() - 44);
    if (dataSize % 2 != 0) wav.push_back(0);
    std::vector<std::uint8_t> header;
    header.reserve(44);
    header.insert(header.end(), {'R', 'I', 'F', 'F'});
    detail::PutU32(header, (std::uint32_t)(wav.size() - 8));
    header.insert(header.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    detail::PutU32(header, 16);
    detail::PutU16(header, 1);
    detail::PutU16(header, (std::uint16_t)channels);
    detail::PutU32(header, rate);
    detail::PutU32(header, rate * channels * bytesPerValue);
    detail::PutU16(header, (std::uint16_t)(channels * bytesPerValue));
    detail::PutU16(header, (std::uint16_t)container);
    header.insert(header.end(), {'d', 'a', 't', 'a'});
    detail::PutU32(header, dataSize);
    std::memcpy(wav.data(), header.data(), 44);
    return wav;
}

} // namespace flac
} // namespace drums
} // namespace oxo
