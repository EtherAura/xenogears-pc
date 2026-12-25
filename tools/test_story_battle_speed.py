#!/usr/bin/env python3
"""Story battle speed (xg-mrj.7, port/src/system/battlespeed.c): a scripted
battle starts at 1x and keeps a speed of its own; a random one runs at the
saved speed. The production controller, battle class (gameplay.c) and settings
on the stepped clock, CPU only.

    python tools/test_story_battle_speed.py --ver us|jp [--build DIR] [--scratch DIR2]

(--scratch: the test's own builds and settings files elsewhere than
DIR/storyspeed, e.g. when DIR's disk is full.)

1. Builds port/src/system/test/storyspeedtest.c with the commands ninja has
   for battlespeedtest (the same sources beside the test: settings.c and
   gameplay.c; the same flags and SDL) in the gates' build of that version
   (build/pc/gates, build/pc/gates-jp), into DIR/storyspeed/, and runs it over
   a scratch settings file: once plain, once with XG_BATTLE_SPEED=4 over a
   saved 2 (the environment's hold, --override).
2. Negative controls: the same test built over a copy of one production file
   with one change must fail, in the section that covers it:
     old-policy          every battle runs at the saved speed
     no-start-reset      a battle start leaves the last scripted battle's speed
     retry-keeps-speed   ... or a retry's start does
     no-load-reset       a state's load leaves it
     step-writes         the control writes the setting in a scripted battle
     override-dropped    XG_BATTLE_SPEED no longer holds a scripted battle
     no-story-note       a scripted battle's first frame asks for no corner note
     note-on-random      ... or a random battle's does too
     off-acts            the policy acts with Battle speed off
     key-skips-story     the key does not step a scripted battle
     chord-skips-story   the pad's chord does not step a scripted battle
3. Both engines: the game C that feeds the class and the frames (the field's
   and the world map's encounter roll, battleMain's chain flag and start,
   battleRender's frame) calls the same hooks in the same functions in src/
   (the Original engine) and engine/ (the Enhanced); everything after the
   hooks (port/src/system, port/src/game) is one source for both. Negative
   controls, for each tree alike: the src/ or the engine/src/ file's text
   without any one of those lines must fail (the files are only read).
4. The query for ninja's commands (step 1) has no time limit, since ninja may
   first wait for another build; every compile, link and test run has one
   (TIMEOUT). With TIMEOUT cut to a moment, a stand-in for ninja that takes
   longer still gives its commands, and one that exits non-zero gives none
   (POSIX only: the stand-in is a shell script found through PATH).

No disc, GPU, emulator or wall clock. Exit 0 when everything held.
"""

from __future__ import annotations

import argparse
import os
import re
import shlex
import shutil
import subprocess
import sys
from pathlib import Path
from unittest import mock

from xgrun import ROOT, Checks

SYSTEM = ROOT / "port/src/system"
CONTROLLER = SYSTEM / "battlespeed.c"
GAMEPLAY = SYSTEM / "gameplay.c"
TEST = SYSTEM / "test/storyspeedtest.c"
HOST = SYSTEM / "test/battlespeedtest.c"  # the target whose commands build the test
TARGET = "battlespeedtest"
EXE = "storyspeedtest"
TIMEOUT = 300  # seconds for one compile, link or test run (the query in commands() has no limit)

