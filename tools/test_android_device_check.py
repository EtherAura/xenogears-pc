#!/usr/bin/env python3
"""android_device_check.py without a phone: the verdict and scene results on made-up frames and
logcat lines, and the env extra's escaping.

    python tools/test_android_device_check.py

The frame cases are the ones seen on a real phone (xg-1r9s4): frames whose right part is black
between normal ones, against a fade (every band darkens over many frames) and a scene with black
bands of its own.
"""
import io
import json
import shlex
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import android_device_check as d  # noqa: E402

NORMAL = [40.0, 42.0, 38.0, 45.0, 44.0, 39.0, 41.0, 43.0]
HALF = NORMAL[:4] + [0.5] * 4
BLACK = [0.4] * 8
NO_RECORDING = "no recording (screen.mp4 is missing or empty)"
NO_FRAMES = "the recording decoded to zero frames"
NO_LATE_COUNT = "missing late-vblank count"
NO_START = "no 'entering kernelMain' marker from the tested process within 120 s"
MISSING_LAYER = "vulkan: XG_VK_VALIDATION set but the validation layer is not installed"
NO_LAYER = "the Vulkan validation layer is not installed"


def threadtime(pid, tag, text, level="I"):
    return f"12-07 13:45:05.724 {pid} {pid + 30} {level} {tag}: {text}"


def late_line(pid):
    return threadtime(pid, "xenogears", "cpu: vblanks delivered late: 0 by more than 1 ms, 0 by more than a frame")


class Frames(unittest.TestCase):
    def test_band_means(self):
        width, height = 8, 2
        frame = bytes([10, 10, 20, 20, 30, 30, 40, 40] * height)
        self.assertEqual(d.band_means(frame + frame, width, height, bands=4), [[10, 20, 30, 40]] * 2)

    def test_steady_picture_passes(self):
        r = d.broken_frames([NORMAL] * 200)
        self.assertEqual((r["frames"], r["partial"], r["flicker"]), (200, [], []))

    def test_half_black_frames_are_partial(self):
        frames = [NORMAL] * 50 + [HALF] + [NORMAL] * 20 + [HALF, HALF] + [NORMAL] * 50
        r = d.broken_frames(frames)
        self.assertEqual(r["partial"], [50, 71, 72])
        self.assertIn("3 of 123 recorded frames partly black", d.verdict(self.clean_log(), r, 10))

    def test_one_partial_frame_is_tolerated(self):
        r = d.broken_frames([NORMAL] * 60 + [HALF] + [NORMAL] * 60)
        self.assertEqual(d.verdict(self.clean_log(), r, 10), [])

    def test_isolated_black_frames_flicker(self):
        frames = [NORMAL] * 30 + ([BLACK] + [NORMAL] * 5) * 4 + [NORMAL] * 30
        r = d.broken_frames(frames)
        self.assertEqual(len(r["flicker"]), 4)
        self.assertTrue(any("flicker to black" in why for why in d.verdict(self.clean_log(), r, 10)))

    def test_a_fade_is_not_flicker(self):
        fade = [[v * k / 10 for v in NORMAL] for k in range(10, -1, -1)]
        frames = [NORMAL] * 60 + fade + [BLACK] * 40 + list(reversed(fade)) + [NORMAL] * 60
        r = d.broken_frames(frames)
        self.assertEqual((r["partial"], r["flicker"]), ([], []))

    def test_bands_black_in_the_scene_itself_are_ignored(self):
        scene = [0.3, 0.2] + NORMAL[2:]  # the picture's left edge is black anyway
        broken = [0.3, 0.2] + NORMAL[2:5] + [0.4] * 3
        r = d.broken_frames([scene] * 40 + [broken, broken] + [scene] * 40)
        self.assertEqual(r["partial"], [40, 41])

    def test_no_picture_at_all(self):
        r = d.broken_frames([BLACK] * 100)
        self.assertTrue(r["unusable"])
        self.assertIn("the recording shows no picture", d.verdict(self.clean_log(), r, 10))


    def test_a_camera_pan_and_a_cut_are_not_dropouts(self):
        pan = [[v * (1 - 0.9 * k / 30 * (b >= 4)) for b, v in enumerate(NORMAL)] for k in range(31)]
        cut = [NORMAL] * 40 + [HALF] * 40  # the scene changes to one dark on the right, and stays
        for frames in ([NORMAL] * 20 + pan + [pan[-1]] * 20, cut):
            r = d.broken_frames(frames)
            self.assertEqual((r["partial"], r["flicker"]), ([], []))

    def test_a_mostly_black_recording_fails(self):
        r = d.broken_frames([BLACK] * 80 + [NORMAL] * 20)
        self.assertEqual(r["lit"], 20)
        self.assertIn("the recording shows a picture in 20 of 100 frames only", d.verdict(self.clean_log(), r, 10))

    def test_a_validated_run_is_judged_on_errors_alone(self):
        r = d.broken_frames([NORMAL] * 30 + [HALF, NORMAL] * 5 + [NORMAL] * 30)
        log = dict(self.clean_log(), late_frame=500)
        self.assertEqual(d.verdict(log, r, 10, validated=True), [])
        self.assertEqual(len(d.verdict(log, r, 10)), 2)

    def test_missing_measurements(self):
        log = self.clean_log()
        for evidence, frames, reason in (
                (log, None, NO_RECORDING),
                (log, d.broken_frames([]), NO_FRAMES),
                (dict(log, late_frame=None), d.broken_frames([NORMAL] * 120), NO_LATE_COUNT)):
            with self.subTest(reason=reason):
                self.assertEqual(d.verdict(evidence, frames, 10, validated=True), [])
                self.assertEqual(d.verdict(evidence, frames, 10), [reason])

    def test_late_rate_at_the_limit(self):
        frames = d.broken_frames([NORMAL] * 120)
        log = dict(self.clean_log(), summary=1199, late_frame=11)
        self.assertEqual(d.verdict(log, frames, 10), [])
        self.assertEqual(d.verdict(dict(log, late_frame=12), frames, 10), ["12 of 1199 vblanks over a frame late"])

    @staticmethod
    def clean_log():
        return {"fatal": [], "summary": 1200, "validation_errors": [], "missing_layer": False, "late_frame": 0}


