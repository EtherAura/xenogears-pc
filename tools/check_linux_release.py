#!/usr/bin/env python3
"""Checks packaging/linux_release.py (the Linux release tarball, its .sha256 and its payload audit).

    python tools/check_linux_release.py --ver us

The helper is copied into temporary public layouts (packaging/ and tools/ of a
fresh folder whose name has a space) and run from another folder with
python -I and a minimal environment, as a public checkout runs it. Its stages
are SYNTHETIC FIXTURES laid out by the install rules of port/cmake/deb.cmake.
Three kinds of test, kept apart:

  STUB AUDITOR (plumbing only). tools/payloadcheck.py of the layout is a stub
    that logs how it was run and answers as the test tells it; the
    "executable" is a bare x86-64 ELF header and a marker, and its "builds"
    are the two CMake caches of a build of both engines. They prove the
    packaging logic and the audit's plumbing (names, layout, modes, refusals,
    sums, cleanup, repeatability; the argv, the folder, the closed input, the
    order, each refusal), not the auditor.
  REAL AUDITOR, SYNTHETIC IMAGES. The repository's unchanged
    tools/payloadcheck.py, payload_pe.py, payload_elf.py, engine_part.py and
    payload_allow.txt, with module images that are hash streams and
    executables compiled here from a few lines of C, each laid out as the
    port's build of both engines lays one out (two parts, engine-original.o
    and engine-enhanced.o, each from an object of its own build folder, linked
    with a main; the link map beside it), some holding 96 bytes of a synthetic
    image in one part or in neither: the real auditor passes and refuses
    through the helper.
  REAL MODULE LISTS, SYNTHETIC IMAGES. The real config/us and config/jp
    disc.yaml (text, no game bytes) with a synthetic file for every name: the
    helper's reading of each list is the unchanged auditor's (the same files,
    the same count, in process and through the command), a missing image is
    refused, entries of another form are refused.

The staged executable has two state schemas, one per engine
(share/xenogears-pc/xenogears.xgschema and xenogears-enhanced.xgschema,
port/CMakeLists.txt XG_STATE_SCHEMA), each checked against it by a run of its
own. With the stub auditor the layout's tools/state_schema.py is a STUB SCHEMA
CHECK too (it logs how it was run and answers as told); with the real auditor
it is the repository's, and each compiled executable gets two schemas made here
naming its image (its identity, as the port computes it): one of another image,
one naming an absolute path and an executable that keeps debug information are
refused.

A stage of the layout with an executable per engine (bin/xenogears-enhanced,
its desktop entry), a build of one engine and the option --enhanced-build are
refused.

None of this is a REAL build audited against a REAL disc: that needs a
player's disc and is not a gate. No game bytes are read or written here.

Each archive is opened and checked independently of the helper (names, types,
modes, owners, times, bytes); the .sha256 is checked against the archive's
bytes and by sha256sum -c when it is installed. Production guards are disabled
in copies of the helper, to show the checks here catch them. The assets do not
depend on the version (--ver is accepted for the gate's calling convention).
Exit status 1 on any failure.
"""
from __future__ import annotations

import argparse
import ast
import contextlib
import gzip
import hashlib
import importlib.util
import io
import json
import os
import re
import shutil
import stat
import struct
import subprocess
import sys
import tarfile
import tempfile
import time
import types
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HELPER = ROOT / "tools/publish/repo-port/packaging/linux_release.py"
AUDITOR_FILES = ("payloadcheck.py", "payload_pe.py", "payload_elf.py", "engine_part.py", "payload_allow.txt")
DOC = "share/doc/xenogears-pc"
ICON = "share/icons/hicolor/scalable/apps/xenogears.svg"
DESKTOP = "share/applications/xenogears.desktop"
RELEASE = "share/xenogears-pc/release.txt"  # what the in-app updater reads (port/src/system/release.h)
SCHEMA_DIR = "share/xenogears-pc"  # the executable's two state schemas, one per engine (port/cmake/deb.cmake)
SCHEMAS = {"original": "xenogears.xgschema", "enhanced": "xenogears-enhanced.xgschema"}  # by engine, in SCHEMA_DIR
# The schema check and the modules it imports (engine_part.py too, which is among the auditor's files above).
SCHEMA_FILES = ("state_schema.py", "statecheck.py", "statecanon.py")
# What a release with an executable per engine held for the Enhanced engine: refused in a stage now.
ENGINE_ALONE = ("bin/xenogears-enhanced", "share/applications/xenogears-enhanced.desktop")
LICENCES = ("COPYING", "LICENSE-Jukebox-font.txt", "LICENSE-imgui.txt", "LICENSE-glslang.txt", "LICENSE-dav1d.txt")
ENV = {"PATH": "/usr/bin:/bin", "LC_ALL": "C"}  # main() adds a private TMPDIR
FAILURES: list[str] = []

# SYNTHETIC FIXTURE: a module list in the form of config/<ver>/disc.yaml.
LIST = ("# SYNTHETIC FIXTURE module list\nfiles:\n"
        "  - {name: main, iso: FIXTURE.00, vram: 0x80010000, sha1: 0}\n"
        "  - {name: alpha, dir: 0x01, file: 0x0D, lzss: true, sha1: 0}\n"
        "  - {name: beta,  dir: 0x01, file: 0x0E, sha1: 0}\n")
LIST_FILES = ("main.exe", "alpha.bin", "beta.bin")

STUB = r'''#!/usr/bin/env python3
"""STUB AUDITOR: test plumbing only, not tools/payloadcheck.py. Logs how it was run, answers as told."""
import hashlib, json, os, sys, time
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent
CONTROL = Path(@CONTROL@)
a = sys.argv[1:]
exe, build, ver = a[a.index("--exe") + 1], a[a.index("--build") + 1], a[a.index("--ver") + 1]
mode = json.loads((CONTROL / "mode.json").read_text())
try:
    stdin = sys.stdin.read()
except Exception as error:
    stdin = repr(error)
with (CONTROL / "log.jsonl").open("a") as f:
    f.write(json.dumps({
        "argv": sys.argv, "cwd": os.getcwd(), "stdin": stdin,
        "flags": [sys.flags.ignore_environment, sys.flags.no_user_site, sys.flags.dont_write_bytecode],
        "sha256": hashlib.sha256(Path(exe).read_bytes()).hexdigest(), "mode": os.stat(exe).st_mode & 0o777,
        "watch": [os.path.lexists(p) for p in mode.get("watch", [])]}) + "\n")
how = mode.get(os.path.basename(exe), "ok")
images = len(list((ROOT / "disc" / ver).iterdir())) - (how == "partial")
if how == "sleep":
    time.sleep(40)
if how == "crash":
    sys.exit(3)
if how == "usage":
    print("payload: no version")
    sys.exit(2)
if how == "mutate-copy":
    os.chmod(exe, 0o700)
    open(exe, "ab").write(b"changed")
if how == "mutate-stage":
    open(mode["stage_exe"], "ab").write(b"changed")
if how == "mutate-input":
    open(ROOT / "tools" / "payload_allow.txt", "a").write("# changed\n")
engines = "" if how == "one-engine" else ", both engines"  # as the auditor says of a build of both engines
print(f"retail module data in {exe} ({'JP' if how == 'other-version' else ver.upper()}{engines}): {images} module "
      f"images, runs of >= {8 if how == 'short-runs' else 16} bytes")
if how == "no-summary":
    sys.exit(0)
if how in ("fail", "fail-exit0"):
    print("  generated      96 bytes     1 runs  gen/alpha.c")
    print("            exe+0x1000 96 bytes: " + "5ec2e7a1" * 6)
    print("payload FAIL: generated 1 runs/96 bytes, port 0/0, other 0/0; library 0/0; allowed 0/0, "
          "symbol names 0/0, src (game C's own data) 0/0")
    sys.exit(0 if how == "fail-exit0" else 1)
if how == "extra-line":
    print("  over budget: port/src/fixture.c: 40 bytes, tools/payload_allow.txt allows 20")
if how == "dirty-ok":
    print("payload ok: generated 0 runs/0 bytes, port 1/20, other 0/0; library 0/0; allowed 0/0, "
          "symbol names 0/0, src (game C's own data) 0/0")
    sys.exit(0)
print("payload ok: generated 0 runs/0 bytes, port 0/0, other 0/0; library 0/0; allowed 2/40, "
      "symbol names 3/60, src (game C's own data) 0/0")
'''


SCHEMA_STUB = r'''#!/usr/bin/env python3
"""STUB SCHEMA CHECK: test plumbing only, not tools/state_schema.py. Logs how it was run, answers as told."""
import hashlib, json, os, sys
from pathlib import Path
CONTROL = Path(@CONTROL@)
a = sys.argv[1:]
packed, image = a[a.index("--verify") + 1], a[a.index("--image") + 1]
mode = json.loads((CONTROL / "mode.json").read_text())
with (CONTROL / "schema.jsonl").open("a") as f:
    f.write(json.dumps({"argv": sys.argv, "cwd": os.getcwd(), "stdin": sys.stdin.read(),
                        "flags": [sys.flags.ignore_environment, sys.flags.no_user_site, sys.flags.dont_write_bytecode],
                        "image": hashlib.sha256(Path(image).read_bytes()).hexdigest(),
                        "schema": hashlib.sha256(Path(packed).read_bytes()).hexdigest()}) + "\n")
if mode.get("schema") == os.path.basename(packed):
    print(f"state_schema: {os.path.basename(packed)}: it was read from another image (fixture)", file=sys.stderr)
    sys.exit(1)
print(f"state-schema: {os.path.basename(packed)} describes {os.path.basename(image)} (STUB), stripped")
'''


def fixture_schema(name: str) -> bytes:
    """SYNTHETIC FIXTURE: a state schema's packed form ("XGSCHEMA", a size) holding no schema."""
    return b"XGSCHEMA" + bytes(8) + b"SYNTHETIC FIXTURE, not a state schema: " + name.encode() + b"\n"


def real_schema(exe: Path, engine: str) -> bytes:
    """A packed state schema naming exe's image (tools/state_schema.py image_identity, stripped_read_only,
    statecheck.schema_file): what tools/state_schema.py --verify reads of it. engine: whose it stands for (the two
    schemas of one executable name the same image; the fixture's differ by this label only)."""
    sys.path.insert(0, str(ROOT / "tools"))
    try:
        import state_schema
        import statecheck
    finally:
        sys.path.remove(str(ROOT / "tools"))
    text = json.dumps({"version": "us", "exe": exe.name, "image": state_schema.image_identity(exe),
                       "fixture": f"SYNTHETIC FIXTURE, the {engine} engine's", "variables": [],
                       "ro": state_schema.stripped_read_only(exe)})
    return statecheck.schema_file(text.encode())


def check(ok: bool, what: str) -> bool:
    if not ok:
        FAILURES.append(what)
        print(f"FAIL: {what}")
    return bool(ok)


def fake_elf(marker: bytes, machine: int = 62, e_type: int = 3, interp: bool = True) -> bytes:
    """SYNTHETIC FIXTURE: an ELF64 header and one program header, then a marker; not a program."""
    ident = b"\x7fELF" + bytes([2, 1, 1, 0]) + bytes(8)
    head = ident + struct.pack("<HHIQQQIHHHHHH", e_type, machine, 1, 0, 64, 0, 0, 64, 56, 1, 0, 0, 0)
    ph = struct.pack("<IIQQQQQQ", 3 if interp else 1, 4, 120, 0, 0, 0, 0, 1)
    return head + ph + b"SYNTHETIC FIXTURE, not a release executable: " + marker + b"\n"


