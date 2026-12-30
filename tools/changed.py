#!/usr/bin/env python3
"""Which gates, port tests and tool tests a change can affect.

    python tools/changed.py [BASE]                 # what tools/gates.sh --changed BASE runs, and why
    python tools/changed.py --gates [BASE]         # the gates' names alone, for tools/gates.sh

The change is every file that differs from the commit HEAD and BASE (main by default) have in common: committed,
staged, unstaged and new files alike. On main itself that is what is not committed yet.

What follows from a file:

  - a source, a header, a build file: RULES below, by its path;
  - a tool: the gates and tests that run it, import it (through any number of modules) or name it;
  - a file no rule knows: everything.

Left to the nightly run, which leaves nothing out: NIGHTLY, the longest gates, unless the change is in their own
subject, and the tool tests that play the game, unless the change is in the test or a tool it uses. They are listed,
never passed over in silence: name one to run it (tools/gates.sh --only, tools/tool_tests.py -k).
"""

from __future__ import annotations

import argparse
import ast
import os
import re
import subprocess
import sys
import tomllib
from functools import cache
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOLS = ROOT / "tools"

# The gates on the game's C (src/ and include/), and those on the executables it goes into.
MATCHING = "ninja check_bss busywait uninit scratchpad hostcheck declcheck heapsizes argorder cuttables xmodcheck"
FORK = "fork-drift fork-verify"
PROGRAMS = "port-tests port-jp both-engines statevars payload tailcheck stubcheck"
STATES = "state-sweep state-compat state-schema-tests state-compat-tests statecanon-tests state-runner"
WINDOWS_BUILD = r"port/(CMakeLists\.txt|cmake/|src/.*\.cmake)|tools/(build_windows\.sh|windows_syntax\.py|pc_sources\.py)"
WINDOWS_SOURCE = r"port/src/(?!.*/test/).*\.(c|cpp)$"
WINDOWS_HEADER = r"((engine/)?include|port/(src|third_party))/(?!.*/test/).*\.(h|hh|hpp|hxx|inc|inl)$"
# (path from the repository's root, the gates): every rule that matches counts. A file with none is "everything".
RULES = [
    (r"(src|include)/", f"{MATCHING} {FORK} darwin-plans envcheck l10n {PROGRAMS}"),
    (r"(engine/)?(src|include)/(battle\w*/|main/(battle|sprite|pad|game_state)|pc_(pad|gear_cost|pwbattle)\.)|"
     r"config/jp/(symbols/)?battle|port/src/extras/(battle[._]|shell\.)|"
     r"port/src/(game/battle/|system/(pad|sweeplog|battlespeed|settings|quit_at)\.|cd/drive\.)", "jp-fights"),
    (r"include/|port/src/game/", "hostcheck-game hostcheck-enhanced declcheck-game declcheck-enhanced enhanced-jp"),
    (r"config/", f"ninja check_bss cuttables xmodcheck modsig {PROGRAMS}"),
    (r"asm/", f"ninja check_bss cuttables xmodcheck {PROGRAMS}"),
    (r"engine/", f"hostcheck-enhanced declcheck-enhanced scratchpad envcheck {FORK} enhanced-jp both-engines "
                 "tailcheck stubcheck"),
    (r"port/src/(?!.*/test/|ui/lang/|update/)", f"envcheck l10n scratchpad busywait {PROGRAMS}"),
    (r"port/src/ui/lang/", "l10n port-tests"),
    (r"port/src/.*/test/", "envcheck port-tests"),
    (WINDOWS_BUILD, "windows-syntax"),
    (WINDOWS_SOURCE, "windows-syntax"),
    (WINDOWS_HEADER, "windows-syntax"),
    (r"port/src/game/(field|battle)/|port/src/system/test/macos_modules/", "darwin-plans darwin-link"),
    (r"port/src/system/(memory\.c|savestate\.h|portmodules\.h)$|tools/darwin/sdk/", "darwin-link"),
    (r"port/src/update/", "envcheck l10n port-tests updater statevars-updater payload-updater"),
    (r"port/src/ui/updates\.cpp", "updater statevars-updater payload-updater"),
    (r"port/src/(system/(state|savestate)|game/main/state)", STATES),
    (r"port/src/(system|ui)/(gametext|secondtext|options)|include/pc_gametext", "state-sweep"),
    (r"port/(src/.*\.cmake|CMakeLists\.txt|cmake/)",
     f"port-runner engine-part-tests both-engines-config-jp enhanced-jp updater deb-package {PROGRAMS}"),
    (r"port/(tests\.d/|tests\.txt)", "port-runner port-tests"),
    (r"port/third_party/", PROGRAMS),
    (r"port/link-tables/", "link-tables"),
    (r"port/android/|port/src/.*android", "android-start-tests android-compile"),
    (r"port/", ""),  # (icons, desktop files and the like: what names them, below)
    (r"tools/", ""),
    (r"[^/]*\.md$|(LICENSE|COPYING|NOTICE)[^/]*$|docs/|\.beads/|\.github/|\.claude/|\.git(ignore|attributes)$", ""),
    (r"(pyproject|ruff)\.toml$|\.shellcheckrc$|\.editorconfig$|\.clang-format$", ""),
]
ALWAYS = "publish-classes tool-manifest"  # a few seconds each, and any file can break them
# Gates that take long, and what a change must be in for one to run all the same.
FOUR_PART = r"port/CMakeLists\.txt|tools/engine_part\.py"  # these checks share the build of all four parts
NIGHTLY = {
    "attack-viewer": r"tools/check_attack_viewer\.py",
    "payload-four-part": FOUR_PART,
    "four-part-start": FOUR_PART,
    "state-compat-four-part": FOUR_PART,
    "state-compat": r"port/src/(system/(state|savestate)|game/main/state)|tools/state_co(mpat|rpus)\.py",
    "state-untyped": r"tools/state_untyped",
}


