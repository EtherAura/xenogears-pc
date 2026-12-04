#!/usr/bin/env python3

import os
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import configure


class SplitCacheTests(unittest.TestCase):
    def test_target_content_change_resplits(self):
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            root = Path(directory)
            config = root / "config"
            module_config = config / "us" / "main.yaml"
            symbols = module_config.parent / "symbols" / "main.txt"
            symbols.parent.mkdir(parents=True)
            symbols.touch()
            module_config.write_text("segments: []\n")
            mod = configure.Module("us", "main", "main.exe", "0" * 40, 0, module_config)
            target = root / "disc" / mod.version / mod.image
            target.parent.mkdir(parents=True)
            target.write_bytes(b"first")
            original = target.stat()

            def fake_split(args, **kwargs):
                script = root / mod.linker_script
                script.parent.mkdir(parents=True, exist_ok=True)
                script.write_text("SECTIONS {}\n")
                return subprocess.CompletedProcess(args, 0, stdout="", stderr="")

            with (
                patch.object(configure, "ROOT", root),
                patch.object(configure, "CONFIG", config),
                patch.object(configure.subprocess, "run", side_effect=fake_split) as run,
            ):
                self.assertEqual(configure.split(mod, force=False), (mod, True, "split"))
                self.assertEqual(run.call_count, 1)
                self.assertEqual(configure.split(mod, force=False), (mod, True, "unchanged"))
                self.assertEqual(run.call_count, 1)

                target.write_bytes(b"other")
                os.utime(target, ns=(original.st_atime_ns, original.st_mtime_ns))
                rewritten = target.stat()
                self.assertEqual(rewritten.st_size, original.st_size)
                self.assertEqual(rewritten.st_mtime_ns, original.st_mtime_ns)

                result = configure.split(mod, force=False)
                self.assertEqual(run.call_count, 2)
                self.assertEqual(result, (mod, True, "split"))


class BssAddressTests(unittest.TestCase):
    def test_already_pinned_script_is_not_rewritten(self):
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            root = Path(directory)
            module_config = root / "main.yaml"
            module_config.write_text(
                "segments:\n"
                "  - name: main\n"
                "    subsegments:\n"
                "      - {type: bss, vram: 0x1234ABCD}\n"
            )
            mod = configure.Module("us", "main", "main.exe", "0" * 40, 0, module_config)
            script = root / mod.linker_script
            script.parent.mkdir(parents=True)
            script.write_text("SECTIONS\n{\n    .main_bss (NOLOAD) : {}\n}\n")
            expected = "SECTIONS\n{\n    .main_bss 0x1234ABCD (NOLOAD) : {}\n}\n"

            with patch.object(configure, "ROOT", root):
                configure.fix_bss_address(mod)
                pinned = script.read_text()
                self.assertEqual(pinned, expected)

                with patch.object(Path, "write_text", autospec=True, side_effect=Path.write_text) as write_text:
                    configure.fix_bss_address(mod)
                self.assertEqual(script.read_text(), pinned)
                write_text.assert_not_called()


class NinjaGraphTests(unittest.TestCase):
    def test_shared_c_region_settings(self):
        versions = ["us", "jp"]
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            root = Path(directory)
            config = root / "config"
            config.mkdir()
            (config / "build.yaml").write_text(
                "default: {cc: cc1-default, cflags: '-G8', maspsx: ''}\n"
                "presets:\n"
                "  - {paths: [shared.c], version: jp, cc: cc1-jp, asG: 0}\n"
            )
            modules = []
            for version in versions:
                module_config = config / version / "main.yaml"
                module_config.parent.mkdir()
                module_config.write_text("segments: []\n")
                mod = configure.Module(version, "main", "main.exe", "0" * 40, 0, module_config)
                modules.append(mod)
                (root / mod.build).mkdir(parents=True)
                script = root / mod.linker_script
                script.parent.mkdir(parents=True)
                script.write_text(f"{mod.build}/src/shared.c.o(.text)\n")

            with patch.object(configure, "ROOT", root), patch.object(configure, "CONFIG", config):
                configure.write_ninja(versions, modules)
            lines = (root / "build.ninja").read_text().splitlines()

        self.assertIn("-DVERSION_$ver", lines[lines.index("rule cpp") + 1].split())
        for version, define, compiler, gflag in (
            ("us", "US", "cc1-default", "-G8"),
            ("jp", "JP", "cc1-jp", "-G0"),
        ):
            with self.subTest(version=version):
                base = f"build/{version}/src/shared.c"
                stamp = f"build/{version}/splat/main.stamp"
                cpp = lines.index(f"build {base}.i: cpp src/shared.c | {stamp}")
                self.assertEqual(lines[cpp + 1], f"  ver = {define}")
                cc1 = lines.index(f"build {base}.s: cc1 {base}.i")
                self.assertEqual(lines[cc1 + 1:cc1 + 3], [f"  cc = {compiler}", "  cflags = -G8"])
                assembler = [i for i, line in enumerate(lines)
                             if line.startswith(f"build {base}.o: maspsx {base}.s | ")]
                self.assertEqual(len(assembler), 1)
                edge = assembler[0]
                self.assertEqual(lines[edge + 2:edge + 4], [
                    f"  gflag = {gflag}",
                    f"  asflags = $asflags -Iasm/{version}",
                ])

    def test_assembler_macro_dependencies(self):
        versions = ["us", "jp"]
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            root = Path(directory)
            config = root / "config"
            config.mkdir()
            (config / "build.yaml").write_text(
                "default: {cc: cc1-test, cflags: '-G0', maspsx: ''}\n"
            )
            modules = []
            for version in versions:
                module_config = config / version / "main.yaml"
                module_config.parent.mkdir()
                module_config.write_text("segments: []\n")
                mod = configure.Module(version, "main", "main.exe", "0" * 40, 0, module_config)
                modules.append(mod)
                (root / mod.build).mkdir(parents=True)
                script = root / mod.linker_script
                script.parent.mkdir(parents=True)
                script.write_text(
                    f"{mod.build}/asm/{version}/direct.s.o(.text)\n"
                    f"{mod.build}/src/shared.c.o(.text)\n"
                )

            with patch.object(configure, "ROOT", root), patch.object(configure, "CONFIG", config):
                configure.write_ninja(versions, modules)
            lines = (root / "build.ninja").read_text().splitlines()

        for version in versions:
            for output, rule in (
                (f"asm/{version}/direct.s.o", "as"),
                ("src/shared.c.o", "maspsx"),
            ):
                with self.subTest(version=version, rule=rule):
                    prefix = f"build build/{version}/{output}: {rule} "
                    edges = [line for line in lines if line.startswith(prefix)]
                    self.assertEqual(len(edges), 1, edges)
                    normal_inputs = edges[0].partition("||")[0]
                    implicit_inputs = normal_inputs.partition("|")[2].split()
                    self.assertIn("include/macro.inc", implicit_inputs)
                    self.assertIn("include/labels.inc", implicit_inputs)
                    self.assertIn("include/gte_macros.inc", implicit_inputs)


if __name__ == "__main__":
    unittest.main()
