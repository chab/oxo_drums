// Multi-pad sampler edits through OxoDrumsDocumentEngine (knobs relative +
// clamp, SampleDelay cubic knob space, absolute toggles, relative trim %
// skipping empty pads & preserving single-cycle lock, batch choke, batch
// clear, single-step undo & redo).

#include "TestFramework.hpp"

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "../EngineCore/SamplePresetCodec.hpp"
#include "../EngineCore/SampleWaveCodec.hpp"
#include "../OxoDrumsAudioUnit/DSP/OxoDrumsDocumentEngine.hpp"
#include "../OxoDrumsVST3/source/OxoDrumsParamIDs.h"

#include <set>

namespace {

struct EngineFixture {
    std::unique_ptr<OxoDrumsAudioUnitDSPKernel> kernel;
    std::unique_ptr<OxoDrumsDocumentEngine> engine;

    EngineFixture()
        : kernel(std::make_unique<OxoDrumsAudioUnitDSPKernel>()),
          engine(std::make_unique<OxoDrumsDocumentEngine>(kernel.get())) {
        kernel->initialize(2, 48000.0);
    }
};

std::vector<std::uint8_t> MakeTestWav(int frames) {
    std::vector<float> pcm((std::size_t)frames, 0.25f);
    return oxo::sampler::SampleWaveCodec::WavData(pcm, 48000, 1);
}

oxo::sampler::SamplePresetSlotDoc ReadPadSlot(OxoDrumsDocumentEngine &engine, int pad) {
    engine.SetSelectedPad(0, pad);
    const int size = engine.PresetBlobSize();
    std::vector<std::uint8_t> blob((std::size_t)std::max(size, 0));
    if (size > 0) engine.CopyPresetBlob(blob.data(), size);
    oxo::sampler::SamplePresetDoc preset;
    std::string unsupported;
    const auto status = oxo::sampler::DecodeSamplePreset(blob.data(), blob.size(), preset, unsupported);
    if (status != oxo::sampler::SamplePresetDecodeStatus::kSuccess) return {};
    return preset.slots[0];
}

void WritePadSlot(OxoDrumsDocumentEngine &engine, int pad, const oxo::sampler::SamplePresetSlotDoc &slot) {
    engine.SetSelectedPad(0, pad);
    oxo::sampler::SamplePresetDoc preset;
    preset.slots[0] = slot;
    const std::string json = oxo::sampler::EncodeSamplePresetJSON(preset);
    engine.PushPresetBlob(reinterpret_cast<const std::uint8_t *>(json.data()), (int)json.size());
}

} // namespace

