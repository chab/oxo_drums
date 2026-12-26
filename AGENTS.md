# oxo_drums — AI catchup

What a new contributor or AI coding agent must know to work on this repo:
rules, architecture contracts, build / test commands, and non-obvious engine
and UI invariants. History lives in git; keep this file current, not
chronological.

STATUS: macOS VST3 + AUv2, Windows x64 VST3 (VSTGUI editor), and iPad AUv3
(own touch UI, section "iPad AUv3 > iPad UI"). Every build reads WAV / AIFF /
FLAC (section FLAC). LICENSING: MIT open-source; the desktop plug-ins (macOS
VST3 / AUv2, Windows VST3) are free and fully usable (no license dialog); the
iPad App Store build keeps its free tier + IAP (section "iPad AUv3"). TWO
FACTORIES: the open-source plug-in ships a small free starter `Factory`
(tracked in `Shared/Resources/Factory`, samples/presets excluded from MIT —
demo/trial use only); the full paid content is `Oxo Factory` (own installer,
gitignored in `Shared/Resources/Oxo Factory`). `$FACTORY` = `Oxo Factory` when
installed, else the free starter `Factory` — section "FACTORY LIBRARY".

## Session rules

- Commit at every significant step. COMMIT MESSAGES: subject + body only,
  NO AI attribution lines/trailers.
- SMALL/MEDIUM changes: typecheck + Windows syntax check. Build and run full
  tests after big changes (engine / codec / kernel / hooks): the test suites +
  `./build_vst3.sh`.
- Answers terse. Read only the line ranges needed. Filter build/test
  output — never dump full logs into the conversation.

## What this app is

