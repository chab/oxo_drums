#pragma once

// OxoWinAudioEditor.h — the Windows editor's full-size destructive audio
// editor, transcribed from Shared/AudioEditorCore.swift + AudioEditorView.swift
// (the SwiftUI editor stays THE design; mirror changes by hand).
//
//   - AudioEditorBuffer / AudioEditorLengthChange / aeops   the plugin-free core:
//     interleaved float frames, the frame map an edit leaves behind, the pure
//     operations (cut / paste / trim / mono / gain / normalize / silence /
//     fades / the S950 cyclic stretch / the Clean WSOLA stretch / AUTO-D)
//   - AudioEditorModel   cursor, selection, viewport, undo / redo, dialogs, the
//     pointer state machine (click = cursor, drag = selection, edge drag =
//     resize) — the mac model line for line, minus Observation
//   - AudioEditorView    ONE CView covering the canvas (hidden until `show`):
//     top bar (MIDI capture + Loop, the actions, undo / redo / Close), time and
//     level rulers, the wave (lanes, dB grid, selection, cursor, playheads,
//     readout), the Gain / Normalize / Timestretch dialogs. Draws everything
//     itself and hit-tests by hand like the other overlays; colours from the
//     theme's nested `audio_editor` palette (`winui::T.audioEditor`).
//
// The host (OxoSimpleEditorViewWin) owns the MODEL (it must survive a theme
// RebuildUi) and hands the view a pointer; audio flows back through
// `onAudioChanged` (buffer + frame map), the toggles through
// `onMidiCaptureChanged` / `onLoopChanged`, Close through `onClose`.

#include "OxoWinSimpleUi.h"
#include "OxoWinUi.h"
#include "vstgui/lib/cbitmap.h"
#include "vstgui/lib/cdropsource.h"
#include "vstgui/lib/platform/iplatformbitmap.h"
#include "vstgui/lib/cframe.h"
#include "vstgui/lib/cvstguitimer.h"
#include "vstgui/lib/dragging.h"
#include "vstgui/lib/idatapackage.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace oxo {
namespace vst3 {
namespace winui {

// MSVC has no M_PI without _USE_MATH_DEFINES.
inline constexpr double kAePi = 3.14159265358979323846;

// ---- Buffer ------------------------------------------------------------------

// Half-open frame range [lower, upper).
struct FrameRange {
    int lower = 0;
    int upper = 0;
    int count() const { return upper - lower; }
    bool operator==(const FrameRange &other) const { return lower == other.lower && upper == other.upper; }
    bool operator!=(const FrameRange &other) const { return !(*this == other); }
};

// The audio the editor works on: interleaved float frames at a fixed rate.
// Frames are the unit of every position (cursor, selection, playheads).
struct AudioEditorBuffer {
    // Interleaved, `frameCount * channels` values, -1...1 nominal (never
    // clipped by the editor; the host decides what to do above 0 dB).
    std::vector<float> samples;
    int channels = 1;
    int sampleRate = 44100;

    AudioEditorBuffer() = default;
    AudioEditorBuffer(std::vector<float> s, int c, int rate)
        : samples(std::move(s)), channels(std::max(c, 1)), sampleRate(std::max(rate, 1)) {}

    int frameCount() const { return (int)(samples.size() / (std::size_t)std::max(channels, 1)); }
    bool empty() const { return samples.empty(); }
    std::size_t byteCount() const { return samples.size() * sizeof(float); }
    int clampedFrame(int frame) const { return std::clamp(frame, 0, frameCount()); }
    // Clamps a range into the buffer; nullopt when it ends up empty.
    std::optional<FrameRange> clampedRange(FrameRange range) const {
        const int lower = clampedFrame(range.lower), upper = clampedFrame(range.upper);
        if (upper > lower) return FrameRange{lower, upper};
        return std::nullopt;
    }
};

// How an edit moved the frames, so the host can carry its own markers (trim,
// loop points...) across a length change. `map` follows a frame through the
// edit: material that survived keeps its position, a frame inside removed
// material lands on the cut, one outside a trim lands on the nearest end of
// the new buffer.
struct AudioEditorLengthChange {
    enum class Kind { kNone, kRemoved, kInserted, kReplaced, kKept };
    Kind kind = Kind::kNone;
    FrameRange range{};   // removed / replaced / kept
    int at = 0;           // inserted
    int count = 0;        // inserted / replaced

    static AudioEditorLengthChange None() { return {}; }
    static AudioEditorLengthChange Removed(FrameRange r) { AudioEditorLengthChange c; c.kind = Kind::kRemoved; c.range = r; return c; }
    static AudioEditorLengthChange Inserted(int at, int count) { AudioEditorLengthChange c; c.kind = Kind::kInserted; c.at = at; c.count = count; return c; }
    static AudioEditorLengthChange Replaced(FrameRange r, int count) { AudioEditorLengthChange c; c.kind = Kind::kReplaced; c.range = r; c.count = count; return c; }
    static AudioEditorLengthChange Kept(FrameRange r) { AudioEditorLengthChange c; c.kind = Kind::kKept; c.range = r; return c; }

    bool isKnown() const { return kind != Kind::kNone; }

    int map(int frame, int newFrameCount) const {
        int mapped = frame;
        switch (kind) {
            case Kind::kNone: break;
            case Kind::kRemoved:
                mapped = frame <= range.lower ? frame : frame >= range.upper ? frame - range.count() : range.lower;
                break;
            case Kind::kInserted:
                mapped = frame < at ? frame : frame + count;
                break;
            case Kind::kReplaced:
                mapped = frame <= range.lower ? frame : frame >= range.upper ? frame - range.count() + count : range.lower;
                break;
            case Kind::kKept:
                mapped = frame - range.lower;
                break;
        }
        return std::clamp(mapped, 0, newFrameCount);
    }
};

// ---- Edit operations (mac AudioEditorOps) --------------------------------------
//
// Pure functions on interleaved buffers. Every range is in FRAMES of the input
// buffer; the caller (AudioEditorModel) clamps and decides what the selection /
// cursor become afterwards.
namespace aeops {

inline constexpr int kStretchTimeMin = 25, kStretchTimeMax = 400;
inline constexpr int kStretchCycleMin = 50, kStretchCycleMax = 8000;
inline constexpr int kStretchCycleDefault = 1000;
inline constexpr int kStretchSemitoneMin = -12, kStretchSemitoneMax = 12;
inline constexpr int kStretchCentMin = -100, kStretchCentMax = 100;
// Splice overlap as a fraction of the cycle: short and linear, so the seam
// stays audible (the point of the effect) yet sums to unity.
inline constexpr double kStretchCrossfadeFraction = 0.25;
// WSOLA window / search (see cleanStretched).
inline constexpr double kCleanStretchWindowSeconds = 0.040;
inline constexpr double kCleanStretchSearchSeconds = 0.010;

inline int Clamp(int value, int lo, int hi) { return std::min(std::max(value, lo), hi); }

// Pitch ratio for a semitone + cents pair (both clamped to their knob ranges).
inline double StretchPitchRatio(int semitones, int cents) {
    return std::pow(2.0, ((double)Clamp(semitones, kStretchSemitoneMin, kStretchSemitoneMax)
                          + (double)Clamp(cents, kStretchCentMin, kStretchCentMax) / 100.0) / 12.0);
}

// Frames `range` of `buffer` as a new buffer (same channels / rate).
inline AudioEditorBuffer Slice(const AudioEditorBuffer &buffer, FrameRange range) {
    const std::size_t c = (std::size_t)buffer.channels;
    return AudioEditorBuffer(std::vector<float>(buffer.samples.begin() + (std::ptrdiff_t)(range.lower * c),
                                                buffer.samples.begin() + (std::ptrdiff_t)(range.upper * c)),
                             buffer.channels, buffer.sampleRate);
}

// `buffer` without frames `range`.
inline AudioEditorBuffer Removing(const AudioEditorBuffer &buffer, FrameRange range) {
    AudioEditorBuffer out = buffer;
    const std::size_t c = (std::size_t)buffer.channels;
    out.samples.erase(out.samples.begin() + (std::ptrdiff_t)(range.lower * c),
                      out.samples.begin() + (std::ptrdiff_t)(range.upper * c));
    return out;
}

inline AudioEditorBuffer WithChannels(const AudioEditorBuffer &buffer, int channels) {
    const int from = buffer.channels;
    if (from == channels) return buffer;
    const int frames = buffer.frameCount();
    std::vector<float> out((std::size_t)(frames * channels), 0.0f);
    const float scale = 1.0f / (float)from;
    for (int f = 0; f < frames; ++f) {
        float sum = 0.0f;
        for (int ch = 0; ch < from; ++ch) sum += buffer.samples[(std::size_t)(f * from + ch)];
        const float value = sum * scale;
        for (int ch = 0; ch < channels; ++ch) out[(std::size_t)(f * channels + ch)] = value;
    }
    return AudioEditorBuffer(std::move(out), channels, buffer.sampleRate);
}

// `clip` inserted before frame `frame`, converted to `buffer`'s channel count
// first (mono -> both channels, stereo -> the average).
inline AudioEditorBuffer Inserting(const AudioEditorBuffer &buffer, const AudioEditorBuffer &clip, int frame) {
    AudioEditorBuffer out = buffer;
    const AudioEditorBuffer converted = WithChannels(clip, buffer.channels);
    const std::size_t at = (std::size_t)buffer.clampedFrame(frame) * (std::size_t)buffer.channels;
    out.samples.insert(out.samples.begin() + (std::ptrdiff_t)at, converted.samples.begin(), converted.samples.end());
    return out;
}

// Only frames `range` kept.
inline AudioEditorBuffer Trimmed(const AudioEditorBuffer &buffer, FrameRange range) { return Slice(buffer, range); }

// Convert to Mono's choice (mac AudioEditorMonoSource; the order = the
// dialog's buttons).
enum class MonoSource { kLeft, kRight, kMix };
inline const char *MonoSourceTitle(MonoSource source) {
    switch (source) {
        case MonoSource::kLeft: return "Left Channel";
        case MonoSource::kRight: return "Right Channel";
        case MonoSource::kMix: break;
    }
    return "Mix";
}
// The stored preference (mac raw values).
inline const char *MonoSourceKey(MonoSource source) {
    switch (source) {
        case MonoSource::kLeft: return "left";
        case MonoSource::kRight: return "right";
        case MonoSource::kMix: break;
    }
    return "mix";
}

// The whole buffer folded to one channel: the first / second channel alone,
// or the average of all of them.
inline AudioEditorBuffer Mono(const AudioEditorBuffer &buffer, MonoSource source) {
    const int c = buffer.channels;
    if (c <= 1) return buffer;
    if (source == MonoSource::kMix) return WithChannels(buffer, 1);
    const int channel = source == MonoSource::kLeft ? 0 : 1;
    const int frames = buffer.frameCount();
    std::vector<float> out((std::size_t)frames);
    for (int f = 0; f < frames; ++f) out[(std::size_t)f] = buffer.samples[(std::size_t)(f * c + channel)];
    return AudioEditorBuffer(std::move(out), 1, buffer.sampleRate);
}

template <typename Transform>
inline AudioEditorBuffer Mapping(const AudioEditorBuffer &buffer, FrameRange range, Transform transform) {
    AudioEditorBuffer out = buffer;
    const std::size_t c = (std::size_t)buffer.channels;
    for (std::size_t i = (std::size_t)range.lower * c; i < (std::size_t)range.upper * c; ++i) out.samples[i] = transform(out.samples[i]);
    return out;
}

inline AudioEditorBuffer Gain(const AudioEditorBuffer &buffer, FrameRange range, double db) {
    const float linear = (float)std::pow(10.0, db / 20.0);
    return Mapping(buffer, range, [linear](float v) { return v * linear; });
}

// Peak of `range` (absolute, over every channel); 0 for silence.
inline float Peak(const AudioEditorBuffer &buffer, FrameRange range) {
    const std::size_t c = (std::size_t)buffer.channels;
    float peak = 0.0f;
    for (std::size_t i = (std::size_t)range.lower * c; i < (std::size_t)range.upper * c; ++i) peak = std::max(peak, std::fabs(buffer.samples[i]));
    return peak;
}

// Scales `range` so its peak lands at `maxDb`. Silence is left alone.
inline AudioEditorBuffer Normalized(const AudioEditorBuffer &buffer, FrameRange range, double maxDb) {
    const float p = Peak(buffer, range);
    if (p <= 0.0f) return buffer;
    const float factor = (float)std::pow(10.0, maxDb / 20.0) / p;
    return Mapping(buffer, range, [factor](float v) { return v * factor; });
}

inline AudioEditorBuffer Silenced(const AudioEditorBuffer &buffer, FrameRange range) {
    return Mapping(buffer, range, [](float) { return 0.0f; });
}

// The range's frames in reverse order (channels stay in place).
inline AudioEditorBuffer Reversed(const AudioEditorBuffer &buffer, FrameRange range) {
    AudioEditorBuffer out = buffer;
    const int c = buffer.channels;
    for (int i = 0; i < range.count() / 2; ++i) {
        for (int ch = 0; ch < c; ++ch) {
            std::swap(out.samples[(std::size_t)((range.lower + i) * c + ch)],
                      out.samples[(std::size_t)((range.upper - 1 - i) * c + ch)]);
        }
    }
    return out;
}

template <typename Curve>
inline AudioEditorBuffer Faded(const AudioEditorBuffer &buffer, FrameRange range, Curve curve) {
    AudioEditorBuffer out = buffer;
    const int c = buffer.channels;
    const int length = std::max(range.count() - 1, 1);
    for (int i = 0; i < range.count(); ++i) {
        const float g = curve((double)i / (double)length);
        for (int ch = 0; ch < c; ++ch) out.samples[(std::size_t)((range.lower + i) * c + ch)] *= g;
    }
    return out;
}

// Fades follow a quarter-sine (equal-power) curve: gentle at the loud end, so
// a fade-out dies away instead of dropping like a linear ramp, and still
// reaches exactly 0 / 1 at the boundaries.
inline AudioEditorBuffer FadeIn(const AudioEditorBuffer &buffer, FrameRange range) {
    return Faded(buffer, range, [](double t) { return (float)std::sin(t * kAePi / 2.0); });
}
inline AudioEditorBuffer FadeOut(const AudioEditorBuffer &buffer, FrameRange range) {
    return Faded(buffer, range, [](double t) { return (float)std::cos(t * kAePi / 2.0); });
}

// The S950 / S1000 stretch, reconstructed from what is documented (nothing
// official exists — see Roucos & Wilgus SOLA, and the Akai manuals for the
// control surface): SOLA WITHOUT the similarity search. The source is read in
// fixed `cycle`-frame grains placed on a rigid output grid (hop = cycle −
// overlap); the source start of each grain advances by hop / timeFactor, so
// cycles get repeated (stretch) or dropped (compress) and the periodic splice
// at fs / hop IS the metallic flutter — Akai's D-TIME: long cycles tremolo,
// short ones ring. Pitch is a resampled (linear) read inside each grain,
// independent of the length, like Akaizer's TRANSPOSE. Every channel shares
// the schedule.
inline AudioEditorBuffer TimeStretched(const AudioEditorBuffer &buffer, FrameRange range, int timePercent,
                                       int cycle, int semitones, int cents = 0) {
    const int c = buffer.channels;
    const int inFrames = range.count();
    if (inFrames <= 1) return buffer;
    const double factor = (double)Clamp(timePercent, kStretchTimeMin, kStretchTimeMax) / 100.0;
    const double pitch = StretchPitchRatio(semitones, cents);
    const int cycleFrames = std::max(std::min(Clamp(cycle, kStretchCycleMin, kStretchCycleMax), inFrames), 8);
    const int overlap = std::max(1, std::min((int)std::lround((double)cycleFrames * kStretchCrossfadeFraction), cycleFrames / 2));
    const int hop = cycleFrames - overlap;
    const int outFrames = std::max(1, (int)std::lround((double)inFrames * factor));
    std::vector<float> out((std::size_t)(outFrames * c), 0.0f);
    const float *source = buffer.samples.data() + (std::size_t)range.lower * (std::size_t)c;

    const auto read = [&](double position, int ch) -> float {
        if (position < 0.0 || position >= (double)(inFrames - 1)) return 0.0f;
        const int i0 = (int)position;
        const float frac = (float)(position - (double)i0);
        return source[(std::size_t)(i0 * c + ch)] * (1.0f - frac) + source[(std::size_t)((i0 + 1) * c + ch)] * frac;
    };

    double cycleStart = 0.0;
    int outPos = 0;
    while (outPos < outFrames && cycleStart < (double)inFrames) {
        for (int n = 0; n < cycleFrames; ++n) {
            const int o = outPos + n;
            if (o >= outFrames) break;
            // Complementary linear splice: fade-out + fade-in sum to 1 (the
            // first grain has nothing to splice into: no fade-in).
            float w = 1.0f;
            if (n < overlap && outPos > 0) {
                w = ((float)n + 0.5f) / (float)overlap;
            } else if (n >= cycleFrames - overlap) {
                w = ((float)(overlap - (n - (cycleFrames - overlap))) - 0.5f) / (float)overlap;
            }
            const double position = cycleStart + (double)n * pitch;
            for (int ch = 0; ch < c; ++ch) out[(std::size_t)(o * c + ch)] += read(position, ch) * w;
        }
        outPos += hop;
        cycleStart += (double)hop / factor;
    }
    AudioEditorBuffer result = buffer;
    result.samples.erase(result.samples.begin() + (std::ptrdiff_t)(range.lower * c),
                         result.samples.begin() + (std::ptrdiff_t)(range.upper * c));
    result.samples.insert(result.samples.begin() + (std::ptrdiff_t)(range.lower * c), out.begin(), out.end());
    return result;
}

// 4-point Hermite resample at `rate` source frames per output frame (rate 2 =
// an octave up, half the length).
inline std::vector<float> Resampled(const std::vector<float> &lane, double rate) {
    const int n = (int)lane.size();
    if (n <= 1 || rate <= 0.0) return lane;
    const int m = std::max(1, (int)std::lround((double)n / rate));
    const auto at = [&](int i) { return lane[(std::size_t)std::clamp(i, 0, n - 1)]; };
    std::vector<float> out((std::size_t)m);
    for (int k = 0; k < m; ++k) {
        const double p = (double)k * rate;
        const int i1 = (int)p;
        const float t = (float)(p - (double)i1);
        const float x0 = at(i1 - 1), x1 = at(i1), x2 = at(i1 + 1), x3 = at(i1 + 2);
        const float c1 = 0.5f * (x2 - x0);
        const float c2 = x0 - 2.5f * x1 + 2.0f * x2 - 0.5f * x3;
        const float c3 = 1.5f * (x1 - x2) + 0.5f * (x3 - x0);
        out[(std::size_t)k] = ((c3 * t + c2) * t + c1) * t + x1;
    }
    return out;
}

// WSOLA of `lanes` (equal length) to `outFrames` (Roucos & Wilgus SOLA WITH the
// similarity search the 950 skipped): 40 ms grains, 50 % Hann overlap-add, the
// source start of every grain searched ±10 ms around its nominal position for
// the best waveform match with the natural continuation of the previous grain,
// so periods line up and nothing flutters. The search runs on the mono mix,
// coarse (step 4) then fine.
inline std::vector<std::vector<float>> Wsola(const std::vector<std::vector<float>> &lanes, int outFrames, int sampleRate) {
    const int inFrames = (int)lanes[0].size();
    const int c = (int)lanes.size();
    if (inFrames <= 1 || outFrames <= 0) {
        return std::vector<std::vector<float>>((std::size_t)c, std::vector<float>((std::size_t)std::max(outFrames, 0), 0.0f));
    }
    const int window = std::max(16, std::min(inFrames, (int)((double)sampleRate * kCleanStretchWindowSeconds) & ~1));
    const int hopOut = window / 2;
    const int search = std::max(1, std::min((int)((double)sampleRate * kCleanStretchSearchSeconds), inFrames / 2));
    const double hopIn = (double)hopOut * (double)inFrames / (double)outFrames;
    const int maxStart = inFrames - window;
    std::vector<float> hann((std::size_t)window);
    for (int i = 0; i < window; ++i) hann[(std::size_t)i] = (float)(0.5 - 0.5 * std::cos(2.0 * kAePi * (double)i / (double)window));

    std::vector<float> mono = lanes[0];
    if (c > 1) {
        for (int ch = 1; ch < c; ++ch) for (int i = 0; i < inFrames; ++i) mono[(std::size_t)i] += lanes[(std::size_t)ch][(std::size_t)i];
        const float scale = 1.0f / (float)c;
        for (float &v : mono) v *= scale;
    }
    // Normalised cross-correlation of the candidate at `start` with the
    // reference at `ref`, window frames each.
    const auto score = [&](int start, int ref) -> float {
        float dot = 0.0f, energy = 0.0f;
        const float *a = mono.data() + start, *b = mono.data() + ref;
        for (int i = 0; i < window; ++i) {
            dot += a[i] * b[i];
            energy += a[i] * a[i];
        }
        return dot / (std::sqrt(energy) + 1e-9f);
    };

    std::vector<std::vector<float>> out((std::size_t)c, std::vector<float>((std::size_t)outFrames, 0.0f));
    std::vector<float> weight((std::size_t)outFrames, 0.0f);
    int previous = 0;
    int k = 0;
    while (k * hopOut < outFrames) {
        const int nominal = std::clamp((int)std::lround((double)k * hopIn), 0, maxStart);
        int start = nominal;
        const int ref = previous + hopOut;
        if (k > 0 && ref + window <= inFrames) {
            const int low = std::max(nominal - search, 0), high = std::min(nominal + search, maxStart);
            float best = -std::numeric_limits<float>::max();
            for (int candidate = low; candidate <= high; candidate += 4) {   // coarse
                const float s = score(candidate, ref);
                if (s > best) { best = s; start = candidate; }
            }
            const int fineLow = std::max(start - 3, low), fineHigh = std::min(start + 3, high);
            for (int fine = fineLow; fine <= fineHigh; ++fine) {            // fine
                if (fine == start) continue;
                const float s = score(fine, ref);
                if (s > best) { best = s; start = fine; }
            }
        }
        previous = start;
        const int y = k * hopOut;
        const int count = std::min(window, outFrames - y);
        for (int n = 0; n < count; ++n) {
            const float w = hann[(std::size_t)n];
            weight[(std::size_t)(y + n)] += w;
            for (int ch = 0; ch < c; ++ch) out[(std::size_t)ch][(std::size_t)(y + n)] += lanes[(std::size_t)ch][(std::size_t)(start + n)] * w;
        }
        ++k;
    }
    // Normalise by the summed window: the interior sums to 1 already, the
    // edges see one grain only (a single grain divided by its own window is
    // exact, however small). Frame 0 has weight 0: the grain starts at source
    // 0, copy it.
    for (int f = 0; f < outFrames; ++f) {
        const float w = weight[(std::size_t)f];
        if (w > 0.0f && w < 0.999f) for (int ch = 0; ch < c; ++ch) out[(std::size_t)ch][(std::size_t)f] /= w;
    }
    if (weight[0] == 0.0f) for (int ch = 0; ch < c; ++ch) out[(std::size_t)ch][0] = lanes[(std::size_t)ch][0];
    return out;
}

// Pitch and length independent: the range is first resampled by 2^(st / 12)
// (Hermite — the pitch, its length changes with it), then WSOLA brings the
// result to `timePercent` of the ORIGINAL length. Identity at 100 % / 0 st.
// Every channel shares the grain schedule (searched on the mono mix) so the
// stereo image holds.
inline AudioEditorBuffer CleanStretched(const AudioEditorBuffer &buffer, FrameRange range, int timePercent, int semitones,
                                        int cents = 0) {
    const int c = buffer.channels;
    const int inFrames = range.count();
    const double factor = (double)Clamp(timePercent, kStretchTimeMin, kStretchTimeMax) / 100.0;
    const double rate = StretchPitchRatio(semitones, cents);
    if (inFrames <= 1 || (factor == 1.0 && rate == 1.0)) return buffer;

    std::vector<std::vector<float>> lanes((std::size_t)c, std::vector<float>((std::size_t)inFrames));
    for (int ch = 0; ch < c; ++ch) {
        for (int f = 0; f < inFrames; ++f) lanes[(std::size_t)ch][(std::size_t)f] = buffer.samples[(std::size_t)((range.lower + f) * c + ch)];
    }
    if (rate != 1.0) for (auto &lane : lanes) lane = Resampled(lane, rate);
    const int outFrames = std::max(1, (int)std::lround((double)inFrames * factor));
    const std::vector<std::vector<float>> stretched =
        (int)lanes[0].size() == outFrames ? lanes : Wsola(lanes, outFrames, buffer.sampleRate);

    std::vector<float> out((std::size_t)(outFrames * c));
    for (int ch = 0; ch < c; ++ch) {
        for (int f = 0; f < outFrames; ++f) out[(std::size_t)(f * c + ch)] = stretched[(std::size_t)ch][(std::size_t)f];
    }
    AudioEditorBuffer result = buffer;
    result.samples.erase(result.samples.begin() + (std::ptrdiff_t)(range.lower * c),
                         result.samples.begin() + (std::ptrdiff_t)(range.upper * c));
    result.samples.insert(result.samples.begin() + (std::ptrdiff_t)(range.lower * c), out.begin(), out.end());
    return result;
}

// Akai's AUTO-D: the cycle that is a whole number of periods of the material
// (pitch-synchronous grains splice cleanly — the "Mono" case). Normalised
// autocorrelation of the first ~0.2 s of the range over lags 1 ms … 25 ms
// (40 Hz … 1 kHz); the period is multiplied up to the multiple nearest the
// 1000-frame default. Falls back to the default when nothing periodic stands
// out.
inline int AutoCycle(const AudioEditorBuffer &buffer, FrameRange range) {
    const int c = buffer.channels;
    const double rate = (double)buffer.sampleRate;
    const int analysisFrames = std::min(range.count(), (int)(rate * 0.2));
    const int minLag = std::max((int)(rate / 1000.0), 8);
    const int maxLag = std::min((int)(rate / 40.0), analysisFrames / 2);
    if (maxLag <= minLag) return kStretchCycleDefault;
    std::vector<float> mono((std::size_t)analysisFrames, 0.0f);
    for (int f = 0; f < analysisFrames; ++f) {
        float sum = 0.0f;
        for (int ch = 0; ch < c; ++ch) sum += buffer.samples[(std::size_t)((range.lower + f) * c + ch)];
        mono[(std::size_t)f] = sum / (float)c;
    }
    double energy = 0.0;
    for (float v : mono) energy += (double)(v * v);
    if (energy <= 1e-9) return kStretchCycleDefault;
    std::vector<double> scores((std::size_t)maxLag + 1, 0.0);
    double best = 0.0;
    for (int lag = minLag; lag <= maxLag; ++lag) {
        double sum = 0.0;
        for (int i = 0; i + lag < analysisFrames; ++i) sum += (double)(mono[(std::size_t)i] * mono[(std::size_t)(i + lag)]);
        scores[(std::size_t)lag] = sum / energy * (double)analysisFrames / (double)(analysisFrames - lag);
        best = std::max(best, scores[(std::size_t)lag]);
    }
    if (best <= 0.3) return kStretchCycleDefault;
    // The fundamental, not an octave below it: the first PEAK that correlates
    // almost as well as the best one.
    int bestLag = -1;
    for (int lag = minLag + 1; lag < maxLag; ++lag) {
        const double s = scores[(std::size_t)lag];
        if (s >= best * 0.9 && s >= scores[(std::size_t)lag - 1] && s >= scores[(std::size_t)lag + 1]) { bestLag = lag; break; }
    }
    if (bestLag < 0) return kStretchCycleDefault;
    const int multiple = std::max(1, (int)std::lround((double)kStretchCycleDefault / (double)bestLag));
    return Clamp(bestLag * multiple, kStretchCycleMin, kStretchCycleMax);
}

} // namespace aeops

// ---- Rulers (mac AudioEditorTimeUnit / AudioEditorTimeGrid / AudioEditorLevelGrid)

enum class AudioEditorTimeUnit { kSeconds, kSamples };

// Position readout: "1.234 s" / "54321".
inline std::string FormatEditorPosition(AudioEditorTimeUnit unit, double frames, int sampleRate) {
    char buffer[48];
    if (unit == AudioEditorTimeUnit::kSeconds) std::snprintf(buffer, sizeof(buffer), "%.3f s", frames / (double)std::max(sampleRate, 1));
    else std::snprintf(buffer, sizeof(buffer), "%.0f", frames);
    return buffer;
}

// Tick spacing for the time ruler: the smallest "nice" step (1 / 2 / 5 × 10ⁿ
// units) that keeps labelled ticks at least `minLabelSpacing` points apart,
// and how many minor ticks sit between two labels. Units are seconds or
// samples (steps below one sample are never offered).
struct AudioEditorTimeGrid {
    double major = 1.0;
    int minorDivisions = 5;

