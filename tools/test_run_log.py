#!/usr/bin/env python3
"""A run's log file (port/src/system/runlog.c, the Android loader's and the desktop builds'), built alone and
driven line by line.

A report shows the end of the log of a run that crashed, so the file must keep what a crash leaves: at LOG_CAP
it keeps its start (the process line and LOG_HEAD_LINES more, within LOG_HEAD_MAX bytes), one line saying lines
were left out, and its newest LOG_KEEP bytes from a whole line on. The trim reads the file back: a file opened
write-only stopped the log at its first trim, which a test like this one caught before it shipped. And at each
start the run before's file becomes previous-run.log.

The Android loader's own part (port/android/loader/runlog.c) goes over it, built the same way: the last three runs'
files in logs/ (last-run.log, previous-run.log, older-run.log), the two that an older version left in the folder
itself moved there, and the app's version and the device after the process line. Its files leave out network addresses,
and the address the player typed to join a match, which the game's half (crashlog.c as Android builds it) tells it in
the log's own pipe. The pages that tell players where these files are, and how to read them with adb, are held to the
code's names.

    python tools/test_run_log.py
"""

from __future__ import annotations

import os
import re
import shutil
import subprocess
import tempfile
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCES = ROOT / "port/src/system"
MARK = b"[... lines left out: this file keeps the start of the run and its newest lines ...]\n"
FIRST = re.compile(rb"^xenogears log: process (\d+), started \d{4}-\d\d-\d\d \d\d:\d\d:\d\d UTC\n")
CRASH = b"xenogears: the game crashed: SIGSEGV before the copy"

# Lines from standard input to the log in the folder argv[1], of the part argv[2] ("": the main process), a line
# "!resume" by the process's other half and "!raw TEXT" as a crash handler writes; then the limits, for the checks.
DRIVER = r'''
#include "runlog.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    runLogOpen(argv[1], argv[2]);
    char* line = NULL;
    size_t size = 0;
    ssize_t n;
    while ((n = getline(&line, &size, stdin)) > 0) {
        if (line[n - 1] == '\n') n--;
        if (n == 7 && memcmp(line, "!resume", 7) == 0) {
            runLogClose();
            runLogResume(argv[1], argv[2]);
        } else if (n > 5 && memcmp(line, "!raw ", 5) == 0) {
            line[n] = '\n';
            runLogRaw(line + 5, (size_t)n - 4);
        } else {
            runLogLine(line, (size_t)n);
        }
    }
    free(line);
    runLogClose();
    printf("%d %d %d %d\n", LOG_CAP, LOG_KEEP, LOG_HEAD_LINES, LOG_HEAD_MAX);
    return 0;
}
'''


def compiler() -> str | None:
    return next((c for c in ("cc", "gcc", "clang") if shutil.which(c)), None)


