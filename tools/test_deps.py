#!/usr/bin/env python3
"""tools/deps.py on fixtures: no network, no real tarball."""
from contextlib import redirect_stderr, redirect_stdout
from email.message import Message
import errno
import hashlib
import io
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
from urllib.response import addinfourl

TOOLS_DIR = str(Path(__file__).resolve().parent)
if TOOLS_DIR not in sys.path:
    sys.path.insert(0, TOOLS_DIR)

import deps as D

GOOD = b"a tarball's bytes " * 4096
PIN = {"version": "1.2.3", "file": "thing-1.2.3.tar.gz", "url": "https://example.invalid/thing-1.2.3.tar.gz",
       "sha256": hashlib.sha256(GOOD).hexdigest()}


def giving(data, calls=None):
    def get(url, out):
        if calls is not None:
            calls.append(url)
        Path(out).write_bytes(data)
    return get


def redirecting(chain, calls):
    """Let urllib handle redirects, replacing only the HTTP and HTTPS transport."""
    redirects = dict(zip(chain, chain[1:]))

    def do_open(connection, request, **kwargs):
        url = request.full_url
        calls.append(url)
        headers = Message()
        if url in redirects:
            headers["Location"] = redirects[url]
            response = addinfourl(io.BytesIO(), headers, url, 302)
            response.msg = "Found"
        else:
            response = addinfourl(io.BytesIO(GOOD), headers, url, 200)
            response.msg = "OK"
        return response
    return patch.object(D.urllib.request.AbstractHTTPHandler, "do_open", side_effect=do_open)


class Fixture(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="deps-")
        self.base = Path(self.tmp.name)
        self.cache = self.base / "cache"

    def tearDown(self): self.tmp.cleanup()

    def manifest(self, **change):
        path = self.base / "deps.json"
        path.write_text(json.dumps({"thing": {**PIN, **change}}))
        return path


class DownloadTests(Fixture):
    def test_http_redirect_is_refused_before_opening_it(self):
        insecure = "http://example.invalid/mirror"
        final = "https://example.invalid/archive"
        out = self.base / PIN["file"]
        for allowed in ([PIN["url"]], [PIN["url"], "https://example.invalid/next"]):
            with self.subTest(allowed=allowed):
                calls = []
                chain = allowed + [insecure, final]
                with redirecting(chain, calls), self.assertRaises(D.DepsError) as error:
                    D.download(PIN["url"], out)

                self.assertIn(PIN["url"], str(error.exception))
                self.assertIn(insecure, str(error.exception))
                self.assertEqual(calls, allowed)
                self.assertFalse(out.exists())

    def test_https_redirect_delivers_the_download(self):
        final = "https://example.invalid/archive"
        out = self.base / PIN["file"]
        calls = []
        with redirecting([PIN["url"], final], calls):
            D.download(PIN["url"], out)

        self.assertEqual(calls, [PIN["url"], final])
        self.assertEqual(out.read_bytes(), GOOD)


