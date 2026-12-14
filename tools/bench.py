#!/usr/bin/env python3
"""Benchmark the port: scripted scenes in real time, CPU and GPU time per vblank (docs/ENGINE_PLAN.md).

    python tools/bench.py                                   # both engines, US, the default scenes, 1x/4x/12x
    python tools/bench.py --build build/pc/release --device NVIDIA --upscale 1,4,12
    python tools/bench.py --jp --build build/pc/release-jp --build build/pc/enhanced-jp
    python tools/bench.py --scene f13 --scene b3:0:1 --vblanks 900 --device Intel --env XG_ASPECT=16:9
    python tools/bench.py --scene lahan18 --upscale 4 --warmup 700 --env XG_ASPECT=16:9 --env XG_CLOCK=step
    python tools/bench.py --scene lahan18 --upscale 10,12 --warmup 700 --wait-quiet 5
    python tools/bench.py --window                          # on the desktop (a real window), not headless
    python tools/bench.py --pin 2 --spin 3                  # a steady clock: game on CPU 2, a spinner on its sibling

The game thread sleeps most of every vblank (vsync_idle), so a powersave
governor runs it at a low clock after each wake-up: the CPU buckets, the SPU's
above all, come out two to four times larger than at full clock and vary from
vblank to vblank (xg-hbc.9: 0.4 vs 1.6 ms, 1.3 GHz vs 4.9 GHz measured with
perf stat on an i9-12900K). For A/B comparisons of CPU work, --pin CPU runs the
game under taskset on that CPU and --spin CPU keeps a busy process on another
(the pinned core's sibling thread holds the core at full clock); the numbers
are then the code's, not the governor's.

By default each scene runs on the real clock with XG_CPU_TIMING=1 and
XG_GPU_TIMING=1, headless on the requested Vulkan device. The JSON keeps
the five slowest vblanks in each of warm-up and steady playback under
"slowest", including the CPU timing breakdown for each one. vkcopymax,
vksubmitmax and vkallocmax are the longest host calls recording a rectangle
copy, submitting a frame and allocating an R32 image on the game thread.
vkreusemax, vksyncmax and vkidlemax distinguish the longest wait to reuse
a frame, an explicit fence wait (such as a readback) and a device drain
(including any flush). These maxima overlap the CPU parts and do not
measure GPU execution. "gpu_waits" ranks the five longest steady GPU waits
separately so CPU stalls cannot bury them. When timestamps are enabled,
"gpu_completed" is the work reported during that vblank. Its submissions
can be older, and the pass times do not add to the host wait. The table
uses the steady measurements when available.

On Linux, wait is the game thread's p99 time runnable but waiting for a
CPU. CPU pressure is the percentage of the entire run when at least one
task on the host waited for a CPU (PSI some). A quiet start cannot rule
out a competing build later. Inspect runq on the slow frames themselves.

  wall     mean/worst host milliseconds per vblank (16.71 is the native rate;
           more means the game could not keep up: 1000/mean is the achieved
           vblank rate), the vblanks delivered more than a frame late, and
           the dry audio pushes (audible gaps);
  cpu      the game thread's CPU time per vblank, split: game (the game's
           own code and the virtual PS1), gp0 (GPU command decoding), spans
           (the CPU rasteriser), cache (texture/CLUT cache emulation), spu,
           present, gpuwait, state (save-state/rewind captures), idle;
           runq is time runnable on the CPU. vkuploadmax is wall time
           recording one VRAM upload (including any preemption), with the
           corresponding payload in vkuploadb. Neither measures GPU work.
  gpu      GPU time per vblank from timestamp queries, split by pass kind:
           draw (the exact VRAM), wide, hires/hiwide (the hi-res copy),
           hiutil, copy, present.

The scenes are the oracle's (tools/engine_diff.py: statecheck scenes, fields
"fN", selector battles "bFILE:SCENE[:GEAR]"), with the same pads, so a
benchmark run and an engine_diff run see the same game. Defaults: field 13
(walking), the world map, a Gear battle (file 3, scene 0, attack mashing),
the menu and a movie.

Results: build/bench/<date>-<device>[-jp].json (every run, every number) and
.md (the table), printed too. Two engines or two builds side by side is the
point: pass --build twice.
"""

from __future__ import annotations

import argparse
from contextlib import contextmanager
import datetime as dt
import heapq
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import engine_diff as ed  # noqa: E402
import statecheck as sc  # noqa: E402

