//
//  OxoWinDrumsLayout.h
//  The Windows editor's canvas geometry — a hand transcription of
//  `Shared/DrumsLayout.swift` (`DrumsL`, the SINGLE SOURCE OF TRUTH on the
//  mac side: a change there must be mirrored here by hand) plus the few
//  `OxoL` top-bar rects the Drums top bar re-uses.
//
//  Canvas 1360 x 853 (805 + the scene bar's 48), top-left based:
//
//    0        336                                  1360
//    +--------+-----------------------------------+  0
//    | OXO name | M S [1] .. M S [4]  rec presets |  50   top bar
//    +--------+-----------------------------------+
//    | Browser| Resync swing [Scene 1..8] grid Copy Swap |  98   scene bar
//    |        +-----------------------------------+
//    |        |            Sequencer              |
//    +--------+-----------------------------------+  568
//    | Pads   |          Oxo Simple panel         |
//    +--------+-----------------------------------+  853
//
//  The Oxo Simple panel is Simple's 1024 x 335 canvas at 100 % with its
//  origin at `kSimpleOrigin` (336, 518) so its plate (y 49.98) lands on the
//  bottom zone's top edge (568): every `L::` rect of the sampler panel is
//  offset by it at build time (`Simple(rc)`).
//

#pragma once

#include "vstgui/lib/crect.h"

namespace oxo {
namespace vst3 {

// `OxoRect` equivalent: x/y/w/h in the design space, top-left based.
struct Rc {
    double x, y, w, h;

