#pragma once

// Core POD types for the oxo_simple engine core: pure, host-independent
// sampler logic. Header-only C++17. No Objective-C, no AudioToolbox includes:
// this compiles both into the AU extension and into the macOS test runner in
// EngineCoreTests/.
//
// Field names map 1:1 (snake_case -> camelCase). Values are stored exactly as
// in presets (permille, percent, knob positions); mapping knobs to real units
// (Hz, ms, dB) happens in the DSP layer with its own curves.

#include <cmath>
#include <cstdint>

namespace oxo {
namespace sampler {

// Oxo Drums: 4 ENGINES (1..4) of 16 PADS; a pad is one sampler slot, so the
// engine is a flat array of 64 slots and the engine/pad split is index
// arithmetic (SlotEngine / SlotPad / SlotIndexFor). Slot masks stay the
// word-array SlotMask so the count can grow again without a plumbing pass.
// Drums need few voices per pad (a retrigger cuts, tails fade — see
// kStealTailVoicesPerSlot).
inline constexpr int kEngineCount = 4;
inline constexpr int kPadsPerEngine = 16;
inline constexpr int kSlotCount = kEngineCount * kPadsPerEngine; // 64
inline constexpr int kVoicesPerSlot = 4;
inline constexpr int kVoiceCount = kSlotCount * kVoicesPerSlot; // 256

inline int SlotEngine(int slotIndex) { return slotIndex / kPadsPerEngine; }
inline int SlotPad(int slotIndex) { return slotIndex % kPadsPerEngine; }
inline int SlotIndexFor(int engine, int pad) { return engine * kPadsPerEngine + pad; }

// One bit per SLOT (bit = engine * 16 + pad), as `kWordCount` uint64 words
// (word 0 = slots 0..63, word 1 = 64..127 ...; `Word(w)`, out of range = 0)
// so more than 64 slots fit; the UI side reassembles them.
struct SlotMask {
    static constexpr int kWordCount = (kSlotCount + 63) / 64;
    std::uint64_t words[kWordCount] = {};

