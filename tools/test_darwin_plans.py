import io
import json
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

import darwin_plans


class DarwinClangTests(unittest.TestCase):
    def test_failed_target_probe(self):
        cc = "override-clang"
        args = [cc, "-print-targets"]
        probe = subprocess.CompletedProcess(args, 1, stdout="  aarch64 - AArch64\n")
        with (
            patch.dict("os.environ", {"XG_DARWIN_CC": cc}, clear=True),
            patch("shutil.which", return_value=None),
            patch("subprocess.run", return_value=probe) as run,
        ):
            self.assertIsNone(darwin_plans.darwin_clang())
        run.assert_called_once_with(args, capture_output=True, text=True, timeout=60)

    def test_successful_target_probe_selects_override(self):
        cc = "override-clang"
        args = [cc, "-print-targets"]
        probe = subprocess.CompletedProcess(args, 0, stdout="  aarch64 - AArch64\n")
        with (
            patch.dict("os.environ", {"XG_DARWIN_CC": cc}, clear=True),
            patch("shutil.which", return_value="path-clang") as which,
            patch("subprocess.run", return_value=probe) as run,
        ):
            self.assertEqual(darwin_plans.darwin_clang(), cc)
        which.assert_not_called()
        run.assert_called_once_with(args, capture_output=True, text=True, timeout=60)

    def test_check_skips_without_usable_clang(self):
        stdout = io.StringIO()
        with (
            patch("sys.argv", ["darwin_plans.py", "check"]),
            patch.object(darwin_plans, "darwin_clang", return_value=None),
            patch.object(darwin_plans, "build_objects") as build_objects,
            patch("pathlib.Path.mkdir", side_effect=AssertionError("unexpected build directory")),
            redirect_stdout(stdout),
        ):
            self.assertEqual(darwin_plans.main(), 0)
        self.assertEqual(stdout.getvalue(),
                         "darwin-plans: skipped: no clang that targets AArch64 (set XG_DARWIN_CC)\n")
        build_objects.assert_not_called()

    def test_write_errors_without_usable_clang(self):
        with (
            patch("sys.argv", ["darwin_plans.py", "write"]),
            patch.object(darwin_plans, "darwin_clang", return_value=None),
            patch.object(darwin_plans, "build_objects") as build_objects,
            patch("pathlib.Path.mkdir", side_effect=AssertionError("unexpected build directory")),
            self.assertRaises(SystemExit) as error,
        ):
            darwin_plans.main()
        self.assertEqual(error.exception.code,
                         "darwin-plans: no clang that targets AArch64 (set XG_DARWIN_CC)")
        build_objects.assert_not_called()


class RunLoggedTests(unittest.TestCase):
    def test_launch_failure(self):
        cmd = ["cmake", "--build", "synthetic"]
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            log = root / "build.log"
            log.write_text("earlier line\n")
            with (
                patch.object(darwin_plans, "ROOT", root),
                patch.object(darwin_plans.subprocess, "run",
                             side_effect=FileNotFoundError("synthetic missing executable")),
                self.assertRaises(SystemExit) as error,
            ):
                darwin_plans.run_logged(cmd, log, "building objects")

            detail = "could not start cmake --build synthetic: synthetic missing executable"
            self.assertEqual(error.exception.code,
                             f"darwin-plans: building objects failed (build.log): {detail}")
            self.assertEqual(log.read_text().splitlines(),
                             ["earlier line", "$ cmake --build synthetic", detail])

    def test_nonzero_child_reports_last_15_lines(self):
        cmd = ["cmake", "--build", "synthetic"]
        lines = [f"child output {i}" for i in range(16)]

        def run_child(args, *, cwd, stdout, stderr):
            stdout.write("\n".join(lines) + "\n")
            return subprocess.CompletedProcess(args, 1)

        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / "build.log"
            with (
                patch.object(darwin_plans.subprocess, "run", side_effect=run_child),
                self.assertRaises(SystemExit) as error,
            ):
                darwin_plans.run_logged(cmd, log, "building objects")

            self.assertEqual(error.exception.code,
                             f"darwin-plans: building objects failed ({log}):\n"
                             + "\n".join("  " + line for line in lines[-15:]))


class BuildObjectsTests(unittest.TestCase):
    def setUp(self):
        self.out = Path(self.enterContext(tempfile.TemporaryDirectory()))
        (self.out / "CMakeCache.txt").touch()
        self.database = self.out / "compile_commands.json"
        self.enterContext(patch.object(darwin_plans, "run_logged"))

    def assert_database_error(self, detail):
        with self.assertRaises(SystemExit) as error:
            darwin_plans.build_objects("synthetic-clang", self.out)
        message = error.exception.code
        self.assertIsInstance(message, str)
        self.assertIn(str(self.database), message)
        self.assertIn(detail, message)

    def test_missing_database(self):
        self.assert_database_error("could not read")

    def test_unreadable_database(self):
        self.database.mkdir()
        self.assert_database_error("could not read")

    def test_malformed_json(self):
        self.database.write_text("[", encoding="utf-8")
        self.assert_database_error("malformed JSON")

    def test_invalid_database_shape(self):
        for rows, detail in [({}, "expected a list"), ([None], "row 1 must be an object")]:
            with self.subTest(rows=rows):
                self.database.write_text(json.dumps(rows), encoding="utf-8")
                self.assert_database_error(detail)

    def test_incomplete_row(self):
        for row, key in [
            ({"directory": "build"}, "output"),
            ({"output": "CMakeFiles/game_field.dir/field.o"}, "directory"),
            ({"directory": "build", "output": 42}, "output"),
            ({"directory": "", "output": "CMakeFiles/game_field.dir/field.o"}, "directory"),
        ]:
            with self.subTest(row=row):
                self.database.write_text(json.dumps([row]), encoding="utf-8")
                self.assert_database_error(f"row 1 needs a usable {key!r} path")

    def test_valid_database_preserves_module_order_and_resolves_paths(self):
        first, second = self.out / "first", self.out / "second"
        field_first = "CMakeFiles/game_field.dir/z.o"
        field_second = "CMakeFiles/game_field.dir/a.o"
        battle_first = "CMakeFiles/game_battle.dir/z.o"
        battle_second = self.out / "absolute/CMakeFiles/game_battle.dir/a.o"
        rows = [
            {"directory": str(first), "output": field_first},
            {"directory": str(second), "output": battle_first},
            {"directory": str(first), "output": "CMakeFiles/other.dir/other.o"},
            {"directory": str(second), "output": field_second},
            {"directory": str(first), "output": str(battle_second)},
        ]
        self.database.write_text(json.dumps(rows), encoding="utf-8")
        self.assertEqual(darwin_plans.build_objects("synthetic-clang", self.out), {
            "field": [first / field_first, second / field_second],
            "battle": [second / battle_first, battle_second],
        })


