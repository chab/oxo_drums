//
//  OxoWinDrumsPads.h
//  The PADS panel of the Windows editor — the C++ twin of `DrumsPadsPanel` /
//  `DrumsPadCell` (Shared/DrumsRootView.swift): the PADS BAR (PAD PLAY MODE
//  and TRIGGER SAMPLE chips) over the 4 x 4 grid (pad 1 bottom-left), each cell lit when
//  selected / pressed, dimmed when empty, "missing file" when a sample FILE
//  is gone, an ACTIVITY line at the bottom while the pad sounds.
//
//  Press = `onPress(pad, velocity, silent)` (velocity from the press height,
//  Ctrl = select only) and the pad is drawn pressed until the release
//  (`onRelease`). Right-click = `onContextMenu(pad, cellRect)`. A press that
//  travels 3 pt = a PAD DRAG (`onBeginDrag(pad)`): the editor starts the
//  system drag of the pad's `.oxdpad` (see OxoDrumsEditorViewWin
//  `BeginPadDrag`) and routes its own frame's drops back here as a SWAP /
//  COPY — the panel only draws the source lifted and the target outlined
//  (`UiState.padDragSource` / `dropTargetPad`).
//

#pragma once

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>

#include "OxoWinDrumsLayout.h"
#include "OxoWinDrumsModel.h"
#include "OxoWinUi.h"
#include "vstgui/lib/cview.h"
#include "vstgui/lib/events.h"

namespace oxo {
namespace vst3 {
namespace winui {

class DrumsPadsPanel : public VSTGUI::CView {
public:
    explicit DrumsPadsPanel(const drumsmodel::UiState *state)
        : VSTGUI::CView(DL::kPads.rect()), state_(state) {}