class FetchTests(Fixture):
    def test_right_sum_is_kept_under_its_name(self):
        self.assertEqual(D.fetch_one("thing", PIN, self.cache, giving(GOOD)), "fetched")
        self.assertEqual((self.cache / PIN["file"]).read_bytes(), GOOD)
        self.assertEqual([p.name for p in self.cache.iterdir()], [PIN["file"]])

    def test_wrong_sum_is_refused_and_nothing_is_left(self):
        with self.assertRaisesRegex(D.DepsError, "Not kept"):
            D.fetch_one("thing", PIN, self.cache, giving(GOOD + b"!"))
        self.assertEqual(list(self.cache.iterdir()), [])

    def test_fetch_command_rejects_download_with_wrong_sha256(self):
        manifest = self.manifest()
        payload = b"different download bytes"
        digest = hashlib.sha256(payload).hexdigest()
        response = io.BytesIO(payload)
        err = io.StringIO()
        with (
            patch.object(D, "MANIFEST", manifest),
            patch.object(D.urllib.request.OpenerDirector, "open", return_value=response) as urlopen,
            patch.object(response, "geturl", return_value=PIN["url"], create=True),
            redirect_stderr(err),
        ):
            self.assertEqual(D.main(["fetch", "thing", "--cache", str(self.cache)]), 1)

        urlopen.assert_called_once()
        self.assertIn(f"gave SHA-256 {digest} ({len(payload)} bytes); the pin is {PIN['sha256']}", err.getvalue())
        self.assertEqual(list(self.cache.iterdir()), [])

    def test_fetch_command_reports_an_unusable_cache(self):
        manifest = self.manifest()
        parent = self.base / "regular-file"
        parent.write_bytes(b"")
        cache = parent / "cache"
        err = io.StringIO()
        with (
            patch.object(D, "MANIFEST", manifest),
            patch.object(D.urllib.request.OpenerDirector, "open") as urlopen,
            redirect_stderr(err),
        ):
            self.assertEqual(D.main(["fetch", "thing", "--cache", str(cache)]), 1)

        self.assertIn(f"deps: thing: cannot use the cache {cache}: ", err.getvalue())
        self.assertIn(os.strerror(errno.ENOTDIR), err.getvalue())
        self.assertNotIn("Traceback", err.getvalue())
        urlopen.assert_not_called()

    def test_fetch_command_reports_staging_file_creation_failure(self):
        manifest = self.manifest()
        err = io.StringIO()
        message = os.strerror(errno.ENOSPC)

        def full_cache(*, dir, prefix, suffix):
            self.assertEqual(dir, self.cache)
            self.assertTrue(self.cache.is_dir())
            raise OSError(errno.ENOSPC, message)

        with (
            patch.object(D, "MANIFEST", manifest),
            patch.object(D.tempfile, "mkstemp", side_effect=full_cache),
            patch.object(D.urllib.request.OpenerDirector, "open") as urlopen,
            redirect_stderr(err),
        ):
            self.assertEqual(D.main(["fetch", "thing", "--cache", str(self.cache)]), 1)

        self.assertIn(f"deps: thing: cannot create a staging file in the cache {self.cache}: ", err.getvalue())
        self.assertIn(message, err.getvalue())
        self.assertNotIn("Traceback", err.getvalue())
        urlopen.assert_not_called()
        self.assertEqual(list(self.cache.iterdir()), [])

    def test_cut_off_download_is_refused(self):
        with self.assertRaisesRegex(D.DepsError, "Not kept"):
            D.fetch_one("thing", PIN, self.cache, giving(GOOD[:1000]))
        self.assertEqual(list(self.cache.iterdir()), [])

    def test_a_failed_download_leaves_nothing(self):
        def broken(url, out):
            Path(out).write_bytes(GOOD[:10])
            raise OSError("connection reset")
        with self.assertRaisesRegex(D.DepsError, "connection reset"):
            D.fetch_one("thing", PIN, self.cache, broken)
        self.assertEqual(list(self.cache.iterdir()), [])

    def test_overlapping_failed_fetch_leaves_the_first_download_intact(self):
        def broken(url, out):
            out.write_bytes(GOOD[:10])
            raise OSError("connection reset")

        def first(url, out):
            out.write_bytes(GOOD)
            with self.assertRaisesRegex(D.DepsError, "connection reset"):
                D.fetch_one("thing", PIN, self.cache, broken)

        self.assertEqual(D.fetch_one("thing", PIN, self.cache, first), "fetched")
        self.assertEqual((self.cache / PIN["file"]).read_bytes(), GOOD)
        self.assertEqual([p.name for p in self.cache.iterdir()], [PIN["file"]])

    def test_a_checked_file_is_not_downloaded_again(self):
        calls = []
        D.fetch_one("thing", PIN, self.cache, giving(GOOD, calls))
        self.assertEqual(D.fetch_one("thing", PIN, self.cache, giving(b"other", calls)), "kept")
        self.assertEqual(len(calls), 1)

    def test_a_file_with_another_sum_is_never_replaced(self):
        self.cache.mkdir()
        (self.cache / PIN["file"]).write_bytes(b"someone's file")
        calls = []
        with self.assertRaisesRegex(D.DepsError, "Nothing was replaced"):
            D.fetch_one("thing", PIN, self.cache, giving(GOOD, calls))
        self.assertEqual(calls, [])
        self.assertEqual((self.cache / PIN["file"]).read_bytes(), b"someone's file")


