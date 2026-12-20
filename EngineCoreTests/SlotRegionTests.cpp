#include "TestFramework.hpp"

#include "../EngineCore/EngineCore.hpp"

using namespace oxo::sampler;

namespace {

SlotConfig MakeSlot(int length, int start, int end) {
    SlotConfig slot;
    slot.sampleLengthSmpl = length;
    slot.sampleStartSmpl = start;
    slot.sampleEndSmpl = end;
    return slot;
}

} // namespace

// ---------------------------------------------------------------------------
// Sanitize
// ---------------------------------------------------------------------------

OXO_TEST(SanitizeClampsUsablePortionIntoFile) {
    SlotConfig slot = MakeSlot(32000, -50, 50000);
    SanitizeSlotConfig(slot);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 0);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 32000);
}

OXO_TEST(SanitizeClampsPermilleAndKnobs) {
    SlotConfig slot = MakeSlot(1000, 0, 1000);
    slot.sampleStartPm = -5;
    slot.sampleEndPm = 2000;
    slot.sampleLoopPm = 1001;
    slot.loopCrossfadePerc = 150;
    slot.randomStartPerc = -1;
    slot.lfoPhaseMode = 99;
    slot.filterVelToEnv = 101;
    slot.velToLevel = -1;
    slot.octave = 7;
    slot.coarse = -100;
    slot.fine = 60;
    slot.channel = 0;
    slot.key = 200;
    slot.loopMode = 99;
    SanitizeSlotConfig(slot);
    OXO_EXPECT_EQ(slot.sampleStartPm, 0);
    OXO_EXPECT_EQ(slot.sampleEndPm, 1000);
    OXO_EXPECT_EQ(slot.sampleLoopPm, 1000);
    OXO_EXPECT_EQ(slot.loopCrossfadePerc, 100);
    OXO_EXPECT_EQ(slot.randomStartPerc, 0);
    OXO_EXPECT_EQ(slot.lfoPhaseMode, (int)kLfoPhaseModeTrig);
    OXO_EXPECT_EQ(slot.filterVelToEnv, 100);
    OXO_EXPECT_EQ(slot.velToLevel, 0);
    OXO_EXPECT_EQ(slot.octave, 2);
    OXO_EXPECT_EQ(slot.coarse, -12);
    OXO_EXPECT_EQ(slot.fine, 50);
    OXO_EXPECT_EQ(slot.channel, 1);
    OXO_EXPECT_EQ(slot.key, 127);
    OXO_EXPECT_EQ(slot.loopMode, (int)kLoopModeOff);
}

OXO_TEST(EmptySlotHasNoUsableAudio) {
    SlotConfig slot = MakeSlot(0, 0, 0);
    SanitizeSlotConfig(slot);
    OXO_EXPECT(!SlotHasUsableAudio(slot));
    OXO_EXPECT(SlotHasUsableAudio(MakeSlot(100, 0, 100)));
}

// ---------------------------------------------------------------------------
// Region translation (spec formulas)
// ---------------------------------------------------------------------------

OXO_TEST(RegionDefaultsCoverUsablePortion) {
    // example_slot.jsonc values: file 32000, usable [400 .. 30000]
    SlotConfig slot = MakeSlot(32000, 400, 30000);
    PlayRegion region = ResolvePlayRegion(slot);
    OXO_EXPECT_EQ(region.playStart, 400.0);
    OXO_EXPECT_EQ(region.playEnd, 30000.0);
    OXO_EXPECT_EQ(region.loopPoint, 400.0);
    OXO_EXPECT(!region.reverse);
}

OXO_TEST(RegionPermilleTranslation) {
    // preset.json slot 0: usable 15000, pm 209/916/563
    SlotConfig slot = MakeSlot(15000, 0, 15000);
    slot.sampleStartPm = 209;
    slot.sampleEndPm = 916;
    slot.sampleLoopPm = 563;
    PlayRegion region = ResolvePlayRegion(slot);
    OXO_EXPECT_EQ(region.playStart, 3135.0);  // round(0.209 * 15000)
    OXO_EXPECT_EQ(region.playEnd, 13740.0);   // round(0.916 * 15000)
    OXO_EXPECT_EQ(region.loopPoint, 8445.0);  // round(0.563 * 15000)
    OXO_EXPECT(!region.reverse);
}

