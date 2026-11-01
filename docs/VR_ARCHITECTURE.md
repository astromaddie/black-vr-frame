# BLACK on Steam Frame

## Target and current state

Native Linux ARM64, Vulkan, standalone on Steam Frame. Establish the retail
game's menus, input, first-mission combat, audio and saves before adding stereo.
The independent `frame/` build leaves the original Windows project intact.

The native host and generated BLACK code compile and link on Steam Frame as
an AArch64 ELF, with all dynamic dependencies resolved. AC97 reset handling,
real DSP execution and Kelvin DMA semaphore completion advance the retail
game into video rendering on the Adreno GPU. Scripted player-one input reaches
the ready main menu, difficulty selection and the first mission's cinematic.
A corrected x87 flag translation removes the opaque rectangle from new title
and movie captures; BLACK, PRESS START and the copyright are visible.
Physical input, interactive first-mission gameplay, audio fidelity, saves and
worn output remain unverified. OpenXR and stereo are off.
This is a development port, not a playable release.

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
Windows compatibility does not establish native runtime compatibility.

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

The native host loads all 13 retail sections and enters `0x00025A3F`.
`frame/ac97.c` fixes the reached cached-reset loop in `sub_002228D9` by
clearing RR bit `0x02` synchronously on AC97 control writes. It preserves the
other bits and neighboring registers. Production-model tests pass in Release,
ASan/UBSan and native Frame CTest:

```sh
ctest --test-dir build-frame -R '^black_ac97$' --output-on-failure
```

The real DSP implementation also passes `apu_dsp_integration`,
`apu_mixdown_all` and `apu_mixdown_two_bins` on Frame. A retail hardware
watchpoint captured the command at guest `0x837A4810` changing from `3` to `0`
in the APU worker through `apu_copy_phys` -> `scatter_gather_rw` ->
`dsp_dma_run` -> DSP `MOVEP` execution. The main thread left that command loop.
No completion-acknowledgement override was enabled.

That first DSP ELF used a vector-6 APU override, which source review corrected.
The original host's `XBOX_APU_VECTOR` is 5: guest ISR `0x0021D042` calls
`0x0021CFA6`, which reads `0xFE801000`. The vector-6 ISR is AC97 and reads
`0xFEC00130`. Current source uses the native initializer's default vector 5.
The corrected build passes `black_ac97` and has SHA-256
`c2b341346ea2bd0c0c07a84bf7da1e40dda217326b93bf668ab128f9c7b0cd14`.
Its bounded retail probe passes DSP initialization and produces one actual
Vulkan flip and capture: a black screen with a thin rectangular outline.
This is not a useful menu or gameplay baseline.

The semaphore baseline stalled in a GPU progress-marker wait in Thread 1 at
`sub_0026CBA0` / guest `0x0026CBB0`. Both timed samples show:

- Fence word at guest `0x82FDE000`: `3`.
- PGRAPH pattern color at `0xFD400B10`: `0x5FC5D9AC`.
- Actual loop predicate `((word << 2) ^ pattern_color) & 0x7C`: `0x20`.
- USER PUT and GET: both `0x02FE2EEC`.
- Pushbuffer scanner: 4,028 words, zero unknown words, one jump.
- Vulkan flip count and executor flip count: both one.

DWARF optimized out `L_esi` and `L_edx`; the predicate is recovered from the
exact ELF's disassembly and live ARM64 operand registers, with the ELF hash
pinned by the supervisor. The infinite `NtWaitForSingleObjectEx` belongs to
worker Thread 10, not main. Software rasterizer pixel counters do not measure
Vulkan output.

The final ring contains pattern writes with parameters `0x5FC5D5A4` and
`0x5FC5D9AC`, paired with Kelvin semaphore releases `9` and `0xB`; their low
marker bits agree. The previous native executor only performed a release when
its manual `s_sem_va` destination was nonzero, but the standalone host never
called the destination setter. `nv2a_semaphore.c` now resolves the context
handle through RAMHT/PRAMIN,
applies the DMA object's inclusive limit and offset, and maps the destination
through the native physical resolver. The Vulkan backend flushes pending
instanced draws and checks completion before publication; GL uses its context
thread. Foreign subchannels, unaligned destinations, out-of-range descriptors
and failed synchronization do not publish a semaphore. Release and ASan/UBSan
tests pass locally, and the native semaphore and AC97 CTests both pass.

