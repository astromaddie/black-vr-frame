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
    for path in directory.glob("recomp_*.c"):
        source = path.read_text()
        if "void sub_0020F6A0(void)\n{" not in source:
            continue
        found += 1
        patched = patch_world_clock(source)
        if patched != source:
            path.write_text(patched)
            changed.append(path.name)
    if found != 1:
        raise ValueError(f"expected one BLACK main loop, found {found}")
    return changed


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("generated", type=Path)
    args = parser.parse_args()
    print("world-clock patch:", patch_directory(args.generated))
