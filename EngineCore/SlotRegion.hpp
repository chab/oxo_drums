#pragma once

// Permille -> absolute sample position translation for one slot, following
// the TRANSLATION / INVARIANTS / LOOP REGION sections of example_slot.jsonc.
// Pure functions over SlotConfig; all results are absolute positions in the
// sample FILE, as doubles (voices step with fractional increments).

#include <algorithm>
#include <cmath>

#include "SamplerTypes.hpp"

namespace oxo {
namespace sampler {

struct PlayRegion {
    double playStart = 0.0; // first sample of the playable portion
    double playEnd = 0.0;   // end boundary (exclusive going forward)
    double loopPoint = 0.0;
    bool reverse = false;     // playEnd < playStart
    bool loopEnabled = false; // loopMode != off AND loop region non-empty
    double loopMin = 0.0;     // loop region = [min(loopPoint, playEnd) ..
    double loopMax = 0.0;     //                max(loopPoint, playEnd)]
    double crossfadeSmpl = 0.0;
    // Where the seam blend happens (see ResolvePlayRegion): false = the last
    // crossfadeSmpl of the loop fade INTO the material that leads into the
    // loop start (before loopMin going forward); true = after the wrap, the
    // first crossfadeSmpl of the loop fade OUT OF the material that follows
    // the loop end (after loopMax going forward). Same seam, other side.
    bool crossfadeAfterSeam = false;
    // ALTERNATE loop: the X-FADE rounds each TURNAROUND instead (no seam to
    // hide, but the reflection is a cusp — the slope flips sign). Each
    // boundary blends against the file material just beyond it, so each has
    // its own length, clamped to what the file holds there; 0 = no blend at
    // that end. crossfadeSmpl stays 0 in this mode.
    double altCrossfadeAtMinSmpl = 0.0;
    double altCrossfadeAtMaxSmpl = 0.0;
};

namespace detail {

// play_x = sample_start + round(pm / 1000 * usable_len) + offset,
// clamped into the usable portion.
inline double TranslatePosition(const SlotConfig &slot, int pm, int offsetSmpl) {
    const double usableLen = (double)(slot.sampleEndSmpl - slot.sampleStartSmpl);
    double position = (double)slot.sampleStartSmpl +
                      std::round((double)pm / 1000.0 * usableLen) +
                      (double)offsetSmpl;
    return std::clamp(position, (double)slot.sampleStartSmpl, (double)slot.sampleEndSmpl);
}

} // namespace detail

// Assumes a sanitized config (SanitizeSlotConfig) with usable audio
// (SlotHasUsableAudio).
inline PlayRegion ResolvePlayRegion(const SlotConfig &slot) {
    PlayRegion region;
    region.playStart = detail::TranslatePosition(slot, slot.sampleStartPm, slot.sampleStartOffsetSmpl);
    region.playEnd = detail::TranslatePosition(slot, slot.sampleEndPm, slot.sampleEndOffsetSmpl);
    region.loopPoint = detail::TranslatePosition(slot, slot.sampleLoopPm, slot.sampleLoopOffsetSmpl);

    region.reverse = region.playEnd < region.playStart;

    region.loopMin = std::min(region.loopPoint, region.playEnd);
    region.loopMax = std::max(region.loopPoint, region.playEnd);
    const double loopLen = region.loopMax - region.loopMin;
    // No minimum loop length (user decision, deviates from the spec's EDGE
    // CASE): micro-loops buzz up to Nyquist, the S612 party trick. Only an
    // exactly empty region disables the loop (the playhead parks there).
    region.loopEnabled = (slot.loopMode != kLoopModeOff) && (loopLen > 0.0);

    // crossfade_smpl = min(perc/100 * playable_len, loop_region_len / 2)
    if (region.loopEnabled && slot.loopCrossfadePerc > 0 && slot.loopMode == kLoopModeAlternate) {
        // ALT: one blend per turnaround, each fed by the material beyond its
        // own boundary (see PlayRegion). loopLen / 2 keeps the two windows
        // from overlapping.
        const double playableLen = std::fabs(region.playEnd - region.playStart);
        const double wanted = std::min((double)slot.loopCrossfadePerc / 100.0 * playableLen,
                                       loopLen / 2.0);
        region.altCrossfadeAtMinSmpl = std::min(wanted, std::max(region.loopMin, 0.0));
        region.altCrossfadeAtMaxSmpl =
            std::min(wanted, std::max((double)slot.sampleLengthSmpl - region.loopMax, 0.0));
    } else if (region.loopEnabled && slot.loopCrossfadePerc > 0) {
        const double playableLen = std::fabs(region.playEnd - region.playStart);
        region.crossfadeSmpl = std::min((double)slot.loopCrossfadePerc / 100.0 * playableLen,
                                        loopLen / 2.0);
        // The crossfade tap blends audio from OUTSIDE the loop region across
        // the seam, and only audio that exists in the FILE: past its edges the
        // reader holds the first/last sample (~DC), which audibly faded the
        // loop out. Two places qualify — the material leading INTO the loop
        // start (before loopMin going forward: blended before the seam) and
        // the material following the loop end (after loopMax: blended after
        // the wrap). A loop cut flush with the file start (a DAW region, a
        // TRIMmed take, LOOP 0) has no lead-in at all, so the side with the
        // most material wins; the lead-in is preferred on a tie. Trimmed-away
        // file audio outside the usable portion still counts — it is real,
        // contiguous material.
        const double beforeLoop = std::max(region.loopMin, 0.0);
        const double afterLoop = std::max((double)slot.sampleLengthSmpl - region.loopMax, 0.0);
        const double leadIn = region.reverse ? afterLoop : beforeLoop;
        const double leadOut = region.reverse ? beforeLoop : afterLoop;
        if (leadIn < region.crossfadeSmpl && leadOut > leadIn) {
            region.crossfadeAfterSeam = true;
            region.crossfadeSmpl = std::min(region.crossfadeSmpl, leadOut);
        } else {
            region.crossfadeSmpl = std::min(region.crossfadeSmpl, leadIn);
        }
    }
    return region;
}

// actual_start = play_start + rand01 * perc/100 * (play_end - play_start).
// The signed delta always shifts toward play_end, so it also works in
// reverse; loopPoint and playEnd are NOT affected.
inline double RandomizedStart(const PlayRegion &region, int randomStartPerc, double rand01) {
    if (randomStartPerc <= 0) return region.playStart;
    const double perc = (double)ClampInt(randomStartPerc, 0, 100) / 100.0;
    const double r = std::clamp(rand01, 0.0, 1.0);
    return region.playStart + r * perc * (region.playEnd - region.playStart);
}

} // namespace sampler
} // namespace oxo
