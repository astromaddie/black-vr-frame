# BLACK on Steam Frame

## Target and current state

Native Linux ARM64 with Vulkan, running standalone on Steam Frame. The flat
proof of concept renders the first Veblensk mission, moves the player and fires
through normal guest input. OpenXR recorded-draw replay now produces distinct
1728x1728 world eyes through the native Steam title `BlackFrame`.

The timing-corrected baseline separates the retail 30 Hz world update from rendering.
The wearer confirmed natural character/animation speed, but reported judder
while looking and turning. The 240-second worn check at 1728x1728 per eye,
multiview and gaze foveation delivered 55.5–119.2 new stereo pictures/s
(mean 84.0 over 38 full windows). Sustained 90 FPS is not established.
The performance comparisons later in this document predate the timing fix;
they measure their stated builds, whose simulation speed followed render rate.

The accepted baseline uses real-time-paced 60 Hz world/camera updates,
disables original camera/action blur, and extracts the HUD onto a separate
two-metre panel. Actual eye/HUD/alpha captures verify the separation. In the
subsequent worn check, the user reported no blur in what they saw, a comfortably
placed HUD, and smoother walking and stick turns.

## Current performance and aiming iteration

The normal Steam profile now keeps **1728×1728 eyes** and uses a **90 Hz
display**, multiview, foveation mode 2 and no added XR FXAA pass. Simulation
remains 60 Hz at normal game speed; original blur stays off and the HUD remains
two metres away. The capture-free first-room screen held **75.0–77.0 new stereo
pictures/s** across ten five-second windows at elapsed 70–120 seconds
(mean 76.12, zero reported missed XR refreshes). This meets the requested
72 FPS floor in that unattended scene; combat, wider scenes and worn acceptance
remain separate checks.

| Display | XR FXAA | Mean new stereo FPS | Window range | Scored elapsed time |
| --- | --- | ---: | ---: | --- |
| 120 Hz | On | 67.16 | 66.7–67.6 | 70–95 s |
| 120 Hz | Off | 72.74 | 72.1–73.3 | 70–95 s |
| 90 Hz | Off | 76.48 | 76.0–77.0 | 70–95 s |
| 90 Hz | Off | 76.12 | 75.0–77.0 | 70–120 s |

All three screens used the same `cfab746b…` native ELF, 1728 eyes, multiview,
foveation mode 2, normal game audio and default driver settings. Each setting
has one measured run. At 120 Hz, FXAA-off reduced the two-eye composition span
from about 1.4 to 0.3 ms, but later pre-capture windows dipped to 71.0/71.9 FPS.
The 90 Hz display screen added margin without reducing image resolution. GPU
frequency stayed 903 MHz, temperature was 72.3–75.9°C, and the simulation
averaged 59.995 updates/s at 1.000× wall time over the extended screen.

The FXAA-off L/R/M/H/A captures were inspected at original resolution: distinct
world eyes and weapon/materials remain valid, with health/ammo and alpha kept
in the separate HUD. Default-FXAA A lacked world captures because its dump
interval fell beyond the run bound; prior same-ELF FXAA-on captures provide a
qualitative reference. Eye-gaze action availability is logged, but this does
not prove valid live gaze or physical controller acceptance. Evidence is in
`reports/black-fxaa-ab/`.

The installed launcher defaults `RECOMP_XR_FOVEATION=2` and
`RECOMP_XR_FXAA=0`, preserving explicit overrides. BLACK's private per-app key
`steam.app.3867396738.preferredRefreshRate` is 90 in live and saved SteamVR
settings. It was changed through `vrcmd --set-settings-float` without restarting
SteamVR; all other settings were verified unchanged. The temporary experiment
first restored its old 120 Hz value, then final installation adopted 90 Hz.

Controlled first-room screens at normal game speed now distinguish new stereo
pictures from the 120 Hz display loop. On identical O1 code, the 70–95 second
window measured a median **67.5 FPS at 1728×1728** and **90.5 FPS at 1024×1024**
(five windows, 90.3–91.4 FPS at 1024). These were off-head runs with multiview,
gaze-mode foveation, normal audio, blur off and the two-metre HUD. They establish
resolution scaling in this scene, not worn quality or sustained combat FPS.
The lower-resolution captures are visibly coarser. The user chose 1728 as the
normal launcher default and set a minimum target of 72 new stereo pictures/s
at that resolution. The 1024 result remains a diagnostic performance/quality
tradeoff, not the selected configuration.

Generated-code O2 was tested on the same source and input route: median
67.1 versus O1's 67.5 FPS, with all 17 native checks passing. Keep O1.
`BLACK_GENERATED_OPT_LEVEL=1|2` retains a reproducible build experiment; it does
not change the integer/aliasing/FP semantics flags or XMV reference settings.
A separate supported Turnip `sysmem` screen was small and confounded; no
driver override was enabled. GPU clock spans split flat-copy and HUD work from
the guest interval: roughly 0.02 and 0.06 ms respectively at 1728, so those
passes are not useful first optimization targets. These intervals include
possible CPU/submission gaps and must not be called GPU utilization.

The 6DOF prototype is enabled by the normal Steam launcher; bare-binary use
opts in with `RECOMP_BLACK_HAND_AIM=1`, and an explicit `0` keeps the original
behavior. Walking uses the left stick; the right controller drives the gun's
translation and rotation. Health and ammo stay on the two-metre HUD. While
hand aiming is active, its original fixed centre dot is replaced by a stereo
direction marker on the gun's continuous aim ray. The marker uses a nominal
20-metre depth; it does not predict a collision or remove original bullet spread.

