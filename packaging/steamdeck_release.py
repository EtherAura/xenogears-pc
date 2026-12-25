#!/usr/bin/env python3
"""The Steam Deck's download of xenogears-pc and its .sha256, from the finished Linux tarball.

    python packaging/steamdeck_release.py names   --tag v<version>
    python packaging/steamdeck_release.py package --tag v<version> --linux <tarball> --libs <folder> --out-dir <dir>

The version is the release tag without its v (release_version.py beside this
file has the rules). The assets are

  xenogears-pc-<version>-steamdeck-x86_64.tar.gz
  xenogears-pc-<version>-steamdeck-x86_64.tar.gz.sha256   sha256sum format (sha256sum -c)

The Linux tarball asks the player's system for SDL3 and dav1d. The game takes
functions of SDL 3.4 (its PNG reader and writer), SteamOS 3.8.14 has 3.2.18, and
its system folders are read only, so nobody can install another. This archive
brings the two libraries along, and nothing has to be installed first. It holds
every file of the same release's Linux tarball, byte for byte
(the executable that passed its payload audit there, its state schemas, its
desktop entry, its icon and the licences), in a folder of its own name, and

  lib/libSDL3.so.0, lib/libdav1d.so.7          what the executable loads
  share/doc/xenogears-pc/LICENSE-SDL3.txt      their licences (the tarball may hold
  share/doc/xenogears-pc/LICENSE-dav1d.txt     dav1d's already: the library's own is taken)

which packaging/build-steamdeck-libs.sh makes from the sources tools/deps.json
pins. The executable finds them by its own library path, $ORIGIN/../lib
(port/cmake/deb.cmake), which Steam's LD_LIBRARY_PATH does not come before.

Its share/xenogears-pc/release.txt has a line more than the tarball's,
"platform=steamdeck-x86_64" (port/src/system/release.h). The in-app updater of
this copy takes this archive of a later release, and no other copy does.

What is checked, before anything is written. The Linux tarball is the one its
.sha256 beside it names, holds one folder of the release's name with regular
files only, and names the release in its release.txt. Then the executable and
the two libraries are read as the system's dynamic linker reads them:

- the executable needs those two libraries and nothing else but the C and C++
  libraries, and looks in $ORIGIN/../lib first (an RPATH, no RUNPATH);
- each library has the name the executable asks for, needs the C library and
  nothing else (SDL loads PipeWire, X11 and the rest by name when they are
  there), and has no library path of its own;
- none of the three asks for a newer version of the C or C++ library than
  SteamOS 3.8 has (STEAMOS below, read on SteamOS 3.8.14);
- the libraries have every function the executable takes from them.

So a compiler, a C library or an SDL that would keep the game from starting on
a Deck stops the release here. It is not a start: nothing here runs the game.

The archive is laid out as the Linux tarball is (linux_release.py: relative
names, no owners, no times, a fixed order), so the same files give the same
bytes. package refuses an --out-dir that already holds either name, writes both
as new files, and removes them again if a step fails.
Standard library and the release helpers beside this file only.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import re
import struct
import sys
import tarfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))  # the release helpers beside this one (python -I adds no folder)

import linux_release  # noqa: E402
from linux_release import (DOC, EXECUTABLE, EXE_MODE, FILE_MODE, JP_SCHEMAS, PACKAGE, RELEASE, SCHEMAS,  # noqa: E402
                           ReleaseError)

PLATFORM = "steamdeck-x86_64"  # release.txt's platform= and the update manifest's (port/src/system/release.h)
LIB = "lib"
SDL, DAV1D = "libSDL3.so.0", "libdav1d.so.7"
LIBRARIES = {SDL: f"{DOC}/LICENSE-SDL3.txt", DAV1D: f"{DOC}/LICENSE-dav1d.txt"}  # and the licence of each
LIBRARY_PATH = "$ORIGIN/../lib"
SYSTEM = {"libc.so.6", "libm.so.6", "ld-linux-x86-64.so.2"}  # what a library in the archive may need
SYSTEM_CXX = SYSTEM | {"libstdc++.so.6", "libgcc_s.so.1"}    # and the executable, besides the two libraries
# The newest version of each that SteamOS 3.8 has (3.8.14: glibc 2.41, GCC 15's libstdc++ and libgcc). A name
# without a number (GLIBC_PRIVATE, GLIBC_ABI_GNU2_TLS) is refused but for the one glibc has had since 2.36.
STEAMOS = {"GLIBC": (2, 41), "GLIBCXX": (3, 4, 34), "CXXABI": (1, 3, 15), "GCC": (14, 0, 0)}
UNNUMBERED = {"GLIBC_ABI_DT_RELR"}
VERSION = re.compile(r"([A-Z]+)_([0-9]+(?:\.[0-9]+)*)")
SANDBOX = b"/work/build"  # the folder the libraries are built in

PT_LOAD, PT_DYNAMIC, SHT_DYNSYM = 1, 2, 11
DT_NEEDED, DT_STRTAB, DT_SYMTAB, DT_SONAME, DT_RPATH, DT_RUNPATH = 1, 5, 6, 14, 15, 29
DT_VERDEF, DT_VERDEFNUM, DT_VERNEED, DT_VERNEEDNUM = 0x6ffffffc, 0x6ffffffd, 0x6ffffffe, 0x6fffffff


def release_names(tag: str) -> dict[str, str]:
    """The version, the folder and the asset names of a release tag."""
    version = linux_release.version_of(tag)
    folder = f"{PACKAGE}-{version}-{PLATFORM}"
    tarball = f"{folder}.tar.gz"
    return {"version": version, "folder": folder, "tarball": tarball, "sha256": f"{tarball}.sha256"}


class Dynamic:
    """What the dynamic linker reads in an x86-64 ELF file: the libraries it needs (needed), its own name
    (soname), its library paths (rpath, runpath), the versions it asks each library for (wants) and has
    itself (has), and the symbols it takes from others (takes) and gives (gives)."""

    def __init__(self, data: bytes, rel: str):
        try:
            self.read(data)
        except (struct.error, ValueError, IndexError) as error:
            raise ReleaseError(f"{rel}: not a dynamic x86-64 ELF file this can read ({error})") from error

    def read(self, data: bytes) -> None:
        if data[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<H", data, 18)[0] != linux_release.ELF_X86_64:
            raise ValueError("another kind of file")
        phoff, shoff = struct.unpack_from("<QQ", data, 32)
        phentsize, phnum, shentsize, shnum = struct.unpack_from("<HHHH", data, 54)
        segments = [struct.unpack_from("<IIQQQQQQ", data, phoff + i * phentsize) for i in range(phnum)]

        def at(address: int) -> int:
            for kind, _, offset, start, _, size, _, _ in segments:
                if kind == PT_LOAD and start <= address < start + size:
                    return offset + address - start
            raise ValueError(f"address {address:#x} is in no segment")

        found = [segment for segment in segments if segment[0] == PT_DYNAMIC]
        if len(found) != 1:
            raise ValueError("no dynamic section")
        tags: dict[int, list[int]] = {}
        for offset in range(found[0][2], found[0][2] + found[0][5], 16):
            tag, value = struct.unpack_from("<QQ", data, offset)
            if tag == 0:
                break
            tags.setdefault(tag, []).append(value)
        strings = at(tags[DT_STRTAB][0]) if DT_STRTAB in tags else None
        if strings is None:
            raise ValueError("no string table")

        def text(offset: int) -> str:
            start = strings + offset
            return data[start:data.index(b"\0", start)].decode("ascii")

        def names(tag: int) -> list[str]:
            return [text(value) for value in tags.get(tag, [])]

        self.needed = names(DT_NEEDED)
        self.soname = "".join(names(DT_SONAME))
        self.rpath, self.runpath = names(DT_RPATH), names(DT_RUNPATH)
        self.wants: dict[str, set[str]] = {}
        where = at(tags[DT_VERNEED][0]) if DT_VERNEED in tags else 0
        for _ in range(tags.get(DT_VERNEEDNUM, [0])[0]):
            _, count, library, aux, after = struct.unpack_from("<HHIII", data, where)
            entry = where + aux
            for _ in range(count):
                _, _, _, name, following = struct.unpack_from("<IHHII", data, entry)
                self.wants.setdefault(text(library), set()).add(text(name))
                entry += following
            where += after
        self.has: set[str] = set()
        where = at(tags[DT_VERDEF][0]) if DT_VERDEF in tags else 0
        for _ in range(tags.get(DT_VERDEFNUM, [0])[0]):
            _, _, _, _, _, aux, after = struct.unpack_from("<HHHHIII", data, where)
            self.has.add(text(struct.unpack_from("<II", data, where + aux)[0]))
            where += after
        self.takes, self.gives = set(), set()
        for i in range(shnum):
            _, kind, _, address, offset, size, _, _, _, stride = struct.unpack_from("<IIQQQQIIQQ", data,
                                                                                   shoff + i * shentsize)
            if kind != SHT_DYNSYM:
                continue
            if [address] != tags.get(DT_SYMTAB) or stride != 24:
                raise ValueError("a symbol table the dynamic linker does not read")
            for entry in range(offset + stride, offset + size, stride):  # (the first symbol is empty)
                name, _, _, section = struct.unpack_from("<IBBH", data, entry)
                (self.gives if section else self.takes).add(text(name))
        if not self.takes and not self.gives:
            raise ValueError("no symbols")


def newer(wants: dict[str, set[str]], own: set[str]) -> list[str]:
    """The versions asked for that SteamOS does not have, but for those of the archive's own libraries."""
    out = []
    for library, versions in sorted(wants.items()):
        for version in sorted(versions if library not in own else ()):
            match = VERSION.fullmatch(version)
            limit = STEAMOS.get(match[1]) if match else None
            if version not in UNNUMBERED and (limit is None or tuple(map(int, match[2].split("."))) > limit):
                out.append(f"{version} of {library}")
    return out


