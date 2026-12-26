#!/usr/bin/env python3
"""The game's variables by PS1 address, on the port and on an emulator (port/src/system/retailmem.h).

    python tools/retail_watch.py plan --ver us > us.list      # the variables and their PS1 addresses
    python tools/retail_watch.py plan --ver us --words        # the same as 32-bit words, for beetle.py --log
                                                              # (--list FILE: another list's)
    python tools/retail_watch.py port OUT --list us.list --disc us1 --at 18000 --pad FILE [--build DIR] [--env K=V]
        [--slowdown REF --slowdown-pad FILE] [--dump VBLANK]
    python tools/retail_watch.py changes REF/ramlog.txt OUT/retail.log --list us.list
    python tools/retail_watch.py compare REF/ramlog.txt OUT/retail.log --list us.list --offset N [--slack K]
    python tools/retail_watch.py image OUT/retail.bin REF/ram10500.bin --build DIR
    python tools/retail_watch.py resolve FILE --ver us [--dump OUT/retail.bin ...] > all.list

A list line is "<hex address> <size> <name>", a name "<module>:<variable>.<field>[<index>]" as the C has it. The
addresses come from the build's state schema (tools/state_schema.py): a variable's from the symbol files, a field's
from its tag (m1C_actor is at +0x1C), by the PS1's layout of the types (Ps1Layout).

changes  each variable's values in order, on both sides: needs no equal timing. An overlay's variables count only
         while its mode runs, one run of the mode after the other: the reference's modes come from the vsyncs.txt
         beside its ramlog.txt (beetle.py capture --vsync-log), and without one they are left out. The shorter
         sequence of the last run may end early.
compare  the values at the same vblank, after a slowdown replay (XG_SLOWDOWN): the reference's vblank N is the
         port's N - offset, "slowdown: replaying from mode 1 (log vblank N = vblank M here)" in the port's log.
         --slack K takes a value as equal that the other side has within K vblanks, and counts it.
image    the port's 2 MB at a vblank (XG_RETAIL_DUMP) against the emulator's (beetle.py capture --ram), the
         differing bytes by variable; what the port does not answer is left out and counted.
resolve  what is at each address of a file ("<hex address> <size>" a line), as a list for `port`: every variable
         that can be there ("|" between those of different overlays), and the heap's blocks in the dumps given,
         as they exist only in a run. An address without a name is "?", and the exit status 1.
"""

from __future__ import annotations

import argparse
import bisect
import json
import os
import re
import shutil
import sys
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

RAM = 0x80000000
RAM_SIZE = 0x200000
# a variable's bytes that the symbol files name otherwise (retailmem.c retailStart)
UNNAMED = {("battle", "battleBssUnion"): {"us": 0x800C3EB0, "jp": 0x800C35D0}}
# what no variable of ours holds in main (retailmem.c): the last drawing environment's packet, and the sound effects'
# instance, whose type declares one of its 16 tracks
DRAW_ENV_CODE = {"us": 0x80056900, "jp": 0x80055FA0}
SOUNDS = {"us": 0x80065BE0, "jp": 0x80065270}
SOUND_TRACKS = 16
LOADING = 10  # vblanks before another mode's start in which the PS1 reads its overlay over the last one's variables
ALL_MODES = {0, 1, 2, 3, 4, 5, 6}
MODES = {
    "field": {1}, "field_debug": {1}, "field_mecha": {1, 5},
    "battle": {2}, "worldmap": {3}, "battling": {4}, "movie": {6},
    "menu": {1, 3, 5}, "menu_shop": {1, 5}, "menu_gear_shop": {1, 5},
    "menu_party": {1, 5}, "menu_name_entry": {1, 5},
    "video_player": {1, 6}, "heap": ALL_MODES,
}