def changed_files(base: str = "main") -> list[str]:
    def git(*args: str) -> list[str]:
        p = subprocess.run(["git", "-C", str(ROOT), *args], capture_output=True, text=True)
        if p.returncode != 0:
            raise SystemExit(f"changed: git {' '.join(args)}: {p.stderr.strip()}")
        return [x for x in p.stdout.split("\0" if "-z" in args else "\n") if x]

    fork = git("merge-base", "HEAD", base)[0]
    return sorted({*git("diff", "--name-only", "--no-renames", "-z", fork), *git("ls-files", "-o", "--exclude-standard", "-z")})


@cache
def text(path: Path) -> str:
    try:
        return path.read_text(errors="replace")
    except OSError:
        return ""


@cache
def nodes(path: Path) -> tuple[ast.AST, ...]:
    """A Python tool's syntax, every node; nothing for another file."""
    if path.suffix != ".py":
        return ()
    try:
        return tuple(ast.walk(ast.parse(text(path))))
    except SyntaxError:
        return ()


@cache
def words(path: Path) -> str:
    """What a tool says itself, without its comments and its documentation, where a file is only talked about. This tool
    and its test name files only as examples."""
    if path.stem in ("changed", "test_changed"):
        return ""
    if path.suffix != ".py":
        return "\n".join(line for line in text(path).split("\n") if not line.lstrip().startswith("#"))
    talk = {id(n.value) for n in nodes(path) if isinstance(n, ast.Expr) and isinstance(n.value, ast.Constant)}
    return "\n".join(n.value for n in nodes(path) if isinstance(n, ast.Constant) and isinstance(n.value, str) and id(n) not in talk)


@cache
def imports(path: Path) -> frozenset[Path]:
    """The tools a Python tool imports itself."""
    names = set()
    for node in nodes(path):
        if isinstance(node, ast.Import):
            names |= {a.name for a in node.names}
        elif isinstance(node, ast.ImportFrom) and node.module and not node.level:
            names |= {node.module, *(f"{node.module}.{a.name}" for a in node.names)}
    found = {TOOLS / (n.replace(".", "/") + ".py") for n in names}
    return frozenset(p for p in found if p.is_file())