The current native build passes all 24 checks. Earlier synthetic pose runs
verify real player-ray and visible weapon changes. The implementation reuses the supplied
recompilation's actual local-player `1DBD50` firing path,
after original spread, and retains the original collision/projectile branches.
One rigid world transform moves the real muzzle/ray and temporary weapon/flash
matrices together. Persistent game matrices and enemy rays stay unchanged.

Pre-trigger placement reads the actual `16B1E0` player flash producer's bone-1
affine translation before its flash-specific spin/scale. It validates the local
weapon, descriptor, model and bone data without another guest call. If that
producer is unavailable, the first actual local shot remains a calibration
fallback. Calibration resets on player, scene or weapon/descriptor changes.
Rendering without a simulation step follows the newly latched hand pose.

Immutable eye/gaze/hand/ray snapshots are associated with the four existing
flip-packet parameter writes and selected by the actual pushbuffer scanner.
A changed ray after publication reserves a fresh snapshot before modifying
the next shot or temporary upload. Repeated equal rays reuse their payload;
resource exhaustion prevents the next correction. Invalid-tracking packet
overwrites clear stale physical-alias tags. No guest commands, fences or
updates are inserted. The separate grip pose is optional; aim still requires
fresh, focused, valid and tracked position/orientation.

The marker uses the same snapshot's eye pose and asymmetric FOV. Tiny bounded
colour clears draw its dark rim and white centre in each final eye image. The
HUD classifier omits only the observed eight-vertex centre-dot draw; health,
ammo, tutorials and full-screen fades retain their existing route. Tracking
failure restores ordinary aim and the original dot together.

Shot-time camera reconstruction uses the current unparented
RwFrame modelling matrix: the draw-only camera state is reset between passes,
and the retained LTM can still be dirty. Parented cameras fall back without
adding a guest update or collision query. The test-only synthetic-pose option
is explicitly labelled and excluded from tracked-controller and performance
acceptance.

Prototype limits: only the proven firing arm is transformed, the muzzle is
placed at the controller aim origin rather than a discovered skeleton grip,
and camera-to-hand wall occlusion is not yet clamped. The earlier synthetic
comparison moved the real ray origin by 0.135 metres
and direction by 30.0 degrees; all four full-resolution eye images show the
matching weapon pose, with HUD/alpha separation retained. These results do
not establish physical controller tracking or synthetic-run performance.

`RECOMP_BLACK_AIM_TRACE=1` enables bounded diagnostic evidence without changing
aim behavior. Every 120 title iterations it records pose variation,
calibration identities and weapon-render acceptance/rejection counts, stopping
after 240 summaries. The first 48 shots include transformed rays; the first
eight also include the exact pose, original ray and shot-time camera matrix.
XR-side records identify the current interaction profile, aim/grip action
activity and location flags, including the exact rejection reason.
This separates pose transport from actual weapon transformation and provides
the geometry needed to investigate a directional mismatch. Normal launches
leave the trace off.

The performance and synthetic-mesh reference ELF SHA-256 is
`cfab746bc2a1be6ca38fbe23bcc8138070d874167e487ce6f5de17fdf1c20152`.
The installed stereo-correction build is
`7e2bf60527f9d81c478bc75af0b97e2f992eacfb9b782fc336b4b85115dd7850`
(Build ID `c6c75f46fea5eeb81a10295514470a7bf43d2271`). Full-resolution
gun/reticle image checks are tracked in `reports/black-gun-reticle/`; native
movie-skip build/test records are in `reports/black-cutscene-skip/native/`.
Launcher SHA-256 is
`8513886521b642bf176c9ba2d9403094470760b154de419dfbc1677da131a802`.
The pre-correction `20fa9900…` ELF and previous `cd3f9a90…` baseline remain recovery
copies; `cfab746b…` remains the active performance reference.
Compact evidence is in
`reports/black-hand-live-fix/`, `reports/black-hand-aim-worn/`,
`reports/black-aim-probe/`, `reports/black-eye1024/` and `reports/perf-6dof/`.

| Area | Verified unattended | Remaining acceptance |
| --- | --- | --- |
| Native host | ARM64 build, resolved dependencies, native Steam launch, Adreno Vulkan output | Physical input |
| Title/UI | Title, main menu and mission-start screens render; Start/A progresses | Physical navigation across menus |
| Game progression | First Veblensk interior, weapon, lighting and HUD render | Sustained mission progression and enemy combat |
| Input | Real OHCI/XID player one; movement changes position; trigger fires 15 shots | Steam-launched physical controller |
| Movies | Natural completion, verified NEON conversion, opt-in supplied movie skip | In-game cutscenes and audio fidelity |
| Storage | Isolated probe profiles and persistent-data entrypoint | Save/reload and reset survival |
| VR | Distinct full-resolution world eyes, weapon/HUD and attached OpenXR pad bridge | Physical controls, scene transitions, comfort and sustained performance |

The accepted flat run uses the fourteen-seed artifact below. Normal Start/A
reaches the main menu at 16.6 seconds and mission-start selection at 22.9.
At 35.35 seconds the world is visible; three ready samples establish core state
`0x1C` and the world camera at 37.41. Left-stick input moves the player about
7.6 game units; right-trigger input raises the shot counter from 0 to 15.
No guest state is forced. The bounded run ends deliberately after the input
sequence at 68.48 seconds; its cleanup signal is not a game crash.

## Cutscene skipping

During a non-looping movie, release A, then hold the physical A button for
half a second to skip; release it once playback ends. Each clip requires its
own fresh hold. A tap or A held from a previous menu does not skip a new clip.
Looping menu backgrounds keep playing.

