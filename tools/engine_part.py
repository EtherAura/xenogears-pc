#!/usr/bin/env python3
"""One engine's part of an executable with both engines (port/CMakeLists.txt XG_ENGINE=both).

    tools/engine_part.py part --objcopy OBJCOPY --nm NM [--ld LD] --entry NAME --tag o|e|jo|je IN OUT

The executable that is handed out holds the Original and the Enhanced engine. The platform layer and
the menu are compiled against one engine's headers, so the two share no object: each engine is every
object its own executable links (platform, menu, game modules, generated data), linked into one
relocatable object by the build (the compiler driver with -r: link-time optimisation runs there), and
this makes that object a part two of which link into one program:

  - every name it defines becomes local, but its entry (NAME: xenogearsOriginalMain,
    xenogearsEnhancedMain; port/src/main.c), which the executable's main calls
    (port/src/launcher/engines.c). The two parts define the same thousands of names;
  - its game modules' sections, xgdata_<module> and xgbss_<module>, get the engine's tag
    (xgodata_<module>, xgedata_<module>) with the names the linker gives their bounds
    (__start_<section>, __stop_<section>: gen/modules.c's table of what a save state holds and an
    overlay's load resets). Left alike, the link would join the two engines' sections under one name
    and each engine would save and reset the other's data with its own;
  - a name the linker keeps one of in a whole program whatever its binding (ELF's STB_GNU_UNIQUE: a
    C++ inline function's static) is renamed with the tag: objcopy does not make those local;
  - a Windows (COFF) object's link-once sections become ordinary ones. A C++ inline function, a
    template's instance, a vtable or a type's description has a section of its own there
    (.text$<name>, .rdata$<name>), marked so that the linker keeps one of all with that name. The
    relocatable link has chosen the part's one copy and still leaves it marked; the last link
    would then keep the first part's and drop the second part's and the C++ library's own, whose
    users find nothing, since the copy kept answers to a local name. (ELF: the build's
    --force-group-allocation does the same in the relocatable link itself.) GNU ld's relocatable
    link also leaves some users of a dropped copy asking for its name as if nothing defined it
    (beside the kept copy's definition, in the same object); a second relocatable link of the
    object alone (--ld) binds them to it, which must happen while the name is still global.

  - an ELF object's call frame tables (.eh_frame) are made one run of records. A table may end in a
    terminator, a record of length zero, and an object linked from others by GNU ld has one after
    each of theirs (FreeBSD's game modules): in the part those sit in the middle, and LLVM's lld,
    which reads a table up to its first terminator, then finds the relocations of everything after
    it "not in any piece" and refuses the last link. Each terminator that has records after it
    becomes four more bytes of the record before it (zero is that record's padding, DW_CFA_nop), so
    no byte moves and no relocation changes.

IN is not changed. Stops, with the names, if OUT then still defines a name other than its entry that
another object could see, or still asks for a name it defines itself.
"""
from __future__ import annotations

import argparse
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

# The Original's, the Enhanced's; with both releases in the one executable (XG_BOTH_RELEASES) the Japanese
# release's two as well (tools/state_schema.py PART_TAGS).
TAGS = ("o", "e", "jo", "je")
BOUND = re.compile(r"^(_?_)(start|stop)_(xg)(data|bss)(_\w+)$")  # (_: a COFF name's leading underscore, none on x86-64)


def names(nm: str, obj: Path) -> list[tuple[str, str]]:
    """(kind, name) of every symbol: nm's letter (U undefined, lower case local, u unique) and its name."""
    p = subprocess.run([nm, str(obj)], capture_output=True, text=True)
    if p.returncode != 0:
        raise SystemExit(f"engine_part: {nm} {obj}: {p.stderr.strip()}")
    out = []
    for line in p.stdout.splitlines():
        m = re.match(r"^(?:[0-9a-fA-F]+)?\s+(\S)\s+(\S+)$", line)
        if m:
            out.append((m.group(1), m.group(2)))
    return out


