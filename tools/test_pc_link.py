#!/usr/bin/env python3
"""Ownership checks for platform references to generated module data, the
copy lists that fill the generated data from the player's disc, the layout
probes, and the one-object-per-PS1-address check."""
import contextlib
import io
import os
import re
import shutil
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import DEFAULT, patch

import subprocess

import pc_link
import stubcheck
from pc_link import (SEPARATE, Image, ProbeError, alias_declarations, coresident, copy_runs, data_residues,
                     export_platform_symbols, fnv1a64, overlapping_storage, pointers_outside, probe_flags,
                     probe_sizes, relayout, shadowing_stubs, short_tails)


class LibraryNames(unittest.TestCase):
    """A stub named as a C library function would replace it for the whole executable (a game
    module that called getenv made every XG_ option read unset): the link stops instead."""

    def test_a_library_name_is_refused_with_its_callers(self):
        undefined = {"battling": {"getenv": ["between.c.o"], "func_80071D08": ["a.o"]}, "field": {"func_80071D08": ["b.o"]},
                     "battle": {"getenv": ["x.o"]}}
        self.assertEqual(shadowing_stubs(["func_80071D08", "getenv"], undefined),
                         ["getenv (called from battle, battling)"])

    def test_game_names_pass(self):
        self.assertEqual(shadowing_stubs(["func_80071D08", "func_802811EC", "battlingMainNotThere"], {}), [])


