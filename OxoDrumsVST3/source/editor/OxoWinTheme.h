#pragma once

// OxoWinTheme.h — the UI colour theme of the Windows editor: the C++ twin of
// Shared/OxoKnobTheme.swift (model + JSON codec + library) with the same key
// set, so ONE theme file from the web editor paints both platforms alike.
//
//   - `Theme`: 10 (body, dial) slots + one slot per big knob, one RGBA per
//     panel element (`ThemeColor`, `kThemeColorSpecs` = key + default), the
//     numeric keys, an optional background image (PNG/JPEG bytes).
//   - `ParseTheme` is LENIENT like the mac: unknown keys ignored, missing or
//     invalid values fall back per key; only non-JSON / non-object input fails.
//   - `ThemeLibrary`: factory `<nn>.<Name>.json` next to the other bundle
//     resources (flat, like the mac bundle root), user `<name>.json` under
//     `<storage root>/Themes`, `theme.json` under `PresetStorage`.
//
// Painting is `winui::T` (OxoWinUi.h): `ApplyTheme` copies a Theme into that
// mutable palette, and the PANEL widgets read the palette at draw time. The
// dialogs keep the fixed `k*` constants, like the mac's modals.

#include "EngineCore/SamplePresetCodec.hpp"
#include "OxoWinStorage.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace oxo {
namespace vst3 {
namespace wintheme {

// GENERATED from Shared/OxoKnobTheme.swift (tools/gen_win_theme.py; rerun it
// when a key is added there and paste the output over this block, up to
// kThemeDefaultDial). Keep the ORDER: it is the JSON export order and the
// palette index.
enum class ThemeColor : int {
    bg,
    panelBg,
    panelBorder,
    topbarBg,
    topbarLogo,
    topbarPlay,
    topbarText,
    topbarTextAccent,
    topbarButtonBg,
    topbarButtonBorder,
    topbarButtonText,
    groupLabel,
    knobRing,
    knobOuterRing,
    knobTicks,
    knobLabel,
    knobModulation,
    miniKnobBody,
    miniKnobBorder,
    miniKnobDial,
    miniKnobLabel,
    chipBg,
    chipBorder,
    chipText,
    inputChipBorder,
    inputChipDot,
    inputChipOn,
    inputChipTextOn,
    inputChipTextOff,
    buttonBg,
    buttonText,
    buttonPressedBg,
    buttonPressedText,
    buttonLitBg,
    buttonLitText,
    muteActive,
    soloActive,
    recDot,
    meterOff,
    meterLow,
    meterMid,
    meterHigh,
    segBg,
    segBorder,
    segText,
    waveBg,
    waveBgSelected,
    waveFg,
    waveFgSelected,
    waveCenterLine,
    waveTrim,
    wavePlayPoints,
    waveVoicePlayhead,
    waveInfoLabel,
    waveInfoValue,
    waveSampleName,
    sliderTrack,
    sliderTrackLine,
    sliderTrackBorder,
    sliderHandle,
    sliderHandleBorder,
    sliderLed,
    sliderRuler,
    accent,
    accentText,
    browserBg,
    browserText,
    browserLine,
    seqBg,
    seqGrid,
    seqStepActive,
    seqLaneEvent,
    seqLastStep,
    seqSelection,
    seqLabels,
    seqPlayheadBg,
    seqRowSelectedBg,
    seqRowSelectedFg,
    seqButtonBg,
    seqButtonText,
    padBg,
    padBorder,
    padLabel,
    padSelectedBg,
    padSelectedLabel,
    padActivity,
    padActivityIdle,
    Count
};
struct ThemeColorSpec { const char *key; std::uint32_t defaultRGBA; };
inline constexpr ThemeColorSpec kThemeColorSpecs[] = {
    {"bg", 0x101113FF},
    {"panel_bg", 0x141518FF},
    {"panel_border", 0x8A8F981F},
    {"topbar_bg", 0x00000000},
    {"topbar_logo", 0x8B846899},
    {"topbar_play", 0xCFC19EFF},
    {"topbar_text", 0x6B6B70FF},
    {"topbar_text_accent", 0x607594FF},
    {"topbar_button_bg", 0x1C1C20FF},
    {"topbar_button_border", 0x232323FF},
    {"topbar_button_text", 0x6B6B70FF},
    {"group_label", 0x8A8F9880},
    {"knob_ring", 0x101012FF},
    {"knob_outer_ring", 0x8A8F981A},
    {"knob_ticks", 0x7F848B4D},
    {"knob_label", 0x6E7480FF},
    {"knob_modulation", 0xE0A15EFF},
    {"mini_knob_body", 0x121418FF},
    {"mini_knob_border", 0x4A555DFF},
    {"mini_knob_dial", 0x8AC8D4FF},
    {"mini_knob_label", 0x8A8F98B8},
    {"chip_bg", 0x16181CFF},
    {"chip_border", 0x6E748061},
    {"chip_text", 0x6E7480FF},
    {"input_chip_border", 0x2C313CFF},
    {"input_chip_dot", 0x4A4F58FF},
    {"input_chip_on", 0x4A2B2BFF},
    {"input_chip_text_on", 0x9A9EA5FF},
    {"input_chip_text_off", 0x6E7480FF},
    {"button_bg", 0x1D1F27FF},
    {"button_text", 0x7F8592FF},
    {"button_pressed_bg", 0xBCB6A3FF},
    {"button_pressed_text", 0x101012FF},
    {"button_lit_bg", 0x632926FF},
    {"button_lit_text", 0xF2DEDEFF},
    {"mute_active", 0xCB585BFF},
    {"solo_active", 0xE0D152FF},
    {"rec_dot", 0xB8433DFF},
    {"meter_off", 0x23262BFF},
    {"meter_low", 0x48A35AFF},
    {"meter_mid", 0xD9A441FF},
    {"meter_high", 0xCF4C47FF},
    {"seg_bg", 0x160F10FF},
    {"seg_border", 0x191314FF},
    {"seg_text", 0xFF4A4399},
    {"wave_bg", 0x090B0DFF},
    {"wave_bg_selected", 0x0F1214FF},
    {"wave_fg", 0xFFFFFF21},
    {"wave_fg_selected", 0xFFFFFF56},
    {"wave_center_line", 0x6F768157},
    {"wave_trim", 0xEBEEF3EB},
    {"wave_play_points", 0xA878E8FF},
    {"wave_voice_playhead", 0x969CA647},
    {"wave_info_label", 0x8A929E73},
    {"wave_info_value", 0xB4BCC899},
    {"wave_sample_name", 0x8A929E73},
    {"slider_track", 0x060709FF},
    {"slider_track_line", 0x0F1418FF},
    {"slider_track_border", 0x8A8F981A},
    {"slider_handle", 0x11161AFF},
    {"slider_handle_border", 0x212D3BFF},
    {"slider_led", 0x8DCFD8FF},
    {"slider_ruler", 0x8BCFD7FF},
    {"accent", 0xC4C0B4FF},
    {"accent_text", 0x141517FF},
    {"browser_bg", 0x1B1C1FFF},
    {"browser_text", 0xA9A9ACFF},
    {"browser_line", 0xFFFFFF0F},
    {"seq_bg", 0x1B1C1FFF},
    {"seq_grid", 0x000000FF},
    {"seq_step_active", 0x000000FF},
    {"seq_lane_event", 0x6F86A8FF},
    {"seq_last_step", 0xE8412AFF},
    {"seq_selection", 0xE8B04AFF},
    {"seq_labels", 0xD6D6D8FF},
    {"seq_playhead_bg", 0x3A3B3EFF},
    {"seq_row_selected_bg", 0x2A2B2EFF},
    {"seq_row_selected_fg", 0xD6D6D8FF},
    {"seq_button_bg", 0x26272AFF},
    {"seq_button_text", 0xB4B4B8FF},
    {"pad_bg", 0x1E1F22FF},
    {"pad_border", 0x2E2F33FF},
    {"pad_label", 0xC2C2C4FF},
    {"pad_selected_bg", 0x34363BFF},
    {"pad_selected_label", 0xECECEEFF},
    {"pad_activity", 0x8DCFD8FF},
    {"pad_activity_idle", 0x37393EFF},
};
static_assert(sizeof(kThemeColorSpecs) / sizeof(kThemeColorSpecs[0]) == (std::size_t)ThemeColor::Count);

enum class ThemedKnob : int {
    input,
    monitor,
    start,
    end,
    loop,
    octave,
    coarse,
    fine,
    speed,
    depth,
    hpf,
    gain,
    lpf,
    res,
    env,
    attack,
    decay,
    sustain,
    release,
    spread,
    pan,
    level,
    Count
};
struct ThemedKnobSpec { const char *key; int defaultSlot; };
inline constexpr ThemedKnobSpec kThemedKnobSpecs[] = {
    {"knob_input", 1},
    {"knob_monitor", 2},
    {"knob_start", 3},
    {"knob_end", 3},
    {"knob_loop", 3},
    {"knob_octave", 4},
    {"knob_coarse", 4},
    {"knob_fine", 4},
    {"knob_speed", 5},
    {"knob_depth", 5},
    {"knob_hpf", 6},
    {"knob_gain", 6},
    {"knob_lpf", 6},
    {"knob_res", 6},
    {"knob_env", 6},
    {"knob_attack", 5},
    {"knob_decay", 5},
    {"knob_sustain", 5},
    {"knob_release", 5},
    {"knob_spread", 2},
    {"knob_pan", 2},
    {"knob_level", 2},
};
static_assert(sizeof(kThemedKnobSpecs) / sizeof(kThemedKnobSpecs[0]) == (std::size_t)ThemedKnob::Count);

inline constexpr std::uint32_t kThemeDefaultBodies[10] = {0xE0A15E, 0xBCB6A3, 0x8C79A7, 0x6E7179, 0x64A5B6, 0x429984, 0x8DCFD8, 0xC96B6B, 0xD4C26A, 0xE8E6DF};
inline constexpr std::uint32_t kThemeDefaultDial = 0x141517;

inline constexpr int kSlotCount = 10;
inline constexpr int kFormatVersion = 1;

// Non-colour keys, in design points (see OxoThemeNumber). Corner radii: 0 =
// square, up to half the control's height (a pill).
inline constexpr const char *kButtonRadiusKey = "button_radius"; // wave-row buttons + Rec
inline constexpr double kButtonRadiusDefault = 2.0;  // OxoL.Wave.buttonCornerRadius
inline constexpr double kButtonRadiusMax = 13.0;     // OxoL.Wave.buttonHeight / 2
inline constexpr const char *kTopbarButtonRadiusKey = "topbar_button_radius";
inline constexpr double kTopbarButtonRadiusDefault = 2.0; // OxoTheme.topBarCornerRadius
inline constexpr double kTopbarButtonRadiusMax = 14.0;    // OxoL.TopBar.undo.h / 2
// OXO DRUMS: the sequencer's chips (patterns, pages, lane dropdown...).
inline constexpr const char *kSeqButtonRadiusKey = "seq_button_radius";
inline constexpr double kSeqButtonRadiusDefault = 3.0;
inline constexpr double kSeqButtonRadiusMax = 10.0;      // DrumsL.Sequencer.rowChipHeight / 2
inline constexpr const char *kBackgroundImageAlphaKey = "background_image_alpha"; // opacity of background_image, 0...1
inline constexpr double kImageAlphaDefault = 1.0;

// ---- Audio editor palette (Shared/AudioEditorCore.swift `AudioEditorThemeColor`)
//
// The theme's ONE nested object, `audio_editor`: every colour the full-size
// audio editor paints with, the SAME 20 keys for every plugin embedding the
// editor. Hand-transcribed (the generator covers the flat keys only); order =
// export order = palette index.
inline constexpr const char *kAudioEditorKey = "audio_editor";
enum class AudioEditorColor : int {
    topbarBg,
    topbarButtonBg,
    topbarButtonBorder,
    topbarButtonText,
    topbarActionBg,
    topbarActionBorder,
    topbarActionText,
    accentBg,
    accentFg,
    rulerBg,
    rulerText,
    waveBg,
    waveFg,
    waveGrid,
    waveSelection,
    waveCursor,
    wavePlayhead,
    infoText,
    dialogBg,
    dialogText,
    Count
};
inline constexpr std::size_t kAudioEditorColorCount = (std::size_t)AudioEditorColor::Count;
struct AudioEditorColorSpec {
    const char *key;
    std::uint32_t defaultRGBA; // 0xRRGGBBAA
};
inline constexpr AudioEditorColorSpec kAudioEditorColorSpecs[kAudioEditorColorCount] = {
    {"topbar_bg", 0x101113FF},
    {"topbar_button_bg", 0x101113FF},
    {"topbar_button_border", 0x232323FF},
    {"topbar_button_text", 0x6B6B70FF},
    {"topbar_action_bg", 0x1D1F27FF},
    {"topbar_action_border", 0x00000000},
    {"topbar_action_text", 0x7F8592FF},
    {"accent_bg", 0x6B6B70FF},
    {"accent_fg", 0x101113FF},
    {"ruler_bg", 0x1D1F27FF},
    {"ruler_text", 0x8A929EFF},
    {"wave_bg", 0x090B0DFF},
    {"wave_fg", 0xFFFFFFFF},
    {"wave_grid", 0xFFFFFF12},
    {"wave_selection", 0x5C84C04D},
    {"wave_cursor", 0xE0504AFF},
    {"wave_playhead", 0x969CA647},
    {"info_text", 0x8A929EB3},
    {"dialog_bg", 0x101113FF},
    {"dialog_text", 0x6B6B70FF},
};
using AudioEditorColors = std::array<std::uint32_t, kAudioEditorColorCount>;
inline AudioEditorColors DefaultAudioEditorColors() {
    AudioEditorColors colors{};
    for (std::size_t i = 0; i < kAudioEditorColorCount; ++i) colors[i] = kAudioEditorColorSpecs[i].defaultRGBA;
    return colors;
}

// ---- EQ palette (Shared/EqCore.swift `EqThemeColor`)
//
// The theme's second nested object, `eq`: every colour the full-canvas EQ
// dialog paints with, the SAME 27 keys for every plugin embedding the EQ.
// Hand-transcribed; order = export order = palette index.
inline constexpr const char *kEqKey = "eq";
enum class EqColor : int {
    topbarBg,
    topbarButtonBg,
    topbarButtonBorder,
    topbarButtonText,
    accentBg,
    accentFg,
    graphBg,
    graphGrid,
    graphText,
    zeroLine,
    curve,
    curveFill,
    bandCurve,
    node,
    nodeOff,
    nodeActive,
    infoText,
    analyzerIn,
    analyzerOut,
    bandBg,
    bandTitle,
    knobBody,
    knobDial,
    knobRing,
    knobLabel,
    lfoKnobBody,
    lfoKnobDial,
    Count
};
inline constexpr std::size_t kEqColorCount = (std::size_t)EqColor::Count;
struct EqColorSpec {
    const char *key;
    std::uint32_t defaultRGBA; // 0xRRGGBBAA
};
inline constexpr EqColorSpec kEqColorSpecs[kEqColorCount] = {
    {"topbar_bg", 0x101113FF},
    {"topbar_button_bg", 0x101113FF},
    {"topbar_button_border", 0x232323FF},
    {"topbar_button_text", 0x6B6B70FF},
    {"accent_bg", 0x6B6B70FF},
    {"accent_fg", 0x101113FF},
    {"graph_bg", 0x090B0DFF},
    {"graph_grid", 0xFFFFFF12},
    {"graph_text", 0x8A929EFF},
    {"zero_line", 0xE0504A80},
    {"curve", 0xFFFFFFFF},
    {"curve_fill", 0xFFFFFF1A},
    {"band_curve", 0x5C84C099},
    {"node", 0xFFFFFFFF},
    {"node_off", 0x6B6B70FF},
    {"node_active", 0xE0504AFF},
    {"info_text", 0x8A929EB3},
    {"analyzer_in", 0xE0A15E66},
    {"analyzer_out", 0x5C84C080},
    {"band_bg", 0x1D1F27FF},
    {"band_title", 0x8A929EFF},
    {"knob_body", 0x6E7179FF},
    {"knob_dial", 0x141517FF},
    {"knob_ring", 0x000000FF},
    {"knob_label", 0x8A929EFF},
    {"lfo_knob_body", 0x5C84C0FF},
    {"lfo_knob_dial", 0x141517FF},
};
using EqColors = std::array<std::uint32_t, kEqColorCount>;
inline EqColors DefaultEqColors() {
    EqColors colors{};
    for (std::size_t i = 0; i < kEqColorCount; ++i) colors[i] = kEqColorSpecs[i].defaultRGBA;
    return colors;
}

// The optional background image: file bytes + MIME (`data:<mime>;base64,...`).
struct ThemeImage {
    std::vector<std::uint8_t> data;
    std::string mimeType;
    bool operator==(const ThemeImage &other) const {
        return mimeType == other.mimeType && data == other.data;
    }
};

struct Theme {
    std::string name;      // empty = none
    std::string id;        // library file stem; empty = loaded / custom
    bool isUserTheme = false;
    std::optional<ThemeImage> backgroundImage;
    double backgroundImageAlpha = kImageAlphaDefault;   // not applied on Windows yet
    std::array<std::uint32_t, kSlotCount> bodies{};   // 0xRRGGBB
    std::array<std::uint32_t, kSlotCount> dials{};
    std::array<int, (std::size_t)ThemedKnob::Count> slots{};   // 1...10
    std::array<std::uint32_t, (std::size_t)ThemeColor::Count> colors{}; // 0xRRGGBBAA
    AudioEditorColors audioEditor = DefaultAudioEditorColors();         // 0xRRGGBBAA
    EqColors eq = DefaultEqColors();                                    // 0xRRGGBBAA
    double buttonRadius = kButtonRadiusDefault;
    double topbarButtonRadius = kTopbarButtonRadiusDefault;
    double seqButtonRadius = kSeqButtonRadiusDefault;