PARTY_MEMBER = "main:gameState.m26C_party[0]."
BATTLE = "battle:battleBssUnion.m0_head."
VARIABLES = [
    "main:gameState.m1924_gold",
    "main:gameState.m1D34_currentParty[0]", "main:gameState.m1D34_currentParty[1]",
    "main:gameState.m1D34_currentParty[2]",
    "main:gameState.m1930_fieldVarsBackup[0]",  # the story's progress
    "main:gameState.m231A_fieldID",
    PARTY_MEMBER + "m4C_HP", PARTY_MEMBER + "m4E_MaxHP", PARTY_MEMBER + "m50_MP", PARTY_MEMBER + "m62_Level",
    "main:fieldMapNumber",
    "main:currentParty[0]/4", "main:currentParty[4]/4", "main:currentParty[8]/4",  # words in an array of bytes
    "main:currentlyLoadedMusic", "main:isBattleOverlayLoaded", "main:readStopRequested",
    "main:g_playTimeInVsync", "main:g_playTimeSeconds", "main:partyFieldActorIds[0]",
    "field:fieldVars[0]", "field:gDialogWindows[0].m495_portrait", "field:playerCanRun", "field:g_totalActors",
    BATTLE + "m8E38_entities[0].m0_base.m4C_HP", BATTLE + "m8E38_entities[0].m0_base.m50_MP",
    BATTLE + "m8E38_entities[0].mA4_gear.m38_fuel", BATTLE + "m8E38_entities[0].mA4_gear.m60_hp",
    BATTLE + "m8DA8_timeEnabled",
    "field:fieldSceneState.m290_actorArray", "battle:battleVar2",  # pointers into the heap
]


# ---- the PS1's layout -----------------------------------------------------------------------------------------


