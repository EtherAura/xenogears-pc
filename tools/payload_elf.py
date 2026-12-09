"""Verify read-only ELF archive ranges using the GNU link map and member bytes."""
from __future__ import annotations

import bisect
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import tempfile

from payload_pe import archive_members, compose, digest, map_spans


def record(exe: Path, strip: str) -> None:
    """Bind the map to the link output and to what cmake --install --strip writes."""
    mapping = Path(f"{exe}.map")
    with tempfile.TemporaryDirectory(prefix="payload-strip-") as temp:
        stripped = Path(temp) / exe.name
        result = subprocess.run([strip, "-o", str(stripped), str(exe)], capture_output=True)
        if result.returncode:
            raise ValueError(f"could not strip the linked ELF (exit {result.returncode})")
        seal = {"version": 1, "exe": digest(exe), "map": digest(mapping), "stripped": digest(stripped)}
    Path(f"{exe}.payload.json").write_text(json.dumps(seal, sort_keys=True) + "\n")


def verified_map(linked: Path, candidate: Path) -> str:
    path = Path(f"{linked}.map")
    try:
        seal = json.loads(Path(f"{linked}.payload.json").read_text())
        raw_map = path.read_bytes()
        if seal.get("version") != 1 or seal.get("exe") != digest(linked) or \
                seal.get("map") != hashlib.sha256(raw_map).hexdigest():
            raise ValueError("stale executable/map hashes")
        if digest(candidate) not in (seal["exe"], seal.get("stripped")):
            raise ValueError("candidate differs from both the linked and stripped ELF")
        return raw_map.decode()
    except (OSError, ValueError, AttributeError) as error:
        raise ValueError(f"no verified ELF linker map: {error}") from error