class Log(unittest.TestCase):
    PID = 2233

    def setUp(self):
        self.frames = d.broken_frames([NORMAL] * 120)

    def lines(self, *extra):
        return [threadtime(self.PID, "xenogears", "vulkan: using PowerVR D-Series DXT-48-1536 MC1"),
                threadtime(999, "xenogears", "cpu: 77 vblanks, mean/worst ms per vblank: wall 1/2"),  # another process
                *extra]

    def test_a_clean_run(self):
        log = d.read_log(self.lines(
            threadtime(self.PID, "xenogears", "cpu: 2099 vblanks, mean/worst ms per vblank: wall 16.703/42.474"),
            threadtime(self.PID, "xenogears", "cpu: vblanks delivered late: 171 by more than 1 ms, 3 by more than a "
                                              "frame (worst 51.868 ms); 0 dry audio pushes"),
            threadtime(self.PID, "VALIDATION", "Validation Performance Warning: [ BestPractices-Arm-x ] | MessageID = 1"),
        ), self.PID)
        self.assertEqual((log["summary"], log["late_frame"], log["late_ms"]), (2099, 3, 171))
        self.assertEqual((log["validation_errors"], log["validation_warnings"]), ([], 1))
        self.assertEqual(d.verdict(log, self.frames, 10), [])
        self.assertEqual(d.verdict(log, self.frames, 10, validated=True), [])

    def test_missing_layer_only_fails_validation_for_the_tested_process(self):
        for pid, expected in ((self.PID, [NO_LAYER]), (999, [])):
            with self.subTest(pid=pid):
                log = d.read_log(self.lines(
                    threadtime(pid, "xenogears", MISSING_LAYER),
                    threadtime(self.PID, "xenogears", "cpu: 1200 vblanks, mean/worst ms per vblank: wall 16.7/20"),
                    late_line(self.PID),
                ), self.PID)
                self.assertEqual(d.verdict(log, self.frames, 10, validated=True), expected)
                self.assertEqual(d.verdict(log, self.frames, 10), [])

    def test_validation_errors_and_hazards_fail(self):
        log = d.read_log(self.lines(
            threadtime(self.PID, "VALIDATION", "Validation Error: [ VUID-vkCmdDraw-None-08600 ] | MessageID = 2"),
            threadtime(self.PID, "VALIDATION", "Validation Error: [ VUID-vkCmdDraw-None-08600 ] | MessageID = 2"),
            threadtime(self.PID, "VALIDATION", "Validation Error: [ SYNC-HAZARD-READ-AFTER-WRITE ] | MessageID = 3"),
            threadtime(self.PID, "xenogears", "cpu: 1200 vblanks, mean/worst ms per vblank: wall 16.7/20"),
            late_line(self.PID),
        ), self.PID)
        self.assertEqual(len(log["validation_errors"]), 2)
        why = d.verdict(log, self.frames, 10)
        self.assertEqual(len(why), 1)
        self.assertIn("2 validation error(s)", why[0])

    def test_a_crash_and_a_missing_summary(self):
        crash = [threadtime(4001, "DEBUG", f"pid: {self.PID}, tid: 2300, name: Thread-2  >>> io.example <<<", "F")]
        log = d.read_log(self.lines(*crash, late_line(self.PID)), self.PID)
        why = d.verdict(log, self.frames, 10)
        self.assertTrue(why[0].startswith("crashed:"))
        self.assertEqual(d.verdict(d.read_log(self.lines(late_line(self.PID)), self.PID), self.frames, 10),
                         ["ended without its timing summary (killed, hung or crashed)"])

    def test_no_late_count_after_a_crash_or_missing_summary(self):
        log = d.read_log(self.lines(), self.PID)
        crash = dict(log, summary=1199, fatal=["fatal signal"])
        for validated in (False, True):
            self.assertEqual(d.verdict(log, self.frames, 10, validated),
                             ["ended without its timing summary (killed, hung or crashed)"])
            self.assertEqual(d.verdict(crash, self.frames, 10, validated), ["crashed: fatal signal"])

    def test_late_frames_over_the_limit(self):
        log = d.read_log(self.lines(
            threadtime(self.PID, "xenogears", "cpu: 2099 vblanks, mean/worst ms per vblank: wall 16.7/52"),
            threadtime(self.PID, "xenogears", "cpu: vblanks delivered late: 421 by more than 1 ms, 36 by more than "
                                              "a frame (worst 35.811 ms); 0 dry audio pushes"),
        ), self.PID)
        self.assertEqual(d.verdict(log, self.frames, 10), ["36 of 2099 vblanks over a frame late"])
        self.assertEqual(d.verdict(log, self.frames, 20), [])

    def test_env_argument_escapes_for_the_remote_shell(self):
        self.assertEqual(d.env_argument({"XG_FIELD": "13", "XG_UPSCALE": "4"}), "XG_FIELD=13\\;XG_UPSCALE=4")


