#!/usr/bin/env python3
"""Name the calls in a desktop crash report, and keep a release's names for that (xg-ev49y).

    python tools/crash_symbols.py name REPORT --symbols DIR
    python tools/crash_symbols.py name REPORT --exe EXECUTABLE
    python tools/crash_symbols.py keep --version VERSION --into DIR [--linux EXECUTABLE] [--windows EXECUTABLE]
    python tools/crash_symbols.py prune DIR --keep N

last-crash.log (port/src/system/crashlog.h) ends with the calls that led to the crash, the innermost first, each as
its file and its address in that file:

    #00 pc 0000000000123456  xenogears (BuildId: dd1d20...)       Linux and FreeBSD
    #00 pc 000000000011cf50  xenogears.exe                        Windows, from the address it was loaded at

Only on 64-bit Linux can a development build name the game's own functions. On Windows and FreeBSD the game's
calls are bare even in a development build. `name --exe` names them from that build's executable.

The bug report form's text, which the game fills in (port/src/ui/reportform.h), has the same lines in short: one space
or none before them, addresses without their zeros, and a file's BuildId on the first of its calls only. It is named
as well.

A release's executable is stripped. `keep` (packaging/build_release.py) takes the names and addresses of the
functions from the executables before they are stripped, as one small file for each system,
DIR/VERSION/linux.txt.gz and DIR/VERSION/windows.txt.gz. `name` prints the report (REPORT, or - for stdin) with the
game's calls named, by those of the version and the system that the report states, or by an executable that still
has its names. The Android app's reports are tools/android_symbolize.py's.

`prune` keeps the newest N versions under DIR and removes the others; anything else in DIR is left alone.

A symbol table is read here, with no other program: a 64-bit ELF file's, or a Windows executable's.
"""
import argparse
import bisect
import gzip
import re
import shutil
import struct
import sys
import zlib
from pathlib import Path

GAME = {"xenogears", "xenogears.exe", "xenogears-enhanced", "xenogears-enhanced.exe"}
FRAME = re.compile(r"^(?P<call>\s*#\d+ pc (?P<pc>[0-9a-fA-F]{1,16})\s+(?P<file>\S+))(?P<name> \([^()]*\+0x[0-9a-f]+\))?"
                   r"(?P<rest>(?: \(BuildId: (?P<id>[0-9a-fA-F]+)\))?\s*)$")
VERSION = r"[0-9]{4}\.[0-9]{2}(?:\.[0-9]{1,3}){1,2}"
RUNS = re.compile(rf"^\s+(?P<version>{VERSION}) \([a-z]+\), (?:US|JP), the \w+ engine, (?P<system>\w+)\s*$", re.M)
MARK = "xenogears: the game crashed: "
UNSIZED_LIMIT = 1 << 16


class SymbolError(Exception):
    pass


# ---- an executable's functions -------------------------------------------------------------------

def _text(data: bytes, at: int) -> str:
    return data[at:data.index(b"\0", at)].decode("utf-8", "replace")


def _extent(offset: int, section_size: int) -> int:
    """How far an unsized function can reach from its offset in the section."""
    return min(section_size - offset, UNSIZED_LIMIT) if 0 <= offset < section_size else 0


def _elf(data: bytes) -> tuple[str, list[tuple[int, int, str]]]:
    if data[4] != 2 or data[5] != 1:
        raise SymbolError("not a 64-bit little-endian file")
    shoff, = struct.unpack_from("<Q", data, 0x28)
    shentsize, shnum = struct.unpack_from("<HH", data, 0x3A)
    sections = [struct.unpack_from("<IIQQQQIIQQ", data, shoff + i * shentsize) for i in range(shnum)]
    build_id, functions = "", []
    for _, kind, _, _, offset, size, link, *_ in sections:
        if kind == 7:  # notes
            at = offset
            while at + 12 <= offset + size:
                namesz, descsz, note = struct.unpack_from("<III", data, at)
                value = at + 12 + (namesz + 3 & ~3)
                if note == 3 and data[at + 12:at + 12 + namesz] == b"GNU\0":
                    build_id = data[value:value + descsz].hex()
                at = value + (descsz + 3 & ~3)
        elif kind == 2:  # .symtab
            names = sections[link][4]
            for at in range(offset, offset + size, 24):
                name, info, _, section, value, length = struct.unpack_from("<IBBHQQ", data, at)
                if info & 15 != 2 or not value:
                    continue
                if not length:
                    if not 0 < section < min(shnum, 0xFF00):  # undefined, missing or reserved
                        continue
                    _, _, _, base, _, section_size, *_ = sections[section]
                    length = _extent(value - base, section_size)
                if length:
                    functions.append((value, length, _text(data, names + name)))
    return build_id, functions


