#!/usr/bin/env python3
"""Exercise the glslang MinGW helper's pinned reuse and skip paths offline."""

import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
HELPER = "build_glslang_mingw.sh"
PINNED_BYTES = b"synthetic pinned source\n"


class GlslangMingwTest(unittest.TestCase):
    def setUp(self):
        fixture = tempfile.TemporaryDirectory(prefix="test-glslang-mingw-")
        self.addCleanup(fixture.cleanup)
        self.root = Path(fixture.name)
        tools = self.root / "tools"
        self.local = tools / "toolchain-src"
        self.prefix = tools / "toolchain" / "mingw64"
        cache = self.root / "cache"
        stubs = self.root / "stubs"
        for directory in (self.local, cache, stubs):
            directory.mkdir(parents=True)
        for name in (HELPER, "deps.py"):
            shutil.copyfile(TOOLS / name, tools / name)

        # A fresh file name keeps deps.py's /var/cache/distfiles fallback from
        # finding the production pin (or a previous fixture's file).
        self.archive = cache / f"glslang-{self.root.name}.tar.gz"
        pin = {
            "version": "fixture",
            "file": self.archive.name,
            "url": f"https://example.invalid/{self.archive.name}",
            "sha256": hashlib.sha256(PINNED_BYTES).hexdigest(),
        }
        (tools / "deps.json").write_text(json.dumps({"glslang": pin}))
        self.stamp = self.prefix / ".stamp-glslang"
        self.config = self.prefix / "lib" / "cmake" / "glslang" / "glslang-config.cmake"
        self.log = self.root / "tool-calls.log"
        for name in ("x86_64-w64-mingw32-g++", "cmake", "tar"):
            stub = stubs / name
            body = "exit 0\n" if name.endswith("g++") else (
                f'printf "%s\\n" {name} >> "$XG_STUB_LOG"\nexit 1\n'
            )
            stub.write_text("#!/bin/sh\n" + body)
            stub.chmod(0o755)

        self.env = os.environ.copy()
        self.env.pop("GLSLANG_TARBALL", None)
        self.env.pop("BASH_ENV", None)
        self.env["PATH"] = str(stubs) + os.pathsep + self.env.get("PATH", os.defpath)
        self.env["XG_DEPS_CACHE"] = str(cache)
        self.env["XG_STUB_LOG"] = str(self.log)
        self.env["JOBS"] = "1"
        # Use the same Python for deps.py in the fixture and in the helper.
        python = self.root / ".venv" / "bin" / "python"
        python.parent.mkdir(parents=True)
        python.symlink_to(sys.executable)

    def deps(self, command):
        return subprocess.check_output(
            [sys.executable, "tools/deps.py", command, "glslang"],
            cwd=self.root, env=self.env, timeout=30,
        )

    def run_helper(self):
        result = subprocess.run(
            ["bash", f"tools/{HELPER}"], cwd=self.root, env=self.env,
            capture_output=True, text=True, timeout=30,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        if self.log.exists():
            self.fail(f"unexpected tool calls: {self.log.read_text()}")
        return result

    def test_reuses_pinned_install_after_archive_disappears(self):
        self.archive.write_bytes(PINNED_BYTES)
        self.assertEqual(Path(os.fsdecode(self.deps("path").rstrip(b"\n"))), self.archive)
        want = self.deps("want")
        self.config.parent.mkdir(parents=True)
        self.config.touch()
        self.stamp.write_bytes(want)
        self.archive.unlink()

        result = self.run_helper()

        self.assertIn("glslang for MinGW is up to date", result.stdout)
        self.assertEqual(self.stamp.read_bytes(), want)

    def test_rejects_wrong_sha256_on_cold_prefix(self):
        self.archive.write_bytes(b"different source bytes\n")

        result = self.run_helper()

        self.assertIn(
            "no pinned glslang source tarball: the Windows build has no shader presets",
            result.stdout,
        )
        self.assertIn(f"{self.archive} (another SHA-256)", result.stderr)
        self.assertFalse(self.stamp.exists())
        self.assertFalse(self.config.exists())
        self.assertFalse((self.local / "glslang-mingw").exists())


if __name__ == "__main__":
    unittest.main(verbosity=2)
