#!/usr/bin/env python3
"""Synthetic regression tests for the busywait gate."""

import io
import json
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

import busywait


PLATFORM_PATH = "port/src/synthetic.c"
PLATFORM_JOB = (PLATFORM_PATH, "us", "clang", [], "unused")


class BusywaitTest(unittest.TestCase):
    def test_default_scan_reads_game_source_after_ast_dump(self):
        path = "synthetic.c"
        source = b"void poll(void) { while (1) {} }"
        condition = {"offset": source.index(b"1"), "tokLen": 1}
        loop = {
            "kind": "WhileStmt",
            "range": {"begin": {"offset": source.index(b"while")}, "end": {"offset": source.index(b"}"), "tokLen": 1}},
            "inner": [
                {"kind": "IntegerLiteral", "value": "1", "range": {"begin": condition, "end": condition}},
                {"kind": "CompoundStmt"},
            ],
        }
        ast = {
            "kind": "TranslationUnitDecl",
            "inner": [{
                "kind": "FunctionDecl",
                "name": "poll",
                "loc": {"file": path, "line": 1},
                "inner": [{"kind": "CompoundStmt", "inner": [loop]}],
            }],
        }
        result = subprocess.CompletedProcess([], 0, json.dumps(ast).encode(), b"")
        for read_error, expected_status in ((None, 0), (PermissionError("permission denied"), 1)):
            with self.subTest(read_error=read_error):
                output = io.StringIO()
                with (
                    patch.object(sys, "argv", ["busywait.py"]),
                    patch.object(busywait.subprocess, "run", return_value=result),
                    patch.object(Path, "read_bytes", return_value=source, side_effect=read_error) as read,
                    patch.object(busywait, "platform_reach", return_value=({}, {}, [])),
                    patch.object(busywait, "jobs_for", side_effect=lambda ver, files, clang: [(path, ver, "main", clang)]),
                    patch.object(busywait, "load_allow", return_value=({}, [])),
                    patch.object(busywait.concurrent.futures, "ProcessPoolExecutor") as executor,
                    redirect_stdout(output),
                ):
                    executor.return_value.__enter__.return_value.map.side_effect = map
                    status = busywait.main()
                self.assertEqual(read.call_count, 2)
                self.assertEqual(status, expected_status)
                if read_error:
                    self.assertIn(f"error: {path}: cannot read source text from {path}: permission denied", output.getvalue())
                else:
                    self.assertIn("1 US + 1 JP loops", output.getvalue())

    def test_loop_condition_uses_byte_offsets(self):
        path = "synthetic.c"
        condition = "123"
        condition_bytes = condition.encode("ascii")
        with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1]) as directory:
            root = Path(directory)
            with patch.object(busywait, "ROOT", root):
                for comment in ("/* control */", "/* café */"):
                    with self.subTest(comment=comment):
                        source = f"void poll(void) {{ {comment} while ({condition}) {{}} }}".encode("utf-8")
                        (root / path).write_bytes(source)
                        start = source.index(condition_bytes)
                        cond = {"kind": "IntegerLiteral", "value": condition,
                                "_f": path, "_o": start, "_e": start + len(condition_bytes)}
                        loop = {"kind": "WhileStmt", "_f": path, "_o": source.index(b"while"),
                                "_e": source.index(b"}") + 1, "inner": [cond, {"kind": "CompoundStmt"}]}
                        unit = busywait.Unit(path)
                        self.assertEqual(unit.text_of(cond), condition)
                        function = busywait.Function(
                            {"name": "poll", "inner": [{"kind": "CompoundStmt", "inner": [loop]}]}, unit
                        )
                        self.assertEqual(busywait.keyed(function.loops)[0]["key"], f"while ({condition})")

    def test_blank_platform_ir_is_an_error(self):
        for stdout in ("", " \t\n"):
            with self.subTest(stdout=stdout):
                result = subprocess.CompletedProcess([], 0, stdout, "")
                with patch.object(busywait.subprocess, "run", return_value=result):
                    unit = busywait.platform_unit(PLATFORM_JOB)
                self.assertIn("error", unit)
                self.assertIn(PLATFORM_PATH, unit["error"])

    def test_empty_platform_ir_fails_default_gate(self):
        result = subprocess.CompletedProcess([], 0, "", "")
        output = io.StringIO()
        with (
            patch.object(sys, "argv", ["busywait.py"]),
            patch.object(busywait.subprocess, "run", return_value=result),
            patch.object(busywait, "platform_files", return_value=[PLATFORM_PATH]),
            patch.object(busywait, "jobs_for", return_value=[]),
            patch.object(busywait, "load_allow", return_value=({}, [])),
            patch.object(busywait.tempfile, "mkdtemp", return_value="unused"),
            patch.object(busywait.shutil, "rmtree"),
            patch.object(busywait.concurrent.futures, "ProcessPoolExecutor") as executor,
            redirect_stdout(output),
        ):
            executor.return_value.__enter__.return_value.map.side_effect = map
            status = busywait.main()
        self.assertEqual(status, 1)
        self.assertIn(f"error: {PLATFORM_PATH}", output.getvalue())

    def test_platform_ir_without_definitions_succeeds(self):
        ir = "; ModuleID = 'synthetic.c'\ntarget triple = \"x86_64-unknown-linux-gnu\"\n"
        result = subprocess.CompletedProcess([], 0, ir, "")
        with patch.object(busywait.subprocess, "run", return_value=result):
            unit = busywait.platform_unit(PLATFORM_JOB)
        self.assertEqual(unit, {"path": PLATFORM_PATH, "funcs": {}})


