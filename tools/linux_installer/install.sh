#!/bin/sh
# Installs Oxo Drums (VST3) and the free starter Factory library next to this script.
#
#   ./install.sh               for you: ~/.vst3 + ~/.local/share/Oxo Music/Oxo Drums/Factory
#   sudo ./install.sh --system for every user: /usr/lib/vst3 + /usr/local/share/Oxo Music/Oxo Drums/Factory
#   ./install.sh --uninstall   removes them (add --system for the system copy)
#
# Your paid Oxo Factory, user presets, recordings and settings are never touched,
# also not by --uninstall.
set -eu

here="$(cd "$(dirname "$0")" && pwd)"
vst_dest="$HOME/.vst3"
data_home="${XDG_DATA_HOME:-$HOME/.local/share}"
factory_parent="$data_home/Oxo Music/Oxo Drums"
system=0
uninstall=0
for arg in "$@"; do
    case "$arg" in
        --system)
            system=1
            vst_dest=/usr/lib/vst3
            factory_parent="/usr/local/share/Oxo Music/Oxo Drums"
            ;;
        --uninstall) uninstall=1 ;;
        *) sed -n '2,9p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
    esac
done

bundle=""
for b in "$here"/*.vst3; do [ -d "$b" ] && bundle="$b"; done
[ -n "$bundle" ] || { echo "No .vst3 bundle next to this script." >&2; exit 1; }
name="$(basename "$bundle")"
factory_src="$here/Factory"
factory_dest="$factory_parent/Factory"

if [ "$uninstall" -eq 1 ]; then
    removed=0
    if [ -d "$vst_dest/$name" ]; then
        rm -rf "${vst_dest:?}/$name"
        echo "Removed $vst_dest/$name"
        removed=1
    fi
    if [ -d "$factory_dest" ]; then
        rm -rf "${factory_dest:?}"
        echo "Removed $factory_dest"
        removed=1
    fi
    if [ "$removed" -eq 0 ]; then
        echo "Not installed in $vst_dest"
    fi
    exit 0
fi

arch="$(uname -m)"
so="$(ls "$bundle/Contents/$arch-linux/"*.so 2>/dev/null | head -1 || true)"
[ -n "$so" ] || { echo "This package has no build for your processor ($arch)." >&2; exit 1; }

mkdir -p "$vst_dest"
rm -rf "${vst_dest:?}/$name"
cp -R "$bundle" "$vst_dest/"
if [ "$system" -eq 1 ]; then
    chmod -R a+rX,go-w "$vst_dest/$name"
    chmod 755 "$vst_dest/$name/Contents/$arch-linux/$(basename "$so")"
fi
echo "Installed $vst_dest/$name"

if [ -d "$factory_src" ]; then
    mkdir -p "$factory_parent"
    rm -rf "${factory_dest:?}"
    cp -RL "$factory_src" "$factory_dest"
    if [ "$system" -eq 1 ]; then
        chmod -R a+rX,go-w "$factory_dest"
    fi
    echo "Installed $factory_dest"
fi

missing="$(ldd "$vst_dest/$name/Contents/$arch-linux/$(basename "$so")" 2>&1 | grep -E "not found|GLIBC" || true)"
if [ -n "$missing" ]; then
    echo
    echo "WARNING: the plug-in will not load yet:"
    echo "$missing" | sed 's/^/    /'
    echo "Install the missing libraries (Debian / Ubuntu: sudo apt install libx11-6 libxcb1 libxcb-util1 libxcb-cursor0 libxcb-xkb1 libxkbcommon0 libxkbcommon-x11-0 libglib2.0-0 libcairo2 libpango-1.0-0 libpangocairo-1.0-0 libpangoft2-1.0-0 libfontconfig1)."
    echo "A 'GLIBC' line means this Linux is older than the plug-in supports (see README.txt)."
fi
if ! command -v zenity > /dev/null 2>&1 && ! command -v kdialog > /dev/null 2>&1; then
    echo
    echo "Tip: install zenity (or kdialog on KDE) for the open / save / folder dialogs."
fi
echo
echo "Rescan plug-ins in your host (REAPER, Bitwig, Ardour, Carla...)."
