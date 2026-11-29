#!/usr/bin/env python3
"""One engine's part of an executable with both engines (port/CMakeLists.txt XG_ENGINE=both).

    tools/engine_part.py part --objcopy OBJCOPY --nm NM [--ld LD] --entry NAME --tag o|e IN OUT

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

TAGS = ("o", "e")  # the Original's, the Enhanced's (tools/state_schema.py PART_TAGS)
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


def part_ranges(map_text: str, part: str) -> list[tuple[int, int]]:
    """Where the last link put one engine's part of an executable with both: the [start, end) address ranges
    of the input sections of engine-<part>.o in the executable's GNU ld link map, merged and in order. What
    tells the two engines' halves of the image apart (tools/state_schema.py --part, tools/payloadcheck.py)."""
    from payload_pe import map_spans  # (GNU ld's map lines, ELF and PE alike)
    wanted = f"engine-{part}.o"
    found = sorted((s.address, s.address + s.size) for s in map_spans(map_text) if Path(s.obj).name == wanted)
    merged: list[list[int]] = []
    for lo, hi in found:
        if merged and lo <= merged[-1][1]:
            merged[-1][1] = max(merged[-1][1], hi)
        else:
            merged.append([lo, hi])
    return [(lo, hi) for lo, hi in merged]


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
        final = names(nm, local)
        own = {name for kind, name in final if kind not in "UNn?-"}
        asked = sorted({name for kind, name in final if kind == "U"} & own)
        if asked:  # (they would find nothing at the last link: the definitions are local now)
            raise SystemExit(f"engine_part: {out.name} would ask for {len(asked)} names it defines itself: "
                             f"{', '.join(asked[:8])}{' ...' if len(asked) > 8 else ''}")
        local.replace(out)
    print(f"engine_part: {out.name}: entry {entry}, {len(sections)} module sections tagged xg{tag}, " +
          (f"{once} link-once sections made ordinary" if once is not None else
           f"{sum(1 for k, _ in syms if k == 'u')} unique names renamed"))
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