class Ps1Layout:
    """The PS1 layout of the types in a state schema ("types"), as retailmem.c works it out."""

    def __init__(self, types: dict):
        self.types = types
        self.sizes: dict[str, tuple[int, int]] = {}
        self.parts: dict[str, tuple[list, tuple[int, int]]] = {}

    def size(self, tid: str | None) -> tuple[int, int]:
        """(size, alignment) on the PS1."""
        if tid not in self.sizes:
            t = self.types.get(tid)
            k = t["k"] if t else None
            if t is None:
                r = 0, 1
            elif k in ("int", "float"):
                r = t["size"], max(1, min(t["size"], 4))
            elif k in ("ptr", "addr", "otag", "scratch"):
                r = 4, 4
            elif k == "arr":
                size, align = self.size(t["of"])
                r = size * t["n"], align
            elif k in ("struct", "union"):
                r = self.fields(tid)[1]
            else:
                r = t["size"], 1
            self.sizes[tid] = r
        return self.sizes[tid]

    def _struct_base(self, t: dict) -> int:
        if t["k"] != "struct":
            return 0
        base = 0
        for f in t["fields"]:
            if f["off"] == 0 and (f.get("bits") is None or f["bit"] == 0) and (f["retail"] or 0) > 0:
                base = f["retail"]
                break
        if base > 0 and any((tag := self._field_tag(f)) is not None and tag < base for f in t["fields"]):
            return 0
        return base

    def _inner_tag(self, tid: str | None) -> int | None:
        t = self.types.get(tid)
        if t is None:
            return None
        if t["k"] == "struct":
            base = self._struct_base(t)
            return base if base > 0 else None
        if t["k"] == "union":
            for f in t["fields"]:
                if (f["retail"] or 0) > 0:
                    return f["retail"]
                if (sub := self._inner_tag(f["type"])) is not None:
                    return sub
        return None

    def _field_tag(self, f: dict) -> int | None:
        if f["retail"] is not None:
            return f["retail"]
        return self._inner_tag(f["type"]) if f.get("bits") is None else None

    def fields(self, tid: str) -> tuple[list, tuple[int, int]]:
        """[(field, offset, bytes there)], (size, alignment). Where a struct has offset tags, a field without one is
        the PC's own and left out; a struct without any is laid out as C does. The first of a run of bitfields has
        its place that way, the others keep their distance to it."""
        if tid not in self.parts:
            t, out, end, align, shift = self.types[tid], [], 0, 1, None
            base = self._struct_base(t)
            tags = sorted(tag - base for f in t["fields"]
                          if (tag := (self._field_tag(f) if t["k"] == "struct" else f["retail"])) is not None)
            for f in t["fields"]:
                (size, a) = self.size(f["type"])
                tag = self._field_tag(f) if t["k"] == "struct" else f["retail"]
                at = tag - base if tag is not None else None
                if f.get("bits") is not None:
                    if shift is None:
                        shift = (at if at is not None else -(-end // a) * a) * 8 - f["bit"]
                    bit = f["bit"] + shift
                    at, size = bit // 8, (bit + f["bits"] + 7) // 8 - bit // 8
                elif t["k"] == "union":
                    at = 0
                else:
                    shift = None
                    if at is not None:
                        after = bisect.bisect_right(tags, at)
                        if after < len(tags):
                            size = min(size, tags[after] - at)  # an array the PC made longer
                    elif tags:
                        continue
                    else:
                        at = -(-end // a) * a
                out.append((f, at, size))
                end, align = max(end, at + size), max(align, a)
            self.parts[tid] = out, (-(-end // align) * align, align)
        return self.parts[tid]

    def name(self, tid: str | None, x: int) -> str:
        """What is at PS1 offset x of a type: "[2].m4C_HP"."""
        out = ""
        while (t := self.types.get(tid)) is not None:
            if t["k"] == "arr" and self.size(t["of"])[0]:
                each = self.size(t["of"])[0]
                out += f"[{x // each}]"
                tid, x = t["of"], x % each
            elif t["k"] in ("struct", "union"):
                f, at, _ = next((p for p in self.fields(tid)[0] if p[1] <= x < p[1] + p[2]), (None, 0, 0))
                if f is None:
                    return out + f"+{x:#x}"
                out += f".{f['name']}" if f["name"] else ""
                if f.get("bits") is not None:
                    break
                tid, x = f["type"], x - at
            else:
                break
        return out


class Variables:
    """A schema's game variables by name and by PS1 address."""

    def __init__(self, schema: dict):
        self.version = schema["version"]
        self.layout = Ps1Layout(schema["types"])
        self.by_name: dict[tuple[str, str], tuple[int, str]] = {}
        self.by_module: dict[str, list[tuple[int, str, str]]] = defaultdict(list)
        for v in schema["variables"]:
            key = v["module"], v["name"]
            at = v["retail"] if v["retail"] is not None else UNNAMED.get(key, {}).get(self.version)
            if v["module"] and at is not None:
                self.by_name[key] = at, v["tid"]
                self.by_module[v["module"]].append((at, v["name"], v["tid"]))
        for rows in self.by_module.values():
            rows.sort()

    def find(self, name: str) -> tuple[int, int]:
        """(PS1 address, size) of a name; "/4" at its end takes 4 bytes from there on."""
        m = re.fullmatch(r"(\w+):(\w+)((?:\.\w+|\[\d+\])*)(?:/([124]))?", name)
        if not m or (m.group(1), m.group(2)) not in self.by_name:
            raise SystemExit(f"retail_watch: no variable {name}")
        at, tid = self.by_name[m.group(1), m.group(2)]
        for step in re.findall(r"\.(\w+)|\[(\d+)\]", m.group(3)):
            t = self.layout.types[tid]
            if step[0]:
                fields = self.layout.fields(tid)[0] if t["k"] in ("struct", "union") else []
                hit = next(((f, x) for f, x, _ in fields if f["name"] == step[0] and f.get("bits") is None), None)
                if hit is None:
                    raise SystemExit(f"retail_watch: {name}: no field {step[0]}")
                at, tid = at + hit[1], hit[0]["type"]
            else:
                if t["k"] != "arr" or int(step[1]) >= t["n"]:
                    raise SystemExit(f"retail_watch: {name}: no element {step[1]}")
                at, tid = at + int(step[1]) * self.layout.size(t["of"])[0], t["of"]
        return at, int(m.group(4) or self.layout.size(tid)[0])

    def at(self, module: str, address: int) -> str:
        """The name of what is at an address in a module."""
        rows = self.by_module.get(module, [])
        i = bisect.bisect_right(rows, (address, "\x7f")) - 1
        if i < 0:
            return f"{module}:?"
        while i > 0 and address - rows[i][0] >= self.layout.size(rows[i][2])[0]:
            i -= 1  # behind a name inside a longer one
        at, name, tid = rows[i]
        return f"{module}:{name}{self.layout.name(tid, address - at)}"

    def sound_effect(self, x: int) -> str | None:
        """What is at x in the sound effects' instance."""
        tid = self.layout.types[self.by_name["main", "pSoundEffectsInstances"][1]]["to"]
        tracks, head, one = self.layout.fields(tid)[0][-1]
        if x < head:
            return self.layout.name(tid, x)
        if x < head + SOUND_TRACKS * one:
            track = self.layout.types[tracks["type"]]["of"]
            return f".{tracks['name']}[{(x - head) // one}]{self.layout.name(track, (x - head) % one)}"
        return None

    def place(self, address: int) -> str | None:
        """What is at an address that no variable of ours holds (retailmem.c)."""
        code = address - DRAW_ENV_CODE[self.version]
        if 0 <= code < 15 * 4:
            return f"main:gpuEnvState.m10_draw.dr_env.code[{code // 4}]"
        if address >= SOUNDS[self.version] and (name := self.sound_effect(address - SOUNDS[self.version])):
            return "main:pSoundEffectsInstances" + name
        return None

    def owners(self, address: int, data: dict[str, int]) -> list[str]:
        """Every variable that can be at an address, one a module; data: where each module's variables start, behind
        its constants."""
        if place := self.place(address):
            return [place]
        return [self.at(module, address) for module, rows in self.by_module.items()
                if any(data.get(module, 0) <= at <= address < at + self.layout.size(tid)[0] for at, _, tid in rows)]


def load_schema(build: Path) -> Variables:
    return Variables(json.loads((build / "state_schema.json").read_text()))


# ---- the logs -------------------------------------------------------------------------------------------------


def read_list(path: Path) -> list[tuple[int, int, str]]:
    out = []
    for line in path.read_text().splitlines():
        if line.strip() and not line.startswith("#"):
            address, size, name = line.split()
            out.append((int(address, 16), int(size), name))
    return out


def words(rows: list[tuple[int, int, str]]) -> list[int]:
    """The 32-bit words that hold a list's variables: the reference log's columns, in this order."""
    return sorted({w for a, size, _ in rows for w in range(a & ~3, ((a + max(size, 1) - 1) & ~3) + 1, 4)})


def read_reference(path: Path, rows: list[tuple[int, int, str]]) -> dict[int, list[int]]:
    """vblank -> the list's values, from the words tools/beetle.py logs."""
    columns = {w: i for i, w in enumerate(words(rows))}
    places = [
        (columns[a & ~3], columns[(a + max(size, 1) - 1) & ~3], (a & 3) * 8, (1 << size * 8) - 1)
        for a, size, _ in rows
    ]
    out = {}
    for line in path.read_text().splitlines():
        if line.startswith("#"):
            continue
        v, *w = (int(x) for x in line.split())
        if len(w) != len(columns):
            raise SystemExit(f"retail_watch: {path}: {len(w)} words a line, the list needs {len(columns)}")
        out[v] = [((w[lo] | (w[hi] << 32)) >> shift if lo != hi else w[lo] >> shift) & mask
                  for lo, hi, shift, mask in places]
    return out


def read_modes(path: Path) -> list[tuple[int, int]]:
    """The reference's mode starts: (vblank, mode)."""
    if not path.exists():
        return []
    return [(int(float(m.group(2))), int(m.group(1)))
            for m in re.finditer(r"^m (-?\d+) ([\d.]+)", path.read_text(), re.M)]


def read_port(path: Path, rows: list[tuple[int, int, str]]) -> dict[int, tuple[int, list[int | None]]]:
    """vblank -> (mode, the list's values; None for one nobody owns then, or refused)."""
    names, out = [], {}
    for line in path.read_text().splitlines():
        if m := re.match(r"# \d+ ([0-9a-f]+) (\d+) (\S+)", line):
            names.append((int(m.group(1), 16), int(m.group(2)), m.group(3)))
        elif line.startswith("v "):
            _, v, mode, *values = line.split()
            if len(values) == len(rows):  # (the last line of a run that was stopped)
                out[int(v)] = int(mode), [None if x == "-" or x.endswith("?") else int(x) for x in values]
    if names != rows:
        raise SystemExit(f"retail_watch: {path} was written with another list")
    return out


def sequences(values) -> list[list[tuple[int, int]]]:
    """Per run of the variable's mode (value None: outside it): (vblank, value) at each change."""
    out, inside = [], False
    for v, x in values:
        if x is None:
            inside = False
            continue
        if not inside:
            out.append([])
            inside = True
        if not out[-1] or out[-1][-1][1] != x:
            out[-1].append((v, x))
    return out


def modes_with(name: str) -> set[int]:
    """The modes in which a name's address can have an owner ("battle:x|field:y"); empty for main (always)."""
    modules = {one.split(":")[0] for one in name.split("|")}
    if modules & {"main", "nothing"}:
        return set()
    out: set[int] = set()
    for m in modules:
        if m in MODES:
            out |= MODES[m]
        elif m.startswith("battle_"):
            out.add(2)
        elif m.startswith("field_"):
            out.add(1)
        elif m.startswith("menu_"):
            out |= {1, 5}
        else:
            out |= ALL_MODES
    return out


def reference_values(ref: dict[int, list[int]], modes: list[tuple[int, int]], i: int, name: str):
    """(vblank, value) of variable i, None while no mode of its owners runs."""
    starts = [v for v, _ in modes]
    wanted = modes_with(name)

    def runs(v: int) -> bool:
        at = bisect.bisect_right(starts, v) - 1
        return at >= 0 and modes[at][1] in wanted

    for v in sorted(ref):
        yield v, ref[v][i] if not wanted or runs(v) and runs(v + LOADING) else None


def port_values(port: dict[int, tuple[int, list]], i: int, name: str):
    wanted = modes_with(name)
    for v in sorted(port):
        mode, values = port[v]
        yield v, values[i] if not wanted or mode in wanted else None


def cmd_changes(args) -> int:
    rows = read_list(args.list)
    ref, port = read_reference(args.ref, rows), read_port(args.log, rows)
    modes = read_modes(args.ref.with_name("vsyncs.txt"))
    bad = 0
    for i, (_, _, name) in enumerate(rows):
        if modes_with(name) and not modes:
            print(f"{name}: left out, no vsyncs.txt beside {args.ref} says when its mode ran")
            continue
        a = sequences(reference_values(ref, modes, i, name))
        b = sequences(port_values(port, i, name))
        verdict = None
        for k, (x, y) in enumerate(zip(a, b)):
            last = k == min(len(a), len(b)) - 1
            for n in range(max(len(x), len(y)) if not last else min(len(x), len(y))):
                vx, vy = x[n] if n < len(x) else None, y[n] if n < len(y) else None
                if vx is None or vy is None or vx[1] != vy[1]:
                    say = [f"{p[1]} from {p[0]}" if p else "nothing more" for p in (vx, vy)]
                    verdict = verdict or f"DIFFERS in run {k + 1}, change {n + 1}: reference {say[0]}, port {say[1]}"
        count = f"{sum(map(len, a))} and {sum(map(len, b))} values"
        if verdict is None and a and b and (len(a), len(a[-1])) != (len(b), len(b[-1])):
            count += ", as far as both go"
        if (a == []) != (b == []):
            verdict = "DIFFERS: one side never ran its mode"
        bad += verdict is not None
        shown = " ".join(str(x) for s in b for _, x in s)
        print(f"{name}: {verdict or 'same'} ({count}) {shown if len(shown) <= 100 else shown[:100] + ' ...'}")
    print(f"{len(rows)} values, {bad} differ")
    return 1 if bad else 0


def cmd_compare(args) -> int:
    rows = read_list(args.list)
    ref, port = read_reference(args.ref, rows), read_port(args.log, rows)
    modes = read_modes(args.ref.with_name("vsyncs.txt"))
    total = bad = 0
    for i, (_, _, name) in enumerate(rows):
        theirs = dict(reference_values(ref, modes, i, name))
        ours = dict(port_values(port, i, name))
        counted, late, wrong = 0, 0, []
        for v, x in theirs.items():
            y = ours.get(v - args.offset)
            if x is None or y is None or not args.from_ <= v <= args.to:
                continue
            counted += 1
            if x != y:
                near = any(ours.get(v - args.offset + d) == x for d in range(-args.slack, args.slack + 1))
                late += near
                if not near:
                    wrong.append((v, x, y))
        total, bad = total + counted, bad + len(wrong)
        first = f", first at {wrong[0][0]}: reference {wrong[0][1]}, port {wrong[0][2]}" if wrong else ""
        print(f"{name}: {counted} vblanks, {len(wrong)} differ{first}" + (f", {late} within {args.slack}" if late else ""))
    print(f"{len(rows)} values, {total} compared, {bad} differ")
    return 1 if bad else 0


# ---- the image ------------------------------------------------------------------------------------------------


def read_mask(dump: Path) -> tuple[bytes, list[str], list[tuple[int, int, str, str]]]:
    """The mask beside a dump: its bytes, the modules they number, and the heap's blocks (address, size, type, name)."""
    data = dump.with_name(dump.name + ".mask").read_bytes()
    lines = [line.split() for line in data[RAM_SIZE:].decode().splitlines()]
    return (data[:RAM_SIZE], [line[0] for line in lines if len(line) == 1],
            [(int(line[1], 16), int(line[2]), line[3], line[4]) for line in lines if line[0] == "block"])


def heap_name(variables: Variables, blocks: list, address: int) -> str | None:
    """What a dump's heap has at an address."""
    for at, size, tid, name in blocks:
        if at <= address < at + size:
            one = variables.layout.size(tid)[0]
            each = f"[{(address - at) // one}]" if one and size >= 2 * one else ""
            rest = (address - at) % one if one else address - at
            return name + each + (variables.layout.name(tid, rest) or (f"+{rest:#x}" if rest else ""))
    return None


def cmd_image(args) -> int:
    ram, ref = args.dump.read_bytes(), args.ram.read_bytes()
    mask, modules, blocks = read_mask(args.dump)
    if len(ram) != RAM_SIZE or len(ref) != RAM_SIZE or not modules:
        raise SystemExit("retail_watch: not two 2 MB images and a mask")
    variables = load_schema(args.build)
    answered, differ = Counter(), defaultdict(list)
    for x in range(RAM_SIZE):
        if mask[x]:
            module = modules[mask[x] - 1]
            answered[module] += 1
            if ram[x] != ref[x]:
                name = ((heap_name(variables, blocks, RAM + x) or f"heap:{RAM + x:08x}") if module == "heap" else
                        variables.place(RAM + x) or variables.at(module, RAM + x))
                differ[name].append(x)
    for name, at in sorted(differ.items(), key=lambda r: r[1][0])[:args.show]:
        lo = at[0] & ~3
        ours, theirs = (int.from_bytes(m[lo:lo + 4], "little") for m in (ram, ref))
        print(f"{RAM + at[0]:08x} {name}: {len(at)} bytes, the first word: port {ours:08x}, reference {theirs:08x}")
    wrong = Counter()
    for name, at in differ.items():
        wrong[name.split(":")[0]] += len(at)
    for module in answered:
        print(f"{module}: {answered[module]} bytes answered, {wrong[module]} differ")
    return 1 if differ else 0


def cmd_resolve(args) -> int:
    import pc_link

    variables = build_schema(args)
    data = {module: start for module, (_, start, _) in pc_link.module_retail(args.ver).items()}
    heaps = [read_mask(dump)[2] for dump in args.dump]
    rows = [line.split() for line in args.file.read_text().splitlines() if line.strip() and not line.startswith("#")]
    unknown = 0
    for text, size in rows:
        address = int(text, 16)
        names = ["nothing"] if address == 0 else variables.owners(address, data)
        for heap in heaps:
            name = heap_name(variables, heap, address)
            if name is not None and name not in names:
                names.append(name)
        unknown += not names
        print(f"{address:08x} {size} {'|'.join(names) or '?'}")
    print(f"{len(rows)} addresses, {unknown} without a name", file=sys.stderr)
    return 1 if unknown else 0


# ---- the rest -------------------------------------------------------------------------------------------------


def build_schema(args) -> Variables:
    variables = load_schema(args.build or ROOT / ("build/pc/gates" if args.ver == "us" else "build/pc/gates-jp"))
    if variables.version != args.ver:
        raise SystemExit(f"retail_watch: that build is {variables.version}")
    return variables


def cmd_plan(args) -> int:
    variables = build_schema(args)
    rows = read_list(args.list) if args.list else [(*variables.find(name), name) for name in VARIABLES]
    if args.words:
        print(",".join(f"0x{w:08X}" for w in words(rows)))
    else:
        for address, size, name in rows:
            print(f"{address:08x} {size} {name}")
    return 0


def cmd_port(args) -> int:
    import statecheck
    import xgrun

    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    env = {"XG_RETAIL_LIST": str(args.list.resolve()), "XG_RETAIL_LOG": str(out / "retail.log"),
           "XG_DUMP_FRAMES": "", "XG_AUDIO_DUMP": "", "XG_VK_DEVICE": os.environ.get("XG_VK_DEVICE", "intel")}
    if args.dump is not None:
        env["XG_RETAIL_DUMP"] = f"{args.dump}:{out / 'retail.bin'}"
    pad = out / "pad.txt"
    if args.slowdown:  # the pad follows the reference's vblanks then
        env.update({"XG_SLOWDOWN": str(args.slowdown.resolve() / "vsyncs.txt"), "XG_OVERLAY_CD": "1",
                    "XG_SLOWDOWN_PAD": str(args.slowdown_pad.resolve())})
    if args.pad:
        shutil.copyfile(args.pad, pad)
    else:
        pad.write_text("0 0000\n")
    env["XG_PAD_SCRIPT"] = str(pad)
    env.update(e.split("=", 1) for e in args.env)
    with xgrun.gpu_locked():
        code = statecheck.run_port(args.build.resolve(), out, args.disc, args.at, env)
    print(f"{out}: exit {code}")
    return code


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", required=True)
    p = sub.add_parser("plan")
    p.add_argument("--words", action="store_true")
    p.add_argument("--list", type=Path, help="this list in place of the tool's own variables")
    p.set_defaults(run=cmd_plan)
    p = sub.add_parser("resolve")
    p.add_argument("file", type=Path)
    p.add_argument("--dump", type=Path, action="append", default=[], help="a run's retail.bin: its heap's blocks")
    p.set_defaults(run=cmd_resolve)
    for p in (sub.choices["plan"], sub.choices["resolve"]):
        p.add_argument("--ver", choices=("us", "jp"), required=True)
        p.add_argument("--build", type=Path, help="the build whose state_schema.json to read (build/pc/gates, gates-jp)")
    p = sub.add_parser("port")
    p.add_argument("out", type=Path)
    p.add_argument("--list", type=Path, required=True)
    p.add_argument("--build", type=Path, default=ROOT / "build/pc/gates")
    p.add_argument("--disc", default="us1")
    p.add_argument("--at", type=int, required=True, help="the vblank to stop at")
    p.add_argument("--pad", type=Path)
    p.add_argument("--slowdown", type=Path, help="a beetle.py capture's folder (--vsync-log)")
    p.add_argument("--slowdown-pad", type=Path)
    p.add_argument("--dump", type=int, help="the vblank to write the 2 MB at (retail.bin)")
    p.add_argument("--env", action="append", default=[])
    p.set_defaults(run=cmd_port)
    for name, run in (("changes", cmd_changes), ("compare", cmd_compare)):
        p = sub.add_parser(name)
        p.add_argument("ref", type=Path)
        p.add_argument("log", type=Path)
        p.add_argument("--list", type=Path, required=True)
        p.set_defaults(run=run)
    p.add_argument("--offset", type=int, required=True)
    p.add_argument("--slack", type=int, default=0)
    p.add_argument("--from", dest="from_", type=int, default=0)
    p.add_argument("--to", type=int, default=1 << 40)
    p = sub.add_parser("image")
    p.add_argument("dump", type=Path)
    p.add_argument("ram", type=Path)
    p.add_argument("--build", type=Path, default=ROOT / "build/pc/gates")
    p.add_argument("--show", type=int, default=60)
    p.set_defaults(run=cmd_image)
    args = ap.parse_args()
    return args.run(args)


if __name__ == "__main__":
    sys.exit(main())
