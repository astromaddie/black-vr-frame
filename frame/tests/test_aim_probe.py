"""Run the real probe against read-only guest fixtures and check lifted anchors."""
from pathlib import Path
import os
import runpy
import subprocess
import sys
import tempfile

frame = Path(__file__).resolve().parents[1]
generated, runtime = map(lambda x: Path(x).resolve(), sys.argv[1:3])
patch = runpy.run_path(str(frame / "aim_patch.py"))["patch_shot"]
source = next(p.read_text() for p in generated.glob("recomp_*.c")
              if "void sub_001DBD50(void)\n{" in p.read_text())
patched = patch(source)
assert patch(patched) == patched
assert patched.count("black_aim_probe(ebx, esp, 0, 0);") == 1
assert patched.count("black_aim_probe(ebx, esp, 1, eax);") == 1
start = source.index("void sub_001DAFF0(void)\n{")
callee = source[start:source.index("\n/**", start)]
assert callee.count("/* ret 20 */") == 2  # both returns pop the five trace arguments
# Reject a changed actual stack contract rather than silently patching nearby code.
if "/* BLACK_AIM_RAY_PROBE */" not in source:
    try:
        patch(source.replace("loc_001DC00D: ;\n    xmm0 = XMM_SCALAR(MEMF(esp + 0x1C));",
                             "loc_001DC00D: ;\n    xmm0 = XMM_SCALAR(MEMF(esp + 0x2C));"))
    except ValueError:
        pass
    else:
        raise AssertionError("changed firing boundary accepted")
draw_patch = runpy.run_path(str(frame / "aim_patch.py"))["patch_draw"]
hand_patch = runpy.run_path(str(frame / "hand_patch.py"))["patch_function"]
for name in ("0015A8F0", "001D25D0", "00172EB0", "0016F610"):
    draw_source = next(p.read_text() for p in generated.glob("recomp_*.c")
                       if f"void sub_{name}(void)\n{{" in p.read_text())
    result = draw_patch(draw_source, name)
    assert draw_patch(result, name) == result
    if name == "00172EB0":
        result = hand_patch(result, name)
        assert hand_patch(result, name) == result
        start = result.index("void sub_00172EB0(void)\n{")
        body = result[start:result.index("\n/**", start)]
        assert body.count("black_aim_probe_draw_begin(MEM32(esp + 20));") == 1
        assert body.count("black_hand_draw_begin(MEM32(esp+20));") == 1
        probe_restore = "black_aim_probe_draw_end(_black_probe_scope);"
        hand_restore = "black_hand_draw_end(_black_hand_scope);"
        assert body.count(probe_restore) == body.count(hand_restore) == 1
        assert body.count("esp += 24;") == body.count("/* ret 20 */") == 1
        assert (body.index(probe_restore) < body.index(hand_restore) <
                body.index("esp += 24;") < body.index("/* ret 20 */"))
state_patch = runpy.run_path(str(frame / "aim_patch.py"))["patch_state"]
for name in ("001D9010", "001EEFD0", "001DC910"):
    state_source = next(p.read_text() for p in generated.glob("recomp_*.c")
                        if f"void sub_{name}(void)\n{{" in p.read_text())
    result = state_patch(state_source, name)
    assert state_patch(result, name) == result
    if name == "001DC910":
        assert "black_aim_probe_state(edi, 4);\n    PUSH32(esp, ebp);" in result
        assert "loc_001DCE56: ;\n    black_aim_probe_state(edi, 5);\n    POP32(esp, esi);" in result
    if name == "001EEFD0":
        assert result.index("black_aim_probe_state(ebp, 2);") < result.index("MEM16(eax + 0x18) = MEM16(eax + 0x18) - 1;")
        assert "loc_001EFC09: ;\n    black_aim_probe_state(ebp, 3);" in result
