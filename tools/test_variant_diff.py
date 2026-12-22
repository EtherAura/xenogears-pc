"""tools/variant_diff.py: synthetic images (no game data) and, when the retail battle overlay and its
build are present, a synthetic patch of it with known bytes changed in known functions."""
import struct
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import modsig
import variant_diff as V

ROOT = Path(__file__).resolve().parent.parent
SECTOR, USER = 2352, 2048


def sector(payload: bytes) -> bytes:
    raw = bytearray(SECTOR)
    raw[15] = 2  # Mode 2; subheader submode 0: Form 1
    raw[24:24 + len(payload)] = payload
    return bytes(raw)


def iso_record(name: str, lba: int, size: int, flags: int = 0) -> bytearray:
    rec = bytearray(33 + len(name) + (len(name) + 1) % 2)
    rec[0], rec[25], rec[32] = len(rec), flags, len(name)
    struct.pack_into("<I", rec, 2, lba)
    struct.pack_into("<I", rec, 10, size)
    rec[33:33 + len(name)] = name.encode()
    return rec


def make_image(path: Path, files: dict, boot: str = "SLUS_006.64", disc: int = 1,
               *, root: bytes | None = None) -> Path:
    """A minimal raw image: ISO root (SYSTEM.CNF, the boot file), the ID at sector 23, the game's file
    table at 0x18 and directory table at 0x28. files: {(dir, file): bytes}, one directory per dir in
    order; the boot file is also 00/02 as on the real discs."""
    files = dict(files)
    exe = files.setdefault((0, 2), b"EXE" * 100)
    cnf = f"BOOT = cdrom:\\{boot};1\r\n".encode()
    files.setdefault((0, 1), cnf)
    dirs = sorted({d for d, _ in files})
    entries, bases = [], {}
    for d in dirs:
        bases[d] = len(entries) + 1
        top = max(f for dd, f in files if dd == d)
        entries += [(d, f) for f in range(1, top + 1)]
    lba, layout, blobs = 0x30, {}, {}
    for key in entries:
        data = files.get(key, b"")
        layout[key] = (lba, len(data))
        blobs[lba] = data
        lba += max(1, (len(data) + USER - 1) // USER)
    total = lba
    image = [sector(b"") for _ in range(total)]
    pvd = bytearray(USER)
    pvd[0], pvd[1:6] = 1, b"CD001"
    pvd[40:72] = b"XENOGEARS".ljust(32)
    if root is None:
        root = (iso_record("SYSTEM.CNF;1", *layout[(0, 1)]) +
                iso_record(boot + ";1", *layout[(0, 2)])).ljust(USER, b"\0")
    root_lba = 23 - (len(root) + USER - 1) // USER  # End just before the disc ID.
    struct.pack_into("<I", pvd, 158, root_lba)
    struct.pack_into("<I", pvd, 166, len(root))
    image[16] = sector(bytes(pvd))
    for i in range(0, len(root), USER):
        image[root_lba + i // USER] = sector(root[i:i + USER])
    image[23] = sector(f"DS0{disc}_XENOGEARS".encode())
    table = bytearray()
    for key in entries:
        at, size = layout[key]
        table += bytes([at & 0xFF, at >> 8 & 0xFF, at >> 16]) + struct.pack("<i", size)
    table += b"\xff\xff\xff\0\0\0\0"
    table = table.ljust(16 * USER, b"\0")
    for i in range(16):
        image[0x18 + i] = sector(bytes(table[i * USER:(i + 1) * USER]))
    dirtab = bytearray(USER)
    for d in range(60):
        struct.pack_into("<H", dirtab, 2 * d, bases.get(d, 0xFFFF))
    struct.pack_into("<H", dirtab, 120, disc)
    image[0x28] = sector(bytes(dirtab))
    for at, data in blobs.items():
        for i in range(0, max(1, len(data)), USER):
            image[at + i // USER] = sector(data[i:i + USER])
    path.write_bytes(b"".join(image))
    return path


class ImageTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def iso_image(self, root):
        return V.Image(make_image(self.dir / "iso.bin", {}, root=root))

    def test_iso_files_fabricated_name(self):
        record = iso_record("B.EXE", 20, 99)
        record[0] = 34  # Only the B belongs to this record.
        with self.iso_image(record.ljust(USER, b"\0")) as image, self.assertRaises(ValueError):
            image.iso_files()

    def test_iso_files_short_header(self):
        record = bytearray(32)
        record[0] = len(record)
        with self.iso_image(record) as image, self.assertRaises(ValueError):
            image.iso_files()

    def test_iso_files_truncated_header(self):
        record = iso_record("B.EXE", 20, 99)
        with self.iso_image(record[:32]) as image, self.assertRaises(ValueError):
            image.iso_files()

    def test_iso_files_record_crosses_sector(self):
        prefix = iso_record("A", 20, 1) * 59  # 42 bytes left for a 44-byte record.
        boot = iso_record("BOOT.EXE;1", 20, 99)
        with self.iso_image(prefix + boot) as image, self.assertRaises(ValueError):
            image.iso_files()

    def test_iso_files_record_past_root_extent(self):
        boot = iso_record("BOOT.EXE;1", 20, 99)
        with self.iso_image(boot[:-1]) as image, self.assertRaises(ValueError):
            image.iso_files()

    def test_iso_files_across_directory_padding(self):
        first = iso_record("\0", 21, 2 * USER, flags=2) + iso_record("\1", 21, 2 * USER, flags=2)
        first += iso_record("A.CNF;1", 19, 12)
        second = iso_record("B.EXE;1", 20, 99)
        with self.iso_image(first.ljust(USER, b"\0") + second.ljust(USER, b"\0")) as image:
            self.assertEqual(image.iso_files(), {"A.CNF": (19, 12), "B.EXE": (20, 99)})

    def test_cue_resolves_its_data_track(self):
        make_image(self.dir / "x.bin", {(1, 1): b"a"})
        (self.dir / "x.cue").write_text('FILE "x.bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n')
        im = V.Image(self.dir / "x.cue")
        self.addCleanup(im.close)
        self.assertEqual(im.identity()["boot"], "SLUS_006.64")
        self.assertEqual(im.identity()["disc"], 1)
        self.assertEqual(V.port_identity(im.identity(), "us"), "pass")
        self.assertIn("fail", V.port_identity(im.identity(), "jp"))

    def test_boot_path_separators(self):
        for separators in ("", "/", r"\\\\", r"\\/\\"):
            with self.subTest(separators=separators):
                cnf = f"BOOT = cdrom:{separators}SLUS_006.64;1\r\n".encode()
                with V.Image(make_image(self.dir / "boot.bin", {(0, 1): cnf})) as image:
                    info = image.identity()
                self.assertEqual(info["boot"], "SLUS_006.64")
                self.assertEqual(info["disc"], 1)
                self.assertEqual(V.port_identity(info, "us"), "pass")
                self.assertIn("fail", V.port_identity(info, "jp"))

    def test_files_same_changed_resized_moved_added(self):
        field0 = bytes(0x200)
        base = {(1, 1): b"A" * 3000, (1, 2): b"B" * 100, (1, 3): b"C" * 5000, (4, 0xB8): field0}
        mod = dict(base)
        mod[(1, 1)] = b"A" * 2999 + b"Z"        # changed, same size
        mod[(1, 2)] = b"B" * 4100               # resized: later files move
        mod[(1, 4)] = b"new"                    # added
        retail = V.Image(make_image(self.dir / "r.bin", base))
        variant = V.Image(make_image(self.dir / "v.bin", mod))
        self.addCleanup(retail.close)
        self.addCleanup(variant.close)
        status = {(r["dir"], r["file"]): r["status"] for r in V.compare_files(retail, variant)}
        self.assertEqual(status[(1, 1)], "changed")
        self.assertEqual(status[(1, 2)], "resized")
        self.assertEqual(status[(1, 3)], "moved")
        self.assertEqual(status[(1, 4)], "added")
        self.assertEqual(status[(0, 2)], "same")
        self.assertEqual(status[(4, 0xB8)], "moved")

    def test_labels(self):
        self.assertEqual(V.label(4, 0xB8 + 28), "field 14 archive")
        self.assertEqual(V.label(4, 0xB9 + 28), "field 14 textures")
        self.assertEqual(V.label(0x0D, 2 + 2 * 5), "enemy set 5 definition")

    def test_diff_runs_merge_close_bytes(self):
        a = bytes(64)
        b = bytearray(a)
        b[4] = b[6] = b[40] = 1
        self.assertEqual(V.diff_runs(a, bytes(b)), [(4, 7), (40, 41)])

    def module_report(self, copy_list=None, *, missing_retail=False, known=True):
        entries = [{"name": "base", "dir": 1, "file": 1, "vram": 0},
                   {"name": "overlay", "dir": 1, "file": 2, "vram": 0}]
        port = V.PortCopies(None)
        if known:
            port.modules["base"] = {"size": 1, "copies": [(0, 1, False, "table")], "src": []}
            port.modules["overlay"] = {"size": 1, "copies": [], "src": []}
            if copy_list:
                port.modules["overlay"][copy_list].append((0, 1, False, "data"))
        full = make_image(self.dir / "full.bin", {(1, 1): b"A", (1, 2): b"B"})
        partial = make_image(self.dir / "partial.bin", {(1, 1): b"A"})
        retail, variant = (partial, full) if missing_retail else (full, partial)
        with V.Image(retail) as r, V.Image(variant) as v:
            modules = [V.compare_image_module("synthetic", entry, r, v, 1, port, False) for entry in entries]
        self.assertEqual([m["status"] for m in modules], ["same", "missing"])
        return V.text_report({"modules": modules}, all_files=False)

    def test_unreadable_required_variant_module(self):
        for copy_list in ("copies", "src"):
            with self.subTest(copy_list=copy_list):
                report = self.module_report(copy_list)
                self.assertIn("variant module is unreadable", report)
                self.assertEqual(report.splitlines()[-1], "port today: refuses the image (overlay)")
                self.assertNotIn("starts", report)

    def test_unreadable_comparison_only_module(self):
        report = self.module_report()
        self.assertIn("port today: starts", report)
        self.assertNotIn("refuses the image", report)

    def test_missing_retail_module(self):
        report = self.module_report("copies", missing_retail=True)
        self.assertIn("port today: starts", report)
        self.assertNotIn("refuses the image", report)

    def test_unreadable_variant_without_copy_lists(self):
        report = self.module_report(known=False)
        self.assertIn("port today: unknown", report)
        self.assertNotIn("refuses the image", report)


class TextReportTests(unittest.TestCase):
    def setUp(self):
        self.retail = {"path": "retail.bin", "id": "DS01_XENOGEARS", "disc": 1, "boot": "SLUS_006.64",
                       "volume": "XENOGEARS", "sectors": 50, "entries": 2}
        self.module = {"module": "main", "status": "same", "layout": False, "functions": [], "data": [],
                       "port": {"verdict": "reads it (unchanged)"}}

    def summary(self, **changes):
        variant = dict(self.retail, path="variant.bin", **changes)
        rep = {"identity": {"retail": self.retail, "variant": variant, "port_check": V.port_identity(variant, "us")},
               "modules": [self.module]}
        return V.text_report(rep, all_files=False).splitlines()[-1]

    def test_invalid_sector_23_id(self):
        line = self.summary(id="", disc=0)
        self.assertIn("port today: refuses the image", line)
        self.assertIn("fail: no Xenogears disc identity at sector 23", line)
        self.assertNotIn("starts", line)

    def test_wrong_boot_executable(self):
        line = self.summary(boot="OTHER.EXE")
        self.assertIn("port today: refuses the image", line)
        self.assertIn("fail: boot executable OTHER.EXE is not this release's", line)
        self.assertNotIn("starts", line)

    def test_matching_identity(self):
        line = self.summary()
        self.assertIn("port today: starts", line)
        self.assertEqual(line, V.text_report({"modules": [self.module]}, all_files=False).splitlines()[-1])

    def test_no_module_verdict(self):
        self.module["port"] = None
        self.assertIn("port today: unknown", self.summary())
        self.assertIn("fail: no Xenogears disc identity at sector 23", self.summary(id="", disc=0))


class SyntheticModuleTests(unittest.TestCase):
    def test_module_file_rejects_invalid_back_reference(self):
        valid = bytes.fromhex("04000000 02 41 0100")
        invalid = bytes.fromhex("04000000 02 41 0200")
        self.assertEqual(V.module_file(valid, retail_size=4), (b"AAAA", True))
        self.assertEqual(V.module_file(invalid, retail_size=4), (invalid, False))

    def test_adjacent_named_functions_split_one_run(self):
        layout = V.Layout("synthetic", "fixture")
        layout.ok = True
        layout.sections = [(4096, 8, ".text", "fixture")]
        layout._sec_starts = [4096]
        layout.symbols = [(4096, 4, "left_func", "FUNC"), (4100, 4, "right_func", "FUNC")]
        layout._starts = [4096, 4100]

        old, new = b"abcdefgh", b"abcXYfgh"
        self.assertEqual(V.diff_runs(old, new), [(3, 5)])
        rec = V.compare_module("fixture", {"vram": 4096}, old, new,
                               layout, V.PortCopies(None), want_asm=False)

        self.assertEqual(rec["status"], "changed")
        fields = ("name", "addr", "size", "first", "last", "offset", "bytes", "words")
        self.assertEqual(
            [tuple(row[field] for field in fields) for row in rec["functions"]],
            [("left_func", 4096, 4, 4099, 4099, 3, 1, 1),
             ("right_func", 4100, 4, 4100, 4100, 4, 1, 1)],
        )
        self.assertEqual(rec["data"], [])

    def local_data_rows(self, first, second):
        layout = V.Layout("synthetic", "fixture")
        layout.ok = True
        layout.sections = [(0x1000, 8, ".data", "one.o"), (0x1020, 8, ".data", "two.o")]
        layout._sec_starts = [0x1000, 0x1020]
        layout.symbols = [(0x1000, 8, "local", "OBJECT"), (0x1020, 8, "local", "OBJECT")]
        layout._starts = [0x1000, 0x1020]

        old = bytes(40)
        edited = bytearray(old)
        edited[first] = edited[second] = 1
        new = bytes(edited)
        self.assertEqual(V.diff_runs(old, new), [(first, first + 1), (second, second + 1)])
        rec = V.compare_module("fixture", {"vram": 0x1000}, old, new,
                               layout, V.PortCopies(None), want_asm=False)

        self.assertEqual(rec["functions"], [])
        fields = ("name", "object", "addr", "size", "first", "last", "offset", "bytes", "words")
        return [tuple(row[field] for field in fields) for row in rec["data"]]

    def test_same_named_data_symbols_stay_separate(self):
        self.assertEqual(
            self.local_data_rows(1, 34),
            [("local", "one.o", 0x1000, 8, 0x1001, 0x1001, 1, 1, 1),
             ("local", "two.o", 0x1020, 8, 0x1022, 0x1022, 34, 1, 1)],
        )

    def test_separate_runs_in_one_data_symbol_aggregate(self):
        self.assertEqual(
            self.local_data_rows(1, 6),
            [("local", "one.o", 0x1000, 8, 0x1001, 0x1006, 1, 2, 2)],
        )

    def test_unnamed_runs_stay_separate_within_section(self):
        layout = V.Layout("synthetic", "fixture")
        layout.ok = True
        layout.sections = [(4096, 8, ".rodata", "fixture")]
        layout._sec_starts = [4096]
        layout._starts = []

        rec = V.compare_module("fixture", {"vram": 4096}, b"abcdefgh", b"aXcdefYh",
                               layout, V.PortCopies(None), want_asm=False)

        self.assertEqual(rec["status"], "changed")
        self.assertEqual(
            [(row["section"], row["offset"], row["bytes"]) for row in rec["data"]],
            [(".rodata", 1, 1), (".rodata", 6, 1)],
        )

    def test_unnamed_run_crosses_data_sections(self):
        layout = V.Layout("synthetic", "fixture")
        layout.ok = True
        layout.sections = [(4096, 4, ".rodata", "fixture"), (4100, 4, ".data", "fixture")]
        layout._sec_starts = [4096, 4100]
        layout._starts = []

        rec = V.compare_module("fixture", {"vram": 4096}, b"abcdefgh", b"abcXYfgh",
                               layout, V.PortCopies(None), want_asm=False)

        self.assertEqual(
            [(row["section"], row["object"], row["offset"], row["bytes"]) for row in rec["data"]],
            [(".rodata", "fixture", 3, 1), (".data", "fixture", 4, 1)],
        )

    def test_shorter_module_keeps_prefix_edit(self):
        layout = V.Layout("synthetic", "synthetic")
        layout.ok = True
        layout.sections = [(0, 4, ".rodata", "synthetic"), (4, 4, ".data", "synthetic")]
        layout._sec_starts = [0, 4]
        layout._starts = []

        rec = V.compare_module("synthetic", {"vram": 0}, b"abcdefgh", b"abcXef",
                               layout, V.PortCopies(None), want_asm=False)

        self.assertEqual(rec["status"], "resized")
        self.assertEqual(rec["retail_size"], 8)
        self.assertEqual(rec["variant_size"], 6)
        self.assertIsNone(rec["appended"])
        self.assertEqual(rec["functions"], [])
        self.assertEqual([(row["section"], row["offset"], row["bytes"]) for row in rec["data"]],
                         [(".rodata", 3, 1)])

    def test_module_growth_keeps_last_byte_edit_separate(self):
        layout = V.Layout("synthetic", "synthetic")
        layout.ok = True
        layout.sections = [(0, 4, ".rodata", "synthetic")]
        layout._sec_starts = [0]
        layout._starts = []
        old = b"abcd"

        pure = V.compare_module("synthetic", {"vram": 0}, old, old + b"XY",
                                layout, V.PortCopies(None), want_asm=False)
        mixed = V.compare_module("synthetic", {"vram": 0}, old, b"abcZ" + b"XY",
                                 layout, V.PortCopies(None), want_asm=False)

        for rec in (pure, mixed):
            self.assertEqual(rec["status"], "resized")
            self.assertEqual((rec["retail_size"], rec["variant_size"]), (4, 6))
            self.assertEqual(rec["appended"], {"addr": 4, "bytes": 2})
            self.assertEqual(rec["functions"], [])
        self.assertEqual(pure["data"], [])
        self.assertEqual([(row["section"], row["offset"], row["bytes"]) for row in mixed["data"]],
                         [(".rodata", 3, 1)])


class CopiedDataTests(unittest.TestCase):
    def setUp(self):
        # One full code block and a short one, followed immediately by the two kinds of hashed copy.
        self.data = modsig.BLOCK + 4
        self.retail = bytes(self.data + 2)
        self.layout = V.Layout("synthetic", "fixture")
        self.port = V.PortCopies(None)
        self.port.modules["fixture"] = {"size": len(self.retail), "copies": [(self.data, 1, False, "table")],
                                        "src": [(self.data + 1, 1, False, "src_table")]}
        self.modules = self.enterContext(mock.patch.object(modsig, "modules", return_value=[{"name": "fixture"}]))
        self.ranges = self.enterContext(mock.patch.object(modsig, "code_ranges", return_value=[(0, self.data)]))

    def verdict(self, *offsets):
        new = bytearray(self.retail)
        for off in offsets:
            new[off] = 1
        return V.compare_module("fixture", {"vram": 0}, self.retail, bytes(new),
                                self.layout, self.port, want_asm=False)["port"]

    def test_copied_data_code_threshold(self):
        for offset, obj in ((self.data, "table"), (self.data + 1, "src_table")):
            for blocks, expected in enumerate(("reads it", "reads it", "refuses the image")):
                with self.subTest(obj=obj, blocks=blocks):
                    port = self.verdict(offset, *(0, modsig.BLOCK)[:blocks])
                    self.assertEqual(port["verdict"], expected)
                    self.assertEqual(port["copied_data"], [obj])

    def test_both_code_blocks_alone_load(self):
        self.assertEqual(self.verdict(0, modsig.BLOCK)["verdict"], "reads it")

    def test_missing_signature_allows_copied_data(self):
        self.modules.return_value = []
        self.assertEqual(self.verdict(self.data)["verdict"], "reads it")
        self.ranges.assert_not_called()

    def test_unusable_signature_refuses_copied_data(self):
        for ranges in ([], [(0, len(self.retail) + 1)]):
            with self.subTest(ranges=ranges):
                self.ranges.return_value = ranges
                self.assertEqual(self.verdict(self.data)["verdict"], "refuses the image")


@unittest.skipUnless((ROOT / "disc/us/battle.bin").is_file() and (ROOT / "build/us/battle.elf").is_file(),
                     "needs disc/us/battle.bin (tools/extract.py) and build/us/battle.elf (ninja)")
class ModuleTests(unittest.TestCase):
    """The battle overlay with known changes: a status-bit test in computeBattleDamageSub2 (file offset
    0x27C28), a constant in applyPinchAndCriticalBonus (0x2BAC0), a word of the effect handler table in
    .data (0x539A4), and a byte of HP_positionTable (0x53578), which a synthetic PC copy list hashes."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        gen = Path(cls.tmp.name)
        (gen / "modules.c").write_text(
            '    {"battle", 0x1, 0x10, 1, 0x53F80, 0x0ull, xgDataCopies_battle, 1},\n')
        (gen / "battle.c").write_text(
            "const XgDataCopy xgDataCopies_battle[] = {\n    {(char*)HP_positionTable, 0x53578, 0x90},\n};\n")
        cls.port = V.PortCopies(gen)
        cls.entry = next(e for e in V.yaml.safe_load((ROOT / "config/us/disc.yaml").read_text())["files"]
                         if e["name"] == "battle")
        cls.layout = V.Layout("us", "battle")
        cls.retail = (ROOT / "disc/us/battle.bin").read_bytes()

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def patched(self, hashed=False):
        d = bytearray(self.retail)
        d[0x27C28] ^= 0x01
        d[0x2BAC0] ^= 0x04
        struct.pack_into("<I", d, 0x539A4, 0x8006FAF0 + 0x27B20)
        if hashed:
            d[0x53578] ^= 0x01
        return bytes(d)

    def compare(self, data, asm=False):
        return V.compare_module("battle", self.entry, self.retail, data, self.layout, self.port, asm)

    def test_functions_named(self):
        rec = self.compare(self.patched(), asm=True)
        self.assertEqual([(f["name"], f["source"], f["words"]) for f in rec["functions"]],
                         [("computeBattleDamageSub2", "C", 1), ("applyPinchAndCriticalBonus", "C", 1)])
        self.assertEqual(rec["functions"][0]["offset"], 0x27C28)
        self.assertEqual(len(rec["data"]), 1)
        self.assertEqual(rec["data"][0]["offset"], 0x539A4)
        self.assertEqual(rec["port"]["verdict"], "reads it")
        self.assertEqual(rec["port"]["ignored_changes"], 3)
        text = "\n".join(rec["asm"])
        self.assertIn("andi v0,v0,0x100", text)
        self.assertIn("pointer startBattleAttackAnimationVar8_2 -> computeBattleDamageSub2", text)

    def test_hashed_data_loads(self):
        rec = self.compare(self.patched(hashed=True))
        self.assertEqual(rec["port"]["verdict"], "reads it")
        self.assertIn("HP_positionTable", rec["port"]["copied_data"])
        self.assertIn("copied data differs: HP_positionTable", V.text_report({"modules": [rec]}, all_files=False))

    def test_appended_bytes_load(self):
        rec = self.compare(self.retail + bytes(16))
        self.assertEqual(rec["status"], "resized")
        self.assertEqual(rec["appended"]["bytes"], 16)
        self.assertEqual(rec["port"]["verdict"], "reads it")

    def test_truncated_module_refuses(self):
        rec = self.compare(self.retail[:-4])
        self.assertEqual(rec["status"], "resized")
        self.assertEqual(rec["port"]["verdict"], "refuses the image")
        self.assertIn("size", rec["port"]["why"])

    def test_lzss_module_file(self):
        data = self.patched()
        packed = bytearray(struct.pack("<I", len(data)))
        for i in range(0, len(data), 8):  # literal-only LZSS: a zero flag byte, then eight bytes
            packed += b"\0" + data[i:i + 8]
        out, was = V.module_file(bytes(packed), len(self.retail))
        self.assertTrue(was)
        self.assertEqual(out, data)
        self.assertEqual(V.module_file(data, len(self.retail)), (data, False))

    def test_retail_is_same(self):
        rec = self.compare(self.retail)
        self.assertEqual(rec["status"], "same")
        self.assertEqual(rec["functions"] + rec["data"], [])


if __name__ == "__main__":
    unittest.main()
