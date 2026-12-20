//
//  DrumsShortcuts.swift
//  Oxo Drums — KEYBOARD SHORTCUTS (Settings > Shortcuts), mac only.
//
//  From Oxo Audio Editor's `Commands.swift` / Shortcuts pane. Every command
//  has a default, the user may change / remove each one; stored as
//  DIFFERENCES from the defaults (`shortcuts`, shared defaults: JSON
//  command id -> {key, modifiers}, key nil = removed) so a new default
//  reaches users who never touched it. Windows twin: `OxoWinShortcuts.h`
//  (same ids, key names and modifier bits, Command = Ctrl there).
//
//  The keys reach the commands through the VST3 bridge's key route
//  (`OxoVst3EditorHolder.handleShortcut`): only while the plugin has the
//  keyboard (the last click was in it), so the host keeps its own keys.
//

#if os(macOS)
import AppKit
import SwiftUI

enum DrumsCommand: String, CaseIterable, Identifiable {
    case liveRecord = "sequencer_record"
    case toggleMixer = "view_mixer"
    case undo, redo

    var id: String { rawValue }

    enum Group: String, CaseIterable {
        case sequencer = "Sequencer"
        case view = "View"
        case edit = "Edit"
    }

    var group: Group {
        switch self {
        case .liveRecord: return .sequencer
        case .toggleMixer: return .view
        case .undo, .redo: return .edit
        }
    }

    var title: String {
        switch self {
        case .liveRecord: return "Record"
        case .toggleMixer: return "Mixer"
        case .undo: return "Undo"
        case .redo: return "Redo"
        }
    }

    var defaultShortcut: DrumsShortcut? {
        switch self {
        case .liveRecord: return DrumsShortcut("r", [])
        case .toggleMixer: return DrumsShortcut("m", [])
        case .undo: return DrumsShortcut("z", .command)
        case .redo: return DrumsShortcut("z", [.command, .shift])
        }
    }

    /// Held down = the command again (undo / redo walk the history).
    var repeats: Bool { self == .undo || self == .redo }
}

/// A key + modifiers. `key` is the character the key types WITHOUT
/// modifiers (lowercase), or one of `Key`'s names for the special keys.
struct DrumsShortcut: Hashable, Codable {
    var key: String
    var modifiers: UInt

    static let relevantModifiers: NSEvent.ModifierFlags = [.command, .shift, .option, .control]

    init(_ key: String, _ modifiers: NSEvent.ModifierFlags) {
        self.key = key
        self.modifiers = modifiers.intersection(Self.relevantModifiers).rawValue
    }

    init(key: String, modifiers: UInt) {
        self.init(key, NSEvent.ModifierFlags(rawValue: modifiers))
    }

    var flags: NSEvent.ModifierFlags { NSEvent.ModifierFlags(rawValue: modifiers) }

    enum Key {
        static let space = "space", escape = "escape", delete = "delete", forwardDelete = "forwardDelete"
        static let returnKey = "return", tab = "tab", home = "home", end = "end", pageUp = "pageUp", pageDown = "pageDown"
        static let left = "left", right = "right", up = "up", down = "down"
    }

    /// keyCode → special key name (layout-independent keys).
    private static let specialKeys: [UInt16: String] = [
        49: Key.space, 53: Key.escape, 51: Key.delete, 117: Key.forwardDelete, 36: Key.returnKey, 76: Key.returnKey,
        48: Key.tab, 115: Key.home, 119: Key.end, 116: Key.pageUp, 121: Key.pageDown,
        123: Key.left, 124: Key.right, 125: Key.down, 126: Key.up,
    ]

    /// Modifier-only presses, function keys and dead keys give nil.
    init?(event: NSEvent) {
        let flags = event.modifierFlags.intersection(Self.relevantModifiers)
        if let special = Self.specialKeys[event.keyCode] {
            self.init(special, flags)
            return
        }
        guard let chars = event.characters(byApplyingModifiers: [])?.lowercased(), chars.count == 1,
              let scalar = chars.unicodeScalars.first, scalar.value >= 0x20, scalar.value < 0xF700 else { return nil }
        self.init(chars, flags)
    }

    /// The ways a key press can match a shortcut, best first: the key
    /// itself with every modifier (layout-aware: the Z key is "z" on any
    /// layout), then the CHARACTER it typed with ⇧ folded in (Swiss / French
    /// layouts type "=" as ⇧0, so ⌘⇧0 also matches ⌘=), then ⌫ / ⌦ as each
    /// other (either delete key runs what the other is bound to, unless it
    /// has its own binding).
    static func candidates(for event: NSEvent) -> [DrumsShortcut] {
        guard let primary = DrumsShortcut(event: event) else { return [] }
        var list = [primary]
        let flags = event.modifierFlags.intersection(relevantModifiers)
        if flags.contains(.shift), let typed = event.charactersIgnoringModifiers?.lowercased(), typed.count == 1,
           let scalar = typed.unicodeScalars.first, scalar.value >= 0x20, scalar.value < 0xF700, typed != primary.key {
            list.append(DrumsShortcut(typed, flags.subtracting(.shift)))
        }
        switch primary.key {
        case Key.forwardDelete: list.append(DrumsShortcut(Key.delete, flags))
        case Key.delete: list.append(DrumsShortcut(Key.forwardDelete, flags))
        default: break
        }
        return list
    }

