//
//  OxoWinDrumsMixer.h
//  The MIXER of the Windows editor — the C++ twin of `DrumsMixerPanel`
//  (Shared/DrumsMixerView.swift), shown over the scene bar AND the sequencer
//  by the top bar's mixer chip:
//
//  - the 4 TRACKS: the editor lays a second `DrumsEngineTabs` (moved) and
//    its level knobs over this view; the view draws each track's OUTPUT chip
//    above its tab (MASTER / OUT n).
//  - the selected track's 16 PAD ROWS (Pad 16 on top): name, M / S, LEVEL,
//    the SENDS to FX A / B / C (colour-coded), OUTPUT (TRACK / OUT n),
//    activity line — or, while a track's EQ is open (`trackEqEngine`),
//    nothing: the editor's second EqView covers them. Each track has an EQ
//    button above its level knob (click = open / close, Alt-click = ON /
//    OFF, lit while ON).
//  - the kit's SEND EFFECTS (mac DrumsSendEffects.swift): this view draws
//    the sections' title bars, the switch chips (REVERB TYPE, DELAY SYNC)
//    and the cross-send labels; the editor lays the knobs (winui::Knob /
//    MiniKnob, the sampler's) over them.
//
//  SELECTION (the sequencer's gestures): a click on a row selects the pad
//  and clears the selection, Shift-click toggles a row, Shift-drag a
//  rectangle toggles every row it touches (`onSetSelection`). An edit on a
//  SELECTED row edits every selected pad (the editor resolves the targets):
//  the same OUTPUT, the same M / S, LEVEL / SENDS moved by the same amount —
//  a drag is `onKnobBegin` .. `onKnobChange` .. `onKnobEnd` (one undo step).
//

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>

#include "OxoWinDrumsLayout.h"
#include "OxoWinDrumsModel.h"
#include "OxoWinDrumsPads.h"
#include "OxoWinDrumsSequencer.h"
#include "OxoWinSimpleUi.h"
#include "OxoWinUi.h"
#include "vstgui/lib/cview.h"
#include "vstgui/lib/events.h"

