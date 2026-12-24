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


def heap_state(base, blocks, arena):
    """In-memory chunks for statecanon's heap and sound arena readers."""
    first = base + su.cn.HEAP_HEADER
    heap = bytearray()
    for owner, payload in blocks:
        nxt = first + len(heap) + su.cn.HEAP_HEADER + len(payload)
        heap += struct.pack("<QII", nxt, owner << 21, 0) + payload
    heap += struct.pack("<QII", 0, 1 << 21, 0)  # end marker

    bss_base = base + len(heap)
    bss = bytearray(struct.pack("<Q8x", first))
    names = {"heapFirstBlockData": {"addr": bss_base}}
    if arena:
        start = bss_base + len(bss)
        for i, payload in enumerate(arena):
            end = bss_base + len(bss) + su.cn.ARENA_HEADER + len(payload)
            nxt = end if i + 1 < len(arena) else 0
            bss += struct.pack("<8xQQ8x", end, nxt) + payload
        names["pcSoundArena"] = {"addr": start, "size": bss_base + len(bss) - start}
    schema = SimpleNamespace(regions={"heapArena": (base, base + len(heap))}, by_name=names,
                             sections={"main.bss": (bss_base, bss_base + len(bss))},
                             fn_identity=lambda v: "callback")
    return schema, {"mem.heap": heap, "mem.main.bss": bss}


def heap_pair(a=(), b=(), arena_a=(), arena_b=()):
    p = pair(0x400000, 0x2000000, 0x1000000)
    p.sa, p.da = heap_state(0x500000, a, arena_a)
    p.sb, p.db = heap_state(0x500000 + p.shift, b, arena_b)
    p.sites = SimpleNamespace(lookup=lambda callers: {c: ("alloc", "heap.c", 1) for c in callers})
    p.found, p.every = {}, None
    return p


