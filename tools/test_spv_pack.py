"""tools/spv_pack.py on made-up shaders: what it packs unpacks word for word, variants of one shader become alike,
damaged packs and wrong inputs are refused, and a finished program's shaders can be listed. And the one file that holds
a program's shaders (port/src/shared/spv_shared.c), packed and as they are."""

import array
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import spv_pack  # noqa: E402

SCRIPT = Path(__file__).resolve().with_name("spv_pack.py")
SHARED = SCRIPT.parent.parent / "port/src/shared/spv_shared.c"


def ins(opcode: int, *words: int) -> list[int]:
    return [(len(words) + 1) << 16 | opcode, *words]


def shader(first: int = 1, constants: int = 2, value: int = 7) -> array.array:
    """A function that adds a constant to what a variable holds until it is large, with a loop, a phi whose operand
    comes later, a decoration, an instruction set and an opcode past the table. Its ids start at first, and its
    constants are as many as asked for: variants of one source, whose ids differ from there on."""
    ids = iter(range(first, first + 1000))
    glsl, void, kind, uint, pointer, variable, main = (next(ids) for _ in range(7))
    numbers = [next(ids) for _ in range(constants)]
    entry, head, body, end = (next(ids) for _ in range(4))
    loaded, joined, added, larger, made = (next(ids) for _ in range(5))
    words = [0x07230203, 0x00010600, 0x000D000B, next(ids), 0]
    words += ins(17, 1) + ins(11, glsl, 0x4C534C47, 0x6474732E, 0x3035342E, 0) + ins(14, 0, 1)
    words += ins(71, variable, 30, 0) + ins(19, void) + ins(33, kind, void) + ins(21, uint, 32, 0)
    words += ins(32, pointer, 1, uint)
    for i, number in enumerate(numbers):
        words += ins(43, uint, number, value + i)
    words += ins(59, pointer, variable, 1)
    words += ins(54, void, main, 0, kind) + ins(248, entry)
    words += ins(61, uint, loaded, variable, 2, 4) + ins(249, head)
    words += ins(248, head) + ins(245, uint, joined, loaded, entry, added, body)
    words += ins(5000, 3, 0xFFFFFFFF, 0) + ins(246, end, body, 0) + ins(250, joined, body, end)
    words += ins(248, body) + ins(128, uint, added, joined, numbers[0]) + ins(170, uint, larger, added, numbers[-1])
    words += ins(12, uint, made, glsl, 41, added, larger) + ins(62, variable, made) + ins(249, head)
    words += ins(248, end) + ins(253) + ins(56)
    return array.array("I", words)


def inc(words: array.array) -> str:
    """As glslc -mfmt=c writes a module: {0x07230203,...,0x00000001}."""
    text = [f"0x{word:08x}" for word in words]
    return "{" + ",\n".join(",".join(text[i:i + 8]) for i in range(0, len(text), 8)) + "}\n"


class SpvPackTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(dir=".")
        self.addCleanup(temporary.cleanup)
        self.folder = Path(temporary.name)
        self.shaders = [("one.vert", shader()), ("one_wide.vert", shader(constants=5)),
                        ("two.frag", shader(first=40, value=900)), ("header.comp", shader()[:5])]
        listing = "#define XG_SPV_LIST(X)"
        for name, words in self.shaders:
            listing += f' \\\n    X({name.replace(".", "_")}, "{name}")'
            (self.folder / f"{name}.spv.inc").write_text(inc(words), encoding="ascii")
        self.listing = self.folder / "xg_spv_list.h"
        self.listing.write_text(listing + "\n", encoding="ascii")

    def run_tool(self, *args, code=0, **env):
        result = subprocess.run([sys.executable, "-B", str(SCRIPT), *map(str, args)], capture_output=True, text=True,
                                env={**os.environ, **env})
        self.assertEqual(result.returncode, code, result.stdout + result.stderr)
        return result

    def packed(self) -> bytes:
        out = self.folder / "pack.inc"
        self.run_tool("pack", self.listing, out)
        words = array.array("I", (int(word, 16) for word in re.findall(r"0x([0-9a-f]{8}),", out.read_text())))
        self.assertEqual(re.sub(r"0x[0-9a-f]{8},|\n", "", out.read_text()), "")
        return spv_pack.bytes_of(words)

    def test_a_pack_holds_every_word(self):
        self.assertEqual(spv_pack.unpack(self.packed()), self.shaders)

    def test_the_struct_names_every_shader_with_its_size_and_the_pack_has_its_sums(self):
        out = self.folder / "words.h"
        self.run_tool("words", self.listing, out)
        header = out.read_text(encoding="ascii")
        self.assertEqual(re.findall(r"^    uint32_t (\w+)\[(\d+)\];$", header, re.M),
                         [(name.replace(".", "_"), str(len(words))) for name, words in self.shaders])
        sums = re.search(r"#define XG_SPV_SUMS \{UINT64_C\((0x\w{16})\), UINT64_C\((0x\w{16})\)\}", header)
        data = self.packed()
        self.assertEqual([int(value, 16) for value in sums.groups()],
                         [int.from_bytes(data[at:at + 8], "little") for at in (16, 24)])
        together = [word for _, words in self.shaders for word in words]
        self.assertEqual(int(sums[1], 16), sum(together) % 2**64)

    def test_a_program_keeps_them_packed_or_as_they_are(self):
        self.run_tool("words", self.listing, self.folder / "xg_spv_words.h")
        self.run_tool("pack", self.listing, self.folder / "xg_spv_pack.inc")
        (self.folder / "xg_spv_plain.inc").write_text("".join(f'#include "{name}.spv.inc"\n,\n' for name, _ in self.shaders))
        # code that names them: it writes its shaders' words, or what is there before they are unpacked
        (self.folder / "code.c").write_text('#include <stdio.h>\n#include "xg_spv_words.h"\nint main(void) {\n'
                                            "    fwrite(&xgSpvWords, sizeof xgSpvWords, 1, stdout);\n    return 0;\n}\n")
        compiler = shutil.which("cc") or shutil.which("gcc") or "clang"
        ways = {"packed": ["-DXG_PACK_SHADERS=1"], "plain": []}
        for way, defines in ways.items():
            for source, name in ((self.folder / "code.c", "code"), (SHARED, "shaders")):
                subprocess.run([compiler, "-c", f"-I{self.folder}", *defines, str(source), "-o",
                                str(self.folder / f"{name}-{way}.o")], check=True, capture_output=True)
        together = b"".join(spv_pack.bytes_of(words) for _, words in self.shaders)
        for code, kept in (("packed", bytes(len(together))), ("plain", together)):
            for shaders in ways:
                with self.subTest(code=code, shaders=shaders):
                    program = self.folder / f"{code}-{shaders}"
                    linked = subprocess.run([compiler, str(self.folder / f"code-{code}.o"), str(self.folder / f"shaders-{shaders}.o"),
                                             "-o", str(program)], capture_output=True, text=True)
                    if code != shaders:  # code built the one way with shaders kept the other: no program
                        self.assertNotEqual(linked.returncode, 0)
                        symbol = "xgSpvWords" if code == "packed" else "xgSpvWordsPlain"
                        self.assertRegex(linked.stderr, rf"\b_?{symbol}\b")
                        continue
                    self.assertEqual(linked.returncode, 0, linked.stderr)
                    self.assertEqual(subprocess.run([str(program.resolve())], check=True, capture_output=True).stdout, kept)
                    self.assertEqual(spv_pack.MAGIC in program.read_bytes(), code == "packed")

    def test_variants_become_alike(self):
        one, other = shader(), shader(constants=9)
        start = [list(words).index(5 << 16 | 54) for words in (one, other)]
        self.assertNotEqual(one[start[0]:], other[start[1]:])
        made = [spv_pack.relative(words) for words in (one, other)]
        # but for the constants and types themselves, which keep their own numbers
        differ = [(a, b) for a, b in zip(made[0][start[0]:], made[1][start[1]:]) if a != b]
        plain = [(a, b) for a, b in zip(one[start[0]:], other[start[1]:]) if a != b]
        self.assertLess(len(differ), len(plain) / 4)
        for words, changed in zip((one, other), made):
            self.assertEqual(spv_pack.restore(changed), words)

    def test_ids_as_large_as_they_get(self):
        most = 4194303  # SPIR-V's own limit
        words = array.array("I", [0x07230203, 0x00010600, 0, most, 0, *ins(54, 1, most - 1, 0, 3),
                                  *ins(128, 1, 2, most - 1, 0), *ins(249, most - 2)])
        self.assertEqual(spv_pack.restore(spv_pack.relative(words)), words)
        # one that a distance has no room for: the command unpacks what it packed, and stops
        words[-1] = 0xC0000000
        (self.folder / "two.frag.spv.inc").write_text(inc(words), encoding="ascii")
        result = self.run_tool("pack", self.listing, self.folder / "out", code=1)
        self.assertIn("does not unpack to the shaders", result.stderr)
        self.assertFalse((self.folder / "out").exists())

    def test_outputs_are_written_when_they_change(self):
        past = 1_000_000_000
        for command in ("words", "pack"):
            out = self.folder / command
            self.run_tool(command, self.listing, out)
            text = out.read_text()
            os.utime(out, (past, past))
            self.run_tool(command, self.listing, out)
            self.assertEqual((out.stat().st_mtime, out.read_text()), (past, text))
            (self.folder / "two.frag.spv.inc").write_text(inc(shader(value=5)), encoding="ascii")
            self.run_tool(command, self.listing, out)
            self.assertNotEqual(out.read_text(), text)
            (self.folder / "two.frag.spv.inc").write_text(inc(self.shaders[2][1]), encoding="ascii")

    def test_a_program_lists_its_shaders(self):
        program = self.folder / "program"
        program.write_bytes(b"\x7fELF" + os.urandom(1001) + self.packed() + b"after it")
        lines = [f"{name}\t{4 * len(words)}\t{hashlib.sha256(spv_pack.bytes_of(words)).hexdigest()}"
                 for name, words in self.shaders]
        self.assertEqual(self.run_tool("list", program).stdout.splitlines(), lines)
        self.assertEqual(self.run_tool("list", program, program).stdout.splitlines(), lines * 2)
        program.write_bytes(b"\x7fELF" + bytes(1000))
        self.assertIn("no packed shaders", self.run_tool("list", program, code=1).stderr)

    def test_a_cut_pack_is_refused_without_a_traceback(self):
        data = self.packed()
        program = self.folder / "program"
        for size in (len(spv_pack.MAGIC), 39, 559, 560, 561, len(data) - 1):
            with self.subTest(size=size):
                program.write_bytes(b"header" + data[:size])
                self.assertEqual(self.run_tool("list", program, code=1).stderr, "spv_pack: cut short\n")

    def test_damage_is_refused(self):
        data = self.packed()
        taken = 0
        for at in range(8, len(data)):
            changed = bytearray(data)
            changed[at] ^= 0x10
            try:
                self.assertEqual([words for _, words in spv_pack.unpack(bytes(changed))],
                                 [words for _, words in self.shaders], f"byte {at}")
                taken += 1  # (a name, padding, or a number that only allows more)
            except (ValueError, IndexError, spv_pack.struct.error, spv_pack.lzma.LZMAError, UnicodeDecodeError):
                pass
        names = sum(len(name) + 1 for name, _ in self.shaders)
        self.assertLess(taken, names + 40)

    def test_wrong_inputs_stop_the_build(self):
        good = (self.folder / "two.frag.spv.inc").read_text(encoding="ascii")
        for text, said in ((good.replace("0x07230203", "0x7230203"), "two.frag.spv.inc is not a list"),
                           (inc(array.array("I", [1, 2, 3, 4, 5])), "two.frag: not SPIR-V"),
                           (inc(array.array("I", [*shader(), 0])), "has 0 words"),
                           (inc(array.array("I", [*shader(), 9 << 16 | 61, 1])), "has 9 words"),
                           (inc(array.array("I", [*shader(), 2 << 16 | 61, 1])), "is short")):
            (self.folder / "two.frag.spv.inc").write_text(text, encoding="ascii")
            self.assertIn(said, self.run_tool("pack", self.listing, self.folder / "out", code=1).stderr)
            self.assertFalse((self.folder / "out").exists())
        self.listing.write_text("#define XG_SPV_LIST(X)\n", encoding="ascii")
        self.assertIn("names no shader", self.run_tool("words", self.listing, self.folder / "out", code=1).stderr)
        self.assertEqual(self.run_tool("words", self.listing, code=2).stdout, "")

    def test_a_python_without_lzma_says_so(self):
        (self.folder / "lzma.py").write_text("raise ImportError\n", encoding="ascii")
        env = {"PYTHONPATH": str(self.folder.resolve())}
        self.run_tool("words", self.listing, self.folder / "words.h", **env)
        self.assertIn("XG_SPV_SUMS", (self.folder / "words.h").read_text())
        for command in (("pack", self.listing, self.folder / "out"), ("list", self.listing)):
            result = self.run_tool(*command, code=1, **env)
            self.assertRegex(result.stderr, r"^spv_pack: this Python has no lzma module[^\n]*\n$")
        missing = self.run_tool("words", self.folder / "missing", self.folder / "out", code=1, **env)
        self.assertRegex(missing.stderr, r"^spv_pack: .*missing.*\n$")


if __name__ == "__main__":
    unittest.main()
