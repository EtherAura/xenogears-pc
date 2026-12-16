#!/usr/bin/env python3
"""Exercise Vulkan header links on an SDL3 MinGW cache hit offline."""

import hashlib
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
HELPER = "build_sdl3_mingw.sh"
HEADER = "/* fixture Vulkan header */\n"


class Sdl3MingwTest(unittest.TestCase):
    def setUp(self):
        fixture = tempfile.TemporaryDirectory(prefix="test-sdl3-mingw-")
        self.addCleanup(fixture.cleanup)
        directory = Path(fixture.name)
        tools = directory / "root" / "tools"
        self.helper = tools / HELPER
        self.prefix = tools / "toolchain" / "mingw64"
        self.caller = directory / "caller"
        self.headers = directory / "Vulkan headers"
        stubs = directory / "stubs"
        for path in (
            self.prefix / "bin", self.caller, self.headers / "vulkan",
            self.headers / "vk_video", stubs,
        ):
            path.mkdir(parents=True)
        shutil.copyfile(TOOLS / HELPER, self.helper)
        (self.headers / "vulkan" / "vulkan.h").write_text(HEADER)

        self.archive = self.caller / "SDL3-fixture.tar.gz"
        archive_bytes = b"synthetic SDL3 source\n"
        self.archive.write_bytes(archive_bytes)
        digest = hashlib.sha256(archive_bytes).hexdigest()
        (self.prefix / ".stamp-sdl3").write_text(f"{self.archive.name} {digest}\n")
        (self.prefix / "bin" / "SDL3.dll").touch()

        self.log = directory / "tool-calls.log"
        for name in ("x86_64-w64-mingw32-gcc", "cmake", "tar"):
            stub = stubs / name
            stub.write_text(
                f'#!/bin/sh\nprintf "%s\\n" {name} >> "$XG_STUB_LOG"\nexit 1\n'
            )
            stub.chmod(0o755)

        self.env = os.environ.copy()
        self.env.pop("SDL3_TARBALL", None)
        self.env.pop("BASH_ENV", None)
        self.env["PATH"] = str(stubs) + os.pathsep + self.env.get("PATH", os.defpath)
        self.env["XG_STUB_LOG"] = str(self.log)

    def check_header_links(self, override):
        result = subprocess.run(
            ["bash", str(self.helper), self.archive.name],
            cwd=self.caller, env={**self.env, "VULKAN_HEADERS": str(override)},
            capture_output=True, text=True, timeout=30,
        )
        if self.log.exists():
            self.fail(f"unexpected tool calls: {self.log.read_text()}")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("SDL3 for MinGW is up to date", result.stdout)
        include = self.prefix / "vulkan" / "include"
        for name in ("vulkan", "vk_video"):
            with self.subTest(link=name):
                link = include / name
                self.assertTrue(link.is_symlink(), link)
                self.assertEqual(link.resolve(), (self.headers / name).resolve())
        self.assertEqual((include / "vulkan" / "vulkan.h").read_text(), HEADER)

    def test_relative_vulkan_headers(self):
        self.check_header_links(os.path.relpath(self.headers, self.caller))

    def test_absolute_vulkan_headers(self):
        self.check_header_links(self.headers)


if __name__ == "__main__":
    unittest.main(verbosity=2)
