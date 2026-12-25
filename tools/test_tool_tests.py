#!/usr/bin/env python3
"""tools/tool_tests.py: its manifest check and its runner, on a stand-in tools folder and manifest under
TMPDIR (stand-in tests that pass, fail, say they skipped, or need what is not here). No build or disc."""

import contextlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import build_lock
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

    def test_check_reports_all_problems(self):
        (self.tools / "test_fail.py").unlink()
        self.manifest.write_text(MANIFEST.replace('file = "test_ok.py"', 'file = "test_ok.py"\nneeds = ["discs"]'))
        stdout = io.StringIO()
        with (mock.patch.object(T, "TOOLS", self.tools),
              mock.patch.object(T, "MANIFEST", self.manifest),
              mock.patch.object(sys, "argv", ["tool_tests.py", "--check"]),
              contextlib.redirect_stdout(stdout)):
            code = T.main()

        self.assertEqual(code, 2)
        lines = stdout.getvalue().splitlines()
        self.assertCountEqual([line.strip() for line in lines[:-1]], [
            "test_fail (test_fail.py): no tools/test_fail.py (an entry of a file that is gone, or one to mark private)",
            "test_ok (test_ok.py): unknown need(s) discs",
        ])
        self.assertTrue(lines[-1].startswith("tool-manifest: "), lines[-1])
        self.assertTrue(lines[-1].endswith("2 problem(s)"), lines[-1])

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
        extra = '[[test]]\nfile = "test_gone.py"\nname = "stale_registration"\nrun = "tool-tests"\n'
        problems = self.problems(extra)
        self.assertEqual(len(problems), 1)
        self.assertIn("stale_registration", problems[0])
        self.assertIn("test_gone.py", problems[0])
        self.assertNotIn("test_ok.py", problems[0])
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
        self.assertEqual(T.ci_list(text), ["beetle", "build_release", "pc_link"])

    def test_ci_loop_requires_python(self):
        text = ('for t in a b \\\n'
                '         c; do\n'
                '  echo "::group::tools/test_$t.py"\n'
                '  echo "::endgroup::"\n'
                'done\n')
        self.assertIsNone(T.ci_list(text))
        self.assertIsNone(T.ci_list(text + 'python3 "tools/test_$t.py"\n'))

    def test_ci_loop_accepts_python_invocation(self):
        for command in ('python3 "tools/test_$t.py"', 'python3 tools/test_$t.py', 'python tools/test_$t.py'):
            with self.subTest(command=command):
                text = ('for t in a b \\\n'
                        '         c; do\n'
                        '  echo "::group::tools/test_$t.py"\n'
                        f'  {command} || rc=1\n'
                        '  echo "::endgroup::"\n'
                        'done\n')
                self.assertEqual(T.ci_list(text), ["a", "b", "c"])

    def test_repeated_tokens_in_continued_ci_loop(self):
        workflow = self.tools / T.CI[0]
        workflow.parent.mkdir(parents=True)
        entries = T.load(self.manifest)
        for entry in entries:
            if entry["file"] in {"test_ok.py", "test_fail.py"}:
                entry["ci"] = True

        loop = ('for t in ok \\\n'
                '  {tokens}; do\n'
                '  python3 "tools/test_$t.py"\n'
                'done\n')
        workflow.write_text(loop.format(tokens="ok fail"))
        self.assertEqual(T.check(entries, self.tools), [
            f"{T.display(workflow.resolve())}: duplicate token 'ok' in the public CI tool-test loop",
        ])

        workflow.write_text(loop.format(tokens="fail"))
        self.assertEqual(T.check(entries, self.tools), [])

    def test_ci_markers_must_be_booleans(self):
        workflow = self.tools / T.CI[0]
        workflow.parent.mkdir(parents=True)
        workflow.write_text('for t in ok; do\n  python3 "tools/test_$t.py"\ndone\n')
        manifest = MANIFEST.replace('file = "test_fail.py"', 'file = "test_fail.py"\nci = false')
        self.manifest.write_text(manifest.replace('file = "test_ok.py"', 'file = "test_ok.py"\nci = "false"'))
        self.assertEqual(T.check(T.load(self.manifest), self.tools), [
            "test_ok (test_ok.py): ci is 'false', not true or false",
            "test_ok.py: the public CI runs it, but its entry is not marked ci",
        ])

        self.manifest.write_text(manifest.replace('file = "test_ok.py"', 'file = "test_ok.py"\nci = true'))
        self.assertEqual(T.check(T.load(self.manifest), self.tools), [])

    def test_development_layout_requires_port_ci_template(self):
        private_list = self.tools / "publish" / "paths-private.txt"
        private_list.parent.mkdir()
        private_list.write_text("tools/test_fail.py\n")
        entries = T.load(self.manifest)
        for entry in entries:
            if entry["file"] == "test_fail.py":
                entry["private"] = True
            if entry["file"] == "test_ok.py":
                entry["ci"] = True

        workflow_text = 'for t in ok; do\n  python3 "tools/test_$t.py"\ndone\n'
        diagnostic = ("tools/publish/repo-port/.github/workflows/ci.yml: missing template; "
                      "cannot compare the public CI tool-test loop without it")
        self.assertEqual(T.check(entries, self.tools), [diagnostic])

        public_workflow = self.tools.parent / ".github" / "workflows" / "ci.yml"
        public_workflow.parent.mkdir(parents=True)
        public_workflow.write_text(workflow_text)
        self.assertEqual(T.check(entries, self.tools), [diagnostic])
        public_workflow.unlink()

        template = self.tools / "publish/repo-port/.github/workflows/ci.yml"
        template.parent.mkdir(parents=True)
        template.write_text(workflow_text)
        self.assertEqual(T.check(entries, self.tools), [])

    def test_standalone_layout_does_not_require_ci_workflow(self):
        entries = T.load(self.manifest)
        next(entry for entry in entries if entry["file"] == "test_ok.py")["ci"] = True
        self.assertEqual(T.check(entries, self.tools), [])

    def test_ci_marker_requires_the_python_filename(self):
        workflow = self.tools / T.CI[0]
        workflow.parent.mkdir(parents=True)
        workflow.write_text('for t in ok; do\n  python3 "tools/test_$t.py"\ndone\n')

        self.manifest.write_text(MANIFEST.replace('file = "test_ok.py"', 'file = "test_ok.py"\nci = true'))
        self.assertEqual(T.check(T.load(self.manifest), self.tools), [])

        (self.tools / "test_ok.py").rename(self.tools / "test_ok.sh")
        self.manifest.write_text(MANIFEST.replace('file = "test_ok.py"', 'file = "test_ok.sh"\nci = true'))
        self.assertEqual(T.check(T.load(self.manifest), self.tools), [
            "test_ok (test_ok.sh): the public CI loop only runs tools/test_<name>.py, "
            "so the ci marker cannot apply",
            "test_ok.py: the public CI runs it, but its entry is not marked ci",
        ])

    def test_ci_entry_without_file(self):
        workflow = self.tools / T.CI[0]
        workflow.parent.mkdir(parents=True)
        workflow.write_text('      - name: Tool tests\n        run: |\n'
                            '          for t in ok; do\n'
                            '            python3 "tools/test_$t.py" || rc=1\n'
                            '          done\n')
        self.manifest.write_text(MANIFEST.replace('file = "test_ok.py"', 'file = "test_ok.py"\nci = true')
                                 + '[[test]]\nname = "missing_file"\nrun = "tool-tests"\nci = true\n')
        diagnostic = "missing_file (): file is not a tools/test_*.py|test_*.sh|check_*.py name"
        expected = [
            diagnostic,
            "missing_file (): the public CI loop only runs tools/test_<name>.py, so the ci marker cannot apply",
            "missing_file (): tools/gates.sh runs it too: give it that run, not tool-tests",
            "missing_file (): tools/port_tests.py runs it too: give it that run, not tool-tests",
        ]
        self.assertEqual(T.check(T.load(self.manifest), self.tools), expected)

        stdout = io.StringIO()
        with (mock.patch.object(T, "TOOLS", self.tools),
              mock.patch.object(T, "MANIFEST", self.manifest),
              mock.patch.object(sys, "argv", ["tool_tests.py", "--check"]),
              contextlib.redirect_stdout(stdout)):
            code = T.main()

        self.assertEqual(code, len(expected))
        self.assertEqual([line.strip() for line in stdout.getvalue().splitlines()[:-1]], expected)

    def test_gpu_entries_cannot_join_parallel_groups(self):
        self.manifest.write_text(MANIFEST.replace('needs = ["gpu", "build"]',
                                                  'needs = ["gpu", "build"]\nparallel_group = "group"'))
        self.assertEqual(T.check(T.load(self.manifest), self.tools), [
            "test_gpu (test_gpu.py): parallel_group needs a name and a CPU-only tool-tests entry",
        ])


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

    def test_child_timeout(self):
        (self.tools / "test_sleep.py").write_text("import time\ntime.sleep(5)\n")
        self.manifest.write_text("""\
[[test]]
file = "test_sleep.py"
run = "tool-tests"
timeout = 1

[[test]]
file = "test_ok.py"
run = "tool-tests"
""")

        code, lines = self.main()

        self.assertEqual(code, 1, lines)
        rows = [line.split(maxsplit=2) for line in lines[1:-1]]
        self.assertEqual([row[:2] for row in rows], [["FAIL", "test_sleep"], ["ok", "test_ok"]])
        log = Path(self.tmp.name) / "out" / "test_sleep.log"
        self.assertEqual(rows[0][2], f"exit timeout: (no output) (log {T.display(log)})")
        self.assertTrue(log.is_file(), log)

    def test_cli_failure_counts_do_not_wrap(self):
        driver = """
import sys
from pathlib import Path
from unittest import mock

tools, count, *args = sys.argv[1:]
sys.path.insert(0, tools)
import tool_tests as T

count = int(count)
entries = [{"name": f"synthetic_{i}", "run": "tool-tests"} for i in range(count)]
with (mock.patch.object(T, "load", return_value=entries),
      mock.patch.object(T, "check", return_value=["synthetic problem"] * count),
      mock.patch.object(T, "verdict", return_value=("FAIL", "synthetic failure")),
      mock.patch.object(T, "OUT", Path.cwd() / "out"),
      mock.patch.object(sys, "argv", ["tool_tests.py", *args])):
    sys.exit(T.main())
"""
        for count in (256, 3):
            for args, summary in ((["--check"], f"{count} problem(s)"), ([], f", {count} failed,")):
                with self.subTest(count=count, args=args):
                    child = subprocess.run([sys.executable, "-B", "-c", driver, str(T.TOOLS), str(count), *args],
                                           cwd=self.tmp.name, capture_output=True, text=True)
                    lines = child.stdout.splitlines()
                    self.assertTrue(lines, child.stderr)
                    self.assertIn(summary, lines[-1])
                    if count == 256:
                        self.assertIn(child.returncode, range(1, 256), child.stderr)
                    else:
                        self.assertEqual(child.returncode, count, child.stderr)

    def test_missing_script_visibility(self):
        entry = {"file": "test_missing.py", "name": "test_missing", "run": "tool-tests"}
        with mock.patch.object(T, "load", return_value=[entry]):
            code, lines = self.main()
            self.assertEqual(lines[1].split(maxsplit=2), ["FAIL", "test_missing", "missing tools/test_missing.py"])
            self.assertEqual(code, 1)

            entry["private"] = True
            code, lines = self.main()
            self.assertEqual(lines[1].split(maxsplit=2)[:2], ["skip", "test_missing"])
            self.assertEqual(code, 0)

    def test_scratch_with_a_space_is_one_argument(self):
        # The runner passes a list to subprocess.run without a shell, so a spaced scratch path stays one argv entry.
        out = Path(self.tmp.name) / "out dir"
        self.manifest.write_text(MANIFEST.replace('args = ["--scratch", "x", "{scratch}"]',
                                                  'args = ["--scratch", "x", "{scratch}/run", "tail"]'))
        (self.tools / "test_args.py").write_text("import json, sys; print(json.dumps(sys.argv[1:]))\n")
        stdout = io.StringIO()
        with mock.patch.object(T, "TOOLS", self.tools), mock.patch.object(T, "MANIFEST", self.manifest), \
                mock.patch.object(T, "OUT", out), \
                mock.patch.object(sys, "argv", ["tool_tests.py", "-k", "test_args"]), \
                contextlib.redirect_stdout(stdout):
            code = T.main()

        self.assertEqual(code, 0, stdout.getvalue())
        logged = json.loads((out / "test_args.log").read_text())
        self.assertEqual(logged, ["--scratch", "x", f"{out}/scratch/test_args/run", "tail"])
        self.assertTrue((out / "scratch" / "test_args").is_dir())

    def test_a_filter(self):
        self.assertEqual(self.main("-k", "test_ok")[0], 0)
        code, lines = self.main("-k", "nothing-of-that-name")
        self.assertEqual(code, 1)
        self.assertTrue(lines[-1].endswith("-k 'nothing-of-that-name' ran nothing"), lines[-1])
        code, lines = self.main("-k", "quiet")
        self.assertEqual(code, 1)

    def test_changed_runs_the_entries_the_change_affects(self):
        with mock.patch.object(T.changed, "changed_files", side_effect=lambda base: [base]), \
                mock.patch.object(T.changed, "tool_tests", side_effect=lambda files: self.affected.get(files[0], {})):
            self.affected = {"main": {"test_ok": "tools/ok.py", "test_args": "tools/args.py"}}
            code, lines = self.main("--changed", "main")
            self.assertEqual((code, [line.split()[:2] for line in lines[1:-1]]), (0, [["ok", "test_ok"], ["ok", "test_args"]]))
            code, lines = self.main("--changed", "main", "-k", "args", "--list")
            self.assertEqual((code, [line.split()[0] for line in lines]), (0, ["test_args"]))
            self.assertEqual(self.main("--changed", "HEAD~1"),
                             (0, ["tool-tests: skipped: no entry depends on a file changed since HEAD~1"]))

    def test_list_filter(self):
        self.manifest.write_text(
            MANIFEST.replace('file = "test_args.py"', 'file = "test_args.py"\nname = "inventory_args"')
                    .replace('file = "test_gpu.py"', 'file = "test_gpu.py"\nname = "inventory_gpu"')
                    .replace('file = "test_deps.py"', 'file = "test_deps.py"\nname = "inventory_gate"')
        )
        build = Path(self.tmp.name) / "none"
        with (mock.patch.object(T, "missing_needs") as missing_needs,
              mock.patch.object(T, "folder_lock") as folder_lock,
              mock.patch.object(T.subprocess, "run") as run):
            code, lines = self.main("--list", "-k", "inventory_", "--no-gpu", "--build", str(build))

        self.assertEqual(code, 0)
        self.assertEqual([" ".join(line.split()) for line in lines], [
            "inventory_args test_args.py --scratch x {scratch}",
            "inventory_gpu test_gpu.py [needs gpu, build]",
        ])
        missing_needs.assert_not_called()
        folder_lock.assert_not_called()
        run.assert_not_called()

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

    def test_known_failure_with_passing_entry(self):
        # A known failure alone must not fail the run when nothing failed unexpectedly.
        self.manifest.write_text('[[test]]\nfile = "test_ok.py"\nrun = "tool-tests"\n'
                                 '[[test]]\nfile = "test_known.py"\nrun = "tool-tests"\n'
                                 'known = "tracked elsewhere"\n')
        code, lines = self.main()

        self.assertEqual(code, 0)
        rows = [line.split(maxsplit=2) for line in lines[1:-1]]
        self.assertEqual([row[:2] for row in rows], [["ok", "test_ok"], ["known", "test_known"]])
        self.assertIn("all good", rows[0][2])
        self.assertIn("tracked elsewhere: exit 2: still broken", rows[1][2])
        self.assertEqual(lines[-1], "tool-tests: 2 run, 1 ok, 0 failed, 1 known, 0 skipped; 0 run by a gate or the "
                                    "port tests, 0 waived")

    def test_passing_known_entry(self):
        # A known-marked entry whose child now exits zero is ok, with a note to drop the stale mark.
        self.manifest.write_text('[[test]]\nfile = "test_ok.py"\nrun = "tool-tests"\n'
                                 '[[test]]\nname = "recovered_known"\nfile = "test_ok.py"\nrun = "tool-tests"\n'
                                 'known = "tracked elsewhere"\n')
        code, lines = self.main()

        self.assertEqual(code, 0)
        rows = [line.split(maxsplit=2) for line in lines[1:-1]]
        self.assertEqual([row[:2] for row in rows], [["ok", "test_ok"], ["ok", "recovered_known"]])
        self.assertIn("all good", rows[0][2])
        self.assertNotIn("marked known", rows[0][2])
        self.assertIn("all good", rows[1][2])
        self.assertIn("(marked known: it passes now, drop the mark)", rows[1][2])
        self.assertEqual(lines[-1], "tool-tests: 2 run, 2 ok, 0 failed, 0 known, 0 skipped; 0 run by a gate or the "
                                    "port tests, 0 waived")

    def test_shared_script_keeps_named_logs(self):
        self.manifest.write_text("""\
[[test]]
file = "test_ok.py"
name = "shared_first"
run = "tool-tests"
args = ["first-marker"]

[[test]]
file = "test_ok.py"
name = "shared_second"
run = "tool-tests"
args = ["second-marker"]
""")
        (self.tools / "test_ok.py").write_text("import sys\nmarker, = sys.argv[1:]\nprint(marker)\n")
        out = Path(self.tmp.name) / "out"

        code, lines = self.main()

        self.assertEqual(code, 0, lines)
        rows = lines[1:-1]
        self.assertEqual(len(rows), 2, lines)
        self.assertRegex(rows[0], r"^\s*ok\s+shared_first\s+first-marker \(\d+\.\d+s\)$")
        self.assertRegex(rows[1], r"^\s*ok\s+shared_second\s+second-marker \(\d+\.\d+s\)$")
        first_log = out / "shared_first.log"
        second_log = out / "shared_second.log"
        self.assertCountEqual(out.rglob("*.log"), [first_log, second_log])
        self.assertEqual(first_log.read_bytes(), b"first-marker\n")
        self.assertEqual(second_log.read_bytes(), b"second-marker\n")

    def test_the_check_option(self):
        code, lines = self.main("--check")
        self.assertEqual(code, 0, lines)

    def test_check_rejects_cross_file_effective_name_collision(self):
        self.manifest.write_text(
            MANIFEST.replace('file = "test_fail.py"', 'file = "test_fail.py"\nname = "test_ok"')
        )
        code, lines = self.main("--check")

        self.assertEqual(code, 1, lines)
        self.assertTrue(any("test_ok (test_fail.py)" in line and "a second entry of this name" in line
                            for line in lines), lines)

    def test_child_lock_environment(self):
        root = Path(self.tmp.name).resolve()
        inherited = str(root / "inherited")
        build = root / "build"
        build.mkdir()
        (build / "CMakeCache.txt").touch()
        self.manifest.write_text("""\
[[test]]
file = "test_lock_env.py"
run = "tool-tests"
needs = ["build"]
targets = ["fixture"]
""")
        (self.tools / "test_lock_env.py").write_text("""\
import json
import os

print(json.dumps([os.environ["XG_BUILD_LOCKS"], os.environ["XG_TEST_LOCK_SENTINEL"]]))
""")
        real_run = subprocess.run
        prebuild_envs = []

        def run(argv, **kwargs):
            if argv[0] == "cmake":
                self.assertEqual(argv, ["cmake", "--build", str(build), "--target", "fixture"])
                prebuild_envs.append(dict(kwargs["env"]))
                return subprocess.CompletedProcess(argv, 0, stdout="")
            return real_run(argv, **kwargs)

        sentinel = "inherited by both processes"
        with (mock.patch.dict("os.environ", {"XG_BUILD_LOCKS": inherited,
                                             "XG_TEST_LOCK_SENTINEL": sentinel}),
              mock.patch.object(T.subprocess, "run", side_effect=run)):
            code, lines = self.main("--build", str(build))
            self.assertEqual(os.environ["XG_BUILD_LOCKS"], inherited)

        self.assertEqual(code, 0, lines)
        self.assertEqual([line.split()[:2] for line in lines[1:-1]], [["ok", "test_lock_env"]])
        self.assertEqual(len(prebuild_envs), 1)
        prebuild_env = prebuild_envs[0]
        child_locks, child_sentinel = json.loads((root / "out" / "test_lock_env.log").read_text())
        for process, locks, value in (
            ("prebuild", prebuild_env["XG_BUILD_LOCKS"], prebuild_env["XG_TEST_LOCK_SENTINEL"]),
            ("child", child_locks, child_sentinel),
        ):
            with self.subTest(process=process):
                self.assertIn(inherited, locks.split(os.pathsep))
                self.assertIn(str(build), locks.split(os.pathsep))
                self.assertEqual(value, sentinel)
        with (build / build_lock.LOCK_NAME).open("r+") as handle:
            self.assertTrue(build_lock._try(handle), "runner retained the build folder lock")

    def test_parallel_group_shares_budget_and_reports_in_order(self):
        root = Path(self.tmp.name)
        for build in (root / "us", root / "jp"):
            build.mkdir()
            (build / "CMakeCache.txt").touch()
        self.manifest.write_text("""\
[[test]]
file = "test_ok.py"
run = "tool-tests"
needs = ["build"]
parallel_group = "regional"
args = ["us"]
[[test]]
file = "test_ok.py"
name = "test_fail"
run = "tool-tests"
needs = ["build-jp"]
parallel_group = "regional"
args = ["jp"]
""")
        (self.tools / "test_ok.py").write_text("""\
import os
import sys
import time
from pathlib import Path

assert (os.environ["XG_YIELD_JOBS"], os.environ["CMAKE_BUILD_PARALLEL_LEVEL"], os.environ["MAKEFLAGS"]) == (
    "2", "2", "-j2")
region = sys.argv[1]
peer = {"us": "jp", "jp": "us"}[region]
root = Path(__file__).parent
(root / region).touch()
deadline = time.monotonic() + 5
while not (root / peer).is_file():
    if time.monotonic() >= deadline:
        sys.exit("parallel fixture did not start its peer")
    time.sleep(0.01)
print("both started")
sys.exit(int(region == "jp"))
""")
        with mock.patch.dict("os.environ", {"XG_YIELD_JOBS": "4"}):
            code, lines = self.main("--build", str(root / "us"), "--build-jp", str(root / "jp"))
        self.assertEqual(code, 1, lines)
        self.assertEqual([line.split()[:2] for line in lines[1:-1]], [["ok", "test_ok"], ["FAIL", "test_fail"]])
        self.assertIn("exit 1: both started", lines[2])

    def test_an_aliased_build_folder_runs_the_group_in_order(self):
        entries = [{"name": region, "needs": [need], "parallel_group": "regional"}
                   for region, need in (("us", "build"), ("jp", "build-jp"))]
        from argparse import Namespace
        args = Namespace(build=self.tools, build_jp=self.tools)
        with (mock.patch.dict("os.environ", {"XG_YIELD_JOBS": "4"}),
              mock.patch.object(T, "ThreadPoolExecutor") as pool,
              mock.patch.object(T, "verdict", return_value=("ok", "done")) as verdict):
            self.assertEqual(list(T.run_groups(entries, args)), [(e, ("ok", "done")) for e in entries])
        pool.assert_not_called()
        self.assertEqual(verdict.call_args_list, [mock.call(e, args) for e in entries])


if __name__ == "__main__":
    unittest.main()
