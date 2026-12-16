#!/usr/bin/env python3
"""tools/state_untyped.py without the game: the words its scan takes for pointers that moved between two layouts,
32-bit ones of fixed layouts below 4 GiB and 64-bit ones of a position-independent build loaded at two random
addresses (--aslr, xg-89ft.12), and the --aslr configuration's checks."""
from __future__ import annotations

import struct
import sys
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest import TestCase, main
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import state_untyped as su  # noqa: E402


def pair(lo: int, hi: int, shift: int) -> su.Pair:
    """A Pair as far as candidates() reads it: the image's bounds in a and the shift to b."""
    p = object.__new__(su.Pair)
    p.image, p.shift = (lo, hi), shift
    p.width = 8 if hi > 0xFFFFFFFF else 4
    return p


class CandidatesTest(TestCase):
    def test_fixed_layouts_32_bit_words(self):
        p = pair(0x400000, 0x2000000, 0x1000000)
        a = struct.pack("<IIQ", 7, 0x401234, 0x500000)
        b = struct.pack("<IIQ", 7, 0x1401234, 0x1500000)  # both moved; the 64-bit one by its low half
        self.assertEqual(p.candidates(a, b), [(4, 0x401234), (8, 0x500000)])

    def test_random_addresses_64_bit_words(self):
        bias_a, bias_b = 0x55D1F2A00000, 0x7F3A5C400000
        lo, hi = bias_a + 0x400000, bias_a + 0x2000000
        p = pair(lo, hi, bias_b - bias_a)
        self.assertEqual(p.width, 8)
        moved = bias_a + 0x401234
        a = struct.pack("<QQQB", 7, moved, 0x1234, 0) + struct.pack("<Q", bias_a + 0x500000)  # the last unaligned
        b = struct.pack("<QQQB", 7, moved + bias_b - bias_a, 0x1234, 0) + struct.pack("<Q", bias_b + 0x500000)
        self.assertEqual(p.candidates(a, b), [(8, moved), (25, bias_a + 0x500000)])

    def test_a_negative_shift(self):
        bias_a, bias_b = 0x7F3A5C400000, 0x55D1F2A00000
        p = pair(bias_a, bias_a + 0x1000000, bias_b - bias_a)
        a = struct.pack("<Q", bias_a + 0x10)
        b = struct.pack("<Q", bias_b + 0x10)
        self.assertEqual(p.candidates(a, b), [(0, bias_a + 0x10)])

    def test_words_outside_the_image_or_not_moved_are_not_candidates(self):
        bias_a, bias_b = 0x55D1F2A00000, 0x7F3A5C400000
        p = pair(bias_a, bias_a + 0x1000000, bias_b - bias_a)
        heap = 0x7FFF00001000  # (moved by another amount, outside the image)
        a = struct.pack("<QQ", bias_a + 0x20, heap)
        b = struct.pack("<QQ", bias_a + 0x20, heap + 0x40)
        self.assertEqual(p.candidates(a, b), [])


