//
//  OxoWinDrumsSequencer.h
//  The SEQUENCER panel, the SCENE BAR and the ENGINE TABS of the Windows
//  editor — the C++ twins of Shared/DrumsSequencerView.swift,
//  DrumsSceneBar.swift and `DrumsEngineTabs` (DrumsRootView.swift). Every
//  view reads the editor's `drumsmodel::UiState` at draw time and reports
//  gestures through std::function callbacks; the editor owns the model and
//  talks to the engine.
//
//  Sequencer: ruler, 16 GATE rows (Pad 16 top .. Pad 1 bottom: name = select,
//  M / S paint columns, the visible steps with the Geist mouse tools of
//  Shared/DrumsGateGestures.swift — see "Gate grid tools" below; the RULER
//  zooms / pans the steps like the audio editor's, see "Ruler"),
//  the parameter LANE of the selected pad (kind dropdown + SMOOTH knob;
//  drag = value from the pointer height, double click = default, triple =
//  reset lane; toggle lanes cycle), every lane's LAST STEP marker, the PAGES
//  row (pages with the playhead dot, Last A / P / L, resolution, direction,
//  x2 / 2, shift) and the PATTERNS row (16 chips with presence lines and the
//  launch fill, launch grid, Copy / Swap arm a tool — the candidates blink at
//  2 Hz — and Clear). The PLAYHEAD is drawn per lane (polymetric) from the
//  engine's monotonic step; `tick()` invalidates only what moves.
//

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cctype>
#include <climits>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

#include "OxoWinDrumsLayout.h"
#include "OxoWinDrumsModel.h"
#include "OxoWinUi.h"
#include "vstgui/lib/cview.h"
#include "vstgui/lib/events.h"

namespace oxo {
namespace vst3 {
namespace winui {

// ---- Shared chrome ------------------------------------------------------------

// `DrumsSeqChip` / `DrumsSceneChip`: lit in the accent pair when selected, a
// `presence` line at the bottom (a gate on somewhere), an optional trailing
// chevron, `progress` 0..1 = a launch fill growing from the left.
struct SeqChipLook {
    std::string label;
    bool lit = false;
    bool presence = false;
    bool chevron = false;
    double progress = -1.0;
    double alpha = 1.0;
    double fontSize = 10.0;
    double padding = 0.0;
};

inline void DrawSeqChip(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, const SeqChipLook &look) {
    const double radius = T.seqButtonRadius;
    auto clip = VSTGUI::owned(context->createRoundRectGraphicsPath(rect, radius));
    if (look.progress >= 0.0) {
        FillRound(context, rect, radius, Fade(T.seqButtonBg, look.alpha));
        const double w = rect.getWidth() * std::clamp(look.progress, 0.0, 1.0);
        if (w > 0.0 && clip) {
            context->saveGlobalState();
            context->setClipRect(VSTGUI::CRect(rect.left, rect.top, rect.left + w, rect.bottom));
            FillRound(context, rect, radius, Fade(T.accent, look.alpha));
            context->restoreGlobalState();
        }
    } else {
        FillRound(context, rect, radius, Fade(look.lit ? T.accent : T.seqButtonBg, look.alpha));
    }
    const VSTGUI::CColor fg = Fade(look.lit ? T.accentText : T.seqButtonText, look.alpha);
    context->setFont(SystemSemibold(look.fontSize));
    context->setFontColor(fg);
    const double chevronW = look.chevron ? 10.0 : 0.0;
    VSTGUI::CRect textRect = rect;
    textRect.left += look.padding;
    textRect.right -= look.padding + chevronW;
    const std::string shown = EllipsizedToWidth(context, look.label, std::max(textRect.getWidth(), 0.0));
    const double textW = context->getStringWidth(shown.c_str());
    const double totalW = textW + chevronW;
    const double left = rect.left + (rect.getWidth() - totalW) / 2.0;
    context->drawString(shown.c_str(), VSTGUI::CRect(left, rect.top, left + textW, rect.bottom), VSTGUI::kLeftText);
    if (look.chevron) {
        // "chevron.down" 7-8 pt bold: a small V.
        const double cx = left + textW + 4.0 + 3.0, cy = rect.getCenter().y;
        context->setFrameColor(fg);
        context->setLineWidth(1.4);
        context->setLineStyle(VSTGUI::kLineSolid);
        context->drawLine(VSTGUI::CPoint(cx - 3.0, cy - 1.5), VSTGUI::CPoint(cx, cy + 1.5));
        context->drawLine(VSTGUI::CPoint(cx, cy + 1.5), VSTGUI::CPoint(cx + 3.0, cy - 1.5));
    }
    if (look.presence) {
        context->setFillColor(Fade(T.accent, look.alpha));
        context->drawRect(VSTGUI::CRect(rect.left + 3.0, rect.bottom - 1.0, rect.right - 3.0, rect.bottom), VSTGUI::kDrawFilled);
    }
}

// `DrumsTinyToggle`: "M" / "S" in 8 pt bold (`fontSize`), ON = the mute /
// solo colour with the accent text, OFF = the seq labels at 0.85.
// `outlined`: a very dim border (the mixer's: shows the button's size).
inline void DrawTinyToggle(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, bool mute, bool on, bool outlined = false,
                           double fontSize = 8.0) {
    if (on) FillRound(context, rect, 2.0, mute ? T.muteActive : T.soloActive);
    if (outlined) StrokeRound(context, rect, 2.0, Fade(T.seqLabels, 0.18), 1.0);
    context->setFont(SystemBold(fontSize));
    context->setFontColor(on ? T.accentText : Fade(T.seqLabels, 0.85));
    context->drawString(mute ? "M" : "S", rect, VSTGUI::kCenterText);
}

// `DrumsRowLabel`: 8.5 semibold, kerning 1.5, seq labels at 0.55, leading.
inline void DrawRowLabel(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, const std::string &text) {
    context->setFont(SystemSemibold(8.5));
    context->setFontColor(Fade(T.seqLabels, 0.55));
    VSTGUI::CRect r = rect;
    r.left += 2.0;
    DrawSpacedStringAligned(context, text, r, 1.5, VSTGUI::kLeftText);
}

// The swing / SMOOTH mini knob (oxo_steps' `TopBarSwingKnob`): a 270-degree
// arc, 15 pt, the ring in `knob_outer_ring`, the value in the accent, a
// 1.5 x 4 pointer in `topbar_text`; the caption under it.
inline void DrawArcKnob(VSTGUI::CDrawContext *context, const VSTGUI::CRect &cell, double normalized,
                        const std::string &caption, double captionAlpha = 0.55) {
    const double size = 15.0, line = 1.6;
    const VSTGUI::CPoint c(cell.getCenter().x, cell.top + (cell.getHeight() - size - 1.0 - 9.0) / 2.0 + size / 2.0);
    const VSTGUI::CRect box(c.x - size / 2.0, c.y - size / 2.0, c.x + size / 2.0, c.y + size / 2.0);
    const double startDeg = 135.0, sweep = 270.0;
    context->setLineWidth(line);
    context->setLineStyle(VSTGUI::CLineStyle(VSTGUI::CLineStyle::kLineCapRound));
    auto ring = VSTGUI::owned(context->createGraphicsPath());
    if (ring) {
        ring->addArc(box, startDeg, startDeg + sweep, true);
        context->setFrameColor(T.knobOuterRing);
        context->drawGraphicsPath(ring, VSTGUI::CDrawContext::kPathStroked);
    }
    const double n = std::clamp(normalized, 0.0, 1.0);
    if (n > 0.0) {
        auto value = VSTGUI::owned(context->createGraphicsPath());
        if (value) {
            value->addArc(box, startDeg, startDeg + sweep * n, true);
            context->setFrameColor(T.accent);
            context->drawGraphicsPath(value, VSTGUI::CDrawContext::kPathStroked);
        }
    }
    // Pointer: from the centre outwards along the value angle (-135 + n * 270
    // from 12 o'clock, clockwise), 4 pt long, 1.5 wide.
    const double angle = (-135.0 + n * 270.0 - 90.0) * 3.14159265358979323846 / 180.0;
    const double r0 = size * 0.22 - 2.0, r1 = size * 0.22 + 2.0;
    context->setLineWidth(1.5);
    context->setFrameColor(T.topbarText);
    context->drawLine(VSTGUI::CPoint(c.x + std::cos(angle) * r0, c.y + std::sin(angle) * r0),
                      VSTGUI::CPoint(c.x + std::cos(angle) * r1, c.y + std::sin(angle) * r1));
    context->setLineStyle(VSTGUI::kLineSolid);
    if (!caption.empty()) {
        context->setFont(SystemSemibold(7.0));
        context->setFontColor(Fade(T.seqLabels, captionAlpha));
        context->drawString(caption.c_str(), VSTGUI::CRect(cell.left - 10.0, box.bottom + 1.0, cell.right + 10.0, box.bottom + 10.0),
                            VSTGUI::kCenterText);
    }
}

// ---- Sequencer panel ----------------------------------------------------------

class DrumsSequencerPanel : public VSTGUI::CView {
public:
    explicit DrumsSequencerPanel(const drumsmodel::UiState *state)
        : VSTGUI::CView(DL::kSequencer.rect()), state_(state) {}

    // Gate rows
    std::function<void(int pad)> onSelectPad;
    std::function<void(int pad, int step, bool on)> onSetGate;
    // Gate grid tools: one cell written as is (no last-step mode), the
    // gesture's engine EditGroup (OxoDrumsEditGroupPhase: 0 begin, 1 flush,
    // 2 end) and the pointer's cursor (GateCursor).
    std::function<void(int pad, int lane, int step, int value)> onWriteCell;
    std::function<void(int phase)> onEditGroup;
    std::function<void(int cursor)> onGateCursor;
    std::function<void(int pad, bool on)> onSetMute;
    std::function<void(int pad, bool on)> onSetSolo;
    // Parameter lane (the editor applies the LAST-step modes)
    std::function<void(int pad, int lane, int step, int value)> onSetLaneValue;
    std::function<void(int pad, int lane)> onResetLane;
    std::function<void(int pad, int lane, int smooth)> onSetLaneSmooth;
    // POSITION's "Spread on >": the bar-count dropdown (editor SpreadSlices).
    std::function<void(const VSTGUI::CRect &anchor)> onOpenSpread;
    std::function<void(const VSTGUI::CRect &anchor)> onOpenLaneKind;
    // The bar counter: /4 <-> /8.
    std::function<void()> onToggleBarCounter;
    // PAGES row
    // The zoom / pan (ruler, page jumps, fit): the editor stores it.
    std::function<void(const drumsmodel::ViewState &view)> onSetView;
    std::function<void(drumsmodel::LastStepMode mode)> onLastStepMode;
    std::function<void(const VSTGUI::CRect &anchor)> onOpenResolution;
    std::function<void(const VSTGUI::CRect &anchor)> onOpenDirection;
    std::function<void()> onOpenChord;
    std::function<void()> onDouble;
    std::function<void()> onHalve;
    std::function<void(int delta)> onShift;
    // PATTERNS row
    std::function<void(int index)> onTapPattern;
    // Right-clicks: a row name (the clipboard menu: pattern shown + pad
    // sequence), a pattern chip (that pattern's copy / paste).
    std::function<void(int pad, const VSTGUI::CRect &anchor)> onRowMenu;
    std::function<void(int index, const VSTGUI::CRect &anchor)> onPatternMenu;
    // A PATTERNS chip pressed and moved: the editor's system drag (mac
    // `handOffPatternDrag`).
    std::function<void(int index)> onBeginPatternDrag;
    std::function<void(const VSTGUI::CRect &anchor)> onOpenLaunchGrid;
    std::function<void(drumsmodel::PatternTool tool)> onArmTool;
    std::function<void()> onClear;
    // A control's value for the readout strip (name, value).
    std::function<void(const std::string &, const std::string &)> onReadout;

    enum GateCursor { kGateCursorArrow, kGateCursorPencil, kGateCursorEraser, kGateCursorSelect,
                      kGateCursorMove, kGateCursorMoveDrag, kGateCursorCopy,
                      kGateCursorVelocity, kGateCursorZoom, kGateCursorResizeStart, kGateCursorResizeEnd,
                      kGateCursorFileDrag, kGateCursorFileCopy };

