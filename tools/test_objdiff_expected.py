#!/usr/bin/env python3
"""Exercise expected-object assembly's fullasm failure boundary on the host."""

import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import objdiff_expected


class ObjdiffExpectedTests(unittest.TestCase):
    def test_fullasm_failure_stops_before_build(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory(dir="."))).resolve()
        out = root / "expected"
        command = [sys.executable, str(root / "tools/fullasm.py"), "us", "synthetic",
                   "--out", str(out / "asm/synthetic")]
        failure = subprocess.CompletedProcess(command, returncode=7)

        def run_fullasm(args, *, check=False, **kwargs):
            self.assertEqual(args, command)
            if check:
                failure.check_returncode()
            return failure

        # If the failure is ignored, construction can finish and main has work to build.
        splat = root / "build/us/splat"
        splat.mkdir(parents=True)
        (splat / "synthetic.paths.yaml").write_text(
            "options:\n  target_path: synthetic.img\n  symbol_addrs_path: []\n",
            encoding="utf-8",
        )
        (root / "synthetic.img").touch()
        (root / "config").mkdir()
        (root / "config/handwritten.yaml").write_text("{}\n", encoding="utf-8")
        objects = {"build/us/src/synthetic/sample.c.o": [(".text", 0, 4)]}

        with (
            mock.patch.object(objdiff_expected, "ROOT", root),
            mock.patch.object(sys, "argv", ["objdiff_expected.py", "us", "synthetic", "--out", str(out)]),
            mock.patch.object(subprocess, "run", side_effect=run_fullasm) as run,
            mock.patch.object(objdiff_expected, "asm_parts", return_value=[]),
            mock.patch.object(objdiff_expected, "Elf", return_value=mock.Mock(symbols=[])),
            mock.patch.object(objdiff_expected, "c_objects", return_value=objects),
            mock.patch.object(objdiff_expected.Module, "build", return_value=None) as build,
        ):
            self.addCleanup(build.assert_not_called)
            with self.assertRaises(subprocess.CalledProcessError) as raised:
                objdiff_expected.main()

        run.assert_called_once()
        self.assertEqual(raised.exception.cmd, command)
        self.assertEqual(raised.exception.returncode, failure.returncode)

    def test_success_assembles_fresh_fullasm_output_into_out(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory(dir="."))).resolve()
        out = root / "requested"
        asm_out = out / "asm/synthetic"
        fullasm = [sys.executable, str(root / "tools/fullasm.py"), "us", "synthetic", "--out", str(asm_out)]
        target = out / "src/synthetic/sample.c.o"
        source = out / "src/synthetic/sample.c.s"
        function = "asm/nonmatchings/sample/func_80010000.s"

        def asm_text(marker):
            return (f"glabel func_80010000\n"
                    f"    /* 1000 80010000 00000000 */  nop /* {marker} */\n")

        # Stale disassembly in the default trees, at the same address: must not be read.
        for stale in (root / "work/fullasm/us/synthetic", root / "build/us/expected/asm/synthetic"):
            (stale / function).parent.mkdir(parents=True)
            (stale / function).write_text(asm_text("STALE"), encoding="utf-8")
        stale_s = root / "build/us/expected/src/synthetic/sample.c.s"
        stale_s.parent.mkdir(parents=True)
        stale_s.write_text(asm_text("STALE"), encoding="utf-8")

        splat = root / "build/us/splat"
        splat.mkdir(parents=True)
        (splat / "synthetic.paths.yaml").write_text(
            "options:\n  target_path: synthetic.img\n  symbol_addrs_path: []\n",
            encoding="utf-8",
        )
        (root / "synthetic.img").write_bytes(bytes(0x1004))
        (root / "config").mkdir()
        (root / "config/handwritten.yaml").write_text("{}\n", encoding="utf-8")
        objects = {"build/us/src/synthetic/sample.c.o": [(".text", 0x80010000, 4)]}

        calls = {"fullasm": [], "as": []}
        assembled = []

        def run(args, **kwargs):
            if args[1:2] == [str(root / "tools/fullasm.py")]:
                calls["fullasm"].append(args)
                self.assertTrue(kwargs.get("check"))
                dest = Path(args[args.index("--out") + 1])
                (dest / function).parent.mkdir(parents=True, exist_ok=True)
                (dest / function).write_text(asm_text("FRESH"), encoding="utf-8")
                return subprocess.CompletedProcess(args, returncode=0)
            self.assertEqual(args[0], objdiff_expected.AS[0])
            calls["as"].append(list(args))
            assembled.append(Path(args[-1]).read_text(encoding="utf-8"))
            Path(args[args.index("-o") + 1]).write_bytes(b"synthetic object")
            return subprocess.CompletedProcess(args, returncode=0, stdout="", stderr="")

        c_object = mock.Mock(sizes={".text": 4}, globals=set(), data={}, relocs={})
        with (
            mock.patch.object(objdiff_expected, "ROOT", root),
            mock.patch.object(sys, "argv", ["objdiff_expected.py", "us", "synthetic", "--out", str(out)]),
            mock.patch.object(subprocess, "run", side_effect=run),
            mock.patch.object(objdiff_expected, "Elf", return_value=mock.Mock(symbols=[], sizes={".text": 4})),
            mock.patch.object(objdiff_expected, "CObject", return_value=c_object),
            mock.patch.object(objdiff_expected, "c_objects", return_value=objects),
        ):
            with self.assertRaises(SystemExit) as exited:
                objdiff_expected.main()

        self.assertEqual(exited.exception.code, 0)
        self.assertEqual(calls["fullasm"], [fullasm])
        self.assertTrue(Path(calls["fullasm"][0][-1]).is_absolute())
        self.assertEqual(len(calls["as"]), 1)
        argv = calls["as"][0]
        self.assertEqual(argv[-3:], ["-o", str(target), str(source)])
        self.assertEqual(len(assembled), 1)
        self.assertIn("FRESH", assembled[0])
        self.assertNotIn("STALE", assembled[0])
        self.assertTrue(target.is_file())
        self.assertEqual(stale_s.read_text(encoding="utf-8"), asm_text("STALE"))


if __name__ == "__main__":
    unittest.main()
