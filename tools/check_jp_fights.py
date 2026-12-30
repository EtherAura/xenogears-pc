#!/usr/bin/env python3
"""Fight on Japanese Disc 1 with each engine, including Fei's Yamikei, Yang Power and Yin Power.

    tools/yield.sh tools/gates.sh --only jp-fights --require jp-fights
    python tools/check_jp_fights.py ORIGINAL_BUILD ENHANCED_BUILD [--work DIR]

Scripted input, the stepped clock and headless Vulkan. A software driver works (set
VK_DRIVER_FILES to its ICD file and XG_VK_DEVICE=0 for a single device). Cross cancels
on the Japanese disc, so use the US layout for these presses, including in the selector. Counting
battle frames alone would pass with everyone standing still. Check the actual reads of the three
moves' effect files as well as enemy HP and the party's fuel in the Gear fight. With Extras,
also play the first Deathblow and Ether each party member can learn and both of Maria's
opening summons in the Attack viewer with Full battle off.
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path

import state_corpus as cs
import xenofs
import xgrun
from build_lock import folder_lock
from engine_diff import CIRCLE, CROSS, DOWN, RIGHT

UP, LEFT = 0x1000, 0x8000
MIN_FRAMES = 1500

FOOT, = cs.find_cases(["b-foot"], "jp")
GEARS, = cs.find_cases(["b-gear"], "jp")

# Citan defends, Fei opens his Ether list and moves to row three. Right for Yin Power.
ETHER = ((1480, LEFT), (1500, CROSS), (1600, UP), (1620, CROSS), (1700, DOWN), (1715, DOWN))
CONFIRM = ((1745, CROSS), (1790, CROSS), (1850, CROSS))


@dataclass(frozen=True)
class Fight:
    name: str
    case: cs.Case
    end: int
    effect: int | None = None
    presses: tuple[tuple[int, int], ...] = ()


# The ordinary on-foot script includes Cross, Triangle, Cross on Fei's turn (Yamikei).
FIGHTS = (
    Fight("Yamikei", FOOT, 3200, 5),
    Fight("Yang", FOOT, 2600, 10, ETHER + CONFIRM),
    Fight("Yin", FOOT, 2600, 11, ETHER + ((1730, RIGHT),) + CONFIRM),
    Fight("Gears", GEARS, 3200),
)


def write_pad(fight: Fight, pad: Path) -> None:
    cs.write_pad(fight.case, pad)
    if fight.case == GEARS:
        # Keep b-gear's Japanese selector presses (one Gear with 2500 HP). The US layout
        # swaps Circle and Cross there too. Leave the attacks after Start alone.
        swap = {CIRCLE: CROSS, CROSS: CIRCLE}
        lines = []
        for v, b in map(str.split, pad.read_text().splitlines()):
            button = int(b, 16)
            if int(v) < 1000:
                button = swap.get(button, button)
            lines.append(f"{v} {button:04x}")
        pad.write_text("\n".join(lines) + "\n")
    elif fight.presses:
        # Keep the same selector input through Start, replace only the fight.
        lines = [line for line in pad.read_text().splitlines() if int(line.split()[0]) < 1000]
        for at, button in fight.presses:
            lines += [f"{at} {button:04x}", f"{at + 6} 0000"]
        pad.write_text("\n".join(lines) + "\n")


def run_error(engine: str, code: int, log: str) -> str | None:
    crash = next((line for line in log.splitlines() if "the game crashed" in line), "")
    if code or crash:
        last = log.strip().splitlines()[-1] if log.strip() else "no output"
        return f"exit {code}: {crash or last}"
    if f", JP, the {engine.title()} engine," not in log or "disc setup: JP Disc 1 " not in log:
        return f"missing the {engine.title()} engine or Japanese Disc 1 in the startup log"
    return None


def judge(fight: Fight, engine: str, sector: int | None, code: int, log: str, sweep: str) -> tuple[bool, str]:
    if error := run_error(engine, code, log):
        return False, error
    if f"quit at: vblank {fight.end} (XG_QUIT_AT)" not in log.splitlines():
        return False, f"did not quit at vblank {fight.end}"

    # port/src/game/battle/sweep.c: after the tag, vblank and seven fields come
    # 11 records of HP, Gear HP, fuel and status (party slots 0..2, enemies 3..10).
    rows = [line.split() for line in sweep.splitlines() if line.startswith("B ")]
    if len(rows) < MIN_FRAMES:
        return False, f"only {len(rows)} battle frames, need {MIN_FRAMES}"
    if any(len(row) < 53 for row in rows):
        return False, "incomplete battle frame"
    if sector is not None and f": INT1 sector {sector}\n" not in log:
        return False, f"never read {fight.name}'s effect (sector {sector})"
    detail = f"{len(rows)} battle frames to vblank {fight.end}"
    if not fight.presses:
        gear = fight.case == GEARS
        # Ignore battle setup. Count only losses from the party's
        # first Attack menu (1 on foot, 16 in Gears) onwards.
        menu = "16" if gear else "1"
        first = next((i for i, row in enumerate(rows) if row[7] == menu), None)
        if first is None:
            return False, "no Attack menu"
        try:
            hp = [sum(map(int, row[22 if gear else 21:53:4])) for row in rows[first:]]
            fuel = [sum(map(int, row[11:21:4])) for row in rows[first:]]
        except ValueError:
            return False, "invalid battle frame"
        if hp[0] <= min(hp):
            return False, "no enemy HP lost"
        detail += f", enemy HP {hp[0]} to {min(hp)}"
        if gear:
            if fuel[0] <= min(fuel):
                return False, "no Gear fuel spent"
            detail += f", fuel {fuel[0]} to {min(fuel)}"
    return True, detail


def prepare(work: Path, build: cs.Build, name: str) -> Path:
    out = work / build.config / name
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    return out


def environment(out: Path) -> dict:
    # Request no rasterization on llvmpipe. Only game state is measured.
    return {"XG_US_CONTROLS_JP": "1", "XG_RUN_LOG": "1", "XG_STATE_DIR": str(out / "states"),
            "LP_NUM_THREADS": os.environ.get("LP_NUM_THREADS", "1"), "LP_NO_RAST": "1"}


def report(build: cs.Build, out: Path, result: tuple[bool, str]) -> bool:
    ok, detail = result
    print(f"  {'ok  ' if ok else 'FAIL'}  {build.config} {out.name}: {detail}" +
          ("" if ok else f" ({out})"), flush=True)
    return ok


def play(build: cs.Build, image: Path, work: Path, fight: Fight, sector: int | None) -> bool:
    out = prepare(work, build, fight.name)
    pad = out / "pad.txt"
    write_pad(fight, pad)
    env = {**fight.case.boot_env(), **environment(out), "XG_PAD_SCRIPT": str(pad),
           "XG_SWEEP_LOG": "sweep.log", "XG_CD_LOG": "2"}
    code = build.play(out, image, fight.end, env)
    log, sweep = out / "port.log", out / "sweep.log"
    result = judge(fight, build.engine, sector, code, log.read_text(errors="replace"),
                   sweep.read_text() if sweep.is_file() else "")
    return report(build, out, result)


# Each engine runs three short viewer scripts. Include Citan with a sword and
# adult Emeralda (9 and 10). Chu-Chu and Maria (7 and 8) only learn Ethers.
GROUPS = (range(3), range(3, 7), range(7, 11))


def move_script(actors: range) -> tuple[str, list[tuple[int, int]]]:
    commands = ["open battle"]
    moves = []
    for actor in actors:
        commands.append(f"do setup {actor} 0 0 0 0")
        # extras/battle.cpp, partyMoves: on foot Deathblows begin at 7, Ethers
        # at 22. Include both summons that used to stall in the actor-only view.
        entries = (22, 23) if actor == 8 else (22,) if actor == 7 else (7, 22)
        for move in entries:
            commands.extend((f"do move 0 3 5 {move} 0 0", "do finish 3000"))
            moves.append((actor, move))
    commands.append("leave")
    return "".join(f"{i} {cmd}\n" for i, cmd in enumerate(commands, 2)), moves


def judge_moves(moves: list[tuple[int, int]], log: str) -> tuple[bool, str]:
    if "extras: script:" in log or "extras: closed" not in log:
        return False, "the Attack viewer did not finish the script"
    played = [(int(a), int(m)) for a, m in re.findall(
        r"battle finish: actor (\d+) form 0 enemy 0/0 move 5 (\d+) 0: ended, frame [1-9]\d*", log)]
    if not moves or played != moves:
        return False, f"{len(played)}/{len(moves)} ended, missing {sorted(set(moves) - set(played))[:5]}"
    return True, f"{len(played)} Deathblows and Ethers ended"


def roster(build: cs.Build, image: Path, work: Path, actors: range) -> bool:
    out = prepare(work, build, f"party-{actors.start}-{actors.stop - 1}")
    (out / "cards").mkdir()
    script = out / "moves.txt"
    commands, moves = move_script(actors)
    script.write_text(commands)
    env = xgrun.game_env(out, 999999, keep=cs.KEEP_ENV, **environment(out), XG_EXTRAS_SCRIPT=str(script))
    with xgrun.gpu_locked(), (out / "port.log").open("w") as log:
        code = subprocess.run(["timeout", "-k", "5", "300", str(build.exe), "--extras", str(image)],
                              cwd=out, env=env, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT).returncode
    text = (out / "port.log").read_text(errors="replace")
    error = run_error(build.engine, code, text)
    return report(build, out, (False, error) if error else judge_moves(moves, text))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("original", type=Path)
    parser.add_argument("enhanced", type=Path)
    parser.add_argument("--work", type=Path, default=cs.ROOT / "build/gates/jp-fights")
    args = parser.parse_args()
    image = cs.disc_path("jp", "1")
    if not image.is_file():
        print(f"jp-fights: skipped: no disc image {image}")
        return 0
    start = time.monotonic()
    with xenofs.Disc(image.with_suffix(".bin")) as disc:
        # abilityPlayAnimationSub1 reads the animation file, then its textures.
        sectors = [disc.entry(0x0E, 0x22 + 2 * f.effect)[0] if f.effect is not None else None for f in FIGHTS]
    if args.original.resolve() == args.enhanced.resolve():
        parser.error("give separate build folders for the two engines")
    with folder_lock(args.original), folder_lock(args.enhanced):
        builds = [b for folder in (args.original, args.enhanced) for b in cs.resolve_builds(folder)]
        if [b.config for b in builds] != ["jp-original", "jp-enhanced"]:
            print("jp-fights: FAIL: expected Japanese Original and Enhanced builds")
            return 1
        work = args.work.resolve()
        with ThreadPoolExecutor(max_workers=min(8, cs.default_jobs())) as pool:
            runs = [pool.submit(play, b, image, work, fight, sector)
                    for fight, sector in zip(FIGHTS, sectors) for b in builds]
            rosters = [pool.submit(roster, b, image, work, group) for group in GROUPS for b in builds
                       if cs.cache_flag(b.exe.parent, "XG_EXTRAS")]
            failed = sum(not run.result() for run in runs + rosters)
    print(f"jp-fights: {len(runs)} fights, {len(rosters)} Attack viewer scripts "
          f"in {time.monotonic() - start:.1f} s, {failed} failed")
    return int(failed != 0)


if __name__ == "__main__":
    sys.exit(main())
