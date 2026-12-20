// Oxo Drums specifics on top of the inherited sampler core: the 4 x 16 pad
// layout, engine-channel routing, the direct PAD path the sequencer uses,
// and choke groups.

#include "TestFramework.hpp"

#include <algorithm>
#include <vector>

#include "../EngineCore/EngineCore.hpp"
#include "../EngineCore/SamplePresetCodec.hpp"

using namespace oxo::sampler;

namespace {

SampleData MakeSample(const std::vector<float> &data, double rate = 44100.0) {
    SampleData sample;
    sample.samples = data.data();
    sample.length = (int)data.size();
    sample.channels = 1;
    sample.sampleRate = rate;
    sample.interpolation = kInterpNearest;
    return sample;
}

// Pad-mode engine: every slot loaded with the same DC sample, default keys
// (36 + pad) and channels (A..D = 1..4), instant envelopes, filters off.
EngineConfig MakePadConfig(int sampleLength) {
    EngineConfig config;
    config.voiceMode = kVoiceModeSingle;
    config.bypassVoiceFilters = true;
    for (int i = 0; i < kSlotCount; ++i) {
        SlotConfig &slot = config.slots[i];
        slot.sampleLengthSmpl = sampleLength;
        slot.sampleStartSmpl = 0;
        slot.sampleEndSmpl = sampleLength;
        slot.key = DefaultPadKey(SlotPad(i));
        slot.envAttack = 0;
        slot.envRelease = 0;
        slot.velToLevel = 0; // velocity-independent level for scalar asserts
    }
    return config;
}

float RenderOne(SamplerEngine &engine) {
    float outL[1] = {};
    float outR[1] = {};
    engine.RenderAdd(outL, outR, 1);
    return outL[0];
}

int ActiveVoices(const SamplerEngine &engine, int slot) {
    int count = 0;
    for (int v = 0; v < kVoicesPerSlot; ++v) {
        if (engine.VoicePlayheadPosition(slot, v) >= 0.0) ++count;
    }
    return count;
}

} // namespace

OXO_TEST(PadLayoutIsFourEnginesOfSixteen) {
    OXO_EXPECT_EQ(kEngineCount, 4);
    OXO_EXPECT_EQ(kSlotCount, 64);
    OXO_EXPECT_EQ(SlotEngine(0), 0);
    OXO_EXPECT_EQ(SlotEngine(15), 0);
    OXO_EXPECT_EQ(SlotEngine(16), 1);
    OXO_EXPECT_EQ(SlotPad(16), 0);
    OXO_EXPECT_EQ(SlotEngine(63), 3);
    OXO_EXPECT_EQ(SlotPad(63), 15);
    OXO_EXPECT_EQ(SlotIndexFor(2, 5), 37);
    OXO_EXPECT_EQ(DefaultPadKey(0), 36);
    OXO_EXPECT_EQ(DefaultPadKey(15), 51);
    EngineConfig config;
    OXO_EXPECT_EQ(config.voiceMode, (int)kVoiceModeSingle);
    OXO_EXPECT_EQ(config.engineChannel[0], 1);
    OXO_EXPECT_EQ(config.engineChannel[3], 4);
    OXO_EXPECT(!config.engineMute[0] && !config.engineSolo[3]);
}

OXO_TEST(SlotMaskSpansAllSlotsAndIgnoresOutOfRange) {
    SlotMask mask;
    OXO_EXPECT(mask.None());
    mask.Set(3);
    mask.Set(kSlotCount - 1);
    mask.Set(kSlotCount); // out of range: ignored
    OXO_EXPECT(mask.Test(3) && mask.Test(kSlotCount - 1) && !mask.Test(4) && !mask.Test(kSlotCount));
    OXO_EXPECT_EQ(mask.Word(0), ((std::uint64_t)1 << 3) | ((std::uint64_t)1 << 63));
    OXO_EXPECT_EQ(mask.Word(SlotMask::kWordCount), (std::uint64_t)0);
    SlotMask other = SlotMask::Of(40);
    other |= mask;
    OXO_EXPECT(other.Test(40) && other.Test(3) && other != mask);
    other.Clear();
    OXO_EXPECT(other == SlotMask());
}

