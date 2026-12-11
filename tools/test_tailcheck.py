#!/usr/bin/env python3
"""Check the tails report format and tailcheck review verdicts."""

import io
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

import pc_link
import tailcheck


HEADER = "# xenogears-pc-link-tails region=us engine=original\n"
ROOT = Path(__file__).resolve().parent.parent


class ReportParsing(unittest.TestCase):
    def setUp(self):
        self.fixture = Path(self.enterContext(tempfile.TemporaryDirectory(dir=ROOT)))

    def run_tailcheck(self, contents, *, build_directory=False):
        report_dir = self.fixture / "gen" if build_directory else self.fixture
        report_dir.mkdir(exist_ok=True)
        report = report_dir / "tails.txt"
        report.write_text(contents)
        allow = self.fixture / "allow.txt"
        allow.write_text("# No reviewed tails in this fixture\n")
        build = self.fixture if build_directory else report
        return subprocess.run(
            [sys.executable, "-B", "tools/tailcheck.py", "--build", str(build), "--allow", str(allow)],
            cwd=ROOT, capture_output=True, text=True, check=False,
        )

    def assert_format_error(self, contents):
        result = self.run_tailcheck(contents)
        self.assertEqual(result.returncode, 1, result)
        self.assertIn("tails.txt: not a tools/pc_link.py tails.txt", result.stderr)

    def test_empty_report(self):
        self.assert_format_error("")

    def test_headerless_report(self):
        self.assert_format_error("module object 0x000012AB declared 0xC extent 0x20 bss\n")

    def test_wrong_region(self):
        self.assert_format_error("# xenogears-pc-link-tails region=eu engine=original\n")

    def test_malformed_row(self):
        row = "module object 0x000012AB declared 0xC extent 0x20 unknown"
        result = self.run_tailcheck(HEADER + row + "\n")
        self.assertEqual(result.returncode, 1, result)
        self.assertIn(f"tails.txt: unreadable line {row!r}", result.stderr)

    def test_header_only_report(self):
        result = self.run_tailcheck(HEADER, build_directory=True)
        self.assertEqual(result.returncode, 0, result)
        self.assertIn("checked us original 0 (0 reviewed, 0 padding)", result.stdout)

    def test_report_comments_are_ignored(self):
        result = self.run_tailcheck(HEADER + "# Report columns\n# No tail rows\n")
        self.assertEqual(result.returncode, 0, result)
        self.assertIn("checked us original 0 (0 reviewed, 0 padding)", result.stdout)

    def test_pc_link_row_round_trip(self):
        shorter = [("module", "object", 0x12AB, 12, 32)]
        lines = pc_link.short_tails(shorter, placed=[], images={}, extents={})
        report = self.fixture / "tails.txt"
        report.write_text(HEADER + "".join(f"{line}\n" for line in lines))

        self.assertEqual(
            tailcheck.read_tails(report),
            ("us", "original", [("module", "object", 0x12AB, 12, 32, "bss")]),
        )


class AllowParsing(unittest.TestCase):
    def setUp(self):
        fixture = Path(self.enterContext(tempfile.TemporaryDirectory(dir=ROOT)))
        self.allow = fixture / "reviewed-tails.txt"
        self.report = fixture / "tails.txt"
        self.report.write_text(HEADER)

    def assert_allow_error(self, contents, line, message):
        self.allow.write_text(contents)
        result = subprocess.run(
            [sys.executable, "-B", "tools/tailcheck.py", "--build", str(self.report),
             "--allow", str(self.allow)],
            cwd=ROOT, capture_output=True, text=True, check=False,
        )
        self.assertEqual(result.returncode, 1, result)
        self.assertIn(f"{self.allow.name}:{line}: {message}", result.stderr)

    def test_valid_entries_ignore_comments_and_blanks(self):
        self.allow.write_text(
            "# Reviewed tails\n\n"
            "battle_loader | _Object2 | 0xA/0x1F | first reason\n"
            "  # Another comment\n \t\n"
            "battle_loader | _Object2 | 0xA/0x2B | second reason\n"
        )
        self.assertEqual(tailcheck.load_allow(self.allow), {
            ("battle_loader", "_Object2", "0xA/0x1F"): "first reason",
            ("battle_loader", "_Object2", "0xA/0x2B"): "second reason",
        })

    def test_invalid_identifiers(self):
        for invalid in ("", "two words", "bad-name"):
            for module, symbol in ((invalid, "object"), ("module", invalid)):
                with self.subTest(module=module, symbol=symbol):
                    self.assert_allow_error(
                        f"# Reviewed tails\n\n{module} | {symbol} | 0xA/0x1F | reason\n",
                        3, "not '<module>",
                    )

    def test_invalid_fields(self):
        for row in (
            "module | object | 0xA/0x1F",
            "module | object | 0xA/0x1F | reason | extra",
            "module | object | 0xA/0x1F | \t",
            "module | object | 0xa/0x1F | reason",
            "module | object | 0xA/0x1f | reason",
        ):
            with self.subTest(row=row):
                self.assert_allow_error(f"# Reviewed tails\n{row}\n", 2, "not '<module>")

    def test_exact_duplicate(self):
        row = "module | object | 0xA/0x1F | reason\n"
        self.assert_allow_error(row * 2, 2, "module object 0xA/0x1F is listed twice")


