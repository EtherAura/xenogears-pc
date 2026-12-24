#!/usr/bin/env python3
"""tools/story_scenes.py on made-up logs: how a run's end is named, and what counts as a failure. No disc, no game.

    python tools/test_story_scenes.py
"""

from __future__ import annotations

import contextlib
import io
import os
import signal
import sys
import tempfile
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import story_scenes as ss  # noqa: E402

SCENE = {"scene": 7, "field": 612, "sets": 249, "from": 243, "entry": 1, "disc": 2, "verified": False}
STARTED = "extras: Scene 249 selected\nextras: Starting the forest at entrance 1, story 243\n"


def sweep(*lines: str) -> dict:
    with tempfile.TemporaryDirectory() as d:
        path = Path(d) / "sweep.txt"
        path.write_text("".join(line + "\n" for line in lines))
        return ss.read_sweep(path)


class Reading(unittest.TestCase):
    def test_places_and_progress(self):
        told = sweep("F 210 0 612 5 77 1 2 3", "V 210 0 243 0 0", "F 212 1 612 5 78", "V 300 40 249 0", "M 400 1", "M 401 2",
                     "F 900 0 49769 9", "B 1200 0 1 2", "H 1200 3", "W 1300 0")
        self.assertEqual(told["places"], ["612", "movie", "617", "battle", "map"])  # 49769: field 617 with its entry bits
        self.assertEqual(told["story"], [243, 249])
        self.assertEqual(told["vblank"], 1300)

    def test_a_cut_line_and_no_log(self):
        self.assertEqual(sweep("F 210 0 612 5", "V 2")["places"], ["612"])
        self.assertEqual(ss.read_sweep(Path("/nonexistent/sweep.txt")),
                         {"vblank": 0, "places": [], "story": [], "lasting": {"places": [], "story": []}})

    def test_what_lasted(self):
        # A field seen for one frame, a movie over the map (a line of each in turn), and progress set in a field's last frame.
        told = sweep("F 100 0 335 5", "V 100 0 155 0", "F 200 0 335 5", "V 200 0 155 0", "F 201 0 290 5", "V 201 0 158 0",
                     *(f"{'M' if v % 2 else 'W'} {v} 0" for v in range(210, 300)), "B 300 0", "B 400 0", "F 401 0 335 5",
                     "F 460 0 335 5")
        self.assertEqual(told["places"][:4], ["335", "290", "map", "movie"])
        self.assertEqual(told["story"], [155, 158])
        self.assertEqual(told["lasting"], {"places": ["335", "battle", "335"], "story": [155]})
        self.assertEqual(sweep("F 1 0 612 5", "F 90 0 612 5", "F 91 0 7 5", "F 92 0 612 5", "F 190 0 612 5")["lasting"]["places"], ["612"])

    def test_numbers(self):
        self.assertEqual(ss.numbers("0-3,7,10-10"), [0, 1, 2, 3, 7, 10])

    def test_the_gallery_s_list(self):
        log = ("gallery: scene 118: field 412 sets 203 from 202 entry 4 disc 1 use -1 actor 0 slot 0 start 36 pc 51\n"
               "gallery: verified scene 118: field 412 from 202 entry 4 party 0,1,2 (US+JP)\n"
               "gallery: scene 119: field 303 sets 204 from 203 entry 4 disc 1 use -1 actor 13 slot 1 start 1687 pc 2101\n")
        self.assertEqual(len(ss.SCENE.findall(log)), 2)
        self.assertEqual(ss.VERIFIED.findall(log), ["118"])


