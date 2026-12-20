"""Tests for the shared matching-tool setup without a build or disc image."""

import io
import subprocess
import sys
import tempfile
import unittest
from contextlib import ExitStack, redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

import trymatch
import version_fallback
from configure import load_presets


class SetupTests(unittest.TestCase):
    def test_source_path_uses_preset(self):
        settings = trymatch.build_settings("us", trymatch.ROOT / "src/main/sound_data.c")
        self.assertEqual(settings["cc"], "gcc-2.6.0-psx")

    def test_path_outside_src_uses_default(self):
        default, _ = load_presets()
        settings = trymatch.build_settings("jp", trymatch.ROOT / "main/task.c")
        self.assertEqual(settings, default)

    def test_version_selects_preset_for_same_source(self):
        source = trymatch.ROOT / "src/main/task.c"
        self.assertEqual(trymatch.build_settings("jp", source)["cc"], "gcc-2.6.3-psx")
        self.assertEqual(trymatch.build_settings("us", source)["cc"], "gcc-2.7.2-cdk")

    def test_unknown_module_names_module_and_version(self):
        with self.assertRaisesRegex(ValueError, "Unknown module 'missing_module' for version 'jp'"):
            trymatch.module_entry("jp", "missing_module")


class TrialTests(unittest.TestCase):
    address = 0x80000000

    def setUp(self):
        patches = ExitStack()
        self.addCleanup(patches.close)
        enter = patches.enter_context
        self.root = Path(enter(tempfile.TemporaryDirectory(dir=trymatch.ROOT, prefix="match trial ")))
        enter(patch.object(tempfile, "tempdir", str(self.root)))
        self.source = self.root / "candidate source.c"
        self.source.touch()
        enter(patch.object(sys, "argv", ["trymatch.py", "us", "main", str(self.source), "--rodata"]))
        enter(patch.object(trymatch, "build_settings", return_value={
            "cc": "fake cc", "cflags": "", "maspsx": "",
        }))
        enter(patch.object(trymatch, "retail_image", return_value=(bytes(4), self.address, 0)))
        self.sizes = {self.address: 4}
        enter(patch.object(trymatch, "retail_sizes", return_value=self.sizes))
        enter(patch.object(trymatch, "symbol_table", return_value={"candidate": self.address}))
        self.operands = enter(patch.object(trymatch, "retail_operands", return_value={}))
        self.child = enter(patch.object(subprocess, "run", side_effect=self.run_child))
        self.rodata = True
        self.different = True
        self.symbols = "1: 00000000 4 FUNC GLOBAL DEFAULT 1 unnamed\n2: 00000000 4 FUNC GLOBAL DEFAULT 1 candidate\n"
        self.failure = None
        self.stages = []

    def run_child(self, cmd, **kwargs):
        exe = Path(cmd[0]).name
        out, artifact = "", None
        if exe == "cpp":
            stage, artifact = "preprocess", b"int candidate(void);"
            self.assertIn(str(self.source), cmd)
        elif exe == "cc1":
            stage, artifact = "compile", b"assembly"
        elif exe == Path(sys.executable).name:
            stage, artifact = "assemble", b"object"
            self.assertEqual(kwargs["stdin"].read(), "assembly")
        elif exe.endswith("objcopy"):
            stage, artifact = "extract .text", bytes([self.different, 0, 0, 0])
        elif cmd[1] == "-sW":
            stage = "readelf symbols"
            out = self.symbols
        elif cmd[1] == "-rW":
            stage = "readelf relocations"
            out = "There are no relocations in this file.\n"
        elif cmd[1] == "-SW":
            stage = "readelf sections"
            out = "  [ 1] .text PROGBITS\n"
            if self.rodata:
                out += "  [ 2] .rodata PROGBITS\n"
        elif cmd[1] == "-s":
            stage = "dump .rodata"
            out = "Contents of section .rodata:\n 0000 01020304\n"
        else:
            self.assertEqual(cmd[1], "-D")
            stage = "disassemble"
            self.assertEqual(len(Path(cmd[-1]).read_bytes()), 4)
            out = "80000000:\t00000000 \tnop\n"

        path = Path(cmd[cmd.index("-o") + 1] if "-o" in cmd else cmd[-1])
        self.assertTrue(path.is_relative_to(self.root))
        self.assertIn(" ", str(path))
        self.stages.append(stage)
        problem = self.failure[1] if self.failure and self.failure[0] == stage else None
        if problem == "missing executable":
            raise FileNotFoundError("synthetic executable unavailable")
        if problem == "launch error":
            raise PermissionError("synthetic permission error")
        if problem == "nonzero":
            return subprocess.CompletedProcess(cmd, 7, "child stdout", "child stderr")
        if artifact is not None and problem != "missing output":
            path.write_bytes(b"" if problem == "empty output" else artifact)
        if problem == "empty stdout":
            out = ""
        if problem == "missing rows":
            out = "Disassembly of section .data:\n"
        return subprocess.CompletedProcess(cmd, 0, out, "child stderr" if problem else "")

    def trial(self):
        stdout, stderr = io.StringIO(), io.StringIO()
        with redirect_stdout(stdout), redirect_stderr(stderr):
            status = trymatch.main()
        self.assertEqual(list(self.root.iterdir()), [self.source])
        return status, stdout.getvalue(), stderr.getvalue()

    def assert_failure(self, stage, problem, diagnostic):
        self.failure = stage, problem
        self.stages.clear()
        status, stdout, stderr = self.trial()
        self.assertEqual(status, 2)
        self.assertEqual(stdout, "")
        self.assertIn(stage, stderr)
        self.assertIn(diagnostic, stderr)
        self.assertEqual(self.stages[-1], stage)
        if problem == "nonzero":
            self.assertIn("child stdout", stderr)
            self.assertIn("exited with status 7", stderr)

    def test_nonzero_at_each_stage(self):
        for stage in ("preprocess", "compile", "assemble", "readelf symbols", "readelf relocations",
                      "extract .text", "readelf sections", "dump .rodata", "disassemble"):
            with self.subTest(stage=stage):
                self.assert_failure(stage, "nonzero", "child stderr")

    def test_launch_failure_stops_comparison(self):
        self.assert_failure("compile", "missing executable", "synthetic executable unavailable")
        self.assert_failure("readelf symbols", "launch error", "synthetic permission error")
        self.operands.assert_not_called()

    def test_required_files_must_exist_and_be_nonempty(self):
        for stage in ("preprocess", "compile", "assemble", "extract .text"):
            for problem in ("missing output", "empty output"):
                with self.subTest(stage=stage, problem=problem):
                    self.assert_failure(stage, problem, "child stderr")
        self.operands.assert_not_called()

    def test_required_elf_output_must_be_nonempty(self):
        for stage in ("readelf symbols", "readelf relocations", "readelf sections", "dump .rodata"):
            with self.subTest(stage=stage):
                self.assert_failure(stage, "empty stdout", "child stderr")

    def test_disassembly_requires_instructions_and_suppresses_partial_rows(self):
        self.assert_failure("disassemble", "missing rows", "no instruction rows")

    def test_empty_disassembly_needs_no_tool(self):
        self.assertEqual(trymatch.disasm([], self.address), [])
        self.child.assert_not_called()

    def test_no_relocations_or_rodata(self):
        self.rodata = False
        self.different = False
        status, stdout, stderr = self.trial()
        self.assertEqual(status, 0)
        self.assertIn("OK   candidate\n", stdout)
        self.assertEqual(stderr, "")
        self.assertNotIn("dump .rodata", self.stages)

    def test_normal_diff_with_rodata(self):
        status, stdout, stderr = self.trial()
        self.assertEqual(status, 1)
        self.assertIn("DIFF candidate\n", stdout)
        self.assertIn("??   unnamed: no address", stdout)
        self.assertIn("01020304", stdout)
        self.assertIn("nop", stdout)
        self.assertEqual(stderr, "")

    def test_zero_byte_functions_are_different(self):
        self.different = False
        for size, retail_size in ((0, 0), (0, 4), (4, 0)):
            with self.subTest(size=size, retail_size=retail_size):
                self.symbols = f"1: 00000000 {size} FUNC GLOBAL DEFAULT 1 candidate\n"
                self.sizes[self.address] = retail_size
                status, stdout, stderr = self.trial()
                self.assertEqual(status, 1)
                self.assertIn("DIFF candidate (zero-byte function)", stdout)
                self.assertNotIn("OK   candidate", stdout)
                self.assertEqual(stderr, "")

    def test_only_requires_selected_functions(self):
        self.different = False
        for names in ([], ["absent"], ["candidate", "absent"], ["unnamed"]):
            with self.subTest(names=names), patch.object(sys, "argv", sys.argv + ["--only", *names]):
                status, stdout, stderr = self.trial()
                self.assertEqual(status, 1)
                self.assertIn(f"??   no selected function: {names[-1] if names else '(empty --only)'}", stdout)
                self.assertEqual("OK   candidate\n" in stdout, "candidate" in names)
                if names == ["unnamed"]:
                    self.assertIn("??   unnamed: no address", stdout)
                self.assertEqual(stderr, "")

    def test_no_functions_compared_without_filter(self):
        self.symbols = "1: 00000000 4 OBJECT GLOBAL DEFAULT 2 data\n"
        with patch.object(sys, "argv", sys.argv[:-1]):
            status, stdout, stderr = self.trial()
        self.assertEqual(status, 0)
        self.assertEqual(stdout, "")
        self.assertIn("no functions compared", stderr)

    def test_data_only_object_does_not_abort_version_fallback(self):
        self.symbols = "1: 00000000 4 OBJECT GLOBAL DEFAULT 2 data\n"
        with patch.object(sys, "argv", ["trymatch.py", "jp", "main", str(self.source)]):
            status, stdout, stderr = self.trial()
        command = [sys.executable, "tools/trymatch.py", "jp", "main", str(self.source)]
        result = subprocess.CompletedProcess(command, status, stdout, stderr)
        with patch.object(version_fallback.subprocess, "run", return_value=result):
            self.assertEqual(version_fallback.not_ok("jp", "main", self.source), ([], []))

    def test_compile_c_keeps_diagnostic_system_exit_for_datacheck(self):
        self.failure = "assemble", "nonzero"
        with self.assertRaises(SystemExit) as error:
            trymatch.compile_c(self.source, "us", "fake cc", "", "", self.root)
        self.assertIsInstance(error.exception.code, str)
        self.assertIn("child stderr", error.exception.code)


