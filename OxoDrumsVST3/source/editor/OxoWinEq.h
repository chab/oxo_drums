#pragma once

// OxoWinEq.h — the Windows editor's full-canvas 4-band EQ dialog, transcribed
// from Shared/EqCore.swift + Shared/EqView.swift (the SwiftUI editor stays THE
// design; mirror changes by hand).
//
//   - EqSettings / EqBiquad / EqResponse / EqGrid   the plugin-independent core
//   - EqAnalyzer                                      spectrum before / after the EQ
//   - EqModel                                         settings, gestures, own undo
//   - EqView                                          the dialog (top bar, graph
//                                                     with draggable handles, band
//                                                     strip of power + freq / gain / Q)
//
// The response maths mirror the engine's matched biquads (EngineCore/Eq.hpp,
// VoiceFilter.hpp BiquadSection::SetMatched) so the drawn curve IS what plays.
// Colours come from the theme's nested `eq` object (`winui::T.eqc`).
//
// Differences from the mac, deliberate: a double click on a band knob RESETS
// the parameter (the mac opens a typed value field — no parked CTextEdit
// here); everything else (Shift = Q drag on the plot, Alt = fine, wheel = Q
// over the plot / the knob's value over a knob, double click on the plot =
// band ON / OFF) is the mac's.

#include "EngineCore/SamplePresetCodec.hpp"
#include "EngineCore/SamplerTypes.hpp"
#include "OxoWinUi.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace oxo {
namespace vst3 {
namespace winui {

// ---- Settings (mac EqSettings / EqBand) ---------------------------------------

inline constexpr int kEqBands = oxo::sampler::kEqBandCount;
inline constexpr double kEqFreqMin = 20.0, kEqFreqMax = 20000.0;
inline constexpr double kEqGainMin = -20.0, kEqGainMax = 20.0;
inline constexpr double kEqOutGainMin = -12.0, kEqOutGainMax = 12.0; // the output gain after the bands
inline constexpr double kEqQMin = 0.1, kEqQMax = 10.0;
// Q conventions (engine SamplerTypes.hpp): a SHELF Q is RBJ's (0.707 = no
// bump), a PEAK Q is Pro-Q's = RBJ x sqrt 2.
inline constexpr double kEqShelfDefaultQ = 0.707;
inline constexpr double kEqPeakDefaultQ = 1.0;
inline constexpr double kEqDefaultFreqs[kEqBands] = {80.0, 300.0, 3000.0, 8000.0};

struct EqBand {
    bool on = false;
    double freqHz = 1000.0;
    double gainDb = 0.0;
    double q = kEqShelfDefaultQ;

    bool operator==(const EqBand &o) const {
        return on == o.on && freqHz == o.freqHz && gainDb == o.gainDb && q == o.q;
    }
    bool operator!=(const EqBand &o) const { return !(*this == o); }

    void Clamp() {
        if (!std::isfinite(freqHz)) freqHz = 1000.0;
        if (!std::isfinite(gainDb)) gainDb = 0.0;
        if (!std::isfinite(q)) q = kEqShelfDefaultQ;
        freqHz = std::clamp(freqHz, kEqFreqMin, kEqFreqMax);
        gainDb = std::clamp(gainDb, kEqGainMin, kEqGainMax);
        q = std::clamp(q, kEqQMin, kEqQMax);
    }
};

// The LFO (engine Eq.hpp): a free-running sine on band kEqLfoBand's
// frequency, SPEED 0..100 (EqLfoSpeedKnobToHz), DEPTH 100 = +-kEqLfoDepthMaxOctaves
// around the knob, 0 = off.
inline constexpr int kEqLfoBand = oxo::sampler::kEqLfoBand;
// The LOW CUT (engine Eq.hpp, mac EqLowCut): a 36 dB/oct Butterworth
// highpass before the bands, its own ON + one frequency.
inline constexpr double kEqLowCutDefaultHz = oxo::sampler::kEqLowCutDefaultFreqDeciHz / 10.0;

struct EqSettings {
    bool on = false;
    double gainDb = 0.0; // output gain, JSON eq "gain_db" (the drawn curve moves with it)
    int lfoSpeed = oxo::sampler::kEqLfoSpeedDefault; // JSON eq "lfo_speed"
    int lfoDepth = 0;                                 // JSON eq "lfo_depth"
    bool lowCutOn = false;                            // JSON eq "low_cut" {on, freq_hz}
    double lowCutHz = kEqLowCutDefaultHz;
    std::array<EqBand, kEqBands> bands = DefaultBands();

    void ClampGain() {
        if (!std::isfinite(gainDb)) gainDb = 0.0;
        gainDb = std::clamp(gainDb, kEqOutGainMin, kEqOutGainMax);
        lfoSpeed = std::clamp(lfoSpeed, 0, 100);
        lfoDepth = std::clamp(lfoDepth, 0, 100);
        if (!std::isfinite(lowCutHz)) lowCutHz = kEqLowCutDefaultHz;
        lowCutHz = std::clamp(lowCutHz, kEqFreqMin, kEqFreqMax);
    }

    // Band `band`'s frequency as it plays right now: kEqLfoBand rides the LFO
    // (`lfoOctaves` = the engine's current offset), the others are their knob.
    double PlayingFreqHz(int band, double lfoOctaves) const {
        const double hz = bands[(std::size_t)band].freqHz;
        if (band != kEqLfoBand || lfoOctaves == 0.0) return hz;
        return std::clamp(hz * std::pow(2.0, lfoOctaves), kEqFreqMin, kEqFreqMax);
    }

    static oxo::sampler::EqBandType Kind(int band) { return oxo::sampler::EqBandTypeForIndex(band); }
    static double DefaultQ(int band) {
        return Kind(band) == oxo::sampler::kEqBandPeak ? kEqPeakDefaultQ : kEqShelfDefaultQ;
    }
    static std::array<EqBand, kEqBands> DefaultBands() {
        std::array<EqBand, kEqBands> bands;
        for (int b = 0; b < kEqBands; ++b) {
            bands[(std::size_t)b].freqHz = kEqDefaultFreqs[b];
            bands[(std::size_t)b].q = DefaultQ(b);
        }
        return bands;
    }
    static const char *KindTitle(int band) {
        switch (Kind(band)) {
            case oxo::sampler::kEqBandLowShelf: return "low shelf";
            case oxo::sampler::kEqBandHighShelf: return "high shelf";
            default: return "peak";
        }
    }

    bool operator==(const EqSettings &o) const {
        return on == o.on && gainDb == o.gainDb && lfoSpeed == o.lfoSpeed && lfoDepth == o.lfoDepth &&
               lowCutOn == o.lowCutOn && lowCutHz == o.lowCutHz && bands == o.bands;
    }
    bool operator!=(const EqSettings &o) const { return !(*this == o); }

    // The document's integer units (SamplePresetSlotDoc eqOn / eqBands /
    // eqGainDeciDb / eqLfoSpeed / eqLfoDepth / eqLowCutOn / eqLowCutFreqDeciHz).
    static EqSettings FromDoc(bool eqOn, const oxo::sampler::EqBandConfig *doc, int gainDeciDb,
                              int lfoSpeed, int lfoDepth, bool lowCutOn, int lowCutFreqDeciHz) {
        EqSettings s;
        s.on = eqOn;
        s.gainDb = gainDeciDb / 10.0;
        s.lfoSpeed = lfoSpeed;
        s.lfoDepth = lfoDepth;
        s.lowCutOn = lowCutOn;
        s.lowCutHz = lowCutFreqDeciHz / 10.0;
        s.ClampGain();
        for (int b = 0; b < kEqBands; ++b) {
            EqBand &band = s.bands[(std::size_t)b];
            band.on = doc[b].on;
            band.freqHz = doc[b].freqDeciHz / 10.0;
            band.gainDb = doc[b].gainDeciDb / 10.0;
            band.q = doc[b].qMilli / 1000.0;
            band.Clamp();
        }
        return s;
    }
    void ToDoc(bool &eqOn, oxo::sampler::EqBandConfig *doc, int &gainDeciDb, int &outLfoSpeed, int &outLfoDepth,
               bool &outLowCutOn, int &outLowCutFreqDeciHz) const {
        eqOn = on;
        gainDeciDb = (int)std::lround(gainDb * 10.0);
        outLfoSpeed = lfoSpeed;
        outLfoDepth = lfoDepth;
        outLowCutOn = lowCutOn;
        outLowCutFreqDeciHz = (int)std::lround(lowCutHz * 10.0);
        for (int b = 0; b < kEqBands; ++b) {
            const EqBand &band = bands[(std::size_t)b];
            doc[b].on = band.on;
            doc[b].freqDeciHz = (int)std::lround(band.freqHz * 10.0);
            doc[b].gainDeciDb = (int)std::lround(band.gainDb * 10.0);
            doc[b].qMilli = (int)std::lround(band.q * 1000.0);
        }
    }
    // A whole EqConfig (Oxo Drums' TRACK EQ).
    static EqSettings FromConfig(const oxo::sampler::EqConfig &c) {
        return FromDoc(c.on, c.bands, c.gainDeciDb, c.lfoSpeed, c.lfoDepth, c.lowCutOn, c.lowCutFreqDeciHz);
    }
    oxo::sampler::EqConfig ToConfig() const {
        oxo::sampler::EqConfig c;
        ToDoc(c.on, c.bands, c.gainDeciDb, c.lfoSpeed, c.lfoDepth, c.lowCutOn, c.lowCutFreqDeciHz);
        return c;
    }
};

// ---- Clipboard (mac EqClipboard) ---------------------------------------------------
//
// `{"format": "oxo_eq", "version": 1, "eq": <the slot's eq object>}` — the
// mac pasteboard's `com.oxo.music.eq` bytes; on Windows the host keeps them
// in ONE file shared by every Oxo plugin (Simple <-> Drums). A foreign format
// or a newer version reads as nothing.
inline constexpr const char *kEqClipboardFormat = "oxo_eq";
inline constexpr int kEqClipboardVersion = 1;

inline std::string EncodeEqClipboard(const EqSettings &s) {
    const oxo::sampler::EqConfig c = s.ToConfig();
    nlohmann::json j;
    j["format"] = kEqClipboardFormat;
    j["version"] = kEqClipboardVersion;
    j["eq"] = oxo::sampler::detail::EncodeEq(c.on, c.bands, c.gainDeciDb, c.lfoSpeed, c.lfoDepth, c.lowCutOn,
                                             c.lowCutFreqDeciHz);
    return j.dump();
}

inline std::optional<EqSettings> DecodeEqClipboard(const std::string &text) {
    const nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_object() || !j.contains("eq") || !j["eq"].is_object()) return std::nullopt;
    if (!j.contains("format") || !j["format"].is_string() || j["format"].get<std::string>() != kEqClipboardFormat) {
        return std::nullopt;
    }
    if (!j.contains("version") || !j["version"].is_number_integer() || j["version"].get<int>() > kEqClipboardVersion) {
        return std::nullopt;
    }
    oxo::sampler::EqConfig c;
    oxo::sampler::detail::ReadEq(j, c.on, c.bands, c.gainDeciDb, c.lfoSpeed, c.lfoDepth, c.lowCutOn, c.lowCutFreqDeciHz);
    return EqSettings::FromConfig(c);
}

// ---- Response (mac EqBiquad / EqResponse) ----------------------------------------

struct EqBiquad {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;