The resulting ARM64 ELF has SHA-256
`cb1d5feeb93618956ea1d6da960a3ed988d1fe9ec26e2e7aac38c4acfd250aa1`.
Retail observation establishes the old predicate passing: fence word `5`,
pattern color `0x5FBE4C14`, masked predicate `0`. The runtime's context handle
is `8`, offset `0`, and manual override `0`. Main leaves the old spin and the
same bounded run reaches 301 Vulkan flips (199 and 301 at the timed samples),
on Turnip Adreno 750. This count is boot-progress evidence, not a performance
measurement: the probe includes GDB stops, frame readbacks and intro decoding.

The captures progress from black to the intro/title artwork, with a centered
opaque rectangle still obscuring the image. File tracing opens
`videos/LO_N_US.xmv` then `videos/AK_N.xmv`; main is sampled in XMV conversion
`sub_002401D2`. A separately decoded source video frame does not contain that
rectangle. This is not yet an interactive menu or playable baseline. The same
unseeded run reached unresolved indirect targets `0x0011FC60`, `0x0011C1A0`
and `0x0011CA90`. All three are valid `.text` entries with read-only-data
pointers and complete return paths. The seed file now includes them alongside
`0x0011B890`; normal regeneration translates 13,748/13,748 functions with zero
failures and no additional no-op instructions. Existing overlapping entries
`0x00120000` and `0x00120014` retain their own instruction suffixes and entry
state. The seeded native build passes `black_ac97` and has SHA-256
`adc1acb6e092ba71b73e638c184b8de3f5b2a6230866cfcfea5bdcc765fa4591`.
Those three misses disappear on its observed 60-second retail path. This does
not establish that all indirect calls are resolved. Do not hardcode captured
semaphore addresses or bypass waits.

The native input path supports SDL pads and emulated OHCI/XID reports.
The startup count of two pads is capacity, not proof of attached physical
controllers. Headless mode retains USB reporting. Existing scripted test input
uses `RECOMP_PAD_SCRIPT='4000:start:300,9000:a:200'` with times measured from the
first USB report; `RECOMP_PAD_LIVE` accepts appended input steps when its file
exists before that report. Neither scripted menu navigation nor physical
Steam-launched input has been accepted yet.

The combined controller/render probe samples both OHCI models at 12 and 32
seconds: zero MMIO reads/writes, HCFS and interrupt enables zero, initial port
state intact. No temporary breakpoint fires in guest USB initialization
`0x0027D365` -> `0x0027D0D1` -> `0x0027D3A7`, control transfers, or input reports.
No ISR is connected on vectors 1/2; pad address/configuration and script epoch
remain zero, with script count `-1` (uninitialized). Effective hardware-info
bytes are `00 00 00 00 A1 B1 00 00`, which would allow the known initializer's
MCP-revision branch if it were called. This baseline motivated the guest
initializer trace below, rather than fabricated report delivery.

The caller trace finds an ordinary guest call chain, rather than a missing
host initializer callback: `0x000E1A00` -> `0x0020D930`, state 7 ->
`0x00204E30`, state 1 -> `0x000C2460` -> tail thunk `0x0027DD24` ->
`0x0027D058` -> `0x0027D365`. The earlier output replaced `0x0027D058`
with a four-byte-pop unresolved stub. Its verified XPP body ends in `ret 8`.
The initializer table also names the absent callback `0x0027DC96`, whose
verified body ends in `ret 4`. Both now use explicit generation seeds:
13,750/13,750 translated, zero failures, 65 unresolved stubs and the same 110
no-op instructions. The native six-seed ELF passes `black_ac97` and has SHA-256
`5354b2e2cb1e0b36bd6bc765032756c8a9bb50125645f47cc89bee3b65245dd3`.
The generator's tail-jump pass requires pre-decoded targets; off-sweep decoding
is a plausible reason for the missed entry, not a confirmed retail cause.
Explicit seeds avoid changing discovery heuristics without evidence.

A bounded retail probe of that six-seed ELF reaches both guest state gates,
the complete initializer chain and callback, and OHCI becomes operational
in 184 ms. Vector 1 connects and its ISR claims controller interrupts.
At 12 and 32 seconds HC0 has 35 MMIO reads and 74 writes; the pad has address 1
and configuration 1. No input report occurs and the script remains
uninitialized. The run reaches unresolved callback `0x0027EDFC`; inspect its
real body/registration before further generation. A control TD reports
condition code 9, but the subsequent configuration means that diagnostic
alone does not prove a fatal enumeration error. Guest states have moved to
28, and the obscuring panel remains. The sampled Vulkan flip counts are
199 and 359. Log SHA-256:
`ac45b781efb20559c019e68021cc89054e43534db201aa5f4f52ea67c9e80c5a`.
Both speaker states are unchanged and the owned process group is empty.

