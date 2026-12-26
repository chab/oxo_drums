#pragma once

// OxoWinSimpleUi.h — the Windows editor's Oxo Simple controls, transcribed from
// Shared/OxoSimpleRootView.swift + OxoWaveformDialog.swift (the SwiftUI
// editor stays THE design; mirror changes by hand). Everything here reads the
// active theme palette `winui::T` at draw time (OxoWinUi.h), so a theme change
// only needs a redraw for these views.
//
//   - WaveButton     the wave-row buttons (Edit / Clear / Load / < / >)
//                    and the shared flat-button chrome (WaveStripButtonStyle)
//   - GainField      the wave-row GAIN drag field (WaveformGainField, strip)
//   - DropdownField  the single-cycle picker trigger (WaveStripDropdownField)
//   - RecButton      press-and-hold / INPUT SYNC click capture (recordButton)
//   - PlayButton     the top-bar play triangle, hold = note at ROOT
//   - InlineWaveform the always-on waveform block (OxoInlineWaveform): trim
//                    markers, play points, X-FADE ramps, voice playheads,
//                    zoom / pan, the info line under it

#include "EngineCore/VoiceTuning.hpp"
#include "OxoWinUi.h"
#include "vstgui/lib/dragging.h"
#include "vstgui/lib/idatapackage.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace oxo {
namespace vst3 {
namespace winui {

// ---- Shared flat-button chrome (mac WaveStripButtonStyle) --------------------
//
// Fill + text from the theme (`button_bg` / `button_text`), the PRESSED look
// while the finger is down (`button_pressed_*`), the LIT look for a state that
// is on (`button_lit_*`: Rec while recording, the cycle field while locked).
// Radius = the theme's `button_radius`. No border.
inline void DrawFlatButtonChrome(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect,
                                 bool pressed, bool lit) {
    const VSTGUI::CColor fill = pressed ? T.buttonPressedBg : lit ? T.buttonLitBg : T.buttonBg;
    FillRound(context, rect, T.buttonRadius, fill);
}
inline VSTGUI::CColor FlatButtonTextColor(bool pressed, bool lit) {
    return pressed ? T.buttonPressedText : lit ? T.buttonLitText : T.buttonText;
}

// A click is down AND up in the same rect; the label dims to 0.35 and the
// button ignores the mouse while disabled (mac `.allowsHitTesting(!dimmed)`).
// The hit target runs 2pt past the chrome (the row gaps are 6pt).
class WaveButton : public VSTGUI::CControl {
public:
    WaveButton(const VSTGUI::CRect &size, VSTGUI::IControlListener *listener, std::int32_t tag,
               const std::string &label)
        : VSTGUI::CControl(size, listener, tag), label_(label) {
        VSTGUI::CRect hit = size;
        hit.inset(-2.0, -2.0);
        setMouseableArea(hit);
    }

    void setLabel(const std::string &label) {
        if (label_ == label) return;
        label_ = label;
        invalid();
    }
    void setEnabledButton(bool enabled) {
        if (enabled_ == enabled) return;
        enabled_ = enabled;
        if (!enabled) SetPressedState(this, pressed_, false);
        invalid();
    }
    // OXO DRUMS: the EQ button on the wave row is LIT (the buttons' lit pair)
    // while the EQ is ON.
    void setLit(bool lit) {
        if (lit_ == lit) return;
        lit_ = lit;
        invalid();
    }
    // Optional Alt-click action (EQ button: toggles EQ power ON/OFF, even while
    // plain click is disabled during multi-pad selection).
    std::function<void()> onAltClick;

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        const VSTGUI::CRect r = getViewSize();
        DrawFlatButtonChrome(context, r, pressed_, lit_);
        VSTGUI::CColor text = FlatButtonTextColor(pressed_, lit_);
        if (!enabled_) text = Fade(text, 0.35);
        DrawChipText(context, label_, r, SystemSemibold(10.0), text);
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        (void)where;
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        altDown_ = onAltClick != nullptr && buttons.isAltSet();
        if (!enabled_ && !altDown_) return VSTGUI::kMouseEventNotHandled;
        SetPressedState(this, pressed_, true);
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton) || (!enabled_ && !altDown_)) return VSTGUI::kMouseEventNotHandled;
        SetPressedState(this, pressed_, getMouseableArea().pointInside(where));
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where,
                                        const VSTGUI::CButtonState &buttons) override {
        const bool isAlt = altDown_ || (onAltClick != nullptr && buttons.isAltSet());
        const bool fires = pressed_ && (enabled_ || isAlt) && getMouseableArea().pointInside(where);
        altDown_ = false;
        SetPressedState(this, pressed_, false);
        if (fires) {
            if (isAlt && onAltClick) {
                onAltClick();
            } else if (enabled_) {
                value = 1.0f;
                valueChanged();
                value = 0.0f;
            }
        }
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseCancel() override {
        altDown_ = false;
        SetPressedState(this, pressed_, false);
        return VSTGUI::kMouseEventHandled;
    }

    CLASS_METHODS(WaveButton, VSTGUI::CControl)

private:
    std::string label_;
    bool enabled_ = true;
    bool pressed_ = false;
    bool lit_ = false;
    bool altDown_ = false;
};

// ---- GAIN drag field (mac WaveformGainField, stripStyle) ----------------------
//
// "+3 dB" + up/down chevrons on the flat-button chrome. A vertical drag steps
// the value (10pt per step), a double click resets it; the value is the
// control's own (-12...12) and is reported live while dragging.
class GainField : public VSTGUI::CControl {
public:
    GainField(const VSTGUI::CRect &size, VSTGUI::IControlListener *listener, std::int32_t tag)
        : VSTGUI::CControl(size, listener, tag) {
        setMin(-12.0f);
        setMax(12.0f);
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        const VSTGUI::CRect r = getViewSize();
        DrawFlatButtonChrome(context, r, false, false);
        const VSTGUI::CColor text = T.buttonText;
        char label[16];
        std::snprintf(label, sizeof(label), "%+d dB", (int)std::lround(getValue()));
        context->setFont(SystemSemibold(10.0));
        const double textW = context->getStringWidth(label);
        const double chevronW = 7.0;
        const double totalW = textW + 6.0 + chevronW;
        const double left = r.left + (r.getWidth() - totalW) / 2.0;
        DrawChipText(context, label, VSTGUI::CRect(left, r.top, left + textW, r.bottom),
                     SystemSemibold(10.0), text);
        DrawUpDownChevrons(context, VSTGUI::CRect(left + textW + 6.0, r.top, left + totalW, r.bottom),
                           Fade(text, 0.9));
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        dragStartY_ = where.y;
        dragStartValue_ = (int)std::lround(getValue());
        moved_ = false;
        const double now = SteadyNowMs();
        if (now - lastTapMs_ < 350.0) {
            lastTapMs_ = 0.0;
            if (auto *ml = dynamic_cast<IMultiPadControlListener *>(getListener());
                ml != nullptr && ml->controlDoubleClickReset(this, 0)) {
                return VSTGUI::kMouseEventHandled;
            }
            if (getValue() != 0.0f) {
                setValue(0.0f);
                valueChanged();
                invalid();
            }
            return VSTGUI::kMouseEventHandled;
        }
        lastTapMs_ = now;
        dragging_ = true;
        beginEdit();
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton) || !dragging_) return VSTGUI::kMouseEventNotHandled;
        const int delta = (int)std::lround((dragStartY_ - where.y) / kPixelsPerStep);
        const int target = std::clamp(dragStartValue_ + delta, -12, 12);
        if (delta != 0) moved_ = true;
        if (target != (int)std::lround(getValue())) {
            setValue((float)target);
            valueChanged();
            invalid();
        }
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &, const VSTGUI::CButtonState &) override {
        if (moved_) lastTapMs_ = 0.0; // a drag is not the first tap of a double click
        if (dragging_) { dragging_ = false; endEdit(); }
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseCancel() override {
        if (dragging_) { dragging_ = false; endEdit(); }
        return VSTGUI::kMouseEventHandled;
    }
    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (event.deltaY == 0.0) return;
        if (auto *ml = dynamic_cast<IMultiPadControlListener *>(getListener())) {
            const int span = (int)std::lround(getMax() - getMin());
            const int steps = WheelSteps(WheelNotches(event), span,
                                         event.modifiers.has(VSTGUI::ModifierKey::Shift), wheelRemainder_);
            event.consumed = true;
            if (steps == 0) return;
            if (ml->controlWheelNudge(this, steps)) return;
            const int current = (int)std::lround(getValue());
            const int next = std::clamp(current + steps, -12, 12);
            if (next != current) { setValue((float)next); invalid(); valueChanged(); }
            return;
        }
        ApplyWheelToValue(this, event, wheelRemainder_);
    }

    CLASS_METHODS(GainField, VSTGUI::CControl)

private:
    static constexpr double kPixelsPerStep = 10.0;
    static void DrawUpDownChevrons(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box,
                                   const VSTGUI::CColor &color) {
        auto path = VSTGUI::owned(context->createGraphicsPath());
        if (path == nullptr) return;
        const double cx = box.left + box.getWidth() / 2.0;
        const double cy = box.top + box.getHeight() / 2.0;
        const double w = 3.0, h = 2.0, gap = 1.5;
        path->beginSubpath(VSTGUI::CPoint(cx - w, cy - gap));
        path->addLine(VSTGUI::CPoint(cx, cy - gap - h));
        path->addLine(VSTGUI::CPoint(cx + w, cy - gap));
        path->beginSubpath(VSTGUI::CPoint(cx - w, cy + gap));
        path->addLine(VSTGUI::CPoint(cx, cy + gap + h));
        path->addLine(VSTGUI::CPoint(cx + w, cy + gap));
        context->setFrameColor(color);
        context->setLineWidth(1.2);
        context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
    }
    double dragStartY_ = 0.0;
    int dragStartValue_ = 0;
    bool moved_ = false;
    bool dragging_ = false;
    double lastTapMs_ = 0.0;
    double wheelRemainder_ = 0.0;
};

// ---- Dropdown trigger field (mac WaveStripDropdownField) ----------------------
//
// Lock icon (closed while lit) + text + chevron-down, lit while the single
// cycle option is not OFF. Fires on a click; the editor opens the dropdown.
class DropdownField : public VSTGUI::CControl {
public:
    DropdownField(const VSTGUI::CRect &size, VSTGUI::IControlListener *listener, std::int32_t tag)
        : VSTGUI::CControl(size, listener, tag) {
        VSTGUI::CRect hit = size;
        hit.inset(-2.0, -2.0);
        setMouseableArea(hit);
    }