OXO_TEST(RegionAppliesOffsetsAfterTranslation) {
    SlotConfig slot = MakeSlot(15000, 0, 15000);
    slot.sampleStartPm = 209;
    slot.sampleStartOffsetSmpl = 7;
    slot.sampleEndPm = 916;
    slot.sampleEndOffsetSmpl = -40;
    PlayRegion region = ResolvePlayRegion(slot);
    OXO_EXPECT_EQ(region.playStart, 3142.0);
    OXO_EXPECT_EQ(region.playEnd, 13700.0);
}

OXO_TEST(RegionClampsPositionsIntoUsablePortion) {
    SlotConfig slot = MakeSlot(32000, 400, 30000);
    slot.sampleStartOffsetSmpl = -100000; // way below usable start
    slot.sampleEndOffsetSmpl = 100000;    // way above usable end
    slot.sampleLoopOffsetSmpl = 100000;
    PlayRegion region = ResolvePlayRegion(slot);
    OXO_EXPECT_EQ(region.playStart, 400.0);
    OXO_EXPECT_EQ(region.playEnd, 30000.0);
    OXO_EXPECT_EQ(region.loopPoint, 30000.0);
}

OXO_TEST(RegionReverseWhenEndBeforeStart) {
    SlotConfig slot = MakeSlot(10000, 0, 10000);
    slot.sampleStartPm = 800;
    slot.sampleEndPm = 200;
    PlayRegion region = ResolvePlayRegion(slot);
    OXO_EXPECT_EQ(region.playStart, 8000.0);
    OXO_EXPECT_EQ(region.playEnd, 2000.0);
    OXO_EXPECT(region.reverse);
}

// ---------------------------------------------------------------------------
// Loop region
// ---------------------------------------------------------------------------

OXO_TEST(LoopRegionSpansEndAndLoopPointEitherOrder) {
    SlotConfig slot = MakeSlot(10000, 0, 10000);
    slot.loopMode = kLoopModeForward;
    slot.sampleEndPm = 800;
    slot.sampleLoopPm = 300;
    PlayRegion region = ResolvePlayRegion(slot);
    OXO_EXPECT_EQ(region.loopMin, 3000.0);
    OXO_EXPECT_EQ(region.loopMax, 8000.0);
    OXO_EXPECT(region.loopEnabled);

    // Loop point beyond play end (outside playable portion = feature).
    slot.sampleLoopPm = 950;
    region = ResolvePlayRegion(slot);
    OXO_EXPECT_EQ(region.loopMin, 8000.0);
    OXO_EXPECT_EQ(region.loopMax, 9500.0);
    OXO_EXPECT(region.loopEnabled);
}

OXO_TEST(OnlyEmptyLoopRegionDisablesLoop) {
    // No minimum loop length (user decision): micro-loops buzz, that is the
    // S612 party trick. Only an exactly empty region disables the loop.
    SlotConfig slot = MakeSlot(10000, 0, 10000);
    slot.loopMode = kLoopModeForward;
    slot.sampleEndPm = 500;
    slot.sampleLoopPm = 500; // loop region length 0
    PlayRegion region = ResolvePlayRegion(slot);
    OXO_EXPECT(!region.loopEnabled);

    slot.sampleLoopOffsetSmpl = 1; // a single sample is enough
    region = ResolvePlayRegion(slot);
    OXO_EXPECT(region.loopEnabled);
    OXO_EXPECT_EQ(region.loopMin, 5000.0);
    OXO_EXPECT_EQ(region.loopMax, 5001.0);
}

OXO_TEST(LoopModeOffNeverEnablesLoop) {
    SlotConfig slot = MakeSlot(10000, 0, 10000);
    slot.loopMode = kLoopModeOff;
    slot.sampleEndPm = 800;
    slot.sampleLoopPm = 300;
    PlayRegion region = ResolvePlayRegion(slot);
    OXO_EXPECT(!region.loopEnabled);
}

