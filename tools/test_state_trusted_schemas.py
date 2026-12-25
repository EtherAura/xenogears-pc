#!/usr/bin/env python3
"""tools/state_trusted_schemas.py: the published releases' schemas a build trusts (xg-89ft.6).

The committed list (port/src/system/stateschemas_released.h) is as the tool writes it; a schema's identity is
the game's (stateHash of its JSON, the trailer's name for it) and BLAKE2b-256 of the JSON in either form (plain,
or packed "XGSCHEMA"); `add` takes schema files, folders and packages (tar.gz, zip/apk), each entry once, sorted;
a hand-edited line is refused. A .deb and a zstd tar (made here, no file kept) give exactly their schemas.
`admit` registers a public release's checksum-verified packages and its gated corpus (one commit of the registry
only, then the staged corpus made canonical) and refuses anything less; `stage-draft` moves a draft release's
canonical corpus aside (gh and git are stand-ins here). A download that `admit` or `release` could not finish leaves
nothing in the cache that a later run would take for the asset."""

import errno
import hashlib
import io
import json
import re
import shutil
import stat
import sys
import tarfile
import tempfile
import zipfile
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from subprocess import PIPE, CalledProcessError, CompletedProcess
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import state_corpus as corpus_tool  # noqa: E402 (CORPORA, the manifest admit reads)
import state_trusted_schemas as ts  # noqa: E402
import statecanon  # noqa: E402
import statecheck  # noqa: E402

failures = 0


def check(ok, what):
    global failures
    if not ok:
        failures += 1
        print(f"FAIL {what}")


def result(action):
    """What action() returns, or the exception it raised."""
    try:
        return action()
    except Exception as error:
        return error


def temporary(folder: str, release: Path) -> bool:
    """Whether the folder gh is told to download into is a new one, in the release's own cache folder and beside its
    `assets`, where only a complete file may be."""
    path = Path(folder)
    return (path.parent == release and path.name != "assets" and (release / "assets").is_dir()
            and path.is_dir() and not any(path.iterdir()))


def check_interrupted_write(command, action, original, new):
    """Run out of space after the registry header, then retry the same import."""
    open_path = Path.open
    full = OSError(errno.ENOSPC, "no space left on device")

    def interrupted_open(path, *args, **kwargs):
        stream = open_path(path, *args, **kwargs)
        if path.parent == ts.LIST.parent and stream.writable():
            write = stream.write

            def write_header(text):
                write(text[:len(ts.HEAD)])
                stream.flush()
                check(path.read_text() == ts.HEAD, f"{command} wrote just the header before ENOSPC")
                raise full

            stream.write = write_header
        return stream

    with tempfile.TemporaryDirectory(dir=ts.LIST.parent) as folder, \
            patch.object(ts, "LIST", Path(folder) / "list.h"):
        before = ts.text_of([original]).encode()
        ts.LIST.write_bytes(before)
        ts.LIST.chmod(0o640)
        with patch.object(Path, "open", interrupted_open):
            try:
                action()
            except OSError as error:
                check(error is full, f"{command} propagates the write error ({error!r})")
            else:
                check(False, f"{command} did not raise ENOSPC")
        check(ts.LIST.read_bytes() == before, f"{command} preserves registry bytes after ENOSPC")
        check(stat.S_IMODE(ts.LIST.stat().st_mode) == 0o640, f"{command} preserves the mode after ENOSPC")
        check(list(Path(folder).iterdir()) == [ts.LIST], f"{command} leaves no temporary file after ENOSPC")

        check(action() == 0, f"{command} succeeds on retry")
        check(ts.read_list() == [new, original], f"{command} retains both entries on retry")
        check(stat.S_IMODE(ts.LIST.stat().st_mode) == 0o640, f"{command} keeps the mode on retry")
        check(ts.check() == 0, f"{command} writes a valid registry on retry")
        check(list(Path(folder).iterdir()) == [ts.LIST], f"{command} leaves no temporary file on retry")