OXO_TEST(MultiPadRelativeKnobGestureClampsAndUndoesAsOneStep) {
    EngineFixture fx;
    OxoDrumsDocumentEngine &engine = *fx.engine;

    auto s0 = ReadPadSlot(engine, 0);
    s0.filterLpf = 20;
    s0.outputSampleDelay = oxo::sampler::SampleDelayForKnobPosition(-200);
    WritePadSlot(engine, 0, s0);

    auto s1 = ReadPadSlot(engine, 1);
    s1.filterLpf = oxo::sampler::kFilterFineMax - 10;
    s1.outputSampleDelay = oxo::sampler::SampleDelayForKnobPosition(800);
    WritePadSlot(engine, 1, s1);

    auto s2 = ReadPadSlot(engine, 2);
    s2.filterLpf = 50;
    WritePadSlot(engine, 2, s2);

    const int depthBefore = engine.HistoryUndoDepth();
    const int mask = (1 << 0) | (1 << 1);

    // Gesture with multiple drag updates must apply delta from gesture start,
    // clamp independently per pad, and collapse to ONE undo step.
    engine.PatternEdit(0, OxoDrumsPatternPadsParamGesture, 0, 0, 0, 0, 0);
    engine.PatternEdit(0, OxoDrumsPatternEditPadsParam, mask, OxoDrumsPadParamFilterLpf,
                       OxoDrumsPadParamRelativeFromGesture, 10, 0);
    engine.PatternEdit(0, OxoDrumsPatternEditPadsParam, mask, OxoDrumsPadParamFilterLpf,
                       OxoDrumsPadParamRelativeFromGesture, 25, 0);
    engine.PatternEdit(0, OxoDrumsPatternPadsParamGesture, 1, 0, 0, 0, 0);

    OXO_EXPECT_EQ(engine.HistoryUndoDepth(), depthBefore + 1);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 0).filterLpf, 45);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 1).filterLpf, oxo::sampler::kFilterFineMax); // clamped
    OXO_EXPECT_EQ(ReadPadSlot(engine, 2).filterLpf, 50); // untouched

    // Sample delay moves relatively in cubic knob-position space (-1000..1000).
    engine.PatternEdit(0, OxoDrumsPatternPadsParamGesture, 0, 0, 0, 0, 0);
    engine.PatternEdit(0, OxoDrumsPatternEditPadsParam, mask, OxoDrumsPadParamOutputSampleDelay,
                       OxoDrumsPadParamRelativeFromGesture, 300, 0);
    engine.PatternEdit(0, OxoDrumsPatternPadsParamGesture, 1, 0, 0, 0, 0);

    OXO_EXPECT_EQ(ReadPadSlot(engine, 0).outputSampleDelay, oxo::sampler::SampleDelayForKnobPosition(100));
    OXO_EXPECT_EQ(ReadPadSlot(engine, 1).outputSampleDelay, oxo::sampler::SampleDelayForKnobPosition(1000));

    // Wheel nudge (relative incremental) & double-click reset (absolute).
    engine.PatternEdit(0, OxoDrumsPatternEditPadsParam, mask, OxoDrumsPadParamFilterLpf,
                       OxoDrumsPadParamRelativeNudge, -10, 0);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 0).filterLpf, 35);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 1).filterLpf, oxo::sampler::kFilterFineMax - 10);

    engine.PatternEdit(0, OxoDrumsPatternEditPadsParam, mask, OxoDrumsPadParamFilterLpf,
                       OxoDrumsPadParamAbsolute, oxo::sampler::kFilterFineMax, 0);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 0).filterLpf, oxo::sampler::kFilterFineMax);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 1).filterLpf, oxo::sampler::kFilterFineMax);

    // Undo back to before the LPF gesture (4 steps: absolute, nudge, delay, lpf).
    OXO_EXPECT(engine.HistoryUndo());
    OXO_EXPECT_EQ(ReadPadSlot(engine, 0).filterLpf, 35);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 1).filterLpf, oxo::sampler::kFilterFineMax - 10);

    OXO_EXPECT(engine.HistoryUndo()); // undo nudge
    OXO_EXPECT(engine.HistoryUndo()); // undo delay
    OXO_EXPECT_EQ(ReadPadSlot(engine, 0).outputSampleDelay, oxo::sampler::SampleDelayForKnobPosition(-200));
    OXO_EXPECT_EQ(ReadPadSlot(engine, 1).outputSampleDelay, oxo::sampler::SampleDelayForKnobPosition(800));

    OXO_EXPECT(engine.HistoryUndo()); // undo LPF gesture
    OXO_EXPECT_EQ(ReadPadSlot(engine, 0).filterLpf, 20);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 1).filterLpf, oxo::sampler::kFilterFineMax - 10);

    OXO_EXPECT(engine.HistoryRedo());
    OXO_EXPECT_EQ(ReadPadSlot(engine, 0).filterLpf, 45);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 1).filterLpf, oxo::sampler::kFilterFineMax);
}

