"""Regression tests for argorder's regional preprocessor branch selection."""

import tempfile
import unittest
from pathlib import Path

from argorder import ROOT, scan


class RegionalBranchesTest(unittest.TestCase):
    def test_active_branch_and_source_location(self):
        cases = (
            ("#ifdef VERSION_JP", 2, 4),
            ("#ifndef VERSION_JP", 4, 2),
            ("#if defined(VERSION_JP)", 2, 4),
            ("#if (defined VERSION_JP)", 2, 4),
            ("#if 0\n\n#elif defined(VERSION_JP)", 4, 6),
            ("#if VERSION_JP", 2, 4),
            ("#if !VERSION_US && PLATFORM_PC", 2, 4),
        )
        with tempfile.TemporaryDirectory(dir=ROOT) as directory:
            path = Path(directory) / "regional branches.c"
            for directive, jp_line, us_line in cases:
                path.write_text(
                    f"{directive}\nf(*p++, *p++);\n#else\nf(*p++, *p++);\n#endif\n",
                    encoding="utf-8",
                )
                for region, line in (("us", us_line), ("jp", jp_line)):
                    with self.subTest(directive=directive, region=region):
                        self.assertEqual(
                            scan(path, region),
                            [f"{path.relative_to(ROOT)}:{line}: f(...) [p]"],
                        )

    def test_unknown_conditions_keep_both_branches(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as directory:
            path = Path(directory) / "unknown.c"
            for directive in ("#ifdef UNKNOWN", "#ifndef UNKNOWN", "#if defined UNKNOWN"):
                path.write_text(
                    f"{directive}\nf(*p++, *p++);\n#else\nf(*p++, *p++);\n#endif\n",
                    encoding="utf-8",
                )
                for region in ("us", "jp"):
                    with self.subTest(directive=directive, region=region):
                        self.assertEqual(
                            scan(path, region),
                            [f"{path.relative_to(ROOT)}:{line}: f(...) [p]" for line in (2, 4)],
                        )


if __name__ == "__main__":
    unittest.main()
