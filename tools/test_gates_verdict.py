#!/usr/bin/env python3
"""tools/gates_verdict.py's verdicts on the summaries of tools/gates.sh, without a build, disc or game.

A failed build, game test or save-state check holds the release; any other failure is to be filed; a gate
the tool does not know holds it; skips hold nothing and are shown. A run that cannot be trusted gives no
verdict, exit status 2: every way to cut a summary short is tried. The summaries here are written out, and
one made by gates.sh's own record(), list parsing and closing lines (taken from the script unchanged and run
by bash) must read the same. Every gate name gates.sh can record is in the tool's table, once, and no other.
"""

import json
import os
import re
import shlex
import subprocess
import sys
import tempfile
import unittest
from collections import Counter
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path
from unittest.mock import patch

import gates_verdict
from test_gates_sh import gates_parts

ROOT = Path(__file__).resolve().parent.parent
GATES = ROOT / "tools" / "gates.sh"
TOOL = ROOT / "tools" / "gates_verdict.py"
# A run with a line for every gate of the hold class that a full run always records.
HOLD_GATES = ("ninja", "port-jp", "updater", "enhanced", "enhanced-jp", "both-engines-config-jp", "port-tests",
              "port-tests-jp", "jp-fights", "attack-viewer", "both-engines", "state-compat", "state-sweep", "state-untyped",
              "state-schema", "stateschema-c", "statevars", "statevars-updater", "windows-syntax")


def summary(*rows: tuple[str, str, str], last: str | None = None) -> str:
    """The end of gates.sh's output for (mark, gate, detail) rows; `last` in place of the true last line."""
    if last is None:
        failed, skipped = (sum(r[0] == mark for r in rows) for mark in ("FAIL", "skip"))
        last = (f"{failed} gate(s) failed" if failed else "all gates pass") + (
            f" ({skipped} skipped: they prove nothing here)" if skipped else "")
    lines = [f"  {mark:<4}  {gate:<14} {detail}" for mark, gate, detail in rows]
    return "\n".join(["gates (full outputs in build/gates/):", *lines, last, ""])


def full_run(*rows: tuple[str, str, str]) -> str:
    """summary() of the rows, and ok for each gate of HOLD_GATES that they leave out."""
    given = {r[1] for r in rows}
    return summary(*[("ok", g, "fine") for g in HOLD_GATES if g not in given], *rows)


def tool(text: str | bytes, *options: str) -> tuple[int, str, str]:
    """The tool's main() on a file of this text: its status, standard output and standard error."""
    out, err = StringIO(), StringIO()
    with tempfile.TemporaryDirectory() as tmp:
        log = Path(tmp) / "gates.log"
        log.write_bytes(text if isinstance(text, bytes) else text.encode())
        with (patch.object(sys, "argv", [TOOL.name, *options, str(log)]), redirect_stdout(out), redirect_stderr(err)):
            status = gates_verdict.main()
    return status, out.getvalue(), err.getvalue()


def command(text: str, *args: str) -> tuple[int, str, str]:
    """The tool as a program of its own, the text on its standard input."""
    p = subprocess.run([sys.executable, str(TOOL), *args], input=text.encode(), capture_output=True, timeout=30)
    return p.returncode, p.stdout.decode(), p.stderr.decode()


def gates_of(entries: list[dict]) -> list[str]:
    return [e["gate"] for e in entries]


class ToolCase(unittest.TestCase):
    maxDiff = None

    def judged(self, text: str | bytes) -> tuple[int, dict]:
        """The exit status and the JSON report; the text form must give the same status."""
        status, out, err = tool(text, "--json")
        self.assertEqual(err, "")
        self.assertEqual(tool(text)[0], status)
        return status, json.loads(out)


