#!/usr/bin/env python3
"""Copy a prepared pack into the factory library, as one factory pack.

The factory is laid out by PACK inside each section:
`Factory/{Samples,Demos,Presets,Tracks,Kits}/<pack>/...` (Pads: category folders
only, no pack level) (`Factory/Samples/
<pack>/...` is part of every shipped sample path: never rename it after a
release). The source is a pack of the user's library, `User/` (no option) or
`Packs/<name>/` (`--pack`), already clean for `prepare_pack.py` (every sample
in its `Samples/`, no `.samples` folder): refused otherwise.

  pack/Samples/<x>          -> <out>/Samples/<name>/<x>
  pack/<Section>/<doc>      -> <out>/<Section>/<name>/<doc>
  refs to pack/Samples/<x>  -> `$FACTORY/Samples/<name>/<x>`

The source is never modified. The output is MERGED: other packs and other
files of the same pack stay; a document already there is replaced; a sample
already there with DIFFERENT audio stops the run (nothing written) unless
--force. A sample whose audio (file bytes) a HIGHER-ranked pack already ships
is not copied: its refs point at that copy (PACK_PRIORITY, then the other
packs by name). Then the whole factory is sanity-checked (also `--check`
alone): pack layout (loose `Demos/*.oxd` / `Presets/*.oxd` excepted; both sections optional), every ref `$FACTORY/Samples/...`, present, same audio as
its `sample_hash`, no embedded audio, no `.samples` folder; warnings for the
same audio stored twice and for the pack's samples no document uses. Same
audio twice -> "Fix duplicates? [y/N]" (a real run in a terminal): keeps the
best-ranked copy, re-points every factory document, deletes the others.

The default --out is the PAID factory, `Shared/Resources/Oxo Factory`; the
free starter (`Shared/Resources/Factory`) is checked with --out on it. --free
[DIR] (with --check) also checks that the free factory sits inside --out:
every file at the same path, same bytes (the Oxo Factory installer's gate).

Usage: convert_to_factory.py [--pack NAME] [--name PACK] [--out DIR] [-n] [--force]
       convert_to_factory.py --check [--out DIR] [--free [DIR]]
"""

import argparse
import json
import os
import posixpath
import shutil
import subprocess
import sys
from pathlib import Path

from prepare_pack import (
    AIFF_EXTENSIONS, CONSOLIDATED_SUFFIX, DOC_EXTENSIONS, DOC_FOLDERS, FAIL, JUNK_FILES, OK,
    SAMPLE_PATH_RE, WARN, Preparer, bold, collect_docs, default_library, dim, file_hash, green,
    plural, red, yellow)

REPO = Path(__file__).resolve().parents[2]
# The PAID factory (what packs are converted into) and the FREE starter the
# plug-in installer ships: every free file must be in the paid one, same
# path, same bytes (`check_free_subset`) — the plug-in shows ONE of them.
DEFAULT_OUT = REPO / "Shared/Resources/Oxo Factory"
FREE_FACTORY = REPO / "Shared/Resources/Factory"
SECTIONS = ("Samples",) + DOC_FOLDERS
FACTORY_SAMPLES = "$FACTORY/Samples/"
KEEP_FILES = JUNK_FILES | {".gitkeep"}
LOOSE_SECTIONS, LOOSE_EXTENSION = {"Demos", "Presets"}, ".oxd"  # the demos: Factory/{Demos,Presets}/*.oxd, no pack folder
OPTIONAL_SECTIONS = {"Demos", "Presets"}  # the Browser lists them only when present
LIST_LIMIT = 30
PACK_PRIORITY = ("Oxo",)
DUPLICATE = "same audio twice: "


def print_list(lines, paint):
    for line in lines[:LIST_LIMIT]:
        print(f"  {paint(line)}")
    if len(lines) > LIST_LIMIT:
        print(f"  {dim(f'... {len(lines) - LIST_LIMIT} more')}")


# ---- the source pack ---------------------------------------------------------------------

