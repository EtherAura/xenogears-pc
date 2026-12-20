#!/usr/bin/env python3
"""The XG_* environment switches against their registry, port/src/system/env_switches.txt.

    python tools/envcheck.py              # the gate: exit 1 with each problem listed
    python tools/envcheck.py --doc OUT    # also write the registry's listing (Markdown) to OUT
    python tools/envcheck.py --where NAME # where a name is used, and how

The registry has a line per switch: its name, class, type and what it does (its header says
what each means). The program reads its switches through port/src/system/env.h, one accessor
per type, so two readers of a name never disagree.

Where a name counts as used:
  C, C++ and Java (port/src, port/android, engine/, src/, include/; C in tools/ too): in a
      string literal. Comments are not read.
  Python (tools/): in a string, or a keyword argument (env=dict(os.environ, XG_CLOCK="step")).
  Shell, Lua and PowerShell (tools/): anywhere but a comment.
Never a name inside a longer word (FAKE_XG_STATE), nor a build's: after -D, set(, #define,
#ifdef or defined(. In tools/ a name the build has is left out wherever it is: CMake's (port/'s
CMake code), the C code's (a macro or enum, outside its strings) and the compiler definitions
the tools pass; and IGNORE's.

A name is registered when the registry lists it, or a family line covers it: XG_ANDROID_NAME_<fd>
covers XG_ANDROID_NAME_3 and "XG_ANDROID_NAME_%d", XG_<key> the override of every settings key
(port/src/system/settings.h: XG_ASPECT=16:9 for aspect). A settings key is a key-shaped literal,
or a printf template of one ("text_image%d"), in a program file that calls settingsGet or its
kind. A family's fixed part alone ("XG_ANDROID_*") is registered when a line starts with it.

It fails on:
  - a registry line that does not parse (class and type known, names sorted and unique)
  - a name used that is not registered
  - a registered switch of the program (any class but tool) that no program source names; a
    tool's that nothing in tools/ names (only where tools/publish/ is, the development
    repository: the public trees leave private tools out)
  - a switch that is also a settings key's override (one name, two readers)
  - a read through an accessor not of its type (envFlag on an int), a test hook read without
    envTest..., envTest... on anything else, and a settings key's override read as a switch
  - a direct read (getenv, SDL_getenv or portOption of the name; an accessor's name in a file
    without env.h is a function of its own) outside the tests, tools/ and the files in RAW, and
    a file in RAW that reads none any more
"""

from __future__ import annotations

import argparse
import io
import re
import sys
import tokenize
from collections import defaultdict
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REGISTRY = "port/src/system/env_switches.txt"
PROGRAM_DIRS = ["port/src", "port/android", "engine", "src", "include"]
TOOL_DIRS = ["tools"]
C_SUFFIXES = {".c", ".h", ".cpp", ".hpp", ".cc", ".m", ".mm", ".inc", ".java"}
TOOL_SUFFIXES = {".py", ".sh", ".lua", ".ps1"} | C_SUFFIXES
CLASSES = ("player", "developer", "test", "handoff", "tool")
TYPES = ("flag", "level", "int", "number", "text", "path")

# The accessors of port/src/system/env.h by the types they read (each also as ...Of(value)).
ACCESSORS = {
    "envText": ("text", "path"), "envFlag": ("flag",), "envFlagOr": ("flag",), "envLevel": ("level",),
    "envInt": ("int",), "envNumber": ("number",),
}
TEST_ACCESSORS = {"envTestText": ("text", "path"), "envTestFlag": ("flag",), "envTestInt": ("int", "level")}
GETTERS = {"getenv", "SDL_getenv", "secure_getenv", "SDL_getenv_unsafe", "portOption"}

# Files (or folders, ending in /) that may still read a switch directly, getenv("XG_..."), each
# with why. The tests read theirs as they like. A file that no longer reads one directly must
# leave this list: the gate says so.
RAW = {
    "port/android/": "the Android loader and app: their own processes, before the game (no env.h)",
    "port/src/game/": "game-side port C: portOption (built without the C library's headers)",
    "port/src/system/libetc.c": "built with the PsyQ headers: portOption",
    "port/src/system/release.c": "not on env.h yet",
    "port/src/ui/menu.cpp": "not on env.h yet",
}

