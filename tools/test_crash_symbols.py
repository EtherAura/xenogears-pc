#!/usr/bin/env python3
"""crash_symbols.py: both kinds of symbol table, what a release keeps, and a crash report's calls named from it.

    python tools/test_crash_symbols.py

The host's C compiler links a small ELF program. The section tests build ELF and PE files byte by byte.
"""
import contextlib
import gzip
import io
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import crash_symbols as crash  # noqa: E402

CC = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
IMAGE_ID = "3db1efc682d7407aa9d4e251bec69c53"
BUILD_ID = "0123456789abcdef0123456789abcdef01234567"
MAP_VERSION = "0000.00.0"
SOURCE = """\
int counter;
__attribute__((noinline)) static int crashHere(int x) { counter += x; return counter * 3; }
int main(void) { return crashHere(4) == 5; }
"""

# As runlog.c writes it; not spelled out, as the public tree takes dates out of its files.
STARTED = time.strftime("%Y-%m-%d %H:%M:%S UTC", time.gmtime(0))
REPORT = """\
xenogears log: process 7, started {started}
xenogears: 2026.12.23.1 (tarball), JP, the Enhanced engine, Linux
a message with #00 pc 10  xenogears in it
xenogears: the game crashed: {reason}, on the game's thread
    {version} ({kind}), US, the Original engine, {system}
    showing: field, field 14, vblank 900, 16 s after the start
{calls}xenogears: the end of the crash
"""


def report(calls, version="2026.12.24.0", kind="zip", system="Windows"):
    reason = ("exception 0xc0000005 (access violation) reading 0x0" if system == "Windows"
              else "SIGSEGV (a bad memory access) at address 0x0")
    return REPORT.format(started=STARTED, version=version, kind=kind, system=system, reason=reason,
                         calls="".join(f"    {c}\n" for c in calls))


def elf_executable(sections, symbols):
    """ELF code sections (address, size) and functions (name, section, address, size)."""
    table, strings = bytes(24), b"\0"
    for name, section, at, size in symbols:
        table += struct.pack("<IBBHQQ", len(strings), 0x12, 0, section, at, size)
        strings += name.encode() + b"\0"
    count = len(sections) + 3  # the null section, .symtab and .strtab
    head = b"\x7fELF\x02\x01\x01".ljust(16, b"\0")
    head += struct.pack("<HHIQQQIHHHHHH", 2, 62, 1, 0, 0, 64, 0, 64, 0, 0, 64, count, 0)
    headers, code = bytes(64), b""
    at = len(head) + count * 64
    for base, size in sections:
        headers += struct.pack("<IIQQQQIIQQ", 0, 1, 6, base, at, size, 0, 0, 1, 0)
        code += bytes(size)
        at += size
    headers += struct.pack("<IIQQQQIIQQ", 0, 2, 0, 0, at, len(table), count - 1, 1, 8, 24)
    headers += struct.pack("<IIQQQQIIQQ", 0, 3, 0, 0, at + len(table), len(strings), 0, 0, 1, 0)
    return head + headers + code + table + strings


def windows_executable(symbols, stripped=False):
    """A PE file's headers, two sections (at 0x1000 and 0x3000) and symbol table: (name, section, value, function?,
    auxiliary records)."""
    sections = b"".join(name.ljust(8, b"\0") + struct.pack("<IIIIIIHHI", 0x100, at, 0, 0, 0, 0, 0, 0, 0)
                        for name, at in ((b".text", 0x1000), (b".data", 0x3000)))
    table, strings = b"", b""
    for name, section, value, function, extra in symbols:
        raw = name.encode()
        if len(raw) <= 8:
            raw = raw.ljust(8, b"\0")
        else:
            raw = struct.pack("<II", 0, 4 + len(strings))
            strings += name.encode() + b"\0"
        table += raw + struct.pack("<IhHBB", value, section, 0x20 if function else 0, 2, extra) + b"\xff" * 18 * extra
    count = sum(1 + extra for *_, extra in symbols)
    head = b"MZ".ljust(0x3C, b"\0") + struct.pack("<I", 0x40) + b"PE\0\0"
    at = len(head) + 20 + len(sections)
    head += struct.pack("<HHIIIHH", 0x8664, 2, 0, 0 if stripped else at, 0 if stripped else count, 0, 0)
    return head + sections + (b"" if stripped else table + struct.pack("<I", 4 + len(strings)) + strings)