DEFAULT_SCENES = ["f13", "worldmap", "b3:0:1", "menu", "movie"]
CPU_LINE = re.compile(r"cpu: (\d+) vblanks, mean/worst ms per vblank:((?: \w+ [\d.]+/[\d.]+)+)")
LATE_LINE = re.compile(r"cpu: vblanks delivered late: (\d+) by more than 1 ms, (\d+) by more than a frame "
                       r"\(worst ([\d.]+) ms\); (-?\d+) dry audio pushes")
GPU_LINE = re.compile(r"gpu time: (\d+) vblanks, mean ([\d.]+) ms, worst ([\d.]+) ms; per kind mean/worst:"
                      r"((?: \w+ [\d.]+/[\d.]+)*)")
PAIRS = re.compile(r" (\w+) ([\d.]+)/([\d.]+)")


def engine_of(executable: Path, log: str) -> str:
    """The running engine after startup redirects. For older builds use the selected executable."""
    active = re.search(r"^engine: active (original|enhanced)$", log, re.M)
    if active:
        return active.group(1)
    return "enhanced" if executable.stem == "xenogears-enhanced" else "original"


def cpu_pressure() -> tuple[float, int] | None:
    """Linux CPU PSI some, as a 10-second average and a cumulative microsecond count."""
    try:
        with open("/proc/pressure/cpu") as f:
            for line in f:
                if line.startswith("some "):
                    fields = dict(item.split("=", 1) for item in line.split()[1:])
                    return float(fields["avg10"]), int(fields["total"])
    except (OSError, KeyError, ValueError):
        pass
    return None


def wait_for_cpu(limit: float | None) -> tuple[float, int] | None:
    sample = cpu_pressure()
    if limit is None:
        return sample
    if sample is not None and sample[0] > limit:
        print(f"CPU pressure {sample[0]:.1f}%, waiting up to 60s for {limit:g}%", file=sys.stderr)
    deadline = time.monotonic() + 60
    while sample is not None and sample[0] > limit:
        if time.monotonic() >= deadline:
            print(f"CPU pressure still {sample[0]:.1f}% after 60s, running under load", file=sys.stderr)
            break
        time.sleep(1)
        sample = cpu_pressure()
    if sample is None:
        print("CPU pressure unavailable, running without waiting", file=sys.stderr)
    return sample


@contextmanager
def spin_cpu(cpu: int | None):
    """Do not keep a core busy between runs, during a quiet wait or after an interruption."""
    if cpu is None:
        yield
        return
    spinner = subprocess.Popen(["taskset", "-c", str(cpu), "sh", "-c", "while :; do :; done"])
    try:
        yield
    finally:
        spinner.kill()
        spinner.wait()


