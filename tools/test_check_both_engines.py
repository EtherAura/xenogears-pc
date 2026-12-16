"""Exercise both-engine verdicts with synthetic states and a fake launcher."""

from contextlib import chdir, redirect_stderr, redirect_stdout
import io
import os
from pathlib import Path
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import check_both_engines as check


class CheckBothEnginesTest(unittest.TestCase):
    @staticmethod
    def state_header(engine):
        header = bytearray(check.cs.ENGINE_AT + 4)
        header[:len(check.MAGIC)] = check.MAGIC
        struct.pack_into("<I", header, check.cs.ENGINE_AT, check.cs.ENGINE_NUMBERS.index(engine))
        return header

    def run_check(self, *, mismatch=False, launch_process=None, stale_state=False):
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
            if stale_state:
                folder = work / "original"
                folder.mkdir(parents=True)
                (folder / "state.xgs").write_bytes(self.state_header("original"))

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
                if launch_process is not None:
                    return launch_process(command, cwd=cwd, stdout=stdout, **kwargs)

                engine = "original" if mismatch and cwd.name == "enhanced" else selection or "original"
                with chdir(cwd):
                    state.write_bytes(self.state_header(engine))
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

    def test_preflight_exits(self):
        executable_error = "both-engines: FAIL: no executable with both engines in"
        cases = (
            ("too few vblanks", "both", True, True, True, ["--vblanks", "119"], 2,
             "--vblanks: at least 120"),
            ("wrong engine", "original", True, True, True, [], 1,
             "is not a build configured with -DXG_ENGINE=both"),
            ("missing executable", "both", False, True, True, [], 1, executable_error),
            ("unsuitable executable", "both", True, False, True, [], 1, executable_error),
            ("missing image", "both", True, True, False, [], 0,
             "both-engines: skipped: no disc image"),
        )
        for name, engine, has_exe, holds_both, has_image, args, expected, diagnostic in cases:
            with self.subTest(case=name), TemporaryDirectory(dir=check.ROOT) as tmp:
                root = Path(tmp)
                build = root / "build"
                build.mkdir()
                (build / "CMakeCache.txt").write_text(f"XG_ENGINE:STRING={engine}\n")
                if has_exe:
                    (build / "xenogears").touch()
                image = root / "placeholder.cue"
                if has_image:
                    image.touch()

                argv = ["check_both_engines.py", "--build", str(build), *args]
                stdout = io.StringIO()
                stderr = io.StringIO()
                with (
                    patch.object(sys, "argv", argv),
                    patch.object(check.cs, "holds_both", return_value=holds_both),
                    patch.object(check.xgrun, "disc_image", return_value=image),
                    patch.object(check.subprocess, "run") as launch,
                    redirect_stdout(stdout),
                    redirect_stderr(stderr),
                ):
                    if expected == 2:
                        with self.assertRaises(SystemExit) as exc:
                            check.main()
                        status, output = exc.exception.code, stderr.getvalue()
                    else:
                        status, output = check.main(), stdout.getvalue()

                launch.assert_not_called()
                self.assertEqual(status, expected, output)
                self.assertIn(diagnostic, output)

    def test_cli_defaults_and_overrides(self):
        cases = (
            ("defaults", Path("build/pc/gates-both"), Path("build/pc/gates-both/both-engines"),
             "", "us", 300, 300, "240", []),
            ("overrides", Path("custom build"), Path("custom work"),
             "XG_VERSION:STRING=JP\n", "jp", 180, 45, "120",
             ["--build", "custom build", "--work", "custom work", "--vblanks", "180", "--timeout", "45"]),
        )
        for name, build_dir, work_dir, version, region, vblanks, timeout, save_frame, args in cases:
            with self.subTest(case=name), TemporaryDirectory(dir=check.ROOT) as tmp, chdir(tmp):
                root = Path.cwd()
                build = root / build_dir
                work = root / work_dir
                build.mkdir(parents=True)
                (build / "CMakeCache.txt").write_text(f"XG_ENGINE:STRING=both\n{version}")
                exe = build / "xenogears"
                exe.touch()
                image = root / "placeholder.cue"
                image.touch()
                launches = []

                def launch(command, *, env, cwd, stdout, **kwargs):
                    self.assertEqual(command[1:], [str(exe), str(image)])
                    self.assertEqual(cwd, work / cwd.name)
                    self.assertEqual(kwargs["timeout"], timeout)
                    self.assertEqual(env["XG_QUIT_AT"], str(vblanks))
                    state = cwd / "state.xgs"
                    self.assertEqual(env["XG_STATE_SAVE"], f"{save_frame}:{state}")
                    selection = env.get("XG_ENGINE")
                    launches.append((cwd.name, selection))
                    state.write_bytes(self.state_header(selection or "original"))
                    stdout.write(f"quit at: vblank {env['XG_QUIT_AT']} (fake launcher)\n")
                    return subprocess.CompletedProcess(command, 0)

                output = io.StringIO()
                with (
                    patch.object(check, "ROOT", root),
                    patch.object(sys, "argv", ["check_both_engines.py", *args]),
                    patch.dict(os.environ, {"XG_ENGINE": "enhanced"}),
                    patch.object(check.cs, "holds_both", return_value=True),
                    patch.object(check.xgrun, "disc_image", return_value=image) as disc_image,
                    patch.object(check.subprocess, "run", side_effect=launch),
                    redirect_stdout(output),
                ):
                    status = check.main()

                disc_image.assert_called_once_with(region, 1, root=root)
                self.assertEqual(launches, [("original", "original"), ("enhanced", "enhanced"), ("default", None)])
                self.assertEqual(status, 0, output.getvalue())
                self.assertIn(
                    f"both-engines: {build_dir}/xenogears ran each engine it was asked for (3 runs of {vblanks} vblanks)",
                    output.getvalue().splitlines(),
                )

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

    def test_process_failures(self):
        def launch_process(command, *, cwd, stdout, timeout, **kwargs):
            if cwd.name == "original":
                raise subprocess.TimeoutExpired(command, timeout)
            if cwd.name == "enhanced":
                stdout.write("starting enhanced engine\nfake launcher crashed\n")
                return subprocess.CompletedProcess(command, -11)
            self.assertEqual(cwd.name, "default")
            raise OSError("fake launch error")

        status, output = self.run_check(launch_process=launch_process)
        self.assertEqual(status, 1, output)
        self.assertRegex(output, r"(?m)^ +FAIL +original +XG_ENGINE=original: still running at the timeout")
        self.assertRegex(output, r"(?m)^ +FAIL +enhanced +XG_ENGINE=enhanced: exit -11 \(fake launcher crashed\)")
        self.assertRegex(
            output,
            r"(?m)^ +FAIL +default +no XG_ENGINE: "
            r"exit 127 \(check_both_engines: cannot run [^\n]+/build/xenogears: fake launch error\)",
        )
        self.assertIn("both-engines: FAIL: 3 of 3 runs", output)

    def test_missing_or_invalid_run_artifacts(self):
        with TemporaryDirectory(dir=check.ROOT) as tmp:
            folder = Path(tmp)
            state = folder / "state.xgs"
            state.write_bytes(self.state_header("original"))
            self.assertEqual(
                check.judge(0, state, folder / "port.log", "original", 300),
                "did not play to vblank 300 and quit there ((no output))",
            )

        def launch_process(command, *, cwd, stdout, **kwargs):
            if cwd.name == "enhanced":
                (cwd / "state.xgs").write_bytes(self.state_header("enhanced"))
                stdout.write("quit at: vblank 299 (fake launcher)\nfake launcher finished\n")
            else:
                stdout.write("quit at: vblank 300 (fake launcher)\n")
                if cwd.name == "default":
                    (cwd / "state.xgs").write_bytes(b"badmagic")
            return subprocess.CompletedProcess(command, 0)

        status, output = self.run_check(launch_process=launch_process, stale_state=True)
        self.assertEqual(status, 1, output)
        self.assertRegex(output, r"(?m)^ +FAIL +original +XG_ENGINE=original: no save state written \(state\.xgs\)")
        self.assertRegex(
            output,
            r"(?m)^ +FAIL +enhanced +XG_ENGINE=enhanced: "
            r"did not play to vblank 300 and quit there \(fake launcher finished\)",
        )
        self.assertRegex(output, r"(?m)^ +FAIL +default +no XG_ENGINE: state\.xgs is not a save state")
        self.assertRegex(output, r"(?m)^both-engines: FAIL: 3 of 3 runs of .+/build/xenogears went wrong$")


if __name__ == "__main__":
    unittest.main()