class ManifestTests(Fixture):
    def test_want_rejects_unusable_manifests_without_metadata(self):
        missing = self.base / "missing.json"
        invalid = self.base / "invalid.json"
        invalid.write_text("{")
        incomplete = self.base / "incomplete.json"
        pin = PIN.copy()
        del pin["file"]
        incomplete.write_text(json.dumps({"thing": pin}))

        for manifest, problem in (
            (missing, f"[Errno {errno.ENOENT}] {os.strerror(errno.ENOENT)}"),
            (invalid, "Expecting property name enclosed in double quotes"),
            (incomplete, "thing has no file"),
        ):
            with self.subTest(manifest=manifest.name):
                with (
                    patch.object(D, "MANIFEST", manifest),
                    redirect_stdout(io.StringIO()) as out,
                    redirect_stderr(io.StringIO()) as err,
                ):
                    status = D.main(["want", "thing"])

                self.assertEqual(status, 1)
                self.assertEqual(out.getvalue(), "")
                self.assertIn(f"deps: {manifest}: {problem}", err.getvalue())

    def test_names_outside_the_cache_are_refused(self):
        for name in ("../thing.tar.gz", "sub/thing.tar.gz", "/tmp/thing.tar.gz", "..", ".hidden", ""):
            with self.subTest(name=name), self.assertRaises(D.DepsError):
                D.load(self.manifest(file=name))

    def test_only_https(self):
        for url in ("http://example.invalid/x.tar.gz", "file:///etc/passwd", "ftp://example.invalid/x"):
            with self.subTest(url=url), self.assertRaisesRegex(D.DepsError, "https"):
                D.load(self.manifest(url=url))

    def test_sum_must_be_a_sha256(self):
        for value in ("abc", PIN["sha256"].upper(), PIN["sha256"][:-1] + "g"):
            with self.subTest(value=value), self.assertRaisesRegex(D.DepsError, "sha256"):
                D.load(self.manifest(sha256=value))

    def test_file_name_with_trailing_newline_is_refused(self):
        with self.assertRaisesRegex(D.DepsError, "is not a plain name"):
            D.load(self.manifest(file=PIN["file"] + "\n"))

    def test_sha256_with_trailing_newline_is_refused(self):
        with self.assertRaisesRegex(D.DepsError, "sha256 is not 64 lower-case hex digits"):
            D.load(self.manifest(sha256=PIN["sha256"] + "\n"))

    def test_the_real_manifest_loads(self):
        pins = D.load()
        self.assertEqual(sorted(pins), ["dav1d", "glslang", "sdl3", "vulkan-validation-android"])
        for pin in pins.values():
            self.assertIn(pin["version"], pin["file"])
        # The builds' set (fetch or check without names) leaves the test tool's download out.
        self.assertEqual(sorted(D.chosen(pins, [])), ["dav1d", "glslang", "sdl3"])

    def test_on_demand(self):
        with self.assertRaisesRegex(D.DepsError, "on_demand"):
            D.load(self.manifest(on_demand="yes"))
        tool = {**PIN, "file": "tool-1.2.3.zip", "on_demand": True}
        pins = {"thing": PIN, "tool": tool}
        self.assertEqual(D.chosen(pins, []), {"thing": PIN})
        self.assertEqual(D.chosen(pins, ["tool"]), {"tool": tool})
        manifest = self.base / "deps.json"
        manifest.write_text(json.dumps(pins))
        calls, fetch_one = [], D.fetch_one
        offline = lambda name, pin, cache: fetch_one(name, pin, cache, giving(GOOD, calls))  # noqa: E731
        with patch.object(D, "MANIFEST", manifest), patch.object(D, "fetch_one", offline), \
                redirect_stdout(io.StringIO()) as out, redirect_stderr(io.StringIO()):
            self.assertEqual(D.main(["fetch", "--cache", str(self.cache)]), 0)
            self.assertEqual(D.main(["check", "--cache", str(self.cache)]), 0)
            self.assertEqual(calls, [PIN["url"]])
            self.assertEqual(D.main(["check", "tool", "--cache", str(self.cache)]), 1)
            self.assertEqual(D.main(["fetch", "tool", "--cache", str(self.cache)]), 0)
            self.assertEqual(D.main(["list", "--cache", str(self.cache)]), 0)
        self.assertEqual(sorted(p.name for p in self.cache.iterdir()), [PIN["file"], tool["file"]])
        self.assertIn("tool 1.2.3  tool-1.2.3.zip  in the cache, checked (on demand", out.getvalue())


