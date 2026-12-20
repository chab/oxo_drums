#include "TestFramework.hpp"

#include <cmath>

#include "../EngineCore/EngineCore.hpp"

using namespace oxo::sampler;

namespace {

// Regions are built by hand (not via ResolvePlayRegion) for direct control
// over loopEnabled: the playhead itself only honors region.loopEnabled.
PlayRegion MakeRegion(double start, double end, double loopPoint, bool loopEnabled,
                      double crossfade = 0.0) {
    PlayRegion region;
    region.playStart = start;
    region.playEnd = end;
    region.loopPoint = loopPoint;
    region.reverse = end < start;
    region.loopMin = loopPoint < end ? loopPoint : end;
    region.loopMax = loopPoint < end ? end : loopPoint;
    region.loopEnabled = loopEnabled;
    region.crossfadeSmpl = crossfade;
    return region;
}

// Equal-power crossfade, halfway: cos(pi/4) == sin(pi/4).
constexpr double kEqualPowerMid = 0.70710678118654752;

} // namespace

// ---------------------------------------------------------------------------
// One-shot
// ---------------------------------------------------------------------------

OXO_TEST(OneShotForwardPlaysStartToEndExclusive) {
    PlayRegion region = MakeRegion(0.0, 10.0, 0.0, false);
    VoicePlayhead head;
    head.Start(region, kLoopModeOff, 1.0, region.playStart);
    for (int i = 0; i < 10; ++i) {
        OXO_EXPECT(head.Active());
        OXO_EXPECT_EQ(head.Position(), (double)i);
        head.Advance();
    }
    OXO_EXPECT(!head.Active());
}

OXO_TEST(OneShotReversePlaysStartDownToEnd) {
    PlayRegion region = MakeRegion(10.0, 2.0, 0.0, false);
    VoicePlayhead head;
    head.Start(region, kLoopModeOff, 1.0, region.playStart);
    for (int i = 10; i > 2; --i) {
        OXO_EXPECT(head.Active());
        OXO_EXPECT_EQ(head.Position(), (double)i);
        head.Advance();
    }
    OXO_EXPECT(!head.Active()); // playEnd itself excluded
}

OXO_TEST(OneShotFractionalIncrementEndsPastBoundary) {
    PlayRegion region = MakeRegion(0.0, 4.0, 0.0, false);
    VoicePlayhead head;
    head.Start(region, kLoopModeOff, 1.5, region.playStart);
    // 0, 1.5, 3 then 4.5 crosses the end
    OXO_EXPECT_EQ(head.Position(), 0.0);
    head.Advance();
    OXO_EXPECT_EQ(head.Position(), 1.5);
    head.Advance();
    OXO_EXPECT_EQ(head.Position(), 3.0);
    head.Advance();
    OXO_EXPECT(!head.Active());
}

OXO_TEST(DegeneratePlayableIsSilentOneShot) {
    PlayRegion region = MakeRegion(5.0, 5.0, 0.0, false);
    VoicePlayhead head;
    head.Start(region, kLoopModeOff, 1.0, region.playStart);
    OXO_EXPECT(!head.Active());
}

// ---------------------------------------------------------------------------
// Forward loop
// ---------------------------------------------------------------------------

OXO_TEST(ForwardLoopWrapsAtPlayEnd) {
    // loop region [4 .. 10), initial pass 0..9
    PlayRegion region = MakeRegion(0.0, 10.0, 4.0, true);
    VoicePlayhead head;
    head.Start(region, kLoopModeForward, 1.0, region.playStart);
    const double expected[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 4, 5, 6, 7, 8, 9, 4};
    for (double position : expected) {
        OXO_EXPECT(head.Active());
        OXO_EXPECT_EQ(head.Position(), position);
        head.Advance();
    }
}

OXO_TEST(ForwardLoopWrapCarriesOvershoot) {
    PlayRegion region = MakeRegion(0.0, 10.0, 4.0, true);
    VoicePlayhead head;
    head.Start(region, kLoopModeForward, 3.0, region.playStart);
    // 0, 3, 6, 9, 12 -> wrap: 4 + (12 - 10) = 6
    head.Advance();
    head.Advance();
    head.Advance();
    OXO_EXPECT_EQ(head.Position(), 9.0);
    head.Advance();
    OXO_EXPECT_EQ(head.Position(), 6.0);
}

