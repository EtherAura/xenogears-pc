#!/usr/bin/env python3
"""The Android loader's run log (port/android/loader/runlog.c), built for the host and driven line by line.

The crash report on the next start shows the end of the run's log (CrashReport.java), so the file must keep
what a crash leaves: at LOG_CAP it keeps its start (the process line and LOG_HEAD_LINES more, within
LOG_HEAD_MAX bytes), one line saying lines were left out, and its newest LOG_KEEP bytes from a whole line on.
The trim reads the file back (pread): a file opened write-only stopped the log at its first trim, which a test
like this one caught before it shipped. And at each start the run before's file becomes previous-run.log.

    python tools/test_android_run_log.py
"""

from __future__ import annotations

import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOADER = ROOT / "port/android/loader"
MARK = b"[... lines left out: this file keeps the start of the run and its newest lines ...]\n"
FIRST = re.compile(rb"^xenogears log: process (\d+), started \d{4}-\d\d-\d\d \d\d:\d\d:\d\d UTC\n")

# Lines from standard input to the log in the folder argv[1]; then the limits, for the checks.
DRIVER = r'''
#include "runlog.h"
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    runLogOpen(argv[1]);
    char* line = NULL;
    size_t size = 0;
    ssize_t n;
    while ((n = getline(&line, &size, stdin)) > 0) {
        if (line[n - 1] == '\n') n--;
        runLogLine(line, (size_t)n);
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
        subprocess.run([cc, "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", str(LOADER), str(driver),
                        str(LOADER / "runlog.c"), "-o", str(cls.exe)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def setUp(self):
        self.folder = Path(tempfile.mkdtemp(prefix="run-", dir=self.temp.name))

    def run_log(self, lines: list[bytes]) -> bytes:
        """The lines through the loader's log; the file it leaves."""
        out = subprocess.run([str(self.exe), str(self.folder)], input=b"".join(l + b"\n" for l in lines),
                             capture_output=True, check=True).stdout.split()
        self.cap, self.keep, self.head_lines, self.head_max = (int(v) for v in out)
        return (self.folder / "last-run.log").read_bytes()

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

    def test_unwritable_folder(self):
        # No file where none can be made: the lines go on to logcat alone, and nothing fails.
        out = subprocess.run([str(self.exe), str(self.folder / "missing")], input=b"a line\n",
                             capture_output=True, check=True)
        self.assertEqual(out.returncode, 0)
        self.assertFalse((self.folder / "missing").exists())


if __name__ == "__main__":
    unittest.main()