def desktop_entry(exe: str) -> bytes:
    """SYNTHETIC FIXTURE: a desktop entry that starts exe."""
    return f"[Desktop Entry]\nType=Application\nName=Xenogears\nExec={exe}\nIcon=xenogears\n".encode()


def make_stage(path: Path, optional: bool = True, release: str | None = "2026.11.0") -> Path:
    """SYNTHETIC FIXTURE: the layout cmake --install gives the Linux build of both engines (port/cmake/deb.cmake):
    the one executable, its desktop entry and icon, the two engines' state schemas and the licences; with release,
    the .deb's release.txt of that version (the release's stage is the .deb's files)."""
    (path / "bin").mkdir(parents=True)
    (path / DOC).mkdir(parents=True)
    if release is not None:
        (path / RELEASE).parent.mkdir(parents=True)
        (path / RELEASE).write_text(f"version={release}\nkind=deb\n", encoding="utf-8")
        os.chmod(path / RELEASE, 0o644)
    (path / SCHEMA_DIR).mkdir(parents=True, exist_ok=True)
    (path / DESKTOP).parent.mkdir(parents=True, exist_ok=True)
    (path / ICON).parent.mkdir(parents=True, exist_ok=True)
    (path / ICON).write_text('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 32 32"/>\n', encoding="utf-8")
    os.chmod(path / ICON, 0o644)
    (path / "bin" / "xenogears").write_bytes(fake_elf(b"xenogears"))
    os.chmod(path / "bin" / "xenogears", 0o755)
    (path / DESKTOP).write_bytes(desktop_entry("xenogears"))
    os.chmod(path / DESKTOP, 0o644)
    for schema in SCHEMAS.values():
        (path / SCHEMA_DIR / schema).write_bytes(fixture_schema(schema))
        os.chmod(path / SCHEMA_DIR / schema, 0o644)
    for name in LICENCES if optional else LICENCES[:3]:
        (path / DOC / name).write_text(f"SYNTHETIC FIXTURE licence text: {name}\n", encoding="utf-8")
        os.chmod(path / DOC / name, 0o644)
    return path


def stream(seed: str, size: int = 4096) -> bytes:
    """SYNTHETIC FIXTURE: bytes of a hash stream, standing in for a module image."""
    out, i = b"", 0
    while len(out) < size:
        out += hashlib.sha256(f"SYNTHETIC FIXTURE {seed} {i}".encode()).digest()
        i += 1
    return out[:size]


def make_build(path: Path, ver: str = "US", engine: str = "both", dist: str | None = "ON", home: str | None = None,
               inside: str | None = "enhanced", inside_ver: str | None = None) -> Path:
    """SYNTHETIC FIXTURE: what the helper needs of a configured CMake build folder of both engines (no objects):
    its cache and that of the build inside it (enhanced/, which builds the Enhanced engine; none when inside is
    None); a build to hand out (XG_DIST) unless dist is None (unset) or another value."""
    for folder, value, version in ((path, engine, ver), (path / "enhanced", inside, inside_ver or ver)):
        if value is not None:
            (folder / "CMakeFiles").mkdir(parents=True)
            (folder / "CMakeCache.txt").write_text(
                f"# SYNTHETIC FIXTURE\nXG_ENGINE:STRING={value}\nXG_VERSION:STRING={version}\n"
                + ("XG_ENGINE_PART:BOOL=ON\n" if folder != path else "")
                + (f"XG_DIST:BOOL={dist}\n" if dist is not None else "")
                + (f"CMAKE_HOME_DIRECTORY:INTERNAL={home}/port\n" if home else ""))
    return path


def make_layout(path: Path, auditor: str, control: Path | None = None, ver: str = "us", listing: str = LIST,
                images: tuple[str, ...] = LIST_FILES) -> Path:
    """A public checkout's files the package command reads: the helper, an auditor ("stub" or "real": the
    repository's unchanged files), a module list and SYNTHETIC images."""
    (path / "packaging").mkdir(parents=True)
    shutil.copy2(HELPER, path / "packaging" / "linux_release.py")
    (path / "tools").mkdir()
    if auditor == "stub":
        (path / "tools" / "payloadcheck.py").write_text(STUB.replace("@CONTROL@", repr(str(control))))
        (path / "tools" / "payload_pe.py").write_text("# STUB AUDITOR's module: plumbing only\n")
        (path / "tools" / "payload_elf.py").write_text("# STUB AUDITOR's module: plumbing only\n")
        (path / "tools" / "engine_part.py").write_text("# STUB AUDITOR's module: plumbing only\n")
        (path / "tools" / "payload_allow.txt").write_text("# STUB AUDITOR's allowance file: plumbing only\n")
        (path / "tools" / "state_schema.py").write_text(SCHEMA_STUB.replace("@CONTROL@", repr(str(control))))
        (path / "tools" / "statecheck.py").write_text("# STUB SCHEMA CHECK's module: plumbing only\n")
        (path / "tools" / "statecanon.py").write_text("# STUB SCHEMA CHECK's module: plumbing only\n")
    else:
        for name in AUDITOR_FILES + SCHEMA_FILES:
            shutil.copy2(ROOT / "tools" / name, path / "tools" / name)
    (path / "config" / ver).mkdir(parents=True)
    (path / "config" / ver / "disc.yaml").write_text(listing)
    (path / "disc" / ver).mkdir(parents=True)
    for name in images:
        (path / "disc" / ver / name).write_bytes(stream(f"image {name}"))
    return path


class Stub:
    """The STUB AUDITOR's control folder: what it answers (xenogears=...: by the executable's name; schema=...: the
    schema's file name the STUB SCHEMA CHECK refuses) and what it logged."""

    def __init__(self, control: Path):
        self.control = control
        control.mkdir()
        self.set()

    def set(self, **mode) -> None:
        (self.control / "mode.json").write_text(json.dumps(mode))
        (self.control / "log.jsonl").write_text("")
        (self.control / "schema.jsonl").write_text("")

    def log(self) -> list[dict]:
        return [json.loads(line) for line in (self.control / "log.jsonl").read_text().splitlines()]

    def schema_log(self) -> list[dict]:
        """The STUB SCHEMA CHECK's runs since the last set()."""
        p = self.control / "schema.jsonl"
        return [json.loads(line) for line in p.read_text().splitlines()] if p.exists() else []


def snapshot(path: Path, root: bool = True) -> dict | None:
    """Every entry under path (and path itself if root): its lstat mode, time, and bytes or link target."""
    if not os.path.lexists(path):
        return None
    st = path.lstat()
    out = {".": (st.st_mode, st.st_mtime_ns)} if root else {}
    if not path.is_dir() or path.is_symlink():
        return out | {"": (path.read_bytes() if path.is_file() else None,)}
    for here, dirs, files in os.walk(path):
        for name in dirs + files:
            p = Path(here) / name
            st = p.lstat()
            if stat.S_ISLNK(st.st_mode):
                body = ("link", os.readlink(p))
            elif stat.S_ISREG(st.st_mode):
                body = ("file", p.read_bytes())
            else:
                body = ("other",)
            out[p.relative_to(path).as_posix()] = (st.st_mode, st.st_mtime_ns, body)
    return out


class Cli:
    def __init__(self, helper: Path, cwd: Path, env: dict | None = None, isolated: bool = True):
        self.helper, self.cwd, self.env, self.isolated = helper, cwd, env, isolated

    def __call__(self, *args: str | Path) -> subprocess.CompletedProcess:
        python = [sys.executable, "-I"] if self.isolated else [sys.executable]
        return subprocess.run([*python, str(self.helper), *map(str, args)], cwd=self.cwd, env=self.env or ENV,
                              capture_output=True, text=True, timeout=300)


def names_of(version: str) -> tuple[str, str, str]:
    folder = f"xenogears-pc-{version}-linux-x86_64"
    return folder, f"{folder}.tar.gz", f"{folder}.tar.gz.sha256"


def inspect(archive: Path, stage: Path, folder: str, label: str) -> None:
    """The archive, read without the helper: exactly the stage's files under folder, with the promised metadata."""
    raw = archive.read_bytes()
    check(raw[:3] == b"\x1f\x8b\x08", f"{label}: gzip magic")
    check(raw[3] & 0x08 == 0 and raw[4:8] == bytes(4), f"{label}: gzip header has a name or a time")
    want = {folder: ("dir", 0o755, None)}
    for here, dirs, files in os.walk(stage):
        for name in dirs:
            want[f"{folder}/{(Path(here) / name).relative_to(stage).as_posix()}"] = ("dir", 0o755, None)
        for name in files:
            rel = (Path(here) / name).relative_to(stage).as_posix()
            want[f"{folder}/{rel}"] = ("file", 0o755 if rel.startswith("bin/") else 0o644,
                                       (Path(here) / name).read_bytes())
    # The tarball's own release.txt, whatever the stage's: its version, kind=tarball.
    version = folder.removeprefix("xenogears-pc-").removesuffix("-linux-x86_64")
    want[f"{folder}/share/xenogears-pc"] = ("dir", 0o755, None)
    want[f"{folder}/{RELEASE}"] = ("file", 0o644, f"version={version}\nkind=tarball\n".encode())
    seen = []
    with tarfile.open(archive, "r:gz") as tar:
        for m in tar.getmembers():
            seen.append(m.name)
            parts = m.name.split("/")
            check(not m.name.startswith("/") and ".." not in parts and "." not in parts and parts[0] == folder,
                  f"{label}: unsafe or rootless name {m.name!r}")
            check(m.isdir() or m.isfile(), f"{label}: {m.name} is neither a folder nor a regular file")
            check(m.uid == 0 and m.gid == 0 and m.uname == "" and m.gname == "", f"{label}: {m.name} owner")
            check(m.mtime == 0, f"{label}: {m.name} time {m.mtime}")
            check(not m.pax_headers, f"{label}: {m.name} pax headers {m.pax_headers}")
            exp = want.get(m.name)
            if not check(exp is not None, f"{label}: {m.name} is not in the stage"):
                continue
            check(("dir" if m.isdir() else "file") == exp[0], f"{label}: {m.name} type")
            check(stat.S_IMODE(m.mode) == exp[1], f"{label}: {m.name} mode {oct(m.mode)}, not {oct(exp[1])}")
            if m.isfile():
                check(tar.extractfile(m).read() == exp[2], f"{label}: {m.name} bytes differ from the stage's")
    check(sorted(seen) == sorted(want), f"{label}: members {sorted(seen)} are not the stage's {sorted(want)}")
    check(len(seen) == len(set(seen)), f"{label}: a member appears twice")
    tool = shutil.which("tar")
    if tool:  # a second reader: GNU tar's listing, its modes and owners
        r = subprocess.run([tool, "--numeric-owner", "-tvzf", str(archive)], capture_output=True, text=True,
                           env=ENV)
        lines = r.stdout.splitlines()
        check(r.returncode == 0 and len(lines) == len(want), f"{label}: tar -tvzf: {r.returncode} {r.stderr}")
        for line in lines:
            fields = line.split()
            name = fields[-1].rstrip("/")
            exp = want.get(name)
            mode = {("dir", 0o755): "drwxr-xr-x", ("file", 0o755): "-rwxr-xr-x", ("file", 0o644): "-rw-r--r--"}
            check(exp is not None and fields[0] == mode[exp[:2]] and fields[1] == "0/0",
                  f"{label}: tar lists {line!r}")
    else:
        print(f"note: no tar here; {label} read by Python's tarfile only")


def check_sidecar(out: Path, tarball: str, sidecar: str, label: str) -> None:
    digest = hashlib.sha256((out / tarball).read_bytes()).hexdigest()
    check((out / sidecar).read_bytes() == f"{digest}  {tarball}\n".encode(), f"{label}: .sha256 is not the archive's")
    tool = shutil.which("sha256sum")
    if tool:
        r = subprocess.run([tool, "-c", sidecar], cwd=out, capture_output=True, text=True)
        check(r.returncode == 0, f"{label}: sha256sum -c failed: {r.stdout}{r.stderr}")
    else:
        print(f"note: no sha256sum here; {label}'s sum checked by Python only")


