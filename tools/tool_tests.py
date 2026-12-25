#!/usr/bin/env python3
"""Run the tools' own tests that no gate and no port test runs, from tools/tool_tests.toml.

    python tools/tool_tests.py [--build DIR] [--build-jp DIR] [--build-enhanced DIR] [--schema-build DIR]
                               [--no-gpu] [-k SUBSTR] [--changed BASE] [--list]
    python tools/tool_tests.py --check      # the manifest is whole and says the truth (the gate tool-manifest)

The manifest (tools/tool_tests.toml, whose header explains its fields) lists every tools/test_*.py,
tools/test_*.sh and tools/check_*.py with what runs it: one of tools/gates.sh's gates, one of
tools/port_tests.py's jobs, this runner, or nothing (waived, with the reason). This runner runs the
entries whose `run` is "tool-tests" and whose needs are met here. Selected entries with unmet needs
are skipped. Once those needs are met, a missing public script fails and a missing private script is
skipped. A test that exits 0 saying "<name>: skipped: <why>"
(it found nothing to test) is skipped too. A failure of an entry marked `known` reads "known" and does
not fail the run.

--changed BASE runs only the entries whose test, a tool it imports or a file it names changed since that branch or
commit (tools/changed.py).

Adjacent entries in an explicit `parallel_group` can run together when their build folders are
independent. They share the `XG_YIELD_JOBS` budget and report in manifest order.

--check fails when a test or check file has no entry, when an entry names a file that is not there
(unless it is private: the development repository's alone), when an entry is malformed, when a gate or
job it names does not run that file, when the public CI's tool-test list and the entries marked ci
disagree, or when a file this runner runs is also run by a gate or a port test.

The builds default to tools/gates.sh's (build/pc/gates, -jp, -enhanced, build/pc/schema). An entry runs
holding the locks of the build folders it uses (tools/build_lock.py), its targets built first. GPU entries run
holding the Intel GPU lock (tools/gpu_lock.sh) where it exists. Logs and scratch go to
XG_TOOL_TESTS_OUT, else XG_GATES_OUT's tool_tests, else build/tool_tests; one run at a time per folder.

Prints one line per entry it would run, then a summary starting with 'tool-tests'. Exit status: the
number of failed entries (or problems, with --check); with -k, at least 1 when no entry ran.
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import time
import tomllib
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
from itertools import groupby
from pathlib import Path

import changed
from build_lock import HELD, folder_lock
from build_lock import held as held_locks
from xgrun import disc_image

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
MANIFEST = TOOLS / "tool_tests.toml"
OUT = Path(os.environ.get("XG_TOOL_TESTS_OUT") or
           (Path(os.environ["XG_GATES_OUT"]) / "tool_tests" if os.environ.get("XG_GATES_OUT") else
            ROOT / "build" / "tool_tests")).resolve()
GATES = TOOLS / "gates.sh"
PORT_TESTS = TOOLS / "port_tests.py"
# The public CI's workflow, under tools/: where this repository keeps it, and where the public tree has it.
CI = ["publish/repo-port/.github/workflows/ci.yml", "../.github/workflows/ci.yml"]
PATTERNS = ("test_*.py", "test_*.sh", "check_*.py")
NEEDS = {"build", "build-jp", "build-enhanced", "schema-build", "disc", "gpu", "cc", "clang", "sdl3", "git",
         "publisher", "art-tools"}
BUILD_NEEDS = {"build", "build-jp", "build-enhanced", "schema-build"}
FIELDS = {"file", "name", "run", "ci", "needs", "args", "targets", "in", "timeout", "known", "why", "private",
          "parallel_group"}
TIMEOUT = 600
DISC = disc_image("us", 1, ".bin", root=ROOT)
SKIPPED = re.compile(r"^[\w.-]+: skipped: ", re.M)


def load(path: Path | None = None) -> list[dict]:
    with (path or MANIFEST).open("rb") as f:
        entries = tomllib.load(f).get("test", [])
    for e in entries:
        e.setdefault("name", Path(e.get("file", "?")).stem)
    return entries


# ---- the check ------------------------------------------------------------------------------------------------

def ci_list(text: str) -> list[str] | None:
    """The names in the CI's tool-test loop (`for t in a b \\ c; do ... tools/test_$t.py`)."""
    m = re.search(
        r"for t in ((?:[\w ]|\\\n)+?); do[ \t]*\n"
        r"(?:[ \t]*(?!done\b).*\n){0,3}?"
        r"""[ \t]*python3?[ \t]+(['"]?)tools/test_\$t\.py\2(?=[ \t\n;&|<>]|$)""",
        text,
    )
    return m.group(1).replace("\\\n", " ").split() if m else None


