Oxo Drums for Linux (VST3)
==========================

A 4-engine x 16-pad drum machine and sampler, with a 128-step sequencer,
mixer, send effects, audio editor and spectral brush.
https://oxo-music.com


Requirements
------------

- 64-bit Intel / AMD (x86_64) or ARM (aarch64) Linux.
- glibc 2.36 or newer: Debian 12+, Ubuntu 24.04+, Linux Mint 22+,
  Fedora 37+, Arch and most current distributions.
- A VST3 host with Linux editor support: REAPER, Bitwig Studio, Ardour,
  Carla...
- X11 or Wayland (the editor runs through XWayland there).

The plug-in uses libX11, XCB, xkbcommon, Cairo, Pango and Fontconfig,
which desktop Linux distributions already ship or provide in standard
packages. Recommended, for file / folder dialogs, Reveal and updates:
zenity (or kdialog on KDE), xdg-utils and curl.


Install
-------

In a terminal, in this folder:

    ./install.sh

This copies:
- OxoDrums.vst3 into ~/.vst3 (the per-user VST3 folder hosts scan)
- Factory/ (the free starter library) into ~/.local/share/Oxo Music/Oxo Drums/Factory

No root needed. Then rescan plug-ins in your host: it appears as
"Oxo Drums" by "Oxo".

For every user of the computer instead (into /usr/lib/vst3 and
/usr/local/share/Oxo Music/Oxo Drums/Factory):

    sudo ./install.sh --system

Or by hand: copy OxoDrums.vst3 into ~/.vst3 and Factory into
~/.local/share/Oxo Music/Oxo Drums/Factory.


Uninstall
---------

    ./install.sh --uninstall     (or: sudo ./install.sh --uninstall --system)

Your paid Oxo Factory (if installed), user library and settings stay where
they are:

- User library: ~/Documents/Oxo Music/Oxo Drums
- Settings:     ~/.config/Oxo Music/Oxo Drums
- Oxo Factory:  ~/.local/share/Oxo Music/Oxo Drums/Oxo Factory
                (or /usr/local/share/Oxo Music/Oxo Drums/Oxo Factory)


Tips
----

- REAPER: if typing in the editor does not work (preset / scene names),
  enable "Send all keyboard input to plug-in" in the FX window's menu.
- Updates: menu > "Check for updates..." in the plug-in, or the website.
