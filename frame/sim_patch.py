"""Apply BLACK's bounded world-update clock at verified lifted-code boundaries.

No guest body is distributed here. The exact retail XBE is checked by generate.py;
these anchors fail closed if a future lifter changes the register/stack contract.
"""
from pathlib import Path

MARKER = "/* BLACK_FIXED_WORLD_CLOCK */"


def patch_world_clock(source: str) -> str:
    if MARKER in source:
        return source
    start = source.index("void sub_0020F6A0(void)\n{")
    end = source.index("\n/**", start)
    body = source[start:end]

    def replace_once(old: str, new: str) -> None:
        nonlocal body
        if body.count(old) != 1:
            raise ValueError(f"BLACK world-clock anchor changed: {old!r}")
        body = body.replace(old, new, 1)

    # The original jump table at 0x20F8EC maps state 0 to 0x20F7E4.
    # The prefix saves the exact same callee registers once, even for catch-up.
    prefix_end = body.index("    PUSH32(esp, 0x0020F6BDu);")
    prefix_start = body.index("loc_0020F6A0: ;")
    old_prefix = body[prefix_start:prefix_end]
    required = ["    PUSH32(esp, ebp);\n", "    PUSH32(esp, esi);\n",
                "    PUSH32(esp, edi);\n", "    esi = eax;\n"]
    for anchor in required:
        if old_prefix.count(anchor) != 1:
            raise ValueError("BLACK world-clock prologue changed")
    tick_prefix = old_prefix.removeprefix("loc_0020F6A0: ;\n")
    for anchor in required:
        tick_prefix = tick_prefix.replace(anchor, "", 1)
    replace_once(old_prefix, """loc_0020F6A0: ;
    /* BLACK_FIXED_WORLD_CLOCK */
    extern int black_sim_steps(uint32_t main_va);
    int _black_steps = black_sim_steps(eax);
    uint32_t _black_object = MEM32(eax + 0x21070);
    PUSH32(esp, ebp);
    PUSH32(esp, esi);
    PUSH32(esp, edi);
    esi = eax;
    if (_black_steps == 0) goto loc_0020F842;
black_world_tick: ;
""" + tick_prefix)
    replace_once("loc_0020F842: ;\n", """loc_0020F842: ;
    /* Repeat only the update section; never repeat draw/present or the stack
     * prologue. A transition cancels the remaining catch-up work. */
    if (_black_steps > 0 && --_black_steps > 0 &&
        MEM32(esi + 0x21084) == 0 &&
        MEM32(esi + 0x21070) == _black_object)
        goto black_world_tick;
""")
    return source[:start] + body + source[end:]


def patch_directory(directory: Path) -> list[str]:
    changed = []
    found = 0
    timing_found = set()
    pending = []
    for path in directory.glob("recomp_*.c"):
        source = path.read_text()
        patched = source
        if "void sub_0020F6A0(void)\n{" in source:
            found += 1
            patched = patch_world_clock(patched)
        for name in TIMING_FUNCTIONS + BLUR_FUNCTIONS:
            if f"void sub_{name}(void)\n{{" in source:
                if name in timing_found:
                    raise ValueError(f"duplicate timing function {name}")
                timing_found.add(name)
                patcher = patch_timing_function if name in TIMING_FUNCTIONS else patch_blur_function
                patched = patcher(patched, name)
        if patched != source:
            pending.append((path, patched))
    if found != 1:
        raise ValueError(f"expected one BLACK main loop, found {found}")
    if timing_found != set(TIMING_FUNCTIONS + BLUR_FUNCTIONS):
        raise ValueError(f"missing BLACK postprocess functions: {set(TIMING_FUNCTIONS + BLUR_FUNCTIONS) - timing_found}")
    # Validate every correction before changing any cached private chunk.
    for path, patched in pending:
        path.write_text(patched)
        changed.append(path.name)
    return changed


TIMING_FUNCTIONS = ("00178350", "0016EA90", "001BD3F0", "00077910", "000DF4B0")
BLUR_FUNCTIONS = ("00168A30", "001772E0")


def patch_timing_function(source: str, name: str) -> str:
    start = source.index(f"void sub_{name}(void)\n{{")
    end = source.index("\n/**", start)
    body = source[start:end]
    marker = f"/* BLACK_60HZ_{name} */"
    if marker in body:
        return source

    def once(old: str, new: str) -> None:
        nonlocal body
        if body.count(old) != 1:
            raise ValueError(f"BLACK {name} timing anchor changed: {old!r}")
        body = body.replace(old, new, 1)

    declarations = ""
    if name == "00178350":
        declarations = "extern void black_timing_init(void);\n    black_timing_init();"
    elif name == "0016EA90":
        declarations = "extern float black_osc_factor(void);"
        once("MEMF(0x295CA8)", "black_osc_factor()")
    elif name == "001BD3F0":
        declarations = "extern float black_ctl_k(float);"
        for reg in ("xmm0", "xmm1"):
            old = f"{reg}.f[0] = {reg}.f[0] * MEMF(esi + 0xCC);"
            once(old, old.replace("MEMF(esi + 0xCC)", "black_ctl_k(MEMF(esi + 0xCC))"))
    elif name == "00077910":
        declarations = "extern float black_physics_drag(float);"
        for reg, offset in (("xmm1", "0x24"), ("xmm0", "0x20")):
            old = f"{reg}.f[0] = {reg}.f[0] - MEMF(eax + {offset});"
            once(old, old.replace(f"MEMF(eax + {offset})", f"black_physics_drag(MEMF(eax + {offset}))"))
    elif name == "000DF4B0":
        declarations = ("extern void black_physics_world(uint32_t);\n"
                        "    uint32_t _black_manager = MEM32(esp + 4);")
        once("    esp += 8;", "    black_physics_world(_black_manager);\n    esp += 8;")
    else:
        raise ValueError(f"unknown BLACK timing function: {name}")
    label = f"loc_{name}: ;\n"
    once(label, label + f"    {marker}\n    {declarations}\n")
    return source[:start] + body + source[end:]


def patch_blur_function(source: str, name: str) -> str:
    start = source.index(f"void sub_{name}(void)\n{{")
    end = source.index("\n/**", start)
    body = source[start:end]
    marker = f"/* BLACK_NATIVE_BLUR_{name} */"
    if marker in body:
        return source
    label = f"loc_{name}: ;\n"
    if body.count(label) != 1:
        raise ValueError(f"BLACK blur entry changed: {name}")
    if name == "00168A30":
        declarations = ("extern void black_motion_blur_finish(uint32_t);\n"
                        "    uint32_t _black_effect = esi;\n")
        if body.count("    esp += 4;") != 2:
            raise ValueError("BLACK motion producer return contract changed")
        body = body.replace("    esp += 4;", "    black_motion_blur_finish(_black_effect);\n    esp += 4;")
    elif name == "001772E0":
        declarations = "extern uint32_t black_action_blur_mode(uint32_t);\n"
        old = "    eax = MEM32(eax + 0x34);"
        if body.count(old) != 1:
            raise ValueError("BLACK action blur mode read changed")
        body = body.replace(old, "    eax = black_action_blur_mode(MEM32(eax + 0x34));", 1)
    else:
        raise ValueError(f"unknown BLACK blur function: {name}")
    body = body.replace(label, label + f"    {marker}\n    " + declarations, 1)
    return source[:start] + body + source[end:]


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("generated", type=Path)
    args = parser.parse_args()
    print("world-clock patch:", patch_directory(args.generated))
