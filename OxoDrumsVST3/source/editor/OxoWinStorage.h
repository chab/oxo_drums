//
//  OxoWinStorage.h
//  User files and preferences for the Windows editor — the C++ half of
//  `Shared/OxoStorage.swift` + `DrumsLibrary` + `SampleStore`'s preferences.
//
//  TWO ROOTS (same shape on both platforms so a copied file lands where it
//  should):
//  SUPPORT (`StorageRoot`) — technical files:
//    Windows  %APPDATA%\Oxo Music\Oxo Drums
//    macOS    ~/Library/Application Support/Oxo Music/Oxo Drums
//    preferences.json, midi_mappings.json, voice_tuning.json, Themes/,
//    Clipboard/, library_location.txt (the Settings' "Library
//    location": one UTF-8 absolute path, absent = the default)
//  LIBRARY (`LibraryRoot`) — the user's content, the `$LIBRARY` of a
//  document's sample references (DrumsCore/SampleFiles.hpp): the engine's
//  DocumentHost is pointed at it on open. Default: the Documents known folder
//  + `Oxo Music\Oxo Drums` (mac ~/Music/...). Under it, exactly the mac's tree:
//    User/Presets/<stem>.oxd       user presets (subfolders = folders)
//    User/Tracks/<stem>.oxdtrack   user tracks
//    User/Kits/<stem>.oxdkit       user kits
//    User/Pads/<stem>.oxdpad       user pads
//    User/Samples/                 the user's own audio (a Browser row)
//    User/Recordings/
//    User/Generated/{Imported,Processed,Dragged Samples}/
//    Packs/<pack>/                 one Browser row per pack
//
//  There is no UserDefaults outside Apple's frameworks, so preferences are a
//  plain JSON file carrying the SAME keys the mac writes into its defaults
//  suite — a future sync is then a copy, not a translation.
//
//  FILE NAMES ARE PERCENT-ENCODED exactly like `SampleStore.encodedFileStem`:
//  the escape set is deliberately small (a preset is something the user reads
//  in Explorer), non-ASCII passes through untouched, and a leading dot is
//  escaped because a hidden file would silently vanish from the library.
//  Getting this wrong means a preset exported on a mac reads with a mangled
//  name here, so the two implementations must stay identical.
//

#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <string>
#include <vector>

#include "../../../third_party/nlohmann_json/include/nlohmann/json.hpp"
// MIDI-learn element ids: the persistence keys of `midi_mappings.json` are the
// engine's own (see the MIDI-learn section below).
#include "EngineCore/MidiMap.hpp"
#include "EngineCore/VoiceTuning.hpp"
#if defined(__linux__)
#include "DrumsCore/SampleFiles.hpp"
#endif

#if defined(_WIN32)
// NOMINMAX IS NOT OPTIONAL HERE. This header is included from
// OxoDrumsEditorViewWin.h, i.e. BEFORE vstgui and the engine cores, so
// windows.h's `min`/`max` MACROS would poison every `std::min` / `std::max` /
// `std::clamp` that follows ("illegal token on right side of '::'"). The
// editor's own windows.h include never bit because it comes last.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>
// Belt and braces: another header may have pulled windows.h in without the
// guard before us.
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif
// SHGetKnownFolderPath / CoTaskMemFree: the editor target does not link these
// itself, and a pragma keeps that fact with the code that needs it.
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#else
#include <cstdlib>
#endif

namespace oxo {
namespace vst3 {
namespace storage {

// SampleStore.maxPresetCount: both preset lists are flat scrolls with no
// search, so a few hundred entries is already the practical UI limit.
inline constexpr int kMaxPresetCount = 1000;

// ---- Document kinds (DrumsStore.documentFileKinds) -----------------------------
//
// `.oxd` = a preset (the 4 tracks), `.oxdtrack` = a track (a kit + its 16
// patterns), `.oxdkit` = a kit (16 pads, no sequencer), `.oxdpad` = a pad,
// and Oxo Simple's `.oxs` = a pad too (the same
// JSON with the audio embedded instead of referenced — it lands in
// `$LIBRARY/User/Generated/Imported`). TEMPORARY (2026-09-30): the pre-rename `.oxodrums` /
// `.oxokit` / `.oxopad` still list and load so the existing library can be
// re-saved; delete once that is done.
enum class DocumentKind { kPreset, kTrack, kKit, kPad };

inline constexpr const char *kPresetFileExtension = "oxd";
inline constexpr const char *kTrackFileExtension = "oxdtrack";
inline constexpr const char *kKitFileExtension = "oxdkit";
inline constexpr const char *kPadFileExtension = "oxdpad";
inline constexpr const char *kSimplePresetFileExtension = "oxs";

inline std::string LowerAscii(std::string text) {
    for (char &c : text) c = (char)std::tolower((unsigned char)c);
    return text;
}

// The extension of a file name / path, lower case, without the dot.
inline std::string FileExtension(const std::filesystem::path &path) {
    std::string ext = path.extension().string();
    if (!ext.empty() && ext.front() == '.') ext.erase(ext.begin());
    return LowerAscii(ext);
}

inline bool DocumentKindOfExtension(const std::string &extLower, DocumentKind &out) {
    if (extLower == kPresetFileExtension || extLower == "oxodrums") { out = DocumentKind::kPreset; return true; }
    if (extLower == kTrackFileExtension) { out = DocumentKind::kTrack; return true; }
    if (extLower == kKitFileExtension || extLower == "oxokit") { out = DocumentKind::kKit; return true; }
    if (extLower == kPadFileExtension || extLower == "oxopad" || extLower == kSimplePresetFileExtension) {
        out = DocumentKind::kPad;
        return true;
    }
    return false;
}

inline bool DocumentKindOf(const std::filesystem::path &path, DocumentKind &out) {
    return DocumentKindOfExtension(FileExtension(path), out);
}

inline bool IsDocumentFile(const std::filesystem::path &path) {
    DocumentKind kind;
    return DocumentKindOf(path, kind);
}

// FXpansion Geist files, imported live (DrumsCore/GeistImport.hpp).
inline bool IsGeistFile(const std::filesystem::path &path) {
    const std::string ext = FileExtension(path);
    return ext == "geist" || ext == "geistkit" || ext == "geistpad";
}

// Standard MIDI Files: imported into a pattern (DrumsCore/MidiImport.hpp).
inline bool IsMidiFile(const std::filesystem::path &path) {
    const std::string ext = FileExtension(path);
    return ext == "mid" || ext == "midi" || ext == "smf";
}

// The extension a section's files carry (DrumsStore.*FileExtension).
inline const char *ExtensionForKind(DocumentKind kind) {
    switch (kind) {
        case DocumentKind::kTrack: return kTrackFileExtension;
        case DocumentKind::kKit: return kKitFileExtension;
        case DocumentKind::kPad: return kPadFileExtension;
        default: return kPresetFileExtension;
    }
}

struct PresetEntry {
    std::string name;                 // decoded, what the UI shows
    std::filesystem::path path;
    std::uintmax_t sizeBytes = 0;
    bool isDirectory = false;
};

// ---- Roots -------------------------------------------------------------------

inline std::filesystem::path StorageRoot() {
    std::filesystem::path root;
#if defined(_WIN32)
    PWSTR appData = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData)) &&
        appData != nullptr) {
        root = std::filesystem::path(appData);
        CoTaskMemFree(appData);
    }
#elif defined(__linux__)
    const std::string support = oxo::drums::DefaultSupportFolder();
    return support.empty() ? std::filesystem::path() : std::filesystem::path(support);
#else
    const char *home = std::getenv("HOME");
    if (home != nullptr) {
        root = std::filesystem::path(home) / "Library" / "Application Support";
    }
#endif
    if (root.empty()) return root;
    return root / "Oxo Music" / "Oxo Drums";
}

