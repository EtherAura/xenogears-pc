#!/usr/bin/env python3
"""Unit tests of tools/android_testlab_check.py's script and judgement (no Test Lab): the Robo
script's steps, the device and results parsing, and what in a phone's logcat and screenshot fails
it."""
from __future__ import annotations

import argparse
import json
import struct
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
                   base + "stallion-35-en-landscape/logcat",
                   base + "b0qksx-36-en-landscape/logcat",  # another model whose name starts the same
                   base + "b0q-36-en-landscape/logcat"]
        devices = [("stallion", "35"), ("stallion", "36"), ("b0q", "36"), ("a23xq", "34")]
        self.assertEqual(lab.device_folders(listing, devices), {
            ("stallion", "35"): base + "stallion-35-en-landscape/",
            ("stallion", "36"): base + "stallion-36-en-landscape/",
            ("b0q", "36"): base + "b0q-36-en-landscape/",
        })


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
    PASSED = {"gputest": "exit 0", "transitiontest": "exit 0"}

    def test_renderbench_needs_both_sweeps_even_after_exit_zero(self):
        rows = [f"renderbench: renderbench pass={p} scale={scale} frames=240 hash={scale:08x} "
                "wall_ms_mean=28.500 p50=21.500 p95=41.200 p99=50.000 over_16ms67=220 gpu_samples=0"
                for p, scales in [(1, (1, 2, 4)), (2, (4, 2, 1))] for scale in scales]
        rows[0] = rows[0].removesuffix("=0") + "=238 gpu_pass_ms_mean=2.100"
        rows = [row + " rgb=10c0ffee" for row in rows]

        def parse(extra):
            log = scenario(2, self.ON, {"renderbench": "exit 0"}, extra=extra)
            return lab.gpu_tests("\n".join(log))

        sc = parse(rows)
        self.assertEqual(lab.judge_gpu_tests(sc, (2,)), [])
        samples = sc[2]["renderbench"]["renderbench"]
        self.assertEqual(samples[0]["gpu_pass_ms_mean"], 2.1)
        self.assertEqual(samples[0]["gpu_samples"], 238)
        self.assertEqual(samples[0]["rgb"], "10c0ffee")
        self.assertIsNone(samples[1]["gpu_pass_ms_mean"])
        self.assertEqual(samples[1]["wall_ms_p95"], 41.2)
        self.assertEqual(samples[1]["over_60hz_budget"], 220)
        for bad in ([], rows[1:], rows + rows[:1], [rows[0].split(" gpu_pass")[0], *rows[1:]]):
            self.assertIn("incomplete or repeated timings", lab.judge_gpu_tests(parse(bad), (2,))[0])
        for old, new in (("hash=00000001", "hash=12345678"), ("rgb=10c0ffee", "rgb=01234567"),
                         ("frames=240", "frames=241")):
            bad = [*rows[:-1], rows[-1].replace(old, new)]
            self.assertIn("inconsistent benchmark runs", lab.judge_gpu_tests(parse(bad), (2,))[0])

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

    def check_results(self, flag, lines, expected):
        url = "gs://bucket/run/"

        def storage(cmd, timeout):
            if cmd[1:3] == ["storage", "ls"]:
                return subprocess.CompletedProcess(cmd, 0, url + "stallion-36-en-landscape/logcat\n", "")
            self.assertEqual(cmd[1:3], ["storage", "cp"])
            Path(cmd[-1]).write_text("\n".join(lines))
            return subprocess.CompletedProcess(cmd, 0, "", "")

        with tempfile.TemporaryDirectory() as root:
            apk = Path(root) / "test.apk"
            with zipfile.ZipFile(apk, "w") as z:
                z.writestr("lib/arm64-v8a/libxgtest_gputest.so", b"")
                z.writestr("lib/arm64-v8a/libxgtest_transitiontest.so", b"")

            args = ["check", "--apk", str(apk), flag, "--work", root, "--results", url]
            with mock.patch.object(sys, "argv", args), mock.patch.object(asc, "launcher_of", return_value=(PKG, "")), \
                    mock.patch.object(lab, "gcloud", return_value="gcloud"), mock.patch.object(lab, "run", storage), \
                    mock.patch.object(subprocess, "run", side_effect=AssertionError("unexpected subprocess")), \
                    mock.patch.object(asc, "say") as say, mock.patch.object(lab, "submit") as submit:
                self.assertEqual(lab.main(), 1 if expected else 0)
                submit.assert_not_called()
            report = json.loads((Path(root) / "report.json").read_text())["stallion"]
            self.assertEqual(report["problems"], expected)
            return report, [call.args[0] for call in say.call_args_list]

    def test_read_existing_results_without_submitting(self):
        lines = ([gl("Android build ABC.123"), gl("gputest: vulkan: device 0: Mali-G715, Vulkan 1.3"),
                  gl("gputest: vulkan: driver 0x00001234 for Mali-G715")]
                 + scenario(1, self.OFF, {"gputest": "exit 0"}) + scenario(2, self.ON, {"gputest": "exit 0"}))
        missing = [f"scenario {n} missing results for transitiontest" for n in (1, 2)]
        report, _ = self.check_results("--gpu-tests", lines, missing)
        self.assertEqual(report["vulkan_version"], "1.3")
        self.assertEqual(report["driver_version"], "0x00001234")
        self.assertEqual(report["android_build"], "ABC.123")
        self.check_results("--gpu-defaults", lines, ["scenario 2 missing results for transitiontest"])
        lines = scenario(2, self.ON, self.PASSED)
        self.check_results("--gpu-defaults", lines, [])
        self.check_results("--gpu-tests", lines, ["scenario 1 never started"])

    def test_distinct_scenarios(self):
        lines = scenario(1, self.OFF, self.PASSED) + scenario(2, self.ON, self.PASSED)
        report, _ = self.check_results("--gpu-tests", lines, [])
        self.assertEqual(report["scenarios"], {
            str(n): {"robust": robust, "tests": self.PASSED, "tails": {}, "done": True, "lost": False,
                     "summary": {"passed": 2, "failed": 0}} for n, robust in ((1, self.OFF), (2, self.ON))})

    def test_failure_then_pass(self):
        failed = scenario(2, self.ON, dict(self.PASSED, gputest="exit 1"), extra=["gputest: wrong pixel"])
        passed = scenario(2, self.ON, self.PASSED)
        report, messages = self.check_results("--gpu-defaults", failed + passed, [
            "scenario 2 was repeated",
            f"scenario 2 (robust access {self.ON}): failed gputest (exit 1)",
        ])
        sc = report["scenarios"]["2"]
        self.assertEqual(sc["tests"]["gputest"], "exit 1")
        self.assertIn("wrong pixel", sc["tails"]["gputest"])
        self.assertEqual(sc["repeats"][0]["tails"], {})
        self.assertIn("  scenario 2 gputest: " + " | ".join(sc["tails"]["gputest"]), messages)

    def test_repeated_passes(self):
        passed = scenario(2, self.ON, self.PASSED)
        off = scenario(1, self.OFF, {"gputest": "exit 1"}, extra=["gputest: unrequested"])
        _, messages = self.check_results("--gpu-defaults", passed + off + passed, ["scenario 2 was repeated"])
        self.assertFalse(any("unrequested" in msg for msg in messages))

    def test_unfinished_then_pass(self):
        lines = scenario(2, self.ON, self.PASSED, finish=False) + scenario(2, self.ON, self.PASSED)
        self.check_results("--gpu-defaults", lines, [
            "scenario 2 was repeated",
            "scenario 2 did not finish (Test Lab's timeout, or the activity ended)",
        ])

    def test_new_start_after_completion(self):
        lines = scenario(2, self.ON, self.PASSED) + scenario(2, self.ON, {}, finish=False)
        self.check_results("--gpu-defaults", lines, [
            "scenario 2 was repeated",
            "scenario 2 ran no test (an APK without --gpu-tests?)",
            "scenario 2 did not finish (Test Lab's timeout, or the activity ended)",
        ])

    def test_conflicting_program_results(self):
        for first, second in (("exit 1", "exit 0"), ("exit 0", "exit 1")):
            with self.subTest(first=first):
                lines = scenario(2, self.ON, dict(self.PASSED, gputest=second),
                                 extra=["gputest: first output", f"gputest: {first} (1.0 s)", "gputest: second output"])
                problems = [f"scenario 2: conflicting results for gputest ({first}, {second})",
                            f"scenario 2 (robust access {self.ON}): failed gputest (exit 1)"]
                if second == "exit 0":
                    problems.append("scenario 2 summary disagrees with the logged test results")
                report, _ = self.check_results("--gpu-defaults", lines, problems)
                sc = report["scenarios"]["2"]
                self.assertEqual(sc["tests"]["gputest"], "exit 1")
                tail = sc["tails"]["gputest"]
                self.assertEqual("first output" in tail, first == "exit 1")
                self.assertEqual("second output" in tail, second == "exit 1")

    def test_repeats_and_robust_off_alone(self):
        off = scenario(1, self.OFF, {"gputest": "exit 1"})
        failed = scenario(2, self.ON, {"gputest": "exit 1"}, extra=[f"gputest: vulkan: {lab.LOST}"])
        passed = scenario(2, self.ON, {"gputest": "exit 0"})
        for attempts in (failed + passed, passed + failed):
            scs = lab.gpu_tests("\n".join(off + attempts))
            self.assertEqual(lab.judge_gpu_tests(scs), [
                f"scenario 1 (robust access {self.OFF}): failed gputest (exit 1)",
                "scenario 2 was repeated",
                f"scenario 2 (robust access {self.ON}): failed gputest (exit 1)",
                "scenario 2: the graphics device was lost",
            ])
        self.assertEqual(lab.judge_gpu_tests(lab.gpu_tests("\n".join(off + off + passed)), (2,)), [])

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


