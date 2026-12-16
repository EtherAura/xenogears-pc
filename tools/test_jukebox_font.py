#!/usr/bin/env python3
"""Check the shipped Cyrillic fallback on the stock US menu font."""

import ast
from pathlib import Path
import re
import struct
import unittest

import jukebox_font
import l10n


ROOT = Path(__file__).resolve().parents[1]
UI = ROOT / "port/src/ui"
HOLD_CONFIRM = "Text speed while holding confirm"
LABEL_BUDGET = 224
PIXEL_BITS = (7, 6, 5, 4, 3, 2, 1, 0, 15, 14, 13, 12)


def settings_labels():
    source = (UI / "options.cpp").read_text(encoding="utf-8")
    quoted = r'"(?:[^"\\]|\\.)*"'
    marked = rf'N_\(({quoted})\)'
    labels = re.findall(
        rf'\b(?:add|addText|known)\(\s*{quoted},\s*{marked}',
        source,
    )
    labels += re.findall(rf'\brow\(({quoted})', source)
    for body in re.findall(r'\b(?:statNames|rewardNames|cheatNames)\[\]\s*=\s*\{(.*?)\};',
                           source, re.DOTALL):
        labels.extend(re.findall(marked, body))
    return {ast.literal_eval(label) for label in labels}


class JukeboxFontTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        data = (ROOT / "port/third_party/jukebox-font/glyphs.bin").read_bytes()
        cls.glyphs = {chr(code): rows for code, *rows in struct.iter_unpack("<I11H", data)}

    def ink_rows(self, character):
        return {index for index, bits in enumerate(self.glyphs[character]) if bits}

    def test_cyrillic_baseline(self):
        for character in "АН":
            with self.subTest(character=character):
                self.assertEqual(self.ink_rows(character), set(range(1, 10)))
        for character in "ан":
            with self.subTest(character=character):
                self.assertEqual(self.ink_rows(character), set(range(3, 10)))

    def test_cyrillic_descenders_and_accents(self):
        for character in "ДЦЩру":
            with self.subTest(character=character):
                self.assertTrue({9, 10} <= self.ink_rows(character))
        for character in "Йй":
            with self.subTest(character=character):
                self.assertTrue({0, 9} <= self.ink_rows(character))
                self.assertNotIn(10, self.ink_rows(character))

    def test_russian_settings_width(self):
        assets = (UI / "assets.cpp").read_text(encoding="utf-8")
        narrow = ast.literal_eval(re.search(r'\busNarrow\[\] = (".*?");', assets)[1])
        translations = {entry.key: entry.msgstr for entry in l10n.read_po(UI / "lang/ru.po")
                        if l10n.usable(entry) is None}
        labels = settings_labels()
        self.assertIn(HOLD_CONFIRM, labels)
        self.assertIn(HOLD_CONFIRM, translations)

        def advance(character):
            if character in narrow:
                return 8
            if character not in self.glyphs or not jukebox_font.proportional(ord(character)):
                return 12
            rows = self.glyphs[character]
            width = max((column + 1 for column, bit in enumerate(PIXEL_BITS)
                         if any(row & (1 << bit) for row in rows)), default=0)
            if not width:
                return 12
            if 0x0400 <= ord(character) <= 0x052F:
                return width + 2
            return max(8, width + 2)

        widths = [(sum(advance(character) for character in translations[label]), label)
                  for label in labels if label in translations]
        widest, label = max(widths)
        self.assertLessEqual(widest, LABEL_BUDGET, f"{label} / {translations[label]}")


if __name__ == "__main__":
    unittest.main()
