Oxo Factory for Oxo Drums (Linux)
=================================

The full Oxo Factory content library for Oxo Drums (demos, tracks, kits,
pads and samples).
https://oxo-music.com


Install
-------

In a terminal, in this folder:

    ./install.sh

This copies Oxo Factory/ into:

    ~/.local/share/Oxo Music/Oxo Drums/Oxo Factory

No root needed. For every user of the computer instead (into
/usr/local/share/Oxo Music/Oxo Drums/Oxo Factory):

    sudo ./install.sh --system

Or by hand: copy the "Oxo Factory" folder into
~/.local/share/Oxo Music/Oxo Drums/Oxo Factory.


Uninstall
---------

    ./install.sh --uninstall     (or: sudo ./install.sh --uninstall --system)

Your plug-in, free starter Factory, user library and settings are not
touched. See LICENSE.txt for the sound library license terms.
