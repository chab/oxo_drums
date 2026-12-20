// DrumsPlayEngine: the fused sequencer + sampler render. Timing is asserted
// on the AUDIO (a DC sample makes a pad's onset a step in the output), so
// these cover the beat -> sample conversion and the merge order too.

#include "TestFramework.hpp"

#include <cmath>
#include <vector>

#include "../DrumsCore/DrumsPlayEngine.hpp"

using namespace oxo::drums;
using oxo::engine::ConfigSnapshot;
using oxo::engine::TrackConfig;
using oxo::sampler::SlotIndexFor;

namespace {

constexpr double kRate = 44100.0;
constexpr double kTempo = 120.0; // 1 beat = 22050 samples, a 16th = 5512.5

oxo::sampler::SampleData MakeSample(const std::vector<float> &data) {
    oxo::sampler::SampleData sample;
    sample.samples = data.data();
    sample.length = (int)data.size();
    sample.channels = 1;
    sample.sampleRate = kRate;
    sample.interpolation = oxo::sampler::kInterpNearest;
    return sample;
}

// Every pad loaded with `data`, instant envelopes, filters bypassed, full
// level regardless of velocity (velToLevel 0) unless a test says otherwise.
void LoadAllPads(DrumsPlayEngine &engine, const std::vector<float> &data) {
    oxo::sampler::EngineConfig config;
    config.bypassVoiceFilters = true;
    for (int i = 0; i < oxo::sampler::kSlotCount; ++i) {
        oxo::sampler::SlotConfig &slot = config.slots[i];
        slot.sampleLengthSmpl = (int)data.size();
        slot.sampleStartSmpl = 0;
        slot.sampleEndSmpl = (int)data.size();
        slot.key = oxo::sampler::DefaultPadKey(oxo::sampler::SlotPad(i));
        slot.envAttack = 0;
        slot.envRelease = 0;
        slot.velToLevel = 0;
    }
    engine.Sampler().SetConfig(config);
    for (int i = 0; i < oxo::sampler::kSlotCount; ++i) engine.Sampler().SetSlotSample(i, MakeSample(data));
}

// A 16-step pattern for one engine: `gates` per pad (bit s = step s), 16th
// resolution, fix notes at C3, velocity 100, length 50 %.
ConfigSnapshot MakePattern(const std::vector<std::uint32_t> &gatesByPad) {
    ConfigSnapshot config;
    config.trackCount = oxo::engine::kTrackCount;
    for (int pad = 0; pad < oxo::engine::kTrackCount; ++pad) {
        TrackConfig &track = config.tracks[pad];
        track.resolution = 16;
        track.stepCount = 16;
        track.channel = 0;
        const std::uint32_t gates = pad < (int)gatesByPad.size() ? gatesByPad[(std::size_t)pad] : 0;
        for (int step = 0; step < oxo::engine::kStepCount; ++step) {
            track.gateSteps[step] = (step < 16 && (gates & (1u << step))) ? 1 : 0;
            track.fixSteps[step] = 1;
            track.noteStepChordCounts[step] = 1;
            track.noteStepChordValues[step][0] = 0; // C3 = the pad's tuning
            track.velocitySteps[step] = 100;
            track.lengthSteps[step] = 50;
        }
    }
    return config;
}

Transport Playing(double beat) {
    Transport t;
    t.playing = true;
    t.tempoBPM = kTempo;
    t.positionBeats = beat;
    return t;
}

Transport Stopped() { return Transport{}; }

// Renders `frames` from `beat` in `block`-sized chunks, appending MASTER L.
void RenderFrom(DrumsPlayEngine &engine, double beat, int frames, int block, std::vector<float> &outL,
                const std::vector<HostMidiEvent> &hostAtFirstBlock = {}) {
    std::vector<float> l((std::size_t)block), r((std::size_t)block);
    int rendered = 0;
    bool first = true;
    while (rendered < frames) {
        const int n = std::min(block, frames - rendered);
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        const double blockBeat = beat + (double)rendered / kRate * (kTempo / 60.0);
        engine.Process(Playing(blockBeat), first ? hostAtFirstBlock.data() : nullptr,
                       first ? (int)hostAtFirstBlock.size() : 0, l.data(), r.data(), n);
        outL.insert(outL.end(), l.begin(), l.begin() + n);
        rendered += n;
        first = false;
    }
}

// Sample index of the first frame >= threshold, from `from`; -1 if none.
int FirstOnset(const std::vector<float> &out, int from, float threshold = 0.5f) {
    for (int i = from; i < (int)out.size(); ++i) {
        if (out[(std::size_t)i] >= threshold) return i;
    }
    return -1;
}

} // namespace