namespace oxo {
namespace vst3 {
namespace winui {

inline std::string TrackOutputLabel(int output) { return output <= 0 ? std::string("MASTER") : "OUT " + std::to_string(output); }
inline std::string PadOutputLabel(int output) { return output <= 0 ? std::string("TRACK") : "OUT " + std::to_string(output); }

// ---- SEND EFFECTS (mac DrumsFx) -------------------------------------------------

inline const VSTGUI::CColor kFxColors[oxo::sampler::kFxCount] = {Hex(0x5394A7), Hex(0x378971), Hex(0xA1764C)};
inline const char *const kFxLetters[oxo::sampler::kFxCount] = {"A", "B", "C"};
inline const char *const kFxTitles[oxo::sampler::kFxCount] = {"Reverb", "Delay", "Modulation"};
inline const char *const kDelayDivisionNames[oxo::sampler::kDelayDivisionCount] = {
    "1/64", "1/32T", "1/32", "1/16T", "1/32D", "1/16", "1/8T", "1/16D", "1/8",
    "1/4T", "1/8D", "1/4", "1/2T", "1/4D", "1/2", "1/2D", "1 bar"};
// The section's big knobs, left to right (LEVEL last); -1 ends the list.
inline const int kFxKnobParams[oxo::sampler::kFxCount][8] = {
    {oxo::sampler::kReverbPreDelay, oxo::sampler::kReverbSize, oxo::sampler::kReverbDecay, oxo::sampler::kReverbDamp,
     oxo::sampler::kReverbWidth, oxo::sampler::kFxParamLevel, -1, -1},
    {oxo::sampler::kDelayTimeMs, oxo::sampler::kDelayFeedback, oxo::sampler::kDelayWidth, oxo::sampler::kDelayTone,
     oxo::sampler::kFxParamLevel, -1, -1, -1},
    {oxo::sampler::kPhaserStages, oxo::sampler::kPhaserFreq, oxo::sampler::kPhaserFeedback, oxo::sampler::kPhaserSpread,
     oxo::sampler::kPhaserRate, oxo::sampler::kPhaserDepth, oxo::sampler::kFxParamLevel, -1},
};
inline const char *FxParamName(int fx, int param) {
    using namespace oxo::sampler;
    if (param == kFxParamLevel) return "LEVEL";
    if (param == kFxParamMute) return "MUTE";
    if (param >= kFxParamSendTo && param < kFxParamSendTo + kFxCount) {
        static const char *const kTo[kFxCount] = {"FX A", "FX B", "FX C"};
        return kTo[param - kFxParamSendTo];
    }
    static const char *const kNames[kFxCount][kFxParamCount] = {
        {"", "", "", "", "TYPE", "PREDELAY", "SIZE", "DECAY", "DAMP", "WIDTH", "MUTE"},
        {"", "", "", "", "SYNC", "TIME", "TIME", "FEEDBACK", "WIDTH", "TONE", "MUTE"},
        {"", "", "", "", "STAGES", "FREQ", "FEEDBACK", "SPREAD", "RATE", "DEPTH", "MUTE"},
    };
    return kNames[std::clamp(fx, 0, kFxCount - 1)][std::clamp(param, 0, kFxParamCount - 1)];
}
inline std::string FxHz(double hz) {
    char text[32];
    if (hz >= 1000.0) std::snprintf(text, sizeof(text), "%.1f kHz", hz / 1000.0);
    else std::snprintf(text, sizeof(text), "%.0f Hz", hz);
    return text;
}
// The readout of `param` at `value`, in the engine's units (mac `DrumsFx.label`).
inline std::string FxValueLabel(int fx, int param, int value) {
    using namespace oxo::sampler;
    char text[32];
    if (param == kFxParamLevel) {
        // dB: 0 dB at kFxLevelUnity, the boost above (mac `DrumsFx.levelLabel`).
        if (value <= 0) return "-inf dB";
        const double db = 20.0 * std::log10(FxLevelGain(value));
        std::snprintf(text, sizeof(text), std::fabs(db) < 0.05 ? "0.0 dB" : "%+.1f dB", db);
        return text;
    }
    if (param == kFxParamMute) return value != 0 ? "ON" : "OFF";
    if (param < kFxParamSendTo + kFxCount) return std::to_string(value);
    switch (fx * 16 + param) {
        case kFxReverb * 16 + kReverbType: return value == kReverbTypeSpring ? "SPRING" : "PLATE";
        case kFxReverb * 16 + kReverbPreDelay: return std::to_string(value) + " ms";
        case kFxReverb * 16 + kReverbDecay:
            std::snprintf(text, sizeof(text), "%.1f s", 0.2 * std::pow(100.0, value / 100.0));
            return text;
        case kFxReverb * 16 + kReverbWidth:
        case kFxDelay * 16 + kDelayWidth:
        case kFxDelay * 16 + kDelayFeedback: return std::to_string(value) + "%";
        case kFxDelay * 16 + kDelaySync: return value != 0 ? "SYNC" : "FREE";
        case kFxDelay * 16 + kDelayDivision: return kDelayDivisionNames[std::clamp(value, 0, kDelayDivisionCount - 1)];
        case kFxDelay * 16 + kDelayTimeMs: return std::to_string(value) + " ms";
        case kFxDelay * 16 + kDelayTone:
            if (value == 50) return "FLAT";
            if (value < 50) return "LP " + FxHz(20000.0 * std::pow(300.0 / 20000.0, (50.0 - value) / 50.0));
            return "HP " + FxHz(20.0 * std::pow(4000.0 / 20.0, (value - 50.0) / 50.0));
        case kFxPhaser * 16 + kPhaserFreq: return FxHz(1271.0 * std::exp2((value - 50) / 50.0 * 3.3));
        case kFxPhaser * 16 + kPhaserFeedback: return (value > 0 ? "+" : "") + std::to_string(value) + "%";
        case kFxPhaser * 16 + kPhaserRate:
            std::snprintf(text, sizeof(text), "%.2f Hz", 0.6418 * std::exp2((1.27 * value - 64.0) / 12.9));
            return text;
        case kFxPhaser * 16 + kPhaserDepth:
            std::snprintf(text, sizeof(text), "%.1f oct", 0.02625 * 1.27 * value);
            return text;
        default: return std::to_string(value);
    }
}
// The phaser's STAGES menu sits in knob slot 0 (kFxKnobParams[kFxPhaser][0]).
constexpr int kStagesKnobIndex = 0;
// The delay's FEEDBACK EQ button sits over FEEDBACK (kFxKnobParams[kFxDelay][1]).
constexpr int kDelayFeedbackKnobIndex = 1;
// A section's LEVEL knob slot (last of kFxKnobParams[fx]): its MUTE chip sits over it.
inline int FxLevelKnobIndex(int fx) {
    int index = 0;
    while (index < 8 && kFxKnobParams[fx][index] != oxo::sampler::kFxParamLevel) ++index;
    return index;
}
// FREE delay TIME: knob position 0..1000 <-> 1..2000 ms (exponential, mac `DrumsFx.delayTimeMs(knob:)`).
constexpr int kDelayTimeKnobMax = 1000;
inline int DelayTimeMsForKnob(int knob) {
    return std::clamp((int)std::lround(std::pow(2000.0, std::clamp(knob, 0, kDelayTimeKnobMax) / (double)kDelayTimeKnobMax)), 1, 2000);
}
inline int DelayTimeKnobForMs(int ms) {
    return std::clamp((int)std::lround(kDelayTimeKnobMax * std::log((double)std::max(ms, 1)) / std::log(2000.0)), 0, kDelayTimeKnobMax);
}

class DrumsMixerPanel : public VSTGUI::CView {
public:
    explicit DrumsMixerPanel(const drumsmodel::UiState *state)
        : VSTGUI::CView(DL::Mixer::kPlate.rect()), state_(state) {}

