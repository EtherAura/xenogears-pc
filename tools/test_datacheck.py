#!/usr/bin/env python3
"""datacheck.py's section compare and exit status, on synthetic bytes: no disc, no toolchain."""
import contextlib
import io
from pathlib import Path
import struct
import sys
import unittest
from unittest import mock

import datacheck

BASE = 0x80010000


def words(*ws: int) -> bytes:
    return struct.pack(f"<{len(ws)}I", *ws)


class CompareSection(unittest.TestCase):
    def test_matching_section_is_ok(self):
        data = words(1, 2, 3)
        ok, lines = datacheck.compare_section(".data", BASE, data, {}, {".data": BASE}, {}, data, 0)
        self.assertTrue(ok)
        self.assertEqual(lines, [f"== .data: 0xc bytes at {BASE:#010x}..{BASE + 12:#010x}: OK"])

    def test_retail_offset_is_used(self):
        retail = b"\xff" * 8 + words(7, 8)
        ok, _ = datacheck.compare_section(".data", BASE, words(7, 8), {}, {}, {}, retail, 8)
        self.assertTrue(ok)

    def test_mismatching_section_differs(self):
        ok, lines = datacheck.compare_section(".data", BASE, words(1, 2, 3), {}, {}, {},
                                              words(1, 9, 3), 0)
        self.assertFalse(ok)
        self.assertEqual(lines[0], f"== .data: 0xc bytes at {BASE:#010x}..{BASE + 12:#010x}: "
                                   "1 words differ")
        self.assertEqual(lines[1:], [f"  {BASE + 4:08X} mine 02000000 retail 09000000 "])

    def test_short_retail_differs(self):
        ok, _ = datacheck.compare_section(".data", BASE, words(1, 2), {}, {}, {}, words(1), 0)
        self.assertFalse(ok)

    def test_relocations_resolved(self):
        # word 0: .rodata+0x10 (section-relative); word 1: a named symbol +4
        mine = words(0x10, 4)
        rels = {0: ("R_MIPS_32", ".rodata"), 4: ("R_MIPS_32", "some_table")}
        retail = words(0x80020010, 0x80030004)
        ok, lines = datacheck.compare_section(".data", BASE, mine, rels, {".rodata": 0x80020000},
                                              {"some_table": 0x80030000}, retail, 0, verbose=True)
        self.assertTrue(ok, lines)
        self.assertIn("-> some_table+0x4 = 0x80030004", lines[2])

    def test_unresolved_symbol_differs(self):
        rels = {0: ("R_MIPS_32", "nowhere")}
        ok, lines = datacheck.compare_section(".data", BASE, words(0), rels, {}, {},
                                              words(0x80030000), 0)
        self.assertFalse(ok)
        self.assertIn("unresolved nowhere", lines[1])

    def test_empty_section_is_an_error(self):
        # objcopy --only-section of a name the object lacks (e.g. .rdata) yields b""
        with self.assertRaises(datacheck.SectionError):
            datacheck.compare_section(".rdata", BASE, b"", {}, {}, {}, words(1, 2), 0)


class SectionRelocs(unittest.TestCase):
    READELF = (
        "\nRelocation section '.rel.text' at offset 0x400 contains 1 entry:\n"
        " Offset     Info    Type            Sym.Value  Sym. Name\n"
        "00000008  00000105 R_MIPS_HI16       00000000   .data\n"
        "\nRelocation section '.rel.data' at offset 0x500 contains 2 entries:\n"
        " Offset     Info    Type            Sym.Value  Sym. Name\n"
        "00000000  00000202 R_MIPS_32         00000000   .rodata\n"
        "0000000c  00000302 R_MIPS_32         00000000   some_table\n")

    def test_only_the_named_section(self):
        self.assertEqual(datacheck.section_relocs(self.READELF, ".data"),
                         {0: ("R_MIPS_32", ".rodata"), 0xC: ("R_MIPS_32", "some_table")})
        self.assertEqual(datacheck.section_relocs(self.READELF, ".rodata"), {})


class Main(unittest.TestCase):
    VRAM = 0x80010000
    RETAIL = words(1, 2, 3, 4)

    def run_main(self, argv, sections):
        """main(argv) with the compile, readelf, objcopy and disc steps replaced by `sections`."""
        out, err = io.StringIO(), io.StringIO()
        with mock.patch.object(datacheck.trymatch, "compile_c", return_value=Path("obj.o")), \
             mock.patch.object(datacheck.trymatch, "symbol_table", return_value={}), \
             mock.patch.object(datacheck, "run", return_value=""), \
             mock.patch.object(datacheck, "retail_image", return_value=(self.RETAIL, self.VRAM, 0)), \
             mock.patch.object(datacheck, "object_section",
                               side_effect=lambda obj, sec, work: sections.get(sec, b"")), \
             contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            status = datacheck.main(["us", "main", "synthetic.c", *argv])
        return status, out.getvalue(), err.getvalue()

    def test_matching_section_is_status_0(self):
        status, out, _ = self.run_main(["--sec", ".data=0x80010004"], {".data": words(2, 3)})
        self.assertEqual(status, 0)
        self.assertIn(": OK", out)
        self.assertTrue(out.endswith("ALL OK\n"))

    def test_mismatching_section_is_nonzero(self):
        status, out, _ = self.run_main(["--sec", ".data=0x80010004"], {".data": words(2, 9)})
        self.assertNotEqual(status, 0)
        self.assertTrue(out.endswith("MISMATCH\n"))

    def test_absent_section_is_an_error(self):
        status, out, err = self.run_main(["--sec", ".rdata=0x80010000"], {".data": words(1)})
        self.assertNotEqual(status, 0)
        self.assertIn(".rdata", err)
        self.assertNotIn("ALL OK", out)

    def test_one_absent_among_matching_is_an_error(self):
        status, _, err = self.run_main(["--sec", ".data=0x80010000", "--sec", ".rdata=0x80010008"],
                                       {".data": words(1, 2)})
        self.assertNotEqual(status, 0)
        self.assertIn(".rdata", err)

    def test_no_sec_is_an_error(self):
        err = io.StringIO()
        with contextlib.redirect_stderr(err), self.assertRaises(SystemExit) as cm:
            datacheck.main(["us", "main", "nonexistent_source.c"])
        self.assertNotEqual(cm.exception.code, 0)
        self.assertIn("--sec", err.getvalue())


if __name__ == "__main__":
    sys.exit(unittest.main())
