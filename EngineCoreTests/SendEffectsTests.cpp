// OXO DRUMS SEND EFFECTS (SendEffects.hpp): the kit's FX A / B / C fed by
// the pads' sends, their returns, cross sends, sleep, and the config buffer.

#include "TestFramework.hpp"

#include <cmath>
#include <memory>
#include <vector>

#include "../EngineCore/EngineCore.hpp"
#include "../EngineCore/SamplePresetCodec.hpp"

using namespace oxo::sampler;

namespace {

constexpr double kRate = 44100.0;
constexpr int kBlock = 256;
constexpr int kClickFrames = 64;

struct Output {
    std::vector<float> l, r;
    float PeakFrom(std::size_t start) const {
        float peak = 0.0f;
        for (std::size_t i = start; i < l.size(); ++i) peak = std::max(peak, std::max(std::fabs(l[i]), std::fabs(r[i])));
        return peak;
    }
};

// Pad 1 of engine 1 holds a one-sample click (1.0 then silence), played
// dry at unity; `edit` shapes the kit's FX.
template <typename Edit>
std::unique_ptr<SamplerEngine> MakeEngine(const std::vector<float> &click, Edit edit) {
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
    slot.sampleLengthSmpl = kClickFrames;
    slot.sampleStartSmpl = 0;
    slot.sampleEndSmpl = kClickFrames;
    slot.envAttack = 0;
    slot.envRelease = 0;
    edit(config.engineFx[0]);
    engine->SetConfig(config);
    SampleData sample;
    sample.samples = click.data();
    sample.length = kClickFrames;
    sample.channels = 1;
    sample.sampleRate = kRate;
    sample.interpolation = kInterpNearest;
    engine->SetSlotSample(0, sample);
    return engine;
}

std::vector<float> MakeClick() {
    std::vector<float> click((std::size_t)kClickFrames, 0.0f);
    click[0] = 1.0f;
    return click;
}

// One silent block (the send gains settle), the click, then `frames`.
Output Play(SamplerEngine &engine, int frames) {
    std::vector<float> l((std::size_t)kBlock, 0.0f), r((std::size_t)kBlock, 0.0f);
    engine.RenderAdd(l.data(), r.data(), kBlock);
    engine.NoteOn(0, 60);
    Output out;
    out.l.assign((std::size_t)frames, 0.0f);
    out.r.assign((std::size_t)frames, 0.0f);
    for (int start = 0; start < frames; start += kBlock) {
        const int count = std::min(kBlock, frames - start);
        engine.RenderAdd(out.l.data() + start, out.r.data() + start, count);
    }
    return out;
}

void RenderSilence(SamplerEngine &engine, int frames) {
    std::vector<float> l((std::size_t)kBlock, 0.0f), r((std::size_t)kBlock, 0.0f);
    for (int start = 0; start < frames; start += kBlock) {
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        engine.RenderAdd(l.data(), r.data(), std::min(kBlock, frames - start));
    }
}

} // namespace

OXO_TEST(SendEffectsWithoutSendsAreBitTransparent) {
    const std::vector<float> click = MakeClick();
    auto plain = MakeEngine(click, [](KitFxConfig &) {});
    auto tweaked = MakeEngine(click, [](KitFxConfig &fx) {
        fx.params[kFxReverb][kReverbDecay] = 100;
        fx.params[kFxDelay][kFxParamSendTo + kFxReverb] = 100;
        fx.params[kFxPhaser][kPhaserFeedback] = 90;
        fx.sends[5][kFxDelay] = 100; // another pad, silent
    });
    const Output a = Play(*plain, 8192);
    const Output b = Play(*tweaked, 8192);
    bool equal = true;
    for (std::size_t i = 0; i < a.l.size(); ++i) equal = equal && a.l[i] == b.l[i] && a.r[i] == b.r[i];
    OXO_EXPECT(equal);
    OXO_EXPECT_NEAR(a.l[0], 1.0f, 1e-6);
    OXO_EXPECT(a.PeakFrom(1) == 0.0f);
    for (int f = 0; f < kFxCount; ++f) OXO_EXPECT(!tweaked->SendEffectAwake(0, f));
}

