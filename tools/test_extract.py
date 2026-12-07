#!/usr/bin/env python3
"""Host coverage for extractor CLI validation."""

import hashlib
import io
import sys
import tempfile
import unittest
from contextlib import redirect_stderr
from pathlib import Path
from unittest.mock import call, patch

import yaml

import extract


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

    def make_root(self, image_sha256):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        (root / "config" / "fake").mkdir(parents=True)
        manifest = {"image": "img.bin", "image_sha256": image_sha256, "files": []}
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


if __name__ == "__main__":
    unittest.main()