OXO_TEST(EngineMuteSoloRuleAndPadSoloIsEngineScoped) {
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    const std::vector<float> ones(64, 1.0f);
    for (int i = 0; i < kSlotCount; ++i) engine.SetSlotSample(i, MakeSample(ones));
    EngineConfig config = MakePadConfig((int)ones.size());
    // Pad solo inside engine 2: its other pads go quiet, 1 and 4 untouched.
    config.slots[SlotIndexFor(1, 1)].solo = true;
    OXO_EXPECT(SlotAudible(config, SlotIndexFor(0, 0)));
    OXO_EXPECT(!SlotAudible(config, SlotIndexFor(1, 0)));
    OXO_EXPECT(SlotAudible(config, SlotIndexFor(1, 1)));
    OXO_EXPECT(SlotAudible(config, SlotIndexFor(3, 0)));
    // Engine mute silences the whole engine, soloed pad included.
    config.engineMute[1] = true;
    OXO_EXPECT(!SlotAudible(config, SlotIndexFor(1, 1)));
    OXO_EXPECT(SlotAudible(config, SlotIndexFor(0, 0)));
    // Engine solo wins over engine mute: only soloed engines play.
    config.engineSolo[3] = true;
    OXO_EXPECT(!SlotAudible(config, SlotIndexFor(0, 0)));
    OXO_EXPECT(SlotAudible(config, SlotIndexFor(3, 0)));
    config.engineSolo[1] = true; // soloed AND muted: solo wins
    OXO_EXPECT(SlotAudible(config, SlotIndexFor(1, 1)));

    SlotMask audible;
    for (int slot = 0; slot < kSlotCount; ++slot) {
        if (SlotAudible(config, slot)) audible.Set(slot);
    }
    const SlotMask batch = AudibleSlots(config);
    OXO_EXPECT(batch.Word(0) == audible.Word(0) && batch.Word(1) == audible.Word(1));

    // Mute gates the AUDIO, not the notes: both pads start a voice, only
    // the audible one lights.
    engine.SetConfig(config);
    engine.PadNoteOn(SlotIndexFor(0, 0), 100);   // engine 1: not soloed -> silent
    engine.PadNoteOn(SlotIndexFor(3, 0), 100);   // engine 4: soloed -> plays
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0),
                  ((std::uint64_t)1 << SlotIndexFor(0, 0)) | ((std::uint64_t)1 << SlotIndexFor(3, 0)));
    const SlotMask lit = engine.TakePadTriggerMask();
    OXO_EXPECT(lit.Test(SlotIndexFor(3, 0)) && !lit.Test(SlotIndexFor(0, 0)));
}

