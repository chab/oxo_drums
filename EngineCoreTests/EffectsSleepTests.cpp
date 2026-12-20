// Slot effects SLEEP: an ON effect chain fed silence stops running once its
// tail stayed below kEffectsSleepPeak for kEffectsSleepSeconds, and wakes
// clean on the next voice.

#include "TestFramework.hpp"

#include <cmath>
#include <memory>
#include <vector>

#include "../EngineCore/EngineCore.hpp"

using namespace oxo::sampler;

namespace {

constexpr double kRate = 44100.0;
constexpr int kBlock = 256;
constexpr int kToneFrames = 2000;
constexpr int kDelaySamples = 3000; // > the tone: the delayed side sounds after the voice ended

std::vector<float> MakeTone() {
    std::vector<float> data((size_t)kToneFrames);
    for (int i = 0; i < kToneFrames; ++i) data[(size_t)i] = (float)std::sin(2.0 * 3.141592653589793 * 220.0 * i / kRate) * 0.5f;
    return data;
}

std::unique_ptr<SamplerEngine> MakeEngine(const std::vector<float> &tone, bool effects) {
    auto engine = std::make_unique<SamplerEngine>();
    engine->SetHostSampleRate(kRate);
    EngineConfig config;
    config.voiceMode = kVoiceModeMulti;
    config.bypassVoiceFilters = true;
    for (int i = 0; i < kSlotCount; ++i) {
        config.slots[i].channel = i + 1;
        config.slots[i].key = 60 + i;
    }
    SlotConfig &slot = config.slots[0];
    slot.sampleLengthSmpl = kToneFrames;
    slot.sampleStartSmpl = 0;
    slot.sampleEndSmpl = kToneFrames;
    slot.envAttack = 0;
    slot.envRelease = 0;
    slot.chorusMode = effects ? kChorusI : kChorusOff;
    slot.outputSampleDelay = effects ? kDelaySamples : 0;
    engine->SetConfig(config);
    SampleData sample;
    sample.samples = tone.data();
    sample.length = kToneFrames;
    sample.channels = 1;
    sample.sampleRate = kRate;
    sample.interpolation = kInterpNearest;
    engine->SetSlotSample(0, sample);
    return engine;
}

struct Block {
    std::vector<float> l = std::vector<float>((size_t)kBlock, 0.0f);
    std::vector<float> r = std::vector<float>((size_t)kBlock, 0.0f);
    float Peak() const {
        float peak = 0.0f;
        for (int i = 0; i < kBlock; ++i) peak = std::max(peak, std::max(std::fabs(l[(size_t)i]), std::fabs(r[(size_t)i])));
        return peak;
    }
};

Block Render(SamplerEngine &engine) {
    Block block;
    engine.RenderAdd(block.l.data(), block.r.data(), kBlock);
    return block;
}

} // namespace

OXO_TEST(EffectsSleepKeepsTheTailThenSleepsSilent) {
    const std::vector<float> tone = MakeTone();
    auto engine = MakeEngine(tone, true);
    engine->NoteOn(0, 60);
    const int voiceBlocks = kToneFrames / kBlock + 1;
    for (int b = 0; b < voiceBlocks; ++b) Render(*engine);
    // The delayed side still sounds after the voice ended: not asleep, not cut.
    float tailPeak = 0.0f;
    for (int b = 0; b < (kDelaySamples - kToneFrames) / kBlock + 8; ++b) {
        tailPeak = std::max(tailPeak, Render(*engine).Peak());
        OXO_EXPECT(!engine->SlotEffectsAsleep(0));
    }
    OXO_EXPECT(tailPeak > 0.1f);
    // Well past the quiet window: asleep, exact silence.
    const int windowBlocks = (int)(SamplerEngine::kEffectsSleepSeconds * kRate) / kBlock + 40;
    for (int b = 0; b < windowBlocks; ++b) Render(*engine);
    OXO_EXPECT(engine->SlotEffectsAsleep(0));
    for (int b = 0; b < 8; ++b) OXO_EXPECT(Render(*engine).Peak() == 0.0f);
}

OXO_TEST(EffectsSleepWakesOnANoteThroughFreshEffects) {
    const std::vector<float> tone = MakeTone();
    auto engine = MakeEngine(tone, true);
    const int windowBlocks = (int)(SamplerEngine::kEffectsSleepSeconds * kRate) / kBlock + 40;
    for (int b = 0; b < windowBlocks; ++b) Render(*engine); // never played: ON effects on silence
    OXO_EXPECT(engine->SlotEffectsAsleep(0));

    // Reference: the dry note through a freshly reset chorus + sample delay.
    auto dry = MakeEngine(tone, false);
    JunoChorus chorus;
    chorus.Prepare(kRate);
    chorus.SetMode(kChorusI);
    chorus.Reset();
    SampleDelay delay;
    delay.Prepare(kRate);
    delay.SetDelay(kDelaySamples);
    delay.Reset();

    engine->NoteOn(0, 60);
    dry->NoteOn(0, 60);
    bool equal = true;
    for (int b = 0; b < (kToneFrames + kDelaySamples) / kBlock + 4; ++b) {
        const Block woken = Render(*engine);
        Block expected = Render(*dry);
        chorus.Process(expected.l.data(), expected.r.data(), kBlock);
        delay.Process(expected.l.data(), expected.r.data(), kBlock);
        for (int i = 0; i < kBlock; ++i) {
            equal = equal && woken.l[(size_t)i] == expected.l[(size_t)i] && woken.r[(size_t)i] == expected.r[(size_t)i];
        }
    }
    OXO_EXPECT(!engine->SlotEffectsAsleep(0));
    OXO_EXPECT(equal);
}
