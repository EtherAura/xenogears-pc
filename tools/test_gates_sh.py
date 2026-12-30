#!/usr/bin/env python3
"""tools/gates.sh's verdicts and tools/build_lock.py's command line, without a build, disc or game.

gates.sh's own matches(), want(), record(), skip() and gate(), and its parsing of --only and --require,
are taken from the script unchanged and run by bash over stand-in tools: a skipped gate reads skip and is
counted, never ok; a required gate that skips fails; a tool that says "<tool>: skipped: <why>" is a skip;
--only runs the gates it names, with or without their -us/-jp, and its patterns are never file names.
The state gates' builds (pie_builds) are position-independent, built only for a state gate that runs and
never where address randomisation is off: the gates then skip (a required one fails). They fail when one
of the builds does not link.
The executable of four parts (four-part, payload-four-part, four-part-start, state-compat-four-part) is built
only for a run that names one of those gates. Only a build that holds every part can be audited or started.
The save-state check also needs a position-independent executable and takes state-compat's options.
build_lock.py (gates.sh's locked()) runs a command holding a folder's lock, waits for another holder,
passes the command's exit status on, and lets a command it runs take the same folder again.
"""

import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parent.parent
GATES = ROOT / "tools" / "gates.sh"
LOCK = ROOT / "tools" / "build_lock.py"
FUNCS = ("matches", "want", "opted_in", "record", "skip", "gate", "locked", "configure_default", "no_build",
         "four_part_check", "state_corpora", "state_aslr", "state_compat_args",
         "pie_build", "pie_builds", "pie_unready")


def gates_parts() -> str:
    text = GATES.read_text()
    parse = re.search(r"(?ms)^read -ra ONLY_LIST .*?^REQUIRE=\"\$\{REQUIRE_LIST\[\*\]\}\"$", text)
    asked = re.search(r"(?m)^read -ra ASKED_LIST .*$", text)
    assert parse and asked, "gates.sh: the --only/--require parsing block moved"
    funcs = []
    for f in FUNCS:
        m = re.search(rf"(?ms)^{f}\(\) \{{$.*?^\}}$", text)
        assert m, f"gates.sh: no {f}()"
        funcs.append(m.group(0))
    return "\n".join([asked.group(0), parse.group(0), *funcs])


class GatesLauncherCli(unittest.TestCase):
    def parser_script(self) -> str:
        parser = re.search(r"(?ms)^NINJA=1\n.*?(?=^# The lists as words)", GATES.read_text())
        self.assertIsNotNone(parser, "gates.sh: the argument parser moved")
        return '\n'.join(["set -uo pipefail", parser.group(0), 'echo "state history: $STATE_HISTORY"'])

    def test_help_aliases(self):
        script = self.parser_script()
        for arg in ("-h", "--help"):
            with self.subTest(arg=arg):
                p = subprocess.run(["bash", "-c", script, str(GATES), arg], cwd=ROOT,
                                   capture_output=True, timeout=30)
                self.assertEqual(p.returncode, 0)
                self.assertEqual(p.stderr, b"")
                self.assertIn(b"Run every gate the PC port keeps green, for US and JP, and print one summary.",
                              p.stdout)
                self.assertIn(b"tools/gates.sh --only check_bss,hostcheck", p.stdout)
                self.assertIn(b"--require state-compat,port-tests  # these must run: a skip of one fails",
                              p.stdout)
                self.assertIn(b"--state-history latest", p.stdout)
                self.assertIn(b"four-part-start", p.stdout)
                self.assertIn(b"state-compat-four-part", p.stdout)
                self.assertIn(b"--only 'state-*'", p.stdout)
                self.assertNotIn(b"state history:", p.stdout)

    def test_state_history_is_all_unless_explicitly_scoped(self):
        for args, mode in (([], "all"), (["--state-history", "latest"], "latest"),
                           (["--state-history=representative"], "representative")):
            with self.subTest(args=args):
                p = subprocess.run(["bash", "-c", self.parser_script(), str(GATES), *args], cwd=ROOT,
                                   capture_output=True, text=True, timeout=30)
                self.assertEqual((p.returncode, p.stdout, p.stderr), (0, f"state history: {mode}\n", ""))

    SAYS = ("gates.sh: only what changed since {0} can affect: {1}\n"
            "gates.sh: tools/changed.py {0} says why, and what is left to the nightly run\n")

    def changed(self, affected: str, *args: str, exits: int = 0) -> tuple[int, str]:
        """The parser with --changed and a stand-in tools/changed.py that prints `affected`: what the run then is."""
        with tempfile.TemporaryDirectory() as tmp:
            stand_in = Path(tmp) / "python"
            stand_in.write_text(f"#!/bin/sh\necho \"$*\" >&2\necho {shlex.quote(affected)}\nexit {exits}\n")
            stand_in.chmod(0o755)
            script = "\n".join([f"PY={shlex.quote(str(stand_in))}", self.parser_script(),
                                'echo "only:$(printf " %s" $ONLY) asked: ${ASKED_LIST[*]} runners: ${changed[*]}"'])
            p = subprocess.run(["bash", "-c", script, str(GATES), *args], cwd=ROOT, capture_output=True, text=True,
                               timeout=30)
            self.asked_for = p.stderr
            return p.returncode, p.stdout

    def test_changed_runs_what_the_change_affects(self):
        self.assertEqual(self.changed("ninja port-tests", "--changed"),
                         (0, self.SAYS.format("main", "ninja port-tests") +
                          "state history: latest\nonly: ninja port-tests asked:  runners: --changed main\n"))
        self.assertEqual(self.asked_for, "tools/changed.py --gates main\n")
        # what --only names comes on top, and only that must be a gate that runs; a history asked for stays
        self.assertEqual(self.changed("ninja", "--changed=HEAD~2", "--only", "l10n", "--state-history", "all"),
                         (0, self.SAYS.format("HEAD~2", "ninja") +
                          "state history: all\nonly: l10n ninja asked: l10n runners: --changed HEAD~2\n"))
        self.assertEqual(self.asked_for, "tools/changed.py --gates HEAD~2\n")

    def test_changed_that_can_affect_everything_runs_everything(self):
        self.assertEqual(self.changed("all", "--changed", "--only", "l10n"),
                         (0, "gates.sh: every gate (tools/changed.py main says why)\nstate history: all\n"
                             "only:  asked:  runners: \n"))

    def test_changed_with_nothing_changed_ends(self):
        self.assertEqual(self.changed("", "--changed"), (0, "gates.sh: nothing changed since main\n"))
        self.assertEqual(self.changed("", "--changed", "--only", "l10n"),
                         (0, self.SAYS.format("main", "none") +
                          "state history: latest\nonly: l10n asked: l10n runners: --changed main\n"))

    def test_changed_that_cannot_tell_runs_nothing(self):
        self.assertEqual(self.changed("ninja", "--changed=nosuch", exits=1), (2, ""))

    def test_argument_errors(self):
        script = self.parser_script()
        cases = (
            ("--not-a-gate-option", b"gates.sh: unknown option --not-a-gate-option\n"),
            ("--only", b"gates.sh: --only needs a list of gates\n"),
            ("--require", b"gates.sh: --require needs a list of gates\n"),
            ("--state-history", b"gates.sh: --state-history needs all, latest or representative\n"),
            ("--state-history=bad", b"gates.sh: --state-history needs all, latest or representative\n"),
        )
        for arg, stderr in cases:
            with self.subTest(arg=arg):
                p = subprocess.run(["bash", "-c", script, str(GATES), arg], cwd=ROOT,
                                   capture_output=True, timeout=30)
                self.assertEqual(p.returncode, 2)
                self.assertEqual(p.stdout, b"")
                self.assertEqual(p.stderr, stderr)


