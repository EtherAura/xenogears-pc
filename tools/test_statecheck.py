#!/usr/bin/env python3
"""A process that crashes after writing valid captures must fail equivalence; a test key's MAC on a state."""
from contextlib import contextmanager, redirect_stderr, redirect_stdout
import errno
import io
from io import StringIO
import os
import random
import struct
import sys
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest import TestCase, main, skipUnless
from unittest.mock import patch
import engine_diff
import statecanon
import statecheck


class UnpackTest(TestCase):
    def test_schema_distance_past_start(self):
        text = b'{"version":"us","tag":"1234567891234567end"}'
        data = bytearray(statecheck.schema_file(text))
        self.assertEqual(statecheck.SCHEMA_MAGIC + struct.pack("<Q", len(text)), data[:16])
        raw, packed = struct.unpack_from("<II", data, 16)
        self.assertEqual((len(text), len(data) - 24), (raw, packed))
        self.assertLess(packed, raw)

        # The first token and one length byte give 32 literals, then a distance of 9.
        self.assertEqual(15, data[24] >> 4)
        self.assertEqual(32, 15 + data[25])
        self.assertEqual(text[:32], data[26:58])
        self.assertEqual(b"\x09\x00", data[58:60])
        self.assertEqual(text, statecheck.schema_text(bytes(data)))

        data[58] ^= 32
        self.assertEqual(41, data[58])
        with self.assertRaises(ValueError):
            statecheck.schema_text(bytes(data))

    def test_damaged_sequence(self):
        for reason, block, raw in (
            ("zero distance", b"\x10a\x00\x00", 5),
            ("short distance", b"\x10a\x01", 5),
            ("unfinished literal length", b"\xf0\xff", 270),
            ("unfinished match length", b"\x1fa\x01\x00\xff", 275),
        ):
            with self.subTest(reason=reason), self.assertRaises(ValueError):
                statecheck.unpack_block(block, raw)

    def test_literal_bounds(self):
        for reason, block, raw in (("past input", b"\x20a", 2), ("past raw", b"\x10a\x01\x00\x20bc", 6)):
            with self.subTest(reason=reason), self.assertRaisesRegex(ValueError, "literal length"):
                statecheck.unpack_block(block, raw)

    def test_match_past_raw(self):
        # The last length byte takes the match one byte past the remaining space.
        with self.assertRaisesRegex(ValueError, "match"):
            statecheck.unpack_block(b"\x1fa\x01\x00\x01", 20)

    def test_short_header(self):
        body = statecheck.pack(b"abc")
        for trailing in range(1, 8):
            with self.subTest(trailing=trailing), self.assertRaises(ValueError):
                statecheck.unpack(body + bytes(trailing), 3)

    def test_invalid_block_sizes(self):
        large = statecheck.PACK_BLOCK + 1
        # The short packed span claims seven bytes. The six present form a valid block on their own.
        for reason, body, size in (
            ("short stored span", struct.pack("<II", 3, 3) + b"ab", 3),
            ("short packed span", struct.pack("<II", 10, 7) + b"\x14a\x01\x00\x10b", 10),
            ("packed greater than raw", struct.pack("<II", 1, 2) + b"\x10a", 1),
            ("raw above limit", struct.pack("<II", large, large) + bytes(large), large),
            ("past body size", statecheck.pack(b"ab") + statecheck.pack(b"cd"), 3),
        ):
            with self.subTest(reason=reason), self.assertRaisesRegex(ValueError, "block sizes"):
                statecheck.unpack(body, size)

    def test_short_output(self):
        with self.assertRaisesRegex(ValueError, "damaged block"):
            statecheck.unpack_block(b"\x10a", 2)
        with self.assertRaisesRegex(ValueError, "damaged body"):
            statecheck.unpack(statecheck.pack(b"a"), 2)

    def test_match_distances(self):
        self.assertEqual(b"a" * 9 + b"b", statecheck.unpack_block(b"\x14a\x01\x00\x10b", 10))
        self.assertEqual(b"zabcabcab", statecheck.unpack_block(b"\x41zabc\x03\x00", 9))
        self.assertEqual(b"abcdabcd", statecheck.unpack_block(b"\x40abcd\x04\x00", 8))

    def test_round_trips(self):
        full = bytes(statecheck.PACK_BLOCK)
        for data in (b"", b"abc", full, full + b"xyz"):
            with self.subTest(size=len(data)):
                packed = statecheck.pack(data)
                if len(data) < statecheck.PACK_BLOCK:
                    self.assertEqual(struct.pack("<II", len(data), len(data)) + data, packed)
                self.assertEqual(data, statecheck.unpack(packed, len(data)))


class PadScriptTest(TestCase):
    def test_releases_after_scheduled_hold(self):
        with TemporaryDirectory() as tmp, patch.object(random, "Random") as random_class:
            random_class.return_value.choice.return_value = "0040"
            random_class.return_value.randint.side_effect = [12, 6]
            path = Path(tmp) / "pad.txt"

            statecheck.pad_script(path, seed=7, start=400, end=414, buttons=["0040"])

            self.assertEqual(path.read_text().splitlines(), ["400 0040", "412 0000"])


