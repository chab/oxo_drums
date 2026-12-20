// geist_track_export: one engine of FXpansion Geist .geist presets -> Oxo
// Drums TRACK files (.oxdtrack), in batch.
//
//   geist_track_export [-o <tracks folder>] [--engine <1..8> | --all-engines]
//                      [--track <1..4>] [--no-consolidate] [--factory <folder>]
//                      [--force] <file.geist | folder>...
//
// The plugin's path, step for step, through the plugin's own DocumentHost:
//  1. Browser right-click "Import into Track N" on a .geist =
//     OxoDrumsDocumentEngine::LoadTrack (XML branch): ConvertGeistEngine(xml,
//     <file's folder>, source, target) -> DocumentHost::LoadEngine (the
//     destination keeps its MIDI channel / level, mute / solo off, samples
//     resolved against $LIBRARY + the file's folder) on a FRESH instance.
//  2. "Save track as..." = DocumentHost::EncodeEngineJSON(target, <tracks
//     folder>, consolidate, name) (persist point, "<name>.samples" beside
//     the file), written to PresetLibrary.saveFileURL's name.
// The track name = the Geist file's stem (what the user would type).
// Defaults: Geist engine 1 into track 1, $LIBRARY/User/Tracks,
// consolidated, an existing file is skipped (--force replaces it).
//
// --all-engines: every NON-EMPTY engine of each preset, one track each;
// a single one is named like the file, several "<stem>-1", "<stem>-2"...
// --factory <Factory folder>: FACTORY content — samples are looked up ONLY
// under <Factory>/Samples (by relative path, then by name), refs are
// written `$FACTORY/...`, never consolidated.

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "../../DrumsCore/GeistSampleLocator.hpp"
#include "../../OxoDrumsAudioUnit/DSP/OxoDrumsDocumentHost.hpp"