class GatesVerdicts(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)
        # Files a pattern would expand to, were it ever expanded.
        for name in ("hostcheck-us", "aaa", "zzz"):
            (self.dir / name).touch()

    def run_gates(self, body: str, only: str = "", require: str = "", *,
                  real_footer: bool = False) -> tuple[int, list[str]]:
        footer = 'printf "%s\\n" "${summary[@]}"\necho "failed=$failed skipped=$skipped"'
        if real_footer:
            summary = re.search(r'(?ms)^echo "gates \(full outputs in .*\Z', GATES.read_text())
            self.assertIsNotNone(summary, "gates.sh: the summary heading moved")
            footer = 'ROOT="$PWD"\n' + summary.group(0)
        script = "\n".join([
            "set -uo pipefail",
            f"ONLY={only!r}", f"REQUIRE={require!r}",
            "failed=0", "skipped=0", "summary=()", "recorded=()",
            gates_parts(), body, footer])
        p = subprocess.run(["bash", "-c", script], cwd=self.dir, env={**os.environ, "OUT": str(self.dir)},
                           capture_output=True, text=True, timeout=30)
        self.assertEqual(p.stderr, "")
        return p.returncode, p.stdout.splitlines()

    def run_stubcheck(self, us_report: str | None, require: str = ""):
        jp = self.dir / "build-jp"
        us = self.dir / "build-us"
        jp.mkdir(exist_ok=True)
        us.mkdir(exist_ok=True)
        if us_report is not None:
            (us / "gen").mkdir()
            (us / "gen" / "stubs.txt").write_text(us_report)
        allow = self.dir / "allow.txt"
        allow.write_text("# No reviewed stubs in this fixture\n")
        body = shlex.join(["gate", "stubcheck", sys.executable, "-B", str(ROOT / "tools" / "stubcheck.py"),
                           "--build", str(jp), "--build", str(us), "--allow", str(allow)])
        status, out = self.run_gates(body, require=require, real_footer=True)
        rows = [line.split(None, 2) for line in out if line.startswith("  ")]
        log = (self.dir / "stubcheck.txt").read_text().splitlines()
        return status, rows, log

    def test_stubcheck_all_reports_missing(self):
        verdict = "stubcheck: skipped: no build has gen/stubs.txt"
        status, rows, log = self.run_stubcheck(None)
        self.assertEqual((status, rows), (0, [["skip", "stubcheck", verdict]]))
        for build in ("build-jp", "build-us"):
            self.assertTrue(any(f"skipped {self.dir / build}: no gen/stubs.txt" in line for line in log), log)

        status, rows, _ = self.run_stubcheck(None, require="stubcheck")
        self.assertEqual((status, rows), (1, [["FAIL", "stubcheck", f"required, but skipped: {verdict}"]]))

    def test_stubcheck_missing_jp_then_valid_us(self):
        status, rows, log = self.run_stubcheck("# xenogears-pc-link-stubs region=us engine=fixture\n")
        self.assertEqual((status, rows), (0, [
            ["ok", "stubcheck", f"stubcheck: 0 stub(s) not reviewed in {self.dir / 'allow.txt'}; checked us fixture 0"],
        ]))
        self.assertTrue(any(f"skipped {self.dir / 'build-jp'}: no gen/stubs.txt" in line for line in log), log)

    def test_stubcheck_missing_jp_then_invalid_us(self):
        status, rows, log = self.run_stubcheck("")
        report = self.dir / "build-us" / "gen" / "stubs.txt"
        self.assertEqual((status, rows), (1, [["FAIL", "stubcheck",
                                             f"stubcheck: {report}: not a tools/pc_link.py stubs.txt"]]))
        self.assertTrue(any(f"skipped {self.dir / 'build-jp'}: no gen/stubs.txt" in line for line in log), log)

    def run_tailcheck(self, us_report: str | None, require: str = ""):
        jp = self.dir / "build-jp"
        us = self.dir / "build-us"
        jp.mkdir(exist_ok=True)
        us.mkdir(exist_ok=True)
        if us_report is not None:
            (us / "gen").mkdir()
            (us / "gen" / "tails.txt").write_text(us_report)
        allow = self.dir / "allow.txt"
        allow.write_text("# No reviewed tails in this fixture\n")
        body = shlex.join(["gate", "tailcheck", sys.executable, "-B", str(ROOT / "tools" / "tailcheck.py"),
                           "--build", str(jp), "--build", str(us), "--allow", str(allow)])
        status, out = self.run_gates(body, require=require, real_footer=True)
        rows = [line.split(None, 2) for line in out if line.startswith("  ")]
        log = (self.dir / "tailcheck.txt").read_text().splitlines()
        missing = [jp, us] if us_report is None else [jp]
        notices = [f"note: skipped {build}: no gen/tails.txt (not built since tools/pc_link.py writes it)"
                   for build in missing]
        return status, rows, log, notices

    def test_tailcheck_all_reports_missing(self):
        verdict = "tailcheck: skipped: no build has gen/tails.txt"
        status, rows, log, notices = self.run_tailcheck(None)
        self.assertEqual((status, rows), (0, [["skip", "tailcheck", verdict]]))
        self.assertEqual(log, [*notices, verdict])

    def test_tailcheck_all_reports_missing_when_required(self):
        verdict = "tailcheck: skipped: no build has gen/tails.txt"
        status, rows, log, notices = self.run_tailcheck(None, require="tailcheck")
        self.assertEqual((status, rows), (1, [["FAIL", "tailcheck", f"required, but skipped: {verdict}"]]))
        self.assertEqual(log, [*notices, verdict])

    def test_tailcheck_missing_jp_then_valid_us(self):
        status, rows, log, notices = self.run_tailcheck("# xenogears-pc-link-tails region=us engine=fixture\n")
        verdict = ("tailcheck: 0 tail(s) not reviewed in tools/tailcheck_allow.txt; "
                   "checked us fixture 0 (0 reviewed, 0 padding)")
        self.assertEqual((status, rows), (0, [["ok", "tailcheck", verdict]]))
        self.assertEqual(log, [*notices, verdict])

    def test_tailcheck_missing_jp_then_invalid_us(self):
        status, rows, log, notices = self.run_tailcheck("")
        report = self.dir / "build-us" / "gen" / "tails.txt"
        verdict = f"tailcheck: {report}: not a tools/pc_link.py tails.txt"
        self.assertEqual((status, rows), (1, [["FAIL", "tailcheck", verdict]]))
        self.assertEqual(log, [*notices, verdict])

    def test_mixed_gate_outcomes_keep_failure(self):
        body = "\n".join([
            'fixture_tool() { return "$1"; }',
            "gate fixture-first fixture_tool 1",
            "gate fixture-second fixture_tool 0"])
        status, out = self.run_gates(body, real_footer=True)
        self.assertNotEqual(status, 0)
        rows = [line.split()[:2] for line in out]
        self.assertIn(["FAIL", "fixture-first"], rows)
        self.assertIn(["ok", "fixture-second"], rows)

    def test_marks_and_counts(self):
        _, out = self.run_gates('record a 0 "fine"; record b 1 "broke"; record c skip "no disc"')
        self.assertEqual(out, ["ok    a              fine", "FAIL  b              broke", "skip  c              no disc",
                               "failed=1 skipped=1"])

    def test_a_required_skip_fails_and_others_stay_skips(self):
        _, out = self.run_gates('record port-tests skip "no build"; record payload skip "no build"',
                                require="port-tests")
        self.assertEqual(out, ["FAIL  port-tests     required, but skipped: no build",
                               "skip  payload        no build", "failed=1 skipped=1"])

    def test_all_requires_every_gate_and_is_no_file_pattern(self):
        _, out = self.run_gates('record x skip "nothing"; record hostcheck-us 0 "fine"', require="all")
        self.assertEqual(out, ["FAIL  x              required, but skipped: nothing",
                               "ok    hostcheck-us   fine", "failed=1 skipped=0"])
        _, out = self.run_gates('record x skip "nothing"', require="a*,zzz")
        self.assertEqual(out[-1], "failed=0 skipped=1")  # a* is not the file aaa here, and x is neither

    def test_a_tool_that_says_skipped_is_a_skip(self):
        body = "\n".join([
            "tool() { echo \"$1: $2\"; return $3; }",
            "gate darwin-plans tool darwin-plans 'skipped: no clang that targets AArch64' 0",
            "gate darwin-link tool darwin-link 'skipped: no ld64' 1",
            "gate tailcheck tool tailcheck 'skipped build/x: no gen/tails.txt' 0",
            "gate modsig tool modsig 'up to date' 0"])
        _, out = self.run_gates(body)
        self.assertEqual(out, [
            "skip  darwin-plans   darwin-plans: skipped: no clang that targets AArch64",
            "FAIL  darwin-link    darwin-link: skipped: no ld64",
            "ok    tailcheck      tailcheck: skipped build/x: no gen/tails.txt",
            "ok    modsig         modsig: up to date",
            "failed=1 skipped=1"])
        _, out = self.run_gates(body, require="darwin-plans")
        self.assertEqual(out[0], "FAIL  darwin-plans   required, but skipped: darwin-plans: skipped: no clang "
                                 "that targets AArch64")

    def test_only_runs_what_it_names(self):
        body = "\n".join([
            "gate hostcheck-us echo hostcheck us", "gate hostcheck-jp echo hostcheck jp",
            "gate declcheck-us echo declcheck us", "gate state-schema echo state-schema",
            "gate state-compat echo state-compat", "skip port-tests 'no build'", "skip payload 'no build'",
            "want ninja && echo wanted-ninja || echo not-ninja"])
        _, out = self.run_gates(body, only="hostcheck, state-*  payload")
        self.assertEqual(out, ["not-ninja",
                               "ok    hostcheck-us   hostcheck us", "ok    hostcheck-jp   hostcheck jp",
                               "ok    state-schema   state-schema", "ok    state-compat   state-compat",
                               "skip  payload        no build", "failed=0 skipped=1"])
        _, out = self.run_gates("want ninja && echo wanted-ninja || echo not-ninja")
        self.assertEqual(out[0], "wanted-ninja")  # no --only: every gate

    def test_only_cli_lists_select_gate_rows(self):
        # Both --only forms through gates.sh's own option parser, then its list splitter, gate helpers and
        # summary footer: a form that drops its list, or a later --only that replaces the earlier, shows here.
        text = GATES.read_text()
        parser = re.search(r"(?ms)^NINJA=1\n.*?(?=^# The lists as words)", text)
        self.assertIsNotNone(parser, "gates.sh: the argument parser moved")
        summary = re.search(r'(?ms)^echo "gates \(full outputs in .*\Z', text)
        self.assertIsNotNone(summary, "gates.sh: the summary heading moved")
        body = "\n".join([
            "gate hostcheck-us echo hostcheck us", "gate hostcheck-jp echo hostcheck jp",
            "gate declcheck-us echo declcheck us", "gate state-schema echo state-schema",
            "gate state-compat echo state-compat", "gate payload echo payload"])
        script = "\n".join([
            "set -uo pipefail", parser.group(0), gates_parts(),
            "failed=0", "skipped=0", "summary=()", "recorded=()",
            body, 'ROOT="$PWD"', summary.group(0)])
        env = {k: v for k, v in os.environ.items() if k not in ("XG_GATES_ONLY", "XG_GATES_REQUIRE")}
        env["OUT"] = str(self.dir)
        p = subprocess.run(["bash", "-c", script, str(GATES), "--only", "hostcheck,state-*", "--only=payload"],
                           cwd=self.dir, env=env, capture_output=True, text=True, timeout=30)
        self.assertEqual((p.returncode, p.stderr), (0, ""))
        out = p.stdout.splitlines()
        rows = [line.split(None, 2) for line in out if line.startswith("  ")]
        self.assertEqual(rows, [["ok", "hostcheck-us", "hostcheck us"], ["ok", "hostcheck-jp", "hostcheck jp"],
                                ["ok", "state-schema", "state-schema"], ["ok", "state-compat", "state-compat"],
                                ["ok", "payload", "payload"]])
        self.assertTrue(out[0].startswith("gates (full outputs in "))
        self.assertEqual(out[-1], "all gates pass")
        self.assertFalse((self.dir / "declcheck-us.txt").exists())
        for name in ("hostcheck-us", "hostcheck-jp", "state-schema", "state-compat", "payload"):
            self.assertTrue((self.dir / f"{name}.txt").is_file(), name)

    def test_require_cli_list_fails_a_skip(self):
        # --require through gates.sh's own option parser, then its list splitter, gate helpers and summary
        # footer: a parser that drops the --require list, or routes it elsewhere, leaves the skip a skip here.
        text = GATES.read_text()
        parser = re.search(r"(?ms)^NINJA=1\n.*?(?=^# The lists as words)", text)
        self.assertIsNotNone(parser, "gates.sh: the argument parser moved")
        summary = re.search(r'(?ms)^echo "gates \(full outputs in .*\Z', text)
        self.assertIsNotNone(summary, "gates.sh: the summary heading moved")
        body = "\n".join(["gate fixture-ok echo fine", "skip fixture-skip 'no fixture build'"])
        script = "\n".join([
            "set -uo pipefail", parser.group(0), gates_parts(),
            "failed=0", "skipped=0", "summary=()", "recorded=()",
            body, 'ROOT="$PWD"', summary.group(0)])
        env = {k: v for k, v in os.environ.items() if k not in ("XG_GATES_ONLY", "XG_GATES_REQUIRE")}
        env["OUT"] = str(self.dir)

        def run(args: list[str]) -> tuple[int, list[list[str]], str]:
            p = subprocess.run(["bash", "-c", script, str(GATES), *args],
                               cwd=self.dir, env=env, capture_output=True, text=True, timeout=30)
            self.assertEqual(p.stderr, "")
            out = p.stdout.splitlines()
            self.assertTrue(out[0].startswith("gates (full outputs in "))
            return p.returncode, [line.split(None, 2) for line in out if line.startswith("  ")], out[-1]

        status, rows, last = run(["--require", "fixture-skip"])
        self.assertEqual(status, 1)
        self.assertEqual(rows, [["ok", "fixture-ok", "fine"],
                                ["FAIL", "fixture-skip", "required, but skipped: no fixture build"]])
        self.assertEqual(last, "1 gate(s) failed")

        status, rows, last = run([])  # the control: without --require the same skip stays a skip
        self.assertEqual(status, 0)
        self.assertEqual(rows, [["ok", "fixture-ok", "fine"], ["skip", "fixture-skip", "no fixture build"]])
        self.assertEqual(last, "all gates pass (1 skipped: they prove nothing here)")


