#!/usr/bin/env python3
"""Check dash-prefixed custom archives with the real MinGW build helpers."""

import hashlib
import io
import os
import shutil
import subprocess
import tarfile
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CASES = (
    ("dav1d", "dav1d-fixture", "xz", "lib/libdav1d.a"),
    ("glslang", "glslang-fixture", "gz", "lib/libglslang.a"),
    ("sdl3", "SDL3-fixture", "gz", "bin/SDL3.dll"),
)
STUB_INSTALL = """
mkdir -p "$(dirname "$XG_STUB_ARTIFACT")"
touch "$XG_STUB_ARTIFACT"
"""
STUBS = {
    "meson": 'cat "$3/marker" >> "$XG_STUB_LOG"\n',
    "ninja": 'if [ "$3" = install ]; then\n' + STUB_INSTALL + "fi\n",
    "cmake": """
case "$1" in
    -S) cat "$2/marker" >> "$XG_STUB_LOG" ;;
    --build) ;;
    --install)
""" + STUB_INSTALL + """
        ;;
    *) exit 1 ;;
esac
""",
    "nasm": "exit 0\n",
    "x86_64-w64-mingw32-gcc": "exit 0\n",
    "x86_64-w64-mingw32-g++": "exit 0\n",
}


def check_archive(root, library, source, compression, artifact):
    tools = root / "tools"
    tools.mkdir()
    name = f"build_{library}_mingw.sh"
    helper = tools / name
    shutil.copyfile(ROOT / "tools" / name, helper)
    (tools / "deps.py").write_text("raise SystemExit('unexpected pinned archive lookup')\n")
    (tools / "payloadcheck.py").write_text("# Stub the SDL3 link-map recorder.\n")

    stubs = root / "stubs"
    stubs.mkdir()
    for name, body in STUBS.items():
        stub = stubs / name
        stub.write_text("#!/bin/sh\nset -eu\n" + body)
        stub.chmod(0o755)

    headers = root / "headers"
    (headers / "vulkan").mkdir(parents=True)
    (headers / "vulkan" / "vulkan.h").touch()

    archive = root / f"-custom.tar.{compression}"
    marker = f"{library} custom archive\n"
    data = marker.encode()
    with tarfile.open(archive, f"w:{compression}") as tar:
        member = tarfile.TarInfo(f"{source}/marker")
        member.size = len(data)
        tar.addfile(member, io.BytesIO(data))
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    expected_stamp = f"{archive.name} {digest}\n"

    prefix = tools / "toolchain" / "mingw64"
    log = root / "stub.log"
    env = {
        "PATH": os.pathsep.join((str(stubs), os.environ.get("PATH", os.defpath))),
        "VULKAN_HEADERS": str(headers),
        "XG_STUB_ARTIFACT": str(prefix / artifact),
        "XG_STUB_LOG": str(log),
        "JOBS": "1",
    }
    result = subprocess.run(["bash", str(helper), archive.name], cwd=root, env=env,
                            capture_output=True, text=True, timeout=120)
    stamp_file = prefix / f".stamp-{library}"
    stamp = stamp_file.read_text() if stamp_file.exists() else None
    extracted = log.read_text() if log.exists() else None
    if (result.returncode == 0 and extracted == marker and stamp == expected_stamp
            and f"Extracting {archive.name}\n" in result.stdout):
        print(f"ok {library}: extracted marker and stamped {stamp.rstrip()}")
        return True

    print(f"FAIL {library}: exit {result.returncode}, marker {extracted!r}, "
          f"stamp {stamp!r} (expected {expected_stamp!r})")
    print(result.stdout + result.stderr, end="")
    return False


def main():
    build = ROOT / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="mingw-archive-paths-", dir=build) as scratch:
        results = []
        for library, source, compression, artifact in CASES:
            root = Path(scratch) / library
            root.mkdir()
            results.append(check_archive(root, library, source, compression, artifact))
    return 0 if all(results) else 1


if __name__ == "__main__":
    raise SystemExit(main())
