// Windows-only implementation of the extern "C" function
// editor/OxoVst3EditorBridge.swift provides on macOS (editor/OxoVst3Bridge.h).
// No SwiftUI/AppKit/Foundation on Windows (see the "Windows VST3" section of
// AGENTS.md) — OxoDrumsController.mm calls the same symbol unchanged; this
// file supplies Windows' definition instead of linking the Swift editor
// library. Pure portable C++, no ObjC.
//
// The restored SESSION itself needs nothing here: Oxo Drums applies its host
// chunk in C++ (OxoDrumsVst3Engine::LoadHostState -> DocumentHost::
// ApplyToKernel) on every platform.

#include "editor/OxoVst3Bridge.h"

// The MIDI-learn table's Windows storage (`midi_mappings.json`).
#include "editor/OxoWinStorage.h"

#include <cstdint>
#include <vector>

// Headless MIDI-learn parity (mirrors the Swift @_cdecl of the same name): the
// controller pushes the persisted table as soon as the engine pointer arrives,
// so mapped CCs work in sessions whose editor never opens.
extern "C" void OxoVst3PushPersistedMIDIMappings(const OxoVst3EngineHooks *hooksPointer) {
    if (hooksPointer == nullptr) return;
    const OxoVst3EngineHooks &hooks = *hooksPointer;
    if (hooks.applyMidiMappings == nullptr) return;
    const std::vector<std::int32_t> values = oxo::vst3::storage::LoadMidiMappings();
    if (values.empty()) return;
    hooks.applyMidiMappings(hooks.engine, values.data(), (std::int32_t)values.size());
}
