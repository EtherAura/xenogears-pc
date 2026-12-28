#!/usr/bin/env python3
"""Save states of the PC port (port/src/system/savestate.h): inspect, compare
and test them.

    statecheck.py info FILE            the header
    statecheck.py chunks FILE          the body's chunks (tag, size)
    statecheck.py diff A B [--all]     chunks whose bytes differ (the header's
                                       time is ignored); exit 1 if any
    statecheck.py run BUILD OUT [--scene NAME ...] [--jp]
                                       the deterministic equivalence test: per
                                       scene, run A saves at N and M, run B
                                       loads N and saves at M (XG_CLOCK=step,
                                       a pad script): the frames after N, the
                                       audio from N's position and the two
                                       states at M must be identical
    statecheck.py rewind BUILD OUT [--scene NAME ...] [--jp]
                                       rewind on and unused, and rewind going
                                       back at N, each against a plain run:
                                       frames, audio and the state at M equal
    statecheck.py anchors BUILD OUT [--jp]
                                       each anchor of a field with a wide
                                       picture equals a plain capture at the
                                       same park (the anchor's chunks are
                                       copied by several threads and its
                                       device pixels come later)
    statecheck.py refusals BUILD OUT [--jp]
                                       states the build must refuse (another
                                       build, region, a disc without an image,
                                       damaged, cut, missing), each with a
                                       message, the game going on
    statecheck.py inventory BUILD      every writable static of the platform
                                       objects is in
                                       port/src/system/savestate_inventory.txt
    statecheck.py exact FILE OUT       the moment a slot saved between safe
                                       points was saved at, as a state file
                                       of its own (exit 1: FILE has none)
    statecheck.py anchor FILE OUT      such a slot without that moment: the
                                       safe point before it, the portable
                                       slot every build reads
    statecheck.py sign FILE KEY [--out OUT]
                                       FILE under the MAC of a test's key file
                                       KEY (made when missing): the game run
                                       with XG_STATE_KEY=KEY loads it raw

The format: "XGSTATE\\0", u32 version, u32 header size, a 256-byte header at
fixed offsets, the packed thumbnail, the packed body (statecodec.h: blocks
of u32 raw size, u32 packed size, LZ77 sequences); a portable slot (flag 2)
then has a trailer (statefile.h: "XGCANON\\0", the writer's schema hash, its
safe point, the strings its pointers reach), read by read_trailer. A slot
saved between safe points (flag 8) is the last safe point's portable state
and holds the moment of the save for its own build after the packed
thumbnail, inside the size the header gives for it (statefile.h: "XGEXACT\0",
u32 1, u32 0, u64 size, a state file's header and packed body, u64 the
section's size), read by exact_section. A state the game wrote carries its
installation's MAC last in that same size (statefile.h: "XGMAC\0\0\0", u32 1,
u32 0, the tag, u64 56), found by mac_section; sign() puts a test key's there.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import stat
import struct
import subprocess
import sys
import threading
from collections import Counter
from pathlib import Path
from typing import NamedTuple

try:  # the game's runs (tools/xgrun.py), which the release's state schema check, running this file beside
    import xgrun  # state_schema.py and statecanon.py alone, never reaches (packaging/linux_release.py)
except ModuleNotFoundError as e:
    if e.name != "xgrun":
        raise
    xgrun = None

ROOT = next((p for p in Path(__file__).absolute().parents if (p / "config" / "us").is_dir()),
            Path(__file__).resolve().parents[1])
HEADER_SIZE = 256
FLAG_PORTABLE = 2  # statefile.h STATE_FLAG_PORTABLE
FLAG_WIDE_FULL = 4  # statefile.h STATE_FLAG_WIDE_FULL
FLAG_EXACT = 8  # statefile.h STATE_FLAG_EXACT
FLAG_SIGNED = 16  # statefile.h STATE_FLAG_SIGNED


# ---- the format ---------------------------------------------------------------------------


def unpack_block(data: bytes, raw: int) -> bytes:
    out = bytearray()
    ip, n = 0, len(data)

    def length(value: int) -> int:
        nonlocal ip
        while ip < n:
            b = data[ip]
            ip += 1
            value += b
            if b != 255:
                return value
        raise ValueError("unfinished length")

    while ip < n:
        token = data[ip]
        ip += 1
        lit = token >> 4
        if lit == 15:
            lit = length(lit)
        if lit > n - ip or lit > raw - len(out):
            raise ValueError("invalid literal length")
        out += data[ip:ip + lit]
        ip += lit
        if ip == n:
            break
        if n - ip < 2:
            raise ValueError("short match distance")
        dist = data[ip] | data[ip + 1] << 8
        ip += 2
        ln = (token & 15) + 4
        if (token & 15) == 15:
            ln = length(ln)
        op = len(out)
        if dist == 0 or dist > op or ln > raw - op:
            raise ValueError("invalid match")
        start = op - dist
        if dist >= ln:
            out += out[start:start + ln]
        else:
            pattern = bytes(out[start:])
            reps = ln // dist + 1
            out += (pattern * reps)[:ln]
    if len(out) != raw:
        raise ValueError("damaged block")
    return bytes(out)


def unpack(data: bytes, raw_size: int) -> bytes:
    out = bytearray()
    ip, n = 0, len(data)
    while ip < n:
        if n - ip < 8:
            raise ValueError("short block header")
        raw, packed = struct.unpack_from("<II", data, ip)
        ip += 8
        if raw > PACK_BLOCK or packed > n - ip or raw > raw_size - len(out) or packed > raw:
            raise ValueError("invalid block sizes")
        block = data[ip:ip + packed]
        ip += packed
        out += block if packed == raw else unpack_block(block, raw)
    if len(out) != raw_size:
        raise ValueError("damaged body")
    return bytes(out)


PACK_BLOCK = 1 << 20  # statecodec.h STATE_PACK_BLOCK


def pack_block(data: bytes, cap: int) -> bytes | None:
    """statecodec.c packBlock, step for step (the same bytes): greedy LZ77, each position's first four bytes
    looked up in a table of the positions seen, a hit within 64 KB extended as far as it goes, long stretches
    without a hit crossed in growing steps; None when it does not get under cap bytes."""
    n = len(data)
    if n < 16:  # MIN_PACK
        return None
    local = [0] * (1 << 14)  # HASH_BITS: position + 1, 0 empty
    out = bytearray()
    u32 = struct.Struct("<I").unpack_from
    ip = anchor = misses = 0
    limit = n - 5 - 4  # TAIL, MIN_MATCH

    def length(v: int) -> None:
        while v >= 255:
            out.append(255)
            v -= 255
        out.append(v)

    def sequence(nlit: int, distance: int, ln: int) -> None:
        m = ln - 4 if ln else 0
        out.append(min(nlit, 15) << 4 | min(m, 15))
        if nlit >= 15:
            length(nlit - 15)
        out.extend(data[anchor:anchor + nlit])
        if ln:
            out.append(distance & 255)
            out.append(distance >> 8)
            if m >= 15:
                length(m - 15)

    while ip < limit:
        v = u32(data, ip)[0]
        h = (v * 2654435761 & 0xFFFFFFFF) >> 18
        cand = local[h]
        local[h] = ip + 1
        if cand and ip - (cand - 1) <= 65535 and data[cand - 1:cand + 3] == data[ip:ip + 4]:
            ref = cand - 1
            while ip > anchor and ref > 0 and data[ip - 1] == data[ref - 1]:
                ip -= 1
                ref -= 1
            most = n - 5 - ip
            ln = 4
            while ln + 8 <= most and data[ip + ln:ip + ln + 8] == data[ref + ln:ref + ln + 8]:
                ln += 8
            while ln < most and data[ip + ln] == data[ref + ln]:
                ln += 1
            sequence(ip - anchor, ip - ref, ln)
            if len(out) > cap:
                return None
            ip += ln
            anchor = ip
            if ip >= 2 and ip - 2 < limit:
                local[(u32(data, ip - 2)[0] * 2654435761 & 0xFFFFFFFF) >> 18] = ip - 1
            misses = 0
        else:
            ip += 1 + (misses >> 6)
            misses += 1
    sequence(n - anchor, 0, 0)
    return None if len(out) > cap else bytes(out)


def pack(data: bytes) -> bytes:
    """statecodec.c statePack: blocks of u32 raw size, u32 packed size and the bytes (stored when they do not
    pack). The same bytes as the C."""
    out = bytearray()
    for at in range(0, max(len(data), 1), PACK_BLOCK):
        raw = data[at:at + PACK_BLOCK]
        packed = (pack_block(raw, len(raw) - 1) if raw else None) or raw
        out += struct.pack("<II", len(raw), len(packed)) + packed
    return bytes(out)


SCHEMA_MAGIC = b"XGSCHEMA"  # statefile.c stateSchemaFileWrite, stateschema.c stateSchemaLoad


def schema_file(text: bytes) -> bytes:
    """A state schema in its packed form: "XGSCHEMA", u64 the JSON's size, the JSON packed (statePack)."""
    return SCHEMA_MAGIC + struct.pack("<Q", len(text)) + pack(text)


def schema_text(data: bytes) -> bytes:
    """A state schema's JSON from either form (the packed one unpacked): the bytes the game hashes."""
    if data[:8] != SCHEMA_MAGIC:
        return data
    if len(data) < 16:
        raise ValueError("damaged packed schema")
    return unpack(data[16:], struct.unpack_from("<Q", data, 8)[0])