The native `0C4570` wrapper samples the focused OpenXR pad directly, avoiding
host keyboard/SDL fallback. A monotonic 500 ms hold marks the movie's existing
EOF byte only after rechecking its manager, scene, movie, decoder and request
identity. Opening, failed, ended, looping, stop-pending and replacement-pending
movies retain the generated path. Focus loss and identity changes reset the
hold; a post-pump check also resets it when the original decoder reaches EOF.
The original loader still owns movie completion and teardown. No mission state
or scripted gameplay transition is forced.

The existing developer `RECOMP_BLACK_SKIP_MOVIES` and
`RECOMP_BLACK_SKIP_STARTUP_VIDEOS` overrides retain their automatic behavior;
normal launches use the manual control. This change does not add a global
button filter, so release A after the skip before using the next screen.

## Inputs and source identity

- Retail original Xbox BLACK: title `0x45410083`, XDK 5849, entry `0x00025A3F`.
- Supported `default.xbe` SHA-256:
  `df2739c372d254a90aeeccf5971d12097f22d89fbb90db021fda96dd4deb68f6`.
- Original PC project: `portingpete/Black-2006-Recomp`,
  `2041e5a97f1300dca128d51fc06e1ae32cea9f21`.
- Original Windows runtime remains in `third_party/xboxrecomp`.
- Native runtime: `third_party/frame-runtime`,
  `37a4dc776a692dc49f8ee6e0b763ed8b3a41b2c4`.
  The accepted flat artifact uses the earlier `27f7a649242c044807a719248facfddaff1e2b0c`;
  the current source adds default-off unresolved-stub diagnostics, shared-loader
  selection for Clang builds, semaphore-wait resource preservation,
  optional fixed/gaze-driven foveation, paired multiview replay and an absolute
  eye-resolution override, BLACK HUD shader recognition, optional tracked
  hand/eye pose epochs and split renderer clock telemetry.
  `FRAME_PROVENANCE.md` records the imported native runtime and licenses.
- Fourteen evidence-backed seeds: `scripts/icall_seed_functions.json`, SHA-256
  `974f23339f70991174d75e5fa53026ee830ff73f715b3bdafba236813a463a9d`.
- Manual XMV source SHA-256:
  `4c0b9c76516eeada8f208789eac792744a1edfcf080a2fb8a1dd72922a362b76`.

Retail assets, generated game bodies, saves and private probe data stay out of
Git. The native route uses lifter-time MMIO accessors, portable registers and
Vulkan. Windows fault decoding/D3D11 compatibility does not establish native
runtime correctness; original PC hooks are assessed individually.

## Accepted flat artifact

Built on Frame with Clang 19.1.7, CMake 3.29.2 and Ninja, two compiler jobs.
Vulkan is enabled; OpenXR is off. Generated C uses `-O1`, signed char, wrapping
integer behavior, no strict aliasing and no FP contraction.

- ELF SHA-256:
  `05ef74c8e72afe322b7422f3439bd3b18080498552f2e030706071a60f61fbd0`.
- Build ID: `2802d2fddb504303791d2ebf0bddafd930c1fa7b`.
- AArch64 ELF64; `ldd -r` resolves all dependencies.
- Generation schema 3: 13,757 translated, zero failures, 62 static unresolved
  stubs, 110 reported no-op instructions, 16 generated C files.
- Native CTests pass 5/5: AC97, XMV conversion and manual scanning, movie skip
  and its manual scanning. The later stub-logger production test also passes.
- Loader callback `0x001D6EF0` and internal aliases `0x00070014`, `0x00070020`,
  `0x0006FFA0` have actual translated bodies instead of empty stubs.

Compact generation/build/run proof is in ignored `reports/mission-loader-14/`.
`first-world.png` and `post-fire.png` show actual rendered game output.
Generation counts alone do not establish execution of every translated path.

## Verified stereo baseline

- ELF SHA-256: `736450220352ab95ccffc55b2540931446b17c212085903f74046e356e5a8996`.
- Build ID: `86fedfeb34f6bde4fc0cb2fc19c859eeb6d3353d`.
- Runtime `3ba7206`; generated game bodies remain from `27f7a64` with the same
  fourteen seeds. The subsequent generator change only adds optional stub tracing.
- Native Steam title path: `~/devkit-game/BlackFrame/black_frame`, with its
  launcher and isolated shared loader. The experimental build below supersedes
  this baseline ELF. Steam shortcut AppID `3867396738`, game ID
  `16610342510400634880`, compatibility tool `SteamLinuxRuntime_4-arm64`.
- A bounded 75-second Steam run produces distinct 1728x1728 world eyes and the
  same-slot 853x480 center image. Coordinator inspected all three full-resolution
  images. Steady windows report 300 stereo frames and zero spoiled frames.
- Actual pose/FOV metadata accompanies the eye dumps. Their horizontal image
  offsets include the runtime's asymmetric FOV; raw pixel alignment is not a
  binocular alignment test. Physical use remains a separate acceptance step.

A capture-free 100-second Steam run at 120 Hz establishes the initial idle-room
baseline. Six five-second windows after 70 seconds show **53.3–54.1 new stereo
pictures/s, mean 53.72**, at 1728x1728 per eye. The XR loop reports 120 Hz and
zero missed submissions; its repeated pictures are separate from new game
frames. Five nearby GPU windows average 10.38 ms game + 4.08 ms left eye +
4.13 ms right eye. This is an unattended first-room baseline, not combat or
wearer acceptance. The earlier capture run used 72 Hz and incurred readback
stalls, so its numbers are not an equivalent performance comparison.
`reports/xr-refresh-120/summary.md` and the primary log retain the measurements.
That historical baseline used a 120 Hz per-app preference, verified live and
from saved settings without restarting SteamVR. The current 90 Hz profile is
described above.

