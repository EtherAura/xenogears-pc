#!/usr/bin/env python3
"""Tests for PS1 timing segments and the costs fitted from synthetic logs."""

import tempfile
import unittest
from pathlib import Path

import numpy as np

import ps1time_fit


def log_segments(lines):
    if isinstance(lines, str):
        lines = lines.split("|")
    with tempfile.TemporaryDirectory(dir=".") as directory:
        path = Path(directory) / "ps1time.log"
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        return ps1time_fit.segments(str(path))


class GteTests(unittest.TestCase):
    def rows(self, sites=""):
        g = f"G {sites}|" if sites else ""
        return ps1time_fit.cpu_rows(log_segments(
            "M 1 10.0000|V 0 10.2500 4 - 1 0|R 0 11.0060|"
            "V 0 11.2560 4 - 1 0|R 0 12.0060|"
            f"V 0 12.7560 4 30:2 1 0|{g}R 0 13.0060"
        ))

    def test_no_functions_selected(self):
        for sites in ("", "RotTransPers3:2"):
            rows = self.rows(sites)
            with self.subTest(sites=sites, check="counts"):
                X, names = ps1time_fit.features(rows, [], [])
                np.testing.assert_allclose(X[:, names.index("fn_other")], [0, 2])
            with self.subTest(sites=sites, check="costs"):
                model = ps1time_fit.fit_rows(rows, k=0, ridge=0)
                costs = dict(zip(model["names"], model["w"]))
                self.assertAlmostEqual(costs["safe_points"], 0.0625)
                self.assertAlmostEqual(costs["fn_other"], 0.25)

    def test_only_reported_sites_get_function_columns(self):
        for sites, fns, counts in (
            ("", [], [2]),
            ("RotTransPers3:2", ["RotTransPers3"], [2, 0]),
            ("RotTransPers3:1", ["RotTransPers3"], [1, 1]),
            ("-:1", ["-"], [1, 1]),
            ("-:3", ["-"], [3, 0]),  # Excess site counts cannot make the remainder negative.
        ):
            with self.subTest(sites=sites):
                rows = self.rows(sites)
                self.assertEqual(ps1time_fit.top_functions(rows, 10), fns)
                X, names = ps1time_fit.features(rows, [], fns)
                np.testing.assert_allclose(X[-1, :names.index("fn_other") + 1], counts)

    def test_frame_charges_each_command_once_across_drawsync(self):
        segs = log_segments(
            "M 1 10.0000|V 1 10.2500 4 - 1 0|Q O 11.2500 0 30:1 - 0|"
            "D 12.2500 0 30:1 0|V 0 15.2500 0 30:3 1 0"
        )
        # One vblank per command makes even a single lost or repeated command visible.
        model = {"modes": [], "fns": [], "w": np.array([1.0, 0.0, 0.0])}
        frames = ps1time_fit.frame_check(segs, model, np.zeros(len(ps1time_fit.GPU_NAMES)))
        self.assertEqual(frames[1], [1, 1, 0, 0])
        self.assertAlmostEqual(ps1time_fit.predict(model, segs)[0], 5.0)

    def test_gpu_observation_subtracts_only_work_after_drawsync(self):
        segs = log_segments(
            "M 1 10.0000|V 1 10.2500 4 - 1 0|Q O 10.3750 0 30:1 - 0|"
            "D 10.5625 0 30:2 0|G -:1|V 0 11.0000 0 30:2 1 0|G -:1"
        )
        # Before DrawSync, two unattributed commands and one LIBGTE command.
        # After it, just one of each, costing 0.125 + 0.0625 vblanks.
        model = {"modes": [], "fns": ["-"], "w": np.array([0.0625, 0.125, 0.0, 0.0])}
        _, y, _ = ps1time_fit.gpu_observations(segs, model)
        np.testing.assert_allclose(y, [11.0 - (0.125 + 0.0625) - 10.375])
        self.assertAlmostEqual(ps1time_fit.predict(model, segs)[0], 0.5)


