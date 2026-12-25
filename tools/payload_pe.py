"""PE payload origins: GNU ld input ranges, bound to the image, checked
against COFF object bytes. No symbol-size guesses: COFF labels name a run
only after its section-relative bytes agree with the linked image.

COFF/archive field layouts: Microsoft's published PE/COFF specification,
https://learn.microsoft.com/en-us/windows/win32/debug/pe-format . The map
grammar is measured from this project's MinGW GNU ld output.
"""
from __future__ import annotations

from dataclasses import dataclass
import bisect
import hashlib
import io
import json
from pathlib import Path
import re
import struct


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def is_x64_dll(data: bytes) -> bool:
    if len(data) < 64 or data[:2] != b"MZ":
        return False
    pe, = struct.unpack_from("<I", data, 0x3c)
    if pe < 64 or pe + 26 > len(data) or data[pe:pe + 4] != b"PE\0\0":
        return False
    machine, _, _, _, _, optional, flags = struct.unpack_from("<HHIIIHH", data, pe + 4)
    return (machine == 0x8664 and bool(flags & 0x2000) and optional >= 2 and pe + 24 + optional <= len(data)
            and struct.unpack_from("<H", data, pe + 24) == (0x20b,))


def refused_by_windows(data: bytes) -> str | None:
    """Why Windows does not start this executable ("not a valid Win32 application"), None when its section table is
    in order: the headers, then each section from the next multiple of the section alignment on, with no gap and
    no overlap. GNU ld puts the first section one alignment in, however long the table before it is, and Wine
    starts what comes of that. A ValueError when the headers are cut or damaged."""
    if len(data) < 64 or data[:2] != b"MZ":
        raise ValueError("cut or damaged PE image: no MZ header")
    pe, = struct.unpack_from("<I", data, 0x3c)
    if pe + 24 > len(data) or data[pe:pe + 4] != b"PE\0\0":
        raise ValueError("cut or damaged PE image: no PE header")
    count, optional = struct.unpack_from("<H12xH", data, pe + 6)
    table = pe + 24 + optional + 40 * count  # where the section table ends
    # (PE32 or PE32+: the fields read here are at the same places in both.)
    if optional < 64 or table > len(data) or data[pe + 24:pe + 26] not in (b"\x0b\x01", b"\x0b\x02"):
        raise ValueError(f"cut or damaged PE image: no whole headers for its {count} sections")
    alignment, = struct.unpack_from("<I", data, pe + 24 + 32)
    image, headers = struct.unpack_from("<II", data, pe + 24 + 56)
    if not alignment or alignment & (alignment - 1) or headers > len(data):
        raise ValueError(f"cut or damaged PE image: SectionAlignment {alignment:#x} and SizeOfHeaders {headers:#x} "
                         f"in a file of {len(data):#x} bytes")
    if table > headers:
        return f"the table of its {count} sections ends at {table:#x}, past the headers' end at {headers:#x}"
    end = headers
    for i in range(count):
        name, size, address = struct.unpack_from("<8sII", data, pe + 24 + optional + 40 * i)
        due = -(-end // alignment) * alignment
        if address != due:
            what = (f"{count} sections' headers end at {headers:#x}" if i == 0 else
                    f"the section before it, of {count} sections, ends at {end:#x}")
            return f"section {name.rstrip(bytes(1)).decode(errors='replace')} starts at {address:#x}, not {due:#x}: {what}"
        end = address + max(size, 1)
    if image != -(-end // alignment) * alignment:
        return f"the image's size is {image:#x}, but its {count} sections end at {end:#x}"
    return None


def export_ordinals(data: bytes, sections: list[tuple[int, int, int, str, bool]]) -> tuple[int, int] | None:
    """Locate the identity export ordinal table in a validated x64 PE DLL."""
    pe, = struct.unpack_from("<I", data, 0x3c)
    optional = pe + 24
    optional_size, = struct.unpack_from("<H", data, pe + 20)
    if optional_size < 120:
        return None
    # PE32+: image base, NumberOfRvaAndSizes, then the export directory entry.
    base, = struct.unpack_from("<Q", data, optional + 24)
    count, rva, length = struct.unpack_from("<III", data, optional + 108)
    section = next((s for s in sections if s[3] == ".edata" and s[4]), None)
    if not count or section is None:
        return None
    offset, size, address, _, _ = section
    if base + rva != address or not 40 <= length <= size or offset + length > len(data):
        return None
    ordinal_base, functions, names, function_rva, name_rva, ordinal_rva = struct.unpack_from("<6I", data, offset + 16)
    if (ordinal_base != 1 or not 0 < functions == names <= 65536 or function_rva != rva + 40
            or name_rva != function_rva + 4 * functions or ordinal_rva != name_rva + 4 * names):
        return None
    first = offset + ordinal_rva - rva
    end = first + 2 * names
    if end > offset + length or data[first:end] != struct.pack(f"<{names}H", *range(names)):
        return None
    return first, end


# An executable with both engines (port/CMakeLists.txt XG_ENGINE=both) links two parts per release, four with
# XG_BOTH_RELEASES. Its map names each part as one relocatable object. The map beside each part gives the
# offsets of that engine's objects within it. compose() puts the maps together using the names from part_name().
PART_MAPS = {"engine-original.o": "engine-original.o.map", "engine-enhanced.o": "enhanced/engine-enhanced.o.map",
             "jp/engine-original.o": "jp/engine-original.o.map",
             "jp-enhanced/engine-enhanced.o": "jp-enhanced/engine-enhanced.o.map"}


JP_PART_DIRS = ("jp", "jp-enhanced")  # (tools/engine_part.py JP_PART_DIRS: the Japanese release's parts' builds)


def part_name(obj: str) -> str:
    """An input object's name as compose() keys its part: the file's name (engine-original.o), with the folder of
    a Japanese release's part before it (jp/engine-original.o), whose file name is a US part's too."""
    p = Path(obj)
    return f"{p.parent.name}/{p.name}" if p.parent.name in JP_PART_DIRS else p.name


def part_maps(exe: Path) -> dict[str, Path]:
    """The part maps beside an executable with both engines (none beside an executable of one engine)."""
    return {name: exe.parent / rel for name, rel in PART_MAPS.items() if (exe.parent / rel).is_file()}


def seal(exe: Path, *, map_bytes: bytes | None = None) -> dict:
    """What binds an executable to the maps it is audited by: its own, and its parts' when it has parts."""
    out = {"version": 1, "exe": digest(exe),
           "map": digest(Path(str(exe) + ".map")) if map_bytes is None else hashlib.sha256(map_bytes).hexdigest()}
    parts = part_maps(exe)
    if parts:
        out["parts"] = {name: digest(path) for name, path in sorted(parts.items())}
    return out


def record(exe: Path) -> None:
    Path(str(exe) + ".payload.json").write_text(json.dumps(seal(exe), sort_keys=True) + "\n")


def verified_map(exe: Path) -> str:
    mapping = Path(str(exe) + ".map")
    try:
        recorded = json.loads(Path(str(exe) + ".payload.json").read_text())
        data = mapping.read_bytes()
        if recorded != seal(exe, map_bytes=data):
            raise ValueError("stale executable/map hashes")
        with io.TextIOWrapper(io.BytesIO(data)) as text:
            return text.read()
    except (OSError, ValueError) as e:
        raise ValueError(f"no verified PE linker map for {exe}: {e}; rebuild with the current port CMake") from e


@dataclass(frozen=True)
class Span:
    address: int
    size: int
    section: str
    obj: str


def map_spans(text: str) -> list[Span]:
    out = []
    pending = None
    for line in text.splitlines():
        m = re.match(r"^ (\S+)\s+(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s+(.+\.(?:o|obj)(?:\))?)$", line)
        if m:
            section, address, size, obj = m.groups()
        else:
            m = re.match(r"^ (\S+)\s*$", line)
            if m:
                pending = m[1]
                continue
            m = re.match(r"^\s+(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s+(.+\.(?:o|obj)(?:\))?)$", line)
            if not pending or not m:
                pending = None
                continue
            section, (address, size, obj) = pending, m.groups()
        pending = None
        if int(address, 16) and int(size, 16):
            out.append(Span(int(address, 16), int(size, 16), section, obj))
    return sorted(out, key=lambda s: s.address)


def part_sections(text: str) -> dict[str, list[list[Span]]]:
    """A part's link map (a relocatable link: every output section starts at 0): its output sections by name, in the
    map's order (a name may come more than once: sections a C++ function has of its own), each with its inputs at
    their offsets in it. A section's line starts in the first column; its inputs' lines are indented, as in
    map_spans, and may sit at offset 0."""
    out: dict[str, list[list[Span]]] = {}
    current: list[Span] | None = None
    pending = None
    at = text.find("Linker script and memory map")
    for line in text[max(at, 0):].splitlines():
        m = re.match(r"^([^\s*/(][^\s]*)(?:\s+0x[0-9a-fA-F]+\s+0x[0-9a-fA-F]+)?\s*$", line)
        if m:
            current = []
            out.setdefault(m[1], []).append(current)
            pending = None
            continue
        m = re.match(r"^ (\S+)\s+(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s+(.+\.(?:o|obj)(?:\))?)$", line)
        if m:
            section, address, size, obj = m.groups()
        else:
            m = re.match(r"^ (\S+)\s*$", line)
            if m:
                pending = m[1]
                continue
            m = re.match(r"^\s+(0x[0-9a-fA-F]+)\s+(0x[0-9a-fA-F]+)\s+(.+\.(?:o|obj)(?:\))?)$", line)
            if not pending or not m:
                pending = None
                continue
            section, (address, size, obj) = pending, m.groups()
        pending = None
        if current is not None and int(size, 16):
            current.append(Span(int(address, 16), int(size, 16), section, obj))
    return out


def compose(spans: list[Span], parts: dict[str, tuple[str, Path]]) -> list[Span]:
    """The input ranges of an executable with both engines, down to the engines' own objects: each range the
    executable's map gives a part's section is replaced by that section's inputs from the part's map (parts: the
    part's name in the executable's map -> its map's text and the folder its inputs' paths are relative to, its
    build's), moved to where the section is. A part's Nth section of a name is the executable's Nth input of that
    name from that part (both maps keep the object's order among sections of one name); a game module's sections
    carry the engine's letter in the executable and not in the part (tools/engine_part.py). A range with no
    counterpart, or one the part's map does not fit in, stays the part's own: Origins leaves it to the evidence of
    the engine's objects, as it leaves link-time optimisation's. The inputs' names come back absolute."""
    inner = {name: part_sections(text) for name, (text, _) in parts.items()}
    taken: dict[tuple[str, str], int] = {}
    out = []
    for span in spans:
        name = part_name(span.obj)
        if name not in parts or span.obj.endswith(")"):
            out.append(span)
            continue
        base = parts[name][1]
        section = re.sub(r"^xg(?:o|e|jo|je)(data|bss)_", r"xg\1_", span.section)
        nth = taken.get((name, section), 0)
        taken[name, section] = nth + 1
        candidates = inner[name].get(section, [])
        inputs = candidates[nth] if nth < len(candidates) else []
        if not inputs or max(i.address + i.size for i in inputs) > span.size:
            out.append(span)
            continue
        for i in inputs:
            archive = re.match(r"^(.+\.a)\((.+)\)$", i.obj)
            obj = f"{(base / archive[1]).resolve()}({archive[2]})" if archive else str((base / i.obj).resolve())
            out.append(Span(span.address + i.address, i.size, i.section, obj))
    return sorted(out, key=lambda s: s.address)


def archive_members(blob: bytes) -> dict[str, list[bytes]]:
    """GNU/MS archives, including long names and duplicate member names."""
    if not blob.startswith(b"!<arch>\n"):
        raise ValueError("not a COFF archive")
    out: dict[str, list[bytes]] = {}
    at, strings = 8, b""
    while at < len(blob):
        header = blob[at:at + 60]
        if len(header) != 60 or header[58:] != b"`\n":
            raise ValueError("damaged archive header")
        name = header[:16].decode("ascii").rstrip()
        size = int(header[48:58])
        at += 60
        if size < 0 or size > len(blob) - at:
            raise ValueError("invalid archive member size")
        data = blob[at:at + size]
        if len(data) != size:
            raise ValueError("cut archive member")
        at += size + (size & 1)
        if name == "//":
            strings = data
        elif name.startswith("/") and name[1:].isdigit():
            offset = int(name[1:])
            if offset >= len(strings):
                raise ValueError("invalid archive long name")
            name = re.split(rb"[\0\n]", strings[offset:], maxsplit=1)[0].rstrip(b"/").decode()
            out.setdefault(name, []).append(data)
        elif not name.startswith("/"):
            out.setdefault(name.rstrip("/"), []).append(data)
    return out


class Coff:
    def __init__(self, blob: bytes):
        if len(blob) < 20:
            raise ValueError("cut COFF header")
        machine, count, _, symbols, nsyms, optional, _ = struct.unpack_from("<HHIIIHH", blob)
        if machine not in (0x8664, 0x14c) or 20 + optional + count * 40 > len(blob):
            raise ValueError("unsupported or cut COFF sections")
        end = symbols + nsyms * 18
        if end + 4 > len(blob):
            raise ValueError("cut COFF symbols")
        length, = struct.unpack_from("<I", blob, end)
        strings = blob[end:end + length]
        if length < 4 or len(strings) != length:
            raise ValueError("cut COFF strings")

        def string(offset: int) -> str:
            if offset < 4 or offset >= len(strings):
                raise ValueError("invalid COFF string offset")
            return strings[offset:].split(b"\0", 1)[0].decode(errors="replace")

        self.sections: list[tuple[str, bytes]] = []
        for i in range(count):
            at = 20 + optional + i * 40
            rawname, _, _, size, offset = struct.unpack_from("<8sIIII", blob, at)
            name = rawname.split(b"\0", 1)[0].decode()
            if name.startswith("/"):
                name = string(int(name[1:]))
            data = blob[offset:offset + size] if offset else b""
            if offset and len(data) != size:
                raise ValueError("cut COFF section")
            self.sections.append((name, data))
        self.labels: dict[int, list[tuple[int, str]]] = {}
        i = 0
        while i < nsyms:
            at = symbols + i * 18
            rawname, value, section, _, storage, aux = struct.unpack_from("<8sIhHBB", blob, at)
            name = string(struct.unpack_from("<I", rawname, 4)[0]) if rawname[:4] == b"\0" * 4 else \
                rawname.split(b"\0", 1)[0].decode(errors="replace")
            if 0 < section <= count and storage in (2, 3) and name != self.sections[section - 1][0]:
                self.labels.setdefault(section, []).append((value, name))
            i += 1 + aux
            if i > nsyms:
                raise ValueError("cut COFF auxiliary symbols")
        for labels in self.labels.values():
            labels.sort()

    def identify(self, section: str, offset: int, data: bytes) -> list[tuple[int, int, str]] | None:
        for i, (name, contents) in enumerate(self.sections, 1):
            if name != section or contents[offset:offset + len(data)] != data:
                continue
            # String pools can follow the last named object in a section:
            # do not pretend a nearest label gives an exact object size.
            if all(32 <= b < 127 for b in data) and (b" " in data or re.fullmatch(rb"[0-9a-fA-F]{16,}", data)):
                return [(0, len(data), "string_" + hashlib.sha256(data).hexdigest()[:16])]
            labels = self.labels.get(i, [])
            points = sorted({0, len(data)} | {v - offset for v, _ in labels if offset < v < offset + len(data)})
            out = []
            for lo, hi in zip(points, points[1:]):
                before = [(v, n) for v, n in labels if v <= offset + lo]
                label = before[-1][1] if before else f"{section}+0x{offset + lo:x}"
                out.append((lo, hi, label))
            return out
        return None


class Origins:
    def __init__(self, build: Path, mapping: str, objects: list[tuple[str, str, Path, str]],
                 parts: dict[str, tuple[str, Path]] | None = None):
        self.build = build
        self.spans = map_spans(mapping)
        if not self.spans:
            raise ValueError("PE linker map has no input ranges")
        # an executable with both engines: its parts' own inputs (compose), each engine's module objects
        self.parts = set(parts or ())
        self.modules = {(build / "modules").resolve()} | {(base / "modules").resolve() for _, base in (parts or {}).values()}
        if parts:
            self.spans = compose(self.spans, parts)
        self.starts = [s.address for s in self.spans]
        if any(a.address + a.size > b.address for a, b in zip(self.spans, self.spans[1:])):
            raise ValueError("overlapping PE linker input ranges")
        self.objects = {p.resolve(): (cat, src) for cat, src, p, _ in objects}
        self.archives: dict[Path, dict[str, list[bytes]]] = {}
        self.coff: dict[tuple[Path, str], list[Coff]] = {}

    def origin(self, span: Span, offset: int, data: bytes):
        obj = span.obj
        archive = re.match(r"^(.+\.a)\((.+)\)$", obj)
        if archive:
            path = (self.build / archive[1]).resolve()
            member = archive[2]
            key = path, member
            if path not in self.archives:
                self.archives[path] = archive_members(path.read_bytes())
            if key not in self.coff:
                self.coff[key] = [Coff(b) for b in self.archives[path].get(member, [])]
            source, category = f"library/{path.name}/{member}", "library"
        else:
            path = (self.build / obj).resolve()
            if path in self.objects:
                category, source = self.objects[path]
            elif path.parent in self.modules:
                return [(0, len(data), ("generated", f"modules/{path.name}", "-"))]
            elif re.search(r"\.ltrans\d+(?:\.ltrans)?\.o$", path.name):
                return [(0, len(data), None)]  # GCC LTO: original object/symbol evidence handles these
            elif part_name(str(path)) in self.parts:
                return [(0, len(data), None)]  # a part's range its own map does not place: the same evidence
            else:
                return [(0, len(data), ("other", f"unknown mapped input: {obj}", "-"))]
            key = path, ""
            if key not in self.coff:
                self.coff[key] = [Coff(path.read_bytes())]
        # The map cannot distinguish same-named archive members. Every byte
        # match must agree on both the span boundaries and their labels.
        labels = None
        for coff in self.coff[key]:
            match = coff.identify(span.section, offset, data)
            if match is None:
                continue
            if labels is not None and match != labels:
                return [(0, len(data), ("other", f"ambiguous archive members disagree: {source}", "-"))]
            labels = match
        if labels is not None:
            return [(lo, hi, (category, source, label)) for lo, hi, label in labels]
        # A mapped input that no longer agrees must not borrow another
        # object's allowance (including when a build's objects are stale).
        return [(0, len(data), ("other", f"mapped input bytes disagree: {source}", "-"))]

    def pieces(self, address: int, data: bytes):
        at, end = address, address + len(data)
        while at < end:
            i = bisect.bisect_right(self.starts, at) - 1
            span = self.spans[i] if i >= 0 and at < self.spans[i].address + self.spans[i].size else None
            stop = min(end, span.address + span.size if span else self.starts[i + 1] if i + 1 < len(self.starts) else end)
            contents = data[at - address:stop - address]
            for lo, hi, key in self.origin(span, at - span.address, contents) if span else [(0, len(contents), None)]:
                yield at - address + lo, at - address + hi, key
            at = stop
