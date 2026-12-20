#pragma once

// Finds a Geist file's samples on disk. Geist stores AudioFileName relative
// to the preset's own folder (factory content: `../../Hits/Kicks/x.wav`) or
// to its library, which the user may have moved (or never had: a preset
// shared with its samples in a sub-folder next to it). The reader built here
// tries, in order:
//   1. the path as recorded (absolute, or relative to `ImportOptions::
//      samplesRoot` when set);
//   2. a RELATIVE path against each search root, the Geist file's own
//      folder first;
//   3. a file of the SAME NAME anywhere under each search root (the file's
//      folder for the plugin, + --samples for the CLI), indexed once,
//      lazily, case-insensitively.
// Anything still missing is reported by the importer (`missingSamples`;
// files found but unreadable, REX2 `.rx2` loops, as `unsupportedSamples`).

#include <cctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <string>
#include <system_error>
#include <unordered_map>
#include <vector>

#include "GeistImport.hpp"

// Swift C++ interop (the AU appex imports the document engine, which
// includes this): the importer would otherwise emit thunks for these
// std::function-taking signatures and fail to link. C++-only.
#if defined(__clang__) && __has_attribute(availability)
#pragma clang attribute push (__attribute__((availability(swift, unavailable, message = "C++ only"))), apply_to = any(function, record))
#define OXO_SWIFT_CPP_ONLY_BEGIN 1
#endif

namespace oxo {
namespace geist {

inline std::optional<std::vector<std::uint8_t>> ReadFileBytes(const std::string &path) {
    return oxo::drums::ReadFileBytes(path);
}

class SampleLocator {
public:
    explicit SampleLocator(std::vector<std::string> searchRoots) : roots_(std::move(searchRoots)) {}

    // Path of the file named like `path`'s last component under a root,
    // nullopt when none. `path` itself is NOT tried here.
    std::optional<std::string> FindByName(const std::string &path) {
        if (roots_.empty()) return std::nullopt;
        if (!indexed_) {
            indexed_ = true;
            for (const std::string &root : roots_) Index(root);
        }
        const auto found = byName_.find(Key(detail::Basename(path)));
        if (found == byName_.end()) return std::nullopt;
        return found->second;
    }

    // Hears about every by-name hit (recorded path, found path). Optional.
    using RelocatedHandler = std::function<void(const std::string &, const std::string &)>;
    void SetRelocatedHandler(RelocatedHandler handler) { onRelocated_ = std::move(handler); }

    // The ImportOptions reader: exact path, then a relative path under each
    // root, then by name. Captures only `this` (the locator must outlive the
    // import): a std::function captured by the lambda tripped the Swift C++
    // importer's link step in the AU appex.
    FileReader MakeReader() {
        return [this](const std::string &path) -> std::optional<std::vector<std::uint8_t>> {
            const std::optional<std::string> resolved = Resolve(path);
            if (!resolved) return std::nullopt;
            // A Geist pad often references one file from several layers:
            // read it once per import.
            auto cached = bytesByPath_.find(*resolved);
            if (cached != bytesByPath_.end()) return cached->second;
            std::optional<std::vector<std::uint8_t>> bytes = ReadFileBytes(*resolved);
            if (bytes) bytesByPath_.emplace(*resolved, *bytes);
            return bytes;
        };
    }

    // The ImportOptions path resolver (the same three steps, the path found):
    // what the document REFERENCES for the layer.
    PathResolver MakeResolver() {
        return [this](const std::string &path) -> std::optional<std::string> { return Resolve(path); };
    }

    std::optional<std::string> Resolve(const std::string &path) {
        std::error_code error;
        if (std::filesystem::is_regular_file(oxo::drums::FsPath(path), error)) return path;
        if (!detail::IsAbsolutePath(path)) {
            for (const std::string &root : roots_) {
                const std::string under = detail::JoinPath(root, path);
                if (std::filesystem::is_regular_file(oxo::drums::FsPath(under), error)) return under;
            }
        }
        const std::optional<std::string> found = FindByName(path);
        if (!found) return std::nullopt;
        if (onRelocated_) onRelocated_(path, *found);
        return found;
    }

private:
    static std::string Key(const std::string &name) {
        std::string key = name;
        for (char &c : key) c = (char)std::tolower((unsigned char)c);
        return key;
    }

