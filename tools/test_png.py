#!/usr/bin/env python3
"""tools/png.py: its reader against a plain per-byte decoder on pictures filtered every way, its writer
against the bytes the tools' own writers made, the rows asked for alone, damaged files refused. No game,
no disc; Pillow, where installed, reads what it writes."""

from __future__ import annotations

import io
import os
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import hirescheck  # noqa: E402
import make_icon  # noqa: E402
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

    def test_zero_width_is_refused(self):
        with self.assertRaisesRegex(ValueError, "width"):
            png.encode(0, 2, b"", png.RGBA)

    def test_zero_height_is_refused(self):
        with self.assertRaisesRegex(ValueError, "height"):
            png.encode(2, 0, b"", png.RGBA)

    def test_zero_height_with_empty_rows_is_refused(self):
        with self.assertRaisesRegex(ValueError, "height"):
            png.encode(2, 0, [], png.RGBA)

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


class HiresFramesTests(unittest.TestCase):
    def test_exit_status_for_256_differences(self):
        tools_dir = Path(__file__).resolve().parent
        command = [sys.executable, "-B", str(tools_dir / "hirescheck.py"), "frames"]
        with tempfile.TemporaryDirectory() as t:
            before = Path(t) / "1x"
            after = Path(t) / "hires"
            before.mkdir()
            after.mkdir()
            for index in range(256):
                name = f"frame_{index}.png"
                png.write(before / name, 1, 1, b"\x00\x00\x00", png.RGB)
                png.write(after / name, 1, 1, b"\xff\x00\x00", png.RGB)

            result = subprocess.run([*command, str(before), str(after)], cwd=tools_dir.parent,
                                    capture_output=True, text=True)
            self.assertIn("hirescheck: 256 errors", result.stdout, result.stderr)
            self.assertNotEqual(result.returncode, 0, result.stdout)

            matching = Path(t) / "matching"
            matching.mkdir()
            shutil.copyfile(before / "frame_0.png", matching / "frame_0.png")
            result = subprocess.run([*command, str(before), str(matching)], cwd=tools_dir.parent,
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn("hirescheck: pass", result.stdout)


class HiresAlignTests(unittest.TestCase):
    def test_block_centers_and_mismatch_classes(self):
        width, height = 5, 3
        background = bytes((10, 20, 30))
        lo_pixels = [background] * (width * height)
        lo_pixels[0] = bytes((40, 50, 60))

        centers = lo_pixels.copy()
        # (0, 1) touches the different color at (0, 0). For (1, 1), it is only diagonal.
        centers[width] = centers[width + 1] = bytes((10, 20, 31))

        top_left = bytes((70, 80, 90))
        top_right = bytes((100, 110, 120))
        bottom_left = bytes((130, 140, 150))
        hi_rows = []
        for y in range(height):
            row = centers[y * width:(y + 1) * width]
            hi_rows.append((top_left + top_right) * width)
            hi_rows.append(b"".join(bottom_left + center for center in row))

        with tempfile.TemporaryDirectory() as t:
            lo_path = Path(t) / "frame_0.png"
            hi_path = Path(t) / "hires_0.png"
            png.write(lo_path, width, height, b"".join(lo_pixels), png.RGB)
            png.write(hi_path, width * 2, height * 2, hi_rows, png.RGB)
            self.assertEqual(hirescheck.align_one(hi_path, lo_path, 0), (15, 1, 1, 2))

    def test_tolerance_summary(self):
        with tempfile.TemporaryDirectory() as t:
            directory = Path(t)
            png.write(directory / "frame_0.png", 3, 3, bytes(3 * 3 * 3), png.RGB)
            hires = bytearray(6 * 6 * 3)
            hires[(3 * 6 + 3) * 3] = 1  # Sample of the center pixel's 2x2 block.
            png.write(directory / "hires_0.png", 6, 6, hires, png.RGB)

            for tol, label, inside in ((1, "1 within tolerance", 0), (0, "0 exact", 1)):
                with self.subTest(tol=tol):
                    with redirect_stdout(io.StringIO()) as output:
                        hirescheck.align(directory, tol=tol, worst=0)
                    summary = output.getvalue().splitlines()[0]
                    self.assertIn(label, summary)
                    self.assertIn(f"inside {inside} (", summary)


class IconTests(unittest.TestCase):
    def test_check_cli(self):
        with tempfile.TemporaryDirectory() as t:
            root = Path(t)
            tools_dir = root / "tools"
            tools_dir.mkdir()
            source_dir = Path(__file__).resolve().parent
            for name in ("make_icon.py", "png.py"):
                shutil.copyfile(source_dir / name, tools_dir / name)

            cmake_dir = root / "port" / "cmake"
            cmake_dir.mkdir(parents=True)
            svg = cmake_dir / "xenogears.svg"
            ico = cmake_dir / "xenogears.ico"
            command = [sys.executable, "-B", str(tools_dir / "make_icon.py")]
            result = subprocess.run(command, cwd=root, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            current = {path: path.read_bytes() for path in (svg, ico)}
            fixed_mtime_ns = 1_000_000_000_000_000_000

            for case, stale, missing in (("current", None, False), ("stale SVG", svg, False),
                                         ("stale ICO", ico, False), ("missing SVG", svg, True)):
                with self.subTest(case=case):
                    expected = current.copy()
                    if missing:
                        stale.unlink()
                        del expected[stale]
                    elif stale is not None:
                        expected[stale] += b"stale"
                        stale.write_bytes(expected[stale])

                    for path in expected:
                        os.utime(path, ns=(fixed_mtime_ns, fixed_mtime_ns))
                    result = subprocess.run([*command, "--check"], cwd=root, capture_output=True, text=True)
                    if stale is None:
                        self.assertEqual(result.returncode, 0, result.stderr)
                        self.assertIn("make_icon: ok", result.stdout)
                    else:
                        self.assertEqual(result.returncode, 1, result.stderr)
                        self.assertIn(str(stale.relative_to(root)), result.stderr)
                        other = ico if stale == svg else svg
                        self.assertNotIn(str(other.relative_to(root)), result.stderr)

                    for path, data in expected.items():
                        self.assertEqual(path.read_bytes(), data, path.name)
                        self.assertEqual(path.stat().st_mtime_ns, fixed_mtime_ns, path.name)
                    if missing:
                        self.assertFalse(stale.exists())

                if stale is not None and not missing:
                    stale.write_bytes(current[stale])

    @staticmethod
    def synthetic_rgba(size: int) -> bytes:
        pixels = bytearray()
        nonzero_alphas = (1, 128, 255)
        for y in range(size):
            # Vary the transparent bits by row, including in the last occupied byte.
            transparent = (1 + y % 7, size - 1 - y % 7)
            for x in range(size):
                alpha = 0 if x in transparent else nonzero_alphas[(x + y) % 3]
                pixels.extend(((size + x + 3 * y) % 256,
                               (17 + 5 * x + y) % 256,
                               (91 + 3 * x + 7 * y) % 256, alpha))
        return bytes(pixels)

    def test_ico_directory_and_payloads(self):
        sizes = make_icon.ICO_SIZES
        fixture = {size: self.synthetic_rgba(size) for size in sizes}
        with patch.object(make_icon, "render_rgba", side_effect=fixture.__getitem__):
            ico = make_icon.build_ico()

        reserved, kind, count = struct.unpack_from("<HHH", ico)
        self.assertEqual((reserved, kind, count), (0, 1, len(sizes)))
        self.assertIn(256, sizes)
        self.assertTrue(any(size < 256 and size % 32 for size in sizes))
        next_offset = 6 + 16 * count
        for index, size in enumerate(sizes):
            with self.subTest(size=size):
                width, height, colours, reserved, planes, bpp, length, offset = struct.unpack_from(
                    "<BBBBHHII", ico, 6 + 16 * index)
                dimension = 0 if size == 256 else size
                self.assertEqual((width, height, colours, reserved, planes, bpp),
                                 (dimension, dimension, 0, 0, 1, 32))
                self.assertEqual(offset, next_offset)
                next_offset = offset + length
                payload = ico[offset:next_offset]
                self.assertEqual(len(payload), length)
                if size == 256:
                    self.assertTrue(payload.startswith(png.SIGNATURE))
                    self.assertEqual(png.header(payload).kind, png.RGBA)
                    self.assertEqual(png.rgba(payload), (256, 256, fixture[size]))
                else:
                    self.check_dib(payload, size, fixture[size])
        self.assertEqual(next_offset, len(ico))

    def check_dib(self, payload: bytes, size: int, rgba: bytes):
        xor_stride = size * 4
        mask_stride = ((size + 31) // 32) * 4
        mask_start = 40 + size * xor_stride
        self.assertEqual(len(payload), mask_start + size * mask_stride)
        self.assertEqual(struct.unpack_from("<IiiHHIIiiII", payload),
                         (40, size, 2 * size, 1, 32, 0, size * (xor_stride + mask_stride), 0, 0, 0, 0))

        for stored_row, y in enumerate(reversed(range(size))):
            source = rgba[y * xor_stride:(y + 1) * xor_stride]
            bgra = b"".join(bytes((b, g, r, a)) for r, g, b, a in struct.iter_unpack("4B", source))
            xor_offset = 40 + stored_row * xor_stride
            self.assertEqual(payload[xor_offset:xor_offset + xor_stride], bgra, f"XOR row {y}")

            mask_bits = "".join("1" if alpha == 0 else "0" for alpha in source[3::4])
            mask = int(mask_bits.ljust(8 * mask_stride, "0"), 2).to_bytes(mask_stride, "big")
            mask_offset = mask_start + stored_row * mask_stride
            self.assertEqual(payload[mask_offset:mask_offset + mask_stride], mask, f"AND row {y}")


if __name__ == "__main__":
    unittest.main()