// MUTE / SOLO silence the slot's sound at once (a 5 ms fade), sounding
// voices included, and give it back on unmute; a muted pad chokes nothing.
OXO_TEST(MuteGatesTheAudioOfSoundingVoices) {
    std::vector<float> ones(44100, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakePadConfig(44100);
    config.slots[2].chokeGroup = 1;
    config.slots[3].chokeGroup = 1;
    engine.SetConfig(config);
    for (int i = 0; i < kSlotCount; ++i) engine.SetSlotSample(i, MakeSample(ones));

    engine.PadNoteOn(0, 127);
    engine.PadNoteOn(2, 127);
    OXO_EXPECT_NEAR(RenderOne(engine), 2.0f, 1e-5);

    config.slots[0].mute = true;
    engine.SetConfig(config);
    std::vector<float> outL(512, 0.0f);
    std::vector<float> outR(512, 0.0f);
    engine.RenderAdd(outL.data(), outR.data(), 512);
    OXO_EXPECT(outL[0] > 1.9f);                  // fading, not cut
    OXO_EXPECT_NEAR(outL[511], 1.0f, 1e-6);      // 5 ms later: pad 2 only
    OXO_EXPECT_NEAR(RenderOne(engine), 1.0f, 1e-6);
    OXO_EXPECT_EQ(ActiveVoices(engine, 0), 1);   // still playing, silently

    // Track mute: the whole engine, the same way.
    config.engineMute[0] = true;
    engine.SetConfig(config);
    std::fill(outL.begin(), outL.end(), 0.0f);
    engine.RenderAdd(outL.data(), outR.data(), 512);
    OXO_EXPECT_NEAR(outL[511], 0.0f, 1e-6);
    OXO_EXPECT_EQ(RenderOne(engine), 0.0f);

    // A muted pad's hit starts silently and does not choke pad 2.
    config.engineMute[0] = false;
    config.slots[3].mute = true;
    engine.SetConfig(config);
    engine.PadNoteOn(3, 127);
    OXO_EXPECT_EQ(ActiveVoices(engine, 2), 1);
    OXO_EXPECT_EQ(ActiveVoices(engine, 3), 1);

    // Unmute: the long notes are heard again.
    config.slots[0].mute = false;
    config.slots[3].mute = false;
    engine.SetConfig(config);
    std::fill(outL.begin(), outL.end(), 0.0f);
    engine.RenderAdd(outL.data(), outR.data(), 512);
    OXO_EXPECT(outL[0] < 1.1f);
    OXO_EXPECT_NEAR(outL[511], 3.0f, 1e-5);
}

OXO_TEST(EngineChannelsSanitizeAndOmniListensEverywhere) {
    OXO_EXPECT_EQ(ClampEngineChannel(-3), kMidiChannelOmni);
    OXO_EXPECT_EQ(ClampEngineChannel(99), 16);
    OXO_EXPECT(EngineListensOnChannel(kMidiChannelOmni, 12));
    OXO_EXPECT(EngineListensOnChannel(3, 2));
    OXO_EXPECT(!EngineListensOnChannel(3, 3));
    SamplerEngine engine;
    EngineConfig config;
    config.engineChannel[1] = 40;
    engine.SetConfig(config);
    OXO_EXPECT_EQ(engine.Config().engineChannel[1], 16);
    OXO_EXPECT_EQ(ClampChokeGroup(-1), 0);
    OXO_EXPECT_EQ(ClampChokeGroup(kChokeGroupCount + 5), kChokeGroupCount);
}

OXO_TEST(HostNoteOnEngineChannelPlaysOnlyThatEnginesPad) {
    std::vector<float> ones(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakePadConfig(1000));
    for (int i = 0; i < kSlotCount; ++i) engine.SetSlotSample(i, MakeSample(ones));

    // Kick (key 36) on channel 2 = engine B's pad 0 = slot 16, nothing else.
    engine.NoteOn(1, 36, 127);
    OXO_EXPECT_NEAR(RenderOne(engine), 1.0f, 1e-5);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1 << 16);
    OXO_EXPECT_EQ(engine.MidiActivityMask().Word(0), (std::uint64_t)1 << 16);

    // Engine A's kick off (channel 1) must NOT release engine B's.
    engine.NoteOff(0, 36);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1 << 16);
    engine.NoteOff(1, 36);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0);
}

OXO_TEST(PadNoteOnBypassesMidiRoutingAndIsReleasedByPadNoteOffOnly) {
    std::vector<float> ones(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakePadConfig(1000);
    config.engineChannel[2] = 16; // engine C on channel 16: irrelevant to the pad path
    engine.SetConfig(config);
    for (int i = 0; i < kSlotCount; ++i) engine.SetSlotSample(i, MakeSample(ones));

    const int slot = SlotIndexFor(2, 7); // engine C, pad 8
    engine.PadNoteOn(slot, 127);
    OXO_EXPECT_NEAR(RenderOne(engine), 1.0f, 1e-5);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1 << slot);

    // A host note-off for that pad's key on its channel leaves the pad voice alone...
    engine.NoteOff(15, config.slots[slot].key);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1 << slot);
    // ...and All Notes Off on that channel too (a pad is not on a wire channel).
    engine.AllNotesOff(15);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1 << slot);

    engine.PadNoteOff(slot);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0);
    OXO_EXPECT_NEAR(RenderOne(engine), 0.0f, 1e-6); // release 0 = gone

    // Conversely a pad off never touches a host-triggered voice of that pad.
    engine.NoteOn(15, config.slots[slot].key, 127);
    engine.PadNoteOff(slot);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1 << slot);
    engine.NoteOff(15, config.slots[slot].key);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0);
}

OXO_TEST(PadNoteOffByPitchOffsetReleasesOnlyThatStep) {
    std::vector<float> ramp(4000);
    for (int i = 0; i < 4000; ++i) ramp[(std::size_t)i] = (float)i;
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakePadConfig(4000));
    engine.SetSlotSample(0, MakeSample(ramp));

    engine.PadNoteOn(0, 127, 0);
    engine.PadNoteOn(0, 127, 12); // PITCH lane +12: reads twice as fast
    OXO_EXPECT_EQ(ActiveVoices(engine, 0), 2);
    float outL[8] = {};
    float outR[8] = {};
    engine.RenderAdd(outL, outR, 8);
    OXO_EXPECT_NEAR(outL[4], 4.0f + 8.0f, 1e-4); // i + 2i

    engine.PadNoteOff(0, 0);
    engine.RenderAdd(outL, outR, 1); // release 0: gone after one frame
    OXO_EXPECT_EQ(ActiveVoices(engine, 0), 1); // the octave-up step still rings
    engine.PadNoteOff(0);                      // any offset: all pad voices
    engine.RenderAdd(outL, outR, 1);
    OXO_EXPECT_EQ(ActiveVoices(engine, 0), 0);
}