    void Index(const std::string &root) {
        std::error_code error;
        for (std::filesystem::recursive_directory_iterator it(oxo::drums::FsPath(root), error), end; it != end; it.increment(error)) {
            if (error) break;
            if (!it->is_regular_file(error)) continue;
            byName_.emplace(Key(oxo::drums::PathString(it->path().filename())), oxo::drums::PathString(it->path()));
        }
    }

    std::vector<std::string> roots_;
    std::unordered_map<std::string, std::string> byName_;
    std::unordered_map<std::string, std::vector<std::uint8_t>> bytesByPath_;
    bool indexed_ = false;
    RelocatedHandler onRelocated_;
};

inline std::string ParentFolder(const std::string &path) {
    const std::size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

// The Geist file at `path` -> Oxo Drums document JSON, samples looked up
// relative to / under the file's folder (plus `extraRoots`, e.g. a library
// root). nullopt when the file cannot be read or is not a Geist document.
inline std::optional<GeistDocument> ConvertGeistDocumentAt(const std::string &path, ImportReport &report,
                                                           const std::vector<std::string> &extraRoots = {}) {
    const std::optional<std::vector<std::uint8_t>> bytes = ReadFileBytes(path);
    if (!bytes) return std::nullopt;
    std::vector<std::string> roots;
    const std::string folder = ParentFolder(path);
    if (!folder.empty()) roots.push_back(folder);
    roots.insert(roots.end(), extraRoots.begin(), extraRoots.end());
    SampleLocator locator(roots);
    ImportOptions options; // samplesRoot empty: relative paths reach the reader as recorded
    options.readFile = locator.MakeReader();
    options.resolvePath = locator.MakeResolver();
    const std::string name = detail::Stem(detail::Basename(path));
    return ConvertGeistDocument(std::string(bytes->begin(), bytes->end()), name, options, report);
}

// ONE engine of a .geist preset (`xml` = the file's text, `folder` = its
// folder, the sample search root) converted as Oxo Drums engine `target`
// (the Browser's "Import into Track N"). nullopt when the text is not a
// Geist preset or has no engine `source`.
inline std::optional<oxo::drums::EngineDoc> ConvertGeistEngine(const std::string &xml, const std::string &folder,
                                                               int source, int target, ImportReport &report) {
    const std::optional<XmlNode> root = ParseXml(xml);
    if (!root || KindOf(*root) != GeistFileKind::kPreset) return std::nullopt;
    const std::vector<const XmlNode *> engines = root->Children("Engine");
    if (source < 0 || (std::size_t)source >= engines.size()) return std::nullopt;
    std::vector<std::string> roots;
    if (!folder.empty()) roots.push_back(folder);
    SampleLocator locator(roots);
    ImportOptions options;
    options.readFile = locator.MakeReader();
    options.resolvePath = locator.MakeResolver();
    oxo::drums::EngineDoc engine = ImportEngine(*engines[(std::size_t)source], target, options, report);
    oxo::drums::SanitizeEngine(engine);
    return engine;
}

// A .geist preset's engines (GeistEngineList), "[]" for anything else.
inline nlohmann::json GeistEngineListOf(const std::string &xml) {
    const std::optional<XmlNode> root = ParseXml(xml);
    if (!root || KindOf(*root) != GeistFileKind::kPreset) return nlohmann::json::array();
    return GeistEngineList(*root);
}

inline std::optional<GeistConversion> ConvertGeistFileAt(const std::string &path, ImportReport &report,
                                                         const std::vector<std::string> &extraRoots = {},
                                                         int jsonIndent = -1) {
    const std::optional<GeistDocument> doc = ConvertGeistDocumentAt(path, report, extraRoots);
    if (!doc) return std::nullopt;
    return EncodeGeistDocument(*doc, jsonIndent);
}

} // namespace geist
} // namespace oxo

#if defined(OXO_SWIFT_CPP_ONLY_BEGIN)
#pragma clang attribute pop
#undef OXO_SWIFT_CPP_ONLY_BEGIN
#endif
