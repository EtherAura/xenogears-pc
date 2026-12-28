#!/usr/bin/env python3
"""The executable a release hands out, started: one xenogears with both engines (port/CMakeLists.txt
XG_ENGINE=both) runs the engine it is asked for. The gates link it; this plays it.

    tools/check_both_engines.py [--build build/pc/gates-both] [--vblanks 300] [--work DIR]

Each case starts the executable headless on the build's Disc 1 image (offscreen video, dummy audio, no
settings, memory cards of its own, the stepped clock), saves a state partway (XG_STATE_SAVE) and quits at
--vblanks (XG_QUIT_AT). The state's header names the engine that wrote it (tools/state_corpus.py
slot_engine), which is the engine that ran:

    original   XG_ENGINE=original: the Original's entry keeps it
    enhanced   XG_ENGINE=enhanced: the Original's entry passes the run to the Enhanced's
               (port/src/launcher/engines.c, ENGINE_PASS)
    default    no XG_ENGINE and no settings: the Original

A case passes when the game exits 0 at its quit vblank and the state is that engine's. For an executable
with both releases (XG_BOTH_RELEASES), the three cases run on US Disc 1 and again on JP Disc 1. The part
that keeps the run must also identify the expected disc in the log. If only one image is present the
summary names the disc left out. With no image the check skips (exit 0).

Each run holds the GPU lock (tools/gpu_lock.sh) and uses the Vulkan device XG_VK_DEVICE names (default 1,
as the state tools' runs). Logs, states and cards stay in --work (default <build>/both-engines), in a
folder per case under us/ and jp/ for both releases, directly under --work for one. The check prints a line
per case and a summary starting "both-engines:". It exits 1 if any run fails, 0 if all pass.
"""

from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import state_corpus as cs  # noqa: E402 (the build's engines and releases, slot_engine)
import xgrun  # noqa: E402 (the headless run, the discs)

# name, XG_ENGINE (None: unset), the engine expected to run
CASES = (
    ("original", "original", "original"),
    ("enhanced", "enhanced", "enhanced"),
    ("default", None, "original"),
)
# Only the part that keeps the run prints this line (port/src/cd/setup.c, cdSetupFirst).
DISC_SETUP = {"us": "disc setup: US Disc 1 (SLUS_006.64)", "jp": "disc setup: JP Disc 1 (SLPS_011.60)"}
MAGIC = b"XGSTATE\0"  # a save state's first bytes (port/src/system/statefile.c)
# The host's XG_ variables that reach a run; no other (a caller's XG_ENGINE or XG_SETTINGS must not).
KEEP_ENV = ("XG_VK_DEVICE", "XG_YIELD_JOBS")


def run_case(exe: Path, image: Path, folder: Path, engine: str | None, quit_at: int, timeout: int) -> tuple[int | str, Path]:
    """One headless run of exe in folder; its exit status (or a word) and the state it was asked to save."""
    shutil.rmtree(folder, ignore_errors=True)
    (folder / "cards").mkdir(parents=True)
    state = folder / "state.xgs"
    env = xgrun.game_env(folder, quit_at, keep=KEEP_ENV, XG_STATE_SAVE=f"{quit_at - 60}:{state}")
    if engine is not None:
        env["XG_ENGINE"] = engine
    with open(folder / "port.log", "w") as log:
        try:
            p = subprocess.run([str(ROOT / "tools/gpu_lock.sh"), str(exe), str(image)], env=env, cwd=folder,
                               stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT, timeout=timeout)
            return p.returncode, state
        except subprocess.TimeoutExpired:
            return "timeout", state
        except OSError as error:
            log.write(f"check_both_engines: cannot run {exe}: {error}\n")
            return 127, state