    void setText(const std::string &text, bool lit) {
        if (text_ == text && lit_ == lit) return;
        text_ = text;
        lit_ = lit;
        invalid();
    }
    void setEnabledButton(bool enabled) {
        if (enabled_ == enabled) return;
        enabled_ = enabled;
        if (!enabled) SetPressedState(this, pressed_, false);
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        const VSTGUI::CRect r = getViewSize();
        DrawFlatButtonChrome(context, r, pressed_, lit_);
        VSTGUI::CColor text = FlatButtonTextColor(pressed_, lit_);
        if (!enabled_) text = Fade(text, 0.35);
        context->setFont(SystemSemibold(10.0));
        const double textW = context->getStringWidth(text_.c_str());
        const double lockW = 8.0, chevronW = 7.0;
        const double totalW = lockW + 6.0 + textW + 6.0 + chevronW;
        double x = r.left + (r.getWidth() - totalW) / 2.0;
        const double cy = r.top + r.getHeight() / 2.0;
        DrawLock(context, VSTGUI::CRect(x, cy - 5.0, x + lockW, cy + 5.0), lit_, text);
        x += lockW + 6.0;
        DrawChipText(context, text_, VSTGUI::CRect(x, r.top, x + textW, r.bottom), SystemSemibold(10.0),
                     text);
        x += textW + 6.0;
        auto path = VSTGUI::owned(context->createGraphicsPath());
        if (path != nullptr) {
            path->beginSubpath(VSTGUI::CPoint(x, cy - 1.5));
            path->addLine(VSTGUI::CPoint(x + chevronW / 2.0, cy + 2.0));
            path->addLine(VSTGUI::CPoint(x + chevronW, cy - 1.5));
            context->setFrameColor(Fade(text, 0.9));
            context->setLineWidth(1.4);
            context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
        }
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &, const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton) || !enabled_) return VSTGUI::kMouseEventNotHandled;
        SetPressedState(this, pressed_, true);
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton) || !enabled_) return VSTGUI::kMouseEventNotHandled;
        SetPressedState(this, pressed_, getMouseableArea().pointInside(where));
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where, const VSTGUI::CButtonState &) override {
        const bool fires = pressed_ && enabled_ && getMouseableArea().pointInside(where);
        SetPressedState(this, pressed_, false);
        if (fires) {
            value = 1.0f;
            valueChanged();
            value = 0.0f;
        }
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseCancel() override {
        SetPressedState(this, pressed_, false);
        return VSTGUI::kMouseEventHandled;
    }

    CLASS_METHODS(DropdownField, VSTGUI::CControl)

private:
    // SF Symbols lock.fill / lock.open, reduced: a body with a shackle that
    // swings open on the right when unlocked.
    static void DrawLock(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box, bool closed,
                         const VSTGUI::CColor &color) {
        const VSTGUI::CRect body(box.left, box.top + 4.5, box.right, box.bottom);
        FillRound(context, body, 1.2, color);
        auto path = VSTGUI::owned(context->createGraphicsPath());
        if (path == nullptr) return;
        const double cx = box.left + box.getWidth() / 2.0;
        const double radius = box.getWidth() / 2.0 - 1.5;
        if (closed) {
            path->addArc(VSTGUI::CRect(cx - radius, box.top, cx + radius, box.top + 2.0 * radius), 180.0,
                         360.0, true);
        } else {
            path->addArc(VSTGUI::CRect(cx - radius + 2.5, box.top, cx + radius + 2.5,
                                       box.top + 2.0 * radius),
                         180.0, 320.0, true);
        }
        context->setFrameColor(color);
        context->setLineWidth(1.3);
        context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
    }
    std::string text_;
    bool lit_ = false;
    bool pressed_ = false;
    bool enabled_ = true;
};

// ---- Rec button (mac OxoRecGroup.recordButton) --------------------------------
//
// Dot + "Rec" on the flat-button chrome; the whole chip turns lit while a take
// runs. The control reports 1 on press and 0 on release like a momentary pad
// (INPUT ON: the hold IS the take); `onClick` fires on a release INSIDE the
// chip (INPUT SYNC: the click arms). Under SYNC the editor feeds the kernel's
// state through `setSync`: armed to start = lit sweeping in from the left over
// the grid step, armed to stop = grey sweeping in over the remaining take.
class RecButton : public VSTGUI::CControl {
public:
    RecButton(const VSTGUI::CRect &size, VSTGUI::IControlListener *listener, std::int32_t tag)
        : VSTGUI::CControl(size, listener, tag) {}

    std::function<void()> onClick;

    void setEnabledButton(bool enabled) {
        if (enabled_ == enabled) return;
        enabled_ = enabled;
        invalid();
    }
    // `litFraction` 0...1 of the width painted lit; `fromRight` anchors the
    // lit part on the right (armed to stop); `dotLit` = the dot + text colour.
    void setLook(double litFraction, bool fromRight, bool dotLit) {
        const double fraction = std::clamp(litFraction, 0.0, 1.0);
        if (std::abs(fraction - litFraction_) < 0.002 && fromRight == fromRight_ && dotLit == dotLit_) {
            return;
        }
        litFraction_ = fraction;
        fromRight_ = fromRight;
        dotLit_ = dotLit;
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        const VSTGUI::CRect r = getViewSize();
        if (!enabled_) context->setGlobalAlpha(0.38f);
        // Base then the lit sweep, both clipped to the rounded chip.
        auto clipPath = VSTGUI::owned(context->createRoundRectGraphicsPath(r, T.buttonRadius));
        VSTGUI::CRect previousClip;
        context->getClipRect(previousClip);
        FillRound(context, r, T.buttonRadius, T.buttonBg);
        if (litFraction_ > 0.0) {
            VSTGUI::CRect lit = r;
            const double width = r.getWidth() * litFraction_;
            if (fromRight_) lit.left = r.right - width; else lit.right = r.left + width;
            // A rounded fill clipped by the chip's own shape.
            lit.bound(r);
            VSTGUI::CRect clip = r;
            clip.bound(previousClip);
            context->setClipRect(clip);
            if (litFraction_ >= 0.999) {
                FillRound(context, r, T.buttonRadius, T.buttonLitBg);
            } else {
                context->setFillColor(T.buttonLitBg);
                context->drawRect(lit, VSTGUI::kDrawFilled);
            }
            context->setClipRect(previousClip);
        }
        (void)clipPath;
        const VSTGUI::CColor text = dotLit_ ? T.buttonLitText : T.buttonText;
        context->setFont(SystemSemibold(10.0));
        const double textW = context->getStringWidth("Rec");
        const double totalW = 9.0 + 8.0 + textW;
        const double left = r.left + (r.getWidth() - totalW) / 2.0;
        const double cy = r.top + r.getHeight() / 2.0;
        context->setFillColor(dotLit_ ? T.buttonLitText : T.recDot);
        context->drawEllipse(VSTGUI::CRect(left, cy - 4.5, left + 9.0, cy + 4.5), VSTGUI::kDrawFilled);
        DrawChipText(context, "Rec", VSTGUI::CRect(left + 17.0, r.top, left + totalW, r.bottom),
                     SystemSemibold(10.0), text);
        if (!enabled_) context->setGlobalAlpha(1.0f);
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &, const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton) || !enabled_) return VSTGUI::kMouseEventNotHandled;
        held_ = true;
        value = 1.0f;
        valueChanged();
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where, const VSTGUI::CButtonState &) override {
        if (!held_) return VSTGUI::kMouseEventHandled;
        held_ = false;
        value = 0.0f;
        valueChanged();
        if (getViewSize().pointInside(where) && onClick) onClick();
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseCancel() override {
        if (held_) {
            held_ = false;
            value = 0.0f;
            valueChanged();
        }
        return VSTGUI::kMouseEventHandled;
    }

    CLASS_METHODS(RecButton, VSTGUI::CControl)

private:
    bool enabled_ = true;
    bool held_ = false;
    double litFraction_ = 0.0;
    bool fromRight_ = false;
    bool dotLit_ = false;
};

// ---- Recording badge (mac OxoWaveStrip.recordingBadge + RecordingPie) ---------
//
// Translucent lit-button pill centred over the waveform while a take is being
// written: plain "Recording..." under INPUT ON / CHROME / RESAMPLE, and with an
// Ableton clip-style bar progress pie (one clockwise turn from 12 o'clock per
// host bar) under INPUT SYNC / RESAMPLE SYNC when host time is valid.
class RecordingBadge : public VSTGUI::CView {
public:
    explicit RecordingBadge(const VSTGUI::CRect &size) : VSTGUI::CView(size) {
        setMouseEnabled(false);
        setVisible(false);
    }

    void setState(bool visible, double barPhase) {
        const double nextPhase = barPhase < 0.0 ? -1.0 : std::clamp(barPhase, 0.0, 1.0);
        const bool wasVisible = isVisible();
        const bool phaseChanged = (nextPhase < 0.0) != (barPhase_ < 0.0) ||
                                  (nextPhase >= 0.0 && std::abs(nextPhase - barPhase_) >= 0.002);
        barPhase_ = nextPhase;
        if (visible != wasVisible) {
            setVisible(visible);
        } else if (visible && phaseChanged) {
            invalid();
        }
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        const VSTGUI::CRect r = getViewSize();
        FillRound(context, r, 10.0, Fade(T.buttonLitBg, 0.9));

        constexpr double kPieSize = 26.0;
        constexpr double kSpacing = 14.0;
        constexpr double kKerning = 1.4;
        const VSTGUI::CColor text = T.buttonLitText;
        auto font = SystemSemibold(22.0);
        context->setFont(font);
        context->setFontColor(text);

        if (barPhase_ >= 0.0) {
            const double textW = SpacedStringWidth(context, "Recording...", kKerning);
            const double totalW = kPieSize + kSpacing + textW;
            const double left = r.left + (r.getWidth() - totalW) / 2.0;
            const double cy = r.top + r.getHeight() / 2.0;
            const VSTGUI::CRect pieBox(left, cy - kPieSize / 2.0, left + kPieSize, cy + kPieSize / 2.0);

            VSTGUI::CRect ring = pieBox;
            ring.inset(0.75, 0.75);
            context->setFrameColor(text);
            context->setLineWidth(1.5);
            context->drawEllipse(ring, VSTGUI::kDrawStroked);

            VSTGUI::CRect disc = pieBox;
            disc.inset(3.0, 3.0);
            context->setFillColor(text);
            if (barPhase_ >= 0.999) {
                context->drawEllipse(disc, VSTGUI::kDrawFilled);
            } else if (barPhase_ > 0.0) {
                if (auto path = VSTGUI::owned(context->createGraphicsPath())) {
                    path->beginSubpath(disc.getCenter());
                    path->addArc(disc, -90.0, -90.0 + 360.0 * barPhase_, true);
                    path->closeSubpath();
                    context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathFilled);
                }
            }

            DrawSpacedString(context, "Recording...",
                             VSTGUI::CRect(left + kPieSize + kSpacing, r.top, left + totalW, r.bottom),
                             kKerning);
        } else {
            DrawSpacedString(context, "Recording...", r, kKerning);
        }
        setDirty(false);
    }

    CLASS_METHODS(RecordingBadge, VSTGUI::CView)

