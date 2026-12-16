"""Synthetic CLI tests for symbol mapping and sharing."""

import io
import os
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

import apply_names
import map_versions
import share_symbols


def write_asm(directory, start, names):
    directory.mkdir(parents=True)
    bodies = (
        ("jr $ra", "nop"),
        ("addiu $v0, $zero, 1", "jr $ra", "nop"),
        ("beq $a0, $zero, .L{label:08X}", "nop", "jr $ra", "nop"),
    )
    lines = []
    for index, (name, body) in enumerate(zip(names, bodies)):
        address = start + index * 0x20
        lines.append(f"glabel {name}")
        for offset, instruction in enumerate(body):
            lines.append(
                f"/* 000000 {address + offset * 4:08X} 00000000 */ "
                f"{instruction.format(label=address + 8)}"
            )
        lines.append(f"endlabel {name}")
    (directory / "fixture.s").write_text("\n".join(lines) + "\n")


class ApplyNamesTests(unittest.TestCase):
    def test_explicit_file_preserves_sibling_overlay(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp).resolve()
            symbols = root / "config" / "us" / "symbols" / "overlay_one.txt"
            symbols.parent.mkdir(parents=True)
            symbols.write_text("FixtureAction = 0x81234560; // type:func\n")

            selected = root / "src" / "overlay_one" / "fixture.c"
            sibling = root / "src" / "overlay_two" / "fixture.c"
            original = b"void call_action(void) { func_81234560(); }\n"
            for source in (selected, sibling):
                source.parent.mkdir(parents=True)
                source.write_bytes(original)

            argv = ["apply_names.py", "us", "overlay_one", str(selected)]
            with (
                patch.object(apply_names, "ROOT", root),
                patch.object(sys, "argv", argv),
                redirect_stdout(io.StringIO()),
            ):
                apply_names.main()

            self.assertEqual(selected.read_text(), "void call_action(void) { FixtureAction(); }\n")
            self.assertEqual(sibling.read_bytes(), original)

    def test_explicit_file_preserves_identifier_boundaries(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp).resolve()
            symbols = root / "config" / "us" / "symbols" / "boundary.txt"
            symbols.parent.mkdir(parents=True)
            symbols.write_text("FixtureBoundaryAction = 0x81ABC234; // type:func\n")

            selected = root / "src" / "boundary" / "fixture.c"
            selected.parent.mkdir(parents=True)
            original = (
                b"void call_boundaries(void) {\n"
                b"    func_81ABC234();\n"
                b"    func_81ABC234_extra();\n"
                b"    wrapper_func_81ABC234();\n"
                b"}\n"
            )
            expected = (
                b"void call_boundaries(void) {\n"
                b"    FixtureBoundaryAction();\n"
                b"    func_81ABC234_extra();\n"
                b"    wrapper_func_81ABC234();\n"
                b"}\n"
            )
            selected.write_bytes(original)

            stdout = io.StringIO()
            argv = ["apply_names.py", "us", "boundary", str(selected)]
            with (
                patch.object(apply_names, "ROOT", root),
                patch.object(sys, "argv", argv),
                redirect_stdout(stdout),
            ):
                apply_names.main()

            self.assertEqual(selected.read_bytes(), expected)
            self.assertEqual(stdout.getvalue(), "src/boundary/fixture.c: renamed\n")

    def test_explicit_jp_file_uses_jp_symbols(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp).resolve()
            us_symbols = root / "config" / "us" / "symbols" / "region.txt"
            jp_symbols = root / "config" / "jp" / "symbols" / "region.txt"
            us_original = b"FixtureUsAction = 0x81DE5670; // type:func\n"
            jp_original = b"FixtureJpAction = 0x81DE5670; // type:func\n"
            for symbols, text in ((us_symbols, us_original), (jp_symbols, jp_original)):
                symbols.parent.mkdir(parents=True)
                symbols.write_bytes(text)

            selected = root / "src" / "region" / "fixture.c"
            selected.parent.mkdir(parents=True)
            selected.write_bytes(b"void call_region(void) { func_81DE5670(); }\n")

            stdout = io.StringIO()
            argv = ["apply_names.py", "jp", "region", str(selected)]
            with (
                patch.object(apply_names, "ROOT", root),
                patch.object(sys, "argv", argv),
                redirect_stdout(stdout),
            ):
                apply_names.main()

            self.assertEqual(
                selected.read_bytes(), b"void call_region(void) { FixtureJpAction(); }\n",
            )
            self.assertEqual(stdout.getvalue(), "src/region/fixture.c: renamed\n")
            self.assertEqual(us_symbols.read_bytes(), us_original)
            self.assertEqual(jp_symbols.read_bytes(), jp_original)

    def test_default_selects_src_c_and_include_h_only(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp).resolve()
            symbols = root / "config" / "us" / "symbols" / "defaults.txt"
            symbols.parent.mkdir(parents=True)
            symbols.write_text("FixtureDefaultAction = 0x81F00ABC; // type:func\n")

            original = b"void call_default(void) { func_81F00ABC(); }\n"
            renamed = (
                root / "src" / "a" / "b" / "fixture.c",
                root / "include" / "sub" / "fixture.h",
            )
            untouched = (
                root / "src" / "a" / "fixture.h",
                root / "include" / "fixture.c",
                root / "asm" / "fixture.s",
                root / "src" / "a" / "notes.txt",
            )
            for path in (*renamed, *untouched):
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(original)

            stdout = io.StringIO()
            argv = ["apply_names.py", "us", "defaults"]
            with (
                patch.object(apply_names, "ROOT", root),
                patch.object(sys, "argv", argv),
                redirect_stdout(stdout),
            ):
                apply_names.main()

            self.assertEqual(
                sorted(stdout.getvalue().splitlines()),
                ["include/sub/fixture.h: renamed", "src/a/b/fixture.c: renamed"],
            )
            for path in renamed:
                text = path.read_text()
                self.assertIn("FixtureDefaultAction", text)
                self.assertNotIn("func_81F00ABC", text)
                self.assertEqual(text, "void call_default(void) { FixtureDefaultAction(); }\n")
            for path in untouched:
                self.assertEqual(path.read_bytes(), original, path)

    def test_default_parses_placeholders_lowercase_hex_and_data_refs(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp).resolve()
            symbols = root / "config" / "us" / "symbols" / "parsing.txt"
            symbols.parent.mkdir(parents=True)
            # Placeholder lines are skipped: one at its own address, one at
            # another address (would rename func_81000040 if parsed), and one
            # after the real name at 0x8100ABC0 (would undo that name if parsed).
            symbols.write_text(
                "func_81000020 = 0x81000020; // type:func\n"
                "D_81000060 = 0x81000040;\n"
                "FixtureLowerHex = 0x8100abc0; // type:func\n"
                "func_8100ABC0 = 0x8100ABC0;\n"
            )

            fixture = root / "src" / "parsing" / "fixture.c"
            fixture.parent.mkdir(parents=True)
            fixture.write_bytes(
                b"extern int D_8100ABC0;\n"
                b"void call_parsing(void) {\n"
                b"    func_81000020();\n"
                b"    func_81000040();\n"
                b"    func_8100ABC0(D_8100ABC0);\n"
                b"    func_8100abc0();\n"
                b"}\n"
            )
            expected = (
                b"extern int FixtureLowerHex;\n"
                b"void call_parsing(void) {\n"
                b"    func_81000020();\n"
                b"    func_81000040();\n"
                b"    FixtureLowerHex(FixtureLowerHex);\n"
                b"    func_8100abc0();\n"
                b"}\n"
            )

            stdout = io.StringIO()
            argv = ["apply_names.py", "us", "parsing"]
            with (
                patch.object(apply_names, "ROOT", root),
                patch.object(sys, "argv", argv),
                redirect_stdout(stdout),
            ):
                apply_names.main()

            self.assertEqual(fixture.read_bytes(), expected)
            self.assertEqual(stdout.getvalue(), "src/parsing/fixture.c: renamed\n")

    def test_default_leaves_unchanged_files_unwritten_and_silent(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp).resolve()
            symbols = root / "config" / "us" / "symbols" / "nochange.txt"
            symbols.parent.mkdir(parents=True)
            symbols.write_text("FixtureName = 0x81F00ABC; // type:func\n")

            fixtures = {
                root / "src" / "x" / "fixture.c": b"int plain_value(void) { return 1; }\n",
                root / "src" / "y" / "fixture.c": (
                    b"extern int D_81F00DEF;\n"
                    b"void call_unknown(void) { func_81F00DEF(D_81F00DEF); }\n"
                ),
            }
            old_ns = (1_000_000_000_000_000_000, 1_000_000_000_000_000_000)
            before = {}
            for path, data in fixtures.items():
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(data)
                os.utime(path, ns=old_ns)
                before[path] = (path.read_bytes(), path.stat().st_mtime_ns)
                self.assertEqual(before[path], (data, old_ns[1]), path)

            stdout = io.StringIO()
            argv = ["apply_names.py", "us", "nochange"]
            with (
                patch.object(apply_names, "ROOT", root),
                patch.object(sys, "argv", argv),
                redirect_stdout(stdout),
            ):
                apply_names.main()

            self.assertEqual(stdout.getvalue(), "")
            for path, (data, mtime_ns) in before.items():
                self.assertEqual(path.read_bytes(), data, path)
                self.assertEqual(path.stat().st_mtime_ns, mtime_ns, path)