    std::function<void(int engine, const VSTGUI::CRect &anchor)> onOpenTrackOutput;
    std::function<void(int pad, const VSTGUI::CRect &anchor)> onOpenPadOutput;
    std::function<void(int pad, bool toggle)> onClickPad;
    std::function<void(std::uint16_t selection, bool finalize)> onSetSelection;
    // A row knob (`knob` 0 LEVEL, 1..3 the SEND to FX A..C): drag begin /
    // change / end (one undo step), double-click reset, wheel nudge.
    std::function<void(int knob, int pad)> onKnobBegin;
    std::function<void(int pad, int value)> onKnobChange;
    std::function<void()> onKnobEnd;
    std::function<void(int knob, int pad)> onKnobReset;
    std::function<void(int knob, int pad, int steps)> onKnobNudge;
    // A section's switch chip (REVERB TYPE / DELAY SYNC).
    std::function<void(int fx)> onFxChip;
    // A section's MUTE chip (over LEVEL).
    std::function<void(int fx)> onFxMute;
    // The phaser's STAGES menu: a cell picked.
    std::function<void(int fx, int param, int value)> onSetFxParam;
    // M / S (`mute` false = S), the sequencer columns' gesture: the press
    // toggles (returns the painted value), the drag paints the strips it
    // crosses, the release ends (one undo step).
    std::function<bool(int pad, bool mute)> onToggleBegin;
    std::function<void(int pad, bool mute, bool on)> onTogglePaint;
    std::function<void()> onToggleEnd;
    // TRIGGER SAMPLE (the pads bar's chip, same state).
    std::function<void()> onToggleTrigger;
    // A plain press on a strip: plays the pad when TRIGGER SAMPLE is on
    // (returns whether a note started; the release then stops it).
    std::function<bool(int pad, int velocity)> onPressPad;
    std::function<void(int pad)> onReleasePad;
    // A track's EQ button: open (the open track's: close) / Alt = ON / OFF.
    std::function<void(int engine)> onOpenTrackEq;
    std::function<void(int engine)> onToggleTrackEq;
    // FX B's FEEDBACK EQ button (the selected track's kit): open / Alt = ON / OFF.
    std::function<void(int engine)> onOpenDelayEq;
    std::function<void(int engine)> onToggleDelayEq;
    // CLOSE: hides the mixer.
    std::function<void()> onClose;
    // Bypass Individual Outputs: the OUT chips are drawn faint.
    bool bypassIndividualOutputs = false;

    // 30 Hz: the activity lines and the selected pad's live values.
    void tick() {
        if (state_ == nullptr) return;
        std::uint32_t sounding = 0;
        for (int pad = 0; pad < drumsmodel::kPadsPerEngine; ++pad) if (state_->IsSoundingPad(pad)) sounding |= 1u << pad;
        const int level = state_->selectedPadLevel, output = state_->selectedPadOutput;
        if (sounding != lastSounding_ || level != lastLevel_ || output != lastOutput_
            || state_->padMixModulation != lastModulation_) {
            lastSounding_ = sounding;
            lastLevel_ = level;
            lastOutput_ = output;
            lastModulation_ = state_->padMixModulation;
            invalid();
        }
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        if (state_ == nullptr) return;
        namespace M = DL::Mixer;
        const drumsmodel::UiState &st = *state_;
        FillRound(context, M::kPlate.rect(), 8.0, T.seqBg);
        FillRound(context, M::kTracksPlate.rect(), DL::Pads::kCornerRadius, T.bg);
        if (T.topbarBg.alpha > 0) FillRound(context, M::kTracksPlate.rect(), DL::Pads::kCornerRadius, T.topbarBg);
        for (int engine = 0; engine < drumsmodel::kEngineCount; ++engine) {
            const int output = st.summary.engines[(std::size_t)engine].output;
            DrawOutputChip(context, M::TrackOutput(engine).rect(), TrackOutputLabel(output), output > 0);
            const VSTGUI::CRect eq = M::TrackEq(engine).rect();
            const bool lit = st.summary.engines[(std::size_t)engine].eq.on;
            DrawFlatButtonChrome(context, eq, false, lit);
            DrawChipText(context, "EQ", eq, SystemSemibold(7.2), FlatButtonTextColor(false, lit), 0.4);
        }
        DrawCloseChip(context, M::kClose.rect());
        if (st.MixerEqOpen()) return; // the mixer's EQ covers the rows and the FX
        DrumsPadsPanel::DrawBrowserChip(context, M::kTriggerChip.rect(), st.padTriggerOnPress, /*speaker*/ true, "");
        DrawHeader(context, "LEVEL", M::Header(0).rect(), Fade(T.seqLabels, 0.55));
        for (int fx = 0; fx < oxo::sampler::kFxCount; ++fx) {
            DrawHeader(context, std::string("FX ") + kFxLetters[fx], M::Header(fx + 1).rect(), kFxColors[fx]);
        }
        DrawHeader(context, "OUTPUT", M::kOutputHeader.rect(), Fade(T.seqLabels, 0.55));
        for (int pad = 0; pad < drumsmodel::kPadsPerEngine; ++pad) DrawRow(context, st, pad);
        context->setFillColor(Fade(T.seqGrid, 0.3));
        for (int index = 1; index <= M::kGroupLineCount; ++index) context->drawRect(M::GroupLine(index).rect(), VSTGUI::kDrawFilled);
        context->setFillColor(T.seqGrid);
        context->drawRect(M::kDivider.rect(), VSTGUI::kDrawFilled);
        for (int fx = 0; fx < oxo::sampler::kFxCount; ++fx) DrawFxSection(context, st, fx);
        if (marqueeActive_) {
            const VSTGUI::CRect rect = MarqueeRect();
            context->setFillColor(Fade(T.seqSelection, 0.12));
            context->drawRect(rect, VSTGUI::kDrawFilled);
            context->setFrameColor(T.seqSelection);
            context->setLineWidth(1.0);
            context->drawRect(rect, VSTGUI::kDrawStroked);
        }
    }

