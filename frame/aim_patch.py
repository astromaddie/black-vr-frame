"""Fail-closed hooks at BLACK's real firing-ray boundary; no guest body shipped."""
from pathlib import Path

MARKER = "/* BLACK_AIM_RAY_PROBE */"


def patch_shot(source: str) -> str:
    start = source.index("void sub_001DBD50(void)\n{")
    end = source.index("\n/**", start)
    body = source[start:end]
    if MARKER in body:
        return source
    anchors = (
        ("loc_001DC00D: ;\n    xmm0 = XMM_SCALAR(MEMF(esp + 0x1C));",
         "loc_001DC00D: ;\n    " + MARKER + "\n"
         "    extern void black_aim_probe(uint32_t, uint32_t, uint32_t, uint32_t);\n"
         "    black_aim_probe(ebx, esp, 0, 0);\n"
         "    xmm0 = XMM_SCALAR(MEMF(esp + 0x1C));"),
        ("loc_001DC294: ;\n    _fa = (uint32_t)(LO8(eax))",
         "loc_001DC294: ;\n    black_aim_probe(ebx, esp, 1, eax);\n"
         "    _fa = (uint32_t)(LO8(eax))"),
    )
    for old, new in anchors:
        if body.count(old) != 1:
            raise ValueError(f"BLACK firing-ray anchor changed: {old!r}")
        body = body.replace(old, new, 1)
    return source[:start] + body + source[end:]


DRAW_FUNCTIONS = ("0015A8F0", "001D25D0", "00172EB0", "0016F610")


def patch_draw(source: str, name: str) -> str:
    start = source.index(f"void sub_{name}(void)\n{{")
    end = source.index("\n/**", start)
    body = source[start:end]
    marker = f"/* BLACK_AIM_DRAW_PROBE_{name} */"
    if marker in body:
        return source
    label = f"loc_{name}: ;\n"
    if body.count(label) != 1:
        raise ValueError(f"BLACK draw probe entry changed: {name}")
    if name in ("0015A8F0", "001D25D0"):
        argument = "0" if name == "0015A8F0" else "ecx"
        hook = "extern void black_aim_probe_owner(uint32_t);\n    " + f"black_aim_probe_owner({argument});\n"
    elif name == "00172EB0":
        hook = ("extern uint32_t black_aim_probe_draw_begin(uint32_t);\n    "
                "extern void black_aim_probe_draw_end(uint32_t);\n    "
                "uint32_t _black_probe_scope = black_aim_probe_draw_begin(MEM32(esp + 20));\n")
        anchor = "    esp += 24;"
        if body.count(anchor) != 1 or body.count("/* ret 20 */") != 1:
            raise ValueError("BLACK viewmodel draw return changed")
        body = body.replace(anchor, "    black_aim_probe_draw_end(_black_probe_scope);\n" + anchor, 1)
    else:
        hook = "extern void black_aim_probe_matrix(uint32_t);\n    black_aim_probe_matrix(eax);\n"
    body = body.replace(label, label + "    " + marker + "\n    " + hook, 1)
    return source[:start] + body + source[end:]


STATE_FUNCTIONS = ("001D9010", "001EEFD0", "001DC910")


def patch_state(source: str, name: str) -> str:
    start = source.index(f"void sub_{name}(void)\n{{")
    end = source.index("\n/**", start)
    body = source[start:end]
    marker = f"/* BLACK_AIM_STATE_PROBE_{name} */"
    if marker in body:
        return source
    declaration = "    extern void black_aim_probe_state(uint32_t, uint32_t);\n"
    if name == "001D9010":
        label = "loc_001D9010: ;\n"
        body = body.replace(label, label + "    " + marker + "\n" + declaration +
                            "    black_aim_probe_state(MEM32(eax + 4), 1);\n", 1)
    elif name == "001DC910":
        entry = "loc_001DC910: ;\n    PUSH32(esp, ebp);"
        leave = "loc_001DCE56: ;\n    POP32(esp, esi);"
        if body.count(entry) != 1 or body.count(leave) != 1 or body.count("/* ret */") != 1:
            raise ValueError("BLACK cached-query boundaries changed")
        body = body.replace(entry, "loc_001DC910: ;\n    " + marker + "\n" + declaration +
                            "    black_aim_probe_state(edi, 4);\n    PUSH32(esp, ebp);", 1)
        body = body.replace(leave, "loc_001DCE56: ;\n    black_aim_probe_state(edi, 5);\n    POP32(esp, esi);", 1)
    else:
        before = "loc_001EFBB5: ;\n    eax = MEM32(ebp + 0xF4);\n    MEM16(eax + 0x18) = MEM16(eax + 0x18) - 1;"
        after = "loc_001EFC09: ;\n    edx = MEM32(0x2D45D4);"
        if body.count(before) != 1 or body.count(after) != 1:
            raise ValueError("BLACK firing ammo boundary changed")
        body = body.replace(before, "loc_001EFBB5: ;\n    " + marker + "\n" + declaration +
            "    black_aim_probe_state(ebp, 2);\n" + before.split("\n",1)[1], 1)
        body = body.replace(after, "loc_001EFC09: ;\n    black_aim_probe_state(ebp, 3);\n    edx = MEM32(0x2D45D4);", 1)
    return source[:start] + body + source[end:]


def patch_directory(directory: Path) -> list[str]:
    pending = []
    found = set()
    for path in directory.glob("recomp_*.c"):
        source = path.read_text()
        patched = source
        for name in ("001DBD50",) + DRAW_FUNCTIONS + STATE_FUNCTIONS:
            if f"void sub_{name}(void)\n{{" not in patched:
                continue
            if name in found:
                raise ValueError(f"duplicate BLACK aim function {name}")
            found.add(name)
            if name == "001DBD50":
                patched = patch_shot(patched)
            elif name in STATE_FUNCTIONS:
                patched = patch_state(patched, name)
            else:
                patched = patch_draw(patched, name)
        if patched != source:
            pending.append((path, patched))
    if found != set(("001DBD50",) + DRAW_FUNCTIONS + STATE_FUNCTIONS):
        raise ValueError("missing BLACK aim probe function")
    for path, patched in pending:
        path.write_text(patched)
    return [path.name for path, _ in pending]


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("generated", type=Path)
    print("aim probe patch:", patch_directory(parser.parse_args().generated))