// A path as the engine's C++ (DrumsCore/SampleFiles.hpp) and the document
// JSON carry it: UTF-8 with FORWARD slashes (the engine's refs are '/'
// based; std::filesystem and Win32 both accept them).
inline std::string GenericPath(const std::filesystem::path &path) {
#if defined(_WIN32)
    // generic_string() goes through the ANSI code page; the engine wants UTF-8.
    const std::u8string u8 = path.generic_u8string();
    return std::string(u8.begin(), u8.end());
#else
    return path.generic_string();
#endif
}

// The reverse: a UTF-8 path from the engine / a document -> std::filesystem.
inline std::filesystem::path PathFromUtf8(const std::string &text) {
#if defined(_WIN32)
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
#else
    return std::filesystem::path(text);
#endif
}

// The library location file (DrumsCore/SampleFiles.hpp kLibraryLocationFile).
inline std::filesystem::path LibraryLocationPath() {
    const std::filesystem::path root = StorageRoot();
    if (root.empty()) return root;
    return root / "library_location.txt";
}

// The Documents known folder + `Oxo Music/Oxo Drums` (mac ~/Music/...).
inline std::filesystem::path DefaultLibraryRoot() {
    std::filesystem::path root;
#if defined(_WIN32)
    PWSTR docs = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docs)) && docs != nullptr) {
        root = std::filesystem::path(docs);
        CoTaskMemFree(docs);
    }
#elif defined(__linux__)
    const std::string docs = oxo::drums::LinuxDocumentsDir();
    if (!docs.empty()) root = std::filesystem::path(docs);
#else
    const char *home = std::getenv("HOME");
    if (home != nullptr) root = std::filesystem::path(home) / "Music";
#endif
    if (root.empty()) return root;
    return root / "Oxo Music" / "Oxo Drums";
}

// The location the user chose, empty = none (the engine's
// LibraryLocationOverride reads the same file the same way).
inline std::filesystem::path LibraryLocationOverride() {
    std::ifstream in(LibraryLocationPath(), std::ios::binary);
    if (!in) return {};
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    while (!text.empty() && std::isspace((unsigned char)text.back())) text.pop_back();
    while (!text.empty() && std::isspace((unsigned char)text.front())) text.erase(0, 1);
    // Trailing separators go, a root's own stays (`/`, `D:\`).
    while (text.size() > 1 && (text.back() == '/' || text.back() == '\\') &&
           !(text.size() == 3 && text[1] == ':')) text.pop_back();
    if (text.empty()) return {};
    const std::filesystem::path path = PathFromUtf8(text);
    return path.is_absolute() ? path : std::filesystem::path();
}

// The LIBRARY root (`$LIBRARY`): the chosen location, else the default.
inline std::filesystem::path LibraryRoot() {
    const std::filesystem::path chosen = LibraryLocationOverride();
    return chosen.empty() ? DefaultLibraryRoot() : chosen;
}

// Settings' "Library location": JUST SWITCHES the pointer (nothing is
// moved). Empty / the default = the file goes. False = could not write.
inline bool SetLibraryLocation(const std::filesystem::path &folder) {
    const std::filesystem::path file = LibraryLocationPath();
    if (file.empty()) return false;
    std::error_code ec;
    if (folder.empty() || folder.lexically_normal() == DefaultLibraryRoot().lexically_normal()) {
        std::filesystem::remove(file, ec);
        return true;
    }
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out << GenericPath(folder);
    return (bool)out;
}

// The `$LIBRARY` root of a pad's sample references = the library root.
inline std::filesystem::path DataRoot() { return LibraryRoot(); }

// `<library>/User`, `<library>/Packs`, `<library>/User/Generated`.
inline std::filesystem::path UserRoot() {
    const std::filesystem::path root = LibraryRoot();
    if (root.empty()) return root;
    return root / "User";
}

inline std::filesystem::path PacksRoot() {
    const std::filesystem::path root = LibraryRoot();
    if (root.empty()) return root;
    return root / "Packs";
}