    void onMouseDownEvent(VSTGUI::MouseDownEvent &event) override {
        if (state_ == nullptr || !event.buttonState.isLeft()) return;
        namespace M = DL::Mixer;
        const drumsmodel::UiState &st = *state_;
        const VSTGUI::CPoint p = event.mousePosition;
        event.consumed = true;
        for (int engine = 0; engine < drumsmodel::kEngineCount; ++engine) {
            if (M::TrackOutput(engine).contains(p.x, p.y)) {
                if (onOpenTrackOutput) onOpenTrackOutput(engine, M::TrackOutput(engine).rect());
                return;
            }
            if (M::TrackEq(engine).contains(p.x, p.y)) {
                const bool alt = event.modifiers.has(VSTGUI::ModifierKey::Alt);
                if (alt && onToggleTrackEq) onToggleTrackEq(engine);
                else if (!alt && onOpenTrackEq) onOpenTrackEq(engine);
                return;
            }
        }
        if (M::kClose.contains(p.x, p.y)) {
            if (onClose) onClose();
            return;
        }
        if (st.MixerEqOpen()) return; // no rows under the mixer's EQ
        if (M::kTriggerChip.contains(p.x, p.y)) {
            if (onToggleTrigger) onToggleTrigger();
            return;
        }
        if (M::FxEqButton(oxo::sampler::kFxDelay, kDelayFeedbackKnobIndex).contains(p.x, p.y)) {
            const bool alt = event.modifiers.has(VSTGUI::ModifierKey::Alt);
            if (alt && onToggleDelayEq) onToggleDelayEq(st.summary.selectedEngine);
            else if (!alt && onOpenDelayEq) onOpenDelayEq(st.summary.selectedEngine);
            return;
        }
        for (int fx = 0; fx < oxo::sampler::kFxCount; ++fx) {
            if (fx != oxo::sampler::kFxPhaser && M::FxChip(fx, 0).contains(p.x, p.y)) {
                if (onFxChip) onFxChip(fx);
                return;
            }
            if (M::FxChip(fx, FxLevelKnobIndex(fx)).contains(p.x, p.y)) {
                if (onFxMute) onFxMute(fx);
                return;
            }
        }
        for (int stage = 1; stage <= 6; ++stage) {
            if (M::FxStagesCell(oxo::sampler::kFxPhaser, kStagesKnobIndex, stage).contains(p.x, p.y)) {
                if (onSetFxParam) onSetFxParam(oxo::sampler::kFxPhaser, oxo::sampler::kPhaserStages, stage);
                return;
            }
        }
        if (p.x >= M::kDivider.x) return; // the FX area (its knobs are views of their own)
        const bool shift = event.modifiers.has(VSTGUI::ModifierKey::Shift);
        const int pad = M::PadAt(p.x, p.y);
        if (pad >= 0 && !shift) {
            if (M::Output(pad).contains(p.x, p.y)) {
                if (onOpenPadOutput) onOpenPadOutput(pad, M::Output(pad).rect());
                return;
            }
            const int knob = KnobAt(pad, p.x, p.y);
            if (knob >= 0) {
                if (event.clickCount >= 2) {
                    if (onKnobReset) onKnobReset(knob, pad);
                    return;
                }
                gesture_ = Gesture::kKnob;
                knobPad_ = pad;
                dragStart_ = p;
                knobStart_ = st.MixKnobValue(knob, pad);
                if (onKnobBegin) onKnobBegin(knob, pad);
                return;
            }
            const bool mute = M::Mute(pad).contains(p.x, p.y);
            if ((mute || M::Solo(pad).contains(p.x, p.y)) && onToggleBegin) {
                gesture_ = Gesture::kToggle;
                toggleMute_ = mute;
                togglePad_ = pad;
                toggleValue_ = onToggleBegin(pad, mute);
                return;
            }
        }
        // A strip's body / the plate: click (Shift = toggle), Shift-drag = rectangle.
        gesture_ = Gesture::kPress;
        dragStart_ = p;
        dragNow_ = p;
        pressShift_ = shift;
        pressBase_ = st.mixerSelection;
        marqueeActive_ = false;
        if (pad >= 0 && !shift && onPressPad) {
            const Rc cell = M::Cell(pad);
            if (onPressPad(pad, drumsmodel::VelocityForPress(p.y - cell.y, cell.h))) soundingPad_ = pad;
        }
    }