OXO_TEST(SendEffectsDelayPingPongsAtItsTime) {
    const std::vector<float> click = MakeClick();
    auto engine = MakeEngine(click, [](KitFxConfig &fx) {
        fx.sends[0][kFxDelay] = 100;
        fx.params[kFxDelay][kDelaySync] = 0;
        fx.params[kFxDelay][kDelayTimeMs] = 100;
        fx.params[kFxDelay][kDelayFeedback] = 0;
    });
    const Output out = Play(*engine, 12000);
    // Dry click, then the first echo LEFT at 100 ms, its bounce RIGHT at 200 ms.
    OXO_EXPECT_NEAR(out.l[0], 1.0f, 1e-6);
    OXO_EXPECT_NEAR(out.l[4410], 1.0f, 1e-3);
    OXO_EXPECT_NEAR(out.r[4410], 0.0f, 1e-6);
    OXO_EXPECT_NEAR(out.r[8820], 1.0f, 1e-3);
    OXO_EXPECT_NEAR(out.l[8820], 0.0f, 1e-6);
    // No feedback: nothing after the bounce.
    OXO_EXPECT(out.PeakFrom(8821) < 1e-6f);
}

OXO_TEST(SendEffectsDelayWidthZeroIsMono) {
    const std::vector<float> click = MakeClick();
    auto engine = MakeEngine(click, [](KitFxConfig &fx) {
        fx.sends[0][kFxDelay] = 100;
        fx.params[kFxDelay][kDelaySync] = 0;
        fx.params[kFxDelay][kDelayTimeMs] = 50;
        fx.params[kFxDelay][kDelayWidth] = 0;
    });
    const Output out = Play(*engine, 8000);
    OXO_EXPECT_NEAR(out.l[2205], 0.5f, 1e-3);
    OXO_EXPECT_NEAR(out.r[2205], 0.5f, 1e-3);
}

OXO_TEST(SendEffectsDelaySyncFollowsTheTempo) {
    int params[kFxParamCount] = {};
    for (int p = 0; p < kFxParamCount; ++p) params[p] = kFxParamSpecs[kFxDelay][p].def;
    params[kDelaySync] = 1;
    params[kDelayDivision] = 8; // 1/8
    OXO_EXPECT_NEAR(fx::PingPongDelay::DelaySeconds(params, 120.0), 0.25, 1e-12);
    params[kDelayDivision] = 10; // 1/8 dotted
    OXO_EXPECT_NEAR(fx::PingPongDelay::DelaySeconds(params, 100.0), 0.45, 1e-12);
    params[kDelaySync] = 0;
    params[kDelayTimeMs] = 333;
    OXO_EXPECT_NEAR(fx::PingPongDelay::DelaySeconds(params, 100.0), 0.333, 1e-12);
}

OXO_TEST(SendEffectsReverbRingsThenSleepsSilent) {
    const std::vector<float> click = MakeClick();
    auto engine = MakeEngine(click, [](KitFxConfig &fx) { fx.sends[0][kFxReverb] = 100; });
    const Output out = Play(*engine, (int)kRate);
    OXO_EXPECT(out.PeakFrom(4410) > 1e-3f); // a tail 100 ms on
    OXO_EXPECT(engine->SendEffectAwake(0, kFxReverb));
    OXO_EXPECT(!engine->SendEffectAwake(0, kFxDelay));
    RenderSilence(*engine, (int)(kRate * 40));
    OXO_EXPECT(!engine->SendEffectAwake(0, kFxReverb));
    std::vector<float> l((std::size_t)kBlock, 0.0f), r((std::size_t)kBlock, 0.0f);
    engine->RenderAdd(l.data(), r.data(), kBlock);
    bool silent = true;
    for (int i = 0; i < kBlock; ++i) silent = silent && l[(std::size_t)i] == 0.0f && r[(std::size_t)i] == 0.0f;
    OXO_EXPECT(silent);
}

