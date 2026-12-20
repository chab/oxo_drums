#pragma once

// Top-level sampler: owns the config, per-slot voice pools and voices, and
// mixes everything into a stereo output. Pure C++: the adapter feeds MIDI
// (wire channel 0..15), sample buffers and the host sample rate.
//
// Deliberate scope (current milestone):
//   - velocity shapes voice level: 127 = 0 dB, 1 = about -18 dB
//   - per-slot VEL->ENV scales the filter ENV amount per voice from note velocity
//   - filter* knobs (VoiceFilter.hpp) and lfo* knobs (VoiceLfo.hpp) run per
//     voice, refreshed every render block so sweeps act on ringing voices;
//     audition stays raw/unfiltered/unmodulated
//   - mute/solo gate at NOTE-ON time only (a mute won't cut ringing voices)

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "SamplerTypes.hpp"
#include "MidiMap.hpp"
#include "SlotRegion.hpp"
#include "AnalyzerTap.hpp"
#include "Chorus.hpp"
#include "Eq.hpp"
#include "SampleDelay.hpp"
#include "SendEffects.hpp"
#include "Voice.hpp"
#include "VoiceFilter.hpp"
#include "VoiceLfo.hpp"
#include "VoicePool.hpp"
#include "VoiceTuning.hpp"

namespace oxo {
namespace sampler {

// Knob -> seconds mapping for the amp envelope: EXPONENTIAL like the SH-101 /
// Pro-One pots (equal ratios per knob step): min * (max / min)^(knob / 100),
// knob 0 = instant (ATTACK 0 must stay bit-transparent). Per-stage ranges,
// ear-tuned: DECAY starts where the fast end became usable (below ~25 ms
// every decay is a blip, so those knob degrees were wasted); RELEASE keeps
// the 2 ms floor for choked hits. RELEASE knob 25 ~ 16 ms, 50 ~ 0.13 s,
// 75 ~ 1 s, 90 ~ 3.5 s. ATTACK is TWO segments (AttackKnobToSeconds): from
// kEnvAttackKneeKnob up it IS the DECAY law (same knob position = same
// time, the pad zone mirrors); below the knee a steeper exponential from
// kEnvAttackMinSeconds, so the lower half covers the click-softening
// 5..80 ms that the DECAY floor skips (0 -> 1 used to jump to 25 ms). The
// knee sits at 50 so the two slopes differ little (x1.10 vs x1.06 per
// step). Knob 1 ~ 5 ms, 10 ~ 13 ms, 20 ~ 32 ms, 30 ~ 80 ms, 40 ~ 0.2 s,
// 50 = 0.5 s, 75 ~ 2.2 s, 100 = 10 s.
inline constexpr double kEnvAttackMinSeconds = 0.005;
inline constexpr int kEnvAttackKneeKnob = 50;
inline constexpr double kEnvDecayMinSeconds = 0.025;
inline constexpr double kEnvDecayMaxSeconds = 10.0;
inline constexpr double kEnvReleaseMinSeconds = 0.002;
inline constexpr double kEnvReleaseMaxSeconds = 8.0;
// A live SUSTAIN change on a held note slews the level over this long
// (fader feel, no step; independent of the DECAY time so long decays do
// not make the knob sluggish).
inline constexpr double kEnvSustainSlewSeconds = 0.02;

inline double EnvKnobToSeconds(int knob, double minSeconds, double maxSeconds) {
    knob = ClampInt(knob, 0, 100);
    if (knob == 0) return 0.0;
    return minSeconds * std::pow(maxSeconds / minSeconds, (double)knob / 100.0);
}

inline double ReleaseKnobToSeconds(int knob) {
    struct Table {
        double sec[101];
        Table() {
            sec[0] = 0.0;
            for (int k = 1; k <= 100; ++k) {
                sec[k] = EnvKnobToSeconds(k, kEnvReleaseMinSeconds, kEnvReleaseMaxSeconds);
            }
        }
    };
    static const Table table;
    return table.sec[ClampInt(knob, 0, 100)];
}

inline double AttackKnobToSeconds(int knob) {
    knob = ClampInt(knob, 0, 100);
    if (knob == 0) return 0.0;
    if (knob >= kEnvAttackKneeKnob) return EnvKnobToSeconds(knob, kEnvDecayMinSeconds, kEnvDecayMaxSeconds);
    const double knee = EnvKnobToSeconds(kEnvAttackKneeKnob, kEnvDecayMinSeconds, kEnvDecayMaxSeconds);
    return kEnvAttackMinSeconds * std::pow(knee / kEnvAttackMinSeconds, (double)knob / (double)kEnvAttackKneeKnob);
}

// Velocity gain curve (always-on):
//   - MIDI 127 => 0 dB (1.0)
//   - MIDI 1   => ~-18 dB
// Concave taper so low-mid velocities stay musical.
inline float VelocityGainFromMidiValue(int velocity) {
    const int clamped = ClampInt(velocity, 1, 127);
    const double normalized = (double)clamped / 127.0;
    const double attenuationDb = -18.0 * std::pow(1.0 - normalized, 1.2);
    return (float)std::pow(10.0, attenuationDb / 20.0);
}

inline float VelocityUnitFromMidiValue(int velocity) {
    const int clamped = ClampInt(velocity, 1, 127);
    return (float)clamped / 127.0f;
}

// VEL > LEVEL knob scales the velocity gain's dB attenuation linearly:
// 0 = full level regardless of velocity, 100 = the full curve above.
inline float VelocityLevelGain(float rawVelocityGain, int velToLevel) {
    const int amount = ClampInt(velToLevel, 0, 100);
    if (amount >= 100) return rawVelocityGain;
    if (amount <= 0) return 1.0f;
    return (float)std::pow((double)rawVelocityGain, (double)amount / 100.0);
}

// Applied output gain smoothing: a few-ms one-pole so LEVEL/PAN/VEL>LEVEL
// jumps (mapped-CC gate sequences, UI knob drags) ramp instead of stepping the
// gain mid-waveform, which clicks. Keeps CC gates crisp — faster than most
// analog VCAs slew — while removing the single-sample cliff.
constexpr double kGainSmoothSeconds = 0.003;

inline float GainSmoothingCoeff(double sampleRate) {
    if (sampleRate <= 0.0) return 1.0f;
    return (float)(1.0 - std::exp(-1.0 / (kGainSmoothSeconds * sampleRate)));
}

// The single voice a MONO slot plays on: retriggering restarts THIS voice, so
// a mono slot never consumes the rest of the pool, and portamento always has
// one predictable voice to glide.
inline constexpr int kMonoVoiceIndex = 0;

// MONO retrigger anti-click: the note being cut is handed to a spare voice
// (1..kVoicesPerSlot-1, unused by a mono slot) and faded out over this time
// from its current level, while the new note starts clean on the mono voice.
// Restarting in place stepped three things at once (playhead position, amp
// level to 0, filter state to 0) = a click on every retrigger during a
// release or a held note. Ear-tune: long enough to hide the step on a deep
// bass, short enough to still read as a mono cut.
inline constexpr double kMonoRetriggerFadeSeconds = 0.005;

// POLY voice stealing anti-click, the same idea: the stolen voice (oldest
// release, else oldest held) is copied to a TAIL voice — a small per-slot
// pool outside the note pool, invisible to MIDI — and faded there over
// kMonoRetriggerFadeSeconds while the new note starts clean on its index.
// Tails only ever live one fade, so the pool is small; when it is full
// (more steals than tails within 5 ms) the steal restarts in place.
inline constexpr int kStealTailVoicesPerSlot = 4;

// ONE-SHOT pad that LOOPS: the note-off still stops it (the loop would run
// forever), on a fixed short fade — ENV1 is out of the path, its RELEASE
// knob must not matter. Longer than the retrigger tail: this is a stop the
// ear hears in isolation, not a cut hidden under a new hit.
inline constexpr double kOneShotLoopReleaseSeconds = 0.02;

// PITCH BEND: fixed +-7 semitones at full wheel deflection (no UI range knob).
// Not preset state — a wheel position belongs to the controller, not the
// document — so it is reset when a preset is LOADED, never saved.
inline constexpr double kPitchBendSemitones = 7.0;

// PORTAMENTO (MONO + MULTI mode only, knob > 0 = on): SH-101 "auto" flavour —
// overlapping (legato) notes glide, detached notes snap. The knob is the GLIDE
// TIME, squared for finer control at the short end; the one-pole reaches ~95%
// of the interval in that time, so tau = time / 3.
inline constexpr double kPortamentoMaxSeconds = 2.0;
inline constexpr double kPortamentoTimeConstantDivisor = 3.0;

inline double PortamentoKnobToSeconds(int knob) {
    const double normalized = (double)ClampInt(knob, 0, 100) / 100.0;
    return normalized * normalized * kPortamentoMaxSeconds;
}

// One-pole factor applied to the remaining semitone offset once per glide
// update interval. 0 = no glide (knob at 0, or a nonsense sample rate).
inline double PortamentoDecayPerUpdate(int knob, double sampleRate) {
    const double seconds = PortamentoKnobToSeconds(knob);
    if (seconds <= 0.0 || sampleRate <= 0.0) return 0.0;
    const double tau = seconds / kPortamentoTimeConstantDivisor;
    return std::exp(-(double)kGlideUpdateIntervalSamples / (tau * sampleRate));
}

// Raw audition (LOAD dialog preview) plays at the level a center-panned
// full-level voice would: unity.
inline constexpr float kAuditionGain = 1.0f;
// ReleaseAudition (the editor's MIDI-played preview letting a key go) fades
// out over this long instead of StopAudition's dead cut.
inline constexpr double kAuditionReleaseSeconds = 0.005;

// Post-slot PAN as a balance control: center leaves both channels unchanged;
// turning left/right attenuates only the opposite side.
inline void PostPanBalanceGains(int panKnob, float &gainL, float &gainR) {
    const double normalized = (double)ClampInt(panKnob, 0, 100) / 100.0;
    gainL = (float)std::fmin(1.0, 2.0 * (1.0 - normalized));
    gainR = (float)std::fmin(1.0, 2.0 * normalized);
}

// SPREAD placement: knob 0 = hard left, 50 = center, 100 = hard right. Same
// balance law as PAN (center = 1.0 / 1.0, never an equal-power -3 dB), so a
// default slot is bit-transparent; a stereo sample's own channels are its
// image, the law only has to leave them alone at rest.
inline void PanGains(int panKnob, float &gainL, float &gainR) {
    PostPanBalanceGains(panKnob, gainL, gainR);
}

// ---------------------------------------------------------------------------
// Sequencer control-lane wire codec
//
// Control lanes ride the steps engine's CC transport unchanged, so the value
// crosses THREE hops and every one of them must agree:
//   1. SequencerStore encodes the step as `mod + 101` (lane values are
//      "value + 1" because the core treats lane 0 as "emit nothing").
//   2. TrackGenerator emits `laneValue - 1` as the wire value — 0...200,
//      one bit too wide for a CC data byte, so AssignCCLaneWireValue splits
//      bit 7 into BIT 6 OF THE CONTROLLER byte: controller `code` (1..11)
//      carries values 0..127, controller `code + 64` (65..75) carries
//      128..200. Internal stream only — external MIDI CC and MIDI-learn
//      never meet these controllers (and portamento CC 65 is force-disabled
//      in refreshAppPlayConfiguration, now for two reasons).
//   3. The reassembled wire value 0 is a legitimate -100 and must not be
//      mistaken for "no event".
// Oxo Drums' POSITION lane (kControlTargetPositionCode) is the exception:
// its wire value IS the 1-based slice number, no offset (DrumsPlayEngine
// routes it around DecodeControlModulationWireValue).
// Decoding lives here (owned core, unit-tested) rather than in the adapters:
// an off-by-one here silently mistunes every control lane.
// ---------------------------------------------------------------------------
inline constexpr int kControlModulationWireOffset = 100;
inline constexpr int kControlModulationWireMax = 200;

inline bool DecodeControlModulationWireValue(int wireValue, int &outModulation) {
    if (wireValue < 0 || wireValue > kControlModulationWireMax) {
        return false;
    }
    outModulation = wireValue - kControlModulationWireOffset;
    return true;
}

class SamplerEngine {
public:
    static constexpr int kControlTargetCount = 20;
    // POSITION (Oxo Drums' pad path) is the one target that is not a
    // bipolar offset: its value is an ABSOLUTE 1-based slice of the pad's
    // single-cycle grid (0 = OFF, the trim's own wave), carried on the wire
    // as-is (no +100 offset), captured by the voice at note-on.
    static constexpr int kControlTargetPositionCode = 13;
    static constexpr int kControlTargetPositionIndex = kControlTargetPositionCode - 1;
    static constexpr int kSliceMax = kControlModulationWireMax;
    // SEND A / B / C (Oxo Drums' pad path, codes 18..20 = FX 0..2): offsets
    // of the pad's mixer sends (KitFxConfig::sends, 0..100), read by the
    // send path (SlotSendLevel), not by ModulatedSlotConfig.
    static constexpr int kControlTargetSendFirstCode = 18;
    static_assert(kControlTargetSendFirstCode - 1 + kFxCount == kControlTargetCount, "one target per send");
    static constexpr double kSmoothMaxSeconds = 1.0;
    // Slot effects SLEEP (RenderAddRouted): no voice and an output below
    // this peak (-120 dBFS) for this long.
    static constexpr float kEffectsSleepPeak = 1.0e-6f;
    static constexpr double kEffectsSleepSeconds = 0.5;
    // MUTE / SOLO gate a slot's AUDIO (post effects, pre bus / sends): a
    // linear fade of this length, no click.
    static constexpr double kMuteFadeSeconds = 0.005;

    void SetHostSampleRate(double sampleRate) {
        mHostSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;
        mGainSmoothK = GainSmoothingCoeff(mHostSampleRate);
        for (int i = 0; i < kSlotCount; ++i) {
            mEq[i].Prepare(mHostSampleRate);
            mAnalyzerTap.Prepare(mHostSampleRate);
            mChorus[i].Prepare(mHostSampleRate);
            mSampleDelay[i].Prepare(mHostSampleRate);
            mEffectsAsleep[i] = false;
            mEffectsQuietFrames[i] = 0;
            mMuteFade[i] = 0.0f;
        }
        for (StereoEq &eq : mTrackEq) eq.Prepare(mHostSampleRate);
        for (KitFx &fx : mKitFx) fx.Prepare(mHostSampleRate);
        for (auto &gains : mSendGain) {
            for (float &gain : gains) gain = 0.0f;
        }
    }

