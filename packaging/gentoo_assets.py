#!/usr/bin/env python3
"""The Gentoo ebuild of a release, rendered from xenogears-pc.ebuild.in beside this file.

    python packaging/gentoo_assets.py --tag v<version> --out-dir <dir>
    python packaging/gentoo_assets.py --version <version> --out-dir <dir>
    python packaging/gentoo_assets.py --tag <tag> --out-dir <dir> --template <file>

The version is the release tag without its v (vYYYY.MM.N, then vYYYY.MM.DD.R:
release_version.py beside this file has the rules); give the tag or the
version, not both. It writes
<dir>/xenogears-pc-<version>.ebuild: an ebuild's version is its file name, so
the template holds none, and its SRC_URI names that release's source and
link-tables archives. The template is checked before anything
is written (EAPI 8, cmake.eclass, ~amd64, the archives' SRC_URI and source folder, no
version written out), and the file appears whole or not at all.

Nothing is built, downloaded, installed or uploaded, and no Manifest is made
(ebuild <file> manifest does that, from both downloaded archives). Standard
library and release_version.py only; exit status 1 (and nothing written) on any bad input.
"""
from __future__ import annotations

import argparse
import importlib.util
import os
import re
import sys
import tempfile
from pathlib import Path

PACKAGE = "xenogears-pc"
TEMPLATE = Path(__file__).resolve().parent / "xenogears-pc.ebuild.in"
ANY_VERSION = re.compile(r"20[0-9][0-9]\.[0-9]{1,2}\.[0-9]+")
PLACEHOLDER = "@TAG@"
ANY_PLACEHOLDER = re.compile(r"@[A-Za-z0-9_]+@")
MAX_TEMPLATE = 64 * 1024
# The assignments every rendered ebuild must hold exactly once, as written.
DISTFILES = "https://github.com/EtherAura/xenogears-pc/releases/download/v${PV}/${P}"
REQUIRED = {
    "KEYWORDS": 'KEYWORDS="~amd64"',
    "SRC_URI": f'SRC_URI="{DISTFILES}.tar.gz\n\t{DISTFILES}-link-tables.tar.gz"',
    "S": 'S="${WORKDIR}/${P}"',
    "CMAKE_USE_DIR": 'CMAKE_USE_DIR="${S}/port"',
    "CMAKE_BUILD_TYPE": "CMAKE_BUILD_TYPE=Release",
}


class AssetError(Exception):
    pass


def load_release_version():
    """packaging/release_version.py, the release version's one definition (loaded by path: python -I adds no
    folder; and no bytecode is written beside it, into the checkout)."""
    spec = importlib.util.spec_from_file_location("release_version", Path(__file__).resolve().parent
                                                  / "release_version.py")
    module = importlib.util.module_from_spec(spec)
    dont_write, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = dont_write
    return module


release_version = load_release_version()


def check_version(version: object) -> str:
    """A release's package version; anything else is refused."""
    if not release_version.valid(version):
        raise AssetError(f"version {version!r} is not {release_version.RULE}")
    return version


def version_from_tag(tag: object) -> str:
    """The package version of a release tag, without its v."""
    version = release_version.version_of_tag(tag)
    if version is None:
        raise AssetError(f"release tag {tag!r} is not {release_version.TAG_RULE}")
    return version


def ebuild_name(version: str) -> str:
    return f"{PACKAGE}-{check_version(version)}.ebuild"


def tarball_name(version: str) -> str:
    """The release's source tarball asset, as the release-source workflow names it."""
    return f"{PACKAGE}-{check_version(version)}.tar.gz"


# The names check_template wants assigned once, in the plain NAME=value form at the start of a line.
ASSIGNED = ("EAPI", *REQUIRED)
# Bash's declaration builtins: each of their operands NAME=value (quoted or not) is an assignment.
DECLARATIONS = {"export", "declare", "typeset", "readonly", "local"}
# Reserved words after which the next word starts a command again.
COMMAND_STARTERS = {"{", "}", "!", "if", "then", "else", "elif", "do", "while", "until", "time"}
ASSIGNMENT_WORD = re.compile(r"([A-Za-z_][A-Za-z0-9_]*)(\[[^]]*\])?(\+?)=")
MAX_SCANNER_NESTING = 128


def _skip_group(text: str, i: int, close: str, nesting: int = 1) -> int:
    """The index just past the `close` that ends a $( ), ${ } or array group whose body starts at i,
    stepping over quotes, escapes and nested groups. A static scan: nothing is run."""
    if nesting > MAX_SCANNER_NESTING:
        raise AssetError(f"template: scanner nesting exceeds {MAX_SCANNER_NESTING} levels")
    opener = {")": "(", "}": "{"}[close]
    depth = 1
    while i < len(text):
        c = text[i]
        if c == "\\":
            i += 2
        elif c == "'":
            end = text.find("'", i + 1)
            if end < 0:
                break
            i = end + 1
        elif c == '"':
            i = _skip_double(text, i + 1, nesting + 1)
        elif c == "$" and text[i + 1:i + 2] in ("(", "{"):
            i = _skip_group(text, i + 2, ")" if text[i + 1] == "(" else "}", nesting + 1)
        elif c == "`":
            end = text.find("`", i + 1)
            if end < 0:
                break
            i = end + 1
        else:
            depth += (c == opener) - (c == close)
            i += 1
            if depth == 0:
                return i
    raise AssetError("template: an unterminated quote or expansion")


