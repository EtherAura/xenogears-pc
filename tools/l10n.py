#!/usr/bin/env python3
"""The interface's languages: the F1 menu's and the extras' text (port/src/ui/l10n.h).

    python tools/l10n.py extract [--out FILE.pot]   # the English strings (msgids) in the sources
    python tools/l10n.py check [PO...]              # validate catalogs (default: port/src/ui/lang/*.po)
    python tools/l10n.py update PO                  # in place: add new msgids (empty), mark gone ones obsolete
    python tools/l10n.py missing PO                 # msgids without a translation, one per line
    python tools/l10n.py chars PO...                # the characters a catalog needs beyond ASCII
    python tools/l10n.py embed OUT.h PO...          # the build: built-in catalogs as C++ data

Catalogs are gettext PO files (UTF-8): msgid is the English text as the
sources have it, msgstr its translation; an empty or fuzzy msgstr, or one
whose printf conversions differ from the msgid's, is not used (the English
shows). The header entry (msgid "") gives "Language: <code>" and
"X-Language-Name: <name in that language>". The port reads the built-in
catalogs (port/src/ui/lang/*.po, embedded) and the player's own
(<save folder>/lang/*.po) at run time and checks the same things then.

Where: every directory under port/src one of whose sources includes ui/l10n.h
(ui/, extras/, gpu/ ...; not the tests' folders), all of its .c, .cpp and .h
files: a status string of port C marked N_() there (gpu/hires.c, the notices
of system/ and update/: gpu.h presentNotice) is found as the menu's own are.
Outside ui/ and extras/ only tr(), l10nText() and N_() count: a function there
named as one of the menu's helpers is something else (netplay.c's status()).

What is extracted: string literals passed to tr() and N_() (l10n.h), and to
the helpers that translate their own text (KEYWORDS: the settings menu's
row(), hint(), textLines(), warning(), checkbox(), beginModal(), a Message's
set(failed, fmt)...). An ImGui id suffix ("##id", "###id") is not part of the
msgid: tr() keeps the source's suffix. Strings with no letter are skipped.
NC_("context", "text") (a word with several senses, l10n.h) is the entry with
msgctxt "context" and msgid "text"; here, as in the port, its key is
"context\x04text".

check reports, per catalog: strings of the sources it has no entry for (new),
entries whose msgid the sources no longer have (stale), translations that are
empty or fuzzy (untranslated), printf conversions that differ, menu strings
that say "above" or "below" about a place (place_word_problems), and characters
the menu's font cannot draw (with --glyphs: every character must be ASCII, in
the dialogue font's table (port/src/ui/japanese_codes.h) or in the pixel
fallback (port/third_party/jukebox-font/glyphs.bin)). Its last line is the
summary ("l10n: ..."); it exits 1 when any catalog has a new, stale or
untranslated string or an error (the gate l10n: tools/gates.sh), else 0.

check also holds each catalog's layout to its committed copy (git show
HEAD:<path>): an entry whose key, msgstr, fuzzy and obsolete marks are the
same in both must keep its place among the other such entries and its
msgctxt/msgid/msgstr lines as they were (wrapping included), so a diff shows
only the entries it changes. New entries may go anywhere (the catalogs keep
no order a tool could follow), removed ones may go, and an edited entry may
be rewrapped; comment lines are not compared. A moved or rewrapped entry is
an error. Without a committed copy (no git history, or a new catalog) the
layout is not compared.

update edits the catalog's text in place, so its result passes that check: an
entry it has no reason to change stays byte for byte (place, wrapping,
comments; its "#:" references too, even when out of date), and with nothing to
change the file is not written. A string with no entry is added, untranslated,
right after the entry of the nearest string before it in the sources' order
(extract's) that is live in the catalog, or after the header when there is
none; new neighbours so stand in the sources' order. An entry whose string is
gone becomes obsolete where it stands ("#~ " before its lines, its "#:" lines
dropped), or is removed when it has no translation; one marked "#. runtime"
(a string the extraction cannot see) is left alone. An obsolete entry whose
string is back becomes live again where it stands, unless the catalog has a
live one for it.

Standard library only (the build runs embed).
"""

from __future__ import annotations

import argparse
import bisect
import re
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LANG_DIR = ROOT / "port/src/ui/lang"
SOURCE_ROOT = "port/src"
SOURCE_PATTERNS = ("*.c", "*.cpp", "*.h")
INCLUDES_L10N = re.compile(rb'^[ \t]*#[ \t]*include[ \t]*"(?:[\w./]*/)?l10n\.h"', re.M)


def source_patterns(root: Path | None = None) -> list[str]:
    """The sources' glob patterns (relative to root): every directory under port/src one of whose own
    .c, .cpp or .h files includes ui/l10n.h, and all of that directory's .c, .cpp and .h files (a file
    there may use the helpers without the include: extras/export_provenance.h). A folder named test
    (unit tests' strings) is left out."""
    root = ROOT if root is None else root
    dirs = set()
    for path in (root / SOURCE_ROOT).rglob("*"):
        rel = path.relative_to(root)
        if path.suffix not in (".c", ".cpp", ".h") or "test" in rel.parts or not path.is_file():
            continue
        if INCLUDES_L10N.search(path.read_bytes()):
            dirs.add(rel.parent.as_posix())
    return [f"{d}/{pat}" for d in sorted(dirs) for pat in SOURCE_PATTERNS]


