// geist_import: FXpansion Geist .geist / .geistkit / .geistpad -> Oxo Drums
// .oxd / .oxdkit / .oxdpad.
//
//   geist_import <input> [-o <output>] [--samples <geist library root>] [--pretty]
//   geist_import <input> -o <output> --factory <Factory folder>
//
// The output defaults to the input's name with the Oxo Drums extension,
// next to the input. Relative AudioFileName paths are resolved against the
// input's folder, then --samples (Geist's library folder); a sample still
// not found is looked up BY NAME under both (the plugin's rule,
// DrumsCore/GeistSampleLocator.hpp); missing samples leave the pad empty
// and are listed in the report on stderr.
//
// --factory: FACTORY content. Samples are looked up ONLY under
// <Factory>/Samples (relative paths hang from it, then by name; never the
// input's folder), and the document is saved through the plugin's
// DocumentHost like a "Save ... as" into <output>'s folder: refs
// `$FACTORY/...`, unconsolidated (factory documents share the Samples).

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../../DrumsCore/GeistSampleLocator.hpp"
#include "../../OxoDrumsAudioUnit/DSP/OxoDrumsDocumentHost.hpp"

namespace {

bool WriteFileText(const std::string &path, const std::string &text) {
    std::ofstream out(path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    out.write(text.data(), (std::streamsize)text.size());
    return out.good();
}

std::string StripExtension(const std::string &path) {
    const std::size_t slash = path.find_last_of("/\\");
    const std::size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return path;
    return path.substr(0, dot);
}

int Usage() {
    std::fprintf(stderr, "usage: geist_import <input.geist|.geistkit|.geistpad> [-o <output>] [--samples <root>] [--pretty]\n"
                         "       geist_import <input> -o <output> --factory <Factory folder>\n");
    return 2;
}

// The converted document loaded into a fresh plugin instance and encoded
// as its file save would (`folder` = where the file goes).
std::string EncodeThroughHost(oxo::geist::GeistDocument &&doc, const std::string &factory, const std::string &folder) {
    auto host = std::make_unique<oxo::drums::DocumentHost>();
    host->SetFactoryFolder(factory);
    switch (doc.kind) {
        case oxo::geist::GeistFileKind::kPreset:
            host->LoadPreset(std::move(*doc.preset), folder);
            return host->EncodePresetJSON(folder, false);
        case oxo::geist::GeistFileKind::kKit: {
            const std::string name = doc.kit->name;
            host->LoadKit(std::move(*doc.kit), folder);
            return host->EncodeKitJSON(0, folder, false, name);
        }
        case oxo::geist::GeistFileKind::kPad: {
            const std::string name = doc.pad->name;
            host->LoadPad(std::move(*doc.pad), folder);
            return host->EncodePadJSON(oxo::sampler::SlotIndexFor(0, 0), folder, false, name);
        }
        default:
            return {};
    }
}

} // namespace

int main(int argc, char **argv) {
    std::string input;
    std::string output;
    std::string samplesRoot;
    std::string factory;
    bool pretty = false;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-o" && i + 1 < argc) output = argv[++i];
        else if (arg == "--samples" && i + 1 < argc) samplesRoot = argv[++i];
        else if (arg == "--factory" && i + 1 < argc) factory = argv[++i];
        else if (arg == "--pretty") pretty = true;
        else if (arg.size() > 1 && arg[0] == '-') return Usage();
        else if (input.empty()) input = arg;
        else return Usage();
    }
    if (input.empty() || (!factory.empty() && (output.empty() || !samplesRoot.empty() || pretty))) return Usage();

    const std::optional<std::vector<std::uint8_t>> bytes = oxo::geist::ReadFileBytes(input);
    if (!bytes) {
        std::fprintf(stderr, "cannot read %s\n", input.c_str());
        return 1;
    }

    // Relative paths hang from the input's folder, then --samples. Libraries
    // move: a sample still not found is taken from the first file of the
    // same name under either, and reported (~) so the user can check.
    // Factory: <Factory>/Samples alone.
    std::vector<std::string> roots;
    oxo::geist::ImportOptions options;
    if (!factory.empty()) {
        std::error_code ec;
        factory = oxo::drums::PathString(std::filesystem::weakly_canonical(std::filesystem::absolute(factory), ec));
        options.samplesRoot = oxo::geist::detail::JoinPath(factory, "Samples");
        roots.push_back(options.samplesRoot);
    } else {
        const std::string folder = oxo::geist::ParentFolder(input);
        roots.push_back(folder.empty() ? "." : folder);
        if (!samplesRoot.empty()) roots.push_back(samplesRoot);
    }
    oxo::geist::SampleLocator locator(roots);
    const bool quietRelocation = !factory.empty(); // by name is the factory's normal path
    locator.SetRelocatedHandler([quietRelocation](const std::string &recorded, const std::string &found) {
        if (!quietRelocation) std::fprintf(stderr, "  ~ %s\n      found as %s\n", recorded.c_str(), found.c_str());
    });
    options.readFile = locator.MakeReader();
    options.resolvePath = locator.MakeResolver(); // the document REFERENCES the library files

    const std::string stem = StripExtension(input);
    const std::size_t slash = stem.find_last_of("/\\");
    const std::string presetName = slash == std::string::npos ? stem : stem.substr(slash + 1);
    oxo::geist::ImportReport report;
    std::optional<oxo::geist::GeistDocument> converted =
        oxo::geist::ConvertGeistDocument(std::string(bytes->begin(), bytes->end()), presetName, options, report);
    if (!converted) {
        std::fprintf(stderr, "%s: not a Geist pad, kit or preset\n", input.c_str());
        return 1;
    }
    const char *extension = converted->kind == oxo::geist::GeistFileKind::kPreset ? ".oxd"
                          : converted->kind == oxo::geist::GeistFileKind::kKit ? ".oxdkit" : ".oxdpad";

    if (output.empty()) output = stem + extension;
    std::string json;
    if (factory.empty()) {
        json = oxo::geist::EncodeGeistDocument(*converted, pretty ? 2 : -1).json;
    } else {
        const std::filesystem::path outPath = std::filesystem::absolute(oxo::drums::FsPath(output));
        std::error_code ec;
        std::filesystem::create_directories(outPath.parent_path(), ec);
        json = EncodeThroughHost(std::move(*converted), factory, oxo::drums::PathString(outPath.parent_path()));
    }
    if (json.empty() || !WriteFileText(output, json)) {
        std::fprintf(stderr, "cannot write %s\n", output.c_str());
        return 1;
    }
    std::fprintf(stderr, "%s -> %s\n", input.c_str(), output.c_str());
    std::fprintf(stderr, "pads %d, samples embedded %d, missing %d, layers dropped %d, patterns %d\n",
                 report.padsImported, report.samplesEmbedded, report.samplesMissing, report.layersDropped,
                 report.patternsImported);
    for (const std::string &note : report.notes) std::fprintf(stderr, "  - %s\n", note.c_str());
    return report.samplesMissing > 0 ? 3 : 0;
}
