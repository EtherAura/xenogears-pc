"""tools/ps1_image.py: the sector codes against the standard's own conditions, the compressor against both decoders,
whole synthetic images (no game data) and, when the US release's Disc 1 is present, its modules' sectors and sizes."""
import contextlib
import io
import os
import random
import struct
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import ps1_image as P
import variant_diff as V
from test_variant_diff import make_image
from xenofs import RAW_SECTOR, USER_SIZE, lzss_decompress

ROOT = Path(__file__).resolve().parent.parent
US_IMAGE = ROOT / P.manifest("us")["image"]


# --- the standard's conditions, worked out the long way ------------------------------------------------------

def times(a: int, b: int) -> int:
    """A product in GF(2^8) modulo x^8 + x^4 + x^3 + x^2 + 1."""
    out = 0
    while b:
        if b & 1:
            out ^= a
        a <<= 1
        if a & 0x100:
            a ^= 0x11D
        b >>= 1
    return out


POWERS = [1]
while len(POWERS) < 45:
    POWERS.append(times(POWERS[-1], 2))


def edc_remainder(raw: bytes) -> int:
    """Subheader, data and EDC as one polynomial, each byte's lowest bit first, modulo the EDC's generator."""
    generator = sum(1 << power for power in (32, 31, 16, 15, 4, 3, 1, 0))
    rest = int("".join(f"{byte:08b}"[::-1] for byte in raw[16:2076]), 2)
    while rest.bit_length() > 32:
        rest ^= generator << rest.bit_length() - 33
    return rest


def bad_codewords(raw: bytes) -> tuple[int, int]:
    """How many P and Q codewords of a sector have a syndrome that is not zero."""
    table = bytes(4) + raw[16:]
    p = [[43 * m + n for m in range(26)] for n in range(43)]
    q = [[(44 * m + 43 * n) % 1118 for m in range(43)] + [1118 + n, 1144 + n] for n in range(26)]
    counts = []
    for codewords in (p, q):
        bad = 0
        for words in codewords:
            for byte in (0, 1):
                values = [table[2 * word + byte] for word in words]
                plain = weighted = 0
                for value, power in zip(values, reversed(POWERS[:len(values)])):
                    plain ^= value
                    weighted ^= times(value, power)
                bad += bool(plain or weighted)
        counts.append(bad)
    return counts[0], counts[1]


def sound(raw: bytes) -> bool:
    return edc_remainder(raw) == 0 and bad_codewords(raw) == (0, 0)


class SectorCodeTests(unittest.TestCase):
    def setUp(self):
        random_bytes = random.Random(1).randbytes
        self.sectors = []
        for user in (bytes(USER_SIZE), b"\xff" * USER_SIZE, bytes(range(256)) * 8, random_bytes(USER_SIZE)):
            raw = b"\0" + b"\xff" * 10 + b"\0" + bytes.fromhex("12345602 0000890000008900") + user
            self.sectors.append(raw + P.form1_codes(raw))

    def test_every_codeword_is_sound(self):
        for raw in self.sectors:
            self.assertEqual(len(raw), RAW_SECTOR)
            self.assertEqual(edc_remainder(raw), 0)
            self.assertEqual(bad_codewords(raw), (0, 0))

    def test_one_flipped_byte_is_noticed(self):
        raw = self.sectors[-1]
        for at in (16, 24, 1000, 2071, 2072, 2075, 2076, 2247, 2248, 2351):
            with self.subTest(at=at):
                changed = bytearray(raw)
                changed[at] ^= 0x10
                self.assertEqual(edc_remainder(changed) != 0, at < 2076)
                p, q = bad_codewords(changed)
                self.assertEqual(p, 1 if at < 2248 else 0)
                self.assertEqual(q, 1)

    def test_header_does_not_count(self):
        raw = self.sectors[-1]
        moved = raw[:12] + bytes.fromhex("00020002") + raw[16:]
        self.assertEqual(P.form1_codes(moved), raw[2072:])


# --- the compressor ------------------------------------------------------------------------------------------

