#pragma once

// Theme + custom controls for the Windows VSTGUI editor. Colors mirror
// Shared/OxoSampleTheme.swift (OxoTheme) and Shared/Theme.swift (steps) —
// keep the hex values in sync by hand, they are THE design. Header-only,
// compiles on every platform (mac builds it for syntax sanity only; the
// mac editor stays SwiftUI).

#include "OxoWinShortcuts.h"
#include "OxoWinTheme.h"
#include "vstgui/lib/cbitmap.h"
#include "vstgui/lib/ccolor.h"
#include "vstgui/lib/cfont.h"
#include "vstgui/lib/cdrawcontext.h"
#include "vstgui/lib/cgradient.h"
#include "vstgui/lib/cgraphicspath.h"
#include "vstgui/lib/controls/ccontrol.h"
#include "vstgui/lib/controls/ctextlabel.h"
#include "vstgui/lib/controls/icontrollistener.h"
#include "vstgui/lib/cframe.h"
#include "vstgui/lib/cview.h"
#include "vstgui/lib/cvstguitimer.h"
#include "vstgui/lib/events.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace oxo {
namespace vst3 {
namespace winui {

inline VSTGUI::CColor Hex(std::uint32_t rgb, std::uint8_t alpha = 255) {
    return VSTGUI::CColor((std::uint8_t)((rgb >> 16) & 0xFF),
                          (std::uint8_t)((rgb >> 8) & 0xFF),
                          (std::uint8_t)(rgb & 0xFF), alpha);
}

// VSTGUI defaults custom draws to ALIASED, integer-snapped rendering —
// call this first in every draw() or the fractional mac geometry (28.8
// dials, 18.72 dot rings) renders pixelated.
inline void BeginSmoothDraw(VSTGUI::CDrawContext *context) {
    context->setDrawMode(VSTGUI::CDrawMode(VSTGUI::kAntiAliasing | VSTGUI::kNonIntegralMode));
}

// OxoTheme (Shared/OxoSampleTheme.swift)
inline const VSTGUI::CColor kBg           = Hex(0x101113);
inline const VSTGUI::CColor kPanel        = Hex(0x141518);
inline const VSTGUI::CColor kStep         = Hex(0x16181C);
inline const VSTGUI::CColor kStepsStep    = Hex(0x1C1C20); // steps Theme.step
inline const VSTGUI::CColor kText         = Hex(0xD7D9DD);
inline const VSTGUI::CColor kTextLight    = Hex(0x9A9EA5);
inline const VSTGUI::CColor kMuted        = Hex(0x6E7480); // contrast pass, = OxoTheme.muted
inline const VSTGUI::CColor kMutedBright  = Hex(0xA0A5AE);
inline const VSTGUI::CColor kBeige        = Hex(0xBCB6A3); // accent
// SwiftUI `.red`, the armed colour of the Copy / Swap actions.
inline const VSTGUI::CColor kArmedRed     = Hex(0xFF3B30);
// steps Theme.lastStepMarkerColor: the 1px line closing a lane's window.
inline const VSTGUI::CColor kLastStepLine  = Hex(0x78141B);
// steps Theme.accentGlobal (skin globalAccentHex): the accent of the SCENE ROW
// and of anything not scoped to a track. Everything else wears the TRACK accent,
// which comes from the document — never hardcode a track colour.
inline const VSTGUI::CColor kAccentGlobal  = Hex(0xCBCACB);
inline const VSTGUI::CColor kKnobBlue     = Hex(0x64A5B6);
inline const VSTGUI::CColor kKnobGreen    = Hex(0x429984);
inline const VSTGUI::CColor kKnobOrange   = Hex(0xE0A15E);
// OxoTheme.modulation: the sequencer control lanes' indicator (knob arc,
// slider bar, the loop-mode label). Same orange as the LFO knob by design.
inline const VSTGUI::CColor kModulation   = Hex(0xE0A15E);
inline const VSTGUI::CColor kKnobGray     = Hex(0x6E7179);
inline const VSTGUI::CColor kKnobWhite    = Hex(0xBCB6A3);
inline const VSTGUI::CColor kSliderHandle = Hex(0x8DCFD8);
inline const VSTGUI::CColor kSegRed       = Hex(0xFF4A43);
inline const VSTGUI::CColor kMuteActive   = Hex(0xCB585B);
inline const VSTGUI::CColor kSoloActive   = Hex(0xE0D152);
inline const VSTGUI::CColor kLoadBtnRed   = Hex(0xB57071);
inline const VSTGUI::CColor kLoadBtnBlue  = Hex(0x64A5B6);
inline const VSTGUI::CColor kLoadBtnGray  = Hex(0x9EA5A8);
inline const VSTGUI::CColor kBorder       = Hex(0x8A8F98, 26);  // .opacity(0.10)
inline const VSTGUI::CColor kPanelBorder  = Hex(0x8A8F98, 31);  // .opacity(0.12)
inline const VSTGUI::CColor kPanelGroup   = Hex(0x8A8F98, 128); // .opacity(0.50)
inline const VSTGUI::CColor kKnobRim      = Hex(0x101012);      // dial border + pointer
inline const VSTGUI::CColor kKnobDotRing  = Hex(0x7F848B, 77);  // .opacity(0.3)
inline const VSTGUI::CColor kTopBarText   = Hex(0xD0D0D3);
inline const VSTGUI::CColor kTopBarMuted  = Hex(0x6B6B70);
inline const VSTGUI::CColor kTopBarStep   = Hex(0x1C1C20);
inline const VSTGUI::CColor kTopBarBorder = Hex(0x232323);
inline const VSTGUI::CColor kTopBarAccent = Hex(0x607594);
/// mac `OxoTheme.topBarLogoHeight`: height of the OXO logotype in the top bar.
inline constexpr double kTopBarLogoHeight = 18.0;
inline const VSTGUI::CColor kRecButton    = Hex(0x632926);
inline const VSTGUI::CColor kRecButtonBrd = Hex(0x331410);
inline const VSTGUI::CColor kRecChipText  = Hex(0xF2DEDE);
inline const VSTGUI::CColor kSliderLabel  = Hex(0x5FB6C7, 153); // .opacity(0.6)
inline const VSTGUI::CColor kSliderRuler  = Hex(0x8BCFD7);
inline const VSTGUI::CColor kLoadBtnGrayB = Hex(0x697074);
inline const VSTGUI::CColor kLoadBtnRedB  = Hex(0x8E3F40);
inline const VSTGUI::CColor kLoadBtnBlueB = Hex(0x486C88);
inline const VSTGUI::CColor kModelStroke   = Hex(0xCFC19E);
inline const VSTGUI::CColor kMiniKnobBody  = Hex(0x121418);
inline const VSTGUI::CColor kMiniKnobRim   = Hex(0x4A555D);
inline const VSTGUI::CColor kMiniKnobRim2  = Hex(0x20272D);
inline const VSTGUI::CColor kMiniKnobPtr   = Hex(0x8AC8D4);
inline const VSTGUI::CColor kMiniLabel     = Hex(0x8A8F98, 184); // .opacity(0.72)
inline const VSTGUI::CColor kMSActiveText  = Hex(0x111111);
inline const VSTGUI::CColor kMSActiveBrd   = Hex(0x0F1012);
inline const VSTGUI::CColor kLoadDisabled  = Hex(0x76797D);
inline const VSTGUI::CColor kChipBorder    = Hex(0x6E7480, 97);  // muted .opacity(0.38)
inline const VSTGUI::CColor kTrackFill     = Hex(0x060709);
inline const VSTGUI::CColor kTrackLine     = Hex(0x0F1418);
inline const VSTGUI::CColor kHandleBody    = Hex(0x11161A);
inline const VSTGUI::CColor kHandleBorder  = Hex(0x212D3B);
inline const VSTGUI::CColor kSelectPadBrd  = Hex(0x7D7866);
inline const VSTGUI::CColor kSelectPadOn   = Hex(0xD7D0BB);
inline const VSTGUI::CColor kMeterBoxFill  = Hex(0x090A0B);
inline const VSTGUI::CColor kMeterBoxBrd   = Hex(0x2B2D2F);
inline const VSTGUI::CColor kMeterScale    = Hex(0x9CA0A3);
inline const VSTGUI::CColor kMeterTick     = Hex(0x919395);
inline const VSTGUI::CColor kMeterBarOff   = Hex(0x101214);
inline const VSTGUI::CColor kMeterBarBrd   = Hex(0x1D1F21);
inline const VSTGUI::CColor kSegBgOuter    = Hex(0x0A0405);
inline const VSTGUI::CColor kSegBgInner    = Hex(0x180B0B);
inline const VSTGUI::CColor kSegBorder     = Hex(0x1C1212);
inline const VSTGUI::CColor kLedOffFill    = Hex(0x2C0F10);
inline const VSTGUI::CColor kLedOffBorder  = Hex(0x170809);
inline const VSTGUI::CColor kLedOnTop      = Hex(0xFF6F77);
inline const VSTGUI::CColor kLedOnBottom   = Hex(0xC8292F);
inline const VSTGUI::CColor kMidiActivity  = Hex(0x40454D);
inline const VSTGUI::CColor kMidiLearn     = Hex(0x59A7E8); // OxoTheme.midiLearn

// ---- The active theme's palette ---------------------------------------------
//
// ONE mutable palette the PANEL widgets read at draw time (the dialogs keep the
// fixed `k*` constants above, like the mac's modals). `ApplyTheme` copies a
// `wintheme::Theme` in; the editor calls it on theme changes and at the start of
// each of its idle ticks / background draws, so two instances wearing different
// session themes each paint with their own. Member per theme key (camelCase of
// the JSON key) + the 16 knob bodies / dials + the top-bar chip radius.
struct ThemePalette {
    VSTGUI::CColor bg;
    VSTGUI::CColor panelBg;
    VSTGUI::CColor panelBorder;
    VSTGUI::CColor topbarBg;
    VSTGUI::CColor topbarLogo;
    VSTGUI::CColor topbarPlay;
    VSTGUI::CColor topbarText;
    VSTGUI::CColor topbarTextAccent;
    VSTGUI::CColor topbarButtonBg;
    VSTGUI::CColor topbarButtonBorder;
    VSTGUI::CColor topbarButtonText;
    VSTGUI::CColor groupLabel;
    VSTGUI::CColor knobRing;
    VSTGUI::CColor knobOuterRing;
    VSTGUI::CColor knobTicks;
    VSTGUI::CColor knobLabel;
    VSTGUI::CColor knobModulation;
    VSTGUI::CColor miniKnobBody;
    VSTGUI::CColor miniKnobBorder;
    VSTGUI::CColor miniKnobDial;
    VSTGUI::CColor miniKnobLabel;
    VSTGUI::CColor chipBg;
    VSTGUI::CColor chipBorder;
    VSTGUI::CColor chipText;
    VSTGUI::CColor inputChipBorder;
    VSTGUI::CColor inputChipDot;
    VSTGUI::CColor inputChipOn;
    VSTGUI::CColor inputChipTextOn;
    VSTGUI::CColor inputChipTextOff;
    VSTGUI::CColor buttonBg;
    VSTGUI::CColor buttonText;
    VSTGUI::CColor buttonPressedBg;
    VSTGUI::CColor buttonPressedText;
    VSTGUI::CColor buttonLitBg;
    VSTGUI::CColor buttonLitText;
    VSTGUI::CColor muteActive;
    VSTGUI::CColor soloActive;
    VSTGUI::CColor recDot;
    VSTGUI::CColor meterOff;
    VSTGUI::CColor meterLow;
    VSTGUI::CColor meterMid;
    VSTGUI::CColor meterHigh;
    VSTGUI::CColor segBg;
    VSTGUI::CColor segBorder;
    VSTGUI::CColor segText;
    VSTGUI::CColor waveBg;
    VSTGUI::CColor waveBgSelected;
    VSTGUI::CColor waveFg;
    VSTGUI::CColor waveFgSelected;
    VSTGUI::CColor waveCenterLine;
    VSTGUI::CColor waveTrim;
    VSTGUI::CColor wavePlayPoints;
    VSTGUI::CColor waveVoicePlayhead;
    VSTGUI::CColor waveInfoLabel;
    VSTGUI::CColor waveInfoValue;
    VSTGUI::CColor waveSampleName;
    VSTGUI::CColor sliderTrack;
    VSTGUI::CColor sliderTrackLine;
    VSTGUI::CColor sliderTrackBorder;
    VSTGUI::CColor sliderHandle;
    VSTGUI::CColor sliderHandleBorder;
    VSTGUI::CColor sliderLed;
    VSTGUI::CColor sliderRuler;
    // OXO DRUMS: the Drums panels' keys (Shared/OxoKnobTheme.swift).
    VSTGUI::CColor accent;
    VSTGUI::CColor accentText;
    VSTGUI::CColor browserBg;
    VSTGUI::CColor browserText;
    VSTGUI::CColor browserLine;
    VSTGUI::CColor seqBg;
    VSTGUI::CColor seqGrid;
    VSTGUI::CColor seqStepActive;
    VSTGUI::CColor seqLaneEvent;
    VSTGUI::CColor seqLastStep;
    VSTGUI::CColor seqSelection;
    VSTGUI::CColor seqLabels;
    VSTGUI::CColor seqPlayheadBg;
    VSTGUI::CColor seqRowSelectedBg;
    VSTGUI::CColor seqRowSelectedFg;
    VSTGUI::CColor seqButtonBg;
    VSTGUI::CColor seqButtonText;
    VSTGUI::CColor padBg;
    VSTGUI::CColor padBorder;
    VSTGUI::CColor padLabel;
    VSTGUI::CColor padSelectedBg;
    VSTGUI::CColor padSelectedLabel;
    VSTGUI::CColor padActivity;
    VSTGUI::CColor padActivityIdle;
    // Big knob bodies / dials, by wintheme::ThemedKnob.
    VSTGUI::CColor knobBody[(std::size_t)wintheme::ThemedKnob::Count];
    VSTGUI::CColor knobDial[(std::size_t)wintheme::ThemedKnob::Count];
    double buttonRadius = wintheme::kButtonRadiusDefault;
    double topbarButtonRadius = wintheme::kTopbarButtonRadiusDefault;
    double seqButtonRadius = wintheme::kSeqButtonRadiusDefault;
    // OXO DRUMS: dialog / menu chrome derived from the theme (mac
    // `OxoKnobTheme.dialog*`): every dialog, menu and dropdown wears the
    // BROWSER's look — `browser_bg` composited over `bg` (opaque, a dialog
    // floats over everything), its text, the sequencer chips for plain
    // buttons, `accent` for the selection / confirm button.
    VSTGUI::CColor dialogBg;
    VSTGUI::CColor dialogText;
    VSTGUI::CColor dialogMutedText;
    VSTGUI::CColor dialogLine;
    VSTGUI::CColor dialogBorder;
    VSTGUI::CColor dialogFieldBg;
    VSTGUI::CColor dialogButtonBg;
    VSTGUI::CColor dialogButtonText;
    VSTGUI::CColor dialogAccent;
    VSTGUI::CColor dialogAccentText;
    // The audio editor's own nested palette (OxoWinAudioEditor.h reads it).
    std::array<VSTGUI::CColor, wintheme::kAudioEditorColorCount> audioEditor{};
    const VSTGUI::CColor &ae(wintheme::AudioEditorColor element) const {
        return audioEditor[(std::size_t)element];
    }
    // The EQ dialog's nested palette (OxoWinEq.h reads it).
    std::array<VSTGUI::CColor, wintheme::kEqColorCount> eq{};
    const VSTGUI::CColor &eqc(wintheme::EqColor element) const {
        return eq[(std::size_t)element];
    }

    VSTGUI::CColor &operator[](wintheme::ThemeColor element) {
        VSTGUI::CColor *first = &bg;
        return first[(int)element];
    }
    const VSTGUI::CColor &operator[](wintheme::ThemeColor element) const {
        const VSTGUI::CColor *first = &bg;
        return first[(int)element];
    }
};
static_assert(offsetof(ThemePalette, padActivityIdle) == offsetof(ThemePalette, bg) + ((std::size_t)wintheme::ThemeColor::Count - 1) * sizeof(VSTGUI::CColor),
              "ThemePalette colour members must be contiguous and in ThemeColor order");

// RGB scaled by `factor` (< 1 darker, > 1 lighter), alpha kept — the theme's
// derived shades (LED gradient bottom, 7-seg edge, meter bar top).
inline VSTGUI::CColor ShadedColor(VSTGUI::CColor color, double factor) {
    const auto channel = [&](std::uint8_t value) {
        return (std::uint8_t)std::clamp((int)std::lround(value * factor), 0, 255);
    };
    return VSTGUI::CColor(channel(color.red), channel(color.green), channel(color.blue), color.alpha);
}

inline VSTGUI::CColor RGBA(std::uint32_t rgba) {
    return VSTGUI::CColor((std::uint8_t)((rgba >> 24) & 0xFF), (std::uint8_t)((rgba >> 16) & 0xFF),
                          (std::uint8_t)((rgba >> 8) & 0xFF), (std::uint8_t)(rgba & 0xFF));
}

// Colour with an extra opacity factor applied (SwiftUI's .opacity() on an
// already-translucent token multiplies, it does not replace).
inline VSTGUI::CColor Fade(VSTGUI::CColor color, double opacity) {
    color.alpha = (std::uint8_t)std::lround(std::clamp(color.alpha * opacity, 0.0, 255.0));
    return color;
}

// Same colour forced opaque (mac `opaqueColor`: chrome that must hide what
// is under it).
inline VSTGUI::CColor Opaque(VSTGUI::CColor color) {
    color.alpha = 255;
    return color;
}

inline ThemePalette MakePalette(const wintheme::Theme &theme) {
    ThemePalette palette;
    for (std::size_t i = 0; i < (std::size_t)wintheme::ThemeColor::Count; ++i) {
        palette[(wintheme::ThemeColor)i] = RGBA(theme.colors[i]);
    }
    for (std::size_t i = 0; i < (std::size_t)wintheme::ThemedKnob::Count; ++i) {
        palette.knobBody[i] = Hex(theme.body((wintheme::ThemedKnob)i));
        palette.knobDial[i] = Hex(theme.dial((wintheme::ThemedKnob)i));
    }
    palette.buttonRadius = theme.buttonRadius;
    palette.topbarButtonRadius = theme.topbarButtonRadius;
    palette.seqButtonRadius = theme.seqButtonRadius;
    // Dialog chrome (mac `OxoKnobTheme.dialog*`).
    palette.dialogBg = Opaque(RGBA(wintheme::Composite(theme.rgba(wintheme::ThemeColor::browserBg), theme.rgba(wintheme::ThemeColor::bg))));
    palette.dialogText = palette.browserText;
    palette.dialogMutedText = Fade(palette.browserText, 0.6);
    palette.dialogLine = palette.browserLine;
    palette.dialogBorder = Fade(RGBA(wintheme::ContrastRGBA(theme.rgba(wintheme::ThemeColor::browserBg))), 0.16);
    palette.dialogFieldBg = Opaque(palette.bg);
    palette.dialogButtonBg = palette.seqButtonBg;
    palette.dialogButtonText = palette.seqButtonText;
    palette.dialogAccent = palette.accent;
    palette.dialogAccentText = palette.accentText;
    for (std::size_t i = 0; i < wintheme::kAudioEditorColorCount; ++i) {
        palette.audioEditor[i] = RGBA(theme.audioEditor[i]);
    }
    for (std::size_t i = 0; i < wintheme::kEqColorCount; ++i) {
        palette.eq[i] = RGBA(theme.eq[i]);
    }
    return palette;
}

inline ThemePalette T = MakePalette(wintheme::BuiltinDefault());
inline void ApplyTheme(const wintheme::Theme &theme) { T = MakePalette(theme); }

// Family names of the bundled TTFs (Resources/Fonts, VSTGUI's Win32
// custom-font scan picks them up). Falls back to the system font when the
// family is unavailable (e.g. compiling/running the frame on mac).
inline VSTGUI::SharedPointer<VSTGUI::CFontDesc> Michroma(double size) {
    return VSTGUI::makeOwned<VSTGUI::CFontDesc>("Michroma", size);
}
inline VSTGUI::SharedPointer<VSTGUI::CFontDesc> Dseg7(double size) {
    return VSTGUI::makeOwned<VSTGUI::CFontDesc>("DSEG7 Classic", size);
}
// Segoe UI is HINTED, and its hinting only lands on INTEGRAL pixel sizes: the
// transcribed mac sizes are mostly fractional (7.2, 8.6, 11.6, 14.4 ...), which
// at zoom 1 puts every stem between two pixel columns and costs more sharpness
// than the 0.5pt of fidelity being protected. Snap them. Nearest, not ceil, so
// the drift stays under half a point and no dialog row overflows.
// LIMIT: what has to be integral is size * zoom, and the helper cannot see the
// zoom, so this only holds at the sizes that matter most (1.0 and the integral
// DPI factors). The bundled TTFs (Michroma / DSEG7) are left alone: unhinted
// display faces, and the title plate is positioned from its own text-path
// bounding box, so a size nudge moves geometry.
// WIN32 only — the mac keeps the transcribed sizes exactly.
inline double SnapFontSize(double size) {
#if defined(_WIN32) || defined(__linux__)
    return std::round(size);
#else
    return size;
#endif
}
// The mac knob/group labels use the SYSTEM font (semibold), not Michroma —
// Segoe UI Semibold is the Windows equivalent (ships with Windows).
inline VSTGUI::SharedPointer<VSTGUI::CFontDesc> SystemSemibold(double size) {
#if defined(__linux__)
    return VSTGUI::makeOwned<VSTGUI::CFontDesc>("sans-serif", SnapFontSize(size));
#else
    return VSTGUI::makeOwned<VSTGUI::CFontDesc>("Segoe UI Semibold", SnapFontSize(size));
#endif
}
// .weight(.bold) labels (MUTE/SOLO, COPY/CLEAR/LOAD/SAVE, slider labels).
inline VSTGUI::SharedPointer<VSTGUI::CFontDesc> SystemBold(double size) {
#if defined(__linux__)
    return VSTGUI::makeOwned<VSTGUI::CFontDesc>("sans-serif", SnapFontSize(size),
                                                VSTGUI::kBoldFace);
#else
    return VSTGUI::makeOwned<VSTGUI::CFontDesc>("Segoe UI", SnapFontSize(size),
                                                VSTGUI::kBoldFace);
#endif
}
// .weight(.regular) — dialog body text (the preset browser's rows).
inline VSTGUI::SharedPointer<VSTGUI::CFontDesc> SystemNormal(double size) {
#if defined(__linux__)
    return VSTGUI::makeOwned<VSTGUI::CFontDesc>("sans-serif", SnapFontSize(size));
#else
    return VSTGUI::makeOwned<VSTGUI::CFontDesc>("Segoe UI", SnapFontSize(size));
#endif
}

// SwiftUI .lineLimit(1) equivalent: drawString hard-clips at the cell edge,
// which cannot say "there is more" — trim the text to `width` and append an
// ellipsis instead (the mac's browser rows truncate this way). Cuts only at
// UTF-8 code-point boundaries; the font must already be set on the context.
inline std::string EllipsizedToWidth(VSTGUI::CDrawContext *context, const std::string &text,
                                     double width) {
    if (text.empty() || context->getStringWidth(text.c_str()) <= width) return text;
    static constexpr const char *kEllipsis = "\xE2\x80\xA6";  // U+2026
    // Code-point start offsets; binary-search the longest prefix whose
    // "prefix…" fits (glyph width grows monotonically with the prefix).
    std::vector<std::size_t> cuts;
    for (std::size_t b = 0; b < text.size(); ++b)
        if (((unsigned char)text[b] & 0xC0) != 0x80) cuts.push_back(b);
    std::size_t best = 0, lo = 0, hi = cuts.size();
    while (lo < hi) {
        const std::size_t mid = lo + (hi - lo) / 2;
        const std::string candidate = text.substr(0, cuts[mid]) + kEllipsis;
        if (context->getStringWidth(candidate.c_str()) <= width) {
            best = cuts[mid];
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return text.substr(0, best) + kEllipsis;
}

// SwiftUI .kerning() equivalent: draw per-character with an extra advance.
// Centered inside `rect`.
// Width of a kerned string (the font must already be set on the context).
inline double SpacedStringWidth(VSTGUI::CDrawContext *context, const std::string &text,
                                double kerning) {
    if (text.empty()) return 0.0;
    double total = -kerning;
    for (char c : text) {
        const char piece[2] = {c, 0};
        total += context->getStringWidth(piece) + kerning;
    }
    return total;
}

inline void DrawSpacedString(VSTGUI::CDrawContext *context, const std::string &text,
                             const VSTGUI::CRect &rect, double kerning) {
    if (text.empty()) return;
    double total = -kerning;
    for (char c : text) {
        const char piece[2] = {c, 0};
        total += context->getStringWidth(piece) + kerning;
    }
    double x = rect.left + (rect.getWidth() - total) / 2.0;
    for (char c : text) {
        const char piece[2] = {c, 0};
        const double w = context->getStringWidth(piece);
        context->drawString(piece, VSTGUI::CRect(x, rect.top, x + w, rect.bottom),
                            VSTGUI::kLeftText);
        x += w + kerning;
    }
}

// Same, honouring a horizontal alignment (the design's left-aligned kerned
// labels: START / END / LOOP, the preset name row).
inline void DrawSpacedStringAligned(VSTGUI::CDrawContext *context, const std::string &text,
                                    const VSTGUI::CRect &rect, double kerning,
                                    VSTGUI::CHoriTxtAlign align) {
    if (text.empty()) return;
    if (align == VSTGUI::kCenterText) {
        DrawSpacedString(context, text, rect, kerning);
        return;
    }
    double total = -kerning;
    for (char c : text) {
        const char piece[2] = {c, 0};
        total += context->getStringWidth(piece) + kerning;
    }
    double x = align == VSTGUI::kRightText ? rect.right - total : rect.left;
    for (char c : text) {
        const char piece[2] = {c, 0};
        const double w = context->getStringWidth(piece);
        context->drawString(piece, VSTGUI::CRect(x, rect.top, x + w, rect.bottom),
                            VSTGUI::kLeftText);
        x += w + kerning;
    }
}

// --- Mouse wheel (OxoControlFeel) -------------------------------------------
// The mac's law: a full min->max sweep is `knobFullRangeTravel * 3` = 720
// scroll points, halved again for a normal wheel (`oxoNormalWheelSlowFactor`)
// and slowed to a sixth with SHIFT (`oxoShiftPrecisionWheelFactor`) — a wheel
// is meant to trim a value, not throw it.
//
// VSTGUI reports a NOTCH (1.0 per detent) where the mac counts points, so a
// notch is taken as 30 points, three lines' worth: a full sweep is then 24
// notches, or 72 while SHIFT is held. A PRECISE device (trackpad) reports
// pixels x 0.1 instead, so its deltas convert to notches by /3. Sub-step motion
// accumulates in `remainder` so slow scrolling still moves the value.
inline int WheelSteps(double notches, int span, bool shift, double &remainder) {
    if (span <= 0) return 0;
    const double slowFactor = shift ? 6.0 : 2.0;
    const double stepsPerNotch = (double)span / 720.0 / slowFactor * 30.0;
    const double raw = notches * stepsPerNotch + remainder;
    const double whole = std::trunc(raw);
    remainder = raw - whole;
    return (int)whole;
}

// PRESS SEMANTICS, shared by every button in this editor: a CLICK is mouse DOWN
// followed by mouse UP inside the SAME zone. A press dragged out of the button
// is cancelled (and re-arms if the pointer comes back), and while it is held the
// button wears its ACTIVE look, so a press is visible before it fires. VSTGUI
// gives no button class with this behaviour, and the previous fire-on-down meant
// a mis-aimed click could not be taken back and nothing acknowledged the press.
//
// `pressed` is the caller's own flag (drawn by its `draw`), and every setter
// invalidates only on a real change, so a held button does not repaint per
// mouse-move event.
inline bool SetPressedState(VSTGUI::CView *view, bool &pressed, bool next) {
    if (pressed == next) return false;
    pressed = next;
    view->invalid();
    return true;
}

// Monotonic milliseconds, for the hand-rolled click counting: VSTGUI reports
// double clicks but never triples, and a dialog's "same row twice" rule needs
// the timestamp anyway.
inline double SteadyNowMs() {
    return (double)std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

// Wheel deltas in NOTCHES, whatever the device reports.
inline double WheelNotches(const VSTGUI::MouseWheelEvent &event) {
    return (event.flags & VSTGUI::MouseWheelEvent::PreciseDeltas) ? event.deltaY / 3.0
                                                                  : event.deltaY;
}

// Every integer CControl in this file holds its value in `value` between
// getMin() and getMax(), so one helper drives them all. `onMouseWheelEvent` is
// the live API — `onWheel` only still runs while VSTGUI is built with its
// deprecated methods enabled, which is not something to rely on.
inline void ApplyWheelToValue(VSTGUI::CControl *control, VSTGUI::MouseWheelEvent &event,
                              double &remainder) {
    if (event.deltaY == 0.0) return;
    event.consumed = true; // ours even when the motion only banks in `remainder`
    const int span = (int)std::lround(control->getMax() - control->getMin());
    const int steps = WheelSteps(WheelNotches(event), span,
                                 event.modifiers.has(VSTGUI::ModifierKey::Shift), remainder);
    if (steps == 0) return;
    const int current = (int)std::lround(control->getValue());
    const int next = (int)std::clamp((double)(current + steps), (double)control->getMin(),
                                     (double)control->getMax());
    if (next == current) return;
    control->setValue((float)next);
    control->invalid();
    control->valueChanged();
}

// The last-changed READOUT of a value control (mac `onValueChanged` fired
// with the CURRENT value on press and after a pointer dwell —
// `oxoHoverReadout`): the editor implements this next to IControlListener
// and shows the control's value WITHOUT editing anything.
class IReadoutListener {
public:
    virtual ~IReadoutListener() = default;
    virtual void controlReadout(VSTGUI::CControl *control) = 0;
};

// Multi-pad override hooks for Knob / MiniKnob / GainField: returns true when
// the editor handled the double-click reset or wheel nudge across the multi-pad
// selection (even if the focused pad is already at default or a clamp edge).
class IMultiPadControlListener {
public:
    virtual ~IMultiPadControlListener() = default;
    virtual bool controlDoubleClickReset(VSTGUI::CControl *control, int defaultValue) = 0;
    virtual bool controlWheelNudge(VSTGUI::CControl *control, int steps) = 0;
};

// Mixin for the value controls: `readoutNow` on a press, `hoverBegan` arms
// a one-shot timer (`kHoverDelayMs`, the mac's 0.5 s) that `hoverEnded`
// cancels. Mouse only — a touch never hovers.
class HoverReadout {
public:
    static constexpr std::uint32_t kHoverDelayMs = 500;

protected:
    void readoutNow(VSTGUI::CControl *control) {
        hoverTimer_ = nullptr;
        if (auto *listener = dynamic_cast<IReadoutListener *>(control->getListener())) {
            listener->controlReadout(control);
        }
    }
    void hoverBegan(VSTGUI::CControl *control) {
        hoverTimer_ = VSTGUI::makeOwned<VSTGUI::CVSTGUITimer>(
            [this, control](VSTGUI::CVSTGUITimer *timer) {
                timer->stop();
                readoutNow(control);
            },
            kHoverDelayMs, true);
    }
    void hoverEnded() { hoverTimer_ = nullptr; }

private:
    VSTGUI::SharedPointer<VSTGUI::CVSTGUITimer> hoverTimer_;
};

// HoverReadout's dwell for a knob DRAWN inside a bigger view (the scene
// bar's swing, the lane's SMOOTH): `update(inside, fire)` per pointer move
// arms the one-shot on entering the knob, leaving cancels it.
class HoverDwell {
public:
    void update(bool inside, std::function<void()> fire) {
        if (inside == inside_) return;
        inside_ = inside;
        timer_ = nullptr;
        if (!inside) return;
        timer_ = VSTGUI::makeOwned<VSTGUI::CVSTGUITimer>(
            [fire](VSTGUI::CVSTGUITimer *timer) {
                timer->stop();
                fire();
            },
            HoverReadout::kHoverDelayMs, true);
    }
    void cancel() {
        inside_ = false;
        timer_ = nullptr;
    }

private:
    bool inside_ = false;
    VSTGUI::SharedPointer<VSTGUI::CVSTGUITimer> timer_;
};

// --- Rounded-rect helpers (every chip in the design is one of these) --------
inline void FillRound(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect,
                      double radius, const VSTGUI::CColor &color) {
    auto path = VSTGUI::owned(context->createRoundRectGraphicsPath(rect, radius));
    if (path == nullptr) return;
    context->setFillColor(color);
    context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathFilled);
}

// SwiftUI's strokeBorder draws INSIDE the shape; VSTGUI strokes centred on the
// path, hence the half-width inset.
inline void StrokeRound(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect,
                        double radius, const VSTGUI::CColor &color, double width = 1.0) {
    VSTGUI::CRect inner = rect;
    inner.inset(width / 2.0, width / 2.0);
    auto path = VSTGUI::owned(context->createRoundRectGraphicsPath(inner, radius));
    if (path == nullptr) return;
    context->setFrameColor(color);
    context->setLineWidth(width);
    context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
}

// Centered single-line text, optionally with SwiftUI-style kerning.
inline void DrawChipText(VSTGUI::CDrawContext *context, const std::string &text,
                         const VSTGUI::CRect &rect,
                         VSTGUI::SharedPointer<VSTGUI::CFontDesc> font,
                         const VSTGUI::CColor &color, double kerning = 0.0) {
    context->setFont(font);
    context->setFontColor(color);
    if (kerning > 0.0) {
        DrawSpacedString(context, text, rect, kerning);
    } else {
        context->drawString(text.c_str(), rect);
    }
}

// Vertical two-stop gradient fill (SwiftUI LinearGradient top -> bottom).
inline void FillVerticalGradient(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect,
                                 double radius, const VSTGUI::CColor &top,
                                 const VSTGUI::CColor &bottom) {
    auto path = VSTGUI::owned(context->createRoundRectGraphicsPath(rect, radius));
    auto gradient = VSTGUI::owned(VSTGUI::CGradient::create(0.0, 1.0, top, bottom));
    if (path == nullptr || gradient == nullptr) return;
    context->fillLinearGradient(path, *gradient, VSTGUI::CPoint(rect.left, rect.top),
                                VSTGUI::CPoint(rect.left, rect.bottom));
}

// Flat rounded panel (OxoTheme.panel + panelBorder).
class Panel : public VSTGUI::CView {
public:
    // Radius: OxoL.panelCornerRadius (8) for the sampler panel, the steps
    // Theme's own value for the sequencer one.
    // `border`: BOTH plates wear `panel_border` (mac DrumsStepsSection strokes
    // the same key; `steps_border` stays the sequencer's inner chrome). Read at
    // build time like every copied colour (a theme change rebuilds the views).
    explicit Panel(const VSTGUI::CRect &size, double radius = 8.0,
                   VSTGUI::CColor border = T.panelBorder)
        : VSTGUI::CView(size), radius_(radius), border_(border) {
        setMouseEnabled(false);
    }
    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        const VSTGUI::CRect r = getViewSize();
        // `panel_bg` as is: its alpha is the theme's only plate opacity control.
        FillRound(context, r, radius_, T.panelBg);
        StrokeRound(context, r, radius_, border_);
        setDirty(false);
    }

private:
    double radius_;
    VSTGUI::CColor border_;
};

// The canvas floor, at frame index 0: the theme's `bg` and, when the theme
// carries one, its background image — fit to the canvas WIDTH, top-aligned,
// centred (cropped) when the fitted height exceeds the canvas — like the mac's
// `OxoBackgroundImageView` over the whole viewport. Then the top bar strip in
// `topbar_bg` (transparent in the default theme).
//
// Drawn first on every repaint (a full-canvas view intersects every dirty
// rect), so `onBeforeDraw` is where THIS editor makes its own theme the
// palette (`ApplyTheme`) before the widgets above it read `T`: two instances
// wearing different session themes each paint with their own.
class Background : public VSTGUI::CView {
public:
    explicit Background(const VSTGUI::CRect &size, double topbarHeight)
        : VSTGUI::CView(size), topbarHeight_(topbarHeight) {
        setMouseEnabled(false);
    }

    std::function<void()> onBeforeDraw;

    void setBitmap(VSTGUI::SharedPointer<VSTGUI::CBitmap> bitmap) {
        bitmap_ = std::move(bitmap);
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        if (onBeforeDraw) onBeforeDraw();
        BeginSmoothDraw(context);
        const VSTGUI::CRect r = getViewSize();
        context->setFillColor(T.bg);
        context->drawRect(r, VSTGUI::kDrawFilled);
        if (bitmap_ != nullptr && bitmap_->getWidth() > 0.0 && bitmap_->getHeight() > 0.0) {
            const double scale = r.getWidth() / bitmap_->getWidth();
            const double fittedHeight = bitmap_->getHeight() * scale;
            const double top = fittedHeight > r.getHeight()
                                   ? r.top + (r.getHeight() - fittedHeight) / 2.0
                                   : r.top;
            VSTGUI::CRect previousClip;
            context->getClipRect(previousClip);
            VSTGUI::CRect clip = r;
            clip.bound(previousClip);
            context->setClipRect(clip);
            {
                VSTGUI::CDrawContext::Transform transform(
                    *context, VSTGUI::CGraphicsTransform().scale(scale, scale).translate(r.left, top));
                context->drawBitmap(bitmap_, VSTGUI::CRect(0.0, 0.0, bitmap_->getWidth(),
                                                          bitmap_->getHeight()));
            }
            context->setClipRect(previousClip);
        }
        if (T.topbarBg.alpha > 0) {
            context->setFillColor(T.topbarBg);
            context->drawRect(VSTGUI::CRect(r.left, r.top, r.right, r.top + topbarHeight_),
                              VSTGUI::kDrawFilled);
        }
        setDirty(false);
    }

    CLASS_METHODS(Background, VSTGUI::CView)

private:
    double topbarHeight_;
    VSTGUI::SharedPointer<VSTGUI::CBitmap> bitmap_;
};

// UNDO / REDO, the mac's `arrow.uturn.backward` / `.forward` (SF Symbols):
// a U-TURN, not a circular arc — a tail along the bottom, a 180 degree turn on
// the far side, then the top line ending in a solid head that points the way
// the action goes. ONE routine for both places that draw it (the top bar chip
// and the EDIT dialog's header), which is what keeps them identical.
//
// Geometry in the 12pt box the top bar hands over: turn radius 3.6, the head
// 4.4 long and 3.2 tall, tail 3 past the turn.
inline void DrawUturnArrow(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box, bool back,
                           const VSTGUI::CColor &color, double lineWidth = 1.5) {
    const double radius = std::min(3.6, box.getHeight() / 3.0);
    const double headLength = 4.4;
    const double headHalf = 3.2;
    // The head sits on the NEAR side, the turn on the FAR one; `dir` points
    // from the head towards the turn.
    const double dir = back ? 1.0 : -1.0;
    const double nearX = back ? box.left : box.right;
    const double farX = (back ? box.right : box.left) - dir * radius;
    const double topY = box.top + headHalf * 0.5;
    const double bottomY = topY + radius * 2.0;
    auto path = VSTGUI::owned(context->createGraphicsPath());
    if (path == nullptr) return;
    // Tail along the bottom, the 180 degree turn on the far side, then the top
    // line the head caps. The arc box is the turn's whole circle; the sweep runs
    // bottom -> far side -> top, which is counter-clockwise turning back and
    // clockwise turning forward.
    path->beginSubpath(VSTGUI::CPoint(farX - dir * 3.0, bottomY));
    path->addLine(VSTGUI::CPoint(farX, bottomY));
    const VSTGUI::CRect arcBox(farX - radius, topY, farX + radius, bottomY);
    path->addArc(arcBox, 90.0, back ? -90.0 : 270.0, !back);
    path->addLine(VSTGUI::CPoint(nearX + dir * headLength, topY));
    context->setFrameColor(color);
    context->setLineWidth(lineWidth);
    context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
    auto head = VSTGUI::owned(context->createGraphicsPath());
    if (head == nullptr) return;
    head->beginSubpath(VSTGUI::CPoint(nearX, topY));
    head->addLine(VSTGUI::CPoint(nearX + dir * headLength, topY - headHalf));
    head->addLine(VSTGUI::CPoint(nearX + dir * headLength, topY + headHalf));
    head->closeSubpath();
    context->setFillColor(color);
    context->drawGraphicsPath(head, VSTGUI::CDrawContext::kPathFilled);
}

// 1px rule (the panel's row divider and the three vertical main dividers).
class Rule : public VSTGUI::CView {
public:
    explicit Rule(const VSTGUI::CRect &size, VSTGUI::CColor color = T.panelBorder)
        : VSTGUI::CView(size), color_(color) {
        setMouseEnabled(false);
    }
    void draw(VSTGUI::CDrawContext *context) override {
        context->setFillColor(color_);
        context->drawRect(getViewSize(), VSTGUI::kDrawFilled);
        setDirty(false);
    }

private:
    VSTGUI::CColor color_;
};

// The mac knob, transcribed 1:1 from Shared/OxoSampleControls.swift
// (OxoKnob, "28.8pt, CSS .knob-dial") + OxoL.Controls.knobCellSize. The
// view is the 33x46.8 cell WIDENED to 42x48 so the 18.72-radius dot ring is
// not clipped (SwiftUI overflows its frame; VSTGUI clips) — the cell's
// design x maps to local x 4.5. Label (system semibold 7.9, kerning 0.9,
// OxoTheme.muted) + 8 gap + 28.8 dial; dots 0x7F848B@0.3 on radius 18.72;
// body = color fill, 2.4 inner rim + 1px outer border; pointer 1.6x7.2
// rounded rect 4.0 below the dial top; travel -140..+140 deg; drag feel =
// 240px full range (OxoControlFeel.knobFullRangeTravel).
// NOT ported yet: double-tap reset.
class Knob : public VSTGUI::CControl, public HoverReadout {
public:
    static constexpr double kOverflowInset = 4.5; // view is cell rect grown by this
    static constexpr double kCellW = 33.0;
    static constexpr double kLabelH = 10.0;
    static constexpr double kLabelGap = 8.0;
    static constexpr double kDialD = 28.8;
    static constexpr double kDotRadius = 18.0 * 1.04;
    static constexpr double kFullRangeTravel = 240.0;

    Knob(const VSTGUI::CRect &size, VSTGUI::IControlListener *listener,
         std::int32_t tag, float minValue, float maxValue, VSTGUI::CColor color,
         VSTGUI::CColor pointerColor, const std::string &label, int markerCount = 11)
        : VSTGUI::CControl(size, listener, tag), color_(color), pointer_(pointerColor),
          label_(label), markerCount_(markerCount < 2 ? 2 : markerCount) {
        setMin(minValue);
        setMax(maxValue);
        value = minValue;
    }

    // Sequencer control-lane offset in the KNOB'S OWN UNITS. The dial never
    // moves — the preset value is what the user set — an orange arc from the
    // dial position to the modulated one shows what the engine plays. 0 = none.
    void setModulation(int modulation) {
        if (modulation_ == modulation) return;
        modulation_ = modulation;
        invalid();
    }

    // Inert-but-visible states (mac: DELAY in FREE phase mode, MONITOR in
    // RESAMPLE): opacity 0.35/0.45 and no hit testing.
    void setDimmed(bool dimmed, double opacity = 0.35) {
        if (dimmed_ == dimmed) return;
        dimmed_ = dimmed;
        dimmedOpacity_ = opacity;
        invalid();
    }
    // A label that changes with the model (the filter ENV knob reads its
    // envelope source: ENV1 / ENV2 / -ENV2); underlined = the label itself is
    // a button (mac `labelUnderlined`).
    void setLabel(const std::string &label, bool underlined) {
        if (label_ == label && labelUnderlined_ == underlined) return;
        label_ = label;
        labelUnderlined_ = underlined;
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        if (dimmed_) context->setGlobalAlpha((float)dimmedOpacity_);
        const VSTGUI::CRect view = getViewSize();
        const double cx = view.left + kOverflowInset + kCellW / 2.0;
        const double dialTop = view.top + kLabelH + kLabelGap;
        const VSTGUI::CPoint center(cx, dialTop + kDialD / 2.0);

        // Label row
        context->setFont(SystemSemibold(7.9));
        context->setFontColor(T.knobLabel);
        DrawSpacedString(context, label_,
                         VSTGUI::CRect(view.left, view.top, view.right, view.top + kLabelH),
                         0.9);
        if (labelUnderlined_) {
            // Hairline under the spaced label (its width = glyphs + 0.9 kerning).
            double textW = 0.0;
            for (char c : label_) textW += context->getStringWidth(std::string(1, c).c_str()) + 0.9;
            textW -= 0.9;
            context->setFillColor(T.knobLabel);
            context->drawRect(VSTGUI::CRect(cx - textW / 2.0, view.top + kLabelH - 0.5,
                                            cx + textW / 2.0, view.top + kLabelH + 0.3),
                              VSTGUI::kDrawFilled);
        }

        // Dot ring: markerCount dots over the -140..+140 travel
        context->setFillColor(T.knobTicks);
        const double angleStep = 280.0 / (double)(markerCount_ - 1);
        for (int i = 0; i < markerCount_; ++i) {
            const double a = (-140.0 + angleStep * i) * kDegToRad;
            const VSTGUI::CPoint dot(center.x + std::sin(a) * kDotRadius,
                                     center.y - std::cos(a) * kDotRadius);
            VSTGUI::CRect dotRect(dot.x - 0.52, dot.y - 0.52, dot.x + 0.52, dot.y + 0.52);
            context->drawEllipse(dotRect, VSTGUI::kDrawFilled);
        }

        // Outer hairline border (SwiftUI: .stroke(border, 1).padding(-1))
        VSTGUI::CRect dial(center.x - kDialD / 2.0, center.y - kDialD / 2.0,
                           center.x + kDialD / 2.0, center.y + kDialD / 2.0);
        VSTGUI::CRect outer = dial;
        outer.inset(-1.0, -1.0);
        context->setFrameColor(T.knobOuterRing);
        context->setLineWidth(1.0);
        context->drawEllipse(outer, VSTGUI::kDrawStroked);

        // Body + inner rim (strokeBorder 2.4 draws INSIDE the circle)
        context->setFillColor(color_);
        context->drawEllipse(dial, VSTGUI::kDrawFilled);
        VSTGUI::CRect rim = dial;
        rim.inset(1.2, 1.2);
        context->setFrameColor(T.knobRing);
        context->setLineWidth(2.4);
        context->drawEllipse(rim, VSTGUI::kDrawStroked);

        // Pointer: 1.6 x 7.2 rounded rect, top at dialTop + 2.4 + 1.6,
        // rotated with the dial (-140..+140 from 12 o'clock).
        const double range = (double)(getMax() - getMin());
        const double t = range > 0.0 ? ((double)value - getMin()) / range : 0.0;
        {
            VSTGUI::CDrawContext::Transform rotation(
                *context,
                VSTGUI::CGraphicsTransform().rotate(-140.0 + 280.0 * t, center));
            VSTGUI::CRect pointer(center.x - 0.8, dial.top + 2.4 + 1.6,
                                  center.x + 0.8, dial.top + 2.4 + 1.6 + 7.2);
            auto path = VSTGUI::owned(context->createRoundRectGraphicsPath(pointer, 1.0));
            if (path != nullptr) {
                context->setFillColor(pointer_);
                context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathFilled);
            }
        }
        // Modulation arc, on the DOT-RING radius so the rotating dial never
        // hides it: from the dial's own position to the modulated one, which
        // shows the DISTANCE the sequencer is displacing the value.
        if (modulation_ != 0 && range > 0.0) {
            const double modulated =
                std::clamp((double)value + modulation_, (double)getMin(), (double)getMax());
            const double tModulated = (modulated - getMin()) / range;
            const double from = -140.0 + 280.0 * t;
            const double to = -140.0 + 280.0 * tModulated;
            auto arc = VSTGUI::owned(context->createGraphicsPath());
            if (arc != nullptr) {
                const VSTGUI::CRect box(center.x - kDotRadius, center.y - kDotRadius,
                                        center.x + kDotRadius, center.y + kDotRadius);
                // VSTGUI measures clockwise from 3 o'clock, the dial from 12,
                // hence the -90 (mac `dialAngle`). +90 mirrors the arc to the
                // opposite side of the dial.
                arc->addArc(box, std::min(from, to) - 90.0, std::max(from, to) - 90.0, true);
                context->setFrameColor(T.knobModulation);
                context->setLineWidth(1.6);
                context->setLineStyle(VSTGUI::CLineStyle(VSTGUI::CLineStyle::kLineCapRound));
                context->drawGraphicsPath(arc, VSTGUI::CDrawContext::kPathStroked);
                context->setLineStyle(VSTGUI::kLineSolid);
            }
        }
        if (dimmed_) context->setGlobalAlpha(1.0f);
        setDirty(false);
    }

    // The PRESET default of the parameter this knob edits, for the double-click
    // reset (mac `onDoubleTap: resetSelectedSlotValueToDefault`).
    void setDefaultValue(int defaultValue) { defaultValue_ = defaultValue; }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton) || dimmed_) return VSTGUI::kMouseEventNotHandled;
        if (buttons.isDoubleClick() && defaultValue_.has_value()) {
            dragStartY_ = where.y;
            dragStartValue_ = *defaultValue_;
            if (auto *ml = dynamic_cast<IMultiPadControlListener *>(getListener());
                ml != nullptr && ml->controlDoubleClickReset(this, *defaultValue_)) {
                return VSTGUI::kMouseEventHandled;
            }
            if ((int)std::lround(value) != *defaultValue_) {
                value = (float)*defaultValue_;
                invalid();
                valueChanged();
            }
            return VSTGUI::kMouseEventHandled;
        }
        dragStartY_ = where.y;
        dragStartValue_ = (int)std::lround(value);
        dragging_ = true;
        beginEdit();
        readoutNow(this);
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseEntered(VSTGUI::CPoint &, const VSTGUI::CButtonState &) override {
        if (!dimmed_) hoverBegan(this);
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseExited(VSTGUI::CPoint &, const VSTGUI::CButtonState &) override {
        hoverEnded();
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton) || dimmed_) return VSTGUI::kMouseEventNotHandled;
        // Mac feel: full min->max sweep = 240 design points of vertical drag.
        const double steps = (double)(getMax() - getMin());
        const double travel = (dragStartY_ - where.y) / kFullRangeTravel;
        const int next = (int)std::clamp(
            (double)dragStartValue_ + std::round(travel * steps),
            (double)getMin(), (double)getMax());
        if (next == (int)std::lround(value)) return VSTGUI::kMouseEventHandled;
        value = (float)next;
        invalid();
        valueChanged();
        return VSTGUI::kMouseEventHandled;
    }
    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (dimmed_ || event.deltaY == 0.0) return;
        if (auto *ml = dynamic_cast<IMultiPadControlListener *>(getListener())) {
            const int span = (int)std::lround(getMax() - getMin());
            const int steps = WheelSteps(WheelNotches(event), span,
                                         event.modifiers.has(VSTGUI::ModifierKey::Shift), wheelRemainder_);
            event.consumed = true;
            if (steps == 0) return;
            if (ml->controlWheelNudge(this, steps)) return;
            const int current = (int)std::lround(value);
            const int next = (int)std::clamp((double)(current + steps), (double)getMin(), (double)getMax());
            if (next != current) { value = (float)next; invalid(); valueChanged(); }
            return;
        }
        ApplyWheelToValue(this, event, wheelRemainder_);
    }

    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where,
                                        const VSTGUI::CButtonState &buttons) override {
        (void)where;
        (void)buttons;
        if (dragging_) { dragging_ = false; endEdit(); }
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseCancel() override {
        if (dragging_) { dragging_ = false; endEdit(); }
        return VSTGUI::kMouseEventHandled;
    }

    CLASS_METHODS(Knob, VSTGUI::CControl)

private:
    static constexpr double kDegToRad = 3.14159265358979323846 / 180.0;

    VSTGUI::CColor color_;
    VSTGUI::CColor pointer_;
    std::string label_;
    int markerCount_;
    bool labelUnderlined_ = false;
    bool dimmed_ = false;
    double dimmedOpacity_ = 0.35;
    double dragStartY_ = 0.0;
    int dragStartValue_ = 0;
    bool dragging_ = false;
    double wheelRemainder_ = 0.0;
    int modulation_ = 0;
    std::optional<int> defaultValue_;
};

