#!/usr/bin/env python3
"""Tests for PS1 timing segments and the costs fitted from synthetic logs."""

import io
import os
import re
import stat
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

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


class ModelFileTests(unittest.TestCase):
    # The most frequent function sorts last by name. Give the two sites different costs.
    sites = (
        "M 1 10.0000|V 1 10.0000 0 - 1 0|"
        "V 1 10.5000 0 30:2 1 0|G RotTransPers3:2|"
        "V 0 10.6250 0 01:1 1 0|G RotTransPers:1"
    )

    def fit_files(self, log, *args):
        with tempfile.TemporaryDirectory(dir=".") as directory:
            path = Path(directory) / "ps1time.log"
            model = Path(directory) / "model.txt"
            header = Path(directory) / "model.h"
            path.write_text(log.replace("|", "\n") + "\n", encoding="utf-8")
            subprocess.run(
                [sys.executable, "-B", ps1time_fit.__file__, "fit", path,
                 "--model-file", model, "--header", header, *args],
                check=True, stdout=subprocess.PIPE,
            )
            lines = model.read_text(encoding="utf-8").splitlines()
            other = next(line.split()[1] for line in lines if line.startswith("other "))
            fn_lines = [line for line in lines if line.startswith("fn ")]
            return other, fn_lines, header.read_text(encoding="utf-8")

    def check_neutral(self, log, *args):
        printed, fn_lines, _ = self.fit_files(log, *args)
        other = float(printed)
        self.assertGreater(other, 1.0)
        # Without an fn line, loadModel leaves fileFn null, so costByName uses the built-in table.
        costs = {name: float(value) for _, name, value in map(str.split, fn_lines)}
        if not costs:
            costs = {"-": 0.0, "RotTransPers": 0.0}
        self.assertEqual(costs.get("RotTransPers", other), other)
        self.assertEqual(costs.get("-", other), other)
        self.assertEqual(fn_lines, [f"fn - {printed}"])

    def test_no_g_lines(self):
        self.check_neutral("M 1 10.0000|V 1 10.0000 0 - 1 0|V 0 10.5000 0 30:2 1 0")

    def test_zero_functions(self):
        self.check_neutral(self.sites, "--functions", "0")

    def test_selected_functions_agree_with_header(self):
        _, fn_lines, header = self.fit_files(self.sites, "--functions", "2")
        entries = re.findall(r'\{"([^"]+)", (\d+\.\d{3})\}', header)
        self.assertEqual([name for name, _ in entries], ["RotTransPers", "RotTransPers3"])
        self.assertEqual([line.split()[1] for line in fn_lines], ["RotTransPers3", "RotTransPers"])
        header_costs = dict(entries)
        for _, name, value in map(str.split, fn_lines):
            self.assertRegex(value, r"^\d+\.\d{4}$")
            # Allow half a unit in the last decimal place of each output.
            self.assertAlmostEqual(float(value), float(header_costs[name]), delta=0.00055, msg=name)