inline std::filesystem::path GeneratedRoot() {
    const std::filesystem::path root = UserRoot();
    if (root.empty()) return root;
    return root / "Generated";
}

// The installed packs: every visible sub-folder of `Packs`, by name.
inline std::vector<std::string> InstalledPackNames() {
    std::vector<std::string> names;
    std::error_code ec;
    const std::filesystem::path packs = PacksRoot();
    if (packs.empty()) return names;
    std::filesystem::create_directories(packs, ec);
    for (const auto &entry : std::filesystem::directory_iterator(packs, ec)) {
        const std::string name = GenericPath(entry.path().filename());
        if (name.empty() || name.front() == '.' || !entry.is_directory(ec)) continue;
        names.push_back(name);
    }
    std::sort(names.begin(), names.end(), [](const std::string &a, const std::string &b) {
        return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) {
            return std::tolower((unsigned char)x) < std::tolower((unsigned char)y);
        });
    });
    return names;
}

// Oxo Simple's storage folder, the sibling of ours: its slot clipboard file
// (`SlotClipboard/slot.oxs`) is what a Simple "Copy preset" leaves on this
// machine — the Drums pad clipboard reads it too (the mac shares ONE
// pasteboard type with Simple). Empty when AppData is unknown.
inline std::filesystem::path SimpleStorageRoot() {
    const std::filesystem::path ours = StorageRoot();
    if (ours.empty()) return ours;
    return ours.parent_path() / "Oxo Simple";
}

// The bundle's `Contents/Resources` (fonts, the factory THEMES). The editor
// points this at the module's resource directory on open — a plain global
// because the storage layer has no notion of bundles. Empty on the mac dev
// shortcut.
inline std::filesystem::path &ResourcesRootRef() {
    static std::filesystem::path root;
    return root;
}
inline void SetResourcesRoot(const std::filesystem::path &path) { ResourcesRootRef() = path; }
inline std::filesystem::path ResourcesRoot() { return ResourcesRootRef(); }

// The FACTORY LIBRARY (`$FACTORY`, read-only: Samples / Presets / Tracks /
// Kits / Pads) is NOT in the bundle: the installers put the FREE starter in
// `%PROGRAMDATA%\Oxo Music\Oxo Drums\Factory` and the PAID content in
// `...\Oxo Factory` beside it (mac: `/Library/Application Support/...`).
// The Oxo Factory when its `Samples` folder exists, else the free one —
// the engine's DefaultFactoryFolder (DrumsCore/SampleFiles.hpp) picks the
// same, both re-picked at every Browser relist and editor open
// (`RepickFactoryRoot`, the editor's RepickFactoryFolder). May not exist
// (the Browser says so).
struct PickedFactory {
    std::filesystem::path folder;
    bool oxoFactoryInstalled = false;
};

inline PickedFactory PickFactoryState() {
#if defined(__linux__)
    const std::string parentStr = oxo::drums::FactoryParentFolder();
    if (parentStr.empty()) return {};
    const std::filesystem::path parent(parentStr);
    std::error_code error;
    const bool paid = std::filesystem::is_directory(parent / "Oxo Factory" / "Samples", error);
    return {paid ? parent / "Oxo Factory" : parent / "Factory", paid};
#else
    std::filesystem::path root;
#if defined(_WIN32)
    PWSTR programData = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramData, 0, nullptr, &programData)) && programData != nullptr) {
        root = std::filesystem::path(programData);
        CoTaskMemFree(programData);
    }
#else
    root = "/Library/Application Support";
#endif
    if (root.empty()) return {};
    const std::filesystem::path parent = root / "Oxo Music" / "Oxo Drums";
    std::error_code error;
    const bool paid = std::filesystem::is_directory(parent / "Oxo Factory" / "Samples", error);
    return {paid ? parent / "Oxo Factory" : parent / "Factory", paid};
#endif
}

inline std::filesystem::path PickFactoryRoot() { return PickFactoryState().folder; }

struct FactoryRootState {
    std::mutex mutex;
    PickedFactory picked = PickFactoryState();
};
inline FactoryRootState &FactoryRootRef() {
    static FactoryRootState state;
    return state;
}

inline std::filesystem::path FactoryRoot() {
    FactoryRootState &state = FactoryRootRef();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.picked.folder;
}

inline bool IsOxoFactoryInstalled() {
    FactoryRootState &state = FactoryRootRef();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.picked.oxoFactoryInstalled;
}

// Picks `FactoryRoot` again; true when it changed.
inline bool RepickFactoryRoot() {
    PickedFactory picked = PickFactoryState();
    FactoryRootState &state = FactoryRootRef();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (picked.folder == state.picked.folder && picked.oxoFactoryInstalled == state.picked.oxoFactoryInstalled) return false;
    state.picked = std::move(picked);
    return true;
}

// The user's library root and its sections (DrumsLibrary): `<library>/User`.
inline std::filesystem::path UserLibraryRoot() { return UserRoot(); }

// Preset documents (`.oxd`) like `Presets`, a Browser row of its own.
inline constexpr const char *kDemosFolderName = "Demos";

inline const char *SectionFolderName(DocumentKind kind) {
    switch (kind) {
        case DocumentKind::kTrack: return "Tracks";
        case DocumentKind::kKit: return "Kits";
        case DocumentKind::kPad: return "Pads";
        default: return "Presets";
    }
}

inline std::filesystem::path SectionRoot(DocumentKind kind) {
    const std::filesystem::path root = UserLibraryRoot();
    if (root.empty()) return root;
    return root / SectionFolderName(kind);
}

inline std::filesystem::path PresetsRoot() { return SectionRoot(DocumentKind::kPreset); }
inline std::filesystem::path TracksRoot() { return SectionRoot(DocumentKind::kTrack); }
inline std::filesystem::path KitsRoot() { return SectionRoot(DocumentKind::kKit); }
inline std::filesystem::path PadsRoot() { return SectionRoot(DocumentKind::kPad); }

