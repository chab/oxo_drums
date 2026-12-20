//
//  OxoDrumsAudioUnitDSPKernel.hpp
//  OxoDrumsAudioUnit
//

#pragma once

// AudioToolbox/CoreMIDI: real on mac/iOS; on Windows (no such headers - see
// the "Windows VST3 port" section of AGENTS.md) a portable shim supplies
// just the subset this file uses (AUAudioFrameCount/AUEventSampleTime/
// UInt32, and the MIDIUniversalMessage shape handleMIDI2VoiceMessage reads -
// the ONLY part of this shim that is load-bearing, not AU-only dead code:
// OxoDrumsVst3Engine.h calls it from VST3 too). The AU-only methods further
// below (setParameter/getParameter/AudioUnitMIDIProtocol/handleOneEvent/
// handleParameterEvent/handleMIDIEventList) stay Apple-only - never called
// from VST3, so they are excluded rather than shimmed.
#if __has_include(<AudioToolbox/AudioToolbox.h>) && defined(__OBJC__)
#define OXO_HAS_AUDIOTOOLBOX 1
#import <AudioToolbox/AudioToolbox.h>
#import <CoreMIDI/CoreMIDI.h>
// Pins the shim's hand-written MIDI 2.0 UMP constants (OxoPortableAppleAudioTypes.hpp)
// to Apple's real values, permanently and toolchain-free (this branch always
// compiles on mac/iOS CI) — a silent drift here would mistune every note/CC/
// pitch-bend dispatched through handleMIDI2VoiceMessage on Windows only,
// which nothing on this platform would ever catch.
static_assert(kMIDIMessageTypeChannelVoice2 == 0x4, "OxoPortableAppleAudioTypes.hpp is out of sync with CoreMIDI");
static_assert(kMIDICVStatusNoteOff == 0x8, "OxoPortableAppleAudioTypes.hpp is out of sync with CoreMIDI");
static_assert(kMIDICVStatusNoteOn == 0x9, "OxoPortableAppleAudioTypes.hpp is out of sync with CoreMIDI");
static_assert(kMIDICVStatusControlChange == 0xB, "OxoPortableAppleAudioTypes.hpp is out of sync with CoreMIDI");
static_assert(kMIDICVStatusPitchBend == 0xE, "OxoPortableAppleAudioTypes.hpp is out of sync with CoreMIDI");
#else
#define OXO_HAS_AUDIOTOOLBOX 0
#include "OxoPortableAppleAudioTypes.hpp"
#endif
#include <algorithm>
#include <atomic>
#include <limits>
#include <cstdint>
#include <cmath>
#include <vector>
#include <span>

#include "../../DrumsCore/DrumsAutoParams.hpp"
#include "../../DrumsCore/DrumsDocument.hpp"
#include "../../DrumsCore/DrumsPlayEngine.hpp"
#include "../../DrumsCore/MasterOutput.hpp"
#include "../../DrumsCore/PadPlayMode.hpp"
#include "../../EngineCore/EngineCore.hpp"
#include "OxoDrumsAudioUnitParameterAddresses.h"

// Swift C++ interop drops any method returning a pointer as a possible
// "interior pointer" once the class transitively owns a container (the engine's
// per-block scratch vectors do), which silently hid transportMovingSlot() from
// Swift. The pointers we hand out point into HEAP BOXES that outlive the kernel
// and never move, so the annotation is accurate — and mandatory, or the render
// block loses the transport slot. Guarded: the VST3 build and the test runners
// compile this header with no Swift toolchain in sight.
#if __has_include(<swift/bridging>)
#import <swift/bridging>
#else
#define SWIFT_RETURNS_INDEPENDENT_VALUE
#endif

// Host musical time, written by the AU render block / VST3 Process once per
// HOST buffer (before the buffer is split into event segments), read by
// process(). Top-level plain struct so Swift sees its fields through the
// pointer. `newBuffer` = 1 marks a fresh host buffer; the kernel clears it and
// resets its segment cursor. `valid` = 0 whenever the transport is stopped or
// the host gives no tempo / beat (INPUT SYNC then behaves like INPUT ON).
// Beats are quarter notes, `tempo` is BPM. `barStartBeat` = beat of the last
// bar start (0 when the host does not say). `fxTempo` = the host tempo
// whenever the host reports one, moving or not, KEPT when it stops reporting
// (0 = never reported): DELAY SYNC's tempo, so a stop / start never moves
// the delay time.
struct OxoHostMusicalTime {
    int32_t newBuffer = 0;
    int32_t valid = 0;
    double beat = 0.0;
    double tempo = 0.0;
    double fxTempo = 0.0;
    double barBeats = 4.0;
    double barStartBeat = 0.0;
};

/*
 OxoDrumsAudioUnitDSPKernel
 As a non-ObjC class, this is safe to use from render thread.
 */
class OxoDrumsAudioUnitDSPKernel {
public:
    // The instrument (sampler + pad sequencers). RENDER THREAD ONLY for
    // anything that mutates it; the adapters reach it through their own
    // mailboxes (pattern configs, launches) and read-only runtime polls.
    oxo::drums::DrumsPlayEngine &play() { return *mPlay; }
    const oxo::drums::DrumsPlayEngine &play() const { return *mPlay; }

    void initialize(int channelCount, double inSampleRate) {
        mSampleRate = inSampleRate;
        mPlay->SetHostSampleRate(inSampleRate);
        mSlotPreviewMailbox->readIndex.store(0, std::memory_order_release);
        mSlotPreviewMailbox->writeIndex.store(0, std::memory_order_release);
        delete mMailbox->pendingAudition.exchange(nullptr, std::memory_order_acq_rel);
        delete mMailbox->retiredAudition.exchange(nullptr, std::memory_order_acq_rel);
        mInputCaptureMailbox->readIndex.store(0, std::memory_order_release);
        mInputCaptureMailbox->writeIndex.store(0, std::memory_order_release);
        delete mMailbox->pendingRecordedCapture.exchange(nullptr, std::memory_order_acq_rel);
        delete mMailbox->retiredRecordedCapture.exchange(nullptr, std::memory_order_acq_rel);
        if (mReadableFinishedCapture != nullptr) {
            delete mReadableFinishedCapture;
            mReadableFinishedCapture = nullptr;
        }
        mCaptureActive = false;
        mCaptureSlotIndex = -1;
        mCaptureSamples->clear();
        clearCaptureSync();
        mHostMusicalTime->newBuffer = 0;
        mHostMusicalTime->valid = 0;
        mHostBufferCursor = 0;
        mInputRuntimeState->meterDb.store(-96.0f, std::memory_order_release);
        mIncomingMIDICaptureRuntime->channel.store(-1, std::memory_order_release);
        mIncomingMIDICaptureRuntime->cutRequest.store(0, std::memory_order_release);
        mIncomingMIDICaptureCutSeen = 0;
        mEditorMidiCaptureRuntime->range.store(-1, std::memory_order_release);
        mEditorMidiCaptureRuntime->loop.store(0, std::memory_order_release);
        mEditorMidiCaptureRuntime->playhead.store(-1.0f, std::memory_order_release);
        mEditorCaptureNote = -1;
        mAuditionFollowsEditorLoop = false;
        mPadPlayNote = PadPlayNote();
        mPadPlayKeys[0] = mPadPlayKeys[1] = 0;
        mHeldTableCaptureChannel = -1;
        std::fill_n(mHostHeldNoteChannels, 128, (uint16_t)0);
        for (int w = 0; w < oxo::sampler::SlotMask::kWordCount; ++w) {
            mSlotActivityRuntime->heldMask[w].store(0, std::memory_order_release);
            mSlotActivityRuntime->latchMask[w].store(0, std::memory_order_release);
        }
        mMidiCCChangeMailbox->readIndex.store(0, std::memory_order_release);
        mMidiCCChangeMailbox->writeIndex.store(0, std::memory_order_release);
        mAutomationEchoMailbox->readIndex.store(0, std::memory_order_release);
        mAutomationEchoMailbox->writeIndex.store(0, std::memory_order_release);
        mPendingEchoes->Clear();
        mDrumsEchoMailbox->readIndex.store(0, std::memory_order_release);
        mDrumsEchoMailbox->writeIndex.store(0, std::memory_order_release);
        mPendingDrumsEchoes->Clear();
        mSceneLaunchMailbox->readIndex.store(0, std::memory_order_release);
        mSceneLaunchMailbox->writeIndex.store(0, std::memory_order_release);
        std::fill_n(mLastCC7, 128, (uint8_t)0);
        mTransportState->moving = 0;
        mTransportState->wasMoving = 0;
        // Only once: a re-allocation (host restart) must not wipe the slot
        // regions that LoadSlotSample derived from published samples.
        if (!mConfigInitialized) {
            mConfigInitialized = true;
            // The Drums defaults: SINGLE (pad) mode, engines A..D on MIDI
            // channels 1..4, pad keys from 36 (DefaultPadKey).
            mEngine.SetConfig(oxo::drums::BuildEngineConfig(oxo::drums::MakeDefaultPreset()));
        }
    }
    
    void deInitialize() {
        mPlay->ResetRuntime();
        mSlotPreviewMailbox->readIndex.store(0, std::memory_order_release);
        mSlotPreviewMailbox->writeIndex.store(0, std::memory_order_release);
        mInputCaptureMailbox->readIndex.store(0, std::memory_order_release);
        mInputCaptureMailbox->writeIndex.store(0, std::memory_order_release);
        for (int w = 0; w < oxo::sampler::SlotMask::kWordCount; ++w) {
            mSlotActivityRuntime->heldMask[w].store(0, std::memory_order_release);
            mSlotActivityRuntime->latchMask[w].store(0, std::memory_order_release);
        }
        mCaptureActive = false;
        mCaptureSlotIndex = -1;
        mCaptureSamples->clear();
        // Render is stopped: safe to reclaim RETIRED boxes (consumed and
        // replaced) and transient requests (audition, capture). PENDING
        // samples / config / MIDI map stay ALIVE: they are published state
        // the render thread has not consumed yet — a VST3 host restores the
        // session (headless apply publishes them) and only THEN cycles
        // setActive(false/true) while wiring the plugin; reclaiming them
        // here left every slot silent until the editor re-pushed.
        for (int slot = 0; slot < oxo::sampler::kSlotCount; ++slot) {
            for (int layer = 0; layer < oxo::sampler::kMaxSampleLayers; ++layer) {
                delete mMailbox->retired[slot][layer].exchange(nullptr, std::memory_order_acq_rel);
            }
        }
        for (int e = 0; e < oxo::sampler::kEngineCount; ++e) {
            delete mSequencerMailbox->retired[e].exchange(nullptr, std::memory_order_acq_rel);
        }
        delete mMailbox->retiredConfig.exchange(nullptr, std::memory_order_acq_rel);
        delete mMailbox->retiredMidiMap.exchange(nullptr, std::memory_order_acq_rel);
        delete mMailbox->pendingAudition.exchange(nullptr, std::memory_order_acq_rel);
        delete mMailbox->retiredAudition.exchange(nullptr, std::memory_order_acq_rel);
        delete mMailbox->pendingRecordedCapture.exchange(nullptr, std::memory_order_acq_rel);
        delete mMailbox->retiredRecordedCapture.exchange(nullptr, std::memory_order_acq_rel);
        if (mReadableFinishedCapture != nullptr) {
            delete mReadableFinishedCapture;
            mReadableFinishedCapture = nullptr;
        }
    }
    
    // MARK: - Sample loading (main thread)
    // Copies the audio into a heap box and publishes it; the render thread
    // swaps it in at the next process() and retires the previous box, which
    // the NEXT load reclaims (at most one uncollected box per slot).
    // `layer` = the ROUND-ROBIN layer (0 = the pad's sample as before).
    // `inPlace` = the audio editor's edit: same format = swapped under the
    // playing voices / audition (ReplaceSlotSampleAudio), no cut.
    bool loadSlotSample(int32_t slotIndex, const float* samples, int32_t length, double sampleRate,
                        int32_t channels = 1, int32_t layer = 0, bool inPlace = false) {
        if (slotIndex < 0 || slotIndex >= oxo::sampler::kSlotCount) return false;
        if (layer < 0 || layer >= oxo::sampler::kMaxSampleLayers) return false;
        if (samples == nullptr || length <= 0 || sampleRate <= 0.0) return false;
        const int ch = channels >= 2 ? 2 : 1;
        auto *box = new SlotSampleBox();
        box->samples.assign(samples, samples + length);
        box->sampleRate = sampleRate;
        box->channels = ch;
        box->interpolation = oxo::sampler::kInterpHermite;
        // Replacing a still-pending FULL load keeps its full-load semantics
        // (only this thread frees boxes, so the peeked one is alive).
        const SlotSampleBox *queued = mMailbox->pending[slotIndex][layer].load(std::memory_order_acquire);
        box->inPlace = inPlace && (queued == nullptr || queued->inPlace);
        // A still-pending box was never seen by the render thread.
        delete mMailbox->pending[slotIndex][layer].exchange(box, std::memory_order_acq_rel);
        delete mMailbox->retired[slotIndex][layer].exchange(nullptr, std::memory_order_acq_rel);
        return true;
    }
    
    // An EMPTY box: the render thread's LoadSlotSample then drops the pad's
    // audio (voices killed, region zeroed) — a preset whose pad is empty.
    // For a layer > 0: that layer leaves the round-robin set.
    bool clearSlotSample(int32_t slotIndex, int32_t layer = 0) {
        if (slotIndex < 0 || slotIndex >= oxo::sampler::kSlotCount) return false;
        if (layer < 0 || layer >= oxo::sampler::kMaxSampleLayers) return false;
        auto *box = new SlotSampleBox();
        delete mMailbox->pending[slotIndex][layer].exchange(box, std::memory_order_acq_rel);
        delete mMailbox->retired[slotIndex][layer].exchange(nullptr, std::memory_order_acq_rel);
        return true;
    }

    // The browser's PREVIEW sample (OXO DRUMS): a load-free audition source,
    // same box discipline as a pad's sample, one extra mailbox pair. Start it
    // with queueAuditionStart(kPreviewSlot, ...).
    bool loadPreviewSample(const float* samples, int32_t length, double sampleRate, int32_t channels = 1) {
        if (samples == nullptr || length <= 0 || sampleRate <= 0.0) return false;
        auto *box = new SlotSampleBox();
        box->samples.assign(samples, samples + length);
        box->sampleRate = sampleRate;
        box->channels = channels >= 2 ? 2 : 1;
        box->interpolation = oxo::sampler::kInterpHermite;
        delete mMailbox->pendingPreview.exchange(box, std::memory_order_acq_rel);
        delete mMailbox->retiredPreview.exchange(nullptr, std::memory_order_acq_rel);
        return true;
    }

    // MARK: - Pad sequencers (main thread -> render thread)
    // One pattern box per ENGINE, same pending / retired discipline as the
    // samples: SetConfig (an edit of the playing pattern) or ArmLaunch (a
    // pattern switch quantized to `gridBeats`, 0 = next block). Enabled flag
    // + resync are plain atomics consumed every process().
    bool applyPatternSnapshot(int32_t engine, const oxo::engine::ConfigSnapshot &snapshot) {
        return publishPattern(engine, snapshot, false, 0.0);
    }

    bool armPatternLaunch(int32_t engine, const oxo::engine::ConfigSnapshot &snapshot, double gridBeats) {
        return publishPattern(engine, snapshot, true, gridBeats);
    }

    void setSequencerEnabled(bool enabled) {
        mSequencerRuntime->enabled.store(enabled ? 1 : 0, std::memory_order_release);
    }

    bool sequencerEnabled() const {
        return mSequencerRuntime->enabled.load(std::memory_order_relaxed) != 0;
    }

    void armResync() {
        mSequencerRuntime->resyncRequest.fetch_add(1, std::memory_order_release);
    }

    // A whole preset loaded: resync, but only if the transport is playing
    // when the render thread sees it (stopped = the next start anchors step
    // 1 anyway; a resync left armed would re-anchor one bar later).
    void armResyncIfPlaying() {
        mSequencerRuntime->resyncIfPlayingRequest.fetch_add(1, std::memory_order_release);
    }

    // UI: a resync is armed (engine A's sequencer, they are armed together)
    // and the transport's position inside the current bar (0..1, 0 when
    // stopped) — the RESYNC button's progress fill.
    bool resyncArmed() const {
        // A request the render thread has not consumed yet counts as armed
        // (no false flicker right after the press).
        return mSequencerRuntime->resyncArmed.load(std::memory_order_relaxed) != 0
            || mSequencerRuntime->resyncRequest.load(std::memory_order_relaxed)
                != mSequencerRuntime->resyncSeen.load(std::memory_order_relaxed);
    }

    double measureProgress() const {
        return mSequencerRuntime->measureProgress.load(std::memory_order_relaxed);
    }

    // UI playhead: the engine's MONOTONIC step counter (`PadSequencer::
    // PlayheadGlobalStep`, anchor-relative, may run negative), the UI maps
    // it onto every lane's own length / the pattern direction (polymetric
    // playheads). `kPlayheadStopped` when stopped.
    // Launch outcome counters (PadSequencer::LaunchesApplied / Cancelled),
    // published after every render: the document resolves its PENDING
    // pattern switch against them.
    uint32_t launchesApplied(int32_t engine) const {
        if (engine < 0 || engine >= oxo::sampler::kEngineCount) return 0;
        return mSequencerRuntime->launchesApplied[engine].load(std::memory_order_acquire);
    }
    uint32_t launchesCancelled(int32_t engine) const {
        if (engine < 0 || engine >= oxo::sampler::kEngineCount) return 0;
        return mSequencerRuntime->launchesCancelled[engine].load(std::memory_order_acquire);
    }
    // Drops an armed launch (a document load / undo replacing the pattern).
    void cancelPatternLaunch(int32_t engine) {
        if (engine < 0 || engine >= oxo::sampler::kEngineCount) return;
        mSequencerRuntime->cancelLaunchRequest[engine].fetch_add(1, std::memory_order_release);
    }

    // The pattern button's launch fill: 0..1 while a quantized pattern
    // switch waits for its boundary, -1 otherwise.
    double launchProgress(int32_t engine) const {
        if (engine < 0 || engine >= oxo::sampler::kEngineCount) return -1.0;
        return mSequencerRuntime->launchProgress[engine].load(std::memory_order_relaxed);
    }

