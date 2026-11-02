"""Run the production Frame launcher with a recording binary."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

LAUNCHER = Path(__file__).resolve().parents[1] / "LAUNCH-STEAM-FRAME.sh"
KEYS = ("RECOMP_XR_HUD_DISTANCE", "RECOMP_BLACK_MOTION_BLUR", "RECOMP_BLACK_ACTION_BLUR",
        "RECOMP_BLACK_REALTIME_HZ", "RECOMP_BLACK_HAND_AIM", "RECOMP_XR_EYE_SIZE",
        "RECOMP_XR_FOVEATION", "RECOMP_XR_FXAA")


class LauncherSettings(unittest.TestCase):
    def test_defaults_and_explicit_overrides_reach_child(self):
        with tempfile.TemporaryDirectory(prefix="black-launch-test-") as directory:
            root = Path(directory)
            game = root / "retail game"
            game.mkdir()
            (game / "default.xbe").touch()
            record = root / "environment.json"
            binary = root / "recording-binary"
            binary.write_text("#!/usr/bin/env python3\nimport json, os\n"
                "from pathlib import Path\n"
                f"Path(os.environ['BLACK_TEST_RECORD']).write_text(json.dumps({{k:os.environ.get(k) for k in {KEYS!r}}}))\n")
            binary.chmod(0o755)
            environment = dict(os.environ, XDG_DATA_HOME=str(root / "data"),
                XDG_STATE_HOME=str(root / "state"), BLACK_GAME_DIR=str(game),
                BLACK_FRAME_BINARY=str(binary), BLACK_TEST_RECORD=str(record))
            for key in KEYS:
                environment.pop(key, None)
            for values in (("2.0", "0", "0", "60", "1", "1728", "2", "0"),
                           ("3.1", "1", "1", "30", "0", "1024", "0", "1")):
                if values[0] == "3.1":
                    environment.update(zip(KEYS, values))
                subprocess.run(["bash", str(LAUNCHER)], env=environment, check=True)
                self.assertEqual(json.loads(record.read_text()), dict(zip(KEYS, values)))


if __name__ == "__main__":
    unittest.main()