class BlockScanTest(TestCase):
    word_a = struct.pack("<4xI8x", 0x401234)
    word_b = struct.pack("<4xI8x", 0x1401234)

    def check_pointer_slots(self, bias_a, bias_b):
        p = pair(bias_a + 0x400000, bias_a + 0x2000000, bias_b - bias_a)
        v = bias_a + 0x401234
        p.sa = SimpleNamespace(regions={}, fn_identity=lambda addr: "callback" if addr == v else None)
        p.enc = su.cn.Encoder(p.sa)
        for spec in ("ptrs", "otags"):
            inside = f"inside {spec} slot"
            for label, start, off, path in (
                ("heap", 0, 0, None),
                ("heap", 0, 4, inside),
                ("heap", 0, 8, "bytes at the block's end"),
                ("arena", 4, 4, None),
                ("arena", 4, 8, inside),
            ):
                with self.subTest(spec=spec, start=start, off=off):
                    p.found, p.every = {}, None
                    a, b = bytearray(16), bytearray(16)
                    struct.pack_into("<Q", a, off, v)
                    struct.pack_into("<Q", b, off, v + p.shift)
                    parts = su.cn.block_layout(p.sa, a, 0, len(a), None, [(start, spec, 1)])
                    blocks = [{"user": 10, "data": 0, "size": len(a), "parts": parts}]
                    p.scan_blocks(label, blocks, a, 0, blocks, b, 0, lambda x: ("alloc", None))
                    expected = [] if path is None else [
                        su.Finding(label, "alloc", path, 1, f"+{off:#x} = {v:#x} (callback)")]
                    self.assertEqual(list(p.found.values()), expected)

    def test_fixed_pointer_slots(self):
        self.check_pointer_slots(0, 0x1000000)

    def test_aslr_pointer_slots(self):
        self.check_pointer_slots(0x55D1F2A00000, 0x7F3A5C400000)

    def check_primitive_links(self, bias_a, bias_b):
        p = pair(bias_a + 0x400000, bias_a + 0x2000000, bias_b - bias_a)
        stack, v = bias_a + 0x500000, bias_a + 0x401234
        p.sa = SimpleNamespace(regions={"gameStack": (stack, stack + 0x1000)},
                               fn_identity=lambda addr: "callback" if addr == v else None)
        p.enc = su.cn.Encoder(p.sa)

        def prim(link=su.cn.PRIM_LINK, payload=0, count=2):
            return struct.pack("<QQ", (count << 56) | link, payload)

        link = stack + 0x500
        moved = link + p.shift
        stack_hit = [su.Finding("stack", "alloc", "prims", 1, f"+0x0: {link:#x} -> the game stack +0x500")]
        words = [su.Finding("heap", "alloc", "primitive words", 1, f"+0x8 = {v:#x} (callback)")]
        high = 2 << 56
        for case, a, b, expected in (
            ("stack", prim(link), prim(moved), stack_hit),
            ("known", prim(v), prim(v + p.shift), []),
            ("end", prim(), prim(), []),
            ("payload", prim(payload=v), prim(payload=v + p.shift), words),
            ("high byte", prim(payload=high | v), prim(payload=high | (v + p.shift)), words if p.width == 4 else []),
            ("count zero", prim(link, count=0), prim(moved, count=0), stack_hit),
            ("zero tag", bytes(16), bytes(16), []),
            ("unmoved", prim(link), prim(link), []),
        ):
            with self.subTest(case=case, shift=p.shift):
                p.found, p.every = {}, None
                parts = su.cn.block_layout(p.sa, a, 0, len(a), "prims", [])
                blocks = [{"user": 10, "data": 0, "size": len(a), "parts": parts}]
                p.scan_blocks("heap", blocks, a, 0, blocks, b, 0, lambda x: ("alloc", None))
                self.assertEqual(list(p.found.values()), expected)

    def test_fixed_primitive_links(self):
        self.check_primitive_links(0, 0x1000000)

    def test_aslr_primitive_links(self):
        self.check_primitive_links(0x55D1F2A00000, 0x7F3A5C400000)
        self.check_primitive_links(0x7F3A5C400000, 0x55D1F2A00000)

    def test_live_payloads_across_free_slots(self):
        a = [(10, self.word_a), (0, bytes(16))]
        b = [(0, bytes(16)), (10, self.word_b)]
        for left, right in ((a, b), (a[::-1], b[::-1])):
            with self.subTest(first_owner=left[0][0]):
                p = heap_pair(left, right)
                p.scan_heap()
                self.assertEqual(list(p.found.values()), [
                    su.Finding("heap", "alloc (heap.c)", "bytes at the block's end", 1,
                               "+0x4 = 0x401234 (callback)")])

    def test_extra_free_block_between_live_blocks(self):
        p = heap_pair([(10, bytes(32)), (0, bytes(16)), (10, self.word_a)], [(10, bytes(32)), (10, self.word_b)])
        p.scan_heap()
        self.assertEqual([(f.kind, f.count) for f in p.found.values()], [("heap", 1)])

    def test_free_bytes_and_end_markers_are_not_scanned(self):
        p = heap_pair()
        blocks = [{"user": 0, "data": 0, "size": 16}, {"user": 1, "data": 16, "size": 0, "end": True}]
        with patch.object(p, "candidates", wraps=p.candidates) as candidates:
            p.scan_blocks("heap", blocks, self.word_a, 0, blocks, self.word_b, 0, None)
        candidates.assert_not_called()
        self.assertEqual(p.found, {})

    def test_different_live_counts(self):
        p = heap_pair([(10, bytes(16)), (0, bytes(16))], [(10, bytes(16)), (10, bytes(16))])
        with self.assertRaisesRegex(su.ScanError, r"heap: live block counts differ .*\(1, 2\)"):
            p.scan_heap()

    def test_different_live_sizes(self):
        p = heap_pair([(10, bytes(16)), (0, bytes(32))], [(0, bytes(16)), (10, bytes(32))])
        with self.assertRaisesRegex(su.ScanError, r"heap: block sizes differ .*\(16, 32\)"):
            p.scan_heap()

    def test_different_arena_lengths(self):
        head, longer = [b""], [b"", bytes(16)]
        for a, b in ((head, longer), (longer, head)):
            with self.subTest(blocks_a=len(a)):
                p = heap_pair(arena_a=a, arena_b=b)
                message = rf"arena: live block counts differ .*\({len(a)}, {len(b)}\)"
                with self.assertRaisesRegex(su.ScanError, message):
                    p.scan_heap()

    def test_different_arena_sizes(self):
        p = heap_pair(arena_a=[b"", bytes(16)], arena_b=[b"", bytes(32)])
        with self.assertRaisesRegex(su.ScanError, r"arena: block sizes differ .*\(16, 32\)"):
            p.scan_heap()

    def test_one_arena_missing(self):
        for a, b, missing in (([], [b""], "A"), ([b""], [], "B")):
            with self.subTest(missing=missing):
                p = heap_pair(arena_a=a, arena_b=b)
                with self.assertRaisesRegex(su.ScanError, f"arena missing in layout {missing}"):
                    p.scan_heap()

    def test_both_arenas_absent(self):
        p = heap_pair()
        p.scan_heap()
        self.assertEqual(p.found, {})

    def test_identical_chains(self):
        p = heap_pair([(10, self.word_a)], [(10, self.word_b)], arena_a=[b"", self.word_a],
                      arena_b=[b"", self.word_b])
        p.scan_heap()
        self.assertEqual(list(p.found.values()), [
            su.Finding("heap", "alloc (heap.c)", "bytes at the block's end", 1, "+0x4 = 0x401234 (callback)"),
            su.Finding("arena", "arena block without a type", "bytes at the block's end", 1,
                       "+0x4 = 0x401234 (callback)")])