def schema_image_id(path: Path) -> str | None:
    """The identity of the image a schema was read from (its "image" id: statefile.h stateImageId, the build
    id at the link addresses), from either form; only the first packed block is unpacked (the key is near the
    start). None for a schema without one."""
    data = path.read_bytes()[:1 << 21]
    if data[:8] == SCHEMA_MAGIC:
        if len(data) < 24:
            return None
        raw, packed = struct.unpack_from("<II", data, 16)
        block = data[24:24 + packed]
        data = block if packed == raw else unpack_block(block, raw)
    m = re.search(rb'"image"\s*:\s*\{[^{}]*"id"\s*:\s*"([0-9a-f]{32})"', data[:1 << 16])
    return m.group(1).decode() if m else None


# ---- address randomisation (xg-89ft.12) -------------------------------------------------------
# A position-independent build (port/CMakeLists.txt XG_PIE, every Linux release) runs somewhere new at every start;
# XG_FIXED_ADDRESSES=1 keeps it at one place (port/src/main.c), which the runs below that compare states byte for
# byte across processes ask for.

ET_DYN = 3  # <elf.h>: a PIE or a shared library
ADDR_NO_RANDOMIZE = 0x0040000  # <sys/personality.h>
# The game's line when it reads its own schema (stateportable.c ownSchema): the image and this run's load bias.
LOAD_BIAS = re.compile(r"(?m)^state: schema [0-9a-f]+ \(.*\bimage ([0-9a-f]{32}), load bias ([0-9a-f]+)\)")


def position_independent(exe: Path) -> bool:
    """Whether an ELF executable runs wherever it is put (ET_DYN: a PIE; an XG_SHARED build's launcher too)."""
    with open(exe, "rb") as f:
        head = f.read(18)
    return len(head) == 18 and head[:4] == b"\x7fELF" and struct.unpack_from("<H", head, 16)[0] == ET_DYN


def randomisation_off() -> str | None:
    """Why a process started from this one would run at fixed addresses whatever it asks; None when the system
    randomises them."""
    try:
        if Path("/proc/sys/kernel/randomize_va_space").read_text().strip() == "0":
            return "kernel.randomize_va_space is 0"
    except OSError:
        return "no /proc/sys/kernel/randomize_va_space (not Linux)"
    try:
        persona = int(Path("/proc/self/personality").read_text(), 16)
    except (OSError, ValueError):
        persona = 0
    if persona & ADDR_NO_RANDOMIZE:
        return "this process runs with ADDR_NO_RANDOMIZE (setarch -R), which every process it starts inherits"
    return None


def _unwrap_wide_body(body: bytes) -> bytes:
    start = None
    for tag, off, size in chunks(body):
        if tag == "wide.wd.head":
            start = off - len(tag) - 5
        elif tag == "wide.full":
            if start is None or not size or off + size > len(body):
                break
            return body[:start] + body[off:off + size] + body[off + size:]
        elif not tag.startswith("wide."):
            start = None
    raise ValueError("damaged widescreen snapshot")


# This installation's MAC on the states it writes (statefile.h, xg-89ft.5): the last thing in what the header
# gives as the packed thumbnail's size, "XGMAC\0\0\0", u32 1, u32 0, the tag, u64 the section's size; the tag is
# keyed BLAKE2b-256 (Monocypher's, the standard one) over MAC_STATE and every byte of the file, its own as zeros.
MAC_MAGIC = b"XGMAC\0\0\0"
MAC_SECTION = 56
MAC_TAG_AT = 16
MAC_KEY_SIZE = 32
MAC_STATE = b"xenogears-pc save state 1\0"  # statefile.c MAC_STATE, with its NUL
SIGN_MAGIC = b"XGSIGN\0\0"
SIGN_HEAD = 88
SIGN_TRAILER = 72
SIGN_MIN = SIGN_HEAD + SIGN_TRAILER  # 160
KEY_DEVICE_SEED = b"xenogears-pc device key 1\0"
SIGN_STATE_DOMAIN = b"xenogears-pc shared state 1\0"
MAC_DEVICES = b"xenogears-pc trusted devices 1\0"


# Pure-Python RFC 8032 Ed25519 public key derivation (matches monocypher-ed25519.c crypto_ed25519_key_pair).
_ED_P = 2**255 - 19
_ED_D = (-121665 * pow(121666, _ED_P - 2, _ED_P)) % _ED_P