class Verdicts(ToolCase):
    def test_all_pass(self):
        status, report = self.judged(full_run(("ok", "l10n", "nothing new")))
        self.assertEqual(status, 0)
        self.assertEqual(report, {"verdict": "go", "outputs": "build/gates", "hold": [], "file": [],
                                  "skipped_hold": [], "skipped_file": [], "not_run_hold": []})
        status, out, err = tool(full_run())
        self.assertEqual((status, err), (0, ""))
        self.assertEqual(out, "gates_verdict: the release may go: 0 failed gate(s) hold it, 0 to file; 0 skipped and "
                              "0 not run that could have held it (full outputs in build/gates/)\n")

    def test_other_failures_are_filed_and_the_release_goes(self):
        files = ["check_bss", "hostcheck-enhanced-jp", "l10n", "menu-paths", "deb-package-us", "payload",
                 "payload-four-part", "darwin-link", "state-compat-tests", "tool-tests"]
        status, report = self.judged(full_run(*[("FAIL", g, f"{g}: 2 problem(s)") for g in files]))
        self.assertEqual((status, report["verdict"], report["hold"]), (0, "go", []))
        self.assertEqual([(e["gate"], e["detail"]) for e in report["file"]], [(g, f"{g}: 2 problem(s)") for g in files])

    def test_each_kind_of_game_check_holds(self):
        for kind, gates in (
                ("build", ("ninja", "configure", "configure-pie-jp", "port-jp", "updater", "enhanced", "enhanced-jp",
                           "both-engines-config-jp", "android-compile", "windows-syntax", "four-part", "configure-four-part")),
                ("game test", ("port-tests", "port-tests-jp", "jp-fights", "attack-viewer", "both-engines", "four-part-start")),
                ("save state", ("state-compat", "state-compat-four-part", "state-sweep", "state-untyped", "state-schema",
                                "stateschema-c", "statevars", "statevars-updater"))):
            for gate in gates:
                with self.subTest(gate=gate):
                    status, report = self.judged(full_run(("FAIL", gate, "it broke")))
                    self.assertEqual((status, report["verdict"]), (1, "held"))
                    self.assertEqual(report["hold"], [{"gate": gate, "kind": kind, "detail": "it broke"}])
                    self.assertEqual(report["file"], [])

    def test_a_mix_holds_and_files(self):
        text = full_run(("FAIL", "l10n", "l10n: 1 stale"), ("FAIL", "port-tests", "port-tests: 3 failed"),
                        ("FAIL", "modsig", "modsig: stale"))
        status, report = self.judged(text)
        self.assertEqual((status, gates_of(report["hold"]), gates_of(report["file"])),
                         (1, ["port-tests"], ["l10n", "modsig"]))
        out = tool(text)[1]
        self.assertRegex(out, r"(?s)hold the release:\n  port-tests +\[game test\] port-tests: 3 failed\n"
                              r"failed, to be filed:\n  l10n +\[catalog\] l10n: 1 stale\n  modsig .*"
                              r"gates_verdict: the release is held: 1 failed gate\(s\) hold it, 2 to file;")

    def test_skips_hold_nothing_and_are_shown_by_class(self):
        text = full_run(("skip", "state-compat", "no release corpora"), ("skip", "mali-shaders", "no malioc"),
                        ("skip", "brand-new", "no tool"))
        status, report = self.judged(text)
        self.assertEqual((status, report["verdict"]), (0, "go"))
        self.assertEqual(report["skipped_hold"],
                         [{"gate": "state-compat", "kind": "save state", "detail": "no release corpora"},
                          {"gate": "brand-new", "kind": "unclassified", "detail": "no tool"}])
        self.assertEqual(gates_of(report["skipped_file"]), ["mali-shaders"])
        out = tool(text)[1]
        self.assertRegex(out, r"(?s)a skip proves nothing\):\n  state-compat .*\n  brand-new .*"
                              r"skipped, others:\n  mali-shaders .*; 2 skipped and 0 not run that could have held it")

    def test_gates_of_the_hold_class_left_out_are_shown(self):
        # as after --only l10n or --no-tests: no line at all, so neither a pass nor a skip
        status, report = self.judged(summary(("ok", "ninja", "fine"), ("ok", "l10n", "fine")))
        self.assertEqual((status, report["not_run_hold"]), (0, [g for g in gates_verdict.CLASSES
                                                                if g in HOLD_GATES and g != "ninja"]))
        self.assertIn("not in this run, though a failure would hold the release:\n  port-jp ",
                      tool(summary(("ok", "ninja", "fine")))[1])

    def test_an_opt_in_build_is_not_missed_in_an_ordinary_run(self):
        for gate in ("four-part", "four-part-start", "state-compat-four-part", "android-compile"):
            with self.subTest(gate=gate):
                self.assertNotIn(gate, self.judged(summary(("ok", "ninja", "fine")))[1]["not_run_hold"])
                # asked for and skipped, it is shown like any other of its class
                report = self.judged(full_run(("skip", gate, "no configured build")))[1]
                self.assertEqual(gates_of(report["skipped_hold"]), [gate])

    def test_an_unknown_failed_gate_holds(self):
        for gate in ("brand-new", "hostcheck", "ninja-us", "state-compat2"):
            with self.subTest(gate=gate):
                status, report = self.judged(full_run(("FAIL", gate, "it broke"), ("FAIL", "l10n", "stale")))
                self.assertEqual((status, report["hold"]),
                                 (1, [{"gate": gate, "kind": "unclassified", "detail": "it broke"}]))
                self.assertEqual(gates_of(report["file"]), ["l10n"])

    def test_details_are_kept_as_they_are(self):
        for detail in ("", "  indented", "a\rb\fc\x85d", "all gates pass", "1 gate(s) failed", "日本語"):
            with self.subTest(detail=detail):
                report = self.judged(full_run(("FAIL", "l10n", detail)))[1]
                self.assertEqual(report["file"][0]["detail"], detail)
        # a character that `cut -c1-200` split
        status, report = self.judged(full_run(("FAIL", "l10n", "CUT")).encode().replace(b"CUT", b"\xe6\x97"))
        self.assertEqual((status, report["file"][0]["detail"]), (0, "\\xe6\\x97"))

    def test_lines_before_the_summary_are_not_read(self):
        text = "waiting for build/pc/gates\n  FAIL  ninja          an example\n" + full_run()
        self.assertEqual(self.judged(text)[0], 0)


