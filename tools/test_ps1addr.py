#!/usr/bin/env python3
"""Check the PS1 state reader's addresses against both releases' main and field symbols."""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / "port/src/system/ps1addr.h"
FIELD = {"fieldVars", "g_menuIdToOpen", "fieldMoviePlayerStatus"}
REQUIRED = FIELD | {"gameState", "fieldMapNumber", "currentParty", "g_playTimeSeconds", "g_playTimeMinutes",
                    "g_playTimeHours", "g_playTimeInVsync", "currentlyPlayingMusic", "overlayLoadAddress"}
ROW = re.compile(r"#define\s+PS1_(\w+)\s+PS1_ADDR\((0x[\da-fA-F]+)u?,\s*(0x[\da-fA-F]+)u?\)")
SYMBOL = re.compile(r"^(\w+)\s*=\s*(0x[\da-fA-F]+);", re.M)


def main() -> int:
    rows = {}
    errors = []
    for number, line in enumerate(HEADER.read_text(encoding="utf-8").splitlines(), 1):
        if not re.match(r"#define\s+PS1_\w+\s", line):
            continue
        match = ROW.fullmatch(line.strip())
        if not match:
            errors.append(f"ps1addr.h:{number}: bad row {line}")
            continue
        name, us, jp = match.groups()
        if name in rows:
            errors.append(f"ps1addr.h:{number}: duplicate {name}")
        rows[name] = int(us, 16), int(jp, 16)
    for name in sorted(REQUIRED - rows.keys()):
        errors.append(f"ps1addr.h: missing {name}")
    for column, version in enumerate(("us", "jp")):
        tables = {}
        for module in ("main", "field"):
            path = ROOT / "config" / version / "symbols" / f"{module}.txt"
            tables[module] = {k: int(v, 16) for k, v in SYMBOL.findall(path.read_text(encoding="utf-8"))}
        for name, addresses in rows.items():
            symbols = tables["field" if name in FIELD else "main"]
            if name not in symbols:
                errors.append(f"{version}: missing symbol {name}")
            elif addresses[column] != symbols[name]:
                errors.append(f"{version}: {name} is {addresses[column]:#010x}, expected {symbols[name]:#010x}")
    if errors:
        print("\n".join(errors), file=sys.stderr)
        return 1
    print(f"ps1addr: {len(rows)} addresses agree with US and JP symbols")
    return 0


if __name__ == "__main__":
    sys.exit(main())
