#!/usr/bin/env python3
"""Extract the BLACK XMV converter body into a private test oracle."""

from __future__ import annotations

import re
import sys
from pathlib import Path


FUNCTION = re.compile(
    r"\bvoid\s+(sub_002401D2(?:_gen)?)\s*\(\s*void\s*\)\s*\{"
)


def extract_function(source: str) -> tuple[str, str]:
    matches = list(FUNCTION.finditer(source))
    if not matches:
        raise ValueError("generated sources contain no sub_002401D2 body")
    # A wrapped generation has only the _gen body. Prefer it if a source tree
    # contains both forms (for example, a concatenated diagnostic file).
    match = next((item for item in matches if item.group(1).endswith("_gen")), matches[0])
    depth = 0
    end = None
    for index in range(match.end() - 1, len(source)):
        char = source[index]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                end = index + 1
                break
    if end is None:
        raise ValueError("generated converter body has unbalanced braces")
    body = source[match.start():end]
    if match.group(1) == "sub_002401D2":
        body = body.replace("void sub_002401D2(void)",
                            "void sub_002401D2_gen(void)", 1)
    return body, match.group(1)


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: extract_xmv_oracle.py GENERATED_DIR OUTPUT.c", file=sys.stderr)
        return 2
    generated_dir = Path(sys.argv[1])
    output = Path(sys.argv[2])
    selected = None
    for path in sorted(generated_dir.glob("recomp_*.c")):
        source = path.read_text(encoding="utf-8")
        try:
            body, name = extract_function(source)
        except ValueError:
            continue
        selected = (path, body, name)
        if name.endswith("_gen"):
            break
    if selected is None:
        raise SystemExit(
            f"no generated sub_002401D2 body found in {generated_dir}"
        )
    path, body, name = selected
    output.parent.mkdir(parents=True, exist_ok=True)
    text = (
        "#define RECOMP_GENERATED_CODE\n"
        "#include \"recomp_funcs.h\"\n"
        f"/* Private differential oracle extracted from {path.name} ({name}). */\n"
        f"{body}\n"
    )
    if not output.exists() or output.read_text(encoding="utf-8") != text:
        output.write_text(text, encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