    // The host tempo (DELAY SYNC of the send effects); <= 0 = 120.
    void SetTempo(double bpm) { mTempo = bpm > 0.0 ? bpm : 120.0; }

    // Is engine e's send effect f running (fed, or ringing out)? Tests / UI.
    bool SendEffectAwake(int engine, int f) const {
        return engine >= 0 && engine < kEngineCount && !mKitFx[engine].Asleep(f);
    }

    void SetConfig(const EngineConfig &config) {
        mConfig = config;
        mConfig.masterOutputDb = ClampInt(mConfig.masterOutputDb, -48, 12);
        for (int e = 0; e < kEngineCount; ++e) {
            mConfig.engineChannel[e] = ClampEngineChannel(mConfig.engineChannel[e]);
            mConfig.engineLevelDb[e] = ClampInt(mConfig.engineLevelDb[e], -48, 12);
            mConfig.engineOutput[e] = ClampInt(mConfig.engineOutput[e], kOutputMaster, kIndividualOutputCount);
            SanitizeEqConfig(mConfig.engineEq[e]);
            SanitizeKitFx(mConfig.engineFx[e]);
            mEngineLevelGain[e] = (float)std::pow(10.0, (double)mConfig.engineLevelDb[e] / 20.0);
        }
        for (int i = 0; i < kSlotCount; ++i) {
            SanitizeSlotConfig(mConfig.slots[i]);
        }
    }
    const EngineConfig &Config() const { return mConfig; }
    // In-place edits for mapped MIDI CCs (render thread). Callers must write
    // already-clamped values (ScaledValueForCC does): no re-sanitize here.
    EngineConfig &MutableConfig() { return mConfig; }
    void RefreshEngineLevelGain(int engine) {
        if (engine < 0 || engine >= kEngineCount) return;
        mConfig.engineLevelDb[engine] = ClampInt(mConfig.engineLevelDb[engine], -48, 12);
        mEngineLevelGain[engine] = (float)std::pow(10.0, (double)mConfig.engineLevelDb[engine] / 20.0);
    }

    // VOICE TUNING (VoiceTuning.hpp): the per-voice trim table (factory by
    // default), scaled per slot by its ANALOG knob and captured at note-on (a
    // table edit reaches the next notes, not ringing voices). ANALOG > 0 with
    // any non-zero entry switches the POLY allocator to round-robin.
    void SetVoiceTuning(const VoiceTuningConfig &tuning) { mVoiceTuning = tuning; }
    const VoiceTuningConfig &VoiceTuning() const { return mVoiceTuning; }

    // The adapter owns the audio memory and must keep it alive until the
    // slot's sample is replaced AND all its voices stopped (swap via
    // KillSlotVoices / HardStop on the render thread).
    void SetSlotSample(int slotIndex, const SampleData &sample) {
        if (slotIndex < 0 || slotIndex >= kSlotCount) return;
        mSamples[slotIndex][0] = sample;
        RecountLayers(slotIndex);
    }

    // Full slot load: kills the slot's voices (the old memory may be freed
    // right after) and resets the slot's usable portion to the whole file,
    // like inserting a fresh sample on the hardware. Call on the render
    // thread (or while rendering is stopped). Layer 0 of the round-robin
    // set; the other layers are untouched (LoadSlotSampleLayer).
    void LoadSlotSample(int slotIndex, const SampleData &sample) {
        if (slotIndex < 0 || slotIndex >= kSlotCount) return;
        KillSlotVoices(slotIndex);
        if (mAuditionActive && mAuditionSlot == slotIndex) StopAudition();
        mSamples[slotIndex][0] = sample;
        RecountLayers(slotIndex);
        SlotConfig &slot = mConfig.slots[slotIndex];
        slot.sampleLengthSmpl = sample.length > 0 ? sample.length : 0;
        slot.sampleStartSmpl = 0;
        slot.sampleEndSmpl = slot.sampleLengthSmpl;
    }

    // ROUND-ROBIN layer `layer` of the slot (0 = LoadSlotSample). An empty
    // SampleData drops the layer. The slot's voices are killed like any load
    // (the old memory may be freed right after); the trim is NOT reset — the
    // set shares one, clamped per layer at play time. The layer count is the
    // run of non-empty layers from 0 (a hole ends the set).
    void LoadSlotSampleLayer(int slotIndex, int layer, const SampleData &sample) {
        if (layer <= 0) {
            LoadSlotSample(slotIndex, sample);
            return;
        }
        if (slotIndex < 0 || slotIndex >= kSlotCount || layer >= kMaxSampleLayers) return;
        KillSlotVoices(slotIndex);
        if (mAuditionActive && mAuditionSlot == slotIndex) StopAudition();
        mSamples[slotIndex][layer] = sample;
        RecountLayers(slotIndex);
    }

    // NEW CONTENT, SAME FORMAT (the audio editor's edits, heard live): the
    // memory is swapped under the running voices, steal tails and audition —
    // nothing killed, the trim kept. Another length / channel count / rate,
    // or an empty layer, is a full LoadSlotSampleLayer. Render thread; the
    // old memory is unreferenced on return.
    void ReplaceSlotSampleAudio(int slotIndex, int layer, const SampleData &sample) {
        if (slotIndex < 0 || slotIndex >= kSlotCount || layer < 0 || layer >= kMaxSampleLayers) return;
        SampleData &current = mSamples[slotIndex][layer];
        if (current.samples == nullptr || sample.samples == nullptr || current.length != sample.length
            || current.channels != sample.channels || current.sampleRate != sample.sampleRate) {
            LoadSlotSampleLayer(slotIndex, layer, sample);
            return;
        }
        const float *old = current.samples;
        for (int v = 0; v < kVoicesPerSlot; ++v) mVoices[slotIndex][v].RebindSample(old, sample);
        for (int t = 0; t < kStealTailVoicesPerSlot; ++t) mStealTails[slotIndex][t].voice.RebindSample(old, sample);
        current = sample;
    }

    int SlotLayerCount(int slotIndex) const {
        return slotIndex < 0 || slotIndex >= kSlotCount ? 0 : mLayerCount[slotIndex];
    }

    // The layer the NEXT trigger plays (the UI's visible layer resets the
    // round-robin here so the pad plays what the waveform shows); also the
    // audition's source layer.
    void SetSlotNextLayer(int slotIndex, int layer) {
        if (slotIndex < 0 || slotIndex >= kSlotCount) return;
        mNextLayer[slotIndex] = ClampInt(layer, 0, kMaxSampleLayers - 1);
    }
    int SlotNextLayer(int slotIndex) const {
        return slotIndex < 0 || slotIndex >= kSlotCount ? 0 : mNextLayer[slotIndex];
    }

    // Deterministic random source for random start.
    void SeedRandom(std::uint32_t seed) { mRngState = seed != 0 ? seed : 1; }

    void NoteOn(int channel, int note) {
        NoteOn(channel, note, 127);
    }

    void NoteOn(int channel, int note, int velocity) {
        NoteGateOn(channel, note);
        int slots[kSlotCount];
        const int count = RouteNoteOn(mConfig, channel, note, slots);
        for (int i = 0; i < count; ++i) {
            // A pad on an OMNI engine answers any channel's off; on a fixed
            // channel only that channel's (engine B's note 36 must not
            // release engine A's).
            int voiceChannel = channel;
            if (mConfig.voiceMode == kVoiceModeSingle &&
                mConfig.engineChannel[SlotEngine(slots[i])] == kMidiChannelOmni) {
                voiceChannel = SlotVoicePool::kAnyChannel;
            }
            StartSlotVoice(slots[i], note, velocity, voiceChannel);
        }
    }

    // ---------------------------------------------------------------------
    // PAD path: the internal sequencer (one track per pad) and the pad grid
    // address slots DIRECTLY, no MIDI routing, no channel/key lookup — 64
    // pads do not fit 16 channels, and a pad renamed under a held step must
    // still get its off. Voices are tagged kPadChannel so host note-offs
    // never release them and vice versa. Empty pads are skipped like a
    // routed note; a muted one plays silently (no pad light).
    // ---------------------------------------------------------------------
    // `semitoneOffset` = the sequencer's PITCH lane: 0 plays the pad at its
    // tuning, +12 an octave up (SINGLE mode plays note 60 + offset against
    // the pad's ROOT, see PlayedNoteForVoice).
    void PadNoteOn(int slotIndex, int velocity, int semitoneOffset = 0) {
        if (slotIndex < 0 || slotIndex >= kSlotCount) return;
        const SlotConfig &slot = mConfig.slots[slotIndex];
        if (!SlotHasUsableAudio(slot)) return;
        StartSlotVoice(slotIndex, slot.key + semitoneOffset, velocity, SlotVoicePool::kPadChannel);
        if (SlotAudible(mConfig, slotIndex)) mPadTriggerMask.Set(slotIndex);
    }

    // Pads triggered through the pad path since the last call (a step whose
    // on AND off land inside one buffer never shows up in MidiActivityMask,
    // yet its pad must still flash). Returns and clears the latch.
    SlotMask TakePadTriggerMask() {
        const SlotMask mask = mPadTriggerMask;
        mPadTriggerMask.Clear();
        return mask;
    }

    // Releases the pad's voices started by PadNoteOn with this
    // `semitoneOffset`, or every pad-path voice of the pad when it is
    // kAnyPadOffset (a step's off must not cut the next step's overlapping
    // note when the LENGTH lane runs long; both ARE released when they play
    // the same pitch, like MIDI).
    static constexpr int kAnyPadOffset = -1000;

    void PadNoteOff(int slotIndex, int semitoneOffset = kAnyPadOffset) {
        if (slotIndex < 0 || slotIndex >= kSlotCount) return;
        const int note = semitoneOffset == kAnyPadOffset ? -1 : mConfig.slots[slotIndex].key + semitoneOffset;
        int voices[kVoicesPerSlot];
        int released = 0;
        for (int v = 0; v < kVoicesPerSlot; ++v) {
            if (mPools[slotIndex].State(v) != SlotVoicePool::kVoiceHeld) continue;
            if (mPools[slotIndex].Channel(v) != SlotVoicePool::kPadChannel) continue;
            if (note >= 0 && mPools[slotIndex].Note(v) != note) continue;
            voices[released++] = v;
        }
        for (int i = 0; i < released; ++i) {
            mPools[slotIndex].ReleaseNoteFromChannel(mPools[slotIndex].Note(voices[i]),
                                                     SlotVoicePool::kPadChannel);
            mVoices[slotIndex][voices[i]].Release();
        }
    }

    // The pad menu's "Stop playing": every voice of the pad, whoever started
    // it (pad path, host MIDI, preview), goes to the choke fade; a later
    // note-off finds nothing. Slot effects (delay, chorus) ring out.
    void StopPad(int slotIndex) {
        if (slotIndex < 0 || slotIndex >= kSlotCount) return;
        ChokeSlot(slotIndex);
    }

    // Pad-addressed control lanes (the sequencer's parameter lane for a
    // pad): the slot-index twin of SetControlModulation. POSITION takes the
    // slice number (0..kSliceMax), every other target a -100..100 offset.
    void SetPadControlModulation(int slotIndex, int targetCode, int value) {
        const int targetIndex = targetCode - 1;
        if (slotIndex < 0 || slotIndex >= kSlotCount) return;
        if (targetIndex < 0 || targetIndex >= kControlTargetCount) return;
        mControlMods[slotIndex][targetIndex] = targetIndex == kControlTargetPositionIndex
            ? ClampInt(value, 0, kSliceMax)
            : ClampInt(value, -100, 100);
    }

    // The slice the next note-on of this pad would capture (0 = none).
    int PadSlice(int slotIndex) const {
        if (slotIndex < 0 || slotIndex >= kSlotCount) return 0;
        return mControlMods[slotIndex][kControlTargetPositionIndex];
    }

    // Pad twin of ApplyControlTargetMasks: bit (code-1) of maskBySlot[s]
    // means "a live lane currently addresses target code on pad s"; every
    // other modulation cell is zeroed, every buffer.
    void ApplyPadControlTargetMasks(const std::uint32_t maskBySlot[kSlotCount]) {
        for (int slot = 0; slot < kSlotCount; ++slot) {
            for (int target = 0; target < kControlTargetCount; ++target) {
                if ((maskBySlot[slot] & (1u << target)) == 0) {
                    mControlMods[slot][target] = 0;
                }
            }
        }
    }

    // SMOOTH (the lane's slew knob, 0..100, 0 = instant): the offset the
    // synth params see (`ModulatedSlotConfig`) glides toward the lane's
    // value with a one-pole of time constant SmoothKnobToSeconds, updated
    // per render block. POSITION / LOOP MODE / SAMPLE DELAY read the raw
    // cell (discrete targets, never slewed).
    void SetPadControlSmooth(int slotIndex, int targetCode, int percent) {
        const int targetIndex = targetCode - 1;
        if (slotIndex < 0 || slotIndex >= kSlotCount) return;
        if (targetIndex < 0 || targetIndex >= kControlTargetCount) return;
        const std::uint8_t next = (std::uint8_t)ClampInt(percent, 0, 100);
        // Slew switched on: start from where the param IS (the raw cell).
        if (mControlSmooth[slotIndex][targetIndex] == 0 && next != 0) {
            mControlModsSmoothed[slotIndex][targetIndex] = (double)mControlMods[slotIndex][targetIndex];
        }
        mControlSmooth[slotIndex][targetIndex] = next;
    }

    // Knob 0..100 -> seconds, square law: 25 = 62 ms, 50 = 250 ms, 100 = 1 s.
    static double SmoothKnobToSeconds(int percent) {
        const double unit = (double)ClampInt(percent, 0, 100) / 100.0;
        return unit * unit * kSmoothMaxSeconds;
    }

    // The slewed offset a synth param sees (the raw cell when SMOOTH is 0).
    int SmoothedControlModulation(int slotIndex, int targetCode) const {
        const int targetIndex = targetCode - 1;
        if (slotIndex < 0 || slotIndex >= kSlotCount) return 0;
        if (targetIndex < 0 || targetIndex >= kControlTargetCount) return 0;
        if (mControlSmooth[slotIndex][targetIndex] == 0) return mControlMods[slotIndex][targetIndex];
        return (int)std::lround(mControlModsSmoothed[slotIndex][targetIndex]);
    }

