#pragma once

// NoteReconciler: the ONLY stateful part of the engine core. Consumes the
// intents produced by TrackGenerator (in ascending beat order per track) and
// emits concrete note-on/off/CC events with guaranteed on/off pairing.
// Ported from the legacy per-track active-note group handling in
// OxoStepsAudioUnit.mm (EmitAppPlayStep note paths, EmitTrackActiveNotesOff,
// EmitPendingTrackLegatoNotesOffNow, FlushTrackScopedNotes...).
//
// Event order inside OutEvents is the emission order; the adapter must keep
// that order for events sharing a sample time (offs precede the ons that
// replace them).
//
// Divergence from legacy (documented): pending legato groups remember their
// own channel; legacy used the track's current channel for old legato offs,
// which mis-addressed offs if the track channel changed mid-overlap.

#include "EngineTypes.hpp"

namespace oxo {
namespace engine {

enum class OutEventKind : std::uint8_t {
    NoteOn = 0,
    NoteOff = 1,
    CC = 2,
};

struct OutEvent {
    double beat = 0.0;
    int trackIndex = 0;
    OutEventKind kind = OutEventKind::NoteOn;
    std::uint8_t channel = 0;
    std::uint8_t data1 = 0; // note number or CC controller
    std::uint8_t data2 = 0; // velocity or CC value
};

// Oxo Drums: 16 pads x (note + up to kCCLaneCount CCs) per tick, a few
// ticks per block at large buffers — 512 would overflow a busy pattern.
inline constexpr int kOutEventLimit = 2048;

struct OutEvents {
    int count = 0;
    OutEvent events[kOutEventLimit];
    bool overflowed = false;

    void Clear() {
        count = 0;
        overflowed = false;
    }

    void Append(const OutEvent &event) {
        if (count >= kOutEventLimit) {
            overflowed = true;
            return;
        }
        events[count++] = event;
    }
};

// Legacy minimum: note-off at least 1 sample after note-on. The adapter
// enforces the sample-domain minimum; this keeps the beat domain ordered.
inline constexpr double kMinLegatoOverlapBeats = 1.0e-9;
inline constexpr double kNoClampBeat = -1.0e300;

class NoteReconciler {
public:
    void SetLegatoOverlapBeats(double overlapBeats) {
        legatoOverlapBeats_ =
            overlapBeats > kMinLegatoOverlapBeats ? overlapBeats : kMinLegatoOverlapBeats;
    }

    void Reset() {
        for (int trackIndex = 0; trackIndex < kTrackCount; trackIndex++) {
            tracks_[trackIndex] = TrackState{};
        }
    }

    bool HasActiveNotes(int trackIndex) const {
        if (trackIndex < 0 || trackIndex >= kTrackCount) {
            return false;
        }
        return tracks_[trackIndex].activeCount > 0 || tracks_[trackIndex].legatoOffPending;
    }

    // Emits the pending natural/legato offs and the delayed portamento CC
    // send due at or before upToBeat, at their own beat clamped to
    // clampMinBeat (range starts clamp late offs from the previous range;
    // pass kNoClampBeat for no clamping).
    void EmitDueOffs(int trackIndex, double upToBeat, double clampMinBeat, OutEvents &out) {
        if (trackIndex < 0 || trackIndex >= kTrackCount) {
            return;
        }
        TrackState &state = tracks_[trackIndex];
        // All kinds can be due in one call; emit them in ascending beat order.
        for (int iteration = 0; iteration < 3; iteration++) {
            bool naturalDue = state.naturalOffPending && state.naturalOffBeat <= upToBeat;
            bool legatoDue = state.legatoOffPending && state.legatoOffBeat <= upToBeat;
            bool portamentoDue = state.portamentoSendPending && state.portamentoSendBeat <= upToBeat;
            if (!naturalDue && !legatoDue && !portamentoDue) {
                break;
            }
            int kind = -1; // 0 natural, 1 legato, 2 portamento (ties keep this order)
            double kindBeat = 0.0;
            if (naturalDue) {
                kind = 0;
                kindBeat = state.naturalOffBeat;
            }
            if (legatoDue && (kind < 0 || state.legatoOffBeat < kindBeat)) {
                kind = 1;
                kindBeat = state.legatoOffBeat;
            }
            if (portamentoDue && (kind < 0 || state.portamentoSendBeat < kindBeat)) {
                kind = 2;
                kindBeat = state.portamentoSendBeat;
            }
            double beat = kindBeat < clampMinBeat ? clampMinBeat : kindBeat;
            if (kind == 0) {
                AppendGroupOffs(trackIndex, state.activeChannel, state.activeNotes, state.activeCount,
                                beat, out);
                ClearActiveGroup(state);
            } else if (kind == 1) {
                AppendGroupOffs(trackIndex, state.legatoChannel, state.legatoNotes, state.legatoCount,
                                beat, out);
                ClearLegatoGroup(state);
            } else {
                EmitPendingPortamentoSendNow(trackIndex, state, beat, out);
            }
        }
    }