def precheck(library, pack):
    """`prepare_pack.py` would change nothing: -> (docs, preparer, problems)."""
    work = Preparer(library, pack, dry_run=True)
    docs, broken = collect_docs(pack)
    for doc in docs:
        doc.target = work.match_target(doc)
    problems = [f"{rel}: unreadable ({error})" for rel, error in broken]
    for doc in docs:
        work.process(doc)
        if doc.unresolved:
            problems.append(f"{doc.rel}: unresolved samples")
        elif doc.mapping:
            problems.append(f"{doc.rel}: {plural(len(doc.mapping), 'sample')} outside Samples/")
    for section in DOC_FOLDERS:
        for folder in sorted((pack / section).rglob("*" + CONSOLIDATED_SUFFIX)) if (pack / section).is_dir() else []:
            if folder.is_dir():
                problems.append(f"{work.rel(folder)}/: consolidated folder still there")
    return docs, work, problems


def pack_of(rel):
    return rel.split("/")[1]


def pack_rank(pack):
    """The copy of an audio the factory keeps: PACK_PRIORITY in order, then the other packs by name."""
    return (PACK_PRIORITY.index(pack) if pack in PACK_PRIORITY else len(PACK_PRIORITY), pack)


def sample_rank(rel, prefer=()):
    return pack_rank(pack_of(rel)) + (rel not in prefer, rel)


def plan_conversion(pack, name, out, docs, work):
    """-> (samples {dest: src}, documents {dest: text}, reused {pack sample: factory sample});
    dest relative to out. A sample whose audio a higher-ranked pack already ships is not
    copied: its refs point at that copy."""
    samples_root = os.path.realpath(work.samples)
    elsewhere = {}
    for rel, path in FactoryView(out).samples.items():
        if pack_of(rel) != name:
            elsewhere.setdefault(file_hash(path), []).append(rel)
    samples, reused = {}, {}
    for path in sorted(work.index.paths()):
        inside = path.relative_to(work.samples).as_posix()
        best = min(elsewhere.get(work.index.hash_of(path), []), key=sample_rank, default=None)
        if best and pack_rank(pack_of(best)) < pack_rank(name):
            reused[inside] = best
        else:
            samples[f"Samples/{name}/{inside}"] = path

    def factory_ref(doc, ref):
        path = work.expand(ref, doc.path.parent)
        rel = Path(os.path.relpath(os.path.realpath(path), samples_root)).as_posix()
        return FACTORY_SAMPLES + (reused[rel][len("Samples/"):] if rel in reused else f"{name}/{rel}")

    documents = {}
    for doc in docs:
        section = doc.rel.split("/", 1)[0]
        inside = doc.path.relative_to(pack / section).as_posix()

        def swap(m):
            ref = json.loads(m.group(2))
            return m.group(0) if not ref else m.group(1) + json.dumps(factory_ref(doc, ref), ensure_ascii=False)

        documents[f"{section}/{name}/{inside}"] = SAMPLE_PATH_RE.sub(swap, doc.text)
    return samples, documents, reused


def same_bytes(a, b):
    return a.stat().st_size == b.stat().st_size and file_hash(a) == file_hash(b)


DECODED_EXTENSIONS = {".flac"}


def flac_sample_hashes(paths):
    """{path: sample_hash} of FLAC files (their DECODED audio: tools/flac/
    flac_tool), None when this machine cannot tell (no compiler)."""
    sys.path.insert(0, str(REPO / "tools/flac"))
    try:
        import folder_to_flac
        folder_to_flac.build_tool()
    except (OSError, subprocess.CalledProcessError):
        return None
    out = {}
    for start in range(0, len(paths), 200):
        result = folder_to_flac.tool("hash", *paths[start:start + 200], check=False)
        if result.returncode != 0:
            return None
        for line in result.stdout.splitlines():
            digest, _, path = line.partition("  ")
            out[Path(path)] = digest
    return out


# ---- the factory check -------------------------------------------------------------------

class FactoryView:
    """The factory as it is on disk, or as it WILL be: `samples` / `documents`
    overlay the planned files (a dry run checks the result it describes)."""

    def __init__(self, out, samples=None, documents=None):
        self.out = out
        self.samples = {}
        self.documents = {}
        for section in SECTIONS:
            root = out / section
            for path in sorted(root.rglob("*")) if root.is_dir() else []:
                if not path.is_file() or path.name.startswith("."):
                    continue
                rel = path.relative_to(out).as_posix()
                if section == "Samples":
                    self.samples[rel] = path
                elif path.suffix.lower() in DOC_EXTENSIONS:
                    self.documents[rel] = path
        self.samples.update(samples or {})
        self.documents.update(documents or {})

    def text(self, rel):
        value = self.documents[rel]
        return value if isinstance(value, str) else value.read_text(encoding="utf-8")