class BuildRegion(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.build = Path(directory.name)
        self.cache = self.build / "CMakeCache.txt"
        self.report = self.build / "gen" / "tails.txt"
        self.report.parent.mkdir()
        self.report.write_text(HEADER + "module object 0x000012AC declared 0xD extent 0x10 bss\n")
        self.allow = self.build / "allow.txt"
        self.allow.write_text("# No reviewed tails in this fixture\n")

    def run_tailcheck(self, build):
        return subprocess.run(
            [sys.executable, "-B", "tools/tailcheck.py", "--build", str(build),
             "--allow", str(self.allow)],
            cwd=ROOT, capture_output=True, text=True, check=False,
        )

    def assert_us_summary(self, build):
        result = self.run_tailcheck(build)
        self.assertEqual(result.returncode, 0, result)
        self.assertIn("checked us original 1 (0 reviewed, 1 padding)", result.stdout)

    def test_mismatching_cache(self):
        self.cache.write_text("XG_VERSION:STRING=JP\n")
        result = self.run_tailcheck(self.build)
        self.assertEqual(result.returncode, 1, result)
        self.assertIn(str(self.report), result.stderr)
        self.assertRegex(result.stderr.lower(), r"\bus\b")
        self.assertRegex(result.stderr.lower(), r"\bjp\b")
        self.assertEqual(result.stdout, "")

    def test_matching_cache(self):
        self.cache.write_text("XG_VERSION:STRING=US\n")
        self.assert_us_summary(self.build)

    def test_no_cache(self):
        self.assert_us_summary(self.build)

    def test_cache_without_region(self):
        self.cache.write_text("CMAKE_BUILD_TYPE:STRING=Release\n")
        self.assert_us_summary(self.build)

    def test_direct_report_ignores_cache(self):
        self.cache.write_text("XG_VERSION:STRING=JP\n")
        report = self.report.rename(self.build / "tails.txt")
        self.assert_us_summary(report)


class TailVerdicts(unittest.TestCase):
    def setUp(self):
        fixture = Path(self.enterContext(tempfile.TemporaryDirectory(dir=ROOT)))
        self.build = fixture / "us-build"
        report = self.build / "gen" / "tails.txt"
        report.parent.mkdir(parents=True)
        (self.build / "CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
        report.write_text(
            HEADER
            + "module align_bss 0x00001000 declared 0x3 extent 0x4 bss\n"
            "module align_zero 0x00001004 declared 0x3 extent 0x4 data\n"
            "module align_nonzero 0x00001008 declared 0x3 extent 0x4 data\n"
            "module align_ref 0x0000100C declared 0x3 extent 0x4 data\n"
        )
        self.direct = fixture / "jp-tails.txt"
        self.direct.write_text(
            "# xenogears-pc-link-tails region=jp engine=enhanced\n"
            "module wide_zero 0x00001010 declared 0x3 extent 0x8 data\n"
            "module wide_bss 0x00001018 declared 0x3 extent 0x8 bss\n"
        )
        self.allow = fixture / "allow.txt"
        self.images = {
            "us": pc_link.Image(
                "module",
                mem={0x1007: 0, 0x100B: 1, 0x100F: 0},
                refs={0x100F: ("target", 0)},
            ),
            "jp": pc_link.Image("module", mem=dict.fromkeys(range(0x1013, 0x1018), 0)),
        }

    def run_tailcheck(self, allowed):
        self.allow.write_text(allowed)
        stdout = io.StringIO()
        argv = [
            "tailcheck.py", "--build", str(self.build), "--build", str(self.direct),
            "--allow", str(self.allow),
        ]
        with (
            patch.object(sys, "argv", argv),
            patch.object(pc_link, "load_images", side_effect=lambda region: (
                {"module": self.images[region]}, {},
            )),
            redirect_stdout(stdout),
        ):
            status = tailcheck.main()
        return status, stdout.getvalue().splitlines()

    def test_padding_and_review_across_reports(self):
        allowed = (
            "module | wide_bss | 0x3/0x8 | Only the declared bytes are used\n"
            "module | unused | 0x3/0x8 | Absent from both reports\n"
        )
        stale = "note: 1 reviewed line(s) no build checked here has: module unused 0x3/0x8"
        summary = "tailcheck: {} tail(s) not reviewed in tools/tailcheck_allow.txt; checked "

        status, lines = self.run_tailcheck(allowed)
        self.assertEqual(status, 1)
        self.assertEqual(lines, [
            "us original: module | align_nonzero | 0x3/0x4 | "
            "(0x00001008, 1 data byte(s) past the declared end)",
            "us original: module | align_ref | 0x3/0x4 | "
            "(0x0000100C, 1 data byte(s) past the declared end)",
            "jp enhanced: module | wide_zero | 0x3/0x8 | "
            "(0x00001010, 5 data byte(s) past the declared end)",
            stale,
            summary.format(3) + "us original 4 (0 reviewed, 2 padding); jp enhanced 2 (1 reviewed, 0 padding)",
        ])

        status, lines = self.run_tailcheck(
            allowed
            + "module | align_nonzero | 0x3/0x4 | Reviewed nonzero tail\n"
            "module | align_ref | 0x3/0x4 | Reviewed reference slot\n"
            "module | wide_zero | 0x3/0x8 | Reviewed wider tail\n"
        )
        self.assertEqual(status, 0)
        self.assertEqual(lines, [
            stale,
            summary.format(0) + "us original 4 (2 reviewed, 2 padding); jp enhanced 2 (2 reviewed, 0 padding)",
        ])


if __name__ == "__main__":
    unittest.main()
