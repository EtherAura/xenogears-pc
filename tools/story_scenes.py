#!/usr/bin/env python3
"""Every story scene the extras' gallery lists, started and played in each engine.

    tools/story_scenes.py [--build build/pc/gates-both] [--region us] [--engine original] [--engine enhanced]
                          [--scenes 0-163,20] [--vblanks 9000] [--timeout 900] [--work DIR] [--again] [--report]

The gallery (Extras, Visuals, Gallery, Scenes) finds the places where the field scripts set the story's
progress and starts the game just before one: field, entrance, progress, party and disc. This asks the game
for that list, then starts each scene as the gallery does, headless, with Cross and Circle pressed in turn, and
reads how far the story went from the game's own log (XG_SWEEP_LOG: the field, the battle, the world map or the
movie shown, and the field variables; variable 0 is the progress). One line a scene:

    reached      the progress the scene sets was set
    moved        the scene led to another field, a battle or the map, without that progress
    waits        the field runs, and waits for the player to walk, talk or choose
    placeholder  the script went to a field this disc does not hold, where the console stops as well: the start
                 is worked out from the scripts, and not every flag of a real game is in it
    refused      the gallery would not start it
    crash        the game ended by a signal or with an error status
    stuck        no new frame came within --stall seconds: the game hangs
    timeout      the run was still going after --timeout seconds: a slow machine, or a loop that draws

The last four are failures, and so is a scene that the engines take differently: another outcome, other
places or other progress. The game logs when it draws, and the engines draw at different moments, so a place or
a progress shown for less than half a second (SHORT) can be in one log and not in the other: such a one is no
difference, and neither is "reached" beside "moved" when it was the progress the scene sets. "quiet" on a line:
none of these places was shown for the run's last part, which is a menu (the save screen between two chapters)
or a game that hangs behind the vblanks; the run's last picture, <work>/pictures/<scene>-<engine>.png, tells
which. A run is played to --vblanks with the stepped clock, so the machine's speed changes nothing in it. It
holds the GPU lock (tools/gpu_lock.sh) and uses the Vulkan device XG_VK_DEVICE names (default 1, as the state
tools' runs).

Each run's result is a line of <work>/results.jsonl, and a scene that has one is not run again: a stopped
sweep goes on where it was (--again starts over; --report only prints). A failed run keeps its folder with
the game's messages. The default --work is <build>/story-scenes-<region>. Exit 0 when nothing failed, 1
otherwise; without the disc images it says it skipped (exit 0).
"""

from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import xgrun  # noqa: E402 (the headless run, the discs)

ENGINES = ("original", "enhanced")
KEEP_ENV = ("XG_VK_DEVICE", "XG_YIELD_JOBS")
BUTTONS = (0x0040, 0x0020)  # Cross, Circle: dialogue, battle commands, and the save screen's yes
QUIET = 1200  # vblanks without a frame of the field, the map, a battle or a movie that a line points out
SHORT = 30  # vblanks: what is shown for less is not compared between the engines
FAILED = ("refused", "crash", "stuck", "timeout")
SCENE = re.compile(r"^gallery: scene (\d+): field (\d+) sets (\d+) from (\d+) entry (\d+) disc (\d)", re.M)
VERIFIED = re.compile(r"^gallery: verified scene (\d+):", re.M)
PLACEHOLDER = re.compile(r"^cd: field (\d+) is only a placeholder on this disc", re.M)
PLACES = {"B": "battle", "BL": "battling", "W": "map", "M": "movie"}  # a sweep line's tag; F: the field's number


def numbers(text: str) -> list[int]:
    """"0-3,7" as [0, 1, 2, 3, 7]."""
    out: list[int] = []
    for part in text.split(","):
        first, _, last = part.partition("-")
        out.extend(range(int(first), int(last or first) + 1))
    return out


def lasting(spans: list[list]) -> list:
    """What was shown for SHORT vblanks or more, in order; the same twice in a row, a short one left out between
    them, is one."""
    out: list = []
    for what, begin, end in spans:
        if end - begin >= SHORT and (not out or out[-1] != what):
            out.append(what)
    return out


def read_sweep(path: Path) -> dict:
    """What a run's log says: the last vblank, the places in order (a place again after another counts
    again), the progress values in order, and which of both lasted."""
    last = 0
    places: list[list] = []  # what, and the first and the last vblank of its lines
    story: list[list] = []

    def seen(spans: list[list], what) -> None:
        if not spans or spans[-1][0] != what:
            spans.append([what, last, last])
        spans[-1][2] = last

    try:
        with open(path, errors="replace") as f:
            for line in f:
                head = line[:64].split(None, 4)
                if len(head) < 3 or not head[1].isdigit():
                    continue
                tag, last = head[0], int(head[1])
                if tag == "V" and len(head) > 3:
                    seen(story, int(head[3]))
                    continue
                # A field number has the way it was entered in its top two bits.
                place = str(int(head[3]) & 0x3FFF) if tag == "F" and len(head) > 3 else PLACES.get(tag)
                if place is not None:
                    seen(places, place)
    except OSError:
        pass
    return {"vblank": last, "places": [p[0] for p in places], "story": [s[0] for s in story],
            "lasting": {"places": lasting(places), "story": lasting(story)}}


