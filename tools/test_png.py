#!/usr/bin/env python3
"""tools/png.py: its reader against a plain per-byte decoder on pictures filtered every way, its writer
against the bytes the tools' own writers made, the rows asked for alone, damaged files refused. No game,
no disc; Pillow, where installed, reads what it writes."""

from __future__ import annotations

import random
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import png  # noqa: E402


def chunk(kind: bytes, body: bytes) -> bytes:
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))


def paeth(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else b if pb <= pc else c


def predict(f: int, row, prev, i: int, step: int) -> int:
    a = row[i - step] if i >= step else 0
    b = prev[i]
    c = prev[i - step] if i >= step else 0
    return (0, a, b, (a + b) // 2, paeth(a, b, c))[f]


def filtered(rows: list[bytes], filters: list[int], step: int) -> bytes:
    """The image data of rows, each stored with its filter (PNG's own definition, byte by byte)."""
    out, prev = bytearray(), bytes(len(rows[0]))
    for row, f in zip(rows, filters):
        out.append(f)
        out += bytes((row[i] - predict(f, row, prev, i, step)) & 255 for i in range(len(row)))
        prev = row
    return bytes(out)


def picture(w: int, h: int, bits: int, kind: int, raw: bytes, idats: int = 1) -> bytes:
    data = zlib.compress(raw)
    cut = max(1, len(data) // idats)
    parts = [data[i:i + cut] for i in range(0, len(data), cut)]
    return (png.SIGNATURE + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, bits, kind, 0, 0, 0))
            + b"".join(chunk(b"IDAT", p) for p in parts) + chunk(b"IEND", b""))


def old_writer(w: int, h: int, pixels: bytes, kind: int, level: int, channels: int) -> bytes:
    """What redux.write_png, beetle.write_png, beetle_pack.write_rgba, moviepack_bench.stored_png,
    make_icon.encode_png and artpack.png_write each wrote (one IDAT, every row filter 0)."""
    stride = w * channels
    raw = b"".join(b"\0" + pixels[y * stride:(y + 1) * stride] for y in range(h))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, kind, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, level)) + chunk(b"IEND", b""))