class FindTests(Fixture):
    def test_found_in_the_cache_then_in_the_other_folder(self):
        other = self.base / "distfiles"
        other.mkdir()
        (other / PIN["file"]).write_bytes(GOOD)
        self.assertEqual(D.find("thing", PIN, self.cache, (other,)), other / PIN["file"])
        self.cache.mkdir()
        (self.cache / PIN["file"]).write_bytes(GOOD)
        self.assertEqual(D.find("thing", PIN, self.cache, (other,)), self.cache / PIN["file"])

    def test_a_wrong_cached_file_is_passed_over_for_a_verified_fallback(self):
        other = self.base / "distfiles"
        other.mkdir()
        fallback = other / PIN["file"]
        fallback.write_bytes(GOOD)
        self.cache.mkdir()
        primary = self.cache / PIN["file"]
        wrong = b"not it"
        primary.write_bytes(wrong)

        self.assertEqual(D.find("thing", PIN, self.cache, (other,)), fallback)
        self.assertEqual(primary.read_bytes(), wrong)

    def test_a_wrong_file_is_passed_over_and_named(self):
        other = self.base / "distfiles"
        other.mkdir()
        (other / PIN["file"]).write_bytes(b"not it")
        with self.assertRaisesRegex(D.DepsError, r"another SHA-256.*deps\.py fetch thing"):
            D.find("thing", PIN, self.cache, (other,))

    def test_path_cache_precedence(self):
        explicit_cache = self.base / "explicit"
        environment_cache = self.base / "environment"
        default_cache = self.base / "default"
        for cache in (explicit_cache, environment_cache, default_cache):
            cache.mkdir()
            (cache / PIN["file"]).write_bytes(GOOD)

        with patch.object(D, "MANIFEST", self.manifest()), patch.object(D, "DEFAULT_CACHE", default_cache):
            for expected, options, environment in (
                (explicit_cache, ["--cache", str(explicit_cache)], str(environment_cache)),
                (environment_cache, [], str(environment_cache)),
                (default_cache, [], None),
            ):
                with self.subTest(cache=expected.name), patch.dict(os.environ), redirect_stdout(io.StringIO()) as out:
                    if environment is None:
                        os.environ.pop("XG_DEPS_CACHE", None)
                    else:
                        os.environ["XG_DEPS_CACHE"] = environment
                    self.assertEqual(D.main(["path", "thing", *options]), 0)
                    self.assertEqual(out.getvalue(), f"{expected / PIN['file']}\n")

    def test_commands(self):
        manifest = self.manifest()
        metadata = self.base / "metadata.json"
        metadata.write_text(json.dumps({
            "other": {
                "version": "4.5.6",
                "file": "other-4.5.6.tar.gz",
                "url": "https://example.invalid/other-4.5.6.tar.gz",
                "sha256": PIN["sha256"],
            },
            "thing": PIN,
        }))
        self.cache.mkdir()
        (self.cache / PIN["file"]).write_bytes(GOOD)
        # Both catalog entries have a valid cached archive (same SHA-256), so
        # `path thing` must pick the named entry's file, not the first valid one.
        (self.cache / "other-4.5.6.tar.gz").write_bytes(GOOD)
        for catalog, argv, expect in (
            (metadata, ["want", "thing"], f"thing-1.2.3.tar.gz {PIN['sha256']}\n"),
            (metadata, ["version", "thing"], "1.2.3\n"),
            (manifest, ["path", "thing", "--cache", str(self.cache)], f"{self.cache / PIN['file']}\n"),
            (metadata, ["path", "thing", "--cache", str(self.cache)], f"{self.cache / PIN['file']}\n"),
        ):
            out = io.StringIO()
            with patch.object(D, "MANIFEST", catalog), redirect_stdout(out):
                self.assertEqual(D.main(argv), 0)
            self.assertEqual(out.getvalue(), expect)

        spaced_cache = self.base / "cache with spaces"
        spaced_cache.mkdir()
        spaced_archive = spaced_cache / PIN["file"]
        spaced_archive.write_bytes(GOOD)
        spaced_out = io.StringIO()
        with patch.object(D, "MANIFEST", manifest), redirect_stdout(spaced_out):
            self.assertEqual(D.main(["path", "thing", "--cache", str(spaced_cache)]), 0)
        self.assertEqual(spaced_out.getvalue(), f"{spaced_archive}\n")

        err = io.StringIO()
        with patch.object(D, "MANIFEST", manifest), redirect_stderr(err), redirect_stdout(io.StringIO()):
            self.assertEqual(D.main(["path", "nothing"]), 1)
            self.assertEqual(D.main(["check", "--cache", str(self.base / "empty")]), 1)
        self.assertIn("not pinned: nothing", err.getvalue())

    def test_want_without_a_name_is_a_usage_error(self):
        with (
            patch.object(D, "MANIFEST", self.manifest()),
            redirect_stdout(io.StringIO()) as out,
            redirect_stderr(io.StringIO()) as err,
            self.assertRaises(SystemExit) as raised,
        ):
            D.main(["want"])

        self.assertEqual(raised.exception.code, 2)
        self.assertEqual(out.getvalue(), "")
        self.assertIn("usage:", err.getvalue())
        self.assertIn("the following arguments are required: NAME", err.getvalue())

    def test_check_rejects_a_corrupt_archive_in_the_selected_cache(self):
        self.cache.mkdir()
        archive = self.cache / PIN["file"]
        corrupt = GOOD + b"!"
        archive.write_bytes(corrupt)

        with (
            patch.object(D, "MANIFEST", self.manifest()),
            redirect_stdout(io.StringIO()) as out,
            redirect_stderr(io.StringIO()) as err,
        ):
            status = D.main(["check", "--cache", str(self.cache)])

        self.assertEqual(status, 1)
        self.assertEqual(out.getvalue(), "")
        self.assertIn(
            f"deps: thing: no {PIN['file']} with the pinned SHA-256 in {self.cache}: "
            f"{archive} (another SHA-256)",
            err.getvalue(),
        )
        self.assertEqual(archive.read_bytes(), corrupt)


if __name__ == "__main__":
    unittest.main()
