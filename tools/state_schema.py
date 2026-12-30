#!/usr/bin/env python3
"""Build a PC save-state schema from DWARF or verify shipped schemas.

    tools/state_schema.py BUILD [--json OUT] [--ship OUT] [--image IMAGE] [--dwarfdump TOOL] [--gcc GCC] [--quiet]
    tools/state_schema.py BUILD --image IMAGE --part PART [--map MAP] [--comp-dir DIR] ...
    tools/state_schema.py --verify SHIPPED --image IMAGE [--stripped] [--portable]
    tools/state_schema.py --verify-apk APK [--portable]

Canonical save states, phase P0 (xg-htn.60.1; design: docs/CANONICAL_STATES.md, local).
The coverage gate only reports what a canonical state could not yet identify.

BUILD is a configured port build whose executable has debug information (a RelWithDebInfo or Debug
build: cmake -DCMAKE_BUILD_TYPE=RelWithDebInfo). Read with llvm-dwarfdump (the system's or the NDK's).
The image is an ELF executable, the game library of a shared-library build (XG_SHARED: lib<name>.so,
which the launcher loads, as Android's app does), or a Windows (MinGW, PE/COFF) executable. Addresses
in the schema are the image's link addresses; a position-independent image runs at them plus its load
bias, which states record (statecanon.py Schema(build, bias)). The schema names the image by its
identity ("image": the game's stateImageId), which neither the load address nor stripping the debug
information changes, so a game reading the schema beside it can tell it describes that image.

The schema joins each native object to its stable identity:
  - a variable in a game module's sections (xgdata_<module> / xgbss_<module>) to its retail address in
    config/<ver>/symbols/<module>.txt (overlays share address ranges: the module is part of it);
  - a struct field to its retail offset, from its offset-tagged name (m1C_actor: +0x1C);
  - a function to its retail address;
  - a platform static classed `state` in port/src/system/savestate_inventory.txt to its file and name.
The report counts what is not joined yet: module variables without a retail address, struct fields
without an offset tag in types a state saves, unions, pointer fields, and the game C's heap allocation
sites without a retail size (PC_HEAP_*).

--ship OUT also writes the schema to hand out with the build (port/CMakeLists.txt XG_STATE_SCHEMA; the
packages install it where port/src/system/stateportable.c looks): the same schema with its "exe" the image's
file name, not the build machine's path, and its read-only ranges' file offsets those of the image stripped (a
PE's sections move), in the packed form the game reads ("XGSCHEMA", the JSON's size, the JSON packed by
statePack). The game names a schema by the hash of its JSON, so the packed form keeps the name of those bytes.
--verify checks such a file against the image it ships with: it unpacks, it was read from that image (the
identity), its file offsets are the image's stripped, and no string in it is an absolute path. Game layouts
also have to supply the converter's named variables at their expected sizes (checked at --ship for distribution
builds too). To check completed packages, use tools/state_trusted_schemas.py names PACKAGE ... . With --stripped
the image must also carry no debug information. --verify-apk checks every game library of an Android APK
(lib/<abi>/libxenogears*.so) with its schema, assets/schemas/<abi>/<library>.xgschema
(tools/build_android.sh), and requires no other schema there.

An executable with both engines (port/CMakeLists.txt XG_ENGINE=both) holds two games, each a part of the image
with its own module sections (xgodata_<module>, xgedata_<module>: tools/engine_part.py), its own variables and its
own copy of every name, and each engine has its own schema, as its own executable has: --part names the engine and
BUILD is that engine's build folder (the both build's own for the Original, its enhanced/ for the Enhanced). The
part's compile units are those compiled in that folder (DW_AT_comp_dir; --comp-dir when the debug information names
it otherwise, as a build to hand out does), its symbols those the link map (--map, default IMAGE.map) places in the
part's object. The image's identity and its read-only ranges are the whole image's, in both schemas.

An image compiled by clang (Android) has no debug information for extern declarations, which the generated data's
types come from: the game C is compiled once more with the host's GCC (--gcc) to read what they are called, and
each is the image's own type of that name (clang_declared). Without GCC the schema says "portable": false.

--verify-apk always checks that every game library is already stripped of
debug information, even without --stripped. It never modifies the APK.
In both verification modes, --portable requires a schema whose states can
convert to other builds. Both modes write no output files and ignore the
generation-only options --json, --ship, --dwarfdump, --gcc, --quiet, --part,
--map, --comp-dir, --top and --source.

Exit status in all modes
  0  Schema built or verification passed.
  1  Schema generation or verification failed.
  2  Usage error."""
from __future__ import annotations  # (deferred: the build runs this with the system's Python, 3.11 here)

import argparse, bisect, contextlib, functools, gc, gzip, io, json, os, re, shlex, shutil, struct, subprocess, sys
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import engine_part  # noqa: E402 (part_ranges: one engine's half of an image with both)
import statecheck as sc  # noqa: E402 (game_library)
from statecanon import HEAP_ALIAS_SPECS, SIG_FORMAT, STATE_ALIAS_KINDS, state_hash  # noqa: E402
KEEP_TAGS = {
    "DW_TAG_compile_unit", "DW_TAG_structure_type", "DW_TAG_union_type", "DW_TAG_class_type", "DW_TAG_typedef",
    "DW_TAG_base_type", "DW_TAG_pointer_type", "DW_TAG_array_type", "DW_TAG_subrange_type",
    "DW_TAG_enumeration_type", "DW_TAG_const_type", "DW_TAG_volatile_type", "DW_TAG_member",
    "DW_TAG_variable", "DW_TAG_subprogram", "DW_TAG_subroutine_type", "DW_TAG_restrict_type",
    "DW_TAG_formal_parameter", "DW_TAG_unspecified_parameters",  # (a function's own: signatures, fn_sig)
}
KEEP_ATTRS = {
    "DW_AT_name", "DW_AT_byte_size", "DW_AT_type", "DW_AT_data_member_location", "DW_AT_location",
    "DW_AT_low_pc", "DW_AT_upper_bound", "DW_AT_count", "DW_AT_bit_size", "DW_AT_data_bit_offset",
    "DW_AT_specification", "DW_AT_abstract_origin", "DW_AT_decl_file", "DW_AT_declaration", "DW_AT_external",
    "DW_AT_linkage_name", "DW_AT_encoding", "DW_AT_bit_offset", "DW_AT_producer", "DW_AT_comp_dir",
    "DW_AT_prototyped", "DW_AT_language", "DW_AT_addr_base",
}
PARAM_TAGS = ("DW_TAG_formal_parameter", "DW_TAG_unspecified_parameters")
# tools/engine_part.py's, in a part's section names (the Japanese release's parts: an image with both releases)
PART_TAGS = {"original": "o", "enhanced": "e", "original-jp": "jo", "enhanced-jp": "je"}
NUMBER_RE = re.compile(r"0x([0-9a-f]+)(?: \"(.*)\")?$")
FIELD_TAG = re.compile(r"^m([0-9A-Fa-f]+)(?:_|$)")  # m1C_actor, and m15D8 (no name yet)
ADDR_NAME = re.compile(r"^[DF]_([0-9A-Fa-f]{8})$")  # splat labels carry their retail address


# The port's functions a state's pointers may name beside the game's own code: the callbacks the platform layer
# keeps where a state holds them, each tied to its defining file under port/src/. (The event queue's handlers name
# themselves: HW_EVENT_HANDLER, system/hw.h.)
STATE_CALLBACKS = {
    "vblankInterrupt": frozenset({"system/hw.c"}),             # system/hw.c: the queue's vblank
    "defaultSync": frozenset({"cd/libcd.c"}),                  # cd/libcd.c: what the library calls until the game sets its own
    "defaultReady": frozenset({"cd/libcd.c"}),
    "defaultRead": frozenset({"cd/libcd.c"}),
    "streamReady": frozenset({"cd/stream.c"}),                 # cd/stream.c: a movie's sectors
}

# Coroutine stack-switching primitives in port/src/game/battling/thread.c must never appear in state_functions:
# only pcBattlingMainTask and recordBattlingGpuTime are real saved callbacks there.
THREAD_ALLOWED_FUNCTIONS = frozenset({"pcBattlingMainTask", "recordBattlingGpuTime"})
STATE_FORBIDDEN_FUNCTIONS = frozenset({
    "func_8008BB00", "func_8008BB1C", "yieldBattlingThread", "resumeBattlingThread",
    "initBattlingThread", "pcBattlingThreadRestart", "portBattlingSwitch", "portBattlingEntry",
    "battlingThreadStart", "newStack", "pcThreadOf",
})


@functools.lru_cache(maxsize=None)
def game_code(path: str) -> bool:
    """Whether a source file, as an image's DWARF names it, holds the game's code: its C (src/, engine/, include/)
    or the PC's functions in its modules (port/src/game/)."""
    for mark, home in (("/port/src/game/", "port/src/game"), ("/engine/", "engine"), ("/src/", "src"),
                       ("/include/", "include")):
        at = path.find(mark)
        while at >= 0:
            if (ROOT / home / path[at + len(mark):]).is_file():
                return True
            at = path.find(mark, at + 1)
    return False


def state_handlers(extra_roots: tuple[Path, ...] = ()) -> dict[str, frozenset[str]]:
    """STATE_CALLBACKS and the event queue's handlers, each mapped to its defining file(s) under port/src/."""
    by_name: dict[str, set[str]] = {name: set(files) for name, files in STATE_CALLBACKS.items()}
    port_roots = [ROOT / "port/src"]
    for root in extra_roots:
        sub = root / "port/src"
        if sub.is_dir() and sub.resolve() != (ROOT / "port/src").resolve():
            port_roots.append(sub)
    for port_src in port_roots:
        for path in port_src.rglob("*.c"):
            if "test" in path.parts:
                continue
            rel = path.relative_to(port_src).as_posix()
            for name in re.findall(r"^HW_EVENT_HANDLER\((\w+)\)", path.read_text(errors="replace"), re.M):
                by_name.setdefault(name, set()).add(rel)
    return {name: frozenset(files) for name, files in by_name.items()}


def in_extra_source(path: str, extra_roots: tuple[Path, ...]) -> bool:
    """Whether a DWARF source path belongs to an explicit --source test root (excluding non-game port/src/)."""
    if not path or not extra_roots:
        return False
    if "/port/src/" in path and "/port/src/game/" not in path:
        return False
    p = Path(path)
    for root in extra_roots:
        if p == root or root in p.parents:
            return True
    return False


def state_functions(dies: dict, resolved, text_names: dict, handlers: dict[str, frozenset[str]],
                    extra_roots: tuple[Path, ...] = ()) -> list[int]:
    """The addresses of the functions a state's pointers may name (statecanon.py Decoder.unfit): the game's own and
    the handlers above. No other: the port's own functions (files, windows, the network) are nothing the game's
    memory names, and a state comes from elsewhere. Coroutine stack-switching primitives in battling/thread.c are
    excluded. A function LTO left without an entry of its own matches by symbol name only when that name is not
    shared with any non-game/non-handler function and the address has no non-held DWARF entry."""
    at, names, non_held, entries = set(), set(), set(), set()
    for d in dies.values():
        if d["tag"] != "DW_TAG_subprogram" or d["attrs"].get("DW_AT_declaration"):
            continue
        a = resolved(d)
        name, path = a.get("DW_AT_name"), str(a.get("DW_AT_decl_file", ""))
        if not isinstance(name, str):
            continue
        norm = path.replace("\\", "/")
        if name in STATE_FORBIDDEN_FUNCTIONS or (norm.endswith("/port/src/game/battling/thread.c") and
                                                 name not in THREAD_ALLOWED_FUNCTIONS):
            held = False
        else:
            in_game = game_code(norm) or (bool(extra_roots) and in_extra_source(norm, extra_roots))
            handler_files = handlers.get(name)
            in_handler = bool(handler_files) and any(norm.endswith("/port/src/" + rel) for rel in handler_files)
            held = in_game or in_handler
        if "DW_AT_low_pc" in d["attrs"]:
            entries.add(d["attrs"]["DW_AT_low_pc"])
            if held:
                at.add(d["attrs"]["DW_AT_low_pc"])
            else:
                non_held.add(name)
        elif held:
            names.add(name)
        else:
            non_held.add(name)
    safe_names = (names - non_held) - STATE_FORBIDDEN_FUNCTIONS
    for addr, symbols_ in text_names.items():
        if addr not in at and addr not in entries and any(
                not CLONE_NAME.search(n) and re.sub(r"\.lto_priv\.\d+$", "", n) in safe_names
                for n in symbols_):
            at.add(addr)
    return sorted(a for a in at if a not in (0, (1 << 64) - 1))


def type_id(name: str) -> int:
    """A heap type's identity, as the PC computes it (port/src/game/main/statetypes.c pcStateTypeId): FNV-1a
    (32 bits) of the name without its blanks; 0 means untyped, so 0 becomes 1."""
    h = 0x811C9DC5
    for c in name.encode():
        if c not in b" \t\n":
            h = ((h ^ c) * 0x01000193) & 0xFFFFFFFF
    return h or 1


def macro_args(text: str, start: int) -> list[str] | None:
    """The top-level arguments of the macro call whose "(" is at start."""
    depth = 0; args = []; cur = start + 1
    for i in range(start, len(text)):
        c = text[i]
        if c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
            if depth == 0:
                args.append(text[cur:i].strip()); return args
        elif c == "," and depth == 1:
            args.append(text[cur:i].strip()); cur = i + 1
    return None


STATE_MACRO = re.compile(r"\b(PC_HEAP_OF|PC_HEAP_ONE|PC_STATE_[A-Z_]+)\s*\(")
# The state rules' macros (include/pc_state.h; docs/CANONICAL_STATES.md 17.2) and their argument counts. The set
# is closed: the rules language is fixed in the first canonical release, so any other PC_STATE_* macro fails the
# gate here, before a schema could carry a rule some release's converter does not know.
RULE_MACROS = {
    "PC_STATE_WAS": 4, "PC_STATE_VAR_WAS": 3, "PC_STATE_TYPE_WAS": 3, "PC_STATE_TAG_WAS": 3, "PC_STATE_FN_WAS": 3,
    "PC_STATE_VALUES": 4, "PC_STATE_VAR_VALUES": 3, "PC_STATE_RESET": 3, "PC_STATE_VAR_RESET": 2,
    "PC_STATE_REMOVED": 4, "PC_STATE_VAR_REMOVED": 3, "PC_STATE_DEFAULT": 3, "PC_STATE_VAR_DEFAULT": 2,
    "PC_STATE_HASHES": 2,
}
OTHER_STATE_MACROS = {"PC_STATE_AT", "PC_STATE_NAME", "PC_STATE_COUNTED", "PC_STATE_TAIL", "PC_STATE_UNION",
                      "PC_STATE_MEMBER", "PC_STATE_VARIABLE"}
REVISION_DEFINE = re.compile(r"^\s*#\s*define\s+PC_STATE_REVISION\s+(\d+)\s*$", re.M)


def state_annotations(roots: list[Path]):
    """include/pc_state.h's annotations in the C a build compiles: the heap type names (PC_HEAP_OF, PC_HEAP_ONE,
    PC_STATE_AT, PC_STATE_NAME), the counted arrays (PC_STATE_COUNTED), the union rules, and the state rules
    (RULE_MACROS, with the macro's arguments), each with where it is; the state revision (PC_STATE_REVISION's
    values found, pc_state.h's own too); and the PC_STATE_* macros this tool does not know."""
    names = defaultdict(list); counted = []; unions = []
    rules = []; revisions = set(); unknown = []
    for root in roots:
        for f in sorted(list(root.rglob("*.c")) + list(root.rglob("*.h"))):
            text = f.read_text(errors="replace")
            if "PC_STATE_REVISION" in text:
                revisions.update(int(v) for v in REVISION_DEFINE.findall(text))
            if f.name == "pc_state.h":
                continue
            if "PC_HEAP_OF" not in text and "PC_HEAP_ONE" not in text and "PC_STATE_" not in text:
                continue
            for m in STATE_MACRO.finditer(text):
                line = text.count("\n", 0, m.start()) + 1
                if text[text.rfind("\n", 0, m.start()) + 1:m.start()].lstrip().startswith(("#define", "*", "//")):
                    continue
                where = f"{f.relative_to(ROOT).as_posix() if ROOT in f.parents else f}:{line}"
                kind = m.group(1)
                if kind.startswith("PC_STATE_") and kind not in RULE_MACROS and kind not in OTHER_STATE_MACROS:
                    unknown.append(f"{kind} ({where}): not a state macro this tool knows (include/pc_state.h)")
                    continue
                args = macro_args(text, m.end() - 1)
                if not args:
                    continue
                if kind in RULE_MACROS:
                    if len(args) != RULE_MACROS[kind]:
                        unknown.append(f"{kind} ({where}): {len(args)} arguments, it takes {RULE_MACROS[kind]}")
                    else:
                        rules.append({"macro": kind, "args": args, "at": where, "file": f.resolve()})
                    continue
                if kind == "PC_STATE_COUNTED" and len(args) == 4:
                    counted.append({"type": args[0], "array": args[1], "count": args[2], "extra": int(args[3], 0),
                                    "at": where})
                elif kind == "PC_STATE_TAIL" and len(args) == 2:  # the array fills the rest of the block
                    counted.append({"type": args[0], "array": args[1], "count": None, "extra": 0, "at": where})
                elif kind == "PC_STATE_UNION" and len(args) == 4:  # the view a selector member names
                    views = [v.strip() for v in args[3].strip().strip("()").split(",")]
                    unions.append({"type": args[0], "member": args[1], "selector": args[2], "views": views, "at": where})
                elif kind == "PC_STATE_AT" and len(args) == 3:
                    names[args[1]].append(where)
                elif kind in ("PC_HEAP_OF", "PC_STATE_NAME") and args:
                    names[args[0]].append(where)
                elif kind == "PC_HEAP_ONE" and args:  # one T, then bytes: its name says so (#T "[1]")
                    names[args[0] + "[1]"].append(where)
    return names, counted, unions, rules, revisions, unknown


DWARFDUMP = None  # --dwarfdump


INT_LITERAL = re.compile(r"\s*([-+]?)\s*(0[xX][0-9a-fA-F]+|\d+)[uUlL]*\s*$")
STRING_LITERAL = re.compile(r'\s*"([^"\\]*)"\s*$')
ID_MODULE = re.compile(r"^\w+:(?:[0-9a-f]{8}|pc:\w+)(?::\w+)?$")  # field:800adc04, main:pc:name (:name: a collision)
ID_PLATFORM = re.compile(r"^pc:[\w./\-]+:\w+$")                   # pc:system/hw.c:name


def int_arg(text: str):
    m = INT_LITERAL.match(text)
    return None if m is None else (-1 if m.group(1) == "-" else 1) * int(m.group(2), 0)


def string_arg(text: str):
    m = STRING_LITERAL.match(text)
    return None if m is None else m.group(1)