OXO_TEST(MultiPadAbsoluteTogglesAndChokeGroup) {
    EngineFixture fx;
    OxoDrumsDocumentEngine &engine = *fx.engine;

    const int mask = (1 << 0) | (1 << 3);
    engine.PatternEdit(0, OxoDrumsPatternEditPadsParam, mask, OxoDrumsPadParamFilterBypass,
                       OxoDrumsPadParamAbsolute, 0, 0);
    engine.PatternEdit(0, OxoDrumsPatternEditPadsParam, mask, OxoDrumsPadParamFilterLpfSlopeDb,
                       OxoDrumsPadParamAbsolute, oxo::sampler::kLpfSlopeBp, 0);
    engine.PatternEdit(0, OxoDrumsPatternEditPadsParam, mask, OxoDrumsPadParamOneShot,
                       OxoDrumsPadParamAbsolute, 0, 0);
    engine.PatternEdit(0, OxoDrumsPatternEditPadsParam, mask, OxoDrumsPadParamEqOn,
                       OxoDrumsPadParamAbsolute, 1, 0);
    engine.PatternEdit(0, OxoDrumsPatternEditPadsParam, mask, OxoDrumsPadParamChokeGroup,
                       OxoDrumsPadParamAbsolute, 5, 0);

    for (int pad : {0, 3}) {
        const auto s = ReadPadSlot(engine, pad);
        OXO_EXPECT(!s.filterBypass);
        OXO_EXPECT_EQ(s.filterLpfSlopeDb, oxo::sampler::kLpfSlopeBp);
        OXO_EXPECT(!s.oneShot);
        OXO_EXPECT(s.eqOn);
    }
    // Untouched pad stays at defaults.
    const auto untouched = ReadPadSlot(engine, 1);
    OXO_EXPECT(untouched.filterBypass);
    OXO_EXPECT(untouched.oneShot);
    OXO_EXPECT(!untouched.eqOn);

    // Choke group shows up in the document summary for both pads 0 and 3.
    const int sumSize = engine.SummarySize();
    std::string sumStr((std::size_t)sumSize, '\0');
    engine.CopySummary(reinterpret_cast<std::uint8_t *>(sumStr.data()), sumSize);
    const nlohmann::json summary = nlohmann::json::parse(sumStr);
    const auto &pads = summary["engines"][0]["pads"];
    OXO_EXPECT_EQ(pads[0]["choke_group"].get<int>(), 5);
    OXO_EXPECT_EQ(pads[3]["choke_group"].get<int>(), 5);
    OXO_EXPECT_EQ(pads[1]["choke_group"].get<int>(), 0);

    // Undo choke group restores 0 for both pads in one step.
    OXO_EXPECT(engine.HistoryUndo());
    const int sumSize2 = engine.SummarySize();
    std::string sumStr2((std::size_t)sumSize2, '\0');
    engine.CopySummary(reinterpret_cast<std::uint8_t *>(sumStr2.data()), sumSize2);
    const nlohmann::json summary2 = nlohmann::json::parse(sumStr2);
    OXO_EXPECT_EQ(summary2["engines"][0]["pads"][0]["choke_group"].get<int>(), 0);
    OXO_EXPECT_EQ(summary2["engines"][0]["pads"][3]["choke_group"].get<int>(), 0);
}

OXO_TEST(MultiPadRelativeTrimPercentageSkipsEmptyAndPreservesSingleCycleLock) {
    EngineFixture fx;
    OxoDrumsDocumentEngine &engine = *fx.engine;

    const auto wav10k = MakeTestWav(10000);
    const auto wav4k = MakeTestWav(4000);
    const auto wav8k = MakeTestWav(8000);
    engine.LoadPadSample(0, wav10k.data(), (int)wav10k.size(), "Kick");
    engine.LoadPadSample(1, wav4k.data(), (int)wav4k.size(), "Snare");
    // Pad 2 intentionally empty.
    engine.LoadPadSample(3, wav8k.data(), (int)wav8k.size(), "Wave");

    auto s3 = ReadPadSlot(engine, 3);
    s3.sampleSingleCycleSmpl = 256;
    s3.sampleStartSmpl = 512;
    s3.sampleEndSmpl = 768;
    WritePadSlot(engine, 3, s3);

    const int mask = (1 << 0) | (1 << 1) | (1 << 2) | (1 << 3);
    const int depthBefore = engine.HistoryUndoDepth();

    // +10% trim start relative move.
    engine.PatternEdit(0, OxoDrumsPatternPadsParamGesture, 0, 0, 0, 0, 0);
    engine.PatternEdit(0, OxoDrumsPatternEditPadsParam, mask, OxoDrumsPadParamTrimStartRatio,
                       OxoDrumsPadParamRelativeFromGesture, OXO_DRUMS_TRIM_RATIO_SCALE / 10, 0);
    engine.PatternEdit(0, OxoDrumsPatternPadsParamGesture, 1, 0, 0, 0, 0);

    OXO_EXPECT_EQ(engine.HistoryUndoDepth(), depthBefore + 1);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 0).sampleStartSmpl, 1000);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 1).sampleStartSmpl, 400);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 2).sampleStartSmpl, 0); // empty pad skipped

    const auto lockedAfter = ReadPadSlot(engine, 3);
    OXO_EXPECT_EQ(lockedAfter.sampleEndSmpl - lockedAfter.sampleStartSmpl, 256); // locked width preserved
    OXO_EXPECT(lockedAfter.sampleStartSmpl > 512);

    // Single undo restores all pads' trim markers.
    OXO_EXPECT(engine.HistoryUndo());
    OXO_EXPECT_EQ(ReadPadSlot(engine, 0).sampleStartSmpl, 0);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 1).sampleStartSmpl, 0);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 3).sampleStartSmpl, 512);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 3).sampleEndSmpl, 768);
}

