#!/usr/bin/env python3
"""android_symbolize.py on a fixture library: build IDs, naming a report's frames, keep and prune.

    python tools/test_android_symbolize.py

The fixture is a tiny shared library the host C compiler links with a fixed build ID and debug
information, never shipped. Naming needs llvm-symbolizer and keeping llvm-objcopy (the NDK's, or
on PATH); a test that needs one says so when it is skipped.
"""
import io
import os
import shutil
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


@unittest.skipIf(CC is None, "no host C compiler (cc, gcc or clang)")
class Fixture(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="xg-symbolize-"))
        self.addCleanup(shutil.rmtree, self.dir, True)
        src = self.dir / "fixture.c"
        src.write_text(SOURCE)
        self.lib = self.dir / "libs" / "libxgfixture.so"
        self.lib.parent.mkdir()
        subprocess.run([CC, "-shared", "-fPIC", "-g", "-O1", f"-Wl,--build-id=0x{BUILD_ID}", "-o", str(self.lib),
                        str(src)], check=True, capture_output=True)

    def apk(self, lib: Path, abi="arm64-v8a") -> Path:
        apk = self.dir / f"app-{abi}.apk"
        with zipfile.ZipFile(apk, "w", zipfile.ZIP_DEFLATED) as z:
            z.write(lib, f"lib/{abi}/{lib.name}")
            z.writestr("classes.dex", b"dex\n")
        return apk

    def frame(self, pc: int, build_id=BUILD_ID, app=True) -> str:
        folder = "/data/app/~~a==/io.github.etheraura.xgport-b==/lib/arm64" if app else "/system/lib64"
        return f"  #03 pc {pc:016x}  {folder}/libxgfixture.so (BuildId: {build_id})"

    # ---- build IDs --------------------------------------------------------------------------

    def test_build_id_of_a_file_and_of_bytes(self):
        self.assertEqual(sym.file_build_id(self.lib), BUILD_ID)
        self.assertEqual(sym.build_id(io.BytesIO(self.lib.read_bytes())), BUILD_ID)

    def test_build_id_of_something_else_is_none(self):
        self.assertIsNone(sym.build_id(io.BytesIO(b"not an ELF file at all, just some text" * 4)))
        self.assertIsNone(sym.build_id(io.BytesIO(b"\x7fELF")))
        self.assertIsNone(sym.file_build_id(self.dir / "missing.so"))

    def test_index_finds_the_library_by_build_id(self):
        self.assertEqual(sym.index([self.dir / "libs", self.dir / "nowhere"]), {BUILD_ID: self.lib})

    # ---- name -------------------------------------------------------------------------------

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


if __name__ == "__main__":
    unittest.main()