    std::function<void(int pad, int velocity, bool silent)> onPress;
    std::function<void(int pad)> onRelease;
    std::function<void(int pad, const VSTGUI::CRect &cell)> onContextMenu;
    std::function<void(int pad)> onBeginDrag;
    std::function<void()> onToggleTrigger;
    std::function<void()> onTogglePlayMode;
    std::function<void()> onRenameKit;
    std::function<void(int pad)> onToggleSelect;
    std::function<void(std::uint16_t mask, bool finalize)> onSetSelection;
    std::function<void()> onClearSelection;

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        if (state_ == nullptr) return;
        const drumsmodel::Summary &summary = state_->summary;
        // ---- PADS BAR: the PAD PLAY MODE chip (the keyboard, lit like the
        // top bar's MIDI IN capture while CHROMATIC), then the TRIGGER SAMPLE
        // chip (the browser's speaker), lit while a pad press plays the pad.
        {
            const VSTGUI::CRect bar = DL::Pads::kBar.rect();
            {
                const VSTGUI::CRect chip = DL::Pads::kPlayModeChip.rect();
                const bool lit = state_->padPlayMode != 0;
                FillRound(context, chip, 2.0, lit ? T.buttonLitBg : T.seqButtonBg);
                DrawKeyboard(context, chip, lit ? T.buttonLitText : T.seqButtonText);
            }
            DrawBrowserChip(context, DL::Pads::kTriggerChip.rect(), state_->padTriggerOnPress, /*speaker*/ true, "");
            double badgeMaxX = DL::Pads::kTriggerChip.maxX();
            selectionBadgeRect_ = VSTGUI::CRect();
            const int selectedCount = state_->SelectedPadCount();
            if (selectedCount > 1) {
                const std::string badge = std::to_string(selectedCount) + " PADS";
                context->setFont(SystemBold(7.0));
                const double w = context->getStringWidth(badge.c_str()) + 10.0;
                const double left = DL::Pads::kTriggerChip.maxX() + DL::Pads::kBarChipGap;
                selectionBadgeRect_ = VSTGUI::CRect(left, DL::Pads::kTriggerChip.y,
                                                    left + w, DL::Pads::kTriggerChip.maxY());
                FillRound(context, selectionBadgeRect_, 2.0, Fade(T.seqSelection, 0.2));
                StrokeRound(context, selectionBadgeRect_, 2.0, Fade(T.seqSelection, 0.8), 1.0);
                DrawChipText(context, badge, selectionBadgeRect_, SystemBold(7.0), T.seqSelection, 0.8);
                badgeMaxX = selectionBadgeRect_.right;
            }
            // The KIT NAME, right-aligned: the waveform's sample name look
            // (8.6 semibold, wave_sample_name), click = rename.
            context->setFont(SystemSemibold(8.6));
            context->setFontColor(T.waveSampleName);
            const std::string kit = EllipsizedToWidth(context, summary.KitLabel(summary.selectedEngine),
                                                      std::max(bar.right - badgeMaxX - DL::Pads::kBarChipGap, 0.0));
            const double kitW = context->getStringWidth(kit.c_str());
            kitNameRect_ = VSTGUI::CRect(bar.right - kitW, bar.top, bar.right, bar.bottom);
            context->drawString(kit.c_str(), kitNameRect_, VSTGUI::kRightText);
        }
        // ---- Cells
        for (int pad = 0; pad < drumsmodel::kPadsPerEngine; ++pad) {
            const drumsmodel::PadInfo &info = summary.Pad(pad);
            const bool selected = summary.selectedPad == pad;
            const bool inSelection = state_->InMixerSelection(pad);
            const bool pressed = state_->pressedPad == pad;
            const bool dropTarget = state_->dropTargetPad == pad;
            const VSTGUI::CRect cell = DL::Pads::Cell(pad).rect();
            double alpha = (info.hasSample || info.missing || pressed || dropTarget || inSelection) ? 1.0 : 0.45;
            if (state_->padDragSource == pad) alpha *= 0.6;
            const VSTGUI::CColor fill = Fade(pressed ? T.accent : (selected ? T.padSelectedBg : T.padBg), alpha);
            const VSTGUI::CColor border = dropTarget ? Fade(T.accent, alpha)
                                                     : (inSelection ? T.seqSelection : Fade(T.padBorder, alpha));
            FillRound(context, cell, DL::Pads::kCornerRadius, fill);
            if (inSelection) FillRound(context, cell, DL::Pads::kCornerRadius, Fade(T.seqSelection, 0.14));
            StrokeRound(context, cell, DL::Pads::kCornerRadius, border, (dropTarget || inSelection) ? 1.5 : 1.0);
            const VSTGUI::CColor label = Fade(pressed ? T.accentText : (selected ? T.padSelectedLabel : T.padLabel), alpha);
            // Number (11 semibold) over the name (8 regular), the pair centred
            // in the cell minus 4 pt sides / the activity band; "missing file"
            // under the name in the mute colour.
            const VSTGUI::CRect text(cell.left + 4.0, cell.top + 2.0, cell.right - 4.0, cell.bottom - 12.0);
            const double numberH = 13.0, nameH = 10.0, missingH = 9.0;
            const double total = numberH + 3.0 + nameH + (info.missing ? 3.0 + missingH : 0.0);
            double y = text.top + (text.getHeight() - total) / 2.0;
            context->setFont(SystemSemibold(11.0));
            context->setFontColor(label);
            context->drawString(std::to_string(pad + 1).c_str(), VSTGUI::CRect(text.left, y, text.right, y + numberH),
                                VSTGUI::kCenterText);
            y += numberH + 3.0;
            context->setFontColor(Fade(label, 0.7));
            if (info.layerCount > 1) {
                // ROUND-ROBIN: the layer count as an exponent ("Snare³", 6
                // semibold, raised), never truncated away by a long name; the
                // pair centred.
                const std::string count = std::to_string(info.layerCount);
                context->setFont(SystemSemibold(6.0));
                const double countW = context->getStringWidth(count.c_str());
                context->setFont(SystemNormal(8.0));
                const std::string name = EllipsizedToWidth(context, info.name, std::max(text.getWidth() - countW - 0.5, 0.0));
                const double nameW = context->getStringWidth(name.c_str());
                const double left = text.left + (text.getWidth() - nameW - 0.5 - countW) / 2.0;
                context->drawString(name.c_str(), VSTGUI::CRect(left, y, left + nameW + 1.0, y + nameH), VSTGUI::kLeftText);
                context->setFont(SystemSemibold(6.0));
                const double countLeft = left + nameW + 0.5;
                context->drawString(count.c_str(), VSTGUI::CRect(countLeft, y - 1.5, countLeft + countW + 1.0, y + 6.5),
                                    VSTGUI::kLeftText);
            } else {
                context->setFont(SystemNormal(8.0));
                const std::string name = EllipsizedToWidth(context, info.name, text.getWidth());
                context->drawString(name.c_str(), VSTGUI::CRect(text.left, y, text.right, y + nameH), VSTGUI::kCenterText);
            }
            if (info.missing) {
                y += nameH + 3.0;
                context->setFont(SystemSemibold(7.0));
                context->setFontColor(Fade(T.muteActive, alpha));
                context->drawString("missing file", VSTGUI::CRect(text.left, y, text.right, y + missingH), VSTGUI::kCenterText);
            }
            // The ACTIVITY line, centred at the cell's bottom: `pad_activity`
            // while the pad sounds, `pad_activity_idle` otherwise.
            {
                const double cx = cell.left + cell.getWidth() / 2.0;
                const VSTGUI::CRect line(cx - DL::Pads::kActivityWidth / 2.0, cell.bottom - 12.0,
                                         cx + DL::Pads::kActivityWidth / 2.0, cell.bottom - 10.0);
                FillRound(context, line, 1.0, state_->IsSoundingPad(pad) ? T.padActivity : T.padActivityIdle);
            }
        }
        if (marqueeActive_) {
            const VSTGUI::CRect r = MarqueeRect();
            context->setFillColor(Fade(T.seqSelection, 0.14));
            context->drawRect(r, VSTGUI::kDrawFilled);
            context->setFrameColor(T.seqSelection);
            context->setLineWidth(1.0);
            context->drawRect(r, VSTGUI::kDrawStroked);
        }
    }