def check_programs(executable: bytes, libraries: dict[str, bytes]) -> list[str]:
    """The executable and the two libraries, as the Deck's dynamic linker reads them; a line on each."""
    exe = Dynamic(executable, EXECUTABLE)
    if absent := [name for name in LIBRARIES if name not in exe.needed]:
        raise ReleaseError(f"{EXECUTABLE} does not ask for {', '.join(absent)}: the archive would carry it for nothing")
    if other := [name for name in exe.needed if name not in SYSTEM_CXX and name not in LIBRARIES]:
        raise ReleaseError(f"{EXECUTABLE} needs {', '.join(other)}, which neither this archive nor every SteamOS has")
    if exe.rpath != [LIBRARY_PATH] or exe.runpath:
        raise ReleaseError(f"{EXECUTABLE} looks for its libraries in {exe.rpath + exe.runpath or 'no folder of its own'}, "
                           f"not in {LIBRARY_PATH} by an RPATH (port/cmake/deb.cmake)")
    said = []
    for rel, program in ((EXECUTABLE, exe), *((name, Dynamic(data, name)) for name, data in libraries.items())):
        if late := newer(program.wants, set(LIBRARIES) if program is exe else set()):
            raise ReleaseError(f"{rel} asks for {', '.join(late)}, newer than SteamOS 3.8 has: it would not start "
                               "there (port/src/launcher/older_libm.c)")
        if program is not exe:
            if program.soname != rel:
                raise ReleaseError(f"{rel} calls itself {program.soname or 'nothing'}")
            if other := [name for name in program.needed if name not in SYSTEM]:
                raise ReleaseError(f"{rel} needs {', '.join(other)}: it must load them by name when they are there")
            if program.rpath or program.runpath:
                raise ReleaseError(f"{rel} has a library path of its own")
            if SANDBOX in libraries[rel]:
                raise ReleaseError(f"{rel} names the folder it was built in")
            if lost := sorted(exe.wants.get(rel, set()) - program.has):
                raise ReleaseError(f"{rel} has no version {', '.join(lost)}, which {EXECUTABLE} asks for")
            prefix = "SDL_" if rel == SDL else "dav1d_"
            taken = {name for name in exe.takes if name.startswith(prefix)}
            if lost := sorted(taken - program.gives):
                raise ReleaseError(f"{rel} has no {', '.join(lost[:5])}{' ...' if len(lost) > 5 else ''} "
                                   f"({len(lost)} of the {len(taken)} functions {EXECUTABLE} takes from it)")
        versions = [version for wanted in program.wants.values() for version in wanted if version.startswith("GLIBC_")]
        newest = max(versions, key=lambda v: [int(n) for n in re.findall("[0-9]+", v)], default="none")
        said.append(f"{rel}: starts with {newest}; SteamOS 3.8 has GLIBC_{'.'.join(map(str, STEAMOS['GLIBC']))}")
    return said