private:
    double barPhase_ = -1.0;
};

// ---- Top-bar play button (mac TopBarPlayButton) --------------------------------
//
// A 12pt triangle centred in its slot, `topbar_play` at 0.3 (0.12 with no
// sample, 0.8 while held). Hold = 1, release = 0 (note on / off at ROOT).
class PlayButton : public VSTGUI::CControl {
public:
    PlayButton(const VSTGUI::CRect &size, VSTGUI::IControlListener *listener, std::int32_t tag,
               double glyphSize)
        : VSTGUI::CControl(size, listener, tag), glyphSize_(glyphSize) {}

    void setHasSample(bool hasSample) {
        if (hasSample_ == hasSample) return;
        hasSample_ = hasSample;
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        const VSTGUI::CRect r = getViewSize();
        const double opacity = held_ ? 0.8 : (hasSample_ ? 0.3 : 0.12);
        const double cx = r.left + r.getWidth() / 2.0;
        const double cy = r.top + r.getHeight() / 2.0;
        const double h = glyphSize_ / 2.0;
        auto path = VSTGUI::owned(context->createGraphicsPath());
        if (path != nullptr) {
            path->beginSubpath(VSTGUI::CPoint(cx - h * 0.8, cy - h));
            path->addLine(VSTGUI::CPoint(cx + h, cy));
            path->addLine(VSTGUI::CPoint(cx - h * 0.8, cy + h));
            path->closeSubpath();
            context->setFillColor(Fade(T.topbarPlay, opacity));
            context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathFilled);
        }
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &, const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        held_ = true;
        value = 1.0f;
        valueChanged();
        invalid();
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &, const VSTGUI::CButtonState &) override {
        release();
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseCancel() override {
        release();
        return VSTGUI::kMouseEventHandled;
    }

    CLASS_METHODS(PlayButton, VSTGUI::CControl)

private:
    void release() {
        if (!held_) return;
        held_ = false;
        value = 0.0f;
        valueChanged();
        invalid();
    }
    double glyphSize_;
    bool hasSample_ = false;
    bool held_ = false;
};

// ---- Inline waveform (mac OxoInlineWaveform / OxoWaveformDialog inline) -------
//
// Layout, top to bottom: an 18pt marker GUTTER (the trim arrows live there),
// the WAVE (one lane, or left over right for a stereo file, each centred on
// its half), then the INFO LINE (file name left — a click renames — and the
// start / end / length / total / samplerate / size fields right).
//
// Colours: outside the trim `wave_bg` / `wave_fg`, inside `*_selected`; the
// trim markers `wave_trim` (`wave_voice_playhead` while dragged); the S / E /
// L play-point lines and the X-FADE ramps `wave_play_points`; the voice
// playheads `wave_voice_playhead`. The theme's default paints exactly the mac.
//
// Gestures: drag a marker arrow in the gutter (grab zone 44pt, wider than the
// drawn 18; the grab offset is kept so the marker does not jump); in the wave
// a vertical drag zooms around the press (64pt per doubling, 10pt dead zone),
// a horizontal drag pans, the wheel zooms around the pointer, a double click
// resets the zoom. Zoom is capped at 16 visible samples.
// mac WaveformSamplesView: min/max columns when a pixel still aggregates
// samples, an interpolated line plus sample dots once they spread out. Shared
// by the inline block and the audio editor's lanes. `viewportStart` /
// `viewportLength` in samples, `gain` linear.
inline constexpr double kWaveSampleLineCrossoverSpacing = 0.5;
inline constexpr double kWaveSamplePointRampSpacing = 1.5;
inline void DrawWaveformSamples(VSTGUI::CDrawContext *context, const VSTGUI::CRect &body,
                                double viewportStart, double viewportLength,
                                const std::vector<float> &samples, const VSTGUI::CColor &color,
                                double gain = 1.0) {
    if (samples.empty()) return;
    // Min/max columns are one DEVICE pixel wide (mac: displayScale x the
    // screen-sized canvas): the hairline is one pixel in design units
    // under the frame zoom, so the columns follow the plugin size.
    const double pixel = std::max(context->getHairlineSize(), 1e-3);
    const double pixelScale = 1.0 / pixel;
    const int width = std::max((int)std::floor(body.getWidth() * pixelScale), 1);
    const int total = (int)samples.size();
    const double startSample = viewportStart;
    const double endSample = viewportStart + viewportLength;
    const int clampedStart = std::max(0, std::min(total - 1, (int)std::floor(startSample)));
    const int clampedEnd = std::max(clampedStart + 1, std::min(total, (int)std::ceil(endSample)));
    const int visibleCount = clampedEnd - clampedStart;
    if (visibleCount <= 0) return;
    const double half = body.getHeight() * 0.5;
    const double middle = body.top + half;
    const double span = std::max(endSample - startSample, 1.0);
    // Design points per sample; the crossover is judged in SCREEN points
    // (mac: the canvas is laid out at screen size) so the raw / line /
    // dots bands sit at the same on-screen density at every plugin size.
    const double scale = body.getWidth() / span;
    const double zoom = std::max(context->getCurrentTransform().m11, 1e-3);
    const double screenScale = scale * zoom;

    auto path = VSTGUI::owned(context->createGraphicsPath());
    if (path == nullptr) return;
    if (screenScale >= kWaveSampleLineCrossoverSpacing) {
        const int first = std::max(0, clampedStart - 1);
        const int last = std::min(total - 1, clampedEnd);
        std::vector<VSTGUI::CPoint> points;
        points.reserve((std::size_t)(last - first + 1));
        for (int index = first; index <= last; ++index) {
            const double value = std::clamp((double)samples[(std::size_t)index] * gain, -1.0, 1.0);
            const VSTGUI::CPoint point(body.left + ((double)index - startSample) * scale,
                                       middle - value * half);
            points.push_back(point);
            if (points.size() == 1) path->beginSubpath(point); else path->addLine(point);
        }
        // The line keeps the columns' full colour right after the
        // crossover and dims as the measured sample points take over.
        const double ramp = std::clamp((screenScale - kWaveSampleLineCrossoverSpacing) / kWaveSamplePointRampSpacing, 0.0, 1.0);
        context->setFrameColor(Fade(color, 1.0 - 0.6 * ramp));
        context->setLineWidth(1.0 / zoom);
        context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
        if (ramp > 0.0) {
            const double side = (1.0 + 0.5 * ramp) / zoom;
            context->setFillColor(Fade(color, ramp));
            for (const VSTGUI::CPoint &point : points) {
                context->drawRect(VSTGUI::CRect(point.x - side * 0.5, point.y - side * 0.5,
                                                point.x + side * 0.5, point.y + side * 0.5),
                                  VSTGUI::kDrawFilled);
            }
        }
        return;
    }
    double previousMin = 0.0, previousMax = 0.0;
    for (int x = 0; x < width; ++x) {
        const double t0 = (double)x / (double)width;
        const double t1 = (double)(x + 1) / (double)width;
        const int s0 = clampedStart + (int)std::floor((double)visibleCount * t0);
        const int s1 = std::min(clampedEnd, std::max(s0 + 1, clampedStart + (int)std::floor((double)visibleCount * t1)));
        double minValue = 1.0, maxValue = -1.0;
        for (int index = s0; index < s1; ++index) {
            const double value = std::clamp((double)samples[(std::size_t)index] * gain, -1.0, 1.0);
            minValue = std::min(minValue, value);
            maxValue = std::max(maxValue, value);
        }
        // One DISCONNECTED vertical per column, like the mac: chaining
        // them into a single path drew a shelf at each column's min and
        // a diagonal up to the next max — ribbons on slopes, combs on
        // flats that are not in the audio. Each column is instead
        // stretched to overlap its neighbour's range so fast material
        // never tears into specks.
        // A flat column (min == max) still gets a 1px dash: a butt-capped
        // zero-length stroke paints nothing.
        double drawMin = minValue, drawMax = maxValue;
        if (x > 0) {
            drawMin = std::min(drawMin, previousMax);
            drawMax = std::max(drawMax, previousMin);
        }
        previousMin = minValue;
        previousMax = maxValue;
        const double xPos = body.left + ((double)x + 0.5) * pixel;
        const double top = middle - drawMax * half;
        const double bottom = std::max(middle - drawMin * half, top + pixel);
        path->beginSubpath(VSTGUI::CPoint(xPos, top));
        path->addLine(VSTGUI::CPoint(xPos, bottom));
    }
    context->setFrameColor(color);
    context->setLineWidth(pixel);
    context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
}

class InlineWaveform : public VSTGUI::CView {
public:
    static constexpr double kGutter = 18.0;
    static constexpr double kInfoHeight = 15.0; // 3 top padding + one 8.6pt line

    explicit InlineWaveform(const VSTGUI::CRect &size, double waveAreaHeight)
        : VSTGUI::CView(size), areaHeight_(waveAreaHeight) {}

