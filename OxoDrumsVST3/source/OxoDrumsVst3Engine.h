#pragma once

// VST3 adapter around the SHARED AU DSP kernel, which owns the instrument
// (DrumsCore/DrumsPlayEngine.hpp: the 64-pad sampler + the four pad
// sequencers). The kernel only depends on AudioToolbox/CoreMIDI types that
// exist on macOS, so the whole render core (sample mailboxes, config,
// capture, MIDI-learn, activity masks) is reused as-is; this class does what
// AUProcessHelper + the AU render block do on iOS: split the buffer at event
// boundaries, feed MIDI to the kernel as MIDI-2 universal messages, and
// sample the host transport (`hostMusicalTimeSlot`, once per host buffer —
// the kernel derives each segment's Transport for the sequencers from it,
// so a host note dispatched at a segment boundary always precedes a
// sequencer note of the same sample: HOST WINS).
//
// MIDI CC / pitch bend arrive as proxy PARAMETER changes (see
// OxoDrumsParamIDs.h); notes arrive as Vst::Events. Both are merged into
// one offset-sorted list so the kernel sees them sample-accurately.

#include "OxoDrumsParamIDs.h"
#include "OxoChromeAudioBridge.h"
#include "OxoDrumsAudioUnit/DSP/OxoDrumsAudioUnitDSPKernel.hpp"
#include "OxoDrumsAudioUnit/DSP/OxoDrumsDocumentEngine.hpp"
#include "EngineCore/SamplePresetCodec.hpp"
#include "editor/OxoVst3Bridge.h"

#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace oxo {
namespace vst3 {

inline constexpr int kSceneLaunchCacheCount = 8;
struct SceneLaunchCacheBuild {
    int launchResolution = 0;
    int currentScene = 0;
    std::vector<std::int32_t> scenes[kSceneLaunchCacheCount];
};

class OxoDrumsVst3Engine : public OxoDrumsDocumentEngine {
public:
    OxoDrumsVst3Engine() : OxoDrumsDocumentEngine(&kernel_) {
        transportMoving_ = kernel_.transportMovingSlot();
        hostMusicalTime_ = kernel_.hostMusicalTimeSlot();
        mergedEvents_.reserve(kMaxMergedEvents);
        // No channel-routed control-target masks here (Sample's steps-child
        // wiring): the pad sequencers live inside the kernel's
        // DrumsPlayEngine, which sweeps the PAD cells itself every block
        // (ApplyPadControlTargetMasks). Wiring the channel sweep too would
        // wipe every lane modulation at the start of each block.
        // The document side's host-parameter reports (a mixer SEND edit, the
        // kernel's own moves) reach the controller through the sinks below.
        SetParameterSinks(
            this,
            [](void *e, int slot, int element, int value) {
                static_cast<OxoDrumsVst3Engine *>(e)->ReportEditorParameterEdit(slot, element, value);
            },
            [](void *e, int slot, int element, int value) {
                static_cast<OxoDrumsVst3Engine *>(e)->SyncParameterValue(slot, element, value);
            });
        SetDrumsParameterSinks(
            this,
            [](void *e, int index, int value) {
                static_cast<OxoDrumsVst3Engine *>(e)->ReportEditorDrumsEdit(index, value);
            },
            [](void *e, int index, int value) {
                static_cast<OxoDrumsVst3Engine *>(e)->SyncDrumsParameterValue(index, value);
            });
    }

    ~OxoDrumsVst3Engine() { SetChromeInputEnabled(false); }

    OxoDrumsAudioUnitDSPKernel &Kernel() { return kernel_; }

    // ---- lifecycle (main thread) ----------------------------------------

    void SetupProcessing(double sampleRate, int32_t maxFrames) {
        sampleRate_ = sampleRate;
        if (maxFrames > 0) {
            kernel_.setMaximumFramesToRender((AUAudioFrameCount)maxFrames);
        }
        // Processing is stopped here: safe to resize what the audio thread reads.
        const std::size_t scratchFrames = (std::size_t)std::max<int32_t>(maxFrames, 4096);
        if (chromeScratchLeft_.size() < scratchFrames) {
            chromeScratchLeft_.assign(scratchFrames, 0.0f);
            chromeScratchRight_.assign(scratchFrames, 0.0f);
        }
        if (chromeSubscribed_) oxo::chromebridge::UpdateSampleRate(&chromeRing_, sampleRate_);
    }

    // INPUT CHROME (main thread, from setInputCaptureConfig): the tab audio the
    // extension streams replaces the sidechain in Process. Subscribing starts
    // the process-wide localhost server (when the user preference allows it,
    // `chromebridge::SetAllowed`); the last instance leaving stops it.
    void SetChromeInputEnabled(bool enabled) {
        if (enabled == chromeSubscribed_) return;
        if (enabled) {
            oxo::chromebridge::Subscribe(&chromeRing_, sampleRate_);
            chromeSubscribed_ = true;
            chromeInputActive_.store(true, std::memory_order_release);
        } else {
            chromeInputActive_.store(false, std::memory_order_release);
            oxo::chromebridge::Unsubscribe(&chromeRing_);
            chromeSubscribed_ = false;
        }
    }

    std::int32_t ChromeInputStatus() const {
        return chromeSubscribed_ ? oxo::chromebridge::CurrentStatus() : oxo::chromebridge::kStatusOff;
    }

    void SetActive(bool active) {
        if (active) {
            kernel_.initialize(2, sampleRate_);
        } else {
            kernel_.deInitialize();
        }
    }



    // ---- editor window auto-fit (main thread) ----------------------------
    // The active IPlugView registers here (attachedToParent / removed); the
    // Swift editor routes its host-resize request through the engine because
    // it only holds the hook table, never the view.
    void SetEditorResizeHandler(std::function<void(double, double)> handler) {
        editorResizeRequest_ = std::move(handler);
    }
    void RequestEditorResize(double width, double height) {
        if (editorResizeRequest_) {
            editorResizeRequest_(width, height);
        }
    }

    // ---- MIDI-learned scene launch (document side, any non-audio thread) ---

    void RefreshSceneLaunchCache(const SceneLaunchCacheBuild &build) {
        lastAutomatedScene_.store(build.currentScene, std::memory_order_relaxed);
        (void)build;
    }

    bool RefreshSceneLaunchCacheFromStepsJson(const std::uint8_t *json, std::size_t length) {
        (void)json;
        (void)length;
        return false;
        return true;
    }

    bool RefreshSceneLaunchCacheFromDocumentBlob(const std::uint8_t *blob, std::size_t length) {
        (void)blob;
        (void)length;
        return false;
    }

    // ---- Editor -> host parameter gestures (UI thread) ---------------------
    //
    // The editors (SwiftUI on mac, VSTGUI on Windows) only ever see this
    // engine, but a control move has to reach the CONTROLLER for the host to
    // record automation. The controller installs itself as the sink when it
    // learns the engine pointer; nothing happens without one (a session with no
    // controller connection, and the AU, which has no such parameters).
    using ParameterEditSink = std::function<void(int slotIndex, int element, int value)>;
    using SceneEditSink = std::function<void(int sceneIndex)>;
    using DrumsParameterEditSink = std::function<void(int index, int value)>;

    void SetParameterEditSink(ParameterEditSink elementSink, SceneEditSink sceneSink,
                              ParameterEditSink syncSink) {
        parameterEditSink_ = std::move(elementSink);
        sceneEditSink_ = std::move(sceneSink);
        parameterSyncSink_ = std::move(syncSink);
    }

    void SetDrumsParameterEditSink(DrumsParameterEditSink editSink, DrumsParameterEditSink syncSink) {
        drumsParameterEditSink_ = std::move(editSink);
        drumsParameterSyncSink_ = std::move(syncSink);
    }

    void ReportEditorParameterEdit(int slotIndex, int element, int value) {
        if (parameterEditSink_) parameterEditSink_(slotIndex, element, value);
    }