# This gate and its test: their names are examples and fixtures, not reads.
SELF = {"tools/envcheck.py", "tools/test_envcheck.py"}

# Names in tools/ that are no switch: text that only looks like one.
IGNORE = {
    "XG_OPTION": "a placeholder in usage text (--start XG_OPTION=VALUE)",
    "XG_FLOW_RETURNED": "test_android_alignment_flow.py: its fixture script's output marker",
    "XG_FIXTURE_INHERITED": "test_arch_package.py: the start of its fixture's compiler flag markers",
    "XG_KEYWORDS": "test_gentoo_package.py: unrelated assignment in an ebuild fixture",
    "XG_TEST_LOCK_SENTINEL": "test_tool_tests.py: marker for environment inheritance in a fixture subprocess",
    "XG_WINE_READY": "state_runtime.py: output marker echoed by the Wine session helper",
}

NAME = re.compile(r"(?<![A-Za-z0-9_])XG_[A-Z0-9_]*")
BUILD_NAME = re.compile(r"(?:-D|\bset\(|#\s*define\s+|#\s*ifn?def\s+|#\s*if\s+|defined\()(XG_[A-Z0-9_]+)")
KEY = re.compile(r"[a-z][a-z0-9_]*")
KEY_TEMPLATE = re.compile(r"[a-z][a-z0-9_]*(?:%[sdui][a-z0-9_]*)+")
SETTINGS_FUNCTIONS = r"\bsettings(?:Get|Int|Bool|Set|SetInt|Unset|Describe|Override|Pin|Pinned)\s*\("
SETTINGS_CALL = re.compile(SETTINGS_FUNCTIONS)
SETTINGS_KEY_ARG = re.compile(SETTINGS_FUNCTIONS + r'\s*"([^"]+)"')
CALL_BEFORE = re.compile(r"([A-Za-z_]\w*)\s*\(\s*$")
# A compiler's message (#error "XG_CD_FIXTURES: ..."): its names are the build's, never a read.
DIRECTIVE_MESSAGE = re.compile(r"^[ \t]*#[ \t]*(?:error|warning|pragma[ \t]+message)\b[^\n]*$", re.M)
INCLUDES_ENV = re.compile(r'^\s*(?P<hash>#)\s*include\s*"(?:\.\./)*(?:system/)?env\.h"', re.M)


@dataclass
class Row:
    name: str
    cls: str
    type: str
    doc: str
    line: int

    @property
    def prefix(self) -> str | None:
        """A family's fixed part (XG_ANDROID_NAME_ of XG_ANDROID_NAME_<fd>), else None."""
        return self.name[:self.name.index("<")] if "<" in self.name else None

    @property
    def settings(self) -> bool:
        return self.name == "XG_<key>"


@dataclass
class Use:
    name: str          # the name, or a family's fixed part when prefix
    prefix: bool       # "XG_ANDROID_NAME_%d", f"XG_TEXT_IMAGE{disc}", "XG_<KEY>": a family's
    path: str
    line: int
    accessor: str = ""  # an env.h accessor or a getter (a direct read); "" when only named
    program: bool = False


@dataclass
class Scan:
    uses: list[Use] = field(default_factory=list)
    build_names: set[str] = field(default_factory=set)  # CMake's, the C code's, the tools' -D...
    keys: set[str] = field(default_factory=set)
    key_patterns: list[re.Pattern] = field(default_factory=list)
    key_prefixes: set[str] = field(default_factory=set)
    called_keys: set[str] = field(default_factory=set)  # keys the program passes settings*() by name