    std::function<void(bool isStart)> onTrimGestureBegin;
    std::function<void()> onTrimGestureEnd;
    std::function<void(int sample)> onSetStart;
    std::function<void(int sample)> onSetEnd;
    std::function<void()> onRename;
    // A file dropped on the block (Explorer, a DAW's audio region): the path.
    // `acceptsDrop` gates the whole gesture (mac `acceptsSampleDrop`).
    // SEVERAL files go to `onDropFiles` — the round-robin set
    // (mac `loadDroppedSampleFiles`); `onDropFile` takes the plain single one.
    std::function<bool()> acceptsDrop;
    std::function<void(const std::string &path)> onDropFile;
    std::function<void(const std::vector<std::string> &paths)> onDropFiles;
    // ROUND-ROBIN layer controls on the info line (mac `layerControls`):
    // the `n/N` chip opens the layer menu (its rect in FRAME coordinates),
    // `+` adds a layer, `-` removes the visible one.
    std::function<void(const VSTGUI::CRect &chipRect)> onLayerMenu;
    std::function<void()> onAddLayer;
    std::function<void()> onRemoveLayer;

    // The visible layer / the set's size / the cap: nothing shows on a
    // single-sample slot but the `+`, nothing at all on an empty one.
    void setLayers(int visible, int count, int maxCount) {
        if (layerVisible_ == visible && layerCount_ == count && layerMax_ == maxCount) return;
        layerVisible_ = visible;
        layerCount_ = count;
        layerMax_ = maxCount;
        invalid();
    }
    void setLayerChipsDisabled(bool disabled) {
        if (layerChipsDisabled_ == disabled) return;
        layerChipsDisabled_ = disabled;
        invalid();
    }

    // Mono: `left` only; stereo: both lanes.
    void setSamples(std::vector<float> left, std::vector<float> right, int sampleRate) {
        left_ = std::move(left);
        right_ = std::move(right);
        sampleRate_ = sampleRate;
        ResetView();
        invalid();
    }
    // FRAMES: the trim markers and the file length.
    void setBounds(int totalLength, int start, int end) {
        if (totalLength_ == totalLength && start_ == start && end_ == end) return;
        const bool lengthChanged = totalLength_ != totalLength;
        totalLength_ = totalLength;
        start_ = start;
        end_ = end;
        if (lengthChanged) ResetView();
        invalid();
    }
    void setGainDb(int db) {
        if (gainDb_ == db) return;
        gainDb_ = db;
        invalid();
    }
    // Absolute FRAME positions of the three play points (mirroring the
    // engine's TranslatePosition); `show` false = no file.
    void setPlayPoints(bool show, double start, double end, double loop) {
        if (showPlayPoints_ == show && playStart_ == start && playEnd_ == end && playLoop_ == loop) return;
        showPlayPoints_ = show;
        playStart_ = start;
        playEnd_ = end;
        playLoop_ = loop;
        invalid();
    }
    // X-FADE ramps: how much of the fade each side of the seam can feed
    // (frames), 0 = no ramp on that side. `loopMin` / `loopMax` = the seam.
    void setCrossfade(double before, double after, double loopMin, double loopMax) {
        if (xfBefore_ == before && xfAfter_ == after && xfLoopMin_ == loopMin && xfLoopMax_ == loopMax) return;
        xfBefore_ = before;
        xfAfter_ = after;
        xfLoopMin_ = loopMin;
        xfLoopMax_ = loopMax;
        invalid();
    }
    // Voice read positions in frames (the 30 Hz poll); empty = silent.
    void setVoicePlayheads(std::vector<double> positions) {
        if (positions == voicePlayheads_) return;
        voicePlayheads_ = std::move(positions);
        invalid();
    }
    // Drag & drop target (mac `isWaveformDropTargeted`): the wave area takes
    // a single file path; the outline shows while a drag hovers.
    VSTGUI::SharedPointer<VSTGUI::IDropTarget> getDropTarget() override {
        struct Target : public VSTGUI::IDropTarget, public VSTGUI::NonAtomicReferenceCounted {
            explicit Target(InlineWaveform *owner) : owner_(owner) {}
            static std::string FirstFilePath(VSTGUI::IDataPackage *drag) {
                if (drag == nullptr) return {};
                for (std::uint32_t i = 0; i < drag->getCount(); ++i) {
                    if (drag->getDataType(i) != VSTGUI::IDataPackage::kFilePath) continue;
                    const void *buffer = nullptr;
                    VSTGUI::IDataPackage::Type type;
                    const std::uint32_t size = drag->getData(i, buffer, type);
                    if (buffer == nullptr || size == 0) continue;
                    return std::string(static_cast<const char *>(buffer), size);
                }
                return {};
            }
            static std::vector<std::string> FilePaths(VSTGUI::IDataPackage *drag) {
                std::vector<std::string> paths;
                if (drag == nullptr) return paths;
                for (std::uint32_t i = 0; i < drag->getCount(); ++i) {
                    if (drag->getDataType(i) != VSTGUI::IDataPackage::kFilePath) continue;
                    const void *buffer = nullptr;
                    VSTGUI::IDataPackage::Type type;
                    const std::uint32_t size = drag->getData(i, buffer, type);
                    if (buffer == nullptr || size == 0) continue;
                    paths.emplace_back(static_cast<const char *>(buffer), size);
                }
                return paths;
            }
            bool Accepts(const VSTGUI::DragEventData &data) const {
                if (owner_->acceptsDrop && !owner_->acceptsDrop()) return false;
                return !FirstFilePath(data.drag).empty();
            }
            VSTGUI::DragOperation onDragEnter(VSTGUI::DragEventData data) override {
                const bool accepts = Accepts(data);
                owner_->setDropTargeted(accepts);
                return accepts ? VSTGUI::DragOperation::Copy : VSTGUI::DragOperation::None;
            }
            VSTGUI::DragOperation onDragMove(VSTGUI::DragEventData data) override {
                return Accepts(data) ? VSTGUI::DragOperation::Copy : VSTGUI::DragOperation::None;
            }
            void onDragLeave(VSTGUI::DragEventData) override { owner_->setDropTargeted(false); }
            bool onDrop(VSTGUI::DragEventData data) override {
                owner_->setDropTargeted(false);
                if (!Accepts(data)) return false;
                // Several files: the round-robin set; one file: the single-file import.
                const std::vector<std::string> paths = FilePaths(data.drag);
                if (paths.size() > 1 && owner_->onDropFiles) {
                    owner_->onDropFiles(paths);
                } else if (owner_->onDropFile) {
                    owner_->onDropFile(FirstFilePath(data.drag));
                }
                return true;
            }
            InlineWaveform *owner_;
        };
        return VSTGUI::makeOwned<Target>(this);
    }
    void setDropTargeted(bool targeted) {
        if (dropTargeted_ == targeted) return;
        dropTargeted_ = targeted;
        invalid();
    }