    // 30 Hz: the playhead, the launch fill and the armed tools' blink are
    // the only things that move without an edit.
    void tick(double nowMs) {
        if (state_ == nullptr) return;
        const bool blinking = state_->patternTool != drumsmodel::PatternTool::kNone
                              || state_->lastStepMode != drumsmodel::LastStepMode::kOff;
        const int blinkPhase = blinking ? (int)(nowMs / 500.0) % 2 : 0;
        const int playhead = state_->hasPlayhead ? (int)(state_->playheadGlobalStep & 0x7FFFFFFF) : -1;
        const int pending = state_->PendingPattern();
        const double progress = pending >= 0 ? state_->launchProgress : -1.0;
        if (blinkPhase != lastBlinkPhase_ || playhead != lastPlayhead_ || std::abs(progress - lastProgress_) > 0.004
            || pending != lastPending_) {
            lastBlinkPhase_ = blinkPhase;
            lastPlayhead_ = playhead;
            lastProgress_ = progress;
            lastPending_ = pending;
            invalid();
        }
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        if (state_ == nullptr) return;
        namespace S = DL::Sequencer;
        const drumsmodel::UiState &st = *state_;
        const drumsmodel::Summary &summary = st.summary;
        const drumsmodel::Pattern &pattern = st.pattern;
        const int selectedPad = summary.selectedPad;
        // The visible steps (the ruler's zoom / pan) and a step boundary's x.
        const drumsmodel::Viewport port = st.view.Port();
        const int firstStep = port.FirstVisible(), lastStep = port.LastVisible();
        auto stepX = [&](int step) { return S::kGridX + port.X(step, S::kGridWidth); };
        auto clipped = [&](int step, double &x0, double &x1) {
            x0 = std::max(stepX(step), S::kGridX);
            x1 = std::min(stepX(step + 1), S::kGridX + S::kGridWidth);
            return x1 > x0;
        };

        FillRound(context, S::kPlate.rect(), 8.0, T.seqBg);
        // Wash under the selected pad's row, and the HOVERED one (the same
        // colour, much dimmer; mac `DrumsRowWash`).
        for (int row = 0; row < S::kRowCount; ++row) {
            const bool selected = S::PadOfRow(row) == selectedPad;
            if (!selected && row != hoverRow_) continue;
            context->setFillColor(selected ? T.seqRowSelectedBg : Fade(T.seqRowSelectedBg, kHoverRowAlpha));
            context->drawRect(S::RowBand(row).rect(), VSTGUI::kDrawFilled);
        }
        // Playhead cells (under the grid lines): one per gate row + the lane.
        if (st.hasPlayhead) {
            context->setFillColor(T.seqPlayheadBg);
            double x0 = 0.0, x1 = 0.0;
            for (int row = 0; row < S::kRowCount; ++row) {
                const int step = st.PlayheadStep(S::PadOfRow(row), drumsmodel::kLaneGate);
                if (step < 0 || !clipped(step, x0, x1)) continue;
                const double y = S::kRowsY + row * S::kRowHeight;
                context->drawRect(VSTGUI::CRect(x0, y, x1, y + S::kRowHeight), VSTGUI::kDrawFilled);
            }
            const int laneStep = st.PlayheadStep(selectedPad, st.laneKind);
            if (laneStep >= 0 && clipped(laneStep, x0, x1)) {
                context->drawRect(VSTGUI::CRect(x0, S::kLaneY, x1, S::kLaneY + S::kLaneHeight), VSTGUI::kDrawFilled);
            }
        }
        DrawGridLines(context, S::kGrid.rect(), S::kRowCount, port, T.seqGrid, 1.0);
        // The selected row's lines AGAIN, in `seq_row_selected_fg` (mac
        // `DrumsGridDrawing.selectedRowScale`): `seq_grid` can be the
        // row's own colour (gray on gray). Its top and bottom lines included.
        for (int row = 0; row < S::kRowCount; ++row) {
            if (S::PadOfRow(row) != selectedPad) continue;
            const VSTGUI::CRect grid = S::kGrid.rect();
            const double rowH = grid.getHeight() / S::kRowCount;
            context->saveGlobalState();
            context->setClipRect(VSTGUI::CRect(grid.left, grid.top + std::round(row * rowH), grid.right,
                                               grid.top + std::round((row + 1) * rowH) + 1.0));
            DrawGridLines(context, grid, S::kRowCount, port, T.seqRowSelectedFg, kSelectedRowGridScale);
            context->restoreGlobalState();
        }
        DrawGridLines(context, S::kLaneArea.rect(), 1, port, T.seqGrid, 1.0);

        // Ruler: the step number every beat (every 2 beats when too dense).
        {
            context->saveGlobalState();
            context->setClipRect(S::kRuler.rect());
            context->setFont(SystemSemibold(9.0));
            context->setFontColor(Fade(T.seqLabels, 0.7));
            const int every = S::kGridWidth / port.length * 4.0 >= 24.0 ? 4 : 8;
            for (int step = firstStep; step <= lastStep; ++step) {
                if (step % every != 0) continue;
                const double x = stepX(step) + S::kStepInsetX;
                context->drawString(std::to_string(step + 1).c_str(),
                                    VSTGUI::CRect(x, S::kRulerY, x + 40.0, S::kRulerY + S::kRulerHeight), VSTGUI::kLeftText);
            }
            // The zoom hint: a dim "magnifyingglass", fixed over the labels.
            const VSTGUI::CRect glass = S::kRulerGlass.rect();
            const VSTGUI::CPoint c(glass.getCenter().x - 1.0, glass.getCenter().y - 1.0);
            const double r = 2.9, k = 0.70710678;
            context->setFrameColor(Fade(T.seqLabels, 0.28));
            context->setLineWidth(1.1);
            context->setLineStyle(VSTGUI::CLineStyle(VSTGUI::CLineStyle::kLineCapRound));
            context->drawEllipse(VSTGUI::CRect(c.x - r, c.y - r, c.x + r, c.y + r), VSTGUI::kDrawStroked);
            context->drawLine(VSTGUI::CPoint(c.x + r * k, c.y + r * k), VSTGUI::CPoint(c.x + r * k + 2.6, c.y + r * k + 2.6));
            context->setLineStyle(VSTGUI::kLineSolid);
            context->restoreGlobalState();
        }
        // The probability COUNTER (the selected pad's gate loop) over the
        // pad names, dimmed like an empty pad's name.
        {
            VSTGUI::CRect counter = S::kBarCounter.rect();
            counter.left += 6.0;
            context->setFont(SystemSemibold(9.0));
            context->setFontColor(Fade(T.seqLabels, 0.45));
            context->drawString(st.BarCounterLabel().c_str(), counter, VSTGUI::kLeftText);
        }

        // Gate rows
        for (int row = 0; row < S::kRowCount; ++row) {
            const int pad = S::PadOfRow(row);
            const drumsmodel::PadInfo &info = summary.Pad(pad);
            const bool selected = selectedPad == pad;
            const drumsmodel::PadLanes &lanes = pattern.pads[(std::size_t)pad];
            VSTGUI::CRect name = S::Name(row).rect();
            name.left += 6.0;
            context->setFont(selected ? SystemBold(9.5) : SystemSemibold(9.5));
            context->setFontColor(selected ? T.seqRowSelectedFg : Fade(T.seqLabels, info.hasSample ? 1.0 : 0.45));
            context->drawString(EllipsizedToWidth(context, info.name, name.getWidth()).c_str(), name, VSTGUI::kLeftText);
            DrawTinyToggle(context, S::Mute(row).rect(), true, info.mute);
            DrawTinyToggle(context, S::Solo(row).rect(), false, info.solo);
            const drumsmodel::Lane &gate = lanes[drumsmodel::kLaneGate];
            const drumsmodel::Lane &velocity = lanes[drumsmodel::kLaneVelocity];
            const drumsmodel::Lane &repeats = lanes[drumsmodel::kLaneRepeats];
            const VSTGUI::CRect grid = S::kGrid.rect();
            context->saveGlobalState();
            context->setClipRect(grid);
            const double y = S::kRowsY + row * S::kRowHeight;
            // REPEATS: the note's first step split by dimmed lines.
            const auto drawRepeats = [&](int step, const VSTGUI::CRect &block) {
                const int count = std::clamp(repeats.steps[(std::size_t)step], 1, drumsmodel::LaneRangeOf(drumsmodel::kLaneRepeats).hi);
                const double s0 = stepX(step), s1 = stepX(step + 1);
                context->setFillColor(VSTGUI::CColor(0, 0, 0, 120));
                for (int k = 1; k < count; ++k) {
                    const double x = s0 + (s1 - s0) * k / count;
                    if (x <= block.left + 1.0 || x >= block.right - 1.0) continue;
                    context->drawRect(VSTGUI::CRect(x - 0.5, block.top, x + 0.5, block.bottom), VSTGUI::kDrawFilled);
                }
            };
            for (int step = std::max(firstStep, gate.lastStep); step <= lastStep; ++step) {
                context->setFillColor(Fade(T.seqGrid, 0.18));
                context->drawRect(VSTGUI::CRect(stepX(step), y, stepX(step + 1), y + S::kRowHeight), VSTGUI::kDrawFilled);
            }
            // NOTES: one bar over the steps each covers; the part past the
            // row's last step (not heard) faded.
            for (int step = 0; step <= lastStep; ++step) {
                const int length = gate.steps[(std::size_t)step];
                if (length <= 0) continue;
                const int end = std::min(step + length, drumsmodel::kStepCount);
                if (end <= firstStep) continue;
                const double unit = (double)std::clamp(velocity.steps[(std::size_t)step], 0, 127) / 127.0;
                const double alpha = 0.3 + 0.7 * unit;
                const VSTGUI::CColor color = IsGateSelected(pad, step) ? T.seqSelection : T.seqStepActive;
                const VSTGUI::CRect block = NoteBlock(row, step, end);
                const int heard = std::min(end, std::max(gate.lastStep, step));
                if (heard >= end) {
                    FillRound(context, block, 2.0, Fade(color, alpha));
                    drawRepeats(step, block);
                    continue;
                }
                const double cut = stepX(heard);
                VSTGUI::CRect loud(block.left, block.top, cut, block.bottom), faded(cut, block.top, block.right, block.bottom);
                loud.bound(grid);
                faded.bound(grid);
                if (!loud.isEmpty()) {
                    context->setClipRect(loud);
                    FillRound(context, block, 2.0, Fade(color, alpha));
                }
                if (!faded.isEmpty()) {
                    context->setClipRect(faded);
                    FillRound(context, block, 2.0, Fade(color, alpha * 0.3));
                }
                context->setClipRect(grid);
                drawRepeats(step, block);
            }
            context->restoreGlobalState();
        }
        // Notes a drag in progress removes / cuts: dashed outlines at their span.
        if (!gateGhosts_.empty()) {
            context->saveGlobalState();
            context->setClipRect(S::kGrid.rect());
            const VSTGUI::CCoord dashes[] = {2.0, 2.0};
            context->setLineStyle(VSTGUI::CLineStyle(VSTGUI::CLineStyle::kLineCapButt, VSTGUI::CLineStyle::kLineJoinMiter,
                                                     0.0, 2, dashes));
            for (const drumsmodel::GateNote &ghost : gateGhosts_) {
                for (int row = 0; row < S::kRowCount; ++row) {
                    if (S::PadOfRow(row) != ghost.pad) continue;
                    StrokeRound(context, NoteBlock(row, ghost.step, std::min(ghost.End(), drumsmodel::kStepCount)), 2.0,
                                Fade(T.seqStepActive, 0.45));
                }
            }
            context->setLineStyle(VSTGUI::kLineSolid);
            context->restoreGlobalState();
        }
        // The Shift-drag selection rectangle: outline over a light wash.
        if (gateMode_ == GateMode::kMarquee && marqueeDragged_) {
            context->setFillColor(Fade(T.seqSelection, 0.12));
            context->drawRect(marquee_, VSTGUI::kDrawFilled);
            context->setFrameColor(T.seqSelection);
            context->setLineWidth(1.0);
            context->setLineStyle(VSTGUI::kLineSolid);
            VSTGUI::CRect outline = marquee_;
            outline.inset(0.5, 0.5);
            context->drawRect(outline, VSTGUI::kDrawStroked);
        }

        // Parameter lane
        {
            const int kind = st.laneKind;
            const drumsmodel::PadLanes &lanes = pattern.pads[(std::size_t)selectedPad];
            const drumsmodel::Lane &lane = lanes[kind];
            const drumsmodel::Lane &gate = lanes[drumsmodel::kLaneGate];
            const int waveCount = st.selectedPadWaveCount;
            std::string label = drumsmodel::LaneLabel(kind);
            if (kind == drumsmodel::kLanePosition) label = waveCount > 0 ? "SLICE /" + std::to_string(waveCount) : "NO DIVISION";
            SeqChipLook kindLook;
            kindLook.label = label;
            kindLook.presence = lanes.IsUsed(kind);
            kindLook.chevron = true;
            DrawSeqChip(context, S::kLaneKindField.rect(), kindLook);
            if (drumsmodel::LaneIsSmoothable(kind)) {
                DrawRowLabel(context, S::kLaneSmoothLabel.rect(), "SMOOTH");
                const double shown = smoothDragDisplay_ >= 0.0 ? smoothDragDisplay_ : (double)lane.smooth;
                DrawArcKnob(context, S::kLaneSmoothKnob.rect(), shown / 100.0,
                            lane.smooth == 0 ? std::string() : std::to_string(lane.smooth));
            }
            if (kind == drumsmodel::kLanePosition && waveCount > 0) {
                VSTGUI::CRect r = S::kLaneSliceSpread.rect();
                r.left += 2.0;
                const VSTGUI::CColor fg = Fade(T.seqLabels, 0.75);
                context->setFont(SystemSemibold(9.0));
                context->setFontColor(fg);
                DrawSpacedStringAligned(context, "Spread on", r, 0.5, VSTGUI::kLeftText);
                // "chevron.right" 7 pt bold: a small >.
                const double cx = r.left + context->getStringWidth("Spread on") + 9 * 0.5 + 4.0 + 1.5;
                const double cy = r.getCenter().y;
                context->setFrameColor(fg);
                context->setLineWidth(1.4);
                context->setLineStyle(VSTGUI::kLineSolid);
                context->drawLine(VSTGUI::CPoint(cx - 1.5, cy - 3.0), VSTGUI::CPoint(cx + 1.5, cy));
                context->drawLine(VSTGUI::CPoint(cx + 1.5, cy), VSTGUI::CPoint(cx - 1.5, cy + 3.0));
            }
            const drumsmodel::LaneRange range = drumsmodel::LaneRangeFor(kind, waveCount);
            const LabelLayout labels = LaneLabelLayout(context, kind, range, stepX(firstStep + 1) - stepX(firstStep));
            context->saveGlobalState();
            context->setClipRect(S::kLaneArea.rect());
            for (int step = firstStep; step <= lastStep; ++step) {
                const VSTGUI::CRect cell(stepX(step), S::kLaneY, stepX(step + 1), S::kLaneY + S::kLaneHeight);
                DrawLaneCell(context, cell, kind, range, lane.steps[(std::size_t)step],
                             gate.steps[(std::size_t)step] != 0, step >= lane.lastStep, labels);
            }
            context->restoreGlobalState();
        }

        // LAST STEP markers: a 2 pt line on the boundary after the last step
        // when it is in view.
        {
            context->setFillColor(T.seqLastStep);
            auto markerX = [&](int last, double &x) {
                const double local = port.X(last, S::kGridWidth);
                if (local <= 0.001 || local > S::kGridWidth + 0.001) return false;
                x = S::kGridX + local - 1.0;
                return true;
            };
            double x = 0.0;
            for (int row = 0; row < S::kRowCount; ++row) {
                if (!markerX(pattern.pads[(std::size_t)S::PadOfRow(row)][drumsmodel::kLaneGate].lastStep, x)) continue;
                const double y = S::kRowsY + row * S::kRowHeight;
                context->drawRect(VSTGUI::CRect(x, y, x + 2.0, y + S::kRowHeight), VSTGUI::kDrawFilled);
            }
            if (markerX(pattern.pads[(std::size_t)selectedPad][st.laneKind].lastStep, x)) {
                const VSTGUI::CRect area = S::kLaneArea.rect();
                context->drawRect(VSTGUI::CRect(x, area.top, x + 2.0, area.bottom), VSTGUI::kDrawFilled);
            }
        }

        // PATTERN row (the shown pattern's settings + tools)
        DrawRowLabel(context, S::kToolsLabel.rect(), "PATTERN");
        // Last A / P / L armed: the chip itself blinks (the grid cannot show the target).
        const auto drawLastChip = [&](const VSTGUI::CRect &rect, const char *label, drumsmodel::LastStepMode mode) {
            SeqChipLook look{label, st.lastStepMode == mode};
            look.alpha = look.lit && lastBlinkPhase_ == 0 ? 0.45 : 1.0;
            DrawSeqChip(context, rect, look);
        };
        drawLastChip(S::kLastAll.rect(), "Last A", drumsmodel::LastStepMode::kAllLanes);
        drawLastChip(S::kLastPad.rect(), "Last P", drumsmodel::LastStepMode::kPadLanes);
        drawLastChip(S::kLastLane.rect(), "Last L", drumsmodel::LastStepMode::kCurrentLane);
        // CHORD MEMORY: lit while the selected pad has an offset in this pattern.
        DrawSeqChip(context, S::kChord.rect(), SeqChipLook{pattern.pads[(std::size_t)selectedPad].ChordLabel(), pattern.pads[(std::size_t)selectedPad].HasChord()});
        {
            SeqChipLook look;
            look.label = drumsmodel::ResolutionLabel(pattern.resolution);
            look.chevron = true;
            DrawSeqChip(context, S::kResolution.rect(), look);
            const std::vector<std::string> &directions = drumsmodel::DirectionLabels();
            SeqChipLook direction;
            direction.label = directions[(std::size_t)std::clamp(pattern.direction, 0, (int)directions.size() - 1)];
            direction.chevron = true;
            DrawSeqChip(context, S::kDirection.rect(), direction);
        }
        DrawSeqChip(context, S::kDouble.rect(), SeqChipLook{"x2"});
        DrawSeqChip(context, S::kHalve.rect(), SeqChipLook{"/2"});
        DrawSeqChip(context, S::kShiftLeft.rect(), SeqChipLook{"\xE2\x86\x90"});
        DrawSeqChip(context, S::kShiftRight.rect(), SeqChipLook{"\xE2\x86\x92"});

        // PATTERNS row
        DrawRowLabel(context, S::kPatternsLabel.rect(), "PATTERNS");
        const bool armed = st.patternTool != drumsmodel::PatternTool::kNone;
        const bool dimmed = armed && lastBlinkPhase_ == 0;
        const int pending = st.PendingPattern();
        for (int index = 0; index < drumsmodel::kPatternsPerEngine; ++index) {
            SeqChipLook look;
            look.label = std::to_string(index + 1);
            look.lit = pattern.index == index;
            look.presence = st.PatternHasEvents(index);
            if (pending == index) look.progress = std::max(st.launchProgress, 0.0);
            look.alpha = (dimmed && !look.lit ? 0.45 : 1.0) * (st.patternDragSource == index ? 0.6 : 1.0);
            DrawSeqChip(context, S::PatternButton(index).rect(), look);
            // A `.mid` dragged over the sequencer: the pattern it replaces.
            if (st.dropTargetPattern == index) {
                VSTGUI::CRect ring = S::PatternButton(index).rect();
                ring.inset(1.0, 1.0);
                StrokeRound(context, ring, T.seqButtonRadius, T.accent, 2.0);
            }
        }
        {
            SeqChipLook look;
            look.label = drumsmodel::LaunchGridLabel(st.launchGrid);
            look.chevron = true;
            DrawSeqChip(context, S::kLength.rect(), look);
        }
        {
            SeqChipLook copy{"Copy", st.patternTool == drumsmodel::PatternTool::kCopy};
            copy.alpha = dimmed && copy.lit ? 0.45 : 1.0;
            DrawSeqChip(context, S::kCopy.rect(), copy);
            SeqChipLook swap{"Swap", st.patternTool == drumsmodel::PatternTool::kSwap};
            swap.alpha = dimmed && swap.lit ? 0.45 : 1.0;
            DrawSeqChip(context, S::kSwap.rect(), swap);
            DrawSeqChip(context, S::kClear.rect(), SeqChipLook{"Clear"});
        }
    }

    // ---- Mouse ---------------------------------------------------------------