def refused(cli: Cli, label: str, args: list, watch: list[Path], needle: str | None = None) -> str:
    before = [snapshot(p) for p in watch]
    r = cli(*args)
    check(r.returncode == 1, f"{label}: exit {r.returncode}, not 1 (stdout {r.stdout!r})")
    check(r.stderr.startswith("linux_release: "), f"{label}: no error message ({r.stderr!r})")
    if needle is not None:
        check(needle in r.stderr, f"{label}: {needle!r} not in {r.stderr!r}")
    for path, snap in zip(watch, before):
        check(snapshot(path) == snap, f"{label}: {path} changed")
    return r.stderr


def static_checks() -> None:
    text = HELPER.read_text(encoding="utf-8")
    for node in ast.walk(ast.parse(text)):
        mods = []
        if isinstance(node, ast.Import):
            mods = [a.name for a in node.names]
        elif isinstance(node, ast.ImportFrom):
            mods = [node.module or ""] if node.level == 0 else ["(relative)"]
        for mod in mods:
            check(mod.split(".")[0] in sys.stdlib_module_names, f"helper imports {mod}, not the standard library")
    check(not re.search(r"20[0-9]{2}[.-](0[1-9]|1[0-2])[.-][0-9]", text), "helper holds a dated example")
    check(not re.search(r"/home/|@[a-z0-9-]+\.[a-z]{2,}|\bdocs/|\bwork/|\bdisc/", text),
          "helper holds a personal path, an address, or a private folder")
    check("shell=" not in text and "os.system" not in text and "os.popen" not in text, "helper may use a shell")


def load(path: Path, name: str):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def run_inprocess(helper: Path, argv: list[str], patch) -> tuple[int, str]:
    """The helper's main() in this process with one function replaced (an induced failure)."""
    mod = load(helper, "linux_release_under_test")
    patch(mod)
    err = io.StringIO()
    with contextlib.redirect_stderr(err), contextlib.redirect_stdout(io.StringIO()):
        code = mod.main(argv)
    return code, err.getvalue()


def mutant(base: Path, layout: Path, name: str, old: str, new: str) -> Cli:
    """A copy of a public layout whose helper has one guard replaced."""
    text = HELPER.read_text(encoding="utf-8")
    check(text.count(old) == 1, f"mutant {name}: the guard {old!r} is not in the helper exactly once")
    copy = base / f"mutant-{name}" / layout.name
    shutil.copytree(layout, copy, symlinks=True)
    (copy / "packaging" / "linux_release.py").write_text(text.replace(old, new), encoding="utf-8")
    run = base / f"mutant-{name}-cwd"
    run.mkdir()
    return Cli(copy / "packaging" / "linux_release.py", run)


def variant(base: Path, layout: Path, name: str, change) -> Cli:
    """A copy of a public layout with something of the audit's inputs changed."""
    copy = base / f"variant-{name}" / layout.name
    shutil.copytree(layout, copy, symlinks=True)
    change(copy)
    run = base / f"variant-{name}-cwd"
    run.mkdir()
    return Cli(copy / "packaging" / "linux_release.py", run)


def hostile(base: Path, name: str) -> tuple[Path, dict, Path]:
    """A working folder, a PATH and a PYTHONPATH holding files named as the auditor's; each leaves a mark if run."""
    mark = base / f"{name}-hostile-ran"
    code = f"open({str(mark)!r}, 'a').write(__file__ + '\\n')\n"
    cwd = base / f"{name} hostile cwd"
    for rel in ("payloadcheck.py", "payload_pe.py", "payload_elf.py", "engine_part.py", "tools/payloadcheck.py",
                "tools/payload_pe.py", "tools/payload_elf.py", "tools/engine_part.py", "packaging/linux_release.py"):
        (cwd / rel).parent.mkdir(parents=True, exist_ok=True)
        (cwd / rel).write_text(code)
    path = base / f"{name} hostile path"
    path.mkdir()
    for exe in ("payloadcheck", "payloadcheck.py"):
        (path / exe).write_text(f"#!/bin/sh\necho {exe} >> '{mark}'\n")
        os.chmod(path / exe, 0o755)
    pythonpath = base / f"{name} hostile pythonpath"
    pythonpath.mkdir()
    for mod in ("payloadcheck.py", "payload_pe.py", "payload_elf.py", "engine_part.py"):
        (pythonpath / mod).write_text(code)
    env = ENV | {"PATH": f"{path}:{ENV['PATH']}", "PYTHONPATH": str(pythonpath)}
    return cwd, env, mark