def parse_registry(text: str) -> tuple[list[Row], list[str]]:
    rows, errors = [], []
    for n, line in enumerate(text.splitlines(), 1):
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        parts = line.split(None, 3)
        if len(parts) < 4:
            errors.append(f"{REGISTRY}:{n}: expected NAME CLASS TYPE DOC: {line.strip()}")
            continue
        name, cls, typ, doc = parts
        if not re.fullmatch(r"XG_[A-Z0-9_]*(<[a-z]+>)?", name) or name == "XG_":
            errors.append(f"{REGISTRY}:{n}: {name}: not an XG_ name (a family's ends in <what>)")
        if cls not in CLASSES:
            errors.append(f"{REGISTRY}:{n}: {name}: class {cls} is none of {', '.join(CLASSES)}")
        if typ not in TYPES:
            errors.append(f"{REGISTRY}:{n}: {name}: type {typ} is none of {', '.join(TYPES)}")
        rows.append(Row(name, cls, typ, doc.strip(), n))
    names = [r.name for r in rows]
    for a, b in zip(names, names[1:]):
        if a >= b:
            errors.append(f"{REGISTRY}: {b} {'is listed twice' if a == b else f'is out of order (after {a})'}")
    return rows, errors


def c_tokens(text: str, *, keep_literals: bool = False) -> tuple[str, list[tuple[int, str]]]:
    """Return code with comments blanked and a list of (offset, string literal).

    Blank literals in the code too unless the caller needs their quoted text.
    """
    code = list(text)
    literals = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            j = n if j < 0 else j + 2
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c and text[j] != "\n":
                j += 2 if text[j] == "\\" else 1
            if c == '"':
                literals.append((i, text[i + 1:j]))
            j += 1
            if keep_literals:
                i = j
                continue
        else:
            i += 1
            continue
        for k in range(i, min(j, n)):
            if code[k] != "\n":
                code[k] = " "
        i = j
    return "".join(code), literals


def names_in(s: str):
    """(offset, name, prefix) for each XG_ name in s but a build's. prefix: a family's fixed part,
    followed by a placeholder (%d, <KEY>, {disc}, *) or ending in _."""
    build = {m.start(1) for m in BUILD_NAME.finditer(s)}
    for m in NAME.finditer(s):
        name, after = m.group(0), s[m.end():m.end() + 2]
        if m.start() in build or (after[:1] and (after[0].islower() or after[0].isdigit())):
            continue
        placeholder = (after[:1] in ("<", "{", "*") or
                       (after[:1] == "%" and len(after) > 1 and after[1] in "sdiuxXl0123456789-"))
        prefix = placeholder or name.endswith("_")  # no switch's name ends in _
        yield m.start(), name, prefix


def line_of(text: str, offset: int) -> int:
    return text.count("\n", 0, offset) + 1


def scan_c(path: str, text: str, scan: Scan, program: bool) -> None:
    code, literals = c_tokens(text)
    scan.build_names.update(m.group(0) for m in NAME.finditer(code) if m.group(0) != "XG_")
    # An accessor's name in a file without env.h is a function of the file's own.
    # Match the quoted header in the source, then check that the directive's # survived tokenizing.
    own = not any(code[m.start("hash")] == "#" for m in INCLUDES_ENV.finditer(text))
    messages = [m.span() for m in DIRECTIVE_MESSAGE.finditer(text)]
    for start, lit in literals:
        if any(a <= start < b for a, b in messages):
            scan.build_names.update(name for _, name, _ in names_in(lit))
            continue
        found = list(names_in(lit))
        if not found:
            continue
        accessor = ""
        m = CALL_BEFORE.search(code[max(0, start - 200):start])
        if m:
            accessor = m.group(1)
            if accessor in GETTERS:
                outer = CALL_BEFORE.search(code[max(0, start - 300):start - len(m.group(0))])
                if outer and outer.group(1).endswith("Of") and outer.group(1)[:-2] in {**ACCESSORS, **TEST_ACCESSORS}:
                    accessor = outer.group(1)[:-2]
            elif accessor not in ACCESSORS and accessor not in TEST_ACCESSORS:
                accessor = ""
            elif own:
                accessor = "getenv"
        for _, name, prefix in found:
            # A read is the call's whole argument; a name inside other text is only named.
            how = accessor if lit.strip() == name else ""
            scan.uses.append(Use(name, prefix, path, line_of(text, start), how, program))


