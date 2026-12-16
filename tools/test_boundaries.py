#!/usr/bin/env python3
"""Exercise boundary reports with synthetic fullasm input."""

from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import boundaries


class BoundariesTests(unittest.TestCase):
    def run_report(self, asm, *options):
        with TemporaryDirectory(dir=Path(__file__).resolve().parent.parent) as tmp:
            root = Path(tmp)
            asm_dir = root / "work" / "fullasm" / "us" / "synthetic" / "asm"
            asm_dir.mkdir(parents=True)
            (asm_dir / "fixture.s").write_text(asm, encoding="ascii")
            argv = ["boundaries.py", "us", "synthetic", "80010000", "80010010", *options]
            stdout = StringIO()
            with (
                patch.object(boundaries, "ROOT", root),
                patch.dict(boundaries.GP, {"us": 0x80060000}),
                patch("sys.argv", argv),
                redirect_stdout(stdout),
            ):
                boundaries.main()
        return stdout.getvalue()

    def test_function_range_includes_start_and_excludes_end(self):
        report = self.run_report("""\
glabel range_start
/* 0000 80010000 00000000 */  nop
endlabel
glabel range_end
/* 0010 80010010 00000000 */  nop
endlabel
""")
        self.assertEqual([line.split()[:3] for line in report.splitlines()],
                         [["80010000", "4", "range_start"]])

    def test_rodata_range_includes_start_and_excludes_end(self):
        report = self.run_report("dlabel D_80010000\ndlabel D_80010010\n", "--rodata")
        self.assertEqual([line.split()[:3] for line in report.splitlines()],
                         [["80010000", "%8=0", "D_80010000"]])

    def relocation_report(self, symbol):
        return self.run_report(f"""\
glabel gp_reader
/* 0000 80010000 00000000 */  lw  $v0, %gp_rel({symbol})($gp)
endlabel
glabel direct_reader
/* 0004 80010004 00000000 */  lui  $t0, %hi({symbol})
/* 0008 80010008 00000000 */  lw  $v0, %lo({symbol})($t0)
endlabel
""")

    def test_gp_window_includes_negative_limit(self):
        report = self.relocation_report("D_80058000")  # GP - 0x8000
        heading = "conflicts ($gp vs %hi/%lo => different files):"
        self.assertIn(heading, report.splitlines())
        self.assertIn("  D_80058000: gp in gp_reader; hi/lo in direct_reader",
                      report.split(heading, 1)[1].splitlines())

    def test_gp_window_excludes_positive_limit(self):
        report = self.relocation_report("D_80068000")  # GP + 0x8000
        self.assertRegex(report, r"(?m)^80010000 .*\bgp_reader\b.*\bgp=D_80068000\b")
        self.assertRegex(report, r"(?m)^80010004 .*\bdirect_reader\b.*\bhilo=- ")
        self.assertNotIn("conflicts (", report)


if __name__ == "__main__":
    unittest.main()