    void setInfo(const std::string &fileName, std::size_t sizeBytes) {
        if (fileName_ == fileName && sizeBytes_ == sizeBytes) return;
        fileName_ = fileName;
        sizeBytes_ = sizeBytes;
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        const VSTGUI::CRect r = getViewSize();
        const VSTGUI::CRect area(r.left, r.top, r.right, r.top + areaHeight_);
        VSTGUI::CRect body = area;
        body.top += kGutter;

        VSTGUI::CRect previousClip;
        context->getClipRect(previousClip);
        struct ClipGuard {
            VSTGUI::CDrawContext *context;
            VSTGUI::CRect previous;
            ~ClipGuard() { context->setClipRect(previous); }
        } clipGuard{context, previousClip};
        VSTGUI::CRect clip = area;
        clip.bound(previousClip);
        context->setClipRect(clip);

        const Viewport viewport = ViewportNow();
        const double startX = SampleToX(area, viewport, (double)start_);
        const double endX = SampleToX(area, viewport, (double)end_);
        const double clampedStartX = std::clamp(startX, area.left, area.right);
        const double clampedEndX = std::clamp(endX, area.left, area.right);
        const VSTGUI::CRect selected(clampedStartX, body.top, std::max(clampedEndX, clampedStartX), body.bottom);

        // Backgrounds: the whole body, then the selected span.
        context->setFillColor(T.waveBg);
        context->drawRect(body, VSTGUI::kDrawFilled);
        if (selected.getWidth() > 0.0) {
            context->setFillColor(T.waveBgSelected);
            context->drawRect(selected, VSTGUI::kDrawFilled);
        }
        // Lanes, twice: the unselected colour everywhere, the selected colour
        // clipped to the trim span.
        {
            VSTGUI::CRect samplesClip = body;
            samplesClip.bound(clip);
            context->setClipRect(samplesClip);
            DrawLanes(context, body, viewport, T.waveFg);
            if (selected.getWidth() > 0.0) {
                VSTGUI::CRect selectedClip = selected;
                selectedClip.bound(samplesClip);
                context->setClipRect(selectedClip);
                DrawLanes(context, body, viewport, T.waveFgSelected);
            }
            context->setClipRect(clip);
        }
        // Centre line
        context->setFrameColor(T.waveCenterLine);
        context->setLineWidth(1.0);
        const double middle = body.top + body.getHeight() * 0.5;
        context->drawLine(VSTGUI::CPoint(body.left, middle), VSTGUI::CPoint(body.right, middle));

        if (totalLength_ > 0) {
            // Voice playheads (1pt, floored like the mac's CALayer bars).
            context->setFillColor(T.waveVoicePlayhead);
            for (double position : voicePlayheads_) {
                const double x = SampleToX(area, viewport, position);
                if (x < area.left || x > area.right) continue;
                const double px = std::floor(std::clamp(x, area.left, area.right - 1.0));
                context->drawRect(VSTGUI::CRect(px, body.top, px + 1.0, body.bottom), VSTGUI::kDrawFilled);
            }
            if (showPlayPoints_) {
                DrawPlayPoint(context, area, viewport, "S", playStart_, false);
                DrawPlayPoint(context, area, viewport, "E", playEnd_, false);
                DrawPlayPoint(context, area, viewport, "L", playLoop_, true);
                if (xfBefore_ > 0.0) DrawRamp(context, area, viewport, xfLoopMin_ - xfBefore_, xfLoopMin_);
                if (xfAfter_ > 0.0) DrawRamp(context, area, viewport, xfLoopMax_ + xfAfter_, xfLoopMax_);
            }
            const bool startVisible = startX >= area.left && startX <= area.right;
            const bool endVisible = endX >= area.left && endX <= area.right;
            DrawMarker(context, area, startX, true, drag_ == Drag::kStart, startVisible);
            DrawMarker(context, area, endX, false, drag_ == Drag::kEnd, endVisible);
            // Ghosts: a marker scrolled out of the viewport keeps a grabbable
            // stub parked in its corner (mac ghostMarker, opacity 0.28).
            if (!startVisible) DrawHandle(context, area.left, area.top + 1.0, true, Fade(T.waveTrim, 0.28));
            if (!endVisible) {
                DrawHandle(context, area.right - kHandleWidth, area.top + 1.0, false, Fade(T.waveTrim, 0.28));
            }
        }
        if (dropTargeted_) {
            // mac: `button_lit_bg` 2pt outline + a 0.15 wash over the wave area.
            context->setFillColor(Fade(T.buttonLitBg, 0.15));
            context->drawRect(area, VSTGUI::kDrawFilled);
            StrokeRound(context, area, 2.0, T.buttonLitBg, 2.0);
        }
        context->setClipRect(previousClip);
        DrawInfoLine(context, VSTGUI::CRect(r.left, area.bottom, r.right, r.bottom));
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        const VSTGUI::CRect r = getViewSize();
        const VSTGUI::CRect area(r.left, r.top, r.right, r.top + areaHeight_);
        // Info line: the file name renames; the layer chips (3 pt of slack
        // around each, like the mac's contentShape inset) act on the set.
        if (where.y >= area.bottom) {
            if (layerChipsDisabled_) return VSTGUI::kMouseEventHandled;
            const auto hit = [&](const VSTGUI::CRect &chip) {
                if (chip.isEmpty()) return false;
                VSTGUI::CRect zone = chip;
                zone.extend(3.0, 3.0);
                return zone.pointInside(where);
            };
            if (hit(layerChipRect_)) {
                if (onLayerMenu) onLayerMenu(layerChipRect_);
            } else if (hit(layerAddRect_)) {
                if (onAddLayer) onAddLayer();
            } else if (hit(layerRemoveRect_)) {
                if (onRemoveLayer) onRemoveLayer();
            } else if (!fileName_.empty() && where.x <= r.left + nameWidth_ + 3.0 && onRename) {
                onRename();
            }
            return VSTGUI::kMouseEventHandled;
        }
        if (totalLength_ <= 0) return VSTGUI::kMouseEventHandled;
        const Viewport viewport = ViewportNow();
        if (where.y < area.top + kGutter) {
            const int marker = MarkerAt(area, viewport, where.x);
            if (marker != 0) {
                drag_ = marker == 1 ? Drag::kStart : Drag::kEnd;
                const double markerX = SampleToX(area, viewport, (double)(marker == 1 ? start_ : end_));
                grabOffsetX_ = std::clamp(markerX, area.left, area.right) - where.x;
                if (onTrimGestureBegin) onTrimGestureBegin(marker == 1);
                invalid();
                return VSTGUI::kMouseEventHandled;
            }
        }
        // Wave body: double click resets the zoom, else a view drag begins.
        const double now = SteadyNowMs();
        if (now - lastTapMs_ < 350.0 && std::abs(where.x - lastTapX_) < 6.0) {
            lastTapMs_ = 0.0;
            zoom_ = 1.0;
            centerSample_ = std::max((double)totalLength_, 0.0) * 0.5;
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        lastTapMs_ = now;
        lastTapX_ = where.x;
        drag_ = Drag::kView;
        dragStart_ = where;
        dragStartZoom_ = zoom_;
        dragAnchorSample_ = viewport.start + NormalizedX(area, where.x) * viewport.length;
        dragMode_ = DragMode::kUndecided;
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton) || drag_ == Drag::kNone) return VSTGUI::kMouseEventNotHandled;
        const VSTGUI::CRect r = getViewSize();
        const VSTGUI::CRect area(r.left, r.top, r.right, r.top + areaHeight_);
        const Viewport viewport = ViewportNow();
        if (drag_ == Drag::kStart || drag_ == Drag::kEnd) {
            ApplyMarkerDrag(area, viewport, where.x + grabOffsetX_);
            return VSTGUI::kMouseEventHandled;
        }
        ApplyViewDrag(area, where);
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &, const VSTGUI::CButtonState &) override {
        if (drag_ != Drag::kNone) {
            const bool wasTrim = drag_ == Drag::kStart || drag_ == Drag::kEnd;
            if (drag_ == Drag::kView && dragMode_ != DragMode::kUndecided) lastTapMs_ = 0.0;
            drag_ = Drag::kNone;
            if (wasTrim && onTrimGestureEnd) onTrimGestureEnd();
            invalid();
        }
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseCancel() override {
        const bool wasTrim = drag_ == Drag::kStart || drag_ == Drag::kEnd;
        drag_ = Drag::kNone;
        if (wasTrim && onTrimGestureEnd) onTrimGestureEnd();
        invalid();
        return VSTGUI::kMouseEventHandled;
    }
    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (totalLength_ <= 0 || event.deltaY == 0.0) return;
        const VSTGUI::CRect r = getViewSize();
        const VSTGUI::CRect area(r.left, r.top, r.right, r.top + areaHeight_);
        const double notches = WheelNotches(event);
        // A detent is 1.0 (~ the mac's 40pt of trackpad travel).
        const double factor = std::pow(2.0, notches * 40.0 / kWheelZoomPointsPerDouble);
        ZoomAround(area, NormalizedX(area, event.mousePosition.x), zoom_ * factor);
        event.consumed = true;
    }

    CLASS_METHODS(InlineWaveform, VSTGUI::CView)

