# BLACK on Steam Frame

## Target and current state

Native Linux ARM64, Vulkan, standalone on Steam Frame. Establish the retail
game's menus, input, first-mission combat, audio and saves before adding stereo.
The independent `frame/` build leaves the original Windows project intact.

The native host and generated BLACK code compile and link on Steam Frame as
an AArch64 ELF, with all dynamic dependencies resolved. The focused memory
layout check passes. A native AC97 MMIO model advances the retail game past
the first reset spin. The current main-thread wait is in the DSP command
path, before any render submission. The next gate is real DSP execution and
controlled gameplay. This is a development port, not a playable release.

## Inputs and provenance

- Original Xbox BLACK, title ID `0x45410083`, XDK 5849.
- Entry point `0x00025A3F`.
- Supported `default.xbe` SHA-256:
  `df2739c372d254a90aeeccf5971d12097f22d89fbb90db021fda96dd4deb68f6`.
- Original PC project: `portingpete/Black-2006-Recomp`, commit
  `2041e5a97f1300dca128d51fc06e1ae32cea9f21`.
- Original Windows runtime remains in `third_party/xboxrecomp`.
- Native runtime is separately pinned in `third_party/frame-runtime`. Its
  `FRAME_PROVENANCE.md` identifies the imported FlatOut 2 runtime and retained
  licenses. No retail assets, generated game function bodies or saves enter Git.

The native route uses lifter-time MMIO accessors, portable register helpers,
and Vulkan. The Windows host instead depends on x86 fault decoding and D3D11;
its successful gameplay does not establish native runtime compatibility.

## Reproduction

Put the supported extracted disc in `game/`, preserving its layout. Use a
Python environment with the native toolkit's dependencies (`capstone`,
`pefile`); the generator uses the interpreter that invokes it.

```sh
python frame/generate.py
python -m unittest discover -s frame/tests -v
CC=clang cmake -S frame -B build-frame -GNinja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBLACK_GEN_DIR="$PWD/build-frame/gen"
cmake --build build-frame --parallel 2
./build-frame/black_frame --game-dir "$PWD/game"
```

Build on Linux ARM64 with Vulkan, SDL2, OpenSSL, epoxy, glslang and SPIRV-Tools
development libraries. The native runtime and game retain x86 signed-char,
wrapping/aliasing and floating-point behavior. The generated chunks use `-O1`
to bound compiler memory. OpenXR is disabled in this first host.

The native host verifies title, entry and executable hash before guest entry.
Console storage defaults to `$XDG_DATA_HOME/black-vr-frame`, or
`~/.local/share/black-vr-frame`; `--save-dir` selects an isolated probe profile.
Keep probes separate from normal saves. Background runtime resources are
reclaimed on process exit until complete cooperative teardown is available.

## Evidence and outstanding risks

Native build: Clang 19.1.7, CMake 3.29.2, Vulkan enabled and OpenXR disabled,
two compiler jobs. The initial executable SHA-256 is
`5f24610ee1433e34adbff561c79b18abeeddf2ccc1decb4bc09447efa365f05c`.
Its unstripped size is 55,441,568 bytes. This establishes a native build and
dependency closure, not gameplay.

The initial generation translated 13,745 functions with zero translation
failures. It reports 66 unresolved targets and 110 unsupported/no-op
instructions. `build-frame/gen/generation-report.json` records exact addresses,
input hashes, seeds, sections and the differences from the PC generation path.
These counts establish generation only. Reachable unresolved targets and
unsupported instructions must be diagnosed from the actual retail path.

The native APU supplies a voice mixer with approximate passthrough mixdown.
The current candidate also executes GP/EP programs through a portable DSP56300
interpreter, imported with its license notices from the committed native Tron
runtime. Synthetic instruction, DMA, physical-address alias, failure, reset and
IRQ-routing tests pass on Frame. A retail hardware watchpoint also establishes
BLACK's DSP firmware writing a command completion through emulated DMA.
Processed host audio fidelity still requires verification. Do not force
completion acknowledgements to claim that a DSP program ran.

Camera-production, first-person weapon ownership, and a second world-render
pass exist in the original PC project. They have not yet been adapted to the
native host. PC-specific generated-code corrections and manual hooks are not
assumed to transfer between lifter versions.

## Current retail probe

The initial headless probe loaded all 13 retail sections and entered
`0x00025A3F`. GDB located a DirectSound AC97 reset spin in `sub_002228D9`:
the guest wrote RR, loaded it once, and spun on the cached value. Asynchronous
reset-bit clearing could not satisfy that loop.

`frame/ac97.c` now routes the existing AC97 backing page through native MMIO.
Reset writes clear only RR bit `0x02` synchronously for all eight modeled
channel control bytes, including overlapping 16/32-bit writes. Other control
bits, neighboring registers and the codec-ready status are preserved. The
production-model C test passes in Release, ASan/UBSan and on Frame through
CTest. Run it in the native build with:

