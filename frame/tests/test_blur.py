"""Run production blur hooks and the actual lifted action-blur no-draw branch."""
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

frame = Path(__file__).resolve().parents[1]
generated = Path(sys.argv[1]).resolve()
runtime = Path(sys.argv[2]).resolve()
patch = runpy.run_path(str(frame / "sim_patch.py"))["patch_blur_function"]
source = next(p.read_text() for p in generated.glob("recomp_*.c")
              if "void sub_001772E0(void)\n{" in p.read_text())
for name in ("00168A30", "001772E0"):
    patched = patch(source, name)
    assert patch(patched, name) == patched
    start = patched.index(f"void sub_{name}(void)\n{{")
    body = patched[start:patched.index("\n/**", start)]
    if name == "00168A30":
        assert body.count("black_motion_blur_finish(_black_effect);\n    esp += 4;") == 2
        assert body.count("uint32_t _black_effect = esi;") == 1
    else:
        assert body.count("eax = black_action_blur_mode(MEM32(eax + 0x34));") == 1
        action_body = body

prefix = r'''
#define _POSIX_C_SOURCE 200809L
#define RECOMP_GENERATED_CODE
#include "recomp_funcs.h"
#include "black_blur.h"
#undef NDEBUG
#include <assert.h>
#include <fenv.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
RECOMP_TLS RecompRegs _rr[1];
ptrdiff_t g_xbox_mem_offset;
static unsigned char *memory;
void *xbox_GetMemoryBase(void) { return memory; }
size_t xbox_GetMappedSize(void) { return 0x800000; }
void *xbox_GetPhysicalMemoryBase(void) { return NULL; }
void sub_002401D2(void) {}
void sub_000C4570(void) {}
#undef RECOMP_PREEMPT
#define RECOMP_PREEMPT() ((void)0)
#undef RECOMP_ABI_CALL
#define RECOMP_ABI_CALL(va, fn) abort() /* no graphics call is allowed in off mode */
#undef RECOMP_ICALL_SAFE_AT
#define RECOMP_ICALL_SAFE_AT(va, saved, site) abort()
'''
suffix = r'''
int main(int argc, char **argv) {
    assert(argc == 2);
    int off = !strcmp(argv[1], "vr-default") || !strcmp(argv[1], "off");
    setenv("RECOMP_XR", !strcmp(argv[1], "flat-default") ? "0" : "1", 1);
    unsetenv("RECOMP_BLACK_MOTION_BLUR"); unsetenv("RECOMP_BLACK_ACTION_BLUR");
    if (!strcmp(argv[1], "original") || !strcmp(argv[1], "off")) {
        const char *value = off ? "0" : "1";
        setenv("RECOMP_BLACK_MOTION_BLUR", value, 1);
        setenv("RECOMP_BLACK_ACTION_BLUR", value, 1);
    }
    memory = calloc(1, 0x800000); assert(memory);
    g_xbox_mem_offset = (ptrdiff_t)(uintptr_t)memory;
    uint32_t effect = 0x100000;
    memset(memory + effect, 0x5A, 0x40);
    MEMF(effect + 0x20) = 0.8f;
    unsigned char before[0x40]; memcpy(before, memory + effect, sizeof before);
    memset(_rr, 0x3A, sizeof _rr); RecompRegs registers = _rr[0];
    fesetround(FE_DOWNWARD); feraiseexcept(FE_DIVBYZERO);
    int flags = fetestexcept(FE_ALL_EXCEPT);
    black_motion_blur_finish(effect);
    for (unsigned mode = 0; mode < 5; ++mode)
        assert(black_action_blur_mode(mode) == (off ? 0 : mode));
    assert(fegetround() == FE_DOWNWARD && fetestexcept(FE_ALL_EXCEPT) == flags);
    assert(!memcmp(&registers, _rr, sizeof registers));
    fesetenv(FE_DFL_ENV);
    if (off) memset(before + 0x20, 0, 4);
    assert(!memcmp(before, memory + effect, sizeof before));
    black_motion_blur_finish(0); black_motion_blur_finish(0xFFFFFFF0u);
    for (unsigned mode = 0; mode < 5; ++mode) {
        if (!off && mode != 0 && mode != 4) continue;
        memset(_rr, 0, sizeof _rr);
        MEM32(effect + 0x34) = mode;
        g_esp = 0x700000; MEM32(g_esp + 4) = effect;
        g_esi = 0x12345678; g_edi = 0x23456789; g_ebx = 0x34567890;
        sub_001772E0();
        assert(g_esp == 0x700008 && g_esi == 0x12345678 && g_edi == 0x23456789 && g_ebx == 0x34567890);
        assert(MEM32(effect + 0x34) == mode); /* producer mode is never mutated */
        assert(MEM32(0x56F02C) == 0 && MEM32(0x56EF20) == 0); /* no graphics writes */
    }
    free(memory);
    printf("blur %s: history/state preserved, fenv/registers/bounds, actual action no-draw branch passed\n", argv[1]);
}
'''
with tempfile.TemporaryDirectory(prefix="black-blur-test-") as directory:
    c = Path(directory) / "test.c"
    exe = Path(directory) / "test"
    c.write_text(prefix + action_body + suffix)
    subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-w",
        "-I" + str(frame), "-I" + str(generated), "-I" + str(runtime / "include"),
        str(c), str(frame / "native_hooks.c"), "-o", str(exe), "-lm"], check=True)
    for mode in ("vr-default", "original", "off", "flat-default"):
        subprocess.run([str(exe), mode], check=True)