    // A bottom-bar chip (`DrumsBrowserChip`): a text label or the speaker
    // glyph, lit (accent) when `lit`. Shared with the Browser panel.
    static void DrawBrowserChip(VSTGUI::CDrawContext *context, const VSTGUI::CRect &chip, bool lit, bool speaker,
                                const std::string &label) {
        FillRound(context, chip, 2.0, lit ? T.accent : T.seqButtonBg);
        const VSTGUI::CColor fg = lit ? T.accentText : T.seqButtonText;
        if (speaker) {
            DrawSpeaker(context, chip, fg);
            return;
        }
        DrawChipText(context, label, chip, SystemBold(7.0), fg, 0.8);
    }

    // The MIDI IN capture keyboard, SMALL (`TopBarKeyboardIcon(small: true)`:
    // the speaker glyph's size), centred in `box`: 3 outlined white keys + 2
    // filled black keys, 10 x 8, 1 pt strokes, separators at x = 3 / 6.
    static void DrawKeyboard(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box, const VSTGUI::CColor &color) {
        const double w = 10.0, h = 8.0, line = 1.0, blackW = 2.0, blackH = 4.0;
        const VSTGUI::CPoint origin(std::round(box.left + (box.getWidth() - w) / 2.0),
                                    std::round(box.top + (box.getHeight() - h) / 2.0));
        VSTGUI::CRect inner(origin.x, origin.y, origin.x + w, origin.y + h);
        inner.inset(line / 2.0, line / 2.0);
        context->setFrameColor(color);
        context->setLineWidth(line);
        context->drawRect(inner, VSTGUI::kDrawStroked);
        context->setFillColor(color);
        for (double x : {3.0, 6.0}) {
            context->drawRect(VSTGUI::CRect(origin.x + x, origin.y + line, origin.x + x + line, origin.y + h - line), VSTGUI::kDrawFilled);
            const double bx = origin.x + x - (blackW - line) / 2.0;
            context->drawRect(VSTGUI::CRect(bx, origin.y + line, bx + blackW, origin.y + line + blackH), VSTGUI::kDrawFilled);
        }
    }

