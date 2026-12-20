#pragma once

// OXO DRUMS: sequencer / pattern edits, one dispatcher (DocumentEngine::
// PatternEdit, hook `patternEdit` on the VST3) with a command and up to five
// int arguments; the engine mutates the document (DocumentHost), re-pushes
// the engine's pattern snapshot when the playing pattern changed (or ARMS
// the launch for a pattern switch), and bumps `documentRevision`. `engine` =
// 0..7 (ignored by the global ones). Plain C so the VST3 bridge header and
// the Swift side (DrumsPatternCommand MIRRORS it by value) share it.
// Args in order:
//   SetStep           pattern, pad, lane, step, value
//   SetLaneLastStep   pattern, pad, lane (-1 = all), lastStep
//   SetPatternLastStep pattern, lastStep
//   SetResolution     pattern, resolution (steps core encoding, 16 = 1/16)
//   SetDirection      pattern, direction
//   SelectPattern     pattern                (quantized launch, launch_grid)
//   CopyPattern       from, to
//   SwapPattern       a, b
//   ClearPattern      pattern
//   ShiftPattern      pattern, delta
//   DoublePattern     pattern
//   HalvePattern      pattern
//   SetSwing          percent (50..75)       (global)
//   SetSequencerOn    flag                   (global)
//   SetLaunchGrid     sixteenths (0 = now)   (global)
//   Resync            -                      (global: every engine)
//   SetPadMute        pad, flag
//   SetPadSolo        pad, flag
//   SetEngineMute     flag                   (the engine bar's M, `engine` = target)
//   SetEngineSolo     flag                   (the engine bar's S)
//   ResetLane         pattern, pad, lane     (every step back to the lane's default)
//   SetEngineLevel    dB (-48..12)           (the top bar's ENGINE LEVEL knob, `engine` = target; coalesced)
//   SelectScene       scene                  (global: every engine armed on scene_launch_grid)
//   CopyScene         from, to               (global; the caller selects `to` after)
//   SwapScene         a, b                   (global)
//   SetScenePatterns  scene, pattern         (global: the scene dialog's init; the selected scene re-arms)
//   SetSceneLaunchGrid sixteenths (0 = now)  (global)
//   SetLaneSmooth     pattern, pad, lane, smooth (0..100; continuous modulation lanes; coalesced)
//   EditGroup         phase (0 begin / 1 flush / 2 end): a sequencer mouse gesture. Between begin
//                     and end every edit is ONE undo step and SetStep defers the engine's snapshot
//                     push to the next flush / end (a move re-writes hundreds of cells per event).
//   SetEngineOutput   output (0 MASTER, 1..7 OUT n) (the mixer's track chip, `engine` = target)
//   SetPadMix         pad, field (0 LEVEL 0..100 / 1 OUTPUT 0 TRACK, 1..7 OUT n), value
//                     (the mixer's pad strip; coalesced per field; several pads = an EditGroup)
//   SetNote           pattern, pad, step, length, played (a GATE note of `length` steps, the row's
//                     overlap rule applied: clamped to its last step, an earlier note covering
//                     `step` ends there, the notes it covers go; live REC; coalesced like SetStep).
//                     `played` = what a PAD PLAY MODE take played, 0 = a plain hit, else
//                     OxoDrumsPlayedNote(mode, value) (CHROMATIC: semitones from 60 into PITCH +
//                     OCTAVE)
//   SetEngineEq       on, gain 1/10 dB, lfo speed, lfo depth (the mixer's TRACK EQ, `engine` = target;
//                     coalesced with SetEngineEqBand per engine; a whole-EQ change = an EditGroup)
//   SetEngineEqBand   band, on, freq 1/10 Hz, gain 1/10 dB, Q 1/1000
//   SetEqAnalyzerTrack flag (1 = the analyzer / EQ LFO readback follow `engine`'s TRACK EQ, 2 = its
//                     kit's DELAY FEEDBACK EQ, 0 = back to the selected pad; session state, never in
//                     the document)
//   SetEngineEqLowCut on, freq 1/10 Hz (the TRACK EQ's LOW CUT; coalesced with SetEngineEq)
//   DismissSwingOffer -                      (global: the scene bar's track swing chip goes; session
//                     state, no history. Applying it = SetSwing, which also clears it)
//   SetPadSend        pad, fx (0 A reverb / 1 B delay / 2 C phaser), value 0..100 (the mixer's send
//                     knobs; coalesced per (engine, fx); several pads = an EditGroup)
//   SetKitFx          fx, param (kFxParamSpecs index: 0 LEVEL, 1..3 the send into FX n, 4.. the
//                     FX's own), value (the mixer's FX sections, `engine` = the kit; coalesced per
//                     (engine, fx, param))
//   SetDelayEq        on, gain 1/10 dB, lfo speed, lfo depth (the kit's DELAY FEEDBACK EQ, `engine` =
//                     the kit; SetEngineEq's args; coalesced with the two below per engine)
//   SetDelayEqBand    band, on, freq 1/10 Hz, gain 1/10 dB, Q 1/1000
//   SetDelayEqLowCut  on, freq 1/10 Hz
//   SetPadChord       pattern, pad, slot (0..2), offset (-12..12 semitones, 0 = unused) (the CHORD
//                     MEMORY dialog; coalesced per (engine, pattern) like SetLaneSmooth)
//   DismissMissingSamples -                  (global: clears `missing_samples` once reported; session
//                     state, no history)
//   PadsParamGesture  phase (0 begin / 1 end): multi-pad sampler gesture. Snapshots every pad's
//                     scalar params in `engine` and opens / closes a history group (one undo step,
//                     no clamping drift across drags).
//   EditPadsParam     padMask (uint16), param (OxoDrumsPadParam), mode (0 absolute / 1 relative from
//                     gesture start / 2 relative incremental nudge), valueOrDelta.
//   ClearPads         padMask (uint16): clears every non-empty / missing pad in `padMask` in one
//                     undo step.
typedef enum OxoDrumsPatternCommand {
    OxoDrumsPatternSetStep = 0,
    OxoDrumsPatternSetLaneLastStep,
    OxoDrumsPatternSetPatternLastStep,
    OxoDrumsPatternSetResolution,
    OxoDrumsPatternSetDirection,
    OxoDrumsPatternSelect,
    OxoDrumsPatternCopy,
    OxoDrumsPatternSwap,
    OxoDrumsPatternClear,
    OxoDrumsPatternShift,
    OxoDrumsPatternDouble,
    OxoDrumsPatternHalve,
    OxoDrumsPatternSetSwing,
    OxoDrumsPatternSetSequencerOn,
    OxoDrumsPatternSetLaunchGrid,
    OxoDrumsPatternResync,
    OxoDrumsPatternSetPadMute,
    OxoDrumsPatternSetPadSolo,
    OxoDrumsPatternSetEngineMute,
    OxoDrumsPatternSetEngineSolo,
    OxoDrumsPatternResetLane,
    OxoDrumsPatternSetEngineLevel,
    OxoDrumsPatternSelectScene,
    OxoDrumsPatternCopyScene,
    OxoDrumsPatternSwapScene,
    OxoDrumsPatternSetScenePatterns,
    OxoDrumsPatternSetSceneLaunchGrid,
    OxoDrumsPatternSetLaneSmooth,
    OxoDrumsPatternEditGroup,
    OxoDrumsPatternSetEngineOutput,
    OxoDrumsPatternSetPadMix,
    OxoDrumsPatternSetNote,
    OxoDrumsPatternSetEngineEq,
    OxoDrumsPatternSetEngineEqBand,
    OxoDrumsPatternSetEqAnalyzerTrack,
    OxoDrumsPatternSetEngineEqLowCut,
    OxoDrumsPatternDismissSwingOffer,
    OxoDrumsPatternSetPadSend,
    OxoDrumsPatternSetKitFx,
    OxoDrumsPatternSetDelayEq,
    OxoDrumsPatternSetDelayEqBand,
    OxoDrumsPatternSetDelayEqLowCut,
    OxoDrumsPatternSetPadChord,
    OxoDrumsPatternDismissMissingSamples,
    OxoDrumsPatternPadsParamGesture,
    OxoDrumsPatternEditPadsParam,
    OxoDrumsPatternClearPads,
} OxoDrumsPatternCommand;