    // Releases the voices this (channel, note) actually started, wherever they
    // ended up: the config is NOT consulted, because the channel/key/mode it
    // was routed with may have been edited while the note was held (that
    // orphaned Held voices = stuck notes). outSlots, when given, receives the
    // slots that released at least one voice, for the UI activity LEDs.
    // SUSTAIN (CC 64): while the pedal is down on this channel the voices are
    // NOT released — the note is marked sustained and keeps ringing until the
    // pedal comes up (SetSustain below).
    int NoteOff(int channel, int note, int *outSlots = nullptr) {
        NoteGateOff(channel, note);
        if (channel >= 0 && channel < 16 && mSustainDown[channel] &&
            note >= 0 && note <= 127) {
            mSustainedNoteChannels[note] |= (std::uint16_t)(1u << channel);
            return 0;
        }
        return ReleaseVoicesForNote(channel, note, outSlots);
    }

    // MIDI sustain pedal (CC 64), per wire channel, standard damper semantics:
    // pedal down = note-offs on the channel sustain instead of releasing (both
    // notes already held and notes pressed while down); pedal up = every
    // sustained note releases, EXCEPT those whose key is still physically held
    // (their own note-off will release them later). Affects every note source
    // equally (host MIDI and the internal sequencer share these entry points);
    // UI slot previews go through TriggerSlot/ReleaseSlot and are unaffected.
    void SetSustain(int channel, bool down) {
        if (channel < 0 || channel > 15) return;
        mSustainDown[channel] = down;
        if (down) return;
        const std::uint16_t bit = (std::uint16_t)(1u << channel);
        for (int note = 0; note < 128; ++note) {
            if (!(mSustainedNoteChannels[note] & bit)) continue;
            mSustainedNoteChannels[note] = (std::uint16_t)(mSustainedNoteChannels[note] & ~bit);
            if (mHeldNoteChannels[note] & bit) continue; // key still down
            ReleaseVoicesForNote(channel, note);
        }
    }

    bool SustainDown(int channel) const {
        return channel >= 0 && channel < 16 && mSustainDown[channel];
    }

    // MIDI channel-mode CC 123 (All Notes Off): sends note-off semantics to
    // every held note on the channel. This deliberately goes THROUGH NoteOff,
    // so sustain pedal state is respected (Hold 1 down keeps them sustained,
    // Hold 1 up releases them).
    void AllNotesOff(int channel) {
        if (channel < 0 || channel > 15) return;
        const std::uint16_t bit = (std::uint16_t)(1u << channel);
        for (int note = 0; note < 128; ++note) {
            if (!(mHeldNoteChannels[note] & bit)) continue;
            NoteOff(channel, note);
        }
    }

    // MIDI channel-mode CC 120 (All Sound Off): immediate kill of every voice
    // currently sounding on this wire channel.
    void AllSoundOff(int channel) {
        if (channel < 0 || channel > 15) return;
        ClearHeldAndSustainedForChannel(channel);
        KillVoicesForChannel(channel);
    }

    // Pitch-bend wheel, normalized -1..+1 (14-bit center = 0). Routed by the
    // MIDI norm: in MULTI each slot follows ITS channel's wheel, in SINGLE the
    // slots trigger omni so the wheel does too (last channel to move it wins).
    void PitchBend(int channel, double normalized) {
        const double clamped = normalized < -1.0 ? -1.0 : (normalized > 1.0 ? 1.0 : normalized);
        if (channel >= 0 && channel < 16) mPitchBend[channel] = clamped;
        mPitchBendOmni = clamped;
    }

    // Preset load: the document must not inherit the wheel position it was
    // saved (or restored) under.
    void ResetPitchBend() {
        for (int i = 0; i < 16; ++i) mPitchBend[i] = 0.0;
        mPitchBendOmni = 0.0;
    }

    double PitchBendRatioForSlot(int slotIndex) const {
        if (slotIndex < 0 || slotIndex >= kSlotCount) return 1.0;
        const double normalized = mPitchBendOmni;
        if (normalized == 0.0) return 1.0;
        return std::exp2(normalized * kPitchBendSemitones / 12.0);
    }

    // Direct per-slot trigger/release used by UI audition gestures. The voice
    // is tagged kPreviewChannel so the MIDI stream cannot release it: only the
    // matching ReleaseSlot (finger up) ends it.
    void TriggerSlot(int slotIndex, int note) {
        if (slotIndex < 0 || slotIndex >= kSlotCount) return;
        if (note >= 0 && note <= 127) mPreviewNotes[slotIndex][note >> 6] |= (std::uint64_t)1 << (note & 63);
        StartSlotVoice(slotIndex, note, 100, SlotVoicePool::kPreviewChannel);
    }

    void ReleaseSlot(int slotIndex, int note) {
        if (slotIndex < 0 || slotIndex >= kSlotCount) return;
        if (note >= 0 && note <= 127) mPreviewNotes[slotIndex][note >> 6] &= ~((std::uint64_t)1 << (note & 63));
        int voices[kVoicesPerSlot];
        const int released = mPools[slotIndex].ReleaseNote(note, voices);
        for (int v = 0; v < released; ++v) {
            mVoices[slotIndex][voices[v]].Release();
        }
    }

    // Gentle: puts every voice into release.
    void ReleaseAll() {
        ClearNoteGates();
        ClearSustainedNotes();
        for (int slot = 0; slot < kSlotCount; ++slot) {
            ClearPreviewNotes(slot);
            for (int v = 0; v < kVoicesPerSlot; ++v) {
                if (mPools[slot].State(v) == SlotVoicePool::kVoiceHeld) {
                    mPools[slot].ReleaseNote(mPools[slot].Note(v));
                }
                mVoices[slot][v].Release();
            }
        }
    }

    // Bit i set while slot i has at least one HELD voice (note-on received,
    // neither released nor finished). Published to the UI every render block
    // as the slot activity LED state: derived from the pools, it self-heals
    // where event counting leaked (same-note overlaps release both voices on
    // the first off, steals and finished one-shots orphan their note-off,
    // KillAllNotes cuts any number of notes at once).
    SlotMask HeldSlotsMask() const {
        SlotMask mask;
        for (int slot = 0; slot < kSlotCount; ++slot) {
            for (int v = 0; v < kVoicesPerSlot; ++v) {
                if (mPools[slot].State(v) == SlotVoicePool::kVoiceHeld) {
                    mask.Set(slot);
                    break;
                }
            }
        }
        return mask;
    }

    // Bit i set while slot i is ADDRESSED by a held MIDI note (or a UI slot
    // preview) — this is the slot MIDI activity indicator, and it deliberately
    // reports incoming note gates, not sound:
    //   - an EMPTY slot lights up (the notes do reach it),
    //   - a short one-shot that already played out keeps the bar lit while the
    //     key is down (pool state cleared at the finish, which made the bar
    //     blink for a fraction of a poll interval, or not at all),
    //   - MUTE (and non-soloed while any slot is soloed) shows nothing: the
    //     slot is not listening.
    // Derived from the CURRENT config, so turning CHANNEL/KEY while a note is
    // held moves the lit bar. That re-read is safe here precisely because
    // nothing is released from it (see the note-off warning in VoicePool.hpp).
    // Read position of one voice in its slot's sample file, or -1 when the
    // voice is silent. UI playheads; render thread only.
    // `layer` >= 0 filters: a voice on another round-robin layer reads as
    // silent (the UI shows one layer's waveform).
    double VoicePlayheadPosition(int slot, int voice, int layer = -1) const {
        if (slot < 0 || slot >= kSlotCount || voice < 0 || voice >= kVoicesPerSlot) return -1.0;
        const Voice &v = mVoices[slot][voice];
        if (layer >= 0 && v.Layer() != layer) return -1.0;
        return v.Active() ? v.PlayheadPosition() : -1.0;
    }

    // Effective LPF knob of one voice (base + ENV + KEY + LFO), or -1 when
    // silent. Diagnostics / tests.
    double VoiceLpfEffectiveKnob(int slot, int voice) const {
        if (slot < 0 || slot >= kSlotCount || voice < 0 || voice >= kVoicesPerSlot) return -1.0;
        const Voice &v = mVoices[slot][voice];
        return v.Active() ? v.LpfEffectiveKnob() : -1.0;
    }

    // Read once per render call (pad lights): SlotAudible's engine / pad
    // solo scans are taken once per engine here, not once per slot.
    SlotMask MidiActivityMask() const {
        SlotMask mask;
        bool anyHeldNote = false;
        for (int ch = 0; ch < 16 && !anyHeldNote; ++ch) anyHeldNote = mHeldNotesPerChannel[ch] > 0;
        for (int engine = 0; engine < kEngineCount; ++engine) {
            if (!EngineAudible(mConfig, engine)) continue;
            bool anySolo = false;
            for (int pad = 0; pad < kPadsPerEngine && !anySolo; ++pad) {
                anySolo = mConfig.slots[SlotIndexFor(engine, pad)].solo;
            }
            for (int pad = 0; pad < kPadsPerEngine; ++pad) {
                const int slot = SlotIndexFor(engine, pad);
                if (SlotActive(slot, anySolo, anyHeldNote)) mask.Set(slot);
            }
        }
        return mask;
    }

    // MidiActivityMask's per-slot test (`anySolo` = a pad of the slot's
    // engine is soloed, the engine itself audible).
    bool SlotActive(int slot, bool anySolo, bool anyHeldNote) const {
        const SlotConfig &slotConfig = mConfig.slots[slot];
        if (anySolo ? !slotConfig.solo : slotConfig.mute) return false;
        // MULTI (Omni): any channel holding a note lights every slot.
        if (mConfig.voiceMode == kVoiceModeMulti ? anyHeldNote : SlotKeyHeld(slot)) return true;
        return SlotHasPreviewNote(slot) || SlotHasHeldPadVoice(slot);
    }

    // SINGLE: the slot's key held on a channel its engine hears.
    bool SlotKeyHeld(int slot) const {
        const int engineChannel = mConfig.engineChannel[SlotEngine(slot)];
        const std::uint16_t channels = engineChannel == kMidiChannelOmni
            ? (std::uint16_t)0xFFFF
            : (std::uint16_t)(1u << (engineChannel - 1));
        return (mHeldNoteChannels[ClampInt(mConfig.slots[slot].key, 0, 127)] & channels) != 0;
    }

    // Cuts every note dead, leaving audition (a UI preview, unrelated to the
    // transport) alone. Used when the host transport stops: any note whose
    // off never arrived must not survive into the next start. The sustain
    // PEDAL state survives (it belongs to the controller, and its up-event
    // still arrives with the transport stopped); the sustained-note set dies
    // with the voices it referred to.
    void KillAllNotes() {
        ClearNoteGates();
        ClearSustainedNotes();
        ResetControlModulations();
        for (int slot = 0; slot < kSlotCount; ++slot) {
            KillSlotVoices(slot);
        }
    }

    // Immediate silence (host reset / config teardown). Full reset: the
    // sustain pedal state goes too.
    void HardStop() {
        StopAudition();
        ClearNoteGates();
        ClearSustainedNotes();
        ResetControlModulations();
        for (int channel = 0; channel < 16; ++channel) mSustainDown[channel] = false;
        for (int slot = 0; slot < kSlotCount; ++slot) {
            KillSlotVoices(slot);
        }
        for (KitFx &fx : mKitFx) fx.Reset();
    }

    // Internal sequencer control lanes: channel-routed, transient per-slot
    // offsets (never written into the preset config).
    void SetControlModulation(int channel, int targetCode, int value) {
        const int targetIndex = targetCode - 1;
        if (targetIndex < 0 || targetIndex >= kControlTargetCount) return;
        const int clamped = ClampInt(value, -100, 100);
        const int wireChannel = ClampInt(channel, 0, 15) + 1;
        if (mConfig.voiceMode == kVoiceModeSingle) {
            for (int slot = 0; slot < kSlotCount; ++slot) {
                mControlMods[slot][targetIndex] = clamped;
            }
            return;
        }
        for (int slot = 0; slot < kSlotCount; ++slot) {
            if (ClampInt(mConfig.slots[slot].channel, 1, 16) == wireChannel) {
                mControlMods[slot][targetIndex] = clamped;
            }
        }
    }

    void ResetControlModulations() {
        for (int slot = 0; slot < kSlotCount; ++slot) {
            for (int target = 0; target < kControlTargetCount; ++target) {
                mControlMods[slot][target] = 0;
                mControlModsSmoothed[slot][target] = 0.0;
            }
        }
    }

    // Sequencer active-target masks, applied EVERY buffer (state, not a
    // one-shot reset — see AGENTS.md "stuck modulation" fix). Bit (code-1) of
    // maskByChannel[c] means "a live control lane currently addresses target
    // code on wire channel c+1"; every modulation cell whose bit is missing
    // is zeroed. A stale in-flight event can land after retarget / preset
    // load / sequencer-off, but it is wiped one buffer later, forever.
    void ApplyControlTargetMasks(const std::uint16_t maskByChannel[16]) {
        std::uint16_t omniMask = 0;
        if (mConfig.voiceMode == kVoiceModeSingle) {
            // SINGLE routes every channel's events to all slots, so a slot's
            // mods survive if ANY channel still addresses the target.
            for (int c = 0; c < 16; ++c) omniMask |= maskByChannel[c];
        }
        for (int slot = 0; slot < kSlotCount; ++slot) {
            const std::uint16_t mask = mConfig.voiceMode == kVoiceModeSingle
                ? omniMask
                : maskByChannel[ClampInt(mConfig.slots[slot].channel, 1, 16) - 1];
            for (int target = 0; target < kControlTargetCount; ++target) {
                if ((mask & (std::uint16_t)(1u << target)) == 0) {
                    mControlMods[slot][target] = 0;
                }
            }
        }
    }

    // UI thread: the newest `frames` of the analyzer slot's output before
    // (kAnalyzerTapIn) or after (kAnalyzerTapOut) the EQ, mono; arms the tap
    // (AnalyzerTap.hpp).
    int ReadAnalyzer(int point, float *dest, int frames) {
        return mAnalyzerTap.Read(point, dest, frames);
    }

