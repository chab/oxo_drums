#!/usr/bin/env bash
# Linux VST3 (x86_64 / aarch64): builds OxoDrumsVST3/build/VST3/Release/OxoDrums.vst3,
# runs the VST3 validator, and installs the bundle into ~/.vst3.
#
#   ./build_linux.sh                  build + validate + install
#   ./build_linux.sh --no-install     build + validate only
#   ./build_linux.sh --skip-validator skip the VST3 validator
#
# Requires CMake 3.25+, a C++20 compiler (GCC 12+ or Clang 15+), pkg-config, and
# the VSTGUI Linux development packages:
#   libx11-dev libfreetype-dev libxcb1-dev libxcb-util-dev libxcb-cursor-dev
#   libxcb-keysyms1-dev libxcb-xkb-dev libxkbcommon-dev libxkbcommon-x11-dev
#   libglib2.0-dev libcairo2-dev libpango1.0-dev libfontconfig1-dev
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$SCRIPT_DIR/OxoDrumsVST3"
BUILD_DIR="$PROJECT_DIR/build"
PLUGIN_SRC="$BUILD_DIR/VST3/Release/OxoDrums.vst3"
PLUGIN_DST_DIR="$HOME/.vst3"

INSTALL=1
VALIDATE=1
for arg in "$@"; do
  case "$arg" in
    --no-install) INSTALL=0 ;;
    --skip-validator) VALIDATE=0 ;;
    *) echo "Unknown option: $arg" >&2; exit 2 ;;
  esac
done

[[ -f "$SCRIPT_DIR/third_party/vst3sdk/CMakeLists.txt" ]] || {
  echo "VST3 SDK missing. Clone it with:" >&2
  echo "  git clone --depth 1 --branch v3.7.12_build_20 --recurse-submodules --shallow-submodules https://github.com/steinbergmedia/vst3sdk.git third_party/vst3sdk" >&2
  exit 1
}

echo "==> Configuring OxoDrumsVST3 (Release)"
cmake -S "$PROJECT_DIR" -B "$BUILD_DIR" \
  -DCMAKE_BUILD_TYPE=Release \
  -DSMTG_CREATE_PLUGIN_LINK=OFF \
  -DSMTG_RUN_VST_VALIDATOR=OFF

echo "==> Building OxoDrumsVST3 + validator (Release)"
TARGETS=(OxoDrumsVST3)
if [[ $VALIDATE -eq 1 ]]; then
  TARGETS+=(validator)
fi
cmake --build "$BUILD_DIR" --target "${TARGETS[@]}" -j"$(nproc)"

[[ -d "$PLUGIN_SRC" ]] || { echo "ERROR: Built plugin not found at: $PLUGIN_SRC" >&2; exit 1; }

if [[ $VALIDATE -eq 1 ]]; then
  VALIDATOR="$BUILD_DIR/bin/Release/validator"
  if [[ ! -x "$VALIDATOR" ]]; then
    VALIDATOR="$BUILD_DIR/bin/validator"
  fi
  echo "==> Running VST3 validator"
  "$VALIDATOR" "$PLUGIN_SRC"
fi

if [[ $INSTALL -eq 0 ]]; then
  echo "==> Done (--no-install): $PLUGIN_SRC"
  exit 0
fi

mkdir -p "$PLUGIN_DST_DIR"
rm -rf "$PLUGIN_DST_DIR/OxoDrums.vst3"
cp -r "$PLUGIN_SRC" "$PLUGIN_DST_DIR/"
echo "==> Installed: $PLUGIN_DST_DIR/OxoDrums.vst3"
