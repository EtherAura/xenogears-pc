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


def gl(msg: str, level: str = "I") -> str:
    return line(5120, lab.GPU_TAG, msg, level)


def scenario(number: int, robust: str, outcomes: dict[str, str], finish: bool = True, extra: list[str] = ()) -> list[str]:
    lines = [gl(f"scenario {number}: robust access {robust}")]
    lines += [gl(e) for e in extra]
    for name, outcome in outcomes.items():
        lines.append(gl(f"{name}: vulkan: using Mali-G715, no interlock, tile image reads"))
        lines.append(gl(f"{name}: {outcome} (12.5 s)"))
    if finish:
        bad = [n for n, o in outcomes.items() if o != "exit 0"]
        lines.append(gl(f"scenario {number}: {len(outcomes) - len(bad)} passed, {len(bad)} failed"))
    return lines


class GpuTests(unittest.TestCase):
    OFF = "off (XG_VK_ROBUST=0)"
    ON = "as the game sets it"

    def test_all_pass(self):
        log = "\n".join(scenario(1, self.OFF, {"gputest": "exit 0", "orderedgputest": "exit 0"})
                        + scenario(2, self.ON, {"gputest": "exit 0", "orderedgputest": "exit 0"}))
        scs = lab.gpu_tests(log)
        self.assertEqual(sorted(scs), [1, 2])
        self.assertEqual(scs[1]["robust"], self.OFF)
        self.assertEqual(scs[2]["tests"], {"gputest": "exit 0", "orderedgputest": "exit 0"})
        self.assertEqual(lab.judge_gpu_tests(scs), [])

    def test_robust_off_alone(self):
        log = "\n".join(scenario(1, self.OFF, {"gputest": "exit 1"}, extra=["gputest: line 352: direct()"])
                        + scenario(2, self.ON, {"gputest": "exit 0"}))
        scs = lab.gpu_tests(log)
        self.assertIn("line 352: direct()", scs[1]["tails"]["gputest"])
        problems = lab.judge_gpu_tests(scs)
        self.assertTrue(any("failed gputest (exit 1)" in p for p in problems))
        self.assertIn("failed with robust access off alone: gputest", problems)

    def test_transition_scenarios(self):
        no_direct = self.OFF + ", {XG_VK_NO_DIRECT=1}"
        log = "\n".join(scenario(3, self.OFF, {"transitiontest": "exit 1"},
                                extra=[f"transitiontest: vulkan: {lab.LOST}"])
                        + scenario(4, no_direct, {"transitiontest": "exit 0"})
                        + scenario(5, self.ON, {"transitiontest": "exit 0"})
                        + scenario(6, self.OFF + ", {XG_GPU_ORDERED_BATCHES=0}", {"transitiontest": "exit 0"})
                        + scenario(7, self.OFF + ", {XG_VK_PRESENT_O0=1}", {"transitiontest": "exit 0"})
                        + scenario(8, self.OFF + ", {XG_DUMP_RANGE=100-1000000000}", {"transitiontest": "exit 0"}))
        scs = lab.gpu_tests(log)
        self.assertEqual(scs[4]["robust"], no_direct)
        self.assertEqual(lab.judge_gpu_tests(scs, lab.TRANSITION_SCENARIOS), [
            f"scenario 3 (robust access {self.OFF}): failed transitiontest (exit 1)",
            "scenario 3: the graphics device was lost",
        ])

    def test_lost_and_unfinished(self):
        log = "\n".join(scenario(1, self.OFF, {"gputest": "exit 0"}, finish=False,
                                  extra=[f"gputest: vulkan: {lab.LOST} (VkResult -4)"]))
        problems = lab.judge_gpu_tests(lab.gpu_tests(log))
        self.assertIn("scenario 1: the graphics device was lost", problems)
        self.assertTrue(any("scenario 1 did not finish" in p for p in problems))
        self.assertIn("scenario 2 never started", problems)

    def test_no_tests_packed(self):
        log = "\n".join([gl(f"scenario {n}: robust access x"), gl(f"scenario {n}: 0 passed, 0 failed")][i]
                        for n in lab.GPU_SCENARIOS for i in range(2))
        problems = lab.judge_gpu_tests(lab.gpu_tests(log))
        self.assertTrue(all("ran no test" in p for p in problems))
        self.assertEqual(len(problems), len(lab.GPU_SCENARIOS))

    def test_other_tags_ignored(self):
        log = "\n".join([line(1748, "xenogears", "gputest: exit 1 (1.0 s)")]
                        + scenario(1, self.OFF, {"gputest": "timed out after 900 s"}))
        scs = lab.gpu_tests(log)
        self.assertEqual(scs[1]["tests"], {"gputest": "timed out after 900 s"})


if __name__ == "__main__":
    unittest.main()
