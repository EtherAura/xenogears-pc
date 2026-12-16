#!/usr/bin/env python3
"""PNG files for the tools, with Python's standard library alone (xg-89ft.53): the readers and writers
the frame dumps, the texture packs, the captures and the icon had each written for themselves, once.

    import png
    w, h, rgb = png.rgb(path)                 # an 8-bit RGB picture (the port's frame dumps, gpu/dump.c)
    w, h, rgba = png.rgba(path)               # 8-bit grey, grey and alpha, RGB or RGBA, as RGBA
    pic = png.read(path, want=[0, 7])         # any picture's rows unfiltered: all, or only those asked for
    head = png.header(path)                   # width, height, bit depth, colour type; None: not a PNG
    head, raw = png.stream(path)              # the header and the image data inflated, still filtered
    png.write(path, w, h, pixels, png.RGB)    # each row unfiltered, the image data in one IDAT
    data = png.encode(w, h, pixels, png.RGBA, level=9)

Pictures are read without interlace (what every writer here makes) and an indexed picture's rows are its
indices (no palette is applied). A file that is not one of these, or is damaged (a chunk's CRC, image
data that is not the rows' size, a filter that is not one of the five), raises PngError. The writers
make the same bytes the tools' own did: the IHDR, one IDAT of every row with filter 0 compressed at
zlib's level (its default, 6, unless given), the IEND.
"""

from __future__ import annotations

import struct
import zlib
from itertools import accumulate
from pathlib import Path
from typing import NamedTuple

SIGNATURE = b"\x89PNG\r\n\x1a\n"
GRAY, RGB, INDEXED, GRAY_ALPHA, RGBA = 0, 2, 3, 4, 6
CHANNELS = {GRAY: 1, RGB: 3, INDEXED: 1, GRAY_ALPHA: 2, RGBA: 4}


class PngError(ValueError):
    """Not a PNG these functions read, or a damaged one."""