def run_one(build: Path, out: Path, scene: str, jp: bool, upscale: str, device: str, window: bool,
            vblanks: int | None, extra: dict, warmup: int = 180, pin: int | None = None,
            wait_quiet: float | None = None, spin: int | None = None) -> dict:
    spec = ed.scene_spec(scene, vblanks)
    out.mkdir(parents=True, exist_ok=True)
    (out / "cards").mkdir(exist_ok=True)
    ed.write_pad(out, spec)
    region = "jp" if jp else "us"
    other = {"1": "2", "2": "1"}
    m = spec["m"]
    env = dict(os.environ)
    for k in list(env):
        if k.startswith("XG_"):
            del env[k]
    env.update({"SDL_AUDIO_DRIVER": "dummy", "XG_SETTINGS": "none", "XG_BIOS": "none", "XG_QUIT_AT": str(m),
                "XG_CARD_DIR": str(out / "cards"), "XG_VK_DEVICE": device, "XG_UPSCALE": upscale,
                "XG_CPU_TIMING": "1", "XG_GPU_TIMING": "1", "XG_PAD_SCRIPT": str(out / "pad.txt"),
                "XG_INVARIANT_LOG": "invariants.log",
                "XG_DISC2": str(ROOT / sc.DISCS[region + other[spec["disc"]]]), "TMPDIR": str(out)})
    if not window:
        env.update({"XG_HEADLESS": "1", "SDL_VIDEO_DRIVER": "offscreen"})
    env.update(spec["env"])
    env.update(extra)
    exe, game = sc.executable(build)
    before = wait_for_cpu(wait_quiet)
    started = time.monotonic()
    with open(out / "port.log", "w") as log, spin_cpu(spin):
        pinned = ["taskset", "-c", str(pin)] if pin is not None else []
        p = subprocess.run(["timeout", "-s", "INT", "-k", "30", "900", *pinned, *exe, str(ROOT / sc.DISCS[region + spec["disc"]])],
                           env=env, stdout=log, stderr=subprocess.STDOUT, cwd=out)
    seconds = time.monotonic() - started
    after = cpu_pressure()
    text = (out / "port.log").read_text(errors="replace")
    r: dict = {"scene": scene, "build": str(build.relative_to(ROOT)) if build.is_relative_to(ROOT) else str(build),
               "engine": engine_of(game, text), "upscale": upscale, "device": device, "window": window,
               "end_vblank": m, "exit": p.returncode, "seconds": round(seconds, 2)}
    if before is not None and after is not None and after[1] >= before[1] and seconds > 0:
        r["cpu_pressure"] = {"avg10_before": before[0], "avg10_after": after[0],
                             "during": round((after[1] - before[1]) / (seconds * 10_000), 2)}
    c = CPU_LINE.search(text)
    if c:
        r["vblanks"] = int(c.group(1))
        for name, mean, worst in PAIRS.findall(c.group(2)):
            r[f"cpu_{name}_mean"] = float(mean)
            r[f"cpu_{name}_worst"] = float(worst)
        if r.get("cpu_wall_mean"):
            r["vblank_rate"] = round(1000.0 / r["cpu_wall_mean"], 2)
    late = LATE_LINE.search(text)
    if late:
        r["late_1ms"], r["late_frame"], r["late_worst"], r["dry"] = int(late.group(1)), int(late.group(2)), \
            float(late.group(3)), int(late.group(4))
    g = GPU_LINE.search(text)
    if g:
        r["gpu_vblanks"], r["gpu_mean"], r["gpu_worst"] = int(g.group(1)), float(g.group(2)), float(g.group(3))
        for name, mean, worst in PAIRS.findall(g.group(4)):
            r[f"gpu_{name}_mean"] = float(mean)
            r[f"gpu_{name}_worst"] = float(worst)
    dev = re.search(r"vulkan: using ([^,\n]+)", text)
    r["device_name"] = dev.group(1).strip() if dev else ""
    steady(text, r, warmup)
    # The scene's course, from the invariant log (port/src/system/invariants.c): vblanks
    # per screen kind and the game-state hash at the end. Runs of one scene that differ
    # here did not play the same game (a load that took longer in real time, say), and
    # their times are not comparable: the table marks them.
    inv = out / "invariants.log"
    if inv.exists():
        modes: dict[str, int] = {}
        last = ""
        for line in inv.read_text().splitlines():
            t = line.split()
            if len(t) >= 6 and t[0] == "v":
                modes[t[3]] = modes.get(t[3], 0) + 1
                last = t[5]
        r["modes"] = modes
        r["final_gs"] = last
    return r


VB_LINE = re.compile(r"^cpu: vb (\d+) wall ([\d.]+) cpu ([\d.]+) \| (.*?) \| late ([\d.]+) dry (\d+)", re.M)
VB_PART = re.compile(r"(\w+) ([\d.]+)")
GPU_VB = re.compile(r"^gpu time: vb (\d+) ([\d.]+) ms(.*)$", re.M)
GPU_PASS = re.compile(r"(\w+) ([\d.]+)/(\d+)")


