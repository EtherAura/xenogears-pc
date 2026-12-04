#!/usr/bin/env python3
"""The published releases' state schemas a build trusts (port/src/system/stateschemas_released.h).

    tools/state_trusted_schemas.py add SOURCE [SOURCE ...] [--what TEXT]
    tools/state_trusted_schemas.py release TAG [TAG ...] [--cache DIR] [--repo OWNER/NAME]
    tools/state_trusted_schemas.py list
    tools/state_trusted_schemas.py check

A portable save state names the schema of the build that wrote it, filed in the save folder
(statefile.h). The converter reads the writer's bytes through that schema, so it takes only this
build's own schema, one this installation filed (its MAC beside it), or a published release's: those
are listed in stateschemas_released.h, which stateportable.c includes, each by the name a state gives
it (stateHash of its JSON, statecanon.state_hash) and by what it is (BLAKE2b-256 of the JSON, which a
crafted schema cannot match). Never typed by hand: this tool writes it.

add      schemas from files: a schema (.xgschema, packed or plain JSON), a folder (every .xgschema in
         it: a state corpus, work/state-corpus/<release>, or an unpacked release), or a release
         package (.tar.gz/.tar.xz/.tar.zst, .zip/.apk, .deb, FreeBSD .pkg: every .xgschema in it).
         --what names where they came from (default: the file's name, or the corpus's release and
         configuration).
release  each TAG's packages downloaded from the port's GitHub releases (gh release download) into
         --cache (default /mnt/Games/scratch/xg-release-schemas/<tag>/assets) and added: every
         platform's schemas, both engines.
list     the entries, one a line.
check    the file is as this tool writes it (the gate tool-tests runs test_state_trusted_schemas.py).

Releases published before this list existed are in it from their packages; an entry is never
removed (a state of that release converts in every later one).
"""

from __future__ import annotations

import argparse
import hashlib
import io
import json
import re
import subprocess
import sys
import tarfile
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import statecanon  # noqa: E402 (state_hash)
import statecheck  # noqa: E402 (schema_text)

ROOT = Path(__file__).resolve().parents[1]
LIST = ROOT / "port" / "src" / "system" / "stateschemas_released.h"
CACHE = Path("/mnt/Games/scratch/xg-release-schemas")
REPO = "EtherAura/xenogears-pc"

HEAD = """/* The published releases' state schemas: a conversion takes a state saved by one of these builds
 * (port/src/system/stateportable.c, xg-89ft.6). Written by tools/state_trusted_schemas.py; never
 * edited by hand. Each: the schema's stateHash (the name a state's trailer gives it), its BLAKE2b-256
 * digest (what it is: a crafted schema of the same name does not match it), and where it came from. */
"""
LINE = re.compile(r'^XG_RELEASED_SCHEMA\(0x([0-9a-f]{16})ull, "([0-9a-f]{64})", "([^"\\]*)"\)$')


def identity(data: bytes) -> tuple[int, str]:
    """A schema file's (stateHash, BLAKE2b-256 hex) of its JSON, the bytes the game hashes."""
    text = statecheck.schema_text(data)
    json.loads(text)  # a schema, not some other file of that name
    return statecanon.state_hash(text), hashlib.blake2b(text, digest_size=32).hexdigest()


def shown(path: Path) -> str:
    return str(path.relative_to(ROOT)) if path.is_relative_to(ROOT) else str(path)


def read_list(path: Path | None = None) -> list[tuple[int, str, str]]:
    path = path or LIST
    if not path.exists():
        return []
    rows = []
    for line in path.read_text().splitlines():
        m = LINE.match(line)
        if m:
            rows.append((int(m.group(1), 16), m.group(2), m.group(3)))
        elif line.startswith("XG_RELEASED_SCHEMA"):
            raise SystemExit(f"{path}: a line this tool did not write: {line}")
    return rows


def text_of(rows: list[tuple[int, str, str]]) -> str:
    return HEAD + "".join(f'XG_RELEASED_SCHEMA(0x{h:016x}ull, "{d}", "{w}")\n' for h, d, w in rows)


def merged(rows, new) -> list[tuple[int, str, str]]:
    """The entries with new ones, each (hash, digest) once (the first source's name kept), sorted."""
    seen = {(h, d) for h, d, _ in rows}
    out = list(rows)
    for h, d, w in new:
        if (h, d) not in seen:
            seen.add((h, d))
            out.append((h, d, w))
    return sorted(out, key=lambda r: (r[2], r[0]))


def clean(what: str) -> str:
    return re.sub(r'["\\\n]', "", what)


# ---- where schemas are ------------------------------------------------------------------------------


def _zstd(data: bytes) -> bytes:
    try:
        from compression import zstd  # Python 3.14
        return zstd.decompress(data)
    except ImportError:
        return subprocess.run(["zstd", "-dc"], input=data, capture_output=True, check=True).stdout


def _tar_schemas(data: bytes, what: str):
    if data[:4] == b"\x28\xb5\x2f\xfd":
        data = _zstd(data)
    with tarfile.open(fileobj=io.BytesIO(data)) as tar:
        for m in tar:
            if m.isfile() and m.name.endswith(".xgschema"):
                yield f"{what}:{Path(m.name).name}", tar.extractfile(m).read()


