#include "TestFramework.hpp"

#include "../EngineCore/EngineCore.hpp"

using namespace oxo::sampler;

namespace {

EngineConfig MakeMapConfig() {
    EngineConfig config;
    for (int i = 0; i < kSlotCount; ++i) {
        config.slots[i].channel = i + 1;
    }
    return config;
}

} // namespace

// ---------------------------------------------------------------------------
// Scaling
// ---------------------------------------------------------------------------

OXO_TEST(MidiMapScalingCoversFullRanges) {
    // Unipolar 0..100
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapFilterHpf, 0), 0);
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapFilterHpf, 127), 100);
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapFilterHpf, 64), 50);
    // LPF / ENV: x10 fields, 0..kFilterFineMax
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapFilterLpf, 0), 0);
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapFilterLpf, 127), kFilterFineMax);
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapFilterLpf, 64), 504);
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapFilterEnv, 127), kFilterFineMax);
    // Bipolar -12..12
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapCoarse, 0), -12);
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapCoarse, 127), 12);
    // Bipolar -2..2 (octave)
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapOctave, 0), -2);
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapOctave, 127), 2);
    // Permille 0..1000
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapSampleStartPm, 0), 0);
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapSampleStartPm, 127), 1000);
    // Out-of-range CC clamps
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapFilterLpf, 200), kFilterFineMax);
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapFilterLpf, -5), 0);
}

// ---------------------------------------------------------------------------
// Apply
// ---------------------------------------------------------------------------

OXO_TEST(MidiMapDefaultHasNoAssignments) {
    // Hosts/controllers replay CC state (mod wheel = 0) on session load: a
    // factory mapping would silently reset parameters. Regression guard.
    const MidiCCMappings mappings = DefaultMidiCCMappings();
    for (int element = 0; element < kMidiMapElementCount; ++element) {
        OXO_EXPECT_EQ(mappings.cc[element], 0);
    }
}

OXO_TEST(MidiMapAppliesToTheTargetSlot) {
    EngineConfig config = MakeMapConfig();
    MidiCCMappings mappings;
    mappings.cc[kMidiMapFilterLpf] = 1;

    MidiMapChange changes[kSlotCount * kMidiMapElementCount];
    int count = ApplyMappedCC(config, mappings, 0, 1, 64, changes, 0);
    OXO_EXPECT_EQ(count, 1);
    OXO_EXPECT_EQ(config.slots[0].filterLpf, 504);
    OXO_EXPECT_EQ(changes[0].slotIndex, 0);
    OXO_EXPECT_EQ(changes[0].element, (int)kMidiMapFilterLpf);
    OXO_EXPECT_EQ(changes[0].value, 504);

    // Same CC again with the same value: no change reported.
    count = ApplyMappedCC(config, mappings, 9, 1, 64, changes, 0);
    OXO_EXPECT_EQ(count, 0);

    // Only the target pad moved; kMidiMapAllSlots reaches the other 63,
    // an out-of-range target nobody.
    OXO_EXPECT_EQ(config.slots[1].filterLpf, kFilterFineMax);
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 1, 64, changes, kSlotCount), 0);
    count = ApplyMappedCC(config, mappings, 0, 1, 64, changes, kMidiMapAllSlots);
    OXO_EXPECT_EQ(count, kSlotCount - 1);
    OXO_EXPECT_EQ(changes[0].slotIndex, 1);
    OXO_EXPECT_EQ(config.slots[kSlotCount - 1].filterLpf, 504);
}

OXO_TEST(MidiMapIgnoresUnmappedAndCCZero) {
    EngineConfig config = MakeMapConfig();
    MidiCCMappings mappings;
    mappings.cc[kMidiMapFilterLpf] = 1;
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];
    // CC 74 mapped nowhere.
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 74, 100, changes, 0), 0);
    // CC 0 = "unassigned" marker, never applies even if present in the table.
    mappings.cc[kMidiMapFine] = 0;
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 0, 100, changes, 0), 0);
}

OXO_TEST(MidiMapSameCCDrivesMultipleElements) {
    EngineConfig config = MakeMapConfig();
    MidiCCMappings mappings;
    mappings.cc[kMidiMapFilterHpf] = 74;
    mappings.cc[kMidiMapFilterLpf] = 74;
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];
    const int count = ApplyMappedCC(config, mappings, 0, 74, 127, changes, 0);
    OXO_EXPECT_EQ(count, 1); // lpf already wide open; only hpf changes
    OXO_EXPECT_EQ(config.slots[0].filterHpf, 100);
    OXO_EXPECT_EQ(config.slots[0].filterLpf, kFilterFineMax);
}

