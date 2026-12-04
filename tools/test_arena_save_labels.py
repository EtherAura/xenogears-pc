#!/usr/bin/env python3
"""Check the local Party vs party save labels without running the game."""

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
            std::puts(arenaSaveLabel(1, first));
            std::puts(arenaSaveLabel(2, second));
        }
    }
    std::puts(arenaSaveLabel(0, false));
    std::puts(arenaSaveLabel(0, true));
}
''',
                text=True, check=True,
            )
            labels = subprocess.check_output([str(binary)], text=True).splitlines()
        self.assertEqual(labels, [
            "Player 1's save", "Player 2's save",
            "Player 1's save", "Side 2's save (COM)",
            "Side 1's save (COM)", "Player 2's save",
            "Side 1's save (COM)", "Side 2's save (COM)",
            "Memory card save", "Memory card save",
        ])

    def test_local_party_picker_wiring(self):
        arena = (UI / "arena.cpp").read_text(encoding="utf-8")
        party_block = re.search(r"\bvoid partyBlock\([^\n]*\) \{(.*?)\n\}", arena, re.S)
        self.assertIsNotNone(party_block)
        self.assertRegex(party_block[1], r"for \(int p = 0; p < 2; p\+\+\)")
        self.assertRegex(party_block[1], r"arenaSavesPanel\(p \+ 1, &record\[p\], pcVersusComSetting\(p\) != 0\)")
        picker = (UI / "arena_saves.cpp").read_text(encoding="utf-8")
        self.assertIn("opt::row(arenaSaveLabel(player, com));", picker)


if __name__ == "__main__":
    unittest.main()