def _pe(data: bytes) -> tuple[str, list[tuple[int, int, str]]]:
    head, = struct.unpack_from("<I", data, 0x3C)
    if data[head:head + 4] != b"PE\0\0":
        raise SymbolError("not a Windows executable")
    sections, _, table, count, optional = struct.unpack_from("<HIIIH", data, head + 6)
    first = head + 24 + optional
    ranges = [struct.unpack_from("<II", data, first + i * 40 + 8) for i in range(sections)]
    functions, names, i = [], table + count * 18, 0
    while table and i < count:
        raw, value, section, kind, _, extra = struct.unpack_from("<8sIhHBB", data, table + i * 18)
        i += 1 + extra
        if kind >> 4 == 2 and 0 < section <= sections:
            size, base = ranges[section - 1]  # VirtualSize and VirtualAddress
            length = _extent(value, size)
            if not length:
                continue
            if raw[:4] == b"\0\0\0\0":
                name = _text(data, names + struct.unpack_from("<I", raw, 4)[0])
            else:
                name = raw.rstrip(b"\0").decode("utf-8", "replace")
            functions.append((base + value, length, name))
    return "", functions


def functions(path: Path) -> tuple[str, list[tuple[int, int, str]]]:
    """An executable's build ID ("" without one) and its sorted (address, extent, name) tuples."""
    data = path.read_bytes()
    try:
        build_id, found = _elf(data) if data[:4] == b"\x7fELF" else _pe(data)
    except (struct.error, ValueError, IndexError) as error:
        raise SymbolError(f"{path}: {error}") from None
    except SymbolError as error:
        raise SymbolError(f"{path}: {error}") from None
    if not found:
        raise SymbolError(f"{path}: it has no names (stripped?)")
    return build_id, sorted(set(found))


# ---- keep and prune ------------------------------------------------------------------------------

def write(path: Path, build_id: str, found: list[tuple[int, int, str]]) -> None:
    lines = [f"build-id {build_id or '-'}\n", *(f"{at:x} {size:x} {name}\n" for at, size, name in found)]
    staged = path.with_name(path.name + ".new")
    with staged.open("wb") as raw, gzip.GzipFile("", "wb", mtime=0, fileobj=raw) as packed:
        packed.write("".join(lines).encode())
    staged.replace(path)


def read(path: Path) -> tuple[str, list[tuple[int, int, str]]]:
    try:
        with gzip.open(path, "rt", encoding="utf-8") as lines:
            header = re.fullmatch(r"build-id (-|[0-9a-fA-F]+)\n", next(lines, ""))
            if not header:
                raise ValueError("missing or invalid build ID header")
            build_id = header[1]
            found = []
            for number, line in enumerate(lines, 2):
                row = re.fullmatch(r"([0-9a-fA-F]+) ([0-9a-fA-F]+) (.*)", line.rstrip("\n"))
                if not row:
                    raise ValueError(f"invalid function on line {number}")
                at, size, name = row.groups()
                found.append((int(at, 16), int(size, 16), name))
            if not found:
                raise ValueError("no functions")
    except (gzip.BadGzipFile, EOFError, zlib.error, ValueError) as error:
        raise SymbolError(f"{path}: {str(error) or 'damaged symbol file'}") from None
    return "" if build_id == "-" else build_id, found


def keep(version: str, into: Path, executables: dict[str, Path]) -> list[str]:
    version = version.removeprefix("v")
    if not re.fullmatch(VERSION, version):
        raise SymbolError(f"{version!r} is not a release's version")
    read_ = {system: functions(path) for system, path in executables.items()}  # all of them, before the first is written
    folder = into / version
    folder.mkdir(parents=True, exist_ok=True)
    for system, (build_id, found) in read_.items():
        write(folder / f"{system}.txt.gz", build_id, found)
    return [f"{len(found)} functions of {system}" for system, (_, found) in read_.items()]