class DarwinLinkVerdicts(unittest.TestCase):
    # Match standalone flags and compiler forwarding forms such as -Wl,<flag>
    # and -Xlinker=<flag>, without matching a longer option name.
    LEGACY_LINKER_FLAG = re.compile(r"(?<![\w-])-(?:ld_classic|ld64)(?![\w-])")
    FIELD_SUCCESS = "pc_srcdata: field fixture linked"
    BATTLE_ERROR = "fixture linker: unresolved battle symbol"
    IMPORTS_ERROR = "fixture game_check: import stand-in missing from the export list"
    FINAL_ERROR = '  "_xgStateLoading", referenced from _memoryStateIo in memory.c.o'
    VERIFY_ERROR = "fixture verifier: rejected linked executable"
    SUMMARY = ("darwin-link: field and battle link with fixture-ld and pass the runner's checks up to running "
               "darwin_module_check, which only macOS can")

    def assert_no_legacy_linker_flag(self, source, text):
        match = self.LEGACY_LINKER_FLAG.search(text)
        if match:
            self.fail(f"{source}: forbidden Darwin linker flag {match.group()}")

    def test_cmake_link_sources_omit_legacy_linker_flags(self):
        for path in ("port/cmake/darwin-module-check.cmake", "port/CMakeLists.txt"):
            with self.subTest(path=path):
                self.assert_no_legacy_linker_flag(path, (ROOT / path).read_text())

    def test_missing_llvm_nm_fails_before_building_objects(self):
        import darwin_link

        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp) / "build"
            clang = str(out / "fixture-clang")
            linker = out / "fixture-ld"
            stdout = StringIO()

            with (patch.object(sys, "argv", ["darwin_link.py", "--build", str(out)]),
                  patch.object(darwin_link.darwin_plans, "darwin_clang", return_value=clang),
                  patch.object(darwin_link, "linker", return_value=linker),
                  patch.object(darwin_link, "beside", return_value=None) as beside,
                  patch.object(darwin_link.darwin_plans, "build_objects") as build_objects,
                  patch.object(darwin_link.subprocess, "run") as run,
                  redirect_stdout(stdout), self.assertRaises(SystemExit) as exited):
                sys.exit(darwin_link.main())

            self.assertEqual(exited.exception.code, 1)
            self.assertEqual(stdout.getvalue(),
                             f"darwin-link: no llvm-nm beside {clang} or on PATH "
                             "(game_check.py reads the modules' symbols with it)\n")
            beside.assert_called_once_with(clang, "llvm-nm")
            build_objects.assert_not_called()
            run.assert_not_called()
            self.assertFalse((out / "darwin-link.log").exists())

    def run_cli(self, *, fail_battle: bool, fail_verify: bool = False, fail_final: bool = False,
                fail_imports: bool = False):
        import darwin_link

        with tempfile.TemporaryDirectory() as tmp:
            out = Path(tmp).resolve() / "build"
            clang = out / "fixture-clang"
            linker = out / "fixture-ld"
            objects = {
                "field": [out / "field-terrain.o", out / "field-events.o"],
                "battle": [out / "battle-turns.o", out / "battle-effects.o", out / "battle-actions.o"],
            }
            log = out / "darwin-link.log"
            stdout = StringIO()
            stages = []

            def run(cmd, **kwargs):
                command = shlex.join(cmd)
                self.assert_no_legacy_linker_flag(command, command)
                if cmd[0] == str(clang) and "-c" in cmd:
                    source = Path(cmd[cmd.index("-c") + 1])
                    stage = f"compile {source.name}"
                    if source.name in ("field.c", "battle.c"):
                        self.assertEqual(Path(cmd[cmd.index("-o") + 1]), out / "gen" / f"{source.name}.o",
                                         f"{source.stem} generated compile destination")
                elif cmd[:2] == [sys.executable, str(ROOT / "tools/pc_srcdata.py")]:
                    module_arg = cmd.index("--plan") + 2
                    stage = cmd[module_arg]
                    self.assertEqual(cmd[module_arg + 1:], [
                        str(out / "modules" / f"{stage}.o"),
                        str(out / "gen" / f"{stage}.src.c"),
                        str(out / "gen" / f"{stage}.srcsyms"),
                        str(out / "gen" / f"{stage}.c.o"),
                        *map(str, objects[stage]),
                    ], f"{stage} pc_srcdata handoff")
                elif cmd[:2] == [sys.executable, str(darwin_link.TESTS / "game_check.py")]:
                    stage = cmd[2]
                    if stage == "verify":
                        self.assertEqual(cmd[3:], [str(out), "--link-only"])
                elif cmd == [str(linker), "-v"]:
                    stage = "version"
                elif cmd[0] == str(linker) and str(out / "darwin_module_check") in cmd:
                    stage = "final link"
                    self.assertIn(str(darwin_link.SDK / "libSystem.tbd"), cmd)
                else:
                    self.fail(f"Unexpected Darwin link command {cmd!r}")
                stages.append(stage)
                if stage == "battle" and fail_battle:
                    return subprocess.CompletedProcess(cmd, 1, "", self.BATTLE_ERROR + "\n")
                if stage == "imports" and fail_imports:
                    return subprocess.CompletedProcess(cmd, 1, "", self.IMPORTS_ERROR + "\n")
                if stage == "final link" and fail_final:
                    return subprocess.CompletedProcess(cmd, 1, "", self.FINAL_ERROR + "\n")
                if stage == "verify" and fail_verify:
                    return subprocess.CompletedProcess(cmd, 1, "", self.VERIFY_ERROR + "\n")
                output = {"field": self.FIELD_SUCCESS + "\n", "battle": "pc_srcdata: battle fixture linked\n",
                          "imports": "fixture imports passed\n", "verify": "fixture link-only verification passed\n"}
                stderr = "PROJECT:fixture-ld\n" if stage == "version" else ""
                return subprocess.CompletedProcess(cmd, 0, output.get(stage, ""), stderr)

            with (patch.object(sys, "argv", ["darwin_link.py", "--build", str(out)]),
                  patch.object(darwin_link.darwin_plans, "darwin_clang", return_value=str(clang)),
                  patch.object(darwin_link, "linker", return_value=linker),
                  patch.object(darwin_link, "beside", return_value=str(out / "fixture-nm")),
                  patch.object(darwin_link.darwin_plans, "build_objects", return_value=objects),
                  patch.object(darwin_link.subprocess, "run", side_effect=run),
                  redirect_stdout(stdout), self.assertRaises(SystemExit) as exited):
                sys.exit(darwin_link.main())

            return exited.exception.code, stdout.getvalue(), stages, log, log.read_text()

    def test_clean_run_reaches_link_only_verification(self):
        status, stdout, stages, _, _ = self.run_cli(fail_battle=False)
        self.assertEqual(status, 0)
        self.assertEqual(stages, ["compile field.c", "field", "compile battle.c", "battle", "imports",
                                  "compile imports.s", "compile game_reset.c", "compile memory.c",
                                  "compile bounds.c", "compile field.src.c", "compile battle.src.c",
                                  "final link", "verify", "version"])
        self.assertEqual(stdout.splitlines()[-2:], ["fixture link-only verification passed", self.SUMMARY])

    def test_battle_link_failure_stops_after_field_success(self):
        status, stdout, stages, log, log_text = self.run_cli(fail_battle=True)
        self.assertEqual(status, 1)
        self.assertEqual(stages, ["compile field.c", "field", "compile battle.c", "battle"])
        self.assertEqual(stdout.splitlines(), [self.FIELD_SUCCESS, f"darwin-link: linking battle failed (log: {log}):",
                                               f"  {self.BATTLE_ERROR}"])
        self.assertIn(self.BATTLE_ERROR + "\n", log_text)

    def test_imports_failure_stops_before_final_link(self):
        import darwin_link

        status, stdout, stages, log, log_text = self.run_cli(fail_battle=False, fail_imports=True)
        self.assertEqual(status, 1)
        # no compile imports.s, final link, verify or version after a failed imports step
        self.assertEqual(stages, ["compile field.c", "field", "compile battle.c", "battle", "imports"])
        self.assertEqual(stdout.splitlines(), [
            self.FIELD_SUCCESS,
            "pc_srcdata: battle fixture linked",
            f"darwin-link: game_check.py imports failed (log: {log}):",
            f"  {self.IMPORTS_ERROR}",
        ])
        self.assertIn(f"$ {sys.executable} {darwin_link.TESTS / 'game_check.py'} imports {log.parent}\n"
                      f"{self.IMPORTS_ERROR}\n", log_text)

    def test_undefined_game_symbol_fails_without_retry(self):
        status, stdout, stages, log, log_text = self.run_cli(fail_battle=False, fail_final=True)
        self.assertEqual(status, 1)
        self.assertEqual(stages, ["compile field.c", "field", "compile battle.c", "battle", "imports",
                                  "compile imports.s", "compile game_reset.c", "compile memory.c",
                                  "compile bounds.c", "compile field.src.c", "compile battle.src.c",
                                  "final link"])
        self.assertEqual(stdout.splitlines(), [
            self.FIELD_SUCCESS,
            "pc_srcdata: battle fixture linked",
            "fixture imports passed",
            f"darwin-link: the final link failed (log: {log}):",
            f"  {self.FINAL_ERROR.strip()}",
        ])
        self.assertIn(self.FINAL_ERROR + "\n", log_text)

    def test_libsystem_does_not_supply_save_state_functions(self):
        stub = (ROOT / "tools/darwin/sdk/libSystem.tbd").read_text()
        self.assertIn("_getsegmentdata", stub)
        self.assertNotIn("_xgState", stub)

    def test_link_only_verification_failure_stops_after_final_link(self):
        import darwin_link

        status, stdout, stages, log, log_text = self.run_cli(fail_battle=False, fail_verify=True)
        self.assertEqual(status, 1)
        self.assertEqual(stages, ["compile field.c", "field", "compile battle.c", "battle", "imports",
                                  "compile imports.s", "compile game_reset.c", "compile memory.c",
                                  "compile bounds.c", "compile field.src.c", "compile battle.src.c",
                                  "final link", "verify"])
        self.assertEqual(stdout.splitlines(), [
            self.FIELD_SUCCESS,
            "pc_srcdata: battle fixture linked",
            "fixture imports passed",
            "final link: darwin_module_check (arm64 Mach-O; not run here)",
            f"darwin-link: game_check.py verify failed (log: {log}):",
            f"  {self.VERIFY_ERROR}",
        ])
        self.assertIn(f"$ {sys.executable} {darwin_link.TESTS / 'game_check.py'} verify {log.parent} --link-only\n"
                      f"{self.VERIFY_ERROR}\n", log_text)


