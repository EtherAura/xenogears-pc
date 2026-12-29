#!/usr/bin/env python3
"""Check the field's party-entry predicate and count usable entry-zero scripts on each available disc."""

from __future__ import annotations

import ctypes
import struct
import subprocess
import tempfile
from collections import Counter
from pathlib import Path

from test_field_script_lengths import CC, ROOT, build_reader, disc_image, scripts

SOURCE = ROOT / "port/src/game/field/partyroom.c"
BIND = b"\x16\x02\x80"
STOP = b"\x00"
# One invented example for each permitted instruction after the binding.
SETUP = {
    0x18: b"\x18\x01\x02\x03\x04",
    0x1F: b"\x1f\x73",
    0x20: b"\x20\x40\x80",
    0x22: b"\x22",
    0x2A: b"\x2a",
    0xFE0D: b"\xfe\x0d\x02\x80",
    0xFF: b"\xff",
}
# Retail measurements, independently for each image. Require both the entry
# count and coverage across rooms. A script-safe entry alone does not prove
# the story or current actors allow a swap.
# (rooms with party entries, total entries, accepted entries, rooms with any, rooms with all)
FLOORS = {
    ("us", 1): (700, 5208, 4066, 496, 370),
    ("us", 2): (193, 1516, 1115, 125, 95),
    ("jp", 1): (700, 5208, 4066, 496, 370),
    ("jp", 2): (193, 1516, 1115, 125, 95),
}


def build_checker(folder: Path):
    out = folder / "partyroom.so"
    subprocess.run([CC, "-O1", "-shared", "-fPIC", "-o", str(out), str(SOURCE)], check=True)
    lib = ctypes.CDLL(str(out))
    lib.pcPartyEntrySafe.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_int, ctypes.POINTER(ctypes.c_int)]
    return lib.pcPartyEntrySafe


def refusal(check, code: bytes, pc: int = 0) -> int | None:
    refused = ctypes.c_int()
    if check(code, len(code), pc, ctypes.byref(refused)):
        return None
    return refused.value


def walk(reader, code: bytes, pc: int) -> int | None:
    """Independent walk using the gallery's lengths. Only an in-bounds STOP succeeds."""
    size = min(len(code), 0x10000)
    binding = code[pc + 1:pc + 3]
    for cycle in range(0x401):
        if not 0 <= pc < size:
            return -1
        op = code[pc]
        if op == 0xFE and pc + 1 < size:
            op = 0xFE00 | code[pc + 1]
        length = reader.xgFieldOpLength(code, size, pc)
        if not length or pc + length > size:
            return op
        if not cycle:
            if op != 0x16 or code[pc + 1] >= 11 or code[pc + 2] != 0x80:
                return op
        elif op == 0:
            return None
        elif op == 0xFE0D:
            if code[pc + 2:pc + length] != binding:
                return op
        elif op not in SETUP or (op == 0x20 and not code[pc + 2] & 0x80):
            return op
        pc += length
    return -1


def survey(check, reader, fields, disc=None):
    """Count actors, including separate actors sharing the same routine."""
    # The shortcut needs more than wide coverage. Every story site must
    # have the expected distinct bindings and an empty director return.
    sites = {301: 11} if disc else {}
    if disc == 1:
        sites.update({466: 11, 596: 8})
        sites.update(dict.fromkeys(range(597, 607), 9))
    rooms = party = any_safe = all_safe = 0
    results = Counter()
    for field, code, actors, routines in fields:
        rooms += 1
        members = set()
        entries = accepted = 0
        for actor in range(actors):
            pc, = struct.unpack_from("<H", routines, actor * 64)
            if pc >= len(code) or code[pc] != 0x16:
                continue
            entries += 1
            reason = refusal(check, code, pc)
            expected = walk(reader, code, pc)
            assert reason == expected, (field, actor, "first refusal", reason, "expected", expected)
            results[reason] += 1
            if reason is None:
                members.add(code[pc + 1])
                accepted += 1
        if field in sites:
            director, = struct.unpack_from("<H", routines, 6)
            assert director < len(code) and code[director] == 0, (field, "director script 3", director)
            assert len(members) == entries == sites.pop(field), (field, "party bindings", members)
        party += entries > 0
        any_safe += accepted > 0
        all_safe += entries > 0 and entries == accepted
    assert not sites, ("missing party change rooms", sites)
    return rooms, party, any_safe, all_safe, results


def check_floor(disc, result):
    _, party, some, all_safe, entries = result
    measured = party, sum(entries.values()), entries[None], some, all_safe
    floor = FLOORS[disc]
    assert measured[:2] == floor[:2], (disc, "unexpected survey size", measured, floor)
    assert all(got >= minimum for got, minimum in zip(measured[2:], floor[2:])), (disc, "below floor", measured, floor)