def packaging_tests(base: Path, layout: Path, stub: Stub) -> None:
    """STUB AUDITOR: the packaging logic and the audit's plumbing."""
    helper = layout / "packaging" / "linux_release.py"
    auditor = layout / "tools" / "payloadcheck.py"
    elsewhere = base / "elsewhere"
    elsewhere.mkdir()
    cli = Cli(helper, elsewhere)
    b = make_build(base / "build both")
    built = ["--ver", "us", "--build", b]

    r = cli("--help")
    check(r.returncode == 0 and "package" in r.stdout and "names" in r.stdout, f"--help: {r.stderr}")
    r = cli("package", "--help")
    check(r.returncode == 0 and all(a in r.stdout for a in ("--tag", "--stage", "--out-dir", "--ver", "--build")),
          "package --help lacks --tag/--stage/--out-dir/--ver/--build")
    check("--enhanced-build" not in r.stdout and "bin/xenogears-enhanced" not in r.stdout,
          "package --help still offers --enhanced-build, or an executable of the Enhanced engine alone")
    flat = " ".join(r.stdout.split())
    check("payload audit" in flat and "do not clear the assets for upload" in flat,
          "package --help does not say the payload audit does not clear the assets for upload")
    check("tools/payloadcheck.py" in flat, "package --help does not name the auditor")
    check("-DXG_DIST=ON" in flat, "package --help does not say the build is configured with -DXG_DIST=ON")
    check("-DXG_ENGINE=both" in flat, "package --help does not say the build is of both engines (-DXG_ENGINE=both)")
    check(stub.log() == [], "--help ran the auditor")

    # Names: the tag's spelling kept, counter zero and later counters accepted.
    stage = make_stage(base / "stage dir")
    stage_before = snapshot(stage)
    for tag in ("v2026.11.0", "v2026.12.7", "v2027.01.10", "v2099.10.123"):
        r = cli("names", "--tag", tag)
        folder, tarball, sidecar = names_of(tag[1:])
        check(r.returncode == 0 and f"tarball={tarball}\n" in r.stdout and f"version={tag[1:]}\n" in r.stdout,
              f"names {tag}: {r.stdout!r} {r.stderr!r}")
    bad_tags = ("v2026.11.00", "v2026.11.01", "v2026.13.0", "v2026.00.0", "v2026.1.0", "2026.11.0", "V2026.11.0",
                "v1999.11.0", "v2026.11.-1", "v2026.11.0 ", " v2026.11.0", "v2026.11", "v2026.11.0.1",
                "v2026.11.٣", "v２026.11.0", "v2026.11.0-rc1", "v2026.11.0/..", "")
    for tag in bad_tags:
        out = base / "out-bad-tag"
        refused(cli, f"tag {tag!r}", ["package", "--tag", tag, "--stage", stage, "--out-dir", out, *built],
                [out, stage], repr(tag))
        check(not os.path.lexists(out), f"tag {tag!r}: --out-dir made")
    r = cli("names", "--tag", "v2026.11." + "9" * 300)
    check(r.returncode == 1, "a tag too long for a file name is accepted")
    check(stub.log() == [], "names or a refused tag ran the auditor")

    # The release: counter zero, into a folder holding an unrelated file.
    out = base / "release out"
    out.mkdir()
    (out / "notes.txt").write_bytes(b"an unrelated file\n")
    (out / "xenogears-pc-2026.11.0.tar.gz").write_bytes(b"the source tarball, unrelated\n")
    others = {n: (out / n).read_bytes() for n in ("notes.txt", "xenogears-pc-2026.11.0.tar.gz")}
    folder, tarball, sidecar = names_of("2026.11.0")
    stub.set(watch=[str(out / tarball), str(out / sidecar)])
    r = cli("package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", out, *built)
    if check(r.returncode == 0, f"package v2026.11.0: {r.stderr}"):
        check(f"tarball={out / tarball}\n" in r.stdout and f"sha256={out / sidecar}\n" in r.stdout,
              f"package output {r.stdout!r}")
        check(sorted(os.listdir(out)) == sorted([*others, tarball, sidecar]),
              f"--out-dir holds {sorted(os.listdir(out))}, not the two assets and the earlier files")
        check(all((out / n).read_bytes() == b for n, b in others.items()), "an earlier file changed")
        check(stat.S_IMODE((out / tarball).stat().st_mode) == 0o644, "tarball file mode")
        inspect(out / tarball, stage, folder, "v2026.11.0")
        check_sidecar(out, tarball, sidecar, "v2026.11.0")
        with tarfile.open(out / tarball, "r:gz") as tar:
            names = tar.getnames()
        check([n for n in names if n.startswith(f"{folder}/bin/")] == [f"{folder}/bin/xenogears"]
              and [n for n in names if n.startswith(f"{folder}/share/applications/")] == [f"{folder}/{DESKTOP}"],
              f"not the one executable and its one desktop entry: {names}")
        check(sorted(n for n in names if n.endswith(".xgschema"))
              == sorted(f"{folder}/{SCHEMA_DIR}/{schema}" for schema in SCHEMAS.values()),
              f"not both engines' state schemas: {names}")
        # The plumbing: the archived executable audited once, exactly so.
        log = stub.log()
        check([Path(e["argv"][2]).name for e in log] == ["xenogears"],
              f"the one executable: audited {[e['argv'][2] for e in log]}")
        for e in log:
            copy = Path(e["argv"][2])
            check(e["argv"] == [str(auditor), "--exe", str(copy), "--build", str(b), "--ver", "us", "--dist"],
                  f"auditor argv {e['argv']}")
            check(copy.parent.parent == Path(ENV["TMPDIR"]) and not copy.exists(),
                  f"the audited copy {copy} is not in a private temporary folder, or is left")
            check(e["sha256"] == hashlib.sha256((stage / "bin" / "xenogears").read_bytes()).hexdigest(),
                  "the audited bytes are not the stage's")
            check(e["mode"] == 0o500, f"the audited copy's mode {oct(e['mode'])}")
            check(e["flags"] == [1, 1, 1], f"the auditor's python flags -E -s -B: {e['flags']}")
            check(e["cwd"] == str(layout), f"the auditor ran in {e['cwd']}, not the checkout")
            check(e["stdin"] == "", f"the auditor's input is not closed ({e['stdin']!r})")
            check(e["watch"] == [False, False], "an asset was written before the audit finished")
        lines = [line for line in r.stdout.splitlines() if line.startswith("audit=")]
        check(len(lines) == 1 and "bin/xenogears (US" in lines[0]
              and "all 3 module images read; payload ok:" in lines[0], f"the audit is not reported: {lines}")
        # Each engine's state schema checked once against the one executable's bytes, after the audit, exactly so.
        checker = layout / "tools" / "state_schema.py"
        runs = stub.schema_log()
        check([Path(e["argv"][2]).name for e in runs] == list(SCHEMAS.values()),
              f"both schemas, the Original engine's first: checked {[e['argv'] for e in runs]}")
        for e, schema in zip(runs, SCHEMAS.values()):
            packed, image = Path(e["argv"][2]), Path(e["argv"][4])
            check(e["argv"] == [str(checker), "--verify", str(packed), "--image", str(image), "--stripped"]
                  and image.name == "xenogears", f"{schema}: schema check argv {e['argv']}")
            check(packed.parent == image.parent and image.parent.parent == Path(ENV["TMPDIR"]) and not image.exists(),
                  f"{schema}: the checked copies are not in a private temporary folder, or are left")
            check(e["image"] == hashlib.sha256((stage / "bin" / "xenogears").read_bytes()).hexdigest()
                  and e["schema"] == hashlib.sha256((stage / SCHEMA_DIR / schema).read_bytes()).hexdigest(),
                  f"{schema}: the checked bytes are not the stage's")
            check(e["flags"] == [1, 1, 1] and e["cwd"] == str(layout) and e["stdin"] == "",
                  f"{schema}: the schema check ran with {e['flags']} in {e['cwd']}, input {e['stdin']!r}")
        check(len({Path(e["argv"][4]).parent for e in runs}) == len(SCHEMAS),
              "the two schema checks shared a folder: each runs on copies of its own")
        lines = [line for line in r.stdout.splitlines() if line.startswith("schema=")]
        check(len(lines) == 2 and all("describes xenogears (STUB)" in line for line in lines)
              and [line.split("=", 1)[1].split(":")[0] for line in lines]
              == [f"{SCHEMA_DIR}/{schema}" for schema in SCHEMAS.values()],
              f"the schema checks are not reported: {lines}")
    check(snapshot(stage) == stage_before, "the stage changed while it was packaged")

    # Repeatable: same content, other times and another folder give the same bytes.
    copy = base / "stage-copy"
    shutil.copytree(stage, copy)
    for i, p in enumerate(sorted(copy.rglob("*"))):
        os.utime(p, (1_000_000 + i * 7777, 2_000_000 + i * 9999), follow_symlinks=False)
    os.utime(copy, (5, 5))
    check(snapshot(copy) != stage_before, "the copy's times were not changed")
    again = base / "again"
    r = cli("package", "--tag", "v2026.11.0", "--stage", copy, "--out-dir", again, *built)
    if check(r.returncode == 0, f"package again: {r.stderr}") and (out / tarball).is_file():
        check((again / tarball).read_bytes() == (out / tarball).read_bytes(),
              "same stage content, other times: different tarball bytes")
        check((again / sidecar).read_bytes() == (out / sidecar).read_bytes(), "different .sha256")
        check(sorted(os.listdir(again)) == sorted([tarball, sidecar]), "made more than the two assets")

    # A later counter, a stage with no optional licence and no release.txt of its own; --build relative to the cwd.
    bare = make_stage(base / "stage-bare", optional=False, release=None)  # no release.txt: one written
    f2, t2, s2 = names_of("2026.12.7")
    out2 = base / "nested" / "release-later"
    stub.set(watch=[str(out2)])
    r = cli("package", "--tag", "v2026.12.7", "--stage", bare, "--out-dir", out2, "--ver", "us",
            "--build", os.path.relpath(b, elsewhere))
    if check(r.returncode == 0, f"package v2026.12.7: {r.stderr}"):
        inspect(out2 / t2, bare, f2, "v2026.12.7, no optional licence")
        check_sidecar(out2, t2, s2, "v2026.12.7")
        check(sorted(os.listdir(out2)) == sorted([t2, s2]), "later counter: not exactly two assets")
        log = stub.log()
        check(len(log) == 1 and Path(log[0]["argv"][2]).name == "xenogears" and log[0]["argv"][4] == str(b)
              and log[0]["watch"] == [False], f"a relative --build: audited {log}")
        check(len(stub.schema_log()) == 2, f"later counter: {len(stub.schema_log())} schema checks, not two")
    stub.set()

    # The audit's build: one build, of both engines, with the Enhanced engine's build inside it; no other is taken.
    one_engine = "holds both engines: configure its build with -DXG_ENGINE=both"
    no_engine = base / "build no engine"
    (no_engine / "CMakeFiles").mkdir(parents=True)
    (no_engine / "CMakeCache.txt").write_text("# SYNTHETIC FIXTURE\nXG_VERSION:STRING=US\n")
    for label, args, needle in (
            ("--build is not a folder", ["--ver", "us", "--build", base / "no build"],
             "not a configured CMake build folder"),
            ("--build is not a build", ["--ver", "us", "--build", bare], "not a configured CMake build folder"),
            ("a JP build under --ver us", ["--ver", "us", "--build", make_build(base / "build jp", ver="JP")],
             "its CMakeCache.txt has XG_VERSION JP, not us"),
            ("a build of the Original engine alone",
             ["--ver", "us", "--build", make_build(base / "build original", engine="original", inside=None)],
             "its CMakeCache.txt has XG_ENGINE original, not both"),
            ("a build of the Enhanced engine alone",
             ["--ver", "us", "--build", make_build(base / "build enhanced", engine="enhanced", inside=None)],
             "its CMakeCache.txt has XG_ENGINE enhanced, not both"),
            ("the Enhanced engine's build inside a build of both, given as the build",
             ["--ver", "us", "--build", b / "enhanced"], "its CMakeCache.txt has XG_ENGINE enhanced, not both"),
            ("a build with no XG_ENGINE in its cache", ["--ver", "us", "--build", no_engine],
             "its CMakeCache.txt has XG_ENGINE unset, not both"),
            ("a build of both engines that was only configured (no enhanced/)",
             ["--ver", "us", "--build", make_build(base / "build no inside", inside=None)],
             "no configured build of the Enhanced engine in its enhanced/ folder"),
            ("a build whose enhanced/ is a build of the Original engine",
             ["--ver", "us", "--build", make_build(base / "build inside original", inside="original")],
             "its enhanced/ CMakeCache.txt has XG_ENGINE original, not enhanced"),
            ("a build whose enhanced/ is a build of both engines",
             ["--ver", "us", "--build", make_build(base / "build inside both", inside="both")],
             "its enhanced/ CMakeCache.txt has XG_ENGINE both, not enhanced"),
            ("a build whose enhanced/ is a JP build",
             ["--ver", "us", "--build", make_build(base / "build inside jp", inside_ver="JP")],
             "its enhanced/ CMakeCache.txt has XG_VERSION JP, not us"),
            ("--ver jp, no JP list", ["--ver", "jp", "--build", make_build(base / "build jp2", ver="JP")],
             "no module list")):
        o = base / "out-args"
        err = refused(cli, label, ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", o, *args], [stage],
                      needle)
        check(not os.path.lexists(o), f"{label}: --out-dir made")
        if "XG_ENGINE" in needle and "enhanced/" not in needle:
            check(one_engine in err, f"{label}: the refusal does not say a release's build is of both engines: {err!r}")
    for label, args in (("no --build", ["--ver", "us"]), ("no --ver", ["--build", b]),
                        ("--ver xx", ["--ver", "xx", "--build", b]),
                        ("--enhanced-build (an executable per engine: no such option now)",
                         [*built, "--enhanced-build",
                          make_build(base / "build second", engine="enhanced", inside=None)])):
        r = cli("package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", base / "out-args", *args)
        check(r.returncode == 2 and not os.path.lexists(base / "out-args"), f"{label}: exit {r.returncode}")
        if label.startswith("--enhanced-build"):
            check("unrecognized arguments: --enhanced-build" in r.stderr, f"{label}: {r.stderr!r}")
    check(stub.log() == [] and stub.schema_log() == [], "a refused argument ran the auditor or the schema check")

    # The auditor's answers: anything but a clean pass of the executable writes nothing.
    old = base / "old release"
    old.mkdir()
    (old / "xenogears-pc-2026.10.3-linux-x86_64.tar.gz").write_bytes(b"an earlier release\n")
    hexrun = "5ec2e7a1" * 6
    stub.set(xenogears="fail")
    err = refused(cli, "the executable rejected", ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", old,
                                                   *built], [old, stage], "payload FAIL: generated 1 runs/96 bytes")
    check(len(stub.log()) == 1 and stub.schema_log() == [],
          f"the executable rejected: audited {len(stub.log())} times, or its schemas checked after the refusal")
    check(hexrun not in err and "[bytes withheld]" in err,
          f"the executable rejected: the found bytes are relayed: {err!r}")
    check("payload audit of bin/xenogears FAILED" in err and "did not pass the executable; nothing written" in err,
          f"the executable rejected: the verdict is not told: {err!r}")
    for how, needle in (("crash", "exited 3"), ("usage", "exited 2"), ("no-summary", "not its heading and one clean"),
                        ("fail-exit0", "not its heading and one clean"), ("dirty-ok", "not its heading and one clean"),
                        ("extra-line", "not its heading and one clean"), ("partial", "read 2 module images, not all 3"),
                        ("other-version", "another executable or version"), ("short-runs", "runs of 8 bytes"),
                        ("one-engine", "did not audit it as an executable with both engines"),
                        ("mutate-copy", "audited copy changed"), ("mutate-input", "changed during the audit")):
        v = variant(base, layout, f"answer-{how}", lambda copy: None)  # mutate-input writes into its layout
        stub.set(xenogears=how)
        o = base / "out-answers"
        refused(v, f"auditor {how}", ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", o, *built],
                [stage, old], needle)
        check(not os.path.lexists(o), f"auditor {how}: --out-dir made")
        check(stub.schema_log() == [], f"auditor {how}: the schemas were checked after a refused audit")
    for schema in SCHEMAS.values():
        stub.set(schema=schema)
        o = base / "out-schema"
        err = refused(cli, f"{schema} refused", ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", o,
                                                 *built], [stage, old], "did not all pass")
        check(not os.path.lexists(o) and len(stub.log()) == 1 and len(stub.schema_log()) == 2,
              f"{schema} refused: --out-dir made, or not the one audit and both schema checks")
        check(f"{SCHEMA_DIR}/{schema} FAILED against bin/xenogears:" in err and "another image" in err
              and err.count("FAILED against") == 1 and str(Path(ENV["TMPDIR"])) not in err,
              f"{schema} refused: {err!r}")
    victim = make_stage(base / "stage-victim")
    stub.set(xenogears="mutate-stage", stage_exe=str(victim / "bin" / "xenogears"))
    refused(cli, "stage changed during the audit", ["package", "--tag", "v2026.11.0", "--stage", victim, "--out-dir",
                                                    base / "out-victim", *built], [old], "after its payload audit")
    check(not os.path.lexists(base / "out-victim"), "stage changed during the audit: --out-dir made")

    # A time-out (the helper's limit shortened in a copy; the stub sleeps) and a launch error.
    m = mutant(base, layout, "timeout", "AUDIT_TIMEOUT = 3600", "AUDIT_TIMEOUT = 2")
    stub.set(xenogears="sleep")
    start = time.monotonic()
    refused(m, "auditor time-out", ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir",
                                    base / "out-timeout", *built], [stage], "no verdict in 2 s")
    check(time.monotonic() - start < 30, "auditor time-out: the helper waited for the auditor")
    check(not os.path.lexists(base / "out-timeout") and len(stub.log()) == 1 and stub.schema_log() == [],
          "auditor time-out: assets, a second audit or a schema check")
    stub.set()

    def no_launch(mod) -> None:
        def popen(*args, **kwargs):
            raise OSError("induced launch failure")
        mod.subprocess = types.SimpleNamespace(Popen=popen, DEVNULL=subprocess.DEVNULL, PIPE=subprocess.PIPE,
                                               TimeoutExpired=subprocess.TimeoutExpired)
    code, err = run_inprocess(helper, ["package", "--tag", "v2026.11.0", "--stage", str(stage), "--out-dir",
                                       str(base / "out-launch"), *map(str, built)], no_launch)
    check(code == 1 and "could not be started (induced launch failure)" in err and "nothing written" in err
          and not os.path.lexists(base / "out-launch"), f"launch error: {code} {err!r}")

    # Missing auditor or inputs: refused before any audit.
    def drop(rel: str):
        return lambda copy: (copy / rel).unlink()

    def text(rel: str, new: str):
        return lambda copy: (copy / rel).write_text(new)

    def commented(copy: Path) -> None:
        (copy / "config/us/disc.yaml").write_text(LIST + "  # - {name: gamma, dir: 0x01, file: 0x0F, sha1: 0}\n")

    for name, change, needle in (
            ("no-auditor", drop("tools/payloadcheck.py"), "payloadcheck.py"),
            ("no-auditor-module", drop("tools/payload_pe.py"), "payload_pe.py"),
            ("no-engine-part", drop("tools/engine_part.py"), "engine_part.py"),
            ("no-allowance", drop("tools/payload_allow.txt"), "payload_allow.txt"),
            ("helper-alone", lambda copy: shutil.rmtree(copy / "tools"), "from a checkout of the port"),
            ("no-list", drop("config/us/disc.yaml"), "no module list"),
            ("empty-list", text("config/us/disc.yaml", "files:\n"), "lists no module"),
            ("block-list", text("config/us/disc.yaml", LIST + "  - name: gamma\n    dir: 0x01\n"), "4 name: keys but 3"),
            ("spaced-entry", text("config/us/disc.yaml", LIST + "  - { name: gamma, dir: 0x01}\n"), "4 name: keys but 3"),
            ("twice", text("config/us/disc.yaml", LIST + LIST.splitlines()[-1] + "\n"), "twice"),
            ("commented-entry", commented, "1 of the 4 module images"),
            ("no-images", lambda copy: shutil.rmtree(copy / "disc"), "3 of the 3 module images"),
            ("zero-images", lambda copy: [p.unlink() for p in (copy / "disc/us").iterdir()], "3 of the 3"),
            ("one-image-missing", drop("disc/us/beta.bin"), "1 of the 3 module images"),
            ("main-missing", drop("disc/us/main.exe"), "main.exe"),
            ("empty-image", text("disc/us/alpha.bin", ""), "alpha.bin"),
            ("wrong-suffix", lambda copy: (copy / "disc/us/main.exe").rename(copy / "disc/us/main.bin"), "main.exe")):
        v = variant(base, layout, name, change)
        o = base / "out-inputs"
        refused(v, f"inputs {name}", ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", o, *built],
                [stage], needle)
        check(not os.path.lexists(o), f"inputs {name}: --out-dir made")
    check(stub.log() == [], "the auditor ran with a missing input")
    # The schema check's own files: refused after the audit, before any schema check, nothing written.
    for name in SCHEMA_FILES:
        v = variant(base, layout, f"no-{name}", drop(f"tools/{name}"))
        o = base / "out-inputs"
        refused(v, f"inputs no {name}", ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", o, *built],
                [stage], name)
        check(not os.path.lexists(o) and stub.schema_log() == [],
              f"inputs no {name}: --out-dir made, or a schema checked")
    stub.set()

    # No substitution: files named as the auditor's in the working folder, on PATH and PYTHONPATH never run.
    cwd, env, mark = hostile(base, "stub")
    r = Cli(helper, cwd, env=env, isolated=False)("package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir",
                                                  base / "out hostile", *built)
    log = stub.log()
    check(r.returncode == 0 and len(log) == 1, f"hostile folders: {r.returncode} {r.stderr}")
    check(not mark.exists(), f"hostile folders: a substitute ran ({mark.read_text() if mark.exists() else ''!r})")
    check(all(e["argv"][0] == str(auditor) and e["cwd"] == str(layout) and e["flags"] == [1, 1, 1] for e in log),
          "hostile folders: the auditor is not the checkout's, in the checkout, with -E -s -B")
    stub.set()

    # Bad stages: each refused, nothing written, the stage untouched.
    def bad(label: str, change, needle: str | None = None) -> str:
        st = make_stage(base / f"bad-{label}")
        change(st)
        o = base / f"bad-{label}-out"
        err = refused(cli, f"stage {label}", ["package", "--tag", "v2026.11.0", "--stage", st, "--out-dir", o, *built],
                      [st], needle)
        check(not os.path.lexists(o), f"stage {label}: --out-dir made")
        return err

    def put(rel: str, data: bytes, mode: int = 0o644):
        def change(st: Path) -> None:
            (st / rel).parent.mkdir(parents=True, exist_ok=True)
            (st / rel).write_bytes(data)
            os.chmod(st / rel, mode)
        return change

    def link(rel: str, target: str):
        def change(st: Path) -> None:
            if os.path.lexists(st / rel):
                (st / rel).unlink()
            os.symlink(target, st / rel)
        return change

    def per_engine(st: Path) -> None:
        """SYNTHETIC FIXTURE: the stage of a release with an executable per engine (the Enhanced engine's build
        installed over the Original's): what is refused now."""
        put(ENGINE_ALONE[0], fake_elf(b"xenogears-enhanced"), 0o755)(st)
        put(ENGINE_ALONE[1], desktop_entry("xenogears-enhanced"))(st)

    alone = "belongs to an executable of the Enhanced engine alone"
    for label, change in (("an-executable-per-engine", per_engine),
                          ("enhanced-executable", put(ENGINE_ALONE[0], fake_elf(b"xenogears-enhanced"), 0o755)),
                          ("enhanced-desktop-entry", put(ENGINE_ALONE[1], desktop_entry("xenogears-enhanced"))),
                          ("enhanced-executable-not-elf", put(ENGINE_ALONE[0], b"#!/bin/sh\nexec xenogears\n", 0o755))):
        err = bad(label, change, alone)
        named = ENGINE_ALONE[1 if "desktop" in label else 0]
        check("with both engines in it" in err and "-DXG_ENGINE=both" in err and f"stage: {named} " in err,
              f"stage {label}: the refusal does not name the file and the one executable: {err!r}")
    bad("enhanced-executable-link", link(ENGINE_ALONE[0], "xenogears"), "symbolic link")  # no bridge to the old name
    bad("no-exe", lambda st: (st / "bin/xenogears").unlink(), "no bin/xenogears")
    bad("enhanced-executable-only", lambda st: (st / "bin/xenogears").rename(st / ENGINE_ALONE[0]), alone)
    err = bad("no-schema", lambda st: (st / SCHEMA_DIR / SCHEMAS["original"]).unlink(),
              "which installs the state schema of each engine")
    check(f"no {SCHEMA_DIR}/{SCHEMAS['original']} (" in err, f"stage no-schema: {err!r}")
    err = bad("no-enhanced-schema", lambda st: (st / SCHEMA_DIR / SCHEMAS["enhanced"]).unlink(),
              "which installs the state schema of each engine")
    check(f"no {SCHEMA_DIR}/{SCHEMAS['enhanced']} (" in err, f"stage no-enhanced-schema: {err!r}")
    err = bad("no-schemas", lambda st: [(st / SCHEMA_DIR / s).unlink() for s in SCHEMAS.values()],
              "which installs the state schema of each engine")
    check(all(f"{SCHEMA_DIR}/{s}" in err for s in SCHEMAS.values()), f"stage no-schemas: {err!r}")
    bad("no-desktop-entry", lambda st: (st / DESKTOP).unlink(), f"no {DESKTOP}")
    bad("no-icon", lambda st: (st / ICON).unlink(), f"no {ICON}")
    bad("plain-schema", put(f"{SCHEMA_DIR}/{SCHEMAS['original']}", b'{"version": "us"}\n'), "packed form")
    bad("plain-enhanced-schema", put(f"{SCHEMA_DIR}/{SCHEMAS['enhanced']}", b'{"version": "us"}\n'), "packed form")
    bad("schema-elsewhere", put("share/xenogears-pc/xenogears-debug.xgschema", fixture_schema("xenogears-debug")),
        "not a file the port's install makes")
    bad("no-copying", lambda st: (st / DOC / "COPYING").unlink(), "COPYING")
    bad("no-imgui", lambda st: (st / DOC / "LICENSE-imgui.txt").unlink(), "LICENSE-imgui.txt")
    bad("script-exe", put("bin/xenogears", b"#!/bin/sh\necho fixture\n", 0o755), "not a 64-bit")
    bad("arm-exe", put("bin/xenogears", fake_elf(b"arm", machine=183), 0o755), "not x86-64")
    bad("library-exe", put("bin/xenogears", fake_elf(b"lib", interp=False), 0o755), "not an executable")
    bad("object-exe", put("bin/xenogears", fake_elf(b"obj", e_type=1), 0o755), "not an executable")
    bad("exe-mode", lambda st: os.chmod(st / "bin/xenogears", 0o644), "not executable")
    bad("binary-licence", put(f"{DOC}/COPYING", b"\x00\x01\x02"), "licence")
    bad("psx-licence", put(f"{DOC}/LICENSE-dav1d.txt", b"PS-X EXE" + bytes(64)), "PlayStation")
    bad("cd-licence", put(f"{DOC}/COPYING", b"\x00" + b"\xff" * 10 + b"\x00" + bytes(2340)), "PlayStation")
    bad("disc-image", put(f"{DOC}/xenogears.cue", b"FILE fixture BINARY\n"), "game data")
    bad("disc-bin", put("bin/disc.bin", b"fixture"), "game data")
    bad("disc-exe", put("SLUS_006.64", b"fixture"), "game data")
    bad("memory-card", put("share/xenogears.mcd", b"fixture"), "game data")
    bad("settings", put("settings.ini", b"[fixture]\n"), "player")
    bad("build-artefact", put("CMakeCache.txt", b"fixture\n"), "not a file the port's install makes")
    bad("unknown-exe", put("bin/xenogears-debug", fake_elf(b"dbg"), 0o755), "not a file the port's install makes")
    bad("unknown-desktop-entry", put("share/applications/xenogears-debug.desktop", desktop_entry("xenogears-debug")),
        "not a file the port's install makes")
    bad("extra-folder", lambda st: (st / "lib").mkdir(), "not one the port's install makes")
    bad("escaping-link", link("bin/xenogears", "/bin/sh"), "symbolic link")
    bad("escaping-relative-link", link(f"{DOC}/LICENSE-host.txt", "../../../../etc/hostname"), "symbolic link")
    bad("internal-link", link(f"{DOC}/LICENSE-dav1d.txt", "COPYING"), "symbolic link")
    bad("dangling-link", link("bin/xenogears", "missing"), "symbolic link")
    bad("folder-link", lambda st: shutil.rmtree(st / "share/doc") or os.symlink("/usr/share/doc", st / "share/doc"),
        "symbolic link")
    bad("release-other-version", put(RELEASE, b"version=2026.11.1\nkind=deb\n"), "names another version")
    bad("release-arch", put(RELEASE, b"version=2026.11.0\nkind=arch\n"), "not a release file of the .deb")
    bad("release-junk", put(RELEASE, b"fixture\n"), "not a release file of the .deb")
    bad("release-binary", put(RELEASE, b"version=2026.11.0\x00\nkind=deb\n"), "not a release file")
    bad("release-long", put(RELEASE, b"#" * 5000), "longer than")
    bad("release-elsewhere", put("share/xenogears-pc/notes.txt", b"fixture\n"), "not a file the port's install makes")
    bad("fifo", lambda st: os.mkfifo(st / DOC / "LICENSE-glslang.txt.fifo"), None)
    bad("fifo-named", lambda st: (st / DOC / "LICENSE-dav1d.txt").unlink()
        or os.mkfifo(st / DOC / "LICENSE-dav1d.txt"), "not a regular file")
    os.symlink(stage, base / "stage-link")
    refused(cli, "stage is a link", ["package", "--tag", "v2026.11.0", "--stage", base / "stage-link",
                                     "--out-dir", base / "link-out", *built], [stage], "not a folder")
    refused(cli, "no stage", ["package", "--tag", "v2026.11.0", "--stage", base / "nowhere",
                              "--out-dir", base / "nowhere-out", *built], [], "not a folder")
    check(not os.path.lexists(base / "link-out") and not os.path.lexists(base / "nowhere-out"),
          "a refused stage made --out-dir")

    # Overlap, both ways; an --out-dir that is a file.
    refused(cli, "out inside stage", ["package", "--tag", "v2026.11.0", "--stage", stage,
                                      "--out-dir", stage / "dist", *built], [stage], "inside the stage")
    refused(cli, "out is stage", ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", stage, *built],
            [stage], "inside the stage")
    outer = base / "outer"
    make_stage(outer / "stage")
    refused(cli, "stage inside out", ["package", "--tag", "v2026.11.0", "--stage", outer / "stage",
                                      "--out-dir", outer, *built], [outer], "inside --out-dir")
    (base / "a-file").write_bytes(b"not a folder\n")
    refused(cli, "out is a file", ["package", "--tag", "v2026.11.0", "--stage", stage,
                                   "--out-dir", base / "a-file", *built], [base / "a-file"], "not a folder")

    # Collisions: an earlier tarball, an earlier sum alone, a dangling link under the asset's name.
    for label, make in (("tarball", lambda d: (d / tarball).write_bytes(b"an earlier release\n")),
                        ("sidecar", lambda d: (d / sidecar).write_bytes(b"an earlier sum\n")),
                        ("dangling link", lambda d: os.symlink(d / "absent-target", d / tarball)),
                        ("link to a file", lambda d: os.symlink(d / "notes.txt", d / sidecar))):
        d = base / f"collide-{label.replace(' ', '-')}"
        d.mkdir()
        (d / "notes.txt").write_bytes(b"unrelated\n")
        make(d)
        refused(cli, f"collision {label}", ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", d,
                                            *built], [d, stage], "already holds")
        check(not os.path.exists(d / "absent-target"), f"collision {label}: a link was followed")
    check(stub.log() == [] and stub.schema_log() == [],
          "a refused stage, overlap or collision ran the auditor or the schema check")

    # Induced failures mid-write: nothing of this run left, earlier files kept.
    for label, patch in (
            ("while writing the tarball", lambda m: setattr(m, "write_tarball", fail_tarball)),
            ("after the tarball, before the sum", lambda m: setattr(m, "publish", fail_second(m.publish)))):
        d = base / f"induced-{len(label)}"
        d.mkdir()
        (d / "notes.txt").write_bytes(b"unrelated\n")
        before = snapshot(d, root=False)  # the folder's own time changes with its temporary file
        code, err = run_inprocess(helper, ["package", "--tag", "v2026.11.0", "--stage", str(stage),
                                           "--out-dir", str(d), *map(str, built)], patch)
        check(code == 1, f"induced failure {label}: exit {code}")
        check("induced" in err, f"induced failure {label}: the error is not reported ({err!r})")
        check(snapshot(d, root=False) == before, f"induced failure {label}: --out-dir left {sorted(os.listdir(d))}")
        if "before the sum" in label:
            check(f"removed {tarball}" in err, f"induced failure {label}: the removal is not reported ({err!r})")
        nested = base / f"induced-new-{len(label)}" / "deeper"
        code, err = run_inprocess(helper, ["package", "--tag", "v2026.11.0", "--stage", str(stage),
                                           "--out-dir", str(nested), *map(str, built)], patch)
        check(code == 1 and not os.path.lexists(nested.parent),
              f"induced failure {label}: the folders this run made are left ({err!r})")
    check(snapshot(stage) == stage_before, "the stage changed")

    # The checks above catch a disabled guard (copies of the helper; the helper itself is untouched).
    stub.set()
    m = mutant(base, layout, "overlap", "if out_real.is_relative_to(stage_real):", "if False:")
    st = make_stage(base / "mutant-stage")
    snap = snapshot(st)
    r = m("package", "--tag", "v2026.11.0", "--stage", st, "--out-dir", st / "dist", *built)
    # (the stage re-read after writing still refuses it, but only once it wrote into the stage)
    check(r.returncode == 0 or snapshot(st) != snap,
          "the overlap guard disabled: the out-inside-stage check would not notice")
    m = mutant(base, layout, "tag", "(0|[1-9][0-9]*)", "([0-9]+)")
    plain = make_stage(base / "mutant-tag-stage", release=None)  # the .deb's release.txt names 2026.11.0
    r = m("package", "--tag", "v2026.11.00", "--stage", plain, "--out-dir", base / "mutant-tag-out", *built)
    check(r.returncode == 0, "the tag rule loosened: the leading-zero check would not notice")
    r = cli("names", "--tag", "v2026.11.00")
    check(r.returncode == 1, "the real helper accepts v2026.11.00")

    # The one-executable guards, each disabled in a copy: the refusals above would then see assets written.
    def loosened(name: str, old_text: str, new_text: str, change=None, args: list | None = None, **mode):
        m = mutant(base, layout, name, old_text, new_text)
        stub.set(**mode)
        st = make_stage(base / f"mutant-{name}-stage")
        if change is not None:
            change(st)
        return m("package", "--tag", "v2026.11.0", "--stage", st, "--out-dir", base / f"mutant-{name}-out",
                 *(args or built))

    r = loosened("engine-alone", "            if rel in ENGINE_ALONE:", "            if False:",
                 put(ENGINE_ALONE[0], fake_elf(b"xenogears-enhanced"), 0o755))
    check(r.returncode == 1 and alone not in r.stderr and "not a file the port's install makes" in r.stderr,
          "the executable-per-engine refusal disabled: such a stage is still refused, as an unknown file "
          f"({r.stderr!r})")
    r = loosened("second-schema", 'for n, required in LICENCES.items() if required), *SCHEMAS]',
                 'for n, required in LICENCES.items() if required), SCHEMAS[0]]',
                 lambda st: (st / SCHEMA_DIR / SCHEMAS["enhanced"]).unlink())
    check(r.returncode == 1 and f"state schema {SCHEMA_DIR}/{SCHEMAS['enhanced']}: not in the stage" in r.stderr
          and not os.path.lexists(base / "mutant-second-schema-out"),
          "the second schema not required of the stage: the schema check itself still refuses its absence "
          f"({r.stderr!r})")
    one = ["--ver", "us", "--build", make_build(base / "mutant build original", engine="original", inside=None)]
    r = loosened("build-engine", '    for folder, engine, what in ((build, ENGINE, "its"), (build / "enhanced", '
                 'ENGINE_INSIDE, "its enhanced/")):', '    for folder, engine, what in ():', args=one)
    check(r.returncode == 0 and (base / "mutant-build-engine-out" / tarball).is_file(),
          "the build's caches not read: the one-engine build tests would not notice")
    r = loosened("heading", "    elif heading.group(3) is None:", "    elif False:", xenogears="one-engine")
    check(r.returncode == 0,
          "the auditor's both-engines heading not required: the one-engine answer test would not notice")

    # The audit's guards, each disabled in a copy: the rejection tests above would then see assets written.
    def disabled(name: str, old_text: str, new_text: str, **mode) -> subprocess.CompletedProcess:
        m = mutant(base, layout, name, old_text, new_text)
        stub.set(**mode)
        return m("package", "--tag", "v2026.11.0", "--stage", make_stage(base / f"mutant-{name}-stage"),
                 "--out-dir", base / f"mutant-{name}-out", *built)

    r = disabled("verdict", "    if failed or not passed:", "    if False:", xenogears="fail")
    check(r.returncode == 0 and (base / "mutant-verdict-out" / tarball).is_file(),
          "the audit's verdict ignored: the rejected-executable test would not notice")
    r = disabled("no-audit", "    audits = audit(files, build, ver)", "    audits = []", xenogears="fail")
    check(r.returncode == 0 and stub.log() == [], "the audit removed: the rejected-executable test would not notice")
    r = disabled("exit", "    elif proc.returncode != 0:", "    elif False:", xenogears="usage")
    check("exited 2" not in r.stderr, "the exit status ignored: the exit test would not notice")
    r = disabled("count", "    elif int(heading.group(4)) != images:", "    elif False:", xenogears="partial")
    check(r.returncode == 0, "the image count ignored: the partial-images test would not notice")
    r = disabled("summary", "    elif len(lines) != 2 or not AUDIT_OK.fullmatch(lines[1]):", "    elif False:",
                 xenogears="no-summary")
    check(r.returncode != 1 or "not its heading" not in r.stderr,
          "the summary line ignored: the no-summary test would not notice")
    r = disabled("copy", "    if hashlib.sha256(copy.read_bytes()).hexdigest() != f[\"sha256\"]:", "    if False:",
                 xenogears="mutate-copy")
    check(r.returncode == 0, "the audited-copy check disabled: the changed-copy test would not notice")
    m = mutant(base, layout, "reread", "    try:\n        unchanged(stage, files)\n    except ReleaseError as error:",
               "    try:\n        pass\n    except ReleaseError as error:")
    victim = make_stage(base / "mutant-reread-stage")
    stub.set(xenogears="mutate-stage", stage_exe=str(victim / "bin" / "xenogears"))
    r = m("package", "--tag", "v2026.11.0", "--stage", victim, "--out-dir", base / "mutant-reread-out", *built)
    check("after its payload audit" not in r.stderr, "the re-read after the audit disabled: its test would not notice")
    for schema in SCHEMAS.values():
        r = disabled(f"no-schema-check-{schema}", "    schemas = check_schemas(files)", "    schemas = []",
                     schema=schema)
        check(r.returncode == 0 and stub.schema_log() == [],
              f"the schema check removed: the refused-{schema} test would not notice")
    r = disabled("schema-verdict", "    if failed or len(passed) != len(SCHEMAS):", "    if False:",
                 schema=SCHEMAS["enhanced"])
    check(r.returncode == 0, "the schema checks' verdict ignored: the refused-schema tests would not notice")
    r = disabled("images", "    if gone:", "    if False:", xenogears="partial")
    check(r.returncode == 1 and "not all 3" in r.stderr, "a short count is not refused once the files are there")
    stub.set()
    check(snapshot(stage) == stage_before, "the stage changed")