HOOK = "    if (battleSpeedBattleStart != NULL) battleSpeedBattleStart();\n"
CLASS = "    battleClass = !chained && pendingRandomConfig >= 0 && config == pendingRandomConfig ? GAMEPLAY_BATTLE_RANDOM\n"
STEP = "        story.speed = now == 1 ? 2 : now == 2 ? 4 : 1;\n"
# name, file, (the line as it is, the line instead)..., the run, the section that must fail
MUTANTS = [
    ("old-policy", CONTROLLER,
     [("    return battleSpeedChosen() > 0 && !story.exempt && pcGameplayBattleClass != NULL &&\n",
       "    return 0 && battleSpeedChosen() > 0 && !story.exempt && pcGameplayBattleClass != NULL &&\n")],
     "plain", "scripted"),
    ("no-start-reset", GAMEPLAY, [(HOOK, "")], "plain", "consecutive"),
    ("retry-keeps-speed", GAMEPLAY, [(HOOK, ""), (CLASS, HOOK + CLASS)], "plain", "retry"),
    ("no-load-reset", CONTROLLER, [("    if (xgStateLoading != NULL && xgStateLoading(s)) {\n",
                                    "    if (0 && xgStateLoading != NULL && xgStateLoading(s)) {\n")], "plain", "state"),
    ("step-writes", CONTROLLER, [(STEP, STEP + "        battleSpeedSetChosen(story.speed);\n")], "plain", "scripted"),
    ("override-dropped", CONTROLLER, [("        story.exempt = env != NULL && env[0] != '\\0';\n",
                                       "        story.exempt = 0;\n")], "override", "override"),
    ("no-story-note", CONTROLLER,
     [("        story.noted = 1; /* a scripted battle's first frame: 1x, whatever the saved speed */\n        storyNote();\n",
       "        story.noted = 1;\n")], "plain", "scripted"),
    ("note-on-random", CONTROLLER, [("    if (!story.noted && storyBattle() && !netplayActive()) {\n",
                                     "    if (!story.noted && battleSpeedChosen() > 0 && !netplayActive()) {\n")],
     "plain", "random"),
    ("off-acts", CONTROLLER,
     [("    return battleSpeedChosen() > 0 && !story.exempt && pcGameplayBattleClass != NULL &&\n",
       "    return !story.exempt && pcGameplayBattleClass != NULL &&\n")], "plain", "scripted"),
    ("key-skips-story", CONTROLLER, [("    if (keyIs(&control.battle, scancode, mods) && battleSpeedStep()) {\n",
                                      "    if (keyIs(&control.battle, scancode, mods) && !storyBattle() && battleSpeedStep()) {\n")],
     "plain", "scripted"),
    ("chord-skips-story", CONTROLLER,
     [("    if (chordDown(control.battle.button, buttons, down) && battleSpeedStep()) {\n",
       "    if (chordDown(control.battle.button, buttons, down) && !storyBattle() && battleSpeedStep()) {\n")],
     "plain", "scripted"),
]

# The game C's hooks (part 3): a file under src/ and engine/src/, the function, and the call, in order.
HOOKS = [
    ("field/f_80078B5C.c", "checkForRandomEncounterTick", ["PC_ONLY(pcGameplayRandomBattle(i));"]),
    ("worldmap/w_800736DC.c", "rollWorldmapRandomEncounter", ["PC_ONLY(pcGameplayRandomBattle(k));"]),
    ("battle/b_80070E2C.c", "battleMain",
     ["pcChained = battleInitVar0 != 0;", "pcGameplayBattleStart(requestedBattleConfig, pcChained);"]),
    ("battle/b_800BD1FC.c", "battleRender", ["pcBattleSpeedFrame();"]),
]
TREES = {"Original": ROOT / "src", "Enhanced": ROOT / "engine/src"}


def body(text: str, func: str) -> list[str] | None:
    """The code lines of func's definition (comments cut), or None."""
    lines = text.splitlines()
    head = re.compile(rf"^[A-Za-z].*\b{re.escape(func)}\([^;]*\) \{{$")
    for i, line in enumerate(lines):
        if head.match(line):
            out = []
            for code in lines[i + 1:]:
                if code == "}":
                    return out
                out.append(re.sub(r"/\*.*?\*/|//.*$", "", code).strip())
            return None
    return None


def hooks_missing(text: str, func: str, calls: list[str]) -> str | None:
    """None when func calls each of calls once, in that order; else what is wrong."""
    code = body(text, func)
    if code is None:
        return f"no {func}"
    at = []
    for call in calls:
        n = code.count(call)
        if n != 1:
            return f"{func} has `{call}` {n} times"
        at.append(code.index(call))
    return None if at == sorted(at) else f"{func}'s calls out of order"


def engines() -> None:
    for rel, func, calls in HOOKS:
        texts = {tree: (top / rel).read_text() for tree, top in TREES.items()}
        for tree, text in texts.items():
            wrong = hooks_missing(text, func, calls)
            check(wrong is None, f"{tree} engine: {rel} {func} calls {', '.join(calls)}", wrong or "")
        # Negative controls, each tree alike: the file's text (read, never written) without
        # the line(s) holding one call must be reported.
        for tree, text in texts.items():
            where = TREES[tree].relative_to(ROOT).as_posix()
            lines = text.splitlines()
            for call in calls:
                kept = [line for line in lines if call not in line]
                wrong = hooks_missing("\n".join(kept), func, calls)
                check(len(kept) < len(lines) and wrong is not None,
                      f"control {tree}-{func}: {where}/{rel} without `{call}` fails",
                      f"{len(lines) - len(kept)} line(s) dropped; hooks_missing: {wrong}")

check = Checks()


def clean_env(**extra: str) -> dict[str, str]:
    env = {k: v for k, v in os.environ.items()
           if k not in ("XG_FIELD_SPEED", "XG_BATTLE_SPEED", "XG_SETTINGS", "XG_BATTLE_SPEED_LOG", "XG_CLOCK")}
    env.update(extra)
    return env


def run(cmd, **kw) -> subprocess.CompletedProcess:
    return subprocess.run([str(c) for c in cmd], capture_output=True, text=True, timeout=TIMEOUT, **kw)


