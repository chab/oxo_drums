#pragma once

// KEYBOARD SHORTCUTS (Settings > Shortcuts, mac Shared/DrumsShortcuts.swift):
// the commands, their defaults and the user's changes. Stored in
// preferences.json under `shortcuts` as DIFFERENCES from the defaults
// (command id -> {key, modifiers}, key null = removed), so a new default
// reaches users who never touched it. Same ids, key names and modifier bits
// as the mac (NSEvent flags): the mac's COMMAND is Ctrl here, OPTION is Alt.
// One table per process (every instance shares it), re-read from the
// preferences when an editor opens and when Settings opens.

#include "vstgui/lib/events.h"
#include "../../../third_party/nlohmann_json/include/nlohmann/json.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>

namespace oxo {
namespace vst3 {
namespace shortcuts {

constexpr unsigned kShift = 1u << 17;
constexpr unsigned kAlt = 1u << 19;   // mac Option
constexpr unsigned kCtrl = 1u << 20;  // mac Command

// `key` = the character the key types without modifiers (lowercase), or a
// special key's name (`Shortcut.Key` on the mac).
struct Shortcut {
    std::string key;
    unsigned modifiers = 0;
    bool operator==(const Shortcut &other) const { return key == other.key && modifiers == other.modifiers; }
    bool operator!=(const Shortcut &other) const { return !(*this == other); }
};

enum class Command : int { kLiveRecord, kToggleMixer, kUndo, kRedo, kCount };
constexpr int kCommandCount = (int)Command::kCount;

struct CommandInfo {
    const char *id;
    const char *group;
    const char *title;
    std::optional<Shortcut> defaults;
    // Held down = the command again (undo / redo walk the history).
    bool repeats;
};

inline const std::array<CommandInfo, kCommandCount> &Commands() {
    static const std::array<CommandInfo, kCommandCount> table{{
        {"sequencer_record", "Sequencer", "Record", Shortcut{"r", 0}, false},
        {"view_mixer", "View", "Mixer", Shortcut{"m", 0}, false},
        {"undo", "Edit", "Undo", Shortcut{"z", kCtrl}, true},
        {"redo", "Edit", "Redo", Shortcut{"z", kCtrl | kShift}, true},
    }};
    return table;
}

inline const CommandInfo &Info(Command command) { return Commands()[(std::size_t)command]; }

class Store {
public:
    std::optional<Shortcut> shortcut(Command command) const {
        const auto &custom = overrides_[(std::size_t)command];
        return custom.has_value() ? *custom : Info(command).defaults;
    }

    std::optional<Command> command(const Shortcut &shortcut) const {
        for (int i = 0; i < kCommandCount; ++i) {
            if (this->shortcut((Command)i) == shortcut) return (Command)i;
        }
        return std::nullopt;
    }

    bool isCustom(Command command) const { return shortcut(command) != Info(command).defaults; }

    bool hasCustom() const {
        for (int i = 0; i < kCommandCount; ++i) {
            if (isCustom((Command)i)) return true;
        }
        return false;
    }

    // Sets (nullopt = clears) a command's shortcut; a command that had it
    // loses it and is returned.
    std::optional<Command> set(const std::optional<Shortcut> &shortcut, Command command) {
        std::optional<Command> displaced;
        if (shortcut.has_value()) {
            const std::optional<Command> other = this->command(*shortcut);
            if (other.has_value() && *other != command) {
                store(std::nullopt, *other);
                displaced = other;
            }
        }
        store(shortcut, command);
        return displaced;
    }

    void resetAll() { overrides_ = {}; }

    void load(const nlohmann::json &stored) {
        overrides_ = {};
        if (!stored.is_object()) return;
        for (int i = 0; i < kCommandCount; ++i) {
            const char *id = Info((Command)i).id;
            if (!stored.contains(id) || !stored[id].is_object()) continue;
            const nlohmann::json &entry = stored[id];
            if (entry.contains("key") && entry["key"].is_string()) {
                Shortcut shortcut{entry["key"].get<std::string>(), 0};
                if (entry.contains("modifiers") && entry["modifiers"].is_number_unsigned()) {
                    shortcut.modifiers = entry["modifiers"].get<unsigned>() & (kShift | kAlt | kCtrl);
                }
                store(shortcut, (Command)i);
            } else {
                store(std::nullopt, (Command)i);
            }
        }
    }

    nlohmann::json toJson() const {
        nlohmann::json stored = nlohmann::json::object();
        for (int i = 0; i < kCommandCount; ++i) {
            const auto &custom = overrides_[(std::size_t)i];
            if (!custom.has_value()) continue;
            nlohmann::json entry = nlohmann::json::object();
            if (custom->has_value()) {
                entry["key"] = (*custom)->key;
                entry["modifiers"] = (*custom)->modifiers;
            } else {
                entry["key"] = nullptr;
                entry["modifiers"] = 0;
            }
            stored[Info((Command)i).id] = entry;
        }
        return stored;
    }

private:
    void store(const std::optional<Shortcut> &shortcut, Command command) {
        auto &slot = overrides_[(std::size_t)command];
        if (shortcut == Info(command).defaults) slot.reset();
        else slot = shortcut;
    }

