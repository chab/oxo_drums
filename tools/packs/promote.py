#!/usr/bin/env python3
"""Promote the documents saved in the user library into the factory.

Every preset, track, kit and pad of `User/{Demos,Presets,Tracks,Kits,Pads}` (the
library of `prepare_pack.default_library`, `.samples` folders skipped) MOVES
into the paid factory, `Shared/Resources/Oxo Factory`:
  - a factory document of the same section and file name (case-insensitive,
    any pack folder) exists -> replaced in place (a tweaked factory preset);
  - none -> `<Section>/Oxo/<its path under User/<Section>>` (new; Pads, Demos
    and Presets: `<Section>/<its path under User/<Section>>`, no pack level —
    the factory demos sit loose in Demos/ / Presets/);
  - several -> refused (rename one first).
Every sample ref that is not a factory sample (a consolidated `.samples`
copy, a library file...) is re-pointed at the factory sample holding the SAME
AUDIO, whatever its name there (samples get renamed): the same file bytes,
else the same decoded WAV samples (channels, rate, frames, values: a Float32
copy of an Int16 factory file matches). Its `sample_hash` becomes the factory
file's; `display_file_name` / `source_file_name` / the pad's `name` equal to
the old file name follow the new one. Audio the factory lacks: refused, or
with --new-samples <dir> copied (once per audio) to `Samples/<dir>/` under its
file name. A document is promoted only if it then passes the factory check
where it lands (every ref `$FACTORY/Samples/...`, present, same audio as its
`sample_hash`, no embedded audio). Refused documents stay in User/ with the
reason. The plan is shown first, then "Promote? [y/N]" (a terminal only;
nothing is written otherwise). Then the factory check (orphans not reported).

The installed copy (`/Library/.../Oxo Factory`) is not touched: re-sync it by
hand unless it is a symlink to the repo.

Usage: promote.py [--new-samples DIR]   (DIR under Samples/, e.g. "Oxo/Vocal")
"""

import argparse
import json
import posixpath
import re
import shutil
import struct
import sys
from pathlib import Path

from check_factory import owners
from convert_to_factory import DEFAULT_OUT, FACTORY_SAMPLES, check_factory, layers, print_list
from prepare_pack import (
    CONSOLIDATED_SUFFIX, DOC_EXTENSIONS, DOC_FOLDERS, FACTORY, FAIL, OK, WARN, bold,
    default_library, dim, file_hash, green, plural, red, yellow)

NEW_PACK = "Oxo"
NO_PACK_SECTIONS = {"Pads", "Demos", "Presets"}


# ---- the samples, by audio -----------------------------------------------------------------