OXO_TEST(MidiMapWavePositionDrivesTheTrim) {
    // 10 cycles of 256 + a partial tail: 2570 frames -> 10 waves.
    EngineConfig config = MakeMapConfig();
    SlotConfig &slot = config.slots[0];
    slot.sampleLengthSmpl = 2570;
    slot.sampleSingleCycleSmpl = 256;
    slot.sampleStartSmpl = 0;
    slot.sampleEndSmpl = 256;
    OXO_EXPECT_EQ(WaveCountForSlot(slot.sampleLengthSmpl, slot.sampleSingleCycleSmpl), 10);

    MidiCCMappings mappings;
    mappings.cc[kMidiMapWavePosition] = 1;
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];

    // CC 127 -> permille 1000 -> the LAST whole wave (9), tail ignored.
    int count = ApplyMappedCC(config, mappings, 0, 1, 127, changes, 0);
    OXO_EXPECT_EQ(count, 1);
    OXO_EXPECT_EQ(changes[0].element, (int)kMidiMapWavePosition);
    OXO_EXPECT_EQ(changes[0].value, 1000);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 9 * 256);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 10 * 256);

    // CC 64 -> permille 504 -> round(0.504 * 9) = 5 (wave 5 = 1280).
    count = ApplyMappedCC(config, mappings, 0, 1, 64, changes, 0);
    OXO_EXPECT_EQ(count, 1);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 5 * 256);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 6 * 256);

    // Same wave again: nothing to report.
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 1, 64, changes, 0), 0);

    // Divisor option: -4 = the file in 4 waves of 642 frames (2568 used).
    slot.sampleSingleCycleSmpl = -4;
    OXO_EXPECT_EQ(WaveCountForSlot(slot.sampleLengthSmpl, -4), 4);
    count = ApplyMappedCC(config, mappings, 0, 1, 127, changes, 0);
    OXO_EXPECT_EQ(count, 1);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 3 * 642);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 4 * 642);

    // Single cycle OFF: the element is inert.
    slot.sampleSingleCycleSmpl = 0;
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 1, 0, changes, 0), 0);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 3 * 642);
}

OXO_TEST(MidiMapTrimMarkersDriveTheTrim) {
    EngineConfig config = MakeMapConfig();
    SlotConfig &slot = config.slots[0];
    slot.sampleLengthSmpl = 10000;
    slot.sampleStartSmpl = 0;
    slot.sampleEndSmpl = 10000;

    MidiCCMappings mappings;
    mappings.cc[kMidiMapTrimStart] = 1;
    mappings.cc[kMidiMapTrimEnd] = 2;
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];

    // CC 64 -> permille 504 -> frame 5040; END untouched.
    int count = ApplyMappedCC(config, mappings, 0, 1, 64, changes, 0);
    OXO_EXPECT_EQ(count, 1);
    OXO_EXPECT_EQ(changes[0].element, (int)kMidiMapTrimStart);
    OXO_EXPECT_EQ(changes[0].value, 504);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 5040);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 10000);
    OXO_EXPECT_EQ(ReadSlotFieldForMidiMapElement(slot, kMidiMapTrimStart), 504);
    OXO_EXPECT_EQ(ReadSlotFieldForMidiMapElement(slot, kMidiMapTrimEnd), 1000);
    // Same CC again: nothing to report.
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 1, 64, changes, 0), 0);

    // END below START pushes START back to keep one frame.
    count = ApplyMappedCC(config, mappings, 0, 2, 32, changes, 0); // permille 252
    OXO_EXPECT_EQ(count, 1);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 2520);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 2519);

    // START at 127 -> the last frame, END pushed to the file end.
    ApplyMappedCC(config, mappings, 0, 1, 127, changes, 0);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 9999);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 10000);
    // END at 0 -> frame 1, START pushed to 0.
    ApplyMappedCC(config, mappings, 0, 2, 0, changes, 0);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 1);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 0);

    // Single cycle ON: the markers snap to whole waves (10 waves of 1000).
    slot.sampleSingleCycleSmpl = 1000;
    SetSlotTrimToWave(slot, 0);
    ApplyMappedCC(config, mappings, 0, 1, 64, changes, 0); // 5040 -> wave 5
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 5000);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 6000);
    ApplyMappedCC(config, mappings, 0, 2, 32, changes, 0); // end 2520 -> wave 2 (2000..3000)
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 2000);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 3000);
    // Empty slot: inert.
    slot.sampleLengthSmpl = 0;
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 1, 100, changes, 0), 0);
}

// A load under a single-cycle option (Oxo Simple's `replaceAudio`): the
// option and the POSITION (permille of the wave range) are kept, the trim
// lands on that wave of the new file; a free lock that fits starts at 0; OFF
// when the file holds no cycle / lock at all.
OXO_TEST(PlaceTrimOnNewAudioKeepsTheOptionAndThePosition) {
    SlotConfig slot;
    auto at = [&slot](int option, int length, int start, int end) {
        slot.sampleSingleCycleSmpl = option;
        slot.sampleLengthSmpl = length;
        slot.sampleStartSmpl = start;
        slot.sampleEndSmpl = end;
    };
    // 2048 wavetable on wave 5 of 64: a 64-wave file -> wave 5 again.
    at(2048, 2048 * 64, 5 * 2048, 6 * 2048);
    PlaceTrimOnNewAudio(slot, 2048 * 64);
    OXO_EXPECT_EQ(slot.sampleSingleCycleSmpl, 2048);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 5 * 2048);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 6 * 2048);
    // The last wave of 64 -> the last of a 4-wave file (+ a partial tail).
    at(2048, 2048 * 64, 63 * 2048, 64 * 2048);
    PlaceTrimOnNewAudio(slot, 2048 * 4 + 100);
    OXO_EXPECT_EQ(slot.sampleLengthSmpl, 2048 * 4 + 100);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 3 * 2048);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 4 * 2048);
    // A fresh load on the default trim (whole file, wave 0): wave 0.
    at(2048, 2048 * 8, 0, 2048 * 8);
    PlaceTrimOnNewAudio(slot, 2048 * 16);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 0);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 2048);
    // Shorter than one cycle: OFF, whole file.
    PlaceTrimOnNewAudio(slot, 1000);
    OXO_EXPECT_EQ(slot.sampleSingleCycleSmpl, 0);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 0);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 1000);
    // OFF stays OFF: whole file.
    PlaceTrimOnNewAudio(slot, 5000);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 5000);
    // Divisor (8 waves) on wave 3: wave 3 of the new file's 8.
    at(-8, 8000, 3000, 4000);
    PlaceTrimOnNewAudio(slot, 16000);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 6000);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 8000);
    // Free lock 2500: from 0 when it fits, OFF when the file is shorter.
    const int lock = -(kSingleCycleFreeLockBase + 2500);
    at(lock, 10000, 6000, 8500);
    PlaceTrimOnNewAudio(slot, 9000);
    OXO_EXPECT_EQ(slot.sampleSingleCycleSmpl, lock);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 0);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 2500);
    PlaceTrimOnNewAudio(slot, 2000);
    OXO_EXPECT_EQ(slot.sampleSingleCycleSmpl, 0);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 2000);
}