class RunScene(unittest.TestCase):
    PID = 2233

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(dir=".")
        self.addCleanup(tmp.cleanup)
        self.out = Path(tmp.name)
        self.now = 0
        self.exit_at = 22
        self.events = []
        self.recordings = []
        self.logcat = mock.Mock()
        self.phone = mock.Mock(adb_path="adb", serial="test")
        self.phone.wait_unlocked.return_value = True
        self.phone.pid.side_effect = lambda package: self.PID if self.now < self.exit_at else 0
        self.phone.shell.side_effect = self.shell

    def marker(self, at, pid=PID):
        self.events.append((at, threadtime(pid, "xenogears", "entering kernelMain")))

    def sleep(self, seconds):
        self.now += seconds
        while self.events and self.events[0][0] <= self.now:
            _, line = self.events.pop(0)
            print(line, file=self.logcat.stdout, flush=True)

    def shell(self, command, **kwargs):
        if command.startswith("screenrecord "):
            args = command.split()
            limit = int(args[args.index("--time-limit") + 1])
            self.recordings.append((self.now, limit))
            self.sleep(limit)

    def run_f13(self, recording=b"video", frame_count=120, has_late_count=True, validated=False):
        summary = threadtime(self.PID, "xenogears", "cpu: 1199 vblanks, mean/worst ms per vblank: wall 16.7/20")
        self.events.append((self.exit_at, summary))
        if has_late_count:
            self.events.append((self.exit_at, late_line(self.PID)))
        self.events.sort()

        def adb(command, source, target):
            if command == "pull" and recording is not None:
                Path(target).write_bytes(recording)

        self.phone.adb.side_effect = adb

        def logcat(args, stdout, stderr):
            self.logcat.stdout = stdout
            return self.logcat

        with (mock.patch.object(d.subprocess, "Popen", logcat),
              mock.patch.object(d, "time") as clock,
              mock.patch.object(d, "recording_frames", return_value=[NORMAL] * frame_count) as decode):
            clock.time.side_effect = lambda: self.now
            clock.sleep.side_effect = self.sleep
            try:
                result = d.run_scene(self.phone, "io.example", "f13", 1, self.out, validated, 0, 10)
            finally:
                self.logcat.terminate.assert_called_once_with()
                self.logcat.wait.assert_called_once_with(timeout=10)
            written = json.loads((self.out / result["run"] / "result.json").read_text())
            self.assertEqual(written, result)
            if not recording or not self.recordings:
                decode.assert_not_called()
                self.assertIsNone(result["frames"])
            return result

    def check_scene(self, recording, expected, frame_count=120, has_late_count=True, validated=False):
        self.marker(2)
        result = self.run_f13(recording, frame_count, has_late_count, validated)
        self.assertEqual(result["vblanks"], 1199)
        self.assertEqual(result["late_frame"], 0 if has_late_count else None)
        if recording:
            self.assertEqual(result["frames"]["frames"], frame_count)
            self.assertEqual(result["frames"].get("lit", 0), frame_count)
        self.assertEqual(result["failed"], expected)

    def test_late_marker_and_summary_cannot_rescue_a_run(self):
        # Reusing --out must not count an earlier recording, even if it decodes to lit frames.
        run = self.out / "f13-1x"
        run.mkdir()
        (run / "screen.mp4").write_bytes(b"previous recording")
        self.marker(140)
        self.exit_at = 160
        result = self.run_f13()
        self.assertEqual((result["vblanks"], result["late_frame"]), (1199, 0))
        self.assertEqual(result["failed"], [NO_START])
        self.assertEqual(self.recordings, [])

    def test_target_on_last_poll_before_deadline(self):
        # The PID is read at 2 s. The 1 s poll sees this marker at 121 s.
        self.marker(120.5)
        self.exit_at = 141
        result = self.run_f13()
        self.assertEqual(result["failed"], [])
        self.assertEqual(self.recordings, [(130, 8)])

    def test_foreign_marker_before_target(self):
        self.marker(2, 999)
        self.marker(20)
        self.exit_at = 40
        result = self.run_f13()
        self.assertEqual(result["failed"], [])
        self.assertEqual(self.recordings, [(29, 8)])

    def test_only_foreign_marker(self):
        self.marker(2, 999)
        result = self.run_f13()
        self.assertIn(NO_START, result["failed"])
        self.assertEqual(self.recordings, [])

    def test_pid_zero_cannot_start_recording(self):
        self.exit_at = 1
        self.marker(1, 0)
        result = self.run_f13()
        self.assertEqual(result["pid"], 0)
        self.assertIn(NO_START, result["failed"])
        self.assertEqual(self.recordings, [])

    def test_missing_marker_does_not_hide_crash(self):
        self.events.append((5, threadtime(self.PID, "libc", "Fatal signal", "F")))
        result = self.run_f13()
        self.assertIn(NO_START, result["failed"])
        self.assertTrue(any(why.startswith("crashed:") for why in result["failed"]))

    def test_validated_without_marker(self):
        result = self.run_f13(has_late_count=False, validated=True)
        self.assertEqual(result["failed"], [])
        self.assertEqual(self.recordings, [])

    def test_validated_without_layer(self):
        self.events.append((1, threadtime(self.PID, "xenogears", MISSING_LAYER)))
        self.check_scene(None, [NO_LAYER], has_late_count=False, validated=True)

    def test_logcat_cleanup_on_exception(self):
        self.phone.pid.side_effect = RuntimeError("pid failed")
        with self.assertRaisesRegex(RuntimeError, "pid failed"):
            self.run_f13()

    def test_missing_file(self):
        self.check_scene(None, [NO_RECORDING])

    def test_empty_file(self):
        self.check_scene(b"", [NO_RECORDING])

    def test_empty_decode(self):
        self.check_scene(b"video", [NO_FRAMES], frame_count=0)

    def test_log_cut_after_summary(self):
        self.check_scene(b"video", [NO_LATE_COUNT], has_late_count=False)

    def test_complete_run(self):
        self.check_scene(b"video", [])
        self.assertEqual(self.recordings, [(11, 8)])

    def test_validated_without_recording_or_late_count(self):
        self.check_scene(None, [], has_late_count=False, validated=True)


