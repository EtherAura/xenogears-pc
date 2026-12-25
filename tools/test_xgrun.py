#!/usr/bin/env python3
"""tools/xgrun.py: a headless run's environment, the disc images' paths, the game in a build, the GPU lock
shared within a process and taken from another, a test's parts side by side, its checks. No game, GPU or disc needed."""

from __future__ import annotations

import io
import os
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from concurrent.futures import ThreadPoolExecutor
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import xgrun  # noqa: E402


class EnvTests(unittest.TestCase):
    def test_headless_over_the_base_and_extra_over_that(self):
        base = {"PATH": "/bin", "XG_SETTINGS": "mine.ini", "XG_ENGINE": "enhanced", "XG_VK_DEVICE": "2"}
        env = xgrun.headless_env(base, XG_CLOCK="step", SDL_AUDIO_DRIVER="disk")
        self.assertEqual(env, {"PATH": "/bin", "XG_ENGINE": "enhanced", "XG_VK_DEVICE": "2", "XG_HEADLESS": "1",
                               "SDL_VIDEO_DRIVER": "offscreen", "SDL_AUDIO_DRIVER": "disk", "XG_SETTINGS": "none",
                               "XG_CLOCK": "step"})
        self.assertEqual(base["XG_SETTINGS"], "mine.ini")  # the base is not changed
        kept = xgrun.headless_env(base, keep=("XG_VK_DEVICE",))
        self.assertNotIn("XG_ENGINE", kept)
        self.assertEqual((kept["XG_VK_DEVICE"], kept["PATH"]), ("2", "/bin"))
        with patch.dict(os.environ, {"XG_TEST_FROM_HOST": "yes"}):
            self.assertEqual(xgrun.headless_env()["XG_TEST_FROM_HOST"], "yes")

    def test_game_env(self):
        out = Path("/scratch/run")
        env = xgrun.game_env(out, 600, base={"HOME": "/h"}, XG_BOOT_MODE="2")
        self.assertEqual(env, {"HOME": "/h", **xgrun.HEADLESS, "XG_CLOCK": "step", "XG_QUIT_AT": "600",
                               "XG_CARD_DIR": "/scratch/run/cards", "XG_VK_DEVICE": "1", "TMPDIR": "/scratch/run",
                               "XG_BOOT_MODE": "2"})
        self.assertEqual(xgrun.game_env(out, 1, base={"XG_VK_DEVICE": "nvidia"})["XG_VK_DEVICE"], "nvidia")
        self.assertEqual(xgrun.game_env(out, 1, base={}, device="intel")["XG_VK_DEVICE"], "intel")
        self.assertEqual(xgrun.game_env(out, 1, base={"XG_VK_DEVICE": "0"}, keep=())["XG_VK_DEVICE"], "1")


class DiscTests(unittest.TestCase):
    def test_names_and_paths(self):
        self.assertEqual(xgrun.disc_name("us", 1), "Xenogears (USA) (Disc 1)")
        self.assertEqual(xgrun.disc_name("Japan", 2), "Xenogears (Japan) (Disc 2)")
        self.assertEqual(xgrun.disc_name("JP", "2"), "Xenogears (Japan) (Disc 2)")
        self.assertEqual(xgrun.disc_image("jp", 1, ".bin", root=Path("/r")),
                         Path("/r/bin/Xenogears (Japan) (Disc 1)/Xenogears (Japan) (Disc 1).bin"))
        self.assertEqual(xgrun.disc_image("USA", 2), xgrun.ROOT / xgrun.DISCS["us2"])
        self.assertEqual(xgrun.DISCS, {
            "us1": "bin/Xenogears (USA) (Disc 1)/Xenogears (USA) (Disc 1).cue",
            "us2": "bin/Xenogears (USA) (Disc 2)/Xenogears (USA) (Disc 2).cue",
            "jp1": "bin/Xenogears (Japan) (Disc 1)/Xenogears (Japan) (Disc 1).cue",
            "jp2": "bin/Xenogears (Japan) (Disc 2)/Xenogears (Japan) (Disc 2).cue",
        })


class ExecutableTests(unittest.TestCase):
    def test_which_game(self):
        with tempfile.TemporaryDirectory() as t:
            b = Path(t)
            self.assertEqual(xgrun.game_executable(b), b / "xenogears")  # none yet
            (b / "xenogears-enhanced.exe").touch()
            self.assertEqual(xgrun.game_executable(b), b / "xenogears-enhanced.exe")
            self.assertEqual(xgrun.game_command(b), (["wine"] if os.name != "nt" else []) +
                             [str(b / "xenogears-enhanced.exe")])
            (b / "xenogears-enhanced").touch()
            self.assertEqual(xgrun.game_command(b), [str(b / "xenogears-enhanced")])
            (b / "xenogears").touch()
            self.assertEqual(xgrun.game_executable(b), b / "xenogears")


