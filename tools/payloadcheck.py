#!/usr/bin/env python3
"""Check that the PC port's executable carries no retail module data.

    python tools/payloadcheck.py [--build build/pc/release]
    python tools/payloadcheck.py --exe OLD/xenogears [--build DIR] [--ver us]
    python tools/payloadcheck.py --build DIR --measure   # also list src/'s own data by file

The game modules' data comes from the player's disc at startup
(port/src/system/gamedata.c). This proves it: every run of at least --min (16)
bytes of a retail module image (disc/<ver>/main.exe and *.bin, the images as
the game loads them, from tools/extract.py) that also appears in the linked
executable is found and attributed to the build object it comes from (by the
executable's symbol at that place, else by the objects that hold its bytes):

  generated   tools/pc_link.py's module data (gen/<module>.c): payload, fails
  src         game C in src/ that holds its own initialised data (decompiled
              tables and strings as C initialisers): the module link zeroes
              those bytes and the disc fills them (tools/pc_srcdata.py), so
              any left fail, unless tools/payload_allow.txt allows them
  port        the port's own code (port/src, third_party): fails unless
              tools/payload_allow.txt allows it, with a reason and a byte budget
  other       bytes no object explains: fails, unless a "bytes:<hex>" entry of
              tools/payload_allow.txt holds them (toolchain runtimes linked into
              the image without objects of ours, as the NDK's libunwind)

The reviewed Battling menu label counts as allowed where the audit attributes
all 18 bytes to port/src/ui/l10n.cpp or the parts' shared catalog. Any other matched bytes use the usual rules.

Link-time optimisation merges the platform layer's constants (vector lanes,
bounds) into one pool, where two objects' constants can stand side by side
and no object holds a window across them. Bytes left unexplained that way
(and held by no "bytes:<hex>" entry) go to the object whose own mergeable
constant section (.rodata.cst4/8/16/32; the platform layer's objects are fat,
port/CMakeLists.txt XG_LTO) holds the aligned constant they lie in.

A 16-byte window counts only when it carries information: at least 4 distinct
byte values and at least 4 non-zero bytes. Windows of zeros with a few small
numbers, or of a few repeated values, turn up in any executable by
coincidence (ELF headers, symbol and relocation tables, 0/1/-1 fills). Zero
bytes at a run's ends are padding: a run must keep --min bytes without them.

--exe checks another executable (an old build, a Windows .exe) with --build's
objects for attribution. A PE image needs its .map and .payload.json sidecars
(the Windows CMake link creates them); copies need those sidecars too.
--record-map EXE records the executable/map hashes after a Windows link, and
fails for an executable that Windows would not start (its section table):
one line starting with 'payload:' says why, and no .payload.json is left, an
earlier link's included. A DLL is held to the same.
PE-only allowance entries have individual budgets and require their exact
source/symbol pattern; they never borrow another symbol's budget. Use
--sdl3 --dist --ver REGION --exe SDL3.dll with the MinGW SDL3 build directory
to check the DLL using its own sealed map, with exact PE library allowances.
An ELF build with static glslang can also carry a sealed link map. Only exact
read-only archive slices, matched by location, member and section fingerprint,
may use its ELF-only allowances. The seal also covers the installed strip.

An executable with both engines (port/CMakeLists.txt -DXG_ENGINE=both: what is
handed out) is two games in one image. --build is its build folder; each
engine's half of the image (where the executable's link map puts that engine's
part, engine-<name>.o) is attributed with that engine's own objects (the build's
for the Original, its enhanced/ for the Enhanced) and counted against the
allowances on its own, as that engine's own executable would be. The shaders and
the interface's catalogs, which the engines share (the xg_shared_data target's
objects, port/src/shared, linked once outside every part), are counted on their
own too, with those objects. A run in none of these (the main that picks, the C
runtime) has no object of ours. A Windows image's parts are placed down to their
objects by the parts' own link maps (engine-<name>.o.map beside each part, bound
to the image by the same sidecar).

With both releases as well (-DXG_BOTH_RELEASES=ON, a CMake true value) the image has four parts: the US
release's two as above and the Japanese release's, engine-original.o from the build's jp/ and
engine-enhanced.o from its jp-enhanced/ (tools/engine_part.py is_part), each attributed with its own build's
objects and named in the report with its release. Both releases' module images (disc/us and disc/jp) are
looked for.

A build to hand out (port/CMakeLists.txt, -DXG_DIST=ON: release packages, the
Android APK) is also checked for the folders of the machine that made it: its
build folder, its repository and the builder's home, as bytes and as UTF-16.
Any left in the executable fail, each printed as a "build path" line. --dist
fails a build that was not configured that way (what a release script passes).
Prints one summary line starting with 'payload';
exit status 1 when anything fails, 2 on a usage error.
"""

from __future__ import annotations

import argparse
import bisect
from collections.abc import Iterator
import fnmatch
from itertools import groupby
import re
import struct
import subprocess
import sys
from pathlib import Path
import engine_part
import payload_elf
import payload_pe

ROOT = Path(__file__).resolve().parent.parent
ALLOW = ROOT / "tools" / "payload_allow.txt"
MIN_INFORMATIVE_BYTES = 4
BATTLING_LABEL = b"PLAYER1 VS PLAYER2"
# The menu's catalogs: l10n.cpp's own, or in an executable of parts the one copy they share.
SHARED_CATALOG = ("port", "port/src/shared/l10n_shared.cpp")
BATTLING_SOURCES = (("port", "port/src/ui/l10n.cpp"), SHARED_CATALOG)