OXO_TEST(ForwardLoopWithLoopPointBeyondPlayEnd) {
    // loop region [10 .. 16): pass 0..9, then cycle 10..15
    PlayRegion region = MakeRegion(0.0, 10.0, 16.0, true);
    VoicePlayhead head;
    head.Start(region, kLoopModeForward, 2.0, region.playStart);
    const double expected[] = {0, 2, 4, 6, 8, 10, 12, 14, 10, 12, 14, 10};
    for (double position : expected) {
        OXO_EXPECT(head.Active());
        OXO_EXPECT_EQ(head.Position(), position);
        head.Advance();
    }
}

OXO_TEST(ReverseLoopCyclesDownward) {
    // reverse: 10 down to 2, loop region [2 .. 7]
    PlayRegion region = MakeRegion(10.0, 2.0, 7.0, true);
    VoicePlayhead head;
    head.Start(region, kLoopModeForward, 1.0, region.playStart);
    const double expected[] = {10, 9, 8, 7, 6, 5, 4, 3, 7, 6, 5, 4, 3, 7};
    for (double position : expected) {
        OXO_EXPECT(head.Active());
        OXO_EXPECT_EQ(head.Position(), position);
        head.Advance();
    }
}

OXO_TEST(LoopDisabledFallsBackToOneShot) {
    PlayRegion region = MakeRegion(0.0, 10.0, 4.0, false); // e.g. tiny region
    VoicePlayhead head;
    head.Start(region, kLoopModeForward, 1.0, region.playStart);
    for (int i = 0; i < 10; ++i) {
        OXO_EXPECT(head.Active());
        head.Advance();
    }
    OXO_EXPECT(!head.Active());
}

OXO_TEST(DegeneratePlayableEntersLoopDirectly) {
    // playStart == playEnd but a valid loop region exists (happy accident).
    PlayRegion region = MakeRegion(5.0, 5.0, 9.0, true);
    VoicePlayhead head;
    head.Start(region, kLoopModeForward, 1.0, region.playStart);
    const double expected[] = {5, 6, 7, 8, 5, 6};
    for (double position : expected) {
        OXO_EXPECT(head.Active());
        OXO_EXPECT_EQ(head.Position(), position);
        head.Advance();
    }
}

// ---------------------------------------------------------------------------
// Alternate loop
// ---------------------------------------------------------------------------

OXO_TEST(AlternateLoopPingPongs) {
    // loop region [4 .. 10]: bounce at both edges
    PlayRegion region = MakeRegion(0.0, 10.0, 4.0, true);
    VoicePlayhead head;
    head.Start(region, kLoopModeAlternate, 3.0, region.playStart);
    // 0, 3, 6, 9, 12 -> reflect at 10: 10 - 2 = 8, direction now down
    // 8, 5, 2 -> reflect at 4: 4 + 2 = 6, direction up
    const double expected[] = {0, 3, 6, 9, 8, 5, 6, 9};
    for (double position : expected) {
        OXO_EXPECT(head.Active());
        OXO_EXPECT_EQ(head.Position(), position);
        head.Advance();
    }
}

OXO_TEST(AlternateLoopExactBoundaryLanding) {
    PlayRegion region = MakeRegion(0.0, 10.0, 6.0, true);
    VoicePlayhead head;
    head.Start(region, kLoopModeAlternate, 2.0, region.playStart);
    // 0,2,4,6,8,10 -> landing exactly on loopMax keeps position, flips there
    const double expected[] = {0, 2, 4, 6, 8, 10, 8, 6, 8, 10};
    for (double position : expected) {
        OXO_EXPECT(head.Active());
        OXO_EXPECT_EQ(head.Position(), position);
        head.Advance();
    }
}

// ---------------------------------------------------------------------------
// Crossfade taps
// ---------------------------------------------------------------------------

