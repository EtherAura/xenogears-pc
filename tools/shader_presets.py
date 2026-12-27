#!/usr/bin/env python3
"""The port's recommended CRT setups as slang preset files, for other programs that load slang presets.

    python tools/shader_presets.py             # write the 27 files
    python tools/shader_presets.py --check     # compare them with the table, write nothing

The nine setups (F1 > Display > Shaders > Recommended) are the shaders[] table in port/src/ui/shaders.cpp, each in
Sharp, Standard and Soft. A file is one #reference to the setup's preset in a shaders_slang collection and the port's
values for its parameters, those of every variant first. The files' folder goes into the collection beside crt/, so
the reference is ../crt/<file>. Nothing of the collection is in them.

A table that does not read as expected stops both forms before a file is written.
"""

from __future__ import annotations

import argparse
import re
import sys
from itertools import zip_longest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TABLE = ROOT / "port/src/ui/shaders.cpp"
# In the public port repository the files are at its root; the development repository keeps what goes there apart.
FOLDER = ROOT / ("tools/publish/repo-port/shader-presets/slang" if (ROOT / "tools/publish").is_dir()
                 else "shader-presets/slang")

SETUPS = 9
VARIANTS = ["Sharp", "Standard", "Soft"]

START = re.compile(r"\bconst RecommendedShader shaders\[\] = ")
VARIANT_NAMES = re.compile(r"\bvariantNames\[VARIANTS\] = \{(.*?)\};", re.S)
SKIP = re.compile(r"(?:\s+|//[^\n]*|/\*.*?\*/)*", re.S)
TOKEN = re.compile(r'"(?:\\.|[^"\\\n])*"|\w+|[{}(),;]')
FILE = re.compile(r"[a-z0-9]+(?:-[a-z0-9]+)*\.slangp")
PARAMETER = re.compile(r"([A-Za-z_]\w*)=(-?\d+(?:\.\d+)?)")


class TableError(Exception):
    """The table is not as this tool expects it."""


def tokens_of(text: str, at: int) -> list[str]:
    """The table's tokens from `at` to its ';', in reverse (the next one is the last)."""
    out = []
    while True:
        at = SKIP.match(text, at).end()
        token = TOKEN.match(text, at)
        if token is None:
            raise TableError(f"line {text.count(chr(10), 0, at) + 1}: cannot read {text[at:at + 20]!r}")
        out.append(token[0])
        if token[0] == ";":
            return out[::-1]
        at = token.end()


def take(tokens: list[str], want: str) -> None:
    got = tokens.pop()
    if got != want:
        raise TableError(f"{got} where {want} was expected")


def initializer(tokens: list[str]) -> str | list:
    """The next value: a list for { ... }, the text of a string (adjacent ones are one) or of N_("...")."""
    token = tokens.pop()
    if token == "{":
        items = []
        while tokens[-1] != "}":
            items.append(initializer(tokens))
            if tokens[-1] != "}":
                take(tokens, ",")
        tokens.pop()
        return items
    if token == "N_":
        take(tokens, "(")
        text = initializer(tokens)
        take(tokens, ")")
        return text
    if token.startswith('"'):
        text = token[1:-1]
        while tokens[-1].startswith('"'):
            text += tokens.pop()[1:-1]
        return text
    raise TableError(f"{token} where a value was expected")


def parameters(text: str, where: str) -> list[tuple[str, str]]:
    """[(name, value)] of "name=value;...", each value as it is written."""
    out = []
    for item in text.split(";"):
        match = PARAMETER.fullmatch(item)
        if match is None:
            raise TableError(f"{where}: {item!r} is not name=number")
        out.append((match[1], match[2]))
    return out


