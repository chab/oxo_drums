#pragma once

// ANALYZER TAP: the slot output before and after the EQ, mono-mixed into
// two ring buffers the UI reads for its spectrum display (the EQ dialog's
// analyzer). Nothing is written unless a reader ARMED the tap recently
// (`Read` arms it for kAnalyzerArmSeconds), so a closed dialog costs the
// audio thread nothing. Single producer (render) / single consumer (UI):
// the write index is atomic, the reader takes the newest `frames` behind
// it; a race can only smear the oldest samples of a read, which a spectrum
// does not mind.
//
// The state lives behind a raw pointer (like the AU kernel's runtime
// structs): atomics are not copyable and the kernel must stay a copyable
// record for Swift's C++ interop. Leaked with the engine, by design.

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace oxo {
namespace sampler {

inline constexpr int kAnalyzerTapFrames = 16384; // power of two
inline constexpr double kAnalyzerArmSeconds = 0.5;

enum AnalyzerTapPoint : int {
    kAnalyzerTapIn = 0,  // before the EQ
    kAnalyzerTapOut = 1, // after the EQ
};

class AnalyzerTap {
public:
    void Prepare(double sampleRate) {
        mState->armFrames = (int)((sampleRate > 1000.0 ? sampleRate : 44100.0) * kAnalyzerArmSeconds);
    }

    // Audio thread, once per block: true while a reader keeps the tap armed.
    bool Active(int frames) {
        int left = mState->armedFrames.load(std::memory_order_relaxed);
        if (left <= 0) return false;
        mState->armedFrames.store(left - frames, std::memory_order_relaxed);
        return true;
    }

    // Audio thread: mono mix of one point.
    void Write(int point, const float *left, const float *right, int frames) {
        Ring &ring = mState->rings[point == kAnalyzerTapOut ? 1 : 0];
        int w = ring.write.load(std::memory_order_relaxed);
        for (int i = 0; i < frames; ++i) {
            ring.data[(std::size_t)w] = 0.5f * (left[i] + (right != nullptr ? right[i] : left[i]));
            w = (w + 1) & (kAnalyzerTapFrames - 1);
        }
        ring.write.store(w, std::memory_order_release);
    }

    // UI thread: the newest `frames` of one point, oldest first. Arms the
    // tap. Returns the frames written.
    int Read(int point, float *dest, int frames) {
        mState->armedFrames.store(mState->armFrames, std::memory_order_relaxed);
        if (dest == nullptr || frames <= 0) return 0;
        const Ring &ring = mState->rings[point == kAnalyzerTapOut ? 1 : 0];
        const int count = std::min(frames, kAnalyzerTapFrames);
        const int w = ring.write.load(std::memory_order_acquire);
        int r = (w - count) & (kAnalyzerTapFrames - 1);
        for (int i = 0; i < count; ++i) {
            dest[i] = ring.data[(std::size_t)r];
            r = (r + 1) & (kAnalyzerTapFrames - 1);
        }
        return count;
    }

private:
    struct Ring {
        float data[kAnalyzerTapFrames] = {};
        std::atomic<int> write{0};
    };
    struct State {
        Ring rings[2];
        std::atomic<int> armedFrames{0};
        int armFrames = 22050;
    };
    State *mState = new State();
};

} // namespace sampler
} // namespace oxo