OXO_TEST(PadNoteOnSkipsEmptyPadsAndPlaysMutedOnes) {
    std::vector<float> ones(1000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakePadConfig(1000);
    config.slots[1].sampleEndSmpl = 0; // empty
    config.slots[2].mute = true;
    engine.SetConfig(config);
    for (int i = 0; i < kSlotCount; ++i) engine.SetSlotSample(i, MakeSample(ones));

    engine.PadNoteOn(1, 127);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0);
    engine.PadNoteOn(2, 127); // muted: plays silently
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1 << 2);
    engine.PadNoteOn(3, 127);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0b1100);
    engine.PadNoteOn(-1, 127);
    engine.PadNoteOn(kSlotCount, 127);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0b1100);
}

OXO_TEST(PadControlModulationAddressesOnePad) {
    SamplerEngine engine;
    engine.SetConfig(MakePadConfig(1000));
    engine.SetPadControlModulation(5, 1, 40);
    engine.SetPadControlModulation(21, 1, -300); // clamps
    OXO_EXPECT_EQ(engine.ControlModulation(5, 1), 40);
    OXO_EXPECT_EQ(engine.ControlModulation(21, 1), -100);
    OXO_EXPECT_EQ(engine.ControlModulation(6, 1), 0);
    // Masks: pad 5 keeps target 1 alive, pad 21's lane went away.
    std::uint32_t masks[kSlotCount] = {};
    masks[5] = 1u << 0;
    engine.ApplyPadControlTargetMasks(masks);
    OXO_EXPECT_EQ(engine.ControlModulation(5, 1), 40);
    OXO_EXPECT_EQ(engine.ControlModulation(21, 1), 0);
}

OXO_TEST(PadControlSmoothSlewsTheOffsetPerBlock) {
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakePadConfig(1000));
    float sink[64] = {};

    // SMOOTH 0: the synth sees the cell at once.
    engine.SetPadControlModulation(3, 9, 80); // LEVEL
    OXO_EXPECT_EQ(engine.SmoothedControlModulation(3, 9), 80);

    // SMOOTH 50 = 250 ms one-pole: after ~100 ms the value is a third of
    // the way down (80 * e^-0.4 = 54), after 2 s it has arrived; SMOOTH
    // back to 0 snaps.
    engine.SetPadControlSmooth(3, 9, 50);
    engine.SetPadControlModulation(3, 9, 0);
    for (int i = 0; i < 4410 / 64; ++i) engine.RenderAdd(sink, sink, 64);
    const int early = engine.SmoothedControlModulation(3, 9);
    OXO_EXPECT(early > 48 && early < 60);
    for (int i = 0; i < 2 * 44100 / 64; ++i) engine.RenderAdd(sink, sink, 64);
    OXO_EXPECT_EQ(engine.SmoothedControlModulation(3, 9), 0);
    engine.SetPadControlModulation(3, 9, -60);
    engine.RenderAdd(sink, sink, 64);
    OXO_EXPECT(engine.SmoothedControlModulation(3, 9) > -10);
    engine.SetPadControlSmooth(3, 9, 0);
    OXO_EXPECT_EQ(engine.SmoothedControlModulation(3, 9), -60);
    OXO_EXPECT_NEAR(SamplerEngine::SmoothKnobToSeconds(50), 0.25, 1e-9);
}

