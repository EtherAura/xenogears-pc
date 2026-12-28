#!/usr/bin/env python3
"""Write changed code modules into a PS1 disc image: a new image made from the
player's own, in which only those modules differ.

    python tools/ps1_image.py us --image disc.cue --module battle=path/to/battle.bin --out new.bin

--image takes a .cue or a raw 2352-byte .bin and is only read. --module is
repeatable; NAME is one of config/<ver>/disc.yaml's modules and FILE its
decompressed image, as in disc/<ver>/ and build/<ver>/. --out is the new .bin;
its .cue is written beside it. Neither may exist yet, unless --force is given.

A module goes back to every place that holds it (its own, disc.yaml's copies,
the repeats in the battle effects' directory), compressed where it is stored
compressed. The file table and the ISO directory stay as they are, so it must
fit the bytes it has there; one that does not is refused, and nothing is
written. Only sectors whose contents change are written, with new
error-detection and correction codes. A module the image already holds is left
alone. Compare the result with the original: tools/variant_diff.py.

This tool holds no game data: all of it comes from the player's image and the
module files. Only the US release's Disc 1 is supported yet.
"""

from __future__ import annotations

import argparse
import os
import shutil
import struct
import sys
from array import array
from collections.abc import Callable
from operator import itemgetter
from pathlib import Path
from typing import NamedTuple

import yaml

from variant_diff import Image, bin_path, port_identity, read_module, read_table_file, same_copy
from xenofs import RAW_SECTOR, USER_OFFSET, USER_SIZE

ROOT = Path(__file__).resolve().parent.parent
SUPPORTED = {("us", 1)}
FX_DIR = 0x0E  # the battle effects: most of its first files are one module again and again (disc.yaml)


# --- sector codes --------------------------------------------------------------------------------------------
#
# From the CD-ROM standard (ECMA-130, clause 14 and annex A) and the CD-ROM XA sector layout. A Mode 2 Form 1
# sector: sync (12 bytes), header (4), subheader (8), user data (2048), EDC (4), P parity (172), Q parity (104).

USER_END = USER_OFFSET + USER_SIZE
EDC_START = 16  # The EDC covers the subheader and the user data.
P_WIDTH = 2 * 43  # P: 43 columns of 26 words, two of them parity. A word's two bytes are coded apart.
Q_WIDTH = 2 * 26  # Q: 26 diagonals of 45 words, two of them parity, over the data and P.


def _edc_table() -> list[int]:
    """The EDC's generator is (x^16 + x^15 + x^2 + 1)(x^16 + x^2 + x + 1), and each byte's lowest bit goes first."""
    first, second = 1 << 16 | 1 << 15 | 1 << 2 | 1, 1 << 16 | 1 << 2 | 1 << 1 | 1
    product = 0
    for power in range(17):
        if second >> power & 1:
            product ^= first << power
    mirrored = int(f"{product & 0xFFFFFFFF:032b}"[::-1], 2)
    table = []
    for value in range(256):
        for _ in range(8):
            value = value >> 1 ^ (mirrored if value & 1 else 0)
        table.append(value)
    return table


def _double(lanes: int, ones: int) -> int:
    """Every byte of `lanes` times x in the parity's field, GF(2^8) modulo x^8 + x^4 + x^3 + x^2 + 1. `ones` has a 1
    in each byte."""
    return (lanes & ones * 0x7F) << 1 ^ (lanes >> 7 & ones) * 0x1D


def _third_table() -> bytes:
    """Division by x + 1 in that field."""
    table = bytearray(256)
    for value in range(256):
        table[value ^ _double(value, 1)] = value
    return bytes(table)


def _q_order() -> itemgetter:
    """The bytes of the 43 data rows of Q: word M of diagonal N is word 44 M + 43 N, modulo the 1118 of data and P."""
    words = [(44 * m + 43 * n) % 1118 for m in range(43) for n in range(26)]
    return itemgetter(*(2 * word + byte for word in words for byte in (0, 1)))