def scan_python(path: str, text: str, scan: Scan) -> None:
    try:
        tokens = list(tokenize.generate_tokens(io.StringIO(text).readline))
    except (tokenize.TokenError, SyntaxError, IndentationError) as e:
        print(f"{path}: not read as Python ({e})", file=sys.stderr)
        return
    depth = 0
    middle = getattr(tokenize, "FSTRING_MIDDLE", None)
    for i, tok in enumerate(tokens):
        if tok.type == tokenize.OP:
            depth += tok.string in "([{"
            depth -= tok.string in ")]}"
        if tok.type == tokenize.STRING or (middle is not None and tok.type == middle):
            s = tok.string
            scan.build_names.update(BUILD_NAME.findall(s))
            if tok.type == middle:
                # A { in literal text is escaped ({{). Only a separate { token starts a field.
                s = s.replace("{", " ")
                if tokens[i + 1].exact_type == tokenize.LBRACE:
                    s += "{"  # Let names_in see the placeholder in f"XG_TEXT_IMAGE{disc}".
            for offset, name, prefix in names_in(s):
                scan.uses.append(Use(name, prefix, path, tok.start[0] + s.count("\n", 0, offset)))
        elif tok.type == tokenize.NAME and tok.string.startswith("XG_") and depth > 0:
            nxt = tokens[i + 1] if i + 1 < len(tokens) else None
            if nxt is not None and nxt.type == tokenize.OP and nxt.string == "=":
                scan.uses.append(Use(tok.string, False, path, tok.start[0]))


def strip_comments(text: str, marker: str, *, requires_space: bool = True) -> str:
    """Cut each line at a marker outside quotes, optionally requiring line start or whitespace."""
    out = []
    for line in text.splitlines():
        quote, cut = "", len(line)
        for i, c in enumerate(line):
            if quote:
                if c == quote:
                    quote = ""
            elif c in "\"'":
                quote = c
            elif line.startswith(marker, i) and (not requires_space or i == 0 or line[i - 1].isspace()):
                cut = i
                break
        out.append(line[:cut])
    return "\n".join(out)


def scan_text(path: str, text: str, scan: Scan) -> None:
    scan.build_names.update(BUILD_NAME.findall(text))
    for n, line in enumerate(text.splitlines(), 1):
        for _, name, prefix in names_in(line):
            scan.uses.append(Use(name, prefix, path, n))


def files_under(dirs, suffixes):
    for d in dirs:
        base = ROOT / d
        if base.is_dir():
            for p in sorted(base.rglob("*")):
                if p.is_file() and p.suffix in suffixes and "__pycache__" not in p.parts:
                    yield p


def scan_tree() -> Scan:
    scan = Scan()
    for p in files_under(PROGRAM_DIRS, C_SUFFIXES):
        rel = p.relative_to(ROOT).as_posix()
        text = p.read_text(errors="replace")
        scan_c(rel, text, scan, program=True)
        if not rel.startswith(("port/src/", "engine/")) or "settings" not in text:
            continue
        code, literals = c_tokens(text, keep_literals=True)
        if not SETTINGS_CALL.search(code):
            continue
        if "/test/" not in rel:
            scan.called_keys.update(SETTINGS_KEY_ARG.findall(code))
        for _, lit in literals:
            if KEY.fullmatch(lit):
                scan.keys.add(lit)
            elif KEY_TEMPLATE.fullmatch(lit):
                scan.key_patterns.append(re.compile(re.sub(r"%[sdui]", "[a-z0-9_]+", lit)))
                scan.key_prefixes.add(lit[:lit.index("%")])
    for p in files_under(["port"], {".txt", ".cmake"}):
        if p.name == "CMakeLists.txt" or p.suffix == ".cmake":
            code = strip_comments(p.read_text(errors="replace"), "#")
            scan.build_names.update(m.group(0) for m in NAME.finditer(code))
    for p in files_under(TOOL_DIRS, TOOL_SUFFIXES):
        rel = p.relative_to(ROOT).as_posix()
        if rel in SELF:
            continue
        text = p.read_text(errors="replace")
        if p.suffix in C_SUFFIXES:
            scan_c(rel, text, scan, program=False)
        elif p.suffix == ".py":
            scan_python(rel, text, scan)
        elif p.suffix == ".lua":
            scan_text(rel, strip_comments(text, "--", requires_space=False), scan)
        else:
            scan_text(rel, strip_comments(text, "#"), scan)
    return scan