    void onMouseMoveEvent(VSTGUI::MouseMoveEvent &event) override {
        if (state_ == nullptr || gesture_ == Gesture::kNone) return;
        event.consumed = true;
        const VSTGUI::CPoint p = event.mousePosition;
        if (gesture_ == Gesture::kKnob) {
            const int next = (int)std::clamp(std::lround(knobStart_ - (p.y - dragStart_.y) * 0.5), 0L, 100L);
            if (onKnobChange) onKnobChange(knobPad_, next);
            return;
        }
        if (gesture_ == Gesture::kToggle) {
            const int pad = DL::Mixer::PadAt(DL::Mixer::kRowsArea.x, p.y);
            if (pad < 0 || pad == togglePad_) return;
            togglePad_ = pad;
            if (onTogglePaint) onTogglePaint(pad, toggleMute_, toggleValue_);
            return;
        }
        if (!pressShift_) return;
        dragNow_ = p;
        if (!marqueeActive_ && std::max(std::abs(p.x - dragStart_.x), std::abs(p.y - dragStart_.y)) < 3.0) return;
        marqueeActive_ = true;
        const VSTGUI::CRect rect = MarqueeRect();
        std::uint16_t touched = 0;
        for (int pad = 0; pad < drumsmodel::kPadsPerEngine; ++pad) {
            VSTGUI::CRect cell = DL::Mixer::Cell(pad).rect();
            if (cell.rectOverlap(rect)) touched |= (std::uint16_t)(1u << pad);
        }
        if (onSetSelection) onSetSelection((std::uint16_t)(pressBase_ ^ touched), /*finalize*/ false);
        invalid();
    }

    void onMouseUpEvent(VSTGUI::MouseUpEvent &event) override {
        if (gesture_ == Gesture::kNone) return;
        event.consumed = true;
        if (gesture_ == Gesture::kKnob) {
            if (onKnobEnd) onKnobEnd();
        } else if (gesture_ == Gesture::kToggle) {
            if (onToggleEnd) onToggleEnd();
        } else if (marqueeActive_) {
            if (onSetSelection && state_ != nullptr) onSetSelection(state_->mixerSelection, /*finalize*/ true);
        } else {
            const int pad = DL::Mixer::PadAt(dragStart_.x, dragStart_.y);
            if (pad >= 0) { if (onClickPad) onClickPad(pad, pressShift_); }
            else if (!pressShift_ && onSetSelection) onSetSelection(0, /*finalize*/ true);
        }
        EndGesture();
    }

    void onMouseCancelEvent(VSTGUI::MouseCancelEvent &event) override {
        event.consumed = gesture_ != Gesture::kNone;
        if (gesture_ == Gesture::kKnob && onKnobEnd) onKnobEnd();
        if (gesture_ == Gesture::kToggle && onToggleEnd) onToggleEnd();
        EndGesture();
    }

    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (state_ == nullptr || gesture_ != Gesture::kNone || state_->MixerEqOpen()) return;
        const VSTGUI::CPoint p = event.mousePosition;
        const int pad = DL::Mixer::PadAt(p.x, p.y);
        const int knob = pad >= 0 ? KnobAt(pad, p.x, p.y) : -1;
        if (knob < 0) return;
        event.consumed = true;
        const int steps = WheelSteps(WheelNotches(event), 100, event.modifiers.has(VSTGUI::ModifierKey::Shift), wheelRemainder_);
        if (steps != 0 && onKnobNudge) onKnobNudge(knob, pad, steps);
    }

private:
    enum class Gesture { kNone, kPress, kKnob, kToggle };

