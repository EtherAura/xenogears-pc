#!/usr/bin/env python3
"""Tests for the shared development start-state options."""

import io
import sys
import unittest
from contextlib import redirect_stderr
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import start_state  # noqa: E402


class StartStateTests(unittest.TestCase):
    def test_lua_order_and_region(self):
        env = {
            "XG_PRESET": "disc2",
            "XG_PARTY": "0,,2",
            "XG_GAMESTATE": "0x1930=42,0x231A=7",
            "XG_FIELD": "4",
        }
        offsets = {
            "us": (0x6D634, 0x59394, 0x19930),
            "jp": (0x6CCC4, 0x58A30, 0x199B4),
        }
        expected_pokes = [
            "ffi.cast('uint16_t*', gs + 0x19D4)[0] = 0x1",
            "ffi.cast('uint8_t*', gs + 0x1D34)[0] = 0x0",
            "ffi.cast('uint8_t*', gs + 0x1D35)[0] = 0xFF",
            "ffi.cast('uint8_t*', gs + 0x1D36)[0] = 0x2",
            "do local b = ffi.cast('uint16_t*', gs + 0x1D30); b[0] = bit.bor(b[0], 0x5) end",
            "ffi.cast('uint16_t*', gs + 0x1930)[0] = 0x2A",
            "ffi.cast('uint16_t*', gs + 0x231A)[0] = 0x7",
            "ffi.cast('uint16_t*', gs + 0x231A)[0] = 0x4",
        ]

        for ver in ("us", "jp"):
            with self.subTest(ver=ver):
                stderr = io.StringIO()
                with redirect_stderr(stderr):
                    lua = start_state.lua(env, ver)
                    lines = start_state.lua_pokes(env, ver).splitlines()
                self.assertEqual(stderr.getvalue(), "")

                game_state, font, boot_patch = offsets[ver]
                self.assertIn(f"local gs = PCSX.getMemPtr() + 0x{game_state:X}\n", lua)
                self.assertIn(f"ffi.cast('uint32_t*', m + 0x{font:X})[0] = 0\n", lua)
                self.assertIn(f"local w = ffi.cast('uint32_t*', m + 0x{boot_patch:X})\n", lua)
                self.assertIn("ffi.cast('int32_t*', m + 0x18088)[0] ~= 0", lua)
                other_ver = "jp" if ver == "us" else "us"
                for offset in offsets[other_ver]:
                    self.assertNotIn(f"0x{offset:X}", lua)

                for poke in expected_pokes:
                    self.assertIn(poke, lines)
                positions = [lines.index(poke) for poke in expected_pokes]
                self.assertEqual(positions, sorted(positions))
                self.assertEqual(positions[-1], len(lines) - 1)

    def test_unknown_preset_continues(self):
        env = {"XG_PRESET": "unknown,disc2", "XG_FIELD": "4"}
        warning = "options: unknown XG_PRESET 'unknown'\n"
        stderr = io.StringIO()
        with redirect_stderr(stderr):
            self.assertEqual(start_state.pokes(env), ([(0x19D4, 2, 1)], None, [(0x231A, 2, 4)]))
        self.assertEqual(stderr.getvalue(), warning)

        for ver in ("us", "jp"):
            with self.subTest(ver=ver):
                stderr = io.StringIO()
                with redirect_stderr(stderr):
                    lua = start_state.lua_pokes(env, ver)
                self.assertEqual(stderr.getvalue(), warning)
                self.assertIn("ffi.cast('uint16_t*', gs + 0x19D4)[0] = 0x1\n", lua)
                self.assertIn("ffi.cast('uint16_t*', gs + 0x231A)[0] = 0x4\n", lua)

    def test_party_validation(self):
        valid = {
            "0,,2": [0, 255, 2],
            "0": [0, 255, 255],
            "0,2,255": [0, 2, 255],
            "0,255,255": [0, 255, 255],
            "0,1,2": [0, 1, 2],
            " \t+0X0a,010,0xff": [10, 8, 255],
        }
        for override, party in valid.items():
            with self.subTest(override=override):
                env = {"XG_PARTY": override}
                stderr = io.StringIO()
                with redirect_stderr(stderr):
                    self.assertEqual(start_state.pokes(env), ([], party, []))
                    lua = start_state.lua_pokes(env)
                self.assertEqual(stderr.getvalue(), "")
                for offset, member in enumerate(party, 0x1D34):
                    self.assertIn(f"ffi.cast('uint8_t*', gs + 0x{offset:X})[0] = 0x{member:X}\n", lua)
                bits = sum(1 << member for member in party if member != 255)
                self.assertIn(f"gs + 0x1D30); b[0] = bit.bor(b[0], 0x{bits:X}) end\n", lua)

        other_options = {"XG_PRESET": "disc2", "XG_GAMESTATE": "0x1930=42", "XG_FIELD": "4"}
        other_pokes = ([(0x19D4, 2, 1)], None, [(0x1930, 2, 42), (0x231A, 2, 4)])
        for override in ("255,1", ",1", "0,0", "0,12", "0,1,2,3", "0,abc",
                         "0,-1", "0,0b10", "0,1_0", "0,2 ", "0,2\n"):
            with self.subTest(override=override):
                env = {**other_options, "XG_PARTY": override}
                stderr = io.StringIO()
                with redirect_stderr(stderr):
                    self.assertEqual(start_state.pokes(env), other_pokes)
                warning = stderr.getvalue().splitlines()
                self.assertEqual(len(warning), 1)
                self.assertIn("XG_PARTY", warning[0])
                self.assertIn(repr(override), warning[0])
                for ver in ("us", "jp"):
                    stderr = io.StringIO()
                    with redirect_stderr(stderr):
                        lua = start_state.lua_pokes(env, ver)
                    self.assertEqual(stderr.getvalue().splitlines(), warning)
                    self.assertEqual(lua, start_state.lua_pokes(other_options, ver))
                    for offset in ("0x1D30", "0x1D34", "0x1D35", "0x1D36"):
                        self.assertNotIn(offset, lua)

    def test_field_validation(self):
        other_options = {
            "XG_PRESET": "disc2",
            "XG_PARTY": "0,2",
            "XG_GAMESTATE": "0x1930=42",
        }
        other_pokes = ([(0x19D4, 2, 1)], [0, 2, 255], [(0x1930, 2, 42)])
        for field, field_id in (("010", 8), ("729", 729), (" \t+0X2d9", 729), ("-0", 0)):
            with self.subTest(field=field):
                stderr = io.StringIO()
                with redirect_stderr(stderr):
                    presets, party, writes = start_state.pokes({**other_options, "XG_FIELD": field})
                self.assertEqual((presets, party, writes[:-1]), other_pokes)
                self.assertEqual(writes[-1:], [(0x231A, 2, field_id)])
                self.assertEqual(stderr.getvalue(), "")

        for field in ("730", "-1", "65540", "abc", "4x", "4 ", "4\n", "08", "0b10", "1_0"):
            with self.subTest(field=field):
                stderr = io.StringIO()
                env = {**other_options, "XG_FIELD": field}
                with redirect_stderr(stderr):
                    self.assertEqual(start_state.pokes(env), other_pokes)
                self.assertEqual(stderr.getvalue(),
                                 f"options: XG_FIELD: expected a field id 0-729, not '{field}'\n")
                self.assertEqual(start_state.boot_mode(env), 1)

    def test_gamestate_validation(self):
        cases = (
            ("-1:1=5", "", "-1:1=5", "is past its end", []),
            ("0x2357:2=5", "", "0x2357:2=5", "is past its end", []),
            ("0x2357:2=5,0x2357:1=7", "0x2357:1=7", "0x2357:2=5",
             "is past its end", [(0x2357, 1, 7)]),
            ("0x12", "", "0x12", "expected OFF[:SIZE]=VALUE", []),
            ("0x12:=7", "", "0x12:=7", "expected OFF[:SIZE]=VALUE", []),
            ("010:01=9,0x12:=7,0x13=8", "0x8:1=9", "0x12:=7",
             "expected OFF[:SIZE]=VALUE", [(8, 1, 9)]),
            ("0x12:3=7,0x13=8", "", "0x12:3=7", "expected OFF[:SIZE]=VALUE", []),
            ("0x12=bad,0x13=8", "", "0x12=bad", "expected OFF[:SIZE]=VALUE", []),
        )
        for override, valid, rejected, reason, writes in cases:
            with self.subTest(override=override):
                env = {"XG_GAMESTATE": override}
                stderr = io.StringIO()
                with redirect_stderr(stderr):
                    self.assertEqual(start_state.pokes(env), ([], None, writes))
                warning = stderr.getvalue().splitlines()
                self.assertEqual(len(warning), 1)
                self.assertIn("XG_GAMESTATE", warning[0])
                self.assertIn(repr(rejected), warning[0])
                self.assertIn(reason, warning[0])
                for ver in ("us", "jp"):
                    with self.subTest(ver=ver):
                        stderr = io.StringIO()
                        with redirect_stderr(stderr):
                            lua = start_state.lua_pokes(env, ver)
                        self.assertEqual(stderr.getvalue().splitlines(), warning)
                        self.assertEqual(lua, start_state.lua_pokes({"XG_GAMESTATE": valid}, ver))

        stderr = io.StringIO()
        with redirect_stderr(stderr):
            self.assertEqual(
                start_state.pokes({"XG_GAMESTATE": "0x231A=7,0x12", "XG_FIELD": "4"}),
                ([], None, [(0x231A, 2, 7), (0x231A, 2, 4)]),
            )
        self.assertIn("expected OFF[:SIZE]=VALUE at '0x12'", stderr.getvalue())


if __name__ == "__main__":
    unittest.main()
