"""Engine selection at statecheck's child-process boundary."""

import argparse
from contextlib import redirect_stdout
import io
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import statecheck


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
