#!/usr/bin/env python3
"""Oxo Simple presets (`.oxs`, audio embedded) -> factory pads (`.oxdpad`).

  <src>/<folder>/<name>.oxs -> <out>/Pads/<folder>/<name>.oxdpad
  the slot's `sample_data`  -> a WAV file under <out>/Samples/<pack>/<sub>/
                               (the blob byte for byte, ref `$FACTORY/...`)

One file per distinct AUDIO (BLAKE2b-128 = `sample_hash`), the first rule
that applies:
  1. the same audio is already under Samples/<pack>/ (a re-run, or a file
     moved / renamed by hand) -> referenced where it is
  2. the same audio is a file of Simple's factory (--simple-factory) -> its
     relative path
  3. the preset's `source_file_name` folder is a Samples/<pack>/ sub-folder
     -> there, under the source's name (` (<preset>)` when the name is taken
     or Simple's original is a different audio: an edited copy)
  4. a preset of the Loops folder -> Loops/, else Various/ (checked by hand)
Never overwrites a sample; pads are replaced. Re-running is safe: sort the
samples by hand, run again, the pads follow.

Usage: simple_to_pads.py [--src DIR] [--simple-factory DIR] [--out DIR] [--pack NAME] [-n]
"""

import argparse
import base64
import hashlib
import json
import sys
from pathlib import Path

from prepare_pack import FAIL, OK, WARN, bold, dim, plural, yellow

REPO = Path(__file__).resolve().parents[2]
SIMPLE = REPO.parent / "oxo_simple/Shared/Resources"
FALLBACK = "Various"
LOOPS = "Loops"


def blob_hash(data):
    return hashlib.blake2b(data, digest_size=16).hexdigest()


def index_files(root):
    """{hash: path relative to root} of every file under root (dot files skipped)."""
    found = {}
    for path in sorted(root.rglob("*")) if root.is_dir() else []:
        if path.is_file() and not path.name.startswith("."):
            found.setdefault(blob_hash(path.read_bytes()), path.relative_to(root).as_posix())
    return found


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--src", type=Path, default=SIMPLE / "Presets")
    ap.add_argument("--simple-factory", type=Path, default=SIMPLE / "Factory")
    ap.add_argument("--out", type=Path, default=REPO / "Shared/Resources/Oxo Factory")
    ap.add_argument("--pack", default="Oxo")
    ap.add_argument("-n", "--dry-run", action="store_true")
    args = ap.parse_args()

    samples_root = args.out / "Samples" / args.pack
    pads_root = args.out / "Pads"
    if not samples_root.is_dir():
        sys.exit(f"{FAIL} missing {samples_root}")
    subfolders = {p.name for p in samples_root.iterdir() if p.is_dir()}
    if FALLBACK not in subfolders:
        sys.exit(f"{FAIL} missing {samples_root / FALLBACK}")

    existing = index_files(samples_root)
    simple_factory = index_files(args.simple_factory)
    simple_names = {rel.lower() for rel in simple_factory.values()}
    taken = {rel.lower(): h for h, rel in existing.items()}

    presets = []
    for path in sorted(args.src.rglob("*.oxs")):
        doc = json.loads(path.read_text(encoding="utf-8"))
        if doc.get("format") != "oxo_simple_preset" or not isinstance(doc.get("slot"), dict):
            print(f"{WARN} {path.relative_to(args.src)}: not an Oxo Simple preset, skipped")
            continue
        slot = doc["slot"]
        data = base64.b64decode(slot.get("sample_data") or "")
        presets.append((path, doc, data, blob_hash(data) if data else ""))

    placed = {}   # hash -> (rel, rule)
    def claim(rel, h):
        key = rel.lower()
        if key in taken and taken[key] != h:
            return False
        taken[key] = h
        return True

    for path, doc, data, h in presets:
        if not h or h in placed:
            continue
        if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
            sys.exit(f"{FAIL} {path.relative_to(args.src)}: the embedded audio is not a WAV")
        if h in existing:
            placed[h] = (existing[h], "already there")
            continue
        slot = doc["slot"]
        source = Path(slot.get("source_file_name") or "")
        edited = False
        if h in simple_factory:
            source = Path(simple_factory[h])
            rule = "Simple's factory file"
        else:
            edited = bool(source.name) and source.as_posix().lower() in simple_names
            rule = "source folder"
        folder = source.parent.as_posix() if source.name and source.parent.as_posix() in subfolders else None
        if folder is None:
            folder = LOOPS if path.parent.name == LOOPS else FALLBACK
            rule = "Loops preset" if folder == LOOPS else "GUESS"
        stem = source.stem if source.name else (slot.get("display_file_name") or doc.get("name") or path.stem)
        suffix = source.suffix or ".wav"
        variant = f"{folder}/{stem} ({doc.get('name') or path.stem})"
        candidates = ([] if edited else [f"{folder}/{stem}{suffix}"]) + [f"{variant}{suffix}"]
        candidates += [f"{variant} {i}{suffix}" for i in range(2, 100)]
        rel = next(c for c in candidates if claim(c, h))
        placed[h] = (rel, rule)

    written = []
    for h, (rel, rule) in placed.items():
        if rule != "already there":
            written.append(rel)
            if not args.dry_run:
                target = samples_root / rel
                target.parent.mkdir(parents=True, exist_ok=True)
                with open(target, "xb") as f:
                    f.write(next(d for _, _, d, ph in presets if ph == h))

    pads = []
    for path, doc, data, h in presets:
        slot = dict(doc["slot"])
        slot.pop("sample_data", None)
        slot["sample_id"] = ""
        slot["source_folder_id"] = ""
        slot.setdefault("one_shot", False)
        if h:
            rel = placed[h][0]
            slot["sample_path"] = f"$FACTORY/Samples/{args.pack}/{rel}"
            slot["sample_hash"] = h
            slot["source_file_name"] = Path(rel).name
        else:
            slot["sample_path"] = ""
            slot.pop("sample_hash", None)
        pad = {"format": "oxo_drums_pad", "version": 1, "name": doc.get("name") or path.stem, "slot": slot}
        target = pads_root / path.relative_to(args.src).with_suffix(".oxdpad")
        pads.append(target.relative_to(args.out).as_posix())
        if not args.dry_run:
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(json.dumps(pad, ensure_ascii=False, sort_keys=True, separators=(",", ":")),
                              encoding="utf-8")

    print(bold(f"{args.pack}: {plural(len(pads), 'pad')}, {plural(len(placed), 'sample')}"
               f" ({len(written)} new)") + (yellow("  (dry run)") if args.dry_run else ""))
    by_rule = {}
    for rel, rule in placed.values():
        by_rule.setdefault(rule, []).append(rel)
    for rule in sorted(by_rule):
        print(f"  {rule}: {len(by_rule[rule])}")
        for rel in sorted(by_rule[rule]):
            print(f"    {dim(rel) if rule != 'GUESS' else yellow(rel)}")
    print(f"{OK} done" if not args.dry_run else f"{OK} nothing written")


if __name__ == "__main__":
    main()
