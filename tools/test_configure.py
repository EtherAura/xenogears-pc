#!/usr/bin/env python3

import hashlib
import os
import re
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import configure


class SplitCacheTests(unittest.TestCase):
    def test_missing_linker_script_resplits(self):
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
            target.write_bytes(b"synthetic target")
            script = root / mod.linker_script
            stamp = root / mod.build / "splat" / f"{mod.name}.stamp"
            expected = "SECTIONS {}\n"

            def fake_split(args, **kwargs):
                script.parent.mkdir(parents=True, exist_ok=True)
                script.write_text(expected)
                return subprocess.CompletedProcess(args, 0, stdout="", stderr="")

            with (
                patch.object(configure, "ROOT", root),
                patch.object(configure, "CONFIG", config),
                patch.object(configure.subprocess, "run", side_effect=fake_split) as run,
            ):
                self.assertEqual(configure.split(mod, force=False), (mod, True, "split"))
                self.assertEqual(run.call_count, 1)
                original_stamp = stamp.read_bytes()

                self.assertEqual(configure.split(mod, force=False), (mod, True, "unchanged"))
                self.assertEqual(run.call_count, 1)

                script.unlink()
                self.assertFalse(script.exists())
                self.assertEqual(stamp.read_bytes(), original_stamp)

                self.assertEqual(configure.split(mod, force=False), (mod, True, "split"))
                self.assertEqual(run.call_count, 2)
                self.assertEqual(script.read_text(), expected)
                self.assertEqual(stamp.read_bytes(), original_stamp)

    def test_linkfill_source_change_resplits(self):
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            root = Path(directory)
            config = root / "config"
            module_config = config / "us" / "main.yaml"
            symbols = module_config.parent / "symbols" / "main.txt"
            symbols.parent.mkdir(parents=True)
            symbols.touch()
            (config / "splat.common.yaml").write_text(
                "options: {base_path: .., extensions_path: default_extensions}\n"
            )
            (module_config.parent / "splat.yaml").write_text(
                "options: {extensions_path: selected_extensions}\n"
            )
            module_config.write_text(
                "segments:\n  - type: code\n    subsegments:\n      - [0, linkfill]\n"
            )
            extension = root / "selected_extensions" / "linkfill.py"
            extension.parent.mkdir()
            extension.write_text("fill = 1\n")
            mod = configure.Module("us", "main", "main.exe", "0" * 40, 0, module_config)
            target = root / "disc" / mod.version / mod.image
            target.parent.mkdir(parents=True)
            target.write_bytes(b"synthetic target")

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
                self.assertEqual(configure.split(mod, force=False), (mod, True, "unchanged"))
                self.assertEqual(run.call_count, 1)

                original = extension.stat()
                extension.write_text("fill = 2\n")
                os.utime(extension, ns=(original.st_atime_ns, original.st_mtime_ns))
                result = configure.split(mod, force=False)
                self.assertEqual(run.call_count, 2, f"source edit returned {result[2]!r}")
                self.assertEqual(result, (mod, True, "split"))
                self.assertEqual(configure.split(mod, force=False), (mod, True, "unchanged"))
                self.assertEqual(run.call_count, 2)

    def test_failed_force_invalidates_stamp(self):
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
            target.write_bytes(b"synthetic target")
            script = root / mod.linker_script
            assembly = root / "asm" / mod.version / mod.name / "synthetic.s"
            expected = ".text\n"

            def fake_success(args, **kwargs):
                script.parent.mkdir(parents=True, exist_ok=True)
                script.write_text("SECTIONS {}\n")
                assembly.parent.mkdir(parents=True)
                assembly.write_text(expected)
                return subprocess.CompletedProcess(args, 0, stdout="", stderr="")

            def fake_failure(args, **kwargs):
                self.assertFalse(assembly.exists())
                self.assertEqual(script.read_text(), "SECTIONS {}\n")
                return subprocess.CompletedProcess(args, 1, stdout="", stderr="split failed")

            with (
                patch.object(configure, "ROOT", root),
                patch.object(configure, "CONFIG", config),
                patch.object(configure.subprocess, "run", side_effect=fake_success) as run,
            ):
                self.assertEqual(configure.split(mod, force=False), (mod, True, "split"))
                self.assertEqual(assembly.read_text(), expected)
                self.assertEqual(configure.split(mod, force=False), (mod, True, "unchanged"))
                self.assertEqual(run.call_count, 1)

                run.side_effect = fake_failure
                self.assertEqual(configure.split(mod, force=True), (mod, False, "split failed"))
                self.assertEqual(run.call_count, 2)
                self.assertFalse(assembly.exists())

                run.side_effect = fake_success
                result = configure.split(mod, force=False)
                self.assertEqual(run.call_count, 3, f"ordinary retry returned {result[2]!r}")
                self.assertEqual(result, (mod, True, "split"))
                self.assertEqual(assembly.read_text(), expected)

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

    def test_inherited_main_symbols_change_resplits_overlay(self):
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            root = Path(directory)
            config = root / "config"
            module_config = config / "us" / "synthetic_overlay.yaml"
            symbol_dir = module_config.parent / "symbols"
            symbol_dir.mkdir(parents=True)
            own_symbols = symbol_dir / "synthetic_overlay.txt"
            own_symbols.write_text("ovl_func_80100000 = 0x80100000; // type:func\n")
            main_symbols = symbol_dir / "main.txt"
            main_symbols.write_text("func_80010000 = 0x80010000; // type:func\n")
            module_config.write_text("segments: []\n")
            mod = configure.Module(
                "us", "synthetic_overlay", "synthetic_overlay.bin", "0" * 40, 0, module_config
            )
            self.assertNotEqual(mod.name, "main")
            target = root / "disc" / mod.version / mod.image
            target.parent.mkdir(parents=True)
            target.write_bytes(b"synthetic target")
            script = root / mod.linker_script
            paths = root / mod.build / "splat" / f"{mod.name}.paths.yaml"
            expected_script = "SECTIONS {}\n"

            def fake_split(args, **kwargs):
                script.parent.mkdir(parents=True, exist_ok=True)
                script.write_text(expected_script)
                return subprocess.CompletedProcess(args, 0, stdout="", stderr="")

            with (
                patch.object(configure, "ROOT", root),
                patch.object(configure, "CONFIG", config),
                patch.object(configure.subprocess, "run", side_effect=fake_split) as run,
            ):
                self.assertEqual(configure.split(mod, force=False), (mod, True, "split"))
                self.assertEqual(run.call_count, 1)
                options = configure.yaml.safe_load(paths.read_text())["options"]
                symbol_inputs = options["symbol_addrs_path"]
                self.assertIn(f"config/{mod.version}/symbols/{mod.name}.txt", symbol_inputs)
                self.assertIn(f"config/{mod.version}/symbols/main.txt", symbol_inputs)
                self.assertEqual(script.read_text(), expected_script)

                self.assertEqual(configure.split(mod, force=False), (mod, True, "unchanged"))
                self.assertEqual(run.call_count, 1)

                own_before = own_symbols.read_bytes()
                config_before = module_config.read_bytes()
                target_before = target.read_bytes()
                original = main_symbols.stat()
                main_symbols.write_text("game_80010000 = 0x80010000; // type:func\n")
                os.utime(main_symbols, ns=(original.st_atime_ns, original.st_mtime_ns))
                rewritten = main_symbols.stat()
                self.assertEqual(rewritten.st_size, original.st_size)
                self.assertEqual(rewritten.st_mtime_ns, original.st_mtime_ns)
                self.assertEqual(own_symbols.read_bytes(), own_before)
                self.assertEqual(module_config.read_bytes(), config_before)
                self.assertEqual(target.read_bytes(), target_before)
                self.assertEqual(script.read_text(), expected_script)

                result = configure.split(mod, force=False)
                self.assertEqual(run.call_count, 2, f"inherited symbol edit returned {result[2]!r}")
                self.assertEqual(result, (mod, True, "split"))

                self.assertEqual(configure.split(mod, force=False), (mod, True, "unchanged"))
                self.assertEqual(run.call_count, 2)

    def test_same_module_split_cache_is_region_isolated(self):
        name = "synthetic_shared"
        for change in ("target", "module_yaml"):
            with self.subTest(change=change), tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
                root = Path(directory)
                config = root / "config"
                config.mkdir()
                (config / "splat.common.yaml").write_text("options: {platform: psx}\n")
                mods = {}
                for version, address, payload in (
                    ("us", "0x80100000", b"US synthetic target"),
                    ("jp", "0x80180000", b"JP synthetic target"),
                ):
                    module_config = config / version / f"{name}.yaml"
                    symbol_dir = module_config.parent / "symbols"
                    symbol_dir.mkdir(parents=True)
                    (module_config.parent / "splat.yaml").write_text(
                        f"options: {{compiler: GCC, synthetic_region: {version}}}\n"
                    )
                    (symbol_dir / f"{name}.txt").write_text(
                        f"{version}_func_{address[2:]} = {address}; // type:func\n"
                    )
                    (symbol_dir / "main.txt").write_text(
                        f"{version}_main_func = 0x80010000; // type:func\n"
                    )
                    module_config.write_text(f"segments: []\n# region {version}\n")
                    mod = configure.Module(version, name, f"{name}.bin", "0" * 40, 0, module_config)
                    target = root / "disc" / version / mod.image
                    target.parent.mkdir(parents=True)
                    target.write_bytes(payload)
                    mods[version] = mod
                us, jp = mods["us"], mods["jp"]
                self.assertNotEqual(us.linker_script, jp.linker_script)

                region_log = []

                def fake_splat(args, **kwargs):
                    self.assertEqual(kwargs.get("cwd"), root)
                    self.assertEqual(len(args), 8)
                    self.assertEqual(args[1:4], ["-m", "splat", "split"])
                    version = Path(args[5]).parent.name
                    self.assertIn(version, mods)
                    mod = mods[version]
                    self.assertEqual(
                        args[4:],
                        [
                            "config/splat.common.yaml",
                            f"config/{version}/splat.yaml",
                            f"build/{version}/splat/{name}.paths.yaml",
                            f"config/{version}/{name}.yaml",
                        ],
                    )
                    options = configure.yaml.safe_load((root / args[6]).read_text())["options"]
                    self.assertEqual(options["basename"], name)
                    self.assertEqual(options["target_path"], f"disc/{version}/{mod.image}")
                    self.assertEqual(options["ld_script_path"], f"linker/{version}/{name}.ld")
                    self.assertEqual(options["asm_path"], f"asm/{version}/{name}")
                    self.assertEqual(options["cache_path"], f"build/{version}/splat/{name}.cache")
                    self.assertIn(f"config/{version}/symbols/{name}.txt", options["symbol_addrs_path"])
                    self.assertIn(f"config/{version}/symbols/main.txt", options["symbol_addrs_path"])
                    # splat never deletes output; the cache file must be gone before each run.
                    self.assertFalse((root / options["cache_path"]).exists())
                    asm_dir = root / options["asm_path"]
                    self.assertFalse(asm_dir.exists())

                    region_log.append(version)
                    call = region_log.count(version)
                    target = (root / options["target_path"]).read_bytes().decode()
                    script = root / options["ld_script_path"]
                    script.parent.mkdir(parents=True, exist_ok=True)
                    script.write_text(f"/* {version} call {call}: {target} */\nSECTIONS {{}}\n")
                    asm_dir.mkdir(parents=True)
                    (asm_dir / "synthetic.s").write_text(f"# {version} call {call}\n.text\n")
                    (root / options["cache_path"]).write_text(f"{version} cache {call}\n")
                    return subprocess.CompletedProcess(args, 0, stdout="", stderr="")

                def stamp(mod):
                    return root / mod.build / "splat" / f"{mod.name}.stamp"

                def asm(mod):
                    return root / "asm" / mod.version / mod.name / "synthetic.s"

                with (
                    patch.object(configure, "ROOT", root),
                    patch.object(configure, "CONFIG", config),
                    patch.object(configure.subprocess, "run", side_effect=fake_splat) as run,
                ):
                    # (1) Both regions split once, in order.
                    self.assertEqual(configure.split(us, force=False), (us, True, "split"))
                    self.assertEqual(configure.split(jp, force=False), (jp, True, "split"))
                    self.assertEqual(region_log, ["us", "jp"])
                    self.assertEqual(run.call_count, 2)
                    us_script = (root / us.linker_script).read_bytes()
                    jp_script = (root / jp.linker_script).read_bytes()
                    self.assertEqual(us_script, b"/* us call 1: US synthetic target */\nSECTIONS {}\n")
                    self.assertEqual(jp_script, b"/* jp call 1: JP synthetic target */\nSECTIONS {}\n")
                    us_stamp = stamp(us).read_bytes()
                    jp_stamp = stamp(jp).read_bytes()
                    self.assertNotEqual(us_stamp, jp_stamp)
                    us_asm = asm(us).read_bytes()
                    self.assertEqual(us_asm, b"# us call 1\n.text\n")
                    self.assertEqual(asm(jp).read_bytes(), b"# jp call 1\n.text\n")
                    us_paths = (root / us.build / "splat" / f"{name}.paths.yaml").read_bytes()
                    us_cache = (root / us.build / "splat" / f"{name}.cache").read_bytes()

                    # (2) Repeating both without force reuses each region's stamp.
                    self.assertEqual(configure.split(us, force=False), (us, True, "unchanged"))
                    self.assertEqual(configure.split(jp, force=False), (jp, True, "unchanged"))
                    self.assertEqual(region_log, ["us", "jp"])
                    self.assertEqual(run.call_count, 2)

                    # (3) Change only JP's inputs.
                    if change == "target":
                        target = root / "disc" / "jp" / jp.image
                        original = target.stat()
                        target.write_bytes(b"JP synthetic TARGET")
                        os.utime(target, ns=(original.st_atime_ns, original.st_mtime_ns))
                        rewritten = target.stat()
                        self.assertEqual(rewritten.st_size, original.st_size)
                        self.assertEqual(rewritten.st_mtime_ns, original.st_mtime_ns)
                        jp_text = b"/* jp call 2: JP synthetic TARGET */\nSECTIONS {}\n"
                    else:
                        jp.config.write_text("segments: []\n# region jp, edited\n")
                        jp_text = b"/* jp call 2: JP synthetic target */\nSECTIONS {}\n"

                    self.assertEqual(configure.split(us, force=False), (us, True, "unchanged"))
                    self.assertEqual(configure.split(jp, force=False), (jp, True, "split"))
                    self.assertEqual(region_log, ["us", "jp", "jp"])
                    self.assertEqual(run.call_count, 3)

                    # (4) US outputs are untouched; JP's are the second run's.
                    us_after = (root / us.linker_script).read_bytes()
                    self.assertEqual(us_after, us_script)
                    self.assertNotIn(b"jp", us_after)
                    self.assertNotIn(b"JP", us_after)
                    self.assertEqual(stamp(us).read_bytes(), us_stamp)
                    self.assertEqual(asm(us).read_bytes(), us_asm)
                    self.assertEqual(
                        (root / us.build / "splat" / f"{name}.paths.yaml").read_bytes(), us_paths
                    )
                    self.assertEqual((root / us.build / "splat" / f"{name}.cache").read_bytes(), us_cache)
                    self.assertEqual((root / jp.linker_script).read_bytes(), jp_text)
                    self.assertNotEqual(jp_text, jp_script)
                    self.assertEqual(asm(jp).read_bytes(), b"# jp call 2\n.text\n")
                    self.assertNotEqual(stamp(jp).read_bytes(), jp_stamp)
                    self.assertNotEqual(stamp(jp).read_bytes(), us_stamp)

                    # Both are settled again afterwards.
                    self.assertEqual(configure.split(us, force=False), (us, True, "unchanged"))
                    self.assertEqual(configure.split(jp, force=False), (jp, True, "unchanged"))
                    self.assertEqual(run.call_count, 3)