LNK_COMDAT = 0x1000  # IMAGE_SCN_LNK_COMDAT (Microsoft's PE/COFF specification, section flags)


def coff_ordinary_sections(src: Path, out: Path) -> int | None:
    """A copy of an x86-64 COFF object with no section link-once any more: how many were (None: not such an
    object, nothing written). Only the flag: each section's name, bytes, relocations and symbols stay."""
    blob = bytearray(src.read_bytes())
    if len(blob) < 20 or struct.unpack_from("<H", blob)[0] != 0x8664:
        return None
    _, count, _, _, _, optional, _ = struct.unpack_from("<HHIIIHH", blob)
    if 20 + optional + count * 40 > len(blob):
        raise SystemExit(f"engine_part: {src}: cut COFF section table")
    were = 0
    for i in range(count):
        at = 20 + optional + i * 40 + 36
        flags, = struct.unpack_from("<I", blob, at)
        if flags & LNK_COMDAT:
            struct.pack_into("<I", blob, at, flags & ~LNK_COMDAT)
            were += 1
    out.write_bytes(blob)
    return were


# What a link map lists of a part and is no part of the loaded image: an ELF object's debugging information and
# notes. GNU ld gives each a place in its section counted from 0, which for the second part of an executable is a
# number as large as an address of the image (the first part's debugging information is that long).
# ELF .tbss and .tbss.* are zero-filled per thread and own no image bytes. The linker can put another
# part's data at the same addresses.
NOT_LOADED = re.compile(r"\.(debug|zdebug|comment|stab|gnu\.debuglto|gnu\.lto|note\.GNU-stack|"
                        r"symtab|strtab|shstrtab|tbss(?:\.|$))")


JP_PART_DIRS = ("jp", "jp-enhanced")  # the Japanese release's parts' builds (port/CMakeLists.txt XG_BOTH_RELEASES)


def is_part(obj: str, part: str) -> bool:
    """Whether a link map's input object is that part: engine-<engine>.o, the Japanese release's (part
    original-jp, enhanced-jp) from its build folder inside the executable's (jp/, jp-enhanced/), the US
    release's from anywhere else."""
    p = Path(obj)
    japanese = part.endswith("-jp")
    engine = part[:-3] if japanese else part
    return p.name == f"engine-{engine}.o" and (p.parent.name in JP_PART_DIRS) == japanese


SHARED_DATA_DIR = "xg_shared_data.dir"  # the parts' one copy of what they share (port/CMakeLists.txt xg_shared_data)


def is_shared_data(obj: str) -> bool:
    """Whether a link map's input object is one of the shared-data object's (linked into the executable once,
    outside every part): an object of CMake's xg_shared_data target."""
    return SHARED_DATA_DIR in Path(obj).parts


def part_ranges(map_text: str, part: str, loaded: list[tuple[int, int]] | None = None) -> list[tuple[int, int]]:
    """Where the last link put one engine's part of an executable with both: the [start, end) address ranges
    of the input sections of engine-<part>.o in the executable's link map, merged and in order. What tells the
    two engines' halves of the image apart (tools/state_schema.py --part, tools/payloadcheck.py). The ranges
    omit debugging information and zero-filled thread-local storage (NOT_LOADED). With `loaded`,
    keep only the ranges inside the image's loaded sections."""
    return input_ranges(map_text, lambda obj: is_part(obj, part), loaded)


def shared_data_ranges(map_text: str, loaded: list[tuple[int, int]] | None = None) -> list[tuple[int, int]]:
    """Where the last link put the shared-data object (is_shared_data), as part_ranges puts a part."""
    return input_ranges(map_text, is_shared_data, loaded)


