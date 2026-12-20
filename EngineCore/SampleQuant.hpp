#pragma once

// 12-bit LOFI quantization for the record path. Recordings are saved as
// 16-bit mono WAV, but hold only 12-bit values: quantize to -2048..2047,
// then shift into the top 12 bits of the int16 (low 4 bits zero). Files stay
// playable everywhere; the character comes from the coarse step size.

#include <cstdint>

namespace oxo {
namespace sampler {

inline constexpr int k12BitMax = 2047;
inline constexpr int k12BitMin = -2048;

// float [-1, 1] -> 12-bit value in a 16-bit container.
inline std::int16_t QuantizeTo12Bit(float sample) {
    float scaled = sample * 2048.0f;
    if (scaled >= (float)k12BitMax) return (std::int16_t)(k12BitMax * 16);
    if (scaled <= (float)k12BitMin) return (std::int16_t)(k12BitMin * 16);
    int quantized = (int)(scaled + (scaled >= 0.0f ? 0.5f : -0.5f)); // round half away from zero
    return (std::int16_t)(quantized * 16);
}

// int16 sample -> float [-1, 1) for playback (works for any 16-bit WAV, not
// just our 12-bit-in-16 files).
inline float DecodeInt16(std::int16_t sample) {
    return (float)sample / 32768.0f;
}

} // namespace sampler
} // namespace oxo