def list_arg(text: str, item) -> list | None:
    """A parenthesized list of items: ("a", "b"), ((0, 1), (2, 3)); None when it does not parse."""
    t = text.strip()
    if not (t.startswith("(") and t.endswith(")")):
        return None
    inner = t[1:-1]
    out = []; depth = 0; cur = 0
    for i, c in enumerate(inner + ","):
        if c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
        elif c == "," and depth == 0:
            part = inner[cur:i].strip(); cur = i + 1
            if not part:
                if i < len(inner):
                    return None
                continue
            v = item(part)
            if v is None:
                return None
            out.append(v)
    return out if out else None


def pair_arg(text: str):
    """(old, new): two integer literals."""
    t = text.strip()
    if not (t.startswith("(") and t.endswith(")")):
        return None
    parts = t[1:-1].split(",")
    if len(parts) != 2:
        return None
    a, b = int_arg(parts[0]), int_arg(parts[1])
    return None if a is None or b is None else [a, b]


def old_key(text: str) -> str:
    """A member's key from its name as statecanon's field_key makes it (an offset tag: +<hex>, else pc:<name>), or
    the key itself ("+1c", "pc:name", "+1c:name")."""
    if text.startswith(("+", "pc:")):
        return text
    m = FIELD_TAG.match(text)
    return f"+{int(m.group(1), 16):x}" if m else f"pc:{text}"


def state_rules(raw: list, revisions: set, table: dict, variables: list, part_files: dict, type_names: dict,
                struct_keys: dict, fn_names: set) -> tuple[dict, list[str]]:
    """The state rules (include/pc_state.h's RULE_MACROS; docs/CANONICAL_STATES.md 17.2) as the schema keeps them,
    each target resolved against this build's types and variables, and the problems found: an unknown name, a
    member a rule cannot apply to, a revision out of range, an old identity this build still has (no identity is
    used twice: a rule's old name must name nothing now), two rules giving one name at one revision.

    struct_keys: a struct's name (its own or a typedef's) -> the schema type keys of its DWARF entries (one per
    compile unit). A field rule names every entry: the converter finds a type's rules by the entry it holds."""
    import statecanon as cn
    problems = []
    revision = max(revisions) if revisions else 0
    if len(revisions) > 1:
        problems.append(f"PC_STATE_REVISION has several values: {sorted(revisions)}")
    keyed, _ = cn.keyed_variables([dict(v) for v in variables])
    ids = {v["id"] for v in keyed}
    by_name = defaultdict(list)
    for v in keyed:
        by_name[v["name"]].append(v)

    def kind_of(tid):
        return table.get(tid, {}).get("k")

    def int_like(tid, bits=None):
        """An integer (an enum too), a bitfield, or a one-dimensional array of integers: what values and defaults
        apply to; (low, high) of what it holds per element, or None."""
        t = table.get(tid, {})
        if bits is not None:
            return 0, (1 << bits) - 1
        if t.get("k") == "arr" and kind_of(t.get("of")) == "int":
            t = table[t["of"]]
        if t.get("k") != "int" or not t.get("size") or t["size"] > 8:
            return None
        n = 8 * t["size"]  # (and within 64-bit signed: what the schema's JSON carries to the C reader)
        return (-(1 << (n - 1)), (1 << (n - 1)) - 1) if t.get("signed") else (0, min((1 << n) - 1, (1 << 63) - 1))

    def member(tname, path, where):
        """(type keys, key, field) of T's member path through unnamed structs, the same in every entry of T."""
        keys = sorted(struct_keys.get(tname, ()))
        if not keys:
            problems.append(f"{where}: no struct or union {tname} in this build")
            return None
        out, last = [], None
        for k in keys:
            tid, f = k, None
            names = path.split(".")
            for i, n in enumerate(names):
                t = table.get(tid, {})
                if t.get("k") not in ("struct", "union"):
                    f = None; break
                f = next((x for x in t["fields"] if x["name"] == n), None)
                if f is None:
                    break
                if i < len(names) - 1:
                    tid = f["type"]
            if f is None:
                problems.append(f"{where}: {tname} has no member {path}")
                return None
            seen = set(); key = None
            for x in table[tid]["fields"]:
                kx = cn.Encoder.field_key(None, x, seen)
                if x is f:  # (a union's views go by their names)
                    key = x["name"] if table[tid]["k"] == "union" else kx
            if last is not None and (key, f.get("bits")) != (last[0], last[1].get("bits")):
                problems.append(f"{where}: {tname}.{path} is not the same member in every compile unit")
                return None
            last = (key, f)
            out.append(tid)
        return sorted(set(out)), last[0], last[1]

    def variable(name, file, where):
        found = by_name.get(name, [])
        if len(found) > 1:  # statics of one name in several files: the macro's own
            found = [v for v in found if v.get("file") and Path(v["file"]).resolve() == file] or found
        if len(found) != 1:
            problems.append(f"{where}: {'no' if not found else 'more than one'} saved variable {name} in this build")
            return None
        return found[0]

    def fits(rng, values, where, what):
        bad = [x for x in values if not rng[0] <= x <= rng[1]]
        if bad:
            problems.append(f"{where}: {what} {bad[0]} does not fit {rng[0]}..{rng[1]}")
            return False
        return True

    out = []
    for r in raw:
        mac, a, where = r["macro"], r["args"], r["at"]
        hist = mac not in ("PC_STATE_DEFAULT", "PC_STATE_VAR_DEFAULT", "PC_STATE_HASHES")
        rule = {}
        if hist:
            rev = int_arg(a[0])
            if rev is None or not 1 <= rev <= revision:
                problems.append(f"{mac} ({where}): revision {a[0]} is not from 1 to PC_STATE_REVISION ({revision})")
                continue
            rule["rev"] = rev; a = a[1:]
        kind = {"PC_STATE_WAS": "was", "PC_STATE_VAR_WAS": "was", "PC_STATE_TYPE_WAS": "was", "PC_STATE_TAG_WAS": "was",
                "PC_STATE_FN_WAS": "was",
                "PC_STATE_VALUES": "values", "PC_STATE_VAR_VALUES": "values", "PC_STATE_RESET": "reset",
                "PC_STATE_VAR_RESET": "reset", "PC_STATE_REMOVED": "removed", "PC_STATE_VAR_REMOVED": "removed",
                "PC_STATE_DEFAULT": "default", "PC_STATE_VAR_DEFAULT": "default", "PC_STATE_HASHES": "hashes"}[mac]
        rule = {"kind": kind, **rule}
        label = f"{mac} ({where})"
        if mac in ("PC_STATE_WAS", "PC_STATE_VALUES", "PC_STATE_RESET", "PC_STATE_DEFAULT", "PC_STATE_HASHES"):
            tname, path = a[0].strip(), re.sub(r"\s+", "", a[1])
            m = member(tname, path, label)
            if m is None:
                continue
            tids, key, f = m
            rule.update({"type": tname, "member": path, "tids": tids, "field": key})
            rng = int_like(f["type"], f.get("bits"))
            if mac == "PC_STATE_WAS":
                old = string_arg(a[2])
                if not old:
                    problems.append(f"{label}: the old name is not a string"); continue
                union = table[tids[0]]["k"] == "union"
                ok = old if union else old_key(old)
                taken = {x["name"] for x in table[tids[0]]["fields"]} if union else \
                    {cn.Encoder.field_key(None, x, s) for s in [set()] for x in table[tids[0]]["fields"]}
                if ok == key or ok in taken:
                    problems.append(f"{label}: the old key {ok} is a member of {tname} in this build (no key names two "
                                    "members)"); continue
                rule["old"] = ok
            elif mac == "PC_STATE_VALUES":
                pairs = list_arg(a[2], pair_arg)
                if rng is None or pairs is None:
                    problems.append(f"{label}: " + ("not an integer member" if rng is None else
                                                    "the values are not ((old, new), ...) of integer literals"))
                    continue
                if not fits(rng, [x for p in pairs for x in p], label, "the value"):
                    continue
                rule["map"] = pairs
            elif mac == "PC_STATE_DEFAULT":
                v = int_arg(a[2])
                if rng is None or v is None:
                    problems.append(f"{label}: " + ("not an integer member" if rng is None else
                                                    "the default is not an integer literal"))
                    continue
                if not fits(rng, [v], label, "the default"):
                    continue
                rule["value"] = v
            elif mac == "PC_STATE_HASHES" and (f.get("bits") is not None or table.get(f["type"], {}).get("k") != "int"
                                               or table[f["type"]]["size"] != 4):
                problems.append(f"{label}: type hashes are a 32-bit integer member"); continue
        elif mac in ("PC_STATE_VAR_WAS", "PC_STATE_VAR_VALUES", "PC_STATE_VAR_RESET", "PC_STATE_VAR_DEFAULT"):
            v = variable(a[0].strip(), r["file"], label)
            if v is None:
                continue
            rule.update({"var": v["id"], "name": v["name"]})
            rng = int_like(v["tid"])
            if mac == "PC_STATE_VAR_WAS":
                old = string_arg(a[1])
                if not old:
                    problems.append(f"{label}: the old identity is not a string"); continue
                if ":" not in old:  # a PC variable's old name: its identity in the same module or file
                    if v.get("module") and v.get("retail") is not None:
                        problems.append(f"{label}: {v['id']} is a retail address: give the old identity"); continue
                    old = v["id"].rsplit(":", 1)[0] + ":" + old
                if not (ID_MODULE.match(old) or ID_PLATFORM.match(old)) or old == v["id"] or old in ids:
                    problems.append(f"{label}: the old identity {old} is " + (
                        "a variable of this build (no identity names two variables)" if old in ids else "not one"))
                    continue
                rule["old"] = old
            elif mac == "PC_STATE_VAR_VALUES":
                pairs = list_arg(a[1], pair_arg)
                if rng is None or pairs is None:
                    problems.append(f"{label}: " + ("not an integer variable" if rng is None else
                                                    "the values are not ((old, new), ...) of integer literals"))
                    continue
                if not fits(rng, [x for p in pairs for x in p], label, "the value"):
                    continue
                rule["map"] = pairs
            elif mac == "PC_STATE_VAR_DEFAULT":
                d = int_arg(a[1])
                if rng is None or d is None:
                    problems.append(f"{label}: " + ("not an integer variable" if rng is None else
                                                    "the default is not an integer literal"))
                    continue
                if not fits(rng, [d], label, "the default"):
                    continue
                rule["value"] = d
        elif mac == "PC_STATE_TYPE_WAS":
            tname, old = a[0].strip(), string_arg(a[1])
            if tname not in struct_keys or tname not in type_names:
                problems.append(f"{label}: no struct or union {tname} in this build"); continue
            if not old or old in type_names or old == tname:
                problems.append(f"{label}: the old name {old} is " + (
                    "a type of this build (no name names two types)" if old in type_names else "not one"))
                continue
            rule.update({"typename": tname, "old": old})
        elif mac == "PC_STATE_TAG_WAS":
            tag, old = string_arg(a[0]), string_arg(a[1])
            if not tag or not old or tag == old or tag.partition(".")[0] not in part_files or "." not in old:
                problems.append(f"{label}: a tag is \"part.expression\" of a part this build saves"); continue
            rule.update({"tag": tag, "old": old})
        elif mac == "PC_STATE_FN_WAS":
            name, old = a[0].strip(), string_arg(a[1])
            if name not in fn_names:
                problems.append(f"{label}: no function {name} in this build"); continue
            if not old or old == name or old in fn_names:
                problems.append(f"{label}: the old name {old} is " + (
                    "a function of this build (no name names two functions)" if old in fn_names else "not one"))
                continue
            rule.update({"fn": name, "old": old})
        elif mac == "PC_STATE_REMOVED":
            tname, value, olds = a[0].strip(), int_arg(a[1]), list_arg(a[2], string_arg)
            keys = sorted(struct_keys.get(tname, ()))
            if not keys or value is None or not olds:
                problems.append(f"{label}: " + ("no struct or union " + tname if not keys else
                                                "the value is not an integer literal" if value is None else
                                                "the names are not (\"name\", ...)"))
                continue
            taken = {cn.Encoder.field_key(None, x, s) for s in [set()] for x in table[keys[0]]["fields"]}
            fields = [old_key(o) for o in olds]
            if any(k in taken for k in fields):
                problems.append(f"{label}: {tname} still has {next(k for k in fields if k in taken)}"); continue
            rule.update({"type": tname, "tids": keys, "fields": fields, "value": value})
        elif mac == "PC_STATE_VAR_REMOVED":
            value, olds = int_arg(a[0]), list_arg(a[1], string_arg)
            if value is None or not olds or any(not (ID_MODULE.match(o) or ID_PLATFORM.match(o)) for o in olds):
                problems.append(f"{label}: (value, (\"identity\", ...)) with identities like field:800adc04"); continue
            if any(o in ids for o in olds):
                problems.append(f"{label}: {next(o for o in olds if o in ids)} is a variable of this build"); continue
            rule.update({"vars": olds, "value": value})
        rule["at"] = where
        out.append(rule)

    # No identity names two things at any revision: a rename's old name is free from the rename on (above), and two
    # renames never give one old name to two targets that both had it at once.
    space = defaultdict(list)  # (namespace, old) -> [(rev, target)]
    for rule in out:
        if rule["kind"] != "was":
            continue
        ns = ("field", tuple(rule["tids"])) if "field" in rule else ("var",) if "var" in rule else \
            ("type",) if "typename" in rule else ("fn",) if "fn" in rule else ("tag",)
        target = rule.get("field") or rule.get("var") or rule.get("typename") or rule.get("fn") or rule.get("tag")
        space[ns + (rule["old"],)].append((rule["rev"], target, rule["at"]))
    for (*ns, old), uses in space.items():
        if len({t for _, t, _ in uses}) > 1:
            problems.append(f"PC_STATE_*WAS ({uses[0][2]}, {uses[1][2]}): {old} is the old name of two things")
    by_target = defaultdict(list)
    for rule in out:
        if rule["kind"] == "was":
            t = (rule.get("field"), tuple(rule.get("tids", ())), rule.get("var"), rule.get("typename"), rule.get("tag"),
                 rule.get("fn"))
            by_target[t].append(rule)
    for rs in by_target.values():
        revs = [x["rev"] for x in rs]
        if len(set(revs)) != len(revs):
            problems.append(f"PC_STATE_*WAS ({rs[0]['at']}): two renames of one thing at one revision")
    return {"language": cn.RULES_LANGUAGE, "revision": revision, "list": out}, problems


def dwarfdump() -> str:
    if DWARFDUMP:
        return DWARFDUMP
    sdk = Path(os.environ.get("ANDROID_HOME") or Path.home() / "Android/sdk")
    for c in ("llvm-dwarfdump", *sorted(sdk.glob("ndk/*/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-dwarfdump"))):
        p = shutil.which(str(c)) if isinstance(c, str) else (str(c) if c.exists() else None)
        if p:
            return p
    raise SystemExit("state_schema: no llvm-dwarfdump (install LLVM or the Android NDK)")


# A variable's place that is not the address of the whole of it: Clang stores a static that only ever holds two values
# as which of the two, in one byte (DW_OP_deref_size), and takes an array or a struct apart (DW_OP_piece). Address 0:
# what the link left out. A local pointer whose value is a fixed address ends in DW_OP_stack_value right after the
# address (no dereference or piece) and is not stored in memory at all.
TORN_PLACE = re.compile(
    r"(?:DW_OP_addr 0x0*[1-9a-f][0-9a-f]*|DW_OP_addrx 0x[0-9a-f]+)"
    r"(?:, DW_OP_plus_uconst 0x[0-9a-f]+)?, (?:DW_OP_deref|DW_OP_(?:bit_)?piece)"
)


def parse_value(v: str):
    """An attribute's value: a string, a reference (offset), a number, an address location, a flag."""
    if v.startswith('"'):
        return v[1:v.rindex('"')]
    m = NUMBER_RE.match(v)
    if m:
        return int(m.group(1), 16)
    # (an object at an offset into a block of merged globals: AArch64's clang merges a file's statics)
    m = re.match(r"DW_OP_addr(x?) 0x([0-9a-f]+)(?:, DW_OP_plus_uconst 0x([0-9a-f]+))?$", v)
    if m:
        value, addend = int(m.group(2), 16), int(m.group(3) or "0", 16)
        return ("addrx", value, addend) if m.group(1) else ("addr", value + addend)
    if v in ("true", "false"):
        return v == "true"
    if re.match(r"^-?\d+$", v):
        return int(v)
    return v


def address_tables(exe: Path) -> dict[int, list[int]]:
    """DW_AT_addr_base -> addresses. LLVM decodes the target's address size and byte order. With --verbose
    it gives each .debug_addr header's section offset. The base points to the first entry, past the initial
    length (4 bytes for DWARF32, 12 for DWARF64) and 4 bytes for the version, address and segment sizes."""
    out = subprocess.run([dwarfdump(), "--debug-addr", "--verbose", str(exe)], stdout=subprocess.PIPE, text=True)
    tables = {}
    if out.returncode == 0:
        for m in re.finditer(r"^0x([0-9a-f]+): Address table header: .*format = DWARF(32|64), .*\n"
                             r"Addrs: \[((?:\s+0x[0-9a-f]+)*)\s*\]", out.stdout, re.M):
            base = int(m.group(1), 16) + (8 if m.group(2) == "32" else 16)
            tables[base] = [int(addr, 16) for addr in m.group(3).split()]
    return tables


def resolve_addrx(exe: Path, off: int, tables: dict, base: int | None, loc: tuple) -> tuple:
    """A fixed location in one compile unit's table, bounded by that table even when another follows."""
    _, index, addend = loc
    if base is None:
        why = "no DW_AT_addr_base"
    elif base not in tables:
        why = f"no .debug_addr table for DW_AT_addr_base {base}"
    elif index >= len(tables[base]):
        why = f"index out of range for .debug_addr table at {base:#x}"
    else:
        return ("addr", tables[base][index] + addend)
    raise SystemExit(f"state_schema: {exe}: DIE {off:#x}: DW_OP_addrx {index:#x}: {why}")


# clang names a lambda's type and an unnamed struct by where it is ("(lambda at /home/.../port/src/ui/l10n.cpp:12:3)"),
# in the type's name and in every function and signature naming it (xg-89ft.87)
PLACE_NAME = re.compile(r"\(((?:lambda|unnamed|anonymous)[\w ]*) at (/[^:()]*)")


def dist_path(path: str, build: str) -> str:
    """A source's absolute path as a build to hand out names it (port/CMakeLists.txt XG_DIST's -ffile-prefix-map):
    the build folder's as build/, the repository's and the home's relative to them (a home shorter than /home/x
    left alone, as there). A development build's schema then names a lambda as that one's does, with no path of
    this machine in it, which --verify refuses."""
    home = os.path.expanduser("~")
    for prefix, to in ((build, "build/"), (str(ROOT), ""), (home if len(home) > 6 else "", "")):
        for p in dict.fromkeys((prefix.rstrip("/"), real_path(prefix) if prefix else "")):
            if p and path.startswith(p + "/"):
                return to + path[len(p) + 1:]
    return path