def smallest(data: bytes) -> int | None:
    """The size of the smallest stream whose last group is full, by trying every parse; None: there is none."""
    best = None

    def step(at: int, items: int, size: int) -> None:
        nonlocal best
        if at == len(data):
            if items % 8 == 0 and (best is None or size + items // 8 < best):
                best = size + items // 8
            return
        step(at + 1, items + 1, size + 1)
        for length in range(3, min(18, len(data) - at) + 1):
            if data.find(data[at:at + length], 0, at + length - 1) >= 0:
                step(at + length, items + 1, size + 2)

    step(0, 0, 4)
    return best


class CompressorTests(unittest.TestCase):
    def check(self, data: bytes, game: bool = True) -> bytes:
        stream = P.lzss_compress(data)
        self.assertEqual(lzss_decompress(stream), data)
        if game:
            self.assertEqual(P.game_decompress(stream), data)
        else:
            with self.assertRaises(ValueError):
                P.game_decompress(stream)
        return stream

    def test_empty(self):
        self.assertEqual(self.check(b""), bytes(4))

    def test_one_byte_reads_back_but_not_in_the_game(self):
        self.assertEqual(self.check(b"A", game=False), bytes.fromhex("01000000 00 41"))

    def test_long_runs_and_overlaps(self):
        self.assertLess(len(self.check(bytes(10000))), 1300)
        for unit in (b"ab", b"abc", b"abcdefg", bytes(range(17)), bytes(range(19))):
            with self.subTest(unit=unit):
                self.assertLess(len(self.check(unit * 400)), len(unit) * 400 // 4)

    def test_incompressible(self):
        data = random.Random(2).randbytes(4096)
        self.assertLessEqual(len(self.check(data)), 4 + 4096 + 512)

    def test_sizes_around_the_reach(self):
        for size in (4095, 4096, 4097):
            with self.subTest(size=size):
                words = random.Random(size).choices([b"lui ", b"addiu ", b"jr ra ", b"nop "], k=size)
                self.check(b"".join(words)[:size])

    def test_reach_ends_at_4095(self):
        # One run of twelve bytes comes back this far on, and nothing else repeats.
        filler = struct.pack(">2100H", *(0x8000 + i for i in range(2100)))
        run = b"twelve bytes"
        for distance, shared in ((4094, True), (4095, True), (4096, False)):
            with self.subTest(distance=distance):
                data = run + filler[:distance - len(run)] + run
                lengths, distances = P._longest_references(data)
                self.assertEqual((lengths[distance], distances[distance]), (12, distance) if shared else (0, 0))
                stream = P.lzss_compress(data)
                self.assertEqual(lzss_decompress(stream), data)

    def test_seeded_random_data(self):
        rng = random.Random(3)
        for _ in range(60):
            letters = rng.randbytes(rng.choice((1, 2, 4, 16)))
            data = bytes(rng.choices(letters, k=rng.randrange(40, 3000)))
            self.check(data)

    def test_smallest_stream_the_game_can_read(self):
        rng = random.Random(4)
        for size in range(1, 15):
            for _ in range(12):
                data = bytes(rng.choices(b"ab", (5, 1), k=size))
                with self.subTest(data=data):
                    want = smallest(data)
                    stream = self.check(data, game=want is not None)
                    if want is not None:
                        self.assertEqual(len(stream), want)

    def test_game_decoder_refuses_what_never_ends(self):
        whole = P.lzss_compress(b"abcdefgh")
        self.assertEqual(P.game_decompress(whole + bytes(8)), b"abcdefgh")
        for name, stream in (("one byte too many", struct.pack("<I", 7) + whole[4:]),
                             ("short last group", bytes.fromhex("04000000 02 41 0100")),
                             ("before the start", bytes.fromhex("0a000000 01 0110") + bytes(7)),
                             ("cut", whole[:-1]), ("no data", whole[:4])):
            with self.subTest(name), self.assertRaises(ValueError):
                P.game_decompress(stream)


# --- whole images --------------------------------------------------------------------------------------------

def code(seed: int, size: int) -> bytes:
    """Made-up module contents that repeat about as code does."""
    rng = random.Random(seed)
    words = [rng.randbytes(4) for _ in range(60)]
    return b"".join(rng.choices(words, k=size // 4 + 1))[:size]


def edited(data: bytes, *at: int) -> bytes:
    out = bytearray(data)
    for offset in at:
        out[offset] ^= 0x55
    return bytes(out)


RAW, PACKED, FX, EXE = code(1, 5000), code(2, 9000), code(3, 1500), code(4, 2 * USER_SIZE)
ENTRIES = {"exe": {"name": "exe", "iso": "SLUS_006.64"},
           "raw": {"name": "raw", "dir": 1, "file": 1},
           "packed": {"name": "packed", "dir": 1, "file": 2, "lzss": True},
           "copied": {"name": "copied", "dir": 1, "file": 4, "lzss": True, "copies": ["02/01", "02/02", "02/03"]},
           "fx": {"name": "fx", "dir": 0x0E, "file": 2}}


class ImageTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)
        stream = P.lzss_compress(PACKED)
        room = stream + bytes(64)
        self.image = make_image(self.dir / "disc.bin", {
            (0, 2): EXE, (1, 1): RAW, (1, 2): room, (1, 3): b"other" * 900, (1, 4): room,
            (2, 1): PACKED, (2, 2): room, (2, 3): PACKED[:-4], (2, 4): PACKED[:-20],
            (0x0E, 2): FX, (0x0E, 3): FX, (0x0E, 4): code(5, 1500), (0x0E, 5): FX, (0x0F, 1): FX})
        # make_image leaves these fields empty: fill them, to see that they stay.
        whole = bytearray(self.image.read_bytes())
        for lba in range(len(whole) // RAW_SECTOR):
            at = lba * RAW_SECTOR
            whole[at:at + 24] = (b"\0" + b"\xff" * 10 + b"\0" + bytes([lba // 75, 2, lba % 75, 2])
                                 + bytes.fromhex("0000080000000800"))
        self.image.write_bytes(whole)
        self.original = bytes(whole)
        self.out = self.dir / "new.bin"

    def tearDown(self):
        self.assertEqual(self.image.read_bytes(), self.original)  # whatever a test did

    def module(self, name: str, data: bytes) -> Path:
        path = self.dir / f"{name}.module"
        path.write_bytes(data)
        return path

    def rebuild(self, force=False, image=None, out=None, version="us", **modules):
        files = {name: self.module(name, data) for name, data in modules.items()}
        return P.rebuild(version, image or self.image, files, out or self.out, force, ENTRIES)

    def refused(self, message: str, **kw):
        """Refused for this reason, with no file made or changed."""
        for name, data in kw.items():
            if name in ENTRIES:
                self.module(name, data)
        before = {p.name: p.read_bytes() for p in self.dir.iterdir()}
        with self.assertRaisesRegex(ValueError, message):
            self.rebuild(**kw)
        self.assertEqual({p.name: p.read_bytes() for p in self.dir.iterdir()}, before)

    def check_changes(self, files: set, iso: set = frozenset()):
        """Only these files differ, and only sectors with new contents were written, soundly."""
        with V.Image(self.image) as old, V.Image(self.out.with_suffix(".cue")) as new:
            self.assertEqual({(r["dir"], r["file"]): r["status"] for r in V.compare_files(old, new) if r["status"] != "same"},
                             dict.fromkeys(files, "changed"))
            self.assertEqual({r["name"]: r["status"] for r in V.compare_iso(old, new) if r["status"] != "same"},
                             dict.fromkeys(iso, "changed"))
            self.assertEqual(old.sectors, new.sectors)
            within = set()
            for key in files:
                _, lba, size = old.files[key]
                within |= set(range(lba, lba + (size + USER_SIZE - 1) // USER_SIZE))
            for lba in range(old.sectors):
                a, b = old.raw(lba), new.raw(lba)
                if a != b:
                    self.assertIn(lba, within)  # so the file table and the directories are as they were
                    self.assertEqual(a[:24], b[:24])
                    self.assertNotEqual(a[24:2072], b[24:2072])
                    self.assertTrue(sound(b))
            return {key: new.read_file(*key) for key in files}

    def test_raw_module(self):
        data = edited(RAW, 10, 4999)  # its first and its last sector, not the one between
        lines = self.rebuild(raw=data)
        self.assertEqual(self.check_changes({(1, 1)}), {(1, 1): data})
        self.assertIn("2 sectors written", lines[0])

    def test_bytes_after_a_file_stay(self):
        with V.Image(self.image) as disc:
            _, lba, size = disc.files[(1, 1)]
        whole = bytearray(self.original)
        after = (lba + 2) * RAW_SECTOR + 24 + size - 2 * USER_SIZE
        whole[after:after + 4] = b"kept"
        self.image.write_bytes(whole)
        self.original = bytes(whole)
        self.rebuild(raw=edited(RAW, 4999))
        self.assertEqual(self.out.read_bytes()[after:after + 4], b"kept")

    def test_compressed_module(self):
        data = edited(PACKED, 5)
        self.rebuild(packed=data)
        stored = self.check_changes({(1, 2)})[(1, 2)]
        self.assertEqual(lzss_decompress(stored), data)
        self.assertEqual(P.game_decompress(stored), data)
        self.assertEqual(stored[-16:], bytes(16))

    def test_module_with_copies(self):
        data = edited(PACKED, 5, 8000)
        self.rebuild(copied=data)
        stored = self.check_changes({(1, 4), (2, 1), (2, 2), (2, 3)})
        self.assertEqual(P.game_decompress(stored[(1, 4)]), data)
        self.assertEqual(stored[(2, 1)], data)
        self.assertEqual(stored[(2, 2)], stored[(1, 4)])
        self.assertEqual(stored[(2, 3)], data[:-4])

    def test_copy_left_behind_is_brought_along(self):
        first = edited(PACKED, 5)
        entries = {**ENTRIES, "copied": {**ENTRIES["copied"], "copies": ["02/01"]}}
        P.rebuild("us", self.image, {"copied": self.module("copied", first)}, self.out, False, entries)
        second = self.dir / "second.bin"
        self.rebuild(image=self.out, out=second, copied=first)
        with V.Image(second) as disc:
            self.assertEqual(disc.read_file(2, 3), first[:-4])
            self.assertEqual(lzss_decompress(disc.read_file(2, 2)), first)

    def test_copy_of_another_size_is_refused(self):
        entries = {**ENTRIES, "copied": {**ENTRIES["copied"], "copies": ["02/04"]}}
        with self.assertRaisesRegex(ValueError, "copied: its copy 02/04 holds 8980 bytes, not 9000"):
            P.rebuild("us", self.image, {"copied": self.module("copied", edited(PACKED, 5))}, self.out, False, entries)
        self.assertFalse(self.out.exists())

    def test_battle_effect_repeats(self):
        data = edited(FX, 700)
        self.rebuild(fx=data)  # not 0E/04, another module of its size, nor 0F/01, in another directory
        files = {(0x0E, 2), (0x0E, 3), (0x0E, 5)}
        self.assertEqual(self.check_changes(files), dict.fromkeys(files, data))

    def test_iso_file(self):
        data = edited(EXE, 3000)
        self.rebuild(exe=data)
        self.assertEqual(self.check_changes({(0, 2)}, {"SLUS_006.64"}), {(0, 2): data})  # one file under two names

    def test_several_modules(self):
        self.rebuild(raw=edited(RAW, 1), packed=edited(PACKED, 1), fx=FX)
        self.check_changes({(1, 1), (1, 2)})

    def test_unchanged_modules_give_the_same_image(self):
        lines = self.rebuild(raw=RAW, copied=PACKED, fx=FX, exe=EXE)
        self.assertEqual(self.out.read_bytes(), self.original)
        self.assertEqual(sum(line.endswith(": unchanged") for line in lines), 1 + 4 + 3 + 1)

    def test_too_big_is_refused(self):
        self.refused("module raw does not fit: the file has 5001 bytes, and it must have exactly the 5000", raw=RAW + b"x")
        self.refused("module raw .* 4999 bytes", raw=RAW[:-1])
        self.refused("module exe .* 4097 bytes", exe=EXE + b"x")
        self.refused("module packed .* 9004 bytes, .* 9000", packed=PACKED + bytes(4))
        noise = random.Random(6).randbytes(9000)
        size = len(P.lzss_compress(noise))
        self.refused(f"module packed does not fit 01/02: it needs {size} bytes compressed, and there are "
                     f"{len(P.lzss_compress(PACKED)) + 64}", packed=noise)

    def test_a_module_that_does_not_fit_stops_the_others(self):
        self.refused("module packed", raw=edited(RAW, 1), packed=PACKED + b"x")

    def test_bytes_the_game_cannot_read_compressed_are_refused(self):
        place = P.Place("01/02", 0, 100, True, b"ABCDEFGHI")
        with self.assertRaisesRegex(ValueError, "module packed: the game cannot read these bytes compressed"):
            P.pack("packed", place, P.lzss_compress(place.data), place.data)

    def test_input_is_never_the_output(self):
        link, hard, cue = self.dir / "link.bin", self.dir / "hard.bin", self.dir / "input.cue"
        link.symlink_to(self.image)
        os.link(self.image, hard)
        cue.write_text('FILE "disc.bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n')
        data = edited(RAW, 1)
        for out in (self.image, link, hard, self.dir / "." / "disc.bin"):
            for image in (self.image, cue):
                for force in (False, True):
                    with self.subTest(out=out, image=image, force=force):
                        self.refused("never written to", raw=data, image=image, out=out, force=force)
        # the .cue beside the output is the one read
        self.refused("input.cue is one of the files read", raw=data, image=cue, out=self.dir / "input.bin", force=True)
        self.refused("one of the files read", raw=data, out=self.dir / "raw.module", force=True)

    def test_existing_output_is_refused(self):
        data = edited(RAW, 1)
        for name in ("new.bin", "new.cue"):
            with self.subTest(name):
                path = self.dir / name
                path.write_text("mine")
                self.refused(f"{name} exists already", raw=data)
                self.rebuild(raw=data, force=True)
                self.check_changes({(1, 1)})
                self.out.unlink()
                self.out.with_suffix(".cue").unlink()

    def test_output_name(self):
        self.refused("--out names the new .bin", raw=RAW, out=self.dir / "new.cue")
        (self.dir / "folder").mkdir()
        with self.assertRaisesRegex(ValueError, "is a directory"):
            self.rebuild(raw=RAW, out=self.dir / "folder", force=True)

    def test_form_2_sector_is_refused(self):
        with V.Image(self.image) as disc:
            lba = disc.files[(1, 1)][1] + 1
        for at in (18, 22):
            whole = bytearray(self.original)
            whole[lba * RAW_SECTOR + at] |= 0x20
            self.image.write_bytes(whole)
            self.refused(f"sector {lba} is not Mode 2 Form 1", raw=edited(RAW, 10))
        self.image.write_bytes(self.original)

    def test_other_discs_are_refused(self):
        self.refused("jp release is not supported", raw=RAW, version="jp")
        for disc, boot, message in ((1, "SLPS_011.60", "not the us release's disc"), (2, "SLUS_006.69", "Disc 2 is not supported")):
            with self.subTest(boot):
                path = make_image(self.dir / f"{boot}.img", {(1, 1): RAW}, boot, disc)
                self.refused(message, raw=RAW, image=path)
        path = self.dir / "noise.img"
        path.write_bytes(bytes(50 * RAW_SECTOR))
        self.refused("no Xenogears disc identity", raw=RAW, image=path)

    def test_unknown_module(self):
        with self.assertRaisesRegex(ValueError, "no module nothing: one of exe, raw"):
            P.rebuild("us", self.image, {"nothing": self.image}, self.out, False, ENTRIES)

    def test_failed_write_leaves_nothing(self):
        module = {"raw": self.module("raw", edited(RAW, 1))}
        before = sorted(self.dir.iterdir())
        for call in ("shutil.copyfileobj", "os.replace"):
            with self.subTest(call):
                with mock.patch(call, side_effect=OSError("disk full")), self.assertRaisesRegex(OSError, "disk full"):
                    P.rebuild("us", self.image, module, self.out, False, ENTRIES)
                self.assertEqual(sorted(self.dir.iterdir()), before)

    def test_a_check_comes_before_the_names(self):
        module, cue, data = self.module("raw", edited(RAW, 1)), self.out.with_suffix(".cue"), edited(RAW, 1)
        for path in (self.out, cue):
            path.write_text(f"my {path.name}")
        before = {path.name: path.read_bytes() for path in self.dir.iterdir()}

        def check(made):
            with V.Image(made) as new:
                self.assertEqual(new.read_file(1, 1), data)
            self.assertEqual([path.read_text() for path in (self.out, cue)], ["my new.bin", "my new.cue"])
            raise ValueError("not this one")

        with self.assertRaisesRegex(ValueError, "not this one"):
            P.rebuild("us", self.image, {"raw": module}, self.out, True, ENTRIES, check)
        self.assertEqual({path.name: path.read_bytes() for path in self.dir.iterdir()}, before)
        P.rebuild("us", self.image, {"raw": module}, self.out, True, ENTRIES, lambda made: None)
        self.check_changes({(1, 1)})

    def test_a_cue_that_cannot_be_named_leaves_what_was_there(self):
        module, cue = {"raw": self.module("raw", edited(RAW, 1))}, self.out.with_suffix(".cue")
        rename = os.replace

        def fail_for_the_cue(source, target):
            if Path(target) == cue:
                raise OSError("no name for the .cue")
            rename(source, target)

        for there in ((), (self.out,), (cue,), (self.out, cue)):
            with self.subTest(there=[path.name for path in there]):
                for path in there:
                    path.write_text(f"my {path.name}")
                before = {path.name: path.read_bytes() for path in self.dir.iterdir()}
                with mock.patch("os.replace", side_effect=fail_for_the_cue), self.assertRaisesRegex(OSError, "no name"):
                    P.rebuild("us", self.image, module, self.out, True, ENTRIES)
                self.assertEqual({path.name: path.read_bytes() for path in self.dir.iterdir()}, before)
                P.rebuild("us", self.image, module, self.out, True, ENTRIES)
                self.check_changes({(1, 1)})
                self.assertEqual({path.name for path in self.dir.iterdir()}, {*before, "new.bin", "new.cue"})
                self.out.unlink()
                cue.unlink()

    def test_an_interruption_among_the_renames_leaves_a_matching_pair(self):
        """An exception just before or just after each rename and the removal of the file set aside: both files are what
        they were, or both are new."""
        module, cue = {"raw": self.module("raw", edited(RAW, 1))}, self.out.with_suffix(".cue")
        known = {path.read_bytes(): path.name for path in self.dir.iterdir()}
        P.rebuild("us", self.image, module, self.out, True, ENTRIES)
        known |= {path.read_bytes(): f"the new {path.suffix}" for path in (self.out, cue)}
        rename, remove = os.replace, Path.unlink

        def run(there: tuple, at: int | None = None, after: bool = False, error: type = KeyboardInterrupt):
            """The steps of a run over the files `there`, and what the folder holds then. at: the step that raises."""
            for path in (self.out, cue):
                path.unlink(missing_ok=True)
                if path in there:
                    path.write_text(f"my {path.name}")
                    known[path.read_bytes()] = f"my {path.suffix}"
            steps = []

            def step(name, work, *args, **kw):
                steps.append(name)
                if len(steps) - 1 != at:
                    return work(*args, **kw)
                if after:
                    work(*args, **kw)
                raise error("stop")

            def unlink(path, **kw):
                return step("remove", remove, path, **kw) if path.suffix == ".old" else remove(path, **kw)

            with mock.patch("os.replace", lambda *args: step(Path(args[1]).suffix, rename, *args)), \
                    mock.patch.object(Path, "unlink", unlink), \
                    contextlib.nullcontext() if at is None else self.assertRaisesRegex(error, "stop"):
                P.rebuild("us", self.image, module, self.out, True, ENTRIES)
            return steps, {path.name: known.get(path.read_bytes(), "something else") for path in self.dir.iterdir()}

        inputs = {"disc.bin": "disc.bin", "raw.module": "raw.module"}
        new = {**inputs, "new.bin": "the new .bin", "new.cue": "the new .cue"}
        for there in ((), (self.out,), (cue,), (self.out, cue)):
            steps, found = run(there)
            self.assertEqual(steps, [".old"] * (self.out in there) + [".bin", ".cue", "remove"])
            self.assertEqual(found, new)
            before = {**inputs, **{path.name: f"my {path.suffix}" for path in there}}
            for at, name in enumerate(steps):
                for after in (False, True):
                    for error in (KeyboardInterrupt, OSError):
                        with self.subTest(there=[path.name for path in there], step=name, after=after, error=error.__name__):
                            named = at > steps.index(".cue") or name == ".cue" and after
                            self.assertEqual(run(there, at, after, error)[1], new if named else before)

    def test_a_cue_that_is_gone_before_its_name_leaves_what_was_there(self):
        """Its temporary file is not there, as after its rename; but it never had its name."""
        module = {"raw": self.module("raw", edited(RAW, 1))}
        self.out.write_text("my new.bin")
        before = {path.name: path.read_bytes() for path in self.dir.iterdir()}
        with self.assertRaises(FileNotFoundError):
            P.rebuild("us", self.image, module, self.out, True, ENTRIES,
                      lambda made: next(self.dir.glob(".new.cue.*.part")).unlink())
        self.assertEqual({path.name: path.read_bytes() for path in self.dir.iterdir()}, before)

    def run_main(self, *argv) -> tuple[int, str, str]:
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            status = P.main([str(a) for a in argv])
        return status, out.getvalue(), err.getvalue()

    def test_command(self):
        module = self.module("main", edited(EXE, 9))
        argv = ["us", "--image", self.image, "--module", f"main={module}", "--out", self.out]
        status, out, err = self.run_main(*argv)
        self.assertEqual((status, err), (0, ""))
        self.assertIn("main SLUS_006.64: 4096 bytes, 1 sectors written", out)
        self.check_changes({(0, 2)}, {"SLUS_006.64"})
        status, out, err = self.run_main(*argv)
        self.assertEqual((status, out), (1, ""))
        self.assertRegex(err, r"^ps1_image: .*new\.bin exists already \(--force replaces it\)\n$")
        self.assertEqual(self.run_main(*argv, "--force")[0], 0)
        with self.assertRaises(SystemExit):
            self.run_main(*argv, "--module", f"main={module}")


# --- the release ---------------------------------------------------------------------------------------------

@unittest.skipUnless(US_IMAGE.is_file(), f"needs the US release's Disc 1 ({US_IMAGE.relative_to(ROOT)})")
class DiscTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.disc = cls.enterClassContext(V.Image(US_IMAGE))
        cls.entries = {e["name"]: e for e in P.manifest("us")["files"]}
        cls.places = {name: P.places(cls.disc, entry) for name, entry in cls.entries.items()}

    def test_places(self):
        where = {name: len(found) for name, found in self.places.items() if len(found) > 1}
        self.assertEqual(where, {"menu": 5, "field_mecha": 3, "video_player": 2, "battle_fx_circle_warp": 27})
        self.assertEqual([p.packed for p in self.places["menu"]], [True, False, False, False, True])

    def test_codes_are_the_discs_own(self):
        checked = 0
        for name, found in self.places.items():
            for place in found:
                for lba in range(place.lba, place.lba + (place.size + USER_SIZE - 1) // USER_SIZE):
                    raw = self.disc.raw(lba)
                    self.assertEqual(P.form1_codes(raw), raw[2072:], f"{name} {place.where}: sector {lba}")
                    checked += 1
        self.assertGreater(checked, 1000)

    def test_compressed_modules_fit_and_read_back(self):
        packed = {name: found[0] for name, found in self.places.items() if found[0].packed}
        self.assertEqual(set(packed), {name for name, e in self.entries.items() if e.get("lzss")})
        for name, place in packed.items():
            with self.subTest(name):
                stream = P.lzss_compress(place.data)
                self.assertLessEqual(len(stream), place.size)
                self.assertEqual(lzss_decompress(stream), place.data)
                self.assertEqual(P.game_decompress(stream), place.data)

    def test_the_plan_for_unchanged_modules_is_empty(self):
        modules = {name: found[0].data for name, found in self.places.items()}
        self.assertEqual(P.plan(self.disc, self.entries, modules)[0], {})

    def test_a_changed_module_changes_only_its_places(self):
        """The plan alone, for a module with copies in both forms: no image is written."""
        module = edited(self.places["menu"][0].data, 0x1000)
        sectors, _ = P.plan(self.disc, self.entries, {"menu": module})
        left = set(sectors)
        for place in self.places["menu"]:
            lbas = range(place.lba, place.lba + (place.size + USER_SIZE - 1) // USER_SIZE)
            stored = b"".join(sectors.get(lba, self.disc.raw(lba))[24:2072] for lba in lbas)
            self.assertEqual(P.game_decompress(stored) if place.packed else stored[:place.size], module)
            if not place.packed:
                self.assertEqual(left & set(lbas), {place.lba + 0x1000 // USER_SIZE})
            left -= set(lbas)
        self.assertEqual(left, set())
        for lba, raw in sectors.items():
            self.assertEqual(raw[:24], self.disc.raw(lba)[:24])
            self.assertTrue(sound(raw))


if __name__ == "__main__":
    unittest.main()