class ExitStatusTest(TestCase):
    def run_case(self, rewind, failed, *, r2_ack=True, pcm=None, meta=None):
        pcm = pcm or {}
        meta = meta or {"vblank": 20, "dumpFrames": 0}

        def fake_run(build, out, disc, quit_at, env):
            out.mkdir(parents=True, exist_ok=True)
            (out / "audio.pcm").write_bytes(pcm.get(out.name, b""))
            acknowledgement = "rewind: from vblank 701 back to 579\n"
            if out.name == "r2" and not r2_ack:
                acknowledgement = ""
            (out / "port.log").write_text(acknowledgement)
            for save in env.get("XG_STATE_SAVE", "").split(","):
                Path(save.split(":", 1)[1]).touch()
            return 134 if out.name == failed else 0

        with TemporaryDirectory() as tmp, \
                patch.object(statecheck, "run_port", side_effect=fake_run), \
                patch.object(statecheck, "read_state", return_value=(meta, b"")), \
                patch.object(statecheck, "state_diffs", return_value=([], {})), \
                patch.object(statecheck, "compare_frames", return_value=[]):
            fn = statecheck.rewind_test if rewind else statecheck.scene_test
            return fn(Path(tmp), Path(tmp) / "case", "field", False)[0]

    def test_rewind_crash_after_capture(self):
        self.assertIn("R1 exited 134", self.run_case(True, "r1"))

    def test_replay_crash_after_capture(self):
        self.assertIn("R2 exited 134", self.run_case(True, "r2"))

    def test_rewind_requires_r2_acknowledgement(self):
        self.assertEqual(["R2 did not rewind"], self.run_case(True, None, r2_ack=False))

    def test_rewind_reports_pcm_mismatch(self):
        """R2's audio dump, cut to dumpFrames stereo frames, must equal C's: one changed sample fails it."""
        meta = {"vblank": 1700, "dumpFrames": 2}  # 2 frames x 2 channels x 2 bytes: an 8-byte prefix
        same = bytes.fromhex("0100020003000400")  # (L 1, R 2), (L 3, R 4), signed 16-bit little-endian
        changed = bytes.fromhex("0100020005000400")  # frame 1's left sample (bytes 4-5) now 5
        self.assertEqual(8, len(changed))
        self.assertEqual([], self.run_case(True, None, meta=meta, pcm=dict.fromkeys(("c", "d", "r1", "r2"), same)))
        pcm = {"c": same, "d": same, "r1": same, "r2": changed}
        self.assertEqual(["R2/C: audio differs"], self.run_case(True, None, meta=meta, pcm=pcm))

    def test_rewind_ignores_pcm_after_saved_frames(self):
        """Audio past C's dumpFrames is not compared: R2 differing only after the prefix passes."""
        meta = {"vblank": 1700, "dumpFrames": 2}  # 2 frames x 2 channels x 2 bytes: an 8-byte prefix
        prefix = bytes.fromhex("0100020003000400")  # (L 1, R 2), (L 3, R 4), signed 16-bit little-endian
        same = prefix + bytes.fromhex("05000600")  # one more stereo frame, (L 5, R 6)
        later = prefix + bytes.fromhex("07000600")  # that frame's left sample (bytes 8-9) now 7
        pcm = {"c": same, "d": same, "r1": same, "r2": later}
        for audio in pcm.values():
            self.assertEqual(12, len(audio))
        self.assertEqual(prefix, later[:8])
        self.assertNotEqual(same[8:10], later[8:10])  # the first sample after the prefix differs
        self.assertEqual(same[10:], later[10:])  # and nothing else does
        self.assertEqual([], self.run_case(True, None, meta=meta, pcm=pcm))

    def test_save_crash_after_capture(self):
        self.assertIn("A exited 134", self.run_case(False, "a"))

    def test_load_crash_after_capture(self):
        self.assertIn("B exited 134", self.run_case(False, "b"))

    def test_speedup_scene_every_run(self):
        """The Speedup scene's load must continue a Speedup run: every run has it."""
        seen = {}

        def fake_run(build, out, disc, quit_at, env):
            seen[out.name] = env.get("XG_SPEEDUP")
            out.mkdir(parents=True, exist_ok=True)
            (out / "audio.pcm").write_bytes(b"")
            for save in env.get("XG_STATE_SAVE", "").split(","):
                Path(save.split(":", 1)[1]).touch()
            return 0

        with TemporaryDirectory() as tmp, \
                patch.object(statecheck, "run_port", side_effect=fake_run), \
                patch.object(statecheck, "read_state", return_value=({"vblank": 20, "dumpFrames": 0}, b"")), \
                patch.object(statecheck, "state_diffs", return_value=([], {})), \
                patch.object(statecheck, "compare_frames", return_value=[]):
            self.assertEqual([], statecheck.scene_test(Path(tmp), Path(tmp) / "case", "speedup", False)[0])
        self.assertEqual({"a": "1", "b": "1", "c": "1", "d": "1"}, seen)

    def test_successful_processes(self):
        self.assertEqual([], self.run_case(True, None))
        self.assertEqual([], self.run_case(False, None))

    def test_load_replay_uses_plain_run_mask(self):
        """The load comparison's mask comes from the two plain runs (C/D), never from the resumed capture: C differs
        from D at +0 (masked, widened to its 8-byte word), B differs from A at +0 and +8, and only +8 is reported."""
        chunk = StateDiffTest.chunk
        zeros = bytes(9)
        bodies = {
            "a": zeros,
            "b": bytes([1]) + bytes(7) + bytes([1]),  # +0 and +8 changed against A
            "c": bytes([1]) + bytes(8),  # +0 changed against D
            "d": zeros,
        }
        for body in bodies.values():
            self.assertEqual(9, len(body))

        def fake_run(build, out, disc, quit_at, env):
            out.mkdir(parents=True, exist_ok=True)
            (out / "audio.pcm").write_bytes(b"")
            for save in env.get("XG_STATE_SAVE", "").split(","):
                Path(save.split(":", 1)[1]).write_bytes(state_file(chunk(b"toy.replay", bodies[out.name])))
            return 0

        with TemporaryDirectory() as tmp, \
                patch.object(statecheck, "run_port", side_effect=fake_run), \
                patch.object(statecheck, "compare_frames", return_value=[]):
            case = Path(tmp) / "case"
            problems = statecheck.scene_test(Path(tmp), case, "field", False)[0]

            # The fixture is meaningful: unmasked, A/B shows both offsets; a mask learned from A/B would hide +8.
            ab_header, ab_diffs = statecheck.state_diffs(case / "a_m.xgs", case / "b_m.xgs", build=None)
            self.assertEqual({"toy.replay": {0, 8}}, ab_diffs)
            self.assertEqual(["toy.replay: 2 bytes differ, first at +0x0"], statecheck.describe_diffs(ab_header, ab_diffs))
            self.assertEqual([], statecheck.describe_diffs(ab_header, ab_diffs, ab_diffs))
            self.assertEqual(([], {"toy.replay": {0}}),
                             statecheck.state_diffs(case / "c_m.xgs", case / "d_m.xgs", build=None))

        self.assertEqual(["B/A (loading): toy.replay: 1 bytes differ, first at +0x8"], problems)


def state_file(body: bytes, thumb: bytes = b"thumb", exact: bytes = b"", flags: int = 0) -> bytes:
    """A state file as statefile.c lays one out: the header's fields a reader takes, what the header gives as the
    packed thumbnail (the thumbnail, then an exact moment's section), the packed body."""
    packed = statecheck.pack(body)
    head = bytearray(statecheck.HEADER_SIZE)
    head[:16] = b"XGSTATE\0" + struct.pack("<II", 1, statecheck.HEADER_SIZE)
    struct.pack_into("<I", head, 180, flags)
    struct.pack_into("<Q", head, 200, len(body))
    struct.pack_into("<Q", head, 208, statecanon.state_hash(body))
    struct.pack_into("<I", head, 216, len(thumb) + len(exact))
    struct.pack_into("<Q", head, 224, len(packed))
    return bytes(head) + thumb + exact + packed


