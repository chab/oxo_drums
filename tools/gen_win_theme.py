#!/usr/bin/env python3
"""Generate the GENERATED tables of OxoWinTheme.h from Shared/OxoKnobTheme.swift.

Prints: ThemeColor enum, kThemeColorSpecs, ThemedKnob enum, kThemedKnobSpecs,
default bodies / dial. Paste into OxoWinTheme.h between the markers.
"""
import re
import sys

import os
swift = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "Shared", "OxoKnobTheme.swift")).read()

def enum_block(name):
    m = re.search(r"enum %s: String, CaseIterable \{(.*?)\n\}" % name, swift, re.S)
    return m.group(1)

def cases(block):
    out = []
    for line in block.split("\n"):
        line = line.strip()
        if not line.startswith("case ") or line.startswith("case ."):
            continue
        for part in line[5:].split(","):
            part = part.strip()
            if not part:
                continue
            m = re.match(r'(\w+)(?:\s*=\s*"([^"]+)")?', part)
            if m is None:
                continue
            ident, key = m.group(1), m.group(2) or m.group(1)
            out.append((ident, key))
    return out

colors = cases(enum_block("OxoThemeColor"))
defaults = dict(re.findall(r"case \.(\w+): return (0x[0-9A-Fa-f]+)", enum_block("OxoThemeColor")))
knobs = cases(enum_block("OxoThemedKnob"))
knob_keys = {k: f"knob_{k}" for k, _ in knobs}

bd = re.search(r"builtinDefault = OxoKnobTheme\((.*?)\n    // MARK", swift, re.S).group(1)
bodies = re.findall(r"0x[0-9A-Fa-f]{6}", re.search(r"bodies: \[(.*?)\]", bd, re.S).group(1))
dial = re.search(r"dials: Array\(repeating: (0x[0-9A-Fa-f]+)", bd).group(1)
slots = dict(re.findall(r"\.(\w+): (\d+)", re.search(r"slots: \[(.*?)\]", bd, re.S).group(1)))

print("enum class ThemeColor : int {")
for ident, _ in colors:
    print(f"    {ident},")
print("    Count\n};")
print("struct ThemeColorSpec { const char *key; std::uint32_t defaultRGBA; };")
print("inline constexpr ThemeColorSpec kThemeColorSpecs[] = {")
for ident, key in colors:
    print(f'    {{"{key}", {defaults[ident]}}},')
print("};")
print("static_assert(sizeof(kThemeColorSpecs) / sizeof(kThemeColorSpecs[0]) == (std::size_t)ThemeColor::Count);")
print()
print("enum class ThemedKnob : int {")
for ident, _ in knobs:
    print(f"    {ident},")
print("    Count\n};")
print("struct ThemedKnobSpec { const char *key; int defaultSlot; };")
print("inline constexpr ThemedKnobSpec kThemedKnobSpecs[] = {")
for ident, _ in knobs:
    print(f'    {{"{knob_keys[ident]}", {slots[ident]}}},')
print("};")
print("static_assert(sizeof(kThemedKnobSpecs) / sizeof(kThemedKnobSpecs[0]) == (std::size_t)ThemedKnob::Count);")
print()
print("inline constexpr std::uint32_t kThemeDefaultBodies[10] = {" + ", ".join(bodies) + "};")
print(f"inline constexpr std::uint32_t kThemeDefaultDial = {dial};")