// Multi-pad sampler parameters (`OxoDrumsPatternEditPadsParam`, Swift `DrumsPadParam` mirrors).
typedef enum OxoDrumsPadParam {
    OxoDrumsPadParamSampleGainDb = 0,
    OxoDrumsPadParamStartPm,
    OxoDrumsPadParamEndPm,
    OxoDrumsPadParamLoopPm,
    OxoDrumsPadParamRandomStart,
    OxoDrumsPadParamLoopCrossfade,
    OxoDrumsPadParamOctave,
    OxoDrumsPadParamCoarse,
    OxoDrumsPadParamFine,
    OxoDrumsPadParamPortamento,
    OxoDrumsPadParamAnalog,
    OxoDrumsPadParamLfoRate,
    OxoDrumsPadParamLfoDepth,
    OxoDrumsPadParamFilterHpf,
    OxoDrumsPadParamFilterGain,
    OxoDrumsPadParamFilterLpf,
    OxoDrumsPadParamFilterLpfReso,
    OxoDrumsPadParamFilterBassComp,
    OxoDrumsPadParamFilterKeyToLpf,
    OxoDrumsPadParamFilterVelToEnv,
    OxoDrumsPadParamFilterEnv,
    OxoDrumsPadParamEnvAttack,
    OxoDrumsPadParamEnvDecay,
    OxoDrumsPadParamEnvSustain,
    OxoDrumsPadParamEnvRelease,
    OxoDrumsPadParamEnv2Attack,
    OxoDrumsPadParamEnv2Decay,
    OxoDrumsPadParamEnv2Sustain,
    OxoDrumsPadParamEnv2Release,
    OxoDrumsPadParamOutputSpread,
    OxoDrumsPadParamOutputPan,
    OxoDrumsPadParamOutputSampleDelay,
    OxoDrumsPadParamVelToLevel,
    OxoDrumsPadParamOutputLevel,
    OxoDrumsPadParamTrimStartRatio,
    OxoDrumsPadParamTrimEndRatio,
    OxoDrumsPadParamLoopMode,
    OxoDrumsPadParamSynthVoiceMode,
    OxoDrumsPadParamLfoTarget,
    OxoDrumsPadParamFilterBypass,
    OxoDrumsPadParamFilterLpfSlopeDb,
    OxoDrumsPadParamFilterEnvSource,
    OxoDrumsPadParamOneShot,
    OxoDrumsPadParamChorusMode,
    OxoDrumsPadParamEqOn,
    OxoDrumsPadParamChokeGroup,
} OxoDrumsPadParam;