def _skip_double(text: str, i: int, nesting: int = 1) -> int:
    """The index just past the " that ends a double-quoted string whose body starts at i."""
    if nesting > MAX_SCANNER_NESTING:
        raise AssetError(f"template: scanner nesting exceeds {MAX_SCANNER_NESTING} levels")
    while i < len(text):
        c = text[i]
        if c == '"':
            return i + 1
        if c == "\\":
            i += 2
        elif c == "$" and text[i + 1:i + 2] in ("(", "{"):
            i = _skip_group(text, i + 2, ")" if text[i + 1] == "(" else "}", nesting + 1)
        elif c == "`":
            end = text.find("`", i + 1)
            if end < 0:
                break
            i = end + 1
        else:
            i += 1
    raise AssetError("template: an unterminated quote or expansion")


def _read_word(text: str, i: int) -> tuple[str, int | None, int]:
    """One shell word from i: its text with quotes and escapes removed (expansions kept as written),
    where in that text the first quote or escape came (None if none) and the index after the word."""
    out: list[str] = []
    quoted = None
    while i < len(text):
        c, after = text[i], text[i + 1:i + 2]
        if c == "(" and out and out[-1].endswith("="):
            end = _skip_group(text, i + 1, ")")  # NAME=( ... ): an array value, one word
            out.append(text[i:end])
            i = end
            continue
        if c in " \t\n;&|()<>":
            break
        if c == "\\":
            if after == "\n":
                i += 2
                continue
            quoted = len("".join(out)) if quoted is None else quoted
            out.append(after)
            i += 2
        elif c == "'" or (c == "$" and after == "'"):
            quoted = len("".join(out)) if quoted is None else quoted
            start = i + 1 if c == "'" else i + 2
            j = start
            while j < len(text) and text[j] != "'":
                j += 2 if c == "$" and text[j] == "\\" else 1  # $'...' allows \' inside
            if j >= len(text):
                raise AssetError("template: an unterminated quote or expansion")
            out.append(re.sub(r"\\(.)", r"\1", text[start:j]) if c == "$" else text[start:j])
            i = j + 1
        elif c == '"' or (c == "$" and after == '"'):
            quoted = len("".join(out)) if quoted is None else quoted
            start = i + 1 if c == '"' else i + 2
            end = _skip_double(text, start)
            out.append(re.sub(r'\\([$`"\\])', r"\1", text[start:end - 1].replace("\\\n", "")))
            i = end
        elif c == "$" and after in ("(", "{"):
            end = _skip_group(text, i + 2, ")" if after == "(" else "}")
            out.append(text[i:end])
            i = end
        elif c == "`":
            end = text.find("`", i + 1)
            if end < 0:
                raise AssetError("template: an unterminated quote or expansion")
            out.append(text[i:end + 1])
            i = end + 1
        else:
            out.append(c)
            i += 1
    return "".join(out), quoted, i


def _without_inline_comment(line: str) -> str:
    """Keep the raw text before an unquoted hash at the start of a word."""
    i = 0
    while i < len(line):
        if line[i] == "#" and (i == 0 or line[i - 1].isspace()):
            return line[:i]
        try:
            _, _, end = _read_word(line, i)
        except AssetError:
            # A word can span lines. The full-template scan validates it.
            return line
        i = max(i + 1, end)
    return line


def _shell_words(text: str):
    """Each word of the template, read statically (comments and operators dropped, never run), as
    (text without quotes, index of its first quote or None, first word of its command, first on its line)."""
    i = 0
    command, line, redirect = True, True, False
    while i < len(text):
        c = text[i]
        if c in " \t":
            i += 1
        elif c == "\\" and text[i + 1:i + 2] == "\n":
            i += 2
        elif c == "\n":
            command, line, redirect = True, True, False
            i += 1
        elif c == "#":
            end = text.find("\n", i)
            i = len(text) if end < 0 else end
        elif c in "<>":
            redirect = True  # the next word is the redirection's target, not part of the command
            line = False
            i += 1
        elif c in ";&|()":
            command, line = True, False
            i += 1
        else:
            word, quoted, i = _read_word(text, i)
            if redirect:
                redirect = False
                continue
            yield word, quoted, command, line
            command = quoted is None and word in COMMAND_STARTERS
            line = False