def place_names(name: str, build: str) -> str:
    """A name with the places clang writes in it ("(lambda at /home/...:12:3)") as dist_path has them."""
    return PLACE_NAME.sub(lambda p: f"({p.group(1)} at {dist_path(p.group(2), build)}", name) if " at /" in name else name


def dump_entries(out):
    """llvm-dwarfdump --debug-info's entries, each a string: "0000002a:   DW_TAG_member" (its offset, two blanks for each
    level), then a line for each attribute, "                DW_AT_name\t(\"m1C_position\")"."""
    rest = ""
    while text := out.read(1 << 20):
        *whole, rest = (rest + text).split("\n0x")
        yield from whole
    yield rest


def read_dies(exe: Path, build: Path, keep: set[str] = KEEP_TAGS, comp_dir: str | None = None) -> dict:
    """offset -> {tag, attrs, children, parent}; only the tags (keep) and attributes a schema needs, and only
    the compile units of this repository (the game C, the port) and of the build (the generated sources, gen/,
    in the build's folder, which need not be in the repository's: /mnt/Games/scratch/...). comp_dir: only the
    compile units compiled in that folder (one engine's of an image with both: --part)."""
    dies: dict[int, dict] = {}
    indexed = []  # (compile unit, entry) for retained DW_OP_addrx locations only
    stack: list[tuple[int, int, int | None]] = []  # (depth, offset or -1 if left out, the nearest kept: it or one above)
    skip_cu = False
    cu_off, cu_ours = None, True  # (comp_dir: the unit being read, and whether its folder was the one asked for)
    root, gen = str(ROOT), str(build)

    @functools.lru_cache(maxsize=None)  # (a few hundred files, each named by thousands of entries)
    def decl_file(value: str):
        v = parse_value(value)
        if not isinstance(v, str) or not v:
            return v
        if not v.startswith("/") and "../" in v:
            # a build whose objects a compile cache shares (port/CMakeLists.txt XG_SHARED_OBJECTS): a
            # declaration's file is from the repository through the build folder
            v = str(ROOT / v)
        if not v.startswith("/"):
            # a build to hand out names its files from the repository (-ffile-prefix-map, port/CMakeLists.txt
            # XG_DIST: "port/src/system/hw.c"): read as a development build's absolute names are, below
            # (every test there looks for "/port/src/" and the like)
            return "/" + v
        # by its real path: a tree reached through a symbolic link (a worktree parked on another disk)
        # names its files by the link, and ROOT and the build are resolved
        return real_path(v)

    proc = subprocess.Popen([dwarfdump(), "--debug-info", str(exe)], stdout=subprocess.PIPE, text=True, bufsize=1 << 20)
    for entry in dump_entries(proc.stdout):
        # (3.6 million for one engine, 20 million lines: only the kept ones' are looked at, and without regular expressions)
        head, _, attributes = entry.partition("\n")
        offset, _, name = head.partition(":")
        tag = name.strip()
        if not tag.startswith("DW_TAG_"):  # (NULL, a list's end, or a unit's header)
            continue
        off = int(offset, 16)
        if not cu_ours and not skip_cu and cu_off is not None:  # the unit's attributes are read: not this part's
            skip_cu = True
            dies.pop(cu_off, None)
        unit = tag == "DW_TAG_compile_unit"
        if unit:
            skip_cu = False
            stack.clear()
            cu_off, cu_ours = off, comp_dir is None
        if skip_cu:
            continue
        depth = (len(name) - len(name.lstrip()) - 1) // 2
        while stack and stack[-1][0] >= depth:
            stack.pop()
        _, above, parent = stack[-1] if stack else (0, -1, None)
        if tag not in keep or (tag in PARAM_TAGS and (
                above < 0 or dies[above]["tag"] not in ("DW_TAG_subprogram", "DW_TAG_subroutine_type"))):
            # (a parameter only as a function's or a function type's own child: an inlined call's are not)
            stack.append((depth, -1, parent))
            continue
        attrs: dict = {}
        dies[off] = {"tag": tag, "attrs": attrs, "children": [], "parent": parent}
        if parent is not None:
            dies[parent]["children"].append(off)
        stack.append((depth, off, off))
        for line in attributes.split("\n"):
            attr, _, value = line.partition("\t")
            attr = attr.lstrip()
            if attr not in KEEP_ATTRS or not value.endswith(")"):  # (a list of places goes on in lines of its own)
                continue
            if attr == "DW_AT_decl_file":
                attrs[attr] = decl_file(value[1:-1])
                continue
            v = parse_value(value[1:-1])
            if attr == "DW_AT_location" and isinstance(v, tuple) and v[0] == "addrx":
                indexed.append((cu_off, off))
            elif attr == "DW_AT_name" and isinstance(v, str):
                if unit and not v.startswith("/") and "../" in v:
                    v = str(build / v)  # (XG_SHARED_OBJECTS, as decl_file: a unit's name is from the build folder)
                v = real_path(v) if unit and v.startswith("/") else place_names(v, gen)
            attrs[attr] = v
            if unit and attr == "DW_AT_comp_dir" and comp_dir is not None:
                cu_ours = (real_path(v) if isinstance(v, str) and v.startswith("/") else v) == comp_dir
            # LTO's partitions ("<artificial>") hold the definitions of what was optimised across files
            if unit and attr == "DW_AT_name" and root not in v and gen not in v and v != "<artificial>" and \
                    not v.startswith(("src/", "port/", "engine/", "gen/", "build/")):
                skip_cu = True
                del dies[off]
                break
    if not cu_ours and not skip_cu and cu_off is not None:  # (the last unit, with no entry after its own)
        dies.pop(cu_off, None)
    status = proc.wait()
    if indexed:
        tables = address_tables(exe)
        for cu, off in indexed:
            base = dies[cu]["attrs"].get("DW_AT_addr_base")
            attrs = dies[off]["attrs"]
            attrs["DW_AT_location"] = resolve_addrx(exe, off, tables, base, attrs["DW_AT_location"])
    if status != 0:
        raise SystemExit(f"state_schema: {dwarfdump()} --debug-info {exe} failed")
    return dies


# ---- a clang image's declarations, read with the host's GCC (xg-htn.60.8) -----------------------------
# The generated sources define the asm-defined data as byte arrays (gen/: u8 gameState[0x2358]) and the
# headers declare their real types, by which main retypes them; without those a state's pointers there move
# as bytes, and a conversion into another build keeps the writer's addresses. Clang writes no debug
# information for extern declarations; GCC does. So for an image whose compile units come from clang, the
# game C (the build's game_<module> targets, by CMake's compile commands: their defines, include folders and
# dialect) is compiled once more with the host's GCC, only to read what each declaration's type is called: a
# typedef, struct, union or enum, or a base type, by name, through pointers and arrays (their dimensions).
# Each name is then the image's own type of that name (its own compile unit's first): no layout comes from
# GCC, and the retyping's size check still guards each. The objects and what was read from them stay in the
# build (state_schema_gcc/), each compiled again only when its command, its source or a header it includes
# changes.

DECL_FORMAT = 1  # how state_schema_gcc/*.json record an object's declarations; another value reads them again
DECL_TAGS = {
    "DW_TAG_compile_unit", "DW_TAG_variable", "DW_TAG_typedef", "DW_TAG_base_type", "DW_TAG_structure_type",
    "DW_TAG_union_type", "DW_TAG_class_type", "DW_TAG_enumeration_type", "DW_TAG_pointer_type",
    "DW_TAG_const_type", "DW_TAG_volatile_type", "DW_TAG_restrict_type", "DW_TAG_atomic_type",
    "DW_TAG_array_type", "DW_TAG_subrange_type", "DW_TAG_subroutine_type",
}
NAMED_KIND = {"DW_TAG_typedef": "typedef", "DW_TAG_structure_type": "struct", "DW_TAG_class_type": "struct",
              "DW_TAG_union_type": "union", "DW_TAG_enumeration_type": "enum", "DW_TAG_base_type": "base"}
GCC_BASE = {"short int": "short", "short unsigned int": "unsigned short", "long int": "long",
            "long unsigned int": "unsigned long", "long long int": "long long",
            "long long unsigned int": "unsigned long long"}  # GCC's names of the base types, as clang names them
GCC_VALUE_FLAGS = ("-D", "-U", "-I", "-isystem", "-iquote", "-idirafter", "-include", "-imacros")
GCC_KEEP_FLAGS = {"-nostdinc", "-undef", "-ansi", "-funsigned-char", "-fsigned-char", "-fms-extensions",
                  "-fplan9-extensions"}


def host_gcc(name: str) -> tuple[str | None, str]:
    """The host's GCC (not a clang called gcc, as macOS has): its path and its version and target, or None
    and why not."""
    path = shutil.which(name)
    if path is None:
        return None, f"no GCC ({name}) on this machine"
    try:
        ver = subprocess.run([path, "--version"], capture_output=True, text=True, timeout=60).stdout
        machine = subprocess.run([path, "-dumpmachine"], capture_output=True, text=True, timeout=60).stdout.strip()
    except (OSError, subprocess.SubprocessError) as e:
        return None, f"{name} does not run ({e})"
    first = ver.splitlines()[0] if ver.strip() else ""
    if "Free Software Foundation" not in ver:
        return None, f"{name} is not GCC ({first or 'no version'})"
    return path, f"{first} {machine}"


def gcc_flags(args: list[str], cwd: Path) -> list[str]:
    """What of a compile command decides which declarations the C sees: its defines, include folders and
    files, and dialect. The rest (the target, the sysroot, optimisation, warnings, code generation) is the
    compiler's or the platform's; GCC takes its own headers for anything not in the include folders (libc)."""
    out = []
    i = 0
    while i < len(args):
        a = args[i]
        if a in GCC_VALUE_FLAGS and i + 1 < len(args):
            v = args[i + 1]
            if a not in ("-D", "-U") and (a not in ("-include", "-imacros") or (cwd / v).exists()):
                v = str(cwd / v)
            out += [a, v]
            i += 2
            continue
        if a[:2] in ("-D", "-U") or a.startswith("-std=") or a in GCC_KEEP_FLAGS:
            out.append(a)
        elif a.startswith("-I"):
            out.append("-I" + str(cwd / a[2:]))
        i += 1
    return out


def game_commands(build: Path) -> tuple[list[dict], str | None]:
    """The game C's compile commands, from CMake's compile_commands.json (port/CMakeLists.txt exports it with
    XG_STATE_SCHEMA): each source of a game_<module> target, with its folder and the flags GCC takes from it."""
    path = build / "compile_commands.json"
    if not path.exists():
        return [], "the build has no compile_commands.json (CMake: -DCMAKE_EXPORT_COMPILE_COMMANDS=ON)"
    try:
        entries = json.loads(path.read_text())
    except ValueError as e:
        return [], f"the build's compile_commands.json is unreadable ({e})"
    out, seen = [], set()
    for e in entries:
        args = e.get("arguments") or shlex.split(e.get("command", ""))
        output = e.get("output") or next((args[i + 1] for i in range(len(args) - 1) if args[i] == "-o"), "")
        if not re.search(r"(?:^|/)CMakeFiles/game_\w+\.dir/", output.replace("\\", "/")):
            continue
        cwd = Path(e.get("directory") or build)
        src = real_path(str(cwd / e["file"]))
        if src not in seen:
            seen.add(src)
            out.append({"file": src, "dir": cwd, "flags": gcc_flags(args[1:], cwd)})
    if not out:
        return [], "the build's compile_commands.json has no game C (no game_<module> target)"
    return out, None


def describe(dies: dict, off, depth: int = 0):
    """What a type of a GCC object's DWARF is called, as JSON: ["typedef", name], ["struct" | "union" | "enum",
    name], ["base", name, encoding], ["ptr", inner] (inner None: void), ["arr", [dimension or None, ...], element],
    ["fn"];
    None for void; ["?", what] for a type without a name to find it by (an anonymous struct)."""
    if off is None:
        return None
    d = dies.get(off)
    if d is None or depth > 32:
        return ["?", "an entry not read"]
    tag, a = d["tag"], d["attrs"]
    if tag in ("DW_TAG_const_type", "DW_TAG_volatile_type", "DW_TAG_restrict_type", "DW_TAG_atomic_type"):
        return describe(dies, a.get("DW_AT_type"), depth + 1)
    kind = NAMED_KIND.get(tag)
    if kind == "base":  # (and its encoding: the game C's char is unsigned, the port's signed)
        return ["base", a.get("DW_AT_name"), a.get("DW_AT_encoding")]
    if kind:
        return [kind, a["DW_AT_name"]] if a.get("DW_AT_name") else ["?", f"an anonymous {kind}"]
    if tag == "DW_TAG_pointer_type":
        return ["ptr", describe(dies, a.get("DW_AT_type"), depth + 1)]
    if tag == "DW_TAG_array_type":
        dims = []
        for c in d["children"]:
            s = dies[c]["attrs"]
            ub = s.get("DW_AT_upper_bound")
            dims.append(s["DW_AT_count"] if isinstance(s.get("DW_AT_count"), int) else
                        (0 if ub >= 1 << 63 else ub + 1) if isinstance(ub, int) else None)  # (no bound: T x[])
        return ["arr", dims, describe(dies, a.get("DW_AT_type"), depth + 1)]
    if tag == "DW_TAG_subroutine_type":
        return ["fn"]
    return ["?", tag]


def object_decls(obj: Path, build: Path) -> list:
    """[name, what its type is called] of each declaration in a GCC object (DW_AT_declaration: extern, at file
    scope or in a function), in the object's order."""
    dies = read_dies(obj, build, DECL_TAGS)
    return [[d["attrs"]["DW_AT_name"], describe(dies, d["attrs"]["DW_AT_type"])] for d in dies.values()
            if d["tag"] == "DW_TAG_variable" and d["attrs"].get("DW_AT_declaration") is True
            and d["attrs"].get("DW_AT_name") and d["attrs"].get("DW_AT_type") is not None]


def dep_files(text: str, cwd: Path) -> list[str]:
    """The files a GCC dependency file (-MD) names: the source and each header it included."""
    body = text.replace("\\\n", " ").replace("\\ ", "\0")
    body = body.split(":", 1)[1].split("\n", 1)[0] if ":" in body else ""
    return [str(cwd / p.replace("\0", " ")) for p in body.split()]


