#!/usr/bin/env python3
"""android_symbolize.py on a fixture library: build IDs, naming a report's frames, keep and prune.

    python tools/test_android_symbolize.py

The fixture is a tiny shared library the host C compiler links with a fixed build ID and debug
information, never shipped. The name command and keep failure tests use stand-ins for LLVM. Tests that
need real LLVM tools (the NDK's, or on PATH) say so when they are skipped.
"""
import errno
import io
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import android_symbolize as sym  # noqa: E402

CC = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
BUILD_ID = "0123456789abcdef0123456789abcdef01234567"
NEW_ID = "ab" * 20
SOURCE = """\
int xg_fixture_counter;

__attribute__((noinline)) int xg_fixture_target(int x) {
    xg_fixture_counter += x;
    return xg_fixture_counter * 3;
}
"""


def tool(name):
    try:
        with patch.object(sys, "exit", side_effect=LookupError):
            return sym.llvm_tool(name)
    except LookupError:
        return None


def symbol_address(lib: Path, name: str) -> int | None:
    nm = tool("llvm-nm") or shutil.which("nm")
    if nm is None:
        return None
    out = subprocess.run([nm, "--defined-only", str(lib)], capture_output=True, text=True, check=True).stdout
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 3 and parts[2] == name:
            return int(parts[0], 16)
    return None


class BuildId(unittest.TestCase):
    def elf(self, desc, *, section, note_size=None):
        """An ELF64 header, a section or program table and a final GNU note."""
        note = struct.pack("<III", 4, len(desc), sym.NT_GNU_BUILD_ID) + b"GNU\0" + desc
        size = len(note) if note_size is None else note_size
        head = bytearray(64)
        head[:7] = b"\x7fELF\x02\x01\x01"
        struct.pack_into("<H", head, 0x34, len(head))
        if section:
            struct.pack_into("<Q", head, 0x28, len(head))
            struct.pack_into("<HH", head, 0x3a, 64, 2)
            # Section zero is reserved.
            table = bytes(64) + struct.pack("<IIQQQQIIQQ", 0, sym.SHT_NOTE, 0, 0, len(head) + 2 * 64,
                                            size, 0, 0, 4, 0)
        else:
            struct.pack_into("<Q", head, 0x20, len(head))
            struct.pack_into("<HH", head, 0x36, 56, 1)
            table = struct.pack("<IIQQQQQQ", sym.PT_NOTE, 0, len(head) + 56, 0, 0, size, size, 4)
        return head + table + note

    def check_note(self, *, section):
        desc = bytes.fromhex(BUILD_ID)
        elf = self.elf(desc, section=section)
        self.assertEqual(sym.build_id(io.BytesIO(elf)), BUILD_ID)
        with self.subTest(cut="note span"):
            short = self.elf(desc, section=section, note_size=12 + 4 + 3)
            self.assertIsNone(sym.build_id(io.BytesIO(short)))
        with self.subTest(cut="end of file"):
            self.assertIsNone(sym.build_id(io.BytesIO(elf[:-17])))
        with self.subTest(cut="padding only"):
            unpadded = self.elf(desc[:3], section=section)
            self.assertEqual(sym.build_id(io.BytesIO(unpadded)), "012345")

    def test_sht_note(self):
        self.check_note(section=True)

    def test_sectionless_pt_note(self):
        self.check_note(section=False)

    def test_short_program_header_table(self):
        elf = self.elf(bytes.fromhex(BUILD_ID), section=False)
        # The first header points at a complete note, but a second declared header cannot fit.
        struct.pack_into("<H", elf, 0x38, 2)
        self.assertIsNone(sym.build_id(io.BytesIO(elf)))

    def test_short_note_name(self):
        note = struct.pack("<III", 4, 0, sym.NT_GNU_BUILD_ID) + b"GNU"
        self.assertEqual(list(sym._notes(note)), [])


