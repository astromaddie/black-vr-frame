import importlib.util
import json
import os
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch


SCRIPT = Path(__file__).resolve().parents[1] / "generate.py"
SPEC = importlib.util.spec_from_file_location("black_frame_generate", SCRIPT)
generate = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(generate)


class NativeGenerationTests(unittest.TestCase):
    @staticmethod
    def write_generation_report(directory):
        (directory / "generation-report.json").write_text(
            json.dumps({
                "status": "generated; runtime/gameplay not yet validated",
                "xbe_sha256": generate.EXPECTED_XBE_SHA256,
                "title_id": f"0x{generate.TITLE_ID:08X}",
                "entry_point": f"0x{generate.ENTRY_POINT:08X}",
                "entry_symbol": "xbe_entry_point",
                "runtime_revision": "test-runtime-revision",
                "seed_sha256": "0" * 64,
                "summary": {"translated": 1, "failed": 0},
            }),
            encoding="utf-8",
        )

    def test_wrong_xbe_hash_is_rejected_before_output_change(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            game_dir = root / "game"
            game_dir.mkdir()
            xbe = game_dir / "wrong.xbe"
            xbe.write_bytes(b"XBEH test input")
            output = root / "build-frame" / "gen"
            output.mkdir(parents=True)
            sentinel = output / "existing.c"
            sentinel.write_text("existing usable generation\n", encoding="utf-8")
            self.write_generation_report(output)

            with self.assertRaisesRegex(generate.GenerationError,
                                        "unsupported XBE SHA-256"):
                generate.generate(
                    xbe, root / "toolkit", root / "seeds" / "seed.json", output
                )
            self.assertEqual(sentinel.read_text(encoding="utf-8"),
                             "existing usable generation\n")

    def test_game_and_frame_source_overlap_fail_before_work_or_creation(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            game_dir = root / "game"
            game_dir.mkdir()
            xbe = game_dir / "default.xbe"
            xbe.write_bytes(b"not parsed because output overlaps the game")
            toolkit = root / "toolkit"
            seeds = root / "seeds" / "seed.json"

            game_output = game_dir / "generated"
            with patch.object(generate, "run_tool") as run_tool:
                with self.assertRaisesRegex(generate.GenerationError, "retail input"):
                    generate.generate(xbe, toolkit, seeds, game_output)
                run_tool.assert_not_called()
            self.assertFalse(game_output.exists())

            source_output = generate.ROOT / "frame" / ".generation-test-output"
            with patch.object(generate, "run_tool") as run_tool:
                with self.assertRaisesRegex(generate.GenerationError, "Frame source"):
                    generate.generate(xbe, toolkit, seeds, source_output)
                run_tool.assert_not_called()
            self.assertFalse(source_output.exists())

    def test_output_rejects_all_runtime_and_seed_trees(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            repo = root / "repo"
            retail = root / "retail"
            toolkit = root / "custom-toolkit"
            seeds = root / "seeds"
            frame_source = repo / "frame"
            native_runtime = repo / "third_party" / "frame-runtime"
            legacy_runtime = repo / "third_party" / "xboxrecomp"
            xbe = retail / "default.xbe"
            seed_file = seeds / "functions.json"

            protected = [
                (retail, "retail input directory"),
                (toolkit, "native runtime toolkit"),
                (seeds, "seed directory"),
                (frame_source, "Frame source directory"),
                (native_runtime, "runtime toolkit"),
                (legacy_runtime, "runtime toolkit"),
            ]
            for directory, label in protected:
                with self.subTest(directory=directory):
                    with self.assertRaisesRegex(generate.GenerationError, label):
                        generate.validate_output_path(
                            directory / "generated",
                            xbe,
                            toolkit,
                            seed_file,
                            repo_root=repo,
                            frame_source=frame_source,
                            runtime_toolkits=(native_runtime, legacy_runtime),
                        )

    def test_nonempty_unmanaged_output_is_refused_before_work(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            game_dir = root / "game"
            game_dir.mkdir()
            xbe = game_dir / "wrong.xbe"
            xbe.write_bytes(b"invalid XBE")
            output = root / "build-frame" / "gen"
            output.mkdir(parents=True)
            sentinel = output / "keep.txt"
            sentinel.write_text("user data\n", encoding="utf-8")

            with patch.object(generate, "run_tool") as run_tool:
                with self.assertRaisesRegex(generate.GenerationError, "unmanaged"):
                    generate.generate(
                        xbe, root / "toolkit", root / "seeds" / "seed.json", output
                    )
                run_tool.assert_not_called()
            self.assertEqual(sentinel.read_text(encoding="utf-8"), "user data\n")

    def test_in_repository_output_must_be_under_build_frame(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            game_dir = root / "game"
            game_dir.mkdir()
            xbe = game_dir / "wrong.xbe"
            toolkit = root / "toolkit"
            seed = root / "seeds" / "seed.json"
            output = generate.ROOT / ".black-frame-output-test"

            with self.assertRaisesRegex(generate.GenerationError,
                                        "must resolve to a child of"):
                generate.validate_output_path(
                    output, xbe, toolkit, seed,
                    frame_source=generate.ROOT / "frame",
                )
            self.assertFalse(output.exists())

    def test_in_repository_build_frame_symlink_cannot_redirect_output(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            repo = root / "repo"
            build_root = repo / "build-frame"
            build_root.mkdir(parents=True)
            external = root / "external"
            external.mkdir()
            (build_root / "redirect").symlink_to(external, target_is_directory=True)

            with self.assertRaisesRegex(generate.GenerationError,
                                        "must resolve to a child"):
                generate.validate_output_path(
                    build_root / "redirect" / "gen",
                    root / "game" / "default.xbe",
                    root / "toolkit",
                    root / "seeds" / "seed.json",
                    repo_root=repo,
                    frame_source=repo / "frame",
                    runtime_toolkits=(
                        repo / "third_party" / "frame-runtime",
                        repo / "third_party" / "xboxrecomp",
                    ),
                )

    def test_actual_black_sections_are_required_and_executable(self):
        sections = [
            {"name": name, "executable": True}
            for name in sorted(generate.REQUIRED_EXECUTABLE_SECTIONS)
        ] + [{"name": ".text", "executable": True},
             {"name": "$$XTIMAGE", "executable": False}]
        executable = generate.validate_analysis({
            "title_id": "0x45410083",
            "entry_point": "0x00025A3F",
            "sections": sections,
        })
        self.assertEqual(
            {section["name"] for section in executable},
            set(generate.REQUIRED_EXECUTABLE_SECTIONS) | {".text"},
        )

        sections[0]["executable"] = False
        with self.assertRaisesRegex(generate.GenerationError, "flags disagree"):
            generate.validate_analysis({
                "title_id": "0x45410083",
                "entry_point": "0x00025A3F",
                "sections": sections,
            })

    def test_dispatch_and_stub_report_are_checked_from_production_outputs(self):
        with tempfile.TemporaryDirectory() as temporary:
            generated = Path(temporary)
            (generated / "recomp_funcs.h").write_text(
                "void sub_00025A3F(void);\n", encoding="utf-8"
            )
            (generated / "recomp_dispatch.c").write_text(
                "{ 0x00025A3Fu, (recomp_func_t)sub_00025A3F },\n",
                encoding="utf-8",
            )
            (generated / "recomp_0000.c").write_text("/* guest code */\n",
                                                        encoding="utf-8")
            (generated / "recomp_stubs_unresolved.c").write_text(
                "void sub_000ABCDE0(void) { g_esp += 4; /* 0x00ABCDE0: ret 0 */ }\n",
                encoding="utf-8",
            )
            symbol, stubs = generate.validate_generated_output(
                generated, {"failed": 0, "unresolved_stubs": 1}
            )
            self.assertEqual(symbol, "sub_00025A3F")
            self.assertEqual(stubs, ["0x00ABCDE0"])

            (generated / "recomp_dispatch.c").write_text(
                "{ 0x00025A40u, (recomp_func_t)sub_00025A3F },\n",
                encoding="utf-8",
            )
            with self.assertRaisesRegex(generate.GenerationError, "must contain one entry"):
                generate.validate_generated_output(
                    generated, {"failed": 0, "unresolved_stubs": 1}
                )

    def test_publish_swaps_a_complete_tree_and_preserves_identical_mtimes(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            output = root / "gen"
            output.mkdir()
            existing = output / "recomp_0000.c"
            existing.write_text("same\n", encoding="utf-8")
            existing.touch()
            old_time = existing.stat().st_mtime_ns
            stale = output / "old-chunk.c"
            stale.write_text("stale\n", encoding="utf-8")
            self.write_generation_report(output)

            staged = root / ".gen.staging"
            staged.mkdir()
            (staged / "recomp_0000.c").write_text("same\n", encoding="utf-8")
            (staged / "recomp_dispatch.c").write_text("new dispatch\n",
                                                        encoding="utf-8")
            self.write_generation_report(staged)
            generate.publish_generation(staged, output)

            self.assertEqual((output / "recomp_0000.c").stat().st_mtime_ns, old_time)
            self.assertTrue((output / "recomp_dispatch.c").is_file())
            self.assertFalse((output / "old-chunk.c").exists())
            self.assertFalse(staged.exists())

    def test_publish_failure_restores_previous_owned_output(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            output = root / "gen"
            output.mkdir()
            (output / "sentinel.c").write_text("previous generation\n",
                                                encoding="utf-8")
            self.write_generation_report(output)

            staged = root / ".gen.staging"
            staged.mkdir()
            (staged / "new.c").write_text("new generation\n", encoding="utf-8")
            self.write_generation_report(staged)

            real_replace = os.replace
            replacements = 0

            def fail_staged_publication(source, destination):
                nonlocal replacements
                replacements += 1
                if replacements == 2:
                    raise OSError("injected staged publication rename failure")
                return real_replace(source, destination)

            with patch.object(generate.os, "replace",
                              side_effect=fail_staged_publication):
                with self.assertRaisesRegex(OSError, "injected"):
                    generate.publish_generation(staged, output)

            self.assertEqual((output / "sentinel.c").read_text(encoding="utf-8"),
                             "previous generation\n")
            self.assertFalse((output / "new.c").exists())
            self.assertTrue(staged.is_dir())
            self.assertEqual(sorted(path.name for path in root.iterdir()),
                             [".gen.staging", "gen"])


if __name__ == "__main__":
    unittest.main()
