#!/usr/bin/env python3
"""Keep the configured toolkit scanner wired to the XMV fast path."""

from __future__ import annotations

import runpy
import sys
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
DEFAULT_TOOLKIT = ROOT / "third_party/frame-runtime"
TARGET = 0x002401D2


def main() -> int:
    if len(sys.argv) > 2:
        print(f"usage: {Path(sys.argv[0]).name} [toolkit-dir]", file=sys.stderr)
        return 2
    toolkit = Path(sys.argv[1]).resolve() if len(sys.argv) == 2 else DEFAULT_TOOLKIT
    scanner_path = toolkit / "tools/recomp/manual_scan.py"
    if not scanner_path.is_file():
        print(f"native toolkit manual scanner not found: {scanner_path}", file=sys.stderr)
        return 1

    try:
        scan = runpy.run_path(str(scanner_path))["scan"]
        skip, wrapped, referenced = scan(str(ROOT / "frame/xmv_convert.c"))
    except (OSError, KeyError, TypeError, ValueError) as error:
        print(f"could not load configured toolkit manual scanner: {error}", file=sys.stderr)
        return 1

    if skip != {TARGET} or wrapped != {TARGET} or referenced != {TARGET}:
        print(
            "manual scan must exclude the generated body, retain its _gen wrapper, "
            "and pin the function name: "
            f"skip={sorted(skip)}, wrapped={sorted(wrapped)}, "
            f"referenced={sorted(referenced)}",
            file=sys.stderr,
        )
        return 1
    print(f"XMV manual wrapper recognized by {scanner_path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