class NoVerdict(ToolCase):
    def assert_none(self, text: str | bytes, message: str):
        status, out, err = tool(text)
        self.assertEqual((status, out), (2, ""))
        self.assertRegex(err, rf"\Agates_verdict: no verdict: .*{message}.*\n\Z")
        status, out, _ = tool(text, "--json")
        report = json.loads(out)
        self.assertEqual((status, set(report), report["verdict"]), (2, {"verdict", "error"}, "none"))
        self.assertRegex(report["error"], message)

    def test_no_summary(self):
        self.assert_none("", "no summary")
        self.assert_none("gates.sh: unknown option --all\n", "no summary")
        self.assert_none("  ok    ninja          fine\nall gates pass\n", "no summary")  # its head is gone

    def test_cut_short(self):
        text = full_run(("FAIL", "l10n", "stale"))
        self.assert_none(text[:text.index("1 gate(s)")], "cut short")
        self.assert_none(text[:text.index("\n") + 1], "cut short")
        self.assert_none(text[:text.index("te(s) failed")], "neither a gate's line nor")

    def test_no_cut_reads_as_a_verdict(self):
        for text in (full_run(("FAIL", "l10n", "stale")), full_run(("skip", "l10n", "why")), full_run(),
                     full_run(("FAIL", "l10n", "stale"), ("skip", "payload", "why"))):
            self.assertEqual(gates_verdict.judge(text[:-1])["verdict"], "go")  # only the last line's end is gone
            for end in range(len(text) - 1):
                with self.assertRaises(gates_verdict.NoVerdict, msg=repr(text[:end][-60:])):
                    gates_verdict.judge(text[:end])

    def test_counts_that_do_not_match(self):
        failed, skipped, fine = ("FAIL", "port-tests", "3 failed"), ("skip", "l10n", "why"), ("ok", "ninja", "fine")
        for rows, last, message in (
                ([fine, failed], "all gates pass", r"counts 0 failed gate\(s\), its lines show 1"),
                ([fine, failed], "2 gate(s) failed", r"counts 2 failed gate\(s\), its lines show 1"),
                ([fine], "1 gate(s) failed", r"counts 1 failed gate\(s\), its lines show 0"),
                ([fine, skipped], "all gates pass", r"counts 0 skipped gate\(s\), its lines show 1"),
                ([fine], "all gates pass (1 skipped: they prove nothing here)",
                 r"counts 1 skipped gate\(s\), its lines show 0")):
            with self.subTest(last=last, rows=rows):
                self.assert_none(summary(*rows, last=last), message)

    def test_lines_that_are_not_a_gates(self):
        good = summary(("ok", "ninja", "fine"), ("ok", "l10n", "fine"))
        for bad in ("  ok ninja fine", "  pass  l10n           fine", "  fail  l10n           broke",
                    "  FAIL  l10n broke", "  FAIL  ", "  ", "   FAIL  l10n           broke"):
            with self.subTest(line=bad):
                self.assert_none(good.replace("  ok    l10n           fine", bad), "line 3 is not a gate's line")
        for bad in ("cmake: a warning", "FAIL  l10n           broke", ""):
            with self.subTest(line=bad):
                self.assert_none(good.replace("  ok    l10n           fine", bad), "line 3 is neither a gate's line")
        self.assert_none(good.replace("all gates pass", "0 gate(s) failed"), "line 4 is neither")

    def test_more_than_one_run_or_none(self):
        self.assert_none(full_run() + full_run(), "2 summaries")
        self.assert_none(full_run() + "FAILED: xenogears\n", "text after the summary's last line")
        self.assert_none(summary(last="all gates pass"), "no gate in it")

    def test_usage_and_unreadable_input(self):
        with tempfile.TemporaryDirectory() as tmp:
            log = Path(tmp) / "gates.log"
            log.write_text(full_run())
            for path in (tmp, str(Path(tmp) / "missing.log")):
                status, out, err = command(full_run(), path)
                self.assertEqual((status, out), (2, ""))
                self.assertIn(f"gates_verdict: no verdict: cannot read {path}: ", err)
            for args in (("--json",), (str(log), str(log)), ("--unknown", str(log))):
                status, out, err = command(full_run(), *args)
                self.assertEqual((status, out), (2, ""))
                self.assertIn("usage: ", err)

    def test_the_program_on_standard_input(self):
        for text, expected, verdict in ((full_run(), 0, "go"), (full_run(("FAIL", "ninja", "broke")), 1, "held"),
                                        ("", 2, "none")):
            with self.subTest(verdict=verdict):
                self.assertEqual(command(text, "-"), tool(text))
                status, out, _ = command(text, "--json", "-")
                self.assertEqual((status, json.loads(out)["verdict"]), (expected, verdict))


