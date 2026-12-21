#!/usr/bin/env python3
"""tools/state_trusted_schemas.py: the published releases' schemas a build trusts (xg-89ft.6).

The committed list (port/src/system/stateschemas_released.h) is as the tool writes it; a schema's identity is
the game's (stateHash of its JSON, the trailer's name for it) and BLAKE2b-256 of the JSON in either form (plain,
or packed "XGSCHEMA"); `add` takes schema files, folders and packages (tar.gz, zip/apk), each entry once, sorted;
a hand-edited line is refused. `admit` registers a public release's checksum-verified packages and its gated
corpus (one commit of the registry only, then the staged corpus made canonical) and refuses anything less;
`stage-draft` moves a draft release's canonical corpus aside (gh and git are stand-ins here)."""

import hashlib
import io
import json
import shutil
import sys
import tarfile
import tempfile
import zipfile
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from subprocess import CompletedProcess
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
        folder = cache / tag / "assets"
        asset = {"draft": package, "empty": empty_package}[tag]
        if args != ["gh", "release", "download", tag, "-R", repo, "-p", asset, "-D", str(folder)]:
            raise AssertionError(f"unexpected command: {args}")
        with zipfile.ZipFile(folder / asset, "w") as archive:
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
                result = ts.main([*args, "draft", tag])
            check(result != 0, f"release fails when a valid tag precedes {tag}")
            check(diagnostic in err.getvalue(), f"release identifies {tag} ({err.getvalue()!r})")
            check(ts.LIST.read_bytes() == before, f"release preserves list bytes after {tag}")

        check(ts.main([*args, "draft"]) == 0, "release imports a draft with one supported platform")
        check(ts.read_list() == [new, original], "release merges schemas once and preserves first sources")


# ---- admit and stage-draft: a public release's schemas registered, its corpus admitted --------------------

TAG = "v2026.12.7"
LINUX = f"xenogears-pc-{TAG}-linux-x86_64.tar.gz"
WINDOWS = f"xenogears-pc-{TAG}-windows-x64.zip"
GIT = ["git", "-C", str(ts.ROOT)]


def schema(name: str) -> bytes:
    return json.dumps({"version": name, "types": {}, "functions": []}).encode()


def digest(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def tar_gz(entries: dict) -> bytes:
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w:gz") as tar:
        for name, data in entries.items():
            info = tarfile.TarInfo(name)
            info.size = len(data)
            tar.addfile(info, io.BytesIO(data))
    return buf.getvalue()


def zip_of(entries: dict) -> bytes:
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as archive:
        for name, data in entries.items():
            archive.writestr(name, data)
    return buf.getvalue()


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
    registry's diff, the commit (recorded with the registry's text at that moment)."""

    def __init__(self, assets: dict, draft=False, branch="main", dirty=False, commit_code=0):
        self.assets, self.draft, self.branch, self.dirty, self.commit_code = assets, draft, branch, dirty, commit_code
        self.views, self.downloads, self.commits, self.committed = 0, [], [], []

    def relative(self) -> str:
        return str(ts.LIST.relative_to(ts.ROOT))

    def check_output(self, args, **kwargs):
        if args == ["gh", "release", "view", TAG, "-R", ts.REPO, "--json", "tagName,isDraft,assets"]:
            self.views += 1
            return json.dumps({"tagName": TAG, "isDraft": self.draft,
                               "assets": [{"name": n, "size": len(d)} for n, d in self.assets.items()]})
        if args == [*GIT, "branch", "--show-current"]:
            return self.branch + "\n"
        raise AssertionError(f"unexpected command: {args}")

    def run(self, args, **kwargs):
        if (len(args) == 10 and args[:4] == ["gh", "release", "download", TAG] and args[4:7] == ["-R", ts.REPO, "-p"]
                and args[8] == "-D"):
            self.downloads.append(args[7])
            (Path(args[9]) / args[7]).write_bytes(self.assets[args[7]])
            return CompletedProcess(args, 0)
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

    def admitting(fake):
        cache = tmp / f"admit-cache-{next(caches)}"
        return calling(fake, lambda: ts.admit(TAG, cache))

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
        check_admit(tmp)

    print("test_state_trusted_schemas: " + (f"{failures} FAILED" if failures else "all checks passed"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