def check(entries: list[dict], tools: Path | None = None) -> list[str]:
    """Everything wrong with the manifest; empty when it is whole and true."""
    tools = tools or TOOLS
    problems = []
    gates = (tools / GATES.name).read_text() if (tools / GATES.name).exists() else ""
    port_tests = (tools / PORT_TESTS.name).read_text() if (tools / PORT_TESTS.name).exists() else ""
    names, listed, marked = set(), set(), set()
    # The publisher's lists (development repository only): an entry is private exactly when its file is
    # listed private there, so the public trees' manifest check skips just what they leave out.
    private_list = tools / "publish" / "paths-private.txt"
    private_files = ({line.strip()[len("tools/"):] for line in private_list.read_text().splitlines()
                      if line.startswith("tools/")} if private_list.exists() else None)
    for e in entries:
        f, name, run = e.get("file", ""), e["name"], e.get("run", "")
        where = f"{name} ({f})"
        listed.add(f)
        if unknown := set(e) - FIELDS:
            problems.append(f"{where}: unknown field(s) {', '.join(sorted(unknown))}")
        if name in names:
            problems.append(f"{where}: a second entry of this name")
        names.add(name)
        if not f or not any(Path(f).match(p) for p in PATTERNS) or "/" in f:
            problems.append(f"{where}: file is not a tools/{'|'.join(PATTERNS)} name")
        elif not (tools / f).is_file() and not e.get("private"):
            problems.append(f"{where}: no tools/{f} (an entry of a file that is gone, or one to mark private)")
        if "ci" in e and not isinstance(e["ci"], bool):
            problems.append(f"{where}: ci is {e['ci']!r}, not true or false")
        elif e.get("ci") is True:
            if "/" not in f and Path(f).match("test_*.py"):
                marked.add(f)
            else:
                problems.append(f"{where}: the public CI loop only runs tools/test_<name>.py, "
                                "so the ci marker cannot apply")
        if private_files is not None and f and bool(e.get("private")) != (f in private_files):
            problems.append(f"{where}: private is {bool(e.get('private'))}, but tools/publish/paths-private.txt "
                            f"{'lists' if f in private_files else 'does not list'} it")
        if bad := set(e.get("needs", [])) - NEEDS:
            problems.append(f"{where}: unknown need(s) {', '.join(sorted(bad))}")
        kind, _, what = run.partition(":")
        if kind == "gate":
            if not re.search(rf'^\s*(?:private_)?gate "?{re.escape(what)}\b', gates, re.M):
                problems.append(f"{where}: tools/gates.sh has no gate {what}")
            elif f not in gates:
                problems.append(f"{where}: tools/gates.sh does not run {f}")
        elif kind == "port-tests":
            if f'"{what}"' not in port_tests:
                problems.append(f"{where}: tools/port_tests.py has no job {what}")
            elif Path(f).stem not in port_tests:
                problems.append(f"{where}: tools/port_tests.py does not run {f}")
        elif run == "tool-tests":
            for other, text in ((GATES.name, gates), (PORT_TESTS.name, port_tests)):
                if re.search(rf"\b{re.escape(f)}\b", text):
                    problems.append(f"{where}: tools/{other} runs it too: give it that run, not tool-tests")
        elif run == "waived":
            if not str(e.get("why", "")).strip():
                problems.append(f"{where}: waived without a why")
        else:
            problems.append(f"{where}: run is {run!r}, not gate:NAME, port-tests:JOB, tool-tests or waived")
        if "why" in e and run != "waived":
            problems.append(f"{where}: a why but not waived")
        if "known" in e and not str(e["known"]).strip():
            problems.append(f"{where}: known without a reason")
        if "parallel_group" in e:
            group = e["parallel_group"]
            if not isinstance(group, str) or not group.strip() or run != "tool-tests" or "gpu" in e.get("needs", []):
                problems.append(f"{where}: parallel_group needs a name and a CPU-only tool-tests entry")
    for pattern in PATTERNS:
        for p in sorted(tools.glob(pattern)):
            if p.name not in listed:
                problems.append(f"tools/{p.name}: in no entry of {MANIFEST.name} (say what runs it, or waive it with why)")
    ci_paths = CI[:1] if private_files is not None else CI
    ci = next((tools / p for p in ci_paths if (tools / p).is_file()), None)
    if ci is None and private_files is not None:
        problems.append(f"tools/{CI[0]}: missing template; cannot compare the public CI tool-test loop without it")
    if ci is not None:
        loop = ci_list(ci.read_text())
        if loop is None:
            problems.append(f"{display(ci.resolve())}: no tool-test loop found (for t in ...; tools/test_$t.py)")
        else:
            counts = Counter(loop)
            for token, count in counts.items():
                if count > 1:
                    problems.append(f"{display(ci.resolve())}: duplicate token {token!r} in the public CI tool-test loop")
            invoked = {f"test_{token}.py" for token in counts}
            for filename in sorted(invoked - marked):
                problems.append(f"{filename}: the public CI runs it, but its entry is not marked ci")
            for filename in sorted(marked - invoked):
                problems.append(f"{filename}: marked ci, but the public CI does not run it")
    return problems