    AudioEditorTimeGrid(double visibleUnits, double width, bool wholeUnits, double minLabelSpacing = 90.0) {
        const double target = std::max(visibleUnits * (minLabelSpacing / std::max(width, 1.0)), wholeUnits ? 1.0 : 1e-6);
        double step = std::pow(10.0, std::floor(std::log10(target)));
        int divisions = 5;
        const double factors[4] = {1.0, 2.0, 5.0, 10.0};
        const int divs[4] = {5, 4, 5, 5};
        for (int i = 0; i < 4; ++i) {
            if (step * factors[i] >= target) { step *= factors[i]; divisions = divs[i]; break; }
        }
        major = step;
        minorDivisions = wholeUnits ? std::min(divisions, (int)step) : divisions;
    }

    // "200 ms" below a second, "1.2 s" from there: the label shows only the
    // digits the step needs.
    static std::string LabelSeconds(double seconds, double step) {
        char buffer[48];
        if (std::fabs(seconds) < 1e-9) return "0 s";
        if (step < 1.0 && seconds < 1.0) {
            // Rounded to 1/1000 ms first: 3 × 0.1 s is 300.00000000000006.
            const double ms = std::round(seconds * 1000000.0) / 1000.0;
            if (ms == std::round(ms)) std::snprintf(buffer, sizeof(buffer), "%.0f ms", ms);
            else std::snprintf(buffer, sizeof(buffer), "%.1f ms", ms);
            return buffer;
        }
        const int decimals = step >= 1.0 ? 0 : std::clamp((int)std::ceil(-std::log10(step)), 0, 3);
        std::snprintf(buffer, sizeof(buffer), "%.*f s", decimals, seconds);
        return buffer;
    }
    static std::string LabelSamples(double samples) {
        char buffer[48];
        std::snprintf(buffer, sizeof(buffer), "%.0f", samples);
        return buffer;
    }
};

// dB marks of the level ruler, top half of a lane (mirrored below the centre
// line): 0 dB at the lane's edge, then where amplitude 10^(dB/20) lands
// towards the centre, dropping marks that would crowd the previous one.
struct AudioEditorLevelMark {
    double db;
    double offset; // from the lane centre, 0...halfHeight
};
inline std::vector<AudioEditorLevelMark> AudioEditorLevelMarks(double halfHeight, double minSpacing = 6.0) {
    static constexpr double kCandidates[5] = {0.0, -3.0, -6.0, -9.0, -12.0};
    std::vector<AudioEditorLevelMark> result;
    double lastOffset = std::numeric_limits<double>::max();
    for (double db : kCandidates) {
        const double offset = std::pow(10.0, db / 20.0) * halfHeight;
        if (!(lastOffset - offset >= minSpacing || result.empty())) continue;
        if (offset < minSpacing * 0.5) break;
        result.push_back({db, offset});
        lastOffset = offset;
    }
    return result;
}

// ---- Spectral mode engine (mac AudioEditorSpectral.swift) ------------------------
//
// A gain MASK over time x frequency applied to the STFT of the audio the mode
// started from (`State::original`), rendered back into the buffer around the
// columns a stroke touched; where the mask is 1 the original samples are
// copied as they are (untouched audio stays bit-exact). Grid: columns of
// `columnFrames` frames (the STFT hop, wider on long files) x kBands log
// bands from kMinFrequency to Nyquist. STFT: periodic Hann, 75 % overlap (up
// to 97 % on short files, a smaller window on very short ones: `Geometry`),
// analysis + synthesis windows (their squares sum to `windowGain`), original phase,
// magnitudes x the mask (bilinear between columns and bands). The mac uses
// vDSP; here an own radix-2 real FFT (`RealFft`).
namespace spectral {

inline constexpr int kBands = 256;
inline constexpr double kMinFrequency = 40.0;
// Long files get wider columns past this many (mask + spectrogram size).
inline constexpr int kMaxColumns = 24000;
// Short files get a finer grid (a smaller hop) up to this many columns.
inline constexpr int kFineColumns = 4096;
// Short files get a smaller window: at most 1 / this of the file.
inline constexpr int kWindowsPerFile = 6;
// The accentuator at 100 %.
inline constexpr double kMaxBoostDb = 12.0;
// The brush's full-strength share of its radius (soft edge beyond).
inline constexpr double kBrushCore = 0.6;
// Spectrogram colours: black at the floor, white at the ceiling (dBFS per
// bin, a full-scale sine = 0).
inline constexpr float kDisplayFloorDb = -100.0f;
inline constexpr float kDisplayCeilingDb = -10.0f;
// Brightness of the original under a lowered mask: what was taken out stays
// visible, to paint it back.
inline constexpr float kGhostBrightness = 0.3f;

struct Geometry {
    int sampleRate = 44100;
    int frameCount = 0;
    int fftSize = 2048;
    int hop = 512;
    int columnFrames = 512;
    int columns = 1;

    Geometry() = default;
    Geometry(int frames, int rate) : sampleRate(rate), frameCount(frames) {
        // Short files trade low-end detail for timing: the window at most a
        // sixth of the file, down to a quarter of the usual one.
        const int full = rate > 100000 ? 8192 : rate > 50000 ? 4096 : 2048;
        int size = full;
        while (size > full / 4 && size * kWindowsPerFile > frames) size /= 2;
        fftSize = size;
        // The finest grid (up to 32 frames per window) that stays within
        // kFineColumns; long files: 4 (75 % overlap).
        int overlap = 4;
        for (const int o : {32, 16, 8}) {
            const int h = size / o;
            if ((frames + h - 1) / h <= kFineColumns) { overlap = o; break; }
        }
        hop = size / overlap;
        columnFrames = std::max(hop, (frames + kMaxColumns - 1) / kMaxColumns);
        columns = std::max((frames + columnFrames - 1) / columnFrames, 1);
    }
    // Sum of analysis x synthesis window over the overlapping frames (Hann²:
    // 3/8 per frame of overlap).
    float windowGain() const { return (float)(fftSize / hop) * 0.375f; }
    int bins() const { return fftSize / 2 + 1; }
    double maxFrequency() const { return (double)sampleRate / 2.0; }
    double octaves() const { return std::max(std::log2(maxFrequency() / kMinFrequency), 1.0); }
    // 0 (kMinFrequency and below) ... kBands - 1 (Nyquist), fractional.
    double bandPosition(double f) const {
        if (f <= kMinFrequency) return 0.0;
        return std::min(std::log2(f / kMinFrequency) / octaves(), 1.0) * (double)(kBands - 1);
    }
    double frequency(double band) const { return kMinFrequency * std::pow(2.0, band / (double)(kBands - 1) * octaves()); }
    // Column coordinate of a frame: column c's centre is c.
    double column(double frame) const { return frame / (double)columnFrames - 0.5; }
};

// Gains per cell, column-major (`column * kBands + band`): 0 = silent, 1 = as
// recorded, up to +12 dB. Never changed once it is a state's (undo snapshots
// share it): a stroke paints a copy.
struct Mask {
    int columns = 0;
    std::vector<float> values;
    // Every cell holds this value (nullopt = mixed).
    std::optional<float> uniform;

    Mask(int c, float value) : columns(c), values((std::size_t)c * kBands, value), uniform(value) {}
    std::size_t byteCount() const { return values.size() * sizeof(float); }
    void updateUniform() {
        if (values.empty()) { uniform.reset(); return; }
        const auto range = std::minmax_element(values.begin(), values.end());
        if (*range.first == *range.second) uniform = *range.first;
        else uniform.reset();
    }
};
using MaskPtr = std::shared_ptr<Mask>;

// One spectral session: the audio the mode started from, its mask, and the
// editor's buffer generation the mask was rendered into (out of step = the
// audio changed by other means: a new session starts from it). `id` names
// the session (its states share the spectrogram).
struct State {
    int id = 0;
    std::shared_ptr<const AudioEditorBuffer> original;
    Geometry geometry;
    MaskPtr mask;
    int generation = 0;

    static State Make(const AudioEditorBuffer &buffer, int generation) {
        static int lastID = 0;
        State s;
        s.id = ++lastID;
        s.original = std::make_shared<const AudioEditorBuffer>(buffer);
        s.geometry = Geometry(buffer.frameCount(), buffer.sampleRate);
        s.mask = std::make_shared<Mask>(s.geometry.columns, 1.0f);
        s.generation = generation;
        return s;
    }
};

// Inclusive column range.
struct ColumnRange {
    int lower = 0;
    int upper = 0;
};
inline ColumnRange Union(const std::optional<ColumnRange> &a, ColumnRange b) {
    if (!a) return b;
    return ColumnRange{std::min(a->lower, b.lower), std::max(a->upper, b.upper)};
}

enum class Brush { kAttenuate, kAccentuate };

// The highest gain a cell reaches.
inline const float kMaxGain = std::pow(10.0f, (float)kMaxBoostDb / 20.0f);
// Below this a cell counts as SILENT (-60 dB): an accentuator pass brings it
// back to its original level instead of boosting it.
inline constexpr float kSilentGain = 0.001f;
// The attenuator at 100 % on a soft edge (dB stacking needs a finite level):
// -96 dB, the core goes to true silence.
inline const float kFloorGain = std::pow(10.0f, -96.0f / 20.0f);

// What one PASS multiplies a cell's gain by at `intensity` % (passes stack in
// dB): the attenuator 1 - intensity (10 % = -0.9 dB per pass, 50 % = -6 dB,
// 100 % = silence), the accentuator 0 dB -> +12 dB.
inline float Factor(Brush brush, int intensity) {
    const float i = (float)std::clamp(intensity, 0, 100) / 100.0f;
    return brush == Brush::kAttenuate ? 1.0f - i : std::pow(10.0f, (float)kMaxBoostDb * i / 20.0f);
}
// One pass: "-6.0 dB", "-inf dB", "+12.0 dB".
inline std::string LevelText(Brush brush, int intensity) {
    const float g = Factor(brush, intensity);
    if (g <= 0.0f) return "-\xE2\x88\x9E dB";
    const double db = 20.0 * std::log10((double)g);
    if (std::fabs(db) < 0.05) return "0 dB";
    char text[24];
    std::snprintf(text, sizeof(text), "%+.1f dB", db);
    return text;
}

// One brush stroke: paints a copy of the mask. INCREMENTAL per PASS: a pass
// over a cell = the run of consecutive dabs covering it (the brush resting or
// wiggling on it stays one pass); each pass multiplies the cell by `factor` ^
// its strongest touch (dB x touch; at most kMaxGain). Leaving the cell and
// coming back, in the same stroke or a new one, applies it again. An
// accentuator pass over a SILENT cell brings it back to touch x its original
// level instead. Soft edge: full strength up to kBrushCore x the radius, a
// cosine fall-off after.
struct Stroke {
    MaskPtr base;
    MaskPtr mask;
    Brush brush = Brush::kAttenuate;
    float factor = 0.0f;
    // The strongest touch of the cell's current pass.
    std::vector<float> coverage;
    // The cell's current pass revives it (accentuator on silence).
    std::vector<unsigned char> reviving;
    // The last dab that covered the cell (-2 = none): not the previous dab =
    // a new pass.
    std::vector<std::int32_t> lastDab;
    std::int32_t dabCount = 0;
    // Columns painted so far / since the last `takePending` (live preview).
    std::optional<ColumnRange> dirty;
    std::optional<ColumnRange> pending;
    // Last dab position (view points), for the dabs in between.
    std::optional<std::pair<double, double>> lastPoint;

    Stroke(MaskPtr b, Brush br, float f)
        : base(b), mask(std::make_shared<Mask>(*b)), brush(br), factor(f), coverage(b->values.size(), 0.0f),
          reviving(b->values.size(), 0), lastDab(b->values.size(), -2) {
        // Painted from the first dab on: the base's "all one value" must not
        // reach a render of the stroke (a live preview renders it before the
        // release re-measures it; after Clear, the shortcut rendered the
        // painted columns as silence).
        mask->uniform.reset();
    }

