#pragma once

// MIDI note routing + per-slot voice allocation. Pure bookkeeping: voices
// here are lifecycle states, the audible voice objects live in the DSP layer
// and mirror these indices.
//
// Lifecycle: Free -> Held (Trigger) -> Released (ReleaseNote, amp release
// runs) -> Free (Finish, called by the adapter when the voice fell silent).
// Stealing order when no voice is Free: oldest Released, else oldest Held.

#include <cstdint>

#include "SamplerTypes.hpp"

namespace oxo {
namespace sampler {

class SlotVoicePool {
public:
    enum VoiceState : int {
        kVoiceFree = 0,
        kVoiceHeld = 1,
        kVoiceReleased = 2,
    };

    /// Voice not tied to a wire channel: omni trigger (SINGLE mode). Any
    /// channel's note-off releases it.
    static constexpr int kAnyChannel = -1;

    /// UI preview voice (holding the SAMPLE title). Deliberately NOT
    /// kAnyChannel: it is owned by a finger, not by the MIDI stream, and it
    /// must outlive note-offs it never asked for. The preview pitch is a
    /// fixed C3 and the sequencer's own default pitch is also C3, so with
    /// kAnyChannel ANY track playing an unmodified step released the preview
    /// — on every slot, since note-offs scan all pools. Released only through
    /// ReleaseSlot (finger up) or an outright voice kill.
    static constexpr int kPreviewChannel = -2;

    /// Voice started by the PAD path (internal sequencer / pad grid,
    /// SamplerEngine::PadNoteOn). Same reasoning as the preview: it belongs
    /// to a pad, not to the MIDI stream, and only PadNoteOff (or a kill)
    /// ends it.
    static constexpr int kPadChannel = -3;

    // Returns the voice index to (re)start. serial must be monotonically
    // increasing across the whole engine (steal decisions are age-based).
    // channel is the wire channel that triggered the voice: note-offs match
    // against it instead of re-reading the config, which may have been edited
    // while the note was held.
    // voiceLimit: only voices [0 .. voiceLimit) are eligible (the POLY voice
    // count); voices above it that are still ringing simply finish on their
    // own and are never re-triggered.
    // roundRobin: the free-voice search starts AFTER the last triggered index
    // (cyclic) instead of at 0, so successive notes walk through the voices
    // like an analog poly's allocator. Lowest-free otherwise: a staccato line
    // then always lands on voice 0, which VOICE TUNING would make inaudible.
    int Trigger(int note, std::uint64_t serial, int channel = kAnyChannel,
                int voiceLimit = kVoicesPerSlot, bool roundRobin = false) {
        if (voiceLimit < 1 || voiceLimit > kVoicesPerSlot) voiceLimit = kVoicesPerSlot;
        int voice = FindFree(voiceLimit, roundRobin ? mNextVoice % voiceLimit : 0);
        if (voice < 0) voice = FindOldest(kVoiceReleased, voiceLimit);
        if (voice < 0) voice = FindOldest(kVoiceHeld, voiceLimit);
        mStates[voice] = kVoiceHeld;
        mNotes[voice] = note;
        mChannels[voice] = channel;
        mSerials[voice] = serial;
        mNextVoice = (voice + 1) % voiceLimit;
        return voice;
    }

    // Marks all Held voices playing `note` as Released. Returns how many
    // voices changed state. outVoices (size kVoicesPerSlot) receives their
    // indices when non-null.
    int ReleaseNote(int note, int *outVoices = nullptr) {
        int count = 0;
        for (int i = 0; i < kVoicesPerSlot; ++i) {
            if (mStates[i] == kVoiceHeld && mNotes[i] == note) {
                mStates[i] = kVoiceReleased;
                if (outVoices) outVoices[count] = i;
                ++count;
            }
        }
        return count;
    }

    // Same, restricted to voices triggered from `channel`. Voices triggered
    // omni (kAnyChannel) answer every channel, and kAnyChannel here releases
    // regardless of what triggered the voice.
    int ReleaseNoteFromChannel(int note, int channel, int *outVoices = nullptr) {
        int count = 0;
        for (int i = 0; i < kVoicesPerSlot; ++i) {
            if (mStates[i] != kVoiceHeld || mNotes[i] != note) continue;
            if (channel != kAnyChannel && mChannels[i] != kAnyChannel && mChannels[i] != channel) {
                continue;
            }
            mStates[i] = kVoiceReleased;
            if (outVoices) outVoices[count] = i;
            ++count;
        }
        return count;
    }