class Header(NamedTuple):
    width: int
    height: int
    bits: int       # per channel (per index for an indexed picture)
    kind: int       # the colour type: GRAY, RGB, INDEXED, GRAY_ALPHA or RGBA
    interlace: int

    @property
    def stride(self) -> int:
        """A row's bytes, without its filter byte."""
        return (self.width * CHANNELS[self.kind] * self.bits + 7) // 8

    @property
    def step(self) -> int:
        """The filters' distance to the byte to the left: a pixel's bytes, at least one."""
        return max(1, CHANNELS[self.kind] * self.bits // 8)

    @property
    def ihdr(self) -> bytes:
        """The IHDR chunk's 13 bytes (compression and filter method 0, as in every PNG)."""
        return struct.pack(">IIBBBBB", self.width, self.height, self.bits, self.kind, 0, 0, self.interlace)


class Picture(NamedTuple):
    width: int
    height: int
    bits: int
    kind: int
    rows: list      # each row's bytes, unfiltered; None for a row read() was not asked for


def _load(source) -> tuple[bytes, str]:
    """The file's bytes and its name for messages: source is a path or the bytes themselves."""
    if isinstance(source, (bytes, bytearray, memoryview)):
        return bytes(source), "PNG data"
    return Path(source).read_bytes(), str(source)


def header(source) -> Header | None:
    """The picture's header from the first 33 bytes, or None when they are no PNG's (no signature, or
    no IHDR first). Nothing in it is checked: what a file declares, for tools that report it."""
    if isinstance(source, (bytes, bytearray, memoryview)):
        head = bytes(source[:33])
    else:
        with open(source, "rb") as f:
            head = f.read(33)
    if len(head) < 33 or head[:8] != SIGNATURE or head[12:16] != b"IHDR":
        return None
    w, h, bits, kind, _, _, interlace = struct.unpack(">IIBBBBB", head[16:29])
    return Header(w, h, bits, kind, interlace)


def chunks(source, crc: bool = True) -> list[tuple[bytes, bytes]]:
    """Every chunk to the IEND as (type, data); crc: each one's CRC checked."""
    data, name = _load(source)
    if data[:8] != SIGNATURE:
        raise PngError(f"{name}: not a PNG")
    out, at = [], 8
    while at + 12 <= len(data):
        length, kind = struct.unpack_from(">I4s", data, at)
        end = at + 12 + length
        if end > len(data):
            raise PngError(f"{name}: its {kind!r} chunk runs past the end of the file")
        body = data[at + 8:end - 4]
        if crc and zlib.crc32(kind + body) != struct.unpack_from(">I", data, end - 4)[0]:
            raise PngError(f"{name}: its {kind!r} chunk's checksum (CRC) does not match")
        out.append((kind, body))
        at = end
        if kind == b"IEND":
            break
    return out


def stream(source, crc: bool = True) -> tuple[Header, bytes]:
    """The header and the image data inflated: each row's filter byte and its bytes, as stored."""
    data, name = _load(source)
    head, idat = None, []
    for kind, body in chunks(data, crc):
        if kind == b"IHDR":
            if len(body) != 13:
                raise PngError(f"{name}: an IHDR of {len(body)} bytes")
            w, h, bits, colour, compression, filtering, interlace = struct.unpack(">IIBBBBB", body)
            if colour not in CHANNELS or compression or filtering:
                raise PngError(f"{name}: colour type {colour}, compression {compression}, filter method "
                               f"{filtering}: not a PNG layout")
            head = Header(w, h, bits, colour, interlace)
        elif kind == b"IDAT":
            idat.append(body)
    if head is None:
        raise PngError(f"{name}: no IHDR")
    try:
        raw = zlib.decompress(b"".join(idat))
    except zlib.error as e:
        raise PngError(f"{name}: its image data does not inflate ({e})") from None
    return head, raw


_MASKS: dict[int, tuple[int, int]] = {}


def _up(line: bytes, prev: bytes) -> bytes:
    """line + prev, byte by byte modulo 256 (the Up filter), on whole rows at once: the low seven bits
    of each byte add without reaching the next byte, the top bit is the two top bits and that carry."""
    n = len(line)
    if n not in _MASKS:
        _MASKS[n] = (int.from_bytes(b"\x7f" * n, "little"), int.from_bytes(b"\x80" * n, "little"))
    low, high = _MASKS[n]
    a, b = int.from_bytes(line, "little"), int.from_bytes(prev, "little")
    return (((a & low) + (b & low)) ^ ((a ^ b) & high)).to_bytes(n, "little")


def _unfilter_row(f: int, line: bytes, prev: bytes, step: int) -> bytes:
    if f == 0:
        return bytes(line)
    if f == 1:  # Sub: each byte plus the one a pixel to its left, a running sum per byte of the pixel
        out = bytearray(len(line))
        for k in range(min(step, len(line))):
            out[k::step] = bytes(v & 255 for v in accumulate(line[k::step]))
        return bytes(out)
    if f == 2:
        return _up(line, prev)
    out = bytearray(line)
    if f == 3:  # Average of the left and the upper byte
        for i in range(len(out)):
            left = out[i - step] if i >= step else 0
            out[i] = (out[i] + ((left + prev[i]) >> 1)) & 255
        return bytes(out)
    for i in range(len(out)):  # Paeth
        a = out[i - step] if i >= step else 0
        b = prev[i]
        c = prev[i - step] if i >= step else 0
        p = a + b - c
        pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
        out[i] = (out[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
    return bytes(out)


def unfilter(head: Header, raw: bytes, want=None, name: str = "PNG data") -> list:
    """The rows of stream()'s image data unfiltered. want: the row numbers needed (default all); the
    others are None, and only what they need of the rows above them is decoded."""
    if head.interlace:
        raise PngError(f"{name}: interlaced (not read here)")
    stride, step, h = head.stride, head.step, head.height
    if len(raw) != h * (stride + 1):
        raise PngError(f"{name}: {len(raw)} bytes of image data, not {h} rows of {stride} bytes and a filter byte")
    filters = raw[::stride + 1]
    bad = next((f for f in filters if f > 4), None)
    if bad is not None:
        raise PngError(f"{name}: filter type {bad}")
    # Which rows to decode: those wanted, and above each decoded row that adds the row above it (Up,
    # Average, Paeth) that row too, from the bottom up.
    decode = [want is None] * h
    if want is not None:
        for y in want:
            if 0 <= y < h:
                decode[y] = True
        for y in range(h - 1, 0, -1):
            if decode[y] and filters[y] >= 2:
                decode[y - 1] = True
    rows: list = [None] * h
    prev = bytes(stride)
    for y in range(h):
        if not decode[y]:
            prev = None
            continue
        at = y * (stride + 1) + 1
        row = _unfilter_row(filters[y], raw[at:at + stride], prev, step)
        rows[y] = row
        prev = row
    if want is not None:
        keep = set(want)
        rows = [r if y in keep else None for y, r in enumerate(rows)]
    return rows


def read(source, want=None, crc: bool = True) -> Picture:
    """The picture, its rows unfiltered (want: as unfilter's)."""
    data, name = _load(source)
    head, raw = stream(data, crc)
    return Picture(head.width, head.height, head.bits, head.kind, unfilter(head, raw, want, name))


def rgb(source, crc: bool = True) -> tuple[int, int, bytes]:
    """An 8-bit RGB picture (as port/src/gpu/dump.c writes the frames): its size and its pixels."""
    data, name = _load(source)
    pic = read(data, crc=crc)
    if (pic.bits, pic.kind) != (8, RGB):
        raise PngError(f"{name}: {pic.bits}-bit colour type {pic.kind}, not 8-bit RGB")
    return pic.width, pic.height, b"".join(pic.rows)


def rgba(source, crc: bool = True) -> tuple[int, int, bytes]:
    """An 8-bit grey, grey and alpha, RGB or RGBA picture as RGBA pixels (opaque where it has no alpha)."""
    data, name = _load(source)
    pic = read(data, crc=crc)
    if pic.bits != 8 or pic.kind == INDEXED:
        raise PngError(f"{name}: {pic.bits}-bit colour type {pic.kind}, not 8-bit grey, RGB or RGBA")
    px = b"".join(pic.rows)
    if pic.kind == RGBA:
        return pic.width, pic.height, px
    n = pic.width * pic.height
    out = bytearray(4 * n)
    if pic.kind == RGB:
        out[0::4], out[1::4], out[2::4] = px[0::3], px[1::3], px[2::3]
    else:
        grey = px[0::2] if pic.kind == GRAY_ALPHA else px
        out[0::4] = out[1::4] = out[2::4] = grey
    out[3::4] = px[1::2] if pic.kind == GRAY_ALPHA else b"\xff" * n
    return pic.width, pic.height, bytes(out)


def _chunk(kind: bytes, body: bytes) -> bytes:
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))


def encode(width: int, height: int, pixels, kind: int = RGBA, bits: int = 8, level: int = -1) -> bytes:
    """A PNG of the picture. pixels: every row in turn as one bytes-like, or a sequence of rows. Each row
    is stored with filter 0, the image data in one IDAT compressed at zlib's level (-1: zlib's default,
    6)."""
    if width <= 0:
        raise ValueError(f"width must be positive, got {width}")
    if height <= 0:
        raise ValueError(f"height must be positive, got {height}")
    stride = Header(width, height, bits, kind, 0).stride
    if isinstance(pixels, (bytes, bytearray, memoryview)):
        data = bytes(pixels)
        if len(data) != stride * height:
            raise ValueError(f"{len(data)} bytes of pixels for {height} rows of {stride}")
        rows = [data[y * stride:(y + 1) * stride] for y in range(height)]
    else:
        rows = [bytes(r) for r in pixels]
        if len(rows) != height or any(len(r) != stride for r in rows):
            raise ValueError(f"rows of {sorted({len(r) for r in rows})} bytes, {len(rows)} of them, "
                             f"for {height} rows of {stride}")
    raw = b"".join(b"\0" + r for r in rows)
    return (SIGNATURE + _chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, bits, kind, 0, 0, 0))
            + _chunk(b"IDAT", zlib.compress(raw, level)) + _chunk(b"IEND", b""))


def write(path, width: int, height: int, pixels, kind: int = RGBA, bits: int = 8, level: int = -1) -> None:
    """encode()'s PNG written to path."""
    Path(path).write_bytes(encode(width, height, pixels, kind, bits, level))