class ReadTests(unittest.TestCase):
    def test_every_filter_kind_and_depth(self):
        rng = random.Random(7)
        for kind in (png.GRAY, png.RGB, png.INDEXED, png.GRAY_ALPHA, png.RGBA):
            for bits in ((8,) if kind == png.INDEXED else (8, 16)):
                for w, h in ((1, 1), (3, 5), (17, 9)):
                    step = max(1, png.CHANNELS[kind] * bits // 8)
                    stride = w * png.CHANNELS[kind] * bits // 8
                    rows = [bytes(rng.randrange(256) for _ in range(stride)) for _ in range(h)]
                    filters = [rng.randrange(5) for _ in range(h)]
                    data = picture(w, h, bits, kind, filtered(rows, filters, step), idats=3)
                    pic = png.read(data)
                    self.assertEqual((pic.width, pic.height, pic.bits, pic.kind), (w, h, bits, kind))
                    self.assertEqual(pic.rows, rows, (kind, bits, w, h, filters))

    def test_rows_asked_for(self):
        rng = random.Random(3)
        w, h = 11, 12
        rows = [bytes(rng.randrange(256) for _ in range(w * 3)) for _ in range(h)]
        for filters in ([1] * h, [2] * h, [rng.randrange(5) for _ in range(h)], [0, 1, 2, 3, 4] * 2 + [2, 1]):
            data = picture(w, h, 8, png.RGB, filtered(rows, filters, 3))
            for want in ([0], [h - 1], [2, 7], [], list(range(h))):
                got = png.read(data, want=want).rows
                self.assertEqual(got, [rows[y] if y in want else None for y in range(h)], (filters, want))

    def test_rgb_and_rgba(self):
        rng = random.Random(5)
        w, h = 6, 4
        for kind, n in ((png.GRAY, 1), (png.GRAY_ALPHA, 2), (png.RGB, 3), (png.RGBA, 4)):
            px = bytes(rng.randrange(256) for _ in range(w * h * n))
            data = png.encode(w, h, px, kind)
            want = bytearray()
            for i in range(w * h):
                p = px[i * n:(i + 1) * n]
                want += (bytes((p[0], p[0], p[0], 255)) if n == 1 else bytes((p[0], p[0], p[0], p[1])) if n == 2
                         else bytes((*p, 255)) if n == 3 else p)
            self.assertEqual(png.rgba(data), (w, h, bytes(want)), kind)
            if kind == png.RGB:
                self.assertEqual(png.rgb(data), (w, h, px))
            else:
                with self.assertRaises(png.PngError):
                    png.rgb(data)
        with self.assertRaises(png.PngError):
            png.rgba(png.encode(2, 2, bytes(4), png.INDEXED))

    def test_header_and_stream(self):
        data = png.encode(5, 3, bytes(5 * 3 * 3), png.RGB)
        head = png.header(data)
        self.assertEqual(head[:5], (5, 3, 8, png.RGB, 0))
        self.assertEqual(head.ihdr, data[16:29])
        with tempfile.TemporaryDirectory() as t:
            p = Path(t) / "a.png"
            p.write_bytes(data)
            self.assertEqual(png.header(p), head)
            self.assertEqual(png.stream(p), (head, b"".join(b"\0" + bytes(15) for _ in range(3))))
            p.write_bytes(b"not a png at all, but long enough for a header....")
            self.assertIsNone(png.header(p))
        self.assertIsNone(png.header(data[:20]))

    def test_damage_is_refused(self):
        good = png.encode(4, 4, bytes(range(48)), png.RGB)
        crc = bytearray(good)
        crc[30] ^= 1  # the IHDR's CRC
        cases = {
            "not a png": b"GIF89a" + good[6:],
            "crc": bytes(crc),
            "cut short": good[:45],
            "no ihdr": png.SIGNATURE + chunk(b"IDAT", zlib.compress(b"\0" * 13)) + chunk(b"IEND", b""),
            "rows of another size": picture(4, 4, 8, png.RGB, b"\0" * 12 * 4),
            "filter 5": picture(1, 1, 8, png.GRAY, b"\5\0"),
            "colour type 5": png.SIGNATURE + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 5, 0, 0, 0)),
            "not deflate": png.SIGNATURE + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 0, 0, 0, 0))
            + chunk(b"IDAT", b"no zlib here") + chunk(b"IEND", b""),
            "interlaced": png.SIGNATURE + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 0, 0, 0, 1))
            + chunk(b"IDAT", zlib.compress(b"\0\0")) + chunk(b"IEND", b""),
        }
        for what, data in cases.items():
            with self.assertRaises(png.PngError, msg=what):
                png.read(data)
        self.assertEqual(png.read(bytes(crc), crc=False).width, 4)  # the CRC alone, when not asked


class WriteTests(unittest.TestCase):
    def test_same_bytes_as_the_tools_writers(self):
        rng = random.Random(11)
        for kind, n, level in ((png.RGB, 3, 6), (png.RGBA, 4, 6), (png.RGB, 3, 0), (png.RGBA, 4, 9)):
            w, h = 7, 5
            px = bytes(rng.randrange(256) for _ in range(w * h * n))
            old = old_writer(w, h, px, kind, level, n)
            self.assertEqual(png.encode(w, h, px, kind, level=level), old)
            self.assertEqual(png.encode(w, h, [px[y * w * n:(y + 1) * w * n] for y in range(h)], kind, level=level), old)
        # zlib's default level is its level 6 (beetle_texmeasure.png_bytes left it out)
        px = bytes(rng.randrange(256) for _ in range(4 * 4 * 4))
        self.assertEqual(png.encode(4, 4, px), old_writer(4, 4, px, png.RGBA, 6, 4))

    def test_wrong_sizes_are_refused(self):
        with self.assertRaises(ValueError):
            png.encode(2, 2, bytes(15), png.RGBA)
        with self.assertRaises(ValueError):
            png.encode(2, 2, [bytes(8), bytes(7)], png.RGBA)

    def test_round_trip_and_pillow(self):
        rng = random.Random(13)
        w, h = 9, 6
        px = bytes(rng.randrange(256) for _ in range(w * h * 4))
        with tempfile.TemporaryDirectory() as t:
            p = Path(t) / "rt.png"
            png.write(p, w, h, px, png.RGBA, level=9)
            self.assertEqual(png.rgba(p), (w, h, px))
            try:
                from PIL import Image
            except ImportError:
                return
            with Image.open(p) as im:
                self.assertEqual((im.size, im.mode, im.tobytes()), ((w, h), "RGBA", px))
            Image.frombytes("RGB", (w, h), px[:w * h * 3]).save(Path(t) / "pil.png", optimize=True)
            self.assertEqual(png.rgb(Path(t) / "pil.png"), (w, h, px[:w * h * 3]))


if __name__ == "__main__":
    unittest.main()