    // Render thread: which slot the analyzer taps (Oxo Drums: the selected
    // pad; Simple: slot 0).
    void SetAnalyzerSlot(int slotIndex) { mAnalyzerSlot = ClampInt(slotIndex, 0, kSlotCount - 1); }
    // Render thread: an ENGINE's track EQ takes the tap instead (0..3, the
    // mixer's EQ open), or kEngineCount + e = engine e's DELAY FEEDBACK EQ;
    // -1 = back to the slot.
    void SetAnalyzerTrack(int target) { mAnalyzerTrack = target >= 0 && target < 2 * kEngineCount ? target : -1; }

    // The slot's EQ LFO: band 3's current frequency offset in octaves (0
    // while the LFO is off). Per-block readback for the EQ dialog's curve.
    double EqLfoOctaves(int slotIndex) const {
        if (slotIndex < 0 || slotIndex >= kSlotCount) return 0.0;
        return mEq[slotIndex].LfoOctaves();
    }
    // True while the slot's ON effects sleep (silent tail, no voice).
    bool SlotEffectsAsleep(int slotIndex) const {
        return slotIndex >= 0 && slotIndex < kSlotCount && mEffectsAsleep[slotIndex];
    }
    // `target` as SetAnalyzerTrack's: a track EQ, or a kit's delay EQ.
    double TrackEqLfoOctaves(int target) const {
        if (target >= kEngineCount && target < 2 * kEngineCount) return mKitFx[target - kEngineCount].DelayEqLfoOctaves();
        if (target < 0 || target >= kEngineCount) return 0.0;
        return mTrackEq[target].LfoOctaves();
    }

    int ControlModulation(int slotIndex, int targetCode) const {
        const int targetIndex = targetCode - 1;
        if (slotIndex < 0 || slotIndex >= kSlotCount) return 0;
        if (targetIndex < 0 || targetIndex >= kControlTargetCount) return 0;
        return mControlMods[slotIndex][targetIndex];
    }

    // Raw file audition (LOAD/waveform preview): plays the slot's sample data
    // as-is — native rate vs host rate, Hermite read unless the rates match — and NONE of
    // the slot's synth settings (pitch, envelope, loop, level, pan, mute/solo).
    // One at a time: starting replaces any current audition.
    // `slotIndex` = kPreviewSlot plays the PREVIEW sample (the browser's
    // load-free preview, SetPreviewSample) instead of a pad's.
    void StartAudition(int slotIndex) {
        const SampleData *sample = AuditionSource(slotIndex);
        StartAudition(slotIndex, 0, sample != nullptr ? sample->length : 0, 0);
    }

    // The browser's PREVIEW sample: audio owned by the adapter (kept alive
    // like a slot's until replaced on the render thread), played by
    // StartAudition(kPreviewSlot) without touching any pad. Render thread.
    void SetPreviewSample(const SampleData &sample) {
        if (mAuditionActive && mAuditionSlot == kPreviewSlot) StopAudition();
        mPreviewSample = sample;
    }

    // `rateRatio` transposes the read (1 = original pitch; a step of exactly
    // 1 = bit-exact read, anything else = Hermite read at that speed). The audio
    // editor's MIDI play uses 2^((note - root) / 12). `loop` wraps at the
    // range end instead of stopping (until StopAudition / ReleaseAudition).
    void StartAudition(int slotIndex, int startSample, int endSample, int gainDb,
                       double rateRatio = 1.0, bool loop = false) {
        StopAudition();
        const SampleData *source = AuditionSource(slotIndex);
        if (source == nullptr) return;
        const SampleData &sample = *source;
        if (sample.samples == nullptr || sample.length <= 0 || sample.sampleRate <= 0.0) return;

        const int clampedStart = ClampInt(startSample, 0, sample.length - 1);
        const int clampedEnd = ClampInt(endSample, clampedStart + 1, sample.length);
        const int clampedGainDb = ClampInt(gainDb, -12, 12);

        mAuditionSlot = slotIndex;
        mAuditionStart = clampedStart;
        mAuditionEnd = clampedEnd;
        mAuditionGain = kAuditionGain * (float)std::pow(10.0, (double)clampedGainDb / 20.0);
        mAuditionRate = rateRatio > 0.0 ? rateRatio : 1.0;
        mAuditionLoop = loop;
        mAuditionPos = (double)mAuditionStart;
        mAuditionFadeGain = 1.0f;
        mAuditionReleasing = false;
        mAuditionActive = true;
    }

    const SampleData *AuditionSource(int slotIndex) const {
        if (slotIndex == kPreviewSlot) return &mPreviewSample;
        if (slotIndex < 0 || slotIndex >= kSlotCount) return nullptr;
        return &mSamples[slotIndex][PlayableLayer(slotIndex, mNextLayer[slotIndex])];
    }

    // Note-off of a MIDI-played audition: short linear fade, then inactive.
    void ReleaseAudition() {
        if (!mAuditionActive) return;
        mAuditionReleasing = true;
    }

    // Live loop flip of the running audition (the audio editor's Loop toggle
    // under its Play preview): OFF lets it run out at the range end.
    void SetAuditionLoop(bool loop) { mAuditionLoop = loop; }

    // Read position of the audition in its sample file, -1 when silent.
    double AuditionPlayheadPosition() const { return mAuditionActive ? mAuditionPos : -1.0; }

    // MONITOR: listening level of both auditions, independent of the sample
    // and of the document. Linear amplitude, 1 = the audition level above.
    // Applied at render time so a move lands on a preview already playing.
    void SetAuditionMonitorGain(float gain) {
        mAuditionMonitorGain = gain < 0.0f ? 0.0f : (gain > 1.0f ? 1.0f : gain);
    }

    // Immediate stop (audition is a preview: no release tail wanted).
    void StopAudition() { mAuditionActive = false; }

    bool AuditionActive() const { return mAuditionActive; }

    void KillSlotVoices(int slotIndex) {
        if (slotIndex < 0 || slotIndex >= kSlotCount) return;
        ClearPreviewNotes(slotIndex);
        for (int v = 0; v < kVoicesPerSlot; ++v) {
            mVoices[slotIndex][v].Kill();
            mVoicePanOffset[slotIndex][v] = 0;
            mVoiceVelocityGain[slotIndex][v] = 1.0f;
            mVoiceVelGainKnob[slotIndex][v] = -1;
            mVoiceVelGainCached[slotIndex][v] = 1.0f;
            mVoiceVelocityUnit[slotIndex][v] = 1.0f;
            mVoiceKeyOctaves[slotIndex][v] = 0.0f;
        }
        KillStealTails(slotIndex);
        mPools[slotIndex].Reset();
        mSpreadEven[slotIndex] = false;
        mFreeLfoPhase[slotIndex] = 0.0;
    }

    // ADDS the whole sampler mix into outL/outR (everything to MASTER, slot
    // `output` ignored) and retires finished voices.
    void RenderAdd(float *outL, float *outR, int frames) {
        const StereoOutput master{outL, outR};
        RenderAddRouted(&master, 1, frames, /*forceMaster=*/true);
    }