class GameHostImports(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory(dir=Path.cwd())))
        (self.root / "config").mkdir()
        (self.root / "config/handwritten.yaml").touch()
        self.nm = self.enterContext(patch.multiple(
            pc_link, ROOT=self.root,
            load_images=lambda ver: ({}, {}), scan_data_labels=lambda ver: {},
            sdk_functions=lambda root: set(), disc_files=lambda ver: {},
            module_bss=lambda ver: {}, module_images=lambda ver: EXTENTS, module_retail=lambda ver: {},
            ps1_c_objects=lambda *args: [], array_alignment_promise=lambda objs: 0,
            nm=DEFAULT,
        ))["nm"]

    def game_object(self, source, suffix, module="main"):
        path = self.root / source
        path.parent.mkdir(parents=True, exist_ok=True)
        path.touch()
        cmake_source = "/" + source.removeprefix("port/") if source.startswith("port/") else str(path)
        return f"CMakeFiles/game_{module}.dir{cmake_source}{suffix}"

    def link(self, game, imports=(), host_imports=(), host_defs=(), game_defs=(), providers=(), by_names=False):
        host = "CMakeFiles/platform.dir/src/system/native.c.o"
        host_undefined = {name: [host] for name in host_imports}
        game_undefined = {name: [game] for name in imports}
        symbols = {
            (game,): (set(game_defs), game_undefined, set(), {}, game_undefined),
            (host,): (set(host_defs), host_undefined, set(), {}, host_undefined),
        }
        objects = [game]
        for provider, definitions in providers:
            symbols[(provider,)] = (set(definitions), {}, set(), {}, {})
            objects.append(provider)
        self.nm.side_effect = lambda objs, **kwargs: symbols[tuple(objs)]
        out = self.root / "gen"
        layer = ["--platform", host]
        if by_names:
            layer = ["--platform-names", str(self.root / "platform.names")]
            pc_link.write_platform_names(self.root / "platform.names", [host])
        argv = ["pc_link.py", str(out), *objects, *layer]
        with patch("sys.argv", argv), patch.object(pc_link, "GAME_FLAGS", ["-Iinclude"]), \
             contextlib.redirect_stdout(io.StringIO()):
            return pc_link.link()

    def test_a_file_is_written_only_when_it_changes(self):
        game = self.game_object("src/main/caller.c", ".o")
        case = {"game_defs": ("mainEntry", "mainOther"), "host_defs": ("hostFunction",), "host_imports": ("mainEntry",)}
        out = self.root / "gen"

        def written(**more):
            for path in out.glob("*"):
                os.utime(path, ns=(1, 1))
            self.assertEqual(self.link(game, **{**case, **more}), 0)
            return {path.name for path in out.glob("*") if path.stat().st_mtime_ns != 1}

        imports = ("func_81234560", "hostFunction")
        everything = written(imports=imports)
        self.assertLessEqual({"main.c", "main.exports", "stubs.c", "stubs.txt", "tails.txt", "modules.c", "report.txt"},
                             everything)
        self.assertNotIn("hostFunction", (out / "stubs.txt").read_text())
        self.assertIn("mainEntry", (out / "main.exports").read_text())
        self.assertEqual(written(imports=imports), set())
        self.assertEqual(written(imports=imports, by_names=True), set())  # (the names from their file: the same link)
        self.assertEqual(written(imports=(*imports, "func_81234564"), by_names=True),
                         {"stubs.c", "stubs.txt", "report.txt"})
        self.assertEqual(written(imports=(*imports, "func_81234564"), by_names=True,
                                 host_imports=("mainEntry", "mainOther")), {"main.exports", "report.txt"})

    def test_rejects_game_imports_with_or_without_platform_definition(self):
        cases = [("getenv", "src/main/reader.c", ".o"),
                 ("setenv", "engine/src/main/writer.c", ".o"),
                 ("fopen", "port/src/game/main/files.c", ".obj"),
                 ("unsetenv", "engine/src/main/unset.c", ".o"),
                 ("putenv", "port/src/game/main/environment.c", ".obj"),
                 ("fdopen", "src/main/streams.c", ".o"),
                 ("freopen", "port/src/game/main/streams.c", ".obj"),
                 ("fopen64", "src/main/large_files.c", ".o"),
                 ("freopen64", "engine/src/main/large_streams.c", ".o")]
        for name, source, suffix in cases:
            for host_defs in ((), (name,)):
                with self.subTest(name=name, host_definition=bool(host_defs)):
                    game = self.game_object(source, suffix)
                    with self.assertRaises(SystemExit) as error:
                        self.link(game, imports=(name,), host_defs=host_defs)
                    self.assertIn(f"{source}{suffix}: forbidden host import {name}", str(error.exception))
                    self.assertNotIn(str(self.root), str(error.exception))
                    self.assertFalse((self.root / "gen/stubs.c").exists())
                    self.assertFalse((self.root / "gen/stubs.txt").exists())

    def test_host_imports_and_valid_game_imports_pass(self):
        game = self.game_object("src/main/caller.c", ".o")
        self.assertEqual(self.link(game, imports=("strlen",),
                                   host_imports=("getenv", "setenv", "fopen", "unsetenv", "putenv",
                                                 "fdopen", "freopen", "fopen64", "freopen64")), 0)
        stub_entries = (self.root / "gen/stubs.txt").read_text().splitlines()
        self.assertEqual([line for line in stub_entries if not line.startswith("#")], [])

    def test_generated_stub_report_preserves_modules_and_address_aliases(self):
        game = self.game_object("src/main/caller.c", ".o")
        with_alias, without_alias = "func_81234560", "func_81234564"
        symbols = self.root / "config/us/symbols"
        symbols.mkdir(parents=True)
        (symbols / "field.txt").write_text("syntheticFieldFunction = 0x81234560; // type:func\n")

        self.assertEqual(self.link(game, imports=(with_alias, without_alias)), 0)

        out = self.root / "gen"
        region, engine, rows = stubcheck.read_stubs(out / "stubs.txt")
        self.assertEqual((region, engine), ("us", "original"))
        self.assertCountEqual(
            rows,
            [(with_alias, "main", "field:syntheticFieldFunction"), (without_alias, "main", "-")],
        )
        definitions = re.findall(r"^long (\w+)\(\)\s*\{", (out / "stubs.c").read_text(), re.MULTILINE)
        self.assertCountEqual(definitions, [name for name, _, _ in rows])

    def test_stale_c_sweep_preserves_active_source_data(self):
        game = self.game_object("src/main/caller.c", ".o")
        out = self.root / "gen"
        out.mkdir()
        source_data = b"/* existing source data */\n"
        (out / "main.src.c").write_bytes(source_data)
        (out / "retired.c").touch()
        (out / "retired.src.c").touch()

        self.assertEqual(self.link(game), 0)

        self.assertTrue((out / "main.src.c").is_file())
        self.assertEqual((out / "main.src.c").read_bytes(), source_data)
        self.assertFalse((out / "retired.c").exists())
        self.assertFalse((out / "retired.src.c").exists())
        self.assertTrue((out / "main.c").is_file())

    def test_game_definition_can_supply_the_import(self):
        game = self.game_object("src/main/caller.c", ".o")
        provider = self.game_object("src/field/provider.c", ".o", "field")
        names = ("getenv", "unsetenv", "putenv", "fdopen", "freopen", "fopen64", "freopen64")
        self.assertEqual(self.link(game, imports=names, providers=((provider, names),)), 0)
        exports = (self.root / "gen/field.exports").read_text().splitlines()
        for name in names:
            self.assertIn(name, exports)

    def test_platform_imports_keep_same_basename_objects_in_separate_modules(self):
        main = self.game_object("src/main/shared.c", ".o")
        field = self.game_object("src/field/shared.c", ".o", "field")
        main_fn, field_fn = "mainSharedFunction", "fieldSharedFunction"
        self.assertEqual(self.link(main, game_defs=(main_fn,), host_imports=(main_fn, field_fn),
                                   providers=((field, (field_fn,)),)), 0)
        self.nm.assert_any_call([main])
        self.nm.assert_any_call([field])

        main_exports = (self.root / "gen/main.exports").read_text().splitlines()
        field_exports = (self.root / "gen/field.exports").read_text().splitlines()
        self.assertIn(main_fn, main_exports)
        self.assertNotIn(field_fn, main_exports)
        self.assertIn(field_fn, field_exports)
        self.assertNotIn(main_fn, field_exports)

    def test_ambiguous_compiled_platform_reference_writes_no_exports(self):
        main = self.game_object("src/main/provider.c", ".o")
        field = self.game_object("src/field/provider.c", ".o", "field")
        # Resolve the unique reference first to catch a partial export list.
        unique, duplicate = "alphaPlatformExport", "zetaPlatformExport"
        with self.assertRaisesRegex(
            ValueError, rf"platform references ambiguous game symbol {duplicate}: field, main"
        ):
            self.link(main, game_defs=(unique, duplicate), host_imports=(unique, duplicate),
                      providers=((field, (duplicate,)),))

        self.assertFalse((self.root / "gen/main.exports").exists())
        self.assertFalse((self.root / "gen/field.exports").exists())

    def test_repeated_platform_reference_exports_once(self):
        game = self.game_object("src/main/provider.c", ".o")
        platform = ["synthetic/platform_first.o", "synthetic/platform_second.o"]
        requested = {"requestedFunction": platform}
        symbols = {
            (game,): ({"requestedFunction", "unrelatedFunction"}, {}, set(), {}, {}),
            tuple(platform): (set(), requested, set(), {}, requested),
        }
        self.nm.side_effect = lambda objs, **kwargs: symbols[tuple(objs)]
        out = self.root / "gen"
        argv = ["pc_link.py", str(out), game, "--platform", *platform]
        with patch("sys.argv", argv), patch.object(pc_link, "GAME_FLAGS", ["-Iinclude"]), \
             contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(pc_link.link(), 0)

        self.nm.assert_any_call(platform, platform=True)
        self.assertEqual((out / "main.exports").read_bytes(),
                         b"xg_no_exports\nrequestedFunction\nxgDataCopies_main\n")