The original failure discarded every world replay because each guest GPU
semaphore wait reset the upload ring 3–4 times per frame. The fix preserves
ring bytes and deferred resources until frame retirement while retaining
submission, fence waits, new command buffers and cache invalidation. Ring-full
and readback resets still invalidate replay. This replaces repeated
`0 stereo / 300 spoilt` windows with real world eye output; it does not suppress
failure detection. Compact evidence is in `reports/xr-spoil-trace-retry/`,
particularly `captures/xr-007-L.png`, `xr-007-R.png`, `xr-007-M.png` and the
primary run log. Six host checks passed in the XR build; the later renderer-only
change was validated by incremental native build, resolved dependencies and
actual eye output.

## Fixed-foveation experiment

`RECOMP_XR_FOVEATION=1` enables native fragment density maps on perspective
world draws in the eye replay. Each immutable R32G32 map uses its eye's FOV
and a fixed forward center; this is not gaze tracking. HUD, screen-space
composition and clears retain full-rate rendering. Extension/format/init or
optional pipeline failures fall back to full quality. Default remains OFF.

Matched 112-second runs used the same 1728x1728 eyes, 120 Hz, normal AA and
first-room route. Six steady samples preceded the late full-resolution captures:

| Mode | New stereo FPS | Replay CPU | Game / left / right GPU-clock spans |
| --- | ---: | ---: | --- |
| OFF | 53.57 | 1.18 ms | 10.65 / 4.09 / 3.90 ms |
| ON | 53.80 | 1.28 ms | 10.81 / 3.86 / 3.90 ms |

The 0.23 FPS difference is not a demonstrated speedup. Images show actual
peripheral coarsening with center and HUD detail retained. Keep the mode off;
it is a rendering experiment, not a recommended performance preset. Compact
logs, image hashes and full-resolution PNGs are in `reports/xr-foveation-ab/`.
Multiview remains a separate optimization; foveation does not reduce the
duplicated geometry processing, eye copies or original game rendering.

A/B artifact: ELF `e1b77eb3213ee813bad3723c8c07ab268c074f5e3c1cbc80a5adc24bffc81529`,
source `5e2c259...`. The later optional-pipeline fallback correction is in
runtime `e9d2a15` (source SHA `a9cd2817...`). Its Mac syntax check and native
Frame build pass; ELF `e2ddc57f27845f1b139a875795a949ccb1088d0ad6d26b1073b46ee6269ddad2`,
Build ID `14dcd3d6a8d3dc823d4a5ef851dc18dfeaba247a`. Neither A/B run exercised
a pipeline failure; the guard does not change the successful FDM path.

Timing scope matters: q0 to q1 spans the guest's several submit/fence-wait
cycles before eye replay and can include CPU-caused queue gaps. The reported
`game` span is not pure GPU busy time. Eye spans include their complete replay
and FXAA; replay CPU excludes game simulation. These counters alone do not
establish that most frame time is active GPU work.

## Rendering profile

A 100-second Steam run of the corrected default-off build recorded Turnip
GPU events and twelve seconds of user-space CPU samples. It retained the
same first-room route, 1728x1728 eyes and 120 Hz, with no image readbacks.
Instrumented steady windows delivered approximately 51.1–52.5 new stereo
pictures/s, with no spoiled frames or missed XR submissions. This profiled
run is not a clean performance comparison with the capture-free baseline.

In the final twenty GPU-timestamp seconds, closed render-pass intervals
totaled 9.471 seconds: 6.034 seconds in 1728x1728 GMEM passes, 2.529 seconds
in 1728x1728 sysmem passes and 0.762 seconds in 853x480 sysmem passes, plus
smaller targets. The eye-size passes include substantial geometry/binning
work. Image-copy intervals also totaled 2.804 seconds; event categories can
overlap and must not be added together. The union of all paired events was
12.310 seconds. The remaining 7.690 seconds is uncovered by these events,
not established GPU idle time or a device-wide utilization measurement.

CPU profiling collected 1,822 samples with zero lost. DSP execution, draw
culling and pushbuffer processing were prominent across threads. The main
thread accumulated 4.10 scheduled seconds and 0.20 seconds of runqueue wait
over the 11.8-second interval; its remaining time does not by itself identify
what it waited for. GPU frequency was 903 MHz and temperature 81.7–82.9 C
during sampling. These results support testing shared world-eye rendering,
but do not establish a single CPU/GPU bottleneck or promise a speedup.
Compact results and reproduction details are in
`reports/xr-render-profile/profile-report.md`.

## Optional multiview replay

The pending draw batch may instance constant-only updates in flat rendering.
Stereo recording keeps one projection and HUD classification per recorded
event, so an appended instance must have the same viewport, perspective
classification and recovered projection, including its near/depth terms.
Otherwise I split it into another recorded draw. Plain screen-space draws
also stay separate so their HUD bounds cannot come from another instance.
Compatible world instances remain batched; flat rendering is unchanged.
`RECOMP_DRAW_STATS=1` reports these splits as `[vr-instance]`.

I found this lost-per-instance-state case while investigating flickering
models and one-eye explosions on November 4. The production-function
regression covers projection changes, borrowed projections, viewport
changes, translated instances and the flat path. The first-room baseline
only appended about three instances per frame, so this guard alone does
not explain the wider rendering problem.