class MapVersionsTests(unittest.TestCase):
    def test_handwritten_destination_names_win(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp).resolve()
            jp_asm = root / "native-jp"
            write_asm(
                root / "work" / "fullasm" / "us" / "main" / "asm",
                0x80001000,
                ("SourceOne", "SourceTwo", "SourceThree"),
            )
            write_asm(
                jp_asm, 0x80002000, ("DestinationOne", "NativeTwo", "NativeThree"),
            )

            jp_symbols = root / "config" / "jp" / "symbols" / "main.txt"
            jp_symbols.parent.mkdir(parents=True)
            original = (
                b"DestinationOne = 0x80002000; // type:func\n"
                b"SourceTwo = 0x80002060; // type:func\n"
            )
            jp_symbols.write_bytes(original)

            output = root / "shared.txt"
            argv = [
                "map_versions.py", "us", "jp", "main",
                "--symbols", str(output), "--b-asm", str(jp_asm),
            ]
            with (
                patch.object(map_versions, "ROOT", root),
                patch.object(sys, "argv", argv),
                redirect_stdout(io.StringIO()),
                redirect_stderr(io.StringIO()),
            ):
                map_versions.main()

            self.assertEqual(output.read_text(), "SourceThree = 0x80002040; // type:func\n")
            self.assertEqual(jp_symbols.read_bytes(), original)

    def test_only_destination_symbol_metadata_is_loaded(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp).resolve()
            write_asm(
                root / "work" / "fullasm" / "us" / "main" / "asm",
                0x80001000,
                ("SourceOne", "SourceTwo"),
            )
            write_asm(
                root / "work" / "fullasm" / "jp" / "main" / "asm",
                0x80002000,
                ("DestinationOne", "NativeTwo"),
            )
            jp_symbols = root / "config" / "jp" / "symbols" / "main.txt"
            jp_symbols.parent.mkdir(parents=True)
            jp_symbols.write_text("DestinationOne = 0x80002000; // type:func\n")

            output = root / "shared.txt"
            argv = ["map_versions.py", "us", "jp", "main", "--symbols", str(output)]
            with (
                patch.object(map_versions, "ROOT", root),
                patch.object(map_versions, "load_names", wraps=map_versions.load_names) as load_names,
                patch.object(sys, "argv", argv),
                redirect_stdout(io.StringIO()),
                redirect_stderr(io.StringIO()),
            ):
                map_versions.main()

            self.assertEqual(output.read_text(), "SourceTwo = 0x80002020; // type:func\n")
            load_names.assert_called_once_with("jp", "main")

    def test_ambiguous_interior_hits_are_omitted(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp).resolve()
            us_asm = root / "work" / "fullasm" / "us" / "main" / "asm"
            jp_asm = root / "native-jp"
            ambiguous = ("lui $v0, %hi({symbol})", "jr $ra", "nop")
            control = ("lui $v1, %hi({symbol})", "jr $ra", "nop")
            # Eight instructions cap similarity with a three-instruction body below 0.6.
            padding = ("addu $t0, $t0, $t1",) * 5
            # The ambiguous US function comes first, so it has no positional predecessor.
            fixtures = (
                (us_asm, (
                    (0x80001000, "AmbiguousAction", ambiguous, "SourceState"),
                    (0x80001020, "UniqueAction", control, "SourceState"),
                )),
                (jp_asm, (
                    (0x80002000, "NativeOne", padding + ambiguous, "NativeStateOne"),
                    (0x80002040, "NativeTwo", padding + ambiguous, "NativeStateTwo"),
                    (0x80002080, "NativeThree", padding + control, "NativeStateThree"),
                )),
            )
            for directory, functions in fixtures:
                directory.mkdir(parents=True)
                lines = []
                for address, name, body, symbol in functions:
                    lines.append(f"glabel {name}")
                    for offset, instruction in enumerate(body):
                        lines.append(
                            f"/* 000000 {address + offset * 4:08X} 00000000 */ "
                            f"{instruction.format(symbol=symbol)}"
                        )
                    lines.append(f"endlabel {name}")
                (directory / "fixture.s").write_text("\n".join(lines) + "\n")

            us_symbols = root / "config" / "us" / "symbols" / "main.txt"
            us_symbols.parent.mkdir(parents=True)
            us_symbols.write_text(
                "AmbiguousAction = 0x80001000; // type:func\n"
                "UniqueAction = 0x80001020; // type:func\n"
            )

            output = root / "shared.txt"
            argv = [
                "map_versions.py", "us", "jp", "main",
                "--symbols", str(output), "--b-asm", str(jp_asm),
            ]
            with (
                patch.object(map_versions, "ROOT", root),
                patch.object(sys, "argv", argv),
                redirect_stdout(io.StringIO()),
                redirect_stderr(io.StringIO()),
            ):
                map_versions.main()

            self.assertEqual(output.read_text(), "UniqueAction = 0x80002094; // type:func\n")

    def test_positional_fallback_keeps_claimed_start(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp).resolve()
            us_asm = root / "work" / "fullasm" / "us" / "main" / "asm"
            jp_asm = root / "native-jp"
            stub = ("jr $ra", "nop")
            tail = ("addiu $v0, $zero, 1", "jr $ra", "nop")
            # US StubThree has no JP copy; the stub before it is placed exactly,
            # so position alone would put StubThree on JP Tail's start.
            fixtures = (
                (us_asm, (
                    (0x80001000, "CallerAction", ("jal StubThree", "nop", "jr $ra", "nop")),
                    (0x80001010, "StubOne", stub),
                    (0x80001018, "StubTwo", stub),
                    (0x80001020, "StubThree", stub),
                    (0x80001028, "TailAction", tail),
                )),
                (jp_asm, (
                    (0x80002000, "NativeCaller", ("jal NativeHelper", "nop", "jr $ra", "nop")),
                    (0x80002010, "NativeStubOne", stub),
                    (0x80002018, "NativeStubTwo", stub),
                    (0x80002020, "NativeTail", tail),
                )),
            )
            for directory, functions in fixtures:
                directory.mkdir(parents=True)
                lines = []
                for address, name, body in functions:
                    lines.append(f"glabel {name}")
                    for offset, instruction in enumerate(body):
                        lines.append(
                            f"/* 000000 {address + offset * 4:08X} 00000000 */ {instruction}"
                        )
                    lines.append(f"endlabel {name}")
                (directory / "fixture.s").write_text("\n".join(lines) + "\n")

            # The Caller's call votes StubThree in first, at a JP-named address
            # that the symbols output then leaves to JP's own name.
            jp_symbols = root / "config" / "jp" / "symbols" / "main.txt"
            jp_symbols.parent.mkdir(parents=True)
            jp_symbols.write_text("NativeHelper = 0x80003000; // type:func\n")

            output = root / "shared.txt"
            argv = [
                "map_versions.py", "us", "jp", "main",
                "--symbols", str(output), "--b-asm", str(jp_asm),
            ]
            with (
                patch.object(map_versions, "ROOT", root),
                patch.object(sys, "argv", argv),
                redirect_stdout(io.StringIO()),
                redirect_stderr(io.StringIO()),
            ):
                map_versions.main()

            self.assertEqual(
                output.read_text(),
                "CallerAction = 0x80002000; // type:func\n"
                "StubOne = 0x80002010; // type:func\n"
                "StubTwo = 0x80002018; // type:func\n"
                "TailAction = 0x80002020; // type:func\n",
            )