OXO_TEST(SequencerStepsLandOnTheirSampleOffsets) {
    std::vector<float> ones(200, 1.0f); // 200-frame click: on for 200 samples
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ones);
    // Engine A pad 0 on steps 0, 4, 8, 12 (a beat apart).
    engine.Sequencer(0).SetConfig(MakePattern({0x1111}));

    std::vector<float> out;
    RenderFrom(engine, 0.0, 4 * 22050, 512, out);
    OXO_EXPECT_EQ(FirstOnset(out, 0), 0);
    OXO_EXPECT_EQ(FirstOnset(out, 200), 22050);
    OXO_EXPECT_EQ(FirstOnset(out, 22250), 44100);
    OXO_EXPECT_EQ(FirstOnset(out, 44300), 66150);
    // Silence in between: the click is 200 frames.
    OXO_EXPECT_NEAR(out[300], 0.0f, 1e-6);
    OXO_EXPECT_NEAR(out[22050 + 199], 1.0f, 1e-6);
    OXO_EXPECT_NEAR(out[22050 + 200], 0.0f, 1e-6);
}

// 128 STEPS: a step past 64 plays, the pattern loops at its last step 128
// (32 beats at 1/16), not at 64 (beat 16).
OXO_TEST(SequencerPlaysAndLoops128Steps) {
    static_assert(oxo::engine::kStepCount == 128, "Oxo Drums patterns are 128 steps");
    std::vector<float> ones(200, 1.0f);
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ones);
    ConfigSnapshot config = MakePattern({0x0001});
    config.tracks[0].stepCount = 128;
    config.tracks[0].gateSteps[100] = 1;
    engine.Sequencer(0).SetConfig(config);

    std::vector<float> out;
    RenderFrom(engine, 0.0, 33 * 22050, 512, out);
    OXO_EXPECT_EQ(FirstOnset(out, 0), 0);
    OXO_EXPECT_EQ(FirstOnset(out, 200), 551250); // step 100 = beat 25
    OXO_EXPECT_EQ(FirstOnset(out, 551450), 705600); // step 0 again at beat 32
}

// CHORD MEMORY: every interval = one more voice of the pad (a constant
// sample reads 1.0 at any pitch, so the level counts the notes).
OXO_TEST(ChordMemoryPlaysOneVoicePerInterval) {
    std::vector<float> ones(2000, 1.0f);
    auto levelWith = [&](int count, const std::vector<int> &intervals) {
        DrumsPlayEngine engine;
        engine.SetHostSampleRate(kRate);
        LoadAllPads(engine, ones);
        ConfigSnapshot config = MakePattern({0x0001});
        config.tracks[0].outputChordCount = count;
        for (int i = 0; i < count; ++i) config.tracks[0].outputChordIntervals[i] = intervals[(std::size_t)i];
        engine.Sequencer(0).SetConfig(config);
        std::vector<float> out;
        RenderFrom(engine, 0.0, 1024, 256, out);
        return out[100];
    };
    const float single = levelWith(0, {});
    OXO_EXPECT(single > 0.1f);
    OXO_EXPECT_NEAR(levelWith(1, {7}), 2.0f * single, 1e-3);
    OXO_EXPECT_NEAR(levelWith(3, {7, -5, 12}), 4.0f * single, 1e-3); // root + kPadChordSlotCount = kVoicesPerSlot
}