OXO_TEST(CrossfadeTapsRampNearForwardLoopSeam) {
    // loop region [10 .. 20), crossfade 4
    PlayRegion region = MakeRegion(0.0, 20.0, 10.0, true, 4.0);
    VoicePlayhead head;
    head.Start(region, kLoopModeForward, 1.0, 15.0);
    head.Advance(); // 16: distToSeam 4 -> no fade yet
    PlayheadTaps taps = head.Taps();
    OXO_EXPECT(!taps.hasB);

    // Enter loop phase by walking over the seam once.
    for (int i = 0; i < 4; ++i) head.Advance(); // 17,18,19 then wrap to 10
    OXO_EXPECT_EQ(head.Position(), 10.0);

    // Walk to 18: distToSeam = 2 -> fade = 0.5, equal power (both 1/sqrt2)
    for (int i = 0; i < 8; ++i) head.Advance();
    OXO_EXPECT_EQ(head.Position(), 18.0);
    taps = head.Taps();
    OXO_EXPECT(taps.hasB);
    OXO_EXPECT_NEAR(taps.gainA, kEqualPowerMid, 1e-12);
    OXO_EXPECT_NEAR(taps.gainB, kEqualPowerMid, 1e-12);
    OXO_EXPECT_NEAR(taps.gainA * taps.gainA + taps.gainB * taps.gainB, 1.0, 1e-12);
    OXO_EXPECT_EQ(taps.posB, 8.0); // posA - loop length (may sit outside region)

    // 19: distToSeam = 1 -> fade 0.75, tap B louder, power still 1
    head.Advance();
    taps = head.Taps();
    OXO_EXPECT(taps.gainB > taps.gainA);
    OXO_EXPECT_NEAR(taps.gainA, std::cos(0.75 * M_PI_2), 1e-12);
    OXO_EXPECT_NEAR(taps.gainA * taps.gainA + taps.gainB * taps.gainB, 1.0, 1e-12);
}

OXO_TEST(CrossfadeTapsApplyBeforeFirstWrap) {
    // loop region [10 .. 20), crossfade 4, still in initial phase.
    PlayRegion region = MakeRegion(0.0, 20.0, 10.0, true, 4.0);
    VoicePlayhead head;
    head.Start(region, kLoopModeForward, 1.0, 18.0);
    PlayheadTaps taps = head.Taps();
    OXO_EXPECT(taps.hasB);
    OXO_EXPECT_NEAR(taps.gainA, kEqualPowerMid, 1e-12);
    OXO_EXPECT_NEAR(taps.gainB, kEqualPowerMid, 1e-12);
    OXO_EXPECT_EQ(taps.posB, 8.0);
}

// A loop cut flush with the file start has nothing before loopMin: the
// blend moves to the other side of the seam — after the wrap, the first
// crossfadeSmpl of the loop fade in while the material PAST the loop end
// (tap B, one loop length ahead) fades out. Continuous at the wrap: tap B
// starts at loopMax + 0, exactly where tap A was heading.
OXO_TEST(CrossfadeAfterSeamBlendsLoopStartWithLoopTail) {
    // loop region [0 .. 10), crossfade 4, file continues past 10.
    PlayRegion region = MakeRegion(0.0, 10.0, 0.0, true, 4.0);
    region.crossfadeAfterSeam = true;
    VoicePlayhead head;
    head.Start(region, kLoopModeForward, 1.0, 0.0);
    // First pass: no blend anywhere, neither at the start nor near the seam.
    OXO_EXPECT(!head.Taps().hasB);
    for (int i = 0; i < 9; ++i) head.Advance();
    OXO_EXPECT_EQ(head.Position(), 9.0);
    OXO_EXPECT(!head.Taps().hasB);

    head.Advance(); // wraps to 0: tap B = 10 at full gain, tap A silent
    OXO_EXPECT_EQ(head.Position(), 0.0);
    PlayheadTaps taps = head.Taps();
    OXO_EXPECT(taps.hasB);
    OXO_EXPECT_NEAR(taps.gainA, 0.0, 1e-12);
    OXO_EXPECT_NEAR(taps.gainB, 1.0, 1e-12);
    OXO_EXPECT_EQ(taps.posB, 10.0);

    head.Advance();
    head.Advance(); // 2: halfway
    taps = head.Taps();
    OXO_EXPECT_NEAR(taps.gainA, kEqualPowerMid, 1e-12);
    OXO_EXPECT_NEAR(taps.gainB, kEqualPowerMid, 1e-12);
    OXO_EXPECT_EQ(taps.posB, 12.0);

    head.Advance();
    head.Advance(); // 4: blend over
    OXO_EXPECT(!head.Taps().hasB);
    OXO_EXPECT_EQ(head.Taps().gainA, 1.0);
}

