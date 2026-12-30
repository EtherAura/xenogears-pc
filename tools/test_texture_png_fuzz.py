#!/usr/bin/env python3
"""The texture pack's PNG loading under ASan and UBSan (xg-jr5): texturePackReadPng
and the private decodeImage/decodeBeetle of port/src/gpu/texture_pack.c, with their
size caps and both decoders they choose between (pngfast.c's stored-deflate
readers and SDL3's SDL_LoadPNG_IO). CPU only, headless.

    python tools/test_texture_png_fuzz.py --ver us|jp [--seed N] [--iterations N]
    python tools/test_texture_png_fuzz.py --ver us --control KIND        (one negative control)
    python tools/test_texture_png_fuzz.py --ver us --replay FILE [--size WxH]
    python tools/test_texture_png_fuzz.py --ver us --pack-ini-directed   (the packs' text readers only, xg-pj28)

--pack-ini-directed runs no PNG campaign: it reads the texture pack's pack.ini, rooms.txt and
animated.txt (then animStillKey on every shape accepted), the sprite pack's poses/<key>.pose with its
index map, and the sprite pack's pack.ini, through texture_pack.c's own readers: fixed cases whose
parsed results are asserted, then all but the first over fixtures mutated from a fixed seed.
It is the one mode that keeps detect_leaks from an inherited ASAN_OPTIONS (where
LeakSanitizer cannot run: ASAN_OPTIONS=detect_leaks=0); every other option is still replaced.

1. Compiles port/src/gpu/test/texturepngfuzz.c, which includes the real
   texture_pack.c, and links it with the real texture.c, vram.c,
   texture_beetle.c, texture_beetle_find.c, texture_dump.c, pngfast.c,
   settings.c, engine.c and cputime.c (the texture-pack tests' set in
   port/src/gpu/gpu.cmake) and the host SDL3, by the host C compiler with -fsanitize=address,undefined
   -fno-sanitize-recover=all, in a temporary directory under TMPDIR (removed
   afterwards). -Wl,--wrap counts (and forwards) SDL_IOFromFile, SDL_CloseIO,
   SDL_LoadPNG_IO, pngDecodeStored and pngDecodeStoredGray, so each case
   proves which decoder the caller reached. Directed cases, then a fixed-seed
   mutation campaign.
2. Negative controls: the harness built with TEXTUREPNGFUZZ_CONTROL (a read
   past decodeImage's RGBA, a signed overflow, an abort, a failing
   expectation, decodeImage's RGBA never freed, a hang, and the SDL surface
   never destroyed) must each be rejected by the same checks.

The host SDL3 is the system's shared library, not built here: its internal
memory accesses are not instrumented (the driver says whether the library
file carries ASan symbols), so the sanitizers prove our caller and the
harness, and only see SDL's heap blocks through the interposed malloc (leaks,
frees). A run fails on a compiler error, a missing sanitizer runtime, a
timeout, a signal, a sanitizer report, a failed expectation, a missing PASS
line or SDL flags that would hide signed overflow. When a sanitizer stops the
real run, the input is kept in work/texturepngfuzz/. The texture pack is
shared PC code: --ver picks the VERSION_US or VERSION_JP build as the port's
CMake does; both run the same parser, no game engine. Exit 0 when all held.
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import test_pngfast_fuzz as pngfast  # its sanitizer environment, compiler lookup and SDL flag filter

ROOT = pngfast.ROOT
SRC = ROOT / "port/src"
HARNESS = SRC / "gpu/test/texturepngfuzz.c"
SOURCES = [SRC / "gpu" / n for n in ("texture.c", "vram.c", "texture_beetle.c", "texture_beetle_find.c",
                                     "texture_dump.c", "pngfast.c")] + \
          [SRC / "system" / n for n in ("settings.c", "engine.c", "cputime.c")]
REPRO_DIR = ROOT / "work/texturepngfuzz"
WRAPPED = ["SDL_IOFromFile", "SDL_CloseIO", "SDL_LoadPNG_IO", "pngDecodeStored", "pngDecodeStoredGray"]

SEED = 0x6A7235  # "jr5"
ITERATIONS = 20000
TIMEOUT = 900  # seconds for the real run
CONTROL_TIMEOUT = 60
HANG_TIMEOUT = 3
HANG_MARKER = "texturepngfuzz: hang control entered"
COMPILE_TIMEOUT = 300
MEMORY = "hard_rss_limit_mb=3072:max_allocation_size_mb=512"  # the largest case allocates about 200 MB

CONTROLS = {
    "asan-overread": (1, "sanitizer report"),
    "ubsan-overflow": (2, "sanitizer report"),
    "abort": (3, "signal"),
    "expectation": (4, "exit"),
    "leak": (5, "sanitizer report"),
    "hang": (6, "timeout"),
    "surface-leak": (7, "sanitizer report"),
}
HIDING = ("-fno-strict-overflow", "-fwrapv", "-fno-sanitize=", "-fsanitize-recover", "-ftrapv")


def inherited_detect_leaks() -> str | None:
    """detect_leaks from the inherited ASAN_OPTIONS (its last value; the runtime splits on ':', ',' and
    whitespace), or None when it is not set there."""
    value = None
    for item in os.environ.get("ASAN_OPTIONS", "").replace(",", ":").replace(" ", ":").split(":"):
        key, eq, val = item.strip().partition("=")
        if eq and key == "detect_leaks" and val in ("0", "1", "false", "true"):
            value = val
    return value


def env(leaks_from_env: bool = False) -> dict[str, str]:
    """The sanitizer environment. Inherited options are replaced (pngfast.sanitizer_env), except that
    leaks_from_env (--pack-ini-directed only) keeps the inherited ASAN_OPTIONS' detect_leaks: LeakSanitizer
    needs ptrace, which some sandboxes refuse. Every PNG mode and its controls keep detect_leaks=1."""
    e = pngfast.sanitizer_env()
    e["ASAN_OPTIONS"] += ":" + MEMORY
    leaks = inherited_detect_leaks() if leaks_from_env else None
    if leaks is not None:
        e["ASAN_OPTIONS"] += ":detect_leaks=" + leaks  # the runtime takes a flag's last value
    return e


def common_flags(ver: str) -> list[str]:
    cflags, _ = pngfast.sdl_flags()
    # VERSION_<ver>, and no PLATFORM_PC: neither these files nor their headers test it (port/src/gpu/gpu.cmake's
    # texturepacktest, an xg_port_test, defines it, as every port test does)
    return ["-std=gnu11", "-O1", "-g", *pngfast.SANITIZE, "-Wall", "-Wextra", f"-DVERSION_{ver.upper()}",
            "-I", str(SRC), *cflags]


def compile_cmd(cmd: list[str]) -> tuple[bool, str]:
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=COMPILE_TIMEOUT)
    except subprocess.TimeoutExpired:
        return False, "compiler timed out"
    if r.returncode != 0:
        return False, f"compiler failed (exit {r.returncode}):\n{r.stderr[-4000:]}"
    return True, r.stderr


def objects(cc: str, tmp: Path, ver: str) -> tuple[list[Path] | None, str, list[str]]:
    """The linked production sources, compiled once."""
    out, warnings, cmd = [], "", []
    for src in SOURCES:
        obj = tmp / (src.stem + ".o")
        cmd = [cc, *common_flags(ver), "-c", str(src), "-o", str(obj)]
        ok, msg = compile_cmd(cmd)
        if not ok or not obj.exists():
            return None, f"{src.name}: {msg}", cmd
        warnings += msg
        out.append(obj)
    return out, warnings, cmd


def link(cc: str, objs: list[Path], out: Path, ver: str, control: int = 0) -> tuple[bool, str, list[str]]:
    _, libs = pngfast.sdl_flags()
    cmd = [cc, *common_flags(ver), f"-DTEXTUREPNGFUZZ_CONTROL={control}", str(HARNESS), *map(str, objs),
           "-Wl,--wrap=" + ",--wrap=".join(WRAPPED), "-o", str(out), *libs]
    if any(f.startswith(HIDING) for f in cmd):
        return False, "a flag that hides sanitizer findings: " + " ".join(f for f in cmd if f.startswith(HIDING)), cmd
    ok, msg = compile_cmd(cmd)
    if ok and not out.exists():
        return False, "no binary", cmd
    return ok, msg, cmd


def run(binary: Path, args: list[str], timeout: int, leaks_from_env: bool = False) -> tuple[str | None, str, str]:
    """(None when it held, else why; stdout; stderr)."""
    try:
        r = subprocess.run([str(binary), *args], capture_output=True, text=True, timeout=timeout,
                           env=env(leaks_from_env), stdin=subprocess.DEVNULL)
    except subprocess.TimeoutExpired as e:
        out = e.stdout.decode(errors="replace") if isinstance(e.stdout, bytes) else (e.stdout or "")
        err = e.stderr.decode(errors="replace") if isinstance(e.stderr, bytes) else (e.stderr or "")
        return f"timeout after {timeout} s", out, err
    if any(mark in r.stderr for mark in pngfast.SANITIZER_MARKS):
        return f"sanitizer report (exit {r.returncode})", r.stdout, r.stderr
    if r.returncode < 0:
        return f"signal {-r.returncode}", r.stdout, r.stderr
    if r.returncode != 0:
        return f"exit {r.returncode}", r.stdout, r.stderr
    if not any(line.strip() == "texturepngfuzz: PASS" for line in r.stdout.splitlines()):
        return "no PASS line", r.stdout, r.stderr
    if "FAIL" in r.stderr:
        return "FAIL lines on stderr", r.stdout, r.stderr
    return None, r.stdout, r.stderr


def run_control(name: str, binary: Path, args: list[str]) -> tuple[str | None, str]:
    why, _, err = run(binary, args, HANG_TIMEOUT if name == "hang" else CONTROL_TIMEOUT)
    if name == "hang" and why and why.startswith("timeout") and HANG_MARKER not in err.splitlines():
        return "timed out before the hang control entered its loop", err
    return why, err


def rel(text: str, tmp: Path) -> str:
    return text.replace(str(tmp), "$TMP").replace(str(ROOT) + "/", "")


def sdl_report(out: str) -> None:
    """Whether the SDL3 library the harness loaded carries sanitizer instrumentation."""
    path = next((line.split("file ", 1)[1].strip() for line in out.splitlines() if "SDL library file" in line), None)
    if path is None or not Path(path).is_file():
        print("SDL3: library file not found; its instrumentation is unknown (NOT proved)")
        return
    data = Path(path).read_bytes()
    instrumented = b"__asan_init" in data or b"__ubsan_handle" in data
    print(f"SDL3: {Path(path).name}, {'carries' if instrumented else 'no'} sanitizer symbols"
          + ("" if instrumented else ": SDL_LoadPNG_IO's internal accesses are NOT covered by the sanitizers; "
             "the caller's behaviour is asserted and SDL's heap blocks are seen through malloc"))


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ver", required=True, choices=["us", "jp"])
    ap.add_argument("--seed", type=lambda s: int(s, 0), default=SEED)
    ap.add_argument("--iterations", type=int, default=ITERATIONS)
    ap.add_argument("--control", choices=sorted(CONTROLS), help="build and run one negative control only")
    ap.add_argument("--replay", type=Path, help="one file through the three entry points")
    ap.add_argument("--size", default="4x4", help="the texture size for --replay (WxH)")
    ap.add_argument("--pack-ini-directed", action="store_true",
                    help="only the packs' text readers (xg-pj28), in an empty directory: pack.ini, rooms.txt, "
                         "animated.txt, .pose and the sprite pack's pack.ini, each absent, valid and damaged, then "
                         "all but the first mutated from a fixed seed; keeps an inherited ASAN_OPTIONS detect_leaks")
    args = ap.parse_args()
    if args.pack_ini_directed and (args.control or args.replay):
        print("FAIL  --pack-ini-directed runs alone (no --control or --replay)")
        return 2
    if not (ROOT / "config" / args.ver).is_dir():
        print(f"FAIL  no config/{args.ver}: not a version of this repository")
        return 2
    if not 1 <= args.iterations <= 200000:
        print("FAIL  --iterations must be 1 to 200000")
        return 2
    cc = pngfast.compiler()
    if cc is None:
        print("FAIL  no C compiler (CC, cc, gcc, clang)")
        return 2
    pc = shutil.which("pkg-config")
    if pc:
        raw = subprocess.run([pc, "--cflags", "sdl3"], capture_output=True, text=True, timeout=30).stdout.split()
        dropped = [f for f in raw if not f.startswith(("-I", "-D"))]
        print("SDL3 pkg-config --cflags: " + (" ".join(raw) or "(none)") + "; dropped: " + (" ".join(dropped) or "(none)"))
    else:
        print("SDL3: no pkg-config; -lSDL3 and the default include path")
    base = os.environ.get("TMPDIR") or None
    failures = 0
    with tempfile.TemporaryDirectory(prefix="texturepngfuzz-", dir=base) as tmpname:
        tmp = Path(tmpname)
        cases = tmp / "cases"
        cases.mkdir()
        objs, msg, cmd = objects(cc, tmp, args.ver)
        if objs is None:
            print(f"FAIL  build: {msg}")
            return 1
        print("compiled: " + rel(" ".join(cmd), tmp) + "  (and likewise " +
              ", ".join(s.name for s in SOURCES[:-1]) + ")")
        if args.control:
            print(f"NEGATIVE CONTROL {args.control} (deliberately broken harness; the checks must reject it)")
            number, want = CONTROLS[args.control]
            ok, msg, _ = link(cc, objs, tmp / "control", args.ver, number)
            if not ok:
                print(f"FAIL  {msg}")
                return 2
            why, err = run_control(args.control, tmp / "control",
                                   [str(args.seed), "10", str(cases), str(tmp / "c.png")])
            print(pngfast.tail(err, 20))
            print(f"REJECTED  {why}" if why and why.startswith(want) else
                  f"FAIL  wanted {want}, got: {why or 'PASSED'}")
            return 1
        binary = tmp / "texturepngfuzz"
        ok, msg, cmd = link(cc, objs, binary, args.ver)
        if not ok:
            print(f"FAIL  build: {msg}")
            return 1
        print("linked: " + rel(" ".join(cmd), tmp))
        if msg.strip():
            print("compiler warnings:\n" + rel(pngfast.tail(msg, 20), tmp))
        if args.pack_ini_directed:
            scratch = tmp / "packini"
            scratch.mkdir()
            leaks = inherited_detect_leaks()
            print("pack.ini directed: ASAN_OPTIONS detect_leaks="
                  + (f"{leaks} (inherited)" if leaks is not None else "1 (default)")
                  + ("; leaks are NOT checked by this run" if leaks in ("0", "false") else ""))
            why, out, err = run(binary, ["pack-ini", str(scratch)], CONTROL_TIMEOUT, leaks_from_env=True)
            print(out.strip())
            marker = f"texturepngfuzz: pack.ini directed PASS ({args.ver.upper()})"
            if why is None and marker not in out.splitlines():
                why = f"no '{marker}' line"
            if why:
                print(rel(pngfast.tail(err, 40), tmp))
                print(f"FAIL  pack.ini directed ({args.ver}): {why}")
                return 1
            print(f"ok    pack.ini directed ({args.ver}): ASan+UBSan clean, success marker, exit 0")
            return 0
        print(f"limits: ASAN_OPTIONS {MEMORY}; run {TIMEOUT} s, controls {CONTROL_TIMEOUT} s (hang {HANG_TIMEOUT} s); "
              f"campaign inputs at most 65536 bytes")
        if args.replay:
            w, _, h = args.size.partition("x")
            why, out, err = run(binary, ["replay", str(args.replay.resolve()), str(cases), w, h], TIMEOUT)
            print(out.strip())
            if why:
                print(pngfast.tail(err, 40))
                print(f"FAIL  replay: {why}")
                return 1
            return 0
        repro = tmp / "repro.png"
        start = time.monotonic()
        why, out, err = run(binary, [str(args.seed), str(args.iterations), str(cases), str(repro)], TIMEOUT)
        print(out.strip())
        sdl_report(out)
        if why:
            failures += 1
            print(pngfast.tail(err, 60))
            print(f"FAIL  harness ({args.ver}): {why}")
            if repro.exists():
                REPRO_DIR.mkdir(parents=True, exist_ok=True)
                kept = REPRO_DIR / f"{args.ver}-seed{args.seed:x}.png"
                shutil.copyfile(repro, kept)
                print(f"      reproducer: {kept.relative_to(ROOT)}"
                      f"  (python tools/test_texture_png_fuzz.py --ver {args.ver} --replay {kept.relative_to(ROOT)})")
        else:
            print(f"ok    harness ({args.ver}): ASan+UBSan clean, seed 0x{args.seed:x}, {args.iterations} iterations, "
                  f"{time.monotonic() - start:.1f} s")
        print("negative controls (deliberately broken harness builds; each must be rejected):")
        for name, (number, want) in CONTROLS.items():
            binary = tmp / f"control-{name}"
            ok, msg, _ = link(cc, objs, binary, args.ver, number)
            if not ok:
                failures += 1
                print(f"FAIL  control {name}: did not build (a build failure is not a detection): {msg}")
                continue
            why, err = run_control(name, binary, [str(args.seed), "10", str(cases), str(tmp / f"control-{name}.png")])
            said = next((line.strip() for line in err.splitlines()
                         if "runtime error" in line or "ERROR:" in line or line.startswith("FAIL")), "")
            if why is not None and why.startswith(want):
                print(f"ok    control {name}: rejected ({why}{'; ' + rel(said, tmp) if said else ''})")
            else:
                failures += 1
                print(f"FAIL  control {name}: wanted {want}, got: {why or 'PASSED'}\n{pngfast.tail(err, 8)}")
    print("texturepngfuzz: " + ("FAIL" if failures else "PASS") + f" ({args.ver})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