Separately, the kernel bridge's 64-byte look-behind scan had treated five
high-bit XPP instruction words as kernel ordinals, outside the declared IAT.
Runtime `73f2c83` validates remapped ordinals against real exports before
patching: 1-366 and the MmDbg exports 374-378. Its production-path regression
covers valid imports, null slots, BLACK's five code words and remapping in
both directions. The local focused test passes with a test-only macOS
CPU-affinity shim. Native Release `kernel_bridge` and host `black_ac97` each
pass 1/1; the rebuilt ELF SHA-256 is
`5af57af39dbdd149608eb7a37810c06a41fe662cdaf6e10dd4c899bc8fd8a8ae`.
This code-corruption fix is not established as the cause of the USB startup failure, which the
seed-only run resolves without it.

The reached `0x0027EDFC` callback is an XPP function ending in `ret 4`.
The same active registration rows also contain missing executable targets
`0x0027E7DD` and `0x00282EF5`, both established boundaries ending in `ret 4`.
Those two have table evidence, not observed execution in the six-seed run.
All three now use normal seeds: nine total, 13,753 translations, zero failures,
65 static unresolved stubs, and 110 unchanged no-op instructions. The native
build passes `black_ac97`, preserves adjacent dispatch entries, and resolves
all dynamic dependencies; ELF SHA-256:
`bac7e02b7d3809a1c1b3a8cda9bafd211d4d5ebcf0d5e017017db71c4e23005c`.

The nine-seed retail run reaches `0x0027EDFC`, polls pad 1, and records a
completed 20-byte USB report `00 14 10 00 ...` containing Start. The eight-step
script initializes, but report dispatch then repeatedly reaches unresolved
`0x0027E397`. Its real descriptor at `0x0027CF84+0x24` is invoked by
`0x0027E251`; the body copies/validates report state through its ECX instance
and returns without stack arguments. This is now the tenth normal seed:
13,754 translations, zero failures, 65 static stubs and unchanged no-op count.
The native build passes `black_ac97`; ELF SHA-256:
`a556f33b24400233524da5a7353f41bab6cc014d8e3a311a8e79397f8ef846d5`.
The sibling descriptor remains unseeded outside the observed gamepad path.

That nine-seed run's late Python breakpoint did not honor its condition or
auto-delete when its `stop()` returned false. It first captured a video quad,
then repeatedly stopped after 12 seconds. Its first report and pre-12-second
sample remain useful, but no later timing/performance or font-strip claim is
accepted. The corrected harness uses a standard conditional `tbreak` with a
command list, and only arms a late strip capture if the guest remains in
state 28. One-shot diagnostics also cover the 65 actual static-stub symbols.

The corrected ten-seed probe reaches the report-copy callback and records
its completed Start report, with no unresolved indirect call diagnostics and
no hits on any of the 65 one-shot static-stub breakpoints in 45 seconds.
The eight scripted steps initialize and OHCI polling continues. Both sampled
states remain 28, which source tracing identifies as successful startup
completion in these two machines, not a stalled modal state. The next input
boundary is the game's consumer `0x000C5A80`, including its connected flag,
24 current-down bytes and normalized controls. Menu action consumption is
not yet accepted. Log SHA-256:
`63076a3ec25813d59532efcfddd9cda81f4a8f339a2dcc082a20c6bb35f1bcff`.

That run captures exactly one matching 133-vertex strip at flip 194. Its
position, UV, color and index bytes match the early flip-0 batch: every
position is `(193.39998,209.64999)`, making all triangles zero-area. The
scanner/executor forwards those INLINE_ARRAY words unchanged. The title
emits the repeated values; this does not yet identify the batch as font UI or
explain the emitting guest state. No speculative shader fix is justified.

A separate runtime-guard probe reads all five original XPP words unchanged
and resolves exactly 115/115 declared kernel imports, with zero synthetic
unknown stubs. Its raw-batch capture is an early 133-vertex strip at flip 0:
all position/UV/color records are identical, so its triangles are degenerate.
Its pixel-combiner key passes opaque diffuse color through. This proves
neither a late-font geometry cause nor a pixel-shader defect. A later draw
must be sampled before assigning the unreadable panel's cause.