class PlatformNames(unittest.TestCase):
    """The platform layer's names, from its objects to the file the link reads."""

    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.names = self.root / "platform.names"
        self.cc = shutil.which("gcc") or shutil.which("cc")
        if not self.cc:
            self.skipTest("no C compiler")

    def compile(self, name, text, *flags):
        source, obj = self.root / f"{name}.c", self.root / f"{name}.o"
        source.write_text(text)
        subprocess.run([self.cc, "-O2", "-c", *flags, str(source), "-o", str(obj)], check=True)
        return str(obj)

    def read(self, objs):
        pc_link.write_platform_names(self.names, objs)
        return pc_link.read_platform_names(self.names)

    def test_defined_and_only_used(self):
        a = self.compile("a", "int shared; extern int gameData; int two(int); int one(void) { return two(gameData); }\n")
        b = self.compile("b", "extern int shared; void gameCall(int); int two(int x) { gameCall(shared); return x; }\n"
                              "static int inside; int *three(void) { return &inside; }\n")
        defined, undefined = self.read([a, b])
        self.assertLessEqual({"shared", "one", "two", "three"}, defined)
        self.assertLessEqual({"gameData", "gameCall"}, undefined)
        self.assertFalse(undefined & {"shared", "two"})  # (used by one object, defined by another)
        self.assertNotIn("inside", defined | undefined)

    def test_weak_imports_are_platform_requests_only(self):
        src = ("extern int pad2(void) __attribute__((weak));\n"
               "extern int optional(void) __attribute__((weak));\n"
               "int readpad(void) {return (pad2 ? pad2() : 0) + (optional ? optional() : 0); }\n")
        obj = self.compile("input", src)
        local = self.compile("other", "int optional(void) { return 1; }\n")
        defined, used = self.read([obj, local])
        self.assertIn("pad2", used)
        self.assertIn("optional", defined)
        self.assertNotIn("optional", used)
        self.assertNotIn("pad2", pc_link.nm([obj])[1])  # a weak game import gets no stub

    def test_weak_imports_and_module_exports(self):
        for compiler, flags, suffix in [(self.cc, [], "o"),
                                        ("clang", ["-target", "arm64-apple-macos11"], "o"),
                                        ("x86_64-w64-mingw32-gcc", [], "obj")]:
            with self.subTest(compiler=compiler):
                if not shutil.which(compiler) or (compiler == "clang" and not shutil.which("llvm-nm")):
                    self.skipTest(f"no cross tools for {compiler}")
                root = self.root / Path(compiler).name

                def compile_at(path, source):
                    path.parent.mkdir(parents=True, exist_ok=True)
                    subprocess.run([compiler, *flags, "-c", "-x", "c", "-", "-o", path], input=source,
                                   text=True, check=True)

                caller = root / f"CMakeFiles/platform.dir/pad.{suffix}"
                provider = root / f"CMakeFiles/game_arena.dir/arena.{suffix}"
                linked = root / "modules/arena.o"
                compile_at(caller, "extern int pad2(void) __attribute__((weak)); int other(void);"
                           "int readpad(void) { return pad2 ? pad2() : other(); }")
                compile_at(provider, "int pad2(void) { return 1; }")
                compile_at(linked, "static int pad2(void) { return 1; } int (*keep)(void) = pad2;")
                self.assertLessEqual({"pad2", "other"}, self.read([str(caller)])[1])
                game = pc_link.nm([str(caller)])[1]
                self.assertIn("other", game)
                self.assertNotIn("pad2", game)
                self.assertEqual(stubcheck.missing_exports(root), ["pad2"])
                shutil.copy(provider, linked)
                self.assertEqual(stubcheck.missing_exports(root), [])

    def test_the_file_changes_with_the_names_alone(self):
        self.read([self.compile("a", "int one(void) { return 1; }\n")])
        os.utime(self.names, ns=(1, 1))
        self.read([self.compile("a", "int one(void) { return 2; }\n")])
        self.assertEqual(self.names.stat().st_mtime_ns, 1)
        self.assertIn("one", self.read([self.compile("a", "int one(void) { return 2; } int two(void) { return 1; }\n")])[0])
        self.assertNotEqual(self.names.stat().st_mtime_ns, 1)

    def test_intermediate_code_alone(self):
        if "Free Software Foundation" not in subprocess.run([self.cc, "--version"], capture_output=True, text=True).stdout:
            self.skipTest("no GCC")
        text = "extern int gameData; void gameCall(void); int one(void) { gameCall(); return gameData; }\n"
        fat = self.read([self.compile("fat", text, "-flto", "-ffat-lto-objects")])
        obj = self.compile("slim", text, "-flto", "-fno-fat-lto-objects")
        try:
            slim = self.read([obj])
        except SystemExit as error:  # (this machine's nm has no plugin for it)
            self.assertIn("XG_FAT_LTO=ON", str(error))
        else:
            self.assertEqual(slim, fat)

    def test_intermediate_code_without_nm_s_plugin_is_refused(self):
        obj = self.compile("a", "int one(void) { return 1; }\n")
        listed = SimpleNamespace(stdout="0000000000000001 C __gnu_lto_slim\n")
        with patch.object(pc_link.subprocess, "run", return_value=listed), \
             self.assertRaisesRegex(SystemExit, r"a\.o: it holds GCC's intermediate code alone.*XG_FAT_LTO=ON"):
            self.read([obj])
        self.assertFalse(self.names.exists())


