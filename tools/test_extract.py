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
from xenofs import RAW_SECTOR, USER_OFFSET, Disc


class DiscReadTests(unittest.TestCase):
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
                    with self.assertRaises(ValueError):
                        disc.read(0, 2049)
                    with self.assertRaises(ValueError):
                        disc.read(1, 1)
                    sector.assert_not_called()


class ExtractCliTests(unittest.TestCase):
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

    def make_root(self, image_sha256, files=()):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        (root / "config" / "fake").mkdir(parents=True)
        manifest = {"image": "img.bin", "image_sha256": image_sha256, "files": list(files)}
        (root / "config" / "fake" / "disc.yaml").write_text(yaml.safe_dump(manifest))
        (root / "img.bin").write_bytes(self.IMAGE_BYTES)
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