    static constexpr int32_t kPlayheadStopped = std::numeric_limits<int32_t>::min();
    int32_t playheadStep(int32_t engine) const {
        if (engine < 0 || engine >= oxo::sampler::kEngineCount) return kPlayheadStopped;
        const int64_t step = mSequencerRuntime->playhead[engine].load(std::memory_order_relaxed);
        if (step == oxo::drums::PadSequencer::kNoPlayhead) return kPlayheadStopped;
        return (int32_t)step;
    }

    // OXO DRUMS: the slot the Oxo Simple panel edits (the SELECTED pad). The
    // render thread points everything Simple hard-wired to "slot 0" at it:
    // voice playheads, the analyzer tap, the editor's MIDI capture, the
    // MIDI-learned CCs (`ApplyMappedCC` target) and the `record` CC's take.
    // `layer` = the ROUND-ROBIN layer the panel shows (its waveform): voice
    // playheads are filtered to it and a capture lands on it. With
    // `resetRoundRobin` the pad's next trigger plays that layer too (the user
    // picked it in the layer menu: the pad plays what the waveform shows).
    void setUiSlot(int32_t slotIndex, int32_t layer = 0, bool resetRoundRobin = false) {
        const int slot = oxo::sampler::ClampInt((int)slotIndex, 0, oxo::sampler::kSlotCount - 1);
        const int clampedLayer = oxo::sampler::ClampInt((int)layer, 0, oxo::sampler::kMaxSampleLayers - 1);
        mUiSlotRuntime->layer.store(clampedLayer, std::memory_order_release);
        mUiSlotRuntime->slot.store(slot, std::memory_order_release);
        if (resetRoundRobin) {
            mUiSlotRuntime->nextLayerRequest.store((slot << 8) | clampedLayer | (1 << 16), std::memory_order_release);
        }
    }

    // OXO DRUMS mixer: while a TRACK EQ is open, the analyzer tap and the
    // EQ LFO readback follow that engine's track bus instead of the UI slot;
    // kEngineCount + e = engine e's DELAY FEEDBACK EQ (-1 = the slot again).
    // Session state, set by the editor.
    void setAnalyzerTrack(int32_t engine) {
        const int value = engine >= 0 && engine < 2 * oxo::sampler::kEngineCount ? (int)engine : -1;
        mUiSlotRuntime->analyzerTrack.store(value, std::memory_order_release);
    }
    int32_t analyzerTrack() const { return mUiSlotRuntime->analyzerTrack.load(std::memory_order_relaxed); }

    int32_t uiSlot() const { return mUiSlotRuntime->slot.load(std::memory_order_relaxed); }
    int32_t uiLayer() const { return mUiSlotRuntime->layer.load(std::memory_order_relaxed); }

    // PAD PLAY MODE (oxo::drums::PadPlayMode, the pads bar's toggle; session
    // state, the editor pushes it): host keys on the selected pad's track
    // channel play the SELECTED pad CHROMATICALLY (note 60 = the pad as
    // tuned), one note at a time. Live REC records the note into the take's
    // PITCH + OCTAVE lanes.
    void setPadPlayMode(int32_t mode) {
        mUiSlotRuntime->padPlayMode.store(oxo::drums::ClampPadPlayMode((int)mode), std::memory_order_release);
    }
    int32_t padPlayMode() const { return mUiSlotRuntime->padPlayMode.load(std::memory_order_relaxed); }

    // Pads panel: a pad tap at `velocity` (1..127) / its release, by slot.
    bool queuePadNoteOn(int32_t slotIndex, int32_t velocity) {
        return enqueueSlotPreviewEvent(slotIndex, oxo::sampler::ClampInt((int)velocity, 1, 127), true, true);
    }
    bool queuePadNoteOff(int32_t slotIndex) {
        return enqueueSlotPreviewEvent(slotIndex, 0, false, true);
    }
    // Pad menu "Stop playing" (SamplerEngine::StopPad).
    bool queuePadStop(int32_t slotIndex) {
        return enqueueSlotPreviewEvent(slotIndex, 0, false, true, true);
    }

    // MARK: - Config push (main thread)
    // Flat int32 buffer (layout in EngineCore/ConfigBuffer.hpp), same mailbox
    // discipline as samples. Consumed AFTER pending samples so a load+config
    // posted together ends with the config's trim values.
    bool applyConfig(const int32_t* values, int32_t count) {
        if (values == nullptr || count != oxo::sampler::kConfigBufferCount) return false;
        auto *box = new ConfigBox();
        box->values.assign(values, values + count);
        delete mMailbox->pendingConfig.exchange(box, std::memory_order_acq_rel);
        delete mMailbox->retiredConfig.exchange(nullptr, std::memory_order_acq_rel);
        return true;
    }

    // MARK: - MIDI-learn CC mappings (main thread)
    // Flat buffer: one CC number per MidiMapElement (0 = unassigned), same
    // mailbox discipline as the config. The mapping is plugin-global and
    // persisted app-side (app-group defaults), NOT part of the preset.
    bool applyMidiMappings(const int32_t* values, int32_t count) {
        if (values == nullptr || count != oxo::sampler::kMidiMapElementCount) return false;
        auto *box = new MidiMapBox();
        std::copy_n(values, (size_t)count, box->cc);
        delete mMailbox->pendingMidiMap.exchange(box, std::memory_order_acq_rel);
        delete mMailbox->retiredMidiMap.exchange(nullptr, std::memory_order_acq_rel);
        return true;
    }

    // MARK: - Voice tuning (main thread)
    // Flat int32 buffer (layout in EngineCore/VoiceTuning.hpp): per-voice
    // analog trims + AMOUNT. Per-user setting like the MIDI map, NOT part of
    // the preset. Plain atomics, no mailbox: a torn read across two knobs is
    // harmless (both land within a block) and the render thread copies the
    // table into the engine only when the generation moved.
    bool applyVoiceTuning(const int32_t* values, int32_t count) {
        if (values == nullptr || count != oxo::sampler::kVoiceTuningBufferCount) return false;
        for (int i = 0; i < count; ++i) {
            mVoiceTuningRuntime->values[i].store(values[i], std::memory_order_relaxed);
        }
        mVoiceTuningRuntime->generation.fetch_add(1, std::memory_order_release);
        return true;
    }

    // MARK: - LIVE STEP RECORD (render thread -> main thread)
    // While on, every pad HIT (a host note routed to the pad, a pad-grid
    // press) is stamped with its beat, snapped to the NEAREST step of its
    // engine's grid (PadSequencer::QuantizeBeat) and handed to the main
    // thread as a RecordedHit once the transport rendered PAST the
    // boundary (a step written before its boundary would sound right after
    // the live hit). Hits snapped backwards go out at once; a stop flushes
    // the held ones. The document writes the GATE note. NOTE LENGTH: a hit
    // stays RECORDING until its note-off (host key / pad release): while
    // held it GROWS (a length update each time the rounded length moves),
    // the release sets the final length (rounded to the nearest step, 1..kStepCount;
    // the document clamps it to the row). A stop or REC off keeps the last
    // length.
    void setLiveStepRecord(bool on) {
        mLiveRecordRuntime->enabled.store(on ? 1 : 0, std::memory_order_release);
    }
    bool liveStepRecord() const { return mLiveRecordRuntime->enabled.load(std::memory_order_acquire) != 0; }

    struct RecordedHit {
        int32_t engine = 0;
        int32_t pad = 0;
        int64_t globalStep = 0;
        int32_t length = 0; // 0 = a new note (1 step), else the length of the note at globalStep
        // PAD PLAY MODE take: what the key played (kPadPlayOff = a plain hit).
        // CHROMATIC: semitones from 60.
        int32_t playMode = 0;
        int32_t playValue = 0;
    };

    // Main thread: the next recorded hit, false when the queue is empty.
    bool popRecordedHit(RecordedHit &out) {
        const uint32_t read = mLiveRecordRuntime->readIndex.load(std::memory_order_relaxed);
        const uint32_t write = mLiveRecordRuntime->writeIndex.load(std::memory_order_acquire);
        if (read == write) return false;
        out = mLiveRecordRuntime->hits[read];
        mLiveRecordRuntime->readIndex.store((read + 1u) % LiveRecordRuntime::capacity, std::memory_order_release);
        return true;
    }

    // MARK: - Mapped CC changes (render thread -> main thread)
    // The engine applies mapped CCs itself (works with the UI closed); the
    // UI drains these to keep the model in sync. Encoded event: -1 = none,
    // else ((slot * 64 + element) << 12) | (value + 2048).
    int32_t popMidiCCChangeEvent() {
        const uint32_t read = mMidiCCChangeMailbox->readIndex.load(std::memory_order_relaxed);
        const uint32_t write = mMidiCCChangeMailbox->writeIndex.load(std::memory_order_acquire);
        if (read == write) return -1;

        const int32_t encoded = mMidiCCChangeMailbox->events[read];
        const uint32_t nextRead = (read + 1u) % MidiCCChangeMailbox::capacity;
        mMidiCCChangeMailbox->readIndex.store(nextRead, std::memory_order_release);
        return encoded;
    }

    // MARK: - Element edits for the DOCUMENT (render thread -> non-audio thread)
    // Every slot / pad-send value the kernel wrote on its own (mapped CC,
    // host automation, their re-asserts): the LATEST value per (slot,
    // element) + a dirty bit, so nothing is lost when nobody drains for a
    // while (editor closed: the change mailbox above fills up and drops). The
    // document engine pulls them into the document (OxoDrumsDocumentEngine::
    // SyncKernelEdits). Calls `visit(slot, element, value)` per dirty entry;
    // any thread but the render one.
    template <typename Visit>
    void drainElementEdits(Visit &&visit) {
        for (int slot = 0; slot < oxo::sampler::kSlotCount; ++slot) {
            const uint64_t bits = mElementEdits->dirty[slot].exchange(0, std::memory_order_acquire);
            for (int element = 0; bits != 0 && element < oxo::sampler::kMidiMapElementCount; ++element) {
                if ((bits & (1ull << element)) == 0) continue;
                visit(slot, element, (int)mElementEdits->value[slot][element].load(std::memory_order_relaxed));
            }
        }
    }

    // MARK: - Host automation (VST3 element parameters, render thread)
    // Same destination as a mapped CC — one slot field, or the pad's kit send —
    // with two differences:
    // the parameter NAMES the slot (no channel routing) and the value is the
    // element's NATIVE one, so automating START/END/LOOP keeps all 1000 steps.
    // Mirrored to the UI/document through the same change mailbox, and recorded
    // for the post-config-push re-assert (see consumePendingConfig).
    void applyAutomationElementValue(int slotIndex, int element, int value) {
        if (slotIndex < 0 || slotIndex >= oxo::sampler::kSlotCount) return;
        if (element < 0 || element >= oxo::sampler::kMidiMapElementCount) return;
        if (oxo::sampler::IsAbsoluteMidiMapElement(element)) return;
        const oxo::sampler::MidiMapRange range = oxo::sampler::RangeForMidiMapElement(element);
        value = oxo::sampler::ClampInt(value, range.lo, range.hi);
        oxo::sampler::SlotConfig &slot = mEngine.MutableConfig().slots[slotIndex];
        // Derived elements (trim markers, POSITION) are PERMILLE views of a
        // trim held in frames, so the round trip is lossy: the host echoes
        // every editor edit back here as a parameter change, and writing the
        // permille would snap the exact frame the user just dragged onto the
        // 1/1000 grid (visible as the marker jumping mid-drag). A value equal
        // to the slot's own readback is that echo — nothing to do.
        if (oxo::sampler::IsDerivedMidiMapElement(element)
            && oxo::sampler::ReadDerivedMidiMapElement(slot, element) == value) {
            return;
        }
        // The echo of a value the editor itself sent the host (announced via
        // expectAutomationEcho): not automation, and possibly STALE — see
        // MidiMapPendingEchoes.
        drainAutomationEchoAnnouncements();
        if (mPendingEchoes->Consume(slotIndex, element, value)) return;
        // A value the field already holds is nothing to record either:
        // "recent automation" re-asserts over the next config push.
        if (!oxo::sampler::WriteConfigFieldForMidiMapElement(mEngine.MutableConfig(), slotIndex, element, value)) {
            return;
        }
        mRecentAutomation->Record(slotIndex, element, value, mRenderSampleTime);
        enqueueMidiCCChangeEventFromRender({slotIndex, element, value});
    }

    // UI thread: the editor is about to performEdit this value; the host will
    // hand it back through applyAutomationElementValue. Same packing as the
    // change mailbox. Dropped when full (the render thread drains it every
    // parameter change; 64 edits between two blocks do not happen).
    void expectAutomationEcho(int slotIndex, int element, int value) {
        if (slotIndex < 0 || slotIndex >= oxo::sampler::kSlotCount) return;
        if (element < 0 || element >= oxo::sampler::kMidiMapElementCount) return;
        const uint32_t write = mAutomationEchoMailbox->writeIndex.load(std::memory_order_relaxed);
        const uint32_t nextWrite = (write + 1u) % AutomationEchoMailbox::capacity;
        const uint32_t read = mAutomationEchoMailbox->readIndex.load(std::memory_order_acquire);
        if (nextWrite == read) return;
        const int32_t key = (int32_t)(slotIndex * 64 + element);
        mAutomationEchoMailbox->events[write] = (key << 12) | ((value + 2048) & 0xFFF);
        mAutomationEchoMailbox->writeIndex.store(nextWrite, std::memory_order_release);
    }

    // Render thread: move the announced values into the per-element pending
    // lists applyAutomationElementValue matches against.
    void drainAutomationEchoAnnouncements() {
        uint32_t read = mAutomationEchoMailbox->readIndex.load(std::memory_order_relaxed);
        const uint32_t write = mAutomationEchoMailbox->writeIndex.load(std::memory_order_acquire);
        while (read != write) {
            const int32_t encoded = mAutomationEchoMailbox->events[read];
            const int key = (int)(encoded >> 12);
            mPendingEchoes->Push(key / 64, key % 64, (int)(encoded & 0xFFF) - 2048);
            read = (read + 1u) % AutomationEchoMailbox::capacity;
        }
        mAutomationEchoMailbox->readIndex.store(read, std::memory_order_release);
    }

    template <typename Visit>
    void drainDrumsEdits(Visit &&visit) {
        for (int word = 0; word < oxo::drums::kDrumsAutoDirtyWordCount; ++word) {
            const uint64_t bits = mDrumsEdits->dirty[word].exchange(0, std::memory_order_acquire);
            for (int bit = 0; bits != 0 && bit < 64; ++bit) {
                if ((bits & (1ull << bit)) == 0) continue;
                const int index = word * 64 + bit;
                if (!oxo::drums::IsActiveDrumsAutoParam(index)) continue;
                visit(index, (int)mDrumsEdits->value[index].load(std::memory_order_relaxed));
            }
        }
    }

    bool hasDirtySequencerAutomation() const {
        constexpr uint64_t kMask =
            (1ull << oxo::drums::kDrumsAutoScene)
            | (1ull << oxo::drums::DrumsAutoTrackIndex(0, oxo::drums::kDrumsTrackFieldPattern))
            | (1ull << oxo::drums::DrumsAutoTrackIndex(1, oxo::drums::kDrumsTrackFieldPattern))
            | (1ull << oxo::drums::DrumsAutoTrackIndex(2, oxo::drums::kDrumsTrackFieldPattern))
            | (1ull << oxo::drums::DrumsAutoTrackIndex(3, oxo::drums::kDrumsTrackFieldPattern));
        return (mDrumsEdits->dirty[0].load(std::memory_order_acquire) & kMask) != 0;
    }

    void setCurrentScene(int scene) {
        mDrumsEdits->currentScene.store(
            oxo::sampler::ClampInt(scene, 0, oxo::drums::kSceneCount - 1), std::memory_order_relaxed);
    }

    void setCurrentPattern(int engine, int pattern) {
        if (engine < 0 || engine >= oxo::sampler::kEngineCount) return;
        mDrumsEdits->currentPattern[engine].store(
            oxo::sampler::ClampInt(pattern, 0, oxo::drums::kPatternsPerEngine - 1), std::memory_order_relaxed);
    }

    void applyDrumsAutomationValue(int index, int value) {
        if (!oxo::drums::IsActiveDrumsAutoParam(index)) return;
        value = oxo::drums::ClampDrumsAutoParam(index, value);
        drainDrumsAutomationEchoAnnouncements();
        if (mPendingDrumsEchoes->Consume(index, value)) return;
        if (index == oxo::drums::kDrumsAutoSwing) {
            if (mPlay->Sequencer(0).Config().swingPercent == value) return;
            for (int e = 0; e < oxo::sampler::kEngineCount; ++e) mPlay->Sequencer(e).SetSwingPercent(value);
            mRecentDrumsAutomation->Record(index, value, mRenderSampleTime);
            recordDrumsEditFromRender(index, value);
            return;
        }
        if (oxo::drums::IsDrumsAutoEngineConfigParam(index)) {
            if (!oxo::drums::WriteDrumsAutoParamToEngineConfig(mEngine.MutableConfig(), index, value)) return;
            if (oxo::drums::IsDrumsAutoTrackParam(index)
                && oxo::drums::DrumsAutoTrackField(index) == oxo::drums::kDrumsTrackFieldLevel) {
                mEngine.RefreshEngineLevelGain(oxo::drums::DrumsAutoTrackEngine(index));
            }
            mRecentDrumsAutomation->Record(index, value, mRenderSampleTime);
            recordDrumsEditFromRender(index, value);
            return;
        }
        if (index == oxo::drums::kDrumsAutoScene) {
            if (mDrumsEdits->currentScene.load(std::memory_order_relaxed) == value) return;
            mDrumsEdits->currentScene.store(value, std::memory_order_relaxed);
            recordDrumsEditFromRender(index, value);
            return;
        }
        if (oxo::drums::IsDrumsAutoTrackParam(index)
            && oxo::drums::DrumsAutoTrackField(index) == oxo::drums::kDrumsTrackFieldPattern) {
            const int engine = oxo::drums::DrumsAutoTrackEngine(index);
            if (mDrumsEdits->currentPattern[engine].load(std::memory_order_relaxed) == value) return;
            mDrumsEdits->currentPattern[engine].store(value, std::memory_order_relaxed);
            recordDrumsEditFromRender(index, value);
        }
    }

