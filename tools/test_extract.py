#!/usr/bin/env python3
"""Host coverage for extractor CLI validation and disc reads."""

import hashlib
import io
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import call, patch

import yaml

import extract
from xenofs import DIR_INDEX_LBA, RAW_SECTOR, TABLE_LBA, USER_OFFSET, Disc, lzss_decompress


class IsoDiscTestCase(unittest.TestCase):
    @staticmethod
    def iso_record(name, lba, size, flags=0):
        entry = bytearray(33 + len(name))
        if len(entry) % 2:
            entry.append(0)
        entry[0] = len(entry)
        entry[2:10] = lba.to_bytes(4, "little") + lba.to_bytes(4, "big")
        entry[10:18] = size.to_bytes(4, "little") + size.to_bytes(4, "big")
        entry[25] = flags
        entry[32] = len(name)
        entry[33:33 + len(name)] = name
        return entry

    def iso_image(self, directory):
        raw = bytearray(22 * RAW_SECTOR)
        raw[15::RAW_SECTOR] = b"\x02" * 22  # Mode 2 headers.

        def sector(lba):
            offset = lba * RAW_SECTOR + USER_OFFSET
            return memoryview(raw)[offset:offset + 2048]

        root = self.iso_record(b"\x00", 18, len(directory), flags=2)
        sector(16)[:7] = b"\x01CD001\x01"
        sector(16)[156:156 + len(root)] = root
        for pos in range(0, len(directory), 2048):
            chunk = directory[pos:pos + 2048]
            sector(18 + pos // 2048)[:len(chunk)] = chunk
        sector(20)[:] = b"A" * 2048
        sector(21)[:2] = b"B!"  # The sentinel is just beyond the declared extent.
        return raw


class DiscReadTests(IsoDiscTestCase):
    def test_one_sector_extent(self):
        payload = bytes(range(256)) * 8
        raw = bytearray(RAW_SECTOR)
        raw[USER_OFFSET:USER_OFFSET + len(payload)] = payload

        with tempfile.TemporaryDirectory() as tmp:
            image = Path(tmp) / "one-sector.bin"
            image.write_bytes(raw)
            with Disc(image) as disc:
                self.assertEqual(disc.read(0, 2048), payload)
                self.assertEqual(disc.read(0, 0), b"")
                with patch.object(disc, "sector", wraps=disc.sector) as sector:
                    for lba, size in [(-1, 1), (-1, 0), (0, -1), (0, 2049), (1, 1)]:
                        with self.subTest(lba=lba, size=size), self.assertRaises(ValueError):
                            disc.read(lba, size)
                    sector.assert_not_called()
                for lba in (-1, 1):
                    with self.subTest(lba=lba), self.assertRaises(ValueError):
                        disc.sector(lba)
                for name in ("table", "dir_index"):
                    with self.subTest(metadata=name), self.assertRaises(ValueError):
                        getattr(disc, name)

    def test_last_sector_bounds(self):
        payloads = (b"A" * 2048, b"B" * 2048, b"X" * 2048)
        sector_count = len(payloads)
        last = sector_count - 1
        raw = bytearray(sector_count * RAW_SECTOR)
        raw[15::RAW_SECTOR] = b"\x02" * sector_count  # Mode 2 headers.
        for lba, payload in enumerate(payloads):
            start = lba * RAW_SECTOR + USER_OFFSET
            raw[start:start + len(payload)] = payload

        with tempfile.TemporaryDirectory() as tmp:
            image = Path(tmp) / "three-sectors.bin"
            image.write_bytes(raw)
            with Disc(image) as disc:
                self.assertEqual(disc.sector(last), payloads[-1])
                self.assertEqual(disc.read(last, 2048), payloads[-1])
                self.assertEqual(disc.read(last - 1, 4096), payloads[-2] + payloads[-1])
                self.assertEqual(disc.read(0, 0), b"")

                for lba in (-1, sector_count):
                    with self.subTest(lba=lba), self.assertRaises(ValueError):
                        disc.sector(lba)
                for lba, size in [(-1, 1), (-1, 0), (0, -1), (sector_count, 1), (last, 2049)]:
                    with self.subTest(lba=lba, size=size):
                        with patch.object(disc, "sector", wraps=disc.sector) as sector:
                            with self.assertRaises(ValueError):
                                disc.read(lba, size)
                            sector.assert_not_called()

    def test_truncated_table_on_25_sector_image(self):
        raw = bytearray(25 * RAW_SECTOR)
        raw[15::RAW_SECTOR] = b"\x02" * 25  # Mode 2 headers.
        # The image ends after the first sector of the file table.
        payload = b"sector24" * 256
        start = TABLE_LBA * RAW_SECTOR + USER_OFFSET
        raw[start:start + len(payload)] = payload

        with tempfile.TemporaryDirectory() as tmp:
            image = Path(tmp) / "truncated-table.bin"
            image.write_bytes(raw)
            with Disc(image) as disc:
                for attempt in (1, 2):
                    with self.subTest(attempt=attempt):
                        with self.assertRaises(ValueError):
                            _ = disc.table
                        self.assertIsNone(disc._table)
                with self.assertRaises(ValueError):
                    _ = disc.dir_index
                self.assertIsNone(disc._dir_index)

                for lba in (-1, 25):
                    with self.subTest(lba=lba), self.assertRaises(ValueError):
                        disc.sector(lba)
                for lba, size in [(-1, 1), (0, -1), (24, 2049)]:
                    with self.subTest(lba=lba, size=size), self.assertRaises(ValueError):
                        disc.read(lba, size)

                self.assertEqual(disc.read(0, 0), b"")
                self.assertEqual(disc.sector(24), payload)
                self.assertEqual(disc.read(24, 2048), payload)

    def iso_disc(self, directory):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        image = Path(tmp.name) / "iso.bin"
        image.write_bytes(self.iso_image(directory))
        return Disc(image)

    def test_iso_read_across_directory_padding_and_raw_sectors(self):
        root = self.iso_record(b"\x00", 18, 4096, flags=2)
        boot = self.iso_record(b"BOOT.EXE;1", 20, 2049)
        with self.iso_disc(root.ljust(2048, b"\x00") + boot.ljust(2048, b"\x00")) as disc:
            self.assertEqual(disc.iso_find("boot.exe"), (20, 2049))
            self.assertEqual(disc.iso_read("boot.exe"), b"A" * 2048 + b"B")

    def test_iso_find_short_header(self):
        record = bytearray(32)
        record[0] = len(record)
        with self.iso_disc(record) as disc, self.assertRaises(ValueError):
            disc.iso_find("boot.exe")

    def test_iso_find_truncated_header(self):
        record = self.iso_record(b"B.EXE", 20, 99)
        with self.iso_disc(record[:32]) as disc, self.assertRaises(ValueError):
            disc.iso_find("B.EXE")

    def test_iso_find_fabricated_name(self):
        record = self.iso_record(b"B.EXE", 20, 99)
        record[0] = 34  # Only the B belongs to this record.
        with self.iso_disc(record.ljust(2048, b"\0")) as disc, self.assertRaises(ValueError):
            disc.iso_find("B.EXE")

    def test_iso_find_name_past_record(self):
        boot = self.iso_record(b"BOOT.EXE;1", 20, 2049)
        boot[0] = 42  # The last name byte lies outside the declared record.
        with self.iso_disc(boot) as disc, self.assertRaises(ValueError):
            disc.iso_find("boot.exe")

    def test_iso_find_record_crosses_sector(self):
        prefix = self.iso_record(b"A", 20, 1) * 59  # 2006 bytes leave 42 in the sector.
        boot = self.iso_record(b"BOOT.EXE;1", 20, 2049)
        with self.iso_disc(prefix + boot) as disc, self.assertRaises(ValueError):
            disc.iso_find("boot.exe")

    def test_iso_find_record_past_root_extent(self):
        boot = self.iso_record(b"BOOT.EXE;1", 20, 2049)
        with self.iso_disc(boot[:-1]) as disc, self.assertRaises(ValueError):
            disc.iso_find("boot.exe")

    def test_entry_index_bounds(self):
        disc = Disc.__new__(Disc)
        disc._dir_index = [1, 0, -1, 3]
        disc._table = [(41, 10), (42, 20), (43, 30)]

        self.assertEqual(disc.entry_index(0, 1), 0)
        self.assertEqual(disc.entry(0, 1), (41, 10))
        self.assertEqual(disc.entry(3, 1), (43, 30))

        for directory, file in [
            (1, 1), (0, 0),  # Both would wrap to the last entry via index -1.
            (1, 2), (2, 3),  # Nonpositive bases even when the sum lands in range.
            (3, 0), (3, -1),  # Nonpositive files with an in-range sum.
            (-1, 1), (4, 1),  # Outside the directory index.
            (3, 2),  # One past the last table entry.
        ]:
            with self.subTest(directory=directory, file=file), self.assertRaises(ValueError):
                disc.entry_index(directory, file)

    def test_entry_index_directory_slots(self):
        disc = Disc.__new__(Disc)
        disc._dir_index = [0xFFFF] * 59 + [2, 1, 1]  # Slot 60 holds the disc number.
        # Even the unused base would land in range without an explicit check.
        disc._table = [(41, 10)] * 0xFFFF

        self.assertEqual(disc.entry_index(59, 1), 1)
        for directory in (0, 60, 61):
            with self.subTest(directory=directory), self.assertRaises(ValueError):
                disc.entry_index(directory, 1)

    def test_directory_slots_on_raw_image(self):
        raw = bytearray((DIR_INDEX_LBA + 1) * RAW_SECTOR)
        entry_count = (DIR_INDEX_LBA - TABLE_LBA) * 2048 // 7
        dirs = DIR_INDEX_LBA * RAW_SECTOR + USER_OFFSET
        # Directory 1 stays empty. Word 60 holds the disc number.
        for slot, base in [(0, 1), (2, 65535), (59, entry_count), (60, 1)]:
            offset = dirs + 2 * slot
            raw[offset:offset + 2] = base.to_bytes(2, "little")

        for index, lba, size in [(0, 8, 12), (entry_count - 1, 9, 34)]:
            sector, offset = divmod(index * 7, 2048)
            start = (TABLE_LBA + sector) * RAW_SECTOR + USER_OFFSET + offset
            raw[start:start + 7] = lba.to_bytes(3, "little") + size.to_bytes(4, "little")

        with tempfile.TemporaryDirectory() as tmp:
            image = Path(tmp) / "directory-slots.bin"
            image.write_bytes(raw)
            with Disc(image) as disc:
                self.assertEqual(disc.entry_index(0, 1), 0)
                self.assertEqual(disc.entry(0, 1), (8, 12))
                self.assertEqual(disc.entry_index(59, 1), entry_count - 1)
                self.assertEqual(disc.entry(59, 1), (9, 34))
                for directory, file in [
                    (-1, 1), (60, 1), (1, 1), (2, 1), (0, 0), (0, entry_count + 1),
                ]:
                    lookup = rf"directory {directory}\b.*file {file}\b"
                    with self.subTest(directory=directory, file=file), self.assertRaisesRegex(ValueError, lookup):
                        disc.entry_index(directory, file)

    def test_nonregular_entry_across_table_sectors(self):
        raw = bytearray((DIR_INDEX_LBA + 1) * RAW_SECTOR)
        # Entry 292 starts at 292 * 7 = 2044, splitting its signed size across payloads.
        first = TABLE_LBA * RAW_SECTOR + USER_OFFSET
        second = first + RAW_SECTOR
        raw[first + 2044:first + 2048] = bytes.fromhex("563412ff")
        raw[second:second + 3] = bytes.fromhex("ffffff")
        directory = 3
        base = DIR_INDEX_LBA * RAW_SECTOR + USER_OFFSET + 2 * directory
        raw[base:base + 2] = (292).to_bytes(2, "little")

        with tempfile.TemporaryDirectory() as tmp:
            image = Path(tmp) / "split-entry.bin"
            image.write_bytes(raw)
            with Disc(image) as disc:
                self.assertEqual(disc.entry_index(directory, 2), 292)
                self.assertEqual(disc.entry(directory, 2), (0x123456, -1))
                with self.assertRaisesRegex(ValueError, "not a regular file"):
                    disc.read_file(directory, 2)


class LzssDecompressTests(unittest.TestCase):
    def test_distance_one_repeats_literal(self):
        self.assertEqual(lzss_decompress(bytes.fromhex("04000000 02 41 0100")), b"AAAA")

    def test_distance_exceeds_decoded_size(self):
        with self.assertRaisesRegex(ValueError, r"offset 6\b"):
            lzss_decompress(bytes.fromhex("04000000 02 41 0200"))

    def test_distance_three_after_two_literals(self):
        with self.assertRaises(ValueError):
            lzss_decompress(bytes.fromhex("05000000 04 4142 0300"))

    def test_zero_distance(self):
        with self.assertRaisesRegex(ValueError, r"offset 6\b"):
            lzss_decompress(bytes.fromhex("04000000 02 41 0000"))

    def test_zero_distance_before_any_output(self):
        with self.assertRaises(ValueError):
            lzss_decompress(bytes.fromhex("03000000 01 0000"))

    def test_truncated_back_reference(self):
        for ref in (b"", b"\x01"):
            with self.subTest(ref=ref), self.assertRaisesRegex(ValueError, r"offset 6\b"):
                lzss_decompress(bytes.fromhex("04000000 02 41") + ref)

    def test_first_back_reference_truncated_after_one_byte(self):
        with self.assertRaises(ValueError):
            lzss_decompress(bytes.fromhex("03000000 01 01"))

    def test_overlapping_copy(self):
        stream = bytes.fromhex("08000000 04 4142 0230")
        self.assertEqual(lzss_decompress(stream), b"ABABABAB")


class ExtractCliTests(IsoDiscTestCase):
    def test_default_discovery_continues_after_region_failure(self):
        manifests = [
            Path("config/fake-a/disc.yaml"),
            Path("config/fake-b/disc.yaml"),
        ]
        results = {"fake-a": False, "fake-b": True}

        with (
            patch.object(sys, "argv", ["extract.py"]),
            patch.object(Path, "glob", return_value=iter(manifests)),
            patch.object(
                extract, "extract_version", side_effect=lambda version, image, check: results[version]
            ) as extract_version,
        ):
            result = extract.main()

        self.assertEqual(result, 1)
        self.assertCountEqual(
            extract_version.call_args_list,
            [call("fake-a", None, False), call("fake-b", None, False)],
        )

    def test_missing_iso_boot_file_continues_to_next_region(self):
        payload = b"synthetic boot executable\x00\x01"
        stderr = io.StringIO()
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "img.bin").write_bytes(bytes(RAW_SECTOR))
            for version, iso in [("fake-a", "MISSING.EXE"), ("fake-b", "BOOT.EXE")]:
                config = root / "config" / version
                config.mkdir(parents=True)
                entry = {"name": "main", "iso": iso, "sha1": hashlib.sha1(payload).hexdigest()}
                manifest = {"image": "img.bin", "files": [entry]}
                (config / "disc.yaml").write_text(yaml.safe_dump(manifest))

            with (
                patch.object(sys, "argv", ["extract.py"]),
                patch.object(extract, "ROOT", root),
                patch.object(
                    Disc, "iso_read", side_effect=[FileNotFoundError("MISSING.EXE"), payload]
                ) as iso_read,
                redirect_stderr(stderr),
                redirect_stdout(io.StringIO()),
            ):
                result = extract.main()

            self.assertEqual(result, 1)
            self.assertEqual(iso_read.call_args_list, [call("MISSING.EXE"), call("BOOT.EXE")])
            self.assertIn("[fake-a] ISO file not found: MISSING.EXE", stderr.getvalue())
            self.assertFalse((root / "disc" / "fake-a" / "main.exe").exists())
            self.assertEqual((root / "disc" / "fake-b" / "main.exe").read_bytes(), payload)

    def test_out_of_bounds_iso_boot_extent_continues_to_next_region(self):
        payload = b"A" * 2048 + b"B"
        stderr = io.StringIO()
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            # The image ends at sector 21, so only the second boot extent fits.
            for version, lba in [("fake-a", 22), ("fake-b", 20)]:
                boot = self.iso_record(b"BOOT.EXE;1", lba, len(payload))
                image = root / f"{version}.bin"
                image.write_bytes(self.iso_image(boot))
                config = root / "config" / version
                config.mkdir(parents=True)
                entry = {"name": "main", "iso": "BOOT.EXE", "sha1": hashlib.sha1(payload).hexdigest()}
                manifest = {"image": image.name, "files": [entry]}
                (config / "disc.yaml").write_text(yaml.safe_dump(manifest))

            with (
                patch.object(sys, "argv", ["extract.py"]),
                patch.object(extract, "ROOT", root),
                redirect_stderr(stderr),
                redirect_stdout(io.StringIO()),
            ):
                result = extract.main()

            self.assertEqual(result, 1)
            self.assertIn("[fake-a]", stderr.getvalue())
            self.assertIn("BOOT.EXE", stderr.getvalue())
            self.assertIn("exceeds disc image", stderr.getvalue())
            self.assertNotIn("Traceback", stderr.getvalue())
            self.assertFalse((root / "disc" / "fake-a" / "main.exe").exists())
            self.assertEqual((root / "disc" / "fake-b" / "main.exe").read_bytes(), payload)

    def test_image_override_requires_one_discovered_version(self):
        manifests = [
            Path("config/fake-a/disc.yaml"),
            Path("config/fake-b/disc.yaml"),
        ]
        stderr = io.StringIO()

        with (
            patch.object(sys, "argv", ["extract.py", "--image", "fake.img"]),
            patch.object(Path, "glob", return_value=iter(manifests)),
            patch.object(extract, "extract_version") as extract_version,
            redirect_stderr(stderr),
            self.assertRaises(SystemExit) as raised,
        ):
            extract.main()

        self.assertEqual(raised.exception.code, 2)
        self.assertIn("--image needs exactly one version", stderr.getvalue())
        extract_version.assert_not_called()

    def test_image_override_with_explicit_us_version(self):
        manifests = [Path("config/us/disc.yaml"), Path("config/jp/disc.yaml")]
        argv = ["extract.py", "us", "--image", "synthetic-us.img"]

        with (
            patch.object(sys, "argv", argv),
            patch.object(Path, "glob", return_value=iter(manifests)) as discover,
            patch.object(extract, "extract_version", return_value=True) as extract_version,
        ):
            result = extract.main()

        self.assertEqual(result, 0)
        discover.assert_not_called()
        extract_version.assert_called_once_with("us", Path("synthetic-us.img"), False)