    // MONO slot: the slot always plays on one fixed voice, so the caller
    // dictates the index instead of letting the steal logic pick. Overwrites
    // whatever that voice was doing (that IS the mono cut).
    void TriggerVoice(int voice, int note, std::uint64_t serial, int channel = kAnyChannel) {
        if (voice < 0 || voice >= kVoicesPerSlot) return;
        mStates[voice] = kVoiceHeld;
        mNotes[voice] = note;
        mChannels[voice] = channel;
        mSerials[voice] = serial;
    }

    // MONO retrigger: the note `from` was playing moves to `to` as a
    // Released voice (its own note-off can no longer find it, the fade
    // finishes it), keeping its serial so it is the oldest tail. `from` is
    // left untouched for the TriggerVoice that follows.
    void HandOver(int from, int to) {
        if (from < 0 || from >= kVoicesPerSlot || to < 0 || to >= kVoicesPerSlot) return;
        mStates[to] = kVoiceReleased;
        mNotes[to] = mNotes[from];
        mChannels[to] = mChannels[from];
        mSerials[to] = mSerials[from];
    }

    // Oldest voice in `state`, -1 if none (public for the MONO tail pick).
    int OldestVoice(int state) const { return FindOldest(state); }

    // The adapter reports that a voice finished its release / one-shot.
    void Finish(int voice) {
        if (voice < 0 || voice >= kVoicesPerSlot) return;
        mStates[voice] = kVoiceFree;
        mNotes[voice] = -1;
        mChannels[voice] = kAnyChannel;
    }

    void Reset() {
        for (int i = 0; i < kVoicesPerSlot; ++i) {
            mStates[i] = kVoiceFree;
            mNotes[i] = -1;
            mChannels[i] = kAnyChannel;
            mSerials[i] = 0;
        }
    }

    int State(int voice) const { return mStates[voice]; }
    int Note(int voice) const { return mNotes[voice]; }
    int Channel(int voice) const { return mChannels[voice]; }

private:
    int FindFree(int limit = kVoicesPerSlot, int from = 0) const {
        for (int n = 0; n < limit; ++n) {
            const int i = (from + n) % limit;
            if (mStates[i] == kVoiceFree) return i;
        }
        return -1;
    }

    int FindOldest(int state, int limit = kVoicesPerSlot) const {
        int oldest = -1;
        std::uint64_t oldestSerial = 0;
        for (int i = 0; i < limit; ++i) {
            if (mStates[i] != state) continue;
            if (oldest < 0 || mSerials[i] < oldestSerial) {
                oldest = i;
                oldestSerial = mSerials[i];
            }
        }
        return oldest;
    }

    int mStates[kVoicesPerSlot] = {};
    int mNotes[kVoicesPerSlot] = {-1, -1, -1, -1};
    int mChannels[kVoicesPerSlot] = {-1, -1, -1, -1};
    std::uint64_t mSerials[kVoicesPerSlot] = {};
    static_assert(kVoicesPerSlot == 4, "update the mNotes / mChannels initializers");
    int mNextVoice = 0; // round-robin cursor (see Trigger)
};

// Which slots does a note-on trigger? channel is the MIDI wire channel
// (0..15); SlotConfig.channel is stored 1..16.
//   MULTI  : chromatic OMNI — any note on any channel plays the slot
//            (inherited from Oxo Simple; channel is ignored).
//   SINGLE : drum-pad — the slot triggers on its key, on its ENGINE's
//            channel (EngineConfig.engineChannel, omni = any).
// Slots without usable audio are skipped; muted ones still play (mute /
// solo gate the audio in the render, not the notes). Returns the number of slot indices written to outSlots (size
// kSlotCount).
inline int RouteNoteOn(const EngineConfig &config, int channel, int note,
                       int outSlots[kSlotCount]) {
    int count = 0;
    for (int i = 0; i < kSlotCount; ++i) {
        const SlotConfig &slot = config.slots[i];
        if (config.voiceMode == kVoiceModeSingle) {
            if (slot.key != note) continue;
            if (!EngineListensOnChannel(config.engineChannel[SlotEngine(i)], channel)) continue;
        }
        if (!SlotHasUsableAudio(slot)) continue;
        outSlots[count++] = i;
    }
    return count;
}

// There is deliberately no RouteNoteOff: a note-off must reach the voices the
// note-on started, and the config it was routed with may since have changed
// (channel/key knob, mode switch, mute). Releasing goes through the pools,
// which remember the note and channel each voice was triggered with.

} // namespace sampler
} // namespace oxo