typedef enum OxoDrumsPadParamMode {
    OxoDrumsPadParamAbsolute = 0,
    OxoDrumsPadParamRelativeFromGesture = 1,
    OxoDrumsPadParamRelativeNudge = 2,
} OxoDrumsPadParamMode;

// Trim cursor relative delta scale: 100000 = 100% of each pad's sample length.
#define OXO_DRUMS_TRIM_RATIO_SCALE 100000

// SetNote's `played`: mode (oxo::drums::PadPlayMode, non-zero) in bits 16+, the
// value + 1024 below.
#define OxoDrumsPlayedNote(mode, value) (((mode) << 16) | (((value) + 1024) & 0xFFFF))
#define OxoDrumsPlayedNoteMode(played) ((played) >> 16)
#define OxoDrumsPlayedNoteValue(played) (((played) & 0xFFFF) - 1024)

// The sequencer CLIPBOARDS (DocumentEngine::SequencerClipboardSize /
// PasteSequencerClipboard, hooks `sequencerClipboardSize` /
// `pasteSequencerClipboard`; Swift DrumsSequencerClipboard MIRRORS it).
typedef enum OxoDrumsSequencerClipboard {
    OxoDrumsClipboardPattern = 0,     // a whole pattern (`oxo_drums_pattern`)
    OxoDrumsClipboardPadEvents = 1,    // one pad's EVENTS (every lane) in a pattern (`oxo_drums_pad_events`)
    OxoDrumsClipboardPadWithEvents = 2, // the PAD document + `events` (Copy / Paste pad w/ events: a pad
                                        // load into the SELECTED pad, events into its track's current
                                        // pattern). Shapes: DrumsDocument.hpp PadEventsDoc
    OxoDrumsClipboardMidiFile = 3,     // not a clipboard: a Standard MIDI File. PASTE = its bytes replace
                                       // the pattern ("Import MIDI file...", a `.mid` dropped on the
                                       // sequencer; DrumsCore/MidiImport.hpp), returns
                                       // OxoDrumsMidiImportResult. COPY = the pattern as one ("Export MIDI
                                       // file...", a PATTERNS chip dragged out; MidiExport.hpp)
} OxoDrumsSequencerClipboard;

// A MIDI file paste's result: status (oxo::drums::MidiImportStatus: 0 done,
// 1 not a MIDI file, 2 SMPTE time, 3 no note) in bits 0..7, the notes left
// out (no pad for them / past the pattern's 8 bars / 128 steps) above.
#define OxoDrumsMidiImportResult(status, skipped) ((status) | ((skipped) << 8))
#define OxoDrumsMidiImportStatus(result) ((result) & 0xFF)
#define OxoDrumsMidiImportSkipped(result) ((result) >> 8)

typedef enum OxoDrumsEditGroupPhase {
    OxoDrumsEditGroupBegin = 0,
    OxoDrumsEditGroupFlush = 1,
    OxoDrumsEditGroupEnd = 2,
} OxoDrumsEditGroupPhase;
