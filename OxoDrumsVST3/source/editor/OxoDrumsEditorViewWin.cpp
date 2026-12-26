#include "OxoDrumsEditorViewWin.h"
#include "OxoWinHelpTips.h"

#include "EngineCore/MidiMap.hpp"
#include "EngineCore/SampleWaveCodec.hpp"
#include "DrumsCore/MasterOutput.hpp"
#include "DrumsCore/MidiMapDocument.hpp"
#include "DrumsCore/SampleFiles.hpp"
#include "OxoDrumsAudioUnit/DSP/OxoDrumsPatternCommand.h"

#include "vstgui/lib/cdropsource.h"
#include "vstgui/lib/cfileselector.h"
#include "vstgui/lib/cgradient.h"
#include "vstgui/lib/coffscreencontext.h"
#include "vstgui/lib/cvstguitimer.h"
#include "vstgui/lib/controls/ctextlabel.h"
#include "vstgui/lib/dragging.h"
#include "vstgui/lib/idatapackage.h"
#include "vstgui/lib/platform/platformfactory.h"

#if defined(_WIN32)
#include "vstgui/lib/platform/iplatformframe.h"
#include "vstgui/lib/platform/win32/win32factory.h"
#include <windows.h>
#include <shellapi.h> // ShellExecuteW (the About dialog's links)
#include <filesystem>
#elif defined(__linux__)
#include "pluginterfaces/gui/iplugview.h"
#include "vstgui/lib/platform/iplatformframe.h"
#include "vstgui/lib/platform/linux/linuxfactory.h"
#include "vstgui/lib/platform/platform_x11.h"
#include <cstdint>
#include <filesystem>

namespace VSTGUI::X11 {
uint32_t oxoLoadNamedCursor(const char* const* names, size_t count);
uint32_t oxoCreateShapeCursor(const uint8_t* pixels, uint16_t size, uint16_t hotX, uint16_t hotY);
void oxoFreeCursor(uint32_t cursorId);
void oxoSetCustomFrameCursor(VSTGUI::IPlatformFrame* platformFrame, uint32_t cursorId);
} // namespace VSTGUI::X11
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <limits>

using namespace Steinberg;

namespace oxo {
namespace vst3 {

namespace {

// ---- Design canvas ----------------------------------------------------------
// The canvas IS the mac canvas (Shared/DrumsLayout.swift `DrumsL.canvas`):
// the 1360 x 853 Drums design space VERBATIM (OxoWinDrumsLayout.h), the Oxo
// Simple panel inside it at 100 % (its OxoL rects below, offset by
// `DL::kSimpleOrigin` at build time — `S()`), so every rect transcribes 1:1
// instead of being re-derived, and the window aspect matches the mac.
// Window resize is an aspect-locked ZOOM of this canvas (userZoom_) stacked
// with the host DPI factor (contentScale_).
constexpr double kDesignWidth = DL::kCanvasWidth;
constexpr double kDesignHeight = DL::kCanvasHeight;
// The mac offers 50..150 % (floor 680 pt); the FLOOR here is a legibility
// limit: the labels are 7-13pt design units, and under 0.65 they land on
// 4-8 physical pixels on a 100%-scale display. Saved sizes below it clamp up.
constexpr double kMinUserZoom = 0.65;
constexpr double kMaxUserZoom = 1.5;

double ZoomForRect(const Steinberg::ViewRect &r, double contentScale, double designHeight) {
    const double widthZoom = ((double)r.getWidth() / contentScale) / kDesignWidth;
    if (r.getHeight() <= 0 || designHeight <= 0.0) return widthZoom;
    const double heightZoom = ((double)r.getHeight() / contentScale) / designHeight;
    return heightZoom + 0.005 < widthZoom ? heightZoom : widthZoom;
}
// Host resizes count as the USER's (the host's frame dragged) only once the
// editor has settled: the opening onSize calls, and those after a scale
// change, are the host's own (Cubase trims its frame by 1-3 px). The
// preference is written once they stop.
constexpr double kSizeSettleMs = 1000.0;
constexpr double kSizeSaveDelayMs = 400.0;
constexpr uint32_t kIdleIntervalMs = 33; // ~30 Hz
// The dropdown list was designed in Sample's 1280-wide steps space and drawn
// at 1024/1280; keep that scale so its rows keep the size the eye knows.
constexpr double kDropdownScale = 1024.0 / 1280.0;

// Wall clock for the things the mac gets from Date(): undo coalescing, the
// audition playhead, the MONITOR bar's linger.
double NowMs() {
    return (double)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// ---- OxoL (Shared/OxoLayout.swift) -----------------------------------------
// `Rc` (OxoWinDrumsLayout.h) = `OxoRect`: x/y/w/h in the 1024x335 Simple
// design space, top-left based. OxoLayout.swift is the SINGLE SOURCE OF
// TRUTH on the mac side — a change there must be mirrored here by hand.
// `S(rc)` = the same rect in the Drums canvas (the panel's origin added).
constexpr Rc S(const Rc &rc) { return DL::Simple(rc); }

namespace L {
constexpr Rc kPanel{10, 49.98, 1004, 275.02};
constexpr double kPanelRadius = 8.0;
// The Simple mockup has no vertical rules: the waveform strip spans the width.

namespace TopBar {
constexpr Rc kLogo{17, 5, 95, 40};
// The drawn wordmark inside the logo hit zone.
constexpr Rc kLogoMark{20, 16, 74, 18};
// Play button (hold = note on at ROOT, release = note off), between the logo
// hit zone (which keeps the zoom dropdown) and the preset name.
constexpr Rc kPlay{118, 11, 40, 28};
constexpr double kPlayGlyphSize = 12.0;
constexpr Rc kLastChangedInfo{20, 35, 210, 14};
constexpr Rc kPresetName{185.34, 11, 305, 28};
constexpr Rc kPresetSize{185.34, 35, 210, 14};
// 2026-09: the EQ chip took the slot before Presets; the VOICE TUNING chip
// briefly sat before EQ and was removed (2026-09-30), so volume..redo pack
// right against EQ with the row's 10pt gaps (mac OxoLayout.swift).
constexpr Rc kVolume{584, 11, 36, 28};
// MIDI-learn exit button (learn mode only), centred on the design width in
// the gap between the preset-name zone and the volume knob.
constexpr Rc kExitMidiLearn{454, 11, 116, 28};
constexpr Rc kUndo{630, 11, 32, 28};
constexpr Rc kRedo{672, 11, 32, 28};
// EQ dialog (full canvas), lit in the wave buttons' red while the EQ is ON.
constexpr Rc kEq{756, 11, 32, 28};
constexpr Rc kPresets{798, 11, 88, 28};
constexpr Rc kSave{896, 11, 76, 28};
constexpr Rc kMenu{982, 11, 32, 28};
} // namespace TopBar

namespace Rec {
// Bare LED meter: 7 segments, 11.33 wide, 2.39 gap, centred on the column.
constexpr Rc kMeterBars{39.19, 78, 93.67, 3};
constexpr double kMeterBarWidth = 11.33;
constexpr double kMeterBarStride = 13.72;
constexpr Rc kInputToggle{28.59, 95, 114.86, 20};
// Knob bottoms (173.8) sit on the waveform block's bottom edge.
constexpr Rc kKnobInput{35.59, 127, 33, 46.8};
constexpr Rc kKnobMonitor{103.59, 127, 33, 46.8};
} // namespace Rec

namespace Wave {
// Marker gutter (18, arrows) + wave: 54...165, the info line under it.
constexpr double kAreaHeight = 111.0;
constexpr Rc kBlock{175, 54, 718, 126};
// "Recording..." pill centred over the wave (gutter 18 + wave 93).
constexpr Rc kRecordingBadge{kBlock.x + kBlock.w / 2.0 - 120.0,
                             kBlock.y + 18.0 + 93.0 / 2.0 - 28.0, 240.0, 56.0};
// MIDI-learn hotspots for the TRIM START / TRIM END markers: the two ends of
// the marker gutter (the markers travel with the trim).
constexpr Rc kTrimStartLearn{175, 54, 60, 18};
constexpr Rc kTrimEndLearn{893 - 60, 54, 60, 18};
constexpr double kButtonY = 190.0;
constexpr double kButtonHeight = 26.0;
// EDIT (opens the full-size audio editor; replaced Mono + Trim), TRIM (the
// sample cut to its START / END markers), then GAIN and the single-cycle
// field 6pt apart (moved right by the hidden Clear's 66pt).
constexpr Rc kEdit{175, kButtonY, 60, kButtonHeight};
constexpr Rc kTrim{241, kButtonY, 60, kButtonHeight};
constexpr Rc kGain{307, kButtonY, 96, kButtonHeight};
constexpr Rc kSingleCycle{409, kButtonY, 84, kButtonHeight};
// Wave POSITION slider (wavetable mode only): Sample's START slider chrome,
// track + ruler centred on the button row, 12pt from the cycle field and EQ.
constexpr Rc kWavePositionTrack{505, kButtonY + (kButtonHeight - (12.8 + 2.59 + 6.39)) / 2, 236, 12.8};
constexpr Rc kClear{687, kButtonY, 60, kButtonHeight};
constexpr Rc kLoad{753, kButtonY, 60, kButtonHeight};
constexpr Rc kPrev{819, kButtonY, 34, kButtonHeight};
constexpr Rc kNext{859, kButtonY, 34, kButtonHeight};
// Rec button: the rec column's width, on the wave-button row.
constexpr Rc kRecordButton{28.59, kButtonY, 114.86, kButtonHeight};
// Purple knobs in PAN's column: START flush with the wave top, LOOP's dial
// bottom on the button row's bottom, END half-way. The minis share a column
// centred at x 980.5 and sit on the dial centres.
constexpr double kKnobX = 909.41;
constexpr Rc kStartKnob{kKnobX, 54, 33, 46.8};
constexpr Rc kEndKnob{kKnobX, 112.6, 33, 46.8};
constexpr Rc kLoopKnob{kKnobX, 171.2, 33, 46.8};
constexpr Rc kRandomLabel{962.5, 68.4, 36, 7.2};
constexpr Rc kRandomKnob{973.5, 79.4, 14, 14};
constexpr Rc kLoopMode{966.5, 137, 28, 16};
constexpr Rc kXfadeLabel{962.5, 185.6, 36, 7.2};
constexpr Rc kXfadeKnob{973.5, 196.6, 14, 14};
} // namespace Wave

namespace Controls {
constexpr double kKnobY = 263.2;
constexpr double kGroupLabelY = 230.0;
constexpr double kGroupLabelHeight = 9.0;
// Mini toggles / mini knobs sit in the band between the group label and the
// knob labels, centred on the knob below.
constexpr double kMiniY = 245.2;
constexpr double kKnobStride = 53.0;
constexpr double kKnobCellW = 33.0;
constexpr double kKnobCellH = 46.8;

constexpr Rc Knob(double x) { return {x, kKnobY, kKnobCellW, kKnobCellH}; }
constexpr Rc GroupLabel(double x, double w) { return {x, kGroupLabelY, w, kGroupLabelHeight}; }
// 49x14 chip centred over the knob cell at `knobX`.
constexpr Rc MiniToggle(double knobX) { return {knobX + (kKnobCellW - 49) / 2, kMiniY, 49, 14}; }
// 14x14 mini knob centred over the knob cell at `knobX`.
constexpr Rc MiniKnob(double knobX) { return {knobX + (kKnobCellW - 14) / 2, kMiniY, 14, 14}; }

// TUNE: ROOT 7-seg first, then OCTAVE COARSE FINE.
constexpr Rc kTuneLabel = GroupLabel(28.59, 182.41);
constexpr Rc kRootLabel{28.59, kKnobY, 27.33, 10};
constexpr Rc kRootSeg{28.59, 283, 27.2, 25};
constexpr Rc kOctaveKnob = Knob(72);
constexpr Rc kCoarseKnob = Knob(72 + kKnobStride);
constexpr Rc kFineKnob = Knob(72 + kKnobStride * 2);
// ANALOG (VOICE TUNING amount), over FINE.
constexpr Rc kAnalogKnob = MiniKnob(kFineKnob.x);
constexpr Rc kVoiceModeToggle = MiniToggle(kOctaveKnob.x);
constexpr Rc kPortamentoKnob = MiniKnob(kCoarseKnob.x);
// POLY voice count chip (4 / 6 / 8), the same spot when POLY.
constexpr Rc kVoiceCountToggle = MiniToggle(kCoarseKnob.x);

// LFO (DELAY + FREE/TRIG hidden; SPEED / DEPTH / target stay)
constexpr Rc kSpeedKnob = Knob(241.5);
constexpr Rc kDepthKnob = Knob(241.5 + kKnobStride);
constexpr Rc kLfoLabel = GroupLabel(kSpeedKnob.x, kDepthKnob.maxX() - kSpeedKnob.x);
constexpr Rc kLfoTargetToggle = MiniToggle(kDepthKnob.x);

// FILTER
constexpr Rc kHpfKnob = Knob(358);
constexpr Rc kGainKnob = Knob(358 + kKnobStride);
constexpr Rc kLpfKnob = Knob(358 + kKnobStride * 2);
constexpr Rc kResoKnob = Knob(358 + kKnobStride * 3);
constexpr Rc kEnvKnob = Knob(358 + kKnobStride * 4);
constexpr Rc kFilterLabel = GroupLabel(kHpfKnob.x, kEnvKnob.maxX() - kHpfKnob.x);
constexpr Rc kFilterBypassToggle = MiniToggle(kHpfKnob.x);
constexpr Rc kLpfSlopeToggle = MiniToggle(kGainKnob.x);
constexpr Rc kLpfKeyKnob = MiniKnob(kLpfKnob.x);
// TEMP debug: ladder bass compensation amount, over RES.
constexpr Rc kBassCompKnob = MiniKnob(kResoKnob.x);
constexpr Rc kEnvVelKnob = MiniKnob(kEnvKnob.x);
// The ENV knob's label strip: a click cycles ENV1 / ENV2 / -ENV2.
constexpr Rc kEnvSourceLabel{kEnvKnob.x - 4, kKnobY, kKnobCellW + 8, 11};

// ENV — ADSR
constexpr Rc kAttackKnob = Knob(634);
constexpr Rc kDecayKnob = Knob(634 + kKnobStride);
constexpr Rc kSustainKnob = Knob(634 + kKnobStride * 2);
constexpr Rc kReleaseKnob = Knob(634 + kKnobStride * 3);
constexpr Rc kShapeLabel = GroupLabel(kAttackKnob.x, kReleaseKnob.maxX() - kAttackKnob.x);
// ENV2 (the filter's own ADSR): one mini knob over each amp stage.
constexpr Rc kEnv2AttackKnob = MiniKnob(kAttackKnob.x);
constexpr Rc kEnv2DecayKnob = MiniKnob(kDecayKnob.x);
constexpr Rc kEnv2SustainKnob = MiniKnob(kSustainKnob.x);
constexpr Rc kEnv2ReleaseKnob = MiniKnob(kReleaseKnob.x);

// OUTPUT
constexpr Rc kSpreadKnob = Knob(856.41);
constexpr Rc kPanKnob = Knob(856.41 + kKnobStride);
constexpr Rc kLevelKnob = Knob(856.41 + kKnobStride * 2);
constexpr Rc kOutputLabel = GroupLabel(kSpreadKnob.x, kLevelKnob.maxX() - kSpreadKnob.x);
constexpr Rc kChorusToggle = MiniToggle(kSpreadKnob.x);
// SAMPLE DELAY (mac `sampleDelayKnob`), over PAN (the pad's output bus lives
// in the MIXER).
constexpr Rc kSampleDelayKnob = MiniKnob(kPanKnob.x);
constexpr Rc kLevelVelKnob = MiniKnob(kLevelKnob.x);
} // namespace Controls
} // namespace L

// ---- Control tags -----------------------------------------------------------
enum Tag : std::int32_t {
    kTagVoiceMode = 2010,
    kTagLfoTarget = 2012,
    kTagLoopMode = 2013,
    kTagRootSeg = 2021,
    kTagFilterBypass = 2022,
    kTagLpfSlope = 2023,
    kTagChorus = 2024,
    kTagVoiceCount = 2025,
    kTagInputToggle = 2040,
    kTagRecButton = 2041,
    kTagPlay = 2042,
    kTagWaveEdit = 2050,
    kTagWaveTrim = 2051,
    kTagWaveGain = 2052,
    kTagWaveSingleCycle = 2053,
    kTagWavePosition = 2054,
    kTagWaveClear = 2055,
    kTagWaveLoad = 2056,
    kTagWavePrev = 2057,
    kTagWaveNext = 2058,

    kTagPresets = 5000,
    kTagSavePreset = 5001,
    kTagMenu = 5002,
    kTagUndo = 5003,
    kTagRedo = 5004,
    kTagVolume = 5008,
    kTagPresetSaveName = 5009,
    kTagModalPrompt = 5011,
    kTagExitMidiLearn = 5012,
    kTagVoiceTuning = 5014,
    kTagEq = 5015,
    // OXO DRUMS
    kTagRec = 5020,
    kTagMidiInCapture = 5021,
    kTagSceneName = 5023,
    kTagBrowserSearch = 5024,
    kTagEngineLevelBase = 5030, // +0..3
    kTagMixer = 5034,
    kTagMixerEngineLevelBase = 5035, // +0..3 (the mixer's track row)

    kTagKnobBase = 6000, // +0..16, see kKnobSpecs
    kTagKnobStart = 6100,
    kTagKnobEnd = 6101,
    kTagKnobLoop = 6102,
    kTagMiniRandom = 6200,
    kTagMiniXfade = 6201,
    kTagMiniVelEnv = 6202,
    kTagMiniVelLevel = 6203,
    kTagMiniPortamento = 6204,
    kTagMiniLpfKey = 6205,
    kTagMiniSampleDelay = 6207,
    kTagMiniBassComp = 6208,
    kTagMiniEnv2Attack = 6209,
    kTagMiniEnv2Decay = 6210,
    kTagMiniEnv2Sustain = 6211,
    kTagMiniEnv2Release = 6212,
    kTagMiniAnalog = 6213,
    kTagFxBase = 6400, // + fx * 16 + param (the mixer's FX sections, kFxParamSpecs index)
    kTagRecInput = 6300,
    kTagRecMonitor = 6301,
};

// ---- Knob row (OxoControlsRow's knob() calls: label, range, theme knob, rect)
struct KnobSpec {
    const char *name;
    float min;
    float max;
    wintheme::ThemedKnob themed;
    Rc cell;
    int markerCount;
    int midiElement; // -1 = not learnable
    // `fine`: the field is x10 knob units (LPF, ENV > LPF, mac `fine: true`);
    // the readout shows one decimal.
    bool fine = false;
};

// mac `fineLabel`: 0..1000 field -> "12.3".
std::string FineLabel(int fine) {
    char text[16];
    std::snprintf(text, sizeof(text), "%.1f", (double)fine / (double)oxo::sampler::kFilterFineScale);
    return text;
}

// The ENV amount knob's label IS the filter env source switch (mac
// `FilterEnvSource.label`).
const char *FilterEnvSourceLabel(int source) {
    switch (source) {
        case oxo::sampler::kFilterEnvSourceEnv2: return "ENV2";
        case oxo::sampler::kFilterEnvSourceEnv2Inverted: return "-ENV2";
        default: return "ENV1";
    }
}
const KnobSpec kKnobSpecs[] = {
    {"OCTAVE", -2, 2, wintheme::ThemedKnob::octave, L::Controls::kOctaveKnob, 5, oxo::sampler::kMidiMapOctave},
    {"COARSE", -12, 12, wintheme::ThemedKnob::coarse, L::Controls::kCoarseKnob, 11, oxo::sampler::kMidiMapCoarse},
    {"FINE", -50, 50, wintheme::ThemedKnob::fine, L::Controls::kFineKnob, 11, oxo::sampler::kMidiMapFine},
    {"SPEED", 0, 100, wintheme::ThemedKnob::speed, L::Controls::kSpeedKnob, 11, oxo::sampler::kMidiMapLfoRate},
    {"DEPTH", 0, 100, wintheme::ThemedKnob::depth, L::Controls::kDepthKnob, 11, oxo::sampler::kMidiMapLfoDepth},
    {"HPF", 0, 100, wintheme::ThemedKnob::hpf, L::Controls::kHpfKnob, 11, oxo::sampler::kMidiMapFilterHpf},
    {"GAIN", 0, 100, wintheme::ThemedKnob::gain, L::Controls::kGainKnob, 11, oxo::sampler::kMidiMapFilterGain},
    {"LPF", 0, (float)oxo::sampler::kFilterFineMax, wintheme::ThemedKnob::lpf, L::Controls::kLpfKnob, 11, oxo::sampler::kMidiMapFilterLpf, true},
    {"RES", 0, 100, wintheme::ThemedKnob::res, L::Controls::kResoKnob, 11, oxo::sampler::kMidiMapFilterLpfReso},
    {"ENV1", 0, (float)oxo::sampler::kFilterFineMax, wintheme::ThemedKnob::env, L::Controls::kEnvKnob, 11, oxo::sampler::kMidiMapFilterEnv, true},
    {"ATTACK", 0, 100, wintheme::ThemedKnob::attack, L::Controls::kAttackKnob, 11, oxo::sampler::kMidiMapEnvAttack},
    {"DECAY", 0, 100, wintheme::ThemedKnob::decay, L::Controls::kDecayKnob, 11, oxo::sampler::kMidiMapEnvDecay},
    {"SUSTAIN", 0, 100, wintheme::ThemedKnob::sustain, L::Controls::kSustainKnob, 11, oxo::sampler::kMidiMapEnvSustain},
    {"RELEASE", 0, 100, wintheme::ThemedKnob::release, L::Controls::kReleaseKnob, 11, oxo::sampler::kMidiMapEnvRelease},
    {"SPREAD", -50, 50, wintheme::ThemedKnob::spread, L::Controls::kSpreadKnob, 11, oxo::sampler::kMidiMapOutputSpread},
    {"PAN", 0, 100, wintheme::ThemedKnob::pan, L::Controls::kPanKnob, 11, oxo::sampler::kMidiMapOutputPan},
    {"LEVEL", 0, 100, wintheme::ThemedKnob::level, L::Controls::kLevelKnob, 11, oxo::sampler::kMidiMapOutputLevel},
};
enum KnobIndex {
    kKnobOctave = 0, kKnobCoarse, kKnobFine, kKnobSpeed, kKnobDepth, kKnobHpf, kKnobGain, kKnobLpf,
    kKnobRes, kKnobEnv, kKnobAttack, kKnobDecay, kKnobSustain, kKnobRelease, kKnobSpread, kKnobPan,
    kKnobLevel
};
static_assert(sizeof(kKnobSpecs) / sizeof(kKnobSpecs[0]) == 17, "kKnobCount");

// ---- MIDI learn (mac MidiLearnOverlay + MIDILearnElement) -------------------
//
// One hotspot per learnable element, the mac overlay's own rect table
// (`elementRects`); every rect is grown by 3 like the mac's `insetBy(dx: -3,
// dy: -3)`. The knob elements read their rect from kKnobSpecs.
struct MidiLearnHotspot {
    int element;
    Rc rect;
};
const MidiLearnHotspot kMidiLearnHotspots[] = {
    {oxo::sampler::kMidiMapSampleStartPm, L::Wave::kStartKnob},
    {oxo::sampler::kMidiMapSampleEndPm, L::Wave::kEndKnob},
    {oxo::sampler::kMidiMapSampleLoopPm, L::Wave::kLoopKnob},
    // Wave POSITION: learnable even with single cycle OFF (the CC is simply
    // inert until a cycle length is set).
    {oxo::sampler::kMidiMapWavePosition, L::Wave::kWavePositionTrack},
    {oxo::sampler::kMidiMapTrimStart, L::Wave::kTrimStartLearn},
    {oxo::sampler::kMidiMapTrimEnd, L::Wave::kTrimEndLearn},
    {oxo::sampler::kMidiMapFilterKeyToLpf, L::Controls::kLpfKeyKnob},
    {oxo::sampler::kMidiMapSampleDelay, L::Controls::kSampleDelayKnob},
    {oxo::sampler::kMidiMapEnv2Attack, L::Controls::kEnv2AttackKnob},
    {oxo::sampler::kMidiMapEnv2Decay, L::Controls::kEnv2DecayKnob},
    {oxo::sampler::kMidiMapEnv2Sustain, L::Controls::kEnv2SustainKnob},
    {oxo::sampler::kMidiMapEnv2Release, L::Controls::kEnv2ReleaseKnob},
    {oxo::sampler::kMidiMapFilterBypass, L::Controls::kFilterBypassToggle},
    {oxo::sampler::kMidiMapRecord, L::Wave::kRecordButton},
};

std::vector<winui::MidiLearnOverlay::Hotspot> MidiLearnHotspots() {
    std::vector<winui::MidiLearnOverlay::Hotspot> hotspots;
    const auto add = [&hotspots](int element, const Rc &rc) {
        VSTGUI::CRect rect = S(rc).rect();
        rect.inset(-3.0, -3.0);
        hotspots.push_back({element, rect});
    };
    for (const KnobSpec &spec : kKnobSpecs) {
        if (spec.midiElement >= 0) add(spec.midiElement, spec.cell);
    }
    for (const MidiLearnHotspot &spot : kMidiLearnHotspots) add(spot.element, spot.rect);
    return hotspots;
}

// mac `MIDILearnElement.displayName`: the last-changed strip's name for the
// element, matching the manual-edit names (so a mapped move reads like a knob
// move).
const char *MidiLearnDisplayName(int element) {
    switch (element) {
        case oxo::sampler::kMidiMapSampleStartPm: return "START";
        case oxo::sampler::kMidiMapSampleEndPm: return "END";
        case oxo::sampler::kMidiMapSampleLoopPm: return "LOOP";
        case oxo::sampler::kMidiMapOctave: return "OCTAVE";
        case oxo::sampler::kMidiMapCoarse: return "COARSE";
        case oxo::sampler::kMidiMapFine: return "FINE";
        case oxo::sampler::kMidiMapLfoRate: return "SPEED";
        case oxo::sampler::kMidiMapLfoDepth: return "DEPTH";
        case oxo::sampler::kMidiMapLfoDelay: return "DELAY";
        case oxo::sampler::kMidiMapFilterHpf: return "HPF";
        case oxo::sampler::kMidiMapFilterGain: return "GAIN";
        case oxo::sampler::kMidiMapFilterLpf: return "LPF";
        case oxo::sampler::kMidiMapFilterLpfReso: return "RES";
        case oxo::sampler::kMidiMapFilterEnv: return "ENV AMOUNT";
        case oxo::sampler::kMidiMapFilterKeyToLpf: return "KEY > LPF";
        case oxo::sampler::kMidiMapSampleDelay: return "SAMPLE DELAY";
        case oxo::sampler::kMidiMapFilterBypass: return "FILTER";
        case oxo::sampler::kMidiMapEnvAttack: return "ENV1 ATTACK";
        case oxo::sampler::kMidiMapEnvDecay: return "ENV1 DECAY";
        case oxo::sampler::kMidiMapEnvSustain: return "ENV1 SUSTAIN";
        case oxo::sampler::kMidiMapEnvRelease: return "ENV1 RELEASE";
        case oxo::sampler::kMidiMapEnv2Attack: return "ENV2 ATTACK";
        case oxo::sampler::kMidiMapEnv2Decay: return "ENV2 DECAY";
        case oxo::sampler::kMidiMapEnv2Sustain: return "ENV2 SUSTAIN";
        case oxo::sampler::kMidiMapEnv2Release: return "ENV2 RELEASE";
        case oxo::sampler::kMidiMapOutputSpread: return "SPREAD";
        case oxo::sampler::kMidiMapOutputPan: return "PAN";
        case oxo::sampler::kMidiMapOutputLevel: return "LEVEL";
        case oxo::sampler::kMidiMapMute: return "MUTE";
        case oxo::sampler::kMidiMapSolo: return "SOLO";
        case oxo::sampler::kMidiMapRecord: return "REC";
        case oxo::sampler::kMidiMapWavePosition: return "SLICE";
        case oxo::sampler::kMidiMapTrimStart: return "TRIM START";
        case oxo::sampler::kMidiMapTrimEnd: return "TRIM END";
        case oxo::sampler::kMidiMapSendA: return "SEND FX A";
        case oxo::sampler::kMidiMapSendB: return "SEND FX B";
        case oxo::sampler::kMidiMapSendC: return "SEND FX C";
        case oxo::sampler::kMidiMapMasterOutput: return "VOLUME";
        case oxo::sampler::kMidiMapTrack1Level: return "TRACK 1 LEVEL";
        case oxo::sampler::kMidiMapTrack2Level: return "TRACK 2 LEVEL";
        case oxo::sampler::kMidiMapTrack3Level: return "TRACK 3 LEVEL";
        case oxo::sampler::kMidiMapTrack4Level: return "TRACK 4 LEVEL";
        case oxo::sampler::kMidiMapTrack1Mute: return "TRACK 1 MUTE";
        case oxo::sampler::kMidiMapTrack2Mute: return "TRACK 2 MUTE";
        case oxo::sampler::kMidiMapTrack3Mute: return "TRACK 3 MUTE";
        case oxo::sampler::kMidiMapTrack4Mute: return "TRACK 4 MUTE";
        default: break;
    }
    // The 8 scene elements (Sample's, inert here) keep a name for the table.
    const int scene = oxo::sampler::SceneIndexForMidiMapElement(element);
    if (scene >= 0) {
        static const char *const kSceneNames[] = {"SCENE 1", "SCENE 2", "SCENE 3", "SCENE 4",
                                                  "SCENE 5", "SCENE 6", "SCENE 7", "SCENE 8"};
        return kSceneNames[scene];
    }
    return "";
}

// The document side of the MIDI-learn elements (shared with the DocumentHost).
using oxo::drums::MidiLearnSlotField;
using oxo::drums::MidiLearnSlotSwitchField;
using oxo::drums::MidiLearnSlotValue;
using oxo::drums::TrimConfigForDoc;
using oxo::drums::WriteMidiLearnSlotField;

// mac `SampleSlot.sampleDelayLabel`: "32 R" / "12 L" / "OFF".
std::string SampleDelayLabel(int samples) {
    if (samples == 0) return "OFF";
    return std::to_string(std::abs(samples)) + (samples > 0 ? " R" : " L");
}

// mac `SampleStore.factoryFolderID` / `recordingsFolderID`: the LOAD dialog
// folder a sample came from, stamped on the slot (`sourceFolderID`).
constexpr const char *kFactoryFolderID = "factory";
constexpr const char *kRecordingsFolderID = "recordings";

// mac `SampleSlot.replaceAudio` — the ONE rule for Load / Trim / MONO / a new
// recording landing in a slot: START/END/LOOP permille, the single-cycle
// option and the POSITION (wave index as a permille) are KEPT, sample-count
// offsets and GAIN reset, the trim goes back on the same wave (or the free
// lock's first position), and single cycle falls back to OFF only when the
// new file cannot hold one (`PlaceTrimOnNewAudio`).
void ReplaceSlotAudioDoc(oxo::sampler::SamplePresetSlotDoc &slot, std::vector<std::uint8_t> wav,
                         const std::string &sampleID, int frameCount,
                         const std::string &sourceFolderID, const std::string &sourceFileName,
                         const std::string &displayFileName) {
    slot.sampleData = std::move(wav);
    slot.sampleID = sampleID;
    slot.samplePath.clear();
    slot.sourceFolderID = sourceFolderID;
    slot.sourceFileName = sourceFileName;
    slot.displayFileName = displayFileName;
    oxo::sampler::PlaceTrimOnNewAudio(slot, frameCount);
    slot.sampleStartOffsetSmpl = 0;
    slot.sampleEndOffsetSmpl = 0;
    slot.sampleLoopOffsetSmpl = 0;
    slot.sampleGainDb = 0;
}

// ---- Round-robin layers on the document (mac `SampleSlot` "Round-robin
// layers"): layer 0 = the slot's own fields, layers 1.. = `sampleLayers`.
using SlotDoc = oxo::sampler::SamplePresetSlotDoc;
using LayerDoc = oxo::sampler::SampleLayerDoc;

// Loaded layers, counting the slot's own sample as layer 0.
int SlotLayerCount(const SlotDoc &slot) {
    return slot.sampleData.empty() ? 0 : 1 + (int)slot.sampleLayers.size();
}
int ClampedLayer(const SlotDoc &slot, int layer) {
    return std::clamp(layer, 0, std::max(SlotLayerCount(slot) - 1, 0));
}
const std::vector<std::uint8_t> &SlotLayerData(const SlotDoc &slot, int layer) {
    return layer <= 0 ? slot.sampleData : slot.sampleLayers[(std::size_t)layer - 1].sampleData;
}
const std::string &SlotLayerSampleID(const SlotDoc &slot, int layer) {
    return layer <= 0 ? slot.sampleID : slot.sampleLayers[(std::size_t)layer - 1].sampleID;
}
// Cosmetic name per layer (layer 0 = the slot's `cosmeticFileName`).
std::string SlotLayerName(const SlotDoc &slot, int layer) {
    if (layer <= 0) {
        if (!slot.displayFileName.empty()) return slot.displayFileName;
        if (!slot.sourceFileName.empty()) return oxo::sampler::NormalizedDisplayFileName(slot.sourceFileName);
        if (!slot.samplePath.empty()) return oxo::sampler::NormalizedDisplayFileName(slot.samplePath);
        return std::string();
    }
    const LayerDoc &record = slot.sampleLayers[(std::size_t)layer - 1];
    return record.displayFileName.empty() ? record.sourceFileName : record.displayFileName;
}
// Frames of a layer from its WAV header (layer 0 is measured from its blob
// too: the slot's length field is the TRIM's reference, which a load into
// another layer may have moved).
int SlotLayerFrameCount(const SlotDoc &slot, int layer) {
    return oxo::sampler::SampleWaveCodec::FrameCount(SlotLayerData(slot, layer));
}
// Layer 0's identity <-> layer `layer`'s (an O(1) vector swap): what the
// mac's `presenting(layer:)` hands the panel, undone by a second call.
void SwapLayerIntoSlot(SlotDoc &slot, int layer) {
    if (layer <= 0 || (std::size_t)layer > slot.sampleLayers.size()) return;
    LayerDoc &record = slot.sampleLayers[(std::size_t)layer - 1];
    std::swap(slot.sampleData, record.sampleData);
    std::swap(slot.sampleID, record.sampleID);
    std::swap(slot.sourceFileName, record.sourceFileName);
    std::swap(slot.displayFileName, record.displayFileName);
}
// What the panel shows of the TRIM for layer `layer` (mac `presenting`):
// the layer's own length, start / end clamped into it.
oxo::sampler::SampleEditBounds PresentedBounds(const SlotDoc &slot, int layer) {
    oxo::sampler::SampleEditBounds bounds = oxo::sampler::NormalizedSampleBounds(
        slot.sampleLengthSmpl, slot.sampleStartSmpl, slot.sampleEndSmpl);
    if (slot.sampleLayers.empty()) return bounds;
    const int frames = SlotLayerFrameCount(slot, ClampedLayer(slot, layer));
    if (frames <= 0 || frames == bounds.totalLength) return bounds;
    bounds.totalLength = frames;
    bounds.end = std::min(bounds.end, frames);
    bounds.start = std::min(bounds.start, std::max(bounds.end - 1, 0));
    return bounds;
}
// An audio EDIT of the visible layer (a load, a take, an editor pass — mac
// `presenting` + `merge` with a NEW sample id): the layer's identity is
// swapped into the slot's fields and the trim set to what the panel showed,
// `edit` runs as on a single-sample slot, the identity swaps back. The trim
// stays as the edit left it (it follows the new audio); layer 0 keeps its
// folder id and path.
template <typename Edit>
void EditSlotLayer(SlotDoc &slot, int layer, Edit &&edit) {
    layer = ClampedLayer(slot, layer);
    if (layer <= 0) {
        edit(slot);
        return;
    }
    const std::string folderID = slot.sourceFolderID;
    const std::string path = slot.samplePath;
    const oxo::sampler::SampleEditBounds shown = PresentedBounds(slot, layer);
    SwapLayerIntoSlot(slot, layer);
    slot.sampleLengthSmpl = shown.totalLength;
    slot.sampleStartSmpl = shown.start;
    slot.sampleEndSmpl = shown.end;
    if (oxo::sampler::SingleCycleFrames(slot.sampleSingleCycleSmpl, shown.totalLength) > shown.totalLength ||
        oxo::sampler::SingleCycleFreeLockLength(slot.sampleSingleCycleSmpl) > shown.totalLength) {
        slot.sampleSingleCycleSmpl = 0;
    }
    edit(slot);
    SwapLayerIntoSlot(slot, layer);
    slot.sourceFolderID = folderID;
    slot.samplePath = path;
}
// Appends a layer (an EMPTY slot takes a plain load instead — the caller's
// business). Full set = -1, else the new layer's index.
int AppendSampleLayer(SlotDoc &slot, LayerDoc record) {
    if (record.sampleData.empty() || slot.sampleData.empty() ||
        SlotLayerCount(slot) >= oxo::sampler::kMaxSampleLayers) {
        return -1;
    }
    slot.sampleLayers.push_back(std::move(record));
    return (int)slot.sampleLayers.size();
}
// Removes layer `layer`; removing layer 0 promotes layer 1 (its audio and
// names become the slot's, the trim stays). The last layer is not removable
// here (that is a slot clear).
bool RemoveSampleLayer(SlotDoc &slot, int layer) {
    const int count = SlotLayerCount(slot);
    if (count < 2 || layer < 0 || layer >= count) return false;
    if (layer == 0) {
        SwapLayerIntoSlot(slot, 1);
        slot.samplePath.clear();
        slot.sourceFolderID.clear();
        slot.sampleLayers.erase(slot.sampleLayers.begin());
    } else {
        slot.sampleLayers.erase(slot.sampleLayers.begin() + (layer - 1));
    }
    return true;
}

// mac `SampleLibrary.embeddedSampleData`, the WAV half: a file the codec reads
// is embedded BYTE FOR BYTE (any PCM depth / rate, never resampled or
// requantized); only a take longer than the 30 s cap is clipped, into the
// library's float WAV. nullopt = not a WAV the codec reads (the mac then
// tries AVAudioFile — aiff/mp3/m4a/flac need a codec Windows does not ship).
struct EmbeddedSample {
    std::vector<std::uint8_t> wav;
    int frameCount = 0;
    bool truncated = false;
};
std::optional<EmbeddedSample> EmbeddedSampleDataFromWav(const std::string &contents) {
    const auto *bytes = reinterpret_cast<const std::uint8_t *>(contents.data());
    auto decoded = oxo::sampler::SampleWaveCodec::Decode(bytes, contents.size());
    if (!decoded) return std::nullopt;
    const int channels = std::max(decoded->channels, 1);
    const int frames = (int)(decoded->samples.size() / (std::size_t)channels);
    const int cap = (int)std::lround((double)oxo::sampler::kImportMaxSeconds *
                                     std::max((double)decoded->sampleRate, 1.0));
    EmbeddedSample result;
    if (frames <= cap) {
        result.wav.assign(bytes, bytes + contents.size());
        result.frameCount = frames;
        return result;
    }
    std::vector<float> clipped(decoded->samples.begin(),
                               decoded->samples.begin() + (std::size_t)cap * (std::size_t)channels);
    result.wav = oxo::sampler::SampleWaveCodec::WavData(clipped, decoded->sampleRate, channels);
    result.frameCount = cap;
    result.truncated = true;
    return result;
}

// REFERENCED audio -> EMBEDDED audio (mac `SampleDocumentResolver`): an Oxo
// Drums pad (`.oxdpad`) is the same JSON as a preset except that a layer
// carries `sample_path` (+ `sample_hash`) and no `sample_data`. The decoded
// document is walked once: every referenced layer's file is read into
// `sampleData` (a WAV byte for byte — anything else is a codec Windows does
// not ship, so it counts as missing) and the reference keys are dropped,
// so the preset in memory — and the `.oxs` it is saved as — is
// self-contained. A pure Simple preset passes through untouched.
//
// PATH TOKENS (Oxo Drums' DrumsCore/SampleFiles.hpp): `$PRESET/...` = the
// folder of the document FILE (empty for a clipboard -> missing), `$LIBRARY/...`
// = Oxo Drums' library (`storage::LibraryRoot`, Documents\Oxo Music\Oxo Drums), anything
// else absolute. A MISSING slot sample leaves the slot silent (its trim
// zeroed: it would point into audio that is not there); a missing
// round-robin layer leaves the set. `missing` is reported once by the caller.
struct ResolvedReferences {
    int embedded = 0;
    int missing = 0;
};

std::filesystem::path ExpandSampleRef(const std::string &ref, const std::filesystem::path &documentFolder) {
    const auto under = [&](const char *token, const std::filesystem::path &root,
                           std::filesystem::path &out) {
        const std::size_t n = std::strlen(token);
        if (ref.compare(0, n, token) != 0) return false;
        if (ref.size() == n) { out = root; return true; }
        if (ref[n] != '/') return false;
        out = root.empty() ? std::filesystem::path() : root / ref.substr(n + 1);
        return true;
    };
    std::filesystem::path out;
    if (under("$LIBRARY", storage::DataRoot(), out)) return out;
    if (under("$PRESET", documentFolder, out)) return out;
    return std::filesystem::path(ref);
}

// `sampleData` filled from the file behind `samplePath` when it has none.
// Returns false when the audio could not be found (the path is gone either way).
bool ResolveSampleRef(std::string &samplePath, std::string &sampleHash,
                      std::vector<std::uint8_t> &sampleData,
                      const std::filesystem::path &documentFolder, ResolvedReferences &out) {
    const std::string ref = samplePath;
    samplePath.clear();
    sampleHash.clear();
    if (!sampleData.empty() || ref.empty()) return true;
    const std::filesystem::path file = ExpandSampleRef(ref, documentFolder);
    std::string contents;
    if (file.empty() || !storage::ReadFile(file, contents)) {
        ++out.missing;
        return false;
    }
    const auto imported = EmbeddedSampleDataFromWav(contents);
    if (!imported || imported->wav.empty()) {
        ++out.missing;
        return false;
    }
    sampleData = imported->wav;
    ++out.embedded;
    return true;
}

ResolvedReferences ResolveReferencedSamples(oxo::sampler::SamplePresetDoc &preset,
                                            const std::filesystem::path &documentFolder) {
    ResolvedReferences out;
    for (auto &slot : preset.slots) {
        if (!ResolveSampleRef(slot.samplePath, slot.sampleHash, slot.sampleData, documentFolder, out)) {
            slot.sampleLengthSmpl = 0;
            slot.sampleStartSmpl = 0;
            slot.sampleEndSmpl = 0;
        }
        for (auto it = slot.sampleLayers.begin(); it != slot.sampleLayers.end();) {
            if (ResolveSampleRef(it->samplePath, it->sampleHash, it->sampleData, documentFolder, out)) {
                ++it;
            } else {
                it = slot.sampleLayers.erase(it);
            }
        }
    }
    return out;
}

// mac `bakedExportWav`: the slot's GAIN baked in (engine formula), nothing
// else — still the slot's sample, not a render.
std::vector<std::uint8_t> BakedExportWav(std::vector<float> samples, int sampleRate, int channels,
                                         int gainDb) {
    if (gainDb != 0) {
        const float gain = (float)std::pow(10.0, (double)gainDb / 20.0);
        for (float &v : samples) v *= gain;
    }
    return oxo::sampler::SampleWaveCodec::WavData(samples, sampleRate, std::max(channels, 1));
}

// FRAMES [start, end) of an interleaved buffer, clamped the way the Swift
// original clamps (start into 0...total-1, end into start+1...total).
std::vector<float> SliceFrames(const std::vector<float> &samples, int channels, int start, int end) {
    channels = std::max(channels, 1);
    const int total = (int)(samples.size() / (std::size_t)channels);
    if (total <= 0) return {};
    start = std::clamp(start, 0, std::max(total - 1, 0));
    end = std::clamp(end, std::min(start + 1, total), total);
    if (end <= start) return {};
    return std::vector<float>(samples.begin() + (std::size_t)start * (std::size_t)channels,
                              samples.begin() + (std::size_t)end * (std::size_t)channels);
}

int *SlotKnobField(oxo::sampler::SamplePresetSlotDoc &slot, int index) {
    switch (index) {
        case kKnobOctave: return &slot.octave;
        case kKnobCoarse: return &slot.coarse;
        case kKnobFine: return &slot.fine;
        case kKnobSpeed: return &slot.lfoRate;
        case kKnobDepth: return &slot.lfoDepth;
        case kKnobHpf: return &slot.filterHpf;
        case kKnobGain: return &slot.filterGain;
        case kKnobLpf: return &slot.filterLpf;
        case kKnobRes: return &slot.filterLpfReso;
        case kKnobEnv: return &slot.filterEnv;
        case kKnobAttack: return &slot.envAttack;
        case kKnobDecay: return &slot.envDecay;
        case kKnobSustain: return &slot.envSustain;
        case kKnobRelease: return &slot.envRelease;
        case kKnobSpread: return &slot.outputSpread;
        case kKnobPan: return &slot.outputPan;
        case kKnobLevel: return &slot.outputLevel;
    }
    return nullptr;
}

int PadMaskCount(std::uint16_t mask) {
    int count = 0;
    for (int p = 0; p < drumsmodel::kPadsPerEngine; ++p) if ((mask >> p) & 1u) ++count;
    return count;
}

int PadParamForControlTag(std::int32_t tag) {
    constexpr int kSpecsCount = (int)(sizeof(kKnobSpecs) / sizeof(kKnobSpecs[0]));
    if (tag >= kTagKnobBase && tag < kTagKnobBase + kSpecsCount) {
        switch (tag - kTagKnobBase) {
            case kKnobOctave: return OxoDrumsPadParamOctave;
            case kKnobCoarse: return OxoDrumsPadParamCoarse;
            case kKnobFine: return OxoDrumsPadParamFine;
            case kKnobSpeed: return OxoDrumsPadParamLfoRate;
            case kKnobDepth: return OxoDrumsPadParamLfoDepth;
            case kKnobHpf: return OxoDrumsPadParamFilterHpf;
            case kKnobGain: return OxoDrumsPadParamFilterGain;
            case kKnobLpf: return OxoDrumsPadParamFilterLpf;
            case kKnobRes: return OxoDrumsPadParamFilterLpfReso;
            case kKnobEnv: return OxoDrumsPadParamFilterEnv;
            case kKnobAttack: return OxoDrumsPadParamEnvAttack;
            case kKnobDecay: return OxoDrumsPadParamEnvDecay;
            case kKnobSustain: return OxoDrumsPadParamEnvSustain;
            case kKnobRelease: return OxoDrumsPadParamEnvRelease;
            case kKnobSpread: return OxoDrumsPadParamOutputSpread;
            case kKnobPan: return OxoDrumsPadParamOutputPan;
            case kKnobLevel: return OxoDrumsPadParamOutputLevel;
            default: return -1;
        }
    }
    switch (tag) {
        case kTagWaveGain: return OxoDrumsPadParamSampleGainDb;
        case kTagKnobStart: return OxoDrumsPadParamStartPm;
        case kTagKnobEnd: return OxoDrumsPadParamEndPm;
        case kTagKnobLoop: return OxoDrumsPadParamLoopPm;
        case kTagMiniRandom: return OxoDrumsPadParamRandomStart;
        case kTagMiniXfade: return OxoDrumsPadParamLoopCrossfade;
        case kTagMiniPortamento: return OxoDrumsPadParamPortamento;
        case kTagMiniAnalog: return OxoDrumsPadParamAnalog;
        case kTagMiniBassComp: return OxoDrumsPadParamFilterBassComp;
        case kTagMiniLpfKey: return OxoDrumsPadParamFilterKeyToLpf;
        case kTagMiniVelEnv: return OxoDrumsPadParamFilterVelToEnv;
        case kTagMiniEnv2Attack: return OxoDrumsPadParamEnv2Attack;
        case kTagMiniEnv2Decay: return OxoDrumsPadParamEnv2Decay;
        case kTagMiniEnv2Sustain: return OxoDrumsPadParamEnv2Sustain;
        case kTagMiniEnv2Release: return OxoDrumsPadParamEnv2Release;
        case kTagMiniSampleDelay: return OxoDrumsPadParamOutputSampleDelay;
        case kTagMiniVelLevel: return OxoDrumsPadParamVelToLevel;
        default: return -1;
    }
}

// ---- Chip styles (one mac control each) ------------------------------------
// The 49x14 cycling chips (POLY/MONO, FREE/RETRIG, PITCH/LPF/LOOP/PD, ON/OFF,
// 24 dB, CHORUS): mac `chipLabel`, 7.2 semibold kerning 0.7, 1.8 radius,
// the theme's chip colours (copied at build; a theme change rebuilds).
winui::Chip::Style ToggleChipStyle() {
    winui::Chip::Style style;
    style.radius = 1.8;
    style.fontSize = 7.2;
    style.kerning = 0.7;
    style.bold = false;
    style.fill = winui::T.chipBg;
    style.border = winui::T.chipBorder;
    style.text = winui::T.chipText;
    return style;
}
// OxoSliderActionButton (loop mode OFF/FWD/ALT): bold 8.9, 1.6 radius.
winui::Chip::Style LoopModeStyle() {
    winui::Chip::Style style;
    style.radius = 1.6;
    style.fontSize = 8.9;
    style.kerning = 0.0;
    style.bold = true;
    style.fill = winui::T.chipBg;
    style.border = winui::T.chipBorder;
    style.text = winui::Fade(winui::Hex(0x8A8F98), 0.9);
    return style;
}

VSTGUI::CTextLabel *MakeLabel(const VSTGUI::CRect &rect, const char *text,
                              VSTGUI::SharedPointer<VSTGUI::CFontDesc> font,
                              VSTGUI::CColor color,
                              VSTGUI::CHoriTxtAlign align = VSTGUI::kLeftText) {
    auto *label = new VSTGUI::CTextLabel(rect, text);
    label->setFont(font);
    label->setFontColor(color);
    label->setBackColor(VSTGUI::kTransparentCColor);
    label->setFrameColor(VSTGUI::kTransparentCColor);
    label->setHoriAlign(align);
    label->setMouseEnabled(false);
    return label;
}

const char *LoopModeLabel(int mode) {
    switch (mode) {
        case oxo::sampler::kLoopModeForward: return "FWD";
        case oxo::sampler::kLoopModeAlternate: return "ALT";
        default: return "OFF";
    }
}
const char *LfoTargetLabel(int target) {
    switch (target) {
        case 1: return "LPF";
        case 2: return "LOOP";
        case 3: return "PD";
        case 4: return "POS";
        default: return "PITCH";
    }
}
const char *ChorusModeLabel(int mode) {
    switch (mode) {
        case 1: return "I";
        case 2: return "II";
        default: return "OFF";
    }
}
// mac `SampleSlot.singleCycleOptions` / `singleCycleLabel`.
constexpr int kSingleCycleOptions[] = {0, 256, 512, 1024, 2048, 4096, -64, -32, -16, -8, -4, -2};
constexpr int kSingleCycleOptionCount = (int)(sizeof(kSingleCycleOptions) / sizeof(int));
std::string SingleCycleLabel(int option) {
    if (option == 0) return "OFF";
    if (oxo::sampler::SingleCycleFreeLockLength(option) > 0) return "Length";
    return option > 0 ? std::to_string(option) : "/" + std::to_string(-option);
}
// mac `lpfSlopeOptions`, in chip order.
constexpr int kLpfSlopeOptions[] = {24, 18, 12, oxo::sampler::kLpfSlopeBp};
std::string LpfSlopeChipLabel(int slope) {
    return slope == oxo::sampler::kLpfSlopeBp ? "BP" : std::to_string(slope) + " dB";
}
std::string LpfSlopeReadout(int slope) {
    return slope == oxo::sampler::kLpfSlopeBp ? "BP" : std::to_string(slope) + " dB/oct";
}
// No POLY voice count chip (mac SimpleFeatures.showsPolyVoiceCount): a pad
// has kVoicesPerSlot (4) voices, the POLY chip says so.
constexpr bool kShowsPolyVoiceCount = false;
static_assert(oxo::sampler::kVoicesPerSlot == 4, "kPolyLabel");
constexpr const char *kPolyLabel = kShowsPolyVoiceCount ? "POLY" : "POLY 4";
// `RecInputMode` (SampleStore.swift) / kernel kInputCaptureMode*: OFF, ON,
// RESAMPLE (Sample's), SYNC, CHROME (5, the same in every Oxo product). The
// chip cycles OFF -> ON -> SYNC (-> CHROME when enabled in Settings).
constexpr int kRecInputModeOff = 0;
constexpr int kRecInputModeOn = 1;
constexpr int kRecInputModeSync = 3;
constexpr int kRecInputModeSelfSync = 4;
constexpr int kRecInputModeChrome = 5;
constexpr bool IsRecSyncMode(int mode) {
    return mode == kRecInputModeSync || mode == kRecInputModeSelfSync;
}
// Kernel `kCaptureSync*` (the Rec button's INPUT SYNC state).
constexpr int kCaptureSyncIdle = 0;
constexpr int kCaptureSyncArmedStart = 1;
constexpr int kCaptureSyncRecording = 2;
constexpr int kCaptureSyncArmedStop = 3;

// mac `OxoRecGroup.inputGainLabel` / `monitorLevelLabel`, the kernel's curves.
std::string InputGainLabel(int knob) {
    const int clamped = std::clamp(knob, 0, 100);
    if (clamped <= 0) return "-inf dB";
    const double db = clamped <= 50 ? -48.0 + (double)(clamped - 1) / 49.0 * 48.0
                                    : (double)(clamped - 50) / 50.0 * 12.0;
    char text[24];
    std::snprintf(text, sizeof(text), "%+.1f dB", db);
    return text;
}
std::string MonitorLevelLabel(int knob) {
    const int clamped = std::clamp(knob, 0, 100);
    if (clamped <= 0) return "-inf dB";
    char text[24];
    std::snprintf(text, sizeof(text), "%.1f dB", 20.0 * std::log10((double)clamped / 100.0));
    return text;
}
std::string PermilleLabel(int pm) {
    char text[24];
    std::snprintf(text, sizeof(text), "%.1f%%", (double)pm / 10.0);
    return text;
}

// TopBarVolumeKnob's curve: centerDb sits at mid-travel (the track levels'
// 0 dB, the master's kDefaultMasterOutputDb), the lower half fades
// -48...centerDb on a square-root curve, the upper half boosts
// centerDb...+12 linearly.
constexpr int kMasterMinDb = oxo::drums::kMasterOutputDbMin;
constexpr int kMasterMaxDb = oxo::drums::kMasterOutputDbMax;
constexpr int kMasterCenterDb = oxo::drums::kDefaultMasterOutputDb;
int MasterDbForNormalized(double norm, int centerDb = 0) {
    const double t = std::clamp(norm, 0.0, 1.0);
    const double center = (double)centerDb;
    if (t <= 0.5) {
        return (int)std::lround(center + ((double)kMasterMinDb - center) * (1.0 - std::sqrt(t * 2.0)));
    }
    return (int)std::lround(center + ((double)kMasterMaxDb - center) * ((t - 0.5) * 2.0));
}
double NormalizedForMasterDb(int db, int centerDb = 0) {
    if (db <= centerDb) {
        const double f = 1.0 - (double)(db - centerDb) / (double)(kMasterMinDb - centerDb);
        return 0.5 * f * f;
    }
    return 0.5 + 0.5 * (double)(db - centerDb) / (double)(kMasterMaxDb - centerDb);
}

#if defined(_WIN32)
// VSTGUI's DirectWrite custom-font scan reads <resourceBasePath>/Fonts/*;
// point it at the bundle's Contents/Resources once, before any CFontDesc
// is resolved. Module dll lives at <bundle>/Contents/<arch>-win/.
void SetupWin32ResourceBasePath() {
    auto factory = VSTGUI::getPlatformFactory().asWin32Factory();
    if (factory == nullptr || factory->getResourceBasePath()) return;
    wchar_t modulePath[MAX_PATH] = {};
    if (GetModuleFileNameW((HMODULE)factory->getInstance(), modulePath, MAX_PATH) == 0) {
        return;
    }
    const std::filesystem::path resources =
        std::filesystem::path(modulePath).parent_path().parent_path() / "Resources";
    factory->setResourceBasePath(resources.string().c_str());
    // The factory THEMES sit there too (the factory LIBRARY does not: it is
    // installed under %PROGRAMDATA%, storage::FactoryRoot).
    storage::SetResourcesRoot(resources);
}
#elif defined(__linux__)
// VSTGUI's LinuxFactory already computes <bundle>/Contents/Resources/ from the
// .so handle (and cairofont.cpp auto-loads <Resources>/Fonts/). Mirror it into
// storage::ResourcesRoot() so themes, init_slot.json, and PNGs resolve.
void SetupWin32ResourceBasePath() {
    if (!storage::ResourcesRoot().empty()) return;
    if (auto factory = VSTGUI::getPlatformFactory().asLinuxFactory()) {
        const std::string res = factory->getResourcePath();
        if (!res.empty()) storage::SetResourcesRoot(std::filesystem::path(res));
    }
}

// Adapts the VST3 host's Steinberg::Linux::IRunLoop to VSTGUI::X11::IRunLoop
// (mirrors vstgui/plugin-bindings/vst3editor.cpp).
class LinuxRunLoop : public VSTGUI::X11::IRunLoop, public VSTGUI::AtomicReferenceCounted {
public:
    struct EventHandler : Steinberg::Linux::IEventHandler, public Steinberg::FObject {
        VSTGUI::X11::IEventHandler *handler{nullptr};
        void PLUGIN_API onFDIsSet(Steinberg::Linux::FileDescriptor) override {
            if (handler) handler->onEvent();
        }
        DELEGATE_REFCOUNT(Steinberg::FObject)
        DEFINE_INTERFACES
            DEF_INTERFACE(Steinberg::Linux::IEventHandler)
        END_DEFINE_INTERFACES(Steinberg::FObject)
    };
    struct TimerHandler : Steinberg::Linux::ITimerHandler, public Steinberg::FObject {
        VSTGUI::X11::ITimerHandler *handler{nullptr};
        void PLUGIN_API onTimer() final {
            if (handler) handler->onTimer();
        }
        DELEGATE_REFCOUNT(Steinberg::FObject)
        DEFINE_INTERFACES
            DEF_INTERFACE(Steinberg::Linux::ITimerHandler)
        END_DEFINE_INTERFACES(Steinberg::FObject)
    };

    explicit LinuxRunLoop(Steinberg::FUnknown *rl) : runLoop_(rl) {}

    bool registerEventHandler(int fd, VSTGUI::X11::IEventHandler *handler) final {
        if (!runLoop_) return false;
        auto smtg = Steinberg::owned(new EventHandler());
        smtg->handler = handler;
        if (runLoop_->registerEventHandler(smtg, fd) == Steinberg::kResultTrue) {
            eventHandlers_.push_back(smtg);
            return true;
        }
        return false;
    }
    bool unregisterEventHandler(VSTGUI::X11::IEventHandler *handler) final {
        if (!runLoop_) return false;
        for (auto it = eventHandlers_.begin(); it != eventHandlers_.end(); ++it) {
            if ((*it)->handler == handler) {
                runLoop_->unregisterEventHandler(*it);
                eventHandlers_.erase(it);
                return true;
            }
        }
        return false;
    }
    bool registerTimer(std::uint64_t interval, VSTGUI::X11::ITimerHandler *handler) final {
        if (!runLoop_) return false;
        auto smtg = Steinberg::owned(new TimerHandler());
        smtg->handler = handler;
        if (runLoop_->registerTimer(smtg, interval) == Steinberg::kResultTrue) {
            timerHandlers_.push_back(smtg);
            return true;
        }
        return false;
    }
    bool unregisterTimer(VSTGUI::X11::ITimerHandler *handler) final {
        if (!runLoop_) return false;
        for (auto it = timerHandlers_.begin(); it != timerHandlers_.end(); ++it) {
            if ((*it)->handler == handler) {
                runLoop_->unregisterTimer(*it);
                timerHandlers_.erase(it);
                return true;
            }
        }
        return false;
    }

private:
    std::vector<Steinberg::IPtr<EventHandler>> eventHandlers_;
    std::vector<Steinberg::IPtr<TimerHandler>> timerHandlers_;
    Steinberg::FUnknownPtr<Steinberg::Linux::IRunLoop> runLoop_;
};
#else
// mac dev shortcut (this editor also builds against the Cocoa backend): the
// bundle layout is the same, minus the arch folder.
void SetupWin32ResourceBasePath() {}
#endif

// External link opener (the About dialog's Website / Manual).
void OpenExternalURL(const char *url) {
#if defined(_WIN32)
    const std::string narrow(url);
    const std::wstring wide(narrow.begin(), narrow.end()); // URLs are ASCII
    ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#elif defined(__linux__)
    if (url != nullptr) oxo::lx::OpenExternal(url);
#else
    // mac dev-shortcut build only (the shipping mac editor is SwiftUI).
    const std::string command = std::string("open '") + url + "'";
    (void)std::system(command.c_str());
#endif
}

// "Show in Explorer" (mac `activateFileViewerSelecting`): the file selected
// in its folder, or the folder opened.
void RevealInExplorer(const std::filesystem::path &path) {
    if (path.empty()) return;
#if defined(_WIN32)
    std::error_code ec;
    if (std::filesystem::is_directory(path, ec)) {
        ShellExecuteW(nullptr, L"explore", path.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        return;
    }
    const std::wstring args = L"/select,\"" + path.wstring() + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
#elif defined(__linux__)
    oxo::lx::Reveal(path.string());
#else
    const std::string command = std::string("open -R '") + path.string() + "'";
    (void)std::system(command.c_str());
#endif
}

// Reveals a folder in Explorer (mac `NSWorkspace.open`), creating it first so
// the Settings link always lands somewhere.
void OpenFolderInExplorer(const std::filesystem::path &folder) {
    if (folder.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
#if defined(_WIN32)
    ShellExecuteW(nullptr, L"explore", folder.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#elif defined(__linux__)
    oxo::lx::OpenExternal(folder.string());
#else
    const std::string command = std::string("open '") + folder.string() + "'";
    (void)std::system(command.c_str());
#endif
}
} // namespace

OxoDrumsEditorViewWin::OxoDrumsEditorViewWin(Steinberg::Vst::EditController* controller,
                                                OxoDrumsVst3Engine* engine)
    : Steinberg::Vst::VSTGUIEditor(controller, nullptr), engine_(engine) {
    // The MIDI-learn table is plugin-global too; it is pushed to the engine
    // when the editor opens (the controller already pushed it headless).
    midiMappings_ = storage::LoadMidiMappings();
    // The VOICE TUNING table too (factory when no file; the engine defaults
    // to the factory table headless).
    voiceTuning_ = storage::LoadVoiceTuning();
    // The audio editor's play modes and the EQ analyzer traces are user
    // preferences (all instances).
    {
        const storage::Preferences preferences = storage::LoadPreferences();
        audioEditorMidiCaptureEnabled_ = preferences.audioEditorMidiCapture;
        audioEditorLoopEnabled_ = preferences.audioEditorLoop;
        eq_.setAnalyzer(preferences.eqAnalyzerIn, preferences.eqAnalyzerOut);
        // OXO DRUMS preferences (DrumsStore / SampleStore user defaults).
        drums_.launchGrid = preferences.launchGrid;
        drums_.sceneLaunchGrid = preferences.sceneLaunchGrid;
        drums_.padTriggerOnPress = preferences.padTriggerOnPress;
        browserAutoload_ = preferences.browserAutoload;
        showHelpTooltips_ = preferences.showHelpTooltips;
        chromeInputEnabled_ = preferences.chromeInputEnabled;
        midiInCapture_ = preferences.midiInCapture;
        auditionMonitorLevel_ = std::clamp(preferences.auditionMonitorLevel, 0, 100);
        bypassIndividualOutputs_ = preferences.bypassIndividualOutputs;
        shortcuts::Shared().load(preferences.shortcuts);
        if (preferences.editorWidth > 0) userZoom_ = preferences.editorWidth / kDesignWidth;
    }
    double lastWidth = 0.0;
    double lastHeight = 0.0;
    if (engine_ != nullptr) {
        hooks_ = MakeEngineHooks(engine_);
        if (hooks_.setChromeInputAllowed != nullptr) {
            hooks_.setChromeInputAllowed(hooks_.engine, chromeInputEnabled_ ? 1 : 0);
        }
        if (engine_->GetLastEditorSize(lastWidth, lastHeight)) {
            // Stored logical width -> user zoom (aspect-locked, so only the
            // width matters; old free-form saved sizes snap to the aspect).
            userZoom_ = std::clamp(lastWidth / kDesignWidth, kMinUserZoom, MaxUserZoom());
        }
    }
    userZoom_ = std::clamp(userZoom_, kMinUserZoom, MaxUserZoom());
    // A new instance starts at the user's last size: pinned to its session.
    if (engine_ != nullptr) engine_->SetLastEditorSize(kDesignWidth * userZoom_, DesignHeight() * userZoom_);
    rect = Steinberg::ViewRect(
        0, 0, (Steinberg::int32)std::lround(kDesignWidth * userZoom_),
        (Steinberg::int32)std::lround(kDesignHeight * userZoom_));
}

// The VISIBLE height — the whole canvas (kept as a function: the mac's
// `contentHeight` is one too, and the Sample editor toggled it).
double OxoDrumsEditorViewWin::DesignHeight() const {
    return kDesignHeight;
}

// The widest window the user may drag to. Sample capped it through the UI
// MAX WIDTH setting (the cap existed to give the steps half height); Simple
// has no such setting, so the zoom ceiling is the legibility limit alone.
double OxoDrumsEditorViewWin::MaxUserZoom() const {
    return kMaxUserZoom;
}

Steinberg::tresult PLUGIN_API OxoDrumsEditorViewWin::queryInterface(const Steinberg::TUID iid,
                                                                     void** obj) {
    QUERY_INTERFACE(iid, obj, Steinberg::IPlugViewContentScaleSupport::iid,
                    Steinberg::IPlugViewContentScaleSupport)
    return VSTGUIEditor::queryInterface(iid, obj);
}

Steinberg::tresult PLUGIN_API OxoDrumsEditorViewWin::setContentScaleFactor(ScaleFactor factor) {
    if (factor <= 0.0f) {
        return Steinberg::kInvalidArgument;
    }
    if (contentScale_ == (double)factor) {
        return Steinberg::kResultTrue;
    }
    const double previous = contentScale_;
    contentScale_ = (double)factor;
    if (frame != nullptr) {
        frame->setZoom(totalZoom());
        // Same logical size, new physical size — the host resizes the
        // window and calls back into onSize. Not a user resize: nothing
        // saved, and the host's adjustments that follow settle again.
        sizeSettledAtMs_ = NowMs() + kSizeSettleMs;
        requestHostResize(kDesignWidth, DesignHeight(), &scaleResizeWidth_);
    } else {
        // Pre-open (hosts send the factor before attaching): rescale the
        // ViewRect the host will read via getSize.
        rect.right = rect.left + (Steinberg::int32)std::lround(
            (double)rect.getWidth() / previous * contentScale_);
        rect.bottom = rect.top + (Steinberg::int32)std::lround(
            (double)rect.getHeight() / previous * contentScale_);
    }
    return Steinberg::kResultTrue;
}

bool PLUGIN_API OxoDrumsEditorViewWin::open(void* parent,
                                              const VSTGUI::PlatformType& platformType) {
    if (frame != nullptr) {
        return true;
    }
    SetupWin32ResourceBasePath();
    // The CFrame is created at DESIGN size, then zoomed to the physical
    // host-window size (rect = design * userZoom_ * contentScale_).
    userZoom_ = std::clamp(ZoomForRect(rect, contentScale_, DesignHeight()),
                           kMinUserZoom, MaxUserZoom());
    const VSTGUI::CRect size(0, 0, kDesignWidth, kDesignHeight);
    frame = new VSTGUI::CFrame(size, this);
    // The theme first (the starting default from `theme.json`, overridden by
    // the session's own theme id in AdoptEngineState), so the views build
    // with the right palette.
    theme_ = wintheme::StoredTheme();
    ApplyThemeToUi(/*rebuild*/ false);
    frame->setBackgroundColor(winui::T.bg);
    VSTGUI::IPlatformFrameConfig *frameConfig = nullptr;
#if defined(__linux__)
    VSTGUI::X11::FrameConfig x11Config;
    x11Config.runLoop = VSTGUI::owned(new LinuxRunLoop(plugFrame));
    frameConfig = &x11Config;
#endif
    if (!frame->open(parent, platformType, frameConfig)) {
        frame->forget();
        frame = nullptr;
        return false;
    }
    if (totalZoom() != 1.0) {
        frame->setZoom(totalZoom());
    }
    sizeSettledAtMs_ = NowMs() + kSizeSettleMs;
    if (engine_ != nullptr) {
        engine_->SetEditorResizeHandler([this](double width, double height) {
            requestHostResize(width, height);
        });
    }
    // `$LIBRARY` of the sample refs = the library root (the engine's own
    // default reads the same location file; stated so the two never drift —
    // the Documents known folder may be redirected).
    if (hooks_.setSampleDataFolder != nullptr) {
        const std::string data = storage::GenericPath(storage::LibraryRoot());
        if (!data.empty()) hooks_.setSampleDataFolder(hooks_.engine, data.c_str());
    }
    RepickFactoryFolder();
    // ADOPT the engine's current state — the restored session must keep
    // playing untouched when the UI opens (mac parity: the Swift editor
    // reads copyPresetBlob on attach and pushes NOTHING until a user edit).
    AdoptEngineState();
    // The Drums document: the summary + the selected engine's pattern.
    RefreshDocumentSummary();
    knownEnginePushCount_ = hooks_.historyPushCount != nullptr ? (int)hooks_.historyPushCount(hooks_.engine) : 0;
    // The launch grids are user preferences: the engine adopts ours (and
    // keeps them across every Load from now on, mac `pushLaunchGridPreferences`).
    PatternEditSelected(OxoDrumsPatternSetLaunchGrid, drums_.launchGrid);
    PatternEditSelected(OxoDrumsPatternSetSceneLaunchGrid, drums_.sceneLaunchGrid);
    // Session settings the engine outlives the editor with (mac bridge start()).
    if (hooks_.setAuditionMonitorKnob != nullptr) hooks_.setAuditionMonitorKnob(hooks_.engine, auditionMonitorLevel_);
    if (hooks_.setBypassIndividualOutputs != nullptr) hooks_.setBypassIndividualOutputs(hooks_.engine, bypassIndividualOutputs_ ? 1 : 0);
    if (hooks_.setCaptureSyncQuantum != nullptr) hooks_.setCaptureSyncQuantum(hooks_.engine, storage::LoadPreferences().captureSyncQuarterBars);
    // While the editor is open the host's getState asks it for the blob
    // (lazy provider, same contract as the Swift editor). The engine's
    // preserve-mode guard still wins when a preserved blob is held.
    if (hooks_.setBlobProvider != nullptr) {
        hooks_.setBlobProvider(
            hooks_.engine, this,
            [](void *context) -> std::int32_t {
                auto *self = static_cast<OxoDrumsEditorViewWin *>(context);
                self->blobProviderCache_ = self->BuildDocumentJSON(/*hostBlob*/ true);
                return (std::int32_t)self->blobProviderCache_.size();
            },
            [](void *context, std::uint8_t *dst, std::int32_t capacity) -> std::int32_t {
                auto *self = static_cast<OxoDrumsEditorViewWin *>(context);
                const std::int32_t count = std::min<std::int32_t>(
                    capacity, (std::int32_t)self->blobProviderCache_.size());
                if (count > 0) {
                    std::memcpy(dst, self->blobProviderCache_.data(), (std::size_t)count);
                }
                return count;
            });
    }
    BuildUi();
    RebuildBrowserRoots();
    EnterBrowserLandingFolder();
    RebuildBrowserFiles();
    InstallDocumentDropTarget();
    // ESCAPE / RETURN for the dialogs (see onKeyboardEvent): the hook runs
    // BEFORE the focused view, which is how a name field's RETURN reaches the
    // Save button instead of just ending the edit.
    frame->registerKeyboardHook(this);
    frame->registerMouseObserver(&helpTipZones_);
    clickObserver_.onMouseDown = [this](const VSTGUI::CPoint &point) { NoteClick(point); };
    frame->registerMouseObserver(&clickObserver_);
#if defined(__linux__)
    frame->registerMouseObserver(&linuxDrag_);
#endif
    RefreshAll();
    // Both sides agree on one snapshot of the learn table (mac: the AUVC /
    // bridge re-pushes through the store after the headless push).
    PushMIDIMappings();
    PushVoiceTuning();
    // The adopted session IS the undo baseline (the chips build dimmed).
    ResetHistory();
    RefreshDrumsPanels();
    // ...and the automation baseline: adopt every element value without
    // reporting, so the first real edit is the first gesture the host sees.
    ReportParameterEdits(/*silent*/ true);
    PresentTipsIfNeeded();
    idleTimer_ = new VSTGUI::CVSTGUITimer([this](VSTGUI::CVSTGUITimer*) { onIdle(); },
                                          kIdleIntervalMs);
    return true;
}

void PLUGIN_API OxoDrumsEditorViewWin::close() {
    // Learn mode never survives the editor (mac `exitMIDILearn` on disappear).
    midiLearnActive_ = false;
    midiLearnSelection_ = -1;
    if (idleTimer_ != nullptr) {
        idleTimer_->stop();
        idleTimer_->forget();
        idleTimer_ = nullptr;
    }
    // No listing thread outlives the editor (the plug-in's code may unload).
    for (BrowserListWorker &worker : browserListWorkers_) {
        if (worker.thread.joinable()) worker.thread.join();
    }
    browserListWorkers_.clear();
    browserListJob_.reset();
#if defined(_WIN32) || defined(__linux__)
    updateCheck_.Cancel();
#endif
#if defined(__linux__)
    linuxDrag_.Cancel(frame);
    if (frame != nullptr) frame->unregisterMouseObserver(&linuxDrag_);
    linuxDialogs_.Cancel();
    linuxDialogVeil_ = nullptr;
#endif
    updateCheckDialogOpen_ = false;
    // Final snapshot then clear the provider (mac contract): the engine
    // serves this pushed blob at getState once no editor is open.
    if (hooks_.pushPresetBlob != nullptr) {
        const std::string document = BuildDocumentJSON(/*hostBlob*/ true);
        hooks_.pushPresetBlob(hooks_.engine,
                              reinterpret_cast<const std::uint8_t *>(document.data()),
                              (std::int32_t)document.size());
    }
    if (hooks_.setBlobProvider != nullptr) {
        hooks_.setBlobProvider(hooks_.engine, nullptr, nullptr, nullptr);
    }
    if (engine_ != nullptr) {
        engine_->SetEditorResizeHandler(nullptr);
    }
    SavePendingEditorWidth(/*now*/ true);
    // A gate grid gesture cut short by the close: the engine's group ends.
    if (editGroupOpen_) EditGroup(OxoDrumsEditGroupEnd);
    // A focused search field loses its focus inside the close: no callback
    // into panels that are going away.
    if (browserSearchEdit_ != nullptr) browserSearchEdit_->onFocusChanged = nullptr;
    browserSearchEdit_ = nullptr;
    browserSearchFocused_ = false;
#if defined(__linux__)
    for (void **cursor : {&gatePencilCursor_, &gateMoveCursor_, &gateMoveDragCursor_, &gateEraserCursor_,
                          &gateCopyCursor_, &gateResizeStartCursor_, &gateResizeEndCursor_, &gateZoomCursor_,
                          &gateFileDragCursor_, &gateFileCopyCursor_}) {
        if (*cursor != nullptr) {
            VSTGUI::X11::oxoFreeCursor(static_cast<uint32_t>(reinterpret_cast<std::uintptr_t>(*cursor)));
        }
        *cursor = nullptr;
    }
#endif
    if (frame != nullptr) {
        frame->unregisterKeyboardHook(this);
        frame->unregisterMouseObserver(&helpTipZones_);
        frame->unregisterMouseObserver(&clickObserver_);
        clickObserver_.onMouseDown = nullptr;
        helpTipZones_.reset();
        // CFrame::close() calls forget() itself (cframe.cpp); calling forget()
        // again double-decrements a freed CFrame and corrupts the heap.
        frame->close();
        frame = nullptr;
    }
#if defined(_WIN32)
    for (void **cursor : {&gatePencilCursor_, &gateMoveCursor_, &gateMoveDragCursor_, &gateEraserCursor_,
                          &gateCopyCursor_, &gateResizeStartCursor_, &gateResizeEndCursor_, &gateZoomCursor_,
                          &gateFileDragCursor_, &gateFileCopyCursor_}) {
        if (*cursor != nullptr) DestroyCursor((HCURSOR)*cursor);
        *cursor = nullptr;
    }
#endif
    // The view went with the frame; the model (and `audioEditorSourceID_`)
    // stay, so the next open shows the editor again if the slot still holds
    // the sample it was editing.
    audioEditorView_ = nullptr;
    trackEqView_ = nullptr;
    delayEqView_ = nullptr;
    lastEqAnalyzerTrack_ = -2; // the next open re-aims the analyzer tap
}

// DROPS anywhere on the editor (mac `OxoVst3HostingView.dropTarget`): a
// DOCUMENT (.oxd / .oxdtrack / .oxdkit / .oxdpad / .oxs, a Geist file) loads
// wherever it lands (a `.oxdtrack` over a TRACK TAB into that track); AUDIO files over a PAD cell land on that pad (several = its
// round-robin set), elsewhere they keep the waveform block's
// own target (the selected pad); a PAD of this very editor (BeginPadDrag's
// session) dropped on another pad SWAPS them (Alt = COPY). The audio editor's
// drag-out (its selection as a WAV) lands on a pad other than the edited one,
// nowhere else. Pads stay targets with the audio editor / EQ open (they fill
// the sampler zone only). The frame's own
// drop target (the lazily created CViewContainerDropTarget that routes a drag
// to the view under the pointer) is wrapped: what is handled here never
// reaches it, anything else is forwarded.
namespace {
// cviewcontainer.cpp's private attribute id for the frame's drop target.
constexpr VSTGUI::CViewAttributeID kFrameDropTargetAttribute = 'vcdt';

std::vector<std::string> DraggedFilePaths(VSTGUI::IDataPackage *drag) {
    std::vector<std::string> paths;
    if (drag == nullptr) return paths;
    for (std::uint32_t i = 0; i < drag->getCount(); ++i) {
        if (drag->getDataType(i) != VSTGUI::IDataPackage::kFilePath) continue;
        const void *buffer = nullptr;
        VSTGUI::IDataPackage::Type type;
        const std::uint32_t size = drag->getData(i, buffer, type);
        if (buffer == nullptr || size == 0) continue;
        std::string path(static_cast<const char *>(buffer), size);
        while (!path.empty() && path.back() == '\0') path.pop_back();
        if (!path.empty()) paths.push_back(path);
    }
    return paths;
}

class EditorDropTarget : public VSTGUI::IDropTarget, public VSTGUI::NonAtomicReferenceCounted {
public:
    struct Handlers {
        std::function<bool()> accepts;
        // The pad under a frame point (-1 = none).
        std::function<int(const VSTGUI::CPoint &)> padAt;
        std::function<void(int pad)> highlightPad;      // -1 = none
        std::function<bool()> ownPadDragActive;
        std::function<bool(const VSTGUI::CPoint &, bool copy)> ownPadDragMove;
        std::function<bool(const VSTGUI::CPoint &, bool copy)> ownPadDrop;
        std::function<void(const std::string &)> loadDocument;
        std::function<void(int pad, const std::vector<std::string> &)> loadAudio;
        // The track tab under a frame point (-1 = none), its highlight, and a
        // `.oxdtrack` into that track.
        std::function<int(const VSTGUI::CPoint &)> trackAt;
        std::function<void(int track)> highlightTrack;  // -1 = none
        std::function<void(const std::string &, int track)> loadTrack;
        // The audio editor's drag-out handle is dragging (its selection as a
        // WAV): it lands on a pad other than the edited (selected) one only.
        std::function<bool()> editorDragActive;
        std::function<int()> selectedPad;
        // A `.mid` over the sequencer: the pattern it replaces at a frame
        // point (-1 = not over the sequencer), its highlight, the import.
        std::function<int(const VSTGUI::CPoint &)> patternAt;
        std::function<void(int pattern)> highlightPattern; // -1 = none
        std::function<void(const std::string &, int pattern)> importMidi;
        // A PATTERNS chip of this editor being dragged (BeginPatternDrag):
        // another chip = SWAP (Alt = COPY), nothing else takes it.
        std::function<bool()> ownPatternDragActive;
        std::function<bool(const VSTGUI::CPoint &)> ownPatternDragMove;
        std::function<bool(const VSTGUI::CPoint &, bool copy)> ownPatternDrop;
    };

    EditorDropTarget(VSTGUI::CFrame *frame, VSTGUI::SharedPointer<VSTGUI::IDropTarget> inner, Handlers handlers)
        : frame_(frame), inner_(std::move(inner)), h_(std::move(handlers)) {}

    VSTGUI::DragOperation onDragEnter(VSTGUI::DragEventData data) override {
        Classify(data);
        if (kind_ == Kind::kNone) return inner_ ? inner_->onDragEnter(data) : VSTGUI::DragOperation::None;
        return Track(data);
    }
    VSTGUI::DragOperation onDragMove(VSTGUI::DragEventData data) override {
        if (kind_ == Kind::kNone) return inner_ ? inner_->onDragMove(data) : VSTGUI::DragOperation::None;
        return Track(data);
    }
    void onDragLeave(VSTGUI::DragEventData data) override {
        if (kind_ == Kind::kNone) {
            if (inner_) inner_->onDragLeave(data);
            return;
        }
        if (h_.highlightPad) h_.highlightPad(-1);
        if (h_.highlightTrack) h_.highlightTrack(-1);
        if (h_.highlightPattern) h_.highlightPattern(-1);
        if (kind_ == Kind::kOwnPad && h_.ownPadDragMove) h_.ownPadDragMove(VSTGUI::CPoint(-1, -1), false);
        if (kind_ == Kind::kOwnPattern && h_.ownPatternDragMove) h_.ownPatternDragMove(VSTGUI::CPoint(-1, -1));
        kind_ = Kind::kNone;
    }
    bool onDrop(VSTGUI::DragEventData data) override {
        if (kind_ == Kind::kNone) return inner_ ? inner_->onDrop(data) : false;
        if (h_.highlightPad) h_.highlightPad(-1);
        if (h_.highlightTrack) h_.highlightTrack(-1);
        if (h_.highlightPattern) h_.highlightPattern(-1);
        const Kind kind = kind_;
        kind_ = Kind::kNone;
        const VSTGUI::CPoint pos = ToDesign(data.pos);
        const bool alt = data.modifiers.has(VSTGUI::ModifierKey::Alt);
        switch (kind) {
            case Kind::kOwnPad:
                return h_.ownPadDrop && h_.ownPadDrop(pos, alt);
            case Kind::kOwnPattern:
                return h_.ownPatternDrop && h_.ownPatternDrop(pos, alt);
            case Kind::kMidi: {
                const int pattern = h_.patternAt ? h_.patternAt(pos) : -1;
                if (pattern < 0) return false;
                if (h_.importMidi) h_.importMidi(paths_.front(), pattern);
                return true;
            }
            case Kind::kDocument: {
                const int track = IsTrackFile() && h_.trackAt ? h_.trackAt(pos) : -1;
                if (track >= 0) {
                    if (h_.loadTrack) h_.loadTrack(paths_.front(), track);
                } else if (h_.loadDocument) {
                    h_.loadDocument(paths_.front());
                }
                return true;
            }
            case Kind::kAudioOnPad:
            case Kind::kEditorAudio: {
                const int pad = PadTarget(kind, pos);
                if (pad < 0) return false;
                if (h_.loadAudio) h_.loadAudio(pad, paths_);
                return true;
            }
            default:
                return false;
        }
    }

private:
    enum class Kind { kNone, kOwnPad, kOwnPattern, kDocument, kAudioOnPad, kEditorAudio, kMidi };

    VSTGUI::CPoint ToDesign(const VSTGUI::CPoint &pos) const {
        VSTGUI::CPoint p = pos;
        if (frame_ != nullptr) frame_->getTransform().inverse().transform(p);
        return p;
    }

    // The pad a drop of `kind` lands on at `pos` (-1 = none).
    int PadTarget(Kind kind, const VSTGUI::CPoint &pos) const {
        const int pad = h_.padAt ? h_.padAt(pos) : -1;
        if (kind == Kind::kEditorAudio && h_.selectedPad && pad == h_.selectedPad()) return -1;
        return pad;
    }

    void Classify(const VSTGUI::DragEventData &data) {
        kind_ = Kind::kNone;
        paths_.clear();
        if (h_.accepts && !h_.accepts()) return;
        if (h_.ownPadDragActive && h_.ownPadDragActive()) {
            kind_ = Kind::kOwnPad;
            return;
        }
        if (h_.ownPatternDragActive && h_.ownPatternDragActive()) {
            kind_ = Kind::kOwnPattern;
            return;
        }
        paths_ = DraggedFilePaths(data.drag);
        if (paths_.empty()) return;
        if (h_.editorDragActive && h_.editorDragActive()) {
            kind_ = Kind::kEditorAudio;
            return;
        }
        const std::filesystem::path first = storage::PathFromUtf8(paths_.front());
        if (storage::IsDocumentFile(first) || storage::IsGeistFile(first)) {
            kind_ = Kind::kDocument;
            return;
        }
        if (storage::IsMidiFile(first)) {
            kind_ = Kind::kMidi; // the sequencer only
            return;
        }
        kind_ = Kind::kAudioOnPad; // decided per position: over a pad, else the inner target's
    }

    VSTGUI::DragOperation Track(const VSTGUI::DragEventData &data) {
        const VSTGUI::CPoint pos = ToDesign(data.pos);
        const bool alt = data.modifiers.has(VSTGUI::ModifierKey::Alt);
        switch (kind_) {
            case Kind::kOwnPad: {
                const bool valid = h_.ownPadDragMove && h_.ownPadDragMove(pos, alt);
                return valid ? (alt ? VSTGUI::DragOperation::Copy : VSTGUI::DragOperation::Move)
                             : VSTGUI::DragOperation::None;
            }
            case Kind::kOwnPattern: {
                const bool valid = h_.ownPatternDragMove && h_.ownPatternDragMove(pos);
                return (valid && alt) ? VSTGUI::DragOperation::Copy : VSTGUI::DragOperation::Move;
            }
            case Kind::kDocument:
                if (IsTrackFile() && h_.highlightTrack) h_.highlightTrack(h_.trackAt ? h_.trackAt(pos) : -1);
                return VSTGUI::DragOperation::Copy;
            case Kind::kMidi: {
                const int pattern = h_.patternAt ? h_.patternAt(pos) : -1;
                if (h_.highlightPattern) h_.highlightPattern(pattern);
                return pattern >= 0 ? VSTGUI::DragOperation::Copy : VSTGUI::DragOperation::None;
            }
            case Kind::kAudioOnPad:
            case Kind::kEditorAudio: {
                const int pad = PadTarget(kind_, pos);
                if (h_.highlightPad) h_.highlightPad(pad);
                if (pad >= 0) {
                    if (innerEntered_ && inner_) { inner_->onDragLeave(data); innerEntered_ = false; }
                    return VSTGUI::DragOperation::Copy;
                }
                // The editor's own selection never lands back on its wave.
                if (kind_ == Kind::kEditorAudio) return VSTGUI::DragOperation::None;
                // Not over a pad: the waveform block's own target decides.
                if (!inner_) return VSTGUI::DragOperation::None;
                if (!innerEntered_) { innerEntered_ = true; return inner_->onDragEnter(data); }
                return inner_->onDragMove(data);
            }
            default:
                return VSTGUI::DragOperation::None;
        }
    }

    bool IsTrackFile() const {
        storage::DocumentKind kind;
        return !paths_.empty() && storage::DocumentKindOf(storage::PathFromUtf8(paths_.front()), kind) &&
               kind == storage::DocumentKind::kTrack;
    }

    VSTGUI::CFrame *frame_ = nullptr;
    VSTGUI::SharedPointer<VSTGUI::IDropTarget> inner_;
    Handlers h_;
    Kind kind_ = Kind::kNone;
    std::vector<std::string> paths_;
    bool innerEntered_ = false;
};
} // namespace

// A drop on a PAD / track tab (mac `acceptsPadDrop`): refused under a modal
// dialog or while a take records. The audio editor and the EQ fill the
// sampler zone only, the pads around them stay targets.
bool OxoDrumsEditorViewWin::PadDropAccepted() const {
    const bool modal = (modalDialog_ != nullptr && modalDialog_->isOpen()) ||
                       (presetBrowser_ != nullptr && presetBrowser_->isOpen()) ||
                       (settingsDialog_ != nullptr && settingsDialog_->isOpen()) ||
                       (voiceTuningDialog_ != nullptr && voiceTuningDialog_->isOpen()) ||
                       (sceneDialog_ != nullptr && sceneDialog_->isOpen()) ||
                       (chordDialog_ != nullptr && chordDialog_->isOpen()) ||
                       (aboutDialog_ != nullptr && aboutDialog_->isOpen()) ||
                       (tipsDialog_ != nullptr && tipsDialog_->isOpen());
    return !modal && !recHeld_ && captureSyncState_ == kCaptureSyncIdle;
}

void OxoDrumsEditorViewWin::InstallDocumentDropTarget() {
    if (frame == nullptr) return;
    // getDropTarget() creates and stores the default target; the attribute
    // keeps ITS reference, released here since the wrapper takes it over.
    VSTGUI::SharedPointer<VSTGUI::IDropTarget> inner = frame->getDropTarget();
    VSTGUI::IDropTarget *stored = nullptr;
    if (frame->getAttribute(kFrameDropTargetAttribute, stored) && stored != nullptr) {
        frame->removeAttribute(kFrameDropTargetAttribute);
        stored->forget();
    }
    EditorDropTarget::Handlers handlers;
    handlers.accepts = [this]() { return PadDropAccepted(); };
    handlers.padAt = [](const VSTGUI::CPoint &p) { return DL::Pads::PadAt(p.x, p.y); };
    handlers.editorDragActive = [this]() { return audioEditorView_ != nullptr && audioEditorView_->isDraggingOut(); };
    handlers.selectedPad = [this]() { return drums_.summary.selectedPad; };
    handlers.highlightPad = [this](int pad) {
        if (padDragSource_ >= 0) return; // the own-drag path draws its own target
        if (drums_.dropTargetPad == pad) return;
        drums_.dropTargetPad = pad;
        if (padsPanel_ != nullptr) padsPanel_->invalid();
    };
    handlers.ownPadDragActive = [this]() { return padDragSource_ >= 0; };
    handlers.ownPadDragMove = [this](const VSTGUI::CPoint &p, bool copy) { return UpdateOwnPadDragTarget(p, copy); };
    handlers.ownPadDrop = [this](const VSTGUI::CPoint &p, bool copy) { return HandleOwnPadDrop(p, copy); };
    handlers.loadDocument = [this](const std::string &path) { LoadDocumentFromFile(storage::PathFromUtf8(path)); };
    handlers.loadAudio = [this](int pad, const std::vector<std::string> &paths) {
        LoadFilesIntoPadAndAdopt(pad, paths);
    };
    handlers.trackAt = [](const VSTGUI::CPoint &p) {
        for (int track = 0; track < drumsmodel::kEngineCount; ++track) {
            if (DL::Engines::Tab(track).contains(p.x, p.y)) return track;
        }
        return -1;
    };
    handlers.highlightTrack = [this](int track) {
        if (drums_.dropTargetTrack == track) return;
        drums_.dropTargetTrack = track;
        if (engineTabs_ != nullptr) engineTabs_->invalid();
    };
    handlers.loadTrack = [this](const std::string &path, int track) {
        LoadTrackFile(storage::PathFromUtf8(path), -1, track);
    };
    handlers.patternAt = [this](const VSTGUI::CPoint &p) {
        if (drums_.mixerVisible || !DL::Sequencer::kPlate.contains(p.x, p.y)) return -1;
        for (int index = 0; index < drumsmodel::kPatternsPerEngine; ++index) {
            if (DL::Sequencer::PatternButton(index).contains(p.x, p.y)) return index;
        }
        return drums_.pattern.index;
    };
    handlers.highlightPattern = [this](int pattern) {
        if (drums_.dropTargetPattern == pattern) return;
        drums_.dropTargetPattern = pattern;
        if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
    };
    handlers.importMidi = [this](const std::string &path, int pattern) {
        ImportMidiFile(storage::PathFromUtf8(path), pattern);
    };
    handlers.ownPatternDragActive = [this]() { return patternDragSource_ >= 0; };
    handlers.ownPatternDragMove = [this](const VSTGUI::CPoint &p) { return UpdateOwnPatternDragTarget(p); };
    handlers.ownPatternDrop = [this](const VSTGUI::CPoint &p, bool copy) { return HandleOwnPatternDrop(p, copy); };
    auto *wrapper = new EditorDropTarget(frame, inner, std::move(handlers));
    // Owned by the attribute (beforeDelete forgets it with the frame).
    frame->setAttribute(kFrameDropTargetAttribute, static_cast<VSTGUI::IDropTarget *>(wrapper));
}

Steinberg::tresult PLUGIN_API OxoDrumsEditorViewWin::attached(void* parent,
                                                               Steinberg::FIDString type) {
    return VSTGUIEditor::attached(parent, type);
}

Steinberg::tresult PLUGIN_API OxoDrumsEditorViewWin::removed() {
    return VSTGUIEditor::removed();
}

Steinberg::tresult PLUGIN_API OxoDrumsEditorViewWin::onSize(Steinberg::ViewRect* newSize) {
    if (newSize == nullptr) {
        return Steinberg::kInvalidArgument;
    }
    if (newSize->getWidth() <= 0 || newSize->getHeight() <= 0) {
        return kResultTrue;
    }
    // NOT VSTGUIEditor::onSize: it does frame->setSize(PHYSICAL width/height)
    // while the frame still carries the PREVIOUS zoom transform, and CFrame::
    // setZoom then derives the design size as currentSize / oldZoom. Chained,
    // the canvas lands at design * (newZoom / oldZoom) * newZoom instead of
    // design * newZoom — every shrink leaves a frame narrower/shorter than the
    // host window, i.e. an unpainted band (and it is deterministic, so
    // maximize/restore reproduces the same gap). Left alone, the frame is
    // still design * oldZoom, from which setZoom recovers the design size
    // exactly.
    const bool changed = newSize->getWidth() != rect.getWidth();
    rect = *newSize;
    userZoom_ = std::clamp(ZoomForRect(rect, contentScale_, DesignHeight()),
                           kMinUserZoom, MaxUserZoom());
    // Saved: our zoom menu's resize (the zoom it asked for: hosts may round
    // its width by a pixel, Cubase 723 -> 722 at 125 %), the host's frame
    // dragged once the editor has settled and when the width changes
    // (Cubase repeats onSize at the same size while the mouse moves over its
    // window). Not a resize for a new scale factor, nor the host's own sizes.
    if (scaleResizeWidth_ >= 0 && std::abs(scaleResizeWidth_ - rect.getWidth()) <= 1) {
        scaleResizeWidth_ = -1;
    } else if (requestedWidth_ >= 0 && std::abs(requestedWidth_ - rect.getWidth()) <= 1) {
        requestedWidth_ = -1;
        SaveUserZoom(requestedZoom_);
    } else if (changed && frame != nullptr && NowMs() >= sizeSettledAtMs_) {
        SaveUserZoom(userZoom_);
    }
    if (frame != nullptr) {
        // Re-zoom instead of resize: the design canvas is fixed, only the
        // mapping to physical pixels changes.
        frame->setZoom(totalZoom());
    }
    return kResultTrue;
}

Steinberg::tresult PLUGIN_API OxoDrumsEditorViewWin::canResize() {
    return kResultTrue;
}

Steinberg::tresult PLUGIN_API OxoDrumsEditorViewWin::checkSizeConstraint(Steinberg::ViewRect* rect) {
    if (rect == nullptr) {
        return Steinberg::kInvalidArgument;
    }
    // Aspect-locked zoom: the requested width picks the zoom factor
    // (clamped, the upper bound being the UI max width preference), the height
    // follows the design aspect.
    const double factor = std::clamp(
        ((double)rect->getWidth() / contentScale_) / kDesignWidth,
        kMinUserZoom, MaxUserZoom());
    rect->right = rect->left + (Steinberg::int32)std::lround(
        kDesignWidth * factor * contentScale_);
    rect->bottom = rect->top + (Steinberg::int32)std::lround(
        DesignHeight() * factor * contentScale_);
    return kResultTrue;
}

void OxoDrumsEditorViewWin::onIdle() {
    // The host restored state while the editor is open (or the selected pad
    // moved / a document loaded without this editor's knowledge): re-adopt.
    if (hooks_.restoredBlobGeneration != nullptr &&
        hooks_.restoredBlobGeneration(hooks_.engine) != adoptedBlobGeneration_) {
        RestorePresetFromEngine();
    }
    PollDrums();
#if defined(_WIN32) || defined(__linux__)
    if (updateCheck_.Done()) UpdateCheckArrived();
#endif
#if defined(__linux__)
    linuxDialogs_.Poll();
    linuxDrag_.Poll();
    if (linuxDialogVeil_ != nullptr) linuxDialogVeil_->setActive(linuxDialogs_.Busy());
#endif
#if defined(_WIN32)
    {
        // The host back in front (or, bridged, this plug-in's own window):
        // a folder may have changed in Explorer meanwhile — a quiet re-list.
        DWORD pid = 0;
        if (const HWND foreground = GetForegroundWindow()) GetWindowThreadProcessId(foreground, &pid);
        const bool inFront = pid == GetCurrentProcessId();
        if (inFront && !processInFront_) RelistBrowser();
        processInFront_ = inFront;
    }
    if (sequencerPanel_ != nullptr || sceneBar_ != nullptr) {
        // Modifier keys reach no view while the pointer rests: polled here so
        // the gate grid's and scene drag's cursor follows them (the keyboard
        // state is global, whoever has the focus).
        VSTGUI::Modifiers modifiers;
        int bits = 0;
        if (GetAsyncKeyState(VK_SHIFT) & 0x8000) { bits |= 1; modifiers.add(VSTGUI::ModifierKey::Shift); }
        if (GetAsyncKeyState(VK_CONTROL) & 0x8000) { bits |= 2; modifiers.add(VSTGUI::ModifierKey::Control); }
        if (GetAsyncKeyState(VK_MENU) & 0x8000) { bits |= 4; modifiers.add(VSTGUI::ModifierKey::Alt); }
        if (bits != gateModifierBits_) {
            gateModifierBits_ = bits;
            if (sequencerPanel_ != nullptr) sequencerPanel_->ModifiersChanged(modifiers);
            if (sceneBar_ != nullptr) sceneBar_->ModifiersChanged(modifiers);
        }
    }
#elif defined(__linux__)
    if (frame != nullptr) {
        if (auto *platform = frame->getPlatformFrame()) {
            VSTGUI::Modifiers modifiers;
            if (platform->getCurrentModifiers(modifiers)) {
                const int bits = (modifiers.has(VSTGUI::ModifierKey::Shift) ? 1 : 0)
                               | (modifiers.has(VSTGUI::ModifierKey::Control) ? 2 : 0)
                               | (modifiers.has(VSTGUI::ModifierKey::Alt) ? 4 : 0);
                if (bits != gateModifierBits_) {
                    gateModifierBits_ = bits;
                    if (linuxDrag_.Active()) linuxDrag_.ModifiersChanged(frame, modifiers);
                    else {
                        if (sequencerPanel_ != nullptr) sequencerPanel_->ModifiersChanged(modifiers);
                        if (sceneBar_ != nullptr) sceneBar_->ModifiersChanged(modifiers);
                    }
                }
            }
        }
    }
#endif
    PollBrowserListing();
    // A deferred theme rebuild goes first (the request came from a view's own
    // mouse handler, see ApplyThemeToUi).
    if (uiRebuildPending_) {
        uiRebuildPending_ = false;
        RebuildUi();
    }
    const double nowMs = NowMs();
    if (hooks_.inputMeterDb) {
        inputMeterDb_ = hooks_.inputMeterDb(hooks_.engine);
        // Peak hold: the top level of the last half second (mac
        // `recInputMeterPeakDb`).
        if (inputMeterDb_ >= inputMeterPeakDb_ || nowMs - inputMeterPeakAtMs_ > 500.0) {
            inputMeterPeakDb_ = inputMeterDb_;
            inputMeterPeakAtMs_ = nowMs;
        }
    }
    // INPUT CHROME: a stored CHROME while the preference is OFF falls back to
    // OFF; status 5 = another instance turned the preference OFF.
    if (samplePreset_.recInputMode == kRecInputModeChrome) {
        if (chromeInputEnabled_ && hooks_.chromeInputStatus != nullptr
            && hooks_.chromeInputStatus(hooks_.engine) == 5) {
            chromeInputEnabled_ = storage::LoadPreferences().chromeInputEnabled;
            if (settingsDialog_ != nullptr) settingsDialog_->setChromeInputEnabled(chromeInputEnabled_);
        }
        if (!chromeInputEnabled_) DropChromeInputMode();
    }
    if (recMeter_ != nullptr) {
        recMeter_->setLevel(inputMeterDb_, inputMeterPeakDb_, samplePreset_.recInputMode != 0);
    }
    RefreshTopBar();
    PollFinishedCaptures();
    PollCaptureSync();
    PollVoicePlayheads();
    PollEditorMidiCapture();
    PollEqAnalyzer();
    if (eqView_ != nullptr && eqView_->isOpen()) eqView_->tick(nowMs);
    if (trackEqView_ != nullptr && trackEqView_->isOpen()) trackEqView_->tick(nowMs);
    if (delayEqView_ != nullptr && delayEqView_->isOpen()) delayEqView_->tick(nowMs);
    // MIDI learn: the moves the kernel made on its own, then the "a CC
    // arrived" token that assigns the armed element.
    PollMappedCCChanges();
    if (hooks_.documentRevision != nullptr && hooks_.documentRevision(hooks_.engine) != lastDocumentRevision_) {
        RefreshDocumentSummary();
        RefreshPattern();
    }
    PollLastCCSeen();
    if (lastChangedHideAtMs_ > 0.0 && NowMs() >= lastChangedHideAtMs_) {
        lastChangedHideAtMs_ = 0.0;
        if (lastChangedLabel_ != nullptr) lastChangedLabel_->clear();
    }
    // SAFETY NET for the two parked text fields: they are the EDITOR's views
    // sitting over a dialog's hole, so a dialog that closes by a path which
    // forgot to re-sync would leave a text box floating over the canvas. Two
    // bool checks a tick buys the invariant "no field outlives its dialog".
    if (modalPromptEdit_ != nullptr && modalPromptEdit_->isVisible() &&
        (modalDialog_ == nullptr || !modalDialog_->isOpen())) {
        SyncModalDialogField();
    }
    if (presetNameEdit_ != nullptr && presetNameEdit_->isVisible() &&
        (presetBrowser_ == nullptr || !presetBrowser_->isOpen())) {
        SyncPresetNameField();
    }
    // Initial window size: attach runs before there is a plugFrame to resize,
    // so the first tick after attach is the first chance to ask the host for
    // the design-fit window (kept from Sample, where the height depended on
    // the document).
    if (!initialSizeSynced_) {
        initialSizeSynced_ = true;
        requestHostResize(kDesignWidth, DesignHeight());
    }
    SavePendingEditorWidth(/*now*/ false);
}

// width/height in DESIGN units; the host gets physical pixels (the user
// zoom is preserved through the aspect-locked checkSizeConstraint).
void OxoDrumsEditorViewWin::requestHostResize(double width, double height, int* pendingWidth) {
    if (plugFrame == nullptr) {
        return;
    }
    Steinberg::ViewRect newRect(
        0, 0, static_cast<Steinberg::int32>(std::lround(width * totalZoom())),
        static_cast<Steinberg::int32>(std::lround(height * totalZoom())));
    checkSizeConstraint(&newRect);
    // Set before the call: hosts answer with onSize from inside it.
    if (pendingWidth != nullptr) *pendingWidth = newRect.getWidth();
    if (plugFrame->resizeView(this, &newRect) != Steinberg::kResultOk && pendingWidth != nullptr) {
        *pendingWidth = -1;
    }
}

// A user resize: this instance's size (session, LOGICAL = design * zoom,
// DPI-independent, the mac's unit) at once; the user's last one (where a new
// instance starts) once the resizes stop.
void OxoDrumsEditorViewWin::SaveUserZoom(double zoom) {
    zoom = std::clamp(zoom, kMinUserZoom, MaxUserZoom());
    if (engine_ != nullptr) engine_->SetLastEditorSize(kDesignWidth * zoom, DesignHeight() * zoom);
    pendingPreferenceWidth_ = (int)std::lround(kDesignWidth * zoom);
    pendingPreferenceAtMs_ = NowMs() + kSizeSaveDelayMs;
}

void OxoDrumsEditorViewWin::SavePendingEditorWidth(bool now) {
    if (pendingPreferenceWidth_ <= 0 || (!now && NowMs() < pendingPreferenceAtMs_)) return;
    storage::Preferences preferences = storage::LoadPreferences();
    preferences.editorWidth = pendingPreferenceWidth_;
    storage::SavePreferences(preferences);
    pendingPreferenceWidth_ = 0;
}

void OxoDrumsEditorViewWin::LoadDefaultModel() {
    const char *defaultSampleJson = R"JSON({"format": "oxo_simple_preset", "version": 1})JSON";
    std::string unsupported;
    DecodeSamplePreset(reinterpret_cast<const std::uint8_t *>(defaultSampleJson),
                       std::strlen(defaultSampleJson), samplePreset_, unsupported);
}

// ---- Undo / redo -------------------------------------------------------------
//
// See the HistoryEntry comment in the header for the shape of the timeline.
// Everything here is a no-op while paused (HistoryPause) — that is what keeps
// adoption, loads and the restore itself out of it.

OxoDrumsEditorViewWin::HistoryEntry OxoDrumsEditorViewWin::CaptureHistoryEntry() {
    HistoryEntry entry;
    // The audio is MOVED aside for the copy and moved straight back: copying
    // the document with it and clearing afterwards would duplicate every blob
    // on every commit — i.e. on every drag tick.
    std::array<std::vector<std::uint8_t>, (std::size_t)oxo::sampler::kSlotCount> stash;
    for (std::size_t slot = 0; slot < samplePreset_.slots.size(); ++slot) {
        auto &data = samplePreset_.slots[slot].sampleData;
        // The blob is shared, not copied — but only re-shared when the slot's
        // audio actually changed (id + byte count is the mac's own signature).
        if (data.empty()) {
            audioRefs_[slot].reset();
            audioRefIds_[slot].clear();
        } else if (audioRefs_[slot] == nullptr || audioRefs_[slot]->size() != data.size() ||
                   audioRefIds_[slot] != samplePreset_.slots[slot].sampleID) {
            audioRefs_[slot] = std::make_shared<const std::vector<std::uint8_t>>(data);
            audioRefIds_[slot] = samplePreset_.slots[slot].sampleID;
        }
        entry.audio[slot] = audioRefs_[slot];
        stash[slot] = std::move(data);
        data.clear();
        // The round-robin layers' blobs, the same way (keyed on the layer's
        // sample id: a removed layer drops its ref, a new one gets its own).
        auto &layers = samplePreset_.slots[slot].sampleLayers;
        std::vector<LayerAudioRef> refs;
        for (auto &layer : layers) {
            LayerAudioRef ref;
            ref.sampleID = layer.sampleID;
            for (const LayerAudioRef &known : layerAudioRefs_[slot]) {
                if (known.sampleID == layer.sampleID && known.data != nullptr &&
                    known.data->size() == layer.sampleData.size()) {
                    ref.data = known.data;
                    break;
                }
            }
            if (ref.data == nullptr) ref.data = std::make_shared<const std::vector<std::uint8_t>>(layer.sampleData);
            entry.layerAudio[slot].push_back(ref.data);
            refs.push_back(std::move(ref));
        }
        layerAudioRefs_[slot] = std::move(refs);
    }
    std::array<std::vector<std::vector<std::uint8_t>>, (std::size_t)oxo::sampler::kSlotCount> layerStash;
    for (std::size_t slot = 0; slot < samplePreset_.slots.size(); ++slot) {
        for (auto &layer : samplePreset_.slots[slot].sampleLayers) {
            layerStash[slot].push_back(std::move(layer.sampleData));
            layer.sampleData.clear();
        }
    }
    entry.sample = samplePreset_;
    for (std::size_t slot = 0; slot < samplePreset_.slots.size(); ++slot) {
        samplePreset_.slots[slot].sampleData = std::move(stash[slot]);
        auto &layers = samplePreset_.slots[slot].sampleLayers;
        for (std::size_t k = 0; k < layers.size() && k < layerStash[slot].size(); ++k) {
            layers[k].sampleData = std::move(layerStash[slot][k]);
        }
    }
    return entry;
}

// Restores DOCUMENT state only: the REC input trio is session state and stays
// where the user put it (the mac keeps it out of its snapshots the same way).
void OxoDrumsEditorViewWin::RestoreHistoryEntry(const HistoryEntry &entry) {
    HistoryPause pause(*this);
    bool audioChanged = false;
    for (std::size_t slot = 0; slot < audioRefs_.size(); ++slot) {
        if (audioRefs_[slot] != entry.audio[slot]) audioChanged = true;
        if (layerAudioRefs_[slot].size() != entry.layerAudio[slot].size()) audioChanged = true;
        for (std::size_t k = 0; k < layerAudioRefs_[slot].size() && k < entry.layerAudio[slot].size(); ++k) {
            if (layerAudioRefs_[slot][k].data != entry.layerAudio[slot][k]) audioChanged = true;
        }
    }
    // REC input/monitor are SESSION state riding on the preset (mac
    // `withLiveInputConfig`): the history must never move them.
    const int liveInputMode = samplePreset_.recInputMode;
    const int liveInputGain = samplePreset_.recInputGain;
    const int liveMonitorLevel = samplePreset_.recMonitorLevel;
    samplePreset_ = entry.sample;
    samplePreset_.recInputMode = liveInputMode;
    samplePreset_.recInputGain = liveInputGain;
    samplePreset_.recMonitorLevel = liveMonitorLevel;
    for (std::size_t slot = 0; slot < samplePreset_.slots.size(); ++slot) {
        if (entry.audio[slot] != nullptr) {
            samplePreset_.slots[slot].sampleData = *entry.audio[slot];
        }
        audioRefs_[slot] = entry.audio[slot];
        audioRefIds_[slot] = samplePreset_.slots[slot].sampleID;
        auto &layers = samplePreset_.slots[slot].sampleLayers;
        layerAudioRefs_[slot].clear();
        for (std::size_t k = 0; k < layers.size(); ++k) {
            std::shared_ptr<const std::vector<std::uint8_t>> blob;
            if (k < entry.layerAudio[slot].size()) blob = entry.layerAudio[slot][k];
            if (blob != nullptr) layers[k].sampleData = *blob;
            layerAudioRefs_[slot].push_back({layers[k].sampleID, blob});
        }
    }
    presetSizeSignature_.clear();
    waveformSourceKey_.clear();
    // Decoding six embedded takes is expensive; only a step that actually
    // moved the audio (slot copy / clear / a document load) needs it.
    if (audioChanged) LoadSamplesIntoEngine();
    ApplySampleConfigToEngine();
    PushRecInputConfig();
    RefreshAll();
    RefreshUndoRedoChips();
}

void OxoDrumsEditorViewWin::CommitHistory() {
    if (historyPaused_ > 0) return;
    if (history_.empty()) {
        // No baseline yet (an edit before the first ResetHistory): make the
        // pre-edit state unreachable rather than mis-ordered.
        history_.push_back(CaptureHistoryEntry());
        historyIndex_ = 0;
        lastHistoryCommitMs_ = NowMs();
        RefreshUndoRedoChips();
        return;
    }
    history_.resize(historyIndex_ + 1); // a new edit drops the redo tail
    const double now = NowMs();
    if (historyIndex_ > 0 && now - lastHistoryCommitMs_ < kHistoryCoalesceMs) {
        // Inside the coalescing window: the drag keeps rewriting ITS step.
        history_[historyIndex_] = CaptureHistoryEntry();
    } else {
        history_.push_back(CaptureHistoryEntry());
        historyIndex_ = history_.size() - 1;
        // A NEW panel step takes its place in the unified timeline.
        PushUndoMarker(HistoryHalf::kPanel);
    }
    lastHistoryCommitMs_ = now;
    TrimHistory();
    RefreshUndoRedoChips();
}

void OxoDrumsEditorViewWin::ResetHistory() {
    history_.clear();
    history_.push_back(CaptureHistoryEntry());
    historyIndex_ = 0;
    lastHistoryCommitMs_ = 0.0;
    DropPanelMarkers();
    RefreshUndoRedoChips();
}

// What the history costs ON TOP of the current document (mac
// `historyAudioBytes`): shared blobs count ONCE, and a blob the live preset
// still holds is free — dropping steps would not release it.
std::size_t OxoDrumsEditorViewWin::HistoryAudioBytes() const {
    std::vector<const void *> seen;
    for (const auto &blob : audioRefs_) {
        if (blob != nullptr) seen.push_back(blob.get());
    }
    for (const auto &refs : layerAudioRefs_) {
        for (const LayerAudioRef &ref : refs) {
            if (ref.data != nullptr) seen.push_back(ref.data.get());
        }
    }
    std::size_t bytes = 0;
    const auto count = [&](const std::shared_ptr<const std::vector<std::uint8_t>> &blob) {
        if (blob == nullptr) return;
        if (std::find(seen.begin(), seen.end(), blob.get()) != seen.end()) return;
        seen.push_back(blob.get());
        bytes += blob->size();
    };
    for (const HistoryEntry &entry : history_) {
        for (const auto &blob : entry.audio) count(blob);
        for (const auto &layers : entry.layerAudio) {
            for (const auto &blob : layers) count(blob);
        }
    }
    return bytes;
}

// mac `historySize.text` / `.level`: silent while small, shown from half the
// limit and red once the oldest steps are about to be dropped. The EDIT
// (waveform) dialog header is where the mac puts it — nothing draws it here
// until that dialog is ported.
std::string OxoDrumsEditorViewWin::HistorySizeText() const {
    const std::size_t bytes = HistoryAudioBytes();
    char text[64];
    if (bytes >= 1000000) {
        std::snprintf(text, sizeof(text), "undo/redo %.1f MB", (double)bytes / 1000000.0);
    } else {
        std::snprintf(text, sizeof(text), "undo/redo %.0f KB", (double)bytes / 1000.0);
    }
    return text;
}

OxoDrumsEditorViewWin::HistorySizeLevel OxoDrumsEditorViewWin::HistorySizeLevelNow() const {
    const std::size_t bytes = HistoryAudioBytes();
    if (bytes >= kHistoryAudioByteCritical) return HistorySizeLevel::kCritical;
    if (bytes >= kHistoryAudioByteWarning) return HistorySizeLevel::kWarning;
    return HistorySizeLevel::kQuiet;
}

// mac `clearHistory`: the CURRENT state stays, everything around it goes.
void OxoDrumsEditorViewWin::ClearHistory() {
    ResetHistory();
}

// Depth first, then the audio budget.
void OxoDrumsEditorViewWin::TrimHistory() {
    const auto dropOldest = [this]() {
        history_.erase(history_.begin());
        if (historyIndex_ > 0) --historyIndex_;
    };
    while (history_.size() > kHistoryDepthLimit + 1 && historyIndex_ > 0) dropOldest();
    while (historyIndex_ > 0 && HistoryAudioBytes() > kHistoryAudioByteLimit) dropOldest();
}

void OxoDrumsEditorViewWin::UndoEdit() {
    if (!CanUndo()) return;
    --historyIndex_;
    RestoreHistoryEntry(history_[historyIndex_]);
    lastHistoryCommitMs_ = 0.0; // the next edit starts a fresh step
}

void OxoDrumsEditorViewWin::RedoEdit() {
    if (!CanRedo()) return;
    ++historyIndex_;
    RestoreHistoryEntry(history_[historyIndex_]);
    lastHistoryCommitMs_ = 0.0;
}

void OxoDrumsEditorViewWin::RefreshUndoRedoChips() {
    if (undoChip_ != nullptr) undoChip_->setContentDimmed(!CanUndoUnified());
    if (redoChip_ != nullptr) redoChip_->setContentDimmed(!CanRedoUnified());
}

// ---- Unified history (DrumsStore "ONE timeline over two stacks") -------------------

void OxoDrumsEditorViewWin::PushUndoMarker(HistoryHalf half) {
    undoMarkers_.push_back(half);
    redoMarkers_.clear();
    RefreshUndoRedoChips();
}

// After any engine-side edit: a new engine step gets its marker (coalesced
// edits push none); an emptied engine stack drops its markers. The PUSH
// COUNT, not the depth: a full stack / an audio-budget trim keeps or shrinks
// the depth on a push.
void OxoDrumsEditorViewWin::NoteEngineEdit() {
    const int pushes = hooks_.historyPushCount != nullptr ? (int)hooks_.historyPushCount(hooks_.engine) : 0;
    if (pushes != knownEnginePushCount_) PushUndoMarker(HistoryHalf::kEngine);
    const int depth = hooks_.historyUndoDepth != nullptr ? (int)hooks_.historyUndoDepth(hooks_.engine) : 0;
    if (depth == 0) {
        undoMarkers_.erase(std::remove(undoMarkers_.begin(), undoMarkers_.end(), HistoryHalf::kEngine), undoMarkers_.end());
    }
    knownEnginePushCount_ = pushes;
    RefreshUndoRedoChips();
}

// The panel dropped its history (a pad selection, a load): its markers go.
void OxoDrumsEditorViewWin::DropPanelMarkers() {
    undoMarkers_.erase(std::remove(undoMarkers_.begin(), undoMarkers_.end(), HistoryHalf::kPanel), undoMarkers_.end());
    redoMarkers_.erase(std::remove(redoMarkers_.begin(), redoMarkers_.end(), HistoryHalf::kPanel), redoMarkers_.end());
    RefreshUndoRedoChips();
}

bool OxoDrumsEditorViewWin::CanUndoUnified() const {
    const bool panel = std::find(undoMarkers_.begin(), undoMarkers_.end(), HistoryHalf::kPanel) != undoMarkers_.end() && CanUndo();
    const bool engine = std::find(undoMarkers_.begin(), undoMarkers_.end(), HistoryHalf::kEngine) != undoMarkers_.end()
        && hooks_.historyUndoDepth != nullptr && hooks_.historyUndoDepth(hooks_.engine) > 0;
    return panel || engine;
}

bool OxoDrumsEditorViewWin::CanRedoUnified() const {
    const bool panel = std::find(redoMarkers_.begin(), redoMarkers_.end(), HistoryHalf::kPanel) != redoMarkers_.end() && CanRedo();
    const bool engine = std::find(redoMarkers_.begin(), redoMarkers_.end(), HistoryHalf::kEngine) != redoMarkers_.end()
        && hooks_.historyCanRedo != nullptr && hooks_.historyCanRedo(hooks_.engine) != 0;
    return panel || engine;
}

void OxoDrumsEditorViewWin::UndoUnified() {
    while (!undoMarkers_.empty()) {
        const HistoryHalf marker = undoMarkers_.back();
        undoMarkers_.pop_back();
        if (marker == HistoryHalf::kPanel) {
            if (!CanUndo()) continue;
            UndoEdit();
        } else {
            if (hooks_.historyUndo == nullptr || hooks_.historyUndoDepth == nullptr || hooks_.historyUndoDepth(hooks_.engine) <= 0) continue;
            // The panel's pending edits belong to the document as it is now.
            PushPresetBlobNow();
            if (hooks_.historyUndo(hooks_.engine) == 0) continue;
            AdoptEngineDocumentChanges();
            RefreshPattern();
            SyncPanelSlotParamsFromEngine();
        }
        redoMarkers_.push_back(marker);
        RefreshUndoRedoChips();
        return;
    }
    RefreshUndoRedoChips();
}

void OxoDrumsEditorViewWin::RedoUnified() {
    while (!redoMarkers_.empty()) {
        const HistoryHalf marker = redoMarkers_.back();
        redoMarkers_.pop_back();
        if (marker == HistoryHalf::kPanel) {
            if (!CanRedo()) continue;
            RedoEdit();
        } else {
            if (hooks_.historyRedo == nullptr || hooks_.historyCanRedo == nullptr || hooks_.historyCanRedo(hooks_.engine) == 0) continue;
            PushPresetBlobNow();
            if (hooks_.historyRedo(hooks_.engine) == 0) continue;
            AdoptEngineDocumentChanges();
            RefreshPattern();
            SyncPanelSlotParamsFromEngine();
        }
        undoMarkers_.push_back(marker);
        RefreshUndoRedoChips();
        return;
    }
    RefreshUndoRedoChips();
}

// Read-only adoption of whatever the engine is currently playing. Never
// pushes anything back — a decode failure just leaves the defaults in the
// UI while the engine keeps playing the restored state.
void OxoDrumsEditorViewWin::AdoptEngineState() {
    LoadDefaultModel();
    if (hooks_.restoredBlobGeneration != nullptr) {
        adoptedBlobGeneration_ = hooks_.restoredBlobGeneration(hooks_.engine);
    }
    if (hooks_.presetBlobSize != nullptr && hooks_.copyPresetBlob != nullptr) {
        const std::int32_t size = hooks_.presetBlobSize(hooks_.engine);
        if (size > 0) {
            std::vector<std::uint8_t> blob((std::size_t)size);
            const std::int32_t copied = hooks_.copyPresetBlob(hooks_.engine, blob.data(), size);
            if (copied > 0) {
                blob.resize((std::size_t)copied);
                // The document is the bare SamplePreset JSON (Simple has no
                // wrapper). NOTHING is pushed here — the restored session
                // must keep playing exactly as it is until the user edits.
                std::string unsupported;
                oxo::sampler::SamplePresetDoc loaded;
                if (oxo::sampler::DecodeSamplePreset(blob.data(), blob.size(), loaded,
                                                     unsupported) ==
                    oxo::sampler::SamplePresetDecodeStatus::kSuccess) {
                    samplePreset_ = loaded;
                    samplePreset_.themeId.clear();
                }
            }
        }
    }
    // Session theme id from the host chunk tail (never inside the .oxd blob).
    std::string sessionThemeId;
    if (hooks_.sessionThemeIdSize != nullptr && hooks_.copySessionThemeId != nullptr) {
        const std::int32_t themeSize = hooks_.sessionThemeIdSize(hooks_.engine);
        if (themeSize > 0) {
            std::string buf((std::size_t)themeSize, '\0');
            const std::int32_t copied = hooks_.copySessionThemeId(
                hooks_.engine, reinterpret_cast<std::uint8_t *>(buf.data()), themeSize);
            if (copied > 0) {
                buf.resize((std::size_t)copied);
                sessionThemeId = std::move(buf);
            }
        }
    }
    ApplySessionTheme(sessionThemeId);
    if (hooks_.setSessionThemeId != nullptr) {
        const std::string id = ThemeId();
        hooks_.setSessionThemeId(hooks_.engine, id.c_str());
    }
    presetSizeSignature_.clear();
}

std::string OxoDrumsEditorViewWin::BuildDocumentJSON(bool hostBlob) const {
    if (!hostBlob) return oxo::sampler::EncodeSamplePresetJSON(samplePreset_);
    // `theme_id` rides the host blob only (session state, like the REC fields).
    oxo::sampler::SamplePresetDoc withTheme = samplePreset_;
    withTheme.themeId = ThemeId();
    return oxo::sampler::EncodeSamplePresetJSON(withTheme);
}

// The sampler half's write chokepoint — and, with it, half of the undo
// timeline (see CommitHistory).
void OxoDrumsEditorViewWin::ApplySampleConfigToEngine() {
    if (hooks_.applyConfig != nullptr) {
        // The Simple-shaped buffer: the engine patches it into the selected
        // pad of its live 64-pad config (DocumentHost::PatchSelectedPadConfig).
        const std::vector<std::int32_t> buffer = EncodePanelConfigBuffer();
        hooks_.applyConfig(hooks_.engine, buffer.data(), (std::int32_t)buffer.size());
    }
    ReportParameterEdits(/*silent*/ false);
    CommitHistory();
}

// Mirrors Shared/EngineConfigBuffer.swift's encode(_:) for ONE slot:
// [mode, master dB] + the 82 slot fields (Simple's 78 + the EQ LFO pair +
// the EQ LOW CUT pair), the order DocumentHost::kSimple*Field counts on.
std::vector<std::int32_t> OxoDrumsEditorViewWin::EncodePanelConfigBuffer() const {
    const oxo::sampler::SamplePresetSlotDoc &slot = samplePreset_.slots[0];
    std::vector<std::int32_t> v;
    v.reserve(84);
    v.push_back((std::int32_t)samplePreset_.mode);
    v.push_back((std::int32_t)samplePreset_.masterOutputDb);
    v.push_back((std::int32_t)slot.sampleLengthSmpl);
    v.push_back((std::int32_t)slot.sampleStartSmpl);
    v.push_back((std::int32_t)slot.sampleEndSmpl);
    v.push_back((std::int32_t)slot.sampleStartPm);
    v.push_back((std::int32_t)slot.sampleEndPm);
    v.push_back((std::int32_t)slot.sampleLoopPm);
    v.push_back((std::int32_t)slot.sampleStartOffsetSmpl);
    v.push_back((std::int32_t)slot.sampleEndOffsetSmpl);
    v.push_back((std::int32_t)slot.sampleLoopOffsetSmpl);
    v.push_back((std::int32_t)slot.sampleGainDb);
    v.push_back((std::int32_t)slot.loopMode);
    v.push_back((std::int32_t)slot.loopCrossfadePerc);
    v.push_back((std::int32_t)slot.randomStartPerc);
    v.push_back(slot.mute ? 1 : 0);
    v.push_back(slot.solo ? 1 : 0);
    v.push_back((std::int32_t)slot.rootKey);
    v.push_back((std::int32_t)slot.octave);
    v.push_back((std::int32_t)slot.coarse);
    v.push_back((std::int32_t)slot.fine);
    v.push_back((std::int32_t)slot.lfoRate);
    v.push_back((std::int32_t)slot.lfoDepth);
    v.push_back((std::int32_t)slot.lfoDelay);
    v.push_back((std::int32_t)slot.lfoTarget);
    v.push_back((std::int32_t)slot.lfoPhaseMode);
    v.push_back((std::int32_t)slot.filterHpf);
    v.push_back((std::int32_t)slot.filterGain);
    v.push_back((std::int32_t)slot.filterLpf);
    v.push_back((std::int32_t)slot.filterVelToEnv);
    v.push_back((std::int32_t)slot.filterHpfReso);
    v.push_back((std::int32_t)slot.filterLpfReso);
    v.push_back((std::int32_t)slot.envAttack);
    v.push_back((std::int32_t)slot.envRelease);
    v.push_back((std::int32_t)slot.outputSpread);
    v.push_back((std::int32_t)slot.outputPan);
    v.push_back((std::int32_t)slot.outputLevel);
    v.push_back((std::int32_t)slot.channel);
    v.push_back((std::int32_t)slot.key);
    v.push_back((std::int32_t)slot.velToLevel);
    v.push_back((std::int32_t)slot.synthVoiceMode);
    v.push_back((std::int32_t)slot.portamentoTime);
    v.push_back((std::int32_t)slot.output);
    v.push_back((std::int32_t)slot.envDecay);
    v.push_back((std::int32_t)slot.envSustain);
    v.push_back((std::int32_t)slot.filterEnv);
    v.push_back((std::int32_t)slot.filterKeyToLpf);
    v.push_back(slot.filterBypass ? 1 : 0);
    v.push_back((std::int32_t)slot.sampleSingleCycleSmpl);
    v.push_back((std::int32_t)slot.chorusMode);
    v.push_back((std::int32_t)slot.filterLpfSlopeDb);
    v.push_back(slot.eqOn ? 1 : 0);
    v.push_back(slot.filterHighQuality ? 1 : 0);
    v.push_back((std::int32_t)slot.polyVoiceCount);
    v.push_back((std::int32_t)slot.outputSampleDelay);
    v.push_back((std::int32_t)slot.filterBassComp);
    for (const oxo::sampler::EqBandConfig &band : slot.eqBands) {
        v.push_back(band.on ? 1 : 0);
        v.push_back((std::int32_t)band.freqDeciHz);
        v.push_back((std::int32_t)band.gainDeciDb);
        v.push_back((std::int32_t)band.qMilli);
    }
    v.push_back((std::int32_t)slot.filterEnvSource);
    v.push_back((std::int32_t)slot.env2Attack);
    v.push_back((std::int32_t)slot.env2Decay);
    v.push_back((std::int32_t)slot.env2Sustain);
    v.push_back((std::int32_t)slot.env2Release);
    v.push_back((std::int32_t)slot.analog);
    v.push_back((std::int32_t)slot.eqGainDeciDb);
    v.push_back(slot.oneShot ? 1 : 0);
    v.push_back((std::int32_t)slot.eqLfoSpeed);
    v.push_back((std::int32_t)slot.eqLfoDepth);
    v.push_back(slot.eqLowCutOn ? 1 : 0);
    v.push_back((std::int32_t)slot.eqLowCutFreqDeciHz);
    return v;
}

// AUTOMATION RECORDING: a control the user moves has to reach the host as a
// parameter gesture, and this editor drives the document, not parameters — so
// diff against what the host was last told (mac bridge: reportParameterEdits,
// same rule). A DOCUMENT-SCALE change (preset load, Initialize, slot
// clear/paste, adoption) moves many values at once and is adopted SILENTLY:
// "host wins" on load, and a load must never write a hundred parameter changes
// into a host that may be recording automation. Two values at a time is the
// cut — no single control edit moves more.
void OxoDrumsEditorViewWin::ReportParameterEdits(bool silent) {
    struct Change {
        int slot;
        int element;
        int value;
    };
    std::vector<Change> changes;
    for (int slot = 0; slot < oxo::sampler::kSlotCount; ++slot) {
        if ((std::size_t)slot >= samplePreset_.slots.size()) break;
        for (int element = 0; element < oxo::sampler::kMidiMapElementCount; ++element) {
            if (oxo::sampler::IsAbsoluteMidiMapElement(element)
                || oxo::sampler::IsPadSendMidiMapElement(element)) continue; // sends: the document engine reports them
            const int value = MidiLearnSlotValue(samplePreset_.slots[(std::size_t)slot], element);
            if (reportedElementValues_[(std::size_t)slot][(std::size_t)element] == value) continue;
            reportedElementValues_[(std::size_t)slot][(std::size_t)element] = value;
            changes.push_back({slot, element, value});
        }
    }
    // Not a user edit (or too many at once): silent value sync, so the
    // controller keeps mirroring the document (mac bridge has the why).
    const bool asEdits = !silent && changes.size() <= kMaxReportedParameterEdits;
    auto send = asEdits ? hooks_.sendParameterEdit : hooks_.syncParameterValue;
    if (send == nullptr) return;
    for (const Change &change : changes) {
        send(hooks_.engine, (std::int32_t)change.slot,
             (std::int32_t)change.element, (std::int32_t)change.value);
    }
}

// Decode + push every embedded sample. Only for whole-document loads (the
// preset dialog) — never per-edit, and never on open (the headless restore
// already loaded them).
void OxoDrumsEditorViewWin::LoadSamplesIntoEngine() {
    LoadSlotSampleIntoEngine(0);
}

// One slot's embedded audio, decoded and pushed. An empty slot pushes nothing:
// its config says it has no frames, so whatever the kernel still holds for it
// is never read.
void OxoDrumsEditorViewWin::LoadSlotSampleIntoEngine(int slot, bool inPlace) {
    if (hooks_.loadSlotSample == nullptr) return;
    if (slot < 0 || (std::size_t)slot >= samplePreset_.slots.size()) return;
    const auto &slotDoc = samplePreset_.slots[(std::size_t)slot];
    // OXO DRUMS: the panel's slot IS the visible round-robin layer of the
    // selected pad (the engine's PanelLoadSlotSample lands it there); the
    // other layers never travel through the panel.
    const auto &data = slotDoc.sampleData;
    if (data.empty()) return;
    auto decoded = oxo::sampler::SampleWaveCodec::Decode(data);
    if (!decoded) return;
    const std::vector<float> floats = oxo::sampler::SampleWaveCodec::FloatSamples(*decoded);
    hooks_.loadSlotSample(hooks_.engine, (std::int32_t)slot, floats.data(),
                          (std::int32_t)floats.size(), (double)decoded->sampleRate,
                          (std::int32_t)decoded->channels, inPlace ? 1 : 0);
}

// The REC section's three values live in the preset (host sessions restore
// them) but are pushed to the kernel as one config call, like the mac store.
void OxoDrumsEditorViewWin::PushRecInputConfig() {
    if (hooks_.setInputCaptureConfig == nullptr) return;
    // INPUT CHROME never reaches the engine while the preference is OFF.
    const int inputMode = samplePreset_.recInputMode == kRecInputModeChrome && !chromeInputEnabled_
        ? kRecInputModeOff : samplePreset_.recInputMode;
    hooks_.setInputCaptureConfig(hooks_.engine, inputMode,
                                 samplePreset_.recInputGain, samplePreset_.recMonitorLevel);
}

// The panel's ONE slot ("slot 0" = the SELECTED PAD, mapped by the engine).
oxo::sampler::SamplePresetSlotDoc &OxoDrumsEditorViewWin::selectedSlot() {
    return samplePreset_.slots[0];
}

const oxo::sampler::SamplePresetSlotDoc &OxoDrumsEditorViewWin::selectedSlot() const {
    return samplePreset_.slots[0];
}

// ---- Round-robin sample layers --------------------------------------------------
//
// OXO DRUMS keeps the layer set ENGINE-SIDE: the panel shows the VISIBLE
// layer as its slot (the engine's SimplePresetJSON hands it that way), the
// summary carries the set's size / names / visible index. The chips hand
// the gesture to the engine and re-adopt.

int OxoDrumsEditorViewWin::SummaryLayerCount() const {
    const drumsmodel::PadInfo &pad = drums_.summary.Pad(drums_.summary.selectedPad);
    return pad.layerCount > 0 ? pad.layerCount : (pad.hasSample ? 1 : 0);
}

int OxoDrumsEditorViewWin::SummaryVisibleLayer() const {
    return drums_.summary.Pad(drums_.summary.selectedPad).visibleLayer;
}

int OxoDrumsEditorViewWin::VisibleSampleLayer() const { return 0; }

int OxoDrumsEditorViewWin::SelectedSlotLayerCount() const { return SummaryLayerCount(); }

std::vector<std::string> OxoDrumsEditorViewWin::SelectedSlotLayerNames() const {
    const drumsmodel::PadInfo &pad = drums_.summary.Pad(drums_.summary.selectedPad);
    if (pad.layerCount > 1) return pad.layerNames;
    std::vector<std::string> names;
    if (pad.hasSample) names.push_back(pad.name);
    return names;
}

const std::vector<std::uint8_t> &OxoDrumsEditorViewWin::VisibleLayerData() const {
    return selectedSlot().sampleData;
}

const std::string &OxoDrumsEditorViewWin::VisibleLayerSampleID() const {
    return selectedSlot().sampleID;
}

// The `n/N` chip: one row per layer, the visible one lit, BESIDE the chip
// (mac `openLayerMenu`: right of it, bottom edges lined up).
void OxoDrumsEditorViewWin::OpenLayerMenu(const VSTGUI::CRect &chipRect) {
    if (dropdown_ == nullptr) return;
    const std::vector<std::string> names = SelectedSlotLayerNames();
    if (names.size() < 2) return;
    std::vector<winui::DropdownList::Item> items;
    const int visible = SummaryVisibleLayer();
    for (std::size_t i = 0; i < names.size(); ++i) {
        items.push_back({std::to_string(i + 1) + "  " + names[i], (int)i == visible});
    }
    dropdownKind_ = DropdownKind::kLayer;
    winui::DropdownList::Layout layout;
    layout.width = 260.0;
    layout.opensUpward = true;
    layout.offsetX = chipRect.getWidth() / kDropdownScale + 6.0;
    layout.offsetY = chipRect.getHeight() / kDropdownScale + 6.0; // DropdownList::kGap
    dropdown_->setAccent(winui::T.dialogAccent);
    dropdown_->show(chipRect, std::move(items), layout);
}

// Show layer `layer` and make it the pad's next trigger (engine side; the
// panel reloads its view through the generation bump).
void OxoDrumsEditorViewWin::SelectSampleLayer(int layer) {
    if (hooks_.setPadVisibleLayer == nullptr) return;
    EndWaveformAudition();
    PushPresetBlobNow();
    hooks_.setPadVisibleLayer(hooks_.engine, drums_.summary.SelectedSlot(), layer);
    AdoptEngineDocumentChanges();
    ShowLastChanged("LAYER", std::to_string(SummaryVisibleLayer() + 1) + "/" + std::to_string(SummaryLayerCount()));
}

// `-`: the visible layer leaves the set (the last one is not removable —
// that is Clear).
void OxoDrumsEditorViewWin::RemoveVisibleSampleLayer() {
    if (hooks_.removePadSampleLayer == nullptr || SummaryLayerCount() < 2) return;
    EndWaveformAudition();
    PushPresetBlobNow();
    hooks_.removePadSampleLayer(hooks_.engine, drums_.summary.SelectedSlot(), -1);
    AdoptEngineDocumentChanges();
}

// A WAV / AIFF file -> the engine's RIFF blob (AIFF converted); a take longer
// than the import cap is clipped. False = not a format this build reads.
bool OxoDrumsEditorViewWin::ReadSampleFileBlob(const std::filesystem::path &path, std::vector<std::uint8_t> &wav,
                                               int &frameCount, bool &truncated) {
    truncated = false;
    const std::optional<oxo::drums::SampleFileAudio> audio = oxo::drums::ReadSampleFile(storage::GenericPath(path));
    if (!audio) return false;
    const int channels = std::max(audio->decoded.channels, 1);
    const int frames = audio->decoded.FrameCount();
    const int cap = (int)std::lround((double)oxo::sampler::kImportMaxSeconds * std::max((double)audio->decoded.sampleRate, 1.0));
    if (frames <= cap) {
        wav = audio->wav;
        frameCount = frames;
        return true;
    }
    std::vector<float> clipped(audio->decoded.samples.begin(),
                               audio->decoded.samples.begin() + (std::size_t)cap * (std::size_t)channels);
    wav = oxo::sampler::SampleWaveCodec::WavData(clipped, audio->decoded.sampleRate, channels);
    frameCount = cap;
    truncated = true;
    return true;
}

// Audio files onto a pad (the Browser, a drop): a WAV / AIFF is REFERENCED
// in place by the engine (`loadPadSampleFile`); anything else is converted
// here and handed as a blob the engine writes to `$LIBRARY/User/Generated/Imported`. The ones
// that read neither way are reported once. False = nothing landed.
bool OxoDrumsEditorViewWin::LoadFilesIntoPad(int slot, const std::vector<std::string> &paths) {
    bool landed = false;
    std::vector<std::string> failed;
    for (const std::string &utf8Path : paths) {
        const bool appendThis = landed;
        const std::filesystem::path path = storage::PathFromUtf8(utf8Path);
        const std::string generic = storage::GenericPath(path);
        if (hooks_.loadPadSampleFile != nullptr && hooks_.loadPadSampleFile(hooks_.engine, slot, generic.c_str(), appendThis ? 1 : 0) != 0) {
            landed = true;
            continue;
        }
        std::vector<std::uint8_t> wav;
        int frames = 0;
        bool truncated = false;
        if (!ReadSampleFileBlob(path, wav, frames, truncated)) {
            failed.push_back(storage::GenericPath(path.filename()));
            continue;
        }
        const std::string name = storage::GenericPath(path.stem());
        if (appendThis) {
            if (hooks_.addPadSampleLayer != nullptr) hooks_.addPadSampleLayer(hooks_.engine, slot, wav.data(), (std::int32_t)wav.size(), name.c_str());
        } else if (hooks_.loadPadSample != nullptr) {
            hooks_.loadPadSample(hooks_.engine, slot, wav.data(), (std::int32_t)wav.size(), name.c_str());
        }
        landed = true;
    }
    if (!failed.empty()) {
        std::string text;
        for (std::size_t i = 0; i < failed.size(); ++i) text += (i > 0 ? "\", \"" : "") + failed[i];
        ShowAlert("Load sample", "Could not read \"" + text + "\".");
    }
    return landed;
}

// mac `loadFiles(_:intoPad:)`: ONE file clears any existing layers and
// replaces the pad's sample; SEVERAL rebuild the round-robin set.
void OxoDrumsEditorViewWin::LoadFilesIntoPadAndAdopt(int pad, const std::vector<std::string> &paths) {
    if (paths.empty()) return;
    const int slot = drumsmodel::Summary::Slot(drums_.summary.selectedEngine, pad);
    PushPresetBlobNow();
    if (!LoadFilesIntoPad(slot, paths)) return;
    AdoptEngineDocumentChanges();
    if (pad == drums_.summary.selectedPad) ShowLastChanged("LOAD", SelectedSlotCosmeticFileName());
}

// A drop on the WAVEFORM = the selected pad (mac `loadDroppedSampleFiles`).
void OxoDrumsEditorViewWin::ImportDroppedSampleFiles(const std::vector<std::string> &paths) {
    LoadFilesIntoPadAndAdopt(drums_.summary.selectedPad, paths);
}

// ---- UI construction --------------------------------------------------------

void OxoDrumsEditorViewWin::BuildUi() {
    if (frame == nullptr) return;
    // Layout in DESIGN units — the canvas is fixed at kDesignWidth, the
    // CFrame zoom maps to physical pixels.
    // Frame index 0: the theme's bg + background image + top-bar strip (it
    // re-applies the palette before it draws, so two instances wearing
    // different session themes each paint with their own).
    background_ = new winui::Background(VSTGUI::CRect(0, 0, kDesignWidth, kDesignHeight), DL::kTopBarHeight);
    background_->onBeforeDraw = [this]() { winui::ApplyTheme(theme_); };
    background_->setBitmap(backgroundBitmap_);
    frame->addView(background_);
    BuildDrumsPanels();
    BuildTopBar();
    BuildSamplerPanel();
    // MIDI-learn overlay: over the PANEL only, so the top bar (which carries
    // the way out) stays live — the mac covers `OxoL.panel` and nothing else.
    midiLearnOverlay_ = new winui::MidiLearnOverlay(S(L::kPanel).rect());
    midiLearnOverlay_->setHotspots(MidiLearnHotspots());
    midiLearnOverlay_->onSelect = [this](int element) { SelectMIDILearnElement(element); };
    midiLearnOverlay_->onUnlearn = [this](int element) { UnlearnMIDILearnElement(element); };
    frame->addView(midiLearnOverlay_);
    // The selected pad's mixer SENDS (mac `DrumsMixerRow`): a second overlay
    // sized to that row's three send knobs (RefreshMIDILearnViews places it).
    mixerLearnOverlay_ = new winui::MidiLearnOverlay(DL::Mixer::RowKnob(0, 1).rect());
    mixerLearnOverlay_->onSelect = [this](int element) { SelectMIDILearnElement(element); };
    mixerLearnOverlay_->onUnlearn = [this](int element) { UnlearnMIDILearnElement(element); };
    frame->addView(mixerLearnOverlay_);
    globalLearnOverlay_ = new winui::MidiLearnOverlay(VSTGUI::CRect(0, 0, kDesignWidth, kDesignHeight));
    globalLearnOverlay_->eatUnmatchedClicks = false;
    globalLearnOverlay_->onSelect = [this](int element) { SelectMIDILearnElement(element); };
    globalLearnOverlay_->onUnlearn = [this](int element) { UnlearnMIDILearnElement(element); };
    frame->addView(globalLearnOverlay_);
    // Audio editor (EDIT): the SAMPLER ZONE (the visible plate below the
    // sequencer, mac `AudioEditorHost.canvasRect` = `DrumsL.samplerZone`),
    // opaque, replacing the panel while open — FIRST of the dialog layer like
    // the mac's, so every dialog still lands on top of it.
    {
        winui::AudioEditorLayout layout;
        layout.topBarHeight = std::round(L::kPanel.y);
        layout.buttonHeight = L::TopBar::kMenu.h;
        layout.sideMargin = kDesignWidth - DL::TopBar::kMenu.maxX();
        audioEditorView_ = new winui::AudioEditorView(DL::kSamplerZone.rect(), &audioEditor_, layout);
        audioEditorView_->acceptsDrop = [this]() { return waveform_ != nullptr && waveform_->acceptsDrop && waveform_->acceptsDrop(); };
        audioEditorView_->onDropFile = [this](const std::string &path) {
            if (waveform_ != nullptr && waveform_->onDropFile) waveform_->onDropFile(path);
        };
        audioEditorView_->onZoomCursor = [this]() { SetGateCursor(winui::DrumsSequencerPanel::kGateCursorZoom); };
#if defined(__linux__)
        audioEditorView_->onStartDrag = [this](VSTGUI::SharedPointer<VSTGUI::IDataPackage> pkg,
                                               std::function<void()> onEnd) {
            return StartLinuxDrag(std::move(pkg), DraggedFilePaths(pkg.get()), std::move(onEnd));
        };
#endif
        if (!VisibleLayerData().empty() && audioEditorSourceID_ == VisibleLayerSampleID()) {
            audioEditorView_->show();
        } else {
            audioEditorSourceID_.clear();
        }
        frame->addView(audioEditorView_);
    }
    // EQ dialog: the same zone, right after the audio editor (the two never
    // show together).
    {
        winui::EqLayout layout;
        layout.topBarHeight = std::round(L::kPanel.y);
        layout.buttonHeight = L::TopBar::kMenu.h;
        layout.sideMargin = kDesignWidth - DL::TopBar::kMenu.maxX();
        eqView_ = new winui::EqView(DL::kSamplerZone.rect(), &eq_, layout);
        frame->addView(eqView_);
    }
    // BEFORE the dropdown: the Settings dialog's theme picker is that one
    // dropdown, and a later view draws on top — so the panel has to be added
    // first or the list would open behind it.
    settingsDialog_ = new winui::SettingsDialog(VSTGUI::CRect(0, 0, kDesignWidth, kDesignHeight), kDropdownScale);
    settingsDialog_->onOpenThemePicker = [this](const VSTGUI::CRect &anchor) { OpenThemeDropdown(anchor); };
    settingsDialog_->onAddTheme = [this]() { RunAddThemeDialog(); };
    settingsDialog_->onDeleteTheme = [this]() { RequestDeleteTheme(); };
    settingsDialog_->onOpenLocalData = []() { OpenFolderInExplorer(storage::LibraryRoot()); };
    settingsDialog_->onOpenURL = [](const char *url) { OpenExternalURL(url); };
    settingsDialog_->onChangeLibrary = [this]() { RunLibraryLocationDialog(); };
    settingsDialog_->onDefaultLibrary = [this]() { ApplyLibraryLocation({}); };
    settingsDialog_->onToggleHelpTooltips = [this]() { ToggleHelpTooltips(); };
    settingsDialog_->onShortcutsChanged = []() {
        storage::Preferences preferences = storage::LoadPreferences();
        preferences.shortcuts = shortcuts::Shared().toJson();
        storage::SavePreferences(preferences);
    };
    settingsDialog_->setShowHelpTooltips(showHelpTooltips_);
    settingsDialog_->onToggleChromeInput = [this]() { ToggleChromeInput(); };
    settingsDialog_->setChromeInputEnabled(chromeInputEnabled_);
    frame->addView(settingsDialog_);
    // VOICE TUNING dialog (menu-less in Drums: the table and the kernel path
    // stay, the dialog is reachable through nothing — kept built so a future
    // chip is one line).
    voiceTuningDialog_ = new winui::VoiceTuningDialog(VSTGUI::CRect(0, 0, kDesignWidth, kDesignHeight));
    voiceTuningDialog_->onChange = [this](const oxo::sampler::VoiceTuningConfig &tuning) { SetVoiceTuning(tuning); };
    voiceTuningDialog_->onReadout = [this](const std::string &name, const std::string &value) {
        ShowLastChanged(name, value);
    };
    voiceTuningDialog_->setTuning(voiceTuning_);
    frame->addView(voiceTuningDialog_);
    // The dropdown covers the whole frame (its backdrop is what makes a click
    // outside dismiss it), so it sits above every panel view; the dialogs
    // below are added after it and draw over it while open.
    dropdown_ = new winui::DropdownList(
        VSTGUI::CRect(0, 0, kDesignWidth, kDesignHeight), kDropdownScale, winui::T.dialogAccent);
    dropdown_->onSelect = [this](int index) { OnDropdownSelection(index); };
    dropdown_->onSelectSubmenu = [this](int index) {
        const DropdownKind kind = dropdownKind_;
        dropdownKind_ = DropdownKind::kNone;
        if (kind == DropdownKind::kPadMenu) OnChokeSubmenuSelection(index);
        else if (kind == DropdownKind::kBrowserRowMenu) OnBrowserTrackSubmenuSelection(index);
        else if (kind == DropdownKind::kMenu && uiSizeSubmenuOpen_) {
            uiSizeSubmenuOpen_ = false;
            ApplyZoomStep(index);
        } else if (kind == DropdownKind::kMenu) {
            OnExportImportSubmenuSelection(index);
        }
    };
    frame->addView(dropdown_);
    // The SAVE dialog (Simple's preset dialog in SAVE mode, one library
    // section at a time: presets from the top bar, kits / pads from the pad
    // menu). Loading goes through the Browser.
    presetBrowser_ = new winui::PresetBrowser(VSTGUI::CRect(0, 0, kDesignWidth, kDesignHeight));
    presetBrowser_->onSelectFolder = [this](int index) { SelectPresetFolder(index); };
    presetBrowser_->onLoadFile = [this](int index) { PickPresetFromBrowser(index); };
    presetBrowser_->onDeleteFile = [this](int index) { DeletePresetFromBrowser(index); };
    presetBrowser_->onClose = [this]() {
        SyncPresetNameField();
        RebuildBrowserFilesAsync(); // see ClosePresetBrowser
    };
    presetBrowser_->onCreateFolder = [this]() { CreatePresetFolder(); };
    presetBrowser_->onDeleteFolder = [this](int index) { DeletePresetFolder(index); };
    presetBrowser_->onParent = [this]() { GoToPresetFactoryParent(); };
    presetBrowser_->onSave = [this]() { ConfirmPresetSave(); };
    presetBrowser_->onAimDefault = [this]() { SetConsolidatePreference(!ConsolidatePreference()); };
    frame->addView(presetBrowser_);
    // The save dialog's name field: added AFTER the browser so it draws over
    // the panel, hidden until SAVE mode parks it (SyncPresetNameField).
    presetNameEdit_ = new VSTGUI::CTextEdit(VSTGUI::CRect(0, 0, 1, 1), this, kTagPresetSaveName);
    presetNameEdit_->setStyle(VSTGUI::CParamDisplay::kRoundRectStyle);
    presetNameEdit_->setRoundRectRadius(4.0);
    presetNameEdit_->setBackColor(winui::T.dialogFieldBg);
    presetNameEdit_->setFrameColor(winui::T.dialogBorder);
    presetNameEdit_->setFrameWidth(1.0);
    presetNameEdit_->setFont(winui::SystemSemibold(12.5));
    presetNameEdit_->setFontColor(winui::T.dialogText);
    presetNameEdit_->setHoriAlign(VSTGUI::kLeftText);
    presetNameEdit_->setTextInset(VSTGUI::CPoint(10.0, 0.0));
    presetNameEdit_->setVisible(false);
    presetNameEdit_->setMouseEnabled(false);
    frame->addView(presetNameEdit_);
    // Simple's LOAD SAMPLE dialog is NOT built: the Browser panel is it.
    loadDialog_ = nullptr;
    // About dialog (menu > About), the mac AboutDialog's layout.
    aboutDialog_ = new winui::AboutDialog(VSTGUI::CRect(0, 0, kDesignWidth, kDesignHeight));
    aboutDialog_->onWebsite = []() { OpenExternalURL("https://oxo-music.com"); };
    aboutDialog_->onManual = []() {
        OpenExternalURL("https://oxo-music.com/products/oxo_drums/");
    };
    aboutDialog_->onShowTips = [this]() { ShowTipsDialog(); };
    frame->addView(aboutDialog_);
    // The first-run tips (mac `TipsDialog`), over the About that reopens them.
    tipsDialog_ = new winui::TipsDialog(VSTGUI::CRect(0, 0, kDesignWidth, kDesignHeight));
    tipsDialog_->onDismiss = [](bool forever) {
        if (!forever) return;
        storage::Preferences preferences = storage::LoadPreferences();
        preferences.tipsDismissed = true;
        storage::SavePreferences(preferences);
    };
    frame->addView(tipsDialog_);
    // The scene rename & init dialog (double-click on a scene chip), the
    // Drums' own modal, over everything but the confirm.
    sceneDialog_ = new winui::DrumsSceneDialog(VSTGUI::CRect(0, 0, kDesignWidth, kDesignHeight));
    sceneDialog_->onConfirm = [this](const std::string &, int) { ConfirmSceneEditor(); };
    sceneDialog_->onCancel = [this]() {
        sceneDialogScene_ = -1;
        SyncModalDialogField();
    };
    frame->addView(sceneDialog_);
    // CHORD MEMORY (the PATTERN row's Chord chip): the selected pad in the pattern shown.
    chordDialog_ = new winui::DrumsChordDialog(VSTGUI::CRect(0, 0, kDesignWidth, kDesignHeight), &drums_);
    chordDialog_->onChange = [this](int slot, int offset) { SetChordOffset(slot, offset); };
    chordDialog_->onReset = [this]() {
        for (int slot = 0; slot < drumsmodel::kChordSlotCount; ++slot) SetChordOffset(slot, 0);
    };
    chordDialog_->isMono = [this]() { return selectedSlot().synthVoiceMode == oxo::sampler::kSynthVoiceModeMono; };
    frame->addView(chordDialog_);
    // LAST of the overlays: a confirm has to sit over every dialog that can
    // raise one (the preset browser's delete, the EDIT dialog's clear-history).
    modalDialog_ = new winui::ModalDialog(VSTGUI::CRect(0, 0, kDesignWidth, kDesignHeight));
    frame->addView(modalDialog_);
    modalPromptEdit_ = new VSTGUI::CTextEdit(VSTGUI::CRect(0, 0, 1, 1), this, kTagModalPrompt);
    modalPromptEdit_->setStyle(VSTGUI::CParamDisplay::kRoundRectStyle);
    modalPromptEdit_->setRoundRectRadius(4.0);
    modalPromptEdit_->setBackColor(winui::T.dialogFieldBg);
    modalPromptEdit_->setFrameColor(winui::T.dialogBorder);
    modalPromptEdit_->setFrameWidth(1.0);
    modalPromptEdit_->setFont(winui::SystemNormal(14.0));
    modalPromptEdit_->setFontColor(winui::T.dialogText);
    modalPromptEdit_->setHoriAlign(VSTGUI::kLeftText);
    modalPromptEdit_->setTextInset(VSTGUI::CPoint(10.0, 0.0));
    modalPromptEdit_->setVisible(false);
    modalPromptEdit_->setMouseEnabled(false);
    frame->addView(modalPromptEdit_);
#if defined(__linux__)
    linuxDialogVeil_ = new winui::LinuxDialogVeil(VSTGUI::CRect(0, 0, kDesignWidth, kDesignHeight));
    frame->addView(linuxDialogVeil_);
    linuxDialogs_.fallback = [this](const std::string &msg) { ShowAlert("File dialog", msg); };
#endif
    // The tooltips: above even the modal, mouse-transparent.
    tooltip_ = new winui::TooltipView(VSTGUI::CRect(0, 0, kDesignWidth, kDesignHeight));
    tooltip_->setShowsOptional(showHelpTooltips_);
    frame->addView(tooltip_);
    if (browserPanel_ != nullptr) browserPanel_->tooltips = tooltip_;
    AttachHelpTips();
}

void OxoDrumsEditorViewWin::AttachHelpTips() {
    const std::pair<winui::MiniKnob *, const char *> minis[] = {
        {portamentoKnob_, helptips::kPortamento},
        {analogKnob_, helptips::kAnalog},
        {lpfKeyKnob_, helptips::kLpfKeyTracking},
        {bassCompKnob_, helptips::kBassCompensation},
        {envVelKnob_, helptips::kVelocityToEnv},
        {env2Knobs_[0], helptips::kEnv2Attack},
        {env2Knobs_[1], helptips::kEnv2Decay},
        {env2Knobs_[2], helptips::kEnv2Sustain},
        {env2Knobs_[3], helptips::kEnv2Release},
        {sampleDelayKnob_, helptips::kSampleDelay},
        {velLevelKnob_, helptips::kVelocityToLevel},
    };
    for (const auto &[knob, text] : minis) {
        if (knob != nullptr) knob->setHelpTip(tooltip_, text);
    }
    if (volumeKnob_ != nullptr) volumeKnob_->setHelpTip(tooltip_, helptips::kMasterVolume);

    // Drawn chips + top bar chips: frame-coordinate zones (HelpTipZones).
    namespace S = DL::Sequencer;
    helpTipZones_.reset();
    helpTipZones_.tooltips = tooltip_;
    helpTipZones_.add(midiInChip_, helptips::kMidiInCapture);
    helpTipZones_.add(mixerChip_, helptips::kMixer);
    helpTipZones_.add(padsPanel_, DL::Pads::kPlayModeChip.rect(), helptips::kChromatic);
    helpTipZones_.add(padsPanel_, DL::Pads::kTriggerChip.rect(), helptips::kPadTrigger);
    helpTipZones_.add(mixerPanel_, DL::Mixer::kTriggerChip.rect(), helptips::kPadTrigger);
    helpTipZones_.add(browserPanel_, winui::DrumsBrowserPanel::AddChipRect(), helptips::kBrowserAdd);
    helpTipZones_.add(browserPanel_, winui::DrumsBrowserPanel::AutoloadChipRect(), helptips::kBrowserAutoload);
    helpTipZones_.add(sceneBar_, DL::Scenes::kResync.rect(), helptips::kResync);
    helpTipZones_.add(sceneBar_, DL::Scenes::kLaunchGrid.rect(), helptips::kSceneLaunchGrid);
    const std::pair<Rc, const char *> sequencerChips[] = {
        {S::kLastAll, helptips::kLastStepAll},
        {S::kLastPad, helptips::kLastStepPad},
        {S::kLastLane, helptips::kLastStepLane},
        {S::kResolution, helptips::kResolution},
        {S::kDirection, helptips::kDirection},
        {S::kChord, helptips::kChordMemory},
        {S::kDouble, helptips::kDoublePattern},
        {S::kHalve, helptips::kHalvePattern},
        {S::kShiftLeft, helptips::kShiftLeft},
        {S::kShiftRight, helptips::kShiftRight},
        {S::kLength, helptips::kPatternLaunchGrid},
    };
    for (const auto &[cell, text] : sequencerChips) helpTipZones_.add(sequencerPanel_, cell.rect(), text);
}

void OxoDrumsEditorViewWin::ToggleHelpTooltips() {
    showHelpTooltips_ = !showHelpTooltips_;
    storage::Preferences preferences = storage::LoadPreferences();
    preferences.showHelpTooltips = showHelpTooltips_;
    storage::SavePreferences(preferences);
    if (tooltip_ != nullptr) tooltip_->setShowsOptional(showHelpTooltips_);
    if (settingsDialog_ != nullptr) settingsDialog_->setShowHelpTooltips(showHelpTooltips_);
}

void OxoDrumsEditorViewWin::ToggleChromeInput() {
    chromeInputEnabled_ = !chromeInputEnabled_;
    storage::Preferences preferences = storage::LoadPreferences();
    preferences.chromeInputEnabled = chromeInputEnabled_;
    storage::SavePreferences(preferences);
    if (hooks_.setChromeInputAllowed != nullptr) {
        hooks_.setChromeInputAllowed(hooks_.engine, chromeInputEnabled_ ? 1 : 0);
    }
    if (settingsDialog_ != nullptr) settingsDialog_->setChromeInputEnabled(chromeInputEnabled_);
    if (!chromeInputEnabled_) DropChromeInputMode();
}

void OxoDrumsEditorViewWin::DropChromeInputMode() {
    if (samplePreset_.recInputMode != kRecInputModeChrome) return;
    samplePreset_.recInputMode = kRecInputModeOff;
    EndSlotCapture();
    PushRecInputConfig();
    ApplySampleConfigToEngine();
    RefreshSlotSection();
}

// The Drums panels: the Browser (top-left), the Scene bar, the Sequencer,
// the Pads (bottom-left). The Simple panel plate follows in BuildSamplerPanel.
void OxoDrumsEditorViewWin::BuildDrumsPanels() {
    using namespace winui;
    browserPanel_ = new DrumsBrowserPanel();
    browserPanel_->onSelectFolder = [this](int index) { SelectBrowserFolder(index); };
    browserPanel_->onRemoveFolder = [this](int index) { RemoveBrowserFolder(index); };
    browserPanel_->onAddFolder = [this]() { AddBrowserFolder(); };
    browserPanel_->onParent = [this]() { GoToBrowserParent(); };
    browserPanel_->onPickFile = [this](int index, int modifiers) { PickBrowserFile(index, modifiers); };
    browserPanel_->onDragFiles = [this](int index) { BeginBrowserDrag(index); };
    browserPanel_->onRowMenu = [this](int folder, int file, const VSTGUI::CPoint &point) { OpenBrowserRowMenu(folder, file, point); };
    browserPanel_->onToggleAutoload = [this]() { ToggleBrowserAutoload(); };
    browserPanel_->onTogglePreview = [this]() { ToggleBrowserPreview(); };
    browserPanel_->onMonitorLevel = [this](int level) {
        SetAuditionMonitorLevel(level);
        RefreshBrowser();
    };
    browserPanel_->onRefresh = [this]() { RelistBrowser(); };
    browserPanel_->onMoveFolder = [this](int from, int to) { MoveBrowserFavourite(from, to); };
    browserPanel_->onMoveFolderEnd = [this]() { SaveBrowserFavouriteOrder(); };
    browserPanel_->onFolderDragCursor = [this](bool grabbing) {
        if (frame != nullptr) frame->setCursor(grabbing ? VSTGUI::kCursorHand : VSTGUI::kCursorDefault);
    };
    browserPanel_->onSearchWell = [this](bool onIcon) {
        if (onIcon && !browserSearch_.empty()) {
            SetBrowserSearch("");
        } else if (browserSearchEdit_ != nullptr) {
            browserSearchEdit_->takeFocus();
        }
    };
    browserPanel_->onFactoryBanner = []() { OpenExternalURL("https://oxo-music.com/products/oxo_drums"); };
    browserPanel_->onBannerHoverCursor = [this](bool pointing) {
        if (frame != nullptr) frame->setCursor(pointing ? VSTGUI::kCursorHand : VSTGUI::kCursorDefault);
    };
    {
        std::ifstream file(storage::ResourcesRoot() / "oxo_factory_banner.png", std::ios::binary);
        const std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        if (!bytes.empty()) {
            if (auto platformBitmap = VSTGUI::getPlatformFactory().createBitmapFromMemory(bytes.data(), (std::uint32_t)bytes.size())) {
                browserPanel_->setFactoryBannerBitmap(VSTGUI::makeOwned<VSTGUI::CBitmap>(platformBitmap));
            }
        }
    }
    frame->addView(browserPanel_);
    // The search field: a platform edit parked over the FILES header's well
    // (the panel draws the well), every keystroke reported.
    browserSearchEdit_ = new DrumsBrowserSearchEdit(DrumsBrowserPanel::SearchEditRect(), this, kTagBrowserSearch);
    browserSearchEdit_->setStyle(VSTGUI::CParamDisplay::kNoFrame);
    browserSearchEdit_->setTransparency(true);
    browserSearchEdit_->setBackColor(T.accent);
    browserSearchEdit_->setFont(SystemNormal(DL::Browser::kSearchFontSize));
    browserSearchEdit_->setFontColor(T.browserText);
    browserSearchEdit_->setHoriAlign(VSTGUI::kLeftText);
    browserSearchEdit_->setTextInset(VSTGUI::CPoint(0.0, 0.0));
    browserSearchEdit_->setImmediateTextChange(true);
    browserSearchEdit_->onFocusChanged = [this](bool focused) {
        browserSearchFocused_ = focused;
        SyncBrowserSearchEdit();
        RefreshBrowser();
    };
    frame->addView(browserSearchEdit_);
    browserSearchFocused_ = false;
    SyncBrowserSearchEdit();

    sceneBar_ = new DrumsSceneBar(&drums_);
    sceneBar_->onResync = [this]() { Resync(); };
    sceneBar_->onSetSwing = [this](int percent) { SetSwing(percent); };
    // A loaded track's swing offer: apply = SWING (one undo step), or dismiss.
    sceneBar_->onApplySwingOffer = [this]() {
        const int offer = drums_.summary.swingOffer;
        drums_.summary.swingOffer = 0;
        if (offer >= 50) SetSwing(offer);
        if (sceneBar_ != nullptr) sceneBar_->invalid();
    };
    sceneBar_->onDismissSwingOffer = [this]() {
        drums_.summary.swingOffer = 0;
        PatternEditSelected(OxoDrumsPatternDismissSwingOffer);
        if (sceneBar_ != nullptr) sceneBar_->invalid();
    };
    sceneBar_->onTapScene = [this](int scene) { TapScene(scene); };
    sceneBar_->onDropScene = [this](int source, int target, bool copy) { DropScene(source, target, copy); };
    sceneBar_->onEditScene = [this](int scene) { OpenSceneEditor(scene); };
    sceneBar_->onOpenLaunchGrid = [this](const VSTGUI::CRect &anchor) { OpenLaunchGridDropdown(anchor, /*scenes*/ true); };
    sceneBar_->onArmTool = [this](drumsmodel::PatternTool tool) {
        drums_.sceneTool = drums_.sceneTool == tool ? drumsmodel::PatternTool::kNone : tool;
        if (sceneBar_ != nullptr) sceneBar_->invalid();
    };
    sceneBar_->onReadout = [this](const std::string &name, const std::string &value) { ShowLastChanged(name, value); };
    sceneBar_->onCursor = [this](int cursor) { SetGateCursor(cursor); };
    frame->addView(sceneBar_);

    sequencerPanel_ = new DrumsSequencerPanel(&drums_);
    sequencerPanel_->onSelectPad = [this](int pad) { SelectPad(drums_.summary.selectedEngine, pad); };
    sequencerPanel_->onSetGate = [this](int pad, int step, bool on) { SetGate(pad, step, on); };
    sequencerPanel_->onWriteCell = [this](int pad, int lane, int step, int value) { WriteCell(pad, lane, step, value); };
    sequencerPanel_->onEditGroup = [this](int phase) { EditGroup(phase); };
    sequencerPanel_->onGateCursor = [this](int cursor) { SetGateCursor(cursor); };
    sequencerPanel_->onSetMute = [this](int pad, bool on) {
        drums_.summary.engines[(std::size_t)drums_.summary.selectedEngine].pads[(std::size_t)pad].mute = on;
        PatternEditSelected(OxoDrumsPatternSetPadMute, pad, on ? 1 : 0);
    };
    sequencerPanel_->onSetSolo = [this](int pad, bool on) {
        drums_.summary.engines[(std::size_t)drums_.summary.selectedEngine].pads[(std::size_t)pad].solo = on;
        PatternEditSelected(OxoDrumsPatternSetPadSolo, pad, on ? 1 : 0);
    };
    sequencerPanel_->onSetLaneValue = [this](int pad, int lane, int step, int value) { SetLaneValue(pad, lane, step, value); };
    sequencerPanel_->onResetLane = [this](int pad, int lane) {
        drums_.pattern.pads[(std::size_t)pad][lane].steps.fill(drumsmodel::LaneDefault(lane));
        PatternEditSelected(OxoDrumsPatternResetLane, drums_.pattern.index, pad, lane);
    };
    sequencerPanel_->onSetLaneSmooth = [this](int pad, int lane, int smooth) {
        if (!drumsmodel::LaneIsSmoothable(lane)) return;
        drumsmodel::Lane &target = drums_.pattern.pads[(std::size_t)pad][lane];
        const int clamped = std::clamp(smooth, 0, 100);
        if (target.smooth == clamped) return;
        target.smooth = clamped;
        PatternEditSelected(OxoDrumsPatternSetLaneSmooth, drums_.pattern.index, pad, lane, clamped);
    };
    sequencerPanel_->onOpenSpread = [this](const VSTGUI::CRect &anchor) { OpenSpreadDropdown(anchor); };
    sequencerPanel_->onOpenLaneKind = [this](const VSTGUI::CRect &anchor) { OpenLaneKindDropdown(anchor); };
    sequencerPanel_->onToggleBarCounter = [this]() {
        drums_.barCounterCycle = drums_.barCounterCycle == 4 ? 8 : 4;
        if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
    };
    sequencerPanel_->onSetView = [this](const drumsmodel::ViewState &view) {
        drums_.view = view;
        if (hooks_.setSequencerView != nullptr) hooks_.setSequencerView(hooks_.engine, view.zoom, view.center);
        if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
    };
    sequencerPanel_->onLastStepMode = [this](drumsmodel::LastStepMode mode) {
        drums_.lastStepMode = mode;
        if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
    };
    sequencerPanel_->onOpenResolution = [this](const VSTGUI::CRect &anchor) { OpenResolutionDropdown(anchor); };
    sequencerPanel_->onOpenDirection = [this](const VSTGUI::CRect &anchor) { OpenDirectionDropdown(anchor); };
    sequencerPanel_->onOpenChord = [this]() { if (chordDialog_ != nullptr) chordDialog_->show(); };
    sequencerPanel_->onDouble = [this]() { PatternEditSelected(OxoDrumsPatternDouble, drums_.pattern.index); };
    sequencerPanel_->onHalve = [this]() { PatternEditSelected(OxoDrumsPatternHalve, drums_.pattern.index); };
    sequencerPanel_->onShift = [this](int delta) { PatternEditSelected(OxoDrumsPatternShift, drums_.pattern.index, delta); };
    sequencerPanel_->onTapPattern = [this](int index) { TapPattern(index); };
    sequencerPanel_->onRowMenu = [this](int pad, const VSTGUI::CRect &anchor) { OpenSequencerRowMenu(pad, anchor); };
    sequencerPanel_->onPatternMenu = [this](int index, const VSTGUI::CRect &anchor) { OpenPatternMenu(index, anchor); };
    sequencerPanel_->onBeginPatternDrag = [this](int index) { BeginPatternDrag(index); };
    sequencerPanel_->onOpenLaunchGrid = [this](const VSTGUI::CRect &anchor) { OpenLaunchGridDropdown(anchor, /*scenes*/ false); };
    sequencerPanel_->onArmTool = [this](drumsmodel::PatternTool tool) {
        drums_.patternTool = drums_.patternTool == tool ? drumsmodel::PatternTool::kNone : tool;
        if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
    };
    sequencerPanel_->onClear = [this]() { RequestClearPattern(); };
    sequencerPanel_->onReadout = [this](const std::string &name, const std::string &value) { ShowLastChanged(name, value); };
    frame->addView(sequencerPanel_);

    // MIXER over the sequencer: the panel, then the track row (the top bar's
    // tabs + level knobs, moved) on top of it.
    mixerPanel_ = new DrumsMixerPanel(&drums_);
    mixerPanel_->onOpenTrackOutput = [this](int engine, const VSTGUI::CRect &anchor) { OpenMixerOutputMenu(engine, -1, anchor); };
    mixerPanel_->onOpenPadOutput = [this](int pad, const VSTGUI::CRect &anchor) { OpenMixerOutputMenu(-1, pad, anchor); };
    mixerPanel_->onClickPad = [this](int pad, bool toggle) {
        if (toggle) {
            TogglePadSelection(pad);
        } else {
            ClearPadSelection();
            SelectPad(drums_.summary.selectedEngine, pad);
        }
    };
    mixerPanel_->onSetSelection = [this](std::uint16_t selection, bool finalize) {
        SetPadSelection(selection, finalize);
    };
    mixerPanel_->onKnobBegin = [this](int knob, int pad) { BeginMixKnob(knob, pad); };
    mixerPanel_->onKnobChange = [this](int pad, int value) { ChangeMixKnob(pad, value); };
    mixerPanel_->onKnobEnd = [this]() { EndMixKnob(); };
    mixerPanel_->onKnobReset = [this](int knob, int pad) { ResetMixKnob(knob, pad); };
    mixerPanel_->onKnobNudge = [this](int knob, int pad, int steps) { NudgeMixKnob(knob, pad, steps); };
    mixerPanel_->onSetFxParam = [this](int fx, int param, int value) {
        SetKitFx(fx, param, value);
        ShowLastChanged(std::string("FX ") + winui::kFxLetters[fx] + " " + winui::FxParamName(fx, param),
                        winui::FxValueLabel(fx, param, value));
    };
    mixerPanel_->onFxChip = [this](int fx) {
        const oxo::sampler::KitFxConfig &kit = drums_.KitFx();
        if (fx == oxo::sampler::kFxDelay) {
            const int next = kit.params[fx][oxo::sampler::kDelaySync] != 0 ? 0 : 1;
            SetKitFx(fx, oxo::sampler::kDelaySync, next);
            ShowLastChanged("FX B SYNC", winui::FxValueLabel(fx, oxo::sampler::kDelaySync, next));
        } else {
            const int next = kit.params[fx][oxo::sampler::kReverbType] == oxo::sampler::kReverbTypeSpring
                ? oxo::sampler::kReverbTypePlate : oxo::sampler::kReverbTypeSpring;
            SetKitFx(fx, oxo::sampler::kReverbType, next);
            ShowLastChanged("FX A TYPE", winui::FxValueLabel(fx, oxo::sampler::kReverbType, next));
        }
    };
    mixerPanel_->onFxMute = [this](int fx) {
        const int next = drums_.KitFx().params[fx][oxo::sampler::kFxParamMute] != 0 ? 0 : 1;
        SetKitFx(fx, oxo::sampler::kFxParamMute, next);
        ShowLastChanged(std::string("FX ") + winui::kFxLetters[fx] + " MUTE", winui::FxValueLabel(fx, oxo::sampler::kFxParamMute, next));
    };
    mixerPanel_->onToggleBegin = [this](int pad, bool mute) { return BeginMixToggle(pad, mute); };
    mixerPanel_->onTogglePaint = [this](int pad, bool mute, bool on) { PaintMixToggle(pad, mute, on); };
    mixerPanel_->onToggleEnd = [this] { EditGroup(OxoDrumsEditGroupEnd); };
    mixerPanel_->onToggleTrigger = [this]() { TogglePadTrigger(); };
    mixerPanel_->onPressPad = [this](int pad, int velocity) {
        if (!drums_.padTriggerOnPress || hooks_.padNoteOn == nullptr) return false;
        drums_.pressedPad = pad;
        if (padsPanel_ != nullptr) padsPanel_->invalid();
        StartPressNote(pad, velocity);
        return true;
    };
    mixerPanel_->onReleasePad = [this](int pad) { ReleasePad(pad); };
    frame->addView(mixerPanel_);
    mixerEngineTabs_ = new DrumsEngineTabs(&drums_, DL::Mixer::kTrackRow);
    mixerEngineTabs_->onSelect = [this](int engine) { SelectEngine(engine); };
    mixerEngineTabs_->onRename = [this](int engine) { RenameEngine(engine); };
    mixerEngineTabs_->onMenu = [this](int engine, const VSTGUI::CRect &tab) { OpenEngineMenu(engine, tab); };
    mixerEngineTabs_->onSetMute = [this](int engine, bool on) {
        if (drums_.summary.engines[(std::size_t)engine].mute == on) return;
        drums_.summary.engines[(std::size_t)engine].mute = on;
        PatternEdit(engine, OxoDrumsPatternSetEngineMute, on ? 1 : 0);
    };
    frame->addView(mixerEngineTabs_);
    for (int engine = 0; engine < drumsmodel::kEngineCount; ++engine) {
        const VSTGUI::CPoint c = DL::Mixer::kTrackRow.Level(engine).rect().getCenter();
        mixerEngineLevelKnobs_[engine] = new MiniKnob(VSTGUI::CRect(c.x - 8.0, c.y - 8.0, c.x + 8.0, c.y + 8.0), this,
                                                      kTagMixerEngineLevelBase + engine, 0, 1000);
        mixerEngineLevelKnobs_[engine]->setDefaultValue((int)std::lround(NormalizedForMasterDb(0) * 1000.0));
        frame->addView(mixerEngineLevelKnobs_[engine]);
    }
    // The TRACK EQ over the strips: the Simple panel's EQ dialog, same chrome.
    {
        winui::EqLayout layout;
        layout.topBarHeight = std::round(L::kPanel.y);
        layout.buttonHeight = L::TopBar::kMenu.h;
        layout.sideMargin = kDesignWidth - DL::TopBar::kMenu.maxX();
        trackEqView_ = new winui::EqView(DL::Mixer::kEq.rect(), &trackEq_, layout);
        frame->addView(trackEqView_);
        // FX B's FEEDBACK EQ: the same dialog, the mixer's width.
        delayEqView_ = new winui::EqView(DL::Mixer::kDelayEq.rect(), &delayEq_, layout);
        frame->addView(delayEqView_);
    }
    mixerPanel_->onOpenTrackEq = [this](int engine) { OpenTrackEq(engine); };
    mixerPanel_->onToggleTrackEq = [this](int engine) { ToggleTrackEqPower(engine); };
    mixerPanel_->onOpenDelayEq = [this](int engine) { OpenDelayEq(engine); };
    mixerPanel_->onToggleDelayEq = [this](int engine) { ToggleDelayEqPower(engine); };
    mixerPanel_->onClose = [this]() { SetMixerVisible(false); };
    BuildFxControls();
    ApplyMixerVisibility();

    padsPanel_ = new DrumsPadsPanel(&drums_);
    padsPanel_->onPress = [this](int pad, int velocity, bool silent) { PressPad(pad, velocity, silent); };
    padsPanel_->onRelease = [this](int pad) { ReleasePad(pad); };
    padsPanel_->onContextMenu = [this](int pad, const VSTGUI::CRect &cell) { OpenPadMenu(pad, cell); };
    padsPanel_->onBeginDrag = [this](int pad) { BeginPadDrag(pad); };
    padsPanel_->onRenameKit = [this]() { RenameKit(drums_.summary.selectedEngine); };
    padsPanel_->onToggleTrigger = [this]() { TogglePadTrigger(); };
    padsPanel_->onToggleSelect = [this](int pad) { TogglePadSelection(pad); };
    padsPanel_->onSetSelection = [this](std::uint16_t mask, bool finalize) { SetPadSelection(mask, finalize); };
    padsPanel_->onClearSelection = [this]() { ClearPadSelection(); };
    // PAD PLAY MODE: OFF <-> CHROMATIC (session state; the poll pushes it).
    padsPanel_->onTogglePlayMode = [this]() {
        drums_.padPlayMode = drums_.padPlayMode != 0 ? 0 : 1;
        if (padsPanel_ != nullptr) padsPanel_->invalid();
    };
    frame->addView(padsPanel_);
}

void OxoDrumsEditorViewWin::BuildTopBar() {
    using namespace winui;
    // Build marker so the VM can confirm it runs the latest binary — bump
    // per Windows-visible UI change.
    frame->addView(MakeLabel(VSTGUI::CRect(6, 0, 120, 8), "win29", Michroma(6.0), kTextLight));

    // The wordmark (mac `OxoLogoMark`, `topbar_logo`) at the canvas' left
    // edge; the whole logo rect is the zoom / theme menu's click zone. No
    // play button (`showsTopBarPlayButton` false): the REC chip took its spot.
    frame->addView(new LogoMark(DL::TopBar::kLogoMark.rect(), T.topbarLogo));
    auto *zoomHotspot = new ClickHotspot(DL::TopBar::kLogo.rect());
    zoomHotspot->onClick = [this]() { OpenZoomMenu(); };
    frame->addView(zoomHotspot);
    playButton_ = nullptr;
    // The last-changed parameter, under the logo (mac `lastChangedInfo`).
    lastChangedLabel_ = new winui::LastChangedLabel(DL::TopBar::kLastChangedInfo.rect());
    frame->addView(lastChangedLabel_);

    // The preset name over the Browser's FILES column (no size line).
    presetNameLabel_ = MakeLabel(DL::kPresetName.rect(), "", SystemSemibold(12.0), T.topbarText);
    frame->addView(presetNameLabel_);
    presetSizeLabel_ = nullptr;

    // ENGINE TABS: M S [tab] x 4 from the sequencer's left edge, then the
    // ENGINE LEVEL knob after each tab (the master volume's 16 pt knob in a
    // 20 pt box, laid over the tabs' gesture surface so it owns its drag).
    engineTabs_ = new DrumsEngineTabs(&drums_);
    engineTabs_->onSelect = [this](int engine) { SelectEngine(engine); };
    engineTabs_->onRename = [this](int engine) { RenameEngine(engine); };
    engineTabs_->onMenu = [this](int engine, const VSTGUI::CRect &tab) { OpenEngineMenu(engine, tab); };
    engineTabs_->onSetMute = [this](int engine, bool on) {
        if (drums_.summary.engines[(std::size_t)engine].mute == on) return;
        drums_.summary.engines[(std::size_t)engine].mute = on;
        PatternEdit(engine, OxoDrumsPatternSetEngineMute, on ? 1 : 0);
    };
    frame->addView(engineTabs_);
    for (int engine = 0; engine < drumsmodel::kEngineCount; ++engine) {
        const VSTGUI::CPoint c = DL::Engines::Level(engine).rect().getCenter();
        engineLevelKnobs_[engine] = new MiniKnob(VSTGUI::CRect(c.x - 8.0, c.y - 8.0, c.x + 8.0, c.y + 8.0), this,
                                                 kTagEngineLevelBase + engine, 0, 1000);
        engineLevelKnobs_[engine]->setDefaultValue((int)std::lround(NormalizedForMasterDb(0) * 1000.0));
        frame->addView(engineLevelKnobs_[engine]);
    }

    // Master output: 16pt mini knob centred in the chip-sized slot. Value is
    // the normalized position x1000 (the dB curve lives in the mapping
    // helpers, mirroring TopBarVolumeKnob).
    const VSTGUI::CRect volumeSlot = DL::TopBar::kVolume.rect();
    volumeKnob_ = new MiniKnob(
        VSTGUI::CRect(volumeSlot.getCenter().x - 8.0, volumeSlot.getCenter().y - 8.0,
                      volumeSlot.getCenter().x + 8.0, volumeSlot.getCenter().y + 8.0),
        this, kTagVolume, 0, 1000);
    volumeKnob_->setDefaultValue((int)std::lround(NormalizedForMasterDb(kMasterCenterDb, kMasterCenterDb) * 1000.0));
    frame->addView(volumeKnob_);

    // Undo/redo: dimmed while the matching end of the timeline is empty (mac
    // opacity 0.35 on `canUndo` / `canRedo`), see RefreshUndoRedoChips.
    undoChip_ = new TopBarChip(DL::TopBar::kUndo.rect(), this, kTagUndo, "", TopBarChip::Glyph::kUndo);
    undoChip_->setContentDimmed(true);
    frame->addView(undoChip_);
    redoChip_ = new TopBarChip(DL::TopBar::kRedo.rect(), this, kTagRedo, "", TopBarChip::Glyph::kRedo);
    redoChip_->setContentDimmed(true);
    frame->addView(redoChip_);

    // The EQ chip lives on the WAVE ROW in Drums (`eqButtonOnWaveRow`).
    eqChip_ = nullptr;
    presetsChip_ = nullptr;

    // REC (live step record: pad hits -> GATE steps) and MIDI IN CAPTURE
    // (every host note lands on the selected engine), both red while ON.
    recChip_ = new TopBarChip(DL::TopBar::kRec.rect(), this, kTagRec, "Rec", TopBarChip::Glyph::kRecDot);
    recChip_->setRedWhenActive(true);
    frame->addView(recChip_);
    midiInChip_ = new TopBarChip(DL::TopBar::kMidiInCapture.rect(), this, kTagMidiInCapture, "", TopBarChip::Glyph::kKeyboard);
    midiInChip_->setRedWhenActive(true);
    frame->addView(midiInChip_);
    // MIXER: one group gap after track 4's level knob, red while it shows.
    mixerChip_ = new TopBarChip(DL::Engines::kMixerButton.rect(), this, kTagMixer, "", TopBarChip::Glyph::kMixer);
    mixerChip_->setRedWhenActive(true);
    mixerChip_->setActive(drums_.mixerVisible);
    frame->addView(mixerChip_);

    // MIDI-learn exit: red, spans undo + redo + Rec, and only in the frame
    // while learn mode is on (the three hide meanwhile).
    exitMidiLearnChip_ = new TopBarChip(DL::TopBar::kExitMidiLearn.rect(), this, kTagExitMidiLearn,
                                        "Exit MIDI Learn");
    exitMidiLearnChip_->setRedWhenActive(true);
    exitMidiLearnChip_->setActive(true);
    exitMidiLearnChip_->setVisible(false);
    frame->addView(exitMidiLearnChip_);

    saveChip_ = new TopBarChip(DL::TopBar::kSave.rect(), this, kTagSavePreset, "Save",
                               TopBarChip::Glyph::kFloppy);
    frame->addView(saveChip_);
    // The hamburger menu (Initialize, the pad clipboard, MIDI Learn,
    // Export/Import, About).
    menuChip_ = new TopBarChip(DL::TopBar::kMenu.rect(), this, kTagMenu, "", TopBarChip::Glyph::kMenu);
    frame->addView(menuChip_);
}

void OxoDrumsEditorViewWin::BuildSamplerPanel() {
    using namespace winui;
    frame->addView(new Panel(S(L::kPanel).rect(), L::kPanelRadius));

    const auto knobView = [](const Rc &cell) {
        // The dot ring OVERFLOWS the SwiftUI cell and VSTGUI clips to the
        // view, hence the inset (see winui::Knob).
        VSTGUI::CRect r = S(cell).rect();
        r.left -= Knob::kOverflowInset;
        r.right += Knob::kOverflowInset;
        r.bottom += 1.2;
        return r;
    };
    const auto themedKnob = [&](const Rc &cell, std::int32_t tag, float lo, float hi,
                                wintheme::ThemedKnob themed, const char *label, int markers = 11) {
        auto *knob = new Knob(knobView(cell), this, tag, lo, hi, T.knobBody[(std::size_t)themed],
                              T.knobDial[(std::size_t)themed], label, markers);
        frame->addView(knob);
        return knob;
    };
    const auto miniLabel = [&](const Rc &r, const char *text, bool dim = false) {
        auto *caption = new Caption(S(r).rect(), text, SystemSemibold(7.2), T.miniKnobLabel, 0.6);
        caption->setDimmed(dim);
        frame->addView(caption);
        return caption;
    };

    // ---- REC group (bare LED meter / INPUT chip / INPUT + MONITOR knobs / Rec)
    recMeter_ = new RecMeter(S(L::Rec::kMeterBars).rect(), L::Rec::kMeterBarWidth, L::Rec::kMeterBarStride);
    frame->addView(recMeter_);
    inputToggle_ = new InputToggle(S(L::Rec::kInputToggle).rect(), this, kTagInputToggle);
    frame->addView(inputToggle_);
    recInputKnob_ = themedKnob(L::Rec::kKnobInput, kTagRecInput, 0, 100, wintheme::ThemedKnob::input, "INPUT");
    recMonitorKnob_ = themedKnob(L::Rec::kKnobMonitor, kTagRecMonitor, 0, 100, wintheme::ThemedKnob::monitor,
                                 "MONITOR");
    recButton_ = new RecButton(S(L::Wave::kRecordButton).rect(), this, kTagRecButton);
    recButton_->onClick = [this]() {
        if (IsRecSyncMode(samplePreset_.recInputMode)) ToggleSyncSlotCapture();
    };
    frame->addView(recButton_);

    // ---- Wave strip: the block, the button row, the START / END / LOOP column
    waveform_ = new InlineWaveform(S(L::Wave::kBlock).rect(), L::Wave::kAreaHeight);
    waveform_->onTrimGestureBegin = [this](bool isStart) { BeginMultiTrimGesture(isStart); };
    waveform_->onTrimGestureEnd = [this]() { EndMultiTrimGesture(); };
    waveform_->onSetStart = [this](int sample) { SetSelectedSlotStartSample(sample); };
    waveform_->onSetEnd = [this](int sample) { SetSelectedSlotEndSample(sample); };
    waveform_->onRename = [this]() { RequestRenameSelectedSample(); };
    // A drop is refused while anything modal sits over the panel or a take
    // is recording (mac `acceptsSampleDrop`); the EQ covers the waveform.
    waveform_->acceptsDrop = [this]() { return PadDropAccepted() && (eqView_ == nullptr || !eqView_->isOpen()); };
    // A drop on the waveform = the SELECTED PAD (mac: the Simple import).
    waveform_->onDropFile = [this](const std::string &path) {
        ImportDroppedSampleFiles({path});
    };
    // Several files: the round-robin set (mac `loadDroppedSampleFiles`).
    waveform_->onDropFiles = [this](const std::vector<std::string> &paths) {
        ImportDroppedSampleFiles(paths);
    };
    // The layer chips on the info line (mac `layerControls`); no `+` in Drums
    // (`showsSampleLayerAddButton` false: layers come from the Browser).
    waveform_->onLayerMenu = [this](const VSTGUI::CRect &chipRect) { OpenLayerMenu(chipRect); };
    waveform_->onAddLayer = []() {};
    waveform_->onRemoveLayer = [this]() { RemoveVisibleSampleLayer(); };
    frame->addView(waveform_);
    recordingBadge_ = new RecordingBadge(S(L::Wave::kRecordingBadge).rect());
    frame->addView(recordingBadge_);
    editButton_ = new WaveButton(S(L::Wave::kEdit).rect(), this, kTagWaveEdit, "Edit");
    frame->addView(editButton_);
    trimButton_ = new WaveButton(S(L::Wave::kTrim).rect(), this, kTagWaveTrim, "Trim");
    frame->addView(trimButton_);
    gainField_ = new GainField(S(L::Wave::kGain).rect(), this, kTagWaveGain);
    frame->addView(gainField_);
    singleCycleField_ = new DropdownField(S(L::Wave::kSingleCycle).rect(), this, kTagWaveSingleCycle);
    frame->addView(singleCycleField_);
    wavePositionSlider_ = new HSlider(S(L::Wave::kWavePositionTrack).rect(), this, kTagWavePosition);
    wavePositionSlider_->setVisible(false);
    frame->addView(wavePositionSlider_);
    // No CLEAR / LOAD on the wave row (clear = pad right-click, load = the
    // Browser / drag & drop); the EQ button takes LOAD's place, lit while ON.
    clearButton_ = nullptr;
    loadButton_ = nullptr;
    eqWaveButton_ = new WaveButton(S(L::Wave::kLoad).rect(), this, kTagEq, "EQ");
    eqWaveButton_->onAltClick = [this]() { ToggleSelectedEqPower(); };
    frame->addView(eqWaveButton_);
    prevButton_ = new WaveButton(S(L::Wave::kPrev).rect(), this, kTagWavePrev, "<");
    frame->addView(prevButton_);
    nextButton_ = new WaveButton(S(L::Wave::kNext).rect(), this, kTagWaveNext, ">");
    frame->addView(nextButton_);
    // START / END / LOOP: permille knobs standing in for Sample's sliders.
    startKnob_ = themedKnob(L::Wave::kStartKnob, kTagKnobStart, 0, 1000, wintheme::ThemedKnob::start, "START");
    endKnob_ = themedKnob(L::Wave::kEndKnob, kTagKnobEnd, 0, 1000, wintheme::ThemedKnob::end, "END");
    loopKnob_ = themedKnob(L::Wave::kLoopKnob, kTagKnobLoop, 0, 1000, wintheme::ThemedKnob::loop, "LOOP");
    miniLabel(L::Wave::kRandomLabel, "Random");
    randomKnob_ = new MiniKnob(S(L::Wave::kRandomKnob).rect(), this, kTagMiniRandom, 0, 100);
    frame->addView(randomKnob_);
    loopModeChip_ = new Chip(S(L::Wave::kLoopMode).rect(), this, kTagLoopMode, "OFF", LoopModeStyle());
    frame->addView(loopModeChip_);
    xfadeLabel_ = miniLabel(L::Wave::kXfadeLabel, "X-fade");
    xfadeKnob_ = new MiniKnob(S(L::Wave::kXfadeKnob).rect(), this, kTagMiniXfade, 0, 100);
    frame->addView(xfadeKnob_);

    // ---- Controls row: group labels, minis, knobs
    frame->addView(new GroupLabel(S(L::Controls::kTuneLabel).rect(), "TUNE"));
    frame->addView(new GroupLabel(S(L::Controls::kLfoLabel).rect(), "LFO"));
    frame->addView(new GroupLabel(S(L::Controls::kFilterLabel).rect(), "FILTER"));
    // The ENV group title is the ENV / ONE-SHOT switch (mac `oneShotToggle`):
    // underlined, a click toggles, the hotspot sits over the title strip.
    envGroupLabel_ = new GroupLabel(S(L::Controls::kShapeLabel).rect(), "ENV", /*underlined*/ true);
    frame->addView(envGroupLabel_);
    {
        auto *oneShotHotspot = new ClickHotspot(S(L::Controls::kShapeLabel).rect());
        oneShotHotspot->onClick = [this]() { ToggleOneShot(); };
        frame->addView(oneShotHotspot);
    }
    frame->addView(new GroupLabel(S(L::Controls::kOutputLabel).rect(), "OUTPUT"));

    frame->addView(new Caption(S(L::Controls::kRootLabel).rect(), "ROOT", SystemSemibold(7.9), T.knobLabel, 0.9));
    rootSeg_ = new SegDisplay(S(L::Controls::kRootSeg).rect(), this, kTagRootSeg, 1, 99, false);
    frame->addView(rootSeg_);
    voiceModeChip_ = new Chip(S(L::Controls::kVoiceModeToggle).rect(), this, kTagVoiceMode, "POLY", ToggleChipStyle());
    frame->addView(voiceModeChip_);
    // ANALOG: how much of the VOICE TUNING table this preset hears.
    analogKnob_ = new MiniKnob(S(L::Controls::kAnalogKnob).rect(), this, kTagMiniAnalog, 0, 100);
    frame->addView(analogKnob_);
    portamentoKnob_ = new MiniKnob(S(L::Controls::kPortamentoKnob).rect(), this, kTagMiniPortamento, 0, 100);
    frame->addView(portamentoKnob_);
    voiceCountChip_ = new Chip(S(L::Controls::kVoiceCountToggle).rect(), this, kTagVoiceCount, "6 v.", ToggleChipStyle());
    frame->addView(voiceCountChip_);
    lfoTargetChip_ = new Chip(S(L::Controls::kLfoTargetToggle).rect(), this, kTagLfoTarget, "PITCH", ToggleChipStyle());
    frame->addView(lfoTargetChip_);
    filterBypassChip_ = new Chip(S(L::Controls::kFilterBypassToggle).rect(), this, kTagFilterBypass, "OFF",
                                 ToggleChipStyle());
    frame->addView(filterBypassChip_);
    lpfSlopeChip_ = new Chip(S(L::Controls::kLpfSlopeToggle).rect(), this, kTagLpfSlope, "24 dB", ToggleChipStyle());
    frame->addView(lpfSlopeChip_);
    lpfKeyKnob_ = new MiniKnob(S(L::Controls::kLpfKeyKnob).rect(), this, kTagMiniLpfKey, 0, 100);
    frame->addView(lpfKeyKnob_);
    // TEMP debug: ladder bass compensation 0 (pure ladder) .. 100 (kLadderBassCompAmount).
    bassCompKnob_ = new MiniKnob(S(L::Controls::kBassCompKnob).rect(), this, kTagMiniBassComp, 0, 100);
    frame->addView(bassCompKnob_);
    envVelKnob_ = new MiniKnob(S(L::Controls::kEnvVelKnob).rect(), this, kTagMiniVelEnv, 0, 100);
    frame->addView(envVelKnob_);
    // ENV2 stage minis over the ENV1 stages they mirror.
    {
        const Rc cells[4] = {L::Controls::kEnv2AttackKnob, L::Controls::kEnv2DecayKnob,
                             L::Controls::kEnv2SustainKnob, L::Controls::kEnv2ReleaseKnob};
        for (int i = 0; i < 4; ++i) {
            env2Knobs_[i] = new MiniKnob(S(cells[i]).rect(), this, kTagMiniEnv2Attack + i, 0, 100);
            frame->addView(env2Knobs_[i]);
        }
    }
    // SAMPLE DELAY drives a knob POSITION through the cubic law (mac
    // `sampleDelayKnobBinding`); the document stores the samples.
    sampleDelayKnob_ = new MiniKnob(S(L::Controls::kSampleDelayKnob).rect(), this, kTagMiniSampleDelay,
                                    -oxo::sampler::kSampleDelayKnobPositionMax,
                                    oxo::sampler::kSampleDelayKnobPositionMax);
    frame->addView(sampleDelayKnob_);
    chorusChip_ = new Chip(S(L::Controls::kChorusToggle).rect(), this, kTagChorus, "CHORUS", ToggleChipStyle());
    frame->addView(chorusChip_);
    velLevelKnob_ = new MiniKnob(S(L::Controls::kLevelVelKnob).rect(), this, kTagMiniVelLevel, 0, 100);
    frame->addView(velLevelKnob_);

    for (int i = 0; i < kKnobCount; ++i) {
        const KnobSpec &spec = kKnobSpecs[i];
        knobs_[i] = themedKnob(spec.cell, kTagKnobBase + i, spec.min, spec.max, spec.themed, spec.name,
                               spec.markerCount);
    }
    // The filter ENV amount knob's LABEL is the source switch (mac
    // `envSourceToggle`): a transparent hotspot over the label strip, added
    // after the knob so it wins the hit test.
    {
        auto *envSourceHotspot = new ClickHotspot(S(L::Controls::kEnvSourceLabel).rect());
        envSourceHotspot->onClick = [this]() { CycleFilterEnvSource(); };
        frame->addView(envSourceHotspot);
    }
    // Double-click resets to the PRESET default (mac
    // `resetSelectedSlotValueToDefault`), which is simply what a fresh slot
    // holds — one source of truth, no second table of numbers to drift.
    oxo::sampler::SamplePresetSlotDoc defaults;
    for (int i = 0; i < kKnobCount; ++i) {
        if (const int *field = SlotKnobField(defaults, i)) knobs_[i]->setDefaultValue(*field);
    }
    startKnob_->setDefaultValue(defaults.sampleStartPm);
    endKnob_->setDefaultValue(defaults.sampleEndPm);
    loopKnob_->setDefaultValue(defaults.sampleLoopPm);
    randomKnob_->setDefaultValue(defaults.randomStartPerc);
    xfadeKnob_->setDefaultValue(defaults.loopCrossfadePerc);
    portamentoKnob_->setDefaultValue(defaults.portamentoTime);
    lpfKeyKnob_->setDefaultValue(defaults.filterKeyToLpf);
    bassCompKnob_->setDefaultValue(defaults.filterBassComp);
    analogKnob_->setDefaultValue(defaults.analog);
    env2Knobs_[0]->setDefaultValue(defaults.env2Attack);
    env2Knobs_[1]->setDefaultValue(defaults.env2Decay);
    env2Knobs_[2]->setDefaultValue(defaults.env2Sustain);
    env2Knobs_[3]->setDefaultValue(defaults.env2Release);
    sampleDelayKnob_->setDefaultValue(oxo::sampler::KnobPositionForSampleDelay(defaults.outputSampleDelay));
    envVelKnob_->setDefaultValue(defaults.filterVelToEnv);
    velLevelKnob_->setDefaultValue(defaults.velToLevel);
    // The REC knobs reset to 0 (mac onDoubleTap).
    recInputKnob_->setDefaultValue(0);
    recMonitorKnob_->setDefaultValue(0);
}

// ---- Model -> views ----------------------------------------------------------

void OxoDrumsEditorViewWin::RefreshAll() {
    RefreshTopBar();
    RefreshSlotSection();
    RefreshWaveform();
}

// mac SampleStore.presetSizeText: base64 inflation is ESTIMATED for the
// audio (encoding megabytes per view pass buys nothing), the rest encoded
// for real, cached on the slots' audio signature.
std::string OxoDrumsEditorViewWin::PresetSizeText() {
    std::string signature;
    std::size_t audioBytes = 0;
    for (const auto &slot : samplePreset_.slots) {
        const std::size_t count = slot.sampleData.size();
        audioBytes += ((count + 2) / 3) * 4;
        signature += slot.sampleID + ":" + std::to_string(count) + ";";
        for (const auto &layer : slot.sampleLayers) {
            audioBytes += ((layer.sampleData.size() + 2) / 3) * 4;
            signature += layer.sampleID + ":" + std::to_string(layer.sampleData.size()) + ";";
        }
    }
    if (signature == presetSizeSignature_ && !presetSizeText_.empty()) {
        return presetSizeText_;
    }
    oxo::sampler::SamplePresetDoc stripped = samplePreset_;
    for (auto &slot : stripped.slots) {
        slot.sampleData.clear();
        for (auto &layer : slot.sampleLayers) layer.sampleData.clear();
    }
    const std::size_t bytes = audioBytes + oxo::sampler::EncodeSamplePresetJSON(stripped).size();
    char text[32];
    if (bytes >= 1000000) {
        std::snprintf(text, sizeof(text), "%.1f MB", (double)bytes / 1000000.0);
    } else {
        std::snprintf(text, sizeof(text), "%.0f KB", (double)bytes / 1000.0);
    }
    presetSizeSignature_ = signature;
    presetSizeText_ = text;
    return presetSizeText_;
}


void OxoDrumsEditorViewWin::RefreshTopBar() {
    if (presetNameLabel_ != nullptr) presetNameLabel_->setText(samplePreset_.presetName.c_str());
    if (volumeKnob_ != nullptr) {
        volumeKnob_->setValue(
            (float)std::lround(NormalizedForMasterDb(samplePreset_.masterOutputDb, kMasterCenterDb) * 1000.0));
        volumeKnob_->invalid();
    }
    if (eqWaveButton_ != nullptr) eqWaveButton_->setLit(selectedSlot().eqOn);
    if (recChip_ != nullptr) recChip_->setActive(drums_.liveRecord);
    if (midiInChip_ != nullptr) midiInChip_->setActive(midiInCapture_);
    if (mixerChip_ != nullptr) mixerChip_->setActive(drums_.mixerVisible);
    for (int engine = 0; engine < drumsmodel::kEngineCount; ++engine) {
        const int db = drums_.summary.engines[(std::size_t)engine].levelDb;
        const float value = (float)std::lround(NormalizedForMasterDb(db) * 1000.0);
        for (winui::MiniKnob *knob : {engineLevelKnobs_[engine], mixerEngineLevelKnobs_[engine]}) {
            if (knob == nullptr || knob->getValue() == value) continue;
            knob->setValue(value);
            knob->invalid();
        }
    }
    RefreshVoiceTuningChip();
}

// The top-bar VOICE TUNING chip is gone (2026-09-30); the dialog and its
// table survive, so this is a no-op kept for the call sites.
void OxoDrumsEditorViewWin::RefreshVoiceTuningChip() {}

// ---- Voice tuning ---------------------------------------------------------------

void OxoDrumsEditorViewWin::OpenVoiceTuningDialog() {
    if (voiceTuningDialog_ == nullptr) return;
    voiceTuningDialog_->setTuning(voiceTuning_);
    voiceTuningDialog_->show();
}

// Every dialog edit: saved (plugin-global file) and pushed; the engine
// applies it to the next note-ons. Not preset state, not undoable.
void OxoDrumsEditorViewWin::SetVoiceTuning(const oxo::sampler::VoiceTuningConfig &tuning) {
    voiceTuning_ = tuning;
    storage::SaveVoiceTuning(voiceTuning_);
    PushVoiceTuning();
    RefreshVoiceTuningChip();
}

void OxoDrumsEditorViewWin::PushVoiceTuning() {
    if (hooks_.applyVoiceTuning == nullptr) return;
    std::int32_t values[oxo::sampler::kVoiceTuningBufferCount];
    for (int v = 0; v < oxo::sampler::kVoicesPerSlot; ++v) {
        for (int p = 0; p < oxo::sampler::kVoiceTuningParamCount; ++p) {
            values[v * oxo::sampler::kVoiceTuningParamCount + p] = (std::int32_t)voiceTuning_.values[v][p];
        }
    }
    hooks_.applyVoiceTuning(hooks_.engine, values, oxo::sampler::kVoiceTuningBufferCount);
}

// mac `envSourceToggle`: ENV1 -> ENV2 -> -ENV2 -> ENV1; the ENV knob's label
// and the ENV2 minis' dimming follow.
void OxoDrumsEditorViewWin::CycleFilterEnvSource() {
    auto &slot = selectedSlot();
    slot.filterEnvSource = (oxo::sampler::ClampFilterEnvSource(slot.filterEnvSource) + 1) % 3;
    ShowLastChanged("ENV SOURCE", FilterEnvSourceLabel(slot.filterEnvSource));
    if (drums_.IsMultiPadSelected()) {
        EditSelectedPadsParam(OxoDrumsPadParamFilterEnvSource, OxoDrumsPadParamAbsolute, slot.filterEnvSource);
        ReportParameterEdits(/*silent*/ true);
        RefreshSlotSection();
        return;
    }
    ApplySampleConfigToEngine();
    RefreshSlotSection();
}

// mac `oneShotToggle`: ENV1 out of the path and note-off ignored — the hit
// plays to its end; ENV2 runs A-D-S, its RELEASE never sounds.
void OxoDrumsEditorViewWin::ToggleOneShot() {
    auto &slot = selectedSlot();
    slot.oneShot = !slot.oneShot;
    ShowLastChanged("ENV MODE", slot.oneShot ? "ONE-SHOT" : "ENV");
    if (drums_.IsMultiPadSelected()) {
        EditSelectedPadsParam(OxoDrumsPadParamOneShot, OxoDrumsPadParamAbsolute, slot.oneShot ? 1 : 0);
        ReportParameterEdits(/*silent*/ true);
        RefreshSlotSection();
        return;
    }
    ApplySampleConfigToEngine();
    RefreshSlotSection();
}

namespace {
template <typename Control>
void SetControlValue(Control *control, int value) {
    if (control == nullptr) return;
    control->setValue((float)value);
    control->invalid();
}
} // namespace

// Model -> the panel's controls (everything but the waveform block, which has
// RefreshWaveform). Called after every edit, adoption and undo step.
void OxoDrumsEditorViewWin::RefreshSlotSection() {
    const auto &slot = selectedSlot();
    const bool inputEnabled = samplePreset_.recInputMode != 0;
    // ---- REC group
    if (inputToggle_ != nullptr) inputToggle_->setMode(samplePreset_.recInputMode);
    SetControlValue(recInputKnob_, samplePreset_.recInputGain);
    if (recMonitorKnob_ != nullptr) {
        // MONITOR is inert while INPUT is off (mac `recMonitorInteractive`).
        SetControlValue(recMonitorKnob_, samplePreset_.recMonitorLevel);
        recMonitorKnob_->setDimmed(!inputEnabled, 0.45);
    }
    if (recButton_ != nullptr) recButton_->setEnabledButton(inputEnabled);
    RefreshRecButton();

    // ---- Wave row
    const bool hasAudio = !slot.sampleData.empty();
    const bool multi = drums_.IsMultiPadSelected();
    if (editButton_ != nullptr) editButton_->setEnabledButton(hasAudio && !multi);
    if (trimButton_ != nullptr) trimButton_->setEnabledButton(hasAudio && !multi);
    SetControlValue(gainField_, slot.sampleGainDb);
    if (singleCycleField_ != nullptr) {
        singleCycleField_->setText(SingleCycleLabel(slot.sampleSingleCycleSmpl), slot.sampleSingleCycleSmpl != 0);
        singleCycleField_->setEnabledButton(!multi);
    }
    const oxo::sampler::SlotConfig trim = TrimConfigForDoc(selectedSlot());
    const int waveCount = oxo::sampler::WaveCountForSlot(trim.sampleLengthSmpl, trim.sampleSingleCycleSmpl);
    if (wavePositionSlider_ != nullptr) {
        // POSITION only while browsing a wavetable (mac `waveCount > 0`).
        wavePositionSlider_->setVisible(waveCount > 0);
        wavePositionSlider_->setDimmed(multi);
        SetControlValue(wavePositionSlider_, oxo::sampler::WavePositionPermilleForSlot(trim));
    }
    if (prevButton_ != nullptr) prevButton_->setEnabledButton(!multi);
    if (nextButton_ != nullptr) nextButton_->setEnabledButton(!multi);
    if (waveform_ != nullptr) waveform_->setLayerChipsDisabled(multi);
    panelWaveCount_ = waveCount;
    SetControlValue(startKnob_, slot.sampleStartPm);
    SetControlValue(endKnob_, slot.sampleEndPm);
    const bool loopOff = slot.loopMode == oxo::sampler::kLoopModeOff;
    if (loopKnob_ != nullptr) {
        SetControlValue(loopKnob_, slot.sampleLoopPm);
        loopKnob_->setDimmed(loopOff);
    }
    SetControlValue(randomKnob_, slot.randomStartPerc);
    if (loopModeChip_ != nullptr) {
        loopModeChip_->setLabel(LoopModeLabel(slot.loopMode));
        loopModeChip_->setBorderColor(loopOff ? winui::T.chipBorder
                                              : winui::Fade(winui::Hex(0x78C4D2), 0.72));
    }
    if (xfadeLabel_ != nullptr) xfadeLabel_->setDimmed(loopOff);
    if (xfadeKnob_ != nullptr) {
        SetControlValue(xfadeKnob_, slot.loopCrossfadePerc);
        xfadeKnob_->setDimmed(loopOff);
    }

    // ---- Controls row
    if (rootSeg_ != nullptr) SetControlValue(rootSeg_, std::clamp(slot.rootKey, 1, 99));
    const bool poly = slot.synthVoiceMode == oxo::sampler::kSynthVoiceModePoly;
    if (voiceModeChip_ != nullptr) voiceModeChip_->setLabel(poly ? kPolyLabel : "MONO");
    // PORTAMENTO only does anything on a MONO slot: hidden, not dimmed, on a
    // POLY one (mac parity).
    if (portamentoKnob_ != nullptr) {
        portamentoKnob_->setVisible(!poly);
        SetControlValue(portamentoKnob_, slot.portamentoTime);
    }
    // POLY: the same spot holds the voice count (4 / 6 / 8).
    if (voiceCountChip_ != nullptr) {
        voiceCountChip_->setVisible(kShowsPolyVoiceCount && poly);
        voiceCountChip_->setLabel(std::to_string(slot.polyVoiceCount) + " v.");
    }
    if (lfoTargetChip_ != nullptr) {
        lfoTargetChip_->setLabel(LfoTargetLabel(slot.lfoTarget));
        // LFO->LOOP is inert in RETRIG phase mode, LFO->POS without a wave grid:
        // dim the label, keep it tappable.
        const bool inert = (slot.lfoTarget == 2 && slot.lfoPhaseMode == 0) ||
            (slot.lfoTarget == 4 &&
             oxo::sampler::WaveCountForSlot(slot.sampleLengthSmpl, slot.sampleSingleCycleSmpl) <= 0);
        lfoTargetChip_->setTextColor(inert ? winui::Fade(winui::T.chipText, 0.35) : winui::T.chipText);
    }
    // FILTER OFF: the whole section dims (still editable, the values are kept
    // for when it comes back).
    const bool bypass = slot.filterBypass;
    if (filterBypassChip_ != nullptr) {
        filterBypassChip_->setLabel(bypass ? "OFF" : "ON");
        filterBypassChip_->setTextColor(bypass ? winui::Fade(winui::T.chipText, 0.35) : winui::T.chipText);
    }
    if (lpfSlopeChip_ != nullptr) {
        lpfSlopeChip_->setLabel(LpfSlopeChipLabel(slot.filterLpfSlopeDb));
        lpfSlopeChip_->setTextColor(bypass ? winui::Fade(winui::T.chipText, 0.45) : winui::T.chipText);
    }
    const bool isBp = slot.filterLpfSlopeDb == oxo::sampler::kLpfSlopeBp;
    for (winui::MiniKnob *mini : {lpfKeyKnob_, envVelKnob_}) {
        if (mini != nullptr) mini->setDimmed(bypass);
    }
    if (bassCompKnob_ != nullptr) bassCompKnob_->setDimmed(bypass || isBp);
    SetControlValue(lpfKeyKnob_, slot.filterKeyToLpf);
    SetControlValue(envVelKnob_, slot.filterVelToEnv);
    SetControlValue(bassCompKnob_, slot.filterBassComp);
    SetControlValue(analogKnob_, slot.analog);
    // ENV2 minis: dim while the ENV amount follows ENV1 (still editable);
    // ONE-SHOT dims the RELEASE mini on its own (never released).
    {
        const int values[4] = {slot.env2Attack, slot.env2Decay, slot.env2Sustain, slot.env2Release};
        const bool env1 = slot.filterEnvSource == oxo::sampler::kFilterEnvSourceAmp;
        for (int i = 0; i < 4; ++i) {
            SetControlValue(env2Knobs_[i], values[i]);
            if (env2Knobs_[i] != nullptr) env2Knobs_[i]->setDimmed(env1 || (i == 3 && slot.oneShot));
        }
    }
    if (envGroupLabel_ != nullptr) envGroupLabel_->setLabel(slot.oneShot ? "ONE-SHOT" : "ENV");
    if (knobs_[kKnobEnv] != nullptr) {
        knobs_[kKnobEnv]->setLabel(FilterEnvSourceLabel(slot.filterEnvSource), /*underlined*/ true);
    }
    RefreshVoiceTuningChip();
    if (eqWaveButton_ != nullptr) {
        eqWaveButton_->setLit(slot.eqOn);
        eqWaveButton_->setEnabledButton(!multi);
    }
    if (chorusChip_ != nullptr) {
        chorusChip_->setLabel(slot.chorusMode == 0 ? "CHORUS"
                                                   : std::string("CHR ") + ChorusModeLabel(slot.chorusMode));
        chorusChip_->setTextColor(slot.chorusMode == 0 ? winui::Fade(winui::T.chipText, 0.35) : winui::T.chipText);
    }
    SetControlValue(velLevelKnob_, slot.velToLevel);
    SetControlValue(sampleDelayKnob_, oxo::sampler::KnobPositionForSampleDelay(slot.outputSampleDelay));
    auto &mutableSlot = selectedSlot();
    for (int i = 0; i < kKnobCount; ++i) {
        if (knobs_[i] == nullptr) continue;
        if (const int *field = SlotKnobField(mutableSlot, i)) SetControlValue(knobs_[i], *field);
        const bool filterKnob = i >= kKnobHpf && i <= kKnobEnv;
        // ONE-SHOT takes ENV1 out of the path: its knobs dim like a bypassed
        // filter's (still editable, the values are kept for when ENV comes back).
        const bool env1Knob = i >= kKnobAttack && i <= kKnobRelease;
        knobs_[i]->setDimmed((filterKnob && bypass) || (env1Knob && slot.oneShot), 0.45);
    }
    ApplyPanelModulation();
    SyncEqToSlot();
}

void OxoDrumsEditorViewWin::ApplyPanelModulation() {
    const auto mod = [this](int code) { return panelModulation_[(std::size_t)(code - 1)]; };
    // START / END / LOOP are permille knobs: a lane step is percent (x10).
    if (startKnob_ != nullptr) startKnob_->setModulation(mod(1) * 10);
    if (endKnob_ != nullptr) endKnob_->setModulation(mod(2) * 10);
    if (loopKnob_ != nullptr) loopKnob_->setModulation(mod(3) * 10);
    const std::pair<int, int> knobTargets[] = {{kKnobHpf, 4}, {kKnobAttack, 6}, {kKnobRelease, 7}, {kKnobPan, 8},
                                               {kKnobLevel, 9}, {kKnobFine, 11}, {kKnobDecay, 15}};
    for (const auto &[knob, code] : knobTargets) {
        if (knobs_[knob] != nullptr) knobs_[knob]->setModulation(mod(code));
    }
    if (knobs_[kKnobLpf] != nullptr) knobs_[kKnobLpf]->setModulation(mod(5) * oxo::sampler::kFilterFineScale);
    const auto &slot = selectedSlot();
    // SLICE: the lane's 1-based absolute slice, marked as an offset from the
    // handle's wave (mac `positionSliceModulationPermille`).
    if (wavePositionSlider_ != nullptr) {
        const int slice = mod(13);
        int permille = 0;
        if (slice > 0 && panelWaveCount_ > 1) {
            permille = (std::min(slice, panelWaveCount_) - 1) * 1000 / (panelWaveCount_ - 1)
                - (int)std::lround(wavePositionSlider_->getValue());
        }
        wavePositionSlider_->setModulationPermille(permille);
    }
    // LOOP MODE is discrete (25 per mode, the engine's rounding): the chip
    // reads the mode the engine plays, in the modulation colour.
    if (loopModeChip_ != nullptr) {
        const int base = (int)slot.loopMode;
        int mode = base;
        if (const int m = mod(10); m != 0) {
            mode = std::clamp(base + (m > 0 ? m + 12 : m - 12) / 25,
                              (int)oxo::sampler::kLoopModeOff, (int)oxo::sampler::kLoopModeAlternate);
        }
        loopModeChip_->setLabel(LoopModeLabel(mode));
        loopModeChip_->setTextColor(mode != base ? winui::T.knobModulation : LoopModeStyle().text);
    }
}

// The Rec button's look (mac `recordButton`): under INPUT SYNC the kernel
// owns the take and the chip shows ITS state only — armed to start = lit
// sweeping in from the left over the grid step, armed to stop = grey sweeping
// in over the remaining take; otherwise lit while the hold records.
void OxoDrumsEditorViewWin::RefreshRecButton() {
    const bool syncMode = IsRecSyncMode(samplePreset_.recInputMode);
    const int state = captureSyncState_;
    const double phase = captureSyncPhase_;
    const bool recording = state == kCaptureSyncIdle ? (!syncMode && recHeld_)
                                                     : state != kCaptureSyncArmedStart;
    if (recButton_ != nullptr) {
        double litFraction = 0.0;
        bool fromRight = false;
        switch (state) {
            case kCaptureSyncArmedStart: litFraction = phase; break;
            case kCaptureSyncArmedStop: litFraction = 1.0 - phase; fromRight = true; break;
            case kCaptureSyncRecording: litFraction = 1.0; break;
            default: litFraction = recording ? 1.0 : 0.0; break;
        }
        const bool lit = state == kCaptureSyncArmedStop ? phase < 0.5
                       : state == kCaptureSyncArmedStart ? phase > 0.5
                                                         : recording;
        recButton_->setLook(litFraction, fromRight, lit);
    }
    if (recordingBadge_ != nullptr) {
        recordingBadge_->setState(recording, syncMode ? captureBarPhase_ : -1.0);
    }
}

// Model -> the waveform block: trim bounds, play points (the engine's
// TranslatePosition), X-FADE ramps (ResolvePlayRegion's clamps, both sides),
// gain, the info line. The decode itself is LoadWaveformSamples.
void OxoDrumsEditorViewWin::RefreshWaveform() {
    if (waveform_ == nullptr) return;
    LoadWaveformSamples();
    SyncAudioEditorToSlot();
    const oxo::sampler::SamplePresetSlotDoc &slot = selectedSlot();
    const oxo::sampler::SampleEditBounds bounds = SelectedSlotBounds();
    waveform_->setBounds(bounds.totalLength, bounds.start, bounds.end);
    waveform_->setGainDb(slot.sampleGainDb);
    waveform_->setInfo(SelectedSlotCosmeticFileName(), VisibleLayerData().size());
    // No `+` chip in Drums: the cap passed IS the count (the chip shows below it).
    waveform_->setLayers(SummaryVisibleLayer(), SummaryLayerCount(), SummaryLayerCount());
    if (bounds.totalLength <= 0) {
        waveform_->setPlayPoints(false, 0, 0, 0);
        waveform_->setCrossfade(0, 0, 0, 0);
        return;
    }
    // mac `playPoints`: trim start + round(pm / 1000 * usable) + fine offset,
    // clamped into the usable portion.
    const double usable = (double)(bounds.end - bounds.start);
    const auto translate = [&](int pm, int offset) {
        const double position = (double)bounds.start + std::round((double)pm / 1000.0 * usable) + (double)offset;
        return std::clamp(position, (double)bounds.start, (double)bounds.end);
    };
    const double start = translate(slot.sampleStartPm, slot.sampleStartOffsetSmpl);
    const double end = translate(slot.sampleEndPm, slot.sampleEndOffsetSmpl);
    const double loop = translate(slot.sampleLoopPm, slot.sampleLoopOffsetSmpl);
    waveform_->setPlayPoints(true, start, end, loop);
    // mac `loopCrossfade`: the fade the knob wants (min(perc x playable,
    // loop / 2)) and, per side of the seam, how much the FILE can feed.
    double before = 0.0, after = 0.0;
    const double loopMin = std::min(loop, end), loopMax = std::max(loop, end);
    const double loopLen = loopMax - loopMin;
    if (slot.loopMode != oxo::sampler::kLoopModeOff && slot.loopCrossfadePerc > 0 && loopLen > 0.0) {
        const double wanted = std::min((double)slot.loopCrossfadePerc / 100.0 * std::abs(end - start), loopLen / 2.0);
        before = std::min(wanted, std::max(loopMin, 0.0));
        after = std::min(wanted, std::max((double)bounds.totalLength - loopMax, 0.0));
    }
    waveform_->setCrossfade(before, after, loopMin, loopMax);
}


namespace {

// Window zoom presets (the logo's click menu), percent of the design
// canvas. 25% steps + 115% (mac `hostedZoomStepsPercent`); 50% sits below
// kMinUserZoom (the 0.85 text-legibility floor), so it is not offered (75%
// is clamped up to it).
constexpr int kZoomStepsPercent[] = {75, 100, 115, 125, 150};
constexpr int kZoomStepCount = (int)(sizeof(kZoomStepsPercent) / sizeof(int));

} // namespace

// ---- Hamburger menu --------------------------------------------------------
//
// mac `openMenuDropdown`. `menuActions_` carries what was actually built, so a
// conditional row cannot shift an index.

void OxoDrumsEditorViewWin::OpenMenuDropdown() {
    if (dropdown_ == nullptr) return;
    std::vector<winui::DropdownList::Item> items;
    menuActions_.clear();
    const auto add = [&](const std::string &label, MenuAction action, bool enabled = true,
                         bool active = false) {
        items.push_back({label, active, enabled, /*separator*/ false});
        menuActions_.push_back(action);
    };
    const auto separator = [&]() {
        items.push_back({"", false, false, /*separator*/ true});
        menuActions_.push_back(MenuAction::kNone);
    };
    add("Initialize", MenuAction::kInitialize);
    separator();
    // The pad clipboard on the selected pad (the whole slot, every layer,
    // shared with Oxo Simple's "Copy preset").
    add("Copy Preset", MenuAction::kCopySlot);
    add("Paste Preset", MenuAction::kPasteSlot,
        storage::PadClipboardHasContent());
    separator();
    add(midiLearnActive_ ? "Exit MIDI Learn" : "MIDI Learn", MenuAction::kMidiLearn, true,
        midiLearnActive_);
    separator();
    // INDIVIDUAL OUTPUTS: a monitoring escape hatch, not document state.
    add("Bypass individual outputs", MenuAction::kBypassOutputs, true, bypassIndividualOutputs_);
    separator();
    // Like the mac: the row opens a SIDE panel and this menu stays up (the
    // trailing chevron says a second list is coming). The index is kept
    // because the submenu hangs off that row.
    exportImportMenuIndex_ = (int)items.size();
    add("Export/Import  >", MenuAction::kExportImport);
    items.back().opensSubmenu = true;
    separator();
    uiSizeMenuIndex_ = (int)items.size();
    add("UI size  >", MenuAction::kUiSize);
    items.back().opensSubmenu = true;
    add("Settings", MenuAction::kSettings);
#if defined(_WIN32) || defined(__linux__)
    add("Check for updates...", MenuAction::kCheckForUpdates, !updateCheck_.Running());
#endif
    add("About", MenuAction::kAbout);
    dropdownKind_ = DropdownKind::kMenu;
    winui::DropdownList::Layout layout;
    layout.width = 200.0;
    // Anchored under the hamburger, right-aligned with it (the panel would run
    // off the canvas otherwise).
    layout.offsetX = -168.0;
    dropdown_->setAccent(winui::T.dialogAccent);
    dropdown_->show(DL::TopBar::kMenu.rect(), std::move(items), layout);
}

// Window zoom presets (click on the logo): each row sets userZoom_
// outright — the same recipe as SetUIMaxContentWidth's re-clamp. The active
// row is the step nearest the CURRENT zoom (the corner drag allows any zoom,
// so it rarely IS a step exactly).
// Two columns like the mac (`openHostedZoomDropdown`): zoom steps left, the
// theme library (factory + user folder) right, the shorter column padded with
// blank inert rows. Row-major grid: row r = { zoom[r], theme[r] }.
int OxoDrumsEditorViewWin::NearestZoomStep() const {
    int nearest = 0;
    for (int i = 1; i < kZoomStepCount; ++i) {
        if (std::abs(kZoomStepsPercent[i] / 100.0 - userZoom_) <
            std::abs(kZoomStepsPercent[nearest] / 100.0 - userZoom_)) {
            nearest = i;
        }
    }
    return nearest;
}

void OxoDrumsEditorViewWin::ApplyZoomStep(int step) {
    if (step < 0 || step >= kZoomStepCount) return;
    userZoom_ = std::clamp(kZoomStepsPercent[step] / 100.0, kMinUserZoom, MaxUserZoom());
    requestedZoom_ = userZoom_;
    if (frame != nullptr) frame->setZoom(totalZoom());
    requestHostResize(kDesignWidth, DesignHeight(), &requestedWidth_);
}

// Menu > "UI size": the logo menu's zoom column alone, beside the still-open
// menu (like Export/Import).
void OxoDrumsEditorViewWin::OpenUiSizeSubmenu() {
    if (dropdown_ == nullptr) return;
    browserTrackSubmenu_.clear();
    const int nearest = NearestZoomStep();
    std::vector<winui::DropdownList::Item> items;
    for (int i = 0; i < kZoomStepCount; ++i) {
        items.push_back({std::to_string(kZoomStepsPercent[i]) + "%", i == nearest});
    }
    uiSizeSubmenuOpen_ = true;
    dropdown_->showSubmenu(uiSizeMenuIndex_, std::move(items), 120.0);
}

void OxoDrumsEditorViewWin::OpenZoomMenu() {
    if (dropdown_ == nullptr) return;
    const int nearest = NearestZoomStep();
    zoomMenuThemes_ = wintheme::Presets();
    const std::optional<wintheme::Theme> active = wintheme::PresetMatching(theme_);
    const int rows = std::max(kZoomStepCount, (int)zoomMenuThemes_.size());
    std::vector<winui::DropdownList::Item> items;
    const auto blank = []() {
        winui::DropdownList::Item item;
        item.enabled = false;
        return item;
    };
    for (int row = 0; row < rows; ++row) {
        if (row < kZoomStepCount) {
            items.push_back({std::to_string(kZoomStepsPercent[row]) + "%", row == nearest});
        } else {
            items.push_back(blank());
        }
        if (row < (int)zoomMenuThemes_.size()) {
            const wintheme::Theme &preset = zoomMenuThemes_[(std::size_t)row];
            items.push_back({preset.name.empty() ? "untitled" : preset.name,
                             active.has_value() && active->id == preset.id});
        } else {
            items.push_back(blank());
        }
    }
    dropdownKind_ = DropdownKind::kZoom;
    winui::DropdownList::Layout layout;
    layout.columns = 2;
    layout.width = 260.0; // mac `openHostedZoomDropdown`: two roomy columns
    layout.offsetX = 90.0; // the grid centres on the anchor; keep it inside the canvas
    dropdown_->setAccent(winui::T.dialogAccent);
    dropdown_->show(DL::TopBar::kLogo.rect(), std::move(items), layout);
}

// mac `DrumsStore.requestInitialize`: everything back to a fresh instance;
// asks first unless the document still is one (selection aside).
void OxoDrumsEditorViewWin::InitializeDocument() {
    if (hooks_.initializeDocument == nullptr) return;
    PushPresetBlobNow();
    const auto initialize = [this]() {
        hooks_.initializeDocument(hooks_.engine);
        currentPresetFile_.clear();
        AdoptEngineDocumentChanges();
        RefreshPattern();
    };
    if (hooks_.documentIsDefault != nullptr && hooks_.documentIsDefault(hooks_.engine) != 0) {
        initialize();
        return;
    }
    AskConfirm("Initialize", "Reset every track, kit and pattern to a new instance ?", "Initialize", initialize);
}

// The menu's Copy / Paste Preset = the PAD clipboard on the selected pad
// (the whole slot, every layer, shared with Oxo Simple's "Copy preset").
void OxoDrumsEditorViewWin::CopySelectedSlotToClipboard() { CopyPadToClipboard(drums_.summary.selectedPad); }

void OxoDrumsEditorViewWin::PasteClipboardIntoSelectedSlot() { PastePadFromClipboard(drums_.summary.selectedPad); }

// CMake stamps OXO_MARKETING_VERSION / OXO_BUILD_NUMBER from the xcodeproj as
// UNQUOTED number tokens (quotes do not survive the MSVC/Ninja command line);
// stringified here into the same "1.22 (14)" the mac About reads from its
// bundle.
#define OXO_ABOUT_STR2(x) #x
#define OXO_ABOUT_STR(x) OXO_ABOUT_STR2(x)

void OxoDrumsEditorViewWin::ShowAboutDialog() {
    if (aboutDialog_ == nullptr) return;
#if defined(OXO_MARKETING_VERSION) && defined(OXO_BUILD_NUMBER)
    const std::string version = "version " OXO_ABOUT_STR(OXO_MARKETING_VERSION)
                                " (" OXO_ABOUT_STR(OXO_BUILD_NUMBER) ")";
#else
    const std::string version = "version ?";
#endif
    aboutDialog_->show(version);
}

// mac `SampleStore.checkForUpdates`: a "Checking…" dialog (its Cancel stops
// the request) while releases.json comes in the background, then the answer
// replaces it (OxoWinUpdateCheck.h = Shared/DrumsUpdateCheck.swift's texts).
// Closing the editor cancels it.
void OxoDrumsEditorViewWin::CheckForUpdates() {
#if (defined(_WIN32) || defined(__linux__)) && defined(OXO_MARKETING_VERSION) && defined(OXO_BUILD_NUMBER)
#if defined(_WIN32)
    const bool started = updateCheck_.Start(L"https://oxo-music.com/releases.json");
#else
    const bool started = updateCheck_.Start("https://oxo-music.com/releases.json");
#endif
    if (modalDialog_ == nullptr || !started) return;
    modalPromptRequiresText_ = false;
    modalDialog_->setConfirmEnabled(true);
    const auto dismissed = [this]() {
        updateCheckDialogOpen_ = false;
        updateCheck_.Cancel();
        SyncModalDialogField();
    };
    modalDialog_->onConfirm = [dismissed](const std::string &) { dismissed(); };
    modalDialog_->onCancel = dismissed;
    modalDialog_->show(winui::ModalDialog::Kind::kAlert, update::kTitle,
                       update::Message({update::Kind::Checking, {}, {}, {}}), "Cancel");
    SyncModalDialogField();
    updateCheckDialogOpen_ = true;
#endif
}

void OxoDrumsEditorViewWin::UpdateCheckArrived() {
#if (defined(_WIN32) || defined(__linux__)) && defined(OXO_MARKETING_VERSION) && defined(OXO_BUILD_NUMBER)
    const std::optional<std::string> body = updateCheck_.Take();
    // Another dialog took its place: the answer is dropped.
    if (!updateCheckDialogOpen_ || modalDialog_ == nullptr || !modalDialog_->isOpen()) return;
    updateCheckDialogOpen_ = false;
#if defined(__linux__)
    const char *platform = "linux";
#else
    const char *platform = "win";
#endif
    const update::State state =
        body ? update::Evaluate(*body, platform, OXO_ABOUT_STR(OXO_MARKETING_VERSION), int(OXO_BUILD_NUMBER))
             : update::State{};
    if (state.kind == update::Kind::Available) {
        AskConfirm(update::kTitle, update::Message(state), "Download page",
                   [page = state.page]() { OpenExternalURL(page.c_str()); });
    } else {
        ShowAlert(update::kTitle, update::Message(state));
    }
#endif
}

// ---- First-run tips (mac `SampleStore` "First-run tips") ----------------------
//
// Seen ONCE, not on every editor open: OK silences it for the rest of the
// host process (shared by every instance in this DLL), "Don't show again"
// writes `tips_dismissed` and is final. Reachable again from About.
namespace {
bool gTipsShownThisProcess = false;
} // namespace

void OxoDrumsEditorViewWin::PresentTipsIfNeeded() {
    if (gTipsShownThisProcess || storage::LoadPreferences().tipsDismissed) return;
    gTipsShownThisProcess = true;
    ShowTipsDialog();
}

// The mac tips (`TipsDialog`, Windows keys) + the bundle's picture.
void OxoDrumsEditorViewWin::ShowTipsDialog() {
    if (tipsDialog_ == nullptr) return;
    VSTGUI::SharedPointer<VSTGUI::CBitmap> image;
    std::ifstream file(storage::ResourcesRoot() / "start_desktop.png", std::ios::binary);
    const std::vector<char> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (!bytes.empty()) {
        if (auto platformBitmap = VSTGUI::getPlatformFactory().createBitmapFromMemory(bytes.data(), (std::uint32_t)bytes.size())) {
            image = VSTGUI::makeOwned<VSTGUI::CBitmap>(platformBitmap);
        }
    }
    tipsDialog_->show({
        "SHIFT + mouse = selection",
        "SHIFT + double-click note = select all notes on row",
        "Right-click = delete note (or selection)",
        "ALT + drag note (or selection) = copy",
        "CTRL + drag up/down on note (or selection) = change the current param lane (velocity, length, etc.)",
    }, image);
}

// ---- MIDI learn --------------------------------------------------------------
//
// The table is plugin-global (`midi_mappings.json`), the mode is not persisted
// at all. The KERNEL applies mapped CCs on the render thread, so they work with
// the editor closed; this side learns, unlearns, and mirrors the moves the
// kernel made back into the document.

void OxoDrumsEditorViewWin::ToggleMIDILearn() {
    if (midiLearnActive_) {
        ExitMIDILearn();
        return;
    }
    midiLearnActive_ = true;
    midiLearnSelection_ = -1;
    RefreshMIDILearnViews();
}

void OxoDrumsEditorViewWin::ExitMIDILearn() {
    if (!midiLearnActive_) return;
    midiLearnActive_ = false;
    midiLearnSelection_ = -1;
    RefreshMIDILearnViews();
}

void OxoDrumsEditorViewWin::SelectMIDILearnElement(int element) {
    if (!midiLearnActive_) return;
    midiLearnSelection_ = element;
    RefreshMIDILearnViews();
}

void OxoDrumsEditorViewWin::UnlearnMIDILearnElement(int element) {
    if (!midiLearnActive_) return;
    if (element < 0 || (std::size_t)element >= midiMappings_.size()) return;
    if (midiMappings_[(std::size_t)element] == 0) return;
    midiMappings_[(std::size_t)element] = 0;
    storage::SaveMidiMappings(midiMappings_);
    PushMIDIMappings();
    RefreshMIDILearnViews();
    ShowLastChanged("MIDI LEARN", std::string(MidiLearnDisplayName(element)) + " CLEARED");
}

void OxoDrumsEditorViewWin::ApplyIncomingCCSeen(int cc, int channel) {
    (void)channel; // any channel learns, like the mac
    if (!midiLearnActive_ || midiLearnSelection_ < 0) return;
    if (cc < 1 || cc > 127) return; // CC 0 (Bank Select) cannot be learned
    const std::size_t element = (std::size_t)midiLearnSelection_;
    if (element >= midiMappings_.size() || midiMappings_[element] == cc) return;
    // Re-learning replaces the previous CC.
    midiMappings_[element] = cc;
    storage::SaveMidiMappings(midiMappings_);
    PushMIDIMappings();
    RefreshMIDILearnViews();
    ShowLastChanged("MIDI LEARN", std::string(MidiLearnDisplayName(midiLearnSelection_)) +
                                      " = CC " + std::to_string(cc));
}

void OxoDrumsEditorViewWin::PushMIDIMappings() {
    if (hooks_.applyMidiMappings == nullptr || midiMappings_.empty()) return;
    hooks_.applyMidiMappings(hooks_.engine, midiMappings_.data(),
                             (std::int32_t)midiMappings_.size());
}

void OxoDrumsEditorViewWin::RefreshMIDILearnViews() {
    const std::vector<int> mappings(midiMappings_.begin(), midiMappings_.end());
    if (midiLearnOverlay_ != nullptr) {
        midiLearnOverlay_->setMappings(mappings);
        midiLearnOverlay_->setSelection(midiLearnSelection_);
        if (midiLearnActive_) {
            midiLearnOverlay_->show();
        } else {
            midiLearnOverlay_->hide();
        }
    }
    if (mixerLearnOverlay_ != nullptr) {
        // A learned send drives the SELECTED pad: only its row offers them.
        const int pad = drums_.summary.selectedPad;
        std::vector<winui::MidiLearnOverlay::Hotspot> hotspots;
        VSTGUI::CRect area;
        for (int fx = 0; fx < oxo::sampler::kFxCount; ++fx) {
            VSTGUI::CRect rect = DL::Mixer::RowKnob(pad, fx + 1).rect();
            rect.inset(2.0, 1.0);
            if (fx == 0) area = rect;
            else area.unite(rect);
            hotspots.push_back({oxo::sampler::kMidiMapSendA + fx, rect});
        }
        if (mixerLearnOverlay_->getViewSize() != area) {
            mixerLearnOverlay_->invalid();
            mixerLearnOverlay_->setViewSize(area);
            mixerLearnOverlay_->setMouseableArea(area);
        }
        mixerLearnOverlay_->setHotspots(std::move(hotspots));
        mixerLearnOverlay_->setMappings(mappings);
        mixerLearnOverlay_->setSelection(midiLearnSelection_);
        if (midiLearnActive_ && drums_.mixerVisible && !drums_.MixerEqOpen()) {
            mixerLearnOverlay_->show();
        } else {
            mixerLearnOverlay_->hide();
        }
    }
    if (globalLearnOverlay_ != nullptr) {
        std::vector<winui::MidiLearnOverlay::Hotspot> hotspots;
        hotspots.push_back({oxo::sampler::kMidiMapMasterOutput, DL::TopBar::kVolume.rect()});
        for (int e = 0; e < drumsmodel::kEngineCount; ++e) {
            hotspots.push_back({oxo::sampler::MidiMapElementForTrackMute(e), DL::Engines::kRow.Mute(e).insetBy(-2.0, -2.0).rect()});
            hotspots.push_back({oxo::sampler::MidiMapElementForTrackLevel(e), DL::Engines::kRow.Level(e).insetBy(-2.0, -2.0).rect()});
        }
        if (drums_.mixerVisible) {
            for (int e = 0; e < drumsmodel::kEngineCount; ++e) {
                hotspots.push_back({oxo::sampler::MidiMapElementForTrackMute(e), DL::Mixer::kTrackRow.Mute(e).insetBy(-2.0, -2.0).rect()});
                hotspots.push_back({oxo::sampler::MidiMapElementForTrackLevel(e), DL::Mixer::kTrackRow.Level(e).insetBy(-2.0, -2.0).rect()});
            }
        } else {
            for (int s = 0; s < drumsmodel::kSceneCount; ++s) {
                hotspots.push_back({oxo::sampler::MidiMapElementForSceneIndex(s), DL::Scenes::Button(s).rect()});
            }
        }
        globalLearnOverlay_->setHotspots(std::move(hotspots));
        globalLearnOverlay_->setMappings(mappings);
        globalLearnOverlay_->setSelection(midiLearnSelection_);
        if (midiLearnActive_) {
            globalLearnOverlay_->show();
        } else {
            globalLearnOverlay_->hide();
        }
    }
    if (exitMidiLearnChip_ != nullptr && exitMidiLearnChip_->isVisible() != midiLearnActive_) {
        exitMidiLearnChip_->invalid(); // the vacated rect, before it stops drawing
        exitMidiLearnChip_->setVisible(midiLearnActive_);
        exitMidiLearnChip_->invalid();
    }
}

void OxoDrumsEditorViewWin::PollMappedCCChanges() {
    if (hooks_.popMidiCCChangeEvent == nullptr) return;
    // Encoded event (kernel): ((slot * 64 + element) << 12) | (value + 2048),
    // -1 = queue empty.
    while (true) {
        const std::int32_t encoded = hooks_.popMidiCCChangeEvent(hooks_.engine);
        if (encoded < 0) return;
        const int key = (int)encoded >> 12;
        const int slotIndex = key / 64;
        const int element = key % 64;
        const int value = ((int)encoded & 0xFFF) - 2048;
        if (slotIndex < 0 || slotIndex >= oxo::sampler::kSlotCount) continue;
        if (element < 0 || element >= oxo::sampler::kMidiMapElementCount) continue;
        // NO undo step, NO config push and NO readout: the engine already
        // holds the value, this only keeps the document (and the host's blob)
        // in step — a CC sweep must not hog the last-changed strip.
        if (!WriteMidiLearnSlotField(samplePreset_.slots[(std::size_t)slotIndex], element, value)) {
            continue;
        }
        if (slotIndex == selectedSlot_) {
            RefreshSlotSection();
            RefreshWaveform();
        }
    }
}

void OxoDrumsEditorViewWin::PollLastCCSeen() {
    if (hooks_.lastCCSeen == nullptr) return;
    // Latest-wins token: (counter << 16) | (channel << 8) | cc, 0 = nothing
    // seen yet. Tracked even out of learn mode, so entering it does not
    // immediately consume a CC that arrived before.
    const std::int32_t encoded = hooks_.lastCCSeen(hooks_.engine);
    if (encoded == lastCCSeenToken_) return;
    lastCCSeenToken_ = encoded;
    if (encoded == 0) return;
    ApplyIncomingCCSeen((int)(encoded & 0x7F), (int)((encoded >> 8) & 0x0F));
}

void OxoDrumsEditorViewWin::OnDropdownSelection(int index) {
    const DropdownKind kind = dropdownKind_;
    dropdownKind_ = DropdownKind::kNone;
    switch (kind) {
        case DropdownKind::kMenu: {
            if (index < 0 || (std::size_t)index >= menuActions_.size()) return;
            switch (menuActions_[(std::size_t)index]) {
                case MenuAction::kInitialize: InitializeDocument(); return;
                case MenuAction::kInitializeEngine: RequestInitializeEngine(drums_.summary.selectedEngine); return;
                case MenuAction::kSaveSelection: RunSaveSelectionDialog(); return;
                case MenuAction::kCopySlot: CopySelectedSlotToClipboard(); return;
                case MenuAction::kPasteSlot: PasteClipboardIntoSelectedSlot(); return;
                case MenuAction::kMidiLearn: ToggleMIDILearn(); return;
                case MenuAction::kBypassOutputs: {
                    bypassIndividualOutputs_ = !bypassIndividualOutputs_;
                    storage::Preferences preferences = storage::LoadPreferences();
                    preferences.bypassIndividualOutputs = bypassIndividualOutputs_;
                    storage::SavePreferences(preferences);
                    if (hooks_.setBypassIndividualOutputs != nullptr) {
                        hooks_.setBypassIndividualOutputs(hooks_.engine, bypassIndividualOutputs_ ? 1 : 0);
                    }
                    RefreshSlotSection();
                    return;
                }
                case MenuAction::kExportImport:
                    // The menu stays open under the submenu, so it is still the
                    // list a later click answers from.
                    dropdownKind_ = DropdownKind::kMenu;
                    OpenExportImportSubmenu();
                    return;
                case MenuAction::kUiSize:
                    dropdownKind_ = DropdownKind::kMenu;
                    OpenUiSizeSubmenu();
                    return;
                case MenuAction::kSettings: OpenSettingsDialog(); return;
                case MenuAction::kCheckForUpdates: CheckForUpdates(); return;
                case MenuAction::kAbout: ShowAboutDialog(); return;
                case MenuAction::kNone: return;
            }
            return;
        }
        case DropdownKind::kZoom: {
            // Row-major two-column grid: even = zoom step, odd = theme.
            if (index < 0) return;
            const int row = index / 2;
            if (index % 2 == 1) {
                if (row < (int)zoomMenuThemes_.size()) SetTheme(zoomMenuThemes_[(std::size_t)row]);
                return;
            }
            ApplyZoomStep(row);
            return;
        }
        case DropdownKind::kTheme: {
            if (index < 0) return;
            if (index < (int)themeMenuThemes_.size()) SetTheme(themeMenuThemes_[(std::size_t)index]);
            return;
        }
        case DropdownKind::kSingleCycle: {
            if (index < 0) return;
            if (index < kSingleCycleOptionCount) {
                SetWaveformSingleCycleOption(kSingleCycleOptions[index]);
            } else if (index == kSingleCycleOptionCount) {
                LockWaveformTrimLength();
            }
            return;
        }
        case DropdownKind::kLayer:
            if (index >= 0) SelectSampleLayer(index);
            return;
        case DropdownKind::kLaneKind: {
            const std::vector<int> &lanes = drumsmodel::ParameterLanes();
            if (index < 0 || (std::size_t)index >= lanes.size() || lanes[(std::size_t)index] < 0) return;
            drums_.laneKind = lanes[(std::size_t)index];
            if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
            return;
        }
        case DropdownKind::kResolution: {
            const std::vector<int> &resolutions = drumsmodel::Resolutions();
            if (index < 0 || (std::size_t)index >= resolutions.size()) return;
            drums_.pattern.resolution = resolutions[(std::size_t)index];
            PatternEditSelected(OxoDrumsPatternSetResolution, drums_.pattern.index, drums_.pattern.resolution);
            return;
        }
        case DropdownKind::kDirection:
            if (index < 0 || index >= (int)drumsmodel::DirectionLabels().size()) return;
            drums_.pattern.direction = index;
            PatternEditSelected(OxoDrumsPatternSetDirection, drums_.pattern.index, index);
            return;
        case DropdownKind::kSpread: {
            if (index < 0 || index >= drumsmodel::kSpreadBarCount) return;
            const int steps = drumsmodel::StepsForBars(drumsmodel::kSpreadBars[index], drums_.pattern.resolution);
            if (steps == 0) return;
            SpreadSlices(drums_.summary.selectedPad, drums_.selectedPadWaveCount, steps);
            return;
        }
        case DropdownKind::kMixerOutput: {
            if (index < 0 || index > 7) return;
            if (mixerMenuEngine_ >= 0) {
                SetTrackOutput(mixerMenuEngine_, index);
            } else if (mixerMenuPad_ >= 0) {
                std::vector<std::pair<int, int>> edits;
                for (int target : MixTargets(mixerMenuPad_)) edits.emplace_back(target, index);
                ApplyPadMix(1, edits);
                ShowLastChanged("OUTPUT", winui::PadOutputLabel(index));
            }
            return;
        }
        case DropdownKind::kLaunchGrid:
        case DropdownKind::kSceneLaunchGrid: {
            const std::vector<int> &grids = drumsmodel::LaunchGrids();
            if (index < 0 || (std::size_t)index >= grids.size()) return;
            storage::Preferences preferences = storage::LoadPreferences();
            if (kind == DropdownKind::kLaunchGrid) {
                drums_.launchGrid = grids[(std::size_t)index];
                preferences.launchGrid = drums_.launchGrid;
                storage::SavePreferences(preferences);
                PatternEditSelected(OxoDrumsPatternSetLaunchGrid, drums_.launchGrid);
            } else {
                drums_.sceneLaunchGrid = grids[(std::size_t)index];
                preferences.sceneLaunchGrid = drums_.sceneLaunchGrid;
                storage::SavePreferences(preferences);
                PatternEditSelected(OxoDrumsPatternSetSceneLaunchGrid, drums_.sceneLaunchGrid);
            }
            RefreshDrumsPanels();
            return;
        }
        case DropdownKind::kPadMenu: {
            if (index < 0 || (std::size_t)index >= padMenuActions_.size()) return;
            const int pad = menuPad_;
            const std::uint16_t mask = menuPadMask_ != 0 ? menuPadMask_ : (std::uint16_t)(1u << pad);
            const drumsmodel::PadInfo info = drums_.summary.Pad(pad);
            switch (padMenuActions_[(std::size_t)index]) {
                case PadMenuAction::kClear: ClearPads(mask); return;
                case PadMenuAction::kInitializeKit:
                    RequestInitializeEngine(drums_.summary.selectedEngine, oxo::drums::kEngineInitKit);
                    return;
                case PadMenuAction::kRename: RenamePad(pad); return;
                case PadMenuAction::kReveal: RevealInExplorer(storage::PathFromUtf8(info.samplePath)); return;
                case PadMenuAction::kShowInBrowser: ShowInBrowser(storage::PathFromUtf8(info.samplePath)); return;
                case PadMenuAction::kCopy: CopyPadToClipboard(pad); return;
                case PadMenuAction::kPaste: PastePadFromClipboard(pad); return;
                case PadMenuAction::kCopyWithEvents: CopyPadToClipboard(pad, true); return;
                case PadMenuAction::kPasteWithEvents: PastePadFromClipboard(pad, true); return;
                case PadMenuAction::kChoke:
                    // The pad menu stays open under the submenu, so it is still
                    // the list a later hover/click or submenu pick answers from.
                    dropdownKind_ = DropdownKind::kPadMenu;
                    OpenChokeSubmenu(index);
                    return;
                case PadMenuAction::kStop: StopPads(mask); return;
                case PadMenuAction::kSavePad: OpenSaveDialog(storage::DocumentKind::kPad, info.name); return;
                case PadMenuAction::kSaveKit:
                    OpenSaveDialog(storage::DocumentKind::kKit,
                                   drums_.summary.ProposedKitSaveName(drums_.summary.selectedEngine, samplePreset_.presetName));
                    return;
                case PadMenuAction::kNone: return;
            }
            return;
        }
        case DropdownKind::kEngineMenu: {
            if (index < 0 || (std::size_t)index >= engineMenuActions_.size()) return;
            switch (engineMenuActions_[(std::size_t)index]) {
                case EngineMenuAction::kRename: RenameEngine(menuEngine_); return;
                case EngineMenuAction::kCopy: CopyEngineToClipboard(menuEngine_); return;
                case EngineMenuAction::kPaste: PasteEngineFromClipboard(menuEngine_); return;
                case EngineMenuAction::kSave:
                    OpenSaveDialog(storage::DocumentKind::kTrack, drums_.summary.EngineLabel(menuEngine_));
                    return;
                case EngineMenuAction::kInitializeSequencer:
                    RequestInitializeEngine(menuEngine_, oxo::drums::kEngineInitSequencer);
                    return;
                case EngineMenuAction::kInitializeKit: RequestInitializeEngine(menuEngine_, oxo::drums::kEngineInitKit); return;
                case EngineMenuAction::kInitialize: RequestInitializeEngine(menuEngine_); return;
                case EngineMenuAction::kNone: return;
            }
            return;
        }
        case DropdownKind::kSequencerMenu: {
            if (index < 0 || (std::size_t)index >= sequencerMenuActions_.size()) return;
            switch (sequencerMenuActions_[(std::size_t)index]) {
                case SequencerMenuAction::kCopyPattern:
                    CopySequencerClipboard(OxoDrumsClipboardPattern, menuSequencerPattern_, 0);
                    return;
                case SequencerMenuAction::kPastePattern:
                    PasteSequencerClipboard(OxoDrumsClipboardPattern, menuSequencerPattern_, 0);
                    return;
                case SequencerMenuAction::kClearPattern:
                    RequestClearPattern(menuSequencerPattern_);
                    return;
                case SequencerMenuAction::kImportMidi: RunImportMidiDialog(menuSequencerPattern_); return;
                case SequencerMenuAction::kExportMidi: RunExportMidiDialog(menuSequencerPattern_); return;
                case SequencerMenuAction::kCopyPadEvents:
                    CopySequencerClipboard(OxoDrumsClipboardPadEvents, menuSequencerPattern_, menuSequencerPad_);
                    return;
                case SequencerMenuAction::kPastePadEvents:
                    PasteSequencerClipboard(OxoDrumsClipboardPadEvents, menuSequencerPattern_, menuSequencerPad_);
                    return;
                case SequencerMenuAction::kNone: return;
            }
            return;
        }
        case DropdownKind::kBrowserRowMenu:
            if (browserRowMenuPaths_.empty() || index < 0 || (std::size_t)index >= browserRowMenuActions_.size()) return;
            switch (browserRowMenuActions_[(std::size_t)index]) {
                case BrowserRowAction::kFavourite: AddBrowserFavourite(browserRowMenuPaths_[0]); return;
                case BrowserRowAction::kReveal: RevealInExplorer(storage::PathFromUtf8(browserRowMenuPaths_[0])); return;
                case BrowserRowAction::kTrash: RequestTrashBrowserEntries(); return;
                case BrowserRowAction::kTrackSubmenu:
                    // The menu stays open under the submenu (the Export/Import rule).
                    dropdownKind_ = DropdownKind::kBrowserRowMenu;
                    OpenBrowserTrackSubmenu();
                    return;
                case BrowserRowAction::kNone: return;
            }
            return;
        case DropdownKind::kNone:
            return;
    }
}

// ---- Slot CLEAR ------------------------------------------------------------------
//
// mac `clearSelectedSlot`: the slot goes back to a fresh one; its MIDI
// identity (channel, key) stays.

void OxoDrumsEditorViewWin::ClearSelectedSlot() { ClearPad(drums_.summary.selectedPad); }

// ---- User edits ---------------------------------------------------------------

void OxoDrumsEditorViewWin::valueChanged(VSTGUI::CControl* pControl) {
    if (pControl == nullptr) return;
    const int32_t tag = pControl->getTag();
    const float value = pControl->getValue();
    const bool pressed = value > 0.5f;

    // ---- Plugin-level controls. Routed BEFORE the slot ones: they are NOT
    // gated on `pressed`, so a continuous control legitimately reporting 0 (a
    // knob dragged to its minimum) must not fall into a press check.
    const int intValue = (int)std::lround(value);
    switch (tag) {
        case kTagVolume:
            samplePreset_.masterOutputDb = MasterDbForNormalized((double)value / 1000.0, kMasterCenterDb);
            ApplySampleConfigToEngine();
            ShowControlReadout(tag, intValue);
            return;
        case kTagRecInput:
            samplePreset_.recInputGain = intValue;
            PushRecInputConfig();
            ShowControlReadout(tag, intValue);
            return;
        case kTagRecMonitor:
            samplePreset_.recMonitorLevel = intValue;
            PushRecInputConfig();
            ShowControlReadout(tag, intValue);
            return;
        case kTagInputToggle:
            // OFF -> ON -> SYNC -> CHROME when enabled (mac `cycleRecInputMode`).
            if (!pressed) return;
            samplePreset_.recInputMode = samplePreset_.recInputMode == kRecInputModeOff ? kRecInputModeOn
                                       : samplePreset_.recInputMode == kRecInputModeOn ? kRecInputModeSync
                                       : samplePreset_.recInputMode == kRecInputModeSync && chromeInputEnabled_
                                           ? kRecInputModeChrome
                                           : kRecInputModeOff;
            if (samplePreset_.recInputMode == kRecInputModeOff) EndSlotCapture();
            PushRecInputConfig();
            ApplySampleConfigToEngine();
            RefreshSlotSection();
            return;
        case kTagRecButton:
            // INPUT ON: the hold IS the take. INPUT SYNC acts on the CLICK
            // (RecButton::onClick), the hold does nothing.
            if (IsRecSyncMode(samplePreset_.recInputMode)) return;
            if (pressed) BeginSlotCapture(); else EndSlotCapture();
            return;
        case kTagRec:
            if (pressed) ToggleLiveRecord();
            return;
        case kTagMidiInCapture:
            if (pressed) ToggleMidiInCapture();
            return;
        case kTagMixer:
            if (pressed) SetMixerVisible(!drums_.mixerVisible);
            return;
        case kTagSavePreset:
            // The top bar's Save = the PRESETS section of the save dialog.
            if (pressed) OpenSaveDialog(storage::DocumentKind::kPreset, samplePreset_.presetName);
            return;
        case kTagSceneName:
            if (sceneDialog_ != nullptr && modalPromptEdit_ != nullptr) {
                sceneDialog_->setFieldText(modalPromptEdit_->getText().getString());
            }
            return;
        case kTagModalPrompt:
            // The prompt's field: the dialog needs the text for its confirm
            // callback, and a required-but-empty name greys the button out.
            if (modalPromptEdit_ != nullptr && modalDialog_ != nullptr) {
                const std::string typed = modalPromptEdit_->getText().getString();
                modalDialog_->setFieldText(typed);
                if (modalPromptRequiresText_) modalDialog_->setConfirmEnabled(!typed.empty());
            }
            return;
        case kTagBrowserSearch:
            if (browserSearchEdit_ != nullptr) SetBrowserSearch(browserSearchEdit_->getText().getString());
            return;
        case kTagPresetSaveName:
            // Typing re-aims the save: the highlighted row follows the name and
            // an armed overwrite lapses (it was armed for the old one).
            overwriteArmed_ = false;
            if (presetBrowser_ != nullptr && presetBrowser_->isOpen()) {
                presetBrowser_->setOverwriteArmed(false);
                RefreshPresetBrowser(/*reopen*/ false);
            }
            return;
        case kTagUndo:
            if (pressed) UndoUnified();
            return;
        case kTagRedo:
            if (pressed) RedoUnified();
            return;
        case kTagMenu:
            if (pressed) OpenMenuDropdown();
            return;
        case kTagExitMidiLearn:
            if (pressed) ExitMIDILearn();
            return;
        case kTagVoiceTuning:
            if (pressed) OpenVoiceTuningDialog();
            return;
        case kTagEq:
            if (pressed && !drums_.IsMultiPadSelected()) OpenEq();
            return;
        default:
            break;
    }
    if (tag >= kTagEngineLevelBase && tag < kTagEngineLevelBase + drumsmodel::kEngineCount) {
        SetEngineLevel(tag - kTagEngineLevelBase, MasterDbForNormalized((double)value / 1000.0));
        return;
    }
    if (tag >= kTagMixerEngineLevelBase && tag < kTagMixerEngineLevelBase + drumsmodel::kEngineCount) {
        SetEngineLevel(tag - kTagMixerEngineLevelBase, MasterDbForNormalized((double)value / 1000.0));
        return;
    }
    if (tag >= kTagFxBase && tag < kTagFxBase + oxo::sampler::kFxCount * 16) {
        const int fx = (tag - kTagFxBase) / 16, param = (tag - kTagFxBase) % 16;
        if (fx == oxo::sampler::kFxDelay && param == oxo::sampler::kDelayTimeMs) {
            if (drums_.KitFx().params[fx][oxo::sampler::kDelaySync] != 0) SetKitFx(fx, oxo::sampler::kDelayDivision, intValue);
            else SetKitFx(fx, param, winui::DelayTimeMsForKnob(intValue));
        } else {
            SetKitFx(fx, param, intValue);
        }
        ShowControlReadout(tag, intValue);
        return;
    }

    // ---- Slot controls
    if (drums_.IsMultiPadSelected() && multiDragTag_ == tag) {
        const int padParam = PadParamForControlTag(tag);
        if (padParam >= 0) {
            WriteFocusedSlotControlSilent(tag, intValue);
            EditSelectedPadsParam(padParam, OxoDrumsPadParamRelativeFromGesture, intValue - multiDragStartValue_);
            return;
        }
    }
    auto &slot = selectedSlot();
    if (tag >= kTagKnobBase && tag < kTagKnobBase + kKnobCount) {
        if (int *field = SlotKnobField(slot, tag - kTagKnobBase)) {
            *field = intValue;
            ApplySampleConfigToEngine();
            ShowControlReadout(tag, intValue);
            // FILTER / OUTPUT knobs have no other view; the RES / LPF pair does
            // not either. Only the waveform reads any of these: none.
        }
        return;
    }
    // Continuous / direct-value controls.
    switch (tag) {
        case kTagKnobStart: slot.sampleStartPm = intValue; break;
        case kTagKnobEnd: slot.sampleEndPm = intValue; break;
        case kTagKnobLoop: slot.sampleLoopPm = intValue; break;
        case kTagMiniRandom: slot.randomStartPerc = intValue; break;
        case kTagMiniXfade: slot.loopCrossfadePerc = intValue; break;
        case kTagMiniVelEnv: slot.filterVelToEnv = intValue; break;
        case kTagMiniVelLevel: slot.velToLevel = intValue; break;
        case kTagMiniPortamento: slot.portamentoTime = intValue; break;
        case kTagMiniLpfKey: slot.filterKeyToLpf = intValue; break;
        case kTagMiniBassComp: slot.filterBassComp = intValue; break;
        case kTagMiniAnalog: slot.analog = intValue; break;
        case kTagMiniEnv2Attack: slot.env2Attack = intValue; break;
        case kTagMiniEnv2Decay: slot.env2Decay = intValue; break;
        case kTagMiniEnv2Sustain: slot.env2Sustain = intValue; break;
        case kTagMiniEnv2Release: slot.env2Release = intValue; break;
        case kTagMiniSampleDelay: {
            // Knob POSITION -> samples through the cubic law; positions near
            // 0 share a count, so only a change of SAMPLES is an edit.
            const int samples = oxo::sampler::SampleDelayForKnobPosition(intValue);
            if (samples == slot.outputSampleDelay) return;
            slot.outputSampleDelay = samples;
            ApplySampleConfigToEngine();
            ShowControlReadout(tag, intValue);
            return;
        }
        case kTagRootSeg: slot.rootKey = intValue; break;
        case kTagWaveGain:
            SetSelectedSlotGainDb(intValue);
            ShowControlReadout(tag, intValue);
            return;
        case kTagWavePosition: {
            if (drums_.IsMultiPadSelected()) return;
            // The slider writes the trim (the truth) and reads back the wave's
            // own permille, so the handle snaps wave to wave.
            const oxo::sampler::SlotConfig trim = TrimConfigForDoc(slot);
            const int waveCount = oxo::sampler::WaveCountForSlot(trim.sampleLengthSmpl, trim.sampleSingleCycleSmpl);
            SetSelectedSlotWaveIndex(oxo::sampler::WaveIndexForPermille(intValue, waveCount));
            ShowControlReadout(tag, intValue);
            return;
        }
        default: break;
    }
    switch (tag) {
        case kTagKnobStart:
        case kTagKnobEnd:
        case kTagKnobLoop:
        case kTagMiniRandom:
        case kTagMiniXfade:
        case kTagMiniVelEnv:
        case kTagMiniVelLevel:
        case kTagMiniPortamento:
        case kTagMiniLpfKey:
        case kTagMiniBassComp:
        case kTagMiniAnalog:
        case kTagMiniEnv2Attack:
        case kTagMiniEnv2Decay:
        case kTagMiniEnv2Sustain:
        case kTagMiniEnv2Release:
        case kTagRootSeg:
            ApplySampleConfigToEngine();
            ShowControlReadout(tag, intValue);
            if (tag == kTagMiniAnalog) RefreshVoiceTuningChip();
            // The play points and the X-FADE ramps follow the knobs.
            if (tag == kTagKnobStart || tag == kTagKnobEnd || tag == kTagKnobLoop || tag == kTagMiniXfade) {
                RefreshWaveform();
            }
            if (tag == kTagKnobLoop || tag == kTagMiniXfade) RefreshSlotSection();
            return;
        default:
            break;
    }
    // Toggles, cycling chips and buttons: state changes on press only.
    if (!pressed) return;
    int multiToggleParam = -1;
    int multiToggleValue = 0;
    switch (tag) {
        case kTagWaveEdit:
            if (!drums_.IsMultiPadSelected()) OpenAudioEditor();
            return;
        case kTagWaveTrim:
            if (!drums_.IsMultiPadSelected()) TrimSelectedSlotToBounds();
            return;
        case kTagWaveSingleCycle:
            if (!drums_.IsMultiPadSelected()) OpenSingleCycleDropdown();
            return;
        case kTagWaveClear: {
            // mac `requestClearSelectedSlot`: ask, then clear.
            const std::string name = SelectedSlotCosmeticFileName();
            AskConfirm("Clear sample", name.empty() ? "Clear the sample ?" : "Clear \"" + name + "\" ?", "Clear",
                       [this]() { ClearSelectedSlot(); });
            return;
        }
        case kTagWaveLoad:
            return;
        case kTagWavePrev:
            if (!drums_.IsMultiPadSelected()) LoadAdjacentFile(-1);
            return;
        case kTagWaveNext:
            if (!drums_.IsMultiPadSelected()) LoadAdjacentFile(1);
            return;
        case kTagVoiceMode:
            slot.synthVoiceMode = slot.synthVoiceMode == oxo::sampler::kSynthVoiceModePoly
                                      ? oxo::sampler::kSynthVoiceModeMono
                                      : oxo::sampler::kSynthVoiceModePoly;
            ShowLastChanged("VOICE MODE",
                            slot.synthVoiceMode == oxo::sampler::kSynthVoiceModePoly ? kPolyLabel : "MONO");
            multiToggleParam = OxoDrumsPadParamSynthVoiceMode;
            multiToggleValue = slot.synthVoiceMode;
            break;
        case kTagLfoTarget: {
            // POS joins the cycle only while the POSITION slider is shown.
            const bool hasWaveGrid =
                oxo::sampler::WaveCountForSlot(slot.sampleLengthSmpl, slot.sampleSingleCycleSmpl) > 0;
            slot.lfoTarget = slot.lfoTarget >= 4 ? 0 : (slot.lfoTarget + 1) % (hasWaveGrid ? 5 : 4);
            ShowLastChanged("LFO TARGET", LfoTargetLabel(slot.lfoTarget));
            multiToggleParam = OxoDrumsPadParamLfoTarget;
            multiToggleValue = slot.lfoTarget;
            break;
        }
        case kTagLoopMode:
            slot.loopMode = (slot.loopMode + 1) % 3;
            ShowLastChanged("LOOP MODE", LoopModeLabel(slot.loopMode));
            multiToggleParam = OxoDrumsPadParamLoopMode;
            multiToggleValue = slot.loopMode;
            break;
        case kTagFilterBypass:
            slot.filterBypass = !slot.filterBypass;
            ShowLastChanged("FILTER", slot.filterBypass ? "OFF" : "ON");
            multiToggleParam = OxoDrumsPadParamFilterBypass;
            multiToggleValue = slot.filterBypass ? 1 : 0;
            break;
        case kTagLpfSlope: {
            constexpr int kCount = (int)(sizeof(kLpfSlopeOptions) / sizeof(kLpfSlopeOptions[0]));
            int index = 0;
            for (int k = 0; k < kCount; ++k) {
                if (kLpfSlopeOptions[k] == slot.filterLpfSlopeDb) index = k;
            }
            slot.filterLpfSlopeDb = kLpfSlopeOptions[(index + 1) % kCount];
            ShowLastChanged("FILTER TYPE", LpfSlopeReadout(slot.filterLpfSlopeDb));
            multiToggleParam = OxoDrumsPadParamFilterLpfSlopeDb;
            multiToggleValue = slot.filterLpfSlopeDb;
            break;
        }
        case kTagChorus:
            slot.chorusMode = (slot.chorusMode + 1) % 3;
            ShowLastChanged("CHORUS", ChorusModeLabel(slot.chorusMode));
            multiToggleParam = OxoDrumsPadParamChorusMode;
            multiToggleValue = slot.chorusMode;
            break;
        case kTagVoiceCount:
            // 4 -> 6 -> 8 -> 4 (mac `voiceCountToggle`).
            slot.polyVoiceCount = slot.polyVoiceCount == 4 ? 6 : (slot.polyVoiceCount == 6 ? 8 : 4);
            ShowLastChanged("VOICES", std::to_string(slot.polyVoiceCount));
            break;
        default:
            return;
    }
    if (drums_.IsMultiPadSelected() && multiToggleParam >= 0) {
        EditSelectedPadsParam(multiToggleParam, OxoDrumsPadParamAbsolute, multiToggleValue);
        ReportParameterEdits(/*silent*/ true);
        RefreshSlotSection();
        RefreshWaveform();
        return;
    }
    ApplySampleConfigToEngine();
    RefreshSlotSection();
    RefreshWaveform();
}

void OxoDrumsEditorViewWin::WriteFocusedSlotControlSilent(std::int32_t tag, int intValue) {
    auto &slot = selectedSlot();
    if (tag >= kTagKnobBase && tag < kTagKnobBase + kKnobCount) {
        if (int *field = SlotKnobField(slot, tag - kTagKnobBase)) *field = intValue;
        if (tag - kTagKnobBase == kKnobLevel) drums_.selectedPadLevel = slot.outputLevel;
    } else {
        switch (tag) {
            case kTagWaveGain: slot.sampleGainDb = std::clamp(intValue, -12, 12); break;
            case kTagKnobStart: slot.sampleStartPm = intValue; break;
            case kTagKnobEnd: slot.sampleEndPm = intValue; break;
            case kTagKnobLoop: slot.sampleLoopPm = intValue; break;
            case kTagMiniRandom: slot.randomStartPerc = intValue; break;
            case kTagMiniXfade: slot.loopCrossfadePerc = intValue; break;
            case kTagMiniVelEnv: slot.filterVelToEnv = intValue; break;
            case kTagMiniVelLevel: slot.velToLevel = intValue; break;
            case kTagMiniPortamento: slot.portamentoTime = intValue; break;
            case kTagMiniLpfKey: slot.filterKeyToLpf = intValue; break;
            case kTagMiniBassComp: slot.filterBassComp = intValue; break;
            case kTagMiniAnalog: slot.analog = intValue; break;
            case kTagMiniEnv2Attack: slot.env2Attack = intValue; break;
            case kTagMiniEnv2Decay: slot.env2Decay = intValue; break;
            case kTagMiniEnv2Sustain: slot.env2Sustain = intValue; break;
            case kTagMiniEnv2Release: slot.env2Release = intValue; break;
            case kTagMiniSampleDelay: slot.outputSampleDelay = oxo::sampler::SampleDelayForKnobPosition(intValue); break;
            default: break;
        }
    }
    ReportParameterEdits(/*silent*/ true);
    ShowControlReadout(tag, intValue);
    if (tag == kTagMiniAnalog) RefreshVoiceTuningChip();
    if (tag == kTagWaveGain || tag == kTagKnobStart || tag == kTagKnobEnd ||
        tag == kTagKnobLoop || tag == kTagMiniXfade) {
        RefreshWaveform();
    }
    if (tag == kTagKnobLoop || tag == kTagMiniXfade) RefreshSlotSection();
}

void OxoDrumsEditorViewWin::controlBeginEdit(VSTGUI::CControl* pControl) {
    if (pControl == nullptr || !drums_.IsMultiPadSelected()) return;
    const std::int32_t tag = pControl->getTag();
    if (PadParamForControlTag(tag) < 0) return;
    multiDragTag_ = tag;
    multiDragStartValue_ = (int)std::lround(pControl->getValue());
    BeginMultiPadParamGesture();
}

void OxoDrumsEditorViewWin::controlEndEdit(VSTGUI::CControl* pControl) {
    (void)pControl;
    if (multiDragTag_ < 0 && !multiParamGestureOpen_) return;
    multiDragTag_ = -1;
    EndMultiPadParamGesture();
}

bool OxoDrumsEditorViewWin::controlDoubleClickReset(VSTGUI::CControl* pControl, int defaultValue) {
    if (pControl == nullptr || !drums_.IsMultiPadSelected()) return false;
    const std::int32_t tag = pControl->getTag();
    const int padParam = PadParamForControlTag(tag);
    if (padParam < 0) return false;
    pControl->setValue((float)defaultValue);
    pControl->invalid();
    WriteFocusedSlotControlSilent(tag, defaultValue);
    EditSelectedPadsParam(padParam, OxoDrumsPadParamAbsolute, defaultValue);
    return true;
}

bool OxoDrumsEditorViewWin::controlWheelNudge(VSTGUI::CControl* pControl, int steps) {
    if (pControl == nullptr || !drums_.IsMultiPadSelected()) return false;
    const std::int32_t tag = pControl->getTag();
    const int padParam = PadParamForControlTag(tag);
    if (padParam < 0) return false;
    const int current = (int)std::lround(pControl->getValue());
    const int next = (int)std::clamp((double)(current + steps), (double)pControl->getMin(), (double)pControl->getMax());
    pControl->setValue((float)next);
    pControl->invalid();
    WriteFocusedSlotControlSilent(tag, next);
    EditSelectedPadsParam(padParam, OxoDrumsPadParamRelativeNudge, steps);
    return true;
}

void OxoDrumsEditorViewWin::controlReadout(VSTGUI::CControl* pControl) {
    if (pControl == nullptr) return;
    ShowControlReadout(pControl->getTag(), (int)std::lround(pControl->getValue()));
}

void OxoDrumsEditorViewWin::ShowControlReadout(std::int32_t tag, int intValue) {
    const bool topBarLevel = tag >= kTagEngineLevelBase && tag < kTagEngineLevelBase + drumsmodel::kEngineCount;
    if (topBarLevel || (tag >= kTagMixerEngineLevelBase && tag < kTagMixerEngineLevelBase + drumsmodel::kEngineCount)) {
        char text[32];
        std::snprintf(text, sizeof(text), "%+d dB", MasterDbForNormalized((double)intValue / 1000.0));
        const int engine = tag - (topBarLevel ? kTagEngineLevelBase : kTagMixerEngineLevelBase);
        ShowLastChanged("TRACK " + std::to_string(engine + 1) + " LEVEL", text);
        return;
    }
    if (tag >= kTagFxBase && tag < kTagFxBase + oxo::sampler::kFxCount * 16) {
        const int fx = (tag - kTagFxBase) / 16;
        int param = (tag - kTagFxBase) % 16, value = intValue;
        if (fx == oxo::sampler::kFxDelay && param == oxo::sampler::kDelayTimeMs) {
            if (drums_.KitFx().params[fx][oxo::sampler::kDelaySync] != 0) param = oxo::sampler::kDelayDivision;
            else value = winui::DelayTimeMsForKnob(intValue);
        }
        std::string name = std::string("FX ") + winui::kFxLetters[fx] + " ";
        if (param >= oxo::sampler::kFxParamSendTo && param < oxo::sampler::kFxParamSendTo + oxo::sampler::kFxCount) {
            name = std::string("FX ") + winui::kFxLetters[fx] + " > ";
        }
        ShowLastChanged(name + winui::FxParamName(fx, param), winui::FxValueLabel(fx, param, value));
        return;
    }
    if (tag >= kTagKnobBase && tag < kTagKnobBase + kKnobCount) {
        const KnobSpec &spec = kKnobSpecs[tag - kTagKnobBase];
        const char *name = tag - kTagKnobBase == kKnobEnv ? "ENV AMOUNT" : spec.name;
        ShowLastChanged(name, spec.fine ? FineLabel(intValue) : std::to_string(intValue));
        return;
    }
    switch (tag) {
        case kTagVolume:
            ShowLastChangedForTag(tag, MasterDbForNormalized((double)intValue / 1000.0, kMasterCenterDb));
            return;
        case kTagRecInput: ShowLastChanged("REC INPUT", InputGainLabel(intValue)); return;
        case kTagRecMonitor: ShowLastChanged("MONITOR INPUT", MonitorLevelLabel(intValue)); return;
        case kTagMiniSampleDelay:
            ShowLastChanged("SAMPLE DELAY", SampleDelayLabel(oxo::sampler::SampleDelayForKnobPosition(intValue)));
            return;
        case kTagWaveGain:
            ShowLastChanged("GAIN", (intValue > 0 ? "+" : "") + std::to_string(intValue) + " dB");
            return;
        case kTagWavePosition:
            // The slider reads back the wave the trim sits on, not its handle.
            ShowLastChanged("SLICE", std::to_string(oxo::sampler::WavePositionPermilleForSlot(
                                            TrimConfigForDoc(selectedSlot()))));
            return;
        default:
            ShowLastChangedForTag(tag, intValue);
            return;
    }
}

// ---- Preset browser ------------------------------------------------------------
//
// The library is FLAT per folder, like the mac's user side: Home plus the
// subfolders of PresetStorage/Presets. Folders are only browsed, never created
// here yet (the mac's NEW needs a text field).

namespace {
// SampleStore.fileSizeLabel: presets embed their audio, so the size is what the
// user actually compares rows by.
std::string FileSizeLabel(std::uintmax_t bytes) {
    char text[32];
    if (bytes >= 1024ull * 1024ull) {
        std::snprintf(text, sizeof(text), "%.1f MB", (double)bytes / (1024.0 * 1024.0));
    } else if (bytes >= 1024ull) {
        std::snprintf(text, sizeof(text), "%.0f KB", (double)bytes / 1024.0);
    } else {
        std::snprintf(text, sizeof(text), "%llu B", (unsigned long long)bytes);
    }
    return text;
}
} // namespace

// The save dialog's section root (presets / kits / pads) + the folder
// being browsed; FACTORY = the factory library's matching sub-tree (load
// mode only).
std::filesystem::path OxoDrumsEditorViewWin::CurrentPresetFolder() const {
    if (presetInFactory_) {
        std::filesystem::path directory = storage::FactoryRoot() / storage::SectionFolderName(saveKind_);
        for (const std::string &component : presetFactorySubPath_) directory /= component;
        return directory;
    }
    const std::filesystem::path root = storage::SectionRoot(saveKind_);
    if (presetFolder_.empty()) return root;
    return root / presetFolder_;
}

void OxoDrumsEditorViewWin::RefreshPresetBrowser(bool reopen) {
    if (presetBrowser_ == nullptr) return;
    const std::filesystem::path root = storage::SectionRoot(saveKind_);
    storage::EnsureDirectory(root);
    // Root section folder first (mac `PresetLibrary.Section.rootLabel`: "My Presets",
    // "My Tracks", "My Kits", "My Pads"), then every subfolder in the library root.
    std::vector<winui::PresetBrowser::Entry> folders;
    folders.push_back({std::string("My ") + storage::SectionFolderName(saveKind_), "", true, /*deletable*/ false});
    presetFolders_.clear();
    for (const storage::PresetEntry &entry : storage::ListDocuments(root, saveKind_)) {
        if (!entry.isDirectory) continue;
        // A preset save can make a folder; kits / pads only browse the ones
        // made in the OS (mac `offersNewFolder`), so only those are deletable.
        folders.push_back({entry.name, "", true, /*deletable*/ saveKind_ == storage::DocumentKind::kPreset});
        presetFolders_.push_back(entry.path.filename().string());
    }
    // FACTORY, last and read-only: the authored tree that ships in the bundle
    // (mac `factoryEntries`). It BROWSES — the user library is flat, this is
    // not — hence the parent row and the sub-path in the FILES header.
    // SAVE never offers it at all: the tree is read-only, so a save target in
    // there is not a thing the user can pick (mac save dialog).
    const std::filesystem::path factoryRoot = storage::FactoryRoot() / storage::SectionFolderName(saveKind_);
    const bool hasFactory = presetMode_ != winui::PresetBrowser::Mode::kSave &&
                            !storage::FactoryRoot().empty() && std::filesystem::exists(factoryRoot);
    if (hasFactory) folders.push_back({"Factory", "", true, /*deletable*/ false});
    const int factoryIndex = hasFactory ? (int)folders.size() - 1 : -1;
    int selectedFolder = 0;
    if (presetInFactory_ && hasFactory) {
        selectedFolder = factoryIndex;
    } else {
        for (std::size_t i = 0; i < presetFolders_.size(); ++i) {
            if (presetFolders_[i] == presetFolder_) selectedFolder = (int)i + 1;
        }
    }
    presetFiles_ = storage::ListDocuments(CurrentPresetFolder(), saveKind_);
    if (!presetInFactory_) {
        // The user library is FLAT per folder: its subfolders are the FOLDERS
        // list, so they must not show up as file rows too.
        presetFiles_.erase(
            std::remove_if(presetFiles_.begin(), presetFiles_.end(),
                           [](const storage::PresetEntry &e) { return e.isDirectory; }),
            presetFiles_.end());
    }
    std::vector<winui::PresetBrowser::Entry> files;
    files.reserve(presetFiles_.size());
    for (const storage::PresetEntry &entry : presetFiles_) {
        files.push_back({entry.name, entry.isDirectory ? "" : FileSizeLabel(entry.sizeBytes),
                         entry.isDirectory,
                         /*deletable*/ !presetInFactory_ && !entry.isDirectory});
    }
    std::string factoryPath;
    for (const std::string &component : presetFactorySubPath_) {
        if (!factoryPath.empty()) factoryPath += "/";
        factoryPath += component;
    }
    presetBrowser_->setFactoryNavigation(presetInFactory_, !presetFactorySubPath_.empty(),
                                        factoryPath);
    presetBrowser_->setSection(saveKind_ == storage::DocumentKind::kTrack ? "TRACK"
                               : saveKind_ == storage::DocumentKind::kKit ? "KIT"
                               : saveKind_ == storage::DocumentKind::kPad ? "PAD" : "PRESET",
                               saveKind_ == storage::DocumentKind::kPreset, ConsolidatePreference());
    // The highlighted row is the save TARGET while saving (it follows the
    // typed name), the loaded preset otherwise.
    const bool saving = presetMode_ == winui::PresetBrowser::Mode::kSave;
    const std::string selectedFile = saving ? TypedPresetName() : samplePreset_.presetName;
    if (reopen) {
        presetBrowser_->show(presetMode_, std::move(folders), std::move(files),
                             selectedFolder, selectedFile);
    } else {
        presetBrowser_->setEntries(std::move(folders), std::move(files), selectedFolder,
                                   selectedFile);
    }
    SyncPresetNameField();
}

// Presets = LOAD, Save = SAVE, and each button closes the dialog it opened
// (the mac top bar toggles the same way).
void OxoDrumsEditorViewWin::OpenPresetBrowser(winui::PresetBrowser::Mode mode) {
    if (presetBrowser_ == nullptr) return;
    if (presetBrowser_->isOpen()) {
        const bool sameDialog = presetMode_ == mode;
        ClosePresetBrowser();
        if (sameDialog) return;
    }
    presetMode_ = mode;
    overwriteArmed_ = false;
    presetTapName_.clear(); // a stale tap must not read as a double click
    // SAVE cannot target the read-only factory tree: fall back to Home.
    if (mode == winui::PresetBrowser::Mode::kSave && presetInFactory_) {
        presetInFactory_ = false;
        presetFactorySubPath_.clear();
    }
    if (mode == winui::PresetBrowser::Mode::kSave && presetNameEdit_ != nullptr) {
        // Opens on the current preset name, like the mac's openPresetSaveDialog.
        presetNameEdit_->setText(samplePreset_.presetName
                                     .substr(0, std::min<std::size_t>(
                                                    samplePreset_.presetName.size(),
                                                    kPresetNameMaxLength))
                                     .c_str());
    }
    RefreshPresetBrowser(/*reopen*/ true);
    // NAMING is what this dialog is for: the caret starts in the field (the
    // refresh above has parked and shown it), so a name can be typed — and
    // RETURN'd — without clicking into it first. Same as the prompt layer.
    if (mode == winui::PresetBrowser::Mode::kSave && presetNameEdit_ != nullptr) {
        presetNameEdit_->takeFocus();
    }
}

// Whatever the dialog wrote (a save, a new folder, a delete) shows in the
// Browser at once if it is in the folder on screen.
void OxoDrumsEditorViewWin::ClosePresetBrowser() {
    if (presetBrowser_ == nullptr) return;
    presetBrowser_->hide();
    SyncPresetNameField();
    RelistBrowser(); // a first preset save creates `User/Presets`: its row appears
}

void OxoDrumsEditorViewWin::SelectPresetFolder(int index) {
    // 0 = Home, then the library's folders, then FACTORY (last).
    presetFactorySubPath_.clear();
    presetInFactory_ = index > 0 && (std::size_t)(index - 1) >= presetFolders_.size();
    presetFolder_ = (index <= 0 || presetInFactory_)
                        ? std::string()
                        : presetFolders_[(std::size_t)(index - 1)];
    RefreshPresetBrowser(/*reopen*/ false);
}

void OxoDrumsEditorViewWin::GoToPresetFactoryParent() {
    if (presetFactorySubPath_.empty()) return;
    presetFactorySubPath_.pop_back();
    RefreshPresetBrowser(/*reopen*/ false);
}

// A file row LOADS in load mode and AIMS the save at that name in save mode
// (mac `selectPresetDialogFile`), which is how you overwrite an existing
// preset without retyping its name.
void OxoDrumsEditorViewWin::PickPresetFromBrowser(int index) {
    if (index < 0 || (std::size_t)index >= presetFiles_.size()) return;
    // A click within a double-click of a folder opening: see PickBrowserFile.
    if (winui::SteadyNowMs() - folderOpenMs_ < kLoadDialogDoubleTapMs) return;
    // A FACTORY directory row browses into it (the user library has no
    // directory rows at all).
    if (presetFiles_[(std::size_t)index].isDirectory) {
        folderOpenMs_ = winui::SteadyNowMs();
        presetFactorySubPath_.push_back(presetFiles_[(std::size_t)index].path.filename().string());
        RefreshPresetBrowser(/*reopen*/ false);
        return;
    }
    if (presetBrowser_ != nullptr && presetMode_ == winui::PresetBrowser::Mode::kSave) {
        overwriteArmed_ = false;
        if (presetNameEdit_ != nullptr) {
            presetNameEdit_->setText(presetFiles_[(std::size_t)index].name.c_str());
        }
        presetBrowser_->setOverwriteArmed(false);
        RefreshPresetBrowser(/*reopen*/ false);
        return;
    }
    // Single click LOADS and keeps the dialog open (browse the library by
    // clicking down the list), double click loads and closes — exactly the
    // LOAD SAMPLE dialog's contract, counted the same way by hand.
    const std::filesystem::path path = presetFiles_[(std::size_t)index].path;
    const std::string name = path.filename().string();
    const double now = winui::SteadyNowMs();
    const bool secondTap =
        presetTapName_ == name && (now - presetTapMs_) < kLoadDialogDoubleTapMs;
    presetTapName_ = name;
    presetTapMs_ = now;
    if (secondTap) {
        // The first click already loaded it.
        ClosePresetBrowser();
        return;
    }
    LoadDrumsDocumentFile(path);
    // The highlighted row is the loaded preset (RefreshPresetBrowser reads
    // samplePreset_.presetName), so the list has to be re-supplied.
    RefreshPresetBrowser(/*reopen*/ false);
}

// ---- Save dialog -----------------------------------------------------------

void OxoDrumsEditorViewWin::SyncPresetNameField() {
    if (presetNameEdit_ == nullptr || presetBrowser_ == nullptr) return;
    const bool saving =
        presetBrowser_->isOpen() && presetMode_ == winui::PresetBrowser::Mode::kSave;
    if (!saving) {
        if (presetNameEdit_->isVisible()) {
            presetNameEdit_->looseFocus();
            presetNameEdit_->setVisible(false);
            presetNameEdit_->setMouseEnabled(false);
        }
        return;
    }
    presetNameEdit_->setViewSize(presetBrowser_->nameFieldRect(), /*invalid*/ true);
    presetNameEdit_->setMouseableArea(presetBrowser_->nameFieldRect());
    presetNameEdit_->setMouseEnabled(true);
    presetNameEdit_->setVisible(true);
    presetNameEdit_->invalid();
}

std::string OxoDrumsEditorViewWin::TypedPresetName() const {
    if (presetNameEdit_ == nullptr) return samplePreset_.presetName;
    // PresetLibrary.sanitizedTypedName: "/" and ":" would have to be escaped in
    // the file name and the file would stop matching the name shown, so fold
    // them (and a leading dot) instead of refusing the save.
    std::string name = presetNameEdit_->getText().getString();
    for (char &c : name) {
        if (c == '/' || c == ':') c = '-';
    }
    const auto notSpace = [](unsigned char c) { return std::isspace(c) == 0; };
    name.erase(name.begin(), std::find_if(name.begin(), name.end(), notSpace));
    name.erase(std::find_if(name.rbegin(), name.rend(), notSpace).base(), name.end());
    if (!name.empty() && name.front() == '.') name = "-" + name.substr(1);
    if (name.size() > kPresetNameMaxLength) name.resize(kPresetNameMaxLength);
    return name;
}

// The startup preset: aims Home / "Default" without saving (mac
// `aimPresetDialogSaveAtDefault` — the user still presses Save).
void OxoDrumsEditorViewWin::AimPresetSaveAtDefault() {
    if (presetNameEdit_ == nullptr) return;
    presetNameEdit_->setText("Default");
    presetFolder_.clear();
    if (presetBrowser_ != nullptr) presetBrowser_->setOverwriteArmed(false);
    RefreshPresetBrowser(/*reopen*/ false);
}

void OxoDrumsEditorViewWin::ConfirmPresetSave() {
    if (presetBrowser_ == nullptr) return;
    const std::string name = TypedPresetName();
    // Empty name: the mac alerts, this editor has no alert layer — the Save
    // button simply does nothing until something is typed.
    if (name.empty()) return;
    // A case variant ("ABC" over "ABc") is the SAME preset; overwriting keeps
    // the name AS TYPED (mac comment), so the old file goes.
    const storage::PresetEntry *existing = nullptr;
    for (const storage::PresetEntry &entry : presetFiles_) {
        if (entry.isDirectory) continue;
        if (entry.name.size() != name.size()) continue;
        if (std::equal(entry.name.begin(), entry.name.end(), name.begin(),
                       [](unsigned char a, unsigned char b) {
                           return std::tolower(a) == std::tolower(b);
                       })) {
            existing = &entry;
            break;
        }
    }
    if (existing != nullptr && !overwriteArmed_) {
        overwriteArmed_ = true;
        presetBrowser_->setOverwriteArmed(true);
        return;
    }
    const std::filesystem::path folder = CurrentPresetFolder();
    if (!storage::EnsureDirectory(folder)) return;
    const std::filesystem::path path = folder / storage::DocumentFileName(name, saveKind_);
    // The engine encodes the document FILE (a persist point: unbacked audio
    // gets its file under `$LIBRARY`; `consolidate` copies every sample into
    // "<name>.samples" beside it), the file's folder = its `$PRESET` root.
    const std::string folderText = storage::GenericPath(folder);
    const bool consolidate = ConsolidatePreference();
    std::optional<std::vector<std::uint8_t>> bytes;
    switch (saveKind_) {
        case storage::DocumentKind::kPreset:
            // The typed name becomes the preset's (mac: the merged panel preset carries it).
            samplePreset_.presetName = name;
            PushPresetBlobNow();
            bytes = PresetDocumentBytes(folderText.c_str(), consolidate);
            break;
        case storage::DocumentKind::kTrack:
            PushPresetBlobNow();
            bytes = EngineDocumentBytes(drums_.summary.selectedEngine, folderText.c_str(), consolidate, name.c_str());
            break;
        case storage::DocumentKind::kKit:
            PushPresetBlobNow();
            bytes = KitDocumentBytes(drums_.summary.selectedEngine, folderText.c_str(), consolidate, name.c_str());
            break;
        case storage::DocumentKind::kPad:
            PushPresetBlobNow();
            bytes = PadDocumentBytes(drums_.summary.SelectedSlot(), folderText.c_str(), consolidate, name.c_str());
            break;
    }
    if (!bytes || !storage::WriteFileAtomic(path, std::string(bytes->begin(), bytes->end()))) {
        ShowAlert("Save", "Could not write \"" + name + "\".");
        return;
    }
    if (existing != nullptr && existing->path != path) storage::DeleteFile(existing->path);
    overwriteArmed_ = false;
    if (saveKind_ == storage::DocumentKind::kPreset) currentPresetFile_ = path;
    AdoptEngineDocumentChanges(); // the track / kit / pad took the typed name
    RefreshTopBar();
    ClosePresetBrowser(); // re-lists the Browser: the saved file shows up
}

// FOLDERS' NEW (mac `requestCreatePresetDialogFolder`): a prompt, then the
// directory. The typed name goes through the SAME sanitiser as a preset name —
// it becomes a directory name.
void OxoDrumsEditorViewWin::CreatePresetFolder() {
    AskPrompt("New folder", "Folder name:", "Create", std::string(),
              [this](const std::string &typed) {
                  std::string name = typed;
                  for (char &c : name) {
                      if (c == '/' || c == ':' || c == '\\') c = '-';
                  }
                  const auto notSpace = [](unsigned char c) { return std::isspace(c) == 0; };
                  name.erase(name.begin(), std::find_if(name.begin(), name.end(), notSpace));
                  name.erase(std::find_if(name.rbegin(), name.rend(), notSpace).base(),
                             name.end());
                  if (!name.empty() && name.front() == '.') name = "-" + name.substr(1);
                  if (name.empty()) return;
                  const std::filesystem::path folder =
                      storage::SectionRoot(saveKind_) / storage::EncodeFileStem(name);
                  if (!storage::EnsureDirectory(folder)) return;
                  presetFolder_ = folder.filename().string();
                  RefreshPresetBrowser(/*reopen*/ false);
              });
}

// mac `requestDeletePresetDialogFolder`: confirm, then the folder AND its
// presets (it is the library's own tree, nothing else lives in there).
void OxoDrumsEditorViewWin::DeletePresetFolder(int index) {
    if (index <= 0 || (std::size_t)(index - 1) >= presetFolders_.size()) return;
    const std::string stem = presetFolders_[(std::size_t)(index - 1)];
    const std::filesystem::path folder = storage::SectionRoot(saveKind_) / stem;
    AskConfirm("Delete folder", "Delete folder \"" + storage::DecodeFileStem(stem) + "\" ?",
               "Delete", [this, folder, stem]() {
                   std::error_code error;
                   std::filesystem::remove_all(folder, error);
                   if (error) return;
                   if (presetFolder_ == stem) presetFolder_.clear();
                   RefreshPresetBrowser(/*reopen*/ false);
               });
}

// mac `requestDeletePresetDialogFile`: a confirm, now that there is a dialog
// layer to ask in (the cross used to arm itself and delete on a second click).
void OxoDrumsEditorViewWin::DeletePresetFromBrowser(int index) {
    if (index < 0 || (std::size_t)index >= presetFiles_.size()) return;
    const std::string name = presetFiles_[(std::size_t)index].name;
    const std::filesystem::path path = presetFiles_[(std::size_t)index].path;
    AskConfirm("Delete", "Delete \"" + name + "\" ?", "Delete", [this, path]() {
        storage::DeleteFile(path);
        RefreshPresetBrowser(/*reopen*/ false);
        RebuildBrowserFiles();
    });
}

// ---- Capture (the Rec button) --------------------------------------------------
//
// INPUT ON: the hold IS the take (mac `beginSlotCapture` / `endSlotCapture`).
// INPUT SYNC: a CLICK arms the start on the next grid step, the next click
// arms the end (`toggleSyncSlotCapture`); the KERNEL's state decides which,
// since it may have refused a start (no host time). The chip shows the
// kernel's state (PollCaptureSync -> RefreshRecButton).

void OxoDrumsEditorViewWin::BeginSlotCapture() {
    if (samplePreset_.recInputMode == kRecInputModeOff || recHeld_) return;
    recHeld_ = true;
    if (hooks_.captureStart != nullptr) hooks_.captureStart(hooks_.engine, selectedSlot_);
    RefreshRecButton();
}

void OxoDrumsEditorViewWin::EndSlotCapture() {
    if (!recHeld_) return;
    recHeld_ = false;
    if (hooks_.captureStop != nullptr) hooks_.captureStop(hooks_.engine, selectedSlot_);
    RefreshRecButton();
}

void OxoDrumsEditorViewWin::ToggleSyncSlotCapture() {
    if (captureSyncState_ != kCaptureSyncIdle) {
        EndSlotCapture();
        return;
    }
    recHeld_ = false;
    BeginSlotCapture();
}

void OxoDrumsEditorViewWin::PollCaptureSync() {
    if (hooks_.captureSyncState == nullptr) return;
    const int state = (int)hooks_.captureSyncState(hooks_.engine);
    const double phase = hooks_.captureSyncPhase != nullptr ? (double)hooks_.captureSyncPhase(hooks_.engine) : 0.0;
    const double rawBarPhase =
        hooks_.captureBarPhase != nullptr ? (double)hooks_.captureBarPhase(hooks_.engine) : -1.0;
    const double barPhase = rawBarPhase < 0.0 ? -1.0 : std::min(rawBarPhase, 1.0);
    // The store's in-flight flag is dropped on the non-idle -> idle
    // transition (empty / cancelled takes never arrive — mac
    // `applyCaptureSyncState`).
    if (captureSyncState_ != kCaptureSyncIdle && state == kCaptureSyncIdle) {
        recHeld_ = false;
    }
    const bool barChanged = (barPhase < 0.0) != (captureBarPhase_ < 0.0) ||
                            (barPhase >= 0.0 && std::abs(barPhase - captureBarPhase_) >= 0.002);
    if (state == captureSyncState_ && std::abs(phase - captureSyncPhase_) < 0.002 && !barChanged) {
        return;
    }
    captureSyncState_ = state;
    captureSyncPhase_ = phase;
    captureBarPhase_ = barPhase;
    RefreshRecButton();
}

// ---- Theme ------------------------------------------------------------------

// Zoom menu / Settings: applies to THIS instance, updates host session state,
// and writes `theme.json` as the starting default for future new instances.
void OxoDrumsEditorViewWin::SetTheme(const wintheme::Theme &theme) {
    wintheme::WriteThemeFile(theme);
    const bool changed = !theme.paintsLike(theme_);
    theme_ = theme;
    if (hooks_.setSessionThemeId != nullptr) {
        const std::string id = ThemeId();
        hooks_.setSessionThemeId(hooks_.engine, id.c_str());
    }
    if (changed) ApplyThemeToUi(/*rebuild*/ true); else RefreshSettingsThemeRow();
    ShowLastChanged("THEME", theme.name);
}

// Host session restore: a known `theme_id` (factory first, then user themes)
// puts that library theme on THIS instance only; unknown / empty leaves it.
void OxoDrumsEditorViewWin::ApplySessionTheme(const std::string &themeId) {
    const std::optional<wintheme::Theme> preset = wintheme::PresetWithId(themeId);
    if (!preset) return;
    if (preset->paintsLike(theme_)) {
        theme_ = *preset;
        return;
    }
    theme_ = *preset;
    ApplyThemeToUi(/*rebuild*/ frame != nullptr);
}

// Library id of the theme on screen, empty = custom (what the host blob carries).
std::string OxoDrumsEditorViewWin::ThemeId() const {
    const std::optional<wintheme::Theme> preset = wintheme::PresetMatching(theme_);
    return preset ? preset->id : std::string();
}

// The views copy palette colours as they build, so a change rebuilds them
// (cheap: the whole frame is a few hundred views).
void OxoDrumsEditorViewWin::ApplyThemeToUi(bool rebuild) {
    winui::ApplyTheme(theme_);
    DecodeBackgroundBitmap();
    if (frame == nullptr) return;
    frame->setBackgroundColor(winui::T.bg);
    // Before BuildUi (open()'s adoption) the palette is all it needs.
    if (background_ == nullptr) return;
    if (rebuild) {
        // DEFERRED to the idle tick: the request usually comes from a view's
        // own mouse handler (a dropdown row), and tearing the frame down under
        // it would free the view mid-call.
        uiRebuildPending_ = true;
    } else {
        background_->setBitmap(backgroundBitmap_);
        frame->invalid();
    }
}

void OxoDrumsEditorViewWin::RebuildUi() {
    if (frame == nullptr) return;
    const bool settingsWasOpen = settingsDialog_ != nullptr && settingsDialog_->isOpen();
    const bool eqWasOpen = eqView_ != nullptr && eqView_->isOpen();
    // Every overlay goes with the views: dropdowns, dialogs, the parked text
    // fields — a theme pick happens from Settings or the zoom menu, nothing
    // else is up; the Settings dialog is reopened over the new UI.
    dropdownKind_ = DropdownKind::kNone;
    waveformSourceKey_.clear();
    if (browserSearchEdit_ != nullptr) browserSearchEdit_->onFocusChanged = nullptr;
    helpTipZones_.reset();
    eqView_ = nullptr;
    frame->removeAll();
    BuildUi();
    if (eqWasOpen && eqView_ != nullptr) eqView_->show();
    RefreshAll();
    RefreshBrowser();
    RefreshDrumsPanels();
    RefreshUndoRedoChips();
    RefreshMIDILearnViews();
    frame->invalid();
    if (settingsWasOpen) OpenSettingsDialog();
}

// ---- Settings (menu > Settings) -----------------------------------------------

void OxoDrumsEditorViewWin::OpenSettingsDialog() {
    if (settingsDialog_ == nullptr) return;
    settingsThemeError_.clear();
    RefreshSettingsThemeRow();
    RefreshSettingsLibraryRow();
    // Shortcuts changed in another process (another host) since.
    shortcuts::Shared().load(storage::LoadPreferences().shortcuts);
    settingsDialog_->show();
}

// The Library row: the root as Explorer writes it, Default live once moved.
void OxoDrumsEditorViewWin::RefreshSettingsLibraryRow() {
    if (settingsDialog_ == nullptr) return;
    std::filesystem::path shown = storage::LibraryRoot();
    shown.make_preferred();
    const std::u8string u8 = shown.u8string();
    settingsDialog_->setLibrary(std::string(u8.begin(), u8.end()), storage::LibraryLocationOverride().empty());
    settingsDialog_->setLocalDataBytes(storage::StorageRootBytes());
}

void OxoDrumsEditorViewWin::RunFileDialog(FileDialogMode mode, const std::string &title,
                                          const std::string &initialDir, const std::string &defaultName,
                                          const std::vector<FileDialogFilter> &filters,
                                          std::function<void(const std::filesystem::path &)> onChosen) {
    if (frame == nullptr) return;
#if defined(__linux__)
    std::vector<oxo::lx::Dialogs::Filter> lxFilters;
    lxFilters.reserve(filters.size());
    for (const FileDialogFilter &f : filters) lxFilters.push_back({f.label, f.ext});
    auto then = [onChosen = std::move(onChosen)](const std::string &picked) {
        if (!picked.empty() && onChosen) onChosen(storage::PathFromUtf8(picked));
    };
    switch (mode) {
        case FileDialogMode::kOpenFile:
            linuxDialogs_.OpenFile(title, initialDir, lxFilters, std::move(then));
            break;
        case FileDialogMode::kSaveFile:
            linuxDialogs_.SaveFile(title, initialDir, defaultName, lxFilters, std::move(then));
            break;
        case FileDialogMode::kSelectDirectory:
            linuxDialogs_.PickFolder(title, initialDir, std::move(then));
            break;
    }
    if (linuxDialogVeil_ != nullptr) linuxDialogVeil_->setActive(linuxDialogs_.Busy());
#else
    const VSTGUI::CNewFileSelector::Style style =
        mode == FileDialogMode::kSaveFile         ? VSTGUI::CNewFileSelector::kSelectSaveFile
        : mode == FileDialogMode::kSelectDirectory ? VSTGUI::CNewFileSelector::kSelectDirectory
                                                   : VSTGUI::CNewFileSelector::kSelectFile;
    VSTGUI::CNewFileSelector *selector = VSTGUI::CNewFileSelector::create(frame, style);
    if (selector == nullptr) return;
    selector->setTitle(title.c_str());
    if (!initialDir.empty()) selector->setInitialDirectory(initialDir.c_str());
    if (!defaultName.empty()) selector->setDefaultSaveName(defaultName.c_str());
    for (const FileDialogFilter &f : filters) {
        selector->addFileExtension(VSTGUI::CFileExtension(f.label.c_str(), f.ext.c_str()));
    }
    std::string picked;
    if (selector->runModal() && selector->getNumSelectedFiles() > 0) {
        if (VSTGUI::UTF8StringPtr file = selector->getSelectedFile(0)) picked = file;
    }
    selector->forget();
    if (!picked.empty() && onChosen) onChosen(storage::PathFromUtf8(picked));
#endif
}

// "Change...": the OS folder picker (mac `chooseLibraryLocation`).
void OxoDrumsEditorViewWin::RunLibraryLocationDialog() {
    RunFileDialog(FileDialogMode::kSelectDirectory, "Choose the Oxo Drums library folder",
                  storage::GenericPath(storage::LibraryRoot()), {}, {},
                  [this](const std::filesystem::path &picked) { ApplyLibraryLocation(picked); });
}

// JUST SWITCHES the library pointer (mac `SampleStore.setLibraryLocation`):
// nothing is moved; empty = the default. The engine's `$LIBRARY` and the
// Browser follow at once, other instances at their next editor open.
void OxoDrumsEditorViewWin::ApplyLibraryLocation(const std::filesystem::path &folder) {
    if (!storage::SetLibraryLocation(folder)) return;
    const std::filesystem::path library = storage::LibraryRoot();
    storage::EnsureDirectory(library);
    if (hooks_.setSampleDataFolder != nullptr) {
        const std::string data = storage::GenericPath(library);
        if (!data.empty()) hooks_.setSampleDataFolder(hooks_.engine, data.c_str());
    }
    RebuildBrowserRoots();
    browserSubPath_.clear();
    EnterBrowserLandingFolder();
    browserSelectedFile_.clear();
    RebuildBrowserFiles();
    RefreshSettingsLibraryRow();
}

void OxoDrumsEditorViewWin::RefreshSettingsThemeRow() {
    if (settingsDialog_ == nullptr) return;
    const std::optional<wintheme::Theme> preset = wintheme::PresetMatching(theme_);
    settingsDialog_->setTheme(preset ? (preset->name.empty() ? "untitled" : preset->name) : "Custom",
                              preset.has_value() && preset->isUserTheme, settingsThemeError_);
}

// Settings > Theme: the presets (factory, then user), "Custom" appended while
// the screen paints like none of them.
void OxoDrumsEditorViewWin::OpenThemeDropdown(const VSTGUI::CRect &anchor) {
    if (dropdown_ == nullptr) return;
    themeMenuThemes_ = wintheme::Presets();
    const std::optional<wintheme::Theme> active = wintheme::PresetMatching(theme_);
    std::vector<winui::DropdownList::Item> items;
    for (const wintheme::Theme &preset : themeMenuThemes_) {
        items.push_back({preset.name.empty() ? "untitled" : preset.name,
                         active.has_value() && active->id == preset.id});
    }
    if (!active) {
        winui::DropdownList::Item custom;
        custom.label = "Custom";
        custom.active = true;
        custom.enabled = false;
        items.push_back(custom);
    }
    dropdownKind_ = DropdownKind::kTheme;
    dropdown_->setAccent(winui::T.dialogAccent);
    winui::DropdownList::Layout layout;
    layout.width = 200.0; // the field's own width
    dropdown_->show(anchor, std::move(items), layout);
}

// Settings > Add...: a theme file saved by the web editor (lenient: unknown
// keys ignored, bad values defaulted), copied into the user Themes folder as
// `<name>.json` and applied. A failure shows under the row, the theme stays.
void OxoDrumsEditorViewWin::RunAddThemeDialog() {
    settingsThemeError_.clear();
    RefreshSettingsThemeRow();
    RunFileDialog(FileDialogMode::kOpenFile, "Add theme", {}, {}, {{"Oxo Simple Theme", "json"}},
                  [this](const std::filesystem::path &path) {
                      settingsThemeError_.clear();
                      std::string text;
                      std::error_code error;
                      const auto bytes = std::filesystem::file_size(path, error);
                      constexpr std::uintmax_t kMaxThemeFileBytes = 20u * 1024u * 1024u;
                      if (error || !storage::ReadFile(path, text)) {
                          settingsThemeError_ = "The selected file could not be read.";
                      } else if (bytes > kMaxThemeFileBytes) {
                          settingsThemeError_ = "File is " + std::to_string(bytes / (1024 * 1024)) +
                                                " MB; the limit is 20 MB.";
                      } else {
                          auto parsed = wintheme::ParseTheme(text, wintheme::BuiltinDefault());
                          if (!parsed) {
                              settingsThemeError_ = "Not valid JSON.";
                          } else if (parsed->recognizedKeyCount == 0) {
                              settingsThemeError_ = "This file is not a valid Oxo theme.";
                          } else {
                              wintheme::Theme stored;
                              std::string addError;
                              if (wintheme::AddUserTheme(text, parsed->theme, path, stored, addError)) {
                                  SetTheme(stored);
                              } else {
                                  settingsThemeError_ = addError;
                              }
                          }
                      }
                      RefreshSettingsThemeRow();
                  });
}

// Settings > Delete: asks, then removes the USER theme on screen and falls
// back to the default theme. Factory themes are not deletable (button off).
void OxoDrumsEditorViewWin::RequestDeleteTheme() {
    const std::optional<wintheme::Theme> preset = wintheme::PresetMatching(theme_);
    if (!preset || !preset->isUserTheme) return;
    const wintheme::Theme doomed = *preset;
    settingsThemeError_.clear();
    AskConfirm("Delete theme", "Delete theme \"" + doomed.name + "\" ?", "Delete", [this, doomed]() {
        if (!wintheme::DeleteUserTheme(doomed)) {
            settingsThemeError_ = "The theme file could not be deleted.";
            RefreshSettingsThemeRow();
            return;
        }
        SetTheme(wintheme::DefaultTheme());
    });
}

// The theme's PNG / JPEG bytes -> a platform bitmap, once per theme change.
void OxoDrumsEditorViewWin::DecodeBackgroundBitmap() {
    backgroundBitmap_ = nullptr;
    if (!theme_.backgroundImage || theme_.backgroundImage->data.empty()) return;
    auto platformBitmap = VSTGUI::getPlatformFactory().createBitmapFromMemory(
        theme_.backgroundImage->data.data(), (std::uint32_t)theme_.backgroundImage->data.size());
    if (platformBitmap == nullptr) return;
    backgroundBitmap_ = VSTGUI::makeOwned<VSTGUI::CBitmap>(platformBitmap);
}

// ---- Slot sampling (the Rec button) ---------------------------------------------
//
// The kernel records while the pad is held and queues the take when it stops;
// this drains that queue with the SAME protocol as the AU and the mac VST3
// bridge (dequeue -> frame count -> copy -> release) and turns it into a
// sample: `applyFinishedSlotCapture` + `SampleStore.applyHostedRecordedSample`.

void OxoDrumsEditorViewWin::PollFinishedCaptures() {
    if (hooks_.dequeueFinishedCaptureSlotIndex == nullptr) return;
    // A take per tick at most is plenty (one pad stops at a time), but drain
    // fully so a burst cannot back the queue up.
    for (int guard = 0; guard < oxo::sampler::kSlotCount; ++guard) {
        const int slotIndex = (int)hooks_.dequeueFinishedCaptureSlotIndex(hooks_.engine);
        if (slotIndex < 0) return;
        const int frameCount =
            hooks_.finishedCaptureFrameCount != nullptr
                ? std::max(0, (int)hooks_.finishedCaptureFrameCount(hooks_.engine))
                : 0;
        if (frameCount <= 0 || hooks_.copyFinishedCaptureFrames == nullptr) {
            if (hooks_.releaseFinishedCapture != nullptr) {
                hooks_.releaseFinishedCapture(hooks_.engine);
            }
            continue;
        }
        // HD: the count is float VALUES (frames x channels), at the host rate.
        const int channels = hooks_.finishedCaptureChannelCount != nullptr
                                 ? std::max(1, (int)hooks_.finishedCaptureChannelCount(hooks_.engine))
                                 : 1;
        const double sampleRate = hooks_.finishedCaptureSampleRate != nullptr
                                      ? std::max(1.0, hooks_.finishedCaptureSampleRate(hooks_.engine))
                                      : 44100.0;
        std::vector<float> pcm((std::size_t)frameCount, 0.0f);
        const int copied =
            (int)hooks_.copyFinishedCaptureFrames(hooks_.engine, pcm.data(), frameCount);
        if (hooks_.releaseFinishedCapture != nullptr) {
            hooks_.releaseFinishedCapture(hooks_.engine);
        }
        if (copied <= 0) continue;
        pcm.resize((std::size_t)copied);
        const int maxFrames = hooks_.captureMaxFrames != nullptr
                                  ? (int)hooks_.captureMaxFrames(hooks_.engine)
                                  : std::numeric_limits<int>::max();
        ApplyFinishedCapture(slotIndex, pcm, channels, sampleRate, copied / channels >= maxFrames);
    }
}

void OxoDrumsEditorViewWin::ApplyFinishedCapture(int slotIndex, const std::vector<float> &samples,
                                                  int channels, double sampleRate,
                                                  bool hitCeiling) {
    // The engine reports a take on the selected pad as the panel's "slot 0";
    // one on another pad (the selection moved mid-take) is the kernel's: it
    // plays it, the document caught it through the engine.
    if (slotIndex != 0 || samples.empty()) return;
    recHeld_ = false;
    channels = std::max(channels, 1);
    const int rate = std::max(1, (int)std::lround(sampleRate));
    std::vector<std::uint8_t> wav = oxo::sampler::SampleWaveCodec::WavData(samples, rate, channels);
    // "REC S4 20260820-171233-004.wav" — the mac's own name and format
    // (`captureFileDateFormatter`), so a take reads the same in both libraries.
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
    const int millis = (int)(std::chrono::duration_cast<std::chrono::milliseconds>(
                                 now.time_since_epoch())
                                 .count() %
                             1000);
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &seconds);
#else
    localtime_r(&seconds, &local);
#endif
    (void)millis;
    // The take's FILE: `$LIBRARY/User/Recordings/<yyyyMMdd-HHmmss> <pad name>.wav`
    // (a ` -2` suffix when the second is taken). The document REFERENCES it
    // — the recording IS this file, nothing is embedded (mac bridge
    // `applyFinishedSlotCapture`).
    char stamp[32];
    std::snprintf(stamp, sizeof(stamp), "%04d%02d%02d-%02d%02d%02d", local.tm_year + 1900, local.tm_mon + 1,
                  local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec);
    std::string padStem = storage::FileSystemSafeName(drums_.summary.Pad(drums_.summary.selectedPad).name);
    for (char &c : padStem) if (c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' || (unsigned char)c < 32) c = '-';
    if (padStem.empty()) padStem = "sample";
    const std::string stem = std::string(stamp) + " " + padStem;
    std::string fileName = stem + ".wav";
    std::string filePath;
    const std::filesystem::path recordings = storage::RecordingsRoot();
    if (!recordings.empty() && storage::EnsureDirectory(recordings)) {
        std::filesystem::path url = recordings / fileName;
        for (int n = 2; storage::FileExists(url); ++n) {
            fileName = stem + " -" + std::to_string(n) + ".wav";
            url = recordings / fileName;
        }
        if (storage::WriteFileAtomic(url, std::string(wav.begin(), wav.end()))) filePath = storage::GenericPath(url);
    }
    if (filePath.empty()) fileName = "REC " + std::string(stamp) + ".wav";

    // Same rule as Load (SampleSlot.replaceAudio): relative settings carry
    // over to the new take, offsets and GAIN reset. The take lands on the
    // VISIBLE round-robin layer (the kernel put it there too); the engine
    // reads the file behind the panel's audio from `samplePath`.
    oxo::sampler::SamplePresetSlotDoc &slot = samplePreset_.slots[0];
    ReplaceSlotAudioDoc(slot, std::move(wav), storage::NewSampleID(), (int)(samples.size() / (std::size_t)channels),
                        kRecordingsFolderID, fileName, oxo::sampler::NormalizedDisplayFileName(fileName));
    slot.samplePath = filePath;
    presetSizeSignature_.clear();
    // The KERNEL ALREADY HOLDS this audio (it just recorded it), so no reload —
    // only the config, which carries the new length and trims. The waveform
    // dialog's decode cache is keyed on the sample id and re-reads by itself.
    waveformSourceKey_.clear();
    // A finished recording is its own undo step, never coalesced into a knob
    // drag that happened to be 0.6 s earlier (mac clears lastEditDate).
    lastHistoryCommitMs_ = 0.0;
    ApplySampleConfigToEngine();
    // The document learns of the take now (its file reference included), so
    // the pad cell lights up and a save right after carries it.
    PushPresetBlobNow();
    AdoptEngineDocumentChanges();
    RefreshSlotSection();
    RefreshWaveform();
    RefreshTopBar();
    RebuildBrowserFiles();
    ShowLastChanged("REC", oxo::sampler::NormalizedDisplayFileName(fileName));
    if (hitCeiling) {
        ShowAlert("Recording stopped", "Samples are limited to " +
                                           std::to_string(oxo::sampler::kImportMaxSeconds) +
                                           " seconds.");
    }
}

// ---- Sample files -----------------------------------------------------------
//
// The Browser panel replaced Simple's LOAD SAMPLE dialog (see RebuildBrowser*);
// what is left here is the import rule every source shares.

namespace {
// The extensions the Browser lists as AUDIO (mac `SampleLibrary
// .audioFileExtensions`); the engine reads WAV / AIFF / FLAC in place,
// anything else is converted here or refused with an alert.
bool IsAudioFile(const std::filesystem::path &path) {
    const std::string ext = storage::FileExtension(path);
    return ext == "wav" || ext == "wave" || ext == "aif" || ext == "aiff" || ext == "aifc" || ext == "flac"
        || ext == "mp3" || ext == "m4a" || ext == "caf" || ext == "ogg";
}
} // namespace

// A file into the SELECTED pad (the one import every source shares).
void OxoDrumsEditorViewWin::ImportSampleIntoSelectedSlot(const std::filesystem::path &path) {
    ImportSampleFromPath(path, std::string());
}

void OxoDrumsEditorViewWin::ImportSampleFromPath(const std::filesystem::path &path, const std::string &sourceFolderID) {
    (void)sourceFolderID;
    LoadFilesIntoPadAndAdopt(drums_.summary.selectedPad, {storage::GenericPath(path)});
}

// Slot SAVE: the slot's whole sample out to a WAV (the EDIT dialog saves the
// SELECTION instead). GAIN baked in (BakedExportWav), like the mac; a blob the
// codec cannot read falls back to the raw bytes.
void OxoDrumsEditorViewWin::RunSlotSampleSaveDialog() {
    if (frame == nullptr) return;
    if (selectedSlot().sampleData.empty()) return;
    std::string name = SelectedSlotCosmeticFileName();
    if (name.empty()) name = "sample";
    std::vector<std::uint8_t> wav = VisibleLayerData(); // the layer the panel shows
    if (auto decoded = oxo::sampler::SampleWaveCodec::Decode(wav)) {
        wav = BakedExportWav(decoded->samples, decoded->sampleRate, decoded->channels,
                             selectedSlot().sampleGainDb);
    }
    RunFileDialog(FileDialogMode::kSaveFile, "Save sample as WAV", {}, name + ".wav",
                  {{"WAV audio", "wav"}},
                  [wav = std::move(wav)](const std::filesystem::path &path) {
                      storage::WriteFileAtomic(path, std::string(wav.begin(), wav.end()));
                  });
}

// ---- Modal dialogs ---------------------------------------------------------
//
// mac `DialogRequest`: one view, the request's callback held here. Everything
// that used to arm a second click can ask properly now.

// A report with nothing to decide (mac `kind: .alert`): one OK, no Cancel.
void OxoDrumsEditorViewWin::ShowAlert(const std::string &title, const std::string &message) {
    if (modalDialog_ == nullptr) return;
    modalPromptRequiresText_ = false;
    modalDialog_->setConfirmEnabled(true);
    // EVERY exit re-syncs the field, confirm included: the dialog hides itself
    // but the CTextEdit is the EDITOR's view, and a prompt that was confirmed
    // would otherwise leave its box floating over the canvas.
    modalDialog_->onConfirm = [this](const std::string &) { SyncModalDialogField(); };
    modalDialog_->onCancel = [this]() { SyncModalDialogField(); };
    updateCheckDialogOpen_ = false; // its answer must not replace this one
    modalDialog_->show(winui::ModalDialog::Kind::kAlert, title, message, "OK");
    SyncModalDialogField();
}

void OxoDrumsEditorViewWin::AskConfirm(const std::string &title, const std::string &message,
                                        const std::string &confirmLabel,
                                        std::function<void()> onConfirm) {
    if (modalDialog_ == nullptr) return;
    modalPromptRequiresText_ = false;
    modalDialog_->setConfirmEnabled(true);
    modalDialog_->onConfirm = [this, action = std::move(onConfirm)](const std::string &) {
        // Hide the prompt field FIRST: the action may open the next dialog,
        // which re-syncs for itself (see ShowAlert).
        SyncModalDialogField();
        if (action) action();
    };
    modalDialog_->onCancel = [this]() { SyncModalDialogField(); };
    updateCheckDialogOpen_ = false; // its answer must not replace this one
    modalDialog_->show(winui::ModalDialog::Kind::kConfirm, title, message, confirmLabel);
    SyncModalDialogField();
}

void OxoDrumsEditorViewWin::AskConfirm(const std::string &title, const std::string &message,
                                        const std::string &confirmLabel, const std::string &checkboxLabel,
                                        bool checked, std::function<void(bool)> onConfirm) {
    if (modalDialog_ == nullptr) return;
    AskConfirm(title, message, confirmLabel, std::function<void()>());
    modalDialog_->onConfirm = [this, action = std::move(onConfirm)](const std::string &) {
        SyncModalDialogField();
        if (action) action(modalDialog_->checked());
    };
    modalDialog_->setCheckbox(checkboxLabel, checked);
}

void OxoDrumsEditorViewWin::AskPrompt(const std::string &title, const std::string &message,
                                       const std::string &confirmLabel,
                                       const std::string &initialText,
                                       std::function<void(const std::string &)> onConfirm,
                                       bool requiresText) {
    if (modalDialog_ == nullptr || modalPromptEdit_ == nullptr) return;
    modalPromptRequiresText_ = requiresText;
    modalPromptEdit_->setText(initialText.c_str());
    modalDialog_->setFieldText(initialText);
    modalDialog_->setConfirmEnabled(!requiresText || !initialText.empty());
    modalDialog_->onConfirm = [this, action = std::move(onConfirm)](const std::string &text) {
        SyncModalDialogField();
        if (action) action(text);
    };
    modalDialog_->onCancel = [this]() { SyncModalDialogField(); };
    updateCheckDialogOpen_ = false; // its answer must not replace this one
    modalDialog_->show(winui::ModalDialog::Kind::kPrompt, title, message, confirmLabel);
    SyncModalDialogField();
    modalPromptEdit_->takeFocus();
}

void OxoDrumsEditorViewWin::AskPrompt(const std::string &title, const std::string &confirmLabel,
                                       const std::string &initialText, const std::string &checkboxLabel,
                                       bool checked, std::function<void(const std::string &, bool)> onConfirm,
                                       bool requiresText) {
    if (modalDialog_ == nullptr || modalPromptEdit_ == nullptr) return;
    AskPrompt(title, "", confirmLabel, initialText, std::function<void(const std::string &)>(), requiresText);
    modalDialog_->onConfirm = [this, action = std::move(onConfirm)](const std::string &text) {
        SyncModalDialogField();
        if (action) action(text, modalDialog_->checked());
    };
    modalDialog_->setCheckbox(checkboxLabel, checked);
    SyncModalDialogField(); // the panel grew: the field moved
}

// ---- Dialog keyboard --------------------------------------------------------
//
// The mac gets ESCAPE / RETURN from SwiftUI for free; here the frame's
// keyboard hook is the only place both the host's `IPlugView::onKeyDown` route
// and a directly focused window end up. ONLY those two keys, and only while a
// dialog is open — anything else stays unconsumed and travels on to the host,
// which is what keeps the space bar transport working over an open editor.

void OxoDrumsEditorViewWin::onKeyboardEvent(VSTGUI::KeyboardEvent &event,
                                             VSTGUI::CFrame *) {
    if (event.type != VSTGUI::EventType::KeyDown) return;
    // Settings > Shortcuts is recording: the key IS the new shortcut.
    if (settingsDialog_ != nullptr && settingsDialog_->isRecordingShortcut()) {
        settingsDialog_->captureShortcut(event);
        event.consumed = true;
        return;
    }
    if (HandleShortcut(event)) {
        event.consumed = true;
        return;
    }
    if (!event.modifiers.empty()) return;
    if (event.virt == VSTGUI::VirtualKey::Escape) {
        event.consumed = CloseTopmostDialog();
    } else if (event.virt == VSTGUI::VirtualKey::Return ||
               event.virt == VSTGUI::VirtualKey::Enter) {
        // In the Browser's search field RETURN only ends the typing.
        if (browserSearchEdit_ != nullptr && frame != nullptr && frame->getFocusView() == browserSearchEdit_) {
            CommitFocusedTextEdit();
            event.consumed = true;
            return;
        }
        event.consumed = ConfirmTopmostDialog();
        // No dialog: RETURN = a DOUBLE-CLICK on the Browser's selected row
        // (mac `browserOpenSelection`), once the last click was in it.
        if (!event.consumed && focusZone_ == FocusZone::kBrowser) event.consumed = OpenBrowserSelection();
    } else if (event.virt == VSTGUI::VirtualKey::Down ||
               event.virt == VSTGUI::VirtualKey::Up) {
        event.consumed = StepBrowserSelection(event.virt == VSTGUI::VirtualKey::Down ? 1 : -1);
    } else if (event.virt == VSTGUI::VirtualKey::Tab && browserSearchEdit_ != nullptr && frame != nullptr &&
               frame->getFocusView() == browserSearchEdit_) {
        // TAB in the Browser's search field (mac `browserFocusFirstFile`):
        // the typing ends, the FILES list takes the keys on its first file
        // row, picked like an arrow step (an empty list: nothing selected).
        CommitFocusedTextEdit();
        // A listing still running: the rows on screen are the old folder's.
        for (std::size_t i = 0; browserListJob_ == nullptr && i < browserFiles_.size(); ++i) {
            if (browserFiles_[i].isDirectory) continue;
            BrowserKeyboardPick((int)i, /*viaReturn*/ false);
            if (browserPanel_ != nullptr) browserPanel_->revealFileRow((int)i);
            break;
        }
        event.consumed = true;
    }
}

// KEYBOARD SHORTCUTS (Settings > Shortcuts, OxoWinShortcuts.h). A key reaching
// this hook was handed to the plugin (its window has the focus, or the host's
// `onKeyDown` route, which hosts only use for the focused plugin view), so a
// shortcut is ALWAYS consumed. UNDO / REDO even with nothing to undo: falling
// through, the host's undo can remove the plugin itself (Live: undo of the
// insert = all edits lost). The topmost dialog with its own history (audio
// editor, EQs) gets them, else the document's timeline (the top-bar chips). A
// focused text field keeps every key (the native edit control).
bool OxoDrumsEditorViewWin::HandleShortcut(const VSTGUI::KeyboardEvent &event) {
    const std::optional<shortcuts::Command> command = shortcuts::CommandFor(shortcuts::Shared(), event);
    if (!command.has_value()) return false;
    if (frame != nullptr && dynamic_cast<VSTGUI::CTextEdit *>(frame->getFocusView()) != nullptr) return false;
    if (event.isRepeat && !shortcuts::Info(*command).repeats) return true;
    if (*command == shortcuts::Command::kLiveRecord) {
        ToggleLiveRecord();
        return true;
    }
    if (*command == shortcuts::Command::kToggleMixer) {
        SetMixerVisible(!drums_.mixerVisible);
        return true;
    }
    const bool redo = *command == shortcuts::Command::kRedo;
    if (audioEditorView_ != nullptr && audioEditorView_->isOpen()) {
        redo ? audioEditor_.redo() : audioEditor_.undo();
        audioEditorView_->refresh();
    } else if (trackEqView_ != nullptr && trackEqView_->isOpen()) {
        redo ? trackEq_.redo() : trackEq_.undo();
        trackEqView_->refresh();
    } else if (delayEqView_ != nullptr && delayEqView_->isOpen()) {
        redo ? delayEq_.redo() : delayEq_.undo();
        delayEqView_->refresh();
    } else if (eqView_ != nullptr && eqView_->isOpen()) {
        redo ? eq_.redo() : eq_.undo();
        eqView_->refresh();
    } else {
        redo ? RedoUnified() : UndoUnified();
    }
    return true;
}

// mac `stepLoadDialogSelection` / `stepPresetDialogSelection`: in the two file
// browsers the arrows move the selection one LOADABLE row and load it, exactly
// like a single click. Directories are skipped (stepping must not change
// folder), and at either end the key is still consumed — letting it through
// would scroll the host's arrangement from inside a dialog.
bool OxoDrumsEditorViewWin::StepBrowserSelection(int offset) {
    // A focused text field owns the arrows: they move the caret in the SAVE
    // dialog's name field, and this hook runs BEFORE the focused view.
    if (frame != nullptr && dynamic_cast<VSTGUI::CTextEdit *>(frame->getFocusView()) != nullptr) {
        return false;
    }
    // Anything ABOVE the browsers keeps the arrows (same z-order as
    // CloseTopmostDialog, which is where the load dialog outranks the waveform
    // editor).
    if (modalDialog_ != nullptr && modalDialog_->isOpen()) return false;
    if (aboutDialog_ != nullptr && aboutDialog_->isOpen()) return false;
    if (tipsDialog_ != nullptr && tipsDialog_->isOpen()) return false;
    if (dropdown_ != nullptr && dropdown_->isOpen()) return false;
    if (sceneDialog_ != nullptr && sceneDialog_->isOpen()) return false;
    if (chordDialog_ != nullptr && chordDialog_->isOpen()) return false;
    if (presetBrowser_ != nullptr && presetBrowser_->isOpen()) {
        return StepPresetBrowserSelection(offset);
    }
    // The Browser panel (always visible): the previous / next file row of
    // ANY kind, picked with a single click's rules (mac `browserStepSelection`).
    // Only once the last click was in it: arrows pressed after a click in the
    // Sequencer / Pads / Sampler / top bar never step files.
    return focusZone_ == FocusZone::kBrowser && StepBrowserFileSelection(offset);
}

// Every click in the editor, before it is dispatched: the panel under it gets
// the keyboard. A click in a dialog / dropdown over the canvas keeps the zone
// it was opened from (a confirm over the Sequencer must not take the
// Browser's arrows away). Clicks outside the editor never arrive here — and
// neither do keys, which the host only hands to the focused plugin window.
void OxoDrumsEditorViewWin::NoteClick(const VSTGUI::CPoint &point) {
    const bool overlayOpen = (modalDialog_ != nullptr && modalDialog_->isOpen()) ||
                             (tipsDialog_ != nullptr && tipsDialog_->isOpen()) ||
                             (aboutDialog_ != nullptr && aboutDialog_->isOpen()) ||
                             (dropdown_ != nullptr && dropdown_->isOpen()) ||
                             (sceneDialog_ != nullptr && sceneDialog_->isOpen()) ||
                             (chordDialog_ != nullptr && chordDialog_->isOpen()) ||
                             (presetBrowser_ != nullptr && presetBrowser_->isOpen()) ||
                             (settingsDialog_ != nullptr && settingsDialog_->isOpen()) ||
                             (voiceTuningDialog_ != nullptr && voiceTuningDialog_->isOpen());
    if (overlayOpen && focusZone_ != FocusZone::kNone) return;
    if (DL::kBrowser.contains(point.x, point.y)) {
        focusZone_ = FocusZone::kBrowser;
    } else if (DL::kSceneBar.contains(point.x, point.y) || DL::kSequencer.contains(point.x, point.y)) {
        focusZone_ = FocusZone::kSequencer;
    } else if (DL::kPads.contains(point.x, point.y)) {
        focusZone_ = FocusZone::kPads;
    } else if (DL::kSamplerZone.contains(point.x, point.y)) {
        focusZone_ = FocusZone::kSampler;
    } else {
        focusZone_ = FocusZone::kTopBar;
    }
}

// The row to move to, or -1 when the list has nothing steppable. `rows` holds
// the indices of the loadable rows, `position` where the selection sits in it.
namespace {
int NextBrowserRow(const std::vector<int> &rows, int position, int offset) {
    if (rows.empty()) return -1;
    if (position < 0) return offset >= 0 ? rows.front() : rows.back();
    const int next = position + offset;
    if (next < 0 || next >= (int)rows.size()) return -1; // at the end: stay put
    return rows[(std::size_t)next];
}
} // namespace

bool OxoDrumsEditorViewWin::StepPresetBrowserSelection(int offset) {
    // The highlighted row is the save TARGET while saving, the loaded preset
    // otherwise — RefreshPresetBrowser picks the same one.
    const bool saving = presetMode_ == winui::PresetBrowser::Mode::kSave;
    const std::string selected = saving ? TypedPresetName() : samplePreset_.presetName;
    std::vector<int> rows;
    int position = -1;
    for (std::size_t i = 0; i < presetFiles_.size(); ++i) {
        if (presetFiles_[i].isDirectory) continue; // factory folders: browsing only
        if (presetFiles_[i].name == selected) position = (int)rows.size();
        rows.push_back((int)i);
    }
    if (rows.empty()) return false;
    const int index = NextBrowserRow(rows, position, offset);
    if (index < 0) return true;
    presetTapName_.clear();
    presetTapMs_ = 0.0;
    PickPresetFromBrowser(index);
    presetTapName_.clear();
    if (presetBrowser_ != nullptr) presetBrowser_->revealFileRow(index);
    return true;
}

void OxoDrumsEditorViewWin::CommitFocusedTextEdit() {
    if (frame == nullptr) return;
    auto *edit = dynamic_cast<VSTGUI::CTextEdit *>(frame->getFocusView());
    if (edit == nullptr) return;
    frame->setFocusView(nullptr);
    // looseFocus() reads the platform control back into the CTextEdit and
    // fires valueChanged, so the typed text is ours before the action runs.
    edit->looseFocus();
}

// Z-order first (the modal confirm sits over everything, a dropdown over the
// dialog that opened it), so ESCAPE peels the layers off one at a time.
bool OxoDrumsEditorViewWin::CloseTopmostDialog() {
    CommitFocusedTextEdit();
#if defined(__linux__)
    if (linuxDrag_.Active()) {
        linuxDrag_.Cancel(frame);
        return true;
    }
    if (linuxDialogs_.Busy()) {
        linuxDialogs_.Close();
        if (linuxDialogVeil_ != nullptr) linuxDialogVeil_->setActive(linuxDialogs_.Busy());
        return true;
    }
#endif
    if (modalDialog_ != nullptr && modalDialog_->isOpen()) {
        modalDialog_->triggerCancel();
        return true;
    }
    if (tipsDialog_ != nullptr && tipsDialog_->isOpen()) {
        tipsDialog_->dismiss(/*forever*/ false);
        return true;
    }
    if (aboutDialog_ != nullptr && aboutDialog_->isOpen()) {
        aboutDialog_->hide();
        return true;
    }
    if (dropdown_ != nullptr && dropdown_->isOpen()) {
        dropdown_->hide();
        dropdownKind_ = DropdownKind::kNone;
        return true;
    }
    if (sceneDialog_ != nullptr && sceneDialog_->isOpen()) {
        sceneDialog_->triggerCancel();
        return true;
    }
    if (chordDialog_ != nullptr && chordDialog_->isOpen()) {
        chordDialog_->hide();
        return true;
    }
    if (presetBrowser_ != nullptr && presetBrowser_->isOpen()) {
        ClosePresetBrowser();
        return true;
    }
    if (settingsDialog_ != nullptr && settingsDialog_->isOpen()) {
        settingsDialog_->hide();
        return true;
    }
    if (voiceTuningDialog_ != nullptr && voiceTuningDialog_->isOpen()) {
        voiceTuningDialog_->hide();
        return true;
    }
    if (CloseEqIfOpen()) return true;
    if (drums_.trackEqEngine >= 0) {
        CloseTrackEq();
        return true;
    }
    if (drums_.delayEqEngine >= 0) {
        CloseDelayEq();
        return true;
    }
    // The audio editor: its Gain / Normalize / TS dialog first, then the
    // editor itself (mac `closeTopmostDialog`).
    if (audioEditorView_ != nullptr && audioEditorView_->isOpen()) {
        if (audioEditor_.dialog() != winui::AudioEditorModel::Dialog::kNone) {
            audioEditor_.cancelDialog();
            audioEditorView_->refresh();
        } else {
            audioEditor_.close();
        }
        return true;
    }
    if (midiLearnActive_) {
        ExitMIDILearn();
        return true;
    }
    return false;
}

// RETURN = the button the dialog would highlight: the modal's OK / Delete /
// Create, the browser's Save. A dialog whose only exit IS its close button
// (the sample browser, EDIT) treats it as that button.
bool OxoDrumsEditorViewWin::ConfirmTopmostDialog() {
    CommitFocusedTextEdit();
    if (modalDialog_ != nullptr && modalDialog_->isOpen()) {
        modalDialog_->triggerConfirm();
        return true;
    }
    // A dialog whose only exit is its close button (like the sample browser).
    if (tipsDialog_ != nullptr && tipsDialog_->isOpen()) {
        tipsDialog_->dismiss(/*forever*/ false);
        return true;
    }
    if (aboutDialog_ != nullptr && aboutDialog_->isOpen()) {
        aboutDialog_->hide();
        return true;
    }
    if (dropdown_ != nullptr && dropdown_->isOpen()) {
        dropdown_->hide();
        dropdownKind_ = DropdownKind::kNone;
        return true;
    }
    if (sceneDialog_ != nullptr && sceneDialog_->isOpen()) {
        sceneDialog_->triggerConfirm();
        return true;
    }
    if (chordDialog_ != nullptr && chordDialog_->isOpen()) {
        chordDialog_->hide();
        return true;
    }
    if (presetBrowser_ != nullptr && presetBrowser_->isOpen()) {
        if (presetMode_ == winui::PresetBrowser::Mode::kSave) {
            ConfirmPresetSave();
        } else {
            ClosePresetBrowser();
        }
        return true;
    }
    if (settingsDialog_ != nullptr && settingsDialog_->isOpen()) {
        settingsDialog_->hide();
        return true;
    }
    if (voiceTuningDialog_ != nullptr && voiceTuningDialog_->isOpen()) {
        voiceTuningDialog_->hide();
        return true;
    }
    // The audio editor's dialog: RETURN = OK (mac `confirmTopmostDialog`).
    // The editor itself has no primary button, the key is left to the host.
    if (audioEditorView_ != nullptr && audioEditorView_->isOpen() &&
        audioEditor_.dialog() != winui::AudioEditorModel::Dialog::kNone) {
        audioEditor_.confirmDialog();
        audioEditorView_->refresh();
        return true;
    }
    return false;
}

void OxoDrumsEditorViewWin::CloseModalDialog() {
    if (modalDialog_ == nullptr) return;
    modalDialog_->hide();
    SyncModalDialogField();
}

void OxoDrumsEditorViewWin::SyncModalDialogField() {
    if (modalPromptEdit_ == nullptr || modalDialog_ == nullptr) return;
    const bool prompting = modalDialog_->isOpen() &&
                           modalDialog_->kind() == winui::ModalDialog::Kind::kPrompt;
    // The SCENE dialog borrows the same parked field for its name (the modal
    // confirm outranks it: a confirm over the scene dialog takes the field).
    const bool sceneNaming = !prompting && sceneDialog_ != nullptr && sceneDialog_->isOpen();
    modalPromptEdit_->setTag(sceneNaming ? kTagSceneName : kTagModalPrompt);
    if (sceneNaming) {
        modalPromptEdit_->setViewSize(sceneDialog_->fieldRect(), /*invalid*/ true);
        modalPromptEdit_->setMouseableArea(sceneDialog_->fieldRect());
        modalPromptEdit_->setMouseEnabled(true);
        modalPromptEdit_->setVisible(true);
        modalPromptEdit_->invalid();
        return;
    }
    if (!prompting) {
        if (modalPromptEdit_->isVisible()) {
            modalPromptEdit_->looseFocus();
            modalPromptEdit_->setVisible(false);
            modalPromptEdit_->setMouseEnabled(false);
        }
        return;
    }
    modalPromptEdit_->setViewSize(modalDialog_->fieldRect(), /*invalid*/ true);
    modalPromptEdit_->setMouseableArea(modalDialog_->fieldRect());
    modalPromptEdit_->setMouseEnabled(true);
    modalPromptEdit_->setVisible(true);
    modalPromptEdit_->invalid();
}

// ---- Last-changed readout --------------------------------------------------
//
// mac `showLastChangedControl`: NAME + formatted value under the wordmark for
// 3 s. The mac spells the pair out at every call site; here the naming and the
// formatting live in ONE table, so a control cannot be forgotten and the
// formats cannot drift apart.

void OxoDrumsEditorViewWin::ShowLastChanged(const std::string &name, const std::string &value) {
    if (lastChangedLabel_ == nullptr) return;
    lastChangedLabel_->setInfo(name, value);
    lastChangedHideAtMs_ = NowMs() + 3000.0;
}

void OxoDrumsEditorViewWin::ShowLastChangedForTag(std::int32_t tag, int intValue) {
    char text[32];
    switch (tag) {
        case kTagKnobStart: ShowLastChanged("START", PermilleLabel(intValue)); return;
        case kTagKnobEnd: ShowLastChanged("END", PermilleLabel(intValue)); return;
        case kTagKnobLoop: ShowLastChanged("LOOP", PermilleLabel(intValue)); return;
        case kTagMiniRandom: ShowLastChanged("RANDOM START", std::to_string(intValue)); return;
        case kTagMiniXfade: ShowLastChanged("X-FADE", std::to_string(intValue)); return;
        case kTagMiniVelEnv: ShowLastChanged("VEL > ENV", std::to_string(intValue)); return;
        case kTagMiniVelLevel: ShowLastChanged("VEL > LEVEL", std::to_string(intValue)); return;
        case kTagMiniPortamento: ShowLastChanged("PORTAMENTO", std::to_string(intValue)); return;
        case kTagMiniLpfKey: ShowLastChanged("KEY > LPF", std::to_string(intValue)); return;
        case kTagMiniBassComp: ShowLastChanged("BASS COMP", std::to_string(intValue)); return;
        case kTagMiniAnalog: ShowLastChanged("ANALOG", std::to_string(intValue)); return;
        case kTagMiniEnv2Attack: ShowLastChanged("ENV2 ATTACK", std::to_string(intValue)); return;
        case kTagMiniEnv2Decay: ShowLastChanged("ENV2 DECAY", std::to_string(intValue)); return;
        case kTagMiniEnv2Sustain: ShowLastChanged("ENV2 SUSTAIN", std::to_string(intValue)); return;
        case kTagMiniEnv2Release: ShowLastChanged("ENV2 RELEASE", std::to_string(intValue)); return;
        case kTagRootSeg: ShowLastChanged("ROOT", std::to_string(intValue)); return;
        case kTagVolume:
            std::snprintf(text, sizeof(text), "%+d dB", intValue);
            ShowLastChanged("VOLUME", text);
            return;
        default: return;
    }
}

// ---- Waveform strip --------------------------------------------------------
//
// `OxoInlineWaveform`: the always-on block with the trim markers, play
// points and X-FADE ramps; the trim setters and the destructive ops (TRIM /
// MONO / SAVE SELECTION) hang off it and the wave row.

// The trim AS THE PANEL SHOWS IT: with round-robin layers, clamped into the
// visible layer's own length (mac `presenting(layer:)`).
oxo::sampler::SampleEditBounds OxoDrumsEditorViewWin::SelectedSlotBounds() const {
    return PresentedBounds(selectedSlot(), VisibleSampleLayer());
}

// mac `cosmeticFileName` of what the panel shows: what the user typed, else
// the source file, else the path — all reduced to a leaf name.
std::string OxoDrumsEditorViewWin::SelectedSlotCosmeticFileName() const {
    return SlotLayerName(selectedSlot(), VisibleSampleLayer());
}

// Decode for DISPLAY only, and only when the source actually changed (slot,
// sample id or length — mac `currentWaveformSourceKey`): a TRIM or a MONO
// pass is exactly what must re-decode, a knob turn is not. Stereo: left and
// right as two lanes.
void OxoDrumsEditorViewWin::LoadWaveformSamples() {
    if (waveform_ == nullptr) return;
    const oxo::sampler::SamplePresetSlotDoc &slot = selectedSlot();
    const int layer = VisibleSampleLayer();
    const std::string key = std::to_string(selectedSlot_) + "|" + std::to_string(layer) + "|" +
                            VisibleLayerSampleID() + "|" + std::to_string(slot.sampleLengthSmpl);
    if (key == waveformSourceKey_) return;
    waveformSourceKey_ = key;
    std::vector<float> left, right;
    int rate = 0;
    if (auto decoded = oxo::sampler::SampleWaveCodec::Decode(VisibleLayerData())) {
        rate = decoded->sampleRate;
        if (decoded->channels >= 2) {
            const std::size_t frames = decoded->samples.size() / 2;
            left.resize(frames);
            right.resize(frames);
            for (std::size_t i = 0; i < frames; ++i) {
                left[i] = decoded->samples[i * 2];
                right[i] = decoded->samples[i * 2 + 1];
            }
        } else {
            left = decoded->samples;
        }
    }
    waveform_->setSamples(std::move(left), std::move(right), rate);
}

// The voices' read positions in frames (30 Hz), -1 = silent (mac
// `voicePlayheads`).
void OxoDrumsEditorViewWin::PollVoicePlayheads() {
    if (waveform_ == nullptr || hooks_.voicePlayheadPosition == nullptr) return;
    std::vector<double> positions;
    for (int voice = 0; voice < oxo::sampler::kVoicesPerSlot; ++voice) {
        const float position = hooks_.voicePlayheadPosition(hooks_.engine, voice);
        if (position >= 0.0f) positions.push_back((double)position);
    }
    // The audio editor also shows the raw audition's head (MIDI capture and
    // Play go through it), like the mac's `voicePlayheads` while it is up.
    const float audition = hooks_.auditionPlayheadPosition != nullptr ? hooks_.auditionPlayheadPosition(hooks_.engine) : -1.0f;
    if (audioEditorView_ != nullptr && audioEditorView_->isOpen()) {
        std::vector<double> editorHeads = positions;
        if (audition >= 0.0f) editorHeads.push_back((double)audition);
        audioEditorView_->setPlayheads(std::move(editorHeads));
    }
    TrackAudioEditorPreview(audition);
    waveform_->setVoicePlayheads(std::move(positions));
}

// Click on the file name under the wave (mac `requestRenameSelectedSample`):
// "Rename pad too" (preference, missing = ON) gives the selected pad the
// sample's new name as well (the name the sample then shows).
void OxoDrumsEditorViewWin::RequestRenameSelectedSample() {
    if (selectedSlot().sampleData.empty()) return;
    AskPrompt("Rename sample", "OK", SelectedSlotCosmeticFileName(), "Rename pad too",
              storage::LoadPreferences().renamePadWithSample,
              [this](const std::string &name, bool renamePad) {
                  storage::Preferences preferences = storage::LoadPreferences();
                  preferences.renamePadWithSample = renamePad;
                  storage::SavePreferences(preferences);
                  SetSelectedSlotDisplayFileName(name);
                  if (!renamePad || hooks_.renamePad == nullptr) return;
                  const std::string padName = SelectedSlotCosmeticFileName();
                  if (padName.empty()) return;
                  hooks_.renamePad(hooks_.engine, drums_.summary.SelectedSlot(), padName.c_str());
                  AdoptEngineDocumentChanges();
              },
              /*requiresText*/ true);
}

// The single-cycle picker (mac `openSingleCycleDropdown`): two columns of six
// — fixed lengths left, divisors right — the current option lit, and a
// "Length (N)" footer that locks the trim's present length without a wave
// grid. Opens to the RIGHT of the field (too tall for either side of the row).
void OxoDrumsEditorViewWin::OpenSingleCycleDropdown() {
    if (dropdown_ == nullptr) return;
    const int current = selectedSlot().sampleSingleCycleSmpl;
    std::vector<winui::DropdownList::Item> items;
    for (int option : kSingleCycleOptions) {
        items.push_back({SingleCycleLabel(option), option == current});
    }
    const oxo::sampler::SampleEditBounds bounds = SelectedSlotBounds();
    const int length = std::max(bounds.end - bounds.start, 0);
    winui::DropdownList::Item footer;
    footer.label = "Length (" + std::to_string(length) + ")";
    footer.active = oxo::sampler::LockedTrimLength(TrimConfigForDoc(selectedSlot())) > 0;
    footer.enabled = length > 0;
    footer.fullWidth = true;
    items.push_back(footer);
    dropdownKind_ = DropdownKind::kSingleCycle;
    // The list is a two-column grid with a full-width "Length (N)" footer,
    // opened BESIDE the field (mac `.beside(OxoL.Wave.singleCycle)`).
    winui::DropdownList::Layout layout;
    layout.columns = 2;
    layout.beside = true;
    layout.width = L::Wave::kSingleCycle.w * 2.0 + 7.0;
    dropdown_->setAccent(winui::T.dialogAccent);
    dropdown_->show(S(L::Wave::kSingleCycle).rect(), std::move(items), layout);
}

// mac `setWaveformSingleCycleOption`: entering wavetable mode snaps the
// current TRIM START to the nearest whole wave in the same undo step (a file
// shorter than one cycle has no wave: the trim is left alone). A free length
// lock has no grid: nothing moves.
void OxoDrumsEditorViewWin::SetWaveformSingleCycleOption(int option) {
    oxo::sampler::SamplePresetSlotDoc &slot = selectedSlot();
    if (option == slot.sampleSingleCycleSmpl) return;
    const int start = SelectedSlotBounds().start;
    slot.sampleSingleCycleSmpl = option;
    oxo::sampler::SlotConfig config = TrimConfigForDoc(slot);
    const int cycle = oxo::sampler::SingleCycleFrames(option, slot.sampleLengthSmpl);
    if (cycle > 0) {
        oxo::sampler::SetSlotTrimToWave(config, (int)std::lround((double)start / (double)cycle));
        slot.sampleStartSmpl = config.sampleStartSmpl;
        slot.sampleEndSmpl = config.sampleEndSmpl;
    }
    ApplySampleConfigToEngine();
    RefreshSlotSection();
    RefreshWaveform();
    ShowLastChanged("CYCLE", SingleCycleLabel(option));
}

// "Length (N)": locks the trim's present length, the trim itself stays.
void OxoDrumsEditorViewWin::LockWaveformTrimLength() {
    const oxo::sampler::SampleEditBounds bounds = SelectedSlotBounds();
    const int length = bounds.end - bounds.start;
    if (length <= 0) return;
    SetWaveformSingleCycleOption(-(oxo::sampler::kSingleCycleFreeLockBase + length));
}

// POSITION slider / a raw marker drag in wavetable mode: trim onto wave
// `index` (0-based).
void OxoDrumsEditorViewWin::SetSelectedSlotWaveIndex(int index) {
    oxo::sampler::SamplePresetSlotDoc &slot = selectedSlot();
    oxo::sampler::SlotConfig config = TrimConfigForDoc(slot);
    if (!oxo::sampler::SetSlotTrimToWave(config, index)) return;
    slot.sampleStartSmpl = config.sampleStartSmpl;
    slot.sampleEndSmpl = config.sampleEndSmpl;
    ApplySampleConfigToEngine();
    RefreshSlotSection();
    RefreshWaveform();
}

// Wave row `<` / `>` (mac `loadAdjacentFile`): the folder the visible
// layer's FILE lives in (`samplePath`; a referenced sample) is re-listed and
// the neighbouring audio file loads into the selected pad; a file that fails
// to read is skipped. Nothing happens without a known file.
void OxoDrumsEditorViewWin::LoadAdjacentFile(int delta) {
    const oxo::sampler::SamplePresetSlotDoc &slot = selectedSlot();
    if (slot.samplePath.empty()) return;
    const std::filesystem::path current = storage::PathFromUtf8(slot.samplePath);
    const std::filesystem::path directory = current.parent_path();
    std::vector<std::filesystem::path> files;
    std::error_code error;
    for (const auto &entry : std::filesystem::directory_iterator(directory, error)) {
        if (!entry.is_directory(error) && IsAudioFile(entry.path())) files.push_back(entry.path());
    }
    if (files.empty()) return;
    std::sort(files.begin(), files.end(), [](const std::filesystem::path &a, const std::filesystem::path &b) {
        std::string left = storage::GenericPath(a.filename()), right = storage::GenericPath(b.filename());
        for (char &c : left) c = (char)std::tolower((unsigned char)c);
        for (char &c : right) c = (char)std::tolower((unsigned char)c);
        return left < right;
    });
    int index = -1;
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (files[i].filename() == current.filename()) index = (int)i;
    }
    if (index < 0) return;
    const int count = (int)files.size();
    const std::filesystem::path &next = files[(std::size_t)((index + delta + count) % count)];
    LoadFilesIntoPadAndAdopt(drums_.summary.selectedPad, {storage::GenericPath(next)});
}

// Markers are stored in FRAMES; the clamps are the mac's
// (`setSelectedSlotSampleStartSmpl` / `...EndSmpl`): wavetable mode snaps to
// whole waves, a free lock drags the pair, else a drag can never cross the
// other marker or leave a zero-length selection.
void OxoDrumsEditorViewWin::BeginMultiTrimGesture(bool isStart) {
    if (!drums_.IsMultiPadSelected()) return;
    const oxo::sampler::SampleEditBounds bounds = SelectedSlotBounds();
    if (bounds.totalLength <= 0) return;
    multiTrimGestureOpen_ = true;
    multiTrimAnchorSample_ = isStart ? bounds.start : bounds.end;
    multiTrimAnchorLength_ = bounds.totalLength;
    BeginMultiPadParamGesture();
}

void OxoDrumsEditorViewWin::EndMultiTrimGesture() {
    if (!multiTrimGestureOpen_) return;
    multiTrimGestureOpen_ = false;
    EndMultiPadParamGesture();
}

void OxoDrumsEditorViewWin::SetSelectedSlotStartSample(int sample) {
    oxo::sampler::SamplePresetSlotDoc &slot = selectedSlot();
    oxo::sampler::SlotConfig config = TrimConfigForDoc(slot);
    const int cycle = oxo::sampler::SingleCycleFrames(config.sampleSingleCycleSmpl, config.sampleLengthSmpl);
    const int lock = oxo::sampler::LockedTrimLength(config);
    bool changed = false;
    if (cycle > 0) {
        changed = oxo::sampler::SetSlotTrimToWave(config, (int)std::lround((double)sample / (double)cycle));
    } else if (lock > 0) {
        changed = oxo::sampler::SetSlotLockedTrimStart(config, sample);
    } else {
        const oxo::sampler::SampleEditBounds bounds = SelectedSlotBounds();
        if (bounds.totalLength <= 0) return;
        const int next = std::clamp(sample, 0, std::max(0, bounds.end - 1));
        if (next == bounds.start) return;
        config.sampleStartSmpl = next;
        if (config.sampleEndSmpl <= next) config.sampleEndSmpl = std::min(bounds.totalLength, next + 1);
        changed = true;
    }
    if (!changed) return;
    slot.sampleStartSmpl = config.sampleStartSmpl;
    slot.sampleEndSmpl = config.sampleEndSmpl;
    if (multiTrimGestureOpen_ && multiTrimAnchorLength_ > 0) {
        const int deltaRatio = (int)std::lround(
            ((double)(config.sampleStartSmpl - multiTrimAnchorSample_) / (double)multiTrimAnchorLength_) *
            (double)OXO_DRUMS_TRIM_RATIO_SCALE);
        EditSelectedPadsParam(OxoDrumsPadParamTrimStartRatio, OxoDrumsPadParamRelativeFromGesture, deltaRatio);
        ReportParameterEdits(/*silent*/ true);
        RefreshSlotSection();
        RefreshWaveform();
        return;
    }
    ApplySampleConfigToEngine();
    RefreshSlotSection();
    RefreshWaveform();
}

void OxoDrumsEditorViewWin::SetSelectedSlotEndSample(int sample) {
    oxo::sampler::SamplePresetSlotDoc &slot = selectedSlot();
    oxo::sampler::SlotConfig config = TrimConfigForDoc(slot);
    const int cycle = oxo::sampler::SingleCycleFrames(config.sampleSingleCycleSmpl, config.sampleLengthSmpl);
    const int lock = oxo::sampler::LockedTrimLength(config);
    bool changed = false;
    if (cycle > 0) {
        changed = oxo::sampler::SetSlotTrimToWave(config, (int)std::lround((double)(sample - cycle) / (double)cycle));
    } else if (lock > 0) {
        changed = oxo::sampler::SetSlotLockedTrimStart(config, sample - lock);
    } else {
        const oxo::sampler::SampleEditBounds bounds = SelectedSlotBounds();
        if (bounds.totalLength <= 0) return;
        const int next = std::clamp(sample, std::min(bounds.totalLength, bounds.start + 1), bounds.totalLength);
        if (next == bounds.end) return;
        config.sampleEndSmpl = next;
        if (config.sampleStartSmpl >= next) config.sampleStartSmpl = std::max(0, next - 1);
        changed = true;
    }
    if (!changed) return;
    slot.sampleStartSmpl = config.sampleStartSmpl;
    slot.sampleEndSmpl = config.sampleEndSmpl;
    if (multiTrimGestureOpen_ && multiTrimAnchorLength_ > 0) {
        const int deltaRatio = (int)std::lround(
            ((double)(config.sampleEndSmpl - multiTrimAnchorSample_) / (double)multiTrimAnchorLength_) *
            (double)OXO_DRUMS_TRIM_RATIO_SCALE);
        EditSelectedPadsParam(OxoDrumsPadParamTrimEndRatio, OxoDrumsPadParamRelativeFromGesture, deltaRatio);
        ReportParameterEdits(/*silent*/ true);
        RefreshSlotSection();
        RefreshWaveform();
        return;
    }
    ApplySampleConfigToEngine();
    RefreshSlotSection();
    RefreshWaveform();
}

void OxoDrumsEditorViewWin::SetSelectedSlotGainDb(int db) {
    const int next = std::clamp(db, -12, 12);
    if (selectedSlot().sampleGainDb == next) return;
    selectedSlot().sampleGainDb = next;
    ApplySampleConfigToEngine();
    RefreshSlotSection();
    RefreshWaveform();
}

void OxoDrumsEditorViewWin::SetSelectedSlotDisplayFileName(const std::string &name) {
    const std::string next = oxo::sampler::NormalizedDisplayFileName(name);
    // The name belongs to the layer the panel shows.
    const int layer = VisibleSampleLayer();
    std::string &field = layer <= 0 ? selectedSlot().displayFileName
                                    : selectedSlot().sampleLayers[(std::size_t)layer - 1].displayFileName;
    if (field == next) return;
    field = next;
    ApplySampleConfigToEngine();
    RefreshSlotSection();
    RefreshWaveform();
}

// The LOAD dialog's audition: the engine's RAW preview (no synth settings,
// the file as it sits) over the trim, at the slot's GAIN.
void OxoDrumsEditorViewWin::BeginWaveformAudition() {
    const oxo::sampler::SampleEditBounds bounds = SelectedSlotBounds();
    if (bounds.totalLength <= 0) return;
    if (hooks_.auditionStart != nullptr) {
        hooks_.auditionStart(hooks_.engine, selectedSlot_, bounds.start, bounds.end,
                            selectedSlot().sampleGainDb, 0);
    }
    waveformAuditionPlaying_ = true;
    if (hooks_.setAuditionMonitorKnob != nullptr) {
        hooks_.setAuditionMonitorKnob(hooks_.engine, auditionMonitorLevel_);
    }
}

void OxoDrumsEditorViewWin::EndWaveformAudition() {
    if (!waveformAuditionPlaying_) return;
    waveformAuditionPlaying_ = false;
    if (hooks_.auditionStop != nullptr) hooks_.auditionStop(hooks_.engine);
}

void OxoDrumsEditorViewWin::SetAuditionMonitorLevel(int level) {
    const int next = std::clamp(level, 0, 100);
    if (auditionMonitorLevel_ == next) return;
    auditionMonitorLevel_ = next;
    if (hooks_.setAuditionMonitorKnob != nullptr) {
        hooks_.setAuditionMonitorKnob(hooks_.engine, next);
    }
}

// ---- Audio editor (EDIT) -------------------------------------------------------

// mac `openAudioEditor`: opens on the slot's audio; the TRIM markers become
// the initial selection when they do not span the whole file (Trim in the
// editor = the old TRIM button), the cursor sits at the trim start.
void OxoDrumsEditorViewWin::OpenAudioEditor() {
    EndWaveformAudition();
    StopAudioEditorPreview();
    if (audioEditorView_ == nullptr) return;
    // The VISIBLE round-robin layer is what the editor edits.
    auto decoded = oxo::sampler::SampleWaveCodec::Decode(VisibleLayerData());
    if (!decoded || decoded->samples.empty()) return;
    const oxo::sampler::SampleEditBounds bounds = SelectedSlotBounds();
    const bool wholeFile = bounds.start == 0 && bounds.end == bounds.totalLength;
    std::optional<winui::FrameRange> selection;
    if (!wholeFile) selection = winui::FrameRange{bounds.start, bounds.end};
    audioEditor_.load(winui::AudioEditorBuffer(std::move(decoded->samples), decoded->channels, decoded->sampleRate),
                      selection, bounds.start);
    audioEditorSourceID_ = VisibleLayerSampleID();
    audioEditor_.onAudioChanged = [this](const winui::AudioEditorBuffer &buffer,
                                         const winui::AudioEditorLengthChange &change) {
        ApplyAudioEditorBuffer(buffer, change);
    };
    audioEditor_.onClose = [this]() { CloseAudioEditor(); };
    audioEditor_.onDragExport = [this](winui::FrameRange range) { return AudioEditorDragExportFor(range); };
    audioEditor_.midiCaptureEnabled = audioEditorMidiCaptureEnabled_;
    audioEditor_.onMidiCaptureChanged = [this](bool enabled) { SetAudioEditorMidiCaptureEnabled(enabled); };
    audioEditor_.loopEnabled = audioEditorLoopEnabled_;
    audioEditor_.onLoopChanged = [this](bool enabled) { SetAudioEditorLoopEnabled(enabled); };
    audioEditor_.onPreviewChanged = [this](bool playing) { SetAudioEditorPreview(playing); };
    audioEditor_.onSpectralPreview = [this](const winui::AudioEditorBuffer *buffer) { PreviewAudioEditorBuffer(buffer); };
    audioEditor_.onSpectralSettingsChanged = [this]() { SaveAudioEditorSettings(); };
    audioEditor_.onMonoSourceChanged = [this]() { SaveAudioEditorSettings(); };
    {
        const storage::Preferences preferences = storage::LoadPreferences();
        audioEditor_.spectralBrush = preferences.audioEditorSpectralAccentuate ? winui::spectral::Brush::kAccentuate
                                                                               : winui::spectral::Brush::kAttenuate;
        const auto size = [](int v) { return std::clamp(v, winui::AudioEditorModel::kSpectralSizeMin, winui::AudioEditorModel::kSpectralSizeMax); };
        audioEditor_.spectralSize = size(preferences.audioEditorSpectralSize);
        audioEditor_.spectralIntensityPercent = std::clamp(preferences.audioEditorSpectralIntensity, 0, 100);
        audioEditor_.monoSource = winui::aeops::MonoSource::kMix;
        for (const auto source : {winui::aeops::MonoSource::kLeft, winui::aeops::MonoSource::kRight}) {
            if (preferences.audioEditorMonoSource == winui::aeops::MonoSourceKey(source)) audioEditor_.monoSource = source;
        }
    }
    audioEditorPreviewed_ = false;
    audioEditorView_->show();
}

void OxoDrumsEditorViewWin::SaveAudioEditorSettings() {
    storage::Preferences preferences = storage::LoadPreferences();
    preferences.audioEditorSpectralAccentuate = audioEditor_.spectralBrush == winui::spectral::Brush::kAccentuate;
    preferences.audioEditorSpectralSize = audioEditor_.spectralSize;
    preferences.audioEditorSpectralIntensity = audioEditor_.spectralIntensityPercent;
    preferences.audioEditorMonoSource = winui::aeops::MonoSourceKey(audioEditor_.monoSource);
    storage::SavePreferences(preferences);
}

void OxoDrumsEditorViewWin::PreviewAudioEditorBuffer(const winui::AudioEditorBuffer *buffer) {
    const winui::AudioEditorBuffer &audio = buffer != nullptr ? *buffer : audioEditor_.buffer();
    if (audio.empty()) return;
    bool written = false;
    {
        HistoryPause pause(*this);
        EditSlotLayer(selectedSlot(), VisibleSampleLayer(), [&](oxo::sampler::SamplePresetSlotDoc &slot) {
            if (slot.sampleLengthSmpl != audio.frameCount()) return;
            slot.sampleData = oxo::sampler::SampleWaveCodec::WavData(audio.samples, audio.sampleRate, audio.channels);
            slot.sampleID = storage::NewSampleID();
            audioEditorSourceID_ = slot.sampleID;
            written = true;
        });
        if (written) {
            presetSizeSignature_.clear();
            LoadSlotSampleIntoEngine(selectedSlot_, /*inPlace*/ true);
            ApplySampleConfigToEngine();
        }
    }
    audioEditorPreviewed_ = written && buffer != nullptr;
}

void OxoDrumsEditorViewWin::CloseAudioEditor() {
    StopAudioEditorPreview();
    audioEditorSourceID_.clear();
    if (audioEditorView_ != nullptr) audioEditorView_->hide();
}

// mac `applyAudioEditorBuffer`: every edit (and the editor's own undo / redo)
// is one undoable slot edit, like TRIM / MONO were. Same length (gain, fades,
// silence, mono): the trim and play points stay. New length (cut / paste /
// trim): TRIM START / END follow their material through the editor's frame
// map (one marker's material gone -> the cut, or the nearest end of the new
// file; the WHOLE trim gone -> whole file); a whole-file trim stays whole; an
// unknown map (the editor's undo / redo) clamps. Fine offsets reset; a cycle /
// length lock the file can no longer hold drops to OFF.
void OxoDrumsEditorViewWin::ApplyAudioEditorBuffer(const winui::AudioEditorBuffer &buffer,
                                                    const winui::AudioEditorLengthChange &change) {
    if (buffer.empty()) return;
    const int newFrames = buffer.frameCount();
    bool lengthChanged = false;
    // On the VISIBLE round-robin layer, as the panel showed it (EditSlotLayer).
    EditSlotLayer(selectedSlot(), VisibleSampleLayer(), [&](oxo::sampler::SamplePresetSlotDoc &slot) {
    const int oldFrames = slot.sampleLengthSmpl;
    lengthChanged = newFrames != oldFrames;
    const bool wholeTrim = slot.sampleStartSmpl <= 0 && slot.sampleEndSmpl >= oldFrames;
    slot.sampleData = oxo::sampler::SampleWaveCodec::WavData(buffer.samples, buffer.sampleRate, buffer.channels);
    // A new id is what tells every audio consumer (the kernel loader, the
    // display decode cache, the undo audio sharing) that the bytes changed;
    // the editor itself is the source of this one, so it is NOT reloaded.
    slot.sampleID = storage::NewSampleID();
    audioEditorSourceID_ = slot.sampleID;
    slot.sampleLengthSmpl = newFrames;
    if (newFrames != oldFrames) {
        if (wholeTrim) {
            slot.sampleStartSmpl = 0;
            slot.sampleEndSmpl = newFrames;
        } else {
            const int start = change.map(slot.sampleStartSmpl, newFrames);
            const int end = change.map(slot.sampleEndSmpl, newFrames);
            // Both markers on the same side (the whole trim was cut away or
            // trimmed off): nothing of it is left to point at, so the trim
            // becomes the whole new file — a one-frame sliver at the edge was
            // invisible and useless.
            if (end <= start) {
                slot.sampleStartSmpl = 0;
                slot.sampleEndSmpl = newFrames;
            } else {
                slot.sampleStartSmpl = std::clamp(start, 0, std::max(newFrames - 1, 0));
                slot.sampleEndSmpl = std::clamp(end, slot.sampleStartSmpl + 1, newFrames);
            }
        }
        slot.sampleStartOffsetSmpl = 0;
        slot.sampleEndOffsetSmpl = 0;
        slot.sampleLoopOffsetSmpl = 0;
        if (oxo::sampler::SingleCycleFrames(slot.sampleSingleCycleSmpl, newFrames) > newFrames ||
            oxo::sampler::SingleCycleFreeLockLength(slot.sampleSingleCycleSmpl) > newFrames) {
            slot.sampleSingleCycleSmpl = 0;
        }
    }
    });
    // Play keeps running over a same-length edit (heard live); a new length
    // leaves its range stale.
    if (lengthChanged) StopAudioEditorPreview();
    presetSizeSignature_.clear();
    LoadSlotSampleIntoEngine(selectedSlot_, /*inPlace*/ true);
    // A previewed spectral stroke: its own step (the timeline's current entry
    // is still the state before the stroke), never coalesced into the last.
    if (audioEditorPreviewed_) lastHistoryCommitMs_ = 0.0;
    audioEditorPreviewed_ = false;
    ApplySampleConfigToEngine();
    RefreshSlotSection();
    RefreshWaveform();
}

// mac `trimSelectedSlotToBounds` (TRIM on the wave row): the visible layer cut
// to its START / END markers, one undoable slot edit, no confirm. START / END /
// LOOP permille are kept (proportions of the usable portion), the fine offsets
// reset; markers already on the whole file = nothing to do.
void OxoDrumsEditorViewWin::TrimSelectedSlotToBounds() {
    EndWaveformAudition();
    const oxo::sampler::SampleEditBounds bounds = SelectedSlotBounds();
    if (bounds.totalLength <= 0 || (bounds.start <= 0 && bounds.end >= bounds.totalLength)) return;
    auto decoded = oxo::sampler::SampleWaveCodec::Decode(VisibleLayerData());
    if (!decoded || decoded->samples.empty()) return;
    // Bounds are FRAMES; the buffer is interleaved (frames * channels).
    const int channels = std::max(decoded->channels, 1);
    const int total = (int)(decoded->samples.size() / (std::size_t)channels);
    const int start = std::clamp(bounds.start, 0, std::max(total - 1, 0));
    const int end = std::clamp(bounds.end, std::min(start + 1, total), total);
    if (end <= start) return;
    std::vector<float> trimmed(decoded->samples.begin() + (std::ptrdiff_t)start * channels,
                               decoded->samples.begin() + (std::ptrdiff_t)end * channels);
    const int frames = end - start;
    EditSlotLayer(selectedSlot(), VisibleSampleLayer(), [&](oxo::sampler::SamplePresetSlotDoc &slot) {
        slot.sampleData = oxo::sampler::SampleWaveCodec::WavData(trimmed, decoded->sampleRate, channels);
        slot.sampleID = storage::NewSampleID();
        slot.sampleLengthSmpl = frames;
        slot.sampleStartSmpl = 0;
        slot.sampleEndSmpl = frames;
        slot.sampleStartOffsetSmpl = 0;
        slot.sampleEndOffsetSmpl = 0;
        slot.sampleLoopOffsetSmpl = 0;
        if (oxo::sampler::SingleCycleFrames(slot.sampleSingleCycleSmpl, frames) > frames ||
            oxo::sampler::SingleCycleFreeLockLength(slot.sampleSingleCycleSmpl) > frames) {
            slot.sampleSingleCycleSmpl = 0;
        }
    });
    presetSizeSignature_.clear();
    LoadSlotSampleIntoEngine(selectedSlot_, /*inPlace*/ false);
    lastHistoryCommitMs_ = 0.0; // its own undo step
    ApplySampleConfigToEngine();
    RefreshSlotSection();
    RefreshWaveform();
    SyncAudioEditorToSlot();
}

// The mac re-runs `openAudioEditor` when the presented editor's slot gets new
// audio (a drop, LOAD, the panel's undo, a host restore): same here, keyed on
// the sample id the editor was loaded from.
void OxoDrumsEditorViewWin::SyncAudioEditorToSlot() {
    if (audioEditorView_ == nullptr || !audioEditorView_->isOpen()) return;
    if (VisibleLayerData().empty()) {
        CloseAudioEditor();
        return;
    }
    if (VisibleLayerSampleID() != audioEditorSourceID_) OpenAudioEditor();
}

// ---- EQ ----------------------------------------------------------------------------

void OxoDrumsEditorViewWin::OpenEq() {
    if (eqView_ == nullptr) return;
    CloseTrackEq(); // one analyzer
    CloseDelayEq();
    const auto &slot = selectedSlot();
    eq_.load(winui::EqSettings::FromDoc(slot.eqOn, slot.eqBands, slot.eqGainDeciDb, slot.eqLfoSpeed, slot.eqLfoDepth,
                                        slot.eqLowCutOn, slot.eqLowCutFreqDeciHz));
    eq_.onSettingsChanged = [this](const winui::EqSettings &settings) { ApplyEqSettings(settings); };
    eq_.onAnalyzerChanged = [this](bool inOn, bool outOn) { SetEqAnalyzerPreferences(inOn, outOn); };
    eq_.onClose = [this]() { CloseEqIfOpen(); };
    eq_.onCopy = [](const std::string &bytes) { return storage::WriteFileAtomic(storage::EqClipboardPath(), bytes); };
    eq_.onPaste = []() {
        std::string bytes;
        return storage::ReadFile(storage::EqClipboardPath(), bytes) ? bytes : std::string();
    };
    eq_.clipboardHasContent = []() { return storage::FileExists(storage::EqClipboardPath()); };
    if (hooks_.hostSampleRate != nullptr) eq_.sampleRate = hooks_.hostSampleRate(hooks_.engine);
    eqView_->show();
}

bool OxoDrumsEditorViewWin::CloseEqIfOpen() {
    if (eqView_ == nullptr || !eqView_->isOpen()) return false;
    eqView_->hide();
    return true;
}

// EQ -> document: one undoable slot edit per gesture (the model coalesces a
// drag; the timeline's 0.6 s window does the rest).
void OxoDrumsEditorViewWin::ApplyEqSettings(const winui::EqSettings &settings) {
    auto &slot = selectedSlot();
    bool on = slot.eqOn;
    int gainDeciDb = slot.eqGainDeciDb;
    int lfoSpeed = slot.eqLfoSpeed, lfoDepth = slot.eqLfoDepth;
    bool lowCutOn = slot.eqLowCutOn;
    int lowCutFreqDeciHz = slot.eqLowCutFreqDeciHz;
    oxo::sampler::EqBandConfig bands[oxo::sampler::kEqBandCount];
    for (int b = 0; b < oxo::sampler::kEqBandCount; ++b) bands[b] = slot.eqBands[b];
    settings.ToDoc(on, bands, gainDeciDb, lfoSpeed, lfoDepth, lowCutOn, lowCutFreqDeciHz);
    bool changed = on != slot.eqOn || gainDeciDb != slot.eqGainDeciDb ||
                   lfoSpeed != slot.eqLfoSpeed || lfoDepth != slot.eqLfoDepth ||
                   lowCutOn != slot.eqLowCutOn || lowCutFreqDeciHz != slot.eqLowCutFreqDeciHz;
    for (int b = 0; b < oxo::sampler::kEqBandCount && !changed; ++b) changed = bands[b] != slot.eqBands[b];
    if (!changed) return;
    slot.eqOn = on;
    slot.eqGainDeciDb = gainDeciDb;
    slot.eqLfoSpeed = lfoSpeed;
    slot.eqLfoDepth = lfoDepth;
    slot.eqLowCutOn = lowCutOn;
    slot.eqLowCutFreqDeciHz = lowCutFreqDeciHz;
    for (int b = 0; b < oxo::sampler::kEqBandCount; ++b) slot.eqBands[b] = bands[b];
    ApplySampleConfigToEngine();
    if (eqChip_ != nullptr) eqChip_->setActive(slot.eqOn);
    if (eqView_ != nullptr) eqView_->refresh();
}

// Document -> EQ (the panel's undo, a preset load, a host restore): follow
// without a history entry.
void OxoDrumsEditorViewWin::SyncEqToSlot() {
    if (eqView_ == nullptr || !eqView_->isOpen()) return;
    const auto &slot = selectedSlot();
    eq_.sync(winui::EqSettings::FromDoc(slot.eqOn, slot.eqBands, slot.eqGainDeciDb, slot.eqLfoSpeed, slot.eqLfoDepth,
                                        slot.eqLowCutOn, slot.eqLowCutFreqDeciHz));
    eqView_->refresh();
}

void OxoDrumsEditorViewWin::PollEqAnalyzer() {
    // The tap follows the mixer's open TRACK EQ (flag 1) or DELAY EQ (flag
    // 2), else the selected pad (re-stated on change, and once after the
    // editor opens).
    const int count = drumsmodel::kEngineCount;
    const int track = drums_.trackEqEngine >= 0 ? drums_.trackEqEngine
                      : drums_.delayEqEngine >= 0 ? count + drums_.delayEqEngine : -1;
    if (track != lastEqAnalyzerTrack_ && hooks_.patternEdit != nullptr) {
        lastEqAnalyzerTrack_ = track;
        hooks_.patternEdit(hooks_.engine, std::max(track, 0) % count, OxoDrumsPatternSetEqAnalyzerTrack,
                           track < 0 ? 0 : track >= count ? 2 : 1, 0, 0, 0, 0);
    }
    if (eqView_ != nullptr && eqView_->isOpen()) FeedEqAnalyzer(eq_, *eqView_);
    if (trackEqView_ != nullptr && trackEqView_->isOpen()) FeedEqAnalyzer(trackEq_, *trackEqView_);
    if (delayEqView_ != nullptr && delayEqView_->isOpen()) FeedEqAnalyzer(delayEq_, *delayEqView_);
}

void OxoDrumsEditorViewWin::FeedEqAnalyzer(winui::EqModel &model, winui::EqView &view) {
    // The EQ LFO's position while it runs: the curve moves with the sound.
    const double lfoOctaves = model.settings().lfoDepth > 0 && hooks_.eqLfoOctaves != nullptr
                                  ? (double)hooks_.eqLfoOctaves(hooks_.engine) : 0.0;
    if (lfoOctaves != model.lfoOctaves) {
        model.lfoOctaves = lfoOctaves;
        view.refresh();
    }
    if (!(model.analyzerIn() || model.analyzerOut()) || hooks_.readAnalyzer == nullptr) return;
    const int count = winui::EqAnalyzer::kFftSize;
    if ((int)eqAnalyzerScratch_.size() != count) eqAnalyzerScratch_.assign((std::size_t)count, 0.0f);
    bool pushed = false;
    for (int point = 0; point < 2; ++point) {
        const bool wanted = point == 0 ? model.analyzerIn() : model.analyzerOut();
        if (!wanted) continue;
        const std::int32_t written = hooks_.readAnalyzer(hooks_.engine, point, eqAnalyzerScratch_.data(), count);
        if (written != count) continue;
        model.analyzer().Push(point == 0 ? winui::EqAnalyzer::kInput : winui::EqAnalyzer::kOutput,
                              eqAnalyzerScratch_.data(), count);
        pushed = true;
    }
    if (pushed) view.refresh();
}

// Analyzer In / Out are user preferences (all instances).
void OxoDrumsEditorViewWin::SetEqAnalyzerPreferences(bool inOn, bool outOn) {
    storage::Preferences preferences = storage::LoadPreferences();
    preferences.eqAnalyzerIn = inOn;
    preferences.eqAnalyzerOut = outOn;
    storage::SavePreferences(preferences);
    if (eqView_ != nullptr) eqView_->refresh();
}

// The range the engine should play, (0, 0) = capture off, + loop (also with
// capture off: the Play preview follows it); two atomic writes on change only.
void OxoDrumsEditorViewWin::PollEditorMidiCapture() {
    EditorMidiCaptureRange range{0, 0, false};
    if (audioEditorView_ != nullptr && audioEditorView_->isOpen()) {
        range.loop = audioEditorLoopEnabled_;
        if (audioEditorMidiCaptureEnabled_) {
            if (const std::optional<winui::FrameRange> active = audioEditor_.activeRange()) {
                range = EditorMidiCaptureRange{active->lower, active->upper, audioEditorLoopEnabled_};
            }
        }
    }
    if (range == lastPushedEditorMidiCaptureRange_) return;
    lastPushedEditorMidiCaptureRange_ = range;
    if (hooks_.setEditorMidiCaptureRange != nullptr) {
        hooks_.setEditorMidiCaptureRange(hooks_.engine, range.start, range.end, range.loop ? 1 : 0);
    }
}

// User preferences (all instances), mirrored into the model when it differs.
void OxoDrumsEditorViewWin::SetAudioEditorMidiCaptureEnabled(bool enabled) {
    if (audioEditorMidiCaptureEnabled_ == enabled) return;
    audioEditorMidiCaptureEnabled_ = enabled;
    storage::Preferences preferences = storage::LoadPreferences();
    preferences.audioEditorMidiCapture = enabled;
    storage::SavePreferences(preferences);
    if (audioEditor_.midiCaptureEnabled != enabled) audioEditor_.midiCaptureEnabled = enabled;
    if (audioEditorView_ != nullptr) audioEditorView_->refresh();
}

void OxoDrumsEditorViewWin::SetAudioEditorLoopEnabled(bool enabled) {
    if (audioEditorLoopEnabled_ == enabled) return;
    audioEditorLoopEnabled_ = enabled;
    storage::Preferences preferences = storage::LoadPreferences();
    preferences.audioEditorLoop = enabled;
    storage::SavePreferences(preferences);
    if (audioEditor_.loopEnabled != enabled) audioEditor_.loopEnabled = enabled;
    if (audioEditorView_ != nullptr) audioEditorView_->refresh();
}

// mac `setAudioEditorPreview`: `activeRange` (the selection, else the whole
// file) RAW — none of the pad's synth settings — once to its end, or forever
// while Loop is ON (the engine follows the toggle live). Again = stop.
void OxoDrumsEditorViewWin::SetAudioEditorPreview(bool playing) {
    const std::optional<winui::FrameRange> active = audioEditor_.activeRange();
    if (!playing || audioEditorView_ == nullptr || !audioEditorView_->isOpen() || !active) {
        StopAudioEditorPreview();
        return;
    }
    EndWaveformAudition();
    audioEditorPreviewSeenActive_ = false;
    audioEditorPreviewIdleTicks_ = 0;
    audioEditor_.previewPlaying = true;
    if (hooks_.auditionStart != nullptr) {
        hooks_.auditionStart(hooks_.engine, selectedSlot_, active->lower, active->upper, 0, 1);
    }
    audioEditorView_->refresh();
}

void OxoDrumsEditorViewWin::StopAudioEditorPreview() {
    if (!audioEditor_.previewPlaying) return;
    audioEditor_.previewPlaying = false;
    if (hooks_.auditionStop != nullptr) hooks_.auditionStop(hooks_.engine);
    if (audioEditorView_ != nullptr) audioEditorView_->refresh();
}

// 30 Hz: the button goes dark once the engine's audition ran out (or was
// replaced and ended). The ticks before the render thread took the request
// read silent too: a short grace covers them.
void OxoDrumsEditorViewWin::TrackAudioEditorPreview(float audition) {
    if (!audioEditor_.previewPlaying) return;
    if (audition >= 0.0f) {
        audioEditorPreviewSeenActive_ = true;
        return;
    }
    if (audioEditorPreviewSeenActive_ || ++audioEditorPreviewIdleTicks_ > 15) {
        audioEditor_.previewPlaying = false;
        if (audioEditorView_ != nullptr) audioEditorView_->refresh();
    }
}

// SAVE SELECTION AS...: the marked span as a plain WAV. The mac hands it to
// the iOS document picker; here the OS save dialog is the same gesture.
// GAIN baked in (BakedExportWav), like the panel SAVE.
void OxoDrumsEditorViewWin::RunSaveSelectionDialog() {
    EndWaveformAudition();
    if (frame == nullptr) return;
    const oxo::sampler::SampleEditBounds bounds = SelectedSlotBounds();
    if (bounds.totalLength <= 0) return;
    auto decoded = oxo::sampler::SampleWaveCodec::Decode(VisibleLayerData());
    if (!decoded) {
        ShowAlert("Save selection", "Could not read the selected sample.");
        return;
    }
    const int channels = std::max(decoded->channels, 1);
    const std::vector<float> slice = SliceFrames(decoded->samples, channels, bounds.start, bounds.end);
    if (slice.empty()) return;
    // Seeded with the slot's name like the panel SAVE: a better starting point
    // than a generated one.
    std::string name = SelectedSlotCosmeticFileName();
    if (name.empty()) name = "sample";
    std::vector<std::uint8_t> wav =
        BakedExportWav(slice, decoded->sampleRate, channels, selectedSlot().sampleGainDb);
    RunFileDialog(FileDialogMode::kSaveFile, "Save selection as WAV", {}, name + ".wav",
                  {{"WAV audio", "wav"}},
                  [wav = std::move(wav)](const std::filesystem::path &path) {
                      storage::WriteFileAtomic(path, std::string(wav.begin(), wav.end()));
                  });
}

// Audio editor drag handle (mac `exportAudioEditorRangeForDrag`): the
// EDITOR's buffer and selection (else its whole buffer), RAW — the slot GAIN
// is NOT baked in, the editor shows the pre-GAIN wave and has its own Gain
// op. Encoded in memory; the editor view writes it into `Dragged Samples`
// (never swept by us: hosts reference the dropped file in place). File name
// = the slot's display name (display || source || "sample").
std::optional<winui::AudioEditorDragExport> OxoDrumsEditorViewWin::AudioEditorDragExportFor(winui::FrameRange range) {
    const winui::AudioEditorBuffer &buffer = audioEditor_.buffer();
    const std::optional<winui::FrameRange> frames = buffer.clampedRange(range);
    if (!frames) return std::nullopt;
    const std::vector<float> slice = SliceFrames(buffer.samples, buffer.channels, frames->lower, frames->upper);
    if (slice.empty()) return std::nullopt;
    std::string name = SelectedSlotCosmeticFileName();
    if (name.empty()) name = "sample";
    return winui::AudioEditorDragExport{name + ".wav",
                                        oxo::sampler::SampleWaveCodec::WavData(slice, buffer.sampleRate, buffer.channels),
                                        storage::DraggedSamplesRoot()};
}

// ---- Document files --------------------------------------------------------
//
// The library is the mac's own tree under the platform's app-data root
// (%APPDATA%\Oxo Music\Oxo Drums\PresetStorage\{Presets,Kits,Pads}), the
// Browser's user places; a save lands in the matching section. Names are
// percent-encoded like the mac's, which is what lets a preset exported there
// read correctly here.

void OxoDrumsEditorViewWin::RunSaveDialog() {
    OpenSaveDialog(storage::DocumentKind::kPreset, samplePreset_.presetName);
}

void OxoDrumsEditorViewWin::RunLoadDialog() {
    const std::filesystem::path library = storage::PresetsRoot();
    const std::string initial = storage::EnsureDirectory(library) ? storage::GenericPath(library) : std::string();
    RunFileDialog(FileDialogMode::kOpenFile, "Load Oxo Drums document", initial, {},
                  {{"Oxo Drums Preset", "oxd"},
                   {"Oxo Drums Track", "oxdtrack"},
                   {"Oxo Drums Kit", "oxdkit"},
                   {"Oxo Drums Pad", "oxdpad"},
                   {"Oxo Simple Preset", "oxs"}},
                  [this](const std::filesystem::path &path) { LoadDocumentFromFile(path); });
}

// ONE load path for every source: a Drums document (preset / kit / pad /
// .oxs) or a Geist file; anything else is refused with an alert.
bool OxoDrumsEditorViewWin::LoadDocumentFromFile(const std::filesystem::path &path) {
    if (storage::IsGeistFile(path)) {
        ImportGeistFile(path);
        return true;
    }
    return LoadDrumsDocumentFile(path);
}

void OxoDrumsEditorViewWin::ReportMissingSamples(int count) {
    if (count <= 0) return;
    const std::string files = count == 1 ? "1 sample file" : std::to_string(count) + " sample files";
    ShowAlert("Missing samples",
              files + " referenced by this pad could not be found. The pad was loaded without them.");
}

// ---- Export / import -------------------------------------------------------
//
// mac `openExportImportSubmenu` and the export/import half of SampleStore:
// the current document out as one `.oxd` (its samples referenced under
// `$LIBRARY` / consolidated beside it), the whole PRESETS library out as a
// tree, one file in, a whole tree in. Batch runs are BEST-EFFORT: every
// per-item failure is counted and reported at the end.

void OxoDrumsEditorViewWin::OpenExportImportSubmenu() {
    if (dropdown_ == nullptr) return;
    browserTrackSubmenu_.clear(); // the Browser's track submenu is not the one open
    uiSizeSubmenuOpen_ = false;
    std::vector<winui::DropdownList::Item> items;
    exportImportActions_.clear();
    const auto add = [&](const std::string &label, ExportImportAction action) {
        items.push_back({label, false, true, /*separator*/ false});
        exportImportActions_.push_back(action);
    };
    add("Export current preset", ExportImportAction::kExportCurrent);
    add("Export all presets", ExportImportAction::kExportAll);
    items.push_back({"", false, false, /*separator*/ true});
    exportImportActions_.push_back(ExportImportAction::kNone);
    add("Import one preset", ExportImportAction::kImportOne);
    add("Import all presets", ExportImportAction::kImportAll);
    // A SECOND panel beside the still-open menu (mac `dropdownSubmenu`), at the
    // mac submenu's own width.
    dropdown_->showSubmenu(exportImportMenuIndex_, std::move(items), 220.0);
}

void OxoDrumsEditorViewWin::OnExportImportSubmenuSelection(int index) {
    if (index < 0 || (std::size_t)index >= exportImportActions_.size()) return;
    switch (exportImportActions_[(std::size_t)index]) {
        case ExportImportAction::kExportCurrent: RunExportCurrentPresetDialog(); return;
        case ExportImportAction::kExportAll: RunExportAllPresetsDialog(); return;
        case ExportImportAction::kImportOne: RunImportOnePresetDialog(); return;
        case ExportImportAction::kImportAll: RunImportAllPresetsDialog(); return;
        case ExportImportAction::kNone: return;
    }
}

// The CURRENT document, unsaved edits included (so it does not have to be a
// library preset), its samples copied into "<name>.samples" beside the file
// so the export travels (the document keeps its own refs).
void OxoDrumsEditorViewWin::RunExportCurrentPresetDialog() {
    const std::string name =
        samplePreset_.presetName.empty() ? std::string("preset") : samplePreset_.presetName;
    RunFileDialog(FileDialogMode::kSaveFile, "Export current preset", {}, storage::PresetFileName(name),
                  {{"Oxo Drums Preset", "oxd"}},
                  [this](const std::filesystem::path &path) {
                      PushPresetBlobNow();
                      const std::string folder = storage::GenericPath(path.parent_path());
                      const std::string exportName = storage::DecodeFileStem(storage::GenericPath(path.stem()));
                      const std::optional<std::vector<std::uint8_t>> bytes =
                          ExportPresetBytes(nullptr, nullptr, folder.c_str(), exportName.c_str());
                      if (!bytes || !storage::WriteFileAtomic(path, std::string(bytes->begin(), bytes->end()))) {
                          ShowAlert("Export preset", "Could not save the file.");
                      }
                  });
}

void OxoDrumsEditorViewWin::RunExportAllPresetsDialog() {
    RunFileDialog(FileDialogMode::kSelectDirectory, "Export all presets", {}, {}, {},
                  [this](const std::filesystem::path &path) {
                      std::string error;
                      const ExportSummary summary = ExportAllPresetsTo(path, error);
                      ShowAlert("Export presets",
                                error.empty() ? ExportSuccessMessage(summary)
                                              : "Could not export presets. " + error);
                  });
}

void OxoDrumsEditorViewWin::RunImportOnePresetDialog() {
    RunFileDialog(FileDialogMode::kOpenFile, "Import one preset", {}, {}, {{"Oxo Drums Preset", "oxd"}},
                  [this](const std::filesystem::path &path) {
                      std::vector<std::string> existingNames = PresetNamesIn(std::string());
                      ImportOneOutcome outcome;
                      std::string error;
                      if (!ImportPresetFile(path, std::string(), existingNames,
                                            /*reportErrors*/ true, outcome, error)) {
                          ShowAlert("Import preset", "Could not import preset. " + error);
                      } else {
                          // An immediate take-over action, like the mac: once the file is
                          // in the library, load it so the user hears it at once.
                          const std::filesystem::path stored =
                              storage::PresetsRoot() / storage::PresetFileName(outcome.finalName);
                          const bool loaded = LoadDrumsDocumentFile(stored);
                          ShowAlert("Import preset", ImportOneSuccessMessage(outcome, loaded));
                          RebuildBrowserFiles();
                      }
                  });
}

// The mac asks for the destination FIRST (Home, or one new folder) and only
// then for the source folder. Same order here, with the prompt standing in for
// its two-option dialog: empty = Home.
void OxoDrumsEditorViewWin::RunImportAllPresetsDialog() {
    AskPrompt("Import all presets",
              "Destination folder (leave empty for Home, which mirrors the "
              "source's subfolders as library folders):",
              "Continue", std::string(),
              [this](const std::string &typed) {
                  std::string folder = typed;
                  for (char &c : folder) {
                      if (c == '/' || c == ':' || c == '\\') c = '-';
                  }
                  const auto notSpace = [](unsigned char c) { return std::isspace(c) == 0; };
                  folder.erase(folder.begin(),
                               std::find_if(folder.begin(), folder.end(), notSpace));
                  folder.erase(std::find_if(folder.rbegin(), folder.rend(), notSpace).base(),
                               folder.end());
                  if (!folder.empty() && folder.front() == '.') folder = "-" + folder.substr(1);
                  if (folder.size() > kPresetNameMaxLength) folder.resize(kPresetNameMaxLength);
                  const auto sameName = [&folder](const char *other) {
                      const std::string right(other);
                      return folder.size() == right.size() &&
                             std::equal(folder.begin(), folder.end(), right.begin(),
                                        [](unsigned char a, unsigned char b) {
                                            return std::tolower(a) == std::tolower(b);
                                        });
                  };
                  if (sameName("Home") || sameName("Factory")) {
                      ShowAlert("Import presets", "\"" + folder + "\" is a reserved name.");
                      return;
                  }
                  RunFileDialog(FileDialogMode::kSelectDirectory, "Import all presets", {}, {}, {},
                                [this, folder](const std::filesystem::path &path) {
                                    std::string error;
                                    const ImportSummary summary = ImportAllPresetsFrom(path, folder, error);
                                    ShowAlert("Import presets",
                                              error.empty() ? ImportAllSuccessMessage(summary)
                                                            : "Could not import presets. " + error);
                                    RebuildBrowserFiles();
                                });
              },
              /*requiresText*/ false);
}

namespace {
// The `.oxd` files of ONE library folder (no recursion), sorted by name.
std::vector<std::filesystem::path> ListPresetFiles(const std::filesystem::path &directory) {
    std::vector<std::filesystem::path> files;
    for (const storage::PresetEntry &entry : storage::ListDocuments(directory, storage::DocumentKind::kPreset)) {
        if (!entry.isDirectory) files.push_back(entry.path);
    }
    return files;
}

// A preset's consolidated folder ("<name>.samples") beside it, when present.
std::filesystem::path ConsolidatedFolderFor(const std::filesystem::path &file) {
    const std::string name = storage::DecodeFileStem(storage::GenericPath(file.stem()));
    return file.parent_path() / storage::PathFromUtf8(storage::ConsolidatedSamplesFolderName(name));
}

// The files under `folder` (0 when absent).
int CountFiles(const std::filesystem::path &folder) {
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) return 0;
    int count = 0;
    for (const auto &entry : std::filesystem::recursive_directory_iterator(folder, ec)) {
        if (entry.is_regular_file(ec)) ++count;
    }
    return count;
}
} // namespace

OxoDrumsEditorViewWin::ExportSummary OxoDrumsEditorViewWin::ExportAllPresetsTo(
        const std::filesystem::path &baseFolder, std::string &error) {
    ExportSummary summary;
    std::error_code code;
    if (baseFolder.empty() || !std::filesystem::exists(baseFolder, code)) {
        error = "Selected folder no longer exists.";
        return summary;
    }
    const std::filesystem::path destination = baseFolder / "Oxo Drums Presets";
    if (!storage::EnsureDirectory(destination)) {
        error = "Could not create the destination folder.";
        return summary;
    }
    const std::filesystem::path root = storage::PresetsRoot();
    ExportPresetsIn(root, destination, summary);
    // The library's own directory names ARE the encoded stems, so they are
    // mirrored verbatim: a re-import derives the original folder name.
    for (const std::filesystem::path &folder : storage::ListSubdirectories(root)) {
        const std::filesystem::path folderDestination = destination / folder.filename();
        if (!storage::EnsureDirectory(folderDestination)) {
            summary.failedCount += (int)ListPresetFiles(folder).size();
            continue;
        }
        ExportPresetsIn(folder, folderDestination, summary);
    }
    return summary;
}

// A library preset only REFERENCES its samples: each one goes out with them,
// copied into "<name>.samples" beside the exported file (the engine's
// exportPresetSize; the library file untouched).
void OxoDrumsEditorViewWin::ExportPresetsIn(const std::filesystem::path &libraryFolder,
                                             const std::filesystem::path &destination,
                                             ExportSummary &summary) {
    const std::string sourceFolder = storage::GenericPath(libraryFolder);
    const std::string exportFolder = storage::GenericPath(destination);
    for (const std::filesystem::path &file : ListPresetFiles(libraryFolder)) {
        std::string contents;
        if (!storage::ReadFile(file, contents)) {
            ++summary.failedCount;
            continue;
        }
        const std::vector<std::uint8_t> source(contents.begin(), contents.end());
        const std::string name = storage::DecodeFileStem(storage::GenericPath(file.stem()));
        const std::optional<std::vector<std::uint8_t>> bytes =
            ExportPresetBytes(&source, sourceFolder.c_str(), exportFolder.c_str(), name.c_str());
        if (bytes && storage::WriteFileAtomic(destination / file.filename(), std::string(bytes->begin(), bytes->end()))) {
            ++summary.exportedCount;
        } else {
            ++summary.failedCount;
        }
    }
}

// `destinationFolder` empty = the mac's Home behaviour (root files into Home,
// ONE level of source subfolders mirrored as library folders). Non-empty =
// everything into that one folder (the library is single-level, so a deeper
// source tree is FLATTENED into it).
OxoDrumsEditorViewWin::ImportSummary OxoDrumsEditorViewWin::ImportAllPresetsFrom(
        const std::filesystem::path &sourceFolder, const std::string &destinationFolder,
        std::string &error) {
    ImportSummary summary;
    std::error_code code;
    if (sourceFolder.empty() || !std::filesystem::exists(sourceFolder, code)) {
        error = "Selected folder no longer exists.";
        return summary;
    }
    int budget = storage::kMaxPresetCount - storage::CountDocuments(storage::PresetsRoot(), storage::DocumentKind::kPreset);
    if (!destinationFolder.empty()) {
        const std::string stem = storage::EncodeFileStem(destinationFolder);
        if (!storage::EnsureDirectory(storage::PresetsRoot() / stem)) {
            error = "Could not create the destination folder.";
            return summary;
        }
        ++summary.createdFolderCount;
        std::vector<std::filesystem::path> files;
        std::vector<std::filesystem::path> pending{sourceFolder};
        int depth = 0;
        while (!pending.empty() && depth < 64) {
            const std::filesystem::path folder = pending.back();
            pending.pop_back();
            const std::vector<std::filesystem::path> here = ListPresetFiles(folder);
            files.insert(files.end(), here.begin(), here.end());
            for (const std::filesystem::path &sub : storage::ListSubdirectories(folder)) pending.push_back(sub);
            ++depth;
        }
        std::vector<std::string> existing = PresetNamesIn(stem);
        ImportPresetFiles(files, stem, budget, existing, summary);
        return summary;
    }
    std::vector<std::string> existing = PresetNamesIn(std::string());
    ImportPresetFiles(ListPresetFiles(sourceFolder), std::string(), budget, existing, summary);
    for (const std::filesystem::path &sub : storage::ListSubdirectories(sourceFolder)) {
        const std::string stem = storage::GenericPath(sub.filename());
        if (storage::IsConsolidatedSamplesFolderName(stem)) continue;
        if (!storage::EnsureDirectory(storage::PresetsRoot() / stem)) {
            summary.failedCount += (int)ListPresetFiles(sub).size();
            continue;
        }
        ++summary.createdFolderCount;
        std::vector<std::string> names = PresetNamesIn(stem);
        ImportPresetFiles(ListPresetFiles(sub), stem, budget, names, summary);
    }
    return summary;
}

void OxoDrumsEditorViewWin::ImportPresetFiles(const std::vector<std::filesystem::path> &files,
                                               const std::string &folderStem, int &budget,
                                               std::vector<std::string> &existingNames,
                                               ImportSummary &summary) {
    for (const std::filesystem::path &file : files) {
        if (budget <= 0) {
            ++summary.overflowCount;
            continue;
        }
        ImportOneOutcome outcome;
        std::string error;
        if (!ImportPresetFile(file, folderStem, existingNames, /*reportErrors*/ false, outcome, error)) {
            ++summary.failedCount;
            continue;
        }
        --budget;
        ++summary.importedCount;
        if (outcome.wasRenamed) ++summary.renamedCount;
        summary.samplesRestored += outcome.samplesRestored;
    }
}

// One `.oxd` into the library (validated by the Drums decoder's tag), its
// consolidated samples folder copied beside it when it has one.
bool OxoDrumsEditorViewWin::ImportPresetFile(const std::filesystem::path &file, const std::string &folderStem,
                                              std::vector<std::string> &existingNames, bool reportErrors,
                                              ImportOneOutcome &outcome, std::string &error) {
    std::string contents;
    if (!storage::ReadFile(file, contents)) {
        if (reportErrors) error = "The file could not be read.";
        return false;
    }
    storage::DocumentKind kind;
    if (!storage::DocumentKindOf(file, kind) || kind != storage::DocumentKind::kPreset) {
        if (reportErrors) error = "Not an Oxo Drums preset (.oxd).";
        return false;
    }
    const nlohmann::json object = nlohmann::json::parse(contents, nullptr, false);
    if (object.is_discarded() || !object.is_object() || !object.contains("format") || !object["format"].is_string()
        || object["format"].get<std::string>() != "oxo_drums_preset") {
        if (reportErrors) error = "Not an Oxo Drums preset.";
        return false;
    }
    const std::string desired = storage::DecodeFileStem(storage::GenericPath(file.stem()));
    outcome.finalName = ResolvedImportName(desired, existingNames);
    outcome.wasRenamed = outcome.finalName != desired;
    const std::filesystem::path folder = folderStem.empty() ? storage::PresetsRoot() : storage::PresetsRoot() / folderStem;
    const std::filesystem::path target = folder / storage::PresetFileName(outcome.finalName);
    // The export seam from the source folder into the library one: every
    // sample copied into "<final name>.samples", the refs re-pointed there
    // (a renamed import keeps its samples).
    const std::vector<std::uint8_t> source(contents.begin(), contents.end());
    const std::string sourceFolder = storage::GenericPath(file.parent_path());
    const std::string libraryFolder = storage::GenericPath(folder);
    const std::optional<std::vector<std::uint8_t>> bytes =
        ExportPresetBytes(&source, sourceFolder.c_str(), libraryFolder.c_str(), outcome.finalName.c_str());
    if (!bytes || bytes->empty()) {
        if (reportErrors) error = "Not a valid Oxo Drums preset.";
        return false;
    }
    if (!storage::WriteFileAtomic(target, std::string(bytes->begin(), bytes->end()))) {
        if (reportErrors) error = "The preset could not be written into the library.";
        return false;
    }
    existingNames.push_back(outcome.finalName);
    outcome.samplesRestored = CountFiles(folder / storage::PathFromUtf8(storage::ConsolidatedSamplesFolderName(outcome.finalName)));
    return true;
}

// mac `uniquePresetName`: "name", "name 2", "name 3"... (case-insensitive).
std::string OxoDrumsEditorViewWin::ResolvedImportName(const std::string &desired,
                                                       const std::vector<std::string> &existingNames) const {
    std::string base = desired.empty() ? std::string("preset") : desired;
    if (base.size() > kPresetNameMaxLength) base.resize(kPresetNameMaxLength);
    const auto taken = [&existingNames](const std::string &candidate) {
        for (const std::string &name : existingNames) {
            if (name.size() != candidate.size()) continue;
            if (std::equal(name.begin(), name.end(), candidate.begin(),
                           [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); })) {
                return true;
            }
        }
        return false;
    };
    if (!taken(base)) return base;
    for (int n = 2; n < 10000; ++n) {
        const std::string suffix = " " + std::to_string(n);
        std::string candidate = base;
        if (candidate.size() + suffix.size() > kPresetNameMaxLength) {
            candidate.resize(kPresetNameMaxLength - suffix.size());
        }
        candidate += suffix;
        if (!taken(candidate)) return candidate;
    }
    return base;
}

std::vector<std::string> OxoDrumsEditorViewWin::PresetNamesIn(const std::string &folderStem) const {
    std::vector<std::string> names;
    const std::filesystem::path folder = folderStem.empty() ? storage::PresetsRoot() : storage::PresetsRoot() / folderStem;
    for (const storage::PresetEntry &entry : storage::ListDocuments(folder, storage::DocumentKind::kPreset)) {
        if (!entry.isDirectory) names.push_back(entry.name);
    }
    return names;
}

std::string OxoDrumsEditorViewWin::ExportSuccessMessage(const ExportSummary &summary) const {
    std::string text = "Exported " + std::to_string(summary.exportedCount) + " preset" +
                       (summary.exportedCount == 1 ? "" : "s") +
                       ", each with its samples in \"<preset name>.samples\".";
    if (summary.failedCount > 0) {
        text += " " + std::to_string(summary.failedCount) + " could not be exported.";
    }
    return text;
}

std::string OxoDrumsEditorViewWin::ImportAllSuccessMessage(const ImportSummary &summary) const {
    std::string text = "Imported " + std::to_string(summary.importedCount) + " preset" +
                       (summary.importedCount == 1 ? "" : "s") + ".";
    if (summary.renamedCount > 0) text += " " + std::to_string(summary.renamedCount) + " renamed.";
    if (summary.overflowCount > 0) {
        text += " " + std::to_string(summary.overflowCount) + " left out (the library is full).";
    }
    if (summary.failedCount > 0) text += " " + std::to_string(summary.failedCount) + " could not be imported.";
    if (summary.samplesRestored > 0) {
        text += " " + std::to_string(summary.samplesRestored) + " sample file" +
                (summary.samplesRestored == 1 ? "" : "s") + " copied.";
    }
    return text;
}

std::string OxoDrumsEditorViewWin::ImportOneSuccessMessage(const ImportOneOutcome &outcome, bool loaded) const {
    std::string text = "Imported \"" + outcome.finalName + "\"";
    if (outcome.wasRenamed) text += " (renamed)";
    text += loaded ? " and loaded it." : ".";
    if (outcome.samplesRestored > 0) {
        text += " " + std::to_string(outcome.samplesRestored) + " sample file" +
                (outcome.samplesRestored == 1 ? "" : "s") + " copied.";
    }
    return text;
}


// =============================================================================
// OXO DRUMS — the document half
// =============================================================================
//
// The engine owns the document (OxoDrumsDocumentEngine over DrumsCore's
// DocumentHost); the editor keeps the SUMMARY and the selected engine's
// PATTERN (`drums_`) and re-reads them after every edit (and on every
// revision bump noticed at idle). The Simple panel's edits reach the pad
// through `PushPresetBlobNow` BEFORE every edit that rebuilds the kernel's
// config from the document (the mac bridge's rule).

std::optional<std::vector<std::uint8_t>> OxoDrumsEditorViewWin::CopyDocumentCache(int size) const {
    if (size <= 0 || hooks_.copyDocumentBlob == nullptr) return std::nullopt;
    std::vector<std::uint8_t> bytes((std::size_t)size);
    const std::int32_t copied = hooks_.copyDocumentBlob(hooks_.engine, bytes.data(), size);
    if (copied <= 0) return std::nullopt;
    bytes.resize((std::size_t)copied);
    return bytes;
}

std::optional<std::vector<std::uint8_t>> OxoDrumsEditorViewWin::PadDocumentBytes(int slot, const char *folder,
                                                                                 bool consolidate, const char *name) {
    if (hooks_.padDocumentSize == nullptr) return std::nullopt;
    return CopyDocumentCache(hooks_.padDocumentSize(hooks_.engine, slot, folder, consolidate ? 1 : 0, name));
}

std::optional<std::vector<std::uint8_t>> OxoDrumsEditorViewWin::KitDocumentBytes(int engine, const char *folder,
                                                                                 bool consolidate, const char *name) {
    if (hooks_.kitDocumentSize == nullptr) return std::nullopt;
    return CopyDocumentCache(hooks_.kitDocumentSize(hooks_.engine, engine, folder, consolidate ? 1 : 0, name));
}

std::optional<std::vector<std::uint8_t>> OxoDrumsEditorViewWin::PresetDocumentBytes(const char *folder, bool consolidate) {
    if (hooks_.documentBlobSize == nullptr) return std::nullopt;
    return CopyDocumentCache(hooks_.documentBlobSize(hooks_.engine, folder, consolidate ? 1 : 0));
}

std::optional<std::vector<std::uint8_t>> OxoDrumsEditorViewWin::ExportPresetBytes(
        const std::vector<std::uint8_t> *source, const char *sourceFolder, const char *exportFolder, const char *name) {
    if (hooks_.exportPresetSize == nullptr) return std::nullopt;
    return CopyDocumentCache(hooks_.exportPresetSize(
        hooks_.engine, source != nullptr ? source->data() : nullptr,
        source != nullptr ? (std::int32_t)source->size() : 0, sourceFolder, exportFolder, name));
}

// The track clipboard (no folder), or a `.oxdtrack` FILE (`folder` = its
// folder, the kit file's persist rules; `name` = the typed name).
std::optional<std::vector<std::uint8_t>> OxoDrumsEditorViewWin::EngineDocumentBytes(int engine, const char *folder,
                                                                                    bool consolidate, const char *name) {
    if (hooks_.engineDocumentSize == nullptr) return std::nullopt;
    return CopyDocumentCache(hooks_.engineDocumentSize(hooks_.engine, engine, folder, consolidate ? 1 : 0, name));
}

// The panel's live one-slot preset merged into the selected pad NOW.
void OxoDrumsEditorViewWin::PushPresetBlobNow() {
    if (hooks_.pushPresetBlob == nullptr) return;
    const std::string document = BuildDocumentJSON(/*hostBlob*/ true);
    hooks_.pushPresetBlob(hooks_.engine, reinterpret_cast<const std::uint8_t *>(document.data()),
                          (std::int32_t)document.size());
}

void OxoDrumsEditorViewWin::RefreshDocumentSummary() {
    if (hooks_.documentSummarySize == nullptr || hooks_.copyDocumentSummary == nullptr) return;
    // A revision bump = the document changed: the pattern shown must follow
    // too — this stamps the revision the poll compares against.
    const std::uint64_t revision = hooks_.documentRevision != nullptr ? hooks_.documentRevision(hooks_.engine) : 0;
    const bool documentMoved = revision != lastDocumentRevision_;
    lastDocumentRevision_ = revision;
    const std::int32_t size = hooks_.documentSummarySize(hooks_.engine);
    if (size > 0) {
        std::vector<std::uint8_t> bytes((std::size_t)size);
        const std::int32_t copied = hooks_.copyDocumentSummary(hooks_.engine, bytes.data(), size);
        if (copied > 0) drums_.summary.Apply(std::string(bytes.begin(), bytes.begin() + copied));
    }
    if (samplePreset_.masterOutputDb != drums_.summary.masterOutputDb) {
        samplePreset_.masterOutputDb = drums_.summary.masterOutputDb;
    }
    // A whole document arrived (load, restore, Initialize, their undo): its
    // sequencer view (mac `applySummary`).
    if (drums_.summary.viewGeneration >= 0 && drums_.summary.viewGeneration != adoptedViewGeneration_) {
        adoptedViewGeneration_ = drums_.summary.viewGeneration;
        drums_.view.Set(drums_.summary.sequencerZoom, drums_.summary.sequencerCenter);
    }
    if (documentMoved || drums_.summary.selectedEngine != patternEngine_) RefreshPattern();
    RefreshDrumsPanels();
}

void OxoDrumsEditorViewWin::RefreshPattern() {
    if (hooks_.patternDocumentSize == nullptr) return;
    const std::optional<std::vector<std::uint8_t>> bytes =
        CopyDocumentCache(hooks_.patternDocumentSize(hooks_.engine, drums_.summary.selectedEngine));
    if (!bytes) return;
    patternEngine_ = drums_.summary.selectedEngine;
    drumsmodel::Pattern next;
    if (drumsmodel::Pattern::Parse(std::string(bytes->begin(), bytes->end()), next) && next != drums_.pattern) {
        drums_.pattern = std::move(next);
        if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
        if (chordDialog_ != nullptr && chordDialog_->isOpen()) chordDialog_->invalid();
    }
}

// The document changed under us (an edit through the Drums half, a load):
// re-read the summary, and the panel's pad when its slot changed.
void OxoDrumsEditorViewWin::AdoptEngineDocumentChanges() {
    NoteEngineEdit();
    RefreshDocumentSummary();
    if (hooks_.restoredBlobGeneration != nullptr &&
        hooks_.restoredBlobGeneration(hooks_.engine) != adoptedBlobGeneration_) {
        RestorePresetFromEngine();
    }
}

// The engine's selected pad into the panel (mac `restorePresetFromEngine`):
// NOTHING is pushed (the kernel already holds it), the panel's history and
// its automation baseline reset, its markers leave the unified timeline.
void OxoDrumsEditorViewWin::RestorePresetFromEngine() {
    EndWaveformAudition();
    // The REC trio is not in the document (the blob always says OFF / 0):
    // the live values carry over to whichever pad comes in (mac
    // `preserveLiveInputConfig`), the kernel keeps them as they are.
    const int liveInputMode = samplePreset_.recInputMode;
    const int liveInputGain = samplePreset_.recInputGain;
    const int liveMonitorLevel = samplePreset_.recMonitorLevel;
    AdoptEngineState();
    samplePreset_.recInputMode = liveInputMode;
    samplePreset_.recInputGain = liveInputGain;
    samplePreset_.recMonitorLevel = liveMonitorLevel;
    presetSizeSignature_.clear();
    waveformSourceKey_.clear();
    RefreshAll();
    ResetHistory();
    ReportParameterEdits(/*silent*/ true);
    RefreshDrumsPanels();
}

void OxoDrumsEditorViewWin::RefreshDrumsPanels() {
    // POSITION lane range / "NO DIVISION": the selected pad's slices.
    const oxo::sampler::SlotConfig trim = TrimConfigForDoc(selectedSlot());
    drums_.selectedPadWaveCount = oxo::sampler::WaveCountForSlot(trim.sampleLengthSmpl, trim.sampleSingleCycleSmpl);
    if (padsPanel_ != nullptr) padsPanel_->invalid();
    if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
    if (chordDialog_ != nullptr && chordDialog_->isOpen()) chordDialog_->invalid();
    if (sceneBar_ != nullptr) sceneBar_->invalid();
    if (engineTabs_ != nullptr) engineTabs_->invalid();
    if (mixerPanel_ != nullptr) {
        mixerPanel_->bypassIndividualOutputs = bypassIndividualOutputs_;
        mixerPanel_->invalid();
    }
    if (mixerEngineTabs_ != nullptr) mixerEngineTabs_->invalid();
    SyncTrackEq();
    SyncDelayEq();
    SyncFxControls();
    RefreshMIDILearnViews(); // the mixer's send hotspots follow the selection / visibility
    RefreshTopBar();
}

// 30 Hz (the mac bridge's `poll`): pending launches, live step record, the
// document revision, the playhead / launch fills / resync / activity, and
// the MIDI IN CAPTURE channel kept in step with the selected engine.
void OxoDrumsEditorViewWin::PollDrums() {
    if (hooks_.resolvePendingLaunches != nullptr) hooks_.resolvePendingLaunches(hooks_.engine);
    if (drums_.liveRecord && hooks_.drainRecordedHits != nullptr && hooks_.drainRecordedHits(hooks_.engine) != 0) {
        NoteEngineEdit();
    }
    if (hooks_.documentRevision != nullptr && hooks_.documentRevision(hooks_.engine) != lastDocumentRevision_) {
        RefreshDocumentSummary();
        RefreshPattern();
    }
    const int engine = drums_.summary.selectedEngine;
    if (hooks_.playheadStep != nullptr) {
        const std::int32_t step = hooks_.playheadStep(hooks_.engine, engine);
        const bool has = drums_.summary.sequencerOn && step != std::numeric_limits<std::int32_t>::min();
        drums_.hasPlayhead = has;
        drums_.playheadGlobalStep = has ? (long long)step : 0;
    }
    if (hooks_.launchProgress != nullptr) {
        const double progress = hooks_.launchProgress(hooks_.engine, engine);
        drums_.launchProgress = progress < 0.0 ? -1.0 : progress;
        // The pending SCENE's fill = the engine furthest from its boundary.
        double sceneProgress = -1.0;
        if (drums_.summary.pendingScene >= 0) {
            for (int e = 0; e < drumsmodel::kEngineCount; ++e) {
                if (drums_.summary.engines[(std::size_t)e].pendingPattern < 0) continue;
                const double p = hooks_.launchProgress(hooks_.engine, e);
                if (p >= 0.0) sceneProgress = sceneProgress < 0.0 ? p : std::min(sceneProgress, p);
            }
        }
        drums_.sceneLaunchProgress = sceneProgress;
    }
    if (hooks_.isResyncArmed != nullptr) {
        drums_.resyncArmed = hooks_.isResyncArmed(hooks_.engine) != 0;
        drums_.measureProgress = drums_.resyncArmed && hooks_.measureProgress != nullptr ? hooks_.measureProgress(hooks_.engine) : 0.0;
    }
    if (hooks_.slotActivityMask != nullptr) {
        const std::uint64_t word = hooks_.slotActivityMask(hooks_.engine, 0);
        if (word != drums_.activityWord) {
            drums_.activityWord = word;
            if (padsPanel_ != nullptr) padsPanel_->invalid();
        }
    }
    // MIDI IN Capture: engine N listens on channel N, so the host stream lands
    // on the selected engine's pads whatever the keyboard's channel.
    if (hooks_.setMidiInCaptureChannel != nullptr) {
        const std::int32_t channel = midiInCapture_
            ? (std::int32_t)std::clamp(drums_.summary.CurrentEngine().midiChannel - 1, 0, 15) : -1;
        hooks_.setMidiInCaptureChannel(hooks_.engine, channel);
    }
    if (hooks_.setPadPlayMode != nullptr) hooks_.setPadPlayMode(hooks_.engine, drums_.padPlayMode);
    const double nowMs = NowMs();
    if (sequencerPanel_ != nullptr) sequencerPanel_->tick(nowMs);
    if (sceneBar_ != nullptr) sceneBar_->tick(nowMs);
    if (engineTabs_ != nullptr) engineTabs_->tick();
    // The mixer strips read the SELECTED pad's live level / output (the panel's).
    drums_.selectedPadLevel = selectedSlot().outputLevel;
    drums_.selectedPadOutput = selectedSlot().output;
    if (hooks_.controlModulation != nullptr) {
        std::array<int, 20> next{};
        for (std::size_t i = 0; i < next.size(); ++i) next[i] = hooks_.controlModulation(hooks_.engine, 0, (int32_t)i + 1);
        if (next != panelModulation_) {
            panelModulation_ = next;
            ApplyPanelModulation();
        }
    }
    if (drums_.mixerVisible && hooks_.padControlModulation != nullptr) {
        for (int pad = 0; pad < drumsmodel::kPadsPerEngine; ++pad) {
            const int slot = drums_.summary.selectedEngine * drumsmodel::kPadsPerEngine + pad;
            for (int knob = 0; knob < drumsmodel::UiState::kMixKnobCount; ++knob) {
                drums_.padMixModulation[(std::size_t)pad][(std::size_t)knob] =
                    hooks_.padControlModulation(hooks_.engine, slot, drumsmodel::UiState::MixKnobTargetCode(knob));
            }
        }
    }
    if (mixerPanel_ != nullptr && drums_.mixerVisible) mixerPanel_->tick();
    if (mixerEngineTabs_ != nullptr && drums_.mixerVisible) mixerEngineTabs_->tick();
}

// One pattern command into the engine: mute / solo / level rebuild the
// config from the document, so the panel's edits go in first (mac bridge).
void OxoDrumsEditorViewWin::PatternEdit(int engine, int command, int a, int b, int c, int d, int e) {
    if (hooks_.patternEdit == nullptr) return;
    switch (command) {
        case OxoDrumsPatternSetPadMute:
        case OxoDrumsPatternSetPadSolo:
        case OxoDrumsPatternSetEngineMute:
        case OxoDrumsPatternSetEngineSolo:
        case OxoDrumsPatternSetEngineLevel:
        case OxoDrumsPatternSetEngineOutput:
        case OxoDrumsPatternSetEngineEq:
        case OxoDrumsPatternSetEngineEqBand:
        case OxoDrumsPatternSetEngineEqLowCut:
        case OxoDrumsPatternSetDelayEq:
        case OxoDrumsPatternSetDelayEqBand:
        case OxoDrumsPatternSetDelayEqLowCut:
            PushPresetBlobNow();
            break;
        default:
            break;
    }
    hooks_.patternEdit(hooks_.engine, engine, command, a, b, c, d, e);
    // A gate grid gesture's cell edits re-read at its next flush / end.
    if (editGroupOpen_ && command == OxoDrumsPatternSetStep) return;
    // The engine already holds the edit; keep the summary and the pattern in
    // step now, not at the next poll.
    NoteEngineEdit();
    RefreshDocumentSummary();
    RefreshPattern();
}

// One CHORD MEMORY slot of the selected pad in the pattern shown (optimistic, like the lane edits).
void OxoDrumsEditorViewWin::SetChordOffset(int slot, int offset) {
    if (slot < 0 || slot >= drumsmodel::kChordSlotCount) return;
    const int pad = drums_.summary.selectedPad;
    int &target = drums_.pattern.pads[(std::size_t)pad].chord[(std::size_t)slot];
    const int clamped = std::clamp(offset, -drumsmodel::kChordMaxOffset, drumsmodel::kChordMaxOffset);
    if (target == clamped) return;
    target = clamped;
    if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
    PatternEditSelected(OxoDrumsPatternSetPadChord, drums_.pattern.index, pad, slot, clamped);
}

void OxoDrumsEditorViewWin::PatternEditSelected(int command, int a, int b, int c, int d, int e) {
    PatternEdit(drums_.summary.selectedEngine, command, a, b, c, d, e);
}

// ---- Pads -------------------------------------------------------------------------

// The panel's edits belong to the pad it was showing: merge them into the
// document BEFORE the selection moves, then reload the panel from the new pad.
void OxoDrumsEditorViewWin::SelectPad(int engine, int pad) {
    engine = std::clamp(engine, 0, drumsmodel::kEngineCount - 1);
    pad = std::clamp(pad, 0, drumsmodel::kPadsPerEngine - 1);
    if (engine == drums_.summary.selectedEngine && pad == drums_.summary.selectedPad) return;
    if (hooks_.setSelectedPad == nullptr) return;
    EndWaveformAudition();
    PushPresetBlobNow();
    drums_.summary.selectedEngine = engine; // optimistic: the summary confirms
    drums_.summary.selectedPad = pad;
    hooks_.setSelectedPad(hooks_.engine, engine, pad);
    AdoptEngineDocumentChanges();
}

// Engine tab: shows that engine's kit; the selected pad keeps its index.
void OxoDrumsEditorViewWin::SelectEngine(int engine) {
    if (engine != drums_.summary.selectedEngine && drums_.mixerSelection != 0) {
        drums_.mixerSelection = 0;
        RefreshSlotSection();
    }
    SelectPad(engine, drums_.summary.selectedPad);
}

// Unified Pads <-> Mixer multi-selection: first Shift-click automatically seeds
// the currently focused pad so {focused, clicked} become selected immediately.
void OxoDrumsEditorViewWin::TogglePadSelection(int pad) {
    pad = std::clamp(pad, 0, drumsmodel::kPadsPerEngine - 1);
    const std::uint16_t bit = (std::uint16_t)(1u << pad);
    std::uint16_t next = drums_.mixerSelection;
    if (next == 0) {
        const int focused = std::clamp(drums_.summary.selectedPad, 0, drumsmodel::kPadsPerEngine - 1);
        next = (std::uint16_t)(1u << focused);
        if (pad != focused) next |= bit;
        else next = 0;
    } else if (next & bit) {
        next &= (std::uint16_t)~bit;
    } else {
        next |= bit;
    }
    const int count = PadMaskCount(next);
    int focusTarget = -1;
    if (count == 0) {
        drums_.mixerSelection = 0;
    } else if (count == 1) {
        drums_.mixerSelection = 0;
        for (int p = 0; p < drumsmodel::kPadsPerEngine; ++p) if (next & (1u << p)) { focusTarget = p; break; }
    } else {
        drums_.mixerSelection = next;
        if (next & bit) {
            focusTarget = pad;
        } else if (!(next & (1u << drums_.summary.selectedPad))) {
            for (int p = 0; p < drumsmodel::kPadsPerEngine; ++p) if (next & (1u << p)) { focusTarget = p; break; }
        }
    }
    if (focusTarget >= 0 && focusTarget != drums_.summary.selectedPad) {
        SelectPad(drums_.summary.selectedEngine, focusTarget);
    }
    RefreshSlotSection();
    RefreshDrumsPanels();
}

void OxoDrumsEditorViewWin::SetPadSelection(std::uint16_t mask, bool finalize) {
    int focusTarget = -1;
    if (finalize) {
        const int count = PadMaskCount(mask);
        if (count == 1) {
            drums_.mixerSelection = 0;
            for (int p = 0; p < drumsmodel::kPadsPerEngine; ++p) if (mask & (1u << p)) { focusTarget = p; break; }
        } else {
            drums_.mixerSelection = mask;
            if (count > 1 && !(mask & (1u << drums_.summary.selectedPad))) {
                for (int p = 0; p < drumsmodel::kPadsPerEngine; ++p) if (mask & (1u << p)) { focusTarget = p; break; }
            }
        }
    } else {
        drums_.mixerSelection = mask;
    }
    if (focusTarget >= 0 && focusTarget != drums_.summary.selectedPad) {
        SelectPad(drums_.summary.selectedEngine, focusTarget);
    }
    RefreshSlotSection();
    if (padsPanel_ != nullptr) padsPanel_->invalid();
    if (mixerPanel_ != nullptr) mixerPanel_->invalid();
}

void OxoDrumsEditorViewWin::ClearPadSelection() {
    if (drums_.mixerSelection == 0) return;
    drums_.mixerSelection = 0;
    RefreshSlotSection();
    if (padsPanel_ != nullptr) padsPanel_->invalid();
    if (mixerPanel_ != nullptr) mixerPanel_->invalid();
}

// Pad press: velocity from where the pointer landed (top = loud), and the
// pad becomes the selected one. `silent` (Ctrl-click) or TRIGGER SAMPLE off
// = select only.
void OxoDrumsEditorViewWin::PressPad(int pad, int velocity, bool silent) {
    ClearPadSelection();
    drums_.pressedPad = pad;
    SelectPad(drums_.summary.selectedEngine, pad);
    if (padsPanel_ != nullptr) padsPanel_->invalid();
    if (silent || !drums_.padTriggerOnPress || hooks_.padNoteOn == nullptr) return;
    StartPressNote(pad, velocity);
}

void OxoDrumsEditorViewWin::StartPressNote(int pad, int velocity) {
    pressNoteSlot_ = drumsmodel::Summary::Slot(drums_.summary.selectedEngine, pad);
    hooks_.padNoteOn(hooks_.engine, pressNoteSlot_, std::clamp(velocity, 1, 127));
}

// Ends only the note a press started: a select-only press sends nothing, so
// a pad still sounding (sequencer, MIDI) plays on.
void OxoDrumsEditorViewWin::EndPressNote(int pad) {
    if (pressNoteSlot_ < 0 || pressNoteSlot_ % drumsmodel::kPadsPerEngine != pad) return;
    const int slot = pressNoteSlot_;
    pressNoteSlot_ = -1;
    if (hooks_.padNoteOff != nullptr) hooks_.padNoteOff(hooks_.engine, slot);
}

// TRIGGER SAMPLE (the pads bar's chip and the mixer's, one preference).
void OxoDrumsEditorViewWin::TogglePadTrigger() {
    drums_.padTriggerOnPress = !drums_.padTriggerOnPress;
    storage::Preferences preferences = storage::LoadPreferences();
    preferences.padTriggerOnPress = drums_.padTriggerOnPress;
    storage::SavePreferences(preferences);
    if (padsPanel_ != nullptr) padsPanel_->invalid();
    if (mixerPanel_ != nullptr) mixerPanel_->invalid();
}

void OxoDrumsEditorViewWin::ReleasePad(int pad) {
    if (drums_.pressedPad == pad) drums_.pressedPad = -1;
    if (padsPanel_ != nullptr) padsPanel_->invalid();
    EndPressNote(pad);
}

void OxoDrumsEditorViewWin::ClearPad(int pad) {
    if (hooks_.clearPad == nullptr) return;
    EndWaveformAudition();
    PushPresetBlobNow();
    hooks_.clearPad(hooks_.engine, drumsmodel::Summary::Slot(drums_.summary.selectedEngine, pad));
    AdoptEngineDocumentChanges();
}

void OxoDrumsEditorViewWin::ClearPads(std::uint16_t mask) {
    if (PadMaskCount(mask) <= 1) {
        for (int p = 0; p < drumsmodel::kPadsPerEngine; ++p) {
            if (mask & (1u << p)) { ClearPad(p); return; }
        }
        return;
    }
    if (hooks_.patternEdit == nullptr) return;
    EndWaveformAudition();
    PushPresetBlobNow();
    hooks_.patternEdit(hooks_.engine, drums_.summary.selectedEngine,
                       OxoDrumsPatternClearPads, (int)mask, 0, 0, 0, 0);
    AdoptEngineDocumentChanges();
}

void OxoDrumsEditorViewWin::StopPads(std::uint16_t mask) {
    if (hooks_.padStop == nullptr) return;
    for (int p = 0; p < drumsmodel::kPadsPerEngine; ++p) {
        if (mask & (1u << p)) {
            hooks_.padStop(hooks_.engine, drumsmodel::Summary::Slot(drums_.summary.selectedEngine, p));
        }
    }
}

void OxoDrumsEditorViewWin::BeginMultiPadParamGesture() {
    if (hooks_.patternEdit == nullptr || multiParamGestureOpen_) return;
    PushPresetBlobNow();
    multiParamGestureOpen_ = true;
    hooks_.patternEdit(hooks_.engine, drums_.summary.selectedEngine,
                       OxoDrumsPatternPadsParamGesture, 0, 0, 0, 0, 0);
}

void OxoDrumsEditorViewWin::EndMultiPadParamGesture() {
    if (!multiParamGestureOpen_) return;
    multiParamGestureOpen_ = false;
    if (hooks_.patternEdit != nullptr) {
        hooks_.patternEdit(hooks_.engine, drums_.summary.selectedEngine,
                           OxoDrumsPatternPadsParamGesture, 1, 0, 0, 0, 0);
    }
    NoteEngineEdit();
    RefreshDocumentSummary();
}

void OxoDrumsEditorViewWin::EditPadsParamMask(std::uint16_t mask, int param, int mode, int value) {
    if (hooks_.patternEdit == nullptr || mask == 0) return;
    if (!multiParamGestureOpen_) PushPresetBlobNow();
    hooks_.patternEdit(hooks_.engine, drums_.summary.selectedEngine,
                       OxoDrumsPatternEditPadsParam, (int)mask, param, mode, value, 0);
    if (!multiParamGestureOpen_) {
        NoteEngineEdit();
        RefreshDocumentSummary();
    } else if (param == OxoDrumsPadParamOutputLevel) {
        RefreshDocumentSummary();
    }
}

void OxoDrumsEditorViewWin::EditSelectedPadsParam(int param, int mode, int value) {
    EditPadsParamMask(drums_.ActivePadSelectionMask(), param, mode, value);
}

void OxoDrumsEditorViewWin::ToggleSelectedEqPower() {
    auto &slot = selectedSlot();
    slot.eqOn = !slot.eqOn;
    ShowLastChanged("EQ", slot.eqOn ? "ON" : "OFF");
    if (drums_.IsMultiPadSelected()) {
        EditSelectedPadsParam(OxoDrumsPadParamEqOn, OxoDrumsPadParamAbsolute, slot.eqOn ? 1 : 0);
        ReportParameterEdits(/*silent*/ true);
        RefreshSlotSection();
        return;
    }
    ApplySampleConfigToEngine();
    RefreshSlotSection();
}

// The pad menu (right-click): the app's own dropdown anchored on the cell
// (mac `openPadMenu`). Right-clicking a pad inside a multi-selection keeps
// the selection and acts on all selected pads; outside collapses to that pad.
void OxoDrumsEditorViewWin::OpenPadMenu(int pad, const VSTGUI::CRect &cell) {
    if (dropdown_ == nullptr) return;
    if (drums_.IsMultiPadSelected() && drums_.InMixerSelection(pad)) {
        menuPadMask_ = drums_.mixerSelection;
        SelectPad(drums_.summary.selectedEngine, pad);
    } else {
        ClearPadSelection();
        SelectPad(drums_.summary.selectedEngine, pad);
        menuPadMask_ = (std::uint16_t)(1u << pad);
    }
    const int selectedCount = PadMaskCount(menuPadMask_);
    const bool multi = selectedCount > 1;
    const drumsmodel::PadInfo info = drums_.summary.Pad(pad);
    bool anyClearable = false;
    int commonChoke = -2; // -2 unset, -1 mixed, >= 0 common
    for (int p = 0; p < drumsmodel::kPadsPerEngine; ++p) {
        if (!(menuPadMask_ & (1u << p))) continue;
        const drumsmodel::PadInfo &pi = drums_.summary.Pad(p);
        if (pi.hasSample || pi.missing) anyClearable = true;
        if (commonChoke == -2) commonChoke = pi.chokeGroup;
        else if (commonChoke != pi.chokeGroup) commonChoke = -1;
    }
    menuPad_ = pad;
    padMenuActions_.clear();
    std::vector<winui::DropdownList::Item> items;
    const auto add = [&](const std::string &label, PadMenuAction action, bool enabled = true) {
        items.push_back({label, false, enabled, /*separator*/ false});
        padMenuActions_.push_back(action);
    };
    const auto separator = [&]() {
        items.push_back({"", false, false, /*separator*/ true});
        padMenuActions_.push_back(PadMenuAction::kNone);
    };
    add("Rename pad...", PadMenuAction::kRename, !multi);
    separator();
    add("Copy pad", PadMenuAction::kCopy, !multi && info.hasSample);
    add("Paste pad", PadMenuAction::kPaste, !multi && storage::PadClipboardHasContent());
    separator();
    // + the pad's EVENTS (every lane) in the pattern shown, pasted into the
    // pattern shown (OxoDrumsClipboardPadWithEvents).
    add("Copy pad w/ events", PadMenuAction::kCopyWithEvents, !multi && info.hasSample);
    add("Paste pad w/ events", PadMenuAction::kPasteWithEvents, !multi && storage::PadClipboardHasEvents());
    separator();
    add("Save pad as...", PadMenuAction::kSavePad, !multi && info.hasSample);
    add("Save kit as...", PadMenuAction::kSaveKit);
#if defined(__linux__)
    add("Show in File Manager", PadMenuAction::kReveal, !multi && info.hasSample && !info.samplePath.empty());
#else
    add("Show in Explorer", PadMenuAction::kReveal, !multi && info.hasSample && !info.samplePath.empty());
#endif
    add("Show in Browser", PadMenuAction::kShowInBrowser, !multi && info.hasSample && !info.samplePath.empty());
    separator();
    add(multi ? ("Initialize " + std::to_string(selectedCount) + " pads") : "Initialize pad",
        PadMenuAction::kClear, anyClearable);
    add("Initialize kit", PadMenuAction::kInitializeKit);
    const std::string chokeText = commonChoke < 0 ? "MIXED"
                                : (commonChoke == 0 ? std::string("OFF") : std::to_string(commonChoke));
    add("Choke group: " + chokeText + "  >", PadMenuAction::kChoke);
    items.back().opensSubmenu = true;
    separator();
    add("Stop playing", PadMenuAction::kStop);
    dropdownKind_ = DropdownKind::kPadMenu;
    winui::DropdownList::Layout layout;
    layout.width = 190.0;
    dropdown_->setAccent(winui::T.dialogAccent);
    dropdown_->show(cell, std::move(items), layout);
}

// The pad menu's side panel (opens on hover, mac `openChokeSubmenu`): two
// columns of 8 (groups 1..16) + the OFF row last (the mac's footer).
void OxoDrumsEditorViewWin::OpenChokeSubmenu(int parentIndex) {
    if (dropdown_ == nullptr) return;
    const std::uint16_t mask = menuPadMask_ != 0 ? menuPadMask_ : (std::uint16_t)(1u << menuPad_);
    int current = -2;
    for (int p = 0; p < drumsmodel::kPadsPerEngine; ++p) {
        if (!(mask & (1u << p))) continue;
        const int g = drums_.summary.Pad(p).chokeGroup;
        if (current == -2) current = g;
        else if (current != g) current = -1;
    }
    const int perColumn = drumsmodel::kChokeGroupCount / 2;
    std::vector<winui::DropdownList::Item> items;
    for (int row = 0; row < perColumn; ++row) {
        for (int col = 0; col < 2; ++col) {
            const int group = col * perColumn + row + 1;
            items.push_back({"Group " + std::to_string(group), group == current});
        }
    }
    items.push_back({"OFF", current == 0});
    items.back().fullWidth = true;
    dropdown_->showSubmenu(parentIndex, std::move(items), 200.0, 2);
}

void OxoDrumsEditorViewWin::OnChokeSubmenuSelection(int index) {
    if (index < 0) return;
    const int perColumn = drumsmodel::kChokeGroupCount / 2;
    const int group = index < drumsmodel::kChokeGroupCount
                          ? (index % 2) * perColumn + (index / 2) + 1
                          : 0;
    const std::uint16_t mask = menuPadMask_ != 0 ? menuPadMask_ : (std::uint16_t)(1u << menuPad_);
    if (hooks_.patternEdit != nullptr) {
        EditPadsParamMask(mask, OxoDrumsPadParamChokeGroup, OxoDrumsPadParamAbsolute, group);
        return;
    }
    if (hooks_.setPadChokeGroup == nullptr) return;
    PushPresetBlobNow();
    hooks_.setPadChokeGroup(hooks_.engine, drumsmodel::Summary::Slot(drums_.summary.selectedEngine, menuPad_), group);
    AdoptEngineDocumentChanges();
}

void OxoDrumsEditorViewWin::RenamePad(int pad) {
    AskPrompt("Rename pad", "", "OK", drums_.summary.Pad(pad).name, [this, pad](const std::string &typed) {
        std::string name = typed;
        const auto notSpace = [](unsigned char c) { return std::isspace(c) == 0; };
        name.erase(name.begin(), std::find_if(name.begin(), name.end(), notSpace));
        name.erase(std::find_if(name.rbegin(), name.rend(), notSpace).base(), name.end());
        if (name.empty() || hooks_.renamePad == nullptr) return;
        hooks_.renamePad(hooks_.engine, drumsmodel::Summary::Slot(drums_.summary.selectedEngine, pad), name.c_str());
        AdoptEngineDocumentChanges();
    });
}

// Click on the kit name over the pads (mac `DrumsPadsPanel.renameKit`).
void OxoDrumsEditorViewWin::RenameKit(int engine) {
    AskPrompt("Rename kit", "", "OK", drums_.summary.KitLabel(engine), [this, engine](const std::string &typed) {
        const std::string name = drumsmodel::TrimmedName(typed);
        if (name.empty() || hooks_.renameKit == nullptr) return;
        drums_.summary.engines[(std::size_t)engine].kitName = name;
        hooks_.renameKit(hooks_.engine, engine, name.c_str());
        AdoptEngineDocumentChanges();
        if (padsPanel_ != nullptr) padsPanel_->invalid();
    });
}

// The pad clipboard: the pad's `.oxdpad` with the audio EMBEDDED, a FILE
// under the storage root (cross instance; Oxo Simple's "Copy preset" writes
// the same document shape to its own file, which Paste reads too).
// `withEvents` ("Copy pad w/ events"): + `events` = the pad's events in the
// pattern shown, AND the same events in the events clipboard (Paste events
// works after it too; mac: both pasteboard types).
void OxoDrumsEditorViewWin::CopyPadToClipboard(int pad, bool withEvents) {
    const int slot = drumsmodel::Summary::Slot(drums_.summary.selectedEngine, pad);
    if (slot == drums_.summary.SelectedSlot()) PushPresetBlobNow();
    std::optional<std::vector<std::uint8_t>> bytes;
    std::optional<std::vector<std::uint8_t>> events;
    if (!withEvents) {
        bytes = PadDocumentBytes(slot, nullptr, false, nullptr);
    } else if (hooks_.sequencerClipboardSize != nullptr) {
        const auto clipboard = [&](int kind) {
            return CopyDocumentCache(hooks_.sequencerClipboardSize(hooks_.engine, drums_.summary.selectedEngine, kind,
                                                                   drums_.pattern.index, pad));
        };
        bytes = clipboard(OxoDrumsClipboardPadWithEvents);
        events = clipboard(OxoDrumsClipboardPadEvents);
    }
    if (!bytes || (withEvents && !events) ||
        !storage::WriteFileAtomic(storage::PadClipboardPath(), std::string(bytes->begin(), bytes->end())) ||
        (events && !storage::WriteFileAtomic(storage::PadEventsClipboardPath(), std::string(events->begin(), events->end())))) {
        ShowAlert("Copy pad", "Could not write the pad to the clipboard.");
        return;
    }
    ShowLastChanged(withEvents ? "COPY PAD + EVENTS" : "COPY PAD", "OK");
}

// Pastes into `pad` (selected first: the pad document loads into the
// SELECTED pad; a Simple preset loads as a pad, its embedded audio goes to
// `$LIBRARY/User/Generated/Imported`). The clipboard's events are ignored,
// unless `withEvents` (Paste pad w/ events: into the pattern shown).
void OxoDrumsEditorViewWin::PastePadFromClipboard(int pad, bool withEvents) {
    const char *title = withEvents ? "Paste pad w/ events" : "Paste pad";
    const std::filesystem::path file = storage::NewestPadClipboardPath();
    std::string contents;
    if (file.empty() || !storage::ReadFile(file, contents) || contents.empty()) {
        ShowAlert(title, "The pad clipboard is empty.");
        return;
    }
    SelectPad(drums_.summary.selectedEngine, pad);
    std::vector<std::uint8_t> bytes(contents.begin(), contents.end());
    if (LoadDrumsDocumentBytes(bytes, nullptr, "the clipboard", withEvents)) {
        ShowLastChanged(withEvents ? "PASTE PAD + EVENTS" : "PASTE PAD", "OK");
    }
}

// ---- Pad drag (mac `handOffPadDrag` / `DrumsPadDragSession`) ------------------------
//
// A press that travels = a SYSTEM drag of the pad's document (the clipboard
// `.oxdpad`, audio embedded) written to a temp file: over another pad of
// THIS editor the release SWAPS them (Alt = COPY; the frame's drop target
// knows the session is ours), elsewhere the file goes (another instance, Oxo
// Simple, Explorer). The pad's note-off comes with the session's end.

namespace {
class PadDragCallback : public VSTGUI::IDragCallback, public VSTGUI::NonAtomicReferenceCounted {
public:
    explicit PadDragCallback(std::function<void()> onEnd) : onEnd_(std::move(onEnd)) {}
    void dragWillBegin(VSTGUI::IDraggingSession *, VSTGUI::CPoint) override {}
    void dragMoved(VSTGUI::IDraggingSession *, VSTGUI::CPoint) override {}
    void dragEnded(VSTGUI::IDraggingSession *, VSTGUI::CPoint, VSTGUI::DragOperation) override {
        if (onEnd_) onEnd_();
    }

private:
    std::function<void()> onEnd_;
};
} // namespace

void OxoDrumsEditorViewWin::BeginPadDrag(int pad) {
    if (frame == nullptr || padsPanel_ == nullptr || padDragSource_ >= 0) return;
    const int slot = drumsmodel::Summary::Slot(drums_.summary.selectedEngine, pad);
    if (slot == drums_.summary.SelectedSlot()) PushPresetBlobNow();
    const std::optional<std::vector<std::uint8_t>> bytes = PadDocumentBytes(slot, nullptr, false, nullptr);
    if (!bytes) {
        ReleasePad(pad);
        return;
    }
    std::string stem = drums_.summary.Pad(pad).name;
    if (stem.empty()) stem = "Pad " + std::to_string(pad + 1);
    for (char &c : stem) if (c == '/' || c == ':' || c == '\\' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = '-';
    std::error_code ec;
    const std::filesystem::path folder = std::filesystem::temp_directory_path(ec) / "OxoDrumsPadDrag";
    std::filesystem::create_directories(folder, ec);
    const std::filesystem::path file = folder / (stem + "." + storage::kPadFileExtension);
    if (!storage::WriteFileAtomic(file, std::string(bytes->begin(), bytes->end()))) {
        ReleasePad(pad);
        return;
    }
    padDragSource_ = pad;
    padDragFile_ = file;
    drums_.padDragSource = pad;
    drums_.padDragCopy = false;
    drums_.dropTargetPad = -1;
    if (drums_.pressedPad == pad) drums_.pressedPad = -1;
    padsPanel_->invalid();
    const std::string path = storage::GenericPath(file);
    auto package = VSTGUI::CDropSource::create(path.c_str(), (std::uint32_t)path.size() + 1, VSTGUI::IDataPackage::kFilePath);
#if defined(__linux__)
    if (!StartLinuxDrag(package, {path}, [this]() { EndPadDrag(); })) EndPadDrag();
#else
    auto callback = VSTGUI::makeOwned<PadDragCallback>([this]() { EndPadDrag(); });
    if (!padsPanel_->doDrag(VSTGUI::DragDescription(package), callback)) EndPadDrag();
#endif
}

// The session is over (dropped on a pad of ours — already handled — or
// anywhere else): the states clear, the pad's note ends.
void OxoDrumsEditorViewWin::EndPadDrag() {
    if (padDragSource_ < 0) return;
    const int pad = padDragSource_;
    padDragSource_ = -1;
    padDragFile_.clear();
    drums_.padDragSource = -1;
    drums_.dropTargetPad = -1;
    drums_.padDragCopy = false;
    if (padsPanel_ != nullptr) padsPanel_->invalid();
    EndPressNote(pad);
}

bool OxoDrumsEditorViewWin::UpdateOwnPadDragTarget(const VSTGUI::CPoint &where, bool copy) {
    if (padDragSource_ < 0) return false;
    const int target = DL::Pads::PadAt(where.x, where.y);
    const int next = target == padDragSource_ ? -1 : target;
    if (drums_.dropTargetPad != next || drums_.padDragCopy != copy) {
        drums_.dropTargetPad = next;
        drums_.padDragCopy = copy;
        if (padsPanel_ != nullptr) padsPanel_->invalid();
    }
    return next >= 0;
}

// Release over a pad of ours: SWAP the two pads or COPY the source over the
// target, then select the target (mac `endPadDrag`).
bool OxoDrumsEditorViewWin::HandleOwnPadDrop(const VSTGUI::CPoint &where, bool copy) {
    if (padDragSource_ < 0) return false;
    const int source = padDragSource_;
    const int target = DL::Pads::PadAt(where.x, where.y);
    if (target < 0 || target == source) return true; // our own window, nothing moves
    const int from = drumsmodel::Summary::Slot(drums_.summary.selectedEngine, source);
    const int to = drumsmodel::Summary::Slot(drums_.summary.selectedEngine, target);
    PushPresetBlobNow();
    if (copy) { if (hooks_.copyPad != nullptr) hooks_.copyPad(hooks_.engine, from, to); }
    else if (hooks_.swapPads != nullptr) hooks_.swapPads(hooks_.engine, from, to);
    AdoptEngineDocumentChanges();
    SelectPad(drums_.summary.selectedEngine, target);
    return true;
}

// ---- Engine tabs --------------------------------------------------------------------

void OxoDrumsEditorViewWin::RenameEngine(int engine) {
    AskPrompt("Rename track", "", "OK", drums_.summary.EngineLabel(engine), [this, engine](const std::string &typed) {
        std::string name = typed;
        const auto notSpace = [](unsigned char c) { return std::isspace(c) == 0; };
        name.erase(name.begin(), std::find_if(name.begin(), name.end(), notSpace));
        name.erase(std::find_if(name.rbegin(), name.rend(), notSpace).base(), name.end());
        if (name.empty() || hooks_.renameEngine == nullptr) return;
        drums_.summary.engines[(std::size_t)engine].name = name;
        hooks_.renameEngine(hooks_.engine, engine, name.c_str());
        AdoptEngineDocumentChanges();
    });
}

// The TRACK menu (an engine = a track in the UI; right-click on a tab):
// Rename / Copy / Paste / Save track as / Initialize; the menu selects the
// track first.
void OxoDrumsEditorViewWin::OpenEngineMenu(int engine, const VSTGUI::CRect &tab) {
    if (dropdown_ == nullptr) return;
    SelectEngine(engine);
    menuEngine_ = engine;
    engineMenuActions_.clear();
    std::vector<winui::DropdownList::Item> items;
    const auto add = [&](const std::string &label, EngineMenuAction action, bool enabled = true) {
        items.push_back({label, false, enabled, /*separator*/ false});
        engineMenuActions_.push_back(action);
    };
    const auto separator = [&]() {
        items.push_back({"", false, false, /*separator*/ true});
        engineMenuActions_.push_back(EngineMenuAction::kNone);
    };
    add("Rename...", EngineMenuAction::kRename);
    separator();
    add("Copy track", EngineMenuAction::kCopy);
    add("Paste track", EngineMenuAction::kPaste, storage::EngineClipboardHasContent());
    add("Save track as...", EngineMenuAction::kSave);
    separator();
    add("Initialize patterns", EngineMenuAction::kInitializeSequencer);
    add("Initialize kit", EngineMenuAction::kInitializeKit);
    add("Initialize track", EngineMenuAction::kInitialize);
    dropdownKind_ = DropdownKind::kEngineMenu;
    winui::DropdownList::Layout layout;
    layout.width = 170.0;
    dropdown_->setAccent(winui::T.dialogAccent);
    dropdown_->show(tab, std::move(items), layout);
}

void OxoDrumsEditorViewWin::CopyEngineToClipboard(int engine) {
    if (engine == drums_.summary.selectedEngine) PushPresetBlobNow();
    const std::optional<std::vector<std::uint8_t>> bytes = EngineDocumentBytes(engine, nullptr, false, nullptr);
    if (!bytes || !storage::WriteFileAtomic(storage::EngineClipboardPath(), std::string(bytes->begin(), bytes->end()))) {
        ShowAlert("Copy track", "Could not write the track to the clipboard.");
        return;
    }
    ShowLastChanged("COPY TRACK", drums_.summary.EngineLabel(engine));
}

// Pastes into `engine` (selected first: a track document loads into the
// SELECTED track, its MIDI channel and level stay).
void OxoDrumsEditorViewWin::PasteEngineFromClipboard(int engine) {
    std::string contents;
    if (!storage::ReadFile(storage::EngineClipboardPath(), contents) || contents.empty()) {
        ShowAlert("Paste track", "The track clipboard is empty.");
        return;
    }
    SelectEngine(engine);
    std::vector<std::uint8_t> bytes(contents.begin(), contents.end());
    if (LoadDrumsDocumentBytes(bytes, nullptr, "the clipboard")) ShowLastChanged("PASTE TRACK", drums_.summary.EngineLabel(engine));
}

// A row name's menu (right-click): the pad's EVENTS (every lane) in the
// pattern shown; selects the pad first (the pads' menu rule).
void OxoDrumsEditorViewWin::OpenSequencerRowMenu(int pad, const VSTGUI::CRect &anchor) {
    if (dropdown_ == nullptr) return;
    SelectPad(drums_.summary.selectedEngine, pad);
    menuSequencerPattern_ = drums_.pattern.index;
    menuSequencerPad_ = pad;
    sequencerMenuActions_.clear();
    std::vector<winui::DropdownList::Item> items;
    const auto add = [&](const std::string &label, SequencerMenuAction action, bool enabled = true) {
        items.push_back({label, false, enabled, /*separator*/ false});
        sequencerMenuActions_.push_back(action);
    };
    add("Copy events", SequencerMenuAction::kCopyPadEvents);
    add("Paste events", SequencerMenuAction::kPastePadEvents, storage::PadEventsClipboardHasContent());
    dropdownKind_ = DropdownKind::kSequencerMenu;
    winui::DropdownList::Layout layout;
    layout.width = 170.0;
    dropdown_->setAccent(winui::T.dialogAccent);
    dropdown_->show(anchor, std::move(items), layout);
}

// A PATTERNS chip's menu (right-click): that pattern, no switch.
void OxoDrumsEditorViewWin::OpenPatternMenu(int index, const VSTGUI::CRect &anchor) {
    if (dropdown_ == nullptr) return;
    menuSequencerPattern_ = index;
    sequencerMenuActions_ = {SequencerMenuAction::kCopyPattern, SequencerMenuAction::kPastePattern,
                             SequencerMenuAction::kClearPattern, SequencerMenuAction::kNone,
                             SequencerMenuAction::kImportMidi, SequencerMenuAction::kExportMidi};
    std::vector<winui::DropdownList::Item> items;
    items.push_back({"Copy pattern", false, true, /*separator*/ false});
    items.push_back({"Paste pattern", false, storage::PatternClipboardHasContent(), /*separator*/ false});
    items.push_back({"Clear pattern", false, true, /*separator*/ false});
    items.push_back({"", false, false, /*separator*/ true});
    items.push_back({"Import MIDI file...", false, true, /*separator*/ false});
    items.push_back({"Export MIDI file...", false, drums_.PatternHasEvents(index), /*separator*/ false});
    dropdownKind_ = DropdownKind::kSequencerMenu;
    winui::DropdownList::Layout layout;
    layout.width = 150.0;
    dropdown_->setAccent(winui::T.dialogAccent);
    dropdown_->show(anchor, std::move(items), layout);
}

// The pattern / a pad's events of the selected track as its clipboard
// document, a FILE under the storage root (cross instance; the mac
// pasteboard's bytes). Not the pad w/ events (CopyPadToClipboard).
void OxoDrumsEditorViewWin::CopySequencerClipboard(int kind, int pattern, int pad) {
    const bool padEvents = kind == OxoDrumsClipboardPadEvents;
    const char *title = padEvents ? "Copy events" : "Copy pattern";
    if (hooks_.sequencerClipboardSize == nullptr) return;
    const std::optional<std::vector<std::uint8_t>> bytes =
        CopyDocumentCache(hooks_.sequencerClipboardSize(hooks_.engine, drums_.summary.selectedEngine, kind, pattern, pad));
    const std::filesystem::path file = padEvents ? storage::PadEventsClipboardPath() : storage::PatternClipboardPath();
    if (!bytes || !storage::WriteFileAtomic(file, std::string(bytes->begin(), bytes->end()))) {
        ShowAlert(title, "Could not write to the clipboard.");
        return;
    }
    ShowLastChanged(padEvents ? "COPY EVENTS" : "COPY PATTERN",
                    padEvents ? drums_.summary.Pad(pad).name : std::to_string(pattern + 1));
}

// Into the same place of the selected track (one undo step; events into the
// pattern shown).
void OxoDrumsEditorViewWin::PasteSequencerClipboard(int kind, int pattern, int pad) {
    const bool padEvents = kind == OxoDrumsClipboardPadEvents;
    const char *title = padEvents ? "Paste events" : "Paste pattern";
    std::string contents;
    const std::filesystem::path file = padEvents ? storage::PadEventsClipboardPath() : storage::PatternClipboardPath();
    if (!storage::ReadFile(file, contents) || contents.empty()) {
        ShowAlert(title, padEvents ? "The events clipboard is empty." : "The pattern clipboard is empty.");
        return;
    }
    if (hooks_.pasteSequencerClipboard == nullptr) return;
    const std::int32_t status = hooks_.pasteSequencerClipboard(
        hooks_.engine, drums_.summary.selectedEngine, kind, pattern, pad,
        reinterpret_cast<const std::uint8_t *>(contents.data()), (std::int32_t)contents.size());
    if (status != 0) {
        ShowAlert(title, status == 1 ? std::string(padEvents ? "The events were" : "The pattern was") +
                                           " copied by a newer version of Oxo Drums."
                                     : std::string("The clipboard holds no ") + (padEvents ? "events." : "pattern."));
        return;
    }
    NoteEngineEdit();
    RefreshDocumentSummary();
    RefreshPattern();
    ShowLastChanged(padEvents ? "PASTE EVENTS" : "PASTE PATTERN",
                    padEvents ? drums_.summary.Pad(pad).name : std::to_string(pattern + 1));
}

// The pattern menu's "Import MIDI file...": the OS dialog, then ImportMidiFile.
void OxoDrumsEditorViewWin::RunImportMidiDialog(int pattern) {
    RunFileDialog(FileDialogMode::kOpenFile, "Import into pattern " + std::to_string(pattern + 1),
                  {}, {}, {{"MIDI file", "mid"}, {"MIDI file", "midi"}},
                  [this, pattern](const std::filesystem::path &path) { ImportMidiFile(path, pattern); });
}

// A Standard MIDI File REPLACES pattern `pattern` of the selected track (the
// menu above, a `.mid` dropped on the sequencer; mac `importMidiFile`): one
// undo step, OxoDrumsMidiImportResult.
bool OxoDrumsEditorViewWin::ImportMidiFile(const std::filesystem::path &file, int pattern) {
    const char *title = "Import MIDI file";
    std::string contents;
    if (!storage::ReadFile(file, contents) || contents.empty()) {
        ShowAlert(title, "The file could not be read.");
        return false;
    }
    if (hooks_.pasteSequencerClipboard == nullptr) return false;
    const std::int32_t result = hooks_.pasteSequencerClipboard(
        hooks_.engine, drums_.summary.selectedEngine, OxoDrumsClipboardMidiFile, pattern, 0,
        reinterpret_cast<const std::uint8_t *>(contents.data()), (std::int32_t)contents.size());
    const int status = OxoDrumsMidiImportStatus(result);
    const int skipped = OxoDrumsMidiImportSkipped(result);
    if (status != 0) {
        ShowAlert(title, status == 2   ? "The file counts SMPTE time, which Oxo Drums cannot read."
                         : status == 3 ? "The file holds no note for the pads."
                                       : "This is not a MIDI file.");
        return false;
    }
    NoteEngineEdit();
    RefreshDocumentSummary();
    RefreshPattern();
    if (skipped > 0) {
        const bool one = skipped == 1;
        ShowAlert(title, std::to_string(skipped) + (one ? " note was" : " notes were") + " left out: no pad for " +
                             (one ? "it" : "them") + ", or past the pattern's 8 bars / 128 steps.");
    }
    ShowLastChanged("IMPORT MIDI", std::to_string(pattern + 1));
    return true;
}

// Pattern `pattern` of the selected track as a MIDI file = what the sequencer
// plays (MidiExport.hpp; mac `patternMidiData`).
std::optional<std::vector<std::uint8_t>> OxoDrumsEditorViewWin::PatternMidiBytes(int pattern) {
    if (hooks_.sequencerClipboardSize == nullptr) return std::nullopt;
    return CopyDocumentCache(hooks_.sequencerClipboardSize(hooks_.engine, drums_.summary.selectedEngine,
                                                           OxoDrumsClipboardMidiFile, pattern, 0));
}

// "Track 1 Pattern 5.mid" (the track's name, file-safe).
std::string OxoDrumsEditorViewWin::PatternMidiFileName(int pattern) const {
    std::string stem = drums_.summary.EngineLabel(drums_.summary.selectedEngine) + " Pattern " + std::to_string(pattern + 1);
    for (char &c : stem) if (c == '/' || c == ':' || c == '\\' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = '-';
    return stem + ".mid";
}

// The pattern menu's "Export MIDI file...": the OS dialog, then the file.
void OxoDrumsEditorViewWin::RunExportMidiDialog(int pattern) {
    RunFileDialog(FileDialogMode::kSaveFile, "Export pattern " + std::to_string(pattern + 1),
                  {}, PatternMidiFileName(pattern), {{"MIDI file", "mid"}},
                  [this, pattern](std::filesystem::path path) {
                      if (!storage::IsMidiFile(path)) path += ".mid";
                      const std::optional<std::vector<std::uint8_t>> bytes = PatternMidiBytes(pattern);
                      if (!bytes || !storage::WriteFileAtomic(path, std::string(bytes->begin(), bytes->end()))) {
                          ShowAlert("Export MIDI file", "The file could not be written.");
                          return;
                      }
                      ShowLastChanged("EXPORT MIDI", std::to_string(pattern + 1));
                  });
}

// ---- Pattern drag (mac `handOffPatternDrag` / `DrumsPatternDragSession`) ------------
//
// A PATTERNS chip pressed and moved = a SYSTEM drag of the pattern as a
// `.mid` (temp file): over another chip of THIS editor the release SWAPS
// them (Alt = COPY; the frame's drop target knows the session is ours),
// elsewhere the file goes (a DAW track, Explorer, another instance).

#if !defined(__linux__)
namespace {
VSTGUI::SharedPointer<VSTGUI::CBitmap> MakePatternDragBitmap() {
    auto off = VSTGUI::COffscreenContext::create(VSTGUI::CPoint(32.0, 32.0), 2.0);
    if (!off) return nullptr;
    off->beginDraw();
    winui::BeginSmoothDraw(off.get());
    off->clearRect(VSTGUI::CRect(0.0, 0.0, 32.0, 32.0));
    if (auto path = VSTGUI::owned(off->createGraphicsPath())) {
        path->beginSubpath(VSTGUI::CPoint(5.0, 2.0));
        path->addLine(VSTGUI::CPoint(20.0, 2.0));
        path->addLine(VSTGUI::CPoint(27.0, 9.0));
        path->addLine(VSTGUI::CPoint(27.0, 30.0));
        path->addLine(VSTGUI::CPoint(5.0, 30.0));
        path->closeSubpath();
        off->setFillColor(VSTGUI::CColor(246, 248, 251, 255));
        off->setFrameColor(VSTGUI::CColor(48, 56, 68, 240));
        off->setLineWidth(1.5);
        off->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathFilled);
        off->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
    }
    if (auto fold = VSTGUI::owned(off->createGraphicsPath())) {
        fold->beginSubpath(VSTGUI::CPoint(20.0, 2.0));
        fold->addLine(VSTGUI::CPoint(20.0, 9.0));
        fold->addLine(VSTGUI::CPoint(27.0, 9.0));
        fold->closeSubpath();
        off->setFillColor(VSTGUI::CColor(214, 222, 232, 255));
        off->setFrameColor(VSTGUI::CColor(48, 56, 68, 240));
        off->setLineWidth(1.2);
        off->drawGraphicsPath(fold, VSTGUI::CDrawContext::kPathFilled);
        off->drawGraphicsPath(fold, VSTGUI::CDrawContext::kPathStroked);
    }
    winui::FillRound(off.get(), VSTGUI::CRect(7.5, 13.0, 24.5, 22.5), 2.0, VSTGUI::CColor(52, 108, 176, 255));
    off->setFont(winui::SystemBold(7.0));
    off->setFontColor(VSTGUI::CColor(255, 255, 255, 255));
    off->drawString("MID", VSTGUI::CRect(7.5, 13.0, 24.5, 22.5), VSTGUI::kCenterText);
    off->setFrameColor(VSTGUI::CColor(120, 132, 148, 220));
    off->setLineWidth(1.2);
    off->drawLine(VSTGUI::CPoint(9.0, 25.5), VSTGUI::CPoint(23.0, 25.5));
    off->endDraw();
    return off->getBitmap();
}
} // namespace
#endif

void OxoDrumsEditorViewWin::BeginPatternDrag(int pattern) {
    if (frame == nullptr || sequencerPanel_ == nullptr || patternDragSource_ >= 0) return;
    const std::optional<std::vector<std::uint8_t>> bytes = PatternMidiBytes(pattern);
    if (!bytes) return;
    std::error_code ec;
    const std::filesystem::path folder = std::filesystem::temp_directory_path(ec) / "OxoDrumsPatternDrag";
    std::filesystem::create_directories(folder, ec);
    const std::filesystem::path file = folder / storage::PathFromUtf8(PatternMidiFileName(pattern));
    if (!storage::WriteFileAtomic(file, std::string(bytes->begin(), bytes->end()))) return;
    patternDragSource_ = pattern;
    drums_.patternDragSource = pattern;
    drums_.dropTargetPattern = -1;
    sequencerPanel_->invalid();
    const std::string path = storage::GenericPath(file);
    auto package = VSTGUI::CDropSource::create(path.c_str(), (std::uint32_t)path.size() + 1, VSTGUI::IDataPackage::kFilePath);
#if defined(__linux__)
    auto dragCursor = [this](VSTGUI::DragOperation op, bool outside) {
        if (outside && op == VSTGUI::DragOperation::None) {
            if (frame != nullptr) frame->setCursor(VSTGUI::kCursorNotAllowed);
            return;
        }
        SetGateCursor(op == VSTGUI::DragOperation::Copy
                          ? winui::DrumsSequencerPanel::kGateCursorFileCopy
                          : winui::DrumsSequencerPanel::kGateCursorFileDrag);
    };
    if (!StartLinuxDrag(package, {path}, [this]() { EndPatternDrag(); }, std::move(dragCursor))) EndPatternDrag();
#else
    auto callback = VSTGUI::makeOwned<PadDragCallback>([this]() { EndPatternDrag(); });
    auto bitmap = MakePatternDragBitmap();
    VSTGUI::DragDescription desc(package, VSTGUI::CPoint(12.0, 12.0), bitmap);
    if (!sequencerPanel_->doDrag(desc, callback)) EndPatternDrag();
#endif
}

void OxoDrumsEditorViewWin::EndPatternDrag() {
    if (patternDragSource_ < 0) return;
    patternDragSource_ = -1;
    drums_.patternDragSource = -1;
    drums_.dropTargetPattern = -1;
    if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
}

// The chip under `where` a pattern drag of ours lands on (-1 = none: not a
// chip, the source itself, the mixer up).
int OxoDrumsEditorViewWin::OwnPatternDragTarget(const VSTGUI::CPoint &where) const {
    if (patternDragSource_ < 0 || drums_.mixerVisible) return -1;
    for (int index = 0; index < drumsmodel::kPatternsPerEngine; ++index) {
        if (DL::Sequencer::PatternButton(index).contains(where.x, where.y)) return index == patternDragSource_ ? -1 : index;
    }
    return -1;
}

bool OxoDrumsEditorViewWin::UpdateOwnPatternDragTarget(const VSTGUI::CPoint &where) {
    const int target = OwnPatternDragTarget(where);
    if (drums_.dropTargetPattern != target) {
        drums_.dropTargetPattern = target;
        if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
    }
    return target >= 0;
}

// Release over another chip of ours: SWAP (a swap touching the pattern shown
// selects the other one, the playing content follows its chip) or COPY
// (mac `dropPattern`).
bool OxoDrumsEditorViewWin::HandleOwnPatternDrop(const VSTGUI::CPoint &where, bool copy) {
    const int source = patternDragSource_;
    const int target = OwnPatternDragTarget(where);
    if (source < 0 || target < 0) return true; // our own window, nothing moves
    drums_.patternTool = drumsmodel::PatternTool::kNone;
    const int current = drums_.pattern.index;
    if (copy) {
        PatternEditSelected(OxoDrumsPatternCopy, source, target);
    } else {
        PatternEditSelected(OxoDrumsPatternSwap, source, target);
        if (source == current) PatternEditSelected(OxoDrumsPatternSelect, target);
        else if (target == current) PatternEditSelected(OxoDrumsPatternSelect, source);
    }
    if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
    return true;
}

// Asks first, always (mac `requestInitializeEngine`). `scope` =
// oxo::drums::EngineInitScope: the whole track, its sequencer or its kit.
void OxoDrumsEditorViewWin::RequestInitializeEngine(int engine, int scope) {
    if (engine < 0 || engine >= drumsmodel::kEngineCount || hooks_.initializeEngine == nullptr) return;
    const std::string label = drums_.summary.EngineLabel(engine);
    std::string title = "Initialize track";
    std::string message = "Reset track " + label + " — its kit, patterns, name and channel — to a new instance's ?";
    if (scope == oxo::drums::kEngineInitSequencer) {
        title = "Initialize patterns";
        message = "Clear the 16 patterns of track " + label + " ? Its kit stays.";
    } else if (scope == oxo::drums::kEngineInitKit) {
        title = "Initialize kit";
        message = "Empty the 16 pads of track " + label + " ? Its patterns stay.";
    }
    AskConfirm(title, message, "Initialize", [this, engine, scope]() {
                   PushPresetBlobNow();
                   hooks_.initializeEngine(hooks_.engine, engine, scope);
                   AdoptEngineDocumentChanges();
                   RefreshPattern();
               });
}

// ENGINE LEVEL (the knob after each tab, -48..12 dB): coalesced in the
// engine's history like SWING, so a drag is one undo step.
void OxoDrumsEditorViewWin::SetEngineLevel(int engine, int db) {
    if (engine < 0 || engine >= drumsmodel::kEngineCount) return;
    db = std::clamp(db, kMasterMinDb, kMasterMaxDb);
    char text[32];
    std::snprintf(text, sizeof(text), "%+d dB", db);
    ShowLastChanged("TRACK " + std::to_string(engine + 1) + " LEVEL", text);
    if (drums_.summary.engines[(std::size_t)engine].levelDb == db) return;
    drums_.summary.engines[(std::size_t)engine].levelDb = db;
    PatternEdit(engine, OxoDrumsPatternSetEngineLevel, db);
}

// ---- Mixer ----------------------------------------------------------------------------

void OxoDrumsEditorViewWin::SetMixerVisible(bool visible) {
    drums_.mixerVisible = visible;
    if (!visible) drums_.trackEqEngine = drums_.delayEqEngine = -1; // hiding the mixer closes its EQ
    ApplyMixerVisibility();
    RefreshDrumsPanels();
}

void OxoDrumsEditorViewWin::ApplyMixerVisibility() {
    const bool visible = drums_.mixerVisible;
    if (sequencerPanel_ != nullptr) sequencerPanel_->setVisible(!visible);
    // The mixer covers the scene bar too (its room for the FX).
    if (sceneBar_ != nullptr) sceneBar_->setVisible(!visible);
    if (mixerPanel_ != nullptr) mixerPanel_->setVisible(visible);
    if (mixerEngineTabs_ != nullptr) mixerEngineTabs_->setVisible(visible);
    for (winui::MiniKnob *knob : mixerEngineLevelKnobs_) {
        if (knob != nullptr) knob->setVisible(visible);
    }
    if (trackEqView_ != nullptr) {
        if (visible && drums_.trackEqEngine >= 0) trackEqView_->show();
        else trackEqView_->hide();
    }
    if (delayEqView_ != nullptr) {
        if (visible && drums_.delayEqEngine >= 0) delayEqView_->show();
        else delayEqView_->hide();
    }
    SyncFxControls();
}

// ---- Track EQ -------------------------------------------------------------------------

void OxoDrumsEditorViewWin::OpenTrackEq(int engine) {
    if (engine < 0 || engine >= drumsmodel::kEngineCount) return;
    if (drums_.trackEqEngine == engine) {
        CloseTrackEq();
        return;
    }
    CloseEqIfOpen();
    drums_.delayEqEngine = -1; // one mixer EQ
    SelectEngine(engine);
    trackEq_.onSettingsChanged = [this](const winui::EqSettings &settings) {
        const int target = drums_.trackEqEngine;
        if (target < 0) return;
        ApplyTrackEqSettings(target, settings.ToConfig());
    };
    trackEq_.onClose = [this]() { CloseTrackEq(); };
    PrepareMixerEq(trackEq_);
    drums_.trackEqEngine = -1; // SyncTrackEq loads it fresh
    const oxo::sampler::EqConfig &eq = drums_.summary.engines[(std::size_t)engine].eq;
    trackEq_.load(winui::EqSettings::FromConfig(eq));
    trackEq_.title = drums_.summary.EngineLabel(engine);
    drums_.trackEqEngine = engine;
    ApplyMixerVisibility();
    RefreshDrumsPanels();
}

void OxoDrumsEditorViewWin::CloseTrackEq() {
    if (drums_.trackEqEngine < 0) return;
    drums_.trackEqEngine = -1;
    ApplyMixerVisibility();
    RefreshDrumsPanels();
}

void OxoDrumsEditorViewWin::ToggleTrackEqPower(int engine) {
    if (engine < 0 || engine >= drumsmodel::kEngineCount) return;
    oxo::sampler::EqConfig next = drums_.summary.engines[(std::size_t)engine].eq;
    next.on = !next.on;
    ShowLastChanged("TRACK " + std::to_string(engine + 1) + " EQ", next.on ? "ON" : "OFF");
    ApplyTrackEqSettings(engine, next);
}

// EQ -> document: the changed parts only (SetEngineEq = ON / gain / LFO,
// SetEngineEqBand per band); several parts (paste, reset) = one EditGroup.
void OxoDrumsEditorViewWin::ApplyTrackEqSettings(int engine, const oxo::sampler::EqConfig &requested) {
    if (hooks_.patternEdit == nullptr || engine < 0 || engine >= drumsmodel::kEngineCount) return;
    oxo::sampler::EqConfig next = requested;
    oxo::sampler::SanitizeEqConfig(next);
    SendEqCommands(engine, next, drums_.summary.engines[(std::size_t)engine].eq, OxoDrumsPatternSetEngineEq,
                   OxoDrumsPatternSetEngineEqLowCut, OxoDrumsPatternSetEngineEqBand);
}

void OxoDrumsEditorViewWin::SendEqCommands(int engine, const oxo::sampler::EqConfig &next, oxo::sampler::EqConfig &current,
                                           int mainCommand, int lowCutCommand, int bandCommand) {
    if (next == current) return;
    struct Command {
        int command, a, b, c, d, e;
    };
    std::vector<Command> commands;
    if (next.on != current.on || next.gainDeciDb != current.gainDeciDb || next.lfoSpeed != current.lfoSpeed
        || next.lfoDepth != current.lfoDepth) {
        commands.push_back({mainCommand, next.on ? 1 : 0, next.gainDeciDb, next.lfoSpeed, next.lfoDepth, 0});
    }
    if (next.lowCutOn != current.lowCutOn || next.lowCutFreqDeciHz != current.lowCutFreqDeciHz) {
        commands.push_back({lowCutCommand, next.lowCutOn ? 1 : 0, next.lowCutFreqDeciHz, 0, 0, 0});
    }
    for (int b = 0; b < oxo::sampler::kEqBandCount; ++b) {
        const oxo::sampler::EqBandConfig &band = next.bands[b];
        if (band == current.bands[b]) continue;
        commands.push_back({bandCommand, b, band.on ? 1 : 0, band.freqDeciHz, band.gainDeciDb, band.qMilli});
    }
    current = next; // optimistic: the summary confirms
    const bool grouped = commands.size() > 1;
    if (grouped) hooks_.patternEdit(hooks_.engine, 0, OxoDrumsPatternEditGroup, OxoDrumsEditGroupBegin, 0, 0, 0, 0);
    for (const Command &c : commands) PatternEdit(engine, c.command, c.a, c.b, c.c, c.d, c.e);
    if (grouped) {
        hooks_.patternEdit(hooks_.engine, 0, OxoDrumsPatternEditGroup, OxoDrumsEditGroupEnd, 0, 0, 0, 0);
        NoteEngineEdit();
    }
}

// Document -> the open EQ: a track change retargets it, the plugin's undo /
// a load moves its settings (no EQ history entry), a rename its title.
void OxoDrumsEditorViewWin::SyncTrackEq() {
    if (drums_.trackEqEngine < 0) return;
    const int engine = drums_.summary.selectedEngine;
    const oxo::sampler::EqConfig &eq = drums_.summary.engines[(std::size_t)engine].eq;
    const winui::EqSettings settings = winui::EqSettings::FromConfig(eq);
    if (engine != drums_.trackEqEngine) {
        drums_.trackEqEngine = engine;
        trackEq_.load(settings);
    } else {
        oxo::sampler::EqConfig shown = trackEq_.settings().ToConfig();
        oxo::sampler::SanitizeEqConfig(shown);
        if (shown != eq) trackEq_.sync(settings);
    }
    trackEq_.title = drums_.summary.EngineLabel(engine);
    if (trackEqView_ != nullptr) trackEqView_->refresh();
}

void OxoDrumsEditorViewWin::PrepareMixerEq(winui::EqModel &model) {
    model.onAnalyzerChanged = [this](bool inOn, bool outOn) { SetEqAnalyzerPreferences(inOn, outOn); };
    model.onCopy = [](const std::string &bytes) { return storage::WriteFileAtomic(storage::EqClipboardPath(), bytes); };
    model.onPaste = []() {
        std::string bytes;
        return storage::ReadFile(storage::EqClipboardPath(), bytes) ? bytes : std::string();
    };
    model.clipboardHasContent = []() { return storage::FileExists(storage::EqClipboardPath()); };
    const storage::Preferences preferences = storage::LoadPreferences();
    model.setAnalyzer(preferences.eqAnalyzerIn, preferences.eqAnalyzerOut);
    if (hooks_.hostSampleRate != nullptr) model.sampleRate = hooks_.hostSampleRate(hooks_.engine);
}

// ---- Delay feedback EQ ----------------------------------------------------------------

std::string OxoDrumsEditorViewWin::DelayEqTitle(int engine) const {
    return drums_.summary.EngineLabel(engine) + " - FX B Delay Feedback";
}

void OxoDrumsEditorViewWin::OpenDelayEq(int engine) {
    if (engine < 0 || engine >= drumsmodel::kEngineCount) return;
    if (drums_.delayEqEngine == engine) {
        CloseDelayEq();
        return;
    }
    CloseEqIfOpen();
    drums_.trackEqEngine = -1; // one mixer EQ
    SelectEngine(engine);
    delayEq_.onSettingsChanged = [this](const winui::EqSettings &settings) {
        const int target = drums_.delayEqEngine;
        if (target < 0) return;
        ApplyDelayEqSettings(target, settings.ToConfig());
    };
    delayEq_.onClose = [this]() { CloseDelayEq(); };
    PrepareMixerEq(delayEq_);
    delayEq_.load(winui::EqSettings::FromConfig(drums_.summary.engines[(std::size_t)engine].fx.delayEq));
    delayEq_.title = DelayEqTitle(engine);
    drums_.delayEqEngine = engine;
    ApplyMixerVisibility();
    RefreshDrumsPanels();
}

void OxoDrumsEditorViewWin::CloseDelayEq() {
    if (drums_.delayEqEngine < 0) return;
    drums_.delayEqEngine = -1;
    ApplyMixerVisibility();
    RefreshDrumsPanels();
}

void OxoDrumsEditorViewWin::ToggleDelayEqPower(int engine) {
    if (engine < 0 || engine >= drumsmodel::kEngineCount) return;
    oxo::sampler::EqConfig next = drums_.summary.engines[(std::size_t)engine].fx.delayEq;
    next.on = !next.on;
    ShowLastChanged("FX B EQ", next.on ? "ON" : "OFF");
    ApplyDelayEqSettings(engine, next);
    if (mixerPanel_ != nullptr) mixerPanel_->invalid();
}

void OxoDrumsEditorViewWin::ApplyDelayEqSettings(int engine, const oxo::sampler::EqConfig &requested) {
    if (hooks_.patternEdit == nullptr || engine < 0 || engine >= drumsmodel::kEngineCount) return;
    oxo::sampler::EqConfig next = requested;
    oxo::sampler::SanitizeEqConfig(next);
    SendEqCommands(engine, next, drums_.summary.engines[(std::size_t)engine].fx.delayEq, OxoDrumsPatternSetDelayEq,
                   OxoDrumsPatternSetDelayEqLowCut, OxoDrumsPatternSetDelayEqBand);
}

// Document -> the open delay EQ (SyncTrackEq's rules).
void OxoDrumsEditorViewWin::SyncDelayEq() {
    if (drums_.delayEqEngine < 0) return;
    const int engine = drums_.summary.selectedEngine;
    const oxo::sampler::EqConfig &eq = drums_.summary.engines[(std::size_t)engine].fx.delayEq;
    const winui::EqSettings settings = winui::EqSettings::FromConfig(eq);
    if (engine != drums_.delayEqEngine) {
        drums_.delayEqEngine = engine;
        delayEq_.load(settings);
    } else {
        oxo::sampler::EqConfig shown = delayEq_.settings().ToConfig();
        oxo::sampler::SanitizeEqConfig(shown);
        if (shown != eq) delayEq_.sync(settings);
    }
    delayEq_.title = DelayEqTitle(engine);
    if (delayEqView_ != nullptr) delayEqView_->refresh();
}

void OxoDrumsEditorViewWin::SetTrackOutput(int engine, int output) {
    if (engine < 0 || engine >= drumsmodel::kEngineCount) return;
    output = std::clamp(output, 0, 7);
    ShowLastChanged("TRACK " + std::to_string(engine + 1) + " OUTPUT", winui::TrackOutputLabel(output));
    if (drums_.summary.engines[(std::size_t)engine].output == output) return;
    drums_.summary.engines[(std::size_t)engine].output = output;
    PatternEdit(engine, OxoDrumsPatternSetEngineOutput, output);
}

// The pads an edit on `pad`'s strip reaches: the selection when the strip is
// in it, the strip alone otherwise.
std::vector<int> OxoDrumsEditorViewWin::MixTargets(int pad) const {
    std::vector<int> targets;
    if (!drums_.InMixerSelection(pad)) return {pad};
    for (int p = 0; p < drumsmodel::kPadsPerEngine; ++p) {
        if (drums_.InMixerSelection(p)) targets.push_back(p);
    }
    return targets;
}

// `SetPadMix` edits of the selected engine's pads (field 0 LEVEL / 1 OUTPUT;
// (pad, value) pairs): the panel merged first (once per LEVEL drag), several
// pads = one undo step, then the panel takes the selected pad's new value
// silently (the document has it; mac bridge `hostedPadMix`).
void OxoDrumsEditorViewWin::ApplyPadMix(int field, const std::vector<std::pair<int, int>> &edits) {
    if (hooks_.patternEdit == nullptr || edits.empty()) return;
    const int engine = drums_.summary.selectedEngine;
    const bool grouped = !padMixGestureOpen_ && edits.size() > 1;
    if (!padMixGestureOpen_) PushPresetBlobNow();
    if (grouped) hooks_.patternEdit(hooks_.engine, engine, OxoDrumsPatternEditGroup, OxoDrumsEditGroupBegin, 0, 0, 0, 0);
    for (const auto &[pad, value] : edits) {
        drumsmodel::PadInfo &info = drums_.summary.engines[(std::size_t)engine].pads[(std::size_t)pad];
        (field == 0 ? info.level : info.output) = value;
        hooks_.patternEdit(hooks_.engine, engine, OxoDrumsPatternSetPadMix, pad, field, value, 0, 0);
        if (pad == drums_.summary.selectedPad) {
            (field == 0 ? selectedSlot().outputLevel : selectedSlot().output) = value;
            RefreshSlotSection();
        }
    }
    if (grouped) hooks_.patternEdit(hooks_.engine, engine, OxoDrumsPatternEditGroup, OxoDrumsEditGroupEnd, 0, 0, 0, 0);
    NoteEngineEdit();
    RefreshDocumentSummary();
}

void OxoDrumsEditorViewWin::BeginMixKnob(int knob, int pad) {
    EndMixKnob();
    mixerLevelStarts_.fill(-1);
    for (int target : MixTargets(pad)) mixerLevelStarts_[(std::size_t)target] = drums_.MixKnobValue(knob, target);
    mixerKnob_ = knob;
    PushPresetBlobNow();
    padMixGestureOpen_ = true;
    if (hooks_.patternEdit != nullptr) {
        hooks_.patternEdit(hooks_.engine, drums_.summary.selectedEngine, OxoDrumsPatternEditGroup, OxoDrumsEditGroupBegin, 0, 0, 0, 0);
    }
    ShowMixKnobReadout(knob, pad, drums_.MixKnobValue(knob, pad));
}

// The dragged row at `value`: every target moved by the same amount.
void OxoDrumsEditorViewWin::ChangeMixKnob(int pad, int value) {
    if (!padMixGestureOpen_ || mixerKnob_ < 0 || mixerLevelStarts_[(std::size_t)pad] < 0) return;
    const int delta = value - mixerLevelStarts_[(std::size_t)pad];
    std::vector<std::pair<int, int>> edits;
    for (int p = 0; p < drumsmodel::kPadsPerEngine; ++p) {
        if (mixerLevelStarts_[(std::size_t)p] < 0) continue;
        const int next = std::clamp(mixerLevelStarts_[(std::size_t)p] + delta, 0, 100);
        if (next != drums_.MixKnobValue(mixerKnob_, p)) edits.emplace_back(p, next);
    }
    ShowMixKnobReadout(mixerKnob_, pad, std::clamp(value, 0, 100));
    SetMixKnobValues(mixerKnob_, edits);
}

void OxoDrumsEditorViewWin::EndMixKnob() {
    if (!padMixGestureOpen_) return;
    padMixGestureOpen_ = false;
    mixerKnob_ = -1;
    if (hooks_.patternEdit != nullptr) {
        hooks_.patternEdit(hooks_.engine, drums_.summary.selectedEngine, OxoDrumsPatternEditGroup, OxoDrumsEditGroupEnd, 0, 0, 0, 0);
    }
    NoteEngineEdit();
}

void OxoDrumsEditorViewWin::NudgeMixKnob(int knob, int pad, int steps) {
    std::vector<std::pair<int, int>> edits;
    for (int target : MixTargets(pad)) edits.emplace_back(target, std::clamp(drums_.MixKnobValue(knob, target) + steps, 0, 100));
    SetMixKnobValues(knob, edits);
    ShowMixKnobReadout(knob, pad, drums_.MixKnobValue(knob, pad));
}

void OxoDrumsEditorViewWin::ResetMixKnob(int knob, int pad) {
    const int value = knob == 0 ? 100 : 0;
    std::vector<std::pair<int, int>> edits;
    for (int target : MixTargets(pad)) edits.emplace_back(target, value);
    SetMixKnobValues(knob, edits);
    ShowMixKnobReadout(knob, pad, value);
}

void OxoDrumsEditorViewWin::ShowMixKnobReadout(int knob, int pad, int value) {
    const std::string name = "PAD " + std::to_string(pad + 1)
        + (knob == 0 ? std::string(" LEVEL") : std::string(" > FX ") + winui::kFxLetters[std::clamp(knob - 1, 0, 2)]);
    ShowLastChanged(name, std::to_string(value));
}

void OxoDrumsEditorViewWin::SetMixKnobValues(int knob, const std::vector<std::pair<int, int>> &edits) {
    if (knob == 0) ApplyPadMix(0, edits);
    else ApplyPadSends(knob - 1, edits);
}

// `SetPadSend` edits of the selected engine's pads ((pad, value) pairs):
// several = one undo step unless a drag holds one open.
void OxoDrumsEditorViewWin::ApplyPadSends(int fx, const std::vector<std::pair<int, int>> &edits) {
    if (hooks_.patternEdit == nullptr || edits.empty() || fx < 0 || fx >= oxo::sampler::kFxCount) return;
    const int engine = drums_.summary.selectedEngine;
    oxo::sampler::KitFxConfig &kit = drums_.summary.engines[(std::size_t)engine].fx;
    std::vector<std::pair<int, int>> changed;
    for (const auto &[pad, value] : edits) {
        if (kit.sends[(std::size_t)pad][fx] != value) changed.emplace_back(pad, value);
    }
    if (changed.empty()) return;
    const bool grouped = !padMixGestureOpen_ && changed.size() > 1;
    PushPresetBlobNow();
    if (grouped) hooks_.patternEdit(hooks_.engine, engine, OxoDrumsPatternEditGroup, OxoDrumsEditGroupBegin, 0, 0, 0, 0);
    for (const auto &[pad, value] : changed) {
        kit.sends[(std::size_t)pad][fx] = value; // optimistic: the summary confirms
        hooks_.patternEdit(hooks_.engine, engine, OxoDrumsPatternSetPadSend, pad, fx, value, 0, 0);
    }
    if (grouped) hooks_.patternEdit(hooks_.engine, engine, OxoDrumsPatternEditGroup, OxoDrumsEditGroupEnd, 0, 0, 0, 0);
    NoteEngineEdit();
    RefreshDocumentSummary();
}

// ---- Send effects ---------------------------------------------------------------------

void OxoDrumsEditorViewWin::SetKitFx(int fx, int param, int value) {
    if (fx < 0 || fx >= oxo::sampler::kFxCount || param < 0 || param >= oxo::sampler::kFxParamCount) return;
    const int engine = drums_.summary.selectedEngine;
    value = oxo::sampler::ClampFxParam(fx, param, value);
    int &stored = drums_.summary.engines[(std::size_t)engine].fx.params[fx][param];
    if (stored == value) return;
    stored = value; // optimistic: the summary confirms
    PushPresetBlobNow();
    PatternEdit(engine, OxoDrumsPatternSetKitFx, fx, param, value);
    SyncFxControls();
    if (mixerPanel_ != nullptr) mixerPanel_->invalid();
}

// The FX sections' knobs (the sampler's Knob in the FX colour, the cross
// sends' MiniKnob tinted with the TARGET's), laid over the mixer panel.
void OxoDrumsEditorViewWin::BuildFxControls() {
    using namespace winui;
    namespace M = DL::Mixer;
    for (int fx = 0; fx < oxo::sampler::kFxCount; ++fx) {
        for (int index = 0; index < 8 && kFxKnobParams[fx][index] >= 0; ++index) {
            const int param = kFxKnobParams[fx][index];
            if (fx == oxo::sampler::kFxPhaser && param == oxo::sampler::kPhaserStages) continue; // the panel's menu
            const oxo::sampler::FxParamSpec &spec = oxo::sampler::kFxParamSpecs[fx][param];
            VSTGUI::CRect r = M::FxKnob(fx, index).rect();
            r.left -= Knob::kOverflowInset;
            r.right += Knob::kOverflowInset;
            r.bottom += 1.2;
            const int span = spec.max - spec.min + 1;
            auto *knob = new Knob(r, this, kTagFxBase + fx * 16 + param, (float)spec.min, (float)spec.max, kFxColors[fx],
                                  Hex(0x101012), FxParamName(fx, param), span <= 11 ? span : 11);
            knob->setDefaultValue(spec.def);
            fxKnobs_[fx][index] = knob;
            frame->addView(knob);
        }
        int slot = 0;
        for (int target = 0; target < oxo::sampler::kFxCount; ++target) {
            if (target == fx) continue;
            auto *knob = new MiniKnob(M::FxCrossKnob(fx, slot).rect(), this,
                                      kTagFxBase + fx * 16 + oxo::sampler::kFxParamSendTo + target, 0, 100);
            knob->setTint(kFxColors[target]);
            knob->setDefaultValue(0);
            fxCrossKnobs_[fx][slot++] = knob;
            frame->addView(knob);
        }
    }
    fxDelayTimeSync_ = -1;
    SyncFxControls();
}

void OxoDrumsEditorViewWin::SyncFxControls() {
    using namespace winui;
    const oxo::sampler::KitFxConfig &kit = drums_.KitFx();
    const bool visible = drums_.mixerVisible && !drums_.MixerEqOpen();
    for (int fx = 0; fx < oxo::sampler::kFxCount; ++fx) {
        for (int index = 0; index < 8; ++index) {
            Knob *knob = fxKnobs_[fx][index];
            if (knob == nullptr) continue;
            const int param = kFxKnobParams[fx][index];
            int value = kit.params[fx][param];
            if (fx == oxo::sampler::kFxDelay && param == oxo::sampler::kDelayTimeMs) {
                // TIME follows SYNC: a division, or ms through the exponential knob.
                const int sync = kit.params[fx][oxo::sampler::kDelaySync] != 0 ? 1 : 0;
                if (sync != fxDelayTimeSync_) {
                    fxDelayTimeSync_ = sync;
                    knob->setMin(0.0f);
                    knob->setMax(sync ? (float)(oxo::sampler::kDelayDivisionCount - 1) : (float)kDelayTimeKnobMax);
                    knob->setDefaultValue(sync ? oxo::sampler::kFxParamSpecs[fx][oxo::sampler::kDelayDivision].def
                                               : DelayTimeKnobForMs(oxo::sampler::kFxParamSpecs[fx][param].def));
                }
                // A knob position already playing these ms stays (several round to one).
                const int current = (int)std::lround(knob->getValue());
                value = sync ? kit.params[fx][oxo::sampler::kDelayDivision]
                             : DelayTimeMsForKnob(current) == value ? current : DelayTimeKnobForMs(value);
            }
            if ((int)std::lround(knob->getValue()) != value) {
                knob->setValue((float)value);
                knob->invalid();
            }
            if (knob->isVisible() != visible) knob->setVisible(visible);
        }
        int slot = 0;
        for (int target = 0; target < oxo::sampler::kFxCount; ++target) {
            if (target == fx) continue;
            MiniKnob *knob = fxCrossKnobs_[fx][slot++];
            if (knob == nullptr) continue;
            const int value = kit.params[fx][oxo::sampler::kFxParamSendTo + target];
            if ((int)std::lround(knob->getValue()) != value) {
                knob->setValue((float)value);
                knob->invalid();
            }
            if (knob->isVisible() != visible) knob->setVisible(visible);
        }
    }
}

// M / S on the strips (the sequencer columns' gesture): the pressed strip's
// targets take its new state, every strip the drag then crosses takes it
// too (its selection with it); one undo step, closed by the mixer's
// onToggleEnd.
bool OxoDrumsEditorViewWin::BeginMixToggle(int pad, bool mute) {
    const drumsmodel::PadInfo &info = drums_.summary.Pad(pad);
    const bool next = mute ? !info.mute : !info.solo;
    EditGroup(OxoDrumsEditGroupBegin);
    PaintMixToggle(pad, mute, next);
    return next;
}

void OxoDrumsEditorViewWin::PaintMixToggle(int pad, bool mute, bool on) {
    for (int target : MixTargets(pad)) {
        drumsmodel::PadInfo &t = drums_.summary.engines[(std::size_t)drums_.summary.selectedEngine].pads[(std::size_t)target];
        if ((mute ? t.mute : t.solo) == on) continue;
        (mute ? t.mute : t.solo) = on;
        PatternEditSelected(mute ? OxoDrumsPatternSetPadMute : OxoDrumsPatternSetPadSolo, target, on ? 1 : 0);
    }
}

// A track's (engine >= 0) or a pad strip's OUTPUT list: MASTER / TRACK, OUT 1..7.
void OxoDrumsEditorViewWin::OpenMixerOutputMenu(int engine, int pad, const VSTGUI::CRect &anchor) {
    if (dropdown_ == nullptr) return;
    const int current = engine >= 0 ? drums_.summary.engines[(std::size_t)engine].output : drums_.MixOutput(pad);
    std::vector<winui::DropdownList::Item> items;
    for (int output = 0; output <= 7; ++output) {
        items.push_back({engine >= 0 ? winui::TrackOutputLabel(output) : winui::PadOutputLabel(output), output == current});
    }
    mixerMenuEngine_ = engine;
    mixerMenuPad_ = pad;
    dropdownKind_ = DropdownKind::kMixerOutput;
    winui::DropdownList::Layout layout;
    layout.width = 110.0;
    dropdown_->setAccent(winui::T.dialogAccent);
    dropdown_->show(anchor, std::move(items), layout);
}

void OxoDrumsEditorViewWin::SyncPanelPadMixFromSummary() {
    const drumsmodel::PadInfo &info = drums_.summary.Pad(drums_.summary.selectedPad);
    auto &slot = selectedSlot();
    if (slot.outputLevel == info.level && slot.output == info.output) return;
    slot.outputLevel = info.level;
    slot.output = info.output;
    RefreshSlotSection();
}

void OxoDrumsEditorViewWin::SyncPanelSlotParamsFromEngine() {
    if (hooks_.presetBlobSize == nullptr || hooks_.copyPresetBlob == nullptr) {
        SyncPanelPadMixFromSummary();
        return;
    }
    const std::int32_t size = hooks_.presetBlobSize(hooks_.engine);
    if (size <= 0) {
        SyncPanelPadMixFromSummary();
        return;
    }
    std::vector<std::uint8_t> blob((std::size_t)size);
    const std::int32_t copied = hooks_.copyPresetBlob(hooks_.engine, blob.data(), size);
    if (copied <= 0) {
        SyncPanelPadMixFromSummary();
        return;
    }
    blob.resize((std::size_t)copied);
    std::string unsupported;
    oxo::sampler::SamplePresetDoc loaded;
    if (oxo::sampler::DecodeSamplePreset(blob.data(), blob.size(), loaded, unsupported) !=
        oxo::sampler::SamplePresetDecodeStatus::kSuccess) {
        SyncPanelPadMixFromSummary();
        return;
    }
    auto &slot = selectedSlot();
    auto savedData = std::move(slot.sampleData);
    auto savedLayers = std::move(slot.sampleLayers);
    slot = loaded.slots[0];
    if (slot.sampleData.empty() && !savedData.empty()) slot.sampleData = std::move(savedData);
    if (slot.sampleLayers.empty() && !savedLayers.empty()) slot.sampleLayers = std::move(savedLayers);
    drums_.selectedPadLevel = slot.outputLevel;
    drums_.selectedPadOutput = slot.output;
    ReportParameterEdits(/*silent*/ true);
    RefreshSlotSection();
    RefreshWaveform();
}

// ---- Sequencer ------------------------------------------------------------------------

void OxoDrumsEditorViewWin::SetGate(int pad, int step, bool on) {
    if (pad < 0 || pad >= drumsmodel::kPadsPerEngine || step < 0 || step >= drumsmodel::kStepCount) return;
    if (drums_.lastStepMode != drumsmodel::LastStepMode::kOff) {
        ApplyLastStepMode(pad, drumsmodel::kLaneGate, step + 1);
        return;
    }
    const int value = on ? 1 : 0;
    drumsmodel::Lane &gate = drums_.pattern.pads[(std::size_t)pad][drumsmodel::kLaneGate];
    if (gate.steps[(std::size_t)step] == value) return;
    gate.steps[(std::size_t)step] = value; // optimistic; the engine re-reads
    if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
    PatternEditSelected(OxoDrumsPatternSetStep, drums_.pattern.index, pad, drumsmodel::kLaneGate, step, value);
}

void OxoDrumsEditorViewWin::SetLaneValue(int pad, int lane, int step, int value) {
    if (pad < 0 || pad >= drumsmodel::kPadsPerEngine || step < 0 || step >= drumsmodel::kStepCount) return;
    if (drums_.lastStepMode != drumsmodel::LastStepMode::kOff) {
        ApplyLastStepMode(pad, lane, step + 1);
        return;
    }
    const drumsmodel::LaneRange range = drumsmodel::LaneRangeOf(lane);
    const int clamped = std::clamp(value, range.lo, range.hi);
    drumsmodel::Lane &target = drums_.pattern.pads[(std::size_t)pad][lane];
    if (target.steps[(std::size_t)step] == clamped) return;
    target.steps[(std::size_t)step] = clamped;
    if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
    PatternEditSelected(OxoDrumsPatternSetStep, drums_.pattern.index, pad, lane, step, clamped);
}

// Gate grid tools: one cell as is (no last-step mode), optimistic.
void OxoDrumsEditorViewWin::WriteCell(int pad, int lane, int step, int value) {
    if (pad < 0 || pad >= drumsmodel::kPadsPerEngine || step < 0 || step >= drumsmodel::kStepCount) return;
    const drumsmodel::LaneRange range = drumsmodel::LaneRangeOf(lane);
    const int clamped = std::clamp(value, range.lo, range.hi);
    drumsmodel::Lane &target = drums_.pattern.pads[(std::size_t)pad][lane];
    if (target.steps[(std::size_t)step] == clamped) return;
    target.steps[(std::size_t)step] = clamped;
    PatternEditSelected(OxoDrumsPatternSetStep, drums_.pattern.index, pad, lane, step, clamped);
}

// POSITION's "Spread on N bars": the pad plays its `count` slices in a row
// over the first `steps` steps — slice k on the k-th of `count` evenly spread
// steps (rounded), each note held up to the next one, the other notes of
// those steps cleared, every lane of the pad `steps` long. One undo step.
void OxoDrumsEditorViewWin::SpreadSlices(int pad, int count, int steps) {
    if (pad < 0 || pad >= drumsmodel::kPadsPerEngine || count <= 0 || count > steps || steps > drumsmodel::kStepCount) return;
    std::vector<int> starts((std::size_t)count + 1);
    for (int slice = 0; slice <= count; ++slice) starts[(std::size_t)slice] = (slice * steps * 2 + count) / (count * 2);
    std::vector<int> gates((std::size_t)steps, 0);
    for (int slice = 0; slice < count; ++slice) {
        gates[(std::size_t)starts[(std::size_t)slice]] = starts[(std::size_t)slice + 1] - starts[(std::size_t)slice];
    }
    if (editGroupOpen_) EditGroup(OxoDrumsEditGroupEnd);
    EditGroup(OxoDrumsEditGroupBegin);
    for (int step = 0; step < steps; ++step) WriteCell(pad, drumsmodel::kLaneGate, step, gates[(std::size_t)step]);
    for (int slice = 0; slice < count; ++slice) {
        WriteCell(pad, drumsmodel::kLanePosition, starts[(std::size_t)slice], slice + 1);
    }
    SetLastStep(pad, -1, steps);
    EditGroup(OxoDrumsEditGroupEnd);
    if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
}

// A gate grid gesture = ONE undo step (engine EditGroup); flush / end push
// the deferred snapshot and re-read the summary + pattern.
void OxoDrumsEditorViewWin::EditGroup(int phase) {
    if (phase == OxoDrumsEditGroupBegin) editGroupOpen_ = true;
    if (phase == OxoDrumsEditGroupEnd) editGroupOpen_ = false;
    PatternEditSelected(OxoDrumsPatternEditGroup, phase);
}

#if defined(_WIN32) || defined(__linux__)
namespace {

using NativeGateCursor = void *;

// A monochrome 32 x 32 cursor rasterized from a shape test (0 = outside,
// 1 = white, 2 = black): the shape's edge is black, its inside as tested.
NativeGateCursor MakeShapeCursor(const std::function<int(double, double)> &shape, int hotX, int hotY) {
    constexpr int kSize = 32;
    auto at = [&](int x, int y) { return x >= 0 && y >= 0 && x < kSize && y < kSize ? shape(x + 0.5, y + 0.5) : 0; };
#if defined(_WIN32)
    BYTE andPlane[kSize * kSize / 8];
    BYTE xorPlane[kSize * kSize / 8];
    std::memset(andPlane, 0xFF, sizeof andPlane);
    std::memset(xorPlane, 0x00, sizeof xorPlane);
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const int value = at(x, y);
            if (value == 0) continue;
            const bool edge = at(x - 1, y) == 0 || at(x + 1, y) == 0 || at(x, y - 1) == 0 || at(x, y + 1) == 0;
            const int index = (y * kSize + x) / 8;
            const BYTE bit = (BYTE)(0x80 >> (x % 8));
            andPlane[index] = (BYTE)(andPlane[index] & ~bit);
            if (!edge && value == 1) xorPlane[index] = (BYTE)(xorPlane[index] | bit);
        }
    }
    return (NativeGateCursor)CreateCursor(GetModuleHandleW(nullptr), hotX, hotY, kSize, kSize, andPlane, xorPlane);
#else
    uint8_t pixels[kSize * kSize];
    std::memset(pixels, 0, sizeof pixels);
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const int value = at(x, y);
            if (value == 0) continue;
            const bool edge = at(x - 1, y) == 0 || at(x + 1, y) == 0 || at(x, y - 1) == 0 || at(x, y + 1) == 0;
            pixels[y * kSize + x] = (!edge && value == 1) ? 1u : 2u;
        }
    }
    const uint32_t cid = VSTGUI::X11::oxoCreateShapeCursor(pixels, kSize, (uint16_t)hotX, (uint16_t)hotY);
    return reinterpret_cast<NativeGateCursor>(static_cast<std::uintptr_t>(cid));
#endif
}

bool InsidePolygon(const std::vector<std::pair<double, double>> &points, double x, double y) {
    bool inside = false;
    for (std::size_t i = 0, j = points.size() - 1; i < points.size(); j = i++) {
        const double xi = points[i].first, yi = points[i].second, xj = points[j].first, yj = points[j].second;
        if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) inside = !inside;
    }
    return inside;
}

double DistToSegment(double px, double py, double ax, double ay, double bx, double by) {
    const double dx = bx - ax, dy = by - ay;
    const double len2 = dx * dx + dy * dy;
    const double t = len2 > 0.0 ? std::clamp(((px - ax) * dx + (py - ay) * dy) / len2, 0.0, 1.0) : 0.0;
    return std::hypot(px - (ax + dx * t), py - (ay + dy * t));
}

// Tilted 45-degree pencil pointing bottom-left, hot spot at the lead tip.
NativeGateCursor MakePencilCursor() {
    return MakeShapeCursor([](double x, double y) {
        constexpr double tipX = 5.0, tipY = 26.0, k = 0.70710678118654752;
        const double u = ((x - tipX) - (y - tipY)) * k;
        const double v = ((x - tipX) + (y - tipY)) * k;
        if (u < 0.0 || u > 23.0) return 0;
        if (u < 5.5) {
            if (std::abs(v) > u * (2.6 / 5.5)) return 0;
            return u < 2.2 ? 2 : 1;
        }
        if (u > 21.0) {
            return std::hypot(u - 21.0, v) <= 2.6 ? 1 : 0;
        }
        if (std::abs(v) > 2.6) return 0;
        return (u >= 18.2 && u <= 19.8) ? 2 : 1;
    }, 5, 26);
}

// Open grab hand: spread fingers + thumb, hot spot at palm centre.
NativeGateCursor MakeOpenHandCursor() {
    return MakeShapeCursor([](double x, double y) {
        const bool f1 = DistToSegment(x, y, 10.6, 8.0, 11.4, 15.5) <= 1.55;
        const bool f2 = DistToSegment(x, y, 14.2, 6.2, 14.4, 15.0) <= 1.55;
        const bool f3 = DistToSegment(x, y, 17.8, 7.0, 17.6, 15.0) <= 1.55;
        const bool f4 = DistToSegment(x, y, 21.2, 10.2, 20.4, 16.5) <= 1.45;
        const bool thumb = DistToSegment(x, y, 6.8, 15.2, 10.8, 20.0) <= 1.65;
        const bool palm = x >= 10.2 && x <= 21.5 && y >= 14.8 && y <= 23.5
            && std::hypot((x - 15.8) / 5.8, (y - 19.2) / 5.0) <= 1.05;
        const bool wrist = x >= 11.8 && x <= 20.2 && y >= 22.0 && y <= 25.0;
        if (!(f1 || f2 || f3 || f4 || thumb || palm || wrist)) return 0;
        if (y >= 9.0 && y <= 14.6) {
            if (std::abs(x - 12.5) < 0.55 || std::abs(x - 16.0) < 0.55 || std::abs(x - 19.5) < 0.55) return 2;
        }
        return 1;
    }, 16, 16);
}

// Closed grab hand (curled fist), hot spot at centre.
NativeGateCursor MakeClosedHandCursor() {
    return MakeShapeCursor([](double x, double y) {
        const bool k1 = DistToSegment(x, y, 11.0, 12.2, 11.2, 16.0) <= 1.8;
        const bool k2 = DistToSegment(x, y, 14.2, 11.4, 14.2, 16.0) <= 1.8;
        const bool k3 = DistToSegment(x, y, 17.4, 11.6, 17.4, 16.0) <= 1.8;
        const bool k4 = DistToSegment(x, y, 20.4, 12.6, 20.2, 16.5) <= 1.7;
        const bool thumb = DistToSegment(x, y, 8.6, 15.6, 11.2, 19.4) <= 1.65;
        const bool palm = x >= 10.0 && x <= 21.8 && y >= 14.0 && y <= 22.4
            && std::hypot((x - 15.9) / 6.0, (y - 18.2) / 4.8) <= 1.05;
        const bool wrist = x >= 11.8 && x <= 20.0 && y >= 21.0 && y <= 24.0;
        if (!(k1 || k2 || k3 || k4 || thumb || palm || wrist)) return 0;
        if (y >= 11.5 && y <= 15.5) {
            if (std::abs(x - 12.6) < 0.55 || std::abs(x - 15.8) < 0.55 || std::abs(x - 18.9) < 0.55) return 2;
        }
        return 1;
    }, 16, 16);
}

// An eraser tilted 45 degrees (white body, black rubber end), hot spot at
// the rubber's tip.
NativeGateCursor MakeEraserCursor() {
    return MakeShapeCursor([](double x, double y) {
        const double cx = 17.0, cy = 14.0, k = 0.70710678118654752;
        const double u = ((x - cx) - (y - cy)) * k; // along the body (towards the top-right)
        const double v = ((x - cx) + (y - cy)) * k;
        if (std::abs(u) > 11.0 || std::abs(v) > 5.0) return 0;
        return u < -4.0 ? 2 : 1;
    }, 9, 22);
}

// The arrow with a "+" box: the copy cursor.
NativeGateCursor MakeCopyCursor() {
    static const std::vector<std::pair<double, double>> arrow = {
        {1, 1}, {1, 18}, {5, 14}, {8, 21}, {11, 20}, {8, 13}, {13, 13}};
    return MakeShapeCursor([](double x, double y) {
        if (x >= 15 && x <= 26 && y >= 17 && y <= 28) {
            const bool plus = (x >= 19.5 && x <= 21.5 && y >= 19 && y <= 26) || (y >= 21.5 && y <= 23.5 && x >= 17 && x <= 24);
            return plus ? 2 : 1;
        }
        return InsidePolygon(arrow, x, y) ? 1 : 0;
    }, 1, 1);
}

// NOTE LENGTH (Live's): "[" over a note's start, "]" over its end, a black
// bracket in a white band (black rim), hot spot on the bar (= the edge).
NativeGateCursor MakeBracketCursor(bool end) {
    const double bar = end ? 15.0 : 17.0;   // the bar's left x (2 px wide)
    const double tipX = end ? 12.0 : 17.0;  // the serifs' left x (5 px wide)
    auto core = [=](double x, double y, double grow) {
        const bool inBar = x >= bar - grow && x < bar + 2 + grow && y >= 9 - grow && y < 23 + grow;
        const bool inSerif = x >= tipX - grow && x < tipX + 5 + grow
            && ((y >= 9 - grow && y < 11 + grow) || (y >= 21 - grow && y < 23 + grow));
        return inBar || inSerif;
    };
    return MakeShapeCursor([=](double x, double y) {
        if (core(x, y, 0.0)) return 2;
        return core(x, y, 2.0) ? 1 : 0;
    }, (int)bar + (end ? 1 : 0), 16);
}

// Magnifying glass (mac `AudioEditorPointerBridge.Host.zoomCursor`): white ring
// and 45-degree handle with black rim and transparent lens interior, hot spot
// at the lens centre.
NativeGateCursor MakeZoomCursor() {
    return MakeShapeCursor([](double x, double y) {
        constexpr double cx = 12.5, cy = 12.5, k = 0.70710678118654752;
        const double dx = x - cx, dy = y - cy;
        const double d = std::hypot(dx, dy);
        if (d >= 4.4 && d <= 7.7) return 1;
        const double u = (dx + dy) * k;
        const double v = (dx - dy) * k;
        if (u >= 6.8 && u <= 15.0 && std::abs(v) <= 1.95) return 1;
        if (std::hypot(u - 15.0, v) <= 1.95) return 1;
        return 0;
    }, 12, 12);
}

// Pointer arrow + folded-corner file icon (and optional "+" copy badge):
// pattern drag cursor matching macOS's file / file + "+" feedback.
NativeGateCursor MakeFileDragCursor(bool withPlus) {
    static const std::vector<std::pair<double, double>> arrow = {
        {1, 1}, {1, 18}, {5, 14}, {8, 21}, {11, 20}, {8, 13}, {13, 13}};
    return MakeShapeCursor([withPlus](double x, double y) {
        if (withPlus && x >= 19.0 && x <= 30.0 && y >= 2.0 && y <= 13.0) {
            const bool plus = (x >= 23.5 && x <= 25.5 && y >= 4.0 && y <= 11.0)
                           || (y >= 6.5 && y <= 8.5 && x >= 21.0 && x <= 28.0);
            return plus ? 2 : 1;
        }
        if (x >= 13.0 && x <= 27.0 && y >= 14.0 && y <= 30.0) {
            const double dx = x - 22.0, dy = y - 14.0;
            if (dx > 0.0 && dy < 5.0 && dx > dy + 0.5) return 0;
            if ((x >= 21.5 && x <= 22.5 && y <= 19.5) || (y >= 18.5 && y <= 19.5 && x >= 21.5)) return 2;
            if (x >= 16.0 && x <= 24.0 && (std::abs(y - 22.0) <= 0.65 || std::abs(y - 24.5) <= 0.65
                                           || std::abs(y - 27.0) <= 0.65)) return 2;
            return 1;
        }
        return InsidePolygon(arrow, x, y) ? 1 : 0;
    }, 1, 1);
}

#if defined(__linux__)
NativeGateCursor LoadLinuxNamedOrFallback(std::initializer_list<const char *> names,
                                          const std::function<NativeGateCursor()> &fallback) {
    std::vector<const char *> list(names.begin(), names.end());
    const uint32_t id = VSTGUI::X11::oxoLoadNamedCursor(list.data(), list.size());
    if (id != 0) return reinterpret_cast<NativeGateCursor>(static_cast<std::uintptr_t>(id));
    return fallback();
}
#endif

} // namespace
#endif

// The gate grid's pointer (DrumsSequencerPanel::GateCursor): VSTGUI's
// cursors where they exist, our own pencil / hand / eraser / copy / bracket /
// zoom cursors otherwise.
void OxoDrumsEditorViewWin::SetGateCursor(int cursor) {
    if (frame == nullptr) return;
    using P = winui::DrumsSequencerPanel;
    auto applyStandard = [this](VSTGUI::CCursorType type) {
        frame->setCursor(type);
#if defined(_WIN32)
        if (auto *platform = frame->getPlatformFrame()) {
            if (HWND window = (HWND)platform->getPlatformRepresentation()) {
                if (HCURSOR cur = (HCURSOR)GetClassLongPtrW(window, GCLP_HCURSOR)) ::SetCursor(cur);
            }
        }
#endif
    };
    switch (cursor) {
        case P::kGateCursorSelect: applyStandard(VSTGUI::kCursorCrosshair); return;
        case P::kGateCursorVelocity: applyStandard(VSTGUI::kCursorVSize); return;
#if !defined(_WIN32) && !defined(__linux__)
        case P::kGateCursorPencil:
        case P::kGateCursorMove:
        case P::kGateCursorMoveDrag:
        case P::kGateCursorZoom:
        case P::kGateCursorEraser:
        case P::kGateCursorCopy:
        case P::kGateCursorResizeStart:
        case P::kGateCursorResizeEnd:
        case P::kGateCursorFileDrag:
        case P::kGateCursorFileCopy: frame->setCursor(VSTGUI::kCursorDefault); return; // the mac syntax build
#else
        case P::kGateCursorPencil:
        case P::kGateCursorMove:
        case P::kGateCursorMoveDrag:
        case P::kGateCursorZoom:
        case P::kGateCursorEraser:
        case P::kGateCursorCopy:
        case P::kGateCursorResizeStart:
        case P::kGateCursorResizeEnd:
        case P::kGateCursorFileDrag:
        case P::kGateCursorFileCopy: {
            void *&slot = cursor == P::kGateCursorPencil       ? gatePencilCursor_
                : cursor == P::kGateCursorMove                 ? gateMoveCursor_
                : cursor == P::kGateCursorMoveDrag             ? gateMoveDragCursor_
                : cursor == P::kGateCursorZoom                 ? gateZoomCursor_
                : cursor == P::kGateCursorEraser               ? gateEraserCursor_
                : cursor == P::kGateCursorCopy                 ? gateCopyCursor_
                : cursor == P::kGateCursorResizeStart          ? gateResizeStartCursor_
                : cursor == P::kGateCursorResizeEnd            ? gateResizeEndCursor_
                : cursor == P::kGateCursorFileDrag             ? gateFileDragCursor_
                                                               : gateFileCopyCursor_;
            if (slot == nullptr) {
#if defined(__linux__)
                slot = cursor == P::kGateCursorPencil          ? MakePencilCursor()
                    : cursor == P::kGateCursorMove             ? LoadLinuxNamedOrFallback({"grab", "openhand"}, MakeOpenHandCursor)
                    : cursor == P::kGateCursorMoveDrag         ? LoadLinuxNamedOrFallback({"grabbing", "closedhand"}, MakeClosedHandCursor)
                    : cursor == P::kGateCursorCopy             ? LoadLinuxNamedOrFallback({"dnd-copy", "copy"}, MakeCopyCursor)
                    : cursor == P::kGateCursorZoom             ? MakeZoomCursor()
                    : cursor == P::kGateCursorEraser           ? MakeEraserCursor()
                    : cursor == P::kGateCursorFileDrag         ? MakeFileDragCursor(false)
                    : cursor == P::kGateCursorFileCopy         ? MakeFileDragCursor(true)
                                                               : MakeBracketCursor(cursor == P::kGateCursorResizeEnd);
#else
                slot = cursor == P::kGateCursorPencil          ? MakePencilCursor()
                    : cursor == P::kGateCursorMove             ? MakeOpenHandCursor()
                    : cursor == P::kGateCursorMoveDrag         ? MakeClosedHandCursor()
                    : cursor == P::kGateCursorZoom             ? MakeZoomCursor()
                    : cursor == P::kGateCursorEraser           ? MakeEraserCursor()
                    : cursor == P::kGateCursorCopy             ? MakeCopyCursor()
                    : cursor == P::kGateCursorFileDrag         ? MakeFileDragCursor(false)
                    : cursor == P::kGateCursorFileCopy         ? MakeFileDragCursor(true)
                                                               : MakeBracketCursor(cursor == P::kGateCursorResizeEnd);
#endif
            }
            VSTGUI::IPlatformFrame *platform = frame->getPlatformFrame();
            if (slot == nullptr || platform == nullptr) { frame->setCursor(VSTGUI::kCursorDefault); return; }
#if defined(_WIN32)
            HWND window = (HWND)platform->getPlatformRepresentation();
            if (window == nullptr) { frame->setCursor(VSTGUI::kCursorDefault); return; }
            SetClassLongPtrW(window, GCLP_HCURSOR, (LONG_PTR)slot);
            ::SetCursor((HCURSOR)slot);
#else
            VSTGUI::X11::oxoSetCustomFrameCursor(platform, static_cast<uint32_t>(reinterpret_cast<std::uintptr_t>(slot)));
#endif
            return;
        }
#endif
        default:
            applyStandard(VSTGUI::kCursorDefault);
            return;
    }
}

// The armed LAST mode consumed by a cell click: LAST A = every lane of
// EVERY pad (the pattern length), LAST P = every lane of the clicked pad,
// LAST L = the clicked lane only. One shot.
void OxoDrumsEditorViewWin::ApplyLastStepMode(int pad, int lane, int lastStep) {
    if (drums_.lastStepMode == drumsmodel::LastStepMode::kAllLanes) SetPatternLastStep(lastStep);
    else SetLastStep(pad, drums_.lastStepMode == drumsmodel::LastStepMode::kPadLanes ? -1 : lane, lastStep);
    drums_.lastStepMode = drumsmodel::LastStepMode::kOff;
    if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
}

void OxoDrumsEditorViewWin::SetLastStep(int pad, int lane, int lastStep) {
    const int last = std::clamp(lastStep, 1, drumsmodel::kStepCount);
    for (int kind = 0; kind < drumsmodel::kLaneCount; ++kind) {
        if (lane < 0 || lane == kind) drums_.pattern.pads[(std::size_t)pad][kind].lastStep = last;
    }
    PatternEditSelected(OxoDrumsPatternSetLaneLastStep, drums_.pattern.index, pad, lane, last);
}

void OxoDrumsEditorViewWin::SetPatternLastStep(int lastStep) {
    const int last = std::clamp(lastStep, 1, drumsmodel::kStepCount);
    for (drumsmodel::PadLanes &lanes : drums_.pattern.pads) {
        for (int kind = 0; kind < drumsmodel::kLaneCount; ++kind) lanes[kind].lastStep = last;
    }
    PatternEditSelected(OxoDrumsPatternSetPatternLastStep, drums_.pattern.index, last);
}

// One dropdown, three columns: the fixed lanes, then every modulation
// target. A USED lane is emphasized (an accent dot); POSITION is greyed
// while the pad has no grid.
void OxoDrumsEditorViewWin::OpenLaneKindDropdown(const VSTGUI::CRect &anchor) {
    if (dropdown_ == nullptr) return;
    const drumsmodel::PadLanes &lanes = drums_.pattern.pads[(std::size_t)drums_.summary.selectedPad];
    const bool hasGrid = drums_.selectedPadWaveCount > 0;
    std::vector<winui::DropdownList::Item> items;
    for (int kind : drumsmodel::ParameterLanes()) {
        winui::DropdownList::Item item;
        if (kind < 0) { // a blank cell under a short column
            item.enabled = false;
            items.push_back(item);
            continue;
        }
        item.label = drumsmodel::LaneLabel(kind);
        item.active = kind == drums_.laneKind;
        item.enabled = kind != drumsmodel::kLanePosition || hasGrid;
        item.emphasized = lanes.IsUsed(kind);
        items.push_back(item);
    }
    dropdownKind_ = DropdownKind::kLaneKind;
    winui::DropdownList::Layout layout;
    layout.columns = drumsmodel::kParameterLaneColumns;
    layout.width = 420.0;
    dropdown_->setAccent(winui::T.dialogAccent);
    dropdown_->show(anchor, std::move(items), layout);
}

void OxoDrumsEditorViewWin::OpenResolutionDropdown(const VSTGUI::CRect &anchor) {
    if (dropdown_ == nullptr) return;
    std::vector<winui::DropdownList::Item> items;
    for (int resolution : drumsmodel::Resolutions()) {
        items.push_back({drumsmodel::ResolutionLabel(resolution), resolution == drums_.pattern.resolution});
    }
    dropdownKind_ = DropdownKind::kResolution;
    // 6 x 3 grid (straight / dotted / triplet rows); the list is row-major.
    winui::DropdownList::Layout layout;
    layout.columns = drumsmodel::kResolutionColumns;
    layout.width = 420.0;
    dropdown_->setAccent(winui::T.dialogAccent);
    dropdown_->show(anchor, std::move(items), layout);
}

void OxoDrumsEditorViewWin::OpenDirectionDropdown(const VSTGUI::CRect &anchor) {
    if (dropdown_ == nullptr) return;
    std::vector<winui::DropdownList::Item> items;
    const std::vector<std::string> &labels = drumsmodel::DirectionLabels();
    for (std::size_t i = 0; i < labels.size(); ++i) items.push_back({labels[i], (int)i == drums_.pattern.direction});
    dropdownKind_ = DropdownKind::kDirection;
    winui::DropdownList::Layout layout;
    layout.width = 100.0;
    dropdown_->setAccent(winui::T.dialogAccent);
    dropdown_->show(anchor, std::move(items), layout);
}

// POSITION's "Spread on >": 1, 2, 3, 4, 6 or 8 bars at the pattern's resolution, on the
// label's right, top edges lined up (mac `.right` anchor). A bar count that
// is not a whole number of steps, holds fewer steps than slices or more than
// the pattern is dimmed.
void OxoDrumsEditorViewWin::OpenSpreadDropdown(const VSTGUI::CRect &anchor) {
    if (dropdown_ == nullptr) return;
    const int count = drums_.selectedPadWaveCount;
    std::vector<winui::DropdownList::Item> items;
    for (int bars : drumsmodel::kSpreadBars) {
        winui::DropdownList::Item item;
        item.label = bars == 1 ? std::string("1 bar") : std::to_string(bars) + " bars";
        const int steps = drumsmodel::StepsForBars(bars, drums_.pattern.resolution);
        item.enabled = steps > 0 && count > 0 && count <= steps && steps <= drumsmodel::kStepCount;
        items.push_back(item);
    }
    dropdownKind_ = DropdownKind::kSpread;
    winui::DropdownList::Layout layout;
    layout.width = 80.0;
    layout.offsetY = -6.0; // the list's gap under the anchor: top edges lined up
    dropdown_->setAccent(winui::T.dialogAccent);
    dropdown_->show(VSTGUI::CRect(anchor.right + 6.0, anchor.top, anchor.right + 86.0, anchor.top), std::move(items), layout);
}

// LAUNCH QUANTIZATION (patterns / scenes): the next selection waits for
// this boundary before it plays.
void OxoDrumsEditorViewWin::OpenLaunchGridDropdown(const VSTGUI::CRect &anchor, bool scenes) {
    if (dropdown_ == nullptr) return;
    const int current = scenes ? drums_.sceneLaunchGrid : drums_.launchGrid;
    std::vector<winui::DropdownList::Item> items;
    for (int grid : drumsmodel::LaunchGrids()) items.push_back({drumsmodel::LaunchGridLabel(grid), grid == current});
    dropdownKind_ = scenes ? DropdownKind::kSceneLaunchGrid : DropdownKind::kLaunchGrid;
    winui::DropdownList::Layout layout;
    layout.width = 100.0;
    dropdown_->setAccent(winui::T.dialogAccent);
    dropdown_->show(anchor, std::move(items), layout);
}

// A pattern button: the armed tool's target, else a (quantized) switch —
// PENDING until the engine reaches the launch boundary; tapping the playing
// pattern again drops a pending switch.
void OxoDrumsEditorViewWin::TapPattern(int index) {
    index = std::clamp(index, 0, drumsmodel::kPatternsPerEngine - 1);
    const int current = drums_.pattern.index;
    switch (drums_.patternTool) {
        case drumsmodel::PatternTool::kCopy:
            drums_.patternTool = drumsmodel::PatternTool::kNone;
            PatternEditSelected(OxoDrumsPatternCopy, current, index);
            if (index != current) PatternEditSelected(OxoDrumsPatternSelect, index);
            break;
        case drumsmodel::PatternTool::kSwap:
            drums_.patternTool = drumsmodel::PatternTool::kNone;
            PatternEditSelected(OxoDrumsPatternSwap, current, index);
            if (index != current) PatternEditSelected(OxoDrumsPatternSelect, index);
            break;
        case drumsmodel::PatternTool::kNone:
            if (index == current && drums_.PendingPattern() < 0) return;
            PatternEditSelected(OxoDrumsPatternSelect, index);
            break;
    }
    if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
}

void OxoDrumsEditorViewWin::RequestClearPattern() { RequestClearPattern(drums_.pattern.index); }

void OxoDrumsEditorViewWin::RequestClearPattern(int index) {
    drums_.patternTool = drumsmodel::PatternTool::kNone;
    if (sequencerPanel_ != nullptr) sequencerPanel_->invalid();
    AskConfirm("Clear pattern", "Clear pattern " + std::to_string(index + 1) + " ?", "Clear", [this, index]() {
        PatternEditSelected(OxoDrumsPatternClear, index);
    });
}

// A scene chip: the armed tool's target (then selected), else the scene is
// SELECTED = every engine whose pattern differs is armed on the scene grid.
void OxoDrumsEditorViewWin::TapScene(int scene) {
    scene = std::clamp(scene, 0, drumsmodel::kSceneCount - 1);
    const int selected = drums_.summary.selectedScene;
    switch (drums_.sceneTool) {
        case drumsmodel::PatternTool::kCopy:
            drums_.sceneTool = drumsmodel::PatternTool::kNone;
            PatternEditSelected(OxoDrumsPatternCopyScene, selected, scene);
            PatternEditSelected(OxoDrumsPatternSelectScene, scene);
            break;
        case drumsmodel::PatternTool::kSwap:
            drums_.sceneTool = drumsmodel::PatternTool::kNone;
            PatternEditSelected(OxoDrumsPatternSwapScene, selected, scene);
            PatternEditSelected(OxoDrumsPatternSelectScene, scene);
            break;
        case drumsmodel::PatternTool::kNone:
            drums_.summary.selectedScene = scene;
            PatternEditSelected(OxoDrumsPatternSelectScene, scene);
            break;
    }
    if (sceneBar_ != nullptr) sceneBar_->invalid();
}

// A scene chip dragged onto another (mac `dropScene`): SWAP or COPY. The
// selected scene's content keeps playing: a swap touching it selects the
// other chip (same patterns), a copy over it re-arms it.
void OxoDrumsEditorViewWin::DropScene(int source, int target, bool copy) {
    if (source == target || source < 0 || target < 0) return;
    drums_.sceneTool = drumsmodel::PatternTool::kNone;
    const int selected = drums_.summary.selectedScene;
    if (copy) {
        PatternEditSelected(OxoDrumsPatternCopyScene, source, target);
        if (target == selected) PatternEditSelected(OxoDrumsPatternSelectScene, target);
    } else {
        PatternEditSelected(OxoDrumsPatternSwapScene, source, target);
        const int follow = source == selected ? target : target == selected ? source : -1;
        if (follow >= 0) {
            drums_.summary.selectedScene = follow;
            PatternEditSelected(OxoDrumsPatternSelectScene, follow);
        }
    }
    if (sceneBar_ != nullptr) sceneBar_->invalid();
}

// Double-click on a scene chip: the rename & init dialog (its name field
// is the parked prompt CTextEdit).
void OxoDrumsEditorViewWin::OpenSceneEditor(int scene) {
    if (sceneDialog_ == nullptr || modalPromptEdit_ == nullptr) return;
    drums_.sceneTool = drumsmodel::PatternTool::kNone;
    sceneDialogScene_ = scene;
    const std::string name = drums_.summary.SceneLabel(scene);
    modalPromptEdit_->setText(name.c_str());
    sceneDialog_->show(drumsmodel::DefaultSceneName(scene), name);
    SyncModalDialogField();
    modalPromptEdit_->takeFocus();
}

// The dialog's OK: the name (trimmed, non-empty) and, when a pattern was
// picked, every engine of the scene on it (the selected scene re-arms).
void OxoDrumsEditorViewWin::ConfirmSceneEditor() {
    const int scene = sceneDialogScene_;
    sceneDialogScene_ = -1;
    if (scene < 0 || sceneDialog_ == nullptr || modalPromptEdit_ == nullptr) return;
    std::string name = modalPromptEdit_->getText().getString();
    const int pattern = sceneDialog_->pickedPattern();
    SyncModalDialogField();
    const auto notSpace = [](unsigned char c) { return std::isspace(c) == 0; };
    name.erase(name.begin(), std::find_if(name.begin(), name.end(), notSpace));
    name.erase(std::find_if(name.rbegin(), name.rend(), notSpace).base(), name.end());
    if (!name.empty() && name != drums_.summary.scenes[(std::size_t)scene].name && hooks_.renameScene != nullptr) {
        drums_.summary.scenes[(std::size_t)scene].name = name;
        hooks_.renameScene(hooks_.engine, scene, name.c_str());
        AdoptEngineDocumentChanges();
    }
    if (pattern >= 0) {
        drums_.summary.scenes[(std::size_t)scene].patterns.fill(pattern);
        PatternEditSelected(OxoDrumsPatternSetScenePatterns, scene, pattern);
    }
    if (sceneBar_ != nullptr) sceneBar_->invalid();
}

// Preset-wide (every engine); a drag calls this per pointer move, so only a
// CHANGED value reaches the engine (each push = 4 snapshots).
void OxoDrumsEditorViewWin::SetSwing(int percent) {
    const int clamped = std::clamp(percent, 50, 75);
    if (clamped == drums_.summary.swing) return;
    drums_.summary.swing = clamped;
    PatternEditSelected(OxoDrumsPatternSetSwing, clamped);
}

void OxoDrumsEditorViewWin::ToggleSequencer() {
    drums_.summary.sequencerOn = !drums_.summary.sequencerOn;
    PatternEditSelected(OxoDrumsPatternSetSequencerOn, drums_.summary.sequencerOn ? 1 : 0);
}

// LIVE STEP RECORD (top bar REC): pad hits become GATE steps of the current pattern.
void OxoDrumsEditorViewWin::ToggleLiveRecord() {
    drums_.liveRecord = !drums_.liveRecord;
    if (hooks_.setLiveStepRecord != nullptr) hooks_.setLiveStepRecord(hooks_.engine, drums_.liveRecord ? 1 : 0);
    if (recChip_ != nullptr) recChip_->setActive(drums_.liveRecord);
    ShowLastChanged("REC", drums_.liveRecord ? "ON" : "OFF");
}

// One shot: armed until the next downbeat consumes it.
void OxoDrumsEditorViewWin::Resync() {
    if (drums_.resyncArmed) return;
    drums_.resyncArmed = true;
    PatternEditSelected(OxoDrumsPatternResync);
    if (sceneBar_ != nullptr) sceneBar_->invalid();
}

// MIDI IN CAPTURE: a user preference; the channel follows the selected
// engine at every poll.
void OxoDrumsEditorViewWin::ToggleMidiInCapture() {
    midiInCapture_ = !midiInCapture_;
    storage::Preferences preferences = storage::LoadPreferences();
    preferences.midiInCapture = midiInCapture_;
    storage::SavePreferences(preferences);
    if (midiInChip_ != nullptr) midiInChip_->setActive(midiInCapture_);
    ShowLastChanged("MIDI IN CAPTURE", midiInCapture_ ? "ON" : "OFF");
}

// ---- Documents ----------------------------------------------------------------------

bool OxoDrumsEditorViewWin::LoadDrumsDocumentFile(const std::filesystem::path &path) {
    std::string contents;
    if (!storage::ReadFile(path, contents)) {
        ShowAlert("Load", "Could not read \"" + storage::GenericPath(path.filename()) + "\".");
        return false;
    }
    const std::vector<std::uint8_t> bytes(contents.begin(), contents.end());
    return LoadDrumsDocumentBytes(bytes, &path, storage::GenericPath(path.filename()));
}

// The engine applies a preset (everything) / kit (the selected engine) /
// pad (the selected pad) and bumps its generation; the panel re-adopts, the
// missing sample files are reported once. `file` = the `$PRESET` root.
// `padEvents` = Paste pad w/ events (a pad document WITH `events`: the
// sequencer clipboard hook's pad-with-events kind).
bool OxoDrumsEditorViewWin::LoadDrumsDocumentBytes(const std::vector<std::uint8_t> &bytes, const std::filesystem::path *file,
                                                   const std::string &label, bool padEvents) {
    if (bytes.empty() || (padEvents ? hooks_.pasteSequencerClipboard == nullptr : hooks_.loadDocument == nullptr)) return false;
    EndWaveformAudition();
    PushPresetBlobNow();
    const std::string folder = file != nullptr ? storage::GenericPath(file->parent_path()) : std::string();
    const std::int32_t status =
        padEvents ? hooks_.pasteSequencerClipboard(hooks_.engine, drums_.summary.selectedEngine, OxoDrumsClipboardPadWithEvents,
                                                   drums_.pattern.index, drums_.summary.selectedPad, bytes.data(),
                                                   (std::int32_t)bytes.size())
                  : hooks_.loadDocument(hooks_.engine, bytes.data(), (std::int32_t)bytes.size(),
                                        folder.empty() ? nullptr : folder.c_str());
    if (status != 0) {
        ShowAlert("Load", status == 1 ? "\"" + label + "\" was saved by a newer version of Oxo Drums."
                                      : "Could not load \"" + label + "\".");
        return false;
    }
    storage::DocumentKind kind;
    const bool presetFile = file != nullptr && storage::DocumentKindOf(*file, kind) && kind == storage::DocumentKind::kPreset;
    if (presetFile) currentPresetFile_ = *file;
    AdoptEngineDocumentChanges();
    // The FILE names the preset, not its stored "name" (mac
    // `notePresetFileLoaded`); the next push writes it into the document.
    if (presetFile) {
        samplePreset_.presetName = storage::DecodeFileStem(storage::GenericPath(file->stem()));
        RefreshTopBar();
    }
    RefreshPattern();
    ReportMissingDocumentSamples();
    return true;
}

// A TRACK into track `targetTrack` (mac `DrumsStore.loadTrackFile`): a
// `.oxdtrack` (`sourceTrack` -1) or track `sourceTrack` of a `.oxd` preset
// — the Browser's "Load into" / "Import into", a drop on a track tab. The
// destination keeps its MIDI channel and level, mute / solo off; undoable.
bool OxoDrumsEditorViewWin::LoadTrackFile(const std::filesystem::path &path, int sourceTrack, int targetTrack) {
    if (hooks_.loadTrack == nullptr) return false;
    const std::string label = storage::GenericPath(path.filename());
    std::string contents;
    if (!storage::ReadFile(path, contents) || contents.empty()) {
        ShowAlert("Load track", "Could not read \"" + label + "\".");
        return false;
    }
    EndWaveformAudition();
    PushPresetBlobNow();
    const std::string folder = storage::GenericPath(path.parent_path());
    const std::int32_t status = hooks_.loadTrack(hooks_.engine, reinterpret_cast<const std::uint8_t *>(contents.data()),
                                                 (std::int32_t)contents.size(), folder.c_str(), sourceTrack, targetTrack);
    if (status != 0) {
        ShowAlert("Load track", status == 1 ? "\"" + label + "\" was saved by a newer version of Oxo Drums."
                                            : "Could not load \"" + label + "\".");
        return false;
    }
    AdoptEngineDocumentChanges();
    RefreshPattern();
    ReportMissingDocumentSamples();
    return true;
}

// A preset file's tracks (name + empty flag) for the import submenu; empty
// when the file is not a preset.
std::vector<OxoDrumsEditorViewWin::TrackListEntry> OxoDrumsEditorViewWin::PresetTrackList(const std::filesystem::path &path) {
    std::vector<TrackListEntry> list;
    std::string contents;
    if (hooks_.trackListSize == nullptr || !storage::ReadFile(path, contents) || contents.empty()) return list;
    const std::optional<std::vector<std::uint8_t>> json = CopyDocumentCache(
        hooks_.trackListSize(hooks_.engine, reinterpret_cast<const std::uint8_t *>(contents.data()), (std::int32_t)contents.size()));
    if (!json) return list;
    const nlohmann::json array = nlohmann::json::parse(std::string(json->begin(), json->end()), nullptr, false);
    if (!array.is_array()) return list;
    for (const nlohmann::json &item : array) {
        TrackListEntry entry;
        if (item.contains("name") && item["name"].is_string()) entry.name = item["name"].get<std::string>();
        entry.empty = !item.contains("empty") || !item["empty"].is_boolean() || item["empty"].get<bool>();
        list.push_back(entry);
    }
    return list;
}

// A track's menu label (mac `DrumsStore.trackLabel`): "Track 2", or "2. Hats"
// when it has its own name (a default one — "Track 2", or the pre-2026-10
// bare "2" — is the plain label).
std::string OxoDrumsEditorViewWin::TrackMenuLabel(int track, const std::string &name) {
    const std::string number = std::to_string(track + 1);
    const std::string fallback = drumsmodel::DefaultEngineName(track);
    const auto notSpace = [](unsigned char c) { return std::isspace(c) == 0; };
    const bool blank = std::find_if(name.begin(), name.end(), notSpace) == name.end();
    return blank || name == number || name == fallback ? fallback : number + ". " + name;
}

// A document loaded with sample files it could not find: say which, once
// (the pads show "missing file" too; the refs survive a re-save).
void OxoDrumsEditorViewWin::ReportMissingDocumentSamples() {
    const std::vector<std::string> &missing = drums_.summary.missingSamples;
    if (missing.empty()) return;
    std::string shown;
    for (std::size_t i = 0; i < missing.size() && i < 8; ++i) shown += (i > 0 ? ", \"" : "\"") + missing[i] + "\"";
    const std::string more = missing.size() > 8 ? " and " + std::to_string(missing.size() - 8) + " more" : "";
    ShowAlert("Missing samples",
              std::string(missing.size() == 1 ? "This sample file was" : "These sample files were") + " not found: " + shown + more
                  + ". The pads stay silent; the references are kept.");
}

// A Geist file (preset / kit / pad), converted and loaded by the engine;
// samples it could not find are listed with the folder to put them under.
void OxoDrumsEditorViewWin::ImportGeistFile(const std::filesystem::path &path) {
    if (hooks_.importGeistFile == nullptr) return;
    EndWaveformAudition();
    PushPresetBlobNow();
    const std::string generic = storage::GenericPath(path);
    const std::optional<std::vector<std::uint8_t>> report = CopyDocumentCache(hooks_.importGeistFile(hooks_.engine, generic.c_str()));
    int status = 3;
    std::string folder;
    std::vector<std::string> missing, unsupported;
    if (report) {
        const nlohmann::json object = nlohmann::json::parse(std::string(report->begin(), report->end()), nullptr, false);
        if (!object.is_discarded() && object.is_object()) {
            if (object.contains("status") && object["status"].is_number_integer()) status = object["status"].get<int>();
            if (object.contains("folder") && object["folder"].is_string()) folder = object["folder"].get<std::string>();
            if (object.contains("missing") && object["missing"].is_array()) {
                for (const auto &name : object["missing"]) if (name.is_string()) missing.push_back(name.get<std::string>());
            }
            if (object.contains("unsupported") && object["unsupported"].is_array()) {
                for (const auto &name : object["unsupported"]) if (name.is_string()) unsupported.push_back(name.get<std::string>());
            }
        }
    }
    const std::string fileName = storage::GenericPath(path.filename());
    switch (status) {
        case 0: {
            AdoptEngineDocumentChanges();
            RefreshPattern();
            std::vector<std::string> lines;
            if (!missing.empty()) {
                if (folder.empty()) folder = storage::GenericPath(path.parent_path());
                std::string list;
                for (std::size_t i = 0; i < missing.size(); ++i) list += (i > 0 ? ", " : "") + missing[i];
                lines.push_back("Missing " + std::to_string(missing.size()) + " sample" + (missing.size() == 1 ? "" : "s")
                                + ", please put the samples in a sub-folder of \"" + folder
                                + "\" (any name, e.g. \"samples\") and load the file again: " + list);
            }
            if (!unsupported.empty()) {
                std::string list;
                for (std::size_t i = 0; i < unsupported.size(); ++i) list += (i > 0 ? ", " : "") + unsupported[i];
                lines.push_back(std::to_string(unsupported.size()) + " file" + (unsupported.size() == 1 ? "" : "s")
                                + " in a format Oxo Drums cannot read (REX2 loops are not supported), the pads using them stay empty: "
                                + list);
            }
            if (lines.empty()) return;
            std::string message;
            for (std::size_t i = 0; i < lines.size(); ++i) message += (i > 0 ? "\n\n" : "") + lines[i];
            ShowAlert("Geist import", message);
            return;
        }
        case 1:
        case 2:
            ShowAlert("Geist import", "\"" + fileName + "\" is not a Geist preset, kit or pad file.");
            return;
        default:
            ShowAlert("Geist import", "Could not load \"" + fileName + "\".");
            return;
    }
}

// The SAVE dialog in one library section (the top bar's Save = presets, the
// pad menu's "Save pad as" / "Save kit as" = pads / kits).
void OxoDrumsEditorViewWin::OpenSaveDialog(storage::DocumentKind kind, const std::string &proposedName) {
    if (presetBrowser_ == nullptr) return;
    if (presetBrowser_->isOpen()) {
        ClosePresetBrowser();
        if (saveKind_ == kind) return;
    }
    if (saveKind_ != kind) {
        presetFolder_.clear();
        presetInFactory_ = false;
        presetFactorySubPath_.clear();
    }
    saveKind_ = kind;
    presetMode_ = winui::PresetBrowser::Mode::kSave;
    overwriteArmed_ = false;
    presetTapName_.clear();
    if (presetNameEdit_ != nullptr) {
        presetNameEdit_->setText(proposedName.substr(0, std::min<std::size_t>(proposedName.size(), kPresetNameMaxLength)).c_str());
    }
    RefreshPresetBrowser(/*reopen*/ true);
    if (presetNameEdit_ != nullptr) presetNameEdit_->takeFocus();
}

// "Consolidate samples" is a preference per section (pads ride the kits').
bool OxoDrumsEditorViewWin::ConsolidatePreference() const {
    const storage::Preferences preferences = storage::LoadPreferences();
    return saveKind_ == storage::DocumentKind::kPreset  ? preferences.consolidatePresets
           : saveKind_ == storage::DocumentKind::kTrack ? preferences.consolidateTracks
                                                        : preferences.consolidateKits;
}

void OxoDrumsEditorViewWin::SetConsolidatePreference(bool on) {
    storage::Preferences preferences = storage::LoadPreferences();
    if (saveKind_ == storage::DocumentKind::kPreset) preferences.consolidatePresets = on;
    else if (saveKind_ == storage::DocumentKind::kTrack) preferences.consolidateTracks = on;
    else preferences.consolidateKits = on;
    storage::SavePreferences(preferences);
    RefreshPresetBrowser(/*reopen*/ false);
}

// ---- Browser --------------------------------------------------------------------------
//
// mac `DrumsBrowserPanel` over `SampleStore.loadDialog*`: FOLDERS = four
// sections — FACTORY (untitled: Presets / Tracks / Kits / Pads / Samples of the
// factory library), USER (Presets /
// Tracks / Kits / Pads / Samples / Recordings), PACKS (one row per
// `<library>/Packs/<pack>`, hidden when empty), FAVOURITES (the user's bookmarked folders,
// plain paths in preferences.json); FILES = the current folder, one
// level at a time: sub-folders first, then the browsable files with their
// size (hidden files and the `<name>.samples` folders skipped).

namespace {
// FACTORY rows = the factory library's folders (mac `DrumsLibrary.BrowserRoot`).
constexpr const char *kBrowserFactoryDemosID = "factory_demos";
constexpr const char *kBrowserFactoryPresetsID = "factory_presets";
constexpr const char *kBrowserFactoryTracksID = "factory_tracks"; // a new instance's place
constexpr const char *kBrowserFactoryKitsID = "factory_kits";
constexpr const char *kBrowserFactoryPadsID = "factory_pads";
constexpr const char *kBrowserFactorySamplesID = "factory_samples";
constexpr const char *kBrowserDemosID = "user_demos";
constexpr const char *kBrowserPresetsID = "user_presets";
constexpr const char *kBrowserTracksID = "user_tracks";
constexpr const char *kBrowserKitsID = "user_kits";
constexpr const char *kBrowserPadsID = "user_pads";
constexpr const char *kBrowserSamplesID = "user_samples";
constexpr const char *kBrowserPackIDPrefix = "pack:"; // mac `DrumsLibrary.packFolderIDPrefix`
constexpr const char *kBrowserRecordingsID = "recordings"; // mac `SampleStore.recordingsFolderID`

// The read-only installed library (the FACTORY rows): no trash.
bool IsFactoryBrowserID(const std::string &id) {
    return id == kBrowserFactoryDemosID || id == kBrowserFactoryPresetsID || id == kBrowserFactoryTracksID || id == kBrowserFactoryKitsID
        || id == kBrowserFactoryPadsID || id == kBrowserFactorySamplesID;
}

bool IsBrowsableFile(const std::filesystem::path &path) {
    return IsAudioFile(path) || storage::IsDocumentFile(path) || storage::IsGeistFile(path);
}

winui::DrumsBrowserPanel::Icon BrowserIconFor(const std::filesystem::path &path, bool isDirectory) {
    using Icon = winui::DrumsBrowserPanel::Icon;
    if (isDirectory) return Icon::kFolder;
    storage::DocumentKind kind;
    if (storage::DocumentKindOf(path, kind)) {
        switch (kind) {
            case storage::DocumentKind::kPreset: return Icon::kPreset;
            case storage::DocumentKind::kTrack: return Icon::kTrack;
            case storage::DocumentKind::kKit: return Icon::kKit;
            case storage::DocumentKind::kPad: return Icon::kPad;
        }
    }
    if (storage::IsGeistFile(path)) return Icon::kKit;
    return Icon::kAudio;
}
} // namespace

void OxoDrumsEditorViewWin::RebuildBrowserRoots() {
    const std::string selectedID = browserFolder_ >= 0 && (std::size_t)browserFolder_ < browserRoots_.size()
        ? browserRoots_[(std::size_t)browserFolder_].id : std::string();
    browserRoots_.clear();
    // Demos / Presets (both `.oxd`): listed only when the folder exists, never
    // created here (mac `BrowserRoot.isShown`).
    const auto pushOptional = [this](const char *id, const char *name, const std::filesystem::path &path, int section) {
        std::error_code error;
        if (!path.empty() && std::filesystem::is_directory(path, error)) browserRoots_.push_back({id, name, path, false, section});
    };
    // FACTORY: Demos / Presets / Tracks / Kits / Pads / Samples of the factory
    // library, always listed (Demos / Presets: when present): not installed =
    // "Factory library is missing" in the FILES column (RefreshBrowser).
    const std::filesystem::path factory = storage::FactoryRoot();
    if (!factory.empty()) {
        pushOptional(kBrowserFactoryDemosID, storage::kDemosFolderName, factory / storage::kDemosFolderName, 0);
        for (storage::DocumentKind kind : {storage::DocumentKind::kPreset, storage::DocumentKind::kTrack,
                                           storage::DocumentKind::kKit, storage::DocumentKind::kPad}) {
            const char *id = kind == storage::DocumentKind::kPreset ? kBrowserFactoryPresetsID
                           : kind == storage::DocumentKind::kTrack ? kBrowserFactoryTracksID
                           : kind == storage::DocumentKind::kKit ? kBrowserFactoryKitsID : kBrowserFactoryPadsID;
            const std::filesystem::path root = factory / storage::SectionFolderName(kind);
            if (kind == storage::DocumentKind::kPreset) pushOptional(id, storage::SectionFolderName(kind), root, 0);
            else browserRoots_.push_back({id, storage::SectionFolderName(kind), root, false, 0});
        }
        browserRoots_.push_back({kBrowserFactorySamplesID, "Samples", factory / "Samples", false, 0});
    }
    // USER: Demos / Presets / Tracks / Kits / Pads / Samples, then Recordings.
    const std::filesystem::path user = storage::UserLibraryRoot();
    if (!user.empty()) pushOptional(kBrowserDemosID, storage::kDemosFolderName, user / storage::kDemosFolderName, 1);
    for (storage::DocumentKind kind : {storage::DocumentKind::kPreset, storage::DocumentKind::kTrack,
                                       storage::DocumentKind::kKit, storage::DocumentKind::kPad}) {
        const std::filesystem::path root = storage::SectionRoot(kind);
        const char *id = kind == storage::DocumentKind::kPreset ? kBrowserPresetsID
                       : kind == storage::DocumentKind::kTrack ? kBrowserTracksID
                       : kind == storage::DocumentKind::kKit ? kBrowserKitsID : kBrowserPadsID;
        if (kind == storage::DocumentKind::kPreset) {
            pushOptional(id, storage::SectionFolderName(kind), root, 1);
            continue;
        }
        storage::EnsureDirectory(root);
        browserRoots_.push_back({id, storage::SectionFolderName(kind), root, false, 1});
    }
    const std::filesystem::path samples = storage::UserSamplesRoot();
    if (!samples.empty()) {
        storage::EnsureDirectory(samples);
        browserRoots_.push_back({kBrowserSamplesID, "Samples", samples, false, 1});
    }
    const std::filesystem::path recordings = storage::RecordingsRoot();
    if (!recordings.empty()) {
        storage::EnsureDirectory(recordings);
        browserRoots_.push_back({kBrowserRecordingsID, "Recordings", recordings, false, 1});
    }
    // PACKS: any folder copied into `<library>/Packs` (its content is its own business).
    for (const std::string &pack : storage::InstalledPackNames()) {
        browserRoots_.push_back({kBrowserPackIDPrefix + pack, pack, storage::PacksRoot() / storage::PathFromUtf8(pack), false, 2});
    }
    const storage::Preferences preferences = storage::LoadPreferences();
    for (const std::string &path : preferences.sampleFolders) {
        const std::filesystem::path folder = storage::PathFromUtf8(path);
        browserRoots_.push_back({path, storage::GenericPath(folder.filename()), folder, true, 3});
    }
    if (!browserOutsideRoot_.empty()) {
        browserFolder_ = -1;
        return;
    }
    // The default place (a new instance, or the old place gone): Factory Demos
    // when present, else Factory Tracks.
    browserFolder_ = 0;
    for (std::size_t i = 0; i < browserRoots_.size(); ++i) {
        if (browserRoots_[i].id == kBrowserFactoryDemosID) { browserFolder_ = (int)i; break; }
        if (browserRoots_[i].id == kBrowserFactoryTracksID) browserFolder_ = (int)i;
    }
    if (!selectedID.empty()) {
        for (std::size_t i = 0; i < browserRoots_.size(); ++i) {
            if (browserRoots_[i].id == selectedID) { browserFolder_ = (int)i; break; }
        }
    }
}

std::filesystem::path OxoDrumsEditorViewWin::BrowserCurrentDirectory() const {
    const bool outside = browserFolder_ < 0 && !browserOutsideRoot_.empty();
    if (!outside && (browserFolder_ < 0 || (std::size_t)browserFolder_ >= browserRoots_.size())) return {};
    std::filesystem::path directory = outside ? browserOutsideRoot_ : browserRoots_[(std::size_t)browserFolder_].path;
    for (const std::string &component : browserSubPath_) directory /= storage::PathFromUtf8(component);
    return directory;
}

// Re-lists the current folder (the FILES refresh button too); an active
// search is re-applied, unless the folder changed (mac
// `refreshLoadDialogFiles`).
std::vector<OxoDrumsEditorViewWin::BrowserFile> OxoDrumsEditorViewWin::ListBrowserDirectory(
    const std::filesystem::path &directory, bool newestFirst) {
    std::vector<BrowserFile> directories, files;
    std::error_code error;
    for (const auto &entry : std::filesystem::directory_iterator(directory, error)) {
        const std::string name = storage::GenericPath(entry.path().filename());
        if (name.empty() || name.front() == '.') continue;
        BrowserFile file;
        file.name = name;
        file.path = entry.path();
        if (entry.is_directory(error)) {
            if (storage::IsConsolidatedSamplesFolderName(name)) continue;
            file.isDirectory = true;
            directories.push_back(file);
        } else if (IsBrowsableFile(entry.path())) {
            files.push_back(file);
        }
    }
    const auto byName = [](const BrowserFile &a, const BrowserFile &b) {
        return std::lexicographical_compare(a.name.begin(), a.name.end(), b.name.begin(), b.name.end(),
                                            [](unsigned char x, unsigned char y) { return std::tolower(x) < std::tolower(y); });
    };
    std::sort(directories.begin(), directories.end(), byName);
    std::sort(files.begin(), files.end(), byName);
    // Recordings: newest first (mac `.newestFirst`; a take's name starts with its yyyyMMdd-HHmmss).
    if (newestFirst) std::reverse(files.begin(), files.end());
    directories.insert(directories.end(), files.begin(), files.end());
    return directories;
}

bool OxoDrumsEditorViewWin::BrowserListsNewestFirst() const {
    return browserFolder_ >= 0 && (std::size_t)browserFolder_ < browserRoots_.size() &&
           browserRoots_[(std::size_t)browserFolder_].id == kBrowserRecordingsID;
}

// A new location drops its search.
void OxoDrumsEditorViewWin::BeginBrowserFilesRefresh(const std::filesystem::path &directory) {
    const std::string location = storage::GenericPath(directory);
    if (location != browserSearchLocation_) {
        browserSearchLocation_ = location;
        browserSearch_.clear();
        SyncBrowserSearchEdit();
    }
}

void OxoDrumsEditorViewWin::RebuildBrowserFiles() {
    browserListJob_.reset(); // a running listing is superseded
    if (browserPanel_ != nullptr) browserPanel_->setFilesBusy(false, 1.0);
    const std::filesystem::path directory = BrowserCurrentDirectory();
    BeginBrowserFilesRefresh(directory);
    browserUnfilteredFiles_ = directory.empty() ? std::vector<BrowserFile>()
                                                : ListBrowserDirectory(directory, BrowserListsNewestFirst());
    browserListedDirectory_ = directory;
    ApplyBrowserSearch();
}

// `$FACTORY` picked again (an Oxo Factory installed / removed while the host
// runs): the engine's FIRST, then the editor's `storage::FactoryRoot` — the
// engine is never behind the Browser (a free-factory row dropped on an
// engine already on the Oxo Factory still stores `$FACTORY`, through its
// fallback; the reverse would store an absolute path). Both are one value
// per process. Editor open and RelistBrowser.
void OxoDrumsEditorViewWin::RepickFactoryFolder() {
    if (hooks_.repickSampleFactoryFolder != nullptr) hooks_.repickSampleFactoryFolder(hooks_.engine);
    storage::RepickFactoryRoot();
}

// The refresh button and the host back in front: `$FACTORY` re-picked, the
// FOLDERS too (a pack / folder added in Explorer; the place gone = its
// landing), then the files.
void OxoDrumsEditorViewWin::RelistBrowser() {
    RepickFactoryFolder();
    const bool inRoot = browserFolder_ >= 0 && (std::size_t)browserFolder_ < browserRoots_.size();
    const std::string before = inRoot ? browserRoots_[(std::size_t)browserFolder_].id : std::string();
    RebuildBrowserRoots();
    if (inRoot && (browserFolder_ < 0 || browserRoots_[(std::size_t)browserFolder_].id != before)) {
        browserSubPath_.clear();
        EnterBrowserLandingFolder();
        browserSelectedFile_.clear();
    }
    RebuildBrowserFilesAsync();
}

void OxoDrumsEditorViewWin::RebuildBrowserFilesAsync() {
    const std::filesystem::path directory = BrowserCurrentDirectory();
    if (directory.empty()) {
        RebuildBrowserFiles();
        return;
    }
    BeginBrowserFilesRefresh(directory);
    auto job = std::make_shared<BrowserListJob>();
    job->directory = directory;
    // The folder on screen re-listed (a focus return, the refresh button, a
    // save): QUIET — no dim, the rows stay live (the click that brought the
    // window to the front must land). Another folder: its rows are not
    // these, they wait inert.
    job->relocating = directory != browserListedDirectory_;
    browserListJob_ = job;
    browserListStartMs_ = winui::SteadyNowMs();
    const bool newestFirst = BrowserListsNewestFirst();
    browserListWorkers_.push_back({job, std::thread([job, directory, newestFirst]() {
                                       job->files = ListBrowserDirectory(directory, newestFirst);
                                       job->done.store(true, std::memory_order_release);
                                   })});
    if (browserPanel_ != nullptr) browserPanel_->setFilesBusy(job->relocating, 1.0);
    RefreshBrowser(); // the new highlight / path now; the old rows stay until the listing lands
}

// onIdle: adopt the newest listing once done; until then the FILES rows wait
// a beat (a fast folder never flashes) and fade to 0.75. Finished workers are
// joined (a superseded one is simply dropped).
void OxoDrumsEditorViewWin::PollBrowserListing() {
    for (auto it = browserListWorkers_.begin(); it != browserListWorkers_.end();) {
        if (!it->job->done.load(std::memory_order_acquire)) { ++it; continue; }
        if (it->thread.joinable()) it->thread.join();
        if (it->job == browserListJob_) {
            browserUnfilteredFiles_ = std::move(browserListJob_->files);
            browserListedDirectory_ = browserListJob_->directory;
            browserListJob_.reset();
            if (browserPanel_ != nullptr) browserPanel_->setFilesBusy(false, 1.0);
            ApplyBrowserSearch();
        }
        it = browserListWorkers_.erase(it);
    }
    if (browserListJob_ == nullptr || !browserListJob_->relocating || browserPanel_ == nullptr) return;
    const double t = (winui::SteadyNowMs() - browserListStartMs_ - 150.0) / 200.0;
    browserPanel_->setFilesBusy(true, 1.0 - 0.25 * std::clamp(t, 0.0, 1.0));
}

namespace {
// ASCII case-insensitive substring (the mac also folds diacritics).
bool BrowserNameMatches(const std::string &name, const std::string &term) {
    const auto lower = [](unsigned char c) { return (char)std::tolower(c); };
    return std::search(name.begin(), name.end(), term.begin(), term.end(),
                       [&](char a, char b) { return lower((unsigned char)a) == lower((unsigned char)b); }) != name.end();
}
} // namespace

void OxoDrumsEditorViewWin::ApplyBrowserSearch() {
    std::string term = browserSearch_;
    term.erase(0, term.find_first_not_of(' '));
    term.erase(term.find_last_not_of(' ') + 1);
    browserFiles_.clear();
    for (const BrowserFile &file : browserUnfilteredFiles_) {
        if (term.empty() || BrowserNameMatches(file.name, term)) browserFiles_.push_back(file);
    }
    RefreshBrowser();
}

void OxoDrumsEditorViewWin::SetBrowserSearch(const std::string &text) {
    if (text == browserSearch_) return;
    browserSearch_ = text;
    SyncBrowserSearchEdit();
    ApplyBrowserSearch();
    if (browserPanel_ != nullptr) browserPanel_->scrollFilesToTop();
}

// The parked edit follows the search: its text (unless it is the one typing
// it) and its colours (accent while lit; the platform control takes the
// background it is CREATED with, hence the accent whenever it is focused).
void OxoDrumsEditorViewWin::SyncBrowserSearchEdit() {
    if (browserSearchEdit_ == nullptr) return;
    if (browserSearchEdit_->getText().getString() != browserSearch_) {
        // A focused platform control would keep showing the old text.
        if (frame != nullptr && frame->getFocusView() == browserSearchEdit_) frame->setFocusView(nullptr);
        browserSearchEdit_->setText(browserSearch_.c_str());
    }
    const bool lit = browserSearchFocused_ || !browserSearch_.empty();
    browserSearchEdit_->setFontColor(lit ? winui::T.accentText : winui::T.browserText);
    browserSearchEdit_->invalid();
}

void OxoDrumsEditorViewWin::RefreshBrowser() {
    if (browserPanel_ == nullptr) return;
    winui::DrumsBrowserPanel::Model model;
    for (std::size_t i = 0; i < browserRoots_.size(); ++i) {
        model.folders.push_back({browserRoots_[i].name, (int)i == browserFolder_, browserRoots_[i].deletable,
                                 browserRoots_[i].section});
    }
    for (const BrowserFile &file : browserFiles_) {
        winui::DrumsBrowserPanel::FileEntry entry;
        entry.name = file.name;
        entry.icon = BrowserIconFor(file.path, file.isDirectory);
        entry.isDirectory = file.isDirectory;
        entry.selected = file.isDirectory ? browserHighlightedFolder_ == file.name
                                          : (browserSelectedFile_ == file.name || browserExtraSelection_.count(file.name) > 0);
        model.files.push_back(entry);
    }
    model.subtitle = browserSubPath_.empty() ? std::string() : browserSubPath_.back();
    // Instead of an empty list (mac `browserEmptyMessage`): the factory is
    // not installed, a search matched nothing, or a user-data folder is
    // empty (a first-time user learns where saves land).
    const std::string placeID = browserFolder_ >= 0 && (std::size_t)browserFolder_ < browserRoots_.size()
        ? browserRoots_[(std::size_t)browserFolder_].id : std::string();
    std::error_code error;
    if (IsFactoryBrowserID(placeID) && !std::filesystem::is_directory(storage::FactoryRoot(), error)) {
        model.emptyMessage = "Factory library is missing";
    } else if (model.files.empty()) {
        if (!browserSearch_.empty()) model.emptyMessage = "No matching files";
        else if (placeID == kBrowserSamplesID) {
            if (browserSubPath_.empty()) model.emptyMessage = "Copy your own samples here";
        } else {
            const char *what = placeID == kBrowserRecordingsID ? "recordings"
                             : placeID == kBrowserPresetsID ? "presets"
                             : placeID == kBrowserTracksID ? "tracks"
                             : placeID == kBrowserKitsID ? "kits"
                             : placeID == kBrowserPadsID ? "pads" : nullptr;
            if (what != nullptr) model.emptyMessage = placeID == kBrowserRecordingsID ? std::string("Your recordings will be here")
                                                                                    : std::string("Your saved ") + what + " will be here";
        }
    }
    model.canGoToParent = !browserSubPath_.empty();
    model.searchHasText = !browserSearch_.empty();
    model.searchLit = browserSearchFocused_ || !browserSearch_.empty();
    model.autoload = browserAutoload_;
    model.preview = browserPreview_;
    model.monitorLevel = auditionMonitorLevel_;
    model.showFactoryBanner = IsFactoryBrowserID(placeID) && !storage::IsOxoFactoryInstalled() && model.emptyMessage.empty();
    browserPanel_->setModel(std::move(model));
}

void OxoDrumsEditorViewWin::SelectBrowserFolder(int index) {
    if (index < 0 || (std::size_t)index >= browserRoots_.size()) return;
    browserFolder_ = index;
    browserOutsideRoot_.clear();
    browserSubPath_.clear();
    EnterBrowserLandingFolder();
    browserSelectedFile_.clear();
    browserHighlightedFolder_.clear();
    ClearBrowserExtraSelection();
    RebuildBrowserFilesAsync();
    if (browserPanel_ != nullptr) browserPanel_->scrollFilesToTop();
}

// One factory pack (`Tracks/MPC60`): the Factory Tracks shortcut lands
// inside it, the parent row still climbs to `Tracks`. Every other place: its
// root.
void OxoDrumsEditorViewWin::EnterBrowserLandingFolder() {
    if (!browserSubPath_.empty() || browserFolder_ < 0 || (std::size_t)browserFolder_ >= browserRoots_.size()) return;
    const BrowserRoot &root = browserRoots_[(std::size_t)browserFolder_];
    if (root.id != kBrowserFactoryTracksID) return;
    std::error_code error;
    std::string only;
    int count = 0;
    for (const auto &entry : std::filesystem::directory_iterator(root.path, error)) {
        const std::string name = storage::GenericPath(entry.path().filename());
        if (name.empty() || name.front() == '.') continue;
        if (++count > 1 || !entry.is_directory(error)) return;
        only = name;
    }
    if (count == 1) browserSubPath_.push_back(only);
}

// Removing a place forgets the PATH, it never touches the files in it.
void OxoDrumsEditorViewWin::RemoveBrowserFolder(int index) {
    if (index < 0 || (std::size_t)index >= browserRoots_.size() || !browserRoots_[(std::size_t)index].deletable) return;
    const std::string id = browserRoots_[(std::size_t)index].id;
    storage::Preferences preferences = storage::LoadPreferences();
    preferences.sampleFolders.erase(std::remove(preferences.sampleFolders.begin(), preferences.sampleFolders.end(), id),
                                    preferences.sampleFolders.end());
    storage::SavePreferences(preferences);
    if (browserFolder_ == index) browserFolder_ = -1;
    browserOutsideRoot_.clear();
    RebuildBrowserRoots();
    browserSubPath_.clear();
    EnterBrowserLandingFolder();
    browserSelectedFile_.clear();
    RebuildBrowserFiles();
}

// A FOLDERS drag re-sorts the favourites (the deletable roots) LIVE: the
// row moves, the selected place follows its row; the drop persists.
void OxoDrumsEditorViewWin::MoveBrowserFavourite(int from, int to) {
    const int count = (int)browserRoots_.size();
    if (from < 0 || to < 0 || from >= count || to >= count || from == to) return;
    if (!browserRoots_[(std::size_t)from].deletable || !browserRoots_[(std::size_t)to].deletable) return;
    const std::string selectedID = browserFolder_ >= 0 && browserFolder_ < count ? browserRoots_[(std::size_t)browserFolder_].id
                                                                                 : std::string();
    BrowserRoot moved = std::move(browserRoots_[(std::size_t)from]);
    browserRoots_.erase(browserRoots_.begin() + from);
    browserRoots_.insert(browserRoots_.begin() + to, std::move(moved));
    for (int i = 0; i < count; ++i) {
        if (browserRoots_[(std::size_t)i].id == selectedID) browserFolder_ = i;
    }
    RefreshBrowser();
}

void OxoDrumsEditorViewWin::SaveBrowserFavouriteOrder() {
    storage::Preferences preferences = storage::LoadPreferences();
    preferences.sampleFolders.clear();
    for (const BrowserRoot &root : browserRoots_) {
        if (root.deletable) preferences.sampleFolders.push_back(root.id);
    }
    storage::SavePreferences(preferences);
}

// ADD: the OS folder picker, remembered in preferences.json.
void OxoDrumsEditorViewWin::AddBrowserFolder() {
    RunFileDialog(FileDialogMode::kSelectDirectory, "Add folder", {}, {}, {},
                  [this](const std::filesystem::path &picked) {
                      const std::string added = storage::GenericPath(picked);
                      storage::Preferences preferences = storage::LoadPreferences();
                      if (std::find(preferences.sampleFolders.begin(), preferences.sampleFolders.end(), added) == preferences.sampleFolders.end()) {
                          preferences.sampleFolders.push_back(added);
                          storage::SavePreferences(preferences);
                      }
                      RebuildBrowserRoots();
                      for (std::size_t i = 0; i < browserRoots_.size(); ++i) {
                          if (browserRoots_[i].id == added) SelectBrowserFolder((int)i);
                      }
                      RefreshBrowser();
                  });
}

void OxoDrumsEditorViewWin::GoToBrowserParent() {
    if (browserSubPath_.empty()) return;
    const std::string child = browserSubPath_.back();
    browserSubPath_.pop_back();
    browserSelectedFile_.clear();
    browserHighlightedFolder_ = child;
    ClearBrowserExtraSelection();
    RebuildBrowserFilesAsync();
    if (browserPanel_ != nullptr) browserPanel_->scrollFilesToTop();
}

// The FILES column on the file's folder, the file selected and scrolled to,
// the search cleared. The DEEPEST place holding the folder is lit (a tie
// keeps the list's first); none = the drive root browsed down, no place lit:
// the parent row climbs to any parent ("Add to favourites" on it).
void OxoDrumsEditorViewWin::ShowInBrowser(const std::filesystem::path &file) {
    std::error_code error;
    const auto parts = [&error](const std::filesystem::path &path) {
        std::filesystem::path real = std::filesystem::weakly_canonical(path, error);
        if (error) real = path;
        std::vector<std::string> result;
        for (const auto &part : real.lexically_normal()) {
            std::string name = storage::GenericPath(part);
#if defined(_WIN32)
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
#endif
            if (!name.empty()) result.push_back(name);
        }
        return result;
    };
    const std::filesystem::path folder = file.parent_path();
    if (folder.empty()) return;
    const std::vector<std::string> target = parts(folder);
    int best = -1;
    std::size_t depth = 0;
    for (std::size_t i = 0; i < browserRoots_.size(); ++i) {
        const std::vector<std::string> root = parts(browserRoots_[i].path);
        if ((best >= 0 && root.size() <= depth) || root.size() > target.size() ||
            !std::equal(root.begin(), root.end(), target.begin())) continue;
        best = (int)i;
        depth = root.size();
    }
    // The sub-path keeps the real case (`target` is folded on Windows).
    std::filesystem::path real = std::filesystem::weakly_canonical(folder, error);
    if (error) real = folder;
    std::vector<std::string> sub;
    for (const auto &part : real.lexically_normal()) {
        const std::string name = storage::GenericPath(part);
        if (!name.empty()) sub.push_back(name);
    }
    browserOutsideRoot_ = best >= 0 ? std::filesystem::path() : real.root_path();
    if (best < 0) depth = parts(browserOutsideRoot_).size();
    sub.erase(sub.begin(), sub.begin() + (std::ptrdiff_t)std::min(depth, sub.size()));
    browserFolder_ = best;
    browserSubPath_ = std::move(sub);
    browserSelectedFile_.clear();
    browserHighlightedFolder_.clear();
    browserTapName_.clear();
    ClearBrowserExtraSelection();
    browserSearch_.clear();
    SyncBrowserSearchEdit();
    RebuildBrowserFiles();
    const std::string name = storage::GenericPath(file.filename());
    for (std::size_t i = 0; i < browserFiles_.size(); ++i) {
        if (browserFiles_[i].isDirectory || browserFiles_[i].name != name) continue;
        browserSelectedFile_ = name;
        RefreshBrowser();
        if (browserPanel_ != nullptr) {
            browserPanel_->scrollFilesToTop();
            browserPanel_->revealFileRow((int)i);
        }
        return;
    }
    if (browserPanel_ != nullptr) browserPanel_->scrollFilesToTop();
}

bool OxoDrumsEditorViewWin::BrowserIsAudio(const BrowserFile &file) const {
    return !file.isDirectory && !storage::IsDocumentFile(file.path) && !storage::IsGeistFile(file.path);
}

void OxoDrumsEditorViewWin::ClearBrowserExtraSelection() {
    browserExtraSelection_.clear();
    browserSelectionAnchor_.clear();
}

// Ctrl-click: toggle the file in the set (the anchor moves to it).
void OxoDrumsEditorViewWin::BrowserToggleSelection(int index) {
    const std::string &path = browserFiles_[(std::size_t)index].name;
    if (browserSelectedFile_ == path) {
        // The primary leaves: the next selected one (if any) takes over.
        browserSelectedFile_ = browserExtraSelection_.empty() ? std::string() : *browserExtraSelection_.begin();
        if (!browserSelectedFile_.empty()) browserExtraSelection_.erase(browserSelectedFile_);
    } else if (browserExtraSelection_.count(path) > 0) {
        browserExtraSelection_.erase(path);
    } else if (browserSelectedFile_.empty()) {
        browserSelectedFile_ = path;
    } else {
        browserExtraSelection_.insert(path);
    }
    browserSelectionAnchor_ = path;
    browserHighlightedFolder_.clear();
}

// Shift-click: select the audio files between the anchor and the clicked one.
void OxoDrumsEditorViewWin::BrowserExtendSelection(int index) {
    std::vector<int> audio;
    for (std::size_t i = 0; i < browserFiles_.size(); ++i) if (BrowserIsAudio(browserFiles_[i])) audio.push_back((int)i);
    int to = -1, from = -1;
    const std::string anchor = browserSelectionAnchor_.empty() ? browserSelectedFile_ : browserSelectionAnchor_;
    for (std::size_t k = 0; k < audio.size(); ++k) {
        if (audio[k] == index) to = (int)k;
        if (browserFiles_[(std::size_t)audio[k]].name == anchor) from = (int)k;
    }
    if (to < 0) return;
    if (from < 0) from = to;
    std::set<std::string> range;
    for (int k = std::min(from, to); k <= std::max(from, to); ++k) range.insert(browserFiles_[(std::size_t)audio[k]].name);
    std::string primary = range.count(browserSelectedFile_) > 0 ? browserSelectedFile_
                                                                : browserFiles_[(std::size_t)audio[(std::size_t)std::min(from, to)]].name;
    browserSelectedFile_ = primary;
    range.erase(primary);
    browserExtraSelection_ = range;
    if (browserSelectionAnchor_.empty()) browserSelectionAnchor_ = anchor.empty() ? browserFiles_[(std::size_t)index].name : anchor;
    browserHighlightedFolder_.clear();
}

// A row pick (mac `pick`): a sub-folder opens on DOUBLE-CLICK (a click
// highlights). AUDIO: AUTOLOAD on = a click LOADS the file into the selected
// pad; off = a click selects (+ a load-free preview while PREVIEW is on) and
// a DOUBLE-CLICK loads; Ctrl / Shift edit the multi-selection. A Drums
// document (preset / track / kit / pad / .oxs) follows the audio rules,
// except that with AUTOLOAD on a double-click's second click does not load it
// again (every load is an undo step); a Geist file imports on DOUBLE-CLICK.
void OxoDrumsEditorViewWin::PickBrowserFile(int index, int modifiers) {
    if (index < 0 || (std::size_t)index >= browserFiles_.size()) return;
    const BrowserFile file = browserFiles_[(std::size_t)index];
    const double now = winui::SteadyNowMs();
    // A click within a double-click of a folder opening (the habit of
    // double-clicking folders) would hit the new listing's row: ignored.
    if (now - folderOpenMs_ < kLoadDialogDoubleTapMs) return;
    const bool secondTap = browserTapName_ == file.name && now - browserTapMs_ < kLoadDialogDoubleTapMs;
    browserTapName_ = file.name;
    browserTapMs_ = now;
    if (file.isDirectory) {
        // A sub-folder opens on the click (its row shows a chevron).
        ClearBrowserExtraSelection();
        browserSubPath_.push_back(file.name);
        browserSelectedFile_.clear();
        browserHighlightedFolder_.clear();
        browserTapName_.clear();
        folderOpenMs_ = now;
        RebuildBrowserFilesAsync();
        if (browserPanel_ != nullptr) browserPanel_->scrollFilesToTop();
        return;
    }
    storage::DocumentKind kind;
    const bool isDocument = storage::DocumentKindOf(file.path, kind);
    const bool isGeist = storage::IsGeistFile(file.path);
    if (!isDocument && !isGeist) {
        if (modifiers & 1) { BrowserToggleSelection(index); RefreshBrowser(); return; }
        if (modifiers & 2) { BrowserExtendSelection(index); RefreshBrowser(); return; }
        ClearBrowserExtraSelection();
        browserHighlightedFolder_.clear();
        browserSelectionAnchor_ = file.name;
        const bool loads = browserAutoload_ || secondTap;
        browserSelectedFile_ = file.name;
        RefreshBrowser();
        if (loads) {
            LoadFilesIntoPadAndAdopt(drums_.summary.selectedPad, {storage::GenericPath(file.path)});
            if (browserPreview_) BeginWaveformAudition();
        } else if (browserPreview_) {
            StartBrowserPreview(file.path);
        }
        return;
    }
    ClearBrowserExtraSelection();
    browserHighlightedFolder_.clear();
    browserSelectedFile_ = file.name;
    RefreshBrowser();
    if (isDocument) {
        if (browserAutoload_ != secondTap) LoadDrumsDocumentFile(file.path);
    } else if (secondTap) {
        ImportGeistFile(file.path);
    }
}

// Up / Down: the previous / next file row of ANY kind, picked with a single
// click's rules; Return: a double-click on the selected row.
bool OxoDrumsEditorViewWin::StepBrowserFileSelection(int offset) {
    if (browserSelectedFile_.empty()) return false;
    int position = -1;
    std::vector<int> rows;
    for (std::size_t i = 0; i < browserFiles_.size(); ++i) {
        if (browserFiles_[i].isDirectory) continue;
        if (browserFiles_[i].name == browserSelectedFile_) position = (int)rows.size();
        rows.push_back((int)i);
    }
    if (rows.empty()) return false;
    const int next = position < 0 ? (offset >= 0 ? 0 : (int)rows.size() - 1) : position + offset;
    if (next < 0 || next >= (int)rows.size()) return true;
    BrowserKeyboardPick(rows[(std::size_t)next], /*viaReturn*/ false);
    if (browserPanel_ != nullptr) browserPanel_->revealFileRow(rows[(std::size_t)next]);
    return true;
}

bool OxoDrumsEditorViewWin::OpenBrowserSelection() {
    if (browserSelectedFile_.empty()) return false;
    for (std::size_t i = 0; i < browserFiles_.size(); ++i) {
        if (!browserFiles_[i].isDirectory && browserFiles_[i].name == browserSelectedFile_) {
            BrowserKeyboardPick((int)i, /*viaReturn*/ true);
            return true;
        }
    }
    return false;
}

void OxoDrumsEditorViewWin::BrowserKeyboardPick(int index, bool viaReturn) {
    if (index < 0 || (std::size_t)index >= browserFiles_.size()) return;
    const BrowserFile file = browserFiles_[(std::size_t)index];
    ClearBrowserExtraSelection();
    browserSelectionAnchor_ = file.name;
    browserSelectedFile_ = file.name;
    browserHighlightedFolder_.clear();
    browserTapName_.clear();
    RefreshBrowser();
    storage::DocumentKind kind;
    if (storage::DocumentKindOf(file.path, kind)) {
        if (viaReturn || browserAutoload_) LoadDrumsDocumentFile(file.path);
    } else if (storage::IsGeistFile(file.path)) {
        if (viaReturn) ImportGeistFile(file.path);
    } else if (viaReturn || browserAutoload_) {
        LoadFilesIntoPadAndAdopt(drums_.summary.selectedPad, {storage::GenericPath(file.path)});
        if (browserPreview_) BeginWaveformAudition();
    } else if (browserPreview_) {
        StartBrowserPreview(file.path);
    }
}

// The paths a drag of row `index` carries: the whole selection when the row
// is part of a multi-selection (list order = the round-robin order), else
// just the file.
std::vector<std::string> OxoDrumsEditorViewWin::BrowserDragPaths(int index) const {
    std::vector<std::string> paths;
    if (index < 0 || (std::size_t)index >= browserFiles_.size()) return paths;
    const BrowserFile &file = browserFiles_[(std::size_t)index];
    const bool selected = browserSelectedFile_ == file.name || browserExtraSelection_.count(file.name) > 0;
    if (BrowserIsAudio(file) && selected) {
        for (const BrowserFile &candidate : browserFiles_) {
            if (!BrowserIsAudio(candidate)) continue;
            if (browserSelectedFile_ == candidate.name || browserExtraSelection_.count(candidate.name) > 0) {
                paths.push_back(storage::GenericPath(candidate.path));
            }
        }
        if (paths.size() > 1) return paths;
        paths.clear();
    }
    paths.push_back(storage::GenericPath(file.path));
    return paths;
}

// A file row that travels: a system drag of its file(s) — onto a pad or the
// waveform through the frame's drop path like an Explorer drop.
void OxoDrumsEditorViewWin::BeginBrowserDrag(int index) {
    if (browserPanel_ == nullptr) return;
    const std::vector<std::string> paths = BrowserDragPaths(index);
    if (paths.empty()) return;
    auto package = VSTGUI::makeOwned<VSTGUI::CDropSource>();
    for (const std::string &path : paths) package->add(path.c_str(), (std::uint32_t)path.size() + 1, VSTGUI::IDataPackage::kFilePath);
#if defined(__linux__)
    StartLinuxDrag(package, paths, {});
#else
    browserPanel_->doDrag(VSTGUI::DragDescription(package));
#endif
}

#if defined(__linux__)
bool OxoDrumsEditorViewWin::StartLinuxDrag(VSTGUI::SharedPointer<VSTGUI::IDataPackage> package,
                                           const std::vector<std::string> &paths,
                                           std::function<void()> onEnd,
                                           std::function<void(VSTGUI::DragOperation, bool outside)> onCursor) {
    return linuxDrag_.Begin(frame, std::move(package), paths, std::move(onEnd), std::move(onCursor));
}
#endif

// Right-click on a row: "Show in Explorer" (mac "Show in Finder"); a FILES
// sub-folder gets "Add to favourites" first, a FILES row "Move to trash"
// last, after a divider. FACTORY (its FOLDERS row, anything browsed inside
// it — the read-only installed library): the same menu WITHOUT "Move to
// trash" (mac `openRowMenu(inFactory:)`).
void OxoDrumsEditorViewWin::OpenBrowserRowMenu(int folder, int file, const VSTGUI::CPoint &point) {
    if (dropdown_ == nullptr) return;
    std::filesystem::path target;
    bool isFolder = false, isFileRow = false;
    if (folder == -2) target = storage::PacksRoot(); // the PACKS title
    else if (folder >= 0 && (std::size_t)folder < browserRoots_.size()) target = browserRoots_[(std::size_t)folder].path;
    else if (file >= 0 && (std::size_t)file < browserFiles_.size()) {
        target = browserFiles_[(std::size_t)file].path;
        isFolder = browserFiles_[(std::size_t)file].isDirectory;
        isFileRow = true;
    } else target = BrowserCurrentDirectory();
    if (target.empty()) return;
    const int place = folder >= 0 ? folder : browserFolder_;
    const bool inFactory = place >= 0 && (std::size_t)place < browserRoots_.size() &&
                           IsFactoryBrowserID(browserRoots_[(std::size_t)place].id);
    browserRowMenuPaths_ = {storage::GenericPath(target)};
    browserRowMenuActions_.clear();
    std::vector<winui::DropdownList::Item> items;
    const auto add = [&](const char *label, BrowserRowAction action) {
        items.push_back({label, false});
        browserRowMenuActions_.push_back(action);
    };
    if (isFolder) add("Add to favourites", BrowserRowAction::kFavourite);
    // TRACKS (mac `trackMenuItems`): a `.oxdtrack` loads into a track of
    // the "Load into" submenu, a preset's own track into the SELECTED track.
    browserTrackMenuIndex_ = -1;
    browserTrackSubmenu_.clear();
    storage::DocumentKind kind = storage::DocumentKind::kPreset;
    const bool isGeistPreset = isFileRow && !isFolder && storage::FileExtension(target) == "geist";
    if (isGeistPreset || (isFileRow && !isFolder && storage::DocumentKindOf(target, kind) &&
                          (kind == storage::DocumentKind::kTrack || kind == storage::DocumentKind::kPreset))) {
        const bool isTrack = !isGeistPreset && kind == storage::DocumentKind::kTrack;
        browserTrackMenuIndex_ = (int)items.size();
        add(isTrack ? "Load into  >" : ("Import into Track " + std::to_string(drums_.summary.selectedEngine + 1) + "  >").c_str(),
            BrowserRowAction::kTrackSubmenu);
        items.back().opensSubmenu = true;
        items.push_back({"", false, false, /*separator*/ true});
        browserRowMenuActions_.push_back(BrowserRowAction::kNone);
    }
#if defined(__linux__)
    add("Show in File Manager", BrowserRowAction::kReveal);
#else
    add("Show in Explorer", BrowserRowAction::kReveal);
#endif
    browserTrashTargets_.clear();
    if (isFileRow && !inFactory) {
        // A row of the selection trashes the whole selection.
        const auto selected = [this](const BrowserFile &f) {
            return browserSelectedFile_ == f.name || browserExtraSelection_.count(f.name) > 0;
        };
        const BrowserFile &clicked = browserFiles_[(std::size_t)file];
        if (selected(clicked)) {
            for (const BrowserFile &f : browserFiles_) if (selected(f)) browserTrashTargets_.push_back(f);
        } else {
            browserTrashTargets_.push_back(clicked);
        }
        items.push_back({"", false, false, /*separator*/ true});
        browserRowMenuActions_.push_back(BrowserRowAction::kNone);
        add("Move to trash", BrowserRowAction::kTrash);
    }
    dropdownKind_ = DropdownKind::kBrowserRowMenu;
    winui::DropdownList::Layout layout;
    layout.width = 170.0;
    dropdown_->setAccent(winui::T.dialogAccent);
    dropdown_->show(VSTGUI::CRect(point.x, point.y - 6.0, point.x, point.y - 6.0), items, layout);
}

// The row menu's track submenu (a SIDE panel, the row menu stays up): a
// `.oxdtrack` -> "Track 1..4" (the destination), a `.oxd` preset -> its own
// tracks, a `.geist` preset -> its 8 engines (the source; the destination is
// the selected track), empty ones greyed.
void OxoDrumsEditorViewWin::OpenBrowserTrackSubmenu() {
    if (dropdown_ == nullptr || browserTrackMenuIndex_ < 0 || browserRowMenuPaths_.empty()) return;
    const std::filesystem::path path = storage::PathFromUtf8(browserRowMenuPaths_[0]);
    const bool geist = storage::FileExtension(path) == "geist";
    storage::DocumentKind kind = storage::DocumentKind::kPreset;
    if (!geist && !storage::DocumentKindOf(path, kind)) return;
    std::vector<winui::DropdownList::Item> items;
    browserTrackSubmenu_.clear();
    const int selected = drums_.summary.selectedEngine;
    if (kind == storage::DocumentKind::kTrack) {
        for (int track = 0; track < drumsmodel::kEngineCount; ++track) {
            items.push_back({TrackMenuLabel(track, drums_.summary.EngineLabel(track)), track == selected});
            browserTrackSubmenu_.push_back({-1, track});
        }
    } else {
        const std::vector<TrackListEntry> list = PresetTrackList(path);
        for (std::size_t source = 0; source < list.size(); ++source) {
            // Geist (mac `DrumsStore.geistEngineLabel`): "3. 909", or "Engine 3" unnamed.
            const std::string number = std::to_string(source + 1);
            const std::string label = !geist ? TrackMenuLabel((int)source, list[source].name)
                                      : list[source].name.empty() ? "Engine " + number
                                                                  : number + ". " + list[source].name;
            items.push_back({label, false, !list[source].empty});
            browserTrackSubmenu_.push_back({(int)source, selected});
        }
    }
    if (items.empty()) return;
    dropdown_->showSubmenu(browserTrackMenuIndex_, std::move(items), 180.0);
}

void OxoDrumsEditorViewWin::OnBrowserTrackSubmenuSelection(int index) {
    const std::vector<std::pair<int, int>> loads = std::move(browserTrackSubmenu_);
    browserTrackSubmenu_.clear();
    if (index < 0 || (std::size_t)index >= loads.size() || browserRowMenuPaths_.empty()) return;
    LoadTrackFile(storage::PathFromUtf8(browserRowMenuPaths_[0]), loads[(std::size_t)index].first,
                  loads[(std::size_t)index].second);
}

// "Move to trash" (mac `requestTrashBrowserEntries`): confirmed first, then
// the Recycle Bin, undoable from there; the rows leave the selection and the
// listing. A Drums document with a consolidated "<name>.samples" folder
// beside it adds an "Include consolidated samples" box (checked = the folder
// goes too).
void OxoDrumsEditorViewWin::RequestTrashBrowserEntries() {
    const std::vector<BrowserFile> targets = browserTrashTargets_;
    if (targets.empty()) return;
    const std::size_t folders = (std::size_t)std::count_if(targets.begin(), targets.end(),
                                                           [](const BrowserFile &f) { return f.isDirectory; });
    const bool one = targets.size() == 1;
    const char *noun = folders == 0 ? (one ? "file" : "files")
                     : folders == targets.size() ? (one ? "folder" : "folders") : "items";
    const std::string message = "Move to trash " + std::to_string(targets.size()) + " " + noun + " ?";
    std::vector<std::filesystem::path> samplesFolders(targets.size()); // per target, empty = none
    bool anySamples = false;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        storage::DocumentKind kind;
        if (targets[i].isDirectory || !storage::DocumentKindOf(targets[i].path, kind) ||
            storage::FileExtension(targets[i].path) == storage::kSimplePresetFileExtension) continue;
        const std::filesystem::path samples = ConsolidatedFolderFor(targets[i].path);
        std::error_code ec;
        if (!std::filesystem::is_directory(samples, ec)) continue;
        samplesFolders[i] = samples;
        anySamples = true;
    }
    if (!anySamples) {
        AskConfirm("Move to trash", message, "Move to trash", [this, targets]() { TrashBrowserEntries(targets, {}); });
        return;
    }
    AskConfirm("Move to trash", message, "Move to trash", "Include consolidated samples", true,
               [this, targets, samplesFolders](bool include) {
                   TrashBrowserEntries(targets, include ? samplesFolders : std::vector<std::filesystem::path>());
               });
}

namespace {
// The Recycle Bin (undoable from there).
bool MoveToTrash(const std::filesystem::path &path) {
#if defined(_WIN32)
    std::wstring from = path.wstring();
    from.push_back(L'\0'); // SHFileOperation wants a double-NUL-terminated list
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
#elif defined(__linux__)
    return oxo::lx::MoveToTrash(path);
#else
    // mac dev-shortcut build only (the shipping mac editor is SwiftUI).
    const std::string command = std::string("osascript -e 'tell application \"Finder\" to delete POSIX file \"") +
                                path.string() + "\"' >/dev/null";
    return std::system(command.c_str()) == 0;
#endif
}
} // namespace

void OxoDrumsEditorViewWin::TrashBrowserEntries(const std::vector<BrowserFile> &targets,
                                                const std::vector<std::filesystem::path> &samplesFolders) {
    std::size_t failed = 0;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const BrowserFile &target = targets[i];
        if (!MoveToTrash(target.path)) {
            ++failed;
            continue;
        }
        // Its consolidated samples go only once the file itself went.
        std::error_code ec;
        if (i < samplesFolders.size() && !samplesFolders[i].empty() && std::filesystem::exists(samplesFolders[i], ec) &&
            !MoveToTrash(samplesFolders[i])) {
            ++failed;
        }
        if (browserSelectedFile_ == target.name) browserSelectedFile_.clear();
        browserExtraSelection_.erase(target.name);
    }
    RebuildBrowserFiles();
    if (failed > 0) {
        ShowAlert("Move to trash failed", failed == 1 && targets.size() == 1
                                              ? "Could not move \"" + targets[0].name + "\" to the trash."
                                              : "Could not move " + std::to_string(failed) + " items to the trash.");
    }
}

// "Add to favourites": remembered like an ADD, the listing stays where it is.
void OxoDrumsEditorViewWin::AddBrowserFavourite(const std::string &path) {
    storage::Preferences preferences = storage::LoadPreferences();
    if (std::find(preferences.sampleFolders.begin(), preferences.sampleFolders.end(), path) == preferences.sampleFolders.end()) {
        preferences.sampleFolders.push_back(path);
        storage::SavePreferences(preferences);
    }
    RebuildBrowserRoots();
    RefreshBrowser();
}

// The Browser's load-free PREVIEW: the file decoded here, played by the
// engine's audition path from its own preview sample (no pad touched).
void OxoDrumsEditorViewWin::StartBrowserPreview(const std::filesystem::path &path) {
    if (hooks_.previewSample == nullptr) return;
    std::vector<std::uint8_t> wav;
    int frames = 0;
    bool truncated = false;
    if (!ReadSampleFileBlob(path, wav, frames, truncated)) return;
    EndWaveformAudition();
    if (hooks_.setAuditionMonitorKnob != nullptr) hooks_.setAuditionMonitorKnob(hooks_.engine, auditionMonitorLevel_);
    hooks_.previewSample(hooks_.engine, wav.data(), (std::int32_t)wav.size());
    waveformAuditionPlaying_ = true;
}

void OxoDrumsEditorViewWin::ToggleBrowserAutoload() {
    browserAutoload_ = !browserAutoload_;
    storage::Preferences preferences = storage::LoadPreferences();
    preferences.browserAutoload = browserAutoload_;
    storage::SavePreferences(preferences);
    RefreshBrowser();
}

void OxoDrumsEditorViewWin::ToggleBrowserPreview() {
    browserPreview_ = !browserPreview_;
    if (!browserPreview_) EndWaveformAudition();
    RefreshBrowser();
}

} // namespace vst3
} // namespace oxo
