#!/usr/bin/env python3
"""Opt-in Linux US GCC AddressSanitizer check for fieldwalkmeshtest.

    python tools/test_fieldwalkmesh_asan.py [--engine original|enhanced|both]
                                            [--field-ref REF] [--cc GCC]

Compiles the real field walkmesh source (src/field/f_80078B5C.c or
engine/src/field/f_80078B5C.c), port/src/game/field/test/fieldwalkmeshtest.c,
and the software GTE objects it calls into a temporary directory with
AddressSanitizer enabled, then runs fieldwalkmeshtest. Requires GCC with its
ASan runtime on Linux; needs no CMake build directory, disc images, or GPU.
"""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent.parent
PORT_SRC = ROOT / "port" / "src"
FIXTURE = PORT_SRC / "game" / "field" / "test" / "fieldwalkmeshtest.c"
GTE_SOURCES = (
    PORT_SRC / "gte" / "libgte.c",
    PORT_SRC / "gte" / "gte.c",
    PORT_SRC / "gte" / "precision.c",
)

ENGINES = {
    "original": (Path("src/field/f_80078B5C.c"), ROOT / "include"),
    "enhanced": (Path("engine/src/field/f_80078B5C.c"), ROOT / "engine" / "include"),
}

ASAN_FLAGS = ["-O1", "-g", "-fsanitize=address", "-fno-omit-frame-pointer"]
GAME_C_FLAGS = [
    "-std=gnu89",
    "-nostdinc",
    "-fno-builtin",
    "-funsigned-char",
    "-fwrapv",
    "-fno-strict-aliasing",
    "-fcommon",
    "-fno-zero-initialized-in-bss",
    "-ffunction-sections",
    "-fdata-sections",
    "-fno-pie",
    "-ffp-contract=off",
    "-w",
    "-DPLATFORM_PC",
    "-DVERSION_US",
    "-D_LANGUAGE_C",
]
HOST_C_FLAGS = [
    "-std=gnu17",
    "-fno-strict-aliasing",
    "-ffunction-sections",
    "-fdata-sections",
    "-fno-pie",
    "-ffp-contract=off",
    "-DPLATFORM_PC",
    "-DVERSION_US",
]
LINK_FLAGS = ["-fsanitize=address", "-no-pie", "-Wl,--gc-sections"]
SANITIZER_MARKS = (
    "ERROR: AddressSanitizer",
    "SUMMARY: AddressSanitizer",
    "ERROR: LeakSanitizer",
)


def find_compiler(requested: str | None) -> str:
    candidate = requested or os.environ.get("CC") or "gcc"
    path = shutil.which(candidate)
    if not path:
        raise RuntimeError(f"C compiler not found: {candidate}")
    return path


def compiler_version(cc: str) -> str:
    proc = subprocess.run([cc, "--version"], capture_output=True, text=True, timeout=30)
    if proc.returncode != 0:
        raise RuntimeError(f"{cc} --version failed (exit {proc.returncode})")
    lines = [line.strip() for line in proc.stdout.splitlines() if line.strip()]
    return lines[0] if lines else cc


def sanitizer_env() -> dict[str, str]:
    env = {k: v for k, v in os.environ.items() if not k.endswith("SAN_OPTIONS")}
    # Disable LeakSanitizer so the binary runs cleanly in sandboxes without ptrace
    # while keeping AddressSanitizer bounds and memory checks active.
    env["ASAN_OPTIONS"] = (
        "detect_leaks=0:halt_on_error=1:abort_on_error=0:"
        "print_stacktrace=1:exitcode=86"
    )
    return env


def materialize_field_source(rel_path: Path, field_ref: str | None, tmp: Path) -> tuple[Path, str]:
    if not field_ref:
        src = ROOT / rel_path
        if not src.is_file():
            raise RuntimeError(f"missing field source: {src}")
        return src, "worktree"
    rev = subprocess.run(
        ["git", "rev-parse", "--short", field_ref],
        cwd=ROOT,
        capture_output=True,
        text=True,
        timeout=30,
    )
    if rev.returncode != 0:
        raise RuntimeError(f"git rev-parse {field_ref!r} failed: {rev.stderr.strip()}")
    spec = f"{field_ref}:{rel_path.as_posix()}"
    shown = subprocess.run(
        ["git", "show", spec],
        cwd=ROOT,
        capture_output=True,
        timeout=30,
    )
    if shown.returncode != 0:
        err = shown.stderr.decode("utf-8", errors="replace").strip()
        raise RuntimeError(f"git show {spec!r} failed: {err}")
    out = tmp / rel_path.name
    out.write_bytes(shown.stdout)
    return out, f"{field_ref} ({rev.stdout.strip()})"