OXO_TEST(SequencerStepInsideABlockIsSampleAccurate) {
    std::vector<float> ones(100, 1.0f);
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ones);
    engine.Sequencer(0).SetConfig(MakePattern({0x2})); // step 1 = 5512.5 samples

    std::vector<float> out;
    RenderFrom(engine, 0.0, 8192, 8192, out); // one big block, step falls inside
    OXO_EXPECT_EQ(FirstOnset(out, 0), 5513); // llround(5512.5) = 5513
}

OXO_TEST(EachEngineDrivesItsOwnPads) {
    std::vector<float> ones(100, 1.0f);
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ones);
    engine.Sequencer(0).SetConfig(MakePattern({0x1}));      // A pad 0 at step 0
    engine.Sequencer(2).SetConfig(MakePattern({0, 0, 0x1})); // C pad 2 at step 0
    engine.Sequencer(3).SetConfig(MakePattern({}));          // D silent

    std::vector<float> l(64), r(64);
    engine.Process(Playing(0.0), nullptr, 0, l.data(), r.data(), 64);
    OXO_EXPECT_NEAR(l[0], 2.0f, 1e-5); // two pads
    const std::uint64_t held = engine.Sampler().HeldSlotsMask().Word(0);
    OXO_EXPECT_EQ(held, ((std::uint64_t)1 << SlotIndexFor(0, 0)) | ((std::uint64_t)1 << SlotIndexFor(2, 2)));
}

OXO_TEST(HostNotesMergeWithTheSequencerAndWinTies) {
    std::vector<float> ones(44100, 1.0f); // long enough to still be held below
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ones);
    engine.Sequencer(0).SetConfig(MakePattern({0x1}));

    // Host plays engine B's pad 3 (channel 2, key 39) at offset 10 and the
    // same pad as the sequencer step (engine A pad 0) at offset 0: two
    // voices on pad 0 at frame 0, pad 3 of B joins at 10.
    std::vector<HostMidiEvent> host = {
        {0, 0x90, 36, 100},
        {10, 0x91, 39, 100},
    };
    std::vector<float> l(64), r(64);
    engine.Process(Playing(0.0), host.data(), (int)host.size(), l.data(), r.data(), 64);
    OXO_EXPECT_NEAR(l[0], 2.0f, 1e-5);
    OXO_EXPECT_NEAR(l[9], 2.0f, 1e-5);
    OXO_EXPECT_NEAR(l[10], 3.0f, 1e-5);
    OXO_EXPECT_EQ(engine.Sampler().HeldSlotsMask().Word(0),
                  ((std::uint64_t)1 << SlotIndexFor(0, 0)) | ((std::uint64_t)1 << SlotIndexFor(1, 3)));
    // Host note-offs release only the host voice: the sequencer's stays held
    // (its LENGTH off comes at 50 % of the step).
    std::vector<HostMidiEvent> offs = {{0, 0x80, 36, 0}, {0, 0x81, 39, 0}};
    engine.Process(Playing(64.0 / kRate * 2.0), offs.data(), (int)offs.size(), l.data(), r.data(), 64);
    OXO_EXPECT_EQ(engine.Sampler().HeldSlotsMask().Word(0), (std::uint64_t)1 << SlotIndexFor(0, 0));
}

OXO_TEST(LengthLaneReleasesTheStep) {
    std::vector<float> ones(44100, 1.0f);
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ones);
    engine.Sequencer(0).SetConfig(MakePattern({0x1})); // length 50 % of a 16th = 2756 samples

    std::vector<float> out;
    RenderFrom(engine, 0.0, 6000, 256, out);
    OXO_EXPECT_NEAR(out[0], 1.0f, 1e-5);
    OXO_EXPECT_NEAR(out[2700], 1.0f, 1e-5);
    OXO_EXPECT_NEAR(out[2800], 0.0f, 1e-5); // released (release 0 = instant)
    OXO_EXPECT_EQ(engine.Sampler().HeldSlotsMask().Word(0), (std::uint64_t)0);
}