def source_files(root: Path | None = None) -> list[Path]:
    root = ROOT if root is None else root
    return sorted({p for pat in source_patterns(root) for p in root.glob(pat)})


# The patterns as this tree has them, for scripts that glob the sources themselves.
SOURCES = source_patterns()

# function -> the arguments (from 1) that are translatable text. Methods
# count by name too (Message::set). Every string literal in such an argument
# is extracted (both sides of a ?:), and an argument naming an array of
# strings in the same file (choice(id, names, ...), tr(about[i])) extracts
# that array's strings.
KEYWORDS = {
    "tr": (1,),
    "l10nText": (1,),
    "N_": (1,),
    # port/src/ui (menu.h, sections.cpp): helpers that translate their text
    "hint": (1,),
    "row": (1,),
    "textLines": (1,),
    "warning": (1,),
    "checkbox": (1,),
    "set": (2,),
    "pathText": (2,),
    "folderField": (5,),
    "folderPicker": (5,),
    "pathField": (8,),
    "mouseOption": (2, 4),
    "choice": (2,),
    "listChoice": (2,),
    "headers": (1,),
    # port/src/extras (viewer.h): the shell translates these
    "status": (1,),
    "error": (1,),
    "commandItem": (1,),
    "beginPane": (4,),
    "line": (2,),  # the jukebox's coloured line (jukebox.cpp)
    "flowButton": (1,),  # the sprite viewer's flowing buttons (sprites.cpp)
    "flowCheckbox": (1,),
    "focusButton": (1,),  # the focused view's bar (viewer.h, shell.cpp)
    "focusCheckbox": (1,),
    "focusText": (1,),
    "openPicker": (2,),  # the file picker's title (picker.cpp)
    "layer": (1,),  # the map viewer's layer boxes (maps.cpp)
    "worldLayer": (1,),
}

# Outside the menu's and the extras' folders a function named as one of their
# helpers is something else (system/netplay.c's status() lines for a script):
# there only the marks themselves count.
MARKS = ("tr", "l10nText", "N_")
HELPER_DIRS = ("port/src/ui/", "port/src/extras/")

# `TYPE name = { ... }`: the fields (from 1) that are text (viewer.h's Viewer:
# its name and blurb).
INITIALIZERS = {
    "Viewer": (2, 3),
}

CONTEXT_END = "\x04"  # l10n.h L10N_CONTEXT_END: "context\x04text" is the key of an NC_() string

FORMAT = re.compile(r"%(?:%|[-+#0]*(?:\*|\d+)?(?:\.(?:\*|\d+))?(?:hh|h|ll|l|L|z|j|t)?[diouxXeEfFgGaAcspn])")

# Menu texts (everything l10n extracts outside port/src/extras/) must name other rows or categories
# instead of saying "above" or "below", which breaks when rows move. "above 1x" (any "<N>x" scale)
# is numeric and passes without listing; the few non-place uses in the menu stay in PLACE_WORD_ALLOW.
PLACE_WORD_NUMERIC = re.compile(r"\babove\s+\d+x\b", re.I)
PLACE_WORD = re.compile(r"\b(?:above|below)\b", re.I)
PLACE_WORD_ALLOW = frozenset({
    "Expanded draws more above and below fields, battles and the world map, including menu backdrops. The title zooms to fill.",
    "In fields, battles and on the world map, the scenery gets light from above, shade in corners and under overhangs, and light from bright spots such as lamps and fires. Dialogue, portraits and the HUD are not touched, and the PS1 picture itself is not changed. Off by default.",
    "In rooms, woods and towns, light spills in shafts from windows and openings, and soft sunbeams slant down from above. Out in the open (at sea, in the desert, on the world map) there are none. Dialogue, portraits and the HUD are not touched. Off by default.",
    "Extra brightness for effects. At zero, all content stays at or below paper white.",
    "Xenogears PC port. Copyright (C) 2026 carl. This program is free software under the GNU General Public License, version 3 or any later version, and comes with ABSOLUTELY NO WARRANTY; see the licence below. The licence does not cover Xenogears itself: the game's data comes from your own discs.",
    "The Aveh desert's dunes, below the sandfall and by the skeleton remains.",
    "The underground landing below the lighthouse: a ruined city.",
    "The Thames' card game. Walk to one of your cards: L1 plays it on the left pile, R1 on the right, if it is one above or below the pile's card. On an empty place, either button draws your next card. The first to play every card wins. Select quits.",
})


def place_word_problems(found: dict[str, list[str]]) -> list[tuple[str, str]]:
    """Menu strings (outside port/src/extras/) that say 'above' or 'below' outside numeric
    'above <N>x' scales and PLACE_WORD_ALLOW: [(source file, msgid), ...]."""
    problems: list[tuple[str, str]] = []
    for key, files in found.items():
        menu_files = [f for f in files if not f.startswith("port/src/extras/")]
        if not menu_files:
            continue
        text = key.split(CONTEXT_END, 1)[-1]
        if text in PLACE_WORD_ALLOW:
            continue
        if PLACE_WORD.search(PLACE_WORD_NUMERIC.sub("", text)):
            problems.append((menu_files[0], key))
    return problems


