#!/usr/bin/env python3
"""Check the factory content (default: the paid Shared/Resources/Oxo Factory;
--out Shared/Resources/Factory for the free starter).

Runs the installers' check (`convert_to_factory.py --check`: pack layout,
every ref `$FACTORY/Samples/...`, present (exact case), same audio as its
`sample_hash`, no embedded audio, no consolidated folder; warnings for the
same audio stored twice) PLUS: every sample is used by at least one document
(no orphan), with a per-pack orphan recap. --no-orphans skips that last check
(extra samples are fine while the factory grows).

--repair first re-points the documents (Demos, Presets, Tracks, Kits, Pads) whose
sample is missing (no such file in Samples/, exact case, or a ref outside the
factory): searched in Samples/ by audio (the layer's `sample_hash`), else by
file name (case-insensitive; a different audio under that name is refused,
several files of that name = the one whose folders match the ref's best).
A layer whose `display_file_name` (the name the user sees) is the old file
name (sans extension) takes the new one. Samples/ is never touched; what is
still not found is reported, as is.

Exit 1 when there is any error.

Usage: check_factory.py [--out DIR] [--no-orphans] [--repair [-n]]
"""

import argparse
import json
import posixpath
import re
import sys
from collections import Counter
from pathlib import Path

from convert_to_factory import (
    DEFAULT_OUT, FACTORY_SAMPLES, ORPHAN, FactoryView, check_factory, layers, print_list,
    sample_hasher, sample_rank)
from prepare_pack import (
    AIFF_EXTENSIONS, FAIL, OK, SAMPLE_PATH_RE, WARN, bold, dim, green, plural, red, yellow)


# ---- the repair --------------------------------------------------------------------------

DISPLAY_NAME_RE = re.compile(r'("display_file_name"\s*:\s*)("(?:[^"\\]|\\.)*")')


def ref_of(sample):
    return FACTORY_SAMPLES + sample[len("Samples/"):]


def display_name(ref):
    return posixpath.splitext(posixpath.basename(ref.replace("\\", "/")))[0]


def owners(text, positions):
    """{position: start of the innermost JSON object holding it}; positions =
    key starts (outside strings)."""
    want = sorted(positions)
    out, stack, k, in_string, i = {}, [], 0, False, 0
    while i < len(text) and k < len(want):
        c = text[i]
        if in_string:
            if c == "\\":
                i += 1
            elif c == '"':
                in_string = False
        else:
            if i == want[k]:
                out[i] = stack[-1] if stack else -1
                k += 1
            if c == '"':
                in_string = True
            elif c == "{":
                stack.append(i)
            elif c == "}":
                stack.pop()
        i += 1
    return out


def parts_of(ref):
    return [p.lower() for p in ref.replace("\\", "/").split("/") if p]


def tail_match(sample, ref):
    """How many trailing path parts (file name included) the sample shares with the ref."""
    count = 0
    for a, b in zip(reversed(parts_of(sample)), reversed(parts_of(ref))):
        if a != b:
            break
        count += 1
    return count


class SampleFinder:
    """The factory's Samples/ by audio and by file name."""

    def __init__(self, view, hash_of):
        self.view = view
        self.hashes = {}
        self.by_hash, self.by_name = {}, {}
        for rel in sorted(view.samples):
            digest = hash_of(rel) if Path(rel).suffix.lower() not in AIFF_EXTENSIONS else None
            self.hashes[rel] = digest
            if digest:
                self.by_hash.setdefault(digest, []).append(rel)
            self.by_name.setdefault(posixpath.basename(rel).lower(), []).append(rel)

    def present(self, ref):
        if not ref.startswith(FACTORY_SAMPLES):
            return False
        return posixpath.normpath("Samples/" + ref[len(FACTORY_SAMPLES):]) in self.view.samples

    def find(self, ref, want):
        """-> (sample rel, "by audio" / "by name") or (None, why)."""
        hits = self.by_hash.get(want, []) if want else []
        if hits:
            return min(hits, key=lambda rel: (-tail_match(rel, ref), sample_rank(rel))), "by audio"
        named = self.by_name.get(parts_of(ref)[-1] if parts_of(ref) else "", [])
        candidates = [rel for rel in named if not want or self.hashes[rel] is None]
        if not candidates:
            return None, ("not in Samples/" if not named else
                          "other audio under that name: " + ", ".join(ref_of(rel) for rel in named))
        best = max(tail_match(rel, ref) for rel in candidates)
        top = [rel for rel in candidates if tail_match(rel, ref) == best]
        if len(top) > 1:
            return None, "several files of that name: " + ", ".join(ref_of(rel) for rel in top)
        return top[0], "by name"