def setup_looks(row: str | list, number: int) -> dict[str, str]:
    """{file name: its text} for the three variants of the table's row."""
    if not (isinstance(row, list) and len(row) == 5 and all(isinstance(x, str) for x in row[:4])
            and isinstance(row[4], list) and all(isinstance(x, str) for x in row[4])):
        raise TableError(f"row {number}: not {{file, name, about, common, {{variants}}}}")
    file, _, _, common, variants = row
    if not FILE.fullmatch(file):
        raise TableError(f"row {number}: {file!r} is not a preset's file name")
    if len(variants) != len(VARIANTS):
        raise TableError(f"{file}: {len(variants)} variants, want {len(VARIANTS)} ({', '.join(VARIANTS)})")
    out, first = {}, None
    for variant, text in zip(VARIANTS, variants):
        where = f"{file} ({variant})"
        own = parameters(text, where)
        look = parameters(common, where) + own
        names = [name for name, _ in look]
        twice = sorted({name for name in names if names.count(name) > 1})
        if twice:
            raise TableError(f"{where}: {', '.join(twice)} given twice")
        first = first or {name for name, _ in own}
        if {name for name, _ in own} != first:
            raise TableError(f"{where}: not the parameters of the {VARIANTS[0]} variant")
        lines = [f'#reference "../crt/{file}"', *(f'{name} = "{value}"' for name, value in look)]
        out[f"{file.removesuffix('.slangp')}-{variant.lower()}.slangp"] = "\n".join(lines) + "\n"
    return out


def presets(text: str) -> dict[str, str]:
    """{file name: its text} for every look of the table in shaders.cpp's text."""
    starts = list(START.finditer(text))
    if len(starts) != 1:
        raise TableError(f"{len(starts)} tables 'const RecommendedShader shaders[] =', want 1")
    names = VARIANT_NAMES.search(text)
    listed = re.findall(r'NC_\("shader variant", "([^"]*)"\)', names[1]) if names else []
    if listed != VARIANTS:
        raise TableError(f"variantNames is {listed}, want {VARIANTS}")
    tokens = tokens_of(text, starts[0].end())
    rows = initializer(tokens)
    take(tokens, ";")
    if not isinstance(rows, list) or len(rows) != SETUPS:
        raise TableError(f"{len(rows)} rows, want {SETUPS}")
    out: dict[str, str] = {}
    for number, row in enumerate(rows, 1):
        looks = setup_looks(row, number)
        if again := sorted(looks.keys() & out.keys()):
            raise TableError(f"row {number}: {again[0]} is another row's too")
        out |= looks
    return out


def differences(files: dict[str, str], folder: Path) -> list[str]:
    """What the folder's .slangp files have otherwise than `files`, a line for each file."""
    out = []
    there = {p.name for p in folder.iterdir() if p.suffix.lower() == ".slangp"} if folder.is_dir() else set()
    for name, text in files.items():
        if name not in there:
            out.append(f"{name}: missing")
            continue
        data = (folder / name).read_bytes()
        if data == text.encode("ascii"):
            continue
        lines = zip_longest(data.decode("latin-1").splitlines(), text.splitlines())
        at = next(((n, got, want) for n, (got, want) in enumerate(lines, 1) if got != want), None)
        out.append(f"{name}: line {at[0]} is {at[1]!r}, the table gives {at[2]!r}" if at
                   else f"{name}: its line endings differ")
    return out + [f"{name}: no look of the table (remove it)" for name in sorted(there - files.keys())]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--check", action="store_true", help="compare the files with the table and write nothing")
    ap.add_argument("--table", type=Path, default=TABLE, help="the C++ file with the table")
    ap.add_argument("--folder", type=Path, default=FOLDER, help="the files' folder")
    a = ap.parse_args()
    try:
        files = presets(a.table.read_text(encoding="utf-8"))
    except (OSError, TableError) as error:
        sys.exit(f"shader_presets: {a.table}: {error}")
    if not a.check:
        a.folder.mkdir(parents=True, exist_ok=True)
        for name, text in files.items():
            (a.folder / name).write_bytes(text.encode("ascii"))
    if faults := differences(files, a.folder):
        print("\n".join(faults), file=sys.stderr)
        sys.exit(f"shader_presets: {len(faults)} of the files in {a.folder} are not the table's "
                 "(python tools/shader_presets.py writes them)")
    print(f"shader_presets: {len(files)} files {'as the table gives them' if a.check else 'written'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
