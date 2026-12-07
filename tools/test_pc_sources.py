#!/usr/bin/env python3
"""Test relocatable PC source lists with a synthetic engine mirror."""

import os
import re
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import pc_sources


class TestPcSources(unittest.TestCase):
    def test_inventory_uses_canonical_sources(self):
        checkout = Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory(dir=checkout) as temp:
            root = Path(temp) / "checkout"
            shared = root / "src/main/shared.c"
            for source in (shared, root / "engine/src/main/shared.c", root / "engine/src/main/decoy.c"):
                source.parent.mkdir(parents=True, exist_ok=True)
                source.write_text("/* Synthetic source. */\n", encoding="utf-8")

            for version in ("us", "jp"):
                config = root / "config" / version
                config.mkdir(parents=True)
                (config / "disc.yaml").write_text("files:\n  - name: main\n", encoding="utf-8")
                (config / "main.yaml").write_text(
                    "segments:\n"
                    "  - subsegments:\n"
                    "      - [0, c, shared]\n"
                    "      - [4, c, decoy]\n",
                    encoding="utf-8",
                )

            output = Path(temp) / "generated/sources.cmake"
            with patch.object(pc_sources, "ROOT", root):
                for version in ("us", "jp"):
                    with self.subTest(version=version, contract="modules"):
                        self.assertEqual(pc_sources.modules(version), {"main": [shared]})
                pc_sources.write(output)
                first_bytes = output.read_bytes()
                sentinel_ns = 1_000_000_000_123_456_789
                os.utime(output, ns=(sentinel_ns, sentinel_ns))
                recorded_mtime_ns = output.stat().st_mtime_ns

                pc_sources.write(output)

            with self.subTest(contract="unchanged rewrite"):
                self.assertEqual(output.read_bytes(), first_bytes)
                self.assertEqual(output.stat().st_mtime_ns, recorded_mtime_ns)

            generated = output.read_text(encoding="utf-8")
            for version in ("US", "JP"):
                with self.subTest(version=version, contract="write"):
                    main_lists = re.findall(rf"\bset\(XG_SOURCES_{version}_main\s+([^)]*)\)", generated)
                    self.assertEqual(
                        [body.split() for body in main_lists],
                        [["${XG_GAME_ROOT}/src/main/shared.c"]],
                    )

    def test_inventory_omits_modules_with_only_asm(self):
        checkout = Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory(dir=checkout) as temp:
            root = Path(temp) / "checkout"
            for source in (root / "src/main/shared.c", root / "src/asm_only/asm_only.c"):
                source.parent.mkdir(parents=True)
                source.write_text("/* Synthetic source. */\n", encoding="utf-8")

            for version in ("us", "jp"):
                config = root / "config" / version
                config.mkdir(parents=True)
                (config / "disc.yaml").write_text(
                    "files:\n  - name: main\n  - name: asm_only\n", encoding="utf-8"
                )
                (config / "main.yaml").write_text(
                    "segments:\n  - subsegments:\n      - [0, c, shared]\n", encoding="utf-8"
                )
                (config / "asm_only.yaml").write_text(
                    "segments:\n  - subsegments:\n      - [0, asm, asm_only]\n", encoding="utf-8"
                )

            output = Path(temp) / "generated/sources.cmake"
            with patch.object(pc_sources, "ROOT", root):
                pc_sources.write(output)

            generated = output.read_text(encoding="utf-8")
            for version in ("US", "JP"):
                with self.subTest(version=version, contract="modules"):
                    module_lists = re.findall(rf"\bset\(XG_MODULES_{version}(?=\s|\))([^)]*)\)", generated)
                    self.assertEqual([body.split() for body in module_lists], [["main"]])

                with self.subTest(version=version, contract="sources"):
                    source_lists = re.findall(rf"\bset\(XG_SOURCES_{version}_([^\s)]+)([^)]*)\)", generated)
                    self.assertEqual(
                        [(module, body.split()) for module, body in source_lists],
                        [("main", ["${XG_GAME_ROOT}/src/main/shared.c"])],
                    )

    def test_inventory_keeps_module_sources_separate(self):
        checkout = Path(__file__).resolve().parents[1]
        modules = {"alpha": "first", "beta": "second"}
        with tempfile.TemporaryDirectory(dir=checkout) as temp:
            root = Path(temp) / "checkout"
            for module, name in modules.items():
                source = root / "src" / module / f"{name}.c"
                source.parent.mkdir(parents=True)
                source.write_text("/* Synthetic source. */\n", encoding="utf-8")

            for version in ("us", "jp"):
                config = root / "config" / version
                config.mkdir(parents=True)
                (config / "disc.yaml").write_text(
                    "files:\n  - name: alpha\n  - name: beta\n", encoding="utf-8"
                )
                for module, name in modules.items():
                    (config / f"{module}.yaml").write_text(
                        f"segments:\n  - subsegments:\n      - [0, c, {name}]\n",
                        encoding="utf-8",
                    )

            output = Path(temp) / "generated/sources.cmake"
            with patch.object(pc_sources, "ROOT", root):
                pc_sources.write(output)

            generated = output.read_text(encoding="utf-8")
            for version in ("US", "JP"):
                with self.subTest(version=version):
                    module_lists = re.findall(rf"\bset\(XG_MODULES_{version}(?=\s|\))([^)]*)\)", generated)
                    self.assertEqual(len(module_lists), 1)
                    self.assertCountEqual(module_lists[0].split(), modules.keys())

                    source_lists = re.findall(rf"\bset\(XG_SOURCES_{version}_([^\s)]+)([^)]*)\)", generated)
                    self.assertCountEqual(
                        [(module, tuple(body.split())) for module, body in source_lists],
                        [(module, (f"${{XG_GAME_ROOT}}/src/{module}/{name}.c",)) for module, name in modules.items()],
                    )


    def test_inventory_keeps_region_sources_separate(self):
        checkout = Path(__file__).resolve().parents[1]
        region_sources = {"us": "us_only", "jp": "jp_only"}
        with tempfile.TemporaryDirectory(dir=checkout) as temp:
            root = Path(temp) / "checkout"
            source_dir = root / "src/main"
            source_dir.mkdir(parents=True)
            for name in region_sources.values():
                (source_dir / f"{name}.c").write_text("/* Synthetic source. */\n", encoding="utf-8")

            for version, name in region_sources.items():
                config = root / "config" / version
                config.mkdir(parents=True)
                (config / "disc.yaml").write_text("files:\n  - name: main\n", encoding="utf-8")
                (config / "main.yaml").write_text(
                    f"segments:\n  - subsegments:\n      - [0, c, {name}]\n",
                    encoding="utf-8",
                )

            output = Path(temp) / "generated/sources.cmake"
            with patch.object(pc_sources, "ROOT", root):
                pc_sources.write(output)

            generated = output.read_text(encoding="utf-8")
            for version, name in region_sources.items():
                with self.subTest(version=version):
                    variable = f"XG_SOURCES_{version.upper()}_main"
                    main_lists = re.findall(rf"\bset\({variable}(?=\s|\))([^)]*)\)", generated)
                    self.assertEqual(len(main_lists), 1)
                    self.assertEqual(main_lists[0].split(), [f"${{XG_GAME_ROOT}}/src/main/{name}.c"])

    def test_inventory_replaced_when_region_selection_changes(self):
        checkout = Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory(dir=checkout) as temp:
            root = Path(temp) / "checkout"
            source_dir = root / "src/main"
            source_dir.mkdir(parents=True)
            for name in ("old_pick", "new_pick"):
                (source_dir / f"{name}.c").write_text("/* Synthetic source. */\n", encoding="utf-8")

            def select(version, name):
                (root / "config" / version / "main.yaml").write_text(
                    f"segments:\n  - subsegments:\n      - [0, c, {name}]\n",
                    encoding="utf-8",
                )

            for version in ("us", "jp"):
                config = root / "config" / version
                config.mkdir(parents=True)
                (config / "disc.yaml").write_text("files:\n  - name: main\n", encoding="utf-8")
                select(version, "old_pick")

            def main_list(generated, version):
                variable = f"XG_SOURCES_{version}_main"
                lists = re.findall(rf"\bset\({variable}(?=\s|\))([^)]*)\)", generated)
                return [body.split() for body in lists]

            old_entry = ["${XG_GAME_ROOT}/src/main/old_pick.c"]
            new_entry = ["${XG_GAME_ROOT}/src/main/new_pick.c"]
            output = Path(temp) / "generated/sources.cmake"
            with patch.object(pc_sources, "ROOT", root):
                pc_sources.write(output)
                first_bytes = output.read_bytes()
                first = first_bytes.decode("utf-8")
                for version in ("US", "JP"):
                    with self.subTest(version=version, contract="first write"):
                        self.assertEqual(main_list(first, version), [old_entry])

                select("us", "new_pick")
                pc_sources.write(output)

            second_bytes = output.read_bytes()
            second = second_bytes.decode("utf-8")
            with self.subTest(version="US", contract="selection replaced"):
                self.assertEqual(main_list(second, "US"), [new_entry])
            with self.subTest(version="JP", contract="selection kept"):
                self.assertEqual(main_list(second, "JP"), [old_entry])
            with self.subTest(contract="output rewritten"):
                self.assertNotEqual(second_bytes, first_bytes)

    def test_inventory_keeps_declared_source_order(self):
        checkout = Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory(dir=checkout) as temp:
            root = Path(temp) / "checkout"
            source_dir = root / "src/main"
            source_dir.mkdir(parents=True)
            # Created in an order that is neither alphabetical nor the declared one.
            for name in ("mid_data", "zeta", "alpha"):
                (source_dir / f"{name}.c").write_text("/* Synthetic source. */\n", encoding="utf-8")

            for version in ("us", "jp"):
                config = root / "config" / version
                config.mkdir(parents=True)
                (config / "disc.yaml").write_text("files:\n  - name: main\n", encoding="utf-8")
                # List and dict forms; a data-only file; zeta named again by a later section.
                (config / "main.yaml").write_text(
                    "segments:\n"
                    "  - subsegments:\n"
                    "      - [0, c, zeta]\n"
                    "      - {start: 4, type: c, name: alpha}\n"
                    "      - [8, .data, mid_data]\n"
                    "      - [12, .rodata, zeta]\n",
                    encoding="utf-8",
                )

            declared = [source_dir / "zeta.c", source_dir / "alpha.c", source_dir / "mid_data.c"]
            output = Path(temp) / "generated/sources.cmake"
            with patch.object(pc_sources, "ROOT", root):
                for version in ("us", "jp"):
                    with self.subTest(version=version, contract="modules"):
                        self.assertEqual(pc_sources.modules(version), {"main": declared})
                pc_sources.write(output)

            generated = output.read_text(encoding="utf-8")
            expected = [
                "${XG_GAME_ROOT}/src/main/zeta.c",
                "${XG_GAME_ROOT}/src/main/alpha.c",
                "${XG_GAME_ROOT}/src/main/mid_data.c",
            ]
            for version in ("US", "JP"):
                with self.subTest(version=version, contract="write"):
                    main_lists = re.findall(rf"\bset\(XG_SOURCES_{version}_main(?=\s|\))([^)]*)\)", generated)
                    self.assertEqual(len(main_lists), 1)
                    body = main_lists[0].split()
                    self.assertEqual(body, expected)
                    self.assertEqual(body.count("${XG_GAME_ROOT}/src/main/zeta.c"), 1)


if __name__ == "__main__":
    unittest.main()