OXO_TEST(MultiPadClearClearsMaskedPadsInOneUndoStep) {
    EngineFixture fx;
    OxoDrumsDocumentEngine &engine = *fx.engine;

    const auto wav = MakeTestWav(1024);
    engine.LoadPadSample(0, wav.data(), (int)wav.size(), "Kick");
    engine.LoadPadSample(1, wav.data(), (int)wav.size(), "Snare");
    engine.LoadPadSample(2, wav.data(), (int)wav.size(), "Hat");

    const int depthBefore = engine.HistoryUndoDepth();
    const int mask = (1 << 0) | (1 << 2);
    engine.PatternEdit(0, OxoDrumsPatternClearPads, mask, 0, 0, 0, 0);

    OXO_EXPECT_EQ(engine.HistoryUndoDepth(), depthBefore + 1);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 0).sampleLengthSmpl, 0);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 1).sampleLengthSmpl, 1024); // untouched
    OXO_EXPECT_EQ(ReadPadSlot(engine, 2).sampleLengthSmpl, 0);

    OXO_EXPECT(engine.HistoryUndo());
    OXO_EXPECT_EQ(ReadPadSlot(engine, 0).sampleLengthSmpl, 1024);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 1).sampleLengthSmpl, 1024);
    OXO_EXPECT_EQ(ReadPadSlot(engine, 2).sampleLengthSmpl, 1024);
}

OXO_TEST(DrumsAutoParamsMetadataAndIDsAreCompleteUniqueAndStable) {
    int activeCount = 0;
    std::set<std::int32_t> seenIDs;
    for (int index = 0; index < oxo::drums::kDrumsAutoParamCount; ++index) {
        const bool active = oxo::drums::IsActiveDrumsAutoParam(index);
        const std::int32_t id = oxo::DrumsAutoParamID(index);
        if (!active) {
            OXO_EXPECT_EQ(id, -1);
            continue;
        }
        ++activeCount;
        OXO_EXPECT(id >= 0);
        OXO_EXPECT(seenIDs.insert(id).second);
        OXO_EXPECT(!oxo::IsMidiProxyParamID(id));
        OXO_EXPECT(!oxo::IsElementParamID(id));
        OXO_EXPECT(oxo::IsDrumsAutoParamID(id));
        OXO_EXPECT_EQ(oxo::DrumsAutoIndexFromParamID(id), index);
        const auto range = oxo::drums::DrumsAutoParamRange(index);
        OXO_EXPECT(range.hi > range.lo);
        OXO_EXPECT(range.def >= range.lo && range.def <= range.hi);
        char title[64] = {};
        oxo::drums::FormatDrumsAutoParamTitle(index, title, sizeof(title));
        OXO_EXPECT(title[0] != '\0');
    }
    // 3 global (Scene, Master Level, Swing) + 4x4 track + 4x3x10 Kit Send FX = 139.
    OXO_EXPECT_EQ(activeCount, 139);
    OXO_EXPECT_EQ(oxo::DrumsAutoParamID(oxo::drums::kDrumsAutoScene), 200000);
    OXO_EXPECT_EQ(oxo::DrumsAutoParamID(oxo::drums::kDrumsAutoMasterOutput), 200001);
    OXO_EXPECT_EQ(oxo::DrumsAutoParamID(oxo::drums::kDrumsAutoSwing), 200002);
    // Unused FX self-sends stay inactive.
    OXO_EXPECT(!oxo::drums::IsActiveDrumsAutoParam(oxo::drums::DrumsAutoKitFxIndex(0, 0, oxo::sampler::kFxParamSendTo + 0)));
    OXO_EXPECT(!oxo::drums::IsActiveDrumsAutoParam(oxo::drums::DrumsAutoKitFxIndex(1, 1, oxo::sampler::kFxParamSendTo + 1)));
    OXO_EXPECT(!oxo::drums::IsActiveDrumsAutoParam(oxo::drums::DrumsAutoKitFxIndex(2, 2, oxo::sampler::kFxParamSendTo + 2)));
}