def layers(node):
    stack = [node]
    while stack:
        node = stack.pop()
        if isinstance(node, dict):
            if "sample_path" in node or "sample_data" in node:
                yield node
            stack.extend(node.values())
        elif isinstance(node, list):
            stack.extend(node)


def sample_hasher(view, warnings):
    """-> hash_of(sample rel): the `sample_hash` its file holds, cached; None
    for a FLAC this machine cannot decode."""
    hashes = {}
    # FLAC hashes are of the decoded audio: they come from flac_tool; a
    # machine that cannot build it checks everything else.
    flac_files = [Path(p) for p in view.samples.values() if Path(p).suffix.lower() in DECODED_EXTENSIONS]
    flac_hashes = {}
    if flac_files:
        flac_hashes = flac_sample_hashes(flac_files)
        if flac_hashes is None:
            warnings.append(f"{len(flac_files)} FLAC samples: audio not checked (no flac_tool here)")
            flac_hashes = {}

    def hash_of(rel):
        if rel not in hashes:
            path = Path(view.samples[rel])
            hashes[rel] = flac_hashes.get(path) if path.suffix.lower() in DECODED_EXTENSIONS else file_hash(path)
        return hashes[rel]
    return hash_of


ORPHAN = ": orphan sample (no document uses it)"


def check_factory(out, samples=None, documents=None, added=(), orphans=False):
    """-> (errors, warnings, document count, sample count); `added` = the
    samples this run brings (the only ones checked for use); `orphans` = every
    sample no document uses is an error."""
    errors, warnings = [], []
    for section in SECTIONS:
        root = out / section
        if not root.is_dir():
            if section not in OPTIONAL_SECTIONS:
                errors.append(f"{section}/: missing section")
            continue
        for path in sorted(root.iterdir()):
            if section in LOOSE_SECTIONS and path.suffix.lower() == LOOSE_EXTENSION:
                continue
            if path.is_file() and path.name not in KEEP_FILES:
                errors.append(f"{section}/{path.name}: loose file, not in a pack folder")
        for folder in sorted(root.rglob("*" + CONSOLIDATED_SUFFIX)):
            if folder.is_dir():
                errors.append(f"{folder.relative_to(out).as_posix()}/: consolidated folder")
    view = FactoryView(out, samples, documents)
    hash_of = sample_hasher(view, warnings)
    used = set()
    for rel in sorted(view.documents):
        try:
            data = json.loads(view.text(rel))
        except (OSError, ValueError) as e:
            errors.append(f"{rel}: unreadable ({e})")
            continue
        seen = set()
        for layer in layers(data):
            ref = layer.get("sample_path") or ""
            if not ref:
                if layer.get("sample_data"):
                    errors.append(f"{rel}: embedded audio (no file)")
                continue
            if ref in seen:
                continue
            seen.add(ref)
            if not ref.startswith(FACTORY_SAMPLES):
                errors.append(f"{rel}: not a factory sample: {ref}")
                continue
            sample = posixpath.normpath("Samples/" + ref[len(FACTORY_SAMPLES):])
            if not sample.startswith("Samples/"):
                errors.append(f"{rel}: not in Samples/: {ref}")
                continue
            if sample not in view.samples:
                errors.append(f"{rel}: missing {ref}")
                continue
            used.add(sample)
            want = layer.get("sample_hash") or ""
            have = hash_of(sample) if Path(sample).suffix.lower() not in AIFF_EXTENSIONS else None
            if want and have is not None and have != want:
                errors.append(f"{rel}: audio differs from its sample_hash: {ref}")
    for group in duplicate_groups(view.samples, hash_of):
        warnings.append(DUPLICATE + " = ".join(group))
    for rel in sorted(set(added) - used):
        warnings.append(f"{rel}: no document uses it (shipped as a browsable sample)")
    if orphans:
        errors.extend(rel + ORPHAN for rel in sorted(set(view.samples) - used))
    return errors, warnings, len(view.documents), len(view.samples)


