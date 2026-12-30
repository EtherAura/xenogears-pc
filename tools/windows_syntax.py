#!/usr/bin/env python3
"""Check the Windows release's own C and C++ in port/src, without linking or reading a disc.

    tools/yield.sh tools/gates.sh --only windows-syntax
    tools/yield.sh python tools/windows_syntax.py --changed main
"""

from __future__ import annotations

import argparse
import importlib.util
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from functools import cache
from pathlib import Path
from typing import NamedTuple

import changed
from build_lock import folder_lock

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build/pc/gates-windows-syntax"
PREFIX = ROOT / "tools/toolchain/mingw64"


def missing() -> str | None:
    for name in ("gcc", "g++", "windres", "ld", "objcopy"):
        if not shutil.which("x86_64-w64-mingw32-" + name):
            return f"no x86_64-w64-mingw32-{name}"
    for name in ("cmake", "ninja", "glslc"):
        if not shutil.which(name):
            return f"no {name}"
    if not importlib.util.find_spec("yaml"):
        return "no PyYAML for tools/pc_sources.py"
    if not (shutil.which("gcc") or shutil.which("cc")):
        return "no host C compiler"
    if not shutil.which("llvm-dwarfdump") and not any(
            path.is_file() for pattern in ("llvm-*/bin/llvm-dwarfdump", "llvm/*/bin/llvm-dwarfdump")
            for path in Path("/usr/lib").glob(pattern)):
        return "no llvm-dwarfdump for the release configuration"
    for name in ("lib/cmake/SDL3/SDL3Config.cmake", "include/SDL3/SDL.h", "vulkan/include/vulkan/vulkan.h"):
        if not (PREFIX / name).is_file():
            return f"no tools/toolchain/mingw64/{name} (run tools/build_sdl3_mingw.sh)"
    return None


def configure() -> list[Path]:
    import pc_sources

    # CMake wants build/pc/sources.cmake and checks for asm/us at configure time.
    # Give it its own view of the checkout, with an empty split directory. Only
    # the headers' targets run (make_headers), never the game code, module generation or link.
    view = BUILD / "source"
    port = view / "port"
    port.mkdir(parents=True, exist_ok=True)
    (view / "asm/us").mkdir(parents=True, exist_ok=True)
    paths = [ROOT / name for name in ("src", "include", "engine", "tools", "config")]
    for path in [*paths, *(ROOT / "port").iterdir()]:
        link = view / path.relative_to(ROOT)
        if not link.is_symlink():
            link.symlink_to(path)
    pc_sources.write(view / "build/pc/sources.cmake")

    # As in build_windows.sh --dist. The inner build takes the options CMake
    # writes for it. Asking Ninja for its configure target would build the
    # entire first engine as a prerequisite.
    options = ["--toolchain", str(ROOT / "port/cmake/mingw-w64-x86_64.cmake"),
               "-DCMAKE_BUILD_TYPE=Release", "-DXG_VERSION=US", "-DXG_ENGINE=both", "-DXG_DIST=ON",
               "-DXG_BOTH_RELEASES=OFF", "-DXG_WRITE_LINK_TABLES=OFF", f"-DPython3_EXECUTABLE={sys.executable}"]
    # Ninja cannot track a package that was absent at configure time.
    optional = ["lib/cmake/glslang/glslang-config.cmake", "include/dav1d/dav1d.h", "lib/libdav1d.a"]
    installed = [name for name in optional if (PREFIX / name).is_file()]
    builds = [BUILD, BUILD / "enhanced"]
    for build in builds:
        args = ["cmake", "-S", str(port), "-B", str(build), "-G", "Ninja", *options,
                "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", "-DCMAKE_C_COMPILER_LAUNCHER=", "-DCMAKE_CXX_COMPILER_LAUNCHER="]
        stamp = build / "configure.json"
        inputs = json.dumps([args, installed, (BUILD / "enhanced-options.cmake").read_text() if build != BUILD else ""])
        if (not stamp.exists() or stamp.read_text() != inputs or
                not all((build / f).is_file() for f in ("CMakeCache.txt", "build.ninja", "compile_commands.json"))):
            subprocess.run([*args, "--fresh"], check=True)
            stamp.write_text(inputs)
        # Ninja checks the CMake files, toolchain and CONFIGURE_DEPENDS globs on
        # every invocation, so adding a source refreshes the commands as well.
        subprocess.run(["ninja", "-C", build, "--quiet", "build.ninja"], check=True)
        options = ["-C", str(BUILD / "enhanced-options.cmake")]
    return builds


class Command(NamedTuple):
    source: Path
    directory: Path
    part: str
    args: list[str]


