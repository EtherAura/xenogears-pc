#!/usr/bin/env python3
"""Name the frames of an Android crash report, and keep a release's symbols for that (xg-wm72t, xg-akvhb).

    python tools/android_symbolize.py name REPORT [--symbols DIR ...]
    python tools/android_symbolize.py keep --apk APK --libs DIR --into DIR
    python tools/android_symbolize.py prune DIR --keep N

The report the app shows after a crash (port/android/.../CrashReport.java), or Android's own
tombstone text, gives each frame of the crashing thread as its library, its address in that
library and, when available, the library's build ID:

    #07 pc 0000000000a1b2c4  /data/app/~~.../lib/arm64/libxenogears-us.so (BuildId: dd1d20...)

The APK's libraries are stripped and export one name each, so a frame in the game's code is a bare
address. `name` prints the report (REPORT, or - for stdin) with each frame it can name followed by
its function, file and line (an inlined call's too), from the library with that build ID found under
the --symbols folders, the folders in $XG_ANDROID_SYMBOLS (separated by the path separator) and
this checkout's build/android/jniLibs (a test build's). For an app frame, `name` says if the report
omits the build ID or no symbols match it. System frames get no such notice.

`keep` is a release's step (packaging/build-android-release.sh): for each library in the APK, the
unstripped library with the same build ID from --libs (searched through) goes to --into as a debug
file (llvm-objcopy --only-keep-debug, debug sections compressed with zstd; about 12 MB for a game
library), listed in --into/build-ids.txt. A library of the APK with no unstripped twin is an error.
For the same build ID, both commands prefer debug information with line numbers, then a regular
symbol table, keeping the first file found in a tie.

`prune` removes all but the newest N versions, comparing each part numerically. It considers
only folders directly under DIR named YYYY.MM.N or YYYY.MM.DD.R that contain build-ids.txt.
--keep 0 removes all such folders. Negative counts are refused.

The LLVM tools (llvm-symbolizer, llvm-objcopy) are the newest NDK's under $ANDROID_HOME
(default ~/Android/sdk), or those in $XG_LLVM_BIN, or on PATH.
"""
import argparse
import io
import os
import re
import shutil
import struct
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOCAL_BUILD = ROOT / "build/android/jniLibs"
INDEX = "build-ids.txt"
VERSION = re.compile(r"[0-9]{4}\.[0-9]{2}(?:\.[0-9]{1,3}){1,2}")  # as in crash_symbols.py
APP_PATH = "/io.github.etheraura.xgport"  # the app's install folder, a test build's (.suffix) too
FRAME = re.compile(r"^(?P<indent>\s*)#\d+ pc (?P<pc>[0-9a-fA-F]+)\s+(?P<path>\S+)"
                   r"(?:.*\(BuildId: (?P<id>[0-9a-fA-F]+)\)"
                   r"|(?: \(offset 0x[0-9a-fA-F]+\))?(?: \(.*\+\d+\))?)\s*$")
NT_GNU_BUILD_ID = 3
SHT_PROGBITS = 1
SHT_SYMTAB = 2
SHT_STRTAB = 3
SHT_NOTE = 7
SHT_NOBITS = 8
PT_NOTE = 4
TIMEOUT = 600


# ---- build IDs -----------------------------------------------------------------------------------

def _notes(data: bytes):
    """(type, name, desc) of each note in a note section's bytes."""
    at = 0
    while at + 12 <= len(data):
        namesz, descsz, kind = struct.unpack_from("<III", data, at)
        at += 12
        name = data[at:at + namesz]
        at += (namesz + 3) & ~3
        desc = data[at:at + descsz]
        if len(name) != namesz or len(desc) != descsz:
            return
        at += (descsz + 3) & ~3
        yield kind, name, desc


def _symbol_rank(f, sections, shstrndx, file_size) -> int:
    """Source lines and functions, function names alone, or a stripped fallback."""
    if not 0 < shstrndx < len(sections):
        return 0
    _, kind, names_offset, names_size, _ = sections[shstrndx]
    if kind != SHT_STRTAB or names_offset + names_size > file_size:
        return 0
    info = lines = symbols = False
    for name, kind, offset, size, entsize in sections:
        # --only-keep-debug leaves the code as SHT_NOBITS, with no bytes in the file.
        if kind == SHT_NOBITS or not size:
            continue
        if offset + size > file_size or name >= names_size:
            return 0
        if kind == SHT_SYMTAB:
            # The first Elf64_Sym is always empty. Dynamic exports alone don't name hidden functions.
            symbols = entsize == 24 and size > entsize and size % entsize == 0
        elif kind == SHT_PROGBITS and not (info and lines):
            # Standard compression keeps the section names. Older compression uses .zdebug_*.
            f.seek(names_offset + name)
            label = f.read(min(names_size - name, len(b".zdebug_info\0")))
            info |= label.startswith((b".debug_info\0", b".zdebug_info\0"))
            lines |= label.startswith((b".debug_line\0", b".zdebug_line\0"))
    return 2 if info and lines else int(symbols)