def is_setting(name: str, scan: Scan) -> bool:
    """XG_<KEY>: a settings key's override (settings.c override())."""
    key = name[3:].lower()
    return bool(key) and (key in scan.keys or any(p.fullmatch(key) for p in scan.key_patterns))


def resolve(use: Use, rows: dict[str, Row], families: list[Row], scan: Scan) -> Row | str | None:
    """The row registering a use; "named" for a family's part that only names registered lines."""
    if not use.prefix:
        if use.name in rows:
            return rows[use.name]
        for row in families:
            if row.settings and is_setting(use.name, scan):
                return row
            if not row.settings and use.name.startswith(row.prefix) and len(use.name) > len(row.prefix):
                return row
        return None
    for row in families:
        if not row.settings and use.name == row.prefix:
            return row
    key = use.name[3:].lower()
    settings = next((r for r in families if r.settings), None)
    if settings is not None and (use.name == "XG_" or key in scan.key_prefixes
                                 or any(k.startswith(key) for k in scan.keys)):
        return settings
    if (any(name.startswith(use.name) for name in rows)
            or any(not row.settings and row.prefix.startswith(use.name) for row in families)):
        return "named"
    return None


def counted(use: Use, scan: Scan) -> bool:
    """A use the gate holds to the registry: in tools/, not a build's name nor IGNORE's."""
    if use.path.startswith("tools/") and not use.program:
        return use.name not in scan.build_names and use.name not in IGNORE
    return True


def check(rows: list[Row], scan: Scan, full: bool, raw_allowed: dict[str, str] = RAW) -> list[str]:
    errors = []
    by_name = {r.name: r for r in rows if r.prefix is None}
    families = [r for r in rows if r.prefix is not None]
    used: dict[str, list[Use]] = defaultdict(list)
    raw_files: set[str] = set()
    for use in scan.uses:
        if not counted(use, scan):
            continue
        row = resolve(use, by_name, families, scan)
        where = f"{use.path}:{use.line}"
        if row is None:
            errors.append(f"{where}: {use.name}{'...' if use.prefix else ''} is not in {REGISTRY}")
            continue
        if isinstance(row, str):
            continue
        used[row.name].append(use)
        if not use.accessor:
            continue
        if use.accessor in GETTERS:
            raw = [f for f in raw_allowed
                   if (use.path.startswith(f) if f.endswith("/") else use.path == f)]
            raw_files.update(raw)
            if not raw and "/test/" not in use.path and use.program:
                errors.append(f"{where}: {use.name} read with {use.accessor}: read it through env.h's "
                              f"accessor for a {row.type}{' (a test hook: envTest...)' if row.cls == 'test' else ''}")
            continue
        if row.settings:
            errors.append(f"{where}: {use.name} is setting {use.name[3:].lower()}'s override: read the "
                          "setting (settingsGet or its kind), not the environment")
            continue
        test = use.accessor in TEST_ACCESSORS
        types = (TEST_ACCESSORS if test else ACCESSORS)[use.accessor]
        if row.type not in types:
            errors.append(f"{where}: {use.name} is a {row.type}: {use.accessor} reads a {'/'.join(types)}")
        if test != (row.cls == "test"):
            errors.append(f"{where}: {use.name} is class {row.cls}: " +
                          ("a test hook is read with envTest..." if row.cls == "test" else
                           f"{use.accessor} is for test hooks only"))
    for f in sorted(set(raw_allowed) - raw_files):
        errors.append(f"tools/envcheck.py RAW: {f} reads no switch directly any more: take it off the list")
    for r in rows:
        if r.prefix is not None:
            continue
        if r.name[3:].lower() in scan.called_keys:
            errors.append(f"{REGISTRY}:{r.line}: {r.name} is also setting {r.name[3:].lower()}'s "
                          "override: one name, two readers")
        uses = used.get(r.name, [])
        if r.cls != "tool" and not any(u.program for u in uses):
            errors.append(f"{REGISTRY}:{r.line}: {r.name} ({r.cls}): no program source names it")
        elif r.cls == "tool" and full and not any(u.path.startswith("tools/") for u in uses):
            errors.append(f"{REGISTRY}:{r.line}: {r.name} (tool): nothing in tools/ names it")
    return errors