class StandInBuilds(unittest.TestCase):
    """A folder with stand-ins for cmake and the tools that gates.sh's configure and build steps call."""

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.dir = Path(self.tmp.name)
        tools = self.dir / "tools"
        tools.mkdir()
        (tools / "build_lock.py").write_text(LOCK.read_text())
        (tools / "pc_sources.py").write_text("import os, sys; sys.exit(int(os.environ.get('SOURCES_FAIL', '0')))\n")
        # statecheck.randomisation_off: why nothing is randomised here (ASLR_OFF), else None
        (tools / "statecheck.py").write_text("import os\n\n\ndef randomisation_off():\n"
                                             "    return os.environ.get('ASLR_OFF')\n")
        bin_ = self.dir / "bin"
        bin_.mkdir()
        # -S port -B DIR -G Ninja ...: a cache, or "CMake Error" and 1; --build DIR ...: noted in DIR.builds, and
        # a compile error and 1 for the folder BUILD_FAIL names
        cmake = bin_ / "cmake"
        cmake.write_text('#!/bin/sh\nif [ "$1" = --build ]; then echo "$@" >> "$2.builds"\n'
                         '  [ "$2" = "$BUILD_FAIL" ] && { echo "FAILED: xenogears"; echo "x.c:1: error: broke"; '
                         'exit 1; }\n  exit 0; fi\n'
                         '[ -n "$CMAKE_FAIL" ] && { echo "CMake Error: no SDL3"; exit 1; }\n'
                         'echo "$@" > "$4.args"; mkdir -p "$4" && : > "$4/CMakeCache.txt"\n')
        cmake.chmod(0o755)
        (self.dir / "out").mkdir()
        self.env = {**os.environ, "PATH": f"{bin_}{os.pathsep}{os.environ['PATH']}", "OUT": str(self.dir / "out")}

    def run_gates(self, body: str, only: str = "", require: str = "", **env: str) -> list[str]:
        script = "\n".join([
            "set -uo pipefail", f"PY={sys.executable!r}", 'ROOT="$PWD"', f"ONLY={only!r}", f"REQUIRE={require!r}",
            "failed=0", "skipped=0", "summary=()", "recorded=()", gates_parts(), body,
            'printf "%s\\n" "${summary[@]}"', 'echo "failed=$failed skipped=$skipped"'])
        p = subprocess.run(["bash", "-c", script], cwd=self.dir, env={**self.env, **env},
                           capture_output=True, text=True, timeout=60)
        self.assertEqual(p.stderr, "")
        return p.stdout.splitlines()


class PortTests(StandInBuilds):
    def test_both_releases_keep_their_own_results(self):
        launcher = self.dir / "tools/gates.sh"
        launcher.write_text(GATES.read_text())
        (self.dir / "tools/port_tests.py").write_text(
            'import os, sys\nprint("port-tests:", sys.argv[2], os.environ["XG_PORT_TESTS_OUT"])\n')
        for build in ("us", "jp"):
            (self.dir / build).mkdir()
            (self.dir / build / "CMakeCache.txt").touch()
        out = self.dir / "out"
        env = {**self.env, "XG_TEST_BUILD": "us", "XG_TEST_BUILD_JP": "jp", "XG_PORT_TESTS_OUT": "results",
               "XG_GATES_OUT": str(out), "XG_GATES_ONLY": "", "XG_GATES_REQUIRE": ""}
        p = subprocess.run(["bash", str(launcher), "--only", "port-tests"], cwd=self.dir, env=env,
                           capture_output=True, text=True, timeout=30)
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertEqual((out / "port-tests.txt").read_text().strip(), "port-tests: us results")
        self.assertTrue((out / "port-tests-jp.txt").is_file(), p.stdout)
        self.assertEqual((out / "port-tests-jp.txt").read_text().strip(), "port-tests: jp results-jp")


