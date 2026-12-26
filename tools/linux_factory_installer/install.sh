#!/bin/sh
# Installs the Oxo Factory content library for Oxo Drums next to this script.
#
#   ./install.sh               for you: ~/.local/share/Oxo Music/Oxo Drums/Oxo Factory
#   sudo ./install.sh --system for every user: /usr/local/share/Oxo Music/Oxo Drums/Oxo Factory
#   ./install.sh --uninstall   removes it (add --system for the system copy)
#
# Your free starter Factory, user presets, recordings and settings are never
# touched, also not by --uninstall.
set -eu

here="$(cd "$(dirname "$0")" && pwd)"
data_home="${XDG_DATA_HOME:-$HOME/.local/share}"
factory_parent="$data_home/Oxo Music/Oxo Drums"
system=0
uninstall=0
for arg in "$@"; do
    case "$arg" in
        --system)
            system=1
            factory_parent="/usr/local/share/Oxo Music/Oxo Drums"
            ;;
        --uninstall) uninstall=1 ;;
        *) sed -n '2,9p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
    esac
done

src="$here/Oxo Factory"
dest="$factory_parent/Oxo Factory"

if [ "$uninstall" -eq 1 ]; then
    if [ -d "$dest" ]; then
        rm -rf "${dest:?}"
        echo "Removed $dest"
    else
        echo "Not installed in $factory_parent"
    fi
    exit 0
fi

[ -d "$src" ] || { echo "No 'Oxo Factory' folder next to this script." >&2; exit 1; }
for section in Samples Tracks Kits Pads; do
    [ -d "$src/$section" ] || { echo "Incomplete Oxo Factory folder (missing $section)." >&2; exit 1; }
done

mkdir -p "$factory_parent"
rm -rf "${dest:?}"
cp -RL "$src" "$dest"
if [ "$system" -eq 1 ]; then
    chmod -R a+rX,go-w "$dest"
fi
echo "Installed $dest"
echo
echo "Open or reload Oxo Drums in your host to see the full Oxo Factory library."