    EqBiquad(oxo::sampler::EqBandType kind, double freqHz, double gainDb, double q, double sampleRate) {
        const double rate = sampleRate > 0.0 ? sampleRate : 44100.0;
        const double f = std::clamp(freqHz, 1.0, rate * 0.45);
        const double w0 = 2.0 * 3.141592653589793 * f / rate;
        const double a = std::pow(10.0, gainDb / 40.0);
        const double sqrtA = std::sqrt(a);
        const double qq = std::max(kind == oxo::sampler::kEqBandPeak ? q * oxo::sampler::kEqPeakQToRbj : q, 0.01);
        double n2, n1, n0, d1, d0;
        switch (kind) {
            case oxo::sampler::kEqBandLowShelf: n2 = 1.0; n1 = sqrtA / qq; n0 = a; d1 = 1.0 / (sqrtA * qq); d0 = 1.0 / a; break;
            case oxo::sampler::kEqBandHighShelf: n2 = a * a; n1 = a * sqrtA / qq; n0 = a; d1 = sqrtA / qq; d0 = a; break;
            default: n2 = 1.0; n1 = a / qq; n0 = 1.0; d1 = 1.0 / (a * qq); d0 = 1.0; break;
        }
        const double sqrtD0 = std::sqrt(d0);
        const double wp = w0 * sqrtD0, zeta = d1 / (2.0 * sqrtD0);
        const double e = std::exp(-zeta * wp);
        a2 = e * e;
        a1 = zeta < 1.0 ? -2.0 * e * std::cos(wp * std::sqrt(1.0 - zeta * zeta))
                        : -2.0 * e * std::cosh(wp * std::sqrt(zeta * zeta - 1.0));
        const double A0 = (1.0 + a1 + a2) * (1.0 + a1 + a2), A1 = (1.0 - a1 + a2) * (1.0 - a1 + a2), A2 = -4.0 * a2;
        const auto analogMag2 = [&](double W) {
            const double num = (n0 - n2 * W * W) * (n0 - n2 * W * W) + (n1 * W) * (n1 * W);
            const double den = (d0 - W * W) * (d0 - W * W) + (d1 * W) * (d1 * W);
            return num / den;
        };
        const double phi1 = std::sin(w0 / 2.0) * std::sin(w0 / 2.0), phi0 = 1.0 - phi1, phi2 = 4.0 * phi0 * phi1;
        const double B0 = A0 * analogMag2(0.0), B1 = A1 * analogMag2(3.141592653589793 / w0);
        const double B2 = (analogMag2(1.0) * (A0 * phi0 + A1 * phi1 + A2 * phi2) - B0 * phi0 - B1 * phi1) / phi2;
        const double sqrtB0 = std::sqrt(B0), sqrtB1 = std::sqrt(B1);
        const double W = 0.5 * (sqrtB0 + sqrtB1);
        b0 = 0.5 * (W + std::sqrt(std::max(W * W + B2, 0.0)));
        b1 = 0.5 * (sqrtB0 - sqrtB1);
        b2 = W - b0;
    }

    EqBiquad() = default;

    // The engine's RBJ highpass (VoiceFilter.hpp BiquadSection::SetHighpass):
    // one of the LOW CUT's sections (mac EqBiquad.highpass).
    static EqBiquad Highpass(double freqHz, double q, double sampleRate) {
        const double rate = sampleRate > 0.0 ? sampleRate : 44100.0;
        const double w0 = 2.0 * 3.141592653589793 * std::clamp(freqHz, 1.0, rate * 0.45) / rate;
        const double cosw0 = std::cos(w0), alpha = std::sin(w0) / (2.0 * std::max(q, 0.01)), a0 = 1.0 + alpha;
        EqBiquad biquad;
        biquad.b0 = (1.0 + cosw0) / 2.0 / a0;
        biquad.b1 = -(1.0 + cosw0) / a0;
        biquad.b2 = biquad.b0;
        biquad.a1 = -2.0 * cosw0 / a0;
        biquad.a2 = (1.0 - alpha) / a0;
        return biquad;
    }

    double MagnitudeDb(double hz, double sampleRate) const {
        const double w = 2.0 * 3.141592653589793 * hz / sampleRate;
        const double c1 = std::cos(w), s1 = std::sin(w), c2 = std::cos(2.0 * w), s2 = std::sin(2.0 * w);
        const double nr = b0 + b1 * c1 + b2 * c2, ni = b1 * s1 + b2 * s2;
        const double dr = 1.0 + a1 * c1 + a2 * c2, di = a1 * s1 + a2 * s2;
        const double num = nr * nr + ni * ni, den = dr * dr + di * di;
        if (num <= 0.0 || den <= 0.0) return 0.0;
        return 10.0 * std::log10(num / den);
    }
};

// One band's curve in dB (0 when the band is OFF); `lfoOctaves` moves the LFO
// band's centre the way the engine plays it.
inline double EqBandDb(const EqSettings &s, int band, double hz, double sampleRate, double lfoOctaves = 0.0) {
    const EqBand &b = s.bands[(std::size_t)band];
    if (!b.on || b.gainDb == 0.0) return 0.0;
    return EqBiquad(EqSettings::Kind(band), s.PlayingFreqHz(band, lfoOctaves), b.gainDb, b.q, sampleRate)
        .MagnitudeDb(hz, sampleRate);
}

// The LOW CUT's curve in dB (0 when OFF): its three sections summed.
inline double EqLowCutDb(const EqSettings &s, double hz, double sampleRate) {
    if (!s.lowCutOn) return 0.0;
    double total = 0.0;
    for (double q : oxo::sampler::kEqLowCutStageQ) total += EqBiquad::Highpass(s.lowCutHz, q, sampleRate).MagnitudeDb(hz, sampleRate);
    return total;
}

// The summed curve plus the output gain (EQ OFF = flat).
inline double EqTotalDb(const EqSettings &s, double hz, double sampleRate, double lfoOctaves = 0.0) {
    if (!s.on) return 0.0;
    double total = s.gainDb + EqLowCutDb(s, hz, sampleRate);
    for (int b = 0; b < kEqBands; ++b) total += EqBandDb(s, b, hz, sampleRate, lfoOctaves);
    return total;
}

// ---- Grid maths (mac EqGrid) ----------------------------------------------------

struct EqGrid {
    double width = 1.0, height = 1.0, dbRange = 20.0;
    static constexpr double kDbRanges[4] = {6.0, 12.0, 20.0, 30.0};
    static constexpr double kDefaultDbRange = 20.0;

    double X(double hz) const { return (std::log(std::max(hz, 1.0)) - LogMin()) / (LogMax() - LogMin()) * width; }
    double Hz(double x) const {
        const double unit = std::clamp(x, 0.0, width) / std::max(width, 1.0);
        return std::exp(LogMin() + unit * (LogMax() - LogMin()));
    }
    double Y(double db) const { return (0.5 - db / (2.0 * dbRange)) * height; }
    double Db(double y) const { return (0.5 - y / std::max(height, 1.0)) * 2.0 * dbRange; }

    static const std::vector<double> &LabeledHz() {
        static const std::vector<double> v = {20, 30, 50, 100, 200, 300, 500, 1000, 2000, 3000, 5000, 10000, 20000};
        return v;
    }
    static const std::vector<double> &MinorHz() {
        static const std::vector<double> v = [] {
            std::vector<double> out;
            for (double decade : {10.0, 100.0, 1000.0, 10000.0}) {
                for (int m = 2; m <= 9; ++m) {
                    const double hz = decade * m;
                    if (hz < kEqFreqMin || hz > kEqFreqMax) continue;
                    if (std::find(LabeledHz().begin(), LabeledHz().end(), hz) != LabeledHz().end()) continue;
                    out.push_back(hz);
                }
            }
            return out;
        }();
        return v;
    }
    std::vector<double> DbLines() const {
        const double step = dbRange <= 6.0 ? 1.0 : dbRange <= 12.0 ? 3.0 : dbRange <= 20.0 ? 5.0 : 10.0;
        std::vector<double> out;
        for (double v = step; v < dbRange - 1e-9; v += step) {
            out.push_back(v);
            out.push_back(-v);
        }
        return out;
    }
    static std::string Label(double hz) {
        char text[16];
        if (hz >= 1000.0) {
            const double k = hz / 1000.0;
            if (k == std::round(k)) std::snprintf(text, sizeof(text), "%dk", (int)k);
            else std::snprintf(text, sizeof(text), "%.1fk", k);
        } else {
            std::snprintf(text, sizeof(text), "%d", (int)std::lround(hz));
        }
        return text;
    }
    static std::string ReadoutHz(double hz) {
        char text[24];
        if (hz >= 10000.0) std::snprintf(text, sizeof(text), "%.1f kHz", hz / 1000.0);
        else if (hz >= 1000.0) std::snprintf(text, sizeof(text), "%.2f kHz", hz / 1000.0);
        else if (hz >= 100.0) std::snprintf(text, sizeof(text), "%d Hz", (int)std::lround(hz));
        else std::snprintf(text, sizeof(text), "%.1f Hz", hz);
        return text;
    }
    static std::string ReadoutDb(double db) {
        char text[24];
        std::snprintf(text, sizeof(text), "%s%.1f dB", db >= 0.0 ? "+" : "", db);
        return text;
    }
    static std::string ReadoutQ(double q) {
        if (q >= 10.0) return "Q 10";
        char text[24];
        std::snprintf(text, sizeof(text), "Q %.2f", q);
        return text;
    }

private:
    static double LogMin() { return std::log(kEqFreqMin); }
    static double LogMax() { return std::log(kEqFreqMax); }
};

// ---- Analyzer (mac EqAnalyzer) ----------------------------------------------------
//
// Spectrum of the signal before / after the EQ, fed at the poll rate with the
// newest `kFftSize` mono frames of each point. Radix-2 FFT in place (no
// Accelerate here), Hann window, per-bin ballistics, 3 dB/oct tilt.
class EqAnalyzer {
public:
    enum Point { kInput = 0, kOutput = 1 };
    static constexpr int kFftSize = 4096;
    static constexpr float kAttack = 0.5f;
    static constexpr float kRelease = 0.08f;
    static constexpr double kTiltDbPerOctave = 3.0;
    static constexpr double kFloorDb = 90.0;