    // A dab centred on column `cx`, band `by`; radii in cells.
    void dab(double cx, double by, double rc, double rb) {
        const int c0 = std::max((int)std::floor(cx - rc), 0), c1 = std::min((int)std::ceil(cx + rc), mask->columns - 1);
        const int b0 = std::max((int)std::floor(by - rb), 0), b1 = std::min((int)std::ceil(by + rb), kBands - 1);
        const std::int32_t n = dabCount++;
        if (c0 > c1 || b0 > b1) return;
        const bool accentuate = brush == Brush::kAccentuate, toSilence = factor == 0.0f;
        const float logFactor = std::log(std::max(factor, kFloorGain));
        bool touched = false;
        std::vector<float> &dst = mask->values;
        for (int c = c0; c <= c1; ++c) {
            const double dc = ((double)c - cx) / rc;
            for (int b = b0; b <= b1; ++b) {
                const double db = ((double)b - by) / rb;
                const double d = std::sqrt(dc * dc + db * db);
                if (d >= 1.0) continue;
                const float w = (float)(d <= kBrushCore ? 1.0 : 0.5 + 0.5 * std::cos(kAePi * (d - kBrushCore) / (1.0 - kBrushCore)));
                const std::size_t i = (std::size_t)c * kBands + (std::size_t)b;
                if (lastDab[i] != n - 1) {
                    coverage[i] = 0.0f;
                    reviving[i] = accentuate && dst[i] < kSilentGain;
                }
                lastDab[i] = n;
                if (w <= coverage[i]) continue;
                if (reviving[i]) {
                    dst[i] = std::max(dst[i], w);
                } else {
                    // Only the part of the touch this pass has not given yet:
                    // the products make factor ^ the strongest touch.
                    dst[i] = std::min(dst[i] * std::exp(logFactor * (w - coverage[i])), kMaxGain);
                    if (toSilence && w >= 1.0f) dst[i] = 0.0f;
                }
                coverage[i] = w;
                touched = true;
            }
        }
        if (!touched) return;
        dirty = Union(dirty, ColumnRange{c0, c1});
        pending = Union(pending, ColumnRange{c0, c1});
    }
    // The columns painted since the last call (nullopt = none).
    std::optional<ColumnRange> takePending() {
        std::optional<ColumnRange> p = pending;
        pending.reset();
        return p;
    }
};

// Real FFT of n (a power of two) samples through an n/2 complex FFT. Forward
// unscaled (a Hann-windowed full-scale sine peaks at n / 4), forward then
// inverse = identity. One per thread (it owns its work buffer).
class RealFft {
public:
    using C = std::complex<float>;
    explicit RealFft(int n) : n_(n), m_(n / 2), work_((std::size_t)m_), rev_((std::size_t)m_), tw_((std::size_t)m_ / 2),
                              split_((std::size_t)m_ + 1) {
        int bits = 0;
        while ((1 << bits) < m_) ++bits;
        for (int i = 0; i < m_; ++i) {
            int r = 0;
            for (int b = 0; b < bits; ++b) if (i & (1 << b)) r |= 1 << (bits - 1 - b);
            rev_[(std::size_t)i] = r;
        }
        for (int k = 0; k < m_ / 2; ++k) tw_[(std::size_t)k] = std::polar(1.0f, (float)(-2.0 * kAePi * k / m_));
        for (int k = 0; k <= m_; ++k) split_[(std::size_t)k] = std::polar(1.0f, (float)(-2.0 * kAePi * k / n_));
    }
    // n reals -> bins 0...n/2.
    void forward(const float *x, C *X) {
        for (int i = 0; i < m_; ++i) work_[(std::size_t)rev_[(std::size_t)i]] = C(x[2 * i], x[2 * i + 1]);
        transform(false);
        for (int k = 0; k <= m_; ++k) {
            const C zk = work_[(std::size_t)(k % m_)], zc = std::conj(work_[(std::size_t)((m_ - k) % m_)]);
            const C even = (zk + zc) * 0.5f, odd = (zk - zc) * C(0.0f, -0.5f);
            X[k] = even + split_[(std::size_t)k] * odd;
        }
    }
    // Bins 0...n/2 -> n reals.
    void inverse(const C *X, float *x) {
        for (int k = 0; k < m_; ++k) {
            const C a = X[k], b = std::conj(X[m_ - k]);
            const C even = (a + b) * 0.5f, odd = (a - b) * 0.5f * std::conj(split_[(std::size_t)k]);
            work_[(std::size_t)rev_[(std::size_t)k]] = even + C(0.0f, 1.0f) * odd;
        }
        transform(true);
        const float scale = 1.0f / (float)m_;
        for (int i = 0; i < m_; ++i) {
            x[2 * i] = work_[(std::size_t)i].real() * scale;
            x[2 * i + 1] = work_[(std::size_t)i].imag() * scale;
        }
    }

private:
    void transform(bool inverse) {
        for (int len = 2; len <= m_; len <<= 1) {
            const int half = len / 2, step = m_ / len;
            for (int i = 0; i < m_; i += len) {
                for (int j = 0; j < half; ++j) {
                    C w = tw_[(std::size_t)(j * step)];
                    if (inverse) w = std::conj(w);
                    const C u = work_[(std::size_t)(i + j)], v = work_[(std::size_t)(i + j + half)] * w;
                    work_[(std::size_t)(i + j)] = u + v;
                    work_[(std::size_t)(i + j + half)] = u - v;
                }
            }
        }
    }
    int n_, m_;
    std::vector<C> work_;
    std::vector<int> rev_;
    std::vector<C> tw_;
    std::vector<C> split_;
};

// Periodic Hann.
inline std::vector<float> HannWindow(int n) {
    std::vector<float> w((std::size_t)n);
    for (int i = 0; i < n; ++i) w[(std::size_t)i] = (float)(0.5 - 0.5 * std::cos(2.0 * kAePi * i / n));
    return w;
}

// One channel of `samples` around `start`, windowed (zeros outside the file).
inline void LoadFrame(const AudioEditorBuffer &buffer, int channel, int start, const std::vector<float> &window, float *frame) {
    const int n = (int)window.size(), frames = buffer.frameCount(), ch = buffer.channels;
    for (int i = 0; i < n; ++i) {
        const int f = start + i;
        frame[i] = f >= 0 && f < frames ? buffer.samples[(std::size_t)(f * ch + channel)] * window[(std::size_t)i] : 0.0f;
    }
}

// `tasks` workers on [0, count): threads when there is enough to share.
template <class Body>
inline void Parallel(int count, int minPerTask, Body body) {
    const int hw = (int)std::max(1u, std::thread::hardware_concurrency());
    const int tasks = std::max(1, std::min(hw, count / std::max(minPerTask, 1)));
    const int chunk = (count + tasks - 1) / tasks;
    if (tasks == 1) { body(0, 0, count); return; }
    std::vector<std::thread> threads;
    for (int t = 0; t < tasks; ++t) {
        const int first = t * chunk, last = std::min(count, first + chunk);
        if (first < last) threads.emplace_back([=, &body]() { body(t, first, last); });
    }
    for (std::thread &thread : threads) thread.join();
}

// `current` (= the original through the previous mask) with the audio around
// `columns` rebuilt from the original through `mask`.
inline AudioEditorBuffer Render(const State &state, const Mask &mask, ColumnRange columns, const AudioEditorBuffer &current) {
    const Geometry &g = state.geometry;
    const AudioEditorBuffer &original = *state.original;
    const int n = g.fftSize, hop = g.hop, frames = original.frameCount(), ch = original.channels;
    const double cf = (double)g.columnFrames;
    if (frames <= 0 || frames != current.frameCount() || ch != current.channels || mask.columns != g.columns) return current;
    const auto start = [&](int m) { return m * hop - (n - hop); };
    const int lastFrame = (frames + n - 1) / hop - 1;
    // Frame m's centre (start + n/2) reads the columns either side of it: the
    // frames whose pair touches `columns` changed.
    const double centreShift = (double)(n / 2 - hop);
    const int lo = columns.lower <= 0 ? 0 : std::max(0, (int)std::ceil((((double)columns.lower - 0.5) * cf + centreShift) / hop));
    const int hi = columns.upper >= g.columns - 1
                       ? lastFrame
                       : std::min(lastFrame, (int)std::ceil((((double)columns.upper + 1.5) * cf + centreShift) / hop) - 1);
    if (lo > hi) return current;
    // The samples those frames reach, and every frame reaching them.
    const int regionLo = std::max(start(lo), 0), regionHi = std::min(start(hi) + n, frames);
    const int mA = std::max(0, (int)std::floor((double)(regionLo - hop) / hop) + 1);
    const int mB = std::min(lastFrame, (int)std::ceil((double)(regionHi + n - hop) / hop) - 1);
    const int spanLo = start(mA), spanLen = start(mB) + n - spanLo;

    struct Pair { int a, b; float w; };
    const auto pair = [&](int m) -> Pair {
        const double u = g.column((double)(start(m) + n / 2));
        if (u <= 0.0) return {0, 0, 0.0f};
        const int c = (int)u;
        if (c >= g.columns - 1) return {g.columns - 1, g.columns - 1, 0.0f};
        return {c, c + 1, (float)(u - (double)c)};
    };
    // Columns all 1 (identity) / all 0 (silence), over the ones in play.
    std::vector<char> isOne((std::size_t)g.columns, 0), isZero((std::size_t)g.columns, 0);
    const Pair last = pair(mB);
    for (int c = pair(mA).a; c <= std::max(last.a, last.b); ++c) {
        if (mask.uniform) {
            isOne[(std::size_t)c] = *mask.uniform == 1.0f;
            isZero[(std::size_t)c] = *mask.uniform == 0.0f;
            continue;
        }
        const auto first = mask.values.begin() + (std::ptrdiff_t)c * kBands;
        const auto range = std::minmax_element(first, first + kBands);
        isOne[(std::size_t)c] = *range.first == 1.0f && *range.second == 1.0f;
        isZero[(std::size_t)c] = *range.first == 0.0f && *range.second == 0.0f;
    }
    const std::vector<float> window = HannWindow(n);
    std::vector<int> binBand((std::size_t)g.bins());
    std::vector<float> binWeight((std::size_t)g.bins());
    for (int k = 0; k < g.bins(); ++k) {
        const double p = g.bandPosition((double)k * g.sampleRate / n);
        const int j = std::min((int)p, kBands - 2);
        binBand[(std::size_t)k] = j;
        binWeight[(std::size_t)k] = (float)(p - (double)j);
    }
    struct Part {
        int lo = 0, len = 0;
        std::vector<float> acc;
        std::vector<int> touched;
    };
    const int count = mB - mA + 1;
    std::vector<Part> parts((std::size_t)std::max(1, (int)std::thread::hardware_concurrency()));
    Parallel(count, 16, [&](int t, int firstIndex, int endIndex) {
        const int first = mA + firstIndex, lastM = mA + endIndex - 1;
        Part &part = parts[(std::size_t)t];
        part.lo = start(first);
        part.len = start(lastM) + n - part.lo;
        part.acc.assign((std::size_t)part.len * (std::size_t)ch, 0.0f);
        part.touched.assign((std::size_t)part.len + 1, 0);
        RealFft fft(n);
        std::vector<float> frame((std::size_t)n), bandValues((std::size_t)kBands), gains((std::size_t)g.bins());
        std::vector<RealFft::C> spectrum((std::size_t)g.bins());
        for (int m = first; m <= lastM; ++m) {
            const Pair p = pair(m);
            const bool one = isOne[(std::size_t)p.a] && (p.w == 0.0f || isOne[(std::size_t)p.b]);
            const bool zero = isZero[(std::size_t)p.a] && (p.w == 0.0f || isZero[(std::size_t)p.b]);
            const int s0 = start(m), off = s0 - part.lo;
            if (one) {
                for (int c = 0; c < ch; ++c) {
                    for (int i = 0; i < n; ++i) {
                        const int f = s0 + i;
                        if (f >= 0 && f < frames) {
                            const float w = window[(std::size_t)i];
                            part.acc[(std::size_t)(c * part.len + off + i)] += original.samples[(std::size_t)(f * ch + c)] * w * w;
                        }
                    }
                }
                continue;
            }
            part.touched[(std::size_t)off] += 1;
            part.touched[(std::size_t)(off + n)] -= 1;
            if (zero) continue;
            for (int j = 0; j < kBands; ++j) {
                const float va = mask.values[(std::size_t)(p.a * kBands + j)], vb = mask.values[(std::size_t)(p.b * kBands + j)];
                bandValues[(std::size_t)j] = va + (vb - va) * p.w;
            }
            for (int k = 0; k < g.bins(); ++k) {
                const int j = binBand[(std::size_t)k];
                gains[(std::size_t)k] = bandValues[(std::size_t)j] + (bandValues[(std::size_t)j + 1] - bandValues[(std::size_t)j]) * binWeight[(std::size_t)k];
            }
            for (int c = 0; c < ch; ++c) {
                LoadFrame(original, c, s0, window, frame.data());
                fft.forward(frame.data(), spectrum.data());
                for (int k = 0; k < g.bins(); ++k) spectrum[(std::size_t)k] *= gains[(std::size_t)k];
                fft.inverse(spectrum.data(), frame.data());
                for (int i = 0; i < n; ++i) part.acc[(std::size_t)(c * part.len + off + i)] += frame[(std::size_t)i] * window[(std::size_t)i];
            }
        }
    });
    std::vector<float> acc((std::size_t)spanLen * (std::size_t)ch, 0.0f);
    std::vector<int> touched((std::size_t)spanLen + 1, 0);
    for (const Part &part : parts) {
        if (part.len <= 0) continue;
        const int off = part.lo - spanLo;
        for (int c = 0; c < ch; ++c) {
            for (int i = 0; i < part.len; ++i) acc[(std::size_t)(c * spanLen + off + i)] += part.acc[(std::size_t)(c * part.len + i)];
        }
        for (int i = 0; i <= part.len; ++i) touched[(std::size_t)(off + i)] += part.touched[(std::size_t)i];
    }
    AudioEditorBuffer out = current;
    const float windowGain = g.windowGain();
    int cover = 0;
    for (int i = 0; i < regionLo - spanLo; ++i) cover += touched[(std::size_t)i];
    for (int f = regionLo; f < regionHi; ++f) {
        const int local = f - spanLo;
        cover += touched[(std::size_t)local];
        for (int c = 0; c < ch; ++c) {
            const std::size_t at = (std::size_t)(f * ch + c);
            out.samples[at] = cover > 0 ? acc[(std::size_t)(c * spanLen + local)] / windowGain : original.samples[at];
        }
    }
    return out;
}

// The original's level per cell (loudest channel), for drawing.
struct Analysis {
    int stateID = 0;
    int columns = 0;
    // Column-major, 0 = -120 dBFS or less ... 255 = 0 dBFS.
    std::vector<std::uint8_t> levels;
    static float Db(std::uint8_t level) { return (float)level / 255.0f * 120.0f - 120.0f; }
};
using AnalysisPtr = std::shared_ptr<const Analysis>;

// One FFT per column, centred on it.
inline AnalysisPtr Analyze(const State &state) {
    const Geometry &g = state.geometry;
    const AudioEditorBuffer &buffer = *state.original;
    const int n = g.fftSize, ch = buffer.channels, columns = g.columns;
    const double binHz = (double)g.sampleRate / n;
    // Per band: the bins inside it (max), or where to interpolate when it is
    // narrower than a bin.
    struct BandBins { int lo, hi; double at; };
    std::vector<BandBins> bandBins((std::size_t)kBands);
    for (int j = 0; j < kBands; ++j) {
        const double below = g.frequency((double)j - 0.5), above = g.frequency((double)j + 0.5);
        bandBins[(std::size_t)j] = {std::max((int)std::ceil(below / binHz), 0), std::min((int)std::floor(above / binHz), g.bins() - 1),
                                    g.frequency((double)j) / binHz};
    }
    const float fullScale = (float)n / 4.0f;
    auto analysis = std::make_shared<Analysis>();
    analysis->stateID = state.id;
    analysis->columns = columns;
    analysis->levels.assign((std::size_t)columns * kBands, 0);
    const std::vector<float> window = HannWindow(n);
    Parallel(columns, 32, [&](int, int first, int end) {
        RealFft fft(n);
        std::vector<float> frame((std::size_t)n), magnitudes((std::size_t)g.bins());
        std::vector<RealFft::C> spectrum((std::size_t)g.bins());
        for (int column = first; column < end; ++column) {
            const int s0 = (int)(((double)column + 0.5) * g.columnFrames) - n / 2;
            std::fill(magnitudes.begin(), magnitudes.end(), 0.0f);
            for (int c = 0; c < ch; ++c) {
                LoadFrame(buffer, c, s0, window, frame.data());
                fft.forward(frame.data(), spectrum.data());
                for (int k = 0; k < g.bins(); ++k) magnitudes[(std::size_t)k] = std::max(magnitudes[(std::size_t)k], std::abs(spectrum[(std::size_t)k]));
            }
            for (int j = 0; j < kBands; ++j) {
                const BandBins &bb = bandBins[(std::size_t)j];
                float v = 0.0f;
                if (bb.hi >= bb.lo) {
                    for (int k = bb.lo; k <= bb.hi; ++k) v = std::max(v, magnitudes[(std::size_t)k]);
                } else {
                    const int k = std::min((int)bb.at, n / 2 - 1);
                    const float w = (float)(bb.at - (double)k);
                    v = magnitudes[(std::size_t)k] + (magnitudes[(std::size_t)k + 1] - magnitudes[(std::size_t)k]) * w;
                }
                const float db = 20.0f * std::log10(std::max(v / fullScale, 1e-7f));
                analysis->levels[(std::size_t)(column * kBands + j)] = (std::uint8_t)std::lround(std::clamp((db + 120.0f) / 120.0f * 255.0f, 0.0f, 255.0f));
            }
        }
    });
    return analysis;
}

// Spectrogram colours, dark to light (an "inferno"-like ramp).
inline const std::array<std::array<std::uint8_t, 3>, 256> &Palette() {
    static const std::array<std::array<std::uint8_t, 3>, 256> palette = [] {
        const float stops[][4] = {{0.0f, 0, 0, 4},         {0.15f, 31, 12, 72},  {0.3f, 85, 15, 109},
                                  {0.45f, 136, 34, 106},   {0.6f, 186, 54, 85},  {0.72f, 227, 89, 51},
                                  {0.84f, 249, 140, 10},   {0.93f, 249, 201, 50}, {1.0f, 252, 255, 164}};
        const int stopCount = (int)(sizeof(stops) / sizeof(stops[0]));
        std::array<std::array<std::uint8_t, 3>, 256> out{};
        for (int i = 0; i < 256; ++i) {
            const float t = (float)i / 255.0f;
            int k = 0;
            while (k + 2 < stopCount && stops[k + 1][0] <= t) ++k;
            const float w = (t - stops[k][0]) / (stops[k + 1][0] - stops[k][0]);
            for (int c = 0; c < 3; ++c) out[(std::size_t)i][(std::size_t)c] = (std::uint8_t)std::lround(stops[k][c + 1] + (stops[k + 1][c + 1] - stops[k][c + 1]) * w);
        }
        return out;
    }();
    return palette;
}

// The view's spectrogram into `pixels` (`width` x `height`, `bytesPerRow`;
// the R / G / B / A byte offsets of the platform's format), top = Nyquist:
// the original's levels through the mask, over a dim ghost of the original.
// Zoomed out, a pixel column takes its columns' loudest level and their mean
// gain.
inline void Image(const Analysis &analysis, const Mask &mask, const Geometry &g, double startFrame, double frameLength,
                  int width, int height, std::uint8_t *pixels, std::size_t bytesPerRow, int r, int gOff, int b, int a) {
    if (width <= 0 || height <= 0 || analysis.columns != mask.columns || frameLength <= 0.0) return;
    const int columns = mask.columns;
    const double cf = (double)g.columnFrames;
    const float range = kDisplayCeilingDb - kDisplayFloorDb;
    const auto &palette = Palette();
    const auto index = [&](float db) { return (int)(std::clamp((db - kDisplayFloorDb) / range, 0.0f, 1.0f) * 255.0f); };
    std::vector<int> rowBand((std::size_t)height);
    std::vector<float> rowWeight((std::size_t)height);
    for (int y = 0; y < height; ++y) {
        const double p = (1.0 - ((double)y + 0.5) / height) * (double)(kBands - 1);
        const int j = std::clamp((int)p, 0, kBands - 2);
        rowBand[(std::size_t)y] = j;
        rowWeight[(std::size_t)y] = (float)(p - (double)j);
    }
    const bool reduces = frameLength / (double)width >= cf * 1.5;
    std::vector<float> level((std::size_t)kBands), gainDb((std::size_t)kBands);
    const auto gainToDb = [](float m) { return m > 1e-10f ? 20.0f * std::log10(m) : -200.0f; };
    for (int x = 0; x < width; ++x) {
        const double f0 = startFrame + (double)x * frameLength / width, f1 = f0 + frameLength / width;
        const int ca = std::clamp((int)(f0 / cf), 0, columns - 1);
        const int cb = std::clamp((int)std::ceil(f1 / cf) - 1, ca, columns - 1);
        if (reduces && cb > ca) {
            for (int j = 0; j < kBands; ++j) {
                std::uint8_t top = 0;
                float sum = 0.0f;
                for (int c = ca; c <= cb; ++c) {
                    top = std::max(top, analysis.levels[(std::size_t)(c * kBands + j)]);
                    sum += mask.values[(std::size_t)(c * kBands + j)];
                }
                level[(std::size_t)j] = Analysis::Db(top);
                gainDb[(std::size_t)j] = gainToDb(sum / (float)(cb - ca + 1));
            }
        } else {
            const double u = g.column((f0 + f1) / 2.0);
            const int c0 = std::clamp((int)std::floor(u), 0, columns - 1), c1 = std::min(c0 + 1, columns - 1);
            const float w = (float)std::clamp(u - (double)c0, 0.0, 1.0);
            for (int j = 0; j < kBands; ++j) {
                const float la = Analysis::Db(analysis.levels[(std::size_t)(c0 * kBands + j)]);
                const float lb = Analysis::Db(analysis.levels[(std::size_t)(c1 * kBands + j)]);
                level[(std::size_t)j] = la + (lb - la) * w;
                const float ma = mask.values[(std::size_t)(c0 * kBands + j)], mb = mask.values[(std::size_t)(c1 * kBands + j)];
                gainDb[(std::size_t)j] = gainToDb(ma + (mb - ma) * w);
            }
        }
        for (int y = 0; y < height; ++y) {
            const int j = rowBand[(std::size_t)y];
            const float t = rowWeight[(std::size_t)y];
            const float l = level[(std::size_t)j] + (level[(std::size_t)j + 1] - level[(std::size_t)j]) * t;
            const float gdb = gainDb[(std::size_t)j] + (gainDb[(std::size_t)j + 1] - gainDb[(std::size_t)j]) * t;
            std::array<std::uint8_t, 3> color = palette[(std::size_t)index(l + gdb)];
            if (gdb < 0.0f) {
                const auto &ghost = palette[(std::size_t)index(l)];
                for (int c = 0; c < 3; ++c) color[(std::size_t)c] = std::max(color[(std::size_t)c], (std::uint8_t)((float)ghost[(std::size_t)c] * kGhostBrightness));
            }
            std::uint8_t *px = pixels + (std::size_t)y * bytesPerRow + (std::size_t)x * 4;
            px[r] = color[0];
            px[gOff] = color[1];
            px[b] = color[2];
            px[a] = 255;
        }
    }
}

} // namespace spectral

// What the drag handle carries, built by the host on pick-up (mac
// `AudioEditorDragExport`): the WAV bytes, the file name a target should see,
// and the persistent folder real-file targets get it written to.
struct AudioEditorDragExport {
    std::string fileName;
    std::vector<std::uint8_t> data;
    std::filesystem::path folder;
};

// ---- Model (mac AudioEditorModel) ---------------------------------------------

class AudioEditorModel {
public:
    enum class Dialog { kNone, kGain, kNormalize, kMono, kTimeStretch };
    // TS algorithm: Clean = WSOLA + Hermite pitch, S950 = the Akai cyclic
    // splice (CYCLE / Auto apply to it only). Session state.
    enum class StretchMode { kClean, kS950 };

    static constexpr int kGainMin = -12, kGainMax = 12;
    static constexpr int kNormalizeMin = -12, kNormalizeMax = 0;
    // Headroom for the filter's resonance / GAIN drive downstream.
    static constexpr int kNormalizeDefaultDb = -3;
    // Points around a selection edge that grab the edge instead of starting a
    // new selection.
    static constexpr double kEdgeGrabWidth = 15.0;
    static constexpr double kMinVisibleFrames = 16.0;
    static constexpr double kDragZoomPointsPerDouble = 64.0;
    static constexpr double kWheelZoomPointsPerDouble = 240.0;
    static constexpr std::size_t kUndoDepthLimit = 24;
    static constexpr std::size_t kUndoByteLimit = (std::size_t)256 << 20;

    // Editor -> host: the buffer after every edit (incl. undo / redo), with how
    // the frames moved (`None` when the length did not change or the mapping
    // is unknown — undo / redo).
    std::function<void(const AudioEditorBuffer &, const AudioEditorLengthChange &)> onAudioChanged;
    // Editor -> host: the Close button.
    std::function<void()> onClose;
    // Editor -> host: the drag handle was picked up — encode `activeRange`
    // (the selection, else the whole buffer) for the drag (Explorer, a DAW's
    // arrangement); nullopt = nothing to drag. The view writes the file.
    std::function<std::optional<AudioEditorDragExport>(FrameRange)> onDragExport;
    // MIDI capture toggle (top bar, left): while ON the host plays
    // `activeRange` from its MIDI input instead of its instrument. The host
    // seeds it (a user preference) and hears every flip. Loop next to it: the
    // played range repeats while the key is held, and Play runs forever.
    std::function<void(bool)> onMidiCaptureChanged;
    std::function<void(bool)> onLoopChanged;
    // Play (top bar, far left): the host previews `activeRange` raw, to its
    // end or forever with Loop ON. Host-driven `previewPlaying`: the host sets
    // it, and clears it when the preview ran out.
    std::function<void(bool)> onPreviewChanged;
    // Editor -> host: the audio to HEAR while a spectral stroke paints (no
    // edit yet: the release's `onAudioChanged` follows); nullptr = the stroke
    // was cancelled, back to the editor's buffer.
    std::function<void(const AudioEditorBuffer *)> onSpectralPreview;
    // Editor -> host: a brush setting changed (the host remembers them).
    std::function<void()> onSpectralSettingsChanged;
    // Editor -> host: Convert to Mono was applied (the host remembers
    // `monoSource`).
    std::function<void()> onMonoSourceChanged;

    // ---- Host API
    // New material from the host: history is dropped, the viewport shows
    // everything, the cursor / selection land where the host asks (clamped).
    void load(AudioEditorBuffer newBuffer, std::optional<FrameRange> selection, int cursor) {
        setBuffer(std::move(newBuffer));
        undoStack_.clear();
        redoStack_.clear();
        selection_ = selection ? buffer_.clampedRange(*selection) : std::nullopt;
        cursorFrame_ = buffer_.clampedFrame(cursor);
        zoom_ = 1.0;
        centerFrame_ = (double)buffer_.frameCount() / 2.0;
        dialog_ = Dialog::kNone;
        pointer_ = Pointer{};
        spectral_.reset();
        spectralStroke_.reset();
        spectralPreview_.reset();
        spectralAnalysis_.reset();
        ++spectralRevision_;
        syncSpectral();
    }
    void close() {
        dialog_ = Dialog::kNone;
        if (onClose) onClose();
    }

