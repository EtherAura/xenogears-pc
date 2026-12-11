"""Host tests for funcdiff's byte comparisons and disassembly display."""

import io
import subprocess
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import call, patch

import funcdiff


class ByteRangeTests(unittest.TestCase):
    def check_byte_range(self, headered, offset, size, retail, built, valid, explicit=False, expected_disasm=()):
        base = 0x80010000
        suffix = "exe" if headered else "bin"
        header = bytes(0x800) if headered else b""
        iso = "    iso: true\n" if headered else ""
        with tempfile.TemporaryDirectory(dir=funcdiff.ROOT) as directory:
            root = Path(directory)
            config = root / "config" / "us"
            config.mkdir(parents=True)
            (config / "disc.yaml").write_text(f"files:\n  - name: sample\n    vram: {base:#x}\n{iso}")
            for folder, payload in (("disc", retail), ("build", built)):
                image_dir = root / folder / "us"
                image_dir.mkdir(parents=True)
                (image_dir / f"sample.{suffix}").write_bytes(header + payload)

            output = io.StringIO()
            argv = ["funcdiff.py", "us", "sample"]
            if explicit:
                argv.append("sample_func")
            with (
                patch.object(funcdiff, "ROOT", root),
                patch.object(funcdiff.sys, "argv", argv),
                patch.object(funcdiff, "symbols", return_value=({"sample_func": (base + offset, size)}, set())),
                patch.object(funcdiff, "disasm", return_value=[]) as disasm,
                redirect_stdout(output),
            ):
                result = funcdiff.main()

        with self.subTest(check="exit status"):
            self.assertEqual(result, 0 if valid else 1)
        with self.subTest(check="function row"):
            rows = output.getvalue().splitlines()
            self.assertEqual(len(rows), 1 if explicit else 2)
            self.assertIn("sample_func", rows[0])
            self.assertEqual(rows[0].startswith("OK"), valid)
        if not explicit:
            with self.subTest(check="match count"):
                self.assertIn(f"{int(valid)}/1 C functions match retail", output.getvalue())
        with self.subTest(check="disassembly"):
            self.assertEqual(disasm.call_args_list, list(expected_disasm))
        return output.getvalue()

    def test_byte_range(self):
        payload = b"abcdefgh"
        cases = (
            ("equal truncated slices", 6, 4, payload, payload, False),
            ("beyond payload end", 9, 2, payload, payload, False),
            ("below load address", -4, 2, payload, payload, False),
            ("zero size", 2, 0, payload, payload, False),
            ("retail only truncated", 6, 4, payload, payload + b"ij", False),
            ("build only truncated", 6, 4, payload + b"ij", payload, False),
            ("equal range ending at payload end", 4, 4, payload, payload, True),
        )
        for headered in (False, True):
            for case, offset, size, retail, built, valid in cases:
                with self.subTest(headered=headered, case=case):
                    self.check_byte_range(headered, offset, size, retail, built, valid)

    def test_byte_range_explicit_invalid(self):
        self.check_byte_range(True, 0, 0, b"abcd", b"abcd", False, explicit=True)

    def test_headered_executable_payload_mismatch(self):
        output = self.check_byte_range(
            True, 4, 4, b"abcdefgh", b"abcdEfgh", False,
            expected_disasm=(call(b"efgh", 0x80010004), call(b"Efgh", 0x80010004)),
        )
        self.assertEqual(output.split()[:2], ["DIFF", "sample_func"])

    def test_default_module_mismatch_then_match(self):
        base = 0x80010000
        symbols = {"equal_func": (base + 4, 4), "different_func": (base, 4)}
        with tempfile.TemporaryDirectory(dir=funcdiff.ROOT) as directory:
            root = Path(directory)
            config = root / "config" / "us"
            config.mkdir(parents=True)
            (config / "disc.yaml").write_text(f"files:\n  - name: sample\n    vram: {base:#x}\n")
            for folder, payload in (("disc", b"abcdefgh"), ("build", b"Abcdefgh")):
                image_dir = root / folder / "us"
                image_dir.mkdir(parents=True)
                (image_dir / "sample.bin").write_bytes(payload)

            output = io.StringIO()
            with (
                patch.object(funcdiff, "ROOT", root),
                patch.object(funcdiff.sys, "argv", ["funcdiff.py", "us", "sample"]),
                patch.object(funcdiff, "symbols", return_value=(symbols, set())),
                patch.object(funcdiff, "disasm", return_value=[]),
                redirect_stdout(output),
            ):
                result = funcdiff.main()

        self.assertEqual(result, 1)
        mismatch, match, summary = output.getvalue().splitlines()
        self.assertEqual(mismatch.split()[:2], ["DIFF", "different_func"])
        self.assertEqual(match.split()[:2], ["OK", "equal_func"])
        self.assertEqual(summary.split()[0], "1/2")

    def test_default_mode_skips_non_matching_marker(self):
        base = 0x80010000
        rows = [
            "Symbol table '.symtab' contains 4 entries:",
            "   Num:    Value  Size Type    Bind   Vis      Ndx Name",
            "     0: 00000000     0 NOTYPE  LOCAL  DEFAULT  UND ",
            f"     1: {base + 4:08x}     4 FUNC    GLOBAL DEFAULT    1 c_func",
            f"     2: {base:08x}     4 FUNC    GLOBAL DEFAULT    1 asm_func",
        ]
        marker = f"     3: {base:08x}     0 OBJECT  GLOBAL DEFAULT    1 asm_func.NON_MATCHING"
        cases = (("marker", True), ("no marker", False))
        for case, marked in cases:
            with self.subTest(case=case), tempfile.TemporaryDirectory(dir=funcdiff.ROOT) as directory:
                root = Path(directory)
                config = root / "config" / "us"
                config.mkdir(parents=True)
                (config / "disc.yaml").write_text(f"files:\n  - name: sample\n    vram: {base:#x}\n")
                for folder, payload in (("disc", b"abcdefgh"), ("build", b"Abcdefgh")):
                    image_dir = root / folder / "us"
                    image_dir.mkdir(parents=True)
                    (image_dir / "sample.bin").write_bytes(payload)

                elf = root / "build" / "us" / "sample.elf"
                readelf_out = "\n".join(rows + [marker] if marked else rows) + "\n"
                readelf_calls = []

                def fake_run(cmd, *args, **kwargs):
                    # Only the readelf call is synthetic; anything else would
                    # be a real tool run and fails the test.
                    if cmd[0] != f"{funcdiff.TC}readelf":
                        raise AssertionError(f"unexpected subprocess.run {cmd!r}")
                    readelf_calls.append(cmd)
                    return subprocess.CompletedProcess(args=cmd, returncode=0, stdout=readelf_out)

                output = io.StringIO()
                with (
                    patch.object(funcdiff, "ROOT", root),
                    patch.object(funcdiff.sys, "argv", ["funcdiff.py", "us", "sample"]),
                    patch.object(funcdiff.subprocess, "run", side_effect=fake_run),
                    patch.object(funcdiff, "disasm", return_value=[]) as disasm,
                    redirect_stdout(output),
                ):
                    result = funcdiff.main()

                self.assertEqual(readelf_calls, [[f"{funcdiff.TC}readelf", "-sW", str(elf)]])
                lines = output.getvalue().splitlines()
                ok_row = f"OK   c_func (0x4 bytes at {base + 4:#010x})"
                if marked:
                    self.assertEqual(result, 0)
                    self.assertEqual(lines, [ok_row, "1/1 C functions match retail"])
                    self.assertFalse(any("asm_func" in line for line in lines), lines)
                    self.assertEqual(disasm.call_args_list, [])
                else:
                    self.assertEqual(result, 1)
                    self.assertEqual(lines[0], f"DIFF asm_func (0x4 bytes at {base:#010x})")
                    self.assertIn(ok_row, lines)
                    self.assertEqual(lines[-1], "1/2 C functions match retail")
                    self.assertEqual(disasm.call_args_list, [call(b"abcd", base), call(b"Abcd", base)])

    def check_empty_default_selection(self, readelf_out, diagnostic):
        with tempfile.TemporaryDirectory(dir=funcdiff.ROOT) as directory:
            root = Path(directory)
            config = root / "config" / "us"
            config.mkdir(parents=True)
            (config / "disc.yaml").write_text("files:\n  - name: sample\n    vram: 0x80010000\n")
            for folder in ("disc", "build"):
                image_dir = root / folder / "us"
                image_dir.mkdir(parents=True)
                (image_dir / "sample.bin").write_bytes(b"abcdefgh")

            elf = root / "build" / "us" / "sample.elf"
            readelf_command = [f"{funcdiff.TC}readelf", "-sW", str(elf)]
            readelf_calls = []

            def fake_run(cmd, *args, **kwargs):
                self.assertEqual(cmd, readelf_command)
                readelf_calls.append(cmd)
                return subprocess.CompletedProcess(args=cmd, returncode=0, stdout=readelf_out)

            output, error = io.StringIO(), io.StringIO()
            with (
                patch.object(funcdiff, "ROOT", root),
                patch.object(funcdiff.sys, "argv", ["funcdiff.py", "us", "sample"]),
                patch.object(funcdiff.subprocess, "run", side_effect=fake_run),
                redirect_stdout(output),
                redirect_stderr(error),
            ):
                result = funcdiff.main()

        self.assertEqual(readelf_calls, [readelf_command])
        self.assertNotIn("0/0", output.getvalue() + error.getvalue())
        self.assertNotEqual(result, 0)
        self.assertIn(diagnostic, error.getvalue())
        self.assertIn(str(elf), error.getvalue())

    def test_default_mode_rejects_missing_symbol_evidence(self):
        self.check_empty_default_selection("", "no symbol evidence")

    def test_default_mode_rejects_all_marked_functions(self):
        readelf_out = (
            "     1: 80010000     4 FUNC    GLOBAL DEFAULT    1 first_func\n"
            "     2: 80010004     4 FUNC    GLOBAL DEFAULT    1 second_func\n"
            "     3: 80010000     0 OBJECT  GLOBAL DEFAULT    1 first_func.NON_MATCHING\n"
            "     4: 80010004     0 OBJECT  GLOBAL DEFAULT    1 second_func.NON_MATCHING\n"
        )
        self.check_empty_default_selection(readelf_out, "no C functions to compare")

    def test_explicit_matching_symbol(self):
        base = 0x80010000
        symbols = {"different_func": (base, 4), "equal_func": (base + 4, 4)}
        with tempfile.TemporaryDirectory(dir=funcdiff.ROOT) as directory:
            root = Path(directory)
            config = root / "config" / "us"
            config.mkdir(parents=True)
            (config / "disc.yaml").write_text(f"files:\n  - name: sample\n    vram: {base:#x}\n")
            for folder, payload in (("disc", b"abcdefgh"), ("build", b"Abcdefgh")):
                image_dir = root / folder / "us"
                image_dir.mkdir(parents=True)
                (image_dir / "sample.bin").write_bytes(payload)

            output = io.StringIO()
            argv = ["funcdiff.py", "us", "sample", "equal_func"]
            with (
                patch.object(funcdiff, "ROOT", root),
                patch.object(funcdiff.sys, "argv", argv),
                patch.object(funcdiff, "symbols", return_value=(symbols, set())),
                patch.object(funcdiff, "disasm", return_value=[]) as disasm,
                redirect_stdout(output),
            ):
                result = funcdiff.main()

        self.assertEqual(result, 0)
        self.assertEqual(output.getvalue().splitlines(), [f"OK   equal_func (0x4 bytes at {base + 4:#010x})"])
        self.assertEqual(disasm.call_args_list, [call(b"efgh", base + 4), call(b"efgh", base + 4)])

    def test_explicit_matching_and_missing_symbols(self):
        base = 0x80010000
        symbols = {"unrequested_func": (base, 4), "equal_func": (base + 4, 4)}
        known_row = f"OK   equal_func (0x4 bytes at {base + 4:#010x})"
        known_disasm = [call(b"efgh", base + 4), call(b"efgh", base + 4)]
        cases = (
            ("known only", ["equal_func"], True),
            ("known then absent", ["equal_func", "absent_func"], False),
        )
        for case, requested, valid in cases:
            with self.subTest(case=case), tempfile.TemporaryDirectory(dir=funcdiff.ROOT) as directory:
                root = Path(directory)
                config = root / "config" / "us"
                config.mkdir(parents=True)
                (config / "disc.yaml").write_text(f"files:\n  - name: sample\n    vram: {base:#x}\n")
                for folder in ("disc", "build"):
                    image_dir = root / folder / "us"
                    image_dir.mkdir(parents=True)
                    (image_dir / "sample.bin").write_bytes(b"abcdefgh")

                output = io.StringIO()
                argv = ["funcdiff.py", "us", "sample", *requested]
                error = ""
                with (
                    patch.object(funcdiff, "ROOT", root),
                    patch.object(funcdiff.sys, "argv", argv),
                    patch.object(funcdiff, "symbols", return_value=(symbols, set())),
                    patch.object(funcdiff, "disasm", return_value=[]) as disasm,
                    redirect_stdout(output),
                ):
                    # The status the CLI's sys.exit(main()) would give: None
                    # and a plain return of 0 both exit 0. Only the missing
                    # symbol's own KeyError stands for the uncaught-exception
                    # exit 1; any other exception propagates and errors the test.
                    try:
                        result = funcdiff.main()
                    except SystemExit as exc:
                        result = exc.code
                    except KeyError as exc:
                        if exc.args != ("absent_func",):
                            raise
                        result, error = 1, repr(exc)
                    if result is None:
                        status = 0
                    elif isinstance(result, int):
                        status = result
                    else:  # sys.exit("message") exits 1 and shows the message.
                        status, error = 1, str(result)

                rows = output.getvalue().splitlines()
                if valid:
                    self.assertEqual(status, 0)
                    self.assertEqual(error, "")
                    self.assertEqual(rows, [known_row])
                else:
                    # A zero status fails here even when output names absent_func.
                    self.assertNotEqual(status, 0, rows)
                    self.assertIn("absent_func", error + output.getvalue())
                    self.assertEqual(rows[0], known_row)
                    self.assertTrue(all("absent_func" in row for row in rows[1:]), rows)
                self.assertFalse(any("unrequested_func" in row for row in rows), rows)
                self.assertEqual(disasm.call_args_list, known_disasm)


class DisasmTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory(prefix="funcdiff tests ", dir=funcdiff.ROOT)
        self.addCleanup(directory.cleanup)
        self.scratch_root = Path(directory.name)
        tempdir = patch.object(tempfile, "tempdir", directory.name)
        tempdir.start()
        self.addCleanup(tempdir.stop)

    def run_explicit_comparison(self, *objdump_results):
        base = 0x80010000
        with tempfile.TemporaryDirectory(dir=funcdiff.ROOT) as directory:
            root = Path(directory)
            config = root / "config" / "us"
            config.mkdir(parents=True)
            (config / "disc.yaml").write_text(f"files:\n  - name: sample\n    vram: {base:#x}\n")
            for folder in ("disc", "build"):
                image_dir = root / folder / "us"
                image_dir.mkdir(parents=True)
                (image_dir / "sample.bin").write_bytes(bytes(4))

            output, error = io.StringIO(), io.StringIO()
            with (
                patch.object(funcdiff, "ROOT", root),
                patch.object(funcdiff.sys, "argv", ["funcdiff.py", "us", "sample", "sample_func"]),
                patch.object(funcdiff, "symbols", return_value=({"sample_func": (base, 4)}, set())),
                patch.object(funcdiff.subprocess, "run", side_effect=objdump_results),
                redirect_stdout(output),
                redirect_stderr(error),
            ):
                result = funcdiff.main()
        return result, output.getvalue().splitlines(), error.getvalue()

    def test_explicit_objdump_failures(self):
        in_range = "80010000:\t00000000 \tnop\n"
        success = subprocess.CompletedProcess([], 0, in_range)
        cases = (
            ("nonzero exit with rows",
             (subprocess.CompletedProcess([], 9, in_range, "disassembly failed"),),
             "status 9: disassembly failed"),
            ("missing binary", (FileNotFoundError("No such file or directory"),), "No such file or directory"),
            ("empty stdout", (subprocess.CompletedProcess([], 0, ""),), "no instruction rows"),
            ("out-of-range rows on built side",
             (success, subprocess.CompletedProcess([], 0, "80010004:\t00000000 \tnop\n")),
             "no instruction rows"),
        )
        for case, results, cause in cases:
            with self.subTest(case=case):
                status, rows, error = self.run_explicit_comparison(*results)
                self.assertNotEqual(status, 0)
                self.assertIn("objdump", error)
                self.assertIn("sample_func", error)
                self.assertIn(cause, error)
                self.assertFalse(any(row.startswith("OK") for row in rows), rows)

    def test_explicit_objdump_success_displays_both_sides(self):
        instruction = "00000000 \tnop"
        success = subprocess.CompletedProcess([], 0, f"80010000:\t{instruction}\n")
        status, rows, error = self.run_explicit_comparison(success, success)
        self.assertEqual(status, 0)
        self.assertEqual(error, "")
        self.assertEqual(rows, [
            "OK   sample_func (0x4 bytes at 0x80010000)",
            f"      {instruction:44s} | {instruction}",
        ])

    def test_disasm_address_prefix_boundary(self):
        output = (
            "Disassembly of section .data:\n"
            "800ffff8:\t00000000 \tnop\n"
            "800ffffc <.data>:\n"
            "  800ffffc:\t00000000 \tnop  \n"
            "  80100000:\t03e00008 \tjr\tra\n"
            "  80100004:\t00000000 \tnop\n"
        )
        data = bytes(8)
        with (
            patch.object(Path, "write_bytes") as write_bytes,
            patch.object(funcdiff.subprocess, "run", return_value=subprocess.CompletedProcess(
                args=[], returncode=0, stdout=output,
            )),
        ):
            rows = funcdiff.disasm(data, 0x800FFFFC)

        self.assertEqual(rows, ["00000000 \tnop", "03e00008 \tjr\tra"])
        write_bytes.assert_called_once_with(data)

    def test_disasm_scratch_lifecycle(self):
        base = 0x80010000
        instruction = "00000000 \tnop"
        stdout = f"{base:x}:\t{instruction}\n"
        success = subprocess.CompletedProcess([], 0, stdout)
        paths = []
        cases = (
            (b"abcd", success, None),
            (b"efgh", success, None),
            (b"ijkl", subprocess.CompletedProcess([], 9, stdout, " disassembly failed\n"),
             "objdump exited with status 9: disassembly failed"),
            (b"mnop", OSError("cannot execute"), "objdump could not start: cannot execute"),
            (b"qrst", subprocess.CompletedProcess([], 0, ""),
             "objdump returned no instruction rows in [0x80010000, 0x80010004)"),
        )
        for data, outcome, error in cases:
            with self.subTest(data=data):
                def fake_run(argv, **kwargs):
                    path = Path(argv[-1])
                    self.assertEqual(argv, [
                        f"{funcdiff.TC}objdump", "-D", "-b", "binary", "-m", "mips:3000",
                        "-EL", "-z", f"--adjust-vma={base:#x}", str(path),
                    ])
                    self.assertEqual(kwargs, {"capture_output": True, "text": True})
                    self.assertTrue(path.is_relative_to(self.scratch_root))
                    self.assertIn(" ", str(path))
                    self.assertEqual(path.read_bytes(), data)
                    paths.append(path)
                    if isinstance(outcome, OSError):
                        raise outcome
                    return outcome

                with (
                    patch.object(funcdiff, "ROOT", self.scratch_root),
                    patch.object(funcdiff.subprocess, "run", side_effect=fake_run) as run,
                ):
                    if error is None:
                        self.assertEqual(funcdiff.disasm(data, base), [instruction])
                    else:
                        with self.assertRaises(funcdiff.ObjdumpError) as raised:
                            funcdiff.disasm(data, base)
                        self.assertEqual(str(raised.exception), error)

                run.assert_called_once()
                self.assertFalse(paths[-1].exists())
                self.assertEqual(list(self.scratch_root.iterdir()), [])

        self.assertEqual(len(paths), len(cases))
        self.assertEqual(len(set(paths)), len(paths))


if __name__ == "__main__":
    unittest.main()