class GatesShFormat(ToolCase):
    """The summary as gates.sh itself writes it."""

    def run_gates(self, body: str, only: str = "", require: str = "") -> tuple[int, str]:
        closing = re.search(r'(?ms)^for p in "\$\{ASKED_LIST\[@\]\}"; do$.*\Z', GATES.read_text())
        self.assertIsNotNone(closing, "gates.sh: the closing loops over --only and --require moved")
        script = "\n".join([
            "set -uo pipefail", f"ONLY={shlex.quote(only)}", f"REQUIRE={shlex.quote(require)}",
            "failed=0", "skipped=0", "summary=()", "recorded=()", 'ROOT="$PWD"', 'OUT="$ROOT/build/gates"',
            gates_parts(), body, closing.group(0)])
        with tempfile.TemporaryDirectory() as tmp:
            p = subprocess.run(["bash", "-c", script], cwd=tmp, env=dict(os.environ), capture_output=True, text=True,
                               timeout=30)
        self.assertEqual(p.stderr, "")
        return p.returncode, p.stdout

    def test_its_summary_reads_as_written_here(self):
        failed = [("ok", "ninja", "9 images match retail"), ("FAIL", "hostcheck-enhanced-us", "hostcheck: 1 new"),
                  ("FAIL", "port-jp", ""), ("skip", "state-compat", "no release corpora"), ("skip", "l10n", "no tool")]
        for rows in (failed, failed[:1], failed[:2], failed[:1] + failed[3:]):
            status = {"ok": "0", "FAIL": "1", "skip": "skip"}
            code, out = self.run_gates("\n".join(shlex.join(["record", gate, status[mark], detail])
                                                 for mark, gate, detail in rows))
            self.assertEqual(out, summary(*rows))
            self.assertEqual(code, sum(r[0] == "FAIL" for r in rows))
        status, report = self.judged(self.run_gates(
            "record ninja 0 fine; record hostcheck-enhanced-us 1 new; record port-jp 1 ''; "
            "skip state-compat 'no release corpora'; skip l10n 'no tool'")[1])
        self.assertEqual((status, report["outputs"]), (1, "build/gates"))
        self.assertEqual([gates_of(report[k]) for k in ("hold", "file", "skipped_hold", "skipped_file")],
                         [["port-jp"], ["hostcheck-enhanced-us"], ["state-compat"], ["l10n"]])

    def test_a_required_skip_is_a_failure_of_its_class(self):
        body = "record ninja 0 fine; skip state-compat 'no corpora'; skip mali-shaders 'no malioc'"
        status, report = self.judged(self.run_gates(body, require="mali-shaders")[1])
        self.assertEqual((status, gates_of(report["file"]), gates_of(report["skipped_hold"])),
                         (0, ["mali-shaders"], ["state-compat"]))
        status, report = self.judged(self.run_gates(body, require="all")[1])
        self.assertEqual((status, report["hold"]), (1, [{"gate": "state-compat", "kind": "save state",
                                                         "detail": "required, but skipped: no corpora"}]))

    def test_names_of_only_and_require_that_nothing_ran_under(self):
        body = "record ninja 0 fine"
        for word, hold, file in (
                ("port-tests", [("port-tests", "game test")], []),
                ("state-*", [("state-*", "save state")], []),       # (state-schema-tests is of the other class)
                ("[^a-r]*-compat", [("[^a-r]*-compat", "save state")], []),
                ("port", [("port", "build")], []),                  # (port-jp)
                ("hostcheck", [], ["hostcheck"]),                   # (its -us and -jp)
                ("declcheck-*", [], ["declcheck-*"]),
                ("no-such-gate", [("no-such-gate", "unclassified")], [])):
            for option in ("only", "require"):
                with self.subTest(word=word, option=option):
                    only = f"ninja,{word}" if option == "only" else ""
                    require = word if option == "require" else ""
                    status, report = self.judged(self.run_gates(body, only, require)[1])
                    self.assertEqual(([(e["gate"], e["kind"]) for e in report["hold"]], gates_of(report["file"])),
                                     (hold, file))
                    self.assertEqual(status, 1 if hold else 0)