    EqAnalyzer() {
        window_.resize(kFftSize);
        // Normalised Hann (vDSP_HANN_NORM: x sqrt(8/3)), same gain as the mac.
        const double norm = std::sqrt(8.0 / 3.0);
        for (int i = 0; i < kFftSize; ++i) {
            window_[(std::size_t)i] = (float)(norm * 0.5 * (1.0 - std::cos(2.0 * 3.141592653589793 * i / kFftSize)));
        }
        re_.resize(kFftSize);
        im_.resize(kFftSize);
        for (auto &s : spectrumDb_) s.assign(kFftSize / 2, -200.0f);
        // Bit-reversal table + twiddles once.
        bitrev_.resize(kFftSize);
        int bits = 0;
        while ((1 << bits) < kFftSize) ++bits;
        for (int i = 0; i < kFftSize; ++i) {
            int r = 0;
            for (int b = 0; b < bits; ++b) r |= ((i >> b) & 1) << (bits - 1 - b);
            bitrev_[(std::size_t)i] = r;
        }
        cosTable_.resize(kFftSize / 2);
        sinTable_.resize(kFftSize / 2);
        for (int i = 0; i < kFftSize / 2; ++i) {
            cosTable_[(std::size_t)i] = (float)std::cos(2.0 * 3.141592653589793 * i / kFftSize);
            sinTable_[(std::size_t)i] = (float)-std::sin(2.0 * 3.141592653589793 * i / kFftSize);
        }
    }

    void Reset(Point point) {
        spectrumDb_[point].assign(kFftSize / 2, -200.0f);
        hasData_[point] = false;
    }
    bool HasData(Point point) const { return hasData_[point]; }

    // `count` must be kFftSize.
    void Push(Point point, const float *samples, int count) {
        if (samples == nullptr || count != kFftSize) return;
        for (int i = 0; i < kFftSize; ++i) {
            re_[(std::size_t)bitrev_[(std::size_t)i]] = samples[i] * window_[(std::size_t)i];
            im_[(std::size_t)bitrev_[(std::size_t)i]] = 0.0f;
        }
        for (int len = 2; len <= kFftSize; len <<= 1) {
            const int half = len / 2;
            const int stride = kFftSize / len;
            for (int start = 0; start < kFftSize; start += len) {
                for (int k = 0; k < half; ++k) {
                    const float wr = cosTable_[(std::size_t)(k * stride)];
                    const float wi = sinTable_[(std::size_t)(k * stride)];
                    const std::size_t a = (std::size_t)(start + k), b = (std::size_t)(start + k + half);
                    const float tr = re_[b] * wr - im_[b] * wi;
                    const float ti = re_[b] * wi + im_[b] * wr;
                    re_[b] = re_[a] - tr;
                    im_[b] = im_[a] - ti;
                    re_[a] += tr;
                    im_[a] += ti;
                }
            }
        }
        // A full-scale sine under the normalised Hann sums to 0.8165 N: |X|^2
        // = 2/3 N^2 at its bin. (The mac's zrip doubles |X|; its scale halves
        // that back — same 0 dB reference.)
        const float scale = 1.0f / ((float)kFftSize * (float)kFftSize * 2.0f / 3.0f) * 4.0f;
        std::vector<float> &out = spectrumDb_[point];
        for (int bin = 1; bin < kFftSize / 2; ++bin) {
            const float power = re_[(std::size_t)bin] * re_[(std::size_t)bin] + im_[(std::size_t)bin] * im_[(std::size_t)bin];
            const float db = 10.0f * std::log10(std::max(power * scale, 1e-20f));
            const float previous = out[(std::size_t)bin];
            out[(std::size_t)bin] = previous + (db - previous) * (db >= previous ? kAttack : kRelease);
        }
        hasData_[point] = true;
    }

    // dB (tilted) at each plot x; empty when the point has no data yet.
    std::vector<double> Curve(Point point, const EqGrid &grid, const std::vector<double> &xs, double sampleRate) const {
        std::vector<double> out;
        if (!hasData_[point]) return out;
        const std::vector<float> &bins = spectrumDb_[point];
        const int half = kFftSize / 2;
        const double binHz = sampleRate / (double)kFftSize;
        out.assign(xs.size(), -kFloorDb);
        for (std::size_t i = 0; i < xs.size(); ++i) {
            const double x = xs[i];
            const double hz = grid.Hz(x);
            const double lo = grid.Hz(x - 1.0), hi = grid.Hz(x + 1.0);
            const int b0 = (int)(lo / binHz), b1 = (int)(hi / binHz);
            double db;
            if (b1 - b0 >= 2) {
                float peak = -200.0f;
                for (int b = std::max(b0, 1); b <= std::min(b1, half - 1); ++b) peak = std::max(peak, bins[(std::size_t)b]);
                db = peak;
            } else {
                const double position = hz / binHz;
                const int b = (int)position;
                const float t = (float)(position - (double)b);
                const float a = bins[(std::size_t)std::clamp(b, 1, half - 1)];
                const float c = bins[(std::size_t)std::clamp(b + 1, 1, half - 1)];
                db = a + (c - a) * t;
            }
            db += kTiltDbPerOctave * std::log2(std::max(hz, 1.0) / 1000.0);
            out[i] = std::max(db, -kFloorDb);
        }
        return out;
    }

private:
    std::vector<float> window_, re_, im_, cosTable_, sinTable_;
    std::vector<int> bitrev_;
    std::vector<float> spectrumDb_[2];
    bool hasData_[2] = {false, false};
};

// ---- Model (mac EqModel) -----------------------------------------------------------

class EqModel {
public:
    std::function<void(const EqSettings &)> onSettingsChanged;
    std::function<void(bool inOn, bool outOn)> onAnalyzerChanged;
    std::function<void()> onClose;
    // Clipboard (host storage): write the encoded EQ / read it back (empty =
    // none) / whether one is there (Paste's enabled state, asked per draw).
    std::function<bool(const std::string &)> onCopy;
    std::function<std::string()> onPaste;
    std::function<bool()> clipboardHasContent;

    const EqSettings &settings() const { return settings_; }
    double dbRange = EqGrid::kDefaultDbRange;
    double sampleRate = 48000.0;
    // The EQ LFO's current offset of band 3's frequency (octaves), fed by the
    // host's poll while the LFO runs: the curve moves with the sound.
    double lfoOctaves = 0.0;
    // What the EQ sits on, centred in the top bar (e.g. a track's name);
    // empty = nothing shown (mac EqModel.title).
    std::string title;
    std::optional<int> activeBand() const { return activeBand_; }
    bool activeGain() const { return activeGain_; }
    bool activeLowCut() const { return activeLowCut_; }
    bool analyzerIn() const { return analyzerIn_; }
    bool analyzerOut() const { return analyzerOut_; }
    EqAnalyzer &analyzer() { return analyzer_; }
    const EqAnalyzer &analyzer() const { return analyzer_; }

    // Host -> EQ on open: fresh history.
    void load(const EqSettings &settings) {
        settings_ = settings;
        undo_.clear();
        redo_.clear();
        gestureStart_.reset();
        activeBand_.reset();
        activeGain_ = false;
        activeLowCut_ = false;
    }
    // Host -> EQ while open (the plugin's undo, a preset load): follow
    // without a history entry.
    void sync(const EqSettings &settings) {
        if (settings != settings_) settings_ = settings;
    }

    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    void undo() {
        if (undo_.empty()) return;
        redo_.push_back(settings_);
        settings_ = undo_.back();
        undo_.pop_back();
        Notify();
    }
    void redo() {
        if (redo_.empty()) return;
        undo_.push_back(settings_);
        settings_ = redo_.back();
        redo_.pop_back();
        Notify();
    }
    void close() {
        if (onClose) onClose();
    }

    bool canPaste() const { return clipboardHasContent && clipboardHasContent(); }
    void copyToClipboard() {
        if (onCopy) onCopy(EncodeEqClipboard(settings_));
    }
    // The whole EQ (ON / OFF, bands, gain, LFO) replaced: one history step.
    void pasteFromClipboard() {
        if (!onPaste) return;
        const std::optional<EqSettings> pasted = DecodeEqClipboard(onPaste());
        if (!pasted) return;
        apply([&pasted](EqSettings &s) { s = *pasted; });
    }

    // Analyzer traces: seeded by the host (user preferences), every flip
    // heard back.
    void setAnalyzer(bool inOn, bool outOn) {
        analyzerIn_ = inOn;
        analyzerOut_ = outOn;
        if (!analyzerIn_) analyzer_.Reset(EqAnalyzer::kInput);
        if (!analyzerOut_) analyzer_.Reset(EqAnalyzer::kOutput);
    }
    void toggleAnalyzerIn() {
        setAnalyzer(!analyzerIn_, analyzerOut_);
        if (onAnalyzerChanged) onAnalyzerChanged(analyzerIn_, analyzerOut_);
    }
    void toggleAnalyzerOut() {
        setAnalyzer(analyzerIn_, !analyzerOut_);
        if (onAnalyzerChanged) onAnalyzerChanged(analyzerIn_, analyzerOut_);
    }

    // A discrete change: one history step.
    template <typename Edit>
    void apply(Edit edit) {
        EqSettings next = settings_;
        edit(next);
        for (EqBand &band : next.bands) band.Clamp();
        next.ClampGain();
        if (next == settings_) return;
        Push(settings_);
        settings_ = next;
        Notify();
    }
    // A continuous change (drag): beginGesture once, update per event,
    // endGesture on release = one history step if anything moved.
    // `outputGain` = the GAIN knob (readout), no band; `lowCut` = the LOW
    // CUT's handle / knob (readout + lit handle).
    void beginGesture(std::optional<int> band, bool outputGain = false, bool lowCut = false) {
        if (!gestureStart_) gestureStart_ = settings_;
        activeBand_ = band;
        activeGain_ = outputGain;
        activeLowCut_ = lowCut;
    }
    template <typename Edit>
    void update(Edit edit) {
        EqSettings next = settings_;
        edit(next);
        for (EqBand &band : next.bands) band.Clamp();
        next.ClampGain();
        if (next == settings_) return;
        settings_ = next;
        Notify();
    }
    void endGesture() {
        if (gestureStart_ && *gestureStart_ != settings_) Push(*gestureStart_);
        gestureStart_.reset();
        activeBand_.reset();
        activeGain_ = false;
        activeLowCut_ = false;
    }
    bool inGesture() const { return gestureStart_.has_value(); }