def linux_files(tarball: Path, names: dict[str, str]) -> dict[str, bytes]:
    """The files of the release's Linux tarball by name, checked: its .sha256, its one folder, its release.txt."""
    if tarball.name != names["tarball"]:
        raise ReleaseError(f"--linux {tarball.name}: not {names['tarball']}, the Linux tarball of this release")
    data = tarball.read_bytes()
    sum_line = f"{hashlib.sha256(data).hexdigest()}  {tarball.name}\n"
    if (sum_file := tarball.with_name(names["sha256"])).read_text() != sum_line:
        raise ReleaseError(f"{sum_file.name} is not the SHA-256 of {tarball.name}")
    files: dict[str, bytes] = {}
    try:
        with tarfile.open(tarball, "r:gz") as archive:
            for member in archive:
                top, _, rel = member.name.partition("/")
                if top != names["folder"] or rel in files or not (member.isdir() or (member.isfile() and rel)):
                    raise ReleaseError(f"{tarball.name}: {member.name!r} is not a file or folder of {names['folder']}/, "
                                       "once")
                if member.isfile():
                    files[rel] = archive.extractfile(member).read()
    except (tarfile.TarError, EOFError) as error:
        raise ReleaseError(f"could not read {tarball.name}: {error}") from error
    japanese = JP_SCHEMAS if any(rel in files for rel in JP_SCHEMAS) else ()   # with one of the two, both
    if missing := [rel for rel in (EXECUTABLE, *SCHEMAS, *japanese, RELEASE) if rel not in files]:
        raise ReleaseError(f"{tarball.name} holds no {', '.join(missing)}")
    if own := [rel for rel in files if rel.startswith(f"{LIB}/")]:
        raise ReleaseError(f"{tarball.name} already holds {', '.join(own)}")
    if files[RELEASE] != linux_release.release_text(names["version"]):
        raise ReleaseError(f"{tarball.name}: its {RELEASE} is not the one of {names['version']}")
    return files


