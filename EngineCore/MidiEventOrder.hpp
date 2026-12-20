#pragma once

// Dispatch order of MIDI events that share one sample time.
//
// A sequencer that emits a CC lane and the note it belongs to on the same
// tick (Oxo Steps did until it learnt to lead its CC lanes; other sequencers
// still do) leaves the receiver to pick: apply the CC first and the note
// plays with the new setting, or the note first and everything read at
// note-on — ATTACK, DECAY, KEY>LPF, START/END/LOOP, TRIM/POSITION, tuning —
// uses the OLD value for this note and the CC lands on the next one. The
// VST3 adapter used to do the latter systematically (host note events were
// collected before parameter changes and the stable sort kept that order);
// the AU followed whatever order the host handed over.
//
// THE RULE, shared by both adapters: at an equal sample time, CONTROLS
// (CC, pitch bend, host parameter changes) are dispatched BEFORE NOTES.
// Notes keep the host's order among themselves — note-off before the
// note-on that replaces it, but also note-on then note-off for a zero-length
// blip, which a rank between them would turn into a hanging note.
//
// VST3: `std::stable_sort` by (sampleOffset, MidiDispatchRank). AU: the run
// of events sharing a timestamp is dispatched in two passes (controls, then
// notes) — see AUProcessHelper::performAllSimultaneousEvents.

namespace oxo {
namespace sampler {

enum class MidiDispatchClass : int { Control = 0, Note = 1 };

inline constexpr int MidiDispatchRank(MidiDispatchClass cls) {
    return static_cast<int>(cls);
}

// MIDI 1 status high nibble -> dispatch class (notes = 0x80 / 0x90).
inline constexpr MidiDispatchClass MidiDispatchClassForStatus(unsigned status) {
    const unsigned kind = status & 0xF0u;
    return (kind == 0x80u || kind == 0x90u) ? MidiDispatchClass::Note : MidiDispatchClass::Control;
}

} // namespace sampler
} // namespace oxo