    // SF Symbol "speaker.wave.2.fill" at 8 pt, drawn by hand: a filled
    // speaker body + two arcs.
    static void DrawSpeaker(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box, const VSTGUI::CColor &color) {
        const VSTGUI::CPoint c = box.getCenter();
        const double s = 1.0;
        context->setFillColor(color);
        context->setFrameColor(color);
        context->setLineWidth(1.0);
        auto body = VSTGUI::owned(context->createGraphicsPath());
        if (body) {
            body->beginSubpath(VSTGUI::CPoint(c.x - 5.0 * s, c.y - 1.5 * s));
            body->addLine(VSTGUI::CPoint(c.x - 3.0 * s, c.y - 1.5 * s));
            body->addLine(VSTGUI::CPoint(c.x - 0.5 * s, c.y - 4.0 * s));
            body->addLine(VSTGUI::CPoint(c.x - 0.5 * s, c.y + 4.0 * s));
            body->addLine(VSTGUI::CPoint(c.x - 3.0 * s, c.y + 1.5 * s));
            body->addLine(VSTGUI::CPoint(c.x - 5.0 * s, c.y + 1.5 * s));
            body->closeSubpath();
            context->drawGraphicsPath(body, VSTGUI::CDrawContext::kPathFilled);
        }
        for (int i = 0; i < 2; ++i) {
            const double r = 2.2 * s + i * 1.8 * s;
            auto arc = VSTGUI::owned(context->createGraphicsPath());
            if (!arc) continue;
            arc->addArc(VSTGUI::CRect(c.x + 0.6 * s - r, c.y - r, c.x + 0.6 * s + r, c.y + r), -45.0, 45.0, true);
            context->drawGraphicsPath(arc, VSTGUI::CDrawContext::kPathStroked);
        }
    }

    // ---- Mouse ---------------------------------------------------------------

    void onMouseDownEvent(VSTGUI::MouseDownEvent &event) override {
        if (state_ == nullptr) return;
        const VSTGUI::CPoint where = event.mousePosition;
        if (DL::Pads::kBar.contains(where.x, where.y)) {
            if (where.x <= DL::Pads::kPlayModeChip.maxX() && event.buttonState.isLeft()) {
                if (onTogglePlayMode) onTogglePlayMode();
                event.consumed = true;
            } else if (where.x >= DL::Pads::kTriggerChip.x && where.x <= DL::Pads::kTriggerChip.maxX()
                       && event.buttonState.isLeft()) {
                if (onToggleTrigger) onToggleTrigger();
                event.consumed = true;
            } else if (!selectionBadgeRect_.isEmpty() && selectionBadgeRect_.pointInside(where)
                       && event.buttonState.isLeft()) {
                if (onClearSelection) onClearSelection();
                event.consumed = true;
            } else if (!kitNameRect_.isEmpty() && where.x >= kitNameRect_.left - 3.0 && event.buttonState.isLeft()) {
                if (onRenameKit) onRenameKit();
                event.consumed = true;
            }
            return;
        }
        const int pad = DL::Pads::PadAt(where.x, where.y);
        if (event.buttonState.isRight()) {
            if (pad < 0) return;
            event.consumed = true;
            if (onContextMenu) onContextMenu(pad, DL::Pads::Cell(pad).rect());
            return;
        }
        if (!event.buttonState.isLeft()) return;
        // Shift-click / Shift-drag: toggle pad in unified selection, or draw a
        // selection marquee across the 4x4 grid (starting on a pad OR in a gap).
        if (event.modifiers.has(VSTGUI::ModifierKey::Shift)) {
            event.consumed = true;
            shiftGesture_ = true;
            marqueeActive_ = false;
            pressStart_ = dragNow_ = where;
            pressBase_ = state_->mixerSelection;
            pressedPad_ = pad;
            dragging_ = false;
            return;
        }
        if (pad < 0) {
            if (state_->mixerSelection != 0 && onClearSelection) onClearSelection();
            return;
        }
        event.consumed = true;
        const Rc cell = DL::Pads::Cell(pad);
        pressedPad_ = pad;
        pressStart_ = where;
        dragging_ = false;
        shiftGesture_ = false;
        // Ctrl-click (the mac's Cmd-click) = select only.
        const bool silent = event.modifiers.has(VSTGUI::ModifierKey::Control);
        if (onPress) onPress(pad, drumsmodel::VelocityForPress(where.y - cell.y, cell.h), silent);
        invalid();
    }