    // Outer empty = the default; inner empty = removed by the user.
    std::array<std::optional<std::optional<Shortcut>>, kCommandCount> overrides_{};
};

inline Store &Shared() {
    static Store store;
    return store;
}

// The key of a press (mac `DrumsShortcut(event:)`). Modifier-only presses
// and the Windows key give nothing.
inline std::optional<Shortcut> FromEvent(const VSTGUI::KeyboardEvent &event) {
    using VSTGUI::ModifierKey;
    using VSTGUI::VirtualKey;
    if (event.modifiers.has(ModifierKey::Super)) return std::nullopt;
    unsigned modifiers = 0;
    if (event.modifiers.has(ModifierKey::Shift)) modifiers |= kShift;
    if (event.modifiers.has(ModifierKey::Alt)) modifiers |= kAlt;
    if (event.modifiers.has(ModifierKey::Control)) modifiers |= kCtrl;
    const char *special = nullptr;
    switch (event.virt) {
        case VirtualKey::Space: special = "space"; break;
        case VirtualKey::Escape: special = "escape"; break;
        case VirtualKey::Back: special = "delete"; break;
        case VirtualKey::Delete: special = "forwardDelete"; break;
        case VirtualKey::Return:
        case VirtualKey::Enter: special = "return"; break;
        case VirtualKey::Tab: special = "tab"; break;
        case VirtualKey::Home: special = "home"; break;
        case VirtualKey::End: special = "end"; break;
        case VirtualKey::PageUp: special = "pageUp"; break;
        case VirtualKey::PageDown: special = "pageDown"; break;
        case VirtualKey::Left: special = "left"; break;
        case VirtualKey::Right: special = "right"; break;
        case VirtualKey::Up: special = "up"; break;
        case VirtualKey::Down: special = "down"; break;
        default: break;
    }
    if (special != nullptr) return Shortcut{special, modifiers};
    char32_t c = event.character;
    if (c >= 1 && c <= 26) c += U'a' - 1;  // a host may pass the control character
    if (c >= U'A' && c <= U'Z') c += U'a' - U'A';
    if (c <= 0x20 || c == 0x7F || (c >= 0xF700 && c <= 0xF8FF) || c > 0x10FFFF) return std::nullopt;
    std::string utf8;
    if (c < 0x80) {
        utf8 += (char)c;
    } else if (c < 0x800) {
        utf8 += (char)(0xC0 | (c >> 6));
        utf8 += (char)(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        utf8 += (char)(0xE0 | (c >> 12));
        utf8 += (char)(0x80 | ((c >> 6) & 0x3F));
        utf8 += (char)(0x80 | (c & 0x3F));
    } else {
        utf8 += (char)(0xF0 | (c >> 18));
        utf8 += (char)(0x80 | ((c >> 12) & 0x3F));
        utf8 += (char)(0x80 | ((c >> 6) & 0x3F));
        utf8 += (char)(0x80 | (c & 0x3F));
    }
    return Shortcut{utf8, modifiers};
}

// The command a press runs (mac `DrumsShortcut.candidates`): the key itself,
// then Backspace / Delete as each other, then Ctrl+Y = Redo (the Windows
// habit) while nothing else owns Ctrl+Y.
inline std::optional<Command> CommandFor(const Store &store, const VSTGUI::KeyboardEvent &event) {
    const std::optional<Shortcut> primary = FromEvent(event);
    if (!primary.has_value()) return std::nullopt;
    if (auto command = store.command(*primary)) return command;
    if (primary->key == "delete" || primary->key == "forwardDelete") {
        if (auto command = store.command(Shortcut{primary->key == "delete" ? "forwardDelete" : "delete", primary->modifiers})) {
            return command;
        }
    }
    if (*primary == Shortcut{"y", kCtrl}) return Command::kRedo;
    return std::nullopt;
}

// "Ctrl+Shift+Z", "R", "Space".
inline std::string Display(const Shortcut &shortcut) {
    std::string text;
    if (shortcut.modifiers & kCtrl) text += "Ctrl+";
    if (shortcut.modifiers & kAlt) text += "Alt+";
    if (shortcut.modifiers & kShift) text += "Shift+";
    static const std::array<std::pair<const char *, const char *>, 14> names{{
        {"space", "Space"}, {"escape", "Esc"}, {"delete", "Backspace"}, {"forwardDelete", "Delete"},
        {"return", "Enter"}, {"tab", "Tab"}, {"home", "Home"}, {"end", "End"}, {"pageUp", "Page Up"},
        {"pageDown", "Page Down"}, {"left", "Left"}, {"right", "Right"}, {"up", "Up"}, {"down", "Down"},
    }};
    for (const auto &[key, name] : names) {
        if (shortcut.key == key) return text + name;
    }
    std::string key = shortcut.key;
    for (char &ch : key) {
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
    }
    return text + key;
}

}  // namespace shortcuts
}  // namespace vst3
}  // namespace oxo
