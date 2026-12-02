#!/usr/bin/env python3
"""Generate private ARM64 C sources from the supported BLACK retail XBE."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import runpy
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
patch_directory = runpy.run_path(str(ROOT / "frame/sim_patch.py"))["patch_directory"]
patch_hand = runpy.run_path(str(ROOT / "frame/hand_patch.py"))["patch_directory"]
patch_aim = runpy.run_path(str(ROOT / "frame/aim_patch.py"))["patch_directory"]
EXPECTED_XBE_SHA256 = "df2739c372d254a90aeeccf5971d12097f22d89fbb90db021fda96dd4deb68f6"
TITLE_ID = 0x45410083
ENTRY_POINT = 0x00025A3F
MMIO_SECTIONS = "DSOUND,XPP,D3D,XGRPH,XMV"
MANUAL_SOURCE = ROOT / "frame/xmv_convert.c"
MANUAL_SOURCE_RELATIVE = Path("frame/xmv_convert.c")
MANUAL_OVERRIDE_ADDRESS = 0x002401D2
MOVIE_SKIP_SOURCE = ROOT / "frame/movie_skip.c"
MOVIE_SKIP_SOURCE_RELATIVE = Path("frame/movie_skip.c")
MOVIE_SKIP_OVERRIDE_ADDRESS = 0x000C4570
MANUAL_SOURCE_SPECS = (
    (MANUAL_SOURCE, MANUAL_SOURCE_RELATIVE, MANUAL_OVERRIDE_ADDRESS),
    (MOVIE_SKIP_SOURCE, MOVIE_SKIP_SOURCE_RELATIVE,
     MOVIE_SKIP_OVERRIDE_ADDRESS),
)
MANUAL_OVERRIDE_ADDRESSES = {
    address for _, _, address in MANUAL_SOURCE_SPECS
}
REQUIRED_EXECUTABLE_SECTIONS = {
    "DSOUND", "WMADEC", "XMV", "XGRPH", "D3D", "XPP", "DOLBY"
}
ENTRY_ROW = re.compile(
    r"\{\s*(0x[0-9A-Fa-f]+)u?,\s*\(recomp_func_t\)(\w+)\s*\}"
)
STUB_ADDRESS = re.compile(r"/\*\s*(0x[0-9A-Fa-f]+):")


class GenerationError(RuntimeError):
    pass


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def audit_manual_source(toolkit: Path) -> tuple[dict, list[dict]]:
    """Verify the native toolkit recognizes the one audited generated wrapper."""
    source = MANUAL_SOURCE
    scanner_path = toolkit / "tools/recomp/manual_scan.py"
    if not source.is_file():
        raise GenerationError(f"BLACK manual source is missing: {source}")
    if not scanner_path.is_file():
        raise GenerationError(
            f"native toolkit manual-wrapper scanner is missing: {scanner_path}"
        )
    try:
        scanner_namespace = runpy.run_path(str(scanner_path))
        scan = scanner_namespace["scan"]
        skip, wrapped, referenced = scan(str(source))
    except (OSError, KeyError, TypeError, ValueError) as exc:
        raise GenerationError(f"could not audit native manual source: {exc}") from exc

    expected = {MANUAL_OVERRIDE_ADDRESS}
    if skip != expected or wrapped != expected or referenced != expected:
        raise GenerationError(
            "native manual source must contain only the audited wrapped override "
            f"0x{MANUAL_OVERRIDE_ADDRESS:08X}; scanner returned "
            f"skip={sorted(skip)}, wrapped={sorted(wrapped)}, "
            f"referenced={sorted(referenced)}"
        )

    source_hash = sha256_file(source)
    source_record = {
        "path": MANUAL_SOURCE_RELATIVE.as_posix(),
        "sha256": source_hash,
    }
    overrides = [{
        "address": f"0x{MANUAL_OVERRIDE_ADDRESS:08X}",
        "symbol": f"sub_{MANUAL_OVERRIDE_ADDRESS:08X}",
        "source": MANUAL_SOURCE_RELATIVE.as_posix(),
        "kind": "generated_fallback_wrapper",
    }]
    return source_record, overrides


def _manual_scanner(toolkit: Path):
    scanner_path = toolkit / "tools/recomp/manual_scan.py"
    if not scanner_path.is_file():
        raise GenerationError(
            f"native manual-wrapper scanner is missing: {scanner_path}"
        )
    try:
        return runpy.run_path(str(scanner_path))["scan"]
    except (OSError, KeyError, TypeError, ValueError) as exc:
        raise GenerationError(f"could not load native manual scanner: {exc}") from exc


def audit_manual_sources(toolkit: Path) -> tuple[list[dict], list[dict]]:
    """Audit each manual source against its one exact wrapped override."""
    scan = _manual_scanner(toolkit)
    sources = []
    overrides = []
    for source, relative, address in MANUAL_SOURCE_SPECS:
        if not source.is_file():
            raise GenerationError(f"BLACK manual source is missing: {source}")
        skip, wrapped, referenced = scan(str(source))
        expected = {address}
        if skip != expected or wrapped != expected or referenced != expected:
            raise GenerationError(
                "native manual source must contain only its audited wrapped "
                f"override 0x{address:08X} in {relative}; scanner returned "
                f"skip={sorted(skip)}, wrapped={sorted(wrapped)}, "
                f"referenced={sorted(referenced)}"
            )
        sources.append({"path": relative.as_posix(),
                        "sha256": sha256_file(source)})
        overrides.append({
            "address": f"0x{address:08X}",
            "symbol": f"sub_{address:08X}",
            "source": relative.as_posix(),
            "kind": "generated_fallback_wrapper",
        })
    return sources, overrides


def write_manual_scan_source(destination: Path) -> Path:
    """Make one scanner input without moving or combining production modules."""
    destination.write_text(
        "\n\n".join(source.read_text(encoding="utf-8")
                       for source, _, _ in MANUAL_SOURCE_SPECS) + "\n",
        encoding="utf-8",
    )
    return destination


def validate_manual_scan_source(toolkit: Path, source: Path) -> None:
    """Require the combined recomp scanner input to contain both wrappers."""
    skip, wrapped, referenced = _manual_scanner(toolkit)(str(source))
    expected = MANUAL_OVERRIDE_ADDRESSES
    if skip != expected or wrapped != expected or referenced != expected:
        raise GenerationError(
            "combined native manual source does not match audited wrappers: "
            f"skip={sorted(skip)}, wrapped={sorted(wrapped)}, "
            f"referenced={sorted(referenced)}"
        )


def validate_xbe(path: Path) -> str:
    if not path.is_file():
        raise GenerationError(f"XBE does not exist: {path}")
    actual = sha256_file(path)
    if actual.lower() != EXPECTED_XBE_SHA256:
        raise GenerationError(
            f"unsupported XBE SHA-256 {actual}; expected {EXPECTED_XBE_SHA256}"
        )
    return actual


def _overlaps(left: Path, right: Path) -> bool:
    return left == right or left in right.parents or right in left.parents


def validate_output_path(
    output: Path,
    xbe: Path,
    toolkit: Path,
    seed_file: Path,
    *,
    repo_root: Path = ROOT,
    frame_source: Path | None = None,
    runtime_toolkits: tuple[Path, ...] | None = None,
) -> Path:
    """Reject output paths whose staging or replacement could touch inputs."""
    requested_output = Path(os.path.abspath(output))
    output = requested_output.resolve()
    xbe = xbe.resolve()
    toolkit = toolkit.resolve()
    seed_file = seed_file.resolve()
    requested_repo_root = Path(os.path.abspath(repo_root))
    repo_root = requested_repo_root.resolve()
    frame_source = (frame_source or repo_root / "frame").resolve()
    if runtime_toolkits is None:
        runtime_toolkits = (
            repo_root / "third_party/frame-runtime",
            repo_root / "third_party/xboxrecomp",
        )

    protected = [
        ("retail input directory", xbe.parent),
        ("native runtime toolkit", toolkit),
        ("seed directory", seed_file.parent),
        ("Frame source directory", frame_source),
        *(("runtime toolkit", path) for path in runtime_toolkits),
    ]
    for label, path in protected:
        path = path.resolve()
        if _overlaps(requested_output, path) or _overlaps(output, path):
            raise GenerationError(
                f"output path {output} overlaps protected {label} {path}"
            )

    if requested_output == requested_repo_root \
            or requested_output in requested_repo_root.parents \
            or output == repo_root or output in repo_root.parents:
        candidate = requested_output if requested_output == requested_repo_root \
            or requested_output in requested_repo_root.parents else output
        raise GenerationError(
            f"output path {candidate} is the repository root or one of its ancestors"
        )

    build_root_requested = requested_repo_root / "build-frame"
    build_root = (repo_root / "build-frame").resolve()
    requested_in_repo = requested_output == requested_repo_root \
        or requested_repo_root in requested_output.parents
    output_in_repo = output == repo_root or repo_root in output.parents
    requested_in_build = requested_output == build_root_requested \
        or build_root_requested in requested_output.parents
    output_in_build = output == build_root or build_root in output.parents
    if requested_output == build_root_requested or output == build_root \
            or (requested_in_repo and not requested_in_build) \
            or (output_in_repo and not output_in_build) \
            or (requested_in_repo and not output_in_build):
        raise GenerationError(
            f"in-repository output must resolve to a child of {build_root_requested}"
        )

    if output.exists() and not output.is_dir():
        raise GenerationError(f"output path is not a directory: {output}")
    if output.exists() and any(output.iterdir()) and not _valid_generation_manifest(output):
        raise GenerationError(
            f"refusing to replace nonempty unmanaged output directory: {output}"
        )
    return output


def validate_analysis(analysis: dict) -> list[dict]:
    try:
        title_id = int(analysis["title_id"], 0)
        entry_point = int(analysis["entry_point"], 0)
        sections = analysis["sections"]
    except (KeyError, TypeError, ValueError) as exc:
        raise GenerationError(f"XBE parser output is missing required metadata: {exc}")
    if title_id != TITLE_ID or entry_point != ENTRY_POINT:
        raise GenerationError(
            f"parser reports title 0x{title_id:08X} entry 0x{entry_point:08X}; "
            f"expected 0x{TITLE_ID:08X} / 0x{ENTRY_POINT:08X}"
        )
    by_name = {str(item.get("name")): item for item in sections}
    missing = sorted(REQUIRED_EXECUTABLE_SECTIONS - set(by_name))
    if missing:
        raise GenerationError(f"required XBE sections are absent: {', '.join(missing)}")
    not_executable = sorted(
        name for name in REQUIRED_EXECUTABLE_SECTIONS
        if not by_name[name].get("executable")
    )
    if not_executable:
        raise GenerationError(
            "expected executable XBE sections, but flags disagree: "
            + ", ".join(not_executable)
        )
    return sorted(
        (item for item in sections if item.get("executable")),
        key=lambda item: str(item.get("name")),
    )


def run_tool(toolkit: Path, module: str, *args: Path | str) -> None:
    command = [sys.executable, "-m", module, *(str(value) for value in args)]
    print("[GEN] " + " ".join(command), flush=True)
    subprocess.run(command, cwd=toolkit, check=True)


def validate_generated_output(
    generated: Path, summary: dict, title_entry: int = ENTRY_POINT,
    manual_overrides: list[dict] | None = None,
) -> tuple[str, list[str]]:
    dispatch_path = generated / "recomp_dispatch.c"
    functions_path = generated / "recomp_funcs.h"
    if not dispatch_path.is_file() or not functions_path.is_file():
        raise GenerationError("lifter output is missing its dispatch or function header")
    dispatch = dispatch_path.read_text(encoding="utf-8")
    rows = [(int(address, 16), name) for address, name in ENTRY_ROW.findall(dispatch)]
    entries = [name for address, name in rows if address == title_entry]
    if len(entries) != 1:
        raise GenerationError(
            f"generated dispatch must contain one entry 0x{title_entry:08X}; found {len(entries)}"
        )
    header = functions_path.read_text(encoding="utf-8")
    if not re.search(rf"\b{re.escape(entries[0])}\s*\(void\)", header):
        raise GenerationError(f"dispatch entry {entries[0]} is not declared in recomp_funcs.h")

    failures = int(summary.get("failed", 0))
    if failures:
        raise GenerationError(f"lifter reported {failures} translation failure(s)")
    source_chunks = list(generated.glob("recomp_[0-9][0-9][0-9][0-9].c"))
    if not source_chunks:
        raise GenerationError("lifter produced no translated source chunks")

    for override in manual_overrides or ():
        symbol = override["symbol"]
        generated_symbol = f"{symbol}_gen"
        prototype = re.compile(
            rf"^\s*void\s+{re.escape(generated_symbol)}\s*\(\s*void\s*\)\s*;",
            re.M,
        )
        definition = re.compile(
            rf"^\s*void\s+{re.escape(generated_symbol)}\s*\(\s*void\s*\)\s*(?:\{{|$)",
            re.M,
        )
        original_definition = re.compile(
            rf"^\s*void\s+{re.escape(symbol)}\s*\(\s*void\s*\)\s*(?:\{{|$)",
            re.M,
        )
        definitions = 0
        originals = 0
        for chunk in source_chunks:
            contents = chunk.read_text(encoding="utf-8")
            definitions += len(definition.findall(contents))
            originals += len(original_definition.findall(contents))
        if not prototype.search(header) or definitions != 1 or originals:
            raise GenerationError(
                f"manual wrapper {symbol} must have exactly one generated "
                f"fallback definition {generated_symbol} (found {definitions}; "
                f"original generated bodies {originals})"
            )

    unresolved_count = int(summary.get("unresolved_stubs", 0))
    stub_path = generated / "recomp_stubs_unresolved.c"
    if unresolved_count and not stub_path.is_file():
        raise GenerationError("lifter reports unresolved stubs but emitted no stub source")
    stub_addresses = []
    if stub_path.is_file():
        stub_addresses = sorted({
            f"0x{int(value, 16):08X}"
            for value in STUB_ADDRESS.findall(stub_path.read_text(encoding="utf-8"))
        })
    if unresolved_count != len(stub_addresses):
        raise GenerationError(
            f"summary reports {unresolved_count} unresolved stubs; "
            f"emitted stub source has {len(stub_addresses)} unique addresses"
        )
    return entries[0], stub_addresses


def _preserve_unchanged_mtimes(old: Path, staged: Path) -> None:
    if not old.is_dir():
        return
    for new_file in staged.iterdir():
        old_file = old / new_file.name
        if new_file.is_file() and old_file.is_file() \
                and new_file.read_bytes() == old_file.read_bytes():
            os.utime(new_file, ns=(old_file.stat().st_atime_ns,
                                   old_file.stat().st_mtime_ns))


def _valid_generation_manifest(directory: Path) -> bool:
    manifest = directory / "generation-report.json"
    try:
        report = json.loads(manifest.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return False
    if not isinstance(report, dict):
        return False
    summary = report.get("summary")
    base_valid = bool(
        report.get("status") == "generated; runtime/gameplay not yet validated"
        and str(report.get("xbe_sha256", "")).lower() == EXPECTED_XBE_SHA256
        and report.get("title_id") == f"0x{TITLE_ID:08X}"
        and report.get("entry_point") == f"0x{ENTRY_POINT:08X}"
        and isinstance(report.get("entry_symbol"), str)
        and report.get("entry_symbol")
        and isinstance(report.get("runtime_revision"), str)
        and isinstance(report.get("seed_sha256"), str)
        and len(report["seed_sha256"]) == 64
        and isinstance(summary, dict)
        and isinstance(summary.get("translated"), int)
        and isinstance(summary.get("failed"), int)
    )
    if not base_valid:
        return False

    # Older managed generations remain replaceable as the audited manual
    # wrapper set grows.
    schema_version = report.get("generation_schema_version", 1)
    if type(schema_version) is not int:
        return False
    if schema_version == 1:
        return True
    if schema_version == 2:
        manual_source = report.get("manual_source")
        manual_overrides = report.get("manual_overrides")
        expected_override = [{
            "address": f"0x{MANUAL_OVERRIDE_ADDRESS:08X}",
            "symbol": f"sub_{MANUAL_OVERRIDE_ADDRESS:08X}",
            "source": MANUAL_SOURCE_RELATIVE.as_posix(),
            "kind": "generated_fallback_wrapper",
        }]
        return bool(
            isinstance(manual_source, dict)
            and manual_source.get("path") == MANUAL_SOURCE_RELATIVE.as_posix()
            and isinstance(manual_source.get("sha256"), str)
            and re.fullmatch(r"[0-9a-f]{64}", manual_source["sha256"])
            and manual_overrides == expected_override
        )
    if schema_version != 3:
        return False

    manual_sources = report.get("manual_sources")
    manual_overrides = report.get("manual_overrides")
    expected_paths = [relative.as_posix()
                      for _, relative, _ in MANUAL_SOURCE_SPECS]
    expected_overrides = [{
        "address": f"0x{address:08X}",
        "symbol": f"sub_{address:08X}",
        "source": relative.as_posix(),
        "kind": "generated_fallback_wrapper",
    } for _, relative, address in MANUAL_SOURCE_SPECS]
    return bool(
        isinstance(manual_sources, list)
        and [item.get("path") for item in manual_sources
             if isinstance(item, dict)] == expected_paths
        and len(manual_sources) == len(expected_paths)
        and all(
            isinstance(item.get("sha256"), str)
            and re.fullmatch(r"[0-9a-f]{64}", item["sha256"])
            for item in manual_sources
        )
        and manual_overrides == expected_overrides
    )


def publish_generation(staged: Path, output: Path) -> None:
    """Replace output only after validation; restore it if publication fails."""
    if not staged.is_dir() or not _valid_generation_manifest(staged):
        raise GenerationError("staged generation has no valid BLACK generation report")
    if output.exists() and not output.is_dir():
        raise GenerationError(f"output path is not a directory: {output}")
    output.parent.mkdir(parents=True, exist_ok=True)
    if output.exists() and any(output.iterdir()) and not _valid_generation_manifest(output):
        raise GenerationError(
            f"refusing to replace nonempty unmanaged output directory: {output}"
        )
    _preserve_unchanged_mtimes(output, staged)
    moved_old = False
    backup = None
    try:
        if output.exists():
            backup = Path(tempfile.mkdtemp(
                prefix=f".{output.name}.previous-", dir=output.parent
            ))
            backup.rmdir()
            os.replace(output, backup)
            moved_old = True
        os.replace(staged, output)
    except BaseException:
        if moved_old and backup is not None and backup.exists() and not output.exists():
            os.replace(backup, output)
        raise
    if backup is not None and backup.exists():
        shutil.rmtree(backup)


def _toolkit_revision(toolkit: Path) -> str | None:
    try:
        return subprocess.run(
            ["git", "rev-parse", "HEAD"], cwd=toolkit, check=True,
            text=True, capture_output=True,
        ).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        # A source package has no .git; it carries the commit in a REVISION file.
        try:
            text = (toolkit / "REVISION").read_text().strip()
        except OSError:
            return None
        return text if re.fullmatch(r"[0-9a-f]{40}", text) else None


def generate(xbe: Path, toolkit: Path, seed_file: Path, output: Path) -> Path:
    xbe = xbe.resolve()
    toolkit = toolkit.resolve()
    seed_file = seed_file.resolve()
    output = validate_output_path(output, xbe, toolkit, seed_file)
    xbe_hash = validate_xbe(xbe)
    if not toolkit.is_dir():
        raise GenerationError(f"native runtime tools are missing: {toolkit}")
    if not seed_file.is_file():
        raise GenerationError(f"BLACK indirect-call seed file is missing: {seed_file}")
    seeds = json.loads(seed_file.read_text(encoding="utf-8"))
    if not isinstance(seeds, list) or any(
        not isinstance(item, dict) or "start" not in item for item in seeds
    ):
        raise GenerationError("seed file must be an array of objects with a 'start' field")
    manual_sources, manual_overrides = audit_manual_sources(toolkit)

    output.parent.mkdir(parents=True, exist_ok=True)
    staged = Path(tempfile.mkdtemp(
        prefix=f".{output.name}.staging-", dir=output.parent
    ))

    work_root = ROOT / ".work"
    work_root.mkdir(parents=True, exist_ok=True)
    temporary = tempfile.TemporaryDirectory(prefix="black-frame-gen-", dir=work_root)
    work = Path(temporary.name)
    try:
        analysis_path = work / "xbe-analysis.json"
        disasm = work / "disasm"
        identified = work / "func-id"
        abi = work / "abi"
        summary_dir = work / "summary"
        manual_scan_source = write_manual_scan_source(
            work / "black-manual-overrides.c"
        )
        validate_manual_scan_source(toolkit, manual_scan_source)

        run_tool(toolkit, "tools.xbe_parser", xbe, "--json", analysis_path, "--quiet")
        analysis = json.loads(analysis_path.read_text(encoding="utf-8"))
        executable_sections = validate_analysis(analysis)

        # The parser flags every code-bearing section in this exact retail XBE
        # executable, including the XDK libraries. No borrowed extra sections.
        run_tool(toolkit, "tools.disasm", xbe, "--analysis-json", analysis_path,
                 "-o", disasm, "--force", "--seed-functions", seed_file)
        run_tool(toolkit, "tools.func_id", xbe,
                 "--functions", disasm / "functions.json",
                 "--strings", disasm / "strings.json",
                 "--xrefs", disasm / "xrefs.json",
                 "-o", identified)
        run_tool(toolkit, "tools.abi_analysis", xbe,
                 "--disasm-dir", disasm,
                 "--func-id-dir", identified,
                 "--output-dir", abi)
        run_tool(toolkit, "tools.recomp", xbe, "--all", "--split", "1000",
                 "--game-name", "BLACK", "--disasm-dir", disasm,
                 "--func-id-dir", identified, "--abi-dir", abi,
                 "--gen-dir", staged, "--output-dir", summary_dir,
                 "--mmio-sections", MMIO_SECTIONS,
                 "--exclude-manual", manual_scan_source)

        patch_directory(staged)
        patch_aim(staged)
        patch_hand(staged)
        summary_path = summary_dir / "summary.json"
        if not summary_path.is_file():
            raise GenerationError("native lifter did not produce summary.json")
        summary = json.loads(summary_path.read_text(encoding="utf-8"))
        entry_name, unresolved = validate_generated_output(
            staged, summary, manual_overrides=manual_overrides
        )
        final_xbe_hash = validate_xbe(xbe)
        if final_xbe_hash != xbe_hash:
            raise GenerationError("XBE changed while generation was running")
        for record, (source, _, _) in zip(manual_sources, MANUAL_SOURCE_SPECS):
            if sha256_file(source) != record["sha256"]:
                raise GenerationError(
                    f"manual source changed while generation was running: {source}"
                )

        unimplemented = summary.get("unimplemented") or {}
        no_op_instructions = [
            {
                "mnemonic": mnemonic,
                "count": len(addresses),
                "examples": [f"0x{int(address):08X}" for address in addresses[:12]],
            }
            for mnemonic, addresses in sorted(
                unimplemented.items(), key=lambda item: (-len(item[1]), item[0])
            )
        ]
        report = {
            "generation_schema_version": 3,
            "status": "generated; runtime/gameplay not yet validated",
            "xbe": str(xbe),
            "xbe_sha256": xbe_hash,
            "title_id": f"0x{TITLE_ID:08X}",
            "entry_point": f"0x{ENTRY_POINT:08X}",
            "entry_symbol": entry_name,
            "runtime_revision": _toolkit_revision(toolkit),
            "seed_file": str(seed_file),
            "seed_sha256": sha256_file(seed_file),
            "manual_sources": manual_sources,
            "seed_count": len(seeds),
            "executable_sections": [item["name"] for item in executable_sections],
            "mmio_sections": MMIO_SECTIONS.split(","),
            "manual_overrides": manual_overrides,
            "summary": {
                "total": summary.get("total"),
                "translated": summary.get("translated"),
                "failed": summary.get("failed"),
                "unresolved_stub_count": int(summary.get("unresolved_stubs", 0)),
                "unresolved_stub_addresses": unresolved,
                "no_op_instruction_count": sum(item["count"] for item in no_op_instructions),
                "no_op_instructions": no_op_instructions,
                "mmio_function_count": summary.get("mmio_functions"),
                "generated_c_file_count": len(list(staged.glob("*.c"))),
            },
            "windows_pipeline_review": {
                "not_replayed": [
                    "repair_sse: the old output-specific TODO/SSE text rewrite was not copied; native lifter TODO instructions are reported below.",
                    "optimize_apu: replaced by section-based MMIO rewriting for DSOUND,XPP,D3D,XGRPH,XMV plus the host APU callback.",
                    "promote_body: register-local promotion is a prior host code-generation optimization, not copied without native evidence.",
                    "title_hooks and src/recomp_manual.c: PC input/media, tuning, visibility, diagnostic, and gameplay hooks remain Windows-host-only until a required retail behavior is evidenced natively.",
                ],
                "unverified_black_semantic_fixes": [
                    "The Windows generator rewrites selected XMV conditional branches in sub_00240683_gen and sub_00241074 from its prior lifter representation. The native output's x86 flag behavior still needs runtime or instruction-level confirmation if the menu/movie path fails.",
                    "The Windows repair_sse transform fixes selected compare/reciprocal TODO output. Any matching native no-op instructions are listed in summary.no_op_instructions and must be checked against reachable BLACK paths.",
                ],
            },
        }
        (staged / "generation-report.json").write_text(
            json.dumps(report, indent=2) + "\n", encoding="utf-8"
        )
        publish_generation(staged, output)
        print(f"[GEN] published {len(list(output.glob('*.c')))} C files: {output}", flush=True)
        print(f"[GEN] report: {output / 'generation-report.json'}", flush=True)
        return output
    except BaseException:
        if staged.exists():
            shutil.rmtree(staged)
        raise
    finally:
        temporary.cleanup()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--xbe", type=Path, default=ROOT / "game/default.xbe")
    parser.add_argument("--toolkit", type=Path,
                        default=ROOT / "third_party/frame-runtime")
    parser.add_argument("--seed", type=Path,
                        default=ROOT / "scripts/icall_seed_functions.json")
    parser.add_argument("--output", type=Path, default=ROOT / "build-frame/gen")
    args = parser.parse_args(argv)
    try:
        generate(args.xbe, args.toolkit, args.seed, args.output)
    except (GenerationError, OSError, json.JSONDecodeError,
            subprocess.CalledProcessError) as exc:
        print(f"[GEN] failed; existing generated output was preserved: {exc}",
              file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