# ---- the runner ---------------------------------------------------------------------------------------------

def configured(build: Path) -> bool:
    return (build / "CMakeCache.txt").is_file()


def which_cc() -> str | None:
    return next((c for c in ("cc", "gcc", "clang") if shutil.which(c)), None)


def missing_needs(e: dict, a: argparse.Namespace) -> list[str]:
    have = {
        "build": lambda: configured(a.build),
        "build-jp": lambda: configured(a.build_jp),
        "build-enhanced": lambda: configured(a.build_enhanced),
        "schema-build": lambda: configured(a.schema_build),
        "disc": DISC.is_file,
        "gpu": lambda: not a.no_gpu,
        "cc": lambda: which_cc() is not None,
        "clang": lambda: shutil.which("clang") is not None,
        "sdl3": lambda: shutil.which("pkg-config") is not None and subprocess.run(
            ["pkg-config", "--exists", "sdl3"]).returncode == 0,
        "git": lambda: (ROOT / ".git").exists() and shutil.which("git") is not None,
        "publisher": lambda: (TOOLS / "publish_decomp.py").is_file() and (TOOLS / "publish").is_dir(),
        "art-tools": lambda: (TOOLS / "ui_cel_pack.py").is_file() and (TOOLS / "field_texture_redraw.py").is_file(),
    }
    what = {"build": a.build, "build-jp": a.build_jp, "build-enhanced": a.build_enhanced, "schema-build": a.schema_build}
    out = []
    for n in e.get("needs", []):
        if not have[n]():
            out.append(f"no configured build in {display(what[n])}" if n in what else
                       {"disc": f"no {display(DISC)}", "gpu": "--no-gpu", "cc": "no C compiler",
                        "clang": "no clang", "sdl3": "no SDL3 (pkg-config sdl3)", "git": "not a git checkout",
                        "publisher": "no publisher (tools/publish_decomp.py: the development repository's)",
                        "art-tools": "no HD art pipeline tools (the development repository's)"}[n])
    return out


def display(p: Path) -> str:
    return str(p.relative_to(ROOT)) if p.is_relative_to(ROOT) else str(p)


def expand(text: str, a: argparse.Namespace, scratch: Path) -> str:
    return text.format(build=a.build, build_jp=a.build_jp, build_enhanced=a.build_enhanced,
                       schema_build=a.schema_build, scratch=scratch)


