"""tools/ps1_build.py: the define stays out of the retail build, and what does not fit or changes more than its modules
is refused, on synthetic images (no game data). With the retail build and the toolchain, its real modules too."""
import contextlib
import hashlib
import io
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import configure as C
import ps1_build as B
import ps1_image as P
import variant_diff as V
from test_ps1_image import ENTRIES, EXE, FX, PACKED, RAW, edited
from test_variant_diff import make_image
from xenofs import RAW_SECTOR

ROOT = Path(__file__).resolve().parent.parent
SOURCE = "src/menu/m_801C65F4.c"
FUNCTION = "initPrimitives_348_cursor"


def unbuilt() -> str:
    """What the real modules' build lacks here; empty: nothing."""
    try:
        B.changed_modules("us")
    except (ValueError, OSError) as error:
        return str(error)
    return ""


class RuleTests(unittest.TestCase):
    MODULE = C.Module("us", "menu", "menu.bin", "", 100, Path("menu.yaml"))

    def lines(self, flags: str = "") -> list[str]:
        return C.c_lines(self.MODULE, SOURCE, "out/x.c", *C.load_presets(), flags)

    def test_the_define_is_off_in_the_retail_rules(self):
        self.assertNotIn(B.DEFINE, "\n".join(C.rule_lines() + self.lines()))
        names = ["tools/configure.py", "config/build.yaml", "build.ninja", "port/CMakeLists.txt", "tools/pc_sources.py"]
        there = [name for name in names if (ROOT / name).is_file()]
        self.assertIn("tools/configure.py", there)
        for name in there:
            with self.subTest(name):
                self.assertNotIn(B.DEFINE, (ROOT / name).read_text())

    def test_the_define_is_all_that_is_added(self):
        plain, ours = self.lines(), self.lines(f" -D{B.DEFINE}")
        self.assertEqual([(a, b) for a, b in zip(plain, ours, strict=True) if a != b],
                         [("  ver = US", f"  ver = US -D{B.DEFINE}")])

    def test_the_retail_build_is_only_read(self):
        """Every output of the build file lies in the tool's own folder, the linker's .map and .ok too."""
        script = f"build/us/{SOURCE}.o(.text); build/us/src/menu/other.c.o(.text);"
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / self.MODULE.linker_script).parent.mkdir(parents=True)
            (Path(tmp) / self.MODULE.linker_script).write_text(script)
            with mock.patch.object(C, "ROOT", Path(tmp)), mock.patch.object(B, "ROOT", Path(tmp)):
                text, scripts = B.ninja_text({"menu": (self.MODULE, [SOURCE])}, "own")
        outputs = [name for line in text.splitlines() if line.startswith("build ")
                   for name in line.removeprefix("build ").split(":")[0].split() if name != "|"]
        outputs += [line.split()[-1] for line in text.splitlines() if line.startswith(("  ok = ", "  map = "))]
        self.assertGreater(len(outputs), 10)
        self.assertEqual([name for name in outputs if not name.startswith("own/")], [])
        self.assertEqual(scripts, {f"own/{variant}/menu.ld": script.replace(f"build/us/{SOURCE}", f"own/{variant}/{SOURCE}")
                                   for variant in ("retail", "changed")})

    def test_a_missing_part_is_named(self):
        with self.assertRaisesRegex(ValueError, r"no split \(linker/none.ld is missing\): run python tools/configure.py us"):
            B.need(["tools/configure.py", "linker/none.ld"], "split", "python tools/configure.py us")
        with mock.patch("shutil.which", return_value=None), self.assertRaisesRegex(ValueError, "no ninja: install it"):
            B.changed_modules("us")