OXO_TEST(NoteLengthHoldsTheNoteOverItsSteps) {
    std::vector<float> ones(44100, 1.0f);
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ones);
    ConfigSnapshot pattern = MakePattern({0x1});
    pattern.tracks[0].gateSteps[0] = 3; // 2 whole 16ths + 50 % = 2.5 x 5512.5 = 13781 samples
    engine.Sequencer(0).SetConfig(pattern);

    std::vector<float> out;
    RenderFrom(engine, 0.0, 16000, 256, out);
    OXO_EXPECT_NEAR(out[0], 1.0f, 1e-5);
    OXO_EXPECT_NEAR(out[13700], 1.0f, 1e-5);
    OXO_EXPECT_NEAR(out[13900], 0.0f, 1e-5);
    OXO_EXPECT_EQ(engine.Sampler().HeldSlotsMask().Word(0), (std::uint64_t)0);
}

OXO_TEST(NextNoteCutsALongNote) {
    std::vector<float> ones(44100, 1.0f);
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ones);
    ConfigSnapshot pattern = MakePattern({0x5}); // steps 0 and 2
    pattern.tracks[0].gateSteps[0] = 8;
    engine.Sequencer(0).SetConfig(pattern);

    std::vector<float> out;
    RenderFrom(engine, 0.0, 20000, 256, out);
    // The step-2 note retriggers at 11025 and releases at 2.5 steps (13781).
    OXO_EXPECT_NEAR(out[11000], 1.0f, 1e-5);
    OXO_EXPECT_NEAR(out[13700], 1.0f, 1e-5);
    OXO_EXPECT_NEAR(out[13900], 0.0f, 1e-5);
}

OXO_TEST(PitchLaneTransposesThePad) {
    std::vector<float> ramp(4000);
    for (int i = 0; i < 4000; ++i) ramp[(std::size_t)i] = (float)i;
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ramp);
    ConfigSnapshot pattern = MakePattern({0x1, 0x1});
    pattern.tracks[1].noteStepChordValues[0][0] = 12; // pad 1 an octave up
    engine.Sequencer(0).SetConfig(pattern);

    std::vector<float> l(16), r(16);
    engine.Process(Playing(0.0), nullptr, 0, l.data(), r.data(), 16);
    // pad 0 reads i, pad 1 reads 2i: sum = 3i.
    OXO_EXPECT_NEAR(l[5], 15.0f, 1e-4);
    OXO_EXPECT_NEAR(l[10], 30.0f, 1e-4);
}

OXO_TEST(VelocityLaneDrivesTheLevel) {
    std::vector<float> ones(1000, 1.0f);
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ones);
    engine.Sampler().MutableConfig().slots[0].velToLevel = 100;
    ConfigSnapshot pattern = MakePattern({0x1});
    pattern.tracks[0].velocitySteps[0] = 127;
    engine.Sequencer(0).SetConfig(pattern);
    std::vector<float> l(4), r(4);
    engine.Process(Playing(0.0), nullptr, 0, l.data(), r.data(), 4);
    OXO_EXPECT_NEAR(l[0], 1.0f, 1e-5);

    DrumsPlayEngine soft;
    soft.SetHostSampleRate(kRate);
    LoadAllPads(soft, ones);
    soft.Sampler().MutableConfig().slots[0].velToLevel = 100;
    pattern.tracks[0].velocitySteps[0] = 40;
    soft.Sequencer(0).SetConfig(pattern);
    std::fill(l.begin(), l.end(), 0.0f); // RenderAdd ADDS
    soft.Process(Playing(0.0), nullptr, 0, l.data(), r.data(), 4);
    OXO_EXPECT_NEAR(l[0], oxo::sampler::VelocityGainFromMidiValue(40), 1e-5);
}