    std::uint32_t rgba(ThemeColor element) const { return colors[(std::size_t)element]; }
    int slotIndex(ThemedKnob knob) const {
        return std::clamp(slots[(std::size_t)knob], 1, kSlotCount) - 1;
    }
    std::uint32_t body(ThemedKnob knob) const { return bodies[(std::size_t)slotIndex(knob)]; }
    std::uint32_t dial(ThemedKnob knob) const { return dials[(std::size_t)slotIndex(knob)]; }

    // Colour equality only (the preset <-> Custom match), like `paintsLike`.
    bool paintsLike(const Theme &other) const {
        return bodies == other.bodies && dials == other.dials && slots == other.slots &&
               colors == other.colors && audioEditor == other.audioEditor && eq == other.eq &&
               buttonRadius == other.buttonRadius &&
               topbarButtonRadius == other.topbarButtonRadius &&
               seqButtonRadius == other.seqButtonRadius &&
               backgroundImage == other.backgroundImage &&
               backgroundImageAlpha == other.backgroundImageAlpha;
    }
};

// The hard-coded copy of the Default preset: the floor when no theme file is
// readable, and the per-key fallback of the lenient parser.
inline Theme BuiltinDefault() {
    Theme theme;
    theme.name = "Default";
    for (int i = 0; i < kSlotCount; ++i) {
        theme.bodies[(std::size_t)i] = kThemeDefaultBodies[i];
        theme.dials[(std::size_t)i] = kThemeDefaultDial;
    }
    for (std::size_t i = 0; i < (std::size_t)ThemedKnob::Count; ++i) theme.slots[i] = kThemedKnobSpecs[i].defaultSlot;
    for (std::size_t i = 0; i < (std::size_t)ThemeColor::Count; ++i) theme.colors[i] = kThemeColorSpecs[i].defaultRGBA;
    return theme;
}

// RGB channels scaled by `factor` (< 1 darker, > 1 lighter, clamped), alpha kept.
inline std::uint32_t Shaded(std::uint32_t rgba, double factor) {
    const auto channel = [&](int shift) -> std::uint32_t {
        const double value = (double)((rgba >> shift) & 0xFF) * factor;
        return (std::uint32_t)std::clamp((int)std::lround(value), 0, 255) << shift;
    };
    return channel(24) | channel(16) | channel(8) | (rgba & 0xFF);
}
// `fg` (RRGGBBAA) alpha-blended over `bg`; the result is opaque (mac
// `OxoKnobTheme.composite`).
inline std::uint32_t Composite(std::uint32_t fg, std::uint32_t bg) {
    const double a = (double)(fg & 0xFF) / 255.0;
    const auto channel = [&](int shift) -> std::uint32_t {
        const double f = (double)((fg >> shift) & 0xFF), b = (double)((bg >> shift) & 0xFF);
        return ((std::uint32_t)std::lround(a * f + (1.0 - a) * b) & 0xFF) << shift;
    };
    return channel(24) | channel(16) | channel(8) | 0xFF;
}
// Black on a light colour, white on a dark one (alpha ignored).
inline std::uint32_t ContrastRGBA(std::uint32_t rgba) {
    const double r = (rgba >> 24) & 0xFF, g = (rgba >> 16) & 0xFF, b = (rgba >> 8) & 0xFF;
    const double luma = (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255.0;
    return luma > 0.5 ? 0x000000FF : 0xFFFFFFFF;
}

// ---- JSON --------------------------------------------------------------------

namespace detail {

inline std::optional<std::uint32_t> RGBFrom(const nlohmann::json &value) {
    if (!value.is_string()) return std::nullopt;
    std::string text = value.get<std::string>();
    text.erase(std::remove_if(text.begin(), text.end(), [](unsigned char c) { return std::isspace(c); }), text.end());
    if (text.size() != 7 || text[0] != '#') return std::nullopt;
    char *end = nullptr;
    const unsigned long parsed = std::strtoul(text.c_str() + 1, &end, 16);
    if (end == nullptr || *end != '\0') return std::nullopt;
    return (std::uint32_t)parsed;
}

// `#rrggbb` (opaque) or `#rrggbbaa`, packed 0xRRGGBBAA.
inline std::optional<std::uint32_t> RGBAFrom(const nlohmann::json &value) {
    if (!value.is_string()) return std::nullopt;
    std::string text = value.get<std::string>();
    text.erase(std::remove_if(text.begin(), text.end(), [](unsigned char c) { return std::isspace(c); }), text.end());
    if ((text.size() != 7 && text.size() != 9) || text[0] != '#') return std::nullopt;
    char *end = nullptr;
    const unsigned long parsed = std::strtoul(text.c_str() + 1, &end, 16);
    if (end == nullptr || *end != '\0') return std::nullopt;
    return text.size() == 7 ? ((std::uint32_t)parsed << 8) | 0xFF : (std::uint32_t)parsed;
}

inline std::optional<int> SlotFrom(const nlohmann::json &value) {
    if (!value.is_number()) return std::nullopt;
    const double number = value.get<double>();
    if (number != std::floor(number)) return std::nullopt;
    const int slot = (int)number;
    return (slot >= 1 && slot <= kSlotCount) ? std::optional<int>(slot) : std::nullopt;
}

inline std::string HexRGB(std::uint32_t rgb) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "#%06x", rgb & 0xFFFFFF);
    return buffer;
}
// Short form when opaque, so a theme without transparency stays `#rrggbb`.
inline std::string HexRGBA(std::uint32_t rgba) {
    char buffer[16];
    if ((rgba & 0xFF) == 0xFF) std::snprintf(buffer, sizeof(buffer), "#%06x", rgba >> 8);
    else std::snprintf(buffer, sizeof(buffer), "#%08x", rgba);
    return buffer;
}

inline std::optional<ThemeImage> ImageFromDataURL(const std::string &text) {
    if (text.rfind("data:", 0) != 0) return std::nullopt;
    const std::size_t comma = text.find(',');
    if (comma == std::string::npos) return std::nullopt;
    const std::string header = text.substr(5, comma - 5);
    const std::string suffix = ";base64";
    if (header.size() <= suffix.size() || header.compare(header.size() - suffix.size(), suffix.size(), suffix) != 0) return std::nullopt;
    const std::string mime = header.substr(0, header.size() - suffix.size());
    if (mime != "image/png" && mime != "image/jpeg") return std::nullopt;
    auto bytes = oxo::sampler::detail::Base64Decode(text.substr(comma + 1));
    if (!bytes || bytes->empty()) return std::nullopt;
    ThemeImage image;
    image.data = std::move(*bytes);
    image.mimeType = mime;
    return image;
}

} // namespace detail

struct ParseResult {
    Theme theme;
    // Theme keys present with a valid value; 0 = not a theme at all.
    int recognizedKeyCount = 0;
};

// `{ "theme": { ... } }` or the bare object. Returns nullopt only for input
// that is not a JSON object.
inline std::optional<ParseResult> ParseTheme(const std::string &text, const Theme &fallback) {
    nlohmann::json root = nlohmann::json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object()) return std::nullopt;
    const nlohmann::json &object = (root.contains("theme") && root["theme"].is_object()) ? root["theme"] : root;
    ParseResult result;
    Theme &theme = result.theme;
    theme = fallback;
    theme.name = (object.contains("name") && object["name"].is_string()) ? object["name"].get<std::string>() : std::string();
    theme.id = (object.contains("library_id") && object["library_id"].is_string()) ? object["library_id"].get<std::string>() : std::string();
    theme.isUserTheme = false;
    int &recognized = result.recognizedKeyCount;
    for (int slot = 1; slot <= kSlotCount; ++slot) {
        const std::string bodyKey = "color" + std::to_string(slot), dialKey = "dial" + std::to_string(slot);
        if (object.contains(bodyKey)) if (auto rgb = detail::RGBFrom(object[bodyKey])) { theme.bodies[(std::size_t)slot - 1] = *rgb; ++recognized; }
        if (object.contains(dialKey)) if (auto rgb = detail::RGBFrom(object[dialKey])) { theme.dials[(std::size_t)slot - 1] = *rgb; ++recognized; }
    }
    for (std::size_t i = 0; i < (std::size_t)ThemedKnob::Count; ++i) {
        const char *key = kThemedKnobSpecs[i].key;
        if (object.contains(key)) if (auto slot = detail::SlotFrom(object[key])) { theme.slots[i] = *slot; ++recognized; }
    }
    for (std::size_t i = 0; i < (std::size_t)ThemeColor::Count; ++i) {
        const char *key = kThemeColorSpecs[i].key;
        if (object.contains(key)) if (auto rgba = detail::RGBAFrom(object[key])) { theme.colors[i] = *rgba; ++recognized; }
    }
    // The nested `audio_editor` object: lenient per key like the flat ones (a
    // missing / bad key keeps the fallback's colour).
    if (object.contains(kAudioEditorKey) && object[kAudioEditorKey].is_object()) {
        const nlohmann::json &editor = object[kAudioEditorKey];
        for (std::size_t i = 0; i < kAudioEditorColorCount; ++i) {
            const char *key = kAudioEditorColorSpecs[i].key;
            if (editor.contains(key)) if (auto rgba = detail::RGBAFrom(editor[key])) { theme.audioEditor[i] = *rgba; ++recognized; }
        }
    }
    if (object.contains(kEqKey) && object[kEqKey].is_object()) {
        const nlohmann::json &eq = object[kEqKey];
        for (std::size_t i = 0; i < kEqColorCount; ++i) {
            const char *key = kEqColorSpecs[i].key;
            if (eq.contains(key)) if (auto rgba = detail::RGBAFrom(eq[key])) { theme.eq[i] = *rgba; ++recognized; }
        }
    }
    if (object.contains(kButtonRadiusKey) && object[kButtonRadiusKey].is_number()) {
        theme.buttonRadius = std::clamp(object[kButtonRadiusKey].get<double>(), 0.0, kButtonRadiusMax);
        ++recognized;
    }
    if (object.contains(kTopbarButtonRadiusKey) && object[kTopbarButtonRadiusKey].is_number()) {
        theme.topbarButtonRadius = std::clamp(object[kTopbarButtonRadiusKey].get<double>(), 0.0, kTopbarButtonRadiusMax);
        ++recognized;
    }
    if (object.contains(kBackgroundImageAlphaKey) && object[kBackgroundImageAlphaKey].is_number()) {
        theme.backgroundImageAlpha = std::clamp(object[kBackgroundImageAlphaKey].get<double>(), 0.0, 1.0);
        ++recognized;
    }
    // No image is a valid theme: an absent key means none, only a malformed
    // value falls back (to the fallback's image).
    if (!object.contains("background_image")) {
        theme.backgroundImage.reset();
    } else if (object["background_image"].is_string()) {
        if (auto parsed = detail::ImageFromDataURL(object["background_image"].get<std::string>())) {
            theme.backgroundImage = std::move(parsed);
            ++recognized;
        }
    }
    return result;
}

