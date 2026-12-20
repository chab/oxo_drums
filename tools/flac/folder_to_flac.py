#!/usr/bin/env python3
"""Turn every WAV / AIFF of a folder tree into FLAC and re-point its documents.

Every `**/*.{wav,aif,aiff}` of the tree becomes `<same name>.flac` beside it
(`flac -8 --no-padding`), then checked BIT FOR BIT against the source by
flac_tool. Idempotent: a `.flac` already there with the source's samples is
kept. FLAC holds integer PCM only: a 32-bit float WAV becomes 16-bit when
every sample is exactly a 16-bit value, else 24-bit (bit-exact when they are
24-bit values, else rounded to the nearest 24-bit step, ~-144 dBFS), listed
with the depth chosen; the FLAC is checked bit for bit against that integer
WAV and the rounding against the float source.

Every Drums document of the tree (.oxd / .oxdtrack / .oxdkit / .oxdpad) whose
`sample_path` names a converted file — whatever its form: `$PRESET/...`
(the document's folder), `$LIBRARY/...` (--library), `$FACTORY/...`
(--factory-root), absolute — gets the `.flac` (same form, extension swapped)
and that layer's `sample_hash` follows. Text edit: the formatting stays.

  folder_to_flac.py <folder>            any tree: a pack, a User sub-folder...
  folder_to_flac.py --factory [DIR]     a factory library (default: the repo's);
                                        its `$FACTORY/...` refs = DIR itself

Sources are kept unless --remove-sources. CAREFUL: anything OUTSIDE the tree
that references a source (another document, a DAW session's chunk) still
points at the WAV — removing it makes that sample missing there.

Usage: folder_to_flac.py (<folder> | --factory [DIR]) [--library DIR]
                         [--factory-root DIR] [-n] [--remove-sources] [--jobs N]
"""

import argparse
import array
import concurrent.futures
import json
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path, PurePosixPath

REPO = Path(__file__).resolve().parents[2]
REPO_FACTORY = REPO / "Shared/Resources/Oxo Factory"
INSTALLED_PARENT = Path("/Library/Application Support/Oxo Music/Oxo Drums")
INSTALLED_FACTORY = INSTALLED_PARENT / ("Oxo Factory" if (INSTALLED_PARENT / "Oxo Factory/Samples").is_dir() else "Factory")
SUPPORT = Path.home() / "Library/Application Support/Oxo Music/Oxo Drums"
TOOL_DIR = REPO / "tools/flac"
TOOL = TOOL_DIR / "build/flac_tool"
SOURCE_EXTENSIONS = {".wav", ".aif", ".aiff"}
DOC_EXTENSIONS = {".oxd", ".oxdtrack", ".oxdkit", ".oxdpad"}
TOKENS = ("$PRESET/", "$LIBRARY/", "$FACTORY/")
SAMPLE_PATH_RE = re.compile(r'("sample_path"\s*:\s*)("(?:[^"\\]|\\.)*")')
SAMPLE_HASH_RE = re.compile(r'("sample_hash"\s*:\s*)"([0-9a-f]{32})"')


def build_tool():
    subprocess.run(["make", "-s", "-C", str(TOOL_DIR)], check=True)
    return TOOL


def tool(*args, check=True):
    return subprocess.run([str(TOOL), *map(str, args)], capture_output=True, text=True, check=check)


def hashes(paths):
    """{path: sample_hash} (the document's hash of each file's audio)."""
    out = {}
    paths = list(paths)
    for start in range(0, len(paths), 200):
        result = tool("hash", *paths[start:start + 200], check=False)
        for line in result.stdout.splitlines():
            digest, _, path = line.partition("  ")
            out[Path(path)] = digest
        if result.returncode != 0:
            sys.exit(f"flac_tool hash failed:\n{result.stderr}")
    return out


def default_library():
    """The Drums library root (Settings' "Library location", else the default)."""
    try:
        chosen = (SUPPORT / "library_location.txt").read_text(encoding="utf-8").strip()
        if chosen:
            return Path(chosen)
    except OSError:
        pass
    return Path.home() / "Music/Oxo Music/Oxo Drums"


def visible(path, root):
    """Not hidden, not inside a hidden folder (.git, .Trash...) of the tree."""
    return not any(part.startswith(".") for part in path.relative_to(root).parts)


