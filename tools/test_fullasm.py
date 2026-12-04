#!/usr/bin/env python3
"""Host-only regression coverage for fullasm's CLI."""

import io
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

import yaml

import fullasm


class FullasmTests(unittest.TestCase):
    def test_explicit_output_and_symbol_paths_with_spaces(self):
        with tempfile.TemporaryDirectory(dir=fullasm.ROOT) as directory:
            root = Path(directory).resolve()
            paths = root / "build/us/splat/sample module.paths.yaml"
            paths.parent.mkdir(parents=True)
            paths.write_text("options: {}\n", encoding="utf-8")

            symbols = ["symbols/first names.txt", "symbols/second names.txt"]
            argv = [
                "fullasm.py", "us", "sample module", "--out", "spaced output",
                "--symbols", str(root / symbols[0]), str(root / symbols[1]),
            ]
            command = [
                sys.executable, "-m", "splat", "split",
                "config/splat.common.yaml",
                "config/us/splat.yaml",
                "work/fullasm/us/spaced output/paths.yaml",
                "config/us/sample module.yaml",
            ]
            result = subprocess.CompletedProcess(command, 0, stdout="", stderr="")
            stdout = io.StringIO()
            with (
                patch.object(fullasm, "ROOT", root),
                patch.object(sys, "argv", argv),
                patch.object(fullasm.subprocess, "run", return_value=result) as run,
                redirect_stdout(stdout),
            ):
                fullasm.main()

            run.assert_called_once_with(command, cwd=root, capture_output=True, text=True)
            output = "work/fullasm/us/spaced output"
            override = root / output / "paths.yaml"
            options = yaml.safe_load(override.read_text(encoding="utf-8"))["options"]
            expected_paths = {
                "asm_path": "asm",
                "src_path": "src",
                "build_path": "build",
                "ld_script_path": "sample module.ld",
                "undefined_funcs_auto_path": "undefined_funcs.txt",
                "undefined_syms_auto_path": "undefined_syms.txt",
                "cache_path": "splat.cache",
                "elf_path": "sample module.elf",
            }
            for key, filename in expected_paths.items():
                with self.subTest(option=key):
                    self.assertEqual(options[key], f"{output}/{filename}")
            self.assertIs(options["disassemble_all"], True)
            self.assertEqual(options["symbol_addrs_path"], symbols)
            self.assertFalse((root / "work/fullasm/us/sample module").exists())
            self.assertEqual(stdout.getvalue(), f"wrote {output}/asm\n")

    def test_nonzero_split_reports_diagnostic(self):
        with tempfile.TemporaryDirectory(dir=fullasm.ROOT) as directory:
            root = Path(directory).resolve()
            paths = root / "build/us/splat/sample module.paths.yaml"
            paths.parent.mkdir(parents=True)
            paths.write_text("options: {}\n", encoding="utf-8")

            argv = ["fullasm.py", "us", "sample module"]
            command = [
                sys.executable, "-m", "splat", "split",
                "config/splat.common.yaml",
                "config/us/splat.yaml",
                "work/fullasm/us/sample module/paths.yaml",
                "config/us/sample module.yaml",
            ]
            result = subprocess.CompletedProcess(
                command, 7, stdout="synthetic split stdout\n", stderr="synthetic split stderr\n",
            )
            stdout = io.StringIO()
            with (
                patch.object(fullasm, "ROOT", root),
                patch.object(sys, "argv", argv),
                patch.object(fullasm.subprocess, "run", return_value=result) as run,
                redirect_stdout(stdout),
                self.assertRaises(SystemExit) as raised,
            ):
                fullasm.main()

            run.assert_called_once_with(command, cwd=root, capture_output=True, text=True)
            diagnostic = raised.exception.code
            self.assertIsInstance(diagnostic, str)
            self.assertIn("synthetic split stdout", diagnostic)
            self.assertIn("synthetic split stderr", diagnostic)
            self.assertEqual(stdout.getvalue(), "")


if __name__ == "__main__":
    unittest.main()