namespace {

namespace fs = std::filesystem;

// PresetLibrary.sanitizedTypedName (Shared/SampleStore.swift).
std::string SanitizedTypedName(const std::string &raw) {
    std::string folded = raw;
    for (char &c : folded) if (c == '/' || c == ':') c = '-';
    const std::size_t first = folded.find_first_not_of(" \t\r\n");
    const std::size_t last = folded.find_last_not_of(" \t\r\n");
    folded = first == std::string::npos ? std::string() : folded.substr(first, last - first + 1);
    if (!folded.empty() && folded[0] == '.') folded[0] = '-';
    return folded;
}

// PresetLibrary.encodedFileStem (Shared/SampleStore.swift).
std::string EncodedFileStem(const std::string &name) {
    static const std::string allowed = " -_()[]{}.,;!'&+=@#$^~";
    std::string stem;
    for (unsigned char c : name) {
        if (c > 127 || std::isalnum(c) || allowed.find((char)c) != std::string::npos) {
            stem.push_back((char)c);
        } else {
            char escaped[4];
            std::snprintf(escaped, sizeof(escaped), "%%%02X", c);
            stem += escaped;
        }
    }
    return (!stem.empty() && stem[0] == '.') ? "%2E" + stem.substr(1) : stem;
}

// Data.write(to:options: .atomic).
bool WriteFileAtomic(const fs::path &path, const std::string &text) {
    const fs::path temp = path.string() + ".tmp";
    {
        std::ofstream out(temp, std::ios::out | std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        out.write(text.data(), (std::streamsize)text.size());
        if (!out.good()) return false;
    }
    std::error_code ec;
    fs::rename(temp, path, ec);
    if (ec) fs::remove(temp, ec);
    return !ec;
}

int Usage() {
    std::fprintf(stderr,
                 "usage: geist_track_export [-o <tracks folder>] [--engine <1..8> | --all-engines] [--track <1..%d>]\n"
                 "                          [--no-consolidate] [--factory <Factory folder>] [--force]\n"
                 "                          <file.geist | folder>...\n",
                 oxo::drums::kEngineCount);
    return 2;
}

enum class Outcome { kWritten, kWrittenMissing, kSkipped, kFailed };

struct ExportOptions {
    fs::path outFolder;
    int target = 0;
    bool consolidate = true;
    bool force = false;
    fs::path factory; // empty = user content
};

// ConvertGeistEngine for FACTORY content: the only search root is
// <Factory>/Samples, also the base of relative paths (never the Geist
// file's folder nor the working directory).
std::optional<oxo::drums::EngineDoc> ConvertFactoryEngine(const std::string &xml, const std::string &samples,
                                                          int source, int target, oxo::geist::ImportReport &report) {
    const std::optional<oxo::geist::XmlNode> root = oxo::geist::ParseXml(xml);
    if (!root || oxo::geist::KindOf(*root) != oxo::geist::GeistFileKind::kPreset) return std::nullopt;
    const std::vector<const oxo::geist::XmlNode *> engines = root->Children("Engine");
    if (source < 0 || (std::size_t)source >= engines.size()) return std::nullopt;
    oxo::geist::SampleLocator locator({samples});
    oxo::geist::ImportOptions options;
    options.samplesRoot = samples;
    options.readFile = locator.MakeReader();
    options.resolvePath = locator.MakeResolver();
    oxo::drums::EngineDoc engine = oxo::geist::ImportEngine(*engines[(std::size_t)source], target, options, report);
    oxo::drums::SanitizeEngine(engine);
    return engine;
}

Outcome ExportOne(const fs::path &input, const std::string &xml, int source, const std::string &name,
                  const ExportOptions &opts) {
    const std::string inputPath = input.string();
    const fs::path output = opts.outFolder / (EncodedFileStem(name) + "." + "oxdtrack");
    if (!opts.force && fs::exists(output)) {
        std::fprintf(stderr, "%s: exists, skipped (--force replaces)\n", output.string().c_str());
        return Outcome::kSkipped;
    }

    // 1. Import into Track N (OxoDrumsDocumentEngine::LoadTrack, XML branch).
    const std::string folder = input.parent_path().string();
    const int target = opts.target;
    oxo::geist::ImportReport report;
    std::optional<oxo::drums::EngineDoc> engine =
        opts.factory.empty() ? oxo::geist::ConvertGeistEngine(xml, folder, source, target, report)
                             : ConvertFactoryEngine(xml, (opts.factory / "Samples").string(), source, target, report);
    if (!engine) {
        std::fprintf(stderr, "%s: no engine %d\n", inputPath.c_str(), source + 1);
        return Outcome::kFailed;
    }
    std::vector<std::string> missing = report.missingSamples;
    missing.insert(missing.end(), report.unsupportedSamples.begin(), report.unsupportedSamples.end());
    auto host = std::make_unique<oxo::drums::DocumentHost>(); // a fresh instance
    if (!opts.factory.empty()) host->SetFactoryFolder(opts.factory.string());
    const oxo::drums::DocumentHost::LoadResult result = host->LoadEngine(std::move(*engine), target, folder, missing);
    if (result.status != oxo::drums::DecodeStatus::kSuccess) {
        std::fprintf(stderr, "%s: load failed (%d)\n", inputPath.c_str(), (int)result.status);
        return Outcome::kFailed;
    }
    missing = host->MissingSamples();

    // 2. Save track as... (DrumsEngineBridge.hostedSaveTrackFile).
    std::error_code ec;
    fs::create_directories(opts.outFolder, ec);
    const std::string json = host->EncodeEngineJSON(target, opts.outFolder.string(), opts.consolidate, name,
                                                    /*withSwing*/ false); // Geist's swing is not imported
    if (json.empty() || !WriteFileAtomic(output, json)) {
        std::fprintf(stderr, "%s: cannot write\n", output.string().c_str());
        return Outcome::kFailed;
    }
    std::fprintf(stderr, "%s -> %s (pads %d, patterns %d)\n", input.filename().string().c_str(),
                 output.filename().string().c_str(), report.padsImported, report.patternsImported);
    for (const std::string &file : missing) std::fprintf(stderr, "  missing: %s\n", file.c_str());
    return missing.empty() ? Outcome::kWritten : Outcome::kWrittenMissing;
}

// One preset file: engine `source`, or every non-empty one (`source` < 0).
std::vector<Outcome> ExportFile(const fs::path &input, int source, const ExportOptions &opts) {
    const std::string inputPath = input.string();
    const std::optional<std::vector<std::uint8_t>> bytes = oxo::geist::ReadFileBytes(inputPath);
    if (!bytes) {
        std::fprintf(stderr, "%s: cannot read\n", inputPath.c_str());
        return {Outcome::kFailed};
    }
    const std::string xml(bytes->begin(), bytes->end());
    // The Browser's menu greys out an engine without a sample.
    const nlohmann::json engines = oxo::geist::GeistEngineListOf(xml);
    if (engines.empty()) {
        std::fprintf(stderr, "%s: not a Geist preset\n", inputPath.c_str());
        return {Outcome::kFailed};
    }
    std::vector<int> sources;
    if (source >= 0) {
        if ((std::size_t)source >= engines.size() || engines[(std::size_t)source].value("empty", true)) {
            std::fprintf(stderr, "%s: engine %d is empty, skipped\n", inputPath.c_str(), source + 1);
            return {Outcome::kSkipped};
        }
        sources.push_back(source);
    } else {
        for (std::size_t i = 0; i < engines.size(); ++i) {
            if (!engines[i].value("empty", true)) sources.push_back((int)i);
        }
        if (sources.empty()) {
            std::fprintf(stderr, "%s: every engine is empty, skipped\n", inputPath.c_str());
            return {Outcome::kSkipped};
        }
    }
    const std::string stem = SanitizedTypedName(input.stem().string());
    std::vector<Outcome> outcomes;
    for (std::size_t i = 0; i < sources.size(); ++i) {
        const std::string name = sources.size() == 1 ? stem : stem + "-" + std::to_string(i + 1);
        outcomes.push_back(ExportOne(input, xml, sources[i], name, opts));
    }
    return outcomes;
}

} // namespace

int main(int argc, char **argv) {
    ExportOptions opts;
    int source = 0;
    bool allEngines = false;
    std::vector<fs::path> inputs;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-o" && i + 1 < argc) opts.outFolder = argv[++i];
        else if (arg == "--engine" && i + 1 < argc) source = std::atoi(argv[++i]) - 1;
        else if (arg == "--all-engines") allEngines = true;
        else if (arg == "--track" && i + 1 < argc) opts.target = std::atoi(argv[++i]) - 1;
        else if (arg == "--no-consolidate") opts.consolidate = false;
        else if (arg == "--factory" && i + 1 < argc) opts.factory = argv[++i];
        else if (arg == "--force") opts.force = true;
        else if (arg.size() > 1 && arg[0] == '-') return Usage();
        else inputs.emplace_back(arg);
    }
    if (inputs.empty() || source < 0 || opts.target < 0 || opts.target >= oxo::drums::kEngineCount) return Usage();
    if (allEngines) source = -1;
    if (!opts.factory.empty()) {
        std::error_code ec;
        opts.factory = fs::weakly_canonical(fs::absolute(opts.factory), ec);
        if (!fs::is_directory(opts.factory / "Samples", ec)) {
            std::fprintf(stderr, "%s: no Samples folder\n", opts.factory.string().c_str());
            return 2;
        }
        opts.consolidate = false; // factory documents share $FACTORY/Samples
    }
    if (opts.outFolder.empty()) {
        const std::string data = oxo::drums::DefaultDataFolder();
        if (data.empty()) {
            std::fprintf(stderr, "no library folder, pass -o\n");
            return 2;
        }
        opts.outFolder = fs::path(data) / oxo::drums::kUserFolder / "Tracks";
    }
    opts.outFolder = fs::absolute(opts.outFolder);