    void expectDrumsAutomationEcho(int index, int value) {
        if (!oxo::drums::IsActiveDrumsAutoParam(index)) return;
        const uint32_t write = mDrumsEchoMailbox->writeIndex.load(std::memory_order_relaxed);
        const uint32_t nextWrite = (write + 1u) % DrumsAutomationEchoMailbox::capacity;
        const uint32_t read = mDrumsEchoMailbox->readIndex.load(std::memory_order_acquire);
        if (nextWrite == read) return;
        mDrumsEchoMailbox->events[write] = {(int32_t)index, (int32_t)value};
        mDrumsEchoMailbox->writeIndex.store(nextWrite, std::memory_order_release);
    }

    void drainDrumsAutomationEchoAnnouncements() {
        uint32_t read = mDrumsEchoMailbox->readIndex.load(std::memory_order_relaxed);
        const uint32_t write = mDrumsEchoMailbox->writeIndex.load(std::memory_order_acquire);
        while (read != write) {
            const DrumsEchoEvent ev = mDrumsEchoMailbox->events[read];
            mPendingDrumsEchoes->Push((int)ev.index, (int)ev.value);
            read = (read + 1u) % DrumsAutomationEchoMailbox::capacity;
        }
        mDrumsEchoMailbox->readIndex.store(read, std::memory_order_release);
    }

    // MARK: - Scene launch requests (render thread -> steps engine / UI)
    // A CC learned to one of the 8 SCENE elements arrived (press, any
    // channel). The sampler cannot act on it — scene launching belongs to the
    // sequencer — so the consumer is whoever drives the steps engine:
    //  - VST3: the engine drains this on the render thread every block, so
    //    scenes launch with the editor closed too;
    //  - AUv3: the UI store drains it (its sequencer is UI-bound anyway).
    // -1 = queue empty, else the scene index 0..7.
    int32_t popSceneLaunchRequest() {
        const uint32_t read = mSceneLaunchMailbox->readIndex.load(std::memory_order_relaxed);
        const uint32_t write = mSceneLaunchMailbox->writeIndex.load(std::memory_order_acquire);
        if (read == write) return -1;

        const int32_t scene = mSceneLaunchMailbox->scenes[read];
        const uint32_t nextRead = (read + 1u) % SceneLaunchMailbox::capacity;
        mSceneLaunchMailbox->readIndex.store(nextRead, std::memory_order_release);
        return scene;
    }

    // MARK: - Last CC seen (render thread -> main thread, MIDI learn)
    // 0 = nothing seen yet; else (counter << 16) | (channel << 8) | cc.
    // The UI polls and assigns the CC to the selected element on change.
    int32_t lastCCSeen() const {
        return mMidiCCRuntime->lastSeen.load(std::memory_order_acquire);
    }

    // MARK: - Host transport (AU render block -> render thread)
    // The AU render block writes the host's "transport is moving" flag here at
    // the top of every cycle; process() acts on the falling edge. Both run on
    // the render thread, so plain ints are enough — but the storage is heap
    // allocated like every mailbox, so the pointer handed to Swift stays valid
    // for the kernel's whole life (and the kernel type stays copyable).
    int32_t *transportMovingSlot() SWIFT_RETURNS_INDEPENDENT_VALUE { return &mTransportState->moving; }
    // Same contract for the host's musical time (INPUT SYNC): written once per
    // host buffer with newBuffer = 1, see OxoHostMusicalTime.
    OxoHostMusicalTime *hostMusicalTimeSlot() SWIFT_RETURNS_INDEPENDENT_VALUE { return mHostMusicalTime; }

    // MARK: - UI slot preview (main thread -> render thread)
    bool queueSlotPreviewNoteOn(int32_t slotIndex, int32_t note) {
        return enqueueSlotPreviewEvent(slotIndex, note, true);
    }

    bool queueSlotPreviewNoteOff(int32_t slotIndex, int32_t note) {
        return enqueueSlotPreviewEvent(slotIndex, note, false);
    }

    // MARK: - Raw file audition (main thread -> render thread)
    // Audition is single-state (one playing at a time), so a latest-wins
    // atomic request is enough: no ring, no lost stop/start ordering.
    // `followEditorLoop` = the audio editor's Play: the audition loops while
    // the editor's Loop toggle is ON, flipped live (setEditorMidiCaptureRange).
    bool queueAuditionStart(int32_t slotIndex, int32_t startSample, int32_t endSample, int32_t gainDb,
                            bool followEditorLoop = false) {
        if (slotIndex != oxo::sampler::kPreviewSlot && (slotIndex < 0 || slotIndex >= oxo::sampler::kSlotCount)) return false;
        auto *box = new AuditionRequestBox();
        box->start = true;
        box->slotIndex = slotIndex;
        box->startSample = startSample;
        box->endSample = endSample;
        box->gainDb = gainDb;
        box->followEditorLoop = followEditorLoop;
        delete mMailbox->pendingAudition.exchange(box, std::memory_order_acq_rel);
        delete mMailbox->retiredAudition.exchange(nullptr, std::memory_order_acq_rel);
        return true;
    }

    void queueAuditionStop() {
        auto *box = new AuditionRequestBox();
        box->start = false;
        delete mMailbox->pendingAudition.exchange(box, std::memory_order_acq_rel);
        delete mMailbox->retiredAudition.exchange(nullptr, std::memory_order_acq_rel);
    }

    // MONITOR of the audition path (main thread): linear amplitude knob where
    // 100 = unity, mirrored by SampleStore.auditionMonitorLabel. Not a mailbox
    // request — it is level, not an event, and process() pushes the latest
    // value into the engine so a drag is heard on a preview already playing.
    void setAuditionMonitorKnob(int32_t knob) {
        const int clamped = oxo::sampler::ClampInt((int)knob, 0, 100);
        mAuditionMonitorRuntime->gain.store((float)clamped / 100.0f, std::memory_order_release);
    }

    // BYPASS INDIVIDUAL OUTPUTS (main thread): a monitoring helper, not
    // document state — "let me hear everything for a sec" while auditioning a
    // preset in a session with no individual tracks wired up. Its own atomic
    // rather than a config-buffer field precisely because it must NOT ride
    // along with the document (and process() re-applies it after every config
    // push, so a preset load cannot resurrect a stale value).
    void setBypassIndividualOutputs(bool bypass) {
        mOutputRoutingRuntime->bypassIndividual.store(bypass, std::memory_order_release);
    }

    bool bypassIndividualOutputs() const {
        return mOutputRoutingRuntime->bypassIndividual.load(std::memory_order_acquire);
    }

    // MARK: - Input capture and monitor config (main thread)
    void setInputCaptureMode(int32_t mode) {
        const int32_t normalizedMode = normalizeInputCaptureMode(mode);
        mInputRuntimeState->captureMode.store(normalizedMode, std::memory_order_release);
        if (normalizedMode == kInputCaptureModeOff) {
            mInputRuntimeState->meterDb.store(-96.0f, std::memory_order_release);
        }
    }

    void setInputCaptureGainKnob(int32_t knob) {
        const int clamped = oxo::sampler::ClampInt((int)knob, 0, 100);
        if (clamped <= 0) {
            mInputRuntimeState->captureGain.store(0.0f, std::memory_order_release);
            return;
        }
        float gainDb;
        if (clamped <= 50) {
            const float t = (float)(clamped - 1) / 49.0f;
            gainDb = -48.0f + t * 48.0f;
        } else {
            const float t = (float)(clamped - 50) / 50.0f;
            gainDb = t * 12.0f;
        }
        const float linear = (float)std::pow(10.0f, gainDb / 20.0f);
        mInputRuntimeState->captureGain.store(linear, std::memory_order_release);
    }

    void setInputMonitorKnob(int32_t knob) {
        const int clamped = oxo::sampler::ClampInt((int)knob, 0, 100);
        mInputRuntimeState->monitorLevel.store((float)clamped / 100.0f, std::memory_order_release);
    }

    // MIDI IN Capture: when >= 0 (0-based channel), remap the whole incoming
    // host MIDI stream (notes, CC, bend) to that channel before it reaches
    // the sampler/MIDI-map logic. -1 restores plain channel routing.
    // A channel change (slot switch / channel knob / toggle) releases the
    // host notes still held on their OLD delivered channel via the held-note
    // table (releaseHostHeldNotesOnCaptureChannelChange) — targeted
    // note-offs, NOT the blanket CC-123 cut (which also killed sequencer
    // voices mid-pattern; that machinery stays dormant). Without it a key
    // held across the switch orphans its note-off onto the remapped channel
    // (stuck note).
    void setIncomingMIDICaptureChannel(int32_t zeroBasedChannelOrMinus1) {
        int32_t normalized = zeroBasedChannelOrMinus1;
        if (normalized < 0) {
            normalized = -1;
        } else if (normalized > 15) {
            normalized = 15;
        }
        mIncomingMIDICaptureRuntime->channel.store(normalized, std::memory_order_relaxed);
    }

    // MARK: - Audio editor MIDI capture (main thread)
    // While ON, host note-ons play the raw audition over [start, end) of
    // slot 0's sample, transposed from ROOT, instead of reaching the sampler;
    // the note's note-off releases it. The UI re-states the range whenever
    // the editor selection moves. Off: end <= start. `loop` = the range
    // repeats while the key is held (editor Loop toggle); stated even with
    // capture off — the editor's Play preview follows it too.
    void setEditorMidiCaptureRange(int32_t startFrame, int32_t endFrame, int32_t loop) {
        const int64_t packed = endFrame > startFrame && startFrame >= 0
            ? ((int64_t)startFrame << 32) | (int64_t)(uint32_t)endFrame
            : -1;
        mEditorMidiCaptureRuntime->loop.store(loop != 0 ? 1 : 0, std::memory_order_relaxed);
        mEditorMidiCaptureRuntime->range.store(packed, std::memory_order_relaxed);
    }

    // EQ analyzer (30 Hz poll while the EQ dialog shows it): the newest
    // `frames` of the output before (0) / after (1) the EQ, mono. Reading
    // arms the tap for half a second; nothing is captured otherwise.
    int32_t readAnalyzer(int32_t point, float *dest, int32_t frames) {
        return (int32_t)mEngine.ReadAnalyzer((int)point, dest, (int)frames);
    }

    double hostSampleRate() const { return mSampleRate > 0.0 ? mSampleRate : 44100.0; }

    // The UI slot's EQ LFO: band 3's frequency offset in octaves (0 = LFO
    // off), refreshed per block; the 30 Hz poll moves the dialog's curve.
    float eqLfoOctaves() const {
        return mVoicePlayheadRuntime->eqLfoOctaves.load(std::memory_order_relaxed);
    }

    // Audition read position in sample frames, -1 when silent (30 Hz poll,
    // the editor's playhead while MIDI capture plays).
    float auditionPlayheadPosition() const {
        return mEditorMidiCaptureRuntime->playhead.load(std::memory_order_relaxed);
    }

    bool queueInputCaptureStart(int32_t slotIndex) {
        return enqueueInputCaptureCommand(slotIndex, true);
    }

    bool queueInputCaptureStop(int32_t slotIndex) {
        return enqueueInputCaptureCommand(slotIndex, false);
    }

    // UI poll (one reader): the ballistic level, or the highest block peak
    // since the previous read if that was higher. Consumes the peak.
    float inputMeterDb() {
        const float peak = mInputRuntimeState->meterPeakDbSinceRead.exchange(-96.0f, std::memory_order_acq_rel);
        return std::max(mInputRuntimeState->meterDb.load(std::memory_order_acquire), peak);
    }

    // INPUT SYNC grid in quarter bars (1 = 1/4 bar, 4 = 1 bar, 8 = 2 bars).
    // Per-user setting, not document state.
    void setCaptureSyncQuantum(int32_t quarterBars) {
        mInputRuntimeState->syncQuantumQuarterBars.store(
            oxo::sampler::ClampInt((int)quarterBars, 1, 64), std::memory_order_release);
    }

    // INPUT SYNC state for the Rec button (30 Hz poll): kCaptureSyncIdle,
    // kCaptureSyncArmedStart (waiting for the grid to start), kCaptureSyncRecording
    // (free-running take), kCaptureSyncArmedStop (take ends on the grid).
    int32_t captureSyncState() const {
        return mInputRuntimeState->syncState.load(std::memory_order_acquire);
    }

    // 0...1 progress of the pending sync step: position inside the grid step
    // while armed to start, fraction of the take's final length while armed
    // to stop. 0 otherwise.
    float captureSyncPhase() const {
        return mInputRuntimeState->syncPhase.load(std::memory_order_acquire);
    }

    // 0...1 position inside the host's current bar while a take is running
    // (the "Recording..." pie), -1 when not recording or no valid host time.
    float captureBarPhase() const {
        return mInputRuntimeState->barPhase.load(std::memory_order_acquire);
    }

    // MARK: - Finished input capture transfer (render thread -> main thread)
    int32_t dequeueFinishedCaptureSlotIndex() {
        if (mReadableFinishedCapture != nullptr) return -1;
        RecordedCaptureBox *box = mMailbox->pendingRecordedCapture.exchange(nullptr, std::memory_order_acq_rel);
        if (box == nullptr) return -1;
        mReadableFinishedCapture = box;
        return box->slotIndex;
    }

    int32_t currentFinishedCaptureFrameCount() const {
        if (mReadableFinishedCapture == nullptr) return 0;
        return (int32_t)mReadableFinishedCapture->samples.size();
    }

    /// A take of exactly this many frames was ended by the ceiling, not by the
    /// user: the UI says so instead of silently leaving REC mode.
    int32_t inputCaptureMaxFrames() const { return (int32_t)captureMaxFrames(); }

    /// 1 (mono take) or 2 (interleaved stereo). The "frame" counts above and
    /// the copy below are in float VALUES (frames * channels).
    int32_t currentFinishedCaptureChannelCount() const {
        if (mReadableFinishedCapture == nullptr) return 1;
        return mReadableFinishedCapture->channels;
    }

    /// The rate the take was captured at (the host's, HD: never resampled).
    double currentFinishedCaptureSampleRate() const {
        if (mReadableFinishedCapture == nullptr) return mSampleRate;
        return mReadableFinishedCapture->sampleRate;
    }

    int32_t copyCurrentFinishedCaptureFrames(float *destination, int32_t maxFrames) const {
        if (destination == nullptr || maxFrames <= 0 || mReadableFinishedCapture == nullptr) return 0;
        const int32_t count = std::min(maxFrames, (int32_t)mReadableFinishedCapture->samples.size());
        if (count <= 0) return 0;
        std::copy_n(mReadableFinishedCapture->samples.data(), count, destination);
        return count;
    }

    void releaseCurrentFinishedCapture() {
        if (mReadableFinishedCapture == nullptr) return;
        delete mMailbox->retiredRecordedCapture.exchange(mReadableFinishedCapture, std::memory_order_acq_rel);
        mReadableFinishedCapture = nullptr;
    }

    // MARK: - Pitch bend reset (main thread -> render thread)
    // Latest-wins request token: a LOADED preset must not inherit the wheel
    // position the session was in. Only preset loads call this — not every
    // config push, or a knob turn would cancel a bend mid-note.
    void requestPitchBendReset() {
        mPitchBendRuntime->resetRequest.fetch_add(1, std::memory_order_release);
    }

    // MARK: - Control-lane active-target masks (steps engine -> render thread)
    // Address of the steps child's 16 per-channel mask atomics (bit code-1 =
    // "a live control lane addresses this target"). Applied EVERY buffer:
    // any modulation cell whose bit is missing is zeroed, so an in-flight
    // stale control event (retarget / preset load / sequencer off — the
    // bug12 race) can survive at most one buffer. State, not a one-shot
    // token: the old reset token was consumed before the dying config's last
    // queued events dispatched, freezing their values forever.
    void setControlTargetMasksAddress(uint64_t address) {
        mControlTargetMasks = (const std::atomic<uint16_t> *)(uintptr_t)address;
    }

    // MARK: - Slot MIDI activity (render thread -> main thread)
    // Latest-wins bitmask, bit i = slot i is addressed by a held MIDI note
    // (`SamplerEngine::MidiActivityMask`). Published at the end of every
    // process() as STATE, never from counted events: the old on/off event ring
    // left LEDs stuck whenever the streams unbalanced (same-note overlaps,
    // steals, finished one-shots, transport kills, ring overflow with the UI
    // closed). State cannot drift.
    // The latch is the one addition: a note shorter than the 30 Hz poll
    // interval would fall between two reads, so every block ORs its bits into
    // a sticky mask that the poll consumes. Read-and-clear (single reader), so
    // it cannot stick either.

    // Slot 0 voice read position in sample frames, -1 when the voice is silent.
    float voicePlayheadPosition(int32_t voice) const {
        if (voice < 0 || voice >= oxo::sampler::kVoicesPerSlot) return -1.0f;
        return mVoicePlayheadRuntime->position[voice].load(std::memory_order_relaxed);
    }

    // One bit per SLOT (128 pads): bit = engine * 16 + pad, in
    // SlotMask::kWordCount words of 64 (`word` 0 = slots 0..63, 1 = 64..127).
    uint64_t slotActivityMask(int32_t word) {
        if (word < 0 || word >= oxo::sampler::SlotMask::kWordCount) return 0;
        const uint64_t latched =
            mSlotActivityRuntime->latchMask[word].exchange(0, std::memory_order_acq_rel);
        return mSlotActivityRuntime->heldMask[word].load(std::memory_order_acquire) | latched;
    }

    // Bit 6 of the controller byte is the wire value's bit 7 (values 0..200
    // do not fit a CC data byte): controller 1..11 = low bank (0..127),
    // 65..75 = high bank (128..200). See the codec comment in
    // EngineCore/SamplerEngine.hpp.
    static bool isInternalControlTarget(uint8_t ccNumber) {
        const uint8_t code = ccNumber & 0x3F;
        return code >= 1 &&
               code <= oxo::sampler::SamplerEngine::kControlTargetCount &&
               (ccNumber & (uint8_t)~0x40u) == code;
    }

    static uint8_t internalControlTargetCode(uint8_t ccNumber) {
        return ccNumber & 0x3F;
    }

    static bool decodeInternalControlValue(uint8_t ccNumber, uint8_t midiValue, int32_t &outValue) {
        const int wireValue = (int)(midiValue & 0x7F) + ((ccNumber & 0x40) != 0 ? 128 : 0);
        int modulation = 0;
        if (!oxo::sampler::DecodeControlModulationWireValue(wireValue, modulation)) {
            return false;
        }
        outValue = (int32_t)modulation;
        return true;
    }