// The user's own samples (`User/Samples`, a Browser row).
inline std::filesystem::path UserSamplesRoot() {
    const std::filesystem::path root = UserRoot();
    if (root.empty()) return root;
    return root / "Samples";
}

// Takes (`$LIBRARY/User/Recordings/<yyyyMMdd-HHmmss> <pad>.wav`): the engine writes
// the file, the document references it. Never purged.
inline std::filesystem::path RecordingsRoot() {
    const std::filesystem::path root = UserRoot();
    if (root.empty()) return root;
    return root / "Recordings";
}

// The audio editor's drag-out files (mac `Dragged Samples`). Hosts reference
// a dropped file IN PLACE, so nothing in here is ever deleted by the plugin;
// the Settings dialog's "Open library folder" is the user's way in.
inline std::filesystem::path DraggedSamplesRoot() {
    const std::filesystem::path root = GeneratedRoot();
    if (root.empty()) return root;
    return root / "Dragged Samples";
}

// Everything under the LIBRARY root, bytes (Settings "Open library folder
// (xx MB)"); 0 when absent.
inline std::uintmax_t StorageRootBytes() {
    const std::filesystem::path root = LibraryRoot();
    std::error_code ec;
    if (root.empty() || !std::filesystem::exists(root, ec)) return 0;
    std::uintmax_t total = 0;
    for (const auto &entry : std::filesystem::recursive_directory_iterator(
             root, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (entry.is_regular_file(ec)) total += entry.file_size(ec);
    }
    return total;
}

// ---- Clipboards --------------------------------------------------------------
//
// The mac uses the system pasteboard (one type shared with Oxo Simple for
// pads, `com.oxo.music.oxodrums.track` for tracks). Windows has no shared
// pasteboard between two plugin DLLs' custom types that survives the editor,
// so each clipboard is ONE FILE under the storage root: a copy made in one
// instance pastes in another and survives closing the editor. The pad
// clipboard is the pad's `.oxdpad` document with the audio EMBEDDED (the
// engine's PadDocument with no folder), the track clipboard the
// `oxo_drums_track` JSON.
inline std::filesystem::path PadClipboardPath() {
    const std::filesystem::path root = StorageRoot();
    if (root.empty()) return root;
    return root / "Clipboard" / "pad.oxdpad";
}

inline std::filesystem::path EngineClipboardPath() {
    const std::filesystem::path root = StorageRoot();
    if (root.empty()) return root;
    return root / "Clipboard" / "track.json";
}

// The sequencer's clipboards (mac pasteboard types
// `com.oxo.music.oxodrums.pattern` / `.padevents`): a whole pattern, one
// pad's EVENTS (every lane) in a pattern (`oxo_drums_pad_events`; "Copy pad
// w/ events" writes it beside the pad clipboard, see DrumsDocument.hpp
// PadEventsDoc).
inline std::filesystem::path PatternClipboardPath() {
    const std::filesystem::path root = StorageRoot();
    if (root.empty()) return root;
    return root / "Clipboard" / "pattern.json";
}

inline std::filesystem::path PadEventsClipboardPath() {
    const std::filesystem::path root = StorageRoot();
    if (root.empty()) return root;
    return root / "Clipboard" / "pad_events.json";
}

// Oxo Simple's own slot clipboard on this machine (its "Copy preset").
inline std::filesystem::path SimpleSlotClipboardPath() {
    const std::filesystem::path root = SimpleStorageRoot();
    if (root.empty()) return root;
    return root / "SlotClipboard" / "slot.oxs";
}

inline bool FileExists(const std::filesystem::path &path) {
    if (path.empty()) return false;
    std::error_code error;
    return std::filesystem::exists(path, error);
}

// The newest of the two pad clipboards (ours, Simple's); empty when none.
inline std::filesystem::path NewestPadClipboardPath() {
    const std::filesystem::path ours = PadClipboardPath();
    const std::filesystem::path simple = SimpleSlotClipboardPath();
    const bool haveOurs = FileExists(ours);
    const bool haveSimple = FileExists(simple);
    if (haveOurs && haveSimple) {
        std::error_code ec;
        const auto a = std::filesystem::last_write_time(ours, ec);
        const auto b = std::filesystem::last_write_time(simple, ec);
        return a >= b ? ours : simple;
    }
    if (haveOurs) return ours;
    if (haveSimple) return simple;
    return {};
}

// The EQ dialog's Copy / Paste: ONE file for every Oxo plugin on this
// machine (`Oxo Music/Clipboard/eq.json`, beside our storage root), so an EQ
// copied in Oxo Drums pastes in Oxo Simple and back. Payload = winui
// EncodeEqClipboard (the mac pasteboard's `com.oxo.music.eq` bytes).
inline std::filesystem::path EqClipboardPath() {
    const std::filesystem::path root = StorageRoot();
    if (root.empty()) return root;
    return root.parent_path() / "Clipboard" / "eq.json";
}

inline bool PadClipboardHasContent() { return !NewestPadClipboardPath().empty(); }
inline bool EngineClipboardHasContent() { return FileExists(EngineClipboardPath()); }
inline bool PatternClipboardHasContent() { return FileExists(PatternClipboardPath()); }
inline bool PadEventsClipboardHasContent() { return FileExists(PadEventsClipboardPath()); }

inline bool EnsureDirectory(const std::filesystem::path &path) {
    if (path.empty()) return false;
    std::error_code error;
    if (std::filesystem::exists(path, error)) return true;
    return std::filesystem::create_directories(path, error);
}

// ---- Names -------------------------------------------------------------------

// Fresh identity for a slot's audio (mac `UUID().uuidString`). The VALUE is
// never parsed — every consumer only asks "is this the same audio as before?"
// (the kernel loader, the waveform dialog's decode cache, the undo history's
// blob sharing) — so a random-hex id is as good as a real UUID, and needs no
// platform API.
inline std::string NewSampleID() {
    static std::mt19937_64 engine{std::random_device{}()};
    static const char *digits = "0123456789ABCDEF";
    std::string id;
    id.reserve(36);
    for (int group : {8, 4, 4, 4, 12}) {
        if (!id.empty()) id.push_back('-');
        for (int i = 0; i < group; ++i) {
            id.push_back(digits[engine() & 0xF]);
        }
    }
    return id;
}

inline bool IsAllowedStemCharacter(char c) {
    const unsigned char value = (unsigned char)c;
    if (value > 127) return true; // non-ASCII passes through (see the header)
    if ((value >= '0' && value <= '9') || (value >= 'A' && value <= 'Z') ||
        (value >= 'a' && value <= 'z')) {
        return true;
    }
    // SampleStore.allowedFileStemCharacters, minus the path separators, "%",
    // and the characters Windows/exFAT refuse (* ? " < > | \).
    static const std::string kExtra = " -_()[]{}.,;!'&+=@#$^~";
    return kExtra.find((char)value) != std::string::npos;
}

inline std::string EncodeFileStem(const std::string &name) {
    std::string stem;
    stem.reserve(name.size());
    for (char c : name) {
        if (IsAllowedStemCharacter(c)) {
            stem.push_back(c);
        } else {
            char escaped[4];
            std::snprintf(escaped, sizeof(escaped), "%%%02X", (unsigned char)c);
            stem += escaped;
        }
    }
    // A leading dot would hide the file, and every listing skips hidden files.
    if (!stem.empty() && stem.front() == '.') stem = "%2E" + stem.substr(1);
    return stem;
}

inline std::string DecodeFileStem(const std::string &stem) {
    std::string name;
    name.reserve(stem.size());
    for (std::size_t i = 0; i < stem.size(); ++i) {
        if (stem[i] == '%' && i + 2 < stem.size()) {
            const auto hex = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                return -1;
            };
            const int high = hex(stem[i + 1]);
            const int low = hex(stem[i + 2]);
            if (high >= 0 && low >= 0) {
                name.push_back((char)((high << 4) | low));
                i += 2;
                continue;
            }
        }
        name.push_back(stem[i]);
    }
    return name;
}