OXO_TEST(ControlLaneModulatesThePadAndIsSweptWhenItGoesAway) {
    std::vector<float> ones(1000, 1.0f);
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ones);
    // CC lane 0 of pad 2 -> target 3, step value +40 (wire 140 -> controller
    // 3|0x40, value 12); lane 1 -> target 1, -100 (wire 0); lane 2 ->
    // POSITION, slice 9 (wire 9, no offset).
    const int position = oxo::sampler::SamplerEngine::kControlTargetPositionCode;
    ConfigSnapshot pattern = MakePattern({0, 0, 0x1});
    pattern.tracks[2].ccNumber[0] = 3;
    pattern.tracks[2].ccNumber[1] = 1;
    pattern.tracks[2].ccNumber[2] = (std::uint8_t)position;
    pattern.tracks[2].ccSteps[0][0] = 40 + 101;
    pattern.tracks[2].ccSteps[1][0] = -100 + 101;
    pattern.tracks[2].ccSteps[2][0] = 9 + 1;
    engine.Sequencer(0).SetConfig(pattern);

    std::vector<float> l(64), r(64);
    engine.Process(Playing(0.0), nullptr, 0, l.data(), r.data(), 64);
    OXO_EXPECT_EQ(engine.Sampler().ControlModulation(2, 3), 40);
    OXO_EXPECT_EQ(engine.Sampler().ControlModulation(2, 1), -100);
    OXO_EXPECT_EQ(engine.Sampler().PadSlice(2), 9);
    OXO_EXPECT_EQ(engine.Sampler().ControlModulation(1, 3), 0);

    // Retarget lane 0 away from 3: the stale cell is swept next block.
    pattern.tracks[2].ccNumber[0] = 5;
    engine.Sequencer(0).SetConfig(pattern);
    engine.Process(Playing(64.0 / kRate * 2.0), nullptr, 0, l.data(), r.data(), 64);
    OXO_EXPECT_EQ(engine.Sampler().ControlModulation(2, 3), 0);
    OXO_EXPECT_EQ(engine.Sampler().ControlModulation(2, 1), -100);
    OXO_EXPECT_EQ(engine.Sampler().PadSlice(2), 9);
}

OXO_TEST(TransportStopCutsSequencerNotesAndDisabledSequencerIsSilent) {
    std::vector<float> ones(44100, 1.0f);
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ones);
    ConfigSnapshot pattern = MakePattern({0x1});
    pattern.tracks[0].lengthSteps[0] = 100;
    engine.Sequencer(0).SetConfig(pattern);

    std::vector<float> l(64), r(64);
    engine.Process(Playing(0.0), nullptr, 0, l.data(), r.data(), 64);
    OXO_EXPECT_NEAR(l[0], 1.0f, 1e-5);
    std::fill(l.begin(), l.end(), 0.0f);
    engine.Process(Stopped(), nullptr, 0, l.data(), r.data(), 64);
    OXO_EXPECT_NEAR(l[0], 0.0f, 1e-6);
    OXO_EXPECT_EQ(engine.Sampler().HeldSlotsMask().Word(0), (std::uint64_t)0);
    OXO_EXPECT(!engine.Sequencer(0).Playing());

    engine.SetSequencerEnabled(false);
    std::fill(l.begin(), l.end(), 0.0f);
    engine.Process(Playing(0.0), nullptr, 0, l.data(), r.data(), 64);
    OXO_EXPECT_NEAR(l[0], 0.0f, 1e-6);
    // Host MIDI still plays the pads.
    std::vector<HostMidiEvent> host = {{0, 0x90, 36, 100}};
    engine.Process(Playing(0.0), host.data(), 1, l.data(), r.data(), 64);
    OXO_EXPECT_NEAR(l[0], 1.0f, 1e-5);
}

OXO_TEST(TransportStartMidStepRefiresTheStepInProgress) {
    std::vector<float> ones(100, 1.0f);
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ones);
    engine.Sequencer(0).SetConfig(MakePattern({0x1111}));

    // Start at beat 1.1: step 4 (beat 1.0) already passed; it refires at the
    // range start, then step 8 lands at beat 2.
    std::vector<float> out;
    RenderFrom(engine, 1.1, 22050, 512, out);
    OXO_EXPECT_EQ(FirstOnset(out, 0), 0);
    OXO_EXPECT_EQ(FirstOnset(out, 200), (int)std::llround(0.9 * 22050.0));
}