class AslrConfigTest(TestCase):
    def test_a_fixed_build_is_refused(self):
        with TemporaryDirectory() as t:
            exe = Path(t) / "xenogears"
            exe.write_bytes(b"\x7fELF\x02\x01\x01" + bytes(9) + (2).to_bytes(2, "little") + bytes(46))
            (Path(t) / "state_schema.json").write_text('{"version":"us"}')
            with self.assertRaises(su.ScanError) as e:
                su.randomised(Path(t))
            self.assertIn("not position-independent", str(e.exception))

    def test_schemas_rebased_by_each_states_bias(self):
        """--aslr scans each pair with both schemas rebased by their states' biases; a fixed layout's once."""
        made = []

        class FakeSchema:
            def __init__(self, build, bias=0):
                made.append((build.name, bias))

        class FakePair:
            def __init__(self, *a):
                pass

            def scan(self):
                return []

        su._schemas.clear()
        biases = {"a1": 0x55D1F2A00000, "b1": 0x7F3A5C400000, "a2": 0x5612AB400000, "b2": 0x7F0000000000}
        with patch.object(su.cn, "Schema", FakeSchema), patch.object(su.cn, "Sites", lambda s: None), \
                patch.object(su.cn, "state_bias", lambda p: biases[p.name]), patch.object(su, "Pair", FakePair):
            su.scan_pair("/b/pie", "/b/pie", "a1", "b1", True)
            su.scan_pair("/b/pie", "/b/pie", "a2", "b2", True)
            self.assertEqual(made, [("pie", biases[k]) for k in ("a1", "b1", "a2", "b2")])
            self.assertEqual(len(su._schemas), 2)  # (the earlier pair's dropped)
            made.clear()
            su._schemas.clear()
            su.scan_pair("/b/schema", "/b/schema2", "a1", "b1")
            su.scan_pair("/b/schema", "/b/schema2", "a2", "b2")
            self.assertEqual(made, [("schema", 0), ("schema2", 0)])
        su._schemas.clear()


class SaveCaseTest(TestCase):
    def test_retries_once_only_after_the_gpu_shutdown_watchdog(self):
        case = SimpleNamespace(asked=700, disc="2", id="disc2", boot_env=dict)
        for first, second, expected_attempts in (
            ("watchdog", "ok", 2), ("watchdog", "watchdog", 2), ("crash", "ok", 1),
            ("wrong-vblank", "ok", 1), ("watchdog", "missing-slot", 2),
            ("gpu-stage", "ok", 2), ("gpu-stage", "gpu-stage", 2),
            ("failed-save", "ok", 1), ("other-stage", "ok", 1), ("stage-only", "ok", 1),
        ):
            with self.subTest(first=first, second=second), TemporaryDirectory() as tmp:
                work = Path(tmp) / "save"
                outcomes = iter((first, second))
                attempts = []

                def play(run, disc, end, env):
                    outcome = next(outcomes)
                    attempts.append(outcome)
                    states = Path(env["XG_STATE_DIR"])
                    self.assertFalse(states.exists(), "retry reused the first attempt's save")
                    states.mkdir()
                    run.mkdir()
                    slot = states / "slot1.xgs"
                    if outcome not in ("missing-slot", "failed-save"):
                        slot.write_text(outcome)
                    log = f"state: saving {slot} at vblank 700\n"
                    if outcome in ("watchdog", "wrong-vblank", "gpu-stage", "failed-save", "other-stage", "stage-only"):
                        vblank = end - 1 if outcome == "wrong-vblank" else end
                        log += f"quit at: vblank {vblank} (XG_QUIT_AT)\n"
                        if outcome != "watchdog":
                            log += "xenogears: GPU shutdown stage: waiting for submitted work\n"
                        if outcome != "stage-only":
                            step = "SDL_Quit" if outcome == "other-stage" else "GPU shutdown"
                            log += f"xenogears: quit did not finish in time (stuck in: {step}), exiting now\n"
                    (run / "port.log").write_text(log)
                    return int(outcome not in ("ok", "missing-slot"))

                build = SimpleNamespace(exe=Path("fixture/xenogears"), region="us", config="us-original",
                                        both=False, play=play)
                with (patch.object(su.corpus, "disc_path", return_value=Path("disc.cue")),
                      patch.object(su.corpus, "write_pad"),
                      patch.object(su.sc, "read_trailer", return_value={"safePoint": 0x100})):
                    if first in ("watchdog", "gpu-stage") and second == "ok":
                        slot, saved, safe_point = su.save_case(build, case, work)
                        self.assertEqual((slot.read_text(), saved, safe_point), ("ok", 700, 0x100))
                    else:
                        with self.assertRaises(su.ScanError):
                            su.save_case(build, case, work)
                self.assertEqual(len(attempts), expected_attempts)
                self.assertEqual((work / "run-first-attempt/port.log").exists(), expected_attempts == 2)


if __name__ == "__main__":
    main()