def _deb_schemas(data: bytes, what: str):
    if data[:8] != b"!<arch>\n":
        raise ValueError(f"{what}: not a .deb")
    at = 8
    while at + 60 <= len(data):
        name, size = data[at:at + 16].decode().strip().rstrip("/"), int(data[at + 48:at + 58])
        body = data[at + 60:at + 60 + size]
        if name.startswith("data.tar"):
            yield from _tar_schemas(body, what)
        at += 60 + size + (size & 1)


def package_schemas(path: Path, what: str):
    """(name, bytes) of every .xgschema in a package."""
    data = path.read_bytes()
    if data[:2] == b"PK":
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            for n in z.namelist():
                if n.endswith(".xgschema"):
                    yield f"{what}:{Path(n).name}", z.read(n)
    elif data[:8] == b"!<arch>\n":
        yield from _deb_schemas(data, what)
    else:
        yield from _tar_schemas(data, what)


PACKAGE = re.compile(r"\.(tar\.gz|tgz|tar\.xz|tar\.zst|zip|apk|deb|pkg)$")


def schemas_of(source: Path, what: str | None):
    """(name, bytes) of the schemas a source holds."""
    if source.is_dir():
        manifest = source / "manifest.json"
        release = json.loads(manifest.read_text()).get("release") if manifest.exists() else None
        for f in sorted(source.rglob("*.xgschema")):
            if "executables" in f.relative_to(source).parts:
                continue  # (a corpus's kept packages: add them as packages)
            config = f.relative_to(source).parts[0] if release else ""
            yield f"{what or release or source.name} {config}".strip(), f.read_bytes()
    elif PACKAGE.search(source.name):
        yield from package_schemas(source, what or source.name)
    else:
        yield what or source.name, source.read_bytes()


def add(sources: list[Path], what: str | None) -> int:
    rows = read_list()
    new = []
    for s in sources:
        found = 0
        for name, data in schemas_of(s, what):
            h, d = identity(data)
            new.append((h, d, clean(name)))
            found += 1
        print(f"{s}: {found} schemas")
        if not found:
            raise SystemExit(f"{s}: no state schema in it")
    out = merged(rows, new)
    LIST.write_text(text_of(out))
    print(f"{shown(LIST)}: {len(out)} entries ({len(out) - len(rows)} new)")
    return 0


ASSETS = re.compile(r"-(linux-[^.]+\.tar\.gz|windows-x64\.zip|android-[^.]+\.apk|freebsd[^.]*\.pkg)$|_amd64\.deb$")


def release(tags: list[str], cache: Path, repo: str) -> int:
    sources = []
    for tag in tags:
        folder = cache / tag / "assets"
        folder.mkdir(parents=True, exist_ok=True)
        view = subprocess.run(["gh", "release", "view", tag, "-R", repo, "--json", "assets", "--jq",
                               ".assets[].name"], capture_output=True, text=True)
        if view.returncode:
            print(f"{tag}: could not read release on {repo} ({view.stderr.strip()[-200:]})", file=sys.stderr)
            return 1
        listed = view.stdout.split()
        wanted = [a for a in listed if ASSETS.search(a)]
        if not wanted:
            print(f"{tag}: no supported package assets on {repo}", file=sys.stderr)
            return 1
        for a in wanted:
            if not (folder / a).exists():
                subprocess.run(["gh", "release", "download", tag, "-R", repo, "-p", a, "-D", str(folder)], check=True)
        sources += [(folder / a, f"{tag} {a}") for a in wanted]
    rows = read_list()
    new = []
    for path, what in sources:
        n = 0
        for name, data in package_schemas(path, what):
            h, d = identity(data)
            new.append((h, d, clean(name)))
            n += 1
        if not n:
            print(f"{what}: no .xgschema entries", file=sys.stderr)
            return 1
        print(f"{path.name}: {n} schemas")
    out = merged(rows, new)
    LIST.write_text(text_of(out))
    print(f"{shown(LIST)}: {len(out)} entries ({len(out) - len(rows)} new)")
    return 0


def check(path: Path | None = None) -> int:
    path = path or LIST
    rows = read_list(path)
    if path.read_text() != text_of(sorted(rows, key=lambda r: (r[2], r[0]))):
        print(f"{path}: not as tools/state_trusted_schemas.py writes it (add again to rewrite it)")
        return 1
    if len({(h, d) for h, d, _ in rows}) != len(rows):
        print(f"{path}: an entry twice")
        return 1
    print(f"{shown(path)}: {len(rows)} entries")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    a = sub.add_parser("add")
    a.add_argument("sources", nargs="+", type=Path)
    a.add_argument("--what")
    r = sub.add_parser("release")
    r.add_argument("tags", nargs="+")
    r.add_argument("--cache", type=Path, default=CACHE)
    r.add_argument("--repo", default=REPO)
    sub.add_parser("list")
    sub.add_parser("check")
    args = ap.parse_args(argv)
    if args.cmd == "add":
        return add(args.sources, args.what)
    if args.cmd == "release":
        return release(args.tags, args.cache, args.repo)
    if args.cmd == "list":
        for h, d, w in read_list():
            print(f"{h:016x} {d} {w}")
        return 0
    return check()


if __name__ == "__main__":
    sys.exit(main())
