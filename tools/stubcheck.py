#!/usr/bin/env python3
"""Review the functions the PC link stubs (a call that silently returns 0).

    python tools/stubcheck.py --build build/pc/gates [--build build/pc/gates-enhanced ...]

tools/pc_link.py gives every function the game C calls (or its data points at)
and nothing defines a stub in <build>/gen/stubs.c: it reports itself once
(portStub) and returns 0, whatever the caller passed. The link succeeds, so a
call that lost its function (a name the symbol files no longer give, an
overlay's function called by its address name) goes on as a silent no-op.
pc_link lists them in <build>/gen/stubs.txt: the name, the modules that
reference it, and the names the symbol files give its address.

For configured builds also check the other direction. A weak call by the
platform to the game can be left null when its definition becomes local in
the module link. Check the objects themselves, independently of the generated
platform and export lists. This check cannot be waived by reviewing a stub.

Every stub must be reviewed in tools/stubcheck_allow.txt, one per line:

    <name> | <reason>

The reason says why a call that returns 0 and does nothing is right there (the
caller never runs on the PC, the result is unused and nothing is missed), or
what fixes it. A new stub fails the check; a reviewed name no build checked has
is reported as stale. Each build without gen/stubs.txt gets a `note: skipped`
line. If no report was checked, the verdict starts with `stubcheck: skipped:`
and the exit status is 0. Exit status 1 for an unreviewed stub or a missing export.
"""
from __future__ import annotations

import argparse
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ALLOW = ROOT / "tools" / "stubcheck_allow.txt"
HEADER = re.compile(r"^# xenogears-pc-link-stubs region=(us|jp) engine=(\S+)$")
LINE = re.compile(r"^(\w+) (\S+) (\S+)$")


def load_allow(path: Path) -> dict[str, str]:
    allow: dict[str, str] = {}
    for n, line in enumerate(path.read_text().splitlines(), 1):
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        parts = [p.strip() for p in line.split("|")]
        if len(parts) != 2 or not re.fullmatch(r"\w+", parts[0]) or not parts[1]:
            raise SystemExit(f"stubcheck: {path.name}:{n}: not '<name> | <reason>'")
        if parts[0] in allow:
            raise SystemExit(f"stubcheck: {path.name}:{n}: {parts[0]} is listed twice")
        allow[parts[0]] = parts[1]
    return allow


def read_stubs(path: Path) -> tuple[str, str, list[tuple[str, str, str]]]:
    lines = path.read_text().splitlines()
    m = HEADER.match(lines[0]) if lines else None
    if not m:
        raise SystemExit(f"stubcheck: {path}: not a tools/pc_link.py stubs.txt")
    rows = []
    for line in lines[1:]:
        if line.startswith("#"):
            continue
        t = LINE.match(line)
        if not t:
            raise SystemExit(f"stubcheck: {path}: unreadable line {line!r}")
        rows.append((t[1], t[2], t[3]))
    return m[1], m[2], rows


def globals_of(objects: list[Path]) -> tuple[set[str], set[str]]:
    """Global definitions and references, including weak ones. Batch nm for the
    game's many objects. Mach-O nm lists weak imports as U too. On COFF a weak
    fallback (.weak.name.caller) does not define name."""
    import pc_link

    defined, used = set(), set()
    with objects[0].open("rb") as f:
        head = f.read(8)
    for start in range(0, len(objects), 128):
        batch = objects[start:start + 128]
        out = subprocess.run([*pc_link.nm_tool(head), "-g", *batch], capture_output=True, text=True, check=True).stdout
        for line in out.splitlines():
            fields = line.split()
            if len(fields) not in (2, 3):
                continue
            kind, name = fields[-2:]
            if head == pc_link.MACHO:
                if not name.startswith("_"):
                    continue
                name = name[1:]
            if len(fields) == 2 and kind in ("U", "w", "v"):
                used.add(name)
            elif len(fields) == 3 and kind.isupper():
                if name == "__gnu_lto_slim":
                    raise SystemExit("stubcheck: nm cannot read intermediate code (build with -DXG_FAT_LTO=ON)")
                defined.add(name)
    return defined, used


def missing_exports(build: Path) -> list[str]:
    """Only a module defines the name. Does a module still export it?"""
    cmake = build / "CMakeFiles"

    def objects(target):
        return [p for p in (cmake / (target + ".dir")).rglob("*.o*") if p.suffix in (".o", ".obj")]

    platform = objects("platform")
    modules = list((build / "modules").glob("*.o"))
    inputs = [obj for m in modules for prefix in ("game_", "gen_") for obj in objects(prefix + m.stem)]
    if not platform or not modules or not inputs:
        raise SystemExit(f"stubcheck: {build}: missing platform, game or linked module objects")
    provided, used = globals_of(platform)
    game, _ = globals_of(inputs)
    exported, _ = globals_of(modules)
    return sorted(((used - provided) & game) - exported)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--build", action="append", type=Path, required=True,
                    help="a configured PC build (its gen/stubs.txt), or a stubs.txt itself; repeatable")
    ap.add_argument("--allow", default=str(ALLOW))
    args = ap.parse_args()
    allow_path = Path(args.allow)
    allow = load_allow(allow_path)

    seen: set[str] = set()
    new: list[str] = []
    checked: list[str] = []
    missing = []
    for b in args.build:
        path = b if b.is_file() else b / "gen" / "stubs.txt"
        if not path.is_file():
            print(f"note: skipped {b}: no gen/stubs.txt (not built since tools/pc_link.py writes it)")
            continue
        ver, engine, rows = read_stubs(path)
        if b.is_dir() and (b / "gen/platform.names").exists():
            missing.extend(f"{ver} {engine}: platform references {name} but no module exports it"
                           for name in missing_exports(b))
        for name, users, known in rows:
            seen.add(name)
            if name not in allow:
                where = f"; the symbol files name its address {known}" if known != "-" else ""
                new.append(f"{ver} {engine}: {name} (referenced by {users}{where})")
        checked.append(f"{ver} {engine} {len(rows)}")
    for line in new + missing:
        print(line)
    if not checked:
        print("stubcheck: skipped: no build has gen/stubs.txt")
        return 0
    stale = sorted(n for n in allow if n not in seen)
    if stale:
        print(f"note: {len(stale)} reviewed stub(s) no build checked here has: " + ", ".join(stale[:8])
              + (" ..." if len(stale) > 8 else ""))
    resolved_allow = allow_path.resolve()
    allow_name = resolved_allow.relative_to(ROOT) if resolved_allow.is_relative_to(ROOT) else args.allow
    exports = f"{len(missing)} missing module export(s); " if missing else ""
    print(f"stubcheck: {exports}{len(new)} stub(s) not reviewed in {allow_name}; checked "
          + "; ".join(checked))
    return 1 if new or missing else 0


if __name__ == "__main__":
    sys.exit(main())