OXO_TEST(MidiMapFreeLengthLockSlidesTheTrim) {
    EngineConfig config = MakeMapConfig();
    SlotConfig &slot = config.slots[0];
    slot.sampleLengthSmpl = 10000;
    slot.sampleStartSmpl = 1000;
    slot.sampleEndSmpl = 3500;
    slot.sampleSingleCycleSmpl = -(kSingleCycleFreeLockBase + 2500);
    OXO_EXPECT_EQ(SingleCycleFreeLockLength(slot.sampleSingleCycleSmpl), 2500);
    // No wave grid: POSITION is inert, the cycle reads 0.
    OXO_EXPECT_EQ(SingleCycleFrames(slot.sampleSingleCycleSmpl, 10000), 0);
    OXO_EXPECT_EQ(WaveCountForSlot(10000, slot.sampleSingleCycleSmpl), 0);
    OXO_EXPECT_EQ(LockedTrimLength(slot), 2500);

    MidiCCMappings mappings;
    mappings.cc[kMidiMapTrimStart] = 1;
    mappings.cc[kMidiMapTrimEnd] = 2;
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];

    // START to 5040: END follows at +2500, unsnapped.
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 1, 64, changes, 0), 1);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 5040);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 7540);
    // END to 2520: START follows at -2500.
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 2, 32, changes, 0), 1);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 2520);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 20);
    // START at 127: clamped so the pair stays inside the file.
    ApplyMappedCC(config, mappings, 0, 1, 127, changes, 0);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 7500);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 10000);
    // END at 0: clamped to the file start.
    ApplyMappedCC(config, mappings, 0, 2, 0, changes, 0);
    OXO_EXPECT_EQ(slot.sampleStartSmpl, 0);
    OXO_EXPECT_EQ(slot.sampleEndSmpl, 2500);
    // A lock the file cannot hold is no lock: plain trim rules again.
    slot.sampleLengthSmpl = 2000;
    OXO_EXPECT_EQ(LockedTrimLength(slot), 0);
}

// ---------------------------------------------------------------------------
// Same-sample CC + note: controls before notes (MidiEventOrder.hpp)
// ---------------------------------------------------------------------------

OXO_TEST(MidiDispatchOrderControlsBeforeNotesAtEqualTime) {
    // The adapters' sort key: (offset, rank). Controls rank before notes;
    // notes keep their relative order (a same-sample on-then-off blip must
    // stay a blip, not become a hanging note).
    struct Ev { int offset; unsigned status; int id; };
    std::vector<Ev> events = {
        {10, 0x90, 0}, {10, 0xB0, 1}, {10, 0x80, 2}, {10, 0xE0, 3}, {4, 0x90, 4}, {10, 0x90, 5},
    };
    std::stable_sort(events.begin(), events.end(), [](const Ev &a, const Ev &b) {
        if (a.offset != b.offset) return a.offset < b.offset;
        return MidiDispatchRank(MidiDispatchClassForStatus(a.status)) <
               MidiDispatchRank(MidiDispatchClassForStatus(b.status));
    });
    const int expected[] = {4, 1, 3, 0, 2, 5};
    for (size_t i = 0; i < events.size(); ++i) OXO_EXPECT_EQ(events[i].id, expected[i]);
    OXO_EXPECT_EQ((int)MidiDispatchClassForStatus(0x9F), (int)MidiDispatchClass::Note);
    OXO_EXPECT_EQ((int)MidiDispatchClassForStatus(0x83), (int)MidiDispatchClass::Note);
    OXO_EXPECT_EQ((int)MidiDispatchClassForStatus(0xB0), (int)MidiDispatchClass::Control);
    OXO_EXPECT_EQ((int)MidiDispatchClassForStatus(0xE0), (int)MidiDispatchClass::Control);
    OXO_EXPECT_EQ((int)MidiDispatchClassForStatus(0xD0), (int)MidiDispatchClass::Control);
}