class FakePhone(d.Phone):
    """Keep the real shell and prop methods so the caller has to check adb's exit status."""
    PREFIX = "debug.vulkan.khronos_validation."
    SYNC = PREFIX + "validate_sync"

    def __init__(self, failure=None):
        self.failure = failure
        self.settings = {"enable_gpu_debug_layers": "0", "gpu_debug_app": "io.other"}
        self.props = {self.PREFIX + key: "" for key in d.LAYER_PROPS}
        self.props[self.SYNC] = "false"
        self.stop = mock.Mock(wraps=self.stop)
        self.uninstalled = []
        self.calls = []
        self.writes = []
        self.faults = {}

    def adb(self, *args, check=True, **kwargs):
        result = subprocess.CompletedProcess(args, 0, stdout="")

        def attempt(step):
            self.calls.append(step)
            fault = self.faults.get(step)
            if fault == "timeout":
                raise subprocess.TimeoutExpired(args, 120)
            if fault == "error":
                raise OSError("adb failed")
            if fault in ("exit", "exit with output"):
                result.returncode = 1
                return fault == "exit with output"
            return True

        def write(key):
            self.writes.append(key)
            return attempt(f"restore {key}" if "stop" in self.calls else f"set {key}")

        if args[0] == "uninstall":
            self.uninstalled.append(args[1])
            attempt("uninstall")
        elif args[0] == "shell":
            match shlex.split(args[1]):
                case ["am", "force-stop", package]:
                    attempt("stop")
                case ["settings", "get", "global", key]:
                    if attempt(f"read {key}"):
                        result.stdout = self.settings.get(key, "null") + "\n"
                case ["settings", "put", "global", key, value]:
                    if write(key):
                        self.settings[key] = value
                case ["settings", "delete", "global", key]:
                    if write(key):
                        self.settings.pop(key, None)
                case ["setprop", key, value]:
                    if write(key.removeprefix(self.PREFIX)):
                        if key == self.SYNC and value == "true" and self.failure == "setprop":
                            result.returncode = 1
                        elif key == self.SYNC and value == "true" and self.failure == "ignored":
                            pass
                        else:
                            self.props[key] = value
                case ["getprop", key]:
                    if attempt(f"read {key.removeprefix(self.PREFIX)}"):
                        result.stdout = self.props.get(key, "") + "\n"
                        if key == self.SYNC and result.stdout == "true\n" and self.failure == "getprop":
                            result.returncode = 1  # Even plausible stdout cannot prove the setting.
        if check:
            result.check_returncode()
        return result