@unittest.skipIf(xgrun.fcntl is None, "the GPU lock is flock's (not on Windows)")
class GpuLockTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.lock = Path(self.tmp.name) / "gpu.lock"
        p = patch.dict(os.environ, XG_GPU_LOCK=str(self.lock))
        p.start()
        self.addCleanup(p.stop)

    def free(self) -> bool:
        """Whether another process could take the lock now."""
        code = ("import fcntl, os, sys; fd = os.open(sys.argv[1], os.O_RDONLY)\n"
                "try: fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)\nexcept BlockingIOError: sys.exit(1)")
        return subprocess.run([sys.executable, "-c", code, str(self.lock)]).returncode == 0

    def test_path(self):
        self.assertEqual(xgrun.gpu_lock_path(), str(self.lock))
        with patch.dict(os.environ, XG_GPU_LOCK=""):
            self.assertEqual(xgrun.gpu_lock_path(), "/tmp/xg-intel-gpu.lock")

    def test_shared_in_the_process_and_released(self):
        with xgrun.gpu_locked():
            self.assertTrue(self.lock.exists())
            self.assertFalse(self.free())
            with xgrun.gpu_locked():
                self.assertEqual(xgrun.gpu_lock.users, 2)
            self.assertFalse(self.free())
        self.assertEqual(xgrun.gpu_lock.users, 0)
        self.assertTrue(self.free())
        with xgrun.gpu_locked(enabled=False):
            self.assertEqual(xgrun.gpu_lock.users, 0)

    # Another process that waits for the lock, holds it for 0.2 s and prints when (CLOCK_MONOTONIC, the same
    # clock as this process's).
    OTHER = ("import fcntl, os, sys, time; fd = os.open(sys.argv[1], os.O_RDONLY)\n"
             "print('asks', flush=True); fcntl.flock(fd, fcntl.LOCK_EX); a = time.monotonic(); time.sleep(0.2)\n"
             "print(a, time.monotonic(), flush=True)")

    def batch(self, workers: int, lock) -> tuple[list, list]:
        """Short runs without a gap, side by side in `workers` threads, until another process that asked for the
        lock in the middle of them has had it (or 30 s are over): the runs' times and the other's."""
        runs, over, limit = [], threading.Event(), time.monotonic() + 30

        def work():
            while not over.is_set() and time.monotonic() < limit:
                with lock.held():
                    a = time.monotonic()
                    time.sleep(0.05)
                    runs.append((a, time.monotonic()))

        pool = [threading.Thread(target=work) for _ in range(workers)]
        for w in pool:
            w.start()
        while not self.lock.exists():
            time.sleep(0.01)
        other = subprocess.Popen([sys.executable, "-c", self.OTHER, str(self.lock)], stdout=subprocess.PIPE, text=True)
        self.addCleanup(other.kill)
        said = other.communicate()[0].split()[1:]
        over.set()
        for w in pool:
            w.join()
        return runs, [float(x) for x in said]

    def test_a_long_batch_lets_another_process_in(self):
        for workers in (1, 4):
            with self.subTest(workers=workers):
                lock = xgrun.GpuLock()
                lock.SHARE, lock.PAUSE = 0.3, 0.5
                runs, (a, b) = self.batch(workers, lock)
                self.assertLess(b, max(end for _, end in runs), "it had the lock only after the batch's end")
                self.assertEqual([r for r in runs if r[0] < b and a < r[1]], [], f"runs beside the other's {a}..{b}")
                self.assertEqual(lock.users, 0)
                self.assertTrue(self.free())

    def test_a_young_hold_takes_users_in_at_once(self):
        lock = xgrun.GpuLock()
        with ThreadPoolExecutor(2) as pool, lock.held():
            pool.submit(self.enter_and_leave, lock).result(timeout=30)
            self.assertEqual(lock.users, 1)
        self.assertEqual(lock.users, 0)

    @staticmethod
    def enter_and_leave(lock):
        with lock.held():
            pass

    def test_an_old_hold_never_waits_for_itself(self):
        lock = xgrun.GpuLock()
        lock.SHARE, lock.PAUSE = 0.0, 0.0
        with lock.held():
            with lock.held():  # the same thread again
                self.assertEqual(lock.users, 2)
            self.assertEqual(lock.users, 1)
            self.assertFalse(self.free())
        lock.SHARE = 0.2  # a thread of a pool under this thread's hold: it comes in, though later
        with ThreadPoolExecutor(1) as pool, lock.held():
            time.sleep(0.3)
            pool.submit(self.enter_and_leave, lock).result(timeout=30)
            self.assertFalse(self.free())
        self.assertEqual(lock.users, 0)
        self.assertTrue(self.free())


class SideBySideTests(unittest.TestCase):
    def most_at_once(self, budget: str, each: int) -> int:
        lock, now, most = threading.Lock(), [0], [0]

        def part():
            with lock:
                now[0] += 1
                most[0] = max(most[0], now[0])
            time.sleep(0.05)
            with lock:
                now[0] -= 1

        with patch.dict(os.environ, {"XG_YIELD_JOBS": budget}):
            xgrun.side_by_side([part] * 6, each)
        return most[0]

    def test_the_budget_counts_every_process_of_a_part(self):
        self.assertEqual(self.most_at_once("1", 1), 1)
        self.assertEqual(self.most_at_once("1", 2), 1)  # (a pair is one part: it runs whatever the budget)
        self.assertLessEqual(self.most_at_once("5", 2), 2)
        self.assertGreater(self.most_at_once("6", 1), 1)

    def test_every_part_runs_and_the_first_error_is_raised(self):
        ran = []

        def bad(name):
            ran.append(name)
            raise AssertionError(name)

        out = io.StringIO()
        with redirect_stdout(out), self.assertRaisesRegex(AssertionError, "one"):
            xgrun.side_by_side([lambda: bad("one"), lambda: ran.append("two"), lambda: bad("three")])
        self.assertEqual(sorted(ran), ["one", "three", "two"])
        self.assertEqual(out.getvalue(), "AssertionError: three\n")


class ChecksTests(unittest.TestCase):
    def test_lines_and_failures(self):
        check = xgrun.Checks()
        out = io.StringIO()
        with redirect_stdout(out):
            self.assertTrue(check(1, "one"))
            self.assertFalse(check(False, "two", "  why\n"))
            self.assertFalse(check([], "three"))
        self.assertEqual(out.getvalue(), "ok    one\nFAIL  two\n      why\nFAIL  three\n")
        self.assertEqual(check.failures, ["two", "three"])


if __name__ == "__main__":
    unittest.main()