# ---- sources --------------------------------------------------------------------------------

def tokens(text: str):
    """C/C++ tokens: ('id', name), ('str', value), ('p', punct); comments and
    character literals dropped. String values are decoded (C escapes, the
    bytes as UTF-8)."""
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c in " \t\r\n":
            i += 1
        elif text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            i = n if j < 0 else j + 2
        elif c == "#" and (i == 0 or text[i - 1] == "\n" or text[:i].rstrip(" \t").endswith("\n")):
            # a preprocessor line (with its continuations): #include <...> is no string
            j = i
            while True:
                k = text.find("\n", j)
                if k < 0:
                    j = n
                    break
                if text[k - 1] == "\\":
                    j = k + 1
                    continue
                j = k
                break
            line = text[i:j]
            if not re.match(r"#\s*(include|pragma|error|warning)", line):
                yield from tokens(re.sub(r"^#\s*\w+", "", line).replace("\\\n", " "))
            i = j
        elif c == '"' or (c in "uUL8R" and re.match(r'(u8|u|U|L)?R?"', text[i:i + 4])):
            m = re.match(r'(u8|u|U|L)?(R?)"', text[i:])
            raw = m.group(2) == "R"
            i += m.end()
            if raw:
                d = text.index("(", i)
                delim = ")" + text[i:d] + '"'
                j = text.index(delim, d)
                yield ("str", text[d + 1:j])
                i = j + len(delim)
                continue
            out = bytearray()
            while i < n and text[i] != '"':
                if text[i] == "\\":
                    e = text[i + 1]
                    if e == "x":
                        m2 = re.match(r"[0-9a-fA-F]+", text[i + 2:])
                        out.append(int(m2.group(0), 16) & 0xFF)
                        i += 2 + m2.end()
                        continue
                    if e in "uU":
                        k = 4 if e == "u" else 8
                        out += chr(int(text[i + 2:i + 2 + k], 16)).encode()
                        i += 2 + k
                        continue
                    if e in "01234567":
                        m2 = re.match(r"[0-7]{1,3}", text[i + 1:])
                        out.append(int(m2.group(0), 8) & 0xFF)
                        i += 1 + m2.end()
                        continue
                    out += {"n": b"\n", "t": b"\t", "r": b"\r", "0": b"\0", "a": b"\a", "b": b"\b",
                            "f": b"\f", "v": b"\v"}.get(e, e.encode())
                    i += 2
                else:
                    out += text[i].encode()
                    i += 1
            i += 1
            yield ("str", out.decode("utf-8", "replace"))
        elif c == "'":
            j = i + 1
            while j < n and text[j] != "'":
                j += 2 if text[j] == "\\" else 1
            i = j + 1
        elif c.isalpha() or c == "_":
            m = re.match(r"[A-Za-z_]\w*", text[i:])
            yield ("id", m.group(0))
            i += m.end()
        elif c.isdigit():
            m = re.match(r"[0-9][0-9A-Za-z_.']*", text[i:])
            i += m.end()
        else:
            yield ("p", c)
            i += 1


def fold_contexts(toks: list) -> list:
    """NC_("context", "text") as N_() of the one literal it is in C: "context\x04text"."""
    out, k = [], 0
    while k < len(toks):
        if toks[k] == ("id", "NC_") and k + 1 < len(toks) and toks[k + 1] == ("p", "("):
            j, parts, cur = k + 2, [], None
            while j < len(toks) and toks[j] != ("p", ")"):
                if toks[j][0] == "str":
                    cur = toks[j][1] if cur is None else cur + toks[j][1]
                elif toks[j] == ("p", ","):
                    parts.append(cur)
                    cur = None
                else:
                    break
                j += 1
            parts.append(cur)
            if j < len(toks) and toks[j] == ("p", ")") and len(parts) == 2 and None not in parts:
                out += [("id", "N_"), ("p", "("), ("str", parts[0] + CONTEXT_END + parts[1]), ("p", ")")]
                k = j + 1
                continue
        out.append(toks[k])
        k += 1
    return out


def strip_id(s: str) -> str:
    """The visible part of an ImGui label (before "##" or "###")."""
    k = s.find("##")
    return s if k < 0 else s[:k]


def translatable(s: str) -> bool:
    return any(ch.isalpha() for ch in FORMAT.sub("", s))


def chains(toks, a: int, b: int):
    """The string-literal chains (adjacent literals joined) in toks[a:b]."""
    out, cur = [], None
    for kind, value in toks[a:b]:
        if kind == "str":
            cur = value if cur is None else cur + value
        else:
            if cur is not None:
                out.append(cur)
            cur = None
    if cur is not None:
        out.append(cur)
    return out


