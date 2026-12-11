#!/usr/bin/env python3
"""Exercise modsig generation and checking with synthetic regional modules."""

import contextlib
import hashlib
import io
from pathlib import Path
import tempfile
import unittest
from unittest import mock

import modsig


class ModsigTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory(dir=modsig.ROOT)))
        self.out = self.root / "port" / "src" / "system" / "modsig.c"
        self.out.parent.mkdir(parents=True)
        self.enterContext(mock.patch.object(modsig, "ROOT", self.root))
        self.enterContext(mock.patch.object(modsig, "OUT", self.out))
        for ver in ("jp", "us"):
            config = self.root / "config" / ver
            disc = self.root / "disc" / ver
            config.mkdir(parents=True)
            disc.mkdir(parents=True)
            name = f"sample_{ver}"
            data = f"synthetic {ver} code".encode()
            sha1 = hashlib.sha1(data).hexdigest()
            (disc / f"{name}.bin").write_bytes(data)
            (config / "disc.yaml").write_text(
                f"modules:\n  - {{name: {name}, sha1: {sha1}, lba: 0}}\n", encoding="utf-8"
            )
            (config / f"{name}.yaml").write_text(
                "segments:\n  - start: 0\n    subsegments:\n      - [0, c, sample]\n",
                encoding="utf-8",
            )

    def run_modsig(self, *args):
        with mock.patch("sys.argv", ["modsig.py", *args]), contextlib.redirect_stdout(io.StringIO()):
            return modsig.main()

    def test_generate_and_check_nonempty_regions(self):
        self.assertEqual(self.run_modsig(), 0)
        jp, us = self.out.read_text(encoding="utf-8").split("#else")
        self.assertIn('{"sample_jp",', jp)
        self.assertIn('{"sample_us",', us)
        self.assertEqual(self.run_modsig("--check"), 0)

    def test_empty_region_preserves_output_in_both_modes(self):
        sentinel = b"existing output\r\n"
        for ver in ("jp", "us"):
            manifest = self.root / "config" / ver / "disc.yaml"
            original = manifest.read_bytes()
            manifest.write_text("modules: []\n", encoding="utf-8")
            try:
                for args in ((), ("--check",)):
                    with self.subTest(region=ver, mode=args or "generate"):
                        self.out.write_bytes(sentinel)
                        with self.assertRaises(SystemExit) as error:
                            self.run_modsig(*args)
                        self.assertEqual(error.exception.code, f"modsig: config/{ver}/disc.yaml lists no modules")
                        self.assertEqual(self.out.read_bytes(), sentinel)
            finally:
                manifest.write_bytes(original)


if __name__ == "__main__":
    unittest.main()
