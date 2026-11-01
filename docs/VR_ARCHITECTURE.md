# BLACK on Steam Frame

## Target and current state

Native Linux ARM64 with Vulkan, running standalone on Steam Frame. Establish
retail menus, input, first-mission combat, audio and saves before stereo.
`frame/` is independent of the original Windows host. OpenXR is disabled.
This is a development port; first-mission playability is not yet accepted.

| Area | Verified unattended | Remaining acceptance |
| --- | --- | --- |
| Native host | ARM64 build, resolved dependencies, retail boot, Adreno Vulkan output | Normal Steam launch and physical input |
| Title/UI | BLACK, PRESS START and copyright visible; opaque center panel removed | Current-build main-menu/difficulty captures |
| Game progression | Earlier build reached ready main menu, difficulty and mission cinematic | First-mission world, movement and combat |
| Input | Real OHCI/XID enumeration, player-one slot, Start/A consumption | Steam-launched physical controller |
| Movies | Natural completion, verified NEON conversion | In-game cutscenes and audio fidelity |
| Storage | Isolated probe profiles and persistent-data entrypoint | Save/reload and reset survival |
| VR | Draw inventory below; no stereo code enabled | Stereo foundation, controls, worn acceptance |

The last completed mission probe used runtime `b32373a` with ten seeds.
Normal Start/A reaches the main menu at 182.83 seconds, Difficulty at 186.99
and the mission cinematic at 189.21. Level loading then reaches missing
callback `0x001D6EF0`; the world/player never activates by the 420-second cap.
That callback is restored in the current eleven-seed build below; its mission
run is beginning. Gameplay remains unverified.

## Inputs and source identity

- Retail original Xbox BLACK: title `0x45410083`, XDK 5849, entry `0x00025A3F`.
- Supported `default.xbe` SHA-256:
  `df2739c372d254a90aeeccf5971d12097f22d89fbb90db021fda96dd4deb68f6`.
- Original PC project: `portingpete/Black-2006-Recomp`,
  `2041e5a97f1300dca128d51fc06e1ae32cea9f21`.
- Original Windows runtime remains in `third_party/xboxrecomp`.
- Native runtime: `third_party/frame-runtime`,
  `b32373ab1abe31829fe8a4264ab0805673eec682`.
  `FRAME_PROVENANCE.md` records the imported native runtime and licenses.
- Eleven evidence-backed seeds: `scripts/icall_seed_functions.json`, SHA-256
  `33502a21b3a52c27f73957374fffcf119767952983d3f19ed26a4e8046a8ac83`.
- Manual XMV source SHA-256:
  `4c0b9c76516eeada8f208789eac792744a1edfcf080a2fb8a1dd72922a362b76`.

Retail assets, generated game bodies, saves and private probe data stay out of
Git. The native route uses lifter-time MMIO accessors, portable registers and
Vulkan. Windows fault decoding/D3D11 compatibility does not establish native
runtime correctness; original PC hooks are assessed individually.

## Current native artifact

Built on Frame with Clang 19.1.7, CMake 3.29.2 and Ninja, two compiler jobs.
Vulkan is enabled; OpenXR is off. Generated C uses `-O1`, signed char, wrapping
integer behavior, no strict aliasing and no FP contraction.

- ELF SHA-256:
  `b2b307f577c79209922fbad56cf3c028f0bb3be2bf28af9ef9efbf87416456ac`.
- Build ID: `eacb4d6cae44980f734c0059b1fe2b038270fa14`.
- AArch64 ELF64; `ldd -r` resolves all dependencies.
- Generation schema 2: 13,755/13,755 translated, zero failures, 65 static
  unresolved stubs, 110 reported no-op instructions, 16 generated C files.
- Frame compiled rotation regressions pass 2/2; native CTests pass 3/3:
  `black_ac97`, `black_xmv_convert`, `black_xmv_manual_wrapper_scan`.

These counts establish generation/build checks. Reached unsupported
instructions or unresolved targets still need actual retail-path diagnosis.
The new callback has a real dispatched body with both caller-clean returns.
Compact generation/build proof is in ignored `reports/mission-loader-1d6ef0/`;
prior runtime integration evidence is in `reports/x87-stack-rotation/`.

## Reproduction