def arrays(toks) -> dict[str, list[tuple[int, list[str]]]]:
    """NAME -> [(token position, its strings)], for every `NAME[...] = { "..", ".." }`
    whose elements are all string literals (a table of names). A name used
    in several functions has several tables: the nearest one before a use is
    its (array_at)."""
    out = {}
    for k in range(len(toks) - 3):
        if toks[k][0] != "id" or toks[k + 1] != ("p", "["):
            continue
        j = k + 2
        while j < len(toks) and toks[j] != ("p", "]"):
            j += 1
        if j + 2 >= len(toks) or toks[j + 1] != ("p", "=") or toks[j + 2] != ("p", "{"):
            continue
        depth, e, flat = 0, j + 3, True
        while e < len(toks):
            if toks[e] == ("p", "{"):
                depth += 1
                flat = False
            elif toks[e] == ("p", "}"):
                if depth == 0:
                    break
                depth -= 1
            elif toks[e][0] not in ("str",) and toks[e] != ("p", ","):
                flat = False
            e += 1
        if flat:
            out.setdefault(toks[k][1], []).append((k, chains(toks, j + 3, e)))
    return out


def array_at(tables, name: str, at: int) -> list[str]:
    defs = tables.get(name, [])
    before = [d for d in defs if d[0] < at]
    return (before[-1] if before else defs[0])[1] if defs else []


def extract(files: list[Path] | None = None) -> dict[str, list[str]]:
    """msgid -> [source file, ...] in source order."""
    found: dict[str, list[str]] = {}
    if files is None:
        files = source_files()
    for path in files:
        text = path.read_text(encoding="utf-8")
        toks = fold_contexts(list(tokens(text)))
        tables = arrays(toks)
        rel = path.relative_to(ROOT).as_posix()
        helpers = rel.startswith(HELPER_DIRS)

        def add(msgid: str):
            msgid = strip_id(msgid)
            if translatable(msgid):
                found.setdefault(msgid, []).append(rel)

        for k, (kind, value) in enumerate(toks):
            if (kind == "id" and value in INITIALIZERS and k + 3 < len(toks) and toks[k + 1][0] == "id"
                    and toks[k + 2] == ("p", "=") and toks[k + 3] == ("p", "{")):
                field, j, depth, text = 1, k + 4, 0, None
                while j < len(toks) and not (depth == 0 and toks[j] == ("p", "}")):
                    if toks[j] in (("p", "{"), ("p", "(")):
                        depth += 1
                    elif toks[j] in (("p", "}"), ("p", ")")):
                        depth -= 1
                    elif toks[j] == ("p", ",") and depth == 0:
                        if text is not None and field in INITIALIZERS[value]:
                            add(text)
                        field, text = field + 1, None
                    elif toks[j][0] == "str" and depth == 0:
                        text = toks[j][1] if text is None else text + toks[j][1]
                    j += 1
                continue
            if (kind != "id" or value not in KEYWORDS or (not helpers and value not in MARKS) or k + 1 >= len(toks)
                    or toks[k + 1] != ("p", "(")):
                continue
            want = KEYWORDS[value]
            depth, arg, j, begin = 0, 1, k + 2, k + 2
            spans = []
            while j < len(toks):
                kind2, v2 = toks[j]
                if kind2 == "p" and v2 in "([{":
                    depth += 1
                elif kind2 == "p" and v2 in ")]}":
                    if depth == 0:
                        break
                    depth -= 1
                elif kind2 == "p" and v2 == "," and depth == 0:
                    spans.append((arg, begin, j))
                    arg += 1
                    begin = j + 1
                j += 1
            spans.append((arg, begin, j))
            for n, a, b in spans:
                if n not in want or a >= b:
                    continue
                if toks[a][0] == "id" and toks[a][1] in tables and (a + 1 == b or toks[a + 1] == ("p", "[")):
                    for m in array_at(tables, toks[a][1], a):
                        add(m)
                for m in chains(toks, a, b):
                    add(m)
    return found


# ---- PO files ----------------------------------------------------------------------------------

def po_unquote(s: str) -> str:
    s = s.strip()
    if not (s.startswith('"') and s.endswith('"')):
        raise ValueError(f"not a quoted string: {s}")
    body, out, i = s[1:-1], [], 0
    while i < len(body):
        if body[i] == "\\" and i + 1 < len(body):
            e = body[i + 1]
            out.append({"n": "\n", "t": "\t", "r": "\r", '"': '"', "\\": "\\"}.get(e, "\\" + e))
            i += 2
        else:
            out.append(body[i])
            i += 1
    return "".join(out)


def po_quote(s: str, width: int = 76) -> str:
    esc = s.replace("\\", "\\\\").replace('"', '\\"').replace("\t", "\\t").replace("\n", "\\n\n")
    lines = esc.split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    if len(lines) == 1 and len(lines[0]) + 9 <= width:
        return f'"{lines[0]}"'
    # long: wrap at spaces, as msgcat does
    out = ['""']
    for line in lines:
        while len(line) > width:
            cut = line.rfind(" ", 0, width)
            if cut <= 0:
                break
            out.append(f'"{line[:cut + 1]}"')
            line = line[cut + 1:]
        out.append(f'"{line}"')
    return "\n".join(out)


