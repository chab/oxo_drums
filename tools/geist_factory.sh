#!/bin/bash
# Geist pack -> Oxo Drums FACTORY content.
#
#   tools/geist_factory.sh <Geist kits folder> <Geist presets folder> [<Factory folder>]
#
# The pack's samples must already be in <Factory>/Samples (default
# Shared/Resources/Oxo Factory): they are the ONLY audio the documents point at
# (looked up there by relative path, then by name; never the pack's own
# folders or its consolidated copies), as `$FACTORY/Samples/...` refs.
#   kits    (.geistkit, sub-folders kept) -> <Factory>/Kits/<sub>/<stem>.oxdkit
#   presets (.geist)                      -> <Factory>/Presets/<stem>.oxd
#   every non-empty engine of each preset -> <Factory>/Tracks/<stem>.oxdtrack
#                                            (several: <stem>-1, <stem>-2...)
# Existing files are replaced. Ends with a check of every written document:
# no embedded audio, every ref under $FACTORY/Samples and present on disk.

set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
KITS="${1:?usage: geist_factory.sh <kits folder> <presets folder> [<Factory folder>]}"
PRESETS="${2:?usage: geist_factory.sh <kits folder> <presets folder> [<Factory folder>]}"
FACTORY="${3:-$ROOT/Shared/Resources/Oxo Factory}"
[ -d "$FACTORY/Samples" ] || { echo "no $FACTORY/Samples" >&2; exit 2; }

make -s -C "$ROOT/tools/geist_import"
make -s -C "$ROOT/tools/geist_track_export"
IMPORT="$ROOT/tools/geist_import/build/geist_import"
TRACKS="$ROOT/tools/geist_track_export/build/geist_track_export"

status=0
LOG="$(mktemp -t geist_factory)"

echo "== kits"
while IFS= read -r -d '' kit; do
    rel="${kit#"$KITS"/}"
    out="$FACTORY/Kits/${rel%.geistkit}.oxdkit"
    mkdir -p "$(dirname "$out")"
    if ! "$IMPORT" "$kit" -o "$out" --factory "$FACTORY" >>"$LOG" 2>&1; then
        echo "  ! $rel (see $LOG)"; status=1
    fi
done < <(find "$KITS" -name '*.geistkit' -print0 | sort -z)

echo "== presets"
mkdir -p "$FACTORY/Presets"
while IFS= read -r -d '' preset; do
    rel="${preset#"$PRESETS"/}"
    out="$FACTORY/Presets/$(basename "${preset%.geist}").oxd"
    if ! "$IMPORT" "$preset" -o "$out" --factory "$FACTORY" >>"$LOG" 2>&1; then
        echo "  ! $rel (see $LOG)"; status=1
    fi
done < <(find "$PRESETS" -maxdepth 1 -name '*.geist' -print0 | sort -z)

echo "== tracks"
"$TRACKS" --all-engines --factory "$FACTORY" --force -o "$FACTORY/Tracks" "$PRESETS" 2>>"$LOG" || status=1
tail -1 "$LOG"

echo "== check"
python3 - "$FACTORY" <<'EOF' || status=1
import json, os, sys
factory = sys.argv[1]
bad, docs, refs, used = [], 0, 0, set()
def walk(node, path):
    global refs
    if isinstance(node, dict):
        for key, value in node.items():
            if key == "sample_data":
                if value:  # an empty pad carries "" (no audio)
                    bad.append(f"{path}: embedded audio")
            elif key == "sample_path" and value:
                refs += 1
                if not value.startswith("$FACTORY/Samples/"):
                    bad.append(f"{path}: ref {value}")
                elif not os.path.isfile(os.path.join(factory, value[len("$FACTORY/"):])):
                    bad.append(f"{path}: missing {value}")
                else:
                    used.add(value)
            else:
                walk(value, path)
    elif isinstance(node, list):
        for value in node:
            walk(value, path)
for section in ("Kits", "Demos", "Presets", "Tracks", "Pads"):
    for folder, dirs, files in os.walk(os.path.join(factory, section)):
        for d in dirs:
            if d.endswith(".samples"):
                bad.append(f"{os.path.join(folder, d)}: consolidated folder")
        for name in files:
            if name.endswith((".oxd", ".oxdkit", ".oxdtrack", ".oxdpad")):
                docs += 1
                path = os.path.join(folder, name)
                walk(json.load(open(path)), os.path.relpath(path, factory))
print(f"{docs} documents, {refs} refs, {len(used)} distinct samples used, {len(bad)} problems")
for line in bad[:40]:
    print("  " + line)
sys.exit(1 if bad else 0)
EOF

grep -E "missing: |missing [1-9]|not found|cannot|[1-9][0-9]* failed" "$LOG" | sort | uniq -c | head -40 || true
echo "log: $LOG"
exit $status