def host_pair(a, b):
    p = pair(0x400000, 0x2000000, 0x1000000)
    p.sa = SimpleNamespace(parts={}, regions={}, fn_identity=lambda v: "callback")
    p.ca, p.cb = a, b
    p.found, p.every = {}, None
    return p


class HostScanTest(TestCase):
    # wideStateIoImpl's Live: bucket, padding, key, packet.
    packet_a = struct.pack("<i4xQ40x", 1, 0x408010)
    packet_b = struct.pack("<i4xQ40x", 1, 0x1408010)

    def test_missing_tag_or_repeated_occurrence(self):
        chunk = ("wide.wd.arenaMem", b"")
        for short, long in (([], [chunk]), ([chunk], [chunk, chunk])):
            for a, b, missing in ((short, long, "A"), (long, short, "B")):
                with self.subTest(occurrence=len(long), missing=missing):
                    with self.assertRaisesRegex(su.ScanError, rf"wide\.wd\.arenaMem: .*missing in layout {missing}"):
                        host_pair(a, b).scan_host()

    def test_different_packet_counts(self):
        for na, nb in ((1, 2), (2, 1)):
            with self.subTest(records_a=na):
                a, b = self.packet_a * na, self.packet_b * nb
                p = host_pair([("wide.wd.packets", a)], [("wide.wd.packets", b)])
                with self.assertRaisesRegex(su.ScanError, rf"wide\.wd\.packets: .*\({len(a)}, {len(b)}\)"):
                    p.scan_host()

    def test_moved_packet_key(self):
        p = host_pair([("wide.wd.packets", self.packet_a)], [("wide.wd.packets", self.packet_b)])
        p.scan_host()
        self.assertEqual(list(p.found.values()), [
            su.Finding("host", "wide.wd.packets", "+0x8", 1, "+0x8 = 0x408010 (callback) (a raw chunk)")])

    def test_repeated_tag_by_occurrence(self):
        tag = "wide.wd.arenaMem"
        other = ("mem.scratchpad", bytes(16))
        p = host_pair([(tag, b""), other, (tag, self.packet_a)], [other, (tag, b""), (tag, self.packet_b)])
        p.scan_host()
        self.assertEqual(list(p.found.values()), [
            su.Finding("host", tag, "+0x8", 1, "+0x8 = 0x408010 (callback) (a raw chunk)")])

    def test_stack_heap_and_module_chunks_ignored(self):
        for tag in (*su.cn.STACK_CHUNKS, "mem.heap", "mem.main.data", "mem.main.bss"):
            a, b = [(tag, self.packet_a)], [(tag, self.packet_b)]
            for ca, cb in ((a, []), ([], b), (a, [(tag, self.packet_b * 2)]), (a, b)):
                with self.subTest(tag=tag, ca=ca, cb=cb):
                    p = host_pair(ca, cb)
                    p.scan_host()
                    self.assertEqual(p.found, {})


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


