#!/usr/bin/env python3
"""Exercise split_c's CLI with synthetic C and JSON inputs."""
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOL = Path(__file__).resolve().with_name("split_c.py")
INCLUDE = b'#include "sample.h"\n'
LEADING = b"int leading(void) {\n    return 1;\n}\n"
MIDDLE = b"int middle(void) {\n    return leading();\n}\n"
FINAL = b"int final(void) {\n    return middle();\n}\n"
SOURCE = b"\n".join((INCLUDE, LEADING, MIDDLE, FINAL))


class SplitC(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(dir=Path.cwd(), prefix="split c ")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.source = self.root / "sample.c"
        self.source.write_bytes(SOURCE)

    def run_cli(self, names, *, functions=("middle", "final"), bare=False, **part_options):
        spec = self.root / "split.json"
        spec.write_text(json.dumps({
            "path": self.source.name if bare else str(self.source),
            "parts": [
                {"at": function, "name": name, "header": "", **part_options}
                for function, name in zip(functions, names)
            ],
        }))
        return subprocess.run(
            [sys.executable, "-B", str(TOOL), spec.name],
            cwd=self.root, capture_output=True, text=True,
        )

    def assert_rejected(self, names, diagnostic, **cli_options):
        original = self.source.read_bytes()
        result = self.run_cli(names, **cli_options)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(diagnostic, result.stderr)
        self.assertEqual(result.stdout, "")
        self.assertEqual(self.source.read_bytes(), original)
        self.assertCountEqual(self.root.iterdir(), [self.source, self.root / "split.json"])

    def test_duplicate_part_names(self):
        self.assert_rejected(("piece", "piece"), "Duplicate split destination")

    def test_part_named_like_source(self):
        self.assert_rejected(("piece", self.source.stem), "Duplicate split destination")

    def test_invalid_part_names(self):
        for name in ("", "missing/piece", "../piece", r"missing\piece", ".."):
            with self.subTest(name=name):
                self.assert_rejected(("piece", name), "Invalid split destination name")

    def test_reversed_boundaries(self):
        self.assert_rejected(
            ("one", "two"), "Invalid split boundary at middle", functions=("final", "middle"),
        )

    def test_repeated_boundary(self):
        self.assert_rejected(
            ("one", "two"), "Invalid split boundary at middle", functions=("middle", "middle"),
        )

    def test_boundary_at_first_function(self):
        self.assert_rejected(
            ("one",), "Invalid split boundary at leading", functions=("leading",),
        )

    def test_boundary_inside_conditional(self):
        for guard in (b"#if VERSION_JP", b"#ifdef PLATFORM_PC"):
            with self.subTest(guard=guard):
                self.source.write_bytes(b"\n".join((
                    INCLUDE, LEADING, guard, b"/* Guarded function. */", MIDDLE + b"#endif\n",
                )))
                self.assert_rejected(
                    ("one",), "Invalid split boundary at middle", functions=("middle",),
                )

    def test_later_boundary_inside_outer_conditional(self):
        self.source.write_bytes(b"\n".join((
            INCLUDE, LEADING, MIDDLE, b"#ifndef PLATFORM_PC", b"#if VERSION_JP",
            b"#elif VERSION_US", b"#endif", b"#else", FINAL + b"#endif\n",
        )))
        self.assert_rejected(("one", "two"), "Invalid split boundary at final")

    def test_boundary_after_conditional(self):
        original = b"\n".join((INCLUDE, LEADING, b"#if VERSION_JP", MIDDLE + b"#endif\n"))
        final = b"void final(void) {\n}\n"
        self.source.write_bytes(original + b"\n" + final)
        result = self.run_cli(("one",), functions=("final",))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.source.read_bytes(), original)
        self.assertEqual((self.root / "one.c").read_bytes(), INCLUDE + b"\n" + final)

    def test_pointer_prototype_in_new_part(self):
        prototype = b"const char *leading(void);"
        leading = b'const char *leading(void) {\n    return "default";\n}\n'
        middle = b"const char *middle(void) {\n    return leading();\n}\n"
        for header in (
            b"/* leading() returns the default. */",
            b"/* Default value:\n * leading() */",
            b"// leading() returns the default.",
            b'#define DEFAULT_NAME "leading()"',
            prototype,
        ):
            with self.subTest(header=header):
                self.source.write_bytes(INCLUDE + header + b"\n\n" + leading + b"\n" + middle)
                result = self.run_cli(("one",), functions=("middle",))
                self.assertEqual(result.returncode, 0, result.stderr)
                output = (self.root / "one.c").read_bytes()
                self.assertIn(INCLUDE + header + b"\n", output)
                self.assertEqual(output.count(prototype), 1)
                self.assertIn(middle, output)

    def test_kr_rewrites_only_named_calls_in_code(self):
        unchanged = (
            b"    redraw_np(2);\n"
            b"    ((void (*)())redraw)(2);\n"
            b'    puts("draw_np(");\n'
            b'    puts("\\"((void (*)())draw)(");\n'
            b"    (void)'draw_np(';\n"
            b"    /* draw_np(\n"
            b"     * draw_np( ((void (*)())draw)( */\n"
            b"    // draw_np( ((void (*)())draw)(\n"
        )
        middle = (b"void middle(void) {\n    draw_np(1);\n" + unchanged
                  + b"    ((void (*)())draw)(3);\n}\n")
        self.source.write_bytes(b"\n".join((INCLUDE + b"void redraw_np(int);\n", LEADING, middle)))
        result = self.run_cli(("one",), functions=("middle",), kr={"draw": "void"})
        self.assertEqual(result.returncode, 0, result.stderr)
        output = (self.root / "one.c").read_bytes()
        self.assertIn(b"void draw();\n", output)
        self.assertIn(b"    draw(1);\n" + unchanged + b"    draw(3);\n", output)

    def test_bare_input_filename_in_spaced_directory(self):
        result = self.run_cli(("one", "two"), bare=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.source.read_bytes(), INCLUDE + b"\n" + LEADING)
        self.assertEqual(
            (self.root / "one.c").read_bytes(),
            INCLUDE + b"\n/* defined in earlier files */\nint leading(void);\n\n" + MIDDLE,
        )
        self.assertEqual(
            (self.root / "two.c").read_bytes(),
            INCLUDE + b"\n/* defined in earlier files */\nint middle(void);\n\n" + FINAL,
        )
        self.assertEqual(result.stdout, "sample 5 lines\none 8 lines\ntwo 8 lines\n")


if __name__ == "__main__":
    unittest.main()