OXO_TEST(DrumsAutoKernelToDocumentAndEchoSuppressionRoundTrip) {
    EngineFixture fx;
    OxoDrumsAudioUnitDSPKernel &kernel = *fx.kernel;
    OxoDrumsDocumentEngine &engine = *fx.engine;

    struct SinkLog {
        std::vector<std::pair<int, int>> edits;
        std::vector<std::pair<int, int>> syncs;
    } log;
    engine.SetDrumsParameterSinks(
        &log,
        [](void *ctx, int index, int value) { static_cast<SinkLog *>(ctx)->edits.push_back({index, value}); },
        [](void *ctx, int index, int value) { static_cast<SinkLog *>(ctx)->syncs.push_back({index, value}); });

    // Seed baseline summary + controller sync.
    engine.SyncKernelEdits();
    (void)engine.SummarySize();
    log.edits.clear();
    log.syncs.clear();

    // 1. Render-thread automation for Master, Swing, Track 2 mixer, Track 3 Delay, Track 1 Pattern, Scene.
    const int trk2Level = oxo::drums::DrumsAutoTrackIndex(1, oxo::drums::kDrumsTrackFieldLevel);
    const int trk2Mute = oxo::drums::DrumsAutoTrackIndex(1, oxo::drums::kDrumsTrackFieldMute);
    const int trk2Solo = oxo::drums::DrumsAutoTrackIndex(1, oxo::drums::kDrumsTrackFieldSolo);
    const int trk1Pattern = oxo::drums::DrumsAutoTrackIndex(0, oxo::drums::kDrumsTrackFieldPattern);
    const int trk3DelayFb = oxo::drums::DrumsAutoKitFxIndex(2, oxo::sampler::kFxDelay, oxo::sampler::kDelayFeedback);

    // Pre-configure Scene 2 so every track uses pattern 5 (verifies Scene launch updates patterns too).
    engine.PatternEdit(0, OxoDrumsPatternSetScenePatterns, 2, 5, 0, 0, 0);
    engine.SyncKernelEdits();
    log.edits.clear();
    log.syncs.clear();

    const std::uint64_t revBefore = engine.DocumentRevision();
    kernel.applyDrumsAutomationValue(oxo::drums::kDrumsAutoMasterOutput, -12);
    kernel.applyDrumsAutomationValue(oxo::drums::kDrumsAutoSwing, 63);
    kernel.applyDrumsAutomationValue(trk2Level, -9);
    kernel.applyDrumsAutomationValue(trk2Mute, 1);
    kernel.applyDrumsAutomationValue(trk2Solo, 1);
    kernel.applyDrumsAutomationValue(trk3DelayFb, 77);
    kernel.applyDrumsAutomationValue(oxo::drums::kDrumsAutoScene, 2);
    kernel.applyDrumsAutomationValue(trk1Pattern, 7);
    OXO_EXPECT(kernel.hasDirtySequencerAutomation());

    engine.SyncKernelEdits();
    OXO_EXPECT(!kernel.hasDirtySequencerAutomation());
    OXO_EXPECT(engine.DocumentRevision() > revBefore);

    const int sumSize = engine.SummarySize();
    std::string sumStr((std::size_t)sumSize, '\0');
    engine.CopySummary(reinterpret_cast<std::uint8_t *>(sumStr.data()), sumSize);
    const nlohmann::json summary = nlohmann::json::parse(sumStr);
    OXO_EXPECT_EQ(summary["master_output_db"].get<int>(), -12);
    OXO_EXPECT_EQ(summary["swing"].get<int>(), 63);
    OXO_EXPECT_EQ(summary["selected_scene"].get<int>(), 2);
    OXO_EXPECT_EQ(summary["engines"][0]["current_pattern"].get<int>(), 7);
    OXO_EXPECT_EQ(summary["engines"][1]["level_db"].get<int>(), -9);
    OXO_EXPECT_EQ(summary["engines"][1]["mute"].get<bool>(), true);
    OXO_EXPECT_EQ(summary["engines"][1]["solo"].get<bool>(), true);
    OXO_EXPECT_EQ(summary["engines"][1]["current_pattern"].get<int>(), 5);
    OXO_EXPECT_EQ(summary["engines"][2]["fx"]["params"][oxo::sampler::kFxDelay][oxo::sampler::kDelayFeedback].get<int>(), 77);
    OXO_EXPECT(log.edits.empty());
    OXO_EXPECT(!log.syncs.empty());

    // 2. Stale panel config push must NOT clobber automated Master Output; a genuine Master drag DOES report edit.
    std::array<std::int32_t, oxo::drums::DocumentHost::kSimpleBufferCount> panelBuf{};
    panelBuf[1] = -12; // matches lastPanelMasterOutputDb captured in SummarySize
    engine.PanelApplyConfig(panelBuf.data(), (int)panelBuf.size());
    OXO_EXPECT_EQ(engine.Document().MasterOutputDb(), -12);
    OXO_EXPECT(log.edits.empty());

    panelBuf[1] = -3; // user dragged master knob to -3 dB
    engine.PanelApplyConfig(panelBuf.data(), (int)panelBuf.size());
    OXO_EXPECT_EQ(engine.Document().MasterOutputDb(), -3);
    OXO_EXPECT_EQ(log.edits.size(), (std::size_t)1);
    OXO_EXPECT_EQ(log.edits[0].first, oxo::drums::kDrumsAutoMasterOutput);
    OXO_EXPECT_EQ(log.edits[0].second, -3);

    // 3. User PatternEdit fires drumsParameterEdit; pending echo suppresses matching host echo.
    log.edits.clear();
    engine.PatternEdit(1, OxoDrumsPatternSetEngineLevel, -4, 0, 0, 0, 0);
    OXO_EXPECT_EQ(log.edits.size(), (std::size_t)1);
    OXO_EXPECT_EQ(log.edits[0].first, trk2Level);
    OXO_EXPECT_EQ(log.edits[0].second, -4);

    // Echo of -4 is swallowed; a new host value of -18 applies.
    kernel.expectDrumsAutomationEcho(trk2Level, -4);
    kernel.applyDrumsAutomationValue(trk2Level, -4);
    engine.SyncKernelEdits();
    OXO_EXPECT_EQ(engine.Document().AllDrumsAutoParams()[(std::size_t)trk2Level], -4);

    kernel.applyDrumsAutomationValue(trk2Level, -18);
    engine.SyncKernelEdits();
    OXO_EXPECT_EQ(engine.Document().AllDrumsAutoParams()[(std::size_t)trk2Level], -18);
}

