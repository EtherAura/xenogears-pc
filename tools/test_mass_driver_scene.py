#!/usr/bin/env python3
"""The mass driver's launch on a player's US Disc 2, played through: Elly's narration (field 617), the
launch on the world map (its scene mode 17), her narration again, then Fei's (field 618).

    tools/test_mass_driver_scene.py BUILD OUTPUT

The world map's scene modes (8 to 18) allocate no sprite arena and still switch its halves every frame, on the
pointer and size the field before them freed. The PC's clear of the half switched to (src/main/shape_transfer.c
clearShapeTransfertTableEntry) ran on that pointer and zeroed the scene's own blocks, a heap block header among
them. The launch's script moves the view as it starts, which frees the ground and loads it again, and the
heap's next walk crashed there: the game stopped as the launch began, in both engines (xg-ux8up). The clear's
own checks are the port test shapetransferarenatest; this is the scene itself.

The run starts in the narration as the story enters it for the launch (XG_FIELD=617 at entrance 2 with disc 2's
file tables, the narration's own flags clear), presses Cross through the text, and quits in Fei's narration.
It passes when the game leaves at its quit vblank with status 0 and the field frames it logged
(XG_SWEEP_LOG) are field 617's, then none for the launch's length, then 617's again, then 618's. The Enhanced
engine also logs the world map's frames: those must be scene mode 17's.

BUILD is a US build of either engine (the Original's xenogears or the Enhanced's xenogears-enhanced). OUTPUT is
a fresh folder for the run's input, log, frames and memory cards. Without the US Disc 2 image in bin/ it says
it skipped (exit 0).

The game runs without taking the Intel GPU lock: tools/tool_tests.py holds it around the whole test (a second
take here would wait for that one for ever). By hand: tools/gpu_lock.sh tools/test_mass_driver_scene.py BUILD
OUTPUT.
"""

from __future__ import annotations

import argparse
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import xgrun  # noqa: E402 (the headless run, the discs, the checks)

NAME = "mass-driver-scene"
FIELD, NEXT_FIELD, ENTRANCE = 617, 618, 2
SCENE_MODE = 17
# Story progress 252 (field variable 0, gameState 0x1930) as field 612 leaves it before this narration; the
# entrance (0x2320); the narration's own flags (variable 0x124, 0x1B78) clear, which is its first visit at this
# entrance: the text of the walk to the control room, then the world map. Elly and Emeralda, as the text has it.
START = {"XG_FIELD": str(FIELD), "XG_PRESET": "disc2", "XG_PARTY": "1,6,255",
         "XG_GAMESTATE": f"0x1930=252,0x2320={ENTRANCE},0x1B78:2=0"}
QUIT = 9200      # field 618 starts near vblank 8770 with the CD at 8x
LAUNCH = 2000    # the launch on the world map lasts some 5200 vblanks: no field frame for at least this long
GAP = 120        # field frames further apart than this are two visits (a field frame lasts 2 to 4 vblanks)
CROSS = 0x0040
TIMEOUT = 1200
# The host's XG_ variables that reach the run; no other (a caller's XG_SETTINGS or XG_ENGINE must not).
KEEP_ENV = ("XG_VK_DEVICE", "XG_YIELD_JOBS")


def visits(log: Path) -> tuple[list[tuple[int, int, int]], set[int]]:
    """The run's visits to fields, (field, first vblank, last vblank) in order, from the sweep log's F lines
    ("F <vblank> <frame> <field> ..."), and the world map modes its W lines name ("W <vblank> <frame> <tick>
    <mode> ...": the Enhanced engine's)."""
    out: list[tuple[int, int, int]] = []
    modes: set[int] = set()
    for line in log.read_text(errors="replace").splitlines():
        part = line.split()
        if len(part) >= 5 and part[0] == "W":
            modes.add(int(part[4]))
        if len(part) < 4 or part[0] != "F":
            continue
        vblank, field = int(part[1]), int(part[3])
        if out and out[-1][0] == field and vblank - out[-1][2] <= GAP:
            out[-1] = (field, out[-1][1], vblank)
        else:
            out.append((field, vblank, vblank))
    return out, modes


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("build", type=Path, help="a US build's folder")
    ap.add_argument("output", type=Path, help="a fresh folder for the run")
    args = ap.parse_args()
    build, out = args.build.resolve(), args.output.resolve()
    image = xgrun.disc_image("us", 2)
    if not image.exists():
        print(f"{NAME}: skipped: no {image.relative_to(ROOT)}")
        return 0
    exe = xgrun.game_executable(build)
    if not exe.exists():
        print(f"{NAME}: no game in {build}", file=sys.stderr)
        return 2
    out.mkdir(parents=True, exist_ok=False)
    (out / "cards").mkdir()
    pad = out / "cross.pad"
    pad.write_text("0 0000\n" + "".join(f"{v} {CROSS:04x}\n{v + 4} 0000\n" for v in range(120, QUIT, 10)),
                   encoding="ascii")
    sweep = out / "sweep.txt"
    env = xgrun.game_env(out, QUIT, keep=KEEP_ENV, XG_PAD_SCRIPT=str(pad), XG_SWEEP_LOG=str(sweep),
                         XG_CD_SPEED="8", XG_BIOS="none", XG_CARD1="none", XG_CARD2="none", XG_REWIND="0",
                         XG_PACK_DIR="none", **START)
    with open(out / "port.log", "w") as log:
        try:
            status: int | str = subprocess.run(
                [*xgrun.game_command(build), str(image)], env=env, cwd=out,
                stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT, timeout=TIMEOUT).returncode
        except subprocess.TimeoutExpired:
            status = "timeout"

    check = xgrun.Checks()
    tail = "\n".join((out / "port.log").read_text(errors="replace").splitlines()[-4:])
    check(status == 0, f"{exe.name} plays through the launch and quits at vblank {QUIT} (status {status})", tail)
    seen, modes = visits(sweep) if sweep.exists() else ([], set())
    said = ", ".join(f"{f} ({a}-{b})" for f, a, b in seen) or "none"
    order = [f for f, _, _ in seen]
    check(order == [FIELD, FIELD, NEXT_FIELD],
          f"field frames: {FIELD}, {FIELD} again, then {NEXT_FIELD}", f"visits: {said}")
    if order[:2] == [FIELD, FIELD]:
        away = seen[1][1] - seen[0][2]
        check(away >= LAUNCH, f"the launch between them, off the field for {away} vblanks (at least {LAUNCH})")
    if modes:
        check(modes == {SCENE_MODE}, f"the world map's frames are scene mode {SCENE_MODE}'s",
              f"modes: {sorted(modes)}")
    print(f"{NAME}: {'FAILED: ' + '; '.join(check.failures) if check.failures else 'ok'} ({out})")
    return 1 if check.failures else 0


if __name__ == "__main__":
    sys.exit(main())
