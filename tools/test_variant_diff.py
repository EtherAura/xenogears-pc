"""tools/variant_diff.py: synthetic images (no game data) and, when the retail battle overlay and its
build are present, a synthetic patch of it with known bytes changed in known functions."""
import struct
import tempfile
import unittest
from pathlib import Path

import variant_diff as V

ROOT = Path(__file__).resolve().parent.parent
SECTOR, USER = 2352, 2048


def sector(payload: bytes) -> bytes:
    raw = bytearray(SECTOR)
    raw[15] = 2  # Mode 2; subheader submode 0: Form 1
    raw[24:24 + len(payload)] = payload
    return bytes(raw)


def make_image(path: Path, files: dict, boot: str = "SLUS_006.64", disc: int = 1) -> Path:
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
    root = bytearray()
    for name, (at, size) in (("SYSTEM.CNF;1", layout[(0, 1)]), (boot + ";1", layout[(0, 2)])):
        rec = bytearray(33 + len(name) + (len(name) + 1) % 2)
        rec[0], rec[32] = len(rec), len(name)
        struct.pack_into("<I", rec, 2, at)
        struct.pack_into("<I", rec, 10, size)
        rec[33:33 + len(name)] = name.encode()
        root += rec
    struct.pack_into("<I", pvd, 158, 22)
    struct.pack_into("<I", pvd, 166, USER)
    image[16], image[22] = sector(bytes(pvd)), sector(bytes(root))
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

    def test_cue_resolves_its_data_track(self):
        make_image(self.dir / "x.bin", {(1, 1): b"a"})
        (self.dir / "x.cue").write_text('FILE "x.bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n')
        im = V.Image(self.dir / "x.cue")
        self.addCleanup(im.close)
        self.assertEqual(im.identity()["boot"], "SLUS_006.64")
        self.assertEqual(im.identity()["disc"], 1)
        self.assertEqual(V.port_identity(im.identity(), "us"), "pass")
        self.assertIn("fail", V.port_identity(im.identity(), "jp"))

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

    def test_hashed_data_refuses(self):
        rec = self.compare(self.patched(hashed=True))
        self.assertEqual(rec["port"]["verdict"], "refuses the image")
        self.assertIn("HP_positionTable", rec["port"]["why"])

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