Run the full build on Linux ARM64 with Vulkan, SDL2, OpenSSL, epoxy, glslang
and SPIRV-Tools development libraries. Put the supported extracted disc in
`game/`, preserving its layout. Invoke the generator from a task-specific
Python environment with Capstone; the validated Frame venv uses Python
3.12.3 and Capstone distribution 5.0.9. Its module/API identifies itself as
5.0.7; both hosts decode the required FUCOMPI bytes identically.

```sh
python frame/generate.py
CC=clang cmake -S frame -B build-frame -GNinja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBLACK_GEN_DIR="$PWD/build-frame/gen"
cmake --build build-frame --parallel 2
ctest --test-dir build-frame --output-on-failure
./build-frame/black_frame --game-dir "$PWD/game"
```

`frame/generate.py` validates the exact XBE and toolkit, confines output to
`build-frame/`, audits manual wrappers, and preserves unchanged generated-file
mtimes when publishing. Failed generation preserves usable output. Frame's active
mirror uses `~/black-frame-work/runtime` and `~/black-frame-work/black`, with
existing build cache `black/build`, generated output `black/gen` and venv
`~/black-frame-work/toolkit-venv`; preserve those CMake source paths.

The host verifies title/entry/hash before guest entry. Saves default to
`$XDG_DATA_HOME/black-vr-frame` or `~/.local/share/black-vr-frame`;
`--save-dir` selects an isolated probe profile. Current runtime threads do not
all support cooperative cancellation; bounded probes own and clean up their
process group, with a recorded TERM/KILL exit distinct from a game crash.

## Verified runtime corrections

- AC97 cached reset clears RR synchronously, preserving neighboring state.
- Real GP/EP DSP56300 execution completes the retail command through emulated
  DSP DMA; no forced completion acknowledgement is used. APU uses vector 5;
  vector 6 belongs to AC97. Processed audio fidelity remains unverified.
- Kelvin semaphore release resolves the real DMA destination and waits for
  checked GPU completion. The actual retail fence predicate passes.
- Kernel ordinal validation preserves executable XPP words outside the IAT.
  All 115 declared imports resolve; valid ordinals are 1–366 and 374–378.
- Normal generation seeds restore evidenced callbacks with their actual ABI,
  including the USB initializer and XPP report handlers. No guest success
  returns or report delivery is fabricated.
- Player one uses four OHCI root ports with the pad on port 2, corresponding
  to guest slot 0. Explicit environment overrides remain supported. Guest
  Start/A down bytes and normalized controls have been observed.
- Runtime `673e000` restores LAHF after x87 compare-to-EFLAGS. The hidden-UI
  traversal at `0x00102840` previously read stale AH. Four generated chunks
  gain 15 LAHF operations; compiled stale-AH/visibility and comparison tests
  pass. Actual title/movie captures lose the opaque empty panel.
- Runtime `b32373a` restores FINCSTP/FDECSTP circular TOP updates. Projection
  helper `0x000C3200` uses FPTAN/FFREE/FINCSTP/FSTP; the old lift stored 1.0
  instead of tan(0.375) ≈ 0.393626571. Compiled camera/wrap tests pass, and
  native regeneration adds five rotations across four chunks. Live world
  camera acceptance remains pending.

The original Windows toolkit independently contains equivalent LAHF and TOP
rotation handling. Claude's bounded audits found no concrete correctness
issue in these two changes; coordinator review checked the production
register types and emitted stack helpers. SAHF and production SSE behavior
were preserved. Broader x87 tag-word/status fidelity remains separate work.

## XMV conversion and rendering evidence

A finalized 20.030-second main-thread profile during BlackIntroSequence,
3,467 samples/zero lost, puts converter `0x002401D2` at 64.47–70.66% relative
cycles by PMU. IDCT is 12.43–18.04%. The localized NEON converter retains the
actual generated body as reference and verifies its first 3,000 eligible real
calls by default. A mismatch keeps the generated result and disables NEON;
contention, incompatible rounding and unsupported layouts also fall back.
`RECOMP_BLACK_XMV_CONVERT=generated` selects the reference, `verify` compares,
and `neon` explicitly selects the candidate.