class LinkfillTests(unittest.TestCase):
    def test_emit_entry_preserves_explicit_zero(self):
        from splat.segtypes.linker_entry import LinkerWriter
        from splat.util import options
        from splat_ext.linkfill import LinkerEntryFill

        # Use the real writer without parsing a disc's splat configuration.
        opts = SimpleNamespace(
            ld_discard_section=False,
            ld_sections_allowlist=[],
            ld_sections_denylist=[],
            use_o_as_suffix=False,
            base_path=Path.cwd(),
            build_path=Path("build"),
        )
        segment = SimpleNamespace(bss_contains_common=False)
        with patch.object(options, "opts", opts, create=True):
            for data, expected in (
                (b"\x00\x5a", ["BYTE(0x00);", "BYTE(0x5A);"]),
                (b"\x5a", ["BYTE(0x5A);"]),
            ):
                with self.subTest(data=data):
                    writer = LinkerWriter(is_partial=True)
                    start = len(writer.buffer)
                    LinkerEntryFill(segment, data).emit_entry(writer)
                    self.assertEqual(" ".join(writer.buffer[start:]).split(), expected)


class BssAddressTests(unittest.TestCase):
    def test_pins_first_bss_subsegment(self):
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            root = Path(directory)
            module_config = root / "main.yaml"
            module_config.write_text(
                "segments:\n"
                "  - name: main\n"
                "    subsegments:\n"
                "      - {type: .sbss, vram: 0x1004}\n"
                "      - {type: bss, vram: 0x1020}\n"
                "      - {type: .bss, vram: 0x1040}\n"
            )
            mod = configure.Module("us", "main", "main.exe", "0" * 40, 0, module_config)
            script = root / mod.linker_script
            script.parent.mkdir(parents=True)
            script.write_text("SECTIONS\n{\n    .main_bss (NOLOAD) : {}\n    unrelated = 0x2000;\n}\n")
            expected = "SECTIONS\n{\n    .main_bss 0x1004 (NOLOAD) : {}\n    unrelated = 0x2000;\n}\n"

            with patch.object(configure, "ROOT", root):
                configure.fix_bss_address(mod)

            self.assertEqual(script.read_text(), expected)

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

    def test_main_bss_pinning_is_region_specific(self):
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            root = Path(directory)
            config = root / "config"
            vram = {"us": "0x80051000", "jp": "0x80052340"}
            unpinned = "SECTIONS\n{\n    .main_bss (NOLOAD) : {}\n    unrelated = 0x2000;\n}\n"
            expected = {
                ver: f"SECTIONS\n{{\n    .main_bss {vram[ver]} (NOLOAD) : {{}}\n    unrelated = 0x2000;\n}}\n"
                for ver in ("us", "jp")
            }
            for ver in ("us", "jp"):
                (config / ver).mkdir(parents=True)
                (config / ver / "disc.yaml").write_text(
                    f"files:\n  - name: main\n    sha1: {'0' * 40}\n"
                )
                (config / ver / "main.yaml").write_text(
                    "segments:\n"
                    "  - name: main\n"
                    "    subsegments:\n"
                    f"      - {{type: bss, vram: {vram[ver]}}}\n"
                    "      - {type: .bss, vram: 0x80070000}\n"
                )
                script = root / "linker" / ver / "main.ld"
                script.parent.mkdir(parents=True)
                script.write_text(unpinned)
            us_script = root / "linker" / "us" / "main.ld"
            jp_script = root / "linker" / "jp" / "main.ld"

            with (
                patch.object(configure, "ROOT", root),
                patch.object(configure, "CONFIG", config),
            ):
                modules = {ver: configure.load_modules(ver) for ver in ("us", "jp")}
                for ver, mods in modules.items():
                    self.assertEqual([m.name for m in mods], ["main"])
                    self.assertEqual(mods[0].version, ver)
                    self.assertEqual(mods[0].config, config / ver / "main.yaml")
                    self.assertEqual(mods[0].linker_script, f"linker/{ver}/main.ld")
                us, jp = modules["us"][0], modules["jp"][0]

                configure.fix_bss_address(us)
                self.assertEqual(us_script.read_text(), expected["us"])
                self.assertEqual(jp_script.read_text(), unpinned)
                us_after = us_script.read_bytes()

                configure.fix_bss_address(jp)
                self.assertEqual(jp_script.read_text(), expected["jp"])
                self.assertEqual(us_script.read_bytes(), us_after)