OXO_TEST(MidiMapSameTickPositionCCThenNoteStartsInTheNewWave) {
    // Why the order matters: POSITION is read at note-on. CC first -> the
    // note starts in the requested wave; note first -> it starts in the old
    // wave and the CC only lands on the next note.
    EngineConfig config = MakeMapConfig();
    SlotConfig &slot = config.slots[0];
    slot.sampleLengthSmpl = 2560;
    slot.sampleSingleCycleSmpl = 256; // 10 waves
    SetSlotTrimToWave(slot, 0);
    std::vector<float> audio((size_t)2560, 0.5f);
    MidiCCMappings mappings;
    mappings.cc[kMidiMapWavePosition] = 1;
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];

    auto playheadAfterNoteOn = [&](bool ccFirst) {
        SamplerEngine engine;
        engine.SetHostSampleRate(44100.0);
        engine.SetConfig(config);
        engine.SetSlotSample(0, SampleData{audio.data(), (int)audio.size(), 44100.0});
        if (ccFirst) ApplyMappedCC(engine.MutableConfig(), mappings, 0, 1, 127, changes, 0);
        engine.NoteOn(0, 60);
        if (!ccFirst) ApplyMappedCC(engine.MutableConfig(), mappings, 0, 1, 127, changes, 0);
        float outL[16] = {}, outR[16] = {};
        engine.RenderAdd(outL, outR, 16);
        return engine.VoicePlayheadPosition(0, 0);
    };
    // CC 127 -> wave 9 = frames 2304..2560.
    OXO_EXPECT(playheadAfterNoteOn(true) >= 2304.0);
    OXO_EXPECT(playheadAfterNoteOn(false) < 256.0);
}

// ---------------------------------------------------------------------------
// Re-assert (config pushes must not stomp an active CC stream)
// ---------------------------------------------------------------------------

OXO_TEST(MidiMapReassertRestoresRecentCCOverStalePush) {
    MidiCCMappings mappings;
    mappings.cc[kMidiMapOutputLevel] = 2;

    // CC 2 = 0 arrives (gate closed) at t=1000...
    MidiMapRecentCC recent;
    recent.Record(mappings, 0, 2, 0, 1000);

    // ...then a UI knob drag pushes a config carrying the STALE level 100.
    EngineConfig pushed = MakeMapConfig();
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];
    const int count = ReassertRecentCCs(pushed, mappings, recent,
                                        1500, 88200, changes);
    OXO_EXPECT_EQ(count, 1);
    OXO_EXPECT_EQ(pushed.slots[0].outputLevel, 0); // gate stays closed
    OXO_EXPECT_EQ(changes[0].slotIndex, 0);
    OXO_EXPECT_EQ(changes[0].element, (int)kMidiMapOutputLevel);
    OXO_EXPECT_EQ(changes[0].value, 0);
}

OXO_TEST(MidiMapReassertExpiresOutsideWindow) {
    MidiCCMappings mappings;
    mappings.cc[kMidiMapOutputLevel] = 2;
    MidiMapRecentCC recent;
    recent.Record(mappings, 0, 2, 0, 1000);

    // Past the window the manual UI edit wins.
    EngineConfig pushed = MakeMapConfig();
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];
    OXO_EXPECT_EQ(ReassertRecentCCs(pushed, mappings, recent,
                                    1000 + 88201, 88200, changes), 0);
    OXO_EXPECT_EQ(pushed.slots[0].outputLevel, 100);
}

OXO_TEST(MidiMapReassertSkipsUnrecordedAndUnmapped) {
    MidiCCMappings mappings;
    mappings.cc[kMidiMapOutputLevel] = 2;
    MidiMapRecentCC recent;
    EngineConfig pushed = MakeMapConfig();
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];
    // Nothing recorded yet: nothing to re-assert.
    OXO_EXPECT_EQ(ReassertRecentCCs(pushed, mappings, recent, 0, 88200, changes), 0);

    // Recorded, but Clear() (mapping table replaced) forgets it.
    recent.Record(mappings, 0, 2, 0, 1000);
    recent.Clear();
    OXO_EXPECT_EQ(ReassertRecentCCs(pushed, mappings, recent,
                                    1000, 88200, changes), 0);

    // Recording ignores CCs that are mapped nowhere.
    recent.Record(mappings, 0, 74, 0, 1000);
    OXO_EXPECT_EQ(ReassertRecentCCs(pushed, mappings, recent,
                                    1000, 88200, changes), 0);
}

// ---------------------------------------------------------------------------
// Switch elements (MUTE / SOLO): bool fields, range {0, 1}
// ---------------------------------------------------------------------------

OXO_TEST(MidiMapSwitchElementsThresholdAtCC64) {
    // The plain linear scaling already lands the flip exactly on CC 64 — no
    // special case in ScaledValueForCC.
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapMute, 0), 0);
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapMute, 63), 0);
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapMute, 64), 1);
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapMute, 127), 1);
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapSolo, 63), 0);
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapSolo, 64), 1);
    OXO_EXPECT(IsSwitchMidiMapElement(kMidiMapMute));
    OXO_EXPECT(IsSwitchMidiMapElement(kMidiMapSolo));
    OXO_EXPECT(!IsSwitchMidiMapElement(kMidiMapFilterLpf));
}

