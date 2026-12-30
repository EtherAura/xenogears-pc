#!/usr/bin/env python3
"""Exercise the nightly Attack viewer survey without discs."""

import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import check_attack_viewer as viewer


class AttackViewer(unittest.TestCase):
    def setUp(self):
        folder = self.enterContext(tempfile.TemporaryDirectory())
        self.work = Path(folder)
        self.build = viewer.cs.Build("jp", "original", self.work / "xenogears", None)
        self.log = ("battle move: 5 22 0 Beam\nbattle move: 5 23 0 Missile\n"
                    "battle move: 2 151 0 Beam\nbattle move: 0 0 0 Pose\n"
                    "battle catalog: actor 8 form 0 slot 0 enemy 0/0: 0 attacks, 0 deathblows, "
                    "0 infinity, 2 ethers, 0 specials, 0 turns\n"
                    "battle timing: actor 8 form 0 enemy 0/0 command 22 full 670 short 2010: Beam\n"
                    "battle timing: actor 8 form 0 enemy 0/0 command 23 full 760 short 2280: Missile\n")

    def test_every_form_and_the_right_targets(self):
        self.assertEqual(len(viewer.SCENES), 31)
        for actor in range(11):
            self.assertIn((actor, 0), viewer.SCENES)
            for form in (1, 2):
                self.assertEqual((actor, form) in viewer.SCENES, actor != 7)
        self.assertEqual(viewer.play(4, 2), ["do setup 4 0 2 2 0", "do catalog", "do timings 0 14",
                                            "do timings 18 40", "do setup 4 0 0 2 0", "do timings 15 17"])
        self.assertEqual(viewer.play(8, 0), ["do setup 8 0 0 0 0", "do catalog", "do timings 0 40"])

    def test_each_command_exactly_once_excluding_raw_animations(self):
        self.assertEqual(set(viewer.results(self.log, 8, 0)), {22, 23})
        for bad in ("", self.log.replace("5 22", "5 23"), self.log.replace("2 ethers", "3 ethers"),
                    self.log.replace("form 0", "form 1"), self.log.replace("command 22", "command 23"),
                    self.log.replace("enemy 0/0 command", "enemy 2/0 command"), self.log.rsplit("\n", 2)[0]):
            with self.subTest(log=bad), self.assertRaises(ValueError):
                viewer.results(bad, 8, 0)

    def test_three_times_each_own_full_length(self):
        def survey(text):
            with patch.object(viewer, "run", return_value=text), patch("builtins.print"):
                return viewer.check(self.build, self.work, 8, 0)

        self.assertEqual(survey(self.log), (2, 0))
        for bad in (self.log.replace("2010", "2020"), self.log.replace("2280", "0"),
                    self.log.replace("670", "-1"), self.log.replace("760", "0")):
            with self.subTest(log=bad):
                self.assertEqual(survey(bad), (2, 1))


if __name__ == "__main__":
    unittest.main()