def _elf_info(f) -> tuple[str | None, int]:
    """GNU build ID and symbol rank from the same ELF headers."""
    f.seek(0)
    head = f.read(64)
    if len(head) < 64 or head[:4] != b"\x7fELF" or head[4] != 2 or head[5] != 1:
        return None, 0
    file_size = f.seek(0, os.SEEK_END)
    phoff, shoff = struct.unpack_from("<QQ", head, 0x20)
    phentsize, phnum, shentsize, shnum, shstrndx = struct.unpack_from("<HHHHH", head, 0x36)
    spans = []
    rank = 0
    # LLVM rejects a short header table even if the build ID is still readable.
    if shnum and shentsize >= 64:
        table_size = shnum * shentsize
        if shoff + table_size > file_size:
            return None, 0
        f.seek(shoff)
        table = f.read(table_size)
        if len(table) != table_size:
            return None, 0
        # sh_name, sh_type, sh_offset, sh_size, sh_entsize
        sections = [struct.unpack_from("<II16xQQ16xQ", table, off) for off in range(0, table_size, shentsize)]
        spans = [(offset, size) for _, kind, offset, size, _ in sections if kind == SHT_NOTE]
        rank = _symbol_rank(f, sections, shstrndx, file_size)
    elif phnum and phentsize >= 56:
        table_size = phnum * phentsize
        if phoff + table_size > file_size:
            return None, 0
        f.seek(phoff)
        table = f.read(table_size)
        if len(table) != table_size:
            return None, 0
        for off in range(0, table_size, phentsize):
            if struct.unpack_from("<I", table, off)[0] == PT_NOTE:
                spans.append(struct.unpack_from("<QQ", table, off + 8)[0:1] + struct.unpack_from("<Q", table, off + 0x20))
    for offset, size in spans:
        if size > 1 << 20 or offset > file_size:
            continue
        f.seek(offset)
        for kind, name, desc in _notes(f.read(size)):
            if kind == NT_GNU_BUILD_ID and name.rstrip(b"\0") == b"GNU" and desc:
                return desc.hex(), rank
    return None, 0


def build_id(f) -> str | None:
    """The GNU build ID of a 64-bit little-endian ELF file (a binary file object), or None."""
    return _elf_info(f)[0]


def _file_info(path: Path) -> tuple[str | None, int]:
    try:
        with open(path, "rb") as f:
            return _elf_info(f)
    except OSError:
        return None, 0


def file_build_id(path: Path) -> str | None:
    return _file_info(path)[0]


def index(folders) -> dict[str, Path]:
    """Build ID -> the first ELF file with the best symbols for that ID."""
    found: dict[str, Path] = {}
    ranks: dict[str, int] = {}
    for folder in folders:
        folder = Path(folder)
        if not folder.is_dir():
            continue
        for path in sorted(folder.rglob("*")):
            if path.is_file() and (path.suffix in (".so", ".debug")):
                bid, rank = _file_info(path)
                if bid and rank > ranks.get(bid, -1):
                    found[bid] = path
                    ranks[bid] = rank
    return found


# ---- the LLVM tools ------------------------------------------------------------------------------

def _version_key(path: Path):
    return [int(p) if p.isdigit() else -1 for p in re.split(r"[.\-]", path.name)]


def llvm_tool(name: str) -> str:
    candidates = []
    if os.environ.get("XG_LLVM_BIN"):
        candidates.append(Path(os.environ["XG_LLVM_BIN"]) / name)
    sdk = Path(os.environ.get("ANDROID_HOME") or Path.home() / "Android/sdk")
    for ndk in sorted((sdk / "ndk").glob("*"), key=_version_key, reverse=True):
        candidates.append(ndk / "toolchains/llvm/prebuilt/linux-x86_64/bin" / name)
    for candidate in candidates:
        if candidate.is_file() and os.access(candidate, os.X_OK):
            return str(candidate)
    found = shutil.which(name)
    if found:
        return found
    sys.exit(f"android_symbolize.py: no {name} (the NDK's under $ANDROID_HOME, $XG_LLVM_BIN, or on PATH)")


