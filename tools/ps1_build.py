#!/usr/bin/env python3
"""Build a PS1 disc image with this project's own changes to the game, from the
player's image: the C between `#ifdef XG_PS1_MODS` and its #else or #endif.

    python tools/ps1_build.py us --image disc.cue --out new.bin [--force]

The retail build never defines XG_PS1_MODS, so ninja's images stay retail's.
This tool compiles the C files that name it once more, with it defined and
otherwise as build.ninja does, in build/<ver>-ps1/; links them with the retail
build's other objects; writes the modules into a copy of the image
(tools/ps1_image.py); and compares the copy with the image it was given. It
needs what the retail build needs, and that build: tools/setup.sh,
tools/extract.py, tools/configure.py and ninja, in this order.

--image takes a .cue or a raw 2352-byte .bin and is only read; its modules must
be retail's where this tool changes them. --out is the new .bin; its .cue is
written beside it. Neither may exist yet, unless --force is given.

A change must fit in place. Refused: a module of another size, one in which a
function or a datum has moved, and one that no longer fits the disc compressed.
The new files take their names only after the comparison: when anything differs
outside the places of the changed modules they are removed, and the files that
--force would have replaced stay as they were.

Today's change: the picture behind the menus is dimmed a quarter as much, from
the title's Continue/New Game menu on (src/menu/m_801C65F4.c).
"""

from __future__ import annotations

import argparse
import hashlib
import shutil
import struct
import subprocess
import sys
from pathlib import Path
from typing import NamedTuple

import configure as C
import ps1_image as P
import variant_diff as V
from xenofs import USER_SIZE

ROOT = Path(__file__).resolve().parent.parent
DEFINE = "XG_PS1_MODS"


class Module(NamedTuple):
    retail: bytes  # the image built without the define, which is the retail module
    path: Path  # the image built with it
    note: str


# --- the modules ---------------------------------------------------------------------------------------------

def need(paths: list[str], what: str, how: str) -> None:
    missing = next((path for path in paths if not (ROOT / path).is_file()), None)
    if missing:
        raise ValueError(f"no {what} ({missing} is missing): run {how} first")


def changed_sources(mod: C.Module) -> list[str]:
    """The C files of a module that name the define."""
    sources = (C.source_of(mod, obj) for obj in C.objects(mod))
    return [src for src in sources if src.endswith(".c") and DEFINE in (ROOT / src).read_text()]


def changed_modules(version: str) -> dict[str, tuple[C.Module, list[str]]]:
    """The modules the define changes, with the C files that name it, once everything their build reads is there."""
    default, presets = C.load_presets()
    for program in ("ninja", "cpp"):
        if not shutil.which(program):
            raise ValueError(f"no {program}: install it first (tools/setup.sh)")
    for header in [*(ROOT / "include").rglob("*.h"), *(ROOT / "src").rglob("*.h")]:
        if DEFINE in header.read_text(errors="replace"):
            raise ValueError(f"{header.relative_to(ROOT)} names {DEFINE}: only C files may")
    modules = C.load_modules(version)
    need([f"{C.TOOLCHAIN}/bin/mips-linux-gnu-ld", f"{C.TOOLCHAIN}/maspsx/maspsx.py"], "toolchain", "tools/setup.sh")
    need([mod.linker_script for mod in modules], "split", f"python tools/configure.py {version}")
    found = {mod.name: (mod, sources) for mod in modules if (sources := changed_sources(mod))}
    if not found:
        raise ValueError(f"no C file of the {version} release names {DEFINE}")
    for mod, sources in found.values():
        need([f"{C.TOOLCHAIN}/{C.preset_for(src, default, presets, version)['cc']}/cc1" for src in sources],
             "compiler", "tools/setup.sh")
        need([f"disc/{version}/{mod.image}"], "extracted module", f"python tools/extract.py {version}")
        need([mod.undefined("syms"), mod.undefined("funcs")], "split", f"python tools/configure.py {version}")
        need([*C.objects(mod), f"{mod.build}/{mod.name}.syms.ld", f"{mod.build}/{mod.name}.elf",
              f"{mod.build}/{mod.name}.map"], "retail build", "ninja")
    return found


