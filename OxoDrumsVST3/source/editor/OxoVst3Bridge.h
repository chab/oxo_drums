#pragma once

// Nullability annotations are Clang-only. Define them away on MSVC so the
// same C bridge header can be #included by the Windows VST3 sources.
#if !defined(__has_feature)
#define __has_feature(x) 0
#endif
#if !__has_feature(nullability)
#ifndef _Nullable
#define _Nullable
#endif
#ifndef _Nonnull
#define _Nonnull
#endif
#ifndef _Null_unspecified
#define _Null_unspecified
#endif
#endif

// C bridge between the Swift editor (SampleStore/OxoSimpleRootView) and the
// VST3 engine (OxoDrumsVst3Engine wrapping the AU kernel + DocumentHost). All hook
// callbacks are main-thread safe; the kernel internals are lock-free
// mailboxes, the preset-blob calls take a non-audio mutex.

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// SAMPLE-ERA: the sequencer half rides the same hook table. The steps config
// buffer layout below is a byte-mirror of oxo_steps' OxoVst3Bridge.h (the
// Swift encoder and the engine decoder both came from that parent):
//   [0]                magic 'OXO1' (0x4F584F31)
//   [1]                trackCount
//   [2]                swingPercent
//   [3]                notePoolCount
//   [4 .. 4+128)       notePool (zero padded)
//   then 22 per-track scalar arrays, 6 entries each, in this order:
//     resolutions, channels(1-based), trackMutes, ccANumbers, ccBNumbers,
//     portamentoCCs, portamentoOnValues, portamentoOffValues,
//     lastSteps, directions, tieLastSteps, notesLastSteps, octaveLastSteps,
//     velocityLastSteps, lengthLastSteps, probabilityLastSteps, ccALastSteps,
//     ccBLastSteps, fillModes, trackOctaves, trackTransposes, outputChordCounts
//   then outputChordIntervals[6*16]
//   then 5 per-step arrays, 6*16 entries each:
//     gateSteps, tieSteps, notesSteps, fixSteps, noteStepChordCounts
//   then noteStepChordValues[6*16*17]
//   then 6 per-step arrays, 6*16 entries each:
//     octaveSteps, velocitySteps, lengthSteps, probabilitySteps, ccASteps, ccBSteps

#define OXO_VST3_CONFIG_MAGIC 0x4F584F31
#define OXO_VST3_TRACK_LIMIT 6
#define OXO_VST3_STEP_LIMIT 64
#define OXO_VST3_CHORD_INTERVAL_LIMIT 16
#define OXO_VST3_STEP_CHORD_NOTE_LIMIT 17
#define OXO_VST3_NOTE_POOL_LIMIT 128

#define OXO_VST3_CONFIG_BUFFER_COUNT \
    (4 + OXO_VST3_NOTE_POOL_LIMIT \
     + 22 * OXO_VST3_TRACK_LIMIT \
     + OXO_VST3_TRACK_LIMIT * OXO_VST3_CHORD_INTERVAL_LIMIT \
     + 5 * OXO_VST3_TRACK_LIMIT * OXO_VST3_STEP_LIMIT \
     + OXO_VST3_TRACK_LIMIT * OXO_VST3_STEP_LIMIT * OXO_VST3_STEP_CHORD_NOTE_LIMIT \
     + 6 * OXO_VST3_TRACK_LIMIT * OXO_VST3_STEP_LIMIT)

// OXO DRUMS: the pattern command enum the `patternEdit` hook dispatches on
// lives with the engine (shared with the AU): OxoDrumsPatternCommand.h.
#include "../../../OxoDrumsAudioUnit/DSP/OxoDrumsPatternCommand.h"