OXO_TEST(SendEffectsCrossSendWakesTheTarget) {
    const std::vector<float> click = MakeClick();
    auto engine = MakeEngine(click, [](KitFxConfig &fx) {
        fx.sends[0][kFxDelay] = 100;
        fx.params[kFxDelay][kFxParamLevel] = 0;
        fx.params[kFxDelay][kDelaySync] = 0;
        fx.params[kFxDelay][kDelayTimeMs] = 50;
        fx.params[kFxDelay][kDelayFeedback] = 0;
        fx.params[kFxDelay][kFxParamSendTo + kFxReverb] = 100;
    });
    const Output out = Play(*engine, 22050);
    OXO_EXPECT(engine->SendEffectAwake(0, kFxReverb));
    // The delay's return is 0: what sounds after the click is the reverb of the echo.
    float early = 0.0f;
    for (std::size_t i = 1; i < 2205; ++i) early = std::max(early, std::fabs(out.l[i]));
    OXO_EXPECT(early == 0.0f);
    OXO_EXPECT(out.PeakFrom(2205) > 1e-3f);
}

OXO_TEST(SendEffectsPhaserWetIsAllPassAtRest) {
    fx::Phaser phaser;
    phaser.Prepare(kRate);
    int params[kFxParamCount] = {};
    for (int p = 0; p < kFxParamCount; ++p) params[p] = kFxParamSpecs[kFxPhaser][p].def;
    params[kPhaserDepth] = 0;
    params[kPhaserSpread] = 60;
    params[kPhaserStages] = 6;
    phaser.Set(params);
    double energy = 0.0;
    for (int i = 0; i < 1 << 16; ++i) {
        float l = 0.0f, r = 0.0f;
        phaser.Tick(i == 0 ? 1.0f : 0.0f, i == 0 ? 1.0f : 0.0f, l, r);
        energy += (double)l * l;
        OXO_EXPECT(l == r);
    }
    OXO_EXPECT_NEAR(energy, 1.0, 1e-3);
}

OXO_TEST(SendEffectsPlateDecaysAtFullSizeAndDecay) {
    fx::PlateReverb plate;
    plate.Prepare(48000.0);
    int params[kFxParamCount] = {};
    for (int p = 0; p < kFxParamCount; ++p) params[p] = kFxParamSpecs[kFxReverb][p].def;
    params[kReverbSize] = 100;
    params[kReverbDecay] = 100;
    params[kReverbDamp] = 0;
    plate.Set(params);
    std::uint32_t seed = 1;
    auto noise = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return (float)((double)(seed >> 8) / 16777216.0 * 2.0 - 1.0) * 0.5f;
    };
    float early = 0.0f, late = 0.0f;
    for (int i = 0; i < 48000 * 30; ++i) {
        const float x = i < 48000 ? noise() : 0.0f;
        float l = 0.0f, r = 0.0f;
        plate.Tick(x, x, l, r);
        OXO_EXPECT(std::isfinite(l) && std::isfinite(r));
        if (i >= 48000 && i < 96000) early = std::max(early, std::fabs(l));
        if (i >= 48000 * 29) late = std::max(late, std::fabs(l));
    }
    OXO_EXPECT(early > 0.01f);
    OXO_EXPECT(late < early * 0.01f);
}

