#!/usr/bin/env python3
"""Save states from elsewhere under ASan and UBSan (docs/CANONICAL_STATES.md 20): the state file's readers
(port/src/system/statefile.c), a schema's (stateschema.c, json.c), the conversion and the guard over its result
(stateconvert.c), given what no game wrote. CPU only, no disc, no game engine.

    python tools/test_state_fuzz.py --ver us|jp [--seed N] [--iterations N]
    python tools/test_state_fuzz.py --ver us --control KIND   (one negative control)
    python tools/test_state_fuzz.py --ver us --replay FILE    (one input, as it was kept)

1. Builds port/src/system/test/statefuzz.c with the real sources by the host C compiler, -fsanitize=address,undefined
   -fno-sanitize-recover=all, into a temporary directory under TMPDIR (removed afterwards), and runs it: its seeds,
   then a fixed-seed campaign of changed files, schemas and bodies, some with memory running out half way. The
   build's -D give the readers the harness's fopen and malloc, and the converter smaller limits than a game's
   states need (the same checks, reached sooner).
2. Negative controls: the same program with a deliberate fault each (a read past a buffer, a signed overflow, an
   abort, a failed promise, memory never freed, a hang, a conversion whose result no guard has read, no guard at all)
   must be rejected by the same checks; a control that passes fails the run.

A run fails on a compiler error, a missing sanitizer runtime, a timeout, a signal, a sanitizer report, a failed
promise or a missing PASS line. The input that stopped the real run is kept in work/statefuzz/ (--replay it). --ver
picks the VERSION_US or VERSION_JP build, as the port's CMake does. Exit 0 when everything held. For a long run led by
coverage: statefuzz.c's head (libFuzzer).
"""

from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import test_pngfast_fuzz as pngfast  # its sanitizer environment, compiler lookup and SDL flag filter

ROOT = pngfast.ROOT
SYSTEM = ROOT / "port/src/system"
MONOCYPHER = ROOT / "port/third_party/monocypher"
HARNESS = SYSTEM / "test/statefuzz.c"
SOURCES = [SYSTEM / f"{name}.c" for name in ("statefile", "statecodec", "stateconvert", "stateschema", "json",
                                             "settings", "release")] + [MONOCYPHER / "monocypher.c",
                                                                        MONOCYPHER / "monocypher-ed25519.c"]
REPRO_DIR = ROOT / "work/statefuzz"
# what the readers call in the harness's place of the C library's, and the converter's limits
HOOKS = ["XG_STATE_FUZZ_IO", "fopen=stateFuzzOpen", "malloc=stateFuzzMalloc", "calloc=stateFuzzCalloc",
         "realloc=stateFuzzRealloc", "MAX_MEMORY=(1<<24)", "MAX_BUFFER=(1<<24)", "MAX_BLOCK=(1<<22)"]

SEED = 0x6078  # any
ITERATIONS = 12000
TIMEOUT = 900  # seconds for the real run
CONTROL_TIMEOUT = 60  # ... and for each control ("hang" waits this long)
COMPILE_TIMEOUT = 300

# name: (its number, its iterations, what the checks must report)
CONTROLS = {
    "asan-overread": (1, 10, "sanitizer report"),
    "ubsan-overflow": (2, 10, "sanitizer report"),
    "abort": (3, 10, "signal"),
    "promise": (4, 10, "FAIL line"),
    "leak": (5, 10, "sanitizer report"),
    "hang": (6, 10, "timeout"),
    "unguarded-result": (7, 10, "FAIL line"),
    "no-guard": (8, 2000, "FAIL line"),
}


def build(cc: str, out: Path, ver: str) -> tuple[bool, str]:
    cflags, libs = pngfast.sdl_flags()
    cmd = [cc, "-std=gnu11", "-O1", "-g", *pngfast.SANITIZE, "-Wall", "-Wextra", "-DPLATFORM_PC",
           f"-DVERSION_{ver.upper()}", *(f"-D{h}" for h in HOOKS),
           "-I", str(ROOT / "port/src"), "-I", str(ROOT / "include"),
           "-I", str(MONOCYPHER.parent), "-I", str(MONOCYPHER), *cflags, str(HARNESS), *map(str, SOURCES),
           "-o", str(out), *libs, "-lm"]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=COMPILE_TIMEOUT)
    except subprocess.TimeoutExpired:
        return False, "compiler timed out"
    if r.returncode != 0 or not out.exists():
        return False, f"compiler failed (exit {r.returncode}):\n{r.stderr[-4000:]}"
    return True, r.stderr


