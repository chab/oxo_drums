#pragma once

// SAMPLE FILES — an Oxo Drums document never embeds audio: every sample
// layer is a REFERENCE to a file on disk (`sample_path`), the audio itself
// lives in memory only (SamplePresetSlotDoc::sampleData, the WAV blob the
// engine plays). This header is the file side of that model:
//
//   * REFS. In memory a path is ABSOLUTE (or empty = no file behind the
//     audio). On disk it is TOKENIZED against three roots: `$LIBRARY/...` =
//     the user's CONTENT LIBRARY (`~/Music/Oxo Music/Oxo Drums` by default,
//     the Settings' "Library location"; `User/` = presets, tracks, kits,
//     pads, samples, recordings, `User/Generated/` = imported / processed
//     audio, `Packs/<pack>/`; the app-group container on iPad — the code
//     calls it the "data folder"), `$PRESET/...` = the folder of the
//     document file being read / written (consolidated samples),
//     `$FACTORY/...` = the factory library the INSTALLER puts outside the
//     plugin bundles (DefaultFactoryFolder; its `Samples` are shared by the
//     factory documents), anything else = an absolute path (a sample
//     dragged from anywhere on the disk, a Geist library file).
//     ExpandSampleRef / MakeSampleRef convert.
//   * HASH. `sample_hash` = BLAKE2b-128 of the in-memory WAV blob: the
//     identity of the audio (a destructive edit changes it, a reload of the
//     same file does not); consolidation dedupes on it, a search by file
//     name verifies with it.
//   * READ. ReadSampleFile hands a file as the WAV blob the document keeps:
//     a RIFF/WAVE the codec reads is taken AS IS (byte for byte), an AIFF /
//     AIFF-C is converted to float WAV at its rate, a FLAC (FlacFile.hpp) is
//     decoded to PCM WAV at its own depth (the same samples). Anything else = not a file this layer
//     can reference (the Swift side converts those through AVFoundation into
//     a blob that is then MATERIALIZED).
//   * MATERIALIZE. Audio with no file behind it (a recording, a destructive
//     edit, a pasted blob, a converted mp3) is written into
//     `$LIBRARY/User/<Recordings|Generated/Imported|Generated/Processed>/
//     <yyyyMMdd-HHmmss> <name>.wav`
//     (a ` -2` suffix on a collision) — never overwriting, never deleting.
//
// Header-only, std::filesystem, no threading. Nothing here touches the
// document types (DrumsDocument.hpp builds on it).

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#include "../EngineCore/SampleWaveCodec.hpp"
#include "FlacFile.hpp"