    // Individual-outputs render: outputs[0] is MASTER, outputs[1..] are OUT
    // 1..n. Each slot goes to the bus its config names (bypass and a
    // one-output host force MASTER); a bus the host does not hand us (null
    // left, or beyond outputCount) plays its slots into a scratch buffer that
    // is thrown away — the voices still advance and retire, so a routing the
    // host ignores costs silence, never a stuck voice. AUDITION (LOAD preview)
    // and the input monitor are MASTER-only by definition.
    void RenderAdd(const StereoOutput *outputs, int outputCount, int frames) {
        RenderAddRouted(outputs, outputCount, frames, /*forceMaster=*/false);
    }

private:
    void RenderAddRouted(const StereoOutput *outputs, int outputCount, int frames,
                         bool forceMaster) {
        if (outputs == nullptr || outputCount <= 0) return;
        const bool allToMaster = forceMaster || mConfig.bypassIndividualOuts;
        const SlotMask audible = AudibleSlots(mConfig);
        const float muteFadeStep = (float)(1.0 / (kMuteFadeSeconds * mHostSampleRate));
        const float gainSmoothK = mGainSmoothK;
        // TRACK EQ: an engine whose EQ runs (or fades out, or the analyzer
        // taps it) sums its TRACK-routed pads into its own scratch pair,
        // processed and added to the engine's bus after every slot. At rest
        // the pads go straight to the bus (bit-transparent).
        float *trackL[kEngineCount] = {};
        float *trackR[kEngineCount] = {};
        float *trackBusL[kEngineCount] = {};
        float *trackBusR[kEngineCount] = {};
        bool trackTapping[kEngineCount] = {};
        for (int e = 0; e < kEngineCount; ++e) {
            const EqConfig &eqConfig = mConfig.engineEq[e];
            StereoEq &eq = mTrackEq[e];
            eq.SetConfig(eqConfig.on, eqConfig.bands, eqConfig.gainDeciDb, eqConfig.lfoSpeed, eqConfig.lfoDepth,
                         eqConfig.lowCutOn, eqConfig.lowCutFreqDeciHz);
            const int bus = allToMaster ? kOutputMaster : mConfig.engineOutput[e];
            if (bus >= outputCount || outputs[bus].left == nullptr) continue;
            trackTapping[e] = e == mAnalyzerTrack && mAnalyzerTap.Active(frames);
            if (!eq.Active() && !trackTapping[e]) continue;
            trackBusL[e] = outputs[bus].left;
            trackBusR[e] = outputs[bus].right != nullptr ? outputs[bus].right : outputs[bus].left;
            TrackScratch(e, frames, trackL[e], trackR[e]);
        }
        // SEND EFFECTS (SendEffects.hpp): an engine whose kit sends anywhere
        // gets three zeroed send pairs the pads add into (after their own
        // effects); its bank runs while fed or ringing, its returns join the
        // track sum below. No send and the bank asleep = nothing at all.
        float *sendL[kEngineCount][kFxCount] = {};
        float *sendR[kEngineCount][kFxCount] = {};
        bool engineSends[kEngineCount] = {};
        bool fxLive[kEngineCount] = {};
        for (int e = 0; e < kEngineCount; ++e) {
            for (int pad = 0; pad < kPadsPerEngine && !engineSends[e]; ++pad) {
                engineSends[e] = SlotSends(SlotIndexFor(e, pad));
            }
            fxLive[e] = engineSends[e] || mKitFx[e].Awake();
            if (!fxLive[e]) continue;
            mKitFx[e].SetConfig(mConfig.engineFx[e], mTempo);
            const bool delayEqTapped = mAnalyzerTrack == kEngineCount + e && mAnalyzerTap.Active(frames);
            mKitFx[e].SetDelayEqTap(delayEqTapped ? &mAnalyzerTap : nullptr);
            if (engineSends[e]) SendScratch(e, frames, sendL[e], sendR[e]);
        }
        bool sendFed[kEngineCount][kFxCount] = {};
        for (int slot = 0; slot < kSlotCount; ++slot) {
            AdvanceControlSmoothing(slot, frames);
            // Up to the IDLE test only fields the control lanes never move
            // are read (SAMPLE DELAY aside): the modulated copy is built for
            // the slots that render.
            const SlotConfig &baseSlot = mConfig.slots[slot];
            bool hasActiveVoice = false;
            for (int v = 0; v < kVoicesPerSlot && !hasActiveVoice; ++v) {
                hasActiveVoice = mVoices[slot][v].Active();
            }
            for (int t = 0; t < kStealTailVoicesPerSlot && !hasActiveVoice; ++t) {
                hasActiveVoice = mStealTails[slot][t].voice.Active();
            }
            const bool freeLfo = baseSlot.lfoPhaseMode == kLfoPhaseModeFree;
            const int bus = allToMaster ? kOutputMaster : PadOutputBus(baseSlot, slot);
            float *slotL = nullptr;
            float *slotR = nullptr;
            float *busL = nullptr;
            float *busR = nullptr;
            const int engine = SlotEngine(slot);
            if (ClampInt(baseSlot.output, kOutputMaster, kIndividualOutputCount) == kOutputMaster
                && trackL[engine] != nullptr) {
                busL = trackL[engine];
                busR = trackR[engine];
            } else if (bus < outputCount && outputs[bus].left != nullptr) {
                busL = outputs[bus].left;
                busR = outputs[bus].right != nullptr ? outputs[bus].right : outputs[bus].left;
            }
            // EQ, then CHORUS, then SAMPLE DELAY: slot output effects, so the
            // voices sum into a scratch pair first and the processed result is
            // added to the bus. All OFF (fades drained) = the direct path,
            // zero cost.
            StereoEq &eq = mEq[slot];
            // EQ OFF and at rest: SetConfig would only move rest targets
            // (re-set in full the block it turns on); skip its logs.
            if (baseSlot.eqOn || eq.Active()) {
                eq.SetConfig(baseSlot.eqOn, baseSlot.eqBands, baseSlot.eqGainDeciDb,
                             baseSlot.eqLfoSpeed, baseSlot.eqLfoDepth, baseSlot.eqLowCutOn,
                             baseSlot.eqLowCutFreqDeciHz);
            }
            JunoChorus &chorus = mChorus[slot];
            chorus.SetMode(baseSlot.chorusMode);
            SampleDelay &sampleDelay = mSampleDelay[slot];
            sampleDelay.SetDelay(ModulatedSampleDelay(slot));
            const bool eqOn = eq.Active();
            const bool chorusOn = chorus.Active();
            // Analyzer tap (the UI's slot, UI-armed): the slot's OWN output,
            // so while armed the slot takes the scratch path even with every
            // effect at rest — on the direct path slotL IS the bus and the
            // tap would read every pad's mix (Oxo Drums, 64 pads on MASTER).
            // A plain sum into the bus: bit-transparent, only the analyzer
            // being open costs the copy.
            const bool tapping = mAnalyzerTrack < 0 && slot == mAnalyzerSlot && busL != nullptr && mAnalyzerTap.Active(frames);
            // A pad SENDING to its kit's FX needs its own signal too (the
            // scratch path), even on a bus the host does not pull.
            const bool sending = engineSends[engine] && SlotSends(slot);
            const bool effectsOn = ((eqOn || chorusOn || sampleDelay.Active() || tapping) && busL != nullptr) || sending;
            // IDLE slot (no voice, and effects at rest or ASLEEP, no tap): it
            // adds nothing, so none of the per-block voice params are worth
            // computing (64 pads, most of them empty). Only the FREE LFO
            // keeps running.
            const float muteTarget = audible.Test(slot) ? 0.0f : 1.0f;
            if (!hasActiveVoice && (!effectsOn || (mEffectsAsleep[slot] && !tapping))) {
                mMuteFade[slot] = muteTarget;
                if (freeLfo) AdvanceFreeLfoPhase(slot, LfoParamsForSlot(baseSlot, mHostSampleRate), frames);
                // Silent: the send gains jump to their targets (no ramp to hear).
                for (int f = 0; f < kFxCount; ++f) {
                    mSendGain[slot][f] = (float)SlotSendLevel(slot, f) / 100.0f;
                }
                continue;
            }
            // Waking: the effects restart from a clean state (their tails
            // were below kEffectsSleepPeak for kEffectsSleepSeconds), any
            // glide a config change started while asleep snapped to target.
            const SlotConfig slotConfig = ModulatedSlotConfig(slot);
            if (mEffectsAsleep[slot]) {
                eq.Reset();
                chorus.Reset();
                sampleDelay.Reset();
                mEffectsAsleep[slot] = false;
                mEffectsQuietFrames[slot] = 0;
            }
            VoiceFilterParams filterParams =
                FilterParamsForSlot(slotConfig, mHostSampleRate);
            if (mConfig.bypassVoiceFilters) filterParams.bypass = true;
            const VoiceLfoParams lfoParams =
                LfoParamsForSlot(slotConfig, mHostSampleRate);
            const bool loopLfo = slotConfig.lfoTarget == kLfoTargetLoop;
            const double freeLfoBlockPhase = mFreeLfoPhase[slot];
            const VoiceLfoFrame *freeLfoFrames = nullptr;
            // FREE LFO at depth 0: every frame BuildFreeLfoFrames writes is
            // the neutral one (the voices may skip reading them).
            const bool freeLfoNeutral = ClampInt(lfoParams.depth, 0, 100) == 0;
            if (freeLfo) {
                if (hasActiveVoice && !loopLfo && !freeLfoNeutral) {
                    freeLfoFrames = BuildFreeLfoFrames(slot, lfoParams, frames);
                } else {
                    // LOOP target or depth 0 needs no per-frame buffer (all
                    // frames would be neutral): the phase still advances for
                    // the block-rate loop offset or a later depth change.
                    AdvanceFreeLfoPhase(slot, lfoParams, frames);
                }
            }
            const bool externalLfoNeutral = freeLfo && (loopLfo || freeLfoNeutral);
            // LOOP target (FREE mode only — TRIG is per-voice, the loop point
            // is per-slot): offset a transient copy of the LOOP slider by the
            // block-start LFO value (depth 100 = ±full slider range) and
            // resolve the region from it, so all loop invariants (empty-region
            // parking, crossfade lead-in clamp) come from ResolvePlayRegion.
            // Never written back to the config: it must not fight the UI,
            // undo or the mapped-CC re-assert machinery.
            SlotConfig loopRegionConfig;
            const bool loopModActive = freeLfo && loopLfo && slotConfig.lfoDepth > 0;
            if (loopModActive) {
                loopRegionConfig = slotConfig;
                const double bipolar =
                    std::sin(2.0 * 3.141592653589793 * freeLfoBlockPhase) *
                    (double)ClampInt(slotConfig.lfoDepth, 0, 100) / 100.0;
                loopRegionConfig.sampleLoopPm = ClampInt(
                    slotConfig.sampleLoopPm + (int)std::lround(bipolar * 1000.0),
                    0, 1000);
            }
            const SlotConfig &regionConfig = loopModActive ? loopRegionConfig : slotConfig;
            const PlayRegion region = ResolvePlayRegion(regionConfig);
            // MUTE / SOLO: a muted (or fading) slot takes the scratch path
            // so its sum can be faded / dropped before the bus and sends.
            const float muteFade = mMuteFade[slot];
            const bool muteSilent = muteFade == 1.0f && muteTarget == 1.0f;
            const bool scratch = effectsOn || (busL != nullptr && (muteFade != 0.0f || muteTarget != 0.0f));
            // ROUND-ROBIN: a voice on a layer of another length gets the
            // region resolved against THAT length (trim clamped, same
            // permille sliders). Resolved once per layer in use per block.
            PlayRegion layerRegions[kMaxSampleLayers];
            bool layerResolved[kMaxSampleLayers] = {};
            auto regionForLayer = [&](int layer) -> const PlayRegion & {
                if (layer < 0 || layer >= kMaxSampleLayers) return region;
                const int length = mSamples[slot][layer].length;
                if (length <= 0 || length == regionConfig.sampleLengthSmpl) return region;
                if (!layerResolved[layer]) {
                    layerRegions[layer] = ResolvePlayRegion(LayerClampedConfig(regionConfig, length));
                    layerResolved[layer] = true;
                }
                return layerRegions[layer];
            };
            // A voice that captured a SLICE at note-on (the POSITION lane)
            // plays that wave of the grid, not the trim's: its region is
            // resolved from a trim moved onto the slice (same permille
            // sliders, same layer clamp). Per voice, so a ringing slice keeps
            // playing where it started when the next step re-aims the pad.
            PlayRegion sliceRegion;
            auto regionForVoice = [&](const Voice &voice) -> const PlayRegion & {
                if (voice.Slice() <= 0) return regionForLayer(voice.Layer());
                SlotConfig sliced = regionConfig;
                const int layer = voice.Layer();
                const int length = layer >= 0 && layer < kMaxSampleLayers ? mSamples[slot][layer].length : 0;
                if (length > 0) sliced = LayerClampedConfig(sliced, length);
                SetSlotTrimToWave(sliced, voice.Slice() - 1);
                sliceRegion = ResolvePlayRegion(sliced);
                return sliceRegion;
            };
            // POSITION target: read-side wave interpolation (Voice::RenderAdd);
            // the voice only needs the wave grid the trim sits on.
            const int waveCycle = SingleCycleFrames(
                slotConfig.sampleSingleCycleSmpl, slotConfig.sampleLengthSmpl);
            const int waveCount = WaveCountForSlot(
                slotConfig.sampleLengthSmpl, slotConfig.sampleSingleCycleSmpl);
            const int waveIndex = WaveIndexForSlot(slotConfig);
            const double pitchBendRatio = PitchBendRatioForSlot(slot);
            const float level = PadLevelGain(slotConfig, slot);
            float postPanL = 1.0f;
            float postPanR = 1.0f;
            PostPanBalanceGains(slotConfig.outputPan, postPanL, postPanR);
            if (scratch) {
                EffectsScratch(frames, slotL, slotR);
            } else if (busL != nullptr) {
                slotL = busL;
                slotR = busR;
            } else {
                // Bus the host is not pulling: render into the sink so the
                // voices still advance and retire (see DiscardBuffers).
                DiscardBuffers(frames, slotL, slotR);
            }
            const double releaseSamples =
                ReleaseKnobToSeconds(slotConfig.envRelease) * mHostSampleRate;
            const double env2ReleaseSamples =
                ReleaseKnobToSeconds(slotConfig.env2Release) * mHostSampleRate;
            const int envSource = ClampFilterEnvSource(slotConfig.filterEnvSource);
            const double keyUnitsPerOctave = (double)slotConfig.filterKeyToLpf / 100.0 *
                kLpfKeyTrackMaxRatio * kLpfKnobUnitsPerOctave;
            // Per-block knob push + render, shared by the note voices and the
            // steal tails (a tail is a note voice copy: same treatment).
            auto pushAndRender = [&](Voice &voice, int panOffset, float rawVelocityGain,
                                     int &velGainKnobCache, float &velGainCached,
                                     float velocityUnit, float keyOctaves, const VoiceTune &tune) {
                float gainL = 1.0f;
                float gainR = 1.0f;
                const int pan = ClampInt(50 + panOffset, 0, 100);
                PanGains(pan, gainL, gainR);
                if (velGainKnobCache != slotConfig.velToLevel) {
                    velGainKnobCache = slotConfig.velToLevel;
                    velGainCached = VelocityLevelGain(rawVelocityGain, slotConfig.velToLevel);
                }
                const float velocityGain = velGainCached;
                voice.SetOutputGains(gainL * velocityGain * postPanL * level,
                                     gainR * velocityGain * postPanR * level,
                                     gainSmoothK);
                voice.SetRegion(regionForVoice(voice), slotConfig.loopMode);
                voice.SetWaveGrid(waveCycle,
                                  voice.Slice() > 0 && waveCount > 0 ? ClampInt(voice.Slice() - 1, 0, waveCount - 1) : waveIndex,
                                  waveCount);
                voice.SetOneShot(slotConfig.oneShot, kOneShotLoopReleaseSeconds * mHostSampleRate);
                // A retrigger / steal tail owns its own (fast) release.
                if (!voice.Fading()) voice.SetReleaseSamples(releaseSamples * tune.env1Scale);
                voice.SetSustainLevel((double)ClampInt(slotConfig.envSustain, 0, 100) / 100.0,
                                      kEnvSustainSlewSeconds * mHostSampleRate);
                voice.SetFilterEnvReleaseSamples(env2ReleaseSamples * tune.env2Scale);
                voice.SetFilterEnvSustainLevel((double)ClampInt(slotConfig.env2Sustain, 0, 100) / 100.0,
                                               kEnvSustainSlewSeconds * mHostSampleRate);
                voice.SetPitchBendRatio(pitchBendRatio);
                voice.SetFilterParams(filterParams);
                // VEL > ENV ADDS to the filter ENV amount per voice: vel 127
                // adds the whole knob (ENV 0 + VEL>ENV 100 = ENV 100), softer
                // notes proportionally less. Capped at 100 like the knob. The
                // sum drives whichever envelope the ENV label picked (-ENV2:
                // the whole amount pulls the cutoff down).
                double envAmount = FilterFineToKnob(slotConfig.filterEnv) +
                    (double)slotConfig.filterVelToEnv * (double)velocityUnit;
                if (envAmount > 100.0) envAmount = 100.0;
                voice.SetLpfEnvAmount(envAmount, envSource);
                // VOICE TUNING's LPF trim rides the key offset (both are
                // knob units on the effective cutoff).
                voice.SetLpfKeyOffset(keyUnitsPerOctave * (double)keyOctaves + tune.lpfOffsetKnob,
                                      keyUnitsPerOctave / 12.0);
                voice.SetLfoParams(lfoParams);
                voice.RenderAdd(slotL, slotR, frames, freeLfoFrames, externalLfoNeutral);
            };
            for (int v = 0; v < kVoicesPerSlot; ++v) {
                Voice &voice = mVoices[slot][v];
                if (!voice.Active()) continue;
                pushAndRender(voice, mVoicePanOffset[slot][v], mVoiceVelocityGain[slot][v],
                              mVoiceVelGainKnob[slot][v], mVoiceVelGainCached[slot][v],
                              mVoiceVelocityUnit[slot][v], mVoiceKeyOctaves[slot][v],
                              mVoiceTune[slot][v]);
                if (!voice.Active()) {
                    mPools[slot].Finish(v);
                }
            }
            for (int t = 0; t < kStealTailVoicesPerSlot; ++t) {
                StealTail &tail = mStealTails[slot][t];
                if (!tail.voice.Active()) continue;
                pushAndRender(tail.voice, tail.panOffset, tail.velocityGain,
                              tail.velGainKnob, tail.velGainCached,
                              tail.velocityUnit, tail.keyOctaves, tail.tune);
            }
            // The tap: the slot's sum before the EQ, then after it (EQ at
            // rest: out == in). Not on the discard sink (nobody hears that).
            if (tapping) mAnalyzerTap.Write(kAnalyzerTapIn, slotL, slotR, frames);
            if (scratch) {
                if (eqOn) eq.Process(slotL, slotR, frames);
                if (tapping) mAnalyzerTap.Write(kAnalyzerTapOut, slotL, slotR, frames);
                if (chorusOn) chorus.Process(slotL, slotR, frames);
                if (sampleDelay.Active()) sampleDelay.Process(slotL, slotR, frames);
                if (muteFade != muteTarget) {
                    float fade = muteFade;
                    for (int i = 0; i < frames; ++i) {
                        fade = muteTarget > fade ? std::min(muteTarget, fade + muteFadeStep)
                                                 : std::max(muteTarget, fade - muteFadeStep);
                        const float gain = 1.0f - fade;
                        slotL[i] *= gain;
                        slotR[i] *= gain;
                    }
                    mMuteFade[slot] = fade;
                }
                if (busL != nullptr && !muteSilent) {
                    for (int i = 0; i < frames; ++i) busL[i] += slotL[i];
                    if (busR != busL) {
                        for (int i = 0; i < frames; ++i) busR[i] += slotR[i];
                    }
                }
                if (sending) {
                    // Post level / pan, ramped over the block from the last
                    // block's gain (a knob move does not click).
                    for (int f = 0; f < kFxCount; ++f) {
                        const float target = (float)SlotSendLevel(slot, f) / 100.0f;
                        float gain = mSendGain[slot][f];
                        if (target == 0.0f && gain == 0.0f) continue;
                        if (muteSilent) { mSendGain[slot][f] = target; continue; }
                        const float step = (target - gain) / (float)frames;
                        float *outL = sendL[engine][f];
                        float *outR = sendR[engine][f];
                        for (int i = 0; i < frames; ++i) {
                            gain += step;
                            outL[i] += gain * slotL[i];
                            outR[i] += gain * slotR[i];
                        }
                        mSendGain[slot][f] = target;
                        sendFed[engine][f] = true;
                    }
                }
                // SLEEP: effects ON but fed silence (no voice) whose output
                // stayed below kEffectsSleepPeak for kEffectsSleepSeconds
                // (longer than any delay line or audible ring) stop running
                // until the next voice. Not while tapped: the analyzer reads
                // this block.
                if (hasActiveVoice) {
                    mEffectsQuietFrames[slot] = 0;
                } else {
                    float peak = 0.0f;
                    for (int i = 0; i < frames; ++i) {
                        peak = std::max(peak, std::max(std::fabs(slotL[i]), std::fabs(slotR[i])));
                    }
                    mEffectsQuietFrames[slot] = peak < kEffectsSleepPeak ? mEffectsQuietFrames[slot] + frames : 0;
                    if (!tapping && mEffectsQuietFrames[slot] >= (int)(kEffectsSleepSeconds * mHostSampleRate)) {
                        mEffectsAsleep[slot] = true;
                    }
                }
            }
        }
        // The kits' FX: returns into the TRACK sum before its EQ (its
        // scratch when the EQ runs, else the track's output bus).
        for (int e = 0; e < kEngineCount; ++e) {
            if (!fxLive[e]) continue;
            float *returnL = trackL[e];
            float *returnR = trackR[e];
            if (returnL == nullptr) {
                const int bus = allToMaster ? kOutputMaster : mConfig.engineOutput[e];
                if (bus < outputCount && outputs[bus].left != nullptr) {
                    returnL = outputs[bus].left;
                    returnR = outputs[bus].right != nullptr ? outputs[bus].right : outputs[bus].left;
                } else {
                    DiscardBuffers(frames, returnL, returnR);
                }
            }
            if (returnL == nullptr) continue;
            float *fedL[kFxCount] = {};
            float *fedR[kFxCount] = {};
            for (int f = 0; f < kFxCount; ++f) {
                if (!sendFed[e][f]) continue;
                fedL[f] = sendL[e][f];
                fedR[f] = sendR[e][f];
            }
            if (returnR == returnL) {
                // A mono bus takes the LEFT side, like the pads do.
                float *sinkL = nullptr;
                DiscardBuffers(frames, sinkL, returnR);
            }
            mKitFx[e].Process(fedL, fedR, returnL, returnR, frames);
        }
        for (int e = 0; e < kEngineCount; ++e) {
            if (trackL[e] == nullptr) continue;
            if (trackTapping[e]) mAnalyzerTap.Write(kAnalyzerTapIn, trackL[e], trackR[e], frames);
            if (mTrackEq[e].Active()) mTrackEq[e].Process(trackL[e], trackR[e], frames);
            if (trackTapping[e]) mAnalyzerTap.Write(kAnalyzerTapOut, trackL[e], trackR[e], frames);
            for (int i = 0; i < frames; ++i) trackBusL[e][i] += trackL[e][i];
            if (trackBusR[e] != trackBusL[e]) {
                for (int i = 0; i < frames; ++i) trackBusR[e][i] += trackR[e][i];
            }
        }
        if (outputs[kOutputMaster].left != nullptr) {
            float *masterR = outputs[kOutputMaster].right != nullptr
                ? outputs[kOutputMaster].right
                : outputs[kOutputMaster].left;
            RenderAuditionAdd(outputs[kOutputMaster].left, masterR, frames);
        }
    }

