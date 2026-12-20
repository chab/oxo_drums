#!/usr/bin/env python3
"""Fold the consolidated samples of a pack's documents into its Samples tree.

A pack = `Demos/ Kits/ Pads/ Presets/ Tracks/ Samples/` under the Oxo Drums library:
`User/` (no option) or `Packs/<name>/` (`--pack <name>`). Documents saved with
"Consolidate samples" each carry a `<name>.samples` copy of their audio; this
re-points them at `$LIBRARY/<pack>/Samples/...` so the pack holds each sample
once, and nothing outside the pack.

Per sample reference, the first rule that applies:
  1. already in the pack's Samples/ and the file exists -> ok
  2. the same AUDIO is in Samples/ (the document's `sample_hash`, or the
     bytes of the file it points at; file names do not matter, so sorting by
     hand and renaming is fine) -> link to it, drop the consolidated copy
  3. the document's file name (or `name`) contains a Samples/ sub-folder name
     (longest wins, case-insensitive) -> move the file there (COPY when it
     lives outside a `.samples` folder: the factory, an absolute path...)
  4. else -> unresolved, listed at the end with the pending file names
Then empty `.samples` folders go, and Samples/ files no document uses are
listed (kept). Re-running is safe.

Usage: prepare_pack.py [--pack NAME] [--dry-run] [--library PATH]
"""

import argparse
import hashlib
import json
import os
import re
import shutil
import sys
from pathlib import Path

DOC_FOLDERS = ("Demos", "Kits", "Pads", "Presets", "Tracks")
DOC_EXTENSIONS = {".oxd", ".oxdtrack", ".oxdkit", ".oxdpad"}
AIFF_EXTENSIONS = {".aif", ".aiff"}
CONSOLIDATED_SUFFIX = ".samples"
JUNK_FILES = {".DS_Store"}
SUPPORT = Path.home() / "Library/Application Support/Oxo Music/Oxo Drums"
# The installed factory the plug-in calls `$FACTORY`: the Oxo Factory (paid)
# when its Samples/ exists, else the free Factory (C++ `PickFactoryFolder`).
FACTORY_PARENT = Path("/Library/Application Support/Oxo Music/Oxo Drums")
FACTORY = FACTORY_PARENT / ("Oxo Factory" if (FACTORY_PARENT / "Oxo Factory/Samples").is_dir() else "Factory")
SAMPLE_PATH_RE = re.compile(r'("sample_path"\s*:\s*)("(?:[^"\\]|\\.)*")')

COLOR = sys.stdout.isatty() and not os.environ.get("NO_COLOR")


def paint(code, text):
    return f"\033[{code}m{text}\033[0m" if COLOR else text


def green(t): return paint("32", t)
def red(t): return paint("31", t)
def yellow(t): return paint("33", t)
def dim(t): return paint("2", t)
def bold(t): return paint("1", t)


OK = green("✓")
FAIL = red("✗")
WARN = yellow("!")


def plural(n, word):
    return f"{n} {word}{'' if n == 1 else 's'}"


def default_library():
    try:
        chosen = (SUPPORT / "library_location.txt").read_text(encoding="utf-8").strip()
        if chosen:
            return Path(chosen)
    except OSError:
        pass
    return Path.home() / "Music/Oxo Music/Oxo Drums"


def file_hash(path):
    """BLAKE2b-128 hex = the documents' `sample_hash` for a WAV file (the app
    keeps WAV bytes verbatim; an AIFF is hashed after its WAV conversion)."""
    h = hashlib.blake2b(digest_size=16)
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def is_under(path, root):
    try:
        Path(os.path.realpath(path)).relative_to(os.path.realpath(root))
        return True
    except ValueError:
        return False


def is_consolidated(path):
    return path.parent.name.endswith(CONSOLIDATED_SUFFIX)


class SampleIndex:
    """Every file of the pack's Samples/ by content hash and by name. A dry
    run adds the files it WOULD move, hashed from where they are now."""

    def __init__(self, root):
        self.by_hash = {}
        self.by_name = {}
        self.hashes = {}
        for path in sorted(root.rglob("*")):
            if path.is_file() and not path.name.startswith("."):
                self.add(path, self.hash_of(path))

    def hash_of(self, path):
        if path not in self.hashes:
            self.hashes[path] = file_hash(path)
        return self.hashes[path]

    def add(self, path, digest):
        self.by_hash.setdefault(digest, []).append(path)
        self.by_name.setdefault(path.name.lower(), []).append(path)

    def paths(self):
        return [p for paths in self.by_hash.values() for p in paths]

    def lookup(self, digest, name):
        """Files with that audio, the one named alike first."""
        hits = self.by_hash.get(digest, []) if digest else []
        return sorted(hits, key=lambda p: (p.name.lower() != name.lower(), str(p)))

    def named(self, name):
        return self.by_name.get(name.lower(), [])

    def taken(self, path):
        return path.exists() or path in self.named(path.name)