class ConfigureDefault(StandInBuilds):
    """configure_default: the gates' own build is configured (tools/pc_sources.py, then cmake through
    locked()) when it has no cache; a failure is a FAIL of its own gate, and the gates on that build
    then say why they skip."""

    def test_configured_once(self):
        body = ("configure_default configure-jp build/jp -DXG_VERSION=JP; "
                'test -f build/jp/CMakeCache.txt && echo configured; skip port-jp "$(no_build build/jp -jp)"')
        self.assertEqual(self.run_gates(body), ["configured", "skip  port-jp        no configured build in build/jp",
                                                "failed=0 skipped=1"])
        self.assertEqual((self.dir / "build/jp.args").read_text().split(),
                         ["-S", "port", "-B", "build/jp", "-G", "Ninja", "-DXG_VERSION=JP"])
        self.assertTrue((self.dir / "build/jp/.build.lock").is_file())  # configured holding the folder's lock

    def test_a_failed_configure_fails_its_gate(self):
        body = 'configure_default configure-jp build/jp -DXG_VERSION=JP; skip port-jp "$(no_build build/jp -jp)"'
        out = self.run_gates(body, CMAKE_FAIL="1")
        self.assertEqual(out, ["FAIL  configure-jp   CMake Error: no SDL3 (out/configure-jp.txt)",
                               "skip  port-jp        no configured build in build/jp (its configure failed: see the "
                               "gate configure-jp)", "failed=1 skipped=1"])
        out = self.run_gates(body, SOURCES_FAIL="1")
        self.assertEqual(out[0][:20], "FAIL  configure-jp  ")
        self.assertFalse((self.dir / "build/jp.args").exists())  # no cmake after pc_sources.py failed

    # The state gates' builds as gates.sh names them, here; then what each state gate makes of them.
    PIE = ('PIE_BUILD=build/pie; PIE_BUILD_ENHANCED=build/pie-enhanced; PIE_BUILD_JP=build/pie-jp; '
           'PIE_BUILD_JP_ENHANCED=build/pie-jp-enhanced; '
           'corpora=corpora; pie_ready=(); pie_skip=""; pie_fail=""; pie_builds; echo "ready=${pie_ready[*]}"; ')
    VERDICTS = ("pie_unready state-compat || echo state-compat runs; "
                "pie_unready state-untyped || echo state-untyped runs")

    def test_the_state_gates_builds_are_position_independent(self):
        out = self.run_gates(self.PIE + self.VERDICTS)
        self.assertEqual(out, ["ready=build/pie build/pie-enhanced build/pie-jp build/pie-jp-enhanced", "state-compat runs",
                               "state-untyped runs", "", "failed=0 skipped=0"])  # ("": no gate recorded)
        common = ["-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DXG_EXTRAS=ON", "-DXG_PIE=ON"]
        for name, own in (("pie", ["-DXG_VERSION=US"]), ("pie-jp", ["-DXG_VERSION=JP"]),
                          ("pie-enhanced", ["-DXG_VERSION=US", "-DXG_ENGINE=enhanced"]),
                          ("pie-jp-enhanced", ["-DXG_VERSION=JP", "-DXG_ENGINE=enhanced"])):
            folder = f"build/{name}"
            self.assertEqual((self.dir / f"{folder}.args").read_text().split(),
                             ["-S", "port", "-B", folder, *common, *own])
            self.assertEqual((self.dir / f"{folder}.builds").read_text().split(),
                             ["--build", folder, "--target", "xenogears"])
            self.assertTrue((self.dir / folder / ".build.lock").is_file())  # built holding the folder's lock
        self.run_gates(self.PIE)  # configured once, built at every run
        self.assertEqual((self.dir / "build/pie.builds").read_text().count("--build"), 2)

    def test_state_compat_alone_builds_nothing_without_release_corpora(self):
        self.assertEqual(self.run_gates(self.PIE, only="state-compat"), ["ready=", "", "failed=0 skipped=0"])
        self.assertFalse((self.dir / "build/pie.args").exists())
        (self.dir / "corpora/r1").mkdir(parents=True)
        (self.dir / "corpora/r1/manifest.json").write_text("{}")
        self.assertEqual(self.run_gates(self.PIE, only="state-compat")[0],
                         "ready=build/pie build/pie-enhanced build/pie-jp build/pie-jp-enhanced")
        self.assertEqual(self.run_gates(self.PIE, only="state-untyped", ASLR_OFF="")[0][:15], "ready=build/pie")

    def test_state_sweep_without_history(self):
        (self.dir / "tools/xgrun.py").write_text("DISCS = {'jp2': 'bin/disc'}\n")
        (self.dir / "tools/state_sweep.py").write_text("import sys\nprint(' '.join(sys.argv[1:]))\n")
        block = re.search(r'(?ms)^PIE_BUILD=.*?^if \[ "\$TESTS" = 1 \] && want state-sweep; then\n'
                          r'    if \[ -n "\$sweep_skip" \]; then\n.*?^fi$', GATES.read_text())
        self.assertIsNotNone(block)

        def run(**env):
            return self.run_gates("TESTS=1\n" + block.group(), only="state-sweep", require="state-sweep",
                                  XG_VK_DEVICE="0", **env)

        self.assertIn("required, but skipped: needs disc", run()[0])
        self.assertFalse((self.dir / "build/pc/gates-pie.args").exists())
        (self.dir / "bin/disc").touch()
        self.assertIn("build/pc/gates-pie --work ", run(CHANGED="main", XG_STATE_SWEEP="")[0])
        self.assertFalse((self.dir / "build/pc/gates-pie-enhanced.args").exists())
        builds = " ".join("build/pc/gates-pie" + k for k in ("", "-enhanced", "-jp", "-jp-enhanced"))
        self.assertIn(builds + " --work ", run(CHANGED="", XG_STATE_SWEEP="")[0])
        self.assertIn(builds + " --full --work ", run(CHANGED="main", XG_STATE_SWEEP="all")[0])
        self.assertIn("failed=1", run(ASLR_OFF="disabled")[-1])

    def test_state_compat_dispatches_the_selected_history(self):
        (self.dir / "corpora/r1").mkdir(parents=True)
        (self.dir / "corpora/r1/manifest.json").touch()
        (self.dir / "tools/state_compat.py").write_text("import sys\nprint(' '.join(sys.argv[1:]))\n")
        state_gate = re.search(r"(?ms)^if \[ \"\$TESTS\" = 1 \] && want state-compat; then\n.*?^fi$",
                               GATES.read_text())
        self.assertIsNotNone(state_gate)
        for mode, flags in (("all", "--require-history"), ("latest", "--history latest"),
                            ("representative", "--history representative")):
            with self.subTest(mode=mode):
                out = self.run_gates(self.PIE + '\nTESTS=1\ntouch build/pie/state_schema.json\n' +
                                     state_gate.group(), only="state-compat", require="state-compat",
                                     STATE_HISTORY=mode, XG_STATE_COMPAT_WORK="compat-work")
                self.assertIn(f"--aslr --corpora corpora {flags} --new build/pie --work ", out[1])
                self.assertEqual(out[-1], "failed=0 skipped=0")
        out = self.run_gates(self.PIE + '\nTESTS=1\ntouch build/pie/state_schema.json\n' + state_gate.group(),
                             only="state-compat", require="state-compat", STATE_HISTORY="all",
                             XG_STATE_COMPAT_WORK="compat-work",
                             XG_STATE_COMPAT_CASES="us-original/disc2 us-enhanced/field",
                             XG_STATE_COMPAT_MAX_OLDER="4", XG_STATE_COMPAT_BACKWARD_RECENT="1")
        self.assertIn("--new build/pie --case us-original/disc2 --case us-enhanced/field --work compat-work ", out[1])
        self.assertIn("--max-older 4 --backward-recent 1 ", out[1])
        scoped = self.run_gates(self.PIE + '\nTESTS=1\ntouch build/pie/state_schema.json\n' + state_gate.group(),
                                only="state-compat", require="state-compat", STATE_HISTORY="latest",
                                XG_STATE_COMPAT_WORK="compat-work")
        self.assertNotIn("--max-older", scoped[1])
        self.assertNotIn("--backward-recent", scoped[1])

    def test_state_compat_rotates_only_when_asked(self):
        (self.dir / "corpora/r1").mkdir(parents=True)
        (self.dir / "corpora/r1/manifest.json").touch()
        (self.dir / "tools/state_compat.py").write_text("import sys\nprint(' '.join(sys.argv[1:]))\n")
        state_gate = re.search(r"(?ms)^if \[ \"\$TESTS\" = 1 \] && want state-compat; then\n.*?^fi$",
                               GATES.read_text())
        self.assertIsNotNone(state_gate)
        # A nightly run's own settings are not this test's.
        self.env = {k: v for k, v in self.env.items() if not k.startswith("XG_STATE_COMPAT_")}

        def asked(history: str = "all", **env: str) -> str:
            out = self.run_gates(self.PIE + '\nTESTS=1\ntouch build/pie/state_schema.json\n' + state_gate.group(),
                                 only="state-compat", require="state-compat", STATE_HISTORY=history,
                                 XG_STATE_COMPAT_WORK="w", **env)
            self.assertEqual(out[-1], "failed=0 skipped=0")
            return out[1].split(maxsplit=2)[2]

        def args(bounds: str, history: str = "--require-history", sample: int = 6) -> str:
            return (f"--aslr --corpora corpora {history} --new build/pie --work w --sample {sample} --full 2 {bounds}"
                    f"--report {self.dir}/out/state-compat.json")

        self.assertEqual(asked(), args("--max-older 6 --backward-recent 2 "))
        self.assertEqual(asked(XG_STATE_COMPAT_ROTATE=""), args("--max-older 6 --backward-recent 2 "))
        # No release is left out unless a cap is set, which reaches the tool: it refuses the two together.
        self.assertEqual(asked(XG_STATE_COMPAT_ROTATE="7"), args("--rotate 7 --max-older 0 --backward-recent 2 "))
        self.assertEqual(asked(XG_STATE_COMPAT_ROTATE="7", XG_STATE_COMPAT_BACKWARD_RECENT="-1"),
                         args("--rotate 7 --max-older 0 --backward-recent -1 "))
        self.assertEqual(asked(XG_STATE_COMPAT_ROTATE="7", XG_STATE_COMPAT_MAX_OLDER="4", XG_STATE_COMPAT_SAMPLE="0"),
                         args("--rotate 7 --max-older 4 --backward-recent 2 ", sample=0))
        self.assertEqual(asked(XG_STATE_COMPAT_ROTATE="no such part"),
                         args("--rotate no such part --max-older 0 --backward-recent 2 "))
        for history in ("latest", "representative"):
            self.assertEqual(asked(history, XG_STATE_COMPAT_ROTATE="7"), args("", f"--history {history}"))
        # The cap on the releases a rotation samples: passed when it is set, as it is, and with a rotation alone.
        for cap in ("4", "0", "no number"):
            self.assertEqual(asked(XG_STATE_COMPAT_ROTATE="7", XG_STATE_COMPAT_MAX_SAMPLED=cap),
                             args(f"--rotate 7 --max-older 0 --backward-recent 2 --max-sampled {cap} "))
        self.assertEqual(asked(XG_STATE_COMPAT_ROTATE="7", XG_STATE_COMPAT_MAX_SAMPLED=""),
                         args("--rotate 7 --max-older 0 --backward-recent 2 "))
        self.assertEqual(asked(XG_STATE_COMPAT_MAX_SAMPLED="4"), args("--max-older 6 --backward-recent 2 "))
        for history in ("latest", "representative"):
            self.assertEqual(asked(history, XG_STATE_COMPAT_ROTATE="7", XG_STATE_COMPAT_MAX_SAMPLED="4"),
                             args("", f"--history {history}"))

    def test_without_address_randomisation_both_skip_and_nothing_is_built(self):
        off = "kernel.randomize_va_space is 0"
        why = f"address randomisation is off here ({off}); the state gates run at random addresses"
        out = self.run_gates(self.PIE + self.VERDICTS, ASLR_OFF=off)
        self.assertEqual(out, ["ready=", f"skip  state-compat   {why}", f"skip  state-untyped  {why}",
                               "failed=0 skipped=2"])
        self.assertFalse((self.dir / "build/pie.args").exists())
        out = self.run_gates(self.PIE + self.VERDICTS, require="state-compat", ASLR_OFF=off)
        self.assertEqual(out[1:], [f"FAIL  state-compat   required, but skipped: {why}",
                                   f"skip  state-untyped  {why}", "failed=1 skipped=1"])

    def test_a_build_that_does_not_link_fails_both_gates(self):
        out = self.run_gates(self.PIE + self.VERDICTS, BUILD_FAIL="build/pie-jp")
        self.assertEqual(out, ["ready=build/pie build/pie-enhanced build/pie-jp-enhanced",
                               "FAIL  state-compat   build: x.c:1: error: broke (out/pie-build-jp.txt)",
                               "FAIL  state-untyped  build: x.c:1: error: broke (out/pie-build-jp.txt)",
                               "failed=2 skipped=0"])

    def test_a_build_not_configured_skips_both_gates(self):
        out = self.run_gates(self.PIE + self.VERDICTS, CMAKE_FAIL="1")
        why = "no configured build in build/pie (its configure failed: see the gate configure-pie)"
        self.assertEqual(out, ["ready=",
                               "FAIL  configure-pie  CMake Error: no SDL3 (out/configure-pie.txt)",
                               "FAIL  configure-pie-enhanced CMake Error: no SDL3 (out/configure-pie-enhanced.txt)",
                               "FAIL  configure-pie-jp CMake Error: no SDL3 (out/configure-pie-jp.txt)",
                               "FAIL  configure-pie-jp-enhanced CMake Error: no SDL3 (out/configure-pie-jp-enhanced.txt)",
                               f"skip  state-compat   {why}", f"skip  state-untyped  {why}", "failed=4 skipped=2"])


# cmake for FourPartGates. Every call is a line of cmake.log: whether the folder's lock was held, then its arguments.
# A configure writes the options to the folder's cache. A build prints BUILD_LOG and fails, or, without one, makes
# the executable and the link map of the inputs in LINKED, 4 KiB apart from the start of the only loaded section
# (the stand-in readelf's).
FOUR_PART_CMAKE = r'''
import os
import sys
from pathlib import Path

argv = sys.argv[1:]
building = argv[0] == "--build"
folder = Path(argv[1] if building else argv[argv.index("-B") + 1])
held = str(folder.resolve()) in os.environ.get("XG_BUILD_LOCKS", "").split(os.pathsep)
with open("cmake.log", "a") as log:
    print("locked" if held else "unlocked", *argv, file=log)
if not building:
    if os.environ.get("CMAKE_FAIL"):
        sys.exit("CMake Error: no SDL3")
    options = [a[2:].split("=", 1) for a in argv if a.startswith("-D")]
    (folder / "CMakeCache.txt").write_text("".join(
        f"{name}:{'BOOL' if value in ('ON', 'OFF') else 'STRING'}={value}\n" for name, value in options))
elif os.environ.get("BUILD_LOG"):
    print(os.environ["BUILD_LOG"])
    sys.exit(1)
else:
    # statecheck.position_independent reads the ELF type, regardless of the cache.
    kind = 2 if os.environ.get("NO_PIE") else 3
    (folder / "xenogears").write_bytes(b"\x7fELF" + bytes(12) + kind.to_bytes(2, "little"))
    if not os.environ.get("NO_SCHEMA"):
        (folder / "state_schema.json").touch()
    if os.environ["LINKED"] != "no map":
        (folder / "xenogears.map").write_text("Linker script and memory map\n\n" + "".join(
            f" .data          0x{0x401000 + 0x1000 * i:016x}       0x10 {obj}\n"
            for i, obj in enumerate(os.environ["LINKED"].split())))
'''