Oxo Drums = a Geist alternative (FXpansion dropped it). 4 ENGINES
(`kEngineCount`, everything is parametrized on it), each = a KIT of 16
PADS + 16 PATTERNS of 128 steps (`kStepCount`, was 64 until
2026-12; see Engine facts > 128 STEPS). **UI NAME = TRACK**: every string the user
reads says "track" (Rename / Copy / Save track as... / "TRACK n LEVEL");
the CODE says "engine" (`EngineDoc`, `DrumsEngineTabs`...) — never rename
the code. Same rule: the wave POSITION slider's UI NAME = SLICE (last
changed, lane menu, MIDI map, VST3 / AU parameter titles); the code,
keys (`wave_position`, lane `position`) and comments keep POSITION. Every pad is a full Oxo Simple voice (stereo HD sampler, Roland-inspired 4-pole filter (IR3109), ADSR, ENV2, 4-band EQ, JUNO chorus, sample delay — slot chain EQ >
CHORUS > SAMPLE DELAY, Simple's `Chorus.hpp` verbatim). Panel OUTPUT row =
Simple's: CHORUS chip over SPREAD, SAMPLE DELAY over PAN; NO output chip
(a pad's bus is set in the MIXER only).

Canvas = four panels + top bar + scene bar: Browser (top-left),
Sequencer (top-right: 16 pad GATE rows + ONE parameter lane for the
selected pad), Pads (bottom-left, 4 x 4), the Oxo Simple panel
(bottom-right, the SELECTED pad — one pad is always selected; no CLEAR /
LOAD buttons: clear = pad menu, load = Browser / drop).

| | Oxo Simple | Oxo Drums |
|---|---|---|
| Slots | 1 | 64 = 4 engines x 16 pads (`kSlotCount`), `kVoicesPerSlot` 4 |
| Sequencer | none | Steps core, one `PadSequencer` per engine, one track per pad |
| MIDI in | Omni chromatic | pad = (engine channel, pad note); engines on channels 1..4 |
| Outputs | MASTER | MASTER + 7 stereo OUTs: pad `output` TRACK (0) / OUT n, track `output` MASTER / OUT n (MIXER), menu bypass |

## Repo layout (self-contained)

- `EngineCore/` — sampler core `oxo::sampler`, header-only C++17.
  `make -C EngineCoreTests test` (367);
  one test: `./EngineCoreTests/build/engine_core_tests <substring>`.
- `StepsEngineCore/` — steps core `oxo::engine`, `kTrackCount` 16 = one track
  per pad of ONE engine, `kCCLaneCount` 19 (one per mod lane).
  `make -C StepsEngineCoreTests test` (116).
- `DrumsCore/` — OWNED `oxo::drums`, header-only, no threading:
  `PadSequencer.hpp` (one engine's sequencer: wall-beat continuity, host
  loop-wrap free-run, relocate re-anchor + step refire, resync, quantized
  `ArmLaunch`), `DrumsPlayEngine.hpp` (`SamplerEngine` + 4 sequencers;
  `Process` = sequencer events at sample offsets merged with host MIDI,
  HOST WINS ties), `DrumsDocument.hpp` (the document), `SampleFiles.hpp`
  (refs / roots / files), `FlacFile.hpp` (FLAC, below; `vendor/dr_flac.h`
  v0.13.4 @ dfe8377, public domain, internal linkage per TU), `Geist*.hpp`.
  `make -C DrumsCoreTests test` (74; `DrumsFreshPadIsBitTransparent` = the
  HD promise on the Drums path; FLAC tests use `fixtures/flac_*`).
- `OxoDrumsAudioUnit/` — the ENGINE-SIDE code both plugins share + the iPad
  appex: `DSP/` (kernel, `OxoDrumsDocumentHost.hpp`,
  `OxoDrumsDocumentEngine.hpp`, `OxoDrumsPatternCommand.h`), `Parameters/`,
  `Common/Utility/*.swift` (SampleLibrary...), `Common/Bridge/
  DrumsEngineBridge.swift` (the Swift wiring BOTH plugins run; AU-side
  because the standalone app has no engine), `Common/Audio Unit`, `UI`.
- `Shared/` — the SwiftUI (mac VST3 editor + iPad): Simple's panel files
  (`OxoSimple*`, `SampleStore` — they ARE the Simple panel, keep the names)
  + the Drums files (`Drums*`).
- `OxoDrumsVST3/` — mac + Windows plugin (processor / controller / engine
  `OxoDrumsVst3Engine.h`, hooks `OxoVst3Bridge.h`, mac bridge
  `source/editor/OxoVst3EditorBridge.swift`, Windows editor
  `source/editor/OxoWin*`). `build_vst3.sh`.
- `OxoDrums/` + `OxoDrums.xcodeproj` — the iPad app + appex.
- `tools/` — `geist_import`, `geist_track_export`, `geist_factory.sh`, `gen_win_theme.py`,
  `als_import/als_to_oxd.py <set.als | folder>... [--out DIR] [--force]`
  (Ableton Live set -> consolidated `.oxd`, default `$LIBRARY/User/
  Presets`; Drum Rack -> track 1 (note 36 = pad 1), Session clips ->
  patterns, off-grid -> SHIFT, muted notes dropped, Classic Simpler with an
  audible envelope -> ENV, LP / HP -> LPF / HPF; audio tracks -> tracks 2..4,
  one pad hit on step 1; tracks 0 dB, master -6; every approximation printed;
  hashes are filled at load),
  `packs/prepare_pack.py [--pack NAME]` (User or `Packs/NAME`: re-points
  the documents' `.samples` copies at the pack's `Samples/` tree — by audio
  hash, else the hand-made sub-folder named in the document; `-n` / `--dry-run`),
  `packs/convert_to_factory.py [--pack NAME] [--name PACK]` (a PREPARED pack
  -> `Shared/Resources/Oxo Factory/<Section>/<PACK>/` (the default `--out`
  of every pack tool = the PAID factory; `--out Shared/Resources/Factory`
  for the free one), source untouched, merge:
  documents replaced, a sample with other audio stops the run unless
  `--force`; audio (file bytes) a HIGHER-ranked pack already ships is not
  copied, the refs point there — `PACK_PRIORITY` (`Oxo` > others by name);
  then the factory check,
  and on "same audio twice" a `Fix duplicates? [y/N]` (terminal, real run):
  best-ranked copy kept, every factory document re-pointed, others deleted;
  `--check` alone = the installers' gate, never asks),
  `packs/check_factory.py [--out DIR] [--no-orphans] [--repair [-n]]` (= the installers'
  gate `check_factory(out, orphans=True)`: same checks incl. `sample_hash`
  (layout: the DEMOS `Demos/*.oxd` / `Presets/*.oxd` sit loose, no pack
  folder, allowed; Demos / Presets OPTIONAL sections, the installers do not
  require nor create them),
  + every unused sample = error, per-pack orphan recap; exit 1 on any;
  `--repair` first re-points DOCUMENTS whose ref is missing / outside the
  factory at `Samples/` by `sample_hash`, else by file name (other audio
  refused, ties = best folder match), a layer's `display_file_name` (= the
  name the user sees) equal to the old file stem follows the rename; NEVER
  moves a sample, the rest is reported),
  `packs/promote.py [--new-samples DIR]` (every document of the library's
  `User/{Presets,Tracks,Kits,Pads}` MOVES into the factory — same section +
  file name there = replaced in place, else `<Section>/Oxo/...` (Pads /
  Presets: `Pads/...` / `Presets/...`, no pack level); every non-factory
  sample ref (consolidated `.samples` copy...) is re-pointed at the factory
  sample with the SAME AUDIO whatever its name (file bytes, else decoded
  WAV values: a Float32 copy of an Int16 file matches), hash + display /
  source / pad names equal to the old file name follow; audio the factory
  lacks = refused, or copied to `Samples/DIR/` with `--new-samples`; then
  refused (stays in User) unless it passes the factory check where it
  lands; plan, `[y/N]` (user's terminal: it deletes the User copies),
  then the check without orphans; `.samples` folders left in User; the
  `/Library` copy is not re-synced),
  `packs/simple_to_pads.py [-n]` (Simple's `Shared/Resources/Presets/*.oxs`
  -> `Factory/Pads/<folder>/`, each embedded blob -> one WAV per audio
  hash in `Factory/Samples/Oxo/<sub>/`; re-run safe: a sample moved
  by hand is found by hash and the pads follow),
  `reset_dev` (mac: back to a first-time user — preferences, support folder,
  user library, factory — each step confirmed, default No),
  `flac/flac_tool` (`make -C tools/flac`: hash / same, by decoded audio),
  `flac/folder_to_flac.py (<folder> | --factory [DIR]) [-n]
  [--remove-sources]` (every WAV / AIFF of a tree -> `.flac` beside it, a
  float WAV -> 16 / 24-bit (FLOAT WAVs), bit-checked; the tree's documents
  re-pointed whatever the ref form — `$PRESET` / `$LIBRARY` (--library) /
  `$FACTORY` (--factory-root, or DIR with --factory) / absolute — with that
  layer's hash),
  `bench/` (render CPU, below),
  mac / Windows installers. `GeistImportTests/` (11, real fixtures).
- `third_party/` — `vst3sdk` (v3.7.12_build_20, MIT) and `AudioUnitSDK`
  (1.4.0, Apache 2.0) as git submodules, plus vendored single-header
  `nlohmann_json` (v3.12.0, MIT). Never edit the submodules directly: SDK
  fixes are string patches on generated copies in `OxoDrumsVST3/CMakeLists.txt`.

## Build & verify

- mac: `./build_vst3.sh` (CMake Xcode, Release, installs
  `~/Library/Audio/Plug-Ins/VST3/OxoDrums.vst3` + `Components/Oxo
  Drums.component`, runs the validator: 47/47). `--no-install` = nothing
  in ~/Library (use it while testing the pkg: a dev copy beside the pkg's
  = two plug-ins with the same UIDs).
- Tests: `make -C {DrumsCoreTests,EngineCoreTests,StepsEngineCoreTests,
  GeistImportTests} test`.
- iPad: `xcodebuild -project OxoDrums.xcodeproj -scheme OxoDrums
  -destination 'generic/platform=iOS Simulator' -derivedDataPath
  /tmp/oxo_drums_ios_dd CODE_SIGNING_ALLOWED=NO build` (builds clean since
  2026-10-06). `Shared/Resources/Oxo Factory` is an EXPLICIT FOLDER of the
  synchronized `Shared` group (Oxo Simple's setup): copied whole as
  `<appex>/Oxo Factory` (where `DrumsLibrary.factoryRootURL` looks),
  excluded from the app target; `Resources/Factory` (the free starter) is
  an explicit folder excluded from BOTH targets (the iPad always ships the
  full content, the IAP unlocks the panel).
- Windows code syntax check on macOS (MSVC differences NOT caught; a real
  Windows build is the final gate), from `OxoDrumsVST3/source/editor`: `c++ -std=c++20
  -fsyntax-only -DSMTG_OS_MACOS=1 -I. -I.. -I../../..
  -I../../../OxoDrumsAudioUnit/Parameters
  -I../../../OxoDrumsAudioUnit/DSP -I../../../third_party/vst3sdk/vstgui4
  -I../../../third_party/vst3sdk -I../../../third_party/nlohmann_json/
  include OxoDrumsEditorViewWin.cpp` (only the non-`_WIN32` branches).
- Linux VST3 (`x86_64` / `aarch64`): shares the VSTGUI editor (`OxoDrumsEditorViewWin.{h,cpp}`, `OxoWin*.h` + `OxoLinuxPlatform.h` + `OxoLinuxXdnd.{h,cpp}`) via VSTGUI's X11/XCB + Cairo + Pango + Fontconfig backend (`VSTGUI_STANDALONE=OFF` so gtkmm-3.0 is not required). Dev build: `./build_linux.sh` (`--no-install`, `--skip-validator`) installs into `~/.vst3`. Storage: support `$XDG_CONFIG_HOME/Oxo Music/Oxo Drums`, library `XDG_DOCUMENTS_DIR/Oxo Music/Oxo Drums`, factories `$XDG_DATA_HOME/Oxo Music/Oxo Drums/{Oxo Factory,Factory}` with `/usr/local/share/...` fallback. Async zenity/kdialog file dialogs, freedesktop Trash, curl update check (`oxo_drums.linux`). Release packaging: `tools/prepare_linux_installer {build,package}` + `.github/workflows/linux-release.yml` (Debian 12 glibc 2.36 ceiling, static libstdc++/libgcc, universal x86_64+aarch64 `.tar.gz` + free `Factory/`); paid content: `tools/prepare_linux_factory_installer` -> `.zip` + `install.sh`.
- iPad UI checks (simulator screenshots, no touch): see "iPad AUv3 >
  iPad UI > Checking it".
- iOS STACK (appex crashed at load in AUM, 2026-10-26): main thread 1 MB,
  audio threads smaller (mac: 8 MB, hides it). `ConfigSnapshot` ~258 KB,
  `HistoryEntry` ~55 KB: NEVER by-value temporaries / locals of them (at
  -O0 each gets its own slot) — `NewEngineSnapshot` / `NewPatternSnapshot`
  (heap), `ConfigTimeline::InsertSlot`, `PadSequencer::ClearLaunch`. Device
  crash logs: `xcrun devicectl device copy from --device <UDID>
  --domain-type systemCrashLogs --source / --destination /tmp/ipad_crash`
  (`.ips` = 1 header line + JSON). Device build: `-destination
  'generic/platform=iOS'` (+ the command above's flags); frame sizes =
  `sub sp, sp, #0x.., lsl #12` in `objdump -d` of the appex's
  `.debug.dylib`.
- CPU (2026-11): the schemes' Run = Debug = C++ at -O0 (~4x Release):
  judge AUM's DSP % on a Release build. Render-path rules: no big
  value-initialized locals per track / block (`GeneratedEvents` ~50 KB was
  built 64x per block = 90% of the playing CPU; now `PadSequencer::
  generated_` scratch), an IDLE slot (no voice / tail, effects at rest, no
  tap) is skipped in `RenderAddRouted` (only its FREE LFO phase advances).
  Effects SLEEP: ON effects fed silence whose output stays < -120 dBFS
  (`kEffectsSleepPeak`) for `kEffectsSleepSeconds` 0.5 sleep too
  (`SlotEffectsAsleep`); the next voice / tap wakes them through `Reset()`
  (chorus / EQ LFO phase restarts). Track EQ (4) does not sleep.
- ENGINE BUILD FLAGS = `-O2` + IEEE math on every product: iPad = project-level Release `GCC_OPTIMIZATION_LEVEL = 2`
  (Xcode's default is `-Os`); mac VST3 = `OxoDrumsVST3/CMakeLists.txt`
  (the Xcode generator gave the target `-O1`, from Swift's `-O`; the SDK's
  `-ffast-math -ffp-contract=fast` and Windows `/fp:fast` are removed from
  its directory options); Windows = CMake Release `/O2`. The AUv2 target
  (`-O3`) only compiles the SDK's wrapper. Check after a toolchain / CMake /
  project change: the `-O` in `OxoDrumsVST3/build/build/OxoDrumsVST3.build/
  Release/**/*-common-args.resp`, `xcodebuild -showBuildSettings`.
  BENCH `make -C tools/bench [compare]` (`ARGS="x.oxd --runs N --seconds
  S --block F"`): the kernel + document engine render path, a preset
  PLAYING, 44.1 kHz, 256 frames default, 16 outs; only the process() calls
  are timed; prints % of one core, master level, sounding voices and a HASH
  of every output sample. RENDER OPTIMIZATIONS MUST KEEP THE HASH of every
  factory demo (`for f in "Shared/Resources/Oxo Factory"/Demos/*.oxd; do
  tools/bench/build/bench_O2 "$PWD/$f" --runs 3 --seconds 10; done`, before
  vs after). Flags (Demo 808 HD, M4): `-O2` 0.89 %, `-Os` 0.99, `-O1`
  fast-math 0.92. Render pass 2026-11-21 (f5b5159, 3c06add): 18 presets'
  sum 20.1 -> 9.3 % at 256 frames, Demo 808 HD 0.88 -> 0.39 (64 frames
  1.36 -> 0.64), bit-identical. What it found / rules:
  - the voice loop's per-sample helpers MUST inline (`OXO_ALWAYS_INLINE`,
    `EngineCore/InlineHint.hpp`: `AmpEnvelope::Next`, playhead `Taps` /
    `Advance`, the sample reads); left as calls they cost ~half the CPU.
  - `Voice::RenderAddPlain`: a block with nothing modulating (neutral LFO,
    transparent filters, no loop, no wave blend) skips that per-sample
    work, same arithmetic; FREE LFO depth 0 passes `externalLfoNeutral`.
  - a fixed cost PER RENDER CALL (the sequencer splits blocks at events,
    AUM runs 64-256): keep per-call work O(active) — `MidiActivityMask`
    (preview notes = bit words), control masks / SMOOTH cached by
    `PadSequencer::ConfigRevision`, `TrackEmitsNothing` skips empty tracks'
    step walk, idle slots build no modulated `SlotConfig`, no `pow` per
    idle slot (`LfoRateKnobToHz` tabulated). Left: the step walk of the live
    tracks (~10 % at 64 frames), `RenderAddRouted`'s per-slot preamble.
- EDIT path (2026-11): a pad's `slot` holds its AUDIO (every round-robin
  layer's file bytes): never copy a `PadDoc` / `SamplePresetSlotDoc` per
  edit. `BuildConfigBuffer` (every mixer / track / FX edit's
  `RebuildLiveConfig`) reads the pads in place through
  `EncodeConfigBuffer(preset, slotAt)`; it used to copy all 64 slots = a
  heavy track made every mixer knob lag ~1 s on the iPad (130 ms per tick
  at -O0 on the mac for 16 x 8 x 500 KB). The panel blob push before a
  config-rebuilding pattern command runs once per pattern gesture.
- Shared/ Swift: zero warnings, keep it that way. Fast mac typecheck (from
  the repo root, = the CMake editor target): `swiftc -typecheck
  -swift-version 5 -D OXO_VST3 -target arm64-apple-macos14.0 -sdk "$(xcrun
  --sdk macosx --show-sdk-path)" -import-objc-header OxoDrumsVST3/source/
  editor/OxoVst3Editor-Bridging-Header.h -I OxoDrumsVST3/source/editor
  Shared/*.swift OxoDrumsAudioUnit/Common/Utility/*.swift
  OxoDrumsAudioUnit/Common/Bridge/*.swift OxoDrumsVST3/source/editor/
  OxoVst3EditorBridge.swift`.

## Document (`DrumsCore/DrumsDocument.hpp`, schema v1)

JSON tagged by `format` + `version` (newer version = `kUnsupportedVersion`,
wrong tag = `kWrongKind`; else tolerant: unknown keys ignored, missing =
default, short arrays padded). C++ is the codec's source of truth; Swift
goes through it. Extensions: preset `.oxd`, track `.oxdtrack`, kit
`.oxdkit`, pad `.oxdpad` (`DrumsStore.documentFileKinds`, Windows
`storage::DocumentKind`; the engine dispatches on the CONTENT tag,
`DocumentKindOf`). `DrumsStore.legacyDocumentFileKinds` (`.oxodrums` /
`.oxokit` / `.oxopad`) is TEMPORARY — the library is empty now, delete it.

- CHORD MEMORY (2026-12, Oxo Sample's, per pattern AND pad): a pattern's
  pad object `chord` = 3 semitone offsets -12..12 (0 = unused, slots keep
  their place; omitted while all 0) -> the steps core's
  `outputChordIntervals` (BuildPatternSnapshot): every SEQUENCER note of
  the pad + each non-zero offset, after PITCH / OCTAVE (pad clicks / host
  MIDI / capture: the played note only). Command `SetPadChord` (pattern,
  pad, slot, offset; coalesced per pattern). Travels with the pad's lanes
  (pattern copy / swap, pad EVENTS clipboard); Clear resets it. Dialog =
  the PATTERN row's Chord chip (3 units, label = "Chord" + the non-zero
  offsets, e.g. "Chord +3 +7 -12"; lit = the selected pad has an offset):
  `DrumsChordMemoryDialog` / Windows `DrumsChordDialog`, solid lane-colour
  bars. 3 = a pad's `kVoicesPerSlot` 4 voices minus the root (nothing
  stolen within one hit).
- VOICES: a pad = MONO or POLY 4 (`kVoicesPerSlot`; Simple's 6 / 8 clamp
  to 4). The Simple panel's voice count chip (4 / 6 / 8) is HIDDEN
  (`SimpleFeatures.showsPolyVoiceCount`, Windows `kShowsPolyVoiceCount`),
  the POLY / MONO chip reads "POLY 4" (`SimpleFeatures.voiceModeLabel`,
  Windows `kPolyLabel`). Oxo Simple keeps its chip.
- **pad** `oxo_drums_pad`: `{name, slot}` — `slot` = Oxo Simple's slot
  object VERBATIM (`EncodeSlot` / `DecodeSlotObject`) EXCEPT the audio (see
  SAMPLE FILES). = the pad CLIPBOARD and the `.oxdpad` file. **Simple's
  `.oxs` (`oxo_simple_preset`) is the SAME document** with the audio
  embedded: `DocumentKindOf` maps it to `kPad`, it loads wherever a pad
  does, its bytes land in `User/Generated/Imported` at the next persist
  point. Simple reads an `.oxdpad` by resolving the refs into bytes.
- **kit** `oxo_drums_kit`: `{name, pads[16], fx}` (`fx` = the SEND
  EFFECTS + the pads' sends, see Engine facts; omitted while fresh). Fresh = `kDefaultKitName`
  "New Kit"; shown right-aligned in the PADS BAR (sample-name look, click =
  rename, `renameKit` hook); "Save kit as..." proposes kit name (not "New
  Kit") || track name (not "Track n") || preset name (not "New Preset").
- **track** `oxo_drums_track` (`kEngineFormat`): one preset engine object
  + the tag = the TRACK CLIPBOARD (mac pasteboard
  `com.oxo.music.oxodrums.track`, Windows `Clipboard/track.json`) and the
  `.oxdtrack` file. LOADING one (`DocumentHost::AdoptEngineLocked`): kit +
  16 patterns + current pattern + name come in, the destination KEEPS its
  MIDI channel and LEVEL, mute / solo OFF, one undo step. Routes: `Load`
  (paste, Browser double-click -> SELECTED track) and `LoadTrack(bytes,
  folder, sourceEngine, targetEngine)` (a `.oxdtrack` into track N, or one
  track of a `.oxd` / `.geist` — the Browser's "Import into Track N";
  samples resolve against the SOURCE file's folder). `PresetTrackList`
  = a preset's `[{name, empty}]` for that menu. Default names "Track 1".."4"
  (`kEngineNames`). TRACK SWING: + `swing` = the preset's swing at save /
  copy, ALWAYS written — 50 = OFF is a groove like any other (`TrackSwing`,
  -1 = no key = unknown: older files, `geist_track_export` passes
  `withSwing` false; a `.oxd` import takes the source preset's, a Geist
  import none). On load (track swing known and != ours): the other 3
  tracks have no note in any pattern -> applied, in the load's undo step;
  else OFFERED (`swingOffer_`, session only, summary `swing_offer`, 0 =
  none): scene bar chip "Swing n%" / "Swing OFF" (click = SetSwing) + x
  (`OxoDrumsPatternDismissSwingOffer`), in the gap after scene 8
  (`Scenes.swingOffer` / `kSwingOffer`). Cleared by any SetSwing, preset
  load, Initialize, undo / redo, the next track load. A preset load
  ignores tracks' swing (the preset's wins).
- **preset** `oxo_drums_preset`: `{name, sequencer_on, swing 50..75,
  launch_grid (16ths: 16 = bar, 0 = now), master_output_db (default
  -6 = `kDefaultMasterOutputDb`, `DrumsCore/MasterOutput.hpp`: the pads sum
  at unity with no headroom; = the knob's centre + double-click on mac
  (`TopBarVolumeKnob centerDb`) and Windows (`kMasterCenterDb`); -6 is
  EXACTLY x0.5 so the default is a lossless half, 0 dB bit-transparent —
  the kernel's `ApplyMasterOutputGain`, checked by
  `DrumsFreshPadIsBitTransparent`; Geist unity master imports as -6),
  selected_engine, selected_pad, scene_launch_grid, selected_scene,
  sequencer_zoom (FILE unit = 64 / visible steps, 0.5..8, whatever
  kStepCount: `EncodeSequencerZoom` / `DecodeSequencerZoom`; the summary
  JSON to the editors carries the in-memory zoom 1..16), sequencer_center (step), scenes[8], engines[4]}`; engine = `{name, midi_channel (0 = omni), mute,
  solo, level_db (-48..12), output (0 MASTER / 1..7 OUT n), eq (the TRACK
  EQ = Simple's slot `eq` object, omitted while fresh), current_pattern,
  kit, patterns[16]}` (a track load keeps the place's channel / level /
  output; the EQ comes WITH the track); pattern =
  `{name, resolution, direction, pads[16]}`; pad lanes = `gate (0 = no
  note, else its NOTE LENGTH in steps 1..128, see below), velocity,
  length, pitch (-12..12), octave (-3..3), probability (0..8: 1/1 1/2 2/2 1/4..4/4 1/8 8/8, cycles on the pad's
  GATE LOOPS, not bars (`oxo::engine::GateLoopIndex`: one loop = the gate
  lane's last step, ping-pong = there and back, counted from the anchor =
  transport start / resync, so a launch keeps the phase); the sequencer's
  top-left COUNTER = the SELECTED pad's gate loop, computed in the UI from
  the playhead step (Swift `DrumsStore.gateLoopIndex`, Windows
  `drumsmodel::GateLoopIndex`, both mirrors), click = /4 <-> /8, session
  only), hold (0 OFF /
  1 HOLD / 2 LEGATO = the core's tie lane), shift (-90..90 hundredths of
  a step), repeats (1..4, default 1)` (see SHIFT / REPEATS) + 19 MODULATION LANES, one per
  sampler control target, all live, -100..100 offsets of the pad's knob:
  `start, end, loop, loop_mode, sample_delay, hpf, lpf, attack1, decay1, release1, attack2,
  decay2, release2, pan, level, position, send_a, send_b, send_c` (SEND FX A / B / C,
  2026-12: offsets of the pad's MIXER sends 0..100, `SamplerEngine::SlotSendLevel`
  on the send path, smoothable; a lane alone opens a closed send; menu column 1
  after Probability; the MIXER rows' LEVEL / SEND knobs show the orange ring:
  `DrumsStore.padMixModulation` / Windows `UiState::padMixModulation`, polled
  for the selected track's 16 pads through `padControlModulation` = raw slot,
  unlike `controlModulation`'s panel slot 0 = the selected pad; the panel's
  rings = mac `selectedSlotControlModulation`, Windows `ApplyPanelModulation`
  from `panelModulation_`, same controls both sides). `LaneKind` order (C++ `kLaneModFirst`..) is
  mirrored BY INDEX in Swift `DrumsLaneKind`. A lane = `{last_step, steps[],
  smooth}` written up to the last non-default value, OMITTED when all
  default (velocity 100, length 75, others 0, last step 16): an unused lane
  costs nothing and emits nothing (`ModLaneIsLive`). Polymetric: every lane
  keeps its own last step.
- Sizes: a preset's lanes are ~2 MB, so `PatternDoc.pads` /
  `EngineDoc.patterns` are VECTORS (always 16 once built by `MakeDefault*`
  / a decoder — never index a default-constructed one). `DrumsPlayEngine`
  = 740 KB sampler + 4 heap `PadSequencer` (580 KB each), move-only.
- Conversions: `BuildEngineConfig(preset)` goes through Simple's config
  buffer (one encoder for the slot fields), SINGLE mode, engine channels.
  `BuildEngineSnapshot`: 16 FIX tracks at note 60 + pitch, modulation lane k
  on the steps core's CC lane `k - kLaneModFirst` (`TrackConfig.ccSteps[]`
  / `ccNumber[]` / `ccStepCount[]` / `ccSmooth[]`), controller = the target
  code, `value + 101` wire. Mute / solo live in the pad's slot (the sampler
  skips inaudible pads), never `track.mute`. `kOutEventLimit` 2048,
  `kGeneratedCCIntentLimit` 128 x 16.
  Target codes (`ModLaneTargetCode`): ... 7 RELEASE (= RELEASE1), 13
  POSITION, 14 ATTACK2, 15 DECAY1, 16 DECAY2, 17 RELEASE2 (2026-11;
  attacks / decays captured at note-on, releases follow per block), 18..20
  SEND A..C (`kControlTargetSendFirstCode`; `kControlTargetCount` 20 = Swift
  `ControlTarget.slotTargetCount`). Pad
  target masks are uint32 (`ComputeControlTargetMasks`,
  `ApplyPadControlTargetMasks`, `kSmoothTargetCount` 32): room up to 32;
  the Sample-era CHANNEL sweep (`ApplyControlTargetMasks`) stays uint16
  and is unused in Drums. Wire controller = code | 0x40, so <= 63.
- POSITION = SLICE: `kControlTargetPositionCode` 13 is the one NON-offset
  target: the 1-based slice of the pad's single-cycle grid (0 = the
  trim's wave, max `kSliceMax` 200); `StartSlotVoice` moves the trim onto
  it and the voice CAPTURES it (`Voice::SetSlice`), so a ringing hit keeps
  its slice. No grid = inert; the lane dropdown greys it ("NO DIVISION").
  "Spread on >" (2026-11, replaced "Set to 1 -> N") under the lane chip:
  dropdown 1 / 2 / 3 / 4 / 6 / 8 bars (`spreadBars`, 4/4, steps from the pattern resolution, dimmed when
  not whole / < slices / > 128) -> `spreadSlices` / `SpreadSlices`: slice k
  at round(k x steps / slices), each note held to the next, the other
  gates of those steps cleared, every lane of the pad `steps` long, one
  undo step. mac anchor `.right` (top-aligned on the field's right).
- SHIFT / REPEATS (2026-10, Geist's graphs; fixed lanes after HOLD in the
  enum, after Length in the menu's column 1 = 11 / 6 / 10 columns: mac
  `DropdownRequest.columnSizes`, Windows `ParameterLanes()` row-major grid
  with -1 blank cells). Steps core (`OXO DRUMS`): `TrackConfig.shiftSteps /
  repeatsSteps` + counts. SHIFT moves the step's WHOLE tick (its CCs + note)
  by shift/100 steps (`kShiftStepMax` 90: never reaches a neighbour's tick);
  REPEATS = N hits step/N apart from the shifted start, each LENGTH% of its
  sub-step, the LAST carries the note's extra steps + the HOLD/LEGATO tie
  mode, CCs on the first hit only. `GenerateTrackEvents` walks one step
  ahead / two back and sorts its output by beat. OWNERSHIP (user decision:
  clamp): a step belongs to the config at its UNSHIFTED beat
  (`ConfigTimeline::ConfigStartAt` / `NextChangeAfter`, committed start
  kept across commits, cleared on a relocate, moved by a loop wrap): an
  early hit clamps onto its pattern's start (transport start / launch /
  resync fire it ON the boundary), a hit at / past the next change is
  dropped; inside a looping pattern early = really early. Retrigger: the
  steps in progress' past hits collapse into ONE hit at the range start
  (the latest). Zero shift + 1 repeat = the legacy walk. UI: lanes drawn
  generic (Shift bipolar "+71", Repeats "x2"); gate rows show a repeated
  note's first step split by dimmed lines (mac destinationOut, Windows a
  translucent black). Live record never writes SHIFT. Geist import: Shift
  0..1 = -1..+1 step -> round((v-0.5)*200) clamped +-90; Repeats 0..1 =
  1..8 -> 1 + round(v*7) clamped 4 (report note); fixture
  `GeistImportTests/fixtures/seq_preset.geist`.
- SMOOTH: per-lane slew 0..100 (`LaneDoc.smooth`, continuous mod lanes
  only: `LaneIsSmoothable` = minus POSITION / LOOP MODE / SAMPLE DELAY).
  Steps snapshot `ccSmooth[]` -> `PadSequencer::ComputeControlSmooth` ->
  `SamplerEngine::SetPadControlSmooth`; one-pole per block,
  `SmoothKnobToSeconds` (50 = 250 ms, 100 = 1 s). UI: mini knob under the
  lane dropdown.
- SCENES: `scenes[kSceneCount 8] = {name, patterns[4]}` ("engine e plays
  pattern p", always complete). A hand-picked pattern ALSO stores into the
  selected scene (auto-store). `SelectScene` arms every engine on the
  SCENE grid; `pendingScene_` while any engine waits. Copy / Swap whole
  scenes (name included), `SetScenePatterns` (the dialog), rename. Scenes
  and pattern selection are NOT undoable.
- LAUNCH GRIDS are USER PREFERENCES: still written in the document, never
  applied from one (shared defaults / Windows prefs, pushed at attach,
  kept across `AdoptPresetLocked` / `Initialize`, ignored by `IsDefault`).
- PENDING SWITCH (Oxo Steps' model): `SelectPattern` does not move
  `current_pattern`; it records `pendingPattern_[e]` + the sequencer's
  launch outcome counters and arms the kernel with the target snapshot.
  `ResolvePendingLaunches()` (editor poll, `DocumentBlobSize`, host chunk)
  commits once APPLIED and drops once CANCELLED (a stop; load / undo
  cancel). Editing the pending pattern re-arms it.

## SAMPLE FILES (`DrumsCore/SampleFiles.hpp`) — NEVER embed

A Drums document REFERENCES its audio. Per round-robin layer:
`sample_path` = a REF, `sample_hash` = BLAKE2b-128 hex of the in-memory WAV
blob (`sampleData` stays the in-memory cache: kernel / undo / clipboards
untouched). `sample_data` is omitted for a layer with a file, READ when
present (a Simple paste, a clipboard), written only for audio that could
not get a file. In MEMORY a path is ABSOLUTE (empty = UNBACKED). On DISK:
`$LIBRARY/...` (the content library, below; the code calls it the "data
folder": `DocumentHost::SetDataFolder`, `DefaultDataFolder()`),
`$PRESET/...` (the document FILE's folder; empty for the host chunk /
clipboards), `$FACTORY/...`, else absolute (a drop from anywhere, a Geist
library file). `MakeSampleRef` / `ExpandSampleRef`; tokenize order
`$PRESET` > `$FACTORY` > `$LIBRARY`; a root reached through a SYMLINK also
matches its real path.

- LIBRARY vs SUPPORT — two roots, content never mixed with technical files:
  - LIBRARY (`$LIBRARY`, Swift `OxoStorage.libraryURL`, Windows
    `storage::LibraryRoot()`): `~/Music/Oxo Music/Oxo Drums` (Windows: the
    Documents KNOWN FOLDER; the core's headless default uses
    `%USERPROFILE%/Documents`, the editor re-states the known folder on open;
    iPad: the app-group container). Tree: `User/{Presets,Tracks,Kits,Pads,
    Samples,Recordings}`, `User/Generated/{Processed,Imported,Dragged
    Samples}` (audio the APP wrote, referenced by documents / DAW projects,
    never swept, never listed), `Packs/<pack>/` (any folder copied there =
    a pack, no manifest; refs into it are `$LIBRARY/Packs/<pack>/...`, so a
    renamed pack folder breaks them — accepted). C++ `kUserFolder`,
    `kPacksFolder`, `kRecordingsFolder`, `kImportedFolder`,
    `kProcessedFolder`.
  - SUPPORT (`OxoStorage.containerURL`, Windows `storage::StorageRoot()`,
    C++ `DefaultSupportFolder()`): `~/Library/Application Support/Oxo
    Music/Oxo Drums` / `%APPDATA%\Oxo Music\Oxo Drums` — Themes/,
    `PresetStorage/theme.json` (the active theme, old folder name kept), clipboards, Windows prefs / MIDI mappings / voice tuning,
    `library_location.txt`.
  - LIBRARY LOCATION (Settings, mac + Windows; not iPad): path + Change...
    / Default + "Open library folder (size)". JUST SWITCHES the pointer
    (user decision: nothing is moved). One UTF-8 absolute path in
    `<support>/library_location.txt` (absent = default), read by C++
    `LibraryLocationOverride` (so a HEADLESS restore agrees), Swift
    `OxoStorage.libraryLocationOverride` / `setLibraryLocation`, Windows
    `storage::LibraryLocationOverride` / `SetLibraryLocation`. A change
    re-states the engine's `$LIBRARY` (`SampleStore.hostedSetLibraryFolder`
    -> `setSampleDataFolder`, Windows `ApplyLibraryLocation`) and rebuilds
    the Browser; other open instances follow at their next editor open.
- TWO FACTORIES (2026-12-09): `Factory` = the FREE starter (a kit, a
  track... ~40 samples; source `Shared/Resources/Factory`, shipped by the
  PLUG-IN installers) and `Oxo Factory` = the PAID content (source
  `Shared/Resources/Oxo Factory`, GIT-IGNORED whole: never in the public
  repo; its own installers `tools/prepare_mac_factory_installer`,
  `tools/prepare_win_factory_installer.cmd` + `win_installer/
  oxo_factory.{wxs,wxl}`, version `tools/oxo_factory_version.txt`), side by
  side in the same parent. Each installer MIRRORS ITS folder only (a fork's
  own `Factory` is never overwritten by the paid one; an engine update
  never re-downloads the content). The plug-in shows ONE: `$FACTORY` = the
  Oxo Factory when its `Samples/` exists (an empty leftover does not
  count), else the free one — C++ `PickFactoryFolder` /
  `DefaultFactoryFolder()`, Swift `DrumsLibrary.factoryRootURL`, Windows
  `storage::FactoryRoot()`, keep the three in step. ONE current value per
  process each (DocumentHost reads it at every use, no per-instance copy),
  RE-PICKED (2026-12-10) at a new instance (DocumentHost ctor), editor open
  and every Browser relist (FILES refresh icon, host back in front):
  `RepickDefaultFactoryFolder` / hook `repickSampleFactoryFolder`,
  `SampleStore.repickFactoryFolder`, Windows `RepickFactoryFolder` — the
  ENGINE FIRST, then the editor's twin (an engine behind the Browser would
  store a dropped Oxo Factory sample as an absolute path). So an install /
  removal while the host runs shows without a restart. So the Oxo Factory
  holds EVERY free file at the same path, same bytes (presets saved on the
  free starter keep working): gate `convert_to_factory.py --check --out
  <Oxo Factory> --free [<Factory>]` (`check_free_subset`), run by the Oxo
  Factory installers. Safety net: a `$FACTORY` ref missing from the Oxo
  Factory is read from the free one (`SampleRoots::factoryFallback`,
  `FactoryFallbackFile`; a file there tokenizes as `$FACTORY` too; an
  explicit `SetFactoryFolder` — iPad, tools — has no fallback). iPad: the
  appex bundles the Oxo Factory only. DEV MAC: a second symlink `sudo ln -s
  "<repo>/Shared/Resources/Oxo Factory" "/Library/Application Support/Oxo
  Music/Oxo Drums/Oxo Factory"`. Test `EveryOxoFactoryPadBrowsesItsFactory
  Folder` checks each factory ALONE (the free one must be self-contained).
- FACTORY LIBRARY: NOT in any plugin bundle (the AUv2 embeds its own VST3
  copy: it would ship twice). Source `Shared/Resources/Factory/{Samples,
  Presets,Tracks,Kits,Pads}` — GIT-IGNORED while it churns (only the
  `.gitkeep` are tracked; back it up outside git; a clone builds an EMPTY
  factory). Installed to `/Library/Application Support/Oxo Music/Oxo
  Drums/Factory` (mac pkg component, root-owned, wiped before install =
  mirror) / `%PROGRAMDATA%\Oxo Music\Oxo Drums\Factory` (WiX MSI); iPad = the
  appex bundle's `Resources/Factory` (`SetSampleFactoryFolder`). Code: C++
  `DefaultFactoryFolder()`, Swift `DrumsLibrary.factoryRootURL` /
  `factoryLibraryInstalled`, Windows `storage::FactoryRoot()`. Not
  installed = the Browser says "Factory library is missing", factory refs
  load as missing. DEV MAC: `sudo ln -s <repo>/Shared/Resources/Factory
  "/Library/Application Support/Oxo Music/Oxo Drums/Factory"` (a pkg
  install replaces the link by real files). TODAY (2026-12) that path IS
  that symlink: a factory edit in the repo is live at once. If a pkg
  install made it a real folder again, mirror by hand: `rsync -a
  --delete --exclude .DS_Store Shared/Resources/Factory/ "/Library/
  Application Support/Oxo Music/Oxo Drums/Factory/"`. Git-ignored =
  `rg` skips it: search it with `rg -uu`. Factory documents are saved
  UNconsolidated (they share `$FACTORY/Samples`); never edit a shipped
  factory sample in place (the hash identifies it).
- FACTORY LAYOUT = BY PACK (2026-10-04): every section holds one folder per
  pack, nothing loose: `{Samples,Presets,Tracks,Kits,Pads}/<pack>/...`
  (pack names still churn: `ls Shared/Resources/Factory/*`; the reduced
  test factory of 2026-10-04 = one pack `Chab`). `$FACTORY/Samples/<pack>/...` is in
  every shipped sample path, users' presets included: FROZEN at release
  (never rename / move a pack's samples after). Documents may move later
  (nothing references a document path). Gate: `convert_to_factory.py
  --check` (layout, every ref present + its `sample_hash`, no embedded
  audio, no `.samples`), run by `prepare_mac_installer` before the build
  and by `prepare_win_installer.cmd` on the staged copy (when `py` exists).
- WHERE AUDIO LANDS. Takes: `User/Recordings/<yyyyMMdd-HHmmss> <pad>.wav`
  (the bridge writes it). A DROP / Browser load of WAV / AIFF = referenced
  IN PLACE (`DocumentHost::LoadPadSampleFile` / `AddPadSampleLayerFile`,
  `ReadSampleFile`: WAV byte for byte, AIFF -> float WAV, NO length cap);
  anything else returns 0 and the bridge converts it (AVFoundation, 30 s
  cap) into a blob -> `User/Generated/Imported` at once. Imported also
  takes every blob that arrives embedded (`.oxs`, a Simple paste, a Logic
  promised-file drop). The audio editor's DRAG-OUT writes its selection to
  `User/Generated/Dragged Samples` (never swept); in our own window it lands
  on a PAD other than the edited (selected) one, never back on the editor
  (mac `isEditorDrag` / `AudioEditorDragSourceView`, Windows
  `Kind::kEditorAudio` / `isDraggingOut`). PADS + track tabs stay drop
  targets with the audio editor / EQ open (they cover the sampler zone
  only): `acceptsPadDrop` vs `acceptsSampleDrop` (+ no EQ), Windows
  `PadDropAccepted`. `User/Generated/Processed` = destructive EDITS: the
  panel returns a new sampleID with the same sourceFileName -> UNBACKED ->
  written at the next PERSIST POINT (`MaterializeUnbackedSamples`; = a
  file save and the host `getState`). A write failure leaves the blob
  embedded (never lost). Files under `$LIBRARY` are NEVER deleted or
  overwritten (`UnusedFilePath` ` -2` suffixes; recordings purge disabled,
  `canPurgeRecordings` false) — except the consolidated folder's sweep.
- LOAD (`ResolveSamples`): expand, read when `sampleData` is empty; a
  missing `.flac` / `.wav` falls back on the same stem in the other format
  (`ExistingSampleFile`, order flac > wav, NO hash
  check: a WAV with extra chunks hashes differently from the same audio out
  of a FLAC; the layer then points at the file found, the hash recomputed)
  — what lets the factory / a pack switch format without breaking saved
  presets and sessions; else `FindSampleByName` (same name under the
  document folder / its direct subfolders, the same fallback, hash-checked),
  else the FACTORY (`FactorySampleIndex`: `$FACTORY/Samples` listed once
  per resolve, same file STEM as the ref or `source_file_name`, any of the
  formats, KNOWN hash required — a consolidated iPad preset copied to the
  mac without its `.samples` finds its factory audio; a re-save then
  points at `$FACTORY`; a `$FACTORY` ref whose hash matches nothing = the
  factory REORGANIZED since (host session / preset of an older factory:
  folders flattened, WAV -> FLAC = other bytes): same stem + same length
  (first layer's `sample_length_smpl`), most folder names shared with the
  old path wins, a tie = missing), else MISSING: ref kept (a re-save preserves
  it), pad silent, summary `missing_samples` -> one alert
  (`reportMissingSamples`), the cell says "missing file". A file whose
  length changed re-clamps the trim.
- CONSOLIDATE ("Consolidate samples" box in the SAVE dialogs, prefs
  `consolidate_presets` / `_tracks` / `_kits`): `ConsolidateSamples` copies
  every sample into `<file folder>/<name>.samples`
  (`ConsolidatedSamplesFolder`, Swift `PresetLibrary
  .consolidatedSamplesFolderName`, Windows `storage::
  ConsolidatedSamplesFolderName` — same sanitize rule in all three). Copies
  are named like the WAVEFORM shows: displayFileName (the user's rename) ||
  sourceFileName || the file's stem (under `User/Generated`: minus our
  `yyyyMMdd-HHmmss ` / ` -N`, `MaterializedSampleStem`) || pad name, the
  file's format kept; deduped on the hash; a name taken by OTHER audio -> `-1`,
  `-2`..., unless the file there is STALE (nothing points at it: replaced);
  clashes compare case-insensitively (`SamePathIgnoringCase`). The folder
  is the document's: files it no longer references are REMOVED. Every
  listing (Browser, save dialog) hides folders ending `.samples`
  (`isConsolidatedSamplesFolderName`); trash / delete of the document
  offers / takes its `.samples` folder too.
- MENU EXPORT (Export current preset / Export all presets, all platforms):
  each preset goes out with its samples in `<export folder>/<name>.samples`
  (`DocumentHost::ExportPresetJSON`, hook `exportPresetSize`, Swift
  `hostedExportDrumsPreset`): consolidates a COPY, the live document / the
  library file keep their refs. iOS stages file + folder in a temp dir and
  exports both (`DocumentExportPicker.companionURLs`). Menu IMPORT on mac /
  iPad is still Simple's (`.json` only, no `.samples`): broken for Drums,
  not done yet (Windows imports `.oxd` + its `.samples`).
- MERGE RULE (`PanelAudioBackingLocked`, a NEW sampleID from the panel):
  same hash + a file -> keep; panel `sample_path` readable and not the
  layer's -> that file (a load / a take); had audio + same sourceFileName
  -> EDIT (unbacked); else IMPORT -> Imported now.

## FLAC — the factory / pack sample format (`DrumsCore/FlacFile.hpp`)

FACTORY = WAV AGAIN (2026-12-09, user decision): it was FLAC 2026-12-04..08
(2043 files, 124 MB vs 288 MB WAV) but a FLAC load costs ~3x a WAV's (all
on the main thread: Demo 01 ~200 ms on an M4). Converted back with
`flac::ToWav` (the exact bytes the plug-in built in memory, so every
`sample_hash` stayed valid) and the documents' `sample_path` `.flac` ->
`.wav` (3758 refs, 303 documents). Generic compression of the WAV factory
tops out ~190 MB (xz -9e; zstd 214, lzfse 223). The fallback (SAMPLE
FILES, LOAD) keeps refs alive across a WAV <-> FLAC conversion.

- READ: `ReadSampleFile` sniffs the CONTENT (`fLaC`): a FLAC becomes the
  usual in-memory WAV blob (`flac::ToWav`), PCM at the stream's own depth =
  the source WAV's samples bit for bit (a plain 44-byte-header WAV comes
  back byte-identical, so its `sample_hash` is unchanged). Measured: ~3x a
  WAV's CPU per load (FLAC decode), 50 factory hits ~40 ms; factory ~57% of
  the WAV size. The mac / iPad Browser preview reads FLAC through
  AVFoundation (`SampleLibrary`), pad loads through the engine.
- FLOAT WAVs (user decision 2026-12-07, reverses 2026-10-06's "stays a
  WAV"): NO WAV in the factory. FLAC holds integer PCM only, so
  `folder_to_flac.py` writes a 32-bit float WAV as 16-bit when every
  sample is exactly a 16-bit value, else 24-bit (exact when they are
  24-bit values, else ROUNDED to the nearest step, <= 0.5 LSB, ~-144 dBFS:
  accepted); FLAC bit-checked against that integer WAV, the rounding
  against the float; the layers' `sample_hash` follow. Done 2026-12-07 on
  the last 55 (10 exact 16-bit, 10 exact 24-bit, 35 rounded).
- TOOLING vs FLAC: the factory check (`convert_to_factory.py`
  `sample_hasher`, so `check_factory.py`, `--repair`, the duplicates list)
  hashes `.flac` DECODED through `flac_tool` (no compiler there = warning,
  audio unchecked). STILL ON FILE BYTES / WAV values: `prepare_pack.py`,
  `promote.py` (a User WAV no longer matches a factory FLAC: it would be
  refused / copied), `simple_to_pads.py` (its re-run finds its samples by
  WAV hash), `convert_to_factory.py`'s "other audio" / duplicates-fix byte
  compares.
- OXO SIMPLE still carries its own copy of the removed OXA decoder
  (`OxaCore/`, `sample_oxa` / `sample_protected`): Drums no longer writes
  those keys. Its cleanup is Simple's business (ask first).

## Engine facts

- 128 STEPS (branch `pattern_128`, 2026-12; was 64): ONE constant per
  side — `oxo::engine::kStepCount` (StepsEngineCore/EngineTypes.hpp),
  Swift `DrumsStore.stepCount`, Windows `DL::kStepCount`, ALS import
  `STEPS`; everything else derives from them (sequencer zoom range,
  clamps, clone / move / double, live REC length). Memory: `TrackConfig`
  16.1 KB, `ConfigSnapshot` 258 KB (64 steps: 184; 16 CC lanes: 234),
  `PadSequencer` 1.9 MB (7 snapshots), a preset's patterns ~15 MB (28
  lanes x 128 ints per pad),
  kept down by `kStepChordNoteLimit` 1 (OXO DRUMS: per-step chords were
  never filled past note 0; the pad chord = `outputChordIntervals`).
  Render CPU and every factory preset's bench hash unchanged (step walk =
  the block's steps only). Files: lanes write up to their last non-default
  step (no growth); a 64-step file loads as is; `sequencer_zoom` is in a
  FIXED unit (64 / visible steps) so a saved view keeps its width. MIDI
  import up to 8 bars (`kMidiImportMaxBars`); export cap unchanged (64
  beats). Launch grids unchanged (up to 4 bars).
- `kSlotCount` 64, slot = engine * 16 + pad (`SlotEngine` / `SlotPad` /
  `SlotIndexFor`); `kVoicesPerSlot` 4, `polyVoiceCount` 1..4.
  `EngineConfig.voiceMode` = SINGLE (pad mode).
- HOST MIDI: a pad fires when note == `slot.key` (default 36 + pad) AND
  its engine listens on the channel (`EngineConfig.engineChannel[4]`, 0 =
  omni, defaults 1..4). Voices carry the real channel, so engine B's
  note-off cannot release engine A's pad. No UI for channels yet.
- PAD path (sequencer / pad grid): `PadNoteOn(slot, vel, semitoneOffset)`
  / `PadNoteOff` / `SetPadControlModulation` /
  `ApplyPadControlTargetMasks` — by SLOT INDEX, no MIDI (64 pads do not
  fit 16 channels); voices tagged `kPadChannel` (-3), host offs / CC
  120 / 123 never touch them. The pad path passes `key + offset` (the PITCH
  lane, `kPadPitchLaneCenterNote` 60); SINGLE turns it into PLAYED note
  `60 + offset` (`PlayedNoteForVoice`), tuned against `rootKey` like MULTI
  (ROOT 60 = original pitch, a 2048 wavetable at ROOT 17 sounds at C) and
  fed to KEY > LPF (pivot 58). A host note == key plays 60. Transport stop =
  `KillAllNotes`; `SetSequencerEnabled(false)` = plain pad sampler.
- Sequencer CC decoding: controller `code` 0..127, `code | 0x40` =
  128..200, then `DecodeControlModulationWireValue`. `OxoDrumsVst3Engine`
  has NO channel control-target mask wiring: the pad sweep lives in
  `DrumsPlayEngine`, a channel sweep would wipe every lane modulation.
- ONE-SHOT: `SlotConfig.oneShot` (`one_shot`, config field 78): the amp
  ADSR starts flat, sustain / release ignored, the hit plays to its END,
  unless the head loop is usable (then a 20 ms fade,
  `kOneShotLoopReleaseSeconds`). UI: tap the ENV group title.
- EQ LFO: free-running sine on BAND 3's frequency (`eqLfoSpeed` /
  `eqLfoDepth`, slot `eq.lfo_speed` / `lfo_depth`, config fields 79 / 80,
  depth 100 = +-2 octaves), inside `StereoEq`, zero cost at depth 0.
  Readback `EqLfoOctaves(slot)` -> kernel atomic -> `hostedEqLfoOctaves`
  for the graph. Theme keys `eq.lfo_knob_body` / `eq.lfo_knob_dial`.
  SPEED = `EqLfoSpeedKnobToHz` (exp 0.025..25 Hz, its own law). Windows:
  SPEED / DEPTH in band 3's column since marker win2 (`OxoWinEq.h` =
  Oxo Simple's + the EQ `title` and LOW CUT below — copy across, never
  fork further).
- EQ LOW CUT: 36 dB/oct Butterworth highpass BEFORE the bands (3 RBJ
  highpass sections, `kEqLowCutStageQ`), own ON (gated by the EQ's ON) +
  one frequency 20 Hz..20 kHz (default 30). Slot `eqLowCutOn` /
  `eqLowCutFreqDeciHz` (config fields 81 / 82, the panel's 80 / 81), JSON
  `eq.low_cut {on, freq_hz}` (missing = OFF at 30 Hz), `EqConfig.lowCut*`
  for the track EQ (pattern command `SetEngineEqLowCut on freq`). OFF
  glides the cutoff down to `kEqLowCutRestHz` 5 Hz then stops running (no
  click, bit-transparent at rest). UI: the band strip's LEFT column = power
  + `freq.` knob under "low cut" (`EqKnobID.lowCut` band -2 / winui
  `kLowCutKnob`), its own thin curve, readout "LOW CUT  f  36 dB/oct";
  Reset turns it OFF. GRAPH HANDLE "1" (the bands are 2..5): at its
  frequency on the output gain's line, drag = frequency only (switches it
  + the EQ ON), double-click = ON / OFF, no wheel / Q (mac `lowCutNode` -1
  in `EqView.graphNodes`, winui `kLowCutKnob` in HandlePoint /
  NearestBand). NOT yet in Oxo Simple's copy (2026-10-10). Curve maths: `EqBiquad.highpass` = `SetHighpass`.
  Ported to Oxo Simple (2026-10): same JSON, same files.
- EQ COPY / PASTE (top bar, left of undo; Oxo Simple has the same): the
  whole EQ incl. ON and the LFO, `{"format": "oxo_eq", "version": 1, "eq":
  <slot eq object>}`. mac / iPad = system pasteboard `com.oxo.music.eq`
  (`EqClipboard`, `EqView.swift`; Paste lit via `changeCount` in
  `pollEqAnalyzer`, no read = no iOS paste prompt). Windows = ONE file
  shared by both plugins, `%APPDATA%\Oxo Music\Clipboard\eq.json`
  (`storage::EqClipboardPath`, winui `EncodeEqClipboard` /
  `DecodeEqClipboard`). Paste = one EQ undo step.
- CONFIG BUFFER: the panel's buffer is 84 ints (82 slot fields: Swift
  `EngineConfigBuffer`, Windows `EncodePanelConfigBuffer`); its fields from
  77 map to the engine's +1 (`DocumentHost::EngineFieldFor`: 77 = the
  pad-owned choke). `kConfigSlotFieldCount` 83. Header fields: engine
  channels 2..5, mute 6..9, solo 10..13, level 14..17, output 18..21,
  TRACK EQ 22..109 (`kConfigEngineEqField`, 22 per engine: on, gain, lfo
  speed, depth, 4 x band, low cut on / freq), KIT FX 110..421
  (`kConfigEngineFxField`, 78 per engine: 16 x 3 sends, 3 x 10 params)
  (`kConfigHeaderCount` 422).
  The full buffer is C++-only (`BuildConfigBuffer`).
- TRACK EQ (`EngineConfig::engineEq`, `EqConfig`): one `StereoEq` per
  engine on the sum of its TRACK-routed pads (after their slot effects and
  the engine level), added to the engine's bus; OUT n pads skip it. At
  rest (OFF, fade drained, not tapped) the pads go straight to the bus =
  bit-transparent. `SetAnalyzerTrack(e)` moves the analyzer tap onto it
  (kernel `setAnalyzerTrack`, pattern command `SetEqAnalyzerTrack`, the
  bridges re-state it on change and once per editor open), and
  `eqLfoOctaves` follows. Edits: `SetEngineEq` (on, gain, lfo) /
  `SetEngineEqBand` (band, on, freq, gain, Q), one coalesce key per engine,
  a multi-part change in an EditGroup; `HistoryEntry.engineEq` (all
  engines, always captured); summary `engines[].eq`.
- SEND EFFECTS (branch `exp/fx`, 2026-11; `EngineCore/SendEffects.hpp`,
  params `SamplerTypes.hpp` `KitFxConfig` / `kFxParamSpecs` — MIRRORED by
  index in Swift `DrumsFx` (`Shared/DrumsSendEffects.swift`) and Windows
  `winui::FxParamName` / `FxValueLabel` (`OxoWinDrumsMixer.h`)): one bank
  per KIT (= engine, so 12 FX). A = REVERB, TYPE (`kReverbTypePlate` /
  `kReverbTypeSpring`, the chip flips it; `KitFx::TickReverb` crossfades
  10 ms, the one fading in starts cleared, the one at rest does not run):
  PLATE (Dattorro 1997: pre-delay 0..250 ms, 80 Hz input low cut, SIZE
  x0.4..1.6 of the paper's lengths, glided; DECAY = RT60 0.2..20 s, 2 s at
  50; DAMP; WIDTH = mid / side) or SPRING (`fx::SpringReverb`, Valimaki /
  Parker / Abel JAES 2010 + Parker EURASIP 2011: 2 springs (L / R, the
  second x1.13) of `kLowSections` 100 interpolated stretched all-passes,
  a1 0.62, Fc 4300 Hz, K = fs' / 2Fc, in a loop with a cubic-read line
  (round trip Td minus the cascade's DC delay, random modulation 0.3 ms,
  one pre-echo tap, normalized so |loop gain| = g_lf), output = the line's
  middle; that loop runs at fs / D, D = floor(fs / 3.4 Fc) (8th-order
  Butterworth before / after); + the shared full-band chirp loop (32
  first-order all-passes at the host rate, level 0.1). SIZE = Td 28..112
  ms (56 at 50), DECAY = the plate's RT60 law, DAMP = a one-pole in both
  loops 20 kHz..300 Hz + the high chirps' level, WIDTH mid / side; level
  matched to the plate on band-limited input; ~0.5 % of a core per bank
  at 48 kHz (x3 the plate)), B = PING-PONG (mono in -> left, left -> right,
  right -> left x FB;
  SYNC divisions `kDelayDivisionBeats` 1/64..1 bar or 1..2000 ms, max 4 s,
  45 ms tape glide; FEEDBACK x0.98; TONE one-pole, 50 flat; WIDTH mid /
  side; FEEDBACK EQ `KitFxConfig::delayEq` = a track EQ (`StereoEq`, 4
  bands + low cut + gain + LFO) after TONE on both echoes, so every repeat
  passes it; while it runs the echoes are `SoftLimit`ed (asymptote 2 =
  +6 dBFS: a boost over unity self-oscillates bounded); off = the plain
  loop bit for bit), C = PHASER (STAGES 1..6 notches = 2
  first-order all-passes each, FREQ centre 1271 Hz +-3.3 oct, FEEDBACK
  +-0.99, SPREAD spaces the stages over 2 oct, triangle LFO in octaves at
  RATE, DEPTH; coefficients every 8 samples). Every FX has LEVEL 0..100 (key `level`,
  `FxLevelGain`: 0..`kFxLevelUnity` 80 linear to unity, 80..100 = +0..12
  dB, default 80; readout in dB), MUTE (`kFxParamMute` 10, key `mute`,
  the red chip over LEVEL in `mute_active`: return silent through the same
  gain glide, LEVEL kept, cross sends NOT muted) and a send into
  the two others (`kFxParamSendTo + target`, loops allowed, inputs clamped
  +-8). Per-pad SENDS 0..100 (linear) by KIT POSITION (a pad load / paste
  keeps them), taken post level / pan whatever the pad's output; a sending
  pad takes the scratch path (even on an unpulled bus). Returns join the
  TRACK sum BEFORE the track EQ (its scratch when it runs, else the
  track's output bus). `KitFx::Process` runs the three PER SAMPLE (a later
  FX hears an earlier one's current sample, an earlier one the previous):
  block-size independent. SLEEP: fed silence + output < -120 dBFS for its
  hold (reverb 0.75 s, delay time + 0.3 s) = not run (nothing cleared: the
  state is that quiet); `HardStop` clears. Sends at 0 = no bus,
  bit-transparent (`SendEffectsWithoutSendsAreBitTransparent`). Tempo from
  `DrumsPlayEngine::Process` (`SetTempo`). CPU: ~0.3 % of one core per
  bank with all three running (M-series, -O2). Edits: `SetPadSend pad fx
  value` / `SetKitFx fx param value` (coalesced; several pads = an
  EditGroup) / `SetDelayEq` / `SetDelayEqBand` / `SetDelayEqLowCut` (the
  track EQ's args, one coalesce key per engine), `HistoryEntry.kitFx` (all
  engines, always captured, delay EQ included), summary `engines[].fx
  {sends[16][3], params[3][10], eq}`; document: the delay EQ = `fx.delay.eq`
  (the track EQ's object, written once not fresh); config buffer: after
  each kit's params, `kConfigEngineEqFieldCount` fields (`DecodeEqFields`).
  Analyzer: `SetEqAnalyzerTrack` flag 2 = kit `engine`'s delay EQ (kernel /
  `SamplerEngine::SetAnalyzerTrack` target `kEngineCount + e`; the delay
  writes the tap per sample, before / after its EQ; `TrackEqLfoOctaves`
  reads that EQ's LFO). Tests: EngineCoreTests `SendEffectsTests.cpp`,
  DrumsCoreTests `KitFxRoundTripsAndReachesTheConfig`.
- ROUND-ROBIN LAYERS: up to `kMaxSampleLayers` 8 buffers per pad, ONE set
  of settings, every trigger plays the NEXT (`NextLayerAfter` = the
  selector seam). Layer 0 = the slot's own fields, 1.. = `sampleLayers`
  (JSON `sample_layers`, omitted when empty). ONE trim for the set,
  clamped per layer AT PLAY TIME (`LayerClampedConfig`), never rewritten.
  Kernel mailbox per (slot, layer); `DocumentHost::LoadPadAudio` publishes
  all 8 boxes. The VISIBLE layer (session state, 0 after a load) is what
  the panel shows and `-` removes; picking one makes it the next trigger.
  Loading ONE sample (`DocumentHost::LoadPadSample`) always clears any
  existing layers first (visible layer 0); the only way to create layers
  is dropping several files at once on a pad or the waveform (no Option /
  Alt-drop append). Layer edits coalesce per slot (a multi-file drop = ONE
  undo step). UI: `n/N ▾` + `−` on the wave strip (2+ layers).
- CHOKE GROUPS: `chokeGroup` 0..16 (config field 77), scoped to the pad's
  ENGINE; a starting pad hands the group's voices to the 5 ms steal fade.
- MUTE / SOLO (2026-11-21): engine level (`EngineAudible`: any engine
  solo -> only soloed engines) checked first, then the pad's own, SCOPED
  TO ITS ENGINE (Geist's rule). They gate the AUDIO, not the notes: a muted
  pad still starts / plays its voices (no pad light, chokes nothing); the
  render (`AudibleSlots` once per call) fades its sum post slot effects,
  pre bus / sends (`kMuteFadeSeconds` 5 ms, `mMuteFade`; fully muted =
  not summed, its effects keep running and sleep normally). A muted or
  fading slot takes the scratch path; audible = the old path, bit-identical
  (factory bench hashes checked). NO TRACK SOLO in the UI (4 tracks: mute
  the others): `EngineDoc.solo` stays in the engine / config, but
  `SanitizePreset` folds a stored / imported one into the others' mutes and
  `SanitizeEngine` clears it.
- ENGINE LEVEL / OUTPUT (the MIXER's routing, no real track bus — gain
  only, so routing == summing): a pad's slot `output` 0 = TRACK (the UI
  says TRACK, the code `kOutputMaster`): it takes `EngineConfig.
  engineLevelDb[e]` (at note-on and per block) and leaves on `engineOutput
  [e]` (EngineDoc `output`, 0 MASTER / 1..7 OUT n). A pad on OUT n skips the
  track level; the track's mute / solo still gate it. `SamplerEngine::
  PadLevelGain` / `PadOutputBus`. Bypass Individual Outs = all to MASTER.
- SLOT MASKS: `oxo::sampler::SlotMask` (2 x uint64, `Of` / `OfEngine` /
  `All` / `Word(w)`): held / activity masks, every "which pads' audio
  changed" result; hook `slotActivityMask(word)`.
- LIVE STEP RECORD (kernel `setLiveStepRecord`): a host note / pad press is
  snapped to the engine's grid (`PadSequencer::QuantizeBeat`), held on the
  render thread until the boundary (no double trigger), queued as a
  `RecordedHit`; the editor poll drains it into `SetStep gate 1` of the
  CURRENT pattern (history, coalesced) as `SetNote` (command appended
  LAST, Swift `.setNote`). NOTE-OFFS too (`RecordingNotes`, heap box, per
  slot): a held take GROWS (a `RecordedHit.length` update each time the
  rounded length moves, from `flushRecordedHits`), the host / pad release
  sets the final length = nearest step (1..128); stop / REC off keep the
  last. `SetNote` = the overlap rule in C++ (`DocumentHost::SetNote`):
  clamp to the row's last step, an earlier note covering the step ends
  there, the starts it covers go.
- NOTE LENGTH (branch `exp/length`, 2026-10): the GATE cell = the note's
  length in steps (no new lane; old 1s = 1-step notes). Sounds (N - 1)
  steps + LENGTH% of the last (steps core `TrackGenerator`, `gateSteps[]`
  carries N); HOLD / LEGATO still win. Bounded by the row's gate last step
  (`NoteSoundingLength`: a longer stored length is kept, never heard past
  it, drawn faded). The steps core is monophonic per pad: the next note
  cuts a long one. Shift / Double / Halve copy lengths as is (no clamp:
  playback + drawing clamp). Editors: mac + Windows (`OxoWinDrumsSequencer.h`
  gate tools, model twins `drumsmodel::GateNote` / `NoteAt` / `PlaceNotes`
  in `OxoWinDrumsModel.h`); iPad toggle-paint untouched. RESIZE = NO
  MODIFIER on both platforms (Live's, 2026-10): see GATE GRID MOUSE TOOLS;
  Ctrl / Alt over an edge = the lane value / copy like the body; the editor's
  onIdle polls Shift / Ctrl / Alt (`GetAsyncKeyState`,
  `gateModifierBits_`) -> `DrumsSequencerPanel::ModifiersChanged` so the
  cursor follows a key without a mouse move.
- PAD PLAY MODE (`DrumsCore/PadPlayMode.hpp`, Swift `DrumsPadPlayMode`,
  pads bar chip; SESSION state, OFF at editor open, pushed every poll by
  hook `setPadPlayMode` -> kernel `setPadPlayMode`): OFF / CHROMATIC (a
  SLICES mode was tried and DROPPED 2026-10: the POSITION lane is the
  better slicer). ON = a HOST key on the selected pad's track channel (MIDI
  IN capture remaps any channel there) plays the SELECTED pad through the
  PAD path, MONO (newest key wins, ends the previous; taken keys' offs
  swallowed, `mPadPlayKeys`; mode OFF under a held key = released):
  `PadNoteOn(slot, vel, note - 60)` clamped +-48. Pad-grid presses
  unchanged. REC: `RecordedHit.playMode / playValue` -> `SetNote`'s 5th
  arg `OxoDrumsPlayedNote(mode, value)` -> `DocumentHost::
  RecordPlayedNote` -> `oxo::drums::RecordPlayedNote`: PITCH alone within
  +-12, beyond OCTAVE = whole octaves toward zero + PITCH the rest (73 =
  +1/+1, 84 = +2/0, 47 = -1/-1). `WriteRecordedLaneValue`: an unused lane
  stays untouched by a default value, a lane SHORTER than the gate row is
  stretched to it first (cells repeated), the value lands on the gate
  cell. Windows (marker win3): `UiState.padPlayMode`, the chip in
  `OxoWinDrumsPads.h` (`DL::Pads::kPlayModeChip` / `kTriggerChip`), the
  poll pushes it. Closing the editor leaves the kernel's mode as it was
  (headless keeps playing chromatically); a reopen shows and pushes OFF.
- MIDI IN CAPTURE (user pref `midi_in_capture`, missing = ON): the bridge
  pushes the SELECTED engine's channel as the capture remap
  (`setMidiInCaptureChannel`), so any keyboard channel plays / records it.

## Architecture (engine <-> editors)

- KERNEL `OxoDrumsAudioUnit/DSP/OxoDrumsAudioUnitDSPKernel.hpp` (Simple's,
  renamed) owns a heap `DrumsPlayEngine *mPlay`; `mEngine` is a reference
  to its sampler, so Simple's mailbox / MIDI-learn / capture / audition
  paths are untouched. The VST3 engine SEGMENTS the host buffer at MIDI
  offsets (host note at N applied before the sequencer's note at N: HOST
  WINS). PAD SEQUENCER MAILBOX = one `PatternBox` (~230 KB snapshot +
  launch flag + grid) per engine; `applyPatternSnapshot`,
  `armPatternLaunch`, `setSequencerEnabled`, `armResync`, `playheadStep(e)`.
  A PRESET load (`.oxd` / `.geist`, `FinishLoad`) = `armResyncIfPlaying`
  (the RESYNC button's resync, armed only if the transport moves when the
  render thread sees it; kit / track / pad keep the phase).
  `uiSlot` (`setUiSlot`, kept by `SyncUiSlot`) points everything Simple
  hard-wired to slot 0 at the SELECTED pad (playheads, analyzer, capture,
  MIDI-learned CCs).
- iOS KERNEL SIZE RULE: Swift copies the kernel by VALUE onto 512 KB
  stacks — every large member must be a heap box (`new`). It is ~11 KB;
  check `sizeof` after adding kernel state (AUM crashed at 468 KB).
- DOCUMENT OF RECORD = `DocumentHost` (`OxoDrumsDocumentHost.hpp`,
  mutex-guarded): a `PresetDoc` + the live 64-pad config rebuilt from it.
  `Load(bytes, presetFolder, undoable)`: preset = everything, kit = the
  SELECTED engine's kit, pad = the SELECTED pad (keeps key / channel /
  choke), track = see Document. `ApplyToKernel` = audio (samples BEFORE
  config: mailbox order) -> config -> snapshots + sequencer flag. HOST
  CHUNK = `'OXDR'` + the `.oxd` JSON + editor size tail, decoded headlessly
  in C++ (`LoadHostState`); PRESERVE MODE: an undecodable chunk is echoed
  verbatim until a document loads.
- `OxoDrumsDocumentEngine` (`OxoDrumsDocumentEngine.hpp`, global namespace
  for Swift interop) = everything the editors call that is not VST3:
  DocumentHost, `PatternEdit`, history, host chunk, revision counters, the
  Simple-panel blob protocol + `Panel*` slot mapping. State in ONE
  `shared_ptr<State>` (copyable, Swift owns one); methods speak primitives
  + byte pointers (size() fills a cache, copy() hands it out).
  `OxoDrumsVst3Engine : OxoDrumsDocumentEngine`; the VST3 hooks
  (`OxoVst3Bridge.h`, `MakeEngineHooks`) are one-liners into it. The iPad
  AU (`OxoDrumsAudioUnitAudioUnit.swift`) calls it directly.
- `DrumsEngineBridge` (Swift) owns `SampleStore` + `DrumsStore`, installs
  every `hosted*` seam, 30 Hz poll, capture, blob provider — over
  `protocol DrumsEngineInterface` (VST3: `OxoVst3DrumsEngine` hook
  adapter in `OxoVst3EditorBridge.swift`; AU: conforms directly).
- PANEL BRIDGE: the Simple panel's "slot 0" IS the selected pad everywhere
  (`PanelSlot`). `presetBlobSize` / `copyPresetBlob` hand the pad out as a
  one-slot Simple preset (`SimplePresetJSON`: the VISIBLE layer, its
  length, the trim clamped into it); `pushPresetBlob` / the getState blob
  provider merge it back (`MergeSimplePreset`: key / channel / choke and
  the layer set preserved). `applyConfig` = `PatchSelectedPadConfig`.
  SELECTION FLOW: `pushPresetBlobNow` (edits into the OLD pad) ->
  `setSelectedPad` -> `adoptEngineDocumentChanges` (summary + restore on a
  generation bump).
- RULE U5: the panel's live knob patches exist only in the kernel's buffer
  until `pushPresetBlobNow`; any engine edit that rebuilds the config
  (mute / solo, choke, clear, load, level...) would revert them — the
  bridge (and the Windows editor, `PushPresetBlobNow()`) pushes the panel
  blob BEFORE every such call.
- `DrumsStore` (Swift): a cheap SUMMARY of the document (names, selection,
  per pad has_sample / choke / key / layers / missing...) + view state;
  every edit is a `hosted*` hook, re-read after each and on
  `documentRevision`. The current pattern = `DrumsPatternModel`, edited
  optimistically then pushed through ONE hook `patternEdit(engine,
  command, a..e)`: Swift `DrumsPatternCommand` MIRRORS
  `OxoDrumsPatternCommand` (same order / args) — APPEND new commands LAST
  on both sides. Returns bit 0 changed, bit 1 new history step.
- HISTORY — two stacks, ONE timeline: the Simple panel's snapshot stack
  (reset on every pad selection) + `DocumentHost` history (`HistoryEntry`:
  touched patterns of one engine + sequencer fields + optionally a kit /
  an engine / a pad / the WHOLE preset). Pushed by `PatternEdit` (SetStep /
  SetSwing coalesce 0.6 s), file loads, clear, sample loads; a gate-grid
  gesture is ONE step (`EditGroup` begin / flush / end: SetStep defers the
  snapshot push to the flush). Only reset = the headless host restore.
  Depth 50, 64 MB audio budget. `DrumsStore.undoMarkers` (`.panel` /
  `.engine`) order the two; engine depth growth = a new marker (hook
  `historyUndoDepth`). Windows: `undoMarkers_` / `redoMarkers_`, same model.
- Automation: one host parameter per PAD x learnable element (~30 x 64),
  "A1 LPF", one UNIT per pad; ids `kElementParamBase + slot * 64 +
  element`; 2080 hidden MIDI proxies as in Simple.
- MIDI LEARN of the selected pad's SEND FX A / B / C (2026-12): elements
  `kMidiMapSendA..C` ("send_a".., appended LAST), KIT fields
  (`engineFx[e].sends[pad][fx]`) written through
  `WriteConfigFieldForMidiMapElement` (slot accessors read 0 / write
  nothing). Hotspots = the selected pad's mixer row send knobs (mac / iPad
  `DrumsMixerRow`, Windows `mixerLearnOverlay_` placed by
  `RefreshMIDILearnViews`). Host parameters too ("A1 SEND FX A").
  `ReassertRecentCCs` targets `uiSlot` (was: every pad on the CC's channel
  = all 64 in Drums).
- KERNEL EDITS -> DOCUMENT (2026-12): every value the kernel writes itself
  (mapped CC, automation, their re-asserts) also lands in a latest-value
  table (`drainElementEdits`, never drops, unlike the change mailbox);
  `OxoDrumsDocumentEngine::SyncKernelEdits` writes it into the document
  (`DocumentHost::ApplyKernelElementEdits`, no undo step / config push;
  doc-side fields `DrumsCore/MidiMapDocument.hpp`, shared with Windows).
  An open panel keeps the selected pad's SLOT fields (U5) except when it
  reloads (`PresetBlobSize`). Runs at: the editors' CC drain (the -1 of
  `PanelPopMidiCCChangeEvent`), `SaveHostState`, the VST3 controller's
  100 ms `Timer` (editor closed). VST3 parameter mirror
  (`SetParameterSinks`): kernel slot moves + any send change = silent
  syncs; a mixer SEND knob (`PatternEdit SetPadSend`) = a host EDIT; the
  editors' `reportParameterEdits` skip the sends. iPad AU: no element
  parameters, the document sync only.
- Swift C++ interop gotchas: a std::function captured by a lambda in an
  inline method the importer sees failed to LINK (missing move ctor); the
  `oxo::geist` headers are wrapped in `#pragma clang attribute push
  (availability(swift, unavailable))`.
- **INPUT CHROME** (2026-10, ported from Oxo Simple — its AGENTS "INPUT
  CHROME" holds the full design; EXPERIMENTAL, OPT-IN, desktop only): rec
  mode **5** (kernel `kInputCaptureModeChrome`, treated exactly like ON; 4 =
  RESAMPLE SYNC) = a browser tab streamed by the open-source **Oxo Bridge**
  Chrome extension (`https://github.com/chab/oxo_chrome_extension`) replaces the sidechain. Settings
  (General tab) "Enable recording from Chrome extension (experimental)",
  user preference `chrome_input_enabled` (mac `sharedDefaults`, Windows
  `preferences.json`), DEFAULT OFF: the INPUT cycle (mac … RESAMPLE SYNC →
  CHROME, Windows ON → SYNC → CHROME) never offers it, a stored 5 reads /
  pushes as OFF, and the process-wide `chromebridge::SetAllowed` (hook
  `setChromeInputAllowed`, stated at every editor open + toggle) keeps the
  server down. `OxoDrumsVST3/source/OxoChromeAudioBridge.{h,cpp}` = Simple's
  files (hello `product` "Oxo Drums"): one localhost WebSocket server
  `127.0.0.1:47390`, extension origins only, per-engine `StereoRing` drained
  in `Process` (off = one atomic load). Swift: `DrumsEngineInterface`
  `supportsChromeInput` / `chromeInputStatus` / `setChromeInputAllowed` /
  `chromeSourceTitle` (AU = the no-op defaults), status polled only in mode
  5 (meter-zone notice; 5 = disabled elsewhere → follow), a CHROME take's
  file = `<stamp> <page title>.wav`. REC mode is not in the document, so no
  headless path. Simple + Drums both in CHROME in one process = the second
  binds nothing ("port busy"): separate binaries, separate servers.

## mac UI (SwiftUI, `Shared/`)

- TOOLTIPS = ONE component per platform, reuse it: Swift `OxoTooltip.swift`
  (`.oxoTooltipHost(showsOptionalTips:)` on `DrumsCanvas`; sources `.oxoTooltip(text)` /
  `.oxoTruncationTooltip(text, size:, weight:)` = only while the one-line
  Text is cut), Windows `winui::TooltipView` (last view of the frame;
  sources call `hover(key, text, where)` / `leave(key)` / `dismiss()`).
  Same timing: first tip 0.5 s, then immediate while WARM (a tip up or
  closed < 5 s ago); click / scroll / key hides it, that source stays quiet
  until left. Every source passes `optional:` (a help hint the user may
  turn off — `OxoTooltipCenter.showsOptionalTips` / `setShowsOptional`)
  or not (shows what the UI cannot). Used by the Browser's folder / file
  names (`optional: false`). HELP TIPS (optional): every text in ONE file
  per platform, same names — `Shared/OxoHelpTips.swift` (`OxoHelpTip.x`) /
  `OxoWinHelpTips.h` (`helptips::kX`), never inline on a control; mac =
  `.oxoTooltip(OxoHelpTip.x, optional: true)` before `.oxoPlace`. Windows,
  all wired in `AttachHelpTips`: `MiniKnob::setHelpTip` (sampler minis,
  master volume), everything else = `winui::HelpTipZones` (a frame
  IMouseObserver, zones = {owner view, frame rect, text}; a zone answers
  only while its owner is the view under the pointer, so dialogs / the
  mixer keep it quiet; `reset()` BEFORE the views go). Switch = Settings > "Show help tooltips"
  (first row), preference `show_help_tooltips` (missing = ON; mac
  `SampleStore.showsHelpTooltips`, Windows `Preferences.showHelpTooltips`).
  iPad: no setting, optional tips never show. mac hover = ONE canvas-wide
  AppKit tracking area on `OxoTooltipAnchor` (never hit; sources register
  `.global` zones via `.onGeometryChange`, Browser FILES rows feed hover
  directly via `hoverExternal` — no per-source `NSViewRepresentable`;
  never switch to `onContinuousHover` on mac since AppKit surfaces hide
  SwiftUI hover).
- BROWSER FILES speed (2026-10, a 637-file folder: listing 35 ms, the
  wait was the ROWS): the FILES list is a `LazyVStack` (on macOS, pure
  SwiftUI `HStack` rows with ONE `DrumsBrowserFilesSurface` overlay + one
  `RightClickCatcher` over the viewport — zero per-row `NSViewRepresentable`
  or `Button`; see Sonoma rules below). User navigation lists OFF the main thread (Swift
  `refreshLoadDialogFilesInBackground`, Windows `RebuildBrowserFilesAsync`
  + `PollBrowserListing` in onIdle, workers joined at close): the folder
  highlight shows at once, the old rows stay inert and dim to 0.75 only
  after 150 ms (+0.2 s fade). mac INERT = the row actions check
  `browserListing` (click / menu / drag), NEVER `.allowsHitTesting` on the
  list: rows were left dead to clicks after a listing landed (2026-10-05,
  Factory Presets <-> Tracks, identical rows). The store's own refreshes stay synchronous
  (callers read the list right after). Listings carry NO folder sizes (it
  walked every sub-tree). QUIET re-list (the location on screen again: no
  dim, rows stay live so a focus click lands) on: the SAVE dialog closing
  (`closePresetDialog` / `ClosePresetBrowser`), the host back in front —
  mac `NSApplication.didBecomeActive` + our window `didBecomeKey`
  (`DrumsBrowserActivationObserver`; sandboxed plug-in processes never
  become active), iPad `NSExtensionHostDidBecomeActive`, Windows
  `GetForegroundWindow` turning to our process (polled in onIdle).

- `DrumsLayout.swift` (`DrumsL`) = every rect, canvas **1360 x 853**: top
  bar 0..50, scene bar 50..98 over the sequencer column, pads column 336
  wide, the Simple panel = Simple's 1024 x 335 canvas at 100 % at
  (336, 518) (`DrumsL.simple(rect)`). Windows `OxoWinDrumsLayout.h` is a
  hand-kept 1:1 transcript — mirror changes. Zoom menu (logo) 50..150 % of
  1360 + the themes column; iPad: the logo menu = themes only
  (`openThemeDropdown`); editor default 1360 wide, floor 680.
- EDITOR SIZE (mac VST3 / AUv2 + Windows): PER INSTANCE in the session (chunk SIZE tail, LOGICAL = design
  points, DPI-independent); the user's last width (mac defaults
  `oxo.editorWidth`, Windows `preferences.json` `oxo.editorWidth`, written
  400 ms after the resizes stop / on close) is only where a NEW instance
  starts, pinned to its session at construction. Both follow the USER's
  resizes only: our zoom menu (the zoom it asked for, 1 px host rounding
  accepted) and the host's frame dragged once the editor has settled (1 s
  after open / a scale change) AND the width changes; never a size the host
  imposes (opening, Cubase's repeats / 1-3 px trims, a scale change's
  resize). Windows HiDPI = `IPlugViewContentScaleSupport` (since the
  first Windows editor): window = design x zoom x the host's factor.
- `DrumsRootView` / `DrumsCanvas`: Simple's `OxoTopBar` re-placed
  (`leftGroupShift` -336), preset name over the Browser's FILES column;
  `OxoAppView(showsTopBar: false, showsDialogLayer: false)` +
  `SamplerDialogLayer` over the whole canvas (environment insets
  `drumsSampleZoneLeadingInset` / `TopInset` / `drumsTopBarLeftShift`).
  Audio editor + EQ fill `DrumsL.samplerZone`. AUDIO EDITOR = Simple's
  (`Shared/AudioEditorView.swift` = Simple's file + 5 access / scroll
  diffs: the bridge, `extension View`, `oxoDeviceDeltaY`, the cursor
  modifier, `extension NSImage` are internal here; `AudioEditorSpectral.swift`
  and Windows `OxoWinAudioEditor.h` VERBATIM copies): since 2026-10-12 no
  Silence, TS = P/T ("Pitch / Time"), SPECTRAL mode (Spectral) — see Simple's
  AGENTS "SPECTRAL" (preview without undo step = `previewAudioEditorBuffer`
  in SampleStore / `PreviewAudioEditorBuffer` on Windows, marker win8).
  MONO = "Convert to Mono" dialog (2026-10-14, Left / Right Channel / Mix,
  remembered as `audio_editor_mono_source`; Simple's AGENTS, marker win9).
  Spectral short files: finer grid + smaller window (2026-10-16, win10).
  Editor audio reaches the kernel IN PLACE (`isSyncingAudioEditorAudio` ->
  `inPlace` through the bridge / hooks / `PanelLoadSlotSample`; Windows
  `LoadSlotSampleIntoEngine(slot, true)`): same format = memory swapped
  under the voices / audition (`ReplaceSlotSampleAudio`), no cut.
  Simple features OFF are
  compile-time flags in `OxoSimpleFeatures.swift` (unlock overlay, wave
  CLEAR / LOAD — the EQ button sits in LOAD's place, top-bar play, layer
  `+`...): hide, don't delete.
- TOP BAR from the right: menu, Save, MIDI IN capture, REC, redo / undo /
  volume (the exit-MIDI-learn chip spans undo..REC). No Presets chip, no
  play button. Resync + SWING live on the scene bar.
- ENGINE (TRACK) TABS (`DrumsEngineTabs`): 4 groups `M [tab] level` (M =
  outlined square, `TrackRow.toggleSize` 22 beside the 28 tab, no S),
  ONE drag surface: press a tab = select, M (or Option-click) = toggle
  and PAINT across the tabs crossed; double-click = rename;
  right-click (iPad: hold 0.5 s) = Rename / Copy / Paste / Save track as /
  Initialize patterns / kit / track (`EngineInitScope`). A `.oxdtrack`
  dropped on a tab loads there.
- PADS (`DrumsPadsPanel`): press = `PadNoteOn` (velocity by height) +
  select; pads bar chips PAD PLAY MODE (`DrumsPadPlayModeChip`: click =
  OFF <-> CHROMATIC; keyboard glyph, lit = `button_lit_*` like MIDI IN
  capture),
  then TRIGGER SAMPLE (pref `oxo.padTriggerOnPress`, off = select only); right-click menu (Initialize pad / kit, Rename, Choke,
  Copy pad / Paste pad | Copy pad w/ events / Paste pad w/ events, Save
  pad / kit as, Show in Finder, then a divider + STOP PLAYING = `SamplerEngine::
  StopPad`: every voice of the pad, whoever started it, to the choke fade —
  the only way to cut a long one-shot with the transport stopped; hook
  `padStop`, kernel `queuePadStop`); see CLIPBOARDS below. PAD DRAG (mac) = ONE SYSTEM DRAG from 3 pt
  (`DrumsPadDragSession`, a lazily written `<tmp>/OxoDrumsPadDrag/<pad
  name>.oxdpad`): own window over a pad = swap, Option = copy; Finder /
  Simple / another instance get the file. The sound moves (name, slot,
  audio, choke); key / channel stay with the place. iPad: in-view drag,
  swap only.
- SEQUENCER (`DrumsSequencerView.swift`): ruler, 16 gate rows (Pad 16 top)
  with name / M / S, the lane (3-column dropdown, used lanes get an accent
  dot), PATTERN row (code `tools*`, 2026-12: the 4 page chips are GONE,
  the ruler's zoom replaced them; left group on the PATTERNS chip unit
  `toolUnits(first, count)`: resolution 0-1, direction 2-3, Last A 5-6 /
  Last P 7-8 / Last L 9-10 = the next cell click sets the last step for
  every lane of every pad / every lane of the clicked pad / this lane,
  CHORD 12-14; right group x2 (then the ruler's FIT) / /2 / shift),
  PATTERNS row (16, Copy / Swap arm a tool on the next
  pattern chip, Clear confirm, length). Lane multi-click: double = step to
  default, triple = `ResetLane`. Lane press on a SELECTED note's step (the
  selected pad's) = every selected note, RELATIVE (vertical only, one undo
  step; toggle = all the next state; POSITION = the selected pad's notes;
  mac, iPad, Windows). Last-step marker = theme `seq_last_step`.
  - HOVER: the row under the pointer (name through grid) gets the selected
    row's wash at 0.3 opacity (`DrumsRowWash`, `DrumsStore.hoveredPad`;
    mac = an AppKit tracking view over `rowsBand`, never hit; Windows
    `hoverRow_`). No iPad.
  - CLIPBOARDS (pads + sequencer; mac + Windows + iPad long press). UI WORD = "EVENTS" = EVERY lane of one pad in one pattern (gate,
    velocity, length, pitch, octave, probability, hold, the 12 mod lanes,
    last steps, smooth). Menus: pad = Copy pad / Paste pad | Copy pad w/
    events / Paste pad w/ events; sequencer row NAME = Copy events / Paste
    events (selects the pad); PATTERNS chip = Copy / Paste / Clear pattern
    (no switch). Code = `OxoDrumsSequencerClipboard`
    (`OxoDrumsClipboardPattern` / `...PadEvents` / `...PadWithEvents`) =
    Swift `DrumsSequencerClipboard` (`.pattern` / `.padEvents` /
    `.padWithEvents`), hooks `sequencerClipboardSize` /
    `pasteSequencerClipboard`, `DocumentEngine::PasteSequencerClipboard`.
    EVENTS PAYLOAD (`DrumsDocument.hpp` `PadEventsDoc`, ONE shape
    everywhere): `"events": [{"pattern"?: 0..15, "lanes": <one pad object
    of a pattern's pads>}]`. No `pattern` = RELATIVE (copied from the
    pattern shown, pasted into the destination's shown pattern) = ALL
    today's copies, one entry. With `pattern` = absolute, by index: a future
    "events in all patterns" = 16 such entries, no format change
    (`PadEventsPatterns` / `ApplyPadEvents` already handle both).

    | Clipboard | mac / iPad type | Windows file | Document |
    |---|---|---|---|
    | PAD | `com.oxo.music.pad` (= Simple's Copy Preset) | `Clipboard/pad.oxdpad` (+ Simple's `slot.oxs`, newest wins) | `oxo_drums_pad` `{name, slot, sends}` (+ `events`) |
    | EVENTS | `com.oxo.music.oxodrums.padevents` | `Clipboard/pad_events.json` | `oxo_drums_pad_events` `{events}` |
    | PATTERN | `com.oxo.music.oxodrums.pattern` | `Clipboard/pattern.json` | `oxo_drums_pattern` |

    MIXER SENDS travel with a pad COPY (2026-11-21): the clipboard pad
    document (Copy pad, Copy pad w/ events, the pad drag file) carries
    `sends` = its `[a, b, c]` row of the kit's `fx.sends`
    (`AddPadSends` / `PadDocumentSends`); a paste with `sends` writes the
    place's row, same undo step; Option-drag copy (`CopyPad`) too. Pad
    FILES (Save pad as) have no `sends`: a pad file load / a Simple paste
    keeps the place's sends. Swap leaves the sends in place.
    Copy pad = PAD (no events). Copy pad w/ events = PAD + `events` AND
    EVENTS (mac: one pasteboard item, both types). Copy events = EVENTS.
    Paste pad = PAD only, `events` ignored (`DocumentHost::Load` default).
    Paste pad w/ events = PAD WITH `events` (`Load(..., padEvents)` via the
    `...PadWithEvents` paste; else kWrongKind) into the SELECTED pad, events
    into its track's current pattern, ONE undo step, pending switch dropped;
    enabled: mac both types present (any other copy replaces the whole
    pasteboard), Windows `storage::PadClipboardHasEvents`. Paste events =
    EVENTS, one undo step, snapshot pushed / pending re-armed. Pattern paste
    keeps the pattern's name. The sequencer documents never load as
    documents (`DocumentKindOf` = unknown); Simple ignores `events`.
    (History: until 2026-10-10 "Copy pad with sequences" carried all 16
    patterns pasted by index — confusing when the two tracks showed
    different patterns; then "pad sequence" was renamed "events".)
  - MIDI FILE IMPORT (2026-10, `DrumsCore/MidiImport.hpp`, tests
    `MidiImportTests.cpp` + Live fixtures `live_clip*.mid`): a Standard MIDI
    File REPLACES one pattern (full reset, name kept), one undo step. Rules
    (agreed with the user): tracks / channels merged, ticks only; NOTE ->
    PAD through 16-note windows starting at a C laid onto 36.. (pad
    `slot.key`), most HITS wins, tie = offset 0 if among the best else the
    higher C (Live clip on 60..75 -> 60 = pad 1); GRID 1/16, else 1/16T /
    1/32 when they fit clearly more note-ons (tolerance 5% of a 1/16: swung
    16ths must stay 1/16); nearest step, remainder -> SHIFT (|x| < 3 = 0),
    rounding onto the loop end wraps to step 1; velocity -> VELOCITY, length
    -> gate note length (cut by the pad's next note); same pad + step = the
    louder hit (NO repeats); bars = those holding note-ons (no clip length
    in SMF), max 8 whole bars within 128 steps, first time signature. Route
    = the paste path with `OxoDrumsClipboardMidiFile` (3, Swift
    `.midiFile`), returns `OxoDrumsMidiImportResult` (status byte + notes
    left out << 8; alert when > 0). UI: PATTERNS chip menu "Import MIDI
    file..." (mac NSOpenPanel, Windows CNewFileSelector; no iPad menu) and a
    `.mid` / `.midi` / `.smf` DROP on the sequencer plate (not the mixer):
    over a PATTERNS chip = that pattern, else the pattern shown, the chip
    ringed meanwhile (`dropTargetPattern`). mac also takes a PROMISED MIDI
    file (Logic region: `NSFilePromiseReceiver.fileTypes` conforms to
    `.midi`; read from scratch, not kept). MIDI never lands as a sample
    (UTType.midi conforms to audio: excluded from `droppedAudioURLs`).
    Live's own clip drag carries no MIDI file (Live-internal pasteboard;
    a clip dropped on the desktop first works).
  - MIDI FILE EXPORT (2026-10, `DrumsCore/MidiExport.hpp`, tests
    `MidiExportTests.cpp`): a pattern = WHAT YOU HEAR, generated by the
    steps core itself (`BuildPatternSnapshot` + `GenerateTrackEvents`, one
    step range at a time over the cycle: early / late SHIFTs wrap around
    the loop): swing, SHIFT, REPEATS, note length + LENGTH %, direction
    baked in; PROBABILITY ignored (every note); HOLD / LEGATO = to the
    pad's next note; pitch / octave / mod lanes not exported. Note = pad
    `slot.key`, channel = the track's (omni -> 1), SMF 0, 960 PPQ, 4/4,
    track name "<track> Pattern <n>", end of track = the CYCLE's end (LCM
    of the sounding pads' note lanes + ping-pong period + swing period,
    capped 16 bars -> the longest gate row; notes cut there). Route = the
    COPY path with `OxoDrumsClipboardMidiFile` (`DocumentHost::PatternMidi`;
    Swift `patternMidiData`, Windows `PatternMidiBytes`). UI: PATTERNS chip
    menu "Export MIDI file..." (enabled when the pattern has notes; mac
    NSSavePanel, Windows save selector), file "<track> Pattern <n>.mid".
  - PATTERN CHIP DRAG (mac + Windows, the pads' model): click = select ON
    RELEASE (a drag never switches); press + 3 pt = a system drag
    (`DrumsPatternDragSession` / `BeginPatternDrag`, source chip dimmed):
    on ANOTHER chip of the same window = SWAP, Option / Alt = COPY (target
    ringed via `dropTargetPattern`; `DrumsStore.dropPattern` /
    `HandleOwnPatternDrop`: a swap touching the pattern shown selects the
    other one so the playing content follows its chip; a copy selects
    nothing; the lazy `.mid` is never written); out of the window = the
    `.mid` (mac written on the first read, Windows at drag start; another
    instance's sequencer imports it). mac pad + pattern sessions share
    `DrumsFileDragSession` (lazy promised file). The Copy / Swap tool
    chips stay (iPad).
  - SCENE CHIP DRAG (mac + iPad + Windows): IN-VIEW only (no system drag,
    no file). Click = tap ON RELEASE (double-click = the dialog, release to
    release); press + 3 pt = drag, source dimmed, the chip under the pointer
    ringed (`sceneDragSource` / `dropTargetScene`; Windows panel-local
    `pressedScene_` / `sceneDropTarget_`); release on it = SWAP, Option /
    Alt = COPY (mac: `dragCopy` cursor while over a target with Option;
    iPad: swap only). `DrumsStore.dropScene` / `DropScene`: a swap touching
    the selected scene selects the other chip (same patterns, nothing
    moves); a copy OVER the selected scene re-arms it. Not undoable (scenes
    never are).
  - ZOOM / PAN: `DrumsStore.viewZoom` 1 = 128 .. 16 = 8
    steps (new instance: 16 steps, zoom 8), `viewport`; the RULER = the audio editor's gestures
    (drag down / up = zoom around the pressed step, wheel, pinch,
    double-click = FIT the longest last step). The GATE GRID (Live's):
    Cmd (Windows Ctrl) + wheel = zoom around the pointer (wheel away =
    in), sideways / Shift + wheel = pan, pinch = zoom (Windows: a
    precision touchpad's pinch = Ctrl + wheel); plain vertical wheel does
    nothing, never the host's. mac wheel LINES = 40 pt (the Windows
    detent). No playhead follow. NATURAL SCROLLING IS IGNORED plugin-wide:
    every custom mac wheel reads `NSEvent.oxoDeviceDeltaY` (VSTGUI's mac
    frame already un-inverts; Windows has no flag); pans and native lists
    keep the system direction.
    SAVED WITH THE PRESET (`sequencer_zoom` / `sequencer_center`): every
    move -> hook `setSequencerView` (no revision bump, not undoable,
    ignored by `IsDefault`); the UI adopts the document's view only when
    the summary's `sequencer_view_generation` moves (bumped by
    `AdoptPresetLocked`, `Initialize`, a whole-preset undo / redo).
  - RENDERING: gate grid / lane / ruler labels are DRAWN canvases
    (`DrumsGateCanvas` / `DrumsLaneCanvas`, `.equatable()`), never ~1000
    cell views.
  - GATE GRID MOUSE TOOLS (Geist; `DrumsGateGestures.swift`, an NSView for
    the right drag; Windows twin in `DrumsSequencerPanel`): click empty =
    PENCIL (drag adds along the row); press + drag a note = MOVE (Option /
    Alt = copy); Cmd (Ctrl) + drag = the value of the PARAMETER LANE shown
    (velocity 1..127; span over ~127 pt, max 12 pt / unit; POSITION = the
    selected pad's notes only); right-click = ERASER on any
    row; WHEEL = the VIEW (see ZOOM / PAN, no value edit); Shift-drag = SELECTION rectangle (XOR),
    Shift + DOUBLE-click on a row (note or empty cell) = the row's notes
    ADDED to the selection the first click found (`shiftClickBase`, its
    toggle undone),
    drag a selected note = move whole steps (all lanes travel), right-click
    a selected note = delete. One undo step per gesture (`EditGroup`).
    NOTES have lengths: every tool hits a note on ANY cell it covers
    (`DrumsPatternModel.noteStart` / `note`). NOTE LENGTH, NO MODIFIER
    (Live's; mac Cmd / Option, Windows Ctrl / Alt keep the body's tools;
    mac Control = a plain click, never an eraser): over a note's edge zone
    (1/5 column in 6..12 pt, <= 1/3 of the note; the middle = move) WITH
    ROOM to move (`resizeGrab` + `resizeRange`, shared by hover and press:
    cursor shown = drag works) the cursor = a drawn "[" at the start / "]"
    at the end, hot spot on the bar (mac `bracketCursor`, Windows
    `MakeBracketCursor`; a local flagsChanged monitor / the polled
    modifiers re-read it without a move, `hoverPoint`); drag =
    start / end on the nearest step line, a selected note = all selected by
    the same delta (stops at the first limit), min 1, end <= row last step,
    a moved start carries every lane. OVERLAP RULE for move / copy / resize
    = `DrumsPatternModel.placeNotes` (starts covered go, an earlier note
    running into a later one is cut), the casualties drawn as dashed
    GHOSTS (`DrumsStore.gateGhosts`) until release, recomputed from the
    origin each event (drag back = they return). Moves clamp the END to
    step 128 (not the last step: the cut part draws faded).
    iPad still has the old toggle-paint `DrumsGateGridSurface`.
- MIXER (`DrumsMixerView.swift`; Windows `OxoWinDrumsMixer.h`): the top
  bar's mixer chip (after track 4, `Engines.mixerButton`, view state)
  swaps the SCENE BAR + SEQUENCER for it (`Mixer.plate` = from the scene
  chips' top - 2 down; the scene bar is not drawn); its CLOSE chip
  (`Mixer.close`, `DrumsSceneChip` + leading "xmark", top = the tracks
  plate's, right edge = the scene bar's Swap) hides it. The 4 tracks = the top
  bar's `DrumsEngineTabs` moved (`offset` / Windows a 2nd instance + 4
  MiniKnobs) + an OUTPUT chip above each tab; the selected track's 16 PAD
  ROWS (the sequencer's order, Pad 16 on top, its name / M / S columns,
  `Mixer.rowHeight` fills the plate) = name, M / S, LEVEL, SEND A / B / C
  (`DrumsMixerKnob` tinted A 0x5394A7 / B 0x378971 / C 0xA1764C, dimmed at
  0), OUTPUT (TRACK / OUT n), activity line, under a column header with the
  TRIGGER SAMPLE chip over the names (`Mixer.triggerChip`) — the SAME pref
  as the pads bar's: while on, a plain press on a row plays the pad (pads'
  velocity rule, note-off at release; selection still at release). Right
  of a rule: the kit's 3 FX SECTIONS (`DrumsFxSections`, `Mixer.fx*`):
  title bar (FX colour stripe), the sampler's `OxoKnob` in the FX colour
  (LEVEL last), chips in the CHORUS look (REVERB TYPE PLATE / SPRING over
  PREDELAY, a click flips it; DELAY SYNC over TIME, TIME = a
  division or ms through an exp 0..1000 knob law; the delay's FEEDBACK EQ
  button over FEEDBACK, `Mixer.fxEqButton` / Windows `FxEqButton`, the
  track EQ button's size and look), the 2 cross sends
  (`OxoMiniKnob` `tint` = the TARGET's colour) at the right edge. Windows:
  the panel draws rows / titles / chips / cross labels, the editor lays
  `winui::Knob` / `MiniKnob` (`setTint`) views over them (`BuildFxControls`
  / `SyncFxControls`, tags `kTagFxBase + fx * 16 + param`). Selection
  (`mixerSelection`, cleared on a track change): click = select the pad,
  Shift-click toggles, Shift-drag rectangle XOR (iPad: any drag); an edit
  on a selected row edits all: same OUTPUT / M / S, LEVEL / SENDS relative
  (each from its drag-start value; `DrumsMixKnob` / Windows `BeginMixKnob`
  knob 0 LEVEL, 1..3 a send). M / S = the sequencer columns' gesture:
  press toggles, a vertical drag paints the strips crossed, one undo step
  (`DrumsMixerToggleColumn` + `beginMixToggle`; Windows `Gesture::kToggle`
  + `BeginMixToggle`). Snapshot check without a host (mac): build a
  tiny `NSHostingView` + `cacheDisplay` tool with the typecheck's flags
  (`Shared/*.swift` + `Common/Utility`), iPad debug env `OXO_DEBUG_MIXER=1`.
  Engine commands `SetEngineOutput`,
  `SetPadMix pad field value` (HistoryEntry `padMix`, restored by MIX steps
  only: level / output are PANEL-OWNED for the selected pad). Bridge
  `hostedPadMix` / `hostedPadMixGesture`: panel merged first (once per
  drag), EditGroup for several pads, then the panel gets the selected
  pad's values SILENTLY (`store.preset.slot`, no push / panel step); undo
  / redo re-sync it from the summary (`level` / `output` per pad).
  TRACK EQ: an EQ button per track above its level knob (`Mixer.trackEq`,
  the wave row EQ button's `WaveStripButtonStyle`, lit = ON): click = open
  (selects the track, closes the Simple panel's EQ — ONE analyzer; the
  open track's button closes), Option / Alt-click (iPad hold) = ON / OFF.
  Open = the strips + trigger chip + selection surface GONE, the EQ dialog
  at `Mixer.eq` (the sampler zone's size, centred under the track row),
  title = the track name; it follows the selected track; hiding the mixer
  closes it; the Simple EQ opening closes it. mac: `DrumsStore.trackEq` /
  `trackEqEngine`, `setTrackEq` sends the DIFF in document units
  (`quantizedEq` = what the summary reads back, so `sync` never fights a
  drag); Windows: `trackEq_` / `trackEqView_`, `ApplyTrackEqSettings`,
  `SyncTrackEq` after each summary.
  DELAY FEEDBACK EQ (FX B's EQ button): the track EQ's rules (click =
  open / the open one closes, Option / Alt-click (iPad hold) = ON / OFF,
  follows the selected track, hiding the mixer / the Simple EQ opening
  closes it) but it covers the strips AND the FX at `Mixer.delayEq` (the
  mixer plate's width, the track EQ's height), title "<track> - FX B Delay
  Feedback"; ONE mixer EQ at a time (opening one closes the other). mac:
  `DrumsStore.delayEq` / `delayEqEngine`, `setDelayEq`, `eqAnalyzerTarget`
  (the bridge's tap aim), `openMixerEq` (keyboard undo); Windows:
  `delayEq_` / `delayEqView_`, `OpenDelayEq` / `ApplyDelayEqSettings` /
  `SyncDelayEq`, `UiState::MixerEqOpen()`, shared `SendEqCommands` /
  `PrepareMixerEq`.
- EQ `title` (`EqModel.title`, winui `EqModel::title`): centred in the
  EQ's top bar when there are no insert segments. ADDED HERE — `EqView.swift`
  / `OxoWinEq.h` are no longer byte-identical to Oxo Simple's (port it there).
- SCENE BAR (`DrumsSceneBar.swift`): Resync, SWING, 8 scene chips (click =
  arm, double-click = `DrumsSceneEditorDialog`: name + "set this scene's
  patterns"), scene launch grid, Copy / Swap.
- BROWSER (`DrumsBrowserView.swift`, Simple's LOAD dialog state
  `loadDialog*`, always visible; `prepareBrowser()` without presenting):
  - FOLDERS = four sections (`DrumsLibrary.BrowserSection`): FACTORY
    (NO title, 2026-10-03; since 2026-10-05 the factory library's Presets /
    Tracks / Kits / Pads / Samples, ids `factory_presets` ...; DEMOS row
    (`factory_demos` / `user_demos`, `.oxd` like Presets) before Presets
    since 2026-12-07, Demos / Presets listed ONLY when the folder exists
    (`BrowserRoot.isShown`; the listing never creates `User/Presets`, the
    first save does; Windows `RebuildBrowserRoots`) — same names
    as USER's rows, no whole-tree "Factory" row; Tracks = the default place,
    LANDS IN `Tracks/<pack>` when that is its only entry:
    `browserLandingPathComponents`, Windows `EnterBrowserLandingFolder`;
    the parent row climbs) / USER
    (Demos, Presets, Tracks, Kits, Pads, Samples = `User/Samples` (id
    `user_samples`, the user's own audio, "Copy your own samples here";
    removed 2026-10-03, back 2026-12-04), Recordings = `SampleStore.
    recordingsFolderID`, newest first) /
    PACKS (one row per `Packs/<pack>`, id `pack:<name>`, the whole section
    HIDDEN when none is installed; right-click the title = the Packs
    folder) / FAVOURITES (bookmarks: ADD, x, re-sort by drag, "Add to
    favourites" on a FILES sub-folder; empty = a clickable "Add a folder"
    hint = ADD). Fixed ids resolve through the bridge's
    `privateRoot(folderID)` closure (`DrumsLibrary.BrowserRoot`, packs).
  - FILES: sub-folders first (open on the CLICK since 2026-12, a
    right-aligned chevron; a click within the double-click window after
    an opening is dropped — `clickFollowsFolderOpen`, Windows
    `folderOpenMs_`; same in the load / save dialogs,
    `dialogFoldersOpenOnDoubleTap` false),
    then browsable files
    (audio + Drums documents + `.oxs` + Geist). AUTOLOAD (pref, default ON)
    = a click loads into the selected pad; off = select + load-free
    PREVIEW (speaker + level). Audio loads take the pad-DROP path (pad
    named after the file). Every Drums document (`.oxd` / `.oxdtrack` /
    `.oxdkit` / `.oxdpad` / `.oxs`, 2026-11) follows the audio rules, but
    with AUTOLOAD on a double-click's 2nd click does not reload it (one
    undo step); Geist imports on double-click only. Up /
    Down step the selection (a click's rules). Cmd / Shift multi-selection
    (audio only), a drag carries all = the pad's round-robin set (mac
    `DrumsBrowserFilesSurface`, one `NSDraggingItem` per file). Title bar:
    REFRESH (re-lists the FOLDERS too: packs / folders added in the OS; the
    host back in front does the same — `relistBrowser`, Windows
    `RelistBrowser`) +
    SEARCH (name filter, reset on folder change; Tab = focus the
    first file). Empty-folder hints (`browserEmptyMessage`). REFRESH, the parent row ("← ..") and
    every FOLDERS / FILES row tint while pressed (2026-12; REFRESH = the
    icon + the FILES title, one button; the title bars swallow their taps —
    iPad: they reached HIDE BROWSER), fire on release
    inside (mac `DrumsBrowserPressStyle`, rows under an AppKit mouse surface
    via `pressedRow`; Windows `PressButton`, `DrawPressTint`; Windows plain
    FOLDERS rows select on the press). Both lists scroll
    VERTICALLY only (mac: `drumsBrowserVerticalOnly` sets the NSScrollView's
    horizontal elasticity to none; `scrollBounceBehavior` alone did not).
  - ROW MENU (right-click, mac + Windows; the app's own dropdown at the
    cursor): `.oxdtrack` "Load into ▸ Track 1..4", `.oxd` / `.geist`
    "Import into Track N ▸" (empty tracks greyed), "Add to favourites",
    Show in Finder, "Move to trash" (not in Factory; the whole selection;
    a document's `.samples` folder via the "Include consolidated samples"
    box). A right-click on a menu's backdrop closes it AND reaches what is
    under the cursor (mac `RightClickCatcher(passThrough:)`; Windows the
    transparent `DropdownList`). Hovering a submenu row opens it.
  - PAD MENU "Show in Browser" (under Show in Finder / Explorer; mac
    `SampleStore.showInBrowser` / `browserLocation(of:)`, Windows
    `ShowInBrowser`): FILES on layer 0's folder, the file selected +
    scrolled to, search cleared. The DEEPEST FOLDERS row holding it is lit;
    none = OUTSIDE: no row lit, rooted at the volume root (mac a transient
    folder at "/", `browserOutsideFolderID`; Windows `browserOutsideRoot_`
    = the drive root, `browserFolder_` -1) so ".." climbs to any parent
    ("Add to favourites" on it); a FOLDERS pick leaves it. iPad: inside a
    row only (greyed otherwise).
- SAVE DIALOGS (`OxoPresetDialog`, sections `PresetLibrary.Section`
  presets / tracks / kits / pads under `User/`): root rows "My Presets"...,
  new folder for presets only, "Consolidate samples" box. Pad menu Save pad
  / kit as, track menu Save track as. Loading is the Browser's. No OS
  panels.
- KEYBOARD SHORTCUTS (Settings tabs General | Shortcuts, Oxo Audio
  Editor's pane; mac `Shared/DrumsShortcuts.swift`, Windows
  `OxoWinShortcuts.h` + `SettingsDialog` tab): `DrumsCommand` Record (R,
  live step record), Mixer (M, View group: shows / hides the mixer), Undo
  (Cmd+Z), Redo (Shift+Cmd+Z); Windows Ctrl, + Ctrl+Y
  = Redo while unbound. Click a field = record (Escape cancels), a taken
  shortcut moves (notice), per-row reset / clear, Restore Defaults. Stored as
  DIFFERENCES from the defaults: `shortcuts` (mac shared defaults, JSON
  Data; Windows preferences.json object) = id -> {key, modifiers (NSEvent
  bits; Command = Ctrl)}, key null = removed. Keys reach them only while the
  plugin has the keyboard (last click in it; mac `handleShortcut` in the
  bridge, Windows `HandleShortcut`); a focused text field keeps its keys.
  New command = both tables + the two dispatch switches. Not on iPad.
- Settings: theme add / delete, Library row, "Open library folder". About:
  links + "Show the tips panel". First open: "Getting started" tips
  (`TipsDialog`, OK = this process, "Don't show again" = defaults flag):
  orange semibold lines (the pictured selection's #E2A65C) then a picture,
  `Shared/Resources/Tips/start_desktop.png` (mac / Windows: the gate grid
  gestures, Cmd vs Ctrl for the lane value) or `start_ipad.png` (iPad:
  HIDE BROWSER shows the tools). The desktop PNG is copied into the VST3
  bundle by CMake (both platforms). NO free tier on desktop (2026-12-08):
  the iPad's UNLOCK overlay lives in `DrumsPadRootView` only; `SampleStore
  .persistedEntitlementTier()` is `.pro` under `OXO_VST3`, About shows no
  tier line there.
- THEMES: every colour from `OxoKnobTheme.swift` keys (Drums keys
  `mute_active` / `solo_active`, `pad_activity` / `pad_activity_idle` (the
  pads' and mixer strips' line, always drawn), `seq_lane_event`,
  `seq_last_step`, `seq_selection`...). Adding a key = the factory theme
  JSONs + `tools/gen_win_theme.py` (Windows tables, `ThemePalette` order
  static_assert) + the web theme editor (oxo-music.com).
  Dialogs / menus paint from the theme's DIALOG PALETTE (derived, no keys).
- LIVE CURSOR FLICKER (Ableton): NOTHING in the SwiftUI tree may change
  from the 30 Hz poll — not geometry, not even a colour. Everything the
  poll moves is a CALayer (`OxoLayerView`): sequencer playhead, pad LEDs,
  tab LEDs. Read poll values in body, hand plain values to the configure
  closure. Launch fills / resync bar are still SwiftUI (convert if Live
  flickers). Bisection code on branch `debug/live-cursor-flicker`.
- CRISP TEXT UNDER ZOOM: `OxoVst3HostingView.raiseLayerContentsScale`
  raises `contentsScale` of SwiftUI-delegate layers to backing x net
  transform (else 150 % = blurred 100 % text); skipped at zoom `<= 100 %`
  and checks `layer.delegate != nil` + scale delta before `NSStringFromClass`.
  No iPad twin yet. Layers
  holding a CGImage (SwiftUI's ImageLayer: outline SF Symbols such as
  `gearshape`) are SKIPPED: their `setNeedsDisplay` wiped the icon. So is
  any `ImageLayer` by CLASS (a bitmap `Image`, e.g. the tips picture, holds
  a non-CGImage contents and was wiped the same way).

### macOS 14 Sonoma UI performance

- ROOT CAUSE: On macOS 14 Sonoma (fixed by Apple in macOS 15+), whenever
  the responder tree inside an `NSHostingView` changes (open, or scrolling
  a `LazyVStack` whose rows mount/unmount `NSViewRepresentable` or
  focusable `Button` views), SwiftUI's `FocusBridge` runs a full-window
  geometric responder sort (`CGRectGetMinX` -> `PlatformViewResponder`
  frame -> `ViewTransform`) that burns ~91 % of main-thread CPU in
  `AnyHashable.==` (`swift_conformsToProtocol2` / dyld) for every live
  `PlatformViewHost` and named `.coordinateSpace(name:)`. `window
  .autorecalculatesKeyViewLoop = false` has no effect; reproduces with
  Keyboard Navigation OFF.
- RULES (keep live `NSViewRepresentable`s low and ZERO per scrolling row):
  - **No per-control `NSViewRepresentable` wrappers on macOS**: tooltips
    route through the single `OxoTooltipAnchor` tracking area
    (`OxoTooltip.swift`), scroll-wheel through one `MacWheelRouter` +
    single local monitor (`OxoSimpleControls.swift`), right-click through
    one `MacRightClickRouter` + single local monitor (`DrumsRootView.swift`,
    with `passThrough` for open dropdowns and `oxoMacClipCanvasRect` for
    scrollable viewports).
  - **No `NSViewRepresentable`, `Button`, or `GeometryReader` inside
    Browser `LazyVStack` rows** (`DrumsBrowserView.swift`): macOS FILES
    rows are plain `HStack`s driven by ONE `DrumsBrowserFilesSurface`
    overlay (forwarding `scrollWheel` to the FILES `NSScrollView`) + one
    `RightClickCatcher`.
  - **Shared `OxoLayerStage`** (`OxoSimpleControls.swift`, attached below
    `SamplerDialogLayer` in `DrumsCanvas`): hosts all staged `OxoLayerView`
    `CAShapeLayer`s (knobs, mini knobs, sliders, mixer mod arcs, activity
    bars) in ONE **unflipped** `NSView` with Retina/zoom `contentsScale`
    sync. **CRITICAL**: `StageView` MUST stay unflipped (`isFlipped = false`,
    converting `yTop` to y-up once when placing `slot.hostLayer.frame`):
    Core Animation inherits `isGeometryFlipped` into sublayers, so a
    flipped `StageView` inverts `yDown: false` dials/arcs upside down AND
    double-flips `yDown: true` pad/track activity bars back to y-up
    (`760b555`). Any dimmed view/group wrapping a staged `OxoLayerView`
    MUST use `.oxoLayerOpacity(_:)` (multiplicative env opacity) instead of
    plain `.opacity(_:)` since staged layers live on the ancestor stage.
    Only the 3 locally Z-ordered layers (waveform selection fill/trim,
    sequencer playhead) pass `staged: false`.
  - **Avoid string-named `.coordinateSpace(name:)` on macOS**: use
    `.global` (converted via `OxoTooltipCenter.globalPoint` / `hostPoint`)
    or `.local` + known layout offset (`OxoTooltipSpace` and
    `DrumsCanvasSpace` are `#if canImport(UIKit)` only).
  - **Open / listing hygiene**: no synchronous `[view layoutSubtreeIfNeeded]`
    in `OxoDrumsEditorView::onSize`, `prepareBrowser()` lists in the
    background, `SampleLibrary.listEntries` only queries
    `.ubiquitousItemDownloadingStatusKey` on `isUbiquitousItem` dirs and
    `.contentModificationDateKey` for newest-first sort, and
    `DrumsBrowserActivationObserver` coalesces `didBecomeActive` +
    `didBecomeKey` (0.25 s) and skips the initial `didBecomeKey` on open.
  - Measured on macOS 14.6.1 (46 Browser rows): live `PlatformViewHost`s
    ~250 -> 19, first open 17.3 s -> 0.32 s (0.42 s to interactive),
    Browser scroll 3,288 ms/step -> 9.2 ms/step.

## mac identity, version, installer

- Bundle `com.oxo.music.oxodrums.vst3`, AUv2 `com.oxo.music.oxodrums
  .audiounit` "Oxo Drums" `aumu` `OXDR` / `OXOM`, FUIDs `OxoDrumsCIDs.h`,
  chunk `'OXDR'`, category `Instrument|Drum`, defaults suite
  `com.oxo.music.oxodrums`.
- VERSION: ONE source = the pbxproj `MARKETING_VERSION` /
  `CURRENT_PROJECT_VERSION` (read by CMake and both installer scripts;
  `OXO_VERSION` / `OXO_BUILD` override). Hand-kept twins on a bump: AU
  `version` integers (major<<16 | minor<<8) in `OxoDrumsAudioUnit/
  Info.plist` (x2) and `OxoDrumsVST3/resource/au-info.plist`.
- UPDATE CHECK (mac + Windows, not iPad): menu > "Check for
  updates..." (between Settings and About) fetches `https://oxo-music.com/
  releases.json` (the site's `config/releases.yml`, entry `oxo_drums: mac:
  / win:`), newer = higher BUILD for this platform only (version = display),
  no entry = latest. Mac: `Shared/DrumsUpdateCheck.swift` (`#if OXO_VST3`,
  `DialogRequest`s); Windows: `editor/OxoWinUpdateCheck.h` (same rules +
  texts — change both or neither; WinHTTP worker polled by `onIdle`,
  cancelled + joined by the dialog's Cancel and `close()`), links `winhttp`.
  A release = bump THAT platform's line in releases.yml (site repo).
- INSTALLER `tools/prepare_mac_installer [--skip-build] [--skip-notarize]`
  -> `dist/mac/OxoDrums-<ver>-macOS.pkg`: components `vst3`, `auv2`,
  `factory` (locked; `scripts_factory/preinstall` wipes = mirror). Bundles
  NOT RELOCATABLE (else Installer updates a ~/Library dev copy). Signing
  env `OXO_SIGN_ID_APP` / `OXO_SIGN_ID_INSTALLER` / `OXO_NOTARY_PROFILE`.
  No macOS 12/13 legacy variant yet. Texts: `tools/mac_installer/
  resources/{welcome,conclusion}.html`. Its `factory` = the FREE starter.
  The PAID content: `tools/prepare_mac_factory_installer [--skip-notarize]`
  -> `dist/mac_oxo_factory/OxoFactory-<ver>-macOS.{pkg,dmg}` (one locked
  component `com.oxo.music.oxodrums.oxofactory.pkg`, `scripts_oxo_factory/
  preinstall` wipes `Oxo Factory` only, `distribution_oxo_factory.xml`,
  `resources_oxo_factory/`; source `OXO_FACTORY_SRC` or the repo folder;
  same signing env). All-in-one (for testers):
  `tools/prepare_mac_full_installer [--skip-build] [--skip-notarize]`
  -> `dist/mac_full/OxoDrums-Full-<ver>-macOS.{pkg,dmg}` (`vst3`, `auv2`,
  `factory`, `oxofactory`; `distribution_full.xml`, `resources_full/`).
- FIRST-TIME-USER RESET (dev Mac): `OxoDrums.vst3` / `Oxo Drums.component`
  in /Library AND ~/Library, `/Library/Application Support/Oxo Music/Oxo
  Drums`, `~/Library/Application Support/Oxo Music/Oxo Drums`,
  `~/Music/Oxo Music/Oxo Drums`, `defaults delete
  com.oxo.music.oxodrums`, `pkgutil --forget
  com.oxo.music.oxodrums.{vst3,auv2,factory,oxofactory}.pkg`, `killall -9
  AudioComponentRegistrar`.

## Windows VST3 (`OxoDrumsVST3/source/editor/`)

Same plugin (processor / controller / engine / hooks / document), the
SwiftUI editor replaced by VSTGUI, built from Oxo Simple's Windows editor
(copied, renamed). Full mac parity is the goal: any mac UI change needs
its Windows twin.

- Simple-derived: `OxoWinUi.h` (controls, dialogs: Settings, About, Tips,
  ModalDialog, dropdowns), `OxoWinSimpleUi.h` (sampler panel),
  `OxoWinAudioEditor.h`, `OxoWinEq.h`, `OxoWinTheme.h` (GENERATED by
  `tools/gen_win_theme.py`), `OxoWinStorage.h` (roots — SUPPORT
  `StorageRoot()`, LIBRARY `LibraryRoot()` / `UserRoot()` / `PacksRoot()` /
  `GeneratedRoot()`, `FactoryRoot()`, `ResourcesRoot()` — preferences.json
  with the mac's keys, clipboards as FILES, listings).
- Drums half: `OxoWinDrumsLayout.h` (`DL::`), `OxoWinDrumsModel.h`
  (`drumsmodel::` Summary / Pattern / lane tables / `UiState`),
  `OxoWinDrumsPads.h`, `OxoWinDrumsSequencer.h` (sequencer panel, scene
  bar, engine tabs, scene dialog), `OxoWinDrumsBrowser.h` (draws +
  reports only; folder sections as `FolderLine`s, the PACKS title =
  folder -2 in `onRowMenu`).
- `OxoDrumsEditorViewWin.cpp`: Simple's panel code (selected pad = the
  one-slot preset, the 82-int `EncodePanelConfigBuffer`) + the Drums half
  at the end: `PushPresetBlobNow()` before engine edits (U5),
  `AdoptEngineDocumentChanges()` after, `PollDrums()` at 30 Hz. Browser =
  the mac rules. Pad drag-out = a system drag of a temp `.oxdpad` +
  in-window swap / copy (Alt) through `EditorDropTarget`. Save dialog per
  section (`saveKind_`). Tips: `ShowTipsDialog` holds the mac text with the
  Windows keys (Ctrl for Cmd) — EDIT BOTH; shown once per process
  (`gTipsShownThisProcess`) unless `tips_dismissed`. Zoom 75..150 %
  (`kMinUserZoom` 0.65).
- Plumbing: `CMakeLists.txt` platform-aware (VSTGUI, `.mm` forced to C++ on
  Windows, fonts / themes in the bundle — NOT the Factory, C++20);
  `OxoVst3HeadlessRestoreWin.cpp` = the headless restore;
  `OxoDrumsController.mm` creates `OxoDrumsEditorViewWin` under `#else` of
  `SMTG_OS_MACOS`.
- Installer `tools\prepare_win_installer.cmd` (build + validator + stage +
  WiX 7 MSI `tools\win_installer\oxo_drums.{wxs,wxl}` + zip; stages the
  Factory -> `CommonAppDataFolder\Oxo Music\Oxo Drums\Factory`, mirrored via
  `MajorUpgrade`, removed at uninstall; also built by
  `.github/workflows/windows-release.yml`). The paid Oxo Factory:
  `tools\prepare_win_factory_installer.cmd` (stage + check +
  `win_installer\oxo_factory.{wxs,wxl}`, its own `UpgradeCode`, mirror of
  `...\Oxo Factory` only, + zip; built locally in the VM).
- WINDOWS CHECKLIST: MSVC-only errors first
  (narrowing, no `M_PI`, `NOMINMAX` set); validator; bundle has Fonts +
  themes; then every panel against the mac (pads incl. drag / drop, Browser
  sections / packs / search / menus, sequencer tools / zoom, scene bar,
  tabs, Simple panel, save / consolidate, Settings library row, tips,
  About, undo across panel + engine, session restore).

## iPad AUv3 (`OxoDrums.xcodeproj`)

- Ids `com.oxo.music.oxodrums` / `.AudioUnit`, app group
  `group.com.oxo.music.oxodrums`, iPad only, iOS 17. Signing team is set via
  gitignored `Identity.local.xcconfig` (`DEVELOPMENT_TEAM = <Team ID>`,
  included by `Identity.xcconfig`). ONE
  extension, TWO components `OXDR` / `OXOM`: `aumf` "Oxo: Oxo Drums"
  (input bus = capture source) and `aumu` "Oxo: Oxo Drums Inst".
- AU: Simple's shape + `document = OxoDrumsDocumentEngine(&kernel)`; buses
  MASTER + Out 1..7; `fullState["oxoDrumsState"]` = the OXDR chunk;
  `$LIBRARY` = the container, `$FACTORY` = the appex bundle.
- Interaction: pad menu = a TAP on the SELECTED pad's menu button (three
  lines, bottom-left, `DrumsPadMenuButton`, outside the press gesture: plays
  nothing; no pad hold since 2026-11, held notes stay notes); track tab hold 0.5 s = track menu; Browser FILES row
  hold 0.5 s = its row menu: track loads (`.oxdtrack` / `.oxd` /
  `.geist`) + "Delete" (the mac's "Move to trash", any FILE outside
  Factory, never a sub-folder; no Trash on iOS = `removeItem`, confirmed,
  same "Include consolidated samples" box; `SampleStore
  .browserDiscardLabel`) — `DrumsBrowserRowMenu(holds:)`: simultaneous
  `LongPressGesture`, scroll + tap intact, the release's tap skipped while
  a dropdown is open; NO Browser drag on iPad (removed 2026-11: nothing
  took the drop, and the lift took the hold); PATTERNS chip hold
  0.5 s = the pattern menu (same simultaneous long press + skipped
  release; no MIDI import / export items); pad drag = swap only;
  EQ button hold = on / off; pad clipboard `UIPasteboard`
  `com.oxo.music.pad`.
- FREE TIER (iPad ONLY; desktop is free since 2026-12-08): every pad plays,
  but the sampler panel is under the UNLOCK overlay (`DrumsPadRootView`)
  except on pad 1 of track 1 (`DrumsStore.selectedPadIsFreeTierPad`); its
  tap = an alert pointing at the standalone app. Tier = app-group defaults
  (`SampleStore.persistedEntitlementTier`), IAP `kProUnlockProductID`.
- App (`OxoDrums/`): the Buy / Restore screen (`StandaloneUnlockView`,
  DEBUG: Force Free / Force Pro, hidden under `-OxoIAPLiveTest`). The
  canvas with NO engine (UI preview) only in a DEBUG run with
  `OXO_DEBUG_CANVAS=1` or `OXO_DEBUG_LANDSCAPE` (`SHOW_STANDALONE_APP`).
- `<nlohmann/json.hpp>` under Clang modules (the appex's bridging-header
  PCH): `<istream>` + `<streambuf>` included BEFORE it (`DrumsDocument.hpp`,
  `SamplePresetCodec.hpp`), else "`basic_streambuf` must be imported from
  module `std.streambuf`" (fixed 2026-10-26).
- NOT DONE: drops onto pads / waveform, a pick outside the container must
  be COPIED into `User/Generated/Imported` (not referenceable across
  relaunches), favourites re-sort, crisp text, portrait layout (landscape
  only, the user's call), entitlement gating.

### iPad UI (2026-10-26; tuned with the user on an iPad Air 11" in AUM)

RULE: the iPad UI is the iPad's own; iPad work NEVER changes the mac / Windows
plug-in UI (the user's rule). iPad geometry / behaviour sits behind
`#if os(iOS)` (the VST3 never compiles it); shared code touched for the
iPad keeps the plug-in identical through neutral defaults
(`drumsCanvasToLayer` identity, `DrumsL.Browser.chipScale` 1, pad
`fontScale` 1, `SamplerDialogLayer(parts: .all)`, `DrumsBrowserChip.height`
14). Exception, by request: the parameter lane's relative selection edit
(section "mac UI") is on every platform.

- FILES (iOS only unless said): `Shared/DrumsPadLayout.swift` (`DrumsPadL`
  = EVERY tuning value, `DrumsPadOrder`, `DrumsGateTool`),
  `Shared/DrumsPadRootView.swift` (root, `DrumsPadGeometry`,
  `DrumsPadZoneMap`, zones, toolbar, scroll strip, overlays, DEBUG hooks),
  `Shared/DrumsPadGateSurface.swift` (the grid's touches), the `#if
  os(iOS)` extension of `DrumsGateGestureController` (`touch*` entry
  points, `DrumsGateGestures.swift`), `#if os(iOS)` branches in `DrumsL`
  (`DrumsLayout.swift`), `DrumsRootView.swift` (hand-over, pads bar,
  `DrumsPadBarChip`), `OxoLayout.swift` (`OxoL.panel` 1014 wide).
- LAYOUT: `DrumsRootView` hands over to `DrumsPadRootView` on iOS. ZONES
  of the same `DrumsL` canvas, each at its own scale (`DrumsPadZone`: the
  canvas offset + clipped + `scaleEffect`; panels keep CANVAS coordinates,
  `DrumsCanvasSpace` declared per zone):
  - TOP BAR: fixed, full width, `topScale` = window width / 1360.
  - PADS: fixed bottom, full width at `topScale`, zone 178 design pt.
  - BROWSER: left, `browserScale` = 380 pt / 336; open = 380 pt wide.
  - COLUMN (`DrumsL.column` = scene bar down to the Simple panel's
    bottom; the mixer replaces the sequencer there): x = the Browser /
    toolbar width, scale = (window - left - strip) / 1024, clipped and
    SCROLLED (`scrollY` in DESIGN points: the same content stays on top
    when the scale changes).
  - SCROLL STRIP: right, 36 pt, invisible, 1:1 drag + momentum (Oxo
    Sample's `DrumsScrollBar`); only when the column overflows.
  - Bottom safe area USED (`.ignoresSafeArea(.container, edges:
    .bottom)`: AUM maximized showed an empty strip).
- VIRTUAL CANVAS (`DrumsL`, iOS): every zone a DISTINCT rect (a canvas
  point names its zone): height = `pads.maxY`, pads UNDER the Simple panel
  (x 0..1360), Browser height LIVE (`DrumsPadL.browserDesignHeight`).
  Live values are PUBLISHED from the root's body
  (`DrumsPadGeometry.zoneValues.publish()`: `browserDesignHeight`,
  `padsHeight`); the pads zone is keyed `.id("order/height")`.
- BROWSER: "< HIDE BROWSER" header (`DrumsL.Browser.hideHeader`, 30), rows
  26 (plug-in 20; names 11 pt), footer chips + search field x1.6 (`chipScale`). Open /
  close animated 0.3 s (`browserAnimationSeconds`): the Browser slides out
  left, the toolbar fades in, the column moves and rescales. Session only
  (starts open; DEBUG `OXO_DEBUG_BROWSER_CLOSED`).
- TOOLBAR (Browser CLOSED only; no tools while it is open, the user's
  call): ">" (opens the Browser), DRAW / SELECT / DELETE (lit = current,
  `DrumsStore.gateTool`, session, default draw), CLONE (dimmed without a
  selection). FIXED WIDTH = a button (64) + 10 each side
  (`DrumsPadL.toolbarWidth`); clipped, and a window too short for the
  centred layout gets ">" + the tools top-aligned in a ScrollView
  (`ViewThatFits`).
- PADS: 8 x 2 in two 4-pad groups (columns 4 | 5 gap doubled,
  `groupGap`) from the PADS BAR (+ margin, `DrumsL.Pads.gridX` = 170) to
  the right margin (the user's call: no alignment with the Browser edge,
  the grid takes all the width). HEIGHT `padsMinHeight` 178,
  grown by the room the column (Browser CLOSED, so a Browser toggle never
  resizes the pads) leaves in a tall window, a cell at most square
  (`padsMaxCellAspect`). LIVE VALUES (`DrumsPadZoneValues`: browser height,
  `padsHeight`) are statics `DrumsL` reads, SHARED by every
  instance in the AUv3 process: the root publishes them AND puts them in
  the environment (`drumsPadZoneValues`); a panel that re-renders alone
  (pads panel: 30 Hz activity; Browser) re-publishes its window's first.
  PADS BAR left of the grid, as wide as its chips (`barWidth` 150): KIT
  label, kit name (20 pt, tap = rename, 2 lines, shrinks), TRIGGER over
  CHROMATIC (`DrumsPadBarChip`, 150 x 40). Labels x1.4. ORDER (Settings,
  iOS-only row): Halves (default: 5-8 | 13-16 over 1-4 | 9-12) / Rows (9-16
  over 1-8) = `SampleStore.padLayoutOrder` (sharedDefaults
  `pad_layout_order`), mirrored into `DrumsPadL.padOrder`, which
  `DrumsL.Pads.cell` reads.
- SEQUENCER (iOS): rows 19, lane 81 (plug-in 19 / 70); lane / PATTERN /
  PATTERNS y DERIVED from the rows (`rowsY + 16 rows + 4`, `+ lane + 6`,
  `+ 26`; the plug-in keeps its literals). Sized so that, Browser closed,
  an iPad Air 11" maximized in AUM shows PATTERNS without scrolling and the
  sampler's top stays out of view. SIMPLE PANEL plate 1014 wide (iOS
  `OxoL.panel`): its right edge on the sequencer plate's.
- OVERLAYS: dialogs / dropdowns / the scene editor cover the window at
  `layerScale` = min(1.1, width / 780) (`dialogScale`, `dialogMinWidth`).
  Dropdown anchors stay CANVAS rects: `DrumsPadZoneMap.toLayer` (the zone
  holding the rect's centre, its scale and scroll) via env
  `drumsCanvasToLayer`, applied to EVERY anchor kind in
  `PresetDropdownHost.anchorRect`; `DropdownRequest.inLayerSpace` = a rect
  measured in the layer itself (Settings' theme field). The audio editor /
  EQ fill the sampler zone INSIDE the column
  (`SamplerDialogLayer(parts: .zoneEditors)`, scroll with it), the rest =
  `.overlays` at the root.
- GRID TOOLS (`DrumsPadGateSurface`, UIKit touches; the edits = the mac's
  controller): NOTHING is written before a press is a tap, a drag or a hold
  (a pinch never leaves a note); every gesture = one undo step.
  - DRAW = the VST's pencil, NO hold on notes: tap = add (empty cell) /
    remove (anywhere in a note); drag from an empty cell = paint along the
    row; drag from a note's EDGE = resize that edge (zone 14 pt, max 1/3 of
    the note; a note < 30 pt on screen has none: move only, pinch-zoom
    first — `touchEdgeZone` / `touchEdgeMinWidth`); from its MIDDLE = move
    (a selected note = the selection); HOLD 0.4 s on an empty cell = a new
    note, the next move stretches it (right = end, left = start).
  - SELECT: drag from a selected note = move the selection (immediate);
    elsewhere = rectangle (toggles); tap = toggle the note / clear off a
    note; double-tap (0.3 s, same row) = the row's notes join.
  - DELETE: tap = the note (a selected one = the selection); drag = erase
    on any row.
  - CLONE (`DrumsStore.cloneGateSelection`): the selection copied right
    after itself (offset = earliest start .. latest end, every row, every
    lane), what starts past step 128 dropped, a note running past it cut;
    the clones selected, SELECT on.
  - Two fingers (any tool): pinch = zoom, pan = scroll. Last A / P / L
    armed: the press sets the last step. Drag threshold 4 design pt.
- CHECKING IT (no Simulator GUI here; iPadOS refuses a programmatic
  rotation): the standalone's DEBUG env lays the UI out LANDSCAPE turned
  90° — `OXO_DEBUG_LANDSCAPE=1180x728` (also what shows the canvas instead
  of the unlock screen; the user's AUM size;
  `DebugLandscapeFrame`, ContentView), then `sips -r 270` the PNG. More:
  `OXO_DEBUG_BROWSER_CLOSED=1`, `OXO_DEBUG_SCROLL=<design pt>`,
  `OXO_DEBUG_NOTES=1` (notes + a selection, SELECT lit),
  `OXO_DEBUG_DROPDOWN=pad|lane|browser|track|menu|wave` (a test menu: the
  zone mapping). Launch with the env `SIMCTL_CHILD_`-prefixed (`xcrun simctl
  install / launch <udid> com.oxo.music.oxodrums`), wait ~6 s, `xcrun
  simctl io <udid> screenshot`. Touch cannot be simulated: gestures, the
  strip and the animation are the user's device checks.

## Geist import (`DrumsCore/Geist*.hpp`, `oxo::geist`)

- `GeistXml.hpp` (own reader), `GeistImport.hpp` (the mapping, documented
  at its top; `ConvertGeistFile` -> the matching Drums document, every
  approximation a report note), `GeistSampleLocator.hpp` (exact path, then
  relative to each root, then the same file NAME anywhere under the roots,
  case-insensitive; `MakeResolver()` = the same lookup returning the path,
  so imported layers REFERENCE the library files). REX2 `.rx2` =
  `unsupportedSamples` (pads stay empty).
- In the plugin: `.geist` / `.geistkit` / `.geistpad` listed in the
  Browser; double-click or drop -> `importGeistFile(path)` (preset = all,
  kit = selected engine, pad = selected pad; undoable); "Import into Track
  N" over a `.geist`'s 8 engines (`GeistEngineList` / `ConvertGeistEngine`).
  Missing / unsupported samples -> one alert.
- Mapping essentials: Geist engine N -> our engine N; Layer0's settings,
  every layer's audio into the round-robin set (up to 8) except "Velocity
  split" (only the layer holding velocity 100); faders CUBIC (0.793701 =
  unity, +6 dB top), pad Gain x layer VoiceGain x the layer mixer fader
  (counted once) -> LEVEL; VEL>LEVEL = 100; tuning knobs 1:1 (no folding); FILTER not
  imported; CutMode -> per-engine choke groups (`ChokeGroupFromCutMode`);
  steps: State -> gate, Velocity -> lane, CoarsePitch (0..1 = -12..+12 st)
  -> pitch, Shift -> shift, Repeats -> repeats, TrackLength -> last step;
  preset sequencer zoom fits the longest imported last step. AIFF
  converted to float WAV. Dropped: layers 9+, pads 16..63, FX, scenes,
  song, swing templates, MIDI bindings.
- CLIs: `tools/geist_import` (`geist_import <in> [-o out] [--samples
  <root>]`, exit 3 on missing samples) and `tools/geist_track_export`
  (`[-o folder] [--engine 1..8] [--track 1..4] [--no-consolidate]
  [--force] <file.geist | folder>...` through the plugin's own
  `DocumentHost`; default output `$LIBRARY/User/Tracks`, consolidated;
  `--all-engines` = one track per non-empty engine, `<stem>-1`, `-2`...
  when several). Both take `--factory <Factory folder>`: samples ONLY
  from `<Factory>/Samples` (relative path, then by name), `$FACTORY` refs,
  unconsolidated, saved through `DocumentHost`.
- FACTORY BUILD: `tools/geist_factory.sh <Geist kits folder> <Geist
  presets folder> [<Factory>]` — copy the pack's samples into
  `Factory/Samples` FIRST (the only audio), then kits -> `Kits/<sub>/`,
  presets -> `Presets/`, every engine -> `Tracks/`, and a check (no
  embedded audio, every ref `$FACTORY/Samples/...` on disk). The script
  predates the pack layout (writes `Presets/` etc. flat): adapt it (a pack
  argument) before re-running it.

## Constraints (do not re-litigate)

- Independent document schema (schema v1).
- HD / transparency: a fresh pad plays its sample
  bit-for-bit at ROOT, velocity 127 (FILTER OFF, GAIN 0, EQ OFF, ATTACK 0,
  SUSTAIN 100, LEVEL 100, PAN centre).
- Documents never embed audio (see SAMPLE FILES); nothing in `$LIBRARY` is
  ever deleted by us except a consolidated folder's orphans.
- Desktop (mac + Windows) = free and fully usable: no license, no UNLOCK,
  no license dialog. iPad = free tier (pad 1 of track 1's sampler panel
  only) + IAP unlock. No encrypted audio.

## Open items

- iPad gaps ("iPad AUv3 > NOT DONE").
- Tooling dedupe by decoded audio (see FLAC > TOOLING).
- MIDI channel / OMNI layout UI; random / velocity layer selectors (seam
  `NextLayerAfter`).
- Delete `legacyDocumentFileKinds`.