    void onMouseDownEvent(VSTGUI::MouseDownEvent &event) override {
        if (state_ == nullptr) return;
        namespace S = DL::Sequencer;
        const VSTGUI::CPoint p = event.mousePosition;
        // Gate grid: left = pencil / select / move, right = eraser / delete.
        if ((event.buttonState.isLeft() || event.buttonState.isRight()) && S::kGrid.contains(p.x, p.y)) {
            event.consumed = true;
            gesture_ = Gesture::kGate;
            GateDown(event.buttonState.isRight(), p, event.modifiers, event.clickCount);
            return;
        }
        if (event.buttonState.isRight()) {
            for (int row = 0; row < S::kRowCount; ++row) {
                if (!S::Name(row).contains(p.x, p.y)) continue;
                event.consumed = true;
                if (onRowMenu) onRowMenu(S::PadOfRow(row), S::Name(row).rect());
                return;
            }
            for (int index = 0; index < drumsmodel::kPatternsPerEngine; ++index) {
                if (!S::PatternButton(index).contains(p.x, p.y)) continue;
                event.consumed = true;
                if (onPatternMenu) onPatternMenu(index, S::PatternButton(index).rect());
                return;
            }
            return;
        }
        if (!event.buttonState.isLeft()) return;
        const drumsmodel::UiState &st = *state_;
        event.consumed = true;
        if (S::kBarCounter.contains(p.x, p.y)) {
            if (onToggleBarCounter) onToggleBarCounter();
            return;
        }
        // Ruler: drag = zoom / pan, double-click = fit the longest last step.
        if (S::kRulerHit.contains(p.x, p.y)) {
            if (event.clickCount >= 2) {
                drumsmodel::ViewState next = st.view;
                next.Fit(st.LongestLastStep());
                SetView(next);
                return;
            }
            gesture_ = Gesture::kRuler;
            rulerAnchorStep_ = st.view.Port().StepAt(p.x - S::kGridX, S::kGridWidth);
            rulerStartZoom_ = st.view.zoom;
            dragStart_ = p;
            rulerMoved_ = false;
            return;
        }
        // M / S columns
        if (S::kMuteColumn.contains(p.x, p.y) || S::kSoloColumn.contains(p.x, p.y)) {
            const bool mute = S::kMuteColumn.contains(p.x, p.y);
            const int row = (int)((p.y - S::kRowsY) / S::kRowHeight);
            if (row < 0 || row >= S::kRowCount) return;
            const int pad = S::PadOfRow(row);
            const drumsmodel::PadInfo &info = st.summary.Pad(pad);
            gesture_ = mute ? Gesture::kMute : Gesture::kSolo;
            togglePaintValue_ = mute ? !info.mute : !info.solo;
            lastPad_ = pad;
            if (mute) { if (onSetMute) onSetMute(pad, togglePaintValue_); }
            else if (onSetSolo) onSetSolo(pad, togglePaintValue_);
            return;
        }
        // Row names
        for (int row = 0; row < S::kRowCount; ++row) {
            if (S::Name(row).contains(p.x, p.y)) {
                if (onSelectPad) onSelectPad(S::PadOfRow(row));
                return;
            }
        }
        // Parameter lane
        if (S::kLaneArea.contains(p.x, p.y)) {
            BeginLanePress(p);
            return;
        }
        if (S::kLaneKindField.contains(p.x, p.y)) {
            if (onOpenLaneKind) onOpenLaneKind(S::kLaneKindField.rect());
            return;
        }
        if (st.laneKind == drumsmodel::kLanePosition && st.selectedPadWaveCount > 0 && S::kLaneSliceSpread.contains(p.x, p.y)) {
            if (onOpenSpread) onOpenSpread(S::kLaneSliceSpread.rect());
            return;
        }
        if (drumsmodel::LaneIsSmoothable(st.laneKind) && S::kLaneSmoothKnob.contains(p.x, p.y)) {
            const int smooth = st.pattern.pads[(std::size_t)st.summary.selectedPad][st.laneKind].smooth;
            if (event.clickCount >= 2) {
                if (onSetLaneSmooth) onSetLaneSmooth(st.summary.selectedPad, st.laneKind, 0);
                return;
            }
            gesture_ = Gesture::kSmooth;
            smoothHover_.cancel();
            dragStart_ = p;
            smoothDragStart_ = (double)smooth;
            smoothDragDisplay_ = (double)smooth;
            if (onReadout) onReadout("SMOOTH", std::to_string(smooth));
            return;
        }
        if (S::kChord.contains(p.x, p.y)) { if (onOpenChord) onOpenChord(); return; }
        if (S::kLastAll.contains(p.x, p.y)) {
            if (onLastStepMode) onLastStepMode(st.lastStepMode == drumsmodel::LastStepMode::kAllLanes
                                                   ? drumsmodel::LastStepMode::kOff : drumsmodel::LastStepMode::kAllLanes);
            return;
        }
        if (S::kLastPad.contains(p.x, p.y)) {
            if (onLastStepMode) onLastStepMode(st.lastStepMode == drumsmodel::LastStepMode::kPadLanes
                                                   ? drumsmodel::LastStepMode::kOff : drumsmodel::LastStepMode::kPadLanes);
            return;
        }
        if (S::kLastLane.contains(p.x, p.y)) {
            if (onLastStepMode) onLastStepMode(st.lastStepMode == drumsmodel::LastStepMode::kCurrentLane
                                                   ? drumsmodel::LastStepMode::kOff : drumsmodel::LastStepMode::kCurrentLane);
            return;
        }
        if (S::kResolution.contains(p.x, p.y)) { if (onOpenResolution) onOpenResolution(S::kResolution.rect()); return; }
        if (S::kDirection.contains(p.x, p.y)) { if (onOpenDirection) onOpenDirection(S::kDirection.rect()); return; }
        if (S::kDouble.contains(p.x, p.y)) {
            if (onDouble) onDouble();
            // The view follows (the ruler's FIT): the pattern re-reads at once.
            drumsmodel::ViewState next = state_->view;
            next.Fit(state_->LongestLastStep());
            SetView(next);
            return;
        }
        if (S::kHalve.contains(p.x, p.y)) { if (onHalve) onHalve(); return; }
        if (S::kShiftLeft.contains(p.x, p.y)) { if (onShift) onShift(-1); return; }
        if (S::kShiftRight.contains(p.x, p.y)) { if (onShift) onShift(1); return; }
        // PATTERNS row: a chip taps on RELEASE; pressed and moved 3 pt = a
        // PATTERN DRAG (`onBeginPatternDrag`), never a switch.
        for (int index = 0; index < drumsmodel::kPatternsPerEngine; ++index) {
            if (!S::PatternButton(index).contains(p.x, p.y)) continue;
            gesture_ = Gesture::kPattern;
            pressedPattern_ = index;
            dragStart_ = p;
            return;
        }
        if (S::kLength.contains(p.x, p.y)) { if (onOpenLaunchGrid) onOpenLaunchGrid(S::kLength.rect()); return; }
        if (S::kCopy.contains(p.x, p.y)) { if (onArmTool) onArmTool(drumsmodel::PatternTool::kCopy); return; }
        if (S::kSwap.contains(p.x, p.y)) { if (onArmTool) onArmTool(drumsmodel::PatternTool::kSwap); return; }
        if (S::kClear.contains(p.x, p.y)) { if (onClear) onClear(); return; }
        event.consumed = false;
    }

    void onMouseMoveEvent(VSTGUI::MouseMoveEvent &event) override {
        if (state_ == nullptr) return;
        namespace S = DL::Sequencer;
        const VSTGUI::CPoint p = event.mousePosition;
        if (gesture_ == Gesture::kNone) {
            // Hover: the gate grid's cursor (what a press would do), the
            // ruler's zoom cursor, the SMOOTH knob's readout after the
            // controls' dwell.
            hoverPoint_ = p;
            hoverInGrid_ = S::kGrid.contains(p.x, p.y);
            SetHoverRow(HoverRowAt(p));
            SetGateCursor(S::kGrid.contains(p.x, p.y) ? GateHoverCursor(p, event.modifiers)
                          : S::kRulerHit.contains(p.x, p.y) ? kGateCursorZoom : kGateCursorArrow);
            smoothHover_.update(drumsmodel::LaneIsSmoothable(state_->laneKind) && S::kLaneSmoothKnob.contains(p.x, p.y),
                                [this]() {
                                    if (state_ == nullptr || !onReadout) return;
                                    const drumsmodel::UiState &st = *state_;
                                    const int smooth = st.pattern.pads[(std::size_t)st.summary.selectedPad][st.laneKind].smooth;
                                    onReadout("SMOOTH", std::to_string(smooth));
                                });
            return;
        }
        const drumsmodel::UiState &st = *state_;
        event.consumed = true;
        switch (gesture_) {
            case Gesture::kGate:
                GateDrag(p, event.modifiers);
                return;
            case Gesture::kRuler: {
                // The audio editor's ruler: down = zoom in, up = out, the
                // pressed step stays under the pointer (sideways = pan).
                if (!rulerMoved_ && std::hypot(p.x - dragStart_.x, p.y - dragStart_.y) < 3.0) return;
                rulerMoved_ = true;
                drumsmodel::ViewState next = st.view;
                next.SetZoomKeeping(rulerStartZoom_ * std::pow(2.0, (p.y - dragStart_.y) / kRulerDragZoomPointsPerDouble),
                                    rulerAnchorStep_, p.x - S::kGridX, S::kGridWidth);
                SetView(next);
                return;
            }
            case Gesture::kMute:
            case Gesture::kSolo: {
                const int row = (int)std::floor((p.y - S::kRowsY) / S::kRowHeight);
                if (row < 0 || row >= S::kRowCount) return;
                const int pad = S::PadOfRow(row);
                if (pad == lastPad_) return;
                lastPad_ = pad;
                const drumsmodel::PadInfo &info = st.summary.Pad(pad);
                const bool current = gesture_ == Gesture::kMute ? info.mute : info.solo;
                if (current == togglePaintValue_) return;
                if (gesture_ == Gesture::kMute) { if (onSetMute) onSetMute(pad, togglePaintValue_); }
                else if (onSetSolo) onSetSolo(pad, togglePaintValue_);
                return;
            }
            case Gesture::kLane:
                ContinueLanePress(p);
                return;
            case Gesture::kSmooth: {
                const double next = std::clamp(smoothDragStart_ - (p.y - dragStart_.y) * 0.6, 0.0, 100.0);
                smoothDragDisplay_ = next;
                if (onSetLaneSmooth) onSetLaneSmooth(st.summary.selectedPad, st.laneKind, (int)std::lround(next));
                if (onReadout) onReadout("SMOOTH", std::to_string((int)std::lround(next)));
                invalid();
                return;
            }
            case Gesture::kPattern: {
                if (std::hypot(p.x - dragStart_.x, p.y - dragStart_.y) < kPatternDragThreshold) return;
                // The editor takes over (a system drag session): the press is over.
                const int index = pressedPattern_;
                pressedPattern_ = -1;
                gesture_ = Gesture::kNone;
                SetGateCursor(kGateCursorArrow);
                if (onBeginPatternDrag) onBeginPatternDrag(index);
                return;
            }
            default:
                return;
        }
    }

    void onMouseUpEvent(VSTGUI::MouseUpEvent &event) override {
        if (gesture_ == Gesture::kNone) return;
        event.consumed = true;
        if (gesture_ == Gesture::kPattern) {
            const int index = pressedPattern_;
            pressedPattern_ = -1;
            gesture_ = Gesture::kNone;
            if (index >= 0 && onTapPattern) onTapPattern(index);
            return;
        }
        EndGesture();
        namespace S = DL::Sequencer;
        const VSTGUI::CPoint p = event.mousePosition;
        hoverPoint_ = p;
        hoverInGrid_ = S::kGrid.contains(p.x, p.y);
        SetGateCursor(hoverInGrid_ ? GateHoverCursor(p, event.modifiers)
                      : S::kRulerHit.contains(p.x, p.y) ? kGateCursorZoom : kGateCursorArrow);
    }

    void onMouseEnterEvent(VSTGUI::MouseEnterEvent &event) override {
        gateCursor_ = -1;
        if (state_ == nullptr || gesture_ != Gesture::kNone) return;
        namespace S = DL::Sequencer;
        const VSTGUI::CPoint p = event.mousePosition;
        hoverPoint_ = p;
        hoverInGrid_ = S::kGrid.contains(p.x, p.y);
        SetGateCursor(hoverInGrid_ ? GateHoverCursor(p, event.modifiers)
                      : S::kRulerHit.contains(p.x, p.y) ? kGateCursorZoom : kGateCursorArrow);
    }

    void onMouseExitEvent(VSTGUI::MouseExitEvent &event) override {
        (void)event;
        smoothHover_.cancel();
        hoverInGrid_ = false;
        SetHoverRow(-1);
        if (gesture_ == Gesture::kNone) SetGateCursor(kGateCursorArrow);
    }

    // A modifier pressed / released without a move (the editor polls the
    // keyboard): the gate cursor is re-read at once (Ctrl / Alt over a note edge =
    // no resize, Alt mid-drag = move <-> copy).
    void ModifiersChanged(const VSTGUI::Modifiers &modifiers) {
        if (state_ == nullptr) return;
        if (gesture_ == Gesture::kGate) SetGateCursor(GateDragCursor(modifiers));
        else if (gesture_ == Gesture::kNone && hoverInGrid_) SetGateCursor(GateHoverCursor(hoverPoint_, modifiers));
    }

    void onMouseCancelEvent(VSTGUI::MouseCancelEvent &event) override {
        event.consumed = gesture_ != Gesture::kNone;
        EndGesture();
        hoverInGrid_ = false;
        SetGateCursor(kGateCursorArrow);
    }

    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (state_ == nullptr) return;
        namespace S = DL::Sequencer;
        const VSTGUI::CPoint p = event.mousePosition;
        const drumsmodel::UiState &st = *state_;
        const bool inGrid = gesture_ == Gesture::kNone && S::kGrid.contains(p.x, p.y);
        if (inGrid || S::kRulerHit.contains(p.x, p.y)) {
            // The audio editor's ruler wheel: a detent = 40 points, dy zooms
            // around the pointer, dx pans. Over the GATE GRID (Live's
            // gestures): Ctrl (Cmd on mac) + dy = zoom, Shift + dy = pan,
            // plain dy does nothing (never the host's). A precision
            // touchpad's pinch arrives as Ctrl + wheel.
            event.consumed = true;
            const bool precise = (event.flags & VSTGUI::MouseWheelEvent::PreciseDeltas) != 0;
            double dy = (precise ? event.deltaY / 3.0 : event.deltaY) * 40.0;
            double dx = (precise ? event.deltaX / 3.0 : event.deltaX) * 40.0;
            if (inGrid && !event.modifiers.has(VSTGUI::ModifierKey::Control)) {
                if (event.modifiers.has(VSTGUI::ModifierKey::Shift)) dx += dy;
                dy = 0.0;
            }
            drumsmodel::ViewState next = st.view;
            if (dy != 0.0) next.ZoomBy(std::pow(2.0, dy / kRulerWheelZoomPointsPerDouble), p.x - S::kGridX, S::kGridWidth);
            if (dx != 0.0) next.Pan(dx, S::kGridWidth);
            SetView(next);
            return;
        }
        if (drumsmodel::LaneIsSmoothable(st.laneKind) && S::kLaneSmoothKnob.contains(p.x, p.y)) {
            event.consumed = true;
            const int steps = WheelSteps(WheelNotches(event), 100, event.modifiers.has(VSTGUI::ModifierKey::Shift), wheelRemainder_);
            if (steps == 0) return;
            const int smooth = st.pattern.pads[(std::size_t)st.summary.selectedPad][st.laneKind].smooth;
            const int next = std::clamp(smooth + steps, 0, 100);
            if (next == smooth) return;
            if (onSetLaneSmooth) onSetLaneSmooth(st.summary.selectedPad, st.laneKind, next);
            if (onReadout) onReadout("SMOOTH", std::to_string(next));
        }
    }

private:
    enum class Gesture { kNone, kGate, kMute, kSolo, kLane, kSmooth, kRuler, kPattern };
    int pressedPattern_ = -1; // Gesture::kPattern: the chip pressed (a tap on release, a drag once it travels)
    static constexpr double kPatternDragThreshold = 3.0;

    // ---- Ruler (the audio editor's, same speeds) -------------------------------
    static constexpr double kRulerDragZoomPointsPerDouble = 64.0;
    static constexpr double kRulerWheelZoomPointsPerDouble = 240.0;

    void SetView(const drumsmodel::ViewState &next) {
        if (onSetView) onSetView(next);
        invalid();
    }

    // Thin `seq_grid` lines between rows and visible steps, the beats (every
    // 4 steps, and the area's edges) and the bars (every 16) stronger, on
    // whole pixels — Shared `DrumsGridDrawing`'s three alphas.
    static constexpr double kSelectedRowGridScale = 0.25;

    static void DrawGridLines(VSTGUI::CDrawContext *context, const VSTGUI::CRect &area, int rows,
                              const drumsmodel::Viewport &port, const VSTGUI::CColor &color, double scale) {
        const double w = area.getWidth(), h = area.getHeight();
        const double rowH = h / rows;
        context->setLineWidth(1.0);
        context->setLineStyle(VSTGUI::kLineSolid);
        context->setFrameColor(Fade(color, 0.3 * scale));
        for (int row = 0; row <= rows; ++row) {
            const double y = area.top + std::min(std::round(row * rowH) + 0.5, h - 0.5);
            context->drawLine(VSTGUI::CPoint(area.left, y), VSTGUI::CPoint(area.right, y));
        }
        const int first = (int)std::ceil(port.start), last = (int)std::floor(port.start + port.length);
        std::vector<double> beats = {area.left + 0.5, area.right - 0.5};
        std::vector<double> bars;
        for (int step = first; step <= last; ++step) {
            const double x = std::round(port.X(step, w)) + 0.5;
            if (x <= 1.5 || x >= w - 1.5) continue;
            if (step % 16 == 0) { bars.push_back(area.left + x); continue; }
            if (step % 4 == 0) { beats.push_back(area.left + x); continue; }
            context->drawLine(VSTGUI::CPoint(area.left + x, area.top), VSTGUI::CPoint(area.left + x, area.bottom));
        }
        context->setFrameColor(Fade(color, 0.6 * scale));
        for (double x : beats) context->drawLine(VSTGUI::CPoint(x, area.top), VSTGUI::CPoint(x, area.bottom));
        context->setFrameColor(Fade(color, scale));
        for (double x : bars) context->drawLine(VSTGUI::CPoint(x, area.top), VSTGUI::CPoint(x, area.bottom));
    }

    enum class LabelLayout { kNone, kAcross, kUpright };
    static constexpr double kLaneValueFontSize = 7.5;
    static constexpr double kLaneValueLineHeight = 10.0;

    // One layout for EVERY step, from the widest value the lane can take (a
    // new value never flips the lane): across while it fits a column, else
    // rotated 90 degrees (reading upwards) while it fits the lane's height and
    // a line fits the column, else none.
    static LabelLayout LaneLabelLayout(VSTGUI::CDrawContext *context, int kind, const drumsmodel::LaneRange &range,
                                       double stepWidth) {
        if (drumsmodel::LaneIsToggle(kind)) return LabelLayout::kNone;
        context->setFont(SystemSemibold(kLaneValueFontSize));
        double width = 0.0;
        auto measure = [&](int value) {
            width = std::max(width, (double)context->getStringWidth(drumsmodel::LaneValueLabel(kind, value).c_str()));
        };
        if (range.hi - range.lo < 32) {
            for (int value = range.lo; value <= range.hi; ++value) measure(value);
        } else {
            measure(range.lo);
            measure(range.hi);
        }
        if (stepWidth >= width + 4.0) return LabelLayout::kAcross;
        return stepWidth >= kLaneValueLineHeight - 1.0 && DL::Sequencer::kLaneHeight >= width + 6.0
                   ? LabelLayout::kUpright : LabelLayout::kNone;
    }

    static VSTGUI::CColor CompositeOver(VSTGUI::CColor fg, VSTGUI::CColor bg) {
        const double a = fg.alpha / 255.0;
        auto ch = [a](std::uint8_t f, std::uint8_t b) -> std::uint8_t {
            return (std::uint8_t)std::clamp<int>((int)std::lround(a * f + (1.0 - a) * b), 0, 255);
        };
        return VSTGUI::CColor(ch(fg.red, bg.red), ch(fg.green, bg.green), ch(fg.blue, bg.blue), 255);
    }

