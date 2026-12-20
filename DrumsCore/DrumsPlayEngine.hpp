#pragma once

// DrumsPlayEngine: the whole Oxo Drums instrument in one portable object —
// the 64-pad SamplerEngine plus one PadSequencer per engine (A..D), fused
// like Oxo Sample: the sequencers run first for the block, their events are
// converted to sample offsets, merged with the host's MIDI (HOST EVENTS WIN
// at equal sample time: live playing takes the voice) and the sampler
// renders between events in one segmented loop. Same-buffer = no added
// latency. The internal path addresses pads by slot index (PadNoteOn,
// SetPadControlModulation); host MIDI goes through the engine-channel +
// pad-key routing (NoteOn).
//
// No threading here: the platform adapter (VST3 / AUv3) owns the config
// mailboxes and calls Process from its render callback.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "../EngineCore/EngineCore.hpp"
#include "PadSequencer.hpp"

namespace oxo {
namespace drums {

using oxo::sampler::kEngineCount;
using oxo::sampler::kPadsPerEngine;
using oxo::sampler::kSlotCount;

static_assert(oxo::engine::kTrackCount == kPadsPerEngine,
              "one steps track per pad: StepsEngineCore kTrackCount must equal kPadsPerEngine");

// Steps' default pitch (C3): a PITCH lane at its default plays the pad
// untransposed, every semitone away from it transposes the pad.
inline constexpr int kPadPitchLaneCenterNote = 60;

// Host transport for one block, in the host's own terms.
struct Transport {
    bool playing = false;
    double tempoBPM = 120.0;
    double positionBeats = 0.0; // musical position at the block start
    double measureLengthBeats = 4.0;
};

// One host MIDI channel-voice message at a sample offset inside the block.
struct HostMidiEvent {
    int sampleOffset = 0;
    std::uint8_t status = 0; // 0x80 / 0x90 / 0xB0 / 0xE0 with the channel in the low nibble
    std::uint8_t data1 = 0;
    std::uint8_t data2 = 0;
};

class DrumsPlayEngine {
public:
    static constexpr int kMaxMergedEvents = 4096;

    // The sequencers (~800 KB each: config timeline + reconciler) sit on
    // the heap so the engine object itself stays stack-safe; it is
    // move-only by design (the adapters own exactly one).
    DrumsPlayEngine() : sequencers_((std::size_t)kEngineCount) { mergedEvents_.reserve(kMaxMergedEvents); }
    DrumsPlayEngine(const DrumsPlayEngine &) = delete;
    DrumsPlayEngine &operator=(const DrumsPlayEngine &) = delete;

    void SetHostSampleRate(double sampleRate) {
        sampleRate_ = sampleRate > 0.0 ? sampleRate : 44100.0;
        sampler_.SetHostSampleRate(sampleRate_);
    }

    double HostSampleRate() const { return sampleRate_; }

    oxo::sampler::SamplerEngine &Sampler() { return sampler_; }
    const oxo::sampler::SamplerEngine &Sampler() const { return sampler_; }

    PadSequencer &Sequencer(int engine) { return sequencers_[(std::size_t)ClampEngine(engine)]; }
    const PadSequencer &Sequencer(int engine) const { return sequencers_[(std::size_t)ClampEngine(engine)]; }

    // The sequencers only run while enabled (the document's "sequencer
    // on"); disabled = the plugin is a plain pad sampler.
    void SetSequencerEnabled(bool enabled) {
        if (sequencerEnabled_ == enabled) return;
        sequencerEnabled_ = enabled;
        for (PadSequencer &sequencer : sequencers_) sequencer.ResetRuntime();
        // Notes the sequencers were holding have no off any more.
        sampler_.KillAllNotes();
    }

    bool SequencerEnabled() const { return sequencerEnabled_; }

    // Host reset / setActive: everything silent, runtime state dropped, the
    // configs kept.
    void ResetRuntime() {
        for (PadSequencer &sequencer : sequencers_) sequencer.ResetRuntime();
        sampler_.HardStop();
        wasPlaying_ = false;
    }

