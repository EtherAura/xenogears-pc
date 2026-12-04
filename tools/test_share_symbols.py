"""Synthetic CLI tests for the symbol mapper used by share_symbols."""

import io
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

import map_versions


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


if __name__ == "__main__":
    unittest.main()