    static double RelativeLuminance(VSTGUI::CColor c) {
        auto linear = [](std::uint8_t v) {
            const double x = v / 255.0;
            return x <= 0.04045 ? x / 12.92 : std::pow((x + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * linear(c.red) + 0.7152 * linear(c.green) + 0.0722 * linear(c.blue);
    }

    static bool LaneBarLabelColor(VSTGUI::CColor &out) {
        const VSTGUI::CColor seqBg = CompositeOver(T.seqBg, T.bg);
        const VSTGUI::CColor bar = CompositeOver(T.seqLaneEvent, seqBg);
        const double barLum = RelativeLuminance(bar);
        const double labelLum = RelativeLuminance(CompositeOver(T.seqLabels, bar));
        const double contrast = (std::max(barLum, labelLum) + 0.05) / (std::min(barLum, labelLum) + 0.05);
        if (contrast >= 3.5) return false;
        out = barLum > 0.179 ? VSTGUI::CColor(0x14, 0x15, 0x17, 0xFF) : VSTGUI::CColor(0xF5, 0xF7, 0xFA, 0xFF);
        return true;
    }

    static void DrawLaneCell(VSTGUI::CDrawContext *context, const VSTGUI::CRect &cell, int kind,
                             const drumsmodel::LaneRange &range, int value, bool gate, bool beyondEnd,
                             LabelLayout labels) {
        namespace S = DL::Sequencer;
        const double h = cell.getHeight(), w = cell.getWidth();
        if (beyondEnd) {
            context->setFillColor(Fade(T.seqGrid, 0.18));
            context->drawRect(cell, VSTGUI::kDrawFilled);
        }
        const VSTGUI::CColor bar = Fade(T.seqLaneEvent, (gate ? 1.0 : 0.12) * (beyondEnd ? 0.3 : 1.0));
        const double insetX = std::min((double)S::kLaneInsetX, w * 0.15);
        if (drumsmodel::LaneIsToggle(kind)) {
            if (value == 1) {
                VSTGUI::CRect block(cell.left + insetX, cell.top + h * 0.3, cell.right - insetX, cell.bottom - h * 0.3);
                FillRound(context, block, 2.0, bar);
            } else if (value == 2) {
                auto path = VSTGUI::owned(context->createGraphicsPath());
                if (path) {
                    path->beginSubpath(VSTGUI::CPoint(cell.left + insetX, cell.top + h * 0.62));
                    path->addBezierCurve(VSTGUI::CPoint(cell.left + w / 2.0, cell.top + h * 0.38),
                                         VSTGUI::CPoint(cell.left + w / 2.0, cell.top + h * 0.38),
                                         VSTGUI::CPoint(cell.right - insetX, cell.top + h * 0.62));
                    context->setFrameColor(bar);
                    context->setLineWidth(2.0);
                    context->setLineStyle(VSTGUI::CLineStyle(VSTGUI::CLineStyle::kLineCapRound));
                    context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
                    context->setLineStyle(VSTGUI::kLineSolid);
                }
            }
            return;
        }
        VSTGUI::CRect barRect;
        if (drumsmodel::LaneIsBipolar(kind)) {
            const double centre = cell.bottom - h / 2.0;
            const double extent = range.hi > 0 ? (double)value / (double)range.hi * (h / 2.0 - 2.0) : 0.0;
            context->setFillColor(Fade(T.seqGrid, 0.5));
            context->drawRect(VSTGUI::CRect(cell.left, centre - 0.5, cell.right, centre + 0.5), VSTGUI::kDrawFilled);
            const double height = std::max(std::abs(extent), value == 0 ? 0.0 : 1.0);
            if (height > 0.0) {
                const double top = extent >= 0 ? centre - height : centre;
                barRect = VSTGUI::CRect(cell.left + insetX, top, cell.right - insetX, top + height);
                context->setFillColor(bar);
                context->drawRect(barRect, VSTGUI::kDrawFilled);
            }
        } else {
            const double span = (double)(range.hi - range.lo);
            const double unit = span > 0 ? (double)(value - range.lo) / span : 0.0;
            const double height = std::max(unit * (h - 2.0), value > range.lo ? 1.0 : 0.0);
            if (height > 0.0) {
                barRect = VSTGUI::CRect(cell.left + insetX, cell.bottom - 1.0 - height, cell.right - insetX, cell.bottom - 1.0);
                context->setFillColor(bar);
                context->drawRect(barRect, VSTGUI::kDrawFilled);
            }
        }
        // The step's value, small, at the cell's bottom (while readable).
        if (labels == LabelLayout::kNone) return;
        const std::string label = drumsmodel::LaneValueLabel(kind, value);
        context->setFont(SystemSemibold(kLaneValueFontSize));
        auto drawLabel = [&](VSTGUI::CColor color) {
            context->setFontColor(color);
            if (labels == LabelLayout::kAcross) {
                context->drawString(label.c_str(), VSTGUI::CRect(cell.left, cell.bottom - 12.0, cell.right, cell.bottom - 2.0),
                                    VSTGUI::kCenterText);
                return;
            }
            // Upright: the text's box, centred on its rotation point, so it runs
            // up from the cell's bottom once turned.
            const double textW = context->getStringWidth(label.c_str()) + 2.0;
            const VSTGUI::CPoint centre(cell.left + w / 2.0, cell.bottom - 3.0 - textW / 2.0);
            const VSTGUI::CRect box(centre.x - textW / 2.0, centre.y - kLaneValueLineHeight / 2.0,
                                    centre.x + textW / 2.0, centre.y + kLaneValueLineHeight / 2.0);
            VSTGUI::CDrawContext::Transform rotation(*context, VSTGUI::CGraphicsTransform().rotate(-90.0, centre));
            context->drawString(label.c_str(), box, VSTGUI::kCenterText);
        };
        VSTGUI::CColor barLabel;
        if (gate && !beyondEnd && !barRect.isEmpty() && LaneBarLabelColor(barLabel)) {
            VSTGUI::CRect prevClip;
            context->getClipRect(prevClip);
            auto drawClipped = [&](VSTGUI::CRect clip, VSTGUI::CColor color) {
                clip.bound(prevClip);
                if (clip.isEmpty()) return;
                context->setClipRect(clip);
                drawLabel(color);
            };
            const VSTGUI::CColor outsideColor = Fade(T.seqLabels, 0.9);
            drawClipped(VSTGUI::CRect(cell.left, cell.top, cell.right, barRect.top), outsideColor);
            drawClipped(VSTGUI::CRect(cell.left, barRect.bottom, cell.right, cell.bottom), outsideColor);
            drawClipped(VSTGUI::CRect(cell.left, barRect.top, barRect.left, barRect.bottom), outsideColor);
            drawClipped(VSTGUI::CRect(barRect.right, barRect.top, cell.right, barRect.bottom), outsideColor);
            drawClipped(barRect, Fade(barLabel, 0.9));
            context->setClipRect(prevClip);
        } else {
            drawLabel(Fade(T.seqLabels, gate ? 0.9 : 0.25));
        }
    }

    // The lane surface (`DrumsLaneSurface`): the column under x gets the value
    // read from the pointer height; toggle lanes paint the pressed cell's next
    // state; a DOUBLE click returns the step to the lane's default, a TRIPLE
    // resets the whole lane. Last-step modes: the first cell only.
    // SELECTION: a press on a SELECTED note's step (the selected pad's) edits
    // every selected note instead, relative (each keeps its value at the
    // press + the pressed note's change; toggle lanes: all take its next
    // state; double click = all to the default); vertical only, one undo
    // step. POSITION: the selected pad's notes only.
    void BeginLanePress(const VSTGUI::CPoint &p) {
        namespace S = DL::Sequencer;
        const drumsmodel::UiState &st = *state_;
        const int step = st.view.Port().StepIndexAt(p.x - S::kGridX, S::kGridWidth);
        if (p.x < S::kGridX || p.x >= S::kGridX + S::kGridWidth || step < 0 || step >= drumsmodel::kStepCount) return;
        const int pad = st.summary.selectedPad;
        const int kind = st.laneKind;
        gesture_ = Gesture::kLane;
        if (st.lastStepMode != drumsmodel::LastStepMode::kOff) {
            laneModeConsumed_ = true;
            if (onSetLaneValue) onSetLaneValue(pad, kind, step, 0);
            return;
        }
        laneModeConsumed_ = false;
        const double now = SteadyNowMs();
        int count = 1;
        if (lanePressStep_ == step && now - lanePressMs_ < 400.0) count = lanePressCount_ % 3 + 1;
        lanePressStep_ = step;
        lanePressMs_ = now;
        lanePressCount_ = count;
        if (st.Gate(pad, step) && IsGateSelected(pad, step)) {
            laneRelative_ = true;
            laneRelTargets_.clear();
            laneRelStarts_.clear();
            for (const auto &cell : SelectedGateNotes()) {
                if (kind == drumsmodel::kLanePosition && cell.first != pad) continue;
                laneRelTargets_.push_back(cell);
                laneRelStarts_.push_back(st.pattern.pads[(std::size_t)cell.first][kind].steps[(std::size_t)cell.second]);
            }
            laneRelBase_ = st.pattern.pads[(std::size_t)pad][kind].steps[(std::size_t)step];
            GateBeginGroup();
            ApplyLaneRelative(p, count);
            return;
        }
        if (drumsmodel::LaneIsToggle(kind)) {
            const int current = st.pattern.pads[(std::size_t)pad][kind].steps[(std::size_t)step];
            lanePaintValue_ = (current + 1) % (drumsmodel::LaneRangeOf(kind).hi + 1);
            lastStep_ = step;
            if (onSetLaneValue) onSetLaneValue(pad, kind, step, lanePaintValue_);
            return;
        }
        ApplyLaneValue(p, step);
        if (count == 2) {
            if (onSetLaneValue) onSetLaneValue(pad, kind, step, drumsmodel::LaneDefault(kind));
        } else if (count == 3) {
            if (onResetLane) onResetLane(pad, kind);
        }
    }

    void ContinueLanePress(const VSTGUI::CPoint &p) {
        namespace S = DL::Sequencer;
        if (laneModeConsumed_) return;
        if (laneRelative_) {
            ApplyLaneRelative(p, 0);
            return;
        }
        const drumsmodel::UiState &st = *state_;
        const int step = st.view.Port().StepIndexAt(p.x - S::kGridX, S::kGridWidth);
        if (p.x < S::kGridX || p.x >= S::kGridX + S::kGridWidth || step < 0 || step >= drumsmodel::kStepCount) return;
        if (drumsmodel::LaneIsToggle(st.laneKind)) {
            if (step == lastStep_) return;
            lastStep_ = step;
            if (onSetLaneValue) onSetLaneValue(st.summary.selectedPad, st.laneKind, step, lanePaintValue_);
            return;
        }
        ApplyLaneValue(p, step);
    }

    // The selection's values (`press` = the click count, 0 = a drag move).
    void ApplyLaneRelative(const VSTGUI::CPoint &p, int press) {
        namespace S = DL::Sequencer;
        const drumsmodel::UiState &st = *state_;
        const int kind = st.laneKind;
        if (drumsmodel::LaneIsToggle(kind) && press == 0) return;
        const drumsmodel::LaneRange range = drumsmodel::LaneRangeFor(kind, st.selectedPadWaveCount);
        // Velocity keeps every note audible (the grid's Ctrl drag).
        const int low = kind == drumsmodel::kLaneVelocity ? std::max(range.lo, 1) : range.lo;
        const double unit = 1.0 - std::clamp((p.y - S::kLaneY) / S::kLaneHeight, 0.0, 1.0);
        const int delta = (int)std::lround((double)range.lo + unit * (double)(range.hi - range.lo)) - laneRelBase_;
        for (std::size_t i = 0; i < laneRelTargets_.size() && i < laneRelStarts_.size(); ++i) {
            int value;
            if (press == 2) value = drumsmodel::LaneDefault(kind);
            else if (drumsmodel::LaneIsToggle(kind)) value = (laneRelBase_ + 1) % (drumsmodel::LaneRangeOf(kind).hi + 1);
            else value = std::clamp(laneRelStarts_[i] + delta, low, range.hi);
            GateWrite(laneRelTargets_[i].first, kind, laneRelTargets_[i].second, value);
        }
        if (press == 3 && onResetLane) onResetLane(st.summary.selectedPad, kind);
        GateFlush();
    }

    void ApplyLaneValue(const VSTGUI::CPoint &p, int step) {
        namespace S = DL::Sequencer;
        const drumsmodel::UiState &st = *state_;
        const drumsmodel::LaneRange range = drumsmodel::LaneRangeFor(st.laneKind, st.selectedPadWaveCount);
        const double unit = 1.0 - std::clamp((p.y - S::kLaneY) / S::kLaneHeight, 0.0, 1.0);
        const double raw = (double)range.lo + unit * (double)(range.hi - range.lo);
        if (onSetLaneValue) onSetLaneValue(st.summary.selectedPad, st.laneKind, step, (int)std::lround(raw));
    }

    void EndGesture() {
        if (gesture_ == Gesture::kGate) GateEnd();
        if (laneRelative_) {
            laneRelative_ = false;
            GateEnd(); // closes the undo group
        }
        gesture_ = Gesture::kNone;
        pressedPattern_ = -1;
        lastStep_ = -1;
        lastPad_ = -1;
        if (smoothDragDisplay_ >= 0.0) {
            smoothDragDisplay_ = -1.0;
            invalid();
        }
    }

    // ---- Gate grid tools (Shared/DrumsGateGestures.swift's twin) ------------
    // NOTES have a LENGTH (the gate cell's value, in steps): every tool hits a
    // note on ANY cell it covers and acts on the whole note.
    // Click = PENCIL (an empty cell gets a 1-step note, the drag adds along
    // the pressed row, skipping the cells a note covers; a click on a note
    // does nothing, press + drag = MOVE that note, any direction, Alt = COPY,
    // left unselected). With a selection, the FIRST click anywhere but on a
    // selected note only DESELECTS. NOTE LENGTH (Live's, no modifier): over
    // a note's left / right EDGE (with room to move) the cursor is "[" /
    // "]", the drag sets the start / end on the nearest step line (a
    // selected note = every selected note by the same amount, stopping at
    // the first limit; 1 step minimum, the end inside the row's last step, a
    // moved start carries the step's values). CTRL (the mac's Command) +
    // drag on a note = its value in the PARAMETER LANE shown (vertical; a selected note = every selected note's, relative;
    // the lane's full range over ~127 points, at most 12 points a unit),
    // horizontal = nothing. POSITION = the selected pad's notes only (the
    // one slice grid known), none without one.
    // OVERLAP RULE (move, copy, resize — drumsmodel::PlaceNotes): a note
    // starting inside a placed note goes, an earlier note running into a
    // later one ends at its start; dashed GHOSTS show them during the drag.
    // Right-click = ERASER on any row.
    // Wheel = the VIEW (`onMouseWheelEvent`): Ctrl + wheel = zoom around
    // the pointer, Shift + wheel / sideways = pan. Shift-drag = SELECTION
    // rectangle: the notes it touches TOGGLE their selected flag; a
    // Shift-CLICK (no drag) on a note toggles it, off a note clears the
    // selection; Shift + DOUBLE-click (note or empty cell) adds every note
    // of the row to the selection. A selected note dragged
    // = MOVE the selection (whole steps, both axes, clamped to the pattern),
    // Alt = COPY; right-click on a selected note = DELETE the selection.
    // Last A / P / L armed: the press sets the last step. One gesture = one
    // undo step (onEditGroup).
    enum class GateMode { kNone, kConsumed, kPencil, kNotePress, kLanePress, kLaneDrag, kEraser, kMarquee, kMove, kResize };

    static constexpr double kGateDirectionThreshold = 3.0;
    // Ctrl drag: the lane's span over this many points of vertical travel
    // (velocity = 1 a point), never under kGateLanePointsPerUnitMax points
    // a unit (a short range stays steerable).
    static constexpr double kGateLanePointsPerSpan = 127.0;
    static constexpr double kGateLanePointsPerUnitMax = 12.0;
    // Resize: a note's edge zones, a fifth of a column within 6..12 points,
    // never over a third of the note (its middle = move).
    static constexpr double kGateEdgeZone = 6.0;
    static constexpr double kGateEdgeZoneMax = 12.0;

    // The step under x through the view (may lie outside the pattern), and
    // the same with the pointer held inside the view.
    int GateStepAt(double x) const {
        return state_->view.Port().StepIndexAt(x - DL::Sequencer::kGridX, DL::Sequencer::kGridWidth);
    }
    int GateClampedStepAt(double x) const {
        namespace S = DL::Sequencer;
        const drumsmodel::Viewport port = state_->view.Port();
        const int step = GateStepAt(std::clamp(x, S::kGridX, S::kGridX + S::kGridWidth - 0.01));
        return std::clamp(step, port.FirstVisible(), port.LastVisible());
    }
    // The step LINE nearest to x (a note edge snaps there), x held inside the view.
    int GateNearestBoundary(double x) const {
        namespace S = DL::Sequencer;
        const double step = state_->view.Port().StepAt(std::clamp(x - S::kGridX, 0.0, (double)S::kGridWidth), S::kGridWidth);
        return std::clamp((int)std::lround(step), 0, drumsmodel::kStepCount);
    }
    int GateRowAt(double y) const { return (int)std::floor((y - DL::Sequencer::kRowsY) / DL::Sequencer::kRowHeight); }

    bool GateCellAt(const VSTGUI::CPoint &p, int &pad, int &step) const {
        namespace S = DL::Sequencer;
        const int at = GateStepAt(p.x), row = GateRowAt(p.y);
        if (p.x < S::kGridX || p.x >= S::kGridX + S::kGridWidth || at < 0 || at >= drumsmodel::kStepCount
            || row < 0 || row >= S::kRowCount) return false;
        pad = S::PadOfRow(row);
        step = at;
        return true;
    }
    // The note covering the cell under the point.
    bool GateNoteAt(const VSTGUI::CPoint &p, drumsmodel::GateNote &note) const {
        int pad = 0, step = 0;
        return GateCellAt(p, pad, step) && drumsmodel::NoteAt(state_->pattern, pad, step, note);
    }
    // A note's bar on its row, steps step .. end - 1 (the drawn block).
    VSTGUI::CRect NoteBlock(int row, int step, int end) const {
        namespace S = DL::Sequencer;
        const drumsmodel::Viewport port = state_->view.Port();
        const double inset = std::min((double)S::kStepInsetX, S::kGridWidth / std::max(port.length, 1.0) * 0.15);
        const double y = S::kRowsY + row * S::kRowHeight;
        const double x0 = S::kGridX + port.X(step, S::kGridWidth) + inset;
        const double x1 = S::kGridX + port.X(end, S::kGridWidth) - inset;
        return VSTGUI::CRect(x0, y + S::kStepInsetY, std::max(x1, x0 + 1.0), y + S::kRowHeight - S::kStepInsetY);
    }

    // What a plain press at the point resizes: the note edge under it (the
    // zones at both ends of the bar), the notes that follow (the selection
    // when the note is selected). False in the note's middle, off a note,
    // or when that edge has no room to move — the resize cursor shows
    // exactly where a drag changes something.
    struct GateResizeGrab {
        drumsmodel::GateNote note;
        bool end = false;
        bool selected = false;
        std::vector<drumsmodel::GateNote> targets;
    };
    bool GateResizeAt(const VSTGUI::CPoint &p, GateResizeGrab &grab) const {
        namespace S = DL::Sequencer;
        drumsmodel::GateNote note;
        if (!GateNoteAt(p, note)) return false;
        const drumsmodel::Viewport port = state_->view.Port();
        const double x0 = S::kGridX + port.X(note.step, S::kGridWidth);
        const double x1 = S::kGridX + port.X(std::min(note.End(), drumsmodel::kStepCount), S::kGridWidth);
        const double column = S::kGridWidth / std::max(port.length, 1.0);
        const double zone = std::min({std::max(kGateEdgeZone, column * 0.2), kGateEdgeZoneMax, (x1 - x0) / 3.0});
        if (p.x <= x0 + zone) grab.end = false;
        else if (p.x >= x1 - zone) grab.end = true;
        else return false;
        grab.note = note;
        grab.selected = IsGateSelected(note.pad, note.step);
        grab.targets.clear();
        if (grab.selected) {
            for (const auto &cell : SelectedGateNotes()) {
                drumsmodel::GateNote selected;
                if (drumsmodel::NoteAt(state_->pattern, cell.first, cell.second, selected)) grab.targets.push_back(selected);
            }
        } else {
            grab.targets.push_back(note);
        }
        int low = 0, high = 0;
        GateResizeRange(grab.targets, grab.end, state_->pattern, low, high);
        return low < 0 || high > 0;
    }
    // The deltas (steps) a resize of `targets`' edge may take: 1 step
    // minimum, the start inside the pattern, the end inside the row's last
    // step (a note already past it may only shrink). Always holds 0.
    static void GateResizeRange(const std::vector<drumsmodel::GateNote> &targets, bool end,
                                const drumsmodel::Pattern &pattern, int &low, int &high) {
        low = end ? INT_MIN : 0;
        high = INT_MAX;
        for (const drumsmodel::GateNote &note : targets) {
            if (end) {
                low = std::max(low, 1 - note.length);
                high = std::min(high, std::max(drumsmodel::NoteEndLimit(pattern, note.pad, note.step), note.End()) - note.End());
            } else {
                low = std::min(low, -note.step);
                high = std::min(high, note.length - 1);
            }
        }
        if (targets.empty()) low = high = 0;
        low = std::min(low, 0);
        high = std::max(high, 0);
    }

    // The selection belongs to the engine / pattern it was drawn on.
    bool GateSelectionLive() const {
        const drumsmodel::UiState &st = *state_;
        return selectionEngine_ == st.summary.selectedEngine && selectionPattern_ == st.pattern.index;
    }
    bool IsGateSelected(int pad, int step) const {
        return GateSelectionLive() && ((selection_[(std::size_t)pad] >> step) & 1u) != 0;
    }
    std::vector<std::pair<int, int>> SelectedGateNotes() const {
        std::vector<std::pair<int, int>> notes;
        if (!GateSelectionLive()) return notes;
        for (int pad = 0; pad < drumsmodel::kPadsPerEngine; ++pad) {
            for (int step = 0; step < drumsmodel::kStepCount; ++step) {
                if (((selection_[(std::size_t)pad] >> step) & 1u) != 0 && state_->Gate(pad, step)) notes.emplace_back(pad, step);
            }
        }
        return notes;
    }
    void ClearGateSelection() {
        selection_.fill(0);
        selectionEngine_ = selectionPattern_ = -1;
        invalid();
    }
    void SetGateSelection(const std::vector<std::pair<int, int>> &cells) {
        selection_.fill(0);
        for (const auto &cell : cells) selection_[(std::size_t)cell.first] |= (std::uint64_t)1 << cell.second;
        selectionEngine_ = state_->summary.selectedEngine;
        selectionPattern_ = state_->pattern.index;
        invalid();
    }

    void SetGateCursor(int cursor) {
        if (cursor == gateCursor_) return;
        gateCursor_ = cursor;
        if (onGateCursor) onGateCursor(cursor);
    }

    // The gate row under the pointer (name through grid), -1 = none.
    static int HoverRowAt(const VSTGUI::CPoint &p) {
        namespace S = DL::Sequencer;
        for (int row = 0; row < S::kRowCount; ++row) {
            if (S::RowBand(row).contains(p.x, p.y)) return row;
        }
        return -1;
    }

    void SetHoverRow(int row) {
        if (row == hoverRow_) return;
        hoverRow_ = row;
        invalid();
    }

    int GateHoverCursor(const VSTGUI::CPoint &p, const VSTGUI::Modifiers &modifiers) const {
        int pad = 0, step = 0;
        if (state_->lastStepMode != drumsmodel::LastStepMode::kOff || !GateCellAt(p, pad, step)) return kGateCursorArrow;
        if (modifiers.has(VSTGUI::ModifierKey::Shift)) return kGateCursorSelect;
        const bool control = modifiers.has(VSTGUI::ModifierKey::Control);
        const bool alt = modifiers.has(VSTGUI::ModifierKey::Alt);
        GateResizeGrab grab;
        if (!control && !alt && GateResizeAt(p, grab))
            return grab.end ? kGateCursorResizeEnd : kGateCursorResizeStart;
        drumsmodel::GateNote note;
        if (!GateNoteAt(p, note)) {
            if (control || alt || !SelectedGateNotes().empty()) return kGateCursorArrow;
            return kGateCursorPencil;
        }
        // A press with a selection elsewhere only deselects.
        if (!IsGateSelected(note.pad, note.step) && !SelectedGateNotes().empty()) return kGateCursorArrow;
        if (control) return kGateCursorVelocity;
        return alt ? kGateCursorCopy : kGateCursorMove;
    }

    bool GateTravelled(const VSTGUI::CPoint &p) const {
        return std::max(std::abs(p.x - gateStart_.x), std::abs(p.y - gateStart_.y)) >= kGateDirectionThreshold;
    }

    int GateDragCursor(const VSTGUI::Modifiers &modifiers) const {
        switch (gateMode_) {
            case GateMode::kConsumed: return gateConsumedCursor_;
            case GateMode::kPencil: return kGateCursorPencil;
            case GateMode::kNotePress: return modifiers.has(VSTGUI::ModifierKey::Alt) ? kGateCursorCopy : kGateCursorMoveDrag;
            case GateMode::kLanePress:
            case GateMode::kLaneDrag: return kGateCursorVelocity;
            case GateMode::kEraser: return kGateCursorEraser;
            case GateMode::kMarquee: return kGateCursorSelect;
            case GateMode::kMove: return modifiers.has(VSTGUI::ModifierKey::Alt) ? kGateCursorCopy : kGateCursorMoveDrag;
            case GateMode::kResize: return resizeEnd_ ? kGateCursorResizeEnd : kGateCursorResizeStart;
            default: return kGateCursorArrow;
        }
    }

    void GateBeginGroup() {
        if (gateGroupOpen_) return;
        gateGroupOpen_ = true;
        if (onEditGroup) onEditGroup(0);
    }
    void GateFlush() {
        if (gateGroupOpen_ && onEditGroup) onEditGroup(1);
        invalid();
    }
    void GateWrite(int pad, int lane, int step, int value) {
        if (onWriteCell) onWriteCell(pad, lane, step, value);
    }

    // `clickCount` = the press's click count (2 = the second of a double-click).
    void GateDown(bool right, const VSTGUI::CPoint &p, const VSTGUI::Modifiers &modifiers, int clickCount = 1) {
        GateEnd();
        const bool hadShiftClickBase = hasShiftClickBase_;
        const std::vector<std::pair<int, int>> previousShiftClickBase = std::move(shiftClickBase_);
        shiftClickBase_.clear();
        hasShiftClickBase_ = false;
        int pad = 0, step = 0;
        if (!GateCellAt(p, pad, step)) return;
        const drumsmodel::UiState &st = *state_;
        drumsmodel::GateNote note;
        const bool on = drumsmodel::NoteAt(st.pattern, pad, step, note);
        const bool selected = on && IsGateSelected(note.pad, note.step);
        const bool control = modifiers.has(VSTGUI::ModifierKey::Control);
        GateResizeGrab grab;
        if (right) {
            GateBeginGroup();
            if (selected) {
                for (const auto &cell : SelectedGateNotes()) GateWrite(cell.first, drumsmodel::kLaneGate, cell.second, 0);
                ClearGateSelection();
                gateMode_ = GateMode::kConsumed;
                gateConsumedCursor_ = kGateCursorEraser;
            } else {
                ClearGateSelection();
                if (on) GateWrite(note.pad, drumsmodel::kLaneGate, note.step, 0);
                gateMode_ = GateMode::kEraser;
                gateLastPoint_ = p;
            }
            GateFlush();
        } else if (st.lastStepMode != drumsmodel::LastStepMode::kOff) {
            if (onSetGate) onSetGate(pad, step, true); // the armed mode takes the press
            gateMode_ = GateMode::kConsumed;
            gateConsumedCursor_ = kGateCursorArrow;
        } else if (modifiers.has(VSTGUI::ModifierKey::Shift) && clickCount >= 2) {
            // Shift + DOUBLE-click = every note of the pressed row joins the
            // selection the first click found (its toggle undone).
            std::vector<std::pair<int, int>> cells = hadShiftClickBase ? previousShiftClickBase : SelectedGateNotes();
            for (const drumsmodel::GateNote &rowNote : drumsmodel::NotesOf(st.pattern, pad)) {
                const std::pair<int, int> cell(rowNote.pad, rowNote.step);
                if (std::find(cells.begin(), cells.end(), cell) == cells.end()) cells.push_back(cell);
            }
            SetGateSelection(cells);
            gateMode_ = GateMode::kConsumed;
            gateConsumedCursor_ = kGateCursorSelect;
            invalid();
        } else if (modifiers.has(VSTGUI::ModifierKey::Shift)) {
            gateMode_ = GateMode::kMarquee;
            gateStart_ = p;
            marqueeBase_ = SelectedGateNotes();
            marqueeDragged_ = false;
        } else if (!control && !modifiers.has(VSTGUI::ModifierKey::Alt) && GateResizeAt(p, grab)) {
            if (!grab.selected) ClearGateSelection();
            GateBeginGroup();
            gateMode_ = GateMode::kResize;
            moveOrigin_ = st.pattern;
            resizeTargets_ = grab.targets;
            resizeAnchor_ = grab.note;
            resizeEnd_ = grab.end;
            resizeApplied_ = false;
            moveSelect_ = grab.selected;
        } else if (selected && control) {
            gateMode_ = GateMode::kLanePress;
            gatePad_ = note.pad;
            gateLastStep_ = note.step;
            gateStart_ = p;
            laneTargets_ = SelectedGateNotes();
        } else if (selected) {
            GateBeginGroup();
            BeginMove(SelectedGateNotes(), p, step, /*select*/ true);
        } else if (!SelectedGateNotes().empty()) {
            // The first click with a selection elsewhere only deselects.
            ClearGateSelection();
            gateMode_ = GateMode::kConsumed;
            gateConsumedCursor_ = kGateCursorArrow;
        } else {
            ClearGateSelection();
            if (on) {
                gateMode_ = control ? GateMode::kLanePress : GateMode::kNotePress;
                gatePad_ = note.pad;
                gateLastStep_ = note.step;
                gateAnchorStep_ = step;
                gateStart_ = p;
                laneTargets_.assign(1, {note.pad, note.step});
            } else {
                GateBeginGroup();
                GateWrite(pad, drumsmodel::kLaneGate, step, 1);
                GateFlush();
                gateMode_ = GateMode::kPencil;
                gatePad_ = pad;
                gateLastStep_ = step;
            }
        }
        SetGateCursor(GateDragCursor(modifiers));
    }

    void GateDrag(const VSTGUI::CPoint &p, const VSTGUI::Modifiers &modifiers) {
        const drumsmodel::UiState &st = *state_;
        switch (gateMode_) {
            case GateMode::kEraser:
                EraseAlong(gateLastPoint_, p);
                gateLastPoint_ = p;
                break;
            case GateMode::kPencil: {
                // Every step between the last one and the pointer's (a fast
                // drag skips columns), along the pressed row; the cells a
                // note covers stay.
                const int step = GateClampedStepAt(p.x);
                if (step == gateLastStep_) break;
                const int direction = step > gateLastStep_ ? 1 : -1;
                for (int target = gateLastStep_ + direction; target != step + direction; target += direction) {
                    drumsmodel::GateNote covering;
                    if (!drumsmodel::NoteAt(st.pattern, gatePad_, target, covering)) GateWrite(gatePad_, drumsmodel::kLaneGate, target, 1);
                }
                gateLastStep_ = step;
                GateFlush();
                break;
            }
            case GateMode::kNotePress: {
                if (!GateTravelled(p)) break;
                GateBeginGroup();
                BeginMove({{gatePad_, gateLastStep_}}, gateStart_, gateAnchorStep_, /*select*/ false);
                GateDrag(p, modifiers);
                return;
            }
            case GateMode::kLanePress: {
                if (!GateTravelled(p)) break;
                if (std::abs(p.y - gateStart_.y) < std::abs(p.x - gateStart_.x)) {
                    gateMode_ = GateMode::kConsumed; // Ctrl + horizontal: nothing
                    gateConsumedCursor_ = kGateCursorArrow;
                    break;
                }
                laneKind_ = st.laneKind;
                // Velocity keeps a note audible (0 = silent); POSITION spans
                // the selected pad's slices, the only grid known here.
                laneRange_ = laneKind_ == drumsmodel::kLaneVelocity ? drumsmodel::LaneRange{1, 127}
                                                                     : drumsmodel::LaneRangeFor(laneKind_, st.selectedPadWaveCount);
                if (laneKind_ == drumsmodel::kLanePosition) {
                    const int selectedPad = st.summary.selectedPad;
                    laneTargets_.erase(std::remove_if(laneTargets_.begin(), laneTargets_.end(),
                                                      [&](const std::pair<int, int> &target) {
                                                          return laneRange_.hi <= 0 || target.first != selectedPad;
                                                      }),
                                       laneTargets_.end());
                }
                if (laneTargets_.empty()) {
                    gateMode_ = GateMode::kConsumed;
                    gateConsumedCursor_ = kGateCursorVelocity;
                    break;
                }
                GateBeginGroup();
                gateMode_ = GateMode::kLaneDrag;
                laneStarts_.clear();
                for (const auto &target : laneTargets_) {
                    laneStarts_.push_back(st.pattern.pads[(std::size_t)target.first][laneKind_].steps[(std::size_t)target.second]);
                }
                GateDrag(p, modifiers);
                return;
            }
            case GateMode::kLaneDrag: {
                const double perPoint = std::max((double)(laneRange_.hi - laneRange_.lo) / kGateLanePointsPerSpan,
                                                 1.0 / kGateLanePointsPerUnitMax);
                const int delta = (int)std::lround((gateStart_.y - p.y) * perPoint);
                int shown = laneStarts_.empty() ? 0 : std::clamp(laneStarts_[0] + delta, laneRange_.lo, laneRange_.hi);
                for (std::size_t i = 0; i < laneTargets_.size() && i < laneStarts_.size(); ++i) {
                    const int value = std::clamp(laneStarts_[i] + delta, laneRange_.lo, laneRange_.hi);
                    GateWrite(laneTargets_[i].first, laneKind_, laneTargets_[i].second, value);
                    if (laneTargets_[i].first == gatePad_ && laneTargets_[i].second == gateLastStep_) shown = value;
                }
                GateFlush();
                if (onReadout) {
                    std::string name = drumsmodel::LaneLabel(laneKind_);
                    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::toupper(c); });
                    const std::string label = drumsmodel::LaneValueLabel(laneKind_, shown);
                    onReadout(name, label.empty() ? "OFF" : label);
                }
                break;
            }
            case GateMode::kMarquee:
                if (!marqueeDragged_ && !GateTravelled(p)) break;
                marqueeDragged_ = true;
                UpdateMarquee(p);
                break;
            case GateMode::kMove:
                MoveSelection(p, modifiers.has(VSTGUI::ModifierKey::Alt));
                break;
            case GateMode::kResize:
                ResizeNotes(p);
                break;
            default:
                break;
        }
        SetGateCursor(GateDragCursor(modifiers));
    }

    // Eraser: every note the pointer's segment crosses (sampled finer than a
    // cell, so a fast diagonal drag misses none), on any row.
    void EraseAlong(const VSTGUI::CPoint &from, const VSTGUI::CPoint &to) {
        namespace S = DL::Sequencer;
        const double spacing = std::min(S::kGridWidth / state_->view.Port().length, (double)S::kRowHeight) / 3.0;
        const int count = std::max((int)std::ceil(std::hypot(to.x - from.x, to.y - from.y) / spacing), 1);
        bool erased = false;
        for (int index = 1; index <= count; ++index) {
            const double t = (double)index / count;
            const VSTGUI::CPoint point(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t);
            drumsmodel::GateNote note;
            if (!GateNoteAt(point, note)) continue;
            GateWrite(note.pad, drumsmodel::kLaneGate, note.step, 0);
            erased = true;
        }
        if (erased) GateFlush();
    }

    // The rectangle from the press to `p` (clamped to the grid) toggles the
    // selected flag of every note it touches (any cell of it), over the
    // selection the press found (`marqueeBase_`).
    void UpdateMarquee(const VSTGUI::CPoint &p) {
        namespace S = DL::Sequencer;
        const VSTGUI::CRect grid = S::kGrid.rect();
        auto clampX = [&](double x) { return std::clamp(x, grid.left, grid.right); };
        auto clampY = [&](double y) { return std::clamp(y, grid.top, grid.bottom); };
        const double x0 = clampX(gateStart_.x), x1 = clampX(p.x), y0 = clampY(gateStart_.y), y1 = clampY(p.y);
        marquee_ = VSTGUI::CRect(std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1));
        const int s0 = GateClampedStepAt(marquee_.left);
        const int s1 = GateClampedStepAt(marquee_.right);
        const int r0 = std::clamp(GateRowAt(marquee_.top), 0, S::kRowCount - 1);
        const int r1 = std::clamp(GateRowAt(marquee_.bottom), 0, S::kRowCount - 1);
        std::vector<std::pair<int, int>> touched;
        for (int row = r0; row <= r1; ++row) {
            const int pad = S::PadOfRow(row);
            for (int step = s0; step <= s1; ++step) {
                drumsmodel::GateNote note;
                if (!drumsmodel::NoteAt(state_->pattern, pad, step, note)) continue;
                const std::pair<int, int> cell(note.pad, note.step);
                if (std::find(touched.begin(), touched.end(), cell) == touched.end()) touched.push_back(cell);
            }
        }
        std::vector<std::pair<int, int>> cells = marqueeBase_;
        for (const auto &cell : touched) {
            const auto found = std::find(cells.begin(), cells.end(), cell);
            if (found != cells.end()) cells.erase(found);
            else cells.push_back(cell);
        }
        SetGateSelection(cells);
    }