```sh
ctest --test-dir build-frame -R '^black_ac97$' --output-on-failure
```

The updated executable SHA-256 is
`24f5c48c236443f0ba16aaf6d5c293878fbfff3ccd54e5a2b4fe65a59f67626f`.
Two GDB samples now place the main thread in `sub_0021BF86`, waiting on a
DirectSound command word at `loc_0021C0ED`, after the upload path. Timer and
worker activity continues: kernel/indirect-call counters advanced from
3,332/28,255 to 5,393/30,316. Those aggregate counters do not establish main
thread progress. No draw, clear, pixel or frame capture was produced.

A subsequent live breakpoint measured the command address as `0x837A4810`
(physical `0x037A4810`). The breakpoint stopped after the command store; the
word value was not captured successfully in that run.

The DSP candidate replaces the native stub with real GP/EP program execution
and DMA through the runtime's physical resolver. The native build
passes `apu_dsp_integration`, `apu_mixdown_all`, `apu_mixdown_two_bins` and
`black_ac97` with completion-acknowledgement overrides unset. Its executable
SHA-256 is
`0fc480022971492f98c4f89a63c5eb82a498066f037659fb67d1863e3884d9e6`.

The corrected bounded retail probe captured the live command value `3`, then
a hardware data watchpoint captured `0` written by the APU worker through
`apu_copy_phys` -> `scatter_gather_rw` -> `dsp_dma_run` -> DSP `MOVEP` execution.
The main thread left the command spin. The connected KINTERRUPT at guest
`0x00224C60` contains routine `0x00222C67`, context `0x01102370` and vector 6.
Timed snapshots showed FECTL `0x100F` (free-running), ISTS `0`, IEN `0xD9`,
no asserted IRQ lines and raised IRQL count `0`. Both timed samples place
Thread 1 in `sub_0026CBA0` at guest `0x0026CBB0`, polling PGRAPH's pattern
color register against a guest progress-marker word. The infinite
`NtWaitForSingleObjectEx` is a separate worker (Thread 10). The probe reached
nine clears and four draw batches, but no frame capture. Software rasterizer
pixel counters alone do not establish Vulkan output. Gameplay remains
unverified; the GPU progress-marker predicate is the next diagnostic boundary.

That ELF used an incorrect APU vector-6 override. The original host explicitly
connects `XBOX_APU_VECTOR` (5); vector 6 belongs to AC97. Current source restores
the runtime's default vector 5. The original guest APU ISR `0x0021D042` calls
`0x0021CFA6`, which reads `0xFE801000`; the vector-6 ISR calls `0x00222B3A`,
which reads `0xFEC00130`. The corrected native build passes `black_ac97` and
has SHA-256
`c2b341346ea2bd0c0c07a84bf7da1e40dda217326b93bf668ab128f9c7b0cd14`.
The DSP completion above remains valid, but a retail probe must still verify
the corrected routing. Idle IRQ status alone did not establish that the route
was correct.

An earlier DSP probe incorrectly repeated its source breakpoint 492 times.
That perturbed run does not establish a DSP failure. The corrected diagnostic
uses a temporary source breakpoint and a confirmed hardware watchpoint,
disabling it after the first completion and resuming the same process.

`stmxcsr`, `ldmxcsr` and `wbinvd` were also reached as no-op instructions.
Their semantics remain separate gaps to audit on the reached retail path.

The diagnostic uses `RECOMP_VK_HEADLESS=1`,
`RECOMP_GL_DUMP=prefix,interval` (the Vulkan path retains this legacy name),
and an isolated `--save-dir`. Suppress host audio output with `RECOMP_AUDIO=0`
and `SDL_AUDIODRIVER=dummy`; keep APU emulation initialized. Shared-device
booking, owned-process cleanup and preserved speaker states are required.

## Stereo gate and draw inventory

Stereo starts after a useful flat baseline. Use one simulation update and
independent eye views/projections, preserving native culling and game state.
The simulation's actual tick/interpolation behavior remains to be measured.

| Draw or interaction | Native VR work still required |
| --- | --- |
| World camera and culling | Head pose, runtime eye poses, asymmetric projection; check geometry at 0/90/180 degrees |
| Weapon, arms, muzzle flash | Preserve draw ownership; separate head view from actual aim and shot direction |
| HUD, scopes, menus | Inventory native passes; choose explicit depth and compositor placement |
| Blur, reflections, screen effects | Inventory feedback/history and give each eye the correct source |
| Scripted cameras and movies | Detect native state and define a comfortable cinema presentation |
| Controls | Steam-launched pad baseline, then OpenXR Frame action/pose integration |

Validate real eye images and native game-state parity before any performance
claim. A build, a code-generation count, or a title image alone is not the
playable-game gate.
