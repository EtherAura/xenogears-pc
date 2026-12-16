"""Exercise the Windows builder with host-only CMake and audit fixtures."""

import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path


CMAKE_STUB = """#!/usr/bin/env python3
import os
import shutil
import sys
from pathlib import Path

args = sys.argv[1:]
with Path("calls.log").open("a") as log:
    print(args[0], file=log)
if args[0] == "-S":
    build = Path(args[args.index("-B") + 1])
    build.mkdir(exist_ok=True)
    cache = build / "CMakeCache.txt"
    values = {
        "XG_WRITE_LINK_TABLES": "OFF",
        "SDL3_DIR:PATH": str(Path.cwd() / "tools/toolchain/mingw64/lib/cmake/SDL3"),
    }
    if cache.exists():
        values.update(line.split("=", 1) for line in cache.read_text().splitlines())
    values.update(arg[2:].split("=", 1) for arg in args if arg.startswith("-D"))
    cache.write_text("".join(f"{key}={value}\\n" for key, value in values.items()))
elif args[0] == "--build":
    assert (Path(args[1]) / "CMakeCache.txt").is_file()
    if os.environ.get("FAIL_STEP") == "build":
        sys.exit(42)
elif args[0] == "--install":
    cache = Path(args[1]) / "CMakeCache.txt"
    values = dict(line.split("=", 1) for line in cache.read_text().splitlines())
    prefix = Path(values["SDL3_DIR:PATH"]).parents[2]
    stage = Path(args[args.index("--prefix") + 1])
    stage.mkdir()
    (stage / "xenogears.exe").write_text("new executable")
    shutil.copyfile(prefix / "bin/SDL3.dll", stage / "SDL3.dll")
else:
    sys.exit(f"unexpected cmake arguments: {args}")
"""

AUDIT_STUB = """\
import os
import sys
from pathlib import Path

assert sys.argv[1] == "--dist"
with Path("calls.log").open("a") as log:
    print("audit", file=log)
if os.environ.get("FAIL_STEP") == "audit":
    sys.exit(43)
"""


class WindowsBuilderTests(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory(prefix="windows builder ", dir=Path.cwd())
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        tools = self.root / "tools"
        tools.mkdir()
        self.builder = tools / "build_windows.sh"
        shutil.copyfile(Path(__file__).with_name(self.builder.name), self.builder)

        cmake = tools / "cmake"
        cmake.write_text(CMAKE_STUB)
        cmake.chmod(0o755)
        for dependency in ("sdl3", "glslang", "dav1d"):
            helper = tools / f"build_{dependency}_mingw.sh"
            helper.write_text("#!/bin/bash\nexit 0\n")
            helper.chmod(0o755)
        (tools / "pc_sources.py").touch()
        (tools / "payloadcheck.py").write_text(AUDIT_STUB)
        self.make_sdl3_package(self.root / "tools/toolchain/mingw64", b"bundled DLL", b"bundled licence")
        imgui_license = self.root / "port/third_party/imgui/LICENSE.txt"
        imgui_license.parent.mkdir(parents=True)
        imgui_license.touch()

        self.build = self.root / "fixture build"
        self.output = self.root / "fixture output"
        self.env = dict(os.environ, XG_WIN_BUILD=str(self.build), PATH=f"{tools}{os.pathsep}{os.defpath}")

    def make_sdl3_package(self, prefix, dll_bytes, license_bytes):
        package_dir = prefix / "lib/cmake/SDL3"
        package_dir.mkdir(parents=True)
        dll = prefix / "bin/SDL3.dll"
        dll.parent.mkdir(parents=True)
        dll.write_bytes(dll_bytes)
        license_file = prefix / "share/licenses/SDL3/LICENSE.txt"
        license_file.parent.mkdir(parents=True)
        license_file.write_bytes(license_bytes)
        return package_dir

    def seed_sdl3_dir(self, package_dir):
        self.build.mkdir(exist_ok=True)
        (self.build / "CMakeCache.txt").write_text(f"SDL3_DIR:PATH={package_dir}\n")

    def run_builder(self, *flags, fail_step=""):
        return subprocess.run(
            ["bash", str(self.builder), *flags, str(self.output)],
            cwd=self.root,
            env=dict(self.env, FAIL_STEP=fail_step),
            capture_output=True,
            text=True,
            timeout=30,
        )

    def test_stages_selected_sdl3_license(self):
        cases = (
            ("bundled", b"bundled DLL", b"bundled licence"),
            ("alternate", b"alternate DLL", b"alternate licence"),
        )
        for package, dll_bytes, license_bytes in cases:
            with self.subTest(package=package):
                if package == "alternate":
                    package_dir = self.make_sdl3_package(
                        self.root / "alternate SDL3 prefix", dll_bytes, license_bytes,
                    )
                    self.seed_sdl3_dir(package_dir)
                result = self.run_builder()
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertEqual((self.output / "SDL3.dll").read_bytes(), dll_bytes)
                self.assertEqual((self.output / "LICENSE-SDL3.txt").read_bytes(), license_bytes)

    def test_missing_selected_sdl3_license_fails(self):
        prefix = self.root / "alternate SDL3 prefix"
        self.seed_sdl3_dir(self.make_sdl3_package(prefix, b"alternate DLL", b"alternate licence"))
        (prefix / "share/licenses/SDL3/LICENSE.txt").unlink()

        result = self.run_builder()

        self.assertNotEqual(result.returncode, 0)
        self.assertIn("SDL3 licence not found", result.stderr)

    def test_write_tables_resets_on_reuse(self):
        cache = self.build / "CMakeCache.txt"
        for flags, expected in ((["--write-tables"], "ON"), ([], "OFF")):
            result = self.run_builder(*flags)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            values = dict(line.split("=", 1) for line in cache.read_text().splitlines())
            self.assertEqual(values["XG_WRITE_LINK_TABLES"], expected, f"builder flags: {flags}")

    def test_clears_stage_only_after_build_and_audit(self):
        log = self.root / "calls.log"
        seeded = {"marker.txt": "previous stage", "obsolete.exe": "old executable"}
        cases = (
            ("build", 42, ["-S", "--build"]),
            ("audit", 43, ["-S", "--build", "audit"]),
            ("", 0, ["-S", "--build", "audit", "--install"]),
        )
        for fail_step, status, calls in cases:
            with self.subTest(fail_step=fail_step):
                self.output.mkdir(exist_ok=True)
                for name, contents in seeded.items():
                    (self.output / name).write_text(contents)
                log.write_text("")
                flags = [] if fail_step == "build" else ["--dist"]
                result = self.run_builder(*flags, fail_step=fail_step)
                self.assertEqual(result.returncode, status, result.stdout + result.stderr)
                self.assertEqual(log.read_text().splitlines(), calls)
                if status:
                    self.assertTrue(self.output.is_dir(), "previous stage was removed")
                    self.assertEqual(
                        {path.name: path.read_text() for path in self.output.iterdir()},
                        seeded,
                    )
                else:
                    self.assertEqual((self.output / "xenogears.exe").read_text(), "new executable")
                    for name in seeded:
                        self.assertFalse((self.output / name).exists(), name)


if __name__ == "__main__":
    unittest.main()