    VSTGUI::CRect rect() const { return VSTGUI::CRect(x, y, x + w, y + h); }
    constexpr Rc offsetBy(double dx, double dy) const { return {x + dx, y + dy, w, h}; }
    constexpr Rc withW(double nw) const { return {x, y, nw, h}; }
    constexpr Rc withH(double nh) const { return {x, y, w, nh}; }
    constexpr Rc insetBy(double dx, double dy) const { return {x + dx, y + dy, w - 2 * dx, h - 2 * dy}; }
    constexpr double maxX() const { return x + w; }
    constexpr double maxY() const { return y + h; }
    constexpr double midX() const { return x + w / 2; }
    constexpr double midY() const { return y + h / 2; }
    constexpr bool contains(double px, double py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

namespace DL {
constexpr int kEngineCount = 4;
constexpr int kPadsPerEngine = 16;
constexpr int kSceneCount = 8;
constexpr int kPatternsPerEngine = 16;
constexpr int kStepsPerPage = 16;
constexpr int kChordSlotCount = 3; // PadLanesDoc::chord
constexpr int kChordMaxOffset = 12;
constexpr int kStepCount = 128;

// Simple's panel plate top (OxoL.panel.y) = the Drums top bar's height.
constexpr double kSimplePanelY = 49.98;
constexpr double kSimpleWidth = 1024.0;
constexpr double kSimpleHeight = 335.0;
constexpr double kTopBarHeight = kSimplePanelY;
constexpr double kPadsColumnWidth = 336.0;
constexpr double kSceneBarHeight = 48.0;
constexpr double kBottomZoneY = 520.0 + kSceneBarHeight; // 568
constexpr double kPanelsY = kTopBarHeight;
constexpr double kSequencerY = kPanelsY + kSceneBarHeight; // 97.98

constexpr Rc kCanvas{0, 0, 1360, 805 + kSceneBarHeight};
constexpr double kCanvasWidth = kCanvas.w;
constexpr double kCanvasHeight = kCanvas.h;

// Zones
constexpr Rc kTopBar{0, 0, kCanvas.w, kTopBarHeight};
constexpr Rc kBrowser{0, kPanelsY, kPadsColumnWidth, kBottomZoneY - kPanelsY};
constexpr Rc kSceneBar{kPadsColumnWidth, kPanelsY, kCanvas.w - kPadsColumnWidth, kSceneBarHeight};
constexpr Rc kSequencer{kPadsColumnWidth, kSequencerY, kCanvas.w - kPadsColumnWidth, kBottomZoneY - kSequencerY};
constexpr Rc kPads{0, kBottomZoneY, kPadsColumnWidth, kCanvas.h - kBottomZoneY};

// Where Simple's canvas origin lands.
constexpr double kSimpleOriginX = kPadsColumnWidth;
constexpr double kSimpleOriginY = kBottomZoneY - kSimplePanelY; // 518.02
constexpr Rc kSimplePanel{kSimpleOriginX, kSimpleOriginY, kSimpleWidth, kSimpleHeight};
// The VISIBLE sampler zone (the plate, below the sequencer): the EQ and the
// audio editor fill this, not the whole canvas.
constexpr Rc kSamplerZone{kPadsColumnWidth, kBottomZoneY, kCanvas.w - kPadsColumnWidth, kCanvas.h - kBottomZoneY};

// A Simple-canvas rect in Drums coordinates.
constexpr Rc Simple(const Rc &rc) { return rc.offsetBy(kSimpleOriginX, kSimpleOriginY); }

// Simple's OxoL.TopBar rects the Drums bar re-uses (its own `L::TopBar` in
// the .cpp carries Simple's full table).
namespace SimpleTopBar {
constexpr Rc kUndo{630, 11, 32, 28};
constexpr Rc kRedo{672, 11, 32, 28};
constexpr Rc kVoiceTuning{714, 11, 32, 28};
constexpr Rc kEq{756, 11, 32, 28};
constexpr Rc kPresets{798, 11, 88, 28};
constexpr Rc kSave{896, 11, 76, 28};
constexpr Rc kMenu{982, 11, 32, 28};
constexpr Rc kVolume{584, 11, 36, 28};
constexpr Rc kMidiInCapture{128, 11, 36, 28};
constexpr Rc kLogo{17, 5, 95, 40};
constexpr Rc kLogoMark{20, 16, 74, 18};
constexpr Rc kLastChangedInfo{20, 35, 210, 14};
} // namespace SimpleTopBar

// The Drums top bar (DrumsL.TopBar): Simple's bar is placed at the panel's
// x offset (`kSimpleBarX`) so its right-hand chips land at the canvas' right
// edge; the LEFT group (logo, readout) is shifted back to the canvas' left
// edge. The Presets, VOICE TUNING and EQ chips' slots are CLOSED (the
// Browser loads; the EQ button lives on the wave row), the Drums chips MIDI
// IN CAPTURE + REC sit before Save, and undo / redo / volume slide by the
// net shift (`kRecSlotShift`, mac `OxoTopBar.recSlotShift`).
namespace TopBar {
constexpr double kSimpleBarX = kPadsColumnWidth;
constexpr double kLeftGroupShift = -kPadsColumnWidth;
constexpr double kChipGap = 10.0;
constexpr double kPresetsSlotShift = SimpleTopBar::kPresets.w + kChipGap;              // 98
constexpr double kEqSlotShift = kPresetsSlotShift + SimpleTopBar::kEq.w + kChipGap;     // 140
constexpr double kTuningSlotShift = kEqSlotShift + SimpleTopBar::kVoiceTuning.w + kChipGap; // 182
constexpr Rc kMidiInCapture{kSimpleBarX + SimpleTopBar::kSave.x - kChipGap - SimpleTopBar::kMidiInCapture.w,
                            SimpleTopBar::kMenu.y, SimpleTopBar::kMidiInCapture.w, SimpleTopBar::kMenu.h}; // 1186
constexpr Rc kRec{kMidiInCapture.x - kChipGap - 52, SimpleTopBar::kMenu.y, 52, SimpleTopBar::kMenu.h};  // 1124
constexpr double kInsertedChipsWidth = kMidiInCapture.w + kChipGap + kRec.w + kChipGap;                 // 108
constexpr double kRecSlotShift = kTuningSlotShift - kInsertedChipsWidth;                                // 74
constexpr Rc kVolume = SimpleTopBar::kVolume.offsetBy(kSimpleBarX + kRecSlotShift, 0);
constexpr Rc kUndo = SimpleTopBar::kUndo.offsetBy(kSimpleBarX + kRecSlotShift, 0);
constexpr Rc kRedo = SimpleTopBar::kRedo.offsetBy(kSimpleBarX + kRecSlotShift, 0);
constexpr Rc kSave = SimpleTopBar::kSave.offsetBy(kSimpleBarX, 0);   // 1232
constexpr Rc kMenu = SimpleTopBar::kMenu.offsetBy(kSimpleBarX, 0);   // 1318
// The "Exit MIDI Learn" chip spans undo + redo + REC (all three hidden in
// learn mode).
constexpr Rc kExitMidiLearn{kUndo.x, kUndo.y, kRec.maxX() - kUndo.x, kUndo.h};
// The left group at the canvas' left edge.
constexpr Rc kLogo = SimpleTopBar::kLogo;
constexpr Rc kLogoMark = SimpleTopBar::kLogoMark;
constexpr Rc kLastChangedInfo = SimpleTopBar::kLastChangedInfo;
// The preset name sits over the Browser's FILES column (same left edge,
// same width); no size line under it.
constexpr double kPresetNameY = 11.0;
constexpr double kPresetNameH = 28.0;
} // namespace TopBar

// Sequencer (16 gate rows, one parameter lane, pages + patterns rows)
namespace Sequencer {
constexpr Rc kPlate{kSequencer.x + 10, kSequencer.y, kSequencer.w - 10, kSequencer.h - 10};
constexpr double kLeft = kPlate.x + 6;        // 352
constexpr double kRight = kPlate.maxX() - 6;  // 1344

constexpr double kRulerY = kSequencerY + 10;  // 107.98
constexpr double kRulerHeight = 12;
constexpr double kRowsY = kSequencerY + 24;   // 121.98
constexpr double kRowHeight = 19;
constexpr int kRowCount = 16;
constexpr double kRowsMaxY = kRowsY + kRowHeight * kRowCount;

constexpr double kNameWidth = 68;
constexpr double kMuteX = kLeft + kNameWidth + 4;    // 424
constexpr double kToggleWidth = 12;
constexpr double kSoloX = kMuteX + kToggleWidth + 4; // 440
constexpr double kGridX = kSoloX + kToggleWidth + 6; // 458
constexpr double kGridWidth = kRight - kGridX;       // 886
constexpr int kColumns = kStepsPerPage;
constexpr double kStepStride = kGridWidth / kColumns;
constexpr double kStepInsetX = 3;
constexpr double kStepInsetY = 3;
constexpr double kLaneInsetX = 3;

// Row 0 = Pad 16 (top) ... row 15 = Pad 1.
constexpr int RowOfPad(int pad) { return kRowCount - 1 - pad; }
constexpr int PadOfRow(int row) { return kRowCount - 1 - row; }

constexpr Rc Name(int row) { return {kLeft, kRowsY + row * kRowHeight, kNameWidth, kRowHeight}; }
constexpr Rc Mute(int row) { return {kMuteX, kRowsY + row * kRowHeight + 3, kToggleWidth, kRowHeight - 6}; }
constexpr Rc Solo(int row) { return {kSoloX, kRowsY + row * kRowHeight + 3, kToggleWidth, kRowHeight - 6}; }
constexpr Rc kMuteColumn{kMuteX, kRowsY, kToggleWidth, kRowHeight * kRowCount};
constexpr Rc kSoloColumn{kSoloX, kRowsY, kToggleWidth, kRowHeight * kRowCount};
constexpr Rc StepCell(int row, int column) {
    return {kGridX + column * kStepStride, kRowsY + row * kRowHeight, kStepStride, kRowHeight};
}
constexpr Rc kGrid{kGridX, kRowsY, kGridWidth, kRowHeight * kRowCount};
constexpr Rc RowBand(int row) { return {kLeft, kRowsY + row * kRowHeight, kRight - kLeft, kRowHeight}; }
constexpr Rc RulerLabel(int column) { return {kGridX + column * kStepStride, kRulerY, kStepStride, kRulerHeight}; }
// The step numbers over the grid, and the ruler's zoom / pan hit area: the
// whole gap from the plate's top down to the rows.
constexpr Rc kRuler{kGridX, kRulerY, kGridWidth, kRulerHeight};
constexpr Rc kRulerHit{kGridX, kSequencerY + 2, kGridWidth, kRowsY - kSequencerY - 2};
// The dim magnifying glass at the ruler's right end (fixed, over the labels).
constexpr Rc kRulerGlass{kGridX + kGridWidth - 8, kRulerY, 10, kRulerHeight};
// The probability BAR COUNTER, over the pad names (click = /4 <-> /8).
constexpr Rc kBarCounter{kLeft, kRulerY - 2, kNameWidth, kRulerHeight + 4};

// Parameter lane of the selected pad
constexpr double kLaneY = kSequencerY + 332; // 429.98
constexpr double kLaneHeight = 70;
constexpr Rc kLaneKindField{kLeft, kLaneY, 100, 22};
constexpr Rc kLaneSmoothLabel{kLeft, kLaneY + 30, 60, 22};
constexpr Rc kLaneSmoothKnob{kLeft + 64, kLaneY + 26, 30, 30};
// POSITION's "Spread on >" (same place; POSITION has no SMOOTH): its
// bar-count dropdown opens on its right.
constexpr Rc kLaneSliceSpread{kLeft, kLaneY + 30, 64, 22};
constexpr Rc kLaneArea{kGridX, kLaneY, kGridWidth, kLaneHeight};
constexpr Rc LaneCell(int column) { return {kGridX + column * kStepStride, kLaneY, kStepStride, kLaneHeight}; }

// PATTERN row (the shown pattern's settings + tools): the left group on the
// PATTERNS row's unit (one pattern chip, ToolUnits).
constexpr double kToolsY = kSequencerY + 408; // 505.98
constexpr double kRowChipHeight = 20;
constexpr double kPatternStride = 38;
constexpr double kPatternChipWidth = 34;
constexpr Rc kToolsLabel{kLeft, kToolsY, kGridX - kLeft - 6, kRowChipHeight};
constexpr Rc ToolUnits(int first, int count) {
    return {kGridX + first * kPatternStride, kToolsY, count * kPatternStride - (kPatternStride - kPatternChipWidth), kRowChipHeight};
}
constexpr Rc kResolution = ToolUnits(0, 2);
constexpr Rc kDirection = ToolUnits(2, 2);
constexpr Rc kLastAll = ToolUnits(5, 2);
constexpr Rc kLastPad = ToolUnits(7, 2);
constexpr Rc kLastLane = ToolUnits(9, 2);
constexpr Rc kChord = ToolUnits(12, 3);
constexpr Rc kShiftRight{kRight - 40, kToolsY, 40, kRowChipHeight};
constexpr Rc kShiftLeft{kShiftRight.x - 46, kToolsY, 40, kRowChipHeight};
constexpr Rc kHalve{kShiftLeft.x - 46, kToolsY, 40, kRowChipHeight};
constexpr Rc kDouble{kHalve.x - 46, kToolsY, 40, kRowChipHeight};

// PATTERNS row
constexpr double kPatternsY = kSequencerY + 434; // 531.98
constexpr Rc kPatternsLabel{kLeft, kPatternsY, kGridX - kLeft - 6, kRowChipHeight};
constexpr Rc PatternButton(int index) { return {kGridX + index * kPatternStride, kPatternsY, kPatternChipWidth, kRowChipHeight}; }
constexpr Rc kLength{kGridX + 16 * kPatternStride + 20, kPatternsY, 80, kRowChipHeight};
constexpr Rc kClear{kRight - 52, kPatternsY, 52, kRowChipHeight};
constexpr Rc kSwap{kClear.x - 56, kPatternsY, 50, kRowChipHeight};
constexpr Rc kCopy{kSwap.x - 56, kPatternsY, 50, kRowChipHeight};
} // namespace Sequencer

// Scene bar (Resync, swing, 8 scenes, launch grid, Copy / Swap)
namespace Scenes {
constexpr double kChipHeight = SimpleTopBar::kUndo.h;
constexpr double kChipY = kSceneBar.y + (kSceneBarHeight - kChipHeight) / 2; // 59.98
constexpr Rc kResync{Sequencer::kLeft, kChipY, 58, kChipHeight};
constexpr Rc kSwing{kResync.maxX() + 10, kChipY, 34, kChipHeight};
constexpr double kLeft = Sequencer::kGridX;
constexpr double kChipWidth = 65;
constexpr double kStride = 70;
constexpr Rc Button(int scene) { return {kLeft + scene * kStride, kChipY, kChipWidth, kChipHeight}; }
constexpr Rc kSwap{Sequencer::kRight - 50, kChipY, 50, kChipHeight};
constexpr Rc kCopy{kSwap.x - 56, kChipY, 50, kChipHeight};
constexpr Rc kLaunchGrid{kCopy.x - 90, kChipY, 80, kChipHeight};
// A loaded track's SWING offer (apply chip + dismiss x), in the gap between
// the last scene and the launch grid; only while offered.
constexpr double kSwingOfferDismissWidth = 16;
constexpr double kSwingOfferX = Button(7).maxX() + 10;
constexpr Rc kSwingOffer{kSwingOfferX, kChipY, kLaunchGrid.x - 10 - kSwingOfferX - kSwingOfferDismissWidth - 4, kChipHeight};
constexpr Rc kSwingOfferDismiss{kSwingOffer.maxX() + 4, kChipY, kSwingOfferDismissWidth, kChipHeight};
} // namespace Scenes

// The 4 track groups (square M, tab, level knob) of a row (mac
// `DrumsL.TrackRow`): the top bar's (`Engines::kRow`) and the mixer's roomier
// one (`Mixer::kTrackRow`). No track SOLO (4 tracks: mute the others).
enum class TrackPart { kMute, kTab };
struct TrackRow {
    double left, chipY, chipHeight, toggleSize, toggleGap, tabWidth, levelGap, levelWidth, groupGap;

    constexpr double GroupWidth() const { return toggleSize + toggleGap + tabWidth + levelGap + levelWidth; }
    constexpr double Width() const { return kEngineCount * GroupWidth() + (kEngineCount - 1) * groupGap; }
    constexpr double GroupX(int engine) const { return left + engine * (GroupWidth() + groupGap); }
    constexpr Rc Level(int engine) const {
        return {GroupX(engine) + toggleSize + toggleGap + tabWidth + levelGap, chipY, levelWidth, chipHeight};
    }
    constexpr Rc Mute(int engine) const {
        return {GroupX(engine), chipY + (chipHeight - toggleSize) / 2, toggleSize, toggleSize};
    }
    constexpr Rc Tab(int engine) const { return {GroupX(engine) + toggleSize + toggleGap, chipY, tabWidth, chipHeight}; }
    // One gesture surface over the whole row.
    constexpr Rc Surface() const { return {left, chipY, Width(), chipHeight}; }
    // The engine whose group holds the surface-local x (gaps count for the
    // group on their left so a swipe never drops out); -1 outside.
    constexpr int EngineAtX(double x) const {
        if (x < 0) return -1;
        const int index = (int)(x / (GroupWidth() + groupGap));
        return index < kEngineCount ? index : -1;
    }
    // A surface-local x's part: M up to halfway into the gap.
    constexpr TrackPart PartAt(double x) const {
        const int engine = EngineAtX(x);
        const double localX = x - (engine < 0 ? 0 : engine) * (GroupWidth() + groupGap);
        return localX < toggleSize + toggleGap / 2 ? TrackPart::kMute : TrackPart::kTab;
    }
    constexpr TrackRow CentredIn(double x, double w) const {
        TrackRow row = *this;
        row.left = x + (w - Width()) / 2;
        return row;
    }
};

// Engines (M [1] o ... M [4] o in the top bar, from the sequencer's left edge)
namespace Engines {
constexpr double kChipHeight = SimpleTopBar::kUndo.h;
constexpr double kChipY = SimpleTopBar::kUndo.y;
// A square M (a bit shorter than the tab) left of each tab; the first M
// lines up with the sequencer's left edge (352).
constexpr TrackRow kRow{Sequencer::kLeft, kChipY, kChipHeight, 22, 6, 69, 4, 20, 22};
constexpr double kLevelWidth = kRow.levelWidth;
constexpr Rc Level(int engine) { return kRow.Level(engine); }
constexpr Rc Tab(int engine) { return kRow.Tab(engine); }
constexpr Rc kSurface = kRow.Surface();
// The MIXER button, one group gap after track 4's level knob.
constexpr Rc kMixerButton{kSurface.maxX() + kRow.groupGap, kChipY, 32, kChipHeight};
} // namespace Engines

// Mixer (mac DrumsL.Mixer): over the sequencer — the 4 tracks (the top bar's
// row moved, an OUTPUT chip above each tab), then the selected track's 16 pad
// strips (pad 1 bottom-left).
namespace Mixer {
// Over the SCENE BAR and the sequencer (the scene bar hides under it): from
// the Browser plate's top (the scene chips' top - 2) down.
constexpr Rc kPlate{Sequencer::kPlate.x, Scenes::kChipY - 2, Sequencer::kPlate.w,
                    Sequencer::kPlate.maxY() - (Scenes::kChipY - 2)};
// The track row: 4 roomier groups than the top bar's, centred, each tab with
// its OUTPUT chip above it (mac `trackRow`).
constexpr double kOutputChipHeight = 13;
constexpr double kOutputChipGap = 8;
constexpr double kTracksY = kPlate.y + 39;
// The OUTPUT chips' / EQ buttons' row, above the tabs.
constexpr double kOutputY = kTracksY - kOutputChipHeight - kOutputChipGap;
constexpr TrackRow kTrackRow = TrackRow{0, kTracksY, Engines::kChipHeight, 22, 8, 92, 8, 24, 40}.CentredIn(kPlate.x, kPlate.w);
constexpr Rc TrackOutput(int engine) { return {kTrackRow.Tab(engine).x, kOutputY, kTrackRow.tabWidth, kOutputChipHeight}; }
// The track's EQ button, above its level knob (the OUTPUT chip's row).
constexpr Rc TrackEq(int engine) { return {kTrackRow.Level(engine).x, kOutputY, kTrackRow.levelWidth, kOutputChipHeight}; }
// The top bar's background behind the row (OUTPUT chips included), so the
// tabs keep their top-bar contrast.
constexpr Rc kTracksPlate = Rc{kTrackRow.left, kOutputY, kTrackRow.Width(), kTrackRow.chipY + kTrackRow.chipHeight - kOutputY}.insetBy(-16, -10);
// CLOSE (hides the mixer, the top bar's chip follows): top-aligned with the
// track row's plate, right edge on the scene bar's Swap.
constexpr Rc kClose{Sequencer::kRight - 64, kTracksPlate.y, 64, Scenes::kChipHeight};
// The open TRACK EQ over the strips: the sampler zone's size (the Simple
// panel's EQ), centred under the track row like the grid.
constexpr Rc kEq{kSamplerZone.x, kTracksPlate.maxY() + (kPlate.maxY() - kTracksPlate.maxY() - kSamplerZone.h) / 2,
                 kSamplerZone.w, kSamplerZone.h};
// The open DELAY FEEDBACK EQ: the track EQ's height and place, the mixer's width.
constexpr Rc kDelayEq{kPlate.x, kEq.y, kPlate.w, kEq.h};
// The PAD ROWS (the sequencer's order: Pad 16 on top) under a column
// header: name, M, S (the sequencer's columns), LEVEL, the three SENDS, OUTPUT.
constexpr double kHeaderY = kTracksPlate.maxY() + 8;
constexpr double kHeaderHeight = 12;
constexpr double kRowsY = kHeaderY + kHeaderHeight + 4;
constexpr double kRowsBottom = kPlate.maxY() - 8;
constexpr double kRowHeight = (double)(int)((kRowsBottom - kRowsY) / Sequencer::kRowCount);
constexpr double kLeft = Sequencer::kLeft;
// The knob columns' centres: LEVEL, then FX A, B, C.
constexpr double kKnobColumnX = Sequencer::kGridX + 28;
constexpr double kKnobColumnStride = 58;
constexpr double KnobColumnCentre(int column) { return kKnobColumnX + column * kKnobColumnStride; }
constexpr double kOutputWidth = 64;
constexpr double kOutputX = KnobColumnCentre(3) + 34;
constexpr double kRowsRight = kOutputX + kOutputWidth + 8;
constexpr Rc Cell(int pad) { return {kLeft, kRowsY + (Sequencer::kRowCount - 1 - pad) * kRowHeight, kRowsRight - kLeft, kRowHeight}; }
constexpr Rc kRowsArea{kLeft, kRowsY, kRowsRight - kLeft, kRowHeight * Sequencer::kRowCount};
inline int PadAt(double x, double y) {
    for (int pad = 0; pad < kPadsPerEngine; ++pad) {
        if (Cell(pad).contains(x, y)) return pad;
    }
    return -1;
}
// Inside a row.
constexpr Rc Name(int pad) { return {Cell(pad).x, Cell(pad).y, Sequencer::kNameWidth, Cell(pad).h}; }
constexpr Rc Activity(int pad) { return {Cell(pad).x + 6, Cell(pad).maxY() - 4, 16, 2}; }
// M at the sequencer's column, S further right (Swift's wider gap).
constexpr double kToggleGap = 12;
constexpr double kSoloX = Sequencer::kMuteX + Sequencer::kToggleWidth + kToggleGap;
constexpr Rc Mute(int pad) { return {Sequencer::kMuteX, Cell(pad).y + 4, Sequencer::kToggleWidth, Cell(pad).h - 8}; }
constexpr Rc Solo(int pad) { return {kSoloX, Cell(pad).y + 4, Sequencer::kToggleWidth, Cell(pad).h - 8}; }
// The very dim rule between two groups of 4 pads (`index` 1..3), from past
// the activity lines to the rows' right edge.
constexpr int kGroupSize = 4;
constexpr int kGroupLineCount = Sequencer::kRowCount / kGroupSize - 1;
constexpr double kGroupLineX = kLeft + 6 + 16 + 18;
constexpr Rc GroupLine(int index) { return {kGroupLineX, kRowsY + index * kGroupSize * kRowHeight - 0.5, kRowsRight - kGroupLineX, 1}; }
// Knob column `column` (0 LEVEL, 1..3 FX A..C) of a row.
constexpr Rc RowKnob(int pad, int column) { return {KnobColumnCentre(column) - 20, Cell(pad).y, 40, Cell(pad).h}; }
constexpr Rc Output(int pad) { return {kOutputX, Cell(pad).y + (Cell(pad).h - 13) / 2, kOutputWidth, 13}; }
constexpr Rc Header(int column) { return {KnobColumnCentre(column) - 25, kHeaderY, 50, kHeaderHeight}; }
constexpr Rc kOutputHeader{kOutputX, kHeaderY, kOutputWidth, kHeaderHeight};
// TRIGGER SAMPLE over the pad names (the pads bar's chip, same state; its
// size spelled here: Pads' constants are declared below).
constexpr Rc kTriggerChip{kLeft + 4, kHeaderY + (kHeaderHeight - 14) / 2, 22, 14};
// The rule between the rows and the FX.
constexpr Rc kDivider{kRowsRight + 12, kHeaderY, 1, kRowsBottom - kHeaderY};

// The SEND EFFECTS: three stacked sections right of the rows.
constexpr Rc kFxArea{kDivider.maxX() + 16, kHeaderY, Sequencer::kRight - 4 - (kDivider.maxX() + 16), kRowsBottom - kHeaderY};
constexpr double kFxGap = 10;
constexpr double kFxSectionHeight = (double)(int)((kFxArea.h - kFxGap * 2) / 3);
constexpr Rc FxSection(int fx) { return {kFxArea.x, kFxArea.y + fx * (kFxSectionHeight + kFxGap), kFxArea.w, kFxSectionHeight}; }
constexpr double kFxTitleHeight = 18;
constexpr Rc FxTitle(int fx) { return {FxSection(fx).x, FxSection(fx).y, FxSection(fx).w, kFxTitleHeight}; }
// The section's big knobs (the sampler's 33 x 46.8 knob cell), left to right.
constexpr double kFxKnobStride = 60;
constexpr double kKnobCellW = 33;
constexpr double kKnobCellH = 46.8;
constexpr Rc FxKnob(int fx, int index) {
    return {FxSection(fx).x + 14 + index * kFxKnobStride,
            FxSection(fx).y + kFxTitleHeight + (FxSection(fx).h - kFxTitleHeight - kKnobCellH) / 2 + 8, kKnobCellW, kKnobCellH};
}
// A switch chip over knob `index` (the sampler's chip row: CHORUS over SPREAD).
constexpr Rc FxChip(int fx, int index) { return {FxKnob(fx, index).x + (kKnobCellW - 49) / 2, FxKnob(fx, index).y - 20, 49, 14}; }
// A track EQ button's size (TrackEq) over knob `index`, centred on the chip
// row (FX B's FEEDBACK EQ).
constexpr Rc FxEqButton(int fx, int index) {
    return {FxChip(fx, index).x + (49 - Engines::Level(0).w) / 2, FxChip(fx, index).y + (14 - kOutputChipHeight) / 2,
            Engines::Level(0).w, kOutputChipHeight};
}
// The two CROSS SENDS (into the other FX), stacked at the right edge: label
// (10 pt) over a kFxCrossKnobSize knob, kFxCrossPair apart.
constexpr double kFxCrossKnobSize = 20;
constexpr double kFxCrossPair = 50;
constexpr Rc FxCross(int fx, int slot) {
    return {FxSection(fx).maxX() - 44,
            FxSection(fx).y + kFxTitleHeight + (FxSection(fx).h - kFxTitleHeight - (kFxCrossPair + 14 + kFxCrossKnobSize)) / 2
                + slot * kFxCrossPair,
            40, 14 + kFxCrossKnobSize};
}
constexpr Rc FxCrossLabel(int fx, int slot) { return {FxCross(fx, slot).x, FxCross(fx, slot).y, 40, 10}; }
constexpr Rc FxCrossKnob(int fx, int slot) {
    return {FxCross(fx, slot).x + (40 - kFxCrossKnobSize) / 2, FxCross(fx, slot).y + 14, kFxCrossKnobSize, kFxCrossKnobSize};
}
// The phaser's STAGES menu (a 3 x 2 grid of 1..6) in knob slot `index`:
// under the knob label, where the dial would be.
constexpr double kFxStagesWidth = 48;
constexpr Rc FxStages(int fx, int index) {
    return {FxKnob(fx, index).x + (kKnobCellW - kFxStagesWidth) / 2, FxKnob(fx, index).y + 18, kFxStagesWidth, 28.8};
}
constexpr Rc FxStagesCell(int fx, int index, int stage) {
    return {FxStages(fx, index).x + ((stage - 1) % 3) * ((kFxStagesWidth - 4) / 3 + 2),
            FxStages(fx, index).y + ((stage - 1) / 3) * ((28.8 - 2) / 2 + 2), (kFxStagesWidth - 4) / 3, (28.8 - 2) / 2};
}
} // namespace Mixer

// Browser (FOLDERS column beside the FILES column, the LOAD dialog shrunk)
namespace Browser {
constexpr double kPlateY = Scenes::kChipY - 2; // 57.98
constexpr Rc kPlate{kBrowser.x + 10, kPlateY, kBrowser.w - 20, kBrowser.maxY() - 10 - kPlateY};
constexpr double kHeaderHeight = 24;
constexpr double kRowHeight = 20;
constexpr double kSideMargin = 6;
constexpr double kColumnGap = 6;
constexpr double kFoldersWidth = 112;
constexpr Rc kFoldersColumn{kPlate.x, kPlate.y, kFoldersWidth, kPlate.h};
constexpr Rc kFilesColumn{kFoldersColumn.maxX() + kColumnGap, kPlate.y,
                          kPlate.maxX() - kFoldersColumn.maxX() - kColumnGap, kPlate.h};
constexpr double kFooterHeight = 20;
constexpr Rc kFoldersHeader{kFoldersColumn.x, kPlate.y, kFoldersColumn.w, kHeaderHeight};
constexpr Rc kFoldersFooter{kFoldersColumn.x, kPlate.maxY() - kFooterHeight, kFoldersColumn.w, kFooterHeight};
constexpr Rc kFolders{kFoldersColumn.x, kFoldersHeader.maxY(), kFoldersColumn.w, kFoldersFooter.y - kFoldersHeader.maxY()};
constexpr Rc kFilesHeader{kFilesColumn.x, kPlate.y, kFilesColumn.w, kHeaderHeight};
// The FILES header: refresh (in the rows' icon column), FILES (on the rows'
// names), folder name, then the search field (a pill, vertically centred)
// close to the column's right edge: kSearchFieldInset from it.
constexpr double kSearchFieldWidth = 69;
constexpr double kSearchFieldHeight = 18;
constexpr double kSearchFontSize = 11;
constexpr double kSearchFieldInset = 4;
constexpr double kSearchFieldRadius = kSearchFieldHeight / 2;
constexpr Rc kSearchField{kFilesHeader.maxX() - kSearchFieldInset - kSearchFieldWidth,
                          kFilesHeader.y + (kHeaderHeight - kSearchFieldHeight) / 2, kSearchFieldWidth, kSearchFieldHeight};
constexpr double kIconColumnWidth = 16;
constexpr Rc kFilesFooter{kFilesColumn.x, kPlate.maxY() - kFooterHeight, kFilesColumn.w, kFooterHeight};
constexpr Rc kParentRow{kFilesColumn.x, kFilesHeader.maxY(), kFilesColumn.w, kRowHeight};
constexpr Rc kFiles{kFilesColumn.x, kParentRow.maxY(), kFilesColumn.w, kFilesFooter.y - kParentRow.maxY()};
constexpr double kFactoryBannerWidth = 186;
constexpr double kFactoryBannerHeight = 132;
constexpr double kFactoryBannerTopMargin = 10;
constexpr double kFactoryBannerBottomMargin = 10;
} // namespace Browser

// The preset name over the Browser's FILES column.
constexpr Rc kPresetName{Browser::kFilesColumn.x, TopBar::kPresetNameY, Browser::kFilesColumn.w, TopBar::kPresetNameH};

// Pads (4 x 4, pad 1 bottom-left ... 16 top-right)
namespace Pads {
constexpr double kMargin = 10;
constexpr double kGap = 5;
constexpr int kColumnCount = 4;
constexpr int kRowCount = 4;
constexpr double kBarHeight = 14;
constexpr double kBarGap = 8;
constexpr double kBarInset = 2;
constexpr Rc kBar{kPads.x + kMargin + kBarInset, kPads.y + 6, kPads.w - kMargin * 2 - kBarInset, kBarHeight};
constexpr double kGridTop = kBar.maxY() + kBarGap;
constexpr double kCellWidth = (kPads.w - kMargin * 2 - kGap * (kColumnCount - 1)) / kColumnCount;
constexpr double kCellHeight = (kPads.maxY() - kMargin - kGridTop - kGap * (kRowCount - 1)) / kRowCount;
constexpr double kCornerRadius = 3;
constexpr double kTriggerChipWidth = 22;
constexpr double kPlayModeChipWidth = 22;
constexpr double kBarChipGap = 6; // the bar's HStack spacing
// The bar's chips, left to right: PAD PLAY MODE, TRIGGER SAMPLE.
constexpr Rc kPlayModeChip{kBar.x, kBar.y, kPlayModeChipWidth, kBarHeight};
constexpr Rc kTriggerChip{kPlayModeChip.maxX() + kBarChipGap, kBar.y, kTriggerChipWidth, kBarHeight};
constexpr double kActivityWidth = 16;

// Pad index 0..15 -> its cell. Row 0 (bottom) = pads 1..4.
constexpr Rc Cell(int pad) {
    const int column = pad % kColumnCount;
    const int row = pad / kColumnCount;
    return {kPads.x + kMargin + column * (kCellWidth + kGap),
            kPads.maxY() - kMargin - kCellHeight - row * (kCellHeight + kGap), kCellWidth, kCellHeight};
}
// The pad under a canvas point, -1 when none.
inline int PadAt(double x, double y) {
    for (int pad = 0; pad < kColumnCount * kRowCount; ++pad) {
        if (Cell(pad).contains(x, y)) return pad;
    }
    return -1;
}
} // namespace Pads
} // namespace DL

} // namespace vst3
} // namespace oxo