class PlatformExports(unittest.TestCase):
    def test_compiled_and_generated(self):
        exports = {"main": {"existing"}, "video_player": set()}
        export_platform_symbols(exports, {"kernelMain", "D_player", "hostFn"},
                                {"main": {"kernelMain"}}, {"video_player": {"D_player"}})
        self.assertEqual(exports, {"main": {"existing", "kernelMain"}, "video_player": {"D_player"}})

    def test_same_owner_common_and_generated(self):
        exports = {"main": set()}
        export_platform_symbols(exports, {"data"}, {"main": {"data"}}, {"main": {"data"}})
        self.assertEqual(exports["main"], {"data"})

    def test_generated_alias_and_initializer_target(self):
        exports = {"main": set(), "overlay": set()}
        export_platform_symbols(exports, {"alias", "target"}, {}, {"overlay": {"alias", "target"}})
        self.assertEqual(exports["overlay"], {"alias", "target"})

    def test_ambiguous_generated(self):
        with self.assertRaisesRegex(ValueError, "ambiguous game symbol data"):
            export_platform_symbols({"a": set(), "b": set()}, {"data"}, {},
                                    {"a": {"data"}, "b": {"data"}})

    def test_compiled_generated_collision(self):
        with self.assertRaisesRegex(ValueError, "ambiguous game symbol data"):
            export_platform_symbols({"a": set(), "b": set()}, {"data"},
                                    {"a": {"data"}}, {"b": {"data"}})