class Entry:
    def __init__(self):
        self.comments: list[str] = []
        self.msgctxt: str | None = None
        self.msgid = ""
        self.msgstr = ""
        self.fuzzy = False
        self.obsolete = False
        self.line = 0
        self.fields: list[str] = []  # its msgctxt/msgid/msgstr lines as the file has them (layout_problem)

    @property
    def key(self) -> str:
        """What the sources and the port know the entry by: its msgid, after its context if it has one."""
        return self.msgid if self.msgctxt is None else self.msgctxt + CONTEXT_END + self.msgid

    @key.setter
    def key(self, key: str) -> None:
        if CONTEXT_END in key:
            self.msgctxt, self.msgid = key.split(CONTEXT_END, 1)
        else:
            self.msgctxt, self.msgid = None, key

    @property
    def runtime(self) -> bool:
        """Marked as a string the extraction cannot see: not stale when the sources seem to lack it."""
        return any(c.startswith("#. runtime") for c in self.comments)

    @property
    def span(self) -> tuple[int, int]:
        """Its lines in the text it was read from, its comments first: from 0, the end not included.
        (Its comments come right before its fields: parse_po ends an entry at anything else.)"""
        return self.line - 1 - len(self.comments), self.line - 1 + len(self.fields)


def read_po(path: Path) -> list[Entry]:
    return parse_po(path.read_text(encoding="utf-8"), path)


def parse_po(text: str, path: Path | str = "<po>") -> list[Entry]:
    """The entries of a catalog's text (path names it in errors): a file's, or its committed copy's."""
    entries: list[Entry] = []
    cur = Entry()
    field = None
    started = False

    def flush():
        nonlocal cur, started, field
        if started:
            entries.append(cur)
        cur, started, field = Entry(), False, None

    for no, raw in enumerate(text.splitlines(), 1):
        line = raw.rstrip("\n")
        obsolete = line.startswith("#~")
        if obsolete:
            line = line[2:].lstrip()
        if not line.strip():
            flush()
            continue
        if line.startswith("#") and not obsolete:
            if started and field is not None:
                flush()
            if line.startswith("#,") and "fuzzy" in line:
                cur.fuzzy = True
            cur.comments.append(raw)
            continue
        m = re.match(r"(msgctxt|msgid|msgstr)\s+(\".*\")\s*$", line)
        if m:
            if m.group(1) in ("msgctxt", "msgid") and field == "msgstr":
                flush()
            if not started:
                cur.line = no
            started = True
            cur.obsolete = cur.obsolete or obsolete
            field = m.group(1)
            setattr(cur, field, po_unquote(m.group(2)))
            cur.fields.append(raw)
        elif line.startswith('"') and field:
            setattr(cur, field, getattr(cur, field) + po_unquote(line))
            cur.fields.append(raw)
        else:
            raise ValueError(f"{path}:{no}: cannot read: {raw}")
    flush()
    return entries


def header_fields(entries: list[Entry]) -> dict[str, str]:
    for e in entries:
        if e.msgid == "" and not e.obsolete:
            out = {}
            for line in e.msgstr.split("\n"):
                if ":" in line:
                    k, v = line.split(":", 1)
                    out[k.strip()] = v.strip()
            return out
    return {}


def entry_lines(e: Entry) -> list[str]:
    """An entry as written anew: its comments, then its fields wrapped by po_quote."""
    block = list(e.comments)
    pre = "#~ " if e.obsolete else ""

    def field(name, value):
        q = po_quote(value).split("\n")
        block.append(f"{pre}{name} {q[0]}")
        block.extend(pre + x for x in q[1:])

    if e.msgctxt is not None:
        field("msgctxt", e.msgctxt)
    field("msgid", e.msgid)
    field("msgstr", e.msgstr)
    return block


def write_po(path: Path, entries: list[Entry]) -> None:
    path.write_text("\n\n".join("\n".join(entry_lines(e)) for e in entries) + "\n", encoding="utf-8")


def conversions(s: str) -> list[str]:
    """The printf conversions in order, %% left out, as what they read: a '*'
    for each width or precision argument, the length and the type. Flags,
    widths and precisions may differ ("%.0s" prints nothing of its string)."""
    out = []
    for m in FORMAT.findall(s):
        if m == "%%":
            continue
        out.append("*" * m.count("*") + re.sub(r"^%[-+#0]*(?:\*|\d+)?(?:\.(?:\*|\d+))?", "", m))
    return out


def usable(e: Entry) -> str | None:
    """Why an entry's msgstr is not used, or None when it is."""
    if e.obsolete:
        return "obsolete"
    if e.fuzzy:
        return "fuzzy"
    if e.msgstr == "":
        return "untranslated"
    if conversions(e.msgid) != conversions(e.msgstr):
        return f"printf conversions differ: {conversions(e.msgid)} vs {conversions(e.msgstr)}"
    if "##" in e.msgstr:
        return "an ImGui id (##) in the translation"
    return None


# ---- layout ------------------------------------------------------------------------------------

def committed(path: Path) -> str | None:
    """The catalog's text at HEAD (git show, run at the repository root), or None: no git, no HEAD, the
    file not in HEAD, or a path outside the repository."""
    try:
        rel = Path(path).resolve().relative_to(Path(ROOT).resolve()).as_posix()
    except ValueError:
        return None
    try:
        run = subprocess.run(["git", "show", f"HEAD:{rel}"], cwd=ROOT, capture_output=True, check=False)
    except OSError:
        return None
    if run.returncode != 0:
        return None
    try:
        return run.stdout.decode("utf-8")
    except UnicodeDecodeError:
        return None