def program(build: Path) -> set[str]:
    """What the release's program is made from, by the build's own account."""
    # The inner build's executable is for a separate audit, outside the release: there it is the engine alone.
    goal = "xenogears" if build == BUILD else "engine_part"
    listed = subprocess.run(["ninja", "-C", build, "-t", "inputs", goal], check=True, capture_output=True, text=True)
    return set(shlex.split(listed.stdout))


def commands(build: Path) -> list[Command]:
    """Tests also compile port sources, often with different defines."""
    objects = program(build)
    result = []
    for entry in json.loads((build / "compile_commands.json").read_text()):
        directory = Path(entry["directory"])
        source = directory / entry["file"]
        if source.suffix not in (".c", ".cpp") or "/port/src/" not in source.as_posix():
            continue
        # Newer CMake names it with its whole path, Ninja never does.
        output = (directory / entry["output"]).relative_to(directory).as_posix()
        if output not in objects:
            continue
        part = re.match(r"CMakeFiles/([^/]+)\.dir/", output)
        if not part:
            raise ValueError(f"unknown CMake output {output}")
        # CMake omits launchers and Ninja's dependency switches. Drop any
        # dependency output requested by the flags themselves as well.
        args = []
        words = iter(shlex.split(entry["command"]))
        for word in words:
            if word in ("-o", "-MF", "-MT", "-MQ"):
                next(words)
            elif word not in ("-c", "-MD", "-MMD", "-MP") and not word.startswith(("-MF", "-MT", "-MQ")):
                args.append(word)
        result.append(Command(source.resolve(), directory, part[1], args))
    if not result:
        raise ValueError(f"no Windows program sources in {build}/compile_commands.json")
    return result


def make_headers(build: Path, work: list[Command], jobs: int) -> None:
    """What the build itself makes before it compiles the files of these parts."""
    # For the executable's own files that would be the parts themselves, a whole build.
    parts = {command.part for command in work} - {"xenogears"}
    subprocess.run(["ninja", "-C", build, "-j", str(jobs), "--quiet",
                    *sorted(f"cmake_object_order_depends_target_{part}" for part in parts)], check=True)


@cache
def resolved(path: Path) -> Path:
    return path.resolve()


def includes_changed_header(command: Command, headers: set[Path]) -> bool:
    # Only for header changes, ask the same preprocessor for its transitive
    # includes on stdout. A missing header must reach the real diagnostic.
    deps = subprocess.run([*command.args, "-MM", "-MT", "x"], cwd=command.directory, text=True, capture_output=True)
    if deps.returncode or not deps.stdout.startswith("x:"):
        return True
    paths = shlex.split(deps.stdout[2:].replace("\\\n", " "))
    return any(resolved(command.directory / path) in headers for path in paths)


def check(work: list[Command], files: list[str] | None, jobs: int) -> int:
    full = files is None or any(re.match(changed.WINDOWS_BUILD, f) for f in files)
    sources = {(ROOT / f).resolve() for f in files or [] if re.match(changed.WINDOWS_SOURCE, f)}
    headers = {(ROOT / f).resolve() for f in files or [] if re.match(changed.WINDOWS_HEADER, f)}

    def run(command):
        if full or command.source in sources or (headers and includes_changed_header(command, headers)):
            return subprocess.run([*command.args, "-fsyntax-only"], cwd=command.directory,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")

    checked, failed = set(), set()
    count = 0
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        for command, result in zip(work, pool.map(run, work)):
            if result is None:
                continue
            name = command.source.relative_to(ROOT).as_posix()
            checked.add(name)
            count += 1
            if result.returncode:
                failed.add(name)
                print(f"{name} ({command.directory.name}):\n{result.stdout}", flush=True)
    detail = f", failed: {', '.join(sorted(failed))}" if failed else ""
    print(f"windows-syntax: checked {len(checked)} file{'s' if len(checked) != 1 else ''} ({count} commands){detail}")
    return int(bool(failed))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--changed", nargs="?", const="main", metavar="BASE")
    args = parser.parse_args()
    if reason := missing():
        print(f"windows-syntax: skipped: {reason}")
        return 0
    jobs = int(os.environ.get("XG_YIELD_JOBS", "2"))
    if jobs < 1:
        parser.error("XG_YIELD_JOBS must be positive")
    files = changed.changed_files(args.changed) if args.changed else None
    os.environ["PYTHONDONTWRITEBYTECODE"] = "1"
    os.environ["CCACHE_DISABLE"] = "1"
    try:
        with folder_lock(BUILD):
            work = []
            for build in configure():
                own = commands(build)
                make_headers(build, own, jobs)
                work += own
            return check(work, files, jobs)
    except (OSError, ValueError, subprocess.CalledProcessError) as e:
        print(f"windows-syntax: {e}")
        return 1


if __name__ == "__main__":
    sys.exit(main())