class PadImageTests(unittest.TestCase):
    def test_short_image_padding(self):
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            image = Path(directory) / "image.bin"
            image.write_bytes(b"\xa5\x00\x7e")

            result = subprocess.run(
                [sys.executable, str(configure.ROOT / "tools" / "pad_image.py"), str(image), "5"],
                capture_output=True,
                text=True,
            )

            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(image.read_bytes(), b"\xa5\x00\x7e\x00\x00")

    def test_exact_length_image(self):
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            image = Path(directory) / "image.bin"
            original = b"\xa5\x00\x7e"
            image.write_bytes(original)

            result = subprocess.run(
                [sys.executable, str(configure.ROOT / "tools" / "pad_image.py"), str(image), "3"],
                capture_output=True,
                text=True,
            )

            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(image.read_bytes(), original)

    def test_oversized_image_rejected(self):
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            image = Path(directory) / "image.bin"
            original = b"\xa5\x00\x7e"
            image.write_bytes(original)

            result = subprocess.run(
                [sys.executable, str(configure.ROOT / "tools" / "pad_image.py"), str(image), "0x2"],
                capture_output=True,
                text=True,
            )

            self.assertEqual(result.returncode, 1, result.stderr)
            self.assertIn("0x3 bytes, larger than the retail 0x2", result.stderr)
            self.assertEqual(image.read_bytes(), original)