def ninja_text(modules: dict[str, tuple[C.Module, list[str]]], folder: str) -> tuple[str, dict[str, str]]:
    """A build file that makes each module twice in `folder`, without the define (retail/) and with it (changed/), and
    the linker scripts it reads: the retail ones, but for where the objects made here lie."""
    default, presets = C.load_presets()
    lines, scripts = [f"builddir = {folder}", *C.rule_lines()], {}
    for mod, sources in modules.values():
        for variant, flags in (("retail", ""), ("changed", f" -D{DEFINE}")):
            where = f"{folder}/{variant}"
            script, objects = (ROOT / mod.linker_script).read_text(), C.objects(mod)
            for src in sources:
                retail, own = f"{mod.build}/{src}.o", f"{where}/{src}.o"
                lines += C.c_lines(mod, src, own.removesuffix(".o"), default, presets, flags)
                script = script.replace(f"{retail}(", f"{own}(")
                objects[objects.index(retail)] = own
            scripts[f"{where}/{mod.name}.ld"] = script
            lines += C.image_lines(mod, objects, where, [f"{where}/{mod.name}.ld", mod.undefined("syms"),
                                                         mod.undefined("funcs"), f"{mod.build}/{mod.name}.syms.ld"])
    return "\n".join(lines) + "\n", scripts


def check_module(name: str, retail: bytes, changed: bytes) -> None:
    if len(changed) != len(retail):
        raise ValueError(f"module {name} has {len(changed)} bytes with {DEFINE}, and must have exactly the "
                         f"{len(retail)} of retail's")
    if changed == retail:
        raise ValueError(f"module {name} is the retail one with {DEFINE} too: nothing would change")


def symbols(elf: Path) -> set[str]:
    """Each symbol's address, size, kind and name."""
    out = subprocess.run([f"{V.TC}nm", "-S", str(elf)], capture_output=True, text=True, check=True).stdout
    return set(out.splitlines())


def check_layout(name: str, retail: set[str], changed: set[str]) -> None:
    moved = sorted({line.split()[-1] for line in retail ^ changed})
    if moved:
        raise ValueError(f"module {name}: {DEFINE} moves or resizes {len(moved)} symbols ({', '.join(moved[:4])}"
                         f"{', ...' if len(moved) > 4 else ''}); a change must fit in place")


def build_modules(version: str, folder: str | None = None) -> dict[str, Module]:
    """Every module the define changes, built in `folder` (build/<version>-ps1), by name."""
    folder = folder or f"build/{version}-ps1"
    modules = changed_modules(version)
    text, scripts = ninja_text(modules, folder)
    build_file = f"{folder}/build.ninja"
    for path, contents in {build_file: text, **scripts}.items():
        path = ROOT / path
        if not path.is_file() or path.read_text() != contents:  # An untouched script is no reason to link again.
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(contents)
    run = subprocess.run(["ninja", "-f", build_file], cwd=ROOT, stdout=subprocess.PIPE, text=True)
    if run.returncode:
        raise ValueError(f"the modules do not build:\n{run.stdout[-4000:].rstrip()}")
    entries = {e["name"]: e for e in P.manifest(version)["files"]}
    out = {}
    for name, (mod, sources) in modules.items():
        without, made = (ROOT / folder / variant for variant in ("retail", "changed"))
        retail, changed = ((where / mod.image).read_bytes() for where in (without, made))
        if hashlib.sha1(retail).hexdigest() != mod.sha1:
            raise ValueError(f"module {name} built without {DEFINE} is not the retail one: run ninja first")
        check_module(name, retail, changed)
        check_layout(name, *(symbols(where / f"{name}.elf") for where in (without, made)))
        rec = V.compare_module(name, entries[name], retail, changed, V.Layout(version, name), V.PortCopies(None), False)
        items = rec["functions"] + rec["data"]
        out[name] = Module(retail, made / mod.image, f"{name}: {sum(item['bytes'] for item in items)} of "
                           f"{len(retail)} bytes differ from retail's, in {', '.join(item['name'] for item in items)} "
                           f"({', '.join(sources)})")
    return out


