#!/usr/bin/env python3
"""android_device_check.py without a phone: the frame verdict on made-up frames, the log reader on
made-up logcat lines, and the env extra's escaping.

    python tools/test_android_device_check.py

The frame cases are the ones seen on a real phone (xg-1r9s4): frames whose right part is black
between normal ones, against a fade (every band darkens over many frames) and a scene with black
bands of its own.
"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import android_device_check as d  # noqa: E402

NORMAL = [40.0, 42.0, 38.0, 45.0, 44.0, 39.0, 41.0, 43.0]
HALF = NORMAL[:4] + [0.5] * 4
BLACK = [0.4] * 8


def threadtime(pid, tag, text, level="I"):
    return f"12-07 13:45:05.724 {pid} {pid + 30} {level} {tag}: {text}"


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

    @staticmethod
    def clean_log():
        return {"fatal": [], "summary": 1200, "validation_errors": [], "late_frame": 0}


class Log(unittest.TestCase):
    PID = 2233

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
        self.assertEqual(d.verdict(log, None, 10), [])

    def test_validation_errors_and_hazards_fail(self):
        log = d.read_log(self.lines(
            threadtime(self.PID, "VALIDATION", "Validation Error: [ VUID-vkCmdDraw-None-08600 ] | MessageID = 2"),
            threadtime(self.PID, "VALIDATION", "Validation Error: [ VUID-vkCmdDraw-None-08600 ] | MessageID = 2"),
            threadtime(self.PID, "VALIDATION", "Validation Error: [ SYNC-HAZARD-READ-AFTER-WRITE ] | MessageID = 3"),
            threadtime(self.PID, "xenogears", "cpu: 1200 vblanks, mean/worst ms per vblank: wall 16.7/20"),
        ), self.PID)
        self.assertEqual(len(log["validation_errors"]), 2)
        why = d.verdict(log, None, 10)
        self.assertEqual(len(why), 1)
        self.assertIn("2 validation error(s)", why[0])

    def test_a_crash_and_a_missing_summary(self):
        crash = [threadtime(4001, "DEBUG", f"pid: {self.PID}, tid: 2300, name: Thread-2  >>> io.example <<<", "F")]
        log = d.read_log(self.lines(*crash), self.PID)
        why = d.verdict(log, None, 10)
        self.assertTrue(why[0].startswith("crashed:"))
        self.assertEqual(d.verdict(d.read_log(self.lines(), self.PID), None, 10),
                         ["ended without its timing summary (killed, hung or crashed)"])

    def test_late_frames_over_the_limit(self):
        log = d.read_log(self.lines(
            threadtime(self.PID, "xenogears", "cpu: 2099 vblanks, mean/worst ms per vblank: wall 16.7/52"),
            threadtime(self.PID, "xenogears", "cpu: vblanks delivered late: 421 by more than 1 ms, 36 by more than "
                                              "a frame (worst 35.811 ms); 0 dry audio pushes"),
        ), self.PID)
        self.assertEqual(d.verdict(log, None, 10), ["36 of 2099 vblanks over a frame late"])
        self.assertEqual(d.verdict(log, None, 20), [])

    def test_env_argument_escapes_for_the_remote_shell(self):
        self.assertEqual(d.env_argument({"XG_FIELD": "13", "XG_UPSCALE": "4"}), "XG_FIELD=13\\;XG_UPSCALE=4")


if __name__ == "__main__":
    unittest.main()