class Outcome(unittest.TestCase):
    def check(self, want: str, status, told: dict, log: str = STARTED, scene: dict = SCENE):
        self.assertEqual(ss.outcome(scene, status, told, log), want)

    def test_each_end(self):
        self.check("reached", 0, {"vblank": 9, "places": ["612", "617"], "story": [243, 249]})
        self.check("waits", 0, {"vblank": 9, "places": ["612"], "story": [243]})
        self.check("moved", 0, {"vblank": 9, "places": ["612", "map"], "story": [243]})
        self.check("placeholder", 0, {"vblank": 9, "places": ["612", "213"], "story": [243]},
                   STARTED + "cd: field 213 is only a placeholder on this disc (disc 2): the PS1 stops here too\n")
        self.check("crash", -11, {"vblank": 9, "places": ["612"], "story": [243, 249]})
        self.check("crash", 1, {"vblank": 0, "places": [], "story": []})
        self.check("stuck", "stuck", {"vblank": 9, "places": ["612"], "story": [243, 249]})
        self.check("timeout", "timeout", {"vblank": 9, "places": ["612"], "story": [243]})

    def test_a_start_the_gallery_refused(self):
        nothing = {"vblank": 0, "places": [], "story": []}
        refused = "extras: Scene 249 selected\nextras: This scene has no verified preset.\n"
        self.check("refused", "stuck", nothing, refused)
        self.check("refused", 0, nothing, refused)
        self.check("stuck", "stuck", nothing)  # started, and then no frame at all

    def test_the_value_before_the_scene_is_not_the_goal(self):
        scene = {**SCENE, "from": 249}  # a scene that sets the value it starts from
        self.check("waits", 0, {"vblank": 9, "places": ["612"], "story": [249]}, scene=scene)
        # The first line logged may come after the script set the value.
        self.check("reached", 0, {"vblank": 9, "places": ["612"], "story": [249]})


class Report(unittest.TestCase):
    def rows(self, **enhanced) -> list[dict]:
        base = {**SCENE, "outcome": "reached", "status": 0, "vblank": 8999, "places": ["612"], "story": [243, 249], "seconds": 3}
        return [{**base, "engine": "original"}, {**base, "engine": "enhanced", **enhanced}]

    def report(self, rows: list[dict]) -> tuple[int, str]:
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            status = ss.report(rows, [SCENE], list(ss.ENGINES))
        return status, out.getvalue()

    def test_a_pass_whose_last_vblank_differs(self):
        status, text = self.report(self.rows(vblank=8998))
        self.assertEqual(status, 0)
        self.assertIn("0 failed, 0 end differently", text)

    def test_a_crash_and_a_difference(self):
        status, text = self.report(self.rows(outcome="crash", status=-11, last=["Segmentation fault"]))
        self.assertEqual(status, 1)
        self.assertIn("FAIL   7 enhanced crash", text)
        self.assertIn("Segmentation fault", text)
        status, text = self.report(self.rows(story=[243], outcome="waits"))
        self.assertEqual(status, 1)
        self.assertIn("0 failed, 1 end differently", text)

    def test_a_place_one_engine_drew_for_a_moment_is_no_difference(self):
        kept = {"lasting": {"places": ["612"], "story": [243]}}
        rows = [{**r, **kept} for r in self.rows(places=["612", "617"], story=[243], outcome="moved")]
        self.assertEqual(self.report(rows)[0], 0)
        self.assertEqual(self.report([rows[0], {**rows[1], "lasting": {"places": ["612", "617"], "story": [243]}}])[0], 1)
        self.assertEqual(self.report([rows[0], {**rows[1], "outcome": "waits"}])[0], 1)

    def test_one_engine_alone_is_not_a_difference(self):
        status, _ = self.report(self.rows()[:1])
        self.assertEqual(status, 0)


@unittest.skipIf(os.name == "nt", "a POSIX shell")
class Playing(unittest.TestCase):
    """play() on a shell script in the game's place, without the GPU lock."""

    def play(self, script: str, timeout: int, stall: int) -> tuple[int | str, float]:
        with tempfile.TemporaryDirectory() as d:
            folder = Path(d)
            begun = time.monotonic()
            return ss.play(["/bin/sh", "-c", script], dict(os.environ), folder, folder / "sweep.txt", timeout, stall), time.monotonic() - begun

    def test_the_status_a_stall_and_a_timeout(self):
        self.assertEqual(self.play("echo up; exit 3", 60, 60)[0], 3)
        self.assertEqual(self.play("echo up; kill -SEGV $$", 60, 60)[0], -signal.SIGSEGV)
        self.assertEqual(self.play("echo up; sleep 60", 60, 2)[0], "stuck")
        status, took = self.play("while :; do echo F; sleep 0.2; done", 3, 60)
        self.assertEqual(status, "timeout")
        self.assertLess(took, 30)

    def test_a_silent_wait_for_the_lock_is_not_counted(self):
        self.assertEqual(self.play("sleep 4; echo up; exit 0", 3, 3)[0], 0)


if __name__ == "__main__":
    unittest.main()