class CopyLists(unittest.TestCase):
    def image(self, start, data):
        img = Image("m")
        for i, b in enumerate(data):
            img.mem[start + i] = b
        return img

    def test_runs_merge_and_skip(self):
        img = self.image(0x100, b"abcdef")
        pairs = [(i, 0x100 + i) for i in range(4)] + [(4, None), (5, 0x104), (6, 0x105), (7, 0x200)]
        self.assertEqual(copy_runs(pairs, img), [(0, 0x100, 4), (5, 0x104, 2)])

    def test_runs_cut_at_disc_ranges(self):
        img = self.image(0x100, bytes(16))
        self.assertEqual(copy_runs([(i, 0x100 + i) for i in range(16)], img, [(0x104, 0x108)]),
                         [(0, 0x100, 4), (4, 0x104, 4), (8, 0x108, 8)])

    def test_relayout_sources(self):
        # One element {u32 n; void* p;}: PS1 8 bytes, PC 16 (the pointer moves to offset 8).
        img = self.image(0x100, bytes([1, 2, 3, 4, 0, 0, 0, 0]))
        img.refs[0x104] = ("target", 0)
        src = []
        words = relayout(img, 0x100, 8, 16, {"ps1_elem": 8, "pc_elem": 16}, src)
        self.assertEqual(words, [0x04030201, ("target", 0)])
        self.assertEqual(src[:4], [0x100, 0x101, 0x102, 0x103])
        self.assertEqual(src[4:], [None] * 12)

    def test_fnv1a64(self):
        self.assertEqual(fnv1a64([b""]), 0xCBF29CE484222325)
        self.assertEqual(fnv1a64([b"a"]), 0xAF63DC4C8601EC8C)
        self.assertEqual(fnv1a64([b"ab", b"c"]), fnv1a64([b"abc"]))