def check_release(tmp, packed, other):
    repo = "example/test"
    cache = tmp / "cache"
    package = "xg-windows-x64.zip"
    empty_package = "empty-windows-x64.zip"
    views = {
        "draft": (0, f"notes.txt\n{package}\n", ""),
        "missing": (1, "", "release not found"),
        "unsupported": (0, "notes.txt\n", ""),
        "empty": (0, f"{empty_package}\n", ""),
    }

    def run_gh(args, **kwargs):
        tag = args[3]
        if args == ["gh", "release", "view", tag, "-R", repo, "--json", "assets", "--jq", ".assets[].name"]:
            return CompletedProcess(args, *views[tag])
        asset = {"draft": package, "empty": empty_package}[tag]
        if (args[:-1] != ["gh", "release", "download", tag, "-R", repo, "-p", asset, "-D"]
                or not temporary(args[-1], cache / tag)):
            raise AssertionError(f"unexpected command: {args}")
        with zipfile.ZipFile(Path(args[-1]) / asset, "w") as archive:
            if tag == "draft":
                archive.writestr("schemas/original.xgschema", packed)
                archive.writestr("schemas/enhanced.xgschema", other)
                archive.writestr("copy/enhanced.xgschema", statecheck.schema_file(other))
            else:
                archive.writestr("notes.txt", "no schema")
        return CompletedProcess(args, 0)

    original = (*ts.identity(packed), "existing source")
    new = (*ts.identity(other), f"draft {package}:enhanced.xgschema")
    # An extra newline exposes any rewrite even when the parsed entries stay the same.
    before = (ts.text_of([original]) + "\n").encode()
    ts.LIST.write_bytes(before)

    with patch.object(ts.subprocess, "run", side_effect=run_gh):
        args = ["release", "--repo", repo, "--cache", str(cache)]
        for tag, diagnostic in (
            ("missing", "missing: could not read release"),
            ("unsupported", "unsupported: no supported package assets"),
            ("empty", f"empty {empty_package}: no .xgschema entries"),
        ):
            err = io.StringIO()
            with redirect_stderr(err):
                code = ts.main([*args, "draft", tag])
            check(code != 0, f"release fails when a valid tag precedes {tag}")
            check(diagnostic in err.getvalue(), f"release identifies {tag} ({err.getvalue()!r})")
            check(ts.LIST.read_bytes() == before, f"release preserves list bytes after {tag}")

        check(ts.main([*args, "draft"]) == 0, "release imports a draft with one supported platform")
        check(ts.read_list() == [new, original], "release merges schemas once and preserves first sources")

        # The retry can recover the old schema only from the registry.
        (cache / "draft" / "assets" / package).write_bytes(zip_of({"schemas/enhanced.xgschema": other}))
        check_interrupted_write("release", lambda: ts.main([*args, "draft"]), original, new)

    # A download that did not finish leaves nothing a later run with the same cache would take for the package.
    def broken_gh(ending):
        """run_gh, but its download writes part of the package and raises `ending`, or for None succeeds without the
        file."""
        def run(args, **kwargs):
            done = run_gh(args, **kwargs)
            if args[2] == "download":
                if kwargs != {"check": True}:
                    raise AssertionError(f"unexpected options: {kwargs}")
                file = Path(args[-1]) / package
                if ending is None:
                    file.unlink()
                else:
                    file.write_bytes(file.read_bytes()[:100])
                    raise ending
            return done
        return run

    release = cache / "draft"
    for what, ending in (("a download that fails halfway", CalledProcessError(1, ["gh"])),
                         ("a download interrupted halfway", KeyboardInterrupt()),
                         ("a gh that succeeds without writing the file", None)):
        shutil.rmtree(release)
        ts.LIST.write_bytes(before)
        with patch.object(ts.subprocess, "run", side_effect=broken_gh(ending)):
            try:
                ended = ts.main([*args, "draft"])
            except BaseException as error:
                ended = error
        if ending is None:
            check(isinstance(ended, SystemExit) and str(ended.code).startswith("draft: ")
                  and package in str(ended.code),
                  f"release ends in a SystemExit naming the tag and the file after {what} ({ended!r})")
        else:
            check(ended is ending, f"release raises what gh ended in after {what} ({ended!r})")
        left = sorted(release.rglob("*"))
        check(left == [release / "assets"], f"release leaves no file and no temporary folder after {what} ({left})")
        check(ts.LIST.read_bytes() == before, f"release preserves list bytes after {what}")

        with patch.object(ts.subprocess, "run", side_effect=run_gh) as gh:
            for asked, when in ((["view", "download"], "a retry with the same cache"), (["view"], "a complete file")):
                gh.reset_mock()
                ended = result(lambda: ts.main([*args, "draft"]))
                check(ended == 0, f"release succeeds with {when} after {what} ({ended!r})")
                got = [call.args[0][2] for call in gh.call_args_list]
                check(got == asked, f"release asks gh for {asked} with {when} after {what} ({got})")
                check(ts.read_list() == [new, original], f"release merges the schemas with {when} after {what}")
        left = sorted(release.rglob("*"))
        check(left == [release / "assets", release / "assets" / package],
              f"release keeps just the package in its cache after {what} and a retry ({left})")


# ---- admit and stage-draft: a public release's schemas registered, its corpus admitted --------------------

TAG = "v2026.12.7"
LINUX = f"xenogears-pc-{TAG}-linux-x86_64.tar.gz"
WINDOWS = f"xenogears-pc-{TAG}-windows-x64.zip"
DEB = f"xenogears-pc_{TAG[1:]}_amd64.deb"
GIT = ["git", "-C", str(ts.ROOT)]


def schema(name: str) -> bytes:
    return json.dumps({"version": name, "types": {}, "functions": []}).encode()


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def tar_of(entries: dict, mode: str) -> bytes:
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode=mode) as tar:
        for name, data in entries.items():
            info = tarfile.TarInfo(name)
            info.size = len(data)
            tar.addfile(info, io.BytesIO(data))
    return buf.getvalue()


def tar_gz(entries: dict) -> bytes:
    return tar_of(entries, "w:gz")


def zstd_frame(data: bytes, block=4096) -> bytes:
    """data as a zstd frame of raw blocks (RFC 8878, 3.1.1), so making one needs no compressor: the magic number,
    a header (single segment, a 4-byte content size, no checksum, no dictionary), then the blocks, each after its
    3-byte header (bit 0: the last one; bits 1-2: the type, 0 for raw; the rest: its size)."""
    out = (0xFD2FB528).to_bytes(4, "little") + bytes([2 << 6 | 1 << 5]) + len(data).to_bytes(4, "little")
    for at in range(0, len(data), block):
        part = data[at:at + block]
        out += (len(part) << 3 | (at + block >= len(data))).to_bytes(3, "little") + part
    return out


def tar_zst(entries: dict) -> bytes:
    return zstd_frame(tar_of(entries, "w"))


def deb(entries: dict, pack=tar_gz, data_name="data.tar.gz") -> bytes:
    """A .deb of these files: an ar archive, each member after its 60-byte header and an odd-sized one followed
    by a padding byte. Its control archive holds a schema no reader may return, and has an odd size (gzip allows
    zeros after its data), so data.tar is found only by a reader that skips the padding."""
    control = tar_gz({"control": b"Package: xenogears-pc\n", "control.xgschema": schema("control")})
    control += b"\0" * (1 - len(control) % 2)
    out = b"!<arch>\n"
    for name, data in (("debian-binary", b"2.0\n"), ("control.tar.gz", control), (data_name, pack(entries))):
        out += f"{name:<16}{0:<12}{0:<6}{0:<6}{'100644':<8}{len(data):<10}`\n".encode() + data
        out += b"\n" * (len(data) % 2)
    return out


def zip_of(entries: dict) -> bytes:
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as archive:
        for name, data in entries.items():
            archive.writestr(name, data)
    return buf.getvalue()


def zstd_ways() -> list:
    """The decompressors ts._zstd can use on this host: (its name, the sys.modules entries that make it the one
    used). Python's own comes first there, so the program is reached by hiding that module."""
    ways = []
    try:
        from compression import zstd  # noqa: F401 (Python 3.14)
        ways.append(("Python's compression.zstd", {}))
    except ImportError:
        pass
    if shutil.which("zstd"):
        ways.append(("the zstd program", {"compression": None}))
    return ways


