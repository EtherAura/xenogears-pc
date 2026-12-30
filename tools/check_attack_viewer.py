#!/usr/bin/env python3
"""Play the Attack viewer's party commands with Full battle on and off.

    tools/yield.sh tools/gates.sh --only attack-viewer --require attack-viewer

Use each build's Disc 1 catalog, including summons, both versions of Citan and
Emeralda, and the Gear and Omnigear choices. The Moves tab contains the command
entries (kind 5). Poses and All animations also list raw programs, which need
not be attacks or even have an end. Keep the scripts and logs for each actor.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
from pathlib import Path

import state_corpus as cs
import xgrun
from build_lock import folder_lock
from check_jp_fights import environment, prepare

# extras/battle.cpp, sceneChoices: Chu-Chu has no Gear selector.
SCENES = [(actor, form) for form in range(3) for actor in range(11) if not (form and actor == 7)]
CATALOG = re.compile(r"battle catalog: actor (\d+) form (\d+) slot 0 enemy (\d+)/0: "
                     r"(\d+) attacks, (\d+) deathblows, (\d+) infinity, (\d+) ethers, (\d+) specials")
TIMING = re.compile(r"battle timing: actor (\d+) form (\d+) enemy (\d+)/0 command (\d+) "
                    r"full (-?\d+) short (-?\d+): (.*)")


def play(actor: int, form: int) -> list[str]:
    # Gear commands 15..17 are attacks against targets on foot. Deathblows
    # and Infinity need a Gear to answer them (partyMoves and startNative).
    if form:
        return [f"do setup {actor} 0 2 {form} 0", "do catalog", "do timings 0 14", "do timings 18 40",
                f"do setup {actor} 0 0 {form} 0", "do timings 15 17"]
    return [f"do setup {actor} 0 0 0 0", "do catalog", "do timings 0 40"]


def results(log: str, actor: int, form: int) -> dict[int, tuple[int, int, str]]:
    rows = [int(m) for m in re.findall(r"battle move: 5 (\d+) 0 ", log)]
    match = CATALOG.search(log)
    if not match or tuple(map(int, match.groups()[:3])) != (actor, form, 2 if form else 0):
        raise ValueError("missing or wrong catalog")
    if not rows or len(rows) != len(set(rows)) or len(rows) != sum(map(int, match.groups()[3:])):
        raise ValueError("incomplete or duplicate commands")
    out = {}
    for a, f, enemy, m, full, short, name in TIMING.findall(log):
        move = int(m)
        target = 2 if form and move not in range(15, 18) else 0
        if tuple(map(int, (a, f, enemy))) != (actor, form, target) or move in out:
            raise ValueError(f"wrong scene or duplicate command {move}")
        out[move] = (int(full), int(short), name)
    if set(rows) != out.keys():
        raise ValueError(f"commands differ from catalog: {sorted(set(rows) ^ out.keys())}")
    return out


def run(build: cs.Build, out: Path, steps: list[str]) -> str:
    script = out / "moves.txt"
    script.write_text("".join(f"{i} {s}\n" for i, s in enumerate(["open battle", *steps, "leave"], 2)))
    env = xgrun.game_env(out, 999999, keep=cs.KEEP_ENV, **environment(out), XG_EXTRAS_SCRIPT=str(script))
    path = out / "port.log"
    with xgrun.gpu_locked(), path.open("w") as log:
        code = subprocess.run(["timeout", "-k", "5", "300", str(build.exe), "--extras",
                               str(cs.disc_path(build.region, "1"))], cwd=out, env=env, stdin=subprocess.DEVNULL,
                              stdout=log, stderr=subprocess.STDOUT).returncode
    text = path.read_text(errors="replace")
    if code or "the game crashed" in text or "extras: script:" in text or "extras: closed" not in text:
        raise ValueError(f"script failed (exit {code})")
    if (f", {build.region.upper()}, the {build.engine.title()} engine," not in text or
            f"disc setup: {build.region.upper()} Disc 1 " not in text):
        raise ValueError("wrong engine or disc")
    return text


def check(build: cs.Build, work: Path, actor: int, form: int) -> tuple[int, int]:
    out = prepare(work, build, f"actor-{actor}-{form}")
    (out / "cards").mkdir()
    start = time.monotonic()
    try:
        rows = results(run(build, out, play(actor, form)), actor, form)
    except ValueError as error:
        print(f"  FAIL  {out}: {error}", flush=True)
        return 0, 1
    # A timing of zero is still running at the limit, -1 is a preview error.
    failures = 0
    for move, (ref, frames, name) in rows.items():
        if ref <= 0 or frames <= 0 or frames > 3 * ref:
            failures += 1
            status = "still running" if not frames else "preview error" if frames < 0 else str(frames)
            print(f"  FAIL  {build.config} actor {actor} form {form} command {move} {name}: "
                  f"full {ref}, short {status} ({out})", flush=True)
    print(f"  {build.config} actor {actor} form {form}: {len(rows)} commands, {failures} failed "
          f"in {time.monotonic() - start:.1f} s", flush=True)
    return len(rows), failures


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("builds", type=Path, nargs=4, metavar="BUILD")
    parser.add_argument("--work", type=Path, default=cs.ROOT / "build/gates/attack-viewer")
    args = parser.parse_args()
    if len({folder.resolve() for folder in args.builds}) != 4:
        parser.error("give separate build folders for the two regions and engines")
    for region in ("us", "jp"):
        if not cs.disc_path(region, "1").is_file():
            print(f"attack-viewer: skipped: no {region.upper()} Disc 1")
            return 0
    start = time.monotonic()
    with ExitStack() as locks:
        for folder in args.builds:
            locks.enter_context(folder_lock(folder))
        if not all(cs.cache_flag(folder, "XG_EXTRAS") for folder in args.builds):
            print("attack-viewer: skipped: needs Extras in all four builds")
            return 0
        builds = [b for folder in args.builds for b in cs.resolve_builds(folder)]
        if sorted(b.config for b in builds) != ["jp-enhanced", "jp-original", "us-enhanced", "us-original"]:
            parser.error("need Original and Enhanced builds for US and JP")
        with ThreadPoolExecutor(max_workers=min(8, cs.default_jobs())) as pool:
            runs = [pool.submit(check, b, args.work.resolve(), a, f) for a, f in SCENES for b in builds]
            count, failed = map(sum, zip(*(run.result() for run in runs)))
    print(f"attack-viewer: {count} commands with and without Full battle, {len(runs)} scenes "
          f"in {time.monotonic() - start:.1f} s, {failed} failures")
    return int(failed != 0)


if __name__ == "__main__":
    sys.exit(main())
