#!/usr/bin/env python3
"""Exercise build freshness checks on disposable builds."""

import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
GUARD = "Release builds require XG_PORTABLE_SLOTS and XG_STATE_SCHEMA"
AFTER_GUARD = "fixture reached the include after the release guard"


class StaleBuildInputs(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="xg-stale-inputs-", dir=ROOT)
        self.addCleanup(temp.cleanup)
        self.tree = Path(temp.name)

    def write(self, name, contents):
        path = self.tree / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(contents)
        return path

    def run_tool(self, *args, env=None, stderr=subprocess.STDOUT):
        return subprocess.run(
            [str(ROOT / "tools/yield.sh"), *map(str, args)], cwd=self.tree,
            env={**(os.environ if env is None else env), "GIT_OPTIONAL_LOCKS": "0"},
            stdout=subprocess.PIPE, stderr=stderr, text=True, timeout=60,
        )

    def test_release_refuses_reused_off_cache_and_names_the_cure(self):
        self.write("port/CMakeLists.txt", (ROOT / "port/CMakeLists.txt").read_text())
        self.write("build/pc/sources.cmake", "")
        self.write("port/cmake/game-modules.cmake", "")
        sdl = self.write("sdl/SDL3Config.cmake", "add_library(SDL3::SDL3 INTERFACE IMPORTED)\n")
        self.write("port/src/gpu/gpu.cmake", f'message(FATAL_ERROR "{AFTER_GUARD}")\n')
        configure = [
            "cmake", "-S", "port", "-B", "build/reused", "-G", "Ninja",
            f"-DSDL3_DIR={sdl.parent}", "-DXG_GLSLANG=OFF", "-DXG_DAV1D=OFF",
        ]
        seed = self.run_tool(*configure, "-DXG_DIST=OFF", "-DXG_STATE_SCHEMA=OFF")
        self.assertIn(AFTER_GUARD, seed.stdout)
        cache = self.tree / "build/reused/CMakeCache.txt"
        self.assertIn("XG_PORTABLE_SLOTS:BOOL=OFF", cache.read_text())
        release = self.run_tool(*configure, "-DXG_DIST=ON")
        self.assertNotEqual(release.returncode, 0)
        diagnostic = " ".join(release.stdout.split())
        for wording in (GUARD, "cached OFF", "-DXG_PORTABLE_SLOTS=ON",
                        "-DXG_STATE_SCHEMA=ON", "fresh build directory"):
            self.assertIn(wording, diagnostic)
        self.assertNotIn(AFTER_GUARD, release.stdout)

        schema_on = ["-DXG_STATE_SCHEMA=ON", f"-DXG_DWARFDUMP={shutil.which('cmake')}"]
        slots_off = self.run_tool(*configure, "-DXG_DIST=ON", *schema_on)
        self.assertNotEqual(slots_off.returncode, 0)
        self.assertIn(GUARD, " ".join(slots_off.stdout.split()))
        self.assertNotIn(AFTER_GUARD, slots_off.stdout)

        schema_off = self.run_tool(*configure, "-DXG_DIST=ON", "-DXG_STATE_SCHEMA=OFF",
                                   "-DXG_PORTABLE_SLOTS=ON")
        self.assertNotEqual(schema_off.returncode, 0)
        self.assertIn(GUARD, " ".join(schema_off.stdout.split()))
        self.assertNotIn(AFTER_GUARD, schema_off.stdout)

        fixed = self.run_tool(*configure, "-DXG_DIST=ON", *schema_on, "-DXG_PORTABLE_SLOTS=ON")
        self.assertIn(AFTER_GUARD, fixed.stdout)
        self.assertNotIn(GUARD, fixed.stdout)

    def test_pc_link_regenerates_missing_reports(self):
        port_cmake = (ROOT / "port/CMakeLists.txt").read_text()
        outputs = re.search(r"^set\(XG_GEN_DIR .*?^endforeach\(\)", port_cmake, re.M | re.S)[0]
        producer = re.search(
            r"^set\(XG_PLATFORM_NAMES .*?^add_custom_command\(\n    OUTPUT \$\{XG_GEN_OUTPUTS\}.*?^\)",
            port_cmake, re.M | re.S,
        )[0]
        consumer = re.search(r"^add_library\(game_generated .*\)$", port_cmake, re.M)[0]
        reports = ("stubs.txt", "tails.txt", "unconverted.txt", "report.txt")
        self.write("tools/pc_macho.py", "")
        self.write("tools/pc_link.py", f"""\
import subprocess
import sys
from pathlib import Path

if sys.argv[1] == "platform-names":
    names = Path(sys.argv[2])
    listed = subprocess.run(["nm", "-j", *sys.argv[3:]], capture_output=True, text=True, check=True).stdout
    if not names.exists() or names.read_text() != listed:
        names.write_text(listed)
    sys.exit(0)
outdir = Path(sys.argv[7])
outdir.mkdir(parents=True, exist_ok=True)
for name in ("stubs.c", "modules.c"):
    (outdir / name).write_text("/* fixture */\\n")
for name in {reports!r}:
    (outdir / name).write_text("report\\n")
""")
        self.write("port/platform.c", "int fixture_platform(void) { return 0; }\n")
        self.write("port/CMakeLists.txt", f"""\
cmake_minimum_required(VERSION 3.25)
project(pc_link_fixture C)
set(XG_ROOT "${{CMAKE_CURRENT_SOURCE_DIR}}/..")
set(XG_GAME_ROOT "${{XG_ROOT}}")
set(XG_VERSION_LOWER us)
set(XG_PROBE_CC "${{CMAKE_C_COMPILER}}")
add_executable(Python3::Interpreter IMPORTED)
set_property(TARGET Python3::Interpreter PROPERTY IMPORTED_LOCATION "{sys.executable}")
add_library(platform OBJECT platform.c)
{outputs}
{producer}
{consumer}
""")

        result = self.run_tool("cmake", "-S", "port", "-B", "build", "-G", "Ninja")
        self.assertEqual(result.returncode, 0, result.stdout)
        build = ("ninja", "-C", "build", "game_generated")
        result = self.run_tool(*build)
        self.assertEqual(result.returncode, 0, result.stdout)

        for name in reports:
            with self.subTest(report=name):
                path = self.tree / "build/gen" / name
                path.unlink()
                result = self.run_tool(*build)
                self.assertEqual(result.returncode, 0, result.stdout)
                self.assertTrue(path.is_file(), result.stdout)
                repeat = self.run_tool(*build)
                self.assertEqual(repeat.returncode, 0, repeat.stdout)
                self.assertIn("no work to do", repeat.stdout)

        # The platform layer's objects: a change within its functions runs no more than the reading of its names.
        for change, code, runs in (("a function's code", "int fixture_platform(void) { return 1; }\n", False),
                                   ("a new function", "int fixture_platform(void) { return 1; }\n"
                                                      "int fixture_added(void) { return 2; }\n", True)):
            with self.subTest(change=change):
                self.write("port/platform.c", code)
                result = self.run_tool(*build)
                self.assertEqual(result.returncode, 0, result.stdout)
                self.assertIn("Reading the platform layer's names", result.stdout)
                self.assertEqual("Generating stubs" in result.stdout, runs, result.stdout)
                repeat = self.run_tool(*build)
                self.assertIn("no work to do", repeat.stdout)

    def test_pc_link_regenerates_when_handwritten_metadata_changes(self):
        port_cmake = (ROOT / "port/CMakeLists.txt").read_text()
        inputs = re.search(r"^file\(GLOB XG_PCLINK_INPUTS CONFIGURE_DEPENDS\n.*?\)$",
                           port_cmake, re.M | re.S)[0]
        original = "names:\n  - fixture_first\n"
        updated = original + "  - fixture_second\n"
        metadata = self.write("config/handwritten.yaml", original)
        writer = self.write("tools/write_marker.py", """\
import sys
from pathlib import Path

Path(sys.argv[2]).write_bytes(Path(sys.argv[1]).read_bytes())
""")
        self.write("port/CMakeLists.txt", f"""\
cmake_minimum_required(VERSION 3.25)
project(pc_link_inputs_fixture NONE)
set(XG_ROOT "${{CMAKE_CURRENT_SOURCE_DIR}}/..")
set(XG_VERSION_LOWER us)
{inputs}
add_custom_command(
    OUTPUT marker.txt
    COMMAND "{sys.executable}" "{writer}" "{metadata}" marker.txt
    DEPENDS ${{XG_PCLINK_INPUTS}} "{writer}"
    VERBATIM)
add_custom_target(generate ALL DEPENDS marker.txt)
""")

        result = self.run_tool("cmake", "-S", "port", "-B", "build", "-G", "Ninja")
        self.assertEqual(result.returncode, 0, result.stdout)
        build = ("ninja", "-C", "build")
        result = self.run_tool(*build)
        self.assertEqual(result.returncode, 0, result.stdout)
        marker = self.tree / "build/marker.txt"
        self.assertEqual(marker.read_text(), original)

        repeat = self.run_tool(*build)
        self.assertEqual(repeat.returncode, 0, repeat.stdout)
        self.assertIn("no work to do", repeat.stdout)

        metadata.write_text(updated)
        result = self.run_tool(*build)
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertEqual(marker.read_text(), updated, result.stdout)

    def test_android_gate_checks_only_current_libraries(self):
        # Use the port's target definitions and generators with small inputs.
        port_cmake = (ROOT / "port/CMakeLists.txt").read_text()
        producers = "\n".join(
            re.search(rf"^add_custom_target\({name}\n.*?^    VERBATIM\)", port_cmake,
                      re.M | re.S)[0]
            for name in ("ui_buildinfo", "ui_buildrev", "netplay_compat")
        )
        for file in ("port/cmake/buildinfo.cmake", "port/cmake/buildrev.cmake", "tools/netplay_compat.py"):
            self.write(file, (ROOT / file).read_text())
        license_file = self.write("imgui/LICENSE.txt", "fixture license\n")
        self.write("port/COPYING", "fixture port license\n")
        self.write("port/third_party/jukebox-font/LICENSE.txt", "fixture font license\n")
        self.write("port/third_party/libchdr/LICENSES.txt", "fixture libchdr licenses\n")
        self.write("port/third_party/qrcodegen/LICENSE.txt", "fixture QR code license\n")
        self.write("port/third_party/rcheevos/LICENSE", "fixture rcheevos license\n")
        netplay_input = self.write("include/fixture.h", "#define FIXTURE 1\n")
        cmakelists = self.write("port/CMakeLists.txt", f"""\
cmake_minimum_required(VERSION 3.25)
project(payload_fixture C CXX)
set(XG_ROOT "${{CMAKE_CURRENT_SOURCE_DIR}}/..")
set(XG_VERSION US)
set(XG_ENGINE_OWN original)
set(XG_IMGUI_DIR "{license_file.parent}")
set(Python3_EXECUTABLE "{sys.executable}")
{producers}
file(GLOB sources CONFIGURE_DEPENDS "*.c")
add_library(ui OBJECT ui.cpp)
add_library(platform OBJECT platform.cxx)
add_dependencies(ui ui_buildinfo ui_buildrev)
add_dependencies(platform netplay_compat)
set_property(TARGET ui platform PROPERTY POSITION_INDEPENDENT_CODE ON)
target_include_directories(ui PRIVATE "${{CMAKE_BINARY_DIR}}/gen")
target_include_directories(platform PRIVATE "${{CMAKE_BINARY_DIR}}/gen")
add_library(xenogears_game SHARED ${{sources}} $<TARGET_OBJECTS:ui> $<TARGET_OBJECTS:platform>)
set_target_properties(xenogears_game PROPERTIES OUTPUT_NAME xenogears-us)
""")
        ui_source = self.write("port/ui.cpp", '#include "ui_buildinfo.h"\n#include "ui_buildrev.h"\n'
                               'const char *type() { return XG_BUILD_TYPE; }\nconst char *rev() { return XG_BUILD_REV; }\n')
        self.write("port/platform.cxx", '#include "netplay_compat.h"\n'
                   'unsigned long long compat() { return XG_NETPLAY_COMPAT; }\n')
        source = self.write("port/game.c", "int fixture(void) { return 0; }\n")
        build = "build/android/fixture-us"
        lib = f"{build}/libxenogears-us.so"
        for command in (("cmake", "-S", "port", "-B", build, "-G", "Ninja"),
                        ("ninja", "-C", build, "xenogears_game")):
            result = self.run_tool(*command)
            self.assertEqual(result.returncode, 0, result.stdout)

        artifacts = [self.tree / build / name for name in
                     ("gen/ui_buildinfo.h", "gen/ui_buildrev.h", "gen/netplay_compat.h", Path(lib).name)]
        before = [(path.read_bytes(), path.stat().st_mtime_ns) for path in artifacts]
        repeat = self.run_tool("ninja", "-C", build, "-v", "xenogears_game")
        self.assertEqual(repeat.returncode, 0, repeat.stdout)
        self.assertIn("buildinfo.cmake", repeat.stdout)
        self.assertIn("buildrev.cmake", repeat.stdout)
        self.assertIn("netplay_compat.py", repeat.stdout)
        self.assertEqual(before, [(path.read_bytes(), path.stat().st_mtime_ns) for path in artifacts])

        shutil.copyfile(ROOT / "tools/gates.sh", self.tree / "tools/gates.sh")
        shutil.copyfile(ROOT / "tools/android_payload_current.py", self.tree / "tools/android_payload_current.py")
        for args in ((), (lib,)):
            with self.subTest(args=args):
                result = self.run_tool(sys.executable, "tools/android_payload_current.py", *args,
                                       stderr=subprocess.PIPE)
                self.assertNotEqual(result.returncode, 0, result.stderr)
                self.assertNotIn("Traceback", result.stdout + result.stderr)
                self.assertEqual(result.stderr, "usage: tools/android_payload_current.py <library> <scratch-dir>\n")

        self.write("tools/payloadcheck.py", f"""\
import os
import sys
assert sys.argv[1:] == ["--build", {build!r}, "--exe", {lib!r}], sys.argv
print("fixture payload checker reached")
if os.environ["FIXTURE_PAYLOAD_FAIL"] == "1":
    sys.exit(1)
print("payload ok")
""")
        out = self.tree / "gate-logs"

        def snapshot():
            return {p: (p.stat().st_mtime_ns, p.read_bytes())
                    for p in (self.tree / build).rglob("*") if p.is_file()}

        def gate(fail=False):
            before = snapshot()
            env = {**os.environ, "XG_GATES_OUT": str(out), "XG_GATES_ONLY": "",
                   "XG_GATES_REQUIRE": "", "XG_BUILD_LOCK": str(self.tree / "build.lock"),
                   "FIXTURE_PAYLOAD_FAIL": str(int(fail))}
            result = self.run_tool("bash", "tools/gates.sh", "--only", "payload-android",
                                   "--no-ninja", "--no-tests", env=env)
            self.assertEqual(before, snapshot(), "freshness probe modified the build")
            return result, (out / "payload-android.txt").read_text()

        def accepts():
            result, log = gate()
            self.assertEqual(result.returncode, 0, result.stdout + log)
            self.assertIn("ok    payload-android", result.stdout)
            self.assertIn("fixture payload checker reached", log)
            self.assertIn("payload ok", log)

        accepts()
        result, log = gate(fail=True)
        self.assertNotEqual(result.returncode, 0, result.stdout + log)
        self.assertIn("FAIL  payload-android", result.stdout)
        self.assertIn("fixture payload checker reached", log)

        def rejects(reason, diagnostic):
            with self.subTest(reason=reason):
                result, log = gate()
                self.assertNotEqual(result.returncode, 0, result.stdout + log)
                self.assertIn("FAIL  payload-android", result.stdout)
                self.assertIn("stale or unverifiable Android library", log)
                self.assertNotIn("fixture payload checker reached", log)
                self.assertNotIn("payload ok", log)
                self.assertIn(diagnostic, log)

        manifest = self.tree / build / "build.ninja"
        stamp = manifest.stat()
        contents = manifest.read_text()

        def rejects_manifest(old, new, diagnostic):
            changed = contents.replace(old, new, 1)
            self.assertNotEqual(changed, contents, old)
            try:
                manifest.write_text(changed)
                rejects(old, diagnostic)
            finally:
                manifest.write_text(contents)
                os.utime(manifest, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
            accepts()

        rejects_manifest("-DVERSION=US", "-DVERSION", "malformed ui_buildinfo definition '-DVERSION'")
        for name in ("ui_buildinfo", "ui_buildrev", "netplay_compat"):
            rejects_manifest(f"build CMakeFiles/{name} gen/{name}.h",
                             f"build gen/{name}.h CMakeFiles/{name}",
                             f"unrecognized Ninja {name} edge")

        for path, producer in ((license_file, "ui_buildinfo"), (netplay_input, "netplay_compat")):
            original = path.read_bytes()
            path.write_bytes(original + b"// changed\n")
            rejects(producer, f"{producer} would change")
            path.write_bytes(original)
        revision = artifacts[1].read_bytes()  # (as built from another commit)
        stamp_of = artifacts[1].stat()
        artifacts[1].write_bytes(revision.replace(b"XG_BUILD_REV \"", b"XG_BUILD_REV \"other-"))
        rejects("ui_buildrev", "ui_buildrev would change")
        artifacts[1].write_bytes(revision)
        os.utime(artifacts[1], ns=(stamp_of.st_atime_ns, stamp_of.st_mtime_ns))

        added = self.write("port/added.c", "int added(void) { return 1; }\n")
        rejects("glob", "CMake glob inputs changed")
        added.unlink()
        for path, reason, diagnostic in ((source, "source", "Building C object"),
                                         (ui_source, "source with generator dependency", "Building CXX object"),
                                         (artifacts[0], "header newer than consumers", "Building CXX object"),
                                         (artifacts[1], "revision newer than consumers", "Building CXX object"),
                                         (cmakelists, "configure", "Re-running CMake")):
            original = path.stat()
            newer = (self.tree / lib).stat().st_mtime_ns + 1_000_000_000
            os.utime(path, ns=(original.st_atime_ns, newer))
            rejects(reason, diagnostic)
            os.utime(path, ns=(original.st_atime_ns, original.st_mtime_ns))
        cache = self.tree / build / "CMakeCache.txt"
        original = cache.read_text()
        cache.write_text(original.replace(f"INTERNAL={self.tree}/port", "INTERNAL=/wrong-tree"))
        rejects("mismatched metadata", "missing or mismatched CMake/Ninja build metadata")
        cache.write_text(original)
        (self.tree / build / "build.ninja").unlink()
        rejects("missing metadata", "missing or mismatched CMake/Ninja build metadata")

    def test_android_gate_runs_independent_audits_and_reports_failures_in_order(self):
        self.write("build/android/fixture-a/libxgshaders.so", "fixture")
        for suffix in ("a", "b", "stale"):
            self.write(f"build/android/fixture-{suffix}/libxenogears-{suffix}.so", "fixture")
        shutil.copyfile(ROOT / "tools/gates.sh", self.write("tools/gates.sh", ""))
        self.write("tools/android_payload_current.py", """\
import sys
sys.exit(int(sys.argv[1].endswith("-stale.so")))
""")
        self.write("tools/payloadcheck.py", """\
import sys
import time
from pathlib import Path

if Path(sys.argv[-1]).name == "libxgshaders.so":
    sys.exit("fixture shader payload found")
variant = Path(sys.argv[-1]).parent.name
partners = {"fixture-a": "fixture-b", "fixture-b": "fixture-a"}
Path(variant).touch()
deadline = time.monotonic() + 10
while not Path(partners[variant]).exists():
    if time.monotonic() >= deadline:
        sys.exit("another audit did not start concurrently")
    time.sleep(0.01)
if variant == "fixture-b":
    sys.exit("fixture payload found")
print("payload ok")
""")
        out = self.tree / "gate-logs"
        env = {**os.environ, "XG_GATES_OUT": str(out), "XG_GATES_ONLY": "",
               "XG_GATES_REQUIRE": "", "XG_BUILD_LOCK": str(self.tree / "build.lock"),
               "XG_YIELD_JOBS": "2"}
        result = self.run_tool("bash", "tools/gates.sh", "--only", "payload-android",
                               "--no-ninja", "--no-tests", env=env)
        log = (out / "payload-android.txt").read_text()
        self.assertEqual(result.returncode, 1, result.stdout + log)
        self.assertIn("FAIL  payload-android 1 of 4", result.stdout)
        self.assertIn("1 stale or unverifiable", result.stdout)
        self.assertEqual(log.splitlines(), [
            "== build/android/fixture-a/libxenogears-a.so",
            "payload ok",
            "== build/android/fixture-b/libxenogears-b.so",
            "fixture payload found",
            "== build/android/fixture-stale/libxenogears-stale.so",
            "stale or unverifiable Android library: build/android/fixture-stale/libxenogears-stale.so",
            "== build/android/fixture-a/libxgshaders.so",
            "fixture shader payload found",
        ])

    def test_yield_preserves_child_exit_status(self):
        # A distinctive status: a swallowed failure (0) or a generic one (1) fails.
        result = self.run_tool(sys.executable, "-c", "raise SystemExit(7)")
        self.assertEqual(result.returncode, 7, result.stdout)

    def test_gpu_lock_requires_a_command(self):
        flock = self.write("probe-bin/flock", "#!/bin/bash\n: > flock-called\nexit 1\n")
        flock.chmod(0o755)
        env = {**os.environ, "PATH": f"{flock.parent}{os.pathsep}{os.defpath}"}
        result = subprocess.run(
            [str(ROOT / "tools/gpu_lock.sh")], cwd=self.tree, env=env,
            capture_output=True, text=True, timeout=5,
        )
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertEqual(result.stderr, "usage: tools/gpu_lock.sh <command...>\n")
        self.assertFalse((self.tree / "flock-called").exists())

    def run_yield_probe(self, child, limit, args=None, *, absolute=False):
        # Use NUL delimiters for argv checks so embedded newlines stay intact.
        delimiter = r"\n" if args is None else r"\0"
        probe = self.write(f"probe-bin/{child}", f"""\
#!/bin/bash
printf '%s{delimiter}' "$XG_YIELD_JOBS" "$CMAKE_BUILD_PARALLEL_LEVEL" "$MAKEFLAGS" "$@" > budget
""")
        probe.chmod(0o755)
        record = self.tree / "budget"
        record.unlink(missing_ok=True)
        env = {**os.environ, "PATH": f"{probe.parent}{os.pathsep}{os.defpath}"}
        if limit is None:
            env.pop("XG_YIELD_JOBS", None)
        else:
            env["XG_YIELD_JOBS"] = limit
        command = str(probe) if absolute else child
        result = subprocess.run(
            [str(ROOT / "tools/yield.sh"), command, *(("a target",) if args is None else args)],
            cwd=self.tree,
            env=env, capture_output=True, text=True, timeout=60,
        )
        return result, record

    def test_yield_rejects_invalid_job_limits_before_running_child(self):
        for limit in ("0", "-1", "abc", "2x", " "):
            with self.subTest(limit=limit):
                result, record = self.run_yield_probe("ninja", limit)
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertIn("XG_YIELD_JOBS", result.stderr)
                self.assertIn(limit, result.stderr)
                self.assertFalse(record.exists())

    def test_yield_uses_cpu_default_for_unset_and_empty_job_limits(self):
        cpus = subprocess.check_output([shutil.which("nproc", path=os.defpath)],
                                       text=True)
        jobs = str(max(int(cpus) // 4, 2))
        for limit in (None, ""):
            with self.subTest(limit=limit):
                result, record = self.run_yield_probe("record-budget", limit)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(record.read_text().splitlines(),
                                 [jobs, jobs, f"-j{jobs}", "a target"])

    def test_yield_exports_valid_job_limit_and_injects_it_into_ninja(self):
        result, record = self.run_yield_probe("ninja", "3")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(record.read_text().splitlines(),
                         ["3", "3", "-j3", "-j", "3", "a target"])

    def test_yield_finds_only_top_level_ninja_job_options(self):
        cases = (
            (("-f", "-jbuild"), True),
            (("-C", "-jdir"), True),
            (("-fj.ninja",), True),
            (("--", "-jtarget"), True),
            (("-t", "targets", "-j2"), True),
            (("-vttargets", "-j2"), True),
            (("--jobs=2",), True),
            (("--verbose", "-j", "2"), False),
            (("-j", "2"), False),
            (("-j2",), False),
            (("-vj2",), False),
            (("-nj4",), False),
            (("target", "-j2"), False),
            (("-j2", "-t", "targets", "-j4"), False),
        )
        targets = ("one target", "", "two\nlines")
        for absolute in (False, True):
            for options, inject in cases:
                with self.subTest(absolute=absolute, options=options):
                    args = (*options, *targets)
                    result, record = self.run_yield_probe("ninja", "3", args, absolute=absolute)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    budget = ("-j", "3") if inject else ()
                    expected = ("3", "3", "-j3", *budget, *args)
                    self.assertEqual(record.read_bytes(),
                                     b"\0".join(os.fsencode(arg) for arg in expected) + b"\0")

    def run_yield_scheduler_probe(self, with_ionice, *args):
        probe_bin = self.tree / "scheduler-bin"
        probe_bin.mkdir()
        # Keep host scheduler commands off PATH, even when they are installed.
        for tool in ("bash", "basename", "nproc"):
            executable = shutil.which(tool)
            self.assertIsNotNone(executable, f"scheduler probe needs {tool}")
            (probe_bin / tool).symlink_to(Path(executable).resolve())

        probe = self.write("scheduler-bin/nice", f"#!{sys.executable}\n" + """\
import json
import os
import sys

command = os.path.basename(sys.argv[0])
args = sys.argv[1:]
with open("scheduler-calls.jsonl", "a") as record:
    print(json.dumps([command, *args]), file=record)
if command == "nice" and not args:
    print(5)
elif command in ("nice", "ionice"):
    os.execvp(args[2], args[2:])
""")
        probe.chmod(0o755)
        (probe_bin / "record-child").symlink_to(probe.name)
        if with_ionice:
            (probe_bin / "ionice").symlink_to(probe.name)

        result = self.run_tool("record-child", *args,
                               env={"PATH": str(probe_bin), "XG_YIELD_JOBS": "3"})
        self.assertEqual(result.returncode, 0, result.stdout)
        record = self.tree / "scheduler-calls.jsonl"
        return [json.loads(line) for line in record.read_text().splitlines()]

    def test_yield_uses_idle_io_class_when_ionice_is_available(self):
        args = ["a target", "", "two\nlines"]
        calls = self.run_yield_scheduler_probe(True, *args)
        self.assertEqual(calls, [
            ["nice"],
            ["nice", "-n", "14", "ionice", "-c", "3", "record-child", *args],
            ["ionice", "-c", "3", "record-child", *args],
            ["record-child", *args],
        ])

    def test_yield_runs_child_directly_through_nice_without_ionice(self):
        args = ["a target", "", "two\nlines"]
        calls = self.run_yield_scheduler_probe(False, *args)
        self.assertEqual(calls, [
            ["nice"],
            ["nice", "-n", "14", "record-child", *args],
            ["record-child", *args],
        ])

    def test_gcc_link_uses_the_current_yield_budget_only_for_auto_lto(self):
        env = os.environ.copy()
        env.pop("XG_YIELD_JOBS", None)
        # The launcher also runs in an ordinary build of the same tree.
        # Keep the command vector intact, even for paths containing spaces.
        for limit, flag in [(None, "-flto=auto"), ("2", "-flto=2"), ("6", "-flto=6"),
                            ("0", "-flto=auto"), ("invalid", "-flto=auto")]:
            with self.subTest(limit=limit):
                if limit is not None:
                    env["XG_YIELD_JOBS"] = limit
                result = self.run_tool("--gcc-link", sys.executable, "-c",
                                       "import sys; print(*sys.argv[1:], sep='|'); sys.exit(7)",
                                       "-flto=auto", "one two.o", "-flto=3", "-fno-lto", "-Wl,-flto=auto", env=env)
                self.assertEqual(result.returncode, 7, result.stdout)
                self.assertEqual(result.stdout.strip(), f"{flag}|one two.o|-flto=3|-fno-lto|-Wl,-flto=auto")

    def test_gcc_link_uses_the_shared_link_cache_only_when_asked_and_supported(self):
        cache = self.tree / "link cache"
        for version, args, asked in [("16.2.1", ["-flto=auto", "a.o"], True), ("15", ["-flto", "a.o"], True),
                                     ("14.3.0", ["-flto=auto", "a.o"], False), ("clang", ["-flto=auto", "a.o"], False),
                                     ("16", ["a.o"], False)]:
            with self.subTest(version=version, args=args):
                shutil.rmtree(cache, ignore_errors=True)
                compiler = self.write("compiler", f'#!/bin/sh\n[ "$1" != -dumpversion ] || {{ echo {version}; exit; }}\n'
                                                  'printf "%s\\n" "$@"\n')
                compiler.chmod(0o755)
                env = {name: value for name, value in os.environ.items() if name != "XG_YIELD_JOBS"}
                plain = self.run_tool("--gcc-link", compiler, *args, env={**env, "XG_LTO_CACHE": ""})
                self.assertEqual(plain.stdout.splitlines(), args)
                result = self.run_tool("--gcc-link", compiler, *args, env={**env, "XG_LTO_CACHE": str(cache)})
                self.assertEqual(result.returncode, 0, result.stdout)
                more = [f"-flto-incremental={cache}", "-flto-incremental-cache-size=1024"] if asked else []
                self.assertEqual(result.stdout.splitlines(), args + more)
                self.assertEqual(cache.is_dir(), asked)


if __name__ == "__main__":
    missing = [tool for tool in ("cmake", "ninja", "c++") if not shutil.which(tool)]
    if "cmake" not in missing:
        version = subprocess.check_output(["cmake", "--version"], text=True)
        match = re.search(r"^cmake version (\d+)\.(\d+)", version)
        if not match or tuple(map(int, match.groups())) < (3, 25):
            missing.append("CMake 3.25+")
    if missing:
        print(f"test_stale_build_inputs: skipped: needs {', '.join(missing)}")
        sys.exit(0)
    unittest.main()
