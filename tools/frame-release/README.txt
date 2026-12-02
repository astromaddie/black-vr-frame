BLACK for the Steam Frame
=========================

BLACK (2006, Xbox) in VR on the Steam Frame, as a native Linux ARM64 program. It's a static
recompilation: your own default.xbe gets turned into C code on the Frame, and that is compiled
against a native Xbox runtime with Vulkan and OpenXR. Source:
https://github.com/astromaddie/black-vr-frame (branch frame) and
https://github.com/astromaddie/black-frame-runtime

This download is source only. No game files, no generated game code and no binaries are in it.

You need your own copy of the original Xbox release of BLACK, extracted with its folders intact
(default.xbe, GlobData.bin, levels/, sound/, videos/). The installer checks that default.xbe is
the supported release (sha256 df2739c372d254a90aeeccf5971d12097f22d89fbb90db021fda96dd4deb68f6).
The PS2 version and other Xbox releases don't work.

The Frame needs these to build: clang, cmake, ninja, python3 (with venv), pkg-config, and the
development files for Vulkan, SDL2 and libepoxy (found with pkg-config), OpenSSL, and glslang and
OpenXR (found as CMake packages, glslangConfig.cmake and OpenXRConfig.cmake, not pkg-config).
If your OpenXR package lacks its CMake files or ships only a static archive, pass
--openxr-loader PATH with a libopenxr_loader.so.1 (the headers still come from the package). The
first run also needs the internet once, to get Capstone for the generator. The install
builds with two compiler jobs, so give it a long while. The first build runs hot and long, so it runs at low priority.

Install, on the Frame (a terminal in Desktop Mode, or SSH):

    ./install-black.sh --game "/path/to/the/extracted disc"

or from a computer that can SSH to the Frame (the build runs on the Frame, so keep the
connection up or run it from a terminal there instead):

    ./install-black.sh --frame steamos@<frame-name>.local --game "/path on the Frame"

The disc folder is read in place on the Frame. Without --game, put it at
~/.local/share/black-vr-frame/game and run the installer again.

It adds "BLACK" to your Steam library as a normal entry, set to 90 Hz and 1728 per eye. Steam
restarts once. Start it from the library. Saves and settings stay in
~/.local/share/black-vr-frame, so running the installer again to update keeps them, and it
reuses the finished build when the source hasn't changed.

./install-black.sh --uninstall removes the entry and the install folder. Your game files,
saves and settings stay.

The build log is build.log in the install folder, and the log of the last run is
~/.local/state/black-vr-frame/run.log. This is a rough port: the first mission plays, the
rest hasn't had a full pass. See the README in the source for what works.

The runtime includes xemu's DSP interpreter (GPL-2.0-or-later) and other xemu files (LGPL-2.1-or-later),
so the program you build here falls under those terms. The sources are all in source/. Licenses
are in source/LICENSES and source/third_party/frame-runtime/LICENSES.