class ModuleTests(unittest.TestCase):
    def test_another_size_is_refused(self):
        for data in (RAW[:-4], RAW + bytes(4)):
            with self.assertRaisesRegex(ValueError, f"raw has {len(data)} bytes .* exactly the 5000 of retail's"):
                B.check_module("raw", RAW, data)
        with self.assertRaisesRegex(ValueError, "nothing would change"):
            B.check_module("raw", RAW, RAW)
        B.check_module("raw", RAW, edited(RAW, 9))

    def test_a_moved_symbol_is_refused(self):
        retail = {"801c5000 00000010 T first", "801c5010 00000008 T second"}
        B.check_layout("raw", retail, set(retail))
        with self.assertRaisesRegex(ValueError, r"moves or resizes 2 symbols \(first, second\)"):
            B.check_layout("raw", retail, {"801c5000 00000014 T first", "801c5014 00000008 T second"})


class ImageTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)
        room = P.lzss_compress(PACKED) + bytes(64)
        # 0F/01 lies in none of the modules.
        self.image = make_image(self.dir / "disc.bin", {
            (0, 2): EXE, (1, 1): RAW, (1, 2): room, (1, 3): b"other" * 900, (1, 4): room, (2, 1): PACKED, (2, 2): room,
            (2, 3): PACKED[:-4], (0x0E, 2): FX, (0x0E, 3): FX, (0x0F, 1): FX})
        whole = bytearray(self.image.read_bytes())
        for at in range(15, len(whole), RAW_SECTOR):
            whole[at] = 2  # Mode 2, which make_image leaves out
        self.image.write_bytes(whole)
        self.out = self.dir / "new.bin"

    def make(self, force: bool = False, **modules: tuple[bytes, bytes]) -> list[str]:
        built = {}
        for name, (retail, changed) in modules.items():
            path = self.dir / f"{name}.module"
            path.write_bytes(changed)
            built[name] = B.Module(retail, path, name)
        return B.make_image("us", self.image, built, self.out, force, ENTRIES)

    def names(self) -> set[str]:
        return {path.name for path in self.dir.iterdir() if path.suffix != ".module"}

    def also_writing(self, at: int, data: bytes):
        """compare() of a new image that holds these bytes too, somewhere."""
        compare = B.compare

        def wrapped(given, made, *rest):
            with open(made, "r+b") as image:
                image.seek(at)
                image.write(data)
            return compare(given, made, *rest)

        return mock.patch.object(B, "compare", wrapped)

    def test_only_the_module_changes(self):
        lines = self.make(raw=(RAW, edited(RAW, 10)), copied=(PACKED, edited(PACKED, 5)))
        self.assertEqual([line for line in lines[:-1] if " differs: " in line],
                         ["01/01 differs: raw", "01/04 differs: copied", "02/01 differs: copied", "02/02 differs: copied",
                          "02/03 differs: copied"])
        self.assertRegex(lines[-1], r"^nothing else differs: \d+ of \d+ sectors, all of them in raw, copied$")
        self.assertEqual(self.names(), {"disc.bin", "new.bin", "new.cue"})

    def test_a_file_that_spans_the_module_is_expected(self):
        lines = self.make(exe=(EXE, edited(EXE, 9)))  # one file under two names
        self.assertEqual([line for line in lines[:-1] if " differs: " in line],
                         ["00/02 differs: it spans exe", "SLUS_006.64 differs: exe"])
        self.assertIn("nothing else differs: 1 of ", lines[-1])

    def test_a_difference_elsewhere_is_refused_and_removed(self):
        with V.Image(self.image) as disc:
            other, table = disc.files[(1, 3)][1], 0x18
            last = disc.sectors - 1
        for name, lba, offset in (("another file", other, 24), ("the file table", table, 1000), ("the last sector", last, 2351),
                                  ("a sector's header", other, 13)):
            for force in (False, True):
                with self.subTest(name, force=force):
                    old = self.image.read_bytes()[lba * RAW_SECTOR + offset]
                    with self.also_writing(lba * RAW_SECTOR + offset, bytes([old ^ 1])), \
                            self.assertRaisesRegex(ValueError, f"in 1 sectors outside the changed modules' places, from sector {lba} on"):
                        self.make(force=force, raw=(RAW, edited(RAW, 10)))
                    self.assertEqual(self.names(), {"disc.bin"})

    def test_a_module_that_was_not_written_is_refused_and_removed(self):
        with V.Image(self.image) as disc:
            at = disc.files[(1, 1)][1] * RAW_SECTOR + 24
        with self.also_writing(at, RAW[:16]), self.assertRaisesRegex(ValueError, "does not hold the new raw in 01/01"):
            self.make(raw=(RAW, edited(RAW, 10)))
        self.assertEqual(self.names(), {"disc.bin"})

    def test_a_failed_comparison_leaves_what_was_there(self):
        """With force: the earlier files, whichever there are, keep their bytes, and nothing else stays."""
        with V.Image(self.image) as disc:
            other, own = (disc.files[key][1] * RAW_SECTOR + 24 for key in ((1, 3), (1, 1)))
        failures = (("a difference elsewhere", self.also_writing(other, b"x"), ValueError,
                     f"^{self.out} differs from {self.image} in 1 sectors outside"),
                    ("a module that was not written", self.also_writing(own, RAW[:16]), ValueError,
                     f"^{self.out} does not hold the new raw in 01/01"),
                    ("an interruption", mock.patch.object(V, "compare_files", side_effect=KeyboardInterrupt),
                     KeyboardInterrupt, ""))
        cue = self.out.with_suffix(".cue")
        for name, failure, error, message in failures:
            for there in ((), (self.out,), (cue,), (self.out, cue)):
                with self.subTest(name, there=[path.name for path in there]):
                    for path in (self.out, cue):
                        path.unlink(missing_ok=True)
                    for path in there:
                        path.write_text(f"my {path.name}")
                    with failure, self.assertRaisesRegex(error, message):
                        self.make(force=True, raw=(RAW, edited(RAW, 10)))
                    self.assertEqual(self.names(), {"disc.bin", *(path.name for path in there)})
                    for path in there:
                        self.assertEqual(path.read_text(), f"my {path.name}")

    def test_force_replaces_both_files(self):
        cue, module = self.out.with_suffix(".cue"), edited(RAW, 10)
        for path in (self.out, cue):
            path.write_text(f"my {path.name}")
        with self.assertRaisesRegex(ValueError, "new.bin exists already"):
            self.make(raw=(RAW, module))
        self.assertEqual([path.read_text() for path in (self.out, cue)], ["my new.bin", "my new.cue"])
        lines = self.make(force=True, raw=(RAW, module))
        self.assertRegex(lines[1], f"^{self.out}: 1 of [0-9]+ sectors differ from {self.image}$")
        self.assertEqual(self.names(), {"disc.bin", "new.bin", "new.cue"})
        self.assertIn('FILE "new.bin" BINARY', cue.read_text())
        with V.Image(cue) as new:
            self.assertEqual(new.read_file(1, 1), module)

    def test_another_size_is_refused(self):
        with self.assertRaisesRegex(ValueError, "exactly the 5000"):
            self.make(raw=(RAW, RAW + b"x"))
        self.assertEqual(self.names(), {"disc.bin"})

    def test_a_module_changed_before_is_refused(self):
        with self.assertRaisesRegex(ValueError, r"raw module \(01/01\) is not the retail one"):
            self.make(raw=(edited(RAW, 1), edited(RAW, 10)))
        self.assertEqual(self.names(), {"disc.bin"})

    def test_another_disc_is_refused(self):
        self.image = make_image(self.dir / "disc.bin", {(1, 1): RAW}, "SLUS_006.69", 2)
        with self.assertRaisesRegex(ValueError, "Disc 2 is not supported"):
            self.make(raw=(RAW, edited(RAW, 10)))

    def test_command_says_what_is_missing(self):
        err = io.StringIO()
        with mock.patch.object(B, "changed_modules", side_effect=ValueError("no split")), contextlib.redirect_stderr(err):
            self.assertEqual(B.main(["us", "--image", str(self.image), "--out", str(self.out)]), 1)
        self.assertEqual(err.getvalue(), "ps1_build: no split\n")
        self.assertEqual(self.names(), {"disc.bin"})


