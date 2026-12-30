#!/usr/bin/env python3
"""Check the port's effective C/C++ compile options without building the game.

CMake generates the commands from the real target and source declarations.
Only dependency discovery and the Android toolchain are represented by
fixtures, so the check needs neither disc data nor an SDK.
"""

import json
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import pc_sources


ROOT = Path(__file__).resolve().parents[1]
OFF = "-ffp-contract=off"


class FPContract(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        missing = [tool for tool in ("cmake", "ninja", "cc", "c++", "clang", "clang++")
                   if not shutil.which(tool)]
        if missing:
            raise unittest.SkipTest("compile command generation needs " + ", ".join(missing))
        scratch_parent = ROOT / "build"
        scratch_parent.mkdir(exist_ok=True)
        scratch = tempfile.TemporaryDirectory(prefix="xg-fp-contract-", dir=scratch_parent)
        cls.addClassCleanup(scratch.cleanup)
        cls.root = Path(scratch.name)
        cls.port = cls.root / "port"
        cls.port.mkdir()
        cls.cmake_source = (ROOT / "port/CMakeLists.txt").read_text()
        for path in (ROOT / "port").iterdir():
            if path.name != "CMakeLists.txt":
                (cls.port / path.name).symlink_to(path)
        for name in ("src", "include", "engine", "tools", "config"):
            (cls.root / name).symlink_to(ROOT / name)
        pc_sources.write(cls.root / "build/pc/sources.cmake")
        cls.modules = {ver: pc_sources.modules(ver.lower()) for ver in ("US", "JP")}

        (cls.root / "SDL3Config.cmake").write_text("add_library(SDL3::SDL3 INTERFACE IMPORTED)\n")
        (cls.root / "FindVulkan.cmake").write_text(
            "add_library(Vulkan::Headers INTERFACE IMPORTED)\n"
            "add_executable(Vulkan::glslc IMPORTED)\n"
            'set_property(TARGET Vulkan::glslc PROPERTY IMPORTED_LOCATION "${CMAKE_COMMAND}")\n'
            "set(Vulkan_FOUND TRUE)\n"
        )
        (cls.root / "android.cmake").write_text(
            # The NDK's legacy toolchain uses system version 1 to bypass
            # CMake's own NDK discovery. No Android link runs in this fixture.
            "set(CMAKE_SYSTEM_NAME Android)\n"
            "set(CMAKE_SYSTEM_VERSION 1)\n"
            "set(CMAKE_SYSTEM_PROCESSOR aarch64)\n"
            "set(ANDROID_ABI arm64-v8a)\n"
            "set(CMAKE_ANDROID_ARCH_ABI arm64-v8a)\n"
            "set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)\n"
            "set(CMAKE_C_COMPILER clang)\n"
            "set(CMAKE_CXX_COMPILER clang++)\n"
            "set(CMAKE_C_COMPILER_TARGET aarch64-linux-android24)\n"
            "set(CMAKE_CXX_COMPILER_TARGET aarch64-linux-android24)\n"
        )
        for region in ("us", "jp"):
            tables = cls.root / "tables" / region
            tables.mkdir(parents=True)
            (tables / "asm-layout.json").touch()
            for system in ("linux-x86_64", "android-aarch64"):
                for engine in ("original", "enhanced"):
                    config = tables / f"{engine}-{system}"
                    config.mkdir()
                    (config / "facts.json").touch()

    def configure(self, name, source, platform="linux", region="US", engine="original", initial_cache=None):
        (self.port / "CMakeLists.txt").write_text(source)
        build = self.root / name
        options = [
            f"-DCMAKE_MODULE_PATH={self.root}", f"-DSDL3_DIR={self.root}",
            f"-DPython3_EXECUTABLE={sys.executable}",
            "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON", "-DCMAKE_BUILD_TYPE=Release",
            "-DXG_LINK_FROM=tables", f"-DXG_LINK_TABLES={self.root / 'tables'}",
            f"-DXG_VERSION={region}", f"-DXG_ENGINE={engine}", "-DXG_EXTRAS=ON",
            "-DXG_GLSLANG=OFF", "-DXG_DAV1D=OFF", "-DXG_STATE_SCHEMA=ON",
            f"-DXG_DWARFDUMP={shutil.which('cmake')}", "-DXG_DIST=ON",
            "-DXG_FORTIFY_LINKS=ON",
        ]
        if platform == "android":
            options += [f"-DCMAKE_TOOLCHAIN_FILE={self.root / 'android.cmake'}",
                        "-DXG_SHARED=ON", "-DXG_LTO=OFF", "-DXG_UPDATER=OFF"]
        else:
            options += ["-DCMAKE_SYSTEM_NAME=Linux", "-DCMAKE_SYSTEM_PROCESSOR=x86_64"]
        if engine == "both":
            options += ["-DXG_BOTH_RELEASES=ON"]
        if initial_cache:
            # Use the top-level build's exact options for its Linux engine parts.
            options = ["-C", str(initial_cache)]
        result = subprocess.run(
            ["cmake", "-S", str(self.port), "-B", str(build), "-G", "Ninja", *options],
            cwd=ROOT, capture_output=True, text=True, timeout=90,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return json.loads((build / "compile_commands.json").read_text())

    def verify_commands(self, commands, region, *extra_targets):
        targets = set()
        languages = set()
        failures = []
        for entry in commands:
            source = Path(entry["file"])
            args = shlex.split(entry["command"])
            # CMake emits -x for sources with an explicit LANGUAGE property.
            if "-x" in args:
                language = args[args.index("-x") + 1]
            elif source.suffix in {".c", ".i", ".m"}:
                language = "c"
            elif source.suffix in {".C", ".M", ".cc", ".cp", ".cpp", ".cxx", ".c++", ".CPP", ".ii",
                                   ".mm", ".mpp", ".ixx", ".cppm", ".ccm", ".cxxm", ".c++m"}:
                language = "c++"
            else:
                continue
            if language not in {"c", "c++"}:
                continue
            languages.add(language)
            output = args[args.index("-o") + 1]
            target = re.search(r"(?:^|/)CMakeFiles/([^/]+)\.dir/", output)
            self.assertIsNotNone(target, output)
            targets.add(target[1])
            flags = [arg for arg in args if arg.startswith("-ffp-contract=")]
            if not flags or flags[-1] != OFF:
                failures.append(f"{target[1]} {source.name}: {' '.join(flags) or 'missing -ffp-contract'}")
        expected = {"platform", "ui", "game_generated", *extra_targets}
        expected.update(f"{prefix}_{module}" for module in self.modules[region]
                        for prefix in ("game", "gen"))
        self.assertEqual(expected - targets, set(), "missing compile targets")
        self.assertEqual(languages, {"c", "c++"})
        return failures

    def test_port_configurations(self):
        for region in ("US", "JP"):
            for engine in ("original", "enhanced"):
                name = f"android-{region}-{engine}"
                with self.subTest(configuration=name):
                    commands = self.configure(name, self.cmake_source, "android", region, engine)
                    failures = self.verify_commands(commands, region, "xgloader")
                    self.assertFalse(failures, "\n".join(failures[:20]))

        with self.subTest(configuration="linux"):
            commands = self.configure("linux", self.cmake_source, engine="both")
            failures = self.verify_commands(commands, "US", "xenogears", "xg_shared_data")
            self.assertFalse(failures, "\n".join(failures[:20]))
        for part, region in (("enhanced", "US"), ("jp", "JP"), ("jp-enhanced", "JP")):
            with self.subTest(configuration=f"linux-{part}"):
                cache = self.root / "linux" / f"{part}-options.cmake"
                commands = self.configure(f"linux-{part}", self.cmake_source, initial_cache=cache)
                failures = self.verify_commands(commands, region, "xenogears", "xg_shared_data")
                self.assertFalse(failures, "\n".join(failures[:20]))

    def test_shared_shader_inputs_and_link(self):
        self.configure("plain", self.cmake_source, engine="both")
        build = self.root / "plain"
        subprocess.run(["cmake", "-S", str(self.port), "-B", str(build), "-DXG_PACK_SHADERS=OFF"],
                       check=True, capture_output=True)
        inputs = subprocess.check_output(["ninja", "-C", str(build), "-t", "query",
                                          "CMakeFiles/xg_shared_data.dir/src/shared/spv_shared.c.o"], text=True)
        self.assertIn("gpu_shaders/draw.vert.spv.inc", inputs)
        self.assertIn("gpu_shaders/xg_spv_plain.inc", inputs)
        self.assertNotIn("gpu_shaders/xg_spv_pack.inc", inputs)

    def test_android_shader_link(self):
        self.configure("android-link", self.cmake_source, "android")
        commands = subprocess.check_output(["ninja", "-C", str(self.root / "android-link"), "-t", "commands",
                                            "libxgshaders.so"], text=True)
        self.assertIn("-Wl,-z,relro,-z,now", commands.splitlines()[-1])

    def test_cmake_regressions(self):
        mutations = {
            "missing": ('\nset_property(TARGET game_main PROPERTY COMPILE_OPTIONS "")\n',
                        r"game_main .*: missing -ffp-contract"),
            "fast": ("\ntarget_compile_options(gen_main PRIVATE -ffp-contract=fast)\n",
                     r"gen_main .*: -ffp-contract=off -ffp-contract=fast"),
            "on": ("\nset_property(SOURCE third_party/puff/puff.c APPEND PROPERTY COMPILE_OPTIONS -ffp-contract=on)\n",
                   r"platform puff\.c: -ffp-contract=off -ffp-contract=on"),
        }
        source = self.cmake_source + "".join(mutation for mutation, _ in mutations.values())
        commands = self.configure("mutations", source)
        failures = "\n".join(self.verify_commands(commands, "US"))
        for name, (_, diagnostic) in mutations.items():
            with self.subTest(mutation=name):
                self.assertRegex(failures, diagnostic)

    def test_android_packaging_wiring(self):
        script = (ROOT / "tools/build_android.sh").read_text()
        commands = re.sub(r"\\\n\s*", " ", script)
        # Read the array immediately before the game configure. The GPU test
        # configure uses "$tests" and supplies its own overrides.
        configure = re.findall(
            r'(?m)^[ \t]*native_options=\(([^)]*)\)[ \t]*\n'
            r'[ \t]*cmake -S port -B "\$b" ([^\n]+)$', commands,
        )
        self.assertEqual(len(configure), 1)
        array, command = configure[0]
        args = shlex.split(command, comments=True)
        expansion = args.index("${native_options[@]}") if "${native_options[@]}" in args else None
        self.assertIsNotNone(expansion, "game configure must expand native_options")
        args[expansion:expansion + 1] = shlex.split(array, comments=True)
        definitions = {}
        for arg in args:
            if arg.startswith("-D") and "=" in arg:
                key, value = arg[2:].split("=", 1)
                definitions[key.split(":", 1)[0]] = value
        self.assertEqual(definitions.get("CMAKE_TOOLCHAIN_FILE"), "$TOOLCHAIN")
        self.assertEqual(definitions.get("ANDROID_ABI"), "$abi")
        self.assertEqual(definitions.get("XG_SHARED"), "ON")
        self.assertEqual(definitions.get("XG_DIST"), "$DIST")
        self.assertRegex(script, r"(?m)^\[ .* \] \|\| ABIS=\([^\n]*\barm64-v8a\b")
        self.assertRegex(script, r'(?m)^TOOLCHAIN="\$NDK/build/cmake/android\.toolchain\.cmake"$')
        self.assertRegex(script, r'(?m)^for abi in "\$\{ABIS\[@\]\}"; do\n(?:(?!^done\b)[\s\S])*?cmake -S port -B')
        self.assertIn('cmake --build "$b" --target xenogears_game xgloader', script)
        self.assertIn('cp -f "$b/$lib" "$b/libxgloader.so" "$OUT/jniLibs/$abi/"', script)
        self.assertRegex(commands, r'(?m)^\s*"\$GRADLE" -p port/android .* -Pxg\.jniLibs="\$OUT/jniLibs" -Pxg\.abis="\$abi"')

        gradle = (ROOT / "port/android/app/build.gradle").read_text()
        self.assertRegex(gradle, r"(?m)^def jniLibsDir = providers\.gradleProperty\('xg\.jniLibs'\)")
        self.assertRegex(gradle, r"(?m)^def abis = providers\.gradleProperty\('xg\.abis'\)")
        self.assertRegex(gradle, r"(?m)sourceSets\s*\{\s*main\s*\{[^\n]*\n"
                                r"(?![ \t]*\})(?:[^\n]*\n(?![ \t]*\}))*?"
                                r"[ \t]*jniLibs\.srcDirs\s*=\s*\[jniLibsDir\]")
        self.assertRegex(gradle, r"splits\s*\{\s*abi\s*\{[^}]*include\(\*abis\)")


if __name__ == "__main__":
    unittest.main()