    // Zeroed stereo scratch for the effects path (the voices ADD into it).
    void EffectsScratch(int frames, float *&outL, float *&outR) {
        const std::size_t needed = (std::size_t)(frames > 0 ? frames : 0) * 2u;
        if (mEffectsScratch.size() < needed) mEffectsScratch.resize(needed);
        std::fill(mEffectsScratch.begin(), mEffectsScratch.begin() + (long)needed, 0.0f);
        outL = mEffectsScratch.data();
        outR = mEffectsScratch.data() + frames;
    }

    // Zeroed stereo pair of an engine's TRACK EQ bus (the pads ADD into it).
    void TrackScratch(int engine, int frames, float *&outL, float *&outR) {
        const std::size_t pair = (std::size_t)(frames > 0 ? frames : 0) * 2u;
        if (mTrackScratch.size() < pair * kEngineCount) mTrackScratch.resize(pair * kEngineCount);
        float *base = mTrackScratch.data() + pair * (std::size_t)engine;
        std::fill(base, base + pair, 0.0f);
        outL = base;
        outR = base + frames;
    }

    // An engine's three zeroed SEND pairs (the pads ADD into them).
    void SendScratch(int engine, int frames, float **outL, float **outR) {
        const std::size_t pair = (std::size_t)(frames > 0 ? frames : 0) * 2u;
        const std::size_t perEngine = pair * (std::size_t)kFxCount;
        if (mSendScratch.size() < perEngine * kEngineCount) mSendScratch.resize(perEngine * kEngineCount);
        float *base = mSendScratch.data() + perEngine * (std::size_t)engine;
        std::fill(base, base + perEngine, 0.0f);
        for (int f = 0; f < kFxCount; ++f) {
            outL[f] = base + pair * (std::size_t)f;
            outR[f] = outL[f] + frames;
        }
    }

    // Does the slot feed its kit's FX (a send up, or one still ramping down)?
    bool SlotSends(int slot) const {
        for (int f = 0; f < kFxCount; ++f) {
            if (SlotSendLevel(slot, f) > 0 || mSendGain[slot][f] > 0.0f) return true;
        }
        return false;
    }

    // The slot's send f this block: the mixer's 0..100 + its SEND lane's
    // (slewed) offset.
    int SlotSendLevel(int slot, int f) const {
        const int send = mConfig.engineFx[SlotEngine(slot)].sends[SlotPad(slot)][f];
        const int mod = SmoothedControlModulation(slot, kControlTargetSendFirstCode + f);
        return mod == 0 ? send : ClampInt(send + mod, 0, 100);
    }

    // Sink for the slots whose bus the host is not pulling: rendered, then
    // dropped. Zeroed on every hand-out (once per slot) so a long session
    // cannot accumulate into infinities — the buffer is write-only, its
    // content is never read.
    void DiscardBuffers(int frames, float *&outL, float *&outR) {
        const std::size_t needed = (std::size_t)(frames > 0 ? frames : 0) * 2u;
        if (mDiscardBuffer.size() < needed) mDiscardBuffer.resize(needed);
        if (needed == 0) {
            outL = nullptr;
            outR = nullptr;
            return;
        }
        std::fill(mDiscardBuffer.begin(), mDiscardBuffer.begin() + (long)needed, 0.0f);
        outL = mDiscardBuffer.data();
        outR = mDiscardBuffer.data() + frames;
    }

private:
    void AdvanceFreeLfoPhase(int slotIndex, const VoiceLfoParams &params, int frames) {
        if (frames <= 0) return;
        const double sampleRate = params.sampleRate > 0.0 ? params.sampleRate : 44100.0;
        const double phaseIncrement = LfoRateKnobToHz(params.rate) / sampleRate;
        if (phaseIncrement <= 0.0) return;
        double next = mFreeLfoPhase[slotIndex] + phaseIncrement * (double)frames;
        if (next >= 1.0 || next <= -1.0) {
            next -= std::floor(next);
        }
        mFreeLfoPhase[slotIndex] = next;
    }

    const VoiceLfoFrame *BuildFreeLfoFrames(int slotIndex, const VoiceLfoParams &params, int frames) {
        auto &buffer = mFreeLfoFrames[slotIndex];
        if ((int)buffer.size() < frames) {
            buffer.resize((size_t)frames);
        }

        const double sampleRate = params.sampleRate > 0.0 ? params.sampleRate : 44100.0;
        const double phaseIncrement = LfoRateKnobToHz(params.rate) / sampleRate;
        const double depthUnit = (double)ClampInt(params.depth, 0, 100) / 100.0;
        const int target = ClampLfoTarget(params.target);
        double phase = mFreeLfoPhase[slotIndex];

        if (depthUnit <= 0.0) {
            for (int i = 0; i < frames; ++i) {
                buffer[(size_t)i] = VoiceLfoFrame{};
            }
            phase += phaseIncrement * (double)frames;
            if (phase >= 1.0 || phase <= -1.0) {
                phase -= std::floor(phase);
            }
            mFreeLfoPhase[slotIndex] = phase;
            return buffer.data();
        }

        for (int i = 0; i < frames; ++i) {
            VoiceLfoFrame frame;
            const double bipolar =
                std::sin(2.0 * 3.141592653589793 * phase) * depthUnit;
            if (target == kLfoTargetLpf) {
                frame.lpfBipolar = bipolar;
            } else if (target == kLfoTargetPhaseDistortion) {
                frame.phaseDistortionBipolar = bipolar;
            } else if (target == kLfoTargetPosition) {
                frame.positionBipolar = bipolar;
            } else if (target == kLfoTargetPitch) {
                const double cents = bipolar * kLfoDepthMaxCents;
                frame.pitchScale = std::exp2(cents / 1200.0);
            }
            // LOOP: frames stay neutral — RenderAdd applies the block-rate
            // loop offset itself.
            buffer[(size_t)i] = frame;

            phase += phaseIncrement;
            if (phase >= 1.0 || phase <= -1.0) {
                phase -= std::floor(phase);
            }
        }

        mFreeLfoPhase[slotIndex] = phase;
        return buffer.data();
    }

    int ModulatedSampleDelay(int slotIndex) const {
        const int delay = mConfig.slots[slotIndex].outputSampleDelay;
        const int delayMod = mControlMods[slotIndex][11];
        if (delayMod == 0) return delay;
        const double unit = (double)delayMod / 100.0;
        return ClampInt(delay + (int)std::lround(6000.0 * unit * unit * unit), -kSampleDelayMaxSamples, kSampleDelayMaxSamples);
    }

    SlotConfig ModulatedSlotConfig(int slotIndex) const {
        SlotConfig slot = mConfig.slots[slotIndex];
        // Continuous targets read the SLEWED cell (SetPadControlSmooth; equal
        // to the raw cell when SMOOTH is 0).
        auto smoothed = [&](int targetIndex) {
            if (mControlSmooth[slotIndex][targetIndex] == 0) return mControlMods[slotIndex][targetIndex];
            return (int)std::lround(mControlModsSmoothed[slotIndex][targetIndex]);
        };
        auto add1000 = [&](int &field, int targetIndex) {
            field = ClampInt(field + smoothed(targetIndex) * 10, 0, 1000);
        };
        auto add100 = [&](int &field, int targetIndex) {
            field = ClampInt(field + smoothed(targetIndex), 0, 100);
        };
        add1000(slot.sampleStartPm, 0); // START
        add1000(slot.sampleEndPm, 1);   // END
        add1000(slot.sampleLoopPm, 2);  // LOOP
        add100(slot.filterHpf, 3);      // HPF
        add1000(slot.filterLpf, 4);     // LPF (x10 field)
        add100(slot.envAttack, 5);      // ATTACK
        add100(slot.envRelease, 6);     // RELEASE
        add100(slot.outputPan, 7);      // PAN
        add100(slot.outputLevel, 8);    // LEVEL
        // LOOP MODE (index 9) is DISCRETE: OFF / FWD / ALT. The step sweeps
        // the WHOLE 3-value range at 25 per mode (+-50 = +-2), unlike the
        // continuous targets' "+-50 = +-50% of range" scaling, which would cap
        // at one mode and leave ALT unreachable from a slot set to OFF.
        const int loopModeMod = mControlMods[slotIndex][9];
        if (loopModeMod != 0) {
            const int modeOffset = (loopModeMod > 0 ? (loopModeMod + 12) : (loopModeMod - 12)) / 25;
            slot.loopMode = ClampInt(slot.loopMode + modeOffset, kLoopModeOff, kLoopModeAlternate);
        }
        // FINE (index 10) is the one BIPOLAR knob (-50..+50 cents), so the
        // step adds 1:1 in cents — add100 would clamp the field to 0..100.
        slot.fine = ClampInt(slot.fine + smoothed(10), -50, 50);
        // SAMPLE DELAY (index 11, Oxo Drums): the knob's CUBIC law on the
        // step (+-10 = 6 samples, +-50 = 750, +-100 = the 6000 max), so the
        // Haas zone gets the resolution and the extremes stay reachable.
        slot.outputSampleDelay = ModulatedSampleDelay(slotIndex);
        // POSITION (index 12) is NOT applied here: it is a slice the voice
        // captures at note-on (StartSlotVoice / regionForVoice), never a
        // per-block offset — see kControlTargetPositionCode.
        add100(slot.env2Attack, 13);    // ATTACK2 (ENV2, Oxo Drums)
        add100(slot.envDecay, 14);      // DECAY1 (Oxo Drums)
        add100(slot.env2Decay, 15);     // DECAY2 (ENV2, Oxo Drums)
        add100(slot.env2Release, 16);   // RELEASE2 (ENV2, Oxo Drums)
        // SEND A / B / C (17..19): the send path's, see SlotSendLevel.
        return slot;
    }

    // One block of SMOOTH: every cell's slewed value moves toward the raw
    // cell with a one-pole of the lane's time constant; SMOOTH 0 snaps.
    // Block-rate on purpose — the params it feeds are pushed per block.
    void AdvanceControlSmoothing(int slotIndex, int frames) {
        for (int target = 0; target < kControlTargetCount; ++target) {
            const double raw = (double)mControlMods[slotIndex][target];
            double &value = mControlModsSmoothed[slotIndex][target];
            const int smooth = mControlSmooth[slotIndex][target];
            if (smooth <= 0 || frames <= 0) { value = raw; continue; }
            const double tau = SmoothKnobToSeconds(smooth) * mHostSampleRate;
            const double k = 1.0 - std::exp(-(double)frames / tau);
            value += (raw - value) * k;
            if (std::fabs(raw - value) < 0.5) value = raw; // the params read it rounded
        }
    }