    // ---- State
    const AudioEditorBuffer &buffer() const { return buffer_; }
    const std::vector<std::vector<float>> &lanes() const { return lanes_; }
    int cursorFrame() const { return cursorFrame_; }
    const std::optional<FrameRange> &selection() const { return selection_; }
    bool hasSelection() const { return selection_.has_value(); }
    // Cut never empties the buffer (the host has no use for a 0-frame sample).
    bool canCut() const { return selection_ && selection_->count() < buffer_.frameCount(); }
    bool canPaste() const { return clipboard_ && !clipboard_->empty(); }
    bool canUndo() const { return !undoStack_.empty(); }
    bool canRedo() const { return !redoStack_.empty(); }
    bool isStereo() const { return buffer_.channels > 1; }
    // What the actions act on: the selection, else everything.
    std::optional<FrameRange> activeRange() const {
        if (selection_) return selection_;
        if (buffer_.empty()) return std::nullopt;
        return FrameRange{0, buffer_.frameCount()};
    }
    // True while a selection edge is being dragged (the view shows a resize
    // chip on the moving edge, which is the cursor).
    bool resizingEdge() const { return pointer_.mode == Pointer::Mode::kEdge; }

    Dialog dialog() const { return dialog_; }
    int gainDb = 0;
    int normalizeDb = kNormalizeDefaultDb;
    // Convert to Mono: the last choice applied (host-seeded preference).
    aeops::MonoSource monoSource = aeops::MonoSource::kMix;
    StretchMode stretchMode = StretchMode::kClean;
    int stretchTimePercent = 100;
    int stretchCycle = aeops::kStretchCycleDefault;
    int stretchSemitones = 0;
    int stretchCents = 0;
    // Ruler + readout unit; a click on the time ruler toggles it.
    AudioEditorTimeUnit timeUnit = AudioEditorTimeUnit::kSeconds;
    bool midiCaptureEnabled = false;
    bool loopEnabled = false;
    bool previewPlaying = false;
    // Host-driven, purely visual (frames of the CURRENT buffer).
    std::vector<double> playheads;

    void togglePreview() {
        if (onPreviewChanged) onPreviewChanged(!previewPlaying);
    }

    void toggleMidiCapture() {
        midiCaptureEnabled = !midiCaptureEnabled;
        if (onMidiCaptureChanged) onMidiCaptureChanged(midiCaptureEnabled);
    }
    void toggleLoop() {
        loopEnabled = !loopEnabled;
        if (onLoopChanged) onLoopChanged(loopEnabled);
    }

    // ---- Actions
    void cut() {
        if (!canCut()) return;
        const FrameRange range = *selection_;
        clipboard_ = aeops::Slice(buffer_, range);
        commit(aeops::Removing(buffer_, range), range.lower, std::nullopt, AudioEditorLengthChange::Removed(range));
    }
    void copy() {
        if (!selection_) return;
        clipboard_ = aeops::Slice(buffer_, *selection_);
    }
    void paste() {
        if (!canPaste()) return;
        const AudioEditorBuffer clip = *clipboard_;
        AudioEditorBuffer base = buffer_;
        int at = cursorFrame_;
        AudioEditorLengthChange change = AudioEditorLengthChange::Inserted(at, clip.frameCount());
        if (selection_) {
            base = aeops::Removing(base, *selection_);
            at = selection_->lower;
            change = AudioEditorLengthChange::Replaced(*selection_, clip.frameCount());
        }
        at = base.clampedFrame(at);
        commit(aeops::Inserting(base, clip, at), at + clip.frameCount(), std::nullopt, change);
    }
    // Convert to Mono: opens on the last choice applied.
    void openMonoDialog() {
        if (!isStereo()) return;
        dialog_ = Dialog::kMono;
    }
    void trim() {
        if (!selection_) return;
        const FrameRange range = *selection_;
        commit(aeops::Trimmed(buffer_, range), 0, std::nullopt, AudioEditorLengthChange::Kept(range));
    }
    void silence() {
        if (!selection_) return;
        commit(aeops::Silenced(buffer_, *selection_), cursorFrame_, selection_);
    }
    // Reverse acts on the selection, else the whole buffer (like Gain).
    void reverse() {
        const std::optional<FrameRange> range = activeRange();
        if (!range) return;
        commit(aeops::Reversed(buffer_, *range), cursorFrame_, selection_);
    }
    void fadeIn() {
        if (!selection_) return;
        commit(aeops::FadeIn(buffer_, *selection_), cursorFrame_, selection_);
    }
    void fadeOut() {
        if (!selection_) return;
        commit(aeops::FadeOut(buffer_, *selection_), cursorFrame_, selection_);
    }
    void openGainDialog() {
        if (!activeRange()) return;
        gainDb = 0;
        dialog_ = Dialog::kGain;
    }
    void openNormalizeDialog() {
        if (!activeRange()) return;
        normalizeDb = kNormalizeDefaultDb;
        dialog_ = Dialog::kNormalize;
    }
    std::optional<AudioEditorDragExport> dragExport() {
        const std::optional<FrameRange> range = activeRange();
        if (!range || !onDragExport) return std::nullopt;
        return onDragExport(*range);
    }
    void openStretchDialog() {
        if (!activeRange()) return;
        stretchTimePercent = 100;
        stretchSemitones = 0;
        stretchCents = 0;
        dialog_ = Dialog::kTimeStretch;
    }
    // AUTO-D: pitch-synchronous cycle for the material under the action.
    void autoStretchCycle() {
        const std::optional<FrameRange> range = activeRange();
        if (!range) return;
        stretchCycle = aeops::AutoCycle(buffer_, *range);
    }
    void confirmDialog() {
        const Dialog dialog = dialog_;
        const std::optional<FrameRange> range = activeRange();
        dialog_ = Dialog::kNone;
        if (dialog == Dialog::kNone || !range) return;
        switch (dialog) {
            case Dialog::kGain:
                commit(aeops::Gain(buffer_, *range, (double)gainDb), cursorFrame_, selection_);
                break;
            case Dialog::kNormalize:
                commit(aeops::Normalized(buffer_, *range, (double)normalizeDb), cursorFrame_, selection_);
                break;
            case Dialog::kMono:
                if (onMonoSourceChanged) onMonoSourceChanged();
                commit(aeops::Mono(buffer_, monoSource), cursorFrame_, selection_);
                break;
            case Dialog::kTimeStretch: {
                const AudioEditorBuffer next =
                    stretchMode == StretchMode::kClean
                        ? aeops::CleanStretched(buffer_, *range, stretchTimePercent, stretchSemitones, stretchCents)
                        : aeops::TimeStretched(buffer_, *range, stretchTimePercent, stretchCycle, stretchSemitones, stretchCents);
                const int outCount = next.frameCount() - (buffer_.frameCount() - range->count());
                const FrameRange stretched{range->lower, range->lower + outCount};
                commit(next, stretched.upper, selection_ ? std::optional<FrameRange>(stretched) : std::nullopt,
                       AudioEditorLengthChange::Replaced(*range, outCount));
                break;
            }
            case Dialog::kNone:
                break;
        }
    }
    void cancelDialog() { dialog_ = Dialog::kNone; }

    // Double-click on the wave: whole buffer selected AND shown.
    void selectAll() {
        if (buffer_.empty()) return;
        recordSelectionStep(cursorFrame_, selection_, FrameRange{0, buffer_.frameCount()});
        selection_ = FrameRange{0, buffer_.frameCount()};
        cursorFrame_ = buffer_.frameCount();
        zoom_ = 1.0;
        centerFrame_ = (double)buffer_.frameCount() / 2.0;
    }
    void toggleTimeUnit() {
        timeUnit = timeUnit == AudioEditorTimeUnit::kSeconds ? AudioEditorTimeUnit::kSamples : AudioEditorTimeUnit::kSeconds;
    }
    void undo() {
        if (undoStack_.empty()) return;
        Snapshot snapshot = std::move(undoStack_.back());
        undoStack_.pop_back();
        redoStack_.push_back(inverse(snapshot));
        restore(std::move(snapshot));
    }
    void redo() {
        if (redoStack_.empty()) return;
        Snapshot snapshot = std::move(redoStack_.back());
        redoStack_.pop_back();
        undoStack_.push_back(inverse(snapshot));
        restore(std::move(snapshot));
    }

    // ---- Viewport (zoom 1 = whole buffer across the wave area)
    struct Viewport {
        double start;
        double length;
    };
    double totalFrames() const { return (double)std::max(buffer_.frameCount(), 1); }
    Viewport viewport() const {
        const double z = std::clamp(zoom_, 1.0, maxZoom());
        const double length = std::max(totalFrames() / z, 1.0);
        const double start = std::clamp(centerFrame_ - length / 2.0, 0.0, std::max(totalFrames() - length, 0.0));
        return {start, length};
    }
    double x(double frame, double width) const {
        const Viewport v = viewport();
        return (frame - v.start) / v.length * width;
    }
    double frame(double x, double width) const {
        const Viewport v = viewport();
        return v.start + x / std::max(width, 1.0) * v.length;
    }
    // Multiplies the zoom, keeping the frame under `anchorX` in place.
    void zoomBy(double factor, double anchorX, double width) {
        setZoom(zoom_ * factor, frame(anchorX, width), anchorX, width);
    }
    // Scrolls by `dx` points (content follows the pointer).
    void pan(double dx, double width) { centerFrame_ -= dx / std::max(width, 1.0) * viewport().length; }
    void wheel(double deltaX, double deltaY, double x, double width) {
        if (deltaY != 0.0) zoomBy(std::pow(2.0, deltaY / kWheelZoomPointsPerDouble), x, width);
        if (deltaX != 0.0) pan(deltaX, width);
    }

    // ---- Wave pointer (click = cursor, drag = selection, edge drag = resize)
    // x positions (wave area points) of the selection edges, for the hover cursor.
    std::vector<double> selectionEdgeXs(double width) const {
        std::vector<double> xs;
        if (!selection_) return xs;
        for (double edge : {x((double)selection_->lower, width), x((double)selection_->upper, width)}) {
            if (edge >= 0.0 && edge <= width) xs.push_back(edge);
        }
        return xs;
    }
    bool isNearSelectionEdge(double px, double width) const {
        for (double edge : selectionEdgeXs(width)) if (std::fabs(edge - px) <= kEdgeGrabWidth) return true;
        return false;
    }
    void wavePointerDown(double px, double width) {
        dialog_ = Dialog::kNone;
        press_ = Press{true, cursorFrame_, selection_};
        if (selection_) {
            const double x0 = x((double)selection_->lower, width);
            const double x1 = x((double)selection_->upper, width);
            // Grabbing an edge parks the cursor on it right away (the resize
            // chip sits on the cursor).
            if (std::fabs(px - x1) <= kEdgeGrabWidth) {
                pointer_ = Pointer{Pointer::Mode::kEdge, selection_->lower};
                cursorFrame_ = selection_->upper;
                return;
            }
            if (std::fabs(px - x0) <= kEdgeGrabWidth) {
                pointer_ = Pointer{Pointer::Mode::kEdge, selection_->upper};
                cursorFrame_ = selection_->lower;
                return;
            }
        }
        const int f = frameIndex(px, width);
        pointer_ = Pointer{Pointer::Mode::kCursor, f};
        cursorFrame_ = f;
        selection_ = std::nullopt;
    }
    void wavePointerDragged(double px, double width) {
        if (pointer_.mode == Pointer::Mode::kNone) return;
        const int f = frameIndex(std::clamp(px, 0.0, width), width);
        const int other = pointer_.anchor;
        cursorFrame_ = f;
        if (f == other) selection_ = std::nullopt;
        else selection_ = FrameRange{std::min(f, other), std::max(f, other)};
    }
    void wavePointerUp() {
        if (press_.active) recordSelectionStep(press_.cursor, press_.selection, selection_);
        pointer_ = Pointer{};
        press_ = Press{};
    }

    // ---- Ruler pointer (drag down = zoom in, up = out; a plain click toggles
    // the unit)
    void rulerPointerDown(double px, double py, double width) {
        rulerDrag_ = RulerDrag{true, frame(px, width), zoom_, px, py, false};
    }
    void rulerPointerDragged(double px, double py, double width) {
        if (!rulerDrag_.active) return;
        if (!rulerDrag_.moved && std::hypot(px - rulerDrag_.startX, py - rulerDrag_.startY) < 3.0) return;
        rulerDrag_.moved = true;
        const double next = rulerDrag_.startZoom * std::pow(2.0, (py - rulerDrag_.startY) / kDragZoomPointsPerDouble);
        setZoom(next, rulerDrag_.anchorFrame, px, width);
    }
    void rulerPointerUp() {
        if (rulerDrag_.active && !rulerDrag_.moved) toggleTimeUnit();
        rulerDrag_ = RulerDrag{};
    }

    // ---- Spectral mode (mac twin): a drag paints the brush, heard while it
    // paints; the audio is rebuilt and becomes an undo step at the release.
    // Brush, size (diameter, points), intensity: the size and intensity shared
    // by both brushes, the host seeds and remembers them
    // (`onSpectralSettingsChanged`).
    static constexpr int kSpectralSizeMin = 4, kSpectralSizeMax = 400;
    static constexpr int kSpectralDefaultSize = 40, kSpectralDefaultIntensity = 50;
    spectral::Brush spectralBrush = spectral::Brush::kAttenuate;
    int spectralSize = kSpectralDefaultSize;
    int spectralIntensityPercent = kSpectralDefaultIntensity;
    // The brush outline's centre on the wave area (nullopt = pointer away).
    std::optional<std::pair<double, double>> spectralBrushPoint;

    bool spectralEnabled() const { return spectralEnabled_; }
    const std::optional<spectral::State> &spectralState() const { return spectral_; }
    const spectral::AnalysisPtr &spectralAnalysis() const { return spectralAnalysis_; }
    int spectralRevision() const { return spectralRevision_; }
    // The mask on screen: the stroke's while painting.
    spectral::MaskPtr spectralMask() const {
        if (spectralStroke_) return spectralStroke_->mask;
        return spectral_ ? spectral_->mask : nullptr;
    }
    bool spectralStroking() const { return spectralStroke_.has_value(); }
    bool canClearSpectrum() const {
        return spectralEnabled_ && !buffer_.empty() && !(spectral_ && spectral_->mask->uniform == 0.0f);
    }
    bool canResetSpectrum() const { return spectralEnabled_ && spectral_ && spectral_->mask->uniform != 1.0f; }
    int spectralBrushSize() const { return spectralSize; }
    int spectralIntensity() const { return spectralIntensityPercent; }
    void setSpectralBrush(spectral::Brush brush) {
        if (spectralBrush == brush) return;
        spectralBrush = brush;
        notifySpectralSettings();
    }
    void notifySpectralSettings() {
        if (onSpectralSettingsChanged) onSpectralSettingsChanged();
    }

    void toggleSpectral() {
        spectralEnabled_ = !spectralEnabled_;
        if (spectralEnabled_) {
            syncSpectral();
        } else {
            spectralStroke_.reset();
            if (endSpectralPreview() && onSpectralPreview) onSpectralPreview(nullptr);
            spectralBrushPoint.reset();
        }
    }
    // Every frequency out (the brushes then paint some back) / the audio as
    // Spectral mode found it.
    void clearSpectrum() { setSpectrum(0.0f); }
    void resetSpectrum() { setSpectrum(1.0f); }

    // Wave-area points (`height` = the spectrum's). `otherBrush` (a right
    // drag): the brush not chosen, with the chosen one's size / intensity.
    void spectralPointerDown(double px, double py, double width, double height, bool otherBrush) {
        dialog_ = Dialog::kNone;
        syncSpectral();
        if (!spectral_) return;
        const spectral::Brush brush = otherBrush ? (spectralBrush == spectral::Brush::kAttenuate ? spectral::Brush::kAccentuate
                                                                                                 : spectral::Brush::kAttenuate)
                                                 : spectralBrush;
        spectralStroke_.emplace(spectral_->mask, brush, spectral::Factor(brush, spectralIntensity()));
        spectralPaint(px, py, width, height);
    }
    void spectralPointerDragged(double px, double py, double width, double height) { spectralPaint(px, py, width, height); }
    // The stroke becomes the edit: the preview (when one played) plus what was
    // painted since, else the whole stroke.
    void spectralPointerUp() {
        if (!spectralStroke_) return;
        spectral::Stroke stroke = std::move(*spectralStroke_);
        spectralStroke_.reset();
        std::optional<AudioEditorBuffer> preview = endSpectralPreview();
        if (!stroke.dirty) { ++spectralRevision_; return; }
        stroke.mask->updateUniform();
        if (preview) applySpectral(stroke.mask, stroke.takePending(), &*preview);
        else applySpectral(stroke.mask, stroke.dirty, nullptr);
    }
    void spectralPointerCancelled() {
        spectralStroke_.reset();
        if (endSpectralPreview() && onSpectralPreview) onSpectralPreview(nullptr);
        ++spectralRevision_;
    }
    // The host's timer while a stroke paints: the trailing preview render
    // after a pause.
    void spectralTick() { updateSpectralPreview(); }

private:
    // `buffer` empty (nullopt) = a selection-only step (the audio did not change).
    // `spectral`: the spectral session that buffer came from (audio steps
    // only; nullopt = none in step with it).
    struct Snapshot {
        std::optional<AudioEditorBuffer> buffer;
        int cursor;
        std::optional<FrameRange> selection;
        std::optional<spectral::State> spectral;
    };

    void setSpectrum(float value) {
        if (!spectralEnabled_) return;
        syncSpectral();
        if (!spectral_ || spectral_->mask->uniform == value) return;
        spectralStroke_.reset();
        spectralPreview_.reset();
        applySpectral(std::make_shared<spectral::Mask>(spectral_->geometry.columns, value),
                      spectral::ColumnRange{0, spectral_->geometry.columns - 1}, nullptr);
    }
    // A session in step with the buffer (Spectral mode only): the audio
    // changed by other means (an edit, undo past the session) = a new one
    // from the current audio. The spectrogram is built here (synchronous).
    void syncSpectral() {
        if (!spectralEnabled_ || buffer_.empty()) return;
        if (!spectral_ || spectral_->generation != generation_) {
            spectral_ = spectral::State::Make(buffer_, generation_);
            ++spectralRevision_;
        }
        if (!spectralAnalysis_ || spectralAnalysis_->stateID != spectral_->id) spectralAnalysis_ = spectral::Analyze(*spectral_);
    }
    // `mask` rendered into `base` (default: the buffer) around `columns`
    // (nullopt = `base` is already that audio): one undo step.
    void applySpectral(spectral::MaskPtr mask, std::optional<spectral::ColumnRange> columns, const AudioEditorBuffer *base) {
        if (!spectral_) return;
        spectral::State state = *spectral_;
        const AudioEditorBuffer &from = base != nullptr ? *base : buffer_;
        AudioEditorBuffer next = columns ? spectral::Render(state, *mask, *columns, from) : from;
        state.mask = std::move(mask);
        commit(std::move(next), cursorFrame_, selection_, AudioEditorLengthChange::None(), std::move(state));
    }
    // Live preview: the columns painted since the last render, rendered into
    // the preview and handed to the host — at most every
    // `spectralPreviewInterval_` (the host's tick catches a pause).
    void updateSpectralPreview() {
        if (!onSpectralPreview || !spectralStroke_ || !spectral_ || !spectralStroke_->pending) return;
        const double now = NowSeconds();
        if (now < spectralPreviewTime_ + spectralPreviewInterval_) return;
        const std::optional<spectral::ColumnRange> columns = spectralStroke_->takePending();
        if (!columns) return;
        spectralPreview_ = spectral::Render(*spectral_, *spectralStroke_->mask, *columns, spectralPreview_ ? *spectralPreview_ : buffer_);
        onSpectralPreview(&*spectralPreview_);
        const double done = NowSeconds();
        spectralPreviewTime_ = done;
        spectralPreviewInterval_ = std::max(0.04, 2.0 * (done - now));
    }
    std::optional<AudioEditorBuffer> endSpectralPreview() {
        std::optional<AudioEditorBuffer> preview = std::move(spectralPreview_);
        spectralPreview_.reset();
        return preview;
    }
    // Dabs from the last point to `point`, a quarter of the radius apart: a
    // round brush on screen, whatever the zoom.
    void spectralPaint(double px, double py, double width, double height) {
        if (!spectralStroke_ || !spectral_ || width <= 0.0 || height <= 0.0) return;
        spectral::Stroke &stroke = *spectralStroke_;
        const spectral::Geometry &g = spectral_->geometry;
        spectralBrushPoint = std::make_pair(px, py);
        const double radius = (double)spectralBrushSize() / 2.0;
        const double bandsPerPoint = (double)(spectral::kBands - 1) / height;
        const double columnsPerPoint = viewport().length / width / (double)g.columnFrames;
        const double rc = std::max(radius * columnsPerPoint, 0.75), rb = std::max(radius * bandsPerPoint, 0.75);
        const std::pair<double, double> from = stroke.lastPoint.value_or(std::make_pair(px, py));
        const int steps = std::max((int)std::ceil(std::hypot(px - from.first, py - from.second) / std::max(radius / 4.0, 1.0)), 1);
        for (int i = 1; i <= steps; ++i) {
            const double t = (double)i / steps;
            const double x = from.first + (px - from.first) * t, y = from.second + (py - from.second) * t;
            stroke.dab(g.column(frame(x, width)), (1.0 - y / height) * (double)(spectral::kBands - 1), rc, rb);
        }
        stroke.lastPoint = std::make_pair(px, py);
        ++spectralRevision_;
        updateSpectralPreview();
    }
    static double NowSeconds() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    struct Pointer {
        enum class Mode { kNone, kCursor, kEdge };
        Mode mode = Mode::kNone;
        int anchor = 0; // cursor: the press frame; edge: the FIXED edge
    };
    // Cursor / selection as they were before the current wave press.
    struct Press {
        bool active = false;
        int cursor = 0;
        std::optional<FrameRange> selection;
    };
    struct RulerDrag {
        bool active = false;
        double anchorFrame = 0.0;
        double startZoom = 1.0;
        double startX = 0.0, startY = 0.0;
        bool moved = false;
    };