namespace oxo {
namespace drums {

inline constexpr const char *kLibraryToken = "$LIBRARY";
inline constexpr const char *kPresetToken = "$PRESET";
inline constexpr const char *kFactoryToken = "$FACTORY";
// The library's tree (relative to the data folder = the library root).
inline constexpr const char *kUserFolder = "User";
inline constexpr const char *kPacksFolder = "Packs";
inline constexpr const char *kRecordingsFolder = "User/Recordings";
inline constexpr const char *kGeneratedFolder = "User/Generated";
inline constexpr const char *kImportedFolder = "User/Generated/Imported";
inline constexpr const char *kProcessedFolder = "User/Generated/Processed";
// The SUPPORT folder's file that relocates the library (one UTF-8 absolute
// path; absent / empty = the default). Written by the Settings dialog
// (Swift `OxoStorage.setLibraryLocation`, Windows `storage::
// SetLibraryLocation`), read here so a headless restore resolves the same.
inline constexpr const char *kLibraryLocationFile = "library_location.txt";
// The consolidated samples of a document: "<document name><suffix>" beside
// the document file (`$PRESET/Kick Kit.samples/...`), sorted next to it.
inline constexpr const char *kConsolidatedFolderSuffix = ".samples";
// The two factory libraries, side by side in the installed parent folder
// (`FactoryParentFolder`): `Factory` = the FREE starter the plug-in
// installer mirrors, `Oxo Factory` = the PAID content (its own installer,
// a superset of the free one: every free file at the same path, same
// bytes). `$FACTORY` = `Oxo Factory` when installed, else `Factory`.
inline constexpr const char *kFreeFactoryFolderName = "Factory";
inline constexpr const char *kOxoFactoryFolderName = "Oxo Factory";

// The roots refs are tokenized against. Any may be empty (no folder
// known): a ref of that kind then cannot expand.
struct SampleRoots {
    std::string data; // the library root (`$LIBRARY`)
    std::string preset;
    std::string factory = {};
    // The free `Factory` while `factory` is `Oxo Factory` (desktop), else
    // empty: a `$FACTORY` ref missing from `factory` is looked up there
    // (a free file the paid content lacks, a fork's own factory), and a
    // file under it tokenizes as `$FACTORY` too.
    std::string factoryFallback = {};
};

// ---- BLAKE2b-128 ------------------------------------------------------------------

namespace detail {

inline constexpr std::uint64_t kBlake2bIV[8] = {
    0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
    0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL, 0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL,
};

inline constexpr std::uint8_t kBlake2bSigma[12][16] = {
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}, {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
    {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4}, {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
    {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13}, {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
    {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11}, {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
    {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5}, {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0},
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}, {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
};

inline std::uint64_t Rotr64(std::uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }

inline std::uint64_t Load64(const std::uint8_t *p) {
    std::uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | p[i];
    return v;
}

inline void Blake2bCompress(std::uint64_t h[8], const std::uint8_t block[128], std::uint64_t counter, bool last) {
    std::uint64_t m[16];
    for (int i = 0; i < 16; ++i) m[i] = Load64(block + i * 8);
    std::uint64_t v[16];
    for (int i = 0; i < 8; ++i) { v[i] = h[i]; v[i + 8] = kBlake2bIV[i]; }
    v[12] ^= counter;
    if (last) v[14] = ~v[14];
    auto g = [&](int a, int b, int c, int d, std::uint64_t x, std::uint64_t y) {
        v[a] = v[a] + v[b] + x; v[d] = Rotr64(v[d] ^ v[a], 32);
        v[c] = v[c] + v[d];     v[b] = Rotr64(v[b] ^ v[c], 24);
        v[a] = v[a] + v[b] + y; v[d] = Rotr64(v[d] ^ v[a], 16);
        v[c] = v[c] + v[d];     v[b] = Rotr64(v[b] ^ v[c], 63);
    };
    for (int r = 0; r < 12; ++r) {
        const std::uint8_t *s = kBlake2bSigma[r];
        g(0, 4, 8, 12, m[s[0]], m[s[1]]);   g(1, 5, 9, 13, m[s[2]], m[s[3]]);
        g(2, 6, 10, 14, m[s[4]], m[s[5]]);  g(3, 7, 11, 15, m[s[6]], m[s[7]]);
        g(0, 5, 10, 15, m[s[8]], m[s[9]]);  g(1, 6, 11, 12, m[s[10]], m[s[11]]);
        g(2, 7, 8, 13, m[s[12]], m[s[13]]); g(3, 4, 9, 14, m[s[14]], m[s[15]]);
    }
    for (int i = 0; i < 8; ++i) h[i] ^= v[i] ^ v[i + 8];
}

} // namespace detail

// BLAKE2b with a 16-byte digest, as 32 lowercase hex characters.
inline std::string Blake2b128Hex(const std::uint8_t *data, std::size_t length) {
    constexpr int kOutLen = 16;
    std::uint64_t h[8];
    for (int i = 0; i < 8; ++i) h[i] = detail::kBlake2bIV[i];
    h[0] ^= 0x01010000ULL ^ (std::uint64_t)kOutLen;
    std::uint8_t block[128];
    std::size_t offset = 0;
    std::uint64_t counter = 0;
    // Every full block but the last one (the last block is always compressed
    // with the final flag, even when the input is empty or block-aligned).
    while (length - offset > 128) {
        std::memcpy(block, data + offset, 128);
        counter += 128;
        detail::Blake2bCompress(h, block, counter, false);
        offset += 128;
    }
    const std::size_t rest = length - offset;
    std::memset(block, 0, sizeof(block));
    if (rest > 0) std::memcpy(block, data + offset, rest);
    counter += rest;
    detail::Blake2bCompress(h, block, counter, true);
    static const char *kHex = "0123456789abcdef";
    std::string out;
    out.reserve(kOutLen * 2);
    for (int i = 0; i < kOutLen; ++i) {
        const std::uint8_t byte = (std::uint8_t)(h[i / 8] >> (8 * (i % 8)));
        out.push_back(kHex[byte >> 4]);
        out.push_back(kHex[byte & 0xF]);
    }
    return out;
}

inline std::string Blake2b128Hex(const std::vector<std::uint8_t> &bytes) {
    return Blake2b128Hex(bytes.data(), bytes.size());
}

// ---- paths ----------------------------------------------------------------------------

inline std::string JoinPath(const std::string &folder, const std::string &name) {
    if (folder.empty()) return name;
    if (name.empty()) return folder;
    if (folder.back() == '/') return folder + name;
    return folder + "/" + name;
}

inline std::string PathBasename(const std::string &path) {
    const std::size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

inline std::string PathStem(const std::string &name) {
    const std::string base = PathBasename(name);
    const std::size_t dot = base.find_last_of('.');
    return dot == std::string::npos || dot == 0 ? base : base.substr(0, dot);
}

// "wav" for "kick.wav", empty when the name has no extension.
inline std::string PathExtension(const std::string &name) {
    const std::string base = PathBasename(name);
    const std::size_t dot = base.find_last_of('.');
    return dot == std::string::npos || dot == 0 ? std::string() : base.substr(dot + 1);
}

// Two paths naming the same file on a case-insensitive volume (macOS,
// Windows): the consolidation never lets "Kick.wav" and "kick.wav" coexist.
inline bool SamePathIgnoringCase(const std::string &a, const std::string &b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower((unsigned char)a[i]) != std::tolower((unsigned char)b[i])) return false;
    }
    return true;
}

inline std::string PathParent(const std::string &path) {
    const std::size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

// Paths in this file are UTF-8 strings with FORWARD slashes on every
// platform (a Windows caller normalizes `\` away before handing a path in:
// std::filesystem and Win32 both accept `/`). `C:/...` and `//server/...`
// are absolute too (the Windows VST3).
inline bool IsAbsolutePath(const std::string &path) {
    if (path.empty()) return false;
    if (path.front() == '/') return true;
    return path.size() >= 3 && std::isalpha((unsigned char)path[0]) && path[1] == ':' && (path[2] == '/' || path[2] == '\\');
}

// UTF-8 string -> std::filesystem::path. On Windows the narrow `path(const
// std::string &)` goes through the ANSI code page and mangles anything
// non-ASCII; u8string keeps it UTF-8. Identity elsewhere.
inline std::filesystem::path FsPath(const std::string &utf8) {
#if defined(_WIN32)
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
#else
    return std::filesystem::path(utf8);
#endif
}

// The reverse, generic ('/') form.
inline std::string PathString(const std::filesystem::path &path) {
#if defined(_WIN32)
    const std::u8string u8 = path.generic_u8string();
    return std::string(u8.begin(), u8.end());
#else
    return path.generic_string();
#endif
}

#if defined(__linux__)
inline std::string LinuxConfigHome() {
    if (const char *xdg = std::getenv("XDG_CONFIG_HOME"); xdg != nullptr && *xdg != '\0') return xdg;
    const char *home = std::getenv("HOME");
    if (home == nullptr || *home == '\0') return {};
    return JoinPath(home, ".config");
}

inline std::string LinuxDataHome() {
    if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg != nullptr && *xdg != '\0') return xdg;
    const char *home = std::getenv("HOME");
    if (home == nullptr || *home == '\0') return {};
    return JoinPath(home, ".local/share");
}

inline std::string LinuxDocumentsDir() {
    const char *homeEnv = std::getenv("HOME");
    if (homeEnv == nullptr || *homeEnv == '\0') return {};
    const std::filesystem::path home(homeEnv);
    const std::string config = LinuxConfigHome();
    if (!config.empty()) {
        std::ifstream file(std::filesystem::path(config) / "user-dirs.dirs");
        std::string line;
        while (std::getline(file, line)) {
            const std::string key = "XDG_DOCUMENTS_DIR=\"";
            const std::size_t start = line.find_first_not_of(" \t");
            if (start == std::string::npos || line.compare(start, key.size(), key) != 0) continue;
            std::string value;
            for (std::size_t i = start + key.size(); i < line.size() && line[i] != '"'; ++i) {
                if (line[i] == '\\' && i + 1 < line.size()) ++i;
                value += line[i];
            }
            std::filesystem::path dir;
            if (value.rfind("$HOME", 0) == 0 && (value.size() == 5 || value[5] == '/'))
                dir = home / value.substr(value.size() > 5 ? 6 : 5);
            else if (!value.empty() && value[0] == '/')
                dir = value;
            if (!dir.empty() && dir.lexically_normal() != home.lexically_normal() &&
                (dir / "").lexically_normal() != (home / "").lexically_normal()) {
                return PathString(dir.lexically_normal());
            }
            break;
        }
    }
    return JoinPath(homeEnv, "Documents");
}

inline std::vector<std::string> LinuxFactoryParentCandidates() {
    std::vector<std::string> out;
    const std::string userData = LinuxDataHome();
    if (!userData.empty()) out.push_back(JoinPath(userData, "Oxo Music/Oxo Drums"));
    out.push_back("/usr/local/share/Oxo Music/Oxo Drums");
    out.push_back("/usr/share/Oxo Music/Oxo Drums");
    return out;
}
#endif

// The SUPPORT folder (technical files: prefs, themes, clipboards,
// the library location): `~/Library/Application Support/Oxo Music/Oxo
// Drums` (`OxoStorage.containerURL`), `%APPDATA%/Oxo Music/Oxo Drums` on
// Windows (`storage::StorageRoot`). Empty on iOS (the app-group container).
inline std::string DefaultSupportFolder() {
#if defined(__APPLE__) && TARGET_OS_IPHONE
    return {};
#elif defined(_WIN32)
    const char *appData = std::getenv("APPDATA");
    if (appData == nullptr || *appData == '\0') return {};
    std::string root = appData;
    for (char &c : root) if (c == '\\') c = '/';
    return JoinPath(root, "Oxo Music/Oxo Drums");
#elif defined(__linux__)
    const std::string config = LinuxConfigHome();
    if (config.empty()) return {};
    return JoinPath(config, "Oxo Music/Oxo Drums");
#else
    const char *home = std::getenv("HOME");
    if (home == nullptr || *home == '\0') return {};
    return JoinPath(home, "Library/Application Support/Oxo Music/Oxo Drums");
#endif
}

// The library location the user chose (`<support>/library_location.txt`),
// empty = none (the default applies).
inline std::string LibraryLocationOverride(const std::string &supportFolder) {
    if (supportFolder.empty()) return {};
    std::ifstream in(FsPath(JoinPath(supportFolder, kLibraryLocationFile)), std::ios::binary);
    if (!in) return {};
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    while (!text.empty() && std::isspace((unsigned char)text.back())) text.pop_back();
    while (!text.empty() && std::isspace((unsigned char)text.front())) text.erase(0, 1);
    for (char &c : text) if (c == '\\') c = '/';
    // Trailing separators go, a root's own stays (`/`, `D:/`).
    while (text.size() > 1 && text.back() == '/' && !(text.size() == 3 && text[1] == ':')) text.pop_back();
    return IsAbsolutePath(text) ? text : std::string();
}

// The DATA folder = the user's content LIBRARY root (`$LIBRARY`: `User/`,
// `Packs/`) when nobody set one: the library location the user chose, else
// `~/Music/Oxo Music/Oxo Drums` (Swift `OxoStorage.libraryURL`), Windows
// `%USERPROFILE%/Documents/Oxo Music/Oxo Drums` (the editor resolves the Documents
// KNOWN FOLDER and hands it over on open: a redirected Documents folder only
// differs until then). Empty on iOS — the app-group container is the AU's to
// hand over (DocumentHost::SetDataFolder) before anything is restored.
inline std::string DefaultDataFolder() {
#if defined(__APPLE__) && TARGET_OS_IPHONE
    return {};
#else
    const std::string chosen = LibraryLocationOverride(DefaultSupportFolder());
    if (!chosen.empty()) return chosen;
#if defined(_WIN32)
    const char *profile = std::getenv("USERPROFILE");
    if (profile == nullptr || *profile == '\0') return {};
    std::string root = profile;
    for (char &c : root) if (c == '\\') c = '/';
    return JoinPath(root, "Documents/Oxo Music/Oxo Drums");
#elif defined(__linux__)
    const std::string docs = LinuxDocumentsDir();
    if (docs.empty()) return {};
    return JoinPath(docs, "Oxo Music/Oxo Drums");
#else
    const char *home = std::getenv("HOME");
    if (home == nullptr || *home == '\0') return {};
    return JoinPath(home, "Music/Oxo Music/Oxo Drums");
#endif
#endif
}

// The factory libraries' parent folder: installed ONCE by the installers,
// shared by the VST3 and the AUv2 (whose bundle embeds its own VST3 copy),
// never inside a bundle. `/Library/Application Support/Oxo Music/Oxo Drums`
// on the mac, `%PROGRAMDATA%/Oxo Music/Oxo Drums` on Windows. Empty on iOS —
// the appex bundle's `Resources/Oxo Factory`, handed over by the AU
// (DocumentHost::SetFactoryFolder).
inline std::string FactoryParentFolder() {
#if defined(__APPLE__) && TARGET_OS_IPHONE
    return {};
#elif defined(_WIN32)
    const char *programData = std::getenv("PROGRAMDATA");
    if (programData == nullptr || *programData == '\0') return {};
    std::string root = programData;
    for (char &c : root) if (c == '\\') c = '/';
    return JoinPath(root, "Oxo Music/Oxo Drums");
#elif defined(__linux__)
    const std::vector<std::string> candidates = LinuxFactoryParentCandidates();
    std::error_code ec;
    for (const std::string &parent : candidates) {
        if (std::filesystem::is_directory(FsPath(JoinPath(JoinPath(parent, kOxoFactoryFolderName), "Samples")), ec))
            return parent;
    }
    for (const std::string &parent : candidates) {
        if (std::filesystem::is_directory(FsPath(JoinPath(JoinPath(parent, kFreeFactoryFolderName), "Samples")), ec))
            return parent;
    }
    for (const std::string &parent : candidates) {
        if (std::filesystem::is_directory(FsPath(JoinPath(parent, kFreeFactoryFolderName)), ec))
            return parent;
    }
    return candidates.empty() ? std::string() : candidates.front();
#else
    return "/Library/Application Support/Oxo Music/Oxo Drums";
#endif
}

// `parent`'s `Oxo Factory` when installed (its `Samples` folder exists: an
// empty leftover folder does not hide the free one), else its `Factory`.
inline std::string PickFactoryFolder(const std::string &parent) {
    if (parent.empty()) return {};
    const std::string paid = JoinPath(parent, kOxoFactoryFolderName);
    std::error_code ec;
    return std::filesystem::is_directory(FsPath(JoinPath(paid, "Samples")), ec) ? paid
                                                                               : JoinPath(parent, kFreeFactoryFolderName);
}

namespace detail {
struct DefaultFactoryState {
    std::mutex mutex;
    std::string folder;
    bool picked = false;
};
inline DefaultFactoryState &DefaultFactory() {
    static DefaultFactoryState state;
    return state;
}
} // namespace detail

// `$FACTORY` on desktop (`PickFactoryFolder`): ONE current pick per process,
// shared by every instance (DocumentHost reads it at each use). Picked at
// first use and again by `RepickDefaultFactoryFolder` — a new instance, the
// editors' Browser relist (refresh icon, host back in front, editor open):
// an Oxo Factory installed / removed while the host runs shows without a
// restart. Swift twin `DrumsLibrary.factoryRootURL`, Windows editor
// `storage::FactoryRoot`: re-picked at the same moments.
inline std::string DefaultFactoryFolder() {
    detail::DefaultFactoryState &state = detail::DefaultFactory();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (!state.picked) {
        state.folder = PickFactoryFolder(FactoryParentFolder());
        state.picked = true;
    }
    return state.folder;
}

// Picks `$FACTORY` again; true when it changed.
inline bool RepickDefaultFactoryFolder() {
    const std::string folder = PickFactoryFolder(FactoryParentFolder());
    detail::DefaultFactoryState &state = detail::DefaultFactory();
    std::lock_guard<std::mutex> lock(state.mutex);
    const bool changed = state.picked && state.folder != folder;
    state.folder = folder;
    state.picked = true;
    return changed;
}

// The free `Factory` when `factory` (a `DefaultFactoryFolder`) is the Oxo
// Factory, else empty (SampleRoots::factoryFallback).
inline std::string FactoryFallbackFolder(const std::string &factory) {
#if defined(__linux__)
    std::error_code ec;
    for (const std::string &parent : LinuxFactoryParentCandidates()) {
        const std::string free = JoinPath(parent, kFreeFactoryFolderName);
        if (factory != free && std::filesystem::is_directory(FsPath(JoinPath(free, "Samples")), ec)) return free;
    }
    return {};
#else
    const std::string parent = FactoryParentFolder();
    if (parent.empty()) return {};
    const std::string free = JoinPath(parent, kFreeFactoryFolderName);
    return factory == free ? std::string() : free;
#endif
}

// A stored ref -> the absolute path it names. Empty when the ref's root is
// unknown (a `$PRESET` ref read from a clipboard) or the ref is empty.
inline std::string ExpandSampleRef(const std::string &ref, const SampleRoots &roots) {
    auto under = [&ref](const char *token) -> std::optional<std::string> {
        const std::size_t n = std::strlen(token);
        if (ref.compare(0, n, token) != 0) return std::nullopt;
        if (ref.size() == n) return std::string();
        if (ref[n] != '/') return std::nullopt;
        return ref.substr(n + 1);
    };
    if (std::optional<std::string> rest = under(kLibraryToken)) {
        return roots.data.empty() ? std::string() : JoinPath(roots.data, *rest);
    }
    if (std::optional<std::string> rest = under(kPresetToken)) {
        return roots.preset.empty() ? std::string() : JoinPath(roots.preset, *rest);
    }
    if (std::optional<std::string> rest = under(kFactoryToken)) {
        return roots.factory.empty() ? std::string() : JoinPath(roots.factory, *rest);
    }
    return ref;
}

// An absolute path -> the ref to store: `$PRESET/...` when the file lives
// under the document's folder, `$FACTORY/...` under the factory library,
// `$LIBRARY/...` under the library (User, Packs), else the path itself. The
// preset root wins (a consolidated copy inside a preset folder that itself
// sits in the library stays portable). A root reached through a SYMLINK (a dev
// machine's `Factory` -> the repo, iOS `/var` -> `/private/var`) also
// matches the real path behind it.
inline std::string MakeSampleRef(const std::string &absolute, const SampleRoots &roots) {
    auto under = [](const std::string &path, const std::string &root) -> std::optional<std::string> {
        std::string prefix = root;
        if (prefix.back() != '/') prefix.push_back('/');
        if (path.compare(0, prefix.size(), prefix) != 0) return std::nullopt;
        return path.substr(prefix.size());
    };
    auto canonical = [](const std::string &path) {
        std::error_code ec;
        const std::filesystem::path real = std::filesystem::weakly_canonical(FsPath(path), ec);
        return ec ? path : PathString(real);
    };
    auto tokenize = [&](const std::string &root, const char *token) -> std::optional<std::string> {
        if (root.empty() || absolute.empty()) return std::nullopt;
        std::optional<std::string> rest = under(absolute, root);
        if (!rest) {
            const std::string realRoot = canonical(root);
            if (!realRoot.empty()) rest = under(canonical(absolute), realRoot);
        }
        if (!rest) return std::nullopt;
        return std::string(token) + "/" + *rest;
    };
    if (std::optional<std::string> ref = tokenize(roots.preset, kPresetToken)) return *ref;
    if (std::optional<std::string> ref = tokenize(roots.factory, kFactoryToken)) return *ref;
    if (std::optional<std::string> ref = tokenize(roots.factoryFallback, kFactoryToken)) return *ref;
    if (std::optional<std::string> ref = tokenize(roots.data, kLibraryToken)) return *ref;
    return absolute;
}

// ---- file IO ----------------------------------------------------------------------------

inline bool FileExists(const std::string &path) {
    std::error_code ec;
    return !path.empty() && std::filesystem::is_regular_file(FsPath(path), ec);
}

// The same audio in another of the formats a library may be converted to,
// best first: FLAC, WAV. A ref whose file is gone falls back on the same
// stem with the other (a factory / pack shipped as FLAC after a document
// was saved on its WAVs, or the reverse).
inline constexpr const char *kSampleFormatExtensions[] = {"flac", "wav"};

// `path` when it exists, else its first existing sibling with another
// format extension (`kSampleFormatExtensions` order), else empty. Only a
// path ending in one of those extensions has siblings.
inline std::string ExistingSampleFile(const std::string &path) {
    if (FileExists(path)) return path;
    const std::string ext = PathExtension(path);
    bool convertible = false;
    for (const char *candidate : kSampleFormatExtensions) {
        if (SamePathIgnoringCase(ext, candidate)) convertible = true;
    }
    if (!convertible) return {};
    const std::string base = path.substr(0, path.size() - ext.size());
    for (const char *candidate : kSampleFormatExtensions) {
        if (SamePathIgnoringCase(ext, candidate)) continue;
        const std::string sibling = base + candidate;
        if (FileExists(sibling)) return sibling;
    }
    return {};
}

// A `$FACTORY` ref's file in the free factory (SampleRoots::factoryFallback,
// `ExistingSampleFile` rules); empty for any other ref / no file there.
inline std::string FactoryFallbackFile(const std::string &ref, const SampleRoots &roots) {
    const std::string token = std::string(kFactoryToken) + "/";
    if (roots.factoryFallback.empty() || ref.compare(0, token.size(), token) != 0) return {};
    return ExistingSampleFile(JoinPath(roots.factoryFallback, ref.substr(token.size())));
}

inline std::optional<std::vector<std::uint8_t>> ReadFileBytes(const std::string &path) {
    if (!FileExists(path)) return std::nullopt;
    std::ifstream in(FsPath(path), std::ios::binary | std::ios::ate);
    if (!in) return std::nullopt;
    const std::streamoff size = in.tellg();
    if (size < 0) return std::nullopt;
    in.seekg(0);
    std::vector<std::uint8_t> bytes((std::size_t)size);
    if (size > 0 && !in.read(reinterpret_cast<char *>(bytes.data()), size)) return std::nullopt;
    return bytes;
}

// Creates the parent folders, writes to a sibling temp file, renames over.
inline bool WriteFileBytes(const std::string &path, const std::vector<std::uint8_t> &bytes) {
    if (path.empty()) return false;
    std::error_code ec;
    const std::string parent = PathParent(path);
    if (!parent.empty()) std::filesystem::create_directories(FsPath(parent), ec);
    const std::string temp = path + ".part";
    {
        std::ofstream out(FsPath(temp), std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write((const char *)bytes.data(), (std::streamsize)bytes.size());
        if (!out) { std::filesystem::remove(FsPath(temp), ec); return false; }
    }
    std::filesystem::rename(FsPath(temp), FsPath(path), ec);
    if (ec) { std::filesystem::remove(FsPath(temp), ec); return false; }
    return true;
}

// A file as the document's WAV blob: WAV as is, AIFF converted, FLAC
// decoded. nullopt = missing or not a format this layer references.
struct SampleFileAudio {
    std::vector<std::uint8_t> wav;
    oxo::sampler::DecodedWaveSample decoded;
};

inline std::optional<SampleFileAudio> ReadSampleFile(const std::string &path) {
    std::optional<std::vector<std::uint8_t>> bytes = ReadFileBytes(path);
    if (!bytes || bytes->empty()) return std::nullopt;
    if (flac::IsFlacData(bytes->data(), bytes->size())) bytes = flac::ToWav(bytes->data(), bytes->size());
    if (!bytes || bytes->empty()) return std::nullopt;
    SampleFileAudio audio;
    std::optional<oxo::sampler::DecodedWaveSample> decoded =
        oxo::sampler::SampleWaveCodec::Decode(bytes->data(), bytes->size());
    if (decoded) {
        audio.wav = std::move(*bytes);
    } else if ((decoded = oxo::sampler::SampleWaveCodec::DecodeAiff(bytes->data(), bytes->size()))) {
        audio.wav = oxo::sampler::SampleWaveCodec::WavData(decoded->samples, decoded->sampleRate, decoded->channels);
    } else {
        return std::nullopt;
    }
    if (decoded->samples.empty()) return std::nullopt;
    audio.decoded = std::move(*decoded);
    return audio;
}

// ---- materialization ------------------------------------------------------------------

// A file stem out of a pad / sample name: path separators and the
// characters the common file systems refuse become '-', blanks collapse.
inline std::string SanitizeFileStem(const std::string &name) {
    std::string out;
    for (unsigned char c : name) {
        if (c < 32 || std::strchr("/\\:*?\"<>|", (int)c) != nullptr) out.push_back('-');
        else out.push_back((char)c);
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    std::size_t start = 0;
    while (start < out.size() && out[start] == ' ') ++start;
    out.erase(0, start);
    return out.empty() ? std::string("sample") : out;
}

// Local time as yyyyMMdd-HHmmss.
inline std::string TimestampNow() {
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y%m%d-%H%M%S", &local);
    return buffer;
}

// `<folder>/<stem>.<ext>`, or `<stem> -2`, ` -3`... when the name is taken.
inline std::string UnusedFilePath(const std::string &folder, const std::string &stem, const std::string &ext) {
    std::string candidate = JoinPath(folder, stem + "." + ext);
    for (int n = 2; FileExists(candidate) && n < 10000; ++n) {
        candidate = JoinPath(folder, stem + " -" + std::to_string(n) + "." + ext);
    }
    return candidate;
}

// Existing WAV in `folder` with identical bytes (exact-size prefilter so
// non-matching files are never read). Empty when none matches.
inline std::string FindMatchingSampleFile(const std::string &folder, const std::vector<std::uint8_t> &wav) {
    if (folder.empty() || wav.empty()) return {};
    std::error_code ec;
    for (const std::filesystem::directory_entry &entry : std::filesystem::directory_iterator(FsPath(folder), ec)) {
        if (!entry.is_regular_file(ec)) continue;
        if (!SamePathIgnoringCase(PathExtension(PathString(entry.path().filename())), "wav")) continue;
        const std::uintmax_t size = entry.file_size(ec);
        if (ec || size != wav.size()) { ec.clear(); continue; }
        const std::string candidate = PathString(entry.path());
        if (const std::optional<std::vector<std::uint8_t>> existing = ReadFileBytes(candidate);
            existing && *existing == wav) {
            return candidate;
        }
    }
    return {};
}

// Writes the blob as `<data>/<subfolder>/<yyyyMMdd-HHmmss> <stem>.wav`, or
// reuses an existing byte-identical WAV already in `<data>/<subfolder>`.
// Returns the ABSOLUTE path, empty on failure (no data folder, a read-only
// disk): the caller keeps the audio unbacked.
inline std::string MaterializeSample(const std::vector<std::uint8_t> &wav, const SampleRoots &roots,
                                     const char *subfolder, const std::string &stem) {
    if (roots.data.empty() || wav.empty()) return {};
    const std::string folder = JoinPath(roots.data, subfolder);
    if (const std::string existing = FindMatchingSampleFile(folder, wav); !existing.empty()) return existing;
    const std::string path = UnusedFilePath(folder, TimestampNow() + " " + SanitizeFileStem(stem), "wav");
    return WriteFileBytes(path, wav) ? path : std::string();
}

// True when `path` lives inside `$LIBRARY` or `$FACTORY` (never `$PRESET`).
// On iOS, anything outside these two roots lives outside the sandbox and must
// materialize into `$LIBRARY/User/Generated/Imported` at persist time rather
// than being referenced in place.
inline bool IsSandboxSamplePath(const std::string &path, const SampleRoots &roots) {
    if (path.empty()) return false;
    SampleRoots sandbox;
    sandbox.data = roots.data;
    sandbox.factory = roots.factory;
    sandbox.factoryFallback = roots.factoryFallback;
    const std::string ref = MakeSampleRef(path, sandbox);
    return !ref.empty() && ref.front() == '$';
}

// A file the APP wrote: under `$LIBRARY/User/Generated` (Imported,
// Processed, Dragged Samples).
inline bool IsGeneratedSamplePath(const std::string &path, const SampleRoots &roots) {
    if (roots.data.empty() || path.empty()) return false;
    SampleRoots library;
    library.data = roots.data;
    const std::string prefix = std::string(kLibraryToken) + "/" + kGeneratedFolder + "/";
    return MakeSampleRef(path, library).compare(0, prefix.size(), prefix) == 0;
}

// The stem `MaterializeSample` was given, out of the file stem it wrote:
// "20261003-142501 Kick -2" -> "Kick" (the timestamp prefix and the
// `UnusedFilePath` suffix are ours). Any other shape comes back as is.
inline std::string MaterializedSampleStem(const std::string &fileStem) {
    auto digits = [&fileStem](std::size_t from, std::size_t count) {
        for (std::size_t i = from; i < from + count; ++i) {
            if (!std::isdigit((unsigned char)fileStem[i])) return false;
        }
        return true;
    };
    if (fileStem.size() < 17 || !digits(0, 8) || fileStem[8] != '-' || !digits(9, 6) || fileStem[15] != ' ') {
        return fileStem;
    }
    std::string stem = fileStem.substr(16);
    const std::size_t dash = stem.rfind(" -");
    if (dash != std::string::npos && dash > 0 && dash + 2 < stem.size()
        && std::all_of(stem.begin() + (std::ptrdiff_t)dash + 2, stem.end(),
                       [](unsigned char c) { return std::isdigit(c) != 0; })) {
        stem.erase(dash);
    }
    return stem;
}

// A sample that is not where its ref says: the same FILE NAME under the
// document's folder or one of its direct subfolders (the consolidated
// folder of a renamed document, a hand-moved library), the hash checked
// when known. Empty when nothing matches.
inline std::string FindSampleByName(const std::string &fileName, const std::string &hash, const SampleRoots &roots) {
    if (fileName.empty() || roots.preset.empty()) return {};
    auto matches = [&hash](const std::string &wanted) -> std::string {
        const std::string candidate = ExistingSampleFile(wanted);
        if (candidate.empty()) return {};
        if (hash.empty()) return candidate;
        const std::optional<SampleFileAudio> audio = ReadSampleFile(candidate);
        return audio && Blake2b128Hex(audio->wav) == hash ? candidate : std::string();
    };
    const std::string direct = matches(JoinPath(roots.preset, fileName));
    if (!direct.empty()) return direct;
    std::error_code ec;
    for (const std::filesystem::directory_entry &entry : std::filesystem::directory_iterator(FsPath(roots.preset), ec)) {
        if (!entry.is_directory(ec)) continue;
        const std::string candidate = matches(JoinPath(PathString(entry.path()), fileName));
        if (!candidate.empty()) return candidate;
    }
    return {};
}

// The same audio in the FACTORY: a document whose copy is gone (a
// consolidated preset moved without its `.samples` folder, made on another
// device from factory samples) finds it under `$FACTORY/Samples` by file
// STEM (any format of `kSampleFormatExtensions`), hash-checked — a known
// hash is required. The tree is listed once, on the first lookup.
// `movedFrom` = the ref's path INSIDE the factory ("Samples/Pack/Kit/BD.wav",
// a `$FACTORY` ref), empty for any other ref: the factory was reorganized
// since the document was written (a host session, a preset of an older
// factory: folders flattened, WAV -> FLAC, whose decoded WAV bytes hash
// differently). Then, no hash matching, the same stem with the expected
// length (`frames`, 0 = unknown) sharing the most folder names with the old
// path is taken; a tie = refused.
class FactorySampleIndex {
public:
    explicit FactorySampleIndex(std::string factory) : factory_(std::move(factory)) {}

    std::string Find(const std::vector<std::string> &fileNames, const std::string &hash,
                     const std::string &movedFrom = {}, int frames = 0) {
        if (factory_.empty() || (hash.empty() && movedFrom.empty())) return {};
        if (!listed_) List();
        std::vector<std::string> candidates;
        for (const std::string &fileName : fileNames) {
            const std::string stem = Lower(PathStem(fileName));
            if (stem.empty()) continue;
            for (const auto &entry : files_) {
                if (entry.first == stem && std::find(candidates.begin(), candidates.end(), entry.second) == candidates.end()) {
                    candidates.push_back(entry.second);
                }
            }
        }
        const std::vector<std::string> oldFolders = FolderNames(PathParent(movedFrom));
        std::string best;
        int bestScore = -1;
        bool tie = false;
        for (const std::string &candidate : candidates) {
            const std::optional<SampleFileAudio> audio = ReadSampleFile(candidate);
            if (!audio) continue;
            if (!hash.empty() && Blake2b128Hex(audio->wav) == hash) return candidate;
            if (movedFrom.empty() || (frames > 0 && audio->decoded.FrameCount() != frames)) continue;
            int score = 0;
            for (const std::string &folder : FolderNames(PathParent(candidate.substr(factory_.size())))) {
                score += (int)std::count(oldFolders.begin(), oldFolders.end(), folder);
            }
            if (score > bestScore) {
                best = candidate;
                bestScore = score;
                tie = false;
            } else if (score == bestScore) {
                tie = true;
            }
        }
        return tie ? std::string() : best;
    }

private:
    static std::string Lower(std::string text) {
        for (char &c : text) c = (char)std::tolower((unsigned char)c);
        return text;
    }

    static std::vector<std::string> FolderNames(const std::string &path) {
        std::vector<std::string> names;
        std::size_t start = 0;
        while (start <= path.size()) {
            const std::size_t slash = std::min(path.find('/', start), path.size());
            if (slash > start) names.push_back(Lower(path.substr(start, slash - start)));
            start = slash + 1;
        }
        return names;
    }

    void List() {
        listed_ = true;
        std::error_code ec;
        const std::filesystem::path root = FsPath(JoinPath(factory_, "Samples"));
        for (std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            const std::string path = PathString(it->path());
            const std::string ext = PathExtension(path);
            for (const char *format : kSampleFormatExtensions) {
                if (SamePathIgnoringCase(ext, format)) files_.emplace_back(Lower(PathStem(path)), path);
            }
        }
        std::sort(files_.begin(), files_.end());
    }

    std::string factory_;
    bool listed_ = false;
    std::vector<std::pair<std::string, std::string>> files_; // (lower-case stem, path)
};

} // namespace drums
} // namespace oxo