class ScenePhone(FakePhone):
    """Run the real scene loop, with a fault confined to one pad's run."""
    adb_path = "adb"
    serial = "test"
    PID = 2233

    def __init__(self, fault, target, crash):
        super().__init__()
        self.fault, self.target, self.crash = fault, target, crash
        self.run = None
        self.now = self.exit_at = 0
        self.logs = {}
        self.starts = []
        self.pulls = []
        self.decodes = []
        self.leftovers = []

    def sleep(self, seconds):
        self.now += seconds

    def logcat(self, args, stdout, stderr):
        if self.run == self.target and self.fault == "logcat":
            raise OSError("logcat failed")
        if self.logs:
            previous = self.logs[next(reversed(self.logs))]
            previous.terminate.assert_called_once_with()
            previous.wait.assert_called_once_with(timeout=10)
        self.logs[self.run] = mock.Mock(stdout=stdout)
        return self.logs[self.run]

    def write_log(self):
        log = self.logs[self.run].stdout
        print(threadtime(self.PID, "xenogears", "entering kernelMain"), file=log)
        if self.crash and self.run == self.target:
            print(threadtime(self.PID, "libc", "Fatal signal", "F"), file=log)
            print(threadtime(self.PID, "VALIDATION", "Validation Error: bad draw"), file=log)
        else:
            print(threadtime(self.PID, "xenogears", "cpu: 1199 vblanks, mean/worst ms per vblank"), file=log)
            print(late_line(self.PID), file=log)
        log.flush()

    def decode(self, video):
        self.decodes.append(self.run)
        if self.run == self.target and self.fault == "decode":
            raise subprocess.CalledProcessError(1, "ffmpeg")
        return [NORMAL] * 120

    def adb(self, *args, check=True, **kwargs):
        result = super().adb(*args, check=check, **kwargs)
        if args[0] == "push" and Path(args[1]).name == "pad.txt":
            folder = Path(args[1]).parent
            self.run = folder.name
            self.leftovers.extend(p for p in (folder / "screen.mp4", folder / "result.json") if p.exists())
            self.remote = b"old recording"
        fault = self.fault if self.run == self.target else None
        if args[0] == "pull":
            self.pulls.append(self.run)
            if fault == "pull":
                result.returncode = 1
            elif self.remote:
                Path(args[2]).write_bytes(self.remote)
        elif args[0] == "shell":
            command = args[1]
            if " cp /data/local/tmp/xg-check-pad.txt " in command and fault == "copy":
                result.returncode = 1
            elif command == "dumpsys power":
                if fault == "lock":
                    raise subprocess.TimeoutExpired(args, kwargs["timeout"])
                result.stdout = "mWakefulness=Awake"
            elif command.startswith("am force-stop "):
                if fault == "stop":
                    result.returncode = 1
                self.exit_at = self.now
            elif command.startswith("am start "):
                if self.now < self.exit_at:
                    raise AssertionError("previous app still running")
                self.starts.append(self.run)
                self.exit_at = self.now + 20
                if fault == "start":
                    result.returncode = 1
                else:
                    self.write_log()
            elif command.startswith("pidof ") and self.now < self.exit_at:
                if fault == "pid":
                    raise OSError("pidof failed")
                result.stdout = str(self.PID)
            elif command == "rm -f /data/local/tmp/xg-check.mp4":
                if fault == "remove":
                    result.returncode = 1
                else:
                    self.remote = None
            elif command.startswith("screenrecord "):
                if fault == "timeout":
                    raise subprocess.TimeoutExpired(args, kwargs["timeout"])
                if fault == "record":
                    # Even after a successful rm, a failed recorder can leave a pullable file.
                    self.remote = b"stale but decodable"
                    result.returncode = 1
                elif fault != "missing":
                    self.remote = b"new recording"
        if check:
            result.check_returncode()
        return result


