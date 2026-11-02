"""Check every 60 Hz correction against the actual private lifted functions."""
from pathlib import Path
import runpy
import sys

api = runpy.run_path(str(Path(__file__).resolve().parents[1] / "sim_patch.py"))
patch = api["patch_timing_function"]
generated = Path(sys.argv[1])
functions = api["TIMING_FUNCTIONS"]
found = set()
for path in generated.glob("recomp_*.c"):
    source = path.read_text()
    for name in functions:
        signature = f"void sub_{name}(void)\n{{"
        if signature not in source:
            continue
        assert name not in found
        found.add(name)
        patched = patch(source, name)
        assert patch(patched, name) == patched
        begin = patched.index(signature)
        body = patched[begin:patched.index("\n/**", begin)]
        if name == "00178350":
            assert body.count("    black_timing_init();") == 1
            assert body.index("black_timing_init();") < body.index("SET_LO8(eax, MEM8(0x2F4360))")
        elif name == "0016EA90":
            assert body.count("* black_osc_factor()") == 1
            assert "MEMF(0x295CA8)" not in body
        elif name == "001BD3F0":
            assert body.count("* black_ctl_k(MEMF(esi + 0xCC))") == 2
            assert "* MEMF(esi + 0xCC)" not in body
        elif name == "00077910":
            for offset in ("0x20", "0x24"):
                assert body.count(f"- black_physics_drag(MEMF(eax + {offset}))") == 1
                assert f"- MEMF(eax + {offset})" not in body
        elif name == "000DF4B0":
            assert body.count("uint32_t _black_manager = MEM32(esp + 4);") == 1
            assert body.count("black_physics_world(_black_manager);") == 1
            assert "black_physics_world(_black_manager);\n    esp += 8;" in body
            # The correction runs after the original final overrides/epilogue.
            assert body.index("black_physics_world(_black_manager);") > body.index("loc_000E0326:")
        assert patched.count("MEMF(0x295FC0)") == source.count("MEMF(0x295FC0)")
assert found == set(functions), found
print("actual generated timing sites: init, oscillator, both controls, both drag terms, post-world correction and idempotence passed")