def check_packages(tmp: Path):
    """package_schemas on a .deb and on zstd archives: exactly the schemas of the files, by name and bytes."""
    packed = statecheck.schema_file(schema("packed"))
    entries = {"usr/share/doc/xenogears-pc/copyright": b"text", "usr/share/xenogears-pc/packed.xgschema": packed,
               "usr/share/xenogears-pc/plain.xgschema": schema("plain")}
    want = [("release:packed.xgschema", packed), ("release:plain.xgschema", schema("plain"))]

    def read(name: str, data: bytes):
        """The package's schemas, or what reading it raised."""
        (tmp / name).write_bytes(data)
        try:
            return list(ts.package_schemas(tmp / name, "release"))
        except Exception as error:
            return error

    got = read("package_amd64.deb", deb(entries))
    check(got == want, f"a .deb gives its data archive's schemas and not its control archive's ({got!r})")

    # Make the last member odd, as deb() does for the control archive.
    payload = tar_gz(entries)
    payload += b"\0" * (1 - len(payload) % 2)
    package = deb(entries, lambda _: payload)
    at = package.index(b"data.tar.gz ")
    check(read("unpadded.deb", package[:-1]) == want, "an odd final member needs no trailing padding")
    short = package[:-9]  # Remove the ar padding byte and eight bytes of the member itself.
    check(read("short.tar.gz", short[at + 60:]) == want, "the short data member still yields both schemas")
    bad_end = package[:at + 58] + b"!\n" + package[at + 60:]
    signed = package[:at + 48] + f"+{len(payload):<9}".encode() + package[at + 58:]

    before = ts.text_of([(*ts.identity(schema("existing")), "existing source")]).encode()
    with patch.object(ts, "LIST", tmp / "deb-registry.h"):
        for name, data, reason in (
            ("short.deb", short, "truncated ar member body"),
            ("terminator.deb", bad_end, "invalid ar header terminator"),
            ("partial.deb", package + b"next", "truncated ar member header"),
            ("signed.deb", signed, "invalid ar member size"),
        ):
            path = tmp / name
            path.write_bytes(data)
            ts.LIST.write_bytes(before)
            try:
                result = ts.add([path], None)
            except ValueError as error:
                check(str(error) == f"{name}: {reason}", f"add identifies {name} and {reason} ({error})")
            else:
                check(False, f"add accepted {name} (returned {result})")
            check(ts.LIST.read_bytes() == before, f"add preserves the registry bytes for {name}")

    ways = zstd_ways()
    if not ways:
        print("the zstd cases DID NOT RUN: no compression.zstd in this Python and no zstd program")
    for way, modules in ways:
        # The calls are counted: Python 3.14's tarfile reads zstd by itself, which would hide a _zstd never reached.
        with patch.dict(sys.modules, modules), patch.object(ts, "_zstd", wraps=ts._zstd) as unpacked, \
                patch.object(ts.subprocess, "run", wraps=ts.subprocess.run) as program:
            got = read("package.tar.zst", tar_zst(entries))
            check(got == want, f"a .tar.zst gives its schemas, read with {way} ({got!r})")
            got = read("package-zst_amd64.deb", deb(entries, tar_zst, "data.tar.zst"))
            check(got == want, f"a .deb with a data.tar.zst gives its schemas, read with {way} ({got!r})")
        used = (unpacked.call_count, program.call_count)
        check(used == (2, 2 if modules else 0), f"both zstd cases went through the tool's _zstd and {way} {used}")
        print(f"the zstd cases ran with {way}")


def write_corpus(folder: Path, linux_sha: str, **changes) -> None:
    """A minimal corpus as state_corpus.py writes one: four configurations, one case with its files and its
    writer's schema."""
    case_dir = folder / "us-original" / "cases" / "title"
    case_dir.mkdir(parents=True)
    for name in ("slot1.xgs", "pad.txt", "invariants.log", "sweep.log"):
        (case_dir / name).write_bytes(name.encode())
    (folder / "us-original" / "schemas").mkdir()
    (folder / "us-original" / "schemas" / "s1.xgschema").write_bytes(statecheck.schema_file(schema("corpus")))
    case = {"id": "title", "config": "us-original", "dir": "us-original/cases/title", "region": "us", "disc": "1",
            "vblank": 100, "run": 600, "schema": "s1", "build": "b", "reader_env": {},
            "slot_sha256": digest(b"slot1.xgs")}
    manifest = {
        "kind": "xenogears-pc state corpus", "format": corpus_tool.FORMAT, "release": TAG, "canonical": True,
        "configs": {c: {"region": c.split("-")[0], "engine": c.split("-")[1]}
                    for c in sorted(corpus_tool.RELEASE_CONFIGS)},
        "cases": [case], "order": [TAG], "gate": {"passed": True},
        "source": {"kind": "release", "tag": TAG, "tarball": LINUX, "sha256": linux_sha},
    }
    manifest.update(changes)
    (folder / "manifest.json").write_text(json.dumps(manifest, indent=1, sort_keys=True) + "\n")