def _ed_xrecover(y: int) -> int:
    xx = (y * y - 1) * pow(_ED_D * y * y + 1, _ED_P - 2, _ED_P) % _ED_P
    x = pow(xx, (_ED_P + 3) // 8, _ED_P)
    if (x * x - xx) % _ED_P != 0:
        x = (x * pow(2, (_ED_P - 1) // 4, _ED_P)) % _ED_P
    if x % 2 != 0:
        x = _ED_P - x
    return x


_ED_BY = (4 * pow(5, _ED_P - 2, _ED_P)) % _ED_P
_ED_BX = _ed_xrecover(_ED_BY)
_ED_B = (_ED_BX, _ED_BY, 1, (_ED_BX * _ED_BY) % _ED_P)


def _ed_add(p1: tuple[int, int, int, int], p2: tuple[int, int, int, int]) -> tuple[int, int, int, int]:
    x1, y1, z1, t1 = p1
    x2, y2, z2, t2 = p2
    a = ((y1 - x1) * (y2 - x2)) % _ED_P
    b = ((y1 + x1) * (y2 + x2)) % _ED_P
    c = (2 * _ED_D * t1 * t2) % _ED_P
    d = (2 * z1 * z2) % _ED_P
    e, f, g, h = (b - a) % _ED_P, (d - c) % _ED_P, (d + c) % _ED_P, (b + a) % _ED_P
    return (e * f) % _ED_P, (g * h) % _ED_P, (f * g) % _ED_P, (e * h) % _ED_P


def ed25519_public_key(seed: bytes) -> bytes:
    """32-byte RFC 8032 Ed25519 public key from a 32-byte seed."""
    if len(seed) != 32:
        raise ValueError("Ed25519 seed must be 32 bytes")
    h = bytearray(hashlib.sha512(seed).digest())
    h[0] &= 248
    h[31] &= 63
    h[31] |= 64
    s = int.from_bytes(h[:32], "little")
    acc = (0, 1, 1, 0)
    base = _ED_B
    while s > 0:
        if s & 1:
            acc = _ed_add(acc, base)
        base = _ed_add(base, base)
        s >>= 1
    zinv = pow(acc[2], _ED_P - 2, _ED_P)
    x = (acc[0] * zinv) % _ED_P
    y = (acc[1] * zinv) % _ED_P
    enc = bytearray(y.to_bytes(32, "little"))
    enc[31] |= (x & 1) << 7
    return bytes(enc)


def device_public_key(state_key: bytes) -> bytes:
    """The 32-byte Ed25519 public key derived from a 32-byte installation state.key (statefile.c)."""
    if len(state_key) != MAC_KEY_SIZE:
        raise ValueError(f"state key must be {MAC_KEY_SIZE} bytes")
    seed = hashlib.blake2b(KEY_DEVICE_SEED, key=state_key, digest_size=32).digest()
    return ed25519_public_key(seed)


def write_devices_file(dir_path: Path, reader_key: bytes,
                       entries: list[tuple[bytes, int, str, str]]) -> Path:
    """Write a MAC-authenticated <dir_path>/devices file matching statefile.c stateDevicesSave()."""
    if len(reader_key) != MAC_KEY_SIZE:
        raise ValueError(f"reader key must be {MAC_KEY_SIZE} bytes")
    lines = ["XGDEVICES 1\n"]
    for pk, kind, version, accepted_at in entries:
        if len(pk) != 32:
            raise ValueError("device public key must be 32 bytes")
        ver = version if version else "-"
        lines.append(f"{pk.hex()}\t{int(kind)}\t{ver}\t{accepted_at}\n")
    body = "".join(lines).encode("utf-8")
    mac = hashlib.blake2b(MAC_DEVICES + body, key=reader_key, digest_size=32).hexdigest()
    content = body + f"MAC {mac}\n".encode("ascii")
    out = dir_path / "devices"
    out.write_bytes(content)
    try:
        out.chmod(0o600)
    except OSError:
        pass
    return out


def sign_section(data: bytes) -> tuple[int, int] | None:
    """Where a state file's XGSIGN section is (before XGMAC when present); None when absent."""
    if data[:8] != b"XGSTATE\0" or len(data) < HEADER_SIZE:
        return None
    mac = mac_section(data)
    end = mac[0] if mac is not None else thumb_end(data)
    if end > len(data) or end < HEADER_SIZE + SIGN_MIN:
        return None
    n = struct.unpack_from("<Q", data, end - 8)[0]
    start = end - n
    if n < SIGN_MIN or start < HEADER_SIZE or data[start:start + 8] != SIGN_MAGIC:
        return None
    ver = struct.unpack_from("<I", data, start + 8)[0]
    schema_len = struct.unpack_from("<Q", data, start + 80)[0]
    if ver != 1 or SIGN_MIN + schema_len != n:
        return None
    return start, end


def thumb_end(data: bytes) -> int:
    """Where what the header gives as the packed thumbnail ends: the thumbnail, then the exact moment's section
    and the MAC section when there."""
    return HEADER_SIZE + struct.unpack_from("<I", data, 216)[0]


def mac_section(data: bytes) -> tuple[int, int] | None:
    """Where a state file's MAC section is: its start and end in the file; None when it has none (statefile.c
    layoutRead finds it the same way)."""
    if data[:8] != b"XGSTATE\0" or len(data) < HEADER_SIZE:
        return None
    end = thumb_end(data)
    start = end - MAC_SECTION
    if start < HEADER_SIZE or end > len(data) or struct.unpack_from("<Q", data, end - 8)[0] != MAC_SECTION or \
            data[start:start + 8] != MAC_MAGIC or struct.unpack_from("<I", data, start + 8)[0] != 1:
        return None
    return start, end


def mac_tag(data: bytes, key: bytes) -> bytes:
    """The MAC a file with a MAC section carries under this key (statefile.c macOf): its tag as zeros."""
    at = mac_section(data)
    if at is None:
        raise ValueError("no MAC section")
    tag = at[0] + MAC_TAG_AT
    h = hashlib.blake2b(digest_size=MAC_KEY_SIZE, key=key)
    h.update(MAC_STATE)
    h.update(data[:tag])
    h.update(bytes(MAC_KEY_SIZE))
    h.update(data[tag + MAC_KEY_SIZE:])
    return h.digest()


def signed(data: bytes, key: bytes) -> bool:
    """Whether a state file carries a valid MAC under this key: the game run with it loads the file raw."""
    at = mac_section(data)
    return at is not None and data[at[0] + MAC_TAG_AT:at[0] + MAC_TAG_AT + MAC_KEY_SIZE] == mac_tag(data, key)


def sign(data: bytes, key: bytes) -> bytes:
    """A state file under this key's MAC, as the game writes one: a MAC section of its own re-signed, else one
    added (after the thumbnail and the exact moment's section). For a test's own key (test_key), with which the
    game is then run (XG_STATE_KEY): never an installation's state.key."""
    if len(key) != MAC_KEY_SIZE:
        raise ValueError(f"a state key is {MAC_KEY_SIZE} bytes, not {len(key)}")
    if data[:8] != b"XGSTATE\0" or len(data) < HEADER_SIZE:
        raise ValueError("not a save state")
    if mac_section(data) is None:
        end = thumb_end(data)
        head = bytearray(data[:HEADER_SIZE])
        struct.pack_into("<I", head, 216, end + MAC_SECTION - HEADER_SIZE)
        section = MAC_MAGIC + struct.pack("<II", 1, 0) + bytes(MAC_KEY_SIZE) + struct.pack("<Q", MAC_SECTION)
        data = bytes(head) + data[HEADER_SIZE:end] + section + data[end:]
    out = bytearray(data)
    tag = mac_section(data)[0] + MAC_TAG_AT
    out[tag:tag + MAC_KEY_SIZE] = mac_tag(data, key)
    return bytes(out)


def test_key(path: Path) -> bytes:
    """A test's state key: the file's 32 bytes, made (random, only the user may read it, as the game wants a
    key file: statefile.c keyRead) when it is not there. Give the game the same file: XG_STATE_KEY=path."""
    if not path.exists():
        fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(fd, "wb") as f:
            f.write(os.urandom(MAC_KEY_SIZE))
    key = path.read_bytes()
    if len(key) != MAC_KEY_SIZE:
        raise ValueError(f"{path}: a state key is {MAC_KEY_SIZE} bytes, not {len(key)}")
    return key


def exact_section(data: bytes) -> tuple[int, int] | None:
    """Where a state file's exact section is (statefile.h STATE_FLAG_EXACT): its start and end in the file
    (before XGSIGN and XGMAC, when there); None when the file has none. ValueError when it is damaged."""
    if data[:8] != b"XGSTATE\0" or not struct.unpack_from("<I", data, 180)[0] & FLAG_EXACT:
        return None
    sg = sign_section(data)
    mac = mac_section(data)
    end = sg[0] if sg is not None else (mac[0] if mac is not None else thumb_end(data))
    n = struct.unpack_from("<Q", data, end - 8)[0] if end <= len(data) and end >= HEADER_SIZE + 8 else 0
    start = end - n
    if n < 24 + HEADER_SIZE + 8 or start < HEADER_SIZE or data[start:start + 8] != b"XGEXACT\0" or \
            struct.unpack_from("<II", data, start + 8) != (1, 0) or \
            struct.unpack_from("<Q", data, start + 16)[0] != n - 32:
        raise ValueError("a damaged exact section")
    return start, end


def exact_state(data: bytes) -> bytes | None:
    """The moment of the save as a state file's bytes (a header, no thumbnail, the packed body)."""
    at = exact_section(data)
    return None if at is None else data[at[0] + 24:at[1] - 8]


def without_exact(data: bytes) -> bytes:
    """The file without its exact section: the portable slot of the safe point before. Its XGSIGN and XGMAC go too
    (they covered the whole file): an unsigned state, as far as the game can tell."""
    at = exact_section(data)
    if at is None:
        return data
    head = bytearray(data[:HEADER_SIZE])
    struct.pack_into("<I", head, 180, struct.unpack_from("<I", head, 180)[0] & ~(FLAG_EXACT | FLAG_SIGNED))
    struct.pack_into("<I", head, 216, at[0] - HEADER_SIZE)
    return bytes(head) + data[HEADER_SIZE:at[0]] + data[thumb_end(data):]


def read_state(path: Path) -> tuple[dict, bytes]:
    data = path.read_bytes()
    if data[:8] != b"XGSTATE\0":
        raise ValueError(f"{path}: not a save state")
    version, size = struct.unpack_from("<II", data, 8)
    if size != HEADER_SIZE:
        raise ValueError(f"{path}: header size {size}")
    h = {
        "version": version,
        "build": data[16:32].hex(),
        "region": data[32:36].split(b"\0")[0].decode(),
        "disc": struct.unpack_from("<I", data, 36)[0],
        "serial": data[40:56].split(b"\0")[0].decode(),
        "sectors": struct.unpack_from("<I", data, 56)[0],
        "vblank": struct.unpack_from("<I", data, 60)[0],
        "savedAt": struct.unpack_from("<q", data, 64)[0],
        "playTime": struct.unpack_from("<I", data, 72)[0],
        "mode": struct.unpack_from("<i", data, 76)[0],
        "place": struct.unpack_from("<i", data, 80)[0],
        "label": data[84:180].split(b"\0")[0].decode(errors="replace"),
        "flags": struct.unpack_from("<I", data, 180)[0],
        "dumpFrames": struct.unpack_from("<Q", data, 184)[0],
        "thumb": struct.unpack_from("<II", data, 192),
        "bodySize": struct.unpack_from("<Q", data, 200)[0],
        "bodyHash": struct.unpack_from("<Q", data, 208)[0],
        # The image's load bias (statefile.c H_IMAGE): a PIE's or a shared library's; 0 before it.
        "image": struct.unpack_from("<Q", data, 232)[0],
    }
    thumb_packed = struct.unpack_from("<I", data, 216)[0]
    body_packed = struct.unpack_from("<Q", data, 224)[0]
    at = HEADER_SIZE + thumb_packed
    end = at + body_packed
    if end > len(data):
        raise ValueError(f"{path}: truncated packed body")
    body = unpack(data[at:end], h["bodySize"])
    import statecanon  # stateHash covers the stored chunks, including the widescreen fallback.
    if statecanon.state_hash(body) != h["bodyHash"]:
        raise ValueError(f"{path}: body checksum mismatch")
    if h["flags"] & FLAG_WIDE_FULL:
        body = _unwrap_wide_body(body)
    return h, body


def read_trailer(path: Path) -> dict | None:
    """A portable slot's trailer (statefile.h): schemaHash, safePoint, strings {address: bytes}; None when the
    file has none. ValueError when it is damaged."""
    data = path.read_bytes()
    if data[:8] != b"XGSTATE\0" or not struct.unpack_from("<I", data, 180)[0] & FLAG_PORTABLE:
        return None
    at = HEADER_SIZE + struct.unpack_from("<I", data, 216)[0] + struct.unpack_from("<Q", data, 224)[0]
    t = data[at:]
    if len(t) < 48 or t[:8] != b"XGCANON\0" or struct.unpack_from("<II", t, 8) != (1, 0) or \
            struct.unpack_from("<Q", t, 16)[0] != len(t) - 24:
        raise ValueError(f"{path}: a damaged trailer")
    import statecanon  # (its stateHash)
    if struct.unpack_from("<Q", t, len(t) - 8)[0] != statecanon.state_hash(t[:-8]):
        raise ValueError(f"{path}: a damaged trailer")
    schema, safe, count = struct.unpack_from("<QiI", t, 24)
    strings, ip = {}, 40
    for _ in range(count):
        addr, n = struct.unpack_from("<QI", t, ip)
        strings[addr] = t[ip + 12:ip + 12 + n]
        ip += 12 + n
    return {"schemaHash": f"{schema:016x}", "safePoint": safe, "strings": strings}


def chunks(body: bytes) -> list[tuple[str, int, int]]:
    """(tag, offset of the data, size) for each chunk."""
    out = []
    ip = 0
    while ip < len(body):
        tl = body[ip]
        tag = body[ip + 1:ip + 1 + tl].decode(errors="replace")
        size = struct.unpack_from("<I", body, ip + 1 + tl)[0]
        out.append((tag, ip + 1 + tl + 4, size))
        ip += 1 + tl + 4 + size
    return out


# ---- commands -----------------------------------------------------------------------------


def cmd_info(args) -> int:
    h, body = read_state(Path(args.file))
    for k, v in h.items():
        print(f"{k:11} {v}")
    print(f"{'chunks':11} {len(chunks(body))}")
    t = read_trailer(Path(args.file))
    if t is not None:
        print(f"{'portable':11} schema {t['schemaHash']}, safe point {t['safePoint']:#x}, {len(t['strings'])} strings "
              f"({sum(len(v) for v in t['strings'].values())} bytes)")
    moment = exact_state(Path(args.file).read_bytes())
    if moment is not None:
        build, vblank = moment[16:32].hex(), struct.unpack_from("<I", moment, 60)[0]
        print(f"{'exact':11} vblank {vblank} ({vblank - h['vblank']} after the safe point), build {build}, "
              f"{struct.unpack_from('<Q', moment, 200)[0]} bytes")
    return 0


def write_output(path: Path, data: bytes) -> None:
    """Replace a save only after the new file has been flushed and closed."""
    try:
        mode = path.stat().st_mode
    except FileNotFoundError:
        mode = None
    if mode is not None and not stat.S_ISREG(mode):
        path.write_bytes(data)  # pipes and devices, e.g. /dev/stdout
        return
    if path.is_symlink():
        path = path.resolve()

    # Only clean up a file we created. Let the umask govern new files and
    # keep replacements private until we restore the original permissions.
    staged = path.with_name(f".statecheck-{os.urandom(12).hex()}.tmp")
    fd = os.open(staged, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o666 if mode is None else 0o600)
    try:
        with os.fdopen(fd, "wb") as f:
            if f.write(data) != len(data):
                raise OSError(f"{path}: short write")
            f.flush()
            if mode is not None:
                staged.chmod(stat.S_IMODE(mode))
            os.fsync(f.fileno())
        os.replace(staged, path)
    except BaseException:
        staged.unlink(missing_ok=True)
        raise


def cmd_exact(args) -> int:
    moment = exact_state(Path(args.file).read_bytes())
    if moment is None:
        print(f"{args.file}: no exact section", file=sys.stderr)
        return 1
    write_output(Path(args.out), moment)
    return 0


def cmd_anchor(args) -> int:
    write_output(Path(args.out), without_exact(Path(args.file).read_bytes()))
    return 0


def cmd_chunks(args) -> int:
    _, body = read_state(Path(args.file))
    for tag, _, size in chunks(body):
        print(f"{size:10} {tag}")
    return 0


def cmd_sign(args) -> int:
    out = Path(args.out or args.file)
    write_output(out, sign(Path(args.file).read_bytes(), test_key(Path(args.key))))
    return 0


def mask_guard(data: bytes, guard: bytes) -> bytes:
    """The stack protector's value, where frames keep it, as zeros."""
    out = bytearray(data)
    at = data.find(guard)
    while at >= 0:
        out[at:at + 8] = bytes(8)
        at = data.find(guard, at + 1)
    return bytes(out)


def executable(build: Path) -> tuple[list[str], Path]:
    """How to run the build's game, and the file itself (tools/xgrun.py): the Original's or the
    Enhanced's (XG_ENGINE), or a Windows build's (xenogears.exe) under Wine."""
    return xgrun.game_command(build), xgrun.game_executable(build)


def game_library(exe: Path) -> Path | None:
    """A shared-library build's game (port/CMakeLists.txt XG_SHARED): lib<exe>.so beside the
    executable, when the executable is its launcher (needs it), else None."""
    lib = exe.parent / f"lib{exe.name}.so"
    if not lib.exists():
        return None
    p = subprocess.run(["objdump", "-p", str(exe)], capture_output=True, text=True)
    return lib if re.search(rf"^\s*NEEDED\s+{re.escape(lib.name)}\s*$", p.stdout, re.M) else None


def build_symbols(build: Path | None) -> dict:
    """Addresses the comparison needs from the build: Battling's coroutine
    stacks and the module sections' starts (ELF or PE: a PE symbol has no
    size, so it runs to the next one)."""
    if build is None or not executable(build)[1].exists():
        return {}
    exe = executable(build)[1]
    lib = game_library(exe)
    if lib is not None:
        exe = lib
    out = {}
    text = subprocess.run(["nm", "-n", "-S", str(exe)], capture_output=True, text=True).stdout
    rows = []
    for line in text.splitlines():
        f = line.split()
        if len(f) == 4:
            rows.append((int(f[0], 16), int(f[1], 16), f[3]))
        elif len(f) == 3 and f[1] not in ("A", "a"):
            rows.append((int(f[0], 16), None, f[2]))
    for i, (addr, size, name) in enumerate(rows):
        name = re.sub(r"\.lto_priv\.\d+$", "", name)
        if size is None:
            size = next((a - addr for a, _, _ in rows[i + 1:] if a > addr), 0)
        if name in ("pcThreads", "VSync", "resumerSp") and name not in out:
            out[name] = (addr, size)
        elif name.startswith("__start_xgbss_"):
            out["section." + name[len("__start_xgbss_"):] + ".bss"] = addr
    text = subprocess.run(["objdump", "-h", str(exe)], capture_output=True, text=True).stdout
    for line in text.splitlines():
        f = line.split()
        if len(f) >= 4 and f[1].startswith("xgbss_"):
            out.setdefault("section." + f[1][6:] + ".bss", int(f[3], 16))
    return out


def at_bias(syms: dict, bias: int) -> dict:
    """The symbols' link addresses where a state's process had them: a PIE or a shared library
    sits at its load bias (the header's image field)."""
    if not bias:
        return syms
    return {k: ((v[0] + bias, v[1]) if isinstance(v, tuple) else v + bias) for k, v in syms.items()}


def dead_ranges(chunk: dict, syms: dict) -> dict[str, list[tuple[int, int]]]:
    """Per memory chunk, byte ranges the comparison leaves out:
    - below a stack pointer: what calls that returned left there (host code's
      values among them, different in every process);
    - from the parked stack pointer to the return address into VSync: the
      port's own frames of the park (hwWaitVSync, the state code), whose
      spare slots and saved registers depend on the port's path, not the
      game's (the game's own frames start above)."""
    dead: dict[str, list[tuple[int, int]]] = {}
    if "mem.stack.sp" not in chunk or "mem.stack.low" not in chunk:
        return dead
    sp = struct.unpack("<Q", chunk["mem.stack.sp"])[0]
    low = struct.unpack("<Q", chunk["mem.stack.low"])[0]
    stack = chunk.get("mem.stack", b"")
    vsync = syms.get("VSync")

    def park_frames(data: bytes, base: int, at: int) -> int:
        """The offset just past the return address into VSync above `at`."""
        if vsync is None:
            return at - base
        for off in range((at - base + 7) & ~7, len(data) - 7, 8):
            v = struct.unpack_from("<Q", data, off)[0]
            if vsync[0] <= v < vsync[0] + vsync[1]:
                return off + 8
        return at - base

    if low <= sp < low + len(stack):
        dead["mem.stack"] = [(0, park_frames(stack, low, sp))]
    elif "resumerSp" in syms and "section.battling.bss" in syms and "mem.battling.bss" in chunk:
        # Parked on a Battling stack: the game stack waits in the coroutine switch.
        rs = syms["resumerSp"][0] - syms["section.battling.bss"]
        resumer = struct.unpack_from("<Q", chunk["mem.battling.bss"], rs)[0]
        if low <= resumer < low + len(stack):
            dead["mem.stack"] = [(0, resumer - low)]
    if "pcThreads" in syms and "section.battling.bss" in syms and "mem.battling.bss" in chunk:
        start, size = syms["pcThreads"]
        base = syms["section.battling.bss"]
        bss = chunk["mem.battling.bss"]
        slot = 8 + (1 << 20)  # thread.c PcThread: the saved stack pointer, then its 1 MB stack
        for t in range(2):
            tsp = struct.unpack_from("<Q", bss, start - base + t * slot)[0]
            lo, hi = start + t * slot + 8, start + (t + 1) * slot
            if lo <= sp < hi:  # the park is on this thread's stack
                dead.setdefault("mem.battling.bss", []).append((lo - base, park_frames(bss, base, sp)))
            elif lo <= tsp <= hi:
                dead.setdefault("mem.battling.bss", []).append((lo - base, tsp - base))
            elif tsp == 0:  # never started: all of it
                dead.setdefault("mem.battling.bss", []).append((lo - base, hi - base))
    return dead


class ChunkOccurrence(NamedTuple):
    tag: str
    number: int

    def __str__(self) -> str:
        return f"{self.tag}#{self.number}"


def state_diffs(a: Path, b: Path, build: Path | None = None, live: bool = True) -> tuple[list[str], dict]:
    """Header mismatches, and per chunk the byte offsets that differ (the
    stack protector's values and, with live, dead stack bytes left out).
    Unique tags key the result directly. Repeated tags include their
    one-based occurrence so each strip has its own mask."""
    ha, ba = read_state(a)
    hb, bb = read_state(b)
    syms = build_symbols(build)
    header = []
    for key in ("build", "region", "disc", "vblank", "mode", "place", "dumpFrames"):
        if ha[key] != hb[key]:
            header.append(f"header {key}: {ha[key]} / {hb[key]}")
    ca, cb = chunks(ba), chunks(bb)
    tags = [c[0] for c in ca]
    if tags != [c[0] for c in cb]:
        header.append("the chunk lists differ")
    guard_a = next((ba[o:o + s] for t, o, s in ca if t == "mem.guard"), None)
    guard_b = next((bb[o:o + s] for t, o, s in cb if t == "mem.guard"), None)
    dead_a = dead_ranges({t: ba[o:o + s] for t, o, s in ca}, at_bias(syms, ha["image"])) if live else {}
    dead_b = dead_ranges({t: bb[o:o + s] for t, o, s in cb}, at_bias(syms, hb["image"])) if live else {}
    counts = Counter(tags)
    seen: Counter[str] = Counter()
    out: dict[str | ChunkOccurrence, set[int]] = {}
    for (tag, oa, sa), (_, ob, sb) in zip(ca, cb):
        seen[tag] += 1  # Equal and skipped chunks still count toward the next occurrence.
        if sa != sb:
            header.append(f"{tag}: {sa} / {sb} bytes")
            continue
        if tag == "mem.guard":
            continue  # the stack protector's value: each process its own
        x, y = ba[oa:oa + sa], bb[ob:ob + sb]
        if x == y:
            continue
        if tag.startswith("mem.") and guard_a and guard_b:
            x, y = mask_guard(x, guard_a), mask_guard(y, guard_b)
        if x != y and (tag in dead_a or tag in dead_b):
            if dead_a.get(tag) != dead_b.get(tag):
                header.append(f"{tag}: the parked stack pointers differ")
            else:
                x, y = bytearray(x), bytearray(y)
                for lo, hi in dead_a[tag]:
                    lo, hi = max(lo, 0), min(hi, sa)
                    if hi > lo:
                        x[lo:hi] = bytes(hi - lo)
                        y[lo:hi] = bytes(hi - lo)
                x, y = bytes(x), bytes(y)
        if x != y:
            diff_key = tag if counts[tag] == 1 else ChunkOccurrence(tag, seen[tag])
            out[diff_key] = {i for i in range(sa) if x[i] != y[i]}
    return header, out


def describe_diffs(header: list[str], diffs: dict, mask: dict | None = None, limit: int = 40) -> list[str]:
    problems = list(header)
    for tag, offs in diffs.items():
        if mask and tag in mask:
            offs = offs - mask[tag]
        if not offs:
            continue
        first = min(offs)
        problems.append(f"{tag}: {len(offs)} bytes differ, first at +0x{first:X}")
        if len(problems) > limit:
            problems.append("...")
            break
    return problems


def diff_states(a: Path, b: Path, show_all: bool = False, quiet: bool = False, build: Path | None = None,
                live: bool = True, mask: dict | None = None) -> list[str]:
    header, diffs = state_diffs(a, b, build, live)
    problems = describe_diffs(header, diffs, mask, 10 ** 9 if show_all else 40)
    if not quiet:
        for p in problems:
            print(p)
    return problems


def cmd_diff(args) -> int:
    problems = diff_states(Path(args.a), Path(args.b), args.all, build=Path(args.build) if args.build else None,
                           live=not args.raw)
    if not problems:
        print("identical")
    return 1 if problems else 0


# ---- the equivalence test ----------------------------------------------------------------

# The disc images by key (us1 ... jp2), relative to ROOT: tools/xgrun.py's.
DISCS = dict(xgrun.DISCS) if xgrun else {}


def pad_script(path: Path, seed: int, start: int = 200, end: int = 20000, buttons=None) -> None:
    """Random presses (the D-pad, Cross, Circle, Triangle, Square, L1, R1)."""
    import random

    rng = random.Random(seed)
    buttons = buttons or ["2000", "8000", "1000", "4000", "0040", "0020", "0010", "0080", "0004", "0008"]
    lines = []
    v = start
    while v < end:
        lines.append(f"{v} {rng.choice(buttons)}")
        v += rng.randint(4, 30)
        lines.append(f"{v} 0000")
        v += rng.randint(2, 20)
    path.write_text("\n".join(lines) + "\n")


def pad_steady(path: Path, button: str, start: int = 300, every: int = 40, end: int = 20000) -> None:
    """One button pressed for 4 vblanks every `every` vblanks."""
    lines = []
    for v in range(start, end, every):
        lines += [f"{v} {button}", f"{v + 4} 0000"]
    path.write_text("\n".join(lines) + "\n")


def pad_battle(path: Path, end: int = 20000) -> None:
    """The battle selector (XG_BOOT_MODE=2): a scene picked, Start, then the
    fight with Triangle (attack) and Cross alternating."""
    presses = [(500, "4000"), (530, "0040"), (700, "0040"), (712, "4000"), (724, "4000"), (736, "4000"),
               (778, "0800")]
    v, k = 1000, 0
    while v < end:
        presses.append((v, "0010" if k % 2 == 0 else "0040"))
        v, k = v + 20, k + 1
    lines = []
    for at, b in presses:
        lines += [f"{at} {b}", f"{at + 6} 0000"]
    path.write_text("\n".join(lines) + "\n")


# Each scene: the disc, N (the load point), M (the end), the environment, the
# input (a seed for random presses from `buttons`, ("steady", button), or
# None), and the disc run B starts from (default: the same).
SCENES = {
    "field": dict(disc="1", n=700, m=1700, env={"XG_FIELD": "8", "XG_PARTY": "0"}, pad=7),
    # Lahan attack, story progress 18. Keep the camera and effects scripted for repeatable timing.
    "lahan18": dict(disc="1", n=812, m=2240, pad=None, opt_in=True,
                    env={"XG_FIELD": "2", "XG_PARTY": "0,2,255", "XG_GAMESTATE": "0x1930=18,0x2320=0",
                         "XG_TEXT_AUTO_ADVANCE": "1"}),
    "menu": dict(disc="1", n=700, m=1500, env={"XG_BOOT_MODE": "5"}, pad=11,
                 buttons=["1000", "4000", "8000", "2000", "0040", "0040", "0020"]),
    "battle": dict(disc="1", n=1600, m=2800, env={"XG_BOOT_MODE": "2"}, pad="battle"),
    "worldmap": dict(disc="1", n=900, m=1900, env={"XG_BOOT_MODE": "3"}, pad=5),
    "movie": dict(disc="1", n=700, m=1500, env={"XG_BOOT_MODE": "6"}, pad=None),
    "opening": dict(disc="1", n=1300, m=2300, env={}, pad=None),
    "battling": dict(disc="1", n=1300, m=2300, env={"XG_BOOT_MODE": "4"}, pad=("steady", "0040"),
                     hold=8),  # the Enhanced arena's picture between right after a restore (its sandbox ring is host memory)
    "disc2": dict(disc="2", n=700, m=1700, env={"XG_FIELD": "616", "XG_PARTY": "0", "XG_PRESET": "disc2"}, pad=13),
    "disc2swap": dict(disc="2", n=700, m=1700, env={"XG_FIELD": "616", "XG_PARTY": "0", "XG_PRESET": "disc2"},
                      pad=13, bdisc="1"),
    # Speedup on (speedup.h): the battle's data load after N runs at 8x in A
    # and in B (loaded at N), then the battle with Speedup's pacing. The
    # stepped clock keeps the original single park per frame, so the
    # real-clock catch-up park (hwWaitVSyncSince) is not reached here.
    "speedup": dict(disc="1", n=600, m=1600, env={"XG_BOOT_MODE": "2", "XG_SPEEDUP": "1"}, pad="battle"),
    # Battle speed at 4x (xg-mrj.2, port/src/system/battlespeed.c): N falls in
    # the battle's 4x stretch (the audio clock a quarter of the game's), M in
    # a later one: the state carries the factor and the audio clock's anchor.
    "battlespeed": dict(disc="1", n=1500, m=2600, env={"XG_BOOT_MODE": "2", "XG_BATTLE_SPEED": "4"}, pad="battle"),
}


# The port's report of a lost Vulkan device before it aborts (port/src/gpu/vk.c's
# check: "vulkan: CALL failed (-4) at FILE:LINE"; -4 is VK_ERROR_DEVICE_LOST), on a
# line of its own: tools/port_tests.py's DEVICE_LOST, which looks for it in this
# script's output (xg-au4). A run of the game that fails with it in its own log
# (written by that run alone) passes the line on as it is; nothing else changes.
DEVICE_LOST = re.compile(r"^vulkan: \S.* failed \(-4\)(?: at \S+)?$", re.M)
_said = threading.Lock()  # run_port's threads write a whole line each


def run_port(build: Path, out: Path, disc: str, quit_at: int, env: dict) -> int:
    out.mkdir(parents=True, exist_ok=True)
    (out / "frames").mkdir(exist_ok=True)
    (out / "cards").mkdir(exist_ok=True)
    e = xgrun.game_env(out, quit_at, XG_DUMP_FRAMES=str(out / "frames"), XG_AUDIO_DUMP=str(out / "audio.pcm"))
    # A position-independent build runs at random addresses (port/src/main.c); these runs compare states byte for
    # byte across runs, so they keep one place (xg-89ft.12). A case can still clear it.
    e["XG_FIXED_ADDRESSES"] = "1"
    e.update(env)
    run = executable(build)[0]
    if run[0] == "wine":
        e.setdefault("WINEDEBUG", "-all")  # paths stay Unix ones: the process's drive is Z:
    with open(out / "port.log", "w") as log:
        p = subprocess.run(["nice", "-n", "19", "ionice", "-c3", "timeout", "-s", "INT", "-k", "30", "1200",
                            *run, str(ROOT / DISCS[disc])], env=e, stdout=log,
                           stderr=subprocess.STDOUT, cwd=out)
    if p.returncode != 0:
        lost = DEVICE_LOST.search((out / "port.log").read_text(errors="replace"))
        if lost is not None:
            with _said:
                sys.stdout.write(lost.group(0) + "\n")
                sys.stdout.flush()
    return p.returncode


def frame_at(frames: Path, vblank: int, cache: dict) -> str | None:
    """The hash of the picture shown at a vblank (dumps are written on change)."""
    if frames not in cache:
        names = sorted((int(m.group(1)), f) for f in os.listdir(frames)
                       if (m := re.match(r"frame_(\d+)\.png$", f)))
        cache[frames] = names
    best = None
    for v, f in cache[frames]:
        if v <= vblank:
            best = f
        else:
            break
    if best is None:
        return None
    return png_pixels_hash(frames / best)


def png_pixels_hash(path: Path) -> str:
    """The picture's size and pixels (a dump's text chunks name its vblank): its header and image data as
    stored (one build's dumps filter alike)."""
    import png

    head, raw = png.stream(path, crc=False)
    return hashlib.sha1(head.ihdr + raw).hexdigest()


def compare_frames(fa: Path, fb: Path, first: int, last: int, hold: tuple[int, int] | None = None,
                   notes: list[str] | None = None) -> list[str]:
    """The pictures of two runs per vblank. With hold=(v0, span), a vblank in
    v0..v0+span where B shows its previous picture again while A changed is
    noted (appended to notes), not failed: a picture between that B could not
    draw after a rewind restore or a load (the 60 Hz Battling's sandbox ring is
    host memory, not state). B's first picture after a load, with none of its
    own before it, shows the restored one again: A's previous."""
    cache: dict = {}
    names_a = {int(m.group(1)) for f in os.listdir(fa) if (m := re.match(r"frame_(\d+)\.png$", f))}
    names_b = {int(m.group(1)) for f in os.listdir(fb) if (m := re.match(r"frame_(\d+)\.png$", f))}
    points = sorted(v for v in names_a | names_b if first <= v <= last) or [first]
    bad, held = [], []
    for v in points:
        if frame_at(fa, v, cache) != frame_at(fb, v, cache):
            if hold and hold[0] <= v <= hold[0] + hold[1] and frame_at(fb, v, cache) == (
                    frame_at(fb, v - 1, cache) or frame_at(fa, v - 1, cache)):
                held.append(v)
            else:
                bad.append(v)
    if held and notes is not None:
        notes.append(f"held picture{'s' if len(held) > 1 else ''} after the restore at {', '.join(map(str, held))} (a picture between not replayed)")
    return [f"frames differ at {len(bad)} vblanks, first {bad[0]}"] if bad else []


def scene_test(build: Path, out: Path, name: str, jp: bool, extra: dict | None = None) -> tuple[list[str], list[str]]:
    """Problems, and notes. Four runs of the scene with the same input:
       A saves at N and at M; B loads A's N and saves at M; C and D save at
       M only. C and D show what differs between two plain runs (the
       game's own nondeterminism: masked, and named); A against C shows that
       saving changes nothing; B against A that a load continues the game
       exactly (the frames after N, the sound from N, the state at M)."""
    sc = SCENES[name]
    n, m, env, seed, buttons = sc["n"], sc["m"], sc["env"], sc["pad"], sc.get("buttons")
    region = "jp" if jp else "us"
    disc = region + sc["disc"]
    bdisc = region + sc.get("bdisc", sc["disc"])
    out.mkdir(parents=True, exist_ok=True)
    env = {**env, **(extra or {})}
    if seed == "battle":
        pad_battle(out / "pad.txt")
    elif isinstance(seed, tuple):
        pad_steady(out / "pad.txt", seed[1])
    elif seed is not None:
        pad_script(out / "pad.txt", seed, buttons=buttons)
    else:
        (out / "pad.txt").write_text("0 0000\n")
    env["XG_PAD_SCRIPT"] = str(out / "pad.txt")
    other = {"1": "2", "2": "1"}
    benv = dict(env)
    env.setdefault("XG_DISC2", str(ROOT / DISCS[region + other[sc["disc"]]]))
    benv.setdefault("XG_DISC2", str(ROOT / DISCS[region + other[bdisc[-1]]]))
    sa, sm, sb, sc, sd = (out / f for f in ("a_n.xgs", "a_m.xgs", "b_m.xgs", "c_m.xgs", "d_m.xgs"))
    for f in (sa, sm, sb, sc, sd):
        if f.exists():
            f.unlink()
    import concurrent.futures as cf

    with cf.ThreadPoolExecutor(3) as pool:
        ra = pool.submit(run_port, build, out / "a", disc, m + 120, {**env, "XG_STATE_SAVE": f"{n}:{sa},{m}:{sm}"})
        rc = pool.submit(run_port, build, out / "c", disc, m + 120, {**env, "XG_STATE_SAVE": f"{m}:{sc}"})
        rd = pool.submit(run_port, build, out / "d", disc, m + 120, {**env, "XG_STATE_SAVE": f"{m}:{sd}"})
        codes = (ra.result(), rc.result(), rd.result())
    if not (sa.exists() and sm.exists() and sc.exists() and sd.exists()):
        return [f"runs A, C, D (exit {codes}) did not write their states"], []
    benv["XG_PAD_SCRIPT"] = env["XG_PAD_SCRIPT"]
    if bdisc != disc:
        benv.pop("XG_PRESET", None)
    rb = run_port(build, out / "b", bdisc, m + 120, {**benv, "XG_STATE_LOAD": str(sa), "XG_STATE_SAVE": f"{m}:{sb}"})
    if not sb.exists():
        return [f"run B (exit {rb}) wrote no state"], []
    problems = [f"{r} exited {code}" for r, code in zip("ACDB", (*codes, rb)) if code != 0]
    notes = []
    header, nondet = state_diffs(sc, sd, build)
    if header:
        problems += [f"C/D: {p}" for p in header]
    for tag, offs in nondet.items():
        notes.append(f"two plain runs differ: {tag}, {len(offs)} bytes at +0x{min(offs):X} (masked)")
        # Whole words: a host pointer left in a frame differs in a varying number of its bytes.
        nondet[tag] = {(o & ~7) + k for o in offs for k in range(8)}
    ha, hm = read_state(sa)[0], read_state(sm)[0]
    first, last = ha["vblank"] + 1, hm["vblank"]
    audio = {r: (out / r / "audio.pcm").read_bytes() for r in "abc"}
    at, end = ha["dumpFrames"] * 4, hm["dumpFrames"] * 4
    # A save changes nothing.
    problems += [f"A/C (saving): {p}" for p in compare_frames(out / "a" / "frames", out / "c" / "frames", 0, last)]
    if audio["a"][:end] != audio["c"][:end]:
        problems.append("A/C (saving): audio differs")
    problems += [f"A/C (saving): {p}" for p in describe_diffs(*state_diffs(sm, sc, build), nondet)]
    # A load goes on exactly (but for a picture between B cannot draw right after it: the scene's hold, as
    # the rewind test's; a fresh process has no 60 Hz Battling sandbox ring either).
    held: list[str] = []
    hold = (ha["vblank"], SCENES[name]["hold"]) if SCENES[name].get("hold") else None
    problems += [f"B/A (loading): {p}" for p in compare_frames(out / "a" / "frames", out / "b" / "frames", first, last,
                                                               hold, held)]
    notes += [f"B/A (loading): {p}" for p in held]
    if audio["a"][at:end] != audio["b"][at:end]:
        diffs = next((i for i in range(at, min(len(audio["a"]), len(audio["b"]), end))
                      if audio["a"][i] != audio["b"][i]), None)
        problems.append(f"B/A (loading): audio differs from byte {diffs} (the state at {at}, compared to {end})")
    problems += [f"B/A (loading): {p}" for p in describe_diffs(*state_diffs(sm, sb, build), nondet)]
    notes.append(f"N={ha['vblank']} M={hm['vblank']}, {last - first + 1} vblanks, {(end - at) // 4} audio frames")
    return problems, notes


def cmd_run(args) -> int:
    build = Path(args.build).resolve()
    out = Path(args.out).resolve()
    # Leave expensive benchmark replays available by name without extending the default gate.
    names = args.scene or [name for name, spec in SCENES.items() if not spec.get("opt_in")]
    failed = 0
    for name in names:
        extra = dict(e.split("=", 1) for e in (args.env or []))
        problems, notes = scene_test(build, out / name, name, args.jp, extra)
        print(f"{name:10} {'ok' if not problems else 'FAIL'}", flush=True)
        for p in problems[:12]:
            print(f"           {p}")
        for p in notes:
            print(f"           ({p})")
        failed += bool(problems)
    print(f"statecheck: {len(names)} scene{'s' if len(names) != 1 else ''}, {len(names) - failed} ok"
          + (f", {failed} failed" if failed else ""))
    return 1 if failed else 0


# ---- rewind ---------------------------------------------------------------------------------


def rewind_test(build: Path, out: Path, name: str, jp: bool, extra: dict | None = None) -> tuple[list[str], list[str]]:
    """Four runs of the scene with the same input, each saving at M: C and D
    plain (the game's own nondeterminism, masked), R1 with rewind on and never
    used (capturing changes nothing), R2 with rewind on going back
    REWIND_STEPS captures at N (the replay from there reaches M exactly as C:
    the input is the same, the state at the capture exact). R1 and R2 must
    equal C: the frames, the audio dump (R2's is cut back at the rewind and
    written again) and the state at M."""
    sc = SCENES[name]
    n, m, env, seed, buttons = sc["n"], sc["m"], sc["env"], sc["pad"], sc.get("buttons")
    region = "jp" if jp else "us"
    disc = region + sc["disc"]
    out.mkdir(parents=True, exist_ok=True)
    env = {**env, **(extra or {})}
    if seed == "battle":
        pad_battle(out / "pad.txt")
    elif isinstance(seed, tuple):
        pad_steady(out / "pad.txt", seed[1])
    elif seed is not None:
        pad_script(out / "pad.txt", seed, buttons=buttons)
    else:
        (out / "pad.txt").write_text("0 0000\n")
    env["XG_PAD_SCRIPT"] = str(out / "pad.txt")
    env.setdefault("XG_DISC2", str(ROOT / DISCS[region + {"1": "2", "2": "1"}[sc["disc"]]]))
    states = {r: out / f"{r}_m.xgs" for r in ("c", "d", "r1", "r2")}
    for f in states.values():
        if f.exists():
            f.unlink()
    steps = 60
    runs = {
        "c": {},
        "d": {},
        "r1": {"XG_REWIND": "1"},
        "r2": {"XG_REWIND": "1", "XG_REWIND_AT": f"{n}:{steps}"},
    }
    import concurrent.futures as cf

    with cf.ThreadPoolExecutor(3) as pool:
        futures = {r: pool.submit(run_port, build, out / r, disc, m + 120, {**env, **e, "XG_STATE_SAVE": f"{m}:{states[r]}"})
                   for r, e in runs.items()}
        codes = {r: f.result() for r, f in futures.items()}
    missing = [r for r, f in states.items() if not f.exists()]
    if missing:
        return [f"runs {missing} wrote no state (exits {codes})"], []
    problems = [f"{r.upper()} exited {code}" for r, code in codes.items() if code != 0]
    notes = []
    header, nondet = state_diffs(states["c"], states["d"], build)
    problems += [f"C/D: {p}" for p in header]
    for tag, offs in nondet.items():
        notes.append(f"two plain runs differ: {tag}, {len(offs)} bytes at +0x{min(offs):X} (masked)")
        nondet[tag] = {(o & ~7) + k for o in offs for k in range(8)}
    last = read_state(states["c"])[0]["vblank"]
    end = read_state(states["c"])[0]["dumpFrames"] * 4
    audio_c = (out / "c" / "audio.pcm").read_bytes()[:end]
    log = (out / "r2" / "port.log").read_text(errors="replace")
    went = re.search(r"rewind: from vblank (\d+) back to (\d+)", log)
    for r in ("r1", "r2"):
        hold = (int(went.group(2)), sc["hold"]) if r == "r2" and went and sc.get("hold") else None
        fn: list[str] = []
        problems += [f"{r.upper()}/C: {p}" for p in compare_frames(out / "c" / "frames", out / r / "frames", 0, last, hold, fn)]
        notes += [f"{r.upper()}/C: {p}" for p in fn]
        if (out / r / "audio.pcm").read_bytes()[:end] != audio_c:
            problems.append(f"{r.upper()}/C: audio differs")
        header, diffs = state_diffs(states["c"], states[r], build)
        # A capture parks the game: the park's frames leave other leftovers on
        # the game stack than a run that never parks, and a game frame made
        # later over them keeps one in a padding slot (Battling's battlingMain:
        # 8 bytes beside its stack guard). One or two such words, with the
        # frames, the sound and every other chunk equal, are noted, not failed.
        stack = {t: o - nondet.get(t, set()) for t, o in diffs.items() if t in ("mem.stack", "mem.battling.bss")}
        words = {t: {x & ~7 for x in o} for t, o in stack.items() if o}
        if not header and all(t in stack for t, o in diffs.items() if o - nondet.get(t, set())) and \
                sum(len(w) for w in words.values()) <= 2:
            for t, w in words.items():
                notes.append(f"{r.upper()}/C: {t}: stack word{'s' if len(w) > 1 else ''} at "
                             f"{', '.join(f'+0x{x:X}' for x in sorted(w))} (a leftover in a frame's padding)")
        else:
            problems += [f"{r.upper()}/C: {p}" for p in describe_diffs(header, diffs, nondet)]
    if went is None:
        problems.append("R2 did not rewind")
    else:
        notes.append(f"R2 went back from vblank {went.group(1)} to {went.group(2)}, then on to M={last}")
    return problems, notes


def cmd_rewind(args) -> int:
    build = Path(args.build).resolve()
    out = Path(args.out).resolve()
    names = args.scene or ["field", "battle", "movie", "battling"]
    failed = 0
    extra = dict(e.split("=", 1) for e in (args.env or []))
    for name in names:
        problems, notes = rewind_test(build, out / name, name, args.jp, extra)
        print(f"{name:10} {'ok' if not problems else 'FAIL'}", flush=True)
        for p in problems[:12]:
            print(f"           {p}")
        for p in notes:
            print(f"           ({p})")
        failed += bool(problems)
    print(f"rewindcheck: {len(names)} scene{'s' if len(names) != 1 else ''}, {len(names) - failed} ok"
          + (f", {failed} failed" if failed else ""))
    return 1 if failed else 0


# ---- anchors -------------------------------------------------------------------------------


def cmd_anchors(args) -> int:
    """The anchor (port/src/system/stateanchor.c) is taken another way than a plain capture: its large chunks
    are copied together after the walk, by several threads, and the device's pixels are put into it later.
    XG_TEST_STATE_ANCHOR_CHECK has the game compare each anchor, once it is whole, with a plain capture made at
    its park: in a field with a wide picture (the wide target's strips are the pixels that come later), with
    the copy's helpers and without them, and with rewind capturing beside it, none may differ.

    Beside rewind the anchor completes nothing of rewind's first: a rewind capture owed its own device pixels
    stays as it is while the anchor is taken, and rewind's worker compares them later. So in that case
    XG_TEST_REWIND_CHECK also has the game compare rewind's image, chunk by chunk as each is taken in, with a
    plain capture made at the capture's park: none may differ either (the anchor wrote nothing of rewind's).

    The frames are not dumped here: a dump reads VRAM back every frame, and a capture then finds none of it
    drawn since. Without it VRAM's drawn tiles come later too, as in play, into the anchor and into rewind's
    image (the worker must have compared device pixels: the strips and VRAM, more than two chunks a capture)."""
    build = Path(args.build).resolve()
    out = Path(args.out).resolve()
    scene = SCENES["field"]
    disc = ("jp" if args.jp else "us") + scene["disc"]
    cases = {"helpers": {}, "alone": {"XG_STATE_COPY_HELPERS": "0"},
             "rewind": {"XG_REWIND": "1", "XG_TEST_REWIND_CHECK": "1"}}
    failed = 0
    for name, extra in cases.items():
        env = {**scene["env"], "XG_ASPECT": "16:9", "XG_TEST_STATE_ANCHOR_CHECK": "1", "XG_DUMP_FRAMES": "", **extra}
        code = run_port(build, out / name, disc, scene["m"], env)
        log = (out / name / "port.log").read_text(errors="replace")
        found = re.search(r"^state: anchor check: (\d+) anchors, (\d+) differ", log, re.M)
        problem = None
        if code != 0:
            problem = f"the game ended with {code}"
        elif found is None:
            problem = "no anchor was checked"
        elif int(found.group(1)) < 5:
            problem = f"only {found.group(1)} anchors in {scene['m']} vblanks"
        elif int(found.group(2)) != 0:
            first = re.search(r"^state: anchor check at .*$", log, re.M)
            problem = f"{found.group(2)} of {found.group(1)} anchors differ from a plain capture" + (
                f" ({first.group(0)[len('state: anchor check at '):]})" if first else "")
        said = f": {found.group(1)} anchors" if found else ""
        if problem is None and "XG_TEST_REWIND_CHECK" in extra:
            image = re.search(r"^rewind: check: (\d+) captures, (\d+) chunks compared at the park, (\d+) kept aside and "
                              r"(\d+) of device pixels compared by the worker, (\d+) differ", log, re.M)
            captures, live, aside, pixels, differ = (int(g) for g in image.groups()) if image else (0, 0, 0, 0, 0)
            if image is None:
                problem = "no rewind capture was checked"
            elif captures < 50 or live < captures or aside < captures:
                problem = f"only {captures} rewind captures ({live} and {aside} chunks) in {scene['m']} vblanks"
            elif pixels <= 2 * captures:
                problem = (f"the worker compared {pixels} chunks of device pixels in {captures} captures: "
                           "the strips and VRAM's drawn tiles did not both come later")
            elif differ != 0:
                first = re.search(r"^rewind: check: the capture at .*$", log, re.M)
                problem = f"{differ} of {live + aside + pixels} chunks of rewind's image differ from a plain capture" + (
                    f" ({first.group(0)[len('rewind: check: the capture at '):]})" if first else "")
            else:
                said += f", {captures} rewind captures ({pixels} chunks of device pixels by the worker)"
        print(f"{name:10} {'ok' if problem is None else 'FAIL'}" + (said if problem is None else ""), flush=True)
        if problem is not None:
            print(f"           {problem}")
            failed += 1
    print(f"anchorcheck: {len(cases)} cases, {len(cases) - failed} ok" + (f", {failed} failed" if failed else ""))
    return 1 if failed else 0


# ---- refusals ------------------------------------------------------------------------------


def cmd_refusals(args) -> int:
    """States the build must refuse, each with a message, the game going on: one
    from another build, a JP state in the US build (and back), one on a disc
    whose image is not set, a damaged one, a cut one, a missing one."""
    build = Path(args.build).resolve()
    out = Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    region = "jp" if args.jp else "us"
    other = "us" if args.jp else "jp"
    env = {"XG_FIELD": "8", "XG_PARTY": "0", "XG_PAD_SCRIPT": str(out / "pad.txt")}
    env.update(e.split("=", 1) for e in (args.env or []))
    (out / "pad.txt").write_text("0 0000\n")
    good = out / "good.xgs"
    if not good.exists():
        run_port(build, out / "make", region + "1", 420, {**env, "XG_STATE_SAVE": f"400:{good}"})
    if not good.exists():
        print("refusals: no state to start from")
        return 1
    data = bytearray(good.read_bytes())
    cases = {}
    b = bytearray(data)
    b[16] ^= 0xFF  # the build id
    cases["build"] = (bytes(b), "saved by (another build|version)")
    b = bytearray(data)
    b[220] ^= 1  # the engine (system/engine.h): the other one's state
    cases["engine"] = (bytes(b), "saved by the (Original|Enhanced) engine")
    b = bytearray(data)
    b[32:34] = other.upper().encode()
    cases["region"] = (bytes(b), f"a {other.upper()} state")
    b = bytearray(data)
    b[36] = 2  # on disc 2, which this run has no image for
    cases["disc"] = (bytes(b), "on Disc 2")
    b = bytearray(data)
    b[len(b) // 2] ^= 0x5A
    cases["damaged"] = (bytes(b), "damaged|does not fit")
    cases["cut"] = (bytes(data[:len(data) // 3]), "cut short|damaged")
    cases["missing"] = (None, "no such file")
    failed = 0
    for name, (content, expect) in cases.items():
        f = out / f"{name}.xgs"
        if content is None:
            f.unlink(missing_ok=True)
        else:
            f.write_bytes(content)
        code = run_port(build, out / name, region + "1", 700,
                        {**env, "XG_STATE_LOAD": str(f), "XG_STATE_SAVE": f"600:{out / name}.after.xgs",
                         "XG_DISC2": "none"})
        log = (out / name / "port.log").read_text(errors="replace")
        said = re.search(r"state: Cannot load[^\n]*", log)
        ok = code == 0 and said is not None and re.search(expect, said.group(0)) is not None and \
            (out / f"{name}.after.xgs").exists()
        failed += not ok
        print(f"{name:8} {'ok' if ok else 'FAIL'}  {said.group(0) if said else '(no refusal in the log)'}")
    print(f"refusals: {len(cases)} cases, {len(cases) - failed} refused with a message and the game went on")
    return 1 if failed else 0


# ---- the inventory -------------------------------------------------------------------------

def cmd_inventory(args) -> int:
    build = Path(args.build).resolve()
    inv = ROOT / "port/src/system/savestate_inventory.txt"
    known: dict[tuple[str, str], str] = {}
    bad = []
    for n, line in enumerate(inv.read_text().splitlines(), 1):
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        parts = line.split(None, 3)
        if len(parts) < 3 or parts[2] not in ("state", "derived", "host"):
            bad.append(f"{inv.name}:{n}: expected '<file> <static|*> <state|derived|host> [why]'")
            continue
        known[(parts[0], parts[1])] = parts[2]
    objdir = build / "CMakeFiles/platform.dir/src"
    if not objdir.is_dir():
        print(f"inventory: no platform objects in {build}")
        return 1
    objects = sorted(objdir.rglob("*.o"))
    found = []
    scan_failed = False
    for obj in objects:
        path = obj.relative_to(objdir)
        p = subprocess.run(["objdump", "-t", str(obj)], capture_output=True, text=True)
        if p.returncode:
            scan_failed = True
            error = f"inventory: objdump failed for {path} (exit {p.returncode})"
            bad.append(f"{error}: {p.stderr.strip()}" if p.stderr else error)
            continue
        if "__gnu_lto_slim" in p.stdout:
            print(f"inventory: {path} holds GCC's intermediate code alone, whose statics objdump cannot list: "
                  f"configure {build} with -DXG_FAT_LTO=ON")
            return 1
        rel = str(path)[:-2]  # gpu/gp0.c
        for line in p.stdout.splitlines():
            f = line.split()
            # (.data.rel.ro: constants with pointers in position-independent code, read-only once relocated)
            if len(f) >= 6 and f[2] == "O" and (f[3].startswith(".bss") or f[3].startswith(".data")) and \
                    not f[3].startswith(".data.rel.ro"):
                found.append((rel, re.sub(r"\.\d+$", "", f[-1])))
    if not objects:
        bad.append(f"inventory: no object files (*.o) in {objdir}")
    elif not scan_failed and not found:
        bad.append(f"inventory: no writable statics found in {objdir}")
    found = sorted(set(found))
    files = {o for o, _ in found}
    missing = [(o, s) for o, s in found if (o, s) not in known and (o, "*") not in known]
    stale = [k for k in known if k[0] in files and k[1] != "*" and k not in set(found)]
    for b in bad:
        print(b)
    for o, s in missing:
        print(f"unclassified: {o} {s} (add it to port/src/system/savestate_inventory.txt; if the game can see it, "
              f"save it in the file's xxxStateIo)")
    for o, s in stale:
        print(f"note: not in this build: {o} {s} (the other version's, or gone: then remove it)")
    states = sum(1 for o, s in found if known.get((o, s), known.get((o, "*"))) == "state")
    print(f"statevars: {len(found)} statics in {len(files)} files ({states} saved), "
          f"{len(missing)} unclassified" + (f", {len(stale)} entries not in this build" if stale else ""))
    return 1 if missing or bad else 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    env_help = "for every run (use XG_ENGINE=original or XG_ENGINE=enhanced to select an engine)"
    p = sub.add_parser("info")
    p.add_argument("file")
    p.set_defaults(fn=cmd_info)
    p = sub.add_parser("chunks")
    p.add_argument("file")
    p.set_defaults(fn=cmd_chunks)
    for name, fn in (("exact", cmd_exact), ("anchor", cmd_anchor)):
        p = sub.add_parser(name)
        p.add_argument("file")
        p.add_argument("out")
        p.set_defaults(fn=fn)
    p = sub.add_parser("sign")
    p.add_argument("file")
    p.add_argument("key", help="a test's key file (32 bytes; made when missing), never an installation's state.key")
    p.add_argument("--out", help="write here instead of over FILE")
    p.set_defaults(fn=cmd_sign)
    p = sub.add_parser("diff")
    p.add_argument("a")
    p.add_argument("b")
    p.add_argument("--all", action="store_true")
    p.add_argument("--build", help="the build that wrote them (Battling's stacks)")
    p.add_argument("--raw", action="store_true", help="dead stack bytes too")
    p.set_defaults(fn=cmd_diff)
    p = sub.add_parser("run")
    p.add_argument("build")
    p.add_argument("out")
    p.add_argument("--scene", action="append", choices=list(SCENES))
    p.add_argument("--jp", action="store_true")
    p.add_argument("--env", action="append", metavar="KEY=VALUE", help=env_help)
    p.set_defaults(fn=cmd_run)
    p = sub.add_parser("rewind")
    p.add_argument("build")
    p.add_argument("out")
    p.add_argument("--scene", action="append", choices=list(SCENES))
    p.add_argument("--jp", action="store_true")
    p.add_argument("--env", action="append", metavar="KEY=VALUE", help=env_help)
    p.set_defaults(fn=cmd_rewind)
    p = sub.add_parser("anchors")
    p.add_argument("build")
    p.add_argument("out")
    p.add_argument("--jp", action="store_true")
    p.set_defaults(fn=cmd_anchors)
    p = sub.add_parser("refusals")
    p.add_argument("build")
    p.add_argument("out")
    p.add_argument("--jp", action="store_true")
    p.add_argument("--env", action="append", metavar="KEY=VALUE", help=env_help)
    p.set_defaults(fn=cmd_refusals)
    p = sub.add_parser("inventory")
    p.add_argument("build")
    p.set_defaults(fn=cmd_inventory)
    args = ap.parse_args()
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