OXO_TEST(PositionLaneIsASliceCapturedAtNoteOn) {
    // A 160-frame ramp split /16 = 16 slices of 10 frames.
    std::vector<float> ramp(160);
    for (int i = 0; i < 160; ++i) ramp[(size_t)i] = (float)i;
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakePadConfig(160);
    config.slots[0].sampleSingleCycleSmpl = -16;
    config.slots[0].sampleEndSmpl = 10; // the trim sits on slice 1
    config.slots[0].polyVoiceCount = 4;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSample(ramp));

    // Slice numbers are 1-based and absolute: 4 = frames 30..39.
    engine.SetPadControlModulation(0, SamplerEngine::kControlTargetPositionCode, 4);
    OXO_EXPECT_EQ(engine.PadSlice(0), 4);
    engine.PadNoteOn(0, 127, 0);
    OXO_EXPECT_NEAR(RenderOne(engine), 30.0f, 1e-4);
    OXO_EXPECT_NEAR(RenderOne(engine), 31.0f, 1e-4);

    // The next step re-aims the pad BEFORE its note: the ringing slice-4
    // voice keeps its region, the new voice plays slice 2 (frames 10..).
    engine.SetPadControlModulation(0, SamplerEngine::kControlTargetPositionCode, 2);
    engine.PadNoteOn(0, 127, 1);
    OXO_EXPECT_NEAR(RenderOne(engine), 32.0f + 10.0f, 1e-4);

    // Beyond the grid clamps to the last slice; 0 = the trim's own wave.
    engine.PadNoteOff(0);
    float sink[4] = {};
    engine.RenderAdd(sink, sink, 1);
    OXO_EXPECT_EQ(ActiveVoices(engine, 0), 0);
    engine.SetPadControlModulation(0, SamplerEngine::kControlTargetPositionCode, 99);
    engine.PadNoteOn(0, 127, 0);
    OXO_EXPECT_NEAR(RenderOne(engine), 150.0f, 1e-4);
    engine.PadNoteOff(0);
    engine.RenderAdd(sink, sink, 1);
    engine.SetPadControlModulation(0, SamplerEngine::kControlTargetPositionCode, 0);
    engine.PadNoteOn(0, 127, 0);
    OXO_EXPECT_NEAR(RenderOne(engine), 0.0f, 1e-4);

    // No grid on the pad: the lane is inert.
    engine.PadNoteOff(0);
    engine.RenderAdd(sink, sink, 1);
    config.slots[0].sampleSingleCycleSmpl = 0;
    engine.SetConfig(config);
    engine.SetPadControlModulation(0, SamplerEngine::kControlTargetPositionCode, 4);
    engine.PadNoteOn(0, 127, 0);
    OXO_EXPECT_NEAR(RenderOne(engine), 0.0f, 1e-4);
}

OXO_TEST(ChokeGroupCutsTheOtherPadsOfTheGroupInTheSameEngine) {
    std::vector<float> ones(40000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakePadConfig(40000);
    // Engine A: open hat (pad 2) and closed hat (pad 3) in group 1, kick
    // (pad 0) in no group. Engine B pad 2 in group 1 too: other engine.
    config.slots[2].chokeGroup = 1;
    config.slots[3].chokeGroup = 1;
    config.slots[SlotIndexFor(1, 2)].chokeGroup = 1;
    engine.SetConfig(config);
    for (int i = 0; i < kSlotCount; ++i) engine.SetSlotSample(i, MakeSample(ones));

    engine.PadNoteOn(0, 127);
    engine.PadNoteOn(2, 127);
    engine.PadNoteOn(SlotIndexFor(1, 2), 127);
    OXO_EXPECT_NEAR(RenderOne(engine), 3.0f, 1e-5);

    // Closed hat starts: the open hat fades on a tail (still audible for a
    // few ms), its pool entry is gone; the kick and engine B's hat play on.
    engine.PadNoteOn(3, 127);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0),
                  ((std::uint64_t)1 << 0) | ((std::uint64_t)1 << 3) | ((std::uint64_t)1 << SlotIndexFor(1, 2)));
    OXO_EXPECT_EQ(ActiveVoices(engine, 2), 0);
    OXO_EXPECT_EQ(ActiveVoices(engine, 3), 1);
    std::vector<float> outL(512, 0.0f);
    std::vector<float> outR(512, 0.0f);
    engine.RenderAdd(outL.data(), outR.data(), 512);
    OXO_EXPECT(outL[0] > 3.5f); // 4 sources at the first frame (tail still near full)
    OXO_EXPECT_NEAR(outL[511], 3.0f, 1e-4); // tail gone: kick + closed hat + engine B

    // The open hat's late note-off finds nothing and changes nothing.
    engine.PadNoteOff(2);
    OXO_EXPECT_NEAR(RenderOne(engine), 3.0f, 1e-4);

    // No group = never choked, and a pad does not choke itself.
    engine.PadNoteOn(3, 127);
    OXO_EXPECT_EQ(ActiveVoices(engine, 3), 2);
    OXO_EXPECT_EQ(ActiveVoices(engine, 0), 1);
}