class Results(unittest.TestCase):
    def check_levels(self, logs, problems, *, gpu=False):
        url = "gs://bucket/run/"
        files = {}
        for version, log in logs.items():
            prefix = f"{url}stallion-{version}-en-landscape/"
            files[prefix + "logcat"] = log.encode()
            if not gpu:
                # Two RGBA pixels, one lit on API 35 and both lit on API 36.
                raw = struct.pack("<4I", 2, 1, 1, 0) + b"\xff" * 4
                raw += b"\0" * 4 if version == "35" else b"\xff" * 4
                for shot in lab.SHOTS:
                    files[prefix + "artifacts" + lab.PULL_DIR + "/" + shot] = raw

        def storage(cmd, timeout):
            if cmd[1:3] == ["storage", "ls"]:
                return subprocess.CompletedProcess(cmd, 0, "\n".join(files), "")
            self.assertEqual(cmd[1:3], ["storage", "cp"])
            source, dest = cmd[-2:]
            copied.append(source)
            self.assertEqual(Path(dest).parent.name, source.removeprefix(url).split("/")[0])
            Path(dest).write_bytes(files[source])
            return subprocess.CompletedProcess(cmd, 0, "", "")

        for order in (("35", "36"), ("36", "35")):
            with self.subTest(order=order), tempfile.TemporaryDirectory() as root:
                apk = Path(root) / "test.apk"
                with zipfile.ZipFile(apk, "w") as z:
                    z.writestr("lib/arm64-v8a/libxgtest_gputest.so", b"")
                args = ["check", "--apk", str(apk), "--work", root, "--results", url]
                if gpu:
                    args.append("--gpu-defaults")
                for version in order:
                    args += ["--device", f"stallion,{version}"]
                copied = []
                with mock.patch.object(sys, "argv", args), mock.patch.object(asc, "launcher_of", return_value=(PKG, "")), \
                        mock.patch.object(lab, "gcloud", return_value="gcloud"), mock.patch.object(lab, "run", storage), \
                        mock.patch.object(subprocess, "run", side_effect=AssertionError("unexpected subprocess")), \
                        mock.patch.object(asc, "png_of", return_value=None), mock.patch.object(asc, "say") as say:
                    self.assertEqual(lab.main(), 1 if problems else 0)
                self.assertCountEqual(copied, files)
                report = json.loads((Path(root) / "report.json").read_text())
                self.assertEqual(set(report), {"stallion,35", "stallion,36"})
                for version in order:
                    record = report[f"stallion,{version}"]
                    self.assertEqual(record["version"], version)
                    self.assertEqual(record["problems"], problems.get(version, []))
                    if not gpu and version in logs:
                        self.assertEqual(record["lit"], [0.5 if version == "35" else 1.0] * len(lab.SHOTS))
                messages = [call.args[0] for call in say.call_args_list]
                for version in problems:
                    phone = f"stallion (API {version})"
                    self.assertTrue(any(msg.startswith(f"FAIL {phone}:") for msg in messages), messages)
                    self.assertIn(f"1 failed: {phone}", messages[-1])

    def test_first_start_by_api(self):
        lost = GOOD + "\n" + line(1748, "xenogears", lab.LOST)
        self.check_levels({"35": lost, "36": GOOD}, {"35": [lab.LOST]})

    def test_gpu_by_api(self):
        logs = {v: "\n".join(scenario(2, GpuTests.ON, {"gputest": outcome}))
                for v, outcome in (("35", "exit 0"), ("36", "exit 1"))}
        self.check_levels(logs, {"36": [f"scenario 2 (robust access {GpuTests.ON}): failed gputest (exit 1)"]}, gpu=True)

    def test_missing_api(self):
        self.check_levels({"36": GOOD}, {"35": ["no results"]})

    def test_both_levels_pass(self):
        self.check_levels({"35": GOOD, "36": GOOD}, {})