    static SlotMask Of(int slot) { SlotMask m; m.Set(slot); return m; }
    static SlotMask All() { SlotMask m; for (int s = 0; s < kSlotCount; ++s) m.Set(s); return m; }
    static SlotMask OfEngine(int engine) {
        SlotMask m;
        for (int pad = 0; pad < kPadsPerEngine; ++pad) m.Set(SlotIndexFor(engine, pad));
        return m;
    }
    void Set(int slot) {
        if (slot < 0 || slot >= kSlotCount) return;
        words[slot / 64] |= (std::uint64_t)1 << (slot % 64);
    }
    bool Test(int slot) const {
        if (slot < 0 || slot >= kSlotCount) return false;
        return (words[slot / 64] >> (slot % 64)) & 1u;
    }
    bool Any() const {
        for (std::uint64_t w : words) if (w != 0) return true;
        return false;
    }
    bool None() const { return !Any(); }
    void Clear() { for (std::uint64_t &w : words) w = 0; }
    std::uint64_t Word(int index) const { return index >= 0 && index < kWordCount ? words[index] : 0; }
    SlotMask &operator|=(const SlotMask &o) {
        for (int i = 0; i < kWordCount; ++i) words[i] |= o.words[i];
        return *this;
    }
    friend SlotMask operator|(SlotMask a, const SlotMask &b) { a |= b; return a; }
    friend bool operator==(const SlotMask &a, const SlotMask &b) {
        for (int i = 0; i < kWordCount; ++i) if (a.words[i] != b.words[i]) return false;
        return true;
    }
    friend bool operator!=(const SlotMask &a, const SlotMask &b) { return !(a == b); }
};

// MIDI note a fresh pad listens to: GM drum layout from C1 (36 = kick),
// one note per pad, so a stock drum controller plays pads 1..16 as-is.
inline constexpr int kDefaultPadBaseNote = 36;
inline int DefaultPadKey(int pad) { return kDefaultPadBaseNote + pad; }

// CHOKE GROUPS (SlotConfig.chokeGroup): 0 = none, 1..kChokeGroupCount. A
// pad starting cuts every OTHER sounding pad of the same engine and group
// (open hat / closed hat). Scoped per engine: two engines never choke each
// other.
inline constexpr int kChokeGroupCount = 16;

// EngineConfig.engineChannel: the MIDI channel an engine's pads answer
// (1..16), or kMidiChannelOmni = any channel.
inline constexpr int kMidiChannelOmni = 0;

// ROUND-ROBIN LAYERS (Oxo Drums): a slot holds up to kMaxSampleLayers sample
// buffers under ONE set of settings; every trigger takes the next one. Layer
// 0 is the slot's sample as before, so a single-sample slot is unchanged.
// TRIM (absolute frames) is clamped to each layer's own length at play time
// (see LayerClampedConfig), the stored values are never rewritten.
inline constexpr int kMaxSampleLayers = 8;

// SamplerEngine::StartAudition source that is not a pad: the PREVIEW sample
// (SetPreviewSample), the browser's audition of a file that is loaded nowhere.
inline constexpr int kPreviewSlot = -1;

// Oxo Drums: MASTER + 7 individual stereo outs (8 buses), a pad's
// SlotConfig.output picks one. (Oxo Simple ran this at 0 = MASTER only.)
inline constexpr int kIndividualOutputCount = 7;
inline constexpr int kOutputBusCount = kIndividualOutputCount + 1;
inline constexpr int kOutputMaster = 0;

// One stereo destination. right == left is legal (mono host bus: the mix lands
// twice, same edge case the old two-pointer RenderAdd accepted); a null left
// means "the host is not pulling this bus" and its slots go SILENT — never
// folded into the master, which would surprise a deliberate routing.
struct StereoOutput {
    float *left = nullptr;
    float *right = nullptr;
};

enum LoopMode : int {
    kLoopModeOff = 0,       // one-shot: play_start -> play_end
    kLoopModeForward = 1,   // then cycle the loop region in the same direction
    kLoopModeAlternate = 2, // then ping-pong the loop region
};

enum VoiceMode : int {
    kVoiceModeMulti = 0,  // chromatic: any note on the slot's MIDI channel plays it
    kVoiceModeSingle = 1, // drum-pad: omni channel, per-slot trigger key
};

// Per-slot polyphony. POLY = up to kVoicesPerSlot voices (a pad retriggered
// while ringing layers, e.g. a crash); MONO = one voice, each trigger
// cutting the previous one (a hat). Room is left for mono variants
// (retrigger/legato rules), hence an enum rather than a bool.
enum SynthVoiceMode : int {
    kSynthVoiceModePoly = 0,
    kSynthVoiceModeMono = 1,
};

enum LfoTarget : int {
    kLfoTargetPitch = 0,
    kLfoTargetLpf = 1,
    kLfoTargetLoop = 2, // loop point; slot-level, FREE phase mode only
    kLfoTargetPhaseDistortion = 3, // phase-distortion of the loop cycle (PWM on a square)
    kLfoTargetPosition = 4, // wavetable POSITION: read-side blend between neighbouring waves
};

enum LfoPhaseMode : int {
    kLfoPhaseModeTrig = 0,
    kLfoPhaseModeFree = 1,
};

// JUNO-60 chorus on the slot output (Chorus.hpp).
enum ChorusMode : int {
    kChorusOff = 0,
    kChorusI = 1,
    kChorusII = 2,
};

inline int ClampChorusMode(int mode) {
    if (mode < kChorusOff || mode > kChorusII) return kChorusOff;
    return mode;
}

// EQ on the slot output (Eq.hpp): four RBJ bands, fixed types by index
// (low shelf, peak, peak, high shelf). The preset stores REAL units scaled
// to integers: frequency in 1/10 Hz, gain in 1/10 dB, Q in 1/1000.
inline constexpr int kEqBandCount = 4;
enum EqBandType : int {
    kEqBandLowShelf = 0,
    kEqBandPeak = 1,
    kEqBandHighShelf = 2,
};
inline constexpr int kEqFreqMinDeciHz = 200;     // 20 Hz
inline constexpr int kEqFreqMaxDeciHz = 200000;  // 20 kHz
inline constexpr int kEqGainMaxDeciDb = 200;     // +-20 dB
inline constexpr int kEqOutGainMaxDeciDb = 120;  // +-12 dB, the EQ's output make-up gain
inline constexpr int kEqQMinMilli = 100;         // 0.1
inline constexpr int kEqQMaxMilli = 10000;       // 10
// Q conventions: a SHELF Q is RBJ's (0.707 = no resonant bump, the
// default); a PEAK Q is Pro-Q's, which is RBJ's x sqrt 2 (measured 2026-09:
// Pro-Q needed Q 1.42 to cancel an RBJ Q 1 bell), so the RBJ Q behind a
// "Q 1" bell is 0.707 and users get the shape they know; default 1.
inline constexpr int kEqQShelfDefaultMilli = 707;
inline constexpr int kEqQPeakDefaultMilli = 1000;
inline constexpr double kEqPeakQToRbj = 0.7071067811865476; // RBJ = Pro-Q / sqrt 2
inline constexpr int kEqDefaultQMilli[kEqBandCount] = {
    kEqQShelfDefaultMilli, kEqQPeakDefaultMilli, kEqQPeakDefaultMilli, kEqQShelfDefaultMilli};
inline constexpr int kEqDefaultFreqDeciHz[kEqBandCount] = {800, 3000, 30000, 80000};
// EQ LFO (Eq.hpp): a free-running sine on ONE band's frequency — band 3
// (index kEqLfoBand), bipolar around the knob, DEPTH 100 = +-kEqLfoDepthMaxOctaves.
// SPEED is exponential kEqLfoRateMinHz..kEqLfoRateMaxHz (Eq.hpp
// EqLfoSpeedKnobToHz): the synth LFO's top, half its floor.
inline constexpr int kEqLfoBand = 2;
inline constexpr double kEqLfoDepthMaxOctaves = 2.0;
inline constexpr double kEqLfoRateMinHz = 0.025;
inline constexpr double kEqLfoRateMaxHz = 25.0;
inline constexpr int kEqLfoSpeedDefault = 18;
// LOW CUT (Eq.hpp): a 36 dB/oct Butterworth highpass before the bands, its
// own ON and one frequency (the bands' range, 1/10 Hz). The three sections'
// Qs = 1 / (2 cos((2k - 1) pi / 12)).
inline constexpr int kEqLowCutDefaultFreqDeciHz = 300; // 30 Hz
inline constexpr int kEqLowCutStageCount = 3;
inline constexpr double kEqLowCutStageQ[kEqLowCutStageCount] = {0.5176380902050415, 0.7071067811865476,
                                                                 1.9318516525781366};

inline EqBandType EqBandTypeForIndex(int band) {
    if (band <= 0) return kEqBandLowShelf;
    if (band >= kEqBandCount - 1) return kEqBandHighShelf;
    return kEqBandPeak;
}

struct EqBandConfig {
    bool on = false;
    int freqDeciHz = 10000;
    int gainDeciDb = 0;
    int qMilli = kEqQShelfDefaultMilli;