def steady(text: str, r: dict, warmup: int) -> None:
    """Per-vblank samples after the warm-up (boot and the first load: a one-time pipeline
    creation on some drivers lands there): mean, 99th percentile and worst of the wall and
    the parts, the late vblanks and the dry pushes in the steady part only."""
    rows = [(int(m.group(1)), float(m.group(2)), float(m.group(3)), m.group(4), float(m.group(5)), int(m.group(6)))
            for m in VB_LINE.finditer(text)]
    if not rows:
        return

    # A scene transition can land before warmup. Keep the timings together
    # so an unrelated maximum (e.g. a fence wait) cannot explain a hitch.
    def sample(row: tuple) -> dict:
        vb, wall, cpu, parts, late, dry = row
        return dict(vblank=vb, wall=wall, cpu=cpu, late=late, dry=dry,
                    parts={k: float(v) for k, v in VB_PART.findall(parts)})

    def slowest(samples: list) -> list[dict]:
        return [sample(x) for x in heapq.nlargest(5, samples, key=lambda x: x[1])]

    before = [x for x in rows if x[0] < warmup]
    rows = [x for x in rows if x[0] >= warmup]
    r["slowest"] = {"warmup": slowest(before), "steady": slowest(rows)}
    if not rows:
        return

    def stats(values: list[float]) -> dict:
        v = sorted(values)
        return {"mean": round(sum(v) / len(v), 3), "p99": round(v[min(len(v) - 1, int(len(v) * 0.99))], 3),
                "worst": round(v[-1], 3)}

    st: dict = {"vblanks": len(rows), "wall": stats([x[1] for x in rows]), "cpu": stats([x[2] for x in rows]),
                "late_1ms": sum(1 for x in rows if x[4] > 1.0), "late_frame": sum(1 for x in rows if x[4] > 16.71),
                "late_worst": max(x[4] for x in rows), "dry": sum(x[5] for x in rows)}
    parts: dict[str, list[float]] = {}
    waits = []
    for x in rows:
        for name, val in VB_PART.findall(x[3]):
            ms = float(val)
            parts.setdefault(name, []).append(ms)
            if name == "gpuwait" and ms > 0:
                waits.append((ms, x))
    for name, vals in parts.items():
        st[name] = stats(vals)
    r["steady"] = st
    peaks = [sample(x) for _, x in heapq.nlargest(5, waits, key=lambda item: item[0])]
    r["gpu_waits"] = peaks
    by_vblank = {x["vblank"]: x for x in peaks}
    gpu = []
    for m in GPU_VB.finditer(text):
        vb = int(m.group(1))
        if vb < warmup:
            continue
        ms = float(m.group(2))
        gpu.append(ms)
        if vb in by_vblank:
            by_vblank[vb]["gpu_completed"] = {
                "ms": ms, "passes": {k: {"ms": float(t), "count": int(n)}
                                      for k, t, n in GPU_PASS.findall(m.group(3))}}
    if gpu:
        r["steady"]["gpu"] = stats(gpu)


def cell(r: dict) -> str:
    """Steady-state numbers (after the warm-up) when the run has them, else the summaries."""
    if r.get("exit") != 0 and "vblanks" not in r:
        return f"exit {r.get('exit')}"
    st = r.get("steady")
    if st:
        wall, game, gpu = st["wall"]["mean"], st.get("game", {}).get("mean"), st.get("gpu", {}).get("mean")
        late, dry, worst = st["late_frame"], st["dry"], st["wall"]["p99"]
    else:
        wall, game, gpu = r.get("cpu_wall_mean"), r.get("cpu_game_mean"), r.get("gpu_mean")
        late, dry, worst = r.get("late_frame"), r.get("dry"), r.get("cpu_wall_worst")
    s = f"{wall:.2f}" if wall is not None else "-"
    if worst is not None:
        s += f" (p99 {worst:.1f})"
    if late:
        s += f" {late} late"
    s += f" / {game:.2f}" if game is not None else " / -"
    s += f" / {gpu:.2f}" if gpu is not None else " / -"
    if dry:
        s += f" dry {dry}"
    if st and "runq" in st and sys.platform.startswith("linux"):
        s += f" CPU runq p99 {st['runq']['p99']:.3f} ms"
    if st and "gpuwait" in st:
        wait = st["gpuwait"]
        s += f" GPU wait p99 {wait['p99']:.3f} ms max {wait['worst']:.3f} ms"
        if r.get("gpu_waits"):
            peak = r["gpu_waits"][0]
            s += f" at vb {peak['vblank']}"
            # The global maxima may be from entirely different vblanks.
            parts = peak["parts"]
            kind = max(("reuse", "sync", "idle"), key=lambda k: parts.get(f"vk{k}max", 0))
            ms = parts.get(f"vk{kind}max", 0)
            if ms:
                s += f" ({kind} {ms:.3f} ms)"
    if st and "vkuploadmax" in st:
        s += f" upload record max {st['vkuploadmax']['worst']:.3f} ms"
    if "cpu_pressure" in r:
        s += f" CPU pressure {r['cpu_pressure']['during']:.1f}%"
    if r.get("course_differs"):
        s += " [other course]"
    return s


def course_marks(results: list[dict]) -> None:
    """Mark the runs of a scene whose course differs from the scene's first run."""
    first: dict[str, dict] = {}
    for r in results:
        ref = first.setdefault(r["scene"], r)
        r["course_differs"] = bool(ref.get("modes") and (r.get("modes") != ref.get("modes") or
                                                        r.get("final_gs") != ref.get("final_gs")))