def listing(rows: list[Row], scan: Scan) -> str:
    by_name = {r.name: r for r in rows if r.prefix is None}
    families = [r for r in rows if r.prefix is not None]
    where: dict[str, set[str]] = defaultdict(set)
    overrides: dict[str, set[str]] = defaultdict(set)
    for use in scan.uses:
        row = resolve(use, by_name, families, scan) if counted(use, scan) else None
        if isinstance(row, Row):
            where[row.name].add(use.path)
            if row.settings and not use.prefix:
                overrides[use.name].add(use.path)

    def files(paths) -> str:
        paths = sorted(paths)
        return ", ".join(f"`{p}`" for p in paths[:4]) + (f" and {len(paths) - 4} more" if len(paths) > 4 else "")

    titles = {
        "player": "Player switches", "developer": "Developer switches",
        "test": "Test hooks (none in a build to hand out: XG_DIST, XG_TEST_HOOKS=OFF)",
        "handoff": "Process hand-offs (set by one process for another)",
        "tool": "Tools' own switches (read by tools/, not by the program)",
    }
    out = ["# XG_* environment switches", "",
           f"Generated by `python tools/envcheck.py --doc` from `{REGISTRY}`, the registry (edit that,",
           "not this). The types' accessors: `port/src/system/env.h`. Local only, never committed.", ""]
    for cls in CLASSES:
        group = [r for r in rows if r.cls == cls]
        out += [f"## {titles[cls]} ({len(group)})", "", "| Switch | Type | What it does | Named in |", "|---|---|---|---|"]
        out += [f"| `{r.name}` | {r.type} | {r.doc.replace('|', '/')} | {files(where.get(r.name, ()))} |" for r in group]
        out.append("")
    out += [f"## Settings overrides the sources name ({len(overrides)})", "",
            "Every settings key `key` is overridden for one run by `XG_<KEY>` (`port/src/system/settings.h`).", "",
            "| Switch | Named in |", "|---|---|"]
    out += [f"| `{name}` | {files(overrides[name])} |" for name in sorted(overrides)]
    return "\n".join(out) + "\n"


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--doc", type=Path, help="write the registry's listing (Markdown) here")
    ap.add_argument("--where", metavar="NAME", help="list where this name is used, and stop")
    a = ap.parse_args()
    rows, errors = parse_registry((ROOT / REGISTRY).read_text())
    scan = scan_tree()
    if a.where:
        for u in scan.uses:
            if u.name == a.where:
                print(f"{u.path}:{u.line}: {u.accessor or 'named'}{' (a family)' if u.prefix else ''}")
        return 0
    errors += check(rows, scan, full=(ROOT / "tools/publish/paths-private.txt").is_file())
    if a.doc:
        a.doc.parent.mkdir(parents=True, exist_ok=True)
        a.doc.write_text(listing(rows, scan))
    for e in errors:
        print(e)
    counts = ", ".join(f"{sum(r.cls == c for r in rows)} {c}" for c in CLASSES)
    print(f"envcheck: {len(rows)} registered ({counts}), {len(scan.uses)} uses; "
          f"{len(errors)} problem{'' if len(errors) == 1 else 's'}")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