# FreeBSD strips the symbols from .rodata. The first 16 hex digits and the
# first few literal lengths tie with unrelated port objects on every window.
# Use the full QR alphabet or zstd LL_base to break just those ties. The
# winning object still pays for the entire run under its normal allowance.
# (usual winner, table owner, complete table, offset and length of the run)
FREEBSD_TABLES = (
    ("port/src/system/openurl.c", "port/third_party/qrcodegen/qrcodegen.c",
     b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:\0", 0, 16),
    ("port/src/gpu/present.c", "port/third_party/libchdr/deps/zstd-1.6.0/zstddeclib.c",
     struct.pack("<36I", *range(17), 18, 20, 22, 24, 28, 32, 40, 48, 64,
                 128, 256, 512, 1024, 2048, 4096, 8192, 16384, 32768, 65536), 4, 53),
)


def build_version(build: Path) -> str | None:
    cache = build / "CMakeCache.txt"
    if cache.exists():
        m = re.search(r"^XG_VERSION:\w+=(\w+)", cache.read_text(errors="replace"), re.M)
        if m:
            return m.group(1).lower()
    return None


def cache_value(build: Path, name: str) -> str | None:
    cache = build / "CMakeCache.txt"
    if cache.exists():
        m = re.search(rf"^{re.escape(name)}:\w+=(.*)$", cache.read_text(errors="replace"), re.M)
        if m:
            return m.group(1).strip()
    return None


def dist_build(build: Path) -> bool:
    """A build to hand out (port/CMakeLists.txt, -DXG_DIST=ON)."""
    return (cache_value(build, "XG_DIST") or "").upper() in ("ON", "1", "TRUE", "YES", "Y")


def cmake_flag_enabled(value: str) -> bool:
    """A cache value as a variable in a CMake if() condition (tools/check_deb_package.py's rules)."""
    if value == "NOTFOUND" or value.endswith("-NOTFOUND"):
        return False
    return not (value.isascii() and value.upper() in {"", "0", "OFF", "NO", "FALSE", "N", "IGNORE"})


# The parts of an executable with both engines: (part, release, its build's folder inside --build, engine).
# With both releases (port/CMakeLists.txt XG_BOTH_RELEASES) the Japanese release's two follow, from their builds
# inside this one (tools/engine_part.py JP_PART_DIRS, is_part).
US_PARTS = (("original", "us", "", "original"), ("enhanced", "us", "enhanced", "enhanced"))
JP_PARTS = (("original-jp", "jp", engine_part.JP_PART_DIRS[0], "original"),
            ("enhanced-jp", "jp", engine_part.JP_PART_DIRS[1], "enhanced"))
SHARED_TARGET = "xg_shared_data"  # the parts' one copy of what they share (port/CMakeLists.txt)
SHARED_LABEL = "shared data, outside the parts"
PART_SUFFIXES = tuple(".xg" + tag for tag in engine_part.TAGS)


def both_releases(build: Path) -> bool:
    """An executable of four parts: both engines (XG_ENGINE=both) of both releases (XG_BOTH_RELEASES)."""
    return cache_value(build, "XG_ENGINE") == "both" and cmake_flag_enabled(cache_value(build, "XG_BOTH_RELEASES") or "OFF")


def engine_parts(build: Path) -> list[tuple[str, str, Path, str]]:
    """(part, release, build folder, engine) of each part of an executable with both engines."""
    return [(part, release, build / sub if sub else build, engine)
            for part, release, sub, engine in US_PARTS + (JP_PARTS if both_releases(build) else ())]


def machine_paths(build: Path, home: Path | None = None) -> list[str]:
    """The folders of the machine that made the build, as it spells them and resolved: the
    build folder, the repository its cache names, this checkout, and the builder's home.
    A home shorter than /home/x is left out: "/root" or "/" turn up in any program."""
    folders: list[Path] = [build, ROOT]
    source = cache_value(build, "CMAKE_HOME_DIRECTORY")  # <repository>/port
    if source:
        folders.append(Path(source).parent)
    if home is None:
        try:
            home = Path.home()
        except (RuntimeError, KeyError):
            home = None
    if home is not None and len(str(home)) >= 7:
        folders.append(home)
    found: list[str] = []
    for folder in folders:
        for spelling in (str(folder), str(folder.resolve())):
            spelling = spelling.rstrip("/")
            if len(spelling) > 1 and spelling not in found:
                found.append(spelling)
    return sorted(found, key=len)


def path_leaks(data: bytes, paths: list[str]) -> list[tuple[str, int, str]]:
    """Where an executable names a folder of the machine that built it: (the whole string as it
    stands in the file, how many times, the folder it names). A place is counted once, under
    the shortest folder that matches there (the home before the repository inside it)."""
    places: dict[int, tuple[str, int]] = {}
    for path in paths:
        for width, needle in ((1, path.encode()), (2, path.encode("utf-16-le"))):
            at = data.find(needle)
            while at >= 0:
                places.setdefault(at, (path, width))
                at = data.find(needle, at + 1)
    texts: dict[str, list] = {}
    for at, (path, width) in sorted(places.items()):
        end = at
        while end + width <= len(data) and 0x20 <= data[end] < 0x7F and (width == 1 or data[end + 1] == 0):
            end += width
        text = data[at:end].decode("utf-16-le" if width == 2 else "ascii", errors="replace")
        entry = texts.setdefault(text, [0, path])
        entry[0] += 1
    return [(text, count, path) for text, (count, path) in texts.items()]


def retail_images(ver: str, complete: bool = False) -> dict[str, bytes]:
    """module -> its image as loaded (config/<ver>/disc.yaml's names, extracted under disc/<ver>/)."""
    out = {}
    for m in re.finditer(r"\{name:\s*(\w+),([^}]*)\}", (ROOT / "config" / ver / "disc.yaml").read_text()):
        name = m.group(1)
        path = ROOT / "disc" / ver / (f"{name}.exe" if "iso:" in m.group(2) else f"{name}.bin")
        if path.is_file():
            out[name] = path.read_bytes()
        if complete and not out.get(name):
            raise ValueError(f"missing or empty extracted module image: {ver}/{path.name}")
    return out


def informative(w: bytes) -> bool:
    return len(set(w)) >= MIN_INFORMATIVE_BYTES and len(w) - w.count(0) >= MIN_INFORMATIVE_BYTES


def windows(images: dict[str, bytes], n: int) -> set[bytes]:
    s: set[bytes] = set()
    for image in images.values():
        data = bytes(image)
        for i in range(len(data) - n + 1):
            w = data[i:i + n]
            if w not in s and informative(w):
                s.add(w)
    return s


def hits(data: bytes, wanted: set[bytes], n: int) -> list[int]:
    """Offsets of `data` where a wanted window starts."""
    data = bytes(data)
    return [i for i in range(len(data) - n + 1) if data[i:i + n] in wanted]


def runs(offsets: list[int], n: int) -> list[tuple[int, int]]:
    """Window starts merged into [start, end) byte runs (overlapping or adjacent windows join)."""
    out: list[tuple[int, int]] = []
    for o in offsets:
        if out and o <= out[-1][1]:
            out[-1] = (out[-1][0], max(out[-1][1], o + n))
        else:
            out.append((o, o + n))
    return out


POOL_SIZES = (32, 16, 8, 4)  # the constant sizes a merged pool holds, the largest (most telling) first


def constant_pools(blob: bytes, *, strings: bool = False) -> list[tuple[int, bytes]]:
    """(entry size, contents) of an ELF object's mergeable constant sections (SHF_MERGE without
    SHF_STRINGS, entries of POOL_SIZES bytes: .rodata.cst4/8/16/32), whose entries the linker may
    merge with other objects' into one pool. With strings=True, only the mergeable single-byte
    strings (SHF_MERGE and SHF_STRINGS), returning their section alignment in place of the
    entry size. Nothing for other files (COFF objects)."""
    if len(blob) < 52 or blob[:4] != b"\x7fELF" or blob[4] not in (1, 2) or blob[5] not in (1, 2):
        return []
    e = "<" if blob[5] == 1 else ">"
    if blob[4] == 2:
        if len(blob) < 64:
            return []
        offset, = struct.unpack_from(e + "Q", blob, 0x28)
        stride, count = struct.unpack_from(e + "HH", blob, 0x3A)
        layout, want = e + "IIQQQQIIQQ", 64
    else:
        offset, = struct.unpack_from(e + "I", blob, 0x20)
        stride, count = struct.unpack_from(e + "HH", blob, 0x2E)
        layout, want = e + "IIIIIIIIII", 40
    if stride != want or offset + stride * count > len(blob):
        return []
    out = []
    for index in range(1, count):
        _, kind, flags, _, start, size, _, _, align, entry = struct.unpack_from(layout, blob, offset + stride * index)
        if kind != 1 or start + size > len(blob):
            continue
        if strings:
            if flags & 0x32 != 0x32 or entry != 1 or not align:  # allocated, mergeable strings, not debug text
                continue
        elif flags & 0x30 != 0x10 or entry not in POOL_SIZES or size % entry:
            continue
        out.append((align if strings else entry, blob[start:start + size]))
    return out


def objects(build: Path) -> list[tuple[str, str, Path, str]]:
    """(category, source, object, CMake target) for every object linked into the executable.

    CMake keeps an object at <target>.dir/<source path>.o: absolute for game C
    outside port/ (src/...), relative to port/ otherwise (src/..., third_party/...),
    and gen/<module>.c for the generated files."""
    out = []
    root = str(ROOT).lstrip("/") + "/"
    for d in sorted((build / "CMakeFiles").glob("*.dir")):
        target = d.name[:-4]
        if not (target.startswith(("gen_", "game_")) or target in ("platform", "ui", SHARED_TARGET)):
            continue  # tests and tools: not in the executable
        for o in sorted(list(d.rglob("*.o")) + list(d.rglob("*.obj"))):
            src = re.sub(r"\.(o|obj)$", "", str(o.relative_to(d)))
            if target.startswith("gen_") or target == "game_generated":
                cat = "generated"
            elif src.startswith(root):
                src = src[len(root):]
                cat = "src" if src.startswith(("src/", "engine/src/")) else "port"
            else:
                src = src if src.startswith("gen/") else "port/" + src
                cat = "port"
            out.append((cat, src, o, target))
    return out


def sdl3_objects(build: Path) -> list[tuple[str, str, Path, str]]:
    directory = build / "CMakeFiles/SDL3-shared.dir"
    return [("library", f"library/SDL3/{obj.relative_to(directory)}", obj, "SDL3-shared")
            for obj in sorted([*directory.rglob("*.o"), *directory.rglob("*.obj")])]


def tool(name: str, exe: Path) -> str:
    """binutils for the executable's format (a MinGW one for a PE file when there is one)."""
    with exe.open("rb") as stream:
        magic = stream.read(2)
    if magic == b"MZ":
        for prefix in ("x86_64-w64-mingw32-",):
            if subprocess.run(["which", prefix + name], capture_output=True).returncode == 0:
                return prefix + name
    return name


def sections(exe: Path, objdump: str | None = None) -> list[tuple[int, int, int, str, bool]]:
    """(file offset, size, address, name, loaded) of the executable's sections with contents in the file."""
    out = []
    objdump = objdump or tool("objdump", exe)
    result = subprocess.run([objdump, "-h", str(exe)], capture_output=True, text=True)
    if result.returncode:
        raise ValueError(f"{objdump} -h failed for {exe} (exit {result.returncode})")
    for m in re.finditer(r"^\s*\d+\s+(\S+)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+[0-9a-f]+\s+([0-9a-f]+)[^\n]*\n\s*([^\n]*)",
                         result.stdout, re.M):
        flags = m.group(5)
        if "CONTENTS" in flags:
            out.append((int(m.group(4), 16), int(m.group(2), 16), int(m.group(3), 16), m.group(1), "ALLOC" in flags))
    return out


def symbols(path: Path, nm: str, tag: str = "") -> list[tuple[int, int, str, bool]]:
    """(address, size, name, GNU unique binding) of the sized symbols of an object or executable."""
    out = []
    p = subprocess.run([nm, "-S", "--defined-only", str(path)], capture_output=True, text=True)
    for line in p.stdout.splitlines():
        parts = line.split()
        if len(parts) == 4 and int(parts[1], 16) > 0:
            # engine_part.py gives each GNU unique symbol a part-specific name at the relocatable link.
            unique = parts[2] == "u"
            name = parts[3] + (f".xg{tag}" if tag and unique else "")
            out.append((int(parts[0], 16), int(parts[1], 16), name, unique))
    return sorted(out)


def tagged_definition(obj: Path, objdump: str, name: str, size: int, unique: bool, offset: int, run: bytes) -> bool:
    """Check the bytes at this definition, even if the linker discarded another definition of the same size."""
    if offset < 0 or offset + len(run) > size:
        return False
    # Only a GNU unique symbol had the part's suffix added. A local can already have that spelling.
    original = name.rsplit(".xg", 1)[0] if unique else name
    table = subprocess.run([objdump, "-t", str(obj)], capture_output=True, text=True)
    # Symbol table columns are value, binding, type, section, size, optional visibility and name.
    definitions = [fields for line in table.stdout.splitlines()
                   if len(fields := line.split()) >= 6 and fields[-1] == original and fields[2] == "O"
                   and (fields[1] == "u") == unique and int(fields[4], 16) == size]
    if table.returncode or len(definitions) != 1:
        return False
    value, _, _, section, *_ = definitions[0]
    matches = [(pos, length) for pos, length, _, key, loaded in sections(obj, objdump) if loaded and section == key]
    if len(matches) != 1:
        return False
    pos, length = matches[0]
    start = int(value, 16)
    at = pos + start + offset
    return start + size <= length and obj.read_bytes()[at:at + len(run)] == run


def load_allow(kind: str = "") -> list[tuple[str, int, str, bool]]:
    """(pattern, budget, reason, format-specific rule) entries of payload_allow.txt."""
    out = []
    if ALLOW.exists():
        for line in ALLOW.read_text().splitlines():
            body, _, why = line.partition("#")
            parts = body.split()
            strict = len(parts) == 3 and parts[0] in ("pe", "elf")
            applies = not strict or parts[0] == kind
            if strict:
                parts = parts[1:]
            if len(parts) == 2 and why.strip() and applies:
                out.append((parts[0], int(parts[1], 0), why.strip(), strict))
    return out


def audit() -> int:
    if len(sys.argv) == 3 and sys.argv[1] == "--record-map":
        Path(sys.argv[2] + ".payload.json").unlink(missing_ok=True)  # an earlier link's: a refused one leaves none
        try:
            why = payload_pe.refused_by_windows(Path(sys.argv[2]).read_bytes())
        except ValueError as e:
            raise ValueError(f"{sys.argv[2]}: {e}") from e
        if why:
            raise SystemExit(f"payload: Windows would not start {sys.argv[2]}: {why}")
        payload_pe.record(Path(sys.argv[2]))
        return 0
    if len(sys.argv) == 4 and sys.argv[1] == "--record-elf-map":
        payload_elf.record(Path(sys.argv[2]), sys.argv[3])
        return 0
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--build", default="build/pc/release", help="configured CMake build directory")
    ap.add_argument("--exe", help="the executable to check (default: the build's)")
    ap.add_argument("--ver", choices=["us", "jp"], help="the release (default: the build's)")
    ap.add_argument("--min", type=int, default=16, help="shortest run (bytes)")
    ap.add_argument("--measure", action="store_true", help="list every source with runs, src/ included")
    ap.add_argument("-v", "--verbose", action="store_true", help="list every run")
    ap.add_argument("--dist", action="store_true",
                    help="a build to hand out: fails unless --build was configured with -DXG_DIST=ON (whose "
                         "executable is then also checked for paths of the build machine, with or without this)")
    ap.add_argument("--sdl3", action="store_true", help="audit a Release SDL3.dll with the SDL3 MinGW build's map and objects")
    a = ap.parse_args()
    if a.min < MIN_INFORMATIVE_BYTES:
        ap.error(f"--min must be at least {MIN_INFORMATIVE_BYTES} bytes")
    if a.sdl3 and (not a.exe or not a.ver or not a.dist):
        ap.error("--sdl3 requires --exe, --ver and --dist")

    build = Path(a.build) if Path(a.build).is_absolute() else ROOT / a.build
    ver = a.ver or build_version(build)
    if ver is None:
        print(f"payload: no version: {build} is not a configured build and --ver is missing")
        return 2
    exe = Path(a.exe) if a.exe else next((p for p in (build / "xenogears", build / "xenogears.exe") if p.exists()), None)
    if exe is not None and not a.exe:
        # A shared-library build (XG_SHARED): the executable is a launcher, the game is the library.
        lib = exe.parent / "libxenogears.so"
        if lib.exists():
            try:
                probe = subprocess.run(["objdump", "-p", str(exe)], capture_output=True, text=True)
            except OSError as e:
                print(f"payload: objdump -p failed to inspect dependencies of {exe}: {e}")
                return 2
            if probe.returncode:
                print(f"payload: objdump -p failed to inspect dependencies of {exe} (exit {probe.returncode})")
                return 2
            if re.search(r"^\s*NEEDED\s+libxenogears\.so\s*$", probe.stdout, re.M):
                exe = lib
    if exe is None or not exe.exists():
        print(f"payload: no executable in {build}")
        return 2
    # An executable of both releases holds the parts of each: both releases' module images are looked for.
    four = not a.sdl3 and both_releases(build)
    images = {}
    for release in ("us", "jp") if four else (ver,):
        found_here = retail_images(release, complete=a.dist)
        if not found_here:
            print(f"payload: no extracted module images under disc/{release} (run tools/extract.py)")
            return 2
        images.update({f"{release}/{name}": image for name, image in found_here.items()} if four else found_here)
    n = a.min
    wanted = windows(images, n)
    data = exe.read_bytes()
    pe = data[:2] == b"MZ"
    nm, objdump = tool("nm", exe), tool("objdump", exe)
    if a.sdl3 and (exe.name != "SDL3.dll" or not payload_pe.is_x64_dll(data)
                   or cache_value(build, "CMAKE_PROJECT_NAME") != "SDL3"
                   or cache_value(build, "CMAKE_BUILD_TYPE") != "Release"
                   or cache_value(build, "SDL_SHARED") != "ON"):
        raise ValueError("--sdl3 needs an x64 SDL3.dll and its SDL3 shared Release build")
    mapped_elf = not pe and cache_value(build, "XG_ELF_PAYLOAD_MAP") == "ON"
    found = []
    for start, end in runs(hits(data, wanted, n), n):
        # Zero bytes at either end are padding; what is left must still be a whole window.
        while start < end and data[start] == 0:
            start += 1
        while end > start and data[end - 1] == 0:
            end -= 1
        if end - start >= n:
            found.append((start, end))

    # The build's objects: their symbols (to name what the executable's symbol at a run is), the
    # retail windows each holds (for bytes outside any symbol: merged strings, constants) and the
    # entries of their mergeable constant sections (for a pool that link-time optimisation merged).
    freebsd = data.startswith(b"\x7fELF\x02\x01\x01\x09") and not mapped_elf and n == 16

    def evidence(folder: Path, objs, tag: str = ""):
        tables: set[str] = set()
        defined: dict[tuple[str, int, bool], list[tuple[str, str, Path]]] = {}
        holder: dict[bytes, list[tuple[str, str]]] = {}
        pooled: dict[tuple[int, bytes], list[tuple[str, str]]] = {}
        # A game module's objects bring into the executable what its linked object (modules/<m>.o)
        # still holds: the module link zeroes their retail bytes (tools/pc_srcdata.py), so only the
        # windows that object holds count for them.
        linked: dict[str, set[bytes] | None] = {}
        for cat, src, o, target in objs:
            blob = o.read_bytes()
            if b"\0__gnu_lto_slim\0" in blob:
                raise ValueError(f"{o} holds GCC's intermediate code alone, which explains no bytes of the image: "
                                 f"configure {folder} with -DXG_FAT_LTO=ON")
            for _, size, name, unique in symbols(o, nm, tag):
                defined.setdefault((name, size, unique), []).append((cat, src, o))
            keep = None
            if target.startswith("game_"):
                module = target[5:]
                if module not in linked:
                    mo = folder / "modules" / f"{module}.o"
                    if mo.exists():
                        module_blob = mo.read_bytes()
                        linked[module] = {module_blob[i:i + n] for i in hits(module_blob, wanted, n)}
                    else:
                        linked[module] = None
                keep = linked[module]
            if freebsd and cat == "port":
                for _, owner, table, _, _ in FREEBSD_TABLES:
                    if src == owner and table in blob:
                        tables.add(owner)
            for i in hits(blob, wanted, n):
                w = blob[i:i + n]
                if keep is None or w in keep:
                    holder.setdefault(w, []).append((cat, src))
                    if catalog and (cat, src) != SHARED_CATALOG:
                        competing.add(w)
            # (Not the game C's: it is never link-time optimised, so its windows find its constants.)
            if not target.startswith("game_"):
                for size, pool in constant_pools(blob):
                    for k in range(0, len(pool), size):
                        holders = pooled.setdefault((size, pool[k:k + size]), [])
                        if (cat, src) not in holders:
                            holders.append((cat, src))
        return defined, holder, pooled, tables

    objs = sdl3_objects(build) if a.sdl3 else objects(build)
    if a.sdl3 and not objs:
        raise ValueError("missing objects from the SDL3 shared build")
    # Without loaded file contents, attribute() could exempt every run as symbol names.
    secs = sections(exe, objdump)
    if not any(is_loaded and size > 0 and offset + size <= len(data) for offset, size, _, _, is_loaded in secs):
        if a.sdl3:
            raise ValueError("SDL3.dll has no readable PE sections")
        raise ValueError(f"{objdump} -h found no readable loaded sections in {exe}")
    # Whose objects explain a run: the build's. An executable with both engines has two halves, each explained by
    # its own engine's objects (scopes: the engine's name, the address ranges of its part in the image, its
    # evidence); a run in neither half is explained by none (NONE).
    # With both releases (four) four parts, each named with its release. The parts' shared data, linked once
    # outside every part, is a scope of its own, explained by its own objects.
    both = not a.sdl3 and cache_value(build, "XG_ENGINE") == "both"
    NONE: tuple[dict, dict, dict, set[str]] = ({}, {}, {}, set())
    scopes: list[tuple[str, list[tuple[int, int]] | None, tuple[dict, dict, dict, set[str]]]] = []
    part_texts: dict[str, tuple[str, Path]] = {}
    catalog: dict[int, set[bytes]] = {}
    competing: set[bytes] = set()
    string_pools = []
    if both:
        image_map = build / ("xenogears.exe.map" if pe else "xenogears.map")
        if not image_map.is_file():
            raise ValueError(f"no link map of the executable with both engines: {image_map}")
        map_text = image_map.read_text(errors="replace")
        loaded = sorted((vma, vma + size) for _, size, vma, _, is_loaded in secs if is_loaded and vma)
        shared = engine_part.shared_data_ranges(map_text, loaded)
        shared_objs = [o for o in objs if o[3] == SHARED_TARGET]
        if not pe:
            # GNU ld pools the catalog's literals with a part's .rodata.str1.*. Its map gives the
            # whole pool to that part, even the strings found only in the shared object. lld
            # lists the pool as <internal>, outside all the parts.
            for cat, src, obj, _ in shared_objs:
                if (cat, src) == SHARED_CATALOG:
                    for align, pool in constant_pools(obj.read_bytes(), strings=True):
                        catalog.setdefault(align, set()).update(word for word in pool.split(b"\0") if len(word) >= n)
            if catalog:
                # The launcher is outside every scope. Its windows can rule out the catalog too.
                for obj in (build / "CMakeFiles/xenogears.dir").rglob("engines.c.*"):
                    if obj.suffix in (".o", ".obj"):
                        blob = obj.read_bytes()
                        competing.update(blob[i:i + n] for i in hits(blob, wanted, n))
                parts = [part for part, *_ in engine_parts(build)]
                for align in catalog:
                    ranges = engine_part.input_ranges(
                        map_text, lambda obj: obj == "<internal>" or any(engine_part.is_part(obj, p) for p in parts),
                        loaded, section_name=f".rodata.str1.{align}")
                    string_pools.extend((lo, hi, align) for lo, hi in ranges)
        for part, release, folder, engine in engine_parts(build):
            ranges = engine_part.part_ranges(map_text, part, loaded)
            its = [o for o in (objs if folder == build else objects(folder)) if o[3] != SHARED_TARGET]
            if not ranges or not its:
                if four:
                    raise ValueError(f"the {part} part ({release.upper()} release) is not in {image_map.name}, "
                                     f"or its objects are not in {folder}")
                raise ValueError(f"the {engine} engine's part is not in {image_map.name}, or its objects are not in {folder}")
            if folder != build:
                objs = objs + its
            tag = ("j" if release == "jp" else "") + engine[0]
            scopes.append((f"{part}, {release.upper()} release" if four else engine, ranges, evidence(folder, its, tag)))
            part_map = folder / f"engine-{engine}.o.map"
            # An ELF image's map names only the parts; their own maps place each input (xg-myq2r).
            if pe or (mapped_elf and part_map.is_file()):
                key = f"{folder.name}/engine-{engine}.o" if release == "jp" else f"engine-{engine}.o"
                part_texts[key] = (part_map.read_text(errors="replace"), folder)
        if not shared:
            raise ValueError(f"no {SHARED_TARGET} in {image_map.name}: each part holds a copy of its own of what they share")
        scopes.append((SHARED_LABEL, shared, evidence(build, shared_objs)))
    else:
        # SDL3 allowances require mapped bytes. Do not infer origins from symbols or windows.
        scopes.append(("", None, NONE if a.sdl3 else evidence(build, objs)))
    ordinals = payload_pe.export_ordinals(data, secs) if a.sdl3 else None
    if pe:
        origins = payload_pe.Origins(build, payload_pe.verified_map(exe), objs, part_texts or None)
    elif mapped_elf:
        linked = build / ("xenogears-enhanced" if cache_value(build, "XG_ENGINE") == "enhanced" else "xenogears")
        origins = payload_elf.Origins(build, payload_elf.verified_map(linked, exe), objs, part_texts or None)
    else:
        origins = None
    syms = [] if a.sdl3 else symbols(exe, nm)
    starts = [s[0] for s in syms]
    longest = max((s[1] for s in syms), default=0)

    def symbol_over(start: int, end: int) -> tuple[str, int, bool, int] | None:
        """The executable's symbol that covers most of [start, end) (file offsets)."""
        for foff, size, vma, _, _ in secs:
            if foff <= start < foff + size:
                lo, hi = vma + start - foff, vma + min(end, foff + size) - foff
                best, best_n = None, 0
                i = bisect.bisect_right(starts, lo) - 1
                while i >= 0 and syms[i][0] > lo - longest:  # symbols that may reach into the run
                    i -= 1
                for addr, sz, name, unique in syms[max(i, 0):bisect.bisect_left(starts, hi)]:
                    n_over = min(hi, addr + sz) - max(lo, addr)
                    if n_over > best_n:
                        best, best_n = (name, sz, unique, lo - addr), n_over
                return best if best_n * 2 >= hi - lo else None
        return None

    rank = {"src": 0, "port": 1, "generated": 2}  # a run several objects hold goes to the first

    def scope_at(start: int, stop: int, sec) -> tuple[int, int]:
        """The scope at start and the file offset where its piece of this section ends."""
        if not both:
            return 0, stop
        if sec is None or not sec[4]:
            return -1, stop
        base = sec[2] - sec[0]  # add to a file offset to get its mapped address
        address = start + base
        for index, (_, ranges, _) in enumerate(scopes):
            at = bisect.bisect_right(ranges, (address, float("inf")))
            if at and address < ranges[at - 1][1]:
                return index, min(stop, ranges[at - 1][1] - base)
            # Bytes outside every scope extend only to the next mapped range.
            if at < len(ranges):
                stop = min(stop, ranges[at][0] - base)
        return -1, stop

    def merged_catalog(start: int, end: int, sec, which: int) -> bool:
        """A single complete literal in a matching pool, explained only by the shared catalog."""
        if not string_pools or which == len(scopes) - 1 or sec is None or sec[3] != ".rodata":
            return False
        base = sec[2] - sec[0]
        for low, high, align in string_pools:
            lo, hi = low - base, high - base
            if lo <= start < end < hi:
                first = max(lo, data.rfind(b"\0", lo, start) + 1)
                last = data.find(b"\0", start, hi)
                if (last < end or (first + base) % align or data[first:last] not in catalog[align]
                        or end - start < n or symbol_over(start, end)):
                    return False
                # The pool's nominal owner is arbitrary. Check every part and the other shared
                # objects, and never use one catalog entry to explain two copies in the image.
                return (data.count(data[first:last + 1], sec[0], sec[0] + sec[1]) == 1
                        and not any(data[i:i + n] in competing for i in range(start, end - n + 1)))
        return False

    def section_runs() -> Iterator[tuple[int, int, tuple | None, int]]:
        """Split at section, gap and scope boundaries before attribution and allowances."""
        for start, end in found:
            while start < end:
                sec = next((x for x in secs if x[0] <= start < x[0] + x[1]), None)
                if a.sdl3:
                    stop = end  # SDL3 uses mapped origins and never exempts names.
                elif sec is None:
                    stop = min((off for off, size, *_ in secs if size and start < off < end), default=end)
                else:
                    stop = min(end, sec[0] + sec[1])
                which, stop = scope_at(start, stop, sec)
                if merged_catalog(start, stop, sec, which):
                    which = len(scopes) - 1
                yield start, stop, sec, which
                start = stop

    def attribute(start: int, end: int, sec, which: int) -> Iterator[tuple[int, int, tuple[str, str, str]]]:
        """(start, end, attribution) spans within one section or gap: the whole span to the
        object that defines the symbol covering most of it; else each byte to the best object
        holding a window over it, or the aligned pool constant it lies in ('other' when none does).
        Each attribution is (category, source, symbol or '-')."""
        if a.sdl3:
            yield start, end, ("other", "no object holds these bytes", "-")
            return
        defined, holder, pooled, tables = scopes[which][2] if which >= 0 else NONE
        if sec is None:
            # Outside every section with contents: the symbol and string tables, which objdump -h
            # leaves out (identifiers of our own source, the SDK's function names).
            yield start, end, ("names", "symbol and string tables", "-")
            return
        if not sec[4]:
            # Not loaded: the symbol table's names (identifiers of our own source; the SDK's
            # function names are debug strings in the retail executable too), notes, comments.
            yield start, end, ("names", sec[3], "-")
            return
        sym = symbol_over(start, end)
        if sym is not None:
            name, size, unique, offset = sym
            candidates = defined.get((name, size, unique), ())
            if both and name.endswith(PART_SUFFIXES):
                candidates = [(cat, src, obj) for cat, src, obj in candidates
                              if tagged_definition(obj, objdump, name, size, unique, offset, data[start:end])]
                if not candidates:
                    # A window elsewhere in the same object cannot establish the tagged definition.
                    yield start, end, ("other", "no matching part definition", name)
                    return
            if candidates:
                cat, src, _ = min(candidates, key=lambda cs: (rank[cs[0]], cs[1]))
                yield start, end, (cat, src, name)
                return
        # Bytes outside any symbol (merged strings and constants): each to the object that holds
        # the most of this run's windows among those holding a window over it.
        votes: dict[tuple[str, str], int] = {}
        held = []
        for i in range(end - start - n + 1):
            hs = set(holder.get(data[start + i:start + i + n], ()))
            held.append(hs)
            for h in hs:
                votes[h] = votes.get(h, 0) + 1
        key = lambda cs: (-votes[cs], rank[cs[0]], cs[1])
        if tables and votes and sym is None and sec[3] == ".rodata":
            winner = min(votes, key=key)
            for fallback, owner, table, offset, length in FREEBSD_TABLES:
                if winner != ("port", fallback) or owner not in tables or end - start != length:
                    continue
                if votes.get(("port", owner)) != len(held) or votes[winner] != len(held):
                    continue
                lo = start - offset
                hi = lo + len(table)
                if (sec[0] <= lo and hi <= sec[0] + sec[1] and scope_at(lo, hi, sec) == (which, hi)
                        and data[lo:hi] == table):
                    yield start, end, ("port", owner, "-")
                    return
        best: list[tuple[str, str] | None] = [None] * (end - start)
        for i, hs in enumerate(held):
            if hs:
                h = min(hs, key=key)
                for k in range(i, i + n):
                    if best[k] is None or key(h) < key(best[k]):
                        best[k] = h
        # A stretch shorter than a window that no object holds joins its neighbour: every window
        # over it is mostly a held one (strings that two objects' pools put side by side).
        i = 0
        while i < len(best):
            if best[i] is None:
                j = i
                while j < len(best) and best[j] is None:
                    j += 1
                fill = best[i - 1] if i > 0 else best[j] if j < len(best) else None
                if j - i < n and fill is not None:
                    best[i:j] = [fill] * (j - i)
                i = j
            else:
                i += 1
        # Still unexplained (and not a "bytes:<hex>" entry's, which keeps them as before): a
        # constant pool that link-time optimisation merged. Each byte to an object whose own pool
        # holds the aligned constant it lies in, the largest such constant first.
        if None in best and pooled and byte_entry(data[start:end]) is None:
            foff, size, vma = sec[0], sec[1], sec[2]
            for i in range(end - start):
                if best[i] is not None:
                    continue
                at = vma + start + i - foff
                for width in POOL_SIZES:
                    lo = at - at % width - vma + foff
                    if lo >= foff and lo + width <= foff + size:
                        hs = pooled.get((width, data[lo:lo + width]))
                        if hs:
                            best[i] = min(hs, key=lambda cs: (rank[cs[0]], cs[1]))
                            break
        at = start
        for h, group in groupby(best):
            k = (h[0], h[1], "-") if h else ("other", "no object holds these bytes", "-")
            stop = at + sum(1 for _ in group)
            yield at, stop, k
            at = stop

    allow = load_allow("pe" if pe else "elf" if mapped_elf else "")
    if a.sdl3:
        allow = [entry for entry in allow if entry[3] and entry[0].startswith("library/")]
    # Bytes no object explains, held by a "bytes:<hex>" entry: allowed under that entry.
    byte_entries = [(pat, budget, why) for pat, budget, why, strict in allow if pat.startswith("bytes:")]

    def byte_entry(run: bytes) -> tuple[str, int, str] | None:
        """The "bytes:<hex>" entry whose bytes hold this run (its zero padding left out)."""
        run = run.strip(b"\0")
        return next((x for x in byte_entries if run in bytes.fromhex(x[0][6:])), None)

    # by (scope, category, source, symbol): (start, end, bytes of the run here). The scope: 0, or in an executable
    # with both engines the engine's (scope_at), each with allowances of its own
    per: dict[tuple[int, str, str, str], list[tuple[int, int, int]]] = {}
    image = memoryview(data)

    for start, end, sec, which in section_runs():
        pieces = [(0, end - start, None)]
        if ordinals and ordinals[0] <= start < end <= ordinals[1]:
            pieces = [(0, end - start, ("library", "library/SDL3/PE-exports", "ordinals"))]
        elif origins and sec and sec[4]:
            offset, size, address, name, _ = sec
            if mapped_elf:
                pieces = list(origins.pieces(address + start - offset, data[start:end], name, address,
                                             image[offset:offset + size]))
            else:
                pieces = origins.pieces(address + start - offset, data[start:end])
        for lo, hi, key in pieces:
            first, stop = start + lo, start + hi
            spans = [(first, stop, key)] if key else attribute(first, stop, sec, which)
            attrs: dict[tuple[str, str, str], int] = {}
            for left, right, k in spans:
                nbytes = right - left
                if k[:2] in BATTLING_SOURCES:
                    # The embedded translations repeat a reviewed menu label. Only deduct
                    # complete occurrences within this attributed span, after origin checks.
                    at = data.find(BATTLING_LABEL, left, right)
                    while at >= 0:
                        after = at + len(BATTLING_LABEL)
                        per.setdefault((which, "allowed", k[1], k[2]), []).append((at, after, after - at))
                        nbytes -= after - at
                        at = data.find(BATTLING_LABEL, after, right)
                if nbytes:
                    attrs[k] = attrs.get(k, 0) + nbytes
            for k, nbytes in attrs.items():
                per.setdefault((which, *k), []).append((first, stop, nbytes))

    def source_part(pat: str) -> str:
        return pat if pat.startswith("bytes:") else pat.split(":", 1)[0]

    def entry_for(src: str, sym: str) -> tuple[str, int, str, bool] | None:
        """Strict entries require exact source:symbol. Only unprefixed patterns can
        match the source alone or fall back to it for an unknown symbol."""
        for pat, budget, why, strict in allow:
            if strict:
                if pat == f"{src}:{sym}":
                    return pat, budget, why, strict
                continue
            if fnmatch.fnmatchcase(f"{src}:{sym}", pat) or fnmatch.fnmatchcase(src, pat) or (
                    sym == "-" and fnmatch.fnmatchcase(src, source_part(pat))):
                return pat, budget, why, strict
        return None

    def budget_for(src: str) -> int:
        """A source's budget: every entry for it (its symbols' and its own)."""
        return sum(b for pat, b, _, strict in allow if not strict and fnmatch.fnmatchcase(src, source_part(pat)))

    used: dict[tuple[int, str], int] = {}  # by scope and source
    strict_used: dict[tuple[int, str], tuple[int, int]] = {}
    totals = {k: [0, 0] for k in ("generated", "src", "allowed", "port", "library", "other", "names")}
    report = []
    for which in sorted({k[0] for k in per}):
        for s, e, nb in per.pop((which, "other", "no object holds these bytes", "-"), []):
            e_ = byte_entry(data[s:e])
            key = (which, "port", e_[0], "-") if e_ else (which, "other", "no object holds these bytes", "-")
            per.setdefault(key, []).append((s, e, nb))

    def shown(which: int, src: str) -> str:
        """A source as the report names it: with its engine in an executable with both."""
        outside = "outside every part" if four else "neither engine"
        return f"{src} [{scopes[which][0] if which >= 0 else outside}]" if both else src

    for (which, cat, src, sym), rs in sorted(per.items()):
        nbytes = sum(b for _, _, b in rs)
        kind = cat
        note = "reviewed Battling menu label" if cat == "allowed" else ""
        if cat in ("port", "src", "library"):
            e = entry_for(src, sym)
            if e is not None:
                if e[3]:
                    previous = strict_used.get((which, e[0]), (e[1], 0))[1]
                    strict_used[which, e[0]] = e[1], previous + nbytes
                else:
                    used[which, src] = used.get((which, src), 0) + nbytes
                kind, note = "allowed", e[2]
        totals[kind][0] += len(rs)
        totals[kind][1] += nbytes
        report.append((kind, shown(which, src), sym, len(rs), nbytes, rs, note))
    over = [(shown(which, src), budget_for(src), got) for (which, src), got in sorted(used.items())
            if got > budget_for(src)]
    over += [(shown(which, pat), budget, got) for (which, pat), (budget, got) in sorted(strict_used.items())
             if got > budget]

    held = "US and JP, both engines of both releases" if four else f"{ver.upper()}{', both engines' if both else ''}"
    print(f"retail module data in {exe} ({held}): {len(images)} module "
          f"images, runs of >= {n} bytes")
    bad_kinds = ("generated", "src", "port", "library", "other")
    for kind, src, sym, count, nbytes, rs, note in report:
        if kind in bad_kinds or a.measure or a.verbose:
            print(f"  {kind:9} {nbytes:7} bytes {count:5} runs  {src}" + (f" ({sym})" if sym != "-" else "")
                  + (f"  [{note}]" if note and a.verbose else ""))
            if a.verbose or kind in bad_kinds:
                for s, e, _ in rs[:3 if not a.verbose else len(rs)]:
                    print(f"            exe+0x{s:X} {e - s} bytes: {data[s:min(e, s + 24)].hex()}")
    for src, budget, got in over:
        print(f"  over budget: {src}: {got} bytes, tools/payload_allow.txt allows {budget}")
    if a.measure:
        by_file: dict[str, int] = {}
        for kind, src, sym, count, nbytes, rs, note in report:
            if kind == "src":
                by_file[src] = by_file.get(src, 0) + nbytes
        print(f"src/ initialised data the executable holds that matches retail: "
              f"{sum(by_file.values())} bytes in {len(by_file)} files")
    # A build to hand out names no folder of the machine that made it (xg-4oq.9). Nothing is
    # printed when it is clean: the "payload ok" line stays the only verdict.
    leaks: list[tuple[str, int, str]] = []
    not_dist = a.dist and not a.sdl3 and not dist_build(build)
    if not_dist:
        print(f"  not a build to hand out: {build} was not configured with -DXG_DIST=ON")
    elif a.sdl3 or dist_build(build):
        leaks = path_leaks(data, machine_paths(build))
        for text, count, path in leaks[:12]:
            print(f"  build path {count:5} places  {text[:200]}")
        if len(leaks) > 12:
            print(f"  build path: {len(leaks) - 12} more strings")
    bad = sum(totals[k][0] for k in bad_kinds) + len(over) + len(leaks) + (1 if not_dist else 0)
    print(f"payload {'FAIL' if bad else 'ok'}: generated {totals['generated'][0]} runs/{totals['generated'][1]} bytes, "
          f"port {totals['port'][0]}/{totals['port'][1]}, other {totals['other'][0]}/{totals['other'][1]}; "
          f"library {totals['library'][0]}/{totals['library'][1]}; "
          f"allowed {totals['allowed'][0]}/{totals['allowed'][1]}, symbol names {totals['names'][0]}/{totals['names'][1]}, "
          f"src (game C's own data) {totals['src'][0]}/{totals['src'][1]}"
          + (f"; {sum(c for _, c, _ in leaks)} paths of the build machine" if leaks else "")
          + ("; not a build to hand out" if not_dist else ""))
    return 1 if bad else 0


def main() -> int:
    try:
        return audit()
    except (OSError, ValueError) as e:
        print(f"payload: attribution error: {e}")
        return 2


if __name__ == "__main__":
    sys.exit(main())