    // `nextSpectral`: the session state `next` was rendered from (a spectral
    // edit); else a session in progress restarts from `next`.
    void commit(AudioEditorBuffer next, int cursor, std::optional<FrameRange> selection,
                AudioEditorLengthChange change = AudioEditorLengthChange::None(),
                std::optional<spectral::State> nextSpectral = std::nullopt) {
        push(Snapshot{buffer_, cursorFrame_, selection_, inStepSpectral()});
        apply(std::move(next), cursor, selection, change);
        if (nextSpectral) {
            nextSpectral->generation = generation_;
            spectral_ = std::move(nextSpectral);
            ++spectralRevision_;
        }
        syncSpectral();
    }
    std::optional<spectral::State> inStepSpectral() const {
        if (spectral_ && spectral_->generation == generation_) return spectral_;
        return std::nullopt;
    }
    // A selection change made by hand (click, drag, double-click) is an undo
    // step of its own, so a misclick that drops a fine-tuned selection is one
    // Undo away. Cursor-only moves are not recorded.
    void recordSelectionStep(int fromCursor, std::optional<FrameRange> fromSelection, std::optional<FrameRange> toSelection) {
        if (fromSelection == toSelection) return;
        push(Snapshot{std::nullopt, fromCursor, fromSelection, std::nullopt});
    }
    void push(Snapshot snapshot) {
        undoStack_.push_back(std::move(snapshot));
        redoStack_.clear();
        while (undoStack_.size() > kUndoDepthLimit || (undoStack_.size() > 1 && undoBytes() > kUndoByteLimit)) {
            undoStack_.erase(undoStack_.begin());
        }
    }
    std::size_t undoBytes() const {
        std::size_t total = 0;
        for (const Snapshot &s : undoStack_) {
            if (s.buffer) total += s.buffer->byteCount() + (s.spectral ? s.spectral->mask->byteCount() : 0);
        }
        return total;
    }
    // The step that undoes `snapshot` from the current state: same kind
    // (selection-only stays selection-only, so no buffer copy).
    Snapshot inverse(const Snapshot &snapshot) const {
        if (!snapshot.buffer) return Snapshot{std::nullopt, cursorFrame_, selection_, std::nullopt};
        return Snapshot{buffer_, cursorFrame_, selection_, inStepSpectral()};
    }
    void restore(Snapshot snapshot) {
        if (!snapshot.buffer) {
            cursorFrame_ = buffer_.clampedFrame(snapshot.cursor);
            selection_ = snapshot.selection ? buffer_.clampedRange(*snapshot.selection) : std::nullopt;
            return;
        }
        spectralStroke_.reset();
        spectralPreview_.reset();
        apply(std::move(*snapshot.buffer), snapshot.cursor, snapshot.selection, AudioEditorLengthChange::None());
        // The spectral session that audio came from (its mask), in step again.
        spectral_ = std::move(snapshot.spectral);
        if (spectral_) spectral_->generation = generation_;
        ++spectralRevision_;
        syncSpectral();
    }
    void apply(AudioEditorBuffer next, int cursor, std::optional<FrameRange> selection, const AudioEditorLengthChange &change) {
        setBuffer(std::move(next));
        cursorFrame_ = buffer_.clampedFrame(cursor);
        selection_ = selection ? buffer_.clampedRange(*selection) : std::nullopt;
        if (onAudioChanged) onAudioChanged(buffer_, change);
    }
    void setBuffer(AudioEditorBuffer next) {
        buffer_ = std::move(next);
        ++generation_;
        const int c = buffer_.channels;
        const int frames = buffer_.frameCount();
        lanes_.assign((std::size_t)c, std::vector<float>((std::size_t)frames));
        for (int ch = 0; ch < c; ++ch) {
            for (int f = 0; f < frames; ++f) lanes_[(std::size_t)ch][(std::size_t)f] = buffer_.samples[(std::size_t)(f * c + ch)];
        }
    }
    double maxZoom() const { return std::max(1.0, totalFrames() / kMinVisibleFrames); }
    int frameIndex(double px, double width) const {
        return buffer_.clampedFrame((int)std::lround(frame(px, width)));
    }
    void setZoom(double next, double keepFrame, double atX, double width) {
        zoom_ = std::clamp(next, 1.0, maxZoom());
        const double length = std::max(totalFrames() / zoom_, 1.0);
        centerFrame_ = keepFrame - atX / std::max(width, 1.0) * length + length / 2.0;
    }

    AudioEditorBuffer buffer_;
    std::vector<std::vector<float>> lanes_;
    int cursorFrame_ = 0;
    std::optional<FrameRange> selection_;
    double zoom_ = 1.0;
    double centerFrame_ = 0.0;
    Dialog dialog_ = Dialog::kNone;
    std::vector<Snapshot> undoStack_;
    std::vector<Snapshot> redoStack_;
    Pointer pointer_;
    Press press_;
    RulerDrag rulerDrag_;
    // Bumped on every buffer change (Spectral mode's sessions follow it).
    int generation_ = 0;
    bool spectralEnabled_ = false;
    std::optional<spectral::State> spectral_;
    spectral::AnalysisPtr spectralAnalysis_;
    std::optional<spectral::Stroke> spectralStroke_;
    // While a stroke paints: the audio through its mask so far (heard, not the
    // buffer), when it was last rendered, how long between two renders.
    std::optional<AudioEditorBuffer> spectralPreview_;
    double spectralPreviewTime_ = 0.0;
    double spectralPreviewInterval_ = 0.04;
    // Bumped on every mask change (the spectrogram's redraw key).
    int spectralRevision_ = 0;
    // One clipboard per process: copy in one instance, paste in another.
    inline static std::optional<AudioEditorBuffer> clipboard_;
};

// ---- View (mac AudioEditorView + AudioEditorHost) --------------------------------

// Design metrics the host passes so the editor's top bar matches its own.
struct AudioEditorLayout {
    double topBarHeight = 50.0;
    double buttonHeight = 28.0;
    // Spectral mode's bar, under the top bar.
    double spectralBarHeight = 40.0;
    // Cancel / OK in the dialogs share this width.
    double dialogButtonWidth = 72.0;
    double buttonGap = 7.0;
    // The top bar's own gap (crowded: tighter than the dialogs').
    double topBarGap = 5.0;
    double buttonFontSize = 11.0;
    double buttonPadding = 10.0;
    double sideMargin = 10.0;
    double timeRulerHeight = 20.0;
    double levelRulerWidth = 24.0;
};

class AudioEditorView : public VSTGUI::CView {
public:
    AudioEditorView(const VSTGUI::CRect &frameSize, AudioEditorModel *model, AudioEditorLayout layout)
        : VSTGUI::CView(frameSize), model_(model), layout_(layout) {
        setVisible(false);
        setMouseEnabled(false);
    }

    // Drag & drop target (mac `AudioEditorHost.dropZone`: everything under the
    // top bar): the host's own import; `acceptsDrop` gates the gesture.
    std::function<bool()> acceptsDrop;
    std::function<void(const std::string &path)> onDropFile;
    std::function<void()> onZoomCursor;
    // Optional async drag runner (used on Linux where VSTGUI's x11frame::doDrag is a stub).
    std::function<bool(VSTGUI::SharedPointer<VSTGUI::IDataPackage>, std::function<void()>)> onStartDrag;

    bool isOpen() const { return open_; }
    // The drag-out handle's drag is running (`doDrag` is modal): the editor's
    // drop target lets it land on another pad only.
    bool isDraggingOut() const { return draggingOut_; }
    void show() {
        open_ = true;
        setVisible(true);
        setMouseEnabled(true);
        invalid();
    }
    void hide() {
        if (!open_) return;
        open_ = false;
        press_ = Press{};
        SetCursor(VSTGUI::kCursorDefault);
        SetDragHandleHovered(false);
        setVisible(false);
        setMouseEnabled(false);
        invalid();
    }
    // Host-driven playheads (frames): a redraw only when they moved.
    void setPlayheads(std::vector<double> heads) {
        if (model_ == nullptr || heads == model_->playheads) return;
        model_->playheads = std::move(heads);
        invalid();
    }
    // Anything the host changed in the model (load, a toggle seeded back).
    void refresh() { invalid(); }

    // ---- Drawing
    void draw(VSTGUI::CDrawContext *context) override {
        if (!open_ || model_ == nullptr) return;
        BeginSmoothDraw(context);
        const VSTGUI::CRect r = getViewSize();
        hits_.clear();
        steppers_.clear();
        const auto &P = T;
        // Top bar + body backgrounds (both forced opaque: the editor covers the
        // whole plugin and nothing may show through).
        context->setFillColor(Opaque(P.ae(wintheme::AudioEditorColor::topbarBg)));
        context->drawRect(r, VSTGUI::kDrawFilled);
        DrawTopBar(context, VSTGUI::CRect(r.left, r.top, r.right, r.top + layout_.topBarHeight));
        const double barH = model_->spectralEnabled() ? layout_.spectralBarHeight : 0.0;
        if (barH > 0.0) {
            DrawSpectralBar(context, VSTGUI::CRect(r.left, r.top + layout_.topBarHeight, r.right, r.top + layout_.topBarHeight + barH));
        }
        DrawBody(context, VSTGUI::CRect(r.left, r.top + layout_.topBarHeight + barH, r.right, r.bottom));
        DrawDragHandleTip(context);
        if (model_->dialog() != AudioEditorModel::Dialog::kNone) DrawDialog(context, r);
        setDirty(false);
    }