def run(binary: Path, args: list[str], timeout: int) -> tuple[str | None, str, str]:
    """(None when it held, else why; stdout; stderr)."""
    env = pngfast.sanitizer_env()
    env["ASAN_OPTIONS"] = env["ASAN_OPTIONS"].replace("allocator_may_return_null=0", "allocator_may_return_null=1")
    env["XG_STATE_KEY"] = "none"  # no key of this computer's is read or made
    try:
        r = subprocess.run([str(binary), *args], capture_output=True, text=True, errors="replace", timeout=timeout,
                           env=env, stdin=subprocess.DEVNULL)
    except subprocess.TimeoutExpired as e:
        both = [t.decode(errors="replace") if isinstance(t, bytes) else (t or "") for t in (e.stdout, e.stderr)]
        return f"timeout after {timeout} s", *both
    if any(mark in r.stderr for mark in pngfast.SANITIZER_MARKS):
        return f"sanitizer report (exit {r.returncode})", r.stdout, r.stderr
    if any(line.startswith("FAIL") for line in r.stderr.splitlines()):
        return f"FAIL line (exit {r.returncode})", r.stdout, r.stderr
    if r.returncode < 0:
        return f"signal {-r.returncode}", r.stdout, r.stderr
    if r.returncode != 0:
        return f"exit {r.returncode}", r.stdout, r.stderr
    if args[0] != "replay" and "statefuzz: PASS" not in r.stdout.splitlines():
        return "no PASS line", r.stdout, r.stderr
    return None, r.stdout, r.stderr


def run_control(binary: Path, name: str) -> tuple[bool, str]:
    """(rejected as expected, what the checks said)."""
    number, iterations, want = CONTROLS[name]
    why, _, err = run(binary, [str(SEED), str(iterations), str(binary.parent / f"control-{name}"), str(number)],
                      CONTROL_TIMEOUT)
    if why is None:
        return False, "PASSED: the checks did not see a deliberate fault"
    return why.startswith(want), f"{why}\n{pngfast.tail(err, 8)}"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--ver", required=True, choices=["us", "jp"])
    ap.add_argument("--seed", type=lambda s: int(s, 0), default=SEED)
    ap.add_argument("--iterations", type=int, default=ITERATIONS)
    ap.add_argument("--control", choices=sorted(CONTROLS), help="run one negative control only")
    ap.add_argument("--replay", type=Path, help="one kept input through its target")
    args = ap.parse_args()
    cc = pngfast.compiler()
    if cc is None:
        print("FAIL  no C compiler (CC, cc, gcc, clang)")
        return 2
    with tempfile.TemporaryDirectory(prefix="statefuzz-") as tmpname:
        tmp = Path(tmpname)
        binary = tmp / "statefuzz"
        ok, msg = build(cc, binary, args.ver)
        if not ok:
            print(f"FAIL  build: {msg}")
            return 1
        if msg.strip():
            print("compiler warnings:\n" + pngfast.tail(msg, 20))
        if args.control:
            rejected, said = run_control(binary, args.control)
            print(f"control {args.control} (a deliberate fault): {'rejected as it must be' if rejected else 'MISSED'}\n{said}")
            return 0 if rejected else 1
        if args.replay:
            why, out, err = run(binary, ["replay", str(args.replay.resolve())], TIMEOUT)
            print(out.strip() + ("\n" + pngfast.tail(err, 60) if err.strip() else ""))
            print(f"FAIL  replay: {why}" if why else "ok    replay")
            return 1 if why else 0
        repro = tmp / "repro"
        why, out, err = run(binary, [str(args.seed), str(args.iterations), str(repro)], TIMEOUT)
        print(out.strip())
        failures = 0
        if why:
            failures += 1
            print(pngfast.tail(err, 60))
            print(f"FAIL  harness ({args.ver}): {why}")
            if repro.exists():
                REPRO_DIR.mkdir(parents=True, exist_ok=True)
                kept = REPRO_DIR / f"{args.ver}-seed{args.seed:x}"
                shutil.copyfile(repro, kept)
                print(f"      the input: {kept.relative_to(ROOT)}"
                      f"  (python tools/test_state_fuzz.py --ver {args.ver} --replay {kept.relative_to(ROOT)})")
        else:
            print(f"ok    harness ({args.ver}): ASan+UBSan clean, seed 0x{args.seed:x}, {args.iterations} iterations")
        print("negative controls (a deliberate fault each; each must be rejected):")
        for name in CONTROLS:
            rejected, said = run_control(binary, name)
            if rejected:
                print(f"ok    control {name}: rejected ({said.splitlines()[0]})")
            else:
                failures += 1
                print(f"FAIL  control {name}: wanted {CONTROLS[name][2]}, got: {said}")
    print("statefuzz: " + ("FAIL" if failures else "PASS") + f" ({args.ver})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