    // The controller is about to performEdit this value: the host will echo it
    // into Process as a parameter change, which must not count as automation
    // (see MidiMapPendingEchoes). UI thread.
    void ExpectAutomationEcho(int slotIndex, int element, int value) {
        kernel_.expectAutomationEcho(slotIndex, element, value);
    }

    // Value only, no gesture (see OxoVst3EngineHooks::syncParameterValue).
    void SyncParameterValue(int slotIndex, int element, int value) {
        if (parameterSyncSink_) parameterSyncSink_(slotIndex, element, value);
    }

    void ReportEditorDrumsEdit(int index, int value) {
        if (drumsParameterEditSink_) drumsParameterEditSink_(index, value);
    }

    void ExpectDrumsAutomationEcho(int index, int value) {
        kernel_.expectDrumsAutomationEcho(index, value);
    }

    void SyncDrumsParameterValue(int index, int value) {
        if (drumsParameterSyncSink_) drumsParameterSyncSink_(index, value);
    }

    void ReportEditorSceneEdit(int sceneIndex) {
        if (sceneEditSink_) sceneEditSink_(sceneIndex);
    }

    // ---- MIDI-learned scene launch (UI notice, main thread) ----------------
    //
    // The ENGINE always owns the launch, so the UI must be told what happened
    // instead of doing it: it adopts the scene as already-scheduled (document
    // half + progress ring) rather than arming a second launch. -1 = queue
    // empty; `outTargetBeat` is NaN when nothing could be scheduled (transport
    // stopped, or no cached scene), which asks the UI to apply it immediately.
    std::int32_t PopSceneLaunchNotice(double *outTargetBeat) {
        const std::uint32_t read = sceneNoticeRead_.load(std::memory_order_relaxed);
        const std::uint32_t write = sceneNoticeWrite_.load(std::memory_order_acquire);
        if (read == write) return -1;
        const SceneLaunchNotice notice = sceneNotices_[read];
        sceneNoticeRead_.store((read + 1u) % kSceneNoticeCapacity, std::memory_order_release);
        if (outTargetBeat != nullptr) *outTargetBeat = notice.targetBeat;
        return notice.sceneIndex;
    }


    // MIDI IN Capture (editor toggle): >= 0 remaps the whole host MIDI-IN
    // stream (notes, CC, pitch bend) to that 0-based channel; -1 restores
    // plain channel routing. Session-only state, pushed by the editor's poll
    // (selected-slot changes ride along).
    // A channel change (slot switch / channel knob / toggle) releases the
    // host notes still held on their OLD delivered channel via the held-note
    // table in collectEvents — targeted note-offs, NOT the blanket CC-123
    // cut (which also killed sequencer voices mid-pattern; that machinery
    // stays dormant). Without it a key held across the switch orphans its
    // note-off onto the remapped channel (stuck note).
    void SetMidiInCaptureChannel(std::int32_t zeroBasedChannelOrMinus1) {
        midiInCaptureChannel_.store(zeroBasedChannelOrMinus1, std::memory_order_relaxed);
    }

    // ---- processing (audio thread) ---------------------------------------

    void Process(Steinberg::Vst::ProcessData &data) {
        using namespace Steinberg;
        const int32 numSamples = data.numSamples;
        if (numSamples <= 0) {
            collectEvents(data, 0);
            dispatchEventsFrom(0, 0);
            return;
        }

        // Host transport -> falling-edge note kill inside the kernel.
        const Vst::ProcessContext *ctx = data.processContext;
        const bool playing = ctx != nullptr
            && (ctx->state & Vst::ProcessContext::kPlaying) != 0;
        *transportMoving_ = playing ? 1 : 0;

        // Host beat / tempo / bar at this buffer's start for INPUT SYNC
        // (grid-quantized Rec). Once per host buffer, before the segment
        // split below; the kernel offsets each segment itself.
        {
            const uint32 needed = Vst::ProcessContext::kPlaying | Vst::ProcessContext::kTempoValid |
                                  Vst::ProcessContext::kProjectTimeMusicValid;
            const bool valid = ctx != nullptr && (ctx->state & needed) == needed && ctx->tempo > 0.0;
            hostMusicalTime_->valid = valid ? 1 : 0;
            if (ctx != nullptr && (ctx->state & Vst::ProcessContext::kTempoValid) != 0 && ctx->tempo > 0.0) {
                hostMusicalTime_->fxTempo = ctx->tempo;
            }
            if (valid) {
                hostMusicalTime_->beat = ctx->projectTimeMusic;
                hostMusicalTime_->tempo = ctx->tempo;
                double barBeats = 4.0;
                if ((ctx->state & Vst::ProcessContext::kTimeSigValid) != 0
                    && ctx->timeSigNumerator > 0 && ctx->timeSigDenominator > 0) {
                    barBeats = (double)ctx->timeSigNumerator * 4.0 / (double)ctx->timeSigDenominator;
                }
                hostMusicalTime_->barBeats = barBeats;
                hostMusicalTime_->barStartBeat =
                    (ctx->state & Vst::ProcessContext::kBarPositionValid) != 0 ? ctx->barPositionMusic : 0.0;
            }
            hostMusicalTime_->newBuffer = 1;
        }

        // Output pointers (32-bit only; canProcessSampleSize enforces it),
        // flattened two channels per bus for the kernel: bus 0 is MASTER, buses
        // 1.. are the individual outs a slot's OUTPUT can name. A bus the host
        // gives us no buffers for stays null and its slots go silent — bus
        // numbering IS the routing, so the gaps must keep their place.
        float *outChannels[oxo::sampler::kOutputBusCount * 2] = {};
        int busCount = 0;
        bool anyOutput = false;
        const Steinberg::int32 hostBusCount =
            std::min<Steinberg::int32>(data.numOutputs, (Steinberg::int32)oxo::sampler::kOutputBusCount);
        for (Steinberg::int32 bus = 0; bus < hostBusCount; ++bus) {
            if (data.outputs[bus].numChannels > 0 && data.outputs[bus].channelBuffers32 != nullptr) {
                float *left = data.outputs[bus].channelBuffers32[0];
                outChannels[bus * 2] = left;
                outChannels[bus * 2 + 1] = data.outputs[bus].numChannels > 1
                    ? data.outputs[bus].channelBuffers32[1]
                    : left;
                data.outputs[bus].silenceFlags = 0;
                anyOutput = anyOutput || left != nullptr;
            }
            busCount = bus + 1;
        }
        if (!anyOutput) {
            collectEvents(data, numSamples);
            dispatchEventsFrom(0, numSamples);
            return;
        }

        // Sidechain input (the sampling source): stereo when the host gives
        // two channels, otherwise the kernel mirrors L into R (mono take).
        const float *inLeft = nullptr;
        const float *inRight = nullptr;
        if (data.numInputs > 0 && data.inputs[0].numChannels > 0
            && data.inputs[0].channelBuffers32 != nullptr) {
            inLeft = data.inputs[0].channelBuffers32[0];
            if (data.inputs[0].numChannels > 1) {
                inRight = data.inputs[0].channelBuffers32[1];
            }
        }
        // INPUT CHROME: the browser tab replaces the sidechain. Drained every
        // block (not only while recording) so the meter and MONITOR are live
        // and a take starts on fresh audio. Off = one atomic load, nothing else.
        if (chromeInputActive_.load(std::memory_order_acquire)
            && (std::size_t)numSamples <= chromeScratchLeft_.size()) {
            chromeRing_.Read(chromeScratchLeft_.data(), chromeScratchRight_.data(), (std::uint32_t)numSamples);
            inLeft = chromeScratchLeft_.data();
            inRight = chromeScratchRight_.data();
        }

        collectEvents(data, numSamples);
        if (data.processMode == Vst::kOffline && kernel_.hasDirtySequencerAutomation()) {
            SyncKernelEdits(/*includePanelSlot*/ false, /*syncController*/ false);
        }

        // Split the buffer at event offsets so notes land sample-accurately,
        // mirroring AUProcessHelper::processWithEvents.
        int32 cursor = 0;
        std::size_t eventIndex = 0;
        while (cursor < numSamples) {
            int32 segmentEnd = numSamples;
            if (eventIndex < mergedEvents_.size()) {
                segmentEnd = std::min(segmentEnd, std::max(mergedEvents_[eventIndex].offset, cursor));
            }
            if (segmentEnd > cursor) {
                processSegment(inLeft, inRight, outChannels, busCount * 2, cursor, segmentEnd - cursor);
                cursor = segmentEnd;
            }
            while (eventIndex < mergedEvents_.size()
                   && mergedEvents_[eventIndex].offset <= cursor) {
                dispatchEvent(mergedEvents_[eventIndex]);
                ++eventIndex;
            }
        }
        while (eventIndex < mergedEvents_.size()) {
            dispatchEvent(mergedEvents_[eventIndex]);
            ++eventIndex;
        }
    }

private:
    enum class EventKind : std::uint8_t { NoteOn, NoteOff, CC, PitchBend };
    struct IncomingMIDIMessage {
        std::uint8_t status = 0;
        std::uint8_t data1 = 0;
        std::uint8_t data2 = 0;
        // Host beat of the event, stamped on the RENDER thread (the buffer's
        // start beat plus its sample offset). NaN while the transport is not
        // playing. LIVE STEP RECORD quantizes against this: a UI-thread
        // timestamp would be a whole buffer late and land on the wrong step.
        double beat = std::numeric_limits<double>::quiet_NaN();
    };