    /// "⇧⌘Z", "R", "Space".
    var displayString: String {
        var s = ""
        if flags.contains(.control) { s += "⌃" }
        if flags.contains(.option) { s += "⌥" }
        if flags.contains(.shift) { s += "⇧" }
        if flags.contains(.command) { s += "⌘" }
        let names: [String: String] = [
            Key.space: "Space", Key.escape: "⎋", Key.delete: "⌫", Key.forwardDelete: "⌦", Key.returnKey: "↩",
            Key.tab: "⇥", Key.home: "↖", Key.end: "↘", Key.pageUp: "⇞", Key.pageDown: "⇟",
            Key.left: "←", Key.right: "→", Key.up: "↑", Key.down: "↓",
        ]
        return s + (names[key] ?? key.uppercased())
    }
}

/// The shortcut of every command: defaults + the user's changes. One per
/// process (every instance of the plugin shares it).
@Observable
final class DrumsShortcutStore {
    static let shared = DrumsShortcutStore()

    private static let defaultsKey = "shortcuts"
    /// command → shortcut, nil value = removed by the user.
    private var overrides: [String: DrumsShortcut?] = [:]

    /// On disk: command → {key, modifiers}, key nil = removed.
    private struct Stored: Codable {
        var key: String?
        var modifiers: UInt
    }

    private init() {
        if let data = OxoStorage.sharedDefaults.data(forKey: Self.defaultsKey),
           let stored = try? JSONDecoder().decode([String: Stored].self, from: data) {
            for (command, entry) in stored {
                overrides[command] = .some(entry.key.map { DrumsShortcut(key: $0, modifiers: entry.modifiers) })
            }
        }
    }

    func shortcut(for command: DrumsCommand) -> DrumsShortcut? {
        if let custom = overrides[command.rawValue] { return custom }
        return command.defaultShortcut
    }

    func command(for shortcut: DrumsShortcut) -> DrumsCommand? {
        DrumsCommand.allCases.first { self.shortcut(for: $0) == shortcut }
    }

    func isCustom(_ command: DrumsCommand) -> Bool { shortcut(for: command) != command.defaultShortcut }

    var hasCustom: Bool { DrumsCommand.allCases.contains { isCustom($0) } }

    /// Sets (nil = clears) a command's shortcut; a command that had it
    /// loses it. Returns that command.
    @discardableResult
    func set(_ shortcut: DrumsShortcut?, for command: DrumsCommand) -> DrumsCommand? {
        var displaced: DrumsCommand?
        if let shortcut, let other = self.command(for: shortcut), other != command {
            store(nil, for: other)
            displaced = other
        }
        store(shortcut, for: command)
        save()
        return displaced
    }

    func resetAll() {
        overrides.removeAll()
        save()
    }

    private func store(_ shortcut: DrumsShortcut?, for command: DrumsCommand) {
        if shortcut == command.defaultShortcut {
            overrides.removeValue(forKey: command.rawValue)
        } else {
            overrides[command.rawValue] = .some(shortcut)
        }
    }

    private func save() {
        let stored = overrides.mapValues { Stored(key: $0?.key, modifiers: $0?.modifiers ?? 0) }
        if let data = try? JSONEncoder().encode(stored) {
            OxoStorage.sharedDefaults.set(data, forKey: Self.defaultsKey)
        }
    }
}

/// The capture of Settings > Shortcuts (fed by the bridge's key route).
@Observable
final class DrumsShortcutRecorder {
    static let shared = DrumsShortcutRecorder()

    var recording: DrumsCommand?
    /// "⌘Z was used by “Undo”, which now has no shortcut."
    var notice: String?

    func capture(_ shortcut: DrumsShortcut) {
        guard let command = recording else { return }
        recording = nil
        if let displaced = DrumsShortcutStore.shared.set(shortcut, for: command) {
            notice = Self.displacedNotice(shortcut, displaced)
        } else {
            notice = nil
        }
    }

    static func displacedNotice(_ shortcut: DrumsShortcut, _ displaced: DrumsCommand) -> String {
        "\(shortcut.displayString) was used by “\(displaced.title)”, which now has no shortcut."
    }
}

// MARK: - Settings > Shortcuts