class UntypedSitesTest(TestCase):
    def sites(self, source):
        schema = SimpleNamespace(
            types={"1": {"k": "struct", "fields": [{"type": "2"}]}, "2": {"k": "int"},
                   "3": {"k": "otag", "name": "OTag"}, "4": {"k": "addr", "name": "uptr"},
                   "5": {"k": "struct", "fields": [{"type": "6"}]}, "6": {"k": "ptr"}},
            type_names={"Plain": "1", "Linked": "5"},
        )
        with TemporaryDirectory() as tmp, patch.object(su, "ROOT", Path(tmp)):
            (su.ROOT / "alloc.c").write_text(source)
            return [(x["file"], x["line"], x["types"]) for x in su.untyped_sites(schema, [su.ROOT])]

    def test_pointer_elements(self):
        self.assertEqual(self.sites("""\
            allocateHeap(n * sizeof(Plain*), 0);
            allocateHeap(PC_HEAP_SIZED(n * sizeof(Plain*), n * 4), 0);
            allocateHeap(sizeof(struct Plain *), 0);
            allocateHeap(sizeof(Unknown**), 0);
            allocateHeap(sizeof(void*), 0);
        """), [("alloc.c", 1, ["Plain*"]), ("alloc.c", 2, ["Plain*"]), ("alloc.c", 3, ["Plain*"]),
               ("alloc.c", 4, ["Unknown**"]), ("alloc.c", 5, ["void*"])])

    def test_address_aliases(self):
        self.assertEqual(self.sites("""\
            allocateHeap(sizeof(OTag), 0);
            allocateHeap(sizeof(uptr), 0);
            allocateHeap(sizeof(sptr), 0);
        """), [("alloc.c", 1, ["OTag"]), ("alloc.c", 2, ["uptr"]), ("alloc.c", 3, ["sptr"])])

    def test_element_types_and_expressions(self):
        self.assertEqual(self.sites("""\
            allocateHeap(sizeof(Plain), 0);
            allocateHeap(sizeof(Plain) * n, 0);
            allocateHeap(sizeof(a * b), 0);
            allocateHeap(offsetof(Plain, member), 0);
            p = (Plain*)allocateHeap(n, 0);
            Plain* q = allocateHeap(n, 0);
            allocateHeap(offsetof(Linked, member), 0);
            p = (Linked*)allocateHeap(n, 0);
            Linked* r = allocateHeap(n, 0);
            allocateHeap(sizeof(Linked) * n, 0);
        """), [("alloc.c", 7, ["Linked"]), ("alloc.c", 8, ["Linked"]), ("alloc.c", 9, ["Linked"]),
               ("alloc.c", 10, ["Linked"])])

    def test_typed_sizes(self):
        self.assertEqual(self.sites("""\
            allocateHeap(PC_HEAP_OF(Plain*, n * sizeof(Plain*)), 0);
            allocateHeap(PC_HEAP_ONE(Plain*, sizeof(Plain*)), 0);
            allocateHeap(PC_HEAP_NAMED(name, sizeof(OTag)), 0);
        """), [])


class SaveCaseTest(TestCase):
    def save_from_log(self, work, line, *, retry=False, missing_slot=False):
        case = SimpleNamespace(asked=700, disc="2", id="disc2", boot_env=dict)
        attempts = 0

        def play(run, disc, end, env):
            nonlocal attempts
            attempts += 1
            run.mkdir()
            states = Path(env["XG_STATE_DIR"])
            states.mkdir()
            slot = states / "slot1.xgs"
            if not missing_slot:
                slot.touch()
            if retry and attempts == 1:
                (run / "port.log").write_text(
                    f"state: saving {slot} at vblank 700 (audio dump frame 1234)\n"
                    f"quit at: vblank {end} (XG_QUIT_AT)\n"
                    "xenogears: quit did not finish in time (stuck in: GPU shutdown), exiting now\n")
                return 1
            (run / "port.log").write_text(f"state: saving {line}\n")
            return 0

        build = SimpleNamespace(exe=Path("fixture/xenogears"), region="us", config="us-original", play=play)
        with (patch.object(su.corpus, "disc_path", return_value=Path("disc.cue")),
              patch.object(su.corpus, "write_pad"),
              patch.object(su.sc, "read_trailer", return_value={"safePoint": 42})):
            result = su.save_case(build, case, work)
        self.assertEqual(attempts, 2 if retry else 1)
        return result

    def test_save_in_path_with_spaces_and_parentheses(self):
        for retry in (False, True):
            with self.subTest(retry=retry), TemporaryDirectory() as tmp:
                work = Path(tmp) / "save in (test)"
                slot = work / "states" / "slot1.xgs"
                line = f"{slot} at vblank 703 (audio dump frame 4567)"
                if retry:
                    line += ", with the safe point of vblank 699"
                self.assertEqual(self.save_from_log(work, line, retry=retry), (slot, 703, 42))

    def test_save_with_bare_slot_name(self):
        with TemporaryDirectory() as tmp:
            work = Path(tmp) / "save"
            self.assertEqual(self.save_from_log(work, "slot1.xgs at vblank 2"),
                             (work / "states" / "slot1.xgs", 2, 42))

    def test_requires_slot_file_and_one_line_naming_slot_one(self):
        with TemporaryDirectory() as tmp:
            work = Path(tmp) / "save in (test)"
            states = work / "states"
            for line, missing_slot in (
                (f"{states}/slot1.xgs at vblank 703", True),
                (f"{states}/slot2.xgs at vblank 703", False),
                (f"{states}/slot11.xgs at vblank 703", False),
                (f"{work}/\nstates/slot1.xgs at vblank 703", False),
                (f"{states}/slot1.xgs\nat vblank 703", False),
            ):
                with self.subTest(line=line), self.assertRaisesRegex(su.ScanError, "no slot saved"):
                    self.save_from_log(work, line, missing_slot=missing_slot)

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