class StateDiffTest(TestCase):
    @staticmethod
    def chunk(tag: bytes, payload: bytes) -> bytes:
        return bytes([len(tag)]) + tag + struct.pack("<I", len(payload)) + payload

    def wide_chunks(self, first=bytes(10), second=bytes(10), third=bytes(10)):
        return b"".join(self.chunk(b"wide.wide.target", strip) for strip in (first, second, third))

    def test_diff_rejects_damaged_body(self):
        # diff ignores mem.guard, so a changed payload would still compare equal.
        data = state_file(self.chunk(b"mem.guard", b"abcdefgh"))

        def increment(offset):
            damaged = bytearray(data)
            struct.pack_into("<Q", damaged, offset, struct.unpack_from("<Q", data, offset)[0] + 1)
            return damaged

        edited = data[:-1] + b"i"
        size = struct.unpack_from("<Q", edited, 200)[0]
        self.assertEqual(self.chunk(b"mem.guard", b"abcdefgi"),
                         statecheck.unpack(edited[statecheck.thumb_end(edited):], size))
        with TemporaryDirectory() as tmp:
            a = Path(tmp) / "a.xgs"
            b = Path(tmp) / "b.xgs"
            a.write_bytes(data)
            b.write_bytes(data)
            args = SimpleNamespace(a=a, b=b, all=False, build=None, raw=False)
            with redirect_stdout(StringIO()) as output:
                self.assertEqual(0, statecheck.cmd_diff(args))
            self.assertEqual("identical\n", output.getvalue())

            for field, damaged, reason in (("bodyHash", increment(208), "checksum"),
                                           ("bodyPacked", increment(224), "packed body"),
                                           ("payload", edited, "checksum")):
                b.write_bytes(damaged)
                with self.subTest(field=field, command="read_state"):
                    with self.assertRaisesRegex(ValueError, reason) as error:
                        statecheck.read_state(b)
                    self.assertIn(str(b), str(error.exception))
                with self.subTest(field=field, command="diff"), redirect_stdout(StringIO()) as output:
                    with self.assertRaises(ValueError):
                        statecheck.cmd_diff(args)
                    self.assertNotIn("identical", output.getvalue())

    def test_wide_full_hash_covers_stored_body(self):
        before = self.chunk(b"toy.before", b"a")
        after = self.chunk(b"toy.after", b"b")
        full = self.chunk(b"wide.wd.head", b"full") + self.wide_chunks()
        stored = before + self.chunk(b"wide.wd.head", b"fallback") + self.chunk(b"wide.full", full) + after
        with TemporaryDirectory() as tmp:
            path = Path(tmp) / "wide.xgs"
            data = bytearray(state_file(stored, flags=statecheck.FLAG_WIDE_FULL))
            path.write_bytes(data)
            header, body = statecheck.read_state(path)
            self.assertEqual(len(stored), header["bodySize"])
            self.assertEqual(statecanon.state_hash(stored), header["bodyHash"])
            self.assertEqual(before + full + after, body)

            struct.pack_into("<Q", data, 208, statecanon.state_hash(body))
            path.write_bytes(data)
            with self.assertRaisesRegex(ValueError, "checksum"):
                statecheck.read_state(path)

    def test_wide_strip_diffs(self):
        with TemporaryDirectory() as tmp:
            before = Path(tmp) / "before.xgs"
            after = Path(tmp) / "after.xgs"
            before.write_bytes(state_file(self.wide_chunks()))
            after.write_bytes(state_file(self.wide_chunks(first=bytes(9) + b"\x01", second=b"\0\x01" + bytes(8))))

            header, diffs = statecheck.state_diffs(before, after, build=None)
            self.assertEqual({("wide.wide.target", 1): {9}, ("wide.wide.target", 2): {1}}, diffs)
            self.assertEqual(
                ["wide.wide.target#1: 1 bytes differ, first at +0x9",
                 "wide.wide.target#2: 1 bytes differ, first at +0x1"],
                statecheck.describe_diffs(header, diffs),
            )

    def test_wide_strip_mask(self):
        at_one = b"\0\x01" + bytes(8)
        with TemporaryDirectory() as tmp:
            c = Path(tmp) / "c.xgs"
            d = Path(tmp) / "d.xgs"
            replay = Path(tmp) / "replay.xgs"
            c.write_bytes(state_file(self.wide_chunks()))
            d.write_bytes(state_file(self.wide_chunks(second=at_one)))
            header, mask = statecheck.state_diffs(c, d, build=None)
            self.assertEqual([], header)

            for offset, second in ((9, at_one), (1, bytes(10))):
                with self.subTest(offset=offset):
                    first = bytearray(10)
                    first[offset] = 1
                    replay.write_bytes(state_file(self.wide_chunks(first=bytes(first), second=second)))
                    diffs = statecheck.state_diffs(c, replay, build=None)
                    self.assertEqual(
                        [f"wide.wide.target#1: 1 bytes differ, first at +0x{offset:X}"],
                        statecheck.describe_diffs(*diffs, mask),
                    )

            # A different value at the same offset in the second strip is still masked.
            replay.write_bytes(state_file(self.wide_chunks(second=b"\0\x02" + bytes(8))))
            second_only = statecheck.state_diffs(c, replay, build=None)
            self.assertEqual(([], {("wide.wide.target", 2): {1}}), second_only)
            self.assertEqual([], statecheck.describe_diffs(*second_only, mask))

    def test_wide_strip_after_size_mismatch_and_equal_strip(self):
        with TemporaryDirectory() as tmp:
            before = Path(tmp) / "before.xgs"
            after = Path(tmp) / "after.xgs"
            before.write_bytes(state_file(self.wide_chunks() + self.chunk(b"toy.unique", b"a")))
            changed = self.wide_chunks(first=bytes(11), third=bytes(9) + b"\x01")
            after.write_bytes(state_file(changed + self.chunk(b"toy.unique", b"b")))

            diffs = statecheck.state_diffs(before, after, build=None)
            self.assertEqual(
                ["wide.wide.target: 10 / 11 bytes",
                 "wide.wide.target#3: 1 bytes differ, first at +0x9",
                 "toy.unique: 1 bytes differ, first at +0x0"],
                statecheck.describe_diffs(*diffs),
            )

    def test_changed_middle_chunk(self):
        chunk = self.chunk
        left = chunk(b"toy.left", b"left")
        right = chunk(b"toy.right", b"right")
        with TemporaryDirectory() as tmp:
            before = Path(tmp) / "before.xgs"
            after = Path(tmp) / "after.xgs"
            before.write_bytes(state_file(left + chunk(b"toy.middle", b"abc") + right))
            after.write_bytes(state_file(left + chunk(b"toy.middle", b"aXc") + right))

            self.assertEqual(([], {"toy.middle": {1}}), statecheck.state_diffs(before, after, build=None))

    def test_baseline_mask_is_chunk_local(self):
        chunk = self.chunk
        with TemporaryDirectory() as tmp:
            c = Path(tmp) / "c.xgs"
            d = Path(tmp) / "d.xgs"
            replay = Path(tmp) / "replay.xgs"
            c.write_bytes(state_file(chunk(b"L", b"ABC") + chunk(b"R", b"DEF")))
            d.write_bytes(state_file(chunk(b"L", b"AXC") + chunk(b"R", b"DEF")))
            replay.write_bytes(state_file(chunk(b"L", b"AYC") + chunk(b"R", b"DZF")))

            baseline_header, mask = statecheck.state_diffs(c, d, build=None)
            self.assertEqual(([], {"L": {1}}), (baseline_header, mask))

            header, diffs = statecheck.state_diffs(c, replay, build=None)
            self.assertEqual(
                ["L: 1 bytes differ, first at +0x1", "R: 1 bytes differ, first at +0x1"],
                statecheck.describe_diffs(header, diffs),
            )
            self.assertEqual(
                ["R: 1 bytes differ, first at +0x1"],
                statecheck.describe_diffs(header, diffs, mask),
            )

    def test_live_hides_dead_stack_below_sp_raw_reports_it(self):
        chunk = self.chunk
        bounds = chunk(b"mem.stack.low", struct.pack("<Q", 0x1000)) + chunk(b"mem.stack.sp", struct.pack("<Q", 0x1004))
        before_stack = bytes(range(0x10, 0x18))
        after_stack = bytearray(before_stack)
        after_stack[1] ^= 0xFF  # below sp (0x1004 - 0x1000 = 4): dead
        after_stack[6] ^= 0xFF  # above sp: still compared
        after_stack = bytes(after_stack)
        self.assertEqual([1, 6], [i for i in range(8) if before_stack[i] != after_stack[i]])
        with TemporaryDirectory() as tmp:
            a = Path(tmp) / "a.xgs"
            b = Path(tmp) / "b.xgs"
            a.write_bytes(state_file(bounds + chunk(b"mem.stack", before_stack)))
            b.write_bytes(state_file(bounds + chunk(b"mem.stack", after_stack)))

            live = statecheck.state_diffs(a, b, build=None)
            self.assertEqual(([], {"mem.stack": {6}}), live)
            self.assertEqual(["mem.stack: 1 bytes differ, first at +0x6"], statecheck.describe_diffs(*live))

            raw = statecheck.state_diffs(a, b, build=None, live=False)
            self.assertEqual(([], {"mem.stack": {1, 6}}), raw)
            self.assertEqual(["mem.stack: 2 bytes differ, first at +0x1"], statecheck.describe_diffs(*raw))

    def test_parked_stack_pointer_mismatch(self):
        """Different parked stack pointers: the diagnostic, and nothing below either pointer is masked. The same
        pointer as a control: [0, sp - low) is masked in both snapshots."""
        chunk = self.chunk

        def snapshot(sp: int, stack: bytes) -> bytes:
            return state_file(chunk(b"mem.stack.low", struct.pack("<Q", 0x1000))
                              + chunk(b"mem.stack.sp", struct.pack("<Q", sp))
                              + chunk(b"mem.stack", stack))

        stack_a = bytes(16)
        stack_b = bytearray(stack_a)
        stack_b[2] = 0x5A  # below both pointers' dead range ends (+4 and +8)
        stack_b[12] = 0xA5  # above both: always live
        stack_b = bytes(stack_b)
        with TemporaryDirectory() as tmp:
            a = Path(tmp) / "a.xgs"
            b = Path(tmp) / "b.xgs"
            c = Path(tmp) / "c.xgs"
            a.write_bytes(snapshot(0x1004, stack_a))
            b.write_bytes(snapshot(0x1008, stack_b))
            c.write_bytes(snapshot(0x1004, stack_b))

            mismatch = statecheck.state_diffs(a, b, build=None)
            self.assertEqual(
                (["mem.stack: the parked stack pointers differ"], {"mem.stack.sp": {0}, "mem.stack": {2, 12}}),
                mismatch,
            )
            self.assertEqual(
                ["mem.stack: the parked stack pointers differ",
                 "mem.stack.sp: 1 bytes differ, first at +0x0",
                 "mem.stack: 2 bytes differ, first at +0x2"],
                statecheck.describe_diffs(*mismatch),
            )

            self.assertEqual(([], {"mem.stack": {12}}), statecheck.state_diffs(a, c, build=None))

    def test_header_metadata_mismatch(self):
        base = state_file(self.chunk(b"toy.shared", b"abc"))
        us = bytearray(base)
        jp = bytearray(base)
        us[32:36] = b"US\0\0"
        jp[32:36] = b"JP\0\0"
        with TemporaryDirectory() as tmp:
            us_path = Path(tmp) / "us.xgs"
            jp_path = Path(tmp) / "jp.xgs"
            us_path.write_bytes(us)
            jp_path.write_bytes(jp)

            self.assertEqual(
                (["header region: US / JP"], {}),
                statecheck.state_diffs(us_path, jp_path, build=None),
            )

    def test_different_chunk_tags(self):
        shared = self.chunk(b"toy.shared", b"shared")
        with TemporaryDirectory() as tmp:
            before = Path(tmp) / "before.xgs"
            after = Path(tmp) / "after.xgs"
            before.write_bytes(state_file(shared + self.chunk(b"toy.left", b"abc")))
            after.write_bytes(state_file(shared + self.chunk(b"toy.right", b"abc")))

            self.assertEqual(
                (["the chunk lists differ"], {}),
                statecheck.state_diffs(before, after, build=None),
            )

    def test_reordered_chunks(self):
        """A pure swap of two chunks with the same per-tag payloads is still a difference: chunks pair by position,
        so sorting them before comparing would make this pass silently."""
        chunk = self.chunk
        in_order = chunk(b"X", b"A") + chunk(b"Y", b"B")
        swapped = chunk(b"Y", b"B") + chunk(b"X", b"A")
        with TemporaryDirectory() as tmp:
            reference = Path(tmp) / "reference.xgs"
            control = Path(tmp) / "control.xgs"
            reordered = Path(tmp) / "reordered.xgs"
            reference.write_bytes(state_file(in_order, thumb=b"thumb", exact=b"", flags=0))
            control.write_bytes(state_file(in_order, thumb=b"thumb", exact=b"", flags=0))
            reordered.write_bytes(state_file(swapped, thumb=b"thumb", exact=b"", flags=0))

            self.assertEqual(([], {}), statecheck.state_diffs(reference, control, build=None))

            header, diffs = statecheck.state_diffs(reference, reordered, build=None)
            self.assertEqual((["the chunk lists differ"], {"X": {0}, "Y": {0}}), (header, diffs))
            self.assertEqual(
                [
                    "the chunk lists differ",
                    "X: 1 bytes differ, first at +0x0",
                    "Y: 1 bytes differ, first at +0x0",
                ],
                statecheck.describe_diffs(header, diffs),
            )