// ---------------------------------------------------------------------------
// Crossfade
// ---------------------------------------------------------------------------

OXO_TEST(CrossfadeFollowsSpecFormula) {
    // preset.json slot 5: pm 198/864/501, crossfade 32%
    SlotConfig slot = MakeSlot(15000, 0, 15000);
    slot.sampleStartPm = 198;
    slot.sampleEndPm = 864;
    slot.sampleLoopPm = 501;
    slot.loopMode = kLoopModeForward;
    slot.loopCrossfadePerc = 32;
    PlayRegion region = ResolvePlayRegion(slot);
    // playable_len = 12960 - 2970 = 9990; loop_region_len = 12960 - 7515 = 5445
    // crossfade = min(0.32 * 9990, 5445 / 2) = min(3196.8, 2722.5)
    OXO_EXPECT_NEAR(region.crossfadeSmpl, 2722.5, 1e-9);

    slot.loopCrossfadePerc = 10; // below the half-region clamp
    region = ResolvePlayRegion(slot);
    OXO_EXPECT_NEAR(region.crossfadeSmpl, 999.0, 1e-9);
}

OXO_TEST(CrossfadeClampedToMaterialOutsideTheLoop) {
    // Tap B blends material from OUTSIDE the loop region across the seam:
    // past the file's edges the reader holds a sample (~DC), which audibly
    // faded the loop out. At LOOP 0 there is no lead-in, but the file goes on
    // past the loop end: the blend moves to after the wrap, sized by what
    // follows. loop [0 .. 8000] of 10000: wanted min(0.5 * 8000, 4000) = 4000,
    // 2000 available after the loop.
    SlotConfig slot = MakeSlot(10000, 0, 10000);
    slot.loopMode = kLoopModeForward;
    slot.sampleEndPm = 800;
    slot.sampleLoopPm = 0;
    slot.loopCrossfadePerc = 50;
    PlayRegion region = ResolvePlayRegion(slot);
    OXO_EXPECT(region.crossfadeAfterSeam);
    OXO_EXPECT_EQ(region.crossfadeSmpl, 2000.0);

    // Some lead-in (500), less than the wanted fade AND less than what
    // follows the loop (2000): the after-seam side still wins.
    // loop [500 .. 8000], wanted min(0.5 * 7500, 7500 / 2) = 3750.
    slot.sampleLoopPm = 50;
    region = ResolvePlayRegion(slot);
    OXO_EXPECT(region.crossfadeAfterSeam);
    OXO_EXPECT_EQ(region.crossfadeSmpl, 2000.0);

    // More lead-in than lead-out, still short: shrink to the lead-in.
    // loop [3000 .. 8000], wanted min(0.5 * 5000, 2500) = 2500.
    slot.sampleLoopPm = 300;
    region = ResolvePlayRegion(slot);
    OXO_EXPECT(!region.crossfadeAfterSeam);
    OXO_EXPECT_NEAR(region.crossfadeSmpl, 2500.0, 1e-9); // fits: 3000 before

    // Plenty of lead-in: the spec formula is untouched.
    // loop [5000 .. 8000], wanted min(0.5 * 7500, 3000 / 2) = 1500.
    slot.sampleLoopPm = 500;
    region = ResolvePlayRegion(slot);
    OXO_EXPECT(!region.crossfadeAfterSeam);
    OXO_EXPECT_NEAR(region.crossfadeSmpl, 1500.0, 1e-9);
}