def longest_run(seq: list[int]) -> set[int]:
    """The positions in seq of one longest increasing subsequence (the entries still in the base's order)."""
    tails: list[int] = []  # the smallest last value of a run of each length
    tails_at: list[int] = []  # where that value is in seq
    prev = [-1] * len(seq)
    for i, v in enumerate(seq):
        k = bisect.bisect_left(tails, v)
        if k == len(tails):
            tails.append(v)
            tails_at.append(i)
        else:
            tails[k], tails_at[k] = v, i
        prev[i] = tails_at[k - 1] if k else -1
    out = set()
    i = tails_at[-1] if tails_at else -1
    while i >= 0:
        out.add(i)
        i = prev[i]
    return out


def layout_problem(base_text: str, new_text: str) -> str | None:
    """None when new_text keeps base_text's layout, else one line saying what moved or was rewrapped.

    An entry is unchanged when its key and obsolete mark are in both texts once each, with the same msgstr
    and fuzzy mark. Unchanged entries must stay in the base's order among themselves (the longest run
    already in that order stays; any other counts as moved) and keep their msgctxt/msgid/msgstr lines as
    written. New, removed and edited entries are not held to either rule; comment lines are not compared."""
    def index(text: str) -> dict[tuple[bool, str], Entry]:
        out: dict[tuple[bool, str], Entry] = {}
        twice = set()
        for e in parse_po(text):
            k = (e.obsolete, e.key)
            if k in out:
                twice.add(k)
            out[k] = e
        for k in twice:  # a duplicate is the duplicate check's to report
            del out[k]
        return out

    base, new = index(base_text), index(new_text)
    base_pos = {k: n for n, k in enumerate(base)}
    kept = [k for k in new
            if k in base and new[k].msgstr == base[k].msgstr and new[k].fuzzy == base[k].fuzzy]
    in_order = longest_run([base_pos[k] for k in kept])
    moved = {k for n, k in enumerate(kept) if n not in in_order}
    rewrapped = {k for k in kept if new[k].fields != base[k].fields}
    if not moved and not rewrapped:
        return None
    first = min(moved | rewrapped, key=lambda k: new[k].line)
    what = " and ".join(w for w, s in (("moved", moved), ("rewrapped", rewrapped)) if first in s)
    msgid = first[1].replace(CONTEXT_END, " | ")
    msgid = msgid if len(msgid) <= 50 else msgid[:47] + "..."
    return (f"{len(moved)} unchanged entries moved and {len(rewrapped)} rewrapped; the first, "
            f"line {new[first].line}, {what}: {msgid!r}")


# ---- update ------------------------------------------------------------------------------------

def source_entry(key: str, where: list[str]) -> Entry:
    """A string of the sources (extract()) as an entry with no translation yet."""
    e = Entry()
    e.key = key
    e.comments = ["#: " + " ".join(sorted(set(where)))]
    if conversions(key):
        e.comments.append("#, c-format")
    return e


def update_text(text: str, found: dict[str, list[str]], path: Path | str = "<po>") -> str:
    """A catalog's text with the sources' strings (extract()) brought in: new ones added, gone ones made
    obsolete, obsolete ones that are back made live. Only those entries' lines change (the module's
    docstring has the rules); path names the text in errors."""
    entries = parse_po(text, path)
    lines = text.splitlines(keepends=True)
    eol = "\r\n" if text.partition("\n")[0].endswith("\r") else "\n"
    live: dict[str, Entry] = {}
    obsolete: dict[str, Entry] = {}
    for e in entries:
        if e.obsolete:
            obsolete[e.key] = e  # of several, the last is the one to revive
        else:
            live.setdefault(e.key, e)

    revived: dict[str, list[str]] = {}  # key -> its comments as a string of the sources
    added: dict[int, list[Entry]] = {}  # the line they go in at (the end of the entry before) -> new entries
    at = live[""].span[1] if "" in live else 0  # the header
    for key, where in found.items():
        e = live.get(key) or obsolete.get(key)
        if e is None:
            added.setdefault(at, []).append(source_entry(key, where))
            continue
        if e.obsolete:
            revived[key] = source_entry(key, where).comments
        at = e.span[1]

    def blank(n: int) -> bool:
        return not lines[n].strip()

    def insert(at: int) -> None:
        block = [line + eol for e in added.get(at, []) for line in ["", *entry_lines(e)]]
        if not block:
            return
        if at == 0:  # no header: nothing to part the first one from
            del block[0]
        elif not lines[at - 1].endswith(("\n", "\r")):
            lines[at - 1] += eol
        if at < len(lines) and not blank(at):
            block.append(eol)
        lines[at:at] = block

    # From the last entry to the first: the lines before an edit keep their numbers.
    for e in reversed(entries):
        start, end = e.span
        insert(end)
        comments = [c for c in lines[start:e.line - 1] if not c.startswith("#:")]
        fields = lines[e.line - 1:end]
        if e.obsolete:
            if e.key in revived and obsolete[e.key] is e:
                reference, *flags = revived[e.key]
                if any(c.startswith("#,") and "c-format" in c for c in comments):
                    flags = []
                lines[start:end] = [reference + eol, *comments, *(f + eol for f in flags),
                                    *(f[2:].lstrip() if f.startswith("#~") else f for f in fields)]
        elif e.key in found or e.msgid == "" or e.runtime:
            pass  # not stale, as check sees it
        elif e.msgstr:
            lines[start:end] = comments + ["#~ " + f for f in fields]
        else:  # removed, with the blank lines on one side of it
            if end == len(lines):
                while start > 0 and blank(start - 1):
                    start -= 1
            elif start == 0 or blank(start - 1):
                while end < len(lines) and blank(end):
                    end += 1
            del lines[start:end]
    insert(0)
    return "".join(lines)