def exact_section(moment: bytes) -> bytes:
    """statefile.c exactPack's section around a moment's bytes (a header and a packed body)."""
    n = 24 + len(moment) + 8
    return b"XGEXACT\0" + struct.pack("<IIQ", 1, 0, len(moment)) + moment + struct.pack("<Q", n)


class MacTest(TestCase):
    """statecheck.sign: a test key's MAC where the game puts its installation's (statefile.h)."""

    def setUp(self):
        self.tmp = TemporaryDirectory()
        self.key = statecheck.test_key(Path(self.tmp.name) / "state.key")

    def tearDown(self):
        self.tmp.cleanup()

    def test_key_file(self):
        path = Path(self.tmp.name) / "state.key"
        self.assertEqual(32, len(self.key))
        self.assertEqual(0o600, path.stat().st_mode & 0o777)  # as the game wants a key file (statefile.c keyRead)
        self.assertEqual(self.key, statecheck.test_key(path))  # made once

    def test_sign_adds_a_section(self):
        body = b"\x08mem.heap\x04\x00\x00\x00abcd"
        data = state_file(body)
        self.assertIsNone(statecheck.mac_section(data))
        out = statecheck.sign(data, self.key)
        start, end = statecheck.mac_section(out)
        self.assertEqual((statecheck.HEADER_SIZE + 5, statecheck.HEADER_SIZE + 5 + 56), (start, end))
        self.assertEqual(statecheck.thumb_end(out), end)
        self.assertTrue(statecheck.signed(out, self.key))
        self.assertFalse(statecheck.signed(out, os.urandom(32)))
        self.assertFalse(statecheck.signed(data, self.key))
        Path(self.tmp.name, "s.xgs").write_bytes(out)
        self.assertEqual(body, statecheck.read_state(Path(self.tmp.name, "s.xgs"))[1])  # the body where it was

    def test_sign_again(self):
        once = statecheck.sign(state_file(b"\x01x\x00\x00\x00\x00"), self.key)
        self.assertEqual(once, statecheck.sign(once, self.key))  # the section re-signed, not another added
        other = os.urandom(32)
        again = statecheck.sign(once, other)
        self.assertEqual(len(once), len(again))
        self.assertTrue(statecheck.signed(again, other))
        self.assertFalse(statecheck.signed(again, self.key))
        damaged = bytearray(once)
        damaged[-1] ^= 1
        self.assertFalse(statecheck.signed(bytes(damaged), self.key))

    def test_exact_moment_before_the_mac(self):
        moment = b"M" * (statecheck.HEADER_SIZE + 10)
        data = state_file(b"\x01x\x00\x00\x00\x00", exact=exact_section(moment), flags=statecheck.FLAG_EXACT)
        out = statecheck.sign(data, self.key)
        self.assertEqual(moment, statecheck.exact_state(out))
        self.assertEqual(statecheck.exact_section(out)[1], statecheck.mac_section(out)[0])
        anchor = statecheck.without_exact(out)
        self.assertIsNone(statecheck.mac_section(anchor))  # the MAC signed the whole file: it goes too
        self.assertIsNone(statecheck.exact_section(anchor))
        self.assertEqual(state_file(b"\x01x\x00\x00\x00\x00"), anchor)