class NameReport(unittest.TestCase):
    def test_names_interleaved_frames_by_build_id(self):
        report = """\
Backtrace:
  #00 pc 00000100  /lib/libpaint.so (BuildId: Ab12)
    #01 pc 00000100  /lib/libpaint.so (BuildId: cd34)
More frames follow
  #02 pc 0000002c  /lib/libpaint.so (BuildId: AB12)
#03 pc 00000044  /lib/libpaint.so (BuildId: Cd34)
    #04 pc 00000100  /lib/libpaint.so (BuildId: ab12)
  #05 pc 00000100  /lib/libpaint.so (BuildId: cd34)
End of trace"""
        expected = """\
Backtrace:
  #00 pc 00000100  /lib/libpaint.so (BuildId: Ab12)
        blend_pixel (inlined)  src/color.h:9
        paint_tile (inlined)  src/tile.c:42
        draw_map  src/map.c:28
    #01 pc 00000100  /lib/libpaint.so (BuildId: cd34)
          clear_layer  src/layer.c:15
More frames follow
  #02 pc 0000002c  /lib/libpaint.so (BuildId: AB12)
        load_tile  src/tile.c:7
#03 pc 00000044  /lib/libpaint.so (BuildId: Cd34)
      (no name at this address)
    #04 pc 00000100  /lib/libpaint.so (BuildId: ab12)
          blend_pixel (inlined)  src/color.h:9
          paint_tile (inlined)  src/tile.c:42
          draw_map  src/map.c:28
  #05 pc 00000100  /lib/libpaint.so (BuildId: cd34)
        clear_layer  src/layer.c:15
End of trace"""
        first, second = Path("one/libpaint.so.debug"), Path("two/libpaint.so.debug")
        known = {"ab12": first, "cd34": second}
        symbols = {
            (first, 0x2c): "load_tile\nsrc/tile.c:7:3",
            (first, 0x100): "blend_pixel\nsrc/color.h:9:5\npaint_tile\nsrc/tile.c:42:7\ndraw_map\nsrc/map.c:28:3",
            (second, 0x44): "??\n??:0:0",
            (second, 0x100): "clear_layer\nsrc/layer.c:15:6",
        }

        def run(args, **kwargs):
            obj = next(Path(arg.removeprefix("--obj=")) for arg in args if arg.startswith("--obj="))
            pcs = tuple(int(pc, 16) for pc in kwargs["input"].splitlines())
            calls.append((obj, pcs))
            out = "".join(symbols[obj, pc] + "\n\n" for pc in pcs)
            return subprocess.CompletedProcess(args, 0, stdout=out)

        with (patch.object(sym, "index", return_value=known),
              patch.object(sym, "llvm_tool", return_value="llvm-symbolizer"),
              patch.object(sym.subprocess, "run", run)):
            for ending in ("", "\n"):
                with self.subTest(ending=ending):
                    calls = []
                    named = sym.name_report(report + ending, [])
                    self.assertCountEqual(calls, [(first, (0x2c, 0x100)), (second, (0x44, 0x100))])
                    self.assertEqual(named, expected + ending)

    def test_only_app_frames_without_a_build_id_get_a_notice(self):
        app = "/data/app/~~a==/io.github.etheraura.xgport-b=="
        test = "/data/app/~~a==/io.github.etheraura.xgport.test-b=="
        report = f"""\
Backtrace:
  #00 pc 0000000000000100  {app}/lib/arm64/libxenogears-us.so
    #01 pc 000000000000002c  {app}/base.apk!libxenogears-us.so (offset 0x2000)
  #02 pc 0000000000000030  {test}/lib/arm64/libxenogears-jp.so (draw_map+4)
  #03 pc 0000000000000044  /system/lib64/libc.so
  #04 pc 0000000000000050  <unknown>
  #05 pc 0000000000000100  {app}/lib/arm64/libxenogears-us.so (draw_map+8) (BuildId: Ab12)
  #06 pc 0000000000000060  {app}/base.apk!libxenogears-us.so (offset 0x2000) (paint_tile+8)"""
        expected = f"""\
Backtrace:
  #00 pc 0000000000000100  {app}/lib/arm64/libxenogears-us.so
        (the report gives no build ID for libxenogears-us.so, so this frame cannot be named)
    #01 pc 000000000000002c  {app}/base.apk!libxenogears-us.so (offset 0x2000)
          (the report gives no build ID for base.apk!libxenogears-us.so, so this frame cannot be named)
  #02 pc 0000000000000030  {test}/lib/arm64/libxenogears-jp.so (draw_map+4)
        (the report gives no build ID for libxenogears-jp.so, so this frame cannot be named)
  #03 pc 0000000000000044  /system/lib64/libc.so
  #04 pc 0000000000000050  <unknown>
  #05 pc 0000000000000100  {app}/lib/arm64/libxenogears-us.so (draw_map+8) (BuildId: Ab12)
        draw_map  src/map.c:28
  #06 pc 0000000000000060  {app}/base.apk!libxenogears-us.so (offset 0x2000) (paint_tile+8)
        (the report gives no build ID for base.apk!libxenogears-us.so, so this frame cannot be named)"""
        obj = Path("symbols/libxenogears-us.so.debug")
        result = subprocess.CompletedProcess([], 0, stdout="draw_map\nsrc/map.c:28:3\n\n")
        for ending in ("", "\n"):
            with (self.subTest(ending=ending),
                  patch.object(sym, "index", return_value={"ab12": obj}),
                  patch.object(sym, "llvm_tool", return_value="llvm-symbolizer"),
                  patch.object(sym.subprocess, "run", return_value=result) as run):
                named = sym.name_report(report + ending, [])
                run.assert_called_once_with(["llvm-symbolizer", f"--obj={obj}", "--inlines", "--demangle"],
                                            input="0x100\n", capture_output=True, text=True, timeout=sym.TIMEOUT)
                self.assertEqual(named, expected + ending)

    def test_no_build_ids_need_no_llvm_tool(self):
        app = "/data/app/~~a==/io.github.etheraura.xgport-b=="
        report = f"  #00 pc 0000000000000100  {app}/lib/arm64/libxenogears-us.so\r\n"
        notice = "        (the report gives no build ID for libxenogears-us.so, so this frame cannot be named)\r\n"
        with (patch.object(sym, "index", return_value={}),
              patch.object(sym, "llvm_tool") as llvm_tool,
              patch.object(sym.subprocess, "run") as run):
            named = sym.name_report(report, [])
            llvm_tool.assert_not_called()
            run.assert_not_called()
        self.assertEqual(named, report + notice)