// ALTERNATE: the X-FADE rounds the turnaround. Approaching loopMax the
// playhead (incoming path) fades toward its mirror beyond the boundary,
// phi 0 -> pi/4; after the bounce the playhead IS the reflected path and
// fades back in, pi/4 -> pi/2. Continuous at the bounce (both taps at E,
// both 0.707) and the mirror tap always sits at 2E - posA.
OXO_TEST(AlternateCrossfadeRoundsTheTurnaround) {
    // loop [10 .. 20], playEnd = 20 = loopMax, fade 4 at both ends.
    PlayRegion region = MakeRegion(0.0, 20.0, 10.0, true, 0.0);
    region.altCrossfadeAtMinSmpl = 4.0;
    region.altCrossfadeAtMaxSmpl = 4.0;
    VoicePlayhead head;
    head.Start(region, kLoopModeAlternate, 1.0, 12.0);
    // First pass, middle of the loop: nothing.
    OXO_EXPECT(!head.Taps().hasB);
    for (int i = 0; i < 4; ++i) head.Advance(); // 16: window edge, all A
    OXO_EXPECT_EQ(head.Position(), 16.0);
    OXO_EXPECT(!head.Taps().hasB);
    head.Advance(); // 17: dist 3 -> phi = pi/16
    PlayheadTaps taps = head.Taps();
    OXO_EXPECT(taps.hasB);
    OXO_EXPECT_NEAR(taps.gainA, std::cos(M_PI / 16.0), 1e-12);
    OXO_EXPECT_NEAR(taps.gainB, std::sin(M_PI / 16.0), 1e-12);
    OXO_EXPECT_EQ(taps.posB, 23.0); // mirror of 17 about 20
    head.Advance();
    head.Advance();
    head.Advance(); // 20 = playEnd: enters the loop, reflects (20 is not > 20)
    OXO_EXPECT_EQ(head.Position(), 20.0);
    taps = head.Taps();
    OXO_EXPECT_NEAR(taps.gainA, kEqualPowerMid, 1e-12);
    OXO_EXPECT_NEAR(taps.gainB, kEqualPowerMid, 1e-12);
    OXO_EXPECT_EQ(taps.posB, 20.0);
    head.Advance(); // 21 -> reflected to 19, heading down: leaving loopMax
    OXO_EXPECT_EQ(head.Position(), 19.0);
    taps = head.Taps();
    OXO_EXPECT(taps.hasB);
    OXO_EXPECT_NEAR(taps.gainA, std::sin(M_PI / 4.0 * 1.25), 1e-12); // rising back
    OXO_EXPECT_NEAR(taps.gainB, std::cos(M_PI / 4.0 * 1.25), 1e-12);
    OXO_EXPECT_EQ(taps.posB, 21.0);
    for (int i = 0; i < 3; ++i) head.Advance(); // 16: window over
    OXO_EXPECT_EQ(head.Position(), 16.0);
    OXO_EXPECT(!head.Taps().hasB);
    OXO_EXPECT_EQ(head.Taps().gainA, 1.0);
    // Down to loopMin: same story mirrored about 10.
    for (int i = 0; i < 3; ++i) head.Advance(); // 13
    taps = head.Taps();
    OXO_EXPECT(taps.hasB);
    OXO_EXPECT_NEAR(taps.gainA, std::cos(M_PI / 16.0), 1e-12);
    OXO_EXPECT_EQ(taps.posB, 7.0);
    for (int i = 0; i < 4; ++i) head.Advance(); // 9 -> reflected to 11, heading up
    OXO_EXPECT_EQ(head.Position(), 11.0);
    taps = head.Taps();
    OXO_EXPECT_NEAR(taps.gainA, std::sin(M_PI / 4.0 * 1.25), 1e-12);
    OXO_EXPECT_EQ(taps.posB, 9.0);
    // Equal power everywhere in the window.
    OXO_EXPECT_NEAR(taps.gainA * taps.gainA + taps.gainB * taps.gainB, 1.0, 1e-12);
}

