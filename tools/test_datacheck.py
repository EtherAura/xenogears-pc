#!/usr/bin/env python3
"""datacheck.py's section compare and exit status, on synthetic bytes: no disc, no toolchain."""
import contextlib
import errno
import io
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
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

    def test_unresolved_symbol_fails_with_identical_words(self):
        data = words(0)
        rels = {0: ("R_MIPS_32", "nowhere")}
        ok, lines = datacheck.compare_section(".data", BASE, data, rels, {}, {}, data, 0,
                                              verbose=False)
        self.assertFalse(ok)
        self.assertIn("unresolved relocations: 1", lines[0])
        self.assertIn("unresolved nowhere", lines[1])

    def test_empty_section_is_an_error(self):
        # objcopy --only-section of a name the object lacks (e.g. .rdata) yields b""
        with self.assertRaises(datacheck.SectionError):
            datacheck.compare_section(".rdata", BASE, b"", {}, {}, {}, words(1, 2), 0)

    def test_negative_retail_offset_is_an_error(self):
        # never slice retail from its end
        with self.assertRaises(datacheck.SectionError):
            datacheck.compare_section(".data", BASE, words(1), {}, {}, {}, words(1, 2, 1), -4)

    def test_image_bounds_checked(self):
        retail = words(1, 2)
        with self.assertRaises(datacheck.SectionError):
            datacheck.compare_section(".data", BASE - 4, words(1), {}, {}, {}, retail, 0,
                                      image=(BASE, len(retail)))
        with self.assertRaises(datacheck.SectionError):
            datacheck.compare_section(".data", BASE + 4, words(2, 3), {}, {}, {}, retail, 4,
                                      image=(BASE, len(retail)))
        ok, _ = datacheck.compare_section(".data", BASE + 4, words(2), {}, {}, {}, retail, 4,
                                          image=(BASE, len(retail)))
        self.assertTrue(ok)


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

    def assert_retail_load_error(self, version, module, error, diagnostic):
        out, err = io.StringIO(), io.StringIO()
        with mock.patch.object(datacheck.trymatch, "build_settings", return_value={}), \
             mock.patch.object(datacheck.trymatch, "retail_image", side_effect=error), \
             mock.patch.object(datacheck.trymatch, "symbol_table", return_value={}), \
             mock.patch.object(datacheck.trymatch, "compile_c") as compile_c, \
             contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            status = datacheck.main([version, module, "synthetic.c", "--sec", ".data=0x80010000"])
        self.assertEqual(status, 2)
        self.assertEqual(err.getvalue(), f"datacheck: error: {diagnostic}\n")
        self.assertNotIn("Traceback", err.getvalue())
        self.assertEqual(out.getvalue(), "")
        compile_c.assert_not_called()

    def test_unknown_version_is_a_loader_error(self):
        path = "config/unknown/disc.yaml"
        error = FileNotFoundError(errno.ENOENT, "No such file or directory", path)
        self.assert_retail_load_error("unknown", "main", error,
                                      f"[Errno 2] No such file or directory: {path!r}")

    def test_unknown_module_is_a_loader_error(self):
        diagnostic = "Unknown module 'unknown' for version 'us'"
        self.assert_retail_load_error("us", "unknown", ValueError(diagnostic), diagnostic)

    def test_missing_extracted_image_is_a_loader_error(self):
        path = "disc/jp/main.exe"
        error = FileNotFoundError(errno.ENOENT, "No such file or directory", path)
        self.assert_retail_load_error("jp", "main", error,
                                      f"[Errno 2] No such file or directory: {path!r}")

    def run_main(self, argv, sections=None, retail=None, header=0):
        """Run main with synthetic inputs and optional pre-extracted sections."""
        out, err = io.StringIO(), io.StringIO()
        image = (self.RETAIL if retail is None else retail, self.VRAM, header)
        extraction = contextlib.nullcontext()
        if sections is not None:
            extraction = mock.patch.object(datacheck, "object_section",
                                           side_effect=lambda obj, sec, work: sections.get(sec, b""))
        with mock.patch.object(datacheck.trymatch, "compile_c", return_value=Path("obj.o")), \
             mock.patch.object(datacheck.trymatch, "symbol_table", return_value={}), \
             mock.patch.object(datacheck, "run", return_value=""), \
             mock.patch.object(datacheck, "retail_image", return_value=image), \
             extraction, \
             contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            status = datacheck.main(["us", "main", "synthetic.c", *argv])
        return status, out.getvalue(), err.getvalue()

    def assert_objcopy_failure(self, output):
        def objcopy(cmd):
            if output is not None:
                Path(cmd[-1]).write_bytes(output)
            return subprocess.CompletedProcess(cmd, 1)

        with mock.patch.object(datacheck.subprocess, "run", side_effect=objcopy) as run, \
             mock.patch.object(datacheck, "compare_section") as compare:
            status, out, err = self.run_main(["--sec", ".data=0x80010000"])
        run.assert_called_once()
        compare.assert_not_called()
        self.assertEqual(status, 1)
        self.assertIn(".data: objcopy failed during extraction", err)
        self.assertNotIn("ALL OK", out)

    def test_objcopy_failure_without_output(self):
        self.assert_objcopy_failure(None)

    def test_objcopy_failure_with_matching_partial_output(self):
        self.assert_objcopy_failure(words(1, 2))

    def test_matching_section_is_status_0(self):
        status, out, _ = self.run_main(["--sec", ".data=0x80010004"], {".data": words(2, 3)})
        self.assertEqual(status, 0)
        self.assertIn(": OK", out)
        self.assertTrue(out.endswith("ALL OK\n"))

    def test_symbol_override_resolves_relocation(self):
        relocs = {0: ("R_MIPS_32", "some_table")}
        with mock.patch.object(datacheck, "section_relocs", return_value=relocs):
            status, out, err = self.run_main(
                ["--sec", ".data=0x80010004", "--sym", "some_table=0x80020000"],
                {".data": words(4)}, retail=words(1, 0x80020004))
        self.assertEqual(status, 0, err)
        self.assertTrue(out.endswith("ALL OK\n"))

    def test_mismatching_section_is_nonzero(self):
        status, out, _ = self.run_main(["--sec", ".data=0x80010004"], {".data": words(2, 9)})
        self.assertNotEqual(status, 0)
        self.assertTrue(out.endswith("MISMATCH\n"))

    def test_unresolved_relocation_is_nonzero(self):
        relocs = {0: ("R_MIPS_32", "nowhere")}
        with mock.patch.object(datacheck, "section_relocs", return_value=relocs):
            status, out, _ = self.run_main(["--sec", ".data=0x80010000"],
                                           {".data": words(0)}, retail=words(0))
        self.assertEqual(status, 1)
        self.assertIn("unresolved nowhere", out)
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

    def test_base_below_vram_is_an_error(self):
        # 16 bytes below vram: unchecked, retail[-16:-8] is the file's first two words
        # (here also its tail), which would "match" words(1, 2).
        status, out, err = self.run_main(["--sec", ".data=0x8000FFF0"], {".data": words(1, 2)})
        self.assertNotEqual(status, 0)
        self.assertIn(".data", err)
        self.assertIn("outside the module image", err)
        self.assertNotIn("==", out)
        self.assertNotIn("retail", out)
        self.assertTrue(out.endswith("MISMATCH\n"))

    def test_section_running_past_image_end_is_an_error(self):
        status, out, err = self.run_main(["--sec", ".data=0x8001000C"], {".data": words(4, 5)})
        self.assertNotEqual(status, 0)
        self.assertIn("outside the module image", err)
        self.assertNotIn("==", out)

    def test_section_starting_past_image_end_is_an_error(self):
        status, out, err = self.run_main(["--sec", ".data=0x80010010"], {".data": words(1)})
        self.assertNotEqual(status, 0)
        self.assertIn("outside the module image", err)
        self.assertNotIn("==", out)

    def test_header_does_not_count_toward_image_size(self):
        # A 0x800 header makes the file 0x810 bytes, but the image is 0x10 bytes from vram.
        retail = b"\xee" * 0x800 + self.RETAIL
        status, _, err = self.run_main(["--sec", ".data=0x8001000C"], {".data": words(4, 5)},
                                       retail=retail, header=0x800)
        self.assertNotEqual(status, 0)
        self.assertIn("outside the module image", err)

    def test_retail_shorter_than_header_is_an_error(self):
        status, out, err = self.run_main(["--sec", ".data=0x80010000"], {".data": words(1)},
                                         retail=b"\xee" * 0x10, header=0x800)
        self.assertEqual(status, 1)
        self.assertIn("outside the module image", err)
        self.assertTrue(out.endswith("MISMATCH\n"))
        self.assertNotIn("==", out)
        self.assertNotIn("retail", out)

    def test_in_range_with_header_compares_right_bytes(self):
        retail = b"\xee" * 0x800 + self.RETAIL
        status, out, err = self.run_main(["--sec", ".data=0x80010008"], {".data": words(3, 4)},
                                         retail=retail, header=0x800)
        self.assertEqual(status, 0, err)
        self.assertEqual(err, "")
        self.assertTrue(out.endswith("ALL OK\n"))
        # the same base against other bytes differs: the compare reads base - vram + header
        status, out, _ = self.run_main(["--sec", ".data=0x80010008"], {".data": words(1, 2)},
                                       retail=retail, header=0x800)
        self.assertNotEqual(status, 0)
        self.assertIn("retail 03000000", out)

    def test_no_sec_is_an_error(self):
        err = io.StringIO()
        with contextlib.redirect_stderr(err), self.assertRaises(SystemExit) as cm:
            datacheck.main(["us", "main", "nonexistent_source.c"])
        self.assertNotEqual(cm.exception.code, 0)
        self.assertIn("--sec", err.getvalue())

    def test_malformed_address_pairs_are_usage_errors(self):
        for option, name, args in (("--sec", ".data", []),
                                   ("--sym", "some_table", ["--sec", ".data=0x80010000"])):
            for value in (name, f"{name}=0x80010000=0", "=0x80010000",
                          f"{name}=0xZZ", f"{name}="):
                with self.subTest(option=option, value=value):
                    err = io.StringIO()
                    with mock.patch.object(datacheck.trymatch, "build_settings",
                                           side_effect=AssertionError("setup ran")) as build_settings, \
                         mock.patch.object(datacheck, "retail_image") as retail_image, \
                         contextlib.redirect_stderr(err), self.assertRaises(SystemExit) as cm:
                        datacheck.main(["us", "main", "synthetic.c", *args, option, value])
                    self.assertEqual(cm.exception.code, 2)
                    self.assertIn("usage:", err.getvalue())
                    self.assertIn(f"argument {option}:", err.getvalue())
                    self.assertIn(repr(value), err.getvalue())
                    self.assertNotIn("Traceback", err.getvalue())
                    build_settings.assert_not_called()
                    retail_image.assert_not_called()


class ObjectSection(unittest.TestCase):
    def test_successful_extraction(self):
        data = words(1, 2)
        for output in (data, b"", None):
            with self.subTest(output=output), tempfile.TemporaryDirectory() as work:
                work = Path(work)

                def objcopy(cmd):
                    if output is not None:
                        Path(cmd[-1]).write_bytes(output)
                    return subprocess.CompletedProcess(cmd, 0)

                with mock.patch.object(datacheck.subprocess, "run", side_effect=objcopy):
                    self.assertEqual(datacheck.object_section(Path("obj.o"), ".data", work),
                                     output or b"")
                self.assertFalse((work / "s.bin").exists())


if __name__ == "__main__":
    sys.exit(unittest.main())