class NinjaGraphTests(unittest.TestCase):
    def write_scene_ninja(self, root, version="us"):
        config = root / "config"
        module_config = config / version / "scene.yaml"
        module_config.parent.mkdir(parents=True)
        module_config.write_text("segments: []\n")
        (config / "build.yaml").write_text(
            "default: {cc: cc1-test, cflags: '-G0', maspsx: ''}\n"
        )
        mod = configure.Module(version, "scene", "scene.bin", "0" * 40, 0, module_config)
        (root / mod.build).mkdir(parents=True)
        script = root / mod.linker_script
        script.parent.mkdir(parents=True)
        script.touch()

        with patch.object(configure, "ROOT", root), patch.object(configure, "CONFIG", config):
            configure.write_ninja([version], [mod])
        return mod

    def regeneration_commands(self, root):
        # `ninja -t commands` only prints the commands the target would run.
        result = subprocess.run(
            ["ninja", "-t", "commands", "build.ninja"], cwd=root, capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout.splitlines()

    def test_regeneration_preserves_region(self):
        for region in ("jp", "us"):
            with self.subTest(region=region), tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
                root = Path(directory)
                self.write_scene_ninja(root, region)
                self.assertEqual(
                    self.regeneration_commands(root),
                    [f"{sys.executable} tools/configure.py {region}"],
                )

    def test_ninja_clean_preserves_manifest(self):
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            root = Path(directory)
            mod = self.write_scene_ninja(root)
            manifest = root / "build.ninja"
            scene_ok = root / mod.build / "scene.ok"
            scene_ok.touch()

            result = subprocess.run(
                ["ninja", "-t", "clean"], cwd=root, capture_output=True, text=True,
            )

            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertFalse(scene_ok.exists(), "ninja clean should remove scene.ok")
            self.assertTrue(manifest.is_file(), "ninja clean should preserve build.ninja")

    def test_regeneration_tracks_module_config(self):
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            root = Path(directory)
            self.write_scene_ninja(root)
            lines = (root / "build.ninja").read_text().splitlines()

        edges = [
            line.partition(":")[2].split() for line in lines
            if line.startswith("build ") and "build.ninja" in line.partition(":")[0].split()[1:]
        ]
        self.assertEqual(len(edges), 1, "build.ninja")
        rule, *inputs = edges[0]
        self.assertEqual(rule, "configure")
        self.assertEqual(inputs.count("|"), 1, inputs)
        implicit_end = next(
            (i for i, token in enumerate(inputs) if token in {"||", "|@"}), len(inputs)
        )
        self.assertIn("config/us/scene.yaml", inputs[inputs.index("|") + 1:implicit_end])

    def test_regional_elf_link_dependencies(self):
        versions = ["us", "jp"]
        objects = {
            "us": ["build/us/src/west.c.o", "build/us/asm/us/extra.s.o"],
            "jp": ["build/jp/src/east.c.o"],
        }
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            root = Path(directory)
            config = root / "config"
            config.mkdir()
            (config / "build.yaml").write_text(
                "default: {cc: cc1-test, cflags: '-G0', maspsx: ''}\n"
            )
            modules = []
            for version in versions:
                module_config = config / version / "scene.yaml"
                module_config.parent.mkdir()
                module_config.write_text("segments: []\n")
                mod = configure.Module(version, "scene", "scene.bin", "0" * 40, 0, module_config)
                modules.append(mod)
                (root / mod.build).mkdir(parents=True)
                script = root / mod.linker_script
                script.parent.mkdir(parents=True)
                script.write_text("".join(f"{obj}(.text)\n" for obj in objects[version]))

            with patch.object(configure, "ROOT", root), patch.object(configure, "CONFIG", config):
                configure.write_ninja(versions, modules)
            lines = (root / "build.ninja").read_text().splitlines()

        for version in versions:
            with self.subTest(version=version):
                elf = f"build/{version}/scene.elf"
                map_file = f"build/{version}/scene.map"
                bindings = {
                    "map": map_file,
                    "script": f"linker/{version}/scene.ld",
                    "undef_syms": f"linker/{version}/scene.undefined_syms_auto.txt",
                    "undef_funcs": f"linker/{version}/scene.undefined_funcs_auto.txt",
                    "data_syms": f"build/{version}/scene.syms.ld",
                }
                scripts = [bindings[key] for key in ("script", "undef_syms", "undef_funcs", "data_syms")]
                edges = [
                    i for i, line in enumerate(lines)
                    if line.startswith("build ") and elf in line.partition(":")[0].split()[1:]
                ]
                self.assertEqual(len(edges), 1, elf)
                edge = edges[0]
                self.assertEqual(
                    lines[edge].split(),
                    ["build", elf, "|", f"{map_file}:", "ld", *objects[version], "|", *scripts],
                )

                edge_bindings = []
                for line in lines[edge + 1:]:
                    if not line.startswith("  "):
                        break
                    if line.partition("=")[0].strip() in bindings:
                        edge_bindings.append(line.strip())
                self.assertCountEqual(edge_bindings, [f"{key} = {value}" for key, value in bindings.items()])

    def test_linker_objects_coalesce_repeats_and_keep_same_basenames(self):
        # An invented linker script: one C object under every section selector,
        # two distinct paths sharing the basename pad.c.o, and an assembly
        # object named twice.
        script_text = (
            "SECTIONS {\n"
            "  .text : { build/us/src/a.c.o(.text); build/us/src/pad.c.o(.text);"
            " build/us/asm/us/scene/head.s.o(.text); build/us/src/lib/pad.c.o(.text); }\n"
            "  .rodata : { build/us/src/a.c.o(.rodata); build/us/asm/us/scene/head.s.o(.rodata); }\n"
            "  .data : { build/us/src/a.c.o(.data); build/us/src/lib/pad.c.o(.data); }\n"
            "  .bss (NOLOAD) : { build/us/src/a.c.o(.bss); build/us/src/pad.c.o(.bss); }\n"
            "}\n"
        )
        # Written out by hand, not derived from configure.objects().
        expected = [
            "build/us/src/a.c.o",
            "build/us/src/pad.c.o",
            "build/us/asm/us/scene/head.s.o",
            "build/us/src/lib/pad.c.o",
        ]
        c_objects = {
            "build/us/src/a.c.o": "src/a.c",
            "build/us/src/pad.c.o": "src/pad.c",
            "build/us/src/lib/pad.c.o": "src/lib/pad.c",
        }
        asm_objects = {"build/us/asm/us/scene/head.s.o": "asm/us/scene/head.s"}
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            root = Path(directory)
            config = root / "config"
            module_config = config / "us" / "scene.yaml"
            module_config.parent.mkdir(parents=True)
            module_config.write_text("segments: []\n")
            (config / "build.yaml").write_text(
                "default: {cc: cc1-test, cflags: '-G0', maspsx: ''}\n"
            )
            mod = configure.Module("us", "scene", "scene.bin", "0" * 40, 0, module_config)
            (root / mod.build).mkdir(parents=True)
            script = root / mod.linker_script
            script.parent.mkdir(parents=True)
            script.write_text(script_text)

            with patch.object(configure, "ROOT", root), patch.object(configure, "CONFIG", config):
                found = configure.objects(mod)
                configure.write_ninja(["us"], [mod])
            lines = (root / "build.ninja").read_text().splitlines()

        self.assertEqual(found, expected)

        stamp = "build/us/splat/scene.stamp"
        for obj in expected:
            with self.subTest(obj=obj):
                edges = [line for line in lines if line.startswith(f"build {obj}:")]
                self.assertEqual(len(edges), 1, edges)
                rule = edges[0].partition(":")[2].split()[0]
                if obj in c_objects:
                    base = obj.removesuffix(".o")
                    self.assertEqual(rule, "maspsx")
                    cpp = [line for line in lines if line.startswith(f"build {base}.i:")]
                    self.assertEqual(cpp, [f"build {base}.i: cpp {c_objects[obj]} | {stamp}"])
                else:
                    self.assertEqual(rule, "as")
                    self.assertEqual(edges[0].partition(":")[2].split()[1], asm_objects[obj])

        object_edges = [
            line for line in lines
            if line.startswith("build ") and line.partition(":")[0].split()[1].endswith(".o")
        ]
        self.assertEqual(len(object_edges), len(expected), object_edges)
        cpp_sources = [
            line.partition(":")[2].split()[1] for line in lines
            if line.startswith("build ") and line.partition(":")[2].split()[:1] == ["cpp"]
        ]
        self.assertEqual(cpp_sources, ["src/a.c", "src/pad.c", "src/lib/pad.c"])

        elf = "build/us/scene.elf"
        ld = [line for line in lines if line.startswith(f"build {elf} ")]
        self.assertEqual(len(ld), 1, ld)
        tokens = ld[0].split()
        self.assertEqual(tokens[:5], ["build", elf, "|", "build/us/scene.map:", "ld"])
        self.assertEqual(tokens[5:tokens.index("|", 5)], expected)

    def test_image_conversion_and_padding(self):
        versions = ["us", "jp"]
        fixtures = [
            ("us", "scene", "scene-west.bin", 4096),
            ("jp", "scene", "scene-east.bin", 8192),
        ]
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            root = Path(directory)
            config = root / "config"
            config.mkdir()
            (config / "build.yaml").write_text(
                "default: {cc: cc1-test, cflags: '-G0', maspsx: ''}\n"
            )
            modules = []
            for version, name, image, size in fixtures:
                module_config = config / version / f"{name}.yaml"
                module_config.parent.mkdir()
                module_config.write_text("segments: []\n")
                mod = configure.Module(version, name, image, "0" * 40, size, module_config)
                modules.append(mod)
                (root / mod.build).mkdir(parents=True)
                script = root / mod.linker_script
                script.parent.mkdir(parents=True)
                script.write_text("SECTIONS {}\n")

            with patch.object(configure, "ROOT", root), patch.object(configure, "CONFIG", config):
                configure.write_ninja(versions, modules)
            lines = (root / "build.ninja").read_text().splitlines()

        rule = lines.index("rule image")
        self.assertEqual(
            lines[rule + 1],
            "  command = ${cross}objcopy -O binary $in $out"
            " && $python tools/pad_image.py $out $size",
        )
        for version, name, image, size in fixtures:
            with self.subTest(version=version, module=name):
                output = f"build/{version}/{image}"
                elf = f"build/{version}/{name}.elf"
                edges = [i for i, line in enumerate(lines) if line.startswith(f"build {output}:")]
                self.assertEqual(len(edges), 1, output)
                edge = edges[0]
                self.assertEqual(lines[edge], f"build {output}: image {elf} | tools/pad_image.py")
                self.assertEqual(lines[edge + 1], f"  size = {size}")

    def test_checksum_targets(self):
        versions = ["us", "jp"]
        fixtures = [
            ("us", "scene", "scene-west.bin", "1" * 40),
            ("jp", "scene", "scene-east.bin", "2" * 40),
            ("us", "menu", "menu-west.bin", "3" * 40),
        ]
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            root = Path(directory)
            config = root / "config"
            config.mkdir()
            (config / "build.yaml").write_text(
                "default: {cc: cc1-test, cflags: '-G0', maspsx: ''}\n"
            )
            modules = []
            for version, name, image, sha1 in fixtures:
                module_config = config / version / f"{name}.yaml"
                module_config.parent.mkdir(exist_ok=True)
                module_config.write_text("segments: []\n")
                mod = configure.Module(version, name, image, sha1, 0, module_config)
                modules.append(mod)
                (root / mod.build).mkdir(parents=True, exist_ok=True)
                script = root / mod.linker_script
                script.parent.mkdir(parents=True, exist_ok=True)
                script.write_text("SECTIONS {}\n")

            with patch.object(configure, "ROOT", root), patch.object(configure, "CONFIG", config):
                configure.write_ninja(versions, modules)
            lines = (root / "build.ninja").read_text().splitlines()

        def edge_index(target):
            edges = [i for i, line in enumerate(lines) if line.startswith(f"build {target}:")]
            self.assertEqual(len(edges), 1, target)
            return edges[0]

        def assert_phony(target, markers):
            rule, *inputs = lines[edge_index(target)].partition(":")[2].split()
            self.assertEqual(rule, "phony", target)
            self.assertCountEqual(inputs, markers, target)

        markers_by_region = {version: [] for version in versions}
        for version, name, image, sha1 in fixtures:
            marker = f"build/{version}/{name}.ok"
            markers_by_region[version].append(marker)
            with self.subTest(version=version, module=name):
                edge = edge_index(marker)
                self.assertEqual(lines[edge], f"build {marker}: check build/{version}/{image}")
                self.assertEqual(lines[edge + 1], f"  sha1 = {sha1}")
                assert_phony(f"{version}/{name}", [marker])

        for version, markers in markers_by_region.items():
            with self.subTest(region=version):
                assert_phony(version, markers)
        assert_phony("check", [marker for markers in markers_by_region.values() for marker in markers])
        defaults = [line.split() for line in lines if line.startswith("default ")]
        self.assertEqual(defaults, [["default", "check"]])

    def test_checksum_rule_requires_matching_image(self):
        matching = b"synthetic scene image\x00\x01\x02"
        mismatching = b"synthetic scene image\x00\x01\x03"
        digest = hashlib.sha1(matching).hexdigest()
        self.assertNotEqual(hashlib.sha1(mismatching).hexdigest(), digest)
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            root = Path(directory)
            config = root / "config"
            module_config = config / "us" / "scene.yaml"
            module_config.parent.mkdir(parents=True)
            module_config.write_text("segments: []\n")
            (config / "build.yaml").write_text(
                "default: {cc: cc1-test, cflags: '-G0', maspsx: ''}\n"
            )
            mod = configure.Module("us", "scene", "scene-west.bin", digest, 0, module_config)
            (root / mod.build).mkdir(parents=True)
            script = root / mod.linker_script
            script.parent.mkdir(parents=True)
            script.write_text("SECTIONS {}\n")
            with patch.object(configure, "ROOT", root), patch.object(configure, "CONFIG", config):
                configure.write_ninja(["us"], [mod])
            lines = (root / "build.ninja").read_text().splitlines()

        marker = f"{mod.build}/scene.ok"
        image = f"{mod.build}/scene-west.bin"
        rule = lines.index("rule check")
        rule_end = lines.index("", rule)
        edges = [i for i, line in enumerate(lines) if line.startswith(f"build {marker}:")]
        self.assertEqual(len(edges), 1, marker)
        edge = edges[0]
        self.assertEqual(lines[edge], f"build {marker}: check {image}")
        self.assertEqual(lines[edge + 1], f"  sha1 = {digest}")
        manifest = "\n".join(lines[rule:rule_end] + ["", lines[edge], lines[edge + 1], ""])
        # sha1sum's status words are localized (German prints FEHLSCHLAG):
        # pin the C locale for the Ninja runs only, keeping PATH and the rest.
        env = dict(os.environ, LC_ALL="C")

        for label, data in (("matching", matching), ("mismatching", mismatching)):
            with self.subTest(control=label), tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
                fixture = Path(directory)
                (fixture / "build.ninja").write_text(manifest)
                leaf = fixture / image
                leaf.parent.mkdir(parents=True)
                leaf.write_bytes(data)
                ok = fixture / marker
                self.assertFalse(ok.exists(), "marker should start absent")

                result = subprocess.run(
                    ["ninja", marker], cwd=fixture, env=env, capture_output=True, text=True,
                )
                output = result.stdout + result.stderr

                if data == matching:
                    self.assertEqual(result.returncode, 0, output)
                    self.assertTrue(ok.is_file(), "matching image should create the marker")
                else:
                    self.assertNotEqual(result.returncode, 0, output)
                    self.assertRegex(output, rf"FAILED: (\[code=\d+\] )?{re.escape(marker)}")
                    self.assertIn(f"{image}: FAILED", output)
                    self.assertIn("computed checksum did NOT match", output)
                    self.assertNotIn("FAILED open or read", output)
                    self.assertFalse(ok.exists(), "mismatching image should leave the marker absent")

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

    def test_nested_c_header_rebuilds_only_jp(self):
        versions = ["us", "jp"]
        with tempfile.TemporaryDirectory(dir=configure.ROOT) as directory:
            root = Path(directory)

            def write(path, content=""):
                target = root / path
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_text(content)
                return target

            def ninja(*args):
                result = subprocess.run(
                    ["ninja", *args], cwd=root, capture_output=True, text=True,
                )
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                return result.stdout

            write("config/build.yaml", "default: {cc: cc1-test, cflags: '-G0', maspsx: ''}\n")
            write("config/splat.common.yaml")
            write("tools/configure.py")
            write("src/shared.c", '#if VERSION_JP\n#include "wrapper.h"\n#endif\nint shared;\n')
            write("include/wrapper.h", '#include "leaf.h"\n')
            leaf = write("include/leaf.h", "int leaf = 1;\n")
            for name in ("macro.inc", "labels.inc", "gte_macros.inc"):
                write(f"include/{name}")

            # The synthetic cc1 receives -G0 -o OUTPUT INPUT.
            cc1 = write("toolchain/cc1-test/cc1", '#!/bin/sh\ncp -f "$4" "$3"\n')
            cc1.chmod(0o755)
            write(
                "toolchain/maspsx/maspsx.py",
                "import sys\nfrom pathlib import Path\n"
                "Path(sys.argv[sys.argv.index('-o') + 1]).write_bytes(sys.stdin.buffer.read())\n",
            )

            modules = []
            for version in versions:
                module_config = write(f"config/{version}/main.yaml", "segments: []\n")
                write(f"config/{version}/disc.yaml")
                write(f"config/{version}/splat.yaml")
                write(f"config/{version}/symbols/main.txt")
                mod = configure.Module(version, "main", "main.exe", "0" * 40, 0, module_config)
                modules.append(mod)
                write(mod.linker_script, f"{mod.build}/src/shared.c.o(.text)\n")
                write(f"{mod.build}/splat/main.stamp")

            with (
                patch.object(configure, "ROOT", root),
                patch.object(configure, "CONFIG", root / "config"),
                patch.object(configure, "TOOLCHAIN", "toolchain"),
            ):
                configure.write_ninja(versions, modules)

            us = "build/us/src/shared.c"
            jp = "build/jp/src/shared.c"
            objects = (f"{us}.o", f"{jp}.o")
            ninja(*objects)
            self.assertTrue(all((root / obj).is_file() for obj in objects))
            self.assertEqual(ninja("-n", *objects).strip(), "ninja: no work to do.")

            for base in (us, jp):
                with self.subTest(output=f"{base}.i"):
                    deps = ninja("-t", "deps", f"{base}.i")
                    self.assertIn(f"{base}.i: #deps ", deps)
                    paths = {line.strip() for line in deps.splitlines()[1:]}
                    self.assertIn("src/shared.c", paths)
                    self.assertEqual("include/leaf.h" in paths, base == jp, deps)

            us_object, jp_object = (root / obj for obj in objects)
            us_before = us_object.read_bytes()
            us_mtime = us_object.stat().st_mtime_ns
            jp_before = jp_object.read_bytes()
            self.assertIn(b"int leaf = 1;", jp_before)

            leaf.write_text("int leaf = 2;\n")
            # Make the edit newer even on filesystems with coarse timestamps.
            newer = (root / f"{jp}.i").stat().st_mtime_ns + 1_000_000_000
            os.utime(leaf, ns=(newer, newer))
            dry_run = ninja("-n", "-v", *objects)
            commands = [line.partition("] ")[2] for line in dry_run.splitlines()]
            self.assertEqual(len(commands), 3, dry_run)
            cpp, cc1, maspsx = commands
            self.assertTrue(cpp.startswith("cpp "), dry_run)
            self.assertIn(f"-o {jp}.i", cpp)
            self.assertTrue(cc1.startswith("toolchain/cc1-test/cc1 "), dry_run)
            self.assertIn(f"-o {jp}.s {jp}.i", cc1)
            self.assertIn("toolchain/maspsx/maspsx.py ", maspsx)
            self.assertIn(f"-o {jp}.o < {jp}.s", maspsx)
            self.assertNotIn("build/us/", dry_run)

            # Let the leaf timestamp become current before Ninja writes the new .i.
            time.sleep(max(0, (leaf.stat().st_mtime_ns - time.time_ns()) / 1_000_000_000))
            rebuild = ninja("-v", *objects)
            self.assertEqual(
                [line.partition("] ")[2] for line in rebuild.splitlines()], commands, rebuild,
            )
            jp_after = jp_object.read_bytes()
            self.assertIn(b"int leaf = 2;", jp_after)
            self.assertNotIn(b"int leaf = 1;", jp_after)
            self.assertEqual(us_object.read_bytes(), us_before)
            self.assertEqual(us_object.stat().st_mtime_ns, us_mtime)
            self.assertEqual(ninja(*objects).strip(), "ninja: no work to do.")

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


class PresetForTests(unittest.TestCase):
    DEFAULT = {"cc": "gcc-2.7.2", "opt": "-O2", "maspsx": ["--aspsx-version=2.56"]}

    def test_first_matching_preset_wins(self):
        presets = [
            {"paths": ["main/"], "opt": "-O1"},
            {"paths": ["main/libc"], "opt": "-O3"},
        ]
        settings = configure.preset_for("src/main/libc.c", self.DEFAULT, presets)
        self.assertEqual(settings["opt"], "-O1")
        # The order decides, not the longer prefix.
        settings = configure.preset_for("src/main/libc.c", self.DEFAULT, list(reversed(presets)))
        self.assertEqual(settings["opt"], "-O3")

    def test_version_preset_skipped_for_other_version_and_none(self):
        presets = [
            {"paths": ["main/"], "version": "jp", "opt": "-O1"},
            {"paths": ["main/"], "opt": "-O3"},
        ]
        self.assertEqual(configure.preset_for("src/main/a.c", self.DEFAULT, presets, "jp")["opt"], "-O1")
        self.assertEqual(configure.preset_for("src/main/a.c", self.DEFAULT, presets, "us")["opt"], "-O3")
        self.assertEqual(configure.preset_for("src/main/a.c", self.DEFAULT, presets)["opt"], "-O3")
        self.assertEqual(configure.preset_for("src/main/a.c", self.DEFAULT, presets, None)["opt"], "-O3")
        only_jp = presets[:1]
        self.assertEqual(configure.preset_for("src/main/a.c", self.DEFAULT, only_jp, "us"), self.DEFAULT)
        self.assertEqual(configure.preset_for("src/main/a.c", self.DEFAULT, only_jp), self.DEFAULT)

    def test_versionless_preset_applies_to_every_version(self):
        presets = [{"paths": ["main/"], "opt": "-O1"}]
        for version in (None, "us", "jp"):
            with self.subTest(version=version):
                self.assertEqual(configure.preset_for("src/main/a.c", self.DEFAULT, presets, version)["opt"], "-O1")

    def test_match_is_plain_string_prefix(self):
        presets = [{"paths": ["video_player/vp_"], "opt": "-O1"}]
        self.assertEqual(configure.preset_for("src/video_player/vp_decode.c", self.DEFAULT, presets)["opt"], "-O1")
        self.assertEqual(configure.preset_for("src/video_player/other.c", self.DEFAULT, presets), self.DEFAULT)
        # No path-component boundary: "main" also matches "mainx/".
        presets = [{"paths": ["main"], "opt": "-O1"}]
        self.assertEqual(configure.preset_for("src/mainx/a.c", self.DEFAULT, presets)["opt"], "-O1")
        # A prefix in the middle of the path does not match.
        presets = [{"paths": ["vp_"], "opt": "-O1"}]
        self.assertEqual(configure.preset_for("src/video_player/vp_decode.c", self.DEFAULT, presets), self.DEFAULT)

    def test_any_of_several_paths_matches(self):
        presets = [{"paths": ["battle/", "field/"], "opt": "-O1"}]
        self.assertEqual(configure.preset_for("src/field/a.c", self.DEFAULT, presets)["opt"], "-O1")
        self.assertEqual(configure.preset_for("src/battle/a.c", self.DEFAULT, presets)["opt"], "-O1")
        self.assertEqual(configure.preset_for("src/menu/a.c", self.DEFAULT, presets), self.DEFAULT)

    def test_leading_src_is_stripped(self):
        presets = [{"paths": ["main/"], "opt": "-O1"}]
        self.assertEqual(configure.preset_for("src/main/a.c", self.DEFAULT, presets)["opt"], "-O1")
        self.assertEqual(configure.preset_for("main/a.c", self.DEFAULT, presets)["opt"], "-O1")
        # Only a leading "src/" is stripped, once.
        self.assertEqual(configure.preset_for("src/src/main/a.c", self.DEFAULT, presets), self.DEFAULT)
        self.assertEqual(configure.preset_for("x/src/main/a.c", self.DEFAULT, presets), self.DEFAULT)

    def test_paths_and_version_do_not_leak(self):
        presets = [{"paths": ["main/"], "version": "us", "opt": "-O1"}]
        settings = configure.preset_for("src/main/a.c", self.DEFAULT, presets, "us")
        self.assertNotIn("paths", settings)
        self.assertNotIn("version", settings)
        presets = [{"paths": ["main/"], "opt": "-O1"}]
        settings = configure.preset_for("src/main/a.c", self.DEFAULT, presets, "jp")
        self.assertNotIn("paths", settings)
        self.assertNotIn("version", settings)

    def test_preset_overrides_default_and_keeps_other_keys(self):
        default = dict(self.DEFAULT)
        presets = [{"paths": ["main/"], "opt": "-O1", "extra": "x"}]
        settings = configure.preset_for("src/main/a.c", default, presets)
        self.assertEqual(settings, {**self.DEFAULT, "opt": "-O1", "extra": "x"})
        # The default itself is left as written.
        self.assertEqual(default, self.DEFAULT)

    def test_no_match_returns_default(self):
        presets = [{"paths": ["battle/"], "opt": "-O1"}]
        self.assertEqual(configure.preset_for("src/main/a.c", self.DEFAULT, presets), self.DEFAULT)
        self.assertEqual(configure.preset_for("src/main/a.c", self.DEFAULT, []), self.DEFAULT)

    def load(self, text):
        with tempfile.TemporaryDirectory() as directory:
            config = Path(directory)
            (config / "build.yaml").write_text(text)
            with patch.object(configure, "CONFIG", config):
                return configure.load_presets()

    def test_load_presets_null_or_absent_is_empty(self):
        for label, text in (
            ("null", "default:\n  cc: gcc-2.7.2\npresets: null\n"),
            ("empty", "default:\n  cc: gcc-2.7.2\npresets:\n"),
            ("absent", "default:\n  cc: gcc-2.7.2\n"),
        ):
            with self.subTest(presets=label):
                default, presets = self.load(text)
                self.assertEqual(presets, [])
                self.assertEqual(default, {"cc": "gcc-2.7.2"})

    def test_load_presets_returns_default_and_presets_as_written(self):
        default, presets = self.load(
            "default:\n"
            "  cc: gcc-2.7.2\n"
            "  opt: -O2\n"
            "  maspsx: [--aspsx-version=2.56]\n"
            "presets:\n"
            "  - paths: [video_player/vp_]\n"
            "    version: jp\n"
            "    opt: -O1\n"
            "  - paths: [main/]\n"
            "    opt: -O3\n"
        )
        self.assertEqual(default, {"cc": "gcc-2.7.2", "opt": "-O2", "maspsx": ["--aspsx-version=2.56"]})
        self.assertEqual(presets, [
            {"paths": ["video_player/vp_"], "version": "jp", "opt": "-O1"},
            {"paths": ["main/"], "opt": "-O3"},
        ])
        self.assertEqual(configure.preset_for("src/video_player/vp_a.c", default, presets, "jp")["opt"], "-O1")
        self.assertEqual(configure.preset_for("src/video_player/vp_a.c", default, presets, "us"), default)


if __name__ == "__main__":
    unittest.main()