    // Host loop wrap free-run: the wall clock jumped BACK by shiftBeats while
    // the pattern phase kept running, so every pending off/send beat has to
    // move with it. Left behind in the now-unreachable future they would never
    // come due and their notes would hang. Unused fields shift harmlessly
    // (their pending flags gate every read).
    void ShiftPendingBeats(double shiftBeats) {
        for (int trackIndex = 0; trackIndex < kTrackCount; trackIndex++) {
            TrackState &state = tracks_[trackIndex];
            state.naturalOffBeat -= shiftBeats;
            state.legatoOffBeat -= shiftBeats;
            state.portamentoSendBeat -= shiftBeats;
        }
    }

    // One gate step's note group, ported from the legacy EmitAppPlayStep note
    // path: tie mode 1 holds the previous group until this beat, tie mode 2
    // (legato) lets it overlap into this group by legatoOverlapBeats. On a
    // legato handover, same-pitch notes on the same channel carry over
    // silently (no off, no retrigger); they end with the new group.
    void ProcessStepIntent(const StepIntent &intent, OutEvents &out) {
        if (intent.trackIndex < 0 || intent.trackIndex >= kTrackCount) {
            return;
        }
        EmitDueOffs(intent.trackIndex, intent.startBeat, kNoClampBeat, out);
        if (intent.noteCount <= 0) {
            return;
        }

        TrackState &state = tracks_[intent.trackIndex];
        bool tieFromPreviousLegato = state.activeTieModeForward == 2 && state.activeCount > 0;

        int noteCount = intent.noteCount;
        if (noteCount > kTrackActiveNoteLimit) {
            noteCount = kTrackActiveNoteLimit;
        }
        std::uint8_t channel = intent.channel & 0x0F;
        bool carried[kTrackActiveNoteLimit] = {};

        if (tieFromPreviousLegato) {
            // An even older group still awaiting its legato off is released
            // now; the current group becomes the pending-legato group.
            EmitLegatoGroupOffsNow(intent.trackIndex, state, intent.startBeat, out);
            // 1:1 pitch matching so duplicate pitches pair correctly; a
            // channel change means different MIDI addresses, so no carry.
            bool oldCarried[kTrackActiveNoteLimit] = {};
            if (state.activeChannel == channel) {
                for (int i = 0; i < noteCount; i++) {
                    for (int j = 0; j < state.activeCount; j++) {
                        if (!oldCarried[j] && state.activeNotes[j] == intent.notes[i]) {
                            oldCarried[j] = true;
                            carried[i] = true;
                            break;
                        }
                    }
                }
            }
            MoveActiveToLegatoPending(state, oldCarried, intent.startBeat);
        } else {
            if (state.activeCount > 0) {
                AppendGroupOffs(intent.trackIndex, state.activeChannel, state.activeNotes,
                                state.activeCount, intent.startBeat, out);
                ClearActiveGroup(state);
            }
            EmitLegatoGroupOffsNow(intent.trackIndex, state, intent.startBeat, out);
        }

        for (int i = 0; i < noteCount; i++) {
            if (carried[i]) {
                continue;
            }
            OutEvent event;
            event.beat = intent.startBeat;
            event.trackIndex = intent.trackIndex;
            event.kind = OutEventKind::NoteOn;
            event.channel = channel;
            event.data1 = intent.notes[i];
            event.data2 = intent.velocity;
            out.Append(event);
        }

        state.activeCount = noteCount;
        for (int i = 0; i < noteCount; i++) {
            state.activeNotes[i] = intent.notes[i];
        }
        state.activeChannel = channel;
        int tieMode = intent.tieMode;
        if (tieMode < 0) {
            tieMode = 0;
        } else if (tieMode > 2) {
            tieMode = 2;
        }
        state.activeTieModeForward = tieMode;

        if (tieMode > 0) {
            state.naturalOffPending = false;
            state.naturalOffBeat = 0.0;
        } else {
            state.naturalOffPending = true;
            state.naturalOffBeat = intent.startBeat + intent.durationBeats;
        }

        // Portamento-switch CC: a legato step schedules the delayed ON; the
        // gate it actually slides into (the handover) schedules the delayed
        // OFF. Consecutive legato steps keep portamento on (no re-send).
        if (tieMode == 2 && intent.portamentoCC != 0 && intent.portamentoCC <= 127) {
            if (state.portamentoSendPending && !state.portamentoSendIsOn) {
                // A not-yet-due OFF from the previous handover is obsolete:
                // the run of slides continues, portamento stays on.
                state.portamentoSendPending = false;
            }
            if (!state.portamentoOn && !state.portamentoSendPending) {
                state.portamentoSendPending = true;
                state.portamentoSendIsOn = true;
                state.portamentoSendBeat = intent.startBeat + intent.portamentoDelayBeats;
                state.portamentoSendController = intent.portamentoCC;
                state.portamentoSendValue = intent.portamentoOnValue & 0x7F;
                state.portamentoSendOffValue = intent.portamentoOffValue & 0x7F;
                state.portamentoSendChannel = channel;
            }
        } else if (tieFromPreviousLegato) {
            if (state.portamentoSendPending && state.portamentoSendIsOn) {
                // The ON never went out (edge: delay outlived the previous
                // group); nothing to turn off, just cancel it.
                state.portamentoSendPending = false;
            } else if (state.portamentoOn) {
                state.portamentoSendPending = true;
                state.portamentoSendIsOn = false;
                state.portamentoSendBeat = intent.startBeat + intent.portamentoDelayBeats;
                state.portamentoSendController = state.portamentoOnController;
                state.portamentoSendValue = state.portamentoOnOffValue;
                state.portamentoSendOffValue = state.portamentoOnOffValue;
                state.portamentoSendChannel = state.portamentoOnChannel;
            }
        }
    }