    struct MergedEvent {
        Steinberg::int32 offset = 0;
        EventKind kind = EventKind::NoteOn;
        bool fromSequencer = false;
        std::uint8_t channel = 0;
        std::uint8_t data1 = 0;   // note number / CC number
        double value = 0.0;       // velocity 0..1 / CC 0..1 / bend 0..1
    };

    // 1024 was the sampler-only budget; the sequencer can add up to 512
    // OutEvents per block on top of the host stream.
    static constexpr std::size_t kMaxMergedEvents = 2048;
    static constexpr std::uint32_t kIncomingMIDIQueueCapacity = 512;

    void collectEvents(Steinberg::Vst::ProcessData &data, Steinberg::int32 numSamples) {
        using namespace Steinberg;
        mergedEvents_.clear();

        // MIDI IN Capture: remap host note channels to the selected slot's.
        const std::int32_t captureChannel =
            midiInCaptureChannel_.load(std::memory_order_relaxed);

        // Capture just engaged (or jumped channel): cut every sounding note
        // FIRST, before this block's events land. CC 123 = All Notes Off,
        // handled per channel by the kernel's CC path.
        if (midiInCaptureCutRequested_.exchange(false, std::memory_order_acq_rel)) {
            for (int channel = 0; channel < 16
                 && mergedEvents_.size() < kMaxMergedEvents; ++channel) {
                MergedEvent cut;
                cut.offset = 0;
                cut.kind = EventKind::CC;
                cut.fromSequencer = false;
                cut.channel = (std::uint8_t)channel;
                cut.data1 = 123;
                cut.value = 0.0;
                mergedEvents_.push_back(cut);
            }
        }

        // Capture channel changed (slot switch, channel knob, toggle): release
        // the host notes still held on their OLD delivered channel, or their
        // note-offs land remapped on the NEW one and the voices stick.
        // Targeted note-offs — sequencer voices are never in the held table.
        if (captureChannel != heldTableCaptureChannel_) {
            heldTableCaptureChannel_ = captureChannel;
            for (int note = 0; note < 128; ++note) {
                std::uint16_t mask = hostHeldNoteChannels_[note];
                if (mask == 0) continue;
                hostHeldNoteChannels_[note] = 0;
                for (int channel = 0; channel < 16 && mask != 0; ++channel) {
                    const std::uint16_t bit = (std::uint16_t)(1u << channel);
                    if ((mask & bit) == 0) continue;
                    mask &= (std::uint16_t)~bit;
                    if (mergedEvents_.size() >= kMaxMergedEvents) break;
                    MergedEvent off;
                    off.offset = 0;
                    off.kind = EventKind::NoteOff;
                    off.fromSequencer = false;
                    off.channel = (std::uint8_t)channel;
                    off.data1 = (std::uint8_t)note;
                    off.value = 0.0;
                    mergedEvents_.push_back(off);
                }
            }
        }

        // Beat of this buffer's start, for the step-record stamp below. NaN
        // while the transport is not playing (nothing to quantize against).
        double bufferStartBeat = std::numeric_limits<double>::quiet_NaN();
        double beatsPerSample = 0.0;
        if (const Vst::ProcessContext *ctx = data.processContext) {
            const uint32 needed = Vst::ProcessContext::kPlaying | Vst::ProcessContext::kTempoValid |
                                  Vst::ProcessContext::kProjectTimeMusicValid;
            if ((ctx->state & needed) == needed && sampleRate_ > 0.0) {
                bufferStartBeat = ctx->projectTimeMusic;
                beatsPerSample = (ctx->tempo / 60.0) / sampleRate_;
            }
        }

        if (Vst::IEventList *events = data.inputEvents) {
            const int32 count = events->getEventCount();
            for (int32 i = 0; i < count && mergedEvents_.size() < kMaxMergedEvents; ++i) {
                Vst::Event event{};
                if (events->getEvent(i, event) != kResultOk) {
                    continue;
                }
                MergedEvent merged;
                merged.offset = clampOffset(event.sampleOffset, numSamples);
                merged.fromSequencer = false;
                const double eventBeat =
                    bufferStartBeat + (double)merged.offset * beatsPerSample;
                switch (event.type) {
                    case Vst::Event::kNoteOnEvent:
                        merged.kind = EventKind::NoteOn;
                        merged.channel = captureChannel >= 0
                            ? (std::uint8_t)(captureChannel & 0x0F)
                            : (std::uint8_t)(event.noteOn.channel & 0x0F);
                        merged.data1 = (std::uint8_t)(event.noteOn.pitch & 0x7F);
                        merged.value = event.noteOn.velocity;
                        enqueueIncomingMIDI((std::uint8_t)(0x90 | (merged.channel & 0x0F)),
                                            merged.data1,
                                            (std::uint8_t)std::lround(std::clamp(merged.value, 0.0, 1.0) * 127.0),
                                            eventBeat);
                        trackHostNote(merged.channel, merged.data1, merged.value > 0.0);
                        break;
                    case Vst::Event::kNoteOffEvent:
                        merged.kind = EventKind::NoteOff;
                        merged.channel = captureChannel >= 0
                            ? (std::uint8_t)(captureChannel & 0x0F)
                            : (std::uint8_t)(event.noteOff.channel & 0x0F);
                        merged.data1 = (std::uint8_t)(event.noteOff.pitch & 0x7F);
                        merged.value = event.noteOff.velocity;
                        enqueueIncomingMIDI((std::uint8_t)(0x80 | (merged.channel & 0x0F)),
                                            merged.data1,
                                            (std::uint8_t)std::lround(std::clamp(merged.value, 0.0, 1.0) * 127.0),
                                            eventBeat);
                        trackHostNote(merged.channel, merged.data1, false);
                        break;
                    default:
                        continue;
                }
                mergedEvents_.push_back(merged);
            }
        }

        if (Vst::IParameterChanges *changes = data.inputParameterChanges) {
            const int32 paramCount = changes->getParameterCount();
            for (int32 p = 0; p < paramCount; ++p) {
                Vst::IParamValueQueue *queue = changes->getParameterData(p);
                if (queue == nullptr) {
                    continue;
                }
                const int32 paramID = (int32)queue->getParameterId();
                // AUTOMATION of an element or Drums-level parameter:
                // applied straight away, not turned into a MIDI event — the
                // value is the element's native one, which no CC could carry.
                if (IsElementParamID(paramID) || IsDrumsAutoParamID(paramID)) {
                    applyAutomationQueue(paramID, *queue);
                    continue;
                }
                if (!IsMidiProxyParamID(paramID)) {
                    continue;
                }
                const std::int32_t channel = MidiProxyChannel(paramID);
                const std::int32_t controller = MidiProxyController(paramID);
                const int32 pointCount = queue->getPointCount();
                for (int32 pt = 0; pt < pointCount && mergedEvents_.size() < kMaxMergedEvents; ++pt) {
                    int32 sampleOffset = 0;
                    Vst::ParamValue value = 0.0;
                    if (queue->getPoint(pt, sampleOffset, value) != kResultOk) {
                        continue;
                    }
                    MergedEvent merged;
                    merged.offset = clampOffset(sampleOffset, numSamples);
                    merged.fromSequencer = false;
                    // MIDI IN Capture remaps the WHOLE host input stream (CC
                    // and pitch bend too), exactly like switching the
                    // keyboard's output channel would.
                    merged.channel = captureChannel >= 0
                        ? (std::uint8_t)(captureChannel & 0x0F)
                        : (std::uint8_t)(channel & 0x0F);
                    if (controller == Steinberg::Vst::kPitchBend) {
                        merged.kind = EventKind::PitchBend;
                    } else if (controller < 128) {
                        merged.kind = EventKind::CC;
                        merged.data1 = (std::uint8_t)controller;
                        // Host All Notes/Sound Off empties the held table for
                        // that channel — those notes are no longer sounding,
                        // a later capture change must not re-release them.
                        if (controller == 120 || controller == 123) {
                            const std::uint16_t keep =
                                (std::uint16_t)~(1u << (merged.channel & 0x0F));
                            for (int note = 0; note < 128; ++note) {
                                hostHeldNoteChannels_[note] &= keep;
                            }
                        }
                    } else {
                        continue; // aftertouch: the kernel ignores it
                    }
                    merged.value = value;
                    mergedEvents_.push_back(merged);
                }
            }
        }

        // Stable sort by (offset, dispatch class): at an equal sample time
        // CONTROLS go before NOTES (EngineCore/MidiEventOrder.hpp — a CC on
        // the same tick as its note must be applied before the note reads
        // its ATTACK / play points / wave). Notes keep the host's order among
        // themselves; without the rank, collection order (notes, then
        // parameter changes) put every same-sample CC AFTER its note.
        if (mergedEvents_.size() > 1) {
            auto eventLess = [](const MergedEvent &a, const MergedEvent &b) {
                if (a.offset != b.offset) return a.offset < b.offset;
                return dispatchRank(a) < dispatchRank(b);
            };
            if (!std::is_sorted(mergedEvents_.begin(), mergedEvents_.end(), eventLess)) {
                std::stable_sort(mergedEvents_.begin(), mergedEvents_.end(), eventLess);
            }
        }
    }