OXO_TEST(AlternateCrossfadeIsPerBoundary) {
    // ALT: one fade per turnaround, each clamped to the file beyond ITS
    // boundary; the forward seam fields stay untouched (0).
    // loop [500 .. 8000] of 10000, wanted min(0.5 * 7500, 3750) = 3750.
    SlotConfig slot = MakeSlot(10000, 0, 10000);
    slot.loopMode = kLoopModeAlternate;
    slot.sampleEndPm = 800;
    slot.sampleLoopPm = 50;
    slot.loopCrossfadePerc = 50;
    PlayRegion region = ResolvePlayRegion(slot);
    OXO_EXPECT_EQ(region.crossfadeSmpl, 0.0);
    OXO_EXPECT(!region.crossfadeAfterSeam);
    OXO_EXPECT_EQ(region.altCrossfadeAtMinSmpl, 500.0);  // 500 before the loop
    OXO_EXPECT_EQ(region.altCrossfadeAtMaxSmpl, 2000.0); // 2000 after it

    // Loop flush with the file start: nothing at loopMin, loopMax unchanged.
    slot.sampleLoopPm = 0;
    region = ResolvePlayRegion(slot);
    OXO_EXPECT_EQ(region.altCrossfadeAtMinSmpl, 0.0);
    OXO_EXPECT_EQ(region.altCrossfadeAtMaxSmpl, 2000.0);

    // FWD is not affected by the new fields.
    slot.loopMode = kLoopModeForward;
    region = ResolvePlayRegion(slot);
    OXO_EXPECT_EQ(region.altCrossfadeAtMinSmpl, 0.0);
    OXO_EXPECT_EQ(region.altCrossfadeAtMaxSmpl, 0.0);
    OXO_EXPECT(region.crossfadeAfterSeam);
    OXO_EXPECT_EQ(region.crossfadeSmpl, 2000.0);
}

OXO_TEST(CrossfadeNoMaterialOutsideTheLoopMeansNoCrossfade) {
    // The loop IS the whole file (a region dropped from a DAW): nothing to
    // blend with on either side.
    SlotConfig slot = MakeSlot(10000, 0, 10000);
    slot.loopMode = kLoopModeForward;
    slot.sampleLoopPm = 0;
    slot.loopCrossfadePerc = 50;
    PlayRegion region = ResolvePlayRegion(slot);
    OXO_EXPECT_EQ(region.crossfadeSmpl, 0.0);
}

OXO_TEST(CrossfadeClampedToLeadInMaterialReverse) {
    // Reverse playback wraps at loopMin, so the lead-in material sits AFTER
    // loopMax; reading past the file end freezes the LAST sample instead.
    // Here the lead-in (1000 after loopMax) is short but the lead-out (2000
    // before loopMin) is longer: after-seam blend, sized 2000.
    SlotConfig slot = MakeSlot(10000, 0, 10000);
    slot.loopMode = kLoopModeForward;
    slot.sampleStartPm = 800;
    slot.sampleEndPm = 200;
    slot.sampleLoopPm = 900; // loop [2000 .. 9000], only 1000 after loopMax
    slot.loopCrossfadePerc = 50; // wants min(0.5 * 6000, 7000 / 2) = 3000
    PlayRegion region = ResolvePlayRegion(slot);
    OXO_EXPECT(region.reverse);
    OXO_EXPECT(region.crossfadeAfterSeam);
    OXO_EXPECT_EQ(region.crossfadeSmpl, 2000.0);

    // Loop flush with the file start: only the lead-in after loopMax exists.
    slot.sampleEndPm = 0; // loop [0 .. 9000], 1000 after
    region = ResolvePlayRegion(slot);
    OXO_EXPECT(!region.crossfadeAfterSeam);
    OXO_EXPECT_EQ(region.crossfadeSmpl, 1000.0);
}

OXO_TEST(CrossfadeZeroWhenLoopDisabled) {
    SlotConfig slot = MakeSlot(10000, 0, 10000);
    slot.loopMode = kLoopModeOff;
    slot.loopCrossfadePerc = 50;
    PlayRegion region = ResolvePlayRegion(slot);
    OXO_EXPECT_EQ(region.crossfadeSmpl, 0.0);
}

// ---------------------------------------------------------------------------
// Random start
// ---------------------------------------------------------------------------

OXO_TEST(RandomStartShiftsTowardPlayEnd) {
    SlotConfig slot = MakeSlot(10000, 0, 10000);
    slot.sampleStartPm = 200;
    slot.sampleEndPm = 800;
    PlayRegion region = ResolvePlayRegion(slot);
    OXO_EXPECT_EQ(RandomizedStart(region, 0, 0.5), 2000.0);
    OXO_EXPECT_EQ(RandomizedStart(region, 50, 0.0), 2000.0);
    // start + 1.0 * 0.5 * (8000 - 2000)
    OXO_EXPECT_EQ(RandomizedStart(region, 50, 1.0), 5000.0);
    OXO_EXPECT_EQ(RandomizedStart(region, 100, 1.0), 8000.0);
}