OXO_TEST(AlternateCrossfadeSkipsABoundaryWithoutMaterial) {
    // Loop flush with the file start: no blend at loopMin, still one at loopMax.
    PlayRegion region = MakeRegion(0.0, 10.0, 0.0, true, 0.0);
    region.altCrossfadeAtMinSmpl = 0.0;
    region.altCrossfadeAtMaxSmpl = 3.0;
    VoicePlayhead head;
    head.Start(region, kLoopModeAlternate, 1.0, 8.0);
    OXO_EXPECT(head.Taps().hasB); // approaching 10
    for (int i = 0; i < 9; ++i) head.Advance(); // 9, 10, bounce, 9 ... 3
    OXO_EXPECT_EQ(head.Position(), 3.0);
    OXO_EXPECT(!head.Taps().hasB);
    head.Advance();
    head.Advance(); // 1: approaching loopMin with no fade there
    OXO_EXPECT_EQ(head.Position(), 1.0);
    OXO_EXPECT(!head.Taps().hasB);
    head.Advance();
    head.Advance(); // 0 -> -1 reflected to 1, heading up: nothing either
    OXO_EXPECT_EQ(head.Position(), 1.0);
    OXO_EXPECT(!head.Taps().hasB);
}

OXO_TEST(AlternateCrossfadeFirstPassIgnoresTheFarBoundary) {
    // Forward first pass with loopPoint PAST playEnd: the loop is entered at
    // playEnd = loopMin without a bounce, so no blend on the way in there.
    PlayRegion region = MakeRegion(0.0, 10.0, 20.0, true, 0.0);
    region.altCrossfadeAtMinSmpl = 4.0;
    region.altCrossfadeAtMaxSmpl = 4.0;
    VoicePlayhead head;
    head.Start(region, kLoopModeAlternate, 1.0, 7.0);
    OXO_EXPECT(!head.Taps().hasB);
    for (int i = 0; i < 4; ++i) head.Advance(); // 11: in the loop, leaving loopMin
    OXO_EXPECT_EQ(head.Position(), 11.0);
    OXO_EXPECT(head.Taps().hasB);
}

OXO_TEST(NoCrossfadeTapsWithoutCrossfade) {
    PlayRegion region = MakeRegion(0.0, 20.0, 10.0, true, 0.0);
    VoicePlayhead head;
    head.Start(region, kLoopModeForward, 1.0, 19.0);
    head.Advance(); // wraps into loop phase
    PlayheadTaps taps = head.Taps();
    OXO_EXPECT(!taps.hasB);
    OXO_EXPECT_EQ(taps.gainA, 1.0);
}

OXO_TEST(CrossfadeTapsInReverseLoop) {
    // reverse: seam is loopMin, companion tap ahead by loop length
    PlayRegion region = MakeRegion(20.0, 2.0, 12.0, true, 4.0);
    VoicePlayhead head;
    head.Start(region, kLoopModeForward, 1.0, region.playStart);
    // walk 20 -> 2 (18 steps), wrap to 12... walk down to 4
    for (int i = 0; i < 18 + 8; ++i) head.Advance();
    OXO_EXPECT_EQ(head.Position(), 4.0);
    PlayheadTaps taps = head.Taps();
    OXO_EXPECT(taps.hasB);
    OXO_EXPECT_NEAR(taps.gainB, kEqualPowerMid, 1e-12); // distToSeam = 2 of 4
    OXO_EXPECT_EQ(taps.posB, 14.0);                     // posA + loop length
}

// ---------------------------------------------------------------------------
// Live SetRegion (slider edits on a ringing voice)
// ---------------------------------------------------------------------------