    void togglePower() { apply([](EqSettings &s) { s.on = !s.on; }); }
    // The LOW CUT switched ON switches the EQ ON too, like a band.
    void toggleLowCut() {
        apply([](EqSettings &s) {
            s.lowCutOn = !s.lowCutOn;
            if (s.lowCutOn) s.on = true;
        });
    }
    // A band switched ON switches the EQ ON too (the user wants to hear it).
    void toggleBand(int band) {
        apply([band](EqSettings &s) {
            s.bands[(std::size_t)band].on = !s.bands[(std::size_t)band].on;
            if (s.bands[(std::size_t)band].on) s.on = true;
        });
    }
    // Every band back to its defaults, the LOW CUT OFF at its default, the
    // output gain to 0 dB and the LFO off; the EQ's own ON / OFF is left alone.
    void resetAll() {
        apply([](EqSettings &s) {
            s.bands = EqSettings::DefaultBands();
            s.lowCutOn = false;
            s.lowCutHz = kEqLowCutDefaultHz;
            s.gainDb = 0.0;
            s.lfoSpeed = oxo::sampler::kEqLfoSpeedDefault;
            s.lfoDepth = 0;
        });
    }
    bool isDefault() const {
        return settings_.bands == EqSettings::DefaultBands() && settings_.gainDb == 0.0 && !settings_.lowCutOn &&
               settings_.lowCutHz == kEqLowCutDefaultHz &&
               settings_.lfoSpeed == oxo::sampler::kEqLfoSpeedDefault && settings_.lfoDepth == 0;
    }
    void cycleDbRange() {
        int i = 1;
        for (int k = 0; k < 4; ++k) if (EqGrid::kDbRanges[k] == dbRange) i = k;
        dbRange = EqGrid::kDbRanges[(i + 1) % 4];
    }

private:
    static constexpr std::size_t kUndoDepth = 64;
    void Push(const EqSettings &snapshot) {
        undo_.push_back(snapshot);
        if (undo_.size() > kUndoDepth) undo_.erase(undo_.begin());
        redo_.clear();
    }
    void Notify() {
        if (onSettingsChanged) onSettingsChanged(settings_);
    }

    EqSettings settings_;
    std::vector<EqSettings> undo_, redo_;
    std::optional<EqSettings> gestureStart_;
    std::optional<int> activeBand_;
    bool activeGain_ = false;
    bool activeLowCut_ = false;
    bool analyzerIn_ = false, analyzerOut_ = false;
    EqAnalyzer analyzer_;
};

// ---- View (mac EqView) -------------------------------------------------------------

struct EqLayout {
    double topBarHeight = 50.0;
    double buttonHeight = 28.0;
    double buttonGap = 7.0;
    double buttonFontSize = 11.0;
    double buttonPadding = 10.0;
    double sideMargin = 10.0;
    double bandRowHeight = 74.0;
    double gainColumnWidth = 96.0; // right end of the band strip: the output GAIN knob
    double lowCutColumnWidth = 96.0; // left end of the band strip: the LOW CUT's power + frequency
    double dbRulerWidth = 26.0;
    double knobSize = 24.0;
};

class EqView : public VSTGUI::CView {
public:
    EqView(const VSTGUI::CRect &frameSize, EqModel *model, EqLayout layout)
        : VSTGUI::CView(frameSize), model_(model), layout_(layout) {
        setVisible(false);
        setMouseEnabled(false);
    }

    bool isOpen() const { return open_; }
    void show() {
        open_ = true;
        setVisible(true);
        setMouseEnabled(true);
        invalid();
    }
    void hide() {
        if (!open_) return;
        open_ = false;
        press_ = Press{};
        wheelTarget_.reset();
        setVisible(false);
        setMouseEnabled(false);
        invalid();
    }
    void refresh() { invalid(); }

    // Idle tick: closes a wheel burst 350 ms after its last event (one
    // history step per burst, like the mac), and redraws when the clipboard
    // gains / loses an EQ (a Copy in another instance lights Paste here).
    void tick(double nowMs) {
        if (wheelTarget_ && nowMs - wheelLastMs_ > 350.0) {
            wheelTarget_.reset();
            model_->endGesture();
            invalid();
        }
        const bool canPaste = model_->canPaste();
        if (canPaste != lastCanPaste_) {
            lastCanPaste_ = canPaste;
            invalid();
        }
    }

    // ---- Drawing
    void draw(VSTGUI::CDrawContext *context) override {
        if (!open_ || model_ == nullptr) return;
        BeginSmoothDraw(context);
        const VSTGUI::CRect r = getViewSize();
        hits_.clear();
        knobHits_.clear();
        context->setFillColor(Opaque(C(wintheme::EqColor::topbarBg)));
        context->drawRect(r, VSTGUI::kDrawFilled);
        const double graphH = std::max(r.getHeight() - layout_.topBarHeight - layout_.bandRowHeight, 1.0);
        DrawTopBar(context, VSTGUI::CRect(r.left, r.top, r.right, r.top + layout_.topBarHeight));
        plot_ = VSTGUI::CRect(r.left, r.top + layout_.topBarHeight, r.right - layout_.dbRulerWidth,
                              r.top + layout_.topBarHeight + graphH);
        DrawGraph(context, VSTGUI::CRect(r.left, r.top + layout_.topBarHeight, r.right, plot_.bottom));
        DrawBandStrip(context, VSTGUI::CRect(r.left, plot_.bottom, r.right, plot_.bottom + layout_.bandRowHeight));
        setDirty(false);
    }

