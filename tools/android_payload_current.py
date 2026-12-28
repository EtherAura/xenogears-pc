#!/usr/bin/env python3
"""Check a CMake/Ninja Android library without updating the build directory."""

import os
import re
import shlex
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
# The headers a CMake script makes: the script, and what its command defines.
SCRIPTS = {
    "ui_buildinfo": ("port/cmake/buildinfo.cmake", {"OUT", "ROOT", "VERSION", "TYPE", "IMGUI_LICENSE", "SDL_LICENSE",
                                                    "GLSLANG_LICENSE", "DAV1D_LICENSE", "LIBCXX_LICENSE"}),
    "ui_buildrev": ("port/cmake/buildrev.cmake", {"OUT", "ROOT"}),
}


def run(args, build):
    return subprocess.check_output(args, cwd=build, text=True)


def stable_header(block, build, scratch, name, header):
    """Replay only a recognized generator, redirecting its output to scratch."""
    bindings = dict(line.strip().split(" = ", 1) for line in block.splitlines()[1:])
    if bindings.keys() - {"COMMAND", "DESC", "restat"} or bindings.get("restat") != "1":
        raise ValueError(f"unrecognized Ninja {name} bindings ({', '.join(bindings)})")
    args = shlex.split(bindings.get("COMMAND", "").replace("$$", "$"))
    if len(args) < 5 or args[0] != "cd" or Path(args[1]).resolve() != build or args[2] != "&&":
        raise ValueError(f"unrecognized {name} command")
    args = args[4:]  # Use the probe's interpreters, not executables from the manifest.
    output = scratch / header.name
    if name in SCRIPTS:
        script, expected = SCRIPTS[name]
        if len(args) < 3 or args[-2] != "-P" or Path(args[-1]).resolve() != ROOT / script:
            raise ValueError(f"unrecognized {name} script")
        definitions = {}
        for arg in args[:-2]:
            if arg.startswith("-D"):
                key, sep, value = arg[2:].partition("=")
                if not sep:
                    raise ValueError(f"malformed {name} definition {arg!r}")
                definitions[key] = value
        if (definitions.keys() != expected or len(args[:-2]) != len(expected)
                or Path(definitions["OUT"]).resolve() != header
                or Path(definitions["ROOT"]).resolve() != ROOT):
            raise ValueError(f"unrecognized {name} inputs")
        definitions["OUT"] = str(output)
        run(["cmake", *(f"-D{k}={v}" for k, v in definitions.items()), "-P", str(ROOT / script)], build)
    else:
        if (len(args) != 4 or Path(args[0]).resolve() != ROOT / "tools/netplay_compat.py"
                or Path(args[1]).resolve() != header or args[2] not in ("US", "JP")
                or args[3] not in ("original", "enhanced")):
            raise ValueError(f"unrecognized {name} inputs")
        run([sys.executable, str(ROOT / "tools/netplay_compat.py"), str(output), *args[2:]], build)
    if output.read_bytes() != header.read_bytes():
        raise ValueError(f"{name} would change {header.name}")


def probe_manifest(build, scratch):
    manifest = (build / "build.ninja").read_text()
    globs = build / "CMakeFiles/VerifyGlobs.cmake"
    if globs.is_file():
        script, count = re.subn(r"^\s*file\(TOUCH_NOCREATE .*$",
                                '  message(FATAL_ERROR "CMake glob inputs changed")',
                                globs.read_text(), flags=re.M)
        if not count:
            raise ValueError("unrecognized CMake glob verification script")
        (scratch / globs.name).write_text(script)
        run(["cmake", "-P", str(scratch / globs.name)], build)
        manifest, count = re.subn(r"^build [^\n]+: VERIFY_GLOBS [^\n]+\n(?:  [^\n]*\n)*",
                                  "", manifest, flags=re.M)
        if count != 1:
            raise ValueError("unrecognized Ninja glob verification edge")

    for name in (*SCRIPTS, "netplay_compat"):
        # Freeze only this producer's verified header. Keep its synthetic
        # order-only target, and leave every consumer and its inputs intact.
        target = f"CMakeFiles/{name}"
        header = f"gen/{name}.h"
        prefix = "${cmake_ninja_workdir}"
        outputs = f"{target} {header} | {prefix}{target} {prefix}{header}"
        edge = re.compile(rf"^build {re.escape(outputs)}: CUSTOM_COMMAND\n(?:  [^\n]*\n)+", re.M)
        matches = list(edge.finditer(manifest))
        if len(matches) != 1:
            raise ValueError(f"unrecognized Ninja {name} edge")
        stable_header(matches[0][0], build, scratch, name, build / header)
        manifest = edge.sub(f"build {target} {prefix}{target}: phony\n", manifest)

    path = scratch / "build.ninja"
    path.write_text(manifest)
    return path


def check(library, scratch):
    build = library.parent.resolve()
    cache_file = build / "CMakeCache.txt"
    metadata = {f"CMAKE_HOME_DIRECTORY:INTERNAL={ROOT / 'port'}",
                f"CMAKE_CACHEFILE_DIR:INTERNAL={build}"}
    if (not cache_file.is_file() or not (build / "build.ninja").is_file()
            or not metadata.issubset(cache_file.read_text().splitlines())):
        raise ValueError("missing or mismatched CMake/Ninja build metadata")
    query = run(["ninja", "-t", "query", library.name], build)
    if not re.search(r"^  input: (C|CXX)_SHARED_LIBRARY_LINKER", query, re.M):
        raise ValueError("library has no CMake shared-library link rule")
    manifest = probe_manifest(build, scratch)
    # Name build.ninja explicitly so a pending regeneration is visible.
    dry_run = run(["ninja", "-f", str(manifest), "-n", "build.ninja", library.name], build)
    print(dry_run, end="")
    return dry_run.strip() == "ninja: no work to do."


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit("usage: tools/android_payload_current.py <library> <scratch-dir>")
    os.environ["LC_ALL"] = "C"
    # buildrev.cmake reads Git status. Disable its optional index refresh.
    os.environ["GIT_OPTIONAL_LOCKS"] = "0"
    try:
        with tempfile.TemporaryDirectory(prefix="xg-android-payload.", dir=Path(sys.argv[2]).resolve()) as tmp:
            sys.exit(0 if check(Path(sys.argv[1]), Path(tmp)) else 1)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(error, file=sys.stderr)
        sys.exit(1)
