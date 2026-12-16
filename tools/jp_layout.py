#!/usr/bin/env python3
"""Derive a module's JP split from its US split through shared names.

Every US positional subsegment start is looked up as a label (function, jump table or
data symbol) in the US disassembly, and the label of the same name in the
JP disassembly gives the JP offset. Run it after tools/share_symbols.py has
given JP the US names and tools/fullasm.py has regenerated the JP listing:

    python tools/share_symbols.py us jp <module>
    python tools/fullasm.py jp <module>
    python tools/jp_layout.py <module>            # report
    python tools/jp_layout.py <module> --write    # rewrite config/jp/<module>.yaml

Starts that have no label in US, or whose label is missing in JP, are
reported (give them with --set KIND:NAME=OFF). The US segment start maps
to the JP segment start. The JP
subsegments are written in JP offset order, since JP may link the objects
in another order. The JP yaml keeps its own header, vram and
end offset and keeps its VRAM-only subsegments verbatim. Positional
subsegment comments are regenerated.
"""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parent.parent


def labels(ver: str, module: str) -> tuple[dict[int, list[str]], dict[str, int]]:
    at: dict[int, list[str]] = {}
    by: dict[str, int] = {}
    for f in (ROOT / "work/fullasm" / ver / module / "asm").rglob("*.s"):
        lines = f.read_text().splitlines()
        for i, line in enumerate(lines):
            m = re.match(r"^\s*(glabel|dlabel|jlabel|nonmatching)\s+(\w+)", line)
            if not m or m.group(1) == "nonmatching":
                continue
            for nxt in lines[i + 1:i + 4]:
                a = re.search(r"/\* (?:[0-9A-F]+ )?([0-9A-F]{8}) ", nxt)
                if a:
                    addr = int(a.group(1), 16)
                    at.setdefault(addr, []).append(m.group(2))
                    by.setdefault(m.group(2), addr)
                    break
    return at, by


def load(ver: str, module: str) -> tuple[dict, int, int, list]:
    y = yaml.safe_load((ROOT / "config" / ver / f"{module}.yaml").read_text())
    seg = [s for s in y["segments"] if isinstance(s, dict)][0]
    return y, int(seg["vram"]), int(seg.get("start", 0)), seg["subsegments"]


def vram_of(off: int, vram: int, start: int) -> int:
    return vram + off - start


def offset_of(addr: int, vram: int, start: int) -> int:
    return addr - vram + start


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("module")
    ap.add_argument("--write", action="store_true")
    ap.add_argument("--set", action="append", default=[], metavar="KIND:NAME=OFF",
                    help="JP offset for a start that has no shared label, e.g. c:b_800B3E04=0x4414C")
    a = ap.parse_args()
    manual = {}
    for m in a.set:
        try:
            key, off = m.split("=")
            kind, name = key.split(":")
            offset = int(off, 16)
        except ValueError:
            ap.error(f"argument --set: invalid override {m!r}; expected KIND:NAME=OFF with a hexadecimal offset")
        manual[(kind, name or None)] = offset
    us_at, _ = labels("us", a.module)
    _, jp_by = labels("jp", a.module)
    _, us_vram, us_start, us_subs = load("us", a.module)
    jp_layout, jp_vram, jp_start, jp_subs = load("jp", a.module)
    jp_segments = iter(jp_layout["segments"])
    next(s for s in jp_segments if isinstance(s, dict))
    jp_end = next((s[0] for s in jp_segments if isinstance(s, list) and len(s) == 1), None)
    rows, bad = [], 0
    for s in us_subs:
        if isinstance(s, dict):
            continue
        off, kind = s[0], s[1]
        name = s[2] if len(s) > 2 else None
        if (kind, name) in manual:
            rows.append((manual[(kind, name)], kind, name, "manual")); continue
        if off == us_start:
            rows.append((jp_start, kind, name, ""))
            continue
        va = vram_of(off, us_vram, us_start)
        cands = us_at.get(va, [])
        hit = next((c for c in cands if c in jp_by), None)
        if hit is None:
            rows.append((None, kind, name, f"US 0x{va:08X} {cands or 'no label'}"))
            bad += 1
            continue
        rows.append((offset_of(jp_by[hit], jp_vram, jp_start), kind, name, hit))
    out_of_range = False
    for off, kind, name, why in rows:
        o = "  ???   " if off is None else f"0x{off:06X}"
        print(f"{o} {kind:8} {name or '':32} {why}")
        if off is not None and jp_end is not None and off >= jp_end:
            segment = f"{kind} {name}" if name else kind
            print(f"{o} {segment}: at or beyond JP end 0x{jp_end:06X}", file=sys.stderr)
            out_of_range = True
    if bad:
        print(f"{bad} start(s) unmapped", file=sys.stderr)
        return 1
    if out_of_range:
        return 1
    if a.write:
        p = ROOT / "config/jp" / f"{a.module}.yaml"
        text = p.read_text()
        i = text.index("    subsegments:\n") + len("    subsegments:\n")
        j = re.search(r"\n  - \[0x[0-9A-F]+\]", text).start() + 1
        # JP may link the objects in another order: subsegments go by offset
        out = []
        for off, kind, name, _ in sorted(rows, key=lambda r: r[0]):
            e = f"      - [0x{off:X}, {kind}" + (f", {name}]" if name else "]")
            out.append(f"{e:<48}# 0x{vram_of(off, jp_vram, jp_start):08X}")
        bss = []
        if any(isinstance(s, dict) for s in jp_subs):
            block = text[i:j]
            lines = block.splitlines(keepends=True)
            for node in yaml.compose(block).value:
                if isinstance(node, yaml.MappingNode):
                    # A flow mapping ends on its last line. A block mapping's
                    # end mark points to the next row or the end of the block.
                    end_line = node.end_mark.line + int(node.flow_style)
                    bss.extend(lines[node.start_mark.line:end_line])
        p.write_text(text[:i] + "\n".join(out) + "\n" + "".join(bss) + text[j:])
        print(f"wrote {p.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
