#!/usr/bin/env python3
"""The Linux release tarball of xenogears-pc and its .sha256, from an installed stage.

    python packaging/linux_release.py names   --tag v<version>
    python packaging/linux_release.py package --tag <tag> --stage <installed prefix> --out-dir <dir> \
        --ver <us|jp> --build <the build of both engines>

The version is the release tag without its v, spelled as the tag spells it:
vYYYY.MM.N, then vYYYY.MM.DD.R (release_version.py beside this file has the
rules). A tag of any other form is refused as given, never corrected. The
assets are

  xenogears-pc-<version>-linux-x86_64.tar.gz          the stage, in one folder
  xenogears-pc-<version>-linux-x86_64.tar.gz.sha256   sha256sum format (sha256sum -c)

(the source tarball of the release is xenogears-pc-<version>.tar.gz, made by
the release-source workflow; this is the built port, a different asset).

The stage is the prefix a Linux Release build of both engines
(-DXG_ENGINE=both), configured to hand out (-DXG_DIST=ON), installs into, by
the install rules of port/cmake/deb.cmake:

    cmake --install <build> --prefix <stage> --strip

That build makes one executable, which holds both engines and starts the one
the player's settings name, and one state schema per engine; no second build
is installed over it. There are two kinds of it, and the CMakeCache.txt of
--build says which (XG_BOTH_RELEASES, on or off as CMake's if(<variable>)
reads it; absent is off): a build of one release, US or Japanese, or, with
-DXG_BOTH_RELEASES=ON, the four-part build, the US build whose one executable
holds both engines of both releases. The stage and the payload audit must be
that kind's. The stage must hold exactly these files, and the folders they are
in, nothing else:

  bin/xenogears                                    required, the executable with both engines
  share/applications/xenogears.desktop             required, its desktop entry
  share/icons/hicolor/scalable/apps/xenogears.svg  required, its icon
  share/xenogears-pc/xenogears.xgschema            required, the Original engine's state schema
  share/xenogears-pc/xenogears-enhanced.xgschema   required, the Enhanced engine's state schema
  share/xenogears-pc/xenogears-jp.xgschema         required of a four-part build, refused of any other:
  share/xenogears-pc/xenogears-enhanced-jp.xgschema  the Japanese release's two (the two above are the US one's)
  share/doc/xenogears-pc/COPYING                   required
  share/doc/xenogears-pc/LICENSE-Jukebox-font.txt  required
  share/doc/xenogears-pc/LICENSE-imgui.txt         required
  share/doc/xenogears-pc/LICENSE-libchdr.txt       required
  share/doc/xenogears-pc/LICENSE-rcheevos.txt      required
  share/doc/xenogears-pc/LICENSE-glslang.txt       optional (when linked)
  share/doc/xenogears-pc/LICENSE-dav1d.txt         optional (when linked)
  share/xenogears-pc/release.txt                   optional (the .deb's; never packaged as it is)

A stage that holds bin/xenogears-enhanced or
share/applications/xenogears-enhanced.desktop (an executable of the Enhanced
engine alone, or a desktop entry for one) is refused: a release holds the one
executable and no other.

The tarball always holds its own share/xenogears-pc/release.txt, written here
from the tag, what the in-app updater reads (port/src/system/release.h):
"version=<version>" and "kind=tarball"; for a vYYYY.MM.DD.R release,
"version=" names its legacy form, which the updaters of the earlier releases
read when they install it, and "release=<version>" follows
(release_version.py release_lines). A stage release file, if present, must
name the tag's version using either a single version= field or the canonical
version= and release= pair for a day release. The tarball replaces that file.
It also holds recomplauncher.json at its top, for the releases the executable
plays (launcher_setup.py beside this file); a stage never holds one.

The executable must be an x86-64 ELF executable (not a shared library or an
object) with its owner's execute bit set; each licence, the desktop entry and
the icon must be UTF-8 text. Each of the two or four state schemas
(port/CMakeLists.txt XG_STATE_SCHEMA: what lets a slot saved by one version of
the port load in another; each engine of each release reads its own, and all
describe the one executable) must be in the packed form the game reads
("XGSCHEMA") and pass this checkout's tools/state_schema.py --verify
--stripped against the executable's bytes, one run per schema: read from that
image (its identity), no path of the build machine in it, and the executable
without debug information (the install's --strip). The install makes no
symbolic links, so the stage may hold none (inside or out of it), nor any other
kind of special file, nor anything that looks like the game's data or a
player's files (disc images, PS-X EXE headers, CD sectors, memory cards, saves,
settings.ini). Nothing of the game is ever
packaged: the port reads the player's own disc.

The tarball holds one folder, xenogears-pc-<version>-linux-x86_64/, and under
it the stage's layout: relative names only, folders and regular files only.
The executable is mode 0755, every other file 0644 and folders 0755; every
owner is 0 with no owner names, every time is 0, the entries are in a fixed
order, and the gzip header has no name and no time, so the same stage content
gives the same bytes (with the same Python zlib), whatever its files' times or
owners.

The payload audit. package runs this checkout's tools/payloadcheck.py (the
file next to packaging/ in the checkout this helper is in: never one found
through the working folder, PATH or the environment) on the executable it is
about to archive, and writes nothing, not even --out-dir, unless it passes.
There is no way to skip it. It runs it once, without a shell,

    <this python> -E -s -B <checkout>/tools/payloadcheck.py --exe <copy> --build <build> --ver <ver> --dist

in the checkout, with no standard input and a time limit. --dist is the
auditor's rule for a build to hand out: it fails a build not configured with
-DXG_DIST=ON (port/CMakeLists.txt) and an executable that still names a
folder of the machine that built it (its build folder, its repository, the
builder's home); the auditor decides both, this helper only asks for them. <copy> is the bytes
read from the stage, written read-only into a private temporary folder; the
same bytes in memory go into the tarball, and the copy must still be those
bytes after its audit. --build is the configured CMake build folder the
executable was linked in: the build of both engines, which builds the Enhanced
engine in its enhanced/ folder. The auditor reads the objects of both to say
where a run of the game's bytes comes from. Its CMakeCache.txt must name --ver
and XG_ENGINE both, and enhanced/CMakeCache.txt in it --ver and XG_ENGINE
enhanced; a build of one engine is refused. A four-part build also builds the
Japanese release's two engines, in its jp/ and jp-enhanced/ folders: the
CMakeCache.txt of each must name JP and XG_ENGINE original or enhanced. It is
the US build, so its --ver is us; --ver jp with it is refused. The executable
passes only when the auditor exits 0, leaves stderr empty and prints exactly
two lines to stdout: the heading, naming this copy, the version, that it holds
both engines ("US, both engines", or of a four-part build "US and JP, both
engines of both releases"; either one for the other kind of build is refused)
and the number of module images it read, and one "payload ok" line with no run
in a failing category, no path of the build machine and no "not a build to
hand out". Any other exit, output, a time-out or a launch error is a refusal.
The auditor's own lines are relayed without the bytes it found, the build
machine's paths it found, the build folder or the checkout's folder.

The module images are the player's own, extracted by tools/extract.py into the
checkout's disc folder for <ver>; of a four-part build, both releases' images,
each in its own folder, are read and required. To detect changes, the
packaging helper fingerprints the raw module image files before the audit and
again after a successful audit. It reads each image in full both times and
compares the SHA-256 digests. If any differ, it refuses to package the
executable. It checks the auditor, its modules, its allowance file and the
module list the same way.
The auditor scans the executable for matching module payload bytes.
To catch a partial extraction, the helper reads the same one-line {name: ...}
entries in config/<ver>/disc.yaml as the auditor (main is the .exe, the others
.bin), of a four-part build in both releases' lists. It rejects an empty list,
malformed or duplicate entries, and missing or empty images before the audit.
The auditor's heading must report the same number of images as the helper
counted, of a four-part build the two lists' sum.

What the audit is not. It finds runs of 16 bytes or more of the module images
(as the game loads them) in the executable: not shorter or transformed
copies, not the disc's other files, not the licences. The auditor counts bytes
outside every ELF section as names, not payload. It does not prove that
--build is the build the executable came from, nor that a build of another
version was not staged under --ver. Passing is the auditor's verdict on those
bytes, not a clearance of every kind, and nothing here checks that the game
is correct.

package refuses, before writing anything: a bad tag, a bad stage, a missing
build, auditor, list or image, an --out-dir inside the stage or holding it, an
--out-dir that is not a folder, an --out-dir already holding either asset's
name (a dangling link too), a failed audit and a state schema that does not
pass: nothing there is ever overwritten or deleted. After the audit and the
schema checks it checks the stage did not change, writes the tarball to a
temporary file in --out-dir, checks the stage did not change meanwhile, links
it in under its asset name as a new file, hashes the bytes of that file and
writes the .sha256 the same way. The two are not written as one atomic step.
If a step fails it exits 1, removes the temporary file and every asset and
folder this run made (a sum never names a missing tarball), and says which it
removed or could not remove. The stage's files are only read. A writer that
changes a stage file and puts it back between the reads is not noticed.

This is the packaging step only. It does not compile the port, fetch its
dependencies, sign anything, make the .deb or the Windows assets, write the
SBOM or upload. Nothing here installs or starts the game.
Standard library, release_version.py and launcher_setup.py only.
"""
from __future__ import annotations