// Pad menu "Stop playing": the pad's voices fade like a choke (no click),
// the other pads play on, the late note-off changes nothing.
OXO_TEST(StopPadFadesOnlyThatPad) {
    std::vector<float> ones(40000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    engine.SetConfig(MakePadConfig(40000));
    for (int i = 0; i < kSlotCount; ++i) engine.SetSlotSample(i, MakeSample(ones));

    engine.PadNoteOn(0, 127);
    engine.PadNoteOn(2, 127);
    OXO_EXPECT_NEAR(RenderOne(engine), 2.0f, 1e-5);

    engine.StopPad(2);
    OXO_EXPECT_EQ(ActiveVoices(engine, 2), 0);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1 << 0);
    std::vector<float> outL(512, 0.0f);
    std::vector<float> outR(512, 0.0f);
    engine.RenderAdd(outL.data(), outR.data(), 512);
    OXO_EXPECT(outL[0] > 1.5f);
    OXO_EXPECT_NEAR(outL[511], 1.0f, 1e-4);

    engine.PadNoteOff(2);
    OXO_EXPECT_NEAR(RenderOne(engine), 1.0f, 1e-4);
    engine.StopPad(-1);
    engine.StopPad(kSlotCount);
}

OXO_TEST(ChokeAlsoAppliesToHostTriggeredPads) {
    std::vector<float> ones(40000, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakePadConfig(40000);
    config.slots[2].chokeGroup = 3;
    config.slots[3].chokeGroup = 3;
    engine.SetConfig(config);
    for (int i = 0; i < kSlotCount; ++i) engine.SetSlotSample(i, MakeSample(ones));

    engine.NoteOn(0, DefaultPadKey(2), 127); // open hat from the host
    engine.PadNoteOn(3, 127);                // closed hat from the sequencer
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1 << 3);
    OXO_EXPECT_EQ(ActiveVoices(engine, 2), 0);
    engine.NoteOff(0, DefaultPadKey(2)); // nothing left to release, no crash
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)1 << 3);
}

OXO_TEST(ConfigBufferCarriesEngineChannelsAndChokeGroups) {
    std::int32_t values[kConfigBufferCount] = {};
    values[0] = kVoiceModeSingle;
    values[2] = 10;
    values[3] = kMidiChannelOmni;
    values[4] = 12;
    values[5] = 13;
    values[kConfigHeaderCount + 7 * kConfigSlotFieldCount + kConfigChokeGroupField] = 5;
    EngineConfig config;
    OXO_EXPECT(DecodeConfigBuffer(values, kConfigBufferCount, config));
    OXO_EXPECT_EQ(config.engineChannel[0], 10);
    OXO_EXPECT_EQ(config.engineChannel[1], kMidiChannelOmni);
    OXO_EXPECT_EQ(config.engineChannel[3], 13);
    values[kConfigEngineMuteField + 2] = 1;
    values[kConfigEngineSoloField + 3] = 1;
    values[kConfigEngineLevelField + 1] = -12;
    values[kConfigEngineOutputField + 3] = 6;
    OXO_EXPECT(DecodeConfigBuffer(values, kConfigBufferCount, config));
    OXO_EXPECT_EQ(config.engineOutput[3], 6);
    OXO_EXPECT_EQ(config.engineOutput[0], 0);
    OXO_EXPECT(config.engineMute[2] && !config.engineMute[3] && config.engineSolo[3] && !config.engineSolo[0]);
    OXO_EXPECT_EQ(config.engineLevelDb[1], -12);
    OXO_EXPECT_EQ(config.engineLevelDb[0], 0);
    OXO_EXPECT_EQ(config.slots[7].chokeGroup, 5);
    OXO_EXPECT_EQ(config.slots[8].chokeGroup, 0);

    // Codec twin: the doc's fields land in the same places, and the slot
    // JSON round-trips choke_group.
    SamplePresetDoc doc;
    doc.engineChannel = {5, 6, 7, 8};
    doc.engineMute[1] = true;
    doc.engineSolo[3] = true;
    doc.engineLevelDb[2] = 6;
    doc.engineOutput[1] = 5;
    doc.slots[3].chokeGroup = 9;
    const auto buffer = EncodeConfigBuffer(doc);
    OXO_EXPECT_EQ((int)buffer[2], 5);
    OXO_EXPECT_EQ((int)buffer[5], 8);
    OXO_EXPECT_EQ((int)buffer[kConfigEngineMuteField + 1], 1);
    OXO_EXPECT_EQ((int)buffer[kConfigEngineMuteField + 2], 0);
    OXO_EXPECT_EQ((int)buffer[kConfigEngineSoloField + 3], 1);
    OXO_EXPECT_EQ((int)buffer[kConfigEngineLevelField + 2], 6);
    OXO_EXPECT_EQ((int)buffer[kConfigEngineOutputField + 1], 5);
    OXO_EXPECT_EQ((int)buffer[kConfigHeaderCount + 3 * kConfigSlotFieldCount + kConfigChokeGroupField], 9);
    const nlohmann::json j = EncodeSlot(doc.slots[3]);
    OXO_EXPECT_EQ(j["choke_group"].get<int>(), 9);
}