    static int dispatchRank(const MergedEvent &event) {
        using oxo::sampler::MidiDispatchClass;
        const bool note = event.kind == EventKind::NoteOn || event.kind == EventKind::NoteOff;
        return oxo::sampler::MidiDispatchRank(note ? MidiDispatchClass::Note
                                                   : MidiDispatchClass::Control);
    }

    // MIDI IN Capture held-note table (audio thread only): bit c of entry n =
    // host note n currently held on DELIVERED channel c (post-remap). Feeds
    // the targeted release on a capture-channel change in collectEvents.
    void trackHostNote(std::uint8_t channel, std::uint8_t note, bool held) {
        const std::uint16_t bit = (std::uint16_t)(1u << (channel & 0x0F));
        if (held) {
            hostHeldNoteChannels_[note & 0x7F] |= bit;
        } else {
            hostHeldNoteChannels_[note & 0x7F] &= (std::uint16_t)~bit;
        }
    }

    void enqueueIncomingMIDI(std::uint8_t status, std::uint8_t data1, std::uint8_t data2,
                             double beat = std::numeric_limits<double>::quiet_NaN()) {
        const std::uint32_t write = incomingMIDIWrite_.load(std::memory_order_relaxed);
        const std::uint32_t read = incomingMIDIRead_.load(std::memory_order_acquire);
        const std::uint32_t next = (write + 1) % kIncomingMIDIQueueCapacity;
        if (next == read) {
            return; // queue full: drop newest incoming message
        }
        incomingMIDIQueue_[write] = IncomingMIDIMessage{ status, data1, data2, beat };
        incomingMIDIWrite_.store(next, std::memory_order_release);
    }

public:
    bool PopIncomingMIDIMessage(std::uint8_t &status, std::uint8_t &data1, std::uint8_t &data2) {
        double beat = 0.0;
        return PopIncomingMIDIMessage(status, data1, data2, beat);
    }

    bool PopIncomingMIDIMessage(std::uint8_t &status, std::uint8_t &data1, std::uint8_t &data2,
                                double &beat) {
        const std::uint32_t read = incomingMIDIRead_.load(std::memory_order_relaxed);
        const std::uint32_t write = incomingMIDIWrite_.load(std::memory_order_acquire);
        if (read == write) {
            return false;
        }
        const IncomingMIDIMessage message = incomingMIDIQueue_[read];
        incomingMIDIRead_.store((read + 1) % kIncomingMIDIQueueCapacity,
                                std::memory_order_release);
        status = message.status;
        data1 = message.data1;
        data2 = message.data2;
        beat = message.beat;
        return true;
    }

private:


    // Audio thread. One automated element parameter for this block. Only the
    // LAST point is applied: the kernel's config fields are plain values with
    // no per-sample ramp, so intermediate points inside one buffer would only
    // be overwritten anyway (a lane's resolution is the buffer, like the AU's
    // config mailbox). Normalized -> native through the parameter's own step
    // count, which IS the element's range (see OxoDrumsController).
    void applyAutomationQueue(Steinberg::int32 paramID,
                              Steinberg::Vst::IParamValueQueue &queue) {
        using namespace Steinberg;
        const int32 pointCount = queue.getPointCount();
        if (pointCount <= 0) return;
        int32 sampleOffset = 0;
        Vst::ParamValue normalized = 0.0;
        if (queue.getPoint(pointCount - 1, sampleOffset, normalized) != kResultOk) return;
        normalized = std::clamp(normalized, 0.0, 1.0);
        const int drumsIndex = DrumsAutoIndexFromParamID(paramID);
        if (drumsIndex >= 0) {
            const oxo::drums::DrumsAutoRange range = oxo::drums::DrumsAutoParamRange(drumsIndex);
            const int value = range.lo + (int)std::lround(normalized * (double)(range.hi - range.lo));
            kernel_.applyDrumsAutomationValue(drumsIndex, value);
            return;
        }
        const int slotIndex = ElementParamSlot(paramID);
        const int element = ElementParamElement(paramID);
        if (!IsAutomatableSlotElement(element)) return;
        const oxo::sampler::MidiMapRange range = oxo::sampler::RangeForMidiMapElement(element);
        const int value = range.lo + (int)std::lround(normalized * (double)(range.hi - range.lo));
        kernel_.applyAutomationElementValue(slotIndex, element, value);
    }

    // Audio thread. Every learned scene press the kernel queued: quantize it
    // exactly like the UI's scene button (the document's launch resolution,
    // first point strictly after the current sixteenth), arm the pre-decoded
    // scene, and tell the UI what happened. A stopped transport has no launch
    // point to aim at — the notice then carries NaN and an open editor applies
    // the scene immediately, which is also the mac store's own stopped
    // behaviour. Headless and stopped, the press is dropped: nothing is
    // playing to switch.
    void runSceneLaunchRequests() {
        while (true) {
            const std::int32_t scene = kernel_.popSceneLaunchRequest();
            if (scene < 0) break;
            launchSceneFromRender((int)scene);
        }
    }

    // The one scene-launch path: a learned CC press and an automated Scene
    // value both land here.
    void launchSceneFromRender(int scene) {
        if (scene < 0 || scene >= kSceneLaunchCacheCount) return;
        publishSceneLaunchNotice((std::int32_t)scene, std::numeric_limits<double>::quiet_NaN());
    }


