#pragma once

// Destructive sample edits of the waveform (EDIT) dialog, in portable C++:
// the trim/LOFI maths and the marker-bounds normalisation the dialog runs on.
//
// MIRRORED PAIR with Swift (`SampleStore.lofiResample` /
// `trimSelectedSlotToBounds` / `normalizedSampleBounds` /
// `normalizedDisplayFileName`), like `SampleWaveCodec` before it: the mac is
// SwiftUI and cannot call this header, so the two implementations are kept
// byte-for-byte equivalent BY TEST (SampleEditOpsTests) instead of by sharing.
// A preset LOFI'd on Windows and one LOFI'd on the mac must be identical —
// they are the same audio in the same document format.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace oxo {
namespace sampler {

// The usable portion of a slot's audio: what the dialog's markers frame and
// what PLAY auditions. `start` is always < `end` when there is any audio at
// all, so callers never have to re-check.
struct SampleEditBounds {
    int totalLength = 0;
    int start = 0;
    int end = 0;
};

inline SampleEditBounds NormalizedSampleBounds(int sampleLengthSmpl, int sampleStartSmpl,
                                               int sampleEndSmpl) {
    SampleEditBounds bounds;
    const int totalLength = std::max(sampleLengthSmpl, 0);
    if (totalLength <= 0) return bounds;
    int start = std::clamp(sampleStartSmpl, 0, totalLength);
    int end = std::clamp(sampleEndSmpl, 0, totalLength);
    if (start >= totalLength) start = std::max(0, totalLength - 1);
    if (end <= start) end = std::min(totalLength, start + 1);
    if (end <= start) {
        start = std::max(0, totalLength - 1);
        end = totalLength;
    }
    bounds.totalLength = totalLength;
    bounds.start = start;
    bounds.end = end;
    return bounds;
}

// Linear-interpolation read with STEP (>1 = downsample) and NO anti-alias
// pre-filter — the aliasing IS the flavour — snapped back onto the 12-bit
// grid (multiples of 16 in the int16 range), which is what makes the S612
// crunch. Out of range or a degenerate buffer returns the input untouched.
inline std::vector<std::int16_t> LofiResample(const std::vector<std::int16_t> &samples,
                                              double step) {
    if (!(step > 0.0) || samples.size() < 2) return samples;
    const int count = (int)samples.size();
    const int newCount = std::max((int)((double)count / step), 1);
    std::vector<std::int16_t> out((std::size_t)newCount, 0);
    for (int i = 0; i < newCount; ++i) {
        const double pos = (double)i * step;
        const int index = std::min((int)pos, count - 1);
        const int next = std::min(index + 1, count - 1);
        const double frac = pos - (double)index;
        const double value =
            (double)samples[(std::size_t)index] * (1.0 - frac) + (double)samples[(std::size_t)next] * frac;
        const int code = std::clamp((int)std::lround(value / 16.0), -2048, 2047);
        out[(std::size_t)i] = (std::int16_t)(code * 16);
    }
    return out;
}

// TRIM / SAVE SELECTION AS: the [start, end) slice, clamped the way the Swift
// original clamps it (start into 0...total-1, end into start+1...total).
inline std::vector<std::int16_t> SliceSamples(const std::vector<std::int16_t> &samples, int start,
                                             int end) {
    const int total = (int)samples.size();
    if (total <= 0) return {};
    const int clampedStart = std::clamp(start, 0, std::max(total - 1, 0));
    const int clampedEnd = std::clamp(end, std::min(clampedStart + 1, total), total);
    if (clampedEnd <= clampedStart) return {};
    return std::vector<std::int16_t>(samples.begin() + clampedStart, samples.begin() + clampedEnd);
}

// Export bake — "save what you hear" (2026-08-30). MIRRORED PAIR with Swift
// `SampleStore.bakedExportWav` (minus the WAV wrapping). The engine plays a
// low-rate sample against the host rate with a nearest-neighbour read and no
// reconstruction filter (Voice::ReadNearest); the resulting imaging IS the
// classic lofi ring. A raw low-rate WAV sounds clean everywhere else because
// other players resample properly, so exports below 44.1 kHz are upsampled
// here with the same nearest read to bake the ring into the file. Slot GAIN
// is baked too (engine formula, pow(10, dB/20)); the synth settings (pitch,
// filter, envelope, loop...) are NOT — this is still the slot's sample, not a
// render. At/above 44.1 kHz the samples pass through untouched apart from
// gain.
struct BakedExportResult {
    std::vector<std::int16_t> samples;
    int sampleRate = 0;
};

inline BakedExportResult BakedExportSamples(const std::vector<std::int16_t> &samples,
                                            int sampleRate, int gainDb) {
    constexpr int kTargetRate = 44100;
    BakedExportResult out;
    out.samples = samples;
    out.sampleRate = sampleRate;
    if (sampleRate > 0 && sampleRate < kTargetRate && !samples.empty()) {
        const int total = (int)samples.size();
        const double step = (double)sampleRate / (double)kTargetRate;
        const int count = std::max((int)std::lround((double)total / step), 1);
        std::vector<std::int16_t> up((std::size_t)count, 0);
        for (int i = 0; i < count; ++i) {
            const int index = std::min((int)((double)i * step), total - 1);
            up[(std::size_t)i] = samples[(std::size_t)index];
        }
        out.samples = std::move(up);
        out.sampleRate = kTargetRate;
    }
    if (gainDb != 0) {
        const double gain = std::pow(10.0, (double)gainDb / 20.0);
        for (std::int16_t &sample : out.samples) {
            const double scaled = std::round((double)sample * gain);
            sample = (std::int16_t)std::clamp(scaled, -32768.0, 32767.0);
        }
    }
    return out;
}

// Marker / offset rescaling after a LOFI pass: the buffer got shorter, the
// selection must stay on the same audio.
inline int ScaledByBufferRatio(int value, double ratio) {
    return (int)std::lround((double)value * ratio);
}

// The cosmetic file name shown in the sample plate and the dialog's NAME
// field: a name the user (or a file path) typed, reduced to a leaf name with
// no extension. Windows backslashes fold to "/" first so a pasted path from
// either platform reduces the same way.
inline std::string NormalizedDisplayFileName(const std::string &raw) {
    std::string name = raw;
    std::replace(name.begin(), name.end(), '\\', '/');
    const auto trim = [](std::string &text) {
        const auto notSpace = [](unsigned char c) { return std::isspace(c) == 0; };
        text.erase(text.begin(), std::find_if(text.begin(), text.end(), notSpace));
        text.erase(std::find_if(text.rbegin(), text.rend(), notSpace).base(), text.end());
    };
    trim(name);
    if (name.empty()) return name;
    const std::size_t slash = name.find_last_of('/');
    if (slash != std::string::npos) name = name.substr(slash + 1);
    // NSString.deletingPathExtension: a leading dot is not an extension
    // separator (".hidden" keeps its name).
    const std::size_t dot = name.find_last_of('.');
    if (dot != std::string::npos && dot > 0) name = name.substr(0, dot);
    trim(name);
    if (name.size() > 80) name.resize(80);
    return name;
}

} // namespace sampler
} // namespace oxo