class RunLog(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc = compiler()
        if cc is None:
            raise unittest.SkipTest("no host C compiler (cc, gcc or clang)")
        cls.temp = tempfile.TemporaryDirectory(prefix="xg-run-log-")
        cls.exe = Path(cls.temp.name) / "runlog"
        driver = Path(cls.temp.name) / "driver.c"
        driver.write_text(DRIVER)
        subprocess.run([cc, "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(SOURCES), str(driver),
                        str(SOURCES / "runlog.c"), "-o", str(cls.exe)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def setUp(self):
        self.folder = Path(tempfile.mkdtemp(prefix="run-", dir=self.temp.name))

    def run_log(self, lines: list[bytes], part: str = "") -> bytes:
        """The lines through the log; the file it leaves."""
        out = subprocess.run([str(self.exe), str(self.folder), part], input=b"".join(l + b"\n" for l in lines),
                             capture_output=True, check=True).stdout.split()
        self.cap, self.keep, self.head_lines, self.head_max = (int(v) for v in out)
        return (self.folder / f"last-run{'-' + part if part else ''}.log").read_bytes()

    @staticmethod
    def numbered(count: int, width: int) -> list[bytes]:
        return [(b"line %07d " % i).ljust(width, b"x") for i in range(count)]

    def split(self, data: bytes) -> tuple[bytes, list[bytes], list[bytes]]:
        """The process line, the lines of the start, and the lines after the mark (none: no mark)."""
        first = FIRST.match(data)
        self.assertIsNotNone(first, data[:120])
        self.assertGreater(int(first.group(1)), 0)
        rest = data[first.end():]
        self.assertLessEqual(rest.count(MARK), 1, "the mark once, at the end of the start")
        if MARK not in rest:
            return first.group(0), rest.splitlines(), []
        head, tail = rest.split(MARK)
        return first.group(0), head.splitlines(), tail.splitlines()

    def test_short_run_is_whole(self):
        lines = self.numbered(500, 60)
        first, head, tail = self.split(self.run_log(lines))
        self.assertEqual(head, lines)
        self.assertEqual(tail, [])

    def check_trimmed(self, lines: list[bytes], data: bytes, start: int):
        first, head, tail = self.split(data)
        self.assertLessEqual(len(data), self.cap)
        self.assertEqual(head, lines[:start], "the start: the first lines, whole")
        self.assertGreater(len(tail), 0, "trimmed, so the mark and the newest lines")
        self.assertEqual(tail, lines[len(lines) - len(tail):], "the newest lines, whole, in order, to the last")
        longest = max(len(l) for l in lines) + 1
        self.assertGreaterEqual(sum(len(l) + 1 for l in tail), self.keep - longest,
                                "at least the newest LOG_KEEP bytes from a whole line on")

    def test_long_run_keeps_start_and_end(self):
        # Several trims (a few MB through a 1 MB file): the start stays, the end is the newest.
        lines = self.numbered(60000, 80)
        data = self.run_log(lines)
        self.check_trimmed(lines, data, self.head_lines)

    def test_start_within_head_max(self):
        # Lines so long that LOG_HEAD_LINES of them pass LOG_HEAD_MAX: the start ends at the last whole line
        # within it.
        lines = self.numbered(4000, 1200)
        data = self.run_log(lines)
        first = FIRST.match(data).group(0)
        start, size = 0, len(first)
        while start < self.head_lines and size + len(lines[start]) + 1 <= self.head_max:
            size += len(lines[start]) + 1
            start += 1
        self.assertLess(start, self.head_lines)
        self.check_trimmed(lines, data, start)

    def test_previous_run_kept(self):
        one = self.run_log([b"the first run"])
        two = self.run_log([b"the second run"])
        self.assertEqual((self.folder / "previous-run.log").read_bytes(), one)
        self.assertTrue(two.endswith(b"\nthe second run\n"))

    def test_blocked_rotation(self):
        crash = self.run_log([b"!raw " + CRASH])
        previous = self.folder / "previous-run.log"
        previous.mkdir()
        self.assertEqual(self.run_log([b"a new run"]), crash)
        previous.rmdir()
        data = self.run_log([b"the next run"])
        self.assertEqual(previous.read_bytes(), crash)
        self.assertEqual(self.split(data)[1], [b"the next run"])

    def test_blocked_rotation_on_resume(self):
        crash = self.run_log([b"!raw " + CRASH])
        (self.folder / "previous-run.log").mkdir()
        self.assertEqual(self.run_log([b"first half", b"!resume", b"second half"]), crash)

    def test_first_start(self):
        previous = self.folder / "previous-run.log"
        self.assertEqual(self.split(self.run_log([b"first"]))[1], [b"first"])
        self.assertFalse(previous.exists())
        (self.folder / "last-run.log").unlink()
        previous.mkdir()
        self.assertEqual(self.split(self.run_log([b"also first"]))[1], [b"also first"])
        self.assertTrue(previous.is_dir())

    def test_writable_log_in_read_only_folder(self):
        if os.geteuid() == 0:
            self.skipTest("root can still rename the file")
        crash = self.run_log([b"!raw " + CRASH])
        self.addCleanup(self.folder.chmod, self.folder.stat().st_mode)
        self.folder.chmod(0o500)
        self.assertTrue(os.access(self.folder / "last-run.log", os.W_OK))
        self.assertEqual(self.run_log([b"a new run"]), crash)

    def test_unwritable_folder(self):
        # No file where none can be made: the lines go on to logcat or the terminal alone, and nothing fails.
        out = subprocess.run([str(self.exe), str(self.folder / "missing"), ""], input=b"a line\n",
                             capture_output=True, check=True)
        self.assertEqual(out.returncode, 0)
        self.assertFalse((self.folder / "missing").exists())

    def test_part_has_its_own_files(self):
        # A process beside the main one (an online game's) leaves the main one's files alone.
        main = self.run_log([b"the game"])
        first = self.run_log([b"a guest"], "netplay")
        second = self.run_log([b"another guest"], "netplay")
        self.assertRegex(first, rb"\Axenogears log: process \d+ \(netplay\), started ")
        self.assertTrue(second.endswith(b"\nanother guest\n"))
        self.assertEqual((self.folder / "last-run.log").read_bytes(), main)
        self.assertEqual((self.folder / "previous-run-netplay.log").read_bytes(), first)
        self.assertFalse((self.folder / "previous-run.log").exists())

    def test_other_half_writes_on(self):
        # One executable with both releases: the first half's lines stay, no second first line, and the run
        # before's file is moved once.
        before = self.run_log([b"the run before"])
        data = self.run_log([b"the first half", b"!resume", b"the second half"])
        self.assertEqual(FIRST.sub(b"", data), b"the first half\nthe second half\n")
        self.assertEqual((self.folder / "previous-run.log").read_bytes(), before)

    def test_resumed_log_is_trimmed_too(self):
        lines = self.numbered(3, 60) + [b"!resume"] + self.numbered(60000, 80)
        data = self.run_log(lines)
        self.assertLessEqual(len(data), self.cap)
        first, head, tail = self.split(data)
        self.assertEqual(head[:3], lines[:3], "the first half's lines are part of the start")
        self.assertEqual(tail[-1], lines[-1])

    def test_a_crash_is_written_whole_at_the_cap(self):
        # A crash handler's text goes in as it is, past the cap too: no trim (it allocates memory) runs for it.
        lines = self.numbered(1, 80)
        self.run_log(lines)
        room = (self.cap - len(self.run_log([]))) // 81
        data = self.run_log(self.numbered(room, 80) + [b"!raw " + b"c" * 4000, b"!raw the end"])
        self.assertGreater(len(data), self.cap)
        self.assertNotIn(MARK, data)
        self.assertTrue(data.endswith(b"\n" + b"c" * 4000 + b"\nthe end\n"))


# As DRIVER, a run of the Android loader's: its about values in argv[3] to argv[8], "(null)" for a NULL. The lines come
# as the loader's pump reads them; after the limits, what goes to logcat.
ANDROID_DRIVER = r'''
#include "android/loader/runlog.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

int main(int argc, char** argv) {
    if (argc != 9) return 2;
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "(null)") == 0) argv[i] = NULL;
    }
    printf("%d %d %d %d\n", LOG_CAP, LOG_KEEP, LOG_HEAD_LINES, LOG_HEAD_MAX);
    RunLogAbout about = {argv[3], argv[4], argv[5], argv[6], argv[7], argv[8]};
    runLogStart(argv[1], argv[2], &about);
    char* line = NULL;
    size_t size = 0;
    ssize_t n;
    while ((n = getline(&line, &size, stdin)) > 0) {
        if (line[n - 1] == '\n') n--;
        long message = runLogMessage(line, (size_t)n);
        if (message >= 0) printf("%.*s\n", (int)message, line);
    }
    free(line);
    runLogClose();
    return 0;
}
'''

# The game's half: what crashLogHide, as Android builds it, writes to stderr for the text argv[1].
GAME_DRIVER = r'''
#include "crashlog.h"

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    crashLogHide(argv[1]);
    return 0;
}
'''

ABOUT = ("1.2.3", "Maker", "Model 4", "16", "36", "AB1C.123")
HEADER = b"App: 1.2.3\nDevice: Maker Model 4\nAndroid: 16 (SDK 36), build AB1C.123\n"


class AndroidRunLogs(unittest.TestCase):
    """The Android loader's files (port/android/loader/runlog.c): the last three runs in logs/, an older version's two
    from the folder itself among them, the lines about the app and the device, and no network addresses."""

    @classmethod
    def setUpClass(cls):
        cc = compiler()
        if cc is None:
            raise unittest.SkipTest("no host C compiler (cc, gcc or clang)")
        cls.temp = tempfile.TemporaryDirectory(prefix="xg-android-run-log-")
        cls.exe = Path(cls.temp.name) / "runlog"
        driver = Path(cls.temp.name) / "driver.c"
        driver.write_text(ANDROID_DRIVER)
        subprocess.run([cc, "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "port"), "-I",
                        str(ROOT / "port/src"), str(driver), str(ROOT / "port/android/loader/runlog.c"),
                        str(SOURCES / "runlog.c"), str(SOURCES / "logaddress.c"), "-o", str(cls.exe)], check=True)
        cls.game = Path(cls.temp.name) / "game"
        driver = Path(cls.temp.name) / "game.c"
        driver.write_text(GAME_DRIVER)
        subprocess.run([cc, "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-D__ANDROID__", "-I", str(SOURCES),
                        str(driver), str(SOURCES / "crashlog.c"), "-o", str(cls.game)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def setUp(self):
        self.folder = Path(tempfile.mkdtemp(prefix="run-", dir=self.temp.name))
        self.logs = self.folder / "logs"

    def start(self, lines: list[bytes], part: str = "", about: tuple = ABOUT, folder: Path | None = None) -> None:
        """A run that writes the lines."""
        out = subprocess.run([str(self.exe), str(folder or self.folder), part, *about],
                             input=b"".join(l + b"\n" for l in lines), capture_output=True, check=True)
        self.assertEqual(out.stderr, b"")
        limits, _, logcat = out.stdout.partition(b"\n")
        self.cap, self.keep, self.head_lines, self.head_max = (int(v) for v in limits.split())
        self.logcat = logcat.split(b"\n")[:-1]

    def files(self, folder: Path) -> dict[str, bytes]:
        """A folder's files and what each holds."""
        self.assertTrue(folder.is_dir(), folder)
        return {f.name: f.read_bytes() for f in folder.iterdir() if f.is_file()}

    def ends(self, folder: Path) -> dict[str, bytes]:
        """A folder's files and the last line of each."""
        return {name: data.splitlines()[-1] for name, data in self.files(folder).items()}

    @staticmethod
    def put(path: Path, text: bytes, age: int) -> bytes:
        """A log written age seconds ago (before now: positive)."""
        started = time.strftime("%Y-%m-%d %H:%M:%S UTC", time.gmtime(0)).encode()  # no date spelled out in the file
        data = b"xenogears log: process 77, started " + started + b"\n" + text + b"\n"
        path.parent.mkdir(exist_ok=True)
        path.write_bytes(data)
        when = int(time.time()) - age
        os.utime(path, (when, when))
        return data

    def test_three_runs_kept(self):
        self.start([b"one"])
        self.assertEqual(self.ends(self.logs), {"last-run.log": b"one"})
        self.start([b"two"])
        self.start([b"three"])
        self.assertEqual(self.ends(self.logs),
                         {"last-run.log": b"three", "previous-run.log": b"two", "older-run.log": b"one"})
        self.start([b"four"])
        self.assertEqual(self.ends(self.logs),
                         {"last-run.log": b"four", "previous-run.log": b"three", "older-run.log": b"two"})
        self.assertEqual(self.files(self.folder), {}, "nothing in the folder itself")

    def test_blocked_rotation(self):
        crash = self.put(self.logs / "last-run.log", CRASH, 100)
        previous = self.logs / "previous-run.log"
        previous.mkdir()
        self.start([b"a new run"])
        self.assertEqual(self.logcat, [b"a new run"])
        self.assertEqual(self.files(self.logs), {"last-run.log": crash})
        previous.rmdir()
        self.assertEqual(self.head(lines=[b"the next run"]), HEADER + b"the next run\n")
        self.assertEqual(previous.read_bytes(), crash)

    def test_blocked_older_run_keeps_both_newer_files(self):
        last = self.put(self.logs / "last-run.log", CRASH, 100)
        previous = self.put(self.logs / "previous-run.log", b"the run before", 200)
        (self.logs / "older-run.log").mkdir()
        self.start([b"a new run"])
        self.assertEqual(self.logcat, [b"a new run"])
        self.assertEqual(self.files(self.logs), {"last-run.log": last, "previous-run.log": previous})

    def test_update_moves_the_old_files(self):
        # The second time both were written in the same second, as a file system with coarse times has them.
        for apart in (100, 0):
            with self.subTest(apart=apart):
                last = self.put(self.folder / "last-run.log", b"the last", 500)
                previous = self.put(self.folder / "previous-run.log", b"the one before", 500 + apart)
                self.start([b"new"])
                kept = self.files(self.logs)
                self.assertEqual(kept.pop("last-run.log").splitlines()[-1], b"new")
                self.assertEqual(kept, {"previous-run.log": last, "older-run.log": previous})
                self.assertEqual(self.files(self.folder), {}, "no copy left in the old place")
                self.start([b"newer"])
                kept = self.files(self.logs)
                self.assertEqual(kept["previous-run.log"].splitlines()[-1], b"new")
                self.assertEqual(kept["older-run.log"], last, "moved once")
                shutil.rmtree(self.logs)

    def test_old_file_leaves_newer_ones(self):
        self.start([b"one"])
        self.start([b"two"])
        self.put(self.folder / "last-run.log", b"an old one", 5000)
        self.start([b"three"])
        self.assertEqual(self.ends(self.logs),
                         {"last-run.log": b"three", "previous-run.log": b"two", "older-run.log": b"one"})
        self.assertEqual(self.files(self.folder), {})

    def test_old_files_take_their_place_in_time(self):
        # A move cut short (the process ended after the first file); and runs of an older version put back over
        # this one, newer than what logs/ holds.
        self.put(self.logs / "last-run.log", b"moved", 100)
        self.put(self.folder / "previous-run.log", b"not yet", 200)
        self.start([b"new"])
        self.assertEqual(self.ends(self.logs),
                         {"last-run.log": b"new", "previous-run.log": b"moved", "older-run.log": b"not yet"})
        self.assertEqual(self.files(self.folder), {})
        self.put(self.folder / "last-run.log", b"back, the last", -200)
        self.put(self.folder / "previous-run.log", b"back, the one before", -100)
        self.start([b"newest"])
        self.assertEqual(self.ends(self.logs), {"last-run.log": b"newest", "previous-run.log": b"back, the last",
                                                "older-run.log": b"back, the one before"})
        self.assertEqual(self.files(self.folder), {})

    def test_part_moves_its_own_files_alone(self):
        self.put(self.folder / "last-run.log", b"the game", 100)
        self.put(self.folder / "previous-run.log", b"the game before", 200)
        self.put(self.folder / "last-run-netplay.log", b"a guest", 100)
        for name in (b"one", b"two", b"three"):
            self.start([name], "netplay")
        guests = {"last-run-netplay.log": b"three", "previous-run-netplay.log": b"two", "older-run-netplay.log": b"one"}
        self.assertEqual(self.ends(self.logs), guests)
        self.assertRegex((self.logs / "last-run-netplay.log").read_bytes(),
                         rb"\Axenogears log: process \d+ \(netplay\), started ")
        self.assertEqual(self.ends(self.folder), {"last-run.log": b"the game", "previous-run.log": b"the game before"})
        self.start([b"new"])
        self.assertEqual(self.ends(self.logs), {**guests, "last-run.log": b"new", "previous-run.log": b"the game",
                                                "older-run.log": b"the game before"})
        self.assertEqual(self.files(self.folder), {})

    def head(self, about: tuple = ABOUT, lines: list[bytes] | None = None) -> bytes:
        """What a run's file holds after its first line, which is as it always was."""
        self.start(lines or [], about=about)
        data = (self.logs / "last-run.log").read_bytes()
        first = FIRST.match(data)
        self.assertIsNotNone(first, data[:120])
        return data[first.end():]

    def test_header_follows_the_process_line(self):
        self.assertEqual(self.head(lines=[b"the game"]), HEADER + b"the game\n")

    def test_header_survives_a_trim(self):
        lines = RunLog.numbered(60000, 80)
        rest = self.head(lines=lines)
        self.assertLessEqual(len(rest), self.cap)
        self.assertEqual(rest.count(MARK), 1)
        start, end = rest.split(MARK)
        header = HEADER.count(b"\n")
        self.assertEqual(start, HEADER + b"".join(l + b"\n" for l in lines[:self.head_lines - header]))
        tail = end.splitlines()
        self.assertEqual(tail, lines[len(lines) - len(tail):])
        self.assertGreaterEqual(len(end), self.keep - 81)

    def test_unknown_values(self):
        for nothing in ("", "(null)"):
            with self.subTest(nothing=nothing):
                self.assertEqual(self.head((nothing,) * 6),
                                 b"App: unknown\nDevice: unknown unknown\nAndroid: unknown (SDK unknown), build unknown\n")

    def test_hostile_values_stay_in_their_line(self):
        forged = "a\nxenogears log: process 1, started\r\x1b[31m\x7f"
        rest = self.head((forged, "\n", "\t", "16", "36", "x"))
        self.assertEqual(rest, b"App: a?xenogears log: process 1, started??[31m?\nDevice: ? ?\n"
                               b"Android: 16 (SDK 36), build x\n")
        # Very long, in one, two and three bytes a character: cut, between two characters.
        for letter in ("x", "\u00e9", "\u30bc"):
            for before in ("", "y", "yy"):
                with self.subTest(letter=letter, before=before):
                    lines = self.head((before + letter * 20000,) * 6).splitlines()
                    self.assertEqual(len(lines), 3)
                    for line in lines:
                        self.assertLess(len(line), 400)
                        self.assertIn(letter * 20, line.decode())  # raises on part of a character

    def hide(self, typed: str) -> bytes:
        """The line with which the game tells the loader the address the player typed."""
        said = subprocess.run([str(self.game), typed], capture_output=True, check=True).stderr
        self.assertEqual(said.count(b"\n"), 1)
        self.assertTrue(said.endswith(b"\n"))
        return said[:-1]

    def check_kept(self, lines: list[tuple[str, str]], typed: str | None = None) -> None:
        """Each line's first text, said in one run (after the word of what was typed), is in the file as its second and
        whole in logcat, which has nothing else."""
        said = [line.encode() for line, _ in lines]
        rest = self.head(lines=([self.hide(typed)] if typed is not None else []) + said)
        self.assertEqual(rest.decode(), HEADER.decode() + "".join(kept + "\n" for _, kept in lines))
        self.assertEqual(self.logcat, said)

    def test_numeric_addresses_left_out(self):
        self.check_kept([
            ("netplay: player 2 is 192.0.2.7:4242", "netplay: player 2 is *:4242"),
            ("netplay: player 2 is [2001:db8::17]:4242", "netplay: player 2 is *:4242"),
            ("netplay: the other player is at [2001:db8:1:2:3:4:5:6]:65535 now", "netplay: the other player is at *:65535 now"),
            ("XGNP connected 198.51.100.250:7461 3 versus", "XGNP connected *:7461 3 versus"),
            ("192.0.2.1:1 and [2001:db8::1]:2, 203.0.113.9:3", "*:1 and *:2, *:3"),
        ])

    def test_ordinary_lines_unchanged(self):
        lines = ["loader: Xenogears (USA) (Disc 1).bin: US Disc 1 (SLUS_006.64)", "driver 32.0.101.5972, version 26.1.2: fine",
                 "at 12:34:56.789, 16:9, 1:2:3", "", "  spaces  and\ttabs ", "loader: libxenogears-us.so at 0x5801000000",
                 "[12:34:56] [a::b]:c [1:2]:3", "\u30bc\u30ce\u30ae\u30a2\u30b9.chd: 100%", "hide play.example.net", "x" * 4095]
        self.check_kept([(line, line) for line in lines])
        self.check_kept([(line, line) for line in lines], "pc:7461")

    def test_typed_address_left_out(self):
        # Every message of netplay.c's negotiate that can name it, net.c's errors in it too, as they are for each.
        for typed, host in (("play.example.net:7461", "play.example.net"), ("192.0.2.7:7461", "192.0.2.7"),
                            ("[2001:db8::17%nowhere]:7461", "2001:db8::17%nowhere"), ("pc:7461", "pc")):
            with self.subTest(typed=typed):
                self.check_kept([
                    (f"netplay: cannot resolve {host}", "netplay: cannot resolve *"),
                    (f"netplay: joining {typed} as player 2", "netplay: joining * as player 2"),
                    (f"XGNP joining {typed}", "XGNP joining *"),
                    (f"netplay: {typed}: no answer", "netplay: *: no answer"),
                    ("pcsx and /mnt/pc-disc stay", "pcsx and /mnt/pc-disc stay"),
                ], typed)
        for typed, why in (("play.example.net", "expected host:port or [ipv6]:port"), ("play.example.net:0", "bad port"),
                           ("2001:db8::17", "expected host:port or [ipv6]:port"), ("[2001:db8::17]:x", "bad port")):
            with self.subTest(typed=typed):
                self.check_kept([(f"netplay: {typed}: {why}", f"netplay: *: {why}")], typed)

    def test_long_typed_address_left_out(self):
        # net.c's errors quote the start of a long one.
        text = (SOURCES / "net.c").read_text(encoding="utf-8")
        quoted = {int(n) for n in re.findall(r'lastError, "[^"]*%\.(\d+)s', text)}
        self.assertEqual(len(quoted), 1)
        n = quoted.pop()
        name = "play." + "a" * 60 + "." + "b" * 60 + ".example.net"
        for typed, host, wrong in ((name + ":7461", name, name + ":0"), (f"[{'2001:db8:' * 20}]:7461", "2001:db8:" * 20, "[" + name)):
            with self.subTest(typed=typed):
                self.check_kept([(f"netplay: cannot resolve {host[:n]}", "netplay: cannot resolve *"),
                                 (f"netplay: joining {typed} as player 2", "netplay: joining * as player 2")], typed)
                self.check_kept([(f"netplay: {wrong[:n]}: bad port", "netplay: *: bad port")], wrong)
        longest = "a" * 250 + ":7461"
        self.check_kept([(f"netplay: joining {longest} as player 2", "netplay: joining * as player 2")], longest)

    def test_typed_address_holds_from_its_place_on(self):
        # In the pipe among the messages: the lines before it are not touched, a second one takes the first's place.
        # Another thread may have written the start of its message by then: that is a message of its own.
        one, two = self.hide("one.example.net:7461"), self.hide("two.example.net:7461")
        rest = self.head(lines=[b"one.example.net", one, b"joining one.example.net:7461", b"netplay: " + two,
                                b"joining two.example.net:7461", b"one.example.net", self.hide(""), b"two.example.net"])
        self.assertEqual(rest, HEADER + b"one.example.net\njoining *\nnetplay: \njoining *\none.example.net\ntwo.example.net\n")
        self.assertEqual(self.logcat, [b"one.example.net", b"joining one.example.net:7461", b"netplay: ",
                                       b"joining two.example.net:7461", b"one.example.net", b"two.example.net"])

    def test_odd_typed_addresses(self):
        for typed in (":7461", "[]:5", "[", "", "a line\nand another"):
            with self.subTest(typed=typed):
                self.check_kept([("2001:db8::1 and a : stay", "2001:db8::1 and a : stay")], typed)

    def test_the_game_says_it_before_any_message(self):
        # negotiate's first use of the typed address is to hide it.
        text = (SOURCES / "netplay.c").read_text(encoding="utf-8")
        body = re.search(r"(?s)\nstatic int negotiate\(void\) \{\n(.*?)\n\}\n", text)
        self.assertIsNotNone(body)
        before, _, _ = body.group(1).partition("N.joinTo")
        self.assertTrue(before.endswith("crashLogHide("), before[-80:])

    def test_nothing_fails_without_a_folder(self):
        last = self.put(self.folder / "last-run.log", b"the last", 100)
        self.logs.write_bytes(b"not a folder")
        self.start([b"a line"])
        self.assertEqual(self.files(self.folder), {"last-run.log": last, "logs": b"not a folder"})
        self.start([b"a line"], folder=self.folder / "missing")
        self.assertFalse((self.folder / "missing").exists())
        if os.geteuid() != 0:  # (root writes there all the same)
            self.logs.unlink()
            self.logs.mkdir(mode=0o500)
            self.start([b"a line"])
            self.assertEqual(self.files(self.logs), {})
            self.assertEqual(self.files(self.folder), {"last-run.log": last})


PAGES = ROOT / "tools/publish/port-pages"
FORM = ROOT / "tools/publish/repo-port/.github/ISSUE_TEMPLATE/bug_report.yml"


class AndroidLogPlaces(unittest.TestCase):
    """What the Android page, its Japanese twin and the bug report form tell a player of the log's place, against the
    code that puts it there. A published source tree has them elsewhere: nothing to check there."""

    @classmethod
    def setUpClass(cls):
        pages = [PAGES / "android.md", PAGES / "android-ja.md"]
        if not any(p.is_file() for p in (*pages, FORM)):
            raise unittest.SkipTest("the pages are not in this tree's tools/publish")
        # One space for each line break: a sentence may be wrapped anywhere.
        cls.pages = {p.name: " ".join(p.read_text(encoding="utf-8").split()) for p in pages}
        form = " ".join(FORM.read_text(encoding="utf-8").split())
        cls.texts = {**cls.pages, FORM.name: form.partition(" id: log ")[2]}  # its Output field

        app = cls.code("port/android/app/build.gradle", r"applicationId = '([\w.]+)'")
        logs = cls.code("port/android/loader/runlog.c", r'"%s/(\w+)", folder\)')
        cls.folder = f"Android/data/{app}/files/{logs}"
        cls.names = re.findall(r'"([\w-]+)"', cls.code("port/android/loader/runlog.c", r"\bruns\[RUNS\] = \{(.*?)\}"))
        cls.tag = cls.code("port/android/loader/xgloader.c", r'(?m)^#define TAG "(\w+)"$')

    @staticmethod
    def code(path: str, pattern: str) -> str:
        """The one place in a source file that says it."""
        found = re.findall(pattern, (ROOT / path).read_text(encoding="utf-8"))
        if len(found) != 1:
            raise AssertionError(f"{path}: {len(found)} matches of {pattern}, not one")
        return found[0]

    def check_says(self, texts: dict[str, str], what: str, pattern: str | None = None) -> None:
        """Each text has what (or a match of pattern); a failure names the page and what it lacks, not all its text."""
        for name, text in texts.items():
            with self.subTest(page=name):
                self.assertTrue(re.search(pattern or re.escape(what), text), f"{name} does not say: {what}")

    def test_folder(self):
        self.check_says(self.texts, self.folder)
        self.check_says(self.pages, f"adb pull /sdcard/{self.folder} ")

    def test_file_names(self):
        self.assertEqual(len(self.names), 3)
        for run in self.names:
            self.check_says(self.pages, f"`{run}.log`")

    def test_logcat_tag(self):
        self.check_says(self.texts, f"adb logcat -s {self.tag}", rf"\badb logcat (-d )?-s {self.tag}(?![\w:.-])")


if __name__ == "__main__":
    unittest.main()