class Published:
    """gh and git as admit and stage_draft call them: the public release's view and downloads, the branch, the
    registry's diff, the commit (recorded with the registry's text at that moment).

    `faults` makes gh fail, for "view" or for the download of an asset by its name: an exception (an OSError: gh cannot
    be started), or gh's (exit code, standard output, standard error). `notice` is what a gh that succeeds writes on its
    standard error. Of the assets in `partial` gh writes the first half before its fault; those in `unwritten` it
    says it downloaded and does not write. `cache` is the folder admit was given, `folders` where gh was told to
    download to."""

    VIEW = ["gh", "release", "view", TAG, "-R", ts.REPO, "--json", "tagName,isDraft,assets"]

    def __init__(self, assets: dict, draft=False, branch="main", dirty=False, commit_code=0, faults=None, notice="",
                 partial=(), unwritten=()):
        self.assets, self.draft, self.branch, self.dirty, self.commit_code = assets, draft, branch, dirty, commit_code
        self.faults, self.notice, self.partial, self.unwritten = faults or {}, notice, partial, unwritten
        self.views, self.downloads, self.commits, self.committed = 0, [], [], []
        self.cache, self.folders = None, []

    def relative(self) -> str:
        return str(ts.LIST.relative_to(ts.ROOT))

    def gh(self, what, answer, args, kwargs) -> CompletedProcess:
        """What subprocess.run gives or raises for a gh command that answers `answer`, or ends with the fault set for
        `what`: an output the caller did not ask for goes to the terminal, and is None in the result."""
        fault = self.faults.get(what)
        if isinstance(fault, BaseException):
            raise fault
        code, *texts = fault or (0, answer, self.notice)
        for at, name in enumerate(("stdout", "stderr")):
            if not kwargs.get("capture_output") and kwargs.get(name) != PIPE:
                getattr(sys, name).write(texts[at])
                texts[at] = None
        if code and kwargs.get("check"):
            raise CalledProcessError(code, args, *texts)
        return CompletedProcess(args, code, *texts)

    def check_output(self, args, **kwargs):
        if args == self.VIEW:
            return self.run(args, stdout=PIPE, check=True, **kwargs).stdout
        if args == [*GIT, "branch", "--show-current"]:
            return self.branch + "\n"
        raise AssertionError(f"unexpected command: {args}")

    def run(self, args, **kwargs):
        if args == self.VIEW:
            self.views += 1
            return self.gh("view", json.dumps({
                "tagName": TAG, "isDraft": self.draft,
                "assets": [{"name": n, "size": len(d)} for n, d in self.assets.items()]}), args, kwargs)
        if (len(args) == 10 and args[:4] == ["gh", "release", "download", TAG] and args[4:7] == ["-R", ts.REPO, "-p"]
                and args[8] == "-D"):
            name, folder = args[7], Path(args[9])
            release = folder.parent
            if (release.parent != self.cache / TAG or not re.fullmatch("[0-9a-f]{64}", release.name)
                    or not temporary(args[9], release)):
                raise AssertionError(f"unexpected folder: {args}")
            self.downloads.append(name)
            self.folders.append(folder)
            if name in self.partial:
                (folder / name).write_bytes(self.assets[name][:len(self.assets[name]) // 2])
            done = self.gh(name, "", args, kwargs)
            if not done.returncode and name not in self.unwritten:
                (folder / name).write_bytes(self.assets[name])
            return done
        if args == [*GIT, "diff", "--quiet", "HEAD", "--", self.relative()]:
            return CompletedProcess(args, int(self.dirty))
        if args[:len(GIT) + 3] == [*GIT, "-c", "core.hooksPath=/dev/null", "commit"]:
            self.commits.append(args)
            self.committed.append(ts.LIST.read_text())
            return CompletedProcess(args, self.commit_code)
        raise AssertionError(f"unexpected command: {args}")


def check_admit(tmp: Path):
    corpora = tmp / "corpora"
    staged, canonical = corpora / f".{TAG}.pending", corpora / TAG
    linux = tar_gz({"xenogears-pc/share/xenogears-pc/linux.xgschema": statecheck.schema_file(schema("linux"))})
    windows = zip_of({"schemas/windows.xgschema": schema("windows"),
                      "copy/linux.xgschema": schema("linux")})  # the Linux one again: listed once
    no_schema = zip_of({"notes.txt": "no schema"})
    other_linux = tar_gz({"other/linux.xgschema": schema("linux")})

    def assets(linux_bytes=linux, windows_bytes=windows, linux_sum=None, windows_sum=None, omit=()):
        out = {"notes.txt": b"notes", LINUX: linux_bytes, WINDOWS: windows_bytes,
               LINUX + ".sha256": f"{linux_sum or digest(linux_bytes)}  {LINUX}\n".encode(),
               WINDOWS + ".sha256": f"{windows_sum or digest(windows_bytes)} *{WINDOWS}\n".encode()}
        return {name: data for name, data in out.items() if name not in omit}

    caches = iter(range(1000))

    def calling(fake, action):
        """action() under the fake gh and git, quietly; the SystemExit it raises, or None."""
        with patch.object(ts.subprocess, "run", side_effect=fake.run), \
                patch.object(ts.subprocess, "check_output", side_effect=fake.check_output), \
                patch.object(corpus_tool, "CORPORA", corpora), redirect_stdout(io.StringIO()):
            try:
                check(action() == 0, "returns 0 when it does not refuse")
            except SystemExit as error:
                return error
        return None

    def admitting(fake, cache=None):
        """admit's outcome under the fake, with a new cache unless one is given."""
        fake.cache = cache or tmp / f"admit-cache-{next(caches)}"
        return calling(fake, lambda: ts.admit(TAG, fake.cache))

    def fresh(place, linux_sha=None, **changes):
        shutil.rmtree(corpora, ignore_errors=True)
        corpora.mkdir()
        write_corpus(place, linux_sha or digest(linux), **changes)

    existing = (*ts.identity(schema("existing")), "existing source")
    ts.LIST = tmp / "registry.h"
    ts.LIST.write_text(ts.text_of([existing]))

    # stage_draft: a draft release's canonical corpus is staged out of canonical history.
    fresh(canonical)
    fake = Published(assets(), draft=True)
    check(calling(fake, lambda: ts.stage_draft(TAG)) is None, "stage-draft stages a draft release's corpus")
    check(staged.is_dir() and not canonical.exists(), "stage-draft moves the canonical corpus to .TAG.pending")
    check((staged / "manifest.json").is_file(), "stage-draft keeps the corpus whole")
    fresh(canonical)
    fake = Published(assets(), draft=False)
    check(calling(fake, lambda: ts.stage_draft(TAG)) is None and canonical.is_dir() and not staged.exists(),
          "stage-draft leaves a published release's corpus canonical")
    shutil.rmtree(corpora)
    corpora.mkdir()
    fake = Published(assets(), draft=True)
    check(calling(fake, lambda: ts.stage_draft(TAG)) is None and fake.views == 0 and not any(corpora.iterdir()),
          "stage-draft without a canonical corpus does nothing and asks gh nothing")
    fresh(canonical)
    write_corpus(staged, digest(linux))
    error = calling(Published(assets(), draft=True), lambda: ts.stage_draft(TAG))
    check(error is not None and "both" in str(error.code) and staged.is_dir() and canonical.is_dir(),
          f"stage-draft refuses when both a staged and a canonical corpus exist ({error})")
    fresh(canonical, release="v2026.12.6")
    error = calling(Published(assets(), draft=True), lambda: ts.stage_draft(TAG))
    check(error is not None and "different release" in str(error.code) and canonical.is_dir()
          and not staged.exists(), f"stage-draft refuses a canonical folder of another release ({error})")

    # stage_draft refuses a draft's canonical manifest it cannot read with read_manifest's message after the tag, and
    # leaves the corpus where it is.
    def with_change(change):
        """The canonical manifest's text after change."""
        manifest = json.loads((canonical / "manifest.json").read_text())
        change(manifest)
        return json.dumps(manifest)

    for what, said, text in (
        ("that is not JSON", "Expecting value", lambda: "not json"),
        ("with a null configuration", "configuration us-original is not an object",
         lambda: with_change(lambda m: m["configs"].update({"us-original": None}))),
        ("with a number for a case", "a case is not an object", lambda: with_change(lambda m: m["cases"].append(7))),
        ("whose case has a number for dir", "case title's dir is not a string",
         lambda: with_change(lambda m: m["cases"][0].update(dir=7))),
    ):
        fresh(canonical)
        (canonical / "manifest.json").write_text(text())
        manifest_bytes = (canonical / "manifest.json").read_bytes()
        unread = result(lambda: corpus_tool.read_manifest(canonical))
        check(isinstance(unread, corpus_tool.CorpusError) and said in str(unread),
              f"read_manifest refuses a manifest {what} ({unread!r})")
        fake = Published(assets(), draft=True)
        error = result(lambda: calling(fake, lambda: ts.stage_draft(TAG)))
        check(isinstance(error, SystemExit) and error.code == f"{TAG}: {unread}",
              f"stage-draft refuses a manifest {what} with a SystemExit naming the tag and the error ({error!r})")
        check(list(corpora.iterdir()) == [canonical] and canonical.is_dir()
              and (canonical / "manifest.json").read_bytes() == manifest_bytes,
              f"stage-draft leaves the corpus canonical and unchanged after refusing a manifest {what}")

    # admit, the good path.
    fresh(staged)
    fake = Published(assets())
    check(admitting(fake) is None, "admit registers a published, gated release")
    want = [existing,
            (*ts.identity(schema("linux")), f"{TAG} {LINUX}:linux.xgschema"),
            (*ts.identity(schema("windows")), f"{TAG} {WINDOWS}:windows.xgschema"),
            (*ts.identity(schema("corpus")), f"{TAG} us-original")]
    got = ts.read_list()
    check(sorted(got) == sorted(want), f"admit merges every package's and the corpus's schemas once ({got})")
    check(ts.check(ts.LIST) == 0, "admit writes the registry as the tool writes it")
    check(sorted(fake.downloads) == sorted([LINUX, LINUX + ".sha256", WINDOWS, WINDOWS + ".sha256"]),
          f"admit downloads every package with its checksum and nothing else ({fake.downloads})")
    check(fake.commits == [[*GIT, "-c", "core.hooksPath=/dev/null", "commit", "--only", "-m",
                            f"Save states: Register {TAG} published schemas", "--", fake.relative()]],
          f"admit commits only the registry, once ({fake.commits})")
    check(fake.committed == [ts.LIST.read_text()], "admit commits the registry it wrote")
    check(canonical.is_dir() and not staged.exists(), "admit moves the staged corpus to canonical")
    after = ts.LIST.read_bytes()
    fake = Published(assets())
    check(admitting(fake) is None, "admitting the same release again succeeds")
    check(ts.LIST.read_bytes() == after and fake.commits == [] and canonical.is_dir(),
          "a second admit adds nothing and commits nothing")

    # admit with a .deb among the packages: its data's schema is registered, its control archive's is not.
    ts.LIST.write_text(ts.text_of([existing]))
    fresh(staged)
    package = deb({"usr/share/xenogears-pc/debian.xgschema": statecheck.schema_file(schema("debian"))})
    fake = Published({**assets(), DEB: package, DEB + ".sha256": f"{digest(package)}  {DEB}\n".encode()})
    check(admitting(fake) is None, "admit registers a release with a .deb")
    got = ts.read_list()
    check(sorted(got) == sorted([*want, (*ts.identity(schema("debian")), f"{TAG} {DEB}:debian.xgschema")]),
          f"admit registers the .deb's schema under the package's name ({got})")
    check(DEB in fake.downloads and DEB + ".sha256" in fake.downloads and len(fake.commits) == 1,
          f"admit downloads the .deb with its checksum and commits once ({fake.downloads})")
    check(canonical.is_dir() and not staged.exists(), "admit moves the corpus of a release with a .deb to canonical")

    # admit refusals: the registry's bytes and the corpus's place stay as they were, nothing is committed. The
    # registry is back to its one entry first, so any write a refusal let through would show.
    ts.LIST.write_text(ts.text_of([existing]))
    before = ts.LIST.read_bytes()
    for what, fake, place, changes in (
        ("a draft release", Published(assets(), draft=True), staged, {}),
        ("a checksum mismatch", Published(assets(windows_sum="0" * 64)), staged, {}),
        ("a missing .sha256 asset", Published(assets(omit=(WINDOWS + ".sha256",))), staged, {}),
        ("a Linux tarball other than the corpus's",
         Published(assets(linux_bytes=other_linux)), staged, {}),
        ("a corpus that did not pass its gate", Published(assets()), staged, {"gate": {"passed": False}}),
        ("a corpus that is not canonical", Published(assets()), staged, {"canonical": False}),
        ("another release's corpus", Published(assets()), staged, {"release": "v2026.12.6"}),
        ("a corpus missing a configuration", Published(assets()), staged,
         {"configs": {c: {} for c in sorted(corpus_tool.RELEASE_CONFIGS)[1:]}}),
        ("a corpus with a failed case", Published(assets()), staged, {"failed": ["title"]}),
        ("a package with no schemas", Published(assets(windows_bytes=no_schema)), staged, {}),
        ("a branch other than main", Published(assets(), branch="feature/other"), staged, {}),
        ("uncommitted changes in the registry", Published(assets(), dirty=True), staged, {}),
    ):
        fresh(place, **changes)
        error = admitting(fake)
        check(error is not None and error.code not in (0, None), f"admit refuses {what}")
        check(ts.LIST.read_bytes() == before, f"admit keeps the registry's bytes after refusing {what}")
        check(staged.is_dir() and not canonical.exists(), f"admit leaves the corpus staged after refusing {what}")
        check(fake.commits == [], f"admit commits nothing after refusing {what}")

    fresh(staged)
    (staged / "us-original" / "cases" / "title" / "slot1.xgs").write_bytes(b"changed")
    error = admitting(Published(assets()))
    check(error is not None and ts.LIST.read_bytes() == before and staged.is_dir() and not canonical.exists(),
          "admit refuses a corpus whose files changed")

    fresh(staged)
    write_corpus(canonical, digest(linux))
    error = admitting(Published(assets()))
    check(error is not None and ts.LIST.read_bytes() == before and staged.is_dir() and canonical.is_dir(),
          "admit refuses a staged corpus beside a canonical one")

    # admit refuses, naming the tag, when it has no corpus to read: none at all, or one whose manifest cannot be
    # read. Anything but a SystemExit (state_corpus.CorpusError, say) would be a traceback for its caller.
    def refusal(fake):
        """admitting(fake), with whatever else admit raised returned like its refusals."""
        try:
            return admitting(fake)
        except Exception as error:
            return error

    def names_tag(error) -> bool:
        return isinstance(error, SystemExit) and str(error.code).startswith(f"{TAG}: ")

    shutil.rmtree(corpora)
    corpora.mkdir()
    fake = Published(assets())
    error = refusal(fake)
    check(names_tag(error) and "no staged or canonical corpus" in str(error.code),
          f"admit refuses a tag with no corpus with a SystemExit naming it ({error!r})")
    check(fake.views == 0 and fake.downloads == [] and fake.commits == [] and ts.LIST.read_bytes() == before
          and not any(corpora.iterdir()), "admit without a corpus asks gh nothing and changes nothing")
    for what, place, text in (
        ("a staged corpus without a manifest", staged, None),
        ("a staged manifest that is not JSON", staged, "not json"),
        ("a canonical manifest that is not a corpus's", canonical, "{}"),
    ):
        fresh(place)
        if text is None:
            (place / "manifest.json").unlink()
        else:
            (place / "manifest.json").write_text(text)
        fake = Published(assets())
        error = refusal(fake)
        check(names_tag(error), f"admit refuses {what} with a SystemExit naming the tag ({error!r})")
        check(fake.views == 0 and fake.commits == [] and ts.LIST.read_bytes() == before and place.is_dir()
              and staged.exists() == (place == staged) and canonical.exists() == (place == canonical),
              f"admit asks gh nothing and changes nothing after refusing {what}")

    # The same for the two fields admit reads that read_manifest does not require: missing, or not an object.
    for what, key, place, change in (
        ("a manifest with no source", "source", staged, lambda m: m.pop("source")),
        ("a canonical corpus's manifest with no source", "source", canonical, lambda m: m.pop("source")),
        ("a manifest whose source is null", "source", staged, lambda m: m.update(source=None)),
        ("a manifest whose source is a string", "source", staged, lambda m: m.update(source="release")),
        ("a manifest whose source is a list", "source", staged, lambda m: m.update(source=["release", TAG])),
        ("a manifest with no gate", "gate", staged, lambda m: m.pop("gate")),
        ("a manifest whose gate is null", "gate", staged, lambda m: m.update(gate=None)),
        ("a manifest whose gate is a list", "gate", staged, lambda m: m.update(gate=["passed"])),
    ):
        fresh(place)
        manifest = json.loads((place / "manifest.json").read_text())
        change(manifest)
        (place / "manifest.json").write_text(json.dumps(manifest))
        fake = Published(assets())
        error = refusal(fake)
        check(names_tag(error) and f"no {key} " in str(error.code),
              f"admit refuses {what} with a SystemExit naming the tag and the field ({error!r})")
        check(fake.views == 0 and fake.downloads == [] and fake.commits == [] and ts.LIST.read_bytes() == before
              and place.is_dir() and staged.exists() == (place == staged)
              and canonical.exists() == (place == canonical),
              f"admit asks gh nothing and changes nothing after refusing {what}")

    # The same for an entry read_manifest refuses by its type: a configuration, or a case's record of a log.
    for what, said, place, change in (
        ("a manifest with a null configuration", "configuration us-original is not an object", staged,
         lambda m: m["configs"].update({"us-original": None})),
        ("a canonical corpus's manifest with a null configuration", "configuration us-original is not an object",
         canonical, lambda m: m["configs"].update({"us-original": None})),
        ("a manifest whose case has a string for invariants", "case title's invariants is not an object", staged,
         lambda m: m["cases"][0].update(invariants="a string")),
        ("a manifest whose case has a string for sweep", "case title's sweep is not an object", staged,
         lambda m: m["cases"][0].update(sweep="a string")),
    ):
        fresh(place)
        manifest = json.loads((place / "manifest.json").read_text())
        change(manifest)
        (place / "manifest.json").write_text(json.dumps(manifest))
        fake = Published(assets())
        error = refusal(fake)
        check(names_tag(error) and said in str(error.code),
              f"admit refuses {what} with a SystemExit naming the tag and the entry ({error!r})")
        check(fake.views == 0 and fake.downloads == [] and fake.commits == [] and ts.LIST.read_bytes() == before
              and place.is_dir() and staged.exists() == (place == staged)
              and canonical.exists() == (place == canonical),
              f"admit asks gh nothing and changes nothing after refusing {what}")

    # A failed commit restores the registry's previous bytes and leaves the corpus staged.
    fresh(staged)
    fake = Published(assets(), commit_code=1)
    error = admitting(fake)
    check(error is not None and error.code == 1, "admit fails when the commit fails")
    check(len(fake.commits) == 1 and fake.committed[0].encode() != before,
          "the failed commit was asked for the updated registry")
    check(ts.LIST.read_bytes() == before, "admit restores the registry's previous bytes after a failed commit")
    check(staged.is_dir() and not canonical.exists(), "admit leaves the corpus staged after a failed commit")
    check(not [p for p in tmp.iterdir() if p.name.startswith("tmp")], "admit leaves no temporary registry behind")

    for passed in ("false", 1, ["passed"]):
        ts.LIST.write_bytes(before)
        fresh(staged, gate={"passed": passed})
        fake = Published(assets())
        error = refusal(fake)
        what = f"gate.passed = {passed!r}"
        check(names_tag(error), f"admit refuses {what} with a SystemExit naming the tag ({error!r})")
        check(fake.views == 0, f"admit does not look up the release for {what}")
        check(fake.downloads == [], f"admit downloads nothing for {what}")
        check(fake.commits == [], f"admit commits nothing for {what}")
        check(ts.LIST.read_bytes() == before, f"admit keeps the registry's bytes for {what}")
        check(staged.is_dir() and not canonical.exists(), f"admit leaves the corpus staged for {what}")

    # A gh that fails: a SystemExit naming the tag and gh's reason, and nothing changed.
    def failing(action, place, fake):
        """The exception action(fake) ends in with a new corpus at place, which must change nothing."""
        fresh(place)
        manifest_bytes = (place / "manifest.json").read_bytes()
        error = result(lambda: action(fake))
        check(list(corpora.iterdir()) == [place] and (place / "manifest.json").read_bytes() == manifest_bytes,
              f"a failed gh leaves the corpus in its place and unchanged ({fake.faults})")
        check(ts.LIST.read_bytes() == before, f"a failed gh leaves the registry's bytes ({fake.faults})")
        check(fake.commits == [], f"nothing is committed after a failed gh ({fake.faults})")
        return error

    def staging(fake):
        return calling(fake, lambda: ts.stage_draft(TAG))

    no_gh = FileNotFoundError(errno.ENOENT, "No such file or directory", "gh")
    for command, action, place in (("stage-draft", staging, canonical), ("admit", admitting, staged),
                                   ("admit of a canonical corpus", admitting, canonical)):
        for what, fault, said in (
            ("a release gh does not find", (1, "", "release not found\n"), "release not found"),
            ("a long error", (1, "", "words before, " * 40 + "no network\n"), "no network"),
            ("a gh that says nothing", (4, "", ""), "exit code 4"),
            ("a gh that cannot be started", no_gh, str(no_gh)),
            ("an answer that is not JSON", (0, "<html>", ""), "not JSON"),
            ("an empty answer", (0, "", ""), "not JSON"),
        ):
            fake = Published(assets(), draft=place == canonical, faults={"view": fault})
            error = failing(action, place, fake)
            check(names_tag(error) and said in str(error.code),
                  f"{command} ends in a SystemExit naming the tag and the error for {what} ({error!r:.300})")
            check(fake.views == 1 and fake.downloads == [], f"{command} asks gh nothing more after {what}")

    for what, asset, fault, said in (
        ("a package's download", WINDOWS, (1, "", "connection reset\n"), "connection reset"),
        ("a checksum's download", LINUX + ".sha256", (1, "", "HTTP 502\n"), "HTTP 502"),
        ("a download that says nothing", LINUX, (4, "", ""), "exit code 4"),
        ("a download whose gh cannot be started", LINUX, no_gh, str(no_gh)),
    ):
        fake = Published(assets(), faults={asset: fault})
        error = failing(admitting, staged, fake)
        check(names_tag(error) and f"{asset}: " in str(error.code) and said in str(error.code),
              f"admit ends in a SystemExit naming the tag, the asset and the error for {what} ({error!r:.300})")
        check(fake.downloads[-1:] == [asset], f"admit downloads nothing more after {what} ({fake.downloads})")

    # The corpus a failed view left is admitted once gh works. What a gh that succeeds writes on its standard error
    # still reaches the terminal, for the view and for each download.
    failing(admitting, staged, Published(assets(), faults={"view": (1, "", "no network\n")}))
    fake = Published(assets(), notice="a notice\n")
    err = io.StringIO()
    with redirect_stderr(err):
        error = result(lambda: admitting(fake))
    check(error is None, f"admit succeeds with a working gh after a failed view ({error!r})")
    check(sorted(ts.read_list()) == sorted(want) and len(fake.commits) == 1,
          "admit after a failed view registers the release's schemas and commits once")
    check(canonical.is_dir() and not staged.exists(), "admit after a failed view moves the corpus to canonical")
    check(err.getvalue() == "a notice\n" * 5, f"admit passes on what a working gh writes ({err.getvalue()!r})")

    # A download that did not finish leaves nothing under the asset's name and no temporary folder, so admit succeeds
    # with the same cache once gh works, and asks only for the files that are not complete yet.
    entries = [LINUX, LINUX + ".sha256", WINDOWS, WINDOWS + ".sha256"]

    def cached(cache):
        """What the release's cache folder holds, the name of its fingerprint's folder written `release`."""
        return sorted(re.sub("^[0-9a-f]{64}", "release", path.relative_to(cache / TAG).as_posix())
                      for path in (cache / TAG).rglob("*"))

    def holding(names):
        return ["release", "release/assets", *sorted(f"release/assets/{name}" for name in names)]

    def check_retry(cache, missing, what):
        """admit with a working gh and the cache an earlier run left without the files `missing`."""
        fake = Published(assets())
        error = result(lambda: admitting(fake, cache))
        check(error is None, f"admit succeeds with a working gh and the same cache after {what} ({error!r})")
        check(sorted(ts.read_list()) == sorted(want) and len(fake.commits) == 1,
              f"admit registers the release's schemas and commits once after {what}")
        check(canonical.is_dir() and not staged.exists(), f"admit moves the corpus to canonical after {what}")
        check(fake.downloads == missing, f"admit downloads only the missing files after {what} ({fake.downloads})")
        return fake

    reset = (1, "", "connection reset\n")
    for what, asset, fault, said in (
        ("a package cut off halfway", WINDOWS, {"faults": {WINDOWS: reset}, "partial": [WINDOWS]}, "connection reset"),
        ("a checksum file cut off halfway", LINUX + ".sha256",
         {"faults": {LINUX + ".sha256": reset}, "partial": [LINUX + ".sha256"]}, "connection reset"),
        ("a gh that succeeds without writing the file", LINUX, {"unwritten": [LINUX]}, "wrote no such file"),
    ):
        ts.LIST.write_bytes(before)
        cache = tmp / f"admit-cache-{next(caches)}"
        error = failing(lambda fake: admitting(fake, cache), staged, Published(assets(), **fault))
        check(names_tag(error) and f"could not download {asset}: " in str(error.code) and said in str(error.code),
              f"admit ends in a SystemExit naming the tag and the file after {what} ({error!r:.300})")
        at = entries.index(asset)
        check(cached(cache) == holding(entries[:at]), f"admit keeps only complete files after {what} ({cached(cache)})")
        check_retry(cache, entries[at:], what)
        check(cached(cache) == holding(entries), f"the cache is complete after {what} and a retry ({cached(cache)})")

    # The same for an interrupted run. A killed one cannot remove its temporary folder: the next one uses another.
    ts.LIST.write_bytes(before)
    fresh(staged)
    cache = tmp / f"admit-cache-{next(caches)}"
    fake = Published(assets(), faults={WINDOWS: KeyboardInterrupt()}, partial=[WINDOWS])
    try:
        error = admitting(fake, cache)
    except KeyboardInterrupt as interrupt:
        error = interrupt
    check(isinstance(error, KeyboardInterrupt), f"admit passes on an interrupt during a download ({error!r})")
    left = cached(cache)
    check(left == holding(entries[:2]), f"admit keeps only complete files after an interrupt ({left})")
    check(ts.LIST.read_bytes() == before and fake.commits == [] and staged.is_dir() and not canonical.exists(),
          "admit changes nothing after an interrupt during a download")
    killed = fake.folders[-1]
    killed.mkdir(exist_ok=True)
    (killed / WINDOWS).write_bytes(b"part")
    fake = check_retry(cache, entries[2:], "a killed run")
    check(killed not in fake.folders and (killed / WINDOWS).read_bytes() == b"part",
          "admit leaves a killed run's temporary folder alone")

    # A complete cache is not downloaded again, and a file in it that fails its checksum is refused and kept.
    fake = Published(assets())
    error = result(lambda: admitting(fake, cache))
    check(error is None and fake.downloads == [], f"admit downloads nothing with a complete cache ({fake.downloads})")
    [package] = (cache / TAG).glob(f"*/assets/{WINDOWS}")
    package.write_bytes(b"other bytes")
    fake = Published(assets())
    error = result(lambda: admitting(fake, cache))
    check(isinstance(error, SystemExit) and error.code == f"{TAG}: checksum mismatch for {WINDOWS}",
          f"admit refuses a cached file that fails its checksum ({error!r})")
    check(fake.downloads == [] and package.read_bytes() == b"other bytes",
          "admit neither replaces nor deletes a cached file that fails its checksum")


def main() -> int:
    check(ts.check() == 0, "the committed list is as the tool writes it")
    rows = ts.read_list()
    check(rows and all(len(d) == 64 for _, d, _ in rows), "every entry has a BLAKE2b-256 digest")

    text = json.dumps({"version": "us", "types": {}, "functions": []}).encode()
    packed = statecheck.schema_file(text)
    want = (statecanon.state_hash(text), hashlib.blake2b(text, digest_size=32).hexdigest())
    check(ts.identity(text) == want and ts.identity(packed) == want, "a schema's identity, plain or packed")
    try:
        ts.identity(b"not json")
        check(False, "a file that is no schema is refused")
    except ValueError:
        pass

    with tempfile.TemporaryDirectory(dir=ts.ROOT) as tmp:
        tmp = Path(tmp)
        ts.LIST = tmp / "list.h"
        (tmp / "a.xgschema").write_bytes(packed)
        other = json.dumps({"version": "jp", "types": {}}).encode()
        buf = io.BytesIO()
        with tarfile.open(fileobj=buf, mode="w:gz") as tar:
            info = tarfile.TarInfo("pkg/share/xenogears-pc/xenogears.xgschema")
            data = statecheck.schema_file(other)
            info.size = len(data)
            tar.addfile(info, io.BytesIO(data))
        (tmp / "pkg-linux-x86_64.tar.gz").write_bytes(buf.getvalue())
        with zipfile.ZipFile(tmp / "pkg.apk", "w") as z:
            z.writestr("assets/schemas/arm64-v8a/libxenogears-us.xgschema", packed)
        check(ts.add([tmp / "a.xgschema", tmp / "pkg-linux-x86_64.tar.gz", tmp / "pkg.apk"], None) == 0, "add")
        check(stat.S_IMODE(ts.LIST.stat().st_mode) == stat.S_IMODE((tmp / "a.xgschema").stat().st_mode),
              "a new registry has ordinary file permissions under the umask")
        check_interrupted_write("add", lambda: ts.add([tmp / "a.xgschema"], None),
                                (*ts.identity(other), "existing source"), (*want, "a.xgschema"))
        got = ts.read_list()
        check(len(got) == 2 and {(h, d) for h, d, _ in got} == {want, ts.identity(other)},
              f"each schema once, from a file, a tarball and an APK ({got})")
        check(ts.add([tmp / "a.xgschema"], "again") == 0 and ts.read_list() == got, "adding one again changes nothing")
        check(ts.check(ts.LIST) == 0, "the tool's own list checks")
        lines = ts.LIST.read_text().splitlines(keepends=True)
        ts.LIST.write_text("".join(lines[:-2] + lines[-1:] + lines[-2:-1]))  # two entries swapped
        check(ts.check(ts.LIST) == 1, "a list put in another order by hand is not as the tool writes it")
        ts.LIST.write_text(ts.LIST.read_text() + 'XG_RELEASED_SCHEMA(0x1ull, "x", "typed")\n')
        try:
            ts.read_list()
            check(False, "a line the tool did not write is refused")
        except SystemExit:
            pass
        check_release(tmp, packed, other)
        check_packages(tmp)
        check_admit(tmp)

    print("test_state_trusted_schemas: " + (f"{failures} FAILED" if failures else "all checks passed"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