def is_float_wav(path):
    """A WAV whose format tag (or extensible sub-format) is IEEE float (3)."""
    if path.suffix.lower() != ".wav":
        return False
    with open(path, "rb") as f:
        data = f.read(1 << 16)
    offset = 12
    while offset + 8 <= len(data):
        size = int.from_bytes(data[offset + 4:offset + 8], "little")
        if data[offset:offset + 4] == b"fmt ":
            tag = int.from_bytes(data[offset + 8:offset + 10], "little")
            if tag == 0xFFFE and size >= 40:
                tag = int.from_bytes(data[offset + 32:offset + 34], "little")
            return tag == 3
        offset += 8 + size + (size & 1)
    return False


def wav_chunks(data):
    """{chunk id: bytes} of a RIFF WAVE file."""
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise RuntimeError("not a RIFF WAVE file")
    chunks, offset = {}, 12
    while offset + 8 <= len(data):
        size = int.from_bytes(data[offset + 4:offset + 8], "little")
        chunks.setdefault(data[offset:offset + 4], data[offset + 8:offset + 8 + size])
        offset += 8 + size + (size & 1)
    return chunks


def float_wav_to_pcm(source, pcm_path):
    """Writes the 32-bit float WAV `source` as integer PCM to `pcm_path`:
    16-bit when every sample is exactly a 16-bit value, else 24-bit (rounded
    to the nearest step, clamped). -> (bits, samples rounded, max error in steps)."""
    chunks = wav_chunks(source.read_bytes())
    fmt, data = chunks.get(b"fmt "), chunks.get(b"data")
    if fmt is None or data is None:
        raise RuntimeError("no fmt / data chunk")
    channels, rate = int.from_bytes(fmt[2:4], "little"), int.from_bytes(fmt[4:8], "little")
    if int.from_bytes(fmt[14:16], "little") != 32:
        raise RuntimeError("float WAV that is not 32-bit")
    values = array.array("f")
    values.frombytes(data[: len(data) // 4 * 4])
    if sys.byteorder != "little":
        values.byteswap()
    scale16 = 32768.0
    if all((v * scale16).is_integer() and -32768 <= v * scale16 <= 32767 for v in values):
        bits, ints, rounded, error = 16, array.array("h", (int(v * scale16) for v in values)), 0, 0.0
    else:
        bits, scale, top = 24, 8388608.0, 8388607
        ints, rounded, error = array.array("i", bytes(4 * len(values))), 0, 0.0
        for i, v in enumerate(values):
            exact = v * scale
            q = max(-top - 1, min(top, math.floor(exact + 0.5)))
            if q != exact:
                rounded += 1
                error = max(error, abs(q - exact))
            ints[i] = q
    if sys.byteorder != "little":
        ints.byteswap()
    raw = ints.tobytes()
    if bits == 24:
        packed = bytearray(len(ints) * 3)
        packed[0::3], packed[1::3], packed[2::3] = raw[0::4], raw[1::4], raw[2::4]
        raw = bytes(packed)
    block = channels * bits // 8
    header = (b"fmt " + (16).to_bytes(4, "little") + (1).to_bytes(2, "little")
              + channels.to_bytes(2, "little") + rate.to_bytes(4, "little")
              + (rate * block).to_bytes(4, "little") + block.to_bytes(2, "little") + bits.to_bytes(2, "little"))
    body = b"WAVE" + header + b"data" + len(raw).to_bytes(4, "little") + raw + (b"\0" if len(raw) & 1 else b"")
    pcm_path.write_bytes(b"RIFF" + len(body).to_bytes(4, "little") + body)
    return bits, rounded, error


def convert(source, target, dry_run):
    """-> 'kept' | 'converted' | 'would convert' | 'float WAV -> ...'; raises on failure."""
    if is_float_wav(source):
        return convert_float(source, target, dry_run)
    if target.exists() and tool("same", source, target, check=False).returncode == 0:
        return "kept"
    if dry_run:
        return "would convert"
    part = target.with_name(target.name + ".part")
    encoded = subprocess.run(["flac", "-8", "--no-padding", "-s", "-f", str(source), "-o", str(part)],
                             capture_output=True, text=True)
    if encoded.returncode != 0:
        part.unlink(missing_ok=True)
        raise RuntimeError(f"flac: {encoded.stderr.strip()}")
    same = tool("same", source, part, check=False)
    if same.returncode != 0:
        part.unlink(missing_ok=True)
        raise RuntimeError("the FLAC does not read back as the source: " + (same.stdout + same.stderr).strip())
    os.replace(part, target)
    return "converted"


def convert_float(source, target, dry_run):
    """A 32-bit float WAV -> integer FLAC (see the module doc)."""
    with tempfile.TemporaryDirectory() as scratch:
        pcm = Path(scratch) / "pcm.wav"
        bits, rounded, error = float_wav_to_pcm(source, pcm)
        if error > 0.5:
            raise RuntimeError(f"rounding error {error:.3f} steps (clipped float samples?)")
        what = f"float WAV -> {bits}-bit FLAC, " + (f"{rounded} samples rounded" if rounded else "exact")
        if target.exists() and tool("same", pcm, target, check=False).returncode == 0:
            return "kept"
        if dry_run:
            return f"would convert {what}"
        part = target.with_name(target.name + ".part")
        encoded = subprocess.run(["flac", "-8", "--no-padding", "-s", "-f", str(pcm), "-o", str(part)],
                                 capture_output=True, text=True)
        same = tool("same", pcm, part, check=False) if encoded.returncode == 0 else encoded
        if same.returncode != 0:
            part.unlink(missing_ok=True)
            raise RuntimeError(f"flac: {(same.stdout + same.stderr).strip()}")
    os.replace(part, target)
    return what


class Refs:
    """Expands a document's `sample_path` the way the engine does
    (DrumsCore/SampleFiles.hpp ExpandSampleRef) to tell which converted
    source it names."""

    def __init__(self, sources, library, factories):
        self.by_real = {os.path.realpath(s): s for s in sources}
        self.library = library
        self.factories = factories

    def candidates(self, ref, doc):
        if ref.startswith("$PRESET/"):
            return [doc.parent / ref[len("$PRESET/"):]]
        if ref.startswith("$LIBRARY/"):
            return [self.library / ref[len("$LIBRARY/"):]]
        if ref.startswith("$FACTORY/"):
            return [root / ref[len("$FACTORY/"):] for root in self.factories]
        return [Path(ref)]

    def source(self, ref, doc):
        """The converted source `ref` names in `doc`, else None."""
        if PurePosixPath(ref).suffix.lower() not in SOURCE_EXTENSIONS:
            return None
        for candidate in self.candidates(ref, doc):
            hit = self.by_real.get(os.path.realpath(candidate))
            if hit is not None:
                return hit
        return None


def layers(node):
    """Every dict carrying a `sample_path` (the slot, its round-robin layers)."""
    stack = [node]
    while stack:
        node = stack.pop()
        if isinstance(node, dict):
            if isinstance(node.get("sample_path"), str):
                yield node
            stack.extend(node.values())
        elif isinstance(node, list):
            stack.extend(node)


def repoint(doc, refs, old_hash, new_hash, extension):
    """-> (new text or None, refs changed, warnings)."""
    text = doc.read_text(encoding="utf-8")
    try:
        data = json.loads(text)
    except ValueError as error:
        return None, 0, [f"{doc}: unreadable JSON ({error})"]
    ref_map, hash_map, kept_hashes = {}, {}, set()
    for layer in layers(data):
        ref = layer["sample_path"]
        source = refs.source(ref, doc) if ref else None
        digest = layer.get("sample_hash") or ""
        if source is None:
            kept_hashes.add(digest)
            continue
        ref_map[ref] = ref[: len(ref) - len(PurePosixPath(ref).suffix)] + extension
        target = source.with_suffix(extension)
        if digest and source in old_hash and target in new_hash and old_hash[source] != new_hash[target]:
            hash_map[digest] = new_hash[target]
    warnings = []
    # A hash is rewritten text-wide: not when an unconverted layer of this
    # document has the same audio (its hash must stay). The engine refreshes
    # the hash of a file it reads anyway; the warning says it stays stale.
    for digest in sorted(set(hash_map) & kept_hashes):
        del hash_map[digest]
        warnings.append(f"{doc.name}: sample_hash {digest} left as is (same audio on an unconverted layer)")
    if not ref_map:
        return None, 0, warnings

    def swap_ref(m):
        new = ref_map.get(json.loads(m.group(2)))
        return m.group(0) if new is None else m.group(1) + json.dumps(new, ensure_ascii=False)

    def swap_hash(m):
        new = hash_map.get(m.group(2))
        return m.group(0) if new is None else f'{m.group(1)}"{new}"'

    changed = SAMPLE_HASH_RE.sub(swap_hash, SAMPLE_PATH_RE.sub(swap_ref, text))
    return (changed if changed != text else None), len(ref_map), warnings


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0],
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("folder", nargs="?", type=Path, help="the tree to convert")
    parser.add_argument("--factory", nargs="?", type=Path, const=REPO_FACTORY, metavar="DIR",
                        help=f"a factory library (default: {REPO_FACTORY}); `$FACTORY/` = DIR")
    parser.add_argument("--library", type=Path, default=None, help="`$LIBRARY/` root (default: the Drums library)")
    parser.add_argument("--factory-root", type=Path, action="append", default=None, metavar="DIR",
                        help="`$FACTORY/` root (repeatable; default: the repo's and the installed factory)")
    parser.add_argument("-n", "--dry-run", action="store_true", help="report only, write nothing")
    parser.add_argument("--remove-sources", action="store_true", help="delete each converted WAV / AIFF")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    args = parser.parse_args()
    if (args.folder is None) == (args.factory is None):
        parser.error("give a folder, or --factory [DIR]")
    root = (args.factory or args.folder).expanduser().resolve()
    if not root.is_dir():
        sys.exit(f"{root}: not a folder")
    if args.factory and not (root / "Samples").is_dir():
        sys.exit(f"{root}: no Samples/ folder, not a factory library")
    if args.factory:
        factories = [root]
    else:
        factories = [p.expanduser().resolve() for p in args.factory_root or [REPO_FACTORY, INSTALLED_FACTORY]]
    library = (args.library or default_library()).expanduser()
    if shutil.which("flac") is None:
        sys.exit("the `flac` command line encoder is needed (brew install flac)")
    build_tool()

    sources = sorted(p for p in root.rglob("*")
                     if p.is_file() and p.suffix.lower() in SOURCE_EXTENSIONS and visible(p, root))
    extension = ".flac"
    targets = {}
    for source in sources:
        target = source.with_suffix(extension)
        if target in targets.values():
            sys.exit(f"two sources would become {target.relative_to(root)}")
        targets[source] = target
    print(f"{root}: {len(sources)} samples")

    failures, floats = [], []
    counts = {}
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        jobs = {pool.submit(convert, s, t, args.dry_run): s for s, t in targets.items()}
        for job in concurrent.futures.as_completed(jobs):
            try:
                outcome = job.result()
                if "float WAV" in outcome:
                    floats.append((jobs[job], outcome))
                    outcome = "converted" if outcome.startswith("float") else "would convert"
                counts[outcome] = counts.get(outcome, 0) + 1
            except Exception as error:  # noqa: BLE001 - reported per file
                failures.append(f"{jobs[job].relative_to(root)}: {error}")
    for source, outcome in sorted(floats):
        print(f"  {source.relative_to(root)}: {outcome}")
    for line in failures:
        print(f"  FAILED {line}")
    if counts:
        print("  " + ", ".join(f"{n} {what}" for what, n in sorted(counts.items())))
    if failures:
        sys.exit(1)

    # The documents. A dry run plans every source (no hashes: nothing encoded yet).
    ready = targets if args.dry_run else {s: t for s, t in targets.items() if t.exists()}
    old_hash = new_hash = {}
    if ready and not args.dry_run:
        old_hash, new_hash = hashes(ready.keys()), hashes(ready.values())
    refs = Refs(ready.keys(), library, factories)
    documents = sorted(p for p in root.rglob("*")
                       if p.is_file() and p.suffix.lower() in DOC_EXTENSIONS and visible(p, root))
    edited, repointed, warnings = 0, 0, []
    for doc in documents:
        text, count, notes = repoint(doc, refs, old_hash, new_hash, extension)
        warnings += notes
        if text is None:
            continue
        edited += 1
        repointed += count
        if not args.dry_run:
            doc.write_text(text, encoding="utf-8")
    for line in warnings:
        print(f"  ! {line}")
    print(f"  {len(documents)} documents, {edited} {'would be ' if args.dry_run else ''}re-pointed "
          f"({repointed} sample refs)")

    if not args.dry_run and ready:
        before = sum(s.stat().st_size for s in ready)
        after = sum(t.stat().st_size for t in ready.values())
        size = (lambda n: f"{n / 1e6:.1f} MB") if before >= 1e6 else (lambda n: f"{n / 1e3:.0f} KB")
        print(f"  {size(before)} of sources -> {size(after)} of {extension[1:].upper()} ({100 * after / before:.1f}%)")
    if args.remove_sources and not args.dry_run:
        for source in ready:
            source.unlink()
        print(f"  {len(ready)} sources removed")


if __name__ == "__main__":
    main()