    void publishSceneLaunchNotice(std::int32_t sceneIndex, double targetBeat) {
        const std::uint32_t write = sceneNoticeWrite_.load(std::memory_order_relaxed);
        const std::uint32_t next = (write + 1u) % kSceneNoticeCapacity;
        if (next == sceneNoticeRead_.load(std::memory_order_acquire)) {
            return; // no editor draining (headless): the launch still happened
        }
        sceneNotices_[write] = SceneLaunchNotice{sceneIndex, targetBeat};
        sceneNoticeWrite_.store(next, std::memory_order_release);
    }


    static Steinberg::int32 clampOffset(Steinberg::int32 offset, Steinberg::int32 numSamples) {
        if (offset < 0) {
            return 0;
        }
        const Steinberg::int32 maxOffset = numSamples > 0 ? numSamples - 1 : 0;
        return offset > maxOffset ? maxOffset : offset;
    }

    void dispatchEventsFrom(std::size_t startIndex, Steinberg::int32 /*numSamples*/) {
        for (std::size_t i = startIndex; i < mergedEvents_.size(); ++i) {
            dispatchEvent(mergedEvents_[i]);
        }
    }

    // The kernel speaks MIDI-2 universal messages (same entry point the AU
    // uses); build them here so the routing/velocity/bend code stays single
    // sourced in the kernel.
    void dispatchEvent(const MergedEvent &event) {
        MIDIUniversalMessage message{};
        message.type = kMIDIMessageTypeChannelVoice2;
        message.channelVoice2.channel = event.channel;
        switch (event.kind) {
            case EventKind::NoteOn: {
                message.channelVoice2.status = kMIDICVStatusNoteOn;
                message.channelVoice2.note.number = event.data1;
                message.channelVoice2.note.velocity = velocity16(event.value);
                break;
            }
            case EventKind::NoteOff: {
                message.channelVoice2.status = kMIDICVStatusNoteOff;
                message.channelVoice2.note.number = event.data1;
                message.channelVoice2.note.velocity = velocity16(event.value);
                break;
            }
            case EventKind::CC: {
                if (event.fromSequencer
                    && OxoDrumsAudioUnitDSPKernel::isInternalControlTarget(event.data1)) {
                    const int midiValue =
                        (int)std::lround(std::clamp(event.value, 0.0, 1.0) * 127.0);
                    int32_t controlValue = 0;
                    if (OxoDrumsAudioUnitDSPKernel::decodeInternalControlValue(
                            event.data1, (uint8_t)midiValue, controlValue)) {
                        kernel_.setControlModulation((int32_t)event.channel,
                                                     (int32_t)OxoDrumsAudioUnitDSPKernel::internalControlTargetCode(event.data1),
                                                     controlValue);
                    }
                    return;
                }
                message.channelVoice2.status = kMIDICVStatusControlChange;
                message.channelVoice2.controlChange.index = event.data1;
                const std::uint32_t value7 =
                    (std::uint32_t)std::lround(std::clamp(event.value, 0.0, 1.0) * 127.0);
                message.channelVoice2.controlChange.data = value7 << 25;
                break;
            }
            case EventKind::PitchBend: {
                message.channelVoice2.status = kMIDICVStatusPitchBend;
                const double normalized = std::clamp(event.value, 0.0, 1.0);
                message.channelVoice2.pitchBend.data =
                    (std::uint32_t)std::llround(normalized * 4294967295.0);
                break;
            }
        }
        // `applyIncomingCaptureRemap` doubles as "this came from the host": the
        // capture remap and held-note tracking it gates are inert here (this
        // engine does both itself in collectEvents and never sets the kernel's
        // capture channel), but the kernel's SCENE-LAUNCH detection must not
        // fire on the sequencer's own CC lanes.
        kernel_.handleMIDI2VoiceMessage(message, !event.fromSequencer);
    }

    static std::uint16_t velocity16(double velocity) {
        const double clamped = std::clamp(velocity, 0.0, 1.0);
        return (std::uint16_t)std::lround(clamped * 65535.0);
    }

    void processSegment(const float *inLeft, const float *inRight, float *const *outChannels,
                        int outChannelCount, Steinberg::int32 offset, Steinberg::int32 frames) {
        const float *inputs[2];
        int inputCount = 0;
        if (inLeft != nullptr) {
            inputs[0] = inLeft + offset;
            inputCount = 1;
            if (inRight != nullptr) {
                inputs[1] = inRight + offset;
                inputCount = 2;
            }
        }
        float *outputs[oxo::sampler::kOutputBusCount * 2] = {};
        const int outputCount = std::min(outChannelCount,
                                         (int)(oxo::sampler::kOutputBusCount * 2));
        for (int channel = 0; channel < outputCount; ++channel) {
            outputs[channel] = outChannels[channel] != nullptr
                ? outChannels[channel] + offset
                : nullptr;
        }
        kernel_.process(
            std::span<const float *>(inputs, (std::size_t)inputCount),
            std::span<float *>(outputs, (std::size_t)outputCount),
            0, (AUAudioFrameCount)frames);
    }

    // Editor window auto-fit (main thread only, never touched by Process).
    std::function<void(double, double)> editorResizeRequest_;

    OxoDrumsAudioUnitDSPKernel kernel_;
    int32_t *transportMoving_ = nullptr;
    OxoHostMusicalTime *hostMusicalTime_ = nullptr;
    double sampleRate_ = 44100.0;
    // INPUT CHROME: ring + scratch (sized in SetupProcessing), subscription
    // flag (main thread) and its audio-thread mirror.
    oxo::chromebridge::StereoRing chromeRing_;
    std::vector<float> chromeScratchLeft_;
    std::vector<float> chromeScratchRight_;
    bool chromeSubscribed_ = false;
    std::atomic<bool> chromeInputActive_{false};
    std::vector<MergedEvent> mergedEvents_;