    // `select` = the moved notes are the selection afterwards (a selection's
    // move; a lone note dragged stays unselected). `sources` = the notes'
    // start cells, `anchorStep` = the pressed step.
    void BeginMove(std::vector<std::pair<int, int>> sources, const VSTGUI::CPoint &anchor, int anchorStep, bool select) {
        gateMode_ = GateMode::kMove;
        moveOrigin_ = state_->pattern;
        moveSources_ = std::move(sources);
        moveAnchorRow_ = GateRowAt(anchor.y);
        moveAnchorStep_ = anchorStep;
        moveApplied_ = false;
        moveSelect_ = select;
    }

    // Every cell where `target` differs from the live pattern, written.
    void WritePatternDiff(const drumsmodel::Pattern &target) {
        for (int pad = 0; pad < drumsmodel::kPadsPerEngine; ++pad) {
            for (int kind = 0; kind < drumsmodel::kLaneCount; ++kind) {
                const auto &wanted = target.pads[(std::size_t)pad][kind].steps;
                const auto &current = state_->pattern.pads[(std::size_t)pad][kind].steps;
                if (wanted == current) continue;
                for (int step = 0; step < drumsmodel::kStepCount; ++step) {
                    if (wanted[(std::size_t)step] != current[(std::size_t)step]) GateWrite(pad, kind, step, wanted[(std::size_t)step]);
                }
            }
        }
    }