def prune(folder: Path, newest: int) -> list[Path]:
    versions = sorted((path for path in folder.iterdir() if path.is_dir() and re.fullmatch(VERSION, path.name)),
                      key=lambda path: [int(n) for n in path.name.split(".")], reverse=True)
    for path in versions[max(newest, 0):]:
        shutil.rmtree(path)
    return versions[max(newest, 0):]


# ---- name ----------------------------------------------------------------------------------------

def named(found: list[tuple[int, int, str]], address: int) -> str:
    """"name+0x12", or "" when no function is there."""
    i = bisect.bisect_right(found, (address, 1 << 64, "")) - 1
    if i < 0:
        return ""
    at, size, name = found[i]
    # Older maps record zero for an unsized function and have no section bounds.
    return f"{name}+0x{address - at:x}" if address < at + (size or UNSIZED_LIMIT) else ""


def name_report(text: str, symbols: Path | None, exe: Path | None) -> str:
    """The report with the game's calls named. If they cannot be named, a line after the report says why."""
    crash = text.rfind(MARK)
    runs = RUNS.search(text, max(crash, 0))
    why, build_id, found = "", "", []
    if exe is not None:
        build_id, found = functions(exe)
    elif runs is None:
        why = "the report states no release (use --exe with this build's executable if it still has its names)"
    else:
        path = symbols / runs["version"] / f"{runs['system'].lower()}.txt.gz"
        if path.is_file():
            build_id, found = read(path)
        else:
            why = f"no names were kept for {runs['version']} on {runs['system']} ({path})"
    out, ids = [], {}  # ids: each file's, from the first of its calls that has one on
    for line in text.splitlines(keepends=True):
        call = FRAME.match(line)
        if call and call["id"]:
            ids[call["file"]] = call["id"].lower()
        if not why and call and call["file"] in GAME and not call["name"]:
            report_id = ids.get(call["file"], "")
            if report_id == build_id:
                name = named(found, int(call["pc"], 16))
                if name:
                    line = f"{call['call']} ({name}){call['rest']}"
            elif not report_id:
                why = "the report has no build ID for the game"
            elif not build_id:
                why = "these names have no build ID"
            else:
                why = f"another build than the one with these names ({build_id})"
        out.append(line)
    if why:
        out.append(f"{'' if not out or out[-1].endswith(chr(10)) else chr(10)}crash_symbols.py: {why}\n")
    return "".join(out)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("name", help="the report with the game's calls named")
    p.add_argument("report", help="last-crash.log, or - for stdin")
    p.add_argument("--symbols", type=Path, metavar="DIR", help="the folder with the releases' names")
    p.add_argument("--exe", type=Path, metavar="EXECUTABLE", help="an executable that is not stripped, instead")
    p = sub.add_parser("keep", help="a release's step: the names of its executables' functions")
    p.add_argument("--version", required=True)
    p.add_argument("--into", required=True, type=Path, metavar="DIR")
    p.add_argument("--linux", type=Path, metavar="EXECUTABLE")
    p.add_argument("--windows", type=Path, metavar="EXECUTABLE")
    p = sub.add_parser("prune", help="remove all but the newest N versions' names")
    p.add_argument("folder", type=Path)
    p.add_argument("--keep", required=True, type=int, metavar="N")
    args = parser.parse_args(argv)
    try:
        if args.command == "name":
            if (args.symbols is None) == (args.exe is None):
                parser.error("name takes --symbols or --exe")
            text = (sys.stdin.read() if args.report == "-"
                    else Path(args.report).read_text(encoding="utf-8", errors="replace"))
            sys.stdout.write(name_report(text, args.symbols, args.exe))
        elif args.command == "keep":
            executables = {system: path for system in ("linux", "windows") if (path := getattr(args, system))}
            if not executables:
                parser.error("keep takes --linux, --windows or both")
            print(f"crash_symbols.py: kept {', '.join(keep(args.version, args.into, executables))} in {args.into}")
        elif args.folder.is_dir():
            for path in prune(args.folder, args.keep):
                print(f"crash_symbols.py: removed {path}")
    except (OSError, EOFError, SymbolError) as error:
        print(f"crash_symbols.py: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
