#!/usr/bin/env python3
"""Synthetic US and JP report fixtures for the stubcheck review gate."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


class StubcheckReview(unittest.TestCase):
    JP_STUB = "func_test_jp caller_a,caller_b alias_test_jp"
    JP_DIAGNOSTIC = ("jp fixture: func_test_jp (referenced by caller_a,caller_b; "
                     "the symbol files name its address alias_test_jp)")

    def setUp(self):
        fixture = tempfile.TemporaryDirectory(dir=ROOT)
        self.addCleanup(fixture.cleanup)
        self.folder = Path(fixture.name)
        self.allow = self.folder / "allow.txt"
        self.allow_name = self.allow.relative_to(ROOT)

    def run_stubcheck(self, us_rows="", jp_rows=JP_STUB + "\n", reviews="", *, jp_first=False, allow=None):
        us, jp = self.folder / "us-stubs.txt", self.folder / "jp-stubs.txt"
        us.write_text("# xenogears-pc-link-stubs region=us engine=fixture\n" + us_rows)
        jp.write_text("# xenogears-pc-link-stubs region=jp engine=fixture\n" + jp_rows)
        allow = self.allow if allow is None else allow
        allow.write_text(reviews)
        first, second = (jp, us) if jp_first else (us, jp)
        p = subprocess.run(
            [sys.executable, "-B", "tools/stubcheck.py", "--build", str(first),
             "--build", str(second), "--allow", str(allow)],
            cwd=ROOT, capture_output=True, text=True, timeout=30,
        )
        self.assertEqual(p.stderr, "")
        return p.returncode, p.stdout.splitlines()

    def test_unreviewed_stub_in_second_build(self):
        self.assertEqual(self.run_stubcheck(), (1, [
            self.JP_DIAGNOSTIC,
            f"stubcheck: 1 stub(s) not reviewed in {self.allow_name}; checked us fixture 0; jp fixture 1",
        ]))

    def test_reviewing_jp_stub_passes(self):
        self.assertEqual(self.run_stubcheck(reviews="func_test_jp | Fixture review\n"), (0, [
            f"stubcheck: 0 stub(s) not reviewed in {self.allow_name}; checked us fixture 0; jp fixture 1",
        ]))

    def test_only_review_absent_from_both_builds_is_stale(self):
        reviews = ("func_test_us | US fixture review\n"
                   "func_test_jp | JP fixture review\n"
                   "func_test_absent | Stale fixture review\n")
        self.assertEqual(self.run_stubcheck(us_rows="func_test_us caller_a -\n", reviews=reviews), (0, [
            "note: 1 reviewed stub(s) no build checked here has: func_test_absent",
            f"stubcheck: 0 stub(s) not reviewed in {self.allow_name}; checked us fixture 1; jp fixture 1",
        ]))

    def test_unreviewed_stub_is_reported_in_either_build_order(self):
        for jp_first, checked in ((False, "us fixture 0; jp fixture 1"),
                                  (True, "jp fixture 1; us fixture 0")):
            with self.subTest(jp_first=jp_first):
                self.assertEqual(self.run_stubcheck(jp_first=jp_first), (1, [
                    self.JP_DIAGNOSTIC,
                    f"stubcheck: 1 stub(s) not reviewed in {self.allow_name}; checked {checked}",
                ]))

    def test_external_allowlist_is_named_by_its_own_path(self):
        with tempfile.TemporaryDirectory() as tmp:
            allow = Path(tmp) / "external-allow.txt"
            self.assertEqual(self.run_stubcheck(allow=allow), (1, [
                self.JP_DIAGNOSTIC,
                f"stubcheck: 1 stub(s) not reviewed in {allow}; checked us fixture 0; jp fixture 1",
            ]))


if __name__ == "__main__":
    unittest.main()