OXO_TEST(OneShotIgnoresNoteOffAndBypassesAmpEnvelope) {
    std::vector<float> ones(400, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakePadConfig(400);
    // Pad 0: ONE-SHOT with an ADSR that would otherwise shape the hit.
    config.slots[0].oneShot = true;
    config.slots[0].envAttack = 100;
    config.slots[0].envSustain = 0;
    config.slots[0].envRelease = 100;
    // Pad 1: the same ADSR through ENV (control).
    config.slots[1].envAttack = 100;
    config.slots[1].envSustain = 0;
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSample(ones));
    engine.SetSlotSample(1, MakeSample(ones));

    // Flat at 1 from the first sample: ATTACK / SUSTAIN are out of the path.
    engine.PadNoteOn(0, 127, 0);
    OXO_EXPECT_NEAR(RenderOne(engine), 1.0f, 1e-5);
    for (int i = 0; i < 100; ++i) RenderOne(engine);
    OXO_EXPECT_NEAR(RenderOne(engine), 1.0f, 1e-5);
    // Note-off: ignored, the hit keeps playing at full level...
    engine.PadNoteOff(0);
    OXO_EXPECT_EQ(engine.HeldSlotsMask().Word(0), (std::uint64_t)0);
    for (int i = 0; i < 100; ++i) RenderOne(engine);
    OXO_EXPECT_NEAR(RenderOne(engine), 1.0f, 1e-5);
    OXO_EXPECT_EQ(ActiveVoices(engine, 0), 1);
    // ...and ends where the sample does.
    for (int i = 0; i < 400; ++i) RenderOne(engine);
    OXO_EXPECT_EQ(ActiveVoices(engine, 0), 0);

    // Control: the same ADSR through ENV ramps up from silence.
    engine.PadNoteOn(1, 127, 0);
    OXO_EXPECT(RenderOne(engine) < 0.5f);
}