EDC_TABLE = _edc_table()
THIRD = _third_table()
Q_ORDER = _q_order()


def edc(data: bytes) -> bytes:
    value = 0
    for byte in data:
        value = value >> 8 ^ EDC_TABLE[(value ^ byte) & 0xFF]
    return struct.pack("<I", value)


def parity(rows: bytes, width: int) -> bytes:
    """The two parity rows of a table of `width` codewords side by side. A codeword's bytes add up to zero, and so do
    its bytes times falling powers of x, down to 1 for the last."""
    ones = int.from_bytes(b"\1" * width, "little")
    total = weighted = 0
    for at in range(0, len(rows), width):
        row = int.from_bytes(rows[at:at + width], "little")
        total ^= row
        weighted = _double(weighted, ones) ^ row
    weighted = _double(_double(weighted, ones), ones)  # The data ends two places before the last.
    first = (total ^ weighted).to_bytes(width, "little").translate(THIRD)
    return first + (total ^ int.from_bytes(first, "little")).to_bytes(width, "little")


def form1_codes(raw: bytes) -> bytes:
    """The 280 bytes after the user data of a Mode 2 Form 1 sector. The parity takes the header as zero there."""
    covered = raw[EDC_START:USER_END]
    check = edc(covered)
    table = bytes(4) + covered + check
    p = parity(table, P_WIDTH)
    return check + p + parity(bytes(Q_ORDER(table + p)), Q_WIDTH)


# --- compression ---------------------------------------------------------------------------------------------
#
# The format is lzss_decompress()'s in xenofs.py. The game's own decoder (the hand-written decompress before
# src/main/dialog.c; its C is port/src/game/main/lzss.c) asks more of a stream: it looks for the end only between
# groups of eight items, and only for exactly the end. A stream whose last group makes a byte too many never ends.

MIN_LENGTH, MAX_LENGTH = 3, 18
MAX_DISTANCE = 0xFFF
GROUP = 8
LITERAL_BITS, REFERENCE_BITS = 9, 17  # with the item's flag
NO_PARSE = 1 << 30


def _longest_references(data: bytes) -> tuple[bytearray, array]:
    """For each position the longest run already seen within reach (0: none) and how far back it starts."""
    size = len(data)
    lengths, distances = bytearray(size), array("H", bytes(2 * size))
    latest: dict[bytes, int] = {}
    length = distance = 0
    for i in range(size - MIN_LENGTH + 1):
        key = data[i:i + MIN_LENGTH]
        seen = latest.get(key, -MAX_DISTANCE - 1)
        latest[key] = i
        if i - seen > MAX_DISTANCE:
            length = 0
            continue
        length -= 1  # The last position's run, less its first byte, is one for this position.
        if length < MIN_LENGTH:
            length, distance = MIN_LENGTH, i - seen
        most = min(MAX_LENGTH, size - i)
        end = i  # Runs start before this.
        while True:
            while length < most and data[i + length] == data[i + length - distance]:
                length += 1
            if length >= most:
                break
            at = data.rfind(data[i:i + length + 1], max(0, i - MAX_DISTANCE), end + length)
            if at < 0:
                break
            length, distance, end = length + 1, i - at, at
        lengths[i], distances[i] = length, distance
    return lengths, distances