class SceneSequence(unittest.TestCase):
    def sequence(self, fault=None, *, crash=False, validated=False, reuse=False):
        tmp = tempfile.TemporaryDirectory(dir=".")
        self.addCleanup(tmp.cleanup)
        out = Path(tmp.name)
        stub = out / "stub"
        stub.touch()
        facts = {"package": "io.example", "debuggable": True, "engines": ["original"]}
        target = "f13-4x-validated" if validated else "f13-2x"
        if reuse:
            (out / target).mkdir()
            (out / target / "screen.mp4").write_bytes(b"previous recording")
            (out / target / "result.json").write_text('{"failed": []}')
        phone = ScenePhone(fault, target, crash)
        argv = ["--serial", phone.serial, "--apk", str(stub), "--disc", str(stub), "--out", str(out),
                "--scene", "f13", "--upscale", "1,2,4"]
        argv.extend(["--layer", str(stub)] if validated else ["--no-validation"])
        with (mock.patch.object(d, "ROOT", out),
              mock.patch.object(d, "apk_facts", return_value=facts),
              mock.patch.object(d, "Phone", return_value=phone),
              mock.patch.object(d.subprocess, "Popen", phone.logcat),
              mock.patch.object(d, "time") as clock,
              mock.patch.object(d, "recording_frames", phone.decode),
              mock.patch("sys.stdout", new_callable=io.StringIO)):
            clock.time.side_effect = lambda: phone.now
            clock.sleep.side_effect = phone.sleep
            status = d.main(argv)

        rows = json.loads((out / "report.json").read_text())
        names = ["f13-1x", "f13-2x", "f13-4x"]
        if validated:
            names.append(target)
        self.assertEqual([r["run"] for r in rows], names)
        early = fault in ("copy", "lock", "stop", "logcat")
        launched = [name for name in names if name != target or not early]
        self.assertEqual(phone.starts, launched)
        self.assertEqual(list(phone.logs), launched)
        for row in rows:
            name = row["run"]
            if name in launched:
                phone.logs[name].terminate.assert_called_once_with()
                phone.logs[name].wait.assert_called_once_with(timeout=10)
            written = json.loads((out / name / "result.json").read_text())
            self.assertEqual(dict(written, device=row["device"]), row)
            self.assertEqual(row.keys(), rows[0].keys())
            if name != target or not fault:
                self.assertEqual(row["failed"], [])
                self.assertEqual(row["frames"]["frames"], 120)
        self.assertEqual(phone.stop.call_count, len(names) + 1 - (fault in ("copy", "lock")))
        self.assertEqual(phone.uninstalled, ["io.example"])
        self.assertEqual(status, 1 if fault else 0)
        self.assertEqual(phone.leftovers, [])
        if early or fault in ("start", "pid", "remove", "timeout", "record"):
            self.assertNotIn(target, phone.pulls)
        if fault and fault != "decode":
            self.assertNotIn(target, phone.decodes)
        return rows[names.index(target)]

    def test_clean_sequence(self):
        self.sequence()

    def test_failed_middle_command(self):
        for fault, reason in (("copy", "could not copy the pad script"),
                              ("lock", "timed out trying to check the lock"),
                              ("stop", "could not stop the app"),
                              ("logcat", "could not start logcat"),
                              ("start", "could not start the app"),
                              ("pid", "could not read the app's PID"),
                              ("timeout", "timed out trying to record the screen"),
                              ("record", "could not record the screen"),
                              ("remove", "could not remove the previous recording"),
                              ("pull", "could not pull the recording"),
                              ("decode", "could not decode the recording")):
            with self.subTest(fault=fault):
                row = self.sequence(fault)
                self.assertEqual(row["failed"], [reason])
                self.assertIsNone(row["frames"])

    def test_crash_and_validation_error_survive_failed_pull(self):
        row = self.sequence("pull", crash=True)
        self.assertIn("could not pull the recording", row["failed"])
        self.assertTrue(any(why.startswith("crashed:") for why in row["failed"]))
        self.assertTrue(any("validation error" in why for why in row["failed"]))
        self.assertEqual(len(row["failed"]), 3)

    def test_reused_output_cannot_supply_a_missing_recording(self):
        self.assertEqual(self.sequence("missing", reuse=True)["failed"], [NO_RECORDING])

    def test_failed_validated_command(self):
        for fault, step in (("start", "start the app"), ("record", "record the screen")):
            with self.subTest(fault=fault):
                row = self.sequence(fault, validated=True)
                self.assertTrue(row["validated"])
                self.assertEqual(row["failed"], [f"could not {step}"])