@cache
def closure(path: Path) -> frozenset[Path]:
    """The tool and every tool it imports, through any number of them."""
    seen, todo = set(), [path]
    while todo:
        p = todo.pop()
        if p not in seen:
            seen.add(p)
            todo += imports(p)
    return frozenset(seen)


def depends(tool: Path, files: list[str]) -> str | None:
    """The first of the files a tool depends on: itself, a tool it imports, or a file it or one of those names. A tool
    is named by its file name, anything else by its path from the root (every tool that reads C would "name" main.c)."""
    parts = closure(tool)
    for f in files:
        if ROOT / f in parts:
            return f
        name = Path(f).name if f.startswith("tools/") or f.count("/") == 0 else f
        if any(name in words(p) and re.search(rf"(?<![\w-]){re.escape(name)}(?![\w-])", words(p)) for p in parts):
            return f
    return None


def gate_scripts(script: str | None = None) -> dict[str, set[Path]]:
    """Each gate of tools/gates.sh and the tools its lines run, by its name without the version (gates.sh takes that for
    both versions)."""
    lines = (script if script is not None else text(TOOLS / "gates.sh")).replace("\\\n", " ").split("\n")
    out: dict[str, set[Path]] = {}
    for line in lines:
        if m := re.match(r'\s*(?:private_)?gate "?([a-z][\w-]*?)(?:-\$ver|-us|-jp)?"? (.*)', line):
            out.setdefault(m[1], set()).update(ROOT / t for t in re.findall(r"tools/[\w/]+\.(?:py|sh)", m[2]))
    return out


def manifest() -> list[dict]:
    return tomllib.loads(text(TOOLS / "tool_tests.toml")).get("test", [])


def tool_tests(files: list[str]) -> dict[str, str]:
    """The names of the manifest's entries tools/tool_tests.py runs that depend on the files, each with the one."""
    return {e.get("name", Path(e["file"]).stem): why for e in manifest() if e.get("run") == "tool-tests"
            and (why := depends(TOOLS / e["file"], files))}


def gates(files: list[str]) -> tuple[dict[str, str] | None, dict[str, str]]:
    """(the gates to run, those left to the nightly run), each with the file it is for; None: every gate."""
    if not files:
        return {}, {}
    chosen = dict.fromkeys(ALWAYS.split(), files[0])
    for f in files:
        hits = [names for pattern, names in RULES if re.match(pattern, f)]
        if not hits or f == "tools/gates.sh":
            return None, {f: "no rule in tools/changed.py" if not hits else "the gates themselves"}
        for name in " ".join(hits).split():
            chosen.setdefault(name, f)
    tools = [f for f in files if f.startswith(("tools/", "port/", "docs/", ".github/")) or "/" not in f]
    for name, scripts in gate_scripts().items():
        for script in scripts:
            if name not in ("port-tests", "tool-tests", *ALWAYS.split()) and (why := depends(script, tools)):
                chosen.setdefault(name, why)
    # a test that a gate or a port test runs under another file's name (the manifest says which)
    for e in manifest():
        kind, _, name = e.get("run", "").partition(":")
        if kind in ("gate", "port-tests") and (why := depends(TOOLS / e["file"], tools)):
            chosen.setdefault("port-tests" if kind == "port-tests" else re.sub(r"-(us|jp)$", "", name), why)
    if found := tool_tests(files):
        chosen["tool-tests"] = next(iter(found.values()))
    left = {}
    for name, own in NIGHTLY.items():
        if name in chosen and not any(re.match(own, f) for f in files):
            left[name] = chosen.pop(name)
        elif name not in chosen:
            left[name] = ""
    return chosen, left


# ---- the port's unit tests ---------------------------------------------------------------------------------