    std::array<IncomingMIDIMessage, kIncomingMIDIQueueCapacity> incomingMIDIQueue_{};
    std::atomic<std::uint32_t> incomingMIDIRead_{0};
    std::atomic<std::uint32_t> incomingMIDIWrite_{0};
    // Scene launches the engine performed, for an open editor to adopt
    // (render thread -> UI). Shallow on purpose: nobody draining means
    // headless, and stale launches must not queue up for the next editor.
    struct SceneLaunchNotice {
        std::int32_t sceneIndex = -1;
        double targetBeat = 0.0;
    };
    static constexpr std::uint32_t kSceneNoticeCapacity = 8;
    SceneLaunchNotice sceneNotices_[kSceneNoticeCapacity] = {};
    std::atomic<std::uint32_t> sceneNoticeRead_{0};
    std::atomic<std::uint32_t> sceneNoticeWrite_{0};
    // The automated Scene value already acted on, so a host re-sending the
    // parked value cannot restart the scene on every start. Read/written by the
    // render thread, seeded from the document by RefreshSceneLaunchCache.
    std::atomic<int> lastAutomatedScene_{-1};
    // Editor -> controller gesture sinks (UI thread, see SetParameterEditSink).
    ParameterEditSink parameterEditSink_;
    SceneEditSink sceneEditSink_;
    ParameterEditSink parameterSyncSink_;
    DrumsParameterEditSink drumsParameterEditSink_;
    DrumsParameterEditSink drumsParameterSyncSink_;
    // -1 = off, else the 0-based channel every host MIDI-IN note remaps to.
    std::atomic<std::int32_t> midiInCaptureChannel_{-1};
    // One-shot: cut all sounding notes at the next block (capture engaged).
    std::atomic<bool> midiInCaptureCutRequested_{false};
    // Audio-thread only: the capture channel the held table was built against
    // (collectEvents compares to spot a change) + per-note delivered-channel
    // bitmask of the host notes currently held.
    std::int32_t heldTableCaptureChannel_ = -1;
    std::array<std::uint16_t, 128> hostHeldNoteChannels_{};
};

// TRANSITIONAL (steps 6b-6d, until the Drums store): the copied Simple panel
// addresses "slot 0"; the slot-addressed hooks below go through the
// document engine's Panel* methods, which map that to the SELECTED pad
// (shared with the AU).
inline int32_t PanelSlot(OxoDrumsVst3Engine *engine, int32_t slot) {
    return (int32_t)engine->PanelSlot((int)slot);
}

// Fills the C hook table handed to the Swift editor (captureless lambdas
// decay to C function pointers). One place, so hook and kernel signatures
// cannot drift apart silently.
inline OxoVst3EngineHooks MakeEngineHooks(OxoDrumsVst3Engine *engine) {
    OxoVst3EngineHooks hooks{};
    hooks.engine = engine;
    hooks.loadSlotSample = [](void *e, int32_t slot, const float *samples, int32_t length, double rate,
                              int32_t channels, int32_t inPlace) {
        static_cast<OxoDrumsVst3Engine *>(e)->PanelLoadSlotSample(slot, samples, length, rate, channels, inPlace != 0);
    };
    hooks.applyConfig = [](void *e, const int32_t *values, int32_t count) {
        static_cast<OxoDrumsVst3Engine *>(e)->PanelApplyConfig(values, count);
    };
    hooks.applyMidiMappings = [](void *e, const int32_t *values, int32_t count) {
        static_cast<OxoDrumsVst3Engine *>(e)->Kernel().applyMidiMappings(values, count);
    };
    hooks.applyVoiceTuning = [](void *e, const int32_t *values, int32_t count) {
        // TRANSITIONAL (step 6a): Simple's table has 8 voice rows, the Drums
        // table the first 4 (kVoicesPerSlot) — same row layout, truncate.
        static_cast<OxoDrumsVst3Engine *>(e)->Kernel().applyVoiceTuning(
            values, std::min<int32_t>(count, oxo::sampler::kVoiceTuningBufferCount));
    };
    hooks.slotPreviewNoteOn = [](void *e, int32_t slot, int32_t note) {
        static_cast<OxoDrumsVst3Engine *>(e)->PanelSlotPreviewNoteOn(slot, note);
    };
    hooks.slotPreviewNoteOff = [](void *e, int32_t slot, int32_t note) {
        static_cast<OxoDrumsVst3Engine *>(e)->PanelSlotPreviewNoteOff(slot, note);
    };
    hooks.auditionStart = [](void *e, int32_t slot, int32_t start, int32_t end, int32_t gainDb, int32_t followEditorLoop) {
        static_cast<OxoDrumsVst3Engine *>(e)->PanelAuditionStart(slot, start, end, gainDb, followEditorLoop != 0);
    };
    hooks.auditionStop = [](void *e) {
        static_cast<OxoDrumsVst3Engine *>(e)->Kernel().queueAuditionStop();
    };
    hooks.setAuditionMonitorKnob = [](void *e, int32_t knob) {
        static_cast<OxoDrumsVst3Engine *>(e)->Kernel().setAuditionMonitorKnob(knob);
    };
    hooks.setBypassIndividualOutputs = [](void *e, int32_t bypass) {
        static_cast<OxoDrumsVst3Engine *>(e)->Kernel().setBypassIndividualOutputs(bypass != 0);
    };
    hooks.resetPitchBend = [](void *e) {
        static_cast<OxoDrumsVst3Engine *>(e)->Kernel().requestPitchBendReset();
    };
    hooks.setInputCaptureConfig = [](void *e, int32_t mode, int32_t gainKnob, int32_t monitorKnob) {
        auto *engine = static_cast<OxoDrumsVst3Engine *>(e);
        auto &k = engine->Kernel();
        engine->SetChromeInputEnabled(mode == OxoDrumsAudioUnitDSPKernel::kInputCaptureModeChrome);
        k.setInputCaptureMode(mode);
        k.setInputCaptureGainKnob(gainKnob);
        k.setInputMonitorKnob(monitorKnob);
    };
    hooks.chromeInputStatus = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->ChromeInputStatus();
    };
    hooks.setChromeInputAllowed = [](void *e, int32_t allowed) {
        (void)e;
        oxo::chromebridge::SetAllowed(allowed != 0);
    };
    hooks.chromeSourceTitle = [](void *e, char *out, int32_t capacity) -> int32_t {
        (void)e;
        return oxo::chromebridge::CopySourceTitle(out, capacity);
    };
    hooks.setCaptureSyncQuantum = [](void *e, int32_t quarterBars) {
        static_cast<OxoDrumsVst3Engine *>(e)->Kernel().setCaptureSyncQuantum(quarterBars);
    };
    hooks.captureSyncState = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().captureSyncState();
    };
    hooks.captureSyncPhase = [](void *e) -> float {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().captureSyncPhase();
    };
    hooks.captureBarPhase = [](void *e) -> float {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().captureBarPhase();
    };
    hooks.captureStart = [](void *e, int32_t slot) {
        static_cast<OxoDrumsVst3Engine *>(e)->PanelCaptureStart(slot);
    };
    hooks.captureStop = [](void *e, int32_t slot) {
        static_cast<OxoDrumsVst3Engine *>(e)->PanelCaptureStop(slot);
    };
    hooks.setMidiInCaptureChannel = [](void *e, int32_t zeroBasedChannelOrMinus1) {
        static_cast<OxoDrumsVst3Engine *>(e)->SetMidiInCaptureChannel(zeroBasedChannelOrMinus1);
    };
    hooks.inputMeterDb = [](void *e) -> float {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().inputMeterDb();
    };
    hooks.voicePlayheadPosition = [](void *e, int32_t voice) -> float {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().voicePlayheadPosition(voice);
    };
    hooks.auditionPlayheadPosition = [](void *e) -> float {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().auditionPlayheadPosition();
    };
    hooks.readAnalyzer = [](void *e, int32_t point, float *dest, int32_t frames) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().readAnalyzer(point, dest, frames);
    };
    hooks.hostSampleRate = [](void *e) -> double {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().hostSampleRate();
    };
    hooks.eqLfoOctaves = [](void *e) -> float {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().eqLfoOctaves();
    };
    hooks.setEditorMidiCaptureRange = [](void *e, int32_t start, int32_t end, int32_t loop) {
        static_cast<OxoDrumsVst3Engine *>(e)->Kernel().setEditorMidiCaptureRange(start, end, loop);
    };
    hooks.slotActivityMask = [](void *e, int32_t word) -> uint64_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().slotActivityMask(word);
    };
    hooks.popMidiCCChangeEvent = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->PanelPopMidiCCChangeEvent();
    };
    hooks.popIncomingMIDIMessage = [](void *e, uint8_t *status, uint8_t *data1, uint8_t *data2) -> int32_t {
        if (status == nullptr || data1 == nullptr || data2 == nullptr) {
            return 0;
        }
        std::uint8_t s = 0;
        std::uint8_t d1 = 0;
        std::uint8_t d2 = 0;
        if (!static_cast<OxoDrumsVst3Engine *>(e)->PopIncomingMIDIMessage(s, d1, d2)) {
            return 0;
        }
        *status = s;
        *data1 = d1;
        *data2 = d2;
        return 1;
    };
    hooks.popIncomingMIDIMessageWithBeat = [](void *e, uint8_t *status, uint8_t *data1,
                                              uint8_t *data2, double *beat) -> int32_t {
        if (status == nullptr || data1 == nullptr || data2 == nullptr || beat == nullptr) {
            return 0;
        }
        std::uint8_t s = 0;
        std::uint8_t d1 = 0;
        std::uint8_t d2 = 0;
        double eventBeat = 0.0;
        if (!static_cast<OxoDrumsVst3Engine *>(e)->PopIncomingMIDIMessage(s, d1, d2, eventBeat)) {
            return 0;
        }
        *status = s;
        *data1 = d1;
        *data2 = d2;
        *beat = eventBeat;
        return 1;
    };
    hooks.lastCCSeen = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().lastCCSeen();
    };
    hooks.controlModulation = [](void *e, int32_t slot, int32_t targetCode) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->PanelControlModulation(slot, targetCode);
    };
    hooks.padControlModulation = [](void *e, int32_t slot, int32_t targetCode) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().controlModulationValue(slot, targetCode);
    };
    hooks.dequeueFinishedCaptureSlotIndex = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->PanelDequeueFinishedCaptureSlotIndex();
    };
    hooks.finishedCaptureFrameCount = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().currentFinishedCaptureFrameCount();
    };
    hooks.finishedCaptureChannelCount = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().currentFinishedCaptureChannelCount();
    };
    hooks.finishedCaptureSampleRate = [](void *e) -> double {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().currentFinishedCaptureSampleRate();
    };
    hooks.copyFinishedCaptureFrames = [](void *e, float *dst, int32_t maxFrames) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().copyCurrentFinishedCaptureFrames(dst, maxFrames);
    };
    hooks.releaseFinishedCapture = [](void *e) {
        static_cast<OxoDrumsVst3Engine *>(e)->Kernel().releaseCurrentFinishedCapture();
    };
    hooks.captureMaxFrames = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().inputCaptureMaxFrames();
    };
    hooks.pushPresetBlob = [](void *e, const uint8_t *bytes, int32_t length) {
        static_cast<OxoDrumsVst3Engine *>(e)->PushPresetBlob(bytes, length);
    };
    hooks.presetBlobSize = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->PresetBlobSize();
    };
    hooks.copyPresetBlob = [](void *e, uint8_t *dst, int32_t capacity) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->CopyPresetBlob(dst, capacity);
    };
    hooks.restoredBlobGeneration = [](void *e) -> uint64_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->RestoredBlobGeneration();
    };
    hooks.setSessionThemeId = [](void *e, const char *id) {
        static_cast<OxoDrumsVst3Engine *>(e)->SetSessionThemeId(id);
    };
    hooks.sessionThemeIdSize = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->SessionThemeIdSize();
    };
    hooks.copySessionThemeId = [](void *e, uint8_t *dst, int32_t capacity) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->CopySessionThemeId(dst, capacity);
    };
    hooks.loadDocument = [](void *e, const uint8_t *bytes, int32_t length, const char *presetFolder) -> int32_t {
        using oxo::drums::DecodeStatus;
        switch (static_cast<OxoDrumsVst3Engine *>(e)->LoadDocument(
            bytes, length, presetFolder != nullptr ? std::string(presetFolder) : std::string())) {
            case DecodeStatus::kSuccess: return 0;
            case DecodeStatus::kUnsupportedVersion: return 1;
            case DecodeStatus::kMalformed: return 2;
            default: return 3;
        }
    };
    hooks.importGeistFile = [](void *e, const char *path) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->ImportGeistFile(path);
    };
    hooks.documentBlobSize = [](void *e, const char *presetFolder, int32_t consolidate) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->DocumentBlobSize(presetFolder, consolidate != 0);
    };
    hooks.exportPresetSize = [](void *e, const uint8_t *bytes, int32_t length, const char *sourceFolder,
                                const char *exportFolder, const char *name) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->ExportPresetSize(bytes, length, sourceFolder, exportFolder, name);
    };
    hooks.setSampleDataFolder = [](void *e, const char *folder) {
        static_cast<OxoDrumsVst3Engine *>(e)->SetSampleDataFolder(folder);
    };
    hooks.repickSampleFactoryFolder = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->RepickSampleFactoryFolder() ? 1 : 0;
    };
    hooks.loadPadSampleFile = [](void *e, int32_t slot, const char *path, int32_t append) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->LoadPadSampleFile(slot, path, append != 0);
    };
    hooks.copyDocumentBlob = [](void *e, uint8_t *dst, int32_t capacity) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->CopyDocumentBlob(dst, capacity);
    };
    hooks.selectedSlot = [](void *e) -> int32_t {
        return (int32_t)static_cast<OxoDrumsVst3Engine *>(e)->SelectedSlot();
    };
    hooks.documentRevision = [](void *e) -> uint64_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->DocumentRevision();
    };
    hooks.documentSummarySize = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->SummarySize();
    };
    hooks.copyDocumentSummary = [](void *e, uint8_t *dst, int32_t capacity) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->CopySummary(dst, capacity);
    };
    hooks.setSelectedPad = [](void *e, int32_t engine, int32_t pad) {
        static_cast<OxoDrumsVst3Engine *>(e)->SetSelectedPad(engine, pad);
    };
    hooks.setSequencerView = [](void *e, double zoom, double center) {
        static_cast<OxoDrumsVst3Engine *>(e)->SetSequencerView(zoom, center);
    };
    hooks.clearPad = [](void *e, int32_t slot) {
        static_cast<OxoDrumsVst3Engine *>(e)->ClearPad(slot);
    };
    hooks.loadPadSample = [](void *e, int32_t slot, const uint8_t *wav, int32_t length, const char *name) {
        static_cast<OxoDrumsVst3Engine *>(e)->LoadPadSample(slot, wav, length, name);
    };
    hooks.addPadSampleLayer = [](void *e, int32_t slot, const uint8_t *wav, int32_t length, const char *name) {
        static_cast<OxoDrumsVst3Engine *>(e)->AddPadSampleLayer(slot, wav, length, name);
    };
    hooks.removePadSampleLayer = [](void *e, int32_t slot, int32_t layer) {
        static_cast<OxoDrumsVst3Engine *>(e)->RemovePadSampleLayer(slot, layer);
    };
    hooks.clearPadSampleLayers = [](void *e, int32_t slot) {
        static_cast<OxoDrumsVst3Engine *>(e)->ClearPadSampleLayers(slot);
    };
    hooks.setPadVisibleLayer = [](void *e, int32_t slot, int32_t layer) {
        static_cast<OxoDrumsVst3Engine *>(e)->SetPadVisibleLayer(slot, layer);
    };
    hooks.previewSample = [](void *e, const uint8_t *wav, int32_t length) {
        static_cast<OxoDrumsVst3Engine *>(e)->PreviewSample(wav, length);
    };
    hooks.swapPads = [](void *e, int32_t a, int32_t b) {
        static_cast<OxoDrumsVst3Engine *>(e)->SwapPads(a, b);
    };
    hooks.copyPad = [](void *e, int32_t from, int32_t to) {
        static_cast<OxoDrumsVst3Engine *>(e)->CopyPad(from, to);
    };
    hooks.initializeDocument = [](void *e) {
        static_cast<OxoDrumsVst3Engine *>(e)->InitializeDocument();
    };
    hooks.documentIsDefault = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->DocumentIsDefault() ? 1 : 0;
    };
    hooks.setPadChokeGroup = [](void *e, int32_t slot, int32_t group) {
        static_cast<OxoDrumsVst3Engine *>(e)->SetPadChokeGroup(slot, group);
    };
    hooks.renamePad = [](void *e, int32_t slot, const char *name) {
        static_cast<OxoDrumsVst3Engine *>(e)->RenamePad(slot, name);
    };
    hooks.renameEngine = [](void *e, int32_t index, const char *name) {
        static_cast<OxoDrumsVst3Engine *>(e)->RenameEngine(index, name);
    };
    hooks.renameKit = [](void *e, int32_t index, const char *name) {
        static_cast<OxoDrumsVst3Engine *>(e)->RenameKit(index, name);
    };
    hooks.renameScene = [](void *e, int32_t scene, const char *name) {
        static_cast<OxoDrumsVst3Engine *>(e)->RenameScene(scene, name);
    };
    hooks.initializeEngine = [](void *e, int32_t index, int32_t scope) {
        static_cast<OxoDrumsVst3Engine *>(e)->InitializeEngine(index, scope);
    };
    hooks.engineDocumentSize = [](void *e, int32_t index, const char *presetFolder, int32_t consolidate,
                                  const char *name) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->EngineDocumentSize(index, presetFolder, consolidate != 0, name);
    };
    hooks.loadTrack = [](void *e, const uint8_t *bytes, int32_t length, const char *presetFolder, int32_t sourceTrack,
                         int32_t targetTrack) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->LoadTrackBytes(bytes, length, presetFolder, sourceTrack, targetTrack);
    };
    hooks.trackListSize = [](void *e, const uint8_t *bytes, int32_t length) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->TrackListSize(bytes, length);
    };
    hooks.padDocumentSize = [](void *e, int32_t slot, const char *presetFolder, int32_t consolidate,
                               const char *name) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->PadDocumentSize(slot, presetFolder, consolidate != 0, name);
    };
    hooks.kitDocumentSize = [](void *e, int32_t engine, const char *presetFolder, int32_t consolidate,
                               const char *name) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->KitDocumentSize(engine, presetFolder, consolidate != 0, name);
    };
    hooks.patternEdit = [](void *e, int32_t engine, int32_t command, int32_t a, int32_t b, int32_t c,
                           int32_t d, int32_t f) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->PatternEdit(engine, command, a, b, c, d, f);
    };
    hooks.patternDocumentSize = [](void *e, int32_t engine) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->PatternDocumentSize(engine);
    };
    hooks.sequencerClipboardSize = [](void *e, int32_t engine, int32_t kind, int32_t pattern, int32_t pad) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->SequencerClipboardSize(engine, kind, pattern, pad);
    };
    hooks.pasteSequencerClipboard = [](void *e, int32_t engine, int32_t kind, int32_t pattern, int32_t pad,
                                       const uint8_t *bytes, int32_t length) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->PasteSequencerClipboard(engine, kind, pattern, pad, bytes, length);
    };
    hooks.playheadStep = [](void *e, int32_t engine) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().playheadStep(engine);
    };
    hooks.historyUndoDepth = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->HistoryUndoDepth();
    };
    hooks.historyPushCount = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->HistoryPushCount();
    };
    hooks.historyCanRedo = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->HistoryCanRedo() ? 1 : 0;
    };
    hooks.historyUndo = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->HistoryUndo() ? 1 : 0;
    };
    hooks.historyRedo = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->HistoryRedo() ? 1 : 0;
    };
    hooks.setPadPlayMode = [](void *e, int32_t mode) {
        static_cast<OxoDrumsVst3Engine *>(e)->Kernel().setPadPlayMode(mode);
    };
    hooks.setLiveStepRecord = [](void *e, int32_t on) {
        static_cast<OxoDrumsVst3Engine *>(e)->Kernel().setLiveStepRecord(on != 0);
    };
    hooks.drainRecordedHits = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->DrainRecordedHits() ? 1 : 0;
    };
    hooks.resolvePendingLaunches = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->ResolvePendingLaunches() ? 1 : 0;
    };
    hooks.launchProgress = [](void *e, int32_t engine) -> double {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().launchProgress(engine);
    };
    hooks.padNoteOn = [](void *e, int32_t slot, int32_t velocity) {
        static_cast<OxoDrumsVst3Engine *>(e)->Kernel().queuePadNoteOn(slot, velocity);
    };
    hooks.padNoteOff = [](void *e, int32_t slot) {
        static_cast<OxoDrumsVst3Engine *>(e)->Kernel().queuePadNoteOff(slot);
    };
    hooks.padStop = [](void *e, int32_t slot) {
        static_cast<OxoDrumsVst3Engine *>(e)->Kernel().queuePadStop(slot);
    };
    hooks.setBlobProvider = [](void *e, void *context,
                               int32_t (*size)(void *),
                               int32_t (*copy)(void *, uint8_t *, int32_t)) {
        static_cast<OxoDrumsVst3Engine *>(e)->SetBlobProvider(context, size, copy);
    };

    // ---- SAMPLE-ERA: sequencer hooks, forwarded to the embedded steps
    // engine. Bodies mirror oxo_steps' MakeEngineHooks with the extra hop.
    hooks.pushConfigBuffer = [](void *e, const int32_t *data, int32_t count) {
        (void)e; (void)data; (void)count;
    };
    hooks.setEnabled = [](void *e, int32_t enabled) {
        (void)e; (void)enabled;
    };
    hooks.forceAllNotesOff = [](void *e) { (void)e; };
    hooks.forceTrackNotesOff = [](void *e, uint32_t mask) { (void)e; (void)mask; };
    hooks.sendImmediateMIDI = [](void *e, uint8_t status, uint8_t data1, uint8_t data2) {
        (void)e; (void)status; (void)data1; (void)data2;
    };
    hooks.currentStepGlobal = [](void *e, int32_t trackIndex) -> int64_t { (void)e; (void)trackIndex; return 0; };
    hooks.currentActiveNotesLow = [](void *e, int32_t trackIndex) -> uint64_t { (void)e; (void)trackIndex; return 0; };
    hooks.currentActiveNotesHigh = [](void *e, int32_t trackIndex) -> uint64_t { (void)e; (void)trackIndex; return 0; };
    hooks.isTransportMoving = [](void *e) -> int32_t { (void)e; return 0; };
    hooks.beatPosition = [](void *e) -> double { (void)e; return 0; };
    hooks.gridAnchorBeat = [](void *e) -> double { (void)e; return 0; };
    hooks.measureProgress = [](void *e) -> double {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().measureProgress();
    };
    hooks.measureLengthBeats = [](void *e) -> double { (void)e; return 4; };
    hooks.scheduleSceneLaunch = [](void *e, const int32_t *data, int32_t count, double targetBeat) {
        (void)e; (void)data; (void)count; (void)targetBeat;
    };
    hooks.setSceneLaunchDocument = [](void *e, const uint8_t *json, int32_t length) {
        (void)e; (void)json; (void)length;
    };
    hooks.popSceneLaunchNotice = [](void *e, double *targetBeat) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->PopSceneLaunchNotice(targetBeat);
    };
    hooks.sendParameterEdit = [](void *e, int32_t slotIndex, int32_t element, int32_t value) {
        auto *engine = static_cast<OxoDrumsVst3Engine *>(e);
        engine->ReportEditorParameterEdit((int)PanelSlot(engine, slotIndex), (int)element, (int)value);
    };
    hooks.syncParameterValue = [](void *e, int32_t slotIndex, int32_t element, int32_t value) {
        auto *engine = static_cast<OxoDrumsVst3Engine *>(e);
        engine->SyncParameterValue((int)PanelSlot(engine, slotIndex), (int)element, (int)value);
    };
    hooks.sendSceneEdit = [](void *e, int32_t sceneIndex) {
        static_cast<OxoDrumsVst3Engine *>(e)->ReportEditorSceneEdit((int)sceneIndex);
    };
    hooks.schedulePatternLaunch = [](void *e, const int32_t *data, int32_t count,
                                     double targetBeat, int32_t trackIndex) {
        (void)e; (void)data; (void)count; (void)targetBeat; (void)trackIndex;
    };
    hooks.cancelPatternLaunch = [](void *e) { (void)e; };
    hooks.setResyncArmed = [](void *e, int32_t armed) { (void)e; (void)armed; };
    hooks.isResyncArmed = [](void *e) -> int32_t {
        return static_cast<OxoDrumsVst3Engine *>(e)->Kernel().resyncArmed() ? 1 : 0;
    };
    hooks.setTrackLimit = [](void *e, int32_t maxTrackCount) { (void)e; (void)maxTrackCount; };
    hooks.setTrackMIDIOutOffsetsMs = [](void *e, const int32_t *offsetsMs, int32_t count) {
        (void)e; (void)offsetsMs; (void)count;
    };
    hooks.requestEditorResize = [](void *e, double width, double height) {
        static_cast<OxoDrumsVst3Engine *>(e)->RequestEditorResize(width, height);
    };

    return hooks;
}

} // namespace vst3
} // namespace oxo