    // Muted step tick: stop everything on this track at the cut beat.
    void ProcessCutIntent(const CutIntent &cut, OutEvents &out) {
        EmitDueOffs(cut.trackIndex, cut.beat, kNoClampBeat, out);
        FlushTrack(cut.trackIndex, cut.beat, out);
    }

    void ProcessCCIntent(const CCIntent &cc, OutEvents &out) {
        if (cc.trackIndex < 0 || cc.trackIndex >= kTrackCount) {
            return;
        }
        OutEvent event;
        event.beat = cc.beat;
        event.trackIndex = cc.trackIndex;
        event.kind = OutEventKind::CC;
        event.channel = cc.channel & 0x0F;
        event.data1 = cc.controller;
        event.data2 = cc.value;
        out.Append(event);
    }

    // The single flush implementation (legacy had per-track, masked and
    // global variants scattered across launch/resync/stop paths).
    void FlushTrack(int trackIndex, double beat, OutEvents &out) {
        if (trackIndex < 0 || trackIndex >= kTrackCount) {
            return;
        }
        TrackState &state = tracks_[trackIndex];
        if (state.activeCount > 0) {
            AppendGroupOffs(trackIndex, state.activeChannel, state.activeNotes, state.activeCount,
                            beat, out);
        }
        ClearActiveGroup(state);
        EmitLegatoGroupOffsNow(trackIndex, state, beat, out);
        // Stuck-portamento guard: cancel the delayed send; if the ON already
        // went out, turn portamento off alongside the flushed notes.
        state.portamentoSendPending = false;
        if (state.portamentoOn) {
            AppendPortamentoCC(trackIndex, state.portamentoOnChannel, state.portamentoOnController,
                               state.portamentoOnOffValue, beat, out);
            state.portamentoOn = false;
        }
    }

    void FlushTracks(std::uint32_t trackMask, double beat, OutEvents &out) {
        for (int trackIndex = 0; trackIndex < kTrackCount; trackIndex++) {
            if ((trackMask & (1u << (std::uint32_t)trackIndex)) != 0) {
                FlushTrack(trackIndex, beat, out);
            }
        }
    }

