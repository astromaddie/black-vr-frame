# BLACK for Steam Frame

A native VR port of BLACK (2006, original Xbox) for the Steam Frame. It runs standalone on the headset as a Linux ARM64 program with Vulkan and OpenXR. No PC and no Proton.

BLACK was never a VR game, so this is a rough port. The picture is stereo with a separate HUD panel, and the right controller drives the gun. You get the first mission playing, and I'm still working on the rest.

## Install

Download `BLACK-v0.1.0-SteamFrame-install.zip` from the [latest release](https://github.com/astromaddie/black-vr-frame/releases/latest). It has the source and the installer, not the game's code. The installer builds that on the Frame from your own disc, so you need your own copy of the original Xbox release of BLACK, extracted with its folders intact (the release notes say which `default.xbe` it has to be). The Frame also needs the build tools in the zip's README.txt. Unzip it on the Frame and run this in a terminal:

```sh
./install-black.sh --game "/path/to/your/extracted disc"
```

The first build took about 5 minutes on my Frame. It adds BLACK to your Steam library and restarts Steam once. `./install-black.sh --uninstall` removes it again.

## How it works

It's a static recompilation. You give it your own BLACK disc. A generator turns the game's `default.xbe` into ARM64 C code on your machine, and that gets compiled against a native Xbox runtime ([black-frame-runtime](https://github.com/astromaddie/black-frame-runtime)). The game's code runs as native code, with Vulkan for graphics, OpenXR for the headset and a real DSP core for the audio.

No game files, no generated game code and no binaries are in this repo.

## What you need

- A Steam Frame, or any Linux ARM64 box with Vulkan and OpenXR for building
- Your own copy of the original Xbox release of BLACK, extracted with its folders intact (`GlobData.bin`, `levels/`, `sound/`, `videos/`)
- One specific retail release. Your `default.xbe` must have this SHA-256, and the generator checks it:

```text
df2739c372d254a90aeeccf5971d12097f22d89fbb90db021fda96dd4deb68f6
```

The PS2 version and other Xbox releases don't work.

## Build by hand

The release above does all of this on the Frame. This is the short version. [docs/VR_ARCHITECTURE.md](docs/VR_ARCHITECTURE.md) has the details, including the exact toolchain versions I built with.

You need Clang, CMake, Ninja, Python 3 with Capstone, and development files for Vulkan, SDL2, OpenSSL, epoxy, glslang, SPIRV-Tools and OpenXR.

```sh
git clone --recursive https://github.com/astromaddie/black-vr-frame.git
cd black-vr-frame
# put your extracted disc in ./game
python frame/generate.py
CC=clang cmake -S frame -B build-frame -GNinja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBLACK_GEN_DIR="$PWD/build-frame/gen" -DNV2A_VK_XR=ON
cmake --build build-frame --parallel 2
ctest --test-dir build-frame --output-on-failure
```

The generator step takes a while and the generated C takes a while to compile. I build with two compiler jobs.

To play in VR, put `black_frame` and `frame/LAUNCH-STEAM-FRAME.sh` in one folder, with a `lib/` folder next to them holding a working `libopenxr_loader.so.1`. Add the launch script to Steam as a shortcut. Your extracted disc goes in `~/.local/share/black-vr-frame/game`, and saves and logs live under the same `black-vr-frame` names in `~/.local/share` and `~/.local/state`.

The launch script turns on the settings I use: 1728 x 1728 per eye, multiview rendering with gaze foveation, a 60 Hz world update, motion blur off, and the HUD on a panel two metres away. Set `RECOMP_XR=0` to run flat instead.

## Controls

Walk with the left stick. The right controller moves and aims the gun, and a marker shows where it points. Health and ammo sit on the HUD panel. Holding A skips cutscenes.

## What doesn't work yet

- The first mission plays. Later missions and scene changes haven't had a full pass.
- Only the firing arm follows your hand. The muzzle sits at the controller's aim origin, and the gun doesn't stop at walls.
- Audio plays, but how closely it matches the original isn't checked.
- Holding 90 fps all the time isn't there yet. I measured about 76 new stereo frames a second in the first room, with a 90 Hz display.
- Save and reload haven't had a proper check.

## The PC version

This is a fork of [Black-2006-Recomp](https://github.com/portingpete/Black-2006-Recomp) by portingpete, a Windows (and Wine) recompilation of BLACK with a launcher, settings and a lot of other work. All of that is still in this repo, under `src/` and `launcher/`. The Frame port lives in `frame/`. Their README is kept as [docs/UPSTREAM_README.md](docs/UPSTREAM_README.md), and it describes the PC build, which is separate from this one.

The native runtime started from the XboxRecomp tree in [flatout2-sw](https://github.com/antoxa2584x/flatout2-sw), which comes from [XboxRecomp](https://github.com/sp00nznet/xboxrecomp) by sp00nz. The audio DSP core comes from [xemu](https://github.com/xemu-project/xemu). More credits are in [NOTICE](NOTICE) and the runtime's `FRAME_PROVENANCE.md`.

## License

The original code here is MIT, see [LICENSE](LICENSE). Third-party parts keep their own licenses, listed in [NOTICE](NOTICE) and [LICENSES](LICENSES). The Frame runtime includes xemu's DSP interpreter, which is GPL-2.0-or-later, and other xemu files under the LGPL-2.1-or-later, so a build that links them falls under those terms too.

BLACK belongs to its owners. This is an unofficial fan project, and I'm not promising support.