OXO_TEST(GlobalMidiLearnCCAppliesAndReasserts) {
    oxo::sampler::EngineConfig config = oxo::drums::BuildEngineConfig(oxo::drums::MakeDefaultPreset());
    oxo::sampler::MidiCCMappings mappings;
    mappings.cc[oxo::sampler::kMidiMapMasterOutput] = 20;
    mappings.cc[oxo::sampler::kMidiMapTrack1Level] = 21;
    mappings.cc[oxo::sampler::kMidiMapTrack2Mute] = 22;

    oxo::drums::DrumsAutoChange changes[oxo::sampler::kMidiMapElementCount];
    OXO_EXPECT_EQ(oxo::drums::ApplyGlobalMappedCC(config, mappings, 20, 127, changes), 1);
    OXO_EXPECT_EQ(config.masterOutputDb, 12);
    OXO_EXPECT_EQ(changes[0].index, oxo::drums::kDrumsAutoMasterOutput);
    OXO_EXPECT_EQ(changes[0].value, 12);

    OXO_EXPECT_EQ(oxo::drums::ApplyGlobalMappedCC(config, mappings, 21, 0, changes), 1);
    OXO_EXPECT_EQ(config.engineLevelDb[0], -48);

    // Follow threshold: >= 64 muted, < 64 unmuted.
    OXO_EXPECT_EQ(oxo::drums::ApplyGlobalMappedCC(config, mappings, 22, 63, changes), 0);
    OXO_EXPECT(!config.engineMute[1]);
    OXO_EXPECT_EQ(oxo::drums::ApplyGlobalMappedCC(config, mappings, 22, 64, changes), 1);
    OXO_EXPECT(config.engineMute[1]);
    OXO_EXPECT_EQ(oxo::drums::ApplyGlobalMappedCC(config, mappings, 22, 127, changes), 0);
    OXO_EXPECT(config.engineMute[1]);
    OXO_EXPECT_EQ(oxo::drums::ApplyGlobalMappedCC(config, mappings, 22, 0, changes), 1);
    OXO_EXPECT(!config.engineMute[1]);

    // Re-assert over a stale config push within window, expire past window.
    oxo::sampler::MidiMapRecentCC recent;
    recent.Record(mappings, 5, 20, 127, 1000);
    recent.Record(mappings, 9, 21, 0, 1000);
    recent.Record(mappings, 3, 22, 127, 1000);
    oxo::sampler::EngineConfig pushed = oxo::drums::BuildEngineConfig(oxo::drums::MakeDefaultPreset());
    const int reasserted = oxo::drums::ReassertRecentGlobalCCs(pushed, mappings, recent, 2000, 88200, changes);
    OXO_EXPECT_EQ(reasserted, 3);
    OXO_EXPECT_EQ(pushed.masterOutputDb, 12);
    OXO_EXPECT_EQ(pushed.engineLevelDb[0], -48);
    OXO_EXPECT(pushed.engineMute[1]);

    oxo::sampler::EngineConfig expired = oxo::drums::BuildEngineConfig(oxo::drums::MakeDefaultPreset());
    OXO_EXPECT_EQ(oxo::drums::ReassertRecentGlobalCCs(expired, mappings, recent, 200000, 88200, changes), 0);
}