OXO_TEST(LiveEndShortensOneShot) {
    VoicePlayhead head;
    head.Start(MakeRegion(0.0, 20.0, 0.0, false), kLoopModeOff, 1.0, 0.0);
    for (int i = 0; i < 5; ++i) head.Advance(); // pos 5

    head.SetRegion(MakeRegion(0.0, 8.0, 0.0, false), kLoopModeOff);
    head.Advance();
    OXO_EXPECT_EQ(head.Position(), 6.0);
    head.Advance();
    OXO_EXPECT_EQ(head.Position(), 7.0);
    head.Advance(); // 8 = new playEnd
    OXO_EXPECT(!head.Active());
}

OXO_TEST(LiveLoopBoundariesMoveUnderPlayhead) {
    // loop region [4 .. 10), enter the loop phase (pos back at 4)...
    VoicePlayhead head;
    head.Start(MakeRegion(0.0, 10.0, 4.0, true), kLoopModeForward, 1.0, 0.0);
    for (int i = 0; i < 10; ++i) head.Advance();
    OXO_EXPECT_EQ(head.Position(), 4.0);

    // ...then drag END/LOOP to [2 .. 6): next wrap honors the new seam.
    head.SetRegion(MakeRegion(0.0, 6.0, 2.0, true), kLoopModeForward);
    head.Advance();
    OXO_EXPECT_EQ(head.Position(), 5.0);
    head.Advance(); // 6 wraps to the new loopMin
    OXO_EXPECT_EQ(head.Position(), 2.0);
    head.Advance();
    OXO_EXPECT_EQ(head.Position(), 3.0);
}

OXO_TEST(LiveWavetableStepKeepsPhase) {
    // Single-cycle browsing: the trim is one 4-sample cycle looped whole.
    // Stepping the trim by whole cycles in either direction must carry the
    // playhead along by whole cycles, phase intact, or every POSITION move
    // would click (backward) or sweep through the skipped waves (forward).
    VoicePlayhead head;
    head.Start(MakeRegion(8.0, 12.0, 8.0, true), kLoopModeForward, 1.0, 8.0);
    for (int i = 0; i < 6; ++i) head.Advance(); // 8..12 wraps to 8, then 9, 10
    OXO_EXPECT_EQ(head.Position(), 10.0);        // phase 2 of 4

    // Two cycles BACK: phase 2 lands at 2.
    head.SetRegion(MakeRegion(0.0, 4.0, 0.0, true), kLoopModeForward);
    OXO_EXPECT_EQ(head.Position(), 2.0);
    head.Advance();
    OXO_EXPECT_EQ(head.Position(), 3.0);
    head.Advance(); // 4 wraps to 0
    OXO_EXPECT_EQ(head.Position(), 0.0);

    // Three cycles FORWARD: phase 0 lands at 12, no run-in through 1..11.
    head.SetRegion(MakeRegion(12.0, 16.0, 12.0, true), kLoopModeForward);
    OXO_EXPECT_EQ(head.Position(), 12.0);
    for (int i = 0; i < 5; ++i) head.Advance(); // 13,14,15, wrap 12, 13
    OXO_EXPECT_EQ(head.Position(), 13.0);

    // A loop of a DIFFERENT length is an ordinary edit: no carry, run-in.
    head.SetRegion(MakeRegion(12.0, 18.0, 12.0, true), kLoopModeForward);
    OXO_EXPECT_EQ(head.Position(), 13.0);
}

OXO_TEST(LiveReverseFlipsDirectionMidNote) {
    VoicePlayhead head;
    head.Start(MakeRegion(0.0, 10.0, 0.0, false), kLoopModeOff, 1.0, 0.0);
    for (int i = 0; i < 4; ++i) head.Advance(); // pos 4

    // END dragged across START: region is now 8 -> 2 (reverse).
    head.SetRegion(MakeRegion(8.0, 2.0, 0.0, false), kLoopModeOff);
    head.Advance();
    OXO_EXPECT(head.Active());
    OXO_EXPECT_EQ(head.Position(), 3.0);
    head.Advance(); // 2 = playEnd going down
    OXO_EXPECT(!head.Active());
}

