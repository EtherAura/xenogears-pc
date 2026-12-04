#!/usr/bin/env python3
"""Test relocatable PC source lists with a synthetic engine mirror."""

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

            generated = output.read_text(encoding="utf-8")
            for version in ("US", "JP"):
                with self.subTest(version=version, contract="write"):
                    main_lists = re.findall(rf"\bset\(XG_SOURCES_{version}_main\s+([^)]*)\)", generated)
                    self.assertEqual(
                        [body.split() for body in main_lists],
                        [["${XG_GAME_ROOT}/src/main/shared.c"]],
                    )


if __name__ == "__main__":
    unittest.main()