private:
    struct Viewport {
        double start;
        double length;
    };
    enum class Drag { kNone, kStart, kEnd, kView };
    enum class DragMode { kUndecided, kZoom, kPan };

    static constexpr double kMarkerWidth = 18.0;
    static constexpr double kMarkerHitWidth = 44.0;
    static constexpr double kHandleWidth = 9.0;
    static constexpr double kMarkerLineTopInset = 3.0;
    static constexpr double kMinVisibleSamples = 16.0;
    static constexpr double kDragZoomPointsPerDouble = 64.0;
    static constexpr double kDragZoomDeadzone = 10.0;
    static constexpr double kWheelZoomPointsPerDouble = 240.0;
    static constexpr double kPlayPointLineOpacity = 0.3;
    static constexpr double kPlayPointLabelOpacity = 0.5;
    static constexpr double kCrossfadeRampOpacity = 0.25;

    double MaxZoom() const { return std::max(1.0, (double)std::max(totalLength_, 1) / kMinVisibleSamples); }
    Viewport ViewportNow() const {
        const double total = std::max((double)totalLength_, 1.0);
        const double zoom = std::clamp(zoom_, 1.0, MaxZoom());
        const double visible = std::max(total / zoom, 1.0);
        const double maxStart = std::max(total - visible, 0.0);
        const double center = std::clamp(centerSample_, 0.0, total);
        return {std::clamp(center - visible * 0.5, 0.0, maxStart), visible};
    }
    void ResetView() {
        zoom_ = 1.0;
        centerSample_ = (double)(start_ + end_) * 0.5;
    }
    static double NormalizedX(const VSTGUI::CRect &area, double x) {
        return std::clamp((x - area.left) / std::max(area.getWidth(), 1.0), 0.0, 1.0);
    }
    static double SampleToX(const VSTGUI::CRect &area, const Viewport &viewport, double sample) {
        return area.left + (sample - viewport.start) / std::max(viewport.length, 1.0) * area.getWidth();
    }
    void ZoomAround(const VSTGUI::CRect &area, double normalizedX, double nextZoom) {
        (void)area;
        const double total = std::max((double)totalLength_, 1.0);
        nextZoom = std::clamp(nextZoom, 1.0, MaxZoom());
        if (std::abs(nextZoom - zoom_) < 0.0001) return;
        const Viewport viewport = ViewportNow();
        const double anchor = viewport.start + normalizedX * viewport.length;
        const double visible = std::max(total / nextZoom, 1.0);
        const double maxStart = std::max(total - visible, 0.0);
        const double start = std::clamp(anchor - normalizedX * visible, 0.0, maxStart);
        zoom_ = nextZoom;
        centerSample_ = start + visible * 0.5;
        invalid();
    }
    void ApplyViewDrag(const VSTGUI::CRect &area, const VSTGUI::CPoint &where) {
        const double dx = where.x - dragStart_.x;
        const double dy = where.y - dragStart_.y;
        if (dragMode_ == DragMode::kUndecided) {
            if (std::abs(dy) > kDragZoomDeadzone && std::abs(dy) > std::abs(dx)) dragMode_ = DragMode::kZoom;
            else if (std::abs(dx) > 4.0) dragMode_ = DragMode::kPan;
            else return;
        }
        const double total = std::max((double)totalLength_, 1.0);
        if (dragMode_ == DragMode::kZoom) {
            // Down = in, up = out, around the press point.
            const double travel = std::copysign(std::max(std::abs(dy) - kDragZoomDeadzone, 0.0), dy);
            const double nextZoom = std::clamp(dragStartZoom_ * std::pow(2.0, travel / kDragZoomPointsPerDouble),
                                               1.0, MaxZoom());
            const double visible = std::max(total / nextZoom, 1.0);
            const double normalizedX = NormalizedX(area, dragStart_.x);
            const double maxStart = std::max(total - visible, 0.0);
            const double start = std::clamp(dragAnchorSample_ - normalizedX * visible, 0.0, maxStart);
            zoom_ = nextZoom;
            centerSample_ = start + visible * 0.5;
        } else {
            const Viewport viewport = ViewportNow();
            const double samplesPerPoint = viewport.length / std::max(area.getWidth(), 1.0);
            const double visible = viewport.length;
            const double maxStart = std::max(total - visible, 0.0);
            const double start = std::clamp(dragAnchorSample_ - NormalizedX(area, where.x) * visible, 0.0, maxStart);
            (void)samplesPerPoint;
            centerSample_ = start + visible * 0.5;
        }
        invalid();
    }
    // 1 = start, 2 = end, 0 = none. Coincident markers: the locked one hands
    // the grab to the other (mac `grabbableHandle`).
    int MarkerAt(const VSTGUI::CRect &area, const Viewport &viewport, double x) const {
        const double startX = SampleToX(area, viewport, (double)start_);
        const double endX = SampleToX(area, viewport, (double)end_);
        const bool startVisible = startX >= area.left && startX <= area.right;
        const bool endVisible = endX >= area.left && endX <= area.right;
        const double half = kMarkerHitWidth / 2.0;
        int hit = 0;
        // END is on top (drawn later), like the mac's ZStack order.
        if (endVisible && std::abs(x - endX) <= half) hit = 2;
        else if (startVisible && std::abs(x - startX) <= half) hit = 1;
        else if (!endVisible && x >= area.right - kMarkerWidth - 6.0) hit = 2;
        else if (!startVisible && x <= area.left + kMarkerWidth + 6.0) hit = 1;
        if (hit == 2 && start_ >= totalLength_ - 1) return 1;
        if (hit == 1 && end_ <= 1) return 2;
        return hit;
    }
    void ApplyMarkerDrag(const VSTGUI::CRect &area, const Viewport &viewport, double x) {
        const double sampleFloat = viewport.start + NormalizedX(area, x) * std::max(viewport.length, 1.0);
        const int sample = std::clamp((int)std::lround(sampleFloat), 0, totalLength_);
        if (drag_ == Drag::kStart) {
            if (onSetStart) onSetStart(sample);
        } else if (onSetEnd) {
            onSetEnd(sample);
        }
    }

    void DrawLanes(VSTGUI::CDrawContext *context, const VSTGUI::CRect &body, const Viewport &viewport,
                   const VSTGUI::CColor &color) const {
        if (right_.empty()) {
            DrawSamples(context, body, viewport, left_, color);
            return;
        }
        const double middle = body.top + body.getHeight() * 0.5;
        DrawSamples(context, VSTGUI::CRect(body.left, body.top, body.right, middle), viewport, left_, color);
        DrawSamples(context, VSTGUI::CRect(body.left, middle, body.right, body.bottom), viewport, right_, color);
    }

    void DrawSamples(VSTGUI::CDrawContext *context, const VSTGUI::CRect &body, const Viewport &viewport,
                     const std::vector<float> &samples, const VSTGUI::CColor &color) const {
        const double gain = std::pow(10.0, (double)std::clamp(gainDb_, -12, 12) / 20.0);
        DrawWaveformSamples(context, body, viewport.start, viewport.length, samples, color, gain);
    }

    // One play-point line + letter, the letter on the side that keeps it
    // inside the wave at either edge; LOOP's letter sits at the bottom so it
    // stays legible when it coincides with START.
    void DrawPlayPoint(VSTGUI::CDrawContext *context, const VSTGUI::CRect &area, const Viewport &viewport,
                       const char *letter, double sample, bool labelAtBottom) const {
        const double x = SampleToX(area, viewport, sample);
        if (x < area.left || x > area.right) return;
        const double waveTop = area.top + kGutter;
        const double lineX = std::clamp(x, area.left, area.right - 1.0);
        context->setFillColor(Fade(T.wavePlayPoints, kPlayPointLineOpacity));
        context->drawRect(VSTGUI::CRect(lineX, waveTop, lineX + 1.0, area.bottom), VSTGUI::kDrawFilled);
        const double labelWidth = 8.0, labelHeight = 10.0;
        const bool labelOnLeft = x + 2.0 + labelWidth > area.right;
        const double labelX = labelOnLeft ? x - 2.0 - labelWidth : x + 2.0;
        const double labelY = labelAtBottom ? area.bottom - labelHeight - 2.0 : waveTop + 2.0;
        context->setFont(SystemSemibold(8.0));
        context->setFontColor(Fade(T.wavePlayPoints, kPlayPointLabelOpacity));
        context->drawString(letter, VSTGUI::CRect(labelX, labelY, labelX + labelWidth, labelY + labelHeight),
                            labelOnLeft ? VSTGUI::kRightText : VSTGUI::kLeftText);
    }
    // X-FADE ramp: wave bottom at `farEnd` (gain 0) to wave top at `seam`.
    // (`far` itself is a windows.h macro — hence the name.)
    void DrawRamp(VSTGUI::CDrawContext *context, const VSTGUI::CRect &area, const Viewport &viewport,
                  double farEnd, double seam) const {
        const double farX = SampleToX(area, viewport, farEnd);
        const double seamX = SampleToX(area, viewport, seam);
        if (std::max(farX, seamX) < area.left || std::min(farX, seamX) > area.right || std::abs(seamX - farX) < 1.0) return;
        context->setFrameColor(Fade(T.wavePlayPoints, kCrossfadeRampOpacity));
        context->setLineWidth(1.0);
        context->drawLine(VSTGUI::CPoint(farX, area.bottom), VSTGUI::CPoint(seamX, area.top + kGutter));
    }
    void DrawMarker(VSTGUI::CDrawContext *context, const VSTGUI::CRect &area, double x, bool isStart,
                    bool active, bool visible) const {
        if (!visible) return;
        const VSTGUI::CColor color = active ? T.waveVoicePlayhead : T.waveTrim;
        // mac WaveformMarkerHandle(flag:): line + arrow as ONE fill (two
        // fills of the translucent colour showed their overlap darker). The
        // arrow's vertical edge sits on the line's OUTER edge and the line
        // starts kMarkerLineTopInset below the apex, so the line is wholly
        // inside the arrow: no nub above the tip. The line's x stays on the
        // sample. The arrow points INTO the selection: start's tip is on its
        // right. All subpaths wind the same way for the non-zero fill.
        auto path = VSTGUI::owned(context->createGraphicsPath());
        if (path == nullptr) return;
        const double top = area.top + 1.0;
        const double lineLeft = x - 1.0, lineRight = x + 1.0;
        const double lineTop = std::min(top + kMarkerLineTopInset, area.bottom);
        path->beginSubpath(VSTGUI::CPoint(lineLeft, lineTop));
        path->addLine(VSTGUI::CPoint(lineRight, lineTop));
        path->addLine(VSTGUI::CPoint(lineRight, area.bottom));
        path->addLine(VSTGUI::CPoint(lineLeft, area.bottom));
        path->closeSubpath();
        if (isStart) {
            const double left = lineLeft, right = x - kMarkerWidth / 2.0 + kMarkerWidth;
            path->beginSubpath(VSTGUI::CPoint(left, top));
            path->addLine(VSTGUI::CPoint(right, top + 7.0));
            path->addLine(VSTGUI::CPoint(left, top + 14.0));
        } else {
            const double left = x - kMarkerWidth / 2.0, right = lineRight;
            path->beginSubpath(VSTGUI::CPoint(right, top));
            path->addLine(VSTGUI::CPoint(right, top + 14.0));
            path->addLine(VSTGUI::CPoint(left, top + 7.0));
        }
        path->closeSubpath();
        context->setFillColor(color);
        context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathFilled);
    }
    void DrawHandle(VSTGUI::CDrawContext *context, double left, double top, bool isStart,
                    const VSTGUI::CColor &color) const {
        auto path = VSTGUI::owned(context->createGraphicsPath());
        if (path == nullptr) return;
        if (isStart) {
            path->beginSubpath(VSTGUI::CPoint(left, top));
            path->addLine(VSTGUI::CPoint(left + kHandleWidth, top + 7.0));
            path->addLine(VSTGUI::CPoint(left, top + 14.0));
        } else {
            path->beginSubpath(VSTGUI::CPoint(left + kHandleWidth, top));
            path->addLine(VSTGUI::CPoint(left, top + 7.0));
            path->addLine(VSTGUI::CPoint(left + kHandleWidth, top + 14.0));
        }
        path->closeSubpath();
        context->setFillColor(color);
        context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathFilled);
    }
    // File name left, the fields right (mac infoRow), 8.6pt medium.
    void DrawInfoLine(VSTGUI::CDrawContext *context, const VSTGUI::CRect &row) {
        const VSTGUI::CRect line(row.left, row.top + 3.0, row.right, row.bottom);
        auto font = SystemSemibold(8.6);
        context->setFont(font);
        nameWidth_ = 0.0;
        struct Field { std::string label, value; };
        std::vector<Field> fields = {
            {"start", std::to_string(start_)},
            {"end", std::to_string(end_)},
            {"length", std::to_string(std::max(end_ - start_, 0))},
            {"total", std::to_string(totalLength_)},
        };
        if (sampleRate_ > 0) fields.push_back({"samplerate", std::to_string(sampleRate_) + " Hz"});
        fields.push_back({"size", ByteSizeText(sizeBytes_)});
        // Right-aligned run of "label value" pairs, 12pt apart, 4pt inside.
        double x = line.right;
        for (auto it = fields.rbegin(); it != fields.rend(); ++it) {
            const double valueW = context->getStringWidth(it->value.c_str());
            x -= valueW;
            context->setFontColor(T.waveInfoValue);
            context->drawString(it->value.c_str(), VSTGUI::CRect(x, line.top, x + valueW, line.bottom), VSTGUI::kLeftText);
            const double labelW = context->getStringWidth(it->label.c_str());
            x -= 4.0 + labelW;
            context->setFontColor(T.waveInfoLabel);
            context->drawString(it->label.c_str(), VSTGUI::CRect(x, line.top, x + labelW, line.bottom), VSTGUI::kLeftText);
            x -= 12.0;
        }
        // The layer chips take their room BEFORE the name is ellipsized: `n/N`
        // 12 pt after the name, then `+` 12 pt after that and `-` 5 pt after
        // `+` (mac HStack spacings); the chips are 12 pt tall, 4 pt of text
        // padding / 14 pt wide for the symbols, a 2 pt rounded border in
        // waveInfoLabel at 0.6, waveInfoValue inside.
        layerChipRect_ = layerAddRect_ = layerRemoveRect_ = VSTGUI::CRect();
        const bool showsPair = layerCount_ > 1;
        const bool showsAdd = layerCount_ > 0 && layerCount_ < layerMax_;
        const std::string chipTitle = std::to_string(layerVisible_ + 1) + "/" + std::to_string(layerCount_) + " \xE2\x96\xBE";
        const double chipTextW = showsPair ? context->getStringWidth(chipTitle.c_str()) : 0.0;
        double chipsW = 0.0;
        if (showsPair) chipsW += 12.0 + chipTextW + 8.0;
        if (showsAdd) chipsW += 12.0 + 14.0;
        if (showsPair) chipsW += (showsAdd ? 5.0 : 12.0) + 14.0;
        if (!fileName_.empty()) {
            const std::string shown = EllipsizedToWidth(context, fileName_, std::max(x - 12.0 - chipsW - line.left, 0.0));
            nameWidth_ = context->getStringWidth(shown.c_str());
            context->setFontColor(T.waveSampleName);
            context->drawString(shown.c_str(), VSTGUI::CRect(line.left, line.top, line.left + nameWidth_, line.bottom),
                                VSTGUI::kLeftText);
        }
        if (chipsW <= 0.0 || fileName_.empty()) return;
        const double chipTop = line.top + (line.getHeight() - 12.0) / 2.0;
        double cx = line.left + nameWidth_;
        const double chipAlpha = layerChipsDisabled_ ? 0.35 : 1.0;
        const VSTGUI::CColor border = Fade(T.waveInfoLabel, 0.6 * chipAlpha);
        const VSTGUI::CColor chipFg = Fade(T.waveInfoValue, chipAlpha);
        const auto chipAt = [&](double width) {
            const VSTGUI::CRect chip(cx, chipTop, cx + width, chipTop + 12.0);
            StrokeRound(context, chip, 2.0, border);
            cx = chip.right;
            return chip;
        };
        const auto symbol = [&](const VSTGUI::CRect &chip, bool plus) {
            const VSTGUI::CPoint c = chip.getCenter();
            context->setFillColor(chipFg);
            context->drawRect(VSTGUI::CRect(c.x - 2.5, c.y - 0.6, c.x + 2.5, c.y + 0.6), VSTGUI::kDrawFilled);
            if (plus) context->drawRect(VSTGUI::CRect(c.x - 0.6, c.y - 2.5, c.x + 0.6, c.y + 2.5), VSTGUI::kDrawFilled);
        };
        if (showsPair) {
            cx += 12.0;
            layerChipRect_ = chipAt(chipTextW + 8.0);
            context->setFontColor(chipFg);
            context->drawString(chipTitle.c_str(), VSTGUI::CRect(layerChipRect_.left + 4.0, layerChipRect_.top,
                                                                layerChipRect_.right - 4.0, layerChipRect_.bottom),
                                VSTGUI::kLeftText);
        }
        if (showsAdd) {
            cx += 12.0;
            layerAddRect_ = chipAt(14.0);
            symbol(layerAddRect_, true);
        }
        if (showsPair) {
            cx += showsAdd ? 5.0 : 12.0;
            layerRemoveRect_ = chipAt(14.0);
            symbol(layerRemoveRect_, false);
        }
    }
    static std::string ByteSizeText(std::size_t bytes) {
        char buffer[32];
        if (bytes >= 1000000) std::snprintf(buffer, sizeof(buffer), "%.1f MB", (double)bytes / 1000000.0);
        else std::snprintf(buffer, sizeof(buffer), "%.0f KB", (double)bytes / 1000.0);
        return buffer;
    }

    double areaHeight_;
    std::vector<float> left_;
    std::vector<float> right_;
    int sampleRate_ = 0;
    int totalLength_ = 0;
    int start_ = 0;
    int end_ = 0;
    int gainDb_ = 0;
    bool showPlayPoints_ = false;
    double playStart_ = 0.0, playEnd_ = 0.0, playLoop_ = 0.0;
    double xfBefore_ = 0.0, xfAfter_ = 0.0, xfLoopMin_ = 0.0, xfLoopMax_ = 0.0;
    std::vector<double> voicePlayheads_;
    std::string fileName_;
    std::size_t sizeBytes_ = 0;
    double nameWidth_ = 0.0;
    int layerVisible_ = 0;
    int layerCount_ = 0;
    int layerMax_ = 8;
    // Hit rects of the layer chips, laid out at draw time (empty = not shown).
    VSTGUI::CRect layerChipRect_, layerAddRect_, layerRemoveRect_;
    double zoom_ = 1.0;
    double centerSample_ = 0.0;
    Drag drag_ = Drag::kNone;
    DragMode dragMode_ = DragMode::kUndecided;
    VSTGUI::CPoint dragStart_;
    double dragStartZoom_ = 1.0;
    double dragAnchorSample_ = 0.0;
    double grabOffsetX_ = 0.0;
    double lastTapMs_ = 0.0;
    double lastTapX_ = 0.0;
    bool dropTargeted_ = false;
    bool layerChipsDisabled_ = false;
};


