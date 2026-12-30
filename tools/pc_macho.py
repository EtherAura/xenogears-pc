"""Darwin arm64 game-module objects. Only plain little-endian MH_OBJECT is accepted, and a
linked MH_EXECUTE for reading its sections and symbols back."""
import hashlib
import struct
import subprocess
from dataclasses import dataclass
from pathlib import Path


@dataclass
class Section:
    index: int
    header: int
    segment: str
    name: str
    address: int
    size: int
    offset: int
    relocations: int
    count: int
    flags: int

    @property
    def key(self):
        return self.segment + "," + self.name


class Object:
    def __init__(self, data, executable=False):
        if len(data) < 32:
            raise ValueError("truncated Mach-O header")
        magic, cpu, _, kind, count, sizeofcmds = struct.unpack_from("<6I", data)
        if (magic, cpu, kind) != (0xfeedfacf, 0x100000c, 2 if executable else 1):
            raise ValueError("expected a thin arm64 Mach-O " + ("executable" if executable else "relocatable object"))
        commands_end = 32 + sizeofcmds
        if commands_end > len(data):
            raise ValueError("Mach-O load commands extend beyond the file")
        self.data = bytearray(data)
        self.sections = []
        self.symtab = self.dysymtab = None
        pos = 32
        for _ in range(count):
            if pos + 8 > commands_end:
                raise ValueError("invalid Mach-O load command header")
            cmd, size = struct.unpack_from("<II", data, pos)
            if size < 8 or pos + size > commands_end:
                raise ValueError("invalid Mach-O load command")
            if cmd == 0x19:  # LC_SEGMENT_64
                if size < 72:
                    raise ValueError("invalid Mach-O LC_SEGMENT_64 size")
                nsects, = struct.unpack_from("<I", data, pos + 64)
                if 72 + 80 * nsects > size:
                    raise ValueError("Mach-O sections extend beyond LC_SEGMENT_64")
                for i in range(nsects):
                    h = pos + 72 + 80 * i
                    sn, sg, addr, length, offset, _, rel, nr, flags = struct.unpack_from("<16s16sQQ5I", data, h)
                    self.sections.append(Section(len(self.sections) + 1, h, sg.rstrip(b"\0").decode(),
                                                 sn.rstrip(b"\0").decode(), addr, length, offset, rel, nr, flags))
            elif cmd == 2:  # LC_SYMTAB
                self.symtab = pos + 8
            elif cmd == 11:  # LC_DYSYMTAB
                self.dysymtab = pos + 8
            pos += size

    def symbols(self, sections=None, *, weak_refs_only=False):
        """name -> (section index, address) for each defined symbol, None for one that is only
        referenced or is a tentative definition (common). With sections (indices), only the
        symbols defined in those: modules linked together repeat each other's private names.
        With weak_refs_only, only undefined weak references (N_WEAK_REF)."""
        sym, count, strings, size = struct.unpack_from("<4I", self.data, self.symtab)
        strings_end = strings + size
        if strings_end > len(self.data):
            raise ValueError("Mach-O string table extends beyond the file")
        out = {}
        for i in range(count):
            strx, kind, sect, desc, value = struct.unpack_from("<IBBHQ", self.data, sym + 16 * i)
            if weak_refs_only and (kind & 0x0e or value or not desc & 0x40):
                continue
            if kind & 0xe0:  # debugger entries
                continue
            defined = (kind & 0x0e) == 0x0e
            if sections is not None and not (defined and sect in sections):
                continue
            if strx >= size:
                raise ValueError(f"Mach-O symbol {i} string index {strx} is outside the string table")
            start = strings + strx
            end = self.data.find(b"\0", start, strings_end)
            if end == -1:
                raise ValueError(f"Mach-O symbol {i} name has no NUL terminator in the string table")
            name = self.data[start:end].decode()
            out[name] = (sect, value) if defined else out.get(name)
        return out

    def data_sections(self):
        # C initializers, strings, literals and switch tables. Exclude code and linker metadata.
        sections = []
        for s in self.sections:
            if not s.size or s.flags & 255 in (1, 12, 18):
                continue
            if s.segment in ("__DATA", "__DATA_CONST") or (
                s.segment == "__TEXT" and s.name in ("__const", "__cstring", "__literal4", "__literal8", "__literal16")
            ):
                if s.offset + s.size > len(self.data):
                    raise ValueError(f"section {s.key} extends beyond the file")
                sections.append((s.key, s.size, s.offset))
        return sections

    def relocated(self, name):
        s = next(sec for sec in self.sections if sec.key == name)
        if s.count and s.relocations + 8 * s.count > len(self.data):
            raise ValueError(f"Mach-O relocation table for {s.key} extends beyond the file")
        keep = set()
        for i in range(s.count):
            at, info = struct.unpack_from("<iI", self.data, s.relocations + 8 * i)
            width = 1 << ((info >> 25) & 3)
            if at < 0 or at + width > s.size:
                raise ValueError(f"invalid relocation in {name}")
            keep.update(range(at, at + width))
        return keep

    def mark_sources(self, anchors):
        """Anchor each stripped input section at its first byte and make its contents writable.

        Insert external N_SECT definitions before the undefined nlist entries. Indices of those
        undefined symbols move, including their uses in relocation_info and the indirect table.
        Leave the section offsets and relocation addends in place.
        """
        data = self.data
        sym, count, strings, size = struct.unpack_from("<4I", data, self.symtab)
        local, nlocal, external, nexternal, undef, nundef = struct.unpack_from("<6I", data, self.dysymtab)
        if (local, external, undef, undef + nundef) != (0, nlocal, nlocal + nexternal, count):
            raise ValueError("unsupported Mach-O symbol ordering")
        if any(struct.unpack_from("<6I", data, self.dysymtab + 24)) or any(
                struct.unpack_from("<4I", data, self.dysymtab + 56)):
            raise ValueError("expected per-section relocations in a plain clang object")
        names = data[strings:strings + size]
        entries = bytearray()
        for sec in self.sections:
            if sec.key in anchors:
                key = anchors[sec.key]
                entries.extend(struct.pack("<IBBHQ", len(names), 0x0f, sec.index, 0, sec.address))
                names.extend(("_" + key).encode() + b"\0")
                struct.pack_into("<16s16s", data, sec.header, b"__data", b"__DATA")
                struct.pack_into("<I", data, sec.header + 64, 0)  # S_REGULAR, no literal pooling
            for i in range(sec.count):
                pos = sec.relocations + 8 * i + 4
                info, = struct.unpack_from("<I", data, pos)
                if info & (1 << 27) and info & 0xffffff >= undef:
                    struct.pack_into("<I", data, pos, info + len(anchors))
        indirect, nindirect = struct.unpack_from("<2I", data, self.dysymtab + 48)
        for i in range(nindirect):
            pos = indirect + i * 4
            idx, = struct.unpack_from("<I", data, pos)
            if not idx & 0xc0000000 and idx >= undef:
                struct.pack_into("<I", data, pos, idx + len(anchors))
        # Keep the original offsets among the bytes that the restore table addresses.
        flags, = struct.unpack_from("<I", data, 24)
        struct.pack_into("<I", data, 24, flags & ~0x2000)  # MH_SUBSECTIONS_VIA_SYMBOLS
        table = data[sym:sym + undef * 16] + entries + data[sym + undef * 16:sym + count * 16]
        data.extend(bytes(-len(data) % 8))
        struct.pack_into("<4I", data, self.symtab, len(data), count + len(anchors), len(data) + len(table), len(names))
        struct.pack_into("<2I", data, self.dysymtab + 12, nexternal + len(anchors), undef + len(anchors))
        data.extend(table)
        data.extend(names)