class Table(unittest.TestCase):
    # gates.sh's functions that record a gate under the name they are given.
    BY_NAME = ("record", "skip", "gate", "private_gate", "configure_default", "pie_unready")
    CALL = re.compile(rf"(?:^|&&|\|\||[;{{}}()!]|\b(?:if|elif|then|else|do)\b)[ \t]*(?:{'|'.join(BY_NAME)})[ \t]+"
                      r'("[^"]*"|[^\s;&|]+)', re.M)

    def recorded_names(self, text: str) -> set[str]:
        """Every name gates.sh's calls can record, its variables replaced by what they stand for."""
        code = "\n".join(line for line in text.split("\n") if not line.lstrip().startswith("#"))
        for f in self.BY_NAME:  # (their own bodies pass on the name of their caller)
            code, found = re.subn(rf"(?ms)^{f}\(\) \{{$.*?^\}}$", "", code)
            self.assertEqual(found, 1, f"gates.sh: no {f}()")
        versions = re.findall(r"^for ver in ([^;]+); do$", code, re.M)
        self.assertEqual(len(versions), 1, "gates.sh: the loop over the versions moved")
        values = {"$ver": versions[0].split(),
                  "$suffix": [s.strip('"') for s in re.findall(r'^[ \t]*pie_build ("[^"]*"|\S+) ', code, re.M)]}
        names = set()
        for name in (n.strip('"') for n in self.CALL.findall(code)):
            if name == "$p":  # a word of --only or --require (GatesShFormat)
                continue
            made = [name]
            for variable, words in values.items():
                made = [m.replace(variable, w) for m in made for w in words] if variable in name else made
            for m in made:
                self.assertRegex(m, r"\A[\w-]+\Z", "gates.sh records a name this test cannot work out")
            names.update(made)
        return names

    def test_every_gate_is_in_one_class(self):
        listed = Counter(gate for _, _, gates in gates_verdict.TABLE for gate in gates.split())
        self.assertEqual([gate for gate, n in listed.items() if n > 1], [], "in the table more than once")
        self.assertLessEqual({cls for cls, _, _ in gates_verdict.TABLE}, {gates_verdict.HOLD, gates_verdict.FILE})
        names = self.recorded_names(GATES.read_text())
        self.assertEqual(sorted(names - set(listed)), [], "recorded by gates.sh, in no class of the table")
        self.assertEqual(sorted(set(listed) - names), [], "in the table, recorded by nothing in gates.sh")

    def test_the_names_are_worked_out(self):
        text = GATES.read_text()
        names = self.recorded_names(text)
        self.assertLessEqual({"ninja", "hostcheck-enhanced-jp", "link-tables-us", "configure", "configure-pie",
                              "configure-pie-enhanced", "configure-pie-jp", "state-untyped", "payload-android"}, names)
        for line, added in (('gate brand-new "$PY" x', {"brand-new"}), ("[ -f x ] || skip brand-new 'no x'", {"brand-new"}),
                            ('if x; then record "brand-$ver" 1 "y"; fi', {"brand-us", "brand-jp"})):
            with self.subTest(line=line):
                self.assertEqual(self.recorded_names(text.replace("\ngate l10n ", f"\n{line}\ngate l10n ", 1)) - names,
                                 added)
        with self.assertRaises(AssertionError):
            self.recorded_names(text.replace("\ngate l10n ", '\ngate "new$thing" x\ngate l10n ', 1))

    def test_hold_gates_of_a_full_run(self):
        self.assertEqual(sorted(HOLD_GATES), sorted(
            gate for gate, (cls, _) in gates_verdict.CLASSES.items()
            if cls == gates_verdict.HOLD and not gates_verdict.OFTEN_ABSENT.fullmatch(gate)))


if __name__ == "__main__":
    unittest.main()
