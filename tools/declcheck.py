#!/usr/bin/env python3
"""Find symbols declared with different types in different files (PC port).

    python tools/declcheck.py              # US
    python tools/declcheck.py --ver jp
    python tools/declcheck.py --verbose    # GCC's full notes for each mismatch
    python tools/declcheck.py --game       # src/ with port/src/game (the Original engine's game C)
    python tools/declcheck.py --engine enhanced --game   # engine/src with port/src/game (the Enhanced's)

A C compiler checks one file at a time, so `extern s32 pMusic;` in one file and
`extern void* pMusic;` in another both compile; on a 64-bit host one of them
truncates. GCC's link-time optimizer merges every file's declarations and warns
when a symbol's types disagree (-Wlto-type-mismatch), even if the symbol is only
declared. This compiles the game C (as tools/hostcheck.py does: x86-64,
PLATFORM_PC, no PsyQ SDK copies) with -flto, then partially links groups of
modules that can see each other's symbols (main with each overlay, plus the
overlays that call into one another) and reports each mismatch once.

Only symbols some file actually uses are checked; an unused declaration costs
nothing on the PC either.

--engine enhanced checks the Enhanced engine's game C instead (engine/src with
engine/include); --game adds the port's own game C, port/src/game/<module>/*.c,
to each module it is linked into, compiled with the chosen engine's include
path (port/cmake/game-modules.cmake). Without either option the check is the
one it always was: src/ alone.

A library function the game C declares with the PS1's types differs from the
compiler's own declaration of it (GCC's "<built-in>"): that is a mismatch too.

A mismatch kept on purpose (a byte view of a larger object, a block the port
defines under another type) or not fixed yet is reviewed in
tools/declcheck_allow.txt, one per line:

    <symbol> | <file>[, <file>...] | <reason>

It is accepted while every declaration the mismatch names is in one of those
files; a declaration in another file makes it a finding again. Reviewed ones
are listed and do not fail the check; a reviewed symbol no check reports is
noted as stale.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EXCLUDE = ("src/main/psyq/", "src/video_player/psyq/")
CFLAGS = ["-flto", "-c", "-O1", "-std=gnu89", "-nostdinc", "-fno-builtin", "-fpermissive", "-w", "-D_LANGUAGE_C",
          "-DPLATFORM_PC"]
# The game C of each engine: its source tree and include path (port/CMakeLists.txt XG_GAME_ROOT).
ENGINES = {"original": ("src", "include"), "enhanced": ("engine/src", "engine/include")}
GAME = "port/src/game"  # the port's own game C, linked into either engine's modules
ALLOW = ROOT / "tools" / "declcheck_allow.txt"
# Overlays that reference each other's symbols (by call or data), besides main.
PARTNERS = {
    "field": ["field_mecha", "video_player", "field_debug"],
    "field_mecha": ["field"],
    "movie": ["video_player"],
    "worldmap": ["field_mecha"],
    "menu_gear_shop": ["field_mecha"],
    "battle": ["battle_event", "battle_loader", "battle_result", "battle_debug", "battle_debug_selector",
               "battle_fx_circle_warp", "battle_fx_model_shatter", "battle_fx_screen_ripple",
               "battle_fx_sprite_band", "battle_fx_sprite_wobble", "battle_fx_tiled_sprite", "field_mecha"],
}
# GCC names the compiler's own declaration of a library function (__builtin_memset, which a call of
# __builtin_memset or an implicit memset brings in) "<built-in>", with no line.
WARN = re.compile(r"^(?:(?P<file>[^:\s]+):(?P<line>\d+):\d+|(?P<builtin><built-in>)): warning: type of "
                  r"‘(?:__builtin_)?(?P<sym>[^’]+)’ does not match original declaration")
NOTE_PREV = re.compile(r"^(?P<file>[^:\s]+):(?P<line>\d+):\d+: note: ‘(?:__builtin_)?(?P<sym>[^’]+)’ was previously "
                       r"declared here")
NOTE_WHY = re.compile(r"^(?P<file>[^:\s]+):(?P<line>\d+):\d+: note: (?P<why>(?:return value type|type) mismatch.*|"
                      r".*parameter.*mismatch.*|array types have different bounds)")
BUILTIN = "<built-in>"


def module_of(path: str) -> str:
    """The module a file is linked into: <tree>/<module>/... for src/, engine/src and port/src/game."""
    parts = Path(path).parts
    for tree in (GAME, *(t for t, _ in ENGINES.values())):
        depth = len(Path(tree).parts)
        if Path(*parts[:depth]) == Path(tree):
            return parts[depth]
    return parts[1]


def load_allow(path: Path) -> dict[str, tuple[set[str], str]]:
    allow: dict[str, tuple[set[str], str]] = {}
    if not path.is_file():
        return allow
    for n, line in enumerate(path.read_text().splitlines(), 1):
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        parts = [p.strip() for p in line.split("|")]
        if len(parts) != 3 or not all(parts):
            raise SystemExit(f"declcheck: {path.name}:{n}: not '<symbol> | <file>[, <file>...] | <reason>'")
        if parts[0] in allow:
            raise SystemExit(f"declcheck: {path.name}:{n}: {parts[0]} is listed twice")
        allow[parts[0]] = ({f.strip() for f in parts[1].split(",")}, parts[2])
    return allow


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ver", default="us", choices=["us", "jp"])
    ap.add_argument("--verbose", action="store_true")
    ap.add_argument("--engine", default="original", choices=list(ENGINES),
                    help="the game C checked: src/ (original, the default) or engine/src (enhanced), each "
                         "with its own include path")
    ap.add_argument("--game", action="store_true",
                    help="also port/src/game/<module>/*.c, linked into its module, with that include path")
    ap.add_argument("--allow", type=Path, default=ALLOW)
    ap.add_argument("--gcc", default=os.environ.get("GCC", "gcc"))
    args = ap.parse_args(argv)

    tree, include = ENGINES[args.engine]
    files = sorted(str(p.relative_to(ROOT)) for p in (ROOT / tree).rglob("*.c")
                   if not str(p.relative_to(ROOT)).startswith(EXCLUDE))
    if args.game:
        files += sorted(str(p.relative_to(ROOT)) for p in (ROOT / GAME).glob("*/*.c"))
    if not files:
        searched = str(ROOT / tree)
        if args.game:
            searched += f" and {ROOT / GAME}"
        print(f"declcheck: no C files selected in {searched}", file=sys.stderr)
        return 2
    modules: dict[str, list[str]] = {}
    for f in files:
        modules.setdefault(module_of(f), []).append(f)

    with tempfile.TemporaryDirectory(prefix="declcheck-") as tmp:
        tmp = Path(tmp)
        obj = {f: tmp / (f.replace("/", "_") + ".o") for f in files}

        def compile_one(f: str) -> str | None:
            p = subprocess.run([args.gcc, *CFLAGS, f"-I{include}", f"-DVERSION_{args.ver.upper()}", f, "-o",
                                str(obj[f])],
                               cwd=ROOT, capture_output=True, text=True)
            return None if p.returncode == 0 else f"{f}: {p.stderr.strip()}"

        with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
            failed = [e for e in pool.map(compile_one, files) if e]
        if failed:
            print("\n".join(failed))
            return 2

        # Overlays sharing a load address never coexist, so each group holds at most one of them:
        # the battle sub-overlays are linked with battle one at a time.
        groups = [["main"]] + [["main", m] for m in modules if m != "main"]
        groups += [["main", m, *PARTNERS[m]] for m in PARTNERS if m != "battle"]
        groups += [["main", "battle", p] for p in PARTNERS["battle"]]

        def link(group: list[str]) -> subprocess.CompletedProcess[str] | None:
            objs = [str(obj[f]) for m in group if m in modules for f in modules[m]]
            if not objs:
                return None
            return subprocess.run([args.gcc, "-flto", "-r", "-nostdlib", "-Wl,--allow-multiple-definition",
                                   "-Wlto-type-mismatch", "-o", str(tmp / ("_".join(group) + ".o")), *objs],
                                  cwd=ROOT, capture_output=True, text=True)

        with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
            results = list(pool.map(link, groups))
        failed_links = [(group, result.stderr) for group, result in zip(groups, results)
                        if result is not None and result.returncode != 0]
        if failed_links:
            for group, stderr in failed_links:
                print(f"declcheck: partial link failed for {' + '.join(group)}:\n{stderr.rstrip()}",
                      file=sys.stderr)
            return 2
        outputs = [result.stderr for result in results if result is not None]

    found: dict[str, dict] = {}

    def entry(sym: str) -> dict:
        return found.setdefault(sym, {"decls": set(), "why": set(), "text": []})

    for out in outputs:
        cur = None
        # The notes on why two declarations differ come at the earlier one's place, before the note
        # that names its symbol: kept by place until then.
        why: dict[str, set[str]] = {}
        for line in out.splitlines():
            m = WARN.match(line)
            if m:
                cur = entry(m["sym"])
                cur["decls"].add(BUILTIN if m["builtin"] else f"{m['file']}:{m['line']}")
                cur["text"].append(line)
                why = {}
                continue
            if cur is None:
                continue
            # (The earlier declaration's name can differ from the warning's: a definition under an asm
            # label, `T battleBssUnion __asm__("battleBssBlock")`, is the warning's C name.)
            m = NOTE_PREV.match(line)
            if m:
                loc = f"{m['file']}:{m['line']}"
                cur["decls"].add(loc)
                cur["why"] |= why.pop(loc, set())
                cur["text"].append(line)
                continue
            m = NOTE_WHY.match(line)
            if m:
                why.setdefault(f"{m['file']}:{m['line']}", set()).add(m["why"])
            if line.startswith(("src/", "include/", "engine/", "port/")):
                cur["text"].append(line)

    allow = load_allow(args.allow)
    reviewed = {sym for sym, d in found.items()
                if sym in allow and {loc.rsplit(":", 1)[0] for loc in d["decls"] if loc != BUILTIN} <= allow[sym][0]}
    what = "" if args.engine == "original" and not args.game else f" ({tree}{' and ' + GAME if args.game else ''})"
    print(f"declcheck {args.ver.upper()}{what}: {len(files)} files, {len(found) - len(reviewed)} symbols with "
          f"mismatched declarations" + (f", {len(reviewed)} reviewed (tools/{args.allow.name})" if reviewed else ""))
    for sym in sorted(found, key=lambda s: (s in reviewed, s)):
        d = found[sym]
        if sym in reviewed:
            print(f"{sym}  reviewed: {allow[sym][1]}")
            continue
        why = "; ".join(sorted(d["why"])) or "type mismatch"
        print(f"{sym}  ({why})")
        for loc in sorted(d["decls"]):
            if loc == BUILTIN:
                print(f"    {loc:40} the compiler's own declaration (the C library's type)")
                continue
            path, line = loc.rsplit(":", 1)
            try:
                text = (ROOT / path).read_text(errors="replace").splitlines()[int(line) - 1].strip()
            except (OSError, IndexError):
                text = ""
            print(f"    {loc:40} {text}")
        if args.verbose:
            for t in d["text"]:
                print(f"      | {t}")
    # A reviewed symbol is stale when this run checked its files (those of the other engine aside) and
    # did not report it.
    other_tree, other_include = next(v for k, v in ENGINES.items() if k != args.engine)
    checked = set(files)
    covered = lambda f: f in checked or f.startswith(include + "/")
    foreign = lambda f: f.startswith((other_tree + "/", other_include + "/"))
    for sym in sorted(allow):
        listed = allow[sym][0]
        if sym not in found and any(map(covered, listed)) and all(covered(f) or foreign(f) for f in listed):
            print(f"stale: {sym} (tools/{args.allow.name}): no longer reported")
    return 1 if len(found) > len(reviewed) else 0


if __name__ == "__main__":
    sys.exit(main())