OXO_TEST(SendEffectsConfigBufferRoundTrip) {
    SamplePresetDoc doc;
    doc.engineFx[2].sends[7][kFxPhaser] = 42;
    doc.engineFx[2].params[kFxDelay][kDelayTimeMs] = 1234;
    doc.engineFx[3].params[kFxPhaser][kPhaserFeedback] = -55;
    doc.engineFx[1].delayEq.on = true;
    doc.engineFx[1].delayEq.bands[2] = {true, 31000, -45, 2500};
    doc.engineFx[1].delayEq.lowCutOn = true;
    doc.engineFx[1].delayEq.lowCutFreqDeciHz = 4000;
    doc.engineFx[1].delayEq.gainDeciDb = 15;
    const auto buffer = EncodeConfigBuffer(doc);
    EngineConfig config;
    OXO_EXPECT(DecodeConfigBuffer(buffer.data(), (std::int32_t)buffer.size(), config));
    for (int e = 0; e < kEngineCount; ++e) OXO_EXPECT(config.engineFx[e] == doc.engineFx[(std::size_t)e]);
    KitFxConfig wild;
    wild.sends[0][0] = 500;
    wild.params[kFxPhaser][kPhaserStages] = 0;
    wild.params[kFxReverb][kReverbType] = 3;
    SanitizeKitFx(wild);
    OXO_EXPECT_EQ(wild.sends[0][0], 100);
    OXO_EXPECT_EQ(wild.params[kFxPhaser][kPhaserStages], 1);
    OXO_EXPECT_EQ(wild.params[kFxReverb][kReverbType], kReverbTypeSpring);
}

// LEVEL: 80 = unity (the old RETURN 100), 0..80 linear, 80..100 up to +12 dB.
OXO_TEST(SendEffectsLevelIsUnityAt80AndBoostsAbove) {
    OXO_EXPECT_EQ(kFxParamSpecs[kFxDelay][kFxParamLevel].def, kFxLevelUnity);
    OXO_EXPECT_NEAR(FxLevelGain(0), 0.0, 1e-12);
    OXO_EXPECT_NEAR(FxLevelGain(40), 0.5, 1e-12);
    OXO_EXPECT_NEAR(FxLevelGain(80), 1.0, 1e-12);
    OXO_EXPECT_NEAR(20.0 * std::log10(FxLevelGain(90)), 6.0, 1e-9);
    OXO_EXPECT_NEAR(20.0 * std::log10(FxLevelGain(100)), 12.0, 1e-9);
    const std::vector<float> click = MakeClick();
    for (int level : {40, 100}) {
        auto engine = MakeEngine(click, [level](KitFxConfig &fx) {
            fx.sends[0][kFxDelay] = 100;
            fx.params[kFxDelay][kFxParamLevel] = level;
            fx.params[kFxDelay][kDelaySync] = 0;
            fx.params[kFxDelay][kDelayTimeMs] = 100;
            fx.params[kFxDelay][kDelayFeedback] = 0;
        });
        const Output out = Play(*engine, 6000);
        OXO_EXPECT_NEAR(out.l[4410], (float)FxLevelGain(level), 2e-3);
    }
}

// SEND lanes (codes 18..20): an offset of the pad's mixer send, clamped
// 0..100; a lane alone opens a closed send, -100 shuts an open one.
OXO_TEST(SendEffectsSendLaneOffsetsThePadSend) {
    const std::vector<float> click = MakeClick();
    struct Case { int send, mod; float echo; };
    for (const Case c : {Case{0, 50, 0.5f}, Case{100, -60, 0.4f}, Case{50, -100, 0.0f}, Case{80, 60, 1.0f}}) {
        auto engine = MakeEngine(click, [&c](KitFxConfig &fx) {
            fx.sends[0][kFxDelay] = c.send;
            fx.params[kFxDelay][kDelaySync] = 0;
            fx.params[kFxDelay][kDelayTimeMs] = 100;
            fx.params[kFxDelay][kDelayFeedback] = 0;
        });
        engine->SetPadControlModulation(0, SamplerEngine::kControlTargetSendFirstCode + kFxDelay, c.mod);
        const Output out = Play(*engine, 6000);
        OXO_EXPECT_NEAR(out.l[0], 1.0f, 1e-6);
        OXO_EXPECT_NEAR(out.l[4410], c.echo, 2e-3);
        if (c.echo == 0.0f) OXO_EXPECT(!engine->SendEffectAwake(0, kFxDelay));
    }
}