The earlier combined probe's supported `RECOMP_FRAME_TRACE=<flag-file>` captures explicit
black-quad and gray-outline guest batches matching the rectangle. PVIDEO is
disabled in both sampled states. Vulkan consumes raw method-shadow blend
state; stale legacy `s_gpu.rs.blend_*` diagnostics do not prove a Vulkan blend
bug. Later font-like batches need their actual vertex/program state inspected
before assigning a rendering cause. Keep the guest panel intact while its
state and unreadable text are diagnosed.

An earlier probe retriggered a source breakpoint 492 times and another
aborted in a debugger wrapper. Those runs do not establish a DSP or GPU
failure. The valid probe uses a one-shot source breakpoint, two timed
snapshots, read-only operand/ring capture and a hard process bound. The
original scripts and compact evidence live in ignored `reports/`.

`stmxcsr`, `ldmxcsr` and `wbinvd` were reached as no-op instructions. A bounded
source audit found the sole MXCSR pair enables FTZ and its temporary stack
values do not escape; no causal link to the current wait is established.
Denormal behavior and ARM memory-order fidelity remain separate risks.

Diagnostics use `RECOMP_VK_HEADLESS=1`, `RECOMP_GL_DUMP=prefix,interval`
(the Vulkan path retains this legacy name), and an isolated `--save-dir`.
For initial-image probes, interval 1 plus a supervisor capture limit avoids
missing the first 299 flips. Suppress host audio with `RECOMP_AUDIO=0` and
`SDL_AUDIODRIVER=dummy`; keep APU emulation initialized. Use the canonical
shared-device booking, clean up the owned process group and verify both
speaker sinks retain their prior mute and volume state before release.

## Player-one wiring and current playback gate

The manager stores four 32-byte raw slots at `*(u32*)0x2D45E8`; typed input
components advance in lockstep, so component i binds only slot i. The native
runtime's former two-port/root-port-0 default registered the pad as slot 2.
The original runtime documents root-port order 3,4,1,2 -> XInput slots 0,1,2,3.
A controlled existing-settings probe (`RECOMP_USB_NDP=4 RECOMP_USB_PORT=2`)
registers slot 0 and binds the primary component. Start reaches down[12]=1,
control[12]=1; A reaches raw byte 255, down[16]=1, control[16]=1. This is
real guest input decoding, not a forced controller-state write. Log SHA-256:
`9d0a7c739f01eda0bd21ef585f859fce01836054511088fa6615d18c687f794e`.

`frame/main.c` now defaults to that wiring and preserves explicit environment
overrides. The host-only native rebuild and `black_ac97` pass, with clean
runtime dependencies; ELF SHA-256:
`75d5d864e7e12ef2876b29937ebbc8b5f857757be5d4206dc9cfa6904225b2e4`.
A 90-second run clears USB overrides and confirms player-one connectivity
while the front end advances `BootSequence` -> `PressStart` ->
`BlackIntroSequence`. Samples read only the owned child's mapped game memory;
no debugger stops perturb this run. It is not first-mission acceptance.
The opaque panel remains. Movie phases measure 3.2-3.8 presented fps with
vblank around 60 Hz, so CPU profiling precedes an optimization choice.

The original PC menu overlay leaves guest front-end logic running; its extra
pages, host font renderer and input are not a source-proven cure for this
panel. The two Windows XMV branch fixes are already equivalent to the native
lifter's correct TEST/CMP zero predicates, verified against retail bytes.
The PC's SSE2 IDCT fast path is not part of this ARM host.

## Measured movie hotspot and verified NEON conversion

A valid 20.030-second `perf` recording sampled the owned game's main thread
during `BlackIntroSequence`, with 3,467 samples and zero lost samples. The
recording was finalized before stopping the game. Relative main-thread
cycles by PMU put converter `0x002401D2` at 64.47-70.66%, ahead of IDCT
`0x002420C8` at 12.43-18.04%. Do not combine heterogeneous PMU percentages.
Baseline ELF SHA-256 is `75d5d864e7e12ef2876b29937ebbc8b5f857757be5d4206dc9cfa6904225b2e4`.
Compact reports are in ignored `reports/opening-profile/`; the finalized raw
recording was deleted after retaining its hash, header and symbol reports.