OXO_TEST(MidiMapAppliesSwitchElementsToBoolFields) {
    EngineConfig config = MakeMapConfig();
    MidiCCMappings mappings;
    mappings.cc[kMidiMapMute] = 20;
    mappings.cc[kMidiMapSolo] = 21;
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];

    // Omni: the one slot answers every channel.
    int count = ApplyMappedCC(config, mappings, 0, 20, 127, changes, 0);
    OXO_EXPECT_EQ(count, 1);
    OXO_EXPECT(config.slots[0].mute);
    OXO_EXPECT_EQ(changes[0].slotIndex, 0);
    OXO_EXPECT_EQ(changes[0].element, (int)kMidiMapMute);
    OXO_EXPECT_EQ(changes[0].value, 1);

    // Below the threshold releases it; a repeat reports no change.
    count = ApplyMappedCC(config, mappings, 0, 20, 0, changes, 0);
    OXO_EXPECT_EQ(count, 1);
    OXO_EXPECT(!config.slots[0].mute);
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 20, 63, changes, 0), 0);

    // SOLO is its own field.
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 21, 100, changes, 0), 1);
    OXO_EXPECT(config.slots[0].solo);
    OXO_EXPECT(!config.slots[0].mute);
}

OXO_TEST(MidiMapReassertRestoresSwitchElement) {
    MidiCCMappings mappings;
    mappings.cc[kMidiMapMute] = 20;
    MidiMapRecentCC recent;
    recent.Record(mappings, 0, 20, 127, 1000); // muted by CC...

    // ...then a stale UI push carries mute = false.
    EngineConfig pushed = MakeMapConfig();
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];
    OXO_EXPECT_EQ(ReassertRecentCCs(pushed, mappings, recent, 1500, 88200, changes), 1);
    OXO_EXPECT(pushed.slots[0].mute);
    OXO_EXPECT_EQ(changes[0].element, (int)kMidiMapMute);
    OXO_EXPECT_EQ(changes[0].value, 1);
}

// ---------------------------------------------------------------------------
// Absolute elements (the 8 scene buttons): no slot, no channel
// ---------------------------------------------------------------------------

OXO_TEST(MidiMapSceneElementsAreAbsolute) {
    for (int scene = 0; scene < kMidiMapSceneCount; ++scene) {
        const int element = MidiMapElementForSceneIndex(scene);
        OXO_EXPECT(IsAbsoluteMidiMapElement(element));
        OXO_EXPECT_EQ(SceneIndexForMidiMapElement(element), scene);
    }
    OXO_EXPECT(!IsAbsoluteMidiMapElement(kMidiMapMute));
    OXO_EXPECT(!IsAbsoluteMidiMapElement(kMidiMapFilterLpf));
    OXO_EXPECT_EQ(SceneIndexForMidiMapElement(kMidiMapFilterLpf), -1);
    OXO_EXPECT_EQ(MidiMapElementForSceneIndex(kMidiMapSceneCount), -1);
    // Element ids must stay unique and non-empty (the persistence keys).
    for (int element = 0; element < kMidiMapElementCount; ++element) {
        OXO_EXPECT(MidiMapElementId(element)[0] != '\0');
    }
}

OXO_TEST(MidiMapRecordIsAnAbsoluteSwitch) {
    // RECORD owns no slot field, never launches a scene, and thresholds at 64.
    OXO_EXPECT(IsAbsoluteMidiMapElement(kMidiMapRecord));
    OXO_EXPECT_EQ(SceneIndexForMidiMapElement(kMidiMapRecord), -1);
    MidiCCMappings mappings;
    mappings.cc[kMidiMapRecord] = 20;
    OXO_EXPECT_EQ(RecordSwitchForCC(mappings, 20, 127), 1);
    OXO_EXPECT_EQ(RecordSwitchForCC(mappings, 20, 64), 1);
    OXO_EXPECT_EQ(RecordSwitchForCC(mappings, 20, 63), 0);
    OXO_EXPECT_EQ(RecordSwitchForCC(mappings, 20, 0), 0);
    OXO_EXPECT_EQ(RecordSwitchForCC(mappings, 21, 127), -1);
    OXO_EXPECT_EQ(SceneLaunchForCC(mappings, 20, 127), -1);
    // A mapped RECORD CC changes no slot field.
    EngineConfig config = MakeMapConfig();
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 20, 127, changes, 0), 0);
}

OXO_TEST(MidiMapSceneLaunchIgnoresChannelAndRelease) {
    MidiCCMappings mappings;
    mappings.cc[MidiMapElementForSceneIndex(2)] = 36;
    mappings.cc[MidiMapElementForSceneIndex(7)] = 43;

    // Press on ANY channel launches; the channel is not consulted at all.
    OXO_EXPECT_EQ(SceneLaunchForCC(mappings, 36, 127), 2);
    OXO_EXPECT_EQ(SceneLaunchForCC(mappings, 43, 64), 7);
    // Release (below the threshold) launches nothing.
    OXO_EXPECT_EQ(SceneLaunchForCC(mappings, 36, 63), -1);
    OXO_EXPECT_EQ(SceneLaunchForCC(mappings, 36, 0), -1);
    // Unmapped CCs and the "unassigned" marker.
    OXO_EXPECT_EQ(SceneLaunchForCC(mappings, 74, 127), -1);
    OXO_EXPECT_EQ(SceneLaunchForCC(mappings, 0, 127), -1);
    // Shared CC: the lowest scene wins, deterministically.
    mappings.cc[MidiMapElementForSceneIndex(5)] = 36;
    OXO_EXPECT_EQ(SceneLaunchForCC(mappings, 36, 127), 2);
}