// `<encoded name>.<section extension>` (mac `PresetLibrary.fileURL`).
inline std::string DocumentFileName(const std::string &name, DocumentKind kind) {
    return EncodeFileStem(name) + "." + ExtensionForKind(kind);
}
inline std::string PresetFileName(const std::string &name) { return DocumentFileName(name, DocumentKind::kPreset); }

// ---- Listing / IO ------------------------------------------------------------

// A section's listing (mac `PresetLibrary.entries(in:)`): folders first, then
// the files of the section's kind (every extension that maps to it), each
// alphabetical on the DECODED name; hidden entries and the consolidated
// `<name>.samples` folders skipped.
inline constexpr const char *kConsolidatedSamplesFolderSuffix = ".samples";

inline bool IsConsolidatedSamplesFolderName(const std::string &name) {
    const std::size_t suffix = std::strlen(kConsolidatedSamplesFolderSuffix);
    if (name.size() < suffix) return false;
    for (std::size_t i = 0; i < suffix; ++i) {
        if (std::tolower((unsigned char)name[name.size() - suffix + i]) != kConsolidatedSamplesFolderSuffix[i]) return false;
    }
    return true;
}

// `<name>.samples` with the engine's file-stem rule (DrumsCore/SampleFiles.hpp
// SanitizeFileStem): separators and refused characters become '-', the
// trailing blanks / dots and the leading blanks go.
inline std::string ConsolidatedSamplesFolderName(const std::string &documentName) {
    std::string stem;
    for (unsigned char c : documentName) stem.push_back(c < 32 || std::strchr("/\\:*?\"<>|", (int)c) ? '-' : (char)c);
    while (!stem.empty() && (stem.back() == ' ' || stem.back() == '.')) stem.pop_back();
    stem.erase(0, std::min(stem.find_first_not_of(' '), stem.size()));
    return (stem.empty() ? std::string("sample") : stem) + kConsolidatedSamplesFolderSuffix;
}

inline std::vector<PresetEntry> ListDocuments(const std::filesystem::path &directory, DocumentKind kind) {
    std::vector<PresetEntry> folders;
    std::vector<PresetEntry> files;
    std::error_code error;
    if (directory.empty() || !std::filesystem::exists(directory, error)) return files;
    for (const auto &item : std::filesystem::directory_iterator(directory, error)) {
        const std::string filename = item.path().filename().string();
        if (filename.empty() || filename.front() == '.') continue;
        if (item.is_directory(error)) {
            if (IsConsolidatedSamplesFolderName(filename)) continue;
            folders.push_back({DecodeFileStem(filename), item.path(), 0, true});
            continue;
        }
        DocumentKind fileKind;
        if (!DocumentKindOf(item.path(), fileKind) || fileKind != kind) continue;
        PresetEntry entry;
        entry.name = DecodeFileStem(item.path().stem().string());
        entry.path = item.path();
        entry.sizeBytes = std::filesystem::file_size(item.path(), error);
        files.push_back(entry);
    }
    const auto byName = [](const PresetEntry &a, const PresetEntry &b) {
        return std::lexicographical_compare(
            a.name.begin(), a.name.end(), b.name.begin(), b.name.end(),
            [](char x, char y) { return std::tolower((unsigned char)x) < std::tolower((unsigned char)y); });
    };
    std::sort(folders.begin(), folders.end(), byName);
    std::sort(files.begin(), files.end(), byName);
    folders.insert(folders.end(), files.begin(), files.end());
    return folders;
}

inline std::vector<PresetEntry> ListPresets(const std::filesystem::path &directory) {
    return ListDocuments(directory, DocumentKind::kPreset);
}

