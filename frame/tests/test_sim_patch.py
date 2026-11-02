"""Execute the actual private lifted main loop with call-boundary counters.

This checks the new branch/loop's register and stack contract; gameplay and
rendering inside the callees remain the separate device acceptance test.
"""
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

FRAME = Path(__file__).resolve().parents[1]
patch = runpy.run_path(str(FRAME / "sim_patch.py"))["patch_world_clock"]
generated = Path(sys.argv[1]).resolve()
runtime = (Path(sys.argv[2]).resolve() if len(sys.argv) > 2 else
           FRAME.parent / "third_party/frame-runtime")
source = next(p.read_text() for p in generated.glob("recomp_*.c")
              if "void sub_0020F6A0(void)\n{" in p.read_text())
patched = patch(source)
assert patch(patched) == patched
hand_patch = runpy.run_path(str(FRAME / "hand_patch.py"))["patch_function"]
patched = hand_patch(patched, "0020F6A0")
assert hand_patch(patched, "0020F6A0") == patched
assert patched.index("black_hand_frame_begin(eax);") < patched.index("int _black_steps = black_sim_steps(eax);")
a = patched.index("void sub_0020F6A0(void)\n{")
body = patched[a:patched.index("\n/**", a)]
prefix = r'''
#define RECOMP_GENERATED_CODE
#include "recomp_funcs.h"
#include "nv2a_vk_hand.h"
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
RECOMP_TLS RecompRegs _rr[1];
ptrdiff_t g_xbox_mem_offset;
void *xbox_GetMemoryBase(void) { return (void *)(uintptr_t)g_xbox_mem_offset; }
size_t xbox_GetMappedSize(void) { return 0x800000; }
void *xbox_GetPhysicalMemoryBase(void) { return NULL; }
/* Link the real title hook in OFF mode; it must not touch the XR bridge. */
int nv2a_vk_hand_epoch_begin(Nv2aHandSample *sample) { (void)sample; abort(); }
void nv2a_vk_hand_epoch_tag(uint32_t address) { (void)address; abort(); }
void nv2a_vk_hand_epoch_tag_ray(uint32_t address,const Nv2aHandRay *ray) { (void)address;(void)ray;abort(); }
int nv2a_vk_hand_epoch_prepare_ray(const Nv2aHandRay *ray) { (void)ray;abort(); }
static int steps, transition;
static unsigned updates, renders, inputs, timers;
int black_sim_steps(uint32_t main_va) { assert(main_va == 0x100000); return steps; }
static void boundary(uint32_t target) {
    unsigned pop = 4;
    if (target == 0x207A70) { inputs++; pop += 4; }
    if (target == 0x124330 || target == 0x1F9130 || target == 0x20D400) pop += 4;
    if (target == 0xBE3F0) timers++;
    if (target == 0x1F1080) {
        updates++;
        if (transition == 1) MEM32(0x100000 + 0x21084) = 1;
        if (transition == 2) MEM32(0x100000 + 0x21070) = 0x140000;
    }
    if (target == 0xA00008) renders++;
    g_esp += pop;
}
#undef RECOMP_ABI_CALL
#define RECOMP_ABI_CALL(va, fn) boundary(va)
#undef RECOMP_ICALL_SAFE_AT
#define RECOMP_ICALL_SAFE_AT(va, saved, site) boundary(va)
#undef RECOMP_ITAIL
#define RECOMP_ITAIL(va) abort()
#undef RECOMP_PREEMPT
#define RECOMP_PREEMPT() ((void)0)
void sub_00209EE0(void) { abort(); }
'''
suffix = r'''
static void run(int count, int change, unsigned expected) {
    memset((void *)(uintptr_t)g_xbox_mem_offset, 0, 0x800000);
    memset(_rr, 0, sizeof(_rr));
    steps = count; transition = change; updates = renders = inputs = timers = 0;
    MEM32(0x20F8EC) = 0x20F7E4;
    MEM32(0x100000 + 0x21070) = 0x130000;
    MEM32(0x130000) = MEM32(0x140000) = 0x150000;
    MEM32(0x150004) = 0xA00004;
    MEM32(0x150008) = 0xA00008;
    MEM32(0x2D12B8) = 0x160000; MEM32(0x160000) = 0x170000;
    MEM32(0x170008) = 0xA10008;
    MEM32(0x2D4628) = 0x180000; MEM32(0x180000) = 0x190000;
    MEM32(0x190004) = 0xA20004;
    MEM32(0x2D45D4) = 0x1A0000;
    MEM32(0x2D67F4) = 0x1B0000;
    g_esp = 0x700000; g_eax = 0x100000;
    g_esi = 0x12345678; g_edi = 0x23456789; g_seh_ebp = 0x34567890;
    sub_0020F6A0();
    assert(updates == expected && inputs == expected && timers == expected * 2);
    assert(MEM32(0x2F4368) == expected);
    assert(renders == 1); /* zero/catch-up ticks still draw exactly once */
    assert(g_esp == 0x700004 && g_esi == 0x12345678 && g_edi == 0x23456789);
}
int main(void) {
    setenv("RECOMP_BLACK_HAND_AIM", "0", 1);
    void *memory = calloc(1, 0x800000); assert(memory);
    g_xbox_mem_offset = (ptrdiff_t)(uintptr_t)memory;
    run(-1, 0, 1); run(0, 0, 0); run(1, 0, 1); run(3, 0, 3); run(6, 0, 6);
    run(3, 1, 1); run(3, 2, 1);
    free(memory);
    puts("actual lifted world loop: fallback/zero/one/catch-up/transition render and stack checks passed");
}
'''
with tempfile.TemporaryDirectory(prefix="black-sim-patch-") as directory:
    c = Path(directory) / "test.c"
    exe = Path(directory) / "test"
    c.write_text(prefix + body + suffix)
    subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-w",
                    "-I" + str(generated),
                    "-I" + str(runtime / "include"),
                    "-I" + str(runtime / "src/nv2a_vk"),
                    str(c), str(FRAME / "hand_aim.c"), "-o", str(exe), "-lm"], check=True)
    subprocess.run([str(exe)], check=True)
