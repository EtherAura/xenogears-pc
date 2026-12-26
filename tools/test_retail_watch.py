#!/usr/bin/env python3
"""tools/retail_watch.py on a small schema, logs and images written here: the PS1 layout, a name's address and an
address's name, the changes and values of two logs, two images with a block of the heap, and a list resolved."""

import contextlib
import io
import json
import re
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace

import retail_watch as rw


def field(name, tid, off, retail=None, bits=None, bit=None):
    return {"name": name, "type": tid, "off": off, "retail": retail, "bits": bits, "bit": bit}


def struct(size, *fields, kind="struct"):
    return {"k": kind, "size": size, "fields": list(fields)}


TYPES = {
    "u8": {"k": "int", "size": 1}, "s16": {"k": "int", "size": 2}, "s32": {"k": "int", "size": 4},
    "ptr": {"k": "ptr", "size": 8, "to": "node"},
    "longer": {"k": "arr", "of": "s16", "n": 5, "size": 10},
    "either": struct(4, field("whole", "s32", 0), field("half", "s16", 0), kind="union"),
    "node": struct(40, field("m0_next", "ptr", 0, 0), field("m4_value", "s32", 8, 4), field("pcOnly", "s32", 12),
                   field("m8_list", "longer", 16, 8), field("mC_low", "s32", 28, 0xC, 4, 224),
                   field("m4", "s32", 28, None, 28, 228), field("m10_either", "either", 32, 0x10)),
    "nodes": {"k": "arr", "of": "node", "n": 2, "size": 80},
    "plain": struct(8, field("a", "u8", 0), field("b", "s32", 4)),
    "track": struct(16, field("m0_data", "ptr", 0, 0), field("m4_count", "s32", 8, 4)),
    "tracks": {"k": "arr", "of": "track", "n": 1, "size": 16},
    "sounds": struct(24, field("m0_next", "ptr", 0, 0), field("m4_tracks", "tracks", 8, 4)),
    "psounds": {"k": "ptr", "size": 8, "to": "sounds"},
    "outer_item_arm": struct(4, field("mA_flags", "s16", 0, 0xA), field("mC_status", "s16", 2, 0xC)),
    "outer_item_u": struct(4, field("item", "outer_item_arm", 0), kind="union"),
    "outer_item": struct(16, field("m0_id", "s16", 0, 0), field("mA", "outer_item_u", 10, 0xA),
                         field("mE_kind", "s16", 14, 0xE)),
    "outer_seq_arm": struct(2, field("m14_a", "u8", 0, 0x14), field("m15_b", "u8", 1, 0x15)),
    "outer_seq_u": struct(2, field("s", "outer_seq_arm", 0), kind="union"),
    "outer_seq": struct(24, field("m0_id", "s32", 0, 0), field("u14", "outer_seq_u", 20),
                        field("m16_tail", "s16", 22, 0x16)),
}


def variable(module, name, tid, retail):
    return {"module": module, "name": name, "tid": tid, "retail": retail}


SCHEMA = {"version": "us", "types": TYPES, "variables": [
    variable("main", "nodes", "nodes", 0x80010000), variable("main", "plain", "plain", 0x80010100),
    variable("main", "item", "outer_item", 0x80010300), variable("main", "seq", "outer_seq", 0x80010400),
    variable("field", "speed", "s16", 0x800A0002), variable("battle", "battleBssUnion", "nodes", None),
    variable("battle", "inside", "s32", 0x800C3EB4), variable("battle", "energy", "s32", 0x800A0000),
    variable("main", "pSoundEffectsInstances", "psounds", 0x80010200),
    variable("main", "pcHelper", "s32", None)]}


