#include "TestFramework.hpp"

#include <cmath>
#include <vector>

#include "../EngineCore/EngineCore.hpp"

using namespace oxo::sampler;

namespace {

constexpr double kRate = 44100.0;

// 220 Hz sine, stereo identical (a centred mono sample).
void FillTone(std::vector<float> &l, std::vector<float> &r, int frames) {
    l.assign((size_t)frames, 0.0f);
    r.assign((size_t)frames, 0.0f);
    for (int i = 0; i < frames; ++i) {
        l[(size_t)i] = r[(size_t)i] = (float)std::sin(2.0 * 3.141592653589793 * 220.0 * i / kRate) * 0.5f;
    }
}

bool AllFinite(const std::vector<float> &v) {
    for (float s : v) if (!std::isfinite(s)) return false;
    return true;
}

} // namespace

OXO_TEST(ChorusOffIsExactBypass) {
    JunoChorus chorus;
    chorus.Prepare(kRate);
    OXO_EXPECT(!chorus.Active());
    std::vector<float> l, r;
    FillTone(l, r, 4096);
    const std::vector<float> ref = l;
    chorus.Process(l.data(), r.data(), 4096);
    for (size_t i = 0; i < ref.size(); ++i) {
        OXO_EXPECT(l[i] == ref[i]);
        OXO_EXPECT(r[i] == ref[i]);
    }
}

OXO_TEST(ChorusModeIChangesAndDecorrelatesChannels) {
    JunoChorus chorus;
    chorus.Prepare(kRate);
    chorus.SetMode(kChorusI);
    OXO_EXPECT(chorus.Active());
    std::vector<float> l, r;
    const int frames = (int)kRate; // 1 s: the 0.513 Hz LFO sweeps half a cycle
    FillTone(l, r, frames);
    const std::vector<float> ref = l;
    chorus.Process(l.data(), r.data(), frames);
    OXO_EXPECT(AllFinite(l));
    OXO_EXPECT(AllFinite(r));
    double diffDry = 0.0, diffLR = 0.0, peak = 0.0;
    for (int i = 4096; i < frames; ++i) {
        diffDry += std::fabs(l[(size_t)i] - ref[(size_t)i]);
        diffLR += std::fabs(l[(size_t)i] - r[(size_t)i]);
        peak = std::max(peak, (double)std::fabs(l[(size_t)i]));
    }
    OXO_EXPECT(diffDry / frames > 0.01); // wet is audible
    OXO_EXPECT(diffLR / frames > 0.001); // opposite-phase LFO = stereo
    OXO_EXPECT(peak < 1.0);              // dry + wet of a 0.5 tone stays sane
}

OXO_TEST(ChorusOffDrainsThenGoesInactive) {
    JunoChorus chorus;
    chorus.Prepare(kRate);
    chorus.SetMode(kChorusII);
    std::vector<float> l, r;
    FillTone(l, r, 2048);
    chorus.Process(l.data(), r.data(), 2048);
    chorus.SetMode(kChorusOff);
    OXO_EXPECT(chorus.Active()); // wet crossfade still draining
    for (int block = 0; block < 20; ++block) { // 20 x 512 = 230 ms >> 20 ms slew
        FillTone(l, r, 512);
        chorus.Process(l.data(), r.data(), 512);
    }
    OXO_EXPECT(!chorus.Active());
}

OXO_TEST(EngineChorusModeSurvivesConfigBuffer) {
    EngineConfig config;
    std::int32_t values[kConfigBufferCount] = {};
    values[kConfigHeaderCount + 47] = kChorusII;
    OXO_EXPECT(DecodeConfigBuffer(values, kConfigBufferCount, config));
    OXO_EXPECT_EQ(config.slots[0].chorusMode, (int)kChorusII);
    config.slots[0].chorusMode = 9;
    SanitizeSlotConfig(config.slots[0]);
    OXO_EXPECT_EQ(config.slots[0].chorusMode, 0);
}