    // The row knob (0 LEVEL, 1..3 a SEND) under a point of `pad`'s row, -1 = none.
    static int KnobAt(int pad, double x, double y) {
        for (int column = 0; column <= oxo::sampler::kFxCount; ++column) {
            if (DL::Mixer::RowKnob(pad, column).contains(x, y)) return column;
        }
        return -1;
    }

    void EndGesture() {
        if (soundingPad_ >= 0) {
            const int pad = soundingPad_;
            soundingPad_ = -1;
            if (onReleasePad) onReleasePad(pad);
        }
        const bool redraw = marqueeActive_;
        gesture_ = Gesture::kNone;
        marqueeActive_ = false;
        knobPad_ = -1;
        if (redraw) invalid();
    }

    VSTGUI::CRect MarqueeRect() const {
        return VSTGUI::CRect(std::min(dragStart_.x, dragNow_.x), std::min(dragStart_.y, dragNow_.y),
                             std::max(dragStart_.x, dragNow_.x), std::max(dragStart_.y, dragNow_.y));
    }

    // The Simple panel's output chip look: dim on TRACK / MASTER, bright on
    // an individual OUT, faint while Bypass Individual Outputs is on.
    void DrawOutputChip(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, const std::string &label, bool routed) const {
        FillRound(context, rect, 1.8, T.chipBg);
        StrokeRound(context, rect, 1.8, T.chipBorder, 1.0);
        const double alpha = routed ? (bypassIndividualOutputs ? 0.2 : 1.0) : 0.5;
        context->setFont(SystemSemibold(7.2));
        context->setFontColor(Fade(T.chipText, alpha));
        DrawSpacedStringAligned(context, label, rect, 0.7, VSTGUI::kCenterText);
    }

    static void DrawHeader(VSTGUI::CDrawContext *context, const std::string &text, const VSTGUI::CRect &rect,
                           const VSTGUI::CColor &color) {
        context->setFont(SystemSemibold(7.6));
        context->setFontColor(color);
        DrawSpacedStringAligned(context, text, rect, 0.9, VSTGUI::kCenterText);
    }

    void DrawRow(VSTGUI::CDrawContext *context, const drumsmodel::UiState &st, int pad) const {
        namespace M = DL::Mixer;
        const drumsmodel::PadInfo &info = st.summary.Pad(pad);
        const bool selected = st.summary.selectedPad == pad;
        const bool inSelection = st.InMixerSelection(pad);
        const VSTGUI::CRect cell = M::Cell(pad).rect();
        if (selected) {
            context->setFillColor(T.seqRowSelectedBg);
            context->drawRect(cell, VSTGUI::kDrawFilled);
        }
        if (inSelection) {
            context->setFillColor(Fade(T.seqSelection, 0.12));
            context->drawRect(cell, VSTGUI::kDrawFilled);
            context->setFrameColor(T.seqSelection);
            context->setLineWidth(1.0);
            VSTGUI::CRect outline = cell;
            outline.inset(0.5, 0.5);
            context->drawRect(outline, VSTGUI::kDrawStroked);
        }
        context->setFont(selected ? SystemBold(9.5) : SystemSemibold(9.5));
        context->setFontColor(selected ? T.seqRowSelectedFg : Fade(T.seqLabels, info.hasSample ? 1.0 : 0.45));
        VSTGUI::CRect name = M::Name(pad).rect();
        name.left += 6.0;
        const std::string label = info.name.empty() ? "Pad " + std::to_string(pad + 1) : info.name;
        context->drawString(EllipsizedToWidth(context, label, name.getWidth()).c_str(), name, VSTGUI::kLeftText);
        FillRound(context, M::Activity(pad).rect(), 1.0, st.IsSoundingPad(pad) ? T.padActivity : T.padActivityIdle);
        DrawTinyToggle(context, M::Mute(pad).rect(), true, info.mute, true);
        DrawTinyToggle(context, M::Solo(pad).rect(), false, info.solo, true);
        const double knob = std::min(18.0, M::kRowHeight - 4.0);
        DrawMixKnob(context, M::RowKnob(pad, 0).rect(), st.MixLevel(pad), knob, nullptr, st.MixModulation(0, pad));
        for (int fx = 0; fx < oxo::sampler::kFxCount; ++fx) {
            DrawMixKnob(context, M::RowKnob(pad, fx + 1).rect(), st.MixKnobValue(fx + 1, pad), knob, &kFxColors[fx],
                        st.MixModulation(fx + 1, pad));
        }
        const int output = st.MixOutput(pad);
        DrawOutputChip(context, M::Output(pad).rect(), PadOutputLabel(output), output > 0);
    }