ENTRIES = {"original": "xenogearsOriginalMain", "enhanced": "xenogearsEnhancedMain"}  # port/src/main.c's, by engine
PART_C = ("/* SYNTHETIC FIXTURE, not the port: one engine's part of a small program that holds two */\n"
          "{data}int {entry}(int c) {{ return {value}; }}\n")
MAIN_C = ("/* SYNTHETIC FIXTURE, not the port: the main that picks one of the two parts */\n"
          "int xenogearsOriginalMain(int c);\nint xenogearsEnhancedMain(int c);\n"
          "{data}int main(int c, char **v) {{ (void)v; return {value} + (c > 4 ? xenogearsEnhancedMain(c) : "
          "xenogearsOriginalMain(c)); }}\n")


def compile_both(cc: str, build: Path, payload: dict[str, bytes] | None = None, text: dict[str, str] | None = None,
                 debug: bool = False, **cache) -> bytes:
    """SYNTHETIC FIXTURE: a small real x86-64 program with two parts, in a folder laid out as the port's build of
    both engines (make_build's two caches, and what the auditor reads of such a build): each engine's one object in
    CMakeFiles/platform.dir of its own folder (the Enhanced engine's in enhanced/), linked alone into
    engine-<engine>.o there, and the two parts linked with a main into xenogears, its link map beside it. payload:
    bytes that the named engine's part ("original", "enhanced") or the main ("main": neither part) holds in its
    data; text: a string it holds (a synthetic path of a build machine); debug: with debug information, which
    names no folder of this machine. The program's bytes, or b"" when a step failed."""
    make_build(build, **cache)
    payload, text = payload or {}, text or {}

    def data_of(where: str) -> tuple[str, str]:
        if where in payload:
            return ("static const unsigned char table[] = {" + ",".join(map(str, payload[where])) + "};\n",
                    "table[c & 63]")
        if where in text:
            return "static const char path[] = " + json.dumps(text[where]) + ";\n", "path[c & 7]"
        return "", "c"

    flags = ["-O1", *(["-g", f"-ffile-prefix-map={build}=."] if debug else [])]
    steps, parts = [], []
    for engine, folder in (("original", build), ("enhanced", build / "enhanced")):
        data, value = data_of(engine)
        (folder / "fixture.c").write_text(PART_C.format(data=data, entry=ENTRIES[engine], value=value))
        obj = folder / "CMakeFiles" / "platform.dir" / "fixture.c.o"
        obj.parent.mkdir()
        part = folder / f"engine-{engine}.o"
        steps.append([cc, *flags, "-c", "-o", str(obj), str(folder / "fixture.c")])
        steps.append([cc, "-fuse-ld=bfd", "-r", "-nostdlib", f"-Wl,-Map,{part}.map", "-o", str(part), str(obj)])
        parts.append(str(part))
    data, value = data_of("main")
    (build / "main.c").write_text(MAIN_C.format(data=data, value=value))
    steps.append([cc, *flags, "-fuse-ld=bfd", f"-Wl,-Map,{build / 'xenogears.map'}", "-o", str(build / "xenogears"),
                  str(build / "main.c"), *parts])
    for argv in steps:
        r = subprocess.run(argv, capture_output=True, text=True, cwd=build)
        if not check(r.returncode == 0, f"compiling the fixture {build.name} ({' '.join(argv[1:4])} ...): {r.stderr}"):
            return b""
    return (build / "xenogears").read_bytes()


