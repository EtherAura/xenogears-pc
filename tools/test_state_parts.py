#!/usr/bin/env python3
"""The platform's parts of a save state under ASan and UBSan, their numbers a hostile state's (docs/CANONICAL_STATES.md
20): every xxxStateIo test over port/src/system/test/statehostile.h. CPU only, no disc, no game engine.

    python tools/test_state_parts.py --ver us|jp [--part NAME]... [--keep]

The tests are the port/tests.d/*hostiletest.cmake ones (the unit tests run them too, without the checkers): each is
built from the sources its xg_port_test names, by the host C compiler, -fsanitize=address,undefined
-fno-sanitize-recover=all (but alignment: the game's own pointers are not aligned), into a temporary directory under
TMPDIR, and must pass. Then it is built once more with -DXG_STATE_UNHELD, where nothing holds the numbers a state brings
back (system/savestate.h): that must fail, or the test proves nothing. "# unheld: passes" in the cmake file says that a
part has no number to hold (its test then only runs).

--part: this test only (its name, or a piece of it). --keep: leave the binaries in work/stateparts. Exit 0 when
everything held.
"""

from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import test_pngfast_fuzz as pngfast  # its sanitizer environment, compiler lookup and SDL flag filter

ROOT = pngfast.ROOT
PORT = ROOT / "port"
TIMEOUT = 600
UNHELD_TIMEOUT = 60  # numbers nothing holds may well make a part run for ever: that is noticed too
COMPILE_TIMEOUT = 300
SANITIZE = ["-fsanitize=address,undefined", "-fno-sanitize=alignment", "-fno-sanitize-recover=all", "-fno-omit-frame-pointer"]
WORDS = {"GC", "CXX", "VERSION", "PORT", "LIBS", "INCLUDES", "DEFINES", "OPTIONS", "LINK_OPTIONS"}


class Part:
    """A test as its xg_port_test names it."""

    def __init__(self, file: Path):
        text = file.read_text(encoding="utf-8")
        self.unheld_passes = re.search(r"^# unheld: passes\b", text, re.M) is not None
        call = re.search(r"^xg_port_test\(([^)]*)\)", text, re.M)
        if not call:
            raise SystemExit(f"FAIL  {file.name}: no xg_port_test")
        name, *words = call.group(1).split()
        self.name = name
        lists: dict[str, list[str]] = {"": []}
        key = ""
        for word in words:
            if word in WORDS:
                key = word
                lists[key] = []
            else:
                lists[key].append(word)
        if any(k in lists for k in ("CXX", "VERSION")) or "$" in call.group(1):
            raise SystemExit(f"FAIL  {file.name}: more than this tool builds")
        self.sources = [PORT / s for s in lists[""] + lists.get("PORT", [])]
        self.gc = "GC" in lists
        self.defines = [f"-D{d}" for d in lists.get("DEFINES", [])]
        self.libs = lists.get("LIBS", [])


def parts() -> list[Part]:
    return [Part(f) for f in sorted((PORT / "tests.d").glob("*hostiletest.cmake"))]


def build(cc: str, part: Part, out: Path, ver: str, held: bool) -> str | None:
    """None when it is built, else what the compiler said."""
    cflags, sdl = pngfast.sdl_flags()
    libs = [*(sdl if "SDL3::SDL3" in part.libs else []), "-lm"]
    gc = ["-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections"] if part.gc else []
    cmd = [cc, "-std=gnu11", "-O1", "-g", *SANITIZE, "-Wall", "-Wextra", "-Wno-unused-parameter", "-fno-strict-aliasing", *gc,
           "-DPLATFORM_PC", f"-DVERSION_{ver.upper()}", *part.defines, *([] if held else ["-DXG_STATE_UNHELD"]),
           "-I", str(PORT / "src"), "-I", str(ROOT / "include"), *cflags, *map(str, part.sources), "-o", str(out), *libs]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=COMPILE_TIMEOUT)
    except subprocess.TimeoutExpired:
        return "compiler timed out"
    return None if r.returncode == 0 and out.exists() else f"compiler failed (exit {r.returncode}):\n{r.stderr[-4000:]}"