// ---- VOICE TUNING dialog (mac `VoiceTuningDialog`) ----------------------------
//
// The plugin-global per-voice trim table (EngineCore/VoiceTuning.hpp): two
// blocks of four voices, a mini knob + signed readout per LPF / DETUNE / ENV1
// / ENV2, Random / Zero / Factory in the title bar. Everything is drawn here
// (hit rects computed per layout); the editor owns the table, saves it and
// pushes it to the kernel through `onChange`. DEV DOOR: kept for tuning, to be
// hidden for V1 (users get the ANALOG knob only).
class VoiceTuningDialog : public VSTGUI::CView {
public:
    explicit VoiceTuningDialog(const VSTGUI::CRect &frameSize) : VSTGUI::CView(frameSize) {
        setVisible(false);
    }

    std::function<void(const oxo::sampler::VoiceTuningConfig &)> onChange;
    std::function<void(const std::string &name, const std::string &value)> onReadout;
    std::function<void()> onClose;

    bool isOpen() const { return open_; }
    void setTuning(const oxo::sampler::VoiceTuningConfig &tuning) {
        tuning_ = tuning;
        if (open_) invalid();
    }

    void show() {
        if (open_) return;
        open_ = true;
        pressed_ = Pressed::kNone;
        drag_.reset();
        setVisible(true);
        setMouseEnabled(true);
        invalid();
    }

    void hide() {
        if (!open_) return;
        open_ = false;
        pressed_ = Pressed::kNone;
        drag_.reset();
        setVisible(false);
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        if (!open_) return;
        BeginSmoothDraw(context);
        const Layout layout = LayoutNow();
        context->setFillColor(VSTGUI::CColor(0, 0, 0, 140)); // backdrop @0.55
        context->drawRect(getViewSize(), VSTGUI::kDrawFilled);
        FillRound(context, layout.panel, 10.0, kPanel);
        StrokeRound(context, layout.panel, 10.0, kTopBarBorder);

        context->setFont(SystemBold(13.0));
        context->setFontColor(kTopBarText);
        context->drawString("Voice tuning", layout.title, VSTGUI::kLeftText);
        DrawButton(context, layout.random, "Random", Held(Pressed::kRandom), true);
        DrawButton(context, layout.zero, "Zero", Held(Pressed::kZero), tuning_.Active());
        DrawButton(context, layout.factory, "Factory", Held(Pressed::kFactory), !IsFactory());
        DrawCloseButton(context, layout.close, Held(Pressed::kClose));

        context->setFont(SystemNormal(10.5));
        context->setFontColor(kTopBarMuted);
        context->drawString("Per-voice trims; the preset's ANALOG knob (over FINE) sets how much of them it hears. "
                            "+ = higher cutoff, sharper, faster envelope.",
                            layout.note, VSTGUI::kLeftText);

        static const char *const kColumns[kParams] = {"LPF", "DETUNE", "ENV1", "ENV2"};
        for (int block = 0; block < kBlocks; ++block) {
            for (int p = 0; p < kParams; ++p) {
                context->setFont(SystemSemibold(7.2));
                context->setFontColor(kTopBarMuted);
                DrawSpacedString(context, kColumns[p], layout.columnLabel[block][p], 0.6);
            }
            for (int row = 0; row < kRows; ++row) {
                const int voice = block * kRows + row;
                if (voice >= kVoices) continue;
                context->setFont(SystemBold(12.0));
                context->setFontColor(kTopBarText);
                context->drawString(std::to_string(voice + 1).c_str(), layout.voiceLabel[voice], VSTGUI::kLeftText);
                for (int p = 0; p < kParams; ++p) {
                    const int value = tuning_.values[voice][p];
                    DrawMini(context, layout.knob[voice][p], value);
                    context->setFont(SystemNormal(10.0));
                    context->setFontColor(value == 0 ? kTopBarMuted : kTopBarText);
                    context->drawString(Signed(value).c_str(), layout.readout[voice][p], VSTGUI::kLeftText);
                }
            }
        }
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventHandled;
        const Layout layout = LayoutNow();
        if (!layout.panel.pointInside(where)) {
            Close();
            return VSTGUI::kMouseDownEventHandledButDontNeedMovedOrUpEvents;
        }
        for (Pressed which : {Pressed::kClose, Pressed::kRandom, Pressed::kZero, Pressed::kFactory}) {
            if (PressedRect(layout, which).pointInside(where)) {
                pressed_ = which;
                pressInside_ = true;
                invalid();
                return VSTGUI::kMouseEventHandled;
            }
        }
        for (int voice = 0; voice < kVoices; ++voice) {
            for (int p = 0; p < kParams; ++p) {
                VSTGUI::CRect hit = layout.knob[voice][p];
                hit.inset(-4.0, -4.0);
                if (!hit.pointInside(where)) continue;
                if (buttons.isDoubleClick()) {
                    // Double click = 0 (mac mini `onDoubleTap`).
                    if (tuning_.values[voice][p] != 0) Set(voice, p, 0);
                    return VSTGUI::kMouseDownEventHandledButDontNeedMovedOrUpEvents;
                }
                drag_ = Drag{voice, p, where.y, tuning_.values[voice][p]};
                return VSTGUI::kMouseEventHandled;
            }
        }
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!open_ || !(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        if (pressed_ != Pressed::kNone) {
            const bool inside = PressedRect(LayoutNow(), pressed_).pointInside(where);
            if (inside != pressInside_) {
                pressInside_ = inside;
                invalid();
            }
            return VSTGUI::kMouseEventHandled;
        }
        if (!drag_) return VSTGUI::kMouseEventNotHandled;
        // The mini knobs' feel: the whole -50..50 over 240 pt, Shift = 8x finer.
        const double precision = (buttons & VSTGUI::kShift) ? 8.0 : 1.0;
        const double travel = (drag_->startY - where.y) / (240.0 * precision);
        const int next = std::clamp((int)std::lround(drag_->startValue + travel * 2.0 * kKnobMax),
                                    -kKnobMax, kKnobMax);
        if (next != tuning_.values[drag_->voice][drag_->param]) Set(drag_->voice, drag_->param, next);
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where,
                                        const VSTGUI::CButtonState &buttons) override {
        (void)buttons;
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        drag_.reset();
        if (pressed_ == Pressed::kNone) return VSTGUI::kMouseEventHandled;
        const Pressed pressed = pressed_;
        pressed_ = Pressed::kNone;
        pressInside_ = true;
        invalid();
        if (!PressedRect(LayoutNow(), pressed).pointInside(where)) return VSTGUI::kMouseEventHandled;
        switch (pressed) {
            case Pressed::kClose: Close(); break;
            case Pressed::kRandom: Apply(Randomized()); break;
            case Pressed::kZero: if (tuning_.Active()) Apply(Zero()); break;
            case Pressed::kFactory: if (!IsFactory()) Apply(oxo::sampler::VoiceTuningConfig()); break;
            case Pressed::kNone: break;
        }
        return VSTGUI::kMouseEventHandled;
    }

    // Modal: nothing underneath may react to a wheel.
    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (open_) event.consumed = true;
    }