namespace detail {
inline bool LessByFileName(const std::filesystem::path &a, const std::filesystem::path &b) {
    const std::string left = a.filename().string();
    const std::string right = b.filename().string();
    return std::lexicographical_compare(
        left.begin(), left.end(), right.begin(), right.end(),
        [](char x, char y) { return std::tolower((unsigned char)x) < std::tolower((unsigned char)y); });
}
} // namespace detail

inline std::vector<std::filesystem::path> ListSubdirectories(const std::filesystem::path &directory) {
    std::vector<std::filesystem::path> folders;
    std::error_code error;
    if (directory.empty() || !std::filesystem::exists(directory, error)) return folders;
    for (const auto &item : std::filesystem::directory_iterator(directory, error)) {
        const std::string filename = item.path().filename().string();
        if (filename.empty() || filename.front() == '.') continue;
        if (!item.is_directory(error)) continue;
        if (IsConsolidatedSamplesFolderName(filename)) continue;
        folders.push_back(item.path());
    }
    std::sort(folders.begin(), folders.end(), detail::LessByFileName);
    return folders;
}

// mac `SampleStore.fileSystemSafeName`: preset and sample labels are free text
// — keep them readable but legal as ONE path component.
inline std::string FileSystemSafeName(const std::string &raw) {
    std::string cleaned;
    cleaned.reserve(raw.size());
    for (char c : raw) {
        cleaned.push_back(c == '/' || c == '\\' || c == ':' ? '-' : c);
    }
    const auto notSpace = [](unsigned char c) { return std::isspace(c) == 0; };
    cleaned.erase(cleaned.begin(), std::find_if(cleaned.begin(), cleaned.end(), notSpace));
    cleaned.erase(std::find_if(cleaned.rbegin(), cleaned.rend(), notSpace).base(), cleaned.end());
    if (!cleaned.empty() && cleaned.front() == '.') cleaned.erase(cleaned.begin());
    return cleaned;
}

inline bool ReadFile(const std::filesystem::path &path, std::string &contents) {
    std::ifstream in(path, std::ios::in | std::ios::binary);
    if (!in.is_open()) return false;
    contents.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return true;
}

// The NEWEST pad clipboard came from "Copy pad w/ events" (its `events` = a
// non-empty array; Oxo Simple's never has one): Paste pad w/ events.
inline bool PadClipboardHasEvents() {
    const std::filesystem::path file = NewestPadClipboardPath();
    std::string contents;
    if (file.empty() || file != PadClipboardPath() || !ReadFile(file, contents)) return false;
    const nlohmann::json object = nlohmann::json::parse(contents, nullptr, false);
    return object.is_object() && object.contains("events") && object["events"].is_array() && !object["events"].empty();
}