class ExactSectionTest(TestCase):
    """A slot saved between safe points (statefile.h STATE_FLAG_EXACT) with this installation's MAC section after
    its exact section (statefile.c layoutRead: the MAC's 56 bytes end the thumbnail region)."""

    @staticmethod
    def slot(mac: bool) -> tuple[bytes, bytes]:
        moment = statecheck.HEADER_SIZE * b"m" + b"packed moment"
        exact = b"XGEXACT\0" + struct.pack("<IIQ", 1, 0, len(moment)) + moment
        exact += struct.pack("<Q", len(exact) + 8)
        section = (b"XGMAC\0\0\0" + struct.pack("<II", 1, 0) + 32 * b"t" + struct.pack("<Q", 56)) if mac else b""
        thumb = b"thumbnail"
        head = bytearray(statecheck.HEADER_SIZE)
        head[:8] = b"XGSTATE\0"
        struct.pack_into("<I", head, 180, statecheck.FLAG_EXACT | statecheck.FLAG_PORTABLE)
        struct.pack_into("<I", head, 216, len(thumb) + len(exact) + len(section))
        return bytes(head) + thumb + exact + section + b"BODY", moment

    def test_with_and_without_a_mac(self):
        for mac in (False, True):
            data, moment = self.slot(mac)
            self.assertEqual(statecheck.exact_state(data), moment)
            anchor = statecheck.without_exact(data)
            self.assertIsNone(statecheck.exact_section(anchor))
            self.assertEqual(anchor[statecheck.HEADER_SIZE:], b"thumbnailBODY")  # (the MAC gone with it)
            self.assertEqual(struct.unpack_from("<I", anchor, 216)[0], len(b"thumbnail"))

    def test_damaged(self):
        data, _ = self.slot(True)
        data = data.replace(b"XGEXACT", b"XGEXACX")
        with self.assertRaises(ValueError):
            statecheck.exact_section(data)

    def test_with_sign_and_mac(self):
        moment = statecheck.HEADER_SIZE * b"m" + b"packed moment"
        exact = b"XGEXACT\0" + struct.pack("<IIQ", 1, 0, len(moment)) + moment
        exact += struct.pack("<Q", len(exact) + 8)
        sign = b"XGSIGN\0\0" + struct.pack("<II", 1, 5) + 32 * b"p" + 32 * b"d" + struct.pack("<Q", 0)
        sign += 64 * b"s" + struct.pack("<Q", 160)
        mac = b"XGMAC\0\0\0" + struct.pack("<II", 1, 0) + 32 * b"t" + struct.pack("<Q", 56)
        thumb = b"thumbnail"
        head = bytearray(statecheck.HEADER_SIZE)
        head[:8] = b"XGSTATE\0"
        struct.pack_into("<I", head, 180, statecheck.FLAG_EXACT | statecheck.FLAG_PORTABLE | statecheck.FLAG_SIGNED)
        struct.pack_into("<I", head, 216, len(thumb) + len(exact) + len(sign) + len(mac))
        data = bytes(head) + thumb + exact + sign + mac + b"BODY"
        self.assertIsNotNone(statecheck.sign_section(data))
        self.assertEqual(statecheck.exact_state(data), moment)
        anchor = statecheck.without_exact(data)
        self.assertIsNone(statecheck.sign_section(anchor))
        self.assertIsNone(statecheck.mac_section(anchor))
        self.assertEqual(struct.unpack_from("<I", anchor, 180)[0], statecheck.FLAG_PORTABLE)
        self.assertEqual(anchor[statecheck.HEADER_SIZE:], b"thumbnailBODY")

    def test_ed25519_rfc8032_and_devices_file(self):
        # RFC 8032 Test 1 seed -> pk
        seed = bytes.fromhex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60")
        want_pk = bytes.fromhex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a")
        self.assertEqual(statecheck.ed25519_public_key(seed), want_pk)
        with TemporaryDirectory() as td:
            key = bytes(range(32))
            p = statecheck.write_devices_file(Path(td), key, [(want_pk, 5, "2026.12.26.0", "-".join(("2026", "12", "26")))])
            text = p.read_text(encoding="utf-8")
            self.assertTrue(text.startswith("XGDEVICES 1\n"))
            self.assertIn(f"{want_pk.hex()}\t5\t2026.12.26.0\t2026-12-26\n", text)
            self.assertIn("\nMAC ", text)