def outcome(scene: dict, status: int | str, sweep: dict, log: str) -> str:
    if not sweep["places"] and status in (0, "stuck") and "extras: Starting " not in log:
        return "refused"
    if isinstance(status, str):
        return status
    if status != 0:
        return "crash"
    if scene["sets"] in sweep["story"][1:] or (sweep["story"] and sweep["story"][0] == scene["sets"] != scene["from"]):
        return "reached"
    if PLACEHOLDER.search(log):
        return "placeholder"
    return "moved" if len(sweep["places"]) > 1 else "waits"


def play(command: list[str], env: dict, folder: Path, sweep: Path, timeout: int, stall: int) -> int | str:
    """The game's exit status, or "stuck" or "timeout" when it had to be ended. The wait for the GPU lock is
    not counted: the clock starts with the game's first message."""
    log = folder / "port.log"
    with open(log, "w") as out:
        game = subprocess.Popen(command, env=env, cwd=folder, stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT,
                                start_new_session=True)
    started = moved = None
    size = -1
    try:
        while True:
            try:
                return game.wait(1)
            except subprocess.TimeoutExpired:
                pass
            now = time.monotonic()
            if started is None:
                if log.stat().st_size == 0:
                    continue
                started = moved = now
            grown = log.stat().st_size + (sweep.stat().st_size if sweep.exists() else 0)
            if grown != size:
                size, moved = grown, now
            if now - moved > stall:
                return "stuck"
            if now - started > timeout:
                return "timeout"
    finally:
        if game.poll() is None:
            os.killpg(game.pid, signal.SIGKILL)
            game.wait()


def list_scenes(command: list[str], region: str, work: Path) -> list[dict]:
    """The gallery's scenes, from the game itself."""
    folder = work / "list"
    shutil.rmtree(folder, ignore_errors=True)
    (folder / "cards").mkdir(parents=True)
    script = folder / "extras.txt"
    script.write_text("2 open visuals\n4 do section gallery\n8 do wait\n10 do tab scenes\n12 do list\n20 leave\n")
    env = xgrun.game_env(folder, 600, keep=KEEP_ENV, XG_EXTRAS_SCRIPT=str(script))
    play([*command, "--extras", str(xgrun.disc_image(region, 1, root=ROOT))], env, folder, folder / "none", 600, 300)
    log = (folder / "port.log").read_text(errors="replace")
    verified = {int(n) for n in VERIFIED.findall(log)}
    return [{"scene": int(n), "field": int(f), "sets": int(s), "from": int(p), "entry": int(e), "disc": int(d),
             "verified": int(n) in verified} for n, f, s, p, e, d in SCENE.findall(log)]


def run_scene(command: list[str], region: str, scene: dict, engine: str, args, work: Path) -> dict:
    folder = work / f"{scene['scene']:03d}-{engine}"
    shutil.rmtree(folder, ignore_errors=True)
    (folder / "cards").mkdir(parents=True)
    pad, script, sweep = folder / "cross.pad", folder / "extras.txt", folder / "sweep.txt"
    pad.write_text("0 0000\n" + "".join(f"{v} {BUTTONS[v // 10 % 2]:04x}\n{v + 4} 0000\n"
                                        for v in range(120, args.vblanks, 10)))
    # A scene the gallery holds no tested start for asks the player to allow the one it works out.
    allow = "" if scene["verified"] else "3 do override 1\n"
    script.write_text(f"1 do wait\n2 do scene {scene['scene']}\n{allow}4 do start\n")
    env = xgrun.game_env(folder, args.vblanks, keep=KEEP_ENV, XG_ENGINE=engine, XG_EXTRAS_OPEN="gallery",
                         XG_EXTRAS_SCRIPT=str(script), XG_PAD_SCRIPT=str(pad), XG_SWEEP_LOG=str(sweep), XG_CD_SPEED="8",
                         XG_BIOS="none", XG_REWIND="0", XG_DUMP_FRAMES=str(folder / "frames"),
                         XG_DUMP_RANGE=f"{args.vblanks - 10}-{args.vblanks - 10}")
    begun = time.monotonic()
    status = play([*command, "--extras", str(xgrun.disc_image(region, 1, root=ROOT))], env, folder, sweep, args.timeout,
                  args.stall)
    log = (folder / "port.log").read_text(errors="replace")
    told = read_sweep(sweep)
    row = {**scene, "engine": engine, "outcome": outcome(scene, status, told, log), "status": status, **told,
           "seconds": round(time.monotonic() - begun)}
    if status == 0 and told["places"] and args.vblanks - told["vblank"] > QUIET:
        row["quiet"] = args.vblanks - told["vblank"]
    for picture in sorted((folder / "frames").glob("*.png"))[-1:]:
        (work / "pictures").mkdir(exist_ok=True)
        shutil.move(picture, work / "pictures" / f"{scene['scene']:03d}-{engine}.png")
    hole = PLACEHOLDER.search(log)
    if hole:
        row["placeholder"] = int(hole.group(1))
    if row["outcome"] in FAILED:
        row["last"] = [line[:200] for line in log.splitlines()[-4:]]
        sweep.unlink(missing_ok=True)  # megabytes, and the row holds what it said
    else:
        shutil.rmtree(folder, ignore_errors=True)
    return row