    void setControlModulation(int32_t channel, int32_t targetCode, int32_t value) {
        mEngine.SetControlModulation((int)channel, (int)targetCode, (int)value);
    }

    int32_t controlModulationValue(int32_t slotIndex, int32_t targetCode) const {
        return (int32_t)mEngine.ControlModulation((int)slotIndex, (int)targetCode);
    }
    
    // MARK: - Bypass
    bool isBypassed() {
        return mBypassed;
    }
    
    void setBypass(bool shouldBypass) {
        mBypassed = shouldBypass;
    }
    
    // MARK: - Parameter Getter / Setter
    // Add a case for each parameter in OxoDrumsAudioUnitParameterAddresses.h
    // AU-only (never called from OxoDrumsVst3Engine.h) — AUParameterAddress/
    // AUValue/MIDIProtocolID have no portable shim, unlike the types below.
#if OXO_HAS_AUDIOTOOLBOX
    void setParameter(AUParameterAddress address, AUValue value) {
        switch (address) {
            case OxoDrumsAudioUnitParameterAddress::gain:
                mGain = value;
                break;
        }
    }
    
    AUValue getParameter(AUParameterAddress address) {
        // Return the goal. It is not thread safe to return the ramping value.
        
        switch (address) {
            case OxoDrumsAudioUnitParameterAddress::gain:
                return (AUValue)mGain;
                
            default: return 0.f;
        }
    }
#endif // OXO_HAS_AUDIOTOOLBOX
    
    // MARK: - Max Frames
    AUAudioFrameCount maximumFramesToRender() const {
        return mMaxFramesToRender;
    }
    
    void setMaximumFramesToRender(const AUAudioFrameCount &maxFrames) {
        mMaxFramesToRender = maxFrames;
    }
    
#if OXO_HAS_AUDIOTOOLBOX
    // MARK: - MIDI Protocol
    MIDIProtocolID AudioUnitMIDIProtocol() const {
        return kMIDIProtocol_2_0;
    }
#endif // OXO_HAS_AUDIOTOOLBOX
    
    inline double MIDINoteToFrequency(int note) {
        constexpr auto kMiddleA = 440.0;
        return (kMiddleA / 32.0) * pow(2, ((note - 9) / 12.0));
    }
    
    /**
     MARK: - Internal Process
     
     This function does the core siginal processing.
     Do your custom DSP here.
     */
    /// `outputBuffers` is the output BUSES flattened two channels at a time:
    /// [masterL, masterR, out1L, out1R, ... out7L, out7R]. Anything past the
    /// master is optional — an adapter that publishes a single stereo out
    /// passes 2 pointers and every slot lands on the master (the engine only
    /// routes to buses it was handed). A trailing odd pointer = a mono bus
    /// (both engine channels land on it). Every bus is WRITTEN, not added to:
    /// the AU adapter renders into reusable scratch memory.
    void process(std::span<float const *> inputBuffers, std::span<float *> outputBuffers, AUEventSampleTime bufferStartTime, AUAudioFrameCount frameCount) {
        // Render-owned clock for the mapped-CC re-assert window; host sample
        // time can jump on transport relocates, this cannot.
        mRenderSampleTime += (long long)frameCount;
        if (mBypassed) {
            // Fill the 'outputBuffers' with silence
            for (UInt32 channel = 0; channel < outputBuffers.size(); ++channel) {
                if (outputBuffers[channel] == nullptr) continue;
                std::fill_n(outputBuffers[channel], frameCount, 0.f);
            }
            return;
        }
        
        beginHostTimeSegment(frameCount);
        mEngine.SetAnalyzerSlot((int)uiSlot());
        mEngine.SetAnalyzerTrack((int)analyzerTrack());
        consumeTransportState();
        consumePitchBendReset();
        applyControlTargetMasks();
        consumePendingSamples();
        consumePendingConfig();
        consumePendingMidiMap();
        consumeVoiceTuning();
        consumePendingPatterns();
        consumePendingSlotPreviewEvents();
        // PAD PLAY MODE turned OFF under a held key: the pad stops now (the
        // key's off stays swallowed).
        if (mPadPlayNote.note >= 0 && padPlayMode() == oxo::drums::kPadPlayOff) endPadPlayNote(segmentBeat(0));
        consumePendingAuditionRequest();
        if (mAuditionFollowsEditorLoop) {
            mEngine.SetAuditionLoop(mEditorMidiCaptureRuntime->loop.load(std::memory_order_relaxed) != 0);
        }
        mEngine.SetAuditionMonitorGain(mAuditionMonitorRuntime->gain.load(std::memory_order_relaxed));
        // After consumePendingConfig on purpose: the routing bypass is runtime
        // state and must survive (and override) every document push.
        mEngine.MutableConfig().bypassIndividualOuts =
            mOutputRoutingRuntime->bypassIndividual.load(std::memory_order_relaxed);
        consumePendingInputCaptureCommands();
        consumeIncomingMIDICaptureCutRequest();
        releaseHostHeldNotesOnCaptureChannelChange();
        
        const int32_t captureMode = normalizeInputCaptureMode(mInputRuntimeState->captureMode.load(std::memory_order_relaxed));
        const bool inputEnabled = captureMode != kInputCaptureModeOff;
        const bool captureFromInput = captureMode == kInputCaptureModeOn || captureMode == kInputCaptureModeSync
            || captureMode == kInputCaptureModeChrome;
        const bool captureFromSelf = captureMode == kInputCaptureModeSelf || captureMode == kInputCaptureModeSelfSync;
        // INPUT SYNC / RESAMPLE SYNC: the grid step that lands inside this
        // segment, if any. -1 = none (or nothing armed). The take then starts
        // / ends on that exact frame below, in whichever tap is live.
        if (!inputEnabled) clearCaptureSync();
        const int32_t syncFrame = inputEnabled ? pendingSyncFrameInSegment(frameCount) : -1;
        const float inputGain = mInputRuntimeState->captureGain.load(std::memory_order_relaxed);
        const int masterOutputDb = mEngine.Config().masterOutputDb;
        const float monitorLevel = captureFromInput ? mInputRuntimeState->monitorLevel.load(std::memory_order_relaxed) : 0.0f;
        const float *leftInput = inputBuffers.empty() ? nullptr : inputBuffers[0];
        // Mono input bus: one pointer feeds both channels (the take is then
        // detected as mono and stored that way).
        const float *rightInput = inputBuffers.size() >= 2 && inputBuffers[1] != nullptr
            ? inputBuffers[1]
            : leftInput;

        // MASTER is bus 0; buses past it are the individual outs, in the order
        // the engine's slot `output` numbers them. A null pointer is a bus the
        // host is not giving us buffers for — kept in place (bus numbering is
        // the slot's routing) and left to the engine, which silences its slots.
        oxo::sampler::StereoOutput buses[oxo::sampler::kOutputBusCount];
        int busCount = 0;
        for (std::size_t index = 0; index < outputBuffers.size() &&
                                    busCount < oxo::sampler::kOutputBusCount; index += 2) {
            buses[busCount].left = outputBuffers[index];
            buses[busCount].right = (index + 1 < outputBuffers.size() && outputBuffers[index + 1] != nullptr)
                ? outputBuffers[index + 1]
                : outputBuffers[index]; // mono bus: one pointer, both channels
            ++busCount;
        }

        float blockPeak = 0.0f;
        if (!inputEnabled) {
            if (busCount > 0 && buses[0].left != nullptr) {
                std::fill_n(buses[0].left, frameCount, 0.f);
                if (buses[0].right != buses[0].left) {
                    std::fill_n(buses[0].right, frameCount, 0.f);
                }
            }
        } else {
            for (UInt32 frame = 0; frame < frameCount; ++frame) {
                const float leftRaw = leftInput != nullptr ? leftInput[frame] : 0.0f;
                const float rightRaw = rightInput != nullptr ? rightInput[frame] : 0.0f;
                const float leftProcessed = leftRaw * inputGain;
                const float rightProcessed = rightRaw * inputGain;
                if (captureFromInput) {
                    const float level = std::max(std::fabs(leftProcessed), std::fabs(rightProcessed));
                    if (level > blockPeak) {
                        blockPeak = level;
                    }
                }

                if (captureFromInput && syncFrame >= 0 && (int32_t)frame == syncFrame) {
                    fireSyncStep();
                }
                if (captureFromInput && mCaptureActive) {
                    consumeCaptureInputSample(leftProcessed, rightProcessed);
                }

                // The input monitor is a MASTER-bus thing (so is the capture tap
                // below): individual outs carry their slots and nothing else.
                if (busCount > 0 && buses[0].left != nullptr) {
                    buses[0].left[frame] = leftProcessed * monitorLevel;
                    buses[0].right[frame] = rightProcessed * monitorLevel;
                }
            }
        }
        for (int bus = 1; bus < busCount; ++bus) {
            if (buses[bus].left == nullptr) continue;
            std::fill_n(buses[bus].left, frameCount, 0.f);
            if (buses[bus].right != buses[bus].left) {
                std::fill_n(buses[bus].right, frameCount, 0.f);
            }
        }

        // ...then add the instrument on top: the four pad sequencers run
        // over this segment's beat range and their pad events are merged
        // with nothing (the adapters dispatch host MIDI at segment
        // boundaries through handleMIDI2VoiceMessage, so a host note always
        // lands BEFORE a sequencer note at the same sample — host wins),
        // then the sampler renders between them.
        float *left = busCount > 0 ? buses[0].left : nullptr;
        if (busCount > 0) {
            oxo::drums::Transport transport;
            transport.playing = mTransportState->moving != 0 && hostTimeValid();
            if (transport.playing) {
                transport.tempoBPM = mHostMusicalTime->tempo;
                transport.positionBeats = segmentBeat(0);
                transport.measureLengthBeats = mHostMusicalTime->barBeats;
            } else if (mHostMusicalTime->fxTempo > 0.0) {
                transport.tempoBPM = mHostMusicalTime->fxTempo;
            }
            // Mono host edge case: L==R doubles the engine mix; acceptable
            // until real hosts prove to hand us mono buses.
            mPlay->Process(transport, nullptr, 0, buses, busCount, (int)frameCount);
            flushRecordedHits(transport.playing ? segmentBeat((int64_t)frameCount) : 0.0, !transport.playing);
            for (int e = 0; e < oxo::sampler::kEngineCount; ++e) {
                mSequencerRuntime->playhead[e].store(mPlay->Sequencer(e).PlayheadGlobalStep(),
                                                     std::memory_order_relaxed);
                mSequencerRuntime->launchProgress[e].store(mPlay->Sequencer(e).LaunchProgress(),
                                                           std::memory_order_relaxed);
                mSequencerRuntime->launchesApplied[e].store(mPlay->Sequencer(e).LaunchesApplied(),
                                                            std::memory_order_release);
                mSequencerRuntime->launchesCancelled[e].store(mPlay->Sequencer(e).LaunchesCancelled(),
                                                              std::memory_order_release);
            }
            mSequencerRuntime->resyncArmed.store(mPlay->Sequencer(0).ResyncArmed() ? 1 : 0,
                                                 std::memory_order_relaxed);
            double progress = 0.0;
            if (transport.playing && transport.measureLengthBeats > 0.0) {
                progress = std::fmod(transport.positionBeats, transport.measureLengthBeats)
                    / transport.measureLengthBeats;
                if (progress < 0.0) progress += 1.0;
            }
            mSequencerRuntime->measureProgress.store(progress, std::memory_order_relaxed);

            // MASTER OUTPUT is the master fader: the individual outs leave at
            // slot level, like a hardware drum machine's direct outs.
            if (left != nullptr) {
                oxo::drums::ApplyMasterOutputGain(left, buses[0].right, (int)frameCount, masterOutputDb);
            }

            if (captureFromSelf && left != nullptr) {
                const float *right = buses[0].right;
                for (UInt32 frame = 0; frame < frameCount; ++frame) {
                    const float outputLeft = left[frame] * inputGain;
                    const float outputRight = right[frame] * inputGain;
                    const float level = std::max(std::fabs(outputLeft), std::fabs(outputRight));
                    if (level > blockPeak) {
                        blockPeak = level;
                    }
                    if (syncFrame >= 0 && (int32_t)frame == syncFrame) {
                        fireSyncStep();
                    }
                    if (mCaptureActive) {
                        consumeCaptureInputSample(outputLeft, outputRight);
                    }
                }
            }
        }

        updateInputMeterDb(inputEnabled, blockPeak, frameCount);
        publishCaptureSyncState(frameCount);
        mHostBufferCursor += (long long)frameCount;
        for (int v = 0; v < oxo::sampler::kVoicesPerSlot; ++v) {
            mVoicePlayheadRuntime->position[v].store(
                (float)mEngine.VoicePlayheadPosition((int)uiSlot(), v, (int)uiLayer()), std::memory_order_relaxed);
        }
        const int track = (int)analyzerTrack();
        mVoicePlayheadRuntime->eqLfoOctaves.store(
            (float)(track >= 0 ? mEngine.TrackEqLfoOctaves(track) : mEngine.EqLfoOctaves((int)uiSlot())),
            std::memory_order_relaxed);
        mEditorMidiCaptureRuntime->playhead.store(
            (float)mEngine.AuditionPlayheadPosition(), std::memory_order_relaxed);
        const oxo::sampler::SlotMask activityMask = mEngine.MidiActivityMask();
        const oxo::sampler::SlotMask latch = activityMask | mEngine.TakePadTriggerMask();
        for (int w = 0; w < oxo::sampler::SlotMask::kWordCount; ++w) {
            mSlotActivityRuntime->heldMask[w].store(activityMask.Word(w), std::memory_order_release);
            if (latch.Word(w) != 0) {
                mSlotActivityRuntime->latchMask[w].fetch_or(latch.Word(w), std::memory_order_release);
            }
        }
    }
    
    void consumePitchBendReset() {
        const uint32_t token = mPitchBendRuntime->resetRequest.load(std::memory_order_acquire);
        if (token == mPitchBendResetSeen) return;
        mPitchBendResetSeen = token;
        mEngine.ResetPitchBend();
    }

    void applyControlTargetMasks() {
        if (mControlTargetMasks == nullptr) return;
        uint16_t masks[16];
        for (int channel = 0; channel < 16; ++channel) {
            masks[channel] = mControlTargetMasks[channel].load(std::memory_order_relaxed);
        }
        mEngine.ApplyControlTargetMasks(masks);
    }

    // AU-only (the real render-event path, driven by AURenderEvent/
    // AUMIDIEventList/MIDIEventListForEachEvent — never called from
    // OxoDrumsVst3Engine.h, which builds and dispatches MIDIUniversalMessage
    // directly via handleMIDI2VoiceMessage below instead). No portable shim
    // for these types: unlike MIDIUniversalMessage, nothing on a non-Apple
    // platform needs them.
#if OXO_HAS_AUDIOTOOLBOX
    /// `only` restricts the pass to one dispatch class (EngineCore/
    /// MidiEventOrder.hpp): the process helper runs every run of same-time
    /// events twice, controls first, then notes, so a CC on the same sample
    /// as its note is applied before the note starts. Parameter events count
    /// as controls.
    void handleOneEvent(AUEventSampleTime now, AURenderEvent const *event,
                        oxo::sampler::MidiDispatchClass only) {
        switch (event->head.eventType) {
            case AURenderEventParameter: {
                if (only == oxo::sampler::MidiDispatchClass::Control) {
                    handleParameterEvent(now, event->parameter);
                }
                break;
            }
                
            case AURenderEventMIDIEventList: {
                handleMIDIEventList(now, &event->MIDIEventsList, only);
                break;
            }
                
            default:
                break;
        }
    }
    
    void handleParameterEvent(AUEventSampleTime now, AUParameterEvent const& parameterEvent) {
        setParameter(parameterEvent.parameterAddress, parameterEvent.value);
    }
    
    void handleMIDIEventList(AUEventSampleTime now, AUMIDIEventList const* midiEvent,
                             oxo::sampler::MidiDispatchClass only) {
        struct Visit { OxoDrumsAudioUnitDSPKernel *kernel; oxo::sampler::MidiDispatchClass only; };
        Visit visit{this, only};
        auto visitor = [] (void* context, MIDITimeStamp timeStamp, MIDIUniversalMessage message) {
            auto *visit = static_cast<Visit *>(context);
            if (message.type == kMIDIMessageTypeChannelVoice1 && !midi1VoiceToMidi2(message)) return;
            if (message.type != kMIDIMessageTypeChannelVoice2) return;
            const uint8_t status = message.channelVoice2.status;
            const bool note = status == kMIDICVStatusNoteOn || status == kMIDICVStatusNoteOff;
            const auto cls = note ? oxo::sampler::MidiDispatchClass::Note
                                  : oxo::sampler::MidiDispatchClass::Control;
            if (cls == visit->only) visit->kernel->handleMIDI2VoiceMessage(message);
        };
        
        MIDIEventListForEachEvent(&midiEvent->eventList, visitor, &visit);
    }

    // The host's MIDI 1.0 -> 2.0 translation (AUAudioUnit, legacy byte
    // events and MIDI 1.0 event lists alike) passes a Note On velocity 0 —
    // the note-off most controllers and apps send — through as a MIDI 1.0
    // UMP inside the MIDI 2.0 list. Dropped, every such key stuck its voice
    // (heard on looping pads: one-shots end by themselves). Up-converted in
    // place to what handleMIDI2VoiceMessage reads; false = not a message we
    // play.
    static bool midi1VoiceToMidi2(MIDIUniversalMessage &message) {
        const auto v1 = message.channelVoice1;
        MIDIUniversalMessage up{};
        up.type = kMIDIMessageTypeChannelVoice2;
        up.group = message.group;
        up.channelVoice2.channel = v1.channel;
        switch (v1.status) {
            case kMIDICVStatusNoteOn:
            case kMIDICVStatusNoteOff: {
                const bool off = v1.status == kMIDICVStatusNoteOff || v1.note.velocity == 0;
                up.channelVoice2.status = off ? kMIDICVStatusNoteOff : kMIDICVStatusNoteOn;
                up.channelVoice2.note.number = v1.note.number;
                up.channelVoice2.note.velocity = (uint16_t)((uint32_t)(v1.note.velocity & 0x7F) * 65535u / 127u);
                break;
            }
            case kMIDICVStatusControlChange:
                up.channelVoice2.status = kMIDICVStatusControlChange;
                up.channelVoice2.controlChange.index = v1.controlChange.index;
                up.channelVoice2.controlChange.data = (uint32_t)(v1.controlChange.data & 0x7F) << 25;
                break;
            case kMIDICVStatusPitchBend:
                up.channelVoice2.status = kMIDICVStatusPitchBend;
                up.channelVoice2.pitchBend.data = (uint32_t)(v1.pitchBend & 0x3FFF) << 18;
                break;
            default:
                return false;
        }
        message = up;
        return true;
    }
#endif // OXO_HAS_AUDIOTOOLBOX
    
