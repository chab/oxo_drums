#pragma once

// PAD PLAY MODE (the pads bar's keyboard toggle, session state): host keys
// on the selected track's channel play the SELECTED pad CHROMATICALLY (note
// 60 = the pad as tuned), one note at a time (the sequencer is monophonic
// per pad). Live REC writes what was played into the take's PITCH + OCTAVE
// lanes (DrumsDocument.hpp `RecordPlayedNote`). Kept apart from the
// document so the kernel can use it.

#include "../EngineCore/EngineCore.hpp"

namespace oxo {
namespace drums {

enum PadPlayMode : int {
    kPadPlayOff = 0,
    kPadPlayChromatic = 1,
};

inline int ClampPadPlayMode(int mode) {
    return mode == kPadPlayChromatic ? mode : kPadPlayOff;
}

inline constexpr int kPadPlayChromaticCenterNote = 60;
// What the PITCH + OCTAVE lanes reach (+-12 + 12 x +-3).
inline constexpr int kPadPlayMaxSemitones = 48;

// A key's semitones from 60, as the lanes can play it.
inline int ChromaticSemitones(int note) {
    return oxo::sampler::ClampInt(note - kPadPlayChromaticCenterNote, -kPadPlayMaxSemitones, kPadPlayMaxSemitones);
}

} // namespace drums
} // namespace oxo