def lzss_compress(data: bytes) -> bytes:
    """The smallest LZSS stream of the data whose last group is full, as the game needs. Some data has none (1 to 7
    or 9 bytes; most that repeats nothing and is no multiple of 8): its last group is short, which lzss_decompress()
    reads and the game does not (game_decompress())."""
    size = len(data)
    lengths, distances = _longest_references(data)
    # bits[k][i]: the least data[i:] takes in a number of items that leaves k, divided by 8.
    bits = [array("I", [NO_PARSE]) * (size + 1) for _ in range(GROUP)]
    bits[0][size] = 0
    steps = [(bits[k], bits[k - 1]) for k in range(GROUP)]
    for i in range(size - 1, -1, -1):
        longest = lengths[i]
        for here, after in steps:
            least = after[i + 1] + LITERAL_BITS
            if longest:
                reference = min(after[i + MIN_LENGTH:i + longest + 1]) + REFERENCE_BITS
                if reference < least:
                    least = reference
            here[i] = least
    left = 0 if bits[0][0] < NO_PARSE else min(range(GROUP), key=lambda k: bits[k][0])

    out = bytearray(struct.pack("<I", size))
    i = items = flags_at = 0
    while i < size:
        if items % GROUP == 0:
            flags_at = len(out)
            out.append(0)
        after = bits[left - 1]
        if after[i + 1] + LITERAL_BITS == bits[left][i]:
            out.append(data[i])
            i += 1
        else:
            length = next(n for n in range(lengths[i], MIN_LENGTH - 1, -1)
                          if after[i + n] + REFERENCE_BITS == bits[left][i])
            out[flags_at] |= 1 << items % GROUP
            out += struct.pack("<H", distances[i] | length - MIN_LENGTH << 12)
            i += length
        items += 1
        left = (left - 1) % GROUP
    return bytes(out)


def game_decompress(stream: bytes) -> bytes:
    """What the game's decoder makes of a stream. ValueError where it would run past the stream's end, reach before the
    output or never stop."""
    size = struct.unpack_from("<I", stream)[0]
    out = bytearray()
    at = 4
    while len(out) != size:
        if len(out) > size:
            raise ValueError("the stream's last group goes past the end of the data")
        if at >= len(stream):
            raise ValueError("the stream ends too early")
        flags = stream[at]
        at += 1
        for item in range(GROUP):
            reference = flags >> item & 1
            if at + 1 + reference > len(stream):
                raise ValueError("the stream's last group is short")
            if reference:
                pair = stream[at] | stream[at + 1] << 8
                distance = pair & MAX_DISTANCE
                if not 0 < distance <= len(out):
                    raise ValueError("a reference reaches outside the data")
                for _ in range((pair >> 12) + MIN_LENGTH):
                    out.append(out[-distance])
            else:
                out.append(stream[at])
            at += 1 + reference
    return bytes(out)


# --- modules in an image -------------------------------------------------------------------------------------

class Place(NamedTuple):
    where: str
    lba: int
    size: int  # stored bytes, as the file table or the ISO directory says
    packed: bool
    data: bytes  # the module as this place holds it now, decompressed


def places(image: Image, entry: dict) -> list[Place]:
    """Everywhere the image holds a module: its own place first, then its copies."""
    module = read_module(image, entry, 1)
    if "iso" in entry:
        return [Place(entry["iso"], *image.iso_find(entry["iso"]), False, module)]
    own = (entry["dir"], entry["file"])
    found = [Place("{:02X}/{:02X}".format(*own), *image.files[own][1:], entry.get("lzss", False), module)]
    for where in entry.get("copies", []):
        d, f = (int(x, 16) for x in where.split("/"))
        data = read_table_file(image, d, f, False, expect=len(module))
        if not same_copy(bytes(len(data)), bytes(len(module))):  # (the lengths alone: another patch may have changed it)
            raise ValueError(f"module {entry['name']}: its copy {where} holds {len(data)} bytes, not {len(module)}")
        _, lba, size = image.files[(d, f)]
        found.append(Place(where, lba, size, data != image.read(lba, size), data))
    if entry["dir"] == FX_DIR:
        for (d, f), (_, lba, size) in image.files.items():
            if d == FX_DIR and f != entry["file"] and size == len(module) and image.read(lba, size) == module:
                found.append(Place(f"{d:02X}/{f:02X}", lba, size, False, module))
    return found