class Collection(unittest.TestCase):
    URL = "gs://bucket/run/"
    LINK = "Raw results [https://example.invalid/storage/browser/bucket/run/]\n"
    PREFIX = URL + "stallion-36-en-landscape/"
    LOG = PREFIX + "logcat"
    SHOT = PREFIX + "artifacts" + lab.PULL_DIR + "/" + lab.SHOTS[-1]

    def setUp(self):
        root = tempfile.TemporaryDirectory()
        self.addCleanup(root.cleanup)
        self.work = Path(root.name)
        self.apk = self.work / "test.apk"
        with zipfile.ZipFile(self.apk, "w") as z:
            z.writestr("lib/arm64-v8a/libxgtest_transitiontest.so", b"")
        self.results = ["--results", self.URL]
        self.devices = ["stallion,36"]
        self.files = {}
        self.add_files(self.PREFIX)

    def add_files(self, prefix, log=GOOD, shots=None):
        self.files[prefix + "logcat"] = log.encode()
        if shots is None:
            shots = [struct.pack("<4I", 1, 1, 1, 0) + b"\xff" * 4] * len(lab.SHOTS)
        for shot, raw in zip(lab.SHOTS, shots, strict=True):
            url = prefix + "artifacts" + lab.PULL_DIR + "/" + shot
            if raw is None:
                self.files.pop(url, None)
            else:
                self.files[url] = raw

    def check(self, status, target=None, result=None, mode=None, *, client=None, collect=True):
        self.copied = []

        def png(raw):
            return b"png:" + raw if asc.screen_pixels(raw) else None

        def storage(cmd, timeout):
            self.assertEqual(cmd[0], "gcloud")
            if cmd[1:3] == ["storage", "ls"]:
                self.assertEqual(cmd[3:], ["-r", self.URL])
                if target != self.URL:
                    return subprocess.CompletedProcess(cmd, 0, "\n".join(self.files), "")
            else:
                self.assertEqual(cmd[1:3], ["storage", "cp"])
                self.assertEqual(len(cmd), 5)
                source, dest = cmd[-2:]
                self.assertIn(source, self.files)
                self.assertNotIn(source, self.copied)
                self.assertEqual(Path(dest).parent, self.work / source.removeprefix(self.URL).split("/")[0])
                self.copied.append(source)
                if source != target:
                    Path(dest).write_bytes(self.files[source])
                    return subprocess.CompletedProcess(cmd, 0, "", "")
                if isinstance(result, subprocess.CompletedProcess) and result.returncode:
                    Path(dest).write_bytes(b"partial")
            if isinstance(result, Exception):
                raise result
            return result

        args = ["check", "--apk", str(self.apk), "--work", str(self.work), *self.results]
        for device in self.devices:
            args += ["--device", device]
        if mode:
            args.append(mode)
        if client is None:
            client = AssertionError("unexpected subprocess")
        with mock.patch.object(sys, "argv", args), \
                mock.patch.object(asc, "launcher_of", return_value=(PKG, "")) as launcher, \
                mock.patch.object(lab, "gcloud", return_value="gcloud") as gcloud, \
                mock.patch.object(lab, "run", side_effect=storage) as run, \
                mock.patch.object(subprocess, "run", side_effect=client) as self.client, \
                mock.patch.object(asc, "png_of", side_effect=png), mock.patch.object(asc, "say") as say:
            self.assertEqual(lab.main(), status)
        launcher.assert_called_once_with(self.apk)
        gcloud.assert_called_once_with()
        messages = "\n".join(call.args[0] for call in say.call_args_list)
        report = self.work / "report.json"
        if not collect:
            run.assert_not_called()
            self.assertFalse(report.exists())
            return None, messages
        run.assert_called()
        self.assertEqual(run.call_count, 1 + len(self.copied))  # One listing, then the copies.
        self.assertTrue(report.is_file(), "missing report.json")
        return json.loads(report.read_text()), messages

    def check_submission(self, result, output, status, *, collect=False):
        def client(cmd, stdout, stderr, timeout):
            self.assertEqual(cmd[1:5], ["firebase", "test", "android", "run"])
            if isinstance(result, OSError):
                raise result
            stdout.write(output)
            return subprocess.CompletedProcess(cmd, result)

        self.results = []
        report, messages = self.check(status, client=client, collect=collect)
        self.client.assert_called_once()
        self.assertEqual((self.work / "gcloud.txt").read_text(), output)
        return report, messages

    def check_default_robo_command(self):
        cmd = self.client.call_args.args[0]
        self.assertEqual(cmd[0], "gcloud")
        script = self.work / "robo.json"
        for flag, value in (("--app", str(self.apk)), ("--type", "robo"), ("--robo-script", str(script)),
                            ("--directories-to-pull", lab.PULL_DIR), ("--timeout", f"{lab.TIMEOUT}s")):
            self.assertEqual(cmd.count(flag), 1, flag)
            self.assertEqual(cmd[cmd.index(flag) + 1], value)
        self.assertEqual(json.loads(script.read_text()), lab.robo_script())
        self.assertNotIn("--scenario-numbers", cmd)
        self.assertCountEqual([cmd[i + 1] for i, arg in enumerate(cmd) if arg == "--device"],
                              [f"model={m},version={v},locale=en,orientation=landscape" for m, v in lab.DEFAULT_DEVICES])

    @staticmethod
    def picture(lit):
        # One row of eight RGBA pixels, the first few white and the rest black.
        return struct.pack("<4I", 8, 1, 1, 0) + b"\xff" * (4 * lit) + b"\0\0\0\xff" * (8 - lit)

    def test_default_robo_saves_screenshots_by_phone(self):
        self.devices = []
        self.files.clear()
        expected = {}
        for i, (model, version) in enumerate(lab.DEFAULT_DEVICES):
            gpu = f"GPU {i}"
            driver = f"0x{i + 1:08x}"
            log = "\n".join([
                START,
                line(1748, "xenogears", f"Android build test-{model}"),
                line(1748, "xenogears", f"vulkan: device 0: {gpu}, Vulkan 1.3"),
                line(1748, "xenogears", f"vulkan: driver {driver} for {gpu}"),
                line(1748, "xenogears", f"vulkan: using {gpu}"),
                line(1748, "xgport", lab.PICKER_CLOSED, at="08:00:10.000"),
                line(1748, "xenogears", lab.WINDOW, at="08:00:11.000"),
                line(1748, "xenogears", lab.SETUP_SHOWN, at="08:00:13.500"),
            ])
            counts = (2 * i + 1, 2 * i + 2)
            self.add_files(f"{self.URL}{model}-{version}-en-landscape/", log, [self.picture(n) for n in counts])
            expected[model] = {"version": version, "problems": [], "lit": [n / 8 for n in counts],
                               "first_picture": 3.5, "under_picker": None, "gpu": f"vulkan: using {gpu}",
                               "vulkan_version": "1.3", "driver_version": driver, "android_build": f"test-{model}"}
        wanted = self.files.copy()
        self.add_files(self.URL + "stallion-35-en-landscape/")
        self.add_files(self.URL + "b0qksx-36-en-landscape/")
        self.files = dict(reversed(self.files.items()))  # Decoys first, last shot before the first.

        report, messages = self.check_submission(0, self.LINK, 0, collect=True)
        self.check_default_robo_command()
        self.assertCountEqual(self.copied, wanted)
        for url, data in wanted.items():
            folder, *_, name = url.removeprefix(self.URL).split("/")
            saved = self.work / folder / name
            self.assertEqual(saved.read_bytes(), data)
            if name in lab.SHOTS:
                self.assertEqual(saved.with_suffix(".png").read_bytes(), b"png:" + data)
        self.assertEqual(report, expected)
        self.assertEqual(messages.splitlines()[-1], "every phone passed")

    def test_last_screenshot_decides(self):
        black, lit = self.picture(0), self.picture(8)
        short = lit[:-1]  # The header promises one more byte.
        dark = f"the screen is black {sum(lab.SHOT_WAITS)} s after Back on the picker (0.0% lit)"
        for case, shots, shares, problems in (
                ("missing first", (None, lit), [None, 1.0], []),
                ("short first", (short, lit), [None, 1.0], []),
                ("short last", (lit, short), [1.0, None], ["no screenshot"]),
                ("black first", (black, lit), [0.0, 1.0], []),
                ("black last", (lit, black), [1.0, 0.0], [dark])):
            with self.subTest(case=case):
                self.work = self.apk.parent / case  # Each run starts with no saved pictures.
                self.add_files(self.PREFIX, shots=shots)
                report, _ = self.check(1 if problems else 0)
                self.assertEqual(report["stallion"]["lit"], shares)
                self.assertEqual(report["stallion"]["problems"], problems)
                for shot, share in zip(lab.SHOTS, shares):
                    png = (self.work / Path(self.PREFIX).name / shot).with_suffix(".png")
                    self.assertEqual(png.exists(), share is not None)

    def test_slow_start_after_and_under_the_picker(self):
        # Both delays round to 20 seconds in the message.
        for at, seconds, slow in (("08:00:30.000", 20, False), ("08:00:30.250", 20.25, True)):
            shown = line(1748, "xenogears", lab.SETUP_SHOWN, at=at)
            after = [line(1748, "xgport", lab.PICKER_CLOSED, at="08:00:10.000"),
                     line(1748, "xenogears", lab.WINDOW, at="08:00:12.000"), shown]
            under = [line(1748, "xenogears", lab.WINDOW, at="08:00:10.000"), shown,
                     line(1748, "xgport", lab.PICKER_CLOSED, at="08:00:40.000")]
            for events, first, beneath, message in (
                    (after, seconds, None, "the setup screen 20 s after the picker closed"),
                    (under, None, seconds, "the setup screen drawn under the picker, 20 s after the window opened")):
                with self.subTest(first_picture=first, under_picker=beneath):
                    self.files[self.LOG] = "\n".join([START, *events]).encode()
                    report, messages = self.check(0)
                    self.assertEqual(report["stallion"]["first_picture"], first)
                    self.assertEqual(report["stallion"]["under_picker"], beneath)
                    self.assertEqual(report["stallion"]["problems"], [])
                    self.assertIn(message, messages)
                    self.assertEqual("(slow)" in messages, slow)

    def test_missing_middle_phone(self):
        self.devices = ["stallion,36", "b0q,36", "a23xq,34"]
        self.add_files(self.URL + "a23xq-34-en-landscape/")
        report, messages = self.check(1)
        self.assertEqual(set(report), {"stallion", "b0q", "a23xq"})
        self.assertEqual(report["b0q"], {"version": "36", "problems": ["no results"]})
        for model, version in (("stallion", "36"), ("a23xq", "34")):
            self.assertEqual(report[model]["version"], version)
            self.assertEqual(report[model]["problems"], [])
            self.assertEqual(report[model]["lit"], [1.0, 1.0])
            self.assertIn(f"pass {model} (API {version}):", messages)
        self.assertEqual(messages.splitlines()[-1], f"1 failed: b0q (API 36) (results {self.URL})")

    def test_rejected_matrix(self):
        self.files.clear()
        output = self.LINK + "x" * 500 + "\nERROR: invalid test matrix\n"
        for code in (1, 2, 18, 19, 20, 42, -9):
            with self.subTest(code=code):
                _, messages = self.check_submission(code, output, 2)
                self.assertIn(f"status {code}", messages)
                self.assertIn("ERROR: invalid test matrix", messages)
                self.assertNotIn("x" * 500, messages)
                self.assertIn(f"see {self.work / 'gcloud.txt'}", messages)
                self.assertIn(f"--results {self.URL}", messages)

    def test_cannot_start_client(self):
        _, messages = self.check_submission(PermissionError("permission denied"), "", 2)
        self.assertIn("cannot run", messages)
        self.assertIn("could not start gcloud", messages)
        self.assertIn("permission denied", messages)

    def test_quota_exceeded(self):
        _, messages = self.check_submission(1, self.LINK + "ERROR: TEST_QUOTA_EXCEEDED", 2)
        self.assertIn("daily Test Lab quota is spent", messages)
        self.assertNotIn("status 1", messages)

    def test_no_results_link(self):
        _, messages = self.check_submission(0, "missing link", 2)
        self.assertIn("gcloud gave no results (missing link)", messages)
        _, messages = self.check_submission(2, "bad arguments", 2)
        self.assertIn("status 2", messages)
        self.assertIn("bad arguments", messages)
        self.assertNotIn("--results", messages)

    def test_finished_matrix_judged_from_phone_log(self):
        lost = GOOD + "\n" + line(1748, "xenogears", lab.LOST)
        for code in (0, 10, 15):
            for log, problems in ((lost, [lab.LOST]), (GOOD, [])):
                with self.subTest(code=code, problems=problems):
                    self.files[self.LOG] = log.encode()
                    report, _ = self.check_submission(code, self.LINK, 1 if problems else 0, collect=True)
                    self.assertEqual(report["stallion"]["problems"], problems)

    def test_failed_listing(self):
        cases = [(subprocess.CompletedProcess([], 1, out, "x" * 500 + "listing denied"), "listing denied")
                 for out in ("", self.LOG, "\n".join(self.files))]
        cases += [(subprocess.TimeoutExpired("gcloud", 300, stderr=b"still retrying"), "timed out"),
                  (OSError("cannot start"), "cannot start")]
        for result, reason in cases:
            with self.subTest(result=result):
                report, messages = self.check(2, self.URL, result)
                error = report["stallion"]["collection_error"]
                self.assertEqual(report, {"stallion": {"version": "36", "collection_error": error}})
                self.assertIn(f"gcloud storage ls -r {self.URL}", error)
                self.assertIn(reason, error)
                if isinstance(result, subprocess.TimeoutExpired):
                    self.assertIn("still retrying", error)
                self.assertIn(error, messages)
                self.assertNotIn("x" * 500, messages)
                self.assertNotIn("no results", messages)
                self.assertNotIn("every phone passed", messages)

    def check_copy_error(self, target, result, reason, mode=None, key="stallion"):
        report, messages = self.check(2, target, result, mode)
        error = report[key]["collection_error"]
        self.assertEqual(report[key], {"version": "36", "collection_error": error})
        self.assertIn(f"gcloud storage cp {target}", error)
        self.assertIn(reason, error)
        self.assertIn(f"stallion (API 36): {error}", messages)
        for text in ("FAIL stallion (API 36)", "folder picker", "no screenshot", "never started", "every phone passed"):
            self.assertNotIn(text, messages)
        return report, messages

    def test_failed_copies(self):
        for target in (self.LOG, self.SHOT):
            with self.subTest(target=target, failure="partial"):
                self.check_copy_error(target, subprocess.CompletedProcess([], 1, "", "copy denied"), "copy denied")
            with self.subTest(target=target, failure="start"):
                self.check_copy_error(target, OSError("cannot start"), "cannot start")
            with self.subTest(target=target, failure="stale"):
                self.check(0)  # Leave a valid file in --work before a copy that writes nothing.
                self.check_copy_error(target, subprocess.CompletedProcess([], 0, "", ""), "no file")

    def test_timeout_on_second_phone(self):
        self.devices = ["stallion,35", "stallion,36", "b0q,36"]
        self.add_files(self.URL + "stallion-35-en-landscape/")
        self.add_files(self.URL + "b0q-36-en-landscape/")
        passed, _ = self.check(0)
        timeout = subprocess.TimeoutExpired("gcloud", 300)
        report, messages = self.check_copy_error(self.SHOT, timeout, "timed out", key="stallion,36")
        self.assertEqual(set(report), {"stallion,35", "stallion,36", "b0q"})
        self.assertIn("pass stallion (API 35):", messages)
        self.assertIn("pass b0q (API 36):", messages)
        for key in ("stallion,35", "b0q"):
            self.assertEqual(report[key], passed[key])

    def test_phone_failure_and_copy_failure(self):
        self.results = []  # Collect immediately after submission.
        self.devices.insert(0, "b0q,36")
        self.add_files(self.URL + "b0q-36-en-landscape/", GOOD + "\n" + line(1748, "xenogears", lab.LOST))
        with mock.patch.object(lab, "submit", return_value=self.URL) as submit:
            report, messages = self.check_copy_error(self.LOG, subprocess.CompletedProcess([], 1, "", "denied"), "denied")
            submit.assert_called_once()
        self.assertEqual(report["b0q"]["problems"], [lab.LOST])
        self.assertIn(f"FAIL b0q (API 36): {lab.LOST}", messages)
        self.assertIn("1 failed: b0q (API 36)", messages.splitlines()[-1])
        self.assertIn("collection incomplete for stallion (API 36)", messages.splitlines()[-1])

    def test_missing_results(self):
        shot = self.files.pop(self.SHOT)
        report, messages = self.check(1)
        self.assertEqual(report["stallion"]["problems"], ["no screenshot"])
        self.assertIn("FAIL stallion (API 36): no screenshot", messages)
        self.files[self.SHOT] = shot
        del self.files[self.LOG]
        report, messages = self.check(1)
        self.assertIn("folder picker", report["stallion"]["problems"][0])
        self.assertNotIn("no screenshot", report["stallion"]["problems"])
        self.assertIn("FAIL stallion (API 36): the app never saw the folder picker", messages)
        self.files.clear()
        report, messages = self.check(1)
        self.assertEqual(report, {"stallion": {"version": "36", "problems": ["no results"]}})
        self.assertIn(f"FAIL stallion (API 36): no results in {self.URL}", messages)

    def test_gpu_copy_failure(self):
        for flag in ("--gpu-tests", "--gpu-defaults", "--transition-tests"):
            with self.subTest(flag=flag):
                self.check_copy_error(self.LOG, subprocess.CompletedProcess([], 1, "", "denied"), "denied", flag)


if __name__ == "__main__":
    unittest.main()