import argparse
import gzip
import hashlib
import importlib.util
import io
import os
import re
import shutil
import signal
import stat
import struct
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path, PurePosixPath
from typing import NamedTuple

PACKAGE = "xenogears-pc"
ARCH = "x86_64"

DOC = "share/doc/xenogears-pc"
ICON = "share/icons/hicolor/scalable/apps/xenogears.svg"
# The one executable, which holds both engines (port/CMakeLists.txt XG_ENGINE=both), and its desktop entry.
EXECUTABLE = "bin/xenogears"
DESKTOP = "share/applications/xenogears.desktop"
# An executable of the Enhanced engine alone and a desktop entry for one: never in a release.
ENGINE_ALONE = ("bin/xenogears-enhanced", "share/applications/xenogears-enhanced.desktop")
LICENCES = {f"{DOC}/COPYING": True, f"{DOC}/LICENSE-Jukebox-font.txt": True, f"{DOC}/LICENSE-imgui.txt": True,
            f"{DOC}/LICENSE-libchdr.txt": True, f"{DOC}/LICENSE-rcheevos.txt": True,
            f"{DOC}/LICENSE-glslang.txt": False, f"{DOC}/LICENSE-dav1d.txt": False}
RELEASE = "share/xenogears-pc/release.txt"  # what the in-app updater reads (port/src/system/release.h)
# The executable's two state schemas (port/CMakeLists.txt XG_STATE_SCHEMA), the Original engine's and the Enhanced
# engine's, where the installed game reads them (port/src/system/stateportable.c: each engine looks for its own
# in <prefix>/share/xenogears-pc). Both are required and both describe the one executable. A four-part build
# (XG_BOTH_RELEASES) installs the Japanese release's two beside them (port/cmake/deb.cmake), of the same executable.
SCHEMAS = ("share/xenogears-pc/xenogears.xgschema", "share/xenogears-pc/xenogears-enhanced.xgschema")
JP_SCHEMAS = ("share/xenogears-pc/xenogears-jp.xgschema", "share/xenogears-pc/xenogears-enhanced-jp.xgschema")
SCHEMA_MAGIC = b"XGSCHEMA"
RELEASE_MAX = 4096  # bytes: the port reads no longer file
FOLDERS = ("bin", "share", "share/applications", "share/doc", DOC, "share/icons", "share/icons/hicolor",
           "share/icons/hicolor/scalable", "share/icons/hicolor/scalable/apps", "share/xenogears-pc")
EXE_MODE, FILE_MODE, DIR_MODE = 0o755, 0o644, 0o755

# The game's data and a player's own files: never in a release.
GAME_EXTENSIONS = {".bin", ".cue", ".iso", ".img", ".ccd", ".sub", ".mds", ".mdf", ".chd", ".pbp", ".ecm",
                   ".toc", ".str", ".xa", ".mcd", ".mcr", ".mc", ".gme", ".vmp", ".psv", ".srm", ".sav"}