class StateOutputTest(TestCase):
    def setUp(self):
        tmp = TemporaryDirectory(dir=statecheck.ROOT)
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.slot = self.root / "slot1.xgs"
        self.key = self.root / "test.key"
        self.key.write_bytes(bytes(range(statecheck.MAC_KEY_SIZE)))
        self.data = state_file(b"anchor", exact=exact_section(state_file(b"moment", thumb=b"")),
                               flags=statecheck.FLAG_PORTABLE | statecheck.FLAG_EXACT)
        self.slot.write_bytes(self.data)
        self.neighbour = self.root / "slot1.xgs.tmp"
        self.neighbour.write_bytes(b"busy")

    def args(self, out=None):
        return SimpleNamespace(file=self.slot, out=out, key=self.key)

    def check_files(self, *outputs):
        self.assertEqual({self.slot, self.key, self.neighbour, *outputs}, set(self.root.iterdir()))
        self.assertEqual(b"busy", self.neighbour.read_bytes())

    def check_failure(self, fault, code):
        for cmd, out in ((statecheck.cmd_sign, None), (statecheck.cmd_sign, self.slot),
                         (statecheck.cmd_anchor, self.slot), (statecheck.cmd_exact, self.slot)):
            with self.subTest(command=cmd.__name__, default=out is None):
                self.slot.write_bytes(self.data)
                with fault, self.assertRaises(OSError) as error:
                    cmd(self.args(out))
                self.assertEqual(code, error.exception.errno)
                self.assertEqual(self.data, self.slot.read_bytes())
                self.check_files()

    def test_partial_write(self):
        # Path.write_bytes and os.fdopen both open their streams through io.open.
        real_open = io.open

        @contextmanager
        def full_disk(*args, **kwargs):
            with real_open(*args, **kwargs) as f:
                if not f.writable():
                    yield f
                    return
                write = f.write

                def partial(data):
                    self.assertEqual(12, write(data[:12]))
                    raise OSError(errno.ENOSPC, "disk full")

                with patch.object(f, "write", partial):
                    yield f

        self.check_failure(patch.object(io, "open", full_disk), errno.ENOSPC)

    def test_sync_failure(self):
        self.check_failure(patch.object(os, "fsync", side_effect=OSError(errno.EIO, "sync failed")), errno.EIO)

    def test_close_failure(self):
        real_fdopen = os.fdopen

        @contextmanager
        def fail_close(*args, **kwargs):
            with real_fdopen(*args, **kwargs) as f:
                yield f
            raise OSError(errno.EIO, "close failed")

        self.check_failure(patch.object(os, "fdopen", fail_close), errno.EIO)

    def test_replace_failure(self):
        def fail(staged, destination):
            self.assertEqual(self.slot, destination)
            self.assertEqual(self.slot.parent, Path(staged).parent)
            raise OSError(errno.EIO, "replace failed")

        self.check_failure(patch.object(os, "replace", fail), errno.EIO)

    def test_sign_and_permissions(self):
        out = self.root / "signed.xgs"
        key = self.key.read_bytes()
        self.assertEqual(0, statecheck.cmd_sign(self.args(out)))
        self.assertEqual(statecheck.sign(self.data, key), out.read_bytes())
        self.assertTrue(statecheck.signed(out.read_bytes(), key))
        self.assertEqual(self.data, self.slot.read_bytes())
        self.assertEqual(self.slot.stat().st_mode & 0o777, out.stat().st_mode & 0o777)
        self.check_files(out)

        self.slot.chmod(0o640)
        self.assertEqual(0, statecheck.cmd_sign(self.args()))
        self.assertTrue(statecheck.signed(self.slot.read_bytes(), key))
        self.assertEqual(out.read_bytes(), self.slot.read_bytes())
        self.assertEqual(0o640, self.slot.stat().st_mode & 0o777)
        self.check_files(out)

    def test_extract_through_symlink(self):
        target = self.root / "out.xgs"
        link = self.root / "link.xgs"
        link.symlink_to(target.name)
        for cmd, extract in ((statecheck.cmd_exact, statecheck.exact_state),
                             (statecheck.cmd_anchor, statecheck.without_exact)):
            with self.subTest(command=cmd.__name__):
                self.assertEqual(0, cmd(self.args(link)))
                self.assertTrue(link.is_symlink())
                self.assertEqual(extract(self.data), target.read_bytes())
                self.assertEqual(self.data, self.slot.read_bytes())
                self.check_files(link, target)

    def test_no_exact_section(self):
        anchor = statecheck.without_exact(self.data)
        self.slot.write_bytes(anchor)
        for out in (self.slot, self.root / "absent.xgs"):
            with self.subTest(out=out), redirect_stderr(StringIO()) as errors:
                self.assertEqual(1, statecheck.cmd_exact(self.args(out)))
                self.assertEqual(f"{self.slot}: no exact section\n", errors.getvalue())
                self.assertEqual(anchor, self.slot.read_bytes())
                self.check_files()

    @skipUnless(hasattr(os, "mkfifo"), "requires a named pipe")
    def test_pipe_output(self):
        pipe = self.root / "pipe"
        os.mkfifo(pipe)
        with os.fdopen(os.open(pipe, os.O_RDONLY | os.O_NONBLOCK), "rb") as reader:
            self.assertEqual(0, statecheck.cmd_anchor(self.args(pipe)))
            self.assertEqual(statecheck.without_exact(self.data), reader.read())
        self.assertTrue(pipe.is_fifo())
        self.check_files(pipe)


class AddressesTest(TestCase):
    """Address randomisation (xg-89ft.12): what the gates' --aslr modes read, and the fixed addresses of the
    runs here that compare states byte for byte."""

    def test_runs_ask_for_fixed_addresses(self):
        with TemporaryDirectory() as tmp, patch.object(statecheck, "executable", return_value=(["true"], None)), \
                patch.object(statecheck.subprocess, "run") as run:
            run.return_value.returncode = 0
            statecheck.run_port(Path(tmp), Path(tmp) / "out", "us1", 10, {})
            self.assertEqual(run.call_args.kwargs["env"]["XG_FIXED_ADDRESSES"], "1")
            statecheck.run_port(Path(tmp), Path(tmp) / "out", "us1", 10, {"XG_FIXED_ADDRESSES": ""})
            self.assertEqual(run.call_args.kwargs["env"]["XG_FIXED_ADDRESSES"], "")

    def test_position_independent(self):
        with TemporaryDirectory() as tmp:
            def elf(e_type):
                path = Path(tmp) / f"elf{e_type}"
                path.write_bytes(b"\x7fELF\x02\x01\x01" + bytes(9) + e_type.to_bytes(2, "little") + bytes(46))
                return path
            self.assertTrue(statecheck.position_independent(elf(3)))  # ET_DYN: a PIE
            self.assertFalse(statecheck.position_independent(elf(2)))  # ET_EXEC: -no-pie
            (Path(tmp) / "short").write_bytes(b"\x7fELF")
            self.assertFalse(statecheck.position_independent(Path(tmp) / "short"))

    def test_load_bias_line(self):
        """stateportable.c ownSchema's line, a path with spaces and parentheses in it."""
        log = ("vk: ready\nstate: schema 0123456789abcdef (/a b (c)/xenogears.xgschema, image "
               "4e2e9d20c61d5acb83db41d9800129c6, load bias 55d1f2a00000) read in 48 ms\n")
        m = statecheck.LOAD_BIAS.search(log)
        self.assertEqual((m.group(1), int(m.group(2), 16)), ("4e2e9d20c61d5acb83db41d9800129c6", 0x55D1F2A00000))
        self.assertIsNone(statecheck.LOAD_BIAS.search("state: schema 0123 (x, image 12, load bias 0) read\n"))

    def test_schema_image_id_in_either_form(self):
        text = b'{"version": "us", "exe": "xenogears", "image": {"format": "elf", "id": "' + b"ab" * 16 + b'"}}'
        with TemporaryDirectory() as tmp:
            plain, packed, none = Path(tmp) / "s.json", Path(tmp) / "s.xgschema", Path(tmp) / "old.xgschema"
            plain.write_bytes(text)
            packed.write_bytes(statecheck.schema_file(text))
            none.write_bytes(statecheck.schema_file(b'{"version": "us"}'))
            self.assertEqual(statecheck.schema_image_id(plain), "ab" * 16)
            self.assertEqual(statecheck.schema_image_id(packed), "ab" * 16)
            self.assertIsNone(statecheck.schema_image_id(none))
            none.write_bytes(b"XGSCHEMA")  # (cut short)
            self.assertIsNone(statecheck.schema_image_id(none))

    def test_randomisation_off(self):
        def reads(va_space, persona):
            def read_text(path, *a, **k):
                return va_space if "randomize_va_space" in str(path) else persona
            return patch.object(statecheck.Path, "read_text", read_text)
        with reads("2\n", "00000000\n"):
            self.assertIsNone(statecheck.randomisation_off())
        with reads("0\n", "00000000\n"):
            self.assertIn("randomize_va_space is 0", statecheck.randomisation_off())
        with reads("2\n", "00040000\n"):
            self.assertIn("ADDR_NO_RANDOMIZE", statecheck.randomisation_off())