# ---- glyphs ------------------------------------------------------------------------------------

def known_glyphs() -> set[int]:
    """Characters the menu can draw with either release's disc and no other
    image: ASCII, what both dialogue fonts hold (japanese_codes.h: a JP and
    a US position), and the pixel fallback (glyphs.bin)."""
    have = set(range(0x20, 0x7F))
    codes = (ROOT / "port/src/ui/japanese_codes.h").read_text(encoding="utf-8")
    have |= {int(u, 16) for u, jp, us in re.findall(r"\{0x([0-9a-fA-F]+), (-?\d+), (-?\d+)\}", codes)
             if int(jp) >= 0 and int(us) >= 0}
    data = (ROOT / "port/third_party/jukebox-font/glyphs.bin").read_bytes()
    have |= {struct.unpack_from("<I", data, at)[0] for at in range(0, len(data), 26)}
    # the US font's signs (assets.cpp fontCode) and the arrows it draws itself
    have |= {0x00D7, 0x2026, 0x2606, 0x25CB, 0x25A1, 0x25B3, 0x2190, 0x2191, 0x2192, 0x2193}
    return have


# ---- commands ----------------------------------------------------------------------------------

def cmd_extract(args) -> int:
    found = extract()
    entries = []
    head = Entry()
    head.msgstr = "Content-Type: text/plain; charset=UTF-8\nLanguage: \nX-Language-Name: \n"
    entries.append(head)
    entries += [source_entry(msgid, where) for msgid, where in found.items()]
    if args.out:
        write_po(Path(args.out), entries)
        print(f"l10n: {len(found)} msgids -> {args.out}")
    else:
        for msgid in found:
            print(msgid.replace("\n", "\\n").replace(CONTEXT_END, " | "))
    return 0


def cmd_check(args) -> int:
    paths = [Path(p) for p in args.po] or sorted(LANG_DIR.glob("*.po"))
    found = extract()
    have = known_glyphs() if args.glyphs else set()
    place_errors = place_word_problems(found)
    for where, msgid in place_errors:
        print(f"{where}: place word ('above'/'below') in menu text: {msgid.replace(CONTEXT_END, ' | ')!r}")
    failed = []  # the catalogs with something to fix
    for path in paths:
        text = path.read_text(encoding="utf-8")
        entries = parse_po(text, path)
        head = header_fields(entries)
        stale = untranslated = used = errors = 0
        seen = set()
        missing_glyphs: dict[str, list[str]] = {}
        if not head.get("Language"):
            print(f"{path}: no Language in the header")
            errors += 1
        base = committed(path)
        problem = None
        if base is not None:
            try:
                problem = layout_problem(base, text)
            except ValueError as e:  # HEAD's copy cannot be read: the working tree's may mend it
                print(f"{path}: the committed catalog cannot be read ({e}): layout not compared")
        else:
            print(f"{path}: no committed catalog (no git history, or new in the working tree): layout not compared")
        if problem:
            print(f"{path}: layout against HEAD: {problem} (edit entries in place; move or rewrap no others)")
            errors += 1
        for e in entries:
            if e.msgid == "" or e.obsolete:
                continue
            if e.key in seen:
                print(f"{path}:{e.line}: duplicate msgid")
                errors += 1
            seen.add(e.key)
            why = usable(e)
            if why == "untranslated" or why == "fuzzy":
                untranslated += 1
            elif why is not None:
                print(f"{path}:{e.line}: {why}")
                errors += 1
            else:
                used += 1
            if e.key not in found and not e.runtime:
                stale += 1
                if args.verbose:
                    print(f"{path}:{e.line}: stale (not in the sources): {e.msgid[:60]!r}")
            if args.glyphs and why is None:
                for ch in e.msgstr:
                    if ord(ch) >= 0x20 and ord(ch) not in have and ch != "\n":
                        missing_glyphs.setdefault(ch, []).append(str(e.line))
        for ch, lines in sorted(missing_glyphs.items()):
            print(f"{path}: no glyph for {ch} (U+{ord(ch):04X}), lines {', '.join(lines[:5])}")
            errors += 1
        new = [m for m in found if m not in seen]
        if args.verbose:
            for m in new:
                print(f"{path}: new (not in the catalog): {m[:60].replace(CONTEXT_END, ' | ')!r}")
        print(f"{path.name}: {used} translated, {untranslated} untranslated, {len(new)} new in the sources, "
              f"{stale} stale, {errors} errors")
        if untranslated or new or stale or errors:
            failed.append(path.name)
    if failed or place_errors:
        if failed:
            print(f"l10n: {len(failed)} of {len(paths)} catalogs to fix ({', '.join(failed)}): each must have 0 "
                  f"untranslated, 0 new, 0 stale and 0 errors (-v names them; tools/l10n.py update and missing help)")
        if place_errors:
            print(f"l10n: {len(place_errors)} menu strings use 'above' or 'below' "
                  f"(name the row or setting instead; non-place uses go in PLACE_WORD_ALLOW)")
        return 1
    print(f"l10n: {len(paths)} catalogs, {len(found)} strings in the sources: every one translated, none stale")
    return 0


