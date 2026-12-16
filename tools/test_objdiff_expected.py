#!/usr/bin/env python3
"""Exercise expected-object assembly on the host."""

import io
import struct
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest import mock

import objdiff_expected


def write_module_config(root):
    config = root / "config/us"
    config.mkdir(parents=True)
    (config / "disc.yaml").write_text(
        "files:\n  - name: synthetic\n  - name: missing_yaml\n", encoding="utf-8",
    )
    (config / "synthetic.yaml").write_text("{}\n", encoding="utf-8")


class ObjdiffExpectedTests(unittest.TestCase):
    def test_lo16_resolves_both_pending_hi16_relocations(self):
        words = struct.pack("<III", 0x3C080000, 0x3C090001, 0x25298000)
        elf = mock.Mock(
            sizes={".text": len(words)},
            symbols=[("", 0, 0, 0, "UND"), ("target", 0, 1, 0, "UND")],
            bytes={".text": words},
            relocs={".text": [
                (0, objdiff_expected.R_MIPS_HI16, 1),
                (4, objdiff_expected.R_MIPS_HI16, 1),
                (8, objdiff_expected.R_MIPS_LO16, 1),
            ]},
        )
        with mock.patch.object(objdiff_expected, "Elf", return_value=elf):
            c_object = objdiff_expected.CObject(
                Path("sample.o"), [(".text", 0x20000, len(words))], {"target": 0x10000},
            )

        # The low immediate contributes -0x8000 to each pending high half.
        # The LO16 itself uses the most recent high half, 0x0001.
        self.assertEqual(c_object.relocs, {
            (".text", 0): ("target - 0x8000", 0x8000),
            (".text", 4): ("target + 0x8000", 0x18000),
            (".text", 8): ("target + 0x8000", 0x18000),
        })

    def test_operand_emits_constants_across_signed_low_carry_boundary(self):
        module = objdiff_expected.Module.__new__(objdiff_expected.Module)
        c_object = mock.Mock(relocs={})

        for address, expected_hi, expected_lo in (
            (0x17FFF, "0x1", "32767"),
            (0x18000, "0x2", "-32768"),
        ):
            with self.subTest(address=hex(address)):
                module.retail = {"target": address}
                hi = objdiff_expected.OPERAND.fullmatch("%hi(target)")
                lo = objdiff_expected.OPERAND.fullmatch("%lo(target)")

                self.assertEqual(module.operand(hi, c_object, (".text", 0), None), expected_hi)
                self.assertEqual(module.operand(lo, c_object, (".text", 4), None), expected_lo)

    def test_invalid_cli_arguments_stop_before_fullasm(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory(dir="."))).resolve()
        write_module_config(root)
        (root / "config/us/unlisted.yaml").write_text("{}\n", encoding="utf-8")

        for args, diagnostic in (
            (["unknown_version"], "unknown version 'unknown_version'"),
            (["us", "synthetic", "unlisted"], "unknown module 'unlisted'"),
            (["us", "synthetic", "missing_yaml"], "unknown module 'missing_yaml'"),
        ):
            with (
                self.subTest(args=args),
                mock.patch.object(objdiff_expected, "ROOT", root),
                mock.patch.object(sys, "argv", ["objdiff_expected.py", *args]),
                mock.patch.object(subprocess, "run") as run,
            ):
                with self.assertRaisesRegex(SystemExit, diagnostic) as exited:
                    objdiff_expected.main()

                self.assertNotEqual(exited.exception.code, 0)
                run.assert_not_called()

    def test_label_addresses_accepts_repeated_label_at_same_address(self):
        part = (".text", 0x80001000, ["glabel repeated", "    /* 80001000 */  nop"])

        self.assertEqual(objdiff_expected.label_addresses([part, part]), {"repeated": 0x80001000})

    def test_label_addresses_reports_repeated_label_at_different_addresses(self):
        parts = [
            (".text", 0x80001000, ["glabel repeated", "    /* 80001000 */  nop"]),
            (".text", 0x80001004, ["glabel repeated", "    /* 80001004 */  nop"]),
        ]

        with self.assertRaisesRegex(SystemExit, r"repeated.*0x80001000.*0x80001004"):
            objdiff_expected.label_addresses(parts)

    def test_section_end_clips_item_and_its_labels(self):
        vram = 0x80001000
        retained = ["glabel kept", "    /* 80001000 */  nop", "endlabel kept", ".size kept, . - kept"]
        separator = ["", ".align 2"]
        excluded = [".type clipped, @function", "glabel clipped", "    /* 80001004 */  nop",
                    "    /* 80001008 */  nop", "endlabel clipped", ".size clipped, . - clipped",
                    ".end clipped"]
        module = objdiff_expected.Module.__new__(objdiff_expected.Module)
        module.parts = [(".text", vram, retained + separator + excluded)]

        self.assertEqual(module.section_lines(".text", vram, 4, fix_end=False), retained + [""])
        self.assertEqual(module.section_lines(".text", vram, 12, fix_end=False),
                         retained + separator + excluded)

    def test_section_end_clips_data_label_and_its_end(self):
        vram = 0x80001000
        retained = ["dlabel kept", "    /* 80001000 */  .word 0", "enddlabel kept"]
        excluded = ["dlabel clipped", "    /* 80001004 */  .word 0", "enddlabel clipped"]
        module = objdiff_expected.Module.__new__(objdiff_expected.Module)
        module.parts = [(".data", vram, retained + excluded)]

        self.assertEqual(module.section_lines(".data", vram, 4, fix_end=False), retained)
        self.assertEqual(module.section_lines(".data", vram, 8, fix_end=False), retained + excluded)

    def test_section_end_preserves_referenced_local_label(self):
        vram = 0x80001000
        retained = ["glabel kept", "    /* 80001000 */  b .Lfar", "    /* 80001004 */  nop"]
        module = objdiff_expected.Module.__new__(objdiff_expected.Module)
        module.parts = [(".text", vram, retained + [".Lfar:", "    /* 80001008 */  nop", "endlabel kept"])]

        self.assertEqual(module.section_lines(".text", vram, 8, fix_end=False),
                         retained + [".Lfar:", "endlabel kept"])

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
        write_module_config(root)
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

    def test_missing_fullasm_directory_only_blocks_nonempty_text(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory(dir="."))).resolve()
        out = root / "expected"
        asm_out = out / "asm/synthetic"
        fullasm = [sys.executable, str(root / "tools/fullasm.py"), "us", "synthetic",
                   "--out", str(asm_out)]
        obj = "build/us/src/synthetic/sample.c.o"
        target = out / "src/synthetic/sample.c.o"
        assembler = [*objdiff_expected.AS, "-o", str(target), str(target.with_suffix(".s"))]

        splat = root / "build/us/splat"
        splat.mkdir(parents=True)
        (splat / "synthetic.paths.yaml").write_text(
            "options:\n  target_path: synthetic.img\n  symbol_addrs_path: []\n",
            encoding="utf-8",
        )
        (root / "synthetic.img").touch()
        write_module_config(root)
        (root / "config/handwritten.yaml").write_text("{}\n", encoding="utf-8")

        for placed, sizes, exit_code in (
            ([(".text", 0x80010000, 4)], {".text": 4}, 1),
            ([], {}, 0),
            ([(".text", 0x80010000, 0)], {}, 0),
        ):
            with self.subTest(placed=placed):
                c_object = mock.Mock(sizes=sizes, globals=set(), data={}, relocs={})
                output = io.StringIO()
                with (
                    mock.patch.object(objdiff_expected, "ROOT", root),
                    mock.patch.object(sys, "argv", ["objdiff_expected.py", "us", "synthetic",
                                                    "--out", str(out)]),
                    mock.patch.object(subprocess, "run", return_value=mock.Mock(returncode=0)) as run,
                    mock.patch.object(objdiff_expected, "Elf", return_value=mock.Mock(symbols=[], sizes={})),
                    mock.patch.object(objdiff_expected, "CObject", return_value=c_object),
                    mock.patch.object(objdiff_expected, "c_objects", return_value={obj: placed}),
                    redirect_stdout(output),
                    self.assertRaises(SystemExit) as exited,
                ):
                    objdiff_expected.main()

                self.assertEqual(exited.exception.code, exit_code)
                expected_calls = [mock.call(fullasm, cwd=root, check=True, stdout=subprocess.DEVNULL)]
                if exit_code:
                    self.assertIn(str(asm_out / "asm"), output.getvalue())
                else:
                    expected_calls.append(mock.call(assembler, cwd=root, capture_output=True, text=True))
                self.assertEqual(run.call_args_list, expected_calls)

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
        write_module_config(root)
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