FOUR_PART_START = r'''
import os
import sys
from pathlib import Path

option, folder = sys.argv[1:]
assert option == "--build"
assert str(Path(folder).resolve()) in os.environ.get("XG_BUILD_LOCKS", "").split(os.pathsep)
assert (Path(folder) / "xenogears").is_file()
if os.environ.get("NO_DISCS"):
    print("both-engines: skipped: no disc images")
else:
    bad = int(os.environ.get("START_FAIL", "0"))
    print("both-engines:", "FAIL:" if bad else "ok:", option, folder)
    sys.exit(bad)
'''


FOUR_PART_COMPAT = r'''
import json
import os
import sys
from pathlib import Path

args = sys.argv[1:]
builds = [Path(args[i + 1]) for i, arg in enumerate(args) if arg == "--new"]
report = Path(args[args.index("--report") + 1])
if report.name == "state-compat-four-part.json":
    folder, = builds
    assert str(folder.resolve()) in os.environ.get("XG_BUILD_LOCKS", "").split(os.pathsep)
for folder in builds:
    assert (folder / "xenogears").is_file() and (folder / "state_schema.json").is_file()
report.write_text(json.dumps(args))
bad = int(os.environ.get("COMPAT_FAIL", "0"))
print("state-compat:", "FAIL" if bad else "ok")
sys.exit(bad)
'''