def gcc_declarations(build: Path, gcc: str, ident: str, entries: list[dict]) -> tuple[list, dict, list[str]]:
    """Each game C file's declarations, read with GCC (object_decls) or from the build's cache of them:
    ([(source, declarations or None)], counts, problems)."""
    import concurrent.futures, hashlib
    cache = build / "state_schema_gcc"
    digests: dict[str, str | None] = {}

    def digest(p: str):
        if p not in digests:
            try:
                digests[p] = hashlib.sha1(Path(p).read_bytes()).hexdigest()
            except OSError:
                digests[p] = None
        return digests[p]

    def one(e):
        src = e["file"]
        rel = (Path(src).relative_to(ROOT).as_posix() if Path(src).is_relative_to(ROOT) else
               "build/" + Path(src).relative_to(build).as_posix() if Path(src).is_relative_to(build) else
               "other/" + hashlib.sha1(src.encode()).hexdigest()[:16] + "-" + Path(src).name)
        base = cache / rel
        key = hashlib.sha1(json.dumps([DECL_FORMAT, ident, e["flags"], src]).encode()).hexdigest()
        side = base.with_name(base.name + ".json")
        with contextlib.suppress(OSError, ValueError, KeyError, AttributeError, TypeError):
            old = json.loads(side.read_text())
            if old["key"] == key and all(digest(p) == h for p, h in old["deps"].items()):
                return src, old["decls"], "cached", None
        obj, dep = base.with_name(base.name + ".o"), base.with_name(base.name + ".d")
        base.parent.mkdir(parents=True, exist_ok=True)
        p = subprocess.run([gcc, *e["flags"], "-fpermissive", "-w", "-g", "-O0", "-c", src, "-o", str(obj),
                            "-MD", "-MF", str(dep)], cwd=e["dir"], capture_output=True, text=True)
        if p.returncode != 0:
            err = next((ln for ln in p.stderr.splitlines() if "error" in ln), p.stderr.strip()[:300] or "failed")
            return src, None, "failed", f"{rel}: {gcc} cannot compile it: {err}"
        try:
            decls = object_decls(obj, build)
        except SystemExit as x:
            return src, None, "failed", f"{rel}: its object's debug information is unreadable ({x})"
        deps = dep_files(dep.read_text(), e["dir"])
        write_new(side, json.dumps({"key": key, "deps": {p_: digest(p_) for p_ in deps}, "decls": decls}).encode())
        return src, decls, "compiled", None

    jobs = int(os.environ.get("XG_YIELD_JOBS") or os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL") or os.cpu_count() or 4)
    with concurrent.futures.ThreadPoolExecutor(max(1, jobs)) as pool:
        done = list(pool.map(one, entries))
    counts = Counter(how for _, _, how, _ in done)
    return [(src, decls) for src, decls, _, _ in done], counts, [why for *_, why in done if why]


class ImageTypes:
    """An image's own types by name, for what GCC read the declarations' types to be called: typedefs, structs,
    unions, enums and base types (its compile unit's first, else the image's if every one of that name is laid
    out alike); a pointer or an array of one becomes a new entry of the image's (dies), as its DWARF would
    describe it."""

    def __init__(self, dies: dict, types: Types, build: Path):
        self.dies, self.types = dies, types
        self.in_cu: dict[tuple, list[int]] = defaultdict(list)  # (unit, kind, name) -> offsets
        self.anywhere: dict[tuple, list[int]] = defaultdict(list)  # (kind, name) -> offsets
        self.units: dict[str, int] = {}  # a source's real path -> its compile unit
        self.next = max(dies) + 1 if dies else 1
        self.memo, self.shapes, self.global_pick = {}, {}, {}
        self.void_targets = 0  # pointers whose target has no type of its name in the image
        cu = None
        for off, d in list(dies.items()):
            if d["tag"] == "DW_TAG_compile_unit":
                cu = off
                name = str(d["attrs"].get("DW_AT_name", ""))
                self.units.setdefault(real_path(name if name.startswith("/") else str(build / name[6:])
                                                if name.startswith("build/") else str(ROOT / name)), off)
                continue
            kind, name = NAMED_KIND.get(d["tag"]), d["attrs"].get("DW_AT_name")
            if kind and name:
                self.in_cu[(cu, kind, name)].append(off)
                self.anywhere[(kind, name)].append(off)

    def new(self, tag: str, attrs: dict, children=()) -> int:
        off = self.next
        self.next += 1
        self.dies[off] = {"tag": tag, "attrs": attrs, "children": list(children), "parent": None}
        for c in children:
            self.dies[c]["parent"] = off
        return off

    def shape(self, off):
        """What two types of one name must agree on to be the same: kind, name, size, members and their offsets."""
        if off not in self.shapes:
            o = self.types.strip(off)
            d = self.dies.get(o, {"tag": None, "attrs": {}, "children": []})
            a = d["attrs"]
            members = tuple((m["attrs"].get("DW_AT_name"), m["attrs"].get("DW_AT_data_member_location"),
                             m["attrs"].get("DW_AT_bit_size"), self.types.bit_offset(m["attrs"]),
                             self.types.name(m["attrs"].get("DW_AT_type")))
                            for m in (self.dies[c] for c in d["children"]) if m["tag"] == "DW_TAG_member")
            self.shapes[off] = (d["tag"], a.get("DW_AT_name"), self.types.size(o), a.get("DW_AT_encoding"),
                                self.types.name(a.get("DW_AT_type")), members)
        return self.shapes[off]

    def named(self, cu, kind: str, name: str, complete: bool, encoding=None):
        """(offset, None) of the image's type of that kind and name, complete (a size) when asked, a base type of
        that encoding; or (None, why)."""
        ok = (lambda o: self.types.size(o) > 0) if complete else (lambda o: True)
        if encoding is not None:
            ok = lambda o: self.dies[o]["attrs"].get("DW_AT_encoding") == encoding  # noqa: E731
        own = next((o for o in self.in_cu.get((cu, kind, name), ()) if ok(o)), None)
        if own is not None:
            return own, None
        key = (kind, name, complete, encoding)
        if key not in self.global_pick:
            every = [o for o in self.anywhere.get((kind, name), ()) if ok(o)]
            if not every:
                self.global_pick[key] = None, f"no {kind} {name} in its debug information"
            elif len({self.shape(o) for o in every}) > 1:
                self.global_pick[key] = None, f"{kind} {name}: laid out otherwise in another file"
            else:
                self.global_pick[key] = every[0], None
        return self.global_pick[key]

    def resolve(self, what, cu, complete: bool = True):
        """The image's type for what GCC called a declaration's type (describe): (offset, None) or (None, why)."""
        key = (cu, json.dumps(what), complete)
        if key not in self.memo:
            self.memo[key] = self._resolve(what, cu, complete)
        return self.memo[key]

    def _resolve(self, what, cu, complete):
        if what is None:
            return None, "void"
        k = what[0]
        if k in ("typedef", "struct", "union", "enum"):
            return self.named(cu, k, what[1], complete)
        if k == "base":
            return self.named(cu, "base", GCC_BASE.get(what[1], what[1]), True, what[2])
        if k == "fn":
            return self.new("DW_TAG_subroutine_type", {}), None
        if k == "ptr":
            # a pointer still, to void when the image has no type of that name: a state moves it by the address
            # it holds (its target's type types only the port's own parts' arrays: stateconvert.c pointedStruct)
            to, why = (None, None) if what[1] is None else self.resolve(what[1], cu, False)
            if why:
                self.void_targets += 1
            return self.new("DW_TAG_pointer_type", {} if to is None else {"DW_AT_type": to}), None
        if k == "arr":
            of, why = self.resolve(what[2], cu, True)
            if why:
                return None, why
            dims = [self.new("DW_TAG_subrange_type", {} if n is None else {"DW_AT_count": n}) for n in what[1]]
            return self.new("DW_TAG_array_type", {"DW_AT_type": of}, dims), None
        return None, f"{what[1]}, which has no name to find it by"


def plain(what) -> bool:
    """A declared type that holds no pointer, whatever its layout: a base type, or an array of them."""
    return what is not None and (what[0] == "base" or (what[0] == "arr" and plain(what[2])))


def clang_declared(dies: dict, types: Types, build: Path, gcc_name: str, report: list[str]):
    """main's declared (name -> the image's types of its declarations, in the image's order of compile units)
    for a clang image, from GCC's reading of the game C, and why each name declared by a type the image lacks
    (one that may hold a pointer: not plain) is so: (declared, unresolved, None), or (None, {}, why not)."""
    import time
    t0 = time.monotonic()
    gcc, ident = host_gcc(gcc_name)
    if gcc is None:
        return None, {}, ident
    entries, why = game_commands(build)
    if why:
        return None, {}, why
    image = ImageTypes(dies, types, build)
    order = {p: i for i, p in enumerate(image.units)}
    entries.sort(key=lambda e: order.get(e["file"], len(order)))
    files, counts, problems = gcc_declarations(build, gcc, ident, entries)
    for p_ in problems:
        print(f"state_schema: {p_}", file=sys.stderr)
    if problems:
        return None, {}, f"{len(problems)} of {len(entries)} game C files could not be read with {gcc_name} " \
                         f"({'; '.join(problems[:2])})"
    declared = defaultdict(list)
    unresolved = Counter()
    names: dict[str, str] = {}
    n = 0
    for src, decls in files:
        cu = image.units.get(src)
        for name, what in decls:
            n += 1
            off, why = image.resolve(what, cu)
            if off is None:
                unresolved[why] += 1
                if not plain(what):
                    names.setdefault(name, why)
            else:
                declared[name].append(off)
    report.append(f"  declarations read with {ident}: {len(files)} game C files ({counts['compiled']} compiled, "
                  f"{counts['cached']} cached) in {time.monotonic() - t0:.1f} s; {n} declarations, "
                  f"{n - sum(unresolved.values())} found in the image's own types, {sum(unresolved.values())} not; "
                  f"{image.void_targets} pointer types to a type the image lacks, kept as pointers to void")
    for why, k in unresolved.most_common(12):
        report.append(f"    {k}: {why}")
    return declared, names, None


# ---- the image: ELF (readelf, nm) or PE/COFF (its headers, nm) --------------------------------------

@functools.lru_cache(maxsize=None)
def real_path(name: str) -> str:
    return os.path.realpath(name)


def is_pe(exe: Path) -> bool:
    with exe.open("rb") as f:
        return f.read(2) == b"MZ"


class PeImage:
    """A PE32+ image's headers (Microsoft's PE/COFF specification): the preferred image base and the
    section table, each section's name resolved (a long name, "/n", is an offset into the COFF string
    table after the symbols: GNU ld writes long names when the image has debug information)."""
    DISCARDABLE, CODE, INITIALIZED, EXECUTE, READ = 0x02000000, 0x00000020, 0x00000040, 0x20000000, 0x40000000
    WRITE = 0x80000000

    def __init__(self, exe: Path):
        self.data = data = exe.read_bytes()
        if len(data) < 64:
            raise SystemExit(f"state_schema: {exe}: truncated image (DOS header)")
        pe = struct.unpack_from("<I", data, 0x3C)[0]
        if pe + 24 > len(data):
            raise SystemExit(f"state_schema: {exe}: truncated image (PE/COFF header)")
        if data[:2] != b"MZ" or data[pe:pe + 4] != b"PE\0\0":
            raise SystemExit(f"state_schema: {exe}: not a PE image")
        nsec, _, symptr, nsym, optsize = struct.unpack_from("<HIIIH", data, pe + 6)
        opt = pe + 24
        self.table = opt + optsize  # the section table, 40 bytes a section
        if optsize < 40 or self.table > len(data):  # through FileAlignment
            raise SystemExit(f"state_schema: {exe}: truncated image (PE optional header)")
        if struct.unpack_from("<H", data, opt)[0] != 0x20B:
            raise SystemExit(f"state_schema: {exe}: not a PE32+ (64-bit) image")
        self.base = struct.unpack_from("<Q", data, opt + 24)[0]
        self.file_alignment = struct.unpack_from("<I", data, opt + 36)[0]
        if self.table + 40 * nsec > len(data):
            raise SystemExit(f"state_schema: {exe}: truncated image (PE section table)")
        strtab = symptr + nsym * 18
        strend = None
        self.sections = []
        for i in range(nsec):
            pos = self.table + 40 * i
            raw, vsize, rva, rawsize, rawptr = struct.unpack_from("<8sIIII", data, pos)
            flags = struct.unpack_from("<I", data, pos + 36)[0]
            name = raw.rstrip(b"\0")
            if symptr and name.startswith(b"/") and name[1:].isdigit():
                if strend is None:  # Short names need none of the string table.
                    if strtab + 4 > len(data):
                        raise SystemExit(f"state_schema: {exe}: truncated image (COFF string table)")
                    size, = struct.unpack_from("<I", data, strtab)
                    strend = min(strtab + size, len(data))
                at = strtab + int(name[1:])
                if not strtab + 4 <= at < strend:
                    raise SystemExit(f"state_schema: {exe}: section name offset out of range in COFF string table")
                end = data.find(b"\0", at, strend)
                if end < 0:
                    raise SystemExit(f"state_schema: {exe}: unterminated section name in COFF string table")
                name = data[at:end]
            self.sections.append({"name": name.decode(errors="replace"), "rva": rva, "lo": self.base + rva,
                                  "vsize": vsize, "rawsize": rawsize, "rawptr": rawptr, "flags": flags})

    def file_bytes(self, sec) -> bytes:
        """A section as loaded: its raw data, zeros past it up to its virtual size."""
        n = min(sec["vsize"], sec["rawsize"])
        return self.data[sec["rawptr"]:sec["rawptr"] + n] + bytes(sec["vsize"] - n)


def has_debug_info(exe: Path) -> bool:
    if is_pe(exe):
        return any(sec["name"] == ".debug_info" for sec in PeImage(exe).sections)
    return ".debug_info" in subprocess.run(["readelf", "-SW", str(exe)], capture_output=True, text=True).stdout


def sections(exe: Path) -> dict[str, tuple[int, int]]:
    if is_pe(exe):
        img = PeImage(exe)
        return {sec["name"]: (sec["lo"], sec["lo"] + sec["vsize"]) for sec in img.sections}
    out = {}
    for line in subprocess.run(["readelf", "-SW", str(exe)], capture_output=True, text=True).stdout.splitlines():
        m = re.match(r"\s*\[\s*\d+\]\s+(\S+)\s+\S+\s+([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)", line)
        if m and int(m.group(2), 16):
            out[m.group(1)] = (int(m.group(2), 16), int(m.group(2), 16) + int(m.group(3), 16))
    return out


def pe_module_sections(secs: dict, syms: list) -> dict[str, tuple[int, int]]:
    """The Windows link keeps each module inside .data or .bss. Use the game's own bounds.
    Older images have separate PE sections, also used by builds without the linker script."""
    if any(re.fullmatch(r"xg(?:j?[oe])?(data|bss)_\w+", name) for name in secs):
        return secs
    bounds = {}
    for name, addr, _, _ in syms:
        m = re.fullmatch(r"__(start|stop)_(xg(?:j?[oe])?(data|bss)_\w+)", name)
        if m:
            bounds.setdefault((m[2], "." + m[3]), {})[m[1]] = addr
    modules = {}
    for (name, section), pair in bounds.items():
        lo, hi = pair.get("start"), pair.get("stop")
        start, end = secs.get(section, (0, 0))
        if lo is None or hi is None or not start <= lo <= hi <= end:
            raise SystemExit(f"state_schema: invalid bounds for {name} in {section}: {pair}")
        if lo < hi:  # an empty input had no PE section
            modules[name] = (lo, hi)
    return modules


def nm_tool(exe: Path) -> list[str]:
    """An nm that reads this image: the system's (binutils for every target), else MinGW's or LLVM's."""
    for tool in ("nm", "x86_64-w64-mingw32-nm", "llvm-nm"):
        if shutil.which(tool) and subprocess.run([tool, "--defined-only", str(exe)], capture_output=True).returncode == 0:
            return [tool]
    raise SystemExit(f"state_schema: no nm reads {exe}")


def symbols(exe: Path) -> list[list]:
    """Every defined symbol, [name, address, size, nm kind]: a state names functions and constants by them,
    and a build converting another build's state has only that build's schema (no executable). COFF symbols
    have no sizes (0 here; the variables' from DWARF are filled in by main). Not a thread's variable (ELF STT_TLS:
    disc.c's _Thread_local lastError), whose value is an offset into each thread's block, no address of the image
    (nm shows it as one: lastError.lto_priv.0 at 0)."""
    tls = set()
    if not is_pe(exe):  # (MinGW's thread variables are emulated: __emutls_v.<name>, an ordinary variable)
        for line in subprocess.run(["readelf", "-sW", str(exe)], capture_output=True, text=True).stdout.splitlines():
            f = line.split()
            if len(f) >= 8 and f[3] == "TLS" and f[0].endswith(":"):
                tls.add((f[7], int(f[1], 16)))
    rows = []
    for line in subprocess.run(nm_tool(exe) + ["-n", "-S", "--defined-only", str(exe)], capture_output=True,
                               text=True).stdout.splitlines():
        m = re.match(r"([0-9a-f]+) (?:([0-9a-f]+) )?(\S) (\S+)$", line)
        # (N, COFF: symbols of the debug sections, which stripping removes)
        if m and m.group(3) != "N" and (m.group(4), int(m.group(1), 16)) not in tls:
            rows.append([m.group(4), int(m.group(1), 16), int(m.group(2) or "0", 16), m.group(3)])
    return rows


def loaded_ranges(exe: Path) -> list[tuple[int, int]]:
    """The [start, end) address ranges of the image's sections that are loaded: ELF's allocated ones, a PE's
    without those the loader discards (debugging information)."""
    if is_pe(exe):
        return sorted((sec["lo"], sec["lo"] + sec["vsize"]) for sec in PeImage(exe).sections
                      if sec["vsize"] and not sec["flags"] & PeImage.DISCARDABLE)
    out = []
    for line in subprocess.run(["readelf", "-SW", str(exe)], capture_output=True, text=True).stdout.splitlines():
        m = re.match(r"\s*\[\s*\d+\]\s+(\S+)\s+\S+\s+([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)\s+\S+\s+(\S*)", line)
        if m and "A" in m.group(4) and int(m.group(2), 16) and int(m.group(3), 16):
            out.append((int(m.group(2), 16), int(m.group(2), 16) + int(m.group(3), 16)))
    return sorted(out)


RANGE_LIMIT = 32 << 20  # stateschema.c ST_MAX_EXTENT: the game refuses a schema with a longer range


def bounded_ranges(exe: Path, sections: list[tuple[int, int, int, bool]]) -> list[tuple[int, int, int, bool]]:
    """data_sections' rows, each longer than RANGE_LIMIT cut into pieces the game reads (Windows' .rdata holds every
    constant of both engines). A piece ends after a zero byte where it can: then no string lies in two."""
    if all(hi - lo <= RANGE_LIMIT for lo, hi, _, _ in sections):
        return sections
    data, out = exe.read_bytes(), []
    for lo, hi, fo, written in sections:
        while hi - lo > RANGE_LIMIT:
            size = data.rfind(b"\0", fo, fo + RANGE_LIMIT) + 1 - fo
            if size <= 0:
                size = RANGE_LIMIT
            out.append((lo, lo + size, fo, written))
            lo, fo = lo + size, fo + size
        out.append((lo, hi, fo, written))
    return out


def data_sections(exe: Path) -> list[tuple[int, int, int, bool]]:
    """An image's file-backed data: (start, end, file offset, whether the program may write it) of its allocated
    PROGBITS sections that are not code, a long one in pieces (bounded_ranges). PE: the sections of initialised data
    that stay loaded (not code, not discardable: no debug sections, no .reloc), each to the end of its raw data."""
    out = []
    if is_pe(exe):
        img = PeImage(exe)
        for sec in img.sections:
            f = sec["flags"]
            if f & PeImage.INITIALIZED and not f & (PeImage.CODE | PeImage.EXECUTE | PeImage.DISCARDABLE) and \
                    sec["rawsize"] and sec["vsize"]:
                lo, fo = sec["lo"], sec["rawptr"]
                size = min(sec["vsize"], sec["rawsize"])
                if fo + size > len(img.data):
                    raise SystemExit(f"state_schema: {exe}: read-only range [{lo:#x}, {lo + size:#x}), "
                                     f"file offsets [{fo:#x}, {fo + size:#x}): data missing from file")
                out.append((lo, lo + size, fo, bool(f & PeImage.WRITE)))
        return bounded_ranges(exe, out)
    for line in subprocess.run(["readelf", "-SW", str(exe)], capture_output=True, text=True).stdout.splitlines():
        m = re.match(r"\s*\[\s*\d+\]\s+(\S+)\s+(\S+)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+\S+\s+(\S*)", line)
        if m and m.group(2) == "PROGBITS" and "A" in m.group(6) and "X" not in m.group(6) and int(m.group(3), 16):
            lo = int(m.group(3), 16)
            out.append((lo, lo + int(m.group(5), 16), int(m.group(4), 16), "W" in m.group(6)))
    return bounded_ranges(exe, out)


def read_only(exe: Path) -> list[list[int]]:
    """The file-backed data that does not change: [start, end, file offset] of .rodata and the writable
    .data sections that hold the game's string tables (data_sections: every one, the port's own .data too)."""
    return [[lo, hi, fo] for lo, hi, fo, _ in data_sections(exe)]


def state_constants(exe: Path, modsec: list) -> list[list[int]]:
    """The constant data a state's pointers may name (statecanon.py Decoder.address): what the program cannot write,
    and the modules' own data, where the module link keeps the game's strings and tables (tools/pc_srcdata.py).
    Not the port's other data, which read_only has too: a state comes from elsewhere, and nothing of the game's
    points there."""
    out = []
    for lo, hi in sorted([(lo, hi) for lo, hi, _, written in data_sections(exe) if not written] +
                         [(lo, hi) for lo, hi, _, kind in modsec if kind == "data"]):
        if out and lo <= out[-1][1] and max(out[-1][1], hi) - out[-1][0] <= RANGE_LIMIT:
            out[-1][1] = max(out[-1][1], hi)
        else:
            out.append([lo, hi])
    return out


def stripped_read_only(exe: Path) -> list[list[int]]:
    """read_only as the image has it once stripped of its debug information (what a package ships, and the file
    a shipped schema's "exe" names): the image's own without any. ELF: the same (stripping keeps the file offsets of
    what loads). PE: the section table loses the debug sections, the headers end where it then ends (to the file
    alignment) and the raw data that stays follows in its order, each section to the file alignment: binutils'
    strip (--strip-debug, --strip-all) and llvm-strip lay a MinGW executable out so, 0x200 bytes earlier than
    before; --verify checks a shipped image has them."""
    ro = read_only(exe)
    if not is_pe(exe) or not debug_sections(exe):
        return ro
    img = PeImage(exe)
    align = lambda n: -(-n // img.file_alignment) * img.file_alignment  # noqa: E731
    kept = [sec for sec in img.sections if not pe_debug(sec["name"])]
    at, moved = align(img.table + 40 * len(kept)), {}
    for sec in sorted((sec for sec in kept if sec["rawsize"]), key=lambda sec: sec["rawptr"]):
        moved[sec["rawptr"]] = at
        at += align(sec["rawsize"])
    start = {fo: max(ptr for ptr in moved if ptr <= fo) for _, _, fo in ro}  # its section's (a piece may lie inside)
    return [[lo, hi, moved[start[fo]] + fo - start[fo]] for lo, hi, fo in ro]


ID_SEEDS = (0x243F6A8885A308D3, 0x13198A2E03707344)  # statefile.c stateBuildId's


def id_mix(ab: list[int], data: bytes) -> None:
    """statefile.c idMix: both halves of the id, the second with another seed."""
    ab[0] = state_hash(data, ab[0])
    ab[1] = state_hash(data, ab[1] ^ 0x5851F42D4C957F2D)


def elf_sections(exe: Path) -> tuple[bytes, list[tuple], bytes]:
    """The ELF image, its section headers in file order and their name table."""
    data = exe.read_bytes()
    if data.startswith(b"\x7fELF") and len(data) < 64:
        raise SystemExit(f"state_schema: {exe}: truncated image (ELF header)")
    if not data.startswith(b"\x7fELF\x02\x01"):
        raise SystemExit(f"state_schema: {exe}: not a 64-bit little-endian ELF")
    shoff, = struct.unpack_from("<Q", data, 0x28)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", data, 0x3A)
    if shentsize != 64 or not shnum or shstrndx >= shnum:
        return data, [], b""
    if shoff > len(data):
        raise SystemExit(f"state_schema: {exe}: section offset out of range (ELF section table)")
    if shoff + shentsize * shnum > len(data):
        raise SystemExit(f"state_schema: {exe}: truncated image (ELF section table)")
    heads = [struct.unpack_from("<IIQQQQIIQQ", data, shoff + shentsize * i) for i in range(shnum)]
    strs = heads[shstrndx]
    names = data[strs[4]:strs[4] + strs[5]]
    if any(h[0] and h[0] >= len(names) for h in heads):  # 0 means no name.
        raise SystemExit(f"state_schema: {exe}: invalid image section table (ELF section name offset out of range)")
    return data, heads, names + b"\0"


def elf_identity(exe: Path) -> bytes:
    """statefile.c computeImageId for ELF: every allocated section's name, address, size, type and flags in
    the section table's order, and the code (executable PROGBITS) itself; the build id of the image at its
    link addresses (no load bias), from the file. Stripping keeps all of it."""
    data, heads, names = elf_sections(exe)
    if not heads:
        raise SystemExit(f"state_schema: {exe}: no section table")
    ab = list(ID_SEEDS)
    for name, typ, flags, addr, off, size, *_ in heads:
        if not flags & 0x2:  # SHF_ALLOC
            continue
        text = names[name:names.index(b"\0", name)]
        id_mix(ab, text)
        id_mix(ab, struct.pack("<4Q", addr, size, typ, flags))
        if flags & 0x4 and typ == 1:  # SHF_EXECINSTR, SHT_PROGBITS
            id_mix(ab, data[off:off + size])
    return ab[0].to_bytes(8, "little") + ab[1].to_bytes(8, "little")


def pe_identity(exe: Path) -> bytes:
    """statefile.c computeImageId for PE: the preferred image base, then each section that stays loaded (not
    discardable: debug sections and .reloc left out) by its address, size and flags, and the code."""
    img = PeImage(exe)
    ab = list(ID_SEEDS)
    id_mix(ab, struct.pack("<Q", img.base))
    for sec in img.sections:
        if sec["flags"] & PeImage.DISCARDABLE:
            continue
        id_mix(ab, struct.pack("<3I", sec["rva"], sec["vsize"], sec["flags"]))
        if sec["flags"] & PeImage.CODE:
            id_mix(ab, img.file_bytes(sec))
    return ab[0].to_bytes(8, "little") + ab[1].to_bytes(8, "little")


def image_identity(exe: Path) -> dict:
    """The schema's "image": the format and the identity the game computes from its running image (statefile.h
    stateImageIdText): its hex."""
    pe = is_pe(exe)
    return {"format": "pe" if pe else "elf", "id": (pe_identity(exe) if pe else elf_identity(exe)).hex()}


def build_image(build: Path) -> Path | None:
    """The image a build's schema describes: its executable (xenogears or xenogears-enhanced, .exe on
    Windows) or, for a shared-library build, the game library its launcher loads (lib<name>.so)."""
    for name in ("xenogears", "xenogears-enhanced"):
        for exe in (build / name, build / f"{name}.exe"):
            if exe.exists():
                return (sc.game_library(exe) if exe.suffix != ".exe" else None) or exe
    return None


def retail_symbols(version: str) -> dict[str, dict[str, int]]:
    """module -> name -> retail address, from config/<ver>/symbols/<module>.txt."""
    out = {}
    for f in sorted((ROOT / "config" / version / "symbols").glob("*.txt")):
        names = {}
        for line in f.read_text(errors="replace").splitlines():
            m = re.match(r"\s*([A-Za-z_]\w*)\s*=\s*(0x[0-9A-Fa-f]+)\s*;", line)
            if m:
                names[m.group(1)] = int(m.group(2), 16)
        out[f.stem] = names
    return out


def inventory_state() -> set[tuple[str, str]]:
    """(file, name) of the platform statics a raw state saves (classed `state`)."""
    out = set()
    for line in (ROOT / "port/src/system/savestate_inventory.txt").read_text().splitlines():
        parts = line.split(None, 3)
        if len(parts) >= 3 and not line.startswith("#") and parts[2] == "state" and parts[1] != "*":
            out.add((parts[0], parts[1]))
    return out


class Types:
    """Normalised types, by DIE offset: kind, size, and per kind its parts."""

    def __init__(self, dies):
        self.dies = dies
        self.memo = {}

    def strip(self, off):
        """Through typedefs and qualifiers to the type itself."""
        seen = 0
        while off is not None and off in self.dies and seen < 64:
            d = self.dies[off]
            if d["tag"] in ("DW_TAG_typedef", "DW_TAG_const_type", "DW_TAG_volatile_type", "DW_TAG_restrict_type"):
                off = d["attrs"].get("DW_AT_type")
                seen += 1
                continue
            return off
        return off

    def name(self, off):
        d = self.dies.get(off)
        if d is None:
            return "void"
        n = d["attrs"].get("DW_AT_name")
        if n:
            return n
        if d["tag"] == "DW_TAG_pointer_type":
            return self.name(d["attrs"].get("DW_AT_type")) + "*"
        if d["tag"] in ("DW_TAG_const_type", "DW_TAG_volatile_type", "DW_TAG_typedef"):
            return self.name(d["attrs"].get("DW_AT_type"))
        if d["tag"] == "DW_TAG_array_type":
            return self.name(d["attrs"].get("DW_AT_type")) + "[]"
        return {"DW_TAG_structure_type": "struct <anon>", "DW_TAG_union_type": "union <anon>"}.get(d["tag"], d["tag"])

    def size(self, off):
        off = self.strip(off)
        d = self.dies.get(off)
        if d is None:
            return 0
        if "DW_AT_byte_size" in d["attrs"]:
            return d["attrs"]["DW_AT_byte_size"]
        if d["tag"] == "DW_TAG_array_type":
            n = 1
            for c in d["children"]:
                s = self.dies[c]["attrs"]
                n *= s.get("DW_AT_count", s.get("DW_AT_upper_bound", -1) + 1)
            return n * self.size(d["attrs"].get("DW_AT_type"))
        if d["tag"] == "DW_TAG_pointer_type":
            return 8
        return 0

    def bit_offset(self, a):
        """A bitfield's absolute little-endian bit offset, or None for an ordinary member."""
        if "DW_AT_data_bit_offset" in a:
            return a["DW_AT_data_bit_offset"]
        if "DW_AT_bit_size" not in a:
            return None
        bit = 8 * a.get("DW_AT_data_member_location", 0)
        if "DW_AT_bit_offset" in a:
            # Legacy offsets count from the most significant end of the storage unit.
            size = a.get("DW_AT_byte_size")
            if size is None:
                size = self.size(a.get("DW_AT_type"))
            bit += 8 * size - a["DW_AT_bit_offset"] - a["DW_AT_bit_size"]
        return bit


# ---- function signatures (xg-89ft.63) ------------------------------------------------------------------
# A state names the functions its pointers hold ({"fn": identity}), and a conversion carries a function pointer
# only onto a function of the signature the pointer's type declares (statecanon.py Decoder.unfit and sig_fits,
# stateconvert.c unfit). A signature is text, the same for one prototype in every compile unit (a type's DWARF
# offset is not), in the schema's format "signatures" (statecanon.py SIG_FORMAT):
#   SIG    = TYPE "(" PARAMS ")"                  the return type, then the parameters
#   PARAMS = "" | "?" | TYPE {"," TYPE} ["," "..."] | "..."     none (void), or no prototype ("?": K&R, any)
#   TYPE   = "v"                                  void
#          | ("i" | "u" | "f" | "b" | "c") BYTES  an integer by its sign (char and enums too), a float, a boolean,
#                                                 a complex number
#          | "p" TYPE                             a pointer
#          | "a" [COUNT] TYPE                     an array, a dimension each (int (*)[2][3] is "pa2a3i4")
#          | "s:" NAME ";" | "n:" NAME ";"       a struct or union by its tag, else the typedef that names it
#          | "F" SIG                              a function type (a pointer's target)
#          | "x"                                  a type the schema does not describe
# Typedefs and qualifiers (const, volatile, restrict, _Atomic) are looked through: s32 and int are one type.
SIG_STRIP = ("DW_TAG_typedef", "DW_TAG_const_type", "DW_TAG_volatile_type", "DW_TAG_restrict_type",
             "DW_TAG_atomic_type")
# A compiler's copies of a function for its own calls, with parameters of their own (GCC's IPA-SRA, constant
# propagation and split-off parts, LLVM's specialisations; by their symbols): no pointer's target, and the DWARF's
# prototype (their abstract origin's) is not theirs, so they record none
CLONE_NAME = re.compile(r"\.(isra|constprop|part|cold|specialized)(\.\d+)?(\.|$)")


def sig_type(dies: dict, off, depth: int = 0) -> str:
    """A type as a signature writes it (the grammar above)."""
    if off is None:
        return "v"
    named = None  # the innermost typedef's name: an unnamed struct's
    for _ in range(64):
        d = dies.get(off)
        if d is None:
            return "x"
        if d["tag"] not in SIG_STRIP:
            break
        if d["tag"] == "DW_TAG_typedef":
            named = d["attrs"].get("DW_AT_name")
        off = d["attrs"].get("DW_AT_type")
        if off is None:
            return "v"
    else:
        return "x"
    tag, a = d["tag"], d["attrs"]
    if depth > 16:
        return "x"
    if tag == "DW_TAG_enumeration_type" and "DW_AT_encoding" not in a and a.get("DW_AT_type") is not None:
        return sig_type(dies, a["DW_AT_type"], depth + 1)  # (clang: by its underlying type)
    if tag in ("DW_TAG_base_type", "DW_TAG_enumeration_type"):
        enc = str(a.get("DW_AT_encoding", "DW_ATE_unsigned" if tag == "DW_TAG_enumeration_type" else ""))
        kind = ("c" if "complex" in enc else "f" if "float" in enc else "b" if "boolean" in enc else
                "u" if "unsigned" in enc or "UTF" in enc else "i" if "signed" in enc else "x")
        return f"{kind}{a.get('DW_AT_byte_size', 0)}"
    if tag == "DW_TAG_pointer_type":
        return "p" + sig_type(dies, a.get("DW_AT_type"), depth + 1)
    if tag == "DW_TAG_array_type":
        dims = ""
        for c in d["children"]:
            s = dies[c]["attrs"]
            n = s.get("DW_AT_count")
            if not isinstance(n, int) and isinstance(s.get("DW_AT_upper_bound"), int):
                n = s["DW_AT_upper_bound"] + 1
            dims += "a" + (str(n) if isinstance(n, int) and 0 <= n < 1 << 32 else "")
        return (dims or "a") + sig_type(dies, a.get("DW_AT_type"), depth + 1)
    if tag in ("DW_TAG_structure_type", "DW_TAG_class_type", "DW_TAG_union_type"):
        name = a.get("DW_AT_name") or named or f"<{a.get('DW_AT_byte_size', 0)}>"
        return f"{'n' if tag == 'DW_TAG_union_type' else 's'}:{name};"
    if tag == "DW_TAG_subroutine_type":
        s = fn_sig(dies, off, depth + 1)
        return "F" + s if s is not None else "x"
    return "x"


def fn_sig(dies: dict, off, depth: int = 0) -> str | None:
    """The signature of a function type's or a function's entry: a function's as its abstract origin (LTO, an
    out-of-line copy of an inlined function) and its declaration (DW_AT_specification) declare it, the parameters
    those of the last of them with a prototype. None where the DWARF does not say: a function type only GCC's
    reading of a clang image's declarations names (ImageTypes.new: no unit)."""
    chain, seen = [], set()
    while off in dies and off not in seen and len(chain) < 8:
        seen.add(off)
        d = dies[off]
        chain.append(d)
        off = d["attrs"].get("DW_AT_abstract_origin", d["attrs"].get("DW_AT_specification"))
    if not chain or (chain[0]["tag"] == "DW_TAG_subroutine_type" and chain[0]["parent"] is None):
        return None
    ret = next((d["attrs"]["DW_AT_type"] for d in chain if d["attrs"].get("DW_AT_type") is not None), None)
    ret = sig_type(dies, ret, depth)
    unit = chain[-1]
    for _ in range(64):  # (the most abstract entry's compile unit: an LTO partition's says C whatever it holds)
        if unit["tag"] == "DW_TAG_compile_unit" or unit["parent"] not in dies:
            break
        unit = dies[unit["parent"]]
    # (C++ has no unprototyped functions, and its DWARF never says DW_AT_prototyped)
    cxx = "plus_plus" in str(unit["attrs"].get("DW_AT_language", ""))
    protos = [d for d in chain if cxx or d["attrs"].get("DW_AT_prototyped")]
    if not protos:
        return ret + "(?)"
    params = []
    for c in protos[-1]["children"]:
        p = dies[c]
        if p["tag"] == "DW_TAG_unspecified_parameters":
            params.append("...")
        elif p["tag"] == "DW_TAG_formal_parameter":
            t, n = p["attrs"].get("DW_AT_type"), 0
            while t is None and n < 8 and p["attrs"].get("DW_AT_abstract_origin") in dies:
                p = dies[p["attrs"]["DW_AT_abstract_origin"]]
                t, n = p["attrs"].get("DW_AT_type"), n + 1
            params.append(sig_type(dies, t, depth))
    return f"{ret}({','.join(params)})"


def pe_debug(name: str) -> bool:
    """A PE section of debug information: .debug_*, .zdebug_*, or a long name left without its string table."""
    return name.startswith((".debug", ".zdebug")) or re.fullmatch(r"/\d+", name) is not None


def debug_sections(exe: Path) -> list[str]:
    """The image's sections of debug information (.debug_*, .zdebug_*; in a PE, also a long name left without
    its string table)."""
    if is_pe(exe):
        return [sec["name"] for sec in PeImage(exe).sections if pe_debug(sec["name"])]
    _, heads, table = elf_sections(exe)
    names = [table[h[0]:table.index(b"\0", h[0])].decode(errors="replace") for h in heads]
    return [n for n in names if n.startswith((".debug", ".zdebug"))]


ABSOLUTE = re.compile(r"^(?:/|\\|[A-Za-z]:[\\/])|/home/|/Users/|\\Users\\")


def strings_of(value, out: list[str]) -> list[str]:
    """Every string in a JSON value, keys too."""
    if isinstance(value, str):
        out.append(value)
    elif isinstance(value, dict):
        for k, v in value.items():
            out.append(k)
            strings_of(v, out)
    elif isinstance(value, list):
        for v in value:
            strings_of(v, out)
    return out


# stateconvert.c and the saved parts' typed chunks. Sizes in bytes, common to the
# 64-bit builds we ship. For a member this is its own size, not the enclosing
# struct's (that can change independently). A variable-length chunk may name
# the pointer or array that owns it: these are storage sizes, not chunk lengths.
# test_state_schema checks coverage against the C, including the exceptions
# for raw chunks and local copies which partTarget deliberately does not find.
CONVERTER_GAME = {"heapFirstBlockData": ("main", 8), "pcSoundArena": ("main", 50688),
                  "pcStateRanges": ("main", 65544), "retailHeap": ("main", 196640),
                  "mechaEventAnimTracks": ("battle", 72)}
CONVERTER_REGIONS = {"gameStack": 8388608, "heapArena": 8388608, "pcScratchpad": 4096}
CONVERTER_TABLES = {"pad.strings", "gametext.arenaBytes", "gametextfont.glyphSnapshots"}
CONVERTER_PARTS = {
    ("api", "system/libapi.c"): {4: "critical testMisses", 96: "counters", 1024: "events"},
    ("arena", "system/arena.c"): {4: "pending versusConfig versusMirror versusPending versusTable"},
    ("battlespeed", "system/battlespeed.c"): {
        4: "battleText battleWait hidden lastBattleFrame lastCdAudio seenBattle seenCdAudio sinceShown "
         "textHold"},
    ("battlespeed", "system/fieldspeed.c"): {
        4: "fieldMovie transitionBattle transitionIdle transitionMenu transitionRoom"},
    ("boot", "cd/boot.c"): {4: "reload tablesDone"},
    ("bosslevel", "system/boss_level.c"): {244: "match", 480: "slots"},
    ("card", "card/bu.c"): {
        4: "instant powerOnScanDone started timeoutSlot turn",
        32: "search",
        304: "accesses",
        1344: "files"},
    ("drive", "cd/drive.c"): {
        1: "filterChannel filterFile mode sizeBits",
        4: "activity afterSeek eventCount eventSeq fifoPos fifoSize fifoStart haveLastHeader headLba "
         "lastReadLba motorOn muted paused seekTarget setlocPending setlocTarget shellLatch shellOpen "
         "streaming",
        8: "lastAckAt lastHeader replayDone replayFirst",
        2048: "events",
        2352: "sector"},
    ("etc", "system/libetc.c"): {4: "countBase lastVSync started videoMode", 8: "lastVSyncTime", 64: "callbacks"},
    ("gameid", "system/gameid.c"): {4: "gameCleared gameFresh gameId"},
    ("gameplay", "system/gameplay.c"): {
        4: "battleClass dialogueNext pendingRandomConfig retryKeepsClass",
        8: "autoSince autoWaiting",
        128: "dialogueWindows practiceCarry",
        1152: "enemyScriptStats"},
    ("gametext", "system/gametext.c"): {4: "printingAge", 1024: "printing", 16777216: "arenaBytes"},
    ("gametextfont", "system/gametext_font.c"): {362880: "glyphSnapshots"},
    ("gauntlet", "system/gauntlet.c"): {112744: "R"},
    ("gp0", "gpu/gp0.c"): {
        4: "cacheDirty cacheMaybeStaleCount cachePendUsed gp.checkMask gp.clipX0 gp.clipX1 gp.clipY0 "
         "gp.clipY1 gp.clutKey gp.count gp.e1 gp.loadH gp.loadPos gp.loadTotal gp.loadW gp.loadX "
         "gp.loadY gp.loading gp.needed gp.offX gp.offY gp.polyCmd gp.polyColor gp.polyGouraud "
         "gp.polyWantColor gp.polyline gp.setMask gp.texKey gp.texWindow",
        8: "cachePend",
        48: "gp.polyPrev",
        64: "gp.cmd",
        128: "gp.cmdAddr",
        256: "cacheMaybeStale cacheTiles",
        512: "gp.clut",
        3072: "gp.tex"},
    ("gpu", "gpu/libgpu.c"): {
        4: "g.callbackScheduled g.debug g.drawPending g.lastDrawVBlank g.vblanks",
        8: "g.drawSyncCallback terminator",
        20: "g.dispEnv",
        44: "g.display",
        104: "g.drawEnv"},
    ("gte", "gte/gte.c"): {128: "ctrlRegs dataRegs", 144: "precise"},
    ("hw", "system/hw.c"): {
        4: "delivering dotClocks gameSpeed interlacedVideo maskDepth palVideo queueCount vblankCount",
        8: "audioBaseA audioBaseV clockDeferred deliveringFrame nextVBlank queue queueSeq"},
    ("libc", "system/libc.c"): {4: "seed"},
    ("libcd", "cd/libcd.c"): {
        1: "dataEndIntr lastCom lastMode readyIntr status status1 syncIntr",
        4: "debugLevel dmaPending irqDepth lastPos mix",
        8: "cbData cbRead cbReady cbSync dataEndResult readyResult syncResult"},
    ("libgte", "gte/libgte.c"): {4: "matrixStackTop", 640: "matrixStack"},
    ("mdec", "mdec/mdec.c"): {
        2: "counter",
        4: "blockNo coefIndex colour command control depth feedLeft highNext kind paramsLeft qscale "
         "tableIndex word",
        8: "feed",
        128: "iq scaleTable",
        256: "coef",
        384: "planes"},
    ("memory", "system/memory.c"): {4: "gameModeNow", 64: "loadedModules", 65536: "savedModule"},
    ("options", "system/options.c"): {112: "start"},
    ("pad", "system/pad.c"): {
        4: "heldForFight padStarted",
        8: "padLength",
        16: "actuator padBuffer",
        192: "strings"},
    ("press", "mdec/libpress.c"): {
        4: "cmdActive generation outBusy outBytes spillLen spillPos stageFill tablesReady",
        8: "cmdEndAt decodeAt inAddr inCallback outAddr outCallback outDst outEndAt stage",
        132: "dctCommand iqCommand",
        768: "spill"},
    ("prim", "gpu/prim.c"): {8: "timCursor"},
    ("regional", "cd/regional.c"): {44: "movie"},
    ("spu", "system/spu.c"): {
        4: "powered spuEvent started transferAddr transferMode",
        8: "irqCallback lastSample mallocTable transferCallback",
        20: "reverb",
        512: "portSpuRegisters",
        3084: "headphones"},
    ("spucd", "spu/cdin.c"): {
        1: "frac",
        4: "lead queueCount queueHead taken",
        256: "ring",
        16384: "queueStep",
        65536: "queue"},
    ("spucore", "spu/core.c"): {528448: "spu"},
    ("storyend", "system/storyend.c"): {4: "lastRoom reached"},
    ("stream", "cd/stream.c"): {
        4: "endFrame expectSector frameNumber frameStart headerless lastFrame lastLoc masked readSlot "
         "ringSize startFrame typeBits writeSlot",
        8: "endCallback frameCallback ring"},
    ("swap", "cd/swap.c"): {4: "afterStop pending polls"},
    ("vlc", "mdec/vlc.c"): {4: "limit1 limit2", 48: "state1 state2"},
    ("vram", "gpu/vram.c"): {
        4: "owned.now uploadNext",
        8: "captureAge generation",
        48: "captures",
        256: "owned.written renderedTiles",
        1536: "uploads",
        8192: "owned.read",
        16384: "generations",
        1048576: "vramShadow"},
    ("wide", "gpu/wide.c"): {
        4: "pcVerticalCull pcWideCull pcWideOnlyScope pcWideView wd.arena wd.count wideSlotsLive",
        24: "wd.arenaUsed",
        6291456: "wd.arenaMem"},
    ("xa", "cd/xa.c"): {8: "history"},
}


def converter_names(schema: dict) -> list[str]:
    """Repeat the converter's lookups on a packed layout. In particular, a name
    somewhere in the image does not suffice: partTarget uses only the part's
    files, and the guard's window tables use only its first file."""
    import statecanon as cn
    from types import SimpleNamespace

    errors = []
    try:
        # As in stateschema.c loadVars: one typed entry per address, larger first.
        variables, _ = cn.keyed_variables([dict(v) for v in schema["variables"]])
        layout = SimpleNamespace(parts=schema["parts"], part_more=schema.get("part_more", {}),
                                 types=schema["types"], platform={})
        by_name = {}
        for v in variables:
            by_name.setdefault(v["name"], v)
            if v.get("platform"):
                layout.platform[v["platform"], v["name"]] = v

        def check_size(label, v, tid, offset, size):
            actual = layout.types.get(tid, {}).get("size")
            if not v["addr"] or v["size"] != layout.types.get(v["tid"], {}).get("size") or \
                    actual != size or offset < 0 or offset + size > v["size"]:
                errors.append(f"{label}: expected {size} bytes, type {actual}, storage {v['size']} at offset {offset}")

        for name, (module, size) in CONVERTER_GAME.items():
            v = by_name.get(name)
            if not v or v.get("module") != module:
                errors.append(f"missing {module}:{name}")
            else:
                check_size(name, v, v["tid"], 0, size)
        for name, size in CONVERTER_REGIONS.items():
            lo, hi = schema["regions"].get(name, (0, 0))
            if not lo or hi - lo != size:
                errors.append(f"{name}: expected region of {size} bytes, got {hi - lo}")
        for (part, file), groups in CONVERTER_PARTS.items():
            for size, names in groups.items():
                for name in names.split():
                    tag = f"{part}.{name}"
                    pt = cn.part_target(layout, tag)
                    if not pt or pt[0]["platform"] != file or pt[0].get("module"):
                        errors.append(f"missing {tag} ({file}, {size} bytes)")
                        continue
                    v, _, tid, offset = pt
                    if tag in CONVERTER_TABLES and layout.parts[part] != file:
                        errors.append(f"{tag}: {file} must be the part's own file")
                    if tag == "gpu.terminator" and v["id"] != "pc:gpu/libgpu.c:terminator":
                        errors.append(f"{tag}: wrong identity {v['id']}")
                    check_size(tag, v, tid, offset, size)
    except (AttributeError, KeyError, TypeError, ValueError) as e:
        errors.append(f"invalid save-state layout: {e}")
    return errors


def verify(shipped: Path, image: Path, stripped: bool, portable: bool = False, *,
           schema_label: str | None = None, image_label: str | None = None) -> int:
    """--verify: a schema to hand out against the image it ships with; --portable: one whose states convert."""
    problems = []
    data = shipped.read_bytes()
    try:
        if data[:8] != sc.SCHEMA_MAGIC:
            raise ValueError("not the packed form (XGSCHEMA)")
        schema = json.loads(sc.schema_text(data))
        if not isinstance(schema, dict):
            kind = {list: "array", str: "string", type(None): "null", bool: "boolean",
                    int: "number", float: "number"}[type(schema)]
            raise ValueError(f"schema JSON is not an object (got {kind})")
    except ValueError as e:
        print(f"state_schema: {schema_label or shipped}: {e}", file=sys.stderr)
        return 1
    # The verifier also handles tiny programs with no game modules or saved parts.
    if schema.get("parts") or (isinstance(schema.get("sections"), dict) and "main.data" in schema["sections"]):
        problems.extend(converter_names(schema))
    want = image_identity(image)
    if schema.get("image") != want:
        problems.append(f"it was read from another image ({schema.get('image')}; {image.name} is {want})")
    if schema.get("exe") != image.name:
        problems.append(f"its exe is {schema.get('exe')!r}, not the image's name {image.name!r}")
    if schema.get("ro") != stripped_read_only(image):  # (where statecanon.py reads a string from "exe")
        problems.append(f"its read-only ranges' file offsets are not those of {image.name} stripped")
    paths = sorted({s for s in strings_of(schema, []) if ABSOLUTE.search(s)})
    if paths:
        problems.append(f"{len(paths)} absolute paths in it: {', '.join(paths[:3])}")
    if stripped and (left := debug_sections(image)):
        problems.append(f"{image_label or image.name} still has debug information ({', '.join(left[:4])})")
    if portable and schema.get("portable") is False:
        problems.append(f"its states cannot convert to other builds: {schema.get('portable_why', '(no reason given)')}")
    for p_ in problems:
        print(f"state_schema: {schema_label or shipped.name}: {p_}", file=sys.stderr)
    if not problems:
        print(f"state-schema: {shipped.name} ({len(data)} bytes, {len(sc.schema_text(data))} as JSON) describes "
              f"{image.name} (image {want['format']} {want['id']}){', stripped' if stripped else ''}")
    return 1 if problems else 0


def verify_apk(apk: Path, portable: bool = False) -> int:
    """--verify-apk: each game library of an APK with its schema in the APK's assets."""
    import tempfile, zipfile, zlib
    try:
        z = zipfile.ZipFile(apk)
    except (OSError, zipfile.BadZipFile, NotImplementedError, UnicodeDecodeError, OverflowError) as e:
        why = e.strerror if isinstance(e, OSError) and e.strerror else str(e)
        print(f"state_schema: {apk}: {why}", file=sys.stderr)
        return 1

    # zipfile uses RuntimeError for encryption and unsupported methods. Each codec has its own errors.
    read_errors = (zipfile.BadZipFile, OSError, EOFError, RuntimeError, UnicodeDecodeError, OverflowError, zlib.error)
    if getattr(zipfile, "lzma", None):
        read_errors += (zipfile.lzma.LZMAError,)
    if getattr(zipfile, "zstd", None):  # Python 3.14+
        read_errors += (zipfile.zstd.ZstdError,)

    problems = 0

    def bad_member(member, why):
        nonlocal problems
        print(f"state_schema: {apk.name}: {member}: {why}", file=sys.stderr)
        problems += 1

    with z, tempfile.TemporaryDirectory() as tmp:
        names = set(z.namelist())
        libs = sorted(n for n in names if re.fullmatch(r"lib/[^/]+/libxenogears[^/]*\.so", n))
        want = {f"assets/schemas/{n.split('/')[1]}/{Path(n).stem}.xgschema": n for n in libs}
        for n in sorted(names):
            if n.startswith("assets/schemas/") and not n.endswith("/") and n not in want:
                print(f"state_schema: {apk.name}: {n} is no game library's", file=sys.stderr)
                problems += 1
        if not libs:
            print(f"state_schema: {apk.name}: no game library (lib/<abi>/libxenogears*.so)", file=sys.stderr)
            problems += 1
        for i, (asset, lib) in enumerate(want.items()):
            if asset not in names:
                print(f"state_schema: {apk.name}: {lib} has no state schema ({asset})", file=sys.stderr)
                problems += 1
                continue
            folder = Path(tmp) / str(i)  # Keep the ABI in the diagnostics, out of the temporary path.
            folder.mkdir()
            image, packed = folder / Path(lib).name, folder / Path(asset).name
            try:
                for member, path in ((lib, image), (asset, packed)):
                    path.write_bytes(z.read(member))
            except read_errors as e:
                bad_member(member, str(e) or "unexpected end of member")
                continue
            try:
                problems += verify(packed, image, True, portable,
                                   schema_label=f"{apk.name}: {asset}", image_label=lib)
            except SystemExit as e:  # The image readers name the temporary file.
                bad_member(lib, str(e).removeprefix(f"state_schema: {image}: "))
            except (struct.error, IndexError):
                bad_member(lib, "truncated image header or section table")
            except OverflowError:
                bad_member(lib, "section offset out of range")
            except ValueError as e:
                bad_member(lib, f"invalid image section table: {e}")
            except ZeroDivisionError:
                bad_member(lib, "zero PE file alignment")
            except RecursionError:
                bad_member(asset, "schema JSON nested too deeply")
    if not problems:
        print(f"state-schema: {apk.name}: {len(want)} game libraries, each with its schema")
    return 1 if problems else 0


def write_new(path: Path, data: bytes) -> None:
    """Replace a file as a whole (a reader never sees half of it)."""
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_bytes(data)
    os.replace(tmp, path)


def main() -> int:
    global DWARFDUMP
    verify_usage = "--verify SHIPPED --image IMAGE [--stripped] [--portable]"
    apk_usage = "--verify-apk APK [--portable]"
    summary, *_, verification, status = __doc__.split("\n\n")
    ap = argparse.ArgumentParser(
        usage=f"%(prog)s BUILD [options]\n       %(prog)s {verify_usage}\n       %(prog)s {apk_usage}",
        description=summary, epilog=f"{verification}\n\n{status}",
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("build", type=Path, nargs="?", metavar="BUILD", help="configured port build folder for generation")
    ap.add_argument("--json", type=Path, help="write the schema here (default BUILD/state_schema.json.gz)")
    ap.add_argument("--ship", type=Path, help="also write the schema to hand out here (packed, no path of this machine)")
    ap.add_argument("--image", type=Path, help="required with --verify. For generation, defaults to the build's "
                    "executable or game library")
    ap.add_argument("--dwarfdump", help="the llvm-dwarfdump to read the DWARF with (default: the system's or the NDK's)")
    ap.add_argument("--gcc", default="gcc", help="for an image compiled by clang: the host's GCC, which reads the "
                    "game C's declarations (default: gcc)")
    ap.add_argument("--quiet", action="store_true", help="no coverage report: the schema's line and problems only")
    ap.add_argument("--verify", type=Path, metavar="SHIPPED", help="check a schema to hand out against --image")
    ap.add_argument("--stripped", action="store_true", help="with --verify: the image must have no debug information")
    ap.add_argument("--portable", action="store_true", help="with --verify or --verify-apk: the schema must let its "
                    "states convert to other builds (a clang build's needs the host's GCC: portable_why)")
    ap.add_argument("--verify-apk", type=Path, metavar="APK", help="check each game library of an Android APK with "
                    "its schema in the APK's assets")
    ap.add_argument("--part", choices=sorted(PART_TAGS), help="for an image with both engines (XG_ENGINE=both): the "
                    "engine whose schema this is; BUILD is that engine's build folder")
    ap.add_argument("--map", type=Path, help="with --part: the image's link map (default: IMAGE.map)")
    ap.add_argument("--comp-dir", help="with --part: the engine's build folder as the debug information names it "
                    "(default: BUILD; a build to hand out names it build or build/enhanced)")
    ap.add_argument("--top", type=int, default=12, help="examples listed per finding")
    ap.add_argument("--source", type=Path, action="append",
                    help="read the heap annotations (include/pc_state.h) from this folder instead of the build's game C "
                         "and port/src (tests)")
    args = ap.parse_args()
    if args.verify_apk:
        if args.build is not None:
            ap.error(f"--verify-apk does not take a build folder. Use {apk_usage}")
        if args.verify:
            ap.error(f"--verify-apk cannot be combined with --verify. Use {apk_usage}")
        if args.image:
            ap.error(f"--verify-apk does not take --image. Use {apk_usage}")
        return verify_apk(args.verify_apk, args.portable)
    if args.verify:
        if args.build is not None:
            ap.error(f"--verify does not take a build folder. Use {verify_usage}")
        if args.image is None:
            ap.error(f"--verify requires --image. Use {verify_usage}")
        return verify(args.verify, args.image, args.stripped, args.portable)
    if args.build is None:
        ap.error("a build folder is needed")
    DWARFDUMP = args.dwarfdump
    build = args.build.resolve()
    cache = (build / "CMakeCache.txt").read_text() if (build / "CMakeCache.txt").exists() else ""
    version = (re.search(r"^XG_VERSION:\w+=(\w+)", cache, re.M) or [None, "US"])[1].lower()
    exe = args.image.resolve() if args.image else build_image(build)
    if exe is None or not exe.is_file():
        print(f"state_schema: no executable in {build}", file=sys.stderr)
        return 1
    if not has_debug_info(exe):
        print(f"state_schema: {exe} has no debug information (configure with -DCMAKE_BUILD_TYPE=RelWithDebInfo, "
              "or Release with -DXG_STATE_SCHEMA=ON)", file=sys.stderr)
        return 1
    report = contextlib.ExitStack()  # --quiet: the coverage report goes nowhere
    if args.quiet:
        report.enter_context(contextlib.redirect_stdout(io.StringIO()))

    secs = sections(exe)
    syms = symbols(exe)
    if is_pe(exe):
        secs = pe_module_sections(secs, syms)
    # (one engine's of an image with both: its part's sections carry its tag, xgodata_<module>)
    tag = PART_TAGS[args.part] if args.part else ""
    modsec = []  # (lo, hi, module, kind)
    for n, (lo, hi) in secs.items():
        m = re.match(rf"xg{tag}(data|bss)_(\w+)$", n)
        if m:
            modsec.append((lo, hi, m.group(2), m.group(1)))
    modsec.sort()
    if not modsec:
        both = not args.part and any(re.match(r"xgj?[oe](data|bss)_", n) for n in secs)
        print(f"state_schema: {exe} has no xg{tag}data_/xg{tag}bss_ sections " +
              ("(an image with both engines: name one with --part)" if both else
               "(not that engine's image?)" if args.part else "(no module bounds?)"),
              file=sys.stderr)
        return 1
    comp_dir, ranges = None, None
    if args.part:
        comp_dir = args.comp_dir if args.comp_dir else str(build)
        if comp_dir.startswith("/"):
            comp_dir = real_path(comp_dir)
        map_file = args.map or exe.with_name(exe.name + ".map")
        if not map_file.is_file():
            print(f"state_schema: --part needs the image's link map: no {map_file}", file=sys.stderr)
            return 1
        ranges = engine_part.part_ranges(map_file.read_text(errors="replace"), args.part, loaded_ranges(exe))
        if not ranges:
            print(f"state_schema: {map_file}: no section of the {args.part} part (not the link map of an image with "
                  "both engines?)", file=sys.stderr)
            return 1

    def module_of(addr):
        for lo, hi, mod, kind in modsec:
            if lo <= addr < hi:
                return mod, kind
        return None, None

    dies = read_dies(exe, build, comp_dir=comp_dir)
    if comp_dir is not None and not any(d["tag"] == "DW_TAG_compile_unit" for d in dies.values()):
        print(f"state_schema: {exe}: no compile unit was compiled in {comp_dir} (--comp-dir: the {args.part} "
              "engine's build folder as the debug information names it)", file=sys.stderr)
        return 1
    # Clang writes no debug information for extern declarations (GCC does), and the generated sources'
    # data (gen/: u8 arrays) take their real types from them: without them a state's pointers there move
    # as bytes, and a conversion into another build crashes it (xg-htn.60.8). The host's GCC reads them
    # (clang_declared); when it cannot, the schema keeps slots in their own build (stateportable.c:
    # portable false).
    clang = sorted({str(d["attrs"].get("DW_AT_producer", "")).split(" version")[0] for d in dies.values()
                    if d["tag"] == "DW_TAG_compile_unit" and "clang" in str(d["attrs"].get("DW_AT_producer", ""))})
    types = Types(dies)
    portable_why = None
    decl_report: list[str] = []
    gcc_declared, gcc_unresolved = None, {}
    if clang:
        gcc_declared, gcc_unresolved, why = clang_declared(dies, types, build, args.gcc, decl_report)
        if why:
            portable_why = (f"compiled by {clang[0]}, which writes no debug information for extern declarations, "
                            f"and {why}: the generated data's types are unknown (xg-htn.60.8)")
            print(f"state_schema: warning: this build's slots stay in it: {portable_why}", file=sys.stderr)
    retail = retail_symbols(version)
    inv = inventory_state()

    def retail_of(mod, name):
        """The retail address: the module's symbol file, else a splat label's own (D_8004F2F4)."""
        r = retail.get(mod, {}).get(name)
        if r is None:
            m = ADDR_NAME.match(name)
            if m:
                r = int(m.group(1), 16)
        return r

    def resolved(d):
        """A DIE's attributes with those of its declaration (DW_AT_specification) and, under LTO, its
        abstract origin, followed transitively."""
        a = dict(d["attrs"])
        for _ in range(8):
            ref = a.pop("DW_AT_specification", None) or a.pop("DW_AT_abstract_origin", None)
            if ref not in dies:
                break
            for k, v in dies[ref]["attrs"].items():
                a.setdefault(k, v)
        return a

    def is_const(off):
        """Whether an object of this type is constant: const itself, or an array of const elements (a
        position-independent build's tables of pointers: .data.rel.ro, which the module link puts in the
        module's data section, where a fixed-address build has them in .rodata)."""
        for _ in range(16):
            d = dies.get(off)
            if d is None:
                return False
            if d["tag"] == "DW_TAG_const_type":
                return True
            if d["tag"] not in ("DW_TAG_typedef", "DW_TAG_volatile_type", "DW_TAG_array_type"):
                return False
            off = d["attrs"].get("DW_AT_type")
        return False

    def game_c(f):
        """Whether a source is the game's C: src/ or engine/src/, and the port's own of it, port/src/game/."""
        return "/port/src/game/" in f or ("/src/" in f and "/port/" not in f and not f.startswith("/usr/"))

    # ---- variables with a fixed address ------------------------------------------------------
    variables = []
    torn = set()  # what a state must carry, but is not whole at one address (below)
    for off, d in dies.items():
        if d["tag"] != "DW_TAG_variable":
            continue
        loc = d["attrs"].get("DW_AT_location")
        fixed = isinstance(loc, tuple) and loc[0] == "addr"
        if not fixed and not (isinstance(loc, str) and TORN_PLACE.search(loc)):
            continue
        a = resolved(d)
        name = a.get("DW_AT_name")
        if not name:
            continue
        f = str(a.get("DW_AT_decl_file", ""))
        rel = f.split("/port/src/", 1)[1] if "/port/src/" in f else None
        if not fixed:
            if game_c(f) or (rel, name) in inv:
                torn.add(name)
            continue
        addr = loc[1]
        mod, kind = module_of(addr)
        variables.append({"name": name, "addr": addr, "type": a.get("DW_AT_type"), "size": types.size(a.get("DW_AT_type")),
                          "module": mod, "section": kind, "file": f, "platform": rel,
                          "external": a.get("DW_AT_external") is True,
                          "retail": retail_of(mod, name) if mod else None, "const": is_const(a.get("DW_AT_type"))})

    if torn and portable_why is None:
        portable_why = (f"{len(torn)} variables of a state are not whole at one address "
                        f"({', '.join(sorted(torn)[:5])}{', ...' if len(torn) > 5 else ''}): Clang keeps them so with "
                        "-fkeep-persistent-storage-variables (port/CMakeLists.txt)")
        print(f"state_schema: warning: this build's slots stay in it: {portable_why}", file=sys.stderr)

    # The generated sources define the asm-defined data as byte arrays (gen/: u8 gameState[0x2358]); the
    # headers declare their real types. A declaration's type of the same size is the one to encode by.
    # (A clang image's: GCC's reading of the game C, as the image's own types: clang_declared.)
    # Only a global's: an extern declaration (DW_AT_declaration) names it in every file, and a definition is
    # retyped by one only when it is a global itself (DW_AT_external). A static of the same name in another
    # file is another variable: LTO's abstract entry of one (no location either: ui/sections.cpp's
    # const char* names[2]) once made Battling's static u8 names[2][8] two pointers (xg-89ft.89).
    declared = gcc_declared if gcc_declared is not None else defaultdict(list)
    for off, d in dies.items() if gcc_declared is None else ():
        if d["tag"] == "DW_TAG_variable" and d["attrs"].get("DW_AT_declaration") is True and \
                "DW_AT_location" not in d["attrs"] and d["attrs"].get("DW_AT_name"):
            t = d["attrs"].get("DW_AT_type")
            if t is not None:
                declared[d["attrs"]["DW_AT_name"]].append(t)

    def is_bytes(off):
        o = types.strip(off)
        d = dies.get(o)
        if d is None or d["tag"] != "DW_TAG_array_type":
            return False
        e = dies.get(types.strip(d["attrs"].get("DW_AT_type")))
        # an array of scalars: the generated data's bytes (.byte) or words (.word, .half)
        return bool(e and e["tag"] == "DW_TAG_base_type")

    def open_array_elem(off):
        """The element type of an array declared without a size (extern T name[];), else None."""
        o = types.strip(off)
        d = dies.get(o)
        if d is None or d["tag"] != "DW_TAG_array_type" or types.size(o):
            return None
        return d["attrs"].get("DW_AT_type")

    word_kinds = {**STATE_ALIAS_KINDS, "scratch64": "scratch"}

    def word_alias(off):
        """Recognize a native address, ordering-table tag or scratch word."""
        base = dies.get(types.strip(off))
        if base is None or base["tag"] != "DW_TAG_base_type" or base["attrs"].get("DW_AT_byte_size") != 8:
            return None
        shown = types.name(off)
        name = shown if shown in word_kinds else base["attrs"].get("DW_AT_name")
        return name if name in word_kinds else None

    def meaningful(off):
        """A declared type that says more than the definition's integer: a pointer, or uptr/sptr/OTag."""
        if word_alias(off) in STATE_ALIAS_KINDS:
            return True
        return dies.get(types.strip(off), {}).get("tag") == "DW_TAG_pointer_type"

    retyped = 0
    for v in variables:
        t = v["defined"] = v["type"]
        if not v["external"]:  # (a static: its own definition's type)
            continue
        st = dies.get(types.strip(t)) if t is not None else None
        if st is not None and st["tag"] == "DW_TAG_base_type":
            for cand in declared.get(v["name"], []):
                if meaningful(cand) and types.size(cand) == v["size"]:
                    t = cand
                    retyped += 1
                    break
        if t is not None and is_bytes(t):
            for cand in declared.get(v["name"], []):
                if not is_bytes(cand) and types.size(cand) == v["size"]:
                    t = cand
                    retyped += 1
                    break
                elem = open_array_elem(cand)
                es = types.size(elem) if elem is not None else 0
                scalar = dies.get(types.strip(elem), {}).get("tag") == "DW_TAG_base_type" if elem is not None else True
                if es and v["size"] % es == 0 and not scalar:  # extern T x[] of a struct or pointer type
                    v["elem"], v["count"] = elem, v["size"] // es  # completed below, in the schema's table
                    retyped += 1
                    break
        v["type"] = t
    # A clang image's generated data left as bytes although the game C declares it, by a type the image's own
    # debug information lacks (one clang left out, an anonymous struct): its pointers would move as bytes
    left = sorted({v["name"] for v in variables if v["module"] and v["name"] in gcc_unresolved and
                   v["type"] == v["defined"] and v.get("elem") is None and v["type"] is not None and
                   (is_bytes(v["type"]) or dies.get(types.strip(v["type"]), {}).get("tag") == "DW_TAG_base_type")})
    if left and portable_why is None:
        portable_why = (f"compiled by {clang[0]}, which writes no debug information for extern declarations, and "
                        f"{len(left)} generated variables are declared by types not in its own "
                        f"({'; '.join(f'{n}: {gcc_unresolved[n]}' for n in left[:3])}) (xg-htn.60.8)")
        print(f"state_schema: warning: this build's slots stay in it: {portable_why}", file=sys.stderr)
    retyped_game = sum(1 for v in variables if v["module"] and (v["type"] != v["defined"] or v.get("elem") is not None))

    game = [v for v in variables if v["module"]]
    platform = [v for v in variables if not v["module"] and v["platform"] and (v["platform"], v["name"]) in inv]

    # ---- types the saved variables hold by value ------------------------------------------------
    struct_fields = Counter(); untagged = defaultdict(list); unions = Counter(); pointer_fields = Counter()
    fnptr_fields = Counter(); seen = set()

    def owner_of(off):
        """Whose layout a type is: the PS1 SDK's (fixed, field names suffice), the port's (PC-only, keyed by
        name) or the game's (needs offset tags)."""
        f = str(dies[off]["attrs"].get("DW_AT_decl_file", ""))
        if re.search(r"/include/(psyq|libgpu|libgte|libspu|libcd|libetc|libapi|libpress|libgs)", f) or f.endswith("/psyq.h"):
            return "PS1 SDK"
        if "/port/src/" in f:
            return "port"
        return "game"

    def walk(off, path, holder):
        shown = types.name(off)  # a typedef's name before it is stripped
        off = types.strip(off)
        if off is None or off not in dies:
            return
        d = dies[off]
        tag = d["tag"]
        if tag == "DW_TAG_array_type":
            walk(d["attrs"].get("DW_AT_type"), path + "[]", holder)
            return
        if tag == "DW_TAG_pointer_type":
            target = dies.get(types.strip(d["attrs"].get("DW_AT_type")))
            if target and target["tag"] == "DW_TAG_subroutine_type":
                fnptr_fields[holder] += 1
            else:
                pointer_fields[holder] += 1
            return
        if tag in ("DW_TAG_structure_type", "DW_TAG_union_type", "DW_TAG_class_type"):
            label = shown if "<anon>" not in shown else f"{shown} ({path})"
            if tag == "DW_TAG_union_type":
                unions[label + " in " + holder] += 1
            if off in seen:
                return
            seen.add(off)
            for c in d["children"]:
                m = dies[c]
                if m["tag"] != "DW_TAG_member":
                    continue
                fname = m["attrs"].get("DW_AT_name", "<anon>")
                struct_fields[holder] += 1
                if tag != "DW_TAG_union_type" and not FIELD_TAG.match(fname):
                    untagged[(owner_of(off), label)].append(fname)
                walk(m["attrs"].get("DW_AT_type"), path + "." + fname, holder)

    for v in game:
        walk(v["type"], v["name"], "game")
    for v in platform:
        walk(v["type"], v["name"], "platform")

    # ---- functions ---------------------------------------------------------------------------
    funcs = []
    for off, d in dies.items():
        if d["tag"] == "DW_TAG_subprogram" and "DW_AT_low_pc" in d["attrs"]:
            a = resolved(d)
            name = a.get("DW_AT_name")
            if name and a["DW_AT_low_pc"] not in (0, (1 << 64) - 1):  # (0, -1: a discarded function's tombstone)
                f = str(a.get("DW_AT_decl_file", ""))
                side = "port" if "/port/src/" in f else "game"
                ra = None
                if side == "game":
                    for mod, names in retail.items():
                        if name in names:
                            ra = names[name]; break
                f = {"name": name, "addr": a["DW_AT_low_pc"], "side": side, "retail": ra}
                sig = fn_sig(dies, off)
                if sig is not None:
                    f["sig"] = sig
                funcs.append(f)

    # ---- heap allocation sites in the game C (static count) --------------------------------------
    alloc_re = re.compile(r"\b(allocateHeap|allocateBattleHeap|allocateTextureRamForText|allocateHeapForEntity)\s*\(")
    sites = annotated = 0; unannotated_files = Counter(); site_list = []
    for f in sorted((ROOT / "src").rglob("*.c")):
        for n, line in enumerate(f.read_text(errors="replace").splitlines(), 1):
            if alloc_re.search(line) and not re.match(r"\s*(void|u16|u8|s32)\s*\*?\s*\w+\(.*\)\s*[;{]", line):
                sites += 1
                sized = "PC_HEAP_" in line
                annotated += sized
                if not sized:
                    unannotated_files[f.relative_to(ROOT).as_posix()] += 1
                site_list.append({"file": f.relative_to(ROOT).as_posix(), "line": n, "sized": sized})

    # ---- report ------------------------------------------------------------------------------
    gj = [v for v in game if v["retail"] is not None]
    gn = [v for v in game if v["retail"] is None]
    print(f"state schema of {exe.relative_to(ROOT) if ROOT in exe.parents else exe} ({version.upper()})")
    print(f"  DWARF entries kept: {len(dies)}; variables at fixed addresses: {len(variables)}")
    for line in decl_report:
        print(line)
    print(f"  generated data retyped by its declarations: {retyped}, {retyped_game} in game modules"
          + (" (clang: by GCC's reading)" if clang else ""))
    print(f"  game module variables: {len(game)} ({sum(v['size'] for v in game)} bytes), "
          f"{len(gj)} with a retail address, {len(gn)} without")
    def origin(v):
        f = v["file"]
        if "/port/src/" in f:
            return "PC files in game modules (port/src/)"
        if "/engine/" in f or re.search(r"/src/", f):
            return "game C (src/, engine/)"
        if "/gen/" in f or "/build/" in f:
            return "generated"
        return "no file (asm-defined data)" if not f else "other"
    for o in sorted({origin(v) for v in game}):
        part = [v for v in game if origin(v) == o]
        miss = [v for v in part if v["retail"] is None]
        print(f"    {o}: {len(part)}, {len(part) - len(miss)} with a retail address")
        if miss and not o.startswith("PC files"):
            by_file = Counter(Path(v["file"]).name or "?" for v in miss)
            print("      without, by file: " + ", ".join(f"{f} {n}" for f, n in by_file.most_common(args.top)))
            print("      e.g. " + ", ".join(v["name"] for v in miss[:args.top]))
    print(f"  platform statics classed state: {len(platform)} of {len(inv)} inventory entries found in DWARF")
    print(f"  struct fields saved by value: game {struct_fields['game']}, platform {struct_fields['platform']}")
    for who, note in (("game", "need an offset tag"), ("PS1 SDK", "the SDK's fixed layout: keyed by name"),
                      ("port", "PC-only: keyed by name")):
        part = {t: fs for (o, t), fs in untagged.items() if o == who}
        n = sum(len(set(v)) for v in part.values())
        print(f"  struct fields without an offset tag, {who} types ({note}): {n} in {len(part)} types")
        if who == "game":
            for t, fs in sorted(part.items(), key=lambda kv: -len(set(kv[1])))[:args.top]:
                print(f"    {t}: {len(set(fs))} ({', '.join(sorted(set(fs))[:6])}{'...' if len(set(fs)) > 6 else ''})")
    print(f"  unions saved by value: {sum(unions.values())} ({len(unions)} distinct)")
    for u, n in unions.most_common(args.top):
        print(f"    {u}: {n}")
    print(f"  pointer fields: game {pointer_fields['game']} data, {fnptr_fields['game']} function; "
          f"platform {pointer_fields['platform']} data, {fnptr_fields['platform']} function")
    fg = [f for f in funcs if f["side"] == "game"]
    print(f"  functions: {len(funcs)}; game {len(fg)}, {sum(1 for f in fg if f['retail'] is not None)} with a retail address")
    print(f"  heap allocation calls in src/: {sites}, {annotated} with a PC_HEAP_* size on the line, "
          f"{sites - annotated} without")
    print("    without, by file: " + ", ".join(f"{f} {n}" for f, n in unannotated_files.most_common(args.top)))

    out = args.json or (build / "state_schema.json.gz")
    # ---- the types a state's variables hold, for the canonical encoder (tools/statecanon.py) -------
    tids: dict[int, str] = {}
    table: dict[str, dict] = {}
    complete = {}  # struct/union name -> the DIE of a complete definition (a member may name a declaration)
    for off_, d_ in dies.items():
        if d_["tag"] in ("DW_TAG_structure_type", "DW_TAG_union_type") and d_["children"] and \
                "DW_AT_declaration" not in d_["attrs"] and d_["attrs"].get("DW_AT_name"):
            complete.setdefault((d_["tag"], d_["attrs"]["DW_AT_name"]), off_)

    def tid(off):
        """A type's id in the schema (its DIE offset), described in `table` once; typedefs and qualifiers
        are looked through, a struct keeps its typedef's name for messages."""
        shown = types.name(off)
        alias = word_alias(off)
        if alias is not None:
            # typedefs with a meaning for a state (include/common.h, include/psyq.h): an ordering table's link
            # (the length in the top byte, an address below it), an integer that holds an address (uptr,
            # sptr), a work area's word that no state carries (scratch64)
            table.setdefault(alias, {"k": word_kinds[alias], "size": 8, "name": alias})
            return alias
        off = types.strip(off)
        if off is None or off not in dies:
            return None
        d0 = dies[off]
        if d0["tag"] in ("DW_TAG_structure_type", "DW_TAG_union_type") and \
                ("DW_AT_declaration" in d0["attrs"] or not d0["children"]):
            off = complete.get((d0["tag"], d0["attrs"].get("DW_AT_name")), off)
        key = f"{off:x}"
        if off in tids:
            return key
        tids[off] = key
        d = dies[off]; tag = d["tag"]; a = d["attrs"]
        if tag == "DW_TAG_base_type":
            enc = str(a.get("DW_AT_encoding", ""))
            table[key] = {"k": "float" if "float" in enc else "int", "size": a.get("DW_AT_byte_size", 0),
                          "signed": "signed" in enc and "unsigned" not in enc, "name": a.get("DW_AT_name", shown)}
        elif tag == "DW_TAG_enumeration_type":
            table[key] = {"k": "int", "size": a.get("DW_AT_byte_size", 4), "signed": False, "name": shown}
        elif tag == "DW_TAG_pointer_type":
            target = dies.get(types.strip(a.get("DW_AT_type")))
            fn = bool(target and target["tag"] == "DW_TAG_subroutine_type")
            table[key] = {"k": "ptr", "size": 8, "fn": fn}
            sig = fn_sig(dies, types.strip(a.get("DW_AT_type"))) if fn else None
            if sig is not None:
                table[key]["sig"] = sig
            if not fn:
                table[key]["to"] = tid(a.get("DW_AT_type")) if a.get("DW_AT_type") is not None else None
        elif tag == "DW_TAG_array_type":
            dims = []
            for c in d["children"]:
                sa = dies[c]["attrs"]
                dims.append(sa.get("DW_AT_count", sa.get("DW_AT_upper_bound", -1) + 1))
            elem = tid(a.get("DW_AT_type"))
            for depth, n in enumerate(reversed(dims[1:])):  # int a[2][3]: an array of 2 arrays of 3
                inner = f"{key}.d{depth}"
                table[inner] = {"k": "arr", "of": elem, "n": n, "size": n * table[elem]["size"] if elem else 0}
                elem = inner
            n = dims[0] if dims else 0
            table[key] = {"k": "arr", "of": elem, "n": n, "size": types.size(off)}
        elif tag in ("DW_TAG_structure_type", "DW_TAG_union_type", "DW_TAG_class_type"):
            table[key] = {"k": "union" if tag == "DW_TAG_union_type" else "struct", "size": a.get("DW_AT_byte_size", 0),
                          "name": shown, "owner": owner_of(off), "fields": []}
            fields = []
            for c in d["children"]:
                m = dies[c]
                if m["tag"] != "DW_TAG_member":
                    continue
                ma = m["attrs"]
                fname = ma.get("DW_AT_name", "")
                tag_m = FIELD_TAG.match(fname)
                f = {"name": fname, "off": ma.get("DW_AT_data_member_location", 0), "type": tid(ma.get("DW_AT_type")),
                     "retail": int(tag_m.group(1), 16) if tag_m else None}
                if "DW_AT_bit_size" in ma:
                    f["bits"] = ma["DW_AT_bit_size"]
                    f["bit"] = types.bit_offset(ma)
                    # A legacy location names the storage unit, which may start before the field's byte.
                    if "DW_AT_data_bit_offset" not in ma or "DW_AT_data_member_location" not in ma:
                        f["off"] = f["bit"] // 8
                fields.append(f)
            table[key]["fields"] = fields
        else:  # a function type reached by value, void, or something the encoder copies as bytes
            table[key] = {"k": "bytes", "size": types.size(off)}
        return key

    # Every named struct and union of this repository's files, reachable from a static or not: the heap's
    # blocks are typed by name (the allocation site's type; P2)
    named_types = {}
    # A private typedef can shadow a game type in another compilation unit. Heap annotations
    # name the type without its file, so a different size must never win by link order.
    named_sizes = defaultdict(set)
    for off, d in dies.items():
        if d["tag"] in ("DW_TAG_structure_type", "DW_TAG_union_type") and d["children"] and \
                "DW_AT_declaration" not in d["attrs"]:
            n = d["attrs"].get("DW_AT_name")
            if n:
                named_types.setdefault(n, off)
                named_sizes[n].add(types.size(off))
        elif d["tag"] == "DW_TAG_typedef":
            n = d["attrs"].get("DW_AT_name"); t = types.strip(d["attrs"].get("DW_AT_type"))
            if n and t in dies and dies[t]["tag"] in ("DW_TAG_structure_type", "DW_TAG_union_type") and dies[t]["children"]:
                named_types.setdefault(n, d["attrs"]["DW_AT_type"])
                named_sizes[n].add(types.size(t))
    type_names = {n: tid(off) for n, off in named_types.items()}

    # ---- what the heap's blocks hold (include/pc_state.h), from the source this build compiles ---------
    engine = (re.search(r"^XG_ENGINE:\w+=(\w+)", cache, re.M) or [None, "original"])[1]
    game_root = ROOT / "engine" if engine == "enhanced" else ROOT
    heap_names, counted_src, unions_src, rules_src, revisions, unknown_macros = state_annotations(
        [r.resolve() for r in args.source] if args.source else
        [game_root / "src", game_root / "include", ROOT / "port" / "src"])
    any_named = dict(named_types)  # typedefs and base types too (u8, OTag, uptr)
    for off, d in dies.items():
        if d["tag"] in ("DW_TAG_typedef", "DW_TAG_base_type"):
            n = d["attrs"].get("DW_AT_name")
            if n and n not in any_named:
                any_named[n] = off
    heap_types = {}; heap_problems = []
    for name, wheres in sorted(heap_names.items()):
        bare = re.sub(r"\s+", "", name)
        one = bare.endswith("[1]")
        if one:
            bare = bare[:-3]
        if bare == "PC_PRIMS":
            spec = "prims"
        elif bare.endswith("*"):
            spec = "ptrs"
        elif bare in HEAP_ALIAS_SPECS:
            # MinGW may emit a declaration of the alias as a base integer type.
            # The explicit heap annotation still tells us what the words hold.
            spec = HEAP_ALIAS_SPECS[bare]
            if spec == "otags":
                table.setdefault("OTag", {"k": "otag", "size": 8, "name": "OTag"})
        elif bare.removeprefix("struct").removeprefix("union") in any_named:
            key = bare.removeprefix("struct").removeprefix("union")
            if len(named_sizes[key]) > 1:
                heap_problems.append(f"{name} ({wheres[0]}): conflicting sizes for {key}: {sorted(named_sizes[key])}")
            t = tid(any_named[key])
            k = table.get(t, {}).get("k")
            spec = {"tid": t} if k in ("struct", "union") else "otags" if k == "otag" else \
                "ptrs" if k in ("addr", "ptr") else None  # scalars: bytes, the same in every build
            if one and isinstance(spec, dict):
                spec["one"] = True
        else:
            heap_problems.append(f"{name} ({wheres[0]}): no such type in this build")
            continue
        h = f"{type_id(name):08x}"
        bare = bare + "[1]" if one else bare
        if h in heap_types and heap_types[h]["name"] != bare:
            heap_problems.append(f"{name} and {heap_types[h]['name']}: one hash ({h})")
        heap_types[h] = {"name": bare, "spec": spec}
    counted = {}
    for r in counted_src:
        t = tid(any_named[r["type"]]) if r["type"] in any_named else None
        fields = {f["name"]: f for f in table.get(t, {}).get("fields", [])} if t else {}
        if r["array"] not in fields or (r["count"] is not None and r["count"] not in fields):
            heap_problems.append(f"PC_STATE_COUNTED({r['type']}, {r['array']}, {r['count']}) ({r['at']}): no such fields")
            continue
        counted[t] = {"name": r["type"], "array": r["array"], "count": r["count"], "extra": r["extra"]}
    union_rules = {}
    for r in unions_src:
        t = tid(any_named[r["type"]]) if r["type"] in any_named else None
        fields = {f["name"]: f for f in table.get(t, {}).get("fields", [])} if t else {}
        m = fields.get(r["member"])
        views = {f["name"] for f in table.get(m["type"], {}).get("fields", [])} if m else set()
        if m is None or r["selector"] not in fields or not set(r["views"]) <= views:
            heap_problems.append(f"PC_STATE_UNION({r['type']}, {r['member']}, {r['selector']}) ({r['at']}): no such fields")
            continue
        union_rules[t] = {"name": r["type"], "member": r["member"], "selector": r["selector"], "views": r["views"]}

    for v in variables:
        if v.get("elem") is not None:
            e = tid(v["elem"])
            key = f"{e}[{v['count']}]"
            table.setdefault(key, {"k": "arr", "of": e, "n": v["count"], "size": v["size"]})
            v["tid"] = key
        else:
            v["tid"] = tid(v["type"]) if v["type"] is not None else None

    # The saved parts' files (savestate.c parts[]: {"gpu", gpuStateIo}): a part's tags (XG_STATE_VAR's
    # expressions) name variables of that file.
    part_files = {}
    parts_src = (ROOT / "port/src/system/savestate.c").read_text()
    io_files = {f["name"]: f for f in funcs}
    io_decl = {}
    for off, d in dies.items():
        if d["tag"] == "DW_TAG_subprogram" and "DW_AT_low_pc" in d["attrs"]:
            a = resolved(d)
            name = str(a.get("DW_AT_name", ""))
            f = str(d["attrs"].get("DW_AT_decl_file", "") or a.get("DW_AT_decl_file", ""))
            if name.endswith("StateIo") and "/port/src/" in f and f.endswith((".c", ".cpp")):
                io_decl[name] = f.split("/port/src/", 1)[1]
    for pname, fn in re.findall(r'\{"(\w+)",\s*(\w+StateIo)\}', parts_src):
        if fn in io_decl:
            part_files[pname] = io_decl[fn]
    # A part's StateIo may call another file's (battleSpeedStateIo: fieldSpeedStateIo), whose variables are saved
    # under the part's tags ("battlespeed.fieldMovie"): the files a part's tags also name variables of, in the
    # order they are reached. No other file's: a tag naming none of theirs (a local copy saved, quit_at.c's at) is
    # no variable of the schema's (statecanon.py part_target), not one of that name elsewhere (xg-89ft.89).
    part_more = {}
    for pname, file in part_files.items():
        seen, todo = [file], [file]
        while todo:
            path = ROOT / "port/src" / todo.pop(0)
            text = path.read_text(errors="replace") if path.is_file() else ""
            for fn in re.findall(r"\b(\w+StateIo)\s*\(\s*\w+\s*\)\s*;", text):
                f2 = io_decl.get(fn)
                if f2 is not None and f2 not in seen:
                    seen.append(f2)
                    todo.append(f2)
        if len(seen) > 1:
            part_more[pname] = seen[1:]

    if ranges is not None:  # one engine's of an image with both: the names its part of the image defines
        starts = [lo for lo, _ in ranges]

        def in_part(addr):
            i = bisect.bisect_right(starts, addr) - 1
            return i >= 0 and addr < ranges[i][1]

        syms = [row for row in syms if in_part(row[1])]
    if is_pe(exe):  # COFF symbols have no sizes: a variable's from DWARF, where name and address agree
        sized = {}
        for v in variables:
            sized.setdefault((v["name"], v["addr"]), v["size"])
        for row in syms:
            if not row[2]:
                row[2] = sized.get((re.sub(r"\.lto_priv\.\d+$", "", row[0]), row[1]), 0)
    # a compiler's copy of a function (CLONE_NAME: every name at its address one) has parameters of its own
    text_names = defaultdict(list)
    for row in syms:
        if row[3] in "tTwW":
            text_names[row[1]].append(row[0])
    clones = 0
    for f in funcs:
        names = text_names.get(f["addr"])
        if names and all(CLONE_NAME.search(n) for n in names):
            clones += f.pop("sig", None) is not None
    # A function LTO left without an entry of its own (no DW_AT_low_pc: its code under its symbol, its prototype in
    # its unit's abstract entry): its signature by its symbol's name, where every abstract entry of that name (no
    # address, not a declaration) has one signature. A compiler's copy has none.
    abstract = defaultdict(set)
    for off, d in dies.items():
        a = d["attrs"]
        if d["tag"] == "DW_TAG_subprogram" and "DW_AT_low_pc" not in a and not a.get("DW_AT_declaration") and \
                isinstance(a.get("DW_AT_name"), str):
            abstract[a["DW_AT_name"]].add(fn_sig(dies, off))
    in_funcs = {f["addr"] for f in funcs}
    symbol_sigs = {}
    for addr, names in text_names.items():
        if addr in in_funcs:
            continue
        for n in names:
            sigs = abstract.get(re.sub(r"\.lto_priv\.\d+$", "", n), set())
            if not CLONE_NAME.search(n) and len(sigs) == 1 and None not in sigs:
                symbol_sigs[n] = next(iter(sigs))
    extra_roots = tuple(r.resolve() for r in args.source) if args.source else ()
    pointable = state_functions(dies, resolved, text_names, state_handlers(extra_roots), extra_roots)
    # ---- the state rules (include/pc_state.h; docs/CANONICAL_STATES.md 17.2) ---------------------------------
    # each struct's schema entries by its names (its own, its typedefs'), one entry per compile unit
    struct_keys = defaultdict(set)
    for key, t in table.items():
        if t.get("k") in ("struct", "union"):
            if t.get("name") and "<anon>" not in t["name"]:
                struct_keys[t["name"]].add(key)
            if re.fullmatch(r"[0-9a-f]+", key) and dies.get(int(key, 16), {}).get("attrs", {}).get("DW_AT_name"):
                struct_keys[dies[int(key, 16)]["attrs"]["DW_AT_name"]].add(key)
    for off, d in dies.items():
        if d["tag"] == "DW_TAG_typedef" and d["attrs"].get("DW_AT_name"):
            t = types.strip(d["attrs"].get("DW_AT_type"))
            td = dies.get(t)
            if td is None or td["tag"] not in ("DW_TAG_structure_type", "DW_TAG_union_type"):
                continue
            if "DW_AT_declaration" in td["attrs"] or not td["children"]:
                t = complete.get((td["tag"], td["attrs"].get("DW_AT_name")), t)
            if f"{t:x}" in table:
                struct_keys[d["attrs"]["DW_AT_name"]].add(f"{t:x}")
    fn_names = {f["name"] for f in funcs} | {r[0] for r in syms if r[3] in "tTwW"}
    rules, rule_problems = state_rules(rules_src, revisions, table,
                                       [v for v in variables if (v["module"] or v["platform"]) and v.get("tid")],
                                       part_files, type_names, struct_keys, fn_names)
    heap_problems += unknown_macros + rule_problems

    schema = {"version": version, "exe": str(exe), "image": image_identity(exe), "variables": [
        # "const": the build's own constant (no state carries it: a reader keeps its own bytes)
        {**{k: v.get(k) for k in ("name", "addr", "size", "module", "section", "retail", "platform", "tid")},
         **({"const": True} if v["const"] else {})}
        for v in variables if v["module"] or v["platform"]],
        "types": table, "type_names": type_names, "parts": part_files, "retyped": retyped,
        # the other files whose variables a part's tags name, by part (a part absent, or a schema without it: none)
        "part_more": part_more,
        # where a raw state's memory chunks sit in this build (statecanon.py reads them by these)
        "sections": {f"{mod}.{kind}": [lo, hi] for lo, hi, mod, kind in modsec},
        "regions": {v["name"]: [v["addr"], v["addr"] + v["size"]] for v in variables
                    if v["name"] in ("heapArena", "gameStack", "pcScratchpad")},
        "functions": funcs, "allocation_sites": site_list,
        # the format of the signatures function pointer types and functions carry ("sig": fn_sig): a function
        # pointer converts onto a function of its signature only (statecanon.py sig_fits); absent before them
        "signatures": SIG_FORMAT,
        # the signatures of functions known by their symbols alone (LTO left them no entry of their own), by name
        "symbol_sigs": symbol_sigs,
        # the functions a state's pointers may name (state_functions): a conversion carries no other
        "state_functions": pointable,
        # the constant data they may name (state_constants), beside the variables and the blocks
        "constants": state_constants(exe, modsec),
        # PC_HEAP_OF and PC_STATE_AT's types by the hash a block's header (HeapBlock mC_pcType) or a range keeps
        "heap_types": heap_types, "counted": counted,
        # a union member's live view by another member's value (PC_STATE_UNION): struct tid -> rule
        "unions": union_rules,
        # how states convert across changes of saved data (include/pc_state.h's rules): the language, this source's
        # state revision, the rules (docs/CANONICAL_STATES.md 17.2)
        "rules": rules,
        # whether another build may convert this one's states (False: clang without GCC's declarations: portable_why)
        "portable": portable_why is None, **({"portable_why": portable_why} if portable_why else {}),
        # what statecanon.py once read from the executable: symbol names and addresses, constant data's ranges
        "symbols": syms, "ro": read_only(exe)}
    fn_types = [t_ for t_ in table.values() if t_.get("k") == "ptr" and t_.get("fn")]
    print(f"  signatures (format {SIG_FORMAT}): {sum('sig' in t_ for t_ in fn_types)} of {len(fn_types)} function "
          f"pointer types, {sum('sig' in f for f in funcs)} of {len(funcs)} functions ({clones} compiler's copies of "
          f"a function without; unprototyped: {sum(t_.get('sig', '').endswith('(?)') for t_ in fn_types)} types, "
          f"{sum(f.get('sig', '').endswith('(?)') for f in funcs)} functions); {len(symbol_sigs)} of the "
          f"{sum(len(v) for k, v in text_names.items() if k not in in_funcs)} names of code without an entry of its "
          "own, by their abstract entries")
    print(f"  functions a state's pointers may name: {len(pointable)}")
    report.close()
    if args.ship and re.search(r"^XG_DIST:BOOL=ON$", cache, re.M):
        errors = converter_names(schema)
        for error in errors:
            print(f"state_schema: {args.ship}: {error}", file=sys.stderr)
        if errors:
            return 1
    text = json.dumps(schema).encode()  # (json.dumps: the C encoder; the same bytes as json.dump)
    write_new(out, gzip.compress(text, mtime=0))
    # the same, plain, for the game's own reader (port/src/system/stateschema.c: the port has no inflate)
    plain = out.with_name(out.name.removesuffix(".gz")) if out.name.endswith(".gz") else out.with_name(out.name + ".plain")
    write_new(plain, text)
    shipped = ""
    if args.ship:
        # to hand out: the image named by its file only, and as stripped, where the read-only ranges' bytes are then
        # (statecanon.py reads strings from "exe"; the game never)
        ship = {**schema, "exe": exe.name, "ro": stripped_read_only(exe)}
        write_new(args.ship, sc.schema_file(json.dumps(ship).encode()))
        shipped = f", {args.ship.name} ({args.ship.stat().st_size} bytes)"
    print(f"  schema: {out} ({out.stat().st_size} bytes), {plain.name} ({plain.stat().st_size} bytes){shipped}; "
          f"image {schema['image']['format']} {schema['image']['id']}")
    print(f"  heap types named in the source (include/pc_state.h): {len(heap_types)}; counted arrays: {len(counted)}; "
          f"unions with a selector: {len(union_rules)}; state rules: {len(rules['list'])} (revision {rules['revision']})")
    for p_ in heap_problems:
        print(f"    PROBLEM {p_}")
    game_untagged = sum(len(set(v)) for (o, _), v in untagged.items() if o == "game")
    print(f"state-schema: {len(gj)} of {len(game)} game variables with a retail address, {game_untagged} game "
          f"fields untagged, {len(unions)} unions, {sites - annotated} of {sites} heap allocation calls unsized, "
          f"{len(heap_types)} heap types named" + (f", {len(heap_problems)} PROBLEMS" if heap_problems else ""))
    return 1 if heap_problems else 0


if __name__ == "__main__":
    gc.disable()  # (millions of entries that stay, and no cycles among them: looking for some took a third of the time)
    sys.exit(main())
