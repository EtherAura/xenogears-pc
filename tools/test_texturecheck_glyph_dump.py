"""Check synthetic glyph dumps without a game build or GPU."""

import json
import tempfile
import unittest
from pathlib import Path

import png
import texturecheck


# FNV-1a of xgtex1, depth, little-endian dimensions 2x1 and indices [0, last].
# Include the out-of-range indices so only the index limit can reject them.
KEYS = {
    (4, 3): "c8ad00f80abe148a",
    (4, 4): "c8acfbf80abe0c0b",
    (4, 15): "c8acf4f80abe0026",
    (4, 16): "c8ad0ff80abe2e07",
    (8, 255): "88cef27c34cfbeba",
}


class GlyphDumpTest(unittest.TestCase):
    def write_dump(self, depth, limit, pixel, *, png_size=(2, 1), key=None):
        directory = Path(self.enterContext(tempfile.TemporaryDirectory(dir=texturecheck.ROOT)))
        if key is None:
            key = KEYS[depth, pixel[0]]
        record = {
            "schema": "xg-glyph-dump-1", "width": 2, "height": 1,
            "depth": depth, "index_limit": limit, "key": key,
        }
        png.write(directory / f"{key}.indices.png", *png_size, bytes((0, 0, 0, 255, *pixel)))
        (directory / "observations.jsonl").write_text(json.dumps(record) + "\n", encoding="utf-8")
        return directory, record

    def test_highest_permitted_index(self):
        for depth, limit, index in ((4, 4, 3), (4, 16, 15), (8, 256, 255)):
            with self.subTest(depth=depth, limit=limit):
                directory, record = self.write_dump(depth, limit, (index, index, index, 255))
                self.assertEqual(texturecheck.verify_glyph_dump(directory), [record])

    def test_index_at_limit(self):
        for limit in (4, 16):
            with self.subTest(limit=limit):
                directory, _ = self.write_dump(4, limit, (limit, limit, limit, 255))
                with self.assertRaises(AssertionError):
                    texturecheck.verify_glyph_dump(directory)

    def test_nonopaque_pixel(self):
        directory, _ = self.write_dump(4, 4, (3, 3, 3, 254))
        with self.assertRaises(AssertionError):
            texturecheck.verify_glyph_dump(directory)

    def test_nongrayscale_pixel(self):
        for pixel in ((3, 2, 3, 255), (3, 3, 2, 255)):
            with self.subTest(pixel=pixel):
                directory, _ = self.write_dump(4, 4, pixel)
                with self.assertRaises(AssertionError):
                    texturecheck.verify_glyph_dump(directory)

    def test_mismatched_dimensions(self):
        directory, _ = self.write_dump(4, 4, (3, 3, 3, 255), png_size=(1, 2))
        with self.assertRaises(AssertionError):
            texturecheck.verify_glyph_dump(directory)

    def test_wrong_key(self):
        directory, _ = self.write_dump(4, 4, (3, 3, 3, 255), key=KEYS[4, 15])
        with self.assertRaises(AssertionError):
            texturecheck.verify_glyph_dump(directory)


if __name__ == "__main__":
    unittest.main()