    bool operator==(const EqBandConfig &other) const {
        return on == other.on && freqDeciHz == other.freqDeciHz &&
               gainDeciDb == other.gainDeciDb && qMilli == other.qMilli;
    }
    bool operator!=(const EqBandConfig &other) const { return !(*this == other); }
};

// LPF slope in dB/oct = which ladder stage the output is tapped from
// (VoiceFilter.hpp LadderFilter::SetSlopeDb). Stored as the dB figure; -1 = BP
// (pole-mixed bandpass + sine shaper).
inline constexpr int kLpfSlope24 = 24;
inline constexpr int kLpfSlope18 = 18;
inline constexpr int kLpfSlope12 = 12;
inline constexpr int kLpfSlopeBp = -1;

inline int ClampLpfSlopeDb(int slopeDb) {
    if (slopeDb == kLpfSlope12 || slopeDb == kLpfSlope18 || slopeDb == kLpfSlopeBp) {
        return slopeDb;
    }
    return kLpfSlope24;
}

inline int ClampInt(int value, int lo, int hi) {
    if (value < lo) return lo;
    if (value > hi) return hi;
    return value;
}

inline void SanitizeEqBand(EqBandConfig &band) {
    band.freqDeciHz = ClampInt(band.freqDeciHz, kEqFreqMinDeciHz, kEqFreqMaxDeciHz);
    band.gainDeciDb = ClampInt(band.gainDeciDb, -kEqGainMaxDeciDb, kEqGainMaxDeciDb);
    band.qMilli = ClampInt(band.qMilli, kEqQMinMilli, kEqQMaxMilli);
}

// A whole EQ as one value (a slot's `eq*` fields, same units): Oxo Drums'
// TRACK EQ (EngineConfig::engineEq), JSON = the slot's `eq` object.
struct EqConfig {
    bool on = false;
    EqBandConfig bands[kEqBandCount] = {
        {false, kEqDefaultFreqDeciHz[0], 0, kEqDefaultQMilli[0]},
        {false, kEqDefaultFreqDeciHz[1], 0, kEqDefaultQMilli[1]},
        {false, kEqDefaultFreqDeciHz[2], 0, kEqDefaultQMilli[2]},
        {false, kEqDefaultFreqDeciHz[3], 0, kEqDefaultQMilli[3]},
    };
    int gainDeciDb = 0;
    int lfoSpeed = kEqLfoSpeedDefault;
    int lfoDepth = 0;
    bool lowCutOn = false;
    int lowCutFreqDeciHz = kEqLowCutDefaultFreqDeciHz;