OXO_TEST(RandomStartWorksInReverse) {
    SlotConfig slot = MakeSlot(10000, 0, 10000);
    slot.sampleStartPm = 800;
    slot.sampleEndPm = 200;
    PlayRegion region = ResolvePlayRegion(slot);
    // Signed delta shifts DOWN toward play_end.
    OXO_EXPECT_EQ(RandomizedStart(region, 50, 1.0), 5000.0);
}

// ---------------------------------------------------------------------------
// Pitch
// ---------------------------------------------------------------------------

OXO_TEST(PitchRatioFollowsTuningKnobs) {
    SlotConfig slot;
    slot.rootKey = 60;
    OXO_EXPECT_NEAR(PitchRatioForNote(slot, 60), 1.0, 1e-12);
    OXO_EXPECT_NEAR(PitchRatioForNote(slot, 72), 2.0, 1e-12);
    OXO_EXPECT_NEAR(PitchRatioForNote(slot, 48), 0.5, 1e-12);

    slot.octave = 1;
    OXO_EXPECT_NEAR(PitchRatioForNote(slot, 60), 2.0, 1e-12);
    slot.octave = 0;
    slot.coarse = 7; // fifth up
    OXO_EXPECT_NEAR(PitchRatioForNote(slot, 60), std::pow(2.0, 7.0 / 12.0), 1e-12);
    slot.coarse = 0;
    slot.fine = 50;
    OXO_EXPECT_NEAR(PitchRatioForNote(slot, 60), std::pow(2.0, 0.5 / 12.0), 1e-12);
}

OXO_TEST(PitchRatioSinglePlaysNote60AgainstRootKey) {
    SlotConfig slot;
    slot.key = 36;
    slot.rootKey = 60; // default root: the pad's key = original pitch
    OXO_EXPECT_NEAR(PitchRatioForNote(slot, 36, kVoiceModeSingle), 1.0, 1e-12);
    // key + 12 (the PITCH lane) = an octave up.
    OXO_EXPECT_NEAR(PitchRatioForNote(slot, 48, kVoiceModeSingle), 2.0, 1e-12);
    // ROOT applies: the hit plays note 60, root 48 = an octave up.
    slot.rootKey = 48;
    OXO_EXPECT_NEAR(PitchRatioForNote(slot, 36, kVoiceModeSingle), 2.0, 1e-12);
    // A 2048-frame wavetable (root ~17) lands 43 semitones up.
    slot.rootKey = 17;
    OXO_EXPECT_NEAR(PitchRatioForNote(slot, 36, kVoiceModeSingle), std::pow(2.0, 43.0 / 12.0), 1e-12);
    OXO_EXPECT_EQ(PlayedNoteForVoice(slot, 36 + 5, kVoiceModeSingle), 65);
    OXO_EXPECT_EQ(PlayedNoteForVoice(slot, 41, kVoiceModeMulti), 41);
    slot.key = 60;
    slot.rootKey = 60;
    // Octave/coarse/fine still apply in SINGLE.
    slot.octave = 1;
    slot.coarse = 7;
    slot.fine = 50;
    OXO_EXPECT_NEAR(PitchRatioForNote(slot, 60, kVoiceModeSingle),
                    std::pow(2.0, (12.0 + 7.0 + 0.5) / 12.0), 1e-12);
}

// ---------------------------------------------------------------------------
// Mute / solo
// ---------------------------------------------------------------------------

OXO_TEST(SoloWinsOverMute) {
    EngineConfig config;
    OXO_EXPECT(SlotAudible(config, 0));
    config.slots[0].mute = true;
    OXO_EXPECT(!SlotAudible(config, 0));

    config.slots[0].solo = true;
    OXO_EXPECT(SlotAudible(config, 0)); // soloed AND muted: solo wins
}