class FitOutputTests(unittest.TestCase):
    # Two commands in half a vblank, with no ridge penalty.
    model_text = "safe_point 0.0000\nprim 0.0000\nother 141530.4383\nfn - 141530.4383\n"

    def setUp(self):
        directory = tempfile.TemporaryDirectory(dir=".")
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name).resolve()
        self.log = self.root / "ps1time.log"
        self.log.write_text("M 1 10\nV 1 10 0 - 1 0\nV 0 10.5 0 30:2 1 0\n", encoding="utf-8")
        self.header = self.root / "model.h"
        self.model = self.root / "costs" / "model.txt"
        self.model.parent.mkdir()
        self.header.write_bytes(b"old header\n")
        self.model.write_bytes(b"old model\n")
        self.header.chmod(0o640)
        self.model.chmod(0o604)

    def args(self):
        return [ps1time_fit.__file__, "fit", str(self.log), "--ridge", "0",
                "--header", str(self.header), "--model-file", str(self.model)]

    def run_fit(self, **kwargs):
        result = subprocess.run(
            [sys.executable, "-B", "-W", "always::ResourceWarning", *self.args()],
            capture_output=True, text=True, **kwargs,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("ResourceWarning", result.stderr)
        self.assertNotIn("Exception ignored", result.stderr)
        self.assertEqual(result.stderr, "")
        return result.stdout

    def check_failure(self, destination, cause=None):
        def snapshot():
            return {p: p.read_bytes() if p.is_file() else None for p in self.root.rglob("*")}

        before = snapshot()
        with mock.patch.object(sys, "argv", self.args()), mock.patch.object(sys, "stdout", io.StringIO()), \
                mock.patch.object(sys, "stderr", io.StringIO()) as stderr:
            status = ps1time_fit.main()
        self.assertGreater(status, 0)
        self.assertEqual(snapshot(), before)
        message = stderr.getvalue()
        self.assertEqual(len(message.splitlines()), 1, message)
        self.assertIn(str(destination), message)
        if cause:
            self.assertIn(cause, message)

    def test_both_outputs_complete_and_closed(self):
        paths = set(self.root.rglob("*"))
        stdout = self.run_fit()
        self.assertIn("141530.4 cycles", stdout)
        model = {"modes": [], "fns": [], "names": ["fn_other", "safe_points", "prims"],
                 "w": np.array([0.25, 0.0, 0.0])}
        self.assertEqual(self.header.read_text(), ps1time_fit.header(model, [str(self.log)]))
        self.assertEqual(self.model.read_text(), self.model_text)
        self.assertEqual(stat.S_IMODE(self.header.stat().st_mode), 0o640)
        self.assertEqual(stat.S_IMODE(self.model.stat().st_mode), 0o604)
        self.assertEqual(set(self.root.rglob("*")), paths)

    def test_model_flush_failure(self):
        def open_output(path, mode="r", **kwargs):
            stream = open(path, mode, **kwargs)
            if mode in ("w", "x") and Path(path).parent == self.model.parent:
                stream.flush = mock.Mock(side_effect=OSError("model flush failed"))
            return stream

        with mock.patch.object(ps1time_fit, "open", open_output, create=True), \
                mock.patch("os.replace", wraps=os.replace) as replace:
            self.check_failure(self.model, "model flush failed")
            replace.assert_not_called()

    def test_missing_model_parent(self):
        self.model = self.root / "missing" / "model.txt"
        self.check_failure(self.model)

    def test_model_is_directory(self):
        self.model = self.model.parent
        self.check_failure(self.model)

    def test_model_replace_failure_restores_header(self):
        replace = os.replace

        def fail_model(source, destination):
            if Path(destination) == self.model:
                self.assertIn("PS1TIME_MODEL_OTHER", self.header.read_text())
                raise OSError("model replace failed")
            replace(source, destination)

        with mock.patch("os.replace", fail_model):
            self.check_failure(self.model, "model replace failed")
            self.header.unlink()
            self.check_failure(self.model, "model replace failed")

    def test_symlink_and_new_file_mode(self):
        target = self.header
        self.header = self.root / "link.h"
        self.header.symlink_to(target.name)
        self.model.unlink()
        self.run_fit(umask=0o027)
        self.assertTrue(self.header.is_symlink())
        self.assertIn("PS1TIME_MODEL_OTHER 141530.438", target.read_text())
        self.assertEqual(stat.S_IMODE(target.stat().st_mode), 0o640)
        self.assertEqual(stat.S_IMODE(self.model.stat().st_mode), 0o640)

    def test_fifo_is_written_directly(self):
        self.model.unlink()
        os.mkfifo(self.model)
        with os.fdopen(os.open(self.model, os.O_RDONLY | os.O_NONBLOCK), "rb") as reader:
            self.run_fit()
            self.assertEqual(reader.read(), self.model_text.encode())
        self.assertTrue(self.model.is_fifo())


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

    def test_drawsync_wait_starts_when_cpu_is_ready(self):
        prefix = (
            "M 1 10.0000|V 0 10.2500 4 - 1 0|R 0 11.0060|"
            "Q L 11.0062 4 - 12:1:16,s:0,m:0 0|V 1 11.5060 4 - 1 0|"
        )
        no_wait = log_segments(prefix + "D 11.5062 4 - 0|V 0 12.0060 4 - 1 0|R 0 13.0060")
        wait = log_segments(prefix + "D 11.5061 1 - 0|V 0 11.8810 4 - 1 0|R 0 12.0060")
        rows = ps1time_fit.cpu_rows(no_wait) + ps1time_fit.cpu_rows(wait)
        model = ps1time_fit.fit_rows(rows, k=0, ridge=0)
        costs = dict(zip(model["names"], model["w"]))
        self.assertAlmostEqual(costs["safe_points"], 0.0625)

        # Four safe points through D and four after it explain the first log's entire half vblank.
        observations = [ps1time_fit.gpu_observations(segs, model) for segs in (no_wait, wait)]
        X, y, bound = (np.concatenate(parts) for parts in zip(*observations))
        np.testing.assert_allclose(y, [0.7498, 0.6248])
        with self.subTest(check="bounds"):
            np.testing.assert_array_equal(bound, [0, 1])
        with self.subTest(check="predictions"):
            pred = X @ ps1time_fit.fit_gpu(X, y, bound)
            np.testing.assert_allclose(pred, [0.6248, 0.6248], rtol=0, atol=0.0001)


class ReplayBreakTests(unittest.TestCase):
    prefix = (
        "M 1 10.0000|V 0 10.2500 4 - 1 0|R 0 11.0060|"
        "Q L 11.0062 4 - 12:1:16,s:0,m:0 0|V 1 11.5060 4 - 1 0|"
    )
    tail = (
        "D 11.5071 1 - 0|V 0 11.8810 4 - 1 0|R 0 12.0060|"
        "V 0 12.2560 4 - 1 0|R 0 13.0060"
    )

    def mode_log(self, mode):
        return self.prefix + f"M {mode} 11.5060|D 11.5061 1 - 0|V 1 11.5070 4 - 1 0|" + self.tail

    def check_frames_and_loads(self, log, expected, loads):
        segs = log_segments(log)
        model = ps1time_fit.fit_rows(ps1time_fit.cpu_rows(segs), k=0, ridge=0)
        with self.subTest(check="frames"):
            self.assertDictEqual(ps1time_fit.frame_check(segs, model, None), expected)
        with self.subTest(check="gpu"):
            X, y, _ = ps1time_fit.gpu_observations(segs, model)
            self.assertEqual(len(y), len(loads), y)
            if loads:
                np.testing.assert_allclose(X[:, ps1time_fit.GPU_NAMES.index("load_px")], loads)

    def test_mode_marker_breaks_frame_even_in_same_mode(self):
        for mode in (2, 1):
            with self.subTest(mode=mode):
                self.check_frames_and_loads(self.mode_log(mode), {mode: [1, 1, 0, 0]}, [])

    def test_lost_alignment_breaks_frame(self):
        log = self.prefix + (
            "D 11.5061 1 - 0|V 2 11.5063 4 - 0 0|R 2 13.0060|"
            "V 1 13.5060 4 - 1 0|D 13.5061 1 - 0|V 0 13.8810 4 - 1 0|R 0 14.0060"
        )
        self.check_frames_and_loads(log, {}, [])

    def test_unbroken_frame_keeps_load(self):
        self.check_frames_and_loads(self.prefix + self.tail, {1: [2, 2, 0, 0]}, [16])

    def test_mode_marker_keeps_timed_segments_and_cpu_rows(self):
        segs = log_segments(self.mode_log(2))
        expected = [(11.0060, 11.5060, 1, 8), (11.5070, 11.8810, 2, 5), (12.0060, 12.2560, 2, 4)]
        for rows, times in ((segs, expected), (ps1time_fit.cpu_rows(segs), expected[::2])):
            np.testing.assert_allclose(
                [(s["t0"], s["t1"], s["mode"], s["sp"]) for s in rows], times, rtol=0, atol=1e-8
            )

    def test_poll_and_instant_vsync_do_not_resume_frame_or_gpu_work(self):
        log = self.prefix + (
            "M 2 11.5060|V -1 11.5070 1 - 1 0|W 11.5070 11.5170 3|V 1 11.5670 4 - 1 0|"
            "Q L 11.5672 1 - 12:1:32,s:0,m:0 0|D 11.5680 1 - 0|V 0 11.8810 4 - 1 0|R 0 12.0060|"
            "Q L 12.0062 4 - 12:1:16,s:0,m:0 0|V 1 12.5060 4 - 1 0|"
            "D 12.5071 1 - 0|V 0 12.8810 4 - 1 0|R 0 13.0060"
        )
        self.check_frames_and_loads(log, {2: [1, 1, 0, 0]}, [16])

    def test_break_keeps_completed_frame_but_clears_predicted_gpu_end(self):
        # Without a break the first frame's job delays the last frame's DrawSync.
        gpu_w = np.zeros(len(ps1time_fit.GPU_NAMES))
        gpu_w[ps1time_fit.GPU_NAMES.index("job")] = 4.0
        for gap, expected in (
            ("", [3, 2, 1, 0]),
            ("M 1 12.0060|", [2, 2, 0, 0]),
            ("V 1 12.2500 4 - 0 0|", [2, 2, 0, 0]),
        ):
            with self.subTest(gap=gap):
                segs = log_segments(
                    "M 1 10.0000|V 0 10.2500 4 - 1 0|R 0 11.0060|"
                    "Q L 11.0062 4 - 12:1:16,s:0,m:0 0|V 0 11.5060 4 - 1 0|R 0 12.0060|"
                    f"{gap}V 0 12.2560 4 - 1 0|R 0 13.0060|D 13.0061 1 - 0|V 0 13.3185 4 - 1 0"
                )
                model = ps1time_fit.fit_rows(ps1time_fit.cpu_rows(segs), k=0, ridge=0)
                self.assertDictEqual(ps1time_fit.frame_check(segs, model, gpu_w), {1: expected})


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