    CLASS_METHODS(VoiceTuningDialog, VSTGUI::CView)

private:
    static constexpr int kVoices = oxo::sampler::kVoicesPerSlot;
    static constexpr int kParams = oxo::sampler::kVoiceTuningParamCount;
    static constexpr int kRows = 4;
    static constexpr int kBlocks = (kVoices + kRows - 1) / kRows;
    static constexpr int kKnobMax = oxo::sampler::kVoiceTuningKnobMax;

    struct Layout {
        VSTGUI::CRect panel, title, close, random, zero, factory, note;
        VSTGUI::CRect columnLabel[kBlocks][kParams];
        VSTGUI::CRect voiceLabel[kVoices];
        VSTGUI::CRect knob[kVoices][kParams];
        VSTGUI::CRect readout[kVoices][kParams];
    };

    // mac: ModalPanel 720 wide, 18 padding, 14 row spacing; two 4-voice
    // blocks 28 apart, cells 62 wide, rows 26 high, 16 pt minis.
    Layout LayoutNow() const {
        Layout layout;
        const VSTGUI::CRect view = getViewSize();
        const double width = 720.0, padding = 18.0, gap = 14.0;
        const double header = 30.0, noteH = 13.0, columnH = 12.0, rowH = 26.0;
        const double height = padding * 2.0 + header + gap + noteH + gap + columnH + rowH * kRows;
        const double left = view.left + (view.getWidth() - width) / 2.0;
        const double top = view.top + (view.getHeight() - height) / 2.0;
        layout.panel = VSTGUI::CRect(left, top, left + width, top + height);
        double y = top + padding;
        layout.title = VSTGUI::CRect(left + padding, y, left + padding + 200.0, y + header);
        // Title bar buttons, right-aligned: Random / Zero / Factory, Close.
        double x = left + width - padding;
        const auto place = [&](double w, double gapAfter) {
            const VSTGUI::CRect r(x - w, y, x, y + header);
            x -= w + gapAfter;
            return r;
        };
        layout.close = place(74.0, 18.0);
        layout.factory = place(74.0, 10.0);
        layout.zero = place(58.0, 10.0);
        layout.random = place(78.0, 10.0);
        y += header + gap;
        layout.note = VSTGUI::CRect(left + padding, y, left + width - padding, y + noteH);
        y += noteH + gap;
        const double cellW = 62.0, voiceLabelW = 18.0, blockW = voiceLabelW + cellW * kParams, blockGap = 28.0;
        const double blocksLeft = left + (width - (blockW * kBlocks + blockGap * (kBlocks - 1))) / 2.0;
        for (int block = 0; block < kBlocks; ++block) {
            const double bx = blocksLeft + block * (blockW + blockGap);
            for (int p = 0; p < kParams; ++p) {
                const double cx = bx + voiceLabelW + p * cellW;
                layout.columnLabel[block][p] = VSTGUI::CRect(cx, y, cx + cellW, y + columnH);
            }
            for (int row = 0; row < kRows; ++row) {
                const int voice = block * kRows + row;
                if (voice >= kVoices) continue;
                const double ry = y + columnH + row * rowH;
                layout.voiceLabel[voice] = VSTGUI::CRect(bx, ry, bx + voiceLabelW, ry + rowH);
                for (int p = 0; p < kParams; ++p) {
                    const double cx = bx + voiceLabelW + p * cellW;
                    const double ky = ry + (rowH - 16.0) / 2.0;
                    layout.knob[voice][p] = VSTGUI::CRect(cx, ky, cx + 16.0, ky + 16.0);
                    layout.readout[voice][p] = VSTGUI::CRect(cx + 22.0, ry, cx + cellW, ry + rowH);
                }
            }
        }
        return layout;
    }

    enum class Pressed { kNone, kClose, kRandom, kZero, kFactory };
    bool Held(Pressed which) const { return pressed_ == which && pressInside_; }
    static const VSTGUI::CRect &PressedRect(const Layout &layout, Pressed which) {
        switch (which) {
            case Pressed::kRandom: return layout.random;
            case Pressed::kZero: return layout.zero;
            case Pressed::kFactory: return layout.factory;
            default: return layout.close;
        }
    }

    struct Drag {
        int voice;
        int param;
        double startY;
        int startValue;
    };

    static std::string Signed(int value) {
        return value > 0 ? "+" + std::to_string(value) : std::to_string(value);
    }

    bool IsFactory() const {
        const oxo::sampler::VoiceTuningConfig factory;
        for (int v = 0; v < kVoices; ++v) {
            for (int p = 0; p < kParams; ++p) {
                if (tuning_.values[v][p] != factory.values[v][p]) return false;
            }
        }
        return true;
    }

    static oxo::sampler::VoiceTuningConfig Zero() {
        oxo::sampler::VoiceTuningConfig tuning;
        for (auto &voice : tuning.values) {
            for (int &knob : voice) knob = 0;
        }
        return tuning;
    }

    // mac `VoiceTuningSettings.randomized`: +-12 per knob, the column mean
    // removed so the preset's own setting stays the centre of gravity.
    static oxo::sampler::VoiceTuningConfig Randomized() {
        oxo::sampler::VoiceTuningConfig tuning = Zero();
        static std::uint32_t seed = (std::uint32_t)std::chrono::steady_clock::now().time_since_epoch().count();
        const auto next = [&]() {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            return (int)(seed % 25u) - 12;
        };
        for (int p = 0; p < kParams; ++p) {
            int sum = 0;
            for (int v = 0; v < kVoices; ++v) {
                tuning.values[v][p] = next();
                sum += tuning.values[v][p];
            }
            const int mean = (int)std::lround((double)sum / (double)kVoices);
            for (int v = 0; v < kVoices; ++v) {
                tuning.values[v][p] = std::clamp(tuning.values[v][p] - mean, -kKnobMax, kKnobMax);
            }
        }
        return tuning;
    }

    void Set(int voice, int param, int value) {
        tuning_.values[voice][param] = value;
        invalid();
        if (onChange) onChange(tuning_);
        if (onReadout) {
            static const char *const kNames[kParams] = {"LPF", "DETUNE", "ENV1", "ENV2"};
            onReadout("VOICE " + std::to_string(voice + 1) + " " + kNames[param], Signed(value));
        }
    }

    void Apply(const oxo::sampler::VoiceTuningConfig &tuning) {
        tuning_ = tuning;
        invalid();
        if (onChange) onChange(tuning_);
    }

    void Close() {
        auto close = onClose;
        hide();
        if (close) close();
    }

    static void DrawMini(VSTGUI::CDrawContext *context, const VSTGUI::CRect &dial, int value) {
        const VSTGUI::CPoint center(dial.left + dial.getWidth() / 2.0, dial.top + dial.getHeight() / 2.0);
        context->setFillColor(T.miniKnobBody);
        context->drawEllipse(dial, VSTGUI::kDrawFilled);
        VSTGUI::CRect rim = dial;
        rim.inset(0.5, 0.5);
        context->setFrameColor(T.miniKnobBorder);
        context->setLineWidth(1.0);
        context->drawEllipse(rim, VSTGUI::kDrawStroked);
        VSTGUI::CRect rim2 = dial;
        rim2.inset(1.5, 1.5);
        context->setFrameColor(kMiniKnobRim2);
        context->drawEllipse(rim2, VSTGUI::kDrawStroked);
        const double t = ((double)value + kKnobMax) / (2.0 * kKnobMax);
        VSTGUI::CDrawContext::Transform rotation(
            *context, VSTGUI::CGraphicsTransform().rotate(-140.0 + 280.0 * t, center));
        VSTGUI::CRect pointer(center.x - 0.6, dial.top + 1.0 + 1.6, center.x + 0.6, dial.top + 1.0 + 1.6 + 4.5);
        FillRound(context, pointer, 1.0, T.miniKnobDial);
    }

    static void DrawButton(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, const char *label,
                           bool held, bool enabled) {
        if (!enabled) context->setGlobalAlpha(0.4f);
        FillRound(context, rect, 4.0, held ? kBeige : kStepsStep);
        StrokeRound(context, rect, 4.0, held ? kBeige : kBorder);
        context->setFont(SystemBold(12.0));
        context->setFontColor(held ? VSTGUI::CColor(0, 0, 0, 255) : kTopBarText);
        context->drawString(label, rect, VSTGUI::kCenterText);
        if (!enabled) context->setGlobalAlpha(1.0f);
    }

    // mac ModalCloseButton: "x close" chip, muted, beige while held.
    static void DrawCloseButton(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, bool held) {
        FillRound(context, rect, 4.0, held ? Fade(kBeige, 0.75) : kStepsStep);
        StrokeRound(context, rect, 4.0, kBorder);
        const VSTGUI::CColor color = held ? VSTGUI::CColor(0, 0, 0, 255) : kTopBarMuted;
        context->setFont(SystemSemibold(13.0));
        const double textW = context->getStringWidth("close");
        const double crossW = 8.0, gap = 6.0;
        const double left = rect.left + (rect.getWidth() - (crossW + gap + textW)) / 2.0;
        const double cy = rect.top + rect.getHeight() / 2.0;
        context->setFrameColor(color);
        context->setLineWidth(1.6);
        context->drawLine(VSTGUI::CPoint(left, cy - 4.0), VSTGUI::CPoint(left + crossW, cy + 4.0));
        context->drawLine(VSTGUI::CPoint(left, cy + 4.0), VSTGUI::CPoint(left + crossW, cy - 4.0));
        context->setFontColor(color);
        context->drawString("close", VSTGUI::CRect(left + crossW + gap, rect.top, rect.right, rect.bottom),
                            VSTGUI::kLeftText);
    }

    oxo::sampler::VoiceTuningConfig tuning_;
    bool open_ = false;
    Pressed pressed_ = Pressed::kNone;
    bool pressInside_ = true;
    std::optional<Drag> drag_;
};

} // namespace winui
} // namespace vst3
} // namespace oxo
