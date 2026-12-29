#!/usr/bin/env python3
"""Check the party pickers' row labels without running the game."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]
UI = ROOT / "port/src/ui"


class ArenaSaveLabels(unittest.TestCase):
    def test_labels(self):
        with tempfile.TemporaryDirectory(prefix="xg-arena-save-labels-") as temp:
            binary = Path(temp) / "arena_save_labels"
            subprocess.run(
                ["c++", "-std=c++17", "-I", str(UI), "-I", str(ROOT / "port/src"),
                 "-x", "c++", "-", "-o", str(binary)],
                input=r'''
#include "arena_save_label.h"
#include <cstdio>
#include <initializer_list>

int main() {
    for (bool first : {false, true}) {
        for (bool second : {false, true}) {
            std::puts(arenaPartyLabel(1, first));
            std::puts(arenaPartyLabel(2, second));
        }
    }
    std::puts(arenaPartyLabel(0, false));
    std::puts(arenaPartyLabel(0, true));
}
''',
                text=True, check=True,
            )
            labels = subprocess.check_output([str(binary)], text=True).splitlines()
        self.assertEqual(labels, [
            "Player 1's party", "Player 2's party",
            "Player 1's party", "Side 2's party (COM)",
            "Side 1's party (COM)", "Player 2's party",
            "Side 1's party (COM)", "Side 2's party (COM)",
            "Party", "Party",
        ])

    def test_local_party_picker_wiring(self):
        arena = (UI / "arena.cpp").read_text(encoding="utf-8")
        party_block = re.search(r"\bvoid partyBlock\([^\n]*\) \{(.*?)\n\}", arena, re.S)
        self.assertIsNotNone(party_block)
        self.assertRegex(party_block[1], r"for \(int p = 0; p < 2; p\+\+\)")
        self.assertRegex(party_block[1], r"arenaSavesPanel\(p \+ 1, &record\[p\], pcVersusComSetting\(p\) != 0, true\)")
        picker = (UI / "arena_saves.cpp").read_text(encoding="utf-8")
        self.assertIn("opt::row(arenaPartyLabel(player, com));", picker)

    def test_item_pickers_list_saves_only(self):
        picker = (UI / "arena_saves.cpp").read_text(encoding="utf-8")
        self.assertEqual(picker.count('opt::row(N_("Memory card save"));'), 2)
        saves_only = re.search(r"\bconst uint8_t\* saveBlockPicker\([^\n]*\) \{(.*?)\n\}", picker, re.S)
        self.assertIsNotNone(saves_only)
        self.assertNotIn("Ready-made heroes", saves_only[1])


if __name__ == "__main__":
    unittest.main()
