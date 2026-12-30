#!/usr/bin/env python3
"""The published releases' state schemas a build trusts (port/src/system/stateschemas_released.h).

    tools/state_trusted_schemas.py add SOURCE [SOURCE ...] [--what TEXT]
    tools/state_trusted_schemas.py release TAG [TAG ...] [--cache DIR] [--repo OWNER/NAME]
    tools/state_trusted_schemas.py admit TAG [--cache DIR]
    tools/state_trusted_schemas.py stage-draft TAG
    tools/state_trusted_schemas.py list
    tools/state_trusted_schemas.py check
    tools/state_trusted_schemas.py names PACKAGE [PACKAGE ...]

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
admit    register a public release's checksum-verified packages and gated corpus, commit the
         registry, then admit the corpus to history. Called by the release integrator on main.
stage-draft  move a still-draft release's canonical corpus (work/state-corpus/TAG) to
         work/state-corpus/.TAG.pending, out of source verification until admit.
list     the entries, one a line.
names    read-only check of the converter's variable names and sizes in each packaged layout
         (.zip, .apk, .tar.gz, .deb, .pkg, or a .xgschema itself). No change to the trusted list.
check    the file is as this tool writes it (the gate tool-tests runs test_state_trusted_schemas.py).

Releases published before this list existed are in it from their packages; an entry is never
removed (a state of that release converts in every later one).
"""

from __future__ import annotations

import argparse
import hashlib
import io
import json
import os
import re
import secrets
import stat
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from contextlib import contextmanager, suppress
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


def write_list(rows: list[tuple[int, str, str]]) -> None:
    """Replace the registry only after the complete list has been written and closed."""
    try:
        mode = stat.S_IMODE(LIST.stat().st_mode)
    except FileNotFoundError:
        mode = None
    temp = LIST.with_name(f".{LIST.name}.{secrets.token_hex(8)}.tmp")
    stream = temp.open("x")  # Exclusive creation applies the usual umask for a new registry.
    try:
        with stream:
            stream.write(text_of(rows))
        if mode is not None:
            temp.chmod(mode)
        temp.replace(LIST)
    except BaseException:
        with suppress(OSError):  # Preserve the original error if cleanup also fails.
            temp.unlink()
        raise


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
    while at < len(data):
        header = data[at:at + 60]
        if len(header) != 60:
            raise ValueError(f"{what}: truncated ar member header")
        if header[58:] != b"`\n":
            raise ValueError(f"{what}: invalid ar header terminator")
        field = header[48:58].strip(b" ")
        if not field.isdigit():
            raise ValueError(f"{what}: invalid ar member size")
        size = int(field)
        at += 60
        end = at + size
        if end > len(data):
            raise ValueError(f"{what}: truncated ar member body")
        name = header[:16].decode().strip().rstrip("/")
        if name.startswith("data.tar"):
            yield from _tar_schemas(data[at:end], what)
        at = end + (size & 1)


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


def check_names(sources: list[Path]) -> int:
    import state_schema

    failed = 0
    for path in sources:
        count = 0
        try:
            for name, data in schemas_of(path, None):
                count += 1
                if not data.startswith(statecheck.SCHEMA_MAGIC):
                    raise ValueError(f"{name} is not a packed schema")
                schema = json.loads(statecheck.schema_text(data))
                if not isinstance(schema, dict):
                    raise ValueError(f"{name} is not a layout object")
                errors = state_schema.converter_names(schema)
                for error in errors:
                    print(f"{name} ({schema.get('version', '?')}): {error}", file=sys.stderr)
                failed += bool(errors)
            if not count:
                raise ValueError("no schemas")
            print(f"{path}: checked {count} layouts")
        except (ValueError, OSError, EOFError, tarfile.TarError, zipfile.BadZipFile, subprocess.CalledProcessError) as e:
            print(f"{path}: {e}", file=sys.stderr)
            failed += 1
    return int(failed != 0)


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
    write_list(out)
    print(f"{shown(LIST)}: {len(out)} entries ({len(out) - len(rows)} new)")
    return 0


ASSETS = re.compile(r"-(linux-[^.]+\.tar\.gz|windows-x64\.zip|android-[^.]+\.apk|freebsd[^.]*\.pkg)$|_amd64\.deb$")