OXO_TEST(MidiMapSceneCCTouchesNoSlotField) {
    // A scene CC must never fall through to a slot field (the enum's default
    // case would have aliased slot.coarse).
    EngineConfig config = MakeMapConfig();
    const EngineConfig before = config;
    MidiCCMappings mappings;
    mappings.cc[MidiMapElementForSceneIndex(0)] = 36;
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 36, 127, changes, 0), 0);
    for (int slot = 0; slot < kSlotCount; ++slot) {
        OXO_EXPECT_EQ(config.slots[slot].coarse, before.slots[slot].coarse);
        OXO_EXPECT(config.slots[slot].mute == before.slots[slot].mute);
    }

    // Same for the re-assert path (the CC does get recorded).
    MidiMapRecentCC recent;
    recent.Record(mappings, 0, 36, 127, 1000);
    OXO_EXPECT_EQ(ReassertRecentCCs(config, mappings, recent, 1500, 88200, changes), 0);
    OXO_EXPECT_EQ(config.slots[0].coarse, before.slots[0].coarse);
}

// ---------------------------------------------------------------------------
// Host automation (VST3 element parameters): native values, one named slot
// ---------------------------------------------------------------------------

OXO_TEST(MidiMapAutomationReassertKeepsNativeResolution) {
    MidiMapRecentAutomation recent;
    // A permille element: 743 is not reachable through a 7-bit CC.
    recent.Record(0, kMidiMapSampleStartPm, 743, 1000);
    recent.Record(0, kMidiMapMute, 1, 1000);

    EngineConfig pushed = MakeMapConfig();
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];
    const int count = ReassertRecentAutomation(pushed, recent, 1500, 88200, changes);
    OXO_EXPECT_EQ(count, 2);
    OXO_EXPECT_EQ(pushed.slots[0].sampleStartPm, 743);
    OXO_EXPECT(pushed.slots[0].mute);

    // Expired, and absolute elements have nothing to hold.
    OXO_EXPECT_EQ(ReassertRecentAutomation(pushed, recent, 1000 + 88201, 88200, changes), 0);
    MidiMapRecentAutomation scenes;
    scenes.Record(0, MidiMapElementForSceneIndex(3), 1, 1000);
    OXO_EXPECT_EQ(ReassertRecentAutomation(pushed, scenes, 1000, 88200, changes), 0);
}

// The editor drags COARSE -5 -> -4 -> -3 and announces each value; the host
// echoes them late, possibly coalesced. Every echo is swallowed with the older
// pending values; a value never announced is real automation.
OXO_TEST(MidiMapPendingEchoesSwallowEditorEchoesOnly) {
    MidiMapPendingEchoes pending;
    pending.Push(0, kMidiMapCoarse, -5);
    pending.Push(0, kMidiMapCoarse, -4);
    pending.Push(0, kMidiMapCoarse, -3);
    OXO_EXPECT(!pending.Consume(0, kMidiMapOctave, -3));   // other element
    OXO_EXPECT(!pending.Consume(0, kMidiMapCoarse, 7));    // never announced
    OXO_EXPECT(pending.Consume(0, kMidiMapCoarse, -4));    // coalesced past -5
    OXO_EXPECT(!pending.Consume(0, kMidiMapCoarse, -5));   // -5 went with it
    OXO_EXPECT(pending.Consume(0, kMidiMapCoarse, -3));
    OXO_EXPECT(!pending.Consume(0, kMidiMapCoarse, -3));   // consumed once

    // Full ring: the oldest announcement is dropped, the newest kept.
    for (int i = 0; i <= MidiMapPendingEchoes::kDepth; ++i) {
        pending.Push(0, kMidiMapFine, i);
    }
    OXO_EXPECT(!pending.Consume(0, kMidiMapFine, 0));
    OXO_EXPECT(pending.Consume(0, kMidiMapFine, MidiMapPendingEchoes::kDepth));
    OXO_EXPECT_EQ(pending.count[0][kMidiMapFine], 0);
}

OXO_TEST(MidiMapReassertMatchingValueReportsNoChange) {
    MidiCCMappings mappings;
    mappings.cc[kMidiMapOutputLevel] = 2;
    MidiMapRecentCC recent;
    recent.Record(mappings, 0, 2, 127, 1000); // CC says full level
    EngineConfig pushed = MakeMapConfig();    // push already carries 100
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];
    OXO_EXPECT_EQ(ReassertRecentCCs(pushed, mappings, recent,
                                    1000, 88200, changes), 0);
    OXO_EXPECT_EQ(pushed.slots[0].outputLevel, 100);
}

