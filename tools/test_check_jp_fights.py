#!/usr/bin/env python3
"""Japanese fight gate verdicts and controller input, with no disc or game."""

import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import check_jp_fights as jp


def frame(vblank, menu=1, hp=200, gear_hp=52000, fuel=1200):
    party = [999, 1800, fuel, 0] * 3
    enemies = [hp, gear_hp, 0, 0] + [0] * 28
    return "B " + " ".join(map(str, [vblank, -1, 42, 0, 0, 7, menu, 0, *party, *enemies])) + "\n"


class JapaneseFights(unittest.TestCase):
    def setUp(self):
        self.foot, self.yang, self.yin, self.gears = jp.FIGHTS
        self.frames = frame(1500) + frame(1501, hp=100)
        self.start = "xenogears: build, JP, the Original engine, Linux\ndisc setup: JP Disc 1 (SLPS_011.60)\n"
        self.effect = "cd   34.7: INT1 sector 42\n"
        self.end = f"quit at: vblank {self.foot.end} (XG_QUIT_AT)\n"
        self.log = self.start + self.effect + self.end
        self.enterContext(patch.object(jp, "MIN_FRAMES", 2))

    def test_requires_a_clean_exit_at_the_requested_end(self):
        def ok(code, log):
            return jp.judge(self.foot, "original", 42, code, log, self.frames)[0]

        self.assertTrue(ok(0, self.log))
        for code, log in ((-11, self.log), (124, self.log), (0, self.log + "the game crashed: SIGSEGV\n"),
                          (0, self.start + self.effect), (0, self.log.replace(str(self.foot.end), "1000")),
                          (0, self.log.replace("Original", "Enhanced")), (0, self.log.replace("JP", "US"))):
            with self.subTest(code=code, log=log):
                self.assertFalse(ok(code, log))

    def test_a_menu_or_the_wrong_move_cannot_pass(self):
        for sweep in ("", frame(1500), frame(1500) + frame(1501), self.frames + "B 1502\n"):
            self.assertFalse(jp.judge(self.foot, "original", 42, 0, self.log, sweep)[0])
        self.assertFalse(jp.judge(self.foot, "original", 4, 0, self.log, self.frames)[0])
        # The Ethers need no damage, but must load their own effects.
        for fight in (self.yang, self.yin):
            log = self.log.replace(str(self.foot.end), str(fight.end))
            idle = frame(1500) + frame(1501)
            self.assertTrue(jp.judge(fight, "original", 42, 0, log, idle)[0])
            self.assertFalse(jp.judge(fight, "original", 43, 0, log, idle)[0])

    def test_gears_need_fuel_and_damage_after_the_first_command_menu(self):
        def ok(last):
            sweep = frame(1100, 0, gear_hp=70000) + frame(1400, 16) + last
            log = self.start + f"quit at: vblank {self.gears.end} (XG_QUIT_AT)\n"
            return jp.judge(self.gears, "original", None, 0, log, sweep)[0]

        self.assertTrue(ok(frame(1500, 101, gear_hp=51999, fuel=1190)))
        self.assertFalse(ok(frame(1500, 101, gear_hp=51999)))
        self.assertFalse(ok(frame(1500, 101, hp=100, fuel=1190)))

    def test_viewer_requires_each_native_move_to_end(self):
        all_moves = []
        for actors in jp.GROUPS:
            commands, moves = jp.move_script(actors)
            self.assertEqual(commands.count("do finish "), len(moves))
            if 8 in actors:
                self.assertIn("do setup 8 0 0 0 0\n", commands)
                self.assertIn("do move 0 3 5 23 0 0\n", commands)
                self.assertEqual(commands.count("do move 0 3 5 22 0 0\n"), len(actors))
                self.assertEqual([m for a, m in moves if a == 8], [22, 23])
            all_moves.extend(moves)
            log = "".join(f"battle finish: actor {actor} form 0 enemy 0/0 move 5 {move} 0: ended, frame 210, 12 primitives\n"
                          for actor, move in moves) + "extras: closed\n"
            self.assertTrue(jp.judge_moves(moves, log)[0])
            for bad in (log.replace("ended", "running", 1), log.replace("frame 210", "frame 0", 1),
                        log.replace("extras: closed", ""), log + "extras: script: command not taken\n",
                        log.replace("move 5 22", "move 5 23", 1)):
                self.assertFalse(jp.judge_moves(moves, bad)[0])
        self.assertEqual([a for a, m in all_moves if m == 22], list(range(11)))
        self.assertEqual([a for a, m in all_moves if m == 7], [0, 1, 2, 3, 4, 5, 6, 9, 10])

    def test_gear_selector_keeps_the_japanese_scene_and_cross_attacks(self):
        with tempfile.TemporaryDirectory() as folder:
            pad = Path(folder) / "pad.txt"
            jp.write_pad(self.gears, pad)
            steps = [(int(v), int(b, 16)) for v, b in map(str.split, pad.read_text().splitlines()) if b != "0000"]
        # Scene 3 to 0, three Gears and file 1 with the remapped controls.
        self.assertEqual([b for v, b in steps if v < 1000 and b in (jp.CROSS, jp.CIRCLE)],
                         [jp.CROSS] * 3 + [jp.CIRCLE] * 4)
        self.assertIn(jp.CROSS, [b for v, b in steps if v >= 1000])

    def test_ether_presses_start_the_same_fight_and_select_different_columns(self):
        with tempfile.TemporaryDirectory() as folder:
            pad = Path(folder) / "pad.txt"

            def steps(fight):
                jp.write_pad(fight, pad)
                return {int(v): int(b, 16) for v, b in map(str.split, pad.read_text().splitlines()) if b != "0000"}

            foot, yang, yin = map(steps, (self.foot, self.yang, self.yin))
            self.assertEqual({v: b for v, b in foot.items() if v < 1000}, {v: b for v, b in yang.items() if v < 1000})
            self.assertEqual(yin, {**yang, 1730: jp.RIGHT})
            self.assertEqual(yang[1745], jp.CROSS)


if __name__ == "__main__":
    unittest.main()