class InventoryTest(TestCase):
    classified = "0 l O .bss 4 ticks\n"
    constants = "0 l O .rodata 4 limit\n0 l O .data.rel.ro 8 names\n"

    def run_inventory(self, objects):
        with TemporaryDirectory(dir=statecheck.ROOT) as tmp:
            root = Path(tmp)
            inv = root / "port/src/system/savestate_inventory.txt"
            inv.parent.mkdir(parents=True)
            inv.write_text("timer.c ticks state\n")
            objdir = root / "CMakeFiles/platform.dir/src"
            objdir.mkdir(parents=True)

            def fake_run(cmd, **kwargs):
                self.assertEqual(cmd[:2], ["objdump", "-t"])
                code, stdout, stderr = objects[Path(cmd[2]).relative_to(objdir).as_posix()]
                return SimpleNamespace(returncode=code, stdout=stdout, stderr=stderr)

            output = StringIO()
            with patch.object(statecheck, "ROOT", root), \
                    patch.object(Path, "rglob", return_value=[objdir / name for name in objects]), \
                    patch.object(statecheck.subprocess, "run", side_effect=fake_run), redirect_stdout(output):
                status = statecheck.cmd_inventory(SimpleNamespace(build=tmp))
            return status, output.getvalue()

    def test_objdump_failure_with_classified_sibling(self):
        status, output = self.run_inventory({
            "timer.c.o": (0, self.classified, ""),
            "video/broken.c.o": (1, "", "file format not recognized\n"),
        })
        self.assertNotEqual(status, 0)
        self.assertIn("video/broken.c.o", output)
        self.assertIn("file format not recognized", output)

    def test_no_objects(self):
        status, output = self.run_inventory({})
        self.assertNotEqual(status, 0)
        self.assertIn("no object files", output)

    def test_no_writable_statics(self):
        status, output = self.run_inventory({"constants.c.o": (0, self.constants, ""), "empty.c.o": (0, "", "")})
        self.assertNotEqual(status, 0)
        self.assertIn("no writable statics", output)

    def test_classified_with_constants_only_object(self):
        status, output = self.run_inventory({
            "constants.c.o": (0, self.constants, ""),
            "timer.c.o": (0, self.classified, ""),
        })
        self.assertEqual(status, 0)
        self.assertEqual(output, "statevars: 1 statics in 1 files (1 saved), 0 unclassified\n")

    def test_intermediate_code_alone_is_refused(self):
        status, output = self.run_inventory({
            "timer.c.o": (0, self.classified, ""),
            "video/slim.c.o": (0, "0000000000000001       O *COM*\t0000000000000001 __gnu_lto_slim\n", ""),
        })
        self.assertNotEqual(status, 0)
        self.assertIn("video/slim.c.o holds GCC's intermediate code alone", output)
        self.assertIn("-DXG_FAT_LTO=ON", output)

    def test_unclassified_static(self):
        status, output = self.run_inventory({"other.c.o": (0, "0 l O .data 4 unknown\n", "")})
        self.assertNotEqual(status, 0)
        self.assertIn("unclassified: other.c unknown", output)


class EngineDiffExitStatusTest(TestCase):
    def run_cli(self, captures, *options):
        def fake_run(build, out, disc, quit_at, env):
            for name, data in captures.items():
                path = out / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(data)
            return 7

        with TemporaryDirectory(dir=engine_diff.ROOT) as tmp:
            root = Path(tmp)
            argv = ["engine_diff.py", "--a", str(root / "original"), "--b", str(root / "enhanced"),
                    "--out", str(root / "out"), "--scene", "field", "--vblanks", "10", *options]
            output = StringIO()
            with patch.object(sys, "argv", argv), redirect_stdout(output), \
                    patch.object(engine_diff.sc, "run_port", side_effect=fake_run) as run_port:
                status = engine_diff.main()
            self.assertEqual(run_port.call_count, 2)
            return status, output.getvalue()

    def test_shared_exit_without_captures_differs(self):
        status, output = self.run_cli({})
        self.assertEqual(status, 1)
        self.assertIn("field: DIFFERS\n  no comparison evidence:", output)

    def test_shared_exit_with_matching_logs_is_noted(self):
        status, output = self.run_cli({"invariants.log": b"v 1 m 1\n", "sweep.log": b"F 1 1\n"})
        self.assertEqual(status, 0)
        self.assertIn("field: same\n  note: both exited 7\n", output)

    def test_ignored_audio_does_not_count(self):
        status, output = self.run_cli({"audio.pcm": b"\x00\x01"}, "--ignore", "audio")
        self.assertEqual(status, 1)
        self.assertIn("field: DIFFERS\n  no comparison evidence:", output)

    def test_matching_audio_counts(self):
        status, output = self.run_cli({"audio.pcm": b"\x00\x01"})
        self.assertEqual(status, 0)
        self.assertIn("field: same\n  note: both exited 7\n", output)

    def test_out_of_range_frames_and_empty_audio_do_not_count(self):
        status, output = self.run_cli({"frames/frame_11.png": b"", "audio.pcm": b""})
        self.assertEqual(status, 1)
        self.assertIn("field: DIFFERS\n  no comparison evidence:", output)

    def test_matching_frames_count_when_enabled(self):
        captures = {"frames/frame_10.png": b""}
        with patch.object(engine_diff.sc, "png_pixels_hash", return_value="same pixels"):
            status, output = self.run_cli(captures)
        self.assertEqual(status, 0)
        self.assertIn("field: same\n  note: both exited 7\n", output)

        status, output = self.run_cli(captures, "--ignore", "frames")
        self.assertEqual(status, 1)
        self.assertIn("field: DIFFERS\n  no comparison evidence:", output)