class LayoutTest(unittest.TestCase):
    def setUp(self):
        self.variables = rw.Variables(SCHEMA)

    def test_sizes(self):
        layout = self.variables.layout
        self.assertEqual((0x14, 4), layout.size("node"))
        self.assertEqual((8, 4), layout.size("plain"))
        self.assertEqual([("m0_next", 0, 4), ("m4_value", 4, 4), ("m8_list", 8, 4), ("mC_low", 0xC, 1),
                          ("m4", 0xC, 4), ("m10_either", 0x10, 4)],
                         [(f["name"], at, size) for f, at, size in layout.fields("node")[0]])
        # Inner structs with outer-struct-relative mXX tags normalize to offset 0; untagged unions carrying them stay.
        self.assertEqual((4, 2), layout.size("outer_item_arm"))
        self.assertEqual((0x10, 2), layout.size("outer_item"))
        self.assertEqual((0x18, 4), layout.size("outer_seq"))
        self.assertEqual((0x8001030A, 2), self.variables.find("main:item.mA.item.mA_flags"))
        self.assertEqual((0x8001030C, 2), self.variables.find("main:item.mA.item.mC_status"))
        self.assertEqual((0x80010415, 1), self.variables.find("main:seq.u14.s.m15_b"))
        self.assertEqual("main:item.mA.item.mC_status", self.variables.at("main", 0x8001030C))
        self.assertEqual("main:seq.u14.s.m15_b", self.variables.at("main", 0x80010415))

    def test_find(self):
        for name, want in {"main:nodes[1].m4_value": (0x80010018, 4), "main:nodes[1].m8_list[1]": (0x8001001E, 2),
                           "main:nodes[0].m10_either.half": (0x80010010, 2), "main:plain.b": (0x80010104, 4),
                           "main:plain.a/4": (0x80010100, 4), "battle:battleBssUnion": (0x800C3EB0, 0x28)}.items():
            self.assertEqual(want, self.variables.find(name), name)
        for name in ("main:nothing", "main:pcHelper", "main:nodes[2]", "main:nodes[0].pcOnly", "main:plain.c", "plain"):
            with self.assertRaises(SystemExit, msg=name):
                self.variables.find(name)

    def test_at(self):
        for address, want in {0x80010018: "main:nodes[1].m4_value", 0x8001001E: "main:nodes[1].m8_list[1]",
                              0x80010101: "main:plain+0x1"}.items():
            self.assertEqual(want, self.variables.at("main", address))
        self.assertEqual("battle:inside", self.variables.at("battle", 0x800C3EB6))
        self.assertEqual("battle:battleBssUnion[0].m8_list[0]", self.variables.at("battle", 0x800C3EB8))

    def test_owners(self):
        for address, want in {0x80010018: ["main:nodes[1].m4_value"], 0x80010028: [], 0x800A0001: ["battle:energy"],
                              0x800A0002: ["field:speed", "battle:energy"],
                              0x80056909: ["main:gpuEnvState.m10_draw.dr_env.code[2]"],
                              0x80065BE0: ["main:pSoundEffectsInstances.m0_next"],
                              0x80065BE4 + 15 * 8 + 4: ["main:pSoundEffectsInstances.m4_tracks[15].m4_count"],
                              0x80065BE4 + 16 * 8: []}.items():
            self.assertEqual(want, self.variables.owners(address, {}), hex(address))
        self.assertEqual(["field:speed"], self.variables.owners(0x800A0002, {"battle": 0x800A0004}))

    def test_modes_with(self):
        self.assertEqual(set(), rw.modes_with("main:nodes[0].m4_value"))
        self.assertEqual(set(), rw.modes_with("nothing"))
        self.assertEqual({1}, rw.modes_with("field:speed"))
        self.assertEqual({1, 2}, rw.modes_with("battle:energy|field:speed"))
        self.assertEqual({1, 3, 5}, rw.modes_with("menu:menuValue"))
        self.assertEqual({1, 5}, rw.modes_with("menu_shop:shopValue"))
        self.assertEqual({2}, rw.modes_with("battle_loader:x"))
        self.assertEqual({2}, rw.modes_with("battle_fx_custom:x"))
        self.assertEqual(rw.ALL_MODES, rw.modes_with("heap:Node.m4_value"))
        self.assertTrue(rw.modes_with("other_overlay:x"))


LIST = "80010018 4 main:nodes[1].m4_value\n800a0002 2 field:speed\n"
MODES = "m 6 0.10\nm 1 100.20\nm 1 110.00\nm 2 140.00\nm 1 160.00\n"


