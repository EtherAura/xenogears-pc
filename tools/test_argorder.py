"""Regression tests for argorder's regional preprocessor branch selection."""

import tempfile
import unittest
from pathlib import Path

from argorder import ROOT, scan


class RegionalBranchesTest(unittest.TestCase):
    def test_directive_inside_block_comment(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as directory:
            path = Path(directory) / "comment.c"
            path.write_text("/*\n#if 0\n*/\nf(*p++, *p++);\n", encoding="utf-8")
            for region in ("us", "jp"):
                with self.subTest(region=region):
                    self.assertEqual(
                        scan(path, region),
                        [f"{path.relative_to(ROOT)}:4: f(...) [p]"],
                    )

    def test_active_branch_and_source_location(self):
        cases = (
            ("#ifdef VERSION_JP", 2, 4),
            ("#ifndef VERSION_JP", 4, 2),
            ("#if defined(VERSION_JP)", 2, 4),
            ("#if (defined VERSION_JP)", 2, 4),
            ("#if 0\n\n#elif defined(VERSION_JP)", 4, 6),
            ("#if VERSION_JP", 2, 4),
            ("#if VERSION_JP != 0", 2, 4),
            ("#if !defined(VERSION_US) && VERSION_JP == 1", 2, 4),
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

    def test_unknown_elif_after_taken_branch_stays_inactive(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as directory:
            path = Path(directory) / "taken.c"
            path.write_text(
                "#if 1\nf(*p++, *p++);\n"
                "#elif SOME_UNKNOWN_MACRO\ng(*p++, *p++);\n"
                "#else\nh(*p++, *p++);\n#endif\n",
                encoding="utf-8",
            )
            for region in ("us", "jp"):
                with self.subTest(region=region):
                    self.assertEqual(
                        scan(path, region),
                        [f"{path.relative_to(ROOT)}:2: f(...) [p]"],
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


class CommentsAndLiteralsTest(unittest.TestCase):
    def test_comment_openers_inside_strings(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as directory:
            path = Path(directory) / "literal.c"
            for literal in ('"https://example"', '"a/*b"'):
                with self.subTest(literal=literal):
                    path.write_text(
                        f"\nf({literal}, *p++, *p++);\n/* later comment */\n",
                        encoding="utf-8",
                    )
                    self.assertEqual(
                        scan(path, "us"),
                        [f"{path.relative_to(ROOT)}:2: f(...) [p]"],
                    )

    def test_comments_preserve_source_location(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as directory:
            path = Path(directory) / "comments.c"
            path.write_text(
                '// " f(*q++, *q++);\n'
                '/* "\nf(*q++, *q++);\n*/\n'
                'f(*p++, *p++);\n',
                encoding="utf-8",
            )
            self.assertEqual(
                scan(path, "us"),
                [f"{path.relative_to(ROOT)}:5: f(...) [p]"],
            )


if __name__ == "__main__":
    unittest.main()