NO_EXPORTS = "xg_no_exports"  # tools/pc_link.py and tools/pc_srcdata.py start every export list with it


def section_names(module):
    # Stable within the 16-byte Mach-O limit, independent of which modules are built together.
    suffix = hashlib.sha256(module.encode()).hexdigest()[:12]
    return "xgd" + suffix, "xgb" + suffix


def link(module, linker, objects, exports, output, tmp):
    data, bss = section_names(module)
    partial = Path(tmp) / "allocated.o"
    args = [linker, "-r", "-arch", "arm64"]
    subprocess.run([*args, "-v", "-d", "-rename_section", "__DATA", "__data", "__DATA", data,
                    "-rename_section", "__DATA", "__common", "__DATA", bss,
                    "-rename_section", "__DATA", "__bss", "__DATA", bss, *objects, "-o", partial], check=True)
    # ld-classic exports all newly allocated commons in the first pass. Localize only afterwards.
    # The lists' first line keeps objcopy's symbol file from being empty. It names no symbol.
    names = Path(tmp) / "exports"
    wanted = sorted("_" + n for n in set(exports) - {NO_EXPORTS})
    names.write_text("".join(n + "\n" for n in wanted))
    allocated = Object(partial.read_bytes()).symbols()
    missing = [n for n in wanted if allocated.get(n) is None]
    if missing:
        # Say what each input made of the name: the linker only reports who refers to it.
        lines = []
        for name in missing[:8]:
            seen = [Path(o).name for o in objects if Object(Path(o).read_bytes()).symbols().get(name)]
            lines.append(f"  {name[1:]}: " + ("defined in " + ", ".join(seen) + ", lost in the partial link" if seen
                                         else "no input defines it (an alias whose host is a common symbol stays undefined)"))
        raise SystemExit(f"pc_macho: {module}: {len(missing)} exported names have no definition:\n" + "\n".join(lines))
    subprocess.run([*args, "-exported_symbols_list", names, partial, "-o", output], check=True)


def bounds(module, kind, end):
    data, bss = section_names(module)
    section = data if kind == "data" else bss
    return f'__asm("section${"end" if end else "start"}$__DATA${section}")'