def build_folders(e: dict, a: argparse.Namespace, scratch: Path) -> list[Path]:
    """The build folders an entry builds or compiles in: its build needs', and its targets' folder."""
    folders = {getattr(a, n.replace("-", "_")) for n in e.get("needs", []) if n in BUILD_NEEDS}
    if e.get("targets"):
        folders.add(Path(expand(e.get("in", "{build}"), a, scratch)).resolve())
    return sorted(folders)


def run_entry(e: dict, a: argparse.Namespace, jobs: int | None = None) -> tuple[str, str]:
    """Run one entry holding the locks of the build folders it uses (tools/build_lock.py: the tests that
    build or compile there themselves are covered too; a lock they take of one of them is no wait)."""
    scratch = OUT / "scratch" / e["name"]
    folders = build_folders(e, a, scratch)
    with ExitStack() as held:
        for folder in folders:  # (always in the same order)
            held.enter_context(folder_lock(folder, "tool-tests"))
        env = dict(os.environ)
        env[HELD] = os.pathsep.join([*held_locks(), *map(str, folders)])
        if jobs is not None:
            env.update(XG_YIELD_JOBS=str(jobs), CMAKE_BUILD_PARALLEL_LEVEL=str(jobs), MAKEFLAGS=f"-j{jobs}")
        return run_held(e, a, scratch, env)