// The last-changed parameter under the wordmark (`lastChangedInfo`): NAME in
// topBarMuted then its VALUE in topBarAccent, 8pt semibold, 5pt apart. One
// view rather than two labels because the value's x depends on the name's
// measured width, which only a CDrawContext knows. The editor clears it after
// the mac's 3 s (its own idle tick, in place of the dispatch-after).
class LastChangedLabel : public VSTGUI::CView {
public:
    explicit LastChangedLabel(const VSTGUI::CRect &size) : VSTGUI::CView(size) {
        setMouseEnabled(false);
    }

    void setInfo(const std::string &name, const std::string &value) {
        if (name_ == name && value_ == value) return;
        name_ = name;
        value_ = value;
        invalid();
    }
    void clear() { setInfo(std::string(), std::string()); }

    void draw(VSTGUI::CDrawContext *context) override {
        if (name_.empty()) return;
        BeginSmoothDraw(context);
        const VSTGUI::CRect view = getViewSize();
        context->setFont(SystemSemibold(8.0));
        context->setFontColor(T.topbarText);
        context->drawString(name_.c_str(), view, VSTGUI::kLeftText);
        if (!value_.empty()) {
            VSTGUI::CRect valueRect = view;
            valueRect.left += context->getStringWidth(name_.c_str()) + 5.0;
            context->setFontColor(T.topbarTextAccent);
            context->drawString(value_.c_str(), valueRect, VSTGUI::kLeftText);
        }
        setDirty(false);
    }

    CLASS_METHODS(LastChangedLabel, VSTGUI::CView)

private:
    std::string name_;
    std::string value_;
};

// A LABEL THAT IS A BUTTON (the top bar's preset name, mac
// `presetNameLabel`, a plain SwiftUI Button around the Text): CTextLabel does
// the drawing — same font, colour and clipping as the passive label it
// replaces — and this only adds the press. Fires on RELEASE inside, like every
// button here, and brightens to the pressed colour while held.
class TextButton : public VSTGUI::CTextLabel {
public:
    TextButton(const VSTGUI::CRect &size, VSTGUI::IControlListener *listener, int32_t tag)
        : VSTGUI::CTextLabel(size) {
        setListener(listener);
        setTag(tag);
        setBackColor(VSTGUI::kTransparentCColor);
        setFrameColor(VSTGUI::kTransparentCColor);
        setMouseEnabled(true);
    }

    // Normal + held colours; the normal one is what `setFontColor` would set.
    void setColors(VSTGUI::CColor normal, VSTGUI::CColor pressed) {
        normalColor_ = normal;
        pressedColor_ = pressed;
        setFontColor(pressed_ ? pressedColor_ : normalColor_);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        (void)where;
        setPressed(true);
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        setPressed(getViewSize().pointInside(where));
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where,
                                        const VSTGUI::CButtonState &buttons) override {
        (void)buttons;
        const bool wasPressed = pressed_;
        setPressed(false);
        // A click is down AND up in the same zone: a press dragged away is
        // cancelled, not fired.
        if (wasPressed && getViewSize().pointInside(where)) {
            value = 1.0f;
            valueChanged();
            value = 0.0f;
        }
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseCancel() override {
        setPressed(false);
        return VSTGUI::kMouseEventHandled;
    }

    CLASS_METHODS(TextButton, VSTGUI::CTextLabel)

private:
    void setPressed(bool pressed) {
        if (pressed_ == pressed) return;
        pressed_ = pressed;
        setFontColor(pressed_ ? pressedColor_ : normalColor_);
    }

    VSTGUI::CColor normalColor_ = T.topbarText;
    VSTGUI::CColor pressedColor_ = T.topbarLogo;
    bool pressed_ = false;
};

// Mac group header (OxoGroupLabel, "CSS .panel-group-label: --- LABEL ---"):
// centered text (system semibold 7.2, kerning 1.15, panelGroup color)
// flanked by 1px rules with a 6.4 gap.
class GroupLabel : public VSTGUI::CView {
public:
    // `underlined` = the title itself is a button (mac `OxoGroupLabel
    // (underlined:)`, the ENV / ONE-SHOT switch); the hotspot is the caller's.
    GroupLabel(const VSTGUI::CRect &size, const std::string &label, bool underlined = false)
        : VSTGUI::CView(size), label_(label), underlined_(underlined) {
        setMouseEnabled(false);
    }

    void setLabel(const std::string &label) {
        if (label_ == label) return;
        label_ = label;
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        const VSTGUI::CRect r = getViewSize();
        context->setFont(SystemSemibold(7.2));
        context->setFontColor(T.groupLabel);
        const double kerning = 1.15;
        double textW = -kerning;
        for (char c : label_) {
            const char piece[2] = {c, 0};
            textW += context->getStringWidth(piece) + kerning;
        }
        DrawSpacedString(context, label_, r, kerning);
        const double midY = r.top + r.getHeight() / 2.0;
        const double gap = 6.4;
        const double textLeft = r.left + (r.getWidth() - textW) / 2.0;
        const double textRight = textLeft + textW;
        context->setFillColor(T.groupLabel);
        context->drawRect(VSTGUI::CRect(r.left, midY - 0.5, textLeft - gap, midY + 0.5),
                          VSTGUI::kDrawFilled);
        context->drawRect(VSTGUI::CRect(textRight + gap, midY - 0.5, r.right, midY + 0.5),
                          VSTGUI::kDrawFilled);
        if (underlined_) {
            // Hairline under the glyphs, like the ENV knob's source label.
            context->drawRect(VSTGUI::CRect(textLeft, r.bottom - 1.0, textRight, r.bottom - 0.2),
                              VSTGUI::kDrawFilled);
        }
        setDirty(false);
    }

    CLASS_METHODS(GroupLabel, VSTGUI::CView)

private:
    std::string label_;
    bool underlined_ = false;
};

// The mac START/END/LOOP slider (OxoHSlider, CSS .hslider), permille
// 0...1000. Transcribed 1:1: track 0x060709 + border + a 1px inner line,
// a 21-tick ruler BELOW the track (major/minor, sliderRuler at 0.35/0.16)
// and a 20.8x8 dark cap with a teal stripe on its middle quarter.
//
// The mac view is the TRACK rect only and lets handle + ruler overflow;
// VSTGUI clips to the view, so `Make` grows the rect downward by the ruler
// extent and the track keeps the design height at the top.
// NOT ported yet: shift-precision drag, wheel.
class HSlider : public VSTGUI::CControl, public HoverReadout {
public:
    static constexpr double kHandleW = 20.8;
    static constexpr double kHandleH = 8.0;
    static constexpr double kRulerGap = 2.59;   // OxoL.Sliders.ruler
    static constexpr double kRulerH = 6.39;
    static constexpr double kRulerInsetX = 3.4;
    // Extra view height below the design track so the ruler is not clipped.
    static constexpr double kOverflowBottom = kRulerGap + kRulerH;

    HSlider(const VSTGUI::CRect &trackRect, VSTGUI::IControlListener *listener,
            std::int32_t tag)
        : VSTGUI::CControl(VSTGUI::CRect(trackRect.left, trackRect.top, trackRect.right,
                                         trackRect.bottom + kOverflowBottom),
                           listener, tag),
          trackHeight_(trackRect.getHeight()) {
        setMin(0.0f);
        setMax(1000.0f);
        value = 0.0f;
    }

    void setDimmed(bool dimmed) {
        if (dimmed_ == dimmed) return;
        dimmed_ = dimmed;
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        if (dimmed_) context->setGlobalAlpha(0.7f);
        const VSTGUI::CRect view = getViewSize();
        const VSTGUI::CRect track(view.left, view.top, view.right, view.top + trackHeight_);

        FillRound(context, track, 1.0, T.sliderTrack);
        StrokeRound(context, track, 1.0, T.sliderTrackBorder);
        // .overlay(Rectangle().fill(0x0F1418).frame(height: 1)) — centred.
        const double midY = track.top + trackHeight_ / 2.0;
        context->setFillColor(T.sliderTrackLine);
        context->drawRect(VSTGUI::CRect(track.left, midY - 0.5, track.right, midY + 0.5),
                          VSTGUI::kDrawFilled);

        drawRuler(context, track);

        const double travel = std::max(track.getWidth() - kHandleW, 0.0);
        const double t = (double)value / 1000.0;
        const double handleX = track.left + t * travel;
        const double handleY = track.top + (trackHeight_ - kHandleH) / 2.0;
        const VSTGUI::CRect handle(handleX, handleY, handleX + kHandleW, handleY + kHandleH);
        // Modulation bar: handle centre -> modulated handle centre, so it shows
        // the DISTANCE the sequencer is displacing the value, on the handle's
        // own travel basis (mac `modulationLine`). BEHIND the handle, on
        // purpose: the user's own position stays the readable one and the
        // modulation is a hint next to it (mac overlay order).
        if (modulationPermille_ != 0) {
            const double modulated =
                std::clamp((double)value + modulationPermille_, 0.0, 1000.0);
            const double from = track.left + t * travel + kHandleW / 2.0;
            const double to = track.left + modulated / 1000.0 * travel + kHandleW / 2.0;
            const double barHeight = 2.0;
            const VSTGUI::CRect bar(std::min(from, to), track.top + (trackHeight_ - barHeight) / 2.0,
                                    std::max(from, to),
                                    track.top + (trackHeight_ + barHeight) / 2.0);
            FillRound(context, bar, barHeight / 2.0, T.knobModulation);
        }
        FillRound(context, handle, 1.0, T.sliderHandle);
        StrokeRound(context, handle, 1.0, T.sliderHandleBorder);
        // Glowing stripe on the middle quarter (AKAI S612 cap).
        const double stripeW = kHandleW / 4.0;
        VSTGUI::CRect stripe(handle.left + (kHandleW - stripeW) / 2.0, handle.top + 1.0,
                             handle.left + (kHandleW + stripeW) / 2.0, handle.bottom - 1.0);
        FillRound(context, stripe, 1.0, dimmed_ ? Fade(T.sliderLed, 0.3) : T.sliderLed);
        if (dimmed_) context->setGlobalAlpha(1.0f);
        setDirty(false);
    }

    // Sequencer control-lane offset in PERMILLE (the lane's +-100 x 10, since a
    // step is a percentage of the whole range). 0 = no bar.
    void setModulationPermille(int permille) {
        if (modulationPermille_ == permille) return;
        modulationPermille_ = permille;
        invalid();
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        readoutNow(this);
        applyPoint(where);
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseEntered(VSTGUI::CPoint &, const VSTGUI::CButtonState &) override {
        hoverBegan(this);
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseExited(VSTGUI::CPoint &, const VSTGUI::CButtonState &) override {
        hoverEnded();
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        applyPoint(where);
        return VSTGUI::kMouseEventHandled;
    }

    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        ApplyWheelToValue(this, event, wheelRemainder_);
    }

    CLASS_METHODS(HSlider, VSTGUI::CControl)

private:
    void drawRuler(VSTGUI::CDrawContext *context, const VSTGUI::CRect &track) const {
        const double left = track.left + kRulerInsetX;
        const double width = std::max(track.getWidth() - kRulerInsetX * 2.0 + 0.02, 0.0);
        const double top = track.bottom + kRulerGap;
        constexpr int kSteps = 20;
        context->setLineWidth(1.0);
        for (int i = 0; i <= kSteps; ++i) {
            const double x = left + width * i / (double)kSteps;
            const bool major = (i % 2) == 0;
            const double height = major ? kRulerH : kRulerH * 0.55;
            context->setFrameColor(Fade(T.sliderRuler, major ? 0.35 : 0.16));
            context->drawLine(VSTGUI::CPoint(x, top), VSTGUI::CPoint(x, top + height));
        }
    }

    // Absolute mapping, like the mac: the value follows the pointer's
    // fraction of the track width (not the handle centre).
    void applyPoint(const VSTGUI::CPoint &where) {
        const VSTGUI::CRect view = getViewSize();
        const double width = std::max(view.getWidth(), 1.0);
        const double fraction = std::clamp((where.x - view.left) / width, 0.0, 1.0);
        const float next = (float)std::lround(fraction * 1000.0);
        if (next == value) return;
        value = next;
        invalid();
        valueChanged();
    }

    double trackHeight_;
    bool dimmed_ = false;
    double wheelRemainder_ = 0.0;
    int modulationPermille_ = 0;
};

// Kerned text label (SwiftUI Text + .kerning, which CTextLabel cannot do).
// Used for every small caption in the design: ROOT / CHANNEL, the slider
// labels, the mini-knob labels.
class Caption : public VSTGUI::CView {
public:
    Caption(const VSTGUI::CRect &size, const std::string &text,
            VSTGUI::SharedPointer<VSTGUI::CFontDesc> font, VSTGUI::CColor color,
            double kerning = 0.0, VSTGUI::CHoriTxtAlign align = VSTGUI::kCenterText)
        : VSTGUI::CView(size), text_(text), font_(font), color_(color), kerning_(kerning),
          align_(align) {
        setMouseEnabled(false);
    }

    void setText(const std::string &text) {
        if (text_ == text) return;
        text_ = text;
        invalid();
    }
    void setColor(VSTGUI::CColor color) {
        if (color_ == color) return;
        color_ = color;
        invalid();
    }
    void setDimmed(bool dimmed) {
        if (dimmed_ == dimmed) return;
        dimmed_ = dimmed;
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        if (dimmed_) context->setGlobalAlpha(0.2f);
        const VSTGUI::CRect r = getViewSize();
        context->setFont(font_);
        context->setFontColor(color_);
        if (kerning_ > 0.0) {
            DrawSpacedStringAligned(context, text_, r, kerning_, align_);
        } else {
            context->drawString(text_.c_str(), r, align_);
        }
        if (dimmed_) context->setGlobalAlpha(1.0f);
        setDirty(false);
    }

    CLASS_METHODS(Caption, VSTGUI::CView)

private:
    std::string text_;
    VSTGUI::SharedPointer<VSTGUI::CFontDesc> font_;
    VSTGUI::CColor color_;
    double kerning_;
    VSTGUI::CHoriTxtAlign align_;
    bool dimmed_ = false;
};

// The OXO logotype (mac `OxoLogoMark`, oxo_steps design/oxo_outline.svg) as
// filled vector geometry: outer + inner contour of each O and the X polygon,
// even-odd filled, so it is the exact mark at any size with no bitmap. Same
// SVG path data as the Swift side — keep both copies identical. Absolute
// M / L / Q / Z only (all the artwork uses); quads become cubics because
// CGraphicsPath has no quadratic segment.
inline constexpr double kOxoLogoPathWidth = 3032.23;
inline constexpr double kOxoLogoPathHeight = 781.25;
inline constexpr double kOxoLogoAspect = kOxoLogoPathWidth / kOxoLogoPathHeight;
inline const char *const kOxoLogoPathData =
    "M362.79 781.25 Q252.93 781.25 182.13 766.36 Q111.33 751.46 71.53 711.43 Q31.74 671.39 15.87 "
    "596.19 Q0.00 521.00 0.00 400.39 L0.00 380.86 Q0.00 281.25 9.77 213.62 Q19.53 146.00 43.46 103.52 "
    "Q67.38 61.04 108.64 38.57 Q149.90 16.11 212.40 8.06 Q274.90 0.00 362.79 0.00 L559.57 0.00 "
    "Q647.46 0.00 709.96 8.06 Q772.46 16.11 813.72 38.57 Q854.98 61.04 878.91 103.52 Q902.83 146.00 "
    "912.60 213.62 Q922.36 281.25 922.36 380.86 L922.36 400.39 Q922.36 521.00 906.49 596.19 Q890.62 "
    "671.39 850.83 711.43 Q811.04 751.46 740.23 766.36 Q669.43 781.25 559.57 781.25 Z M362.79 700.20 "
    "L559.57 700.20 Q629.39 700.20 677.25 695.31 Q725.10 690.43 755.13 674.32 Q785.16 658.20 801.03 "
    "625.49 Q816.89 592.77 822.75 538.09 Q828.61 483.40 828.61 400.39 L828.61 380.86 Q828.61 294.92 "
    "822.75 239.26 Q816.89 183.59 801.03 151.37 Q785.16 119.14 755.13 104.25 Q725.10 89.36 677.25 "
    "85.21 Q629.39 81.05 559.57 81.05 L362.79 81.05 Q292.97 81.05 245.12 85.21 Q197.27 89.36 167.24 "
    "104.25 Q137.21 119.14 121.34 151.37 Q105.47 183.59 99.61 239.26 Q93.75 294.92 93.75 380.86 "
    "L93.75 400.39 Q93.75 483.40 99.61 538.09 Q105.47 592.77 121.34 625.49 Q137.21 658.20 167.24 "
    "674.32 Q197.27 690.43 245.12 695.31 Q292.97 700.20 362.79 700.20 Z M1016.11 765.62 L1442.38 "
    "370.12 L1047.36 15.62 L1180.18 15.62 L1507.32 309.57 L1824.22 15.62 L1957.03 15.62 L1575.20 "
    "370.12 L2016.11 765.62 L1883.30 765.62 L1509.77 430.66 L1148.93 765.62 Z M2472.66 781.25 "
    "Q2362.79 781.25 2291.99 766.36 Q2221.19 751.46 2181.40 711.43 Q2141.60 671.39 2125.73 596.19 "
    "Q2109.86 521.00 2109.86 400.39 L2109.86 380.86 Q2109.86 281.25 2119.63 213.62 Q2129.39 146.00 "
    "2153.32 103.52 Q2177.25 61.04 2218.51 38.57 Q2259.77 16.11 2322.27 8.06 Q2384.77 0.00 2472.66 "
    "0.00 L2669.43 0.00 Q2757.32 0.00 2819.82 8.06 Q2882.32 16.11 2923.58 38.57 Q2964.84 61.04 "
    "2988.77 103.52 Q3012.70 146.00 3022.46 213.62 Q3032.23 281.25 3032.23 380.86 L3032.23 400.39 "
    "Q3032.23 521.00 3016.36 596.19 Q3000.49 671.39 2960.69 711.43 Q2920.90 751.46 2850.10 766.36 "
    "Q2779.30 781.25 2669.43 781.25 Z M2472.66 700.20 L2669.43 700.20 Q2739.26 700.20 2787.11 695.31 "
    "Q2834.96 690.43 2864.99 674.32 Q2895.02 658.20 2910.89 625.49 Q2926.76 592.77 2932.62 538.09 "
    "Q2938.48 483.40 2938.48 400.39 L2938.48 380.86 Q2938.48 294.92 2932.62 239.26 Q2926.76 183.59 "
    "2910.89 151.37 Q2895.02 119.14 2864.99 104.25 Q2834.96 89.36 2787.11 85.21 Q2739.26 81.05 "
    "2669.43 81.05 L2472.66 81.05 Q2402.83 81.05 2354.98 85.21 Q2307.13 89.36 2277.10 104.25 Q2247.07 "
    "119.14 2231.20 151.37 Q2215.33 183.59 2209.47 239.26 Q2203.61 294.92 2203.61 380.86 L2203.61 "
    "400.39 Q2203.61 483.40 2209.47 538.09 Q2215.33 592.77 2231.20 625.49 Q2247.07 658.20 2277.10 "
    "674.32 Q2307.13 690.43 2354.98 695.31 Q2402.83 700.20 2472.66 700.20 Z ";

// Builds the logotype path scaled into `rect` (height-fitted, leading-aligned,
// vertically centred), or nullptr when the context cannot make paths.
inline VSTGUI::SharedPointer<VSTGUI::CGraphicsPath>
MakeOxoLogoPath(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect) {
    auto path = VSTGUI::owned(context->createGraphicsPath());
    if (path == nullptr) return nullptr;
    const double drawnHeight = std::min(rect.getHeight(), rect.getWidth() / kOxoLogoAspect);
    const double scale = drawnHeight / kOxoLogoPathHeight;
    const double ox = rect.left;
    const double oy = rect.top + (rect.getHeight() - drawnHeight) / 2.0;
    auto map = [&](double x, double y) { return VSTGUI::CPoint(ox + x * scale, oy + y * scale); };

    std::vector<double> numbers;
    char command = 'M';
    VSTGUI::CPoint current;
    auto flush = [&]() {
        std::size_t i = 0;
        while (i < numbers.size()) {
            switch (command) {
            case 'M':
                if (i + 1 >= numbers.size()) { i = numbers.size(); break; }
                current = map(numbers[i], numbers[i + 1]);
                path->beginSubpath(current);
                i += 2;
                command = 'L'; // subsequent pairs after M are implicit lineTo
                break;
            case 'L':
                if (i + 1 >= numbers.size()) { i = numbers.size(); break; }
                current = map(numbers[i], numbers[i + 1]);
                path->addLine(current);
                i += 2;
                break;
            case 'Q': {
                if (i + 3 >= numbers.size()) { i = numbers.size(); break; }
                const VSTGUI::CPoint q = map(numbers[i], numbers[i + 1]);
                const VSTGUI::CPoint end = map(numbers[i + 2], numbers[i + 3]);
                // Exact quadratic -> cubic elevation.
                const VSTGUI::CPoint c1(current.x + 2.0 / 3.0 * (q.x - current.x),
                                        current.y + 2.0 / 3.0 * (q.y - current.y));
                const VSTGUI::CPoint c2(end.x + 2.0 / 3.0 * (q.x - end.x),
                                        end.y + 2.0 / 3.0 * (q.y - end.y));
                path->addBezierCurve(c1, c2, end);
                current = end;
                i += 4;
                break;
            }
            default:
                i = numbers.size();
                break;
            }
        }
        numbers.clear();
    };
    std::string token;
    auto flushToken = [&]() {
        if (!token.empty()) numbers.push_back(std::strtod(token.c_str(), nullptr));
        token.clear();
    };
    for (const char *p = kOxoLogoPathData; *p != '\0'; ++p) {
        const char ch = *p;
        switch (ch) {
        case 'M': case 'L': case 'Q': case 'Z':
            flushToken();
            flush();
            if (ch == 'Z') path->closeSubpath(); else command = ch;
            break;
        case ' ': case ',': case '\n': case '\t':
            flushToken();
            break;
        default:
            token.push_back(ch);
            break;
        }
    }
    flushToken();
    flush();
    return path;
}

// The top-bar logotype (mac `OxoLogoMark` at `OxoTheme.topBarLogoHeight`).
// Mouse-disabled: the zoom `ClickHotspot` over the whole logo slot takes the
// click, exactly like the Caption it replaced.
class LogoMark : public VSTGUI::CView {
public:
    LogoMark(const VSTGUI::CRect &size, VSTGUI::CColor color)
        : VSTGUI::CView(size), color_(color) {
        setMouseEnabled(false);
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        auto path = MakeOxoLogoPath(context, getViewSize());
        if (path != nullptr) {
            context->setFillColor(color_);
            context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathFilledEvenOdd);
        }
        setDirty(false);
    }

    CLASS_METHODS(LogoMark, VSTGUI::CView)

private:
    VSTGUI::CColor color_;
};

// Invisible click catcher (the zoom menu on the top-bar logo). Opens on the
// PRESS, like every other menu trigger; other buttons fall through to
// whatever sits below.
class ClickHotspot : public VSTGUI::CView {
public:
    explicit ClickHotspot(const VSTGUI::CRect &size) : VSTGUI::CView(size) {}

    std::function<void()> onClick;

    void draw(VSTGUI::CDrawContext *) override { setDirty(false); }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        (void)where;
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        if (onClick) onClick();
        return VSTGUI::kMouseDownEventHandledButDontNeedMovedOrUpEvents;
    }

    CLASS_METHODS(ClickHotspot, VSTGUI::CView)
};