def input_ranges(map_text: str, wanted, loaded: list[tuple[int, int]] | None = None,
                 *, section_name: str = "") -> list[tuple[int, int]]:
    """The merged [start, end) address ranges of the loaded input sections of the objects `wanted` (a test of a
    map's input object name) takes, in a GNU ld or LLVM lld link map (part_ranges).
    section_name restricts the match to that exact input section."""
    from payload_pe import map_spans  # (GNU ld's map lines, ELF and PE alike)
    if re.match(r"\s*VMA\s+LMA\s+Size\s+Align\s+Out\s+In\s+Symbol", map_text):
        # LLVM's lld (FreeBSD's linker): a table, an input section's line "VMA LMA Size Align file:(section)"
        found = sorted((int(m[1], 16), int(m[1], 16) + int(m[2], 16)) for m in re.finditer(
            r"^\s*([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)\s+\d+\s+(\S.*):\((\S+)\)\s*$", map_text, re.M)
            if int(m[1], 16) and int(m[2], 16) and (not section_name or m[4] == section_name)
            and wanted(m[3]) and not NOT_LOADED.match(m[4]))
    else:
        found = sorted((s.address, s.address + s.size) for s in map_spans(map_text)
                       if (not section_name or s.section == section_name) and wanted(s.obj) and not NOT_LOADED.match(s.section))
    if loaded is not None:
        inside = []
        for lo, hi in found:
            for a, b in loaded:
                if lo < b and a < hi:
                    inside.append((max(lo, a), min(hi, b)))
        found = sorted(inside)
    merged: list[list[int]] = []
    for lo, hi in found:
        if merged and lo <= merged[-1][1]:
            merged[-1][1] = max(merged[-1][1], hi)
        else:
            merged.append([lo, hi])
    return [(lo, hi) for lo, hi in merged]


def elf_whole_frame_tables(src: Path, out: Path) -> int | None:
    """A copy of a 64-bit little-endian ELF object whose .eh_frame sections have no terminator before their last
    record: how many were folded into the record before them (None: not such an object, nothing written)."""
    blob = bytearray(src.read_bytes())
    if len(blob) < 64 or blob[:6] != b"\x7fELF\x02\x01":
        return None
    shoff, = struct.unpack_from("<Q", blob, 0x28)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", blob, 0x3A)
    if shentsize != 64 or not shoff:
        raise SystemExit(f"engine_part: {src}: no ELF section table")

    def header(index: int):
        return struct.unpack_from("<IIQQQQIIQQ", blob, shoff + 64 * index)

    if shnum == 0:  # (more sections than the field holds: the count is the first header's size)
        shnum = header(0)[5]
    if shstrndx == 0xFFFF:
        shstrndx = header(0)[6]
    names_at, names_size = header(shstrndx)[4:6]
    names = bytes(blob[names_at:names_at + names_size])
    folded = 0
    for index in range(1, shnum):
        name, kind, _, _, at, size, *_ = header(index)
        if names[name:names.find(b"\0", name)] != b".eh_frame" or kind == 8:  # (8: SHT_NOBITS)
            continue
        end, pos, last = at + size, at, None
        while pos + 4 <= end:
            length, = struct.unpack_from("<I", blob, pos)
            if length == 0xFFFFFFFF:  # (a 64-bit record: its length follows)
                last, pos = None, pos + 12 + struct.unpack_from("<Q", blob, pos + 4)[0]
            elif length:
                last, pos = pos, pos + 4 + length
            elif any(blob[pos + 4:end]):  # a terminator with records after it
                if last is None:
                    raise SystemExit(f"engine_part: {src}: a call frame table's terminator at {pos - at:#x} has no "
                                     "record before it to join")
                struct.pack_into("<I", blob, last, struct.unpack_from("<I", blob, last)[0] + 4)
                folded += 1
                pos += 4
            else:
                break  # the table's own end
    out.write_bytes(blob)
    return folded


def run(cmd: list[str]) -> None:
    p = subprocess.run(cmd, capture_output=True, text=True)
    if p.returncode != 0:
        raise SystemExit(f"engine_part: {' '.join(cmd[:1])} failed: {p.stderr.strip() or p.stdout.strip()}")


