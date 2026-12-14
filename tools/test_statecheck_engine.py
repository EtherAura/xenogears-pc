"""Engine selection at statecheck's child-process boundary."""

import argparse
from contextlib import redirect_stderr, redirect_stdout
import io
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import mock_open, patch

import bench
import engine_diff
import statecheck


class BenchmarkTest(unittest.TestCase):
    def test_cpu_pressure_is_optional_and_uses_the_some_counter(self):
        text = "full avg10=0.00 total=0\nsome avg10=3.25 avg60=11.52 avg300=14.13 total=123456\n"
        with patch("builtins.open", mock_open(read_data=text)):
            self.assertEqual(bench.cpu_pressure(), (3.25, 123456))
        with patch("builtins.open", side_effect=FileNotFoundError):
            self.assertIsNone(bench.cpu_pressure())
        with patch("builtins.open", mock_open(read_data="some total=0\n")):
            self.assertIsNone(bench.cpu_pressure())

    def test_quiet_wait_excludes_wait_time_and_reports_pressure_during_play(self):
        with (TemporaryDirectory() as tmp, redirect_stderr(io.StringIO()),
              patch.object(bench, "cpu_pressure", side_effect=[(32, 0), (2, 400000), (7, 650000)]),
              patch.object(bench.time, "monotonic", side_effect=[0, 0, 1, 3]),
              patch.object(bench.time, "sleep") as sleep,
              patch.object(bench.subprocess, "run", return_value=argparse.Namespace(returncode=0))):
            build = Path(tmp)
            (build / "xenogears-enhanced").touch()
            result = bench.run_one(build, build / "run", "lahan18", False, "12", "NVIDIA",
                                   False, 1100, {}, wait_quiet=5)
        sleep.assert_called_once_with(1)
        self.assertEqual(result["seconds"], 2)
        self.assertEqual(result["cpu_pressure"], {"avg10_before": 2, "avg10_after": 7, "during": 12.5})
        self.assertIn("CPU pressure 12.5%", bench.cell(result))

    def test_quiet_wait_is_opt_in_and_bounded(self):
        with (patch.object(bench, "cpu_pressure", return_value=(80, 123)),
              patch.object(bench.time, "monotonic", side_effect=[0, 60]),
              patch.object(bench.time, "sleep") as sleep, redirect_stderr(io.StringIO()) as messages):
            self.assertEqual(bench.wait_for_cpu(None), (80, 123))
            self.assertEqual(bench.wait_for_cpu(5), (80, 123))
            sleep.assert_not_called()
        self.assertIn("running under load", messages.getvalue())

    def test_spinner_stops_on_interruption(self):
        with patch.object(bench.subprocess, "Popen") as popen:
            with self.assertRaises(KeyboardInterrupt), bench.spin_cpu(3):
                raise KeyboardInterrupt
            popen.return_value.kill.assert_called_once()
            popen.return_value.wait.assert_called_once()

    def test_slowest_vblanks_keep_their_own_times_across_warmup(self):
        log = ("cpu: vb 669 wall 94 cpu 46 | gp0 38 gpuwait 44 runq 0 | late 0 dry 0\n"
               "cpu: vb 700 wall 18 cpu 8 | gp0 2 gpuwait 10 vkreusemax 1.5 vksyncmax 8 "
               "vkidlemax 0.5 runq 0 | late 0 dry 0\n"
               "cpu: vb 909 wall 400 cpu 10 | gp0 4 present 389 gpuwait 0 vkcopymax 0.01 "
               "vksubmitmax 388.5 vkallocmax 0 runq 0 | late 383 dry 1\n")
        result = {}
        bench.steady(log, result, 700)
        self.assertEqual(result["steady"]["wall"]["mean"], 209)
        self.assertEqual(result["steady"]["gpuwait"]["worst"], 10)
        self.assertEqual([s["vblank"] for s in result["slowest"]["warmup"]], [669])
        self.assertEqual([s["vblank"] for s in result["slowest"]["steady"]], [909, 700])
        peak = result["slowest"]["steady"][0]
        self.assertEqual((peak["parts"]["present"], peak["parts"]["gpuwait"], peak["dry"]), (389, 0, 1))
        self.assertEqual(peak["parts"]["vksubmitmax"], 388.5)
        waits = result["slowest"]["steady"][1]["parts"]
        self.assertEqual((waits["vkreusemax"], waits["vksyncmax"], waits["vkidlemax"]), (1.5, 8, 0.5))
        self.assertNotIn("vksubmitmax", result["slowest"]["steady"][1]["parts"])
        self.assertEqual(result["gpu_waits"], [result["slowest"]["steady"][1]])
        self.assertNotIn("gpu_completed", result["gpu_waits"][0])

    def test_gpu_waits_survive_slower_cpu_frames_and_match_completed_queries(self):
        log = ("cpu: vb 699 wall 99 cpu 9 | gpuwait 90 | late 0 dry 0\n"
               "gpu time: vb 700 58.480 ms: wide 14.661/40 dof 11.667/1 lp0 1.684/1\n"
               "cpu: vb 700 wall 74.752 cpu 8 | gpuwait 66.94 vkreusemax 66.938 runq 0.014 | late 58 dry 0\n"
               "gpu time: vb 701 0.000 ms: -\n")
        log += "".join(f"cpu: vb {i} wall 110 cpu 9 | gpuwait {i-700} runq 90 | late 90 dry 0\n"
                       for i in range(701, 707))
        result = {}
        bench.steady(log, result, 700)
        self.assertNotIn(700, [x["vblank"] for x in result["slowest"]["steady"]])
        self.assertEqual([x["vblank"] for x in result["gpu_waits"]], [700, 706, 705, 704, 703])
        peak = result["gpu_waits"][0]
        self.assertEqual(peak["parts"]["vkreusemax"], 66.938)
        self.assertEqual(peak["gpu_completed"]["ms"], 58.48)
        self.assertEqual(peak["gpu_completed"]["passes"]["wide"], {"ms": 14.661, "count": 40})
        self.assertEqual(result["steady"]["gpu"]["mean"], 29.24)
        self.assertNotIn("gpu_completed", result["gpu_waits"][1])

    def test_bench_separates_run_queue_fences_and_uploads(self):
        def summary(*rows):
            result = {"exit": 0}
            bench.steady("".join(f"cpu: vb {i} wall 70 cpu 2 | {parts} | late 0 dry 0\n"
                                 for i, parts in enumerate(rows, 700)), result, 700)
            with patch.object(bench.sys, "platform", "linux"):
                return bench.cell(result)

        s = summary("runq 35.63 gpuwait 0.096 vkcopymax 9 vkuploadmax 0.8 vkuploadb 512")
        self.assertIn("CPU runq p99 35.630 ms", s)
        self.assertIn("GPU wait p99 0.096 ms max 0.096 ms at vb 700", s)
        self.assertIn("upload record max 0.800 ms", s)
        s = summary("runq 0 gpuwait 32 vkreusemax 32", "runq 0 gpuwait 38 vksyncmax 25 vkidlemax 13")
        self.assertIn("max 38.000 ms at vb 701 (sync 25.000 ms)", s)
        self.assertNotIn("upload", s)
        self.assertNotIn("at vb", summary("gpuwait 0 vkidlemax 0"))
        self.assertIn("(reuse 1.000 ms)", summary("gpuwait 1 vkreusemax 1"))
        self.assertIn("(idle 3.000 ms)", summary("gpuwait 3 vkidlemax 3"))
        self.assertEqual(summary("gp0 1"), "70.00 (p99 70.0) / - / -")

    def test_wait_labels_in_markdown(self):
        result = dict(scene="field", build="local", upscale="8", exit=0)
        bench.steady("cpu: vb 700 wall 21 cpu 5 | gpuwait 0.1 runq 15 vkuploadmax 0.2 | late 0 dry 0", result, 700)
        with patch.object(bench.sys, "platform", "linux"):
            report = bench.table([result], ["local"])
        self.assertIn("CPU runq p99 15.000 ms", report)
        self.assertIn("GPU wait p99 0.100 ms max 0.100 ms at vb 700", report)
        self.assertIn("upload record max 0.200 ms", report)
        self.assertNotIn("Wait is the game thread", report)

    def test_short_replay_keeps_only_five_warmup_peaks(self):
        result = {}
        bench.steady("".join(f"cpu: vb {i} wall {i} cpu 1 | gp0 1 | late 0 dry 0\n"
                             for i in range(1, 8)), result, 700)
        self.assertNotIn("steady", result)
        self.assertEqual(result["slowest"]["steady"], [])
        self.assertEqual([s["vblank"] for s in result["slowest"]["warmup"]], [7, 6, 5, 4, 3])

    def test_label_follows_selected_executable_and_engine_redirect(self):
        with TemporaryDirectory() as tmp:
            build = Path(tmp)
            (build / "xenogears-enhanced.exe").touch()
            self.assertEqual(bench.engine_of(statecheck.executable(build)[1], ""), "enhanced")
            (build / "xenogears").touch()
            game = statecheck.executable(build)[1]
            self.assertEqual(bench.engine_of(game, ""), "original")
            self.assertEqual(bench.engine_of(game, "redirect\nengine: active enhanced\n"), "enhanced")
            self.assertEqual(bench.engine_of(build / "xenogears-enhanced", "engine: active original\n"), "original")

    def test_lahan_replay_is_opt_in_for_state_checks(self):
        with patch.object(statecheck, "scene_test", return_value=([], [])) as play, redirect_stdout(io.StringIO()):
            args = argparse.Namespace(build=".", out=".", scene=None, env=[], jp=False)
            self.assertEqual(statecheck.cmd_run(args), 0)
            scenes = [call.args[2] for call in play.call_args_list]
            self.assertIn("field", scenes)
            self.assertNotIn("lahan18", scenes)
            play.reset_mock()
            args.scene = ["lahan18"]
            self.assertEqual(statecheck.cmd_run(args), 0)
            self.assertEqual([call.args[2] for call in play.call_args_list], ["lahan18"])

    def test_lahan_attack_uses_the_same_unattended_replay(self):
        spec = engine_diff.scene_spec("lahan18", 1100)
        self.assertEqual((spec["disc"], spec["m"]), ("1", 1100))
        self.assertEqual(spec["env"], {"XG_FIELD": "2", "XG_PARTY": "0,2,255",
                                      "XG_GAMESTATE": "0x1930=18,0x2320=0", "XG_TEXT_AUTO_ADVANCE": "1"})
        with TemporaryDirectory() as tmp:
            engine_diff.write_pad(Path(tmp), spec)
            self.assertEqual((Path(tmp) / "pad.txt").read_text(), "0 0000\n")