// MUTE: the return goes silent (LEVEL kept), the default is off.
OXO_TEST(SendEffectsMuteSilencesTheReturn) {
    for (int f = 0; f < kFxCount; ++f) OXO_EXPECT_EQ(kFxParamSpecs[f][kFxParamMute].def, 0);
    const std::vector<float> click = MakeClick();
    for (int mute : {0, 1}) {
        auto engine = MakeEngine(click, [mute](KitFxConfig &fx) {
            fx.sends[0][kFxDelay] = 100;
            fx.params[kFxDelay][kFxParamMute] = mute;
            fx.params[kFxDelay][kDelaySync] = 0;
            fx.params[kFxDelay][kDelayTimeMs] = 100;
            fx.params[kFxDelay][kDelayFeedback] = 0;
        });
        const Output out = Play(*engine, 6000);
        OXO_EXPECT_NEAR(out.l[4410], mute ? 0.0f : 1.0f, 2e-3);
    }
}

// SPRING: the low chirp rises (a band near Fc arrives after a low one),
// the far end answers half a round trip late, and it decays at the
// longest settings.
OXO_TEST(SendEffectsSpringChirpsThenDecays) {
    const double rate = 48000.0;
    fx::SpringReverb spring;
    spring.Prepare(rate);
    int params[kFxParamCount] = {};
    for (int p = 0; p < kFxParamCount; ++p) params[p] = kFxParamSpecs[kFxReverb][p].def;
    params[kReverbType] = kReverbTypeSpring;
    params[kReverbPreDelay] = 0;
    spring.Set(params);
    std::vector<float> out((std::size_t)(rate * 0.25));
    for (std::size_t i = 0; i < out.size(); ++i) {
        float l = 0.0f, r = 0.0f;
        spring.Tick(i == 0 ? 1.0f : 0.0f, i == 0 ? 1.0f : 0.0f, l, r);
        out[i] = 0.5f * (l + r);
    }
    // Where a band's envelope peaks (a 2-pole bandpass, Q 4).
    auto peakMs = [&](double hz) {
        const double w = 2.0 * 3.141592653589793 * hz / rate, alpha = std::sin(w) / 8.0, a0 = 1.0 + alpha;
        const double b0 = alpha / a0, a1 = -2.0 * std::cos(w) / a0, a2 = (1.0 - alpha) / a0;
        double z1 = 0.0, z2 = 0.0, envelope = 0.0, best = 0.0;
        std::size_t at = 0;
        for (std::size_t i = 0; i < out.size(); ++i) {
            const double y = b0 * out[i] + z1;
            z1 = -a1 * y + z2;
            z2 = -b0 * out[i] - a2 * y;
            envelope += 0.01 * (std::fabs(y) - envelope);
            if (envelope > best) {
                best = envelope;
                at = i;
            }
        }
        return 1000.0 * (double)at / rate;
    };
    const double low = peakMs(500.0), high = peakMs(3800.0);
    const double halfTrip = 500.0 * fx::SpringReverb::RoundTripSeconds(params[kReverbSize]);
    OXO_EXPECT(low > halfTrip && low < halfTrip + 15.0);
    OXO_EXPECT(high > low + 10.0);
    params[kReverbSize] = 100;
    params[kReverbDecay] = 100;
    params[kReverbDamp] = 0;
    spring.Set(params);
    float early = 0.0f, late = 0.0f;
    for (int i = 0; i < (int)rate * 30; ++i) {
        const float x = i < 4800 ? (float)std::sin(0.05 * i) * 0.5f : 0.0f;
        float l = 0.0f, r = 0.0f;
        spring.Tick(x, x, l, r);
        OXO_EXPECT(std::isfinite(l) && std::isfinite(r));
        if (i < (int)rate) early = std::max(early, std::fabs(l));
        if (i >= (int)rate * 29) late = std::max(late, std::fabs(l));
    }
    OXO_EXPECT(early > 0.01f);
    OXO_EXPECT(late < early * 1e-4f);
}