    // Called from BOTH platforms: the AU via handleMIDIEventList above, and
    // VST3 (OxoDrumsVst3Engine.h::dispatchEvent) directly — the one
    // load-bearing use of MIDIUniversalMessage on Windows, see
    // OxoPortableAppleAudioTypes.hpp.
    void handleMIDI2VoiceMessage(const struct MIDIUniversalMessage& message,
                                 bool applyIncomingCaptureRemap = true) {
        const auto& note = message.channelVoice2.note;
        const int noteNumber = (int)note.number;
        const int velocity = midi2VelocityToMidi1((uint16_t)note.velocity);
        const int channel = applyIncomingCaptureRemap
            ? remapIncomingMIDIChannel((int)message.channelVoice2.channel)
            : ((int)message.channelVoice2.channel & 0x0F);
        
        // No per-note LED events here: the activity LEDs are published as
        // derived pool state (HeldSlotsMask) at the end of every process().
        switch (message.channelVoice2.status) {
            case kMIDICVStatusNoteOff: {
                if (applyIncomingCaptureRemap) {
                    trackHostHeldNote(channel, noteNumber, false);
                    releaseEditorCaptureNote(noteNumber);
                    if (releasePadPlayNote(noteNumber)) break;
                }
                releaseLiveHits(channel, noteNumber, currentEventBeat());
                mEngine.NoteOff(channel, noteNumber);
            }
                break;
                
            case kMIDICVStatusNoteOn: {
                if (velocity <= 0) {
                    if (applyIncomingCaptureRemap) {
                        trackHostHeldNote(channel, noteNumber, false);
                        releaseEditorCaptureNote(noteNumber);
                        if (releasePadPlayNote(noteNumber)) break;
                    }
                    releaseLiveHits(channel, noteNumber, currentEventBeat());
                    mEngine.NoteOff(channel, noteNumber);
                    break;
                }
                // Audio editor MIDI capture: the key plays the editor's
                // range instead of the sampler (host notes only).
                if (applyIncomingCaptureRemap && startEditorCaptureNote(noteNumber)) break;
                // PAD PLAY MODE: the key plays the selected pad instead.
                if (applyIncomingCaptureRemap && startPadPlayNote(channel, noteNumber, velocity)) break;
                if (applyIncomingCaptureRemap) trackHostHeldNote(channel, noteNumber, true);
                mEngine.NoteOn(channel, noteNumber, velocity);
                if (liveStepRecord()) {
                    int slots[oxo::sampler::kSlotCount];
                    const int count = oxo::sampler::RouteNoteOn(mEngine.Config(), channel, noteNumber, slots);
                    for (int i = 0; i < count; ++i) recordLiveHit(slots[i], currentEventBeat());
                }
            }
                break;
                
            case kMIDICVStatusPitchBend: {
                mEngine.PitchBend(channel, midi2PitchBendToNormalized(
                    message.channelVoice2.pitchBend.data));
            }
                break;

            case kMIDICVStatusControlChange: {
                const int ccNumber = (int)message.channelVoice2.controlChange.index;
                const int cc7 = (int)(message.channelVoice2.controlChange.data >> 25);
                // CC 64 = sustain pedal, standard damper semantics, handled by
                // the engine per channel. DELIBERATELY not exclusive: 64 stays
                // learnable below, so a user who maps it gets both effects
                // (the common MIDI-64 foot-gun, their choice).
                if (ccNumber == 64) {
                    mEngine.SetSustain(channel, cc7 >= 64);
                }
                // MIDI channel-mode controls:
                // - 123 All Notes Off = gentle release on this channel
                // - 120 All Sound Off = immediate kill on this channel
                if (ccNumber == 123) {
                    mEngine.AllNotesOff(channel);
                } else if (ccNumber == 120) {
                    mEngine.AllSoundOff(channel);
                }
                // Host All Notes/Sound Off empties the held table for that
                // channel — those notes are no longer sounding, a later
                // capture change must not re-release them.
                if (applyIncomingCaptureRemap && (ccNumber == 123 || ccNumber == 120)) {
                    const uint16_t keep = (uint16_t)~(1u << (channel & 0x0F));
                    for (int note = 0; note < 128; ++note) {
                        mHostHeldNoteChannels[note] &= keep;
                    }
                }
                publishLastCCSeenFromRender(channel, ccNumber);
                // SCENE LAUNCH: absolute elements, channel ignored. The
                // sequencer owns the action, so only publish the request —
                // the VST3 engine drains it on the render thread (headless
                // included), the AU's UI store does it through its own
                // quantized launch. HOST CCs only (applyIncomingCaptureRemap
                // is false for the internal sequencer stream): a track's
                // portamento CC must never launch a scene.
                if (applyIncomingCaptureRemap) {
                    const int prevCC7 = (int)mLastCC7[ccNumber & 0x7F];
                    mLastCC7[ccNumber & 0x7F] = (uint8_t)cc7;
                    const int scene =
                        oxo::sampler::SceneLaunchForCCEdge(mMidiMappings, ccNumber, prevCC7, cc7);
                    if (scene >= 0) {
                        enqueueSceneLaunchRequestFromRender(scene);
                    }
                    oxo::drums::DrumsAutoChange globalChanges[oxo::sampler::kMidiMapElementCount];
                    const int globalChanged = oxo::drums::ApplyGlobalMappedCC(
                        mEngine.MutableConfig(), mMidiMappings, ccNumber, cc7, globalChanges);
                    for (int i = 0; i < globalChanged; ++i) {
                        const int idx = globalChanges[i].index;
                        if (oxo::drums::IsDrumsAutoTrackParam(idx)
                            && oxo::drums::DrumsAutoTrackField(idx) == oxo::drums::kDrumsTrackFieldLevel) {
                            mEngine.RefreshEngineLevelGain(oxo::drums::DrumsAutoTrackEngine(idx));
                        }
                        recordDrumsEditFromRender(idx, globalChanges[i].value);
                    }
                    // RECORD: >= 64 starts a capture of slot 0, < 64 stops it.
                    // Acted on right here (headless-safe, sample-accurate);
                    // the UI learns of it through the change mailbox so its
                    // Rec button mirrors the state (published when the take
                    // ACTUALLY starts / ends — under INPUT SYNC that is on the
                    // grid, not on the CC). Only real transitions are reported
                    // — with INPUT off, startInputCapture is a no-op and
                    // nothing is published.
                    // Under INPUT SYNC the CC is a CLICK like the button: >= 64
                    // toggles (arm start / arm stop / cancel), < 64 is ignored.
                    const int record =
                        oxo::sampler::RecordSwitchForCC(mMidiMappings, ccNumber, cc7);
                    if (captureSyncMode()) {
                        if (record == 1) toggleCaptureClick(0, true);
                    } else if (record == 1) {
                        requestCaptureStart(uiSlot(), true);
                    } else if (record == 0) {
                        requestCaptureStop(uiSlot());
                    }
                }
                mRecentMappedCCs.Record(mMidiMappings, channel, ccNumber, cc7,
                                        mRenderSampleTime);
                oxo::sampler::MidiMapChange changes[oxo::sampler::kMidiMapElementCount];
                const int changed = oxo::sampler::ApplyMappedCC(
                    mEngine.MutableConfig(), mMidiMappings, channel, ccNumber, cc7, changes, (int)uiSlot());
                for (int i = 0; i < changed; ++i) {
                    enqueueMidiCCChangeEventFromRender(changes[i]);
                }
            }
                break;

            default:
                break;
        }
    }
    
private:
    // MIDI 2 pitch bend is 32-bit unsigned, center = 0x80000000.
    double midi2PitchBendToNormalized(uint32_t data) const {
        const double centered = (double)data - 2147483648.0;
        return centered / 2147483648.0;
    }

    int midi2VelocityToMidi1(uint16_t velocity16) const {
        if (velocity16 == 0) return 0;
        const uint32_t scaled = (uint32_t)velocity16 * 127u + 32767u;
        const int velocity = (int)(scaled / 65535u);
        return oxo::sampler::ClampInt(velocity, 1, 127);
    }

    // Render thread. True when the note was taken by the editor's MIDI
    // capture: the raw audition restarts over the editor's range at
    // 2^((note - ROOT) / 12) — one at a time, the newest key wins.
    bool startEditorCaptureNote(int note) {
        const int64_t packed = mEditorMidiCaptureRuntime->range.load(std::memory_order_relaxed);
        if (packed < 0) return false;
        const int start = (int)(packed >> 32);
        const int end = (int)(uint32_t)(packed & 0xFFFFFFFF);
        const int slot = (int)uiSlot();
        const int rootKey = mEngine.Config().slots[slot].rootKey;
        const double ratio = std::pow(2.0, (double)(note - rootKey) / 12.0);
        const bool loop = mEditorMidiCaptureRuntime->loop.load(std::memory_order_relaxed) != 0;
        mEngine.StartAudition(slot, start, end, 0, ratio, loop);
        mEditorCaptureNote = note;
        return true;
    }

    void releaseEditorCaptureNote(int note) {
        if (mEditorCaptureNote != note) return;
        mEditorCaptureNote = -1;
        mEngine.ReleaseAudition();
    }

    // Render thread. PAD PLAY MODE (setPadPlayMode): a host key on the
    // selected pad's track channel plays that pad through the PAD path,
    // MONO — the newest key wins and ends the previous one (the sequencer
    // records one note at a time per pad). True when the key was taken.
    bool startPadPlayNote(int channel, int note, int velocity) {
        const int mode = (int)padPlayMode();
        const int slot = (int)uiSlot();
        const oxo::sampler::EngineConfig &config = mEngine.Config();
        if (mode == oxo::drums::kPadPlayOff
            || !oxo::sampler::EngineListensOnChannel(config.engineChannel[oxo::sampler::SlotEngine(slot)], channel)) {
            setPadPlayKey(note, false);
            return false;
        }
        const double beat = currentEventBeat();
        endPadPlayNote(beat);
        const oxo::sampler::SlotConfig &slotConfig = config.slots[slot];
        const int semitones = oxo::drums::ChromaticSemitones(note);
        mEngine.PadNoteOn(slot, velocity, semitones);
        if (liveStepRecord() && oxo::sampler::SlotHasUsableAudio(slotConfig) && oxo::sampler::SlotAudible(config, slot)) {
            recordLiveHit(slot, beat, oxo::drums::kPadPlayChromatic, semitones);
        }
        mPadPlayNote.note = note;
        mPadPlayNote.slot = slot;
        mPadPlayNote.semitones = semitones;
        setPadPlayKey(note, true);
        return true;
    }

    // Render thread. True when `note` was a PAD PLAY key: its off releases
    // the pad if it is still the sounding one, and never reaches the routed
    // pads (a key the newest one replaced has nothing left to release).
    bool releasePadPlayNote(int note) {
        if (!padPlayKey(note)) return false;
        setPadPlayKey(note, false);
        if (mPadPlayNote.note == note) endPadPlayNote(currentEventBeat());
        return true;
    }

    void endPadPlayNote(double beat) {
        if (mPadPlayNote.note < 0) return;
        releaseLiveHit(mPadPlayNote.slot, beat);
        mEngine.PadNoteOff(mPadPlayNote.slot, mPadPlayNote.semitones);
        mPadPlayNote.note = -1;
    }

    bool padPlayKey(int note) const {
        return ((mPadPlayKeys[(note >> 6) & 1] >> (note & 63)) & 1u) != 0;
    }
    void setPadPlayKey(int note, bool held) {
        const uint64_t bit = (uint64_t)1 << (note & 63);
        uint64_t &word = mPadPlayKeys[(note >> 6) & 1];
        word = held ? (word | bit) : (word & ~bit);
    }

    int remapIncomingMIDIChannel(int channel) const {
        const int capture = mIncomingMIDICaptureRuntime->channel.load(std::memory_order_relaxed);
        if (capture >= 0) {
            return capture & 0x0F;
        }
        return channel & 0x0F;
    }

    void consumeIncomingMIDICaptureCutRequest() {
        const uint32_t token =
            mIncomingMIDICaptureRuntime->cutRequest.load(std::memory_order_acquire);
        if (token == mIncomingMIDICaptureCutSeen) return;
        mIncomingMIDICaptureCutSeen = token;
        for (int channel = 0; channel < 16; ++channel) {
            mEngine.AllNotesOff(channel);
        }
    }

    // MIDI IN Capture held-note table (render thread only): bit c of entry n
    // = host note n currently held on DELIVERED channel c (post-remap).
    // Sequencer events never enter it (applyIncomingCaptureRemap = false).
    // VST3 note: the engine does its own remap + held table in collectEvents
    // and never sets this kernel's capture channel, so the release below is
    // inert there — the tracking is just unused writes.
    void trackHostHeldNote(int channel, int note, bool held) {
        const uint16_t bit = (uint16_t)(1u << (channel & 0x0F));
        if (held) {
            mHostHeldNoteChannels[note & 0x7F] |= bit;
        } else {
            mHostHeldNoteChannels[note & 0x7F] &= (uint16_t)~bit;
        }
    }

    // Capture channel changed (slot switch, channel knob, toggle): release
    // the host notes still held on their OLD delivered channel, or their
    // note-offs land remapped on the NEW one and the voices stick. Targeted
    // note-offs — sequencer voices are never in the held table.
    void releaseHostHeldNotesOnCaptureChannelChange() {
        const int32_t capture =
            mIncomingMIDICaptureRuntime->channel.load(std::memory_order_relaxed);
        if (capture == mHeldTableCaptureChannel) return;
        mHeldTableCaptureChannel = capture;
        for (int note = 0; note < 128; ++note) {
            uint16_t mask = mHostHeldNoteChannels[note];
            if (mask == 0) continue;
            mHostHeldNoteChannels[note] = 0;
            for (int channel = 0; channel < 16 && mask != 0; ++channel) {
                const uint16_t bit = (uint16_t)(1u << channel);
                if ((mask & bit) == 0) continue;
                mask &= (uint16_t)~bit;
                mEngine.NoteOff(channel, note);
            }
        }
    }

    struct SlotSampleBox {
        std::vector<float> samples;
        double sampleRate = 0.0;
        int channels = 1;
        int interpolation = oxo::sampler::kInterpHermite;
        bool inPlace = false; // SamplerEngine::ReplaceSlotSampleAudio, see loadSlotSample
    };
    
    struct PatternBox {
        oxo::engine::ConfigSnapshot snapshot;
        bool launch = false;
        double gridBeats = 0.0;
    };

    struct SequencerMailbox {
        std::atomic<PatternBox*> pending[oxo::sampler::kEngineCount] = {};
        std::atomic<PatternBox*> retired[oxo::sampler::kEngineCount] = {};
    };

    struct SequencerRuntime {
        std::atomic<int32_t> enabled { 1 };
        std::atomic<uint32_t> resyncRequest { 0 };
        std::atomic<uint32_t> resyncSeen { 0 };
        std::atomic<uint32_t> resyncIfPlayingRequest { 0 };
        uint32_t resyncIfPlayingSeen = 0; // render thread only
        std::atomic<int64_t> playhead[oxo::sampler::kEngineCount] = {};
        std::atomic<double> launchProgress[oxo::sampler::kEngineCount] = {};
        std::atomic<uint32_t> launchesApplied[oxo::sampler::kEngineCount] = {};
        std::atomic<uint32_t> launchesCancelled[oxo::sampler::kEngineCount] = {};
        std::atomic<uint32_t> cancelLaunchRequest[oxo::sampler::kEngineCount] = {};
        uint32_t cancelLaunchSeen[oxo::sampler::kEngineCount] = {}; // render thread only
        std::atomic<int32_t> resyncArmed { 0 };
        std::atomic<double> measureProgress { 0.0 };
    };

    struct ConfigBox {
        std::vector<int32_t> values;
    };

    struct MidiMapBox {
        int32_t cc[oxo::sampler::kMidiMapElementCount] = {};
    };

    struct ElementEditTable {
        std::atomic<int32_t> value[oxo::sampler::kSlotCount][oxo::sampler::kMidiMapElementCount];
        std::atomic<uint64_t> dirty[oxo::sampler::kSlotCount];
    };

    struct MidiCCChangeMailbox {
        static constexpr uint32_t capacity = 1024;
        std::atomic<uint32_t> readIndex { 0 };
        std::atomic<uint32_t> writeIndex { 0 };
        int32_t events[capacity];
    };

    // UI -> render: editor edits awaiting their host echo (expectAutomationEcho).
    struct AutomationEchoMailbox {
        static constexpr uint32_t capacity = 64;
        std::atomic<uint32_t> readIndex { 0 };
        std::atomic<uint32_t> writeIndex { 0 };
        int32_t events[capacity];
    };

    struct DrumsEditTable {
        std::atomic<int32_t> value[oxo::drums::kDrumsAutoParamCount];
        std::atomic<uint64_t> dirty[oxo::drums::kDrumsAutoDirtyWordCount];
        std::atomic<int32_t> currentScene { 0 };
        std::atomic<int32_t> currentPattern[oxo::sampler::kEngineCount];
    };

    struct DrumsEchoEvent {
        int32_t index = 0;
        int32_t value = 0;
    };

    struct DrumsAutomationEchoMailbox {
        static constexpr uint32_t capacity = 64;
        std::atomic<uint32_t> readIndex { 0 };
        std::atomic<uint32_t> writeIndex { 0 };
        DrumsEchoEvent events[capacity];
    };

    struct MidiCCRuntime {
        std::atomic<int32_t> lastSeen { 0 };
    };

    // Scene indices only (0..7) — small on purpose: a queue this shallow
    // cannot bank up a pile of stale launches while nobody drains it.
    struct SceneLaunchMailbox {
        static constexpr uint32_t capacity = 8;
        std::atomic<uint32_t> readIndex { 0 };
        std::atomic<uint32_t> writeIndex { 0 };
        int32_t scenes[capacity];
    };

