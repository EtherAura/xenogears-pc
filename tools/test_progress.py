"""Host regression tests for the decompilation progress CLI."""

import io
import json
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from subprocess import CalledProcessError, CompletedProcess
from unittest.mock import call, patch

import progress


class ProgressTests(unittest.TestCase):
    def test_missing_build_directory(self):
        with tempfile.TemporaryDirectory(dir=".") as scratch:
            root = Path(scratch)
            config = root / "config"
            config.mkdir()
            (config / "handwritten.yaml").write_text("{}\n", encoding="utf-8")

            stdout = io.StringIO()
            with patch.object(progress, "ROOT", root), patch.object(
                sys, "argv", ["progress.py", "--json"]
            ), redirect_stdout(stdout):
                self.assertEqual(progress.main(), 0)

            self.assertEqual(json.loads(stdout.getvalue()), {})
            self.assertFalse((root / "build").exists())

    def test_single_region_json(self):
        with tempfile.TemporaryDirectory(dir=".") as scratch:
            root = Path(scratch)
            config = root / "config"
            config.mkdir()
            (config / "handwritten.yaml").write_text("{}\n", encoding="utf-8")

            us_elf = root / "build/us/alpha.elf"
            jp_elf = root / "build/jp/alpha.elf"
            symbols = {
                us_elf: "1: 00000000 16 FUNC GLOBAL DEFAULT 1 us_func\n",
                jp_elf: "1: 00000000 12 FUNC GLOBAL DEFAULT 1 jp_func\n",
            }
            for elf in symbols:
                elf.parent.mkdir(parents=True)
                elf.touch()
                elf.with_suffix(".ok").touch()

            def readelf(args, **kwargs):
                return CompletedProcess(args, 0, stdout=symbols[Path(args[-1])])

            stdout = io.StringIO()
            with patch.object(progress, "ROOT", root), patch.object(
                sys, "argv", ["progress.py", "jp", "--json"]
            ), patch.object(
                progress.subprocess, "run", side_effect=readelf
            ) as run, redirect_stdout(stdout):
                self.assertEqual(progress.main(), 0)

            report = json.loads(stdout.getvalue())
            self.assertEqual(set(report), {"jp"})
            self.assertIs(report["jp"]["alpha"]["verified"], True)
            self.assertEqual(report["jp"]["alpha"]["code"], 12)
            run.assert_called_once_with(
                [str(progress.READELF), "-sW", str(jp_elf)],
                capture_output=True, text=True, check=True,
            )

    def test_default_json_mixed_verification(self):
        with tempfile.TemporaryDirectory(dir=".") as scratch:
            root = Path(scratch)
            config = root / "config"
            config.mkdir()
            (config / "handwritten.yaml").write_text("{}\n", encoding="utf-8")

            us_elf = root / "build/us/alpha.elf"
            jp_elf = root / "build/jp/alpha.elf"
            for elf in (us_elf, jp_elf):
                elf.parent.mkdir(parents=True)
                elf.touch()
            us_elf.with_suffix(".ok").touch()

            symbols = {us_elf: "1: 00000000 16 FUNC GLOBAL DEFAULT 1 us_func\n"}

            def readelf(args, **kwargs):
                return CompletedProcess(args, 0, stdout=symbols[Path(args[-1])])

            stdout = io.StringIO()
            with patch.object(progress, "ROOT", root), patch.object(
                sys, "argv", ["progress.py", "--json"]
            ), patch.object(
                progress.subprocess, "run", side_effect=readelf
            ) as run, redirect_stdout(stdout):
                self.assertEqual(progress.main(), 0)

            report = json.loads(stdout.getvalue())
            self.assertEqual(set(report), {"us", "jp"})
            self.assertEqual(set(report["us"]), {"alpha"})
            us_module = report["us"]["alpha"]
            self.assertIs(us_module["verified"], True)
            self.assertEqual(us_module["code"], 16)
            self.assertEqual(us_module["code_matched"], 16)
            self.assertEqual(report["jp"], {"alpha": {"verified": False}})
            self.assertIs(report["jp"]["alpha"]["verified"], False)
            run.assert_called_once_with(
                [str(progress.READELF), "-sW", str(us_elf)],
                capture_output=True, text=True, check=True,
            )

    def test_default_discovery_ignores_markers_without_elf(self):
        with tempfile.TemporaryDirectory(dir=".") as scratch:
            root = Path(scratch)
            config = root / "config"
            config.mkdir()
            (config / "handwritten.yaml").write_text("{}\n", encoding="utf-8")

            us_elf = root / "build/us/alpha.elf"
            us_elf.parent.mkdir(parents=True)
            us_elf.touch()
            us_elf.with_suffix(".ok").touch()
            (root / "build/us/orphan.ok").touch()
            jp_ok = root / "build/jp/alpha.ok"
            jp_ok.parent.mkdir(parents=True)
            jp_ok.touch()
            (root / "build/empty").mkdir()

            def readelf(args, **kwargs):
                self.assertEqual(Path(args[-1]), us_elf)
                return CompletedProcess(
                    args, 0, stdout="1: 00000000 16 FUNC GLOBAL DEFAULT 1 us_func\n"
                )

            stdout = io.StringIO()
            with patch.object(progress, "ROOT", root), patch.object(
                sys, "argv", ["progress.py", "--json"]
            ), patch.object(
                progress.subprocess, "run", side_effect=readelf
            ) as run, redirect_stdout(stdout):
                self.assertEqual(progress.main(), 0)

            report = json.loads(stdout.getvalue())
            self.assertEqual(set(report), {"us"})
            self.assertEqual(set(report["us"]), {"alpha"})
            self.assertIs(report["us"]["alpha"]["verified"], True)
            self.assertEqual(report["us"]["alpha"]["code"], 16)
            run.assert_called_once_with(
                [str(progress.READELF), "-sW", str(us_elf)],
                capture_output=True, text=True, check=True,
            )

    def test_verified_module_excludes_external_functions(self):
        with tempfile.TemporaryDirectory(dir=".") as scratch:
            root = Path(scratch)
            config = root / "config"
            config.mkdir()
            (config / "handwritten.yaml").write_text("{}\n", encoding="utf-8")

            elf = root / "build/us/symbol_sections.elf"
            elf.parent.mkdir(parents=True)
            elf.touch()
            elf.with_suffix(".ok").touch()
            readelf_argv = [str(progress.READELF), "-sW", str(elf)]
            symbols = (
                "1: 00000000 16 FUNC GLOBAL DEFAULT   1 defined_func\n"
                "2: 00000000  8 FUNC GLOBAL DEFAULT ABS absolute_func\n"
                "3: 00000000  0 FUNC GLOBAL DEFAULT UND undefined_func\n"
            )

            stdout = io.StringIO()
            with patch.object(progress, "ROOT", root), patch.object(
                sys, "argv", ["progress.py", "us", "--json"]
            ), patch.object(
                progress.subprocess, "run",
                return_value=CompletedProcess(readelf_argv, 0, stdout=symbols),
            ) as run, redirect_stdout(stdout):
                self.assertEqual(progress.main(), 0)

            run.assert_called_once_with(
                readelf_argv, capture_output=True, text=True, check=True,
            )
            module = json.loads(stdout.getvalue())["us"]["symbol_sections"]
            self.assertIs(module["verified"], True)
            self.assertEqual(module["functions"], 1)
            self.assertEqual(module["functions_matched"], 1)
            self.assertEqual(module["code"], 16)
            self.assertEqual(module["code_matched"], 16)

    def test_verified_module_readelf_failure_and_empty_output(self):
        with tempfile.TemporaryDirectory(dir=".") as scratch:
            root = Path(scratch)
            config = root / "config"
            config.mkdir()
            (config / "handwritten.yaml").write_text("{}\n", encoding="utf-8")

            elf = root / "build/us/empty_symbols.elf"
            elf.parent.mkdir(parents=True)
            elf.touch()
            elf.with_suffix(".ok").touch()
            readelf_argv = [str(progress.READELF), "-sW", str(elf)]
            failure = CalledProcessError(1, readelf_argv, output="")

            with patch.object(progress, "ROOT", root), patch.object(
                sys, "argv", ["progress.py", "us", "--json"]
            ):
                stdout = io.StringIO()
                with patch.object(
                    progress.subprocess, "run", side_effect=failure
                ) as run, redirect_stdout(stdout), self.assertRaises(
                    CalledProcessError
                ) as raised:
                    progress.main()

                self.assertIs(raised.exception, failure)
                self.assertEqual(stdout.getvalue(), "")
                run.assert_called_once_with(
                    readelf_argv, capture_output=True, text=True, check=True,
                )

                stdout = io.StringIO()
                with patch.object(
                    progress.subprocess, "run",
                    return_value=CompletedProcess(readelf_argv, 0, stdout=""),
                ) as run, redirect_stdout(stdout):
                    self.assertEqual(progress.main(), 0)

                run.assert_called_once_with(
                    readelf_argv, capture_output=True, text=True, check=True,
                )
                module = json.loads(stdout.getvalue())["us"]["empty_symbols"]
                self.assertIs(module.pop("verified"), True)
                self.assertEqual(
                    module,
                    {
                        "functions": 0,
                        "functions_matched": 0,
                        "code": 0,
                        "code_matched": 0,
                        "data": 0,
                        "data_matched": 0,
                        "functions_handwritten": 0,
                        "code_handwritten": 0,
                    },
                )

    def test_verified_region_totals(self):
        with tempfile.TemporaryDirectory(dir=".") as scratch:
            root = Path(scratch)
            config = root / "config"
            config.mkdir()
            (config / "handwritten.yaml").write_text(
                "alpha:\n  - names: [handwritten_func]\n", encoding="utf-8"
            )

            symbols = {
                root / "build/us/alpha.elf": (
                    "1: 00000000 16 FUNC   GLOBAL DEFAULT 1 c_func\n"
                    "2: 00000010  8 FUNC   GLOBAL DEFAULT 1 handwritten_func\n"
                    "3: 00000010  0 NOTYPE GLOBAL DEFAULT 1 handwritten_func.NON_MATCHING\n"
                    "4: 00000018  8 FUNC   GLOBAL DEFAULT 1 asm_func\n"
                    "5: 00000018  0 NOTYPE GLOBAL DEFAULT 1 asm_func.NON_MATCHING\n"
                    "6: 00000020 32 OBJECT GLOBAL DEFAULT 2 data_object\n"
                ),
                root / "build/us/beta.elf": (
                    "1: 00000000 8 FUNC GLOBAL DEFAULT 1 c_func\n"
                ),
                root / "build/jp/alpha.elf": (
                    "1: 00000000  4 FUNC   GLOBAL DEFAULT 1 c_func\n"
                    "2: 00000004 12 FUNC   GLOBAL DEFAULT 1 asm_func\n"
                    "3: 00000004  0 NOTYPE GLOBAL DEFAULT 1 asm_func.NON_MATCHING\n"
                ),
            }
            for elf in symbols:
                elf.parent.mkdir(parents=True, exist_ok=True)
                elf.touch()
                elf.with_suffix(".ok").touch()
            (root / "build/jp/unverified.elf").touch()

            def readelf(args, **kwargs):
                return CompletedProcess(args, 0, stdout=symbols[Path(args[-1])])

            stdout = io.StringIO()
            with patch.object(progress, "ROOT", root), patch.object(
                sys, "argv", ["progress.py", "us", "jp"]
            ), patch.object(
                progress.subprocess, "run", side_effect=readelf
            ) as run, redirect_stdout(stdout), redirect_stderr(io.StringIO()):
                self.assertEqual(progress.main(), 0)

            self.assertEqual(
                run.call_args_list,
                [
                    call(
                        [str(progress.READELF), "-sW", str(elf)],
                        capture_output=True, text=True, check=True,
                    )
                    for elf in symbols
                ],
            )
            region_totals = [
                line.split()
                for line in stdout.getvalue().splitlines()
                if line.startswith(("== ", "TOTAL "))
            ]
            self.assertEqual(
                region_totals,
                [
                    ["==", "us", "=="],
                    ["TOTAL", "2/4", "24/40", "60.00%", "80.00%"],
                    ["==", "jp", "=="],
                    ["TOTAL", "1/2", "4/16", "25.00%", "25.00%"],
                ],
            )

    def test_plain_text_module_rows_sorted_within_region(self):
        with tempfile.TemporaryDirectory(dir=".") as scratch:
            root = Path(scratch)
            config = root / "config"
            config.mkdir()
            (config / "handwritten.yaml").write_text("{}\n", encoding="utf-8")

            region = root / "build/us"
            region.mkdir(parents=True)
            amber = region / "fixture_amber.elf"
            zinc = region / "fixture_zinc.elf"
            for elf in (amber, zinc):
                elf.touch()
                elf.with_suffix(".ok").touch()

            original_glob = Path.glob
            region_lookups = []

            def glob(self, pattern, *args, **kwargs):
                if self == region and pattern == "*.elf":
                    region_lookups.append(pattern)
                    return iter([zinc, amber])
                return original_glob(self, pattern, *args, **kwargs)

            def readelf(args, **kwargs):
                return CompletedProcess(
                    args, 0, stdout="1: 00000000 8 FUNC GLOBAL DEFAULT 1 c_func\n"
                )

            stdout = io.StringIO()
            with patch.object(progress, "ROOT", root), patch.object(
                sys, "argv", ["progress.py", "us"]
            ), patch.object(Path, "glob", glob), patch.object(
                progress.subprocess, "run", side_effect=readelf
            ), redirect_stdout(stdout), redirect_stderr(io.StringIO()):
                self.assertEqual(progress.main(), 0)

            self.assertEqual(region_lookups, ["*.elf"])
            rows = [
                line.split()[0]
                for line in stdout.getvalue().splitlines()
                if line.split()[:1] in (["fixture_amber"], ["fixture_zinc"])
            ]
            self.assertEqual(rows, ["fixture_amber", "fixture_zinc"])

    def test_plain_text_second_verified_readelf_failure(self):
        with tempfile.TemporaryDirectory(dir=".") as scratch:
            root = Path(scratch)
            config = root / "config"
            config.mkdir()
            (config / "handwritten.yaml").write_text("{}\n", encoding="utf-8")

            alpha_elf = root / "build/us/alpha.elf"
            beta_elf = root / "build/us/beta.elf"
            alpha_elf.parent.mkdir(parents=True)
            for elf in (alpha_elf, beta_elf):
                elf.touch()
                elf.with_suffix(".ok").touch()
            beta_argv = [str(progress.READELF), "-sW", str(beta_elf)]
            failure = CalledProcessError(1, beta_argv)

            def readelf(args, **kwargs):
                if Path(args[-1]) == beta_elf:
                    raise failure
                return CompletedProcess(
                    args, 0, stdout="1: 00000000 16 FUNC GLOBAL DEFAULT 1 c_func\n"
                )

            stdout = io.StringIO()
            with patch.object(progress, "ROOT", root), patch.object(
                sys, "argv", ["progress.py", "us"]
            ), patch.object(
                progress.subprocess, "run", side_effect=readelf
            ) as run, redirect_stdout(stdout), redirect_stderr(
                io.StringIO()
            ), self.assertRaises(CalledProcessError) as raised:
                progress.main()

            self.assertIs(raised.exception, failure)
            self.assertEqual(
                run.call_args_list,
                [
                    call(
                        [str(progress.READELF), "-sW", str(alpha_elf)],
                        capture_output=True, text=True, check=True,
                    ),
                    call(
                        [str(progress.READELF), "-sW", str(beta_elf)],
                        capture_output=True, text=True, check=True,
                    ),
                ],
            )
            self.assertFalse(
                [
                    line
                    for line in stdout.getvalue().splitlines()
                    if line.startswith("TOTAL")
                ]
            )


if __name__ == "__main__":
    unittest.main()
