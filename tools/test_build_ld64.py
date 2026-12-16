#!/usr/bin/env python3
"""Exercise the ld64 cache check with pinned source and linker fixtures."""

import os
import re
import subprocess
import tempfile
import unittest
from pathlib import Path


SCRIPT = Path(__file__).resolve().with_name("build_ld64.sh")


def executable(path, body):
    path.write_text("#!/bin/sh\n" + body)
    path.chmod(0o755)


class BuildLd64(unittest.TestCase):
    def test_cached_linker_in_relative_directory(self):
        pins = dict(re.findall(r"^(\w+_COMMIT)=([0-9a-f]{40})\b", SCRIPT.read_text(), re.M))
        libtapi = pins["LIBTAPI_COMMIT"]
        cctools = pins["CCTOOLS_COMMIT"]
        libdispatch = pins["LIBDISPATCH_COMMIT"]

        with tempfile.TemporaryDirectory(prefix=".test-build-ld64-", dir=SCRIPT.parent.parent) as tmp:
            root = Path(tmp)
            relative_dir = "darwin linker"
            install = root / relative_dir
            for checkout in ("apple-libtapi", "cctools-port", "apple-libdispatch"):
                (install / checkout / ".git").mkdir(parents=True)

            prefix = install / "prefix"
            linker = prefix / "bin" / "aarch64-apple-darwin-ld"
            linker.parent.mkdir(parents=True)
            executable(linker, '[ "$1" = -v ] || exit 2\nprintf "PROJECT:ld64-955.13\\n" >&2\nexit 1\n')
            (prefix / ".xg-pins").write_text(f"libtapi {libtapi} cctools {cctools} libdispatch {libdispatch}\n")

            fake_bin = root / "fake-bin"
            fake_bin.mkdir()
            log = root / "unexpected-calls"
            log.touch()
            unexpected = 'printf "%s %s\\n" "${0##*/}" "$*" >> "$CALL_LOG"\nexit 99\n'
            for tool in ("clang", "clang++", "cmake", "ninja", "make", "python3"):
                executable(fake_bin / tool, unexpected)
            executable(fake_bin / "git", f"""\
if [ "$#" -eq 4 ] && [ "$1" = -C ] && [ "$3" = rev-parse ] && [ "$4" = HEAD ] && [ -d "$2/.git" ]; then
    case "$2" in
        apple-libtapi) echo {libtapi}; exit 0 ;;
        cctools-port) echo {cctools}; exit 0 ;;
        apple-libdispatch) echo {libdispatch}; exit 0 ;;
    esac
fi
""" + unexpected)
            (install / "cctools-port" / "cctools").mkdir()
            for script in ("apple-libtapi/build.sh", "apple-libtapi/install.sh", "cctools-port/cctools/configure"):
                executable(install / script, unexpected)

            result = subprocess.run(
                ["bash", str(SCRIPT)], cwd=root, capture_output=True, text=True, timeout=10,
                env={"PATH": os.pathsep.join((str(fake_bin), os.defpath)), "HOME": str(root),
                     "XG_DARWIN_LD_DIR": relative_dir, "CALL_LOG": str(log), "JOBS": "1"},
            )
            diagnostics = result.stdout + result.stderr + log.read_text()
            self.assertEqual(result.returncode, 0, diagnostics)
            self.assertIn(f"ld64-955.13 is built from the pinned sources: {linker}", result.stdout)
            self.assertEqual(log.read_text(), "", diagnostics)


if __name__ == "__main__":
    unittest.main()