# ---- name ----------------------------------------------------------------------------------------

class SymbolizerError(RuntimeError):
    """llvm-symbolizer could not process an object."""


def symbolize(tool: str, obj: Path, addresses: list[int]) -> list[list[tuple[str, str]]]:
    """For each address, its (function, file:line) frames, the innermost (inlined) first."""
    name = Path(tool).name
    try:
        proc = subprocess.run([tool, f"--obj={obj}", "--inlines", "--demangle"],
                              input="".join(f"0x{a:x}\n" for a in addresses), capture_output=True, text=True,
                              timeout=TIMEOUT)
    except subprocess.TimeoutExpired as e:
        raise SymbolizerError(f"{name} timed out after {e.timeout} seconds on {obj}") from e
    except OSError as e:
        raise SymbolizerError(f"cannot run {name} on {obj}: {e.strerror or e}") from e
    if proc.returncode != 0:
        reason = " ".join(proc.stderr.strip().splitlines())[-300:] or f"exit status {proc.returncode}"
        raise SymbolizerError(f"{name} failed on {obj}: {reason}")
    blocks = [b for b in proc.stdout.split("\n\n") if b.strip()]
    out = []
    for block in blocks[:len(addresses)]:
        lines = [line for line in block.splitlines() if line.strip()]
        out.append([(lines[i], lines[i + 1] if i + 1 < len(lines) else "??") for i in range(0, len(lines), 2)])
    out += [[] for _ in range(len(addresses) - len(out))]
    return out


def where(location: str) -> str:
    """"file:line:column" -> "file:line"; "??:0:0" -> ""."""
    parts = location.rsplit(":", 2)
    if len(parts) == 3 and parts[1].isdigit():
        location = f"{parts[0]}:{parts[1]}"
    return "" if location.startswith("??") else location


def name_report(text: str, folders) -> str:
    lines = text.splitlines(keepends=True)
    frames = []
    after: dict[int, list[str]] = {}
    for i, line in enumerate(lines):
        m = FRAME.match(line)
        if not m:
            continue
        if m["id"]:
            frames.append((i, m))
        elif APP_PATH in m["path"]:
            pad = m["indent"] + "      "
            lib = Path(m["path"]).name
            after[i] = [f"{pad}(the report gives no build ID for {lib}, so this frame cannot be named)"]
    known = index(folders) if frames else {}
    wanted: dict[str, list[int]] = {}
    for _, m in frames:
        bid = m["id"].lower()
        if bid in known:
            wanted.setdefault(bid, []).append(int(m["pc"], 16))
    tool = llvm_tool("llvm-symbolizer") if wanted else ""
    named: dict[tuple[str, int], list[tuple[str, str]]] = {}
    for bid, addresses in wanted.items():
        unique = sorted(set(addresses))
        for address, result in zip(unique, symbolize(tool, known[bid], unique)):
            named[(bid, address)] = result
    for i, m in frames:
        bid, pad = m["id"].lower(), m["indent"] + "      "
        result = named.get((bid, int(m["pc"], 16)))
        if result is None:
            if APP_PATH in m["path"]:
                after[i] = [f"{pad}(no symbols for this build of {Path(m['path']).name})"]
            continue
        notes = []
        for depth, (function, location) in enumerate(result):
            if function == "??" and not where(location):
                continue
            place = where(location)
            inlined = " (inlined)" if depth < len(result) - 1 else ""
            notes.append(f"{pad}{function}{inlined}" + (f"  {place}" if place else ""))
        after[i] = notes or [f"{pad}(no name at this address)"]
    for i, notes in after.items():
        line = lines[i].rstrip("\r\n")
        ending = lines[i][len(line):]
        lines[i] = (ending or "\n").join([line, *notes]) + ending
    return "".join(lines)


# ---- keep ----------------------------------------------------------------------------------------

