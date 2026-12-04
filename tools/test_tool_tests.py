#!/usr/bin/env python3
"""tools/tool_tests.py: its manifest check and its runner, on a stand-in tools folder and manifest under
TMPDIR (stand-in tests that pass, fail, say they skipped, or need what is not here). No build or disc."""

import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import tool_tests as T

GATES = """#!/usr/bin/env bash
gate deps-tests "$PY" tools/test_deps.py
"""
PORT_TESTS = """self.run("battle-speed", Path(sys.executable), ROOT / "tools" / "test_battle_speed.py")\n"""
TESTS = {
    "test_ok.py": "print('all good')",
    "test_fail.py": "print('it broke'); raise SystemExit(1)",
    "test_quiet.py": "print('test_quiet: skipped: nothing to test here')",
    "test_known.py": "print('still broken'); raise SystemExit(2)",
    "test_args.py": "import sys; print(' '.join(sys.argv[1:])); raise SystemExit(sys.argv[2] != 'x')",
    "test_gpu.py": "print('drew')",
    "test_deps.py": "",
    "test_battle_speed.py": "",
    "check_waived.py": "",
}
MANIFEST = """
[[test]]
file = "test_ok.py"
run = "tool-tests"
[[test]]
file = "test_fail.py"
run = "tool-tests"
[[test]]
file = "test_quiet.py"
run = "tool-tests"
[[test]]
file = "test_known.py"
run = "tool-tests"
known = "tracked elsewhere"
[[test]]
file = "test_args.py"
run = "tool-tests"
args = ["--scratch", "x", "{scratch}"]
[[test]]
file = "test_gpu.py"
run = "tool-tests"
needs = ["gpu", "build"]
[[test]]
file = "test_deps.py"
run = "gate:deps-tests"
[[test]]
file = "test_battle_speed.py"
run = "port-tests:battle-speed"
[[test]]
file = "check_waived.py"
run = "waived"
why = "a release step's check"
"""


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.tools = Path(self.tmp.name) / "tools"
        self.tools.mkdir()
        (self.tools / "gates.sh").write_text(GATES)
        (self.tools / "port_tests.py").write_text(PORT_TESTS)
        for name, body in TESTS.items():
            (self.tools / name).write_text(body + "\n")
        self.manifest = self.tools / "tool_tests.toml"
        self.manifest.write_text(MANIFEST)


class Check(Base):
    def problems(self, extra: str = "", drop: str = "") -> list[str]:
        self.manifest.write_text(MANIFEST.replace(drop, "") + extra)
        return T.check(T.load(self.manifest), self.tools)

    def test_whole(self):
        self.assertEqual(self.problems(), [])

    def test_load_names(self):
        self.manifest.write_text("""
[[test]]
file = "test_ok.py"
run = "tool-tests"

[[test]]
file = "test_ok.py"
run = "tool-tests"
name = "test_ok_variant"
""")
        self.assertEqual([entry["name"] for entry in T.load(self.manifest)], ["test_ok", "test_ok_variant"])

    def test_a_file_without_an_entry(self):
        (self.tools / "check_new.py").touch()
        self.assertEqual(self.problems(), ["tools/check_new.py: in no entry of tool_tests.toml (say what runs it, "
                                           "or waive it with why)"])

    def test_an_entry_without_its_file_unless_private(self):
        extra = '[[test]]\nfile = "test_gone.py"\nrun = "tool-tests"\n'
        self.assertEqual(len(self.problems(extra)), 1)
        self.assertEqual(self.problems(extra + "private = true\n"), [])

    def test_wiring_that_is_not_true(self):
        wrong = MANIFEST.replace('run = "gate:deps-tests"', 'run = "gate:dep-tests"') \
                        .replace('run = "port-tests:battle-speed"', 'run = "tool-tests"') \
                        .replace('why = "a release step\'s check"', "")
        self.manifest.write_text(wrong + '[[test]]\nfile = "test_ok.py"\nname = "test_ok"\nrun = "tool-tests"\n'
                                 'needs = ["discs"]\n')
        got = T.check(T.load(self.manifest), self.tools)
        self.assertEqual(sorted(got), sorted([
            "test_deps (test_deps.py): tools/gates.sh has no gate dep-tests",
            "test_battle_speed (test_battle_speed.py): tools/port_tests.py runs it too: give it that run, "
            "not tool-tests",
            "check_waived (check_waived.py): waived without a why",
            "test_ok (test_ok.py): a second entry of this name",
            "test_ok (test_ok.py): unknown need(s) discs",
        ]))

    def test_the_ci_loop_is_read(self):
        text = ("      - name: Tool tests\n        run: |\n          rc=0\n"
                "          for t in beetle build_release \\\n                   pc_link; do\n"
                "            echo \"::group::tools/test_$t.py\"\n            python3 \"tools/test_$t.py\" || rc=1\n")
        self.assertEqual(T.ci_list(text), {"beetle", "build_release", "pc_link"})


