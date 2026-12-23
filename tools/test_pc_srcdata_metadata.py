#!/usr/bin/env python3
"""tools/pc_srcdata.py's plan (--write-plan / --plan): the producer reading the module's file, the
file's schema, both regions, its round trip, its refusals, that both routes link and generate the
same outputs, and that a link given the plan never reaches bin/ or disc/ (a guard that refuses them,
checked first on pc_srcdata's own reader). Invented C, invented images, under TMPDIR: no disc."""
import builtins
import contextlib
import hashlib
import io
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pc_link  # noqa: E402
import pc_srcdata  # noqa: E402

BOOT = {"us": "SYNTH_US.00", "jp": "SYNTH_JP.00"}
AT = {"us": 0x9000, "jp": 0x9100}  # where each region's invented image holds the objects' data
DISC_OWN = 0x1000  # inside main's disc-specific tables (file offsets 0x804..0x8884)
A_C = """
const char synth_text[] = "Invented test words: alpha beta gamma delta";
struct S { int a; const char *p; char t[24]; } synth_rec = { 0x13572468, synth_text, "omega sigma kappa lambda" };
int synth_plain[4] = { 1, 0, 0, 0 };
"""
B_C = 'const char synth_more[] = "Another invented line, nothing retail";\n'
NEW_RUN = 'const char synth_new[] = "A run added after the plan was made";\n'
OWN_C = 'const char synth_own[] = "Only in the disc-specific tables!";\n'
PIC_POINTERS = (
    (".data.rel.ptr", "int *ptr = &synth_gen;"),
    (".data.rel.local.local_ptr", 'const char *local_ptr = "local";'),
    (".data.rel.ro.fixed", "int *const fixed = &synth_gen;"),
    (".data.rel.ro.local.fixed_local", 'const char *const fixed_local = "local";'),
)
AARCH64_RELOCS = """
synth.o:     file format elf64-littleaarch64

RELOCATION RECORDS FOR [.data]:
OFFSET           TYPE              VALUE
0000000000000010 {kind}   synth_target

"""


def reloc_digest(offsets: list[int]) -> str:
    return hashlib.sha256(b"".join(o.to_bytes(8, "little") for o in offsets)).hexdigest()


def sections(obj: Path, names) -> bytes:
    out = b""
    for n in names:
        with tempfile.NamedTemporaryFile(dir=obj.parent) as t:
            subprocess.run(["objcopy", "-O", "binary", f"--only-section={n}", str(obj), t.name], check=True)
            out += Path(t.name).read_bytes()
    return out


@contextlib.contextmanager
def disc_closed(root: Path):
    """Every open, stat, listing or command naming root/bin or root/disc fails and is recorded."""
    tried = []
    closed = [os.path.abspath(root / "bin"), os.path.abspath(root / "disc")]

    def check(path):
        if isinstance(path, (str, bytes, os.PathLike)):
            p = os.path.abspath(os.fsdecode(os.fspath(path)))
            if any(p == c or p.startswith(c + os.sep) for c in closed):
                tried.append(p)
                raise PermissionError(f"refused: {p}")

    def guarded(real):
        def f(path=".", *a, **k):
            check(path)
            return real(path, *a, **k)
        return f

    def guarded_cmd(real):
        def f(cmd, *a, **k):
            for c in [cmd] if isinstance(cmd, (str, bytes, os.PathLike)) else cmd:
                check(c)
            return real(cmd, *a, **k)
        return f
    names = ["builtins.open", "io.open", "os.open", "os.stat", "os.lstat", "os.listdir", "os.scandir"]
    reals = [builtins.open, io.open, os.open, os.stat, os.lstat, os.listdir, os.scandir]
    with contextlib.ExitStack() as stack:
        for n, r in zip(names, reals):
            stack.enter_context(mock.patch(n, guarded(r)))
        stack.enter_context(mock.patch("subprocess.run", guarded_cmd(subprocess.run)))
        stack.enter_context(mock.patch("subprocess.Popen", guarded_cmd(subprocess.Popen)))
        yield tried