def commands(build_dir: Path) -> list[str] | None:
    """ninja's commands for battlespeedtest: its test, settings.c and gameplay.c, and the link."""
    # No time limit: ninja may first wait for another build, for as long as that takes. Its stderr
    # is not captured, so that a message about the wait is seen during it.
    p = subprocess.run(["ninja", "-C", str(build_dir), "-t", "commands", TARGET], cwd=ROOT,
                       stdout=subprocess.PIPE, text=True)
    if p.returncode != 0:
        return None
    lines = [c for c in p.stdout.splitlines() if f"CMakeFiles/{TARGET}.dir/" in c]
    compiles = [c for c in lines if " -c " in c]
    links = [c for c in lines if re.search(rf"-o {TARGET}(\.exe)?(\s|$)", c)]
    if len(compiles) != 3 or len(links) != 1 or sum(f"-c {HOST}" in c for c in compiles) != 1 \
            or sum(f"-c {GAMEPLAY}" in c for c in compiles) != 1:
        return None
    return compiles + links


def slow_ninja(scratch: Path) -> None:
    """commands() outwaits a ninja slower than TIMEOUT, and still goes by its exit code."""
    if os.name != "posix":
        print("note  the slow ninja's check is POSIX only (its stand-in is a shell script on PATH)")
        return
    top = scratch / "slow-ninja"
    shutil.rmtree(top, ignore_errors=True)
    top.mkdir(parents=True)
    obj = f"CMakeFiles/{TARGET}.dir"
    lines = [f"cc -o {obj}/{src.name}.o -c {src}" for src in (HOST, SYSTEM / "settings.c", GAMEPLAY)]
    lines.append(f"cc {obj}/*.o -o {TARGET}")
    said = top / "commands.txt"
    said.write_text("\n".join(lines) + "\n")
    ninja = top / "ninja"
    path = os.environ.get("PATH", os.defpath)
    for code, want, what in ((0, lines, "a ninja slower than TIMEOUT still gives its commands"),
                             (3, None, "a slow ninja that exits non-zero gives none")):
        ninja.write_text(f"#!/bin/sh\nset -e\nPATH={shlex.quote(path)}\n"
                         f'[ "$1 $3 $4 $5" = "-C -t commands {TARGET}" ]\n'
                         f"sleep 1\ncat {shlex.quote(str(said))}\nexit {code}\n")
        ninja.chmod(0o755)
        # PATH is the stand-in's folder alone, so the real ninja cannot run in its place.
        with mock.patch.object(sys.modules[__name__], "TIMEOUT", 0.2), mock.patch.dict(os.environ, PATH=str(top)):
            try:
                got = commands(top)
                detail = f"commands() gave {got}"
            except subprocess.TimeoutExpired as e:
                got, detail = "timed out", str(e)
        check(got == want, f"ninja's commands: {what}", detail)


def build(build_dir: Path, scratch: Path, cmds: list[str], name: str, path: Path | None,
          edits: list[tuple[str, str]]) -> Path | None:
    """The test in scratch/<name>, over a changed copy of `path` (None: the files as they are)."""
    top = scratch / name
    rel = str(top)  # (absolute: the commands run in build_dir)
    shutil.rmtree(top, ignore_errors=True)
    (top / "system/test").mkdir(parents=True)
    swap = {str(HOST): str(TEST)}
    copy = None
    if path is not None:
        text = path.read_text()
        if not check(all(text.count(old) == 1 for old, _ in edits),
                     f"control {name}: each line is in {path.relative_to(ROOT)} once"):
            return None
        for old, new in edits:
            text = text.replace(old, new)
        copy = top / "system" / path.name
        copy.write_text(text)
        if path == CONTROLLER:
            # The test includes ../battlespeed.c: its copy goes beside the changed file,
            # and what is not copied (../hw.c, ...) is found in the real directories.
            shutil.copyfile(TEST, top / "system/test" / TEST.name)
            swap[str(HOST)] = str(top / "system/test" / TEST.name)
        else:
            swap[str(path)] = str(copy)
    include = f" -I{SYSTEM} -I{SYSTEM / 'test'}"
    for c in cmds:
        for a, b in swap.items():
            c = c.replace(f"-c {a}", f"-c {b}")
        c = c.replace(f"CMakeFiles/{TARGET}.dir/", f"{rel}/obj/")
        c = re.sub(rf"-o {TARGET}(?=(\.exe)?(\s|$))", f"-o {rel}/{EXE}", c)
        if " -c " in c:
            c += include
        for out in re.findall(r"(?:-o|-MF) (\S+)", c):
            (build_dir / out).parent.mkdir(parents=True, exist_ok=True)
        p = subprocess.run(c, shell=True, cwd=build_dir, capture_output=True, text=True, timeout=TIMEOUT)
        if p.returncode != 0:
            check(False, f"{name}: built", p.stdout[-2000:] + p.stderr[-4000:])
            return None
    # (a shared compile cache has the compiler name its files from the build's folder)
    read = {os.path.normpath(build_dir / word) for d in top.rglob("*.d") for word in d.read_text().split()}
    for used in (copy, CONTROLLER if path != CONTROLLER else None, GAMEPLAY if path != GAMEPLAY else None,
                 SYSTEM / "settings.c"):
        if used is not None and not check(str(used) in read, f"{name}: the build read {used.relative_to(ROOT)}"
                                          if not used.is_relative_to(top)
                                          else f"{name}: the build read the copy {used.relative_to(scratch)}"):
            return None
    exes = [e for e in (top / EXE, top / f"{EXE}.exe") if e.is_file()]
    return exes[0] if check(bool(exes), f"{name}: built {top}/{EXE}") else None