def run_step(cmd: list[str], label: str) -> None:
    proc = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, timeout=180)
    if proc.returncode != 0:
        detail = (proc.stderr or proc.stdout or "").strip()
        raise RuntimeError(f"{label} failed (exit {proc.returncode}):\n{detail}")


def check_engine(engine: str, cc: str, cc_ver: str, field_ref: str | None) -> int:
    rel_field, include_root = ENGINES[engine]
    with tempfile.TemporaryDirectory(prefix=f"xg_fieldwalkmesh_asan_{engine}_") as tmp_str:
        tmp = Path(tmp_str)
        field_src, rev_label = materialize_field_source(rel_field, field_ref, tmp)

        objs: list[Path] = []

        field_obj = tmp / "f_80078B5C.o"
        run_step(
            [cc, "-c", *GAME_C_FLAGS, *ASAN_FLAGS, f"-I{include_root}", str(field_src), "-o", str(field_obj)],
            f"compile {engine} field object",
        )
        objs.append(field_obj)

        for idx, src in enumerate((FIXTURE, *GTE_SOURCES)):
            obj = tmp / f"host_{idx}_{src.stem}.o"
            run_step(
                [
                    cc,
                    "-c",
                    *HOST_C_FLAGS,
                    *ASAN_FLAGS,
                    f"-I{PORT_SRC}",
                    f"-I{include_root}",
                    str(src),
                    "-o",
                    str(obj),
                ],
                f"compile {engine} {src.name}",
            )
            objs.append(obj)

        exe = tmp / "fieldwalkmeshtest"
        run_step(
            [cc, *LINK_FLAGS, *(str(o) for o in objs), "-lm", "-o", str(exe)],
            f"link {engine} fieldwalkmeshtest",
        )

        proc = subprocess.run(
            [str(exe)],
            cwd=ROOT,
            env=sanitizer_env(),
            capture_output=True,
            text=True,
            timeout=60,
        )
        combined = "\n".join(part for part in (proc.stdout.strip(), proc.stderr.strip()) if part)
        has_asan = any(mark in combined for mark in SANITIZER_MARKS)
        print(
            f"fieldwalkmesh-asan: engine={engine} field={rev_label} "
            f"compiler={cc_ver!r} exit={proc.returncode} asan_diagnostic={'yes' if has_asan else 'no'}"
        )
        if combined:
            print(combined)
        if proc.returncode != 0:
            return proc.returncode
        if has_asan:
            return 1
        return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Build and run fieldwalkmeshtest under GCC AddressSanitizer.")
    parser.add_argument(
        "--engine",
        choices=("original", "enhanced", "both"),
        default="both",
        help="which engine's field source and headers to test (default: both)",
    )
    parser.add_argument(
        "--field-ref",
        default=None,
        help="optional git ref to substitute only f_80078B5C.c via git show (negative control)",
    )
    parser.add_argument(
        "--cc",
        default=None,
        help="compiler executable to use (default: $CC or gcc)",
    )
    args = parser.parse_args(argv)

    if sys.platform != "linux":
        print(f"fieldwalkmesh-asan: skipped: Linux host required (got {sys.platform})")
        return 0

    try:
        cc = find_compiler(args.cc)
        cc_ver = compiler_version(cc)
    except RuntimeError as exc:
        print(f"fieldwalkmesh-asan: error: {exc}", file=sys.stderr)
        return 2

    targets = ("original", "enhanced") if args.engine == "both" else (args.engine,)
    rc = 0
    for engine in targets:
        try:
            engine_rc = check_engine(engine, cc, cc_ver, args.field_ref)
        except RuntimeError as exc:
            print(f"fieldwalkmesh-asan: engine={engine} error: {exc}", file=sys.stderr)
            return 2
        if engine_rc != 0 and rc == 0:
            rc = engine_rc
    return rc


if __name__ == "__main__":
    sys.exit(main())