    // A section's title bar (FX colour stripe + "FX A - Reverb"), its switch
    // chip and the cross sends' labels; the knobs are the editor's views.
    void DrawFxSection(VSTGUI::CDrawContext *context, const drumsmodel::UiState &st, int fx) const {
        namespace M = DL::Mixer;
        const VSTGUI::CRect title = M::FxTitle(fx).rect();
        FillRound(context, title, 2.0, T.seqButtonBg);
        context->setFillColor(kFxColors[fx]);
        context->drawRect(VSTGUI::CRect(title.left, title.top, title.left + 3.0, title.bottom), VSTGUI::kDrawFilled);
        context->setFont(SystemSemibold(9.5));
        context->setFontColor(T.seqLabels);
        const std::string text = std::string("FX ") + kFxLetters[fx] + " - " + kFxTitles[fx];
        DrawSpacedStringAligned(context, text, VSTGUI::CRect(title.left + 10.0, title.top, title.right, title.bottom), 0.6,
                                VSTGUI::kLeftText);
        const oxo::sampler::KitFxConfig &kit = st.KitFx();
        if (fx == oxo::sampler::kFxReverb) {
            DrawFxChip(context, M::FxChip(fx, 0).rect(), FxValueLabel(fx, oxo::sampler::kReverbType, kit.params[fx][oxo::sampler::kReverbType]), true);
        } else if (fx == oxo::sampler::kFxDelay) {
            DrawFxChip(context, M::FxChip(fx, 0).rect(), "SYNC", kit.params[fx][oxo::sampler::kDelaySync] != 0);
            // FEEDBACK EQ: the track EQ button's look, lit while ON.
            const VSTGUI::CRect eq = M::FxEqButton(fx, kDelayFeedbackKnobIndex).rect();
            DrawFlatButtonChrome(context, eq, false, kit.delayEq.on);
            DrawChipText(context, "EQ", eq, SystemSemibold(7.2), FlatButtonTextColor(false, kit.delayEq.on), 0.4);
        }
        if (fx == oxo::sampler::kFxPhaser) DrawStagesMenu(context, kit.params[fx][oxo::sampler::kPhaserStages]);
        // MUTE over LEVEL: the SYNC chip's look, `mute_active` + accent text while ON.
        {
            const VSTGUI::CRect mute = M::FxChip(fx, FxLevelKnobIndex(fx)).rect();
            if (kit.params[fx][oxo::sampler::kFxParamMute] != 0) {
                FillRound(context, mute, 1.8, T.muteActive);
                StrokeRound(context, mute, 1.8, T.chipBorder, 1.0);
                context->setFont(SystemSemibold(7.2));
                context->setFontColor(T.accentText);
                DrawSpacedStringAligned(context, "MUTE", mute, 0.7, VSTGUI::kCenterText);
            } else {
                DrawFxChip(context, mute, "MUTE", false);
            }
        }
        int slot = 0;
        for (int target = 0; target < oxo::sampler::kFxCount; ++target) {
            if (target == fx) continue;
            context->setFont(SystemSemibold(7.2));
            context->setFontColor(kFxColors[target]);
            DrawSpacedStringAligned(context, std::string("FX ") + kFxLetters[target], M::FxCrossLabel(fx, slot).rect(), 0.6,
                                    VSTGUI::kCenterText);
            ++slot;
        }
    }

    // The phaser's STAGES as a menu (Phazor's 3 x 2 grid): the knob label on
    // top, a cell per stage count, the selected one in the FX colour.
    static void DrawStagesMenu(VSTGUI::CDrawContext *context, int current) {
        namespace M = DL::Mixer;
        const int fx = oxo::sampler::kFxPhaser;
        const Rc knob = M::FxKnob(fx, kStagesKnobIndex);
        context->setFont(SystemSemibold(7.9));
        context->setFontColor(T.knobLabel);
        DrawSpacedStringAligned(context, "STAGES", VSTGUI::CRect(knob.x - 10, knob.y, knob.maxX() + 10, knob.y + 10), 0.9,
                                VSTGUI::kCenterText);
        for (int stage = 1; stage <= 6; ++stage) {
            const VSTGUI::CRect cell = M::FxStagesCell(fx, kStagesKnobIndex, stage).rect();
            const bool lit = stage == current;
            FillRound(context, cell, 1.8, lit ? kFxColors[fx] : T.chipBg);
            StrokeRound(context, cell, 1.8, T.chipBorder, 1.0);
            context->setFont(SystemBold(8.0));
            context->setFontColor(lit ? Hex(0x101012) : Fade(T.chipText, 0.75));
            context->drawString(std::to_string(stage).c_str(), cell, VSTGUI::kCenterText);
        }
    }

    // The sampler's switch chip (CHORUS look): dim label while off.
    static void DrawFxChip(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, const std::string &label, bool lit) {
        FillRound(context, rect, 1.8, T.chipBg);
        StrokeRound(context, rect, 1.8, T.chipBorder, 1.0);
        context->setFont(SystemSemibold(7.2));
        context->setFontColor(Fade(T.chipText, lit ? 1.0 : 0.35));
        DrawSpacedStringAligned(context, label, rect, 0.7, VSTGUI::kCenterText);
    }