# A probe source: a scalar, a struct with a pointer (8 bytes on the PS1, 16 on the PC), an
# incomplete array, and a pointer conversion GCC accepts with -fpermissive and clang only with
# its diagnostics off (clang's default error that made the probes fail, xg-htn.32).
PROBE_SOURCE = """
typedef struct { void* p; int q; } S;
int b;
S c;
extern unsigned short a[];
void f(unsigned int* x);
void g(unsigned short* y) { f(y); }
"""


class Probes(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp())

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def compilers(self):
        found = [cc for cc in ("gcc", "clang") if shutil.which(cc)]
        if not found:
            self.skipTest("no gcc or clang")
        return found

    def obj(self, text: str) -> str:
        src = self.tmp / "game.c"
        src.write_text(text)
        return f"{self.tmp}/CMakeFiles/game_m.dir{src}.o"  # as source_of() reads CMake's object paths

    def test_family_flags(self):
        for cc in self.compilers():
            self.assertIn("-Wno-everything" if cc == "clang" else "-fpermissive", probe_flags(cc))
        with self.assertRaises(ProbeError):
            probe_flags(str(self.tmp / "no-such-compiler"))

    def test_sizes_both_layouts(self):
        obj = self.obj(PROBE_SOURCE)
        for cc in self.compilers():
            sizes = probe_sizes({"b": [obj], "c": [obj], "a": [obj]}, "us", cc)
            self.assertEqual(sizes["b"], {"pc": 4, "ps1": 4}, cc)
            self.assertEqual(sizes["c"], {"pc": 16, "ps1": 8}, cc)
            self.assertEqual(sizes["a"], {"pc_elem": 2, "ps1_elem": 2}, cc)

    def test_source_that_does_not_compile_stops(self):
        obj = self.obj("int b = ;\n")
        for cc in self.compilers():
            with self.assertRaisesRegex(ProbeError, "does not compile"):
                probe_sizes({"b": [obj]}, "us", cc)

    def test_name_without_any_size_stops(self):
        obj = self.obj("struct Unknown; extern struct Unknown u;\n")
        for cc in self.compilers():
            with self.assertRaisesRegex(ProbeError, "without sizes"):
                probe_sizes({"u": [obj]}, "us", cc)


    def test_alias_declarations(self):
        obj = self.obj('#include "common.h"\n'
                       "extern unsigned char plain[0x30];\n"
                       "extern unsigned char marked[0x30] PORT_ALIAS;\n"
                       "extern unsigned char marked[0x30];\n"  # inherits the first one's attribute
                       "extern unsigned char unsized[];\n"
                       "extern unsigned char two[0x30], other[0x30] PORT_ALIAS;\n")
        names = ["plain", "marked", "unsized", "two"]
        for cc in self.compilers():
            out = alias_declarations({n: [obj] for n in names}, "us", cc)
            self.assertEqual([o.split(":")[0] for o in out], ["plain", "two"], cc)
            self.assertIn("declare it on its own", out[1])
            self.assertIn("game.c:2:", out[0])

    def test_data_residues(self):
        src = self.tmp / "bss.c"
        src.write_text("struct { char pad[4]; unsigned char a[0x30]; } __attribute__((aligned(16))) block;\n"
                       '__asm__(".globl inner\\n.set inner, block + 4");\n')
        cc = self.compilers()[0]
        o = self.tmp / "bss.o"
        subprocess.run([cc, "-c", "-fno-pie", str(src), "-o", str(o)], check=True)
        nm_out = subprocess.run(["nm", str(o)], capture_output=True, text=True).stdout
        where = {p[2]: (str(o), p[1], int(p[0], 16)) for p in (l.split() for l in nm_out.splitlines()) if len(p) == 3}
        self.assertEqual(data_residues(where), {"block": 0, "inner": 4})