def wav_audio(path):
    """-> (channels, rate, frames, samples as exact floats) of a PCM / float WAV, else None."""
    try:
        raw = Path(path).read_bytes()
    except OSError:
        return None
    if raw[:4] != b"RIFF" or raw[8:12] != b"WAVE":
        return None
    i, fmt, data = 12, None, None
    while i + 8 <= len(raw):
        cid, size = raw[i:i + 4], struct.unpack("<I", raw[i + 4:i + 8])[0]
        body = raw[i + 8:i + 8 + size]
        if cid == b"fmt " and len(body) >= 16:
            fmt = body
        elif cid == b"data":
            data = body
        i += 8 + size + (size & 1)
    if fmt is None or data is None:
        return None
    tag, channels, rate, _, _, bits = struct.unpack("<HHIIHH", fmt[:16])
    if tag == 0xFFFE and len(fmt) >= 26:  # WAVE_FORMAT_EXTENSIBLE: the sub-format GUID
        tag = struct.unpack("<H", fmt[24:26])[0]
    if channels <= 0:
        return None
    if tag == 3 and bits == 32:
        values = struct.unpack(f"<{len(data) // 4}f", data[:len(data) // 4 * 4])
    elif tag == 1 and bits == 16:
        values = tuple(v / 32768 for v in struct.unpack(f"<{len(data) // 2}h", data[:len(data) // 2 * 2]))
    elif tag == 1 and bits == 24:
        values = tuple(int.from_bytes(data[k:k + 3], "little", signed=True) / 8388608
                       for k in range(0, len(data) - 2, 3))
    elif tag == 1 and bits == 32:
        values = tuple(v / 2147483648 for v in struct.unpack(f"<{len(data) // 4}i", data[:len(data) // 4 * 4]))
    else:
        return None
    return channels, rate, len(values) // channels, values


class FactorySamples:
    """The factory's Samples/ by file hash and by decoded audio (lazily)."""

    def __init__(self, factory):
        self.factory = factory
        self.paths = {p.relative_to(factory).as_posix(): p for p in sorted((factory / "Samples").rglob("*"))
                      if p.is_file() and not p.name.startswith(".")}
        self.hashes = {rel: file_hash(p) for rel, p in self.paths.items()}
        self.by_hash = {}
        for rel in sorted(self.paths):
            self.by_hash.setdefault(self.hashes[rel], rel)
        self._by_shape = None

    def by_audio(self, audio):
        if self._by_shape is None:
            self._by_shape = {}
            for rel, path in self.paths.items():
                if path.suffix.lower() == ".wav":
                    shape = self._shape(path)
                    if shape:
                        self._by_shape.setdefault(shape, []).append(rel)
        for rel in self._by_shape.get(audio[:3], []):
            if wav_audio(self.paths[rel])[3] == audio[3]:
                return rel
        return None

    @staticmethod
    def _shape(path):
        audio = wav_audio(path)
        return audio[:3] if audio else None


def expand(ref, doc_dir, library):
    for token, root in (("$PRESET", doc_dir), ("$LIBRARY", library), ("$FACTORY", FACTORY)):
        if ref.startswith(token + "/"):
            return root / ref[len(token) + 1:]
    return None if ref.startswith("$") else Path(ref)


KEY_RE = re.compile(r'"(sample_path|sample_hash|display_file_name|source_file_name|name|slot)"\s*:\s*'
                    r'("(?:[^"\\]|\\.)*"|\{)')


def stem(name):
    return posixpath.splitext(posixpath.basename(name))[0]


def repoint(text, moves):
    """`text` with each moved `sample_path` (moves = {old ref: (new ref, new hash)}) and, in
    the same object, its `sample_hash` and a `display_file_name` / `source_file_name` equal to
    the old file name; a pad `name` (beside its `slot`) equal to the old file stem."""
    found = list(KEY_RE.finditer(text))
    owner = owners(text, [m.start() for m in found])
    path_of, slot_of = {}, {}
    for m in found:
        if m.group(1) == "sample_path":
            path_of[owner[m.start()]] = json.loads(m.group(2))
        elif m.group(1) == "slot" and m.group(2) == "{":
            slot_of[owner[m.start()]] = m.start(2)
    edits = []
    for m in found:
        key, obj = m.group(1), owner[m.start()]
        if key == "slot" or m.group(2) == "{":
            continue
        old = path_of.get(slot_of.get(obj)) if key == "name" else path_of.get(obj)
        if old not in moves:
            continue
        new_ref, new_hash = moves[old]
        value, old_file, new_file = json.loads(m.group(2)), posixpath.basename(old), posixpath.basename(new_ref)
        if key == "sample_path":
            new = new_ref
        elif key == "sample_hash":
            new = new_hash
        elif key == "source_file_name" and value == old_file:
            new = new_file
        elif value == stem(old_file):
            new = stem(new_file)
        else:
            continue
        edits.append((m.start(2), m.end(2), new))
    for start, end, value in sorted(edits, reverse=True):
        text = text[:start] + json.dumps(value, ensure_ascii=False) + text[end:]
    return text


def match_samples(path, text, library, samples, new_dir, added):
    """-> (moves {old ref: (new ref, hash)}, lines, missing refs); `added` = {hash: (factory
    rel, source path)} of the samples this run copies (shared across documents)."""
    moves, lines, missing = {}, [], []
    for layer in layers(json.loads(text)):
        ref = layer.get("sample_path") or ""
        if not ref or ref in moves or ref in missing:
            continue
        if ref.startswith(FACTORY_SAMPLES) and posixpath.normpath(ref[len("$FACTORY/"):]) in samples.paths:
            continue
        source = expand(ref, path.parent, library)
        digest = file_hash(source) if source and source.is_file() else layer.get("sample_hash") or ""
        rel, how = samples.by_hash.get(digest), "same file"
        if not rel and source and source.is_file():
            audio = wav_audio(source)
            rel, how = (samples.by_audio(audio) if audio else None), "same audio"
        if not rel and digest in added:
            rel, how = added[digest][0], "added"
        if not rel and new_dir and source and source.is_file():
            rel = f"Samples/{new_dir}/{source.name}"
            taken = {r.lower() for r in samples.paths} | {r.lower() for r, _ in added.values()}
            if rel.lower() in taken:
                missing.append(ref)
                lines.append(f"{ref}: not in the factory, and {rel} is taken")
                continue
            added[digest], how = (rel, source), "added"
        if not rel:
            missing.append(ref)
            lines.append(f"{ref}: not in the factory" + ("" if source and source.is_file() else " (file missing)"))
            continue
        new_ref = "$FACTORY/" + rel
        moves[ref] = (new_ref, samples.hashes.get(rel) or digest)
        lines.append(f"{ref} -> {new_ref}  {dim(how)}")
    return moves, lines, missing


def user_documents(user):
    """-> [(section, path)] of the user's documents."""
    out = []
    for section in DOC_FOLDERS:
        root = user / section
        for path in sorted(root.rglob("*")) if root.is_dir() else []:
            if not path.is_file() or path.suffix.lower() not in DOC_EXTENSIONS:
                continue
            if any(p.name.endswith(CONSOLIDATED_SUFFIX) for p in path.relative_to(root).parents):
                continue
            out.append((section, path))
    return out


def factory_documents(factory, section):
    """{lowercased file name: [factory rel]} of one section."""
    by_name = {}
    root = factory / section
    for path in sorted(root.rglob("*")) if root.is_dir() else []:
        if path.is_file() and path.suffix.lower() in DOC_EXTENSIONS:
            by_name.setdefault(path.name.lower(), []).append(path.relative_to(factory).as_posix())
    return by_name


def plan(user, factory, library, new_dir=None):
    """-> ([(source, factory rel, "replace" / "new", text)], {refused source: why},
    {source: sample lines}, {factory sample rel: source path} to copy): each document
    re-pointed at the factory samples, then checked where it lands."""
    moves, refused, names = [], {}, {}
    for section, path in user_documents(user):
        if section not in names:
            names[section] = factory_documents(factory, section)
        hits = names[section].get(path.name.lower(), [])
        if len(hits) > 1:
            refused[path] = "several factory documents of that name: " + ", ".join(hits)
        elif hits:
            moves.append((path, hits[0], "replace"))
        else:
            pack = "" if section in NO_PACK_SECTIONS else NEW_PACK
            moves.append((path, (Path(section) / pack / path.relative_to(user / section)).as_posix(), "new"))
    targets = {}
    for source, rel, _ in moves:
        targets.setdefault(rel.lower(), []).append(source)
    for source, rel, _ in moves:
        if len(targets[rel.lower()]) > 1:
            refused[source] = f"another User document also goes to {rel}"
    moves = [m for m in moves if m[0] not in refused]
    samples, added, texts, sample_lines = FactorySamples(factory), {}, {}, {}
    for source, rel, _ in moves:
        text = source.read_text(encoding="utf-8")
        repoints, lines, missing = match_samples(source, text, library, samples, new_dir, added)
        sample_lines[source] = lines
        if missing:
            refused[source] = f"{plural(len(missing), 'sample')} not in the factory (--new-samples DIR copies them)"
            continue
        texts[source] = repoint(text, repoints) if repoints else text
        json.loads(texts[source])
    moves = [(source, rel, kind, texts[source]) for source, rel, kind in moves if source not in refused]
    copies = {rel: path for rel, path in added.values()}
    errors, _, _, _ = check_factory(factory, samples={rel: path for rel, path in copies.items()},
                                    documents={rel: text for _, rel, _, text in moves})
    for source, rel, _, _ in moves:
        own = [line[len(rel) + 2:] for line in errors if line.startswith(rel + ": ")]
        if own:
            refused[source] = "; ".join(own)
    moves = [m for m in moves if m[0] not in refused]
    used = {ref for _, _, _, text in moves for ref in re.findall(r'"\$FACTORY/(Samples/[^"]*)"', text)}
    return moves, refused, sample_lines, {rel: path for rel, path in copies.items() if rel in used}


def ask(question):
    if not sys.stdin.isatty():
        print(dim("  (not a terminal: nothing written)"))
        return False
    try:
        return input(f"\n{bold(question)} [y/N] ").strip().lower() in ("y", "yes")
    except EOFError:
        return False


def run(user, factory, library, new_dir=None):
    """-> exit code."""
    print(bold("Promote User documents into the factory") + dim(f"  {user} -> {factory}"))
    moves, refused, sample_lines, copies = plan(user, factory, library, new_dir)
    if not moves and not refused:
        print(f"  {OK} nothing to promote")
        return 0
    for source, rel, kind, _ in moves:
        print(f"  {green(kind.ljust(7))} {source.relative_to(user).as_posix()} -> {rel}")
        for line in sample_lines.get(source, []):
            print(f"            {dim(line)}")
    for rel, path in sorted(copies.items()):
        print(f"  {green('sample'.ljust(7))} {path.relative_to(user).as_posix()} -> {rel}")
    if refused:
        print(f"  {FAIL} {red(plural(len(refused), 'document'))} refused (stay in User/)")
        print_list([f"{source.relative_to(user).as_posix()}: {why}" for source, why in refused.items()], red)
        for source in refused:
            for line in sample_lines.get(source, []):
                if "not in the factory" in line:
                    print(f"    {red(line)}")
    if not moves or not ask(f"Promote {plural(len(moves), 'document')}"
                            + (f" and {plural(len(copies), 'new sample')}" if copies else "") + "?"):
        return 1 if refused else 0
    for rel, path in copies.items():
        target = factory / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(path, target)
    for source, rel, _, text in moves:
        target = factory / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text, encoding="utf-8")
        source.unlink()
        leftover = source.with_name(source.stem + CONSOLIDATED_SUFFIX)
        if leftover.is_dir():
            print(f"  {WARN} {yellow(f'{leftover.relative_to(user).as_posix()}/ left in User/ (delete it by hand)')}")
    print(f"  {OK} {green(plural(len(moves), 'document'))} promoted")
    errors, warnings, documents, samples = check_factory(factory)
    print()
    print(bold("Factory check") + dim(f"  {plural(documents, 'document')}, {plural(samples, 'sample')}"))
    if warnings:
        print(f"  {WARN} {yellow(plural(len(warnings), 'warning'))}")
        print_list(warnings, yellow)
    if errors:
        print(f"  {FAIL} {red(plural(len(errors), 'error'))}")
        print_list(errors, red)
    else:
        print(f"  {OK} {green('no error')}")
    if not FACTORY.is_symlink():
        print(dim(f"  {FACTORY} is a copy: re-sync it for the plugin to play the promoted documents"))
    return 1 if errors or refused else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--new-samples", metavar="DIR",
                        help="copy the audio the factory lacks to Samples/DIR/ (e.g. Oxo/Vocal)")
    args = parser.parse_args()
    new_dir = args.new_samples.strip("/") if args.new_samples else None
    if new_dir and (".." in new_dir.split("/") or not new_dir):
        parser.error("--new-samples: a folder under Samples/")
    library = default_library().expanduser()
    sys.exit(run(library / "User", DEFAULT_OUT, library, new_dir))


if __name__ == "__main__":
    main()