def cmd_update(args) -> int:
    path = Path(args.po)
    text = path.read_bytes().decode("utf-8")  # bytes: the file's own line ends are kept
    found = extract()
    new = update_text(text, found, path)
    if new != text:
        path.write_bytes(new.encode("utf-8"))
    print(f"l10n: {path}: {len(found)} msgids, {sum(e.obsolete for e in parse_po(new, path))} obsolete")
    return 0


def cmd_missing(args) -> int:
    entries = read_po(Path(args.po))
    done = {e.key for e in entries if usable(e) is None}
    for msgid in extract():
        if msgid not in done:
            print(msgid.replace("\n", "\\n").replace(CONTEXT_END, " | "))
    return 0


def cmd_chars(args) -> int:
    chars = set()
    for p in args.po:
        for e in read_po(Path(p)):
            if usable(e) is None:
                chars |= {c for c in e.msgstr if ord(c) > 0x7E}
    print("".join(sorted(chars)))
    return 0


def c_string(s: str) -> str:
    out = []
    for b in s.encode("utf-8"):
        ch = chr(b)
        if ch == "\\":
            out.append("\\\\")
        elif ch == '"':
            out.append('\\"')
        elif ch == "\n":
            out.append("\\n")
        elif 0x20 <= b < 0x7F and ch != "?":
            out.append(ch)
        else:
            out.append(f"\\{b:03o}")
    return '"' + "".join(out) + '"'


def cmd_embed(args) -> int:
    lines = ["// Generated by tools/l10n.py embed from port/src/ui/lang/*.po; do not edit.",
             "// The built-in interface languages (port/src/ui/l10n.cpp). With both releases in one executable",
             "// (XG_SHARED_DATA) its parts only declare them, and l10n_shared.cpp defines them once",
             "// (XG_L10N_SHARED_DEFINITIONS).", "",
             "#if defined(XG_SHARED_DATA) && !defined(XG_L10N_SHARED_DEFINITIONS)",
             f'extern "C" const L10nBuiltin xgL10nBuiltins[{len(args.po) + 1}];',
             "#define l10nBuiltins xgL10nBuiltins",
             "#else",
             "#ifdef XG_L10N_SHARED_DEFINITIONS",
             '#define XG_L10N_TABLE extern "C" const L10nBuiltin xgL10nBuiltins',
             "#else",
             "#define XG_L10N_TABLE static const L10nBuiltin l10nBuiltins",
             "#endif"]
    catalogs = []
    used_idents = set()
    for p in args.po:
        path = Path(p)
        entries = read_po(path)
        head = header_fields(entries)
        code = head.get("Language", path.stem)
        name = head.get("X-Language-Name", code)
        pairs = [(e.key, e.msgstr) for e in entries if e.msgid and usable(e) is None]
        ident = "nullptr"
        if pairs:
            base = "l10n_" + re.sub(r"\W", "_", code, flags=re.ASCII)
            ident = base
            suffix = 2
            while ident in used_idents:
                ident = f"{base}_{suffix}"
                suffix += 1
            used_idents.add(ident)
            lines.append(f"static const L10nPair {ident}[] = {{")
            for k, v in pairs:
                lines.append(f"    {{{c_string(k)},\n     {c_string(v)}}},")
            lines.append("};")
        catalogs.append((code, name, ident, len(pairs)))
    lines.append(f"XG_L10N_TABLE[{len(catalogs) + 1}] = {{")
    for code, name, ident, n in catalogs:
        lines.append(f"    {{{c_string(code)}, {c_string(name)}, {ident}, {n}}},")
    lines.append("    {nullptr, nullptr, nullptr, 0},")
    lines.append("};")
    lines.append("#endif")
    text = "\n".join(lines) + "\n"
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    if not out.exists() or out.read_text(encoding="utf-8") != text:
        out.write_text(text, encoding="utf-8")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("extract")
    p.add_argument("--out")
    p.set_defaults(fn=cmd_extract)
    p = sub.add_parser("check")
    p.add_argument("po", nargs="*")
    p.add_argument("--glyphs", action="store_true", help="every character must have a glyph")
    p.add_argument("-v", "--verbose", action="store_true")
    p.set_defaults(fn=cmd_check)
    p = sub.add_parser("update")
    p.add_argument("po")
    p.set_defaults(fn=cmd_update)
    p = sub.add_parser("missing")
    p.add_argument("po")
    p.set_defaults(fn=cmd_missing)
    p = sub.add_parser("chars")
    p.add_argument("po", nargs="+")
    p.set_defaults(fn=cmd_chars)
    p = sub.add_parser("embed")
    p.add_argument("out")
    p.add_argument("po", nargs="*")
    p.set_defaults(fn=cmd_embed)
    args = ap.parse_args()
    return args.fn(args)


if __name__ == "__main__":
    sys.exit(main())