    bool operator==(const EqConfig &other) const {
        for (int b = 0; b < kEqBandCount; ++b) {
            if (bands[b] != other.bands[b]) return false;
        }
        return on == other.on && gainDeciDb == other.gainDeciDb && lfoSpeed == other.lfoSpeed &&
               lfoDepth == other.lfoDepth && lowCutOn == other.lowCutOn &&
               lowCutFreqDeciHz == other.lowCutFreqDeciHz;
    }
    bool operator!=(const EqConfig &other) const { return !(*this == other); }
};

inline void SanitizeEqConfig(EqConfig &eq) {
    for (EqBandConfig &band : eq.bands) SanitizeEqBand(band);
    eq.gainDeciDb = ClampInt(eq.gainDeciDb, -kEqOutGainMaxDeciDb, kEqOutGainMaxDeciDb);
    eq.lfoSpeed = ClampInt(eq.lfoSpeed, 0, 100);
    eq.lfoDepth = ClampInt(eq.lfoDepth, 0, 100);
    eq.lowCutFreqDeciHz = ClampInt(eq.lowCutFreqDeciHz, kEqFreqMinDeciHz, kEqFreqMaxDeciHz);
}

// ---- OXO DRUMS SEND EFFECTS (the mixer's FX A / B / C, SendEffects.hpp) ------
// One bank per KIT (= per engine): FX A = REVERB (plate / spring), B = DELAY
// (ping-pong), C = PHASER. Every pad of the kit has a SEND to each (after
// its level / pan, whatever its output); each FX's RETURN joins the engine's
// TRACK sum before the track EQ, and it can SEND into the two others
// (feedback loops allowed). Values are the knobs' integers; SendEffects.hpp
// maps them to units. Sends at 0 (the default) = no bus, bit-transparent.
inline constexpr int kFxCount = 3;
inline constexpr int kFxReverb = 0;
inline constexpr int kFxDelay = 1;
inline constexpr int kFxPhaser = 2;
inline constexpr int kFxParamCount = 11;
// Shared by the three: LEVEL (the return into the track), then the sends
// into the others (param kFxParamSendTo + target; the FX's own index is
// unused), and MUTE (last: 1 = the return silent, the cross sends untouched).
inline constexpr int kFxParamLevel = 0;
inline constexpr int kFxParamSendTo = 1;
inline constexpr int kFxParamMute = 10;
// LEVEL: 0..kFxLevelUnity = gain 0..1 (linear), kFxLevelUnity..100 = a
// BOOST of 0..kFxLevelBoostDb (linear in dB).
inline constexpr int kFxLevelUnity = 80;
inline constexpr double kFxLevelBoostDb = 12.0;
inline double FxLevelGain(int level) {
    level = ClampInt(level, 0, 100);
    if (level <= kFxLevelUnity) return (double)level / (double)kFxLevelUnity;
    return std::pow(10.0, kFxLevelBoostDb * (double)(level - kFxLevelUnity) / (double)(100 - kFxLevelUnity) / 20.0);
}
// REVERB (A)
inline constexpr int kReverbType = 4;     // kReverbTypePlate / kReverbTypeSpring
inline constexpr int kReverbPreDelay = 5; // ms
inline constexpr int kReverbSize = 6;
inline constexpr int kReverbDecay = 7;
inline constexpr int kReverbDamp = 8;
inline constexpr int kReverbWidth = 9;
inline constexpr int kReverbTypePlate = 0;
inline constexpr int kReverbTypeSpring = 1;
// DELAY (B)
inline constexpr int kDelaySync = 4;      // 1 = TIME is a tempo division, 0 = milliseconds
inline constexpr int kDelayDivision = 5;  // kDelayDivisionBeats index
inline constexpr int kDelayTimeMs = 6;
inline constexpr int kDelayFeedback = 7;
inline constexpr int kDelayWidth = 8;     // 0 mono echoes .. 100 hard left / right
inline constexpr int kDelayTone = 9;      // 50 flat, below = lowpass, above = highpass
// PHASER (C)
inline constexpr int kPhaserStages = 4;   // notches, 2 all-passes each
inline constexpr int kPhaserFreq = 5;
inline constexpr int kPhaserFeedback = 6; // bipolar
inline constexpr int kPhaserSpread = 7;
inline constexpr int kPhaserRate = 8;
inline constexpr int kPhaserDepth = 9;

// DELAY SYNC divisions, in beats (quarter notes): 1/64 .. 1 bar.
inline constexpr int kDelayDivisionCount = 17;
inline constexpr double kDelayDivisionBeats[kDelayDivisionCount] = {
    0.0625, 1.0 / 12.0, 0.125, 1.0 / 6.0, 0.1875, 0.25, 1.0 / 3.0, 0.375, 0.5,
    2.0 / 3.0, 0.75, 1.0, 4.0 / 3.0, 1.5, 2.0, 3.0, 4.0};

struct FxParamSpec {
    const char *key; // JSON key in the kit's `fx` object, "" = unused slot
    int min;
    int max;
    int def;
};

inline constexpr FxParamSpec kFxParamSpecs[kFxCount][kFxParamCount] = {
    {{"level", 0, 100, kFxLevelUnity}, {"", 0, 0, 0}, {"to_delay", 0, 100, 0}, {"to_phaser", 0, 100, 0},
     {"type", 0, 1, kReverbTypePlate}, {"pre_delay_ms", 0, 250, 30}, {"size", 0, 100, 50}, {"decay", 0, 100, 59},
     {"damp", 0, 100, 30}, {"width", 0, 100, 100}, {"mute", 0, 1, 0}},
    {{"level", 0, 100, kFxLevelUnity}, {"to_reverb", 0, 100, 0}, {"", 0, 0, 0}, {"to_phaser", 0, 100, 0},
     {"sync", 0, 1, 1}, {"division", 0, kDelayDivisionCount - 1, 10}, {"time_ms", 1, 2000, 300},
     {"feedback", 0, 100, 40}, {"width", 0, 100, 100}, {"tone", 0, 100, 50}, {"mute", 0, 1, 0}},
    {{"level", 0, 100, kFxLevelUnity}, {"to_reverb", 0, 100, 0}, {"to_delay", 0, 100, 0}, {"", 0, 0, 0},
     {"stages", 1, 6, 4}, {"freq", 0, 100, 50}, {"feedback", -100, 100, 0}, {"spread", 0, 100, 0},
     {"rate", 0, 100, 40}, {"depth", 0, 100, 50}, {"mute", 0, 1, 0}},
};

inline const char *const kFxJsonKeys[kFxCount] = {"reverb", "delay", "phaser"};

struct KitFxConfig {
    int sends[kPadsPerEngine][kFxCount] = {}; // per pad, 0..100
    int params[kFxCount][kFxParamCount] = {};
    // FX B's FEEDBACK EQ: the track EQ's 4 bands + low cut + gain + LFO, in
    // the echoes' loop (every repeat goes through it). Fresh = OFF.
    EqConfig delayEq;

    KitFxConfig() {
        for (int f = 0; f < kFxCount; ++f) {
            for (int p = 0; p < kFxParamCount; ++p) params[f][p] = kFxParamSpecs[f][p].def;
        }
    }