`frame/xmv_convert.c` adds an ARM NEON implementation of that converter.
The default `verify` mode compares the first 3,000 eligible calls'
register state and written guest bytes against the generated implementation;
a mismatch retains the generated result and disables the fast path. Explicit
`neon` selects the candidate directly, while `generated` forces the reference.
Contention, incompatible rounding and unsupported argument layouts retain the
generated path. The generator audits the sole manual wrapper, records its
source hash, and keeps `sub_002401D2_gen` as the private reference body.

Release and sanitizer differential tests compare the production wrapper with
the actual generated body, including random inputs, SIMD edge cases, aliased
and tiled memory, register/stack results and injected mismatch recovery. The
native Frame build passes `black_ac97`, `black_xmv_convert`, and
`black_xmv_manual_wrapper_scan` (3/3), with resolved runtime dependencies.
The opt-in candidate ELF SHA-256 is `4d5ea09e4aa1d72a997c3400b0fbdf1123f08ecc2a1018d5c8337b9144848658`.
A full 90-second retail run in explicit `verify` mode matched 3,000/3,000
eligible calls with zero mismatches; player one stayed connected. It reached
`IntroCredits`, a different clip sequence from the profiled `BlackIntroSequence`,
so its higher host flip rate is not an equivalent movie FPS measurement.

`black_xmv_convert_test --benchmark` measures the production wrapper on a fixed
isolated fixture, resetting incoming registers and output for each call and
checking correctness outside timing. On Frame, five trials of 32,119 calls
measured median batch-averaged costs of 32,650 ns generated versus 2,346 ns
NEON (13.917x). This is converter-only evidence, not gameplay performance.
Compact native/retail/benchmark reports are under ignored `reports/xmv-neon-*`.
The default-enabled build passes the same three native tests and a separate
90-second retail run with `RECOMP_BLACK_XMV_CONVERT` unset. It again verifies
3,000/3,000 eligible calls with zero mismatches; no guest/indirect-call fault
diagnostics were found. Default ELF SHA-256:
`eaf0caf02f911d12a45192ab5daa5a1876d27dd505a6955fc2ccaea90974fcf8`,
Build ID `c7e7ea105402d50be92fdca70d73d2cf1fee7c27`. Evidence is in ignored
`reports/xmv-default-native/` and `reports/xmv-default-retail/`.
Final staged review removed one extra trailing blank line. A lightweight
scanner re-audit records that metadata-only refresh; normalized source bytes
and all 16 generated C files are identical. The final rebuild passes 3/3 tests
and dependency resolution, ELF SHA-256
`dbb6e7d96de224f477670368fe282e37b43b9440517a12a1a1d384bc8a2da332`.
The preceding retail run remains the functional evidence; it was not repeated
for the whitespace-only change. See ignored `reports/xmv-final-native/`.

## Guest UI coordinate trace

Hardware watchpoints link the collapsed 133-vertex strip to guest geometry
production, before Vulkan. `0x000D6850` adds a nonzero offset to repeated
input points `(0,4)` from `0x00564B30`; these produce the observed identical
`(193.39998,209.64999)` output positions. A same-run hardware write watchpoint
stops in `0x000D7760` while copying those working coordinates, followed by
the collapsed Vulkan draw. Raw AArch64 registers confirm the source operand
at `0x00564B3C`; optimized caller locals are not reliable operand evidence.
This establishes the origin of that collapsed batch, not the cause of all
missing text. It does not establish a font metric or shader correction. Probe
scripts and compact logs are in ignored `reports/ui-point-registers/`, log
SHA-256 `e816083ad76300304bf4e05863f66aaa001d97f9d2b5905334c4b44090948816`.

A direct raw-register lookup capture finds text `1234567890...` with a null
font field in its argument object and a null selected glyph record. That
object also persists after the external font reads; the early capture alone
does not establish the persistent panel's cause. The guest reads both Big.bin
and Small.bin successfully. Windows' host menu fonts do not populate this
guest field, and a bounded source comparison found no missing font hook.
Raw lookup log SHA-256:
`7363360e56d779b91b293b762af04665a153e3fba2b6de4a22ff159194ab6736`.

At flip 1,000 a later lookup has valid Small.bin data at `0x81092000` and
selects a nonzero copyright glyph record. A separate Vulkan batch at flip
2,210 has 254 vertices, 158 distinct XY positions, finite UVs and opaque gray
vertex color; 82 strip triangles have nonzero area. Its actual vertex program
and register-combiner fragment shader support screen-space textured font
drawing, with source-alpha blending. The early collapsed batch is therefore
insufficient to diagnose the persistent blank panel. Capture log SHA-256:
`27daa523bd41dc34fa7d7b0cfeda0355c760131b365006af6587286db72e63cd`,
compact inputs in ignored `reports/valid-font-batch/`.