// Function table the engine exposes to the Swift editor. Mirrors the AU's
// kernel API used by OxoDrumsAudioUnitAudioUnit + AudioUnitViewController.
typedef struct OxoVst3EngineHooks {
    void* _Nonnull engine;

    // UI -> engine (config + samples; the adoptPreset flow)
    // `length` counts interleaved VALUES (frames x channels), like the kernel.
    // `inPlace` 1 = the audio editor's edit (same format: no cut).
    void (* _Nullable loadSlotSample)(void* _Nonnull engine, int32_t slotIndex,
                                      const float* _Nonnull samples, int32_t length, double sampleRate,
                                      int32_t channels, int32_t inPlace);
    void (* _Nullable applyConfig)(void* _Nonnull engine, const int32_t* _Nonnull values, int32_t count);
    void (* _Nullable applyMidiMappings)(void* _Nonnull engine, const int32_t* _Nonnull values, int32_t count);
    // VOICE TUNING table (per-user setting, layout in EngineCore/VoiceTuning.hpp).
    void (* _Nullable applyVoiceTuning)(void* _Nonnull engine, const int32_t* _Nonnull values, int32_t count);

    // UI -> engine (previews, audition, capture)
    void (* _Nullable slotPreviewNoteOn)(void* _Nonnull engine, int32_t slotIndex, int32_t note);
    void (* _Nullable slotPreviewNoteOff)(void* _Nonnull engine, int32_t slotIndex, int32_t note);
    // `followEditorLoop` != 0 = the audio editor's Play (loops while its Loop
    // toggle is ON).
    void (* _Nullable auditionStart)(void* _Nonnull engine, int32_t slotIndex,
                                     int32_t startSample, int32_t endSample, int32_t gainDb,
                                     int32_t followEditorLoop);
    void (* _Nullable auditionStop)(void* _Nonnull engine);
    // MONITOR: listening level of both audition dialogs, linear amplitude
    // knob (0...100, 100 = unity). Applied live, mid-preview.
    void (* _Nullable setAuditionMonitorKnob)(void* _Nonnull engine, int32_t knob);
    // BYPASS INDIVIDUAL OUTPUTS: runtime routing override (every slot to
    // MASTER), never part of the document. int32_t, not bool: this header is
    // precompiled as plain Objective-C.
    void (* _Nullable setBypassIndividualOutputs)(void* _Nonnull engine, int32_t bypass);
    void (* _Nullable resetPitchBend)(void* _Nonnull engine);
    void (* _Nullable setInputCaptureConfig)(void* _Nonnull engine, int32_t mode,
                                             int32_t gainKnob, int32_t monitorKnob);
    void (* _Nullable captureStart)(void* _Nonnull engine, int32_t slotIndex);
    void (* _Nullable captureStop)(void* _Nonnull engine, int32_t slotIndex);
    // INPUT SYNC grid in quarter bars (per-user setting).
    void (* _Nullable setCaptureSyncQuantum)(void* _Nonnull engine, int32_t quarterBars);
    // INPUT SYNC state of the Rec gesture (kernel kCaptureSync*) + 0...1
    // progress of the pending grid step, for the Rec button (30 Hz poll).
    int32_t (* _Nullable captureSyncState)(void* _Nonnull engine);
    float (* _Nullable captureSyncPhase)(void* _Nonnull engine);
    // 0...1 position in the host's bar while recording, -1 = no host time.
    float (* _Nullable captureBarPhase)(void* _Nonnull engine);
    // INPUT CHROME (rec mode 5, OxoChromeAudioBridge.h): 0 off, 1 port busy,
    // 2 waiting for the extension, 3 connected (no audio), 4 streaming,
    // 5 disabled by the user preference.
    int32_t (* _Nullable chromeInputStatus)(void* _Nonnull engine);
    // The user preference "Enable recording from Chrome extension" (default
    // OFF), PROCESS-WIDE: 0 = the localhost server never runs, whatever any
    // instance's INPUT mode. Push it at editor open, headless restore and on
    // every change.
    void (* _Nullable setChromeInputAllowed)(void* _Nonnull engine, int32_t allowed);
    // Title of the streamed page (UTF-8, NUL-terminated); returns the bytes
    // written, 0 = none. Names INPUT CHROME takes.
    int32_t (* _Nullable chromeSourceTitle)(void* _Nonnull engine, char* _Nonnull out, int32_t capacity);
    // MIDI IN Capture: when >= 0 (0-based channel), the WHOLE host MIDI-IN
    // stream (notes, CC, pitch bend) is remapped to this channel before
    // dispatch/mirroring; -1 = off.
    void (* _Nullable setMidiInCaptureChannel)(void* _Nonnull engine, int32_t zeroBasedChannelOrMinus1);
    // Audio editor MIDI capture: host notes play the raw audition over
    // [start, end) frames of the sample, transposed from ROOT, instead of
    // the sampler. end <= start = off; loop != 0 = the range repeats while held.
    void (* _Nullable setEditorMidiCaptureRange)(void* _Nonnull engine, int32_t startFrame, int32_t endFrame, int32_t loop);

    // Engine -> UI (30 Hz poll)
    float (* _Nullable inputMeterDb)(void* _Nonnull engine);
    // Slot 0 voice read position in sample frames, -1 when silent.
    float (* _Nullable voicePlayheadPosition)(void* _Nonnull engine, int32_t voice);
    // Audition read position in sample frames, -1 when silent.
    float (* _Nullable auditionPlayheadPosition)(void* _Nonnull engine);
    // EQ analyzer: the newest `frames` of the output before (0) / after (1)
    // the EQ, mono, oldest first; returns the frames written. Arms the tap.
    int32_t (* _Nullable readAnalyzer)(void* _Nonnull engine, int32_t point, float* _Nonnull dest, int32_t frames);
    double (* _Nullable hostSampleRate)(void* _Nonnull engine);
    // The UI slot's EQ LFO: band 3's frequency offset in octaves (0 = off).
    float (* _Nullable eqLfoOctaves)(void* _Nonnull engine);
    // One bit per SLOT (64 pads, bit = engine * 16 + pad): held or latched
    // since the last poll.
    uint64_t (* _Nullable slotActivityMask)(void* _Nonnull engine, int32_t word);
    int32_t (* _Nullable popMidiCCChangeEvent)(void* _Nonnull engine);
    // Host MIDI note stream mirrored to the UI thread (for live step record /
    // incoming-note pool). Returns 1 when a message was popped, 0 when empty.
    int32_t (* _Nullable popIncomingMIDIMessage)(void* _Nonnull engine,
                                                 uint8_t* _Nonnull status,
                                                 uint8_t* _Nonnull data1,
                                                 uint8_t* _Nonnull data2);
    // Same queue, WITH the render-thread beat stamp of the event (NaN while
    // the transport is stopped). Live step record needs it: a UI-thread
    // timestamp is a whole buffer late and would land on the wrong step.
    int32_t (* _Nullable popIncomingMIDIMessageWithBeat)(void* _Nonnull engine,
                                                        uint8_t* _Nonnull status,
                                                        uint8_t* _Nonnull data1,
                                                        uint8_t* _Nonnull data2,
                                                        double* _Nonnull beat);
    int32_t (* _Nullable lastCCSeen)(void* _Nonnull engine);
    // OXO SAMPLE: live sequencer control-lane modulation for the orange
    // indicators. `targetCode` is `ControlTarget.engineCode` (1...
    // kControlTargetCount); the value is the transient offset (-50...50),
    // never preset state.
    int32_t (* _Nullable controlModulation)(void* _Nonnull engine,
                                            int32_t slotIndex, int32_t targetCode);
    // OXO DRUMS: the same for any pad (`slotIndex` = engine * 16 + pad, no
    // panel mapping): the MIXER's LEVEL / SEND rings.
    int32_t (* _Nullable padControlModulation)(void* _Nonnull engine,
                                               int32_t slotIndex, int32_t targetCode);

    // Finished capture transfer (same dequeue/copy/release protocol as the AU)
    int32_t (* _Nullable dequeueFinishedCaptureSlotIndex)(void* _Nonnull engine);
    int32_t (* _Nullable finishedCaptureFrameCount)(void* _Nonnull engine);
    // 1 mono / 2 interleaved stereo; the counts here are float VALUES.
    int32_t (* _Nullable finishedCaptureChannelCount)(void* _Nonnull engine);
    // The host rate the take was captured at (HD: never resampled).
    double (* _Nullable finishedCaptureSampleRate)(void* _Nonnull engine);
    int32_t (* _Nullable copyFinishedCaptureFrames)(void* _Nonnull engine,
                                                    float* _Nonnull destination, int32_t maxFrames);
    void (* _Nullable releaseFinishedCapture)(void* _Nonnull engine);
    int32_t (* _Nullable captureMaxFrames)(void* _Nonnull engine);

    // Host-persisted preset blob (the store's encoded SamplePreset JSON).
    void (* _Nullable pushPresetBlob)(void* _Nonnull engine, const uint8_t* _Nullable bytes, int32_t length);
    int32_t (* _Nullable presetBlobSize)(void* _Nonnull engine);
    int32_t (* _Nullable copyPresetBlob)(void* _Nonnull engine, uint8_t* _Nonnull dst, int32_t capacity);
    uint64_t (* _Nullable restoredBlobGeneration)(void* _Nonnull engine);
    // Per-instance session theme library id (host state tail, never in .oxd).
    void (* _Nullable setSessionThemeId)(void* _Nonnull engine, const char* _Nullable id);
    int32_t (* _Nullable sessionThemeIdSize)(void* _Nonnull engine);
    int32_t (* _Nullable copySessionThemeId)(void* _Nonnull engine, uint8_t* _Nonnull dst, int32_t capacity);

    // ---- OXO DRUMS: the document (DrumsCore/DrumsDocument.hpp). The engine
    // owns the preset of record; the blob hooks above are the TRANSITIONAL
    // Simple-panel view of the SELECTED pad (a one-slot Simple preset in,
    // merged into the pad; the pad out as one). These speak Drums files:
    // `loadDocument` takes a .oxd / .oxdkit / .oxdpad / .oxs (preset replaces
    // all, kit -> selected engine, pad -> selected pad), applies it to the
    // kernel and bumps `restoredBlobGeneration` on success. Returns 0 ok,
    // 1 newer schema version, 2 malformed, 3 not a Drums document.
    // `documentBlobSize` encodes the preset (.oxodrums bytes), `copyDocumentBlob`
    // hands them out; `selectedSlot` = the selected pad's slot index (0..63).
    // SAMPLE FILES (DrumsCore/SampleFiles.hpp): a document references its
    // audio. `presetFolder` = the folder of the FILE read / written (its
    // `$PRESET/...` refs hang from it), NULL for a clipboard / the host
    // state. `documentBlobSize` is a persist point (unbacked audio is
    // written under `$LIBRARY`); `consolidate` copies every sample into
    // `<name>.samples` beside the file. `setSampleDataFolder` = `$LIBRARY`.
    // `repickSampleFactoryFolder` picks the process's `$FACTORY` again (Oxo
    // Factory installed / removed; the Browser relist), 1 when it changed.
    int32_t (* _Nullable loadDocument)(void* _Nonnull engine, const uint8_t* _Nonnull bytes, int32_t length,
                                       const char* _Nullable presetFolder);
    void (* _Nullable setSampleDataFolder)(void* _Nonnull engine, const char* _Nonnull folder);
    int32_t (* _Nullable repickSampleFactoryFolder)(void* _Nonnull engine);
    // A Geist .geist / .geistkit / .geistpad at `path`, converted and loaded
    // like the matching Drums document (samples looked up by name under the
    // file's folder). Encodes a report JSON into the document cache
    // (copyDocumentBlob reads it) and returns its size: {"status": 0 ok /
    // 1 unreadable / 2 not Geist / 3 load failed, "kind", "folder",
    // "missing": [sample file names not found], "unsupported": [found but
    // unreadable, e.g. REX2 .rx2 loops]}.
    int32_t (* _Nullable importGeistFile)(void* _Nonnull engine, const char* _Nonnull path);
    int32_t (* _Nullable documentBlobSize)(void* _Nonnull engine, const char* _Nullable presetFolder, int32_t consolidate);
    int32_t (* _Nullable copyDocumentBlob)(void* _Nonnull engine, uint8_t* _Nonnull dst, int32_t capacity);
    // EXPORT (menu Export/Import): a preset as a self-contained file for
    // `exportFolder`, its samples copied into `<exportFolder>/<name>.samples`;
    // the document is not touched. `bytes` NULL = the current preset, else a
    // preset file read from `sourceFolder`. Size (0 = failed), then
    // copyDocumentBlob.
    int32_t (* _Nullable exportPresetSize)(void* _Nonnull engine, const uint8_t* _Nullable bytes, int32_t length,
                                           const char* _Nullable sourceFolder, const char* _Nonnull exportFolder,
                                           const char* _Nonnull name);
    int32_t (* _Nullable selectedSlot)(void* _Nonnull engine);
    // Bumps on EVERY document change (the Drums store then re-reads the
    // summary); `restoredBlobGeneration` only when the selected pad's slot
    // changed (the Simple panel reloads its view).
    uint64_t (* _Nullable documentRevision)(void* _Nonnull engine);
    // The Drums UI's model: a small JSON (DocumentHost::SummaryJSON — name,
    // selection, engines' names / channels / patterns, per pad name /
    // has_sample / choke_group / key / sample_bytes). Size encodes, copy hands out.
    int32_t (* _Nullable documentSummarySize)(void* _Nonnull engine);
    int32_t (* _Nullable copyDocumentSummary)(void* _Nonnull engine, uint8_t* _Nonnull dst, int32_t capacity);
    // Pad edits (Pads panel / top bar). Push the panel's preset first when
    // the selection moves (pushPresetBlob), so the old pad keeps its edits.
    void (* _Nullable setSelectedPad)(void* _Nonnull engine, int32_t engineIndex, int32_t pad);
    // The sequencer's zoom / pan into the document (saved with the preset);
    // the summary's `sequencer_view_generation` says when to adopt it back.
    void (* _Nullable setSequencerView)(void* _Nonnull engine, double zoom, double center);
    void (* _Nullable clearPad)(void* _Nonnull engine, int32_t slot);
    // A FILE dropped on a pad, referenced in place (the engine reads WAV /
    // AIFF itself; `append` = a new round-robin layer). Returns 0 when it
    // cannot read the file: the caller converts it and falls back to
    // `loadPadSample` / `addPadSampleLayer`, whose blob is written to
    // `$LIBRARY/User/Generated/Imported` (a blob has no file of its own).
    int32_t (* _Nullable loadPadSampleFile)(void* _Nonnull engine, int32_t slot, const char* _Nonnull path, int32_t append);
    // `wav` = a RIFF WAV blob (SampleLibrary.embeddedSampleData);
    // `name` = the pad's new name (file stem), NULL / empty keeps it.
    void (* _Nullable loadPadSample)(void* _Nonnull engine, int32_t slot,
                                     const uint8_t* _Nonnull wav, int32_t length, const char* _Nullable name);
    // ROUND-ROBIN layers of a pad: append one (same blob / name rules; a full
    // set ignores it), remove one (-1 = the visible layer), drop layers 1..,
    // and pick the layer the panel shows (also the pad's next trigger).
    void (* _Nullable addPadSampleLayer)(void* _Nonnull engine, int32_t slot,
                                         const uint8_t* _Nonnull wav, int32_t length, const char* _Nullable name);
    void (* _Nullable removePadSampleLayer)(void* _Nonnull engine, int32_t slot, int32_t layer);
    void (* _Nullable clearPadSampleLayers)(void* _Nonnull engine, int32_t slot);
    void (* _Nullable setPadVisibleLayer)(void* _Nonnull engine, int32_t slot, int32_t layer);
    // Browser PREVIEW of a file loaded nowhere: a RIFF WAV blob, played through
    // the audition path (one at a time, replaces any audition).
    void (* _Nullable previewSample)(void* _Nonnull engine, const uint8_t* _Nonnull wav, int32_t length);
    // Pad drag & drop: the SOUND moves (key / channel stay with the place),
    // sequences untouched; cross-engine legal; undoable.
    void (* _Nullable swapPads)(void* _Nonnull engine, int32_t slotA, int32_t slotB);
    void (* _Nullable copyPad)(void* _Nonnull engine, int32_t fromSlot, int32_t toSlot);
    // Menu INITIALIZE: a fresh instance's document (history gone);
    // `documentIsDefault` = nothing but the selection differs from it.
    void (* _Nullable initializeDocument)(void* _Nonnull engine);
    int32_t (* _Nullable documentIsDefault)(void* _Nonnull engine);
    void (* _Nullable setPadChokeGroup)(void* _Nonnull engine, int32_t slot, int32_t group);
    void (* _Nullable renamePad)(void* _Nonnull engine, int32_t slot, const char* _Nonnull name);
    // TRACK menu (an engine = a TRACK in the UI): rename (double-click),
    // initialize (undoable), the track document (`oxo_drums_track` JSON;
    // copyDocumentBlob): a `.oxdtrack` FILE when `presetFolder` names its
    // folder (kitDocumentSize's rules), the clipboard when NULL.
    void (* _Nullable renameEngine)(void* _Nonnull engine, int32_t index, const char* _Nonnull name);
    // The kit name over the pads (click = rename).
    void (* _Nullable renameKit)(void* _Nonnull engine, int32_t index, const char* _Nonnull name);
    // `scope`: 0 the whole track, 1 its sequencer, 2 its kit
    // (oxo::drums::EngineInitScope).
    void (* _Nullable initializeEngine)(void* _Nonnull engine, int32_t index, int32_t scope);
    // SCENE bar: the scene dialog's rename (the other scene edits are pattern commands).
    void (* _Nullable renameScene)(void* _Nonnull engine, int32_t scene, const char* _Nonnull name);
    int32_t (* _Nullable engineDocumentSize)(void* _Nonnull engine, int32_t index,
                                             const char* _Nullable presetFolder, int32_t consolidate,
                                             const char* _Nullable name);
    // A TRACK into track `targetTrack` (-1 = the selected one): `bytes` = a
    // `.oxdtrack` (`sourceTrack` ignored) or a `.oxd` preset whose track
    // `sourceTrack` is taken (the Browser's "Import into Track N"). The
    // destination keeps its MIDI channel and level, mute / solo reset;
    // undoable. `presetFolder` as in loadDocument. loadDocument's statuses.
    int32_t (* _Nullable loadTrack)(void* _Nonnull engine, const uint8_t* _Nonnull bytes, int32_t length,
                                    const char* _Nullable presetFolder, int32_t sourceTrack, int32_t targetTrack);
    // A preset's tracks ([{"name", "empty"} x4] JSON, "[]" for anything
    // else) into the document cache; returns its size (copyDocumentBlob).
    int32_t (* _Nullable trackListSize)(void* _Nonnull engine, const uint8_t* _Nonnull bytes, int32_t length);
    // .oxdpad / .oxdkit bytes: size encodes (into the same document cache
    // copyDocumentBlob reads), then copyDocumentBlob. Both are a FILE when
    // `presetFolder` names its folder (same persist / consolidate rules as
    // `documentBlobSize`, `name` = the typed name), the CLIPBOARD (refs +
    // audio) when NULL.
    int32_t (* _Nullable padDocumentSize)(void* _Nonnull engine, int32_t slot,
                                          const char* _Nullable presetFolder, int32_t consolidate,
                                          const char* _Nullable name);
    int32_t (* _Nullable kitDocumentSize)(void* _Nonnull engine, int32_t engineIndex,
                                          const char* _Nullable presetFolder, int32_t consolidate,
                                          const char* _Nullable name);
    // Sequencer (see OxoDrumsPatternCommand). `patternDocumentSize` encodes
    // the engine's CURRENT pattern (+ "index") into the document cache
    // (copyDocumentBlob reads it); `playheadStep` = the engine's MONOTONIC
    // step counter (the Swift side maps it onto each lane's own length and
    // the pattern direction, polymetric playheads), INT32_MIN when stopped.
    int32_t (* _Nullable patternEdit)(void* _Nonnull engine, int32_t engineIndex, int32_t command,
                                      int32_t a, int32_t b, int32_t c, int32_t d, int32_t e);
    int32_t (* _Nullable patternDocumentSize)(void* _Nonnull engine, int32_t engineIndex);
    // The sequencer CLIPBOARDS (`kind` = OxoDrumsSequencerClipboard): pattern
    // `pattern` of the engine (or pad `pad`'s events in it, or the pad + its
    // events) as the clipboard document into the document cache
    // (copyDocumentBlob); the paste writes one back there (one undo step; a
    // pad w/ events = a pad load into the SELECTED pad). Paste returns
    // loadDocument's statuses.
    int32_t (* _Nullable sequencerClipboardSize)(void* _Nonnull engine, int32_t engineIndex, int32_t kind,
                                                 int32_t pattern, int32_t pad);
    int32_t (* _Nullable pasteSequencerClipboard)(void* _Nonnull engine, int32_t engineIndex, int32_t kind,
                                                  int32_t pattern, int32_t pad,
                                                  const uint8_t* _Nonnull bytes, int32_t length);
    int32_t (* _Nullable playheadStep)(void* _Nonnull engine, int32_t engineIndex);
    // 0..1 while a quantized pattern switch waits for its boundary, -1 otherwise.
    double (* _Nullable launchProgress)(void* _Nonnull engine, int32_t engineIndex);
    // Commits / drops the PENDING pattern switches the sequencers settled
    // (the document's current pattern follows the engine); 1 = the document
    // changed (re-read the summary + pattern). Poll it.
    int32_t (* _Nullable resolvePendingLaunches)(void* _Nonnull engine);
    // LIVE STEP RECORD: while on, pad hits (host notes, pad presses) are
    // quantized by the kernel; `drainRecordedHits` writes them as GATE
    // steps of the current pattern (1 = the pattern changed). Poll it.
    void (* _Nullable setLiveStepRecord)(void* _Nonnull engine, int32_t on);
    int32_t (* _Nullable drainRecordedHits)(void* _Nonnull engine);
    // PAD PLAY MODE (the pads bar's toggle, oxo::drums::PadPlayMode: 0 OFF,
    // 1 CHROMATIC): host keys on the selected pad's track channel play the
    // selected pad. Session state, pushed by the editor's poll.
    void (* _Nullable setPadPlayMode)(void* _Nonnull engine, int32_t mode);
    // Document HISTORY (engine side: sequencer edits, kit / pad loads and
    // clears). `historyUndoDepth` = the undo stack's size; `historyPushCount`
    // = every new step ever pushed (a change after an edit = a new step; the
    // editors merge this timeline with the Simple panel's by order).
    int32_t (* _Nullable historyUndoDepth)(void* _Nonnull engine);
    int32_t (* _Nullable historyPushCount)(void* _Nonnull engine);
    int32_t (* _Nullable historyCanRedo)(void* _Nonnull engine);
    int32_t (* _Nullable historyUndo)(void* _Nonnull engine);
    int32_t (* _Nullable historyRedo)(void* _Nonnull engine);
    // Pad taps: PadNoteOn at velocity 1..127 / PadNoteOff, by slot.
    void (* _Nullable padNoteOn)(void* _Nonnull engine, int32_t slot, int32_t velocity);
    void (* _Nullable padNoteOff)(void* _Nonnull engine, int32_t slot);
    // Pad menu "Stop playing": every voice of the slot, choke fade.
    void (* _Nullable padStop)(void* _Nonnull engine, int32_t slot);

    // Lazy blob provider: encoding a preset means base64'ing megabytes of
    // sample audio, so the editor must NOT push on every edit. While an
    // editor is open the engine asks it at getState time instead (hosts
    // call getState on the main thread); the editor pushes a final snapshot
    // and clears the provider when it closes.
    void (* _Nullable setBlobProvider)(void* _Nonnull engine, void* _Nullable context,
                                       int32_t (* _Nullable size)(void* _Nullable context),
                                       int32_t (* _Nullable copy)(void* _Nullable context,
                                                                  uint8_t* _Nonnull dst, int32_t capacity));

    // ---- SAMPLE-ERA: sequencer half (forwarded to the embedded steps
    // Vst3PlayEngine). Field names and semantics mirror oxo_steps'
    // OxoVst3EngineHooks so its Swift wiring ports verbatim; the blob hooks
    // above stay the SAMPLER engine's (one combined document blob).
    void (* _Nullable pushConfigBuffer)(void* _Nonnull engine, const int32_t* _Nonnull data, int32_t count);
    void (* _Nullable setEnabled)(void* _Nonnull engine, int32_t enabled);
    void (* _Nullable forceAllNotesOff)(void* _Nonnull engine);
    void (* _Nullable forceTrackNotesOff)(void* _Nonnull engine, uint32_t trackMask);
    void (* _Nullable sendImmediateMIDI)(void* _Nonnull engine, uint8_t status, uint8_t data1, uint8_t data2);
    // -1 when the track has no current step (stopped or out of range).
    int64_t (* _Nullable currentStepGlobal)(void* _Nonnull engine, int32_t trackIndex);
    uint64_t (* _Nullable currentActiveNotesLow)(void* _Nonnull engine, int32_t trackIndex);
    uint64_t (* _Nullable currentActiveNotesHigh)(void* _Nonnull engine, int32_t trackIndex);
    int32_t (* _Nullable isTransportMoving)(void* _Nonnull engine);
    double (* _Nullable beatPosition)(void* _Nonnull engine);
    // Engine grid anchor beat (resync/scene relocations shift the step
    // numbering) — live step record maps event beats onto the engine grid.
    double (* _Nullable gridAnchorBeat)(void* _Nonnull engine);
    double (* _Nullable measureProgress)(void* _Nonnull engine);
    // Host bar length in beats — the UI's probability bar counter divides by it.
    double (* _Nullable measureLengthBeats)(void* _Nonnull engine);
    void (* _Nullable scheduleSceneLaunch)(void* _Nonnull engine, const int32_t* _Nonnull data,
                                           int32_t count, double targetBeat);
    void (* _Nullable schedulePatternLaunch)(void* _Nonnull engine, const int32_t* _Nonnull data,
                                             int32_t count, double targetBeat, int32_t trackIndex);
    void (* _Nullable cancelPatternLaunch)(void* _Nonnull engine);
    void (* _Nullable setResyncArmed)(void* _Nonnull engine, int32_t armed);
    int32_t (* _Nullable isResyncArmed)(void* _Nonnull engine);
    void (* _Nullable setTrackLimit)(void* _Nonnull engine, int32_t maxTrackCount);
    void (* _Nullable setTrackMIDIOutOffsetsMs)(void* _Nonnull engine, const int32_t* _Nonnull offsetsMs, int32_t count);

    // ---- OXO SAMPLE: MIDI-learned scene launch. The ENGINE owns the launch
    // (it must work with the editor closed), so the UI's job is to keep the 8
    // scenes pre-built and to adopt what the engine did.
    //
    // The sequencer document's steps half, verbatim JSON: rebuilds the engine's
    // 8 scene config buffers + its launch resolution. Push it whenever the
    // sequencer document changes.
    void (* _Nullable setSceneLaunchDocument)(void* _Nonnull engine,
                                              const uint8_t* _Nonnull json, int32_t length);
    // Drains one "the engine launched scene N" notice: -1 = none. A NaN
    // targetBeat means it could not be scheduled (transport stopped) and the
    // UI should apply the scene immediately.
    int32_t (* _Nullable popSceneLaunchNotice)(void* _Nonnull engine, double* _Nonnull targetBeat);

    // ---- OXO SAMPLE: automation. Every per-slot MIDI-learn element is a host
    // parameter (see OxoDrumsParamIDs.h). The host writes them on its own; the
    // EDITOR has to announce its OWN moves or nothing records automation.
    // `value` is the element's native value; scene edits carry a 0-based scene.
    // Call on the UI thread, and only for user edits — never for values the
    // engine already applied (mapped CC / automation), which would echo back.
    void (* _Nullable sendParameterEdit)(void* _Nonnull engine, int32_t slotIndex,
                                         int32_t element, int32_t value);
    void (* _Nullable sendSceneEdit)(void* _Nonnull engine, int32_t sceneIndex);
    // SILENT counterpart: set the controller's parameter VALUE without a
    // gesture. For every document change that is not a user edit (preset
    // load, restore, mapped CC, automation echo): the controller must always
    // mirror the document, because hosts (Live) save the controller's values
    // and push them back into the processor on session load — stale values
    // there reset the document's knobs on reload.
    void (* _Nullable syncParameterValue)(void* _Nonnull engine, int32_t slotIndex,
                                          int32_t element, int32_t value);

    // ---- SAMPLE-ERA: editor window auto-fit. The active IPlugView registers
    // a resize handler with the engine (attachedToParent); the Swift editor
    // asks the HOST for a new window size through it (plugFrame->resizeView).
    // No-op when no view is attached. Called on every change of the sequencer
    // ON/OFF state (UI button, preset load, host restore): the window height
    // always fits the content, tall with the sequencer, sampler zone alone
    // without it.
    void (* _Nullable requestEditorResize)(void* _Nonnull engine, double width, double height);
} OxoVst3EngineHooks;

// Implemented in Swift (OxoVst3EditorBridge.swift). Returns a retained
// NSView* hosting the SwiftUI editor; release with OxoVst3EditorViewRelease.
// Must be called on the main thread.
void* _Nullable OxoVst3EditorViewCreate(const OxoVst3EngineHooks* _Nonnull hooks,
                                        double initialWidth,
                                        double initialHeight);
void OxoVst3EditorViewRelease(void* _Nullable nsViewPtr);

// Pure layout math (Swift, OxoSimpleRootView.contentHeight): the column
// height that fits the whole plugin content at the given editor width,
// with (sequencer shown) or without the steps half. Used for the default
// view rect and the sequencer window fit.
double OxoVst3EditorFitContentHeight(double width, int32_t includesSteps);

// Headless path (no editor open), called from the plugin's main thread:
// push the persisted MIDI-learn table into the kernel (controller connect).
// The restored session itself is applied in C++ (OxoDrumsVst3Engine::
// LoadHostState -> DocumentHost::ApplyToKernel), no Swift needed.
void OxoVst3PushPersistedMIDIMappings(const OxoVst3EngineHooks* _Nonnull hooks);

#ifdef __cplusplus
}
#endif