class LogTest(unittest.TestCase):
    """Two values from vblank 50 on; the field (mode 1, started twice) runs at 100-139 and from 160 on, and the
    battle's overlay is read over its variables from 135 on."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        (self.folder / "list").write_text(LIST)
        (self.folder / "vsyncs.txt").write_text(MODES)
        self.reference({v: (1 if v < 120 else 2, 7 if v < 135 else 99 if v < 150 else 8) for v in range(50, 200)})

    def reference(self, values):
        lines = [f"{v} {a} {(b << 16) | 0x55}" for v, (a, b) in values.items()]
        (self.folder / "ramlog.txt").write_text("# vsync 80010018 800a0000\n" + "\n".join(lines) + "\n")

    def port(self, values, listed=LIST):
        lines = ["# retail 1 us original"] + [f"# {i} {row}" for i, row in enumerate(listed.splitlines())]
        lines += [f"v {v} {mode} {a} {b}" for v, (mode, a, b) in values.items()]
        (self.folder / "retail.log").write_text("\n".join(lines) + "\n")

    def run_command(self, command, **extra):
        args = SimpleNamespace(ref=self.folder / "ramlog.txt", log=self.folder / "retail.log",
                               list=self.folder / "list", **extra)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = command(args)
        return code, out.getvalue()

    def test_changes(self):
        # faster than the reference: the field from 3 to 5 and from 8 on
        port = {v: (1 if v in (3, 4, 5, 8, 9) else 2, 1 if v < 5 else 2, "7" if v < 6 else "7?" if v < 8 else "8")
                for v in range(1, 10)}
        self.port(port)
        code, out = self.run_command(rw.cmd_changes)
        self.assertEqual((0, True), (code, "2 values, 0 differ" in out), out)
        self.port({**port, 8: (1, 2, "9")})
        code, out = self.run_command(rw.cmd_changes)
        self.assertEqual(1, code)
        self.assertRegex(out, r"field:speed: DIFFERS in run 2, change 1: reference 8 from 160, port 9 from 8")
        (self.folder / "vsyncs.txt").unlink()
        self.assertRegex(self.run_command(rw.cmd_changes)[1], r"field:speed: left out")

    def test_a_shorter_run(self):
        self.port({v: (1, 1, 7) for v in range(1, 4)})  # it ended before the first change: nothing contradicts it
        self.assertEqual(0, self.run_command(rw.cmd_changes)[0])
        self.port({1: (2, 1, "0?")})
        self.assertRegex(self.run_command(rw.cmd_changes)[1], "field:speed: DIFFERS: one side never ran its mode")

    def test_another_list(self):
        self.port({1: (1, 1, 7)}, LIST.replace("speed", "other"))
        with self.assertRaises(SystemExit):
            self.run_command(rw.cmd_changes)

    def test_compare(self):
        port = {v: (1 if 70 <= v < 110 or v >= 130 else 2, 1 if v < 90 else 2, 7 if v < 115 else 8)
                for v in range(30, 170)}
        self.port(port)
        options = {"offset": 30, "slack": 0, "from_": 0, "to": 1000}
        code, out = self.run_command(rw.cmd_compare, **options)
        self.assertEqual(0, code, out)
        self.assertRegex(out, r"m4_value: 140 vblanks, 0 differ")
        self.assertRegex(out, r"field:speed: 70 vblanks, 0 differ")
        self.port({**port, 90: (1, 1, 7)})
        code, out = self.run_command(rw.cmd_compare, **options)
        self.assertEqual(1, code)
        self.assertRegex(out, r"m4_value: 140 vblanks, 1 differ, first at 120: reference 2, port 1")
        code, out = self.run_command(rw.cmd_compare, **{**options, "slack": 1})
        self.assertEqual((0, True), (code, "1 within 1" in out), out)
        # --from / --to filter bounds: exclude the mismatch at vblank 120 on either side
        self.assertEqual(0, self.run_command(rw.cmd_compare, **{**options, "from_": 121, "to": 200})[0])
        self.assertEqual(0, self.run_command(rw.cmd_compare, **{**options, "from_": 0, "to": 119})[0])
        self.assertEqual(1, self.run_command(rw.cmd_compare, **{**options, "from_": 120, "to": 120})[0])

    def test_non_last_run_trailing_change(self):
        # An extra change in a non-last run must fail even when the next run agrees.
        self.reference({v: (1, 7 if v < 115 else 9 if v < 135 else 8) for v in range(50, 200)})
        port = {v: (1 if v in (3, 4, 5, 8, 9) else 2, 1, "7" if v < 6 else "7?" if v < 8 else "8")
                for v in range(1, 10)}
        self.port(port)
        code, out = self.run_command(rw.cmd_changes)
        self.assertEqual(1, code, out)
        self.assertRegex(out, r"field:speed: DIFFERS in run 1, change 2: reference 9 from 115, port nothing more")

    def test_unaligned_reference_reads(self):
        rows = [(0x80010003, 2, "main:u16_unaligned"), (0x80010002, 4, "main:u32_unaligned")]
        self.assertEqual([0x80010000, 0x80010004], rw.words(rows))
        ref = self.folder / "unaligned.txt"
        ref.write_text("# vsync 80010000 80010004\n10 287454020 2309737967\n")  # 0x11223344, 0x89abcdef
        got = rw.read_reference(ref, rows)
        self.assertEqual({10: [0xEF11, 0xCDEF1122]}, got)


def write_dump(folder, ram, mask, tail=""):
    (folder / "ram.bin").write_bytes(ram)
    (folder / "ram.bin.mask").write_bytes(bytes(mask) + b"main\nfield\nheap\n" + tail.encode())


class ResolveTest(unittest.TestCase):
    def test_resolve(self):
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            (folder / "state_schema.json").write_text(json.dumps(SCHEMA))
            (folder / "addresses").write_text("# ours\n00000000 1\n800c3eb4 4\n80100014 1\n80100032 1\n")
            write_dump(folder, bytes(rw.RAM_SIZE), bytes(rw.RAM_SIZE),
                       "block 80100000 40 node heap:Node\nblock 80100030 8 - heap:80100030\n")

            def resolve(dumps):
                out = io.StringIO()
                with contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
                    code = rw.cmd_resolve(SimpleNamespace(file=folder / "addresses", ver="us", build=folder, dump=dumps))
                return code, out.getvalue().splitlines()

            first = ["00000000 1 nothing", "800c3eb4 4 battle:inside"]
            self.assertEqual((1, [*first, "80100014 1 ?", "80100032 1 ?"]), resolve([]))
            self.assertEqual((0, [*first, "80100014 1 heap:Node[1].m0_next", "80100032 1 heap:80100030+0x2"]),
                             resolve([folder / "ram.bin"]))


class ImageTest(unittest.TestCase):
    def test_image(self):
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            (folder / "state_schema.json").write_text(json.dumps(SCHEMA))
            ours, theirs, mask = (bytearray(rw.RAM_SIZE) for _ in range(3))
            mask[0x10018:0x1001C] = b"\x01" * 4
            mask[0xA0002:0xA0004] = b"\x02" * 2
            mask[0x100004:0x100008] = b"\x03" * 4
            theirs[0x500] = 9  # not answered
            ours[0xA0003] = 4

            def compare():
                write_dump(folder, ours, mask, "block 80100000 20 node heap:Node\n")
                (folder / "reference.bin").write_bytes(theirs)
                out = io.StringIO()
                with contextlib.redirect_stdout(out):
                    code = rw.cmd_image(SimpleNamespace(dump=folder / "ram.bin", ram=folder / "reference.bin",
                                                        build=folder, show=9))
                return code, out.getvalue()

            code, out = compare()
            self.assertEqual(1, code)
            self.assertIn("800a0003 field:speed: 1 bytes, the first word: port 04000000, reference 00000000", out)
            self.assertTrue(re.search(r"main: 4 bytes answered, 0 differ", out), out)
            theirs[0xA0003] = 4
            theirs[0x100004] = 1
            self.assertIn("80100004 heap:Node.m4_value: 1 bytes", compare()[1])
            ours[0x100004] = 1
            self.assertEqual(0, compare()[0])


if __name__ == "__main__":
    sys.exit(unittest.main())