def check_free_subset(free, paid):
    """-> errors: a file of the free factory (sample or document) missing from
    the paid one at the same path, or with other bytes. With the Oxo Factory
    installed the plug-in no longer shows the free one: what the free starter
    ships (and what users saved against it) must be there too."""
    errors = []
    for path in sorted(p for p in free.rglob("*") if p.is_file() and p.name not in KEEP_FILES):
        rel = path.relative_to(free).as_posix()
        other = paid / rel
        if not other.is_file():
            errors.append(f"free {rel}: missing from {paid.name}")
        elif file_hash(path) != file_hash(other):
            errors.append(f"free {rel}: other bytes in {paid.name}")
    return errors


def duplicate_groups(samples, hash_of):
    by_hash = {}
    for rel in sorted(samples):
        h = hash_of(rel)
        if h is not None:
            by_hash.setdefault(h, []).append(rel)
    return [group for group in by_hash.values() if len(group) > 1]


# ---- the duplicates fix ------------------------------------------------------------------

def prune(folder, stop):
    while folder != stop and folder.is_dir() and all(p.name in JUNK_FILES for p in folder.iterdir()):
        for junk in folder.iterdir():
            junk.unlink()
        folder.rmdir()
        folder = folder.parent


def fix_duplicates(out, prefer=()):
    """Keeps the best-ranked copy of each audio (`sample_rank`; `prefer` = this
    run's samples, the tie-break inside one pack), re-points every factory
    document at it, deletes the other copies and the folders they empty.
    -> (documents rewritten, samples deleted)."""
    view = FactoryView(out)
    moves = {}
    for group in duplicate_groups(view.samples, lambda rel: file_hash(view.samples[rel])):
        keep = min(group, key=lambda rel: sample_rank(rel, prefer))
        moves.update({rel: keep for rel in group if rel != keep})
    refs = {FACTORY_SAMPLES + old[len("Samples/"):]: FACTORY_SAMPLES + new[len("Samples/"):]
            for old, new in moves.items()}

    def swap(m):
        ref = json.loads(m.group(2))
        new = refs.get(posixpath.normpath(ref)) if ref else None
        return m.group(0) if new is None else m.group(1) + json.dumps(new, ensure_ascii=False)

    rewritten = {}
    for rel in view.documents:
        text = view.text(rel)
        new = SAMPLE_PATH_RE.sub(swap, text)
        if new != text:
            json.loads(new)
            rewritten[rel] = new
    for rel, text in rewritten.items():
        (out / rel).write_text(text, encoding="utf-8")
    for rel in moves:
        (out / rel).unlink()
        prune((out / rel).parent, out / "Samples")
    return len(rewritten), len(moves)


def offer_fix(out):
    """Asks before fixing (an interactive terminal only; default No)."""
    if not sys.stdin.isatty():
        return False
    rule = "keeps one copy per audio: " + " > ".join(PACK_PRIORITY) + " > other packs, re-points the documents"
    try:
        answer = input(f"\n{bold('Fix duplicates?')} {dim(rule)} [y/N] ")
    except EOFError:
        return False
    return answer.strip().lower() in ("y", "yes")


def report_check(errors, warnings, documents, samples, dry_run=False):
    print()
    print(bold("Factory check") + dim(f"  {plural(documents, 'document')}, {plural(samples, 'sample')}")
          + (yellow("  (the result of this dry run)") if dry_run else ""))
    if warnings:
        print(f"  {WARN} {yellow(plural(len(warnings), 'warning'))}")
        print_list(warnings, yellow)
    if errors:
        print(f"  {FAIL} {red(plural(len(errors), 'error'))}")
        print_list(errors, red)
    else:
        print(f"  {OK} {green('no broken reference, layout ok')}")


# ---- main ------------------------------------------------------------------------------