// `{ "theme": { "version": 1, ... } }`, keys in the editor's order.
inline std::string ExportJSON(const Theme &theme) {
    nlohmann::ordered_json object;
    object["version"] = kFormatVersion;
    if (!theme.name.empty()) object["name"] = theme.name;
    if (!theme.id.empty()) object["library_id"] = theme.id;
    for (int slot = 1; slot <= kSlotCount; ++slot) object["color" + std::to_string(slot)] = detail::HexRGB(theme.bodies[(std::size_t)slot - 1]);
    for (int slot = 1; slot <= kSlotCount; ++slot) object["dial" + std::to_string(slot)] = detail::HexRGB(theme.dials[(std::size_t)slot - 1]);
    for (std::size_t i = 0; i < (std::size_t)ThemedKnob::Count; ++i) object[kThemedKnobSpecs[i].key] = theme.slots[i];
    for (std::size_t i = 0; i < (std::size_t)ThemeColor::Count; ++i) object[kThemeColorSpecs[i].key] = detail::HexRGBA(theme.colors[i]);
    {
        nlohmann::ordered_json editor;
        for (std::size_t i = 0; i < kAudioEditorColorCount; ++i) editor[kAudioEditorColorSpecs[i].key] = detail::HexRGBA(theme.audioEditor[i]);
        object[kAudioEditorKey] = std::move(editor);
    }
    {
        nlohmann::ordered_json eq;
        for (std::size_t i = 0; i < kEqColorCount; ++i) eq[kEqColorSpecs[i].key] = detail::HexRGBA(theme.eq[i]);
        object[kEqKey] = std::move(eq);
    }
    object[kButtonRadiusKey] = theme.buttonRadius;
    object[kTopbarButtonRadiusKey] = theme.topbarButtonRadius;
    object[kSeqButtonRadiusKey] = theme.seqButtonRadius;
    object[kBackgroundImageAlphaKey] = theme.backgroundImageAlpha;
    if (theme.backgroundImage) {
        object["background_image"] = "data:" + theme.backgroundImage->mimeType + ";base64," +
                                     oxo::sampler::detail::Base64Encode(theme.backgroundImage->data);
    }
    nlohmann::ordered_json root;
    root["theme"] = std::move(object);
    return root.dump(2);
}

