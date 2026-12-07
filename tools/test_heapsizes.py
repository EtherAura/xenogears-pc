#!/usr/bin/env python3
"""Exercise heap allocation discovery and layout findings with synthetic fixtures."""

import contextlib
import io
import json
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from unittest import mock

import heapsizes


class HeapSizesTests(unittest.TestCase):
    def test_analyse_distinguishes_literal_and_sizeof_allocations(self):
        source = (
            "struct SampleBox { int value; };\n"
            "void *allocateHeap(unsigned long size);\n"
            "void sample(void) {\n"
            "    allocateHeap(24);\n"
            "    allocateHeap(sizeof(struct SampleBox));\n"
            "}\n"
        )
        path = Path("synthetic_heap.c")

        def allocation_call(expression, argument):
            return {
                "kind": "CallExpr",
                "range": {"begin": {"file": str(path), "offset": source.index(expression)}},
                "inner": [
                    {
                        "kind": "DeclRefExpr",
                        "referencedDecl": {"kind": "FunctionDecl", "id": "0x1", "name": "allocateHeap"},
                    },
                    argument,
                ],
            }

        ast = {
            "kind": "TranslationUnitDecl",
            "inner": [{
                "kind": "FunctionDecl",
                "name": "sample",
                "inner": [{
                    "kind": "CompoundStmt",
                    "inner": [
                        allocation_call("allocateHeap(24)", {"kind": "IntegerLiteral", "value": "24"}),
                        allocation_call("allocateHeap(sizeof", {
                            "kind": "UnaryExprOrTypeTraitExpr",
                            "name": "sizeof",
                            "argType": {"qualType": "struct SampleBox"},
                        }),
                    ],
                }],
            }],
        }
        result = subprocess.CompletedProcess([], 0, stdout=json.dumps(ast), stderr="")
        with tempfile.TemporaryDirectory(dir=heapsizes.ROOT) as tmp:
            root = Path(tmp)
            (root / path).write_text(source, encoding="utf-8")
            with (
                mock.patch.object(heapsizes, "ROOT", root),
                mock.patch.object(heapsizes.subprocess, "run", return_value=result) as run,
            ):
                sites, _ = heapsizes.analyse(path, "us", "clang", heapsizes.BASE_CALLS)

        run.assert_called_once()
        self.assertCountEqual([site["line"] for site in sites], [4, 5])
        by_line = {site["line"]: site for site in sites}
        self.assertEqual((by_line[4]["kind"], by_line[4]["lits"]), ("literal", [24]))
        self.assertEqual((by_line[5]["kind"], by_line[5]["lits"]), ("sizeof", []))

    def test_analyse_skips_allocation_inside_included_header(self):
        header = (
            "void *allocateHeap(unsigned long size);\n"
            "static inline void *header_alloc(void) { return allocateHeap(0x30); }\n"
        )
        source = (
            '#include "synthetic_heap.h"\n'
            "\n"
            "/* Synthetic caller for the header-skip test. */\n"
            "void sample(void) {\n"
            "    allocateHeap(0x10);\n"
            "}\n"
        )
        path = Path("synthetic_heap.c")
        header_name = "synthetic_heap.h"
        header_offset = header.index("allocateHeap(0x30)")
        source_offset = source.index("allocateHeap(0x10)")
        source_line = source.count("\n", 0, source_offset) + 1
        # The fixture's premise: read as a C offset, the header call lands on another real C line.
        misread_line = source.count("\n", 0, header_offset) + 1
        self.assertLess(header_offset, len(source))
        self.assertNotEqual(misread_line, source_line)
        self.assertTrue(source.splitlines()[misread_line - 1].strip())

        def allocation_call(offset, value):
            # Clang omits 'file' when it matches the previous location, so neither call names one.
            return {
                "kind": "CallExpr",
                "range": {"begin": {"offset": offset}},
                "inner": [
                    {
                        "kind": "DeclRefExpr",
                        "referencedDecl": {"kind": "FunctionDecl", "id": "0x1", "name": "allocateHeap"},
                    },
                    {"kind": "IntegerLiteral", "value": str(value)},
                ],
            }

        ast = {
            "kind": "TranslationUnitDecl",
            "inner": [
                {
                    "kind": "FunctionDecl",
                    "name": "header_alloc",
                    "loc": {
                        "offset": header.index("header_alloc"),
                        "file": header_name,
                        "includedFrom": {"file": str(path)},
                    },
                    "range": {"begin": {"offset": header.index("static")}},
                    "inner": [{
                        "kind": "CompoundStmt",
                        "inner": [allocation_call(header_offset, 0x30)],
                    }],
                },
                {
                    "kind": "FunctionDecl",
                    "name": "sample",
                    "loc": {"offset": source.index("sample"), "file": str(path)},
                    "range": {"begin": {"offset": source.index("void sample")}},
                    "inner": [{
                        "kind": "CompoundStmt",
                        "inner": [allocation_call(source_offset, 0x10)],
                    }],
                },
            ],
        }
        result = subprocess.CompletedProcess([], 0, stdout=json.dumps(ast), stderr="")
        with tempfile.TemporaryDirectory(dir=heapsizes.ROOT) as tmp:
            root = Path(tmp)
            (root / path).write_text(source, encoding="utf-8")
            (root / header_name).write_text(header, encoding="utf-8")
            with (
                mock.patch.object(heapsizes, "ROOT", root),
                mock.patch.object(heapsizes.subprocess, "run", return_value=result) as run,
            ):
                sites, _ = heapsizes.analyse(path, "us", "clang", heapsizes.BASE_CALLS)

        run.assert_called_once()
        self.assertEqual(
            [(site["file"], site["line"], site["kind"], site["lits"], site["src"]) for site in sites],
            [(str(path), source_line, "literal", [16], "allocateHeap(0x10);")],
        )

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

        def fresh_sites():
            return [
                allocation(10, "literal_pointer", "PointerBox", "literal", [4]),
                allocation(20, "literal_fixed", "FixedBox", "literal", [4]),
                allocation(30, "sizeof_pointer", "PointerBox", "sizeof", []),
            ]

        def fresh_sizes():
            return {
                "PointerBox": {"ps1": 4, "pc": 8},
                "FixedBox": {"ps1": 4, "pc": 4},
            }

        def run_report(argv, sites, sizes):
            output = io.StringIO()
            with (
                mock.patch.object(sys, "argv", argv),
                mock.patch.object(heapsizes, "sources", return_value=[path]),
                mock.patch.object(heapsizes, "analyse", return_value=(sites, {})),
                mock.patch.object(heapsizes, "probe", return_value=sizes),
                # Keep discovery in-process so its stub needs no worker processes.
                mock.patch.object(heapsizes.concurrent.futures, "ProcessPoolExecutor", ThreadPoolExecutor),
                contextlib.redirect_stdout(output),
            ):
                status = heapsizes.main()
            return status, output.getvalue()

        grows_row = (
            "synthetic_heap.c:10: [grows] literal_pointer: allocateHeap(0x4) "
            "PointerBox ps1 0x4 pc 0x8  => (s32)sizeof(PointerBox)"
        )

        sites = fresh_sites()
        status, text = run_report(["heapsizes.py"], sites, fresh_sizes())

        self.assertEqual(status, 0)
        self.assertEqual([site["verdict"] for site in sites], ["grows", "ok", "ok"])
        *findings, summary = text.splitlines()
        self.assertEqual([line for line in findings if line.strip()], [grows_row])
        self.assertEqual(summary.rsplit("; ", 1)[-1], "grows 1, ok 2")

        # --all lists the passing rows too; fresh dictionaries keep the first run's verdicts out.
        all_sites = fresh_sites()
        self.assertFalse(any(site is first for site in all_sites for first in sites))
        all_status, all_text = run_report(["heapsizes.py", "--all"], all_sites, fresh_sizes())

        self.assertEqual(all_status, 0)
        self.assertEqual([site["verdict"] for site in all_sites], ["grows", "ok", "ok"])
        *all_findings, all_summary = all_text.splitlines()
        self.assertEqual([line for line in all_findings if line.strip()], [
            grows_row,
            "synthetic_heap.c:20: [ok] literal_fixed: allocateHeap(0x4) FixedBox ps1 0x4 pc 0x4",
            "synthetic_heap.c:30: [ok] sizeof_pointer: allocateHeap(sizeof) PointerBox ps1 0x4 pc 0x8",
        ])
        self.assertEqual(all_summary, summary)
        self.assertTrue(all_summary.endswith("grows 1, ok 2"))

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