def launch(exe: Path, work: Path, mode: str) -> tuple[subprocess.CompletedProcess, Path]:
    """One run over a scratch settings file: plain, or XG_BATTLE_SPEED=4 over a saved 2."""
    work.mkdir(parents=True, exist_ok=True)
    ini = work / f"settings-{mode}.ini"
    ini.unlink(missing_ok=True)
    if mode == "override":
        ini.write_text("battle_speed=2\n")
        return run([exe, "--override"], env=clean_env(XG_SETTINGS=str(ini), XG_BATTLE_SPEED="4")), ini
    return run([exe], env=clean_env(XG_SETTINGS=str(ini))), ini


def keys(ini: Path) -> dict[str, str]:
    out = {}
    if ini.is_file():
        for line in ini.read_text().splitlines():
            if "=" in line and not line.lstrip().startswith(("#", ";")):
                k, v = line.split("=", 1)
                out[k.strip()] = v.strip()
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ver", choices=("us", "jp"), default="us")
    ap.add_argument("--build", help="a configured build of that version (default build/pc/gates[-jp])")
    ap.add_argument("--scratch", help="where the test's builds and settings files go (default DIR/storyspeed)")
    args = ap.parse_args()
    build_dir = Path(args.build).resolve() if args.build else ROOT / "build/pc" / ("gates" if args.ver == "us" else "gates-jp")

    cache = build_dir / "CMakeCache.txt"
    if not check(cache.is_file(), f"{build_dir} is a configured build (tools/gates.sh, tools/test_field_speed.py make it)"):
        return 1
    check(re.search(rf"^XG_VERSION:\w+={args.ver.upper()}$", cache.read_text(), re.M) is not None,
          f"{build_dir.name} is a {args.ver.upper()} build")
    scratch = Path(args.scratch).resolve() if args.scratch else build_dir / "storyspeed"
    slow_ninja(scratch)
    cmds = commands(build_dir)
    if not check(cmds is not None, f"ninja's commands for {TARGET} (3 compiles, 1 link)"):
        return 1
    check(all(f"-DVERSION_{args.ver.upper()}" in c for c in cmds[:3]), f"they compile for VERSION_{args.ver.upper()}")

    exe = build(build_dir, scratch, cmds, "production", None, [])
    if exe is None:
        return 1
    work = scratch / "settings"
    shutil.rmtree(work, ignore_errors=True)
    for mode, said in (("plain", r"Story battle speed: \d+ checks passed$"),
                       ("override", r"Story battle speed: \d+ checks passed \(override\)$")):
        p, ini = launch(exe, work / "production", mode)
        if check(p.returncode == 0 and re.search(said, p.stdout.strip()) is not None,
                 f"{args.ver}: the production controller, {mode}", p.stdout + p.stderr):
            print(f"      {p.stdout.strip()}")
        got = keys(ini)
        # plain ends with the setting off; under the override the control's step wrote 1 (as before this policy).
        check(got.get("battle_speed") == ("0" if mode == "plain" else "1") and not any("story" in k for k in got),
              f"{mode}: the file holds battle_speed and no story speed", str(got))

    engines()

    for name, path, edits, mode, section in MUTANTS:
        exe = build(build_dir, scratch, cmds, name, path, edits)
        if exe is None:
            continue
        p, _ = launch(exe, work / name, mode)
        where = [line for line in p.stderr.splitlines() if line.startswith("[")]
        check(p.returncode != 0 and "checks passed" not in p.stdout and bool(where)
              and where[0].startswith(f"[{section}] "),
              f"control {name}: the test fails in [{section}]" + (f": {where[0]}" if where else ""),
              f"exit {p.returncode}\n{p.stdout}{p.stderr}")

    failures = len(check.failures)
    print(f"story battle speed ({args.ver}): " + ("passed" if failures == 0 else f"{failures} FAILED"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
