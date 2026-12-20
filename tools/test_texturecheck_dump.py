"""Check texture keys and synthetic dump records without a game build or GPU."""

import json
import tempfile
import unittest
from pathlib import Path

import png
import texturecheck


class KeyTest(unittest.TestCase):
    def test_fnv1a_64(self):
        for data, expected in (
            (b"", "cbf29ce484222325"),
            (b"a", "af63dc4c8601ec8c"),
            (b"foobar", "85944171f73967e8"),
            (b"\x00\xff", "0831c907b4ea2b60"),
        ):
            with self.subTest(data=data):
                self.assertEqual(texturecheck.key(data), expected)


# The same 3x2 patch in all three formats. The second row includes semi-transparent
# blue and black, then an opaque mixed colour with five-bit components 17, 10, 22.
WORDS = bytes.fromhex("0000 1f00 e003 00fc 0080 5159")
RGBA = bytes.fromhex("00000000 ff0000ff 00ff00ff 0000ff80 00000080 8c52b5ff")
INDICES_4 = bytes.fromhex("000000ff 010101ff 020202ff 030303ff 040404ff 0f0f0fff")
INDICES_8 = bytes.fromhex("000000ff 010101ff 020202ff 030303ff 040404ff ffffffff")


class DumpTest(unittest.TestCase):
    def setUp(self):
        self.directory = Path(self.enterContext(tempfile.TemporaryDirectory(dir=texturecheck.ROOT)))
        # Fixed keys cover the domain tags and little-endian sizes as well as the payloads.
        self.records = [
            self.write_texture(4, bytes([0, 1, 2, 3, 4, 15]), "8a96cc75138c5f50",
                               palette_key="ddcf85faaf1d20c0", indices=INDICES_4),
            self.write_texture(8, bytes([0, 1, 2, 3, 4, 255]), "41cb1cd3857a564c",
                               palette_key="f4a10d64360a2dd7", indices=INDICES_8),
            self.write_texture(15, WORDS, "77eb2fb95dd30550"),
        ]
        self.write_observations()

    def write_texture(self, depth, texels, texel_key, *, palette_key="0000000000000000", indices=None):
        record = {
            "schema": "xg-texture-dump-1", "width": 3, "height": 2, "depth": depth,
            "texel_key": texel_key, "palette_key": palette_key,
            "texels": f"{depth}.bin", "rgba": f"{depth}.png", "palette": "", "indices": "",
        }
        (self.directory / record["texels"]).write_bytes(texels)
        png.write(self.directory / record["rgba"], 3, 2, RGBA)
        if indices is not None:
            # Put the mixed colour in the last slot of each palette.
            palette = WORDS[:-2] + bytes(2 * ((1 << depth) - 6)) + WORDS[-2:]
            record["palette"] = f"{depth}.clut.bin"
            record["indices"] = f"{depth}.indices.png"
            (self.directory / record["palette"]).write_bytes(palette)
            png.write(self.directory / record["indices"], 3, 2, indices)
        return record

    def write_observations(self):
        lines = "".join(json.dumps(record) + "\n" for record in self.records)
        (self.directory / "observations.jsonl").write_text(lines, encoding="utf-8")

    def test_accepts_all_depths(self):
        self.assertEqual(texturecheck.verify_dump(self.directory), self.records)

    def test_wrong_texel_key(self):
        self.records[0]["texel_key"] = "8a96cc75138c5f51"
        self.write_observations()
        with self.assertRaises(AssertionError):
            texturecheck.verify_dump(self.directory)

    def test_wrong_palette_key(self):
        self.records[1]["palette_key"] = "f4a10d64360a2dd6"
        self.write_observations()
        with self.assertRaises(AssertionError):
            texturecheck.verify_dump(self.directory)

    def test_wrong_index_pixel(self):
        pixels = INDICES_4[:-4] + bytes([14, 14, 14, 255])
        png.write(self.directory / self.records[0]["indices"], 3, 2, pixels)
        with self.assertRaises(AssertionError):
            texturecheck.verify_dump(self.directory)

    def test_wrong_rgba_pixel(self):
        pixels = RGBA[:-4] + bytes([141, 82, 181, 255])
        png.write(self.directory / self.records[2]["rgba"], 3, 2, pixels)
        with self.assertRaises(AssertionError):
            texturecheck.verify_dump(self.directory)

    def test_leftover_tmp(self):
        (self.directory / "4.png.tmp").touch()
        with self.assertRaises(AssertionError):
            texturecheck.verify_dump(self.directory)


if __name__ == "__main__":
    unittest.main()