    void SetGateGhosts(std::vector<drumsmodel::GateNote> ghosts) {
        if (ghosts == gateGhosts_) return;
        gateGhosts_ = std::move(ghosts);
        invalid();
    }

    // MOVE / COPY recomputed from the origin each event: the block's offset
    // (rows grow downwards, pads upwards) clamped inside the pattern (the
    // notes' ends inside the grid); every lane's value travels, a move's
    // sources return to defaults; the overlap rule places the notes.
    void MoveSelection(const VSTGUI::CPoint &p, bool copy) {
        if (moveSources_.empty()) return;
        int minPad = drumsmodel::kPadsPerEngine, maxPad = -1, minStep = drumsmodel::kStepCount, maxEnd = 1;
        for (const auto &source : moveSources_) {
            const int length = std::max(moveOrigin_.pads[(std::size_t)source.first][drumsmodel::kLaneGate].steps[(std::size_t)source.second], 1);
            minPad = std::min(minPad, source.first);
            maxPad = std::max(maxPad, source.first);
            minStep = std::min(minStep, source.second);
            maxEnd = std::max(maxEnd, std::min(source.second + length, drumsmodel::kStepCount));
        }
        const int dPad = std::clamp(moveAnchorRow_ - GateRowAt(p.y), -minPad, drumsmodel::kPadsPerEngine - 1 - maxPad);
        const int dStep = std::clamp(GateClampedStepAt(p.x) - moveAnchorStep_, -minStep, drumsmodel::kStepCount - maxEnd);
        if (moveApplied_ && dPad == moveAppliedPads_ && dStep == moveAppliedSteps_ && copy == moveAppliedCopy_) return;
        drumsmodel::Pattern target = moveOrigin_;
        if (!copy) {
            for (const auto &source : moveSources_) {
                for (int kind = 0; kind < drumsmodel::kLaneCount; ++kind) {
                    target.pads[(std::size_t)source.first][kind].steps[(std::size_t)source.second] = drumsmodel::LaneDefault(kind);
                }
            }
        }
        std::vector<std::pair<int, int>> destinations;
        std::vector<drumsmodel::GateNote> placed;
        for (const auto &source : moveSources_) {
            const int pad = source.first + dPad, step = source.second + dStep;
            for (int kind = 0; kind < drumsmodel::kLaneCount; ++kind) {
                if (kind == drumsmodel::kLaneGate) continue;
                target.pads[(std::size_t)pad][kind].steps[(std::size_t)step] =
                    moveOrigin_.pads[(std::size_t)source.first][kind].steps[(std::size_t)source.second];
            }
            placed.push_back({pad, step,
                              moveOrigin_.pads[(std::size_t)source.first][drumsmodel::kLaneGate].steps[(std::size_t)source.second]});
            destinations.emplace_back(pad, step);
        }
        SetGateGhosts(drumsmodel::PlaceNotes(target, placed));
        WritePatternDiff(target);
        GateFlush();
        if (moveSelect_) SetGateSelection(destinations);
        moveApplied_ = true;
        moveAppliedPads_ = dPad;
        moveAppliedSteps_ = dStep;
        moveAppliedCopy_ = copy;
    }

    // NOTE LENGTH (a drag on an edge), recomputed from the origin each
    // event: every target's start / end by the same delta, inside the
    // range; a moved start carries its step's values (every lane).
    void ResizeNotes(const VSTGUI::CPoint &p) {
        if (resizeTargets_.empty()) return;
        int low = 0, high = 0;
        GateResizeRange(resizeTargets_, resizeEnd_, moveOrigin_, low, high);
        const int boundary = GateNearestBoundary(p.x);
        const int delta = std::clamp(boundary - (resizeEnd_ ? resizeAnchor_.End() : resizeAnchor_.step), low, high);
        if (resizeApplied_ && delta == resizeAppliedDelta_) return;
        drumsmodel::Pattern target = moveOrigin_;
        const bool startMoves = !resizeEnd_ && delta != 0;
        std::vector<drumsmodel::GateNote> placed;
        std::vector<std::pair<int, int>> cells;
        for (const drumsmodel::GateNote &note : resizeTargets_) {
            for (int kind = 0; kind < drumsmodel::kLaneCount; ++kind) {
                if (!startMoves && kind != drumsmodel::kLaneGate) continue;
                target.pads[(std::size_t)note.pad][kind].steps[(std::size_t)note.step] = drumsmodel::LaneDefault(kind);
            }
            placed.push_back(resizeEnd_ ? drumsmodel::GateNote{note.pad, note.step, note.length + delta}
                                        : drumsmodel::GateNote{note.pad, note.step + delta, note.length - delta});
            cells.emplace_back(placed.back().pad, placed.back().step);
        }
        if (startMoves) {
            for (const drumsmodel::GateNote &note : resizeTargets_) {
                for (int kind = 0; kind < drumsmodel::kLaneCount; ++kind) {
                    if (kind == drumsmodel::kLaneGate) continue;
                    target.pads[(std::size_t)note.pad][kind].steps[(std::size_t)(note.step + delta)] =
                        moveOrigin_.pads[(std::size_t)note.pad][kind].steps[(std::size_t)note.step];
                }
            }
        }
        SetGateGhosts(drumsmodel::PlaceNotes(target, placed));
        WritePatternDiff(target);
        GateFlush();
        if (moveSelect_) SetGateSelection(cells);
        resizeApplied_ = true;
        resizeAppliedDelta_ = delta;
    }

    void GateEnd() {
        if (gateMode_ == GateMode::kMarquee) {
            // A Shift-CLICK (the press never travelled): on a note = toggle
            // its selected flag, off a note = clear the selection.
            drumsmodel::GateNote note;
            // The selection it found stays known to the next press (a Shift +
            // double-click's second click).
            if (!marqueeDragged_) {
                shiftClickBase_ = marqueeBase_;
                hasShiftClickBase_ = true;
            }
            if (marqueeDragged_) {
                // The rectangle already set the selection.
            } else if (GateNoteAt(gateStart_, note)) {
                std::vector<std::pair<int, int>> cells = marqueeBase_;
                const auto found = std::find(cells.begin(), cells.end(), std::make_pair(note.pad, note.step));
                if (found != cells.end()) cells.erase(found);
                else cells.emplace_back(note.pad, note.step);
                SetGateSelection(cells);
            } else {
                ClearGateSelection();
            }
            invalid();
        }
        marqueeDragged_ = false;
        gateMode_ = GateMode::kNone;
        moveSources_.clear();
        resizeTargets_.clear();
        SetGateGhosts({});
        if (gateGroupOpen_) {
            gateGroupOpen_ = false;
            if (onEditGroup) onEditGroup(2);
        }
    }

    const drumsmodel::UiState *state_;
    Gesture gesture_ = Gesture::kNone;
    HoverDwell smoothHover_;
    GateMode gateMode_ = GateMode::kNone;
    int gateConsumedCursor_ = kGateCursorArrow;
    int gateCursor_ = kGateCursorArrow;
    bool gateGroupOpen_ = false;
    int gatePad_ = -1;
    int gateLastStep_ = -1;
    // A press on a note: the PRESSED step (a move's anchor; gateLastStep_ =
    // the note's start).
    int gateAnchorStep_ = -1;
    VSTGUI::CPoint gateStart_;
    // The pointer over the grid (a modifier pressed without a move).
    VSTGUI::CPoint hoverPoint_;
    bool hoverInGrid_ = false;
    // The hovered row's wash (mac `DrumsStore.hoveredPad`), -1 = none.
    int hoverRow_ = -1;
    static constexpr double kHoverRowAlpha = 0.3;
    // NOTE LENGTH drag (on an edge): the notes at the press, the
    // grabbed one, which edge, the last delta applied.
    std::vector<drumsmodel::GateNote> resizeTargets_;
    drumsmodel::GateNote resizeAnchor_;
    bool resizeEnd_ = false;
    bool resizeApplied_ = false;
    int resizeAppliedDelta_ = 0;
    // The notes a move / resize in progress removes or cuts (dashed).
    std::vector<drumsmodel::GateNote> gateGhosts_;
    VSTGUI::CPoint gateLastPoint_;
    std::vector<std::pair<int, int>> marqueeBase_;
    bool marqueeDragged_ = false;
    // The selection a Shift-CLICK found (before its toggle), for the press
    // right after it: the second click of a Shift + double-click.
    std::vector<std::pair<int, int>> shiftClickBase_;
    bool hasShiftClickBase_ = false;
    // Ctrl + drag: the lane (the one shown at the drag's start) and its
    // range, the notes edited and their value at the press.
    int laneKind_ = drumsmodel::kLaneVelocity;
    drumsmodel::LaneRange laneRange_{1, 127};
    std::vector<std::pair<int, int>> laneTargets_;
    std::vector<int> laneStarts_;
    bool moveSelect_ = true;
    VSTGUI::CRect marquee_;
    drumsmodel::Pattern moveOrigin_;
    std::vector<std::pair<int, int>> moveSources_;
    int moveAnchorRow_ = 0;
    int moveAnchorStep_ = 0;
    bool moveApplied_ = false;
    int moveAppliedPads_ = 0;
    int moveAppliedSteps_ = 0;
    bool moveAppliedCopy_ = false;
    std::array<std::uint64_t, drumsmodel::kPadsPerEngine> selection_{};
    int selectionEngine_ = -1;
    int selectionPattern_ = -1;
    double rulerAnchorStep_ = 0.0;
    double rulerStartZoom_ = 1.0;
    bool rulerMoved_ = false;
    int lastStep_ = -1;
    bool togglePaintValue_ = false;
    int lastPad_ = -1;
    int lanePaintValue_ = 0;
    bool laneModeConsumed_ = false;
    int lanePressStep_ = -1;
    double lanePressMs_ = 0.0;
    int lanePressCount_ = 0;
    // A selection's relative lane edit: the targets, their values at the
    // press, the pressed note's.
    bool laneRelative_ = false;
    std::vector<std::pair<int, int>> laneRelTargets_;
    std::vector<int> laneRelStarts_;
    int laneRelBase_ = 0;
    VSTGUI::CPoint dragStart_;
    double smoothDragStart_ = 0.0;
    double smoothDragDisplay_ = -1.0;
    double wheelRemainder_ = 0.0;
    int lastBlinkPhase_ = -1;
    int lastPlayhead_ = -2;
    double lastProgress_ = -2.0;
    int lastPending_ = -2;
};

// ---- Scene bar -------------------------------------------------------------------

class DrumsSceneBar : public VSTGUI::CView {
public:
    explicit DrumsSceneBar(const drumsmodel::UiState *state)
        : VSTGUI::CView(DL::kSceneBar.rect()), state_(state) {}

    std::function<void()> onResync;
    std::function<void(int percent)> onSetSwing;
    std::function<void(int scene)> onTapScene;
    std::function<void(int scene)> onEditScene;
    // A scene chip dragged onto another: SWAP, Alt = COPY (mac `dropScene`).
    std::function<void(int source, int target, bool copy)> onDropScene;
    std::function<void(const VSTGUI::CRect &anchor)> onOpenLaunchGrid;
    std::function<void(drumsmodel::PatternTool tool)> onArmTool;
    std::function<void()> onApplySwingOffer;
    std::function<void()> onDismissSwingOffer;
    std::function<void(const std::string &, const std::string &)> onReadout;
    std::function<void(int cursor)> onCursor;

    void ModifiersChanged(const VSTGUI::Modifiers &modifiers) {
        if (sceneDragging_) UpdateSceneDragCursor(modifiers);
    }