def run_held(e: dict, a: argparse.Namespace, scratch: Path, env: dict) -> tuple[str, str]:
    name, path = e["name"], TOOLS / e["file"]
    log = OUT / f"{name}.log"
    shutil.rmtree(scratch, ignore_errors=True)
    scratch.mkdir(parents=True)
    if e.get("targets"):
        folder = Path(expand(e.get("in", "{build}"), a, scratch))
        p = subprocess.run(["cmake", "--build", str(folder), "--target", *e["targets"]], env=env,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if p.returncode != 0:
            log.write_text(p.stdout)
            return "FAIL", f"building {' '.join(e['targets'])} in {display(folder)} failed (log {display(log)})"
    argv = [sys.executable, str(path)] if path.suffix == ".py" else ["bash", str(path)]
    argv += [expand(x, a, scratch) for x in e.get("args", [])]
    if "gpu" in e.get("needs", []) and (TOOLS / "gpu_lock.sh").is_file() and shutil.which("flock"):
        argv = [str(TOOLS / "gpu_lock.sh"), *argv]
    start = time.monotonic()
    try:
        with log.open("w") as f:
            code = subprocess.run(argv, cwd=ROOT, env=env, stdout=f, stderr=subprocess.STDOUT,
                                  timeout=e.get("timeout", TIMEOUT)).returncode
    except subprocess.TimeoutExpired:
        code = "timeout"
    secs = time.monotonic() - start
    text = log.read_text(errors="replace")
    lines = [x for x in text.splitlines() if x.strip()]
    last = lines[-1].strip() if lines else "(no output)"
    if code == 0:
        skipped = [m for m in SKIPPED.finditer(text)]
        if skipped:
            line = text[skipped[-1].start():].splitlines()[0]
            return "skip", line[:120]
        note = " (marked known: it passes now, drop the mark)" if e.get("known") else ""
        return "ok", f"{last[:100]} ({secs:.1f}s){note}"
    detail = f"exit {code}: {last[:90]} (log {display(log)})"
    if e.get("known"):
        return "known", f"{' '.join(str(e['known']).split())[:120]}: {detail}"
    return "FAIL", detail


def verdict(e: dict, a: argparse.Namespace, jobs: int | None = None) -> tuple[str, str]:
    missing = missing_needs(e, a)
    if missing:
        return "skip", "needs: " + "; ".join(missing)
    if not (TOOLS / e["file"]).is_file():
        if e.get("private"):
            return "skip", f"no tools/{e['file']} in this tree"
        return "FAIL", f"missing tools/{e['file']}"
    return run_entry(e, a, jobs)


def run_groups(entries: list[dict], a: argparse.Namespace):
    budget = os.environ.get("XG_YIELD_JOBS", "1")
    cap = int(budget) if re.fullmatch(r"[1-9][0-9]*", budget) else 1
    for group, members in groupby(entries, key=lambda e: e.get("parallel_group")):
        batch = list(members)
        workers = min(cap, len(batch))
        if group and workers > 1:
            folders = [p for e in batch for p in build_folders(e, a, OUT / "scratch" / e["name"])]
            if len(folders) == len(set(folders)):
                with ThreadPoolExecutor(max_workers=workers) as pool:
                    results = pool.map(lambda e: verdict(e, a, cap // workers), batch)
                    yield from zip(batch, results)
                continue
        for e in batch:
            yield e, verdict(e, a)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--check", action="store_true", help="check the manifest only")
    ap.add_argument("--build", type=Path, default=ROOT / "build/pc/gates")
    ap.add_argument("--build-jp", type=Path, default=ROOT / "build/pc/gates-jp")
    ap.add_argument("--build-enhanced", type=Path, default=ROOT / "build/pc/gates-enhanced")
    ap.add_argument("--schema-build", type=Path, default=ROOT / "build/pc/schema")
    ap.add_argument("--no-gpu", action="store_true", help="skip entries that need a Vulkan device")
    ap.add_argument("--changed", metavar="BASE", help="only entries that depend on a file changed since BASE (main, a commit)")
    ap.add_argument("-k", dest="pattern", help="only entries whose name contains this")
    ap.add_argument("--list", action="store_true", help="print each entry this runner runs and its command")
    a = ap.parse_args()
    for k in ("build", "build_jp", "build_enhanced", "schema_build"):
        p = getattr(a, k)
        setattr(a, k, (p if p.is_absolute() else ROOT / p).resolve())
    try:
        entries = load()
    except (OSError, tomllib.TOMLDecodeError) as e:
        print(f"tool-tests: {display(MANIFEST)}: {e}")
        return 1

    if a.check:
        problems = check(entries)
        for x in problems:
            print(f"  {x}")
        counts = {}
        for e in entries:
            kind = e.get("run", "?").partition(":")[0]
            counts[kind] = counts.get(kind, 0) + 1
        print(f"tool-manifest: {len(entries)} entries ({', '.join(f'{v} {k}' for k, v in sorted(counts.items()))}); "
              + (f"{len(problems)} problem(s)" if problems else "every test and check file is listed and true"))
        return min(len(problems), 255)

    mine = [e for e in entries if e.get("run") == "tool-tests" and (a.pattern is None or a.pattern in e["name"])]
    if a.changed:
        affected = changed.tool_tests(changed.changed_files(a.changed))
        mine = [e for e in mine if e["name"] in affected]
        if not mine:
            print(f"tool-tests: skipped: no entry depends on a file changed since {a.changed}")
            return 0
    if a.list:
        for e in mine:
            print(f"  {e['name']:34} {e['file']} {' '.join(e.get('args', []))}"
                  + (f"  [needs {', '.join(e['needs'])}]" if e.get("needs") else ""))
        return 0
    with folder_lock(OUT, "tool-tests"):
        print(f"tool tests ({display(MANIFEST)}; logs in {display(OUT)}/):", flush=True)
        results = []
        for e, (status, detail) in run_groups(mine, a):
            results.append(status)
            print(f"  {status:5} {e['name']:34} {detail}", flush=True)
    n = {s: results.count(s) for s in ("ok", "FAIL", "known", "skip")}
    others = len([e for e in entries if e.get("run") != "tool-tests"])
    waived = len([e for e in entries if e.get("run") == "waived"])
    empty = a.pattern is not None and not n["ok"] + n["FAIL"] + n["known"]
    print(f"tool-tests: {n['ok'] + n['FAIL'] + n['known']} run, {n['ok']} ok, {n['FAIL']} failed, {n['known']} known, "
          f"{n['skip']} skipped; {others - waived} run by a gate or the port tests, {waived} waived"
          + (f"; -k {a.pattern!r} ran nothing" if empty else ""))
    return min(n["FAIL"], 255) or (1 if empty else 0)


if __name__ == "__main__":
    sys.exit(main())