    // Renders one block: sequencers -> merged events -> segmented sampler
    // render ADDED into outputs (outputs[0] = MASTER; see
    // SamplerEngine::RenderAdd for the routed form). `hostEvents` need not
    // be sorted.
    void Process(const Transport &transport,
                 const HostMidiEvent *hostEvents, int hostEventCount,
                 const oxo::sampler::StereoOutput *outputs, int outputCount, int frames) {
        mergedEvents_.clear();
        if (frames < 0) frames = 0;
        sampler_.SetTempo(transport.tempoBPM);

        const bool playing = sequencerEnabled_ && transport.playing && transport.tempoBPM > 0.0;
        const double beatsPerBuffer =
            (sampleRate_ > 0.0 && frames > 0) ? ((double)frames / sampleRate_) * (transport.tempoBPM / 60.0) : 0.0;

        // 1. Sequencers. A stop cuts every note dead (an off that never
        //    arrives must not survive into the next start), like the parent.
        if (wasPlaying_ && !playing) sampler_.KillAllNotes();
        for (int engine = 0; engine < kEngineCount; ++engine) {
            PadSequencer &sequencer = sequencers_[(std::size_t)engine];
            if (playing) {
                sequencer.ProcessRange(transport.tempoBPM, transport.positionBeats, beatsPerBuffer,
                                       sampleRate_, transport.measureLengthBeats);
            } else {
                sequencer.ProcessStopped();
            }
            AppendSequencerEvents(engine, sequencer.Events(), transport, frames);
        }
        wasPlaying_ = playing;

        // 2. Control-target masks: cells no live lane addresses are swept.
        static_assert(oxo::sampler::SamplerEngine::kControlTargetCount <= PadSequencer::kSmoothTargetCount,
                      "one mask bit / smooth cell per control target");
        // Both derive from the live config alone: recomputed when it changes
        // (an unchanged SMOOTH push is a no-op), the masks applied per call.
        std::uint32_t masks[kSlotCount] = {};
        if (sequencerEnabled_) {
            for (int engine = 0; engine < kEngineCount; ++engine) {
                PadSequencer &sequencer = sequencers_[(std::size_t)engine];
                std::uint32_t *byTrack = controlMasks_[engine];
                if (!controlCacheValid_[engine] || controlRevision_[engine] != sequencer.ConfigRevision()) {
                    controlCacheValid_[engine] = true;
                    controlRevision_[engine] = sequencer.ConfigRevision();
                    sequencer.ComputeControlTargetMasks(byTrack);
                    // SMOOTH knobs of the live lanes -> the sampler's slew table
                    // (same walk, same liveness: a pattern switch retunes both).
                    std::uint8_t smooth[oxo::engine::kTrackCount][PadSequencer::kSmoothTargetCount];
                    sequencer.ComputeControlSmooth(smooth);
                    for (int pad = 0; pad < kPadsPerEngine; ++pad) {
                        const int slot = oxo::sampler::SlotIndexFor(engine, pad);
                        for (int code = 1; code <= oxo::sampler::SamplerEngine::kControlTargetCount &&
                                           code <= PadSequencer::kSmoothTargetCount; ++code) {
                            sampler_.SetPadControlSmooth(slot, code, smooth[pad][code - 1]);
                        }
                    }
                }
                for (int pad = 0; pad < kPadsPerEngine; ++pad) {
                    masks[oxo::sampler::SlotIndexFor(engine, pad)] = byTrack[pad];
                }
            }
        }
        sampler_.ApplyPadControlTargetMasks(masks);

        // 3. Host MIDI.
        for (int i = 0; i < hostEventCount && (int)mergedEvents_.size() < kMaxMergedEvents; ++i) {
            const HostMidiEvent &event = hostEvents[i];
            MergedEvent merged;
            merged.offset = ClampOffset(event.sampleOffset, frames);
            merged.fromSequencer = false;
            merged.status = event.status;
            merged.data1 = event.data1;
            merged.data2 = event.data2;
            mergedEvents_.push_back(merged);
        }

        // 4. Order: sample offset, host before sequencer at equal offsets,
        //    emission order otherwise (a sequencer note-off precedes the
        //    note-on that replaces it).
        std::stable_sort(mergedEvents_.begin(), mergedEvents_.end(),
                         [](const MergedEvent &a, const MergedEvent &b) {
                             if (a.offset != b.offset) return a.offset < b.offset;
                             return !a.fromSequencer && b.fromSequencer;
                         });

        // 5. Segmented render.
        int cursor = 0;
        for (const MergedEvent &event : mergedEvents_) {
            if (event.offset > cursor) {
                RenderSegment(outputs, outputCount, cursor, event.offset - cursor);
                cursor = event.offset;
            }
            Apply(event);
        }
        if (frames > cursor) RenderSegment(outputs, outputCount, cursor, frames - cursor);
    }

    // Convenience: MASTER-only render into two buffers.
    void Process(const Transport &transport, const HostMidiEvent *hostEvents, int hostEventCount,
                 float *outL, float *outR, int frames) {
        const oxo::sampler::StereoOutput master{outL, outR};
        Process(transport, hostEvents, hostEventCount, &master, 1, frames);
    }

private:
    struct MergedEvent {
        int offset = 0;
        bool fromSequencer = false;
        int slot = -1; // sequencer events: the pad
        std::uint8_t status = 0;
        std::uint8_t data1 = 0;
        std::uint8_t data2 = 0;
    };

    static int ClampEngine(int engine) {
        return engine < 0 ? 0 : (engine >= kEngineCount ? kEngineCount - 1 : engine);
    }

    static int ClampOffset(int offset, int frames) {
        if (offset < 0) return 0;
        if (frames <= 0) return 0;
        return offset >= frames ? frames - 1 : offset;
    }