OXO_TEST(PatternLaunchWaitsForTheGrid) {
    std::vector<float> ones(100, 1.0f);
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ones);
    engine.Sequencer(0).SetConfig(MakePattern({0x1})); // pad 0 on the downbeat

    // Play the first beat, then arm pad 1's pattern at the next bar (beat 4).
    std::vector<float> out;
    RenderFrom(engine, 0.0, 22050, 512, out);
    engine.Sequencer(0).ArmLaunch(MakePattern({0, 0x1}), 4.0);
    OXO_EXPECT(engine.Sequencer(0).LaunchArmed());
    out.clear();
    RenderFrom(engine, 1.0, 4 * 22050, 512, out); // beats 1..5
    // Beat 4 = 3 beats in = 66150: the new pattern's pad 1 fires there; pad
    // 0 (old pattern) does NOT fire at beat 4.
    OXO_EXPECT_EQ(FirstOnset(out, 0), 66150);
    OXO_EXPECT_EQ(engine.Sampler().HeldSlotsMask().Word(0) & 1, (std::uint64_t)0);
    OXO_EXPECT(!engine.Sequencer(0).LaunchArmed());
    OXO_EXPECT_EQ(engine.Sequencer(0).Config().tracks[1].gateSteps[0], 1);

    // Stopped: a launch applies at once.
    engine.Process(Stopped(), nullptr, 0, nullptr, nullptr, 0);
    engine.Sequencer(0).ArmLaunch(MakePattern({0x1}), 4.0);
    OXO_EXPECT(!engine.Sequencer(0).LaunchArmed());
    OXO_EXPECT_EQ(engine.Sequencer(0).Config().tracks[0].gateSteps[0], 1);
}

// The document keeps a pattern switch PENDING until the sequencer reports
// the launch APPLIED (boundary reached / stopped = at once) or CANCELLED
// (a stop). A replacing ArmLaunch (the pending pattern edited) is neither.
OXO_TEST(LaunchOutcomeCountersFollowTheSequencer) {
    std::vector<float> ones(100, 1.0f);
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ones);
    PadSequencer &seq = engine.Sequencer(0);
    seq.SetConfig(MakePattern({0x1}));
    OXO_EXPECT_EQ(seq.LaunchesApplied(), 0u);
    OXO_EXPECT_EQ(seq.LaunchesCancelled(), 0u);

    // Stopped: applied at once.
    seq.ArmLaunch(MakePattern({0, 0x1}), 4.0);
    OXO_EXPECT_EQ(seq.LaunchesApplied(), 1u);

    // Playing: armed, re-armed (no cancellation), applied at the bar.
    std::vector<float> out;
    RenderFrom(engine, 0.0, 22050, 512, out);
    seq.ArmLaunch(MakePattern({0x1}), 4.0);
    seq.ArmLaunch(MakePattern({0x1, 0x1}), 4.0);
    OXO_EXPECT(seq.LaunchArmed());
    OXO_EXPECT_EQ(seq.LaunchesApplied(), 1u);
    OXO_EXPECT_EQ(seq.LaunchesCancelled(), 0u);
    RenderFrom(engine, 1.0, 2 * 22050, 512, out); // beats 1..3: still waiting
    OXO_EXPECT_EQ(seq.LaunchesApplied(), 1u);
    OXO_EXPECT(seq.LaunchProgress() > 0.4 && seq.LaunchProgress() < 0.9);
    RenderFrom(engine, 3.0, 2 * 22050, 512, out); // beats 3..5: crosses beat 4
    OXO_EXPECT_EQ(seq.LaunchesApplied(), 2u);
    OXO_EXPECT(!seq.LaunchArmed());
    OXO_EXPECT_EQ(seq.LaunchProgress(), -1.0);

    // Playing then stopped: cancelled.
    seq.ArmLaunch(MakePattern({0x1}), 4.0);
    OXO_EXPECT(seq.LaunchArmed());
    engine.Process(Stopped(), nullptr, 0, nullptr, nullptr, 0);
    OXO_EXPECT(!seq.LaunchArmed());
    OXO_EXPECT_EQ(seq.LaunchesApplied(), 2u);
    OXO_EXPECT_EQ(seq.LaunchesCancelled(), 1u);
}