def run(binary: Path, timeout: int) -> tuple[str | None, str]:
    """(None when it passed, else why; its output)."""
    env = {**pngfast.sanitizer_env(), "XG_HEADLESS": "1", "XG_STATE_KEY": "none", "XG_DATA_DIR": str(binary.parent)}
    env["ASAN_OPTIONS"] = env["ASAN_OPTIONS"].replace("allocator_may_return_null=0", "allocator_may_return_null=1")
    try:
        r = subprocess.run([str(binary)], capture_output=True, text=True, errors="replace", timeout=timeout, env=env,
                           stdin=subprocess.DEVNULL, cwd=binary.parent)
    except subprocess.TimeoutExpired as e:
        both = [t.decode(errors="replace") if isinstance(t, bytes) else (t or "") for t in (e.stdout, e.stderr)]
        return f"timeout after {timeout} s", "\n".join(both)
    # (the test's own last word, on stdout, at the end)
    said = "\n".join(line for line in r.stderr.splitlines() if "outside what this build keeps" not in line) + "\n" + r.stdout
    if any(mark in r.stderr for mark in pngfast.SANITIZER_MARKS):
        return f"sanitizer report (exit {r.returncode})", said
    return (None if r.returncode == 0 else f"exit {r.returncode}" if r.returncode > 0 else f"signal {-r.returncode}"), said


def check(cc: str, part: Part, folder: Path, ver: str) -> tuple[bool, str]:
    lines = []
    ok = True
    for held in (True, False):
        out = folder / f"{part.name}-{'held' if held else 'unheld'}" / part.name
        out.parent.mkdir(parents=True, exist_ok=True)
        why = build(cc, part, out, ver, held)
        if why:
            return False, f"FAIL  {part.name}: {why}"
        why, said = run(out, TIMEOUT if held else UNHELD_TIMEOUT)
        if held:
            ok = why is None
            last = [line for line in said.splitlines() if line.strip()][-1:]
            lines.append(f"ok    {part.name}: {last[0] if last else ''}" if ok
                         else f"FAIL  {part.name}: {why}\n{pngfast.tail(said, 40)}")
        elif part.unheld_passes == (why is None):
            lines.append("      unheld: " + ("nothing to hold" if why is None else f"noticed ({why})"))
        else:
            ok = False
            lines.append(f"FAIL  {part.name}: with its numbers unheld it " + (
                "passes: the test proves nothing" if why is None else f"fails ({why}), though its file says it would pass"))
    return ok, "\n".join(lines)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ver", required=True, choices=["us", "jp"])
    ap.add_argument("--part", action="append", default=[], help="this test only (its name or a piece of it)")
    ap.add_argument("--keep", action="store_true", help="leave the binaries in work/stateparts")
    args = ap.parse_args()
    cc = pngfast.compiler()
    if cc is None:
        print("FAIL  no C compiler (CC, cc, gcc, clang)")
        return 2
    chosen = [p for p in parts() if not args.part or any(a in p.name for a in args.part)]
    if not chosen:
        print("FAIL  no such test")
        return 2
    with tempfile.TemporaryDirectory(prefix="stateparts-") as tmp:
        folder = ROOT / "work/stateparts" if args.keep else Path(tmp)
        with ThreadPoolExecutor(min(4, os.cpu_count() or 1)) as pool:
            results = list(pool.map(lambda p: check(cc, p, folder, args.ver), chosen))
    for _, said in results:
        print(said)
    failed = sum(not ok for ok, _ in results)
    print(f"state parts ({args.ver}): " + (f"FAIL, {failed} of {len(results)}" if failed else f"PASS, {len(results)} tests"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