    struct AuditionRequestBox {
        bool start = false;
        int32_t slotIndex = 0;
        int32_t startSample = 0;
        int32_t endSample = 0;
        int32_t gainDb = 0;
        bool followEditorLoop = false;
    };

    struct InputCaptureCommand {
        int32_t slotIndex = 0;
        bool start = false;
    };

    struct InputCaptureMailbox {
        static constexpr uint32_t capacity = 128;
        std::atomic<uint32_t> readIndex { 0 };
        std::atomic<uint32_t> writeIndex { 0 };
        InputCaptureCommand commands[capacity];
    };

    struct RecordedCaptureBox {
        int32_t slotIndex = 0;
        int32_t channels = 1;          // 1 mono, 2 interleaved stereo
        double sampleRate = 44100.0;   // the host rate the take was captured at
        std::vector<float> samples;    // frames * channels values
    };

    // Render-thread only (written by the AU render block, read by process()).
    struct TransportState {
        int32_t moving = 0;
        int32_t wasMoving = 0;
    };

    struct AuditionMonitorRuntime {
        std::atomic<float> gain { 1.0f };
    };

    struct OutputRoutingRuntime {
        std::atomic<bool> bypassIndividual { false };
    };

    struct VoiceTuningRuntime {
        std::atomic<int32_t> values[oxo::sampler::kVoiceTuningBufferCount] = {};
        std::atomic<uint32_t> generation { 0 };
    };

    struct InputRuntimeState {
        std::atomic<int32_t> captureMode { 1 };
        std::atomic<float> captureGain { 0.0f };
        std::atomic<float> monitorLevel { 0.0f };
        std::atomic<float> meterDb { -96.0f };
        std::atomic<float> meterPeakDbSinceRead { -96.0f };
        // INPUT SYNC: grid in quarter bars (main -> render) and the Rec
        // button's state / progress (render -> 30 Hz poll).
        std::atomic<int32_t> syncQuantumQuarterBars { 4 };
        std::atomic<int32_t> syncState { 0 };
        std::atomic<float> syncPhase { 0.0f };
        std::atomic<float> barPhase { -1.0f };
    };

    struct SlotPreviewEvent {
        int32_t slotIndex = 0;
        int32_t note = 60;
        bool noteOn = false;
        // PAD path (PadNoteOn / PadNoteOff by slot, velocity in `note`):
        // the pads panel's taps, untransposed, kPadChannel voices.
        bool pad = false;
        bool stop = false;
    };

    struct LiveRecordRuntime {
        static constexpr uint32_t capacity = 256;
        std::atomic<int32_t> enabled { 0 };
        std::atomic<uint32_t> readIndex { 0 };
        std::atomic<uint32_t> writeIndex { 0 };
        RecordedHit hits[capacity];
    };
    struct HeldHit {
        RecordedHit hit;
        double boundaryBeat = 0.0;
    };
    // A recorded hit whose key / pad is still down (render thread only).
    struct RecordingNote {
        bool active = false;
        RecordedHit hit;          // engine, pad, globalStep of its start
        double startBeat = 0.0;   // its quantized boundary
        double stepBeats = 0.25;
        int32_t length = 1;       // the last length handed out
    };
    struct RecordingNotes {
        RecordingNote slots[oxo::sampler::kSlotCount];
        int activeCount = 0;
    };
    static constexpr int kHeldHitCapacity = 64;

    struct SlotPreviewMailbox {
        static constexpr uint32_t capacity = 128;
        std::atomic<uint32_t> readIndex { 0 };
        std::atomic<uint32_t> writeIndex { 0 };
        SlotPreviewEvent events[capacity];
    };

    // Heap-allocated like every other main<->render channel: an atomic member
    // in the kernel itself would make the type non-copyable, which Swift C++
    // interop needs.
    struct PitchBendRuntime {
        std::atomic<uint32_t> resetRequest { 0 };
    };

    struct IncomingMIDICaptureRuntime {
        std::atomic<int32_t> channel { -1 };
        std::atomic<uint32_t> cutRequest { 0 };
    };

    // Audio editor MIDI capture: the play range as ONE word (start << 32 |
    // end, frames of slot 0's sample) so a selection change lands atomically;
    // -1 = off (host notes reach the sampler as usual).
    struct EditorMidiCaptureRuntime {
        std::atomic<int64_t> range { -1 };
        std::atomic<int32_t> loop { 0 };
        std::atomic<float> playhead { -1.0f };
    };

    struct SlotActivityRuntime {
        std::atomic<uint64_t> heldMask[oxo::sampler::SlotMask::kWordCount] = {};
        std::atomic<uint64_t> latchMask[oxo::sampler::SlotMask::kWordCount] = {};
    };

    struct UiSlotRuntime {
        std::atomic<int32_t> slot { 0 };
        std::atomic<int32_t> layer { 0 }; // the round-robin layer the panel shows
        // One-shot request "next trigger of slot S plays layer L":
        // bit 16 set | slot << 8 | layer; 0 = none. Consumed by process().
        std::atomic<int32_t> nextLayerRequest { 0 };
        std::atomic<int32_t> padPlayMode { 0 }; // oxo::drums::PadPlayMode
        std::atomic<int32_t> analyzerTrack { -1 }; // setAnalyzerTrack: -1 = the slot
    };
    // The PAD PLAY key sounding (render thread), note -1 = none: its pad
    // and semitones, so its off finds the voice wherever the selection went.
    struct PadPlayNote {
        int note = -1;
        int slot = 0;
        int semitones = 0;
    };

    // The UI slot's voice read positions (sample frames, -1 = silent),
    // refreshed once per block for the waveform's voice playheads, and its
    // EQ LFO offset (octaves) for the EQ dialog's curve. Relaxed stores per
    // block; the 30 Hz poll reads them.
    struct VoicePlayheadRuntime {
        std::atomic<float> position[oxo::sampler::kVoicesPerSlot];
        std::atomic<float> eqLfoOctaves{0.0f};
        VoicePlayheadRuntime() {
            for (auto &p : position) p.store(-1.0f, std::memory_order_relaxed);
        }
    };
    
    // Heap-allocated (and deliberately never freed: lives as long as the
    // extension process) so the kernel type stays copyable for Swift/C++
    // interop despite the atomics.
    struct SampleMailbox {
        // One pair per (slot, ROUND-ROBIN layer): a layer is loaded / cleared
        // on its own, the others keep playing from their boxes.
        std::atomic<SlotSampleBox*> pending[oxo::sampler::kSlotCount][oxo::sampler::kMaxSampleLayers] = {};
        std::atomic<SlotSampleBox*> retired[oxo::sampler::kSlotCount][oxo::sampler::kMaxSampleLayers] = {};
        std::atomic<SlotSampleBox*> pendingPreview = {}; // the browser's preview sample
        std::atomic<SlotSampleBox*> retiredPreview = {};
        std::atomic<ConfigBox*> pendingConfig = {};
        std::atomic<ConfigBox*> retiredConfig = {};
        std::atomic<MidiMapBox*> pendingMidiMap = {};
        std::atomic<MidiMapBox*> retiredMidiMap = {};
        std::atomic<AuditionRequestBox*> pendingAudition = {};
        std::atomic<AuditionRequestBox*> retiredAudition = {};
        std::atomic<RecordedCaptureBox*> pendingRecordedCapture = {};
        std::atomic<RecordedCaptureBox*> retiredRecordedCapture = {};
    };
    
    // Render thread, top of process(). On the transport's falling edge every
    // note is cut: a note whose off never arrived (host stopped mid-note, a
    // controller unplugged, a dropped event) must not ring on into the next
    // start. Audition is a UI preview, unrelated to the transport, so it
    // survives. A running capture ends too (the take lands like a normal
    // stop): a recording punched in over MIDI would otherwise roll on with
    // the host stopped, its Rec button lit. The record mirror clears the UI
    // even when the take was empty and nothing is published.
    void consumeTransportState() {
        const int32_t moving = mTransportState->moving;
        if (moving == mTransportState->wasMoving) return;
        mTransportState->wasMoving = moving;
        if (moving != 0) return;
        mEngine.KillAllNotes();
        // A take armed on the grid but not started dies with the transport.
        mSyncArmStart = false;
        if (mCaptureActive) {
            finishInputCapture(true);
            enqueueMidiCCChangeEventFromRender({0, oxo::sampler::kMidiMapRecord, 0});
        }
        clearCaptureSync();
    }

    // MARK: - INPUT SYNC (render thread)
    //
    // INPUT SYNC quantizes Rec to the host's grid (a fraction of a bar,
    // `syncQuantumQuarterBars`), Ableton style: a CLICK arms the start on the
    // next grid step, the next click arms the end on the next grid step (a
    // click while still waiting for the start cancels). The take's length is
    // then fixed in frames from the tempo, so the loop is sample-exact
    // regardless of where the stop request fell inside a buffer. Without a
    // valid host time (stopped transport, no tempo) a start click is IGNORED;
    // a take that loses its clock mid-way ends / fires right away (see
    // pendingSyncFrameInSegment). The UI sends the same start / stop commands as INPUT ON
    // (click 1 = start, click 2 = stop); the CC path toggles here.

    bool captureSyncMode() const {
        const int32_t mode = normalizeInputCaptureMode(mInputRuntimeState->captureMode.load(std::memory_order_relaxed));
        return mode == kInputCaptureModeSync || mode == kInputCaptureModeSelfSync;
    }

    void toggleCaptureClick(int32_t slotIndex, bool fromCC) {
        if (mSyncArmStart || mCaptureActive) {
            requestCaptureStop(slotIndex);
        } else {
            requestCaptureStart(slotIndex, fromCC);
        }
    }

    void beginHostTimeSegment(AUAudioFrameCount frameCount) {
        (void)frameCount;
        if (mHostMusicalTime->newBuffer != 0) {
            mHostMusicalTime->newBuffer = 0;
            mHostBufferCursor = 0;
        }
    }

    bool hostTimeValid() const {
        return mHostMusicalTime->valid != 0 && mHostMusicalTime->tempo > 0.0
            && mHostMusicalTime->barBeats > 0.0 && mSampleRate > 0.0;
    }

    double hostBeatsPerSample() const {
        return mHostMusicalTime->tempo / 60.0 / mSampleRate;
    }

    bool captureSyncEngaged() const {
        return captureSyncMode() && hostTimeValid();
    }

    double syncQuantumBeats() const {
        const int quarterBars = mInputRuntimeState->syncQuantumQuarterBars.load(std::memory_order_relaxed);
        return mHostMusicalTime->barBeats * (double)quarterBars / 4.0;
    }

    // Beat at frame `frame` of the current segment.
    double segmentBeat(int64_t frame) const {
        return mHostMusicalTime->beat + (double)(mHostBufferCursor + frame) * hostBeatsPerSample();
    }

    // The beat of a host event dispatched BEFORE its segment's process: on
    // a new host buffer the cursor still holds the previous buffer's total
    // (beginHostTimeSegment resets it), so the buffer's own beat is the
    // segment start then.
    double currentEventBeat() const {
        return mHostMusicalTime->newBuffer != 0 ? mHostMusicalTime->beat : segmentBeat(0);
    }

    // Render thread. Snaps a pad hit to its engine's grid; held until the
    // boundary is rendered (flushRecordedHits), pushed at once when behind.
    // `playMode` / `playValue` = what a PAD PLAY MODE key played (RecordedHit).
    void recordLiveHit(int slot, double beat, int playMode = oxo::drums::kPadPlayOff, int playValue = 0) {
        if (slot < 0 || slot >= oxo::sampler::kSlotCount) return;
        if (!(mTransportState->moving != 0 && hostTimeValid())) return;
        const int engine = oxo::sampler::SlotEngine(slot);
        long long globalStep = 0;
        double boundaryBeat = 0.0;
        double stepBeats = 0.25;
        if (!mPlay->Sequencer(engine).QuantizeBeat(beat, globalStep, boundaryBeat, &stepBeats)) return;
        HeldHit hit;
        hit.hit.engine = engine;
        hit.hit.pad = oxo::sampler::SlotPad(slot);
        hit.hit.globalStep = globalStep;
        hit.hit.playMode = playMode;
        hit.hit.playValue = playValue;
        hit.boundaryBeat = boundaryBeat;
        releaseLiveHit(slot, beat); // a retrigger ends the previous take of the pad
        RecordingNote &note = mRecordingNotes->slots[slot];
        note.active = true;
        note.hit = hit.hit;
        note.startBeat = boundaryBeat;
        note.stepBeats = stepBeats > 0.0 ? stepBeats : 0.25;
        note.length = 1;
        mRecordingNotes->activeCount += 1;
        if (boundaryBeat <= beat + 1.0e-9) {
            pushRecordedHit(hit.hit);
        } else if (mHeldHitCount < kHeldHitCapacity) {
            mHeldHits[mHeldHitCount++] = hit;
        }
    }

    // Render thread, after the render: `renderedUpToBeat` = the segment's
    // end (or a stop = everything).
    void flushRecordedHits(double renderedUpToBeat, bool all) {
        int kept = 0;
        for (int i = 0; i < mHeldHitCount; ++i) {
            if (all || mHeldHits[i].boundaryBeat <= renderedUpToBeat + 1.0e-9) pushRecordedHit(mHeldHits[i].hit);
            else mHeldHits[kept++] = mHeldHits[i];
        }
        mHeldHitCount = kept;
        if (mRecordingNotes->activeCount <= 0) return;
        // Held takes grow with the transport; a stop / REC off ends them.
        const bool end = all || !liveStepRecord();
        for (int slot = 0; slot < oxo::sampler::kSlotCount; ++slot) {
            RecordingNote &note = mRecordingNotes->slots[slot];
            if (!note.active) continue;
            if (end) {
                note.active = false;
                mRecordingNotes->activeCount -= 1;
            } else {
                updateLiveLength(note, renderedUpToBeat);
            }
        }
    }

    // Render thread: the key / pad of `slot` went up at `beat`.
    void releaseLiveHit(int slot, double beat) {
        if (slot < 0 || slot >= oxo::sampler::kSlotCount) return;
        RecordingNote &note = mRecordingNotes->slots[slot];
        if (!note.active) return;
        updateLiveLength(note, beat);
        note.active = false;
        mRecordingNotes->activeCount -= 1;
    }

    // A host note-off: every pad the note reaches.
    void releaseLiveHits(int channel, int noteNumber, double beat) {
        if (mRecordingNotes->activeCount <= 0) return;
        int slots[oxo::sampler::kSlotCount];
        const int count = oxo::sampler::RouteNoteOn(mEngine.Config(), channel, noteNumber, slots);
        for (int i = 0; i < count; ++i) releaseLiveHit(slots[i], beat);
    }

    // The take's length at `beat` (nearest step, 1..kStepCount): handed out when it
    // moved. The start hit always went out first (its boundary lies 1.5
    // steps before a length of 2 can show).
    void updateLiveLength(RecordingNote &note, double beat) {
        const double steps = (beat - note.startBeat) / note.stepBeats;
        const int length = oxo::sampler::ClampInt((int)std::floor(steps + 0.5), 1, oxo::engine::kStepCount);
        if (length <= note.length) return;
        note.length = length;
        RecordedHit update = note.hit;
        update.length = length;
        pushRecordedHit(update);
    }

    void pushRecordedHit(const RecordedHit &hit) {
        const uint32_t write = mLiveRecordRuntime->writeIndex.load(std::memory_order_relaxed);
        const uint32_t next = (write + 1u) % LiveRecordRuntime::capacity;
        if (next == mLiveRecordRuntime->readIndex.load(std::memory_order_acquire)) return; // full: drop
        mLiveRecordRuntime->hits[write] = hit;
        mLiveRecordRuntime->writeIndex.store(next, std::memory_order_release);
    }

    // Frames from `beat` to the next grid step (0 when sitting on one, within
    // half a sample — the tolerance that keeps a step falling between two
    // segments from being skipped for a whole quantum).
    double framesToNextSyncStep(double beat) const {
        const double quantum = syncQuantumBeats();
        const double rel = beat - mHostMusicalTime->barStartBeat;
        const double beatsPerSample = hostBeatsPerSample();
        const double tolerance = 0.5 * beatsPerSample / quantum + 1e-9;
        const double next = std::ceil(rel / quantum - tolerance) * quantum;
        return (next - rel) / beatsPerSample;
    }

    size_t captureFramesForBeats(double beats) const {
        const double seconds = beats * 60.0 / mHostMusicalTime->tempo;
        const double frames = std::round(seconds * mSampleRate);
        return frames <= 0.0 ? 0 : (size_t)frames;
    }

    size_t capturedFrames() const { return mCaptureSamples->size() / 2; }

    // Called at the top of process(): the grid step the pending arm fires
    // on, as a frame of this segment, or -1. An arm that lost its host time
    // (host stopped giving beats) fires at frame 0 = "act like INPUT ON".
    int32_t pendingSyncFrameInSegment(AUAudioFrameCount frameCount) const {
        if (!mSyncArmStart) return -1;
        if (!captureSyncEngaged()) return 0;
        const double frames = framesToNextSyncStep(segmentBeat(0));
        if (frames >= (double)frameCount - 0.5) return -1;
        const double rounded = std::floor(frames + 0.5);
        return rounded <= 0.0 ? 0 : (int32_t)rounded;
    }

    // The armed start lands: begin the take.
    void fireSyncStep() {
        if (!mSyncArmStart) return;
        mSyncArmStart = false;
        beginInputCapture(mSyncArmSlotIndex);
        if (!mCaptureActive) return;
        mCaptureStartedByCC = mSyncArmStartedByCC;
        if (mSyncArmStartedByCC) {
            enqueueMidiCCChangeEventFromRender({0, oxo::sampler::kMidiMapRecord, 1});
        }
    }

    // Press: INPUT SYNC with a live host clock arms the start on the grid;
    // INPUT SYNC with the host stopped (no beats) ignores the press; INPUT
    // ON starts right now.
    void requestCaptureStart(int32_t slotIndex, bool fromCC) {
        if (slotIndex < 0 || slotIndex >= oxo::sampler::kSlotCount) return;
        if (normalizeInputCaptureMode(mInputRuntimeState->captureMode.load(std::memory_order_relaxed))
                == kInputCaptureModeOff) return;
        if (mCaptureActive || mSyncArmStart) return;
        if (captureSyncMode()) {
            if (!hostTimeValid()) return;
            mSyncArmStart = true;
            mSyncArmSlotIndex = slotIndex;
            mSyncArmStartedByCC = fromCC;
            return;
        }
        beginInputCapture(slotIndex);
        mCaptureStartedByCC = fromCC;
        if (mCaptureActive && fromCC) {
            enqueueMidiCCChangeEventFromRender({0, oxo::sampler::kMidiMapRecord, 1});
        }
    }