class ExtractImageCheckTests(unittest.TestCase):
    IMAGE_BYTES = b"synthetic test image\x00\x01\x02" * 64

    def make_root(self, image_sha256, files=(), *, image_bytes=IMAGE_BYTES):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        (root / "config" / "fake").mkdir(parents=True)
        manifest = {"image": "img.bin", "image_sha256": image_sha256, "files": list(files)}
        (root / "config" / "fake" / "disc.yaml").write_text(yaml.safe_dump(manifest))
        (root / "img.bin").write_bytes(image_bytes)
        return root

    def test_check_image_mismatch_fails_before_output_or_disc(self):
        wrong = hashlib.sha256(b"different synthetic bytes").hexdigest()
        self.assertNotEqual(wrong, hashlib.sha256(self.IMAGE_BYTES).hexdigest())
        root = self.make_root(wrong)
        stderr = io.StringIO()

        with (
            patch.object(extract, "ROOT", root),
            patch.object(extract, "Disc") as disc,
            redirect_stderr(stderr),
        ):
            result = extract.extract_version("fake", None, True)

        self.assertIs(result, False)
        self.assertIn("image sha256 mismatch", stderr.getvalue())
        disc.assert_not_called()
        self.assertFalse((root / "disc" / "fake").exists())

    def test_check_image_match_extracts(self):
        root = self.make_root(hashlib.sha256(self.IMAGE_BYTES).hexdigest())
        stderr = io.StringIO()

        with (
            patch.object(extract, "ROOT", root),
            patch.object(extract, "Disc") as disc,
            redirect_stderr(stderr),
        ):
            result = extract.extract_version("fake", None, True)

        self.assertIs(result, True)
        self.assertNotIn("image sha256 mismatch", stderr.getvalue())
        disc.assert_called_once_with(root / "img.bin")
        self.assertTrue((root / "disc" / "fake").is_dir())

    def test_lzss_overlay_reads_back_reference_from_sector_padding(self):
        # The table size ends after the two literals. The back-reference is in the padding.
        payload = bytes.fromhex("08000000 04 4142 0230")
        expected = b"ABABABAB"
        overlay_lba = DIR_INDEX_LBA + 1
        raw = bytearray((overlay_lba + 1) * RAW_SECTOR)

        def put_sector(lba, data):
            offset = lba * RAW_SECTOR + USER_OFFSET
            raw[offset:offset + len(data)] = data

        put_sector(DIR_INDEX_LBA, b"\x01\x00")  # Directory 0 starts at table entry 1.
        put_sector(TABLE_LBA, overlay_lba.to_bytes(3, "little") + (7).to_bytes(4, "little"))
        put_sector(overlay_lba, payload)
        entry = {
            "name": "overlay", "dir": 0, "file": 1, "lzss": True,
            "sha1": hashlib.sha1(expected).hexdigest(),
        }
        root = self.make_root(None, [entry], image_bytes=raw)
        with Disc(root / "img.bin") as disc:
            self.assertEqual(disc.read_file(0, 1), payload[:7])

        with patch.object(extract, "ROOT", root), redirect_stdout(io.StringIO()):
            result = extract.extract_version("fake", None, False)

        self.assertIs(result, True)
        self.assertEqual((root / "disc" / "fake" / "overlay.bin").read_bytes(), expected)

    # Invented per-file contents, keyed by (dir, file) as read_file receives them.
    FILE_BYTES = {
        (1, 2): b"synthetic entry alpha\x10\x20" * 8,
        (3, 4): b"synthetic entry beta\x30\x40" * 8,
    }

    def run_two_entries(self, sha1_a):
        sha1_b = hashlib.sha1(self.FILE_BYTES[(3, 4)]).hexdigest()
        files = [
            {"name": "ENTRYA", "dir": 1, "file": 2, "sha1": sha1_a},
            {"name": "ENTRYB", "dir": 3, "file": 4, "sha1": sha1_b},
        ]
        root = self.make_root(None, files)
        stdout = io.StringIO()

        with (
            patch.object(extract, "ROOT", root),
            patch.object(extract, "Disc") as disc,
            redirect_stdout(stdout),
        ):
            reader = disc.return_value.__enter__.return_value
            reader.read_file.side_effect = lambda d, f, whole_sectors=False: self.FILE_BYTES[(d, f)]
            result = extract.extract_version("fake", None, False)

        self.assertEqual(reader.read_file.call_count, 2)
        lines = stdout.getvalue().splitlines()
        line_a = [line for line in lines if "ENTRYA" in line]
        line_b = [line for line in lines if "ENTRYB" in line]
        self.assertEqual(len(line_a), 1)
        self.assertEqual(len(line_b), 1)
        return result, stdout.getvalue(), line_a[0], line_b[0]

    def test_file_sha1_mismatch_not_masked_by_later_match(self):
        actual_a = hashlib.sha1(self.FILE_BYTES[(1, 2)]).hexdigest()
        wrong_a = hashlib.sha1(b"different synthetic entry").hexdigest()
        self.assertNotEqual(wrong_a, actual_a)

        result, out, line_a, line_b = self.run_two_entries(wrong_a)

        self.assertIs(result, False)
        self.assertIn("MISMATCH " + actual_a, line_a)
        self.assertTrue(line_b.endswith("  ok"), line_b)
        self.assertNotIn("MISMATCH", line_b)

    def test_file_sha1_all_match_passes(self):
        actual_a = hashlib.sha1(self.FILE_BYTES[(1, 2)]).hexdigest()

        result, out, line_a, line_b = self.run_two_entries(actual_a)

        self.assertIs(result, True)
        self.assertNotIn("MISMATCH", out)
        self.assertTrue(line_a.endswith("  ok"), line_a)
        self.assertTrue(line_b.endswith("  ok"), line_b)


if __name__ == "__main__":
    unittest.main()