def real_stage(path: Path, executable: bytes) -> Path:
    """SYNTHETIC FIXTURE: a stage holding a compiled executable and two schemas naming its image."""
    make_stage(path, release=None)  # packaged under several tags
    (path / "bin" / "xenogears").write_bytes(executable)
    for engine, schema in SCHEMAS.items():
        (path / SCHEMA_DIR / schema).write_bytes(real_schema(path / "bin" / "xenogears", engine))
    return path


def real_auditor_tests(base: Path, cc: str) -> None:
    """REAL AUDITOR, SYNTHETIC IMAGES: the repository's unchanged auditor through the helper."""
    layout = make_layout(base / "real auditor" / "public checkout", "real")
    for name in AUDITOR_FILES:
        check((layout / "tools" / name).read_bytes() == (ROOT / "tools" / name).read_bytes(),
              f"real auditor: tools/{name} is not the repository's")
    elsewhere = base / "real elsewhere"
    elsewhere.mkdir()
    cli = Cli(layout / "packaging" / "linux_release.py", elsewhere)
    found = stream("image alpha.bin")[1000:1096]
    b = base / "real build clean"
    clean = compile_both(cc, b)
    places = ("original", "enhanced", "main")  # an engine's part of the image, or neither
    dirty = {where: compile_both(cc, base / f"real build dirty {where}", payload={where: found}) for where in places}
    if not clean or not all(dirty.values()):
        return
    check(all(found in data for data in dirty.values()) and found not in clean,
          "real auditor: the dirty fixtures do not hold the image's bytes, or the clean one does")
    built = ["--ver", "us", "--build", b]
    folder, tarball, sidecar = names_of("2026.11.0")

    stage = real_stage(base / "real stage clean", clean)
    out = base / "real out"
    r = cli("package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", out, *built)
    if check(r.returncode == 0, f"real auditor, clean stage: {r.stderr}"):
        inspect(out / tarball, stage, folder, "real auditor, clean stage")
        check_sidecar(out, tarball, sidecar, "real auditor, clean stage")
        lines = [line for line in r.stdout.splitlines() if line.startswith("audit=")]
        check(len(lines) == 1 and "all 3 module images read; payload ok: generated 0 runs/0 bytes" in lines[0],
              f"real auditor, clean stage: {lines}")
        lines = [line for line in r.stdout.splitlines() if line.startswith("schema=")]
        check(len(lines) == 2 and all("describes xenogears" in line and "stripped" in line for line in lines)
              and all(f"{SCHEMA_DIR}/{schema}:" in line for line, schema in zip(lines, SCHEMAS.values())),
              f"real schema check, clean stage: {lines}")
    # The same executable against a build of one engine: the helper refuses the build before the auditor runs.
    alone = make_build(base / "real build original alone", engine="original", inside=None)
    later = ["package", "--tag", "v2026.12.7", "--stage", stage, "--out-dir", base / "real out alone", "--ver", "us"]
    refused(cli, "real auditor, a build of the Original engine alone", [*later, "--build", alone], [stage], "not both")
    # And the real auditor itself refuses what is not the build of this executable's two parts: caches alone
    # (no link map, no part, no object).
    hollow = make_build(base / "real build hollow")
    err = refused(cli, "real auditor, a build of both engines with no link map", [*later, "--build", hollow], [stage],
                  "exited 2")
    check(not os.path.lexists(base / "real out alone") and str(base) not in err,
          f"real auditor, builds that are not this executable's: --out-dir made, or a private folder relayed: {err!r}")

    # The real schema check: a schema of another image, one naming a path of the build machine, and an
    # executable that keeps its debug information are refused, after the audit, with nothing written. Each of
    # the two schemas is checked: a fault in either one alone is a refusal.
    debug_build = base / "real build debug"
    debug = compile_both(cc, debug_build, debug=True)
    sys.path.insert(0, str(ROOT / "tools"))
    import statecheck
    sys.path.remove(str(ROOT / "tools"))
    cases = []
    for engine, schema in SCHEMAS.items():
        other = real_stage(base / f"real stage other {engine} schema", clean)
        (other / SCHEMA_DIR / schema).write_bytes(real_schema(base / "real build dirty main" / "xenogears", engine))
        cases.append((f"the {engine} engine's schema of another image", other, b, "another image", schema))
        pathy = real_stage(base / f"real stage {engine} schema path", clean)
        text = json.loads(statecheck.schema_text((pathy / SCHEMA_DIR / schema).read_bytes()))
        text["exe"] = "/synthetic-builder/build/xenogears"
        (pathy / SCHEMA_DIR / schema).write_bytes(statecheck.schema_file(json.dumps(text).encode()))
        cases.append((f"the {engine} engine's schema naming the build machine's path", pathy, b, "absolute paths",
                      schema))
    if debug:
        cases.append(("an executable with debug information", real_stage(base / "real stage unstripped", debug),
                      debug_build, "debug information", None))
    for label, st, build, needle, schema in cases:
        o = base / f"real out {label}"
        args = ["package", "--tag", "v2026.11.0", "--stage", st, "--out-dir", o, "--ver", "us", "--build", build]
        err = refused(cli, f"real schema check, {label}", args, [st], needle)
        check(not os.path.lexists(o) and "did not all pass" in err, f"real schema check, {label}: {err!r}")
        failed = [s for s in SCHEMAS.values() if f"{SCHEMA_DIR}/{s} FAILED against bin/xenogears" in err]
        check(failed == ([schema] if schema else list(SCHEMAS.values())),
              f"real schema check, {label}: {failed} refused, not {schema or 'both schemas'}")

    for where in places:
        st = real_stage(base / f"real stage dirty {where}", dirty[where])
        o = base / f"real out dirty {where}"
        what = "neither engine's part (the main)" if where == "main" else f"the {where} engine's part"
        err = refused(cli, f"real auditor, {what} holds image bytes",
                      ["package", "--tag", "v2026.11.0", "--stage", st, "--out-dir", o, "--ver", "us", "--build",
                       base / f"real build dirty {where}"], [st], "payload FAIL")
        check(not os.path.lexists(o), f"real auditor, dirty {where}: --out-dir made")
        check("payload audit of bin/xenogears FAILED" in err and "exited 1" in err,
              f"real auditor, dirty {where}: {err!r}")
        check(found[:8].hex() not in err.lower(), f"real auditor, dirty {where}: the found bytes are relayed")

    # A build to hand out: the auditor's --dist refuses an executable whose build is not XG_DIST=ON (unset or
    # OFF), and a dist executable that names a folder of the build machine (SYNTHETIC paths: a repository that is
    # nowhere, and the fixture build's own enhanced/ folder). The relayed lines name neither.
    not_dist = {}
    for label, value in (("without XG_DIST", None), ("with XG_DIST=OFF", "OFF")):
        build = base / f"real build {label}"
        data = compile_both(cc, build, dist=value)
        if not data:
            return
        st = not_dist[label] = real_stage(base / f"real stage {label}", data)
        o = base / f"real out {label}"
        err = refused(cli, f"real auditor, a build {label}", ["package", "--tag", "v2026.11.0", "--stage", st,
                                                              "--out-dir", o, "--ver", "us", "--build", build], [st],
                      "not a build to hand out")
        check(not os.path.lexists(o), f"real auditor, a build {label}: --out-dir made")
        check("exited 1" in err, f"real auditor, a build {label}: {err!r}")
        check(str(base) not in err and "<the build of bin/xenogears>" in err,
              f"real auditor, a build {label}: a private folder is relayed: {err!r}")
    repo = "/synthetic-builder/fixture-repo"
    leaky = {"original": base / "real build names its repository", "enhanced": base / "real build names itself"}
    in_repo = compile_both(cc, leaky["original"], text={"original": f"{repo}/port/src/fixture.c"}, home=repo)
    in_build = compile_both(cc, leaky["enhanced"], text={"enhanced": f"{leaky['enhanced']}/enhanced/gen/fixture.h"})
    if not in_repo or not in_build:
        return
    stages = {}
    for engine, data, leaked in (("original", in_repo, repo), ("enhanced", in_build, str(leaky["enhanced"]))):
        st = stages[engine] = real_stage(base / f"real stage path {engine}", data)
        o = base / f"real out path {engine}"
        err = refused(cli, f"real auditor, the {engine} engine's part names a build machine's folder",
                      ["package", "--tag", "v2026.11.0", "--stage", st, "--out-dir", o, "--ver", "us",
                       "--build", leaky[engine]], [st], "paths of the build machine")
        check(not os.path.lexists(o), f"real auditor, path in {engine}: --out-dir made")
        check("exited 1" in err and "[path withheld]" in err, f"real auditor, path in {engine}: {err!r}")
        check(leaked not in err and "synthetic-builder" not in err and str(base) not in err,
              f"real auditor, path in {engine}: the build machine's path is relayed: {err!r}")
    # The checks above catch the --dist request or the path redaction removed (copies of the helper).
    m = mutant(base, layout, "real-no-dist", '"--ver", ver,\n            "--dist"]', '"--ver", ver]')
    r = m("package", "--tag", "v2026.11.0", "--stage", not_dist["without XG_DIST"], "--out-dir",
          base / "real out mutant dist", "--ver", "us", "--build", base / "real build without XG_DIST")
    check(r.returncode == 0, f"--dist not asked for: the not-dist tests would not notice ({r.stderr!r})")
    m = mutant(base, layout, "real-unredacted", '    text = BUILD_PATH_LINE.sub(r"\\1  [path withheld]", text)\n', "")
    r = m("package", "--tag", "v2026.11.0", "--stage", stages["original"], "--out-dir", base / "real out mutant path",
          "--ver", "us", "--build", leaky["original"])
    check(r.returncode == 1 and repo in r.stderr, "the path redaction removed: the build-path tests would not notice")
    # The real auditor's own heading says it audited both engines' parts: a helper that does not ask for it would
    # also take the verdict on one engine (shown with the stub); here the real heading passes the unchanged helper.
    m = mutant(base, layout, "real-heading", r'\((US|JP)(, both engines)?\)', r'\((US|JP)()\)')
    refused(m, "real auditor, a helper that knows no both-engines heading",
            ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", base / "real out mutant heading", *built],
            [stage], "the auditor's output has no heading")

    # With the helper's own image check disabled, the real auditor's count still refuses a partial extraction.
    v = variant(base, layout, "real-partial", lambda copy: (copy / "disc/us/beta.bin").unlink())
    refused(v, "real auditor, an image missing", ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir",
                                                  base / "real out partial", *built], [stage], "1 of the 3")
    m = mutant(base, layout, "real-images", "    if gone:", "    if False:")
    (m.helper.parent.parent / "disc/us/beta.bin").unlink()
    refused(m, "real auditor, an image missing and the helper's check disabled",
            ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", base / "real out partial", *built],
            [stage], "cannot read")
    # A helper that reads the list more widely than the auditor: the real auditor's own count refuses it.
    m = mutant(base, layout, "real-wider", 'IMAGE_ENTRY = re.compile(r"\\{name:', 'IMAGE_ENTRY = re.compile(r"\\{\\s*name:')
    wide = m.helper.parent.parent
    (wide / "config/us/disc.yaml").write_text(LIST + "  - { name: gamma, dir: 0x01, file: 0x0F, sha1: 0}\n")
    (wide / "disc/us/gamma.bin").write_bytes(stream("image gamma.bin"))
    refused(m, "real auditor, the helper lists a module the auditor does not read",
            ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", base / "real out partial", *built],
            [stage], "read 3 module images, not all 4")
    v = variant(base, layout, "real-none", lambda copy: shutil.rmtree(copy / "disc"))
    refused(v, "real auditor, no images", ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir",
                                           base / "real out partial", *built], [stage], "3 of the 3")
    check(not os.path.lexists(base / "real out partial"), "real auditor, images missing: --out-dir made")

    cwd, env, mark = hostile(base, "real")
    r = Cli(cli.helper, cwd, env=env, isolated=False)("package", "--tag", "v2026.11.0", "--stage", stage,
                                                      "--out-dir", base / "real out hostile", *built)
    check(r.returncode == 0 and not mark.exists(), f"real auditor, hostile folders: {r.returncode} {r.stderr}")
    check(not list(layout.rglob("__pycache__")), "real auditor: bytecode was written into the checkout")
    check(all((layout / "tools" / n).read_bytes() == (ROOT / "tools" / n).read_bytes() for n in AUDITOR_FILES),
          "real auditor: the auditor or one of its modules changed")
    check(all((layout / "tools" / n).read_bytes() == (ROOT / "tools" / n).read_bytes() for n in SCHEMA_FILES),
          "real schema check: tools/state_schema.py or its modules changed")