def table(results: list[dict], builds: list[str]) -> str:
    course_marks(results)
    scenes = list(dict.fromkeys(r["scene"] for r in results))
    scales = list(dict.fromkeys(r["upscale"] for r in results))
    lines = ["Steady measurements show wall ms per vblank (99th percentile) [vblanks more than a "
             "frame late] / game CPU ms / GPU ms. Native playback takes 16.71 ms per vblank. "
             "CPU runq is the game thread's runnable delay. GPU wait is host time waiting on the device. "
             "CPU pressure covers the host over the whole run. "
             "[other course] marks a different screen timeline or final game state.",
             "",
             "| scene | upscale | " + " | ".join(builds) + " |", "|---|---|" + "---|" * len(builds)]
    for scene in scenes:
        for scale in scales:
            row = [scene, scale]
            for b in builds:
                r = next((x for x in results if x["scene"] == scene and x["upscale"] == scale and x["build"] == b), None)
                row.append(cell(r) if r else "-")
            lines.append("| " + " | ".join(row) + " |")
    return "\n".join(lines)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", action="append", default=[], help="a build directory (default: release and enhanced)")
    ap.add_argument("--scene", action="append", default=[], help=f"default: {' '.join(DEFAULT_SCENES)}")
    ap.add_argument("--upscale", default="1,4,12", help="comma-separated upscale factors (1, 2..12, auto)")
    ap.add_argument("--device", default="NVIDIA", help="XG_VK_DEVICE: a number or part of the device's name")
    ap.add_argument("--vblanks", type=int, help="end every scene at this vblank instead of its default")
    ap.add_argument("--warmup", type=int, default=180, help="vblanks left out of the steady-state numbers (boot)")
    ap.add_argument("--jp", action="store_true")
    ap.add_argument("--window", action="store_true", help="a real window on the desktop instead of headless")
    ap.add_argument("--out", default="build/bench")
    ap.add_argument("--tag", default="", help="added to the result file names")
    ap.add_argument("--env", action="append", default=[], metavar="KEY=VALUE", help="for every run")
    ap.add_argument("--pin", type=int, metavar="CPU", help="run the game on this CPU (taskset)")
    ap.add_argument("--spin", type=int, metavar="CPU", help="keep a busy process on this CPU during the runs (a steady clock)")
    ap.add_argument("--wait-quiet", type=float, metavar="PERCENT",
                    help="wait up to 60s per run for Linux CPU pressure (10s average) to fall to this percentage")
    args = ap.parse_args()
    if args.wait_quiet is not None and not 0 <= args.wait_quiet <= 100:
        ap.error("--wait-quiet must be between 0 and 100")
    builds = [ROOT / b if not Path(b).is_absolute() else Path(b) for b in (args.build or ["build/pc/release", "build/pc/enhanced"])]
    scenes = args.scene or DEFAULT_SCENES
    scales = [s.strip() for s in args.upscale.split(",") if s.strip()]
    extra = dict(e.split("=", 1) for e in args.env)
    out = ROOT / args.out if not Path(args.out).is_absolute() else Path(args.out)
    stamp = dt.datetime.now().strftime("%Y-%m-%d-%H%M")
    name = f"{stamp}-{re.sub(r'[^A-Za-z0-9]+', '', args.device)}{'-jp' if args.jp else ''}{('-' + args.tag) if args.tag else ''}"
    results: list[dict] = []
    for scene in scenes:
        for scale in scales:
            for b in builds:
                run_dir = out / name / f"{scene}-{scale}x-{b.name}"
                r = run_one(b, run_dir, scene, args.jp, scale, args.device, args.window, args.vblanks, extra,
                            args.warmup, args.pin, args.wait_quiet, args.spin)
                results.append(r)
                print(f"{scene:9} {scale:>4}x {b.name:14} {cell(r)}  ({r['seconds']} s)", flush=True)
                (out / f"{name}.json").parent.mkdir(parents=True, exist_ok=True)
                (out / f"{name}.json").write_text(json.dumps({"date": stamp, "device": args.device,
                                                               "device_name": r.get("device_name", ""),
                                                               "jp": args.jp, "window": args.window, "env": extra, "pin": args.pin, "spin": args.spin,
                                                               "wait_quiet": args.wait_quiet, "runs": results}, indent=1) + "\n")
    build_names = [str(b.relative_to(ROOT)) if b.is_relative_to(ROOT) else str(b) for b in builds]
    md = f"# Benchmark {stamp}, device {args.device} ({results[0].get('device_name', '') if results else ''})" \
         f"{', JP' if args.jp else ''}{', window' if args.window else ', headless'}\n\n" + table(results, build_names) + "\n"
    (out / f"{name}.md").write_text(md)
    print("\n" + md)
    print(f"results: {out / name}.json, {out / name}.md")
    return 1 if any(r["exit"] != 0 for r in results) else 0


if __name__ == "__main__":
    sys.exit(main())