    void FlushAll(double beat, OutEvents &out) {
        for (int trackIndex = 0; trackIndex < kTrackCount; trackIndex++) {
            FlushTrack(trackIndex, beat, out);
        }
    }

private:
    struct TrackState {
        int activeCount = 0;
        std::uint8_t activeNotes[kTrackActiveNoteLimit] = {};
        std::uint8_t activeChannel = 0;
        int activeTieModeForward = 0;
        bool naturalOffPending = false;
        double naturalOffBeat = 0.0;
        bool legatoOffPending = false;
        double legatoOffBeat = 0.0;
        int legatoCount = 0;
        std::uint8_t legatoNotes[kTrackActiveNoteLimit] = {};
        std::uint8_t legatoChannel = 0;
        // One delayed portamento-switch CC send at most (ON or OFF)...
        bool portamentoSendPending = false;
        bool portamentoSendIsOn = false;
        double portamentoSendBeat = 0.0;
        std::uint8_t portamentoSendController = 0;
        std::uint8_t portamentoSendValue = 0;
        std::uint8_t portamentoSendOffValue = 0;
        std::uint8_t portamentoSendChannel = 0;
        // ...plus the latch set once the ON actually went out. The OFF (the
        // scheduled one and the flush guard) addresses the latched
        // controller/channel/value so it always matches what was turned on.
        bool portamentoOn = false;
        std::uint8_t portamentoOnController = 0;
        std::uint8_t portamentoOnChannel = 0;
        std::uint8_t portamentoOnOffValue = 0;
    };

    void AppendPortamentoCC(int trackIndex,
                            std::uint8_t channel,
                            std::uint8_t controller,
                            std::uint8_t value,
                            double beat,
                            OutEvents &out) {
        OutEvent event;
        event.beat = beat;
        event.trackIndex = trackIndex;
        event.kind = OutEventKind::CC;
        event.channel = channel & 0x0F;
        event.data1 = controller;
        event.data2 = value;
        out.Append(event);
    }

    void EmitPendingPortamentoSendNow(int trackIndex, TrackState &state, double beat, OutEvents &out) {
        if (!state.portamentoSendPending) {
            return;
        }
        AppendPortamentoCC(trackIndex, state.portamentoSendChannel, state.portamentoSendController,
                           state.portamentoSendValue, beat, out);
        if (state.portamentoSendIsOn) {
            state.portamentoOn = true;
            state.portamentoOnController = state.portamentoSendController;
            state.portamentoOnChannel = state.portamentoSendChannel;
            state.portamentoOnOffValue = state.portamentoSendOffValue;
        } else {
            state.portamentoOn = false;
        }
        state.portamentoSendPending = false;
    }

    void AppendGroupOffs(int trackIndex,
                         std::uint8_t channel,
                         const std::uint8_t *notes,
                         int noteCount,
                         double beat,
                         OutEvents &out) {
        if (noteCount > kTrackActiveNoteLimit) {
            noteCount = kTrackActiveNoteLimit;
        }
        for (int i = 0; i < noteCount; i++) {
            OutEvent event;
            event.beat = beat;
            event.trackIndex = trackIndex;
            event.kind = OutEventKind::NoteOff;
            event.channel = channel & 0x0F;
            event.data1 = notes[i];
            event.data2 = 0;
            out.Append(event);
        }
    }

    void EmitLegatoGroupOffsNow(int trackIndex, TrackState &state, double beat, OutEvents &out) {
        if (state.legatoOffPending) {
            AppendGroupOffs(trackIndex, state.legatoChannel, state.legatoNotes, state.legatoCount,
                            beat, out);
        }
        ClearLegatoGroup(state);
    }

    void MoveActiveToLegatoPending(TrackState &state,
                                   const bool (&skip)[kTrackActiveNoteLimit],
                                   double newGroupStartBeat) {
        int legatoCount = 0;
        int activeCount = state.activeCount;
        if (activeCount > kTrackActiveNoteLimit) {
            activeCount = kTrackActiveNoteLimit;
        }
        for (int i = 0; i < activeCount; i++) {
            if (skip[i]) {
                continue;
            }
            state.legatoNotes[legatoCount++] = state.activeNotes[i];
        }
        state.legatoCount = legatoCount;
        state.legatoChannel = state.activeChannel;
        state.legatoOffBeat = newGroupStartBeat + legatoOverlapBeats_;
        state.legatoOffPending = legatoCount > 0;
        ClearActiveGroup(state);
    }

    void ClearActiveGroup(TrackState &state) {
        state.activeCount = 0;
        state.activeTieModeForward = 0;
        state.naturalOffPending = false;
        state.naturalOffBeat = 0.0;
    }

    void ClearLegatoGroup(TrackState &state) {
        state.legatoOffPending = false;
        state.legatoOffBeat = 0.0;
        state.legatoCount = 0;
    }

    TrackState tracks_[kTrackCount];
    double legatoOverlapBeats_ = kMinLegatoOverlapBeats;
};

} // namespace engine
} // namespace oxo
