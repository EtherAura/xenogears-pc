#!/usr/bin/env python3
"""Exercise the Windows gate with a compile database and stand-in compiler, without an SDK."""

import json
import os
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
from unittest.mock import Mock, patch

import changed
import windows_syntax as gate


class WindowsSyntax(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="syntax test ")
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.build = self.root / "build"
        self.build.mkdir()
        self.enterContext(patch.multiple(gate, ROOT=self.root, BUILD=self.build, PREFIX=self.root / "mingw64"))
        self.c = "port/src/system/a.c"
        self.cpp = "port/src/ui/b.cpp"
        self.db = [self.entry("platform", self.c), self.entry("ui", self.cpp)]
        self.checked = []
        self.deps = []
        self.bad = set()
        self.tests = ("ui_test", "port_test_code", "test")  # parts that the program is not made from

    def program(self, build):
        self.assertEqual(build, self.build)
        objects = {e["command"].split(" -o ")[1].split(" -c ")[0] for e in self.db}
        return {o for o in objects if o.split("/")[1].removesuffix(".dir") not in self.tests}

    def entry(self, target, path, build=None):
        build = build or self.build
        source = str(self.root / path)
        compiler = "g++" if path.endswith(".cpp") else "gcc"
        obj = f"CMakeFiles/{target}.dir/{path}.obj"
        args = ["x86_64-w64-mingw32-" + compiler, "-DVERSION_US", "-Iinclude dir", "-MMD", "-MF", "deps.d",
                "-MTtarget", "-o", obj, "-c", source]
        # The whole path is what newer CMake writes.
        return {"file": source, "directory": str(build), "command": shlex.join(args),
                "output": obj if path.endswith(".cpp") else str(build / obj)}

    def compile(self, args, cwd, **kwargs):
        self.assertEqual(cwd, self.build)
        self.assertEqual(args[1:3], ["-DVERSION_US", "-Iinclude dir"])
        name = Path(args[3]).relative_to(self.root).as_posix()
        if "-MM" in args:
            self.deps.append(name)
            headers = ["include/common.h"]
            if name == self.c:
                headers += ["port/src/system/local.h", "include/nested.h"]
            words = [str(self.root / h).replace(" ", "\\ ") for h in [name, *headers]]
            return subprocess.CompletedProcess(args, 0, "x: " + " \\\n ".join(words) + "\n")
        self.assertEqual(args[4:], ["-fsyntax-only"])
        self.checked.append(name)
        failed = name in self.bad
        return subprocess.CompletedProcess(args, int(failed), f"{name}:7: error: type missing\n" if failed else "")

    def run_check(self, files=None):
        (self.build / "compile_commands.json").write_text(json.dumps(self.db))
        out = StringIO()
        with (patch.object(gate, "program", self.program), patch.object(subprocess, "run", side_effect=self.compile),
              redirect_stdout(out)):
            status = gate.check(gate.commands(self.build), files, 2)
        return status, out.getvalue()

    def test_nightly_runs_program_commands_only(self):
        self.db += [self.entry("ui_test", self.cpp), self.entry("port_test_code", self.c),
                    self.entry("ui", "port/third_party/lib/lib.cpp"), self.entry("game_main", "src/main/m.c"),
                    self.entry("game_main", "port/src/game/main/m.c"), self.entry("xenogears", "port/src/launcher/engines.c"),
                    self.entry("new_part", "port/src/shared/n.c"),
                    self.entry("test", "port/src/ui/test/a.cpp"), self.entry("game_generated", "build/gen/modules.c")]
        self.assertEqual(self.run_check(), (0, "windows-syntax: checked 5 files (5 commands)\n"))
        self.assertCountEqual(self.checked, [self.c, self.cpp, "port/src/game/main/m.c", "port/src/launcher/engines.c",
                                             "port/src/shared/n.c"])
        self.assertFalse(self.deps)

    def test_one_source_needs_no_dependency_pass(self):
        (self.build / "compile_commands.json").write_text(json.dumps(self.db))
        with (patch.object(sys, "argv", ["windows_syntax.py", "--changed", "base"]), patch.dict(os.environ),
              patch.object(gate, "missing", return_value=None), patch.object(gate, "configure", return_value=[self.build]),
              patch.object(gate, "program", self.program), patch.object(gate, "make_headers") as headers,
              patch.object(changed, "changed_files", return_value=[self.cpp]) as files,
              patch.object(subprocess, "run", side_effect=self.compile), redirect_stdout(StringIO()) as out):
            self.assertEqual(gate.main(), 0)
            files.assert_called_once_with("base")
            self.assertEqual([[c.part for c in call.args[1]] for call in headers.call_args_list], [["platform", "ui"]])
            self.assertIn("checked 1 file ", out.getvalue())
        self.assertEqual(self.checked, [self.cpp])
        self.assertFalse(self.deps)

    def test_nested_header_and_header_shared_by_every_file(self):
        self.assertEqual(self.run_check(["include/nested.h"])[0], 0)
        self.assertEqual(self.checked, [self.c])
        self.assertCountEqual(self.deps, [self.c, self.cpp])
        self.checked.clear()
        self.assertEqual(self.run_check(["include/common.h"])[0], 0)
        self.assertCountEqual(self.checked, [self.c, self.cpp])

    def test_preprocessing_failure_still_runs_syntax_check(self):
        self.bad = {self.c}
        compiler = self.compile

        def missing_header(args, **kwargs):
            if "-MM" in args and args[3].endswith(self.c):
                return subprocess.CompletedProcess(args, 1, "")
            return compiler(args, **kwargs)

        with patch.object(self, "compile", missing_header):
            status, output = self.run_check(["include/deleted.h"])
        self.assertEqual(status, 1)
        self.assertEqual(self.checked, [self.c])
        self.assertIn(f"{self.c}:7: error: type missing", output)

    @unittest.skipUnless(shutil.which("ninja"), "no ninja")
    def test_the_build_says_what_the_program_is_made_from_and_what_its_files_need(self):
        inner = self.build / "enhanced"
        inner.mkdir()
        for build, launcher in ((self.build, "engines.c"), (inner, "alone.c")):
            files = [("platform", self.c), ("ui", self.cpp), ("new_part", "port/src/shared/n.c"), ("ui_test", self.cpp),
                     ("xenogears", f"port/src/launcher/{launcher}")]
            (build / "compile_commands.json").write_text(json.dumps([self.entry(*file, build) for file in files]))
            a, b, n, test, own = (f"CMakeFiles/{part}.dir/{path}.obj" for part, path in files)
            (build / "build.ninja").write_text(f"""\
rule make
  command = echo $out >> made && touch $out
build gen/platform.h: make
build gen/ui.h: make
build gen/test.h: make
build cmake_object_order_depends_target_platform: phony || gen/platform.h
build cmake_object_order_depends_target_ui: phony || gen/ui.h
build cmake_object_order_depends_target_new_part: phony || gen/ui.h
build cmake_object_order_depends_target_ui_test: phony || gen/test.h
build cmake_object_order_depends_target_xenogears: phony || engine.o
build {a}: make || cmake_object_order_depends_target_platform
build {b}: make || cmake_object_order_depends_target_ui
build {n}: make || cmake_object_order_depends_target_new_part
build {test}: make || cmake_object_order_depends_target_ui_test
build {own}: make || cmake_object_order_depends_target_xenogears
build engine.o: make {a} {b}
build engine_part: phony engine.o
build xenogears.exe: make engine.o {n} {own}
build xenogears: phony xenogears.exe
build test.exe: make {a} {test}
""")
        for build, names in ((self.build, ["a.c", "b.cpp", "n.c", "engines.c"]), (inner, ["a.c", "b.cpp"])):
            with self.subTest(build=build.name):
                work = gate.commands(build)
                self.assertEqual([c.source.name for c in work], names)
                gate.make_headers(build, work, 2)
                self.assertCountEqual((build / "made").read_text().split(), ["gen/platform.h", "gen/ui.h"])

    def test_empty_database_is_a_failure(self):
        self.db.clear()
        with self.assertRaisesRegex(ValueError, "no Windows program sources"):
            self.run_check()

    def test_reuse_configuration_until_a_package_appears(self):
        (self.root / "port").mkdir()
        configured = []

        def generate(args, check):
            if args[0] == "ninja":
                self.assertEqual(args[-1], "build.ninja")
                return
            self.assertEqual(args[0], "cmake")
            build = Path(args[args.index("-B") + 1])
            configured.append(build)
            build.mkdir(exist_ok=True)
            for name in ("CMakeCache.txt", "build.ninja", "compile_commands.json", "enhanced-options.cmake"):
                (build / name).touch()

        with patch.dict(sys.modules, pc_sources=Mock()), patch.object(subprocess, "run", side_effect=generate):
            builds = gate.configure()
            gate.configure()
            self.assertEqual(configured, builds)
            (gate.PREFIX / "lib").mkdir(parents=True)
            (gate.PREFIX / "lib/libdav1d.a").touch()
            gate.configure()
            self.assertEqual(configured, builds * 2)

    def test_bad_sources_keep_every_diagnostic_and_the_count(self):
        self.bad = {self.c, self.cpp}
        status, output = self.run_check()
        self.assertEqual(status, 1)
        for name in self.bad:
            self.assertIn(f"{name}:7: error: type missing", output)
        self.assertIn("windows-syntax: checked 2 files (2 commands), failed:", output)

    def test_build_changes_check_every_file(self):
        for name in ("port/CMakeLists.txt", "port/cmake/mingw-w64-x86_64.cmake",
                     "port/src/gpu/gpu.cmake", "tools/build_windows.sh"):
            with self.subTest(name=name):
                self.checked.clear()
                self.assertEqual(self.run_check([name])[0], 0)
                self.assertCountEqual(self.checked, [self.c, self.cpp])
        self.assertFalse(self.deps)

    def test_skip_is_explicit_before_configuration(self):
        with (patch.object(sys, "argv", ["windows_syntax.py"]), patch.dict(os.environ, {"PATH": ""}),
              patch.object(gate, "configure") as configure, redirect_stdout(StringIO()) as out):
            self.assertEqual(gate.main(), 0)
            configure.assert_not_called()
        self.assertEqual(out.getvalue(), "windows-syntax: skipped: no x86_64-w64-mingw32-gcc\n")
        with patch.object(gate.shutil, "which", return_value="found"):
            self.assertIn("SDL3", gate.missing())


if __name__ == "__main__":
    unittest.main()
