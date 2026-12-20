#include "TestFramework.hpp"

#include "../EngineCore/EngineCore.hpp"

using namespace oxo::sampler;

namespace {

EngineConfig MakeConfig(int voiceMode) {
    EngineConfig config;
    config.voiceMode = voiceMode;
    for (int i = 0; i < kSlotCount; ++i) {
        SlotConfig &slot = config.slots[i];
        slot.sampleLengthSmpl = 1000;
        slot.sampleStartSmpl = 0;
        slot.sampleEndSmpl = 1000;
        slot.channel = i + 1; // like the factory preset
        slot.key = 60 + i;
    }
    return config;
}

} // namespace

// ---------------------------------------------------------------------------
// Routing
// ---------------------------------------------------------------------------

OXO_TEST(MultiModeIsChromaticOmni) {
    EngineConfig config = MakeConfig(kVoiceModeMulti);
    int slots[kSlotCount];

    // ANY note on ANY channel plays EVERY slot; slot.key is ignored.
    OXO_EXPECT_EQ(RouteNoteOn(config, 0, 60, slots), kSlotCount);
    OXO_EXPECT_EQ(slots[0], 0);
    OXO_EXPECT_EQ(RouteNoteOn(config, 0, 37, slots), kSlotCount);
    OXO_EXPECT_EQ(RouteNoteOn(config, 8, 99, slots), kSlotCount);
    OXO_EXPECT_EQ(slots[kSlotCount - 1], kSlotCount - 1);
}

OXO_TEST(SingleModeRoutesByEngineChannelAndPadKey) {
    EngineConfig config = MakeConfig(kVoiceModeSingle);
    int slots[kSlotCount];

    // Default engine channels A..D = 1..4. Slot 0 (engine A, key 60) answers
    // channel 1 only; the same key on channel 10 reaches nobody.
    OXO_EXPECT_EQ(RouteNoteOn(config, 0, 60, slots), 1);
    OXO_EXPECT_EQ(slots[0], 0);
    OXO_EXPECT_EQ(RouteNoteOn(config, 9, 60, slots), 0);
    OXO_EXPECT_EQ(RouteNoteOn(config, 0, 90, slots), 0); // key 90 = slot 30 = engine B, not on channel 1
    OXO_EXPECT_EQ(RouteNoteOn(config, 0, 70, slots), 1); // key 70 = slot 10, still engine A
    OXO_EXPECT_EQ(slots[0], 10);
    // Engine B's pad 0 (slot 16, key 76) answers channel 2, not channel 1.
    OXO_EXPECT_EQ(RouteNoteOn(config, 1, 76, slots), 1);
    OXO_EXPECT_EQ(slots[0], 16);
    OXO_EXPECT_EQ(RouteNoteOn(config, 0, 76, slots), 0);
    // Two engines on the same channel with the same key: both fire.
    config.engineChannel[1] = 1;
    config.slots[16].key = 60;
    OXO_EXPECT_EQ(RouteNoteOn(config, 0, 60, slots), 2);
    OXO_EXPECT_EQ(slots[1], 16);
    // OMNI engine: any channel.
    config.engineChannel[0] = kMidiChannelOmni;
    OXO_EXPECT_EQ(RouteNoteOn(config, 9, 60, slots), 1);
    OXO_EXPECT_EQ(slots[0], 0);
}

OXO_TEST(RoutingSkipsEmptySlotsAndRoutesMutedOnes) {
    EngineConfig config = MakeConfig(kVoiceModeSingle);
    int slots[kSlotCount];

    config.slots[0].sampleEndSmpl = 0; // empty slot
    OXO_EXPECT_EQ(RouteNoteOn(config, 0, 60, slots), 0);

    config.slots[0].sampleEndSmpl = 1000;
    // Mute / solo gate the audio in the render, not the routing.
    config.slots[0].mute = true;
    OXO_EXPECT_EQ(RouteNoteOn(config, 0, 60, slots), 1);

    config.slots[0].mute = false;
    config.slots[0].solo = true;
    OXO_EXPECT_EQ(RouteNoteOn(config, 0, 60, slots), 1);
    OXO_EXPECT_EQ(RouteNoteOn(config, 0, 61, slots), 1);
}

// Note-offs are NOT routed through the config (see VoicePool.hpp): they match
// the channel each voice was triggered with, so an edit mid-note cannot orphan
// a Held voice. The pool tests below cover that matching.

// ---------------------------------------------------------------------------
// Voice lifecycle
// ---------------------------------------------------------------------------

OXO_TEST(TriggerFillsFreeVoicesFirst) {
    SlotVoicePool pool;
    for (int i = 0; i < kVoicesPerSlot; ++i) {
        OXO_EXPECT_EQ(pool.Trigger(60, (std::uint64_t)i + 1), i);
        OXO_EXPECT_EQ(pool.State(i), (int)SlotVoicePool::kVoiceHeld);
    }
}

OXO_TEST(StealingPrefersOldestReleasedThenOldestHeld) {
    SlotVoicePool pool;
    for (int i = 0; i < kVoicesPerSlot; ++i) {
        pool.Trigger(60 + i, (std::uint64_t)i + 1);
    }

    // Release voices 1 (serial 2) and 3 (serial 4): oldest released is 1.
    pool.ReleaseNote(61);
    pool.ReleaseNote(63);
    OXO_EXPECT_EQ(pool.Trigger(70, 100), 1);
    OXO_EXPECT_EQ(pool.Trigger(71, 101), 3);

    // Everything Held again: steal the oldest Held (voice 0, serial 1).
    OXO_EXPECT_EQ(pool.Trigger(72, 102), 0);
    OXO_EXPECT_EQ(pool.Note(0), 72);
}