class FallbackTests(unittest.TestCase):
    source = Path("candidate source.c")

    def test_fatal_trial_rejects_partial_comparison_rows(self):
        for row in ("DIFF candidate\n", "??   unnamed: no address\n"):
            with self.subTest(row=row):
                result = subprocess.CompletedProcess([], 2, row, "disassembly failed")
                with patch.object(subprocess, "run", return_value=result):
                    with self.assertRaisesRegex(SystemExit, "disassembly failed"):
                        version_fallback.not_ok("jp", "main", self.source)

    def test_ordinary_diff_is_accepted(self):
        result = subprocess.CompletedProcess([], 1, "DIFF candidate\n??   unnamed: no address\n", "")
        with patch.object(subprocess, "run", return_value=result):
            self.assertEqual(version_fallback.not_ok("jp", "main", self.source),
                             (["candidate"], ["unnamed"]))

    def run_fallback(self, src, version, rows):
        result = subprocess.CompletedProcess([], 1, rows, "")
        stdout = io.StringIO()
        with (patch.object(subprocess, "run", return_value=result),
              patch.object(sys, "argv", ["version_fallback.py", version, "main", str(src)]),
              redirect_stdout(stdout)):
            version_fallback.main()
        return stdout.getvalue()

    def assert_fallback_after(self, prefix):
        definition = b"int f(void) { return 1; }\n"
        with tempfile.TemporaryDirectory(dir=trymatch.ROOT) as tmp:
            src = Path(tmp) / "sample.c"
            src.write_bytes(prefix + definition)
            output = self.run_fallback(src, "jp", "DIFF f\n")
            self.assertEqual(src.read_bytes(), prefix + b'#if VERSION_JP\n'
                             b'INCLUDE_ASM("main/nonmatchings/sample", f);\n'
                             b'#else\n' + definition + b'#endif\n')
            self.assertEqual(output, f"{src}: 1 function(s) fall back to jp assembly\n")

    def test_definition_text_in_earlier_string(self):
        self.assert_fallback_after(b'const char *s = "int f(void) { return 1; }";\n\n')

    def test_definition_text_in_earlier_block_comment(self):
        self.assert_fallback_after(b"int x; /* int f(void) { return 1; } */\n\n")

    def test_repeated_diff_preserves_existing_fallback(self):
        with tempfile.TemporaryDirectory(dir=trymatch.ROOT) as tmp:
            src = Path(tmp) / "sample.c"
            for first, second in (("jp", "jp"), ("jp", "us"), ("us", "us"), ("us", "jp")):
                with self.subTest(first=first, second=second):
                    src.write_text("int f(void) { return 1; }\n")
                    self.run_fallback(src, first, "DIFF f\n")
                    wrapped = src.read_bytes()
                    self.assertIn(f"#if VERSION_{first.upper()}\n".encode(), wrapped)
                    self.assertIn(b'INCLUDE_ASM("main/nonmatchings/sample", f);', wrapped)

                    output = self.run_fallback(src, second, "DIFF f\n")
                    self.assertEqual(src.read_bytes(), wrapped)
                    self.assertEqual(output, f"{src}: 0 function(s) fall back to {second} assembly\n")

    def test_only_fresh_diff_gets_a_fallback(self):
        existing = ('/* Shared function. */\n#if VERSION_JP\n'
                    'INCLUDE_ASM("main/nonmatchings/sample", f);\n'
                    '#else\nint f(void) { return 1; }\n#endif\n')
        fresh = "int g(void) { return 2; }\n"
        missing = "int h(void) { return 3; }\n"
        with tempfile.TemporaryDirectory(dir=trymatch.ROOT) as tmp:
            src = Path(tmp) / "sample.c"
            src.write_text(existing + fresh + missing)
            output = self.run_fallback(src, "us", "DIFF f\nDIFF g\n??   h: no address\n")
            self.assertEqual(src.read_text(), existing + '#if VERSION_US\n'
                             'INCLUDE_ASM("main/nonmatchings/sample", g);\n'
                             '#else\n' + fresh + '#endif\n' + missing)
            self.assertEqual(output, f"{src}: 1 function(s) fall back to us assembly; no us address: h\n")


if __name__ == "__main__":
    unittest.main()
