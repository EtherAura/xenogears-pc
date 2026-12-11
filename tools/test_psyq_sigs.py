#!/usr/bin/env python3
"""Exercise psyq_sigs with a synthetic module and signature checkout."""

import io
import json
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest.mock import patch

import psyq_sigs


class PsyqSigsTest(unittest.TestCase):
    def setUp(self):
        temp = self.enterContext(tempfile.TemporaryDirectory(dir=psyq_sigs.ROOT))
        root = Path(temp)
        self.sigs = root / "signatures"
        self.sdk = self.sigs / "470"
        self.library = self.sdk / "libdemo.json"
        self.enterContext(patch.object(psyq_sigs, "ROOT", root))
        self.enterContext(patch.object(psyq_sigs, "SIGS", self.sigs))

        manifest = root / "config" / "us" / "disc.yaml"
        manifest.parent.mkdir(parents=True)
        manifest.write_text("files:\n  - {name: demo, vram: 0x80010000}\n")
        self.image = root / "disc" / "us" / "demo.bin"
        self.image.parent.mkdir(parents=True)
        self.pattern = bytes(range(24))
        self.image.write_bytes(b"\xff" * 4 + self.pattern)

    def write_library(self, records):
        self.sdk.mkdir(parents=True, exist_ok=True)
        self.library.write_text(json.dumps(records))

    def write_signature(self):
        self.write_library([{
            "name": "DEMO.OBJ",
            "sig": self.pattern.hex(" "),
            "labels": [{"offset": 0, "name": "demo_entry"}],
        }])

    def run_scanner(self, *flags):
        self.stdout = io.StringIO()
        self.stderr = io.StringIO()
        argv = ["psyq_sigs.py", "us", "demo", *flags]
        with patch.object(sys, "argv", argv), redirect_stdout(self.stdout), redirect_stderr(self.stderr):
            try:
                return psyq_sigs.main()
            except SystemExit as failure:
                if not isinstance(failure.code, str):
                    return failure.code
                print(failure.code, file=sys.stderr)
                return 1

    def assert_signature_failure(self, message):
        for flags in ((), ("--symbols",)):
            with self.subTest(flags=flags):
                self.assertNotEqual(self.run_scanner(*flags), 0)
                self.assertEqual(self.stdout.getvalue(), "")
                diagnostic = self.stderr.getvalue()
                self.assertEqual(len(diagnostic.splitlines()), 1)
                self.assertIn(message, diagnostic)
                self.assertIn("tools/setup.sh", diagnostic)

    def test_missing_signature_directory(self):
        self.assert_signature_failure("Missing PSY-Q signature directory")

    def test_no_numeric_sdk_directory(self):
        (self.sigs / "notes").mkdir(parents=True)
        self.assert_signature_failure("No numeric SDK directories")

    def test_sdk_without_library_json(self):
        self.sdk.mkdir(parents=True)
        self.assert_signature_failure(f"No library JSON files in SDK directory {self.sdk}")

    def test_empty_sdk_alongside_populated_sdk(self):
        self.write_signature()
        empty_sdk = self.sigs / "480"
        empty_sdk.mkdir()
        self.assert_signature_failure(f"No library JSON files in SDK directory {empty_sdk}")

    def test_empty_library(self):
        self.write_library([])
        self.assert_signature_failure("No nonblank signature records")

    def test_blank_signatures(self):
        self.write_library([{}, {"sig": ""}, {"sig": " \t\n"}])
        self.assert_signature_failure("No nonblank signature records")

    def test_missing_image(self):
        self.write_signature()
        self.image.unlink()
        for flags in ((), ("--symbols",)):
            with self.subTest(flags=flags):
                with self.assertRaises(FileNotFoundError) as failure:
                    self.run_scanner(*flags)
                self.assertEqual(failure.exception.filename, str(self.image))
                self.assertEqual(self.stdout.getvalue(), "")

    def test_malformed_json(self):
        self.write_signature()
        (self.sdk / "libinvalid.json").write_text("[")
        for flags in ((), ("--symbols",)):
            with self.subTest(flags=flags):
                with self.assertRaises(json.JSONDecodeError):
                    self.run_scanner(*flags)
                self.assertEqual(self.stdout.getvalue(), "")

    def assert_success(self, report, symbols):
        for flags, expected in (((), report), (("--symbols",), symbols)):
            with self.subTest(flags=flags):
                self.assertEqual(self.run_scanner(*flags), 0)
                self.assertEqual(self.stdout.getvalue(), expected)
                self.assertEqual(self.stderr.getvalue(), "")

    def test_populated_checkout_with_hit(self):
        self.write_signature()
        self.assert_success(
            "address    end        library        object         SDK versions\n"
            "0x80010004 0x8001001c libdemo        DEMO.OBJ       470\n"
            "\n1 objects, 24 bytes, 1 symbols\n"
            "\nBytes matched per library and SDK version (best first):\n"
            "  libdemo            24 bytes: 470\n",
            "demo_entry = 0x80010004; // type:func\n",
        )

    def test_populated_checkout_with_zero_hits(self):
        self.write_signature()
        self.image.write_bytes(b"\xff" * 28)
        self.assert_success(
            "address    end        library        object         SDK versions\n"
            "\n0 objects, 0 bytes, 0 symbols\n"
            "\nBytes matched per library and SDK version (best first):\n",
            "",
        )


if __name__ == "__main__":
    unittest.main()