OXO_TEST(LiveLoopOffPlaysOutToEnd) {
    VoicePlayhead head;
    head.Start(MakeRegion(0.0, 10.0, 4.0, true), kLoopModeForward, 1.0, 0.0);
    for (int i = 0; i < 12; ++i) head.Advance(); // looping, pos 6

    // Loop killed mid-cycle: drops back to one-shot toward playEnd.
    head.SetRegion(MakeRegion(0.0, 10.0, 4.0, false), kLoopModeOff);
    for (int i = 7; i <= 9; ++i) {
        head.Advance();
        OXO_EXPECT(head.Active());
        OXO_EXPECT_EQ(head.Position(), (double)i);
    }
    head.Advance(); // 10 = playEnd
    OXO_EXPECT(!head.Active());
}

OXO_TEST(LiveLoopEnableCatchesVoiceBeforeEnd) {
    VoicePlayhead head;
    head.Start(MakeRegion(0.0, 10.0, 4.0, false), kLoopModeOff, 1.0, 0.0);
    for (int i = 0; i < 5; ++i) head.Advance(); // pos 5, one-shot

    head.SetRegion(MakeRegion(0.0, 10.0, 4.0, true), kLoopModeForward);
    for (int i = 0; i < 5; ++i) head.Advance(); // 6,7,8,9 then wrap
    OXO_EXPECT(head.Active());
    OXO_EXPECT_EQ(head.Position(), 4.0);
}

OXO_TEST(LiveEmptyLoopParksThenResumes) {
    VoicePlayhead head;
    head.Start(MakeRegion(0.0, 10.0, 4.0, true), kLoopModeForward, 1.0, 0.0);
    for (int i = 0; i < 12; ++i) head.Advance(); // looping, pos 6

    // LOOP dragged exactly onto END: the empty region parks at loopMin (no
    // one-shot fallback, no NaN) so the voice survives the ride-through.
    head.SetRegion(MakeRegion(0.0, 6.0, 6.0, false), kLoopModeForward);
    for (int i = 0; i < 3; ++i) head.Advance();
    OXO_EXPECT(head.Active());
    OXO_EXPECT_EQ(head.Position(), 6.0);

    // Dragged back apart: the loop resumes from the parked position.
    head.SetRegion(MakeRegion(0.0, 6.0, 2.0, true), kLoopModeForward);
    head.Advance(); // 7 wraps: 2 + (7 - 6) = 3
    OXO_EXPECT_EQ(head.Position(), 3.0);
    head.Advance();
    OXO_EXPECT_EQ(head.Position(), 4.0);
}

OXO_TEST(LiveMicroLoopKeepsCycling) {
    // 2-sample loop region [4 .. 6): the buzz toy must keep wrapping.
    VoicePlayhead head;
    head.Start(MakeRegion(0.0, 6.0, 4.0, true), kLoopModeForward, 1.0, 0.0);
    for (int i = 0; i < 6; ++i) head.Advance(); // pos 6 wraps to 4
    const double expected[] = {4, 5, 4, 5, 4};
    for (double position : expected) {
        OXO_EXPECT(head.Active());
        OXO_EXPECT_EQ(head.Position(), position);
        head.Advance();
    }
}

OXO_TEST(LiveUpdateKeepsAlternateDirection) {
    // ping-pong in [4 .. 10], inc 3: 0, 3, 6, 9, reflect at 12 -> 8 going DOWN
    PlayRegion region = MakeRegion(0.0, 10.0, 4.0, true);
    VoicePlayhead head;
    head.Start(region, kLoopModeAlternate, 3.0, 0.0);
    for (int i = 0; i < 4; ++i) head.Advance();
    OXO_EXPECT_EQ(head.Position(), 8.0);

    // A live push must NOT reset the ping-pong direction from region.reverse.
    head.SetRegion(region, kLoopModeAlternate);
    head.Advance();
    OXO_EXPECT_EQ(head.Position(), 5.0); // still going down
    head.Advance(); // 2 reflects at loopMin: 4 + 2 = 6
    OXO_EXPECT_EQ(head.Position(), 6.0);
}