OXO_TEST(ReleaseHitsAllHeldVoicesOfANote) {
    SlotVoicePool pool;
    pool.Trigger(60, 1);
    pool.Trigger(61, 2);
    pool.Trigger(60, 3);

    int released[kVoicesPerSlot];
    OXO_EXPECT_EQ(pool.ReleaseNote(60, released), 2);
    OXO_EXPECT_EQ(released[0], 0);
    OXO_EXPECT_EQ(released[1], 2);
    OXO_EXPECT_EQ(pool.State(0), (int)SlotVoicePool::kVoiceReleased);
    OXO_EXPECT_EQ(pool.State(1), (int)SlotVoicePool::kVoiceHeld);
    OXO_EXPECT_EQ(pool.State(2), (int)SlotVoicePool::kVoiceReleased);

    // Releasing again is a no-op (already Released).
    OXO_EXPECT_EQ(pool.ReleaseNote(60), 0);
}

OXO_TEST(ReleaseMatchesTheTriggeringChannel) {
    SlotVoicePool pool;
    pool.Trigger(60, 1, 0); // channel 1
    pool.Trigger(60, 2, 4); // channel 5, same note

    int released[kVoicesPerSlot];
    OXO_EXPECT_EQ(pool.ReleaseNoteFromChannel(60, 2, released), 0); // other channel
    OXO_EXPECT_EQ(pool.ReleaseNoteFromChannel(60, 0, released), 1);
    OXO_EXPECT_EQ(released[0], 0);
    OXO_EXPECT_EQ(pool.State(1), (int)SlotVoicePool::kVoiceHeld);
    OXO_EXPECT_EQ(pool.ReleaseNoteFromChannel(60, 4, released), 1);
    OXO_EXPECT_EQ(released[0], 1);
}

OXO_TEST(OmniVoicesAndOmniOffsMatchAnyChannel) {
    SlotVoicePool pool;
    pool.Trigger(60, 1); // omni trigger (SINGLE mode / UI preview)
    int released[kVoicesPerSlot];
    OXO_EXPECT_EQ(pool.ReleaseNoteFromChannel(60, 7, released), 1);

    pool.Reset();
    pool.Trigger(62, 2, 3); // channel-tagged voice
    OXO_EXPECT_EQ(pool.ReleaseNoteFromChannel(62, SlotVoicePool::kAnyChannel, released), 1);
}

OXO_TEST(FinishFreesVoices) {
    SlotVoicePool pool;
    pool.Trigger(60, 1);
    pool.ReleaseNote(60);
    pool.Finish(0);
    OXO_EXPECT_EQ(pool.State(0), (int)SlotVoicePool::kVoiceFree);
    OXO_EXPECT_EQ(pool.Trigger(61, 2), 0); // reusable immediately
}

OXO_TEST(ResetFreesEverything) {
    SlotVoicePool pool;
    for (int i = 0; i < kVoicesPerSlot; ++i) pool.Trigger(60, (std::uint64_t)i + 1);
    pool.Reset();
    for (int i = 0; i < kVoicesPerSlot; ++i) {
        OXO_EXPECT_EQ(pool.State(i), (int)SlotVoicePool::kVoiceFree);
    }
}

// ---------------------------------------------------------------------------
// 12-bit quantization
// ---------------------------------------------------------------------------

OXO_TEST(QuantizeTo12BitCoversFullScale) {
    OXO_EXPECT_EQ(QuantizeTo12Bit(0.0f), (std::int16_t)0);
    OXO_EXPECT_EQ(QuantizeTo12Bit(1.0f), (std::int16_t)(2047 * 16));
    OXO_EXPECT_EQ(QuantizeTo12Bit(-1.0f), (std::int16_t)(-2048 * 16));
    OXO_EXPECT_EQ(QuantizeTo12Bit(2.0f), (std::int16_t)(2047 * 16));   // clamps
    OXO_EXPECT_EQ(QuantizeTo12Bit(-2.0f), (std::int16_t)(-2048 * 16)); // clamps
}

OXO_TEST(QuantizeTo12BitStepsAreCoarse) {
    // Adjacent 12-bit codes are 16 int16-steps apart; low 4 bits stay 0.
    const std::int16_t a = QuantizeTo12Bit(0.5f);
    OXO_EXPECT_EQ(a, (std::int16_t)(1024 * 16));
    OXO_EXPECT_EQ((int)(a & 0xF), 0);
    const std::int16_t b = QuantizeTo12Bit(0.5f + 1.0f / 2048.0f);
    OXO_EXPECT_EQ((int)(b - a), 16);
}

OXO_TEST(QuantizeRoundTripErrorWithinHalfStep) {
    for (int i = -100; i <= 100; ++i) {
        const float sample = (float)i / 100.0f * 0.9f;
        const float decoded = DecodeInt16(QuantizeTo12Bit(sample));
        OXO_EXPECT_NEAR(decoded, sample, 1.0 / 2048.0 / 2.0 + 1e-6);
    }
}