def judge(status: int | str, state: Path, log: Path, expect: str, quit_at: int,
          region: str | None = None) -> str | None:
    """What is wrong with a run, or None."""
    text = log.read_text(errors="replace") if log.exists() else ""
    lines = [x for x in text.splitlines() if x.strip()]
    last = lines[-1][:160] if lines else "(no output)"
    if status == "timeout":
        return f"still running at the timeout ({last})"
    if status != 0:
        return f"exit {status} ({last})"
    if f"quit at: vblank {quit_at} " not in text:
        return f"did not play to vblank {quit_at} and quit there ({last})"
    if not state.is_file():
        return f"no save state written ({state.name})"
    with open(state, "rb") as f:
        if f.read(len(MAGIC)) != MAGIC:
            return f"{state.name} is not a save state"
    ran = cs.slot_engine(state)
    if ran != expect:
        return f"the {ran} engine ran, not the {expect}"
    if region is not None:
        expected = DISC_SETUP[region]
        discs = [line for line in lines if line.startswith(("disc setup: US Disc ", "disc setup: JP Disc "))]
        if not discs:
            return f"missing '{expected}'"
        for line in discs:
            if not line.startswith(expected):
                return f"expected '{expected}', got '{line}'"
    return None


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", type=Path, default=ROOT / "build/pc/gates-both",
                    help="a build folder configured with -DXG_ENGINE=both, its xenogears built")
    ap.add_argument("--vblanks", type=int, default=300, help="the vblank each run quits at (XG_QUIT_AT)")
    ap.add_argument("--work", type=Path, help="the runs' folder (default <build>/both-engines)")
    ap.add_argument("--timeout", type=int, default=300, help="seconds a run may take")
    args = ap.parse_args()
    if args.vblanks < 120:
        ap.error("--vblanks: at least 120 (the state is saved 60 vblanks before the end)")

    build = args.build if args.build.is_absolute() else Path.cwd() / args.build
    if cs.cache_value(build, "XG_ENGINE") != "both":
        print(f"both-engines: FAIL: {build} is not a build configured with -DXG_ENGINE=both")
        return 1
    exe = build / "xenogears"
    if not exe.is_file() or not cs.holds_both(exe):
        print(f"both-engines: FAIL: no executable with both engines in {build} (cmake --build {build} --target xenogears)")
        return 1
    four_part = cs.holds_both_releases(exe)
    regions = ("us", "jp") if four_part else (cs.cache_region(build) or "us",)
    work = args.work.resolve() if args.work is not None else build / "both-engines"

    failed = 0
    played, missing = [], []
    for region in regions:
        image = xgrun.disc_image(region, 1, root=ROOT)
        disc = f"{region.upper()} Disc 1"
        if not image.is_file():
            if not four_part:
                print(f"both-engines: skipped: no disc image {image.relative_to(ROOT)}")
                return 0
            missing.append(disc)
            continue
        played.append(disc)
        base = work / region if four_part else work
        label = f"{disc} " if four_part else ""
        for name, engine, expect in CASES:
            folder = base / name
            status, state = run_case(exe, image, folder, engine, args.vblanks, args.timeout)
            why = judge(status, state, folder / "port.log", expect, args.vblanks, region if four_part else None)
            setting = f"XG_ENGINE={engine}" if engine else "no XG_ENGINE"
            if why is None:
                print(f"  ok    {label}{name:9} {setting}: the {expect} engine ran to vblank {args.vblanks}")
            else:
                failed += 1
                print(f"  FAIL  {label}{name:9} {setting}: {why} (log: {folder / 'port.log'})")
    if not played:
        print(f"both-engines: skipped: no disc image for {' or '.join(missing)}")
        return 0
    runs = len(played) * len(CASES)
    discs = f" on {' and '.join(played)}" if four_part else ""
    note = f", {missing[0]} not played (no image)" if missing else ""
    where = build.relative_to(ROOT) if build.is_relative_to(ROOT) else build
    if failed:
        print(f"both-engines: FAIL: {failed} of {runs} runs of {where}/xenogears{discs} went wrong{note}")
        return 1
    print(f"both-engines: {where}/xenogears ran each engine it was asked for{discs} "
          f"({runs} runs of {args.vblanks} vblanks){note}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