def release_text(version: str) -> bytes:
    """The archive's release.txt: the Linux tarball's and the platform whose archives this copy takes."""
    return linux_release.release_text(version) + f"platform={PLATFORM}\n".encode()


def package(tag: str, linux: Path, libs: Path, out_dir: Path) -> dict:
    """The archive and its .sha256, written into out_dir as new files once the programs in it passed."""
    names = release_names(tag)
    files = linux_files(linux, linux_release.release_names(tag))
    wanted = sorted([*LIBRARIES, *(licence.rsplit("/", 1)[1] for licence in LIBRARIES.values())])
    if (held := sorted(os.listdir(libs))) != wanted or any(not (libs / name).is_file() or (libs / name).is_symlink()
                                                           for name in wanted):
        raise ReleaseError(f"--libs {libs} holds {', '.join(held) or 'nothing'}, not the files {', '.join(wanted)} "
                           "(packaging/build-steamdeck-libs.sh)")
    libraries = {name: (libs / name).read_bytes() for name in LIBRARIES}
    said = check_programs(files[EXECUTABLE], libraries)
    files[RELEASE] = release_text(names["version"])
    for name, licence in LIBRARIES.items():
        files[f"{LIB}/{name}"] = libraries[name]
        files[licence] = (libs / licence.rsplit("/", 1)[1]).read_bytes()
        linux_release.check_licence(files[licence], licence)
    entries = [{"rel": rel, "data": data, "mode": EXE_MODE if rel == EXECUTABLE else FILE_MODE}
               for rel, data in sorted(files.items())]

    if os.path.lexists(out_dir) and not out_dir.is_dir():
        raise ReleaseError(f"--out-dir {out_dir}: not a folder; nothing written")
    final = [out_dir / names["tarball"], out_dir / names["sha256"]]
    if taken := [path.name for path in final if os.path.lexists(path)]:
        raise ReleaseError(f"--out-dir {out_dir} already holds {', '.join(taken)}; nothing is overwritten")
    made, here = [], out_dir.absolute()
    while not os.path.lexists(here):
        made.append(here)
        here = here.parent
    written: list[Path] = []
    temps: list[Path] = []
    try:
        out_dir.mkdir(parents=True, exist_ok=True)
        fd, tmp = linux_release.new_temp(out_dir, names["tarball"], temps)
        with os.fdopen(fd, "wb") as f:
            linux_release.write_tarball(f, names["folder"], entries, folders=(*linux_release.FOLDERS, LIB))
            f.flush()
            os.fsync(f.fileno())
        digest = hashlib.sha256(tmp.read_bytes()).hexdigest()
        linux_release.publish(tmp, final[0], written)
        tmp.unlink()
        fd, tmp = linux_release.new_temp(out_dir, names["sha256"], temps)
        with os.fdopen(fd, "w") as f:
            f.write(f"{digest}  {names['tarball']}\n")
        linux_release.publish(tmp, final[1], written)
        tmp.unlink()
        if hashlib.sha256(final[0].read_bytes()).hexdigest() != digest:
            raise ReleaseError(f"{final[0].name}: its bytes changed after they were written")
    except (ReleaseError, OSError) as error:
        raise ReleaseError(f"{error}; {linux_release.undo(written, temps, made, out_dir)}") from error
    return {"program": said, "tarball": str(final[0]), "sha256": str(final[1]), "digest": digest}


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = ap.add_subparsers(dest="command", required=True)
    p = sub.add_parser("names", help="the version, folder and asset names of a tag")
    p.add_argument("--tag", required=True, help="the release tag, vYYYY.MM.N or vYYYY.MM.DD.R")
    p = sub.add_parser("package", help="the archive and its .sha256, from the release's finished Linux tarball")
    p.add_argument("--tag", required=True, help="the release tag, vYYYY.MM.N or vYYYY.MM.DD.R")
    p.add_argument("--linux", type=Path, required=True, help="the release's Linux tarball, its .sha256 beside it")
    p.add_argument("--libs", type=Path, required=True,
                   help="the folder packaging/build-steamdeck-libs.sh made: the two libraries and their licences")
    p.add_argument("--out-dir", type=Path, required=True, help="where the two assets go (made if missing)")
    args = ap.parse_args(argv)
    try:
        result = release_names(args.tag) if args.command == "names" else \
            package(args.tag, args.linux, args.libs, args.out_dir)
        for key, value in result.items():
            for item in value if isinstance(value, list) else [value]:
                print(f"{key}={item}")
    except (ReleaseError, OSError) as error:
        print(f"steamdeck_release: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