class CheckTests(unittest.TestCase):
    stale = "pc_srcdata: its data sections are not the plan's (stale plan)"
    disabled = "pc_srcdata: XG_SRCDATA=off strips nothing: no --plan or --write-plan with it"
    rewrite = "rewrite it from the disc: python tools/darwin_plans.py write"

    def run_check(self, *diagnostics):
        objects = {module: [Path(f"{module}.o")] for module in darwin_plans.MODULES}
        results = [subprocess.CompletedProcess(["pc_srcdata"], int(bool(detail)),
                                               stdout="", stderr=detail)
                   for detail in diagnostics]
        stdout = io.StringIO()
        with patch.object(darwin_plans, "srcdata", side_effect=results) as srcdata, redirect_stdout(stdout):
            status = darwin_plans.check(objects, Path("synthetic"))
        self.assertEqual([call.args[0] for call in srcdata.call_args_list], list(darwin_plans.MODULES))
        return status, stdout.getvalue()

    def test_both_plans_fit(self):
        status, output = self.run_check("", "")
        self.assertEqual(status, 0)
        self.assertIn("the macOS module plans fit this tree (field 1 objects, battle 1 objects", output)

    def test_stale_plan_has_rewrite_hint(self):
        status, output = self.run_check(self.stale, "")
        self.assertEqual(status, 1)
        self.assertIn(f"field: {self.stale}", output)
        self.assertIn("darwin-plans: field plan stale", output)
        self.assertIn(self.rewrite, output)

    def test_execution_error_has_no_rewrite_hint(self):
        status, output = self.run_check(self.disabled, "")
        self.assertEqual(status, 1)
        self.assertIn(f"field: plan check error: {self.disabled}", output)
        self.assertNotIn("stale", output)
        self.assertNotIn("darwin_plans.py write", output)

    def test_mixed_result_names_only_stale_module_in_rewrite_hint(self):
        status, output = self.run_check(self.stale, self.disabled)
        self.assertEqual(status, 1)
        self.assertIn(f"battle: plan check error: {self.disabled}", output)
        self.assertEqual([line for line in output.splitlines() if self.rewrite in line], [
            f"darwin-plans: field plan stale for this tree's arm64 objects; {self.rewrite}",
        ])


class WriteTests(unittest.TestCase):
    def setUp(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory(dir=Path.cwd())))
        self.game = root / "reference"
        self.out = root / "darwin"
        self.game.mkdir()
        self.out.mkdir()
        self.cache = self.game / "CMakeCache.txt"
        self.objects = {module: [self.out / f"{module}.o"] for module in darwin_plans.MODULES}
        self.run_logged = self.enterContext(patch.object(darwin_plans, "run_logged"))
        self.check = self.enterContext(patch.object(darwin_plans, "check"))
        self.git_status = self.enterContext(patch.object(
            darwin_plans.subprocess, "run", return_value=subprocess.CompletedProcess([], 0, stdout=""),
        ))
        self.enterContext(redirect_stdout(io.StringIO()))

    def write_cache(self, version, engine):
        self.cache.write_text(f"XG_VERSION:STRING={version}\nXG_ENGINE:STRING={engine}\n",
                              encoding="utf-8")

    def assert_rejected(self):
        with self.assertRaises(SystemExit) as error:
            darwin_plans.write(self.objects, self.out, self.game)
        self.assertIn(str(self.game), error.exception.code)
        self.run_logged.assert_not_called()
        self.git_status.assert_not_called()
        self.check.assert_not_called()

    def test_missing_cache(self):
        self.assert_rejected()

    def test_jp_cache(self):
        self.write_cache("JP", "original")
        self.assert_rejected()

    def test_non_original_cache(self):
        self.write_cache("US", "enhanced")
        self.assert_rejected()

    def assert_refresh_status(self, status):
        self.write_cache("US", "original")
        self.check.return_value = status
        self.assertEqual(darwin_plans.write(self.objects, self.out, self.game), status)
        self.assertEqual([call.args[0] for call in self.run_logged.call_args_list], [
            ["cmake", "--build", str(self.game), "--target", "xenogears"],
            [sys.executable, str(darwin_plans.META.parent / "prepare.py"), str(self.game), str(self.out)],
        ])
        self.git_status.assert_called_once_with(
            ["git", "status", "--short", "--", str(darwin_plans.META)],
            cwd=darwin_plans.ROOT, capture_output=True, text=True,
        )
        self.check.assert_called_once_with(self.objects, self.out)

    def test_refresh_passes_check(self):
        self.assert_refresh_status(0)

    def test_refresh_propagates_check_failure(self):
        self.assert_refresh_status(1)


if __name__ == "__main__":
    unittest.main()