    // Stop: a running take under INPUT SYNC ends on the next grid step (its
    // final length is fixed in frames now, from the current beat); a take
    // still waiting for its start is cancelled; a free-running take ends
    // right now.
    void requestCaptureStop(int32_t slotIndex) {
        if (mSyncArmStart) {
            if (slotIndex == mSyncArmSlotIndex) clearCaptureSync();
            return;
        }
        if (!mCaptureActive || slotIndex != mCaptureSlotIndex) return;
        if (captureSyncEngaged()) {
            if (mCaptureTargetFrames != 0) return; // already ending on the grid
            const double frames = framesToNextSyncStep(segmentBeat(0));
            const size_t remaining = captureFramesForBeats(frames * hostBeatsPerSample());
            mCaptureTargetFrames = std::max(capturedFrames() + remaining, (size_t)1);
            if (capturedFrames() >= mCaptureTargetFrames) endInputCapture();
            return;
        }
        endInputCapture();
    }

    // Every way a take ends goes through here so the CC mirror (Rec button
    // on the UI) follows CC-started takes only.
    void endInputCapture() {
        if (!mCaptureActive) return;
        const bool byCC = mCaptureStartedByCC;
        finishInputCapture(true);
        if (byCC) {
            enqueueMidiCCChangeEventFromRender({0, oxo::sampler::kMidiMapRecord, 0});
        }
    }

    void clearCaptureSync() {
        mSyncArmStart = false;
        mSyncArmStartedByCC = false;
        mSyncArmSlotIndex = -1;
        mCaptureTargetFrames = 0;
        mCaptureStartedByCC = false;
    }

    void publishCaptureSyncState(AUAudioFrameCount frameCount) {
        int32_t state = kCaptureSyncIdle;
        float phase = 0.0f;
        if (mSyncArmStart) {
            state = kCaptureSyncArmedStart;
            if (captureSyncEngaged()) {
                const double quantum = syncQuantumBeats();
                const double rel = segmentBeat((int64_t)frameCount) - mHostMusicalTime->barStartBeat;
                double inStep = std::fmod(rel, quantum);
                if (inStep < 0.0) inStep += quantum;
                phase = (float)(inStep / quantum);
            }
        } else if (mCaptureActive && mCaptureTargetFrames != 0) {
            state = kCaptureSyncArmedStop;
            phase = (float)std::min(1.0, (double)capturedFrames() / (double)mCaptureTargetFrames);
        } else if (mCaptureActive) {
            state = kCaptureSyncRecording;
        }
        float barPhase = -1.0f;
        if (mCaptureActive && hostTimeValid()) {
            const double barBeats = mHostMusicalTime->barBeats;
            double inBar = std::fmod(segmentBeat((int64_t)frameCount) - mHostMusicalTime->barStartBeat, barBeats);
            if (inBar < 0.0) inBar += barBeats;
            barPhase = (float)(inBar / barBeats);
        }
        mInputRuntimeState->syncState.store(state, std::memory_order_release);
        mInputRuntimeState->syncPhase.store(phase, std::memory_order_release);
        mInputRuntimeState->barPhase.store(barPhase, std::memory_order_release);
    }

    // Render thread, top of process().
    void consumePendingSamples() {
        for (int slot = 0; slot < oxo::sampler::kSlotCount; ++slot) {
            for (int layer = 0; layer < oxo::sampler::kMaxSampleLayers; ++layer) {
                SlotSampleBox *box = mMailbox->pending[slot][layer].exchange(nullptr, std::memory_order_acq_rel);
                if (box == nullptr) continue;
                oxo::sampler::SampleData sample;
                sample.samples = box->samples.data();
                sample.length = (int)box->samples.size() / std::max(box->channels, 1);
                sample.channels = box->channels >= 2 ? 2 : 1;
                sample.sampleRate = box->sampleRate;
                sample.interpolation = box->interpolation;
                if (box->inPlace) mEngine.ReplaceSlotSampleAudio(slot, layer, sample);
                else mEngine.LoadSlotSampleLayer(slot, layer, sample);
                SlotSampleBox *old = mActiveSamples[slot][layer];
                mActiveSamples[slot][layer] = box;
                // The retired slot is empty here: every publish is preceded by a
                // collect on the main thread.
                mMailbox->retired[slot][layer].store(old, std::memory_order_release);
            }
        }
        // The UI picked a round-robin layer: the pad's next trigger plays it.
        const int32_t request = mUiSlotRuntime->nextLayerRequest.exchange(0, std::memory_order_acq_rel);
        if (request != 0) mEngine.SetSlotNextLayer((request >> 8) & 0xFF, request & 0xFF);
        if (SlotSampleBox *box = mMailbox->pendingPreview.exchange(nullptr, std::memory_order_acq_rel)) {
            oxo::sampler::SampleData sample;
            sample.samples = box->samples.data();
            sample.length = (int)box->samples.size() / std::max(box->channels, 1);
            sample.channels = box->channels >= 2 ? 2 : 1;
            sample.sampleRate = box->sampleRate;
            sample.interpolation = box->interpolation;
            mEngine.SetPreviewSample(sample);
            SlotSampleBox *old = mActivePreviewSample;
            mActivePreviewSample = box;
            mMailbox->retiredPreview.store(old, std::memory_order_release);
        }
    }
    
    // Render thread. Pattern boxes per engine + the enabled flag + resync.
    void consumePendingPatterns() {
        for (int e = 0; e < oxo::sampler::kEngineCount; ++e) {
            const uint32_t cancel = mSequencerRuntime->cancelLaunchRequest[e].load(std::memory_order_acquire);
            if (cancel != mSequencerRuntime->cancelLaunchSeen[e]) {
                mSequencerRuntime->cancelLaunchSeen[e] = cancel;
                mPlay->Sequencer(e).CancelLaunch();
            }
            PatternBox *box = mSequencerMailbox->pending[e].exchange(nullptr, std::memory_order_acq_rel);
            if (box == nullptr) continue;
            oxo::drums::PadSequencer &sequencer = mPlay->Sequencer(e);
            if (box->launch) {
                sequencer.ArmLaunch(box->snapshot, box->gridBeats);
            } else {
                sequencer.SetConfig(box->snapshot);
            }
            int recentSwing = 0;
            const long long window = (long long)(oxo::sampler::kMidiMapReassertSeconds * mSampleRate);
            if (mRecentDrumsAutomation->RecentValue(oxo::drums::kDrumsAutoSwing, mRenderSampleTime, window, recentSwing)) {
                sequencer.SetSwingPercent(recentSwing);
            }
            // The sequencer COPIED the snapshot: the box is done, retire it
            // for the next publish to reclaim (the retired slot is empty
            // here, every publish collects first).
            mSequencerMailbox->retired[e].store(box, std::memory_order_release);
        }
        mPlay->SetSequencerEnabled(mSequencerRuntime->enabled.load(std::memory_order_acquire) != 0);
        const uint32_t resync = mSequencerRuntime->resyncRequest.load(std::memory_order_acquire);
        bool arm = resync != mSequencerRuntime->resyncSeen.load(std::memory_order_relaxed);
        if (arm) mSequencerRuntime->resyncSeen.store(resync, std::memory_order_relaxed);
        const uint32_t resyncIfPlaying = mSequencerRuntime->resyncIfPlayingRequest.load(std::memory_order_acquire);
        if (resyncIfPlaying != mSequencerRuntime->resyncIfPlayingSeen) {
            mSequencerRuntime->resyncIfPlayingSeen = resyncIfPlaying;
            if (mTransportState->moving != 0 && hostTimeValid()) arm = true;
        }
        if (arm) {
            for (int e = 0; e < oxo::sampler::kEngineCount; ++e) mPlay->Sequencer(e).ArmResync();
            mSequencerRuntime->resyncArmed.store(1, std::memory_order_relaxed);
        }
    }

    // Main thread. A ~230 KB snapshot copy per publish; the retired box of
    // the previous publish is reclaimed first.
    bool publishPattern(int32_t engine, const oxo::engine::ConfigSnapshot &snapshot, bool launch,
                        double gridBeats) {
        if (engine < 0 || engine >= oxo::sampler::kEngineCount) return false;
        auto *box = new PatternBox();
        box->snapshot = snapshot;
        box->launch = launch;
        box->gridBeats = gridBeats;
        delete mSequencerMailbox->pending[engine].exchange(box, std::memory_order_acq_rel);
        delete mSequencerMailbox->retired[engine].exchange(nullptr, std::memory_order_acq_rel);
        return true;
    }

    // Render thread, right after consumePendingSamples().
    void consumePendingConfig() {
        ConfigBox *box = mMailbox->pendingConfig.exchange(nullptr, std::memory_order_acq_rel);
        if (box == nullptr) return;
        oxo::sampler::EngineConfig config;
        if (oxo::sampler::DecodeConfigBuffer(box->values.data(), (int32_t)box->values.size(), config)) {
            mEngine.SetConfig(config);
            // The pushed config's mapped fields lag the CC stream by up to
            // one UI poll: re-assert recent CC values before rendering so a
            // knob drag can't stomp an active gate sequence. Overridden
            // fields are mirrored back so the UI model re-syncs.
            const long long window =
                (long long)(oxo::sampler::kMidiMapReassertSeconds * mSampleRate);
            oxo::sampler::MidiMapChange changes[oxo::sampler::kSlotCount * oxo::sampler::kMidiMapElementCount];
            const int changed = oxo::sampler::ReassertRecentCCs(
                mEngine.MutableConfig(), mMidiMappings, mRecentMappedCCs,
                mRenderSampleTime, window, changes, (int)uiSlot());
            for (int i = 0; i < changed; ++i) {
                enqueueMidiCCChangeEventFromRender(changes[i]);
            }
            oxo::drums::DrumsAutoChange globalCCChanges[oxo::sampler::kMidiMapElementCount];
            const int globalReasserted = oxo::drums::ReassertRecentGlobalCCs(
                mEngine.MutableConfig(), mMidiMappings, mRecentMappedCCs,
                mRenderSampleTime, window, globalCCChanges);
            for (int i = 0; i < globalReasserted; ++i) {
                const int idx = globalCCChanges[i].index;
                if (oxo::drums::IsDrumsAutoTrackParam(idx)
                    && oxo::drums::DrumsAutoTrackField(idx) == oxo::drums::kDrumsTrackFieldLevel) {
                    mEngine.RefreshEngineLevelGain(oxo::drums::DrumsAutoTrackEngine(idx));
                }
                recordDrumsEditFromRender(idx, globalCCChanges[i].value);
            }
            // Host AUTOMATION of the element parameters is the same story with
            // a different transport (VST3 only; nothing records these on iOS).
            const int automated = oxo::sampler::ReassertRecentAutomation(
                mEngine.MutableConfig(), *mRecentAutomation, mRenderSampleTime, window, changes);
            for (int i = 0; i < automated; ++i) {
                enqueueMidiCCChangeEventFromRender(changes[i]);
            }
            oxo::drums::DrumsAutoChange drumsChanges[oxo::drums::kDrumsAutoParamCount];
            const int drumsAutomated = oxo::drums::ReassertRecentDrumsConfigAutomation(
                mEngine.MutableConfig(), *mRecentDrumsAutomation, mRenderSampleTime, window, drumsChanges);
            for (int i = 0; i < drumsAutomated; ++i) {
                if (oxo::drums::IsDrumsAutoTrackParam(drumsChanges[i].index)
                    && oxo::drums::DrumsAutoTrackField(drumsChanges[i].index) == oxo::drums::kDrumsTrackFieldLevel) {
                    mEngine.RefreshEngineLevelGain(oxo::drums::DrumsAutoTrackEngine(drumsChanges[i].index));
                }
                recordDrumsEditFromRender(drumsChanges[i].index, drumsChanges[i].value);
            }
        }
        mMailbox->retiredConfig.store(box, std::memory_order_release);
    }

    // Render thread, right after consumePendingConfig().
    void consumePendingMidiMap() {
        MidiMapBox *box = mMailbox->pendingMidiMap.exchange(nullptr, std::memory_order_acq_rel);
        if (box == nullptr) return;
        for (int i = 0; i < oxo::sampler::kMidiMapElementCount; ++i) {
            mMidiMappings.cc[i] = (int)box->cc[i];
        }
        // Recorded re-assert values refer to the OLD element->CC table.
        mRecentMappedCCs.Clear();
        std::fill_n(mLastCC7, 128, (uint8_t)0);
        mMailbox->retiredMidiMap.store(box, std::memory_order_release);
    }

    // Render thread: copies the UI's table into the engine once per edit.
    void consumeVoiceTuning() {
        const uint32_t generation = mVoiceTuningRuntime->generation.load(std::memory_order_acquire);
        if (generation == mVoiceTuningGenerationSeen) return;
        mVoiceTuningGenerationSeen = generation;
        int32_t values[oxo::sampler::kVoiceTuningBufferCount];
        for (int i = 0; i < oxo::sampler::kVoiceTuningBufferCount; ++i) {
            values[i] = mVoiceTuningRuntime->values[i].load(std::memory_order_relaxed);
        }
        oxo::sampler::VoiceTuningConfig tuning;
        if (oxo::sampler::DecodeVoiceTuningBuffer(values, oxo::sampler::kVoiceTuningBufferCount, tuning)) {
            mEngine.SetVoiceTuning(tuning);
        }
    }

    void publishLastCCSeenFromRender(int channel, int ccNumber) {
        mLastCCSeenCounter = (mLastCCSeenCounter + 1) & 0x7FFF;
        const int32_t encoded = (mLastCCSeenCounter << 16)
            | ((channel & 0x0F) << 8) | (ccNumber & 0x7F);
        mMidiCCRuntime->lastSeen.store(encoded, std::memory_order_release);
    }

    void recordDrumsEditFromRender(int index, int value) {
        if (!oxo::drums::IsActiveDrumsAutoParam(index)) return;
        mDrumsEdits->value[index].store((int32_t)value, std::memory_order_relaxed);
        mDrumsEdits->dirty[index / 64].fetch_or(1ull << (index % 64), std::memory_order_release);
    }

    void enqueueMidiCCChangeEventFromRender(const oxo::sampler::MidiMapChange &change) {
        if (!oxo::sampler::IsAbsoluteMidiMapElement(change.element)
            && change.slotIndex >= 0 && change.slotIndex < oxo::sampler::kSlotCount
            && change.element >= 0 && change.element < oxo::sampler::kMidiMapElementCount) {
            mElementEdits->value[change.slotIndex][change.element].store(change.value, std::memory_order_relaxed);
            mElementEdits->dirty[change.slotIndex].fetch_or(1ull << change.element, std::memory_order_release);
        }
        const uint32_t write = mMidiCCChangeMailbox->writeIndex.load(std::memory_order_relaxed);
        const uint32_t nextWrite = (write + 1u) % MidiCCChangeMailbox::capacity;
        const uint32_t read = mMidiCCChangeMailbox->readIndex.load(std::memory_order_acquire);
        if (nextWrite == read) {
            // Queue full (UI closed or stalled): drop. The engine already
            // applied the value; the UI model converges on the next event.
            return;
        }
        static_assert(oxo::sampler::kMidiMapElementCount <= 64,
                      "the mapped-change encoding packs the element in 6 bits");
        const int32_t encoded =
            ((int32_t)(change.slotIndex * 64 + change.element) << 12)
            | (int32_t)(change.value + 2048);
        mMidiCCChangeMailbox->events[write] = encoded;
        mMidiCCChangeMailbox->writeIndex.store(nextWrite, std::memory_order_release);
    }

    void enqueueSceneLaunchRequestFromRender(int sceneIndex) {
        const uint32_t write = mSceneLaunchMailbox->writeIndex.load(std::memory_order_relaxed);
        const uint32_t nextWrite = (write + 1u) % SceneLaunchMailbox::capacity;
        const uint32_t read = mSceneLaunchMailbox->readIndex.load(std::memory_order_acquire);
        if (nextWrite == read) {
            // Nobody is draining (AUv3 without a UI, or a stalled one): drop
            // rather than replay a burst of launches later.
            return;
        }
        mSceneLaunchMailbox->scenes[write] = (int32_t)sceneIndex;
        mSceneLaunchMailbox->writeIndex.store(nextWrite, std::memory_order_release);
    }

    bool enqueueSlotPreviewEvent(int32_t slotIndex, int32_t note, bool noteOn, bool pad = false, bool stop = false) {
        if (slotIndex < 0 || slotIndex >= oxo::sampler::kSlotCount) return false;
        note = oxo::sampler::ClampInt((int)note, 0, 127);

        const uint32_t write = mSlotPreviewMailbox->writeIndex.load(std::memory_order_relaxed);
        const uint32_t nextWrite = (write + 1u) % SlotPreviewMailbox::capacity;
        const uint32_t read = mSlotPreviewMailbox->readIndex.load(std::memory_order_acquire);
        if (nextWrite == read) {
            // Queue full: drop this edge (rare under normal UI press/release).
            return false;
        }

        SlotPreviewEvent event;
        event.slotIndex = slotIndex;
        event.note = note;
        event.pad = pad;
        event.noteOn = noteOn;
        event.stop = stop;
        mSlotPreviewMailbox->events[write] = event;
        mSlotPreviewMailbox->writeIndex.store(nextWrite, std::memory_order_release);
        return true;
    }

    // Render thread, after the preview events (a select posts sample ->
    // config -> audition start; this order keeps the fresh sample audible).
    void consumePendingAuditionRequest() {
        AuditionRequestBox *request = mMailbox->pendingAudition.exchange(nullptr, std::memory_order_acq_rel);
        if (request == nullptr) return;
        mAuditionFollowsEditorLoop = request->start && request->followEditorLoop;
        if (!request->start) {
            mEngine.StopAudition();
        } else {
            mEngine.StartAudition(
                (int)request->slotIndex,
                (int)request->startSample,
                (int)request->endSample,
                (int)request->gainDb,
                1.0,
                mAuditionFollowsEditorLoop && mEditorMidiCaptureRuntime->loop.load(std::memory_order_relaxed) != 0);
        }
        mMailbox->retiredAudition.store(request, std::memory_order_release);
    }