// The mac 7-segment display (OxoSegDisplay, CSS .seg): flat theme body and
// border, DSEG7 at 16.6 (big) / 9.1, no derived shades or opacity (the old
// gradient / ghost "88" / 0.6 alpha read as disabled on a light theme).
// Vertical drag scrubber, 11 design-pt per step
// (OxoControlFeel.segTravelPerStep). NOT ported: double-tap reset.
class SegDisplay : public VSTGUI::CControl, public HoverReadout {
public:
    SegDisplay(const VSTGUI::CRect &size, VSTGUI::IControlListener *listener,
               std::int32_t tag, int minValue, int maxValue, bool big)
        : VSTGUI::CControl(size, listener, tag), big_(big) {
        setMin((float)minValue);
        setMax((float)maxValue);
        value = (float)minValue;
    }

    void setDimmed(bool dimmed) {
        if (dimmed_ == dimmed) return;
        dimmed_ = dimmed;
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        if (dimmed_) context->setGlobalAlpha(0.35f); // mac: [x 0.35]
        const VSTGUI::CRect r = getViewSize();
        FillRound(context, r, 1.6, T.segBg);
        StrokeRound(context, r, 1.6, T.segBorder);

        char text[8];
        std::snprintf(text, sizeof(text), "%02d", (int)std::lround(value));
        const double kerning = big_ ? 1.8 : 1.0;
        VSTGUI::CRect textRect = r;
        textRect.offset(kerning / 2.0, 0.0);
        context->setFont(Dseg7(big_ ? 16.6 : 9.1));
        context->setFontColor(T.segText);
        DrawSpacedString(context, text, textRect, kerning);
        context->setGlobalAlpha(1.0f);
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton) || dimmed_) return VSTGUI::kMouseEventNotHandled;
        dragStartY_ = where.y;
        dragStartValue_ = (int)std::lround(value);
        readoutNow(this);
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseEntered(VSTGUI::CPoint &, const VSTGUI::CButtonState &) override {
        if (!dimmed_) hoverBegan(this);
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseExited(VSTGUI::CPoint &, const VSTGUI::CButtonState &) override {
        hoverEnded();
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton) || dimmed_) return VSTGUI::kMouseEventNotHandled;
        const double steps = (dragStartY_ - where.y) / kTravelPerStep;
        const int next = (int)std::clamp((double)dragStartValue_ + std::round(steps),
                                         (double)getMin(), (double)getMax());
        if (next == (int)std::lround(value)) return VSTGUI::kMouseEventHandled;
        value = (float)next;
        invalid();
        valueChanged();
        return VSTGUI::kMouseEventHandled;
    }

    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (dimmed_) return;
        ApplyWheelToValue(this, event, wheelRemainder_);
    }

    CLASS_METHODS(SegDisplay, VSTGUI::CControl)

private:
    static constexpr double kTravelPerStep = 11.0;
    double wheelRemainder_ = 0.0;

    bool big_;
    bool dimmed_ = false;
    double dragStartY_ = 0.0;
    int dragStartValue_ = 0;
};

// Generic flat text chip. Covers three mac controls that differ only in
// tokens: OxoMSButton (MUTE/SOLO/M), OxoLoadButton (COPY/CLEAR/LOAD/SAVE)
// and the small toggles (POLY/FREE/PITCH/MASTER, loop mode). Toggles carry
// their state in `value` (0/1) and flip on click; kick chips report 1 then 0.
class Chip : public VSTGUI::CControl {
public:
    struct Style {
        double radius = 2.0;
        double fontSize = 7.9;
        double kerning = 0.6;
        bool bold = true;
        VSTGUI::CColor fill = T.chipBg;
        VSTGUI::CColor border = T.chipBorder;
        VSTGUI::CColor text = T.chipText;
        // Toggle look while value != 0.
        VSTGUI::CColor activeFill = T.chipBg;
        VSTGUI::CColor activeBorder = kMSActiveBrd;
        VSTGUI::CColor activeText = T.chipText;
        // Countdown fill under the label (see setProgress); mac accent @0.7.
        VSTGUI::CColor progressFill = Fade(kBeige, 0.7);
        // The steps sidebar labels are LEADING-aligned with 8pt of padding and
        // can carry a smaller, dimmer SUFFIX (the control lanes' target).
        VSTGUI::CHoriTxtAlign align = VSTGUI::kCenterText;
        double horizontalPadding = 0.0;
        // Dropdown triggers carry the mac's trailing chevron.
        bool chevron = false;
        // The BOX (fill + border) TRIMMED off the chip's own rect, the text
        // staying where it is: the steps sidebar's selected-lane outline needs
        // the label optically centred in it and its trailing edge kept clear of
        // the step lanes next to it. Trims, not an offset — a chip cannot draw
        // outside its own rect (the frame clips it, and a box pushed DOWN loses
        // its bottom border).
        double boxTrimTop = 0.0;
        double boxTrimRight = 0.0;
        // A HELD chip normally wears the ACTIVE look so the press is visible
        // before it fires. Off for chips whose active look means SELECTED and
        // is owned by the document (the lane nav): a press on one would show a
        // second selection until the release.
        bool pressedLooksActive = true;
        double suffixFontSize = 8.8;
        VSTGUI::CColor suffixText = kMuted;
        VSTGUI::CColor activeSuffixText = kMuted;
    };

    Chip(const VSTGUI::CRect &size, VSTGUI::IControlListener *listener, std::int32_t tag,
         const std::string &label, const Style &style, bool toggle = false)
        : VSTGUI::CControl(size, listener, tag), label_(label), style_(style), toggle_(toggle) {}