class VSyncTests(unittest.TestCase):
    def test_uncharged_wait_ends_frame_without_lowering_safe_point_cost(self):
        segs = log_segments(
            "M 1 10.0000|V 0 10.2500 4 - 1 0|R 0 11.0060|"
            "V 1 11.5060 4 - 1 0|V 0 11.6060 2 - 1 0|R 0 12.0060"
        )
        rows = ps1time_fit.cpu_rows(segs)
        model = ps1time_fit.fit_rows(rows, k=0, ridge=0)
        costs = dict(zip(model["names"], model["w"]))
        self.assertAlmostEqual(costs["safe_points"], 0.125)
        self.assertEqual(len(rows), 1)
        self.assertEqual(
            [(s["t0"], s["t1"], s["end"]) for s in segs],
            [(11.0060, 11.5060, 1), (11.5060, 11.6060, 0)],
        )
        np.testing.assert_allclose(ps1time_fit.predict(model, segs), [0.5, 0.0])
        self.assertEqual(ps1time_fit.frame_check(segs, model, None)[1], [1, 1, 0, 0])

    def queued_features(self, prims):
        segs = log_segments(
            "M 1 10.0000|V 0 10.2500 4 - 1 0|R 0 11.0060|"
            f"Q L 11.0062 4 - 12:1:16,s:0,m:0 0|V 0 11.5060 2 - 1 {prims}|R 0 12.0060"
        )
        rows = ps1time_fit.cpu_rows(segs)
        self.assertEqual(len(rows), 1)
        X, names = ps1time_fit.features(rows, [1], [])
        return dict(zip(names, X[0]))

    def test_uncharged_vsync_keeps_queued_work_without_mode_cost(self):
        self.assertEqual(self.queued_features(prims=0), {"mode1": 0, "fn_other": 0, "safe_points": 4, "prims": 0})

    def test_linked_primitive_charges_vsync_after_queued_work(self):
        self.assertEqual(self.queued_features(prims=1), {"mode1": 1, "fn_other": 0, "safe_points": 6, "prims": 1})

    def test_uncharged_vsync_after_drawsync(self):
        segs = log_segments(
            "M 1 10.0000|V 1 10.2500 4 - 1 0|Q L 10.3750 1 - 12:1:16,s:0,m:0 0|"
            "D 10.5625 2 - 0|V 0 11.0000 2 - 1 0"
        )
        model = {"modes": [1], "fns": [], "w": np.array([1.0, 0.0, 0.125, 0.0])}
        pre = segs[0]["pre"]
        self.assertAlmostEqual(ps1time_fit.part(model, pre), 0.375)
        self.assertEqual(ps1time_fit.part(model, segs[0], pre), 0.0)
        _, y, _ = ps1time_fit.gpu_observations(segs, model)
        np.testing.assert_allclose(y, [11.0 - 10.375])


class PollTests(unittest.TestCase):
    def poll_segments(self, lined, wait="W 10.2500 10.2500 1"):
        return log_segments([
            "M 1 10.2499",
            f"V -1 10.2500 1 - {lined} 0",
            wait,
            "V 0 10.7500 4 - 1 0",
            "R 0 11.0060",
            "V 0 11.2560 4 - 1 0",
            "R 0 12.0060",
        ])

    def test_unmatched_poll_leaves_only_the_return_segment(self):
        segs = self.poll_segments(lined=0)
        self.assertEqual(
            [(s["start_kind"], s["t0"], s["t1"], s["sp"]) for s in segs],
            [("R", 11.0060, 11.2560, 4)],
        )

    def test_unmatched_poll_does_not_inflate_safe_point_cost(self):
        rows = ps1time_fit.cpu_rows(self.poll_segments(lined=0))
        model = ps1time_fit.fit_rows(rows, k=0, ridge=0)
        costs = dict(zip(model["names"], model["w"]))
        self.assertAlmostEqual(costs["safe_points"], 0.0625)

    def test_matched_poll_starts_segment_at_last_call(self):
        for wait, last in (("W 10.2500 10.2500 1", 10.2500), ("W 10.2500 10.5000 3", 10.5000)):
            with self.subTest(wait=wait):
                segs = self.poll_segments(lined=1, wait=wait)
                self.assertEqual(
                    [(s["start_kind"], s["t0"], s["t1"], s["sp"]) for s in segs],
                    [("W", last, 10.7500, 4), ("R", 11.0060, 11.2560, 4)],
                )


if __name__ == "__main__":
    unittest.main()