The executor also had an optional CPU bounding-box optimization which
discarded batches outside the guest's 80.1-by-50.6-degree camera before
the stereo recorder saw them. The baseline logged 73–84 discarded draws
per frame. I added `NV2A_BACKEND_RAW_REPROJECT`: the Vulkan backend requests
it for XR or a stereo probe, retaining these batches for actual per-eye GPU
clipping. Flat backends retain the old optimization. Face culling, depth,
stencil and the game's own visibility logic are unchanged. Draw statistics
still report how many batches the stock-camera test would discard, labelled
`retained for reprojection`. The production culler test exercises geometry
outside the stock camera but inside a wider eye's field of view.

The first-room paired capture also reproduced the one-eye flame with
foveation off, and it remained one-eyed with CPU batch culling disabled.
Its vertex program produces `oPos = v0*c98+c97`: x/y are already surface
coordinates and z is the original 24-bit surface depth. These draws used to
stay at identical screen coordinates while testing against different eye
depth images. I now recognize that position expression by its instructions,
reconstruct clip coordinates from the final pixels/depth, and apply the
existing per-eye transform. Only depth-tested, blended draws with a known
world projection use this path; HUD and full-screen composites keep their
original rules. Depth testing stays enabled, and there is no fixed-distance
effect plane. The same shader conversion works in multiview and multipass.

`RECOMP_XR_EFFECT_TRACE=1` records at most 32 samples of this semantic path,
including its original input, scale/bias constants and output position.
`RECOMP_DRAW_STATS=1` counts the reprojected effect draws. The focused
regression uses an actual captured particle vertex with asymmetric eye
FOVs and a rotated/translated head, checks projected x/y and depth, and
validates four generated Vulkan shaders: ordinary world and screen particles,
each in single-eye and multiview form. The native build passes all 24 tests;
the local shader checks also pass Vulkan 1.2 compilation and SPIR-V validation.

I captured the correction on ELF
`7e2bf60527f9d81c478bc75af0b97e2f992eacfb9b782fc336b4b85115dd7850`,
Build ID `c6c75f46fea5eeb81a10295514470a7bf43d2271`, with 1728-square eyes,
multiview, foveation mode 2 and the default culler setting. The first-room
window flame is now visible in both eyes, before and after firing, with the
window beam still occluding it. The baseline and cull-off captures had the
flame in the left eye only. One 300-frame interval retained 73 stock-camera
off-screen draws per frame, reprojected 8,252 particle draws and split 1,199
constant-only draws. The culler reported zero check mismatches. These are
rendering-correctness counts, not a matched performance comparison.

The images are under `reports/black-render-flicker/captures/`, with the
corrected pairs in `final/room-pre-fire` and `final/after-fire`; native checks
and the run identity are in `reports/black-render-flicker/native/final-renderer/`.
The outdoor scene still needs its own comparison before attributing all
missing geometry to this correction. The scripted and live pad routes now
accept `rsl`, `rsr`, `rsu` and `rsd`, using normal right-stick input to reach
that area. Their production-parser regression covers both routes and release
timing, alongside the existing buttons and left-stick controls.

The BLACK Steam launcher defaults to `RECOMP_XR_MULTIVIEW=1`; setting it to
`0` selects the original separate eye passes. The shared runtime itself
remains opt-in. Multiview selects a two-layer world target when available.
Perspective world draws use one submission with `viewMask=3`;
the vertex shader selects the eye matrix with `gl_ViewIndex`. Two matrices
occupy 128 bytes of push constants. Contiguous screen-space and self-read
draws retain their ordinary shaders and replay separately through each
layer's 2D view. Existing FXAA, final eye images and XR publication remain
the same. Guest state still advances once, independently of the eye count.

The initial mode is single-sample. MSAA, unsupported features
and optional resource/pipeline failures use the existing multipass renderer.
Native foveation can be combined with multiview using the opt-in mode below.
`[vr-multiview] active` confirms paired replay; a supported-feature message
alone does not. `[vr-gpu-multiview]` reports paired replay and both-eye
composition separately rather than assigning the shared work to one eye.

The initial multiview A/B used native ELF
`2ad2851755b94cf0ac86b23c0ce8db8847eeacf2993b9663a4d6dd2e3a3c00f6`,
Build ID `015c26eb81e9829856a30994a0675f00fe76a919`. Native incremental
build and resolved dependencies pass. Four production shader variants
compiled and passed SPIR-V validation; the default shader output remained
identical across eight configurations.

Matched 112-second Steam runs on that same ELF used 1728x1728 eyes, 120 Hz,
the same first-room route and AA, with foveation off. Six FPS windows from
70–100 seconds preceded the late image captures:

| Mode | New stereo pictures/s | Replay CPU | Eye rendering GPU-clock spans |
| --- | ---: | ---: | --- |
| Separate passes | 52.97 | 1.19 ms | left 4.26 + right 4.10 ms |
| Multiview | 58.93 | 0.82 ms | paired replay 5.68 + both-eye composition 1.30 ms |

Multiview increased new stereo output by **11.3% in this single matched pair**.
The runtime confirmed active two-layer rendering with 429 paired world draws.
Both modes reported zero spoiled frames and missed XR submissions in the
scored windows. Both later reported sixteen missed submissions near the image
capture; those windows are excluded from the performance comparison. GPU
temperature rose from 61.4 to 68.8 C for OFF and 64.9 to 70.4 C for ON, with
578 MHz before/after both runs. Wider scenes and repeated trials can differ.