class ShareSymbolsTests(unittest.TestCase):
    def test_first_mapper_failure_preserves_destination(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp).resolve()
            jp_symbols = root / "config" / "jp" / "symbols" / "main.txt"
            jp_symbols.parent.mkdir(parents=True)
            original = (
                "NativeRoutine = 0x80002000; // type:func\n\n"
                f"{share_symbols.GEN.format(a='US')}\n"
                "SharedRoutine = 0x80002020; // type:func\n\n"
                f"{share_symbols.OTHER}\n"
                "OtherModuleData_jp = 0x80003000;\n"
            ).encode()
            jp_symbols.write_bytes(original)

            def run(*cmd):
                if cmd[0] == "tools/map_versions.py":
                    sys.exit("tools/map_versions.py failed:\nfixture mapper error")
                self.assertEqual(cmd[0], "tools/fullasm.py")
                return ""

            with (
                patch.object(share_symbols, "ROOT", root),
                patch.object(share_symbols, "run", run),
                patch.object(sys, "argv", ["share_symbols.py", "us", "jp", "main"]),
            ):
                with self.assertRaisesRegex(SystemExit, "fixture mapper error"):
                    share_symbols.main()

            self.assertEqual(jp_symbols.read_bytes(), original)

    def test_mapped_function_tag_at_interior_address(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp).resolve()
            us_asm = root / "work" / "fullasm" / "us" / "main" / "asm"
            jp_asm = root / "work" / "fullasm" / "jp" / "main_native" / "asm"
            us_asm.mkdir(parents=True)
            jp_asm.mkdir(parents=True)
            (us_asm / "fixture.s").write_text(
                "glabel ResetCounter\n"
                "/* 000000 80001000 00000000 */ lui $v0, %hi(CounterState)\n"
                "/* 000000 80001004 00000000 */ jr $ra\n"
                "/* 000000 80001008 00000000 */ sw $zero, %lo(CounterState)($v0)\n"
                "endlabel ResetCounter\n"
            )
            # JP has no function label at the start of the matching instruction run.
            (jp_asm / "fixture.s").write_text(
                "glabel NativeRoutine\n"
                "/* 000000 80002000 00000000 */ nop\n"
                "/* 000000 80002004 00000000 */ lui $v0, %hi(D_80002010)\n"
                "/* 000000 80002008 00000000 */ jr $ra\n"
                "/* 000000 8000200C 00000000 */ sw $zero, %lo(D_80002010)($v0)\n"
                "endlabel NativeRoutine\n"
            )

            us_symbols = root / "config" / "us" / "symbols" / "main.txt"
            us_symbols.parent.mkdir(parents=True)
            us_symbols.write_text("CounterState = 0x8000100C;\n")
            jp_symbols = root / "config" / "jp" / "symbols" / "main.txt"
            jp_symbols.parent.mkdir(parents=True)
            jp_symbols.write_text("NativeRoutine = 0x80002000; // type:func\n")

            def run(*cmd):
                if cmd[0] == "tools/map_versions.py":
                    with patch.object(sys, "argv", list(cmd)):
                        map_versions.main()
                else:
                    self.assertIn(cmd[0], ("tools/fullasm.py", "tools/configure.py"))
                return ""

            argv = ["share_symbols.py", "us", "jp", "main", "--iterations", "1"]
            with (
                patch.object(share_symbols, "ROOT", root),
                patch.object(map_versions, "ROOT", root),
                patch.object(share_symbols, "run", run),
                patch.object(sys, "argv", argv),
                redirect_stdout(io.StringIO()),
                redirect_stderr(io.StringIO()),
            ):
                share_symbols.main()

            header = share_symbols.GEN.format(a="US")
            generated = jp_symbols.read_text().split(header + "\n", 1)[1]
            self.assertCountEqual(
                generated.splitlines(),
                [
                    "ResetCounter = 0x80002004; // type:func",
                    "CounterState = 0x80002010;",
                ],
            )

    def test_regeneration_keeps_attributes_only_at_same_address(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp).resolve()
            jp_symbols = root / "config" / "jp" / "symbols" / "main.txt"
            jp_symbols.parent.mkdir(parents=True)
            header = share_symbols.GEN.format(a="US")
            jp_symbols.write_text(
                "NativeRoutine = 0x80002000; // type:func\n\n"
                f"{header}\n"
                "StableRoutine = 0x80002020; // type:func force_not_migration\n"
                "MovedRoutine = 0x80002040; // type:func force_not_migration\n\n"
                f"{share_symbols.OTHER}\n"
                "OtherModuleData_jp = 0x80003000;\n"
            )

            def run(*cmd):
                if cmd[0] == "tools/map_versions.py":
                    Path(cmd[cmd.index("--symbols") + 1]).write_text(
                        "StableRoutine = 0x80002020; // type:func\n"
                        "MovedRoutine = 0x80002060; // type:func\n"
                    )
                else:
                    self.assertIn(cmd[0], ("tools/fullasm.py", "tools/configure.py"))
                return ""

            argv = ["share_symbols.py", "us", "jp", "main", "--iterations", "1"]
            with (
                patch.object(share_symbols, "ROOT", root),
                patch.object(share_symbols, "run", run),
                patch.object(sys, "argv", argv),
                redirect_stdout(io.StringIO()),
            ):
                share_symbols.main()

            generated = jp_symbols.read_text().split(header + "\n", 1)[1]
            self.assertCountEqual(
                generated.split(share_symbols.OTHER, 1)[0].strip().splitlines(),
                [
                    "StableRoutine = 0x80002020; // type:func force_not_migration",
                    "MovedRoutine = 0x80002060; // type:func",
                ],
            )

    def test_main_renames_only_automatic_overlay_collision(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp).resolve()
            us_asm = root / "work" / "fullasm" / "us" / "main" / "asm"
            jp_asm = root / "work" / "fullasm" / "jp" / "main_native" / "asm"
            automatic = "func_80001000"
            explicit = "func_80001008"
            for directory, address, names in (
                (us_asm, 0x80001000, (automatic, explicit)),
                (jp_asm, 0x80002000, ("NativeFirst", "NativeSecond")),
            ):
                directory.mkdir(parents=True)
                (directory / "fixture.s").write_text(
                    f"glabel {names[0]}\n"
                    f"/* 000000 {address:08X} 00000000 */ jr $ra\n"
                    f"/* 000000 {address + 4:08X} 00000000 */ nop\n"
                    f"endlabel {names[0]}\n"
                    f"glabel {names[1]}\n"
                    f"/* 000000 {address + 8:08X} 00000000 */ jr $ra\n"
                    f"/* 000000 {address + 12:08X} 00000000 */ move $v0, $zero\n"
                    f"endlabel {names[1]}\n"
                )

            jp_config = root / "config" / "jp"
            jp_symbols = jp_config / "symbols" / "main.txt"
            jp_symbols.parent.mkdir(parents=True)
            jp_symbols.write_text("")
            (jp_config / "fixture_overlay.yaml").write_text("{}\n")
            (jp_symbols.parent / "fixture_overlay.txt").write_text(
                f"{explicit} = 0x80003000; // type:func\n"
            )
            overlay_asm = jp_asm.parent.parent / "fixture_overlay_native" / "asm"
            overlay_asm.mkdir(parents=True)
            (overlay_asm / "fixture.s").write_text(f"jal {automatic}\nnop\njal {explicit}\nnop\n")

            def run(*cmd):
                if cmd[0] == "tools/map_versions.py":
                    with patch.object(sys, "argv", list(cmd)):
                        map_versions.main()
                else:
                    self.assertIn(cmd[0], ("tools/fullasm.py", "tools/configure.py"))
                return ""

            argv = ["share_symbols.py", "us", "jp", "main", "--iterations", "1"]
            with (
                patch.object(share_symbols, "ROOT", root),
                patch.object(map_versions, "ROOT", root),
                patch.object(share_symbols, "run", run),
                patch.object(sys, "argv", argv),
                redirect_stdout(io.StringIO()),
                redirect_stderr(io.StringIO()),
            ):
                share_symbols.main()

            main, _, other = jp_symbols.read_text().partition(share_symbols.OTHER + "\n")
            self.assertIn(f"{automatic} = 0x80002000; // type:func\n", main)
            self.assertIn(f"{explicit} = 0x80002008; // type:func\n", main)
            self.assertEqual(other, f"{automatic}_jp = 0x80001000; // type:func\n")

    def test_overlay_keeps_main_name_binding(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp).resolve()
            symbols = root / "config" / "jp" / "symbols"
            symbols.mkdir(parents=True)
            main_symbols = symbols / "main.txt"
            original = b"SharedTable = 0x80003000;\r\nSharedFlags = 0x80003040;\r\n"
            main_symbols.write_bytes(original)
            overlay = symbols / "fixture_overlay.txt"
            overlay.write_text("")

            def run(*cmd):
                if cmd[0] == "tools/map_versions.py":
                    Path(cmd[cmd.index("--symbols") + 1]).write_text(
                        "SharedTable = 0x80003020;\n"
                        "SharedFlags = 0x80003040;\n"
                        "OverlayOnly = 0x80004000;\n"
                    )
                return ""

            argv = ["share_symbols.py", "us", "jp", "fixture_overlay", "--iterations", "1"]
            with (
                patch.object(share_symbols, "ROOT", root),
                patch.object(share_symbols, "run", run),
                patch.object(sys, "argv", argv),
                redirect_stdout(io.StringIO()),
                redirect_stderr(io.StringIO()),
            ):
                share_symbols.main()

            header, generated = overlay.read_text().strip().split("\n", 1)
            self.assertEqual(header, share_symbols.GEN.format(a="US"))
            self.assertCountEqual(
                generated.splitlines(),
                ["SharedFlags = 0x80003040;", "OverlayOnly = 0x80004000;"],
            )
            self.assertEqual(main_symbols.read_bytes(), original)

    def test_overlapping_sibling_overlay_addresses(self):
        with tempfile.TemporaryDirectory(dir=".") as temp:
            root = Path(temp).resolve()
            symbols = root / "config" / "jp" / "symbols"
            symbols.mkdir(parents=True)
            (symbols / "main.txt").write_text("MainData = 0x80001000;\n")
            selected = symbols / "overlay_one.txt"
            selected_base = "LocalData = 0x80002000;\n"
            selected.write_text(selected_base)
            sibling = symbols / "overlay_two.txt"
            sibling_contents = b"SiblingData = 0x80002020;\r\n"
            sibling.write_bytes(sibling_contents)
            shared_entry = "SharedData = 0x80002020;"
            calls = []

            def run(*cmd):
                calls.append(cmd)
                if cmd[0] == "tools/map_versions.py":
                    Path(cmd[cmd.index("--symbols") + 1]).write_text(shared_entry + "\n")
                return ""

            with (
                patch.object(share_symbols, "ROOT", root),
                patch.object(share_symbols, "run", run),
                patch.object(sys, "argv", ["share_symbols.py", "us", "jp", selected.stem]),
                redirect_stdout(io.StringIO()),
            ):
                share_symbols.main()

            header = share_symbols.GEN.format(a="US")
            self.assertEqual(selected.read_text(), f"{selected_base}\n{header}\n{shared_entry}\n")
            self.assertEqual(sibling.read_bytes(), sibling_contents)

            mapping_calls = [cmd for cmd in calls if cmd[0] == "tools/map_versions.py"]
            disassembly_calls = [cmd for cmd in calls if cmd[0] == "tools/fullasm.py"]
            self.assertTrue(mapping_calls, "no symbol mapping requested")
            self.assertTrue(disassembly_calls, "no disassembly requested")
            for cmd in mapping_calls:
                self.assertEqual(cmd[3], selected.stem, cmd)
            for cmd in disassembly_calls:
                self.assertEqual(cmd[2], selected.stem, cmd)


if __name__ == "__main__":
    unittest.main()