struct DrumsShortcutsPane: View {
    @Environment(\.oxoTheme) private var theme
    @Bindable private var recorder = DrumsShortcutRecorder.shared
    private var shortcuts = DrumsShortcutStore.shared

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("Click a shortcut, then press the new keys. Any key works, with or without modifiers; Esc cancels. Shortcuts work once Oxo Drums has the keyboard (after a click in it).")
                .font(.system(size: 10.5))
                .foregroundStyle(theme.dialogMutedText)
                .fixedSize(horizontal: false, vertical: true)
            ForEach(DrumsCommand.Group.allCases, id: \.self) { group in
                VStack(alignment: .leading, spacing: 2) {
                    Text(group.rawValue)
                        .font(.system(size: 11, weight: .semibold))
                        .foregroundStyle(theme.dialogMutedText)
                        .padding(.leading, 8)
                    Rectangle()
                        .fill(theme.dialogLine)
                        .frame(height: 1)
                        .padding(.bottom, 2)
                    let commands = DrumsCommand.allCases.filter { $0.group == group }
                    ForEach(Array(commands.enumerated()), id: \.element) { index, command in
                        DrumsShortcutRow(command: command, striped: index % 2 == 1)
                    }
                }
            }
            HStack(spacing: 12) {
                if let notice = recorder.notice {
                    Text(notice)
                        .font(.system(size: 11))
                        .foregroundStyle(theme.dialogAccent)
                        .lineLimit(2)
                        .fixedSize(horizontal: false, vertical: true)
                }
                Spacer(minLength: 0)
                ModalActionButtonLabeled(title: "Restore Defaults", enabled: shortcuts.hasCustom, pressHighlight: true) {
                    recorder.recording = nil
                    recorder.notice = nil
                    shortcuts.resetAll()
                }
            }
        }
    }
}

private struct DrumsShortcutRow: View {
    @Environment(\.oxoTheme) private var theme
    let command: DrumsCommand
    let striped: Bool
    @Bindable private var recorder = DrumsShortcutRecorder.shared
    private var shortcuts = DrumsShortcutStore.shared

    init(command: DrumsCommand, striped: Bool) {
        self.command = command
        self.striped = striped
    }

    var body: some View {
        let recording = recorder.recording == command
        let shortcut = shortcuts.shortcut(for: command)
        HStack(spacing: 8) {
            Text(command.title)
                .font(.system(size: 12, weight: .semibold))
                .foregroundStyle(theme.dialogText)
            Spacer(minLength: 0)
            iconButton("arrow.uturn.backward", visible: shortcuts.isCustom(command),
                       help: "Back to \(command.defaultShortcut?.displayString ?? "no shortcut")") {
                recorder.recording = nil
                recorder.notice = nil
                if let original = command.defaultShortcut, let displaced = shortcuts.set(original, for: command) {
                    recorder.notice = DrumsShortcutRecorder.displacedNotice(original, displaced)
                } else if command.defaultShortcut == nil {
                    shortcuts.set(nil, for: command)
                }
            }
            Button(action: {
                withoutAnimation {
                    recorder.notice = nil
                    recorder.recording = recording ? nil : command
                }
            }) {
                Text(recording ? "Type a shortcut…" : shortcut?.displayString ?? "—")
                    .font(.system(size: 12, weight: .semibold).monospacedDigit())
                    .foregroundStyle(recording ? theme.dialogAccent : theme.dialogText)
                    .frame(width: 160, height: 24)
                    .background(theme.dialogFieldBg)
                    .overlay(RoundedRectangle(cornerRadius: 4)
                        .stroke(recording ? theme.dialogAccent : theme.dialogBorder, lineWidth: 1))
                    .clipShape(RoundedRectangle(cornerRadius: 4))
                    .contentShape(Rectangle())
            }
            .buttonStyle(OxoInstantButtonStyle())
            .help(recording ? "Press the keys (click again to cancel)" : "Click to change")
            iconButton("xmark.circle.fill", visible: shortcut != nil, help: "No shortcut") {
                recorder.recording = nil
                recorder.notice = nil
                shortcuts.set(nil, for: command)
            }
        }
        .padding(.horizontal, 8)
        .frame(height: 32)
        .background(RoundedRectangle(cornerRadius: 5).fill(striped ? theme.dialogFieldBg.opacity(0.55) : Color.clear))
    }

    /// Kept in the layout when hidden: the fields stay in one column.
    private func iconButton(_ symbol: String, visible: Bool, help: String,
                            action: @escaping () -> Void) -> some View {
        Button(action: { withoutAnimation(action) }) {
            Image(systemName: symbol)
                .font(.system(size: 12, weight: .semibold))
                .foregroundStyle(theme.dialogMutedText)
                .frame(width: 20, height: 20)
                .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
        .opacity(visible ? 1 : 0)
        .allowsHitTesting(visible)
        .help(help)
    }
}
#endif