Differential Release/sanitizer/native tests cover real generated code,
registers and written bytes, random/edge data, aliasing, rounding, preemption
and mismatch recovery. Retail runs verify 3,000/3,000 calls without mismatch.
The Frame fixed-fixture benchmark measures 32,650 ns generated versus 2,346 ns
NEON (13.917× converter-only); this is not a gameplay FPS result. The later
IntroCredits profile retains original per-event denominators and differs in
clip/build, so its percentages are not an equivalent main-thread comparison.

Guest font rendering is independently established: the bound Small.bin DXT3
atlas is byte-identical to retail (128x256/32,768 bytes, SHA-256
`8f155d028c1bd9ccd31d32d0122113b1b894a090637032a0804031159060fa63`),
and actual copyright text renders. The early collapsed/null-font template
batch was insufficient to diagnose the central panel. The LAHF-corrected
artifact `d1719a1b…d8978cd3` shows BLACK/PRESS START/copyright correctly in
completed frame 3,600; `reports/x87-native-integration/title-restored.png`
retains that capture. This is headless image evidence, not worn output.

## Mission probe and device discipline

The pre-LAHF artifact reached ready `blacktitlemenu2` by 185 seconds, then
Difficulty at 200 and FMVPlayer at 205, opening `03_N.xmv` (142.245 seconds).
Its 270-second bound ended during the cinematic. Earlier natural completion
covered `C_N_US.xmv` (133.184 seconds) and `02_N.xmv` (33.28 seconds). Movement
bytes during FMVPlayer do not establish gameplay.

Two later operational probes omitted the runtime's separate contiguous RAM
window and sent no menu input. They provide no new game-progression evidence.
The corrected owned-child `/proc` sampler reads live `g_contig_memory`, checks
its offset and 64 MiB backing, refreshes host mappings, records raw identities
and follows the shot counter through exactly two dereferences of `0x2D12CC`.
It fails within 20 seconds without readable menu/pad data and caps normal
button retries. The latest run passes that gate and completes the mission
cinematic, then opens `Level_00/LevelDat.bin` and encounters `0x001D6EF0`.
Exact bytes and registration establish a normal caller-clean callback; its
next-build seed is validated. World/move/fire remain pending. Evidence is in
ignored `reports/mission-loader-1d6ef0/`, `reports/x87-mission-smoke/` and
`reports/x87-stack-rotation/mission-result.json` plus `mission-game.log.gz`.

Use canonical Frame booking and fresh standby/scene evidence before launch;
release promptly. Probes use headless Vulkan, XR off, isolated saves,
`RECOMP_AUDIO=0` and `SDL_AUDIODRIVER=dummy`, keeping DSP/APU execution active.
Never mute for tests. Record and verify the exact speaker and EQ identities,
volumes and mute states on every exit. The latest verified baseline is 61%
for the default speaker sink and 90% for `frame-speaker-eq-sink`, both unmuted.
An earlier false audio comparator included a transient wpctl client PID;
raw results and independent unchanged-output checks are retained.

Keep primary compact logs until review, selected completed images and current
build/gen/runtime/ROM inputs. Remove staging generations, duplicate trees,
excess captures, temporary executables and unusable probe saves. Prior probe
chronology and hashes are retained in Git history and compact ignored reports;
this file tracks the current handoff.

## Stereo gate and draw inventory

Start stereo after the useful flat baseline. Planned frame protocol: one
simulation update, independent runtime eye views/projections, preserved guest
state and culling. Simulation tick/interpolation still need measurement.

| Draw or interaction | Native VR work still required |
| --- | --- |
| World camera and culling | Head/eye poses, asymmetric projection; inspect 0/90/180° yaw |
| Weapon, arms, muzzle flash | Preserve pass ownership; separate head view and actual aim/shot direction |
| HUD, scopes, menus | Inventory native passes; explicit depth and compositor placement |
| Blur, reflections, screen effects | Inventory history/feedback and supply correct per-eye sources |
| Scripted cameras and movies | Detect native state and provide comfortable cinema presentation |
| Controls | Normal Steam/pad baseline, then Frame OpenXR actions/poses |

Unattended eye images and game-state parity precede performance claims.
Physical controls, audio fidelity, save restoration and worn acceptance remain
separate checks. A native build or title capture alone is insufficient.