WINDOWS = [("main", 1, 0x20, True, 1), ("a_function_with_a_long_name", 1, 0x80, True, 0), ("counter", 2, 0x20, False, 0),
           (".text", 1, 0, False, 1), ("gameStart", 1, 0x40, True, 0), ("elsewhere", 0, 0x50, True, 0)]


class CrashSymbols(unittest.TestCase):
    def setUp(self):
        self.folder = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.windows = self.folder / "xenogears.exe"
        self.windows.write_bytes(windows_executable(WINDOWS))
        self.names = self.folder / "names"

    def run_tool(self, *argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = crash.main([str(a) for a in argv])
        return code, out.getvalue(), err.getvalue()

    def linux(self, with_id=True):
        if CC is None:
            self.skipTest("no C compiler")
        source, exe = self.folder / "game.c", self.folder / "xenogears"
        source.write_text(SOURCE)
        build_id = f"0x{BUILD_ID}" if with_id else "none"
        subprocess.run([CC, "-O0", f"-Wl,--build-id={build_id}", "-o", exe, source], check=True)
        return exe

    def check_names(self, exe, system, calls):
        """Name the same calls from the executable and a newly kept map."""
        bare, named = [], []
        for i, (pc, name) in enumerate(calls):
            call = f"#{i:02} pc {pc:016x}  {exe.name}"
            bare.append(call)
            named.append(f"{call} ({name})" if name else call)
        self.check_report(exe, system, report(bare, version=MAP_VERSION, system=system),
                          report(named, version=MAP_VERSION, system=system))

    def check_report(self, exe, system, text, expected):
        crashed = self.folder / "last-crash.log"
        crashed.write_text(text)
        code, _, err = self.run_tool("keep", "--version", MAP_VERSION, "--into", self.names, f"--{system.lower()}", exe)
        self.assertEqual((code, err), (0, ""))
        for option, path in (("--exe", exe), ("--symbols", self.names)):
            with self.subTest(option=option):
                self.assertEqual(self.run_tool("name", crashed, option, path), (0, expected, ""))

    def test_windows_functions(self):
        self.assertEqual(crash.functions(self.windows),
                         ("", [(0x1020, 0xE0, "main"), (0x1040, 0xC0, "gameStart"),
                               (0x1080, 0x80, "a_function_with_a_long_name")]))

    def test_windows_section_end(self):
        self.check_names(self.windows, "Windows", [(0x1093, "a_function_with_a_long_name+0x13"),
                                                   (0x1100, ""), (0x3020, "")])

    def test_elf_section_ends(self):
        exe = self.folder / "xenogears"
        exe.write_bytes(elf_executable([(0x1000, 0x100), (0x2000, 0x80)],
                                       [("last", 1, 0x1080, 0), ("empty", 2, 0x2080, 0)]))
        self.check_names(exe, "Linux", [(0x1080, "last+0x0"), (0x10FF, "last+0x7f"), (0x1100, ""), (0x1120, ""),
                                         (0x2080, ""), (0x2081, "")])

    def test_elf_function_sizes(self):
        exe = self.folder / "xenogears"
        exe.write_bytes(elf_executable([(0x1000, 0x30000)],
                                       [("unsized", 1, 0x1100, 0), ("sized", 1, 0x12000, 0x10001)]))
        self.check_names(exe, "Linux", [(0x110FF, "unsized+0xffff"), (0x11100, ""),
                                         (0x22000, "sized+0x10000"), (0x22001, "")])
        self.assertEqual(crash.functions(exe), ("", [(0x1100, 0x10000, "unsized"), (0x12000, 0x10001, "sized")]))

    def test_elf_missing_sections(self):
        exe = self.folder / "xenogears"
        exe.write_bytes(elf_executable([(0x1000, 0x100)], [
            ("start", 1, 0x1000, 8), ("undefined", 0, 0x1010, 0), ("absolute", 0xFFF1, 0x1020, 0),
            ("extended", 0xFFFF, 0x1030, 0), ("missing", 9, 0x1040, 0)]))
        self.assertEqual(crash.functions(exe), ("", [(0x1000, 8, "start")]))

    def test_old_map_without_sizes(self):
        folder = self.names / MAP_VERSION
        folder.mkdir(parents=True)
        with gzip.open(folder / "windows.txt.gz", "wt") as lines:
            lines.write("build-id -\n1080 0 old\n")
        crashed = self.folder / "last-crash.log"
        first, past = "#00 pc 1107f  xenogears.exe", "#01 pc 11080  xenogears.exe"
        crashed.write_text(report([first, past], version=MAP_VERSION))
        expected = report([f"{first} (old+0xffff)", past], version=MAP_VERSION)
        self.assertEqual(self.run_tool("name", crashed, "--symbols", self.names), (0, expected, ""))

    def test_symbol_map_round_trip(self):
        path = self.folder / "symbols.txt.gz"
        found = [(0x1020, 4, "a name with spaces"), (0x1010, 0, "")]
        for build_id in ("", "aB1"):
            with self.subTest(build_id=build_id):
                crash.write(path, build_id, found)
                self.assertEqual(crash.read(path), (build_id, found))

    def test_read_preserves_file_errors(self):
        path = self.folder / "missing.txt.gz"
        with self.assertRaises(FileNotFoundError) as caught:
            crash.read(path)
        self.assertEqual(caught.exception.filename, str(path))

    def test_damaged_kept_symbols(self):
        crash.keep(MAP_VERSION, self.names, {"windows": self.windows})
        path = self.names / MAP_VERSION / "windows.txt.gz"
        crashed = self.folder / "last-crash.log"
        call = "#00 pc 1041  xenogears.exe"
        crashed.write_text(report([call], version=MAP_VERSION))
        expected = report([f"{call} (gameStart+0x1)"], version=MAP_VERSION)
        self.assertEqual(self.run_tool("name", crashed, "--symbols", self.names), (0, expected, ""))

        packed = path.read_bytes()
        deflate = bytearray(packed)
        deflate[10] |= 6  # reserved block type
        checksum = bytearray(packed)
        checksum[-8] ^= 1  # first byte of the gzip CRC
        data = gzip.decompress(packed)
        header, rows = data.split(b"\n", 1)
        prefix = f"crash_symbols.py: {path}: "
        for damage, contents in (
                ("not gzip", data),
                ("truncated gzip", packed[:-1]),
                ("corrupt deflate", deflate),
                ("bad checksum", checksum),
                ("invalid UTF-8", gzip.compress(data.replace(b"gameStart", b"\xff"))),
                ("empty file", b""),
                ("empty gzip", gzip.compress(b"")),
                ("missing prefix", gzip.compress(b"-\n" + rows)),
                ("empty build ID", gzip.compress(b"build-id \n" + rows)),
                ("non-hex build ID", gzip.compress(b"build-id 1g\n" + rows)),
                ("header only", gzip.compress(header + b"\n")),
                ("short row", gzip.compress(data + b"1100 10\n")),
                ("bad address", gzip.compress(data + b"xx 10 name\n")),
                ("bad size", gzip.compress(data + b"1100 xx name\n"))):
            with self.subTest(damage=damage):
                path.write_bytes(contents)
                code, out, err = self.run_tool("name", crashed, "--symbols", self.names)
                self.assertEqual(code, 1)
                self.assertEqual(out, "")
                self.assertEqual(len(err.splitlines()), 1)
                self.assertTrue(err.startswith(prefix), err)
                self.assertEqual(err.count(str(path)), 1)
                self.assertTrue(err[len(prefix):].strip(), err)
                self.assertNotIn("Traceback", err)

    def test_linux_functions(self):
        build_id, found = crash.functions(self.linux())
        self.assertEqual(build_id, BUILD_ID)
        named = {name: (at, size) for at, size, name in found}
        self.assertIn("main", named)
        self.assertGreater(named["crashHere"][1], 0)
        self.assertNotIn("counter", named)

    def test_a_kept_release_names_a_windows_report(self):
        code, out, _ = self.run_tool("keep", "--version", "v2026.12.24.0", "--into", self.names, "--windows", self.windows)
        self.assertEqual((code, out), (0, f"crash_symbols.py: kept 3 functions of windows in {self.names}\n"))
        self.assertEqual([p.name for p in (self.names / "2026.12.24.0").iterdir()], ["windows.txt.gz"])
        crashed = self.folder / "last-crash.log"
        crashed.write_text(report(["#00 pc 0000000000001093  xenogears.exe", "#01 pc 0000000000001041  xenogears.exe",
                                   "#02 pc 0000000000000010  xenogears.exe", "#03 pc 0000000000011648  kernel32.dll"]))
        code, out, _ = self.run_tool("name", crashed, "--symbols", self.names)
        self.assertEqual((code, out), (0, report([
            "#00 pc 0000000000001093  xenogears.exe (a_function_with_a_long_name+0x13)",
            "#01 pc 0000000000001041  xenogears.exe (gameStart+0x1)",
            "#02 pc 0000000000000010  xenogears.exe", "#03 pc 0000000000011648  kernel32.dll"])))

    def test_a_linux_report_is_named_by_its_own_build_only(self):
        exe = self.linux()
        crash.keep("2026.12.24.0", self.names, {"linux": exe})
        at = next(at for at, _, name in crash.functions(exe)[1] if name == "crashHere")
        call = f"#00 pc {at + 2:016x}  xenogears"
        libc = "#01 pc 0000000000000099  libc.so.6 (abort+0x26) (BuildId: aa)"
        text = report([f"{call} (BuildId: {BUILD_ID})", libc], kind="deb", system="Linux")
        self.assertEqual(crash.name_report(text, self.names, None),
                         report([f"{call} (crashHere+0x2) (BuildId: {BUILD_ID})", libc], kind="deb", system="Linux"))
        other = text.replace(BUILD_ID, "ab" * 20)
        self.assertEqual(crash.name_report(other, self.names, None),
                         other + f"crash_symbols.py: another build than the one with these names ({BUILD_ID})\n")

    def test_linux_names_without_a_build_id(self):
        exe = self.linux(with_id=False)
        build_id, found = crash.functions(exe)
        self.assertEqual(build_id, "")
        at = next(at for at, _, name in found if name == "crashHere")
        calls = [f"#00 pc {at + 2:016x}  xenogears (BuildId: {BUILD_ID})",
                 f"#01 pc {at:016x}  xenogears (BuildId: {BUILD_ID})"]
        text = report(calls, version=MAP_VERSION, system="Linux")
        self.check_report(exe, "Linux", text, text + "crash_symbols.py: these names have no build ID\n")

    def test_linux_report_without_a_game_build_id(self):
        exe = self.linux()
        at = next(at for at, _, name in crash.functions(exe)[1] if name == "crashHere")
        calls = [f"#00 pc {at:016x}  libc.so.6 (BuildId: {BUILD_ID})",
                 f"#01 pc {at + 2:016x}  xenogears", f"#02 pc {at:016x}  xenogears"]
        text = report(calls, version=MAP_VERSION, system="Linux")
        self.check_report(exe, "Linux", text, text + "crash_symbols.py: the report has no build ID for the game\n")

    def test_a_build_id_on_the_first_call_only(self):
        exe = self.linux()
        crash.keep("2026.12.24.0", self.names, {"linux": exe})
        at = {name: pc for pc, _, name in crash.functions(exe)[1]}
        # as the bug report form has a crash (port/src/ui/reportform.h)
        about = ("SIGSEGV (a bad memory access) at address 0x0, on the game's thread\n"
                 " 2026.12.24.0 (tarball), US, the Enhanced engine, Linux\n"
                 " showing: field, field 14, vblank 900, 16 s after the start\n")
        first, library, later = (f"#00 pc {at['crashHere'] + 2:x} xenogears", "#01 pc 99 libc.so.6",
                                 f"#02 pc {at['main'] + 2:x} xenogears")
        text = f"{about}{first} (BuildId: {BUILD_ID.upper()})\n{library}\n{later}\n"
        self.assertEqual(crash.name_report(text, self.names, None),
                         f"{about}{first} (crashHere+0x2) (BuildId: {BUILD_ID.upper()})\n{library}\n{later} (main+0x2)\n")
        other = text.replace(BUILD_ID.upper(), "ab" * 20)
        self.assertEqual(crash.name_report(other, self.names, None),
                         other + f"crash_symbols.py: another build than the one with these names ({BUILD_ID})\n")
        # a call named already has it for those after it too
        kept = f"#00 pc {at['main'] + 1:x} xenogears (kept+0x7) (BuildId: {BUILD_ID})\n"
        self.assertEqual(crash.name_report(f"{about}{kept}{later}\n", self.names, None),
                         f"{about}{kept}{later} (main+0x2)\n")

    def test_linux_build_id_ignores_libraries_and_named_calls(self):
        exe = self.linux()
        at = next(at for at, _, name in crash.functions(exe)[1] if name == "crashHere")
        call = f"#02 pc {at + 2:016x}  xenogears"
        calls = [f"#00 pc {at:016x}  libc.so.6 (BuildId: aa)", f"#01 pc {at:016x}  xenogears (kept+0x7)"]
        text = report(calls + [f"{call} (BuildId: {BUILD_ID})"], version=MAP_VERSION, system="Linux")
        self.check_report(exe, "Linux", text, text.replace(call, f"{call} (crashHere+0x2)"))
        other = text.replace(BUILD_ID, "ab" * 20)
        why = f"crash_symbols.py: another build than the one with these names ({BUILD_ID})\n"
        self.check_report(exe, "Linux", other, other + why)

    def check_development(self, exe, system, calls, named):
        text = report(calls, "a development build", IMAGE_ID, system)
        expected = report(named, "a development build", IMAGE_ID, system)
        crashed = self.folder / "last-crash.log"
        crashed.write_text(text)
        self.assertEqual(self.run_tool("name", crashed, "--exe", exe), (0, expected, ""))
        self.names.mkdir()
        why = ("crash_symbols.py: the report states no release "
               "(use --exe with this build's executable if it still has its names)\n")
        self.assertEqual(self.run_tool("name", crashed, "--symbols", self.names), (0, text + why, ""))

    def test_windows_development_build(self):
        first = "#00 pc 0000000000001093  xenogears.exe"
        caller = "#01 pc 0000000000001041  xenogears.exe"
        library = "#02 pc 0000000000001024  kernel32.dll"
        self.check_development(self.windows, "Windows", [first, caller, library],
                               [f"{first} (a_function_with_a_long_name+0x13)", f"{caller} (gameStart+0x1)", library])

    def test_freebsd_development_build(self):
        exe = self.linux()  # A host-linked ELF file for the FreeBSD report.
        at = next(at for at, _, name in crash.functions(exe)[1] if name == "crashHere")
        call = f"#00 pc {at + 2:016x}  xenogears"
        library = f"#01 pc {at:016x}  libc.so.7 (BuildId: {'ab' * 20})"
        self.check_development(exe, "FreeBSD", [f"{call} (BuildId: {BUILD_ID})", library],
                               [f"{call} (crashHere+0x2) (BuildId: {BUILD_ID})", library])

    def test_freebsd_development_build_without_a_build_id(self):
        exe = self.folder / "xenogears"
        exe.write_bytes(elf_executable([(0x1000, 0x100)], [("gameStart", 1, 0x1040, 8)]))
        call = "#00 pc 0000000000001041  xenogears"
        library = "#01 pc 0000000000001043  libc.so.7"
        self.check_development(exe, "FreeBSD", [call, library], [f"{call} (gameStart+0x1)", library])

    def test_linux_development_build(self):
        exe = self.linux()
        at = {name: pc for pc, _, name in crash.functions(exe)[1]}
        # A name different from the executable's makes an overwrite visible.
        kept = f"#00 pc {at['crashHere'] + 7:016x}  xenogears (kept+0x7) (BuildId: {BUILD_ID})"
        call = f"#01 pc {at['main'] + 2:016x}  xenogears"
        library = f"#02 pc 0000000000027099  libc.so.6 (__libc_start_main) (BuildId: {'cd' * 20})"
        self.check_development(exe, "Linux", [kept, f"{call} (BuildId: {BUILD_ID})", library],
                               [kept, f"{call} (main+0x2) (BuildId: {BUILD_ID})", library])

    def test_a_version_without_names(self):
        text = report(["#00 pc 0000000000001093  xenogears.exe"], version="2026.12.25.0")
        self.assertEqual(crash.name_report(text, self.names, None), text + "crash_symbols.py: no names were kept for "
                         f"2026.12.25.0 on Windows ({self.names / '2026.12.25.0/windows.txt.gz'})\n")

    def test_nothing_is_kept_of_an_executable_without_names(self):
        self.windows.write_bytes(windows_executable([], stripped=True))
        code, _, err = self.run_tool("keep", "--version", "2026.12.24.0", "--into", self.names, "--windows", self.windows)
        self.assertEqual((code, err), (1, f"crash_symbols.py: {self.windows}: it has no names (stripped?)\n"))
        self.windows.write_bytes(b"MZ, and no more")
        self.assertEqual(self.run_tool("keep", "--version", "2026.12.24.0", "--into", self.names,
                                       "--windows", self.windows)[0], 1)
        self.assertEqual(self.run_tool("keep", "--version", "../2026.12.24.0", "--into", self.names,
                                       "--windows", self.windows)[0], 1)
        self.assertFalse(self.names.exists())

    def test_prune_keeps_the_newest_versions(self):
        for name in ("2026.12.24.0", "2026.12.9.0", "2026.12.23.10", "2026.12.23.9", "2026.11.40", "other"):
            (self.names / name).mkdir(parents=True)
        self.assertEqual(self.run_tool("prune", self.names, "--keep", 3)[0], 0)
        self.assertEqual({p.name for p in self.names.iterdir()}, {"2026.12.24.0", "2026.12.23.10", "2026.12.23.9", "other"})


if __name__ == "__main__":
    unittest.main()