OXO_TEST(ReadSlotFieldForMidiMapElementCoversEveryKind) {
    SlotConfig slot;
    slot.filterLpf = 42;
    slot.filterBypass = true;
    slot.sampleLengthSmpl = 2560;
    slot.sampleSingleCycleSmpl = 256; // 10 waves
    SetSlotTrimToWave(slot, 9);
    OXO_EXPECT_EQ(ReadSlotFieldForMidiMapElement(slot, kMidiMapFilterLpf), 42);
    // FILTER's element is the ON state: bypass true reads 0.
    OXO_EXPECT_EQ(ReadSlotFieldForMidiMapElement(slot, kMidiMapFilterBypass), 0);
    OXO_EXPECT(WriteSlotFieldForMidiMapElement(slot, kMidiMapFilterBypass, 1));
    OXO_EXPECT(!slot.filterBypass);
    OXO_EXPECT(!WriteSlotFieldForMidiMapElement(slot, kMidiMapFilterBypass, 1));
    OXO_EXPECT_EQ(ReadSlotFieldForMidiMapElement(slot, kMidiMapFilterBypass), 1);
    OXO_EXPECT_EQ(ReadSlotFieldForMidiMapElement(slot, kMidiMapWavePosition), 1000);
    OXO_EXPECT_EQ(ReadSlotFieldForMidiMapElement(slot, kMidiMapScene1), 0);
    // Round trip through the permille: every wave reads back as itself.
    for (int wave = 0; wave < 10; ++wave) {
        SetSlotTrimToWave(slot, wave);
        const int permille = ReadSlotFieldForMidiMapElement(slot, kMidiMapWavePosition);
        OXO_EXPECT_EQ(WaveIndexForPermille(permille, 10), wave);
    }
}

// ---------------------------------------------------------------------------
// Pad sends (Oxo Drums' mixer SEND FX A / B / C): kit fields, per pad
// ---------------------------------------------------------------------------

OXO_TEST(MidiMapPadSendsDriveTheTargetPadsKitSend) {
    EngineConfig config = MakeMapConfig();
    MidiCCMappings mappings;
    mappings.cc[kMidiMapSendB] = 20;
    const int target = SlotIndexFor(2, 5);
    const SlotConfig before = config.slots[target];

    MidiMapChange changes[kSlotCount * kMidiMapElementCount];
    int count = ApplyMappedCC(config, mappings, 0, 20, 127, changes, target);
    OXO_EXPECT_EQ(count, 1);
    OXO_EXPECT_EQ(config.engineFx[2].sends[5][kFxDelay], 100);
    OXO_EXPECT_EQ(changes[0].slotIndex, target);
    OXO_EXPECT_EQ(changes[0].element, (int)kMidiMapSendB);
    OXO_EXPECT_EQ(changes[0].value, 100);
    // Only that pad's send B: the other sends, pads and kits stay at 0, and
    // no slot field moved (an unknown element falls back to `coarse`).
    OXO_EXPECT_EQ(config.engineFx[2].sends[5][kFxReverb], 0);
    OXO_EXPECT_EQ(config.engineFx[2].sends[4][kFxDelay], 0);
    OXO_EXPECT_EQ(config.engineFx[1].sends[5][kFxDelay], 0);
    OXO_EXPECT_EQ(config.slots[target].coarse, before.coarse);
    OXO_EXPECT_EQ(ReadConfigFieldForMidiMapElement(config, target, kMidiMapSendB), 100);
    OXO_EXPECT_EQ(ReadSlotFieldForMidiMapElement(config.slots[target], kMidiMapSendB), 0);
    OXO_EXPECT(!WriteSlotFieldForMidiMapElement(config.slots[target], kMidiMapSendB, 3));

    // Same value: nothing reported. CC 64 = half.
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 20, 127, changes, target), 0);
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 20, 64, changes, target), 1);
    OXO_EXPECT_EQ(config.engineFx[2].sends[5][kFxDelay], 50);
}

OXO_TEST(MidiMapReassertTargetsOneSlot) {
    // Oxo Drums: every pad on channel 1, the CCs drive the selected pad only
    // — a re-assert must not spread the value over the other 63.
    MidiCCMappings mappings;
    mappings.cc[kMidiMapOutputLevel] = 2;
    mappings.cc[kMidiMapSendA] = 3;
    MidiMapRecentCC recent;
    recent.Record(mappings, 0, 2, 0, 1000);
    recent.Record(mappings, 0, 3, 127, 1000);

    EngineConfig pushed;
    const int target = SlotIndexFor(1, 3);
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];
    const int count = ReassertRecentCCs(pushed, mappings, recent, 1500, 88200, changes, target);
    OXO_EXPECT_EQ(count, 2);
    OXO_EXPECT_EQ(pushed.slots[target].outputLevel, 0);
    OXO_EXPECT_EQ(pushed.engineFx[1].sends[3][kFxReverb], 100);
    OXO_EXPECT_EQ(pushed.slots[0].outputLevel, 100);
    OXO_EXPECT_EQ(pushed.engineFx[0].sends[3][kFxReverb], 0);
    OXO_EXPECT_EQ(ReassertRecentCCs(pushed, mappings, recent, 1500, 88200, changes, kSlotCount), 0);
}

