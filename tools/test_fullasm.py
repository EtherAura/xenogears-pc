#!/usr/bin/env python3
"""Host-only regression coverage for fullasm and objdiff config generation."""

import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

import yaml

import fullasm
import objdiff_config
import objdiff_expected


class FullasmTests(unittest.TestCase):
    def test_default_preserves_generated_symbol_paths(self):
        with tempfile.TemporaryDirectory(dir=fullasm.ROOT) as directory:
            root = Path(directory).resolve()
            paths = root / "build/us/splat/sample module.paths.yaml"
            paths.parent.mkdir(parents=True)
            symbols = ["symbols/first.txt", "symbols/second.txt"]
            paths.write_text(
                yaml.safe_dump({"options": {"symbol_addrs_path": symbols}}),
                encoding="utf-8",
            )

            argv = ["fullasm.py", "us", "sample module"]
            command = [
                sys.executable, "-m", "splat", "split",
                "config/splat.common.yaml",
                "config/us/splat.yaml",
                "work/fullasm/us/sample module/paths.yaml",
                "config/us/sample module.yaml",
            ]

            def split(cmd, *, cwd, capture_output, text):
                override = cwd / cmd[6]
                options = yaml.safe_load(override.read_text(encoding="utf-8"))["options"]
                self.assertEqual(options["symbol_addrs_path"], symbols)
                return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

            with (
                patch.object(fullasm, "ROOT", root),
                patch.object(sys, "argv", argv),
                patch.object(fullasm.subprocess, "run", side_effect=split) as run,
                redirect_stdout(io.StringIO()),
            ):
                fullasm.main()

            run.assert_called_once_with(command, cwd=root, capture_output=True, text=True)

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

    def test_jp_preflight_ignores_us_metadata(self):
        with tempfile.TemporaryDirectory(dir=fullasm.ROOT) as directory:
            root = Path(directory).resolve()
            module = "region probe"
            us_paths = root / f"build/us/splat/{module}.paths.yaml"
            us_paths.parent.mkdir(parents=True)
            us_paths.write_text(
                yaml.safe_dump({"options": {
                    "symbol_addrs_path": ["symbols/us_probe.txt"],
                    "region_marker": "us-generated",
                }}),
                encoding="utf-8",
            )
            jp_paths = root / f"build/jp/splat/{module}.paths.yaml"
            argv = ["fullasm.py", "jp", module]
            result = subprocess.CompletedProcess([], 0, stdout="", stderr="")

            with (
                patch.object(fullasm, "ROOT", root),
                patch.object(sys, "argv", argv),
                patch.object(fullasm.subprocess, "run", return_value=result) as run,
                redirect_stdout(io.StringIO()) as stdout,
                self.assertRaises(SystemExit) as raised,
            ):
                fullasm.main()

            run.assert_not_called()
            diagnostic = raised.exception.code
            self.assertIsInstance(diagnostic, str)
            self.assertIn(f"build/jp/splat/{module}.paths.yaml", diagnostic)
            self.assertIn("run tools/configure.py first", diagnostic)
            self.assertNotIn("build/us/", diagnostic)
            self.assertEqual(stdout.getvalue(), "")
            self.assertFalse((root / "work/fullasm/jp").exists())
            self.assertTrue(us_paths.is_file())

            jp_symbols = ["symbols/jp_probe.txt"]
            jp_paths.parent.mkdir(parents=True)
            jp_paths.write_text(
                yaml.safe_dump({"options": {
                    "symbol_addrs_path": jp_symbols,
                    "region_marker": "jp-generated",
                }}),
                encoding="utf-8",
            )
            command = [
                sys.executable, "-m", "splat", "split",
                "config/splat.common.yaml",
                "config/jp/splat.yaml",
                f"work/fullasm/jp/{module}/paths.yaml",
                f"config/jp/{module}.yaml",
            ]
            seen = []

            def split(cmd, *, cwd, capture_output, text):
                seen.append(yaml.safe_load((cwd / cmd[6]).read_text(encoding="utf-8"))["options"])
                return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

            with (
                patch.object(fullasm, "ROOT", root),
                patch.object(sys, "argv", argv),
                patch.object(fullasm.subprocess, "run", side_effect=split) as run,
                redirect_stdout(io.StringIO()) as stdout,
            ):
                fullasm.main()

            run.assert_called_once_with(command, cwd=root, capture_output=True, text=True)
            self.assertEqual(len(seen), 1)
            options = seen[0]
            self.assertEqual(options["region_marker"], "jp-generated")
            self.assertEqual(options["symbol_addrs_path"], jp_symbols)
            self.assertEqual(options["asm_path"], f"work/fullasm/jp/{module}/asm")
            self.assertIs(options["disassemble_all"], True)
            self.assertTrue(us_paths.is_file())
            self.assertFalse((root / "work/fullasm/us").exists())
            self.assertEqual(stdout.getvalue(), f"wrote work/fullasm/jp/{module}/asm\n")