// Write to a sibling temp file then rename: a crash mid-save must not leave a
// truncated preset where a good one was.
inline bool WriteFileAtomic(const std::filesystem::path &path, const std::string &contents) {
    if (path.empty()) return false;
    if (!EnsureDirectory(path.parent_path())) return false;
    std::filesystem::path temp = path;
    temp += ".tmp";
    {
        std::ofstream out(temp, std::ios::out | std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        out.write(contents.data(), (std::streamsize)contents.size());
        if (!out.good()) return false;
    }
    std::error_code error;
    std::filesystem::rename(temp, path, error);
    if (error) {
        // Windows refuses a rename onto an existing file.
        std::filesystem::remove(path, error);
        std::filesystem::rename(temp, path, error);
    }
    if (error) std::filesystem::remove(temp, error);
    return !error;
}

inline bool DeleteFile(const std::filesystem::path &path) {
    std::error_code error;
    return std::filesystem::remove(path, error);
}

inline int CountDocuments(const std::filesystem::path &directory, DocumentKind kind) {
    int count = 0;
    std::error_code error;
    if (directory.empty() || !std::filesystem::exists(directory, error)) return 0;
    for (const auto &item : std::filesystem::recursive_directory_iterator(directory, error)) {
        DocumentKind fileKind;
        if (!item.is_directory(error) && DocumentKindOf(item.path(), fileKind) && fileKind == kind) ++count;
    }
    return count;
}

// ---- Preferences -------------------------------------------------------------

// The mac's shared defaults (`OxoStorage.sharedDefaults`), key for key.
struct Preferences {
    bool tipsDismissed = false;
    // The Browser's FOLDERS list: absolute paths the user added with ADD. The
    // mac keeps security-scoped BOOKMARKS (sandboxed); Windows has no sandbox
    // to escape, so a plain path is the whole story.
    std::vector<std::string> sampleFolders;
    // Audio editor play modes (mac `audio_editor_midi_capture` / `_loop`).
    bool audioEditorMidiCapture = false;
    bool audioEditorLoop = false;
    // Audio editor Spectral mode brushes (mac `audio_editor_spectral_*`): the
    // chosen one, the size (pt) and intensity (%) both share.
    bool audioEditorSpectralAccentuate = false;
    int audioEditorSpectralSize = 40;
    int audioEditorSpectralIntensity = 50;
    // Audio editor Convert to Mono: the last source applied (mac
    // `audio_editor_mono_source`: "left" / "right" / "mix").
    std::string audioEditorMonoSource = "mix";
    // EQ dialog analyzer traces (mac `eq_analyzer_in` / `_out`), missing = ON.
    bool eqAnalyzerIn = true;
    bool eqAnalyzerOut = true;
    // The two LAUNCH GRIDS (patterns / scenes), 16ths, 16 = bar, 0 = now
    // (DrumsStore `launch_grid` / `scene_launch_grid`).
    int launchGrid = 0;
    int sceneLaunchGrid = 16;
    // PADS BAR "trigger sample" (`oxo.padTriggerOnPress`, missing = ON).
    bool padTriggerOnPress = true;
    // "Rename pad too" of the sample rename (`rename_pad_with_sample`),
    // missing = ON.
    bool renamePadWithSample = true;
    // Browser AUTOLOAD (SampleStore `browser_autoload`).
    bool browserAutoload = true;
    // "Consolidate samples" boxes of the SAVE dialogs (`consolidate_presets`
    // / `consolidate_tracks` / `consolidate_kits`; pads ride the kits' box).
    bool consolidatePresets = false;
    bool consolidateTracks = false;
    bool consolidateKits = false;
    // MIDI IN CAPTURE (SampleStore `midi_in_capture`), missing = ON.
    bool midiInCapture = true;
    // Audition MONITOR level of the browser preview (`audition_monitor_level`).
    int auditionMonitorLevel = 71;
    // BYPASS INDIVIDUAL OUTPUTS (menu, `bypass_individual_outputs`).
    bool bypassIndividualOutputs = false;
    // INPUT SYNC grid in quarter bars (`capture_sync_quarter_bars`).
    int captureSyncQuarterBars = 4;
    // Settings "Show help tooltips" (`show_help_tooltips`), missing = ON.
    bool showHelpTooltips = true;
    // Settings "Enable recording from Chrome extension (experimental)"
    // (`chrome_input_enabled`), missing = OFF: no INPUT CHROME, no server.
    bool chromeInputEnabled = false;
    // Settings > Shortcuts (`shortcuts`): the user's changes only, see
    // OxoWinShortcuts.h.
    nlohmann::json shortcuts = nlohmann::json::object();
    // The user's last editor width (`oxo.editorWidth`, design units at 100 %
    // display scale, 1360 = 100 %; 0 = never resized): where a NEW instance
    // opens. An instance keeps its own size in the session.
    int editorWidth = 0;
};

inline std::filesystem::path PreferencesPath() {
    const std::filesystem::path root = StorageRoot();
    if (root.empty()) return root;
    return root / "preferences.json";
}

inline Preferences LoadPreferences() {
    Preferences preferences;
    std::string contents;
    if (!ReadFile(PreferencesPath(), contents)) return preferences;
    const nlohmann::json root = nlohmann::json::parse(contents, nullptr, false);
    if (root.is_discarded() || !root.is_object()) return preferences;
    const auto readBool = [&root](const char *key, bool &target) {
        if (root.contains(key) && root[key].is_boolean()) target = root[key].get<bool>();
    };
    const auto readInt = [&root](const char *key, int &target) {
        if (root.contains(key) && root[key].is_number_integer()) target = root[key].get<int>();
    };
    readBool("tips_dismissed", preferences.tipsDismissed);
    readBool("audio_editor_midi_capture", preferences.audioEditorMidiCapture);
    readBool("audio_editor_loop", preferences.audioEditorLoop);
    if (root.contains("audio_editor_spectral_brush") && root["audio_editor_spectral_brush"].is_string()) {
        preferences.audioEditorSpectralAccentuate = root["audio_editor_spectral_brush"].get<std::string>() == "accentuate";
    }
    readInt("audio_editor_spectral_size", preferences.audioEditorSpectralSize);
    readInt("audio_editor_spectral_intensity", preferences.audioEditorSpectralIntensity);
    if (root.contains("audio_editor_mono_source") && root["audio_editor_mono_source"].is_string()) {
        preferences.audioEditorMonoSource = root["audio_editor_mono_source"].get<std::string>();
    }
    readBool("eq_analyzer_in", preferences.eqAnalyzerIn);
    readBool("eq_analyzer_out", preferences.eqAnalyzerOut);
    readInt("launch_grid", preferences.launchGrid);
    readInt("scene_launch_grid", preferences.sceneLaunchGrid);
    readBool("oxo.padTriggerOnPress", preferences.padTriggerOnPress);
    readBool("rename_pad_with_sample", preferences.renamePadWithSample);
    readBool("browser_autoload", preferences.browserAutoload);
    readBool("consolidate_presets", preferences.consolidatePresets);
    readBool("consolidate_tracks", preferences.consolidateTracks);
    readBool("consolidate_kits", preferences.consolidateKits);
    readBool("midi_in_capture_enabled", preferences.midiInCapture);
    readInt("audition_monitor_level", preferences.auditionMonitorLevel);
    readBool("bypass_individual_outputs", preferences.bypassIndividualOutputs);
    readInt("capture_sync_quarter_bars", preferences.captureSyncQuarterBars);
    readBool("show_help_tooltips", preferences.showHelpTooltips);
    readBool("chrome_input_enabled", preferences.chromeInputEnabled);
    readInt("oxo.editorWidth", preferences.editorWidth);
    if (root.contains("shortcuts") && root["shortcuts"].is_object()) preferences.shortcuts = root["shortcuts"];
    if (root.contains("sample_folders") && root["sample_folders"].is_array()) {
        for (const auto &entry : root["sample_folders"]) {
            if (entry.is_string()) preferences.sampleFolders.push_back(entry.get<std::string>());
        }
    }
    return preferences;
}

inline bool SavePreferences(const Preferences &preferences) {
    nlohmann::json root;
    root["tips_dismissed"] = preferences.tipsDismissed;
    root["sample_folders"] = preferences.sampleFolders;
    root["audio_editor_midi_capture"] = preferences.audioEditorMidiCapture;
    root["audio_editor_loop"] = preferences.audioEditorLoop;
    root["audio_editor_spectral_brush"] = preferences.audioEditorSpectralAccentuate ? "accentuate" : "attenuate";
    root["audio_editor_spectral_size"] = preferences.audioEditorSpectralSize;
    root["audio_editor_spectral_intensity"] = preferences.audioEditorSpectralIntensity;
    root["audio_editor_mono_source"] = preferences.audioEditorMonoSource;
    root["eq_analyzer_in"] = preferences.eqAnalyzerIn;
    root["eq_analyzer_out"] = preferences.eqAnalyzerOut;
    root["launch_grid"] = preferences.launchGrid;
    root["scene_launch_grid"] = preferences.sceneLaunchGrid;
    root["oxo.padTriggerOnPress"] = preferences.padTriggerOnPress;
    root["rename_pad_with_sample"] = preferences.renamePadWithSample;
    root["browser_autoload"] = preferences.browserAutoload;
    root["consolidate_presets"] = preferences.consolidatePresets;
    root["consolidate_tracks"] = preferences.consolidateTracks;
    root["consolidate_kits"] = preferences.consolidateKits;
    root["midi_in_capture_enabled"] = preferences.midiInCapture;
    root["audition_monitor_level"] = preferences.auditionMonitorLevel;
    root["bypass_individual_outputs"] = preferences.bypassIndividualOutputs;
    root["capture_sync_quarter_bars"] = preferences.captureSyncQuarterBars;
    root["show_help_tooltips"] = preferences.showHelpTooltips;
    root["chrome_input_enabled"] = preferences.chromeInputEnabled;
    root["shortcuts"] = preferences.shortcuts;
    root["oxo.editorWidth"] = preferences.editorWidth;
    return WriteFileAtomic(PreferencesPath(), root.dump(2));
}

// ---- MIDI-learn mappings -----------------------------------------------------
//
// The mac keeps these in their OWN defaults key (`midi_mappings_v1`,
// Shared/MIDIMappings.swift), NOT in the preferences — so they get their own
// file here, with the mac's dictionary shape: element id
// (`oxo::sampler::MidiMapElementId`) -> CC number. 0 / absent = unassigned, and
// CC 0 (Bank Select) cannot be learned, which is why 0 can double as "none".
//
// Plugin-global like the mac's: every instance reads the same table, and it
// survives the session (a preset never carries it).

inline std::filesystem::path MidiMappingsPath() {
    const std::filesystem::path root = StorageRoot();
    if (root.empty()) return root;
    return root / "midi_mappings.json";
}

inline std::vector<std::int32_t> LoadMidiMappings() {
    std::vector<std::int32_t> cc((std::size_t)oxo::sampler::kMidiMapElementCount, 0);
    std::string contents;
    if (!ReadFile(MidiMappingsPath(), contents)) return cc;
    const nlohmann::json root = nlohmann::json::parse(contents, nullptr, false);
    if (root.is_discarded() || !root.is_object()) return cc;
    for (int element = 0; element < oxo::sampler::kMidiMapElementCount; ++element) {
        const char *key = oxo::sampler::MidiMapElementId(element);
        if (!root.contains(key) || !root[key].is_number_integer()) continue;
        const int value = root[key].get<int>();
        if (value >= 1 && value <= 127) cc[(std::size_t)element] = value;
    }
    return cc;
}

inline bool SaveMidiMappings(const std::vector<std::int32_t> &cc) {
    nlohmann::json root = nlohmann::json::object();
    for (int element = 0; element < oxo::sampler::kMidiMapElementCount; ++element) {
        const std::int32_t value =
            (std::size_t)element < cc.size() ? cc[(std::size_t)element] : 0;
        // The mac writes every element, mapped or not (its `save()` loops all
        // cases) — same here, so the file reads as the whole table.
        root[oxo::sampler::MidiMapElementId(element)] = value;
    }
    return WriteFileAtomic(MidiMappingsPath(), root.dump(2));
}

// ---- Voice tuning table ---------------------------------------------------------
//
// The mac keeps it in its own defaults key (`voice_tuning_json_v2`,
// Shared/VoiceTuning.swift), the same JSON shape here as its own file:
// `{"voices": [{"lpf", "detune", "env1", "env2"} x N]}`. Absent / unreadable
// = the factory table (EngineCore/VoiceTuning.hpp). Plugin-global.

inline std::filesystem::path VoiceTuningPath() {
    const std::filesystem::path root = StorageRoot();
    if (root.empty()) return root;
    return root / "voice_tuning.json";
}

inline oxo::sampler::VoiceTuningConfig LoadVoiceTuning() {
    oxo::sampler::VoiceTuningConfig tuning; // factory
    std::string contents;
    if (!ReadFile(VoiceTuningPath(), contents)) return tuning;
    const nlohmann::json root = nlohmann::json::parse(contents, nullptr, false);
    if (root.is_discarded() || !root.is_object() || !root.contains("voices") || !root["voices"].is_array()) {
        return tuning;
    }
    static const char *const kKeys[oxo::sampler::kVoiceTuningParamCount] = {"lpf", "detune", "env1", "env2"};
    const nlohmann::json &voices = root["voices"];
    for (int v = 0; v < oxo::sampler::kVoicesPerSlot; ++v) {
        for (int p = 0; p < oxo::sampler::kVoiceTuningParamCount; ++p) {
            int value = 0;
            if ((std::size_t)v < voices.size() && voices[(std::size_t)v].is_object() &&
                voices[(std::size_t)v].contains(kKeys[p]) && voices[(std::size_t)v][kKeys[p]].is_number_integer()) {
                value = voices[(std::size_t)v][kKeys[p]].get<int>();
            }
            tuning.values[v][p] = std::clamp(value, -oxo::sampler::kVoiceTuningKnobMax,
                                             oxo::sampler::kVoiceTuningKnobMax);
        }
    }
    return tuning;
}

inline bool SaveVoiceTuning(const oxo::sampler::VoiceTuningConfig &tuning) {
    static const char *const kKeys[oxo::sampler::kVoiceTuningParamCount] = {"lpf", "detune", "env1", "env2"};
    nlohmann::json voices = nlohmann::json::array();
    for (int v = 0; v < oxo::sampler::kVoicesPerSlot; ++v) {
        nlohmann::json voice = nlohmann::json::object();
        for (int p = 0; p < oxo::sampler::kVoiceTuningParamCount; ++p) voice[kKeys[p]] = tuning.values[v][p];
        voices.push_back(std::move(voice));
    }
    nlohmann::json root;
    root["voices"] = std::move(voices);
    return WriteFileAtomic(VoiceTuningPath(), root.dump(2));
}

} // namespace storage
} // namespace vst3
} // namespace oxo