class Doc:
    def __init__(self, path, pack):
        self.path = path
        self.rel = path.relative_to(pack).as_posix()
        self.text = path.read_text(encoding="utf-8")
        self.json = json.loads(self.text)
        self.target = None
        self.mapping = {}
        self.counts = {"ok": 0, "moved": 0, "copied": 0, "linked": 0}
        self.pending = []
        self.missing = []
        self.warnings = []
        self.embedded = 0
        self.error = None

    def layers(self):
        stack = [self.json]
        while stack:
            node = stack.pop()
            if isinstance(node, dict):
                if "sample_path" in node or "sample_data" in node:
                    yield node
                stack.extend(node.values())
            elif isinstance(node, list):
                stack.extend(node)

    @property
    def unresolved(self):
        return bool(self.pending or self.missing or self.embedded or self.error)


class Preparer:
    def __init__(self, library, pack, dry_run):
        self.library = library
        self.pack = pack
        self.samples = pack / "Samples"
        self.dry_run = dry_run
        self.index = SampleIndex(self.samples)
        self.moved = {}
        self.kept = set()
        self.removed_files = []
        self.removed_folders = []
        self.leftovers = []
        self.subfolders = sorted(
            (p for p in self.samples.iterdir() if p.is_dir() and not p.name.startswith(".")),
            key=lambda p: -len(p.name))

    def rel(self, path):
        return path.relative_to(self.pack).as_posix()

    def expand(self, ref, doc_dir):
        for token, root in (("$PRESET", doc_dir), ("$LIBRARY", self.library), ("$FACTORY", FACTORY)):
            if ref == token:
                return root
            if ref.startswith(token + "/"):
                return root / ref[len(token) + 1:]
        return None if ref.startswith("$") else Path(ref)

    def make_ref(self, path):
        return "$LIBRARY/" + path.relative_to(self.library).as_posix()

    def match_target(self, doc):
        names = [doc.path.stem.lower(), str(doc.json.get("name", "")).lower()]
        for folder in self.subfolders:
            if any(folder.name.lower() in n for n in names if n):
                return folder
        return None

    def find_by_name(self, name, doc_dir):
        """The app's fallback for a stale ref: the same file name in the
        document's folder or one of its direct sub-folders."""
        for folder in [doc_dir] + sorted(p for p in doc_dir.iterdir() if p.is_dir()):
            if (folder / name).is_file():
                return folder / name
        return None

    def unique_dest(self, folder, name):
        dest = folder / name
        stem, ext, n = dest.stem, dest.suffix, 1
        while self.index.taken(dest):
            dest = folder / f"{stem}-{n}{ext}"
            n += 1
        return dest

    def remove_file(self, path):
        if path in self.removed_files:
            return
        self.removed_files.append(path)
        if not self.dry_run:
            path.unlink()

    def link(self, doc, src, hits):
        if len(hits) > 1:
            doc.warnings.append(f"same audio in {len(hits)} places: "
                                + ", ".join(self.rel(p) for p in hits))
        if src is not None:
            if is_consolidated(src):
                self.remove_file(src)
            self.moved[src] = hits[0]
        return self.make_ref(hits[0]), "linked"

    def resolve(self, doc, ref, want):
        """-> (new ref, kind) or (None, "pending" / "missing")."""
        path = self.expand(ref, doc.path.parent)
        if path is None:
            doc.missing.append((ref, "unknown root"))
            return None, "missing"
        if is_under(path, self.samples) and path.is_file():
            return ref, "ok"
        if path in self.moved:
            return self.make_ref(self.moved[path]), "linked"
        src = path if path.is_file() else self.find_by_name(path.name, doc.path.parent)
        digest = self.index.hash_of(src) if src is not None else want
        hits = self.index.lookup(digest, path.name)
        if not hits and src is not None and want and want != digest:
            hits = self.index.lookup(want, path.name)
        if hits:
            return self.link(doc, src, hits)
        if src is None:
            named = self.index.named(path.name)
            if named and path.suffix.lower() in AIFF_EXTENSIONS:
                doc.warnings.append(f"{path.name}: matched by NAME only (AIFF) -> {self.rel(named[0])}")
                return self.link(doc, None, named)
            why = f"audio differs from {self.rel(named[0])}" if named else "not found in Samples/"
            doc.missing.append((ref, why))
            return None, "missing"
        if doc.target is None:
            self.kept.add(os.path.realpath(src))
            doc.pending.append(ref if is_consolidated(src) else f"{ref}  (outside the pack)")
            return None, "pending"
        dest = self.unique_dest(doc.target, src.name)
        consolidated = is_consolidated(src)
        if not self.dry_run:
            (shutil.move if consolidated else shutil.copy2)(str(src), str(dest))
            self.index.hashes[dest] = digest
        self.index.add(dest, digest)
        self.moved[src] = dest
        return self.make_ref(dest), "moved" if consolidated else "copied"

    def process(self, doc):
        seen = set()
        for layer in doc.layers():
            ref = layer.get("sample_path") or ""
            if not ref:
                if layer.get("sample_data"):
                    doc.embedded += 1
                continue
            if ref in seen:
                continue
            seen.add(ref)
            new, kind = self.resolve(doc, ref, layer.get("sample_hash") or "")
            if new is None:
                continue
            doc.counts[kind] += 1
            if new != ref:
                doc.mapping[ref] = new
        if not doc.mapping:
            return

        def swap(m):
            new = doc.mapping.get(json.loads(m.group(2)))
            return m.group(0) if new is None else m.group(1) + json.dumps(new, ensure_ascii=False)

        text = SAMPLE_PATH_RE.sub(swap, doc.text)
        json.loads(text)
        if not self.dry_run:
            tmp = doc.path.with_name(doc.path.name + ".tmp")
            tmp.write_text(text, encoding="utf-8")
            os.replace(tmp, doc.path)
        doc.text = text

    def referenced(self, docs):
        paths = set(self.kept)
        for doc in docs:
            for layer in doc.layers():
                ref = layer.get("sample_path") or ""
                ref = doc.mapping.get(ref, ref)
                path = self.expand(ref, doc.path.parent) if ref else None
                if path is not None:
                    paths.add(os.path.realpath(path))
        return paths

    def sweep(self, docs):
        """Empty `.samples` folders go; a leftover nobody references goes too
        when Samples/ holds the same bytes, else it is reported."""
        used = self.referenced(docs)
        gone = lambda: set(self.removed_files) | set(self.moved)
        for folder_name in DOC_FOLDERS:
            root = self.pack / folder_name
            if not root.is_dir():
                continue
            for folder in sorted(root.rglob("*" + CONSOLIDATED_SUFFIX)):
                if not folder.is_dir():
                    continue
                for path in sorted(folder.iterdir()):
                    if path in gone() or path.name in JUNK_FILES or not path.is_file():
                        continue
                    if os.path.realpath(path) in used:
                        continue
                    if self.index.lookup(self.index.hash_of(path), path.name):
                        self.remove_file(path)
                    else:
                        self.leftovers.append(path)
                if not [p for p in folder.iterdir() if p not in gone() and p.name not in JUNK_FILES]:
                    self.removed_folders.append(folder)
                    if not self.dry_run:
                        shutil.rmtree(folder)

    def orphans(self, docs):
        """Files of Samples/ no document references (listed, kept)."""
        used = self.referenced(docs)
        return sorted(p for p in self.index.paths() if os.path.realpath(p) not in used)


