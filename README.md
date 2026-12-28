<p align="center"><img src="docs/images/oxo_drums_preview.jpg" width="600" alt="Oxo Drums"></p>

# Oxo Drums

A free, open-source drum machine and HD sampler built as a modern alternative to FXpansion Geist, discontinued when the company was sold to ROLI. The UI layout and general workflow are inspired by Geist, but nothing else was used: no audio modeling or code disassembly/decompilation. Geist files can be imported, but presets are always saved in Oxo Drums formats (`.oxd`, `.oxdtrack`, `.oxdkit`, `.oxdpad`).

Formats: macOS 14+ (VST3 + AUv2), Windows 10+ x64 (VST3), iPad (AUv3), Linux x86_64 / aarch64 (VST3)

**Main differences from Geist:**
- "Engines" become "Tracks". The classic MPC vocabulary makes more sense in a drum machine.
- No layers: A Geist pad had up to 8 "layers" where each layer could have its own synthesis (e.g. a different filter/envelope). Oxo Drums keeps only the round-robin feature: up to 8 samples take turns in round-robin order, but they all feed the same synth engine.
- Not meant to be an all-in-one standalone app (no song mode, no insert effects, etc.). In a standalone app, you'll soon want VSTs, arrangement automation, etc. Next thing you know, you're building a DAW.
- Geist import keeps only the essentials: samples, levels, and patterns (the first 4 engines and the first 16 pads per engine). No filter, FX, or EQ settings. This would have locked Oxo Drums into a Geist clone with too much legacy to support (audio modeling of every Geist filter, effect, etc.).
- Tip: to import Engines 5–8, right-click a `.geist` file and choose "Import into Track X > {list of available engines}".