// TYPE: a switch mid-tail crossfades (no jump), the spring rings and
// sleeps like the plate.
OXO_TEST(SendEffectsReverbTypeSwitchIsSmooth) {
    const std::vector<float> click = MakeClick();
    auto engine = MakeEngine(click, [](KitFxConfig &fx) {
        fx.sends[0][kFxReverb] = 100;
        fx.params[kFxReverb][kReverbDecay] = 80;
    });
    const Output out = Play(*engine, 22050);
    OXO_EXPECT(out.PeakFrom(4410) > 1e-3f);
    EngineConfig config = engine->Config();
    config.engineFx[0].params[kFxReverb][kReverbType] = kReverbTypeSpring;
    engine->SetConfig(config);
    std::vector<float> l((std::size_t)kBlock * 8, 0.0f), r((std::size_t)kBlock * 8, 0.0f);
    float previous = out.l.back(), jump = 0.0f, peak = 0.0f;
    for (int b = 0; b < 8; ++b) engine->RenderAdd(l.data() + b * kBlock, r.data() + b * kBlock, kBlock);
    for (float v : l) {
        jump = std::max(jump, std::fabs(v - previous));
        peak = std::max(peak, std::fabs(v));
        previous = v;
    }
    OXO_EXPECT(peak > 1e-4f);
    OXO_EXPECT(jump < 0.05f);
    RenderSilence(*engine, (int)(kRate * 40));
    OXO_EXPECT(!engine->SendEffectAwake(0, kFxReverb));
}

// FEEDBACK EQ: every repeat goes through it (a cut compounds per echo); ON
// and flat = the plain loop; a boost over unity self-oscillates bounded.
OXO_TEST(SendEffectsDelayEqShapesEveryRepeat) {
    const std::vector<float> click = MakeClick();
    auto setup = [](KitFxConfig &fx) {
        fx.sends[0][kFxDelay] = 100;
        fx.params[kFxDelay][kDelaySync] = 0;
        fx.params[kFxDelay][kDelayTimeMs] = 50;
        fx.params[kFxDelay][kDelayFeedback] = 100;
        fx.params[kFxDelay][kDelayWidth] = 0;
    };
    auto plain = MakeEngine(click, setup);
    auto flat = MakeEngine(click, [&](KitFxConfig &fx) {
        setup(fx);
        fx.delayEq.on = true;
    });
    auto cut = MakeEngine(click, [&](KitFxConfig &fx) {
        setup(fx);
        fx.delayEq.on = true;
        fx.delayEq.gainDeciDb = -60; // -6 dB per pass
    });
    const Output a = Play(*plain, 22050);
    const Output b = Play(*flat, 22050);
    bool equal = true;
    for (std::size_t i = 0; i < a.l.size(); ++i) equal = equal && a.l[i] == b.l[i];
    OXO_EXPECT(equal);
    const Output c = Play(*cut, 22050);
    // Echo n (every 50 ms, mono) passes the EQ n times (one per line).
    auto echo = [](const Output &o, int n) {
        float peak = 0.0f;
        for (int i = n * 2205 - 40; i < n * 2205 + 40; ++i) peak = std::max(peak, std::fabs(o.l[(std::size_t)i]));
        return peak;
    };
    OXO_EXPECT(echo(a, 1) > 0.4f);
    OXO_EXPECT_NEAR(echo(c, 1) / echo(a, 1), 0.501f, 0.02f);
    OXO_EXPECT_NEAR(echo(c, 3) / echo(a, 3), 0.501f * 0.501f * 0.501f, 0.01f);
    auto boosted = MakeEngine(click, [&](KitFxConfig &fx) {
        setup(fx);
        fx.delayEq.on = true;
        fx.delayEq.bands[1] = {true, 10000, 120, 1000}; // +12 dB at 1 kHz
    });
    const Output d = Play(*boosted, 44100 * 4);
    float late = 0.0f;
    bool finite = true;
    for (std::size_t i = 44100 * 3; i < d.l.size(); ++i) {
        finite = finite && std::isfinite(d.l[i]);
        late = std::max(late, std::fabs(d.l[i]));
    }
    OXO_EXPECT(finite);
    OXO_EXPECT(late > 0.5f && late <= 2.0f);
}