def invented(check, reader):
    def expect(code, reason=None, pc=0):
        actual = refusal(check, code, pc)
        assert actual == reason, (code[:12].hex(), pc, "first refusal", actual, "expected", reason)
        assert walk(reader, code, pc) == reason

    for character in range(11):
        bind = bytes([0x16, character, 0x80])
        portrait = bytes([0xFE, 0x0D, character, 0x80])
        expect(bind + STOP)
        expect(bind + portrait + STOP)
        expect(bind + portrait * 2 + STOP)
    for operand in (b"\x03\x80", b"\x02\x00", b"\x02\x81", b"\xfd\x80"):
        expect(BIND + b"\xfe\x0d" + operand + STOP, 0xFE0D)
    for insn in (BIND, STOP, *SETUP.values()):
        assert reader.xgFieldOpLength(insn, len(insn), 0) == len(insn), insn.hex()
    for op, insn in SETUP.items():
        assert int.from_bytes(insn[:2] if insn[0] == 0xFE else insn[:1], "big") == op
        expect(BIND + insn + STOP)
        # An opcode byte among the operands is data. The first refusal must
        # be exactly at the next instruction, even for a one-byte setup.
        expect(BIND + insn + b"\xfe\x21\x02\x80" + STOP, 0xFE21)
        for end in range(1, len(insn)):
            expect(BIND + insn[:end], insn[0] if end == 1 else op)
    expect(BIND + b"".join(SETUP.values()) + STOP)
    expect(BIND + b"\x26\x01\x80" + STOP, 0x26)  # WAIT
    expect(BIND + b"\x01\xff\xff" + STOP, 0x01)  # out of bounds
    expect(BIND + b"\x01\x06\x00" + STOP, 0x01)  # even a forward jump to STOP
    expect(BIND + b"\xfe\xff" + STOP, 0xFEFF)
    expect(BIND + b"\xfe", 0xFE)
    expect(BIND + BIND + STOP, 0x16)
    expect(BIND + b"\x20\x02\x00" + STOP, 0x20)
    expect(b"\x16\x02\x00" + STOP, 0x16)
    expect(b"\x16\x02\x81" + STOP, 0x16)
    expect(b"\x16\x0b\x80" + STOP, 0x16)
    expect(b"\x16\xfd\x80" + STOP, 0x16)
    expect(BIND[:2], 0x16)
    expect(BIND, -1)
    expect(b"", -1)
    expect(BIND + STOP, -1, -1)
    expect(BIND + b"\xff" * 0x3FF + STOP)
    expect(BIND + b"\xff" * 0x400 + STOP, -1)
    expect(bytes(0xFFFC) + BIND + STOP, None, 0xFFFC)
    expect(bytes(0xFFFD) + BIND + STOP, -1, 0xFFFD)
    for op in range(1, 256):
        if op not in SETUP and op != 0xFE:
            expect(BIND + bytes([op]) + bytes(32), op)
    for ext in range(256):
        expect(BIND + bytes([0xFE, ext]) + bytes(32), 0xFE00 | ext)

    # Exercise the same actor-directory walk as a disc, even without images.
    code = STOP + BIND + STOP + BIND + b"\x26\x01\x80" + STOP
    table = b"".join(struct.pack("<H62x", start) for start in (0, 1, 1, 5))
    result = survey(check, reader, [(0, STOP, 1, bytes(64)), (1, code, 4, table)])
    assert result[:4] == (2, 1, 1, 0) and result[-1] == {None: 2, 0x26: 1}


def counts(results: Counter) -> str:
    total, accepted = sum(results.values()), results[None]
    refused = ", ".join(f"{op:02X}={results[op]}" if op >= 0 else f"limit={results[op]}"
                        for op in sorted(k for k in results if k is not None))
    return (f"{accepted} accepted ({accepted / total:.2%}), {total - accepted} refused, "
            f"first refused instruction: {refused or 'none'}")


def main():
    with tempfile.TemporaryDirectory(dir=ROOT) as folder:
        reader = build_reader(Path(folder))
        check = build_checker(Path(folder))
        invented(check, reader)
        print("party change rooms: invented entries and instruction lengths passed")
        for region in ("us", "jp"):
            for n in (1, 2):
                image = disc_image(region, n, ".bin")
                if not image.exists():
                    print(f"{image.stem}: not in bin/, its scripts are not read")
                    continue
                result = survey(check, reader, scripts(image), n)
                rooms, party, some, all_safe, entries = result
                check_floor((region, n), result)
                print(f"{image.stem}: {rooms} rooms, {party} with party actors, "
                      f"{some} with a safe entry, {all_safe} with all party entries safe")
                print(" ", counts(entries))


if __name__ == "__main__":
    main()