fixture = r'''
#define _POSIX_C_SOURCE 200809L
#include "recomp_types.h"
#include "nv2a_vk_hand.h"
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
int nv2a_vk_hand_sample(Nv2aHandSample *out) {
    memset(out, 0, sizeof *out); out->hand=1; out->aim_quat[3]=1;
    out->grip_quat[3]=1; out->sequence=42; out->units_per_metre=1;
    return 1;
}
extern void black_aim_probe(uint32_t,uint32_t,uint32_t,uint32_t);
extern void black_aim_probe_state(uint32_t,uint32_t);
extern void black_aim_probe_owner(uint32_t);
extern uint32_t black_aim_probe_draw_begin(uint32_t);
extern void black_aim_probe_draw_end(uint32_t);
extern void black_aim_probe_matrix(uint32_t);
int main(int argc, char **argv) {
    assert(argc==2); setenv("RECOMP_BLACK_AIM_TRACE", argv[1], 1);
    memory=calloc(1,0x800000); assert(memory);
    g_xbox_mem_offset=(ptrdiff_t)(uintptr_t)memory;
    MEM32(0x100004)=0x110000; MEM32(0x1100F0)=0x120030;
    MEM32(0x2D45D4)=0x120000;
    MEM32(0x2D67F4)=0x130000; MEM32(0x13D4A8)=0x140000;
    MEM32(0x140004)=0x150000;
    for (unsigned i=0;i<0x140;i+=4) MEMF(0x160000+i)=(float)i;
    unsigned char *before=malloc(0x800000); assert(before);
    memcpy(before,memory,0x800000);
    memset(_rr,0x5A,sizeof _rr); RecompRegs registers=_rr[0];
    fesetround(FE_DOWNWARD); feraiseexcept(FE_DIVBYZERO);
    int flags=fetestexcept(FE_ALL_EXCEPT);
    black_aim_probe_owner(0x120030);
    uint32_t previous=black_aim_probe_draw_begin(0x1202F8); assert(previous==0);
    black_aim_probe_matrix(0x170000);
    uint32_t nested=black_aim_probe_draw_begin(0); assert(nested==1);
    black_aim_probe_matrix(0x170000); /* excluded nested world draw */
    black_aim_probe_draw_end(nested);
    black_aim_probe_matrix(0x170000);
    black_aim_probe_draw_end(previous);
    black_aim_probe_matrix(0x170000); /* outside player scope */
    MEM32(0x1100F0)=0x120000; /* NPC burst cannot consume the player budget */
    for (unsigned i=0;i<60;++i) {
        black_aim_probe(0x100000,0x160000,0,0);
        black_aim_probe(0x100000,0x160000,1,1);
    }
    MEM32(0x1100F0)=0x120030;
    black_aim_probe(0x100000,0x160000,0,0);
    black_aim_probe(0x100000,0x160000,1,1);
    black_aim_probe(0x100000,0x160000,1,0);
    black_aim_probe_state(0x110000,4); black_aim_probe_state(0x110000,5);
    black_aim_probe_state(0x110000,1); black_aim_probe_state(0x110000,2); black_aim_probe_state(0x110000,3);
    black_aim_probe_state(0xFFFFFFF0u,1); black_aim_probe_state(0,1);
    black_aim_probe(0,0,0,0); black_aim_probe(0,0xFFFFFFF0u,0,0);
    assert(!memcmp(before,memory,0x800000));
    assert(!memcmp(&registers,_rr,sizeof registers));
    assert(fegetround()==FE_DOWNWARD && fetestexcept(FE_ALL_EXCEPT)==flags);
    free(before); free(memory);
}
'''
with tempfile.TemporaryDirectory(prefix="black-aim-probe-") as temporary:
    work = Path(temporary)
    (work / "test.c").write_text(fixture)
    executable = work / "test"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-I"+str(generated), "-I"+str(runtime/"include"),
                    "-I"+str(runtime/"src/nv2a_vk"), str(frame/"aim_probe.c"),
                    str(work/"test.c"), "-lm", "-o", str(executable)], check=True)
    for mode in ("0", "1"):
        result = subprocess.run([str(executable), mode], check=True, capture_output=True, text=True)
        if mode == "0":
            assert result.stderr == ""
        else:
            assert result.stderr.count("[BLACK aim-matrix]") == 2
            assert result.stderr.count("[BLACK aim-state]") == 5
            assert "query-state=00110000 query-tick=0 query-order=2" in result.stderr
            assert result.stderr.count("[BLACK aim-probe]") == 3
            assert "local=0" not in result.stderr
            assert "local=1" in result.stderr and "seq=42" in result.stderr
            assert "hit=1" in result.stderr and "hit=0" in result.stderr
print("aim probe: original firing/trace boundaries, off/on read-only RAM/register/fenv preservation passed")