def check_other_assignments(template: str) -> None:
    """The names check_template wants are assigned in the plain NAME=value form only, as a line's first word:
    an append (NAME+=), an indexed write (NAME[i]=), a quoted name, a later word of a line or command
    (FOO=1 NAME=, true; NAME=) or an operand of export, declare, typeset, readonly or local would set them
    unseen. Assignments of other names, words of other commands, quoted values and comments are left alone."""
    state = "args"
    for word, quoted, first, line_first in _shell_words(template):
        if first:
            state, position = "prefix", 0
        match = ASSIGNMENT_WORD.match(word)
        named = match is not None and match.group(1) in ASSIGNED
        name_quoted = named and quoted is not None and quoted < match.end()
        if state == "prefix":
            if match:
                plain = position == 0 and line_first and not name_quoted and not match.group(2) \
                    and not match.group(3)
                if named and not plain:
                    raise AssetError(f"template: {match.group(1)} is assigned in another form: {word!r}")
                position += 1
                continue
            state = "wrapper" if quoted is None and word in ("builtin", "command") else "args"
            if quoted is None and word in DECLARATIONS:
                state = "declaration"
        elif state == "wrapper" and not word.startswith("-"):
            state = "declaration" if quoted is None and word in DECLARATIONS else "args"
        elif state == "declaration" and named:
            raise AssetError(f"template: {match.group(1)} is assigned in another form: {word!r}")


def check_template(template: str) -> None:
    """The template is an EAPI 8 cmake.eclass ebuild of the release asset, with one placeholder."""
    if not template:
        raise AssetError("template: empty")
    if len(template) > MAX_TEMPLATE:
        raise AssetError(f"template: longer than {MAX_TEMPLATE} characters")
    if not template.isascii():
        raise AssetError("template: not ASCII")
    if "\0" in template or "\r" in template:
        raise AssetError("template: a NUL or a carriage return")
    if not template.endswith("\n"):
        raise AssetError("template: no final newline")
    if template.count(PLACEHOLDER) != 1:
        raise AssetError(f"template: {PLACEHOLDER} appears {template.count(PLACEHOLDER)} times, not once")
    unknown = sorted(set(ANY_PLACEHOLDER.findall(template)) - {PLACEHOLDER})
    if unknown:
        raise AssetError(f"template: unknown placeholders {unknown}")
    literal = ANY_VERSION.findall(template)
    if literal:
        raise AssetError(f"template: a version is written out ({literal[0]}); the file name carries it")
    lines = template.split("\n")
    code = [line for line in lines if line.strip() and not line.lstrip().startswith("#")]
    if not code or code[0] != "EAPI=8":
        raise AssetError("template: its first statement is not EAPI=8")
    if sum(1 for line in lines if re.match(r"\s*EAPI=", line)) != 1:
        raise AssetError("template: more than one EAPI= line")
    inherits = [line for line in lines if re.match(r"\s*inherit\b", line)]
    if len(inherits) != 1 or "cmake" not in _without_inline_comment(inherits[0]).split()[1:]:
        raise AssetError(f"template: {len(inherits)} inherit lines, or none that inherits cmake")
    check_other_assignments(template)
    for name, want in REQUIRED.items():
        count = len(want.splitlines())
        found = ["\n".join(lines[i:i + count]) for i, line in enumerate(lines) if re.match(rf"\s*{name}=", line)]
        if found != [want]:
            raise AssetError(f"template: {name} must appear once as {want!r}, found {found}")


def render(template: str, version: str) -> str:
    """The template with its one placeholder filled in with the release's tag."""
    check_version(version)
    check_template(template)
    text = template.replace(PLACEHOLDER, "v" + version)
    if ANY_PLACEHOLDER.search(text):
        raise AssetError("ebuild: a placeholder is left")
    return text


def make_ebuild(version: str, out_dir: Path, template: Path = TEMPLATE) -> Path:
    name = ebuild_name(version)
    if not template.is_file():
        raise AssetError(f"{template}: no template")
    try:
        source = template.read_bytes().decode("ascii")
    except UnicodeDecodeError as error:
        raise AssetError("template: not ASCII") from error
    text = render(source, version)

    out = out_dir / name
    if out.is_symlink() or (out.exists() and not out.is_file()):
        raise AssetError(f"{out}: in the way, and not a plain file")
    out_dir.mkdir(parents=True, exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix=f".{name}.", dir=out_dir)
    try:
        with os.fdopen(fd, "w", encoding="ascii", newline="\n") as f:
            f.write(text)
        os.chmod(tmp, 0o644)
        os.replace(tmp, out)
    except BaseException:
        Path(tmp).unlink(missing_ok=True)
        raise
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    which = ap.add_mutually_exclusive_group(required=True)
    which.add_argument("--tag", help="the release tag, vYYYY.MM.N or vYYYY.MM.DD.R")
    which.add_argument("--version", help="the release's version, YYYY.MM.N or YYYY.MM.DD.R (the tag without its v)")
    ap.add_argument("--out-dir", type=Path, required=True, help="where xenogears-pc-<version>.ebuild is written")
    ap.add_argument("--template", type=Path, default=TEMPLATE,
                    help="the template (default: xenogears-pc.ebuild.in beside this)")
    args = ap.parse_args()
    try:
        version = version_from_tag(args.tag) if args.tag is not None else check_version(args.version)
        print(make_ebuild(version, args.out_dir, args.template))
    except (AssetError, OSError) as error:
        print(f"gentoo_assets: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