# --- the image -----------------------------------------------------------------------------------------------

def compare(given: Path, made: Path, out: Path, entries: dict[str, dict], modules: dict[str, bytes]) -> list[str]:
    """A line for each file in which the new image differs from the given one. ValueError when it differs anywhere but
    in the places of these modules, or does not hold them there. out: the name `made` is to have, for the messages."""
    with V.Image(given) as old, V.Image(made) as new:
        if old.sectors != new.sectors:
            raise ValueError(f"{out} has {new.sectors} sectors, not the {old.sectors} of {given}")
        inside: dict[int, str] = {}  # sector -> the module it belongs to
        own: dict[str, str] = {}  # place -> the module it holds
        for name in modules:
            for place in P.places(old, entries[name]):
                own[place.where] = name
                inside |= dict.fromkeys(range(place.lba, place.lba + (place.size + USER_SIZE - 1) // USER_SIZE), name)
        changed = [lba for lba in range(old.sectors) if old.raw(lba) != new.raw(lba)]
        outside = [lba for lba in changed if lba not in inside]
        if outside:
            raise ValueError(f"{out} differs from {given} in {len(outside)} sectors outside the changed modules' "
                             f"places, from sector {outside[0]} on")
        lines = []
        table = [({"where": f"{r['dir']:02X}/{r['file']:02X}"} | r) for r in V.compare_files(old, new)]
        for r in table + [{"where": r["name"]} | r for r in V.compare_iso(old, new)]:
            if r["status"] == "same":
                continue
            if r["status"] != "changed":
                raise ValueError(f"{r['where']} is {r['status']} in {out}")
            lba, size = r["variant"]
            holds = sorted({inside[at] for at in changed if lba <= at < lba + (size + USER_SIZE - 1) // USER_SIZE})
            lines.append(f"{r['where']} differs: " + (own[r["where"]] if r["where"] in own else
                                                      f"it spans {', '.join(holds)}"))
        for name, data in modules.items():
            for place in P.places(new, entries[name]):
                if not V.same_copy(place.data, data):
                    raise ValueError(f"{out} does not hold the new {name} in {place.where}")
        return [*lines, f"nothing else differs: {len(changed)} of {old.sectors} sectors, all of them in "
                f"{', '.join(modules)}"]


def make_image(version: str, image: Path, modules: dict[str, Module], out: Path, force: bool = False,
               entries: dict[str, dict] | None = None) -> list[str]:
    """Write `out` and its .cue, the image with these modules, once a comparison of the two images finds the modules and
    nothing else. ValueError or OSError when it does not or that cannot be done: then there is no new file, and what was
    there (force) stays. entries: as rebuild()'s."""
    entries = entries or {e["name"]: e for e in P.manifest(version)["files"]}
    files = {name: module.path.read_bytes() for name, module in modules.items()}
    with V.Image(image) as disc:
        P.identify(disc, version)
        for name, module in modules.items():
            check_module(name, module.retail, files[name])
            for place in P.places(disc, entries[name]):
                if not V.same_copy(place.data, module.retail):
                    raise ValueError(f"{image}: its {name} module ({place.where}) is not the retail one, and what was "
                                     "changed there would be lost")
    found: list[str] = []
    lines = P.rebuild(version, image, {name: module.path for name, module in modules.items()}, out, force, entries,
                      lambda made: found.extend(compare(image, made, out, entries, files)))
    return lines + found


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("version", choices=sorted({version for version, _ in P.SUPPORTED}))
    ap.add_argument("--image", type=Path, required=True, help="the player's image (.cue or raw .bin); only read")
    ap.add_argument("--out", type=Path, required=True, help="the new image's .bin; its .cue is written beside it")
    ap.add_argument("--force", action="store_true", help="replace --out and its .cue when they exist")
    args = ap.parse_args(argv)
    try:
        modules = build_modules(args.version)
        print("\n".join(module.note for module in modules.values()), flush=True)
        print("\n".join(make_image(args.version, args.image, modules, args.out, args.force)))
    except (ValueError, OSError, struct.error, subprocess.CalledProcessError) as error:
        print(f"ps1_build: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