Coordinator inspected all six full-resolution OFF/ON L/R/center images.
World geometry, materials, lighting and HUD matched, with distinct eye views
and expected animation differences. Compact logs, image hashes and PNGs are
in `reports/xr-multiview-build/`. This establishes a working first-room
optimization; wider gameplay and physical acceptance remain separate.

## Gaze-driven foveation with multiview

`RECOMP_XR_FOVEATION=2` combines paired world rendering with native
`VK_EXT_fragment_density_map_offset` and `XR_EXT_eye_gaze_interaction`.
Immutable two-layer R32G32 maps follow the per-eye FOV. Gaze is located at
predicted display time and published with the same eye-view snapshot;
8-pixel-quantized offsets move the sharp region without per-frame uploads.
World pipelines use the maps; HUD, screen-space passes, copies and FXAA
retain full-rate rendering. This uses application-owned maps rather than
forcing Valve's FDM debug layer or attaching foveation only to final copies.

Tracked and briefly held gaze use radii 0.25/0.65 relative to half the eye
dimensions, with requested 1x1, 2x2 and 4x4 fragment regions. The gaze bridge
reuses Stargate's 12 ms filter and 1.5-degree leash. Samples older than
100 ms are rejected; a blink can hold the last direction for 330 ms, then
the renderer selects the generous centered 0.55/0.90 profile. Missing
features, resources or optional pipelines preserve fixed foveation or
full-quality multiview as applicable. The current normal launcher enables
foveation mode 2 with multiview, as described in the profile above.

A same-binary 112-second comparison at 1728x1728 per eye and 120 Hz measured:

| Foveation mode | New stereo pictures/s | Game / paired replay / composition GPU-clock spans |
| --- | ---: | --- |
| OFF | 59.03 | 9.94 / 5.53 / 1.42 ms |
| Gaze-aware | 58.97 | 9.98 / 5.36 / 1.60 ms |

There is no meaningful FPS gain in this first-room pair. Both modes had
zero spoiled frames and missed XR submissions in the scored 70–100-second
windows. The ON runtime reported tracked gaze and changing per-eye offsets;
this automated run included no deliberate wearer gaze pattern or synthetic
gaze. Full-resolution eye comparisons show peripheral coarsening with
central geometry and HUD retained. Late image capture also caused a brief
fixed-profile transition, so those images do not establish a continuously
tracked profile. Both runs inherited and preserved Steam's normal
`VK_LAYER_VALVE_rpo:VK_LAYER_VALVE_fdm_injection` stack, with no forced FDM
debug settings. Compact evidence is in `reports/xr-foveation-mv-ab/`.

The A/B ELF is `46d3bd2e6cc9cd1a0101102cb354a87f9b22d9b4ebad132c50accfc242a7a067`.
The pre-timing-fix native ELF is
`91d1be2c04ce314f19eef821e06df26129a8967a7e82acc398e361592dacc27f`,
Build ID `81294328c4aef914b46a87059c638e663547b624`. Its subsequent one-condition
correction excludes HUD depth targets during depth preallocation when HUD
is rendered separately; the measured inline-HUD path remains the same.
Native build and resolved dependencies pass, as do OpenXR ON/OFF syntax
checks and production math tests for asymmetric FOV projection, offset
direction/granularity, clamping, stale snapshots and blink hold. A subsequent
capture-free bounded run of this current ELF reached the foveated world,
reported changing runtime gaze offsets, and exited without a fault. Controlled
visual acceptance that detail follows the wearer's gaze remains separate.

## Correct world speed with independent rendering

The original lifted world loop advanced the retail 1/30-second timers and
simulation once per rendered frame. A read-only native SIMLOG confirmed
1.61–1.64x world time at roughly 48–50 renders/s, matching the wearer's report
of fast character movement and animation. QPC/RDTSC units were consistent;
changing their frequency would not address this fixed-step update coupling.

`frame/sim_patch.py` patches the verified `sub_0020F6A0` update boundary during
generation. It keeps the original update, tick counter and both timer calls
together at 30 Hz; rendering and the common tail still execute once per render
iteration, including iterations with zero updates. A monotonic accumulator
permits at most three catch-up updates, resets after a suspension over 250 ms,
and cancels catch-up on a scene/object transition. The guest register/stack
prologue and epilogue execute once. Other game states retain their original
lifecycle. No retail generated body is distributed in Git.

The normal Steam launcher enables this with `RECOMP_BLACK_REALTIME=1` and
restores square 1728-pixel eyes with `RECOMP_XR_EYE_SIZE=1728`. The latter takes
precedence over relative `RECOMP_XR_EYE_SCALE`; the runtime recommendation had
changed to 2160, so relative scale alone did not reproduce the earlier target.
An explicit `RECOMP_BLACK_REALTIME=0` retains the original loop for diagnosis.
`RECOMP_BLACK_SIMLOG=1` enables read-only five-second guest timer samples under
the guest lock; it is off in normal launches.

Worn timing-corrected baseline ELF SHA-256:
`12523abcecdfdb8cdf796107867fd3908ca74ba3354b83985fd6d5ab32f655e8`,
Build ID `0847276985aa94697da7f0c9176216f4f25c0a64`.
The native suite passes 8/8, including production lifted-loop tests for zero,
one and three updates, the original fallback, scene transitions, one render
per iteration and stack/register preservation. Scheduler tests cover fixed
30/60/90/120 Hz and variable render cadence. Generation checks pass 15/15.

A controlled first-room run at 2160x2160 measured mean 1.002x world speed at
roughly 45–49 new stereo pictures/s. A separate 1080x1080 control reached
roughly 76–81 pictures/s with the correct simulation speed: reducing eye
pixels alone did not sustain 90 FPS in that view. Its base game timestamp
span remained about 9.3–9.5 ms, while paired replay/composition fell to about
3.4–3.5 ms. The base span includes CPU submission/fence-wait gaps and cannot
be labelled pure GPU work.