OXO_TEST(OneShotLoopingPadStillStopsOnNoteOff) {
    std::vector<float> ones(400, 1.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakePadConfig(400);
    config.slots[0].oneShot = true;
    config.slots[0].loopMode = kLoopModeForward;
    config.slots[0].envRelease = 100; // must not matter: fixed short fade
    engine.SetConfig(config);
    engine.SetSlotSample(0, MakeSample(ones));

    engine.PadNoteOn(0, 127, 0);
    for (int i = 0; i < 1000; ++i) RenderOne(engine); // past the sample end: looping
    OXO_EXPECT_EQ(ActiveVoices(engine, 0), 1);
    OXO_EXPECT_NEAR(RenderOne(engine), 1.0f, 1e-5);
    engine.PadNoteOff(0);
    // Gone within the fixed fade (20 ms = 882 samples), long before RELEASE 100.
    for (int i = 0; i < 1000; ++i) RenderOne(engine);
    OXO_EXPECT_EQ(ActiveVoices(engine, 0), 0);
}

OXO_TEST(OneShotRoundTripsThroughCodecAndConfigBuffer) {
    SamplePresetDoc doc;
    doc.slots[5].oneShot = true;
    const auto buffer = EncodeConfigBuffer(doc);
    OXO_EXPECT_EQ((int)buffer[kConfigHeaderCount + 5 * kConfigSlotFieldCount + kConfigOneShotField], 1);
    OXO_EXPECT_EQ((int)buffer[kConfigHeaderCount + 4 * kConfigSlotFieldCount + kConfigOneShotField], 0);
    EngineConfig config;
    OXO_EXPECT(DecodeConfigBuffer(buffer.data(), kConfigBufferCount, config));
    OXO_EXPECT(config.slots[5].oneShot);
    OXO_EXPECT(!config.slots[4].oneShot);
    const nlohmann::json j = EncodeSlot(doc.slots[5]);
    OXO_EXPECT(j["one_shot"].get<bool>());
    SamplePresetDoc back;
    std::string unsupported;
    const nlohmann::json preset = {{"format", "oxo_simple_preset"}, {"slot", j}};
    const std::string text = preset.dump();
    OXO_EXPECT_EQ((int)DecodeSamplePreset((const std::uint8_t *)text.data(), text.size(), back, unsupported),
                  (int)SamplePresetDecodeStatus::kSuccess);
    OXO_EXPECT(back.slots[0].oneShot);
}

// ---- ROUND-ROBIN layers ----

OXO_TEST(RoundRobinLayersCycleInOrderAndTheNextLayerCanBeReset) {
    std::vector<float> a(1000, 1.0f), b(1000, 2.0f), c(1000, 3.0f);
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakePadConfig(1000);
    config.slots[0].oneShot = true;
    engine.SetConfig(config);
    engine.LoadSlotSample(0, MakeSample(a));
    engine.LoadSlotSampleLayer(0, 1, MakeSample(b));
    engine.LoadSlotSampleLayer(0, 2, MakeSample(c));
    OXO_EXPECT_EQ(engine.SlotLayerCount(0), 3);

    // Each trigger takes the next layer; the voices keep playing (one-shot).
    const float expected[5] = {1.0f, 2.0f, 3.0f, 1.0f, 2.0f};
    float sum = 0.0f;
    for (int i = 0; i < 5; ++i) {
        engine.PadNoteOn(0, 127);
        sum += expected[i];
        OXO_EXPECT_NEAR(RenderOne(engine), sum, 1e-4);
        engine.KillAllNotes();
        sum = 0.0f;
    }
    // The UI's visible layer resets the pointer: the pad plays what it shows.
    engine.SetSlotNextLayer(0, 2);
    engine.PadNoteOn(0, 127);
    OXO_EXPECT_NEAR(RenderOne(engine), 3.0f, 1e-4);
    // Playheads filter by layer.
    OXO_EXPECT(engine.VoicePlayheadPosition(0, 0, 2) >= 0.0);
    OXO_EXPECT(engine.VoicePlayheadPosition(0, 0, 0) < 0.0);
    OXO_EXPECT(engine.VoicePlayheadPosition(0, 0) >= 0.0);
    engine.KillAllNotes();

    // Dropping layer 1 ends the run there: a single layer plays again.
    engine.LoadSlotSampleLayer(0, 1, SampleData());
    OXO_EXPECT_EQ(engine.SlotLayerCount(0), 1);
    engine.PadNoteOn(0, 127);
    OXO_EXPECT_NEAR(RenderOne(engine), 1.0f, 1e-4);
    engine.KillAllNotes();
    engine.PadNoteOn(0, 127);
    OXO_EXPECT_NEAR(RenderOne(engine), 1.0f, 1e-4);
}

OXO_TEST(RoundRobinTrimIsClampedToAShorterLayerWithoutRewritingIt) {
    std::vector<float> longRamp(4000), shortOnes(100, 1.0f);
    for (int i = 0; i < 4000; ++i) longRamp[(std::size_t)i] = (float)i;
    SamplerEngine engine;
    engine.SetHostSampleRate(44100.0);
    EngineConfig config = MakePadConfig(4000);
    config.slots[0].sampleStartSmpl = 2000; // TRIM start past the short layer's end
    config.slots[0].sampleEndSmpl = 4000;
    config.slots[0].oneShot = true;
    engine.SetConfig(config);
    engine.LoadSlotSampleLayer(0, 0, MakeSample(longRamp));
    engine.SetConfig(config); // LoadSlotSample reset the trim: re-assert (mailbox order)
    engine.LoadSlotSampleLayer(0, 1, MakeSample(shortOnes));

    engine.PadNoteOn(0, 127); // layer 0: reads from frame 2000
    OXO_EXPECT_NEAR(RenderOne(engine), 2000.0f, 1e-3);
    engine.KillAllNotes();
    engine.PadNoteOn(0, 127); // layer 1: the trim clamps into its 100 frames, it still sounds
    float outL[200] = {};
    float outR[200] = {};
    engine.RenderAdd(outL, outR, 200);
    OXO_EXPECT_NEAR(outL[0], 1.0f, 1e-4);
    OXO_EXPECT_NEAR(outL[150], 0.0f, 1e-4); // ended at its own length
    // The stored trim is untouched.
    OXO_EXPECT_EQ(engine.Config().slots[0].sampleStartSmpl, 2000);
    OXO_EXPECT_EQ(engine.Config().slots[0].sampleEndSmpl, 4000);
}