class ObjdiffConfigTests(unittest.TestCase):
    def test_expected_modules_are_region_isolated(self):
        with tempfile.TemporaryDirectory(dir=objdiff_expected.ROOT) as directory:
            root = Path(directory).resolve()
            manifest_only = ("jp_manifest_only", "us_manifest_only")
            for region, regional_name in zip(("jp", "us"), manifest_only):
                config = root / "config" / region
                config.mkdir(parents=True)
                (config / "disc.yaml").write_text(
                    f"files:\n  - name: jp_only\n  - name: us_only\n  - name: {regional_name}\n",
                    encoding="utf-8",
                )

                build = root / "build" / region
                build.mkdir(parents=True)
                for name in manifest_only:
                    (config / f"{name}.yaml").write_text("options: {}\n", encoding="utf-8")
                    (build / f"{name}.map").touch()
                (config / "us_only.yaml").write_text("options: {}\n", encoding="utf-8")
                (build / "jp_only.map").touch()

            (root / "config/jp/jp_only.yaml").write_text("options: {}\n", encoding="utf-8")
            (root / "build/us/us_only.map").touch()

            with patch.object(objdiff_expected, "ROOT", root), redirect_stderr(io.StringIO()):
                self.assertEqual(objdiff_expected.modules("jp"), ["jp_only", "jp_manifest_only"])
                self.assertEqual(objdiff_expected.modules("us"), ["us_only", "us_manifest_only"])

    def test_mixed_expected_objects(self):
        with tempfile.TemporaryDirectory(dir=objdiff_config.ROOT) as directory:
            root = Path(directory).resolve()
            config = root / "config/us"
            config.mkdir(parents=True)
            (config / "disc.yaml").write_text("files:\n  - name: sample\n", encoding="utf-8")
            (config / "sample.yaml").write_text("options: {}\n", encoding="utf-8")

            build = root / "build/us"
            missing = build / "src/sample/missing.c.o"
            complete = build / "src/sample/complete.c.o"
            missing.parent.mkdir(parents=True)
            missing.touch()
            complete.touch()
            object_paths = [path.relative_to(root).as_posix() for path in (missing, complete)]
            (build / "sample.map").write_text(
                "".join(f"LOAD {path}\n" for path in object_paths), encoding="utf-8",
            )
            target = build / "expected" / complete.relative_to(build)
            target.parent.mkdir(parents=True)
            target.touch()

            output = root / "reports/objdiff.json"
            argv = ["objdiff_config.py", "us", "--output", str(output)]
            stdout = io.StringIO()
            with (
                patch.object(objdiff_config, "ROOT", root),
                patch.object(objdiff_expected, "ROOT", root),
                patch.object(sys, "argv", argv),
                redirect_stdout(stdout),
            ):
                modules = objdiff_expected.modules("us")
                self.assertEqual(modules, ["sample"])
                self.assertEqual(list(objdiff_expected.c_objects("us", modules[0])), object_paths)
                self.assertIsNone(objdiff_config.main())

            units = json.loads(output.read_text(encoding="utf-8"))["units"]
            self.assertEqual([unit["name"] for unit in units], ["sample/complete"])
            unit = units[0]
            for key, path in (("base_path", complete), ("target_path", target)):
                with self.subTest(path=key):
                    self.assertFalse(Path(unit[key]).is_absolute())
                    self.assertEqual((output.parent / unit[key]).resolve(), path)
            self.assertEqual(
                stdout.getvalue(),
                f"wrote {output}: 1 units, 1 without an expected object "
                "(run tools/objdiff_expected.py us)\n",
            )

    def test_expected_object_with_missing_base(self):
        with tempfile.TemporaryDirectory(dir=objdiff_config.ROOT) as directory:
            root = Path(directory).resolve()
            config = root / "config/us"
            config.mkdir(parents=True)
            (config / "disc.yaml").write_text(
                "files:\n  - name: fixture_overlay\n", encoding="utf-8",
            )
            (config / "fixture_overlay.yaml").write_text("options: {}\n", encoding="utf-8")

            build = root / "build/us"
            ready = Path("src/fixture_overlay/ready.c.o")
            pending = Path("src/fixture_overlay/pending.c.o")
            (build / ready).parent.mkdir(parents=True)
            (build / ready).touch()
            expected = build / "expected"
            (expected / ready).parent.mkdir(parents=True)
            (expected / ready).touch()
            (expected / pending).touch()
            (build / "fixture_overlay.map").write_text(
                f"LOAD build/us/{ready.as_posix()}\nLOAD build/us/{pending.as_posix()}\n",
                encoding="utf-8",
            )

            output = root / "reports/objdiff.json"
            argv = ["objdiff_config.py", "us", "--output", str(output)]
            stdout = io.StringIO()
            with (
                patch.object(objdiff_config, "ROOT", root),
                patch.object(objdiff_expected, "ROOT", root),
                patch.object(sys, "argv", argv),
                redirect_stdout(stdout),
            ):
                objdiff_config.main()

            units = json.loads(output.read_text(encoding="utf-8"))["units"]
            self.assertCountEqual(
                [unit["name"] for unit in units], ["fixture_overlay/ready", "fixture_overlay/pending"],
            )
            units_by_name = {unit["name"]: unit for unit in units}
            for name, object_path in (("fixture_overlay/ready", ready), ("fixture_overlay/pending", pending)):
                for key, path in (
                    ("base_path", build / object_path),
                    ("target_path", expected / object_path),
                ):
                    with self.subTest(unit=name, field=key):
                        self.assertFalse(Path(units_by_name[name][key]).is_absolute())
                        self.assertEqual((output.parent / units_by_name[name][key]).resolve(), path)
            self.assertFalse((build / pending).exists())
            self.assertEqual(stdout.getvalue(), f"wrote {output}: 2 units\n")

    def test_same_basename_objects_are_paired_by_overlay(self):
        with tempfile.TemporaryDirectory(dir=objdiff_config.ROOT) as directory:
            root = Path(directory).resolve()
            overlays = ("overlay_alpha", "overlay_beta")
            config = root / "config/us"
            config.mkdir(parents=True)
            (config / "disc.yaml").write_text(
                "files:\n  - name: overlay_alpha\n  - name: overlay_beta\n",
                encoding="utf-8",
            )

            build = root / "build/us"
            for overlay in overlays:
                (config / f"{overlay}.yaml").write_text("options: {}\n", encoding="utf-8")
                object_path = Path("src") / overlay / "shared.c.o"
                for path in (build / object_path, build / "expected" / object_path):
                    path.parent.mkdir(parents=True)
                    path.touch()
                (build / f"{overlay}.map").write_text(
                    f"LOAD build/us/{object_path.as_posix()}\n", encoding="utf-8",
                )

            output = root / "reports/objdiff.json"
            argv = ["objdiff_config.py", "us", "--output", str(output)]
            with (
                patch.object(objdiff_config, "ROOT", root),
                patch.object(objdiff_expected, "ROOT", root),
                patch.object(sys, "argv", argv),
                redirect_stdout(io.StringIO()),
            ):
                objdiff_config.main()

            units = json.loads(output.read_text(encoding="utf-8"))["units"]
            self.assertCountEqual(
                [unit["name"] for unit in units], [f"{overlay}/shared" for overlay in overlays],
            )
            units_by_name = {unit["name"]: unit for unit in units}
            for overlay in overlays:
                unit = units_by_name[f"{overlay}/shared"]
                object_path = Path("src") / overlay / "shared.c.o"
                for key, path in (
                    ("base_path", build / object_path),
                    ("target_path", build / "expected" / object_path),
                ):
                    with self.subTest(overlay=overlay, field=key):
                        self.assertFalse(Path(unit[key]).is_absolute())
                        self.assertEqual((output.parent / unit[key]).resolve(), path)

    def test_unit_metadata_source_path_and_progress_category(self):
        with tempfile.TemporaryDirectory(dir=objdiff_config.ROOT) as directory:
            root = Path(directory).resolve()
            # disc.yaml order is deliberately not sorted order
            modules = ("zeta_module", "alpha_module")
            files = {"zeta_module": "zfile", "alpha_module": "afile"}
            config = root / "config/us"
            config.mkdir(parents=True)
            (config / "disc.yaml").write_text(
                "files:\n" + "".join(f"  - name: {module}\n" for module in modules),
                encoding="utf-8",
            )

            build = root / "build/us"
            for module in modules:
                (config / f"{module}.yaml").write_text("options: {}\n", encoding="utf-8")
                object_path = Path("src") / module / f"{files[module]}.c.o"
                for path in (build / object_path, build / "expected" / object_path):
                    path.parent.mkdir(parents=True)
                    path.touch()
                (build / f"{module}.map").write_text(
                    f"LOAD build/us/{object_path.as_posix()}\n", encoding="utf-8",
                )

            output = root / "reports/objdiff.json"
            argv = ["objdiff_config.py", "us", "--output", str(output)]
            with (
                patch.object(objdiff_config, "ROOT", root),
                patch.object(objdiff_expected, "ROOT", root),
                patch.object(sys, "argv", argv),
                redirect_stdout(io.StringIO()),
            ):
                objdiff_config.main()

            config_json = json.loads(output.read_text(encoding="utf-8"))
            units = config_json["units"]
            self.assertEqual(len(units), len(modules))
            category_ids = [category["id"] for category in config_json["progress_categories"]]
            self.assertEqual(category_ids, list(modules))
            self.assertNotEqual(category_ids, sorted(category_ids))

            # identify each unit by its base object, not by its metadata
            units_by_base = {
                (output.parent / unit["base_path"]).resolve(): unit for unit in units
            }
            for module in modules:
                base = build / "src" / module / f"{files[module]}.c.o"
                self.assertIn(base, units_by_base)
                metadata = units_by_base[base]["metadata"]
                with self.subTest(module=module, field="source_path"):
                    source_path = metadata["source_path"]
                    self.assertFalse(Path(source_path).is_absolute())
                    self.assertEqual(
                        (output.parent / source_path).resolve(),
                        root / "src" / module / f"{files[module]}.c",
                    )
                with self.subTest(module=module, field="progress_categories"):
                    self.assertEqual(metadata["progress_categories"], [module])
                    for category in metadata["progress_categories"]:
                        self.assertIn(category, category_ids)

    def test_us_report_excludes_jp_and_unlinked_units(self):
        with tempfile.TemporaryDirectory(dir=objdiff_config.ROOT) as directory:
            root = Path(directory).resolve()
            for region in ("us", "jp"):
                config = root / "config" / region
                config.mkdir(parents=True)
                (config / "disc.yaml").write_text(
                    "files:\n  - name: shared\n  - name: idle\n", encoding="utf-8",
                )
                for module in ("shared", "idle"):
                    (config / f"{module}.yaml").write_text("options: {}\n", encoding="utf-8")

            us_build = root / "build/us"
            jp_build = root / "build/jp"
            inscope = Path("src/shared/inscope.c.o")
            jponly = Path("src/shared/jponly.c.o")
            stale = Path("src/idle/stale.c.o")
            for path in (
                us_build / inscope,
                us_build / "expected" / inscope,
                jp_build / jponly,
                jp_build / "expected" / jponly,
                us_build / stale,
                us_build / "expected" / stale,
            ):
                path.parent.mkdir(parents=True, exist_ok=True)
                path.touch()
            (us_build / "shared.map").write_text(
                f"LOAD build/us/{inscope.as_posix()}\n", encoding="utf-8",
            )
            (jp_build / "shared.map").write_text(
                f"LOAD build/jp/{jponly.as_posix()}\n", encoding="utf-8",
            )
            self.assertFalse((us_build / "idle.map").exists())

            output = root / "reports/objdiff.json"
            argv = ["objdiff_config.py", "us", "--output", str(output)]
            stdout = io.StringIO()
            with (
                patch.object(objdiff_config, "ROOT", root),
                patch.object(objdiff_expected, "ROOT", root),
                patch.object(sys, "argv", argv),
                redirect_stdout(stdout),
                redirect_stderr(io.StringIO()),
            ):
                self.assertIsNone(objdiff_config.main())

            config = json.loads(output.read_text(encoding="utf-8"))
            units = config["units"]
            self.assertEqual([unit["name"] for unit in units], ["shared/inscope"])
            unit = units[0]
            for key, path in (
                ("base_path", us_build / inscope),
                ("target_path", us_build / "expected" / inscope),
            ):
                with self.subTest(field=key):
                    self.assertEqual((output.parent / unit[key]).resolve(), path)
            for unit in units:
                for text in (unit["name"], unit["base_path"], unit["target_path"]):
                    for forbidden in ("jponly", "stale", "build/jp"):
                        with self.subTest(text=text, forbidden=forbidden):
                            self.assertNotIn(forbidden, text)
            self.assertEqual(
                [category["id"] for category in config["progress_categories"]], ["shared"],
            )
            self.assertEqual(stdout.getvalue(), f"wrote {output}: 1 units\n")

    def test_build_base_and_report_options_for_root_and_nested_output(self):
        with tempfile.TemporaryDirectory(dir=objdiff_config.ROOT) as directory:
            root = Path(directory).resolve()
            config = root / "config/us"
            config.mkdir(parents=True)
            (config / "disc.yaml").write_text("files:\n  - name: probe_module\n", encoding="utf-8")
            (config / "probe_module.yaml").write_text("options: {}\n", encoding="utf-8")

            build = root / "build/us"
            object_path = Path("src/probe_module/probe_file.c.o")
            for path in (build / object_path, build / "expected" / object_path):
                path.parent.mkdir(parents=True)
                path.touch()
            (build / "probe_module.map").write_text(
                f"LOAD build/us/{object_path.as_posix()}\n", encoding="utf-8",
            )

            root_output = root / "objdiff.json"
            nested_output = root / "reports/objdiff.json"
            runs = (
                ("root", ["objdiff_config.py", "us"], root_output, nested_output),
                ("nested", ["objdiff_config.py", "us", "--output", str(nested_output)],
                 nested_output, None),
            )
            reports = {}
            for label, argv, output, absent in runs:
                with (
                    patch.object(objdiff_config, "ROOT", root),
                    patch.object(objdiff_expected, "ROOT", root),
                    patch.object(sys, "argv", list(argv)),
                    redirect_stdout(io.StringIO()) as stdout,
                ):
                    self.assertIsNone(objdiff_config.main())
                self.assertTrue(output.is_file(), label)
                if absent is not None:
                    self.assertFalse(absent.exists(), label)
                self.assertEqual(stdout.getvalue(), f"wrote {output}: 1 units\n")
                reports[label] = json.loads(output.read_text(encoding="utf-8"))

            # the GUI may run ninja only from the repo root, where build.ninja lives
            self.assertIs(reports["root"]["build_base"], True)
            self.assertIs(reports["nested"]["build_base"], False)
            for label, report in reports.items():
                with self.subTest(report=label):
                    self.assertEqual(report["custom_make"], "ninja")
                    self.assertIs(report["build_target"], False)
                    self.assertEqual(report["min_version"], "3.0.0")
                    # without name_address, objdiff-cli reports ignore relocation targets
                    self.assertEqual(
                        report["options"],
                        {"functionRelocDiffs": "name_address", "mips.instrCategory": "r3000gte"},
                    )
            self.assertEqual(
                [unit["base_path"] for unit in reports["root"]["units"]],
                ["build/us/src/probe_module/probe_file.c.o"],
            )

    def test_expected_override_sets_target_path(self):
        with tempfile.TemporaryDirectory(dir=objdiff_config.ROOT) as directory:
            root = Path(directory).resolve()
            config = root / "config/us"
            config.mkdir(parents=True)
            (config / "disc.yaml").write_text("files:\n  - name: alt_module\n", encoding="utf-8")
            (config / "alt_module.yaml").write_text("options: {}\n", encoding="utf-8")

            build = root / "build/us"
            object_path = Path("src/alt_module/alt_file.c.o")
            (build / object_path).parent.mkdir(parents=True)
            (build / object_path).touch()
            (build / "expected").mkdir()
            alternate = root / "alt_expected" / object_path
            alternate.parent.mkdir(parents=True)
            alternate.touch()
            (build / "alt_module.map").write_text(
                f"LOAD build/us/{object_path.as_posix()}\n", encoding="utf-8",
            )

            # relative --expected and --output are taken from the working directory
            output = Path("reports/objdiff.json")
            runs = (
                ("override", ["--expected", "alt_expected"], 1, ""),
                ("default", [], 0, ", 1 without an expected object "
                 "(run tools/objdiff_expected.py us)"),
            )
            previous = Path.cwd()
            os.chdir(root)
            try:
                for label, extra, count, tail in runs:
                    argv = ["objdiff_config.py", "us", *extra, "--output", str(output)]
                    with (
                        self.subTest(run=label),
                        patch.object(objdiff_config, "ROOT", root),
                        patch.object(objdiff_expected, "ROOT", root),
                        patch.object(sys, "argv", argv),
                        redirect_stdout(io.StringIO()) as stdout,
                    ):
                        self.assertIsNone(objdiff_config.main())
                        units = json.loads((root / output).read_text(encoding="utf-8"))["units"]
                        self.assertEqual(len(units), count)
                        self.assertEqual(stdout.getvalue(), f"wrote {output}: {count} units{tail}\n")
                        if label == "override":
                            unit = units[0]
                            self.assertEqual(unit["name"], "alt_module/alt_file")
                            self.assertFalse(Path(unit["target_path"]).is_absolute())
                            self.assertEqual(
                                unit["target_path"], "../alt_expected/src/alt_module/alt_file.c.o",
                            )
                            self.assertEqual((root / output.parent / unit["target_path"]).resolve(),
                                             alternate)
                            self.assertEqual((root / output.parent / unit["base_path"]).resolve(),
                                             build / object_path)
            finally:
                os.chdir(previous)
            self.assertEqual(list((build / "expected").iterdir()), [])


if __name__ == "__main__":
    unittest.main()