    void StartSlotVoice(int slotIndex, int note, int velocity, int channel) {
        // ROUND-ROBIN: this trigger's layer, then advance the pointer.
        const int layer = PlayableLayer(slotIndex, mNextLayer[slotIndex]);
        const SampleData &sample = mSamples[slotIndex][layer];
        if (sample.samples == nullptr || sample.length <= 0 || sample.sampleRate <= 0.0) return;
        mNextLayer[slotIndex] = NextLayerAfter(slotIndex, layer);
        SlotConfig slot = LayerClampedConfig(ModulatedSlotConfig(slotIndex), sample.length);
        // SLICE (the POSITION lane): move the trim onto the addressed wave
        // of the single-cycle grid for this note; no grid = the lane is
        // inert and the voice captures no slice.
        int slice = mControlMods[slotIndex][kControlTargetPositionIndex];
        if (slice > 0 && WaveCountForSlot(slot.sampleLengthSmpl, slot.sampleSingleCycleSmpl) > 0) {
            SetSlotTrimToWave(slot, slice - 1);
        } else {
            slice = 0;
        }

        // MONO: the slot plays on kMonoVoiceIndex and nowhere else. Voices
        // above it are either retrigger TAILS (fading, see below — left
        // alone) or leftovers from a POLY->MONO switch under held keys, killed
        // to keep the "one voice" invariant true. Nothing else changes — with
        // a single voice, SPREAD simply acts as a PAN.
        const bool mono = ClampSynthVoiceMode(slot.synthVoiceMode) == kSynthVoiceModeMono;
        if (mono) {
            for (int v = kMonoVoiceIndex + 1; v < kVoicesPerSlot; ++v) {
                Voice &voice = mVoices[slotIndex][v];
                if (!voice.Active() || voice.Fading()) continue;
                voice.Kill();
                mPools[slotIndex].Finish(v);
            }
        }

        const PlayRegion region = ResolvePlayRegion(slot);
        const double startPos = RandomizedStart(region, slot.randomStartPerc, NextRand01());
        const double increment = PitchRatioForNote(slot, note, mConfig.voiceMode) * (sample.sampleRate / mHostSampleRate);

        // PORTAMENTO: an overlapping note on a mono slot GLIDES instead of
        // retriggering — the sample keeps playing from where it is, the
        // envelope is not re-attacked (so no level bump mid-phrase) and the
        // first note's velocity owns the whole legato phrase. Only the pool
        // entry moves to the new note, so its note-off is the one that
        // releases. Detached notes fall through to a normal trigger below.
        // SINGLE mode (Oxo Drums) glides too: the PITCH lane gives the pad
        // intervals and the sequencer's LEGATO overlaps the steps (303 slide).
        if (mono && ClampInt(slot.portamentoTime, 0, 100) > 0 &&
            mPools[slotIndex].State(kMonoVoiceIndex) == SlotVoicePool::kVoiceHeld &&
            mVoices[slotIndex][kMonoVoiceIndex].Active()) {
            mVoices[slotIndex][kMonoVoiceIndex].GlideToIncrement(
                increment * mVoiceTune[slotIndex][kMonoVoiceIndex].detuneRatio,
                PortamentoDecayPerUpdate(slot.portamentoTime, mHostSampleRate));
            // KEY > LPF retargets with the pitch; the voice adds its glide
            // offset so the cutoff slews along instead of stepping (or,
            // before, staying at the first note's key).
            mVoiceKeyOctaves[slotIndex][kMonoVoiceIndex] =
                (float)(PlayedNoteForVoice(slot, note, mConfig.voiceMode) - kLpfKeyTrackPivotNote) / 12.0f;
            mPools[slotIndex].TriggerVoice(kMonoVoiceIndex, note, ++mSerial, channel);
            return;
        }

        // MONO retrigger (held or releasing note): the sounding voice is not
        // restarted in place — it is handed to a spare voice as a short fade
        // tail and the new note starts clean (see kMonoRetriggerFadeSeconds).
        if (mono && mVoices[slotIndex][kMonoVoiceIndex].Active()) {
            HandOverMonoTail(slotIndex);
        }

        // CHOKE GROUP: this pad starting cuts the other sounding pads of its
        // engine that share the group (closed hat chokes the open one). A
        // muted pad plays silently and chokes nothing.
        if (slot.chokeGroup > 0 && SlotAudible(mConfig, slotIndex)) ChokeGroupCut(slotIndex, slot.chokeGroup);

        // Stereo placement: SPREAD (bipolar -50..50) alternates note-ons
        // around center by note-on ORDER (not voice index): odd note-ons move
        // toward L, even toward R; negative values mirror the sides. +-50 =
        // hard-panned, progressive in between, clamped to the knob range.
        int panOffset = 0;
        if (slot.outputSpread != 0) {
            panOffset = mSpreadEven[slotIndex] ? slot.outputSpread : -slot.outputSpread;
        }
        mSpreadEven[slotIndex] = !mSpreadEven[slotIndex];
        const int pan = ClampInt(50 + panOffset, 0, 100);
        float gainL = 1.0f;
        float gainR = 1.0f;
        PanGains(pan, gainL, gainR);
        const float sampleGain = (float)std::pow(10.0, (double)slot.sampleGainDb / 20.0);
        const float level = PadLevelGain(slot, slotIndex);
        float postPanL = 1.0f;
        float postPanR = 1.0f;
        PostPanBalanceGains(slot.outputPan, postPanL, postPanR);
        const float rawVelocityGain = VelocityGainFromMidiValue(velocity);
        const float velocityGain = VelocityLevelGain(rawVelocityGain, slot.velToLevel);
        const float velocityUnit = VelocityUnitFromMidiValue(velocity);

        int voiceIndex = kMonoVoiceIndex;
        if (mono) {
            mPools[slotIndex].TriggerVoice(kMonoVoiceIndex, note, ++mSerial, channel);
        } else {
            voiceIndex = mPools[slotIndex].Trigger(note, ++mSerial, channel,
                                                   ClampPolyVoiceCount(slot.polyVoiceCount),
                                                   slot.analog > 0 && mVoiceTuning.Active());
            // Stolen (still sounding): fade it out on a tail instead of
            // restarting in place (see kStealTailVoicesPerSlot).
            if (mVoices[slotIndex][voiceIndex].Active()) HandOverStealTail(slotIndex, voiceIndex);
        }
        // VOICE TUNING: this voice's trims scaled by the preset's ANALOG
        // knob, frozen for the note's life.
        VoiceTune &tune = mVoiceTune[slotIndex][voiceIndex];
        tune.lpfOffsetKnob = mVoiceTuning.LpfOffsetKnob(voiceIndex, slot.analog);
        tune.detuneRatio = mVoiceTuning.DetuneRatio(voiceIndex, slot.analog);
        tune.env1Scale = mVoiceTuning.Env1TimeScale(voiceIndex, slot.analog);
        tune.env2Scale = mVoiceTuning.Env2TimeScale(voiceIndex, slot.analog);
        mVoicePanOffset[slotIndex][voiceIndex] = panOffset;
        // Raw gain is stored; RenderAdd re-applies VEL > LEVEL every block so
        // knob changes act on ringing voices like the other slot params.
        mVoiceVelocityGain[slotIndex][voiceIndex] = rawVelocityGain;
        mVoiceVelGainKnob[slotIndex][voiceIndex] = slot.velToLevel;
        mVoiceVelGainCached[slotIndex][voiceIndex] = velocityGain;
        mVoiceVelocityUnit[slotIndex][voiceIndex] = velocityUnit;
        // KEY > LPF tracks the played key against the fixed pivot (SINGLE
        // mode: 60 + the PITCH lane, see PlayedNoteForVoice).
        mVoiceKeyOctaves[slotIndex][voiceIndex] =
            (float)(PlayedNoteForVoice(slot, note, mConfig.voiceMode) - kLpfKeyTrackPivotNote) / 12.0f;
        const double env1Samples = mHostSampleRate * tune.env1Scale;
        const double env2Samples = mHostSampleRate * tune.env2Scale;
        mVoices[slotIndex][voiceIndex].SetOneShot(slot.oneShot, kOneShotLoopReleaseSeconds * mHostSampleRate);
        mVoices[slotIndex][voiceIndex].SetLayer(layer);
        mVoices[slotIndex][voiceIndex].SetSlice(slice);
        mVoices[slotIndex][voiceIndex].Start(
            sample, region, slot.loopMode, increment * tune.detuneRatio, startPos,
            AttackKnobToSeconds(slot.envAttack) * env1Samples,
            EnvKnobToSeconds(slot.envDecay, kEnvDecayMinSeconds, kEnvDecayMaxSeconds) * env1Samples,
            (double)ClampInt(slot.envSustain, 0, 100) / 100.0,
            EnvKnobToSeconds(slot.envRelease, kEnvReleaseMinSeconds, kEnvReleaseMaxSeconds) * env1Samples,
            sampleGain,
            gainL * velocityGain * postPanL * level,
            gainR * velocityGain * postPanR * level);
        // ENV2 (filter ADSR): same laws as the amp's, same note-on.
        mVoices[slotIndex][voiceIndex].StartFilterEnv(
            AttackKnobToSeconds(slot.env2Attack) * env2Samples,
            EnvKnobToSeconds(slot.env2Decay, kEnvDecayMinSeconds, kEnvDecayMaxSeconds) * env2Samples,
            (double)ClampInt(slot.env2Sustain, 0, 100) / 100.0,
            EnvKnobToSeconds(slot.env2Release, kEnvReleaseMinSeconds, kEnvReleaseMaxSeconds) * env2Samples);
    }

    // Copies the mono voice (a plain value: playhead, envelope level, filter
    // state, glide) plus its per-voice engine state onto a spare index and
    // starts the fade there. Spare = a free voice, else the oldest tail
    // (killed: the only remaining hard cut, and it takes retriggers faster
    // than the fade itself to reach it).
    void HandOverMonoTail(int slotIndex) {
        int spare = -1;
        for (int v = kMonoVoiceIndex + 1; v < kVoicesPerSlot; ++v) {
            if (!mVoices[slotIndex][v].Active()) {
                spare = v;
                break;
            }
        }
        if (spare < 0) {
            spare = mPools[slotIndex].OldestVoice(SlotVoicePool::kVoiceReleased);
            if (spare == kMonoVoiceIndex) spare = -1;
        }
        if (spare < 0) return; // nowhere to go: restart in place (old behaviour)
        mVoices[slotIndex][spare] = mVoices[slotIndex][kMonoVoiceIndex];
        mVoicePanOffset[slotIndex][spare] = mVoicePanOffset[slotIndex][kMonoVoiceIndex];
        mVoiceVelocityGain[slotIndex][spare] = mVoiceVelocityGain[slotIndex][kMonoVoiceIndex];
        mVoiceVelGainKnob[slotIndex][spare] = mVoiceVelGainKnob[slotIndex][kMonoVoiceIndex];
        mVoiceVelGainCached[slotIndex][spare] = mVoiceVelGainCached[slotIndex][kMonoVoiceIndex];
        mVoiceVelocityUnit[slotIndex][spare] = mVoiceVelocityUnit[slotIndex][kMonoVoiceIndex];
        mVoiceKeyOctaves[slotIndex][spare] = mVoiceKeyOctaves[slotIndex][kMonoVoiceIndex];
        mVoiceTune[slotIndex][spare] = mVoiceTune[slotIndex][kMonoVoiceIndex];
        mVoices[slotIndex][spare].BeginFade(kMonoRetriggerFadeSeconds * mHostSampleRate);
        mPools[slotIndex].HandOver(kMonoVoiceIndex, spare);
    }

    // POLY steal: copies the stolen voice onto a free tail and fades it
    // there. The pool entry is not touched — the tail is outside MIDI's
    // reach (its note-off already happened or will find nothing, which is
    // right: the note IS gone). No free tail = restart in place.
    void HandOverStealTail(int slotIndex, int voiceIndex) {
        for (int t = 0; t < kStealTailVoicesPerSlot; ++t) {
            StealTail &tail = mStealTails[slotIndex][t];
            if (tail.voice.Active()) continue;
            tail.voice = mVoices[slotIndex][voiceIndex];
            tail.panOffset = mVoicePanOffset[slotIndex][voiceIndex];
            tail.velocityGain = mVoiceVelocityGain[slotIndex][voiceIndex];
            tail.velGainKnob = mVoiceVelGainKnob[slotIndex][voiceIndex];
            tail.velGainCached = mVoiceVelGainCached[slotIndex][voiceIndex];
            tail.velocityUnit = mVoiceVelocityUnit[slotIndex][voiceIndex];
            tail.keyOctaves = mVoiceKeyOctaves[slotIndex][voiceIndex];
            tail.tune = mVoiceTune[slotIndex][voiceIndex];
            tail.voice.BeginFade(kMonoRetriggerFadeSeconds * mHostSampleRate);
            return;
        }
    }

    void KillStealTails(int slotIndex) {
        for (int t = 0; t < kStealTailVoicesPerSlot; ++t) mStealTails[slotIndex][t].voice.Kill();
    }

    // Choke = the steal fade applied to a whole pad: every sounding voice of
    // every OTHER pad in (engine, group) is handed to a tail
    // (kMonoRetriggerFadeSeconds, no click) and its pool entry finished, so
    // a later note-off finds nothing to release. The starting pad itself is
    // never choked (a pad retriggering itself is the POLY/MONO rule's job).
    void ChokeGroupCut(int startingSlot, int group) {
        const int engine = SlotEngine(startingSlot);
        for (int pad = 0; pad < kPadsPerEngine; ++pad) {
            const int slot = SlotIndexFor(engine, pad);
            if (slot == startingSlot || mConfig.slots[slot].chokeGroup != group) continue;
            ChokeSlot(slot);
        }
    }

    void ChokeSlot(int slotIndex) {
        for (int v = 0; v < kVoicesPerSlot; ++v) {
            Voice &voice = mVoices[slotIndex][v];
            if (voice.Active() && !voice.Fading()) {
                HandOverStealTail(slotIndex, v);
                voice.Kill();
            }
            if (mPools[slotIndex].State(v) != SlotVoicePool::kVoiceFree) mPools[slotIndex].Finish(v);
        }
    }

    void RenderAuditionAdd(float *outL, float *outR, int frames) {
        if (!mAuditionActive) return;
        const SampleData *source = AuditionSource(mAuditionSlot);
        if (source == nullptr || source->samples == nullptr || source->length <= 0 || source->sampleRate <= 0.0) {
            mAuditionActive = false;
            return;
        }
        const SampleData &sample = *source;
        const double step = sample.sampleRate / mHostSampleRate * mAuditionRate;
        // `length` / positions are FRAMES; the buffer is interleaved when
        // stereo, so the read index is frame * channels.
        const bool stereo = sample.channels == 2;
        const bool interpolated = step != 1.0;
        const float gain = mAuditionGain * mAuditionMonitorGain;
        const float fadeStep = (float)(1.0 / (kAuditionReleaseSeconds * mHostSampleRate));
        const double span = (double)(mAuditionEnd - mAuditionStart);
        for (int frame = 0; frame < frames; ++frame) {
            if (mAuditionLoop) {
                while (mAuditionPos >= (double)mAuditionEnd) mAuditionPos -= span;
            }
            const int index = (int)mAuditionPos; // floor: same lofi read as Voice
            if (index >= mAuditionEnd || index >= sample.length || (mAuditionReleasing && mAuditionFadeGain <= 0.0f)) {
                mAuditionActive = false;
                return;
            }
            const float g = gain * mAuditionFadeGain;
            float left, right;
            if (interpolated) {
                left = AuditionHermite(sample, mAuditionPos, 0);
                right = stereo ? AuditionHermite(sample, mAuditionPos, 1) : left;
            } else if (stereo) {
                left = sample.samples[index * 2];
                right = sample.samples[index * 2 + 1];
            } else {
                left = right = sample.samples[index];
            }
            outL[frame] += left * g;
            outR[frame] += right * g;
            mAuditionPos += step;
            if (mAuditionReleasing) mAuditionFadeGain -= fadeStep;
        }
    }