class Runner(Base):
    def main(self, *argv) -> tuple[int, list[str]]:
        out = Path(self.tmp.name) / "out"
        stdout = io.StringIO()
        with mock.patch.object(T, "TOOLS", self.tools), mock.patch.object(T, "MANIFEST", self.manifest), \
                mock.patch.object(T, "OUT", out), mock.patch.object(sys, "argv", ["tool_tests.py", *argv]), \
                contextlib.redirect_stdout(stdout):
            code = T.main()
        return code, stdout.getvalue().splitlines()

    def test_a_run(self):
        code, lines = self.main("--no-gpu", "--build", str(Path(self.tmp.name) / "none"))
        status = {line.split()[1]: line.split()[0] for line in lines[1:-1]}
        self.assertEqual(status, {"test_ok": "ok", "test_fail": "FAIL", "test_quiet": "skip", "test_known": "known",
                                  "test_args": "ok", "test_gpu": "skip"})
        self.assertEqual(code, 1)  # the one failure; known and skipped fail nothing
        self.assertIn("needs: --no-gpu; no configured build in", next(x for x in lines if "test_gpu" in x))
        self.assertIn("test_quiet: skipped: nothing to test here", next(x for x in lines if "test_quiet" in x))
        self.assertIn("tracked elsewhere: exit 2: still broken", next(x for x in lines if "test_known" in x))
        args = (Path(self.tmp.name) / "out" / "test_args.log").read_text().split()
        self.assertEqual(args[:2], ["--scratch", "x"])
        self.assertTrue(args[2].endswith("/out/scratch/test_args"), args)
        self.assertEqual(lines[-1], "tool-tests: 4 run, 2 ok, 1 failed, 1 known, 2 skipped; 2 run by a gate or the "
                                    "port tests, 1 waived")

    def test_a_filter(self):
        self.assertEqual(self.main("-k", "test_ok")[0], 0)
        code, lines = self.main("-k", "nothing-of-that-name")
        self.assertEqual(code, 1)
        self.assertTrue(lines[-1].endswith("-k 'nothing-of-that-name' ran nothing"), lines[-1])
        code, lines = self.main("-k", "quiet")
        self.assertEqual(code, 1)

    def test_filtered_failure_with_blocked_entry(self):
        self.manifest.write_text(
            MANIFEST.replace('file = "test_fail.py"', 'file = "test_fail.py"\nname = "selected_fail"')
                    .replace('file = "test_gpu.py"', 'file = "test_gpu.py"\nname = "selected_gpu"')
        )
        root = Path(self.tmp.name)
        build = root / "none"
        out = root / "out"
        log = out / "selected_fail.log"
        # The runnable test_ok fixture is outside the selection.
        code, lines = self.main("-k", "selected_", "--no-gpu", "--build", str(build))

        self.assertEqual(code, 1)
        self.assertEqual([line.split(maxsplit=2) for line in lines[1:-1]], [
            ["FAIL", "selected_fail", f"exit 1: it broke (log {T.display(log)})"],
            ["skip", "selected_gpu", f"needs: --no-gpu; no configured build in {T.display(build.resolve())}"],
        ])
        self.assertEqual(list(out.rglob("*.log")), [log])
        self.assertEqual(log.read_text(), "it broke\n")
        self.assertEqual(lines[-1], "tool-tests: 1 run, 0 ok, 1 failed, 0 known, 1 skipped; 2 run by a gate or the "
                                    "port tests, 1 waived")

    def test_the_check_option(self):
        code, lines = self.main("--check")
        self.assertEqual(code, 0, lines)


if __name__ == "__main__":
    unittest.main()