def shown(row: dict) -> str:
    places = " ".join(row["places"][:8]) + (" ..." if len(row["places"]) > 8 else "")
    story = ">".join(map(str, row["story"][:8])) or "-"
    quiet = f", quiet for the last {row['quiet']}" if "quiet" in row else ""
    return (f"{row['scene']:3d} {row['engine']:8} {row['outcome']:11} field {row['field']:3d} sets {row['sets']:3d}: progress "
            f"{story}, places {places or '-'}, vblank {row['vblank']}{quiet}, {row['seconds']} s")


def same(a: dict, b: dict) -> bool:
    """Whether both engines took the scene the same way, but for what was shown for less than SHORT vblanks."""
    if all(a[k] == b[k] for k in ("outcome", "places", "story")):
        return True
    ends = {a["outcome"], b["outcome"]}
    return "lasting" in a and a["lasting"] == b.get("lasting") and (len(ends) == 1 or ends == {"reached", "moved"})


def report(rows: list[dict], scenes: list[dict], engines: list[str]) -> int:
    by = {(r["scene"], r["engine"]): r for r in rows}
    failed = [r for r in rows if r["outcome"] in FAILED]
    for r in failed:
        print("FAIL " + shown(r))
        for line in r.get("last", ()):
            print("       " + line)
    differ = [s["scene"] for s in scenes
              if all((s["scene"], e) in by for e in ENGINES) and not same(*(by[s["scene"], e] for e in ENGINES))]
    for n in differ:
        for e in ENGINES:
            print("DIFF " + shown(by[n, e]))
    for e in engines:
        kinds: dict[str, int] = {}
        for s in scenes:
            if (s["scene"], e) in by:
                kind = by[s["scene"], e]["outcome"]
                kinds[kind] = kinds.get(kind, 0) + 1
        print(f"  {e:8} {sum(kinds.values())} of {len(scenes)}: " + ", ".join(f"{n} {k}" for k, n in sorted(kinds.items(), key=lambda i: -i[1])))
    print(f"story-scenes: {len(rows)} runs of {len(scenes)} scenes, {len(failed)} failed, {len(differ)} end differently in the two engines")
    return 1 if failed or differ else 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--build", type=Path, default=ROOT / "build/pc/gates-both")
    ap.add_argument("--region", choices=("us", "jp"), default="us")
    ap.add_argument("--engine", action="append", choices=ENGINES, help="only this engine (default: both)")
    ap.add_argument("--scenes", type=numbers, help="only these, as 0-10,42")
    ap.add_argument("--vblanks", type=int, default=9000)
    ap.add_argument("--timeout", type=int, default=900)
    ap.add_argument("--stall", type=int, default=120)
    ap.add_argument("--work", type=Path)
    ap.add_argument("--again", action="store_true", help="forget the results so far")
    ap.add_argument("--report", action="store_true", help="print the results so far, run nothing")
    args = ap.parse_args()
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))  # so that play() ends its game
    build = args.build if args.build.is_absolute() else ROOT / args.build
    work = (args.work or build / f"story-scenes-{args.region}").resolve()
    engines = [e for e in ENGINES if not args.engine or e in args.engine]
    images = [xgrun.disc_image(args.region, n, root=ROOT) for n in (1, 2)]
    if missing := [p for p in images if not p.is_file()]:
        print(f"story-scenes: skipped: no disc image {missing[0].relative_to(ROOT)}")
        return 0
    work.mkdir(parents=True, exist_ok=True)
    results, listed = work / "results.jsonl", work / "scenes.json"
    if args.again:
        results.unlink(missing_ok=True)
        listed.unlink(missing_ok=True)
    command = [str(ROOT / "tools/gpu_lock.sh"), *xgrun.game_command(build)]
    if not listed.exists():
        found = list_scenes(command, args.region, work)
        if not found:
            print(f"story-scenes: the game listed no scene (its messages: {work / 'list/port.log'})")
            return 1
        listed.write_text(json.dumps(found))
    scenes = [s for s in json.loads(listed.read_text()) if args.scenes is None or s["scene"] in args.scenes]
    rows = [json.loads(line) for line in results.read_text().splitlines()] if results.exists() else []
    rows = [r for r in rows if r["engine"] in engines and any(s["scene"] == r["scene"] for s in scenes)]
    done = {(r["scene"], r["engine"]) for r in rows}
    for scene in [] if args.report else scenes:
        for engine in engines:
            if (scene["scene"], engine) in done:
                continue
            row = run_scene(command, args.region, scene, engine, args, work)
            with open(results, "a") as f:
                f.write(json.dumps(row) + "\n")
            rows.append(row)
            print(shown(row), flush=True)
    return report(rows, scenes, engines)


if __name__ == "__main__":
    sys.exit(main())