    // ---- Mouse
    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where, const VSTGUI::CButtonState &buttons) override {
        if (!open_ || model_ == nullptr) return VSTGUI::kMouseEventNotHandled;
        const Hit *hit = HitAt(where);
        // Spectral mode: a right drag on the wave paints the OTHER brush (Alt:
        // ignored, like the left button's selection).
        if (!(buttons & VSTGUI::kLButton)) {
            if (!(buttons & VSTGUI::kRButton) || hit == nullptr || hit->kind != Hit::kWave || !model_->spectralEnabled()
                || (buttons & VSTGUI::kAlt)) {
                return VSTGUI::kMouseEventNotHandled;
            }
            press_ = Press{};
            press_.kind = Hit::kWave;
            press_.rect = hit->rect;
            press_.inside = true;
            press_.start = where;
            press_.spectral = true;
            model_->spectralPointerDown(where.x - hit->rect.left, where.y - hit->rect.top, hit->rect.getWidth(),
                                        hit->rect.getHeight(), true);
            StartSpectralTimer();
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        const bool dialogOpen = model_->dialog() != AudioEditorModel::Dialog::kNone;
        if (hit == nullptr) {
            // A click outside the dialog panel cancels it (the dim layer).
            if (dialogOpen) { model_->cancelDialog(); invalid(); }
            return VSTGUI::kMouseEventHandled;
        }
        if (!hit->enabled) return VSTGUI::kMouseEventHandled;
        press_ = Press{};
        press_.kind = hit->kind;
        press_.index = hit->index;
        press_.rect = hit->rect;
        press_.inside = true;
        press_.start = where;
        if (hit->kind == Hit::kDragHandle) SetDragHandleHovered(false);
        switch (hit->kind) {
            case Hit::kWave: {
                const double px = where.x - hit->rect.left;
                // Spectral mode: a press paints (Alt = the selection as usual).
                const bool paints = model_->spectralEnabled() && !(buttons & VSTGUI::kAlt);
                if (paints) {
                    press_.spectral = true;
                    model_->spectralPointerDown(px, where.y - hit->rect.top, hit->rect.getWidth(), hit->rect.getHeight(), false);
                    StartSpectralTimer();
                } else if (buttons.isDoubleClick()) {
                    press_ = Press{};
                    model_->selectAll();
                } else {
                    model_->wavePointerDown(px, hit->rect.getWidth());
                }
                break;
            }
            case Hit::kTimeRuler:
                model_->rulerPointerDown(where.x - hit->rect.left, where.y - hit->rect.top, hit->rect.getWidth());
                break;
            case Hit::kStepper: {
                Stepper &s = steppers_[(std::size_t)hit->index];
                if (buttons.isDoubleClick()) {
                    press_ = Press{};
                    if (SetStepperValue(s, s.reset)) model_->notifySpectralSettings();
                } else {
                    press_.stepperStart = *s.value;
                }
                break;
            }
            default:
                break;
        }
        invalid();
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where, const VSTGUI::CButtonState &buttons) override {
        if (!open_ || model_ == nullptr) return VSTGUI::kMouseEventNotHandled;
        if (!(buttons & (VSTGUI::kLButton | VSTGUI::kRButton)) || press_.kind == Hit::kNone) {
            UpdateCursor(where);
            UpdateDragHandleHover(where);
            UpdateBrushPoint(where);
            return VSTGUI::kMouseEventHandled;
        }
        switch (press_.kind) {
            case Hit::kWave:
                if (press_.spectral) {
                    model_->spectralPointerDragged(where.x - press_.rect.left, where.y - press_.rect.top, press_.rect.getWidth(),
                                                   press_.rect.getHeight());
                } else {
                    model_->wavePointerDragged(where.x - press_.rect.left, press_.rect.getWidth());
                }
                break;
            case Hit::kDragHandle:
                // A press that travels >= 3 pt becomes the OLE drag (blocking
                // until the drop); the press is over either way.
                if (std::hypot(where.x - press_.start.x, where.y - press_.start.y) >= 3.0) {
                    press_ = Press{};
                    StartDragOut();
                }
                break;
            case Hit::kTimeRuler:
                model_->rulerPointerDragged(where.x - press_.rect.left, where.y - press_.rect.top, press_.rect.getWidth());
                break;
            case Hit::kStepper: {
                Stepper &s = steppers_[(std::size_t)press_.index];
                const int next = press_.stepperStart + (int)std::lround(-(where.y - press_.start.y) / s.pointsPerStep) * s.step;
                if (SetStepperValue(s, next)) press_.moved = true;
                break;
            }
            default:
                press_.inside = press_.rect.pointInside(where);
                break;
        }
        invalid();
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where, const VSTGUI::CButtonState &) override {
        if (!open_ || model_ == nullptr || press_.kind == Hit::kNone) return VSTGUI::kMouseEventHandled;
        const Press press = press_;
        press_ = Press{};
        switch (press.kind) {
            case Hit::kWave:
                if (press.spectral) {
                    spectralTimer_ = nullptr;
                    model_->spectralPointerUp();
                } else {
                    model_->wavePointerUp();
                }
                break;
            case Hit::kTimeRuler: model_->rulerPointerUp(); break;
            case Hit::kStepper:
                if (press.moved) model_->notifySpectralSettings();
                break;
            default:
                // A CLICK is down AND up in the same zone.
                if (press.rect.pointInside(where)) Fire(press.kind, press.index);
                break;
        }
        invalid();
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseCancel() override {
        if (model_ != nullptr) {
            if (press_.kind == Hit::kWave) {
                spectralTimer_ = nullptr;
                if (press_.spectral) model_->spectralPointerCancelled();
                else model_->wavePointerUp();
            }
            if (press_.kind == Hit::kTimeRuler) model_->rulerPointerUp();
        }
        press_ = Press{};
        invalid();
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseExited(VSTGUI::CPoint &, const VSTGUI::CButtonState &) override {
        SetCursor(VSTGUI::kCursorDefault);
        SetDragHandleHovered(false);
        if (model_ != nullptr && model_->spectralBrushPoint && !model_->spectralStroking()) {
            model_->spectralBrushPoint.reset();
            invalid();
        }
        return VSTGUI::kMouseEventHandled;
    }

    // Spectral mode: the brush outline follows the pointer over the wave.
    void UpdateBrushPoint(const VSTGUI::CPoint &where) {
        if (model_ == nullptr || !model_->spectralEnabled() || model_->spectralStroking()) return;
        const bool over = waveRect_.pointInside(where) && model_->dialog() == AudioEditorModel::Dialog::kNone;
        if (!over && !model_->spectralBrushPoint) return;
        if (over) model_->spectralBrushPoint = std::make_pair(where.x - waveRect_.left, where.y - waveRect_.top);
        else model_->spectralBrushPoint.reset();
        invalid();
    }
    // While a stroke paints: the model's trailing preview render after a
    // pause, every 30 ms.
    void StartSpectralTimer() {
        spectralTimer_ = VSTGUI::makeOwned<VSTGUI::CVSTGUITimer>(
            [this](VSTGUI::CVSTGUITimer *) {
                if (model_ != nullptr) model_->spectralTick();
            },
            30, true);
    }

    // ---- Drag-out (mac `AudioEditorDragSource` / `AudioEditorDragSession`)
    //
    // A REAL file: hosts want CF_HDROP (Live / Cubase / Logic on the mac all
    // refused promises or mishandled them), and VSTGUI's data package is built
    // up front, so the WAV is written when the drag STARTS into the persistent
    // `Dragged Samples` folder — hosts reference the dropped file IN PLACE
    // (Live until "Collect All and Save"), so it is NEVER swept by us.
    // Identical bytes reuse the existing file, else "name 2.wav"...: a
    // cancelled drag costs nothing the next one does not reuse.
    void StartDragOut() {
        if (model_ == nullptr || getFrame() == nullptr) return;
        const std::optional<AudioEditorDragExport> exported = model_->dragExport();
        if (!exported || exported->data.empty() || exported->folder.empty()) return;
        std::error_code ec;
        std::filesystem::create_directories(exported->folder, ec);
        const std::filesystem::path file = WriteDragFile(exported->data, exported->fileName, exported->folder);
        if (file.empty()) return;
        const std::u8string u8 = file.u8string();
        const std::string path(reinterpret_cast<const char *>(u8.data()), u8.size()); // VSTGUI wants UTF-8
        auto package = VSTGUI::CDropSource::create(path.c_str(), (std::uint32_t)path.size() + 1, VSTGUI::IDataPackage::kFilePath);
        SetDragHandleHovered(false);
        draggingOut_ = true;
        invalid();
        if (onStartDrag && onStartDrag(package, [this]() {
                draggingOut_ = false;
                invalid();
            })) {
            return;
        }
        doDrag(VSTGUI::DragDescription(package));
        draggingOut_ = false;
        invalid();
    }
    static std::filesystem::path WriteDragFile(const std::vector<std::uint8_t> &data, const std::string &name,
                                               const std::filesystem::path &folder) {
        // The name is UTF-8 (the slot's display name): keep it so on the way
        // into the path (a plain std::string would be read as ANSI on Windows).
        const auto u8path = [](const std::string &text) { return std::filesystem::path(std::u8string(text.begin(), text.end())); };
        const std::filesystem::path base = u8path(name);
        const std::u8string stem8 = base.stem().u8string(), ext8 = base.extension().u8string();
        const std::string stem(stem8.begin(), stem8.end()), ext(ext8.begin(), ext8.end());
        for (int n = 1; n <= 999; ++n) {
            const std::filesystem::path path = folder / u8path(n == 1 ? name : stem + " " + std::to_string(n) + ext);
            std::error_code ec;
            if (!std::filesystem::exists(path, ec)) {
                std::ofstream out(path, std::ios::binary | std::ios::trunc);
                if (!out) return {};
                out.write(reinterpret_cast<const char *>(data.data()), (std::streamsize)data.size());
                return out ? path : std::filesystem::path{};
            }
            if (std::filesystem::file_size(path, ec) != data.size()) continue;
            std::ifstream in(path, std::ios::binary);
            std::vector<std::uint8_t> existing((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (existing == data) return path;
        }
        return {};
    }

    // Tooltip dwell: a hover over the handle arms a 600 ms one-shot; leaving
    // (or pressing) drops both the timer and the bubble.
    void UpdateDragHandleHover(const VSTGUI::CPoint &where) {
        SetDragHandleHovered(open_ && model_ != nullptr && model_->dialog() == AudioEditorModel::Dialog::kNone
                             && dragHandleRect_.pointInside(where));
    }
    void SetDragHandleHovered(bool hovered) {
        if (hovered == dragHandleHovered_) return;
        dragHandleHovered_ = hovered;
        dragTipTimer_ = nullptr;
        if (hovered) {
            dragTipTimer_ = VSTGUI::makeOwned<VSTGUI::CVSTGUITimer>(
                [this](VSTGUI::CVSTGUITimer *timer) {
                    timer->stop();
                    if (!dragHandleHovered_ || dragTipShown_) return;
                    dragTipShown_ = true;
                    invalid();
                },
                600, true);
        } else if (dragTipShown_) {
            dragTipShown_ = false;
            invalid();
        }
    }
    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (!open_ || model_ == nullptr) return;
        if (model_->dialog() != AudioEditorModel::Dialog::kNone) { event.consumed = true; return; }
        const Hit *hit = HitAt(event.mousePosition);
        if (hit == nullptr || (hit->kind != Hit::kWave && hit->kind != Hit::kTimeRuler)) return;
        // A detent is 1.0 (~ the mac's 40pt of trackpad travel); horizontal
        // detents scroll.
        const bool precise = (event.flags & VSTGUI::MouseWheelEvent::PreciseDeltas) != 0;
        double dx = (precise ? event.deltaX / 3.0 : event.deltaX) * 40.0;
        double dy = (precise ? event.deltaY / 3.0 : event.deltaY) * 40.0;
        if (precise) {
            const auto now = std::chrono::steady_clock::now();
            if (now - lastPreciseScroll_ > kScrollGestureGap) scrollGateX_ = scrollGateY_ = ScrollGate{};
            lastPreciseScroll_ = now;
            dx = scrollGateX_.pass(dx);
            dy = scrollGateY_.pass(dy);
        }
        event.consumed = true;
        if (dx == 0.0 && dy == 0.0) return;
        model_->wheel(dx, dy, event.mousePosition.x - hit->rect.left, hit->rect.getWidth());
        invalid();
    }

    // Drop target: the same file import as the wave block's; the wash shows
    // over the body while a drag hovers.
    VSTGUI::SharedPointer<VSTGUI::IDropTarget> getDropTarget() override {
        struct Target : public VSTGUI::IDropTarget, public VSTGUI::NonAtomicReferenceCounted {
            explicit Target(AudioEditorView *owner) : owner_(owner) {}
            static std::string FirstFilePath(VSTGUI::IDataPackage *drag) {
                if (drag == nullptr) return {};
                for (std::uint32_t i = 0; i < drag->getCount(); ++i) {
                    if (drag->getDataType(i) != VSTGUI::IDataPackage::kFilePath) continue;
                    const void *buffer = nullptr;
                    VSTGUI::IDataPackage::Type type;
                    const std::uint32_t size = drag->getData(i, buffer, type);
                    if (buffer == nullptr || size == 0) continue;
                    return std::string(static_cast<const char *>(buffer), size);
                }
                return {};
            }
            bool Accepts(const VSTGUI::DragEventData &data) const {
                // Our own drag-out passing over its own window is not a drop.
                if (!owner_->open_ || owner_->draggingOut_) return false;
                if (owner_->acceptsDrop && !owner_->acceptsDrop()) return false;
                if (data.pos.y < owner_->getViewSize().top + owner_->layout_.topBarHeight) return false;
                return !FirstFilePath(data.drag).empty();
            }
            VSTGUI::DragOperation onDragEnter(VSTGUI::DragEventData data) override {
                const bool accepts = Accepts(data);
                owner_->setDropTargeted(accepts);
                return accepts ? VSTGUI::DragOperation::Copy : VSTGUI::DragOperation::None;
            }
            VSTGUI::DragOperation onDragMove(VSTGUI::DragEventData data) override {
                const bool accepts = Accepts(data);
                owner_->setDropTargeted(accepts);
                return accepts ? VSTGUI::DragOperation::Copy : VSTGUI::DragOperation::None;
            }
            void onDragLeave(VSTGUI::DragEventData) override { owner_->setDropTargeted(false); }
            bool onDrop(VSTGUI::DragEventData data) override {
                owner_->setDropTargeted(false);
                if (!Accepts(data)) return false;
                if (owner_->onDropFile) owner_->onDropFile(FirstFilePath(data.drag));
                return true;
            }
            AudioEditorView *owner_;
        };
        return VSTGUI::makeOwned<Target>(this);
    }
    void setDropTargeted(bool targeted) {
        if (dropTargeted_ == targeted) return;
        dropTargeted_ = targeted;
        invalid();
    }

    CLASS_METHODS(AudioEditorView, VSTGUI::CView)

private:
    // Every clickable zone the last draw laid out, top-most LAST.
    struct Hit {
        enum Kind {
            kNone,
            kPlay, kMidiCapture, kLoop,
            kCut, kCopy, kPaste, kMono, kTrim, kGain, kNormalize, kReverse, kFadeIn, kFadeOut, kStretch, kSpectral,
            kDragHandle, kUndo, kRedo, kClose,
            kBrushAttenuate, kBrushAccentuate, kSpectralClear, kSpectralReset,
            kTimeRuler, kWave,
            kDialogPanel, kStepper, kRadioClean, kRadioS950, kRadioMono, kAutoCycle, kDialogCancel, kDialogOk
        };
        Kind kind = kNone;
        VSTGUI::CRect rect;
        bool enabled = true;
        int index = -1; // stepper index; kRadioMono: the MonoSource
    };
    struct Press {
        Hit::Kind kind = Hit::kNone;
        int index = -1;
        VSTGUI::CRect rect;
        bool inside = false;
        bool moved = false;
        VSTGUI::CPoint start;
        int stepperStart = 0;
        // A wave press that paints (Spectral mode).
        bool spectral = false;
    };
    // A dialog value field: drag up / down `step` per `pointsPerStep`, double
    // click = reset. `value` points into the model.
    struct Stepper {
        int *value = nullptr;
        int min = 0, max = 0, reset = 0, step = 1;
        double pointsPerStep = 10.0;
        enum class Format { kDb, kPercent, kSemitones, kCents, kPlain, kPoints } format = Format::kPlain;
    };

    static constexpr double kLevelLineDbs[2] = {-3.0, -6.0};
    static constexpr int kVerticalGridDivisions = 16;

    const Hit *HitAt(const VSTGUI::CPoint &where) const {
        // Topmost first: the dialog's zones are appended last. While a dialog
        // is open only ITS zones count (the panel itself swallows the click).
        const bool dialogOpen = model_->dialog() != AudioEditorModel::Dialog::kNone;
        for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
            const bool dialogZone = it->kind >= Hit::kDialogPanel;
            if (dialogOpen != dialogZone) continue;
            if (it->rect.pointInside(where)) return &*it;
        }
        return nullptr;
    }
    bool PressedButton(Hit::Kind kind, int index = -1) const {
        return press_.kind == kind && press_.index == index && press_.inside;
    }
    void SetCursor(VSTGUI::CCursorType cursor) {
        if (cursor_ == cursor && !zoomCursorActive_) return;
        zoomCursorActive_ = false;
        cursor_ = cursor;
        if (getFrame() != nullptr) getFrame()->setCursor(cursor);
    }
    // Mouse cursor of the area under the pointer: I-beam over the wave, the
    // resize arrows near a selection edge, the magnifying glass over the time
    // ruler (drag = zoom).
    void UpdateCursor(const VSTGUI::CPoint &where) {
        const Hit *hit = HitAt(where);
        if (hit == nullptr) { SetCursor(VSTGUI::kCursorDefault); return; }
        switch (hit->kind) {
            case Hit::kWave:
                if (model_->spectralEnabled()) { SetCursor(VSTGUI::kCursorCrosshair); break; }
                SetCursor(model_->isNearSelectionEdge(where.x - hit->rect.left, hit->rect.getWidth()) ? VSTGUI::kCursorHSize
                                                                                                        : VSTGUI::kCursorIBeam);
                break;
            case Hit::kTimeRuler:
                if (onZoomCursor) {
                    if (!zoomCursorActive_) {
                        zoomCursorActive_ = true;
                        onZoomCursor();
                    }
                } else {
                    SetCursor(VSTGUI::kCursorVSize);
                }
                break;
            case Hit::kStepper: SetCursor(VSTGUI::kCursorVSize); break;
            default: SetCursor(VSTGUI::kCursorDefault); break;
        }
    }
    bool SetStepperValue(Stepper &s, int next) {
        next = std::clamp(next, s.min, s.max);
        if (*s.value == next) return false;
        *s.value = next;
        invalid();
        return true;
    }
    void Fire(Hit::Kind kind, int index) {
        AudioEditorModel &m = *model_;
        switch (kind) {
            case Hit::kPlay: m.togglePreview(); break;
            case Hit::kMidiCapture: m.toggleMidiCapture(); break;
            case Hit::kLoop: m.toggleLoop(); break;
            case Hit::kCut: m.cut(); break;
            case Hit::kCopy: m.copy(); break;
            case Hit::kPaste: m.paste(); break;
            case Hit::kMono: m.openMonoDialog(); break;
            case Hit::kTrim: m.trim(); break;
            case Hit::kGain: m.openGainDialog(); break;
            case Hit::kNormalize: m.openNormalizeDialog(); break;
            case Hit::kFadeIn: m.fadeIn(); break;
            case Hit::kFadeOut: m.fadeOut(); break;
            case Hit::kStretch: m.openStretchDialog(); break;
            case Hit::kSpectral:
                m.toggleSpectral();
                m.spectralBrushPoint.reset();
                break;
            case Hit::kBrushAttenuate: m.setSpectralBrush(spectral::Brush::kAttenuate); break;
            case Hit::kBrushAccentuate: m.setSpectralBrush(spectral::Brush::kAccentuate); break;
            case Hit::kSpectralClear: m.clearSpectrum(); break;
            case Hit::kSpectralReset: m.resetSpectrum(); break;
            case Hit::kReverse: m.reverse(); break;
            case Hit::kUndo: m.undo(); break;
            case Hit::kRedo: m.redo(); break;
            case Hit::kClose: m.close(); break;
            case Hit::kRadioClean: m.stretchMode = AudioEditorModel::StretchMode::kClean; break;
            case Hit::kRadioS950: m.stretchMode = AudioEditorModel::StretchMode::kS950; break;
            case Hit::kRadioMono: m.monoSource = (aeops::MonoSource)index; break;
            case Hit::kAutoCycle: m.autoStretchCycle(); break;
            case Hit::kDialogCancel: m.cancelDialog(); break;
            case Hit::kDialogOk: m.confirmDialog(); break;
            default: break;
        }
    }

    // ---- Chrome helpers
    VSTGUI::SharedPointer<VSTGUI::CFontDesc> ButtonFont() const { return SystemSemibold(layout_.buttonFontSize); }
    double TextWidth(VSTGUI::CDrawContext *context, const std::string &text, VSTGUI::SharedPointer<VSTGUI::CFontDesc> font) const {
        context->setFont(font);
        return context->getStringWidth(text.c_str());
    }
    // A button's colours: `topbar_button_*` (mode toggles, undo / redo /
    // Close, dialog Cancel / OK), `topbar_action_*` (the actions, dialog
    // steppers, Auto) or the ACCENT pair (`accent_bg` / `accent_fg`) — a mode
    // that is ON, a selected radio, or any button while held down (mac
    // `AudioEditorButton`: `active || isPressed`).
    struct GeneralChrome {
        VSTGUI::CColor bg, text, border;
    };
    GeneralChrome General() const {
        const auto &P = T;
        return {P.ae(wintheme::AudioEditorColor::topbarButtonBg), P.ae(wintheme::AudioEditorColor::topbarButtonText),
                P.ae(wintheme::AudioEditorColor::topbarButtonBorder)};
    }
    GeneralChrome Action() const {
        const auto &P = T;
        return {P.ae(wintheme::AudioEditorColor::topbarActionBg), P.ae(wintheme::AudioEditorColor::topbarActionText),
                P.ae(wintheme::AudioEditorColor::topbarActionBorder)};
    }
    GeneralChrome Accent() const {
        const auto &P = T;
        const VSTGUI::CColor bg = P.ae(wintheme::AudioEditorColor::accentBg);
        return {bg, P.ae(wintheme::AudioEditorColor::accentFg), bg};
    }
    // One button: fill + 1pt inside border, dimmed to 0.35 when disabled.
    // `lit` (active or held down) swaps the chrome for the accent pair.
    // Returns the colour the label must use.
    VSTGUI::CColor DrawButtonChrome(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, GeneralChrome chrome,
                                    bool enabled, bool lit) const {
        if (lit) chrome = Accent();
        VSTGUI::CColor bg = chrome.bg, border = chrome.border;
        if (!enabled) { bg = Fade(bg, 0.35); border = Fade(border, 0.35); }
        FillRound(context, rect, T.topbarButtonRadius, bg);
        if (border.alpha > 0) StrokeRound(context, rect, T.topbarButtonRadius, border, 1.0);
        return enabled ? chrome.text : Fade(chrome.text, 0.35);
    }
    void DrawTextButton(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, const std::string &label,
                        const GeneralChrome &chrome, bool enabled, Hit::Kind kind, int index = -1, bool active = false) {
        const VSTGUI::CColor text = DrawButtonChrome(context, rect, chrome, enabled, active || PressedButton(kind, index));
        DrawChipText(context, label, rect, ButtonFont(), text);
        hits_.push_back(Hit{kind, rect, enabled, index});
    }

    // ---- Top bar
    void DrawTopBar(VSTGUI::CDrawContext *context, const VSTGUI::CRect &bar) {
        const double h = layout_.buttonHeight;
        const double y = bar.top + std::round((bar.getHeight() - h) / 2.0);
        const double gap = layout_.topBarGap;
        const double pad = layout_.buttonPadding;
        const auto font = ButtonFont();
        AudioEditorModel &m = *model_;
        double x = bar.left + layout_.sideMargin;
        const bool hasActive = m.activeRange().has_value();

        // Play + play modes (Loop + MIDI capture), set apart from the actions;
        // ON (Play: while it plays) = the accent pair.
        {
            const VSTGUI::CRect rect(x, y, x + 9.0 + pad * 2.0, y + h);
            const VSTGUI::CColor text = DrawButtonChrome(context, rect, General(), hasActive,
                                                         m.previewPlaying || PressedButton(Hit::kPlay));
            DrawPlayIcon(context, VSTGUI::CRect(rect.left + pad, rect.top + (h - 10.0) / 2.0, rect.left + pad + 9.0, rect.top + (h + 10.0) / 2.0),
                         text);
            hits_.push_back(Hit{Hit::kPlay, rect, hasActive});
            x = rect.right + gap;
        }
        {
            const VSTGUI::CRect rect(x, y, x + 14.0 + pad * 2.0, y + h);
            const VSTGUI::CColor text = DrawButtonChrome(context, rect, General(), true,
                                                         m.loopEnabled || PressedButton(Hit::kLoop));
            DrawLoopIcon(context, VSTGUI::CPoint(rect.left + pad, rect.top + std::round((h - 11.0) / 2.0)), text);
            hits_.push_back(Hit{Hit::kLoop, rect, true});
            x = rect.right + gap;
        }
        {
            const VSTGUI::CRect rect(x, y, x + 13.0 + pad * 2.0, y + h);
            const VSTGUI::CColor text = DrawButtonChrome(context, rect, General(), true,
                                                         m.midiCaptureEnabled || PressedButton(Hit::kMidiCapture));
            DrawKeyboardIcon(context, VSTGUI::CPoint(rect.left + pad, rect.top + std::round((h - 11.0) / 2.0)), text);
            hits_.push_back(Hit{Hit::kMidiCapture, rect, true});
            x = rect.right + gap + gap * 1.5;
        }
        // Cut / Copy / Paste: a glyph instead of a word, the bar is crowded
        // (mac SF Symbols scissors / doc.on.doc / doc.on.clipboard).
        {
            struct IconSpec {
                bool enabled;
                Hit::Kind kind;
                void (*draw)(VSTGUI::CDrawContext *, const VSTGUI::CRect &, const VSTGUI::CColor &, const VSTGUI::CColor &bg);
            };
            const IconSpec icons[] = {
                {m.canCut(), Hit::kCut, &DrawScissorsIcon},
                {m.hasSelection(), Hit::kCopy, &DrawCopyIcon},
                {m.canPaste() && !m.buffer().empty(), Hit::kPaste, &DrawPasteIcon},
            };
            for (const IconSpec &ic : icons) {
                const VSTGUI::CRect rect(x, y, x + 12.0 + pad * 2.0, y + h);
                const bool lit = PressedButton(ic.kind);
                const VSTGUI::CColor text = DrawButtonChrome(context, rect, Action(), ic.enabled, lit);
                ic.draw(context, VSTGUI::CRect(rect.left + pad, rect.top + (h - 11.0) / 2.0, rect.left + pad + 12.0, rect.top + (h + 11.0) / 2.0),
                        text, (lit ? Accent() : Action()).bg);
                hits_.push_back(Hit{ic.kind, rect, ic.enabled});
                x = rect.right + gap;
            }
        }
        struct ActionSpec {
            const char *label;
            bool enabled;
            Hit::Kind kind;
        };
        const ActionSpec actions[] = {
            {"Mono", m.isStereo(), Hit::kMono},
            {"Trim", m.hasSelection(), Hit::kTrim},
            {"Gain", hasActive, Hit::kGain},
            {"Norm.", hasActive, Hit::kNormalize},
            {"Rev.", hasActive, Hit::kReverse},
            {"F. in", m.hasSelection(), Hit::kFadeIn},
            {"F. out", m.hasSelection(), Hit::kFadeOut},
            {"P/T", hasActive, Hit::kStretch},
            {"Spectral", !m.buffer().empty(), Hit::kSpectral},
        };
        for (const ActionSpec &a : actions) {
            const double w = std::ceil(TextWidth(context, a.label, font)) + pad * 2.0;
            const VSTGUI::CRect rect(x, y, x + w, y + h);
            DrawTextButton(context, rect, a.label, Action(), a.enabled, a.kind, -1,
                           a.kind == Hit::kSpectral && m.spectralEnabled());
            x = rect.right + gap;
        }
        const double actionsRight = x - gap;

        // Right side: undo, redo, Close (mac `general`).
        double right = bar.right - layout_.sideMargin;
        {
            const std::string label = "Close";
            const double w = 8.0 + 5.0 + std::ceil(TextWidth(context, label, font)) + pad * 2.0;
            const VSTGUI::CRect rect(right - w, y, right, y + h);
            const VSTGUI::CColor text = DrawButtonChrome(context, rect, General(), true, PressedButton(Hit::kClose));
            DrawCloseGlyph(context, VSTGUI::CRect(rect.left + pad, rect.top + (h - 8.0) / 2.0, rect.left + pad + 8.0, rect.top + (h + 8.0) / 2.0), text);
            DrawChipText(context, label, VSTGUI::CRect(rect.left + pad + 13.0, rect.top, rect.right - pad, rect.bottom), font, text);
            hits_.push_back(Hit{Hit::kClose, rect, true});
            right = rect.left - gap;
        }
        for (int i = 1; i >= 0; --i) {
            const bool back = i == 0;
            const bool enabled = back ? m.canUndo() : m.canRedo();
            const VSTGUI::CRect rect(right - (12.0 + pad * 2.0), y, right, y + h);
            const VSTGUI::CColor text = DrawButtonChrome(context, rect, General(), enabled, PressedButton(back ? Hit::kUndo : Hit::kRedo));
            const VSTGUI::CRect box(rect.left + pad, rect.top + (h - 11.0) / 2.0, rect.left + pad + 12.0, rect.top + (h + 11.0) / 2.0);
            DrawUturnArrow(context, box, back, text, 1.6);
            hits_.push_back(Hit{back ? Hit::kUndo : Hit::kRedo, rect, enabled});
            right = rect.left - gap;
        }

        // Drag-out handle (mac `dragHandle`): a FULL CIRCLE in the general
        // chrome, centred in the gap between the actions and undo, so it reads
        // as a category of its own. Dimmed with an empty buffer. Not a click:
        // a press that moves >= 3 pt starts an OLE file drag (`StartDragOut`).
        {
            const double cx = std::round((actionsRight + right + gap) / 2.0);
            const VSTGUI::CRect rect(cx - h / 2.0, y, cx + h / 2.0, y + h);
            const GeneralChrome chrome = PressedButton(Hit::kDragHandle) ? Accent() : General();
            VSTGUI::CColor bg = chrome.bg, border = chrome.border, text = chrome.text;
            if (!hasActive) { bg = Fade(bg, 0.35); border = Fade(border, 0.35); text = Fade(text, 0.35); }
            context->setFillColor(bg);
            context->drawEllipse(rect, VSTGUI::kDrawFilled);
            if (border.alpha > 0) {
                VSTGUI::CRect inner = rect;
                inner.inset(0.5, 0.5);
                context->setFrameColor(border);
                context->setLineWidth(1.0);
                context->drawEllipse(inner, VSTGUI::kDrawStroked);
            }
            DrawDragOutIcon(context, VSTGUI::CPoint(cx, rect.getCenter().y), text, bg);
            hits_.push_back(Hit{Hit::kDragHandle, rect, hasActive});
            dragHandleRect_ = rect;
        }
    }

    // Drag-out glyph (mac `AudioEditorDragIcon`): an outlined page with a
    // folded corner and a filled pointer arrow over its lower right, the arrow
    // knocking the page's outline out where they overlap (drawn on top with a
    // halo in the button's background). Design box 14 x 15 at 85 %, centred
    // on `center` (the mac's recentring offsets baked in).
    static void DrawDragOutIcon(VSTGUI::CDrawContext *context, const VSTGUI::CPoint &center, const VSTGUI::CColor &color,
                                const VSTGUI::CColor &knockout) {
        const double s = 0.85;
        // The glyph's ink spans x 0.9..12.4 / y 0.9..15.6 in its design box:
        // map that box's centre onto `center`.
        const double ox = center.x - 6.65 * s, oy = center.y - 8.25 * s;
        const auto P = [&](double x, double y) { return VSTGUI::CPoint(ox + x * s, oy + y * s); };
        auto page = VSTGUI::owned(context->createGraphicsPath());
        auto pointer = VSTGUI::owned(context->createGraphicsPath());
        if (page == nullptr || pointer == nullptr) return;
        page->beginSubpath(P(1.5, 1.5)); page->addLine(P(7.5, 1.5)); page->addLine(P(11.0, 5.0));
        page->addLine(P(11.0, 12.5)); page->addLine(P(1.5, 12.5)); page->closeSubpath();
        page->beginSubpath(P(7.5, 1.5)); page->addLine(P(7.5, 5.0)); page->addLine(P(11.0, 5.0));
        pointer->beginSubpath(P(5.5, 5.5)); pointer->addLine(P(5.5, 14.0)); pointer->addLine(P(7.6, 12.1));
        pointer->addLine(P(9.1, 15.0)); pointer->addLine(P(10.6, 14.3)); pointer->addLine(P(9.1, 11.5));
        pointer->addLine(P(11.8, 11.3)); pointer->closeSubpath();
        context->setLineStyle(VSTGUI::CLineStyle(VSTGUI::CLineStyle::kLineCapButt, VSTGUI::CLineStyle::kLineJoinMiter));
        context->setFrameColor(color);
        context->setLineWidth(1.2 * s);
        context->drawGraphicsPath(page, VSTGUI::CDrawContext::kPathStroked);
        context->setFrameColor(Opaque(knockout));
        context->setLineWidth(2.0 * s);
        context->drawGraphicsPath(pointer, VSTGUI::CDrawContext::kPathStroked);
        context->setFillColor(color);
        context->drawGraphicsPath(pointer, VSTGUI::CDrawContext::kPathFilled);
        context->setLineStyle(VSTGUI::kLineSolid);
    }

    // Tooltip under the handle after a 600 ms dwell (mac: white on black,
    // no arrow). Drawn last so it hangs over the ruler.
    void DrawDragHandleTip(VSTGUI::CDrawContext *context) const {
        if (!dragTipShown_ || model_ == nullptr) return;
        const char *text = "Drag and drop this sample";
        const auto font = SystemSemibold(10.0);
        context->setFont(font);
        const double tw = std::ceil(context->getStringWidth(text));
        const double w = tw + 14.0, h = 18.0;
        const double x = std::round(dragHandleRect_.getCenter().x - w / 2.0);
        const double y = dragHandleRect_.bottom + 6.0;
        const VSTGUI::CRect bubble(x, y, x + w, y + h);
        FillRound(context, bubble, 3.0, VSTGUI::kBlackCColor);
        context->setFontColor(VSTGUI::kWhiteCColor);
        context->drawString(text, bubble, VSTGUI::kCenterText);
    }

    // Scissors (12x11): two blade lines crossing at 40% height, a ring at the
    // bottom of each handle.
    static void DrawScissorsIcon(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box, const VSTGUI::CColor &color, const VSTGUI::CColor &) {
        const double l = box.left, t = box.top, w = box.getWidth(), h = box.getHeight();
        context->setFrameColor(color);
        context->setLineWidth(1.3);
        context->setLineStyle(VSTGUI::kLineSolid);
        const double r = 2.2;
        const VSTGUI::CRect ringL(l + 0.5, t + h - 2.0 * r - 0.5, l + 0.5 + 2.0 * r, t + h - 0.5);
        const VSTGUI::CRect ringR(l + w - 0.5 - 2.0 * r, t + h - 2.0 * r - 0.5, l + w - 0.5, t + h - 0.5);
        context->drawEllipse(ringL, VSTGUI::kDrawStroked);
        context->drawEllipse(ringR, VSTGUI::kDrawStroked);
        // Blades: from each ring's top inner edge to the opposite top corner.
        context->drawLine(VSTGUI::CPoint(ringL.getCenter().x + r * 0.6, ringL.top), VSTGUI::CPoint(l + w - 1.0, t + 0.5));
        context->drawLine(VSTGUI::CPoint(ringR.getCenter().x - r * 0.6, ringR.top), VSTGUI::CPoint(l + 1.0, t + 0.5));
    }
    // Copy (12x11): two overlapping outlined pages, the front one lower-right.
    static void DrawCopyIcon(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box, const VSTGUI::CColor &color, const VSTGUI::CColor &) {
        const double l = box.left, t = box.top;
        context->setFrameColor(color);
        context->setLineWidth(1.0);
        context->setLineStyle(VSTGUI::kLineSolid);
        const double pw = 7.0, ph = 8.0;
        const VSTGUI::CRect back(l + 0.5, t + 0.5, l + 0.5 + pw, t + 0.5 + ph);
        const VSTGUI::CRect front(l + 4.5, t + 2.5, l + 4.5 + pw, t + 2.5 + ph);
        // Back page: only the part not hidden by the front one (L shape).
        auto path = VSTGUI::owned(context->createGraphicsPath());
        if (path == nullptr) return;
        path->beginSubpath(VSTGUI::CPoint(front.left, back.top));
        path->addLine(VSTGUI::CPoint(back.left, back.top));
        path->addLine(VSTGUI::CPoint(back.left, back.bottom));
        path->addLine(VSTGUI::CPoint(front.left, back.bottom));
        context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
        context->drawRect(front, VSTGUI::kDrawStroked);
    }
    // Paste (12x11): a filled clipboard with a clip tab, an outlined page
    // overlapping its lower-right (filled with the button's bg to cut the
    // board out behind it).
    static void DrawPasteIcon(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box, const VSTGUI::CColor &color, const VSTGUI::CColor &bg) {
        const double l = box.left, t = box.top;
        context->setFrameColor(color);
        context->setFillColor(color);
        context->setLineWidth(1.0);
        context->setLineStyle(VSTGUI::kLineSolid);
        const VSTGUI::CRect board(l + 0.5, t + 1.5, l + 7.5, t + 10.5);
        context->drawRect(board, VSTGUI::kDrawFilled);
        context->drawRect(VSTGUI::CRect(l + 2.5, t + 0.0, l + 5.5, t + 2.0), VSTGUI::kDrawFilled);
        const VSTGUI::CRect page(l + 5.5, t + 4.5, l + 11.5, t + 10.5);
        context->setFillColor(bg);
        context->drawRect(page, VSTGUI::kDrawFilledAndStroked);
    }
    // Mono keyboard glyph for the MIDI capture toggle: 3 outlined white keys +
    // 2 filled black keys, square corners (13x11, 1pt strokes, separators at
    // x = 4 / 8).
    static void DrawKeyboardIcon(VSTGUI::CDrawContext *context, const VSTGUI::CPoint &origin, const VSTGUI::CColor &color) {
        const double w = 13.0, h = 11.0, line = 1.0, blackW = 2.0, blackH = 6.0;
        const VSTGUI::CRect box(origin.x, origin.y, origin.x + w, origin.y + h);
        context->setFrameColor(color);
        context->setLineWidth(line);
        VSTGUI::CRect inner = box;
        inner.inset(line / 2.0, line / 2.0);
        context->drawRect(inner, VSTGUI::kDrawStroked);
        context->setFillColor(color);
        for (double x : {4.0, 8.0}) {
            context->drawRect(VSTGUI::CRect(origin.x + x, origin.y + line, origin.x + x + line, origin.y + h - line), VSTGUI::kDrawFilled);
            const double bx = origin.x + x - (blackW - line) / 2.0;
            context->drawRect(VSTGUI::CRect(bx, origin.y + line, bx + blackW, origin.y + line + blackH), VSTGUI::kDrawFilled);
        }
    }
    // Ableton's loop glyph (mac `AudioEditorLoopIcon`): a rounded rectangle
    // traced as one closed stroke, a filled arrowhead on its bottom edge
    // pointing left (14x11, the edge at y = 8 so the head hangs below it).
    // Corners = cubic quarter circles (kappa), no arc-angle conventions.
    static void DrawLoopIcon(VSTGUI::CDrawContext *context, const VSTGUI::CPoint &origin, const VSTGUI::CColor &color) {
        auto loop = VSTGUI::owned(context->createGraphicsPath());
        auto head = VSTGUI::owned(context->createGraphicsPath());
        if (loop == nullptr || head == nullptr) return;
        const auto P = [&](double x, double y) { return VSTGUI::CPoint(origin.x + x, origin.y + y); };
        const double l = 0.6, t = 0.6, r = 13.4, b = 8.0, rad = 2.5, k = rad * 0.4477;
        loop->beginSubpath(P(8.0, b));
        loop->addLine(P(r - rad, b));
        loop->addBezierCurve(P(r - k, b), P(r, b - k), P(r, b - rad));
        loop->addLine(P(r, t + rad));
        loop->addBezierCurve(P(r, t + k), P(r - k, t), P(r - rad, t));
        loop->addLine(P(l + rad, t));
        loop->addBezierCurve(P(l + k, t), P(l, t + k), P(l, t + rad));
        loop->addLine(P(l, b - rad));
        loop->addBezierCurve(P(l, b - k), P(l + k, b), P(l + rad, b));
        loop->addLine(P(5.0, b));
        head->beginSubpath(P(4.6, 8.0));
        head->addLine(P(8.6, 5.3));
        head->addLine(P(8.6, 10.7));
        head->closeSubpath();
        context->setLineStyle(VSTGUI::CLineStyle(VSTGUI::CLineStyle::kLineCapButt, VSTGUI::CLineStyle::kLineJoinRound));
        context->setFrameColor(color);
        context->setLineWidth(1.2);
        context->drawGraphicsPath(loop, VSTGUI::CDrawContext::kPathStroked);
        context->setLineStyle(VSTGUI::kLineSolid);
        context->setFillColor(color);
        context->drawGraphicsPath(head, VSTGUI::CDrawContext::kPathFilled);
    }
    // Play: a filled right-pointing triangle filling `box` (mac SF Symbol
    // play.fill).
    static void DrawPlayIcon(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box, const VSTGUI::CColor &color) {
        auto path = VSTGUI::owned(context->createGraphicsPath());
        if (path == nullptr) return;
        path->beginSubpath(VSTGUI::CPoint(box.left, box.top));
        path->addLine(VSTGUI::CPoint(box.right, box.getCenter().y));
        path->addLine(VSTGUI::CPoint(box.left, box.bottom));
        path->closeSubpath();
        context->setFillColor(color);
        context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathFilled);
    }
    static void DrawCloseGlyph(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box, const VSTGUI::CColor &color) {
        context->setFrameColor(color);
        context->setLineWidth(1.6);
        context->drawLine(VSTGUI::CPoint(box.left, box.top), VSTGUI::CPoint(box.right, box.bottom));
        context->drawLine(VSTGUI::CPoint(box.right, box.top), VSTGUI::CPoint(box.left, box.bottom));
    }

    // ---- Body: rulers + wave
    void DrawBody(VSTGUI::CDrawContext *context, const VSTGUI::CRect &body) {
        const auto &P = T;
        const double rulerW = layout_.levelRulerWidth;
        const double rulerH = layout_.timeRulerHeight;
        const VSTGUI::CRect timeRuler(body.left + rulerW, body.top, body.right, body.top + rulerH);
        const VSTGUI::CRect levelRuler(body.left, body.top + rulerH, body.left + rulerW, body.bottom);
        const VSTGUI::CRect wave(body.left + rulerW, body.top + rulerH, body.right, body.bottom);
        context->setFillColor(P.ae(wintheme::AudioEditorColor::rulerBg));
        context->drawRect(body, VSTGUI::kDrawFilled);
        const bool spectralOn = model_->spectralEnabled();
        DrawChipText(context, spectralOn ? "Hz" : "dB", VSTGUI::CRect(body.left, body.top, body.left + rulerW, body.top + rulerH),
                     SystemSemibold(8.0), P.ae(wintheme::AudioEditorColor::rulerText));
        DrawTimeRuler(context, timeRuler);
        if (spectralOn) DrawFrequencyRuler(context, levelRuler);
        else DrawLevelRuler(context, levelRuler);
        waveRect_ = wave;
        DrawWave(context, wave);
        if (dropTargeted_) {
            // mac: `button_lit_bg` 2pt outline + a 0.15 wash over the drop zone.
            context->setFillColor(Fade(T.buttonLitBg, 0.15));
            context->drawRect(body, VSTGUI::kDrawFilled);
            StrokeRound(context, body, 2.0, T.buttonLitBg, 2.0);
        }
        hits_.push_back(Hit{Hit::kTimeRuler, timeRuler, true});
        hits_.push_back(Hit{Hit::kWave, wave, true});
    }

    void DrawTimeRuler(VSTGUI::CDrawContext *context, const VSTGUI::CRect &ruler) {
        const auto &P = T;
        const AudioEditorModel &m = *model_;
        const AudioEditorModel::Viewport v = m.viewport();
        const double width = ruler.getWidth(), height = ruler.getHeight();
        const bool inSamples = m.timeUnit == AudioEditorTimeUnit::kSamples;
        const double unitsPerFrame = inSamples ? 1.0 : 1.0 / (double)m.buffer().sampleRate;
        const double startUnit = v.start * unitsPerFrame;
        const double visibleUnits = v.length * unitsPerFrame;
        const AudioEditorTimeGrid grid(visibleUnits, width, inSamples);
        const double step = grid.major;
        const double minor = step / (double)std::max(grid.minorDivisions, 1);
        const double firstMinor = std::floor(startUnit / minor) * minor;
        const int count = (int)(visibleUnits / minor) + 2;
        const auto xAt = [&](double t) { return ruler.left + (t - startUnit) / visibleUnits * width; };
        const VSTGUI::CColor text = P.ae(wintheme::AudioEditorColor::rulerText);

        VSTGUI::CRect previousClip;
        context->getClipRect(previousClip);
        VSTGUI::CRect clip = ruler;
        clip.bound(previousClip);
        context->setClipRect(clip);
        auto path = VSTGUI::owned(context->createGraphicsPath());
        if (path != nullptr) {
            for (int i = 0; i <= count; ++i) {
                const double t = firstMinor + (double)i * minor;
                if (t < -1e-9) continue;
                const bool major = std::fabs(t / step - std::round(t / step)) < 0.01;
                const double x = std::round(xAt(t)) + 0.5;
                path->beginSubpath(VSTGUI::CPoint(x, major ? ruler.top : ruler.top + height * 0.65));
                path->addLine(VSTGUI::CPoint(x, ruler.bottom));
            }
            context->setFrameColor(Fade(text, 0.8));
            context->setLineWidth(1.0);
            context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
        }
        context->setFont(SystemSemibold(8.5));
        context->setFontColor(text);
        for (int i = 0; i <= count; ++i) {
            const double t = firstMinor + (double)i * minor;
            const double k = std::round(t / step);
            if (std::fabs(t - k * step) >= minor * 0.01 || t < -1e-9) continue;
            const std::string label = inSamples ? AudioEditorTimeGrid::LabelSamples(k * step)
                                                : AudioEditorTimeGrid::LabelSeconds(k * step, step);
            const double x = xAt(k * step) + 3.0;
            context->drawString(label.c_str(), VSTGUI::CRect(x, ruler.top, x + 80.0, ruler.top + height * 0.65), VSTGUI::kLeftText);
        }
        context->setClipRect(previousClip);
    }

    void DrawLevelRuler(VSTGUI::CDrawContext *context, const VSTGUI::CRect &ruler) {
        const auto &P = T;
        const int lanes = std::max((int)model_->lanes().size(), 1);
        const double width = ruler.getWidth(), height = ruler.getHeight();
        const double laneH = height / (double)lanes;
        const std::vector<AudioEditorLevelMark> marks = AudioEditorLevelMarks(laneH / 2.0);
        const VSTGUI::CColor text = P.ae(wintheme::AudioEditorColor::rulerText);
        VSTGUI::CRect previousClip;
        context->getClipRect(previousClip);
        VSTGUI::CRect clip = ruler;
        clip.bound(previousClip);
        context->setClipRect(clip);
        context->setFont(SystemSemibold(7.5));
        for (int lane = 0; lane < lanes; ++lane) {
            const double centerY = ruler.top + laneH * ((double)lane + 0.5);
            for (const AudioEditorLevelMark &mk : marks) {
                for (int sign : {-1, 1}) {
                    // Above the centre the label hangs under its mark, below
                    // it sits on top, so 0 dB stays inside the lane.
                    const double y = centerY - (double)sign * mk.offset;
                    char label[8];
                    std::snprintf(label, sizeof(label), "%.0f", mk.db);
                    const double labelTop = sign > 0 ? y : y - 9.0;
                    context->setFontColor(text);
                    context->drawString(mk.db == 0.0 ? "0" : label, VSTGUI::CRect(ruler.left, labelTop, ruler.left + width - 4.0, labelTop + 9.0),
                                        VSTGUI::kRightText);
                    // Tick at the ruler's edge, on the mark itself.
                    const double ty = std::clamp(std::round(y), ruler.top, ruler.bottom - 1.0);
                    context->setFillColor(Fade(text, 0.8));
                    context->drawRect(VSTGUI::CRect(ruler.right - 3.0, ty, ruler.right, ty + 1.0), VSTGUI::kDrawFilled);
                }
            }
        }
        context->setClipRect(previousClip);
    }

    void DrawWave(VSTGUI::CDrawContext *context, const VSTGUI::CRect &wave) {
        const auto &P = T;
        const AudioEditorModel &m = *model_;
        const AudioEditorModel::Viewport v = m.viewport();
        const auto &lanes = m.lanes();
        const double width = wave.getWidth(), height = wave.getHeight();
        const double laneH = height / (double)std::max((int)lanes.size(), 1);
        VSTGUI::CRect previousClip;
        context->getClipRect(previousClip);
        VSTGUI::CRect clip = wave;
        clip.bound(previousClip);
        context->setClipRect(clip);

        context->setFillColor(Opaque(P.ae(wintheme::AudioEditorColor::waveBg)));
        context->drawRect(wave, VSTGUI::kDrawFilled);
        if (m.spectralEnabled()) {
            DrawSpectrum(context, wave);
            context->setClipRect(previousClip);
            return;
        }
        if (m.selection()) {
            const double x0 = std::clamp(wave.left + m.x((double)m.selection()->lower, width), wave.left, wave.right);
            const double x1 = std::clamp(wave.left + m.x((double)m.selection()->upper, width), wave.left, wave.right);
            if (x1 > x0) {
                context->setFillColor(P.ae(wintheme::AudioEditorColor::waveSelection));
                context->drawRect(VSTGUI::CRect(x0, wave.top, x1, wave.bottom), VSTGUI::kDrawFilled);
            }
        }
        // Vertical grid: the buffer in 16ths, full height. Quarters in
        // `wave_grid`, eighths at 75 %, sixteenths at 50 % of its alpha (mac
        // `verticalGridLines`).
        if (const int frames = m.buffer().frameCount(); frames > 0) {
            const VSTGUI::CColor grid = P.ae(wintheme::AudioEditorColor::waveGrid);
            for (int k = 1; k < kVerticalGridDivisions; ++k) {
                const double x = std::round(m.x((double)frames * (double)k / (double)kVerticalGridDivisions, width));
                if (x < 0.0 || x >= width) continue;
                context->setFillColor(Fade(grid, k % 4 == 0 ? 1.0 : k % 2 == 0 ? 0.75 : 0.5));
                context->drawRect(VSTGUI::CRect(wave.left + x, wave.top, wave.left + x + 1.0, wave.bottom), VSTGUI::kDrawFilled);
            }
        }
        for (std::size_t i = 0; i < lanes.size(); ++i) {
            const VSTGUI::CRect lane(wave.left, wave.top + laneH * (double)i, wave.right, wave.top + laneH * (double)(i + 1));
            const double mid = lane.top + std::round(laneH / 2.0);
            context->setFillColor(Fade(P.ae(wintheme::AudioEditorColor::waveFg), 0.25));
            context->drawRect(VSTGUI::CRect(lane.left, mid, lane.right, mid + 1.0), VSTGUI::kDrawFilled);
            // Faint level lines at -3 / -6 dB, both halves (the ruler keeps
            // its -9 / -12 marks).
            context->setFillColor(P.ae(wintheme::AudioEditorColor::waveGrid));
            for (double db : kLevelLineDbs) {
                const double offset = std::pow(10.0, db / 20.0) * laneH / 2.0;
                for (int sign : {-1, 1}) {
                    const double y = lane.top + std::round(laneH / 2.0 - (double)sign * offset);
                    context->drawRect(VSTGUI::CRect(lane.left, y, lane.right, y + 1.0), VSTGUI::kDrawFilled);
                }
            }
            DrawWaveformSamples(context, lane, v.start, v.length, lanes[i], P.ae(wintheme::AudioEditorColor::waveFg));
        }
        DrawCursorAndPlayheads(context, wave, laneH);
        DrawReadout(context, wave);
        context->setClipRect(previousClip);
    }

    // The red line (always present) + its resize chip, and the playheads
    // (1pt, floored like the mac's CALayer bars).
    void DrawCursorAndPlayheads(VSTGUI::CDrawContext *context, const VSTGUI::CRect &wave, double laneH) {
        const auto &P = T;
        const AudioEditorModel &m = *model_;
        const double width = wave.getWidth();
        const double cursorX = m.x((double)m.cursorFrame(), width);
        if (cursorX >= 0.0 && cursorX <= width) {
            const double cx = wave.left + std::min(std::round(cursorX), width - 1.0);
            context->setFillColor(P.ae(wintheme::AudioEditorColor::waveCursor));
            context->drawRect(VSTGUI::CRect(cx, wave.top, cx + 1.0, wave.bottom), VSTGUI::kDrawFilled);
            if (m.resizingEdge()) DrawResizeChip(context, wave, cursorX, laneH);
        }
        context->setFillColor(P.ae(wintheme::AudioEditorColor::wavePlayhead));
        for (double head : m.playheads) {
            const double x = m.x(head, width);
            if (x < 0.0 || x > width) continue;
            const double px = wave.left + std::min(std::floor(x), width - 1.0);
            context->drawRect(VSTGUI::CRect(px, wave.top, px + 1.0, wave.bottom), VSTGUI::kDrawFilled);
        }
    }

    // ---- Spectral mode (mac `AudioEditorSpectrumHost` / `frequencyRuler` /
    // `AudioEditorBrushOutline`)

    // The spectrum's frequencies that fit (log scale, top = Nyquist), with
    // their y from the top of an area `height` tall.
    std::vector<std::pair<std::string, double>> FrequencyMarks(double height) const {
        const AudioEditorModel &m = *model_;
        const spectral::Geometry g = m.spectralState() ? m.spectralState()->geometry
                                                       : spectral::Geometry(m.buffer().frameCount(), m.buffer().sampleRate);
        std::vector<std::pair<std::string, double>> marks;
        for (double f : {50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0}) {
            if (f >= g.maxFrequency() * 0.97) continue;
            const double y = std::round((1.0 - g.bandPosition(f) / (double)(spectral::kBands - 1)) * height);
            if (!marks.empty() && marks.back().second - y < 12.0) continue;
            marks.emplace_back(f >= 1000.0 ? std::to_string((int)(f / 1000.0)) + "k" : std::to_string((int)f), y);
        }
        return marks;
    }

    void DrawFrequencyRuler(VSTGUI::CDrawContext *context, const VSTGUI::CRect &ruler) {
        const VSTGUI::CColor text = T.ae(wintheme::AudioEditorColor::rulerText);
        VSTGUI::CRect previousClip;
        context->getClipRect(previousClip);
        VSTGUI::CRect clip = ruler;
        clip.bound(previousClip);
        context->setClipRect(clip);
        context->setFont(SystemSemibold(7.5));
        const double height = ruler.getHeight();
        for (const auto &mark : FrequencyMarks(height)) {
            const double labelTop = ruler.top + std::clamp(mark.second - 4.5, 0.0, height - 9.0);
            context->setFontColor(text);
            context->drawString(mark.first.c_str(), VSTGUI::CRect(ruler.left, labelTop, ruler.right - 5.0, labelTop + 9.0), VSTGUI::kRightText);
            const double ty = ruler.top + std::clamp(mark.second, 0.0, height - 1.0);
            context->setFillColor(Fade(text, 0.8));
            context->drawRect(VSTGUI::CRect(ruler.right - 3.0, ty, ruler.right, ty + 1.0), VSTGUI::kDrawFilled);
        }
        context->setClipRect(previousClip);
    }

    // The spectrogram (a bitmap rebuilt only when the mask, the view or the
    // analysis changed), its frequency lines, the selection over it (the
    // theme colour at 30 % at most + its edges: themes may make it opaque),
    // the cursor / playheads, the brush outline, the readout.
    void DrawSpectrum(VSTGUI::CDrawContext *context, const VSTGUI::CRect &wave) {
        const AudioEditorModel &m = *model_;
        const double width = wave.getWidth(), height = wave.getHeight();
        const std::optional<spectral::State> &state = m.spectralState();
        const spectral::MaskPtr mask = m.spectralMask();
        const spectral::AnalysisPtr &analysis = m.spectralAnalysis();
        if (state && mask && analysis && analysis->stateID == state->id) {
            const int w = std::max((int)std::ceil(width), 1), h = std::max((int)std::ceil(height), 1);
            const AudioEditorModel::Viewport v = m.viewport();
            const SpectrumKey key{analysis.get(), mask.get(), m.spectralRevision(), v.start, v.length, w, h};
            if (spectrumBitmap_ == nullptr || !(key == spectrumKey_)) {
                if (spectrumBitmap_ == nullptr || (int)spectrumBitmap_->getWidth() != w || (int)spectrumBitmap_->getHeight() != h) {
                    spectrumBitmap_ = VSTGUI::makeOwned<VSTGUI::CBitmap>((VSTGUI::CCoord)w, (VSTGUI::CCoord)h);
                }
                if (const auto platform = spectrumBitmap_->getPlatformBitmap()) {
                    if (const auto access = platform->lockPixels(true)) {
                        int r = 0, g = 1, b = 2, a = 3;
                        switch (access->getPixelFormat()) {
                            case VSTGUI::IPlatformBitmapPixelAccess::kARGB: a = 0; r = 1; g = 2; b = 3; break;
                            case VSTGUI::IPlatformBitmapPixelAccess::kRGBA: r = 0; g = 1; b = 2; a = 3; break;
                            case VSTGUI::IPlatformBitmapPixelAccess::kABGR: a = 0; b = 1; g = 2; r = 3; break;
                            case VSTGUI::IPlatformBitmapPixelAccess::kBGRA: b = 0; g = 1; r = 2; a = 3; break;
                        }
                        spectral::Image(*analysis, *mask, state->geometry, v.start, v.length, w, h, access->getAddress(),
                                        access->getBytesPerRow(), r, g, b, a);
                    }
                }
                spectrumKey_ = key;
            }
            spectrumBitmap_->draw(context, VSTGUI::CRect(wave.left, wave.top, wave.left + w, wave.top + h));
        }
        context->setFillColor(VSTGUI::CColor(255, 255, 255, 20));
        for (const auto &mark : FrequencyMarks(height)) {
            context->drawRect(VSTGUI::CRect(wave.left, wave.top + mark.second, wave.right, wave.top + mark.second + 1.0), VSTGUI::kDrawFilled);
        }
        if (m.selection()) {
            const double x0 = std::clamp(wave.left + m.x((double)m.selection()->lower, width), wave.left, wave.right);
            const double x1 = std::clamp(wave.left + m.x((double)m.selection()->upper, width), wave.left, wave.right);
            if (x1 > x0) {
                VSTGUI::CColor wash = T.ae(wintheme::AudioEditorColor::waveSelection), edge = wash;
                wash.alpha = std::min<std::uint8_t>(wash.alpha, 77);
                edge.alpha = std::min<std::uint8_t>(edge.alpha, 230);
                context->setFillColor(wash);
                context->drawRect(VSTGUI::CRect(x0, wave.top, x1, wave.bottom), VSTGUI::kDrawFilled);
                context->setFillColor(edge);
                for (double x : {std::round(x0), std::round(x1) - 1.0}) {
                    context->drawRect(VSTGUI::CRect(x, wave.top, x + 1.0, wave.bottom), VSTGUI::kDrawFilled);
                }
            }
        }
        DrawCursorAndPlayheads(context, wave, height);
        if (m.spectralBrushPoint) {
            const double d = (double)m.spectralBrushSize();
            const double cx = wave.left + m.spectralBrushPoint->first, cy = wave.top + m.spectralBrushPoint->second;
            const auto ring = [&](double diameter, const VSTGUI::CColor &color, double line) {
                context->setFrameColor(color);
                context->setLineWidth(line);
                context->drawEllipse(VSTGUI::CRect(cx - diameter / 2.0, cy - diameter / 2.0, cx + diameter / 2.0, cy + diameter / 2.0),
                                     VSTGUI::kDrawStroked);
            };
            ring(d, VSTGUI::CColor(0, 0, 0, 140), 3.0);
            ring(d, VSTGUI::CColor(255, 255, 255, 230), 1.0);
            ring(d * spectral::kBrushCore, VSTGUI::CColor(255, 255, 255, 90), 1.0);
        }
        DrawReadout(context, wave);
    }

    // Brush | size | intensity (+ one pass's level), both brushes' | Clear,
    // Reset | a hint at the right.
    void DrawSpectralBar(VSTGUI::CDrawContext *context, const VSTGUI::CRect &bar) {
        AudioEditorModel &m = *model_;
        const double h = layout_.buttonHeight;
        const double y = bar.top + std::round((bar.getHeight() - h) / 2.0);
        const double pad = layout_.buttonPadding, gap = layout_.buttonGap;
        const auto font = ButtonFont();
        context->setFillColor(Fade(T.ae(wintheme::AudioEditorColor::topbarButtonText), 0.1));
        context->drawRect(VSTGUI::CRect(bar.left, bar.top, bar.right, bar.top + 1.0), VSTGUI::kDrawFilled);
        double x = bar.left + layout_.sideMargin;
        const bool attenuate = m.spectralBrush == spectral::Brush::kAttenuate;
        for (int i = 0; i < 2; ++i) {
            const char *label = i == 0 ? "Attenuate" : "Accentuate";
            const double w = std::ceil(TextWidth(context, label, font)) + pad * 2.0;
            DrawTextButton(context, VSTGUI::CRect(x, y, x + w, y + h), label, General(), true,
                           i == 0 ? Hit::kBrushAttenuate : Hit::kBrushAccentuate, -1, (i == 0) == attenuate);
            x += w + 4.0;
        }
        const VSTGUI::CColor info = T.ae(wintheme::AudioEditorColor::infoText);
        const auto barLabel = [&](const std::string &text) {
            context->setFont(SystemBold(10.0));
            context->setFontColor(info);
            const double w = std::ceil(context->getStringWidth(text.c_str())) + text.size() * 0.6;
            DrawSpacedStringAligned(context, text.c_str(), VSTGUI::CRect(x, y, x + w, y + h), 0.6, VSTGUI::kLeftText);
            x += w + gap;
        };
        x += 12.0 - 4.0 + gap;
        barLabel("SIZE");
        DrawStepper(context, VSTGUI::CRect(x, y, x + 96.0, y + h),
                    Stepper{&m.spectralSize, AudioEditorModel::kSpectralSizeMin, AudioEditorModel::kSpectralSizeMax,
                            AudioEditorModel::kSpectralDefaultSize, 2, 2.0, Stepper::Format::kPoints},
                    true);
        x += 96.0 + gap + 12.0;
        barLabel("INTENSITY");
        DrawStepper(context, VSTGUI::CRect(x, y, x + 96.0, y + h),
                    Stepper{&m.spectralIntensityPercent, 0, 100, AudioEditorModel::kSpectralDefaultIntensity, 1, 2.0,
                            Stepper::Format::kPercent},
                    true);
        x += 96.0 + gap;
        context->setFont(SystemBold(10.0));
        context->setFontColor(info);
        context->drawString(spectral::LevelText(m.spectralBrush, m.spectralIntensity()).c_str(), VSTGUI::CRect(x, y, x + 54.0, y + h),
                            VSTGUI::kLeftText);
        x += 54.0 + gap + 12.0;
        for (int i = 0; i < 2; ++i) {
            const char *label = i == 0 ? "Clear" : "Reset";
            const double w = std::ceil(TextWidth(context, label, font)) + pad * 2.0;
            DrawTextButton(context, VSTGUI::CRect(x, y, x + w, y + h), label, General(),
                           i == 0 ? m.canClearSpectrum() : m.canResetSpectrum(), i == 0 ? Hit::kSpectralClear : Hit::kSpectralReset);
            x += w + gap;
        }
        const char *hint = "Drag = paint \xC2\xB7 right drag = other brush \xC2\xB7 Alt drag = select";
        context->setFont(SystemBold(10.0));
        context->setFontColor(info);
        const double hw = std::ceil(context->getStringWidth(hint));
        const double hx = bar.right - layout_.sideMargin - hw;
        if (hx > x) context->drawString(hint, VSTGUI::CRect(hx, y, bar.right - layout_.sideMargin, y + h), VSTGUI::kLeftText);
    }

    // `<-->` chip on the moving edge while resizing, bottom on the first
    // lane's upper -3 dB grid line.
    void DrawResizeChip(VSTGUI::CDrawContext *context, const VSTGUI::CRect &wave, double cursorX, double laneH) const {
        const double chipW = 22.0, chipH = 12.0;
        const double minus3Y = std::round(laneH / 2.0 - std::pow(10.0, -3.0 / 20.0) * laneH / 2.0);
        const double x = wave.left + std::clamp(std::round(cursorX) - chipW / 2.0, 0.0, wave.getWidth() - chipW);
        const double y = wave.top + std::max(minus3Y - chipH, 0.0);
        const VSTGUI::CRect chip(x, y, x + chipW, y + chipH);
        FillRound(context, chip, 3.0, T.ae(wintheme::AudioEditorColor::waveCursor));
        VSTGUI::CRect arrow = chip;
        arrow.inset(4.0, 3.5);
        const double my = arrow.getCenter().y, head = arrow.getHeight() / 2.0;
        auto path = VSTGUI::owned(context->createGraphicsPath());
        if (path == nullptr) return;
        path->beginSubpath(VSTGUI::CPoint(arrow.left, my)); path->addLine(VSTGUI::CPoint(arrow.right, my));
        path->beginSubpath(VSTGUI::CPoint(arrow.left + head, my - head)); path->addLine(VSTGUI::CPoint(arrow.left, my));
        path->addLine(VSTGUI::CPoint(arrow.left + head, my + head));
        path->beginSubpath(VSTGUI::CPoint(arrow.right - head, my - head)); path->addLine(VSTGUI::CPoint(arrow.right, my));
        path->addLine(VSTGUI::CPoint(arrow.right - head, my + head));
        context->setFrameColor(VSTGUI::kWhiteCColor);
        context->setLineWidth(1.1);
        context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
    }

    // Bottom-right readout: cursor, selection start / end / length, in the
    // ruler's unit.
    void DrawReadout(VSTGUI::CDrawContext *context, const VSTGUI::CRect &wave) const {
        const AudioEditorModel &m = *model_;
        const int rate = m.buffer().sampleRate;
        const auto fmt = [&](std::optional<int> frames) {
            return frames ? FormatEditorPosition(m.timeUnit, (double)*frames, rate) : std::string("\xE2\x80\x93");
        };
        const std::optional<FrameRange> s = m.selection();
        struct Field { const char *label; std::string value; };
        const Field fields[4] = {
            {"Cursor", fmt(m.cursorFrame())},
            {"Start", fmt(s ? std::optional<int>(s->lower) : std::nullopt)},
            {"End", fmt(s ? std::optional<int>(s->upper) : std::nullopt)},
            {"Length", fmt(s ? std::optional<int>(s->count()) : std::nullopt)},
        };
        const auto font = SystemSemibold(9.0);
        const VSTGUI::CColor color = T.ae(wintheme::AudioEditorColor::infoText);
        context->setFont(font);
        double x = wave.right - 6.0;
        const double y = wave.bottom - 6.0 - 11.0;
        for (int i = 3; i >= 0; --i) {
            const double vw = context->getStringWidth(fields[i].value.c_str());
            const double lw = context->getStringWidth(fields[i].label);
            context->setFontColor(color);
            context->drawString(fields[i].value.c_str(), VSTGUI::CRect(x - vw, y, x, y + 11.0), VSTGUI::kLeftText);
            x -= vw + 4.0;
            context->setFontColor(Fade(color, 0.6));
            context->drawString(fields[i].label, VSTGUI::CRect(x - lw, y, x, y + 11.0), VSTGUI::kLeftText);
            x -= lw + 10.0;
        }
    }

    // ---- Gain / Normalize / Mono / Timestretch dialog
    void DrawDialog(VSTGUI::CDrawContext *context, const VSTGUI::CRect &canvas) {
        const auto &P = T;
        AudioEditorModel &m = *model_;
        context->setFillColor(VSTGUI::CColor(0, 0, 0, 89)); // .opacity(0.35)
        context->drawRect(canvas, VSTGUI::kDrawFilled);

        const double pad = 20.0, rowGap = 14.0, colGap = 12.0, labelW = 70.0, fieldW = 96.0, rowH = layout_.buttonHeight;
        const char *title = m.dialog() == AudioEditorModel::Dialog::kGain ? "Gain"
                            : m.dialog() == AudioEditorModel::Dialog::kNormalize ? "Normalize"
                            : m.dialog() == AudioEditorModel::Dialog::kMono ? "Convert to Mono" : "Pitch / Time";
        const bool ts = m.dialog() == AudioEditorModel::Dialog::kTimeStretch;
        const bool mono = m.dialog() == AudioEditorModel::Dialog::kMono;
        const int rows = ts ? 4 : 1;
        const double autoW = std::ceil(TextWidth(context, "Auto", ButtonFont())) + layout_.buttonPadding * 2.0;
        // Mono: the three source radios side by side, spanning the field
        // columns (mac `.gridCellColumns(2)`).
        constexpr aeops::MonoSource kMonoSources[3] = {aeops::MonoSource::kLeft, aeops::MonoSource::kRight, aeops::MonoSource::kMix};
        double monoW[3] = {0.0, 0.0, 0.0}, monoRowW = 0.0;
        for (int i = 0; i < 3; ++i) {
            monoW[i] = std::ceil(TextWidth(context, aeops::MonoSourceTitle(kMonoSources[i]), ButtonFont())) + layout_.buttonPadding * 2.0;
            monoRowW += monoW[i] + (i > 0 ? layout_.buttonGap : 0.0);
        }
        // Column 3 (TS only) carries the cents stepper AND the Auto button;
        // like the mac Grid it is as wide as the widest of the two.
        const double gridW = labelW + colGap + (mono ? monoRowW : fieldW) + (ts ? colGap + std::max(autoW, fieldW) : 0.0);
        const double buttonsW = layout_.dialogButtonWidth * 2.0 + layout_.buttonGap;
        const double panelW = pad * 2.0 + std::max(gridW, buttonsW);
        const double titleH = 16.0;
        const double panelH = pad + titleH + rowGap + rows * rowH + (rows - 1) * rowGap + rowGap + 10.0 + rowH + pad;
        const VSTGUI::CRect panel(std::round(canvas.getCenter().x - panelW / 2.0), std::round(canvas.getCenter().y - panelH / 2.0), 0, 0);
        const VSTGUI::CRect box(panel.left, panel.top, panel.left + panelW, panel.top + panelH);
        // Shadow, panel, border.
        FillRound(context, VSTGUI::CRect(box.left - 2.0, box.top + 2.0, box.right + 2.0, box.bottom + 8.0), 8.0, VSTGUI::CColor(0, 0, 0, 60));
        FillRound(context, box, 6.0, P.ae(wintheme::AudioEditorColor::dialogBg));
        StrokeRound(context, box, 6.0, P.ae(wintheme::AudioEditorColor::topbarButtonBorder), 1.0);
        hits_.push_back(Hit{Hit::kDialogPanel, box, true});

        const VSTGUI::CColor textColor = P.ae(wintheme::AudioEditorColor::dialogText);
        DrawChipText(context, title, VSTGUI::CRect(box.left, box.top + pad, box.right, box.top + pad + titleH), SystemSemibold(13.0), textColor);
        double y = box.top + pad + titleH + rowGap;
        const double labelX = box.left + pad, fieldX = labelX + labelW + colGap, extraX = fieldX + fieldW + colGap;
        const auto rowLabel = [&](const char *label, bool enabled) {
            context->setFont(SystemBold(10.0));
            context->setFontColor(enabled ? textColor : Fade(textColor, 0.35));
            DrawSpacedStringAligned(context, label, VSTGUI::CRect(labelX, y, labelX + labelW, y + rowH), 0.8, VSTGUI::kLeftText);
        };
        switch (m.dialog()) {
            case AudioEditorModel::Dialog::kGain:
                rowLabel("GAIN", true);
                DrawStepper(context, VSTGUI::CRect(fieldX, y, fieldX + fieldW, y + rowH),
                            Stepper{&m.gainDb, AudioEditorModel::kGainMin, AudioEditorModel::kGainMax, 0, 1, 10.0, Stepper::Format::kDb}, true);
                break;
            case AudioEditorModel::Dialog::kNormalize:
                rowLabel("MAX LEVEL", true);
                DrawStepper(context, VSTGUI::CRect(fieldX, y, fieldX + fieldW, y + rowH),
                            Stepper{&m.normalizeDb, AudioEditorModel::kNormalizeMin, AudioEditorModel::kNormalizeMax, 0, 1, 10.0, Stepper::Format::kDb}, true);
                break;
            case AudioEditorModel::Dialog::kMono: {
                rowLabel("SOURCE", true);
                double rx = fieldX;
                for (int i = 0; i < 3; ++i) {
                    DrawTextButton(context, VSTGUI::CRect(rx, y, rx + monoW[i], y + rowH), aeops::MonoSourceTitle(kMonoSources[i]),
                                   General(), true, Hit::kRadioMono, (int)kMonoSources[i], m.monoSource == kMonoSources[i]);
                    rx += monoW[i] + layout_.buttonGap;
                }
                break;
            }
            case AudioEditorModel::Dialog::kTimeStretch: {
                rowLabel("MODE", true);
                double rx = fieldX;
                for (int i = 0; i < 2; ++i) {
                    const bool clean = i == 0;
                    const char *label = clean ? "Clean" : "S950";
                    const bool selected = (m.stretchMode == AudioEditorModel::StretchMode::kClean) == clean;
                    const double w = std::ceil(TextWidth(context, label, ButtonFont())) + layout_.buttonPadding * 2.0;
                    DrawTextButton(context, VSTGUI::CRect(rx, y, rx + w, y + rowH), label, General(), true,
                                   clean ? Hit::kRadioClean : Hit::kRadioS950, -1, selected);
                    rx += w + layout_.buttonGap;
                }
                y += rowH + rowGap;
                rowLabel("TIME", true);
                DrawStepper(context, VSTGUI::CRect(fieldX, y, fieldX + fieldW, y + rowH),
                            Stepper{&m.stretchTimePercent, aeops::kStretchTimeMin, aeops::kStretchTimeMax, 100, 1, 2.0, Stepper::Format::kPercent}, true);
                y += rowH + rowGap;
                rowLabel("PITCH", true);
                DrawStepper(context, VSTGUI::CRect(fieldX, y, fieldX + fieldW, y + rowH),
                            Stepper{&m.stretchSemitones, aeops::kStretchSemitoneMin, aeops::kStretchSemitoneMax, 0, 1, 10.0, Stepper::Format::kSemitones}, true);
                DrawStepper(context, VSTGUI::CRect(extraX, y, extraX + fieldW, y + rowH),
                            Stepper{&m.stretchCents, aeops::kStretchCentMin, aeops::kStretchCentMax, 0, 1, 2.0, Stepper::Format::kCents}, true);
                y += rowH + rowGap;
                // Always there, dimmed for Clean: a row that comes and goes
                // with the mode would move the dialog under the pointer.
                const bool cyclic = m.stretchMode == AudioEditorModel::StretchMode::kS950;
                rowLabel("CYCLE", cyclic);
                DrawStepper(context, VSTGUI::CRect(fieldX, y, fieldX + fieldW, y + rowH),
                            Stepper{&m.stretchCycle, aeops::kStretchCycleMin, aeops::kStretchCycleMax, aeops::kStretchCycleDefault, 10, 1.0, Stepper::Format::kPlain},
                            cyclic);
                DrawTextButton(context, VSTGUI::CRect(extraX, y, extraX + autoW, y + rowH), "Auto", Action(), cyclic, Hit::kAutoCycle);
                break;
            }
            case AudioEditorModel::Dialog::kNone:
                break;
        }
        // Cancel / OK: both in the top-bar button chrome, same width, anchored
        // right, set apart from the fields.
        y += rowH + rowGap + 10.0;
        const double okX = box.right - pad - layout_.dialogButtonWidth;
        const double cancelX = okX - layout_.buttonGap - layout_.dialogButtonWidth;
        DrawTextButton(context, VSTGUI::CRect(cancelX, y, cancelX + layout_.dialogButtonWidth, y + rowH), "Cancel", General(), true, Hit::kDialogCancel);
        DrawTextButton(context, VSTGUI::CRect(okX, y, okX + layout_.dialogButtonWidth, y + rowH), "OK", General(), true, Hit::kDialogOk);
    }

    static std::string FormatStepper(const Stepper &s) {
        char buffer[32];
        switch (s.format) {
            case Stepper::Format::kDb: std::snprintf(buffer, sizeof(buffer), "%+d dB", *s.value); break;
            case Stepper::Format::kPercent: std::snprintf(buffer, sizeof(buffer), "%d %%", *s.value); break;
            case Stepper::Format::kSemitones: std::snprintf(buffer, sizeof(buffer), "%+d st", *s.value); break;
            case Stepper::Format::kCents: std::snprintf(buffer, sizeof(buffer), "%+d ct", *s.value); break;
            case Stepper::Format::kPlain: std::snprintf(buffer, sizeof(buffer), "%d", *s.value); break;
            case Stepper::Format::kPoints: std::snprintf(buffer, sizeof(buffer), "%d pt", *s.value); break;
        }
        return buffer;
    }
    // Value + up/down chevrons on the action chrome (mac AudioEditorStepperField).
    void DrawStepper(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, Stepper stepper, bool enabled) {
        const GeneralChrome chrome = Action();
        FillRound(context, rect, T.topbarButtonRadius, enabled ? chrome.bg : Fade(chrome.bg, 0.35));
        const VSTGUI::CColor text = enabled ? chrome.text : Fade(chrome.text, 0.35);
        const std::string label = FormatStepper(stepper);
        const auto font = SystemSemibold(12.0);
        context->setFont(font);
        // Chevron pinned at the right (12 pt inset), the value right-aligned
        // against it: a change of digit count (99 -> 100) must not shift
        // anything (mac twin).
        const double tw = context->getStringWidth(label.c_str());
        const double cx = rect.right - 12.0 - 3.5, cy = rect.getCenter().y;
        const double x = cx - 3.5 - 6.0 - tw;
        context->setFontColor(text);
        context->drawString(label.c_str(), VSTGUI::CRect(x, rect.top, x + tw, rect.bottom), VSTGUI::kLeftText);
        // Chevrons (7pt tall pair, 0.9 opacity).
        context->setFrameColor(Fade(text, 0.9));
        context->setLineWidth(1.2);
        context->drawLine(VSTGUI::CPoint(cx - 3.0, cy - 1.5), VSTGUI::CPoint(cx, cy - 4.5));
        context->drawLine(VSTGUI::CPoint(cx, cy - 4.5), VSTGUI::CPoint(cx + 3.0, cy - 1.5));
        context->drawLine(VSTGUI::CPoint(cx - 3.0, cy + 1.5), VSTGUI::CPoint(cx, cy + 4.5));
        context->drawLine(VSTGUI::CPoint(cx, cy + 4.5), VSTGUI::CPoint(cx + 3.0, cy + 1.5));
        const int index = (int)steppers_.size();
        steppers_.push_back(stepper);
        hits_.push_back(Hit{Hit::kStepper, rect, enabled, index});
    }

    AudioEditorModel *model_ = nullptr;
    AudioEditorLayout layout_;
    bool open_ = false;
    bool dropTargeted_ = false;
    bool draggingOut_ = false;
    VSTGUI::CRect dragHandleRect_;
    bool dragHandleHovered_ = false;
    bool dragTipShown_ = false;
    VSTGUI::SharedPointer<VSTGUI::CVSTGUITimer> dragTipTimer_;
    // Precise scrolls (touchpads, mac twin): an axis acts only once its
    // gesture moved past kScrollDeadZone (mac points), so a finger brushing
    // the pad during a click or a drag neither zooms nor pans; then the held
    // part goes through at once. No scroll phases here: a gesture = precise
    // events less than kScrollGestureGap apart.
    struct ScrollGate {
        double held = 0.0;
        bool open = false;
        double pass(double delta) {
            if (open) return delta;
            held += delta;
            if (std::fabs(held) <= kScrollDeadZone) return 0.0;
            open = true;
            return held;
        }
    };
    static constexpr double kScrollDeadZone = 3.0;
    static constexpr std::chrono::milliseconds kScrollGestureGap{200};
    ScrollGate scrollGateX_, scrollGateY_;
    std::chrono::steady_clock::time_point lastPreciseScroll_{};
    std::vector<Hit> hits_;
    std::vector<Stepper> steppers_;
    Press press_;
    VSTGUI::CCursorType cursor_ = VSTGUI::kCursorDefault;
    bool zoomCursorActive_ = false;
    // Spectral mode: the wave area of the last draw (the brush outline's
    // hover), the stroke's preview tick, the spectrogram bitmap + what it shows.
    VSTGUI::CRect waveRect_;
    VSTGUI::SharedPointer<VSTGUI::CVSTGUITimer> spectralTimer_;
    struct SpectrumKey {
        const void *analysis = nullptr;
        const void *mask = nullptr;
        int revision = -1;
        double start = 0.0, length = 0.0;
        int width = 0, height = 0;
        bool operator==(const SpectrumKey &o) const {
            return analysis == o.analysis && mask == o.mask && revision == o.revision && start == o.start && length == o.length
                   && width == o.width && height == o.height;
        }
    };
    VSTGUI::SharedPointer<VSTGUI::CBitmap> spectrumBitmap_;
    SpectrumKey spectrumKey_;
};

} // namespace winui
} // namespace vst3
} // namespace oxo