class EngineDiffLogTest(TestCase):
    def test_equal_length_position_tolerance(self):
        with TemporaryDirectory() as tmp:
            a, b = Path(tmp) / "a.log", Path(tmp) / "b.log"
            a_field = "v 101 m 1 gs 0000000000000001 p 7 -12 4 -8\n"
            b_field = "v 101 m 1 gs 0000000000000001 p 7 -10 3 -7\n"
            a_world = "v 102 m 3 gs 0000000000000002 w -13 4 -8 000000000000000b"
            b_world = "v 102 m 3 gs 0000000000000002 w -14 6 -10 000000000000000b"
            a.write_text(a_field + a_world + "\n")
            b.write_text(b_field + b_world + "\n")

            self.assertIsNone(engine_diff.log_diff(a, b, "invariants", tolerate=2))

            b_world = "v 102 m 3 gs 0000000000000002 w -14 6 -11 000000000000000b"
            b.write_text(b_field + b_world + "\n")
            self.assertEqual(
                f"invariants: line 2 of 2/2:\n    a: {a_world}\n    b: {b_world}",
                engine_diff.log_diff(a, b, "invariants", tolerate=2),
            )

    def test_vblank_id_stays_exact_with_tolerance(self):
        with TemporaryDirectory() as tmp:
            a, b = Path(tmp) / "a.log", Path(tmp) / "b.log"
            prefix = "v 101 m 3 gs 0000000000000001 w -12 4 8 000000000000000a\n"
            a_world = "v 102 m 3 gs 0000000000000001 w -13 4 8 000000000000000b"
            b_world = "v 103 m 3 gs 0000000000000001 w -14 4 8 000000000000000b"
            a.write_text(prefix + a_world + "\n")
            b.write_text(prefix + b_world + "\n")

            self.assertEqual(
                f"invariants: line 2 of 2/2:\n    a: {a_world}\n    b: {b_world}",
                engine_diff.log_diff(a, b, "invariants", tolerate=2),
            )

    def test_field_actor_id_stays_exact_with_tolerance(self):
        with TemporaryDirectory() as tmp:
            a, b = Path(tmp) / "a.log", Path(tmp) / "b.log"
            a_field = "v 101 m 1 gs 0000000000000001 p 7 -12 4 -8"
            b_field = "v 101 m 1 gs 0000000000000001 p 7 -11 3 -7"
            a.write_text(a_field + "\n")
            b.write_text(b_field + "\n")

            self.assertIsNone(engine_diff.log_diff(a, b, "invariants", tolerate=2))

            b_field = "v 101 m 1 gs 0000000000000001 p 8 -11 3 -7"
            b.write_text(b_field + "\n")
            self.assertEqual(
                "invariants: line 1 of 1/1:\n"
                "    a: v 101 m 1 gs 0000000000000001 p 7 -12 4 -8\n"
                "    b: v 101 m 1 gs 0000000000000001 p 8 -11 3 -7",
                engine_diff.log_diff(a, b, "invariants", tolerate=2),
            )

    def test_extra_sample_after_identical_prefix(self):
        with TemporaryDirectory() as tmp:
            short, long = Path(tmp) / "short.log", Path(tmp) / "long.log"
            prefix = b"v 101 m 3 gs 0000000000000001 w -12 4 8 000000000000000a\n"
            extra = b"v 102 m 3 gs 0000000000000001 w -13 4 8 000000000000000b\n"
            short.write_bytes(prefix)
            long.write_bytes(prefix + extra)

            self.assertEqual(
                "invariants: 1 vs 2 lines (the first 1 equal)",
                engine_diff.log_diff(short, long, "invariants"),
            )
            self.assertEqual(
                "invariants: 2 vs 1 lines (the first 1 equal)",
                engine_diff.log_diff(long, short, "invariants"),
            )

    def test_first_difference_after_tolerated_position(self):
        with TemporaryDirectory() as tmp:
            a, b = Path(tmp) / "a.log", Path(tmp) / "b.log"
            a.write_text(
                "v 101 m 3 gs 0000000000000001 w -12 4 8 000000000000000a\n"
                "v 102 m 3 gs 0000000000000001 w -13 4 8 000000000000000b\n"
                "v 103 m 3 gs 0000000000000001 w -14 4 8 000000000000000c\n"
            )
            b.write_text(
                "v 101 m 3 gs 0000000000000001 w -10 4 8 000000000000000a\n"
                "v 102 m 3 gs 0000000000000002 w -13 4 8 000000000000000b\n"
                "v 103 m 3 gs 0000000000000001 w -11 4 8 000000000000000c\n"
            )
            self.assertEqual(
                "invariants: line 2 of 3/3:\n"
                "    a: v 102 m 3 gs 0000000000000001 w -13 4 8 000000000000000b\n"
                "    b: v 102 m 3 gs 0000000000000002 w -13 4 8 000000000000000b",
                engine_diff.log_diff(a, b, "invariants", tolerate=2),
            )
            self.assertEqual(
                "invariants: line 1 of 3/3:\n"
                "    a: v 101 m 3 gs 0000000000000001 w -12 4 8 000000000000000a\n"
                "    b: v 101 m 3 gs 0000000000000001 w -10 4 8 000000000000000a",
                engine_diff.log_diff(a, b, "invariants", tolerate=0),
            )


    def test_card_write_sector_difference_after_tolerated_position(self):
        with TemporaryDirectory() as tmp:
            a, b = Path(tmp) / "a.log", Path(tmp) / "b.log"
            a_world = "v 101 m 3 gs 0000000000000001 w -12 4 8 000000000000000a\n"
            b_world = "v 101 m 3 gs 0000000000000001 w -10 4 8 000000000000000a\n"
            card_write = "c 101 0 64 000000000000000b\n"
            a.write_text(a_world + card_write)
            b.write_text(b_world + card_write)

            self.assertIsNone(engine_diff.log_diff(a, b, "invariants", tolerate=2))

            b.write_text(b_world + "c 101 0 65 000000000000000b\n")
            self.assertEqual(
                "invariants: line 2 of 2/2:\n"
                "    a: c 101 0 64 000000000000000b\n"
                "    b: c 101 0 65 000000000000000b",
                engine_diff.log_diff(a, b, "invariants", tolerate=2),
            )

    def test_missing_world_hash_with_position_tolerance(self):
        with TemporaryDirectory() as tmp:
            a, b = Path(tmp) / "a.log", Path(tmp) / "b.log"
            a.write_text("v 101 m 3 gs 0000000000000001 w -12 4 8 000000000000000a\n")
            b.write_text("v 101 m 3 gs 0000000000000001 w -10 4 8 000000000000000a\n")

            self.assertIsNone(engine_diff.log_diff(a, b, "invariants", tolerate=2))

            b.write_text("v 101 m 3 gs 0000000000000001 w -10 4 8\n")
            self.assertEqual(
                "invariants: line 1 of 1/1:\n"
                "    a: v 101 m 3 gs 0000000000000001 w -12 4 8 000000000000000a\n"
                "    b: v 101 m 3 gs 0000000000000001 w -10 4 8",
                engine_diff.log_diff(a, b, "invariants", tolerate=2),
            )


if __name__ == "__main__":
    main()