// Live step record: a hit snaps to the NEAREST 1/16 boundary of the playing
// grid; the global step follows the playhead's numbering, the boundary is
// a wall beat (the write waits for it when it lies ahead).
OXO_TEST(QuantizeBeatSnapsToTheNearestStep) {
    std::vector<float> ones(100, 1.0f);
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ones);
    PadSequencer &seq = engine.Sequencer(0);
    seq.SetConfig(MakePattern({0x1}));
    long long step = 0;
    double boundary = 0.0;
    OXO_EXPECT(!seq.QuantizeBeat(1.0, step, boundary)); // stopped

    std::vector<float> out;
    RenderFrom(engine, 0.0, 22050, 512, out); // beat 0..1
    OXO_EXPECT(seq.QuantizeBeat(1.1, step, boundary));   // just after beat 1 = step 4
    OXO_EXPECT_EQ(step, 4ll);
    OXO_EXPECT_NEAR(boundary, 1.0, 1e-9);
    OXO_EXPECT(seq.QuantizeBeat(1.2, step, boundary));   // nearer to 1.25 = step 5, ahead
    OXO_EXPECT_EQ(step, 5ll);
    OXO_EXPECT_NEAR(boundary, 1.25, 1e-9);
    OXO_EXPECT_EQ(seq.PlayheadGlobalStep(), 3ll);         // the last block started before beat 1
}

OXO_TEST(HostLoopWrapKeepsThePatternPhase) {
    std::vector<float> ones(100, 1.0f);
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    LoadAllPads(engine, ones);
    // Pad 0 on step 0 only: fires at beats 0, 4, 8 ... in a 4-beat pattern.
    engine.Sequencer(0).SetConfig(MakePattern({0x1}));

    // Host loops a 2-beat region [0, 2): the pattern must NOT restart at the
    // seam (free-run), so the second pass of the loop plays beats 2..4 of the
    // pattern = silence, and the pad fires again only on the third pass.
    std::vector<float> out;
    RenderFrom(engine, 0.0, 44100, 512, out); // beats 0..2, fires at 0
    OXO_EXPECT_EQ(FirstOnset(out, 0), 0);
    out.clear();
    RenderFrom(engine, 0.0, 44100, 512, out); // wrap: beats 2..4 of the pattern
    OXO_EXPECT_EQ(FirstOnset(out, 0), -1);
    out.clear();
    RenderFrom(engine, 0.0, 44100, 512, out); // beats 4..6: fires at the start
    OXO_EXPECT_EQ(FirstOnset(out, 0), 0);
}

OXO_TEST(PlayheadFollowsTheStepGrid) {
    DrumsPlayEngine engine;
    engine.SetHostSampleRate(kRate);
    engine.Sequencer(0).SetConfig(MakePattern({0x1}));
    OXO_EXPECT_EQ(engine.Sequencer(0).PlayheadStep(), -1);
    engine.Process(Playing(0.0), nullptr, 0, nullptr, nullptr, 0);
    OXO_EXPECT_EQ(engine.Sequencer(0).PlayheadStep(), 0);
    engine.Process(Playing(1.25), nullptr, 0, nullptr, nullptr, 0);
    OXO_EXPECT_EQ(engine.Sequencer(0).PlayheadStep(), 5);
    engine.Process(Playing(4.0), nullptr, 0, nullptr, nullptr, 0);
    OXO_EXPECT_EQ(engine.Sequencer(0).PlayheadStep(), 0);
    engine.Process(Stopped(), nullptr, 0, nullptr, nullptr, 0);
    OXO_EXPECT_EQ(engine.Sequencer(0).PlayheadStep(), -1);
}