    bool operator==(const KitFxConfig &other) const {
        for (int pad = 0; pad < kPadsPerEngine; ++pad) {
            for (int f = 0; f < kFxCount; ++f) {
                if (sends[pad][f] != other.sends[pad][f]) return false;
            }
        }
        for (int f = 0; f < kFxCount; ++f) {
            for (int p = 0; p < kFxParamCount; ++p) {
                if (params[f][p] != other.params[f][p]) return false;
            }
        }
        return delayEq == other.delayEq;
    }
    bool operator!=(const KitFxConfig &other) const { return !(*this == other); }
};

inline int ClampFxParam(int fx, int param, int value) {
    if (fx < 0 || fx >= kFxCount || param < 0 || param >= kFxParamCount) return 0;
    const FxParamSpec &spec = kFxParamSpecs[fx][param];
    return ClampInt(value, spec.min, spec.max);
}

inline void SanitizeKitFx(KitFxConfig &fx) {
    for (auto &pad : fx.sends) {
        for (int &send : pad) send = ClampInt(send, 0, 100);
    }
    for (int f = 0; f < kFxCount; ++f) {
        for (int p = 0; p < kFxParamCount; ++p) fx.params[f][p] = ClampFxParam(f, p, fx.params[f][p]);
    }
    SanitizeEqConfig(fx.delayEq);
}

inline int ClampLoopMode(int mode) {
    if (mode < kLoopModeOff || mode > kLoopModeAlternate) return kLoopModeOff;
    return mode;
}

inline int ClampSynthVoiceMode(int mode) {
    if (mode < kSynthVoiceModePoly || mode > kSynthVoiceModeMono) return kSynthVoiceModePoly;
    return mode;
}

// POLY voice count (SlotConfig.polyVoiceCount): how many of the
// kVoicesPerSlot voices a POLY slot may use, 1..kVoicesPerSlot. Fewer
// voices = earlier (click-free) stealing = fewer release tails rendering at
// once, the only CPU that idle voices ever cost. MONO ignores it.
inline constexpr int kPolyVoiceCountDefault = kVoicesPerSlot;

inline int ClampPolyVoiceCount(int count) {
    if (count < 1 || count > kVoicesPerSlot) return kPolyVoiceCountDefault;
    return count;
}

inline int ClampChokeGroup(int group) {
    return ClampInt(group, 0, kChokeGroupCount);
}

inline int ClampEngineChannel(int channel) {
    return ClampInt(channel, kMidiChannelOmni, 16);
}

// Does an engine listening on `engineChannel` (1..16 or omni) answer a
// note on wire channel `channel` (0..15)?
inline bool EngineListensOnChannel(int engineChannel, int channel) {
    return engineChannel == kMidiChannelOmni || engineChannel == channel + 1;
}

// SAMPLE DELAY (SlotConfig.outputSampleDelay, SampleDelay.hpp): signed host
// samples, > 0 delays RIGHT, < 0 LEFT. The line holds this much either side
// (6000 = 125 ms at 48k: from a 1-sample Haas nudge to a distinct echo). The
// knob reaches it through a cubic law (SampleSlot.sampleDelayKnob*); the
// preset stores real samples, not a knob position.
inline constexpr int kSampleDelayMaxSamples = 6000;

// LPF and ENV > LPF resolution: the slot fields are knob units x
// kFilterFineScale (0..kFilterFineMax). VoiceFilter works in 0..100 knob
// units (double); divide at the boundary (FilterFineToKnob).
inline constexpr int kFilterFineScale = 10;
inline constexpr int kFilterFineMax = 100 * kFilterFineScale;

inline double FilterFineToKnob(int fine) {
    return (double)ClampInt(fine, 0, kFilterFineMax) / (double)kFilterFineScale;
}

inline int ClampSampleDelay(int samples) {
    return ClampInt(samples, -kSampleDelayMaxSamples, kSampleDelayMaxSamples);
}

// The knob / MIDI / automation side of SAMPLE DELAY is a POSITION in
// +-kSampleDelayKnobPositionMax through a CUBIC law, `samples = max *
// (pos / 1000)^3`: fine around 0 (the stereo-widening samples), coarse at
// the echo end. Swift twins: SampleSlot.sampleDelaySamples(knobPosition:) /
// sampleDelayKnobPosition(samples:). Several positions round to the same
// sample count near 0, so writers compare SAMPLES, not positions.
inline constexpr int kSampleDelayKnobPositionMax = 1000;

inline int SampleDelayForKnobPosition(int position) {
    const double unit = (double)ClampInt(position, -kSampleDelayKnobPositionMax, kSampleDelayKnobPositionMax)
        / (double)kSampleDelayKnobPositionMax;
    return (int)std::lround((double)kSampleDelayMaxSamples * unit * unit * unit);
}

inline int KnobPositionForSampleDelay(int samples) {
    const double unit = (double)ClampSampleDelay(samples) / (double)kSampleDelayMaxSamples;
    return ClampInt((int)std::lround((double)kSampleDelayKnobPositionMax * std::cbrt(unit)),
                    -kSampleDelayKnobPositionMax, kSampleDelayKnobPositionMax);
}

inline int ClampLfoTarget(int target) {
    if (target < kLfoTargetPitch || target > kLfoTargetPosition) return kLfoTargetPitch;
    return target;
}

inline int ClampLfoPhaseMode(int mode) {
    if (mode < kLfoPhaseModeTrig || mode > kLfoPhaseModeFree) return kLfoPhaseModeTrig;
    return mode;
}

// What the filter ENV knob (and VEL > ENV) sweep the LPF cutoff with
// (SlotConfig.filterEnvSource): the AMP ADSR (the original behaviour, every
// preset written before ENV2), ENV2 (the filter's own ADSR, same shapes and
// knob laws), or ENV2 upside down (the attack CLOSES the cutoff, the release
// brings it back to the knob).
inline constexpr int kFilterEnvSourceAmp = 0;
inline constexpr int kFilterEnvSourceEnv2 = 1;
inline constexpr int kFilterEnvSourceEnv2Inverted = 2;

inline int ClampFilterEnvSource(int source) {
    if (source < kFilterEnvSourceAmp || source > kFilterEnvSourceEnv2Inverted) return kFilterEnvSourceAmp;
    return source;
}

// One of the 6 sample slots stored in a preset. The audio data itself is NOT
// here: the adapter owns sample buffers and hands them to voices separately.
struct SlotConfig {
    // SAMPLE properties (whole FILE = [0 .. sampleLengthSmpl])
    int sampleLengthSmpl = 0;

    // USABLE portion [sampleStartSmpl .. sampleEndSmpl) - waveform dialog trim
    int sampleStartSmpl = 0;
    int sampleEndSmpl = 0;

    // PLAYABLE portion - UI sliders, permille of the USABLE portion.
    // Unconstrained relative to each other (S612-style): END before START =
    // reverse playback, LOOP may sit outside [START..END].
    int sampleStartPm = 0;
    int sampleEndPm = 1000;
    int sampleLoopPm = 0;

    // Fine-tune offsets (samples) added AFTER the permille translation.
    int sampleStartOffsetSmpl = 0;
    int sampleEndOffsetSmpl = 0;
    int sampleLoopOffsetSmpl = 0;
    int sampleGainDb = 0;
    // Wavetable browsing: single-cycle length in frames, 0 = OFF, or a
    // NEGATIVE divisor -N = the file split into N waves (SingleCycleFrames).
    // The engine only needs it to map the WAVE POSITION MIDI element onto
    // the trim.
    int sampleSingleCycleSmpl = 0;

    int loopMode = kLoopModeOff;
    int loopCrossfadePerc = 0; // 0..100, of the PLAYABLE portion
    int randomStartPerc = 0;   // 0..100, randomize start toward play_end

