#!/usr/bin/env python3
"""Unit tests of tools/android_testlab_check.py's script and judgement (no Test Lab): the Robo
script's steps, the device and results parsing, and what in a phone's logcat and screenshot fails
it."""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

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

    def test_results_folder(self):
        for path in ("gs://bucket/test-run", "gs://bucket/test-run/"):
            self.assertEqual(lab.results_folder(path), "gs://bucket/test-run/")
        for path in ("gs://bucket/", "gs://bucket/*", "test-run", ""):
            with self.assertRaises(argparse.ArgumentTypeError):
                lab.results_folder(path)

    def test_interrupted_client_keeps_the_folder(self):
        def stop(cmd, stdout, stderr, timeout):
            self.assertEqual(cmd[1:5], ["firebase", "test", "android", "run"])
            self.assertEqual(cmd[cmd.index("--scenario-numbers") + 1], "1,2")
            self.assertEqual(cmd[cmd.index("--results-dir") + 1], "xg-testlab-unique")
            self.assertEqual(stderr, subprocess.STDOUT)
            stdout.write("Raw results [https://console.developers.google.com/storage/browser/bucket/xg-testlab-unique/]")
            raise subprocess.TimeoutExpired(cmd, timeout)

        with tempfile.TemporaryDirectory() as root:
            a = argparse.Namespace(apk="test.apk", timeout=1800, project=None, work=Path(root))
            with mock.patch.object(subprocess, "run", stop), mock.patch.object(asc, "say"):
                self.assertIsNone(lab.submit("gcloud", a, [("stallion", "36")], (1, 2), "unique"))
            self.assertEqual(lab.results_url((a.work / "gcloud.txt").read_text()), "gs://bucket/xg-testlab-unique/")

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

    def test_menu_reopens_after_back(self):
        for pid in (11773, 14991):
            with self.subTest(pid=pid):
                log = "\n".join([
                    line(11773, "xenogears", lab.WINDOW, at="07:53:21.646"),
                    line(11773, "xenogears", lab.SETUP_SHOWN, at="07:53:21.811"),
                    line(11773, "xenogears", lab.PICKER_CLOSED, at="07:54:14.435"),
                    line(pid, "xenogears", lab.SETUP_SHOWN, at="07:55:53.856"),
                ])
                self.assertIsNone(lab.first_picture(log))
                self.assertAlmostEqual(lab.under_picker(log), 0.165, places=3)
                self.assertEqual(lab.judge(log, PKG, LIT), [])

    def test_second_process_cannot_complete_first_start(self):
        log = "\n".join([
            line(10, "xgport", lab.PICKER_CLOSED),
            line(10, "xenogears", lab.WINDOW),
            line(11, "xenogears", lab.SETUP_SHOWN),
        ])
        self.assertIsNone(lab.first_picture(log))
        self.assertIsNone(lab.under_picker(log))
        self.assertEqual(lab.judge(log, PKG, LIT), ["the setup screen never drew"])

    def test_under_picker_across_midnight(self):
        log = "\n".join([
            line(10, "xenogears", lab.WINDOW, at="23:59:59.850"),
            line(10, "xenogears", lab.SETUP_SHOWN, at="00:00:00.050"),
            line(10, "xgport", lab.PICKER_CLOSED, at="00:00:10.100"),
        ])
        self.assertAlmostEqual(lab.under_picker(log), 0.2, places=3)
        self.assertIsNone(lab.first_picture(log))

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

    def test_startup_gpu_and_crash_build(self):
        log = "\n".join([
            line(17, "another", "vulkan: using other, no interlock"),
            line(18, "xenogears", "vulkan: device 0: PowerVR DXT, Vulkan 1.3"),
            line(18, "xenogears", "vulkan: using PowerVR DXT, no interlock"),
            line(19, "DEBUG   ", "Build fingerprint: 'google/frankel/frankel:16/BD1A.250702.001/13724644:user/release-keys'",
                 level="F"),
        ])
        self.assertEqual(lab.graphics_info(log, False), {
            "gpu": "vulkan: using PowerVR DXT, no interlock", "vulkan_version": "1.3",
            "driver_version": "", "android_build": "BD1A.250702.001"})

    def test_startup_driver_before_device_creation(self):
        log = "\n".join([
            line(18, "xenogears", "Android build CP1A.260505.005"),
            line(18, "xenogears", "vulkan: device 0: PowerVR DXT, Vulkan 1.4"),
            line(19, "another", "vulkan: driver 0x00000001 for PowerVR DXT"),
            line(18, "xenogears", "vulkan: driver 0x0012abcd for PowerVR DXT"),
            line(18, "xenogears", "vulkan: vkCreateDevice failed (-1)"),
        ])
        self.assertEqual(lab.graphics_info(log, False), {
            "gpu": "PowerVR DXT", "vulkan_version": "1.4",
            "driver_version": "0x0012abcd", "android_build": "CP1A.260505.005"})

    def test_gpu_version_follows_selected_device(self):
        log = "\n".join([gl("Android build CP1A.260505.005"),
                         gl("gputest: vulkan: device 0: Other GPU, Vulkan 1.3"),
                         gl("gputest: vulkan: device 1: PowerVR DXT, Vulkan 1.4 (interlock)"),
                         gl("gputest: vulkan: driver 0x00000001 for Other GPU"),
                         gl("gputest: vulkan: driver 0xabcdef01 for PowerVR DXT"),
                         gl("orderedgputest: vulkan: driver 0xabcdef01 for PowerVR DXT"),
                         gl("gputest: vulkan: using PowerVR DXT, fragment shader interlock")])
        self.assertEqual(lab.graphics_info(log, True), {
            "gpu": "PowerVR DXT, fragment shader interlock", "vulkan_version": "1.4",
            "driver_version": "0xabcdef01", "android_build": "CP1A.260505.005"})
        ambiguous = log + "\n" + gl("gputest: vulkan: device 2: PowerVR DXT, Vulkan 1.3")
        self.assertEqual(lab.graphics_info(ambiguous, True)["vulkan_version"], "")
        conflict = log + "\n" + gl("gputest: vulkan: driver 0xabcdef02 for PowerVR DXT")
        self.assertEqual(lab.graphics_info(conflict, True)["driver_version"], "")

    def test_missing_version_and_build_in_older_log(self):
        log = gl("gputest: vulkan: using Mali-G715, no interlock")
        self.assertEqual(lab.graphics_info(log, True), {
            "gpu": "Mali-G715, no interlock", "vulkan_version": "", "driver_version": "", "android_build": ""})

    def test_all_pass(self):
        log = "\n".join(scenario(1, self.OFF, {"gputest": "exit 0", "orderedgputest": "exit 0"})
                        + scenario(2, self.ON, {"gputest": "exit 0", "orderedgputest": "exit 0"}))
        scs = lab.gpu_tests(log)
        self.assertEqual(sorted(scs), [1, 2])
        self.assertEqual(scs[1]["robust"], self.OFF)
        self.assertEqual(scs[2]["tests"], {"gputest": "exit 0", "orderedgputest": "exit 0"})
        self.assertEqual(lab.judge_gpu_tests(scs), [])

    def test_missing_log_and_missing_program(self):
        programs = {"gputest", "orderedgputest"}
        lines = scenario(1, self.OFF, {name: "exit 0" for name in programs})
        self.assertEqual(lab.judge_gpu_tests(lab.gpu_tests("\n".join(lines)), (1,), programs), [])
        lost_line = "\n".join(line for line in lines if "orderedgputest: exit" not in line)
        self.assertEqual(lab.judge_gpu_tests(lab.gpu_tests(lost_line), (1,), programs), [
            "scenario 1 missing results for orderedgputest",
            "scenario 1 summary disagrees with the logged test results",
        ])
        skipped = "\n".join(scenario(1, self.OFF, {"gputest": "exit 0"}))
        self.assertEqual(lab.judge_gpu_tests(lab.gpu_tests(skipped), (1,), programs),
                         ["scenario 1 missing results for orderedgputest"])

    def test_summary_must_match_the_scenario_and_outcomes(self):
        lines = scenario(1, self.OFF, {"gputest": "exit 0"}, finish=False)
        log = "\n".join(lines + [gl("scenario 2: 1 passed, 0 failed")])
        self.assertFalse(lab.gpu_tests(log)[1]["done"])
        log = "\n".join(lines + [gl("scenario 1: 0 passed, 1 failed: gputest")])
        self.assertEqual(lab.judge_gpu_tests(lab.gpu_tests(log), (1,)),
                         ["scenario 1 summary disagrees with the logged test results"])

    def test_arm64_programs(self):
        with tempfile.TemporaryDirectory() as root:
            apk = Path(root) / "test.apk"
            with zipfile.ZipFile(apk, "w") as z:
                z.writestr("lib/x86_64/libxgtest_transitiontest.so", b"")
                z.writestr("lib/arm64-v8a/libxenogears-us.so", b"")
            with self.assertRaises(asc.SetupError):
                lab.gpu_programs(apk, False)
            with zipfile.ZipFile(apk, "a") as z:
                z.writestr("lib/arm64-v8a/libxgtest_gputest.so", b"")
            with self.assertRaises(asc.SetupError):
                lab.gpu_programs(apk, True)
            with zipfile.ZipFile(apk, "a") as z:
                z.writestr("lib/arm64-v8a/libxgtest_transitiontest.so", b"")
            self.assertEqual(lab.gpu_programs(apk, False), {"gputest", "transitiontest"})
            self.assertEqual(lab.gpu_programs(apk, True), {"transitiontest"})

    def test_gpu_modes_submit_the_requested_scenarios(self):
        with tempfile.TemporaryDirectory() as root:
            apk = Path(root) / "test.apk"
            with zipfile.ZipFile(apk, "w") as z:
                z.writestr("lib/arm64-v8a/libxgtest_gputest.so", b"")
            for flag, numbers in (("--gpu-defaults", "2"), ("--gpu-tests", "1,2")):
                args = ["check", "--apk", str(apk), flag, "--work", root]
                with self.subTest(flag=flag), mock.patch.object(sys, "argv", args), \
                        mock.patch.object(asc, "launcher_of", return_value=(PKG, "")), \
                        mock.patch.object(lab, "gcloud", return_value="gcloud"), mock.patch.object(asc, "say"), \
                        mock.patch.object(subprocess, "run", side_effect=subprocess.TimeoutExpired("gcloud", 3600)) as run:
                    self.assertEqual(lab.main(), 2)
                    run.assert_called_once()
                    cmd = run.call_args.args[0]
                    self.assertEqual(cmd[cmd.index("--type") + 1], "game-loop")
                    self.assertEqual(cmd[cmd.index("--scenario-numbers") + 1], numbers)

    def test_read_existing_results_without_submitting(self):
        url = "gs://bucket/run/"
        log = "\n".join([gl("Android build ABC.123"), gl("gputest: vulkan: device 0: Mali-G715, Vulkan 1.3"),
                         gl("gputest: vulkan: driver 0x00001234 for Mali-G715")]
                        + scenario(1, self.OFF, {"gputest": "exit 0"}) + scenario(2, self.ON, {"gputest": "exit 0"}))

        def storage(cmd, timeout):
            if cmd[1:3] == ["storage", "ls"]:
                return subprocess.CompletedProcess(cmd, 0, url + "stallion-36-en-landscape/logcat\n", "")
            self.assertEqual(cmd[1:3], ["storage", "cp"])
            Path(cmd[-1]).write_text(log)
            return subprocess.CompletedProcess(cmd, 0, "", "")

        with tempfile.TemporaryDirectory() as root:
            apk = Path(root) / "test.apk"
            with zipfile.ZipFile(apk, "w") as z:
                z.writestr("lib/arm64-v8a/libxgtest_gputest.so", b"")
                z.writestr("lib/arm64-v8a/libxgtest_transitiontest.so", b"")

            def check(flag, expected):
                args = ["check", "--apk", str(apk), flag, "--work", root, "--results", url]
                with mock.patch.object(sys, "argv", args), mock.patch.object(asc, "launcher_of", return_value=(PKG, "")), \
                        mock.patch.object(lab, "gcloud", return_value="gcloud"), mock.patch.object(lab, "run", storage), \
                        mock.patch.object(asc, "say"), mock.patch.object(lab, "submit") as submit:
                    self.assertEqual(lab.main(), 1 if expected else 0)
                    submit.assert_not_called()
                report = json.loads((Path(root) / "report.json").read_text())["stallion"]
                self.assertEqual(report["problems"], expected)
                return report

            missing = [f"scenario {n} missing results for transitiontest" for n in (1, 2)]
            report = check("--gpu-tests", missing)
            self.assertEqual(report["vulkan_version"], "1.3")
            self.assertEqual(report["driver_version"], "0x00001234")
            self.assertEqual(report["android_build"], "ABC.123")
            check("--gpu-defaults", ["scenario 2 missing results for transitiontest"])
            log = "\n".join(scenario(2, self.ON, {"gputest": "exit 0", "transitiontest": "exit 0"}))
            check("--gpu-defaults", [])
            check("--gpu-tests", ["scenario 1 never started"])

    def test_robust_off_alone(self):
        log = "\n".join(scenario(1, self.OFF, {"gputest": "exit 1"}, extra=["gputest: line 352: direct()"])
                        + scenario(2, self.ON, {"gputest": "exit 0"}))
        scs = lab.gpu_tests(log)
        self.assertIn("line 352: direct()", scs[1]["tails"]["gputest"])
        problems = lab.judge_gpu_tests(scs)
        self.assertTrue(any("failed gputest (exit 1)" in p for p in problems))
        self.assertIn("failed with robust access off alone: gputest", problems)
        self.assertEqual(lab.judge_gpu_tests(scs, (2,), {"gputest"}), [])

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