@contextmanager
def download_folder(tag: str, file: Path):
    """A new temporary folder for gh to download the asset `file.name` into, which is moved to `file` only when the
    block ends without an exception: a file in the cache is taken for complete, so one cut off halfway must never have
    its name there. The folder is beside `file`'s own, on the same file system, so the move is one step."""
    # (a cleanup that fails must not hide why the download did)
    with tempfile.TemporaryDirectory(prefix="download-", dir=file.parent.parent, ignore_cleanup_errors=True) as temp:
        yield temp
        got = Path(temp) / file.name
        if not got.is_file():
            raise SystemExit(f"{tag}: could not download {file.name}: gh reported success but wrote no such file")
        got.replace(file)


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
                with download_folder(tag, folder / a) as temp:
                    subprocess.run(["gh", "release", "download", tag, "-R", repo, "-p", a, "-D", temp], check=True)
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
    write_list(out)
    print(f"{shown(LIST)}: {len(out)} entries ({len(out) - len(rows)} new)")
    return 0


def run_gh(failed: str, args: list[str], stdout: int | None = None) -> str | None:
    """Run gh with these arguments and return its standard output (asked for with subprocess.PIPE). A gh that cannot
    be started or fails is a SystemExit: `failed`, then the reason, which is the end of gh's standard error."""
    try:
        done = subprocess.run(["gh", *args], stdout=stdout, stderr=subprocess.PIPE, text=True, errors="replace")
    except OSError as error:
        raise SystemExit(f"{failed}: {error}") from error
    if done.returncode:
        raise SystemExit(f"{failed}: {done.stderr.strip()[-500:] or f'gh ended with exit code {done.returncode}'}")
    sys.stderr.write(done.stderr)
    return done.stdout


def release_view(tag: str) -> dict:
    failed = f"{tag}: could not read the release on {REPO}"
    answer = run_gh(failed, ["release", "view", tag, "-R", REPO, "--json", "tagName,isDraft,assets"], subprocess.PIPE)
    try:
        return json.loads(answer)
    except json.JSONDecodeError as error:
        raise SystemExit(f"{failed}: gh's answer is not JSON ({error})") from error


def published_packages(tag: str, cache: Path) -> list[Path]:
    from state_corpus import sha256

    view = release_view(tag)
    if view.get("tagName") != tag or view.get("isDraft") is not False:
        raise SystemExit(f"{tag}: wait for the public PC release before registering its schemas")
    assets = {asset["name"]: asset for asset in view["assets"]}
    names = sorted(name for name in assets if ASSETS.search(name))
    entries = [entry for name in names for entry in (name, name + ".sha256")]
    if not names or any(name not in assets or not re.fullmatch(r"[A-Za-z0-9_.-]+", name) for name in entries):
        raise SystemExit(f"{tag}: missing package or checksum assets")
    fingerprint = hashlib.sha256(json.dumps([assets[name] for name in entries], sort_keys=True).encode()).hexdigest()
    folder = cache / tag / fingerprint / "assets"
    folder.mkdir(parents=True, exist_ok=True)
    for name in entries:
        if not (folder / name).exists():
            with download_folder(tag, folder / name) as temp:
                run_gh(f"{tag}: could not download {name}",
                       ["release", "download", tag, "-R", REPO, "-p", name, "-D", temp])
    paths = [folder / name for name in names]
    for path in paths:
        fields = (folder / (path.name + ".sha256")).read_text().split()
        if (len(fields) != 2 or fields[1].lstrip("*") != path.name or sha256(path) != fields[0]):
            raise SystemExit(f"{tag}: checksum mismatch for {path.name}")
    return paths


def corpus_paths(tag: str) -> tuple[Path, Path]:
    from state_corpus import CORPORA, TAG

    if not TAG.fullmatch(tag):
        raise SystemExit(f"Invalid release tag: {tag}")
    return CORPORA / f".{tag}.pending", CORPORA / tag


def stage_draft(tag: str) -> int:
    """Move a corpus made by an older release run out of source verification until publication."""
    from state_corpus import CorpusError, read_manifest

    staged, canonical = corpus_paths(tag)
    if canonical.exists():
        view = release_view(tag)
        if view.get("tagName") != tag or view.get("isDraft") is not True:
            return 0
        if staged.exists():
            raise SystemExit(f"{tag}: both a staged and a canonical corpus exist")
        try:
            manifest = read_manifest(canonical)
        except CorpusError as error:
            raise SystemExit(f"{tag}: {error}") from error
        if manifest.get("release") != tag:
            raise SystemExit(f"{tag}: the canonical directory contains a different release")
        canonical.rename(staged)
        print(f"{tag}: staged the draft corpus outside canonical history")
    return 0


