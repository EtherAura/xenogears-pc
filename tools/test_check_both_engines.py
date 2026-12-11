"""Exercise both-engine verdicts with synthetic states and a fake launcher."""

from contextlib import chdir, redirect_stdout
import io
import os
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import check_both_engines as check


class CheckBothEnginesTest(unittest.TestCase):
    def run_check(self, *, mismatch=False):
        with TemporaryDirectory(dir=check.ROOT) as tmp, chdir(tmp):
            root = Path.cwd()
            work = root / "engine runs"
            build = root / "build"
            build.mkdir()
            (build / "CMakeCache.txt").write_text("XG_ENGINE:STRING=both\n")
            (build / "xenogears").touch()
            image = root / "placeholder.cue"
            image.touch()
            launches = []

            def launch(command, *, env, cwd, stdout, **kwargs):
                folder = work / cwd.name
                frame, state_path = env["XG_STATE_SAVE"].split(":", 1)
                state = Path(state_path)
                self.assertEqual(state, folder / "state.xgs")
                self.assertEqual(Path(env["XG_CARD_DIR"]), folder / "cards")
                self.assertEqual(Path(env["TMPDIR"]), folder)
                self.assertEqual(cwd, folder)
                self.assertEqual(frame, "240")
                self.assertTrue(Path(env["XG_CARD_DIR"]).is_dir())

                selection = env.get("XG_ENGINE")
                launches.append((cwd.name, selection))
                engine = "original" if mismatch and cwd.name == "enhanced" else selection or "original"
                header = bytearray(check.cs.ENGINE_AT + 4)
                header[:len(check.MAGIC)] = check.MAGIC
                struct.pack_into("<I", header, check.cs.ENGINE_AT, check.cs.ENGINE_NUMBERS.index(engine))
                with chdir(cwd):
                    state.write_bytes(header)
                stdout.write(f"quit at: vblank {env['XG_QUIT_AT']} (fake launcher)\n")
                return check.subprocess.CompletedProcess(command, 0)

            output = io.StringIO()
            argv = ["check_both_engines.py", "--build", "build", "--work", "engine runs"]
            with patch.object(sys, "argv", argv), patch.dict(os.environ, {"XG_ENGINE": "enhanced"}), \
                    patch.object(check.cs, "holds_both", return_value=True), \
                    patch.object(check.xgrun, "disc_image", return_value=image), \
                    patch.object(check.subprocess, "run", side_effect=launch), redirect_stdout(output):
                status = check.main()

            self.assertEqual(launches, [("original", "original"), ("enhanced", "enhanced"), ("default", None)])
            return status, output.getvalue()

    def test_relative_work_path(self):
        status, output = self.run_check()
        self.assertEqual(status, 0, output)
        self.assertRegex(output, r"ok +original +XG_ENGINE=original: the original engine ran to vblank 300")
        self.assertRegex(output, r"ok +enhanced +XG_ENGINE=enhanced: the enhanced engine ran to vblank 300")
        self.assertRegex(output, r"ok +default +no XG_ENGINE: the original engine ran to vblank 300")

    def test_mismatching_engine_fails(self):
        status, output = self.run_check(mismatch=True)
        self.assertEqual(status, 1, output)
        self.assertRegex(output, r"FAIL +enhanced +XG_ENGINE=enhanced: the original engine ran, not the enhanced")
        self.assertIn("both-engines: FAIL: 1 of 3 runs", output)


if __name__ == "__main__":
    unittest.main()