    // A folder = its .geist files (not recursive), in name order.
    std::vector<fs::path> files;
    for (const fs::path &input : inputs) {
        std::error_code ec;
        if (fs::is_directory(input, ec)) {
            std::vector<fs::path> found;
            for (const fs::directory_entry &entry : fs::directory_iterator(input, ec)) {
                if (entry.is_regular_file(ec) && entry.path().extension() == ".geist") found.push_back(entry.path());
            }
            std::sort(found.begin(), found.end());
            files.insert(files.end(), found.begin(), found.end());
        } else {
            files.push_back(input);
        }
    }

    int written = 0, withMissing = 0, skipped = 0, failed = 0;
    for (const fs::path &file : files) {
        for (const Outcome outcome : ExportFile(fs::absolute(file), source, opts)) {
            switch (outcome) {
                case Outcome::kWritten: ++written; break;
                case Outcome::kWrittenMissing: ++written; ++withMissing; break;
                case Outcome::kSkipped: ++skipped; break;
                case Outcome::kFailed: ++failed; break;
            }
        }
    }
    std::fprintf(stderr, "%d written (%d with missing samples), %d skipped, %d failed -> %s\n", written, withMissing,
                 skipped, failed, opts.outFolder.string().c_str());
    return failed > 0 ? 1 : withMissing > 0 ? 3 : 0;
}