def part(objcopy: str, nm: str, ld: str | None, entry: str, tag: str, src: Path, out: Path) -> int:
    syms = names(nm, src)
    if not any(kind == "T" and name == entry for kind, name in syms):
        raise SystemExit(f"engine_part: {src} does not define its entry {entry} (port/src/main.c XG_ENGINE_ENTRY)")
    renames: dict[str, str] = {}
    sections: dict[str, str] = {}
    for kind, name in syms:
        m = BOUND.match(name)
        if m and kind in "Uw":  # the bounds of a module's section: the linker defines them at the last link
            lead, which, xg, what, module = m.groups()
            renames[name] = f"{lead}{which}_{xg}{tag}{what}{module}"
            sections[f"{xg}{what}{module}"] = f"{xg}{tag}{what}{module}"
        elif kind == "u":
            renames[name] = f"{name}.xg{tag}"
    if not sections:
        raise SystemExit(f"engine_part: {src} names no module section bounds (__start_xgdata_<module>): not a game's objects")
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        ordinary = Path(tmp) / "ordinary.o"
        once = coff_ordinary_sections(src, ordinary)
        if once is not None:
            if not ld:
                raise SystemExit("engine_part: a Windows object needs --ld (the second relocatable link)")
            bound = Path(tmp) / "bound.o"
            run([ld, "-r", "-o", str(bound), str(ordinary)])
            src = bound
            syms = names(nm, src)
        whole = Path(tmp) / "whole.o"
        frames = elf_whole_frame_tables(src, whole)
        if frames is not None:
            src = whole
        table = Path(tmp) / "names"
        table.write_text("".join(f"{old} {new}\n" for old, new in sorted(renames.items())))
        named = Path(tmp) / "named.o"
        run([objcopy, f"--redefine-syms={table}", *[f"--rename-section={old}={new}" for old, new in sorted(sections.items())],
             str(src), str(named)])
        local = Path(tmp) / "local.o"
        run([objcopy, f"--keep-global-symbol={entry}", str(named), str(local)])
        left = sorted({name for kind, name in names(nm, local)
                       if kind not in "UNn?-" and (kind.isupper() or kind == "u") and name != entry
                       and name not in renames.values()})
        if left:
            raise SystemExit(f"engine_part: {out.name} would still define {len(left)} names besides {entry}: "
                             f"{', '.join(left[:8])}{' ...' if len(left) > 8 else ''}")
        # (Among the names that were global: a file's own static of a name another file takes from a library,
        # a static bind beside the C library's, is no such case.)
        own = {name for kind, name in names(nm, named) if kind.isupper() and kind not in "UN"}
        asked = sorted({name for kind, name in names(nm, local) if kind == "U"} & own)
        if asked:  # (they would find nothing at the last link: the definitions are local now)
            raise SystemExit(f"engine_part: {out.name} would ask for {len(asked)} names it defines itself: "
                             f"{', '.join(asked[:8])}{' ...' if len(asked) > 8 else ''}")
        local.replace(out)
    print(f"engine_part: {out.name}: entry {entry}, {len(sections)} module sections tagged xg{tag}, " +
          (f"{once} link-once sections made ordinary" if once is not None else
           f"{sum(1 for k, _ in syms if k == 'u')} unique names renamed, {frames} call frame terminators folded"))
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = ap.add_subparsers(dest="command", required=True)
    p = sub.add_parser("part", help="make a relocatable object of an engine's objects that engine's part")
    p.add_argument("--objcopy", default="objcopy")
    p.add_argument("--nm", default="nm")
    p.add_argument("--ld", help="the target's ld: a Windows (COFF) object's second relocatable link")
    p.add_argument("--entry", required=True, help="the engine's entry, the one name the part keeps")
    p.add_argument("--tag", required=True, choices=TAGS, help="the engine's letter in its module sections' names")
    p.add_argument("src", type=Path)
    p.add_argument("out", type=Path)
    args = ap.parse_args()
    return part(args.objcopy, args.nm, args.ld, args.entry, args.tag, args.src, args.out)


if __name__ == "__main__":
    sys.exit(main())