def rewrite(text, moves):
    """`text` with the moved `sample_path`s and, in the same layer, a
    `display_file_name` equal to the old file name -> (new text, names changed)."""
    paths = list(SAMPLE_PATH_RE.finditer(text))
    names = list(DISPLAY_NAME_RE.finditer(text))
    owner = owners(text, [m.start() for m in paths + names])
    edits, name_edits, renamed = [], [], {}
    for m in paths:
        old = json.loads(m.group(2))
        if moves.get(old):
            edits.append((m.start(2), m.end(2), moves[old]))
            renamed[owner[m.start()]] = (display_name(old), display_name(moves[old]))
    for m in names:
        old, new = renamed.get(owner[m.start()], (None, None))
        if old != new and json.loads(m.group(2)) == old:
            name_edits.append((m.start(2), m.end(2), new))
    for start, end, value in sorted(edits + name_edits, reverse=True):
        text = text[:start] + json.dumps(value, ensure_ascii=False) + text[end:]
    return text, len(name_edits)


def repair(out, dry_run):
    """-> (re-pointed lines, not found lines, warnings, {document rel: new text},
    display names changed)."""
    view = FactoryView(out)
    warnings = []
    finder = SampleFinder(view, sample_hasher(view, warnings))
    fixed, unresolved, rewritten, renamed = [], [], {}, 0
    for rel in sorted(view.documents):
        text = view.text(rel)
        try:
            data = json.loads(text)
        except ValueError:
            continue
        moves = {}
        for layer in layers(data):
            ref = layer.get("sample_path") or ""
            if not ref or ref in moves or finder.present(ref):
                continue
            found, how = finder.find(ref, layer.get("sample_hash") or "")
            moves[ref] = ref_of(found) if found else None
            if found:
                fixed.append(f"{rel}: {ref} -> {moves[ref]}  {dim(how)}")
            else:
                unresolved.append(f"{rel}: {ref}: {how}")
        if any(moves.values()):
            new_text, names = rewrite(text, moves)
            json.loads(new_text)
            rewritten[rel] = new_text
            renamed += names
    if not dry_run:
        for rel, text in rewritten.items():
            (out / rel).write_text(text, encoding="utf-8")
    return fixed, unresolved, warnings, rewritten, renamed


# ---- main ------------------------------------------------------------------------------

def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--out", type=Path, default=DEFAULT_OUT, help=f"the factory folder (default: {DEFAULT_OUT})")
    parser.add_argument("--repair", action="store_true",
                        help="first re-point the documents' missing samples at Samples/ (never moves a sample)")
    parser.add_argument("-n", "--dry-run", action="store_true", help="with --repair: report only, write nothing")
    parser.add_argument("--no-orphans", action="store_true", help="do not report samples no document uses")
    args = parser.parse_args()
    if args.dry_run and not args.repair:
        parser.error("--dry-run goes with --repair")
    out = args.out.expanduser().resolve()
    if not out.is_dir():
        sys.exit(red(f"No factory folder: {out}"))
    rewritten = {}
    if args.repair:
        print(bold(f"Oxo Drums factory repair: {out}") + (yellow("  [DRY RUN]") if args.dry_run else ""))
        fixed, unresolved, warnings, rewritten, renamed = repair(out, args.dry_run)
        if warnings:
            print(f"  {WARN} {yellow(plural(len(warnings), 'warning'))}")
            print_list(warnings, yellow)
        print(f"  {OK} {green(plural(len(fixed), 'reference'))} re-pointed in {plural(len(rewritten), 'document')}"
              + f", {plural(renamed, 'display name')} updated" + (yellow(" (would be)") if args.dry_run else ""))
        for line in fixed:
            print(f"  {line}")
        if unresolved:
            print(f"  {FAIL} {red(plural(len(unresolved), 'reference'))} not found")
            for line in unresolved:
                print(f"  {red(line)}")
        print()
    errors, warnings, documents, samples = check_factory(
        out, documents=rewritten if args.dry_run else None, orphans=not args.no_orphans)
    print(bold(f"Oxo Drums factory: {out}") + dim(f"  {plural(documents, 'document')}, {plural(samples, 'sample')}")
          + (yellow("  (the result of this dry run)") if args.dry_run else ""))
    if warnings:
        print(f"  {WARN} {yellow(plural(len(warnings), 'warning'))}")
        print_list(warnings, yellow)
    if not errors:
        print(f"  {OK} {green('no error')}")
        return
    print(f"  {FAIL} {red(plural(len(errors), 'error'))}")
    for line in errors:
        print(f"  {red(line)}")
    orphans = [line[:-len(ORPHAN)] for line in errors if line.endswith(ORPHAN)]
    if orphans:
        packs = Counter("/".join(rel.split("/")[:2]) for rel in orphans)
        print()
        print(bold("Orphans"))
        for pack, count in sorted(packs.items()):
            print(f"  {red(plural(count, 'orphan'))} in {pack}")
    sys.exit(1)


if __name__ == "__main__":
    main()