def pack(name: str, place: Place, stream: bytes, data: bytes) -> bytes:
    """A compressed module as the place stores it, once the game is known to read it there."""
    if len(stream) > place.size:
        raise ValueError(f"module {name} does not fit {place.where}: it needs {len(stream)} bytes compressed, "
                         f"and there are {place.size}")
    try:
        read = game_decompress(stream)
    except ValueError as error:
        raise ValueError(f"module {name}: the game cannot read these bytes compressed: {error}") from error
    if read != data:
        raise ValueError(f"module {name}: its compressed form does not read back the same")
    return stream.ljust(place.size, b"\0")


def changed_sectors(image: Image, place: Place, stored: bytes) -> dict[int, bytes]:
    """LBA -> raw sector for each sector of a place whose contents change. Sync, header, subheader and what follows the
    file in its last sector stay."""
    out = {}
    for at in range(0, len(stored), USER_SIZE):
        lba = place.lba + at // USER_SIZE
        raw = image.raw(lba)
        if raw[15] != 2 or (raw[18] | raw[22]) & 0x20:
            raise ValueError(f"{place.where}: sector {lba} is not Mode 2 Form 1; it is not written to")
        user = stored[at:at + USER_SIZE]
        user += raw[USER_OFFSET + len(user):USER_END]
        if user != raw[USER_OFFSET:USER_END]:
            raw = raw[:USER_OFFSET] + user
            out[lba] = raw + form1_codes(raw)
    return out


def plan(image: Image, entries: dict[str, dict], modules: dict[str, bytes]) -> tuple[dict[int, bytes], list[str]]:
    """The raw sectors that put the modules into the image, and a line for each place."""
    sectors: dict[int, bytes] = {}
    lines = []
    for name, module in modules.items():
        found = places(image, entries[name])
        size = len(found[0].data)
        if len(module) != size:
            # A compressed one too: bootGame (src/main/kernel.c) clears the memory after a game mode's module first and
            # decompresses the module then, by the executable's own table of where it ends. A longer one would write
            # over what was cleared, and a shorter one would leave a gap that was not.
            raise ValueError(f"module {name} does not fit: the file has {len(module)} bytes, and it must have "
                             f"exactly the {size} there are")
        streams: dict[bytes, bytes] = {}
        for place in found:
            data = module[:len(place.data)]
            if data == place.data:
                lines.append(f"{name} {place.where}: unchanged")
                continue
            stored, note = data, f"{place.size} bytes"
            if place.packed:
                if data not in streams:
                    streams[data] = lzss_compress(data)
                stored = pack(name, place, streams[data], data)
                note = f"compressed to {len(streams[data])} of {place.size} bytes"
            changed = changed_sectors(image, place, stored)
            sectors |= changed
            lines.append(f"{name} {place.where}: {note}, {len(changed)} sectors written")
    return sectors, lines


# --- the new image -------------------------------------------------------------------------------------------

def check_output(out: Path, force: bool, inputs: list[Path]) -> Path:
    """The new image's .cue, once both files may be written."""
    cue = out.with_suffix(".cue")
    if cue == out or out.suffix.lower() == ".cue":
        raise ValueError(f"{out}: --out names the new .bin; its .cue is written beside it")
    for path in (out, cue):
        if path.exists() and any(path.samefile(given) for given in inputs):
            raise ValueError(f"{path} is one of the files read; it is never written to")
        if path.is_dir():
            raise ValueError(f"{path} is a directory")
        if os.path.lexists(path) and not force:
            raise ValueError(f"{path} exists already (--force replaces it)")
    return cue