OXO_TEST(MidiMapAutomationReassertCoversPadSends) {
    MidiMapRecentAutomation recent;
    const int slot = SlotIndexFor(3, 15);
    recent.Record(slot, kMidiMapSendC, 64, 1000);
    EngineConfig pushed; // a stale push: the send back at 0
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];
    OXO_EXPECT_EQ(ReassertRecentAutomation(pushed, recent, 1500, 88200, changes), 1);
    OXO_EXPECT_EQ(pushed.engineFx[3].sends[15][kFxPhaser], 64);
    OXO_EXPECT_EQ(changes[0].slotIndex, slot);
    OXO_EXPECT_EQ(changes[0].element, (int)kMidiMapSendC);
}

OXO_TEST(MidiMapGlobalElementsAreAbsoluteWithUniqueIdsAndRanges) {
    // Master + 4 track levels + 4 track mutes + 8 scenes are all global & absolute.
    OXO_EXPECT(IsGlobalMidiMapElement(kMidiMapMasterOutput));
    OXO_EXPECT(IsGlobalConfigMidiMapElement(kMidiMapMasterOutput));
    OXO_EXPECT(IsAbsoluteMidiMapElement(kMidiMapMasterOutput));
    for (int e = 0; e < kEngineCount; ++e) {
        const int lvl = MidiMapElementForTrackLevel(e);
        const int mute = MidiMapElementForTrackMute(e);
        OXO_EXPECT_EQ(TrackLevelEngineForMidiMapElement(lvl), e);
        OXO_EXPECT_EQ(TrackMuteEngineForMidiMapElement(mute), e);
        OXO_EXPECT(IsGlobalMidiMapElement(lvl));
        OXO_EXPECT(IsGlobalConfigMidiMapElement(lvl));
        OXO_EXPECT(IsAbsoluteMidiMapElement(lvl));
        OXO_EXPECT(IsGlobalMidiMapElement(mute));
        OXO_EXPECT(IsGlobalConfigMidiMapElement(mute));
        OXO_EXPECT(IsAbsoluteMidiMapElement(mute));
        OXO_EXPECT_EQ(ScaledValueForCC(lvl, 0), -48);
        OXO_EXPECT_EQ(ScaledValueForCC(lvl, 127), 12);
        OXO_EXPECT_EQ(ScaledValueForCC(mute, 0), 0);
        OXO_EXPECT_EQ(ScaledValueForCC(mute, 63), 0);
        OXO_EXPECT_EQ(ScaledValueForCC(mute, 64), 1);
        OXO_EXPECT_EQ(ScaledValueForCC(mute, 127), 1);
    }
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapMasterOutput, 0), -48);
    OXO_EXPECT_EQ(ScaledValueForCC(kMidiMapMasterOutput, 127), 12);
    OXO_EXPECT_EQ(MidiMapElementForTrackLevel(kEngineCount), -1);
    OXO_EXPECT_EQ(MidiMapElementForTrackMute(kEngineCount), -1);
    OXO_EXPECT(!IsGlobalMidiMapElement(kMidiMapFilterLpf));
    OXO_EXPECT(!IsGlobalMidiMapElement(kMidiMapSendA));

    // All element IDs are non-empty and pairwise unique.
    for (int a = 0; a < kMidiMapElementCount; ++a) {
        const std::string idA = MidiMapElementId(a);
        OXO_EXPECT(!idA.empty());
        for (int b = a + 1; b < kMidiMapElementCount; ++b) {
            OXO_EXPECT(idA != MidiMapElementId(b));
        }
    }

    // Global elements never touch any slot field via ApplyMappedCC.
    EngineConfig config = MakeMapConfig();
    const EngineConfig before = config;
    MidiCCMappings mappings;
    mappings.cc[kMidiMapMasterOutput] = 20;
    mappings.cc[kMidiMapTrack1Level] = 21;
    mappings.cc[kMidiMapTrack1Mute] = 22;
    MidiMapChange changes[kSlotCount * kMidiMapElementCount];
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 20, 127, changes, 0), 0);
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 21, 0, changes, 0), 0);
    OXO_EXPECT_EQ(ApplyMappedCC(config, mappings, 0, 22, 127, changes, 0), 0);
    OXO_EXPECT_EQ(config.slots[0].coarse, before.slots[0].coarse);
    OXO_EXPECT(config.slots[0].mute == before.slots[0].mute);
}

OXO_TEST(MidiMapSceneLaunchEdgeOnlyFiresOnRisingEdge) {
    MidiCCMappings mappings;
    mappings.cc[MidiMapElementForSceneIndex(3)] = 40;
    // Rising edge (< 64 -> >= 64) fires.
    OXO_EXPECT_EQ(SceneLaunchForCCEdge(mappings, 40, 0, 64), 3);
    OXO_EXPECT_EQ(SceneLaunchForCCEdge(mappings, 40, 63, 127), 3);
    // Already high (>= 64 -> >= 64) does NOT re-fire.
    OXO_EXPECT_EQ(SceneLaunchForCCEdge(mappings, 40, 64, 127), -1);
    OXO_EXPECT_EQ(SceneLaunchForCCEdge(mappings, 40, 127, 64), -1);
    // Falling edge / low values do NOT fire.
    OXO_EXPECT_EQ(SceneLaunchForCCEdge(mappings, 40, 127, 0), -1);
    OXO_EXPECT_EQ(SceneLaunchForCCEdge(mappings, 40, 64, 63), -1);
    OXO_EXPECT_EQ(SceneLaunchForCCEdge(mappings, 40, 0, 63), -1);
}