    bool enqueueInputCaptureCommand(int32_t slotIndex, bool start) {
        if (slotIndex < 0 || slotIndex >= oxo::sampler::kSlotCount) return false;

        const uint32_t write = mInputCaptureMailbox->writeIndex.load(std::memory_order_relaxed);
        const uint32_t nextWrite = (write + 1u) % InputCaptureMailbox::capacity;
        const uint32_t read = mInputCaptureMailbox->readIndex.load(std::memory_order_acquire);
        if (nextWrite == read) {
            return false;
        }

        InputCaptureCommand command;
        command.slotIndex = slotIndex;
        command.start = start;
        mInputCaptureMailbox->commands[write] = command;
        mInputCaptureMailbox->writeIndex.store(nextWrite, std::memory_order_release);
        return true;
    }

    void consumePendingInputCaptureCommands() {
        while (true) {
            const uint32_t read = mInputCaptureMailbox->readIndex.load(std::memory_order_relaxed);
            const uint32_t write = mInputCaptureMailbox->writeIndex.load(std::memory_order_acquire);
            if (read == write) return;

            const InputCaptureCommand command = mInputCaptureMailbox->commands[read];
            const uint32_t nextRead = (read + 1u) % InputCaptureMailbox::capacity;
            mInputCaptureMailbox->readIndex.store(nextRead, std::memory_order_release);

            if (command.start) {
                requestCaptureStart(command.slotIndex, false);
            } else {
                requestCaptureStop(command.slotIndex);
            }
        }
    }

    // Starts recording NOW. Callers decide when (requestCaptureStart /
    // fireSyncStep) and whether the UI must be told.
    void beginInputCapture(int32_t slotIndex) {
        const int32_t mode = normalizeInputCaptureMode(mInputRuntimeState->captureMode.load(std::memory_order_relaxed));
        if (mode == kInputCaptureModeOff) return;
        if (slotIndex < 0 || slotIndex >= oxo::sampler::kSlotCount) return;
        if (mCaptureActive) {
            finishInputCapture(true);
        }
        mCaptureActive = true;
        mCaptureSlotIndex = slotIndex;
        mCaptureIdenticalChannels = true;
        mCaptureTargetFrames = 0;
        mCaptureStartedByCC = false;
        mCaptureSamples->clear();
    }

    void finishInputCapture(bool publishFinishedRecording) {
        if (!mCaptureActive) return;
        const int32_t slotIndex = mCaptureSlotIndex;
        mCaptureActive = false;
        mCaptureSlotIndex = -1;
        mCaptureTargetFrames = 0;
        mCaptureStartedByCC = false;

        if (slotIndex < 0 || slotIndex >= oxo::sampler::kSlotCount) {
            mCaptureSamples->clear();
            return;
        }

        if (mCaptureSamples->empty()) {
            return;
        }

        std::vector<float> captured = std::move(*mCaptureSamples);
        mCaptureSamples->clear();

        // The take is captured interleaved stereo. A source whose channels
        // never differed (mono input, or a host handing us one channel) is
        // stored mono; anything else stays stereo (the Mono button is one tap
        // away). Decided on the whole take so a stereo pad that opens with a
        // mono hit is not truncated.
        int32_t channels = 2;
        if (mCaptureIdenticalChannels) {
            const size_t frames = captured.size() / 2;
            for (size_t i = 0; i < frames; ++i) captured[i] = captured[i * 2];
            captured.resize(frames);
            channels = 1;
        }

        const double captureRate = mSampleRate > 0.0 ? mSampleRate : 44100.0;
        auto *sampleBox = new SlotSampleBox();
        sampleBox->sampleRate = captureRate;
        sampleBox->channels = channels;
        sampleBox->interpolation = oxo::sampler::kInterpHermite;
        sampleBox->samples = captured;

        oxo::sampler::SampleData sample;
        sample.samples = sampleBox->samples.data();
        sample.length = (int)(sampleBox->samples.size() / (size_t)channels);
        sample.channels = channels;
        sample.sampleRate = sampleBox->sampleRate;
        sample.interpolation = oxo::sampler::kInterpHermite;
        // The take lands on the round-robin layer the panel shows (the
        // selected pad's), layer 0 anywhere else.
        const int layer = slotIndex == uiSlot() ? (int)uiLayer() : 0;
        mEngine.LoadSlotSampleLayer((int)slotIndex, layer, sample);

        SlotSampleBox *old = mActiveSamples[slotIndex][layer];
        mActiveSamples[slotIndex][layer] = sampleBox;
        delete old;

        if (publishFinishedRecording) {
            auto *recorded = new RecordedCaptureBox();
            recorded->slotIndex = slotIndex;
            recorded->channels = channels;
            recorded->sampleRate = captureRate;
            recorded->samples = std::move(captured);
            delete mMailbox->pendingRecordedCapture.exchange(recorded, std::memory_order_acq_rel);
            delete mMailbox->retiredRecordedCapture.exchange(nullptr, std::memory_order_acq_rel);
        }
    }

    // One stereo frame of the source, as is (host rate, float); interleaved
    // L R into the take buffer.
    void consumeCaptureInputSample(float inputLeft, float inputRight) {
        if (!mCaptureActive) return;
        if (mSampleRate <= 0.0) return;

        if (inputLeft != inputRight) mCaptureIdenticalChannels = false;
        mCaptureSamples->push_back(inputLeft);
        mCaptureSamples->push_back(inputRight);
        // End the take ourselves at the ceiling: dropping the extra frames
        // silently left the UI rolling on a recording that had stopped.
        // The button release then finds the capture already finished.
        // INPUT SYNC fixes the take's length the same way (exact frames).
        if (mCaptureSamples->size() >= captureMaxFrames() * 2
            || (mCaptureTargetFrames != 0 && mCaptureSamples->size() >= mCaptureTargetFrames * 2)) {
            endInputCapture();
        }
    }

    // Meter fall rate. Time-based (frames / sample rate), so the ballistics
    // do not change with the host's buffer size: the old 0.12-of-the-gap per
    // block was ~8x faster at 64 frames than at 512 and read as flicker.
    static constexpr float kMeterFallDbPerSecond = 60.0f;

    void updateInputMeterDb(bool inputEnabled, float blockPeak, AUAudioFrameCount frameCount) {
        float targetDb = -96.0f;
        if (inputEnabled && blockPeak > 1.0e-6f) {
            targetDb = 20.0f * (float)std::log10(blockPeak);
        }
        if (!inputEnabled) {
            mInputRuntimeState->meterDb.store(-96.0f, std::memory_order_release);
            mInputRuntimeState->meterPeakDbSinceRead.store(-96.0f, std::memory_order_release);
            return;
        }

        // INSTANT attack, linear dB fall: a peak meter that smooths its rise
        // under-reports transients (a drum hit had to last ~5 blocks to read
        // true), which is exactly how a take that metered safe came back
        // clipped. Only the fall is ballistic.
        const float prev = mInputRuntimeState->meterDb.load(std::memory_order_relaxed);
        const float fall = mSampleRate > 0.0 ? kMeterFallDbPerSecond * (float)frameCount / (float)mSampleRate : 96.0f;
        float next = targetDb > prev ? targetDb : std::max(targetDb, prev - fall);
        if (next < -96.0f) next = -96.0f;
        if (next > 12.0f) next = 12.0f;
        mInputRuntimeState->meterDb.store(next, std::memory_order_release);
        // Peak since the UI last looked: the 30 Hz poll must not miss a
        // transient that lived and fell between two reads.
        if (targetDb > mInputRuntimeState->meterPeakDbSinceRead.load(std::memory_order_relaxed)) {
            mInputRuntimeState->meterPeakDbSinceRead.store(std::min(targetDb, 12.0f), std::memory_order_release);
        }
    }

    int32_t normalizeInputCaptureMode(int32_t mode) const {
        switch (mode) {
            case kInputCaptureModeOff:
            case kInputCaptureModeOn:
            case kInputCaptureModeSelf:
            case kInputCaptureModeSync:
            case kInputCaptureModeSelfSync:
            case kInputCaptureModeChrome:
                return mode;
            default:
                return kInputCaptureModeOn;
        }
    }

    void consumePendingSlotPreviewEvents() {
        while (true) {
            const uint32_t read = mSlotPreviewMailbox->readIndex.load(std::memory_order_relaxed);
            const uint32_t write = mSlotPreviewMailbox->writeIndex.load(std::memory_order_acquire);
            if (read == write) return;

            const SlotPreviewEvent event = mSlotPreviewMailbox->events[read];
            const uint32_t nextRead = (read + 1u) % SlotPreviewMailbox::capacity;
            mSlotPreviewMailbox->readIndex.store(nextRead, std::memory_order_release);

            if (event.stop) {
                mEngine.StopPad((int)event.slotIndex);
            } else if (event.pad) {
                if (event.noteOn) {
                    mEngine.PadNoteOn((int)event.slotIndex, (int)event.note);
                    if (liveStepRecord()) recordLiveHit((int)event.slotIndex, segmentBeat(0));
                } else {
                    releaseLiveHit((int)event.slotIndex, segmentBeat(0));
                    mEngine.PadNoteOff((int)event.slotIndex);
                }
            } else if (event.noteOn) {
                mEngine.TriggerSlot((int)event.slotIndex, (int)event.note);
            } else {
                mEngine.ReleaseSlot((int)event.slotIndex, (int)event.note);
            }
        }
    }
    
public:
    // MARK: - Member Variables
    double mSampleRate = 44100.0;
    double mGain = 1.0;

    // Hard recording cap: capture data ends up embedded in presets and host
    // sessions, so a forgotten hold-to-record must not grow unbounded.
    // KEEP IN SYNC with `SamplePreset.maxSampleSeconds` (Swift side: clips
    // loads/imports and quotes the number in the user-facing messages).
    static constexpr double kCaptureMaxSeconds = 30.0;
    // HD: a take is captured at the HOST rate as float (no resampling, no
    // quantisation), so the frame cap follows the rate.
    size_t captureMaxFrames() const {
        return (size_t)(kCaptureMaxSeconds * (mSampleRate > 0.0 ? mSampleRate : 44100.0));
    }
    static constexpr int32_t kInputCaptureModeOff = 0;
    static constexpr int32_t kInputCaptureModeOn = 1;
    static constexpr int32_t kInputCaptureModeSelf = 2;
    // INPUT ON quantized to the host grid (see the INPUT SYNC section).
    static constexpr int32_t kInputCaptureModeSync = 3;
    // RESAMPLE quantized to the host grid (same machinery, own output tap).
    static constexpr int32_t kInputCaptureModeSelfSync = 4;
    // INPUT ON whose source is a browser tab (VST3 engine: OxoChromeAudioBridge
    // replaces the input buffers); the kernel treats it exactly like ON.
    // 5 in every Oxo product (Oxo Simple's too).
    static constexpr int32_t kInputCaptureModeChrome = 5;
    static constexpr int32_t kCaptureSyncIdle = 0;
    static constexpr int32_t kCaptureSyncArmedStart = 1;
    static constexpr int32_t kCaptureSyncRecording = 2;
    static constexpr int32_t kCaptureSyncArmedStop = 3;
    
    bool mBypassed = false;
    bool mConfigInitialized = false;
    AUAudioFrameCount mMaxFramesToRender = 1024;

    InputRuntimeState *mInputRuntimeState = new InputRuntimeState();
    AuditionMonitorRuntime *mAuditionMonitorRuntime = new AuditionMonitorRuntime();
    OutputRoutingRuntime *mOutputRoutingRuntime = new OutputRoutingRuntime();
    VoiceTuningRuntime *mVoiceTuningRuntime = new VoiceTuningRuntime();
    uint32_t mVoiceTuningGenerationSeen = 0;
    TransportState *mTransportState = new TransportState();
    OxoHostMusicalTime *mHostMusicalTime = new OxoHostMusicalTime();
    // Frames of the current host buffer already handed to process() (the
    // wrappers split a buffer at event offsets; the beat of a segment is the
    // buffer's beat plus this).
    long long mHostBufferCursor = 0;
    
    // The instrument: the 64-pad sampler + the four pad sequencers
    // (DrumsCore/DrumsPlayEngine.hpp). Heap like every other kernel box
    // (~3 MB); `mEngine` is its sampler, so the whole Simple-era kernel
    // (mailboxes, MIDI learn, capture, audition) keeps addressing it as before.
    oxo::drums::DrumsPlayEngine *mPlay = new oxo::drums::DrumsPlayEngine();
    oxo::sampler::SamplerEngine &mEngine = mPlay->Sampler();
    // Render-owned; replaced through the midi-map mailbox. Defaults apply
    // until the app-side persisted mapping arrives (pushed at AU creation).
    oxo::sampler::MidiCCMappings mMidiMappings = oxo::sampler::DefaultMidiCCMappings();
    // Last CC per element + render clock driving the config re-assert (see
    // consumePendingConfig / MidiMap.hpp).
    oxo::sampler::MidiMapRecentCC mRecentMappedCCs;
    uint8_t mLastCC7[128] = {};
    // Same idea for host automation of the element parameters (VST3).
    // HEAP: these two scale with kSlotCount (70 KB + 387 KB at 128 slots).
    // Swift handles the kernel as a VALUE and copies it to stack temporaries;
    // inline they pushed the kernel to 468 KB, above the 512 KB iOS thread
    // stack (the mac's 8 MB never showed it) -> AUM crashed on instantiation.
    oxo::sampler::MidiMapRecentAutomation *mRecentAutomation = new oxo::sampler::MidiMapRecentAutomation();
    // Editor edits the host has not echoed yet (render-owned, fed by the mailbox).
    oxo::sampler::MidiMapPendingEchoes *mPendingEchoes = new oxo::sampler::MidiMapPendingEchoes();
    long long mRenderSampleTime = 0;
    int32_t mLastCCSeenCounter = 0;
    MidiCCRuntime *mMidiCCRuntime = new MidiCCRuntime();
    MidiCCChangeMailbox *mMidiCCChangeMailbox = new MidiCCChangeMailbox();
    ElementEditTable *mElementEdits = new ElementEditTable(); // value-initialized: no dirty bit
    AutomationEchoMailbox *mAutomationEchoMailbox = new AutomationEchoMailbox();
    oxo::drums::DrumsRecentAutomation *mRecentDrumsAutomation = new oxo::drums::DrumsRecentAutomation();
    oxo::drums::DrumsPendingEchoes *mPendingDrumsEchoes = new oxo::drums::DrumsPendingEchoes();
    DrumsEditTable *mDrumsEdits = new DrumsEditTable();
    DrumsAutomationEchoMailbox *mDrumsEchoMailbox = new DrumsAutomationEchoMailbox();
    SceneLaunchMailbox *mSceneLaunchMailbox = new SceneLaunchMailbox();
    SampleMailbox *mMailbox = new SampleMailbox();
    SequencerMailbox *mSequencerMailbox = new SequencerMailbox();
    SequencerRuntime *mSequencerRuntime = new SequencerRuntime();
    LiveRecordRuntime *mLiveRecordRuntime = new LiveRecordRuntime();
    HeldHit mHeldHits[kHeldHitCapacity]; // render thread only
    RecordingNotes *mRecordingNotes = new RecordingNotes(); // render thread only
    int mHeldHitCount = 0;
    SlotPreviewMailbox *mSlotPreviewMailbox = new SlotPreviewMailbox();
    InputCaptureMailbox *mInputCaptureMailbox = new InputCaptureMailbox();
    SlotActivityRuntime *mSlotActivityRuntime = new SlotActivityRuntime();
    VoicePlayheadRuntime *mVoicePlayheadRuntime = new VoicePlayheadRuntime();
    UiSlotRuntime *mUiSlotRuntime = new UiSlotRuntime();
    PitchBendRuntime *mPitchBendRuntime = new PitchBendRuntime();
    IncomingMIDICaptureRuntime *mIncomingMIDICaptureRuntime = new IncomingMIDICaptureRuntime();
    EditorMidiCaptureRuntime *mEditorMidiCaptureRuntime = new EditorMidiCaptureRuntime();
    // Note the editor's audition is currently sounding for (render thread),
    // -1 = none; only ITS note-off releases the preview.
    int mEditorCaptureNote = -1;
    // The running audition is the editor's Play: its loop tracks the editor's
    // Loop toggle every block (render thread).
    bool mAuditionFollowsEditorLoop = false;
    PadPlayNote mPadPlayNote;
    // Host keys PAD PLAY MODE took (bit n = note n): their offs are swallowed.
    uint64_t mPadPlayKeys[2] = {};
    // Steps child's per-channel active-control-target masks (16 atomics on
    // its heap-owned engine, stable for the AU's lifetime). nullptr until
    // prepareStepsEngineForRendering wires it (or forever without a steps
    // unit — no internal control events can exist then either).
    const std::atomic<uint16_t> *mControlTargetMasks = nullptr;
    SlotSampleBox *mActiveSamples[oxo::sampler::kSlotCount][oxo::sampler::kMaxSampleLayers] = {};
    SlotSampleBox *mActivePreviewSample = nullptr;
    uint32_t mPitchBendResetSeen = 0;
    uint32_t mIncomingMIDICaptureCutSeen = 0;
    // Render-thread only: the capture channel the held table was built
    // against + per-note delivered-channel bitmask of held host notes.
    int32_t mHeldTableCaptureChannel = -1;
    uint16_t mHostHeldNoteChannels[128] = {};
    bool mCaptureActive = false;
    int32_t mCaptureSlotIndex = -1;
    // Stays true while every captured frame had L == R (mono source): the
    // finished take is then stored mono.
    bool mCaptureIdenticalChannels = true;
    // INPUT SYNC (render thread): pending start arm, its slot / origin, and
    // the take's fixed length in capture frames (0 = free-running).
    bool mSyncArmStart = false;
    bool mSyncArmStartedByCC = false;
    int32_t mSyncArmSlotIndex = -1;
    size_t mCaptureTargetFrames = 0;
    bool mCaptureStartedByCC = false;
    // Interleaved L R float frames at the host rate (see captureMaxFrames).
    std::vector<float> *mCaptureSamples = new std::vector<float>();
    RecordedCaptureBox *mReadableFinishedCapture = nullptr;
};
