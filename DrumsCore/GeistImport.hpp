#pragma once

// FXpansion Geist (1 / 2) -> Oxo Drums document import. Three Geist files,
// plain XML with sparse attributes (a missing attribute = Geist's default,
// which the old full-attribute .geistpad files spell out):
//
//   .geistpad    <root><Pad .../></root>                       -> PadDoc
//   .geistkit    <root><Pad/> x16</root>                         -> KitDoc
//   .geist       <root><Engine/> x8 ...</root> (the whole plugin) -> PresetDoc
//
// What maps (v1, deliberately approximate where Geist's laws are unknown —
// every approximation is a note in the ImportReport so the user can hear
// and correct):
//   Pad: PadName, pad Gain x layer VoiceGain x layer mixer (LayerGain, else
//   Gain: Geist 2 writes that fader twice) -> LEVEL / sample GAIN (cubic
//   fader law, 0.7937 = unity, verified against Geist 3's own dB readout),
//   Pan, Mute / Solo, CutMode -> choke group (ChokeGroupFromCutMode),
//   VEL>LEVEL = 100 (Geist's full velocity sensitivity).
//   Layers: "Velocity split" pads keep the ONE layer that plays at velocity
//   100; any other mode = every layer's audio in the round-robin set,
//   Layer0's settings. The kept layer: AudioFileName (relative to the Geist
//   library, `samplesRoot`) referenced, StartEnd markers -> trim, IsReversed
//   -> START/END swapped, Octave (+-4, clamped +-2) -> OCTAVE, CoarseTune
//   (+-12 st) -> COARSE, FineTune (+-100 cents, clamped +-50) -> FINE;
//   Envelope0 ADSR -> the amp ADSR knobs (normalized read as knob
//   position), PlaybackMode "One shot" -> ONE-SHOT. The FILTER is NOT
//   imported (Geist's LP / BP / HP types do not map onto the ladder): the
//   pad's filter stays OFF.
//   Engine: Name, EngineState.CurrentPattern, pads 0..15 (Geist 2's banks
//   B..D, pads 16..63, are dropped), StepPattern[0..15] -> patterns: name,
//   PatternSteps / TrackLength -> last step, Resolution "1/16" ("T" triplet,
//   "." dotted) -> resolution, Track N -> pad N, Step S<k> State ->
//   gate, Velocity -> velocity lane (absent = 127), CoarsePitch (0..1 =
//   -12..+12 st) -> PITCH lane, Shift (0..1 = -1..+1 step) -> SHIFT lane
//   (clamped +-90%), Repeats (0..1 = 1..8) -> REPEATS lane (clamped 4);
//   LinkToPrevious (tie) and per-pattern track Mute are dropped.
//   Preset: Geist engine N -> our engine N (8 each), Engine Mute / Solo ->
//   the engine's mute / solo, Engine Gain (mixer fader, same cubic law) ->
//   the engine LEVEL dB, MasterChannel Gain -> master output dB. Effects, aux sends, scenes,
//   song, swing templates, MIDI bindings: dropped.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "DrumsDocument.hpp"
#include "../EngineCore/SampleWaveCodec.hpp"
#include "GeistXml.hpp"

// Swift C++ interop (the AU appex imports the document engine, which
// includes this): the importer would otherwise emit thunks for these
// std::function-taking signatures and fail to link. C++-only.
#if defined(__clang__) && __has_attribute(availability)
#pragma clang attribute push (__attribute__((availability(swift, unavailable, message = "C++ only"))), apply_to = any(function, record))
#define OXO_SWIFT_CPP_ONLY_BEGIN 1
#endif

namespace oxo {
namespace geist {

using oxo::drums::EngineDoc;
using oxo::drums::KitDoc;
using oxo::drums::PadDoc;
using oxo::drums::PatternDoc;
using oxo::drums::PresetDoc;

// Reads a file's bytes, nullopt when it does not exist / cannot be read.
using FileReader = std::function<std::optional<std::vector<std::uint8_t>>(const std::string &path)>;
// The FILE a recorded path resolves to (the reader may find it elsewhere,
// e.g. by name under a root): what the document references. nullopt = none.
using PathResolver = std::function<std::optional<std::string>(const std::string &path)>;

struct ImportOptions {
    // Geist library root the relative AudioFileName paths hang from.
    std::string samplesRoot;
    FileReader readFile;
    // Optional. Absent: the path itself, when it is a file.
    PathResolver resolvePath;
};

struct ImportReport {
    std::vector<std::string> notes;
    // File names (no path), each once, in pad order: samples NOT FOUND on
    // disk, and samples found but in a format we cannot read (Geist's REX2
    // sliced loops, `.rx2`, are the usual case — one loop feeds many pads).
    std::vector<std::string> missingSamples;
    std::vector<std::string> unsupportedSamples;
    int padsImported = 0;
    int samplesEmbedded = 0;
    int samplesMissing = 0;
    int layersDropped = 0;
    int padsDropped = 0;   // Geist 2 pads 16..63
    int enginesDropped = 0;
    int patternsImported = 0;

