#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$SCRIPT_DIR/OxoDrumsVST3"
BUILD_DIR="$PROJECT_DIR/build"
PLUGIN_SRC="$BUILD_DIR/VST3/Release/OxoDrums.vst3"
PLUGIN_DST_DIR="$HOME/Library/Audio/Plug-Ins/VST3"
# AUv2: the SDK's smtg_target_add_auv2 wraps this same VST3 binary. Its own
# post-build copy step DOES reach ~/Library under the Xcode generator (the
# script phase's shell expands "~"), but `cp -rpf` of the bundle is not a
# mirror — install it ourselves with rsync, same as the VST3 above.
AUV2_SRC="$BUILD_DIR/VST3/Release/Oxo Drums.component"
AUV2_DST_DIR="$HOME/Library/Audio/Plug-Ins/Components"
DEVELOPER_DIR_PATH="/Applications/Xcode.app/Contents/Developer"

# --no-install: build only, leave ~/Library alone (tools/prepare_mac_installer:
# a ~/Library copy beside the pkg's /Library one = two plug-ins, same UIDs).
INSTALL=1
for arg in "$@"; do
  case "$arg" in
    --no-install) INSTALL=0 ;;
    *) echo "Unknown option: $arg" >&2; exit 2 ;;
  esac
done

echo "==> Repo root: $SCRIPT_DIR"
echo "==> Configuring VST3 project (Xcode generator)"
DEVELOPER_DIR="$DEVELOPER_DIR_PATH" cmake -S "$PROJECT_DIR" -B "$BUILD_DIR" -GXcode -DSMTG_CREATE_PLUGIN_LINK=OFF

echo "==> Building VST3 (Release)"
# The SDK's AUv2 post-build step DOES copy the component into ~/Library
# (Xcode's script phase expands its "~"; a stale copy of the old symlink
# layout): with --no-install, undo it when there was none before the build.
AUV2_DST="$AUV2_DST_DIR/Oxo Drums.component"
AUV2_WAS_INSTALLED=0
[[ -e "$AUV2_DST" ]] && AUV2_WAS_INSTALLED=1
DEVELOPER_DIR="$DEVELOPER_DIR_PATH" cmake --build "$BUILD_DIR" --config Release -j 8
if [[ $INSTALL -eq 0 && $AUV2_WAS_INSTALLED -eq 0 && -e "$AUV2_DST" ]]; then
  echo "==> Removing the SDK's post-build AUv2 copy (--no-install)"
  rm -rf "$AUV2_DST"
fi

if [[ ! -d "$PLUGIN_SRC" ]]; then
  echo "ERROR: Built plugin not found at: $PLUGIN_SRC" >&2
  exit 1
fi

# Xcode's copy-resources phase only adds: a theme deleted or renamed in
# Shared/Resources/Themes lingers in the built bundle (and rsync then
# installs it). Prune <n>.<Name>.json files that no longer exist there.
THEMES_DIR="$SCRIPT_DIR/Shared/Resources/Themes"
prune_stale_themes() {
  local res="$1/Contents/Resources"
  [[ -d "$res" ]] || return 0
  for f in "$res"/[0-9]*.*.json; do
    [[ -e "$f" ]] || continue
    if [[ ! -e "$THEMES_DIR/$(basename "$f")" ]]; then
      echo "==> Removing stale theme $(basename "$f") from $(basename "$1")"
      rm -f "$f"
    fi
  done
}
# The AUv2's plugin.vst3 is a symlink to this bundle, so one pass covers both.
prune_stale_themes "$PLUGIN_SRC"

if [[ $INSTALL -eq 0 ]]; then
  echo "==> Done (--no-install: nothing copied to ~/Library)"
  exit 0
fi

echo "==> Ensuring destination directory exists: $PLUGIN_DST_DIR"
mkdir -p "$PLUGIN_DST_DIR"

echo "==> Copying plugin bundle to destination"
rsync -a --delete "$PLUGIN_SRC" "$PLUGIN_DST_DIR/"

if [[ -d "$AUV2_SRC" ]]; then
  echo "==> Ensuring destination directory exists: $AUV2_DST_DIR"
  mkdir -p "$AUV2_DST_DIR"
  echo "==> Copying AUv2 component to destination"
  rsync -a --delete "$AUV2_SRC" "$AUV2_DST_DIR/"
  echo "Installed: $AUV2_DST_DIR/Oxo Drums.component"
else
  echo "==> AUv2 component not built (SMTG_ENABLE_AUV2_BUILDS off / AudioUnitSDK missing) - skipping"
fi

echo "==> Done"
echo "Installed: $PLUGIN_DST_DIR/OxoDrums.vst3"
