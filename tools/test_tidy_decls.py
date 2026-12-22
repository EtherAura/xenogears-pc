#!/usr/bin/env python3
"""Exercise the tidy CLI on a synthetic file from the repository root."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


class TidyDeclsTest(unittest.TestCase):
    def test_comma_separated_declarators(self):
        source = """\
extern int live, dead;
extern int unused;
extern int spare, other;
int combine(int left, int right);
int ignored(int live, int right);
int read(void) { return combine(live, 1); }
"""
        with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
            path = Path(directory) / "fixture.c"
            path.write_text(source)
            subprocess.run(
                [sys.executable, "-B", "tools/tidy_decls.py", str(path)],
                check=True,
                capture_output=True,
                text=True,
            )
            lines = [line for line in path.read_text().splitlines() if line.strip()]

        self.assertEqual(
            lines,
            [
                '#include "common.h"',
                "extern int live, dead;",
                "int combine(int left, int right);",
                "int read(void) { return combine(live, 1); }",
            ],
        )

    def test_conditional_declarations_stay_in_place(self):
        branches = """\
#if defined(VERSION_JP)
int selected;
#ifdef EXTRA
int branch_only;
#endif
#else
short selected;
#endif
"""
        function = "int read_selected(void) { return selected + used; }"
        source = f"{branches}int unused;\nint used;\n{function}\n"
        with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
            path = Path(directory) / "fixture.c"
            path.write_text(source)
            subprocess.run(
                [sys.executable, "-B", "tools/tidy_decls.py", str(path)],
                check=True,
                capture_output=True,
                text=True,
            )
            lines = [line for line in path.read_text().splitlines() if line.strip()]

        self.assertEqual(
            lines,
            ['#include "common.h"', "int used;", *branches.splitlines(), function],
        )

    def assert_keeps_commented_call(self, item):
        source = f"""\
#include "common.h"

void first(void) {{}}

{item}

void last(void) {{}}
"""
        with tempfile.TemporaryDirectory(dir=Path.cwd()) as directory:
            path = Path(directory) / "fixture.c"
            path.write_text(source)
            subprocess.run(
                [sys.executable, "-B", "tools/tidy_decls.py", str(path)],
                check=True,
                capture_output=True,
                text=True,
            )
            self.assertEqual(path.read_text().lstrip(), source)

    def test_commented_include_asm_stays_in_place(self):
        self.assert_keeps_commented_call('/* keep this slot */\nINCLUDE_ASM("demo", middle);')

    def test_commented_include_rodata_stays_in_place(self):
        self.assert_keeps_commented_call('// keep this slot\nINCLUDE_RODATA("demo", middle);')


if __name__ == "__main__":
    unittest.main()