    void tick(double nowMs) {
        if (state_ == nullptr) return;
        const bool blinking = state_->sceneTool != drumsmodel::PatternTool::kNone;
        const int blinkPhase = blinking ? (int)(nowMs / 500.0) % 2 : 0;
        const double progress = state_->summary.pendingScene >= 0 ? state_->sceneLaunchProgress : -1.0;
        const double measure = state_->resyncArmed ? state_->measureProgress : -1.0;
        if (blinkPhase != lastBlinkPhase_ || std::abs(progress - lastProgress_) > 0.004
            || std::abs(measure - lastMeasure_) > 0.004 || state_->summary.pendingScene != lastPending_) {
            lastBlinkPhase_ = blinkPhase;
            lastProgress_ = progress;
            lastMeasure_ = measure;
            lastPending_ = state_->summary.pendingScene;
            invalid();
        }
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        if (state_ == nullptr) return;
        namespace S = DL::Scenes;
        const drumsmodel::UiState &st = *state_;
        // RESYNC: the chip fills with the bar's progress while armed.
        {
            SeqChipLook look{"Resync", st.resyncArmed};
            look.fontSize = 11.0;
            if (st.resyncArmed) look.progress = std::clamp(st.measureProgress, 0.0, 1.0);
            DrawSeqChip(context, S::kResync.rect(), look);
        }
        // SWING: 50 = OFF (empty arc, blank label), 51..75 on a 100-step arc.
        {
            const double mapped = swingDragDisplay_ >= 0.0 ? swingDragDisplay_ : MappedSwing(st.summary.swing);
            DrawArcKnob(context, S::kSwing.rect(), mapped / 100.0, "swing", st.summary.swing == 50 ? 0.18 : 0.55);
        }
        const bool armed = st.sceneTool != drumsmodel::PatternTool::kNone;
        const bool dimmed = armed && lastBlinkPhase_ == 0;
        for (int scene = 0; scene < drumsmodel::kSceneCount; ++scene) {
            SeqChipLook look;
            look.label = st.summary.SceneLabel(scene);
            look.lit = st.summary.selectedScene == scene;
            look.presence = st.SceneHasEvents(scene);
            look.padding = 6.0;
            if (st.summary.pendingScene == scene) look.progress = std::max(st.sceneLaunchProgress, 0.0);
            look.alpha = (dimmed && !look.lit ? 0.45 : 1.0) * (sceneDragging_ && pressedScene_ == scene ? 0.6 : 1.0);
            DrawSeqChip(context, S::Button(scene).rect(), look);
            if (sceneDragging_ && sceneDropTarget_ == scene) {
                VSTGUI::CRect ring = S::Button(scene).rect();
                ring.inset(1.0, 1.0);
                StrokeRound(context, ring, T.seqButtonRadius, T.accent, 2.0);
            }
        }
        {
            SeqChipLook look;
            look.label = drumsmodel::LaunchGridLabel(st.sceneLaunchGrid);
            look.chevron = true;
            DrawSeqChip(context, S::kLaunchGrid.rect(), look);
            SeqChipLook copy{"Copy", st.sceneTool == drumsmodel::PatternTool::kCopy};
            copy.alpha = dimmed && copy.lit ? 0.45 : 1.0;
            DrawSeqChip(context, S::kCopy.rect(), copy);
            SeqChipLook swap{"Swap", st.sceneTool == drumsmodel::PatternTool::kSwap};
            swap.alpha = dimmed && swap.lit ? 0.45 : 1.0;
            DrawSeqChip(context, S::kSwap.rect(), swap);
        }
        // A loaded track's SWING offer: "Swing n%" (click = apply) + x.
        if (st.summary.swingOffer >= 50) {
            DrawSeqChip(context, S::kSwingOffer.rect(), SeqChipLook{"Swing " + SwingLabel(st.summary.swingOffer), true});
            const VSTGUI::CRect x = S::kSwingOfferDismiss.rect();
            DrawSeqChip(context, x, SeqChipLook{});
            const double cx = x.getCenter().x, cy = x.getCenter().y;
            context->setFrameColor(T.seqButtonText);
            context->setLineWidth(1.4);
            context->setLineStyle(VSTGUI::kLineSolid);
            context->drawLine(VSTGUI::CPoint(cx - 3.0, cy - 3.0), VSTGUI::CPoint(cx + 3.0, cy + 3.0));
            context->drawLine(VSTGUI::CPoint(cx - 3.0, cy + 3.0), VSTGUI::CPoint(cx + 3.0, cy - 3.0));
        }
    }

    void onMouseDownEvent(VSTGUI::MouseDownEvent &event) override {
        if (state_ == nullptr || !event.buttonState.isLeft()) return;
        namespace S = DL::Scenes;
        const VSTGUI::CPoint p = event.mousePosition;
        event.consumed = true;
        swingHover_.cancel();
        if (S::kResync.contains(p.x, p.y)) { if (onResync) onResync(); return; }
        if (S::kSwing.contains(p.x, p.y)) {
            swingDragging_ = true;
            dragStart_ = p;
            swingDragStart_ = MappedSwing(state_->summary.swing);
            swingDragDisplay_ = swingDragStart_;
            if (onReadout) onReadout("SWING", SwingLabel(state_->summary.swing));
            return;
        }
        // A scene chip taps on RELEASE; pressed and moved 3 pt = a SCENE DRAG
        // inside the bar (no file): the chip under the pointer ringed, the
        // release there swaps (Alt = copies) the two scenes.
        for (int scene = 0; scene < drumsmodel::kSceneCount; ++scene) {
            if (!S::Button(scene).contains(p.x, p.y)) continue;
            pressedScene_ = scene;
            sceneDragging_ = false;
            sceneDropTarget_ = -1;
            dragStart_ = p;
            return;
        }
        if (S::kLaunchGrid.contains(p.x, p.y)) { if (onOpenLaunchGrid) onOpenLaunchGrid(S::kLaunchGrid.rect()); return; }
        if (S::kCopy.contains(p.x, p.y)) { if (onArmTool) onArmTool(drumsmodel::PatternTool::kCopy); return; }
        if (S::kSwap.contains(p.x, p.y)) { if (onArmTool) onArmTool(drumsmodel::PatternTool::kSwap); return; }
        if (state_->summary.swingOffer >= 50) {
            if (S::kSwingOffer.contains(p.x, p.y)) { if (onApplySwingOffer) onApplySwingOffer(); return; }
            if (S::kSwingOfferDismiss.contains(p.x, p.y)) { if (onDismissSwingOffer) onDismissSwingOffer(); return; }
        }
        event.consumed = false;
    }

    void onMouseMoveEvent(VSTGUI::MouseMoveEvent &event) override {
        if (state_ == nullptr) return;
        if (pressedScene_ >= 0) {
            event.consumed = true;
            const VSTGUI::CPoint p = event.mousePosition;
            if (!sceneDragging_ && std::hypot(p.x - dragStart_.x, p.y - dragStart_.y) < kSceneDragThreshold) return;
            sceneDragging_ = true;
            UpdateSceneDragCursor(event.modifiers);
            int target = -1;
            for (int scene = 0; scene < drumsmodel::kSceneCount; ++scene) {
                if (DL::Scenes::Button(scene).contains(p.x, p.y)) target = scene == pressedScene_ ? -1 : scene;
            }
            sceneDropTarget_ = target;
            invalid();
            return;
        }
        if (!swingDragging_) {
            // Hover: the swing knob's readout after the controls' dwell.
            const VSTGUI::CPoint p = event.mousePosition;
            swingHover_.update(DL::Scenes::kSwing.contains(p.x, p.y), [this]() {
                if (state_ != nullptr && onReadout) onReadout("SWING", SwingLabel(state_->summary.swing));
            });
            const bool offered = state_->summary.swingOffer >= 50;
            offerHover_.update(offered && DL::Scenes::kSwingOffer.contains(p.x, p.y), [this]() {
                if (state_ != nullptr && onReadout) {
                    onReadout("TRACK SWING", SwingLabel(state_->summary.swingOffer) + ": click to apply");
                }
            });
            dismissHover_.update(offered && DL::Scenes::kSwingOfferDismiss.contains(p.x, p.y), [this]() {
                if (state_ != nullptr && onReadout) onReadout("TRACK SWING", "keep " + SwingLabel(state_->summary.swing));
            });
            return;
        }
        event.consumed = true;
        const double next = std::clamp(swingDragStart_ - (event.mousePosition.y - dragStart_.y) * 0.45, 0.0, 100.0);
        swingDragDisplay_ = next;
        const int swing = SwingForStep(next);
        if (onSetSwing) onSetSwing(swing);
        if (onReadout) onReadout("SWING", SwingLabel(swing));
        invalid();
    }

    void onMouseUpEvent(VSTGUI::MouseUpEvent &event) override {
        if (pressedScene_ >= 0) {
            event.consumed = true;
            const int scene = pressedScene_;
            const bool dragged = sceneDragging_;
            const int target = sceneDropTarget_;
            ResetSceneDrag();
            if (dragged) {
                if (target >= 0 && onDropScene) onDropScene(scene, target, event.modifiers.has(VSTGUI::ModifierKey::Alt));
                return;
            }
            // A second click on the same chip within 0.35 s opens the dialog
            // (the first selected the scene).
            const double now = SteadyNowMs();
            if (state_ != nullptr && state_->sceneTool == drumsmodel::PatternTool::kNone && lastTapScene_ == scene
                && now - lastTapMs_ < 350.0) {
                lastTapScene_ = -1;
                if (onEditScene) onEditScene(scene);
                return;
            }
            lastTapScene_ = scene;
            lastTapMs_ = now;
            if (onTapScene) onTapScene(scene);
            return;
        }
        if (!swingDragging_) return;
        event.consumed = true;
        swingDragging_ = false;
        swingDragDisplay_ = -1.0;
        invalid();
    }

    void onMouseCancelEvent(VSTGUI::MouseCancelEvent &event) override {
        event.consumed = swingDragging_ || pressedScene_ >= 0;
        ResetSceneDrag();
        swingDragging_ = false;
        swingDragDisplay_ = -1.0;
        invalid();
    }

    void onMouseExitEvent(VSTGUI::MouseExitEvent &event) override {
        (void)event;
        swingHover_.cancel();
        offerHover_.cancel();
        dismissHover_.cancel();
    }

    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (state_ == nullptr) return;
        const VSTGUI::CPoint p = event.mousePosition;
        if (!DL::Scenes::kSwing.contains(p.x, p.y)) return;
        event.consumed = true;
        const int steps = WheelSteps(WheelNotches(event), 25, event.modifiers.has(VSTGUI::ModifierKey::Shift), wheelRemainder_);
        if (steps == 0) return;
        const int next = std::clamp(state_->summary.swing + steps, 50, 75);
        if (next == state_->summary.swing) return;
        if (onSetSwing) onSetSwing(next);
        if (onReadout) onReadout("SWING", SwingLabel(next));
    }

    static std::string SwingLabel(int swing) { return swing <= 50 ? "OFF" : std::to_string(swing) + "%"; }

private:
    static constexpr double kSceneDragThreshold = 3.0;

    void UpdateSceneDragCursor(const VSTGUI::Modifiers &modifiers) {
        const int next = modifiers.has(VSTGUI::ModifierKey::Alt)
                             ? DrumsSequencerPanel::kGateCursorCopy
                             : DrumsSequencerPanel::kGateCursorMoveDrag;
        if (next == sceneDragCursor_) return;
        sceneDragCursor_ = next;
        if (onCursor) onCursor(next);
    }

    void ResetSceneDrag() {
        const bool dragged = sceneDragging_;
        pressedScene_ = -1;
        sceneDragging_ = false;
        sceneDropTarget_ = -1;
        if (sceneDragCursor_ != DrumsSequencerPanel::kGateCursorArrow) {
            sceneDragCursor_ = DrumsSequencerPanel::kGateCursorArrow;
            if (onCursor) onCursor(DrumsSequencerPanel::kGateCursorArrow);
        }
        if (dragged) invalid();
    }

    static double MappedSwing(int swing) {
        const int clamped = std::clamp(swing, 50, 75);
        return clamped == 50 ? 0.0 : 1.0 + ((double)(clamped - 51) / 24.0) * 99.0;
    }
    static int SwingForStep(double step) {
        const double clamped = std::clamp(step, 0.0, 100.0);
        return clamped <= 0.0 ? 50 : 51 + (int)std::lround((clamped - 1.0) / 99.0 * 24.0);
    }

    const drumsmodel::UiState *state_;
    HoverDwell swingHover_;
    HoverDwell offerHover_;
    HoverDwell dismissHover_;
    bool swingDragging_ = false;
    VSTGUI::CPoint dragStart_;
    double swingDragStart_ = 0.0;
    double swingDragDisplay_ = -1.0;
    double wheelRemainder_ = 0.0;
    int lastTapScene_ = -1;
    double lastTapMs_ = 0.0;
    // Scene chip press / drag: the chip pressed (-1 = none), moved past the
    // threshold, and the chip under the pointer (-1 = none / itself).
    int pressedScene_ = -1;
    bool sceneDragging_ = false;
    int sceneDropTarget_ = -1;
    int sceneDragCursor_ = DrumsSequencerPanel::kGateCursorArrow;
    int lastBlinkPhase_ = -1;
    double lastProgress_ = -2.0;
    double lastMeasure_ = -2.0;
    int lastPending_ = -2;
};

// ---- Engine tabs ---------------------------------------------------------------

// `DrumsEngineTabs`: M [tab] per engine in the top bar (outlined square M,
// no track solo). ONE gesture surface: a press on M (or Alt-click anywhere
// in the group) toggles the engine's mute and a horizontal drag paints that
// value across the engines it crosses; a tab press selects, a
// second press within 0.35 s renames; right-click = the engine menu. The
// ENGINE LEVEL knobs after the tabs are separate `MiniKnob` views the editor
// lays over this surface. The MIXER shows the same row elsewhere: a second
// instance in its own geometry (`row`).
class DrumsEngineTabs : public VSTGUI::CView {
public:
    explicit DrumsEngineTabs(const drumsmodel::UiState *state, const DL::TrackRow &row = DL::Engines::kRow)
        : VSTGUI::CView(row.Surface().rect()), state_(state), row_(row) {}

    std::function<void(int engine)> onSelect;
    std::function<void(int engine)> onRename;
    std::function<void(int engine, const VSTGUI::CRect &tab)> onMenu;
    std::function<void(int engine, bool on)> onSetMute;

    void tick() {
        if (state_ == nullptr) return;
        int sounding = 0;
        for (int e = 0; e < drumsmodel::kEngineCount; ++e) if (state_->IsSoundingEngine(e)) sounding |= 1 << e;
        if (sounding != lastSounding_) {
            lastSounding_ = sounding;
            invalid();
        }
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        if (state_ == nullptr) return;
        const DL::TrackRow &E = row_;
        const drumsmodel::Summary &summary = state_->summary;
        for (int engine = 0; engine < drumsmodel::kEngineCount; ++engine) {
            const drumsmodel::EngineInfo &info = summary.engines[(std::size_t)engine];
            DrawTinyToggle(context, E.Mute(engine).rect(), true, info.mute, true, 10.0);
            const bool selected = summary.selectedEngine == engine;
            const bool audible = !info.mute;
            const VSTGUI::CRect tab = E.Tab(engine).rect();
            const double radius = T.topbarButtonRadius;
            FillRound(context, tab, radius, selected ? T.accent : T.topbarButtonBg);
            // A `.oxdtrack` dragged over it: the pad cells' drop ring.
            const bool dropTarget = state_->dropTargetTrack == engine;
            StrokeRound(context, tab, radius,
                        dropTarget ? (selected ? T.accentText : T.accent) : (selected ? T.accent : T.topbarButtonBorder),
                        dropTarget ? 2.0 : 1.0);
            context->setFontColor(Fade(selected ? T.accentText : T.topbarButtonText, audible ? 1.0 : 0.4));
            VSTGUI::CRect text = tab;
            text.inset(6.0, 0.0);
            // 9 pt; a name that does not fit drops to 7 pt (then truncates), mac `DrumsEngineTab`.
            const std::string label = summary.EngineLabel(engine);
            context->setFont(SystemBold(9.0));
            if (context->getStringWidth(label.c_str()) > text.getWidth()) context->setFont(SystemBold(7.0));
            context->drawString(EllipsizedToWidth(context, label, text.getWidth()).c_str(), text, VSTGUI::kCenterText);
            if (state_->IsSoundingEngine(engine)) {
                const double cx = tab.getCenter().x;
                FillRound(context, VSTGUI::CRect(cx - DL::Pads::kActivityWidth / 2.0, tab.bottom - 5.0,
                                                 cx + DL::Pads::kActivityWidth / 2.0, tab.bottom - 3.0), 1.0, T.padActivity);
            }
        }
    }

    void onMouseDownEvent(VSTGUI::MouseDownEvent &event) override {
        if (state_ == nullptr) return;
        const DL::TrackRow &E = row_;
        const VSTGUI::CPoint p = event.mousePosition;
        const double localX = p.x - E.Surface().x;
        const int engine = E.EngineAtX(localX);
        if (engine < 0) return;
        event.consumed = true;
        if (event.buttonState.isRight()) {
            if (onMenu) onMenu(engine, E.Tab(engine).rect());
            return;
        }
        if (!event.buttonState.isLeft()) return;
        const drumsmodel::EngineInfo &info = state_->summary.engines[(std::size_t)engine];
        DL::TrackPart part = E.PartAt(localX);
        if (event.modifiers.has(VSTGUI::ModifierKey::Alt)) part = DL::TrackPart::kMute;
        mode_ = part;
        lastEngine_ = engine;
        switch (part) {
            case DL::TrackPart::kTab: {
                if (onSelect) onSelect(engine);
                const double now = SteadyNowMs();
                if (lastTabEngine_ == engine && now - lastTabMs_ < 350.0) {
                    lastTabEngine_ = -1;
                    if (onRename) onRename(engine);
                } else {
                    lastTabEngine_ = engine;
                    lastTabMs_ = now;
                }
                break;
            }
            case DL::TrackPart::kMute:
                paintValue_ = !info.mute;
                if (onSetMute) onSetMute(engine, paintValue_);
                break;
        }
        pressed_ = true;
    }

    void onMouseMoveEvent(VSTGUI::MouseMoveEvent &event) override {
        if (!pressed_ || state_ == nullptr || mode_ == DL::TrackPart::kTab) return;
        event.consumed = true;
        const int engine = row_.EngineAtX(event.mousePosition.x - row_.Surface().x);
        if (engine < 0 || engine == lastEngine_) return;
        lastEngine_ = engine;
        if (onSetMute) onSetMute(engine, paintValue_);
    }

    void onMouseUpEvent(VSTGUI::MouseUpEvent &event) override {
        event.consumed = pressed_;
        pressed_ = false;
        lastEngine_ = -1;
    }