    // SYNTH properties (0..100 knob positions unless noted)
    bool mute = false;
    bool solo = false;
    int rootKey = 60; // MIDI note played at original pitch
    int octave = 0;   // -2..+2
    int coarse = 0;   // semitones -12..+12
    int fine = 0;     // cents -50..+50
    int lfoRate = 18;
    int lfoDepth = 0;
    int lfoDelay = 0;
    int lfoTarget = kLfoTargetPitch;
    int lfoPhaseMode = kLfoPhaseModeFree;
    int filterHpf = 0;
    int filterGain = 0;
    // LPF and ENV are stored x10 (0..1000, "pm" like the play points): a
    // 0..100 step is ~120 cents of cutoff, audible as stairs under automation
    // with resonance up. The filter's knob-unit domain stays 0..100 (double).
    int filterLpf = kFilterFineMax;
    int filterVelToEnv = 0;
    int filterHpfReso = 0; // no UI yet: reserved resonance, 0 = Butterworth
    int filterLpfReso = 0; // no UI yet: reserved resonance, 0 = Butterworth
    int envAttack = 0;
    int envDecay = 0;
    int envSustain = 100;
    int envRelease = 50;
    int filterEnv = 0; // amp-env amount into LPF cutoff, 0..kFilterFineMax (x10 knob units)
    int filterKeyToLpf = 0; // keyboard tracking into LPF cutoff, 0..100 (50 = 1:1, 100 = 2:1)
    int filterEnvSource = kFilterEnvSourceAmp; // ENV knob's envelope: AMP / ENV2 / -ENV2
    // ENV2: the filter's own ADSR (0..100 knobs, the amp ADSR's laws).
    int env2Attack = 0;
    int env2Decay = 40;
    int env2Sustain = 0;
    int env2Release = 40;
    bool filterBypass = true; // FILTER section (HPF/GAIN/LPF) out of the path; OFF by default = transparent
    int chorusMode = 0; // JUNO-60 chorus on the slot output: 0 OFF, 1 I, 2 II (Chorus.hpp)
    int filterLpfSlopeDb = kLpfSlope24; // 24 / 18 / 12 dB/oct, ladder output tap
    bool eqOn = false; // 4-band EQ on the slot output, before the chorus (Eq.hpp)
    EqBandConfig eqBands[kEqBandCount] = {
        {false, kEqDefaultFreqDeciHz[0], 0, kEqDefaultQMilli[0]},
        {false, kEqDefaultFreqDeciHz[1], 0, kEqDefaultQMilli[1]},
        {false, kEqDefaultFreqDeciHz[2], 0, kEqDefaultQMilli[2]},
        {false, kEqDefaultFreqDeciHz[3], 0, kEqDefaultQMilli[3]},
    };
    int eqGainDeciDb = 0; // EQ output gain, 1/10 dB, +-kEqOutGainMaxDeciDb (after the bands, follows eqOn)
    int eqLfoSpeed = kEqLfoSpeedDefault; // EQ LFO on band 3's frequency: SPEED 0..100 (synth LFO law)
    int eqLfoDepth = 0; // DEPTH 0..100, 0 = LFO off (not run at all)
    bool eqLowCutOn = false; // EQ LOW CUT (36 dB/oct, before the bands; follows eqOn)
    int eqLowCutFreqDeciHz = kEqLowCutDefaultFreqDeciHz;
    int filterBassComp = 10; // TEMP tuning door: ladder bass make-up 0..100, 100 = kLadderBassCompAmount
    bool filterHighQuality = false; // ladder HQ at every RES (OFF = RES > 50 only, VoiceFilter.hpp)
    int analog = 0; // ANALOG 0..100: how much of the VOICE TUNING table this preset hears (VoiceTuning.hpp)
    int polyVoiceCount = kPolyVoiceCountDefault; // POLY voices 4 / 6 / 8 (ClampPolyVoiceCount)
    int outputSpread = 0; // bipolar -50..50: alternating stereo spread
    int outputPan = 50;
    int outputLevel = 100;
    int outputSampleDelay = 0; // signed host samples, > 0 delays RIGHT, < 0 LEFT (SampleDelay.hpp)
    int velToLevel = 50; // 0 = full level (no dynamics), 100 = full velocity curve
    int synthVoiceMode = kSynthVoiceModePoly; // per-slot polyphony (poly/mono)
    int portamentoTime = 0; // 0..100 glide time, 0 = off (MONO + MULTI only)
    int chokeGroup = 0; // 0 = none, 1..kChokeGroupCount, scoped to the pad's engine
    // ONE-SHOT (the ENV group title): the amp ADSR is out of the path (flat
    // at 1) and a note-off is ignored — the pad plays to its END, the way a
    // drum machine hit does. A LOOPING pad still stops at note-off (short
    // fixed fade, kOneShotLoopReleaseSeconds). ENV2 runs A-D-S over the
    // hit; its RELEASE never sounds (the voice ends with the sample).
    bool oneShot = false;

    // AUDIO routing: 0 = MASTER, 1..kIndividualOutputCount = OUT n (1..7).
    // OXO DRUMS: 0 = the TRACK (the pad's engine: its output, its level).
    int output = kOutputMaster;