class Plan(unittest.TestCase):
    ver = "us"

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        (self.root / "src").mkdir()
        # c: data no image holds (a section the plan lists, not stripped).
        self.objs = [self.cc("a", A_C), self.cc("b", B_C), self.cc("c", "int synth_local[4] = {9, 8, 7, 6};\n")]
        self.gen = self.cc("gen", "int synth_gen = 1;\n")
        image = bytearray(0xA000)
        data = b"".join(sections(o, [".data", ".rodata"]) for o in self.objs[:2])
        image[AT[self.ver]:AT[self.ver] + len(data)] = data
        own = OWN_C.split('"')[1].encode()
        image[DISC_OWN:DISC_OWN + len(own)] = own
        new = NEW_RUN.split('"')[1].encode()  # retail too: a run the plan does not know of
        image[AT[self.ver] + 0x800:AT[self.ver] + 0x800 + len(new)] = new
        for ver in ("us", "jp"):
            (self.root / "config" / ver).mkdir(parents=True)
            (self.root / "disc" / ver).mkdir(parents=True)
            img = bytes(image) if ver == self.ver else bytes(image[:-16]) + b"other region img"
            (self.root / "disc" / ver / "main.exe").write_bytes(img)
            (self.root / "config" / ver / "disc.yaml").write_text(
                f"files:\n  - {{name: main, iso: {BOOT[ver]}, vram: 0x80010000, "
                f"sha1: {hashlib.sha1(img).hexdigest()}}}\n")
        (self.root / "bin").mkdir()
        self.patches = [mock.patch.object(pc_link, "ROOT", self.root),
                        mock.patch.dict(os.environ, {k: v for k, v in os.environ.items() if k != "XG_SRCDATA"},
                                        clear=True)]
        for p in self.patches:
            p.start()
        self.plan = self.root / "work" / "plan.json"
        self.plan.parent.mkdir()

    def tearDown(self):
        for p in reversed(self.patches):
            p.stop()
        self.tmp.cleanup()

    def cc(self, name: str, text: str, flags=("-fno-PIE", "-fno-data-sections")) -> Path:
        c = self.root / "src" / f"{name}.c"
        c.write_text(text)
        o = self.root / "src" / f"{name}.c.o"
        subprocess.run(["gcc", "-c", "-O0", *flags, "-fno-common", "-o", str(o), str(c)], check=True)
        return o

    def run_main(self, route: str, *extra, ver=None, objs=None) -> dict[str, bytes]:
        out = self.root / "out" / route
        out.mkdir(parents=True, exist_ok=True)
        names = ["main.o.partial", "main.src.c", "main.srcsyms"]
        with contextlib.redirect_stdout(io.StringIO()):
            rc = pc_srcdata.main(["--ver", ver or self.ver, *extra, "main", *(str(out / n) for n in names),
                                  str(self.gen), *map(str, objs or self.objs)])
        self.assertEqual(rc, 0)
        return {n: (out / n).read_bytes() for n in names}

    def write_plan(self) -> dict:
        self.run_main("writer", "--write-plan", str(self.plan))
        return json.loads(self.plan.read_text())

    def refuses(self, text: str, *, ver=None, objs=None, want="plan"):
        self.plan.write_text(text)
        with disc_closed(self.root) as tried, self.assertRaises(SystemExit) as e:
            self.run_main("refused", "--plan", str(self.plan), ver=ver, objs=objs)
        self.assertIn(want, str(e.exception))
        self.assertEqual(tried, [])

    def mutated(self, fn) -> None:
        doc = json.loads(self.plan.read_text())
        fn(doc)
        self.refuses(json.dumps(doc))

    # The routes.
    def test_routes_give_the_same_outputs(self):
        default = self.run_main("default")
        doc = self.write_plan()
        first = self.plan.read_bytes()
        self.assertEqual(self.run_main("writer", "--write-plan", str(self.plan)), default)
        self.assertEqual(self.plan.read_bytes(), first)  # deterministic
        self.assertEqual(json.dumps(doc, indent=1, sort_keys=True) + "\n", first.decode())  # round trip
        with disc_closed(self.root) as tried:
            got = self.run_main("metadata", "--plan", str(self.plan))
        self.assertEqual(tried, [])
        self.assertEqual(got, default)
        self.assertIn(b"xgSrcCount_main = ", got["main.src.c"])
        self.assertNotIn(b"xgSrcCount_main = 0;", got["main.src.c"])
        self.assertEqual(doc["region"], self.ver)
        self.assertEqual(doc["boot"], BOOT[self.ver])
        self.assertEqual([o["name"] for o in doc["objects"]], ["src/a.c.o", "src/b.c.o", "src/c.c.o"])
        self.assertEqual(doc["gen_object"], "src/gen.c.o")
        self.assertNotIn(str(self.root), first.decode())

    def test_same_basename_inputs(self):
        """Two distinct objects sharing one file name keep their full src/ paths in the plan."""
        pair = [self.root / "src" / "alpha" / "shared.c.o", self.root / "src" / "beta" / "shared.c.o"]
        for src, dst in zip(self.objs[:2], pair):
            dst.parent.mkdir()
            shutil.copyfile(src, dst)
        self.assertNotEqual(pair[0].read_bytes(), pair[1].read_bytes())
        writer = self.run_main("same-basename-writer", "--write-plan", str(self.plan), objs=pair)
        doc = json.loads(self.plan.read_text())
        self.assertEqual([o["name"] for o in doc["objects"]], ["src/alpha/shared.c.o", "src/beta/shared.c.o"])
        self.assertNotEqual(doc["objects"][0]["sections"], doc["objects"][1]["sections"])
        out = self.root / "out" / "same-basename-plan"
        self.assertFalse(out.exists())
        with disc_closed(self.root) as tried:
            got = self.run_main(out.name, "--plan", str(self.plan), objs=pair)
        self.assertEqual(tried, [])
        self.assertEqual(sorted(got), ["main.o.partial", "main.src.c", "main.srcsyms"])
        for name in got:
            self.assertEqual(got[name], writer[name], name)

    def test_relocations_are_kept(self):
        self.write_plan()
        with disc_closed(self.root):
            self.run_main("metadata", "--plan", str(self.plan))
        relocs = subprocess.run(["objdump", "-r", "-j", "xgdata_main", str(self.root / "out/metadata/main.o.partial")],
                                capture_output=True, text=True, check=True).stdout
        self.assertIn("synth_text", relocs)

    def test_split_data_sections(self):
        cases = (*PIC_POINTERS, (".data.release", "int release = 7;"), (".data.plain", "int plain = 7;"))
        for section, decl in cases:
            with self.subTest(section=section):
                obj = self.cc("split", f"extern int synth_gen;\n{decl}\n", ("-fPIC", "-fdata-sections"))
                self.assertIn(section, {n for n, _, _ in pc_srcdata.data_sections("objdump", str(obj))})
                # The writer saves the plan before the partial link refuses the section.
                for opt in ("--write-plan", "--plan"):
                    with self.subTest(opt=opt):
                        with self.assertRaises(SystemExit) as e:
                            self.run_main("split", opt, str(self.plan), objs=[obj])
                        self.assertIn(f"has sections per symbol ({section}...)", str(e.exception))

    def test_unsplit_pic_data_sections(self):
        text = "extern int synth_gen;\n" + "".join(decl + "\n" for _, decl in PIC_POINTERS)
        obj = self.cc("pic", text, ("-fPIC", "-fno-data-sections"))
        for route, opt in (("writer", "--write-plan"), ("metadata", "--plan")):
            with self.subTest(opt=opt):
                self.run_main(route, opt, str(self.plan), objs=[obj])
                partial = self.root / "out" / route / "main.o.partial"
                names = {n for n, _, _ in pc_srcdata.data_sections("objdump", str(partial)) if n.startswith(".data.")}
                self.assertEqual(names, {".data.rel", ".data.rel.local", ".data.rel.ro", ".data.rel.ro.local"})

    @mock.patch.object(pc_srcdata.subprocess, "run")
    def test_aarch64_absolute_relocations(self, run):
        for kind, offsets in (("R_AARCH64_ABS64", [16, 17, 18, 19, 20, 21, 22, 23]),
                              ("R_AARCH64_ABS32", [16, 17, 18, 19])):
            run.return_value.stdout = AARCH64_RELOCS.format(kind=kind)
            with self.subTest(kind=kind, check="offsets"):
                self.assertEqual(pc_srcdata.relocated("objdump", "synth.o", ".data"), set(offsets))
            with self.subTest(kind=kind, check="relocs"):
                rec = pc_srcdata.section_record("objdump", "synth.o", ".data", bytes(32))
                self.assertEqual(rec["relocs"], reloc_digest(offsets))

    def test_guard_refuses_the_disc_reader(self):
        with disc_closed(self.root) as tried, self.assertRaises((SystemExit, PermissionError)):
            self.run_main("control")
        self.assertTrue(tried)

    def test_off(self):
        self.write_plan()
        with mock.patch.dict(os.environ, {"XG_SRCDATA": "off"}):
            self.assertIn(b"xgSrcCount_main = 0;", self.run_main("off")["main.src.c"])
            for opt in ("--plan", "--write-plan"):
                with self.assertRaises(SystemExit):
                    self.run_main("off", opt, str(self.plan))

    def test_disc_specific_bytes_are_not_a_source(self):
        objs = [*self.objs, self.cc("own", OWN_C)]
        with self.assertRaises(SystemExit) as e:
            self.run_main("own", objs=objs)
        self.assertIn("does not hold", str(e.exception))

    # The refusals.
    def test_missing_unreadable_and_not_json(self):
        self.refuses("{")
        self.refuses("[]")
        for path in (self.root / "work" / "absent.json", self.root / "work"):
            with disc_closed(self.root) as tried, self.assertRaises(SystemExit) as e:
                self.run_main("refused", "--plan", str(path))
            self.assertIn("plan", str(e.exception))
            self.assertEqual(tried, [])

    def test_header_refusals(self):
        self.write_plan()
        text = self.plan.read_text()
        self.refuses(text.replace('"min": 16', '"min": 16, "min": 16'))
        self.refuses(text, ver="jp" if self.ver == "us" else "us")
        for fn in (lambda d: d.update(format="other"), lambda d: d.update(version="1"),
                   lambda d: d.update(version=True), lambda d: d.update(version=2),
                   lambda d: d.update(region="eu"), lambda d: d.update(boot="OTHER.00"),
                   lambda d: d.update(module="ovl"), lambda d: d["image"].update(sha1="0" * 40),
                   lambda d: d["image"].update(size=True), lambda d: d["image"].update(size=-1),
                   lambda d: d["image"].update(size=2 ** 32), lambda d: d["image"].update(extra=1),
                   lambda d: d.update(min=8), lambda d: d.update(min=True), lambda d: d.update(gen_object="x.o"),
                   lambda d: d.update(hash=d["hash"].upper()), lambda d: d.update(hash=f"{int(d['hash'], 16) ^ 1:016x}"),
                   lambda d: d.update(unknown=1), lambda d: d.pop("hash"), lambda d: d.pop("objects")):
            self.mutated(fn)

    def test_saved_plan_with_missing_input_object(self):
        self.write_plan()
        saved = self.plan.read_bytes()
        objects = {path: path.read_bytes() for path in [self.gen, *self.objs]}
        out = self.root / "out" / "missing-input"
        self.assertFalse(out.exists())

        with disc_closed(self.root) as tried, mock.patch.object(
                pc_srcdata, "plan_strip", wraps=pc_srcdata.plan_strip) as strip:
            with self.assertRaises(SystemExit) as e:
                self.run_main(out.name, "--plan", str(self.plan), objs=self.objs[:2])

        self.assertEqual(str(e.exception),
                         f"pc_srcdata: plan {self.plan}: objects 3 are not this link's 2, in its order")
        strip.assert_not_called()
        self.assertEqual(tried, [])
        self.assertEqual(self.plan.read_bytes(), saved)
        for path, original in objects.items():
            self.assertEqual(path.read_bytes(), original, str(path))
        for name in ("main.o.partial", "main.src.c", "main.srcsyms"):
            self.assertFalse((out / name).exists(), name)

    def test_saved_plan_with_reordered_input_objects(self):
        self.write_plan()
        saved = self.plan.read_bytes()
        objects = {path: path.read_bytes() for path in [self.gen, *self.objs]}
        with disc_closed(self.root) as tried:
            self.run_main("original", "--plan", str(self.plan))
        self.assertEqual(tried, [])

        out = self.root / "out" / "reordered-inputs"
        self.assertFalse(out.exists())
        reordered = [self.objs[1], self.objs[0], *self.objs[2:]]
        with disc_closed(self.root) as tried, mock.patch.object(
                pc_srcdata, "plan_strip", wraps=pc_srcdata.plan_strip) as strip:
            with self.assertRaises(SystemExit) as e:
                self.run_main(out.name, "--plan", str(self.plan), objs=reordered)

        self.assertEqual(str(e.exception),
                         f"pc_srcdata: plan {self.plan}: objects 3 are not this link's 3, in its order")
        strip.assert_not_called()
        self.assertEqual(tried, [])
        self.assertEqual(self.plan.read_bytes(), saved)
        for path, original in objects.items():
            self.assertEqual(path.read_bytes(), original, str(path))
        self.assertEqual(list(out.iterdir()), [])

    def test_object_and_section_refusals(self):
        doc = self.write_plan()
        secs = doc["objects"][0]["sections"]
        k = next(i for i, s in enumerate(secs) if s["copies"])
        plain = next(i for i, s in enumerate(doc["objects"][2]["sections"]) if s["symbol"] is None)
        for fn in (lambda d: d["objects"][2]["sections"][plain].update(copies=[[0, 0, 1]]),
                   lambda d: d["objects"][2]["sections"][plain].update(symbol=0),lambda d: d["objects"].append(d["objects"][0]), lambda d: d["objects"].pop(),
                   lambda d: d["objects"].reverse(), lambda d: d["objects"][1].update(name=d["objects"][0]["name"]),
                   lambda d: d["objects"][0]["sections"].append(d["objects"][0]["sections"][0]),
                   lambda d: d["objects"][0]["sections"].pop(), lambda d: d["objects"][0].update(extra=1),
                   lambda d: d["objects"][0]["sections"][k].update(size=d["objects"][0]["sections"][k]["size"] + 1),
                   lambda d: d["objects"][0]["sections"][k].update(sha256="0" * 64),
                   lambda d: d["objects"][0]["sections"][k].update(relocs="0" * 64),
                   lambda d: d["objects"][0]["sections"][k].update(symbol=5),
                   lambda d: d["objects"][0]["sections"][k].update(symbol=True),
                   lambda d: d["objects"][0]["sections"][k].pop("symbol"),
                   lambda d: d["objects"][0]["sections"][k].update(copies=[])):
            self.mutated(fn)

    def test_copy_refusals(self):
        doc = self.write_plan()
        secs = doc["objects"][0]["sections"]
        k = next(i for i, s in enumerate(secs) if s["copies"])
        size = secs[k]["size"]

        def set_copy(c):
            return lambda d: d["objects"][0]["sections"][k]["copies"].__setitem__(0, c)
        first = secs[k]["copies"][0]
        for fn in (set_copy([-1, first[1], first[2]]), set_copy([first[0], first[1], 0]),
                   set_copy([first[0], first[1], True]), set_copy(first[:2]), set_copy([size, first[1], 1]),
                   set_copy([first[0], 0xA000, first[2]]), set_copy([first[0], DISC_OWN, first[2]]),
                   set_copy([0, first[1], size]),  # over the section's relocated or zero bytes
                   lambda d: d["objects"][0]["sections"][k]["copies"].append(first)):
            self.mutated(fn)

    def test_stale_plan_with_a_new_run(self):
        self.write_plan()
        (self.root / "src" / "b.c").write_text(B_C + NEW_RUN)
        self.cc("b", B_C + NEW_RUN)
        self.refuses(self.plan.read_text(), want="stale")

    @mock.patch.object(pc_srcdata.subprocess, "run")
    def test_stale_plan_with_four_byte_aarch64_abs64(self, run):
        run.return_value.stdout = AARCH64_RELOCS.format(kind="R_AARCH64_ABS64")
        obj = self.root / "src" / "synth.o"
        blob = bytes(32)
        obj.write_bytes(blob)
        args = SimpleNamespace(ver=self.ver, module="main", objects=[str(obj)])
        section = pc_srcdata.section_record("objdump", str(obj), ".data", blob)
        section.update(symbol=None, copies=[])
        doc = {"objects": [{"name": "src/synth.o", "sections": [section]}], "hash": f"{pc_link.fnv1a64([]):016x}"}
        with mock.patch.object(pc_srcdata, "data_sections", return_value=[(".data", len(blob), 0)]):
            pc_srcdata.plan_strip(args, "objdump", doc)
            section["relocs"] = reloc_digest([16, 17, 18, 19])
            with self.assertRaises(pc_srcdata.PlanError) as e:
                pc_srcdata.plan_strip(args, "objdump", doc)
        self.assertEqual(str(e.exception), "src/synth.o .data: bytes or relocations not the plan's (stale plan)")

    def test_stale_plan_with_changed_unstripped_section(self):
        original = self.write_plan()
        saved = self.plan.read_bytes()
        with disc_closed(self.root) as tried:
            self.run_main("original", "--plan", str(self.plan))
        self.assertEqual(tried, [])

        self.cc("c", "int synth_local[4] = {9, 8, 7, 5};\n")
        out = self.root / "out" / "stale-unstripped"
        self.assertFalse(out.exists())
        with disc_closed(self.root) as tried, mock.patch("subprocess.run", wraps=subprocess.run) as run:
            with self.assertRaises(SystemExit) as e:
                self.run_main(out.name, "--plan", str(self.plan))
        self.assertIn("src/c.c.o .data: bytes or relocations not the plan's (stale plan)", str(e.exception))
        self.assertEqual(tried, [])
        self.assertTrue({"objcopy", "ld"}.isdisjoint(Path(call.args[0][0]).name for call in run.call_args_list))
        for name in ("main.o.partial", "main.src.c", "main.srcsyms"):
            self.assertFalse((out / name).exists())
        self.assertEqual(self.plan.read_bytes(), saved)

        # A fresh plan differs only in the digest of the unstripped section.
        refreshed_path = self.root / "work" / "refreshed.json"
        self.run_main("refreshed", "--write-plan", str(refreshed_path))
        refreshed = json.loads(refreshed_path.read_text())
        obj = next(o for o in original["objects"] if o["name"] == "src/c.c.o")
        old_data = next(s for s in obj["sections"] if s["name"] == ".data")
        obj = next(o for o in refreshed["objects"] if o["name"] == "src/c.c.o")
        new_data = next(s for s in obj["sections"] if s["name"] == ".data")
        self.assertIsNone(old_data["symbol"])
        self.assertEqual(old_data["copies"], [])
        self.assertNotEqual(new_data["sha256"], old_data["sha256"])
        new_data["sha256"] = old_data["sha256"]
        self.assertEqual(refreshed, original)

    def test_section_edge_nul_run_is_stripped(self):
        """A 15-byte retail string + trailing NUL at the end of a section must be stripped,
        since a non-zero neighbour in the linked image turns it into a >=16-byte payloadcheck hit."""
        edge = b"EDGE_STR=%d %x\n\x00"
        image = b"HEADER!" + edge + b"\x10" + b"TRAILER!"
        wanted = pc_srcdata.payloadcheck.windows({"edge": image}, pc_srcdata.MIN)
        blob = b"prefix\x00" + edge
        self.assertEqual(pc_srcdata.find_runs(blob, wanted), [(7, 22)])
        # Interior 15-byte string + NUL surrounded by non-matching bytes inside the same section is unaffected.
        self.assertEqual(pc_srcdata.find_runs(blob + b"\x99", wanted), [])


class PlanJP(Plan):
    ver = "jp"


if __name__ == "__main__":
    if not shutil.which("gcc") or not shutil.which("objcopy"):
        raise SystemExit("test_pc_srcdata_metadata: needs gcc and binutils")
    unittest.main()