def object_sections(blob: bytes):
    if len(blob) < 64 or blob[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<HH", blob, 16) != (1, 62):
        raise ValueError("unsupported ELF archive member")
    offset, = struct.unpack_from("<Q", blob, 40)
    stride, count, names_index = struct.unpack_from("<HHH", blob, 58)
    if stride != 64 or not 0 < names_index < count or offset + stride * count > len(blob):
        raise ValueError("invalid ELF archive section table")

    def header(index):
        return struct.unpack_from("<IIQQQQIIQQ", blob, offset + stride * index)

    def contents(start, size):
        if start + size > len(blob):
            raise ValueError("truncated ELF archive section")
        return blob[start:start + size]

    _, names_type, _, _, names_offset, names_size, *_ = header(names_index)
    if names_type != 3:
        raise ValueError("invalid ELF archive section names")
    names = contents(names_offset, names_size)
    sections = [("", header(0))]
    for index in range(1, count):
        fields = header(index)
        name_at = fields[0]
        name_end = names.find(b"\0", name_at)
        if name_end < 0:
            raise ValueError("invalid ELF archive section name")
        sections.append((names[name_at:name_end].decode(), fields))
    return sections, contents


def read_only_sections(blob: bytes) -> dict[str, list[tuple[bytes, bool]]]:
    """Read ordinary allocated, read-only data sections from an x86-64 ELF object."""
    headers, contents = object_sections(blob)
    sections = {}
    for name, (_, kind, flags, _, start, size, _, _, _, entry_size) in headers:
        if kind == 1 and flags & 7 == 2 and size:
            sections.setdefault(name, []).append((contents(start, size), flags & 0x30 == 0x30 and entry_size == 1))
    return sections


def matches_jump_table(blob: bytes, span, text_span, linked: memoryview) -> bool:
    """Verify a complete table of local x86-64 PC32 references to its own function."""
    headers, contents = object_sections(blob)
    tables = [index for index, (name, fields) in enumerate(headers)
              if name == span.section and fields[1] == 1 and fields[2] & 0x37 == 2 and fields[5] == len(linked)]
    if len(tables) != 1 or len(linked) % 4:
        return False
    relocs = [fields for _, fields in headers if fields[1] in (4, 9) and fields[7] == tables[0]]
    if len(relocs) != 1:
        return False
    _, kind, _, _, start, size, symtab, _, _, stride = relocs[0]
    if kind != 4 or stride != 24 or size != 6 * len(linked) or not 0 < symtab < len(headers):
        return False
    _, (_, kind, _, _, symbols, symbol_size, _, _, _, symbol_stride) = headers[symtab]
    if kind != 2 or symbol_stride != 24:
        return False
    positions = set()
    for offset, info, addend in struct.iter_unpack("<QQq", contents(start, size)):
        symbol_offset = (info >> 32) * symbol_stride
        if info & 0xffffffff != 2 or offset % 4 or offset >= len(linked) or offset in positions:
            return False
        if symbol_offset + symbol_stride > symbol_size:
            return False
        _, flags, other, target, value, _ = struct.unpack(
            "<IBBHQQ", contents(symbols + symbol_offset, symbol_stride))
        if flags != 3 or other or value or not 0 < target < len(headers):  # local STT_SECTION
            return False
        name, fields = headers[target]
        if name != text_span.section or fields[1] != 1 or fields[2] & 7 != 6 or fields[5] != text_span.size:
            return False
        if not 0 <= addend - offset < text_span.size:
            return False
        expected = text_span.address + addend - (span.address + offset)
        if struct.unpack_from("<i", linked, offset)[0] != expected:
            return False
        positions.add(offset)
    return True


ARCHIVE_INPUT = re.compile(r"(.+\.a)\(([^()]+)\)")


class Origins:
    def __init__(self, build: Path, mapping: str, objects, parts: dict[str, tuple[str, Path]] | None = None):
        self.build = build
        mapped = map_spans(mapping)
        if parts:
            # An executable with both engines: the image's map names only each engine's part; the part's own map
            # places its inputs (payload_pe.compose, as for the Windows image).
            mapped = compose(mapped, parts)
        self.spans = [span for span in mapped
                      if span.section == ".rodata" or span.section.startswith(".rodata.")]
        self.text_spans = {}
        for span in mapped:
            if span.section.startswith(".text.") and ARCHIVE_INPUT.fullmatch(span.obj):
                self.text_spans.setdefault((span.obj, span.section), []).append(span)
        self.starts = [span.address for span in self.spans]
        if not self.spans or any(a.address + a.size > b.address for a, b in zip(self.spans, self.spans[1:])):
            raise ValueError("ELF linker map lacks non-overlapping read-only data inputs")
        self.objects = {p.resolve(): (category, source) for category, source, p, _ in objects}
        self.archives = {}
        self.sections = {}

    def origin(self, span, offset, data, isolated, linked):
        match = ARCHIVE_INPUT.fullmatch(span.obj)
        if match:
            path = (self.build / match[1]).resolve()
            member = match[2]
            key = path, member
            if path not in self.archives:
                self.archives[path] = archive_members(path.read_bytes())
            if key not in self.sections:
                self.sections[key] = [read_only_sections(blob) for blob in self.archives[path].get(member, [])]
            category, source = "library", f"library/{path.name}/{member}"
        else:
            path = (self.build / span.obj).resolve()
            if path not in self.objects:
                return None  # link-time optimisation's partitions, and inputs of no target: the usual audit
            category, source = self.objects[path]
            # A project object's strings, and the read-only data of a port source the link takes as compiled
            # (libchdr's decoders, built without LTO), go to the object the map names when its section holds
            # these bytes there. The window vote cannot tell zstd's ML_base (1, 2, 3...) from vk.c's LTO lane
            # constants, which count the same way, and a stripped package names no symbol (xg-myq2r). Game C
            # and generated data keep the usual audit (their module links).
            if not span.section.startswith(".rodata.str") and category != "port":
                return None
            key = path, ""
            if key not in self.sections:
                self.sections[key] = [read_only_sections(path.read_bytes())]

        # The entire source section fingerprint is part of the allowance key.
        # An archive name alone never provides an allowance.
        matches = {hashlib.sha256(section).hexdigest() for sections in self.sections[key]
                   for section, strings in sections.get(span.section, [])
                   if section[offset:offset + len(data)] == data or
                   # --unique isolates the contributor. GNU ld can still merge
                   # strings within that member, changing their offsets.
                   (isolated and strings and b"\0" not in data and data in section)}
        if match and not matches and linked is not None and span.section.startswith(".rodata."):
            text = self.text_spans.get((span.obj, ".text." + span.section.removeprefix(".rodata.")), [])
            members = self.archives[path].get(member, [])
            if len(text) == len(members) == 1 and matches_jump_table(members[0], span, text[0], linked):
                fingerprint = hashlib.sha256(members[0]).hexdigest()
                return category, source, f"{span.section}@pc32-{fingerprint}"
        if len(matches) != 1:
            return ("other", f"mapped ELF input bytes disagree or are ambiguous: {source}", "-") if match else None
        return category, source, f"{span.section}@{matches.pop()}" if match else "-"

    def pieces(self, address: int, data: bytes, section: str, vma: int, region: memoryview):
        at, end = address, address + len(data)
        while at < end:
            index = bisect.bisect_right(self.starts, at) - 1
            span = self.spans[index] if index >= 0 and at < self.spans[index].address + self.spans[index].size else None
            limit = span.address + span.size if span else (self.starts[index + 1] if index + 1 < len(self.starts) else end)
            stop = min(end, limit)
            contents = data[at - address:stop - address]
            key = None
            if span:
                start = span.address - vma
                size = len(region)
                isolated = (span.section, start, span.size) == (section, 0, size)
                linked = region[start:start + span.size] if 0 <= start <= size - span.size else None
                key = self.origin(span, at - span.address, contents, isolated, linked)
            yield at - address, stop - address, key
            at = stop
