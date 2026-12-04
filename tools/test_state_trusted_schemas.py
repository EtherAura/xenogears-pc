#!/usr/bin/env python3
"""tools/state_trusted_schemas.py: the published releases' schemas a build trusts (xg-89ft.6).

The committed list (port/src/system/stateschemas_released.h) is as the tool writes it; a schema's identity is
the game's (stateHash of its JSON, the trailer's name for it) and BLAKE2b-256 of the JSON in either form (plain,
or packed "XGSCHEMA"); `add` takes schema files, folders and packages (tar.gz, zip/apk), each entry once, sorted;
a hand-edited line is refused."""

import hashlib
import io
import json
import sys
import tarfile
import tempfile
import zipfile
from contextlib import redirect_stderr
from pathlib import Path
from subprocess import CompletedProcess
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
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

    print("test_state_trusted_schemas: " + (f"{failures} FAILED" if failures else "all checks passed"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