def auditor_images(layout: Path, ver: str) -> list[str]:
    """The image files the unchanged auditor would read in a layout: its own retail_images(), in this process."""
    sys.path.insert(0, str(layout / "tools"))
    bytecode, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        mod = load(layout / "tools" / "payloadcheck.py", "payloadcheck_under_test")
        check(mod.ROOT == layout, "the auditor's root is not the layout")
        return sorted(mod.retail_images(ver))
    finally:
        sys.dont_write_bytecode = bytecode
        sys.path.remove(str(layout / "tools"))
        sys.modules.pop("payload_pe", None)
        sys.modules.pop("payload_elf", None)
        sys.modules.pop("engine_part", None)


def real_list_tests(base: Path, cc: str) -> None:
    """REAL MODULE LISTS, SYNTHETIC IMAGES: the helper reads config/us and config/jp as the unchanged auditor does."""
    for ver in ("us", "jp"):
        b = base / f"list build {ver}"
        clean = compile_both(cc, b, ver=ver.upper())
        if not clean:
            return
        stage = real_stage(base / f"list stage {ver}", clean)
        text = (ROOT / "config" / ver / "disc.yaml").read_text()
        # A count made a third way: the list's lines, comments removed, that open an entry with a name.
        lines = [line.split("#")[0] for line in text.splitlines()]
        third = [line.split("name:")[1].split(",")[0].strip() for line in lines if "name:" in line]
        check(len(third) >= 20, f"{ver}: the real list has only {len(third)} modules")
        # Every name, with both suffixes: more files than either reader should take.
        every = tuple(f"{name}{suffix}" for name in re.findall(r"name\s*:\s*(\w+)", text) for suffix in (".exe", ".bin"))
        layout = make_layout(base / f"list {ver}" / "public checkout", "real", ver=ver, listing=text, images=every)
        helper = load(layout / "packaging" / "linux_release.py", f"linux_release_list_{ver}")
        mine = sorted(p.name for p in helper.module_images(ver))
        theirs = auditor_images(layout, ver)
        check(sorted(Path(n).stem for n in mine) == theirs == sorted(third),
              f"{ver}: the helper lists {len(mine)} modules, the auditor {len(theirs)}, the list's lines {len(third)}")
        check(sum(n.endswith(".exe") for n in mine) == 1 and "main.exe" in mine, f"{ver}: the executable's image")
        # Only the helper's files: the auditor still reads every module (the suffixes are the auditor's).
        for name in every:
            if name not in mine:
                (layout / "disc" / ver / name).unlink()
        check(auditor_images(layout, ver) == theirs, f"{ver}: the auditor reads other files than the helper requires")
        # Each of the helper's files is one the auditor reads: without it, the auditor has one module fewer.
        for name in mine:
            data = (layout / "disc" / ver / name).read_bytes()
            (layout / "disc" / ver / name).unlink()
            check(len(auditor_images(layout, ver)) == len(theirs) - 1, f"{ver}: the auditor does not read {name}")
            try:
                helper.module_images(ver)
                check(False, f"{ver}: the helper accepts the images without {name}")
            except helper.ReleaseError as error:
                check(name in str(error), f"{ver}: without {name}: {error}")
            (layout / "disc" / ver / name).write_bytes(data)
        # Through the command: the unchanged auditor's own heading reports the helper's count.
        built = ["--ver", ver, "--build", b]
        elsewhere = base / f"list elsewhere {ver}"
        elsewhere.mkdir()
        cli = Cli(layout / "packaging" / "linux_release.py", elsewhere)
        r = cli("package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", base / f"list out {ver}", *built)
        check(r.returncode == 0 and r.stdout.count(f"all {len(mine)} module images read; payload ok:") == 1,
              f"{ver}: the real list through the command: {r.returncode} {r.stdout!r} {r.stderr!r}")
        print(f"note: {ver}: config/{ver}/disc.yaml lists {len(mine)} module images for the helper, "
              f"{len(theirs)} for the unchanged auditor, {len(third)} by its lines (synthetic images)")
        o = base / f"list out refused {ver}"
        v = variant(base, layout, f"list-partial-{ver}", lambda copy: (copy / "disc" / ver / mine[-1]).unlink())
        refused(v, f"{ver}: real list, one image missing", ["package", "--tag", "v2026.11.0", "--stage", stage,
                                                            "--out-dir", o, *built], [stage], mine[-1])
        m = mutant(base, layout, f"list-wider-{ver}", 'IMAGE_ENTRY = re.compile(r"\\{name:',
                   'IMAGE_ENTRY = re.compile(r"\\{\\s*name:')
        wide = m.helper.parent.parent
        (wide / "config" / ver / "disc.yaml").write_text(text + "  - { name: fixture, dir: 0x01, file: 0x7F, sha1: 0}\n")
        (wide / "disc" / ver / "fixture.bin").write_bytes(stream("image fixture.bin"))
        refused(m, f"{ver}: real list, a helper reading it more widely than the auditor",
                ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", o, *built], [stage],
                f"read {len(mine)} module images, not all {len(mine) + 1}")
        v = variant(base, layout, f"list-none-{ver}", lambda copy: shutil.rmtree(copy / "disc" / ver))
        refused(v, f"{ver}: real list, no image", ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", o,
                                                   *built], [stage], f"{len(mine)} of the {len(mine)} module images")
        # Entries of another form in the real list: block style refused; a commented one-line entry is one the
        # auditor reads when its file is there, so its image is required, and then both count it.
        listing = layout / "config" / ver / "disc.yaml"
        v = variant(base, layout, f"list-block-{ver}",
                    lambda copy: (copy / "config" / ver / "disc.yaml").write_text(
                        text + "  - name: fixture\n    dir: 0x01\n    file: 0x7F\n"))
        refused(v, f"{ver}: real list with a block-style entry", ["package", "--tag", "v2026.11.0", "--stage", stage,
                                                                  "--out-dir", o, *built], [stage], "name: keys but")
        listing.write_text(text + "  # - {name: fixture, dir: 0x01, file: 0x7F, sha1: 0}\n")
        refused(cli, f"{ver}: real list with a commented entry, no image",
                ["package", "--tag", "v2026.11.0", "--stage", stage, "--out-dir", o, *built], [stage], "fixture.bin")
        (layout / "disc" / ver / "fixture.bin").write_bytes(stream("image fixture.bin"))
        check(len(helper.module_images(ver)) == len(auditor_images(layout, ver)) == len(mine) + 1,
              f"{ver}: a commented entry is counted differently by the helper and the auditor")
        check(not os.path.lexists(o), f"{ver}: a refused real list made --out-dir")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--ver", choices=("us", "jp"), default="us")
    ap.parse_args()
    if not HELPER.is_file():
        print(f"FAIL: no {HELPER}")
        return 1
    static_checks()
    base = Path(tempfile.mkdtemp(prefix="check-linux-release-")).resolve()
    tmp = base / "tmp"
    tmp.mkdir()
    ENV["TMPDIR"] = str(tmp)
    tempfile.tempdir = str(tmp)  # the helper run in this process, too
    try:
        stub = Stub(base / "stub-control")
        layout = make_layout(base / "public" / "public checkout", "stub", stub.control)
        packaging_tests(base, layout, stub)
        cc = shutil.which("cc") or shutil.which("gcc")
        if check(cc is not None, "no C compiler (cc or gcc): the real-auditor tests need a small real executable"):
            real_auditor_tests(base, cc)
            real_list_tests(base, cc)
        leaks = [p for p in base.rglob("*.part")] + [p for p in base.rglob(".xenogears-pc-*")]
        check(not leaks, f"temporary files left: {leaks}")
        check(os.listdir(tmp) == [], f"the audits left {os.listdir(tmp)} in the temporary folder")
    finally:
        tempfile.tempdir = None
        shutil.rmtree(base, ignore_errors=True)
    if FAILURES:
        print(f"check_linux_release: {len(FAILURES)} failure(s)")
        return 1
    print("check_linux_release: ok (synthetic stages: the packaging logic and the audit's plumbing with a stub "
          "auditor; the real auditor on synthetic images and on the real US and JP module lists; not a real build, "
          "disc, run or release audit)")
    return 0


def fail_tarball(out, folder, files) -> None:
    out.write(b"\x1f\x8b partial bytes")
    raise OSError("induced failure while writing the tarball")


def fail_second(real):
    calls = []

    def publish(tmp, dest, written):
        calls.append(dest)
        if len(calls) == 2:
            raise OSError("induced failure before the .sha256")
        real(tmp, dest, written)
    return publish


if __name__ == "__main__":
    sys.exit(main())