# What the game itself (the original engine's build, which plays the port tests' scripted runs) is made of. A test's
# own program is known better: by what ninja recorded when it compiled it.
GAME = re.compile(r"(src|include|config|asm)/|port/(?!android/|tests|link-tables/)(?!.*/test/)")
EVERY_TEST = re.compile(r"port/(CMakeLists\.txt|cmake/|src/.*\.cmake)|tools/(port_tests|build_lock)\.py")
# A run of many minutes, and what it is about: for any other change it is the nightly run's.
LONG_TESTS = {"battle-speed": re.compile(r"src/battle/|include/battle/|port/src/(game/battle|spu|cd)/|tools/test_battle_speed|"
                                         r"port/src/system/(battle|field)?(speed|pacing|clock|hw|sched|vsync)")}


def compiled_from(build: Path, target: str, recorded: dict[str, set[str]]) -> set[str] | None:
    """The repository's files a built program is made of: ninja's inputs and, for each object, the files its compiler
    read (`recorded`: ninja_deps). None: ninja does not know the program, or never compiled an object of it."""
    p = subprocess.run(["ninja", "-C", str(build), "-t", "inputs", target], capture_output=True, text=True)
    if p.returncode != 0:
        return None
    out = set()
    for line in p.stdout.splitlines():
        if line.startswith("ninja:"):
            continue
        if line.endswith((".o", ".obj")) and line not in recorded:
            return None
        out |= recorded.get(line, set()) | {here(build, line)}
    return out - {""}


def here(build: Path, name: str) -> str:
    """A file as ninja names it, from the repository's root; "" for one outside it."""
    path = Path(os.path.normpath(build / name))
    return path.relative_to(ROOT).as_posix() if path.is_relative_to(ROOT) else ""


def ninja_deps(build: Path) -> dict[str, set[str]]:
    p = subprocess.run(["ninja", "-C", str(build), "-t", "deps"], capture_output=True, text=True)
    out: dict[str, set[str]] = {}
    current: set[str] = set()
    for line in p.stdout.splitlines():
        if line and not line.startswith(" "):
            current = out.setdefault(line.split(": #deps")[0], set())
        elif line:
            current.add(here(build, line.strip()))
    return out


def port_tests(build: Path, runs: dict[str, tuple[str, list[str]]], files: list[str]) -> set[str]:
    """The port tests the files can affect. runs: each test's program (a CMake target; "" for a script alone) and the
    scripts it is run by."""
    if any(EVERY_TEST.match(f) for f in files):
        return set(runs)
    recorded = ninja_deps(build)
    made: dict[str, set[str] | None] = {}
    chosen = set()
    for name, (target, scripts) in runs.items():
        if any(depends(ROOT / x, files) for x in scripts):
            chosen.add(name)
        elif target.startswith("xenogears"):
            about = LONG_TESTS.get(name, GAME)
            if any(about.match(f) for f in files):
                chosen.add(name)
        elif target:
            if target not in made:
                made[target] = compiled_from(build, target, recorded)
            if made[target] is None or made[target] & set(files):
                chosen.add(name)
    return chosen


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("base", nargs="?", default="main", help="the branch or commit the change is measured from")
    ap.add_argument("--gates", action="store_true", help="print the gates' names alone, or 'all'")
    a = ap.parse_args()
    files = changed_files(a.base)
    chosen, left = gates(files)
    if a.gates:
        print("all" if chosen is None else " ".join(chosen))
        return 0
    print(f"changed: {len(files)} files since {a.base}")
    if chosen is None:
        print("\n".join(f"  every gate: {f}: {why}" for f, why in left.items()))
        return 0
    for name, why in sorted(chosen.items()):
        print(f"  {name:26} {why}")
    if "tool-tests" in chosen:
        print("  of the tool tests:")
        for name, why in sorted(tool_tests(files).items()):
            print(f"    {name:32} {why}")
    played = [e["name"] for e in manifest() if e.get("run") == "tool-tests" and "disc" in e.get("needs", []) and "name" in e]
    left.update(dict.fromkeys(sorted(set(played) - set(tool_tests(files))), ""))
    print("  left to the nightly run: " + ", ".join(left))
    return 0


if __name__ == "__main__":
    sys.exit(main())