    // VOICE routing
    int channel = 1; // MIDI channel 1..16 (MULTI mode: chromatic on this channel)
    int key = 60;    // trigger note 0..127 (SINGLE mode only)
};

struct EngineConfig {
    // Oxo Drums plays SINGLE (pad) mode: a slot answers its `key` on its
    // engine's channel. MULTI (chromatic omni) is kept for tests / a future
    // keyboard mode.
    int voiceMode = kVoiceModeSingle;
    // Per-engine MIDI channel (1..16, kMidiChannelOmni = any). Default
    // engines 1..4 = channels 1..4. Host MIDI only: the internal sequencer addresses pads
    // by slot index (SamplerEngine::PadNoteOn).
    int engineChannel[kEngineCount] = {1, 2, 3, 4};
    // ENGINE mute / solo (the track's M): decided before the pad's own mute
    // / solo in SlotAudible. Like the pads', they gate the AUDIO (the
    // render's 5 ms fade, post effects), not the notes: a long note muted
    // goes silent at once, unmuted it is heard again.
    bool engineMute[kEngineCount] = {};
    bool engineSolo[kEngineCount] = {};
    // ENGINE LEVEL (the top bar's knob after each engine tab): a dB trim
    // (-48...+12, 0 = unity) on the engine's TRACK-routed pads (slot
    // `output` 0), applied in the pad's level (smoothed with it). A pad on
    // an individual OUT skips it (the engine's mute / solo still gate it).
    int engineLevelDb[kEngineCount] = {};
    // ENGINE OUTPUT (the mixer's track chip): where the engine's TRACK-routed
    // pads leave the plugin, 0 = MASTER, 1..kIndividualOutputCount = OUT n.
    int engineOutput[kEngineCount] = {};
    // ENGINE (TRACK) EQ (the mixer's EQ chip): one EQ on the sum of the
    // engine's TRACK-routed pads, after their own slot effects and the
    // engine level; a pad on an individual OUT skips it. OFF = the direct
    // path (no bus, bit-transparent).
    EqConfig engineEq[kEngineCount];
    // ENGINE (KIT) SEND EFFECTS (the mixer's FX A / B / C and every pad's
    // sends, SendEffects.hpp): sends at 0 and the FX asleep = no bus.
    KitFxConfig engineFx[kEngineCount];
    int masterOutputDb = 0;
    // "Let me hear everything for a sec": every slot mixes to MASTER, the
    // per-slot `output` untouched. RUNTIME ONLY — never stored in a preset or
    // a session (see AGENTS.md): it exists so auditioning an old preset in a
    // session with no individual tracks wired up is not half-silent.
    bool bypassIndividualOuts = false;
    // RUNTIME ONLY, diagnostics: skips the per-voice filter chain (HPF, GAIN,
    // LPF) so playback/pitch tests see the raw sample path. The LPF ladder has
    // no "knob at rest" bypass of its own (see VoiceFilter.hpp).
    bool bypassVoiceFilters = false;
    SlotConfig slots[kSlotCount];
};

// Clamp invariants from the spec, applied on load AND after every edit.
inline void SanitizeSlotConfig(SlotConfig &slot) {
    if (slot.sampleLengthSmpl < 0) slot.sampleLengthSmpl = 0;
    slot.sampleStartSmpl = ClampInt(slot.sampleStartSmpl, 0, slot.sampleLengthSmpl);
    slot.sampleEndSmpl = ClampInt(slot.sampleEndSmpl, 0, slot.sampleLengthSmpl);

    slot.sampleStartPm = ClampInt(slot.sampleStartPm, 0, 1000);
    slot.sampleEndPm = ClampInt(slot.sampleEndPm, 0, 1000);
    slot.sampleLoopPm = ClampInt(slot.sampleLoopPm, 0, 1000);
    slot.sampleGainDb = ClampInt(slot.sampleGainDb, -12, 12);

    slot.loopMode = ClampLoopMode(slot.loopMode);
    slot.loopCrossfadePerc = ClampInt(slot.loopCrossfadePerc, 0, 100);
    slot.randomStartPerc = ClampInt(slot.randomStartPerc, 0, 100);

    slot.rootKey = ClampInt(slot.rootKey, 0, 127);
    slot.octave = ClampInt(slot.octave, -2, 2);
    slot.coarse = ClampInt(slot.coarse, -12, 12);
    slot.fine = ClampInt(slot.fine, -50, 50);
    slot.lfoRate = ClampInt(slot.lfoRate, 0, 100);
    slot.lfoDepth = ClampInt(slot.lfoDepth, 0, 100);
    slot.lfoDelay = ClampInt(slot.lfoDelay, 0, 100);
    slot.lfoTarget = ClampLfoTarget(slot.lfoTarget);
    slot.lfoPhaseMode = ClampLfoPhaseMode(slot.lfoPhaseMode);
    slot.filterHpf = ClampInt(slot.filterHpf, 0, 100);
    slot.filterGain = ClampInt(slot.filterGain, 0, 100);
    slot.filterLpf = ClampInt(slot.filterLpf, 0, kFilterFineMax);
    slot.filterVelToEnv = ClampInt(slot.filterVelToEnv, 0, 100);
    slot.filterHpfReso = ClampInt(slot.filterHpfReso, 0, 100);
    slot.filterLpfReso = ClampInt(slot.filterLpfReso, 0, 100);
    slot.envAttack = ClampInt(slot.envAttack, 0, 100);
    slot.envDecay = ClampInt(slot.envDecay, 0, 100);
    slot.envSustain = ClampInt(slot.envSustain, 0, 100);
    slot.envRelease = ClampInt(slot.envRelease, 0, 100);
    slot.filterEnv = ClampInt(slot.filterEnv, 0, kFilterFineMax);
    slot.filterKeyToLpf = ClampInt(slot.filterKeyToLpf, 0, 100);
    slot.filterEnvSource = ClampFilterEnvSource(slot.filterEnvSource);
    slot.env2Attack = ClampInt(slot.env2Attack, 0, 100);
    slot.env2Decay = ClampInt(slot.env2Decay, 0, 100);
    slot.env2Sustain = ClampInt(slot.env2Sustain, 0, 100);
    slot.env2Release = ClampInt(slot.env2Release, 0, 100);
    slot.chorusMode = ClampChorusMode(slot.chorusMode);
    slot.filterLpfSlopeDb = ClampLpfSlopeDb(slot.filterLpfSlopeDb);
    for (EqBandConfig &band : slot.eqBands) SanitizeEqBand(band);
    slot.eqGainDeciDb = ClampInt(slot.eqGainDeciDb, -kEqOutGainMaxDeciDb, kEqOutGainMaxDeciDb);
    slot.eqLfoSpeed = ClampInt(slot.eqLfoSpeed, 0, 100);
    slot.eqLfoDepth = ClampInt(slot.eqLfoDepth, 0, 100);
    slot.eqLowCutFreqDeciHz = ClampInt(slot.eqLowCutFreqDeciHz, kEqFreqMinDeciHz, kEqFreqMaxDeciHz);
    slot.filterBassComp = ClampInt(slot.filterBassComp, 0, 100);
    slot.analog = ClampInt(slot.analog, 0, 100);
    slot.polyVoiceCount = ClampPolyVoiceCount(slot.polyVoiceCount);
    slot.outputSpread = ClampInt(slot.outputSpread, -50, 50);
    slot.outputPan = ClampInt(slot.outputPan, 0, 100);
    slot.outputLevel = ClampInt(slot.outputLevel, 0, 100);
    slot.outputSampleDelay = ClampSampleDelay(slot.outputSampleDelay);
    slot.velToLevel = ClampInt(slot.velToLevel, 0, 100);
    slot.synthVoiceMode = ClampSynthVoiceMode(slot.synthVoiceMode);
    slot.portamentoTime = ClampInt(slot.portamentoTime, 0, 100);
    slot.chokeGroup = ClampChokeGroup(slot.chokeGroup);

    slot.output = ClampInt(slot.output, kOutputMaster, kIndividualOutputCount);

    slot.channel = ClampInt(slot.channel, 1, 16);
    slot.key = ClampInt(slot.key, 0, 127);
}

// A slot is playable when its usable portion is non-empty. An "empty" slot
// (all *_smpl = 0) fails this.
inline bool SlotHasUsableAudio(const SlotConfig &slot) {
    return slot.sampleEndSmpl > slot.sampleStartSmpl;
}

// ENGINE level: if ANY engine is soloed, only soloed engines are audible;
// otherwise a muted engine is silent.
inline bool EngineAudible(const EngineConfig &config, int engine) {
    bool anySolo = false;
    for (int e = 0; e < kEngineCount; ++e) {
        if (config.engineSolo[e]) {
            anySolo = true;
            break;
        }
    }
    if (anySolo) return config.engineSolo[engine];
    return !config.engineMute[engine];
}

// Engine level first, then the pad's own mute / solo SCOPED TO ITS ENGINE:
// solo wins over mute — if ANY pad of the engine is soloed, only soloed pads
// of that engine are audible (a solo in engine A leaves engine B alone).
inline bool SlotAudible(const EngineConfig &config, int slotIndex) {
    const int engine = SlotEngine(slotIndex);
    if (!EngineAudible(config, engine)) return false;
    bool anySolo = false;
    for (int pad = 0; pad < kPadsPerEngine; ++pad) {
        if (config.slots[SlotIndexFor(engine, pad)].solo) {
            anySolo = true;
            break;
        }
    }
    const SlotConfig &slot = config.slots[slotIndex];
    if (anySolo) return slot.solo;
    return !slot.mute;
}

// SlotAudible for every slot at once (the render's per-block gate): the
// engine / pad solo scans run once per engine.
inline SlotMask AudibleSlots(const EngineConfig &config) {
    SlotMask mask;
    for (int engine = 0; engine < kEngineCount; ++engine) {
        if (!EngineAudible(config, engine)) continue;
        bool anySolo = false;
        for (int pad = 0; pad < kPadsPerEngine && !anySolo; ++pad) anySolo = config.slots[SlotIndexFor(engine, pad)].solo;
        for (int pad = 0; pad < kPadsPerEngine; ++pad) {
            const SlotConfig &slot = config.slots[SlotIndexFor(engine, pad)];
            if (anySolo ? slot.solo : !slot.mute) mask.Set(SlotIndexFor(engine, pad));
        }
    }
    return mask;
}

// Playback speed in source samples per output sample, before host-rate
// compensation. note = the played MIDI note (chromatic in MULTI mode;
// == slot.key in SINGLE mode). The adapter multiplies by
// (fileSampleRate / hostSampleRate).
// SINGLE mode (Oxo Drums): a pad hit PLAYS kSinglePadPlayedNote, tuned
// against slot.rootKey like a MULTI note — root 60 = original pitch, a
// 2048-frame wavetable (root ~17) sounds at C. A host note only reaches the
// pad when note == key (offset 0); the internal pad path passes key + the
// sequencer's PITCH lane offset, so the played note = 60 + offset.
inline constexpr int kSinglePadPlayedNote = 60;

// The note a voice PLAYS (pitch + KEY > LPF): MULTI = the MIDI note, SINGLE
// = kSinglePadPlayedNote + the offset from the pad's key.
inline int PlayedNoteForVoice(const SlotConfig &slot, int note,
                              int voiceMode = kVoiceModeMulti) {
    return voiceMode == kVoiceModeSingle ? kSinglePadPlayedNote + (note - slot.key) : note;
}

inline double PitchRatioForNote(const SlotConfig &slot, int note,
                                int voiceMode = kVoiceModeMulti) {
    const double semitones = (double)(PlayedNoteForVoice(slot, note, voiceMode) - slot.rootKey) +
                             (double)slot.octave * 12.0 +
                             (double)slot.coarse +
                             (double)slot.fine / 100.0;
    return std::pow(2.0, semitones / 12.0);
}

} // namespace sampler
} // namespace oxo