class NameCommand(unittest.TestCase):
    frame = "#00 pc 00000100  /lib/libpaint.so (BuildId: ab12)\n"
    obj = Path("symbols/libpaint.so.debug")

    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="xg-name-"))
        self.addCleanup(shutil.rmtree, self.dir, True)
        self.tool = self.dir / "llvm-symbolizer"

    def symbolizer(self, code):
        self.tool.write_text(f"#!/usr/bin/env python3\nimport sys\n{code}\n")
        self.tool.chmod(0o755)

    def command(self, report="-"):
        with (patch.object(sym, "index", return_value={"ab12": self.obj}),
              patch.object(sym, "llvm_tool", return_value=str(self.tool)),
              patch.object(sys, "stdin", io.StringIO(self.frame)),
              patch.object(sys, "stdout", io.StringIO()) as out,
              patch.object(sys, "stderr", io.StringIO()) as err):
            status = sym.main(["name", str(report)])
        return status, out.getvalue(), err.getvalue()

    def assert_error(self, reason, report="-"):
        status, out, err = self.command(report)
        self.assertEqual(status, 1)
        self.assertEqual(out, "")
        self.assertNotIn("Traceback", err)
        self.assertEqual(err, f"android_symbolize.py: {reason}\n")

    def test_missing_report(self):
        report = self.dir / "missing.txt"
        self.assert_error(f"{report}: {os.strerror(errno.ENOENT)}", report)

    def test_report_is_a_directory(self):
        self.assert_error(f"{self.dir}: {os.strerror(errno.EISDIR)}", self.dir)

    def test_report_permission_denied(self):
        cause = os.strerror(errno.EACCES)
        with patch.object(Path, "read_text", side_effect=PermissionError(errno.EACCES, cause, "private.txt")):
            self.assert_error(f"private.txt: {cause}", "private.txt")

    def test_symbolizer_failure(self):
        self.symbolizer("print('partial output')\nsys.exit('error:\\ninvalid object file')")
        self.assert_error(f"llvm-symbolizer failed on {self.obj}: error: invalid object file")

    def test_symbolizer_failure_without_stderr(self):
        self.symbolizer("sys.exit(7)")
        self.assert_error(f"llvm-symbolizer failed on {self.obj}: exit status 7")

    def test_symbolizer_timeout(self):
        self.symbolizer("import time\ntime.sleep(10)")
        with patch.object(sym, "TIMEOUT", 0.2):
            self.assert_error(f"llvm-symbolizer timed out after 0.2 seconds on {self.obj}")

    def test_symbolizer_cannot_start(self):
        self.assert_error(f"cannot run llvm-symbolizer on {self.obj}: {os.strerror(errno.ENOENT)}")

    def test_name_stdin(self):
        self.symbolizer("print('draw_map\\nsrc/map.c:28:3\\n')")
        self.assertEqual(self.command(), (0, self.frame + "      draw_map  src/map.c:28\n", ""))

    def test_unexpected_error_propagates(self):
        with (patch.object(sym, "symbolize", side_effect=RuntimeError("unexpected")),
              self.assertRaisesRegex(RuntimeError, "unexpected")):
            self.command()