    void onMouseMoveEvent(VSTGUI::MouseMoveEvent &event) override {
        const VSTGUI::CPoint where = event.mousePosition;
        if (shiftGesture_) {
            event.consumed = true;
            dragNow_ = where;
            if (!marqueeActive_ && std::max(std::abs(where.x - pressStart_.x), std::abs(where.y - pressStart_.y)) < kDragThreshold) return;
            marqueeActive_ = true;
            const VSTGUI::CRect rect = MarqueeRect();
            std::uint16_t touched = 0;
            for (int pad = 0; pad < drumsmodel::kPadsPerEngine; ++pad) {
                VSTGUI::CRect cell = DL::Pads::Cell(pad).rect();
                if (cell.rectOverlap(rect)) touched |= (std::uint16_t)(1u << pad);
            }
            if (onSetSelection) onSetSelection((std::uint16_t)(pressBase_ ^ touched), /*finalize*/ false);
            invalid();
            return;
        }
        if (pressedPad_ < 0 || dragging_) return;
        if (std::hypot(where.x - pressStart_.x, where.y - pressStart_.y) < kDragThreshold) return;
        // A PAD DRAG: the editor takes over (a system drag session); the
        // press is over for us — its note-off comes with the session's end.
        dragging_ = true;
        const int pad = pressedPad_;
        pressedPad_ = -1;
        event.consumed = true;
        if (onBeginDrag) onBeginDrag(pad);
        invalid();
    }

    void onMouseUpEvent(VSTGUI::MouseUpEvent &event) override {
        if (shiftGesture_) {
            event.consumed = true;
            const bool wasMarquee = marqueeActive_;
            const int pad = pressedPad_;
            shiftGesture_ = false;
            marqueeActive_ = false;
            pressedPad_ = -1;
            if (wasMarquee) {
                if (onSetSelection && state_ != nullptr) onSetSelection(state_->mixerSelection, /*finalize*/ true);
            } else if (pad >= 0) {
                if (onToggleSelect) onToggleSelect(pad);
            }
            invalid();
            return;
        }
        if (pressedPad_ < 0) return;
        const int pad = pressedPad_;
        pressedPad_ = -1;
        dragging_ = false;
        event.consumed = true;
        if (onRelease) onRelease(pad);
        invalid();
    }

    void onMouseCancelEvent(VSTGUI::MouseCancelEvent &event) override {
        if (shiftGesture_) {
            shiftGesture_ = false;
            marqueeActive_ = false;
            pressedPad_ = -1;
            event.consumed = true;
            invalid();
            return;
        }
        if (pressedPad_ >= 0 && onRelease) onRelease(pressedPad_);
        pressedPad_ = -1;
        dragging_ = false;
        event.consumed = true;
        invalid();
    }

private:
    static constexpr double kDragThreshold = 3.0;
    VSTGUI::CRect MarqueeRect() const {
        return VSTGUI::CRect(std::min(pressStart_.x, dragNow_.x), std::min(pressStart_.y, dragNow_.y),
                             std::max(pressStart_.x, dragNow_.x), std::max(pressStart_.y, dragNow_.y));
    }
    const drumsmodel::UiState *state_;
    int pressedPad_ = -1;
    VSTGUI::CPoint pressStart_;
    VSTGUI::CPoint dragNow_;
    bool dragging_ = false;
    bool shiftGesture_ = false;
    bool marqueeActive_ = false;
    std::uint16_t pressBase_ = 0;
    VSTGUI::CRect kitNameRect_;
    VSTGUI::CRect selectionBadgeRect_;
};

} // namespace winui
} // namespace vst3
} // namespace oxo