LACKS = unbuilt()


def copy_if_there(source: str, target: str) -> None:
    """copytree()'s copy: a file that another build replaces just now may be gone since it was listed."""
    with contextlib.suppress(FileNotFoundError):
        shutil.copy2(source, target)


def state(folder: Path) -> dict[Path, tuple[int, ...]]:
    """What a write, a replacement or a removal changes, of a folder and of everything in it."""
    found = {path: path.lstat() for path in (folder, *folder.rglob("*"))}
    return {path: (s.st_ino, s.st_size, s.st_mtime_ns, s.st_ctime_ns) for path, s in found.items()}


@unittest.skipIf(LACKS, f"the real modules: {LACKS}")
class RealModuleTests(unittest.TestCase):
    """In a tree that is this one but for its retail build, a copy: what changes there, build_modules() did, and not
    another build that runs beside the tests."""

    @classmethod
    def setUpClass(cls):
        cls.dir, tree = (Path(cls.enterClassContext(tempfile.TemporaryDirectory())) for _ in range(2))
        for name in ("asm", "config", "disc", "include", "linker", "src", "tools"):
            (tree / name).symlink_to(ROOT / name)
        cls.retail = tree / "build/us"
        shutil.copytree(ROOT / "build/us", cls.retail, copy_function=copy_if_there)
        cls.enterClassContext(contextlib.chdir(tree))
        for module in (B, C, P, V):
            for name, value in list(vars(module).items()):
                if isinstance(value, Path) and value.is_relative_to(ROOT):  # ROOT and the paths made from it
                    cls.enterClassContext(mock.patch.object(module, name, tree / value.relative_to(ROOT)))
        cls.before = state(cls.retail)
        cls.modules = B.build_modules("us", str(cls.dir))

    def test_without_the_define_it_is_retails(self):
        sha1 = {mod.name: mod.sha1 for mod in C.load_modules("us")}
        self.assertEqual(set(self.modules), {"menu"})
        self.assertEqual(hashlib.sha1((self.dir / "retail/menu.bin").read_bytes()).hexdigest(), sha1["menu"])
        self.assertEqual(hashlib.sha1(self.modules["menu"].retail).hexdigest(), sha1["menu"])

    def test_with_it_only_the_change_differs(self):
        retail, changed = self.modules["menu"].retail, self.modules["menu"].path.read_bytes()
        self.assertEqual(len(changed), len(retail))
        entry = next(e for e in P.manifest("us")["files"] if e["name"] == "menu")
        rec = V.compare_module("menu", entry, retail, changed, V.Layout("us", "menu"), V.PortCopies(None), False)
        self.assertEqual([(item["name"], item["words"]) for item in rec["functions"]], [(FUNCTION, 1)])
        self.assertEqual((rec["data"], rec["appended"]), ([], None))
        self.assertEqual(B.symbols(self.dir / "retail/menu.elf"), B.symbols(self.dir / "changed/menu.elf"))

    def test_the_retail_build_is_untouched(self):
        """Nothing in the copy was written, replaced, added or removed, and no command names the one it was made from."""
        changed = {str(path.relative_to(self.retail)) for path, _ in state(self.retail).items() ^ self.before.items()}
        self.assertEqual(changed, set())
        self.assertNotIn(str(ROOT / "build/us"), (self.dir / "build.ninja").read_text())

    def test_a_module_that_grows_is_refused(self):
        """The same build with a change that adds instructions: the linker's image is too big, or things move."""
        src = self.dir / "grown.c"
        call = "    resetCursorState();\n    for (i = 0; i < 2; i++) {\n"
        text = (ROOT / SOURCE).read_text()
        self.assertEqual(text.count(call), 1)
        src.write_text(text.replace(call, f"#ifdef {B.DEFINE}\n    resetCursorState();\n#endif\n{call}"))
        make_lines = C.c_lines

        def grown(mod, source, *rest):
            return [line.replace(f"cpp {source} ", f"cpp {src} ") for line in make_lines(mod, source, *rest)]

        with mock.patch.object(C, "c_lines", grown), self.assertRaisesRegex(ValueError, "do not build|moves or resizes|exactly"):
            B.build_modules("us", str(self.dir / "grown"))


if __name__ == "__main__":
    unittest.main()