EXTENTS = {"main": (0x80010000, 0x80060000), "battle": (0x80070000, 0x800C0000),
           "field": (0x80070000, 0x800B0000), "battle_loader": (0x801E4000, 0x801E9000),
           "battle_result": (0x801DE000, 0x801E4500), "menu": (0x801C5000, 0x801EA000)}


class PointerBounds(unittest.TestCase):
    def test_inside_and_past_the_end(self):
        out = {"battling": [
            '__attribute__((aligned(16), section(".data"))) unsigned char names[876]; /* pointed at only */',
            "    (void*)((char*)names + 868),",
            "    (void*)((char*)names + 1060),",
        ], "main": ["extern unsigned char names[];", "    (void*)((char*)other + 4000),"]}
        self.assertEqual(pointers_outside(out), ["battling: names + 1060 (the object is 876 bytes)"])


class OneObjectPerAddress(unittest.TestCase):
    def test_coresident(self):
        self.assertTrue(coresident("main", "battle", EXTENTS))
        self.assertTrue(coresident("battle_loader", "battle", EXTENTS))
        self.assertFalse(coresident("battle", "field", EXTENTS))  # the same base
        self.assertFalse(coresident("battle_loader", "battle_result", EXTENTS))  # overlapping images
        self.assertFalse(coresident("battle_loader", "field", EXTENTS))  # field sits where battle does
        self.assertFalse(coresident("menu", "battle_loader", EXTENTS))

    def test_overlaps(self):
        objs = [("main", "flag", 0x800A0000, 1, ""), ("battle", "flag", 0x800A0000, 1, ""),
                ("field", "other", 0x800A0000, 4, ""),  # never loaded with battle: fine
                ("battle", "table", 0x80080000, 0x10, ""), ("battle", "inner", 0x80080008, 4, ""),
                ("battle", "kept", 0x80090000, 8, ""), ("battle", "apart", 0x80090004, 8, "a reason")]
        out = overlapping_storage(objs, EXTENTS)
        self.assertEqual(out, ["battle table 0x80080000+0x10 and battle inner 0x80080008+0x4",
                               "battle flag 0x800A0000+0x1 and main flag 0x800A0000+0x1",
                               "field other 0x800A0000+0x4 and main flag 0x800A0000+0x1"])
        used = set()
        allowed = {frozenset({("battle", "table"), ("battle", "inner")}): "why"}
        self.assertEqual(len(overlapping_storage(objs, EXTENTS, allowed, used)), 2)
        self.assertEqual(used, set(allowed))

    def test_separate_pairs_have_reasons(self):
        for pair, why in SEPARATE.items():
            self.assertEqual(len(pair), 2)
            self.assertTrue(why)


