#!/usr/bin/env python3
"""Assemble the Steam Frame install zip for BLACK (source only).

    python3 tools/frame-release/package-frame.py RUNTIME_CHECKOUT OUT_DIR [--version 0.1.0]

RUNTIME_CHECKOUT is a clone of astromaddie/black-frame-runtime (branch frame).
The zip holds this repo's Frame sources, the runtime sources, the installer and
the licenses. It holds no recompiled game code, no game data and no binaries: the
installer generates and builds those on the player's own Frame from their own
default.xbe. The audit at the end refuses anything that looks like game data, a
generated source file or a binary, and compares every packaged C file against
the generated ones when --generated-dir points at an existing generation.
"""
import argparse, hashlib, json, re, subprocess, sys, zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
EXPECTED_XBE_SHA256 = "df2739c372d254a90aeeccf5971d12097f22d89fbb90db021fda96dd4deb68f6"

# files taken from this repo (git-tracked only)
OWN = ["frame", "LICENSE", "LICENSES", "NOTICE", "VERSION", "scripts/icall_seed_functions.json",
       "docs/VR_ARCHITECTURE.md"]
# not taken from the runtime repo
RUNTIME_SKIP = ("tests/", "tools/conformance/")
BAD_SUFFIX = {".xbe", ".xbx", ".xpr", ".xmv", ".xwb", ".xsb", ".wma", ".bik", ".iso", ".xiso", ".bin",
              ".dat", ".sav", ".dmp", ".exe", ".dll", ".so", ".a", ".o", ".orig", ".elf"}
GENERATED = re.compile(r"(^|/)(recomp_\d+\.c|recomp_funcs\.h|recomp_dispatch\.c|generation-report\.json)$")


def sha(b):
    return hashlib.sha256(b).hexdigest()


def tracked(repo, *paths):
    out = subprocess.check_output(["git", "-C", str(repo), "ls-files", "-z", "--", *paths])
    return [p for p in out.decode().split("\0") if p]


def git(repo, *a):
    return subprocess.check_output(["git", "-C", str(repo), *a], text=True).strip()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("runtime", type=Path)
    ap.add_argument("out", type=Path)
    ap.add_argument("--version", default="0.1.0")
    ap.add_argument("--generated-dir", type=Path, help="an existing generation, to prove none of it is packaged")
    a = ap.parse_args()
    runtime, out = a.runtime.resolve(), a.out.resolve()
    if git(runtime, "status", "--porcelain"):
        sys.exit("The runtime checkout has uncommitted changes.")
    if git(ROOT, "status", "--porcelain", "--", *OWN, "tools/frame-release"):
        sys.exit("This repo has uncommitted changes in packaged paths; commit first.")
    stem = f"BLACK-v{a.version}-SteamFrame"
    top = stem
    entries = {}  # zip path -> (bytes, executable)

    def put(path, data, exe=False):
        entries[f"{top}/{path}"] = (data, exe)

    for p in tracked(ROOT, *OWN):
        f = ROOT / p
        if f.is_symlink():
            sys.exit("Symlink refused: " + p)
        put("source/" + p, f.read_bytes(), f.stat().st_mode & 0o111 != 0)
    for p in tracked(runtime):
        if p.startswith(RUNTIME_SKIP):
            continue
        f = runtime / p
        if f.is_symlink() or Path(p).suffix.lower() in BAD_SUFFIX:
            continue
        put("source/third_party/frame-runtime/" + p, f.read_bytes(), f.stat().st_mode & 0o111 != 0)
    put("source/REVISION", git(ROOT, "rev-parse", "HEAD").encode() + b"\n")
    put("source/third_party/frame-runtime/REVISION", git(runtime, "rev-parse", "HEAD").encode() + b"\n")
    put("install-black.sh", (HERE / "install-black.sh").read_bytes(), True)
    put("steam/steam_shortcut.py", (HERE / "steam_shortcut.py").read_bytes())
    put("README.txt", (HERE / "README.txt").read_bytes())
    put("BUILD-INFO.txt", (
        f"BLACK for Steam Frame {a.version} (source package)\n"
        f"game repo commit: {git(ROOT, 'rev-parse', 'HEAD')}\n"
        f"runtime commit:   {git(runtime, 'rev-parse', 'HEAD')}\n"
        f"required default.xbe sha256: {EXPECTED_XBE_SHA256}\n").encode())

    # ---- audit ----
    generated = {}
    if a.generated_dir:
        for g in a.generated_dir.glob("*.c"):
            generated[sha(g.read_bytes())] = g.name
    for path, (data, _) in entries.items():
        low = path.lower()
        suffix = Path(low).suffix
        if suffix in BAD_SUFFIX or GENERATED.search(path) or "/build-frame/" in path or "/.work/" in path:
            sys.exit("Audit failed (game data, generated code or binary): " + path)
        if data[:4] == b"\x7fELF" or data[:2] == b"MZ" or data[:4] == b"XBEH":
            sys.exit("Audit failed (binary content): " + path)
        if sha(data) in generated:
            sys.exit(f"Audit failed (identical to generated {generated[sha(data)]}): {path}")
    manifest = {p.split("/", 1)[1]: sha(d) for p, (d, _) in sorted(entries.items())}
    put("package-manifest.json", json.dumps(
        dict(schema=1, game_data_included=False, generated_code_included=False, binaries_included=False,
             files=manifest), indent=2).encode() + b"\n")

    out.mkdir(parents=True, exist_ok=True)
    zpath = out / f"{stem}-install.zip"
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
        for path, (data, exe) in sorted(entries.items()):
            info = zipfile.ZipInfo(path, (2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = (0o755 if exe else 0o644) << 16
            z.writestr(info, data)
    (out / "SHA256SUMS").write_text(f"{sha(zpath.read_bytes())}  {zpath.name}\n")
    print(zpath, zpath.stat().st_size, sha(zpath.read_bytes()), len(entries), "files")


main()