@unittest.skipIf(CC is None, "no host C compiler (cc, gcc or clang)")
class Fixture(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="xg-symbolize-"))
        self.addCleanup(shutil.rmtree, self.dir, True)
        src = self.dir / "fixture.c"
        src.write_text(SOURCE)
        self.lib = self.dir / "libs" / "libxgfixture.so"
        self.lib.parent.mkdir()
        self.build_lib(self.lib, BUILD_ID)

    def build_lib(self, path, bid):
        flag = f"0x{bid}" if bid else "none"
        subprocess.run([CC, "-shared", "-fPIC", "-fvisibility=hidden", "-g", "-O1", f"-Wl,--build-id={flag}",
                        "-o", str(path), str(self.dir / "fixture.c")], check=True, capture_output=True)

    def apk(self, *libs: Path, abi="arm64-v8a") -> Path:
        apk = self.dir / f"app-{abi}.apk"
        with zipfile.ZipFile(apk, "w", zipfile.ZIP_DEFLATED) as z:
            for lib in libs:
                z.write(lib, f"lib/{abi}/{lib.name}")
            z.writestr("classes.dex", b"dex\n")
        return apk

    def frame(self, pc: int, build_id=BUILD_ID, app=True) -> str:
        folder = "/data/app/~~a==/io.github.etheraura.xgport-b==/lib/arm64" if app else "/system/lib64"
        return f"  #03 pc {pc:016x}  {folder}/libxgfixture.so (BuildId: {build_id})"

    # ---- build IDs --------------------------------------------------------------------------

    def cut_section_table(self, path):
        data = path.read_bytes()
        shoff, = struct.unpack_from("<Q", data, 0x28)
        shentsize, shnum = struct.unpack_from("<HH", data, 0x3a)
        end = shoff + shnum * shentsize
        self.assertGreater(shnum * shentsize, 0)
        self.assertLessEqual(end, len(data))
        cut = path.with_name("cut-" + path.name)  # sorts before libxgfixture.so
        cut.write_bytes(data[:end - 1])
        return cut

    def test_build_id_of_a_file_and_of_bytes(self):
        self.assertEqual(sym.file_build_id(self.lib), BUILD_ID)
        self.assertEqual(sym.build_id(io.BytesIO(self.lib.read_bytes())), BUILD_ID)

    def test_index_skips_a_library_with_a_short_section_table(self):
        cut = self.cut_section_table(self.lib)
        with self.subTest(file=cut.name):
            self.assertIsNone(sym.file_build_id(cut))
        self.assertEqual(sym.index([self.lib.parent]), {BUILD_ID: self.lib})

    def test_index_prefers_a_library_with_valid_section_names(self):
        bad = self.lib.with_name("bad.so")
        data = bytearray(self.lib.read_bytes())
        shnum, = struct.unpack_from("<H", data, 0x3c)
        struct.pack_into("<H", data, 0x3e, shnum)  # Name table index just past the last header.
        bad.write_bytes(data)
        self.assertEqual(sym.index([self.lib.parent]), {BUILD_ID: self.lib})

    def test_short_section_table_in_a_kept_debug_file(self):
        objcopy = tool("llvm-objcopy")
        if objcopy is None:
            self.skipTest("no llvm-objcopy")
        stripped = self.dir / self.lib.name
        subprocess.run([objcopy, "--strip-all", str(self.lib), str(stripped)], check=True)
        self.assertEqual(sym.file_build_id(stripped), BUILD_ID)
        into = self.dir / "symbols"
        self.assertEqual(sym.keep(self.apk(stripped), self.lib.parent, into), 0)
        debug = into / "arm64-v8a" / f"{self.lib.name}.debug"
        self.assertEqual(sym.file_build_id(debug), BUILD_ID)
        self.assertIsNone(sym.file_build_id(self.cut_section_table(debug)))

    def test_build_id_of_something_else_is_none(self):
        self.assertIsNone(sym.build_id(io.BytesIO(b"not an ELF file at all, just some text" * 4)))
        self.assertIsNone(sym.build_id(io.BytesIO(b"\x7fELF")))
        self.assertIsNone(sym.file_build_id(self.dir / "missing.so"))

    def test_index_finds_the_library_by_build_id(self):
        self.assertEqual(sym.index([self.dir / "libs", self.dir / "nowhere"]), {BUILD_ID: self.lib})

    # ---- name -------------------------------------------------------------------------------

    def stripped_fixture(self):
        objcopy = tool("llvm-objcopy")
        if objcopy is None:
            self.skipTest("no llvm-objcopy")
        if tool("llvm-symbolizer") is None:
            self.skipTest("no llvm-symbolizer")
        at = symbol_address(self.lib, "xg_fixture_target")
        if at is None:
            self.skipTest("no nm to find the fixture's function")
        frame = self.frame(at + 4)
        stripped = self.dir / "apk" / self.lib.name  # sorts before libs/ for keep()
        stripped.parent.mkdir()
        subprocess.run([objcopy, "--strip-all", str(self.lib), str(stripped)], check=True)
        self.assertIn("(no name at this address)", sym.name_report(frame, [stripped.parent]))
        return stripped, frame

    def assert_fixture_named(self, frame, folders):
        named = sym.name_report(frame, folders)
        self.assertIn("xg_fixture_target", named)
        self.assertIn("fixture.c:4", named)

    def test_prefers_symbols_to_a_stripped_library(self):
        stripped, frame = self.stripped_fixture()
        debug = self.dir / "debug" / f"{self.lib.name}.debug"
        debug.parent.mkdir()
        subprocess.run([tool("llvm-objcopy"), "--only-keep-debug", str(self.lib), str(debug)], check=True)
        for usable in (debug, self.lib):
            for folders in ([stripped.parent, usable.parent], [usable.parent, stripped.parent]):
                with self.subTest(order=[p.name for p in folders]):
                    self.assert_fixture_named(frame, folders)
        for first, second in ((self.lib, debug), (debug, self.lib)):
            with self.subTest(tie=first.name):
                self.assertEqual(sym.index([first.parent, second.parent]), {BUILD_ID: first})
        debug.rename(stripped.parent / debug.name)
        with self.subTest(siblings=True):
            self.assert_fixture_named(frame, [stripped.parent])

    def test_prefers_source_lines_to_a_symbol_table_alone(self):
        stripped, frame = self.stripped_fixture()
        names = self.dir / "names" / self.lib.name
        names.parent.mkdir()
        subprocess.run([tool("llvm-objcopy"), "--strip-debug", str(self.lib), str(names)], check=True)
        with self.subTest(symbols="names only"):
            self.assertIn("xg_fixture_target", sym.name_report(frame, [stripped.parent, names.parent]))
        with self.subTest(symbols="names and lines"):
            self.assert_fixture_named(frame, [names.parent, self.lib.parent])

    def test_names_a_frame_even_if_an_incomplete_copy_comes_first(self):
        if tool("llvm-symbolizer") is None:
            self.skipTest("no llvm-symbolizer")
        at = symbol_address(self.lib, "xg_fixture_target")
        if at is None:
            self.skipTest("no nm to find the fixture's function")
        self.cut_section_table(self.lib)
        named = sym.name_report(self.frame(at + 4), [self.lib.parent])
        self.assertIn("xg_fixture_target", named)
        self.assertIn("fixture.c:", named)

    def test_names_a_frame_with_its_function_and_line(self):
        if tool("llvm-symbolizer") is None:
            self.skipTest("no llvm-symbolizer")
        at = symbol_address(self.lib, "xg_fixture_target")
        if at is None:
            self.skipTest("no nm to find the fixture's function")
        report = f"Backtrace:\n{self.frame(at + 4)}\nThe game's log:\nloader: ok\n"
        named = sym.name_report(report, [self.dir / "libs"])
        lines = named.splitlines()
        self.assertEqual(lines[1], self.frame(at + 4))
        self.assertIn("xg_fixture_target", lines[2])
        self.assertIn("fixture.c:", lines[2])
        self.assertEqual(lines[3:], ["The game's log:", "loader: ok"])

    def test_an_app_frame_with_no_symbols_says_so(self):
        report = self.frame(0x40, build_id="ff" * 20) + "\n"
        named = sym.name_report(report, [self.dir / "libs"]).splitlines()
        self.assertEqual(len(named), 2)
        self.assertIn("no symbols for this build of libxgfixture.so", named[1])

    def test_a_system_frame_with_no_symbols_is_left_alone(self):
        report = self.frame(0x40, build_id="ff" * 20, app=False) + "\n"
        self.assertEqual(sym.name_report(report, [self.dir / "libs"]), report)

    def test_a_report_without_frames_is_unchanged(self):
        report = "Xenogears crash report\n\nNo tombstone: Android kept no trace of this crash.\n"
        self.assertEqual(sym.name_report(report, []), report)

    # ---- keep and prune ---------------------------------------------------------------------

    def test_keep_prefers_the_unstripped_library(self):
        stripped, frame = self.stripped_fixture()
        into = self.dir / "symbols"
        self.assertEqual(sym.keep(self.apk(stripped), self.dir, into), 0)
        self.assert_fixture_named(frame, [into])
        self.assert_fixture_named(frame, [stripped.parent, into])
        debug = into / "arm64-v8a" / f"{self.lib.name}.debug"
        self.assertEqual(sym.index([into, self.lib.parent]), {BUILD_ID: debug})

    def test_keep_writes_a_debug_file_with_the_same_build_id(self):
        if tool("llvm-objcopy") is None:
            self.skipTest("no llvm-objcopy")
        into = self.dir / "symbols" / "2026.12.07.0"
        self.assertEqual(sym.keep(self.apk(self.lib), self.dir / "libs", into), 0)
        debug = into / "arm64-v8a" / "libxgfixture.so.debug"
        self.assertEqual(sym.file_build_id(debug), BUILD_ID)
        self.assertEqual((into / sym.INDEX).read_text(), f"{BUILD_ID} arm64-v8a/libxgfixture.so.debug\n")
        if tool("llvm-symbolizer") is not None and (at := symbol_address(self.lib, "xg_fixture_target")) is not None:
            named = sym.name_report(self.frame(at + 4) + "\n", [self.dir / "symbols"])
            self.assertIn("xg_fixture_target", named)

    def test_keep_fails_when_a_library_has_no_unstripped_twin(self):
        other = self.dir / "other" / "libxgfixture.so"
        other.parent.mkdir()
        subprocess.run([CC, "-shared", "-fPIC", "-Wl,--build-id=0x" + "ab" * 20, "-o", str(other),
                        str(self.dir / "fixture.c")], check=True, capture_output=True)
        into = self.dir / "symbols" / "2026.12.07.0"
        with patch.object(sym, "llvm_tool", return_value="/bin/false"):
            self.assertEqual(sym.keep(self.apk(other), self.dir / "libs", into), 1)
        self.assertFalse((into / sym.INDEX).exists())

    def keep(self, apk, after_copy=""):
        objcopy = self.dir / "objcopy"
        objcopy.write_text("#!/usr/bin/env python3\n"
                           "import shutil, sys\n"
                           "shutil.copyfile(sys.argv[-2], sys.argv[-1])\n"
                           f"{after_copy}\n")
        objcopy.chmod(0o755)
        with patch.object(sym, "llvm_tool", return_value=str(objcopy)):
            return sym.keep(apk, self.lib.parent, self.into)

    def symbols(self):
        # Include directories and non-symbol files to catch staging leftovers too.
        return {p: p.read_bytes() if p.is_file() else None for p in self.into.rglob("*")}

    def prepare_symbols(self, populated=True):
        self.into = self.dir / ("populated" if populated else "empty")
        self.debug = self.into / "arm64-v8a" / "libxgfixture.so.debug"
        if not populated:
            return {}
        # Retry the same ABI and filename with a different build ID.
        self.assertEqual(self.keep(self.apk(self.lib)), 0)
        self.assertEqual(self.debug.read_bytes(), self.lib.read_bytes())
        self.assertEqual((self.into / sym.INDEX).read_bytes(), f"{BUILD_ID} arm64-v8a/{self.debug.name}\n".encode())
        self.build_lib(self.lib, NEW_ID)
        return self.symbols()

    def assert_unchanged(self, before):
        self.assertEqual(sym.index([self.into]), {BUILD_ID: self.debug} if before else {})
        self.assertEqual(self.symbols(), before)

    def assert_refused(self, apk, reason, after_copy=""):
        with patch.object(sys, "stderr", new=io.StringIO()) as err:
            self.assertEqual(self.keep(apk, after_copy), 1)
        self.assertEqual(err.getvalue(), f"android_symbolize.py: {reason}\n")

    def check_later_library(self, bid, reason):
        later = self.dir / "libz.so"
        self.build_lib(later, bid)
        for populated in (False, True):
            with self.subTest(populated=populated):
                before = self.prepare_symbols(populated)
                self.assert_refused(self.apk(self.lib, later), f"lib/arm64-v8a/libz.so: {reason}")
                self.assert_unchanged(before)

    def test_keep_refuses_a_later_library_without_a_build_id(self):
        self.check_later_library(None, "no build ID")

    def test_keep_refuses_a_later_library_without_a_twin(self):
        bid = "ff" * 20
        self.check_later_library(bid, f"no library with build ID {bid} under {self.lib.parent}")

    def test_keep_refuses_an_apk_without_libraries(self):
        before = self.prepare_symbols()
        apk = self.apk()
        self.assert_refused(apk, f"{apk} holds no library")
        self.assert_unchanged(before)

    def test_keep_refuses_a_lost_build_id(self):
        before = self.prepare_symbols()
        self.assert_refused(self.apk(self.lib), f"lib/arm64-v8a/{self.lib.name}: {self.debug.name} lost its build ID",
                            "open(sys.argv[-1], 'wb').close()")
        self.assert_unchanged(before)

    def test_keep_cleans_up_an_objcopy_failure(self):
        before = self.prepare_symbols()
        with self.assertRaises(subprocess.CalledProcessError) as error:
            self.keep(self.apk(self.lib), "sys.exit(7)")
        self.assertEqual(error.exception.returncode, 7)
        self.assert_unchanged(before)

    def test_keep_cleans_up_an_objcopy_timeout(self):
        before = self.prepare_symbols()
        with patch.object(sym, "TIMEOUT", 0.2), self.assertRaises(subprocess.TimeoutExpired):
            self.keep(self.apk(self.lib), "import time\ntime.sleep(10)")
        self.assert_unchanged(before)

    def test_keep_retries_and_appends_a_second_abi(self):
        self.prepare_symbols(populated=False)
        later = self.dir / "libz.so"
        self.build_lib(later, None)
        self.assert_refused(self.apk(self.lib, later), "lib/arm64-v8a/libz.so: no build ID")
        self.assert_unchanged({})
        self.assertEqual(self.keep(self.apk(self.lib), "assert not sys.argv[-1].endswith(('.so', '.debug'))"), 0)
        original = self.lib.read_bytes()
        self.build_lib(self.lib, NEW_ID)
        self.assertEqual(self.keep(self.apk(self.lib, abi="x86_64")), 0)
        other = self.into / "x86_64" / self.debug.name
        self.assertEqual(sym.index([self.into]), {BUILD_ID: self.debug, NEW_ID: other})
        self.assertEqual(self.symbols(), {
            self.debug.parent: None, self.debug: original, other.parent: None, other: self.lib.read_bytes(),
            self.into / sym.INDEX: f"{BUILD_ID} arm64-v8a/{self.debug.name}\n{NEW_ID} x86_64/{other.name}\n".encode(),
        })
        self.assertEqual(self.debug.stat().st_mode, (self.dir / "fixture.c").stat().st_mode)

    def test_keep_rolls_back_a_partial_install(self):
        self.prepare_symbols()
        added, blocked = self.dir / "liby.so", self.dir / "libz.so"
        for lib in (added, blocked):
            shutil.copyfile(self.lib, lib)
        # The last install hits a directory after replacing one file and adding another.
        (self.debug.parent / "libz.so.debug").mkdir()
        before = self.symbols()
        with self.assertRaises(OSError):
            self.keep(self.apk(self.lib, added, blocked))
        self.assert_unchanged(before)

    def test_keep_rolls_back_a_partial_index_append(self):
        def open_index(path, mode, **kwargs):
            f = open(path, mode, **kwargs)
            if mode == "a":
                def write_some(lines):
                    f.write(next(iter(lines))[:8])
                    raise OSError("index write failed")
                f.writelines = write_some
            return f

        for populated in (False, True):
            with self.subTest(populated=populated):
                before = self.prepare_symbols(populated)
                with patch.object(sym, "open", open_index, create=True):
                    with self.assertRaisesRegex(OSError, "index write failed"):
                        self.keep(self.apk(self.lib))
                self.assert_unchanged(before)

    def test_prune_keeps_the_newest_releases_and_nothing_else_is_touched(self):
        store = self.dir / "store"
        now = time.time()
        for age, version in enumerate(["2026.12.07.0", "2026.12.06.0", "2026.12.05.0", "2026.12.04.0"]):
            (store / version).mkdir(parents=True)
            index = store / version / sym.INDEX
            index.write_text(f"{BUILD_ID} arm64-v8a/x.so.debug\n")
            os.utime(index, (now - age * 3600, now - age * 3600))
        (store / "notes").mkdir()
        gone = sym.prune(store, 2)
        self.assertEqual(sorted(p.name for p in gone), ["2026.12.04.0", "2026.12.05.0"])
        self.assertEqual(sorted(p.name for p in store.iterdir()), ["2026.12.06.0", "2026.12.07.0", "notes"])