class Tails(unittest.TestCase):
    def test_tails(self):
        img = Image("battle", mem={a: 1 for a in range(0x80080000, 0x80080040)})
        shorter = [("battle", "perAp", 0x80080003, 0x18, 0x19),  # its 25th byte: data the PC dropped
                   ("battle", "cut", 0x80080020, 0x4, 0x20),  # up to the next object the PC has
                   ("battle", "flag", 0x80090000, 0x1, 0x8),  # past the image: BSS
                   ("battle", "whole", 0x80080010, 0x4, 0x8)]  # the next object starts at its end
        placed = [("battle", "next", 0x80080030, 4, ""), ("field", "other", 0x80080024, 4, ""),
                  ("main", "last", 0x80080014, 0, ""), ("battle", "start", 0x80080014, 4, "")]
        self.assertEqual(short_tails(shorter, placed, {"battle": img}, EXTENTS), [
            "battle cut 0x80080020 declared 0x4 extent 0x10 data",  # field is never loaded with battle
            "battle flag 0x80090000 declared 0x1 extent 0x8 bss",
            "battle perAp 0x80080003 declared 0x18 extent 0x19 data"])

    def test_zero_size_start_keeps_full_extent(self):
        img = Image("battle", mem={a: 1 for a in range(0x80080000, 0x80080020)})
        shorter = [("battle", "table", 0x80080000, 0x4, 0x20)]
        placed = [("battle", "empty", 0x80080010, 0, "")]
        self.assertEqual(short_tails(shorter, placed, {"battle": img}, EXTENTS), [
            "battle table 0x80080000 declared 0x4 extent 0x20 data"])

    def test_module_missing_from_extents_keeps_full_extent(self):
        shorter = [("battle", "table", 0x80080000, 0x4, 0x20)]
        placed = [("unknown", "start", 0x80080010, 4, "")]
        self.assertEqual(short_tails(shorter, placed, {}, EXTENTS), [
            "battle table 0x80080000 declared 0x4 extent 0x20 bss"])

    def test_eligible_start_cuts_tail_despite_tie(self):
        img = Image("battle", mem={a: 1 for a in range(0x80080000, 0x80080020)})
        shorter = [("battle", "table", 0x80080000, 0x4, 0x20)]
        placed = [("main", "start", 0x80080014, 4, ""),
                  ("field", "tied", 0x80080014, 4, ""),
                  ("field", "earlier", 0x80080008, 4, "")]
        self.assertEqual(short_tails(shorter, placed, {"battle": img}, EXTENTS), [
            "battle table 0x80080000 declared 0x4 extent 0x14 data"])

    def test_declared_size_equal_to_extent_omits_tail(self):
        shorter = [("battle", "whole", 0x80080000, 0x4, 0x4)]
        self.assertEqual(short_tails(shorter, [], {}, EXTENTS), [])

    def test_cut_at_declared_end_omits_tail(self):
        shorter = [("battle", "table", 0x80080000, 0x4, 0x20)]
        placed = [("battle", "start", 0x80080004, 4, "")]
        self.assertEqual(short_tails(shorter, placed, {}, EXTENTS), [])


class RetailBounds(unittest.TestCase):
    def test_from_the_configs(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        config = root / "config/us"
        config.mkdir(parents=True)
        (config / "disc.yaml").write_text("  - {name: main, vram: 0x80010000}\n  - {name: shop, vram: 0x801C5000}\n"
                                          "  - {name: effect, vram: 0x801FC000}\n")
        segment = "    start: {}\n    vram: {}\n{}    subsegments:\n      - [{}, c, a]\n{}  - [{}]\n"
        (config / "main.yaml").write_text(segment.format("0x800", "0x80010000", "    bss_size: 0x40\n", "0x800",
                                                         "      - [0x900, .sdata, a]\n      - [0x980, data, b]\n", "0xA00"))
        (config / "shop.yaml").write_text(segment.format("0x0", "0x801C5000", "", "0x0", "      - [0x20, data, data]\n", "0x90"))
        (config / "effect.yaml").write_text(segment.format("0x0", "0x801FC000", "", "0x0", "", "0x90"))
        with patch.object(pc_link, "ROOT", root):
            bounds = pc_link.module_retail("us")
        self.assertEqual({"main": (0x80010000, 0x80010100, 0x80010240), "shop": (0x801C5000, 0x801C5020, 0x801C5090),
                          "effect": (0x801FC000, 0, 0x801FC090)}, bounds)
        table = "\n".join(pc_link.module_bounds(["shop", "field"], False, "portmodules.h", bounds))
        self.assertIn(".retailStart = 0x801C5000u, .retailData = 0x801C5020u, .retailEnd = 0x801C5090u}", table)
        self.assertIn(".retailStart = 0x00000000u", table)


if __name__ == "__main__":
    unittest.main()