    void setLabel(const std::string &label) {
        if (label_ == label) return;
        label_ = label;
        invalid();
    }
    // Second, smaller label after the main one (CTL A's target name).
    void setSuffix(const std::string &suffix) {
        if (suffix_ == suffix) return;
        suffix_ = suffix;
        invalid();
    }
    void setSuffixColors(VSTGUI::CColor resting, VSTGUI::CColor active) {
        if (style_.suffixText == resting && style_.activeSuffixText == active) return;
        style_.suffixText = resting;
        style_.activeSuffixText = active;
        invalid();
    }
    void setEnabledChip(bool enabled) {
        if (enabled_ == enabled) return;
        enabled_ = enabled;
        invalid();
    }
    // The mac's 2 Hz `.opacity(0.45)` blink while a Copy/Swap arm waits for its
    // target. Dimming only — the button stays clickable.
    void setDimmed(bool dimmed) {
        if (dimmed_ == dimmed) return;
        dimmed_ = dimmed;
        invalid();
    }
    // GridButton's two hairlines. TOP: where the playhead is (which PAGE is
    // playing), Theme.text @0.2, inset 1. BOTTOM: presence — this page /
    // pattern / scene HAS content — Theme.presenceIndicator*, inset 3. A
    // transparent colour hides them.
    void setTopIndicator(VSTGUI::CColor color) {
        if (topIndicator_ == color) return;
        topIndicator_ = color;
        invalid();
    }
    void setPresenceIndicator(VSTGUI::CColor color) {
        if (presenceIndicator_ == color) return;
        presenceIndicator_ = color;
        invalid();
    }
    // Track-scoped buttons recolour with the selected track, so their accent
    // cannot live in the construction-time Style.
    void setActiveFill(VSTGUI::CColor color) {
        if (style_.activeFill == color) return;
        style_.activeFill = color;
        invalid();
    }
    void setActiveBorder(VSTGUI::CColor color) {
        if (style_.activeBorder == color) return;
        style_.activeBorder = color;
        invalid();
    }
    void setProgressColor(VSTGUI::CColor color) {
        if (style_.progressFill == color) return;
        style_.progressFill = color;
        invalid();
    }
    // Swipe painting (the slot MUTE row, mac `beginSlotMutePaint`): the chip
    // that takes the press keeps the whole drag and reports each point in FRAME
    // coordinates, so the OWNER decides which chip is under the cursor. Set,
    // the chip stops toggling itself — the document drives its state.
    std::function<void(const VSTGUI::CPoint &framePoint, bool begin)> onPaintDrag;
    void setTextColor(VSTGUI::CColor color) {
        if (style_.text == color) return;
        style_.text = color;
        invalid();
    }
    void setBorderColor(VSTGUI::CColor color) {
        if (style_.border == color) return;
        style_.border = color;
        invalid();
    }
    // ModalOption/PillButton `progress`: a countdown fill growing from the
    // leading edge (armed Resync, a scene waiting for its launch beat). It
    // REPLACES the active fill and, like the mac, takes the active text colour
    // with it. Negative = no progress.
    void setProgress(double progress) {
        const double clamped = progress < 0.0 ? -1.0 : std::min(progress, 1.0);
        if (progress_ == clamped) return;
        progress_ = clamped;
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        if (!enabled_) context->setGlobalAlpha(0.42f);
        else if (dimmed_) context->setGlobalAlpha(0.45f);
        const VSTGUI::CRect r = getViewSize();
        VSTGUI::CRect box = r;
        box.top += style_.boxTrimTop;
        box.right -= style_.boxTrimRight;
        const bool hasProgress = enabled_ && progress_ >= 0.0;
        // A HELD button wears its own active look, so the press is visible
        // before it fires (see SetPressedState).
        const bool toggled =
            (toggle_ && value > 0.5f) || (pressed_ && style_.pressedLooksActive);
        const bool on = toggled || hasProgress;
        // A countdown REPLACES the active fill (mac ModalOption: the ZStack
        // draws Theme.step + the progress span, never the highlight): on a
        // scene chip the active fill IS the accent, so keeping it would hide
        // the accent-at-0.7 countdown growing over it.
        FillRound(context, box, style_.radius,
                  toggled && !hasProgress ? style_.activeFill : style_.fill);
        if (hasProgress && progress_ > 0.0) {
            // Clip to the filled span and re-fill the WHOLE rounded rect, so
            // the leading corners stay round and the edge stays flat.
            const VSTGUI::CRect clip(box.left, box.top, box.left + box.getWidth() * progress_,
                                     box.bottom);
            VSTGUI::CRect previousClip;
            context->getClipRect(previousClip);
            context->setClipRect(clip);
            FillRound(context, box, style_.radius, style_.progressFill);
            context->setClipRect(previousClip);
        }
        // A progress fill keeps the resting border (mac ModalOption strokes
        // Theme.border unless the ACTIVE state changed it).
        StrokeRound(context, box, style_.radius,
                    toggled && !hasProgress ? style_.activeBorder : style_.border);
        const VSTGUI::CColor textColor =
            !enabled_ ? kLoadDisabled : (on ? style_.activeText : style_.text);
        VSTGUI::CRect textRect = r;
        textRect.left += style_.horizontalPadding;
        textRect.right -= style_.horizontalPadding;
        auto font = style_.bold ? SystemBold(style_.fontSize) : SystemSemibold(style_.fontSize);
        if (style_.align == VSTGUI::kCenterText && suffix_.empty()) {
            DrawChipText(context, label_, textRect, font, textColor, style_.kerning);
        } else {
            context->setFont(font);
            context->setFontColor(textColor);
            DrawSpacedStringAligned(context, label_, textRect, style_.kerning, style_.align);
            if (!suffix_.empty()) {
                const double labelWidth = SpacedStringWidth(context, label_, style_.kerning);
                VSTGUI::CRect suffixRect = textRect;
                suffixRect.left += labelWidth + 6.0 * (style_.fontSize / 13.0);
                context->setFont(SystemSemibold(style_.suffixFontSize));
                context->setFontColor(on ? style_.activeSuffixText : style_.suffixText);
                context->drawString(suffix_.c_str(), suffixRect, VSTGUI::kLeftText);
            }
        }
        if (style_.chevron) {
            // 10pt semibold "chevron.down" in Theme.muted: two strokes.
            const double size = 3.4;
            const VSTGUI::CPoint center(r.right - style_.horizontalPadding - size - 2.0,
                                        r.top + r.getHeight() / 2.0 + size / 2.0);
            context->setFrameColor(kMuted);
            context->setLineWidth(1.4);
            context->drawLine(VSTGUI::CPoint(center.x - size, center.y - size),
                              VSTGUI::CPoint(center.x, center.y));
            context->drawLine(VSTGUI::CPoint(center.x, center.y),
                              VSTGUI::CPoint(center.x + size, center.y - size));
        }
        if (topIndicator_.alpha > 0) {
            context->setFillColor(topIndicator_);
            context->drawRect(VSTGUI::CRect(r.left + 1.0, r.top, r.right - 1.0, r.top + 1.0),
                              VSTGUI::kDrawFilled);
        }
        if (presenceIndicator_.alpha > 0) {
            context->setFillColor(presenceIndicator_);
            context->drawRect(VSTGUI::CRect(r.left + 3.0, r.bottom - 1.0, r.right - 3.0, r.bottom),
                              VSTGUI::kDrawFilled);
        }
        if (!enabled_ || dimmed_) context->setGlobalAlpha(1.0f);
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton) || !enabled_) return VSTGUI::kMouseEventNotHandled;
        // PAINT-DRAG chips (the slot MUTE row) are not buttons: the press IS the
        // first painted cell and the drag carries on from there.
        if (onPaintDrag) {
            onPaintDrag(where, /*begin*/ true);
            return VSTGUI::kMouseEventHandled;
        }
        SetPressedState(this, pressed_, true);
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        if (onPaintDrag) {
            onPaintDrag(where, /*begin*/ false);
            return VSTGUI::kMouseEventHandled;
        }
        SetPressedState(this, pressed_, getViewSize().pointInside(where));
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where,
                                        const VSTGUI::CButtonState &buttons) override {
        (void)buttons;
        if (onPaintDrag) return VSTGUI::kMouseEventHandled;
        const bool fires = pressed_ && enabled_ && getViewSize().pointInside(where);
        SetPressedState(this, pressed_, false);
        if (!fires) return VSTGUI::kMouseEventHandled;
        if (toggle_) {
            value = value > 0.5f ? 0.0f : 1.0f;
            invalid();
            valueChanged();
        } else {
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

    CLASS_METHODS(Chip, VSTGUI::CControl)

private:
    std::string label_;
    std::string suffix_;
    Style style_;
    bool toggle_;
    bool enabled_ = true;
    bool dimmed_ = false;
    bool pressed_ = false;
    double progress_ = -1.0;
    VSTGUI::CColor topIndicator_ = VSTGUI::kTransparentCColor;
    VSTGUI::CColor presenceIndicator_ = VSTGUI::kTransparentCColor;
};

// App-drawn tooltips (mac `OxoTooltipCenter` + `oxoTooltipHost`): ONE view
// over the whole frame, added last, mouse-transparent. A source reports
// `hover(key, text, where)` per pointer move (frame coordinates; the same
// key again = nothing to do) and `leave(key)`; a click / scroll / key on it
// = `dismiss()` (the tip goes, that key stays quiet until it is left).
// Timing: the first tip waits 0.5 s; while WARM — a tip on screen, or one
// closed less than 5 s ago — the next one shows at once. `optional`: a help
// hint the user may turn off (`setShowsOptional` = Settings > "Show help
// tooltips"; texts in OxoWinHelpTips.h) vs a tip that shows what the UI
// cannot (a cut name).
class TooltipView : public VSTGUI::CView {
public:
    static constexpr std::uint32_t kInitialDelayMs = 500;
    static constexpr double kWarmWindowMs = 5000.0;

    explicit TooltipView(const VSTGUI::CRect &frameSize) : VSTGUI::CView(frameSize) {
        setMouseEnabled(false);
        setTransparency(true);
    }

    // VSTGUI's CFrame::checkMouseViews forwards untransformed (zoomed) frame
    // coordinates to onMouseEntered (translateToLocal(..., ignoreFrame=true)
    // skips the frame zoom). Invert the frame transform to get design coords.
    static VSTGUI::CPoint fromMouseEnter(const VSTGUI::CView *view, const VSTGUI::CPoint &where) {
        VSTGUI::CPoint p = where;
        if (view != nullptr) {
            if (const auto *frame = view->getFrame()) frame->getTransform().inverse().transform(p);
        }
        return p;
    }

    void hover(const std::string &key, const std::string &text, const VSTGUI::CPoint &where, bool optional) {
        if (key.empty() || text.empty() || key == silenced_ || key == shownKey_) return;
        if (key == pendingKey_) {
            pendingWhere_ = where;
            return;
        }
        if (optional && !showsOptional_) return;
        if (!shownKey_.empty() || SteadyNowMs() < warmUntilMs_) {
            show(key, text, where, optional);
            return;
        }
        timer_ = nullptr;
        pendingKey_ = key;
        pendingWhere_ = where;
        timer_ = VSTGUI::makeOwned<VSTGUI::CVSTGUITimer>(
            [this, key, text, optional](VSTGUI::CVSTGUITimer *timer) {
                timer->stop();
                if (pendingKey_ == key) show(key, text, pendingWhere_, optional);
            },
            kInitialDelayMs, true);
    }

    void move(const std::string &key, const VSTGUI::CPoint &where) {
        if (!key.empty() && key == pendingKey_) pendingWhere_ = where;
    }

    // Off = the OPTIONAL tips never show (Settings > "Show help tooltips").
    void setShowsOptional(bool shows) {
        showsOptional_ = shows;
        if (!shows && shownOptional_ && !shownKey_.empty()) dismiss();
    }
    bool showsOptional() const { return showsOptional_; }

    void leave(const std::string &key) {
        if (key.empty()) return;
        if (silenced_ == key) silenced_.clear();
        if (pendingKey_ == key) cancelPending();
        if (shownKey_ == key) hideTip();
    }

    void dismiss() {
        silenced_ = shownKey_.empty() ? pendingKey_ : shownKey_;
        cancelPending();
        if (!shownKey_.empty()) hideTip();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        setDirty(false);
        if (shownKey_.empty()) return;
        BeginSmoothDraw(context);
        context->setFont(SystemNormal(10.0));
        const double w = context->getStringWidth(text_.c_str()) + 12.0;
        const double h = 18.0;
        const VSTGUI::CRect bounds = getViewSize();
        double x = std::min(where_.x + 10.0, bounds.right - w - kMargin);
        double y = where_.y + 18.0;
        if (y + h > bounds.bottom - kMargin) y = where_.y - h - 6.0;
        x = std::max(x, bounds.left + kMargin);
        y = std::max(y, bounds.top + kMargin);
        const VSTGUI::CRect bubble(x, y, x + w, y + h);
        FillRound(context, VSTGUI::CRect(x - 2.0, y, x + w + 2.0, y + h + 4.0), 6.0, VSTGUI::CColor(0, 0, 0, 50));
        FillRound(context, bubble, 4.0, T.dialogBg);
        StrokeRound(context, bubble, 4.0, T.dialogBorder);
        context->setFontColor(T.dialogText);
        context->drawString(text_.c_str(), VSTGUI::CRect(x + 6.0, y, x + w - 6.0, y + h), VSTGUI::kLeftText);
    }

    CLASS_METHODS(TooltipView, VSTGUI::CView)

private:
    static constexpr double kMargin = 4.0;

    void show(const std::string &key, const std::string &text, const VSTGUI::CPoint &where, bool optional) {
        cancelPending();
        if (!shownKey_.empty()) invalidAround(where_);
        shownKey_ = key;
        shownOptional_ = optional;
        text_ = text;
        where_ = where;
        invalidAround(where_);
    }
    void hideTip() {
        shownKey_.clear();
        warmUntilMs_ = SteadyNowMs() + kWarmWindowMs;
        invalidAround(where_);
    }
    // The band the bubble can occupy (below or above the pointer, any x):
    // a redraw of the whole frame per tip would cost every panel a repaint.
    void invalidAround(const VSTGUI::CPoint &p) {
        const VSTGUI::CRect bounds = getViewSize();
        invalidRect(VSTGUI::CRect(bounds.left, p.y - 32.0, bounds.right, p.y + 44.0));
    }
    void cancelPending() {
        timer_ = nullptr;
        pendingKey_.clear();
    }

    std::string shownKey_, pendingKey_, silenced_, text_;
    VSTGUI::CPoint where_, pendingWhere_;
    double warmUntilMs_ = 0.0;
    bool showsOptional_ = true;
    bool shownOptional_ = false;
    VSTGUI::SharedPointer<VSTGUI::CVSTGUITimer> timer_;
};

// HELP tips over chips a panel DRAWS itself (and views with no tip of their
// own): one frame mouse observer, zones in frame coordinates. A zone only
// answers while its `owner` is the view under the pointer, so a dialog or the
// mixer over it keeps it quiet. Any press = `dismiss()` (mac: a click hides).
class HelpTipZones : public VSTGUI::IMouseObserver {
public:
    struct Zone {
        VSTGUI::CView *owner = nullptr;
        VSTGUI::CRect rect;
        const char *text = nullptr;
    };

    TooltipView *tooltips = nullptr;

    // Before the views go (UI rebuild, close): forgets the tooltip view
    // without talking to it, the zones' owners are about to be freed.
    void reset() {
        tooltips = nullptr;
        zones_.clear();
        current_.clear();
    }
    void add(VSTGUI::CView *owner, const VSTGUI::CRect &rect, const char *text) {
        if (owner != nullptr && text != nullptr) zones_.push_back({owner, rect, text});
    }
    // A view's whole frame (a top bar chip).
    void add(VSTGUI::CView *view, const char *text) {
        if (view != nullptr) add(view, view->getViewSize(), text);
    }

    void onMouseEntered(VSTGUI::CView *, VSTGUI::CFrame *) override {}
    void onMouseExited(VSTGUI::CView *, VSTGUI::CFrame *) override { leave(); }
    void onMouseEvent(VSTGUI::MouseEvent &event, VSTGUI::CFrame *frame) override {
        if (tooltips == nullptr) return;
        if (event.type == VSTGUI::EventType::MouseDown) {
            tooltips->dismiss();
            return;
        }
        if (event.type != VSTGUI::EventType::MouseMove) return;
        const VSTGUI::CPoint p = event.mousePosition;
        if (event.buttonState.isLeft()) return set(nullptr, p);
        // getViewAt wants the untransformed point (the frame applies its zoom).
        VSTGUI::CPoint raw = p;
        frame->getTransform().transform(raw);
        const VSTGUI::CView *under = frame->getViewAt(raw, VSTGUI::GetViewOptions().deep().mouseEnabled());
        for (const Zone &zone : zones_) {
            if (zone.owner == under && zone.rect.pointInside(p)) return set(&zone, p);
        }
        set(nullptr, p);
    }

private:
    void set(const Zone *zone, const VSTGUI::CPoint &p) {
        std::string key = zone != nullptr ? std::string("zone/") + zone->text : std::string();
        if (key == current_) {
            if (zone != nullptr) tooltips->move(current_, p);
            return;
        }
        leave();
        current_ = std::move(key);
        if (zone != nullptr) tooltips->hover(current_, zone->text, p, /*optional*/ true);
    }
    void leave() {
        if (tooltips != nullptr && !current_.empty()) tooltips->leave(current_);
        current_.clear();
    }

    std::vector<Zone> zones_;
    std::string current_;
};

// Anchored option list (DropdownHost + DropdownPanel): the black rounded panel
// under a trigger, over a tap-to-dismiss backdrop. The VIEW covers the whole
// frame — that is what makes a click outside dismissible — and must be added
// LAST so it sits above everything.
//
// Two layouts, both from `StepsDropdownRequest`: a one-column list the width of
// its trigger (`vertical: true`), and a row-major GRID of fixed-width cells
// (`gridColumns:`, the 18-value resolution picker) centred on the trigger.
// `opensUpward` puts the panel above it; a list that would overflow the bottom
// slides up instead.
//
// All metrics are mac points scaled by the steps zoom: row 29, spacing 1,
// SEPARATOR ROW 3 (a 1pt rule with 1pt of padding each side, mac
// `separatorHeight`), panel padding 3, radius 5, gap from the trigger 6, grid
// cell 62 wide, label 12 semibold with 12 of horizontal padding. A row draws
// NO background and NO border of its own — only the active one is filled, with
// the accent and near-black text (mac `optionRow` / `DropdownRowButtonStyle`);
// bordered rows read as a grid of buttons, which the mac menu is not.
//
// A SUBMENU (Export/Import) is a SECOND panel in this same view, opening to the
// LEFT of the main one and level with its parent row (mac's
// `dropdownSubmenu` overlay): the parent menu stays on screen, one backdrop
// still dismisses both, and the answer comes back through `onSelectSubmenu`.
class DropdownList : public VSTGUI::CView {
public:
    struct Item {
        std::string label;
        bool active = false;
        // Menu rows can be inert: a separator draws a hairline and eats no
        // click, a disabled row dims and eats no click (mac `DropdownItem`).
        bool enabled = true;
        bool separator = false;
        // SWATCH rows (the sequencer-colour picker): the row is filled with the
        // value itself and its label goes near-black, with a white outline on
        // the current one — the mac's `optionBackgroundColor` /
        // `optionForegroundColor` pair.
        bool swatch = false;
        VSTGUI::CColor swatchColor = kStepsStep;
        // OXO DRUMS: a USED lane in the lane dropdown carries an ACCENT DOT
        // after its label (mac `DropdownItem.emphasized`).
        bool emphasized = false;
        // A row that opens a SUBMENU (Export/Import): picking it must not close
        // this list, since the submenu hangs off it.
        bool opensSubmenu = false;
        // Multi-column grid: span all columns (mac `footerItems`, e.g. "Length (N)").
        bool fullWidth = false;
    };
    struct Layout {
        int columns = 1;           // > 1 = row-major grid of fixed-width cells
        bool opensUpward = false;
        bool centersOnAnchor = false;
        // mac `.beside(rect)`: right of the anchor (6pt gap), bottom edges aligned.
        bool beside = false;
        // Vertical lists default to the trigger's width; the request can ask
        // for its own (mac `width:`) and nudge the panel (`horizontalOffset` /
        // `verticalOffset`), all in the same steps points as the rest.
        double width = 0.0;
        double offsetX = 0.0;
        double offsetY = 0.0;
    };

    DropdownList(const VSTGUI::CRect &frameSize, double scale, VSTGUI::CColor accent)
        : VSTGUI::CView(frameSize), scale_(scale > 0.0 ? scale : 1.0), accent_(accent),
          activeText_(T.dialogAccentText) {
        setVisible(false);
        // TRANSPARENT to the container's mouse dispatch: a press this list
        // does not handle goes on to the view under it (the right-click
        // pass-through, onMouseDown).
        setTransparency(true);
    }

    std::function<void(int index)> onSelect;
    std::function<void(int index)> onSelectSubmenu;

    bool isOpen() const { return open_; }
    // The list wears the accent of what opened it: the global one for the scene
    // row's picker (mac `presetStyle: true`), the track one otherwise. The
    // active row's label wears `T.dialogAccentText` unless overridden (mac
    // `StepsDropdownRequest.activeForeground`); setAccent resets it.
    void setAccent(VSTGUI::CColor accent) {
        accent_ = accent;
        activeText_ = T.dialogAccentText;
    }
    void setActiveText(VSTGUI::CColor color) { activeText_ = color; }

    // A default-constructed Layout cannot be a default ARGUMENT here (its member
    // initializers are not usable inside the class body), hence the overload.
    void show(const VSTGUI::CRect &anchor, std::vector<Item> items) {
        show(anchor, std::move(items), Layout{});
    }

    void show(const VSTGUI::CRect &anchor, std::vector<Item> items, const Layout &layout) {
        if (items.empty()) return;
        submenuItems_.clear();
        hoveredRow_ = -1;
        hoveredInSubmenu_ = false;
        items_ = std::move(items);
        columns_ = std::max(1, layout.columns);
        const double spacing = kSpacing * scale_;
        const double padding = kPadding * scale_;
        const double height = PanelHeight(items_, columns_);
        // A grid takes the requested width split into equal cells (mac: the
        // zoom / theme menu asks for 260), else the fixed cycle-picker cell.
        const double cellWidth = columns_ > 1 && layout.width > 0.0
                                     ? (layout.width * scale_ - padding * 2.0 - (columns_ - 1) * spacing) /
                                           columns_
                                     : kGridCellWidth * scale_;
        const double width = columns_ > 1
                                 ? columns_ * cellWidth + (columns_ - 1) * spacing + padding * 2.0
                                 : (layout.width > 0.0 ? layout.width * scale_
                                                       : anchor.getWidth());
        const VSTGUI::CRect frameRect = getViewSize();
        const double margin = kMargin * scale_;
        const double gap = kGap * scale_;
        double top = layout.beside
                         ? anchor.bottom - height + layout.offsetY * scale_
                         : (layout.opensUpward ? anchor.top - height - gap : anchor.bottom + gap) +
                               layout.offsetY * scale_;
        // Slide back inside the frame rather than hang off an edge.
        top = std::min(top, frameRect.bottom - margin - height);
        top = std::max(top, frameRect.top + margin);
        double left = layout.beside
                          ? anchor.right + kGap + layout.offsetX * scale_
                          : (layout.centersOnAnchor || columns_ > 1
                                 ? anchor.left + (anchor.getWidth() - width) / 2.0
                                 : anchor.left) +
                                layout.offsetX * scale_;
        left = std::min(left, frameRect.right - margin - width);
        left = std::max(left, frameRect.left + margin);
        panel_ = VSTGUI::CRect(left, top, left + width, top + height);
        open_ = true;
        setVisible(true);
        setMouseEnabled(true);
        invalid();
    }

    // A SUBMENU beside the row that opened it: the main list stays exactly
    // where it is (mac keeps the parent menu up and slides the side panel out
    // of it). Left of the parent panel (right when there is no room), level
    // with the parent ROW, pulled back inside the frame like any panel here.
    // `columns` > 1 = a row-major grid splitting `width` (the choke groups).
    void showSubmenu(int parentIndex, std::vector<Item> items, double width, int columns = 1) {
        if (!open_ || items.empty() || columns_ != 1) return;
        if (parentIndex < 0 || (std::size_t)parentIndex >= items_.size()) return;
        submenuItems_ = std::move(items);
        submenuParent_ = parentIndex;
        submenuColumns_ = std::max(1, columns);
        const double panelWidth = width > 0.0 ? width * scale_ : panel_.getWidth();
        const double height = PanelHeight(submenuItems_, submenuColumns_);
        const VSTGUI::CRect frameRect = getViewSize();
        const double margin = kMargin * scale_;
        double left = panel_.left - panelWidth;
        if (left < frameRect.left + margin) left = panel_.right;
        left = std::min(left, frameRect.right - margin - panelWidth);
        // Level with the parent row's own top, minus the panel's padding, so
        // the first submenu row lines up with the row that opened it.
        double top = rowRect(parentIndex).top - kPadding * scale_;
        top = std::min(top, frameRect.bottom - margin - height);
        top = std::max(top, frameRect.top + margin);
        submenuPanel_ = VSTGUI::CRect(left, top, left + panelWidth, top + height);
        invalid();
    }

    void hide() {
        if (!open_) return;
        open_ = false;
        items_.clear();
        submenuItems_.clear();
        pressedRow_ = -1;
        pressedInSubmenu_ = false;
        hoveredRow_ = -1;
        hoveredInSubmenu_ = false;
        setVisible(false);
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        if (!open_) return;
        BeginSmoothDraw(context);
        // Backdrop (mac: black @0.1 over the whole editor — light scrim).
        context->setFillColor(VSTGUI::CColor(0, 0, 0, 26));
        context->drawRect(getViewSize(), VSTGUI::kDrawFilled);
        // The pressed row, else the HOVERED one, wears the accent (mac
        // `DropdownRowButtonStyle.hovered`).
        const int litRow = pressedRow_ >= 0 ? pressedRow_ : hoveredRow_;
        const bool litInSubmenu = pressedRow_ >= 0 ? pressedInSubmenu_ : hoveredInSubmenu_;
        DrawPanel(context, panel_, items_, columns_, litInSubmenu ? -1 : litRow);
        if (!submenuItems_.empty()) {
            DrawPanel(context, submenuPanel_, submenuItems_, submenuColumns_, litInSubmenu ? litRow : -1);
        }
        setDirty(false);
    }

    // Rows are BUTTONS: the press highlights the row and the release inside it
    // picks it (mac `DropdownRowButtonStyle`, whose pressed row wears the
    // accent). A click OUTSIDE both panels still dismisses on the press — that
    // is a backdrop, not a button.
    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        if (!(buttons & VSTGUI::kLButton)) {
            // A RIGHT-click outside the panels closes the list AND reaches the
            // view under the backdrop (another pad / track tab opens its own
            // menu at once): not handled = the container dispatches on.
            const bool overPanel = panel_.pointInside(where)
                                   || (!submenuItems_.empty() && submenuPanel_.pointInside(where));
            if ((buttons & VSTGUI::kRButton) && !overPanel) {
                hide();
                return VSTGUI::kMouseEventNotHandled;
            }
            return VSTGUI::kMouseEventHandled;
        }
        // The SUBMENU is on top: its rows answer first, and a click anywhere
        // else closes it without touching the parent menu.
        if (!submenuItems_.empty()) {
            const int row = RowAt(submenuItems_, submenuPanel_, submenuColumns_, where);
            if (row >= 0) {
                pressedRow_ = row;
                pressedInSubmenu_ = true;
                invalid();
                return VSTGUI::kMouseEventHandled;
            }
            if (submenuPanel_.pointInside(where)) return VSTGUI::kMouseEventHandled;
            if (!panel_.pointInside(where)) {
                submenuItems_.clear();
                hide();
                return VSTGUI::kMouseDownEventHandledButDontNeedMovedOrUpEvents;
            }
            if (RowAt(items_, panel_, columns_, where) != submenuParent_) {
                submenuItems_.clear();
                invalid();
            }
            // Fall through: the click may also press a parent row.
        }
        const int selected = RowAt(items_, panel_, columns_, where);
        if (selected >= 0) {
            pressedRow_ = selected;
            pressedInSubmenu_ = false;
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        if (panel_.pointInside(where)) return VSTGUI::kMouseEventHandled;
        hide();
        return VSTGUI::kMouseDownEventHandledButDontNeedMovedOrUpEvents;
    }

    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        if (pressedRow_ < 0 || !(buttons & VSTGUI::kLButton)) {
            Hover(where);
            return VSTGUI::kMouseEventHandled;
        }
        // The press follows the pointer inside its own list and lapses outside.
        const int row = pressedInSubmenu_ ? RowAt(submenuItems_, submenuPanel_, submenuColumns_, where)
                                         : RowAt(items_, panel_, columns_, where);
        if (row != pressedRow_) {
            pressedRow_ = row;
            invalid();
        }
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where,
                                        const VSTGUI::CButtonState &buttons) override {
        (void)buttons;
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        const int row = pressedRow_;
        const bool submenu = pressedInSubmenu_;
        pressedRow_ = -1;
        pressedInSubmenu_ = false;
        if (row < 0) {
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        const int released = submenu ? RowAt(submenuItems_, submenuPanel_, submenuColumns_, where)
                                     : RowAt(items_, panel_, columns_, where);
        if (released != row) {
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        if (submenu) {
            hide();
            if (onSelectSubmenu) onSelectSubmenu(row);
            return VSTGUI::kMouseEventHandled;
        }
        // A submenu row keeps the list up — the submenu it is about to open
        // belongs to it.
        if (items_[(std::size_t)row].opensSubmenu) {
            invalid();
            if (onSelect) onSelect(row);
            return VSTGUI::kMouseEventHandled;
        }
        hide();
        if (onSelect) onSelect(row);
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseCancel() override {
        pressedRow_ = -1;
        pressedInSubmenu_ = false;
        invalid();
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseExited(VSTGUI::CPoint &where, const VSTGUI::CButtonState &buttons) override {
        (void)where;
        (void)buttons;
        if (hoveredRow_ >= 0) {
            hoveredRow_ = -1;
            invalid();
        }
        return VSTGUI::kMouseEventHandled;
    }

    CLASS_METHODS(DropdownList, VSTGUI::CView)

private:
    static constexpr double kRowHeight = 29.0;
    // Row label size in steps points (x scale_ = 0.8 at zoom 1, snapped to a
    // whole pixel by SnapFontSize). Bump here if the menus still read small.
    static constexpr double kRowFontPt = 14.0;
    // 1pt rule with 1pt of padding each side (mac `separatorHeight`): a
    // separator that took a whole row made the menu look gappy.
    static constexpr double kSeparatorHeight = 3.0;
    static constexpr double kSpacing = 1.0;
    static constexpr double kPadding = 3.0;
    static constexpr double kGap = 6.0;
    static constexpr double kMargin = 16.0;
    static constexpr double kGridCellWidth = 62.0;

    // Desktop menus: the row under the pointer lights up; on the MAIN list a
    // submenu row opens its side panel on hover (through `onSelect`, like
    // its click), any other row closes the open one.
    void Hover(const VSTGUI::CPoint &where) {
        int row = -1;
        bool inSubmenu = false;
        if (!submenuItems_.empty()) {
            row = RowAt(submenuItems_, submenuPanel_, submenuColumns_, where);
            inSubmenu = row >= 0 || submenuPanel_.pointInside(where);
        }
        if (!inSubmenu) row = RowAt(items_, panel_, columns_, where);
        if (row == hoveredRow_ && inSubmenu == hoveredInSubmenu_) return;
        hoveredRow_ = row;
        hoveredInSubmenu_ = inSubmenu;
        invalid();
        if (inSubmenu || row < 0) return;
        if (items_[(std::size_t)row].opensSubmenu) {
            if ((submenuItems_.empty() || submenuParent_ != row) && onSelect) onSelect(row);
        } else if (!submenuItems_.empty()) {
            submenuItems_.clear();
        }
    }

    double RowHeightOf(const Item &item) const {
        return (item.separator ? kSeparatorHeight : kRowHeight) * scale_;
    }

    double PanelHeight(const std::vector<Item> &items, int columns) const {
        const double spacing = kSpacing * scale_;
        const double padding = kPadding * scale_;
        if (columns > 1) {
            const int rows = ((int)items.size() + columns - 1) / columns;
            return rows * (kRowHeight * scale_) + (rows - 1) * spacing + padding * 2.0;
        }
        double height = padding * 2.0;
        for (std::size_t i = 0; i < items.size(); ++i) {
            height += RowHeightOf(items[i]);
            if (i + 1 < items.size()) height += spacing;
        }
        return height;
    }

    VSTGUI::CRect RowRectIn(const std::vector<Item> &items, const VSTGUI::CRect &panel,
                            int columns, int index) const {
        const double spacing = kSpacing * scale_;
        const double padding = kPadding * scale_;
        if (columns > 1) {
            const double rowHeight = kRowHeight * scale_;
            const double cellWidth = (panel.getWidth() - padding * 2.0 - (columns - 1) * spacing) / columns;
            const double top =
                panel.top + padding + (double)(index / columns) * (rowHeight + spacing);
            if ((std::size_t)index < items.size() && items[(std::size_t)index].fullWidth) {
                return VSTGUI::CRect(panel.left + padding, top, panel.right - padding, top + rowHeight);
            }
            const double left =
                panel.left + padding + (double)(index % columns) * (cellWidth + spacing);
            return VSTGUI::CRect(left, top, left + cellWidth, top + rowHeight);
        }
        double top = panel.top + padding;
        for (int i = 0; i < index && (std::size_t)i < items.size(); ++i) {
            top += RowHeightOf(items[(std::size_t)i]) + spacing;
        }
        const double height =
            (std::size_t)index < items.size() ? RowHeightOf(items[(std::size_t)index])
                                              : kRowHeight * scale_;
        return VSTGUI::CRect(panel.left + padding, top, panel.right - padding, top + height);
    }

    VSTGUI::CRect rowRect(int index) const {
        return RowRectIn(items_, panel_, columns_, index);
    }

    int RowAt(const std::vector<Item> &items, const VSTGUI::CRect &panel, int columns,
              const VSTGUI::CPoint &where) const {
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (items[i].separator || !items[i].enabled) continue;
            if (RowRectIn(items, panel, columns, (int)i).pointInside(where)) return (int)i;
        }
        return -1;
    }

    void DrawPanel(VSTGUI::CDrawContext *context, const VSTGUI::CRect &panel,
                   const std::vector<Item> &items, int columns, int pressedRow) const {
        // Matches mac `PresetDropdownPanel` (theme `dialogBg` / `dialogBorder` /
        // `dialogText`, so light and dark themes both read cleanly).
        FillRound(context, panel, 5.0 * scale_, T.dialogBg);
        StrokeRound(context, panel, 5.0 * scale_, T.dialogBorder);
        for (std::size_t i = 0; i < items.size(); ++i) {
            const VSTGUI::CRect row = RowRectIn(items, panel, columns, (int)i);
            if (items[i].separator) {
                context->setFrameColor(T.dialogBorder);
                context->setLineWidth(1.0);
                const double middle = row.top + row.getHeight() / 2.0;
                context->drawLine(VSTGUI::CPoint(row.left + 8.0 * scale_, middle),
                                  VSTGUI::CPoint(row.right - 8.0 * scale_, middle));
                continue;
            }
            // A row under the pointer reads as active until it is let go (mac
            // `highlighted = active || isPressed`).
            const bool on = items[i].active || (int)i == pressedRow;
            const bool swatch = items[i].swatch;
            // ONLY the active row (and a swatch, which IS its value) carries a
            // fill; everything else is a bare label on the panel, like the mac.
            if (swatch) {
                FillRound(context, row, 4.0 * scale_, items[i].swatchColor);
                if (on) StrokeRound(context, row, 4.0 * scale_, VSTGUI::CColor(255, 255, 255, 153));
            } else if (on) {
                FillRound(context, row, 4.0 * scale_, accent_);
            }
            // BOLD, not semibold: at zoom 1 the rows are ~10px and the lighter
            // weight smeared into the anti-aliasing.
            context->setFont(SystemBold(kRowFontPt * scale_));
            VSTGUI::CColor textColor = swatch ? kMSActiveText
                                       : on   ? activeText_
                                              : Fade(T.dialogText, items[i].emphasized ? 1.0 : 0.8);
            if (!items[i].enabled) {
                textColor.alpha = (std::uint8_t)std::lround(textColor.alpha * 0.35);
            }
            context->setFontColor(textColor);
            VSTGUI::CRect text = row;
            text.left += (columns > 1 ? 10.0 : 12.0) * scale_;
            text.right -= 8.0 * scale_;
            context->drawString(items[i].label.c_str(), text, VSTGUI::kLeftText);
            const double labelRight = text.left + context->getStringWidth(items[i].label.c_str());
            if (items[i].emphasized) {
                const double r = 2.0 * scale_;
                const VSTGUI::CPoint c(labelRight + 6.0 * scale_, row.getCenter().y);
                FillRound(context, VSTGUI::CRect(c.x - r, c.y - r, c.x + r, c.y + r), r, on ? activeText_ : accent_);
            }
        }
    }

    double scale_;
    VSTGUI::CColor accent_;
    VSTGUI::CColor activeText_ = kMSActiveText;
    std::vector<Item> items_;
    VSTGUI::CRect panel_;
    // The submenu (empty = none), its panel, and the row it hangs off.
    std::vector<Item> submenuItems_;
    VSTGUI::CRect submenuPanel_;
    int submenuParent_ = -1;
    int submenuColumns_ = 1;
    // The row the pointer hovers (-1 = none) and which list it belongs to.
    int hoveredRow_ = -1;
    bool hoveredInSubmenu_ = false;
    // The row a press is on (-1 = none) and which list it belongs to.
    int pressedRow_ = -1;
    bool pressedInSubmenu_ = false;
    int columns_ = 1;
    bool open_ = false;
};

// Settings dialog (mac `SettingsDialog`): a 560-wide modal with the "Show help
// tooltips" checkbox on top, the Theme row (dropdown field / Add... / Delete)
// and a hint under it. Sample's Sequencer
// Color and UI max width rows are still in here behind their `kShows*` flags.
// 10 radius, a 130-wide label column with 24 to its control, 32-tall fields.
//
// The colour field only ARMS the picker: the editor owns the one DropdownList
// (added to the frame AFTER this view, so the list draws over the panel) and
// answers back through `setColorHex`. The width field is the mac's scroll
// field — vertical drag steps the value, a double click resets it to the
// recommendation — but it commits on RELEASE, since every commit resizes the
// host window and would otherwise slide out from under the pointer mid-drag.
class SettingsDialog : public VSTGUI::CView {
public:
    // SequencerStore.drumsUIMaxWidthRange / Step, and the VST3 default, which
    // doubles as the mac dialog's "Desktop/Laptop recommendation".
    static constexpr int kUIMaxWidthMin = 1000;
    static constexpr int kUIMaxWidthMax = 2000;
    static constexpr int kUIMaxWidthStep = 50;
    static constexpr int kUIMaxWidthRecommended = 2000;
    // The "UI max width" row is iPad-only (mac `DrumsFeatures
    // .showsUIMaxWidthSetting`): on desktop the window resizes freely and the
    // zoom menu does that job. The row's code stays for a one-line re-enable.
    static constexpr bool kShowsUIMaxWidthSetting = false;
    // The "Sequencer Color" row (mac `DrumsFeatures.showsSequencerColorSetting`):
    // OFF since the theme paints the sequencer (`sequencer_active_*` /
    // `sequencer_events`). The row's code stays for a one-line re-enable.
    static constexpr bool kShowsSequencerColorSetting = false;
    // Row labels / field values and the notes, in steps points (mac
    // `DrumsSettingsDialogLayer.labelFontSize` / `noteFontSize`): two above the
    // parent's Track settings modal, the x0.8 design space made 13 / 12 small.
    static constexpr double kLabelFontPt = 15.0;
    static constexpr double kNoteFontPt = 14.0;

    SettingsDialog(const VSTGUI::CRect &frameSize, double scale)
        : VSTGUI::CView(frameSize), scale_(scale > 0.0 ? scale : 1.0) {
        setVisible(false);
    }

    std::function<void(const VSTGUI::CRect &anchor)> onOpenColorPicker;
    // Theme row (mac `DrumsSettingsDialogLayer` Theme / Add... / Delete).
    std::function<void(const VSTGUI::CRect &anchor)> onOpenThemePicker;
    std::function<void()> onAddTheme;
    std::function<void()> onDeleteTheme;
    std::function<void(int width)> onUIMaxWidth;
    // "Open library folder (xx MB)" (mac Settings): reveals the LIBRARY root
    // in Explorer. The editor feeds the size when it opens the dialog.
    std::function<void()> onOpenLocalData;
    // Library row (mac Settings "Library"): Change... picks a folder, Default
    // goes back to Documents\Oxo Music\Oxo Drums. JUST a pointer: nothing moves.
    std::function<void()> onChangeLibrary;
    std::function<void()> onDefaultLibrary;
    // "Show help tooltips" (the OPTIONAL tips): a click asks the editor to
    // flip the preference, which answers back through `setShowHelpTooltips`.
    std::function<void()> onToggleHelpTooltips;
    // "Enable recording from Chrome extension (experimental)": same contract,
    // answered through `setChromeInputEnabled`.
    std::function<void()> onToggleChromeInput;
    // The extension's repository link at the end of that row.
    std::function<void(const char *url)> onOpenURL;
    static constexpr const char *kChromeExtensionURL = "https://github.com/chab/oxo_chrome_extension.git";
    static constexpr const char *kThemeEditorURL = "https://oxo-music.com/products/oxo_drums/theme_editor";
    static constexpr const char *kThemeEditorLinkText = "oxo-music.com/products/oxo_drums/theme_editor";
    // Shortcuts tab (mac `DrumsShortcutsPane`): edits `shortcuts::Shared()`,
    // then asks the editor to save it.
    std::function<void()> onShortcutsChanged;
    std::function<void()> onClose;

    bool isOpen() const { return open_; }
    // A Shortcuts row waits for its keys: the editor's keyboard hook hands
    // every key press to `captureShortcut` (Escape cancels).
    bool isRecordingShortcut() const { return open_ && tab_ == Tab::kShortcuts && recording_ >= 0; }
    void captureShortcut(const VSTGUI::KeyboardEvent &event) {
        if (!isRecordingShortcut()) return;
        if (event.virt == VSTGUI::VirtualKey::Escape) {
            recording_ = -1;
            invalid();
            return;
        }
        const std::optional<shortcuts::Shortcut> shortcut = shortcuts::FromEvent(event);
        if (!shortcut.has_value()) return;
        const auto command = (shortcuts::Command)recording_;
        recording_ = -1;
        const std::optional<shortcuts::Command> displaced = shortcuts::Shared().set(*shortcut, command);
        notice_ = displaced.has_value() ? DisplacedNotice(*shortcut, *displaced) : std::string();
        invalid();
        if (onShortcutsChanged) onShortcutsChanged();
    }
    void setShowHelpTooltips(bool shows) {
        if (showHelpTooltips_ == shows) return;
        showHelpTooltips_ = shows;
        if (open_) invalid();
    }
    void setChromeInputEnabled(bool enabled) {
        if (chromeInputEnabled_ == enabled) return;
        chromeInputEnabled_ = enabled;
        if (open_) invalid();
    }
    // The preset name the theme paints like ("Custom" when none), whether the
    // Delete button is live (a USER theme is on screen), and the last Add /
    // Delete failure shown under the hint (empty = none).
    void setTheme(const std::string &name, bool deletable, const std::string &error) {
        if (themeName_ == name && themeDeletable_ == deletable && themeError_ == error) return;
        themeName_ = name;
        themeDeletable_ = deletable;
        themeError_ = error;
        if (open_) invalid();
    }
    VSTGUI::CRect themeFieldRect() const { return LayoutNow().themeField; }
    void setLibrary(const std::string &path, bool isDefault) {
        if (libraryPath_ == path && libraryIsDefault_ == isDefault) return;
        libraryPath_ = path;
        libraryIsDefault_ = isDefault;
        if (open_) invalid();
    }
    void setLocalDataBytes(std::uintmax_t bytes) {
        if (localDataBytes_ == bytes) return;
        localDataBytes_ = bytes;
        if (open_) invalid();
    }
    void setColorHex(int hex) {
        if (colorHex_ == hex) return;
        colorHex_ = hex;
        if (open_) invalid();
    }
    void setUIMaxWidth(int width) {
        if (uiMaxWidth_ == width) return;
        uiMaxWidth_ = width;
        if (open_) invalid();
    }
    // The row follows the sequencer master switch, like the mac's
    // `if store.useSequencer`.
    // `shows` = sequencer ON (the cap only bites then); the feature flag wins.
    void setShowsUIMaxWidth(bool shows) {
        shows = shows && kShowsUIMaxWidthSetting;
        if (showsUIMaxWidth_ == shows) return;
        showsUIMaxWidth_ = shows;
        if (open_) invalid();
    }

    VSTGUI::CRect colorFieldRect() const { return LayoutNow().colorField; }

    void show() {
        if (open_) return;
        open_ = true;
        dragging_ = false;
        tab_ = Tab::kGeneral;
        recording_ = -1;
        notice_.clear();
        setVisible(true);
        setMouseEnabled(true);
        invalid();
    }

    void hide() {
        if (!open_) return;
        open_ = false;
        dragging_ = false;
        dragPreview_.reset();
        recording_ = -1;
        pressed_ = Pressed::kNone;
        pressInside_ = true;
        SetHoverHand(false);
        setVisible(false);
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        if (!open_) return;
        BeginSmoothDraw(context);
        const Layout layout = LayoutNow();
        context->setFillColor(VSTGUI::CColor(0, 0, 0, 140)); // backdrop @0.55
        context->drawRect(getViewSize(), VSTGUI::kDrawFilled);
        FillRound(context, layout.panel, 10.0 * scale_, kPanel);
        StrokeRound(context, layout.panel, 10.0 * scale_, kTopBarBorder);

        context->setFont(SystemBold(13.0 * scale_));
        context->setFontColor(kTopBarText);
        context->drawString("Settings", layout.title, VSTGUI::kLeftText);
        DrawClose(context, layout.close);

        // The tabs (mac `tabBar`): icon over label, the open one on a field
        // plate in the accent colour.
        static constexpr const char *kTabLabels[2] = {"General", "Shortcuts"};
        for (int i = 0; i < 2; ++i) {
            const VSTGUI::CRect &tab = layout.tabs[i];
            const bool selected = (int)tab_ == i;
            if (selected) {
                FillRound(context, tab, 7.0 * scale_, kStepsStep);
                StrokeRound(context, tab, 7.0 * scale_, kBorder);
            }
            const VSTGUI::CColor color =
                selected || Held(i == 0 ? Pressed::kTabGeneral : Pressed::kTabShortcuts) ? kBeige : kMutedBright;
            DrawTabIcon(context, i, VSTGUI::CPoint(tab.getCenter().x, tab.top + 21.0 * scale_), color);
            context->setFont(SystemSemibold(kNoteFontPt * scale_));
            context->setFontColor(color);
            context->drawString(kTabLabels[i],
                                VSTGUI::CRect(tab.left, tab.top + 36.0 * scale_, tab.right, tab.bottom - 6.0 * scale_),
                                VSTGUI::kCenterText);
        }

        context->setFont(SystemNormal(kLabelFontPt * scale_));
        context->setFontColor(Fade(kTopBarMuted, 0.78));
        context->drawString("Settings are applied to all instances of Oxo Drums",
                            layout.subtitle, VSTGUI::kLeftText);
        context->setFillColor(Fade(kTopBarMuted, 0.35));
        context->drawRect(layout.divider, VSTGUI::kDrawFilled);

        if (tab_ == Tab::kShortcuts) {
            DrawShortcuts(context, layout);
            setDirty(false);
            return;
        }

        // The checkboxes (mac `settingsCheckbox`).
        DrawCheckRow(context, layout.helpTooltips, "Show help tooltips", showHelpTooltips_,
                     Held(Pressed::kHelpTooltips));
        DrawCheckRow(context, layout.chromeInput, kChromeInputLabel, chromeInputEnabled_,
                     Held(Pressed::kChromeInput));
        {
            // " (experimental -> <link>)" after the label: only the URL is a
            // link (underlined, beige; text colour while held). Measured here,
            // the hit rects follow from the cached offsets (`LayoutNow`).
            context->setFont(SystemSemibold(kLabelFontPt * scale_));
            const double labelLeft = 22.0 * scale_; // DrawCheckRow: box 14 + gap 8
            const double labelEnd = labelLeft + context->getStringWidth(kChromeInputLabel);
            const double linkLeft = labelEnd + context->getStringWidth(" (experimental -> ");
            const double linkWidth = context->getStringWidth(kChromeExtensionURL);
            chromeLabelEnd_ = labelEnd;
            chromeLinkLeft_ = linkLeft;
            chromeLinkWidth_ = linkWidth;
            const VSTGUI::CRect &row = layout.chromeInput;
            context->setFontColor(kTopBarText);
            context->drawString(" (experimental -> ",
                                VSTGUI::CRect(row.left + labelEnd, row.top, row.left + linkLeft, row.bottom),
                                VSTGUI::kLeftText);
            const VSTGUI::CRect link(row.left + linkLeft, row.top, row.left + linkLeft + linkWidth, row.bottom);
            const VSTGUI::CColor linkColor = Held(Pressed::kChromeLink) ? kTopBarText : kBeige;
            context->setFontColor(linkColor);
            context->drawString(kChromeExtensionURL, link, VSTGUI::kLeftText);
            context->setFillColor(linkColor);
            context->drawRect(VSTGUI::CRect(link.left, link.getCenter().y + 7.0 * scale_, link.right,
                                            link.getCenter().y + 8.0 * scale_),
                              VSTGUI::kDrawFilled);
            context->setFontColor(kTopBarText);
            context->drawString(")", VSTGUI::CRect(link.right, row.top, link.right + 10.0 * scale_, row.bottom),
                                VSTGUI::kLeftText);
        }

        DrawRowLabel(context, layout.themeLabel, "Theme");
        FillRound(context, layout.themeField, 4.0 * scale_, kStepsStep);
        StrokeRound(context, layout.themeField, 4.0 * scale_,
                    Held(Pressed::kTheme) ? kBeige : kBorder);
        DrawFieldText(context, layout.themeField, themeName_, kTopBarText);
        DrawDownChevron(context, layout.themeField, kTopBarMuted);
        DrawButton(context, layout.addButton, "Add...", Held(Pressed::kAdd), true);
        DrawButton(context, layout.deleteButton, "Delete", Held(Pressed::kDelete), themeDeletable_);
        {
            context->setFont(SystemNormal(kNoteFontPt * scale_));
            const VSTGUI::CColor muted = Fade(kTopBarMuted, 0.78);
            const char *prefix = "Create your own theme on ";
            const double linkLeft = context->getStringWidth(prefix);
            const double linkWidth = context->getStringWidth(kThemeEditorLinkText);
            themeLinkLeft_ = linkLeft;
            themeLinkWidth_ = linkWidth;
            const VSTGUI::CRect &row = layout.themeHint[0];
            context->setFontColor(muted);
            context->drawString(prefix, VSTGUI::CRect(row.left, row.top, row.left + linkLeft, row.bottom),
                                VSTGUI::kLeftText);
            const VSTGUI::CRect link(row.left + linkLeft, row.top, row.left + linkLeft + linkWidth, row.bottom);
            const VSTGUI::CColor linkColor = Held(Pressed::kThemeLink) ? kTopBarText : kBeige;
            context->setFontColor(linkColor);
            context->drawString(kThemeEditorLinkText, link, VSTGUI::kLeftText);
            context->setFillColor(linkColor);
            context->drawRect(VSTGUI::CRect(link.left, link.bottom - 3.0 * scale_, link.right,
                                            link.bottom - 2.0 * scale_),
                              VSTGUI::kDrawFilled);
            context->setFontColor(muted);
            context->drawString(",", VSTGUI::CRect(link.right, row.top, link.right + 10.0 * scale_, row.bottom),
                                VSTGUI::kLeftText);
            context->drawString("save it as a file on your computer and add it here.",
                                layout.themeHint[1], VSTGUI::kLeftText);
        }
        if (!themeError_.empty()) {
            context->setFontColor(kBeige);
            context->drawString(themeError_.c_str(), layout.themeError, VSTGUI::kLeftText);
        }
        // The content LIBRARY (User + Packs): a path field, Change... / Default.
        DrawRowLabel(context, layout.libraryLabel, "Library");
        FillRound(context, layout.libraryField, 4.0 * scale_, kStepsStep);
        StrokeRound(context, layout.libraryField, 4.0 * scale_, kBorder);
        {
            // Head-truncated: the END of a path tells folders apart.
            context->setFont(SystemNormal(kNoteFontPt * scale_));
            VSTGUI::CRect inner = layout.libraryField;
            inner.left += 10.0 * scale_;
            inner.right -= 8.0 * scale_;
            std::string shown = libraryPath_;
            if (context->getStringWidth(shown.c_str()) > inner.getWidth()) {
                while (shown.size() > 1 && context->getStringWidth(("\xE2\x80\xA6" + shown).c_str()) > inner.getWidth()) shown.erase(0, 1);
                shown = "\xE2\x80\xA6" + shown;
            }
            context->setFontColor(kTopBarText);
            context->drawString(shown.c_str(), inner, VSTGUI::kLeftText);
        }
        DrawButton(context, layout.libraryChange, "Change...", Held(Pressed::kLibraryChange), true);
        DrawButton(context, layout.libraryDefault, "Default", Held(Pressed::kLibraryDefault), !libraryIsDefault_);
        context->setFont(SystemNormal(kNoteFontPt * scale_));
        context->setFontColor(Fade(kTopBarMuted, 0.78));
        context->drawString("Your presets, tracks, kits, pads, samples, recordings and packs.",
                            layout.libraryHint[0], VSTGUI::kLeftText);
        context->drawString("Changing it moves nothing: move the folder yourself first.",
                            layout.libraryHint[1], VSTGUI::kLeftText);
        // Nothing is ever deleted there by us, the user cleans up from
        // Explorer. Underlined like the mac link, beige while held.
        {
            const std::string label = "Open library folder (" + FormatBytes(localDataBytes_) + ")";
            context->setFont(SystemNormal(kNoteFontPt * scale_));
            const VSTGUI::CColor color = Held(Pressed::kLocalData) ? kBeige : Fade(kTopBarMuted, 0.78);
            context->setFontColor(color);
            const double tw = context->getStringWidth(label.c_str());
            localDataWidth_ = tw;
            context->drawString(label.c_str(),
                                VSTGUI::CRect(layout.localDataLink.left, layout.localDataLink.top,
                                              layout.localDataLink.left + tw + 4.0 * scale_,
                                              layout.localDataLink.bottom),
                                VSTGUI::kLeftText);
            context->setFillColor(color);
            context->drawRect(VSTGUI::CRect(layout.localDataLink.left, layout.localDataLink.bottom - 3.0 * scale_,
                                            layout.localDataLink.left + tw, layout.localDataLink.bottom - 2.0 * scale_),
                              VSTGUI::kDrawFilled);
        }

        if (kShowsSequencerColorSetting) {
            DrawRowLabel(context, layout.colorLabel, "Sequencer Color");
            // The colour field wears the value itself, with the mac's near-black
            // label and chevron on top of it.
            FillRound(context, layout.colorField, 4.0 * scale_, Hex((std::uint32_t)colorHex_));
            StrokeRound(context, layout.colorField, 4.0 * scale_,
                        Held(Pressed::kColor) ? kBeige : kBorder);
            DrawFieldText(context, layout.colorField, HexLabel(colorHex_),
                          VSTGUI::CColor(0, 0, 0, 255));
            DrawDownChevron(context, layout.colorField, VSTGUI::CColor(0, 0, 0, 255));
        }

        if (showsUIMaxWidth_) {
            DrawRowLabel(context, layout.widthLabel, "UI max width");
            FillRound(context, layout.widthField, 4.0 * scale_, kStepsStep);
            StrokeRound(context, layout.widthField, 4.0 * scale_, kBorder);
            DrawFieldText(context, layout.widthField, std::to_string(DisplayWidth()),
                          kTopBarText);
            DrawUpDownChevrons(context, layout.widthField);
            context->setFont(SystemNormal(kNoteFontPt * scale_));
            context->setFontColor(Fade(kTopBarMuted, 0.78));
            for (int i = 0; i < kHintLineCount; ++i) {
                context->drawString(HintLine(i).c_str(), layout.hint[i], VSTGUI::kLeftText);
            }
        }
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventHandled;
        const Layout layout = LayoutNow();
        // The backdrop closes on the press; the two BUTTONS fire on the release.
        if (!layout.panel.pointInside(where)) {
            Close();
            return VSTGUI::kMouseDownEventHandledButDontNeedMovedOrUpEvents;
        }
        if (layout.close.pointInside(where)) {
            pressed_ = Pressed::kClose;
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        for (int i = 0; i < 2; ++i) {
            if (!layout.tabs[i].pointInside(where)) continue;
            pressed_ = i == 0 ? Pressed::kTabGeneral : Pressed::kTabShortcuts;
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        if (tab_ == Tab::kShortcuts) {
            const shortcuts::Store &store = shortcuts::Shared();
            for (int i = 0; i < shortcuts::kCommandCount; ++i) {
                const ShortcutRowRects &row = layout.rows[(std::size_t)i];
                const auto command = (shortcuts::Command)i;
                Pressed hit = Pressed::kNone;
                if (row.field.pointInside(where)) hit = Pressed::kShortcutField;
                else if (store.isCustom(command) && row.reset.pointInside(where)) hit = Pressed::kShortcutReset;
                else if (store.shortcut(command).has_value() && row.clear.pointInside(where)) hit = Pressed::kShortcutClear;
                if (hit == Pressed::kNone) continue;
                pressed_ = hit;
                pressedRow_ = i;
                invalid();
                return VSTGUI::kMouseEventHandled;
            }
            if (store.hasCustom() && layout.restore.pointInside(where)) {
                pressed_ = Pressed::kRestoreShortcuts;
                invalid();
            }
            return VSTGUI::kMouseEventHandled;
        }
        if (layout.helpTooltips.pointInside(where)) {
            pressed_ = Pressed::kHelpTooltips;
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        if (layout.chromeLink.pointInside(where)) {
            pressed_ = Pressed::kChromeLink;
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        if (layout.chromeInput.pointInside(where)) {
            pressed_ = Pressed::kChromeInput;
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        if (kShowsSequencerColorSetting && layout.colorField.pointInside(where)) {
            pressed_ = Pressed::kColor;
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        if (layout.themeField.pointInside(where)) {
            pressed_ = Pressed::kTheme;
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        if (layout.addButton.pointInside(where)) {
            pressed_ = Pressed::kAdd;
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        if (themeDeletable_ && layout.deleteButton.pointInside(where)) {
            pressed_ = Pressed::kDelete;
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        if (layout.themeLink.pointInside(where)) {
            pressed_ = Pressed::kThemeLink;
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        if (layout.libraryChange.pointInside(where)) {
            pressed_ = Pressed::kLibraryChange;
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        if (!libraryIsDefault_ && layout.libraryDefault.pointInside(where)) {
            pressed_ = Pressed::kLibraryDefault;
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        if (layout.localDataLink.pointInside(where)) {
            pressed_ = Pressed::kLocalData;
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        if (showsUIMaxWidth_ && layout.widthField.pointInside(where)) {
            if (buttons.isDoubleClick()) {
                if (uiMaxWidth_ != kUIMaxWidthRecommended && onUIMaxWidth) {
                    onUIMaxWidth(kUIMaxWidthRecommended);
                }
                return VSTGUI::kMouseDownEventHandledButDontNeedMovedOrUpEvents;
            }
            dragging_ = true;
            dragStartY_ = where.y;
            dragStartValue_ = uiMaxWidth_;
            return VSTGUI::kMouseEventHandled;
        }
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        if (!(buttons & VSTGUI::kLButton)) {
            const Layout layout = LayoutNow();
            const bool overLink = tab_ == Tab::kGeneral
                                  && (layout.themeLink.pointInside(where)
                                      || layout.chromeLink.pointInside(where)
                                      || layout.localDataLink.pointInside(where));
            SetHoverHand(overLink);
            return VSTGUI::kMouseEventHandled;
        }
        if (pressed_ != Pressed::kNone) {
            const Layout layout = LayoutNow();
            const VSTGUI::CRect &rect = PressedRect(layout, pressed_);
            const bool inside = rect.pointInside(where);
            if (inside != pressInside_) {
                pressInside_ = inside;
                invalid();
            }
            return VSTGUI::kMouseEventHandled;
        }
        if (!dragging_) return VSTGUI::kMouseEventNotHandled;
        // mac DrumsSettingsScrollIntField: 10 pixels per step, up = larger.
        const int steps = (int)std::lround(-(where.y - dragStartY_) / (10.0 * scale_));
        const int next = Normalized(dragStartValue_ + steps * kUIMaxWidthStep);
        if (!dragPreview_.has_value() || *dragPreview_ != next) {
            dragPreview_ = next;
            invalid();
        }
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where,
                                        const VSTGUI::CButtonState &buttons) override {
        (void)buttons;
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        if (pressed_ != Pressed::kNone) {
            const Pressed pressed = pressed_;
            pressed_ = Pressed::kNone;
            pressInside_ = true;
            const Layout layout = LayoutNow();
            invalid();
            if (!PressedRect(layout, pressed).pointInside(where)) return VSTGUI::kMouseEventHandled;
            switch (pressed) {
                case Pressed::kClose: Close(); break;
                case Pressed::kHelpTooltips: if (onToggleHelpTooltips) onToggleHelpTooltips(); break;
                case Pressed::kChromeInput: if (onToggleChromeInput) onToggleChromeInput(); break;
                case Pressed::kChromeLink: if (onOpenURL) onOpenURL(kChromeExtensionURL); break;
                case Pressed::kColor: if (onOpenColorPicker) onOpenColorPicker(layout.colorField); break;
                case Pressed::kTheme: if (onOpenThemePicker) onOpenThemePicker(layout.themeField); break;
                case Pressed::kAdd: if (onAddTheme) onAddTheme(); break;
                case Pressed::kDelete: if (onDeleteTheme) onDeleteTheme(); break;
                case Pressed::kThemeLink: if (onOpenURL) onOpenURL(kThemeEditorURL); break;
                case Pressed::kLocalData: if (onOpenLocalData) onOpenLocalData(); break;
                case Pressed::kLibraryChange: if (onChangeLibrary) onChangeLibrary(); break;
                case Pressed::kLibraryDefault: if (onDefaultLibrary) onDefaultLibrary(); break;
                case Pressed::kTabGeneral:
                case Pressed::kTabShortcuts:
                    tab_ = pressed == Pressed::kTabGeneral ? Tab::kGeneral : Tab::kShortcuts;
                    recording_ = -1;
                    notice_.clear();
                    break;
                case Pressed::kShortcutField:
                    notice_.clear();
                    recording_ = recording_ == pressedRow_ ? -1 : pressedRow_;
                    break;
                case Pressed::kShortcutReset: {
                    const auto command = (shortcuts::Command)pressedRow_;
                    const std::optional<shortcuts::Shortcut> original = shortcuts::Info(command).defaults;
                    recording_ = -1;
                    notice_.clear();
                    const std::optional<shortcuts::Command> displaced = shortcuts::Shared().set(original, command);
                    if (original.has_value() && displaced.has_value()) notice_ = DisplacedNotice(*original, *displaced);
                    if (onShortcutsChanged) onShortcutsChanged();
                    break;
                }
                case Pressed::kShortcutClear:
                    recording_ = -1;
                    notice_.clear();
                    shortcuts::Shared().set(std::nullopt, (shortcuts::Command)pressedRow_);
                    if (onShortcutsChanged) onShortcutsChanged();
                    break;
                case Pressed::kRestoreShortcuts:
                    recording_ = -1;
                    notice_.clear();
                    shortcuts::Shared().resetAll();
                    if (onShortcutsChanged) onShortcutsChanged();
                    break;
                case Pressed::kNone: break;
            }
            return VSTGUI::kMouseEventHandled;
        }
        const bool dragged = dragging_;
        const std::optional<int> preview = dragPreview_;
        dragging_ = false;
        dragPreview_.reset();
        if (dragged) {
            invalid();
            // Commit on release: the value resizes the host window.
            if (preview.has_value() && *preview != uiMaxWidth_ && onUIMaxWidth) {
                onUIMaxWidth(*preview);
            }
        }
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseExited(VSTGUI::CPoint &where,
                                            const VSTGUI::CButtonState &buttons) override {
        (void)where;
        (void)buttons;
        SetHoverHand(false);
        return VSTGUI::kMouseEventHandled;
    }

    // Modal: nothing underneath may react to a wheel.
    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (open_) event.consumed = true;
    }

    CLASS_METHODS(SettingsDialog, VSTGUI::CView)

private:
    static constexpr int kHintLineCount = 3;

    enum class Tab { kGeneral, kShortcuts };

    struct ShortcutRowRects {
        VSTGUI::CRect row, title, reset, field, clear;
        bool striped = false;
    };

    struct Layout {
        VSTGUI::CRect panel, title, close, tabs[2], subtitle, divider;
        // Shortcuts tab.
        VSTGUI::CRect shortcutsNote[2];
        std::array<VSTGUI::CRect, shortcuts::kCommandCount> groupHeader, groupRule;
        std::array<const char *, shortcuts::kCommandCount> groupName{};
        int groupCount = 0;
        std::array<ShortcutRowRects, shortcuts::kCommandCount> rows;
        VSTGUI::CRect notice, restore;
        VSTGUI::CRect helpTooltips, chromeInput, chromeLink;
        VSTGUI::CRect themeLabel, themeField, addButton, deleteButton, themeHint[2], themeLink, themeError, localDataLink;
        VSTGUI::CRect libraryLabel, libraryField, libraryChange, libraryDefault, libraryHint[2];
        VSTGUI::CRect colorLabel, colorField;
        VSTGUI::CRect widthLabel, widthField;
        VSTGUI::CRect hint[kHintLineCount];
    };

    // mac points (DrumsSettingsDialogLayer), scaled by the steps zoom.
    double Padding() const { return 18.0 * scale_; }
    double RowHeight() const { return 32.0 * scale_; }
    double LabelColumn() const { return 130.0 * scale_; }
    double LabelGap() const { return 24.0 * scale_; }
    double LineHeight() const { return 18.0 * scale_; }
    double CheckRowHeight() const { return 22.0 * scale_; }
    double TabHeight() const { return 62.0 * scale_; }
    double ShortcutRowHeight() const { return 40.0 * scale_; }

    // The Theme row + its two hint lines (+ an error line), then the
    // colour row and the width row, each 16 below the one before.
    double GeneralContentHeight() const {
        double height = CheckRowHeight() + 16.0 * scale_; // Show help tooltips
        height += CheckRowHeight() + 16.0 * scale_;        // Enable recording from Chrome extension
        height += RowHeight() + 6.0 * scale_ + LineHeight() * 2.0;
        if (!themeError_.empty()) height += LineHeight();
        height += 16.0 * scale_ + RowHeight() + 6.0 * scale_ + LineHeight() * 2.0; // Library
        height += 8.0 * scale_ + LineHeight();
        if (kShowsSequencerColorSetting) height += 16.0 * scale_ + RowHeight();
        if (showsUIMaxWidth_) {
            height += 16.0 * scale_ + RowHeight() + 6.0 * scale_ +
                      LineHeight() * (double)kHintLineCount;
        }
        return height;
    }

    // The two note lines, each group (title, rule, rows), Restore Defaults.
    // Same walk as `LayoutShortcuts`.
    double ShortcutsContentHeight() const {
        Layout scratch;
        return LayoutShortcuts(scratch, 0.0, 0.0, 100.0);
    }

    // Returns the height used.
    double LayoutShortcuts(Layout &layout, double top, double left, double right) const {
        double y = top;
        for (int i = 0; i < 2; ++i) {
            layout.shortcutsNote[i] = VSTGUI::CRect(left, y, right, y + LineHeight());
            y += LineHeight();
        }
        y += 12.0 * scale_;
        const char *group = nullptr;
        int indexInGroup = 0;
        const double icon = 22.0 * scale_;
        const double inset = 8.0 * scale_;
        for (int i = 0; i < shortcuts::kCommandCount; ++i) {
            const shortcuts::CommandInfo &info = shortcuts::Commands()[(std::size_t)i];
            if (group == nullptr || std::strcmp(group, info.group) != 0) {
                if (group != nullptr) y += 12.0 * scale_;
                group = info.group;
                indexInGroup = 0;
                const int g = layout.groupCount++;
                layout.groupName[(std::size_t)g] = info.group;
                layout.groupHeader[(std::size_t)g] = VSTGUI::CRect(left + 10.0 * scale_, y, right, y + LineHeight());
                y += LineHeight() + 4.0 * scale_;
                layout.groupRule[(std::size_t)g] = VSTGUI::CRect(left, y, right, y + 1.0);
                y += 1.0 + 4.0 * scale_;
            }
            ShortcutRowRects &row = layout.rows[(std::size_t)i];
            row.striped = indexInGroup++ % 2 == 1;
            row.row = VSTGUI::CRect(left, y, right, y + ShortcutRowHeight());
            const double cy = row.row.getCenter().y;
            row.clear = VSTGUI::CRect(right - inset - icon, cy - icon / 2.0, right - inset, cy + icon / 2.0);
            row.field = VSTGUI::CRect(row.clear.left - inset - 200.0 * scale_, cy - 14.0 * scale_,
                                      row.clear.left - inset, cy + 14.0 * scale_);
            row.reset = VSTGUI::CRect(row.field.left - inset - icon, cy - icon / 2.0, row.field.left - inset,
                                      cy + icon / 2.0);
            row.title = VSTGUI::CRect(left + 12.0 * scale_, row.row.top, row.reset.left - inset, row.row.bottom);
            y += ShortcutRowHeight();
        }
        y += 16.0 * scale_;
        const double restoreWidth = 170.0 * scale_;
        layout.restore = VSTGUI::CRect(right - restoreWidth, y, right, y + RowHeight());
        layout.notice = VSTGUI::CRect(left, y, layout.restore.left - 12.0 * scale_, y + RowHeight());
        y += RowHeight();
        return y - top;
    }

    Layout LayoutNow() const {
        Layout layout;
        const VSTGUI::CRect view = getViewSize();
        const double width = 880.0 * scale_;
        const double header = 20.0 * scale_;
        const double gap = 12.0 * scale_;
        const double subtitle = 18.0 * scale_;
        // Both tabs share the panel, sized for the taller: a tab switch never
        // moves it (mac: both laid out, the hidden one transparent).
        double height = Padding() * 2.0 + header + gap + TabHeight() + gap + subtitle + gap + 1.0 + gap;
        height += std::max(GeneralContentHeight(), ShortcutsContentHeight());
        const double left = view.left + (view.getWidth() - width) / 2.0;
        const double top = view.top + (view.getHeight() - height) / 2.0;
        layout.panel = VSTGUI::CRect(left, top, left + width, top + height);
        const double contentLeft = left + Padding();
        const double contentRight = left + width - Padding();
        double y = top + Padding();
        layout.title = VSTGUI::CRect(contentLeft, y, contentRight - 30.0 * scale_, y + header);
        layout.close = VSTGUI::CRect(contentRight - 20.0 * scale_, y, contentRight, y + header);
        y += header + gap;
        {
            const double tabWidth = 105.0 * scale_;
            const double tabGap = 6.0 * scale_;
            const double tabsLeft = left + (width - tabWidth * 2.0 - tabGap) / 2.0;
            for (int i = 0; i < 2; ++i) {
                const double x = tabsLeft + i * (tabWidth + tabGap);
                layout.tabs[i] = VSTGUI::CRect(x, y, x + tabWidth, y + TabHeight());
            }
        }
        y += TabHeight() + gap;
        layout.subtitle = VSTGUI::CRect(contentLeft, y, contentRight, y + subtitle);
        y += subtitle + gap;
        layout.divider = VSTGUI::CRect(contentLeft, y, contentRight, y + 1.0);
        y += 1.0 + gap;
        LayoutShortcuts(layout, y, contentLeft, contentRight);
        layout.helpTooltips = VSTGUI::CRect(contentLeft, y, contentLeft + 260.0 * scale_, y + CheckRowHeight());
        y += CheckRowHeight() + 16.0 * scale_;
        // Checkbox + label toggle, the URL opens (offsets cached by `draw`).
        layout.chromeInput = VSTGUI::CRect(contentLeft, y,
                                           contentLeft + (chromeLabelEnd_ > 0.0 ? chromeLabelEnd_ : 330.0 * scale_),
                                           y + CheckRowHeight());
        layout.chromeLink = VSTGUI::CRect(contentLeft + chromeLinkLeft_, y,
                                          contentLeft + chromeLinkLeft_ + chromeLinkWidth_, y + CheckRowHeight());
        y += CheckRowHeight() + 16.0 * scale_;
        const double fieldLeft = contentLeft + LabelColumn() + LabelGap();
        layout.themeLabel = VSTGUI::CRect(contentLeft, y, contentLeft + LabelColumn(),
                                          y + RowHeight());
        layout.themeField = VSTGUI::CRect(fieldLeft, y, fieldLeft + 200.0 * scale_,
                                          y + RowHeight());
        const double buttonGap = 12.0 * scale_;
        const double buttonWidth = 72.0 * scale_;
        layout.addButton = VSTGUI::CRect(layout.themeField.right + buttonGap, y,
                                         layout.themeField.right + buttonGap + buttonWidth,
                                         y + RowHeight());
        layout.deleteButton = VSTGUI::CRect(layout.addButton.right + buttonGap, y,
                                            layout.addButton.right + buttonGap + buttonWidth,
                                            y + RowHeight());
        y += RowHeight() + 6.0 * scale_;
        const double themeHintLeft = contentLeft + 154.0 * scale_;
        for (int i = 0; i < 2; ++i) {
            layout.themeHint[i] = VSTGUI::CRect(themeHintLeft, y, contentRight, y + LineHeight());
            y += LineHeight();
        }
        layout.themeLink = VSTGUI::CRect(themeHintLeft + themeLinkLeft_, layout.themeHint[0].top,
                                         themeHintLeft + themeLinkLeft_ + themeLinkWidth_, layout.themeHint[0].bottom);
        if (!themeError_.empty()) {
            layout.themeError = VSTGUI::CRect(themeHintLeft, y, contentRight, y + LineHeight());
            y += LineHeight();
        }
        y += 16.0 * scale_;
        layout.libraryLabel = VSTGUI::CRect(contentLeft, y, contentLeft + LabelColumn(), y + RowHeight());
        layout.libraryField = VSTGUI::CRect(fieldLeft, y, fieldLeft + 200.0 * scale_, y + RowHeight());
        layout.libraryChange = VSTGUI::CRect(layout.libraryField.right + buttonGap, y,
                                             layout.libraryField.right + buttonGap + buttonWidth, y + RowHeight());
        layout.libraryDefault = VSTGUI::CRect(layout.libraryChange.right + buttonGap, y,
                                              layout.libraryChange.right + buttonGap + buttonWidth, y + RowHeight());
        y += RowHeight() + 6.0 * scale_;
        for (int i = 0; i < 2; ++i) {
            layout.libraryHint[i] = VSTGUI::CRect(themeHintLeft, y, contentRight, y + LineHeight());
            y += LineHeight();
        }
        y += 8.0 * scale_;
        layout.localDataLink = VSTGUI::CRect(contentLeft, y,
                                             contentLeft + (localDataWidth_ > 0.0 ? localDataWidth_ : 320.0 * scale_),
                                             y + LineHeight());
        y += LineHeight();
        if (kShowsSequencerColorSetting) {
            y += 16.0 * scale_;
            layout.colorLabel = VSTGUI::CRect(contentLeft, y, contentLeft + LabelColumn(),
                                              y + RowHeight());
            layout.colorField = VSTGUI::CRect(fieldLeft, y, fieldLeft + 130.0 * scale_,
                                              y + RowHeight());
            y += RowHeight();
        }
        if (!showsUIMaxWidth_) return layout;
        y += 16.0 * scale_;
        layout.widthLabel = VSTGUI::CRect(contentLeft, y, contentLeft + LabelColumn(),
                                          y + RowHeight());
        layout.widthField = VSTGUI::CRect(fieldLeft, y, fieldLeft + 110.0 * scale_,
                                          y + RowHeight());
        y += RowHeight() + 6.0 * scale_;
        // The hint hangs under the field, at the mac's 154pt leading inset.
        const double hintLeft = contentLeft + 154.0 * scale_;
        for (int i = 0; i < kHintLineCount; ++i) {
            layout.hint[i] = VSTGUI::CRect(hintLeft, y, contentRight, y + LineHeight());
            y += LineHeight();
        }
        return layout;
    }

    // The mac's two-sentence hint, hard-wrapped: VSTGUI draws one line per
    // call, there is no text wrapping to lean on.
    static std::string HintLine(int index) {
        switch (index) {
            case 0: return "With the sequencer enabled, you may prefer a larger UI and scroll,";
            case 1: return "or a smaller UI and see everything.";
            default:
                return "Desktop/Laptop recommendation: " + std::to_string(kUIMaxWidthRecommended);
        }
    }

    // "12 KB" / "3.4 MB" / "1.2 GB" (mac ByteCountFormatter, file style).
    static std::string FormatBytes(std::uintmax_t bytes) {
        char text[32];
        if (bytes < 1000) std::snprintf(text, sizeof(text), "%llu bytes", (unsigned long long)bytes);
        else if (bytes < 1000ull * 1000ull) std::snprintf(text, sizeof(text), "%llu KB", (unsigned long long)(bytes / 1000ull));
        else if (bytes < 1000ull * 1000ull * 1000ull) std::snprintf(text, sizeof(text), "%.1f MB", (double)bytes / 1e6);
        else std::snprintf(text, sizeof(text), "%.2f GB", (double)bytes / 1e9);
        return text;
    }

    // Track.accentColorHexLabel, lowercased like the mac field.
    static std::string HexLabel(int hex) {
        char text[8];
        std::snprintf(text, sizeof(text), "%06x", (unsigned)std::clamp(hex, 0, 0x00FFFFFF));
        return text;
    }

    static int Normalized(int width) {
        const int clamped = std::clamp(width, kUIMaxWidthMin, kUIMaxWidthMax);
        const int steps = (int)std::lround((double)(clamped - kUIMaxWidthMin) /
                                           (double)kUIMaxWidthStep);
        return kUIMaxWidthMin + steps * kUIMaxWidthStep;
    }

    int DisplayWidth() const { return dragPreview_.value_or(uiMaxWidth_); }

    void Close() {
        auto close = onClose;
        hide();
        if (close) close();
    }

    void DrawRowLabel(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect,
                      const std::string &label) const {
        context->setFont(SystemNormal(kLabelFontPt * scale_));
        context->setFontColor(kMutedBright);
        context->drawString(label.c_str(), rect, VSTGUI::kLeftText);
    }

    void DrawFieldText(VSTGUI::CDrawContext *context, const VSTGUI::CRect &field,
                       const std::string &text, VSTGUI::CColor color) const {
        VSTGUI::CRect inner = field;
        inner.left += 10.0 * scale_;
        context->setFont(SystemSemibold(kLabelFontPt * scale_));
        context->setFontColor(color);
        context->drawString(text.c_str(), inner, VSTGUI::kLeftText);
    }

    void DrawDownChevron(VSTGUI::CDrawContext *context, const VSTGUI::CRect &field,
                         VSTGUI::CColor color) const {
        const double size = 3.4 * scale_;
        const VSTGUI::CPoint center(field.right - 12.0 * scale_,
                                    field.top + field.getHeight() / 2.0 + size / 2.0);
        context->setFrameColor(color);
        context->setLineWidth(1.4 * scale_);
        context->drawLine(VSTGUI::CPoint(center.x - size, center.y - size),
                          VSTGUI::CPoint(center.x, center.y));
        context->drawLine(VSTGUI::CPoint(center.x, center.y),
                          VSTGUI::CPoint(center.x + size, center.y - size));
    }

    void DrawUpDownChevrons(VSTGUI::CDrawContext *context, const VSTGUI::CRect &field) const {
        const double x = field.right - 12.0 * scale_;
        const double y = field.top + field.getHeight() / 2.0;
        const double size = 3.0 * scale_;
        context->setFrameColor(Fade(kMutedBright, 0.9));
        context->setLineWidth(1.2 * scale_);
        context->drawLine(VSTGUI::CPoint(x - size, y - 2.0 * scale_),
                          VSTGUI::CPoint(x, y - 2.0 * scale_ - size));
        context->drawLine(VSTGUI::CPoint(x, y - 2.0 * scale_ - size),
                          VSTGUI::CPoint(x + size, y - 2.0 * scale_));
        context->drawLine(VSTGUI::CPoint(x - size, y + 2.0 * scale_),
                          VSTGUI::CPoint(x, y + 2.0 * scale_ + size));
        context->drawLine(VSTGUI::CPoint(x, y + 2.0 * scale_ + size),
                          VSTGUI::CPoint(x + size, y + 2.0 * scale_));
    }

    void DrawClose(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect) const {
        const double size = 6.0 * scale_;
        const VSTGUI::CPoint center(rect.left + rect.getWidth() / 2.0,
                                    rect.top + rect.getHeight() / 2.0);
        // A held cross goes beige, the editor's pressed look.
        context->setFrameColor(Held(Pressed::kClose) ? kBeige : kTopBarText);
        context->setLineWidth(1.6 * scale_);
        context->drawLine(VSTGUI::CPoint(center.x - size, center.y - size),
                          VSTGUI::CPoint(center.x + size, center.y + size));
        context->drawLine(VSTGUI::CPoint(center.x - size, center.y + size),
                          VSTGUI::CPoint(center.x + size, center.y - size));
    }

    // Which button a press is on, and whether it still is.
    enum class Pressed {
        kNone, kClose, kHelpTooltips, kChromeInput, kChromeLink, kColor, kTheme, kAdd, kDelete, kThemeLink, kLocalData, kLibraryChange, kLibraryDefault,
        kTabGeneral, kTabShortcuts, kShortcutField, kShortcutReset, kShortcutClear, kRestoreShortcuts
    };
    void SetHoverHand(bool hand) {
        if (hoverHand_ == hand) return;
        hoverHand_ = hand;
        if (VSTGUI::CFrame *f = getFrame()) f->setCursor(hand ? VSTGUI::kCursorHand : VSTGUI::kCursorDefault);
    }
    // `row` = the Shortcuts row for the per-row buttons (-1 = any).
    bool Held(Pressed which, int row = -1) const {
        return pressed_ == which && pressInside_ && (row < 0 || pressedRow_ == row);
    }
    const VSTGUI::CRect &PressedRect(const Layout &layout, Pressed which) const {
        const ShortcutRowRects &row = layout.rows[(std::size_t)std::clamp(pressedRow_, 0, shortcuts::kCommandCount - 1)];
        switch (which) {
            case Pressed::kTabGeneral: return layout.tabs[0];
            case Pressed::kTabShortcuts: return layout.tabs[1];
            case Pressed::kShortcutField: return row.field;
            case Pressed::kShortcutReset: return row.reset;
            case Pressed::kShortcutClear: return row.clear;
            case Pressed::kRestoreShortcuts: return layout.restore;
            case Pressed::kHelpTooltips: return layout.helpTooltips;
            case Pressed::kChromeInput: return layout.chromeInput;
            case Pressed::kChromeLink: return layout.chromeLink;
            case Pressed::kColor: return layout.colorField;
            case Pressed::kTheme: return layout.themeField;
            case Pressed::kAdd: return layout.addButton;
            case Pressed::kDelete: return layout.deleteButton;
            case Pressed::kThemeLink: return layout.themeLink;
            case Pressed::kLocalData: return layout.localDataLink;
            case Pressed::kLibraryChange: return layout.libraryChange;
            case Pressed::kLibraryDefault: return layout.libraryDefault;
            default: return layout.close;
        }
    }

    // Checkbox + label: beige ticked box, hairline box (beige while held) off.
    void DrawCheckRow(VSTGUI::CDrawContext *context, const VSTGUI::CRect &row, const char *text,
                      bool checked, bool held) const {
        const double side = 14.0 * scale_;
        const VSTGUI::CRect box(row.left, row.getCenter().y - side / 2.0, row.left + side,
                                row.getCenter().y + side / 2.0);
        if (checked) {
            FillRound(context, box, 2.0 * scale_, kBeige);
            context->setFrameColor(kPanel);
            context->setLineWidth(1.8 * scale_);
            context->drawLine(VSTGUI::CPoint(box.left + 3.0 * scale_, box.getCenter().y),
                              VSTGUI::CPoint(box.left + 6.0 * scale_, box.bottom - 3.5 * scale_));
            context->drawLine(VSTGUI::CPoint(box.left + 6.0 * scale_, box.bottom - 3.5 * scale_),
                              VSTGUI::CPoint(box.right - 3.0 * scale_, box.top + 3.5 * scale_));
        } else {
            StrokeRound(context, box, 2.0 * scale_, held ? kBeige : kTopBarMuted, 1.2 * scale_);
        }
        VSTGUI::CRect label = row;
        label.left = box.right + 8.0 * scale_;
        context->setFont(SystemSemibold(kLabelFontPt * scale_));
        context->setFontColor(kTopBarText);
        context->drawString(text, label, VSTGUI::kLeftText);
    }

    // The dialogs' pill button (mac ModalActionButtonLabeled): step fill,
    // border, semibold label; beige with dark text while held; dimmed when off.
    void DrawButton(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, const char *label,
                    bool held, bool enabled) const {
        if (!enabled) context->setGlobalAlpha(0.4f);
        FillRound(context, rect, 4.0 * scale_, held ? kBeige : kStepsStep);
        StrokeRound(context, rect, 4.0 * scale_, held ? kBeige : kBorder);
        context->setFont(SystemSemibold(13.0 * scale_));
        context->setFontColor(held ? VSTGUI::CColor(0, 0, 0, 255) : kTopBarText);
        context->drawString(label, rect, VSTGUI::kCenterText);
        if (!enabled) context->setGlobalAlpha(1.0f);
    }

    // The mac tabs' SF Symbols, outlined: `gearshape` (General) and
    // `keyboard` (Shortcuts), about 26 x 22 around `center`.
    void DrawTabIcon(VSTGUI::CDrawContext *context, int tab, VSTGUI::CPoint center, VSTGUI::CColor color) const {
        const double s = scale_;
        context->setFrameColor(color);
        context->setFillColor(color);
        if (tab == 0) {
            // Ring + 8 teeth + hub.
            const double ring = 7.0 * s;
            context->setLineWidth(1.6 * s);
            context->drawEllipse(VSTGUI::CRect(center.x - ring, center.y - ring, center.x + ring, center.y + ring),
                                 VSTGUI::kDrawStroked);
            context->setLineWidth(3.0 * s);
            for (int k = 0; k < 8; ++k) {
                const double a = k * 3.14159265358979323846 / 4.0;
                const double cx = std::cos(a), cy = std::sin(a);
                context->drawLine(VSTGUI::CPoint(center.x + cx * (ring + 0.5 * s), center.y + cy * (ring + 0.5 * s)),
                                  VSTGUI::CPoint(center.x + cx * (ring + 3.2 * s), center.y + cy * (ring + 3.2 * s)));
            }
            const double hub = 2.8 * s;
            context->setLineWidth(1.6 * s);
            context->drawEllipse(VSTGUI::CRect(center.x - hub, center.y - hub, center.x + hub, center.y + hub),
                                 VSTGUI::kDrawStroked);
            return;
        }
        // Rounded body, two rows of keys, the space bar.
        const VSTGUI::CRect body(center.x - 13.0 * s, center.y - 8.5 * s, center.x + 13.0 * s, center.y + 8.5 * s);
        StrokeRound(context, body, 3.0 * s, color, 1.6 * s);
        const double key = 2.2 * s;
        const double pitch = 3.6 * s;
        for (int row = 0; row < 2; ++row) {
            const double y = body.top + 4.0 * s + row * pitch;
            for (int k = 0; k < 6; ++k) {
                const double x = center.x - 2.5 * pitch + k * pitch - key / 2.0;
                context->drawRect(VSTGUI::CRect(x, y, x + key, y + key), VSTGUI::kDrawFilled);
            }
        }
        const double barY = body.top + 4.0 * s + 2.0 * pitch;
        context->drawRect(VSTGUI::CRect(center.x - 6.0 * s, barY, center.x + 6.0 * s, barY + key), VSTGUI::kDrawFilled);
    }

    static std::string DisplacedNotice(const shortcuts::Shortcut &shortcut, shortcuts::Command displaced) {
        return shortcuts::Display(shortcut) + " was used by \xE2\x80\x9C" + shortcuts::Info(displaced).title +
               "\xE2\x80\x9D, which now has no shortcut.";
    }

    // The Shortcuts tab (mac `DrumsShortcutsPane`): per group a title over a
    // rule, then one row per command — title, reset arrow (changed only),
    // the shortcut field (click = record, again = cancel), clear (set only);
    // the last displacement notice and Restore Defaults at the bottom.
    void DrawShortcuts(VSTGUI::CDrawContext *context, const Layout &layout) const {
        const shortcuts::Store &store = shortcuts::Shared();
        context->setFont(SystemNormal(kNoteFontPt * scale_));
        context->setFontColor(Fade(kTopBarMuted, 0.78));
        context->drawString("Click a shortcut, then press the new keys. Any key works, with or without modifiers; Esc cancels.",
                            layout.shortcutsNote[0], VSTGUI::kLeftText);
        context->drawString("Shortcuts work once Oxo Drums has the keyboard (after a click in it).",
                            layout.shortcutsNote[1], VSTGUI::kLeftText);
        for (int g = 0; g < layout.groupCount; ++g) {
            context->setFont(SystemSemibold(kNoteFontPt * scale_));
            context->setFontColor(kMutedBright);
            context->drawString(layout.groupName[(std::size_t)g], layout.groupHeader[(std::size_t)g], VSTGUI::kLeftText);
            context->setFillColor(Fade(kTopBarMuted, 0.35));
            context->drawRect(layout.groupRule[(std::size_t)g], VSTGUI::kDrawFilled);
        }
        for (int i = 0; i < shortcuts::kCommandCount; ++i) {
            const ShortcutRowRects &row = layout.rows[(std::size_t)i];
            const auto command = (shortcuts::Command)i;
            const std::optional<shortcuts::Shortcut> shortcut = store.shortcut(command);
            const bool recording = recording_ == i;
            if (row.striped) FillRound(context, row.row, 5.0 * scale_, Fade(kStepsStep, 0.6));
            context->setFont(SystemSemibold(kLabelFontPt * scale_));
            context->setFontColor(kTopBarText);
            context->drawString(shortcuts::Info(command).title, row.title, VSTGUI::kLeftText);
            if (store.isCustom(command)) {
                const VSTGUI::CPoint c = row.reset.getCenter();
                DrawUturnArrow(context, VSTGUI::CRect(c.x - 6.0, c.y - 4.5, c.x + 6.0, c.y + 7.5), true,
                               Held(Pressed::kShortcutReset, i) ? kBeige : kMutedBright);
            }
            FillRound(context, row.field, 4.0 * scale_, kStepsStep);
            StrokeRound(context, row.field, 4.0 * scale_,
                        recording || Held(Pressed::kShortcutField, i) ? kBeige : kBorder);
            context->setFont(SystemSemibold(kLabelFontPt * scale_));
            context->setFontColor(recording ? kBeige : kTopBarText);
            const std::string label = recording            ? std::string("Type a shortcut\xE2\x80\xA6")
                                      : shortcut.has_value() ? shortcuts::Display(*shortcut)
                                                             : std::string("\xE2\x80\x94");
            context->drawString(label.c_str(), row.field, VSTGUI::kCenterText);
            if (shortcut.has_value()) {
                const VSTGUI::CPoint c = row.clear.getCenter();
                const double r = 7.0 * scale_;
                context->setFillColor(Held(Pressed::kShortcutClear, i) ? kBeige : Fade(kMutedBright, 0.8));
                context->drawEllipse(VSTGUI::CRect(c.x - r, c.y - r, c.x + r, c.y + r), VSTGUI::kDrawFilled);
                const double x = 2.8 * scale_;
                context->setFrameColor(kPanel);
                context->setLineWidth(1.5 * scale_);
                context->drawLine(VSTGUI::CPoint(c.x - x, c.y - x), VSTGUI::CPoint(c.x + x, c.y + x));
                context->drawLine(VSTGUI::CPoint(c.x - x, c.y + x), VSTGUI::CPoint(c.x + x, c.y - x));
            }
        }
        if (!notice_.empty()) {
            context->setFont(SystemNormal(kNoteFontPt * scale_));
            context->setFontColor(kBeige);
            context->drawString(EllipsizedToWidth(context, notice_, layout.notice.getWidth()).c_str(), layout.notice,
                                VSTGUI::kLeftText);
        }
        DrawButton(context, layout.restore, "Restore Defaults", Held(Pressed::kRestoreShortcuts), store.hasCustom());
    }

    double scale_;
    Tab tab_ = Tab::kGeneral;
    // The Shortcuts row being recorded (-1 = none), the row a press is on,
    // the last "was used by" notice.
    int recording_ = -1;
    int pressedRow_ = 0;
    std::string notice_;
    std::string themeName_ = "Default";
    bool themeDeletable_ = false;
    std::string themeError_;
    std::uintmax_t localDataBytes_ = 0;
    std::string libraryPath_;
    bool libraryIsDefault_ = true;
    bool showHelpTooltips_ = true;
    bool chromeInputEnabled_ = false;
    static constexpr const char *kChromeInputLabel = "Enable recording from Chrome extension";
    // The Chrome row's text offsets from its left edge, measured by `draw`
    // (0 = not drawn yet: no link rect).
    mutable double chromeLabelEnd_ = 0.0;
    mutable double chromeLinkLeft_ = 0.0;
    mutable double chromeLinkWidth_ = 0.0;
    mutable double themeLinkLeft_ = 0.0;
    mutable double themeLinkWidth_ = 0.0;
    mutable double localDataWidth_ = 0.0;
    bool hoverHand_ = false;
    int colorHex_ = 0x5394A7;
    int uiMaxWidth_ = kUIMaxWidthRecommended;
    bool showsUIMaxWidth_ = kShowsUIMaxWidthSetting;
    bool open_ = false;
    Pressed pressed_ = Pressed::kNone;
    bool pressInside_ = true;
    bool dragging_ = false;
    double dragStartY_ = 0.0;
    int dragStartValue_ = kUIMaxWidthRecommended;
    std::optional<int> dragPreview_;
};

// MIDI-LEARN OVERLAY (mac `MidiLearnOverlay`): while learn mode is on, this
// sits over the SAMPLER PANEL and swallows every interaction with it — the top
// bar stays live (that is how learn mode is left) and so does the steps half,
// exactly like the mac, whose overlay covers `OxoL.panel` only.
//
// One hotspot per learnable element, the mac's three states: unlearned = dimmed
// learn-colour border, selected = bright 2pt border (waiting for a CC), learned
// = learn-colour fill at 0.4 plus a CC-number badge. Tap selects, double click
// unlearns. The mapping is plugin-global, so the hotspots are slot-independent
// (the slot's MIDI channel does the routing).
class MidiLearnOverlay : public VSTGUI::CView {
public:
    struct Hotspot {
        int element = 0;
        VSTGUI::CRect rect;
    };

    explicit MidiLearnOverlay(const VSTGUI::CRect &panelRect) : VSTGUI::CView(panelRect) {
        setVisible(false);
    }

    std::function<void(int element)> onSelect;
    std::function<void(int element)> onUnlearn;
    bool eatUnmatchedClicks = true;

    bool isOpen() const { return open_; }

    bool hitTest(const VSTGUI::CPoint &where,
                 const VSTGUI::Event &event = VSTGUI::noEvent()) override {
        if (!open_) return false;
        if (eatUnmatchedClicks) return VSTGUI::CView::hitTest(where, event);
        for (const Hotspot &spot : hotspots_) {
            if (spot.rect.pointInside(where)) return true;
        }
        return false;
    }

    void setHotspots(std::vector<Hotspot> hotspots) {
        hotspots_ = std::move(hotspots);
        if (open_) invalid();
    }
    // CC per element, indexed by the element code (0 = unassigned).
    void setMappings(std::vector<int> ccByElement) {
        if (cc_ == ccByElement) return;
        cc_ = std::move(ccByElement);
        if (open_) invalid();
    }
    void setSelection(int element) {
        if (selection_ == element) return;
        selection_ = element;
        if (open_) invalid();
    }

    void show() {
        if (open_) return;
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

    void draw(VSTGUI::CDrawContext *context) override {
        if (!open_) return;
        BeginSmoothDraw(context);
        for (const Hotspot &spot : hotspots_) {
            const int cc = ccFor(spot.element);
            const bool learned = cc != 0;
            const bool selected = spot.element == selection_;
            if (learned) {
                FillRound(context, spot.rect, 4.0, Fade(kMidiLearn, 0.4));
            }
            StrokeRound(context, spot.rect, 4.0, Fade(kMidiLearn, selected ? 1.0 : 0.5),
                        selected ? 2.0 : 1.0);
            if (!learned) continue;
            // CC badge: 9pt bold white on the learn colour, white@0.75 hairline.
            context->setFont(SystemBold(9.0));
            const std::string label = std::to_string(cc);
            const double textWidth = context->getStringWidth(label.c_str());
            const VSTGUI::CPoint center = spot.rect.getCenter();
            const VSTGUI::CRect badge(center.x - textWidth / 2.0 - 3.0, center.y - 7.0,
                                      center.x + textWidth / 2.0 + 3.0, center.y + 7.0);
            FillRound(context, badge, 2.4, kMidiLearn);
            StrokeRound(context, badge, 2.4, VSTGUI::CColor(255, 255, 255, 191));
            DrawChipText(context, label, badge, SystemBold(9.0), VSTGUI::CColor(255, 255, 255, 255));
        }
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        // Every press inside the panel is eaten, hotspot or not (the mac's
        // transparent tap-catcher over `OxoL.panel`).
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventHandled;
        for (const Hotspot &spot : hotspots_) {
            if (!spot.rect.pointInside(where)) continue;
            if (buttons.isDoubleClick()) {
                if (onUnlearn) onUnlearn(spot.element);
            } else if (onSelect) {
                onSelect(spot.element);
            }
            break;
        }
        return VSTGUI::kMouseDownEventHandledButDontNeedMovedOrUpEvents;
    }

    // The panel's controls must not react to a wheel either.
    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (open_) event.consumed = true;
    }

    CLASS_METHODS(MidiLearnOverlay, VSTGUI::CView)

private:
    int ccFor(int element) const {
        if (element < 0 || (std::size_t)element >= cc_.size()) return 0;
        return cc_[(std::size_t)element];
    }

    std::vector<Hotspot> hotspots_;
    std::vector<int> cc_;
    int selection_ = -1;
    bool open_ = false;
};

// Preset browser (`OxoPresetDialog`): the sampler's own dialog, so SAMPLER
// points and tokens, not the steps ones. Full-frame overlay again — backdrop
// @0.8 here — with a panel 0.8 of the canvas wide and 0.75 of it tall, split
// FOLDERS 40% | FILES 60%, both wheel-scrolled (the mac hides its scrollbars
// too). LOAD and SAVE are ONE view, like the mac: same lists, the header swaps
// the title for "SAVE PRESET AS" + name field + Default shortcut + Save, and a
// file row PICKS the save target instead of loading it.
//
// The name field itself is NOT drawn here: the editor parks a VSTGUI CTextEdit
// over `nameFieldRect()` (a platform edit control, so caret / selection / IME /
// clipboard come for free). This view only leaves the hole.
//
// Not ported from the mac dialog: the factory tree, NEW folder, and keyboard
// navigation. Deleting and OVERWRITING are ARMED instead of confirmed — first
// click reddens (the cross, or the Save button reading "overwrite ?"), second
// commits — because a confirm needs a dialog layer this editor does not have.
class PresetBrowser : public VSTGUI::CView {
public:
    enum class Mode { kLoad, kSave };

    struct Entry {
        std::string name;
        std::string detail;      // size label, files only
        bool isFolder = false;
        // Folders: Home cannot be removed, the library's own folders can
        // (mac `PresetDialogFolder.deletable`).
        bool deletable = false;
    };

    explicit PresetBrowser(const VSTGUI::CRect &frameSize) : VSTGUI::CView(frameSize) {
        setVisible(false);
    }

    std::function<void(int index)> onSelectFolder;
    // LOAD mode: load the row. SAVE mode: aim the save at it (the editor puts
    // the name in the field) — same callback, the editor knows the mode.
    std::function<void(int index)> onLoadFile;
    std::function<void(int index)> onDeleteFile;
    std::function<void()> onCreateFolder;        // FOLDERS' "NEW"
    std::function<void(int index)> onDeleteFolder;
    std::function<void()> onClose;
    std::function<void()> onSave;         // Save button (see setOverwriteArmed)
    // OXO DRUMS: the "Consolidate samples" checkbox (the "Default" shortcut's
    // place) — toggles the per-section preference.
    std::function<void()> onAimDefault;

    bool isOpen() const { return open_; }
    Mode mode() const { return mode_; }

    // OXO DRUMS: the dialog serves ONE library section at a time
    // (`SampleStore.presetDialogLibrary`): the noun in its titles ("PRESET"
    // / "KIT" / "PAD"), whether FOLDERS offers NEW (presets only), and the
    // consolidate box's state.
    void setSection(const std::string &noun, bool offersNewFolder, bool consolidate) {
        noun_ = noun;
        offersNewFolder_ = offersNewFolder;
        consolidate_ = consolidate;
        invalid();
    }

    void show(Mode mode, std::vector<Entry> folders, std::vector<Entry> files, int selectedFolder,
              const std::string &selectedFile) {
        mode_ = mode;
        folders_ = std::move(folders);
        files_ = std::move(files);
        selectedFolder_ = selectedFolder;
        selectedFile_ = selectedFile;
        armedDelete_ = -1;
        overwriteArmed_ = false;
        folderScroll_ = 0.0;
        fileScroll_ = 0.0;
        open_ = true;
        setVisible(true);
        setMouseEnabled(true);
        invalid();
    }

    // ARROW-KEY stepping: scroll a row into view. Only the keyboard needs it —
    // the mouse cannot press a row it cannot see.
    void revealFileRow(int index) {
        if (!open_ || index < 0 || (std::size_t)index >= files_.size()) return;
        const VSTGUI::CRect list = FileListRect();
        const double top = (double)index * kRowHeight;
        if (top < fileScroll_) {
            fileScroll_ = top;
        } else if (top + kRowHeight > fileScroll_ + list.getHeight()) {
            fileScroll_ = top + kRowHeight - list.getHeight();
        } else {
            return;
        }
        fileScroll_ = ClampScroll(fileScroll_, list, files_);
        invalid();
    }

    // Same content, keeping the scroll where it is (after a delete).
    void setEntries(std::vector<Entry> folders, std::vector<Entry> files, int selectedFolder,
                    const std::string &selectedFile) {
        folders_ = std::move(folders);
        files_ = std::move(files);
        selectedFolder_ = selectedFolder;
        selectedFile_ = selectedFile;
        armedDelete_ = -1;
        invalid();
    }

    // FACTORY browsing (the mac's read-only tree): the FILES panel gets a
    // pinned ".." row and a sub-path in its header, and file rows may be
    // directories to browse into. `canGoUp` false hides the row entirely, so
    // the flat user library is unchanged.
    void setFactoryNavigation(bool showsParentRow, bool canGoUp, const std::string &pathText) {
        if (showsParentRow_ == showsParentRow && canGoUp_ == canGoUp && pathText_ == pathText) {
            return;
        }
        showsParentRow_ = showsParentRow;
        canGoUp_ = canGoUp;
        pathText_ = pathText;
        invalid();
    }
    std::function<void()> onParent;

    // The typed name already exists: the Save button reddens and reads
    // "overwrite ?" until the next click confirms (mac: a confirm dialog).
    void setOverwriteArmed(bool armed) {
        if (overwriteArmed_ == armed) return;
        overwriteArmed_ = armed;
        invalid();
    }

    // Where the editor's CTextEdit goes (SAVE mode only).
    VSTGUI::CRect nameFieldRect() const {
        const VSTGUI::CRect header = HeaderRect();
        const double top = header.top + (header.getHeight() - 30.0) / 2.0;
        const double left = header.left + kSaveTitleWidth;
        return VSTGUI::CRect(left, top, left + kNameFieldWidth, top + 30.0);
    }

    void hide() {
        if (!open_) return;
        open_ = false;
        overwriteArmed_ = false;
        press_ = Press{};
        pressInside_ = true;
        setVisible(false);
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        if (!open_) return;
        BeginSmoothDraw(context);
        context->setFillColor(VSTGUI::CColor(0, 0, 0, 204)); // backdrop @0.8
        context->drawRect(getViewSize(), VSTGUI::kDrawFilled);
        const VSTGUI::CRect panel = PanelRect();
        FillRound(context, panel, 4.0, T.dialogBg);
        StrokeRound(context, panel, 4.0, T.dialogBorder);

        // Header: title (+ SAVE's name field, the consolidate box and Save) + close.
        const VSTGUI::CRect header = HeaderRect();
        const bool saving = mode_ == Mode::kSave;
        context->setFont(SystemBold(10.6));
        context->setFontColor(Fade(T.dialogText, 0.85));
        DrawSpacedStringAligned(context, saving ? "SAVE " + noun_ + " AS" : "LOAD " + noun_, header, 1.3,
                                VSTGUI::kLeftText);
        if (saving) {
            // The field itself is the editor's CTextEdit; this is the well it
            // sits in, drawn so the hole is never visible mid-relayout.
            const VSTGUI::CRect field = nameFieldRect();
            FillRound(context, field, 4.0, T.dialogFieldBg);
            StrokeRound(context, field, 4.0, T.dialogBorder);
            // OXO DRUMS: "Consolidate samples" checkbox (mac `consolidateToggle`).
            const VSTGUI::CRect shortcut = DefaultRect();
            const VSTGUI::CRect box(shortcut.left, shortcut.getCenter().y - 6.0, shortcut.left + 12.0, shortcut.getCenter().y + 6.0);
            if (consolidate_) {
                FillRound(context, box, 2.0, T.dialogAccent);
                context->setFrameColor(T.dialogAccentText);
                context->setLineWidth(1.6);
                context->drawLine(VSTGUI::CPoint(box.left + 2.5, box.getCenter().y), VSTGUI::CPoint(box.left + 5.0, box.bottom - 3.0));
                context->drawLine(VSTGUI::CPoint(box.left + 5.0, box.bottom - 3.0), VSTGUI::CPoint(box.right - 2.5, box.top + 3.0));
            } else {
                StrokeRound(context, box, 2.0, T.dialogMutedText, 1.2);
            }
            context->setFont(SystemSemibold(10.6));
            context->setFontColor(T.dialogMutedText);
            VSTGUI::CRect label = shortcut;
            label.left = box.right + 6.0;
            DrawSpacedStringAligned(context, "Consolidate samples", label, 0.9, VSTGUI::kLeftText);
            const VSTGUI::CRect save = SaveRect();
            FillRound(context, save, 3.0,
                      overwriteArmed_ ? Fade(kArmedRed, 0.85)
                                      : Fade(T.dialogAccent, PressedButton(Hit::kSave) ? 1.0 : 0.85));
            StrokeRound(context, save, 3.0, T.dialogLine);
            DrawChipText(context, overwriteArmed_ ? "overwrite ?" : "Save", save,
                         SystemSemibold(11.2), T.dialogAccentText);
        }
        // Held buttons light up in the accent with its text, the pressed look
        // every dialog in this editor uses.
        const VSTGUI::CRect close = CloseRect();
        const bool closeHeld = PressedButton(Hit::kClose);
        FillRound(context, close, 3.0, closeHeld ? T.dialogAccent : T.dialogButtonBg);
        DrawChipText(context, "X  close", close, SystemSemibold(11.2),
                     closeHeld ? T.dialogAccentText : T.dialogButtonText);

        const VSTGUI::CRect body = BodyRect();
        StrokeRound(context, body, 4.0, T.dialogLine);
        DrawSectionHeader(context, FolderHeaderRect(), "FOLDERS");
        DrawSectionHeader(context, FileHeaderRect(), "FILES");
        if (!pathText_.empty()) {
            // Current sub-folder (the mac's muted dialog text).
            VSTGUI::CRect path = FileHeaderRect();
            path.left += 10.0 + 44.0;
            path.right -= 10.0;
            context->setFont(SystemSemibold(10.0));
            context->setFontColor(T.dialogMutedText);
            context->drawString(pathText_.c_str(), path, VSTGUI::kLeftText);
        }
        // FOLDERS' own action (mac `sectionHeader { NEW }`): presets only.
        if (offersNewFolder_) {
            const VSTGUI::CRect newFolder = NewFolderRect();
            const bool newHeld = PressedButton(Hit::kNewFolder);
            FillRound(context, newFolder, 2.0, newHeld ? T.dialogAccent : T.dialogButtonBg);
            DrawChipText(context, "NEW", newFolder, SystemBold(10.2),
                         newHeld ? T.dialogAccentText : T.dialogButtonText, 0.9);
        }
        // Panel divider.
        context->setFrameColor(T.dialogLine);
        context->setLineWidth(1.0);
        const double split = SplitX();
        context->drawLine(VSTGUI::CPoint(split, body.top), VSTGUI::CPoint(split, body.bottom));

        DrawRows(context, FolderListRect(), folders_, folderScroll_, /*files*/ false);
        if (showsParentRow_) DrawParentRow(context, ParentRowRect());
        DrawRows(context, FileListRect(), files_, fileScroll_, /*files*/ true);
        setDirty(false);
    }

    // Every hit zone in here is a BUTTON: the press marks it (rows and buttons
    // light up), and the release fires it only if the pointer is still on the
    // same one. The BACKDROP is not a button — a click outside the panel closes
    // on the press, like every overlay here.
    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventHandled;
        armedDelete_ = -1;
        if (!PanelRect().pointInside(where)) {
            hide();
            if (onClose) onClose();
            return VSTGUI::kMouseDownEventHandledButDontNeedMovedOrUpEvents;
        }
        press_ = HitTest(where);
        if (press_.hit == Hit::kNameField) {
            // The CTextEdit on top owns this; nothing to do but keep the click
            // from disarming an overwrite the user is confirming.
            press_ = Press{};
            return VSTGUI::kMouseEventHandled;
        }
        invalid();
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!open_ || press_.hit == Hit::kNone || !(buttons & VSTGUI::kLButton)) {
            return VSTGUI::kMouseEventNotHandled;
        }
        const bool inside = HitTest(where) == press_;
        if (inside != pressInside_) {
            pressInside_ = inside;
            invalid();
        }
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where,
                                        const VSTGUI::CButtonState &buttons) override {
        (void)buttons;
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        const Press press = press_;
        press_ = Press{};
        pressInside_ = true;
        if (press.hit == Hit::kNone) return VSTGUI::kMouseEventHandled;
        invalid();
        if (!(HitTest(where) == press)) return VSTGUI::kMouseEventHandled;
        Fire(press);
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseCancel() override {
        press_ = Press{};
        pressInside_ = true;
        invalid();
        return VSTGUI::kMouseEventHandled;
    }

    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (!open_ || event.deltaY == 0.0) return;
        const double step = WheelNotches(event) * kRowHeight;
        const VSTGUI::CPoint where = event.mousePosition;
        if (FileListRect().pointInside(where)) {
            fileScroll_ = ClampScroll(fileScroll_ - step, FileListRect(), files_);
        } else if (FolderListRect().pointInside(where)) {
            folderScroll_ = ClampScroll(folderScroll_ - step, FolderListRect(), folders_);
        } else {
            return;
        }
        event.consumed = true;
        invalid();
    }

    CLASS_METHODS(PresetBrowser, VSTGUI::CView)

private:
    // What a point lands on, so the press and the release can be compared.
    enum class Hit {
        kNone, kClose, kSave, kNameField, kDefault, kNewFolder, kPath,
        kFolderRow, kFolderDelete, kParent, kFileRow, kFileDelete
    };
    struct Press {
        Hit hit = Hit::kNone;
        int index = -1;
        bool operator==(const Press &other) const {
            return hit == other.hit && index == other.index;
        }
    };

    Press HitTest(const VSTGUI::CPoint &where) const {
        if (!PanelRect().pointInside(where)) return Press{};
        if (CloseRect().pointInside(where)) return Press{Hit::kClose, -1};
        if (mode_ == Mode::kSave) {
            if (nameFieldRect().pointInside(where)) return Press{Hit::kNameField, -1};
            if (SaveRect().pointInside(where)) return Press{Hit::kSave, -1};
            if (DefaultRect().pointInside(where)) return Press{Hit::kDefault, -1};
        }
        if (offersNewFolder_ && NewFolderRect().pointInside(where)) return Press{Hit::kNewFolder, -1};
        // The sub-folder shown next to FILES is the way BACK OUT (mac
        // `sectionHeader(subtitleAction:)`), same action as the ".." row.
        if (canGoUp_ && !pathText_.empty() && PathTextRect().pointInside(where)) {
            return Press{Hit::kPath, -1};
        }
        const int folderRow = RowAt(FolderListRect(), folders_, folderScroll_, where);
        if (folderRow >= 0) {
            if (folders_[(std::size_t)folderRow].deletable &&
                FolderDeleteRect(folderRow).pointInside(where)) {
                return Press{Hit::kFolderDelete, folderRow};
            }
            return Press{Hit::kFolderRow, folderRow};
        }
        if (showsParentRow_ && canGoUp_ && ParentRowRect().pointInside(where)) {
            return Press{Hit::kParent, -1};
        }
        const int fileRow = RowAt(FileListRect(), files_, fileScroll_, where);
        if (fileRow >= 0) {
            // FACTORY rows are read-only: they carry no cross, so the gutter
            // is part of the row (mac `canDeletePresetDialogFile`).
            if (files_[(std::size_t)fileRow].deletable &&
                !files_[(std::size_t)fileRow].isFolder &&
                DeleteRect(FileListRect(), fileRow, fileScroll_).pointInside(where)) {
                return Press{Hit::kFileDelete, fileRow};
            }
            return Press{Hit::kFileRow, fileRow};
        }
        return Press{};
    }

    void Fire(const Press &press) {
        // In SAVE mode any click that is not the Save button itself is a new
        // intention, so an armed overwrite lapses (as it did on the press).
        if (mode_ == Mode::kSave && press.hit != Hit::kSave) setOverwriteArmed(false);
        switch (press.hit) {
            case Hit::kClose:
                hide();
                if (onClose) onClose();
                return;
            case Hit::kSave: if (onSave) onSave(); return;
            case Hit::kDefault: if (onAimDefault) onAimDefault(); return;
            case Hit::kNewFolder: if (onCreateFolder) onCreateFolder(); return;
            case Hit::kPath:
            case Hit::kParent: if (onParent) onParent(); return;
            case Hit::kFolderDelete: if (onDeleteFolder) onDeleteFolder(press.index); return;
            case Hit::kFolderRow: if (onSelectFolder) onSelectFolder(press.index); return;
            // The editor CONFIRMS a delete (there is a dialog layer), so nothing
            // is armed in here any more.
            case Hit::kFileDelete: if (onDeleteFile) onDeleteFile(press.index); return;
            case Hit::kFileRow: if (onLoadFile) onLoadFile(press.index); return;
            case Hit::kNameField:
            case Hit::kNone: return;
        }
    }

    // The row (if any) drawn as pressed right now.
    int PressedRow(bool files) const {
        if (!pressInside_) return -1;
        if (files && press_.hit == Hit::kFileRow) return press_.index;
        if (!files && press_.hit == Hit::kFolderRow) return press_.index;
        return -1;
    }
    bool PressedButton(Hit hit) const { return pressInside_ && press_.hit == hit; }

    static constexpr double kRowHeight = 36.0;
    static constexpr double kHeaderHeight = 36.0;
    static constexpr double kSectionHeaderHeight = 40.0;
    static constexpr double kPadding = 8.0;
    static constexpr double kCloseWidth = 81.0;
    static constexpr double kDeleteColumn = 28.0;
    static constexpr double kSizeColumn = 62.0;
    // SAVE header: "SAVE PRESET AS" + 10 gap, the mac's 206-wide field, then
    // the Default shortcut 25 clear of it (mis-tap room, mac comment).
    static constexpr double kSaveTitleWidth = 122.0;
    static constexpr double kNameFieldWidth = 206.0;
    static constexpr double kDefaultWidth = 150.0; // the consolidate box + label
    static constexpr double kSaveWidth = 96.0;

    VSTGUI::CRect PanelRect() const {
        const VSTGUI::CRect view = getViewSize();
        const double width = view.getWidth() * 0.8;
        const double height = std::max(view.getHeight() * 0.75, 301.5);
        const double left = view.left + (view.getWidth() - width) / 2.0;
        const double top = view.top + (view.getHeight() - height) / 2.0;
        return VSTGUI::CRect(left, top, left + width, top + height);
    }
    VSTGUI::CRect HeaderRect() const {
        const VSTGUI::CRect panel = PanelRect();
        return VSTGUI::CRect(panel.left + kPadding + 10.0, panel.top + kPadding,
                             panel.right - kPadding - 10.0, panel.top + kPadding + kHeaderHeight);
    }
    VSTGUI::CRect CloseRect() const {
        const VSTGUI::CRect header = HeaderRect();
        const double top = header.top + (header.getHeight() - 30.0) / 2.0;
        return VSTGUI::CRect(header.right - kCloseWidth, top, header.right, top + 30.0);
    }
    VSTGUI::CRect SaveRect() const {
        const VSTGUI::CRect close = CloseRect();
        return VSTGUI::CRect(close.left - 10.0 - kSaveWidth, close.top, close.left - 10.0,
                             close.bottom);
    }
    VSTGUI::CRect DefaultRect() const {
        const VSTGUI::CRect field = nameFieldRect();
        return VSTGUI::CRect(field.right + 25.0, field.top, field.right + 25.0 + kDefaultWidth,
                             field.bottom);
    }
    VSTGUI::CRect BodyRect() const {
        const VSTGUI::CRect panel = PanelRect();
        return VSTGUI::CRect(panel.left + kPadding, panel.top + kPadding + kHeaderHeight + kPadding,
                             panel.right - kPadding, panel.bottom - kPadding);
    }
    double SplitX() const {
        const VSTGUI::CRect body = BodyRect();
        return std::floor(body.left + body.getWidth() * 0.4);
    }
    VSTGUI::CRect FolderHeaderRect() const {
        const VSTGUI::CRect body = BodyRect();
        return VSTGUI::CRect(body.left, body.top, SplitX(), body.top + kSectionHeaderHeight);
    }
    VSTGUI::CRect FileHeaderRect() const {
        const VSTGUI::CRect body = BodyRect();
        return VSTGUI::CRect(SplitX(), body.top, body.right, body.top + kSectionHeaderHeight);
    }
    // The sub-folder text in the FILES header, as a HIT ZONE: same geometry the
    // draw uses, cut back to what the label actually reads so the rest of the
    // header stays inert.
    VSTGUI::CRect PathTextRect() const {
        VSTGUI::CRect path = FileHeaderRect();
        path.left += 10.0 + 44.0;
        path.right -= 10.0;
        path.right = std::min(path.right, path.left + (double)pathText_.size() * 5.8 + 6.0);
        return path;
    }
    VSTGUI::CRect FolderListRect() const {
        const VSTGUI::CRect body = BodyRect();
        return VSTGUI::CRect(body.left, body.top + kSectionHeaderHeight, SplitX(), body.bottom);
    }
    VSTGUI::CRect ParentRowRect() const {
        const VSTGUI::CRect body = BodyRect();
        return VSTGUI::CRect(SplitX(), body.top + kSectionHeaderHeight, body.right,
                             body.top + kSectionHeaderHeight + kRowHeight);
    }
    VSTGUI::CRect FileListRect() const {
        const VSTGUI::CRect body = BodyRect();
        const double top = body.top + kSectionHeaderHeight +
                           (showsParentRow_ ? kRowHeight : 0.0);
        return VSTGUI::CRect(SplitX(), top, body.right, body.bottom);
    }

    // "<- ..." — dimmed and inert at the tree's root (mac `parentRow`).
    void DrawParentRow(VSTGUI::CDrawContext *context, const VSTGUI::CRect &row) const {
        const VSTGUI::CColor color = Fade(T.dialogText, canGoUp_ ? 0.9 : 0.35);
        VSTGUI::CRect arrow = row;
        arrow.left += 10.0;
        context->setFont(SystemSemibold(13.0));
        context->setFontColor(color);
        context->drawString("\xE2\x86\x90", arrow, VSTGUI::kLeftText);
        VSTGUI::CRect label = row;
        label.left += 34.0;
        context->setFont(SystemNormal(14.4));
        context->setFontColor(color);
        context->drawString("..", label, VSTGUI::kLeftText);
        context->setFrameColor(T.dialogLine);
        context->setLineWidth(1.0);
        context->drawLine(VSTGUI::CPoint(row.left, row.bottom - 0.5),
                          VSTGUI::CPoint(row.right, row.bottom - 0.5));
    }
    VSTGUI::CRect RowRect(const VSTGUI::CRect &list, int index, double scroll) const {
        const double top = list.top + index * kRowHeight - scroll;
        return VSTGUI::CRect(list.left, top, list.right, top + kRowHeight);
    }
    VSTGUI::CRect DeleteRect(const VSTGUI::CRect &list, int index, double scroll) const {
        VSTGUI::CRect row = RowRect(list, index, scroll);
        return VSTGUI::CRect(row.right - 10.0 - kSizeColumn - kDeleteColumn, row.top,
                             row.right - 10.0 - kSizeColumn, row.bottom);
    }
    VSTGUI::CRect NewFolderRect() const {
        const VSTGUI::CRect header = FolderHeaderRect();
        const double top = header.top + (header.getHeight() - 24.0) / 2.0;
        return VSTGUI::CRect(header.right - 10.0 - 42.0, top, header.right - 10.0, top + 24.0);
    }
    // A folder row's own cross, in the trailing 12pt gutter.
    VSTGUI::CRect FolderDeleteRect(int index) const {
        VSTGUI::CRect row = RowRect(FolderListRect(), index, folderScroll_);
        return VSTGUI::CRect(row.right - 12.0 - 18.0, row.top, row.right - 12.0, row.bottom);
    }

    double ClampScroll(double scroll, const VSTGUI::CRect &list,
                       const std::vector<Entry> &entries) const {
        const double content = (double)entries.size() * kRowHeight;
        const double maximum = std::max(0.0, content - list.getHeight());
        return std::clamp(scroll, 0.0, maximum);
    }

    int RowAt(const VSTGUI::CRect &list, const std::vector<Entry> &entries, double scroll,
              const VSTGUI::CPoint &where) const {
        if (!list.pointInside(where)) return -1;
        const int index = (int)std::floor((where.y - list.top + scroll) / kRowHeight);
        return (index >= 0 && index < (int)entries.size()) ? index : -1;
    }

    void DrawSectionHeader(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect,
                           const char *title) const {
        VSTGUI::CRect text = rect;
        text.left += 10.0;
        context->setFont(SystemBold(11.0));
        context->setFontColor(Fade(T.dialogText, 0.7));
        DrawSpacedStringAligned(context, title, text, 1.0, VSTGUI::kLeftText);
        context->setFrameColor(T.dialogLine);
        context->setLineWidth(1.0);
        context->drawLine(VSTGUI::CPoint(rect.left, rect.bottom - 0.5),
                          VSTGUI::CPoint(rect.right, rect.bottom - 0.5));
    }

    void DrawRows(VSTGUI::CDrawContext *context, const VSTGUI::CRect &list,
                  const std::vector<Entry> &entries, double scroll, bool files) const {
        VSTGUI::CRect previousClip;
        context->getClipRect(previousClip);
        context->setClipRect(list);
        if (entries.empty() && files) {
            VSTGUI::CRect row = RowRect(list, 0, 0.0);
            row.left += 10.0;
            context->setFont(SystemNormal(13.2));
            context->setFontColor(T.dialogMutedText);
            std::string lower = noun_;
            for (char &c : lower) c = (char)std::tolower((unsigned char)c);
            context->drawString(("No " + lower + "s").c_str(), row, VSTGUI::kLeftText);
        }
        for (std::size_t i = 0; i < entries.size(); ++i) {
            const VSTGUI::CRect row = RowRect(list, (int)i, scroll);
            if (row.bottom < list.top || row.top > list.bottom) continue;
            const Entry &entry = entries[i];
            // A HELD row wears the selection look, so the press shows before the
            // release picks it.
            const bool selected = (files ? (!entry.isFolder && entry.name == selectedFile_)
                                         : ((int)i == selectedFolder_)) ||
                                  PressedRow(files) == (int)i;
            if (selected) {
                context->setFillColor(T.dialogAccent);
                context->drawRect(row, VSTGUI::kDrawFilled);
            }
            const VSTGUI::CColor text = selected ? T.dialogAccentText : T.dialogText;
            VSTGUI::CRect name = row;
            name.left += files ? 10.0 : 12.0;
            name.right -= files ? (10.0 + kSizeColumn + kDeleteColumn)
                                : (entry.deletable ? 12.0 + 22.0 : 12.0);
            if (files) {
                // Folder mark on a factory sub-folder, page mark on a preset
                // (mac `folder.fill` / `doc`); the FOLDERS panel has none, like
                // the mac. Same 24pt column as the sample browser's rows.
                DrawRowIcon(context,
                            VSTGUI::CRect(name.left, row.top, name.left + 16.0, row.bottom),
                            entry.isFolder, text);
                name.left += 24.0;
            }
            context->setFont(selected && !files ? SystemSemibold(14.4) : SystemNormal(14.4));
            context->setFontColor(text);
            context->drawString(EllipsizedToWidth(context, entry.name, name.getWidth()).c_str(),
                                name, VSTGUI::kLeftText);
            if (!files && entry.deletable) {
                // The mac's per-folder xmark; Home has none.
                const VSTGUI::CRect cross = FolderDeleteRect((int)i);
                const VSTGUI::CPoint center(cross.left + cross.getWidth() / 2.0,
                                            cross.top + cross.getHeight() / 2.0);
                context->setFrameColor(selected ? Fade(T.dialogAccentText, 0.85) : text);
                context->setLineWidth(1.2);
                const double arm = 4.0;
                context->drawLine(VSTGUI::CPoint(center.x - arm, center.y - arm),
                                  VSTGUI::CPoint(center.x + arm, center.y + arm));
                context->drawLine(VSTGUI::CPoint(center.x - arm, center.y + arm),
                                  VSTGUI::CPoint(center.x + arm, center.y - arm));
            }
            if (files && entry.isFolder) {
                // chevron.right at 50 %, right-aligned in the size column: a
                // folder opens on the click.
                const double cx = row.right - 10.0 - 3.0, cy = row.getCenter().y;
                context->setFrameColor(Fade(text, 0.5));
                context->setLineWidth(1.5);
                context->setLineStyle(VSTGUI::CLineStyle(VSTGUI::CLineStyle::kLineCapRound, VSTGUI::CLineStyle::kLineJoinRound));
                context->drawLine(VSTGUI::CPoint(cx - 3.5, cy - 5.5), VSTGUI::CPoint(cx, cy));
                context->drawLine(VSTGUI::CPoint(cx, cy), VSTGUI::CPoint(cx - 3.5, cy + 5.5));
                context->setLineStyle(VSTGUI::kLineSolid);
            }
            if (files && !entry.isFolder) {
                // No cross on a read-only row (the factory tree): the mac
                // shows none either, and there is nothing to delete.
                if (entry.deletable) {
                    const VSTGUI::CRect cross = DeleteRect(list, (int)i, scroll);
                    const bool armed = armedDelete_ == (int)i;
                    context->setFrameColor(armed ? kArmedRed : VSTGUI::CColor(196, 124, 124, 242));
                    context->setLineWidth(armed ? 2.0 : 1.2);
                    const VSTGUI::CPoint center(cross.left + cross.getWidth() / 2.0,
                                                cross.top + cross.getHeight() / 2.0);
                    const double arm = 4.5;
                    context->drawLine(VSTGUI::CPoint(center.x - arm, center.y - arm),
                                      VSTGUI::CPoint(center.x + arm, center.y + arm));
                    context->drawLine(VSTGUI::CPoint(center.x - arm, center.y + arm),
                                      VSTGUI::CPoint(center.x + arm, center.y - arm));
                }
                VSTGUI::CRect size = row;
                size.left = row.right - 10.0 - kSizeColumn;
                size.right = row.right - 10.0;
                context->setFont(SystemNormal(11.2));
                context->setFontColor(selected ? Fade(T.dialogAccentText, 0.7) : T.dialogMutedText);
                context->drawString(entry.detail.c_str(), size, VSTGUI::kRightText);
            }
            context->setFrameColor(T.dialogLine);
            context->setLineWidth(1.0);
            context->drawLine(VSTGUI::CPoint(row.left, row.bottom - 0.5),
                              VSTGUI::CPoint(row.right, row.bottom - 0.5));
        }
        context->setClipRect(previousClip);
    }

    void DrawRowIcon(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, bool isFolder,
                     const VSTGUI::CColor &color) const {
        const VSTGUI::CPoint center(rect.left + rect.getWidth() / 2.0,
                                    rect.top + rect.getHeight() / 2.0);
        if (isFolder) {
            const double x = center.x - 6.0, y = center.y - 4.5;
            const VSTGUI::CColor fill = Fade(color, 0.85);
            FillRound(context, VSTGUI::CRect(x, y, x + 5.0, y + 3.0), 1.0, fill);
            FillRound(context, VSTGUI::CRect(x, y + 1.5, x + 12.0, y + 9.0), 1.5, fill);
            return;
        }
        // Page outline with folded top-right corner (mac `doc`).
        const double x0 = center.x - 4.5, x1 = center.x + 4.5;
        const double y0 = center.y - 6.0, y1 = center.y + 6.0;
        const double fold = 3.5;
        context->setFrameColor(Fade(color, 0.85));
        context->setLineWidth(1.2);
        context->setLineStyle(VSTGUI::CLineStyle(VSTGUI::CLineStyle::kLineCapRound,
                                                 VSTGUI::CLineStyle::kLineJoinRound));
        if (auto path = VSTGUI::owned(context->createGraphicsPath())) {
            path->beginSubpath(VSTGUI::CPoint(x0, y0));
            path->addLine(VSTGUI::CPoint(x1 - fold, y0));
            path->addLine(VSTGUI::CPoint(x1, y0 + fold));
            path->addLine(VSTGUI::CPoint(x1, y1));
            path->addLine(VSTGUI::CPoint(x0, y1));
            path->closeSubpath();
            context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
        }
        if (auto crease = VSTGUI::owned(context->createGraphicsPath())) {
            crease->beginSubpath(VSTGUI::CPoint(x1 - fold, y0));
            crease->addLine(VSTGUI::CPoint(x1 - fold, y0 + fold));
            crease->addLine(VSTGUI::CPoint(x1, y0 + fold));
            context->drawGraphicsPath(crease, VSTGUI::CDrawContext::kPathStroked);
        }
        context->setLineStyle(VSTGUI::kLineSolid);
    }

    Mode mode_ = Mode::kLoad;
    // The armed press and whether the pointer is still on it.
    Press press_;
    bool pressInside_ = true;
    std::string noun_ = "PRESET";
    bool offersNewFolder_ = true;
    bool consolidate_ = false;
    bool showsParentRow_ = false;
    bool canGoUp_ = false;
    std::string pathText_;
    std::vector<Entry> folders_;
    std::vector<Entry> files_;
    std::string selectedFile_;
    int selectedFolder_ = 0;
    int armedDelete_ = -1;
    bool overwriteArmed_ = false;
    double folderScroll_ = 0.0;
    double fileScroll_ = 0.0;
    bool open_ = false;
};

// LOAD SAMPLE dialog (`OxoLoadDialog`): same shell as the preset browser —
// full-frame overlay, panel 0.8 x 0.75, FOLDERS 40% | FILES 60%, 36pt rows —
// with the load-specific chrome: ADD (a folder the user browses from), the
// L/R import-channel chip, the audition speaker, the MONITOR bar while
// auditioning, and a pinned ".." row to climb back out of a subfolder.
//
// The FOLDERS list is the user's own places (the mac's security-scoped
// bookmarks; on Windows a plain path list in preferences.json) plus Factory.
// Files are the editor's business: it lists, imports and auditions.
class LoadSampleDialog : public VSTGUI::CView {
public:
    struct Entry {
        std::string name;
        std::string detail;      // size label
        bool isDirectory = false;
        bool deletable = false;  // folders the user added / files it may delete
    };

    explicit LoadSampleDialog(const VSTGUI::CRect &frameSize) : VSTGUI::CView(frameSize) {
        setVisible(false);
    }

    std::function<void(int index)> onSelectFolder;
    std::function<void(int index)> onDeleteFolder;
    std::function<void()> onAddFolder;
    std::function<void(int index)> onPickFile;      // file OR subfolder row
    std::function<void(int index)> onDeleteFile;
    std::function<void()> onParent;                 // the ".." row
    std::function<void()> onToggleAudition;
    std::function<void(int level)> onMonitorLevel;
    std::function<void()> onClose;

    bool isOpen() const { return open_; }

    // ARROW-KEY stepping: scroll a row into view (see PresetBrowser).
    void revealFileRow(int index) {
        if (!open_ || index < 0 || (std::size_t)index >= files_.size()) return;
        const VSTGUI::CRect list = LayoutNow().fileList;
        const double top = (double)index * kRowHeight;
        if (top < fileScroll_) {
            fileScroll_ = top;
        } else if (top + kRowHeight > fileScroll_ + list.getHeight()) {
            fileScroll_ = top + kRowHeight - list.getHeight();
        } else {
            return;
        }
        fileScroll_ = ClampScroll(fileScroll_, list, files_);
        invalid();
    }

    // The dialog always edits the SELECTED slot: a slot change while it is open
    // only re-titles it (the browsing position is the user's, keep it).
    void setSlotIndex(int slotIndex) {
        if (slotIndex_ == slotIndex) return;
        slotIndex_ = slotIndex;
        invalid();
    }

    void show(int slotIndex) {
        slotIndex_ = slotIndex;
        folderScroll_ = 0.0;
        fileScroll_ = 0.0;
        open_ = true;
        setVisible(true);
        setMouseEnabled(true);
        invalid();
    }

    void hide() {
        if (!open_) return;
        open_ = false;
        press_ = Press{};
        pressInside_ = true;
        setVisible(false);
        invalid();
    }

    void setEntries(std::vector<Entry> folders, std::vector<Entry> files, int selectedFolder,
                    const std::string &selectedFile, const std::string &pathText,
                    bool canGoUp) {
        folders_ = std::move(folders);
        files_ = std::move(files);
        selectedFolder_ = selectedFolder;
        selectedFile_ = selectedFile;
        pathText_ = pathText;
        canGoUp_ = canGoUp;
        invalid();
    }

    void setAudition(bool on) {
        if (audition_ == on) return;
        audition_ = on;
        invalid();
    }
    void setMonitorLevel(int level) {
        if (monitorLevel_ == level) return;
        monitorLevel_ = level;
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        if (!open_) return;
        BeginSmoothDraw(context);
        const Layout layout = LayoutNow();
        context->setFillColor(VSTGUI::CColor(0, 0, 0, 204));
        context->drawRect(getViewSize(), VSTGUI::kDrawFilled);
        FillRound(context, layout.panel, 4.0, Hex(0x141518));
        StrokeRound(context, layout.panel, 4.0, VSTGUI::CColor(124, 132, 144, 102));

        context->setFont(SystemBold(10.6));
        context->setFontColor(VSTGUI::CColor(219, 223, 230, 217));
        DrawSpacedStringAligned(context, "LOAD SAMPLE " + std::to_string(slotIndex_ + 1),
                                layout.title, 1.3, VSTGUI::kLeftText);
        // The level only shows while previewing: with audition off it is dead
        // weight next to the close button (mac).
        if (audition_) DrawMonitorBar(context, layout.monitor, monitorLevel_);
        // Held buttons light up beige with dark content, the editor's own
        // pressed look.
        const bool closeHeld = PressedButton(Hit::kClose);
        FillRound(context, layout.close, 3.0, closeHeld ? kBeige : Hex(0x1D1F27));
        DrawChipText(context, "X  close", layout.close, SystemSemibold(11.2),
                     closeHeld ? Hex(0x101012) : Hex(0x7F8592));

        StrokeRound(context, layout.body, 4.0, kBorder);
        DrawListHeader(context, layout.folderHeader, "FOLDERS", "");
        DrawListHeader(context, layout.fileHeader, "FILES", pathText_);
        const bool addHeld = PressedButton(Hit::kAddFolder);
        FillRound(context, layout.addFolder, 2.0, addHeld ? kBeige : Hex(0x1A1D25));
        DrawChipText(context, "ADD", layout.addFolder, SystemBold(10.2),
                     addHeld ? Hex(0x101012) : Hex(0x7F8592), 0.9);
        // Audition, in the FILES header. (Sample had an import LEFT/RIGHT
        // chip next to it; HD imports keep the file's channels, so it is gone.)
        FillRound(context, layout.audition, 2.0,
                  (audition_ || PressedButton(Hit::kAudition)) ? kBeige : Hex(0x1A1D25));
        StrokeRound(context, layout.audition, 2.0, VSTGUI::CColor(99, 109, 120, 140));
        DrawSpeaker(context, layout.audition,
                    (audition_ || PressedButton(Hit::kAudition)) ? Hex(0x101012) : Hex(0x7F8592));

        context->setFrameColor(VSTGUI::CColor(118, 126, 136, 51));
        context->setLineWidth(1.0);
        context->drawLine(VSTGUI::CPoint(layout.split, layout.body.top),
                          VSTGUI::CPoint(layout.split, layout.body.bottom));
        DrawRows(context, layout.folderList, folders_, folderScroll_, /*files*/ false);
        // The parent row is PINNED above the file list, so it stays reachable
        // deep inside a folder.
        DrawParentRow(context, layout.parentRow);
        DrawRows(context, layout.fileList, files_, fileScroll_, /*files*/ true);
        setDirty(false);
    }

    // Buttons and rows fire on the RELEASE inside the zone the press armed (see
    // SetPressedState); the MONITOR bar is a drag, and the backdrop is not a
    // button — a click outside the panel closes on the press.
    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventHandled;
        const Layout layout = LayoutNow();
        if (!layout.panel.pointInside(where)) {
            hide();
            if (onClose) onClose();
            return VSTGUI::kMouseDownEventHandledButDontNeedMovedOrUpEvents;
        }
        if (audition_ && Inset(layout.monitor, -6.0).pointInside(where)) {
            monitorDrag_ = true;
            monitorDragMoved_ = false;
            dragStart_ = where;
            dragStartLevel_ = monitorLevel_;
            return VSTGUI::kMouseEventHandled;
        }
        press_ = HitTest(layout, where);
        invalid();
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!open_ || !(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        if (!monitorDrag_) {
            if (press_.hit == Hit::kNone) return VSTGUI::kMouseEventNotHandled;
            const bool inside = HitTest(LayoutNow(), where) == press_;
            if (inside != pressInside_) {
                pressInside_ = inside;
                invalid();
            }
            return VSTGUI::kMouseEventHandled;
        }
        const double travel = (where.x - dragStart_.x) / 150.0 - (where.y - dragStart_.y) / 240.0;
        const int steps = (int)std::lround(travel * 100.0);
        if (steps == 0) return VSTGUI::kMouseEventHandled;
        monitorDragMoved_ = true;
        const int next = std::clamp(dragStartLevel_ + steps, 0, 100);
        if (next != monitorLevel_ && onMonitorLevel) onMonitorLevel(next);
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where,
                                        const VSTGUI::CButtonState &buttons) override {
        (void)buttons;
        const bool wasMonitorTap = monitorDrag_ && !monitorDragMoved_;
        monitorDrag_ = false;
        monitorDragMoved_ = false;
        // A tap that never moved is a double-tap candidate: two inside 350 ms
        // restore the -3 dB default, like the EDIT dialog's bar and the mac's.
        if (wasMonitorTap) {
            const double now = SteadyNowMs();
            const bool second = (now - lastMonitorTapMs_) < 350.0;
            lastMonitorTapMs_ = second ? 0.0 : now;
            if (second && monitorLevel_ != kMonitorDefaultLevel && onMonitorLevel) {
                onMonitorLevel(kMonitorDefaultLevel);
            }
            return VSTGUI::kMouseEventHandled;
        }
        const Press press = press_;
        press_ = Press{};
        pressInside_ = true;
        if (press.hit == Hit::kNone) return VSTGUI::kMouseEventHandled;
        invalid();
        if (HitTest(LayoutNow(), where) == press) Fire(press);
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseCancel() override {
        monitorDrag_ = false;
        press_ = Press{};
        pressInside_ = true;
        invalid();
        return VSTGUI::kMouseEventHandled;
    }

    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (!open_) return;
        event.consumed = true;
        if (event.deltaY == 0.0) return;
        const Layout layout = LayoutNow();
        // The MONITOR bar takes the wheel with the knobs' law, like every other
        // value control (mac `OxoAuditionMonitorBar.handleWheel`).
        if (audition_ && Inset(layout.monitor, -6.0).pointInside(event.mousePosition)) {
            const int steps = WheelSteps(WheelNotches(event), 100,
                                         event.modifiers.has(VSTGUI::ModifierKey::Shift),
                                         monitorWheelRemainder_);
            if (steps == 0) return;
            const int next = std::clamp(monitorLevel_ + steps, 0, 100);
            if (next != monitorLevel_ && onMonitorLevel) onMonitorLevel(next);
            return;
        }
        const double step = WheelNotches(event) * kRowHeight;
        if (layout.fileList.pointInside(event.mousePosition)) {
            fileScroll_ = ClampScroll(fileScroll_ - step, layout.fileList, files_);
        } else if (layout.folderList.pointInside(event.mousePosition)) {
            folderScroll_ = ClampScroll(folderScroll_ - step, layout.folderList, folders_);
        } else {
            return;
        }
        invalid();
    }

    CLASS_METHODS(LoadSampleDialog, VSTGUI::CView)

private:
    struct Layout {
        VSTGUI::CRect panel, title, monitor, close, body;
        VSTGUI::CRect folderHeader, fileHeader, addFolder, audition;
        VSTGUI::CRect folderList, fileList, parentRow;
        double split = 0.0;
    };

    // What a point lands on, so a press and its release can be compared.
    enum class Hit {
        kNone, kClose, kAddFolder, kAudition, kPath, kParent,
        kFolderRow, kFolderDelete, kFileRow, kFileDelete
    };
    struct Press {
        Hit hit = Hit::kNone;
        int index = -1;
        bool operator==(const Press &other) const {
            return hit == other.hit && index == other.index;
        }
    };

    Press HitTest(const Layout &layout, const VSTGUI::CPoint &where) const {
        if (!layout.panel.pointInside(where)) return Press{};
        if (layout.close.pointInside(where)) return Press{Hit::kClose, -1};
        if (layout.addFolder.pointInside(where)) return Press{Hit::kAddFolder, -1};
        if (layout.audition.pointInside(where)) return Press{Hit::kAudition, -1};
        // The sub-folder shown next to FILES is the way BACK OUT (mac
        // `sectionHeader(subtitleAction:)`), same action as the ".." row.
        if (canGoUp_ && !pathText_.empty() && PathTextRect(layout).pointInside(where)) {
            return Press{Hit::kPath, -1};
        }
        if (canGoUp_ && layout.parentRow.pointInside(where)) return Press{Hit::kParent, -1};
        const int folderRow = RowAt(layout.folderList, folders_, folderScroll_, where);
        if (folderRow >= 0) {
            if (folders_[(std::size_t)folderRow].deletable &&
                DeleteRect(layout.folderList, folderRow, folderScroll_, /*files*/ false)
                    .pointInside(where)) {
                return Press{Hit::kFolderDelete, folderRow};
            }
            return Press{Hit::kFolderRow, folderRow};
        }
        const int fileRow = RowAt(layout.fileList, files_, fileScroll_, where);
        if (fileRow >= 0) {
            const Entry &entry = files_[(std::size_t)fileRow];
            if (!entry.isDirectory && entry.deletable &&
                DeleteRect(layout.fileList, fileRow, fileScroll_, /*files*/ true)
                    .pointInside(where)) {
                return Press{Hit::kFileDelete, fileRow};
            }
            return Press{Hit::kFileRow, fileRow};
        }
        return Press{};
    }

    void Fire(const Press &press) {
        switch (press.hit) {
            case Hit::kClose:
                hide();
                if (onClose) onClose();
                return;
            case Hit::kAddFolder: if (onAddFolder) onAddFolder(); return;
            case Hit::kAudition: if (onToggleAudition) onToggleAudition(); return;
            case Hit::kPath:
            case Hit::kParent: if (onParent) onParent(); return;
            case Hit::kFolderDelete: if (onDeleteFolder) onDeleteFolder(press.index); return;
            case Hit::kFolderRow: if (onSelectFolder) onSelectFolder(press.index); return;
            case Hit::kFileDelete: if (onDeleteFile) onDeleteFile(press.index); return;
            case Hit::kFileRow: if (onPickFile) onPickFile(press.index); return;
            case Hit::kNone: return;
        }
    }

    // The row (if any) drawn as pressed right now, and the same for a button.
    int PressedRow(bool files) const {
        if (!pressInside_) return -1;
        if (files && press_.hit == Hit::kFileRow) return press_.index;
        if (!files && press_.hit == Hit::kFolderRow) return press_.index;
        return -1;
    }
    bool PressedButton(Hit hit) const { return pressInside_ && press_.hit == hit; }

    static constexpr double kRowHeight = 36.0;
    static constexpr double kHeaderHeight = 36.0;
    static constexpr double kSectionHeaderHeight = 40.0;
    static constexpr double kPadding = 8.0;
    static constexpr double kSizeColumn = 62.0;
    static constexpr double kDeleteColumn = 28.0;
    static constexpr int kMonitorDefaultLevel = 71; // SampleStore.auditionMonitorDefaultLevel

    static VSTGUI::CRect Inset(const VSTGUI::CRect &rect, double amount) {
        VSTGUI::CRect out = rect;
        out.inset(amount, amount);
        return out;
    }

    // The sub-folder text in the FILES header, as a HIT ZONE. Kept next to
    // `DrawListHeader`'s own geometry (same left inset), and only as wide as the
    // label reads: the rest of the header must stay inert.
    VSTGUI::CRect PathTextRect(const Layout &layout) const {
        VSTGUI::CRect path = layout.fileHeader;
        path.left += 10.0 + 46.0;
        path.right -= 10.0 + 29.0 + 6.0 + 58.0 + 8.0;
        path.right = std::min(path.right, path.left + (double)pathText_.size() * 5.8 + 6.0);
        return path;
    }

    Layout LayoutNow() const {
        Layout layout;
        const VSTGUI::CRect view = getViewSize();
        const double width = view.getWidth() * 0.8;
        const double height = std::max(view.getHeight() * 0.75, 301.5);
        const double left = view.left + (view.getWidth() - width) / 2.0;
        const double top = view.top + (view.getHeight() - height) / 2.0;
        layout.panel = VSTGUI::CRect(left, top, left + width, top + height);
        const VSTGUI::CRect header(left + kPadding + 10.0, top + kPadding,
                                  left + width - kPadding - 10.0,
                                  top + kPadding + kHeaderHeight);
        const double buttonTop = header.top + (kHeaderHeight - 30.0) / 2.0;
        layout.close = VSTGUI::CRect(header.right - 81.0, buttonTop, header.right, buttonTop + 30.0);
        layout.monitor = VSTGUI::CRect(layout.close.left - 18.0 - 78.0,
                                       buttonTop + (30.0 - 16.0) / 2.0, layout.close.left - 18.0,
                                       buttonTop + (30.0 + 16.0) / 2.0);
        layout.title = VSTGUI::CRect(header.left, header.top, layout.monitor.left - 8.0,
                                     header.bottom);
        layout.body = VSTGUI::CRect(left + kPadding, header.bottom + kPadding,
                                    left + width - kPadding, top + height - kPadding);
        layout.split = std::floor(layout.body.left + layout.body.getWidth() * 0.4);
        layout.folderHeader = VSTGUI::CRect(layout.body.left, layout.body.top, layout.split,
                                            layout.body.top + kSectionHeaderHeight);
        layout.fileHeader = VSTGUI::CRect(layout.split, layout.body.top, layout.body.right,
                                          layout.body.top + kSectionHeaderHeight);
        const double actionTop = layout.folderHeader.top + (kSectionHeaderHeight - 24.0) / 2.0;
        layout.addFolder = VSTGUI::CRect(layout.folderHeader.right - 10.0 - 42.0, actionTop,
                                         layout.folderHeader.right - 10.0, actionTop + 24.0);
        layout.audition = VSTGUI::CRect(layout.fileHeader.right - 10.0 - 29.0, actionTop,
                                        layout.fileHeader.right - 10.0, actionTop + 24.0);
        layout.folderList = VSTGUI::CRect(layout.body.left, layout.folderHeader.bottom,
                                          layout.split, layout.body.bottom);
        layout.parentRow = VSTGUI::CRect(layout.split, layout.fileHeader.bottom, layout.body.right,
                                         layout.fileHeader.bottom + kRowHeight);
        layout.fileList = VSTGUI::CRect(layout.split, layout.parentRow.bottom, layout.body.right,
                                        layout.body.bottom);
        return layout;
    }

    VSTGUI::CRect RowRect(const VSTGUI::CRect &list, int index, double scroll) const {
        const double top = list.top + index * kRowHeight - scroll;
        return VSTGUI::CRect(list.left, top, list.right, top + kRowHeight);
    }
    VSTGUI::CRect DeleteRect(const VSTGUI::CRect &list, int index, double scroll,
                             bool files) const {
        VSTGUI::CRect row = RowRect(list, index, scroll);
        if (!files) {
            return VSTGUI::CRect(row.right - 12.0 - 18.0, row.top, row.right - 12.0, row.bottom);
        }
        return VSTGUI::CRect(row.right - 10.0 - kSizeColumn - kDeleteColumn, row.top,
                             row.right - 10.0 - kSizeColumn, row.bottom);
    }
    double ClampScroll(double scroll, const VSTGUI::CRect &list,
                       const std::vector<Entry> &entries) const {
        const double content = (double)entries.size() * kRowHeight;
        return std::clamp(scroll, 0.0, std::max(0.0, content - list.getHeight()));
    }
    int RowAt(const VSTGUI::CRect &list, const std::vector<Entry> &entries, double scroll,
              const VSTGUI::CPoint &where) const {
        if (!list.pointInside(where)) return -1;
        const int index = (int)std::floor((where.y - list.top + scroll) / kRowHeight);
        return (index >= 0 && index < (int)entries.size()) ? index : -1;
    }

    void DrawListHeader(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect,
                        const char *title, const std::string &subtitle) const {
        context->setFillColor(VSTGUI::CColor(10, 12, 15, 128));
        context->drawRect(rect, VSTGUI::kDrawFilled);
        VSTGUI::CRect text = rect;
        text.left += 10.0;
        context->setFont(SystemBold(11.0));
        context->setFontColor(VSTGUI::CColor(199, 205, 214, 235));
        DrawSpacedStringAligned(context, title, text, 1.0, VSTGUI::kLeftText);
        if (!subtitle.empty()) {
            // The current sub-folder, in the top bar's accent blue.
            VSTGUI::CRect path = rect;
            path.left += 10.0 + 46.0;
            path.right -= 10.0 + 29.0 + 6.0 + 58.0 + 8.0;
            context->setFont(SystemSemibold(10.0));
            context->setFontColor(Fade(kTopBarAccent, 0.75));
            context->drawString(subtitle.c_str(), path, VSTGUI::kLeftText);
        }
        context->setFrameColor(VSTGUI::CColor(118, 126, 136, 56));
        context->setLineWidth(1.0);
        context->drawLine(VSTGUI::CPoint(rect.left, rect.bottom - 0.5),
                          VSTGUI::CPoint(rect.right, rect.bottom - 0.5));
    }

    void DrawParentRow(VSTGUI::CDrawContext *context, const VSTGUI::CRect &row) const {
        VSTGUI::CRect arrow = row;
        arrow.left += 10.0;
        context->setFont(SystemSemibold(13.0));
        const VSTGUI::CColor color = VSTGUI::CColor(184, 190, 200, canGoUp_ ? 230 : 89);
        context->setFontColor(color);
        context->drawString("\xE2\x86\x90", arrow, VSTGUI::kLeftText);
        VSTGUI::CRect label = row;
        label.left += 34.0;
        context->setFont(SystemNormal(14.4));
        context->setFontColor(color);
        context->drawString("..", label, VSTGUI::kLeftText);
        context->setFrameColor(VSTGUI::CColor(104, 112, 122, 36));
        context->setLineWidth(1.0);
        context->drawLine(VSTGUI::CPoint(row.left, row.bottom - 0.5),
                          VSTGUI::CPoint(row.right, row.bottom - 0.5));
    }

    void DrawRows(VSTGUI::CDrawContext *context, const VSTGUI::CRect &list,
                  const std::vector<Entry> &entries, double scroll, bool files) const {
        VSTGUI::CRect previousClip;
        context->getClipRect(previousClip);
        context->setClipRect(list);
        if (entries.empty() && files) {
            VSTGUI::CRect row = RowRect(list, 0, 0.0);
            row.left += 10.0;
            context->setFont(SystemNormal(13.2));
            context->setFontColor(VSTGUI::CColor(133, 142, 153, 224));
            context->drawString("No samples", row, VSTGUI::kLeftText);
        }
        for (std::size_t i = 0; i < entries.size(); ++i) {
            const VSTGUI::CRect row = RowRect(list, (int)i, scroll);
            if (row.bottom < list.top || row.top > list.bottom) continue;
            const Entry &entry = entries[i];
            // A HELD row wears the selection look, so the press shows before the
            // release picks it.
            const bool selected =
                (files ? (!entry.isDirectory && entry.name == selectedFile_)
                       : ((int)i == selectedFolder_)) ||
                PressedRow(files) == (int)i;
            if (selected) {
                context->setFillColor(kBeige);
                context->drawRect(row, VSTGUI::kDrawFilled);
            }
            const VSTGUI::CColor text = selected ? VSTGUI::CColor(33, 30, 20, 245)
                                                 : VSTGUI::CColor(184, 190, 200, 230);
            VSTGUI::CRect name = row;
            name.left += files ? 10.0 : 12.0;
            name.right -= files ? (10.0 + kSizeColumn + kDeleteColumn) : 34.0;
            if (files) {
                // A folder row wears a folder mark, a sample the waveform one
                // (mac `OxoWaveformRowIcon`).
                DrawRowIcon(context, VSTGUI::CRect(name.left, row.top, name.left + 16.0,
                                                   row.bottom),
                            entry.isDirectory, text);
                name.left += 24.0;
            }
            context->setFont(selected && !files ? SystemSemibold(14.4) : SystemNormal(14.4));
            context->setFontColor(text);
            context->drawString(EllipsizedToWidth(context, entry.name, name.getWidth()).c_str(),
                                name, VSTGUI::kLeftText);
            if (entry.deletable) {
                const VSTGUI::CRect cross = DeleteRect(list, (int)i, scroll, files);
                const VSTGUI::CPoint center(cross.left + cross.getWidth() / 2.0,
                                            cross.top + cross.getHeight() / 2.0);
                context->setFrameColor(files ? VSTGUI::CColor(196, 124, 124, 242) : text);
                context->setLineWidth(1.2);
                const double arm = 4.0;
                context->drawLine(VSTGUI::CPoint(center.x - arm, center.y - arm),
                                  VSTGUI::CPoint(center.x + arm, center.y + arm));
                context->drawLine(VSTGUI::CPoint(center.x - arm, center.y + arm),
                                  VSTGUI::CPoint(center.x + arm, center.y - arm));
            }
            if (!entry.detail.empty()) {
                VSTGUI::CRect size = row;
                size.left = row.right - 10.0 - kSizeColumn;
                size.right = row.right - 10.0;
                context->setFont(SystemNormal(11.2));
                context->setFontColor(selected ? VSTGUI::CColor(33, 30, 20, 179)
                                               : VSTGUI::CColor(133, 142, 153, 224));
                context->drawString(entry.detail.c_str(), size, VSTGUI::kRightText);
            }
            context->setFrameColor(VSTGUI::CColor(104, 112, 122, 36));
            context->setLineWidth(1.0);
            context->drawLine(VSTGUI::CPoint(row.left, row.bottom - 0.5),
                              VSTGUI::CPoint(row.right, row.bottom - 0.5));
        }
        context->setClipRect(previousClip);
    }

    void DrawRowIcon(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, bool isDirectory,
                     const VSTGUI::CColor &color) const {
        const VSTGUI::CPoint center(rect.left + rect.getWidth() / 2.0,
                                    rect.top + rect.getHeight() / 2.0);
        if (isDirectory) {
            VSTGUI::CRect folder(center.x - 6.0, center.y - 4.5, center.x + 6.0, center.y + 4.5);
            FillRound(context, folder, 1.5, Fade(color, 0.8));
            return;
        }
        // Three rising bars: the mac's little waveform glyph.
        context->setFrameColor(Fade(color, 0.85));
        context->setLineWidth(1.4);
        for (int i = 0; i < 3; ++i) {
            const double x = center.x - 4.0 + (double)i * 4.0;
            const double h = 2.0 + (double)i * 2.0;
            context->drawLine(VSTGUI::CPoint(x, center.y - h), VSTGUI::CPoint(x, center.y + h));
        }
    }

    void DrawSpeaker(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect,
                     const VSTGUI::CColor &color) const {
        const VSTGUI::CPoint center(rect.left + rect.getWidth() / 2.0,
                                    rect.top + rect.getHeight() / 2.0);
        // speaker.wave.2.fill: a cone plus two arcs.
        VSTGUI::CRect cone(center.x - 6.0, center.y - 3.0, center.x - 2.0, center.y + 3.0);
        context->setFillColor(color);
        context->drawRect(cone, VSTGUI::kDrawFilled);
        auto path = VSTGUI::owned(context->createGraphicsPath());
        if (path == nullptr) return;
        path->beginSubpath(VSTGUI::CPoint(center.x - 2.0, center.y - 3.0));
        path->addLine(VSTGUI::CPoint(center.x + 1.0, center.y - 6.0));
        path->addLine(VSTGUI::CPoint(center.x + 1.0, center.y + 6.0));
        path->addLine(VSTGUI::CPoint(center.x - 2.0, center.y + 3.0));
        path->closeSubpath();
        context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathFilled);
        context->setFrameColor(color);
        context->setLineWidth(1.2);
        for (int i = 0; i < 2; ++i) {
            const double radius = 3.0 + (double)i * 3.0;
            const VSTGUI::CRect arc(center.x + 2.0 - radius, center.y - radius,
                                    center.x + 2.0 + radius, center.y + radius);
            auto wave = VSTGUI::owned(context->createGraphicsPath());
            if (wave == nullptr) continue;
            wave->addArc(arc, -50.0, 50.0, true);
            context->drawGraphicsPath(wave, VSTGUI::CDrawContext::kPathStroked);
        }
    }

    // Same bar as the waveform dialog's (`OxoAuditionMonitorBar`).
    void DrawMonitorBar(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect,
                        int level) const {
        FillRound(context, rect, 2.0, Hex(0x0E1013));
        const double fraction = std::clamp((double)level, 0.0, 100.0) / 100.0;
        if (fraction > 0.0) {
            VSTGUI::CRect fill = rect;
            fill.right = rect.left + std::max(rect.getWidth() * fraction, 2.0);
            FillRound(context, fill, 2.0, kBeige);
        }
        StrokeRound(context, rect, 2.0, VSTGUI::CColor(99, 109, 120, 89));
        char text[32];
        if (level <= 0) {
            std::snprintf(text, sizeof(text), "-inf dB");
        } else if (level >= 100) {
            std::snprintf(text, sizeof(text), "0.0 dB");
        } else {
            std::snprintf(text, sizeof(text), "%.1f dB", 20.0 * std::log10((double)level / 100.0));
        }
        DrawChipText(context, text, rect, SystemSemibold(8.6), Hex(0x333436), 0.2);
    }

    std::vector<Entry> folders_;
    std::vector<Entry> files_;
    std::string selectedFile_;
    std::string pathText_;
    int selectedFolder_ = -1;
    int slotIndex_ = 0;
    int monitorLevel_ = kMonitorDefaultLevel;
    bool audition_ = false;
    bool canGoUp_ = false;
    bool open_ = false;
    // The armed press and whether the pointer is still on it.
    Press press_;
    bool pressInside_ = true;
    bool monitorDrag_ = false;
    bool monitorDragMoved_ = false;
    double lastMonitorTapMs_ = 0.0;
    double monitorWheelRemainder_ = 0.0;
    VSTGUI::CPoint dragStart_;
    int dragStartLevel_ = 0;
    double folderScroll_ = 0.0;
    double fileScroll_ = 0.0;
};

// The modal dialog layer (`StandardDialog` + `DialogHost`): alert / confirm /
// prompt on a backdrop, 360 wide, panel padding 18, 14 between rows, title 13
// bold + close, a 13pt message, then Cancel / Confirm right-aligned with the
// confirm on the accent. Everything that used to be an ARMED second click on
// Windows (slot CLEAR, pattern CLEAR, preset delete) can now ask like the mac.
//
// PROMPT keeps the same trick as the other text fields: the editor parks a
// CTextEdit over `fieldRect()` and this view draws the well.
class ModalDialog : public VSTGUI::CView {
public:
    enum class Kind { kAlert, kConfirm, kPrompt };

    explicit ModalDialog(const VSTGUI::CRect &frameSize) : VSTGUI::CView(frameSize) {
        setVisible(false);
    }

    // Fired with the (already trimmed) field text for a prompt, "" otherwise.
    std::function<void(std::string)> onConfirm;
    std::function<void()> onCancel;

    bool isOpen() const { return open_; }
    Kind kind() const { return kind_; }

    void show(Kind kind, const std::string &title, const std::string &message,
              const std::string &confirmLabel = "OK",
              const std::string &cancelLabel = "Cancel") {
        kind_ = kind;
        title_ = title;
        message_ = message;
        messageLines_ = WrapMessage(message);
        confirmLabel_ = confirmLabel;
        cancelLabel_ = cancelLabel;
        checkboxLabel_.clear();
        checked_ = false;
        pressed_ = Button::kNone;
        open_ = true;
        setVisible(true);
        setMouseEnabled(true);
        invalid();
    }

    void hide() {
        if (!open_) return;
        open_ = false;
        pressed_ = Button::kNone;
        setVisible(false);
        invalid();
    }

    // RETURN / ESCAPE (the editor's keyboard hook): the same two exits the
    // buttons take, so a key press cannot skip the callbacks.
    void triggerConfirm() {
        if (!open_ || !confirmEnabled_) return;
        auto confirm = onConfirm;
        hide();
        if (confirm) confirm(fieldText_);
    }
    void triggerCancel() {
        if (!open_) return;
        Cancel();
    }

    // Greys the confirm button out (a prompt that requires a non-empty name).
    void setConfirmEnabled(bool enabled) {
        if (confirmEnabled_ == enabled) return;
        confirmEnabled_ = enabled;
        invalid();
    }

    VSTGUI::CRect fieldRect() const { return LayoutNow().field; }

    // An optional checkbox under the message / a prompt's field (mac
    // `DialogRequest.checkbox`), set AFTER `show` (which clears it);
    // `checked()` is read by the confirm callback.
    void setCheckbox(const std::string &label, bool checked) {
        checkboxLabel_ = label;
        checked_ = checked;
        invalid();
    }
    bool checked() const { return checked_; }

    void draw(VSTGUI::CDrawContext *context) override {
        if (!open_) return;
        BeginSmoothDraw(context);
        const Layout layout = LayoutNow();
        context->setFillColor(VSTGUI::CColor(0, 0, 0, 153)); // backdrop @0.6
        context->drawRect(getViewSize(), VSTGUI::kDrawFilled);
        FillRound(context, layout.panel, 10.0, kPanel);
        StrokeRound(context, layout.panel, 10.0, kBorder);

        context->setFont(SystemBold(13.0));
        context->setFontColor(kText);
        context->drawString(title_.c_str(), layout.title, VSTGUI::kLeftText);
        DrawButton(context, layout.close, "X  close", Button::kClose, /*accentFill*/ false);
        if (!messageLines_.empty()) {
            context->setFont(SystemNormal(13.0));
            context->setFontColor(kMuted);
            VSTGUI::CRect line = layout.message;
            line.bottom = line.top + kLineHeight;
            for (const std::string &text : messageLines_) {
                context->drawString(text.c_str(), line, VSTGUI::kLeftText);
                line.offset(0.0, kLineHeight);
            }
        }
        if (!checkboxLabel_.empty()) {
            // The SAVE dialog's "Consolidate samples" box, at message size.
            const VSTGUI::CRect &row = layout.checkbox;
            const VSTGUI::CRect box(row.left, row.getCenter().y - 6.5, row.left + 13.0, row.getCenter().y + 6.5);
            if (checked_) {
                FillRound(context, box, 2.0, Fade(kBeige, 0.85));
                context->setFrameColor(VSTGUI::CColor(0, 0, 0, 255));
                context->setLineWidth(1.6);
                context->drawLine(VSTGUI::CPoint(box.left + 2.5, box.getCenter().y), VSTGUI::CPoint(box.left + 5.5, box.bottom - 3.0));
                context->drawLine(VSTGUI::CPoint(box.left + 5.5, box.bottom - 3.0), VSTGUI::CPoint(box.right - 2.5, box.top + 3.0));
            } else {
                StrokeRound(context, box, 2.0, kMuted, 1.2);
            }
            context->setFont(SystemNormal(13.0));
            context->setFontColor(kMuted);
            VSTGUI::CRect label = row;
            label.left = box.right + 6.0;
            context->drawString(checkboxLabel_.c_str(), label, VSTGUI::kLeftText);
        }
        if (kind_ == Kind::kPrompt) {
            FillRound(context, layout.field, 4.0, kStep);
            StrokeRound(context, layout.field, 4.0, kBorder);
        }
        if (kind_ != Kind::kAlert) {
            DrawButton(context, layout.cancel, cancelLabel_, Button::kCancel, false);
        }
        DrawButton(context, layout.confirm, confirmLabel_, Button::kConfirm, /*accentFill*/ true);
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventHandled;
        const Layout layout = LayoutNow();
        // A click OUTSIDE cancels, like the mac backdrop.
        if (!layout.panel.pointInside(where)) {
            Cancel();
            return VSTGUI::kMouseDownEventHandledButDontNeedMovedOrUpEvents;
        }
        if (!checkboxLabel_.empty() && layout.checkbox.pointInside(where)) {
            checked_ = !checked_;
            invalid();
            return VSTGUI::kMouseDownEventHandledButDontNeedMovedOrUpEvents;
        }
        if (layout.close.pointInside(where)) {
            pressed_ = Button::kClose;
        } else if (kind_ != Kind::kAlert && layout.cancel.pointInside(where)) {
            pressed_ = Button::kCancel;
        } else if (layout.confirm.pointInside(where) && confirmEnabled_) {
            pressed_ = Button::kConfirm;
        } else {
            return VSTGUI::kMouseEventHandled;
        }
        invalid();
        return VSTGUI::kMouseEventHandled;
    }

    // The press follows the pointer: dragged off its button it stops looking
    // pressed (and the release below will not fire it).
    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!open_ || pressed_ == Button::kNone || !(buttons & VSTGUI::kLButton)) {
            return VSTGUI::kMouseEventNotHandled;
        }
        const Layout layout = LayoutNow();
        const VSTGUI::CRect &rect = pressed_ == Button::kClose
                                        ? layout.close
                                        : (pressed_ == Button::kCancel ? layout.cancel
                                                                      : layout.confirm);
        const bool inside = rect.pointInside(where);
        if (inside != pressInside_) {
            pressInside_ = inside;
            invalid();
        }
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where,
                                        const VSTGUI::CButtonState &buttons) override {
        (void)buttons;
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        const Button pressed = pressed_;
        pressed_ = Button::kNone;
        pressInside_ = true;
        invalid();
        const Layout layout = LayoutNow();
        switch (pressed) {
            case Button::kClose:
                if (layout.close.pointInside(where)) Cancel();
                return VSTGUI::kMouseEventHandled;
            case Button::kCancel:
                if (layout.cancel.pointInside(where)) Cancel();
                return VSTGUI::kMouseEventHandled;
            case Button::kConfirm:
                if (layout.confirm.pointInside(where) && confirmEnabled_) {
                    // The callback may open the NEXT dialog, so close first.
                    auto confirm = onConfirm;
                    hide();
                    if (confirm) confirm(fieldText_);
                }
                return VSTGUI::kMouseEventHandled;
            default:
                return VSTGUI::kMouseEventHandled;
        }
    }

    // Modal: nothing underneath may react to a wheel.
    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (open_) event.consumed = true;
    }

    // The editor mirrors its CTextEdit here so the confirm callback carries the
    // text (and `setConfirmEnabled` can follow it).
    void setFieldText(const std::string &text) { fieldText_ = text; }

    CLASS_METHODS(ModalDialog, VSTGUI::CView)

private:
    enum class Button { kNone, kClose, kCancel, kConfirm };

    struct Layout {
        VSTGUI::CRect panel, title, close, message, checkbox, field, cancel, confirm;
    };

    static constexpr double kWidth = 360.0;
    static constexpr double kPad = 18.0;
    static constexpr double kRowGap = 14.0;
    static constexpr double kButtonHeight = 30.0;
    static constexpr double kLineHeight = 18.0;
    // VSTGUI draws ONE line per call and cannot wrap, while the mac's messages
    // are SwiftUI Text (wrapped, and the export/import summaries are several
    // sentences). Width is ESTIMATED from the character count, like
    // `ButtonWidth` — the rects are needed in LayoutNow, where there is no
    // CDrawContext to measure with, so the estimate stays deliberately
    // conservative (13pt averages under 7px per character).
    static constexpr std::size_t kMessageMaxChars = 46;

    static std::vector<std::string> WrapMessage(const std::string &message) {
        std::vector<std::string> lines;
        std::size_t start = 0;
        while (start <= message.size()) {
            const std::size_t breakAt = message.find('\n', start);
            const std::string paragraph = message.substr(
                start, breakAt == std::string::npos ? std::string::npos : breakAt - start);
            std::string line;
            std::size_t wordStart = 0;
            while (wordStart <= paragraph.size()) {
                const std::size_t space = paragraph.find(' ', wordStart);
                const std::string word = paragraph.substr(
                    wordStart, space == std::string::npos ? std::string::npos : space - wordStart);
                if (!line.empty() && line.size() + 1 + word.size() > kMessageMaxChars) {
                    lines.push_back(line);
                    line.clear();
                }
                if (!line.empty()) line += " ";
                line += word;
                if (space == std::string::npos) break;
                wordStart = space + 1;
            }
            lines.push_back(line);
            if (breakAt == std::string::npos) break;
            start = breakAt + 1;
        }
        while (!lines.empty() && lines.back().empty()) lines.pop_back();
        return lines;
    }

    Layout LayoutNow() const {
        Layout layout;
        const VSTGUI::CRect view = getViewSize();
        const double titleHeight = 18.0;
        const double messageHeight = kLineHeight * (double)messageLines_.size();
        const double fieldHeight = kind_ == Kind::kPrompt ? 32.0 : 0.0;
        const double checkboxHeight = checkboxLabel_.empty() ? 0.0 : kLineHeight;
        double height = kPad * 2.0 + titleHeight + kButtonHeight + kRowGap + 4.0;
        if (messageHeight > 0.0) height += messageHeight + kRowGap;
        if (checkboxHeight > 0.0) height += checkboxHeight + kRowGap;
        if (fieldHeight > 0.0) height += fieldHeight + kRowGap;
        const double left = view.left + (view.getWidth() - kWidth) / 2.0;
        const double top = view.top + (view.getHeight() - height) / 2.0;
        layout.panel = VSTGUI::CRect(left, top, left + kWidth, top + height);
        const double contentLeft = left + kPad;
        const double contentRight = left + kWidth - kPad;
        double y = top + kPad;
        layout.title = VSTGUI::CRect(contentLeft, y, contentRight - 90.0, y + titleHeight);
        layout.close = VSTGUI::CRect(contentRight - 84.0, y - 4.0, contentRight, y - 4.0 + 26.0);
        y += titleHeight + kRowGap;
        if (messageHeight > 0.0) {
            layout.message = VSTGUI::CRect(contentLeft, y, contentRight, y + messageHeight);
            y += messageHeight + kRowGap;
        }
        // A prompt's box sits under its field ("Rename pad too").
        if (fieldHeight > 0.0) {
            layout.field = VSTGUI::CRect(contentLeft, y, contentRight, y + fieldHeight);
            y += fieldHeight + kRowGap;
        }
        if (checkboxHeight > 0.0) {
            // The click target: the box + its label (estimated like ButtonWidth).
            const double width = std::min(contentRight - contentLeft, 19.0 + (double)checkboxLabel_.size() * 7.0);
            layout.checkbox = VSTGUI::CRect(contentLeft, y, contentLeft + width, y + checkboxHeight);
            y += checkboxHeight + kRowGap;
        }
        y += 4.0; // mac `.padding(.top, 4)` on the button row
        const double confirmWidth = ButtonWidth(confirmLabel_);
        layout.confirm =
            VSTGUI::CRect(contentRight - confirmWidth, y, contentRight, y + kButtonHeight);
        const double cancelWidth = ButtonWidth(cancelLabel_);
        layout.cancel = VSTGUI::CRect(layout.confirm.left - 16.0 - cancelWidth, y,
                                      layout.confirm.left - 16.0, y + kButtonHeight);
        return layout;
    }

    static double ButtonWidth(const std::string &label) {
        return 32.0 + (double)label.size() * 7.0;
    }

    void Cancel() {
        auto cancel = onCancel;
        hide();
        if (cancel) cancel();
    }

    void DrawButton(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect,
                    const std::string &label, Button button, bool accentFill) const {
        const bool enabled = button != Button::kConfirm || confirmEnabled_;
        const bool highlighted =
            enabled && (accentFill || (pressed_ == button && pressInside_));
        VSTGUI::CColor fill = highlighted ? Fade(kBeige, enabled ? 0.85 : 0.35)
                                          : Fade(kStep, enabled ? 1.0 : 0.6);
        FillRound(context, rect, 4.0, fill);
        StrokeRound(context, rect, 4.0, kBorder);
        // The close chip stays dim like the browser / load dialogs' X close.
        VSTGUI::CColor text = highlighted ? VSTGUI::CColor(0, 0, 0, 255)
                                          : (button == Button::kClose ? Hex(0x7F8592) : kText);
        if (!enabled) text.alpha = (std::uint8_t)std::lround(text.alpha * 0.5);
        DrawChipText(context, label, rect, SystemBold(12.0), text);
    }

    Kind kind_ = Kind::kConfirm;
    std::string title_;
    std::string message_;
    std::vector<std::string> messageLines_;
    std::string confirmLabel_ = "OK";
    std::string cancelLabel_ = "Cancel";
    std::string checkboxLabel_;
    bool checked_ = false;
    std::string fieldText_;
    bool confirmEnabled_ = true;
    bool open_ = false;
    Button pressed_ = Button::kNone;
    bool pressInside_ = true;
};

// Desktop About dialog (mac `AboutDialog` in OxoSampleRootView): "About"
// header + X close, the OXO wordmark, centred Website / Manual / Support
// sections, then the version. Website and Manual are links the
// editor answers by opening the URL; Support is the plain email, like the mac.
class AboutDialog : public VSTGUI::CView {
public:
    explicit AboutDialog(const VSTGUI::CRect &frameSize) : VSTGUI::CView(frameSize) {
        setVisible(false);
    }

    std::function<void()> onWebsite;
    std::function<void()> onManual;
    // "Show the tips panel" (mac About): the only way back to the first-run
    // tips once dismissed for good.
    std::function<void()> onShowTips;

    bool isOpen() const { return open_; }

    void show(const std::string &versionLabel) {
        versionLabel_ = versionLabel;
        pressed_ = Button::kNone;
        open_ = true;
        setVisible(true);
        setMouseEnabled(true);
        invalid();
    }

    void hide() {
        if (!open_) return;
        open_ = false;
        pressed_ = Button::kNone;
        setVisible(false);
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        if (!open_) return;
        BeginSmoothDraw(context);
        const Layout layout = LayoutNow();
        context->setFillColor(VSTGUI::CColor(0, 0, 0, 153)); // backdrop @0.6
        context->drawRect(getViewSize(), VSTGUI::kDrawFilled);
        FillRound(context, layout.panel, 10.0, kPanel);
        StrokeRound(context, layout.panel, 10.0, kBorder);

        context->setFont(SystemBold(13.0));
        context->setFontColor(kText);
        context->drawString("About", layout.title, VSTGUI::kLeftText);
        // Close chip, the editor's dim look.
        {
            const bool held = pressed_ == Button::kClose && pressInside_;
            FillRound(context, layout.close, 4.0, held ? Fade(kBeige, 0.85) : kStep);
            StrokeRound(context, layout.close, 4.0, kBorder);
            DrawChipText(context, "X  close", layout.close, SystemBold(12.0),
                         held ? VSTGUI::CColor(0, 0, 0, 255) : Hex(0x7F8592));
        }

        // The wordmark, mac `Text("oxo")` 31pt bold with 11pt tracking.
        DrawChipText(context, "oxo", layout.wordmark, SystemBold(31.0), kTopBarText, 11.0);

        static const char *kLabels[kSectionCount] = {"Website", "Manual", "Support"};
        static const char *kValues[kSectionCount] = {
            "oxo-music.com", "oxo-music.com/products/oxo_drums/", "contact@oxo-music.com"};
        const VSTGUI::CColor linkBlue = Hex(0x0A84FF); // SwiftUI Link, dark mode
        for (int i = 0; i < kSectionCount; ++i) {
            DrawChipText(context, kLabels[i], layout.sectionLabels[(std::size_t)i],
                         SystemSemibold(11.0), kTopBarMuted);
            DrawChipText(context, kValues[i], layout.sectionValues[(std::size_t)i],
                         SystemSemibold(13.0), i == 2 ? kTopBarText : linkBlue);
        }

        // Deliberately quiet (mac): 10pt muted, underlined, beige while held.
        {
            const char *label = "Show the tips panel";
            context->setFont(SystemSemibold(10.0));
            const VSTGUI::CColor color = pressed_ == Button::kTips && pressInside_ ? kBeige : kTopBarMuted;
            context->setFontColor(color);
            const double tw = context->getStringWidth(label);
            const VSTGUI::CRect &link = layout.tipsLink;
            const VSTGUI::CRect text(link.getCenter().x - tw / 2.0, link.top, link.getCenter().x + tw / 2.0 + 1.0, link.bottom);
            context->drawString(label, text, VSTGUI::kLeftText);
            context->setFillColor(color);
            context->drawRect(VSTGUI::CRect(text.left, link.bottom - 2.0, text.left + tw, link.bottom - 1.0), VSTGUI::kDrawFilled);
        }

        context->setFont(SystemSemibold(10.0));
        context->setFontColor(kTopBarMuted);
        context->drawString(versionLabel_.c_str(), layout.version, VSTGUI::kLeftText);
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventHandled;
        const Layout layout = LayoutNow();
        if (!layout.panel.pointInside(where)) {
            hide();
            return VSTGUI::kMouseDownEventHandledButDontNeedMovedOrUpEvents;
        }
        if (layout.close.pointInside(where)) {
            pressed_ = Button::kClose;
        } else if (layout.sectionValues[0].pointInside(where)) {
            pressed_ = Button::kWebsite;
        } else if (layout.sectionValues[1].pointInside(where)) {
            pressed_ = Button::kManual;
        } else if (layout.tipsLink.pointInside(where)) {
            pressed_ = Button::kTips;
        } else {
            return VSTGUI::kMouseEventHandled;
        }
        invalid();
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!open_ || pressed_ == Button::kNone || !(buttons & VSTGUI::kLButton)) {
            return VSTGUI::kMouseEventNotHandled;
        }
        const bool inside = RectFor(pressed_).pointInside(where);
        if (inside != pressInside_) {
            pressInside_ = inside;
            invalid();
        }
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where,
                                        const VSTGUI::CButtonState &buttons) override {
        (void)buttons;
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        const Button pressed = pressed_;
        pressed_ = Button::kNone;
        pressInside_ = true;
        invalid();
        if (pressed == Button::kNone || !RectFor(pressed).pointInside(where)) {
            return VSTGUI::kMouseEventHandled;
        }
        switch (pressed) {
            case Button::kClose: hide(); break;
            case Button::kWebsite:
                if (onWebsite) onWebsite();
                break;
            case Button::kManual:
                if (onManual) onManual();
                break;
            case Button::kTips:
                hide();
                if (onShowTips) onShowTips();
                break;
            default: break;
        }
        return VSTGUI::kMouseEventHandled;
    }

    // Modal: nothing underneath may react to a wheel.
    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (open_) event.consumed = true;
    }

    CLASS_METHODS(AboutDialog, VSTGUI::CView)

private:
    enum class Button { kNone, kClose, kWebsite, kManual, kTips };
    static constexpr int kSectionCount = 3;
    static constexpr double kTipsLinkHeight = 16.0;

    struct Layout {
        VSTGUI::CRect panel, title, close, wordmark;
        VSTGUI::CRect sectionLabels[kSectionCount], sectionValues[kSectionCount];
        VSTGUI::CRect tipsLink;
        VSTGUI::CRect version;
    };

    static constexpr double kWidth = 380.0; // mac ModalPanel(width: 380)
    static constexpr double kPad = 18.0;
    static constexpr double kSectionGap = 16.0;
    static constexpr double kFooterLineHeight = 14.0;

    Layout LayoutNow() const {
        Layout layout;
        const VSTGUI::CRect view = getViewSize();
        const double titleHeight = 18.0;
        const double wordmarkHeight = 36.0;
        const double footerHeight = kFooterLineHeight;
        const double height = kPad * 2.0 + titleHeight + 8.0 + wordmarkHeight +
                              kSectionGap + kSectionCount * (14.0 + 4.0 + 16.0) +
                              (kSectionCount - 1) * kSectionGap + 12.0 + kTipsLinkHeight + 12.0 + footerHeight;
        const double left = view.left + (view.getWidth() - kWidth) / 2.0;
        const double top = view.top + (view.getHeight() - height) / 2.0;
        layout.panel = VSTGUI::CRect(left, top, left + kWidth, top + height);
        const double contentLeft = left + kPad;
        const double contentRight = left + kWidth - kPad;
        double y = top + kPad;
        layout.title = VSTGUI::CRect(contentLeft, y, contentRight - 90.0, y + titleHeight);
        layout.close = VSTGUI::CRect(contentRight - 84.0, y - 4.0, contentRight, y - 4.0 + 26.0);
        y += titleHeight + 8.0; // tightened, like the mac's pulled-up wordmark
        layout.wordmark = VSTGUI::CRect(contentLeft, y, contentRight, y + wordmarkHeight);
        y += wordmarkHeight + kSectionGap;
        for (int i = 0; i < kSectionCount; ++i) {
            layout.sectionLabels[(std::size_t)i] =
                VSTGUI::CRect(contentLeft, y, contentRight, y + 14.0);
            y += 14.0 + 4.0;
            layout.sectionValues[(std::size_t)i] =
                VSTGUI::CRect(contentLeft, y, contentRight, y + 16.0);
            y += 16.0;
            if (i + 1 < kSectionCount) y += kSectionGap;
        }
        y += 12.0;
        layout.tipsLink = VSTGUI::CRect(contentLeft, y, contentRight, y + kTipsLinkHeight);
        y += kTipsLinkHeight + 12.0;
        layout.version = VSTGUI::CRect(contentLeft, y, contentRight, y + kFooterLineHeight);
        return layout;
    }

    VSTGUI::CRect RectFor(Button button) const {
        const Layout layout = LayoutNow();
        switch (button) {
            case Button::kClose: return layout.close;
            case Button::kWebsite: return layout.sectionValues[0];
            case Button::kManual: return layout.sectionValues[1];
            case Button::kTips: return layout.tipsLink;
            default: return {};
        }
    }

    std::string versionLabel_;
    bool open_ = false;
    Button pressed_ = Button::kNone;
    bool pressInside_ = true;
};

// First-run tips (mac `TipsDialog`, "Getting started"): the orange semibold
// lines, WORD-WRAPPED to the panel (measured with the draw context: VSTGUI
// draws one line per call), the picture fitted under them, then "Don't show
// again" / "OK" right-aligned. No close chip and no
// backdrop dismiss: the two buttons are the only exits (ESCAPE / RETURN =
// OK, mac VST3 `closeTopmostDialog`), so "for now" vs "for good" is explicit.
class TipsDialog : public VSTGUI::CView {
public:
    explicit TipsDialog(const VSTGUI::CRect &frameSize) : VSTGUI::CView(frameSize) {
        setVisible(false);
    }

    // `forever` = "Don't show again".
    std::function<void(bool forever)> onDismiss;

    bool isOpen() const { return open_; }

    void show(std::vector<std::string> tips, VSTGUI::SharedPointer<VSTGUI::CBitmap> image) {
        tips_ = std::move(tips);
        image_ = std::move(image);
        lines_.clear();
        wrapped_ = false;
        pressed_ = Button::kNone;
        open_ = true;
        setVisible(true);
        setMouseEnabled(true);
        invalid();
    }

    void hide() {
        if (!open_) return;
        open_ = false;
        pressed_ = Button::kNone;
        setVisible(false);
        invalid();
    }

    void dismiss(bool forever) {
        if (!open_) return;
        auto callback = onDismiss;
        hide();
        if (callback) callback(forever);
    }

    void draw(VSTGUI::CDrawContext *context) override {
        if (!open_) return;
        BeginSmoothDraw(context);
        if (!wrapped_) Wrap(context);
        const Layout layout = LayoutNow();
        context->setFillColor(VSTGUI::CColor(0, 0, 0, 184)); // backdrop @0.72 (mac)
        context->drawRect(getViewSize(), VSTGUI::kDrawFilled);
        FillRound(context, layout.panel, 10.0, kPanel);
        StrokeRound(context, layout.panel, 10.0, kBorder);

        context->setFont(SystemBold(13.0));
        context->setFontColor(kText);
        context->drawString("Getting started", layout.title, VSTGUI::kLeftText);

        double y = layout.text.top;
        context->setFont(SystemSemibold(kFontSize));
        context->setFontColor(kTipColor);
        for (std::size_t i = 0; i < lines_.size(); ++i) {
            const Line &line = lines_[i];
            if (line.tipStart && i > 0) y += kTipGap;
            const VSTGUI::CRect cell(layout.text.left, y, layout.text.right + 40.0, y + kLineHeight);
            context->drawString(line.text.c_str(), cell, VSTGUI::kLeftText);
            y += kLineHeight;
        }
        if (image_ != nullptr && layout.image.getWidth() > 0.0) {
            const double scale = layout.image.getWidth() / image_->getWidth();
            context->saveGlobalState();
            context->setBitmapInterpolationQuality(VSTGUI::BitmapInterpolationQuality::kHigh); // mac `.interpolation(.high)`
            {
                VSTGUI::CDrawContext::Transform transform(
                    *context, VSTGUI::CGraphicsTransform().scale(scale, scale).translate(layout.image.left, layout.image.top));
                context->drawBitmap(image_, VSTGUI::CRect(0.0, 0.0, image_->getWidth(), image_->getHeight()));
            }
            context->restoreGlobalState();
        }
        context->setFont(HintFont());
        context->setFontColor(kTopBarMuted);
        context->drawString(kReopenHint, layout.hint, VSTGUI::kRightText);
        DrawButton(context, layout.never, "Don't show again", Button::kNever, false);
        DrawButton(context, layout.ok, "OK", Button::kOk, true);
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventHandled;
        const Layout layout = LayoutNow();
        if (layout.never.pointInside(where)) pressed_ = Button::kNever;
        else if (layout.ok.pointInside(where)) pressed_ = Button::kOk;
        else return VSTGUI::kMouseEventHandled; // the backdrop does nothing
        pressInside_ = true;
        invalid();
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!open_ || pressed_ == Button::kNone || !(buttons & VSTGUI::kLButton)) {
            return VSTGUI::kMouseEventNotHandled;
        }
        const Layout layout = LayoutNow();
        const bool inside = (pressed_ == Button::kOk ? layout.ok : layout.never).pointInside(where);
        if (inside != pressInside_) {
            pressInside_ = inside;
            invalid();
        }
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where,
                                        const VSTGUI::CButtonState &buttons) override {
        (void)buttons;
        if (!open_) return VSTGUI::kMouseEventNotHandled;
        const Button pressed = pressed_;
        pressed_ = Button::kNone;
        pressInside_ = true;
        invalid();
        const Layout layout = LayoutNow();
        if (pressed == Button::kOk && layout.ok.pointInside(where)) dismiss(false);
        else if (pressed == Button::kNever && layout.never.pointInside(where)) dismiss(true);
        return VSTGUI::kMouseEventHandled;
    }

    // Modal: nothing underneath may react to a wheel.
    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (open_) event.consumed = true;
    }

    CLASS_METHODS(TipsDialog, VSTGUI::CView)

private:
    enum class Button { kNone, kNever, kOk };

    struct Line {
        std::string text;
        bool tipStart = false;
    };
    struct Layout {
        VSTGUI::CRect panel, title, text, image, hint, never, ok;
    };

    static constexpr double kMaxWidth = 900.0; // mac ModalPanel(width: min(900, ...))
    static constexpr double kPad = 18.0;
    static constexpr double kRowGap = 14.0;
    static constexpr double kFontSize = 15.0;
    static constexpr double kLineHeight = 19.0; // SF 15 semibold's line (mac measured)
    static constexpr double kTipGap = 12.0;
    // mac `TipsDialog.lineColor`: the pictured selection's orange.
    static inline const VSTGUI::CColor kTipColor = VSTGUI::CColor(0xE2, 0xA6, 0x5C, 255);
    static constexpr double kButtonHeight = 30.0;
    // mac `TipsDialog.reopenHint`: dim italic, right-aligned left of the buttons.
    static constexpr const char *kReopenHint = "You can reopen this dialog anytime from menu > About";
    static VSTGUI::SharedPointer<VSTGUI::CFontDesc> HintFont() {
        return VSTGUI::makeOwned<VSTGUI::CFontDesc>("Segoe UI", SnapFontSize(12.0), VSTGUI::kItalicFace);
    }

    double PanelWidth() const { return std::min(kMaxWidth, std::max(320.0, getViewSize().getWidth() - 32.0)); }
    // mac `tipTextWidth`: the panel minus its padding.
    double TextWidth() const { return std::max(PanelWidth() - 2.0 * kPad, 220.0); }
    // mac `maxImageHeight`: what the texts and buttons leave.
    double MaxImageHeight() const { return std::max(120.0, getViewSize().getHeight() - 32.0 - 270.0); }

    // Greedy word wrap of every tip into `lines_`, measured with the real font.
    void Wrap(VSTGUI::CDrawContext *context) {
        lines_.clear();
        const double width = TextWidth();
        context->setFont(SystemSemibold(kFontSize));
        for (const std::string &tip : tips_) {
            Line line;
            line.tipStart = true;
            std::size_t start = 0;
            while (start < tip.size()) {
                std::size_t end = tip.find(' ', start);
                if (end == std::string::npos) end = tip.size();
                const std::string word = tip.substr(start, end - start);
                start = end + 1;
                if (word.empty()) continue;
                const std::string joined = line.text.empty() ? word : line.text + " " + word;
                if (!line.text.empty() && context->getStringWidth(joined.c_str()) > width) {
                    lines_.push_back(std::move(line));
                    line = Line();
                    line.text = word;
                } else {
                    line.text = joined;
                }
            }
            if (!line.text.empty()) lines_.push_back(std::move(line));
        }
        wrapped_ = true;
    }

    // The picture at half the text column (mac `imageWidthFraction`),
    // centered, capped by `MaxImageHeight`.
    VSTGUI::CPoint ImageSize() const {
        if (image_ == nullptr || image_->getWidth() <= 0.0 || image_->getHeight() <= 0.0) return {0.0, 0.0};
        const double scale = std::min(TextWidth() * 0.5 / image_->getWidth(), MaxImageHeight() / image_->getHeight());
        return {image_->getWidth() * scale, image_->getHeight() * scale};
    }

    Layout LayoutNow() const {
        Layout layout;
        const VSTGUI::CRect view = getViewSize();
        const double width = PanelWidth();
        int tipCount = 0;
        for (const Line &line : lines_) tipCount += line.tipStart ? 1 : 0;
        const double textHeight = kLineHeight * (double)lines_.size() + kTipGap * (double)std::max(tipCount - 1, 0);
        const double titleHeight = 16.0; // mac ModalHeader without its close chip
        const VSTGUI::CPoint imageSize = ImageSize();
        const double imageBlock = imageSize.y > 0.0 ? imageSize.y + kRowGap : 0.0;
        const double height = kPad * 2.0 + titleHeight + kRowGap + textHeight + kRowGap + imageBlock + kButtonHeight;
        const double left = view.left + (view.getWidth() - width) / 2.0;
        const double top = view.top + (view.getHeight() - height) / 2.0;
        layout.panel = VSTGUI::CRect(left, top, left + width, top + height);
        const double contentLeft = left + kPad;
        const double contentRight = left + width - kPad;
        double y = top + kPad;
        layout.title = VSTGUI::CRect(contentLeft, y, contentRight, y + titleHeight);
        y += titleHeight + kRowGap;
        layout.text = VSTGUI::CRect(contentLeft, y, contentLeft + TextWidth(), y + textHeight);
        y += textHeight + kRowGap;
        if (imageSize.y > 0.0) {
            const double imageLeft = contentLeft + (TextWidth() - imageSize.x) / 2.0;
            layout.image = VSTGUI::CRect(imageLeft, y, imageLeft + imageSize.x, y + imageSize.y);
            y += imageBlock;
        }
        const double okWidth = std::max(72.0, ButtonWidth("OK"));
        layout.ok = VSTGUI::CRect(contentRight - okWidth, y, contentRight, y + kButtonHeight);
        const double neverWidth = ButtonWidth("Don't show again");
        layout.never = VSTGUI::CRect(layout.ok.left - 16.0 - neverWidth, y, layout.ok.left - 16.0, y + kButtonHeight);
        layout.hint = VSTGUI::CRect(contentLeft, y, layout.never.left - 16.0, y + kButtonHeight);
        return layout;
    }

    static double ButtonWidth(const std::string &label) { return 32.0 + (double)label.size() * 7.0; }

    // ModalDialog's pill: the accent-filled OK, the other beige while held.
    void DrawButton(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, const std::string &label,
                    Button button, bool accentFill) const {
        const bool highlighted = accentFill || (pressed_ == button && pressInside_);
        FillRound(context, rect, 4.0, highlighted ? Fade(kBeige, 0.85) : kStep);
        StrokeRound(context, rect, 4.0, kBorder);
        DrawChipText(context, label, rect, SystemBold(12.0), highlighted ? VSTGUI::CColor(0, 0, 0, 255) : kText);
    }

    std::vector<std::string> tips_;
    VSTGUI::SharedPointer<VSTGUI::CBitmap> image_;
    std::vector<Line> lines_;
    bool wrapped_ = false;
    bool open_ = false;
    Button pressed_ = Button::kNone;
    bool pressInside_ = true;
};

// The steps-flavoured top bar chip (OxoTopBarButton): topBarStep body,
// topBarBorder hairline, 2pt radius, system semibold 12 label in
// topBarMuted. `glyph` draws the mac's SF-symbol equivalents by hand.
class TopBarChip : public VSTGUI::CControl {
public:
    enum class Glyph { kNone, kUndo, kRedo, kFloppy, kMenu, kKeyboard, kRecDot, kTuningFork, kMixer };

    TopBarChip(const VSTGUI::CRect &size, VSTGUI::IControlListener *listener, std::int32_t tag,
               const std::string &label, Glyph glyph = Glyph::kNone)
        : VSTGUI::CControl(size, listener, tag), label_(label), glyph_(glyph) {}

    void setActive(bool active) {
        if (active_ == active) return;
        active_ = active;
        invalid();
    }
    void setTextColor(VSTGUI::CColor color) {
        if (textColor_ == color) return;
        textColor_ = color;
        invalid();
    }
    // Dimmed content (undo/redo when the stack is empty: mac opacity 0.35).
    void setContentDimmed(bool dimmed) {
        if (contentDimmed_ == dimmed) return;
        contentDimmed_ = dimmed;
        invalid();
    }
    // Red "recording/redirecting" look (REC + MIDI IN capture chips).
    void setRedWhenActive(bool red) { redWhenActive_ = red; }
    // Any other active colour (the global SOLO chip: yellow body, dark
    // label). Wins over the red look while the chip is active.
    void setActivePalette(VSTGUI::CColor fill, VSTGUI::CColor text) {
        activeFill_ = fill;
        activeText_ = text;
        hasActivePalette_ = true;
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        const VSTGUI::CRect r = getViewSize();
        const bool custom = active_ && hasActivePalette_;
        const bool red = active_ && redWhenActive_ && !custom;
        // A HELD chip lights up beige with dark content — the same pressed look
        // the dialog buttons already use, and the only feedback these chips have
        // (their "active" state is red, which must stay reserved for recording).
        // Red = the mac's fixed Exit-MIDI-Learn look (OxoTheme.recButton /
        // muteActive @0.8 / 0xF2DEDE), not a theme key. The radius is the
        // theme's `topbar_button_radius`.
        const double radius = T.topbarButtonRadius;
        if (pressed_) {
            FillRound(context, r, radius, kBeige);
            StrokeRound(context, r, radius, kBeige);
        } else {
            FillRound(context, r, radius, custom ? activeFill_ : (red ? kRecButton : T.topbarButtonBg));
            StrokeRound(context, r, radius,
                        custom ? activeFill_ : (red ? Fade(kMuteActive, 0.8) : T.topbarButtonBorder));
        }
        VSTGUI::CColor content = pressed_ ? Hex(0x101012)
                               : custom   ? activeText_
                               : red      ? kRecChipText
                                          : textColor_;
        if (contentDimmed_) content = Fade(content, 0.35);

        VSTGUI::CRect labelRect = r;
        if (glyph_ != Glyph::kNone) {
            const double glyphSize = glyph_ == Glyph::kRecDot ? 8.0
                                   : glyph_ == Glyph::kKeyboard ? 11.0
                                   : glyph_ == Glyph::kTuningFork ? 16.0
                                                                : 12.0;
            const double glyphW = glyph_ == Glyph::kKeyboard ? 13.0
                                : glyph_ == Glyph::kTuningFork ? 18.0
                                                               : glyphSize;
            if (label_.empty()) {
                const VSTGUI::CRect box(r.left + (r.getWidth() - glyphW) / 2.0,
                                        r.top + (r.getHeight() - glyphSize) / 2.0,
                                        r.left + (r.getWidth() + glyphW) / 2.0,
                                        r.top + (r.getHeight() + glyphSize) / 2.0);
                drawGlyph(context, box, content);
            } else {
                // Icon + text pair (Rec, Save): 6pt gap, whole group centred.
                context->setFont(SystemSemibold(12.0));
                const double textW = context->getStringWidth(label_.c_str());
                const double totalW = glyphW + 6.0 + textW;
                const double left = r.left + (r.getWidth() - totalW) / 2.0;
                const VSTGUI::CRect box(left, r.top + (r.getHeight() - glyphSize) / 2.0,
                                        left + glyphW,
                                        r.top + (r.getHeight() + glyphSize) / 2.0);
                drawGlyph(context, box, content);
                labelRect.left = left + glyphW + 6.0;
                labelRect.right = labelRect.left + textW;
            }
        }
        if (!label_.empty()) {
            DrawChipText(context, label_, labelRect, SystemSemibold(12.0), content);
        }
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        (void)where;
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        SetPressedState(this, pressed_, true);
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        SetPressedState(this, pressed_, getViewSize().pointInside(where));
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where,
                                        const VSTGUI::CButtonState &buttons) override {
        (void)buttons;
        const bool fires = pressed_ && getViewSize().pointInside(where);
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

    CLASS_METHODS(TopBarChip, VSTGUI::CControl)

private:
    void drawGlyph(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box,
                   const VSTGUI::CColor &color) const {
        switch (glyph_) {
            case Glyph::kNone: break;
            case Glyph::kRecDot: {
                context->setFillColor(active_ ? Hex(0xFFFFFF) : Fade(kMuteActive, 0.7));
                context->drawEllipse(box, VSTGUI::kDrawFilled);
                break;
            }
            case Glyph::kUndo:
            case Glyph::kRedo:
                DrawUturnArrow(context, box, glyph_ == Glyph::kUndo, color);
                break;
            case Glyph::kMixer: {
                // slider.vertical.3: three faders, their caps at different heights.
                const double caps[3] = {0.65, 0.3, 0.55};
                context->setFillColor(color);
                for (int i = 0; i < 3; ++i) {
                    const double x = box.left + 2.0 + i * (box.getWidth() - 4.0) / 2.0;
                    context->drawRect(VSTGUI::CRect(x - 0.6, box.top, x + 0.6, box.bottom), VSTGUI::kDrawFilled);
                    const double y = box.top + caps[i] * box.getHeight();
                    FillRound(context, VSTGUI::CRect(x - 2.2, y - 1.3, x + 2.2, y + 1.3), 1.0, color);
                }
                break;
            }
            case Glyph::kMenu: {
                // line.3.horizontal
                context->setFillColor(color);
                for (int i = 0; i < 3; ++i) {
                    const double y = box.top + 1.0 + i * (box.getHeight() - 2.0) / 2.0;
                    context->drawRect(VSTGUI::CRect(box.left, y - 0.7, box.right, y + 0.7),
                                      VSTGUI::kDrawFilled);
                }
                break;
            }
            case Glyph::kFloppy: {
                // oxo_steps FloppyDiskIcon, 24x24 design box scaled to `box`.
                const double sx = box.getWidth() / 24.0;
                const double sy = box.getHeight() / 24.0;
                auto path = VSTGUI::owned(context->createGraphicsPath());
                if (path == nullptr) break;
                const auto P = [&](double x, double y) {
                    return VSTGUI::CPoint(box.left + x * sx, box.top + y * sy);
                };
                path->beginSubpath(P(5, 3));
                path->addLine(P(16, 3));
                path->addLine(P(19, 6));
                path->addLine(P(19, 19));
                path->addLine(P(17, 21));
                path->addLine(P(5, 21));
                path->addLine(P(3, 19));
                path->addLine(P(3, 5));
                path->closeSubpath();
                path->beginSubpath(P(8, 3));
                path->addLine(P(8, 9));
                path->addLine(P(15, 9));
                path->addLine(P(15, 3));
                path->beginSubpath(P(7, 21));
                path->addLine(P(7, 14));
                path->addLine(P(17, 14));
                path->addLine(P(17, 21));
                context->setFrameColor(color);
                context->setLineWidth(2.0 * std::min(sx, sy));
                context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
                break;
            }
            case Glyph::kTuningFork: {
                // mac `TopBarTuningForkIcon`: 24-unit grid, fork centred at x 12,
                // two sound arcs a side drawn lighter.
                const double s = std::min(box.getWidth(), box.getHeight()) / 24.0;
                const double ox = box.left + (box.getWidth() - 24.0 * s) / 2.0;
                const double oy = box.top + (box.getHeight() - 24.0 * s) / 2.0;
                const auto P = [&](double x, double y) { return VSTGUI::CPoint(ox + x * s, oy + y * s); };
                auto fork = VSTGUI::owned(context->createGraphicsPath());
                if (fork == nullptr) break;
                fork->beginSubpath(P(9, 2));
                fork->addLine(P(9, 10));
                fork->addBezierCurve(P(9, 13.3), P(15, 13.3), P(15, 10));
                fork->addLine(P(15, 2));
                fork->beginSubpath(P(12, 13));
                fork->addLine(P(12, 20));
                context->setFrameColor(color);
                context->setLineWidth(2.0 * s);
                context->setLineStyle(VSTGUI::CLineStyle(VSTGUI::CLineStyle::kLineCapRound,
                                                         VSTGUI::CLineStyle::kLineJoinRound));
                context->drawGraphicsPath(fork, VSTGUI::CDrawContext::kPathStroked);
                context->setFillColor(color);
                context->drawEllipse(VSTGUI::CRect(P(12, 21).x - 1.8 * s, P(12, 21).y - 1.8 * s,
                                                   P(12, 21).x + 1.8 * s, P(12, 21).y + 1.8 * s),
                                     VSTGUI::kDrawFilled);
                auto arcs = VSTGUI::owned(context->createGraphicsPath());
                if (arcs != nullptr) {
                    for (double side : {-1.0, 1.0}) {
                        arcs->beginSubpath(P(12 + side * 5, 5));
                        arcs->addBezierCurve(P(12 + side * 6.5, 7), P(12 + side * 6.5, 9), P(12 + side * 5, 11));
                        arcs->beginSubpath(P(12 + side * 8, 3.5));
                        arcs->addBezierCurve(P(12 + side * 10.3, 6.5), P(12 + side * 10.3, 9.5), P(12 + side * 8, 12.5));
                    }
                    context->setFrameColor(Fade(color, 0.55));
                    context->setLineWidth(1.4 * s);
                    context->drawGraphicsPath(arcs, VSTGUI::CDrawContext::kPathStroked);
                }
                context->setLineStyle(VSTGUI::kLineSolid);
                break;
            }
            case Glyph::kKeyboard: {
                // 13x11 frame, separators at x=4/8, black keys 2pt wide.
                context->setFrameColor(color);
                context->setLineWidth(1.0);
                VSTGUI::CRect frame(box.left + 0.5, box.top + 0.5, box.left + 12.5,
                                    box.top + 10.5);
                context->drawRect(frame, VSTGUI::kDrawStroked);
                context->setFillColor(color);
                for (double sepX : {4.0, 8.0}) {
                    context->drawRect(VSTGUI::CRect(box.left + sepX, box.top + 1.0,
                                                    box.left + sepX + 1.0, box.top + 10.0),
                                      VSTGUI::kDrawFilled);
                    context->drawRect(VSTGUI::CRect(box.left + sepX - 0.5, box.top + 1.0,
                                                    box.left + sepX + 1.5, box.top + 7.0),
                                      VSTGUI::kDrawFilled);
                }
                break;
            }
        }
    }

    std::string label_;
    Glyph glyph_;
    bool active_ = false;
    bool redWhenActive_ = false;
    bool hasActivePalette_ = false;
    bool contentDimmed_ = false;
    bool pressed_ = false;
    VSTGUI::CColor textColor_ = T.topbarButtonText;
    VSTGUI::CColor activeFill_ = T.topbarButtonBg;
    VSTGUI::CColor activeText_ = T.topbarButtonText;
};

// The mac mini knob (OxoMiniKnob, CSS .mini-knob, 14pt): dark body, two
// hairline rims, teal 1.2x4 pointer, same -140..+140 travel and 240pt throw
// as the big knob. Used by RANDOM / X-FADE / VEL>LPF / VEL>LEVEL /
// PORTAMENTO and the top bar volume knob (16pt).
class MiniKnob : public VSTGUI::CControl, public HoverReadout {
public:
    MiniKnob(const VSTGUI::CRect &size, VSTGUI::IControlListener *listener, std::int32_t tag,
             int minValue, int maxValue)
        : VSTGUI::CControl(size, listener, tag) {
        setMin((float)minValue);
        setMax((float)maxValue);
        value = (float)minValue;
    }

    void setDimmed(bool dimmed) {
        if (dimmed_ == dimmed) return;
        dimmed_ = dimmed;
        invalid();
    }

    // Body colour instead of the theme's (Oxo Drums: the FX colours, mac
    // OxoMiniKnob `tint`).
    void setTint(const VSTGUI::CColor &tint) {
        tint_ = tint;
        hasTint_ = true;
        invalid();
    }

    // An OPTIONAL help tip (OxoWinHelpTips.h) on hover, dimmed or not (mac
    // `.oxoTooltip(_, optional: true)`).
    void setHelpTip(TooltipView *tooltips, const char *text) {
        tooltips_ = tooltips;
        helpTip_ = text != nullptr ? text : "";
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        if (dimmed_) context->setGlobalAlpha(0.35f);
        VSTGUI::CRect body = getViewSize();
        const double d = std::min(body.getWidth(), body.getHeight());
        const VSTGUI::CPoint center(body.left + body.getWidth() / 2.0,
                                    body.top + body.getHeight() / 2.0);
        VSTGUI::CRect dial(center.x - d / 2.0, center.y - d / 2.0, center.x + d / 2.0,
                           center.y + d / 2.0);
        context->setFillColor(hasTint_ ? tint_ : T.miniKnobBody);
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

        const double range = (double)(getMax() - getMin());
        const double t = range > 0.0 ? ((double)value - getMin()) / range : 0.0;
        {
            VSTGUI::CDrawContext::Transform rotation(
                *context, VSTGUI::CGraphicsTransform().rotate(-140.0 + 280.0 * t, center));
            VSTGUI::CRect pointer(center.x - 0.6, dial.top + 1.0 + 1.6, center.x + 0.6,
                                  dial.top + 1.0 + 1.6 + 4.0);
            FillRound(context, pointer, 1.0, T.miniKnobDial);
        }
        if (dimmed_) context->setGlobalAlpha(1.0f);
        setDirty(false);
    }

    // See Knob::setDefaultValue — the mini knobs carry the same double-click
    // reset on the mac (OxoMiniKnob's own `onDoubleTap`).
    void setDefaultValue(int defaultValue) { defaultValue_ = defaultValue; }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        if (tooltips_ != nullptr) tooltips_->dismiss();
        if (!(buttons & VSTGUI::kLButton) || dimmed_) return VSTGUI::kMouseEventNotHandled;
        if (buttons.isDoubleClick() && defaultValue_.has_value()) {
            dragStartY_ = where.y;
            dragStartValue_ = *defaultValue_;
            if (auto *ml = dynamic_cast<IMultiPadControlListener *>(getListener());
                ml != nullptr && ml->controlDoubleClickReset(this, *defaultValue_)) {
                return VSTGUI::kMouseEventHandled;
            }
            if ((int)std::lround(value) != *defaultValue_) {
                value = (float)*defaultValue_;
                invalid();
                valueChanged();
            }
            return VSTGUI::kMouseEventHandled;
        }
        dragStartY_ = where.y;
        dragStartValue_ = (int)std::lround(value);
        dragging_ = true;
        beginEdit();
        readoutNow(this);
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseEntered(VSTGUI::CPoint &where, const VSTGUI::CButtonState &) override {
        if (!dimmed_) hoverBegan(this);
        if (tooltips_ != nullptr) {
            tooltips_->hover(TipKey(), helpTip_, TooltipView::fromMouseEnter(this, where), /*optional*/ true);
        }
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseExited(VSTGUI::CPoint &, const VSTGUI::CButtonState &) override {
        hoverEnded();
        if (tooltips_ != nullptr) tooltips_->leave(TipKey());
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton)) {
            if (tooltips_ != nullptr) tooltips_->move(TipKey(), where);
            return VSTGUI::kMouseEventNotHandled;
        }
        if (dimmed_) return VSTGUI::kMouseEventNotHandled;
        const double steps = (double)(getMax() - getMin());
        // SHIFT = 8x finer (mac `oxoShiftPrecisionDragFactor`): the SAMPLE
        // DELAY knob's 2001 positions need it.
        const double precision = (buttons & VSTGUI::kShift) ? 8.0 : 1.0;
        const double travel = (dragStartY_ - where.y) / (240.0 * precision);
        const int next = (int)std::clamp((double)dragStartValue_ + std::round(travel * steps),
                                         (double)getMin(), (double)getMax());
        if (next == (int)std::lround(value)) return VSTGUI::kMouseEventHandled;
        value = (float)next;
        invalid();
        valueChanged();
        return VSTGUI::kMouseEventHandled;
    }

    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (tooltips_ != nullptr) tooltips_->dismiss();
        if (dimmed_ || event.deltaY == 0.0) return;
        if (auto *ml = dynamic_cast<IMultiPadControlListener *>(getListener())) {
            const int span = (int)std::lround(getMax() - getMin());
            const int steps = WheelSteps(WheelNotches(event), span,
                                         event.modifiers.has(VSTGUI::ModifierKey::Shift), wheelRemainder_);
            event.consumed = true;
            if (steps == 0) return;
            if (ml->controlWheelNudge(this, steps)) return;
            const int current = (int)std::lround(value);
            const int next = (int)std::clamp((double)(current + steps), (double)getMin(), (double)getMax());
            if (next != current) { value = (float)next; invalid(); valueChanged(); }
            return;
        }
        ApplyWheelToValue(this, event, wheelRemainder_);
    }
    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &, const VSTGUI::CButtonState &) override {
        if (dragging_) { dragging_ = false; endEdit(); }
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseCancel() override {
        if (dragging_) { dragging_ = false; endEdit(); }
        return VSTGUI::kMouseEventHandled;
    }

    CLASS_METHODS(MiniKnob, VSTGUI::CControl)

private:
    std::string TipKey() const { return "mini/" + std::to_string((std::uintptr_t)this); }

    TooltipView *tooltips_ = nullptr;
    std::string helpTip_;
    bool dimmed_ = false;
    bool hasTint_ = false;
    bool dragging_ = false;
    VSTGUI::CColor tint_;
    double dragStartY_ = 0.0;
    int dragStartValue_ = 0;
    double wheelRemainder_ = 0.0;
    std::optional<int> defaultValue_;
};

// Bare LED meter (mac OxoRecGroup.meterBar): 7 segments, no well, no scale,
// green x4 / amber / red x2 from the theme, unlit = `meter_off`, the whole
// row at 0.45 while INPUT is off. VU-style +4 dB display calibration; the top
// LED reached in the last half second stays lit on its own (peak hold).
class RecMeter : public VSTGUI::CView {
public:
    static constexpr int kBarCount = 7;

    RecMeter(const VSTGUI::CRect &size, double barWidth, double barStride)
        : VSTGUI::CView(size), barWidth_(barWidth), barStride_(barStride) {
        setMouseEnabled(false);
    }

    void setLevel(double db, double peakDb, bool enabled) {
        if (std::abs(db - db_) < 0.05 && std::abs(peakDb - peakDb_) < 0.05 && enabled == enabled_) return;
        db_ = db;
        peakDb_ = peakDb;
        enabled_ = enabled;
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        const VSTGUI::CRect r = getViewSize();
        static const double kThresholds[kBarCount] = {-15, -8, -5, -3, 0, 3, 5};
        const VSTGUI::CColor barColors[kBarCount] = {T.meterLow, T.meterLow, T.meterLow, T.meterLow,
                                                     T.meterMid, T.meterHigh, T.meterHigh};
        const double displayDb = db_ + kCalibrationDb;
        const double peakDb = peakDb_ + kCalibrationDb;
        int peakIndex = -1;
        for (int i = 0; i < kBarCount; ++i) {
            if (peakDb >= kThresholds[i]) peakIndex = i;
        }
        if (!enabled_) context->setGlobalAlpha(0.45f);
        for (int i = 0; i < kBarCount; ++i) {
            const VSTGUI::CRect bar(r.left + barStride_ * i, r.top, r.left + barStride_ * i + barWidth_,
                                    r.bottom);
            const bool on = enabled_ && (displayDb >= kThresholds[i] || peakIndex == i);
            FillRound(context, bar, 1.0, on ? barColors[i] : T.meterOff);
        }
        if (!enabled_) context->setGlobalAlpha(1.0f);
        setDirty(false);
    }

    CLASS_METHODS(RecMeter, VSTGUI::CView)

private:
    // Displayed 0 sits this far BELOW digital full scale (mac
    // `meterCalibrationDb`): riding peaks to 0 leaves real headroom.
    static constexpr double kCalibrationDb = 4.0;
    double barWidth_;
    double barStride_;
    double db_ = -96.0;
    double peakDb_ = -96.0;
    bool enabled_ = false;
};

// INPUT OFF / INPUT ON / INPUT SYNC cycler under the meter (mac
// `RecInputMode.label`; RESAMPLE = 2 is Sample's, kept for old presets): state
// dot + label, 1.6 radius hairline border that turns red-brown while input is
// live.
class InputToggle : public VSTGUI::CControl {
public:
    InputToggle(const VSTGUI::CRect &size, VSTGUI::IControlListener *listener, std::int32_t tag)
        : VSTGUI::CControl(size, listener, tag) {}

    void setMode(int mode) {
        if (mode_ == mode) return;
        mode_ = mode;
        invalid();
    }

    void draw(VSTGUI::CDrawContext *context) override {
        BeginSmoothDraw(context);
        const VSTGUI::CRect r = getViewSize();
        const bool on = mode_ != 0;
        // Held: the body lifts to the panel step colour with a beige hairline,
        // the closest thing this cycler has to an active look.
        if (pressed_) {
            FillRound(context, r, 1.6, T.chipBg);
            StrokeRound(context, r, 1.6, Fade(kBeige, 0.8));
        } else {
            StrokeRound(context, r, 1.6, on ? T.inputChipOn : T.inputChipBorder);
        }
        const char *label = mode_ == 1 ? "INPUT ON"
                          : mode_ == 2 ? "RESAMPLE"
                          : mode_ == 3 ? "INPUT SYNC"
                          : mode_ == 5 ? "INPUT CHROME"
                                       : "INPUT OFF";
        context->setFont(SystemSemibold(8.6));
        const double textW = context->getStringWidth(label) + 0.7 * (double)std::strlen(label);
        const double groupLeft = r.left + (r.getWidth() - (7.0 + 6.0 + textW)) / 2.0;
        const double midY = r.top + r.getHeight() / 2.0;
        context->setFillColor(on ? T.inputChipOn : T.inputChipDot);
        context->drawEllipse(VSTGUI::CRect(groupLeft, midY - 3.5, groupLeft + 7.0, midY + 3.5),
                             VSTGUI::kDrawFilled);
        const VSTGUI::CRect textRect(groupLeft + 13.0, r.top, groupLeft + 13.0 + textW, r.bottom);
        DrawChipText(context, label, textRect, SystemSemibold(8.6), on ? T.inputChipTextOn : T.inputChipTextOff, 0.7);
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where,
                                          const VSTGUI::CButtonState &buttons) override {
        (void)where;
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        SetPressedState(this, pressed_, true);
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where,
                                           const VSTGUI::CButtonState &buttons) override {
        if (!(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        SetPressedState(this, pressed_, getViewSize().pointInside(where));
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where,
                                        const VSTGUI::CButtonState &buttons) override {
        (void)buttons;
        const bool fires = pressed_ && getViewSize().pointInside(where);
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

    CLASS_METHODS(InputToggle, VSTGUI::CControl)

private:
    int mode_ = 0;
    bool pressed_ = false;
};

#if defined(__linux__)
// Modal veil shown over the canvas while an external OS file/folder dialog
// (zenity / kdialog) is open: blocks panel input so clicks cannot trigger
// hidden edits, and tells the user how to bring the dialog back or cancel it.
class LinuxDialogVeil : public VSTGUI::CView {
public:
    explicit LinuxDialogVeil(const VSTGUI::CRect &size) : VSTGUI::CView(size) {
        setVisible(false);
        setMouseEnabled(false);
    }

    void setActive(bool active) {
        if (active_ == active) return;
        active_ = active;
        setVisible(active);
        setMouseEnabled(active);
        invalid();
    }

    bool isActive() const { return active_; }

    void draw(VSTGUI::CDrawContext *context) override {
        if (!active_) return;
        BeginSmoothDraw(context);
        const VSTGUI::CRect r = getViewSize();
        context->setFillColor(VSTGUI::CColor(0, 0, 0, 140));
        context->drawRect(r, VSTGUI::kDrawFilled);
        const double w = 360.0;
        const double h = 84.0;
        const VSTGUI::CRect card(r.left + (r.getWidth() - w) * 0.5, r.top + (r.getHeight() - h) * 0.5,
                                 r.left + (r.getWidth() + w) * 0.5, r.top + (r.getHeight() + h) * 0.5);
        FillRound(context, card, 8.0, T.dialogBg);
        StrokeRound(context, card, 8.0, T.dialogBorder, 1.0);
        context->setFont(SystemBold(14.0));
        context->setFontColor(T.dialogText);
        context->drawString("A dialog is open", VSTGUI::CRect(card.left, card.top + 16.0, card.right, card.top + 40.0),
                            VSTGUI::kCenterText, true);
        context->setFont(SystemNormal(11.5));
        context->setFontColor(T.dialogMutedText);
        context->drawString("Alt+Tab to show it, Esc to close it",
                            VSTGUI::CRect(card.left, card.top + 44.0, card.right, card.top + 66.0),
                            VSTGUI::kCenterText, true);
        setDirty(false);
    }

    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &, const VSTGUI::CButtonState &) override {
        if (VSTGUI::CFrame *f = getFrame()) f->setFocusView(this);
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &, const VSTGUI::CButtonState &) override {
        return VSTGUI::kMouseEventHandled;
    }
    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &, const VSTGUI::CButtonState &) override {
        return VSTGUI::kMouseEventHandled;
    }
    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override { event.consumed = true; }

private:
    bool active_ = false;
};
#endif

} // namespace winui
} // namespace vst3
} // namespace oxo