class FourPartGates(StandInBuilds):
    """The four-part block of gates.sh, unchanged, with gates.sh's closing loops over --only and --require.
    The detection is the real one (state_corpus.py, engine_part.py, state_schema.py) on a small link map.
    cmake, readelf, the audit, the start and the state replays are stand-ins. Every run has its own gate before
    the block (ninja)."""

    FOLDER = "build/pc/gates-four-part"
    CONFIGURE = (f"locked -S port -B {FOLDER} -G Ninja -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=US -DXG_EXTRAS=ON "
                 "-DXG_ENGINE=both -DXG_BOTH_RELEASES=ON -DXG_PIE=ON -DXG_PACK_SHADERS=OFF")
    BUILD = f"locked --build {FOLDER} --target xenogears"
    OLD_CACHE = "XG_VERSION:STRING=US\nXG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL=ON\n"
    PARTS = {"original": "engine-original.o", "enhanced": "enhanced/engine-enhanced.o",
             "original-jp": "jp/engine-original.o", "enhanced-jp": "jp-enhanced/engine-enhanced.o"}
    LAUNCHER = "CMakeFiles/xenogears.dir/src/launcher/engines.c.o"
    LINKED = ["ok", "four-part", f"US and JP executable with both engines (four parts) linked in {FOLDER}"]
    AUDITED = ["ok", "payload-four-part", f"payload ok: --build {FOLDER}"]
    STARTED = ["ok", "four-part-start", f"both-engines: ok: --build {FOLDER}"]
    COMPAT = "state-compat-four-part"
    CHECKED = ["ok", COMPAT, "state-compat: ok"]
    NOT_PASSED = "four-part did not pass (see that gate)"

    def setUp(self):
        super().setUp()
        for name in ("engine_part.py", "state_corpus.py", "state_schema.py"):
            (self.dir / "tools" / name).symlink_to(ROOT / "tools" / name)
        (self.dir / "tools" / "payloadcheck.py").write_text(
            "import os, sys\nbad = int(os.environ.get('PAYLOAD_FAIL', '0'))\n"
            "print('payload', 'FAIL:' if bad else 'ok:', *sys.argv[1:])\nsys.exit(bad)\n")
        (self.dir / "tools" / "check_both_engines.py").write_text(FOUR_PART_START)
        (self.dir / "tools" / "state_compat.py").write_text(FOUR_PART_COMPAT)
        (self.dir / "corpora/r1").mkdir(parents=True)
        (self.dir / "corpora/r1/manifest.json").touch()
        (self.dir / "cmake.py").write_text(FOUR_PART_CMAKE)
        for name, text in (
                ("cmake", f"exec {shlex.quote(sys.executable)} cmake.py \"$@\""),
                ("readelf", "echo '  [ 1] .data PROGBITS 0000000000401000 001000 004000 00  WA  0   0 32'")):
            (self.dir / "bin" / name).write_text(f"#!/bin/sh\n{text}\n")
            (self.dir / "bin" / name).chmod(0o755)
        self.env.pop("XG_FOUR_PART_BUILD", None)
        self.env = {k: v for k, v in self.env.items() if not k.startswith("XG_STATE_COMPAT_")}
        self.env.update(TESTS="0", STATE_HISTORY="all", XG_STATE_CORPORA="corpora", XG_STATE_COMPAT_WORK="work dir")
        self.env["LINKED"] = " ".join([*self.PARTS.values(), self.LAUNCHER])

    def gates(self, only: str = "", require: str = "", **env: str) -> list[list[str]]:
        """The rows of a run ([mark, gate, detail]) after ninja's own; the counts must be theirs."""
        text = GATES.read_text()
        parts = [re.search(pattern, text) for pattern in (
            r"(?m)^FOUR_PART_BUILD=.*$",
            r"(?ms)^corpora=.*?^if opted_in four-part \|\| opted_in payload-four-part "
            r'\|\| opted_in four-part-start \|\| \[ "\$four_part_states" = 1 \]; then\n.*?^fi$',
            r'(?ms)^PIE_BUILD=.*?^if \[ "\$TESTS" = 1 \] && want state-compat; then\n.*?^fi$',
            r'(?ms)^for p in "\$\{ASKED_LIST\[@\]\}"; do$.*?(?=^echo "gates \(full outputs in )')]
        self.assertNotIn(None, parts, "gates.sh: the four-part block or the closing loops moved")
        folder, block, state, closing = (m.group(0) for m in parts)
        out = self.run_gates("\n".join([folder, "record ninja 0 fine", block, state, closing]), only, require, **env)
        rows = [line.split(None, 2) for line in out[:-1]]
        self.assertEqual(rows[0], ["ok", "ninja", "fine"])
        marks = [row[0] for row in rows]
        self.assertEqual(out[-1], f"failed={marks.count('FAIL')} skipped={marks.count('skip')}")
        return rows[1:]

    def cmakes(self) -> list[str]:
        """The calls of cmake since the last look."""
        log = self.dir / "cmake.log"
        calls = log.read_text().splitlines() if log.exists() else []
        log.unlink(missing_ok=True)
        return calls

    def cache(self, folder: str, text: str) -> None:
        (self.dir / folder).mkdir(parents=True, exist_ok=True)
        (self.dir / folder / "CMakeCache.txt").write_text(text)

    def assert_nothing_done(self):
        self.assertEqual(self.cmakes(), [])
        self.assertFalse((self.dir / self.FOLDER).exists())
        self.assertEqual(sorted(p.name for p in (self.dir / "out").iterdir()), [])

    def test_a_run_that_names_neither_does_nothing(self):
        for only, require in (("", ""), ("", "all"), ("", "ninja"), ("ninja", ""), ("ninja,payload", "ninja")):
            with self.subTest(only=only, require=require):
                rows = self.gates(only, require)
                self.assertEqual([row for row in rows if "four-part" in row[1]], [])
                self.assert_nothing_done()

    def test_only_selects_either_and_builds(self):
        for only, rows in (("four-part", [self.LINKED]), ("payload-four-part", [self.LINKED, self.AUDITED]),
                           ("four-part payload-four-part", [self.LINKED, self.AUDITED]),
                           ("four-part-start", [self.LINKED, self.STARTED]),
                           ("four-part payload-four-part four-part-start", [self.LINKED, self.AUDITED, self.STARTED])):
            with self.subTest(only=only):
                shutil.rmtree(self.dir / "build", ignore_errors=True)
                self.assertEqual(self.gates(only), rows)
                self.assertEqual(self.cmakes(), [self.CONFIGURE, self.BUILD])

    def test_require_by_name_selects_either_and_builds(self):
        for require, rows in (("four-part", [self.LINKED]), ("payload-four-part", [self.LINKED, self.AUDITED]),
                              ("four-part,payload-four-part", [self.LINKED, self.AUDITED]),
                              ("four-part-start", [self.LINKED, self.STARTED])):
            with self.subTest(require=require):
                shutil.rmtree(self.dir / "build", ignore_errors=True)
                self.assertEqual(self.gates(require=require), rows)
                self.assertEqual(self.cmakes(), [self.CONFIGURE, self.BUILD])

    def test_only_leaves_out_a_required_one(self):
        why = "required, but it did not run (--only, --no-ninja or --no-tests left it out)"
        self.assertEqual(self.gates("ninja", "four-part"), [["FAIL", "four-part", why]])
        self.assert_nothing_done()

    def test_configured_once_and_built_at_every_run(self):
        self.gates("four-part")
        self.assertEqual(self.gates("four-part"), [self.LINKED])
        self.assertEqual(self.cmakes(), [self.CONFIGURE, self.BUILD, self.BUILD])

    def test_an_old_default_build_is_configured_again_once(self):
        # not position-independent, or its shaders packed (no such option in the cache: as the platform has it)
        pie, plain = "XG_PIE:BOOL=ON\n", "XG_PACK_SHADERS:BOOL=OFF\n"
        for old in ("", "XG_PIE:BOOL=OFF\n", plain, "XG_PIE:BOOL=OFF\n" + plain,
                    pie, pie + "XG_PACK_SHADERS:BOOL=ON\n"):
            with self.subTest(old=old):
                self.cache(self.FOLDER, self.OLD_CACHE + old)
                self.assertEqual(self.gates("four-part"), [self.LINKED])
                self.assertEqual(self.gates(self.COMPAT), [self.LINKED, self.CHECKED])
                self.assertEqual(self.cmakes(), [self.CONFIGURE, self.BUILD, self.BUILD])
        self.cache(self.FOLDER, self.OLD_CACHE + pie + plain)
        self.assertEqual(self.gates("four-part"), [self.LINKED])
        self.assertEqual(self.cmakes(), [self.BUILD])

    def test_a_failed_reconfigure_does_not_build_from_the_old_cache(self):
        self.cache(self.FOLDER, self.OLD_CACHE)
        why = f"no configured build in {self.FOLDER} (its configure failed: see the gate configure-four-part)"
        self.assertEqual(self.gates(f"four-part {self.COMPAT}", CMAKE_FAIL="1"), [
            ["FAIL", "configure-four-part", "CMake Error: no SDL3 (out/configure-four-part.txt)"],
            ["skip", "four-part", why], ["skip", self.COMPAT, why]])
        self.assertEqual(self.cmakes(), [self.CONFIGURE])

    def test_another_version_is_neither_reconfigured_nor_built(self):
        self.cache(self.FOLDER, self.OLD_CACHE.replace("=US", "=JP"))
        self.assertEqual(self.gates(self.COMPAT), [
            ["FAIL", "four-part", f"{self.FOLDER} is not configured with -DXG_VERSION=US"],
            ["skip", self.COMPAT, self.NOT_PASSED]])
        self.assertEqual(self.cmakes(), [])

    def test_a_failed_configure(self):
        configure = ["FAIL", "configure-four-part", "CMake Error: no SDL3 (out/configure-four-part.txt)"]
        why = (f"no configured build in {self.FOLDER} (its configure failed: see the gate configure-four-part)")
        for only, require, rows in (
                ("four-part", "", [["skip", "four-part", why]]),
                ("payload-four-part", "", [["skip", "payload-four-part", why]]),
                ("four-part-start", "", [["skip", "four-part-start", why]]),
                ("", "four-part", [["FAIL", "four-part", f"required, but skipped: {why}"]]),
                ("", "payload-four-part", [["skip", "four-part", why],
                                           ["FAIL", "payload-four-part", f"required, but skipped: {why}"]])):
            with self.subTest(only=only, require=require):
                self.assertEqual(self.gates(only, require, CMAKE_FAIL="1"), [configure, *rows])
                self.assertEqual(self.cmakes(), [self.CONFIGURE])  # (no build after it)

    def test_an_explicit_folder_is_never_configured(self):
        why = "no configured build in build/mine"
        both = "four-part payload-four-part"
        self.assertEqual(self.gates(both, XG_FOUR_PART_BUILD="build/mine"),
                         [["skip", "four-part", why], ["skip", "payload-four-part", why]])
        self.assertEqual(self.gates(both, "four-part", XG_FOUR_PART_BUILD="build/mine"),
                         [["FAIL", "four-part", f"required, but skipped: {why}"], ["skip", "payload-four-part", why]])
        self.assert_nothing_done()

    def test_an_explicit_folder_is_built_where_it_is(self):
        # any value that CMake takes for true, and a folder outside this one
        for folder, value in (("build/mine", "ON"), (str(self.dir / "elsewhere"), "1")):
            with self.subTest(folder=folder):
                self.cache(folder, f"XG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL={value}\n")
                rows = self.gates("payload-four-part", XG_FOUR_PART_BUILD=folder)
                self.assertEqual([row[:2] for row in rows], [["ok", "four-part"], ["ok", "payload-four-part"]])
                self.assertEqual(rows[1][2], f"payload ok: --build {folder}")
                self.assertEqual(self.cmakes(), [f"locked --build {folder} --target xenogears"])

    def test_a_folder_configured_otherwise_fails_unbuilt(self):
        for cache in ("", "XG_ENGINE:STRING=both\n", "XG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL=OFF\n",
                      "XG_BOTH_RELEASES:BOOL=ON\n", "XG_ENGINE:STRING=enhanced\nXG_BOTH_RELEASES:BOOL=ON\n"):
            for folder, env in ((self.FOLDER, {}), ("build/mine", {"XG_FOUR_PART_BUILD": "build/mine"})):
                with self.subTest(cache=cache, folder=folder):
                    self.cache(folder, cache)
                    self.assertEqual(self.gates("payload-four-part", **env), [
                        ["FAIL", "four-part", f"{folder} is not configured with -DXG_ENGINE=both -DXG_BOTH_RELEASES=ON"],
                        ["skip", "payload-four-part", self.NOT_PASSED]])
                    self.assertEqual(self.cmakes(), [])

    def test_a_build_that_does_not_link(self):
        for log, line in (
                ("[1/9] cc x.c\nFAILED: x.o\nx.c:1: error: broke\nx.c:2: error: more", "x.c:1: error: broke"),
                ("FAILED: xenogears\nld: a.o: undefined reference to `f'\nninja: stopped",
                 "ld: a.o: undefined reference to `f'"),
                ("FAILED: gen/x.c\npc_link: no field.bin\nninja: stopped", "pc_link: no field.bin"),
                ("[1/9] cc x.c\nFAILED: x.o\nninja: stopped", "FAILED: x.o"),
                ("[1/9] cc x.c\nKilled", "Killed")):
            with self.subTest(line=line):
                rows = [["FAIL", "four-part", f"build: {line} (out/four-part.txt)"]]
                self.assertEqual(self.gates("four-part", BUILD_LOG=log), rows)
                rows.append(["skip", "payload-four-part", self.NOT_PASSED])
                self.assertEqual(self.gates("payload-four-part", BUILD_LOG=log), rows)
                rows[1] = ["FAIL", "payload-four-part", f"required, but skipped: {self.NOT_PASSED}"]
                self.assertEqual(self.gates(require="payload-four-part", BUILD_LOG=log), rows)
        self.assertFalse((self.dir / "out/payload-four-part.txt").exists())  # never audited

    def test_an_executable_without_all_four_parts(self):
        def verdict(linked: str) -> str:
            rows = self.gates("payload-four-part", LINKED=linked)
            self.assertEqual([row[:2] for row in rows], [["FAIL", "four-part"], ["skip", "payload-four-part"]])
            self.assertEqual(rows[1][2], self.NOT_PASSED)
            self.assertFalse((self.dir / "out/payload-four-part.txt").exists())
            return rows[0][2]

        lacks = f"{self.FOLDER}/xenogears does not hold all four parts: no "
        for part in self.PARTS:
            with self.subTest(missing=part):
                others = [obj for name, obj in self.PARTS.items() if name != part]
                self.assertEqual(verdict(" ".join([*others, self.LAUNCHER])), lacks + part)
        # the US executable with both engines, linked in a folder configured for both releases
        self.assertEqual(verdict(f"{self.PARTS['original']} {self.PARTS['enhanced']}"), f"{lacks}original-jp, enhanced-jp")
        # the last part's place is past the executable's loaded section: the map is not this executable's
        self.assertEqual(verdict(" ".join([self.LAUNCHER, *self.PARTS.values()])), f"{lacks}enhanced-jp")

    def test_an_executable_without_a_link_map(self):
        rows = self.gates("four-part", LINKED="no map")
        self.assertEqual([row[:2] for row in rows], [["FAIL", "four-part"]])
        self.assertRegex(rows[0][2], r"No such file or directory: '.*/xenogears\.map'")

    def test_retail_data_in_it_fails_the_payload_gate_alone(self):
        self.assertEqual(self.gates("payload-four-part", PAYLOAD_FAIL="1"),
                         [self.LINKED, ["FAIL", "payload-four-part", f"payload FAIL: --build {self.FOLDER}"]])

    def test_start_uses_the_explicit_build_and_its_lock(self):
        folder = "build/my four parts"
        self.cache(folder, "XG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL=ON\n")
        rows = self.gates("four-part-start", XG_FOUR_PART_BUILD=folder)
        self.assertEqual([row[:2] for row in rows], [["ok", "four-part"], ["ok", "four-part-start"]])
        self.assertEqual(rows[1][2], f"both-engines: ok: --build {folder}")
        self.assertEqual(self.cmakes(), [f"locked --build {folder} --target xenogears"])

    def test_start_skips_for_the_same_reason_as_the_audit(self):
        both = "payload-four-part four-part-start"
        why = "no configured build in build/mine"
        self.assertEqual(self.gates(both, XG_FOUR_PART_BUILD="build/mine"),
                         [["skip", "payload-four-part", why], ["skip", "four-part-start", why]])
        self.assert_nothing_done()
        rows = self.gates(both, BUILD_LOG="FAILED: xenogears")
        self.assertEqual(rows, [["FAIL", "four-part", "build: FAILED: xenogears (out/four-part.txt)"],
                                ["skip", "payload-four-part", self.NOT_PASSED],
                                ["skip", "four-part-start", self.NOT_PASSED]])
        rows = self.gates(require="four-part-start", LINKED="no map")
        self.assertEqual(rows[0][:2], ["FAIL", "four-part"])
        self.assertEqual(rows[1:], [["FAIL", "four-part-start", f"required, but skipped: {self.NOT_PASSED}"]])
        self.assertFalse((self.dir / "out/four-part-start.txt").exists())

    def test_a_failed_or_skipped_start(self):
        failed = ["FAIL", "four-part-start", f"both-engines: FAIL: --build {self.FOLDER}"]
        self.assertEqual(self.gates("payload-four-part four-part-start", START_FAIL="1"),
                         [self.LINKED, self.AUDITED, failed])
        why = "both-engines: skipped: no disc images"
        self.assertEqual(self.gates("four-part-start", NO_DISCS="1"), [self.LINKED, ["skip", "four-part-start", why]])
        self.assertEqual(self.gates(require="four-part-start", NO_DISCS="1"),
                         [self.LINKED, ["FAIL", "four-part-start", f"required, but skipped: {why}"]])

    def compat_args(self, gate: str) -> list[str]:
        return json.loads((self.dir / "out" / f"{gate}.json").read_text())

    def test_state_compat_alone_builds_once_even_with_no_tests(self):
        for only, require, tests in ((self.COMPAT, "", "1"), (self.COMPAT, "", "0"),
                                     ("", self.COMPAT, "0"), ("state-*", "", "0")):
            with self.subTest(only=only, require=require, tests=tests):
                shutil.rmtree(self.dir / "build", ignore_errors=True)
                self.assertEqual(self.gates(only, require, TESTS=tests), [self.LINKED, self.CHECKED])
                self.assertEqual(self.cmakes(), [self.CONFIGURE, self.BUILD])
                self.assertEqual(self.compat_args(self.COMPAT), [
                    "--aslr", "--corpora", "corpora", "--require-history", "--new", self.FOLDER,
                    "--work", "work dir/four-part", "--sample", "6", "--full", "2", "--max-older", "6",
                    "--backward-recent", "2", "--report", str(self.dir / "out/state-compat-four-part.json")])

    def test_state_compat_shares_the_build_with_the_audit_and_start(self):
        rows = self.gates(f"four-part payload-four-part four-part-start {self.COMPAT}", STATE_HISTORY="latest",
                          XG_STATE_COMPAT_ROTATE="7", XG_STATE_COMPAT_MAX_SAMPLED="4")
        self.assertEqual(rows, [self.LINKED, self.AUDITED, self.STARTED, self.CHECKED])
        self.assertEqual(self.cmakes(), [self.CONFIGURE, self.BUILD])
        self.assertEqual(self.compat_args(self.COMPAT), [
            "--aslr", "--corpora", "corpora", "--history", "latest", "--new", self.FOLDER,
            "--work", "work dir/four-part", "--sample", "6", "--full", "2",
            "--report", str(self.dir / "out/state-compat-four-part.json")])

    def test_both_state_compat_gates_take_the_same_rotation_and_cap(self):
        rows = self.gates(f"state-compat {self.COMPAT}", TESTS="1", XG_STATE_COMPAT_ROTATE="3/7",
                          XG_STATE_COMPAT_MAX_SAMPLED="4", XG_STATE_COMPAT_BACKWARD_RECENT="3",
                          XG_STATE_COMPAT_SAMPLE="5", XG_STATE_COMPAT_FULL="1",
                          XG_STATE_COMPAT_CASES="us-original/disc2 jp-enhanced/field")
        self.assertEqual(rows, [self.LINKED, self.CHECKED, ["ok", "state-compat", "state-compat: ok"]])
        plain = self.compat_args("state-compat")
        builds = [a for suffix in ("", "-enhanced", "-jp", "-jp-enhanced")
                  for a in ("--new", f"build/pc/gates-pie{suffix}")]
        self.assertEqual(plain, [
            "--aslr", "--corpora", "corpora", "--require-history", *builds,
            "--case", "us-original/disc2", "--case", "jp-enhanced/field", "--work", "work dir",
            "--sample", "5", "--full", "1", "--rotate", "3/7", "--max-older", "0", "--backward-recent", "3",
            "--max-sampled", "4", "--report", str(self.dir / "out/state-compat.json")])
        plain[plain.index("--new"):plain.index("--case")] = ["--new", self.FOLDER]
        plain[plain.index("--work") + 1] += "/four-part"
        plain[-1] = str(self.dir / "out/state-compat-four-part.json")
        self.assertEqual(self.compat_args(self.COMPAT), plain)

    def test_state_compat_skips_before_building_without_corpora_or_randomisation(self):
        for env, why in (({"XG_STATE_CORPORA": "empty"},
                          "no release corpora in empty (tools/state_corpus.py release makes them; XG_STATE_CORPORA)"),
                         ({"ASLR_OFF": "setarch -R"},
                          "address randomisation is off here (setarch -R); the state gates run at random addresses")):
            with self.subTest(env=env):
                self.assertEqual(self.gates(self.COMPAT, **env), [["skip", self.COMPAT, why]])
                self.assertEqual(self.gates(require=self.COMPAT, **env),
                                 [["FAIL", self.COMPAT, f"required, but skipped: {why}"]])
                self.assert_nothing_done()

    def test_state_compat_needs_a_passed_build_and_a_schema(self):
        self.assertEqual(self.gates(self.COMPAT, XG_FOUR_PART_BUILD="build/mine"),
                         [["skip", self.COMPAT, "no configured build in build/mine"]])
        self.assert_nothing_done()
        self.assertEqual(self.gates(self.COMPAT, BUILD_LOG="FAILED: xenogears"), [
            ["FAIL", "four-part", "build: FAILED: xenogears (out/four-part.txt)"],
            ["skip", self.COMPAT, self.NOT_PASSED]])
        self.assertEqual(self.gates(self.COMPAT, NO_SCHEMA="1"),
                         [self.LINKED, ["skip", self.COMPAT, f"no state schema in {self.FOLDER}"]])
        self.assertFalse((self.dir / "out/state-compat-four-part.txt").exists())

    def test_only_state_compat_needs_a_pie_and_checks_the_executable(self):
        folder = "build/my four parts"
        self.cache(folder, self.OLD_CACHE + "XG_DIST:BOOL=ON\nXG_PIE:BOOL=OFF\n")
        rows = self.gates(self.COMPAT, XG_FOUR_PART_BUILD=folder)
        self.assertEqual([row[:2] for row in rows], [["ok", "four-part"], ["ok", self.COMPAT]])
        args = self.compat_args(self.COMPAT)
        self.assertEqual(args[args.index("--new") + 1], folder)
        build = f"locked --build {folder} --target xenogears"
        self.assertEqual(self.cmakes(), [build])
        why = f"{folder}/xenogears is not position-independent (configure with -DXG_PIE=ON)"
        rows = self.gates(f"payload-four-part four-part-start {self.COMPAT}", XG_FOUR_PART_BUILD=folder, NO_PIE="1")
        self.assertEqual([row[:2] for row in rows[:-1]],
                         [["ok", "four-part"], ["ok", "payload-four-part"], ["ok", "four-part-start"]])
        self.assertEqual(rows[-1], ["skip", self.COMPAT, why])
        self.assertEqual(self.cmakes(), [build])
        self.cache(folder, self.OLD_CACHE + "XG_PIE:BOOL=ON\n")
        rows = self.gates(require=self.COMPAT, XG_FOUR_PART_BUILD=folder, NO_PIE="1")
        self.assertEqual(rows[-1], ["FAIL", self.COMPAT, f"required, but skipped: {why}"])
        self.assertEqual(self.cmakes(), [build])

    def test_a_state_compat_failure_fails_its_gate(self):
        self.assertEqual(self.gates(self.COMPAT, COMPAT_FAIL="1"),
                         [self.LINKED, ["FAIL", self.COMPAT, "state-compat: FAIL"]])