PLAYER_FILES = {"settings.ini"}
DISC_EXE = re.compile(r"(slus|slps|scus|sces|sles)_[0-9]{3}\.[0-9]{2}", re.I)
CD_SYNC = b"\x00" + b"\xff" * 10 + b"\x00"
ISO_MARKS = (0x8001, 16 * 2352 + 24 + 1, 16 * 2352 + 16 + 1)  # "CD001": cooked, raw mode 2, raw mode 1

ELF_X86_64, ET_EXEC, ET_DYN, PT_INTERP = 62, 2, 3, 3

# The payload audit: this checkout's auditor and what it reads.
CHECKOUT = Path(__file__).resolve().parent.parent  # packaging/ is in the checkout's root
AUDITOR = CHECKOUT / "tools" / "payloadcheck.py"
AUDITOR_FILES = (AUDITOR, CHECKOUT / "tools" / "payload_pe.py", CHECKOUT / "tools" / "payload_elf.py",
                 CHECKOUT / "tools" / "engine_part.py", CHECKOUT / "tools" / "payload_allow.txt")
VERSIONS = ("us", "jp")
ENGINE = "both"             # the build's XG_ENGINE: the one executable holds both engines
ENGINE_INSIDE = "enhanced"  # and that of the build inside it, <build>/enhanced, which builds the Enhanced engine
# A four-part build has two more inside it, the Japanese release's engines (port/CMakeLists.txt): folder, XG_ENGINE.
JP_INSIDE = (("jp", "original"), ("jp-enhanced", "enhanced"))
AUDIT_TIMEOUT = 3600  # seconds
SCHEMA_TOOL = CHECKOUT / "tools" / "state_schema.py"  # its --verify (with the modules it imports beside it)
SCHEMA_TOOL_FILES = (SCHEMA_TOOL, CHECKOUT / "tools" / "statecheck.py", CHECKOUT / "tools" / "statecanon.py",
                     CHECKOUT / "tools" / "engine_part.py")
SCHEMA_TIMEOUT = 600  # seconds, each schema
AUDIT_MIN_RUN = 16    # the auditor's shortest run (its default; no other is asked for)
IMAGE_ENTRY = re.compile(r"\{name:\s*(\w+),([^}]*)\}")  # a module of disc.yaml, as the auditor reads it
NAME_KEY = re.compile(r"\bname\s*:")                    # a module entry of any form
# (the auditor's heading says ", both engines" when it audits the executable as one that holds both: each engine's
# half of the image with that engine's own objects; and "US and JP, both engines of both releases" when it audits
# four parts so, against both releases' module images)
AUDIT_HEADING = re.compile(r"retail module data in (.+) \((US|JP|US and JP)(, both engines(?: of both releases)?)?\): "
                           r"([0-9]+) module images, runs of >= ([0-9]+) bytes")
AUDIT_OK = re.compile(r"payload ok: generated 0 runs/0 bytes, port 0/0, other 0/0; library 0/0; "
                      r"allowed [0-9]+/[0-9]+, symbol names [0-9]+/[0-9]+, src \(game C's own data\) 0/0")
HEX_RUN = re.compile(r"[0-9A-Fa-f]{16,}")
BUILD_PATH_LINE = re.compile(r"(\s*build path\s+[0-9]+ places)\s.*")  # the auditor's line for a build machine's path


class ReleaseError(Exception):
    pass


class Holds(NamedTuple):
    """What a build's one executable holds, and so what its stage, its build and its payload audit must show."""
    both_releases: bool        # the four-part build: the US build with XG_BOTH_RELEASES on
    engines: str               # the auditor's heading says "(<releases>, <engines>)"
    schemas: tuple[str, ...]   # its state schemas in the stage, one per engine of each release
    schemas_text: str          # the same in a message
    build_text: str            # and its build

    def releases(self, ver: str) -> tuple[str, ...]:
        """The releases it holds, of a build given as --ver ver: whose module images its audit reads."""
        return VERSIONS if self.both_releases else (ver,)

    def heading(self, ver: str) -> str:
        """The releases as the auditor's heading names them: "US", "JP" or "US and JP"."""
        return " and ".join(release.upper() for release in self.releases(ver))


ONE_RELEASE = Holds(False, "both engines", SCHEMAS, "two state schemas", "both engines, -DXG_ENGINE=both")
FOUR_PART = Holds(True, "both engines of both releases", SCHEMAS + JP_SCHEMAS, "four state schemas",
                  "both engines of both releases, -DXG_ENGINE=both -DXG_BOTH_RELEASES=ON")


def cmake_bool(value: str) -> bool:
    """Test a cache value as CMake does in if(<variable>)."""
    return not (value == "NOTFOUND" or value.endswith("-NOTFOUND")
                or (value.isascii() and value.upper() in {"", "0", "OFF", "NO", "FALSE", "N", "IGNORE"}))


def executable_holds(build: Path) -> Holds:
    """One release or four parts, by XG_BOTH_RELEASES in the build's CMakeCache.txt (absent is off; what else that
    cache must say, and that there is one, audit_build checks)."""
    cache = build / "CMakeCache.txt"
    text = cache.read_text(encoding="utf-8", errors="replace") if cache.is_file() else ""
    found = re.search(r"^XG_BOTH_RELEASES:\w+=(.*)$", text, re.M)
    return FOUR_PART if found is not None and cmake_bool(found.group(1).strip()) else ONE_RELEASE