class DiagnosticTest(unittest.TestCase):
    def test_diagnostic_exit_status_and_output(self):
        path = "synthetic.c"
        clean_unit = dict(path=path, module="main", nodes=[], funcs={}, loops=[])
        failed_unit = dict(path=path, error="mock compile failure")
        for args, heading in (
            (["--why", "poll"], "poll: no safe point:"),
            (["--irq"], "interrupt roots:"),
            (["--stubs"], "called but defined nowhere (pc_link stubs):"),
        ):
            for unit, expected_status in ((clean_unit, 0), (failed_unit, 1)):
                with self.subTest(args=args, expected_status=expected_status):
                    output = io.StringIO()
                    with (
                        patch.object(sys, "argv", ["busywait.py", *args]),
                        patch.object(busywait, "platform_reach", return_value=({}, {}, [])),
                        patch.object(busywait, "jobs_for", return_value=[(path, "us", "main", "clang")]),
                        patch.object(busywait, "game_unit", return_value=unit),
                        patch.object(busywait.concurrent.futures, "ProcessPoolExecutor") as executor,
                        redirect_stdout(output),
                    ):
                        executor.return_value.__enter__.return_value.map.side_effect = map
                        status = busywait.main()
                    self.assertIn(f"US {heading}", output.getvalue())
                    self.assertIn(f"JP {heading}", output.getvalue())
                    if expected_status:
                        self.assertIn(f"error: {path}: mock compile failure", output.getvalue())
                    else:
                        self.assertNotIn("error:", output.getvalue())
                    self.assertEqual(status, expected_status)


class AllowlistTest(unittest.TestCase):
    condition = "while ((a|b) | c)"
    row = f"synthetic.c | poll | {condition} | reviewed\n"

    def scan(self, rows, args, *, found=True):
        loop = dict(file="synthetic.c", func="poll", text=self.condition,
                    offset=0, line=1, irq=[], self=[], some=False)
        output = io.StringIO()
        with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1]) as directory:
            root = Path(directory)
            allow = root / "allow.txt"
            allow.write_text(rows)
            with (
                patch.object(sys, "argv", ["busywait.py", *args]),
                patch.object(busywait, "ROOT", root),
                patch.object(busywait, "ALLOW", allow),
                patch.object(busywait, "jobs_for", return_value=[]),
                patch.object(busywait, "platform_reach", return_value=({}, {}, [])),
                patch.object(busywait.concurrent.futures, "ProcessPoolExecutor"),
                patch.object(busywait, "Version") as version,
                redirect_stdout(output),
            ):
                version.return_value.findings.return_value = ([loop] if found else [], [])
                version.return_value.loops = [(None, loop)] if found else []
                status = busywait.main()
        return status, output.getvalue()

    def test_row_errors_fail_full_and_scoped_scans(self):
        for args in ([], ["--ver", "us"], ["--ver", "jp"], ["synthetic.c"]):
            for row, diagnostic in (
                (self.row, "duplicate entry (first listed on line 2)"),
                ("malformed\n", "expected '<file> | <function> | <loop> | <reason>'"),
                ("synthetic.c | poll | while (a) | \n", "expected '<file> | <function> | <loop> | <reason>'"),
            ):
                with self.subTest(args=args, row=row):
                    status, output = self.scan("# header\n" + self.row + row, args)
                    self.assertEqual(status, 1)
                    self.assertIn(f"error: allow.txt:3: {diagnostic}", output)
                    self.assertIn("0 not reviewed, 0 stale list entries, 1 errors", output)

    def test_condition_with_pipes_matches_clean_allowlist(self):
        status, output = self.scan(self.row, ["--all"])
        self.assertEqual(status, 0)
        self.assertIn(f"poll | {self.condition}", output)
        self.assertIn("    reviewed: reviewed", output)
        self.assertIn("1 reviewed, 0 not reviewed, 0 stale list entries", output)

    def test_unmatched_row_is_stale_only_in_full_scan(self):
        status, output = self.scan(self.row, [], found=False)
        self.assertEqual(status, 1)
        self.assertIn(f"allow.txt: no such loop any more: synthetic.c | poll | {self.condition}", output)
        self.assertIn("1 stale list entries", output)
        for args in (["--ver", "us"], ["--ver", "jp"], ["synthetic.c"]):
            with self.subTest(args=args):
                status, output = self.scan(self.row, args, found=False)
                self.assertEqual(status, 0)
                self.assertNotIn("no such loop any more", output)
                self.assertIn("0 stale list entries", output)


if __name__ == "__main__":
    unittest.main()