def write_image(source: Path, sectors: dict[int, bytes], out: Path, cue: Path,
                check: Callable[[Path], None] | None = None) -> None:
    """The source with these sectors in place of its own. Both files get their names only once they are whole and
    `check`, given the new .bin under its temporary name, has not raised; and both or neither, whatever raises here,
    KeyboardInterrupt too: until the .cue has its name, the files that were there (--force) are there again; from then
    on the new ones stay, though the exception still comes through. A second interruption, during that clean-up, can
    leave the earlier .bin under its .old name."""
    new_out, new_cue = (path.with_name(f".{path.name}.{os.getpid()}.part") for path in (out, cue))
    old_out = out.with_name(f".{out.name}.{os.getpid()}.old")
    try:
        with open(source, "rb") as old, open(new_out, "xb") as new:
            shutil.copyfileobj(old, new, 1 << 22)
            for lba, raw in sorted(sectors.items()):
                new.seek(lba * RAW_SECTOR)
                new.write(raw)
        new_cue.write_text(f'FILE "{out.name}" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n')
        if check:
            check(new_out)
        replaced = os.path.lexists(out)
        try:
            if replaced:
                os.replace(out, old_out)  # Set aside, not removed, until the .cue has its name too.
            os.replace(new_out, out)
            os.replace(new_cue, cue)
            old_out.unlink(missing_ok=True)
        except BaseException as error:
            # An interrupted rename may be done or not: the files tell. The .cue has its name once its temporary one is
            # gone, unless that was gone before the rename.
            if not os.path.lexists(new_cue) and not isinstance(error, FileNotFoundError):
                old_out.unlink(missing_ok=True)
            elif not replaced:
                out.unlink(missing_ok=True)
            elif os.path.lexists(old_out):
                os.replace(old_out, out)
            raise
    finally:
        new_out.unlink(missing_ok=True)
        new_cue.unlink(missing_ok=True)


def manifest(version: str) -> dict:
    return yaml.safe_load((ROOT / "config" / version / "disc.yaml").read_text())


def identify(disc: Image, version: str) -> dict:
    """The image's identity, once it is a disc this tool writes modules into."""
    info = disc.identity()
    verdict = port_identity(info, version)
    if verdict != "pass":
        raise ValueError(f"{disc.given} is not the {version} release's disc: {verdict.removeprefix('fail: ')}")
    if (version, info["disc"]) not in SUPPORTED:
        raise ValueError(f"{disc.given}: Disc {info['disc']} is not supported yet")
    return info


def rebuild(version: str, image: Path, files: dict[str, Path], out: Path, force: bool = False,
            entries: dict[str, dict] | None = None, check: Callable[[Path], None] | None = None) -> list[str]:
    """Write `out` and its .cue: the image with these module files in it. ValueError or OSError, and no new file, when
    that cannot be done. entries: the modules by name (config/<version>/disc.yaml's). check: as write_image()'s; what it
    raises comes through, and leaves no new file either."""
    if version not in {v for v, _ in SUPPORTED}:
        raise ValueError(f"the {version} release is not supported yet")
    entries = entries or {e["name"]: e for e in manifest(version)["files"]}
    for name in files:
        if name not in entries:
            raise ValueError(f"no module {name}: one of {', '.join(entries)}")
    with Image(image) as disc:
        info = identify(disc, version)
        cue = check_output(out, force, [image, bin_path(image), *files.values()])
        sectors, lines = plan(disc, entries, {name: path.read_bytes() for name, path in files.items()})
        write_image(disc.path, sectors, out, cue, check)
    return [*lines, f"{out}: {len(sectors)} of {info['sectors']} sectors differ from {image}"]


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("version", choices=sorted(p.parent.name for p in (ROOT / "config").glob("*/disc.yaml")))
    ap.add_argument("--image", type=Path, required=True, help="the player's image (.cue or raw .bin); only read")
    ap.add_argument("--module", action="append", required=True, metavar="NAME=FILE",
                    help="a module and its decompressed file (repeatable)")
    ap.add_argument("--out", type=Path, required=True, help="the new image's .bin; its .cue is written beside it")
    ap.add_argument("--force", action="store_true", help="replace --out and its .cue when they exist")
    args = ap.parse_args(argv)
    files: dict[str, Path] = {}
    for spec in args.module:
        name, _, path = spec.partition("=")
        if not path or name in files:
            ap.error(f"--module {spec}: NAME=FILE, each module once")
        files[name] = Path(path)
    try:
        print("\n".join(rebuild(args.version, args.image, files, args.out, args.force)))
    except (ValueError, OSError, struct.error) as error:
        print(f"ps1_image: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
