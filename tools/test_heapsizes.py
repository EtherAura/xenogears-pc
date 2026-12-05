#!/usr/bin/env python3
"""Exercise heap layout classification and default findings with synthetic sites."""

import contextlib
import io
import sys
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from unittest import mock

import heapsizes


class HeapSizesTests(unittest.TestCase):
    def test_default_report_lists_only_literal_allocation_that_grows(self):
        path = Path("synthetic_heap.c")

        def allocation(line, function, target, kind, literals):
            return {
                "file": str(path),
                "line": line,
                "func": function,
                "callee": "allocateHeap",
                "alloc": True,
                "add": [],
                "header": None,
                "kind": kind,
                "lits": literals,
                "types": [f"{target} *"],
            }

        sites = [
            allocation(10, "literal_pointer", "PointerBox", "literal", [4]),
            allocation(20, "literal_fixed", "FixedBox", "literal", [4]),
            allocation(30, "sizeof_pointer", "PointerBox", "sizeof", []),
        ]
        sizes = {
            "PointerBox": {"ps1": 4, "pc": 8},
            "FixedBox": {"ps1": 4, "pc": 4},
        }
        output = io.StringIO()
        with (
            mock.patch.object(sys, "argv", ["heapsizes.py"]),
            mock.patch.object(heapsizes, "sources", return_value=[path]),
            mock.patch.object(heapsizes, "analyse", return_value=(sites, {})),
            mock.patch.object(heapsizes, "probe", return_value=sizes),
            # Keep discovery in-process so its stub needs no worker processes.
            mock.patch.object(heapsizes.concurrent.futures, "ProcessPoolExecutor", ThreadPoolExecutor),
            contextlib.redirect_stdout(output),
        ):
            status = heapsizes.main()

        self.assertEqual(status, 0)
        self.assertEqual([site["verdict"] for site in sites], ["grows", "ok", "ok"])
        *findings, summary = output.getvalue().splitlines()
        self.assertEqual([line for line in findings if line.strip()], [
            "synthetic_heap.c:10: [grows] literal_pointer: allocateHeap(0x4) "
            "PointerBox ps1 0x4 pc 0x8  => (s32)sizeof(PointerBox)",
        ])
        self.assertEqual(summary.rsplit("; ", 1)[-1], "grows 1, ok 2")

    def test_wrapper_header_capacity_depends_on_layout(self):
        path = Path("synthetic_heap.c")

        def allocation(line, function, callee, header):
            return {
                "file": str(path),
                "line": line,
                "func": function,
                "callee": callee,
                "alloc": True,
                "add": [f"sizeof:{header}"],
                "header": header,
                "kind": "literal",
                "lits": [12],
                "types": ["Target *"],
            }

        sites = [
            allocation(10, "spare_capacity", "allocateWithWideHeader", "WideHeader"),
            allocation(20, "short_capacity", "allocateWithFixedHeader", "FixedHeader"),
        ]
        sizes = {
            "Target": {"ps1": 16, "pc": 24},
            "WideHeader": {"ps1": 4, "pc": 16},
            "FixedHeader": {"ps1": 4, "pc": 4},
        }
        output = io.StringIO()
        with (
            mock.patch.object(sys, "argv", ["heapsizes.py"]),
            mock.patch.object(heapsizes, "sources", return_value=[path]),
            mock.patch.object(heapsizes, "analyse", return_value=(sites, {})),
            mock.patch.object(heapsizes, "probe", return_value=sizes) as probe,
            mock.patch.object(heapsizes.concurrent.futures, "ProcessPoolExecutor", ThreadPoolExecutor),
            contextlib.redirect_stdout(output),
        ):
            status = heapsizes.main()

        self.assertEqual(status, 0)
        probe.assert_called_once()
        self.assertEqual(probe.call_args.args[0], str(path))
        self.assertCountEqual(probe.call_args.args[1], ["Target", "WideHeader", "FixedHeader"])
        # The PC wrappers provide 28 and 16 bytes for the same 24-byte target.
        self.assertEqual([site["verdict"] for site in sites], ["ok", "grows"])
        *findings, summary = output.getvalue().splitlines()
        self.assertEqual([line for line in findings if line.strip()], [
            "synthetic_heap.c:20: [grows] short_capacity: allocateWithFixedHeader(0xC) "
            "Target ps1 0x10 pc 0x18  => (s32)sizeof(Target) - (s32)sizeof(FixedHeader)",
        ])
        self.assertEqual(summary.rsplit("; ", 1)[-1], "grows 1, ok 1")


if __name__ == "__main__":
    unittest.main()