def admit(tag: str, cache: Path) -> int:
    from state_corpus import RELEASE_CONFIGS, CorpusError, check_corpus, read_manifest, sha256

    staged, canonical = corpus_paths(tag)
    corpus = staged if staged.is_dir() else canonical
    if not corpus.is_dir():
        raise SystemExit(f"{tag}: no staged or canonical corpus")
    try:
        manifest = read_manifest(corpus)
    except CorpusError as error:
        raise SystemExit(f"{tag}: {error}") from error
    for key in ("source", "gate"):  # (read_manifest requires neither)
        if not isinstance(manifest.get(key), dict):
            raise SystemExit(f"{tag}: no {key} object in the corpus's manifest")
    source = manifest["source"]
    if (manifest["release"] != tag or not manifest["canonical"] or manifest["gate"].get("passed") is not True
            or set(manifest["configs"]) != RELEASE_CONFIGS or manifest.get("failed")
            or source.get("kind") != "release" or source.get("tag") != tag):
        raise SystemExit(f"{tag}: expected a complete, gated release corpus")
    if corpus == staged and canonical.exists():
        raise SystemExit(f"{tag}: a canonical corpus already exists")
    problems = check_corpus(corpus)
    if problems:
        raise SystemExit(f"{tag}: {problems[0]}")
    packages = published_packages(tag, cache)
    tarball = next((path for path in packages if path.name == source.get("tarball")), None)
    if tarball is None or sha256(tarball) != source.get("sha256"):
        raise SystemExit(f"{tag}: the published Linux asset differs from the gated corpus")

    entries = []
    for path in packages:
        package_entries = list(package_schemas(path, f"{tag} {path.name}"))
        if not package_entries:
            raise SystemExit(f"{tag}: {path.name} has no schemas")
        entries.extend(package_entries)
    entries.extend(schemas_of(corpus, tag))
    relative = str(LIST.relative_to(ROOT))
    git = ["git", "-C", str(ROOT)]
    if subprocess.check_output([*git, "branch", "--show-current"], text=True).strip() != "main":
        raise SystemExit(f"{tag}: register release schemas from main")
    if subprocess.run([*git, "diff", "--quiet", "HEAD", "--", relative]).returncode:
        raise SystemExit(f"{tag}: the schema registry has uncommitted changes")
    updated = text_of(merged(read_list(), [(*identity(data), clean(name)) for name, data in entries]))
    previous = LIST.read_text()
    if updated != previous:
        with tempfile.NamedTemporaryFile("w", dir=LIST.parent, delete=False) as stream:
            stream.write(updated)
            os.fchmod(stream.fileno(), LIST.stat().st_mode & 0o777)
            temp = Path(stream.name)
        try:
            if LIST.read_text() != previous:
                raise SystemExit(f"{tag}: the schema registry changed during admission")
            temp.replace(LIST)
            commit = subprocess.run([*git, "-c", "core.hooksPath=/dev/null", "commit", "--only", "-m",
                                     f"Save states: Register {tag} published schemas", "--", relative])
            if commit.returncode:
                if LIST.read_text() == updated:
                    LIST.write_text(previous)
                raise SystemExit(commit.returncode)
        finally:
            temp.unlink(missing_ok=True)
    if corpus == staged:
        staged.rename(canonical)
    print(f"{tag}: published schemas registered and corpus admitted")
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
    automatic = sub.add_parser("admit")
    automatic.add_argument("tag")
    automatic.add_argument("--cache", type=Path, default=CACHE)
    stage = sub.add_parser("stage-draft")
    stage.add_argument("tag")
    sub.add_parser("names").add_argument("sources", nargs="+", type=Path)
    sub.add_parser("list")
    sub.add_parser("check")
    args = ap.parse_args(argv)
    if args.cmd == "names":
        return check_names(args.sources)
    if args.cmd == "add":
        return add(args.sources, args.what)
    if args.cmd == "release":
        return release(args.tags, args.cache, args.repo)
    if args.cmd == "admit":
        return admit(args.tag, args.cache)
    if args.cmd == "stage-draft":
        return stage_draft(args.tag)
    if args.cmd == "list":
        for h, d, w in read_list():
            print(f"{h:016x} {d} {w}")
        return 0
    return check()


if __name__ == "__main__":
    sys.exit(main())