class BuildLockCli(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.folder = Path(self.tmp.name) / "build folder"
        env = dict(os.environ)
        env.pop("XG_BUILD_LOCKS", None)
        self.env = env

    def cli(self, *argv, **kw):
        return subprocess.run([sys.executable, str(LOCK), str(self.folder), *argv], env=self.env,
                              capture_output=True, text=True, timeout=60, **kw)

    def test_run_locked_child_environment(self):
        with patch.object(sys, "path", [str(LOCK.parent), *sys.path]):
            import build_lock

        folder = self.folder / ".." / "child"
        inherited = os.pathsep.join([str(self.folder.parent), str(self.folder)])
        parent = {"PARENT_ONLY": "yes", "XG_BUILD_LOCKS": inherited}
        locks = os.pathsep.join([inherited, str(folder.resolve())])
        cases = (
            ({}, {"XG_BUILD_LOCKS": locks}),
            (None, {"PARENT_ONLY": "yes", "XG_BUILD_LOCKS": locks}),
            ({"CHILD_ONLY": "yes"}, {"CHILD_ONLY": "yes", "XG_BUILD_LOCKS": locks}),
        )
        with patch.dict(os.environ, parent, clear=True):
            for env, expected in cases:
                with self.subTest(env=env), patch.object(subprocess, "run") as run:
                    supplied = None if env is None else env.copy()
                    build_lock.run_locked(folder, ["cmd"], env=supplied)
                    run.assert_called_once_with(["cmd"], env=expected)
                    self.assertEqual(supplied, env)

    def test_status_passes_on_and_the_folder_is_made(self):
        self.assertEqual(self.cli(sys.executable, "-c", "raise SystemExit(3)").returncode, 3)
        self.assertTrue((self.folder / ".build.lock").is_file())
        self.assertEqual(self.cli("no-such-program-anywhere").returncode, 127)

    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux signal fixture")
    def test_signal_exit_status(self):
        child = "import os, signal; os.kill(os.getpid(), signal.SIGTERM)"
        self.assertEqual(self.cli(sys.executable, "-c", child).returncode, 143)

    @unittest.skipIf(sys.platform == "win32", "flock")
    def test_a_second_holder_waits(self):
        sys.path.insert(0, str(LOCK.parent))
        try:
            import build_lock
        finally:
            sys.path.pop(0)
        with build_lock.folder_lock(self.folder):
            p = subprocess.Popen([sys.executable, str(LOCK), str(self.folder), sys.executable, "-c", "print('ran')"],
                                 env=self.env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            time.sleep(1.0)
            self.assertIsNone(p.poll(), "it ran while another held the folder")
        out, err = p.communicate(timeout=30)
        self.assertEqual((p.returncode, out), (0, "ran\n"))
        self.assertIn("waiting for", err)

    @unittest.skipIf(sys.platform == "win32", "flock")
    def test_folder_lock_releases_after_exception(self):
        sys.path.insert(0, str(LOCK.parent))
        try:
            import build_lock
        finally:
            sys.path.pop(0)

        class SentinelError(Exception):
            pass

        with self.assertRaises(SentinelError):
            with build_lock.folder_lock(self.folder):
                raise SentinelError

        self.assertTrue((self.folder / ".build.lock").is_file())
        result = self.cli(sys.executable, "-c", "print('ran')")
        self.assertEqual((result.returncode, result.stdout), (0, "ran\n"))
        self.assertNotIn("waiting for", result.stderr)

    def test_a_command_may_lock_its_own_folder_again(self):
        inner = (f"import subprocess, sys; sys.exit(subprocess.run([sys.executable, {str(LOCK)!r}, "
                 f"{str(self.folder)!r}, sys.executable, '-c', 'pass']).returncode)")
        self.assertEqual(self.cli(sys.executable, "-c", inner).returncode, 0)

    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux symlink and flock fixture")
    def test_a_command_may_lock_its_own_folder_through_a_symlink(self):
        self.folder.mkdir()
        alias = Path(self.tmp.name) / "build alias"
        alias.symlink_to(self.folder, target_is_directory=True)

        inner = (
            "import subprocess, sys\n"
            f"result = subprocess.run([sys.executable, {str(LOCK)!r}, {str(alias)!r}, "
            "sys.executable, '-c', \"print('ran through alias')\"], "
            "stderr=subprocess.PIPE, text=True, timeout=5)\n"
            "sys.stderr.write(result.stderr)\n"
            "sys.exit(result.returncode)\n"
        )
        result = self.cli(sys.executable, "-c", inner)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, "ran through alias\n")
        self.assertNotIn("waiting for", result.stderr)


if __name__ == "__main__":
    unittest.main()