    void onMouseCancelEvent(VSTGUI::MouseCancelEvent &event) override {
        event.consumed = pressed_;
        pressed_ = false;
        lastEngine_ = -1;
    }

private:
    const drumsmodel::UiState *state_;
    DL::TrackRow row_;
    bool pressed_ = false;
    DL::TrackPart mode_ = DL::TrackPart::kTab;
    bool paintValue_ = false;
    int lastEngine_ = -1;
    int lastTabEngine_ = -1;
    double lastTabMs_ = 0.0;
    int lastSounding_ = -1;
};


// ---- Scene rename & init dialog -----------------------------------------------

// `DrumsSceneEditorDialog` (double-click a scene chip): one OK renames the
// scene AND, when a pattern is picked, points every engine of that scene at
// it. Simple's modal chrome (the ModalDialog's panel / header / buttons, in
// the theme's dialog colours), 460 wide: title = the scene's default name,
// the name field (the editor parks its CTextEdit over `fieldRect()`), "Set
// this scene's patterns to:" + 16 exclusive pattern buttons + "Unselected =
// no change", Cancel / OK (OK greyed while the name is empty).
class DrumsSceneDialog : public VSTGUI::CView {
public:
    explicit DrumsSceneDialog(const VSTGUI::CRect &frameSize) : VSTGUI::CView(frameSize) {
        setVisible(false);
    }

    // OK: the typed name (trimmed by the editor) and the picked pattern (-1 = none).
    std::function<void(const std::string &name, int pattern)> onConfirm;
    std::function<void()> onCancel;

    bool isOpen() const { return open_; }
    int pickedPattern() const { return pattern_; }

    void show(const std::string &title, const std::string &name) {
        title_ = title;
        name_ = name;
        pattern_ = -1;
        pressed_ = -99;
        open_ = true;
        setVisible(true);
        setMouseEnabled(true);
        invalid();
    }
    void hide() {
        if (!open_) return;
        open_ = false;
        setVisible(false);
        invalid();
    }
    void setFieldText(const std::string &text) {
        name_ = text;
        invalid();
    }
    bool canConfirm() const {
        for (char c : name_) if (!std::isspace((unsigned char)c)) return true;
        return false;
    }
    void triggerConfirm() {
        if (!open_ || !canConfirm()) return;
        auto confirm = onConfirm;
        const std::string name = name_;
        const int pattern = pattern_;
        hide();
        if (confirm) confirm(name, pattern);
    }
    void triggerCancel() {
        if (!open_) return;
        auto cancel = onCancel;
        hide();
        if (cancel) cancel();
    }
    VSTGUI::CRect fieldRect() const { return LayoutNow().field; }

    void draw(VSTGUI::CDrawContext *context) override {
        if (!open_) return;
        BeginSmoothDraw(context);
        const Layout l = LayoutNow();
        context->setFillColor(VSTGUI::CColor(0, 0, 0, 140)); // backdrop @0.55
        context->drawRect(getViewSize(), VSTGUI::kDrawFilled);
        FillRound(context, l.panel, 10.0, T.dialogBg);
        StrokeRound(context, l.panel, 10.0, T.dialogBorder);
        context->setFont(SystemBold(13.0));
        context->setFontColor(T.dialogText);
        context->drawString(title_.c_str(), l.title, VSTGUI::kLeftText);
        DrawButton(context, l.close, "X  close", kClose, false, true);
        FillRound(context, l.field, 4.0, T.dialogFieldBg);
        StrokeRound(context, l.field, 4.0, T.dialogBorder);
        context->setFont(SystemNormal(13.0));
        context->setFontColor(T.dialogMutedText);
        context->drawString("Set this scene's patterns to:", l.caption, VSTGUI::kLeftText);
        for (int p = 0; p < drumsmodel::kPatternsPerEngine; ++p) {
            const bool active = pattern_ == p;
            const VSTGUI::CRect cell = PatternRect(l, p);
            FillRound(context, cell, 4.0, active ? T.dialogAccent : T.dialogButtonBg);
            StrokeRound(context, cell, 4.0, T.dialogBorder);
            DrawChipText(context, std::to_string(p + 1), cell, SystemSemibold(12.0), active ? T.dialogAccentText : T.dialogButtonText);
        }
        context->setFont(SystemNormal(12.0));
        context->setFontColor(Fade(T.dialogMutedText, 0.78));
        context->drawString("Unselected = no change", l.hint, VSTGUI::kLeftText);
        DrawButton(context, l.cancel, "Cancel", kCancel, false, true);
        DrawButton(context, l.confirm, "OK", kConfirm, true, canConfirm());
        setDirty(false);
    }

    void onMouseDownEvent(VSTGUI::MouseDownEvent &event) override {
        if (!open_) return;
        event.consumed = true;
        if (!event.buttonState.isLeft()) return;
        const Layout l = LayoutNow();
        const VSTGUI::CPoint p = event.mousePosition;
        if (!l.panel.pointInside(p)) { triggerCancel(); return; }
        if (l.close.pointInside(p)) { pressed_ = kClose; invalid(); return; }
        if (l.cancel.pointInside(p)) { pressed_ = kCancel; invalid(); return; }
        if (l.confirm.pointInside(p) && canConfirm()) { pressed_ = kConfirm; invalid(); return; }
        for (int i = 0; i < drumsmodel::kPatternsPerEngine; ++i) {
            if (PatternRect(l, i).pointInside(p)) {
                pattern_ = pattern_ == i ? -1 : i; // exclusive: tapping the picked one unpicks it
                invalid();
                return;
            }
        }
    }
    void onMouseUpEvent(VSTGUI::MouseUpEvent &event) override {
        if (!open_) return;
        event.consumed = true;
        const int pressed = pressed_;
        pressed_ = -99;
        invalid();
        const Layout l = LayoutNow();
        const VSTGUI::CPoint p = event.mousePosition;
        if (pressed == kClose && l.close.pointInside(p)) triggerCancel();
        else if (pressed == kCancel && l.cancel.pointInside(p)) triggerCancel();
        else if (pressed == kConfirm && l.confirm.pointInside(p)) triggerConfirm();
    }
    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override { if (open_) event.consumed = true; }

private:
    static constexpr int kClose = -1, kCancel = -2, kConfirm = -3;
    struct Layout { VSTGUI::CRect panel, title, close, field, caption, grid, hint, cancel, confirm; };

    Layout LayoutNow() const {
        Layout l;
        const VSTGUI::CRect view = getViewSize();
        const double width = 460.0, pad = 18.0, gap = 14.0;
        const double height = pad * 2.0 + 18.0 + gap + 32.0 + gap + 18.0 + 8.0 + 30.0 + 8.0 + 16.0 + gap + 4.0 + 30.0;
        const double left = view.left + (view.getWidth() - width) / 2.0;
        const double top = view.top + (view.getHeight() - height) / 2.0;
        l.panel = VSTGUI::CRect(left, top, left + width, top + height);
        const double cl = left + pad, cr = left + width - pad;
        double y = top + pad;
        l.title = VSTGUI::CRect(cl, y, cr - 90.0, y + 18.0);
        l.close = VSTGUI::CRect(cr - 84.0, y - 4.0, cr, y + 22.0);
        y += 18.0 + gap;
        l.field = VSTGUI::CRect(cl, y, cr, y + 32.0);
        y += 32.0 + gap;
        l.caption = VSTGUI::CRect(cl, y, cr, y + 18.0);
        y += 18.0 + 8.0;
        l.grid = VSTGUI::CRect(cl, y, cr, y + 30.0);
        y += 30.0 + 8.0;
        l.hint = VSTGUI::CRect(cl, y, cr, y + 16.0);
        y += 16.0 + gap + 4.0;
        l.confirm = VSTGUI::CRect(cr - 46.0, y, cr, y + 30.0);
        l.cancel = VSTGUI::CRect(l.confirm.left - 16.0 - 74.0, y, l.confirm.left - 16.0, y + 30.0);
        return l;
    }
    static VSTGUI::CRect PatternRect(const Layout &l, int index) {
        const double spacing = 6.0;
        const double w = (l.grid.getWidth() - spacing * (drumsmodel::kPatternsPerEngine - 1)) / drumsmodel::kPatternsPerEngine;
        const double x = l.grid.left + index * (w + spacing);
        return VSTGUI::CRect(x, l.grid.top, x + w, l.grid.bottom);
    }
    void DrawButton(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, const std::string &label, int button,
                    bool accentFill, bool enabled) const {
        const bool highlighted = enabled && (accentFill || pressed_ == button);
        FillRound(context, rect, 4.0, highlighted ? Fade(T.dialogAccent, enabled ? 1.0 : 0.4) : Fade(T.dialogButtonBg, enabled ? 1.0 : 0.6));
        StrokeRound(context, rect, 4.0, T.dialogBorder);
        VSTGUI::CColor text = highlighted ? T.dialogAccentText : T.dialogButtonText;
        if (!enabled) text = Fade(text, 0.5);
        DrawChipText(context, label, rect, SystemBold(12.0), text);
    }

    bool open_ = false;
    std::string title_;
    std::string name_;
    int pattern_ = -1;
    int pressed_ = -99;
};

// ---- Chord memory dialog -----------------------------------------------------

// `DrumsChordMemoryDialog`: Oxo Sample's chord memory for the SELECTED pad in
// the pattern shown, three semitone offsets (-12..+12, 0 = unused) as sliders
// drawn like the parameter lane (solid bars from the centre). Reads the live
// model at every draw (undo, a pad / pattern switch show through); a drag
// writes through `onChange` (the engine coalesces it into one history step).
// 300 wide: "Chord memory" + Reset (accent text), close, the sliders (190
// high), "<pad>, pattern n" (+ the MONO note).
class DrumsChordDialog : public VSTGUI::CView {
public:
    DrumsChordDialog(const VSTGUI::CRect &frameSize, const drumsmodel::UiState *state)
        : VSTGUI::CView(frameSize), state_(state) {
        setVisible(false);
    }

    std::function<void(int slot, int offset)> onChange;
    std::function<void()> onReset;
    std::function<bool()> isMono;

    bool isOpen() const { return open_; }
    void show() {
        open_ = true;
        dragSlot_ = -1;
        pressed_ = 0;
        setVisible(true);
        setMouseEnabled(true);
        invalid();
    }
    void hide() {
        if (!open_) return;
        open_ = false;
        dragSlot_ = -1;
        setVisible(false);
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        if (!open_) return;
        BeginSmoothDraw(context);
        const Layout l = LayoutNow();
        const drumsmodel::UiState &st = *state_;
        const int pad = st.summary.selectedPad;
        const std::array<int, drumsmodel::kChordSlotCount> &chord = st.pattern.pads[(std::size_t)pad].chord;
        context->setFillColor(VSTGUI::CColor(0, 0, 0, 140)); // backdrop @0.55
        context->drawRect(getViewSize(), VSTGUI::kDrawFilled);
        FillRound(context, l.panel, 10.0, T.dialogBg);
        StrokeRound(context, l.panel, 10.0, T.dialogBorder);
        context->setFont(SystemBold(13.0));
        context->setFontColor(T.dialogText);
        context->drawString("Chord memory", l.title, VSTGUI::kLeftText);
        context->setFont(SystemSemibold(11.0));
        context->setFontColor(T.dialogAccent);
        context->drawString("Reset", l.reset, VSTGUI::kLeftText);
        const bool closeLit = pressed_ == kClose;
        FillRound(context, l.close, 4.0, closeLit ? T.dialogAccent : T.dialogButtonBg);
        StrokeRound(context, l.close, 4.0, T.dialogBorder);
        DrawChipText(context, "X  close", l.close, SystemBold(12.0), closeLit ? T.dialogAccentText : T.dialogButtonText);
        for (int slot = 0; slot < drumsmodel::kChordSlotCount; ++slot) {
            const int value = chord[(std::size_t)slot];
            const VSTGUI::CRect label = LabelRect(l, slot), bars = BarsRect(l, slot);
            const std::string text = value > 0 ? "+" + std::to_string(value) : std::to_string(value);
            DrawChipText(context, text, label, SystemSemibold(13.0), value != 0 ? T.seqLaneEvent : T.dialogMutedText);
            context->setFillColor(T.dialogFieldBg);
            context->drawRect(bars, VSTGUI::kDrawFilled);
            const double centre = bars.top + bars.getHeight() / 2.0;
            context->setFillColor(T.dialogBorder);
            context->drawRect(VSTGUI::CRect(bars.left, centre - 0.5, bars.right, centre + 0.5), VSTGUI::kDrawFilled);
            if (value != 0) {
                const double h = std::abs(value) / (double)drumsmodel::kChordMaxOffset * (bars.getHeight() / 2.0 - 2.0);
                context->setFillColor(T.seqLaneEvent);
                context->drawRect(VSTGUI::CRect(bars.left + 4.0, value > 0 ? centre - h : centre, bars.right - 4.0,
                                                value > 0 ? centre : centre + h),
                                  VSTGUI::kDrawFilled);
            }
            context->setFrameColor(T.dialogBorder);
            context->setLineWidth(1.0);
            context->drawRect(bars, VSTGUI::kDrawStroked);
        }
        std::string caption = "Pad " + std::to_string(pad + 1);
        const auto &pads = st.summary.engines[(std::size_t)st.summary.selectedEngine].pads;
        if ((std::size_t)pad < pads.size() && !pads[(std::size_t)pad].name.empty()) caption = pads[(std::size_t)pad].name;
        caption += ", pattern " + std::to_string(st.pattern.index + 1);
        context->setFont(SystemNormal(12.0));
        context->setFontColor(T.dialogMutedText);
        context->drawString(caption.c_str(), l.caption, VSTGUI::kLeftText);
        if (l.mono) {
            context->setFontColor(Fade(T.dialogMutedText, 0.78));
            context->drawString("MONO pad: only one note sounds", l.monoNote, VSTGUI::kLeftText);
        }
        setDirty(false);
    }

    void onMouseDownEvent(VSTGUI::MouseDownEvent &event) override {
        if (!open_) return;
        event.consumed = true;
        if (!event.buttonState.isLeft()) return;
        const Layout l = LayoutNow();
        const VSTGUI::CPoint p = event.mousePosition;
        if (!l.panel.pointInside(p)) { hide(); return; }
        if (l.close.pointInside(p)) { pressed_ = kClose; invalid(); return; }
        if (l.reset.pointInside(p)) { if (onReset) onReset(); invalid(); return; }
        for (int slot = 0; slot < drumsmodel::kChordSlotCount; ++slot) {
            if (BarsRect(l, slot).pointInside(p)) {
                dragSlot_ = slot;
                Drag(l, p);
                return;
            }
        }
    }
    void onMouseMoveEvent(VSTGUI::MouseMoveEvent &event) override {
        if (!open_) return;
        event.consumed = true;
        if (dragSlot_ >= 0) Drag(LayoutNow(), event.mousePosition);
    }
    void onMouseUpEvent(VSTGUI::MouseUpEvent &event) override {
        if (!open_) return;
        event.consumed = true;
        dragSlot_ = -1;
        const int pressed = pressed_;
        pressed_ = 0;
        invalid();
        if (pressed == kClose && LayoutNow().close.pointInside(event.mousePosition)) hide();
    }
    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override { if (open_) event.consumed = true; }

private:
    static constexpr int kClose = 1;
    static constexpr double kSliderGap = 10.0, kSliderHeight = 190.0, kLabelHeight = 16.0;
    struct Layout {
        VSTGUI::CRect panel, title, reset, close, sliders, caption, monoNote;
        bool mono = false;
    };

    Layout LayoutNow() const {
        Layout l;
        l.mono = isMono && isMono();
        const VSTGUI::CRect view = getViewSize();
        const double width = 300.0, pad = 18.0, gap = 14.0;
        const double height = pad * 2.0 + 22.0 + gap + kSliderHeight + gap + 16.0 + (l.mono ? 4.0 + 16.0 : 0.0);
        const double left = view.left + (view.getWidth() - width) / 2.0;
        const double top = view.top + (view.getHeight() - height) / 2.0;
        l.panel = VSTGUI::CRect(left, top, left + width, top + height);
        const double cl = left + pad, cr = left + width - pad;
        double y = top + pad;
        l.title = VSTGUI::CRect(cl, y, cl + 96.0, y + 22.0);
        l.reset = VSTGUI::CRect(l.title.right + 6.0, y, l.title.right + 46.0, y + 22.0);
        l.close = VSTGUI::CRect(cr - 84.0, y - 4.0, cr, y + 26.0);
        y += 22.0 + gap;
        l.sliders = VSTGUI::CRect(cl, y, cr, y + kSliderHeight);
        y += kSliderHeight + gap;
        l.caption = VSTGUI::CRect(cl, y, cr, y + 16.0);
        l.monoNote = VSTGUI::CRect(cl, y + 20.0, cr, y + 36.0);
        return l;
    }
    static double SliderWidth(const Layout &l) {
        return (l.sliders.getWidth() - kSliderGap * (drumsmodel::kChordSlotCount - 1)) / drumsmodel::kChordSlotCount;
    }
    static VSTGUI::CRect LabelRect(const Layout &l, int slot) {
        const double x = l.sliders.left + slot * (SliderWidth(l) + kSliderGap);
        return VSTGUI::CRect(x, l.sliders.top, x + SliderWidth(l), l.sliders.top + kLabelHeight);
    }
    static VSTGUI::CRect BarsRect(const Layout &l, int slot) {
        const double x = l.sliders.left + slot * (SliderWidth(l) + kSliderGap);
        return VSTGUI::CRect(x, l.sliders.top + kLabelHeight + 6.0, x + SliderWidth(l), l.sliders.bottom);
    }
    void Drag(const Layout &l, const VSTGUI::CPoint &p) {
        const VSTGUI::CRect bars = BarsRect(l, dragSlot_);
        const double ratio = std::clamp(1.0 - (p.y - bars.top) / std::max(bars.getHeight(), 1.0), 0.0, 1.0);
        const int limit = drumsmodel::kChordMaxOffset;
        const int value = (int)std::lround(-limit + ratio * 2.0 * limit);
        if (onChange) onChange(dragSlot_, value);
        invalid();
    }

    const drumsmodel::UiState *state_;
    bool open_ = false;
    int dragSlot_ = -1;
    int pressed_ = 0;
};

} // namespace winui
} // namespace vst3
} // namespace oxo
