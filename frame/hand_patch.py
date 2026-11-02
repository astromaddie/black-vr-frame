"""Pair title hand poses with existing flip packets; do not insert GPU commands."""
from pathlib import Path

SITES = {
    "0026A420": (("eax", "eax + 4"),),
    "00276E80": (("edx + 0x18", "edx + 0x1C"), ("eax + 0x10", "eax + 0x14")),
    "00277020": (("eax", "eax + 4"),),
}


AIM_FUNCTIONS = ("001DBD50", "0015A8F0", "001D25D0", "00172EB0", "0016F610", "000D4A50")

def patch_function(source: str, name: str) -> str:
    start = source.index(f"void sub_{name}(void)\n{{")
    end = source.index("\n/**", start)
    body = source[start:end]
    marker = f"/* BLACK_HAND_EPOCH_{name} */"
    if marker in body:
        return source
    if name == "0020F6A0":
        old = "    int _black_steps = black_sim_steps(eax);"
        if body.count(old) != 1:
            raise ValueError("hand epoch requires the verified fixed-clock main loop")
        body = body.replace(old, "    " + marker + "\n"
            "    extern void black_hand_frame_begin(uint32_t);\n"
            "    black_hand_frame_begin(eax);\n" + old, 1)
    elif name in AIM_FUNCTIONS:
        def once(old, new):
            nonlocal body
            if body.count(old) != 1:
                raise ValueError(f"hand aim anchor changed: {name}: {old!r}")
            body = body.replace(old,new,1)
        label = f"loc_{name}: ;\n"
        declaration = ""
        if name == "001DBD50":
            once("loc_001DC00D: ;\n", "loc_001DC00D: ;\n    extern void black_hand_ray(uint32_t,uint32_t);\n    black_hand_ray(ebx,esp);\n")
        elif name in ("0015A8F0", "001D25D0"):
            argument = "0" if name == "0015A8F0" else "ecx"
            declaration = f"    extern void black_hand_owner(uint32_t);\n    black_hand_owner({argument});\n"
        elif name == "00172EB0":
            declaration = ("    extern uint32_t black_hand_draw_begin(uint32_t);\n"
                "    extern void black_hand_draw_end(uint32_t);\n"
                "    uint32_t _black_hand_scope=black_hand_draw_begin(MEM32(esp+20));\n")
            once("    esp += 24;", "    black_hand_draw_end(_black_hand_scope);\n    esp += 24;")
        elif name == "0016F610":
            declaration = "    uint32_t _black_hand_object=eax;\n    extern void black_hand_constants(uint32_t,uint32_t);\n"
            once("    PUSH32(esp, 0x0016F680u);", "    black_hand_constants(_black_hand_object,edx);\n    PUSH32(esp, 0x0016F680u);")
        elif name == "000D4A50":
            declaration = "    uint32_t _black_hand_caller=MEM32(esp);\n    extern void black_hand_muzzle(uint32_t,uint32_t);\n"
            once("    PUSH32(esp, 0x000D4A9Du);", "    black_hand_muzzle(ecx,_black_hand_caller);\n    PUSH32(esp, 0x000D4A9Du);")
        once(label,label+"    "+marker+"\n"+declaration)
    else:
        label = f"loc_{name}: ;\n"
        if body.count(label) != 1:
            raise ValueError(f"hand flip entry changed: {name}")
        body = body.replace(label, label + "    " + marker + "\n"
            "    extern void black_hand_flip_tag(uint32_t);\n", 1)
        if body.count("(0x40130)") != len(SITES[name]):
            raise ValueError(f"hand flip site count changed: {name}")
        for header, parameter in SITES[name]:
            old = f"    MMIO_WR32({header}, (0x40130));"
            if body.count(old) != 1:
                raise ValueError(f"hand flip address changed: {name}: {header}")
            body = body.replace(old, f"    black_hand_flip_tag({parameter});\n" + old, 1)
    return source[:start] + body + source[end:]


def patch_directory(directory: Path) -> list[str]:
    pending = []
    expected = set(SITES) | {"0020F6A0"} | set(AIM_FUNCTIONS)
    found = set()
    for path in directory.glob("recomp_*.c"):
        source = path.read_text()
        patched = source
        for name in expected:
            if f"void sub_{name}(void)\n{{" not in source:
                continue
            if name in found:
                raise ValueError(f"duplicate hand epoch function {name}")
            found.add(name)
            patched = patch_function(patched, name)
        if patched != source:
            pending.append((path, patched))
    if found != expected:
        raise ValueError(f"missing hand epoch functions: {expected - found}")
    for path, patched in pending:
        path.write_text(patched)
    return [path.name for path, _ in pending]


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("generated", type=Path)
    print("hand epoch patch:", patch_directory(parser.parse_args().generated))