    // 4-point Hermite read of the audition range, clamped to [start, end).
    float AuditionHermite(const SampleData &sample, double position, int channel) const {
        const int stride = sample.channels == 2 ? 2 : 1;
        const int ch = sample.channels == 2 ? channel : 0;
        auto at = [&](int frame) {
            frame = ClampInt(frame, mAuditionStart, mAuditionEnd - 1);
            return sample.samples[frame * stride + ch];
        };
        const int i1 = (int)position;
        const float t = (float)(position - (double)i1);
        const float x0 = at(i1 - 1), x1 = at(i1), x2 = at(i1 + 1), x3 = at(i1 + 2);
        const float c1 = 0.5f * (x2 - x0);
        const float c2 = x0 - 2.5f * x1 + 2.0f * x2 - 0.5f * x3;
        const float c3 = 1.5f * (x1 - x2) + 0.5f * (x3 - x0);
        return ((c3 * t + c2) * t + c1) * t + x1;
    }

    // Raw MIDI note gates, tracked independently of the voices: which slot a
    // gate lights up is decided when the mask is read (MidiActivityMask), so
    // nothing here can go stale when routing knobs move. Bit per wire channel
    // per note + a per-channel held count so MULTI ("any note on my channel")
    // is an O(1) lookup.
    void NoteGateOn(int channel, int note) {
        if (channel < 0 || channel > 15 || note < 0 || note > 127) return;
        const std::uint16_t bit = (std::uint16_t)(1u << channel);
        if (mHeldNoteChannels[note] & bit) return; // same note twice: idempotent
        mHeldNoteChannels[note] |= bit;
        ++mHeldNotesPerChannel[channel];
    }

    void NoteGateOff(int channel, int note) {
        if (channel < 0 || channel > 15 || note < 0 || note > 127) return;
        const std::uint16_t bit = (std::uint16_t)(1u << channel);
        if (!(mHeldNoteChannels[note] & bit)) return;
        mHeldNoteChannels[note] = (std::uint16_t)(mHeldNoteChannels[note] & ~bit);
        if (mHeldNotesPerChannel[channel] > 0) --mHeldNotesPerChannel[channel];
    }

    void ClearNoteGates() {
        for (int note = 0; note < 128; ++note) mHeldNoteChannels[note] = 0;
        for (int channel = 0; channel < 16; ++channel) mHeldNotesPerChannel[channel] = 0;
    }

    void ClearSustainedNotes() {
        for (int note = 0; note < 128; ++note) mSustainedNoteChannels[note] = 0;
    }

    // The pre-sustain NoteOff body: release the voices this (channel, note)
    // started, through the pools (see the routing comment on NoteOff).
    int ReleaseVoicesForNote(int channel, int note, int *outSlots = nullptr) {
        int voices[kVoicesPerSlot];
        int slotCount = 0;
        for (int slot = 0; slot < kSlotCount; ++slot) {
            const int released = mPools[slot].ReleaseNoteFromChannel(note, channel, voices);
            if (released <= 0) continue;
            for (int v = 0; v < released; ++v) {
                mVoices[slot][voices[v]].Release();
            }
            if (outSlots) outSlots[slotCount] = slot;
            ++slotCount;
        }
        return slotCount;
    }

    void ClearHeldAndSustainedForChannel(int channel) {
        const std::uint16_t bit = (std::uint16_t)(1u << channel);
        for (int note = 0; note < 128; ++note) {
            mHeldNoteChannels[note] = (std::uint16_t)(mHeldNoteChannels[note] & ~bit);
            mSustainedNoteChannels[note] = (std::uint16_t)(mSustainedNoteChannels[note] & ~bit);
        }
        mHeldNotesPerChannel[channel] = 0;
    }

    int KillVoicesForChannel(int channel, int *outSlots = nullptr) {
        int slotCount = 0;
        for (int slot = 0; slot < kSlotCount; ++slot) {
            bool touched = false;
            for (int v = 0; v < kVoicesPerSlot; ++v) {
                const int voiceChannel = mPools[slot].Channel(v);
                // A UI preview is not on a wire channel, so a channel-scoped
                // kill (CC 120) leaves it alone; the finger holding it still
                // owns it and will send its own release.
                if (voiceChannel != SlotVoicePool::kAnyChannel && voiceChannel != channel) continue;
                if (!mVoices[slot][v].Active() && mPools[slot].State(v) == SlotVoicePool::kVoiceFree) continue;
                mVoices[slot][v].Kill();
                mPools[slot].Finish(v);
                mVoicePanOffset[slot][v] = 0;
                mVoiceVelocityGain[slot][v] = 1.0f;
                mVoiceVelGainKnob[slot][v] = -1;
                mVoiceVelGainCached[slot][v] = 1.0f;
                mVoiceVelocityUnit[slot][v] = 1.0f;
                mVoiceKeyOctaves[slot][v] = 0.0f;
                touched = true;
            }
            if (touched) KillStealTails(slot);
            if (touched && outSlots) outSlots[slotCount++] = slot;
            else if (touched) ++slotCount;
        }
        return slotCount;
    }

    void ClearPreviewNotes(int slotIndex) {
        mPreviewNotes[slotIndex][0] = mPreviewNotes[slotIndex][1] = 0;
    }

    bool SlotHasPreviewNote(int slotIndex) const {
        return (mPreviewNotes[slotIndex][0] | mPreviewNotes[slotIndex][1]) != 0;
    }

    // A pad-path note (sequencer step / pad grid) still held on the slot:
    // lights the pad like a held host note.
    bool SlotHasHeldPadVoice(int slotIndex) const {
        for (int v = 0; v < kVoicesPerSlot; ++v) {
            if (mPools[slotIndex].State(v) == SlotVoicePool::kVoiceHeld &&
                mPools[slotIndex].Channel(v) == SlotVoicePool::kPadChannel) return true;
        }
        return false;
    }

    double NextRand01() {
        // xorshift32
        std::uint32_t x = mRngState;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        mRngState = x;
        return (double)x / 4294967296.0;
    }

    // ---- ROUND-ROBIN layers (see kMaxSampleLayers) ----

    // A layer's own SlotConfig: the shared TRIM clamped to its length. The
    // stored fields are never rewritten — a shorter layer just plays less.
    static SlotConfig LayerClampedConfig(SlotConfig slot, int layerLength) {
        if (layerLength <= 0 || layerLength == slot.sampleLengthSmpl) return slot;
        slot.sampleLengthSmpl = layerLength;
        slot.sampleEndSmpl = std::min(slot.sampleEndSmpl, layerLength);
        slot.sampleStartSmpl = std::min(slot.sampleStartSmpl, std::max(slot.sampleEndSmpl - 1, 0));
        if (slot.sampleSingleCycleSmpl > layerLength) slot.sampleSingleCycleSmpl = 0;
        return slot;
    }

    void RecountLayers(int slotIndex) {
        int count = 0;
        while (count < kMaxSampleLayers && mSamples[slotIndex][count].samples != nullptr
               && mSamples[slotIndex][count].length > 0) {
            ++count;
        }
        mLayerCount[slotIndex] = count;
    }

    // `wanted` if it is a loaded layer, else layer 0.
    int PlayableLayer(int slotIndex, int wanted) const {
        return wanted > 0 && wanted < mLayerCount[slotIndex] ? wanted : 0;
    }

    // The SELECTOR: round-robin (the only mode so far; a random / velocity
    // selector would branch here).
    int NextLayerAfter(int slotIndex, int played) const {
        const int count = mLayerCount[slotIndex];
        return count > 1 ? (played + 1) % count : 0;
    }

    EngineConfig mConfig;
    SampleData mSamples[kSlotCount][kMaxSampleLayers];
    int mLayerCount[kSlotCount] = {};
    int mNextLayer[kSlotCount] = {};
    SampleData mPreviewSample; // the browser's load-free preview, see SetPreviewSample
    SlotVoicePool mPools[kSlotCount];
    bool mSpreadEven[kSlotCount] = {};
    int mVoicePanOffset[kSlotCount][kVoicesPerSlot] = {};
    float mVoiceVelocityGain[kSlotCount][kVoicesPerSlot] = {};
    int mVoiceVelGainKnob[kSlotCount][kVoicesPerSlot] = {};
    float mVoiceVelGainCached[kSlotCount][kVoicesPerSlot] = {};
    float mVoiceVelocityUnit[kSlotCount][kVoicesPerSlot] = {};
    float mVoiceKeyOctaves[kSlotCount][kVoicesPerSlot] = {}; // (note - root) / 12
    // VOICE TUNING trims as captured at the voice's note-on (VoiceTuning.hpp).
    struct VoiceTune {
        double lpfOffsetKnob = 0.0;
        double detuneRatio = 1.0;
        double env1Scale = 1.0;
        double env2Scale = 1.0;
    };
    VoiceTune mVoiceTune[kSlotCount][kVoicesPerSlot];
    VoiceTuningConfig mVoiceTuning;
    Voice mVoices[kSlotCount][kVoicesPerSlot];
    struct StealTail {
        Voice voice;
        int panOffset = 0;
        float velocityGain = 1.0f;
        int velGainKnob = -1;
        float velGainCached = 1.0f;
        float velocityUnit = 1.0f;
        float keyOctaves = 0.0f;
        VoiceTune tune;
    };
    StealTail mStealTails[kSlotCount][kStealTailVoicesPerSlot];
    double mPitchBend[16] = {};   // per wire channel, -1..+1 (MULTI)
    double mPitchBendOmni = 0.0;  // last wheel value from any channel (SINGLE)
    int mControlMods[kSlotCount][kControlTargetCount] = {};
    double mControlModsSmoothed[kSlotCount][kControlTargetCount] = {}; // AdvanceControlSmoothing
    std::uint8_t mControlSmooth[kSlotCount][kControlTargetCount] = {}; // SMOOTH knob per cell, 0 = off
    std::uint16_t mHeldNoteChannels[128] = {};
    SlotMask mPadTriggerMask;                     // pad-path triggers since TakePadTriggerMask
    int mHeldNotesPerChannel[16] = {};
    bool mSustainDown[16] = {};                    // CC 64 pedal, per wire channel
    std::uint16_t mSustainedNoteChannels[128] = {}; // channel bits per sustained note
    std::uint64_t mPreviewNotes[kSlotCount][2] = {}; // held UI preview notes, bit per note
    double mFreeLfoPhase[kSlotCount] = {};
    std::vector<VoiceLfoFrame> mFreeLfoFrames[kSlotCount];
    std::vector<float> mDiscardBuffer; // unpulled-bus sink, see DiscardBuffers
    StereoEq mEq[kSlotCount];
    static std::array<float, kEngineCount> UnityEngineGains() {
        std::array<float, kEngineCount> gains{};
        gains.fill(1.0f);
        return gains;
    }
    std::array<float, kEngineCount> mEngineLevelGain = UnityEngineGains(); // 10^(engineLevelDb / 20), set in SetConfig
    // OXO DRUMS mixer: a TRACK-routed pad (output 0) takes its engine's
    // level and leaves on the engine's output; a pad on OUT n has neither.
    float PadLevelGain(const SlotConfig &slot, int slotIndex) const {
        const float trackGain = slot.output == kOutputMaster ? mEngineLevelGain[SlotEngine(slotIndex)] : 1.0f;
        return (float)slot.outputLevel / 100.0f * trackGain;
    }
    int PadOutputBus(const SlotConfig &slot, int slotIndex) const {
        const int output = ClampInt(slot.output, kOutputMaster, kIndividualOutputCount);
        return output == kOutputMaster ? mConfig.engineOutput[SlotEngine(slotIndex)] : output;
    }
    AnalyzerTap mAnalyzerTap;
    int mAnalyzerSlot = 0;
    int mAnalyzerTrack = -1; // an engine's TRACK EQ bus / kit's DELAY EQ takes the tap (SetAnalyzerTrack)
    StereoEq mTrackEq[kEngineCount];
    std::vector<float> mTrackScratch; // kEngineCount stereo pairs, see TrackScratch
    JunoChorus mChorus[kSlotCount];
    SampleDelay mSampleDelay[kSlotCount];
    bool mEffectsAsleep[kSlotCount] = {};
    // MUTE / SOLO fade per slot: 0 = audible, 1 = silent (gain 1 - fade;
    // see kMuteFadeSeconds).
    float mMuteFade[kSlotCount] = {};
    int mEffectsQuietFrames[kSlotCount] = {};
    std::vector<float> mEffectsScratch;
    // SEND EFFECTS: one bank per kit, the pads' gains as last rendered, the
    // send pairs (kEngineCount x kFxCount, see SendScratch).
    KitFx mKitFx[kEngineCount];
    float mSendGain[kSlotCount][kFxCount] = {};
    std::vector<float> mSendScratch;
    double mTempo = 120.0;
    double mHostSampleRate = 44100.0;
    float mGainSmoothK = GainSmoothingCoeff(44100.0);
    std::uint64_t mSerial = 0;
    std::uint32_t mRngState = 1;
    int mAuditionSlot = 0;
    int mAuditionStart = 0;
    int mAuditionEnd = 0;
    float mAuditionGain = kAuditionGain;
    float mAuditionMonitorGain = 1.0f;
    double mAuditionRate = 1.0;
    double mAuditionPos = 0.0;
    float mAuditionFadeGain = 1.0f;
    bool mAuditionLoop = false;
    bool mAuditionReleasing = false;
    bool mAuditionActive = false;
};

} // namespace sampler
} // namespace oxo