    // ---- Mouse
    VSTGUI::CMouseEventResult onMouseDown(VSTGUI::CPoint &where, const VSTGUI::CButtonState &buttons) override {
        if (!open_ || model_ == nullptr || !(buttons & VSTGUI::kLButton)) return VSTGUI::kMouseEventNotHandled;
        // Knobs first (their hit zone runs past the chrome).
        for (const KnobHit &k : knobHits_) {
            VSTGUI::CRect hit = k.rect;
            hit.inset(-4.0, -4.0);
            if (!hit.pointInside(where)) continue;
            if (buttons.isDoubleClick()) {
                // Reset the parameter (the mac opens a value field).
                const int band = k.band;
                const int param = k.param;
                model_->apply([band, param](EqSettings &s) {
                    if (band == kOutputGainKnob) { s.gainDb = 0.0; return; }
                    if (band == kLowCutKnob) { s.lowCutHz = kEqLowCutDefaultHz; return; }
                    if (param == kSpeedParam) { s.lfoSpeed = oxo::sampler::kEqLfoSpeedDefault; return; }
                    if (param == kDepthParam) { s.lfoDepth = 0; return; }
                    EqBand &b = s.bands[(std::size_t)band];
                    switch (param) {
                        case 0: b.freqHz = kEqDefaultFreqs[band]; break;
                        case 1: b.gainDb = 0.0; break;
                        default: b.q = EqSettings::DefaultQ(band); break;
                    }
                });
                invalid();
                return VSTGUI::kMouseDownEventHandledButDontNeedMovedOrUpEvents;
            }
            press_ = Press{};
            press_.kind = Hit::kKnob;
            press_.band = k.band;
            press_.param = k.param;
            press_.start = where;
            press_.knobStart = KnobNormalized(k.band, k.param, model_->settings());
            press_.lastY = where.y;
            hoverKnob_ = KnobRef{k.band, k.param}; // a plain click leaves the readout on this knob
            BeginKnobGesture(k.band);
            invalid();
            return VSTGUI::kMouseEventHandled;
        }
        const Hit *hit = HitAt(where);
        if (hit == nullptr) return VSTGUI::kMouseEventHandled;
        if (!hit->enabled) return VSTGUI::kMouseEventHandled;
        press_ = Press{};
        press_.kind = hit->kind;
        press_.band = hit->index;
        press_.rect = hit->rect;
        press_.inside = true;
        press_.start = where;
        if (hit->kind == Hit::kPlot) {
            const EqGrid grid = Grid();
            const VSTGUI::CPoint local(where.x - plot_.left, where.y - plot_.top);
            const int band = NearestBand(grid, local);
            hoverKnob_.reset();
            const bool lowCut = band == kLowCutKnob;
            if (buttons.isDoubleClick()) {
                press_ = Press{};
                lowCut ? model_->toggleLowCut() : model_->toggleBand(band);
                invalid();
                return VSTGUI::kMouseDownEventHandledButDontNeedMovedOrUpEvents;
            }
            // The LOW CUT moves as a gain-less band (frequency only).
            EqBand b;
            if (lowCut) b.freqHz = model_->settings().lowCutHz;
            else b = model_->settings().bands[(std::size_t)band];
            press_.band = band;
            press_.qMode = (buttons & VSTGUI::kShift) != 0;
            press_.freqLog = std::log(b.freqHz);
            press_.gainDb = b.gainDb;
            press_.qLog = std::log(b.q);
            press_.lastX = where.x;
            press_.lastY = where.y;
            if (lowCut) model_->beginGesture(std::nullopt, false, true);
            else model_->beginGesture(band);
        }
        invalid();
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseMoved(VSTGUI::CPoint &where, const VSTGUI::CButtonState &buttons) override {
        if (!open_ || model_ == nullptr) return VSTGUI::kMouseEventNotHandled;
        if (!(buttons & VSTGUI::kLButton) || press_.kind == Hit::kNone) {
            // Hover: the knob under the pointer feeds the readout (mac onHover).
            std::optional<KnobRef> hover;
            for (const KnobHit &k : knobHits_) {
                VSTGUI::CRect hit = k.rect;
                hit.inset(-4.0, -4.0);
                if (hit.pointInside(where)) { hover = KnobRef{k.band, k.param}; break; }
            }
            if (hover != hoverKnob_) { hoverKnob_ = hover; invalid(); }
            return VSTGUI::kMouseEventHandled;
        }
        switch (press_.kind) {
            case Hit::kKnob: {
                // 240 pt = the whole range, Shift = 8x finer (mac EqKnob).
                const double precision = (buttons & VSTGUI::kShift) ? 8.0 : 1.0;
                press_.knobStart -= (where.y - press_.lastY) / (240.0 * precision);
                press_.lastY = where.y;
                press_.knobStart = std::clamp(press_.knobStart, 0.0, 1.0);
                const int band = press_.band, param = press_.param;
                const double n = press_.knobStart;
                model_->update([band, param, n](EqSettings &s) { KnobApply(band, param, n, s); });
                break;
            }
            case Hit::kPlot: {
                const EqGrid grid = Grid();
                const double dx = where.x - press_.lastX, dy = where.y - press_.lastY;
                press_.lastX = where.x;
                press_.lastY = where.y;
                if (!press_.moved && std::fabs(where.x - press_.start.x) < 2.0 && std::fabs(where.y - press_.start.y) < 2.0) break;
                press_.moved = true;
                const double fine = (buttons & VSTGUI::kAlt) ? 8.0 : 1.0;
                const bool qMode = press_.qMode || (buttons & VSTGUI::kShift);
                const double logSpan = std::log(kEqFreqMax) - std::log(kEqFreqMin);
                press_.freqLog += dx / grid.width * logSpan / fine;
                if (qMode) {
                    press_.qLog += -dy * (std::log(kEqQMax) - std::log(kEqQMin)) / 240.0 / fine;
                } else {
                    press_.gainDb += (grid.Db(dy) - grid.Db(0.0)) / fine;
                }
                press_.freqLog = std::clamp(press_.freqLog, std::log(kEqFreqMin), std::log(kEqFreqMax));
                press_.qLog = std::clamp(press_.qLog, std::log(kEqQMin), std::log(kEqQMax));
                press_.gainDb = std::clamp(press_.gainDb, kEqGainMin, kEqGainMax);
                const Press p = press_;
                model_->update([p, qMode](EqSettings &s) {
                    s.on = true;
                    if (p.band == kLowCutKnob) {
                        s.lowCutOn = true;
                        s.lowCutHz = std::clamp(std::exp(p.freqLog), kEqFreqMin, kEqFreqMax);
                        return;
                    }
                    EqBand &b = s.bands[(std::size_t)p.band];
                    b.on = true;
                    b.freqHz = std::exp(p.freqLog);
                    b.q = std::exp(p.qLog);
                    if (!qMode) b.gainDb = p.gainDb;
                });
                break;
            }
            default:
                press_.inside = press_.rect.pointInside(where);
                break;
        }
        invalid();
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseUp(VSTGUI::CPoint &where, const VSTGUI::CButtonState &) override {
        if (!open_ || model_ == nullptr || press_.kind == Hit::kNone) return VSTGUI::kMouseEventHandled;
        const Press press = press_;
        press_ = Press{};
        switch (press.kind) {
            case Hit::kKnob:
            case Hit::kPlot:
                model_->endGesture();
                break;
            default:
                if (press.rect.pointInside(where)) Fire(press.kind, press.band);
                break;
        }
        invalid();
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseExited(VSTGUI::CPoint &, const VSTGUI::CButtonState &) override {
        if (hoverKnob_) { hoverKnob_.reset(); invalid(); }
        return VSTGUI::kMouseEventHandled;
    }

    VSTGUI::CMouseEventResult onMouseCancel() override {
        if (press_.kind == Hit::kKnob || press_.kind == Hit::kPlot) model_->endGesture();
        press_ = Press{};
        invalid();
        return VSTGUI::kMouseEventHandled;
    }

    // Every wheel over the panel ends here (never under it, on the plugin's
    // knobs): the plot turns it into the nearest band's Q, a knob into its
    // value, anywhere else it is simply swallowed. Shift = 6x finer.
    void onMouseWheelEvent(VSTGUI::MouseWheelEvent &event) override {
        if (!open_ || model_ == nullptr) return;
        event.consumed = true;
        const double deltaY = WheelNotches(event) * 3.0; // in mac scrolling points
        if (deltaY == 0.0) return;
        const VSTGUI::CPoint where = event.mousePosition;
        if (!wheelTarget_) {
            for (const KnobHit &k : knobHits_) {
                VSTGUI::CRect hit = k.rect;
                hit.inset(-6.0, -6.0);
                if (!hit.pointInside(where)) continue;
                wheelTarget_ = WheelTarget{true, k.band, k.param};
                BeginKnobGesture(k.band);
                break;
            }
            if (!wheelTarget_ && plot_.pointInside(where)) {
                const int band = NearestBand(Grid(), VSTGUI::CPoint(where.x - plot_.left, where.y - plot_.top));
                // The LOW CUT has no Q (fixed 36 dB/oct): nothing to turn.
                if (band == kLowCutKnob) return;
                wheelTarget_ = WheelTarget{false, band, 0};
                model_->beginGesture(band);
            }
            if (!wheelTarget_) return;
        }
        wheelLastMs_ = SteadyNowMs();
        const double fine = event.modifiers.has(VSTGUI::ModifierKey::Shift) ? 6.0 : 1.0;
        const WheelTarget target = *wheelTarget_;
        if (target.knob) {
            const double delta = deltaY / (240.0 * 3.0) / (fine * 2.0);
            model_->update([target, delta](EqSettings &s) {
                KnobApply(target.band, target.param, std::clamp(KnobNormalized(target.band, target.param, s) + delta, 0.0, 1.0), s);
            });
        } else {
            const double logSpan = std::log(kEqQMax) - std::log(kEqQMin);
            const double factor = std::exp(deltaY * logSpan / 900.0 / fine);
            model_->update([target, factor](EqSettings &s) { s.bands[(std::size_t)target.band].q *= factor; });
        }
        invalid();
    }

    CLASS_METHODS(EqView, VSTGUI::CView)

private:
    struct Hit {
        enum Kind { kNone, kPower, kReset, kAnalyzerIn, kAnalyzerOut, kCopy, kPaste, kUndo, kRedo, kClose, kDbRange, kBandPower, kLowCutPower, kPlot, kKnob };
        Kind kind = kNone;
        VSTGUI::CRect rect;
        bool enabled = true;
        int index = -1;
    };
    struct KnobHit {
        int band;  // -1 = the output GAIN knob, -2 = the LOW CUT's frequency
        int param; // 0 freq, 1 gain, 2 q; kEqLfoBand also 3 speed, 4 depth (EQ-level values)
        VSTGUI::CRect rect;
    };
    static constexpr int kOutputGainKnob = -1;
    static constexpr int kLowCutKnob = -2;
    static constexpr int kSpeedParam = 3, kDepthParam = 4;
    static bool IsLfoParam(int param) { return param == kSpeedParam || param == kDepthParam; }
    struct KnobRef {
        int band;
        int param;
        bool operator==(const KnobRef &o) const { return band == o.band && param == o.param; }
        bool operator!=(const KnobRef &o) const { return !(*this == o); }
    };
    struct Press {
        Hit::Kind kind = Hit::kNone;
        int band = -1;
        int param = 0;
        VSTGUI::CRect rect;
        bool inside = false;
        bool moved = false;
        bool qMode = false;
        VSTGUI::CPoint start;
        double lastX = 0.0, lastY = 0.0;
        double knobStart = 0.0;
        double freqLog = 0.0, gainDb = 0.0, qLog = 0.0;
    };
    struct WheelTarget {
        bool knob;
        int band;
        int param;
    };

    const VSTGUI::CColor &C(wintheme::EqColor c) const { return T.eqc(c); }

    const Hit *HitAt(const VSTGUI::CPoint &where) const {
        for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
            if (it->rect.pointInside(where)) return &*it;
        }
        return nullptr;
    }
    bool PressedButton(Hit::Kind kind, int index = -1) const {
        return press_.kind == kind && press_.band == index && press_.inside;
    }
    EqGrid Grid() const { return EqGrid{plot_.getWidth(), plot_.getHeight(), model_->dbRange}; }

    void Fire(Hit::Kind kind, int index) {
        switch (kind) {
            case Hit::kPower: model_->togglePower(); break;
            case Hit::kReset: model_->resetAll(); break;
            case Hit::kAnalyzerIn: model_->toggleAnalyzerIn(); break;
            case Hit::kAnalyzerOut: model_->toggleAnalyzerOut(); break;
            case Hit::kCopy: model_->copyToClipboard(); break;
            case Hit::kPaste: model_->pasteFromClipboard(); break;
            case Hit::kUndo: model_->undo(); break;
            case Hit::kRedo: model_->redo(); break;
            case Hit::kClose: model_->close(); break;
            case Hit::kDbRange: model_->cycleDbRange(); break;
            case Hit::kBandPower: model_->toggleBand(index); break;
            case Hit::kLowCutPower: model_->toggleLowCut(); break;
            default: break;
        }
    }

    // ---- Knob law: freq and Q are LOG over their ranges, gain linear.
    static double LogUnit(double value, double lo, double hi) { return (std::log(value) - std::log(lo)) / (std::log(hi) - std::log(lo)); }
    static double LogValue(double n, double lo, double hi) { return std::exp(std::log(lo) + n * (std::log(hi) - std::log(lo))); }
    static double Normalized(int param, const EqBand &b) {
        switch (param) {
            case 0: return LogUnit(b.freqHz, kEqFreqMin, kEqFreqMax);
            case 1: return (b.gainDb - kEqGainMin) / (kEqGainMax - kEqGainMin);
            default: return LogUnit(b.q, kEqQMin, kEqQMax);
        }
    }
    static void ApplyNormalized(int param, double n, EqBand &b) {
        switch (param) {
            case 0: b.freqHz = LogValue(n, kEqFreqMin, kEqFreqMax); break;
            case 1: b.gainDb = kEqGainMin + n * (kEqGainMax - kEqGainMin); break;
            default: b.q = LogValue(n, kEqQMin, kEqQMax); break;
        }
    }
    // A knob hit: a band's parameter, the LFO's SPEED / DEPTH (linear 0..100),
    // the output gain (kOutputGainKnob, linear over +-12 dB) or the LOW CUT's
    // frequency (kLowCutKnob, the bands' log law).
    static double KnobNormalized(int band, int param, const EqSettings &s) {
        if (band == kOutputGainKnob) return (s.gainDb - kEqOutGainMin) / (kEqOutGainMax - kEqOutGainMin);
        if (band == kLowCutKnob) return LogUnit(s.lowCutHz, kEqFreqMin, kEqFreqMax);
        if (param == kSpeedParam) return s.lfoSpeed / 100.0;
        if (param == kDepthParam) return s.lfoDepth / 100.0;
        return Normalized(param, s.bands[(std::size_t)band]);
    }
    static void KnobApply(int band, int param, double n, EqSettings &s) {
        if (band == kOutputGainKnob) s.gainDb = kEqOutGainMin + n * (kEqOutGainMax - kEqOutGainMin);
        else if (band == kLowCutKnob) s.lowCutHz = LogValue(n, kEqFreqMin, kEqFreqMax);
        else if (param == kSpeedParam) s.lfoSpeed = (int)std::lround(n * 100.0);
        else if (param == kDepthParam) s.lfoDepth = (int)std::lround(n * 100.0);
        else ApplyNormalized(param, n, s.bands[(std::size_t)band]);
    }
    void BeginKnobGesture(int band) {
        if (band == kOutputGainKnob) model_->beginGesture(std::nullopt, true);
        else if (band == kLowCutKnob) model_->beginGesture(std::nullopt, false, true);
        else model_->beginGesture(band);
    }

    // A handle rides on the summed curve's offset: its band gain plus the
    // output gain (while the EQ is ON), so the whole picture moves together.
    // The graph's handles: the LOW CUT (`kLowCutKnob`, numbered 1) at its
    // frequency on the output gain's line (no gain of its own), then the
    // bands 0..3 (numbered 2..5).
    VSTGUI::CPoint HandlePoint(const EqGrid &grid, const EqSettings &s, int band) const {
        const double output = s.on ? s.gainDb : 0.0;
        double hz = s.lowCutHz, db = output;
        if (band != kLowCutKnob) {
            const EqBand &b = s.bands[(std::size_t)band];
            hz = b.freqHz;
            db += b.on ? b.gainDb : 0.0;
        }
        return VSTGUI::CPoint(std::clamp(grid.X(hz), 4.0, grid.width - 4.0),
                              std::clamp(grid.Y(db), 4.0, grid.height - 4.0));
    }
    // The nearest graph handle: a band, or kLowCutKnob.
    int NearestBand(const EqGrid &grid, const VSTGUI::CPoint &local) const {
        int best = 0;
        double bestDistance = 1e300;
        for (int band = kLowCutKnob; band < kEqBands; ++band) {
            if (band == kOutputGainKnob) continue;
            const VSTGUI::CPoint p = HandlePoint(grid, model_->settings(), band);
            const double d = std::hypot(p.x - local.x, p.y - local.y);
            if (d < bestDistance) { bestDistance = d; best = band; }
        }
        return best;
    }

    // ---- Chrome
    VSTGUI::SharedPointer<VSTGUI::CFontDesc> ButtonFont() const { return SystemSemibold(layout_.buttonFontSize); }
    double TextWidth(VSTGUI::CDrawContext *context, const std::string &text, VSTGUI::SharedPointer<VSTGUI::CFontDesc> font) const {
        context->setFont(font);
        return context->getStringWidth(text.c_str());
    }
    // One button: fill + 1pt inside border, dimmed to 0.35 when disabled;
    // active or held = the accent pair. Returns the label colour.
    VSTGUI::CColor DrawButtonChrome(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, bool enabled, bool lit) const {
        VSTGUI::CColor bg = lit ? C(wintheme::EqColor::accentBg) : C(wintheme::EqColor::topbarButtonBg);
        VSTGUI::CColor border = lit ? C(wintheme::EqColor::accentBg) : C(wintheme::EqColor::topbarButtonBorder);
        const VSTGUI::CColor text = lit ? C(wintheme::EqColor::accentFg) : C(wintheme::EqColor::topbarButtonText);
        if (!enabled) { bg = Fade(bg, 0.35); border = Fade(border, 0.35); }
        FillRound(context, rect, T.topbarButtonRadius, bg);
        if (border.alpha > 0) StrokeRound(context, rect, T.topbarButtonRadius, border, 1.0);
        return enabled ? text : Fade(text, 0.35);
    }
    void DrawTextButton(VSTGUI::CDrawContext *context, const VSTGUI::CRect &rect, const std::string &label,
                        bool enabled, Hit::Kind kind, bool active = false, int index = -1,
                        VSTGUI::SharedPointer<VSTGUI::CFontDesc> font = nullptr) {
        const VSTGUI::CColor text = DrawButtonChrome(context, rect, enabled, active || PressedButton(kind, index));
        DrawChipText(context, label, rect, font ? font : ButtonFont(), text);
        hits_.push_back(Hit{kind, rect, enabled, index});
    }
    // SF "power": an open ring with a bar through the gap.
    static void DrawPowerGlyph(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box, const VSTGUI::CColor &color, double width) {
        auto path = VSTGUI::owned(context->createGraphicsPath());
        if (path == nullptr) return;
        VSTGUI::CRect ring = box;
        ring.inset(width / 2.0, width / 2.0);
        path->addArc(ring, -55.0, 235.0, true);
        const double cx = box.left + box.getWidth() / 2.0;
        path->beginSubpath(VSTGUI::CPoint(cx, box.top));
        path->addLine(VSTGUI::CPoint(cx, box.top + box.getHeight() * 0.48));
        context->setFrameColor(color);
        context->setLineWidth(width);
        context->setLineStyle(VSTGUI::CLineStyle(VSTGUI::CLineStyle::kLineCapRound));
        context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
        context->setLineStyle(VSTGUI::kLineSolid);
    }
    static void DrawCloseGlyph(VSTGUI::CDrawContext *context, const VSTGUI::CRect &box, const VSTGUI::CColor &color) {
        context->setFrameColor(color);
        context->setLineWidth(1.8);
        context->setLineStyle(VSTGUI::CLineStyle(VSTGUI::CLineStyle::kLineCapRound));
        context->drawLine(VSTGUI::CPoint(box.left, box.top), VSTGUI::CPoint(box.right, box.bottom));
        context->drawLine(VSTGUI::CPoint(box.left, box.bottom), VSTGUI::CPoint(box.right, box.top));
        context->setLineStyle(VSTGUI::kLineSolid);
    }

    // ---- Top bar
    void DrawTopBar(VSTGUI::CDrawContext *context, const VSTGUI::CRect &bar) {
        const double h = layout_.buttonHeight;
        const double y = bar.top + std::round((bar.getHeight() - h) / 2.0);
        const double gap = layout_.buttonGap;
        const double pad = layout_.buttonPadding;
        const auto font = ButtonFont();
        const EqSettings &s = model_->settings();
        double x = bar.left + layout_.sideMargin;
        {
            const VSTGUI::CRect rect(x, y, x + 12.0 + pad * 2.0, y + h);
            const VSTGUI::CColor text = DrawButtonChrome(context, rect, true, s.on || PressedButton(Hit::kPower));
            DrawPowerGlyph(context, VSTGUI::CRect(rect.left + pad, rect.top + (h - 12.0) / 2.0, rect.left + pad + 12.0, rect.top + (h + 12.0) / 2.0), text, 2.0);
            hits_.push_back(Hit{Hit::kPower, rect, true});
            x = rect.right + gap;
        }
        {
            const double w = std::ceil(TextWidth(context, "Reset", font)) + pad * 2.0;
            const VSTGUI::CRect rect(x, y, x + w, y + h);
            DrawTextButton(context, rect, "Reset", !model_->isDefault(), Hit::kReset);
            x = rect.right + gap;
        }
        {
            x += gap * 1.5;
            const double w = std::ceil(TextWidth(context, "Analyzer", font));
            context->setFont(font);
            context->setFontColor(C(wintheme::EqColor::topbarButtonText));
            context->drawString("Analyzer", VSTGUI::CRect(x, y, x + w, y + h), VSTGUI::kLeftText);
            x += w + gap;
        }
        {
            const double w = std::ceil(TextWidth(context, "In", font)) + pad * 2.0;
            const VSTGUI::CRect rect(x, y, x + w, y + h);
            DrawTextButton(context, rect, "In", true, Hit::kAnalyzerIn, model_->analyzerIn());
            x = rect.right + gap;
        }
        {
            const double w = std::ceil(TextWidth(context, "Out", font)) + pad * 2.0;
            const VSTGUI::CRect rect(x, y, x + w, y + h);
            DrawTextButton(context, rect, "Out", true, Hit::kAnalyzerOut, model_->analyzerOut());
            x = rect.right + gap;
        }
        // Right side: Copy, Paste, undo, redo, Close.
        double right = bar.right - layout_.sideMargin;
        {
            const std::string label = "Close";
            const double w = 8.0 + 5.0 + std::ceil(TextWidth(context, label, font)) + pad * 2.0;
            const VSTGUI::CRect rect(right - w, y, right, y + h);
            const VSTGUI::CColor text = DrawButtonChrome(context, rect, true, PressedButton(Hit::kClose));
            DrawCloseGlyph(context, VSTGUI::CRect(rect.left + pad, rect.top + (h - 8.0) / 2.0, rect.left + pad + 8.0, rect.top + (h + 8.0) / 2.0), text);
            DrawChipText(context, label, VSTGUI::CRect(rect.left + pad + 13.0, rect.top, rect.right - pad, rect.bottom), font, text);
            hits_.push_back(Hit{Hit::kClose, rect, true});
            right = rect.left - gap;
        }
        for (int i = 1; i >= 0; --i) {
            const bool back = i == 0;
            const bool enabled = back ? model_->canUndo() : model_->canRedo();
            const VSTGUI::CRect rect(right - (12.0 + pad * 2.0), y, right, y + h);
            const VSTGUI::CColor text = DrawButtonChrome(context, rect, enabled, PressedButton(back ? Hit::kUndo : Hit::kRedo));
            const VSTGUI::CRect box(rect.left + pad, rect.top + (h - 11.0) / 2.0, rect.left + pad + 12.0, rect.top + (h + 11.0) / 2.0);
            DrawUturnArrow(context, box, back, text, 1.6);
            hits_.push_back(Hit{back ? Hit::kUndo : Hit::kRedo, rect, enabled});
            right = rect.left - gap;
        }
        right -= gap * 1.5;
        {
            const double w = std::ceil(TextWidth(context, "Paste", font)) + pad * 2.0;
            const VSTGUI::CRect rect(right - w, y, right, y + h);
            DrawTextButton(context, rect, "Paste", model_->canPaste(), Hit::kPaste);
            right = rect.left - gap;
        }
        {
            const double w = std::ceil(TextWidth(context, "Copy", font)) + pad * 2.0;
            const VSTGUI::CRect rect(right - w, y, right, y + h);
            DrawTextButton(context, rect, "Copy", true, Hit::kCopy);
            right = rect.left - gap;
        }
        if (!model_->title.empty()) {
            context->setFont(font);
            context->setFontColor(C(wintheme::EqColor::graphText));
            context->drawString(model_->title.c_str(), VSTGUI::CRect(bar.left, y, bar.right, y + h), VSTGUI::kCenterText);
        }
    }

    // ---- Graph
    void DrawGraph(VSTGUI::CDrawContext *context, const VSTGUI::CRect &graph) {
        const EqGrid grid = Grid();
        const EqSettings &s = model_->settings();
        const VSTGUI::CRect plot = plot_;
        context->setFillColor(Opaque(C(wintheme::EqColor::graphBg)));
        context->drawRect(graph, VSTGUI::kDrawFilled);

        // Grid: minor lines at half the grid colour, labeled ones full, the 0 dB line its own.
        {
            auto minor = VSTGUI::owned(context->createGraphicsPath());
            auto major = VSTGUI::owned(context->createGraphicsPath());
            if (minor != nullptr && major != nullptr) {
                for (double hz : EqGrid::MinorHz()) {
                    const double x = plot.left + std::round(grid.X(hz)) + 0.5;
                    minor->beginSubpath(VSTGUI::CPoint(x, plot.top));
                    minor->addLine(VSTGUI::CPoint(x, plot.bottom));
                }
                for (double db : grid.DbLines()) {
                    const double y = plot.top + std::round(grid.Y(db)) + 0.5;
                    minor->beginSubpath(VSTGUI::CPoint(plot.left, y));
                    minor->addLine(VSTGUI::CPoint(plot.right, y));
                }
                for (double hz : EqGrid::LabeledHz()) {
                    const double x = plot.left + std::round(grid.X(hz)) + 0.5;
                    major->beginSubpath(VSTGUI::CPoint(x, plot.top));
                    major->addLine(VSTGUI::CPoint(x, plot.bottom));
                }
                context->setLineWidth(1.0);
                context->setFrameColor(Fade(C(wintheme::EqColor::graphGrid), 0.5));
                context->drawGraphicsPath(minor, VSTGUI::CDrawContext::kPathStroked);
                context->setFrameColor(C(wintheme::EqColor::graphGrid));
                context->drawGraphicsPath(major, VSTGUI::CDrawContext::kPathStroked);
            }
            const double zeroY = plot.top + std::round(grid.Y(0.0)) + 0.5;
            context->setFrameColor(C(wintheme::EqColor::zeroLine));
            context->setLineWidth(1.0);
            context->drawLine(VSTGUI::CPoint(plot.left, zeroY), VSTGUI::CPoint(plot.right, zeroY));
            context->setFont(SystemNormal(8.5));
            context->setFontColor(C(wintheme::EqColor::graphText));
            const auto &labeled = EqGrid::LabeledHz();
            for (std::size_t i = 0; i + 1 < labeled.size(); ++i) {
                const double x = plot.left + grid.X(labeled[i]) + 3.0;
                context->drawString(EqGrid::Label(labeled[i]).c_str(),
                                    VSTGUI::CRect(x, plot.bottom - 13.0, x + 40.0, plot.bottom - 1.0), VSTGUI::kLeftText);
            }
        }

        // Sample the curves every 2 pt.
        const double step = 2.0;
        const int count = (int)(grid.width / step) + 1;
        std::vector<double> xs((std::size_t)count + 1);
        for (int i = 0; i <= count; ++i) xs[(std::size_t)i] = i * step;

        // Analyzer washes: 0 dBFS at the top, kFloorDb at the bottom.
        const auto wash = [&](EqAnalyzer::Point point, const VSTGUI::CColor &color) {
            const std::vector<double> dbs = model_->analyzer().Curve(point, grid, xs, model_->sampleRate);
            if (dbs.empty()) return;
            auto path = VSTGUI::owned(context->createGraphicsPath());
            if (path == nullptr) return;
            path->beginSubpath(VSTGUI::CPoint(plot.left, plot.bottom));
            for (std::size_t i = 0; i < xs.size(); ++i) {
                path->addLine(VSTGUI::CPoint(plot.left + xs[i], plot.top + (-dbs[i] / EqAnalyzer::kFloorDb) * grid.height));
            }
            path->addLine(VSTGUI::CPoint(plot.left + xs.back(), plot.bottom));
            path->closeSubpath();
            context->setFillColor(color);
            context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathFilled);
        };
        if (model_->analyzerIn()) wash(EqAnalyzer::kInput, C(wintheme::EqColor::analyzerIn));
        if (model_->analyzerOut()) wash(EqAnalyzer::kOutput, C(wintheme::EqColor::analyzerOut));

        // Per-band thin curves, then the summed curve with its wash to 0 dB.
        // Band 3 is drawn where the LFO has it right now (the handle stays on the knob).
        const double rate = model_->sampleRate;
        const double lfo = s.lfoDepth > 0 ? model_->lfoOctaves : 0.0;
        if (s.on && s.lowCutOn) {
            auto path = VSTGUI::owned(context->createGraphicsPath());
            if (path != nullptr) {
                for (std::size_t i = 0; i < xs.size(); ++i) {
                    const VSTGUI::CPoint p(plot.left + xs[i], plot.top + grid.Y(EqLowCutDb(s, grid.Hz(xs[i]), rate)));
                    if (i == 0) path->beginSubpath(p); else path->addLine(p);
                }
                context->setFrameColor(C(wintheme::EqColor::bandCurve));
                context->setLineWidth(1.0);
                context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
            }
        }
        if (s.on) {
            for (int band = 0; band < kEqBands; ++band) {
                const EqBand &b = s.bands[(std::size_t)band];
                if (!b.on || b.gainDb == 0.0) continue;
                auto path = VSTGUI::owned(context->createGraphicsPath());
                if (path == nullptr) continue;
                for (std::size_t i = 0; i < xs.size(); ++i) {
                    const VSTGUI::CPoint p(plot.left + xs[i], plot.top + grid.Y(EqBandDb(s, band, grid.Hz(xs[i]), rate, lfo)));
                    if (i == 0) path->beginSubpath(p); else path->addLine(p);
                }
                context->setFrameColor(C(wintheme::EqColor::bandCurve));
                context->setLineWidth(1.0);
                context->drawGraphicsPath(path, VSTGUI::CDrawContext::kPathStroked);
            }
        }
        {
            std::vector<double> total(xs.size());
            for (std::size_t i = 0; i < xs.size(); ++i) total[i] = plot.top + grid.Y(EqTotalDb(s, grid.Hz(xs[i]), rate, lfo));
            auto fill = VSTGUI::owned(context->createGraphicsPath());
            auto line = VSTGUI::owned(context->createGraphicsPath());
            if (fill != nullptr && line != nullptr) {
                const double zero = plot.top + grid.Y(0.0);
                fill->beginSubpath(VSTGUI::CPoint(plot.left, zero));
                for (std::size_t i = 0; i < xs.size(); ++i) fill->addLine(VSTGUI::CPoint(plot.left + xs[i], total[i]));
                fill->addLine(VSTGUI::CPoint(plot.left + xs.back(), zero));
                fill->closeSubpath();
                context->setFillColor(C(wintheme::EqColor::curveFill));
                context->drawGraphicsPath(fill, VSTGUI::CDrawContext::kPathFilled);
                for (std::size_t i = 0; i < xs.size(); ++i) {
                    const VSTGUI::CPoint p(plot.left + xs[i], total[i]);
                    if (i == 0) line->beginSubpath(p); else line->addLine(p);
                }
                context->setFrameColor(s.on ? C(wintheme::EqColor::curve) : Fade(C(wintheme::EqColor::curve), 0.4));
                context->setLineWidth(1.0);
                context->setLineStyle(VSTGUI::CLineStyle(VSTGUI::CLineStyle::kLineCapButt, VSTGUI::CLineStyle::kLineJoinRound));
                context->drawGraphicsPath(line, VSTGUI::CDrawContext::kPathStroked);
                context->setLineStyle(VSTGUI::kLineSolid);
            }
        }

        // Handles + their numbers: the LOW CUT (1), then the bands (2..5).
        for (int band = kLowCutKnob; band < kEqBands; ++band) {
            if (band == kOutputGainKnob) continue;
            const bool lowCut = band == kLowCutKnob;
            const VSTGUI::CPoint p = HandlePoint(grid, s, band);
            const VSTGUI::CPoint c(plot.left + p.x, plot.top + p.y);
            const bool active = lowCut ? model_->activeLowCut() : model_->activeBand() && *model_->activeBand() == band;
            const bool lit = (lowCut ? s.lowCutOn : s.bands[(std::size_t)band].on) && s.on;
            VSTGUI::CColor fill = active ? C(wintheme::EqColor::nodeActive) : lit ? C(wintheme::EqColor::node) : C(wintheme::EqColor::nodeOff);
            if (!lit) fill = Fade(fill, 0.55);
            const VSTGUI::CRect dot(c.x - 4.5, c.y - 4.5, c.x + 4.5, c.y + 4.5);
            context->setFillColor(fill);
            context->drawEllipse(dot, VSTGUI::kDrawFilled);
            VSTGUI::CRect ring = dot;
            ring.inset(0.5, 0.5);
            context->setFrameColor(C(wintheme::EqColor::graphBg));
            context->setLineWidth(1.0);
            context->drawEllipse(ring, VSTGUI::kDrawStroked);
            context->setFont(SystemBold(8.0));
            context->setFontColor(lit ? C(wintheme::EqColor::graphText) : Fade(C(wintheme::EqColor::graphText), 0.55));
            context->drawString(std::to_string(lowCut ? 1 : band + 2).c_str(), VSTGUI::CRect(c.x - 10.0, c.y - 17.0, c.x + 10.0, c.y - 5.0), VSTGUI::kCenterText);
        }

        // dB ruler, right of the plot.
        {
            const VSTGUI::CRect ruler(plot.right, plot.top, graph.right, plot.bottom);
            context->setFillColor(Opaque(C(wintheme::EqColor::graphBg)));
            context->drawRect(ruler, VSTGUI::kDrawFilled);
            context->setFont(SystemSemibold(8.0));
            context->setFontColor(C(wintheme::EqColor::graphText));
            context->drawString("dB", VSTGUI::CRect(ruler.left + 4.0, ruler.top + 3.0, ruler.right, ruler.top + 13.0), VSTGUI::kLeftText);
            context->setFont(SystemNormal(8.5));
            std::vector<double> lines = grid.DbLines();
            lines.push_back(0.0);
            for (double db : lines) {
                char text[8];
                if (db == 0.0) std::snprintf(text, sizeof(text), "0");
                else std::snprintf(text, sizeof(text), "%s%d", db > 0.0 ? "+" : "", (int)db);
                const double y = plot.top + grid.Y(db);
                context->drawString(text, VSTGUI::CRect(ruler.left + 4.0, y - 5.0, ruler.right, y + 5.0), VSTGUI::kLeftText);
            }
        }

        // Readout (bottom-right of the plot, above the frequency labels): the
        // dragged band / output gain, else the hovered or last clicked knob.
        // An LFO knob under the pointer / being dragged reads out as the LFO,
        // not as its band.
        std::optional<KnobRef> target;
        if (hoverKnob_ && IsLfoParam(hoverKnob_->param) && model_->activeBand().value_or(hoverKnob_->band) == hoverKnob_->band) {
            target = hoverKnob_;
        } else if (model_->activeBand()) {
            target = KnobRef{*model_->activeBand(), 1};
        } else if (model_->activeGain()) {
            target = KnobRef{kOutputGainKnob, 1};
        } else if (model_->activeLowCut()) {
            target = KnobRef{kLowCutKnob, 0};
        } else {
            target = hoverKnob_;
        }
        if (target) {
            std::string text;
            if (target->band == kOutputGainKnob) {
                text = "GAIN   " + EqGrid::ReadoutDb(s.gainDb);
            } else if (target->band == kLowCutKnob) {
                text = "LOW CUT   " + EqGrid::ReadoutHz(s.lowCutHz) + "   36 dB/oct";
            } else if (IsLfoParam(target->param)) {
                text = "LFO   speed " + std::to_string(s.lfoSpeed) + "   depth " + std::to_string(s.lfoDepth);
            } else {
                const EqBand &b = s.bands[(std::size_t)target->band];
                text = EqGrid::ReadoutHz(b.freqHz) + "   " + EqGrid::ReadoutDb(b.gainDb) + "   " + EqGrid::ReadoutQ(b.q);
            }
            context->setFont(SystemNormal(10.0));
            context->setFontColor(C(wintheme::EqColor::infoText));
            context->drawString(text.c_str(), VSTGUI::CRect(plot.right - 308.0, plot.bottom - 32.0, plot.right - 8.0, plot.bottom - 18.0), VSTGUI::kRightText);
        }

        // "20dB" chip, top-right of the plot: cycles the display range (48 wide, the label padded).
        {
            const VSTGUI::CRect rect(plot.right - 52.0, plot.top + 6.0, plot.right - 4.0, plot.top + 26.0);
            char text[12];
            std::snprintf(text, sizeof(text), "%ddB", (int)model_->dbRange);
            DrawTextButton(context, rect, text, true, Hit::kDbRange, false, -1, SystemSemibold(8.0));
        }
        // The plot itself, under every chip (hits are searched topmost last).
        hits_.insert(hits_.begin(), Hit{Hit::kPlot, plot, true});
    }

    // ---- Band strip: the LOW CUT column on the left, four band columns, the
    // output GAIN column at the right end. The LFO band's column is wider by
    // its two extra knobs (SPEED / DEPTH), the others share what is left.
    void DrawBandStrip(VSTGUI::CDrawContext *context, const VSTGUI::CRect &strip) {
        const EqSettings &s = model_->settings();
        context->setFillColor(Opaque(C(wintheme::EqColor::bandBg)));
        context->drawRect(strip, VSTGUI::kDrawFilled);
        const double knob = layout_.knobSize;
        const double lfoExtra = 2.0 * (knob + 14.0);
        const double columnW =
            std::max(strip.getWidth() - layout_.lowCutColumnWidth - layout_.gainColumnWidth - lfoExtra, 1.0) / kEqBands;
        {
            // mac lowCutColumn: power (18) + the frequency knob, 14 apart, centred; "low cut" over the knob.
            const bool dim = !(s.lowCutOn && s.on);
            const double left = strip.left + (layout_.lowCutColumnWidth - (18.0 + 14.0 + knob)) / 2.0;
            const double top = strip.top + 26.0;
            const VSTGUI::CRect rect(left, top + 3.0, left + 18.0, top + 21.0);
            const VSTGUI::CColor text = DrawButtonChrome(context, rect, true, s.lowCutOn || PressedButton(Hit::kLowCutPower));
            DrawPowerGlyph(context, VSTGUI::CRect(rect.left + 4.5, rect.top + 4.5, rect.right - 4.5, rect.bottom - 4.5), text, 1.6);
            hits_.push_back(Hit{Hit::kLowCutPower, rect, true});
            const double x = left + 18.0 + 14.0;
            const VSTGUI::CRect dial(x, top, x + knob, top + knob);
            if (dim) context->setGlobalAlpha(0.45f);
            DrawKnob(context, dial, KnobNormalized(kLowCutKnob, 0, s));
            context->setFont(SystemSemibold(8.0));
            context->setFontColor(C(wintheme::EqColor::knobLabel));
            context->drawString("freq.", VSTGUI::CRect(x - 10.0, top + knob + 3.0, x + knob + 10.0, top + knob + 14.0), VSTGUI::kCenterText);
            if (dim) context->setGlobalAlpha(1.0f);
            DrawChipText(context, "low cut", VSTGUI::CRect(x - 30.0, top - 15.0, x + knob + 30.0, top - 4.0), SystemSemibold(8.5), C(wintheme::EqColor::bandTitle), 0.6);
            knobHits_.push_back(KnobHit{kLowCutKnob, 0, dial});
        }
        {
            // mac gainColumn: one knob centred in its column, "output" over it, dim while the EQ is OFF.
            const double x = strip.right - layout_.gainColumnWidth + (layout_.gainColumnWidth - knob) / 2.0;
            const double top = strip.top + 26.0;
            const VSTGUI::CRect dial(x, top, x + knob, top + knob);
            if (!s.on) context->setGlobalAlpha(0.45f);
            DrawKnob(context, dial, KnobNormalized(kOutputGainKnob, 1, s));
            context->setFont(SystemSemibold(8.0));
            context->setFontColor(C(wintheme::EqColor::knobLabel));
            context->drawString("gain", VSTGUI::CRect(x - 10.0, top + knob + 3.0, x + knob + 10.0, top + knob + 14.0), VSTGUI::kCenterText);
            DrawChipText(context, "output", VSTGUI::CRect(x - 30.0, top - 15.0, x + knob + 30.0, top - 4.0), SystemSemibold(8.5), C(wintheme::EqColor::bandTitle), 0.6);
            if (!s.on) context->setGlobalAlpha(1.0f);
            knobHits_.push_back(KnobHit{kOutputGainKnob, 1, dial});
        }
        // mac bandColumn: power (18) + 3 knobs (5 on the LFO band), 14 apart, centred; 26 below the top.
        double columnLeft = strip.left + layout_.lowCutColumnWidth;
        for (int band = 0; band < kEqBands; ++band) {
            const EqBand &b = s.bands[(std::size_t)band];
            const bool dim = !(b.on && s.on);
            const bool lfoBand = band == kEqLfoBand;
            const double width = lfoBand ? columnW + lfoExtra : columnW;
            const double groupW = 18.0 + 14.0 + knob * 3.0 + 14.0 * 2.0 + (lfoBand ? lfoExtra : 0.0);
            const double left = columnLeft + (width - groupW) / 2.0;
            columnLeft += width;
            const double top = strip.top + 26.0;
            {
                const VSTGUI::CRect rect(left, top + 3.0, left + 18.0, top + 21.0);
                const VSTGUI::CColor text = DrawButtonChrome(context, rect, true, b.on || PressedButton(Hit::kBandPower, band));
                DrawPowerGlyph(context, VSTGUI::CRect(rect.left + 4.5, rect.top + 4.5, rect.right - 4.5, rect.bottom - 4.5), text, 1.6);
                hits_.push_back(Hit{Hit::kBandPower, rect, true, band});
            }
            static const char *const kLabels[5] = {"freq.", "gain", "Q", "speed", "depth"};
            for (int param = 0; param < (lfoBand ? 5 : 3); ++param) {
                const double x = left + 18.0 + 14.0 + param * (knob + 14.0);
                const VSTGUI::CRect dial(x, top, x + knob, top + knob);
                if (dim) context->setGlobalAlpha(0.45f);
                DrawKnob(context, dial, KnobNormalized(band, param, s), IsLfoParam(param));
                context->setFont(SystemSemibold(8.0));
                context->setFontColor(C(wintheme::EqColor::knobLabel));
                context->drawString(kLabels[param], VSTGUI::CRect(x - 10.0, top + knob + 3.0, x + knob + 10.0, top + knob + 14.0), VSTGUI::kCenterText);
                if (param == 1) {
                    // The title hangs over the GAIN knob.
                    context->setFont(SystemSemibold(8.5));
                    context->setFontColor(C(wintheme::EqColor::bandTitle));
                    DrawChipText(context, EqSettings::KindTitle(band), VSTGUI::CRect(x - 30.0, top - 15.0, x + knob + 30.0, top - 4.0), SystemSemibold(8.5), C(wintheme::EqColor::bandTitle), 0.6);
                }
                if (dim) context->setGlobalAlpha(1.0f);
                knobHits_.push_back(KnobHit{band, param, dial});
            }
        }
    }

    // mac EqKnob: body circle, 2 pt ring border inside, dial pointer. The
    // LFO knobs have their own body / pointer colours, same ring.
    void DrawKnob(VSTGUI::CDrawContext *context, const VSTGUI::CRect &dial, double normalized, bool lfo = false) const {
        const double size = dial.getWidth();
        const VSTGUI::CPoint center(dial.left + size / 2.0, dial.top + size / 2.0);
        context->setFillColor(C(lfo ? wintheme::EqColor::lfoKnobBody : wintheme::EqColor::knobBody));
        context->drawEllipse(dial, VSTGUI::kDrawFilled);
        VSTGUI::CRect ring = dial;
        ring.inset(1.0, 1.0);
        context->setFrameColor(C(wintheme::EqColor::knobRing));
        context->setLineWidth(2.0);
        context->drawEllipse(ring, VSTGUI::kDrawStroked);
        const double degrees = -140.0 + 280.0 * std::clamp(normalized, 0.0, 1.0);
        VSTGUI::CDrawContext::Transform rotation(*context, VSTGUI::CGraphicsTransform().rotate(degrees, center));
        const VSTGUI::CRect pointer(center.x - 0.8, dial.top + 3.5, center.x + 0.8, dial.top + 3.5 + size * 0.28);
        FillRound(context, pointer, 0.8, C(lfo ? wintheme::EqColor::lfoKnobDial : wintheme::EqColor::knobDial));
    }

    EqModel *model_;
    EqLayout layout_;
    bool open_ = false;
    std::vector<Hit> hits_;
    std::vector<KnobHit> knobHits_;
    VSTGUI::CRect plot_;
    Press press_;
    std::optional<WheelTarget> wheelTarget_;
    std::optional<KnobRef> hoverKnob_; // knob under the pointer / last clicked (band or kOutputGainKnob, param)
    double wheelLastMs_ = 0.0;
    bool lastCanPaste_ = false;
};

} // namespace winui
} // namespace vst3
} // namespace oxo
