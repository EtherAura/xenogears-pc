#!/usr/bin/env python3
"""Check netplay compatibility hash inputs and command-line usage."""
import io
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

import netplay_compat


class NetplayCompat(unittest.TestCase):
    def test_usage(self):
        script = Path(netplay_compat.__file__).resolve()
        bad_arguments = (
            (("EU",), "Invalid region 'EU': expected US or JP."),
            (("xx", "enhanced"), "Invalid region 'xx': expected US or JP."),
            (("US", "enhancd"), "Invalid engine 'enhancd': expected original or enhanced."),
            (("JP", "Original"), "Invalid engine 'Original': expected original or enhanced."),
            ((), "Expected 2 or 3 arguments, got 1."),
            (("US", "original", "extra"), "Expected 2 or 3 arguments, got 4."),
        )
        with tempfile.TemporaryDirectory(dir=Path.cwd()) as tmp:
            root = Path(tmp)
            existing = root / "existing header.h"
            missing = root / "missing header.h"
            existing.write_bytes(b"existing header\n")
            original_bytes = existing.read_bytes()
            original_mtime = existing.stat().st_mtime_ns

            def run(*args):
                return subprocess.run([sys.executable, "-B", str(script), *args],
                                      cwd=root, capture_output=True, text=True)

            def check_error(args, message):
                with self.subTest(args=args):
                    result = run(*args)
                    self.assertEqual(result.returncode, 2, result)
                    self.assertEqual(result.stdout, "")
                    self.assertIn(message, result.stderr)
                    self.assertIn("Usage:", result.stderr)
                    self.assertIn("OUT.h VERSION [ENGINE]", result.stderr)
                    self.assertIn("--list VERSION [ENGINE]", result.stderr)
                    self.assertEqual(existing.read_bytes(), original_bytes)
                    self.assertEqual(existing.stat().st_mtime_ns, original_mtime)
                    self.assertFalse(missing.exists())
                    self.assertFalse((root / "--list").exists())

            check_error((), "Expected 2 or 3 arguments, got 0.")
            for args, message in bad_arguments:
                for target in ("--list", existing.name, missing.name):
                    check_error((target, *args), message)

            headers = {}
            for region in ("US", "us", "JP", "jp"):
                for engine_args in ((), ("original",), ("enhanced",)):
                    with self.subTest(region=region, engine_args=engine_args):
                        listed = run("--list", region, *engine_args)
                        self.assertEqual(listed.returncode, 0, listed)
                        self.assertIn("port/CMakeLists.txt", listed.stdout.splitlines())
                        output = root / f"{region} header.h"
                        generated = run(output.name, region, *engine_args)
                        self.assertEqual(generated.returncode, 0, generated)
                        header = output.read_bytes()
                        self.assertIn(b"#define XG_NETPLAY_COMPAT ", header)
                        output.unlink()
                        headers[region, engine_args] = header

            for region in ("US", "JP"):
                for engine_args in ((), ("original",), ("enhanced",)):
                    with self.subTest(region=region, engine_args=engine_args):
                        self.assertEqual(headers.get((region, engine_args)),
                                         headers.get((region.lower(), engine_args)))
                self.assertEqual(headers.get((region, ())), headers.get((region, ("original",))))

    def test_codegen_inputs(self):
        codegen_inputs = ("tools/pc_srcdata.py", "tools/pc_macho.py")
        fixture_files = (
            "src/game.c", "include/game.h", "engine/src/game.c", "engine/include/game.h",
            "config/symbols.txt", "port/src/platform.c", "port/CMakeLists.txt",
            "tools/pc_link.py", "tools/pc_sources.py", *codegen_inputs,
        )
        with tempfile.TemporaryDirectory(dir=Path.cwd()) as tmp:
            root = Path(tmp)
            for name in fixture_files:
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(b"synthetic fixture\n")

            with patch.object(netplay_compat, "ROOT", root):
                for engine in ("original", "enhanced"):
                    with self.subTest(engine=engine):
                        covered = netplay_compat.covered(engine)
                        output = io.StringIO()
                        with patch("sys.argv", ["netplay_compat.py", "--list", "US", engine]), redirect_stdout(output):
                            self.assertEqual(netplay_compat.main(), 0)
                        listed = output.getvalue().splitlines()
                        baseline, _ = netplay_compat.compat("US", engine)

                        for name in codegen_inputs:
                            with self.subTest(input_file=name):
                                path = root / name
                                self.assertIn(path, covered)
                                self.assertIn(name, listed)
                                original = path.read_bytes()
                                try:
                                    path.write_bytes(original + b"edited\n")
                                    edited, _ = netplay_compat.compat("US", engine)
                                    self.assertNotEqual(edited, baseline)
                                finally:
                                    path.write_bytes(original)

    def test_list_coverage(self):
        original = [
            "config/jp/symbols.txt",
            "config/us/symbols.txt",
            "include/game.h",
            "port/CMakeLists.txt",
            "port/src/platform.c",
            "src/game.c",
            "tools/pc_link.py",
            "tools/pc_macho.py",
            "tools/pc_sources.py",
            "tools/pc_srcdata.py",
        ]
        enhanced = [
            "config/jp/symbols.txt",
            "config/us/symbols.txt",
            "engine/include/game.h",
            "engine/src/game.c",
            "port/CMakeLists.txt",
            "port/src/platform.c",
            "tools/pc_link.py",
            "tools/pc_macho.py",
            "tools/pc_sources.py",
            "tools/pc_srcdata.py",
        ]
        excluded = [
            "port/src/ui/menu.c",
            "port/src/extras/bonus.c",
            "port/src/system/test/netplay.c",
            "src/.hidden.c",
            "engine/include/.hidden/game.h",
            "config/us/symbols.txt~",
            "tools/other.py",
        ]
        with tempfile.TemporaryDirectory(dir=Path.cwd()) as tmp:
            root = Path(tmp)
            for name in sorted(set(original + enhanced + excluded), reverse=True):
                path = root / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(b"synthetic fixture\n")

            with patch.object(netplay_compat, "ROOT", root):
                for region in ("US", "us", "JP", "jp"):
                    for engine_args, expected in (
                        ((), original),
                        (("original",), original),
                        (("enhanced",), enhanced),
                    ):
                        with self.subTest(region=region, engine_args=engine_args):
                            output = io.StringIO()
                            argv = ["netplay_compat.py", "--list", region, *engine_args]
                            with patch("sys.argv", argv), redirect_stdout(output):
                                self.assertEqual(netplay_compat.main(), 0)
                            lines = output.getvalue().splitlines()
                            self.assertEqual(lines, expected)
                            self.assertEqual(lines, sorted(lines))


    def test_portable_id(self):
        game_files = ("src/game.c", "include/game.h")
        shared_files = (
            "config/us/symbols.txt", "config/jp/symbols.txt",
            "port/src/platform.c", "port/CMakeLists.txt",
            "tools/pc_link.py", "tools/pc_macho.py",
            "tools/pc_sources.py", "tools/pc_srcdata.py",
        )
        fixture_files = (*game_files, *(f"engine/{name}" for name in game_files), *shared_files)

        with tempfile.TemporaryDirectory(dir=Path.cwd()) as left, tempfile.TemporaryDirectory(dir=Path.cwd()) as right:
            for root, names, newline in (
                (Path(left), fixture_files, b"\n"),
                (Path(right), reversed(fixture_files), b"\r\n"),
            ):
                for name in names:
                    path = root / name
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_bytes(newline.join((b"synthetic fixture", b"second line", b"")))

            ids = set()
            for region in ("US", "JP"):
                for engine in ("original", "enhanced"):
                    with self.subTest(region=region, engine=engine):
                        with patch.object(netplay_compat, "ROOT", Path(left)):
                            expected = netplay_compat.compat(region, engine)
                            ids.add(expected[0])
                            self.assertEqual(expected[1], len(game_files) + len(shared_files))
                            self.assertEqual(netplay_compat.compat(region.lower(), engine), expected)
                        with patch.object(netplay_compat, "ROOT", Path(right)):
                            self.assertEqual(netplay_compat.compat(region, engine), expected)
                            self.assertEqual(netplay_compat.compat(region.lower(), engine), expected)
            self.assertEqual(len(ids), 4)

            # With no game files, both engines hash the same shared paths and bytes.
            root = Path(left)
            for name in game_files:
                (root / name).unlink()
                (root / "engine" / name).unlink()
            with patch.object(netplay_compat, "ROOT", root):
                for region in ("US", "JP"):
                    with self.subTest(region=region, game_trees="empty"):
                        self.assertEqual(netplay_compat.covered("original"),
                                         netplay_compat.covered("enhanced"))
                        original, original_count = netplay_compat.compat(region, "original")
                        enhanced, enhanced_count = netplay_compat.compat(region, "enhanced")
                        self.assertEqual(original_count, len(shared_files))
                        self.assertEqual(enhanced_count, original_count)
                        self.assertNotEqual(original, enhanced)


if __name__ == "__main__":
    unittest.main()