def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--pack", metavar="NAME", help="convert Packs/NAME (default: User)")
    parser.add_argument("--name", metavar="PACK", help="the factory pack folder (default: the --pack name; "
                                                       "required for User)")
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT, help=f"the factory folder (default: {DEFAULT_OUT})")
    parser.add_argument("-n", "--dry-run", action="store_true", help="report only, write nothing")
    parser.add_argument("--force", action="store_true", help="replace factory samples whose audio differs")
    parser.add_argument("--check", action="store_true", help="only sanity-check the factory folder")
    parser.add_argument("--library", type=Path, default=None, help="the Oxo Drums library root")
    parser.add_argument("--free", type=Path, nargs="?", const=FREE_FACTORY, metavar="DIR",
                        help=f"with --check: also check that this free factory (default: {FREE_FACTORY}) "
                             "is inside --out (same paths, same bytes)")
    args = parser.parse_args()
    out = args.out.expanduser().resolve()

    if args.check:
        print(bold(f"Oxo Drums factory: {out}"))
        errors, warnings, documents, samples = check_factory(out)
        if args.free:
            free = args.free.expanduser().resolve()
            errors += check_free_subset(free, out) if free.is_dir() else [f"no free factory: {free}"]
        report_check(errors, warnings, documents, samples)
        sys.exit(1 if errors else 0)

    name = args.name or args.pack
    if not name:
        sys.exit(red("Converting User needs --name <factory pack folder>, e.g. --name MPC60"))
    if "/" in name or "\\" in name or name.startswith(".") or name != name.strip():
        sys.exit(red(f"Not a folder name: {name!r}"))
    library = (args.library or default_library()).expanduser()
    pack = library / "Packs" / args.pack if args.pack else library / "User"
    if not (pack / "Samples").is_dir():
        sys.exit(red(f"No pack with a Samples folder: {pack}"))
    if not out.is_dir():
        sys.exit(red(f"No factory folder: {out}"))

    print(bold(f"Oxo Drums: {pack.relative_to(library).as_posix()} -> factory pack {name}")
          + dim(f"  ({out})") + (yellow("  [DRY RUN]") if args.dry_run else ""))
    docs, work, problems = precheck(library, pack)
    if problems:
        print(f"  {FAIL} {red('the pack is not prepared: run tools/packs/prepare_pack.py first')}")
        print_list(problems, red)
        sys.exit(1)

    samples, documents, reused = plan_conversion(pack, name, out, docs, work)
    status = {"new": [], "updated": [], "unchanged": []}
    conflicts = []
    for rel, src in samples.items():
        dest = out / rel
        if not dest.exists():
            status["new"].append(rel)
        elif same_bytes(src, dest):
            status["unchanged"].append(rel)
        else:
            (status["updated"] if args.force else conflicts).append(rel)
    doc_status = {}
    for rel, text in documents.items():
        dest = out / rel
        old = dest.read_text(encoding="utf-8") if dest.is_file() else None
        doc_status[rel] = "new" if old is None else "unchanged" if old == text else "updated"

    width = max([len(r) for r in documents] + [10]) + 2
    for rel in sorted(documents):
        state = doc_status[rel]
        mark = f"{OK}  {dim(state)}" if state == "unchanged" else f"{OK}  {green(state)}" if state == "new" \
            else f"{WARN}  {yellow('updated (replaces the factory copy)')}"
        print(f"  {rel.ljust(width)}{mark}")
    print(f"  {(f'Samples/{name}/').ljust(width)}{OK}  "
          + ", ".join(f"{len(status[k])} {k}" for k in ("new", "updated", "unchanged"))
          + (f", {len(reused)} reused from other packs" if reused else ""))
    if conflicts:
        print()
        print(red(bold("Samples already in the factory with DIFFERENT audio")) + dim("  (--force replaces them)"))
        print_list(conflicts, red)
        print(red("Nothing written."))
        sys.exit(1)

    if not args.dry_run:
        for rel in status["new"] + status["updated"]:
            (out / rel).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(samples[rel], out / rel)
        for rel, text in documents.items():
            if doc_status[rel] != "unchanged":
                (out / rel).parent.mkdir(parents=True, exist_ok=True)
                (out / rel).write_text(text, encoding="utf-8")

    errors, warnings, n_docs, n_samples = check_factory(
        out, samples if args.dry_run else None, documents if args.dry_run else None, added=samples.keys())
    report_check(errors, warnings, n_docs, n_samples, args.dry_run)
    if not args.dry_run and any(w.startswith(DUPLICATE) for w in warnings) and offer_fix(out):
        rewritten, deleted = fix_duplicates(out, prefer=set(samples))
        print(f"  {OK} {plural(deleted, 'duplicate')} deleted, {plural(rewritten, 'document')} re-pointed")
        errors, warnings, n_docs, n_samples = check_factory(
            out, added=[rel for rel in samples if (out / rel).is_file()])
        report_check(errors, warnings, n_docs, n_samples)
    sys.exit(1 if errors else 0)


if __name__ == "__main__":
    main()