class StatecheckEngineTest(unittest.TestCase):
    def test_refusals_uses_the_same_engine_for_every_launch(self):
        with TemporaryDirectory(dir=statecheck.ROOT) as tmp, \
                patch.dict(os.environ, {"XG_ENGINE": "original", "STATECHECK_TEST_ENV": "kept"}, clear=True), \
                patch.object(statecheck.subprocess, "run") as run, redirect_stdout(io.StringIO()):
            build = Path(tmp)

            def child(command, *, env, cwd, **kwargs):
                if cwd.name == "make":
                    Path(env["XG_STATE_SAVE"].split(":", 1)[1]).write_bytes(bytes(statecheck.HEADER_SIZE))
                return statecheck.subprocess.CompletedProcess(command, 0)

            run.side_effect = child
            for index, (selection, inherited) in enumerate((("enhanced", "original"), (None, "original"),
                                                            ("original", "enhanced"))):
                with self.subTest(selection=selection):
                    os.environ["XG_ENGINE"] = inherited
                    parent = dict(os.environ)
                    run.reset_mock()
                    args = argparse.Namespace(build=build, out=build / str(index), jp=False,
                                              env=[f"XG_ENGINE={selection}"] if selection else None)
                    statecheck.cmd_refusals(args)
                    launches = {call.kwargs["cwd"].name: call.kwargs["env"].get("XG_ENGINE")
                                for call in run.call_args_list}
                    self.assertEqual(run.call_count, 8)
                    self.assertEqual(launches, dict.fromkeys(
                        ("make", "build", "engine", "region", "disc", "damaged", "cut", "missing"),
                        selection or inherited))
                    self.assertTrue(all(call.kwargs["env"]["STATECHECK_TEST_ENV"] == "kept"
                                        for call in run.call_args_list))
                    self.assertEqual(os.environ, parent)

    def test_run_port_preserves_unset_and_explicit_environment(self):
        with TemporaryDirectory(dir=statecheck.ROOT) as tmp, patch.dict(os.environ, clear=True), \
                patch.object(statecheck.subprocess, "run") as run:
            build = Path(tmp)
            run.return_value.returncode = 0
            override = {"XG_ENGINE": "enhanced"}
            for env in (override, {}):
                self.assertEqual(statecheck.run_port(build, build / "out", "us1", 10, env), 0)
                self.assertEqual(run.call_args.kwargs["env"].get("XG_ENGINE"), env.get("XG_ENGINE"))
                self.assertNotIn("XG_ENGINE", os.environ)
            self.assertEqual(override, {"XG_ENGINE": "enhanced"})


if __name__ == "__main__":
    unittest.main()