The subsequent 240-second worn run restored 1728x1728, used gaze foveation
and normal game audio, and confirmed natural movement/animation speed.
42 of 45 simulation ratios were 0.98–1.03x; three intervals dipped to
0.13–0.40x, including two around inactive/resume state. Rendering varied from
55.5 to 119.2 new stereo pictures/s (38 full windows, mean 84.0), with no
spoiled stereo frames in those windows. The wearer reported noticeable
judder/dropped frames. Original 30 Hz actor simulation remains uninterpolated;
high render FPS alone does not establish smooth motion or headset comfort.
Compact evidence is in `reports/black-simlog-probe/` and
`reports/black-eye-profile/`. Sustained performance, combat, save/reload and
wider scene transitions remain open.

The post-fix CPU profile at 1728x1728 sampled the first-room view at
57.6–57.9 stereo pictures/s. Timestamp spans were 10.42–10.60 ms for the base
game, 5.43–5.63 ms for paired eyes and 1.27–1.40 ms for composition. The main
thread ran for 3.207 seconds and waited on the runqueue for 0.306 seconds
during twelve seconds of sampling. These mixed CPU/submission/GPU intervals
do not isolate pure GPU busy time. A separate Turnip JSON-trace attempt
crashed in the graphics driver before gameplay. The CPU-only run completed
its samples, then ended when another session launched 4 Queens over BLACK;
the user relayed that session's admission of bypassing a refused booking.
That later interruption is not a BLACK game crash. Compact evidence and
raw-file hashes are in `reports/black-eye-profile/profile-summary.md`.

## Smoother game camera and a sharp HUD

The wearer localized the remaining judder to walking and stick turns.
The guest camera update runs inside the world update; physical head pose
is applied independently on each stereo replay. `RECOMP_BLACK_REALTIME_HZ=60`
selects a 60 Hz world/camera cadence while retaining real-time pacing and one
render per iteration. The Steam launcher selects this mode by default; bare
native execution defaults to 30 Hz.

This mode reuses the supplied PC recompilation's timing corrections rather
than changing the render rate's effect on game speed: the guarded pre-init
step change, render oscillator, both angular-control terms, both Verlet drag
terms, and fresh-world sleep threshold/settling duration. The rate is fixed
before world/gravity initialization. Native vblank remains at 60 Hz; the PC
120/240 Hz movie and idle-yield changes are unnecessary. The shared spatial
1/30 constant is untouched. Native floating-point environment and guest
register state are preserved. Catch-up remains bounded to 100 ms (six ticks
at 60 Hz), with the existing suspension and scene-change resets. The
30 Hz path remains available with `RECOMP_BLACK_REALTIME_HZ=30`.

The Windows renderer's added depth-of-field shader is absent on Frame.
The native blur controls instead reuse the existing recompilation's hooks
for the original game's camera-motion and reload/aim blur. The camera-history
producer still runs; only its final blur strength is cleared. The action
compositor's sole mode read selects its existing no-draw branch, without
mutating the persistent mode. HUD/UI composition uses that shared compositor;
the exact tutorial-popup blur still requires a visual check. Dialogs, text,
glow and colour grading are retained. The current performance profile disables
the native runtime's added XR FXAA pass independently of those original effects.

The Steam launcher defaults `RECOMP_BLACK_MOTION_BLUR=0` and
`RECOMP_BLACK_ACTION_BLUR=0`; setting either to `1` restores that original
effect. Direct native XR launches also default these original effects off.
The launcher sets `RECOMP_XR_HUD_DISTANCE=2.0`: the separate alpha HUD quad
is two metres along the current head direction from the eye midpoint in
OpenXR local space. Its existing 44-degree angular width is retained, so
the distance change preserves its apparent size. Explicit environment
overrides remain available.

HUD distance alone initially had no effect: BLACK's HUD stayed embedded in
both world eyes because its vertex shader was not recognized by the shared
extractor. The native runtime now recognizes the position operation
`oPos.xyz = v0.xyz + c[k].xyz; oPos.w = c[k].w`, computes the pixel bounds,
and mirrors the existing shader's small-w clamp. BLACK supplies zero w;
rejecting it in the bounds calculation incorrectly discarded valid HUD draws.
Ambiguous shaders remain unclassified, and the existing post-composite and
full-screen-fade exclusions are retained.

The final bounded Frame run reported `route=panel`, seven marked HUD draws
and one full-screen draw retained in the eyes. Coordinator inspected all
five original captures: L/R contain the distinct world and weapon without
health/ammo/crosshair; H contains those UI elements; A has their isolated
alpha with the rest transparent. The active OpenXR HUD quad is 2.00 m away.
Compact capture proof is in `reports/black-hud-fix-final/`.

The same ELF then completed a 240-second worn check with normal game audio.
The user reported "No blur in what I saw", "Comfortably placed" for the HUD,
and "Smoother now" for walking and stick turns. This accepts the observed
blur, HUD comfort and movement changes; it does not establish coverage of
every tutorial popup or sustained 90 FPS. Compact session evidence and the
wearer feedback are in `reports/black-hud-worn/summary.md`.

