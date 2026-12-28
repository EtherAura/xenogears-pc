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
from unittest.mock import call, patch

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
                self.assertEqual(output.getvalue().splitlines()[:-1], [
                    f"  ok    original  XG_ENGINE=original: the original engine ran to vblank {vblanks}",
                    f"  ok    enhanced  XG_ENGINE=enhanced: the enhanced engine ran to vblank {vblanks}",
                    f"  ok    default   no XG_ENGINE: the original engine ran to vblank {vblanks}",
                ])

    SETUP = {
        "us": "disc setup: US Disc 1 (SLUS_006.64), 100 file entries, 200 sectors",
        "jp": "disc setup: JP Disc 1 (SLPS_011.60), 300 file entries, 400 sectors",
    }

    def run_four_part(self, present=("us", "jp"), *, setup=None, mismatch=None):
        """Play the images in present. A (region, case) can log a different setup or save the wrong engine."""
        with TemporaryDirectory(dir=check.ROOT) as tmp, chdir(tmp):
            root = Path.cwd()
            build = root / "build"
            build.mkdir()
            (build / "CMakeCache.txt").write_text(
                "XG_ENGINE:STRING=both\nXG_VERSION:STRING=US\nXG_BOTH_RELEASES:BOOL=ON\n")
            exe = build / "xenogears"
            exe.touch()
            images = {region: root / f"{region}.cue" for region in ("us", "jp")}
            for region in present:
                images[region].touch()
            work = root / "engine runs"
            launches = []

            def launch(command, *, env, cwd, stdout, **kwargs):
                region, name = cwd.relative_to(work).parts
                self.assertEqual(command[1:], [str(exe), str(images[region])])
                self.assertEqual(Path(stdout.name), cwd / "port.log")
                self.assertEqual(Path(env["XG_CARD_DIR"]), cwd / "cards")
                self.assertTrue((cwd / "cards").is_dir())
                state = cwd / "state.xgs"
                self.assertEqual(env["XG_STATE_SAVE"], f"240:{state}")
                selection = env.get("XG_ENGINE")
                launches.append((region, name, selection))
                engine = "original" if (region, name) == mismatch else selection or "original"
                state.write_bytes(self.state_header(engine))
                stdout.write((setup or {}).get((region, name), self.SETUP[region]) + "\n")
                stdout.write("quit at: vblank 300 (fake launcher)\n")
                return subprocess.CompletedProcess(command, 0)

            output = io.StringIO()
            argv = ["check_both_engines.py", "--build", "build", "--work", "engine runs"]
            with (
                patch.object(check, "ROOT", root),
                patch.object(sys, "argv", argv),
                patch.object(check.xgrun, "disc_image", side_effect=lambda region, n, **kw: images[region]) as disc,
                patch.object(check.subprocess, "run", side_effect=launch),
                redirect_stdout(output),
            ):
                status = check.main()

            self.assertEqual(disc.call_args_list, [call("us", 1, root=root), call("jp", 1, root=root)])
            cases = [("original", "original"), ("enhanced", "enhanced"), ("default", None)]
            self.assertEqual(launches, [(region, name, engine) for region in present for name, engine in cases])
            return status, output.getvalue().splitlines()

    def test_four_part_plays_both_discs(self):
        status, lines = self.run_four_part()
        self.assertEqual(status, 0, lines)
        self.assertEqual([line.split()[:5] for line in lines[:-1]],
                         [["ok", region, "Disc", "1", name] for region in ("US", "JP")
                          for name in ("original", "enhanced", "default")])
        self.assertIn("US Disc 1 and JP Disc 1", lines[-1])
        self.assertIn("6 runs of 300 vblanks", lines[-1])

    def test_four_part_requires_the_right_disc_setup_line(self):
        for region, name, line in (
                ("jp", "original", ""),
                ("jp", "enhanced", "earlier message: " + self.SETUP["jp"]),
                ("jp", "default", self.SETUP["us"]),
                ("jp", "enhanced", "disc setup: JP Disc 2 (SLPS_011.61)"),
                ("jp", "original", "disc setup: JP Disc 1 (SLPS_011.61)"),
                ("us", "original", self.SETUP["jp"]),
                ("us", "enhanced", "disc setup: JP Disc 2 (SLPS_011.61)"),
                ("us", "default", self.SETUP["us"] + "\n" + self.SETUP["jp"])):
            with self.subTest(region=region, name=name, line=line):
                status, lines = self.run_four_part(setup={(region, name): line})
                self.assertEqual(status, 1, lines)
                self.assertTrue(any(f"FAIL  {region.upper()} Disc 1 {name}" in row and "disc setup:" in row
                                    for row in lines[:-1]), lines)
                self.assertIn("both-engines: FAIL: 1 of 6 runs", lines[-1])

    def test_four_part_still_checks_the_engine_and_plays_on_after_a_failure(self):
        status, lines = self.run_four_part(mismatch=("us", "enhanced"))
        self.assertEqual(status, 1, lines)
        self.assertIn("the original engine ran, not the enhanced", lines[1])
        self.assertIn("both-engines: FAIL: 1 of 6 runs", lines[-1])

    def test_four_part_plays_either_disc_alone_and_names_the_other(self):
        for present, missing in (("us", "JP"), ("jp", "US")):
            with self.subTest(present=present):
                status, lines = self.run_four_part((present,))
                self.assertEqual(status, 0, lines)
                self.assertEqual(len(lines), 4)
                self.assertTrue(all(f"{present.upper()} Disc 1" in row for row in lines[:-1]))
                self.assertIn("3 runs of 300 vblanks", lines[-1])
                self.assertIn(f"{missing} Disc 1 not played", lines[-1])
        status, lines = self.run_four_part(("jp",), mismatch=("jp", "enhanced"))
        self.assertEqual(status, 1, lines)
        self.assertIn("1 of 3 runs", lines[-1])
        self.assertIn("US Disc 1 not played", lines[-1])

    def test_four_part_skips_without_either_disc(self):
        status, lines = self.run_four_part(())
        self.assertEqual(status, 0, lines)
        self.assertEqual(lines, ["both-engines: skipped: no disc image for US Disc 1 or JP Disc 1"])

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