    // Beat -> sample conversion; emission order is preserved at equal sample
    // times. tempo <= 0 lands everything at offset 0 (immediate flushes).
    void AppendSequencerEvents(int engine, const oxo::engine::OutEvents &events,
                               const Transport &transport, int frames) {
        for (int i = 0; i < events.count && (int)mergedEvents_.size() < kMaxMergedEvents; ++i) {
            const oxo::engine::OutEvent &event = events.events[i];
            if (event.trackIndex < 0 || event.trackIndex >= kPadsPerEngine) continue;
            int offset = 0;
            if (transport.playing && transport.tempoBPM > 0.0 && sampleRate_ > 0.0) {
                const double offsetSamples =
                    (event.beat - transport.positionBeats) / transport.tempoBPM * 60.0 * sampleRate_;
                offset = (int)std::llround(offsetSamples);
            }
            MergedEvent merged;
            merged.offset = ClampOffset(offset, frames);
            merged.fromSequencer = true;
            merged.slot = oxo::sampler::SlotIndexFor(engine, event.trackIndex);
            merged.data1 = (std::uint8_t)(event.data1 & 0x7F);
            merged.data2 = (std::uint8_t)(event.data2 & 0x7F);
            switch (event.kind) {
                case oxo::engine::OutEventKind::NoteOn: merged.status = 0x90; break;
                case oxo::engine::OutEventKind::NoteOff: merged.status = 0x80; break;
                case oxo::engine::OutEventKind::CC: merged.status = 0xB0; break;
                default: continue;
            }
            mergedEvents_.push_back(merged);
        }
    }

    void Apply(const MergedEvent &event) {
        if (event.fromSequencer) {
            ApplyPadEvent(event);
            return;
        }
        const int channel = event.status & 0x0F;
        switch (event.status & 0xF0) {
            case 0x90:
                if (event.data2 == 0) sampler_.NoteOff(channel, event.data1);
                else sampler_.NoteOn(channel, event.data1, event.data2);
                break;
            case 0x80:
                sampler_.NoteOff(channel, event.data1);
                break;
            case 0xB0:
                if (event.data1 == 64) sampler_.SetSustain(channel, event.data2 >= 64);
                else if (event.data1 == 120) sampler_.AllSoundOff(channel);
                else if (event.data1 == 123) sampler_.AllNotesOff(channel);
                break;
            case 0xE0: {
                const int value14 = (int)event.data1 | ((int)event.data2 << 7);
                sampler_.PitchBend(channel, ((double)value14 - 8192.0) / 8192.0);
                break;
            }
            default:
                break;
        }
    }

    void ApplyPadEvent(const MergedEvent &event) {
        const int offset = (int)event.data1 - kPadPitchLaneCenterNote;
        switch (event.status) {
            case 0x90:
                if (event.data2 == 0) { sampler_.PadNoteOff(event.slot, offset); break; }
                sampler_.PadNoteOn(event.slot, event.data2, offset);
                break;
            case 0x80:
                sampler_.PadNoteOff(event.slot, offset);
                break;
            case 0xB0: {
                // Control lane wire codec (SamplerEngine.hpp): controller
                // `code` carries 0..127, `code | 0x40` carries 128..200.
                int code = event.data1;
                int wire = event.data2;
                if (code & 0x40) { code &= ~0x40; wire += 128; }
                if (code < 1 || code > oxo::sampler::SamplerEngine::kControlTargetCount) break;
                // POSITION carries the slice number as-is; every other
                // target a -100..100 offset behind the +100 wire offset.
                if (code == oxo::sampler::SamplerEngine::kControlTargetPositionCode) {
                    sampler_.SetPadControlModulation(event.slot, code, wire);
                    break;
                }
                int modulation = 0;
                if (oxo::sampler::DecodeControlModulationWireValue(wire, modulation)) {
                    sampler_.SetPadControlModulation(event.slot, code, modulation);
                }
                break;
            }
            default:
                break;
        }
    }

    void RenderSegment(const oxo::sampler::StereoOutput *outputs, int outputCount, int start, int frames) {
        if (frames <= 0 || outputs == nullptr || outputCount <= 0) return;
        oxo::sampler::StereoOutput shifted[oxo::sampler::kOutputBusCount];
        const int count = outputCount < oxo::sampler::kOutputBusCount ? outputCount : oxo::sampler::kOutputBusCount;
        for (int i = 0; i < count; ++i) {
            shifted[i].left = outputs[i].left != nullptr ? outputs[i].left + start : nullptr;
            shifted[i].right = outputs[i].right != nullptr ? outputs[i].right + start : nullptr;
        }
        sampler_.RenderAdd(shifted, count, frames);
    }

    oxo::sampler::SamplerEngine sampler_;
    std::vector<PadSequencer> sequencers_; // kEngineCount
    std::vector<MergedEvent> mergedEvents_;
    // Per engine: the control-target masks of its live config, and the
    // config revision they (and the pushed SMOOTH table) were computed from.
    std::uint32_t controlMasks_[kEngineCount][oxo::engine::kTrackCount] = {};
    std::uint64_t controlRevision_[kEngineCount] = {};
    bool controlCacheValid_[kEngineCount] = {};
    double sampleRate_ = 44100.0;
    bool sequencerEnabled_ = true;
    bool wasPlaying_ = false;
};

} // namespace drums
} // namespace oxo
