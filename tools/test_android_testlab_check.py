#!/usr/bin/env python3
"""Unit tests of tools/android_testlab_check.py's script and judgement (no Test Lab): the Robo
script's steps, the device and results parsing, and what in a phone's logcat and screenshot fails
it."""
from __future__ import annotations

import sys
import unittest
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import android_testlab_check as lab  # noqa: E402
import android_start_check as asc  # noqa: E402

PKG = "io.github.etheraura.xgport"


def line(pid: int, tag: str, msg: str, level: str = "I", at: str = "07:16:48.967") -> str:
    return f"12-09 {at} {pid:5d} {pid:5d} {level} {tag}: {msg}"


START = line(1485, "ActivityManager", f"Start proc 1748:{PKG}/u0a322 for next-top-activity {{{PKG}/{PKG}.XgActivity}}")
GOOD = "\n".join([
    START,
    line(1748, "xenogears", "vulkan: using Mali-G715, no interlock, tile image reads"),
    line(1748, "xgport", lab.PICKER_CLOSED, at="09:05:44.631"),
    line(1748, "xenogears", "present: window 2424x1080 (2424x1080 pixels); aspect 4:3, scale fit", at="09:05:45.100"),
    line(1748, "xenogears", "ui: settings menu open (vblank 0, window 2424x1080, 2424x1080 pixels); the game is paused",
         at="09:05:57.439"),
])
LIT, BLACK = 0.58, 0.0


class Script(unittest.TestCase):
    def test_steps(self):
        events = lab.robo_script()
        kinds = [e["eventType"] for e in events]
        self.assertEqual(kinds.index("PRESSED_BACK"), 1)  # Back on the picker, once
        self.assertEqual(kinds.count("PRESSED_BACK"), 1)  # a second would end the app's activity
        shells = [e["command"] for e in events if e["eventType"] == "ADB_SHELL_COMMAND"]
        for shot in lab.SHOTS:
            self.assertIn(f"screencap {lab.PULL_DIR}/{shot}", shells)
        for command in shells:  # Robo runs no shell
            self.assertFalse(set(command) & set(";>|&"), command)
        self.assertGreater(kinds.index("ADB_SHELL_COMMAND"), kinds.index("PRESSED_BACK"))
        self.assertEqual(kinds[-1], "WAIT")  # the game left running after the shot

    def test_fits_the_timeout(self):
        waited = sum(e.get("delayTime", 0) for e in lab.robo_script()) / 1000
        self.assertLess(waited + 30, lab.TIMEOUT)  # the install and Robo's start besides


class Parsing(unittest.TestCase):
    def test_device(self):
        self.assertEqual(lab.parse_device("stallion,36"), ("stallion", "36"))
        self.assertEqual(lab.parse_device("a23xq,version=34"), ("a23xq", "34"))
        for bad in ("stallion", ",36", "b0q,sixteen"):
            with self.assertRaises(asc.SetupError):
                lab.parse_device(bad)

    def test_results_url(self):
        out = ("Raw results will be stored in your GCS bucket at "
               "[https://console.developers.google.com/storage/browser/test-lab-abc-def/xg-testlab-20261209-120000/]\n")
        self.assertEqual(lab.results_url(out), "gs://test-lab-abc-def/xg-testlab-20261209-120000/")
        self.assertIsNone(lab.results_url("ERROR: no matrix"))

    def test_device_folders(self):
        base = "gs://test-lab-abc/xg-testlab-1/"
        listing = [base + "stallion-36-en-landscape/logcat",
                   base + "stallion-36-en-landscape/artifacts/data/local/tmp/xgcheck/shown.raw",
                   base + "b0q-36-en-landscape/logcat",
                   base + "b0qksx-36-en-landscape/logcat"]  # another model whose name starts the same
        found = lab.device_folders(listing, [("stallion", "36"), ("b0q", "36"), ("a23xq", "34")])
        self.assertEqual(found, {"stallion": base + "stallion-36-en-landscape/", "b0q": base + "b0q-36-en-landscape/"})


class Judgement(unittest.TestCase):
    def test_a_good_start(self):
        self.assertEqual(lab.judge(GOOD, PKG, LIT), [])

    def test_first_picture(self):
        self.assertAlmostEqual(lab.first_picture(GOOD), 12.808, places=3)
        self.assertIsNone(lab.first_picture(START))
        late = GOOD.replace("09:05:44.631", "23:59:55.000").replace("09:05:57.439", "00:00:05.000")
        self.assertAlmostEqual(lab.first_picture(late), 10.0, places=3)  # across midnight

    def test_under_the_picker(self):
        self.assertIsNone(lab.under_picker(GOOD))  # the setup screen after the picker closed
        log = "\n".join([
            START,
            line(1748, "xenogears", "present: window 960x720 (2264x943 pixels, android)", at="06:15:50.815"),
            line(1748, "xenogears", "ui: settings menu open (vblank 0, window 2264x943)", at="06:15:53.755"),
            line(1748, "xenogears", lab.PICKER_CLOSED, at="06:16:44.443"),
        ])
        self.assertIsNone(lab.first_picture(log))
        self.assertAlmostEqual(lab.under_picker(log), 2.94, places=2)
        self.assertEqual(lab.judge(log, PKG, LIT), [])

    def test_setup_screen_never_drew(self):
        log = "\n".join(l for l in GOOD.splitlines() if lab.SETUP_SHOWN not in l)
        self.assertEqual(lab.judge(log, PKG, LIT), ["the setup screen never drew"])

    def test_black(self):
        self.assertEqual(len(lab.judge(GOOD, PKG, BLACK)), 1)
        self.assertIn("black", lab.judge(GOOD, PKG, BLACK)[0])
        self.assertEqual(lab.judge(GOOD, PKG, None), ["no screenshot"])

    def test_lost_device(self):
        log = GOOD + "\n" + line(1748, "xenogears", "vulkan: the graphics device was lost (a driver reset or a GPU fault); the game ends")
        self.assertEqual(lab.judge(log, PKG, LIT), ["the graphics device was lost"])

    def test_picker_and_window(self):
        log = "\n".join(l for l in GOOD.splitlines()
                        if lab.PICKER_CLOSED not in l and lab.WINDOW not in l and lab.SETUP_SHOWN not in l)
        problems = lab.judge(log, PKG, LIT)
        self.assertEqual(len(problems), 2)
        self.assertIn("folder picker", problems[0])
        self.assertIn("window", problems[1])

    def test_crash_and_report(self):
        log = "\n".join([GOOD,
                         line(1748, "libc", "Fatal signal 6 (SIGABRT), code -1 (SI_QUEUE) in tid 1786 (Thread-3)", "F"),
                         line(1485, "ActivityManager", f"Start proc 2001:{PKG}:report/u0a322 for activity")])
        problems = lab.judge(log, PKG, LIT)
        self.assertTrue(any("Fatal signal" in p for p in problems))
        self.assertIn("the app showed its crash report", problems)

    def test_another_packages_report_is_not_ours(self):
        log = GOOD + "\n" + line(1485, "ActivityManager", f"Start proc 2001:{PKG}.dev:report/u0a323 for activity")
        self.assertEqual(lab.judge(log, PKG, LIT), [])


if __name__ == "__main__":
    unittest.main()