OXO_TEST(GlobalMidiLearnEndToEndKernelToDocumentAndSceneLaunch) {
    EngineFixture fx;
    OxoDrumsAudioUnitDSPKernel &kernel = *fx.kernel;
    OxoDrumsDocumentEngine &engine = *fx.engine;

    // Select a different track/pad (Track 3, Pad 12) to prove globals ignore selection & channel.
    engine.SetSelectedPad(2, 11);
    // Configure Scene 3 (index 2) to use pattern 4 on every track.
    engine.PatternEdit(0, OxoDrumsPatternSetScenePatterns, 2, 4, 0, 0, 0);
    engine.SyncKernelEdits();
    const int undoBefore = engine.HistoryUndoDepth();

    // Load global MIDI mappings into the kernel and pump one silent block to consume mailbox.
    std::array<std::int32_t, oxo::sampler::kMidiMapElementCount> ccBuf{};
    ccBuf[(std::size_t)oxo::sampler::kMidiMapMasterOutput] = 20;
    ccBuf[(std::size_t)oxo::sampler::kMidiMapTrack1Level] = 21;
    ccBuf[(std::size_t)oxo::sampler::kMidiMapTrack2Mute] = 22;
    ccBuf[(std::size_t)oxo::sampler::kMidiMapScene3] = 23;
    OXO_EXPECT(kernel.applyMidiMappings(ccBuf.data(), (int32_t)ccBuf.size()));

    float outL[64] = {}, outR[64] = {};
    float *outs[2] = {outL, outR};
    kernel.process(std::span<float const *>{}, std::span<float *>{outs, 2}, 0, 64);

    auto sendCC = [&](int ch, int cc, int val) {
        MIDIUniversalMessage msg{};
        msg.type = kMIDIMessageTypeChannelVoice2;
        msg.channelVoice2.channel = (uint8_t)(ch & 0x0F);
        msg.channelVoice2.status = kMIDICVStatusControlChange;
        msg.channelVoice2.controlChange.index = (uint8_t)(cc & 0x7F);
        msg.channelVoice2.controlChange.data = (uint32_t)(val & 0x7F) << 25;
        kernel.handleMIDI2VoiceMessage(msg, true);
    };

    // Send global CCs on arbitrary channels (ch 10, 7, 15, 4).
    sendCC(9, 20, 127);  // Master -> +12 dB
    sendCC(6, 21, 0);    // Track 1 Level -> -48 dB
    sendCC(14, 22, 64);  // Track 2 Mute -> ON
    sendCC(3, 23, 127);  // Scene 3 rising edge -> launch

    // Audio config updated immediately on the render thread.
    OXO_EXPECT_EQ(kernel.play().Sampler().Config().masterOutputDb, 12);
    OXO_EXPECT_EQ(kernel.play().Sampler().Config().engineLevelDb[0], -48);
    OXO_EXPECT(kernel.play().Sampler().Config().engineMute[1]);

    // SyncKernelEdits mirrors into DocumentHost + arms quantized scene launch, with no undo step.
    engine.SyncKernelEdits();
    OXO_EXPECT_EQ(engine.HistoryUndoDepth(), undoBefore);
    {
        const int sz = engine.SummarySize();
        std::string s((std::size_t)sz, '\0');
        engine.CopySummary(reinterpret_cast<std::uint8_t *>(s.data()), sz);
        const nlohmann::json sum = nlohmann::json::parse(s);
        OXO_EXPECT_EQ(sum["master_output_db"].get<int>(), 12);
        OXO_EXPECT_EQ(sum["engines"][0]["level_db"].get<int>(), -48);
        OXO_EXPECT_EQ(sum["engines"][1]["mute"].get<bool>(), true);
        OXO_EXPECT_EQ(sum["selected_scene"].get<int>(), 2);
        OXO_EXPECT_EQ(sum["pending_scene"].get<int>(), 2);
    }

    // Track 2 Mute follows < 64 back to unmuted.
    sendCC(14, 22, 63);
    OXO_EXPECT(!kernel.play().Sampler().Config().engineMute[1]);
    engine.SyncKernelEdits();
    OXO_EXPECT_EQ(engine.Document().AllDrumsAutoParams()[
        (std::size_t)oxo::drums::DrumsAutoTrackIndex(1, oxo::drums::kDrumsTrackFieldMute)], 0);

    // Scene rising edge: switch back to Scene 1 via UI, then send CC 23 = 127 while still high -> ignored.
    engine.PatternEdit(0, OxoDrumsPatternSelectScene, 0, 0, 0, 0, 0);
    OXO_EXPECT_EQ(engine.Document().SelectedScene(), 0);
    sendCC(3, 23, 127);
    engine.SyncKernelEdits();
    OXO_EXPECT_EQ(engine.Document().SelectedScene(), 0);

    // Release (< 64) then press (>= 64) -> rising edge launches Scene 3 again.
    sendCC(3, 23, 0);
    sendCC(3, 23, 64);
    engine.SyncKernelEdits();
    OXO_EXPECT_EQ(engine.Document().SelectedScene(), 2);
}