def load_beside(name: str):
    """The module of that name beside this file (loaded by path: python -I adds no folder; and no bytecode is
    written beside it, into the checkout)."""
    spec = importlib.util.spec_from_file_location(name, Path(__file__).resolve().parent / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    dont_write, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = dont_write
    return module


release_version = load_beside("release_version")  # the release version's one definition
launcher_setup = load_beside("launcher_setup")


def version_of(tag: str) -> str:
    """The version of a release tag: the tag without its v."""
    version = release_version.version_of_tag(tag)
    if version is None:
        raise ReleaseError(f"release tag {tag!r} is not {release_version.TAG_RULE}")
    return version


def release_names(tag: str) -> dict[str, str]:
    """The version, the folder and the asset names of a release tag."""
    version = version_of(tag)
    folder = f"{PACKAGE}-{version}-linux-{ARCH}"
    tarball = f"{folder}.tar.gz"
    return {"version": version, "folder": folder, "tarball": tarball, "sha256": f"{tarball}.sha256"}


def check_elf(data: bytes, rel: str) -> None:
    """An x86-64 ELF executable: ET_EXEC, or ET_DYN with an interpreter (a PIE, not a library)."""
    if len(data) < 64 or data[:4] != b"\x7fELF" or data[4] != 2 or data[5] != 1:
        raise ReleaseError(f"stage: {rel} is not a 64-bit little-endian ELF file")
    e_type, e_machine = struct.unpack_from("<HH", data, 16)
    if e_machine != ELF_X86_64:
        raise ReleaseError(f"stage: {rel} is an ELF file for machine {e_machine}, not x86-64")
    (phoff,) = struct.unpack_from("<Q", data, 32)
    phentsize, phnum = struct.unpack_from("<HH", data, 54)
    if phnum and (phentsize < 56 or phoff + phnum * phentsize > len(data)):
        raise ReleaseError(f"stage: {rel} has program headers past its end")
    interp = any(struct.unpack_from("<I", data, phoff + i * phentsize)[0] == PT_INTERP for i in range(phnum))
    if not (e_type == ET_EXEC or (e_type == ET_DYN and interp)):
        raise ReleaseError(f"stage: {rel} is not an executable (ELF type {e_type}, interpreter {interp})")


def check_licence(data: bytes, rel: str) -> None:
    if not data or b"\x00" in data:
        raise ReleaseError(f"stage: {rel} is not a licence text (empty or binary)")
    try:
        data.decode("utf-8")
    except UnicodeDecodeError as error:
        raise ReleaseError(f"stage: {rel} is not UTF-8 text") from error


def release_text(version: str) -> bytes:
    """The tarball's release.txt (port/src/system/release.h): release_version.release_lines, as the updaters of
    every release read them, and the kind."""
    return ("\n".join([*release_version.release_lines(version), "kind=tarball"]) + "\n").encode()


def check_release_file(data: bytes, rel: str) -> None:
    """Check the shape of a stage's release.txt: short UTF-8 text with version=, an optional release=, and kind=.

    tarball_files checks the complete version fields against the tag.
    """
    if len(data) > RELEASE_MAX or b"\x00" in data:
        raise ReleaseError(f"stage: {rel} is not a release file (longer than {RELEASE_MAX} bytes, or binary)")
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError as error:
        raise ReleaseError(f"stage: {rel} is not UTF-8 text") from error
    if not re.fullmatch(r"version=[0-9.]+\n(release=[0-9.]+\n)?kind=(deb|tarball|freebsd)\n", text):
        raise ReleaseError(f"stage: {rel} is not a release file of the .deb, the tarball or the FreeBSD package: "
                           f"{text[:80]!r}")


def own_file(rel: str, data: bytes) -> dict:
    """A file of the tarball's own, as read_stage gives the stage's."""
    return {"rel": rel, "data": data, "sha256": hashlib.sha256(data).hexdigest(), "mode": FILE_MODE}


def tarball_files(files: list[dict], version: str, releases: tuple[str, ...]) -> list[dict]:
    """The files the tarball holds: the stage's, its release.txt (of the same version) replaced by the tarball's, and
    the launcher's setup file for an executable of those releases."""
    staged = next((f for f in files if f["rel"] == RELEASE), None)
    names = (f"version={version}\n", "\n".join(release_version.release_lines(version)) + "\n")
    if staged is not None and staged["data"].decode().partition("kind=")[0] not in names:
        raise ReleaseError(f"stage: {RELEASE} names another version than the tag's {version}: "
                           f"{staged['data'][:80]!r}; nothing written")
    own = [own_file(RELEASE, release_text(version)),
           own_file(launcher_setup.NAME, launcher_setup.setup_file(releases))]
    return sorted([f for f in files if f["rel"] != RELEASE] + own, key=lambda f: f["rel"])


def check_game_data(data: bytes, rel: str) -> None:
    head = data[:max(ISO_MARKS) + 5]
    if head.startswith(b"PS-X EXE") or head.startswith(CD_SYNC) or any(head[o:o + 5] == b"CD001" for o in ISO_MARKS):
        raise ReleaseError(f"stage: {rel} holds PlayStation executable or CD data; a release holds none")


def read_stage(stage: Path, holds: Holds = ONE_RELEASE) -> list[dict]:
    """Every file of the stage (name, bytes, SHA-256, kind), checked as the stage of a build of that kind; sorted
    by name."""
    if stage.is_symlink() or not stage.is_dir():
        raise ReleaseError(f"--stage {stage}: not a folder")
    files = []
    for here, subdirs, names in os.walk(stage):
        subdirs.sort()
        for name in subdirs + sorted(names):
            path = Path(here) / name
            rel = PurePosixPath(path.relative_to(stage).as_posix()).as_posix()
            lower = name.lower()
            if PurePosixPath(lower).suffix in GAME_EXTENSIONS or lower in PLAYER_FILES or DISC_EXE.fullmatch(name):
                raise ReleaseError(f"stage: {rel} looks like game data or a player's file; a release holds none")
            mode = path.lstat().st_mode
            if stat.S_ISLNK(mode):
                raise ReleaseError(f"stage: {rel} is a symbolic link (the install makes none; none is packaged)")
            if stat.S_ISDIR(mode):
                if rel not in FOLDERS:
                    raise ReleaseError(f"stage: folder {rel} is not one the port's install makes")
                continue
            if not stat.S_ISREG(mode):
                raise ReleaseError(f"stage: {rel} is not a regular file")
            if rel in ENGINE_ALONE:
                raise ReleaseError(f"stage: {rel} belongs to an executable of the Enhanced engine alone; a release "
                                   f"holds one executable, {EXECUTABLE}, with both engines in it (a build with "
                                   "-DXG_ENGINE=both, installed into a new folder)")
            if rel in JP_SCHEMAS and rel not in holds.schemas:
                raise ReleaseError(f"stage: {rel} belongs to an executable of both releases; this build's executable "
                                   "holds one release alone (its XG_BOTH_RELEASES is not on)")
            if rel not in (EXECUTABLE, DESKTOP, ICON, RELEASE) and rel not in LICENCES and rel not in holds.schemas:
                raise ReleaseError(f"stage: {rel} is not a file the port's install makes (only {EXECUTABLE}, "
                                   f"the licences in {DOC}, {ICON}, {DESKTOP}, {RELEASE} and the executable's "
                                   f"{holds.schemas_text})")
            data = path.read_bytes()
            check_game_data(data, rel)
            if rel == EXECUTABLE:
                check_elf(data, rel)
                if not mode & stat.S_IXUSR:
                    raise ReleaseError(f"stage: {rel} is not executable")
            elif rel == RELEASE:
                check_release_file(data, rel)
            elif rel in holds.schemas:
                if data[:8] != SCHEMA_MAGIC or len(data) < 16:
                    raise ReleaseError(f"stage: {rel} is not a state schema in its packed form (XGSCHEMA)")
            else:
                check_licence(data, rel)
            files.append({"rel": rel, "data": data, "sha256": hashlib.sha256(data).hexdigest(),
                          "mode": EXE_MODE if rel == EXECUTABLE else FILE_MODE})
    present = {f["rel"] for f in files}
    need = [EXECUTABLE, DESKTOP, ICON, *(n for n, required in LICENCES.items() if required), *holds.schemas]
    missing = [n for n in need if n not in present]
    if missing:
        each = "each engine of each release" if holds.both_releases else "each engine"
        schemas = f", which installs the state schema of {each}" if any(n in holds.schemas for n in missing) else ""
        raise ReleaseError(f"stage: no {', '.join(missing)} (not a cmake --install of the port's Linux build of "
                           f"{holds.build_text}{schemas})")
    return sorted(files, key=lambda f: f["rel"])


def unchanged(stage: Path, files: list[dict], holds: Holds = ONE_RELEASE) -> None:
    again = read_stage(stage, holds)
    if [(f["rel"], f["sha256"], f["mode"]) for f in again] != [(f["rel"], f["sha256"], f["mode"]) for f in files]:
        raise ReleaseError(f"--stage {stage} changed while it was packaged")


def module_images(ver: str) -> list[Path]:
    """The module images the auditor reads for ver, every one of them required.

    The auditor takes the modules from config/<ver>/disc.yaml by its one-line
    {name: ...} entries (an entry with iso: is <name>.exe, the others <name>.bin)
    and leaves out, silently, an image whose file is missing. This reads the
    list the same way and refuses what would make the two differ: no entry, an
    entry of another form, a name twice, a missing or empty image. The auditor's
    heading must then report this many images (audit_executable), so the two
    readings of the list are compared on every run."""
    listing = CHECKOUT / "config" / ver / "disc.yaml"
    try:
        text = listing.read_text(encoding="utf-8")
    except (OSError, UnicodeDecodeError) as error:
        raise ReleaseError(f"payload audit: no module list {listing} ({error}); nothing written") from error
    entries = IMAGE_ENTRY.findall(text)
    if not entries:
        raise ReleaseError(f"payload audit: {listing} lists no module; nothing written")
    if len(NAME_KEY.findall(text)) != len(entries):
        raise ReleaseError(f"payload audit: {listing} has {len(NAME_KEY.findall(text))} name: keys but "
                           f"{len(entries)} entries of the form the auditor reads; nothing written")
    names = [name for name, _ in entries]
    if len(set(names)) != len(names):
        raise ReleaseError(f"payload audit: {listing} lists a module twice; nothing written")
    folder = CHECKOUT / "disc" / ver
    images = [folder / (f"{name}.exe" if "iso:" in rest else f"{name}.bin") for name, rest in entries]
    gone = [p.name for p in images if not p.is_file() or p.stat().st_size == 0]
    if gone:
        raise ReleaseError(f"payload audit: {len(gone)} of the {len(images)} module images of {listing} are not "
                           f"in {folder} ({', '.join(gone)}): extract the player's disc first "
                           "(tools/extract.py); nothing written")
    return images


def fingerprint(paths: list[Path]) -> list[tuple[str, str]]:
    out = []
    for path in paths:
        try:
            out.append((str(path), hashlib.sha256(path.read_bytes()).hexdigest()))
        except OSError as error:
            raise ReleaseError(f"payload audit: cannot read {path} ({error}); nothing written") from error
    return out


def audit_build(build: Path, ver: str, holds: Holds = ONE_RELEASE) -> Path:
    """The configured CMake build folder of the staged executable, absolute: a build of both engines, of that kind.
    Its cache names ver and XG_ENGINE both; the cache of the build inside it (enhanced/, the Enhanced engine's)
    names ver and XG_ENGINE enhanced. Of a four-part build ver is us, and the caches of the two more inside it
    (jp/ and jp-enhanced/, the Japanese release's engines) name JP and XG_ENGINE original and enhanced."""
    build = Path(os.path.abspath(build))
    if executable_holds(build) != holds:
        raise ReleaseError(f"the build of {EXECUTABLE}, {build}: its XG_BOTH_RELEASES is "
                           + ("not on: a build of one release, not of both" if holds.both_releases else
                              "on: a build of both releases, not of one") + "; nothing written")
    if holds.both_releases and ver != "us":
        raise ReleaseError(f"--ver {ver}: the build of {EXECUTABLE}, {build}, holds both releases (its "
                           "XG_BOTH_RELEASES is on) and is the US build, --ver us; nothing written")
    builds = [(build, ver, ENGINE, "both engines"), (build / "enhanced", ver, ENGINE_INSIDE, "the Enhanced engine")]
    if holds.both_releases:
        builds += [(build / name, "jp", engine, f"the Japanese release's {engine.capitalize()} engine")
                   for name, engine in JP_INSIDE]
    for folder, version, engine, whose in builds:
        what = "its" if folder == build else f"its {folder.name}/"
        cache = folder / "CMakeCache.txt"
        if not cache.is_file() or not (folder / "CMakeFiles").is_dir():
            if folder != build:
                raise ReleaseError(f"the build of {EXECUTABLE}, {build}: no configured build of {whose} in {what} "
                                   "folder (no CMakeCache.txt and CMakeFiles there): not a build of "
                                   f"{holds.build_text}, that was built; nothing written")
            raise ReleaseError(f"the build of {EXECUTABLE}, {build}: not a configured CMake build folder "
                               "(no CMakeCache.txt and CMakeFiles); nothing written")
        text = cache.read_text(encoding="utf-8", errors="replace")
        for key, want in (("XG_VERSION", version), ("XG_ENGINE", engine)):
            found = re.search(rf"^{key}:\w+=(\w+)\s*$", text, re.M)
            if found is None or found.group(1).lower() != want:
                one = (f" (a release's executable holds both engines: configure its build with -DXG_ENGINE={ENGINE})"
                       if key == "XG_ENGINE" and folder == build else "")
                raise ReleaseError(f"the build of {EXECUTABLE}, {build}: {what} CMakeCache.txt has {key} "
                                   f"{found.group(1) if found else 'unset'}, not {want}{one}; nothing written")
    return build


def redact(text: str, copy: Path, rel: str, build: Path) -> str:
    """One line of the auditor's output, without the bytes or the build machine's paths it found."""
    text = BUILD_PATH_LINE.sub(r"\1  [path withheld]", text)
    for folder, name in ((str(copy), rel), (str(build), f"<the build of {rel}>"), (str(CHECKOUT), "<checkout>")):
        text = text.replace(folder, name)
    text = HEX_RUN.sub("[bytes withheld]", text)
    return "".join(c if c.isprintable() else "?" for c in text)


def stop(proc: subprocess.Popen) -> None:
    try:
        os.killpg(proc.pid, signal.SIGKILL)
    except OSError:
        proc.kill()
    try:
        proc.communicate(timeout=10)
    except (subprocess.TimeoutExpired, OSError, ValueError):
        pass


def audit_executable(f: dict, build: Path, ver: str, images: int, scratch: Path, holds: Holds = ONE_RELEASE) -> str:
    """The auditor's verdict on the executable's bytes, audited as an executable of that kind: its "payload ok"
    line, or ReleaseError."""
    rel = f["rel"]
    copy = scratch / PurePosixPath(rel).name
    copy.write_bytes(f["data"])
    os.chmod(copy, 0o500)
    if not sys.executable:
        raise ReleaseError(f"payload audit of {rel}: this Python does not know its own path")
    argv = [sys.executable, "-E", "-s", "-B", str(AUDITOR), "--exe", str(copy), "--build", str(build), "--ver", ver,
            "--dist"]
    try:
        proc = subprocess.Popen(argv, cwd=CHECKOUT, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, start_new_session=True)
    except OSError as error:
        raise ReleaseError(f"payload audit of {rel}: the auditor could not be started ({error})") from error
    try:
        out, err = proc.communicate(timeout=AUDIT_TIMEOUT)
    except subprocess.TimeoutExpired as error:
        stop(proc)
        raise ReleaseError(f"payload audit of {rel}: no verdict in {AUDIT_TIMEOUT} s; stopped") from error
    except BaseException:
        stop(proc)
        raise
    lines = out.decode("utf-8", "replace").splitlines()
    heading = AUDIT_HEADING.fullmatch(lines[0]) if lines else None
    if hashlib.sha256(copy.read_bytes()).hexdigest() != f["sha256"]:
        why = "the audited copy changed during its audit"
    elif proc.returncode != 0:
        why = f"the auditor exited {proc.returncode}"
    elif heading is None:
        why = "the auditor's output has no heading"
    elif heading.group(1) != str(copy) or heading.group(2) != holds.heading(ver):
        why = f"the auditor's heading names another executable or version, not this one and {holds.heading(ver)}"
    elif heading.group(3) != f", {holds.engines}":
        why = f"the auditor did not audit it as an executable with {holds.engines}"
    elif int(heading.group(4)) != images:
        why = f"the auditor read {int(heading.group(4))} module images, not all {images}"
    elif int(heading.group(5)) != AUDIT_MIN_RUN:
        why = f"the auditor looked for runs of {int(heading.group(5))} bytes, not {AUDIT_MIN_RUN}"
    elif len(lines) != 2 or not AUDIT_OK.fullmatch(lines[1]):
        why = "the auditor's output is not its heading and one clean \"payload ok\" line"
    elif err:
        why = "the auditor wrote to stderr"
    else:
        return f"{rel} ({holds.heading(ver)}, sha256 {f['sha256']}): all {images} module images read; {lines[1]}"
    said = [redact(line, copy, rel, build) for line in lines[-30:] + err.decode("utf-8", "replace").splitlines()[-5:]]
    raise ReleaseError(f"payload audit of {rel} FAILED: {why}" + "".join(f"\n    | {line}" for line in said))


def check_schemas(files: list[dict], holds: Holds = ONE_RELEASE) -> list[str]:
    """Each of the staged state schemas (two, or a four-part build's four) against the executable's bytes
    (tools/state_schema.py --verify --stripped), one run per schema, each on copies of its own: their verdict
    lines, or ReleaseError if any failed."""
    absent = [str(p) for p in SCHEMA_TOOL_FILES if not p.is_file()]
    if absent:
        raise ReleaseError(f"state schemas: no {', '.join(absent)}: run packaging/linux_release.py from a checkout "
                           "of the port; nothing written")
    by_rel = {f["rel"]: f for f in files}
    passed, failed = [], []
    for schema in holds.schemas:
        if schema not in by_rel:
            failed.append(f"state schema {schema}: not in the stage")
            continue
        scratch = Path(tempfile.mkdtemp(prefix="xenogears-pc-schema-"))
        try:
            copies = []
            for rel in (EXECUTABLE, schema):
                copy = scratch / PurePosixPath(rel).name
                copy.write_bytes(by_rel[rel]["data"])
                os.chmod(copy, 0o400)
                copies.append(copy)
            argv = [sys.executable, "-E", "-s", "-B", str(SCHEMA_TOOL), "--verify", str(copies[1]), "--image",
                    str(copies[0]), "--stripped"]
            try:
                done = subprocess.run(argv, cwd=CHECKOUT, stdin=subprocess.DEVNULL, capture_output=True,
                                      timeout=SCHEMA_TIMEOUT)
            except (OSError, subprocess.TimeoutExpired) as error:
                failed.append(f"state schema {schema}: tools/state_schema.py --verify did not finish ({error})")
                continue
            said = (done.stdout + done.stderr).decode("utf-8", "replace").replace(str(scratch) + "/", "").strip()
            if done.returncode != 0 or any(hashlib.sha256(c.read_bytes()).hexdigest() != by_rel[r]["sha256"]
                                           for c, r in zip(copies, (EXECUTABLE, schema))):
                failed.append(f"state schema {schema} FAILED against {EXECUTABLE}: {said[-600:]}")
            else:
                passed.append(f"{schema}: {said.splitlines()[-1] if said else 'verified'}")
        finally:
            shutil.rmtree(scratch, ignore_errors=True)
            if os.path.lexists(scratch):
                failed.append(f"state schema {schema}: the temporary folder {scratch} could not be removed")
    if failed or len(passed) != len(holds.schemas):
        raise ReleaseError("\n".join(failed + ["the state schemas did not all pass; nothing written"]))
    return passed


def audit(files: list[dict], build: Path, ver: str, holds: Holds = ONE_RELEASE) -> list[str]:
    """The staged executable through this checkout's auditor, once, against the module images of every release it
    holds; its verdict, or ReleaseError if it failed."""
    absent = [str(p) for p in AUDITOR_FILES if not p.is_file()]
    if absent:
        raise ReleaseError(f"payload audit: no {', '.join(absent)}: run packaging/linux_release.py from a checkout "
                           "of the port; nothing written")
    releases = holds.releases(ver)
    images = [image for release in releases for image in module_images(release)]
    inputs = [*AUDITOR_FILES, *(CHECKOUT / "config" / release / "disc.yaml" for release in releases), *images]
    before = fingerprint(inputs)
    passed, failed = [], []
    scratch = Path(tempfile.mkdtemp(prefix="xenogears-pc-audit-"))
    try:
        for f in files:
            if f["rel"] == EXECUTABLE:
                try:
                    passed.append(audit_executable(f, build, ver, len(images), scratch, holds))
                except (ReleaseError, OSError) as error:
                    failed.append(str(error))
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
    if os.path.lexists(scratch):
        failed.append(f"payload audit: the temporary folder {scratch} could not be removed")
    if not failed and fingerprint(inputs) != before:
        failed.append("payload audit: the auditor, the module list or an image changed during the audit")
    if failed or not passed:
        raise ReleaseError("\n".join(failed + ["the payload audit did not pass the executable; nothing written"]))
    return passed


def entry(name: str, kind: bytes, mode: int, size: int = 0) -> tarfile.TarInfo:
    info = tarfile.TarInfo(name)
    info.type, info.mode, info.size = kind, mode, size
    info.uid = info.gid = 0
    info.uname = info.gname = ""
    info.mtime = 0
    return info


def write_tarball(out, folder: str, files: list[dict], folders: tuple[str, ...] = FOLDERS) -> None:
    """The tarball's bytes into out: the folder, the stage's folders (in the order of folders), then its files,
    by name."""
    top = PurePosixPath(folder)
    used = {p.as_posix() for f in files for p in PurePosixPath(f["rel"]).parents if p != PurePosixPath(".")}
    with gzip.GzipFile(filename="", mode="wb", fileobj=out, compresslevel=9, mtime=0) as gz:
        with tarfile.open(fileobj=gz, mode="w", format=tarfile.PAX_FORMAT) as tar:
            for rel in ["."] + [d for d in folders if d in used]:
                tar.addfile(entry((top / rel).as_posix(), tarfile.DIRTYPE, DIR_MODE))
            for f in files:
                tar.addfile(entry((top / f["rel"]).as_posix(), tarfile.REGTYPE, f["mode"], len(f["data"])),
                            io.BytesIO(f["data"]))


def publish(tmp: Path, dest: Path, written: list[Path]) -> None:
    """tmp's file under dest as a new name: never one already there, even one that appeared meanwhile."""
    try:
        os.link(tmp, dest)
    except FileExistsError as error:
        raise ReleaseError(f"{dest} appeared while packaging; it is not overwritten") from error
    except OSError:  # a file system without hard links: copy into a new file
        data = tmp.read_bytes()
        try:
            f = dest.open("xb")
        except FileExistsError as error:
            raise ReleaseError(f"{dest} appeared while packaging; it is not overwritten") from error
        written.append(dest)
        with f:
            f.write(data)
        os.chmod(dest, FILE_MODE)
        return
    written.append(dest)


def new_temp(out_dir: Path, name: str, temps: list[Path]) -> tuple[int, Path]:
    fd, tmp = tempfile.mkstemp(dir=out_dir, prefix=f".{name}.", suffix=".part")
    temps.append(Path(tmp))
    try:
        os.chmod(tmp, FILE_MODE)
    except BaseException:
        os.close(fd)
        raise
    return fd, Path(tmp)


def undo(written: list[Path], temps: list[Path], made: list[Path], out_dir: Path) -> str:
    """Remove what this run wrote and the folders it made; say what it did and what is left."""
    removed, gone, left = [], [], []
    for path in temps:
        try:
            path.unlink(missing_ok=True)
        except OSError as error:
            left.append(f"{path} ({error})")
    for path in reversed(written):
        try:
            path.unlink()
            removed.append(path.name)
        except OSError as error:
            left.append(f"{path} ({error})")
    for folder in made:  # deepest first
        try:
            folder.rmdir()
            gone.append(str(folder))
        except OSError as error:
            left.append(f"the folder {folder} ({error})")
    notes = [f"wrote and then removed {', '.join(reversed(removed))}"] if removed else []
    notes += [f"made and then removed the folder {', '.join(gone)}"] if gone else []
    notes += [f"left behind {', '.join(left)}"] if left else []
    return "; ".join(notes) or f"no asset written in {out_dir}"


def package(tag: str, stage: Path, out_dir: Path, ver: str, build: Path) -> dict:
    """The tarball of one stage and its .sha256, written into out_dir as new files once the executable passed its
    audit and each of its state schemas its check. The build's cache says which kind of executable it is."""
    names = release_names(tag)
    holds = executable_holds(build)
    files = read_stage(stage, holds)
    if ver not in VERSIONS:
        raise ReleaseError(f"--ver {ver!r} is not one of {', '.join(VERSIONS)}; nothing written")
    packed = tarball_files(files, names["version"], holds.releases(ver))
    build = audit_build(build, ver, holds)
    stage_real, out_real = stage.resolve(), out_dir.resolve()
    if out_real.is_relative_to(stage_real):
        raise ReleaseError(f"--out-dir {out_dir} is inside the stage; nothing written")
    if stage_real.is_relative_to(out_real):
        raise ReleaseError(f"--stage {stage} is inside --out-dir {out_dir}; nothing written")
    if os.path.lexists(out_dir) and not out_dir.is_dir():
        raise ReleaseError(f"--out-dir {out_dir}: not a folder; nothing written")
    final = [out_dir / names["tarball"], out_dir / names["sha256"]]
    taken = [p.name for p in final if os.path.lexists(p)]
    if taken:
        raise ReleaseError(f"--out-dir {out_dir} already holds {', '.join(taken)}; nothing is overwritten "
                           "(move them, or choose another folder); nothing written")
    audits = audit(files, build, ver, holds)
    schemas = check_schemas(files, holds)
    try:
        unchanged(stage, files, holds)
    except ReleaseError as error:
        raise ReleaseError(f"{error} (after its payload audit); nothing written") from error
    made, here = [], out_dir.absolute()
    while not os.path.lexists(here):
        made.append(here)
        here = here.parent
    written: list[Path] = []
    temps: list[Path] = []
    try:
        out_dir.mkdir(parents=True, exist_ok=True)
        fd, tmp = new_temp(out_dir, names["tarball"], temps)
        with os.fdopen(fd, "wb") as f:
            write_tarball(f, names["folder"], packed)
            f.flush()
            os.fsync(f.fileno())
        unchanged(stage, files, holds)
        publish(tmp, final[0], written)
        tmp.unlink()
        digest = hashlib.sha256(final[0].read_bytes()).hexdigest()
        line = f"{digest}  {names['tarball']}\n".encode()
        fd, tmp = new_temp(out_dir, names["sha256"], temps)
        with os.fdopen(fd, "wb") as f:
            f.write(line)
            f.flush()
            os.fsync(f.fileno())
        publish(tmp, final[1], written)
        tmp.unlink()
        if final[1].read_bytes() != line or hashlib.sha256(final[0].read_bytes()).hexdigest() != digest:
            raise ReleaseError(f"{final[0].name}: its bytes or its sum changed after they were written")
    except (ReleaseError, OSError) as error:
        raise ReleaseError(f"{error}; {undo(written, temps, made, out_dir)}") from error
    return {"audit": audits, "schema": schemas, "tarball": str(final[0]), "sha256": str(final[1]), "digest": digest}


PACKAGE_SCOPE = ("the packaging step only: the Linux tarball and its .sha256 from a final installed stage, written "
                 "only after this checkout's tools/payloadcheck.py passed the executable in it; not the port's "
                 "compilation, dependency fetching, signing, the .deb or Windows assets, the SBOM, an upload, or an "
                 "install and start. The stage checks and the payload audit have limits (runs of the module images "
                 "in the executable, as that auditor finds them) and do not clear the assets for upload by "
                 "themselves")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = ap.add_subparsers(dest="command", required=True)
    p = sub.add_parser("names", help="the version, folder and asset names of a tag")
    p.add_argument("--tag", required=True, help="the release tag, vYYYY.MM.N or vYYYY.MM.DD.R")
    p = sub.add_parser("package", help="the tarball and its .sha256 (" + PACKAGE_SCOPE + ")",
                       description="package: " + PACKAGE_SCOPE + ". The stage is what cmake --install --prefix "
                       "<stage> writes for the port's Linux Release build of both engines (-DXG_ENGINE=both): the "
                       "one executable, " + EXECUTABLE + ", its desktop entry and icon, the state schema of each "
                       "engine in share/xenogears-pc and the licences in " + DOC + ". Of a build that also has "
                       "-DXG_BOTH_RELEASES=ON (its CMakeCache.txt says so) the one executable holds both engines of "
                       "the US and the Japanese release, and the stage the state schema of each engine of each "
                       "release. The two assets are "
                       "written into --out-dir as new files; it refuses a folder already holding either.")
    p.add_argument("--tag", required=True, help="the release tag, vYYYY.MM.N or vYYYY.MM.DD.R")
    p.add_argument("--stage", type=Path, required=True, help="the installed prefix, final (only read)")
    p.add_argument("--out-dir", type=Path, required=True, help="where the two assets go (made if missing)")
    p.add_argument("--ver", choices=VERSIONS, required=True,
                   help="the game version the engines were built for; its extracted module images are audited against. "
                        "us for a build of both releases (-DXG_BOTH_RELEASES=ON), audited against the images of both")
    p.add_argument("--build", type=Path, required=True,
                   help="the configured CMake build folder " + EXECUTABLE + " was linked in: the build of both "
                        "engines (-DXG_ENGINE=both, the Enhanced engine built in its enhanced/ folder), of one release "
                        "or, with -DXG_BOTH_RELEASES=ON, of both (the Japanese release's engines built in its jp/ and "
                        "jp-enhanced/ folders), configured with -DXG_DIST=ON (only read)")
    args = ap.parse_args(argv)
    try:
        if args.command == "names":
            for key, value in release_names(args.tag).items():
                print(f"{key}={value}")
        else:
            result = package(args.tag, args.stage, args.out_dir, args.ver, args.build)
            for key, value in result.items():
                for item in value if isinstance(value, list) else [value]:
                    print(f"{key}={item}")
            print(f"scope={PACKAGE_SCOPE}")
    except (ReleaseError, OSError) as error:
        print(f"linux_release: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
