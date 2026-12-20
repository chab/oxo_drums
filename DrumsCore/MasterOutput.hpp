#pragma once

// MASTER OUTPUT (the top bar's master knob, preset `master_output_db`): the
// fader on the MASTER bus only, after every pad / track (the individual outs
// leave at slot level). Kept apart from the document so the kernel can use it.
//
// Default -6 dB: 64 pads sum at unity with no headroom, normalized drum hits
// landing on one step go over 0 dBFS; -6 leaves room for a few. It is the
// knob's centre (double-click) and a fresh preset's value.
//
// TRANSPARENCY: 0 dB = gain 1, skipped (the source comes out bit for bit);
// -6 dB = EXACTLY 0.5 (-6.02 dB): a float times 0.5 rounds nothing, so the
// default is a lossless half (+6.02 dB downstream gives the source back).
// Every other step is 10^(dB / 20).

#include <cmath>

#include "../EngineCore/EngineCore.hpp"

namespace oxo {
namespace drums {

inline constexpr int kMasterOutputDbMin = -48;
inline constexpr int kMasterOutputDbMax = 12;
inline constexpr int kDefaultMasterOutputDb = -6;

inline float MasterOutputGain(int db) {
    db = oxo::sampler::ClampInt(db, kMasterOutputDbMin, kMasterOutputDbMax);
    struct Table {
        float gain[kMasterOutputDbMax - kMasterOutputDbMin + 1];
        Table() {
            for (int d = kMasterOutputDbMin; d <= kMasterOutputDbMax; ++d) {
                float g = (d == 0) ? 1.0f
                    : (d == kDefaultMasterOutputDb ? 0.5f : (float)std::pow(10.0, (double)d / 20.0));
                gain[d - kMasterOutputDbMin] = g;
            }
        }
    };
    static const Table table;
    return table.gain[db - kMasterOutputDbMin];
}

// `right` may equal `left` (a mono bus: one pointer, scaled once).
inline void ApplyMasterOutputGain(float *left, float *right, int frames, int db) {
    const float gain = MasterOutputGain(db);
    if (gain == 1.0f || left == nullptr) return;
    for (int frame = 0; frame < frames; ++frame) left[frame] *= gain;
    if (right == nullptr || right == left) return;
    for (int frame = 0; frame < frames; ++frame) right[frame] *= gain;
}

} // namespace drums
} // namespace oxo