    // The scene bar's chip look (mac DrumsSceneChip) with "xmark" before
    // "Close": an 8 pt bold cross, 5 pt gap, the label, centred as a pair.
    static void DrawCloseChip(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect) {
        FillRound(context, rect, T.seqButtonRadius, T.seqButtonBg);
        const std::string label = "Close";
        context->setFont(SystemSemibold(10.0));
        const double textW = context->getStringWidth(label.c_str());
        const double glyph = 7.0, gap = 5.0;
        const double left = rect.left + std::round((rect.getWidth() - glyph - gap - textW) / 2.0);
        const double cy = rect.getCenter().y;
        context->setFrameColor(T.seqButtonText);
        context->setLineWidth(1.5);
        context->setLineStyle(VSTGUI::kLineSolid);
        context->drawLine(VSTGUI::CPoint(left, cy - glyph / 2.0), VSTGUI::CPoint(left + glyph, cy + glyph / 2.0));
        context->drawLine(VSTGUI::CPoint(left, cy + glyph / 2.0), VSTGUI::CPoint(left + glyph, cy - glyph / 2.0));
        context->setFontColor(T.seqButtonText);
        const double x = left + glyph + gap;
        context->drawString(label.c_str(), VSTGUI::CRect(x, rect.top, x + textW + 1.0, rect.bottom), VSTGUI::kLeftText);
    }

    // A row's LEVEL / SEND: the top bar volume knob's chrome (MiniKnob),
    // `d` pt, 0..100 on 280 degrees; a SEND's body in its FX colour (dark
    // pointer), dimmed at 0 so the pads that feed an FX stand out.
    // `modulation` = the lane's live offset: the orange arc just outside the
    // body, from the dial to what the engine plays (Knob's).
    static void DrawMixKnob(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box, int value, double d,
                            const VSTGUI::CColor *tint, int modulation) {
        const VSTGUI::CPoint center = box.getCenter();
        const VSTGUI::CRect dial(center.x - d / 2.0, center.y - d / 2.0, center.x + d / 2.0, center.y + d / 2.0);
        const bool dim = tint != nullptr && value <= 0;
        if (dim) context->setGlobalAlpha(0.4f);
        context->setFillColor(tint != nullptr ? *tint : T.miniKnobBody);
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
        const double t = std::clamp(value, 0, 100) / 100.0;
        {
            VSTGUI::CDrawContext::Transform rotation(*context, VSTGUI::CGraphicsTransform().rotate(-140.0 + 280.0 * t, center));
            const VSTGUI::CRect pointer(center.x - 0.7, dial.top + d * 0.12, center.x + 0.7, dial.top + d * 0.12 + d * 0.25);
            FillRound(context, pointer, 1.0, tint != nullptr ? Hex(0x101012) : T.miniKnobDial);
        }
        if (dim) context->setGlobalAlpha(1.0f);
        const double tModulated = std::clamp(value + modulation, 0, 100) / 100.0;
        if (modulation != 0 && tModulated != t) {
            auto arc = VSTGUI::owned(context->createGraphicsPath());
            if (arc != nullptr) {
                const double r = d / 2.0 + 1.6;
                const VSTGUI::CRect ring(center.x - r, center.y - r, center.x + r, center.y + r);
                const double from = -140.0 + 280.0 * t, to = -140.0 + 280.0 * tModulated;
                arc->addArc(ring, std::min(from, to) - 90.0, std::max(from, to) - 90.0, true);
                context->setFrameColor(T.knobModulation);
                context->setLineWidth(1.4);
                context->setLineStyle(VSTGUI::CLineStyle(VSTGUI::CLineStyle::kLineCapRound));
                context->drawGraphicsPath(arc, VSTGUI::CDrawContext::kPathStroked);
                context->setLineStyle(VSTGUI::kLineSolid);
            }
        }
    }

    const drumsmodel::UiState *state_;
    Gesture gesture_ = Gesture::kNone;
    VSTGUI::CPoint dragStart_;
    VSTGUI::CPoint dragNow_;
    bool pressShift_ = false;
    std::uint16_t pressBase_ = 0;
    bool marqueeActive_ = false;
    int knobPad_ = -1;
    int knobStart_ = 0;
    bool toggleMute_ = true;
    bool toggleValue_ = false;
    int togglePad_ = -1;
    int soundingPad_ = -1;
    double wheelRemainder_ = 0.0;
    std::uint32_t lastSounding_ = 0xFFFFFFFFu;
    int lastLevel_ = -1;
    int lastOutput_ = -1;
    std::array<std::array<int, drumsmodel::UiState::kMixKnobCount>, drumsmodel::kPadsPerEngine> lastModulation_{};
};

} // namespace winui
} // namespace vst3
} // namespace oxo