    void Note(const std::string &text) { notes.push_back(text); }
    static void AddOnce(std::vector<std::string> &list, const std::string &name) {
        if (std::find(list.begin(), list.end(), name) == list.end()) list.push_back(name);
    }
};

namespace detail {

inline double Attr(const XmlNode &node, const char *name, double fallback) {
    const std::string *value = node.Attribute(name);
    if (value == nullptr) return fallback;
    try { return std::stod(*value); } catch (...) { return fallback; }
}

inline int AttrInt(const XmlNode &node, const char *name, int fallback) {
    const std::string *value = node.Attribute(name);
    if (value == nullptr) return fallback;
    try { return std::stoi(*value); } catch (...) { return fallback; }
}

inline bool AttrBool(const XmlNode &node, const char *name, bool fallback) {
    const std::string *value = node.Attribute(name);
    if (value == nullptr) return fallback;
    return *value == "true" || *value == "1";
}

inline std::string FixedString(const XmlNode &node, const char *name) {
    const XmlNode *child = node.Child("FixedString", name);
    if (child == nullptr) child = node.Child("VFixedString_64", name);
    if (child == nullptr) child = node.Child("VString", name);
    return child != nullptr ? child->AttributeOr("string", "") : "";
}

inline int Round(double value) { return (int)std::lround(value); }

// Geist fader: 0.793701 (= 0.5^(1/3)) is the default and reads as unity;
// assumed cubic, so amplitude = 2 * v^3 (+6 dB at full travel).
inline constexpr double kGeistUnityGain = 0.793701;
inline double FaderAmplitude(double value) {
    if (value < 0.0) value = 0.0;
    return 2.0 * value * value * value;
}

inline double AmplitudeToDb(double amplitude) {
    return amplitude > 1.0e-6 ? 20.0 * std::log10(amplitude) : -120.0;
}

// Trailing integer of "Group 3" / "Choke3" / "3"; 0 when none.
inline int TrailingInt(const std::string &text) {
    std::size_t end = text.size();
    while (end > 0 && (text[end - 1] == ' ')) --end;
    std::size_t start = end;
    while (start > 0 && text[start - 1] >= '0' && text[start - 1] <= '9') --start;
    if (start == end) return 0;
    try { return std::stoi(text.substr(start, end - start)); } catch (...) { return 0; }
}

inline std::string Basename(const std::string &path) {
    const std::size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

inline std::string Stem(const std::string &fileName) {
    const std::size_t dot = fileName.find_last_of('.');
    return dot == std::string::npos ? fileName : fileName.substr(0, dot);
}

inline bool IsAbsolutePath(const std::string &path) {
    return !path.empty() && (path[0] == '/' || (path.size() > 1 && path[1] == ':'));
}

inline std::string JoinPath(const std::string &root, const std::string &relative) {
    if (root.empty()) return relative;
    const char last = root[root.size() - 1];
    return (last == '/' || last == '\\') ? root + relative : root + "/" + relative;
}

// "1/16" -> 16, "1/16T" -> 216 (triplet), "1/16." -> 116 (dotted).
inline int ResolutionFromGeist(const std::string &text, int fallback) {
    const std::size_t slash = text.find('/');
    if (slash == std::string::npos) return fallback;
    std::string rest = text.substr(slash + 1);
    int modifier = 0;
    if (!rest.empty() && (rest.back() == 'T' || rest.back() == 't')) { modifier = 200; rest.pop_back(); }
    else if (!rest.empty() && rest.back() == '.') { modifier = 100; rest.pop_back(); }
    try {
        const int base = std::stoi(rest);
        return base >= 1 && base <= 64 ? base + modifier : fallback;
    } catch (...) {
        return fallback;
    }
}

// Loads the layer's audio (relative to the library root unless absolute)
// into the slot as an embedded blob, with its trim from the markers.
// A layer's audio file read and embedded as a WAV blob (AIFF converted);
// nullopt = missing / unreadable, reported. `sourceFileName` is filled
// whenever the layer names a file.
struct LayerAudio {
    std::vector<std::uint8_t> wav;
    oxo::sampler::DecodedWaveSample decoded;
    std::string path; // the file read (the layer REFERENCES it: the Geist library stays the source)
};

inline std::optional<LayerAudio> ReadLayerAudio(const std::string &fileName, const ImportOptions &options,
                                                ImportReport &report, const std::string &padLabel,
                                                const std::string &sourceFileName) {
    const std::string path = IsAbsolutePath(fileName) ? fileName : JoinPath(options.samplesRoot, fileName);
    std::optional<std::vector<std::uint8_t>> bytes;
    if (options.readFile) bytes = options.readFile(path);
    if (!bytes) {
        ++report.samplesMissing;
        ImportReport::AddOnce(report.missingSamples, sourceFileName);
        report.Note(padLabel + ": sample not found: " + path);
        return std::nullopt;
    }
    LayerAudio audio;
    std::optional<oxo::sampler::DecodedWaveSample> decoded =
        oxo::sampler::SampleWaveCodec::Decode(bytes->data(), bytes->size());
    if (decoded) {
        audio.wav = std::move(*bytes); // a WAV is embedded AS-IS, the source's rate and depth
    } else if ((decoded = oxo::sampler::SampleWaveCodec::DecodeAiff(bytes->data(), bytes->size()))) {
        // AIFF: converted to a float WAV at the source's rate (the document
        // format is WAV-only; float keeps every source depth exactly).
        audio.wav = oxo::sampler::SampleWaveCodec::WavData(decoded->samples, decoded->sampleRate, decoded->channels);
        report.Note(padLabel + ": AIFF converted to WAV (" + sourceFileName + ")");
    } else {
        ++report.samplesMissing;
        ImportReport::AddOnce(report.unsupportedSamples, sourceFileName);
        report.Note(padLabel + ": not a WAV / AIFF file Oxo Drums can read (" + sourceFileName + ")");
        return std::nullopt;
    }
    audio.decoded = std::move(*decoded);
    if (options.resolvePath) {
        audio.path = options.resolvePath(path).value_or(std::string());
    } else if (oxo::drums::FileExists(path)) {
        audio.path = path;
    }
    ++report.samplesEmbedded;
    return audio;
}

// The layer's audio becomes the document's: the blob in memory, the file
// as the reference (a test's injected reader hands bytes for paths that
// are not files: those stay unbacked).
inline void AdoptLayerAudio(LayerAudio &audio, std::vector<std::uint8_t> &data, std::string &path, std::string &hash) {
    data = std::move(audio.wav);
    path = std::move(audio.path);
    hash = oxo::drums::Blake2b128Hex(data);
}

inline void ImportLayerAudio(const XmlNode &layer, const ImportOptions &options, ImportReport &report,
                             const std::string &padLabel, oxo::sampler::SamplePresetSlotDoc &slot) {
    const std::string fileName = layer.AttributeOr("AudioFileName", "");
    if (fileName.empty()) return;
    slot.samplePath.clear();
    slot.sourceFileName = Basename(fileName);
    slot.displayFileName = Stem(slot.sourceFileName);
    std::optional<LayerAudio> audio = ReadLayerAudio(fileName, options, report, padLabel, slot.sourceFileName);
    if (!audio) return;
    AdoptLayerAudio(*audio, slot.sampleData, slot.samplePath, slot.sampleHash);
    const int frames = audio->decoded.FrameCount();
    slot.sampleLengthSmpl = frames;
    slot.sampleStartSmpl = 0;
    slot.sampleEndSmpl = frames;
    if (const XmlNode *markers = layer.Child("AudioFileMarkers", "StartEndMarkers")) {
        const int start = oxo::sampler::ClampInt(AttrInt(*markers, "StartSample", 0), 0, frames);
        const int end = oxo::sampler::ClampInt(AttrInt(*markers, "EndSample", frames), 0, frames);
        if (end > start) {
            slot.sampleStartSmpl = start;
            slot.sampleEndSmpl = end;
        }
    }
}

// Layers 1.. of a multi-layer pad: their AUDIO joins the slot's round-robin
// set (SamplePresetSlotDoc::sampleLayers); their settings are Layer0's.
// Geist's "Random" mode plays as round-robin too (the only selector so far).
inline void ImportRoundRobinLayer(const XmlNode &layer, const ImportOptions &options, ImportReport &report,
                                  const std::string &padLabel, oxo::sampler::SamplePresetSlotDoc &slot) {
    const std::string fileName = layer.AttributeOr("AudioFileName", "");
    if (fileName.empty() || (int)slot.sampleLayers.size() >= oxo::sampler::kMaxSampleLayers - 1) return;
    oxo::sampler::SampleLayerDoc doc;
    doc.sourceFileName = Basename(fileName);
    doc.displayFileName = Stem(doc.sourceFileName);
    doc.sampleID = "geist-layer-" + std::to_string(slot.sampleLayers.size() + 1) + "-" + doc.sourceFileName;
    std::optional<LayerAudio> audio = ReadLayerAudio(fileName, options, report, padLabel, doc.sourceFileName);
    if (!audio) return;
    AdoptLayerAudio(*audio, doc.sampleData, doc.samplePath, doc.sampleHash);
    slot.sampleLayers.push_back(std::move(doc));
}

inline void ImportLayerSynth(const XmlNode &layer, ImportReport &report, const std::string &padLabel,
                             oxo::sampler::SamplePresetSlotDoc &slot) {
    if (AttrBool(layer, "IsReversed", false)) {
        slot.sampleStartPm = 1000;
        slot.sampleEndPm = 0;
    }
    // Tuning, ONE Geist attribute -> ONE knob (no folding across them): every
    // attribute is 0..1 with 0.5 = centre. Octave +-4 -> OCTAVE (+-2, clamped),
    // CoarseTune +-12 st -> COARSE, FineTune +-100 cents -> FINE (+-50, clamped).
    const int octave = Round((Attr(layer, "Octave", 0.5) - 0.5) * 8.0);
    slot.octave = oxo::sampler::ClampInt(octave, -2, 2);
    if (slot.octave != octave) report.Note(padLabel + ": Octave " + std::to_string(octave) + " clamped to " + std::to_string(slot.octave));
    slot.coarse = oxo::sampler::ClampInt(Round((Attr(layer, "CoarseTune", 0.5) - 0.5) * 24.0), -12, 12);
    const int fine = Round((Attr(layer, "FineTune", 0.5) - 0.5) * 200.0);
    slot.fine = oxo::sampler::ClampInt(fine, -50, 50);
    if (slot.fine != fine) report.Note(padLabel + ": FineTune " + std::to_string(fine) + " cents clamped to " + std::to_string(slot.fine));

    // Filter: NOT imported (Geist's LP / BP / HP types and its drive do not
    // map onto the ladder); the pad's filter stays OFF.
    if (Attr(layer, "FilterActive", 0.0) >= 0.5) report.Note(padLabel + ": Geist filter not imported (filter OFF)");

    // Amp envelope: Envelope0 Param0..3 = A D S R normalized. Read as knob
    // positions (Geist's time laws are unknown).
    if (layer.AttributeOr("EnvelopeType0", "ADSR") == "ADSR") {
        slot.envAttack = oxo::sampler::ClampInt(Round(Attr(layer, "Envelope0Param0", 0.0) * 100.0), 0, 100);
        slot.envDecay = oxo::sampler::ClampInt(Round(Attr(layer, "Envelope0Param1", 0.5) * 100.0), 0, 100);
        slot.envSustain = oxo::sampler::ClampInt(Round(Attr(layer, "Envelope0Param2", 1.0) * 100.0), 0, 100);
        slot.envRelease = oxo::sampler::ClampInt(Round(Attr(layer, "Envelope0Param3", 0.5) * 100.0), 0, 100);
    }
    // PlaybackMode "One shot" (Geist's default) = our ONE-SHOT (ENV1 out,
    // note-off ignored); anything else (gated / looped modes) plays through
    // the amp envelope.
    const std::string playback = layer.AttributeOr("PlaybackMode", "One shot");
    slot.oneShot = playback == "One shot";
    if (!slot.oneShot) report.Note(padLabel + ": PlaybackMode '" + playback + "' played through the amp envelope");
}

// Geist's Choke menu (a layer's CutMode = what the layer is "choked by",
// Geist 2 manual, Choke mode) onto our choke groups, which are SYMMETRIC
// (the pads of a group cut each other) and per engine:
//   "Engine group 1, 2"            -> 1, 2
//   "Global group 1, 2"            -> 3, 4 (ours never cross engines)
//   "Pad type" (any pad of the same row of 4) -> 5..8, one per row
//   "Self + Other" / "By other pads" (any other pad of the engine) -> 9,
//     shared by every pad with one of these modes
//   "Not cut" / "Self" / "Pad" (choked by itself only) -> none
inline constexpr int kChokeGlobalGroupBase = 2;
inline constexpr int kChokeRowGroupBase = 4;
inline constexpr int kChokeEngineWideGroup = 9;
inline constexpr int kGeistPadsPerRow = 4;

inline int ChokeGroupFromCutMode(const std::string &mode, int padIndex) {
    const auto startsWith = [&mode](const char *prefix) { return mode.rfind(prefix, 0) == 0; };
    if (startsWith("Engine group")) return oxo::sampler::ClampInt(TrailingInt(mode), 0, kChokeGlobalGroupBase);
    if (startsWith("Global group")) {
        const int group = oxo::sampler::ClampInt(TrailingInt(mode), 0, kChokeRowGroupBase - kChokeGlobalGroupBase);
        return group > 0 ? kChokeGlobalGroupBase + group : 0;
    }
    if (mode == "Pad type") return kChokeRowGroupBase + 1 + (padIndex % oxo::drums::kPadsPerEngine) / kGeistPadsPerRow;
    if (mode == "Self + Other" || mode == "By other pads") return kChokeEngineWideGroup;
    return 0;
}

// A "Velocity split" pad: the layer whose LayerVelocitySplit range
// (LowPoint..Highest) holds `velocity`, else Layer0.
inline std::size_t VelocitySplitLayer(const std::vector<const XmlNode *> &layers, int velocity) {
    for (std::size_t i = 0; i < layers.size(); ++i) {
        const XmlNode *split = layers[i]->Child("LayerVelocitySplit");
        if (split == nullptr) continue;
        if (velocity >= AttrInt(*split, "LowPoint", 0) && velocity <= AttrInt(*split, "Highest", 127)) return i;
    }
    return 0;
}

inline constexpr int kVelocitySplitPickVelocity = 100;

} // namespace detail

// One Geist <Pad> element -> a pad. `padIndex` sets the default key / name.
inline PadDoc ImportPad(const XmlNode &padNode, int padIndex, const ImportOptions &options, ImportReport &report) {
    PadDoc pad = oxo::drums::MakeDefaultPad(padIndex);
    const std::string padName = detail::FixedString(padNode, "PadName");
    const std::string label = "pad " + std::to_string(padIndex + 1) + (padName.empty() ? "" : " (" + padName + ")");
    if (!padName.empty()) pad.name = padName;
    oxo::sampler::SamplePresetSlotDoc &slot = pad.slot;

    slot.mute = detail::AttrBool(padNode, "Mute", false);
    slot.solo = detail::AttrBool(padNode, "Solo", false);
    slot.outputPan = oxo::sampler::ClampInt(detail::Round(detail::Attr(padNode, "Pan", 0.5) * 100.0), 0, 100);
    slot.chokeGroup = detail::ChokeGroupFromCutMode(padNode.AttributeOr("CutMode", "Self"), padIndex);
    slot.velToLevel = 100;

    const std::vector<const XmlNode *> layers = padNode.Children("Layer");
    double amplitude = detail::FaderAmplitude(detail::Attr(padNode, "Gain", detail::kGeistUnityGain));
    if (!layers.empty()) {
        const std::string mode = padNode.AttributeOr("PadMode", "Round robin");
        const bool velocitySplit = mode == "Velocity split";
        const std::size_t primary = velocitySplit ? detail::VelocitySplitLayer(layers, detail::kVelocitySplitPickVelocity) : 0;
        const XmlNode &layer = *layers[primary];
        if (velocitySplit && layers.size() > 1) {
            // VELOCITY SPLIT: no velocity layers here, the pad keeps the
            // layer a velocity-100 hit plays.
            report.layersDropped += (int)layers.size() - 1;
            report.Note(label + ": velocity split, kept Layer" + std::to_string(primary) + " (velocity "
                        + std::to_string(detail::kVelocitySplitPickVelocity) + ")");
        } else if (layers.size() > 1) {
            // ROUND-ROBIN: every layer's audio joins the set (up to
            // kMaxSampleLayers), the settings are Layer0's.
            const int kept = std::min((int)layers.size(), oxo::sampler::kMaxSampleLayers);
            report.layersDropped += (int)layers.size() - kept;
            report.Note(label + ": " + std::to_string(layers.size()) + " layers (" + mode + ") -> round-robin of "
                        + std::to_string(kept) + ", Layer0's settings" + (mode == "Round robin" ? "" : " (" + mode + " played as round-robin)"));
            for (std::size_t i = 1; i < layers.size(); ++i) {
                detail::ImportRoundRobinLayer(*layers[i], options, report, label, slot);
            }
        }
        // Layer-level chokes / mutes / pan fold into the pad's.
        if (detail::AttrBool(layer, "Mute", false)) slot.mute = true;
        if (const std::string *cut = layer.Attribute("CutMode")) {
            if (slot.chokeGroup == 0) slot.chokeGroup = detail::ChokeGroupFromCutMode(*cut, padIndex);
        }
        // The layer mixer fader: Geist 2 writes it twice (`Gain` and
        // `LayerGain`, always equal), Geist 3 as `LayerGain` only — counted
        // ONCE. `VoiceGain` = the pad edit page's Gain knob.
        amplitude *= detail::FaderAmplitude(
            detail::Attr(layer, "LayerGain", detail::Attr(layer, "Gain", detail::kGeistUnityGain)));
        amplitude *= detail::FaderAmplitude(detail::Attr(layer, "VoiceGain", detail::kGeistUnityGain));
        detail::ImportLayerAudio(layer, options, report, label, slot);
        detail::ImportLayerSynth(layer, report, label, slot);
        if (padName.empty()) {
            const std::string layerName = detail::FixedString(layer, "LayerName");
            if (!layerName.empty()) pad.name = layerName;
            else if (!slot.displayFileName.empty()) pad.name = slot.displayFileName;
        }
    }
    // Level: boosts go to the sample GAIN (+-12 dB), cuts to LEVEL.
    const double db = detail::AmplitudeToDb(amplitude);
    if (db > 0.05) {
        slot.sampleGainDb = oxo::sampler::ClampInt(detail::Round(db), 0, 12);
        slot.outputLevel = 100;
    } else {
        slot.outputLevel = oxo::sampler::ClampInt(detail::Round(100.0 * std::pow(10.0, db / 20.0)), 0, 100);
    }
    ++report.padsImported;
    return pad;
}

// <root><Pad/></root> (.geistpad).
inline std::optional<PadDoc> ImportPadFile(const XmlNode &root, const ImportOptions &options, ImportReport &report) {
    const XmlNode *padNode = root.tag == "Pad" ? &root : root.Child("Pad");
    if (padNode == nullptr) return std::nullopt;
    return ImportPad(*padNode, 0, options, report);
}

// <root><Pad/> x16</root> (.geistkit) or an <Engine>'s pads.
inline KitDoc ImportKitPads(const std::vector<const XmlNode *> &padNodes, const ImportOptions &options,
                            ImportReport &report) {
    KitDoc kit = oxo::drums::MakeDefaultKit();
    int index = 0;
    for (const XmlNode *padNode : padNodes) {
        if (index >= oxo::drums::kPadsPerEngine) {
            if (padNode->Child("Layer") != nullptr) ++report.padsDropped;
            ++index;
            continue;
        }
        kit.pads[(std::size_t)index] = ImportPad(*padNode, index, options, report);
        ++index;
    }
    if (report.padsDropped > 0) {
        report.Note(std::to_string(report.padsDropped) + " pad(s) beyond 16 dropped (Geist 2 banks B..D)");
    }
    return kit;
}

inline std::optional<KitDoc> ImportKitFile(const XmlNode &root, const ImportOptions &options, ImportReport &report) {
    const std::vector<const XmlNode *> pads = root.Children("Pad");
    if (pads.empty()) return std::nullopt;
    return ImportKitPads(pads, options, report);
}

// One <StepPattern> -> a pattern: Track N = pad N.
inline PatternDoc ImportPattern(const XmlNode &patternNode, int index, ImportReport &report) {
    PatternDoc pattern = oxo::drums::MakeDefaultPattern(index);
    const std::string name = detail::FixedString(patternNode, "PatternName");
    if (!name.empty()) pattern.name = name;
    pattern.resolution = detail::ResolutionFromGeist(patternNode.AttributeOr("Resolution", "1/16"), 16);
    const int patternSteps = oxo::sampler::ClampInt(detail::AttrInt(patternNode, "PatternSteps", 16), 1, oxo::drums::kStepCount);
    for (oxo::drums::PadLanesDoc &pad : pattern.pads) {
        for (oxo::drums::LaneDoc &lane : pad.lanes) lane.lastStep = patternSteps;
    }
    int linkedSteps = 0;
    int mutedTracks = 0;
    int clampedRepeats = 0;
    for (const XmlNode *track : patternNode.Children("Track")) {
        const int padIndex = detail::TrailingInt(track->AttributeOr("name", ""));
        if (padIndex < 0 || padIndex >= oxo::drums::kPadsPerEngine) continue;
        oxo::drums::PadLanesDoc &lanes = pattern.pads[(std::size_t)padIndex];
        const int trackLength = oxo::sampler::ClampInt(detail::AttrInt(*track, "TrackLength", patternSteps), 1, oxo::drums::kStepCount);
        for (oxo::drums::LaneDoc &lane : lanes.lanes) lane.lastStep = trackLength;
        if (detail::AttrBool(*track, "Mute", false)) ++mutedTracks;
        for (const XmlNode *step : track->Children("Step")) {
            const int stepIndex = detail::TrailingInt(step->AttributeOr("name", ""));
            if (stepIndex < 0 || stepIndex >= oxo::drums::kStepCount) continue;
            if (!detail::AttrBool(*step, "State", false)) continue;
            lanes.lanes[oxo::drums::kLaneGate].steps[(std::size_t)stepIndex] = 1;
            lanes.lanes[oxo::drums::kLaneVelocity].steps[(std::size_t)stepIndex] =
                oxo::sampler::ClampInt(detail::Round(detail::Attr(*step, "Velocity", 1.0) * 127.0), 0, 127);
            // COARSE PITCH: 0..1 = -12..+12 semitones (0.5 = 0). Ignore
            // out-of-range garbage (Geist 2 can write uninitialized floats on
            // corrupted steps).
            const double coarsePitch = detail::Attr(*step, "CoarsePitch", 0.5);
            if (coarsePitch >= 0.0 && coarsePitch <= 1.0) {
                lanes.lanes[oxo::drums::kLanePitch].steps[(std::size_t)stepIndex] =
                    oxo::sampler::ClampInt(detail::Round((coarsePitch - 0.5) * 24.0), -12, 12);
            }
            // SHIFT: 0..1 = -1..+1 step (0.5 = on the grid), ours stops at
            // +-90% of a step.
            const double shift = detail::Attr(*step, "Shift", 0.5);
            lanes.lanes[oxo::drums::kLaneShift].steps[(std::size_t)stepIndex] = oxo::sampler::ClampInt(
                detail::Round((shift - 0.5) * 200.0), -oxo::engine::kShiftStepMax, oxo::engine::kShiftStepMax);
            // REPEATS: 0..1 = 1..8 hits, ours stops at 4.
            const int repeats = 1 + oxo::sampler::ClampInt(detail::Round(detail::Attr(*step, "Repeats", 0.0) * 7.0), 0, 7);
            if (repeats > oxo::engine::kRepeatsMax) ++clampedRepeats;
            lanes.lanes[oxo::drums::kLaneRepeats].steps[(std::size_t)stepIndex] = std::min(repeats, oxo::engine::kRepeatsMax);
            if (detail::AttrBool(*step, "LinkToPrevious", false)) ++linkedSteps;
        }
    }
    if (clampedRepeats > 0) {
        report.Note(pattern.name + ": " + std::to_string(clampedRepeats) + " step(s) with more than "
                    + std::to_string(oxo::engine::kRepeatsMax) + " repeats played " + std::to_string(oxo::engine::kRepeatsMax)
                    + " times");
    }
    if (linkedSteps > 0) report.Note(pattern.name + ": " + std::to_string(linkedSteps) + " linked step(s) played as plain hits");
    if (mutedTracks > 0) report.Note(pattern.name + ": " + std::to_string(mutedTracks) + " per-pattern track mute(s) dropped");
    ++report.patternsImported;
    return pattern;
}

inline EngineDoc ImportEngine(const XmlNode &engineNode, int engineIndex, const ImportOptions &options,
                              ImportReport &report) {
    EngineDoc engine = oxo::drums::MakeDefaultEngine(engineIndex);
    const std::string name = engineNode.AttributeOr("Name", "");
    if (!name.empty() && name != "None") engine.name = name;
    engine.mute = detail::AttrBool(engineNode, "Mute", false);
    engine.solo = detail::AttrBool(engineNode, "Solo", false);
    // Engine mixer fader (0..1, 0.793701 = 0 dB, 1 = +6 dB) -> the ENGINE LEVEL knob.
    const double levelDb = detail::AmplitudeToDb(detail::FaderAmplitude(detail::Attr(engineNode, "Gain", detail::kGeistUnityGain)));
    engine.levelDb = oxo::sampler::ClampInt(detail::Round(levelDb), oxo::drums::kEngineLevelDbMin, oxo::drums::kEngineLevelDbMax);
    engine.kit = ImportKitPads(engineNode.Children("Pad"), options, report);
    engine.kit.name = engine.name;
    int index = 0;
    for (const XmlNode *patternNode : engineNode.Children("StepPattern")) {
        if (index >= oxo::drums::kPatternsPerEngine) {
            report.Note(engine.name + ": pattern " + std::to_string(index + 1) + " dropped (16 per engine)");
            ++index;
            continue;
        }
        engine.patterns[(std::size_t)index] = ImportPattern(*patternNode, index, report);
        ++index;
    }
    if (const XmlNode *state = engineNode.Child("EngineState")) {
        engine.currentPattern = oxo::sampler::ClampInt(detail::AttrInt(*state, "CurrentPattern", 0), 0,
                                                       oxo::drums::kPatternsPerEngine - 1);
    }
    return engine;
}

inline bool EngineHasSamples(const XmlNode &engineNode) {
    for (const XmlNode *pad : engineNode.Children("Pad")) {
        if (pad->Child("Layer") != nullptr) return true;
    }
    return false;
}

// <root><Engine/> x8 ...</root> (.geist): Geist engine N becomes our engine
// N (both have 8); engines without a sample stay at their default.
inline std::optional<PresetDoc> ImportPresetFile(const XmlNode &root, const ImportOptions &options,
                                                 ImportReport &report, const std::string &presetName = "") {
    const std::vector<const XmlNode *> engines = root.Children("Engine");
    if (engines.empty()) return std::nullopt;
    PresetDoc preset = oxo::drums::MakeDefaultPreset();
    if (!presetName.empty()) preset.name = presetName;
    int longestLastStep = 0;
    int target = 0;
    for (const XmlNode *engineNode : engines) {
        if (target >= oxo::drums::kEngineCount) {
            if (EngineHasSamples(*engineNode)) {
                ++report.enginesDropped;
                report.Note("engine '" + engineNode->AttributeOr("Name", "?") + "' dropped (Oxo Drums has " +
                            std::to_string(oxo::drums::kEngineCount) + " engines)");
            }
            continue;
        }
        if (EngineHasSamples(*engineNode)) {
            preset.engines[(std::size_t)target] = ImportEngine(*engineNode, target, options, report);
            const int importedPatterns =
                std::min((int)engineNode->Children("StepPattern").size(), oxo::drums::kPatternsPerEngine);
            for (int p = 0; p < importedPatterns; ++p) {
                for (const oxo::drums::PadLanesDoc &pad : preset.engines[(std::size_t)target].patterns[(std::size_t)p].pads) {
                    for (const oxo::drums::LaneDoc &lane : pad.lanes) {
                        if (lane.lastStep > longestLastStep) longestLastStep = lane.lastStep;
                    }
                }
            }
        }
        ++target;
    }
    if (longestLastStep > 0) {
        const double length = std::max((double)longestLastStep, (double)oxo::drums::kStepCount / oxo::drums::kSequencerZoomMax);
        preset.sequencerZoom = (double)oxo::drums::kStepCount / length;
        preset.sequencerCenter = length / 2.0;
    }
    if (const XmlNode *master = root.Child("MasterChannel")) {
        // Geist's unity master lands on OUR default (-6, MasterOutput.hpp):
        // a Geist kit plays at the level a fresh Oxo Drums preset does.
        const double db = detail::AmplitudeToDb(detail::FaderAmplitude(detail::Attr(*master, "Gain", detail::kGeistUnityGain)));
        preset.masterOutputDb = oxo::sampler::ClampInt(detail::Round(db) + oxo::drums::kDefaultMasterOutputDb,
                                                       oxo::drums::kMasterOutputDbMin, oxo::drums::kMasterOutputDbMax);
    }
    report.Note("effects, aux sends, scenes, song, swing templates and MIDI bindings are not imported");
    oxo::drums::SanitizePreset(preset);
    return preset;
}

// A .geist preset's engines for the Browser's "Import into Track N" menu
// (all of them — Geist has 8, Oxo Drums 4: any one goes into any track):
// [{"name" ("" = unnamed), "empty" (no pad has a sample layer; the patterns
// are not looked at)}], in file order.
inline nlohmann::json GeistEngineList(const XmlNode &root) {
    nlohmann::json list = nlohmann::json::array();
    for (const XmlNode *engineNode : root.Children("Engine")) {
        std::string name = engineNode->AttributeOr("Name", "");
        if (name == "None") name.clear();
        list.push_back({{"name", name}, {"empty", !EngineHasSamples(*engineNode)}});
    }
    return list;
}

enum class GeistFileKind { kPad, kKit, kPreset, kUnknown };

// From the root element's shape: a <Pad> alone = pad, only <Pad>s = kit,
// <Engine>s = preset.
inline GeistFileKind KindOf(const XmlNode &root) {
    if (!root.Children("Engine").empty()) return GeistFileKind::kPreset;
    const std::vector<const XmlNode *> pads = root.Children("Pad");
    if (pads.size() == 1 && root.children.size() == 1) return GeistFileKind::kPad;
    if (!pads.empty()) return GeistFileKind::kKit;
    if (root.tag == "Pad") return GeistFileKind::kPad;
    return GeistFileKind::kUnknown;
}

// A whole Geist file (its XML text) converted to the matching Oxo Drums
// document JSON: `.geist` -> preset (named `name`), `.geistkit` -> kit
// (named `name`), `.geistpad` -> pad. nullopt when the text is not a Geist
// pad / kit / preset; `kind` tells which document `json` holds.
struct GeistConversion {
    GeistFileKind kind = GeistFileKind::kUnknown;
    std::string json;
};

// The same conversion kept IN MEMORY (exactly one of the three set, per
// `kind`): the plugin loads this directly, so the audio just read is not
// dropped by the encoder and read again by the loader.
struct GeistDocument {
    GeistFileKind kind = GeistFileKind::kUnknown;
    std::optional<PresetDoc> preset;
    std::optional<KitDoc> kit;
    std::optional<PadDoc> pad;
};

inline std::optional<GeistDocument> ConvertGeistDocument(const std::string &xml, const std::string &name,
                                                         const ImportOptions &options, ImportReport &report) {
    const std::optional<XmlNode> root = ParseXml(xml);
    if (!root) return std::nullopt;
    GeistDocument out;
    out.kind = KindOf(*root);
    switch (out.kind) {
        case GeistFileKind::kPreset:
            out.preset = ImportPresetFile(*root, options, report, name);
            if (!out.preset) return std::nullopt;
            return out;
        case GeistFileKind::kKit:
            out.kit = ImportKitFile(*root, options, report);
            if (!out.kit) return std::nullopt;
            if (!name.empty()) out.kit->name = name;
            return out;
        case GeistFileKind::kPad:
            out.pad = ImportPadFile(*root, options, report);
            if (!out.pad) return std::nullopt;
            return out;
        default:
            return std::nullopt;
    }
}

inline GeistConversion EncodeGeistDocument(const GeistDocument &doc, int jsonIndent = -1) {
    GeistConversion out;
    out.kind = doc.kind;
    switch (doc.kind) {
        case GeistFileKind::kPreset: out.json = oxo::drums::EncodePreset(*doc.preset).dump(jsonIndent); break;
        case GeistFileKind::kKit: out.json = oxo::drums::EncodeKit(*doc.kit).dump(jsonIndent); break;
        case GeistFileKind::kPad: out.json = oxo::drums::EncodePad(*doc.pad).dump(jsonIndent); break;
        default: break;
    }
    return out;
}

inline std::optional<GeistConversion> ConvertGeistFile(const std::string &xml, const std::string &name,
                                                       const ImportOptions &options, ImportReport &report,
                                                       int jsonIndent = -1) {
    const std::optional<GeistDocument> doc = ConvertGeistDocument(xml, name, options, report);
    if (!doc) return std::nullopt;
    return EncodeGeistDocument(*doc, jsonIndent);
}

} // namespace geist
} // namespace oxo

#if defined(OXO_SWIFT_CPP_ONLY_BEGIN)
#pragma clang attribute pop
#undef OXO_SWIFT_CPP_ONLY_BEGIN
#endif