def collect_docs(pack):
    docs, broken = [], []
    for folder_name in DOC_FOLDERS:
        root = pack / folder_name
        if not root.is_dir():
            continue
        for path in sorted(root.rglob("*")):
            if path.suffix.lower() not in DOC_EXTENSIONS or not path.is_file():
                continue
            if any(p.name.endswith(CONSOLIDATED_SUFFIX) for p in path.relative_to(root).parents):
                continue
            try:
                docs.append(Doc(path, pack))
            except (OSError, ValueError) as e:
                broken.append((path.relative_to(pack).as_posix(), str(e)))
    return docs, broken


def describe(doc, samples):
    c = doc.counts
    parts = [f"{key} {c[key]}" for key in ("moved", "copied", "linked") if c[key]]
    warn = f"  {WARN} {yellow(plural(len(doc.warnings), 'warning'))}" if doc.warnings else ""
    if doc.unresolved:
        why = []
        if doc.pending:
            why.append(f"{len(doc.pending)} pending, no Samples/ folder matches")
        if doc.missing:
            why.append(plural(len(doc.missing), "missing file"))
        if doc.embedded:
            why.append(f"{doc.embedded} embedded")
        if doc.error:
            why.append(doc.error)
        done = dim(f"  ({', '.join(parts)})") if parts else ""
        return f"{FAIL}  {red(', '.join(why))}{done}{warn}"
    if not parts:
        return f"{OK}  {dim('ok')}{warn}"
    where = (f"  {dim('→')} Samples/{doc.target.relative_to(samples).as_posix()}"
             if doc.target and (c["moved"] or c["copied"]) else "")
    return f"{OK}  {green(', '.join(parts))}{where}{warn}"


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--pack", metavar="NAME", help="prepare Packs/NAME (default: User)")
    parser.add_argument("-n", "--dry-run", action="store_true", help="report only, touch nothing")
    parser.add_argument("--library", type=Path, default=None, help="the Oxo Drums library root")
    args = parser.parse_args()

    library = (args.library or default_library()).expanduser()
    pack = library / "Packs" / args.pack if args.pack else library / "User"
    samples = pack / "Samples"
    if not pack.is_dir():
        sys.exit(red(f"No pack folder: {pack}"))
    if not samples.is_dir():
        sys.exit(red(f"No Samples folder: {samples}"))

    work = Preparer(library, pack, args.dry_run)
    docs, broken = collect_docs(pack)
    for doc in docs:
        doc.target = work.match_target(doc)
    # Docs with a target first: their samples land in Samples/ and the
    # unmatched ones (a mix of several kits) can link to them in the same run.
    docs.sort(key=lambda d: (d.target is None, d.rel.lower()))

    print(bold(f"Oxo Drums pack: {pack.relative_to(library).as_posix()}") + dim(f"  ({pack})")
          + (yellow("  [DRY RUN]") if args.dry_run else ""))
    width = max([len(d.rel) for d in docs] + [len(r) for r, _ in broken] + [10]) + 2
    for doc in docs:
        try:
            work.process(doc)
        except (OSError, ValueError) as e:
            doc.error = str(e)
        print(f"  {doc.rel.ljust(width)}{describe(doc, samples)}")
    for rel, error in broken:
        print(f"  {rel.ljust(width)}{FAIL}  {red('unreadable: ' + error)}")
    work.sweep(docs)
    orphans = work.orphans(docs)

    totals = {k: sum(d.counts[k] for d in docs) for k in ("moved", "copied", "linked")}
    unresolved = [d for d in docs if d.unresolved]
    warned = [d for d in docs if d.warnings]
    fixed = sum(1 for d in docs if d.mapping and not d.unresolved)
    print()
    print(bold("Summary") + (yellow("  (dry run, nothing written)") if args.dry_run else ""))
    print(f"  documents  {len(docs) + len(broken)}:  "
          f"{green(str(len(docs) - len(unresolved) - fixed) + ' ok')}, "
          f"{green(str(fixed) + ' fixed')}, "
          f"{(red if unresolved or broken else dim)(str(len(unresolved) + len(broken)) + ' unresolved')}")
    print(f"  samples    moved {totals['moved']}, copied {totals['copied']}, linked {totals['linked']}, "
          f"removed {plural(len(work.removed_files), 'duplicate')}")
    print(f"  folders    removed {plural(len(work.removed_folders), '.samples folder')}")
    print(f"  orphans    {(yellow if orphans else dim)(str(len(orphans)) + ' in Samples/, referenced by no document')}")

    if work.leftovers:
        print()
        print(yellow(bold("Unreferenced files left in .samples folders")))
        for path in work.leftovers:
            print(f"  {yellow(work.rel(path))}")

    if orphans:
        print()
        print(yellow(bold("Orphan samples (kept)")) + (red("  incomplete: unreadable documents above") if broken else ""))
        for path in orphans:
            print(f"  {yellow(work.rel(path))}")

    if warned:
        print()
        print(yellow(bold("Warnings")))
        for doc in warned:
            print(f"  {WARN} {doc.rel}")
            for warning in doc.warnings:
                print(f"      {yellow(warning)}")

    if unresolved or broken:
        print()
        print(red(bold("Unresolved")))
        for doc in unresolved:
            print(f"  {FAIL} {doc.rel}")
            for ref in doc.pending:
                print(f"      {red('pending')}  {ref}")
            for ref, why in doc.missing:
                print(f"      {red('missing')}  {ref}  {dim(why)}")
            if doc.embedded:
                print(f"      {red(str(doc.embedded) + ' embedded')}  {dim('audio with no file: re-save from the app')}")
            if doc.error:
                print(f"      {red(doc.error)}")
        for rel, error in broken:
            print(f"  {FAIL} {rel}  {red(error)}")
        sys.exit(1)


if __name__ == "__main__":
    main()