Installed ELF SHA-256:
`cd3f9a90b5fd1977c835c19e18b471d55e2eccd9dc4d2e7de6f9b6b93cbb9cd0`,
Build ID `6704b8a746e68002caf74e8ea879b5d81792eebc`.
The parent native suite passes 16/16, covering the actual lifted blur
no-draw branch, history/state preservation, clock/physics corrections and
existing audio/movie integrations. Separate native HUD shader-recognition
and production-bounds tests pass, as does the final launcher smoke test.
The native build and `ldd -r` pass; diagnostics, captures and scripted input
remain off on normal Steam launches. Sustained 90 FPS remains open.

## Reproduction

Run the full build on Linux ARM64 with Vulkan, SDL2, OpenSSL, epoxy, glslang
and SPIRV-Tools development libraries; OpenXR development files are required
when building stereo. Put the supported extracted disc in
`game/`, preserving its layout. Invoke the generator from a task-specific
Python environment with Capstone; the validated Frame venv uses Python
3.12.3 and Capstone distribution 5.0.9. Its module/API identifies itself as
5.0.7; both hosts decode the required FUCOMPI bytes identically.

```sh
python frame/generate.py
CC=clang cmake -S frame -B build-frame -GNinja \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBLACK_GEN_DIR="$PWD/build-frame/gen" -DNV2A_VK_XR=OFF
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

Build the stereo candidate with `-DNV2A_VK_XR=ON`; activate it at launch with
`RECOMP_XR=1`. The runtime replays recorded draws per eye without repeating guest
updates, uses its world-draw-count heuristic for world/cinema selection, and
routes OpenXR actions through the existing player-one pad. BLACK-specific scene
classification uses the generic heuristic; the loading card can enter stereo
before the world, and wider scene-transition coverage remains open. On a system
whose OpenXR package
selects a GCC-LTO archive, `-DNV2A_VK_OPENXR_LOADER=/path/libopenxr_loader.so.1`
selects a compatible shared loader while retaining the package headers. The
current Frame build reuses the existing native FlatOut2VR loader in a BLACK-only
dependency directory; no system libraries are replaced.

`frame/LAUNCH-STEAM-FRAME.sh` installs beside `black_frame` and `lib/` in the
native Steam title. Data defaults to `$XDG_DATA_HOME/black-vr-frame/game`, saves
to its `saves/` folder, and logs to `$XDG_STATE_HOME/black-vr-frame`. One-shot
`vr-diag` values select bounded development captures; normal launches do not
force rendering, inject input or skip movies. `RECOMP_XR=0` selects flat output.
Normal launches enable the 60 Hz world clock fix, hand aiming, multiview,
1728x1728 eyes and foveation mode 2, with XR FXAA off. Explicit environment
values can restore FXAA or disable foveation. BLACK's Steam preference selects
the 90 Hz display mode.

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
  camera is exercised by the first-mission run.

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

The accepted run sets `RECOMP_BLACK_SKIP_MOVIES=1` explicitly in the child
process environment. This reuses the supplied BLACK movie pump override and
preserves its generated fallback when skipping is off. It removes long opening
cinematics from development iterations without bypassing normal menu input or
forcing mission state. The native physical-memory getter is reused for safe
movie-object validation.

The owned-child `/proc` sampler refreshes primary and contiguous RAM mappings,
checks ranges, and follows the shot counter through two dereferences of
`0x2D12CC`. Normal left-stick input at 45.70 seconds changes position from
`[-4.2275,-0.3333,52.6023]` to `[-10.4349,-0.3438,56.9378]`.
Right trigger at 58.09–60.15 seconds raises shots from 0 to 15, stable at the
post-fire idle sample. The image remains the first-person indoor scene.
Enemy combat, audio fidelity and persistence are not established by this run.

An initial invocation omitted the skip environment and reacted to a stale
standby event; it provides no mission evidence. The corrected task-local runner
sets the environment explicitly and compares activity against its preflight
baseline. Retained evidence distinguishes runner termination from game faults.

Use canonical Frame booking and fresh standby/scene evidence before launch;
release promptly. Probes use headless Vulkan, flat or forced-render XR,
isolated saves,
`RECOMP_AUDIO=0` and `SDL_AUDIODRIVER=dummy`, keeping DSP/APU execution active.
Never mute for tests. Record and verify the exact speaker and EQ identities,
volumes and mute states on every exit. Preserve the current user settings,
including changes made between sessions, rather than restoring a historical
volume baseline.
An earlier false audio comparator included a transient wpctl client PID;
raw results and independent unchanged-output checks are retained.

Keep primary compact logs until review, selected completed images and current
build/gen/runtime/ROM inputs. Remove staging generations, duplicate trees,
excess captures, temporary executables and unusable probe saves. Prior probe
chronology and hashes are retained in Git history and compact ignored reports;
this file tracks the current handoff.

## Stereo gate and draw inventory

Flat control response and native Steam stereo output are established. The
runtime records draws once and replays per eye without repeating guest updates.
Simulation tick/interpolation and wider rendering behavior still need coverage.

| Draw or interaction | Native VR work still required |
| --- | --- |
| World camera and culling | Validate runtime eye views at 0/90/180° yaw and wider scene coverage |
| Weapon, arms, muzzle flash | Native synthetic mesh/ray proof complete; physical grip, wall occlusion and other firing arms remain |
| HUD, scopes, menus | Two-metre health/ammo HUD and stereo direction marker implemented; scopes/menus and wider scene coverage remain |
| Blur, reflections, screen effects | Inventory history/feedback and supply correct per-eye sources |
| Scripted cameras and movies | Detect native state and provide comfortable cinema presentation |
| Controls | Physical Frame map, focus/recentre and gameplay response in XR |

Unattended eye images and game-state parity precede performance claims.
Physical controls, audio fidelity, save restoration and worn acceptance remain
separate checks. A native build or title capture alone is insufficient.