def keep(apk: Path, libs: Path, into: Path) -> int:
    from contextlib import ExitStack
    from tempfile import TemporaryDirectory

    known = index([libs])
    into.mkdir(parents=True, exist_ok=True)
    objcopy = llvm_tool("llvm-objcopy")
    kept, missing = [], []
    # Let objcopy create the files with its usual permissions. Neither staged files
    # nor backups have a suffix that index() would find after an interrupted run.
    with TemporaryDirectory(dir=into, prefix=".keep-") as staging:
        with zipfile.ZipFile(apk) as z:
            for i, entry in enumerate(sorted(z.namelist())):
                parts = entry.split("/")
                if len(parts) != 3 or parts[0] != "lib" or not parts[2].endswith(".so"):
                    continue
                abi, name = parts[1], parts[2]
                bid = build_id(io.BytesIO(z.read(entry)))
                if bid is None:
                    missing.append(f"{entry}: no build ID")
                    continue
                source = known.get(bid)
                if source is None:
                    missing.append(f"{entry}: no library with build ID {bid} under {libs}")
                    continue
                out = into / abi / f"{name}.debug"
                staged = Path(staging) / f"{i}.new"
                subprocess.run([objcopy, "--only-keep-debug", "--compress-debug-sections=zstd", str(source), str(staged)],
                               check=True, timeout=TIMEOUT)
                if file_build_id(staged) != bid:
                    missing.append(f"{entry}: {out.name} lost its build ID")
                    continue
                kept.append((staged, out, f"{bid} {abi}/{out.name}\n"))
        if missing:
            for why in missing:
                print(f"android_symbolize.py: {why}", file=sys.stderr)
            return 1
        if not kept:
            print(f"android_symbolize.py: {apk} holds no library", file=sys.stderr)
            return 1

        # Undo each change in reverse order unless the index append also closes cleanly.
        with ExitStack() as undo:
            for staged, out, _ in kept:
                if not out.parent.exists():
                    out.parent.mkdir()
                    undo.callback(out.parent.rmdir)
                if out.is_file() or out.is_symlink():
                    backup = staged.with_suffix(".old")
                    out.replace(backup)
                    undo.callback(backup.replace, out)
                staged.replace(out)
                undo.callback(out.unlink)

            listing = into / INDEX
            existed = listing.exists()
            if not existed:
                undo.callback(listing.unlink, missing_ok=True)
            with open(listing, "a", encoding="utf-8") as f:
                if existed:
                    undo.callback(os.truncate, listing, listing.stat().st_size)
                f.writelines(line for _, _, line in kept)
            undo.pop_all()
    print(f"android_symbolize.py: symbols of {len(kept)} libraries kept in {into}")
    return 0


def prune(folder: Path, newest: int) -> list[Path]:
    if newest < 0:
        raise ValueError("newest must be zero or greater")
    releases = [p for p in folder.iterdir()
                if VERSION.fullmatch(p.name) and not p.is_symlink() and p.is_dir() and (p / INDEX).is_file()]
    releases.sort(key=_version_key, reverse=True)
    gone = releases[newest:]
    for path in gone:
        shutil.rmtree(path)
    return gone


# ---- main ----------------------------------------------------------------------------------------

def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("name", help="the report with its frames named")
    p.add_argument("report", help="the report's text file, or - for stdin")
    p.add_argument("--symbols", action="append", default=[], metavar="DIR", help="a folder of symbols (repeatable)")
    p = sub.add_parser("keep", help="a release's step: the APK's libraries' symbols")
    p.add_argument("--apk", required=True, type=Path)
    p.add_argument("--libs", required=True, type=Path, help="the unstripped libraries (searched through)")
    p.add_argument("--into", required=True, type=Path)
    p = sub.add_parser("prune", help="keep the newest N releases' symbols")
    p.add_argument("folder", type=Path)
    p.add_argument("--keep", required=True, type=int, metavar="N",
                   help="how many of the newest versions to keep. 0 removes all indexed versions. "
                        "Negative counts are refused.")
    args = parser.parse_args(argv)

    if args.command == "name":
        try:
            text = (sys.stdin.read() if args.report == "-" else
                    Path(args.report).read_text(encoding="utf-8", errors="replace"))
        except OSError as e:
            print(f"android_symbolize.py: {args.report}: {e.strerror or e}", file=sys.stderr)
            return 1
        env = [p for p in os.environ.get("XG_ANDROID_SYMBOLS", "").split(os.pathsep) if p]
        try:
            named = name_report(text, [*args.symbols, *env, LOCAL_BUILD])
        except SymbolizerError as e:
            print(f"android_symbolize.py: {e}", file=sys.stderr)
            return 1
        sys.stdout.write(named)
        return 0
    if args.command == "keep":
        return keep(args.apk, args.libs, args.into)
    if args.keep < 0:
        p.error("--keep must be zero or greater")
    if not args.folder.is_dir():
        return 0
    for path in prune(args.folder, args.keep):
        print(f"android_symbolize.py: removed {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