A subsequent capture establishes the actual bound Small.bin DXT3 atlas:
128x256, 32,768 bytes, byte-identical to the retail font texture (SHA-256
`8f155d028c1bd9ccd31d32d0122113b1b894a090637032a0804031159060fa63`).
The completed presented frame at flip 3,000 shows the copyright correctly.
The central panel is separate guest quad/line rendering, with the video
overlay disabled. General font rendering and presentation therefore work;
these checks do not establish the remaining panel's cause. Compact evidence
is in ignored `reports/font-present/` and `reports/panel-text-inventory2/`.

## Natural movie completion and mission entry

A 190-second read-only front-end probe completes `C_N_US.xmv` (133.184 seconds)
and `02_N.xmv` (33.28 seconds), reaching ready `blacktitlemenu2` by 185 seconds.
A separate 270-second run sends A at 195/200/205/210 seconds. Its sampled
pages advance from the main menu to `Difficulty` at 200 seconds and
`FMVPlayer` at 205 seconds, opening `03_N.xmv` (142.245 seconds). The run ends
during that cinematic. Movement/fire bytes arriving during it do not prove
interactive gameplay. A mission acceptance run needs to cover that full
clip, loading and actual movement/combat afterward. Evidence is in ignored
`reports/mission-menu-smoke/`; isolated probe saves were removed.

The post-NEON 190-second run also provides a valid 19.868-second CPU profile
during `IntroCredits`, with 3,141 samples and zero lost samples. Its main-TID
report retains the original per-event denominator: it is not normalized to
main-thread samples and cannot be compared as a main-thread percentage with
the earlier converter profile. The clip and executable differ as well. No
further optimization decision follows from those percentages. Finalized raw
data was removed after preserving hashes and compact reports under ignored
`reports/post-neon-profile/`.

## x87 compare flags and hidden UI objects

The generated display traversal at `0x00102840` tests visibility bit 20 via
`FILD; FLDZ; FXCH; FUCOMPI; FSTP; LAHF; TEST AH,0x44; JNP`. The native lifter
previously left LAHF as a comment because its x87 condition map lacked the
architecturally cleared sign flag. Stale AH then made the hidden-object path
continue drawing. This is a concrete translation defect; it does not by
itself prove that every observed panel comes from a hidden object. The
sampled template text object's own visibility bit is set, and ancestor
visibility still matters.

Native runtime `673e000` supplies the cleared sign flag for the six x87
compare-to-EFLAGS spellings, allowing the existing LAHF builder to emit the
correct AH value. SAHF and production SSE behavior are unchanged. A compiled
regression uses the actual translated visibility sequence, including stale
AH and hidden/visible flags; a second check covers less/equal/greater/unordered
outcomes and all six spellings. Nearby FPU, FCMOV and SSE checks pass. Claude's
bounded source review found no concrete correctness issue in this change.
The original Windows toolkit independently has an explicit equivalent x87
LAHF fix, with a BLACK movie-clock reproduction at `0x000C4626` documented in
its source.

Full regeneration on Frame translates 13,754/13,754 functions with zero
failures, retaining 65 static stubs and 110 no-op instructions. Four generated
chunks change, adding 15 emitted LAHF operations. The actual `0x00102840`
visibility gate now writes AH. The native build and all three CTests pass,
with dynamic dependencies resolved. ELF SHA-256:
`d1719a1b2360bb5d4a3bb7873c26eb2d8ca8b8f00ef3effd31b40d36d8978cd3`,
Build ID `daa8f475febb7c1dc9df93e3f23205d12e47e9b0`.

A 45-second headless run sends no scripted buttons, reaches `PressStart`
and then the attract cinematic, and verifies 3,000/3,000 XMV calls with zero
mismatches. Completed frame 3,600 visibly shows BLACK, PRESS START and the
copyright without the formerly empty center panel; logo and movie captures
also render without it. This establishes a title/UI improvement, not mission
gameplay. The process group is empty after bounded shutdown. The harness's
raw `audio_unchanged=false` is retained: its text comparator accidentally
included the transient `wpctl` client PID. Independent direct checks confirm
unchanged speaker and EQ volumes (61%/90%) and both mute states false; the
probe never changed either output. Compact evidence is in ignored
`reports/x87-native-integration/`.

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