// ---- Library -----------------------------------------------------------------

// File stem -> (numbered, display name): a leading `<digits>.` marks a factory
// file and is dropped from the name (`00.Default` -> "Default").
inline bool PresetFileStem(const std::string &stem, std::string &name) {
    const std::size_t dot = stem.find('.');
    if (dot != std::string::npos && dot > 0 && dot + 1 < stem.size() &&
        std::all_of(stem.begin(), stem.begin() + (long)dot, [](unsigned char c) { return std::isdigit(c); })) {
        name = stem.substr(dot + 1);
        return true;
    }
    name = stem;
    return false;
}

inline std::filesystem::path UserThemesRoot() {
    const std::filesystem::path root = storage::StorageRoot();
    if (root.empty()) return root;
    return root / "Themes";
}

inline std::filesystem::path ThemeFilePath() {
    const std::filesystem::path root = storage::StorageRoot();
    if (root.empty()) return root;
    return root / "PresetStorage" / "theme.json";
}

// Case-insensitive file-name order, like the Finder / the mac library.
inline std::vector<Theme> LoadThemes(std::vector<std::filesystem::path> files, bool isUser) {
    std::sort(files.begin(), files.end(), [](const std::filesystem::path &a, const std::filesystem::path &b) {
        std::string sa = a.stem().string(), sb = b.stem().string();
        std::transform(sa.begin(), sa.end(), sa.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        std::transform(sb.begin(), sb.end(), sb.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        return sa < sb;
    });
    std::vector<Theme> themes;
    const Theme fallback = BuiltinDefault();
    for (const auto &file : files) {
        std::string text;
        if (!storage::ReadFile(file, text)) continue;
        auto parsed = ParseTheme(text, fallback);
        if (!parsed || parsed->recognizedKeyCount == 0) continue;
        Theme theme = std::move(parsed->theme);
        const std::string stem = file.stem().string();
        PresetFileStem(stem, theme.name);
        theme.id = stem;
        theme.isUserTheme = isUser;
        themes.push_back(std::move(theme));
    }
    return themes;
}

// The numbered `*.json` next to the bundle's other resources (init_slot.json
// lives there too, hence the filter). Cached: the bundle does not change.
inline const std::vector<Theme> &FactoryPresets() {
    static const std::vector<Theme> presets = [] {
        std::vector<std::filesystem::path> files;
        const std::filesystem::path resources = storage::ResourcesRoot();
        if (!resources.empty()) {
            std::error_code error;
            for (const auto &item : std::filesystem::directory_iterator(resources, error)) {
                if (item.is_directory(error) || item.path().extension() != ".json") continue;
                std::string name;
                if (PresetFileStem(item.path().stem().string(), name)) files.push_back(item.path());
            }
        }
        std::vector<Theme> themes = LoadThemes(std::move(files), false);
        if (themes.empty()) themes.push_back(BuiltinDefault());
        return themes;
    }();
    return presets;
}

inline std::vector<Theme> UserPresets() {
    const std::filesystem::path folder = UserThemesRoot();
    if (folder.empty()) return {};
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    std::vector<std::filesystem::path> files;
    for (const auto &item : std::filesystem::directory_iterator(folder, error)) {
        if (item.is_directory(error) || item.path().extension() != ".json") continue;
        files.push_back(item.path());
    }
    return LoadThemes(std::move(files), true);
}

// Factory first, then the user's own themes.
inline std::vector<Theme> Presets() {
    std::vector<Theme> all = FactoryPresets();
    std::vector<Theme> user = UserPresets();
    all.insert(all.end(), user.begin(), user.end());
    return all;
}

inline const Theme &DefaultTheme() { return FactoryPresets().front(); }

// The preset the theme IS: by id when it still paints the same, else the first
// that paints like it. nullopt = Custom.
inline std::optional<Theme> PresetMatching(const Theme &theme) {
    const std::vector<Theme> all = Presets();
    if (!theme.id.empty()) {
        for (const auto &preset : all) {
            if (preset.id == theme.id && preset.paintsLike(theme)) return preset;
        }
    }
    for (const auto &preset : all) {
        if (preset.paintsLike(theme)) return preset;
    }
    return std::nullopt;
}

inline std::optional<Theme> PresetWithId(const std::string &id) {
    if (id.empty()) return std::nullopt;
    for (const auto &preset : Presets()) {
        if (preset.id == id) return preset;
    }
    return std::nullopt;
}

// A safe file stem: separators and control characters dropped, no leading
// dot, "theme" when nothing is left.
inline std::string UserFileStem(const std::string &name) {
    std::string cleaned;
    for (unsigned char c : name) {
        if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') continue;
        cleaned.push_back((char)c);
    }
    const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    cleaned.erase(cleaned.begin(), std::find_if(cleaned.begin(), cleaned.end(), notSpace));
    cleaned.erase(std::find_if(cleaned.rbegin(), cleaned.rend(), notSpace).base(), cleaned.end());
    while (!cleaned.empty() && cleaned.front() == '.') cleaned.erase(cleaned.begin());
    if (cleaned.empty()) return "theme";
    return cleaned.substr(0, 120);
}

// Settings > Add...: the theme file's text lands in the user folder as
// `<json name>.json` (the source file stem when the JSON has no name),
// replacing a user theme of the same name. Returns the stored theme.
inline bool AddUserTheme(const std::string &text, Theme theme, const std::filesystem::path &source,
                         Theme &stored, std::string &error) {
    const std::filesystem::path folder = UserThemesRoot();
    if (folder.empty()) { error = "No storage folder."; return false; }
    std::error_code fsError;
    std::filesystem::create_directories(folder, fsError);
    const std::string stem = UserFileStem(theme.name.empty() ? source.stem().string() : theme.name);
    if (!storage::WriteFileAtomic(folder / (stem + ".json"), text)) { error = "The theme could not be saved."; return false; }
    PresetFileStem(stem, theme.name);
    theme.id = stem;
    theme.isUserTheme = true;
    stored = std::move(theme);
    return true;
}

inline bool DeleteUserTheme(const Theme &theme) {
    if (!theme.isUserTheme || theme.id.empty()) return false;
    const std::filesystem::path folder = UserThemesRoot();
    if (folder.empty()) return false;
    std::error_code error;
    return std::filesystem::remove(folder / (theme.id + ".json"), error);
}

// ---- theme.json (the user preference, all instances) --------------------------

inline std::optional<std::filesystem::file_time_type> ThemeFileDate() {
    std::error_code error;
    const auto time = std::filesystem::last_write_time(ThemeFilePath(), error);
    if (error) return std::nullopt;
    return time;
}

// The stored JSON through the lenient parser; unreadable or absent = the
// default preset.
inline Theme StoredTheme() {
    const Theme fallback = DefaultTheme();
    std::string text;
    if (!storage::ReadFile(ThemeFilePath(), text)) return fallback;
    auto parsed = ParseTheme(text, fallback);
    return parsed ? parsed->theme : fallback;
}

inline bool WriteThemeFile(const Theme &theme) {
    const std::filesystem::path path = ThemeFilePath();
    if (path.empty()) return false;
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    return storage::WriteFileAtomic(path, ExportJSON(theme));
}

} // namespace wintheme
} // namespace vst3
} // namespace oxo