class Prune(unittest.TestCase):
    def setUp(self):
        self.store = Path(tempfile.mkdtemp(prefix="xg-prune-"))
        self.addCleanup(shutil.rmtree, self.store, True)
        (self.store / "2026.12.31.0").mkdir()  # no index
        (self.store / "2026.12.30.0").touch()  # plain file
        (self.store / "notes").mkdir()
        self.others = set(self.store.iterdir())

    def indexed(self, name, mtime=0):
        folder = self.store / name
        folder.mkdir()
        index = folder / sym.INDEX
        index.touch()
        os.utime(index, (mtime, mtime))
        return folder

    def command(self, *args):
        return subprocess.run([sys.executable, "-B", sym.__file__, "prune", *args],
                              capture_output=True, text=True)

    def test_prune_orders_versions_numerically_despite_reversed_index_times(self):
        oldest = self.indexed("2026.11.40", 400)
        two = self.indexed("2026.12.01.2", 300)
        ten = self.indexed("2026.12.01.10", 200)
        newest = self.indexed("2026.12.02.0", 100)
        backup = self.indexed("2026.12.29.0.bak")
        self.assertCountEqual(sym.prune(self.store, 2), [oldest, two])
        self.assertEqual(set(self.store.iterdir()), self.others | {ten, newest, backup})

    def test_prune_keeps_25_after_refreshing_only_the_oldest_index(self):
        versions = [self.indexed(f"2026.12.{day:02d}.0", day * 100) for day in range(1, 27)]
        (versions[0] / sym.INDEX).touch()
        self.assertEqual(sym.prune(self.store, 25), [versions[0]])
        self.assertEqual(set(self.store.iterdir()), self.others | set(versions[1:]))

    def test_prune_command_refuses_negative_keep(self):
        self.indexed("2026.12.01.0")
        self.indexed("2026.12.02.0")
        before = set(self.store.rglob("*"))
        result = self.command(self.store, "--keep", "-1")
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertIn("--keep", result.stderr)
        self.assertEqual(set(self.store.rglob("*")), before)

    def test_prune_refuses_a_negative_count(self):
        release = self.indexed("2026.12.01.0")
        with self.assertRaises(ValueError):
            sym.prune(self.store, -1)
        self.assertTrue((release / sym.INDEX).is_file())

    def test_prune_command_accepts_zero_and_removes_only_indexed_versions(self):
        self.indexed("2026.10.999")
        self.indexed("2026.12.01.0")
        backup = self.indexed("backup")
        result = self.command(self.store, "--keep", "0")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(set(self.store.iterdir()), self.others | {backup})
        self.assertTrue((backup / sym.INDEX).is_file())

    def test_prune_help_explains_keep(self):
        result = self.command("--help")
        self.assertEqual(result.returncode, 0, result.stderr)
        help_text = " ".join(result.stdout.lower().split())
        self.assertIn("--keep", help_text)
        self.assertIn("newest versions", help_text)
        self.assertIn("0 removes all", help_text)
        self.assertIn("negative counts are refused", help_text)


if __name__ == "__main__":
    unittest.main()