class Main(unittest.TestCase):
    keys = [*d.GPU_SETTINGS, *d.LAYER_PROPS]

    def run_phones(self, *phones, options=(), scene_error=None):
        tmp = tempfile.TemporaryDirectory(dir=".")
        self.addCleanup(tmp.cleanup)
        out = Path(tmp.name)
        stub = out / "stub"
        stub.touch()
        facts = {"package": "io.example", "debuggable": True, "engines": ["original"]}
        before = [(p.settings.copy(), p.props.copy()) for p in phones]
        serials = [arg for i in range(len(phones)) for arg in ("--serial", f"test{i}")]
        launches = []

        def run_scene(phone, package, scene, upscale, out, validation, *args):
            launches.append(validation)
            phone.calls.append("validated" if validation else "scene")
            if validation and scene_error:
                raise scene_error
            return {"run": scene, "validated": validation, "failed": []}

        with (mock.patch.object(d, "ROOT", out),
              mock.patch.object(d, "apk_facts", return_value=facts),
              mock.patch.object(d, "Phone", side_effect=phones),
              mock.patch.object(d, "run_scene", run_scene),
              mock.patch("sys.stdout", new_callable=io.StringIO) as output):
            argv = [*serials, "--apk", str(stub), "--disc", str(stub), "--layer", str(stub),
                    "--out", str(out), "--scene", "f13", "--upscale", "1", *options]
            if scene_error:
                with self.assertRaises(type(scene_error)) as raised:
                    d.main(argv)
                self.assertIs(raised.exception, scene_error)
                status = None
            else:
                status = d.main(argv)
        for phone, (settings, props) in zip(phones, before):
            phone.stop.assert_called_once_with("io.example")
            # Only a failed restore should leave its value from validation in place.
            if "restore enable_gpu_debug_layers" in phone.faults:
                settings["enable_gpu_debug_layers"] = "1"
            if "restore validate_sync" in phone.faults:
                props[phone.SYNC] = "true"
            self.assertEqual(phone.settings, settings)
            self.assertEqual(phone.props, props)
            self.assertEqual(phone.uninstalled, [] if "--keep" in options else ["io.example"])
        rows = json.loads((out / "report.json").read_text())
        self.assertFalse(rows[0]["validated"])
        self.assertEqual(rows[0]["failed"], [])
        return status, output.getvalue(), launches, rows

    def run_check(self, failure=None):
        status, output, launches, rows = self.run_phones(FakePhone(failure))
        self.assertEqual(len(rows), 2)
        return status, output, launches, rows[1]

    def test_sync_validation_enabled(self):
        status, output, launches, row = self.run_check()
        self.assertEqual(status, 0)
        self.assertIn("android_device_check: ok", output)
        self.assertEqual(launches, [False, True])
        self.assertTrue(row["validated"])
        self.assertEqual(row["failed"], [])

    def test_sync_validation_not_confirmed(self):
        for failure, reason in (("setprop", "could not set"), ("ignored", "false"), ("getprop", "could not read")):
            with self.subTest(failure=failure):
                status, output, launches, row = self.run_check(failure)
                self.assertNotEqual(status, 0)
                self.assertIn("android_device_check: FAIL", output)
                self.assertEqual(launches, [False])
                self.assertIn("validate_sync", row["failed"][0])
                self.assertIn(reason, row["failed"][0])

    def test_no_validation_leaves_layer_alone(self):
        for fault in (None, "exit", "timeout"):
            with self.subTest(fault=fault):
                phone = FakePhone()
                phone.faults = {f"read {key}": fault for key in self.keys}
                status, output, launches, rows = self.run_phones(phone, options=["--no-validation"])
                self.assertEqual(phone.writes, [])
                self.assertEqual(launches, [False])
                self.assertEqual(len(rows), 1)
                self.assertEqual(status, 0)
                self.assertIn("android_device_check: ok", output)

    def test_failed_snapshot_changes_nothing(self):
        for key in self.keys:
            for fault in ("exit", "exit with output", "timeout"):
                with self.subTest(key=key, fault=fault):
                    phone = FakePhone()
                    phone.faults[f"read {key}"] = fault
                    status, output, launches, rows = self.run_phones(phone)
                    self.assertEqual(phone.writes, [])
                    self.assertEqual(launches, [False])
                    self.assertNotEqual(status, 0)
                    self.assertIn(key, output)
                    self.assertEqual([r["run"] for r in rows], ["f13", "validation-setup"])
                    self.assertIn(key, rows[1]["failed"][0])

    def test_restore_present_and_absent_values(self):
        for app in ("", "  other app's name  "):
            with self.subTest(app=app):
                phone = FakePhone()
                phone.settings["gpu_debug_app"] = app
                phone.props[phone.PREFIX + "report_flags"] = " warn, info "
                status, _, launches, rows = self.run_phones(phone)
                self.assertEqual(status, 0)
                self.assertEqual(launches, [False, True])
                self.assertEqual(len(rows), 2)
                self.assertEqual(phone.writes, self.keys * 2)
                self.assertNotIn("gpu_debug_layers", phone.settings)

    def check_cleanup(self, phone, keep=False):
        steps = ["stop", *(f"restore {key}" for key in self.keys)]
        if not keep:
            steps.append("uninstall")
        self.assertEqual(phone.calls[phone.calls.index("stop"):], steps)

    def test_cleanup_failures(self):
        for step, fault in (("stop", "timeout"), ("stop", "exit"),
                            ("restore enable_gpu_debug_layers", "timeout"),
                            ("restore enable_gpu_debug_layers", "exit"),
                            ("restore validate_sync", "exit"), ("restore validate_sync", "error"),
                            ("uninstall", "exit")):
            with self.subTest(step=step, fault=fault):
                phone = FakePhone()
                phone.faults[step] = fault
                status, output, launches, rows = self.run_phones(phone)
                self.check_cleanup(phone)
                self.assertNotEqual(status, 0)
                self.assertIn("android_device_check: FAIL", output)
                self.assertNotIn("android_device_check: ok", output)
                self.assertEqual(launches, [False, True])
                self.assertEqual([r["run"] for r in rows], ["f13", "f13", "cleanup"])
                self.assertTrue(rows[1]["validated"])
                self.assertEqual(rows[1]["failed"], [])
                name = step.removeprefix("restore ")
                self.assertIn(name, output)
                self.assertIn(name, rows[2]["failed"][0])

    def test_keep_skips_uninstall_even_after_failure(self):
        for fail in (False, True):
            with self.subTest(fail=fail):
                phone = FakePhone()
                if fail:
                    phone.faults["stop"] = "timeout"
                status, _, _, _ = self.run_phones(phone, options=["--keep"])
                self.check_cleanup(phone, keep=True)
                self.assertEqual(status != 0, fail)

    def test_cleanup_failure_does_not_skip_next_phone(self):
        first, second = FakePhone(), FakePhone()
        first.faults = {"restore validate_sync": "timeout", "uninstall": "exit"}
        status, output, launches, rows = self.run_phones(first, second)
        self.check_cleanup(first)
        self.check_cleanup(second)
        self.assertNotEqual(status, 0)
        self.assertIn("android_device_check: FAIL", output)
        self.assertEqual(launches, [False, True, False, True])
        self.assertEqual([r["run"] for r in rows], ["f13", "f13", "cleanup", "f13", "f13"])
        for name in ("validate_sync", "uninstall"):
            self.assertIn(name, output)
            self.assertIn(name, " ".join(rows[2]["failed"]))

    def test_scene_exception_survives_cleanup_failure(self):
        phone = FakePhone()
        phone.faults["restore enable_gpu_debug_layers"] = "timeout"
        _, output, _, rows = self.run_phones(phone, scene_error=RuntimeError("scene failed"))
        self.check_cleanup(phone)
        self.assertEqual([r["run"] for r in rows], ["f13", "cleanup"])
        self.assertIn("enable_gpu_debug_layers", rows[1]["failed"][0])
        self.assertIn("enable_gpu_debug_layers", output)


if __name__ == "__main__":
    unittest.main()