**Main features:**
- **4 tracks × 16 pads:** 64 independent stereo HD samplers (up to 8 round-robin samples and 4-voice polyphony per pad). No resampling: with FILTER off at the root note, a pad's output is bit-identical to the source audio.
- **Step sequencer & scenes:** Each track holds 16 patterns of up to 128 steps, per-pad modulation lanes (velocity, pitch, shift, repeats, probability, filter, envelopes, sends, slice, loop, etc.), chord memory, swing, quantized pattern/scene launching, and 8 scenes (a scene simply holds the 4 patterns to be played by the 4 tracks).
- **Synthesis per pad:** Roland-inspired filter (24 / 18 / 12 dB LPF + BP), 24 dB HPF, drive, two ADSR envelopes (or one-shot), free-running LFO, 5-band EQ, rich chorus.
- **Sample modes:** ON (press and hold), SYNC (record exact bars synced to your host), RESAMPLE (samples the plugin output), RESAMPLE SYNC (same, synced to full bars).
- **Sample the web:** (experimental) Enable the feature in the plugin settings and install our [Oxo Chrome Extension](https://github.com/chab/oxo_chrome_extension) — no need for virtual audio drivers or complex audio routing.
- **Audio editor in the sampler:** A light version of Oxo Audio Editor (useful after sampling to trim, normalize, fade in/out, etc.), including the classic Akai timestretch.
- **Mixer & send FX:** Per-pad sends to the track's 3 effects — FX A: Reverb (Plate / Spring), FX B: Ping-Pong Delay (with dedicated EQ in the feedback loop), and FX C: Modulation (a Virus-inspired phaser). Multi-output routing (Master + 7 stereo auxiliary outputs).
- **One LFO per EQ:** Band 4 of each EQ has a sine LFO to modulate its frequency. (tip: try the LFO in the delay feedback loop EQ)

## Preset files and vocabulary

| Term | Description | File |
|---|---|---|
| **Sample** | Raw audio (a file or recording) | `.wav`, `.flac`, `.aif` |
| **Pad** | 1 to 8 samples (round-robin) with start/end/loop points and synthesis (filter, envelopes, etc.) | `.oxdpad` |
| **Kit** | 16 pads + 3 FX (Reverb, Delay, Phaser) + the 3 FX send levels for each pad | `.oxdkit` |
| **Track** | 1 kit + 16 patterns | `.oxdtrack` |
| **Preset** | 4 tracks + 8 scenes<sup>*</sup> | `.oxd` |

<sup>*</sup> A scene simply stores the 4 tracks' current patterns (e.g. Scene 1: Track 1 plays Pattern 1, Track 2 plays Pattern 5, etc.)

## Download

Official builds are published on the Oxo Music website:

- macOS 14+ (VST3 + AU, signed and notarized): <https://oxo-music.com/products/oxo_drums>
- Windows 10+ x64 (VST3): <https://oxo-music.com/products/oxo_drums>
- iPad (AUv3): <https://apps.apple.com/app/id6849868363>
- Linux (VST3): <https://oxo-music.com/products/oxo_drums>

## Factory content

The open-source plugin ships with a small starter `Factory` library to quickly explore the plugin (samples not included in the MIT license).

The full **Oxo Drums Factory** content is available for purchase at <https://oxo-music.com/products/oxo_drums>. 300 MB carefully curated by Goldbaby, Clarisse Records, Erik Luebs, and Oxo Music: 25 demos, 70 kits, 120 tracks, and 1,800+ samples.

We probably spent more time building and tuning the factory library than the plugin itself! Every sample, kit and track was crafted by pro sound designers and producers.

## Where the plugin keeps your files

| OS | Folder | Path |
|---|---|---|
| **macOS** | App data | `~/Library/Application Support/Oxo Music/Oxo Drums/` |
| | Free Factory library | `/Library/Application Support/Oxo Music/Oxo Drums/Factory` |
| | Full Oxo Factory library | `/Library/Application Support/Oxo Music/Oxo Drums/Oxo Factory`<sup>*</sup> |
| | User library | `~/Music/Oxo Music/Oxo Drums/`<sup>**</sup> |
| **Windows** | App data | `%APPDATA%\Oxo Music\Oxo Drums\` |
| | Free Factory library | `C:\ProgramData\Oxo Music\Oxo Drums\Factory` |
| | Full Oxo Factory library | `C:\ProgramData\Oxo Music\Oxo Drums\Oxo Factory`<sup>*</sup> |
| | User library | `Documents\Oxo Music\Oxo Drums\`<sup>**</sup> |
| **Linux** | App data | `~/.config/Oxo Music/Oxo Drums/` (`$XDG_CONFIG_HOME`) |
| | Free Factory library | `~/.local/share/Oxo Music/Oxo Drums/Factory` (or `/usr/local/share/...`) |
| | Full Oxo Factory library | `~/.local/share/Oxo Music/Oxo Drums/Oxo Factory`<sup>*</sup> (or `/usr/local/share/...`) |
| | User library | `~/Documents/Oxo Music/Oxo Drums/`<sup>**</sup> |

<sup>*</sup> When `Oxo Factory` is installed, it takes precedence and the free `Factory` folder is ignored.<br>
<sup>**</sup> User library path is customizable in the plugin settings.

## Working with AI agents

Point your AI to `AGENTS.md` : it is written for agents to catch up with the project. Keep it up to date as you go. Initial version was done with Claude Opus 5.5 and Gemini 4 Neon.

## Building

Clone the repository with its submodules (Steinberg's VST3 SDK and Apple's AudioUnitSDK):

```sh
git clone --recursive https://github.com/chab/oxo_drums.git
cd oxo_drums
# (if already cloned without --recursive: git submodule update --init --recursive)
```

### macOS (VST3 + AUv2)

Needs macOS with Xcode and CMake 3.25+.

```sh
./build_vst3.sh   # builds and installs OxoDrums.vst3 + Oxo Drums.component into ~/Library/Audio/Plug-Ins
```

Pass `--no-install` to build without copying into `~/Library/Audio/Plug-Ins`.

For local development, point the plugin at the repository's starter `Factory` folder:

```sh
sudo mkdir -p "/Library/Application Support/Oxo Music/Oxo Drums"
sudo ln -s "$PWD/Shared/Resources/Factory" "/Library/Application Support/Oxo Music/Oxo Drums/Factory"
```

### iPad (AUv3)

Needs a Mac with Xcode (iOS 17+ SDK). Open and build `OxoDrums.xcodeproj` in Xcode.

To sign for a device, create a gitignored `Identity.local.xcconfig` next to `Identity.xcconfig` with your Apple Developer Team ID:

```
DEVELOPMENT_TEAM = <your Team ID>
```

Your Team ID is shown at developer.apple.com > Account > Membership details.

### Windows (VST3, x64)

Needs Windows 10 / 11 x64, Git, and Visual Studio 2022 or later (Community or Build Tools) with the "Desktop development with C++" workload (includes CMake and MSVC), plus Ninja (`winget install Ninja-build.Ninja`).

```bat
build_windows.bat
```

Builds, validates, and installs `OxoDrums.vst3` into `%CommonProgramFiles%\VST3` when run as Administrator, or `%LOCALAPPDATA%\Programs\Common\VST3` otherwise. Pass `--no-install` to skip installing, or `--skip-validator` to skip the Steinberg VST3 validator.

For local development, point the plugin at the repository's starter `Factory` folder (from an elevated Command Prompt):

```bat
mkdir "C:\ProgramData\Oxo Music\Oxo Drums"
mklink /D "C:\ProgramData\Oxo Music\Oxo Drums\Factory" "%CD%\Shared\Resources\Factory"
```

### Linux (VST3, x86_64 / aarch64)

Needs CMake 3.25+, a C++20 compiler (GCC 12+ or Clang 15+), `pkg-config`, and the VSTGUI Linux development packages. On Debian / Ubuntu:

```sh
sudo apt install build-essential cmake pkg-config \
  libx11-dev libfreetype-dev libxcb1-dev libxcb-util-dev libxcb-cursor-dev \
  libxcb-keysyms1-dev libxcb-xkb-dev libxkbcommon-dev libxkbcommon-x11-dev \
  libglib2.0-dev libcairo2-dev libpango1.0-dev libfontconfig1-dev
```

```sh
./build_linux.sh   # builds, validates, and installs OxoDrums.vst3 into ~/.vst3
```

Pass `--no-install` to skip installing, or `--skip-validator` to skip the Steinberg VST3 validator.

For local development, point the plugin at the repository's starter `Factory` folder:

```sh
mkdir -p "$HOME/.local/share/Oxo Music/Oxo Drums"
ln -s "$PWD/Shared/Resources/Factory" "$HOME/.local/share/Oxo Music/Oxo Drums/Factory"
```

### Tests

All core C++ unit test suites build and run directly on macOS / POSIX with `make`:

```sh
make -C EngineCoreTests test
make -C StepsEngineCoreTests test
make -C DrumsCoreTests test
make -C GeistImportTests test
```

## Preparing installers

Installer scripts write into `dist/` (gitignored).

### macOS (.pkg in a .dmg)

```sh
tools/prepare_mac_installer   # dist/mac/OxoDrums-<version>-<build>-macOS.dmg
```

Creates a universal `.pkg` with Audio Unit, VST3, and starter Factory components installing into `/Library/Audio/Plug-Ins` and `/Library/Application Support/Oxo Music/Oxo Drums/Factory`. Signing and notarization use `OXO_SIGN_ID_APP`, `OXO_SIGN_ID_INSTALLER`, and `OXO_NOTARY_PROFILE` (`xcrun notarytool store-credentials`). Pass `--skip-notarize` for unsigned local test builds, or `--skip-build` to reuse the last build.

### Windows (WiX .msi in a .zip)

Needs the .NET SDK and the [WiX Toolset](https://wixtoolset.org/) .NET tool (v7) with its UI extension in addition to the build requirements:

```bat
dotnet tool install --global wix --version 7.0.1
wix eula accept wix7
wix extension add --global WixToolset.UI.wixext/7.0.1
tools\prepare_win_installer.cmd
```

Builds Release x64 with static CRT, runs the VST3 validator, and packages the WiX `.msi` installer and `.zip`. Optional Authenticode signing is configured via `OXO_WIN_SIGN_SHA1` or `OXO_WIN_SIGN_PFX` (see comments at the top of the script). Also built by `.github/workflows/windows-release.yml`.

### Linux (.tar.gz)

```sh
tools/prepare_linux_installer build                                                     # dist/linux/<arch>/OxoDrums.vst3
tools/prepare_linux_installer package --arches "$(uname -m)" "dist/linux/$(uname -m)"   # dist/linux/OxoDrums-<version>-<build>-Linux.tar.gz
```

Builds Release with static `libstdc++`/`libgcc`, checks exported symbols and the `glibc` ceiling (`OXO_MAX_GLIBC`, default `2.36` — build on Debian 12 for wide compatibility), runs the VST3 validator and all C++ test suites, and packages `OxoDrums.vst3` with the starter `Factory/` library and `install.sh`. Omit `--arches` and pass both `x86_64` and `aarch64` build folders to produce a universal bundle. Also built by `.github/workflows/linux-release.yml`.

## Repository layout

| Path | Contents |
|---|---|
| `EngineCore/` | Portable header-only C++17 sampler engine (`oxo::sampler`): voices, 4-pole filter, envelopes, LFO, matched stereo EQ, chorus, sample delay, send FX, MIDI learn |
| `StepsEngineCore/` | Portable header-only step sequencer core (`oxo::engine`) |
| `DrumsCore/` | Drum machine engine & document layer (`oxo::drums`): `DrumsPlayEngine`, `PadSequencer`, JSON document codec, sample file resolution, FLAC reader, Geist importer |
| `OxoDrumsAudioUnit/` | Shared DSP kernel, document host/engine, Swift/C++ bridge, and iPad AUv3 extension |
| `Shared/` | SwiftUI editor (macOS VST3/AUv2 and iPad AUv3), themes, Audio Editor, EQ view, starter `Resources/Factory/` |
| `OxoDrumsVST3/` | VST3 plugin (+ AUv2 wrapper), CMake project, macOS Swift bridge, and Windows / Linux VSTGUI editor |
| `OxoDrums/` + `OxoDrums.xcodeproj` | iPad standalone host app and AUv3 Xcode project |
| `EngineCoreTests/`, `StepsEngineCoreTests/`, `DrumsCoreTests/`, `GeistImportTests/` | Unit test suites |
| `tools/` | Installers, Geist/ALS conversion scripts, pack & FLAC utilities, render CPU benchmark |
| `third_party/` | Steinberg VST3 SDK & Apple AudioUnitSDK (git submodules), vendored `nlohmann/json` |

## Forks

You are welcome to fork and redistribute the code under the [MIT License](LICENSE).

If you distribute your own builds, give them **their own identity** so they can be installed alongside official Oxo Drums builds without conflicts in DAWs or installers:

| What | Where to change it |
|---|---|
| **VST3 class UIDs** | `OxoDrumsVST3/source/OxoDrumsCIDs.h` (`kOxoDrumsProcessorUID`, `kOxoDrumsControllerUID` — generate fresh ones with `uuidgen`) |
| **VST3 name & vendor** | `OxoDrumsVST3/source/OxoDrumsEntry.cpp` (`stringPluginName`, `BEGIN_FACTORY_DEF`) |
| **Bundle names & IDs** | `OxoDrumsVST3/CMakeLists.txt` (`PACKAGE_NAME`, `BUNDLE_NAME`, `BUNDLE_IDENTIFIER`), `OxoDrums.xcodeproj` (`PRODUCT_BUNDLE_IDENTIFIER`, `INFOPLIST_KEY_CFBundleDisplayName`), plus `build_vst3.sh` / `build_windows.bat` / `build_linux.sh` if you rename the bundle |
| **Audio Unit codes & names** | `OxoDrumsVST3/resource/au-info.plist` (macOS AUv2) and `OxoDrumsAudioUnit/Info.plist` (iPad AUv3) — `manufacturer`, `subtype`, `name` (4-char codes; all-lowercase manufacturer codes are reserved by Apple) |
| **Defaults suite & iPad App Group** | `OxoDrums/OxoDrums.entitlements`, `OxoDrumsAudioUnit/OxoDrumsAudioUnit.entitlements`, `Shared/OxoStorage.swift`, `Shared/MIDIMappings.swift`, `Shared/OxoSimpleModel.swift`, `OxoDrumsAudioUnit/Common/Utility/SampleLibrary.swift`, and `OxoDrumsVST3/source/OxoDrumsEditorView.mm` (`kDefaultsSuiteName`) |
| **Storage & factory folders** | `Shared/OxoStorage.swift` and `Shared/DrumsLibrary.swift` (macOS); `OxoDrumsVST3/source/editor/OxoWinStorage.h` (Windows); `DrumsCore/SampleFiles.hpp` (all platforms / Linux) |
| **Update check & links** | `Shared/DrumsUpdateCheck.swift`, `OxoDrumsVST3/source/editor/OxoWinUpdateCheck.h`, and About/browser URLs in `Shared/OxoSimpleRootView.swift`, `Shared/DrumsBrowserView.swift`, `OxoDrumsVST3/source/editor/OxoDrumsEditorViewWin.cpp`, `OxoDrumsVST3/source/editor/OxoWinUi.h` |
| **Installers** (if packaging) | `tools/prepare_mac_installer` + `tools/mac_installer/distribution.xml` (package IDs and paths); `tools/win_installer/oxo_drums.wxs` (generate a new `UpgradeCode` GUID, update `Name`, `Manufacturer`, and paths) + `tools/prepare_win_installer.cmd`; `tools/prepare_linux_installer` + `tools/linux_installer/` |
| **iPad signing team** | `Identity.local.xcconfig` (`DEVELOPMENT_TEAM`) |

Also replace the branding and non-MIT assets:
- App icons: `OxoDrums/Assets.xcassets/AppIcon.appiconset` and `OxoDrumsAudioUnit/Assets.xcassets/AppIcon.appiconset`
- Logos / banner: `Shared/Resources/oxo_logo.svg` and `Shared/Resources/oxo_factory_banner.png`
- Starter content: `Shared/Resources/Factory/` is **not** covered by the MIT License (see [License](#license)) — remove or replace it with your own samples and presets before redistributing.

Internal target/source names are not user-visible and do not need renaming. Keep the host state tag `'OXDR'` (`OxoDrumsAudioUnit/DSP/OxoDrumsDocumentEngine.hpp`) and the document formats (`.oxd`, `.oxdtrack`, `.oxdkit`, `.oxdpad`) as they are if you want presets and kits to stay compatible with Oxo Drums.

## Contributions to this repository

The plan is to stabilize V1 on all platforms (with user feedback) before adding new features. V1 bug fixes are welcome. For new features, let's discuss them in Issues or Discussions first.

In any case, please open an issue or discussion first so we can agree on something before you spend time on it.

## License

The source code is licensed under the [MIT License](LICENSE).

**Factory samples and presets (`Shared/Resources/Factory/`):** Excluded from the MIT License. The bundled starter samples and presets are provided for demo and trial purposes only and are not licensed for redistribution or reuse outside evaluating Oxo Drums.

**Third-party components:**
- Steinberg VST3 SDK (MIT)
- Apple AudioUnitSDK (Apache 2.0)
- nlohmann/json (MIT)
- `dr_flac` (Public Domain / MIT-0)
- Michroma & DSEG7 fonts (SIL Open Font License)

The names "Oxo", "Oxo Music", and "Oxo Drums", the app icons and all audio samples are not covered by the code license.
