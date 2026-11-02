"""Exercise generated unresolved stubs against BLACK's native logger."""

import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from types import SimpleNamespace


_REPO = Path(__file__).resolve().parents[2]
_RUNTIME = Path(os.environ.get(
    "BLACK_FRAME_RUNTIME_DIR", str(_REPO / "third_party" / "frame-runtime")))
sys.path.insert(0, str(_RUNTIME))

from tools.recomp.translator import BatchTranslator  # noqa: E402


_TARGET = 0x00124F2C
_NAME = f"sub_{_TARGET:08X}"
_NATIVE_HOOKS = _REPO / "frame" / "native_hooks.c"
_RUNTIME_INCLUDE = _RUNTIME / "include"
_HARNESS = r"""
#include <stdint.h>
#include <stdio.h>
#include "recomp_funcs.h"

RECOMP_TLS RecompRegs _rr[1];
ptrdiff_t g_xbox_mem_offset;
void sub_002401D2(void) { }
void sub_000C4570(void) { }
void *xbox_GetMemoryBase(void) { return NULL; }
size_t xbox_GetMappedSize(void) { return 0; }
void *xbox_GetPhysicalMemoryBase(void) { return NULL; }

int main(void)
{
    uint32_t guest_stack[5] = {
        0xDEADBEEFu, 0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u
    };
    g_xbox_mem_offset = (ptrdiff_t)(uintptr_t)guest_stack - 0x101000;

    for (unsigned i = 0; i < 10; ++i) {
        g_esp = 0x101000u;
        sub_00124F2C();
        if (g_esp != 0x10100Cu) {
            fprintf(stderr, "stub changed stack cleanup: esp=0x%08X\n", g_esp);
            return 1;
        }
    }
    puts("OK");
    return 0;
}
"""


def _emit_stub(output_dir):
    lifter = SimpleNamespace(
        referenced_calls={_TARGET: _NAME},
        unimplemented={},
    )
    translator = SimpleNamespace(
        owned_function_starts=set(),
        lifter=lifter,
        _stub_ret_bytes=lambda addr: 8 if addr == _TARGET else 0,
    )
    batch = object.__new__(BatchTranslator)
    batch.translator = translator
    stats = batch.translate_batch_split([], output_dir=str(output_dir))
    assert stats["unresolved_stubs"] == 1, stats
    return output_dir / "recomp_stubs_unresolved.c"


class UnresolvedStubTraceTest(unittest.TestCase):
    def test_production_stub_with_native_logger_enabled_and_disabled(self):
        compiler = shutil.which("clang") or shutil.which("gcc")
        self.assertIsNotNone(compiler, "requires clang or gcc")

        with tempfile.TemporaryDirectory(prefix="black-unresolved-stub-") as raw:
            tmp = Path(raw)
            stub = _emit_stub(tmp)
            generated = stub.read_text(encoding="utf-8")
            self.assertIn(
                "RECOMP_UNRESOLVED_STUB_HIT(0x00124F2Cu);", generated)
            self.assertLess(
                generated.index("RECOMP_UNRESOLVED_STUB_HIT"),
                generated.index("g_esp += 12"))

            harness = tmp / "harness.c"
            harness.write_text(_HARNESS, encoding="utf-8")
            for trace_enabled in (False, True):
                exe = tmp / ("trace-on" if trace_enabled else "trace-off")
                command = [
                    compiler, "-std=c11", "-I", str(tmp),
                    "-I", str(_RUNTIME_INCLUDE),
                ]
                if trace_enabled:
                    command.append("-DRECOMP_TRACE_UNRESOLVED_STUBS")
                command += [str(harness), str(_NATIVE_HOOKS), str(stub),
                            "-o", str(exe), "-lm"]
                built = subprocess.run(command, capture_output=True, text=True)
                self.assertEqual(built.returncode, 0, built.stderr[-4000:])
                ran = subprocess.run([str(exe)], capture_output=True, text=True)
                self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
                self.assertEqual(ran.stdout.strip(), "OK")
                lines = [
                    line for line in ran.stderr.splitlines()
                    if line.startswith("[UNRESOLVED_STUB]")
                ]
                if trace_enabled:
                    self.assertEqual(len(lines), 2, ran.stderr)
                    self.assertIn(
                        "target=0x00124F2C hits=1 caller_ret=0xDEADBEEF", lines[0])
                    self.assertIn(
                        "esp=00101000 args=11111111,22222222,33333333,44444444",
                        lines[0])
                    self.assertIn("hits=10", lines[1])
                else:
                    self.assertEqual(lines, [], ran.stderr)


if __name__ == "__main__":
    unittest.main()
