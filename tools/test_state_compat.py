#!/usr/bin/env python3
"""tools/state_corpus.py and tools/state_compat.py without the game: the corpus manifest, the canonical set,
the release cache (download stand-in, checksums, unpacking), the load check's verdicts and the gate's
directions (xg-htn.60.5); what an executable with both engines is to them and to the platform gate
(tools/state_platform_gate.py, tools/state_runtime.py) beside an executable of
one engine: its two configurations, their schemas, the engine each run names."""
from __future__ import annotations

import contextlib
import datetime
import errno
import functools
import hashlib
import io
import json
import os
import runpy
import shutil
import signal
import struct
import subprocess
import sys
import tarfile
import zipfile
from pathlib import Path, PureWindowsPath
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest import TestCase, enterModuleContext, main, skipUnless
from unittest.mock import call, patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import state_compat  # noqa: E402
import state_corpus as cs  # noqa: E402
import state_platform_gate as sp  # noqa: E402
import state_runtime as sr  # noqa: E402
import state_sweep as sweep  # noqa: E402

BOTH = ["original", "enhanced"]  # an executable record's "engines" when its executable holds both


def setUpModule():
    # These tests launch stand-ins and must never wait for the real GPU.
    folder = enterModuleContext(TemporaryDirectory())
    enterModuleContext(patch.dict(os.environ, XG_GPU_LOCK=str(Path(folder) / "gpu.lock")))


def put(path: Path, data: bytes | str = b"") -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data.encode() if isinstance(data, str) else data)
    return path


def schema_of(region: str) -> str:
    """A schema as far as state_corpus.schema_version reads it."""
    return '{"version":"%s"}' % region


def case_rec(config: str, case: str, vblank: int = 1000, build: str = "aa" * 16, schema: str = "11" * 8) -> dict:
    region, engine = config.split("-")
    return {"id": f"{config}/{case}", "config": config, "case": case, "dir": f"{config}/{case}", "region": region,
            "engine": engine, "disc": "1", "vblank": vblank, "run": 600, "schema": schema, "build": build,
            "reader_env": {}}


EMPTY_SCHEMA_BYTES = cs.sc.schema_file(b'{"types":{},"heap_types":{}}')


def empty_schema(root: Path, name: str = "empty.xgschema") -> Path:
    return put(root / name, EMPTY_SCHEMA_BYTES)


def write_corpus(root: Path, release: str, configs: dict, canonical: bool = True, created: str = "") -> Path:
    """A corpus on disk: configs {config: (build id, [case ids])}; every file a case names."""
    d = root / release
    cases = []
    for config, (build, ids) in configs.items():
        (d / config / "schemas").mkdir(parents=True, exist_ok=True)
        (d / config / "schemas" / f"{'11' * 8}.xgschema").write_bytes(EMPTY_SCHEMA_BYTES)
        for i in ids:
            rec = case_rec(config, i, build=build)
            cd = d / rec["dir"]
            cd.mkdir(parents=True, exist_ok=True)
            (cd / "slot1.xgs").write_bytes(b"slot " + i.encode())
            (cd / "pad.txt").write_text("0 0000\n")
            (cd / "invariants.log").write_text("v 1001 m 1 gs 1\nv 1002 m 1 gs 2\n")
            (cd / "sweep.log").write_text("F 1001 0\n")
            rec["slot_sha256"] = cs.sha256(cd / "slot1.xgs")
            rec["invariants"] = {"sha256": cs.sha256(cd / "invariants.log")}
            cases.append(rec)
    m = {"format": cs.FORMAT, "kind": "xenogears-pc state corpus", "release": release, "canonical": canonical,
         "created": created, "order": cs.release_order(release, created), "run": 600,
         "configs": {c: {"region": c.split("-")[0], "engine": c.split("-")[1], "build": b,
                         "cases": len(ids),
                         "executable": {"kind": "local", "path": f"/nowhere/{release}/{c}"}}
                     for c, (b, ids) in configs.items()},
         "cases": cases, "failed": []}
    (d / "manifest.json").write_text(json.dumps(m))
    return d


class BuildResolutionTest(TestCase):
    def test_executable_schema_precedes_shared_json(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            bin_dir = root / "bin"
            bin_dir.mkdir()
            exe = bin_dir / "xenogears-enhanced"
            exe.touch()
            fallback = bin_dir / "state_schema.json"
            fallback.write_text('{"version":"jp"}')
            installed = root / "share" / cs.PACKAGE / "xenogears-enhanced.xgschema"
            installed.parent.mkdir(parents=True)
            installed.write_text('{"version":"us"}')
            local = bin_dir / installed.name
            local.write_text('{"version":"us"}')
            for expected, region in ((local, "us"), (installed, "us"), (fallback, "jp")):
                for target in (exe, root, bin_dir):
                    with self.subTest(expected=expected.name, target=target):
                        (build,) = cs.resolve_builds(target)
                        self.assertEqual((build.schema, build.region), (expected, region))
                        self.assertEqual((build.engine, build.both, build.engine_env()), ("enhanced", False, {}))
                expected.unlink()


class BothEnginesTest(TestCase):
    """An executable with both engines (port/CMakeLists.txt XG_ENGINE=both) is two configurations, each with its
    engine's schema and each run with its engine named; an executable of one engine stays one configuration,
    run as it is. Which of the two a file named xenogears is: the build's cache says, or the files beside it."""

    @staticmethod
    def found(path: Path, **how) -> list[tuple]:
        return [(b.config, b.exe, b.schema, b.both) for b in cs.resolve_builds(path, **how)]

    def test_four_parts_select_the_release_and_engine_at_launch(self):
        with TemporaryDirectory() as t, patch.object(cs, "run_game", return_value=0) as run:
            root = Path(t)
            cache = "XG_VERSION:STRING=US\nXG_ENGINE:STRING=both\n"
            put(root / "CMakeCache.txt", cache + "XG_BOTH_RELEASES:BOOL=ON\n")
            exe = put(root / "xenogears", b"fixture")
            schemas = {
                "us-original": put(root / "xenogears.xgschema", schema_of("us")),
                "us-enhanced": put(root / "xenogears-enhanced.xgschema", schema_of("us")),
                "jp-original": put(root / "xenogears-jp.xgschema", schema_of("jp")),
                "jp-enhanced": put(root / "jp-enhanced/state_schema.json", schema_of("jp")),
            }
            self.assertEqual(self.found(root), [(config, exe, schema, True) for config, schema in schemas.items()])
            for target in (root, exe):
                for region in ("us", "jp"):
                    builds = cs.resolve_builds(target, region=region)
                    self.assertEqual([b.config for b in builds], [f"{region}-original", f"{region}-enhanced"])
                    for build in builds:
                        out, disc = root / "run", root / f"{region}.cue"
                        self.assertEqual(build.play(out, disc, 10, {}), 0)
                        run.assert_called_with(exe, out, disc, 10, {
                            "XG_RELEASE_PICK": region, "XG_ENGINE_PICK": build.engine, "XG_ENGINE": build.engine,
                        })

            # A US-only reconfiguration can leave the JP schema files behind.
            put(root / "CMakeCache.txt", cache + "XG_BOTH_RELEASES:BOOL=OFF\n")
            builds = cs.resolve_builds(root)
            self.assertEqual([(b.config, b.exe, b.engine_env()) for b in builds],
                             [(f"us-{engine}", exe, {"XG_ENGINE": engine}) for engine in cs.ENGINES])
            with self.assertRaisesRegex(cs.CorpusError, "no JP parts"):
                cs.resolve_builds(root, region="jp")
            separate = root / "standalone"
            jp = put(separate / "xenogears", b"fixture")
            schema = put(separate / "xenogears.xgschema", schema_of("jp"))
            self.assertEqual(self.found(separate), [("jp-original", jp, schema, False)])

    # What CMake's if() takes a cache's value for (None: the cache has no such option).
    CMAKE_TRUE = ("ON", "on", "TRUE", "True", "1", "YES", "yes", "Y", "y", "2", "-1", "1.0")
    CMAKE_FALSE = ("OFF", "off", "FALSE", "False", "0", "NO", "no", "N", "n", "IGNORE", "ignore", "NOTFOUND",
                   "XG-NOTFOUND", "", None)

    @staticmethod
    def put_cache(folder: Path, engine: str | None, **options: str | None) -> None:
        """A US build folder's cache: XG_ENGINE and these BOOL options, each as it was given to CMake."""
        lines = ["XG_VERSION:STRING=US"] + ([f"XG_ENGINE:STRING={engine}"] if engine else [])
        lines += [f"{name}:BOOL={value}" for name, value in options.items() if value is not None]
        put(folder / "CMakeCache.txt", "\n".join(lines) + "\n")

    @staticmethod
    def put_parts(folder: Path) -> tuple[Path, list[tuple], list[tuple]]:
        """An executable with every part's schema beside it: it, the US configurations and the Japanese ones."""
        exe = put(folder / "xenogears", b"fixture")
        us, jp = ([(f"{region}-{engine}", exe, put(folder / f"{name}{suffix}.xgschema", schema_of(region)), True)
                   for engine, name in cs.ENGINES.items()] for region, suffix in (("us", ""), ("jp", "-jp")))
        return exe, us, jp

    def test_four_parts_by_every_true_spelling(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            exe, us, jp = self.put_parts(root)
            for value in self.CMAKE_TRUE:
                self.put_cache(root, "both", XG_BOTH_RELEASES=value)
                for target in (root, exe):
                    with self.subTest(value=value, target=target.name):
                        self.assertEqual(self.found(target), us + jp)
                        self.assertEqual(self.found(target, region="us"), us)
                        self.assertEqual(self.found(target, region="jp"), jp)

    def test_us_parts_alone_by_every_false_spelling(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            exe, us, _ = self.put_parts(root)  # the Japanese schemas are an earlier configuration's
            for value in self.CMAKE_FALSE:
                self.put_cache(root, "both", XG_BOTH_RELEASES=value)
                for target in (root, exe):
                    with self.subTest(value=value, target=target.name):
                        self.assertEqual(self.found(target), us)
                        with self.assertRaisesRegex(cs.CorpusError, "no JP parts"):
                            cs.resolve_builds(target, region="jp")

    def test_both_releases_without_both_engines_is_not_four_parts(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            exe, us, _ = self.put_parts(root)
            for engine in ("original", None):
                for value in self.CMAKE_TRUE:
                    self.put_cache(root, engine, XG_BOTH_RELEASES=value)
                    for target in (root, exe):
                        with self.subTest(engine=engine, value=value, target=target.name):
                            self.assertEqual(self.found(target), [("us-original", exe, us[0][2], False)])

    def test_half_of_a_build_is_refused_by_every_true_spelling(self):
        with TemporaryDirectory() as t:
            half = Path(t) / "enhanced"
            exe = put(half / "xenogears-enhanced", b"fixture")
            schema = put(half / "state_schema.json", schema_of("us"))
            for value in self.CMAKE_TRUE:
                self.put_cache(half, "enhanced", XG_ENGINE_PART=value)
                with self.subTest(value=value):
                    with self.assertRaisesRegex(cs.CorpusError, "give the build around it"):
                        cs.resolve_builds(half)
            for value in self.CMAKE_FALSE:
                self.put_cache(half, "enhanced", XG_ENGINE_PART=value)
                with self.subTest(value=value):
                    self.assertEqual(self.found(half), [("us-enhanced", exe, schema, False)])

    def test_installed_jp_schemas_need_both_jp_parts(self):
        with TemporaryDirectory() as t, patch("state_schema.sections") as sections:
            root = Path(t)
            exe = put(root / "bin/xenogears", b"fixture")
            share = root / "share" / cs.PACKAGE
            for name in cs.ENGINES.values():
                put(share / f"{name}.xgschema", schema_of("us"))
                put(share / f"{name}-jp.xgschema", schema_of("jp"))
            sections.return_value = {"xgjodata_main": (1, 2), "xgjedata_main": (2, 3)}
            builds = cs.resolve_builds(root, region="jp")
            self.assertEqual([(b.config, b.exe, b.schema) for b in builds], [
                ("jp-original", exe, share / "xenogears-jp.xgschema"),
                ("jp-enhanced", exe, share / "xenogears-enhanced-jp.xgschema"),
            ])
            del sections.return_value["xgjedata_main"]
            with self.assertRaisesRegex(cs.CorpusError, "no JP parts"):
                cs.resolve_builds(root, region="jp")

    def test_four_parts_reject_wrong_region_metadata_in_each_schema(self):
        self.check_four_part_schema_regions(schema_of)

    def test_four_parts_validate_packed_schema_regions(self):
        def packed_schema(region):
            metadata = json.dumps({"version": region, "fixture": "synthetic schema " * 16}).encode()
            packed = cs.sc.schema_file(metadata)
            # The single block must be compressed to exercise schema_version's unpacking path.
            self.assertLess(len(packed), len(metadata) + 24)
            return packed

        self.check_four_part_schema_regions(packed_schema)

    def test_four_parts_validate_stored_schema_regions(self):
        def stored_schema(region):
            metadata = schema_of(region).encode()
            schema = cs.sc.schema_file(metadata)
            # The first block must be stored to exercise schema_version's raw-block path.
            self.assertEqual(struct.unpack_from("<II", schema, 16), (len(metadata), len(metadata)))
            return schema

        self.check_four_part_schema_regions(stored_schema)

    def test_four_parts_defer_truncated_packed_schema_header(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            put(root / "CMakeCache.txt", "XG_VERSION:STRING=US\nXG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL=ON\n")
            exe = put(root / "xenogears", b"fixture")
            expected = {}
            for region, suffix in (("us", ""), ("jp", "-jp")):
                expected[region] = []
                for engine, name in cs.ENGINES.items():
                    schema = put(root / f"{name}{suffix}.xgschema", cs.sc.schema_file(schema_of(region).encode()))
                    expected[region].append((f"{region}-{engine}", exe, schema, True))
            self.assertEqual(self.found(root), expected["us"] + expected["jp"])

            schema = root / "xenogears-enhanced-jp.xgschema"
            self.assertEqual(cs.schema_version(schema), "jp")
            # Keep the format marker and first block's raw size, cutting off its packed size.
            put(schema, schema.read_bytes()[:20])
            self.assertTrue(schema.read_bytes().startswith(cs.sc.SCHEMA_MAGIC))
            with self.assertRaises(struct.error):
                cs.schema_version(schema)

            stderr = io.StringIO()
            with contextlib.redirect_stderr(stderr):
                self.assertEqual(self.found(root), expected["us"] + expected["jp"])
                for region, builds in expected.items():
                    self.assertEqual(self.found(root, region=region), builds)
            self.assertEqual(stderr.getvalue(), "")

    def check_four_part_schema_regions(self, make_schema):
        with TemporaryDirectory() as t:
            root = Path(t)
            put(root / "CMakeCache.txt", "XG_VERSION:STRING=US\nXG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL=ON\n")
            exe = put(root / "xenogears", b"fixture")
            us = [(f"us-{engine}", exe, put(root / f"{name}.xgschema", make_schema("us")), True)
                  for engine, name in cs.ENGINES.items()]
            jp = [(f"jp-{engine}", exe, put(root / f"{name}-jp.xgschema", make_schema("jp")), True)
                  for engine, name in cs.ENGINES.items()]
            self.assertEqual(self.found(root), us + jp)
            self.assertEqual(self.found(root, region="us"), us)
            self.assertEqual(self.found(root, region="jp"), jp)
            for expected, declared, selected, other in (("jp", "us", jp, us), ("us", "jp", us, jp)):
                for wrong in selected:
                    config, _, schema, _ = wrong
                    engine = config.split("-")[1]
                    put(schema, make_schema(declared))
                    with self.subTest(config=config, region=declared):
                        self.assertEqual(self.found(root, region=declared), other)
                    with self.subTest(config=config, region=None):
                        stderr = io.StringIO()
                        with contextlib.redirect_stderr(stderr):
                            found = self.found(root)
                        self.assertEqual(found, [build for build in us + jp if build != wrong])
                        diagnostic = stderr.getvalue()
                        self.assertIn(f"skipping {config}", diagnostic)
                        self.assertIn(f"{engine} {expected.upper()} schema is of a different region", diagnostic)
                        self.assertIn(f"{schema.name}: {declared}", diagnostic)
                    with self.subTest(config=config, region=expected):
                        with self.assertRaisesRegex(cs.CorpusError, rf"{schema.name}: {declared}") as error:
                            cs.resolve_builds(root, region=expected)
                        self.assertIn(f"{engine} {expected.upper()} schema is of a different region",
                                      str(error.exception))
                    put(schema, make_schema(expected))

    def test_a_build_folder_is_what_its_cache_says(self):
        with TemporaryDirectory() as t:
            b = Path(t) / "both"
            put(b / "CMakeCache.txt", "XG_VERSION:STRING=JP\nXG_ENGINE:STRING=both\nXG_ENGINE_PART:BOOL=OFF\n")
            put(b / "enhanced/CMakeCache.txt",
                "XG_VERSION:STRING=JP\nXG_ENGINE:STRING=enhanced\nXG_ENGINE_PART:BOOL=ON\n")
            exe = put(b / "xenogears", b"\x7fELF")
            # No schema: the two configurations all the same, their region the cache's.
            self.assertEqual(self.found(b), [("jp-original", exe, None, True), ("jp-enhanced", exe, None, True)])
            # Each engine's JSON, the Enhanced's in the build inside the build; then the packed ones beside the
            # executable, each under its engine's name.
            for own, other in (("state_schema.json", "enhanced/state_schema.json"),
                               ("xenogears.xgschema", "xenogears-enhanced.xgschema")):
                own, other = put(b / own, schema_of("jp")), put(b / other, schema_of("jp"))
                for target in (b, exe):
                    self.assertEqual(self.found(target),
                                     [("jp-original", exe, own, True), ("jp-enhanced", exe, other, True)])
            self.assertEqual([x.engine_env() for x in cs.resolve_builds(b)],
                             [{"XG_ENGINE": "original"}, {"XG_ENGINE": "enhanced"}])
            # The Enhanced engine's half is no build to run.
            with self.assertRaisesRegex(cs.CorpusError, "give the build around it"):
                cs.resolve_builds(b / "enhanced")

    def test_a_build_folder_of_one_engine_is_one_configuration(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            # Configured for both engines once and for the Original since: the Enhanced schema of the earlier
            # build still lies beside the executable, and the cache says what the executable is now.
            b = root / "release"
            put(b / "CMakeCache.txt", "XG_VERSION:STRING=US\nXG_ENGINE:STRING=original\n")
            exe, own = put(b / "xenogears", b"\x7fELF"), put(b / "xenogears.xgschema", schema_of("us"))
            put(b / "xenogears-enhanced.xgschema", schema_of("us"))
            for target in (b, exe):
                self.assertEqual(self.found(target), [("us-original", exe, own, False)])
            self.assertEqual(cs.resolve_builds(b)[0].engine_env(), {})
            # A cache without the option (not the port's, or from before it): one engine.
            put(b / "CMakeCache.txt", "XG_VERSION:STRING=US\n")
            self.assertEqual(self.found(b), [("us-original", exe, own, False)])
            e = root / "enhanced"
            put(e / "CMakeCache.txt", "XG_VERSION:STRING=US\nXG_ENGINE:STRING=enhanced\nXG_ENGINE_PART:BOOL=OFF\n")
            exe, own = put(e / "xenogears-enhanced", b"\x7fELF"), put(e / "state_schema.json", schema_of("us"))
            self.assertEqual(self.found(e), [("us-enhanced", exe, own, False)])

    def test_an_install_is_what_its_files_say(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            exe = put(root / "bin/xenogears", b"\x7fELF")
            own = put(root / "share" / cs.PACKAGE / "xenogears.xgschema", schema_of("us"))
            # The Original alone (a package of one engine): one configuration.
            for target in (root, exe):
                self.assertEqual(self.found(target), [("us-original", exe, own, False)])
            # With the Enhanced engine's schema and no executable of that engine: the one executable has both.
            other = put(root / "share" / cs.PACKAGE / "xenogears-enhanced.xgschema", schema_of("us"))
            for target in (root, exe):
                self.assertEqual(self.found(target),
                                 [("us-original", exe, own, True), ("us-enhanced", exe, other, True)])
            # A release with two executables: each is its own engine, whatever schemas lie there.
            second = put(root / "bin/xenogears-enhanced", b"\x7fELF")
            self.assertEqual(self.found(root),
                             [("us-original", exe, own, False), ("us-enhanced", second, other, False)])
            self.assertEqual(self.found(exe), [("us-original", exe, own, False)])
            self.assertEqual(self.found(second), [("us-enhanced", second, other, False)])
            self.assertEqual([x.engine_env() for x in cs.resolve_builds(root)], [{}, {}])

    def test_installed_region_discovery_requires_readelf(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            exe = put(root / "bin/xenogears", b"\x7fELF")
            put(root / "share" / cs.PACKAGE / "xenogears.xgschema", schema_of("us"))
            with patch("state_schema.subprocess.run",
                       side_effect=FileNotFoundError(2, "No such file or directory", "readelf")) as inspect:
                with self.assertRaisesRegex(cs.CorpusError, "readelf is missing.*cannot determine.*regions") as error:
                    cs.resolve_builds(root)
                self.assertIn(str(exe), str(error.exception))
                inspect.assert_called_once_with(["readelf", "-SW", str(exe)], capture_output=True, text=True)

                inspect.reset_mock()
                with self.assertRaisesRegex(cs.CorpusError, "no xenogears or xenogears-enhanced executable"):
                    cs.resolve_builds(root / "missing")
                inspect.assert_not_called()

                put(exe.parent / "CMakeCache.txt",
                    "XG_VERSION:STRING=US\nXG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL=ON\n")
                self.assertEqual([b.config for b in cs.resolve_builds(exe)],
                                 ["us-original", "us-enhanced", "jp-original", "jp-enhanced"])
                inspect.assert_not_called()

    def test_corpus_cli_reports_missing_readelf_during_installed_discovery(self):
        with TemporaryDirectory() as t:
            root = Path(t) / "install"
            exe = put(root / "bin/xenogears", b"\x7fELF")
            put(root / "share" / cs.PACKAGE / "xenogears.xgschema", schema_of("us"))
            out = Path(t) / "corpus"
            stderr = io.StringIO()
            argv = [cs.__file__, str(root), str(out)]
            with patch.object(sys, "argv", argv), contextlib.redirect_stderr(stderr), patch(
                "state_schema.subprocess.run",
                side_effect=FileNotFoundError(2, "No such file or directory", "readelf"),
            ) as inspect:
                with self.assertRaises(SystemExit) as exit_status:
                    runpy.run_path(argv[0], run_name="__main__")

            self.assertEqual(exit_status.exception.code, 1)
            self.assertIn(f"state_corpus: {exe}:", stderr.getvalue())
            self.assertRegex(stderr.getvalue(), "readelf is missing.*cannot determine.*regions")
            self.assertNotIn("Traceback", stderr.getvalue())
            inspect.assert_called_once_with(["readelf", "-SW", str(exe)], capture_output=True, text=True)
            self.assertFalse(out.exists())

    RELEASE_TAG = "v2099.01.0"
    NO_READELF = FileNotFoundError(2, "No such file or directory", "readelf")

    def release_archive(self, d: Path, region: str) -> Path:
        """A synthetic region's release tarball (inert bytes, both engines' schemas), its .sha256 beside it."""
        name = cs.tarball_name(self.RELEASE_TAG)
        d.mkdir(parents=True)
        make_tarball(d / name, name.removesuffix(".tar.gz"), {
            "bin/xenogears": b"\x7fELF synthetic release image " + region.encode(),
            f"share/{cs.PACKAGE}/xenogears.xgschema": schema_of(region).encode(),
            f"share/{cs.PACKAGE}/xenogears-enhanced.xgschema": schema_of(region).encode()})
        (d / f"{name}.sha256").write_text(f"{cs.sha256(d / name)}  {name}\n")
        return d / name

    def unpacked_exe(self, cache: Path, archive: Path) -> Path:
        """Where the release CLI's cache unpacks this archive's executable (by the archive's digest)."""
        top = cs.tarball_name(self.RELEASE_TAG).removesuffix(".tar.gz")
        return cache / self.RELEASE_TAG / f"unpacked-{cs.sha256(archive)[:16]}" / top / "bin" / "xenogears"

    def run_release_cli(self, root: Path, *source: str, readelf) -> tuple[int, str, str, object]:
        """state_corpus.py release through its real entry point, parser, unpack and discovery: no network, no
        game; readelf is the test's stand-in. Returns the exit status, stdout, stderr and the readelf mock."""
        argv = [cs.__file__, "release", self.RELEASE_TAG, *source, "--cache", str(root / "cache"),
                "--corpora", str(root / "corpora")]
        stdout, stderr = io.StringIO(), io.StringIO()
        with patch.object(sys, "argv", argv), contextlib.redirect_stdout(stdout), \
                contextlib.redirect_stderr(stderr), \
                patch("urllib.request.urlopen", side_effect=AssertionError("network")) as network, \
                patch("subprocess.Popen", side_effect=AssertionError("game launch")) as launch, \
                patch("state_schema.subprocess.run", side_effect=readelf) as inspect:
            with self.assertRaises(SystemExit) as exit_status:
                runpy.run_path(argv[0], run_name="__main__")
        launch.assert_not_called()
        network.assert_not_called()
        self.assertFalse((root / "corpora").exists())  # no corpus made, staged or admitted
        self.assertNotIn("Traceback", stderr.getvalue() + stdout.getvalue())
        self.assertNotIn("canonical", stdout.getvalue())
        return exit_status.exception.code, stdout.getvalue(), stderr.getvalue(), inspect

    def assert_missing_readelf_at(self, exe: Path, code: int, stderr: str) -> None:
        self.assertTrue(exe.is_file())  # the real release path unpacked the archive
        self.assertFalse((exe.parent.parent / "CMakeCache.txt").exists())
        self.assertFalse((exe.parent / "CMakeCache.txt").exists())
        self.assertEqual(code, 1)
        self.assertIn(f"state_corpus: {exe}:", stderr)
        self.assertRegex(stderr, "readelf is missing.*cannot determine.*regions")

    def test_release_cli_reports_missing_readelf_during_unpacked_archive_discovery(self):
        """state_corpus.py release unpacks a release's tarball (an installed prefix with no CMake cache) and
        discovers its regions from the executable's sections: with no readelf it stops with why, before any game.
        The tarball comes from --assets-from (a rehearsal's published assets) or --tarball (the release run's)."""
        for source in ("--assets-from", "--tarball"):
            with self.subTest(source=source), TemporaryDirectory() as t:
                root = Path(t)
                assets = root / "assets"
                archive = self.release_archive(assets / self.RELEASE_TAG, "us")
                given = assets if source == "--assets-from" else archive
                code, _, stderr, inspect = self.run_release_cli(root, source, str(given), readelf=self.NO_READELF)

                exe = self.unpacked_exe(root / "cache", archive)
                unpacked = [p for p in (root / "cache" / self.RELEASE_TAG).glob(
                    f"unpacked-*/{exe.parent.parent.name}/bin/xenogears") if p.is_file()]
                self.assertEqual(unpacked, [exe])
                self.assert_missing_readelf_at(exe, code, stderr)
                inspect.assert_called_once_with(["readelf", "-SW", str(exe)], capture_output=True, text=True)

    def test_release_cli_reports_missing_readelf_for_the_extra_build_archive(self):
        """release --build ARCHIVE: the primary --tarball's discovery succeeds (its sections name no Japanese
        part: a US release), then the extra archive's discovery has no readelf and stops with why, naming the
        extra archive's executable, before any game."""
        with TemporaryDirectory() as t:
            root = Path(t)
            primary = self.release_archive(root / "release", "us")
            extra = self.release_archive(root / "extra", "jp")
            self.assertNotEqual(cs.sha256(primary), cs.sha256(extra))
            primary_exe = self.unpacked_exe(root / "cache", primary)
            extra_exe = self.unpacked_exe(root / "cache", extra)

            def readelf(cmd, **kwargs):
                self.assertEqual(cmd[:2], ["readelf", "-SW"])
                if Path(cmd[2]) == extra_exe:
                    raise self.NO_READELF
                self.assertEqual(Path(cmd[2]), primary_exe)  # the primary's sections: no Japanese part
                return subprocess.CompletedProcess(cmd, 0, stdout="", stderr="")

            code, _, stderr, inspect = self.run_release_cli(
                root, "--tarball", str(primary), "--build", str(extra), readelf=readelf)

            self.assertTrue(primary_exe.is_file())
            self.assertNotIn(f"state_corpus: {primary_exe}:", stderr)
            self.assert_missing_readelf_at(extra_exe, code, stderr)
            self.assertIn("discovery cannot determine which regions", stderr)
            self.assertEqual(inspect.call_args_list, [
                call(["readelf", "-SW", str(primary_exe)], capture_output=True, text=True),
                call(["readelf", "-SW", str(extra_exe)], capture_output=True, text=True)])

    def test_an_executable_with_both_schemas_beside_it(self):
        with TemporaryDirectory() as t:
            for name in ("xenogears", "xenogears.exe"):
                with self.subTest(name=name):
                    d = Path(t) / name.replace(".", "-")
                    exe = put(d / name, b"image")
                    own = put(d / "xenogears.xgschema", schema_of("jp"))
                    other = put(d / "xenogears-enhanced.xgschema", schema_of("jp"))
                    self.assertEqual(self.found(exe),
                                     [("jp-original", exe, own, True), ("jp-enhanced", exe, other, True)])
                    put(d / name.replace("xenogears", "xenogears-enhanced"), b"image")
                    self.assertEqual(self.found(exe), [("jp-original", exe, own, False)])
            # A folder that is neither a build nor an install: its executable by the same rule.
            d = Path(t) / "xenogears"
            (d / "xenogears-enhanced").unlink()
            self.assertEqual([c for c, *_ in self.found(d)], ["jp-original", "jp-enhanced"])

    def test_one_executable_is_one_region(self):
        with TemporaryDirectory() as t:
            d = Path(t)
            exe = put(d / "xenogears", b"\x7fELF")
            put(d / "xenogears.xgschema", schema_of("us"))
            put(d / "xenogears-enhanced.xgschema", schema_of("jp"))
            with self.assertRaisesRegex(cs.CorpusError, "different regions .*xenogears.xgschema: us.*xgschema: jp"):
                cs.resolve_builds(exe)
            self.assertEqual([c for c, *_ in self.found(exe, region="jp")], ["jp-original", "jp-enhanced"])

    def test_every_run_names_the_engine_of_an_executable_with_both_and_of_no_other(self):
        seen = []

        def game(command, env, **_):
            seen.append((Path(command[-2]).name, env.get("XG_ENGINE"), env.get("XG_PAD_SCRIPT")))
            return subprocess.CompletedProcess(command, 0)

        with TemporaryDirectory() as t, patch.object(cs.subprocess, "run", side_effect=game), \
                patch.dict(os.environ, {"XG_ENGINE": "enhanced", "XG_STATE_DIR": "/the/caller's"}):
            for both, engine in ((True, "original"), (True, "enhanced"), (False, "original"), (False, "enhanced")):
                build = cs.Build("us", engine, Path(t) / cs.ENGINES["original" if both else engine], None, both=both)
                self.assertEqual(build.play(Path(t) / "run", Path(t) / "disc.cue", 10, {"XG_PAD_SCRIPT": "pad"}), 0)
            handed = []
            build = cs.Build("us", "enhanced", Path(t) / "xenogears", None, both=True,
                             runner=lambda out, image, quit_at, env: handed.append(env) or 0)
            build.play(Path(t) / "run", Path(t) / "disc.cue", 10, {"XG_PAD_SCRIPT": "pad"})
        # The host's XG_ENGINE reaches no run; the configuration's reaches every run of the one executable.
        self.assertEqual(seen, [("xenogears", "original", "pad"), ("xenogears", "enhanced", "pad"),
                                ("xenogears", None, "pad"), ("xenogears-enhanced", None, "pad")])
        self.assertEqual(handed, [{"XG_PAD_SCRIPT": "pad", "XG_ENGINE": "enhanced"}])

    @skipUnless(cs.xgrun.fcntl, "the GPU lock needs flock")
    def test_corpus_runs_share_the_batch_lock_and_release_it_on_launch_failure(self):
        def fail(*args, **kwargs):
            self.assertEqual(cs.xgrun.gpu_lock.users, 2)
            raise OSError("test launch failure")

        with TemporaryDirectory() as t, patch.object(cs.subprocess, "run", side_effect=fail):
            root = Path(t)
            with cs.xgrun.gpu_locked():
                self.assertEqual(cs.run_game(root / "game", root, root / "disc.cue", 10, {"XG_ENGINE": "enhanced"}), 127)
                self.assertEqual(cs.xgrun.gpu_lock.users, 1)
            self.assertEqual(cs.xgrun.gpu_lock.users, 0)

    def test_a_run_of_the_one_executable_that_names_no_engine_is_refused(self):
        """run_game called for the executable itself, past Build.play: it would be the Original's run, whichever
        configuration was meant."""
        ran = []

        def game(command, env, **_):
            ran.append(env.get("XG_ENGINE"))
            return subprocess.CompletedProcess(command, 0)

        with TemporaryDirectory() as t, patch.object(cs.subprocess, "run", side_effect=game), \
                patch.dict(os.environ, {"XG_ENGINE": "enhanced"}):
            exe = put(Path(t) / "bin/xenogears", b"\x7fELF")
            put(Path(t) / "share" / cs.PACKAGE / "xenogears.xgschema", schema_of("us"))
            run = (Path(t) / "run", Path(t) / "disc.cue", 10)
            self.assertEqual(cs.run_game(exe, *run, {}), 0)  # (the Original alone: as it is)
            put(Path(t) / "share" / cs.PACKAGE / "xenogears-enhanced.xgschema", schema_of("us"))
            with self.assertRaisesRegex(cs.CorpusError, "both engines, run with none named"):
                cs.run_game(exe, *run, {})
            self.assertEqual(cs.run_game(exe, *run, {"XG_ENGINE": "enhanced"}), 0)
        self.assertEqual(ran, [None, "enhanced"])

    @staticmethod
    def state(engine: int) -> bytes:
        return b"XGSTATE\0" + bytes(cs.ENGINE_AT - 8) + struct.pack("<I", engine) + bytes(32)

    def test_a_slot_says_which_engine_saved_it(self):
        with TemporaryDirectory() as t:
            slot = Path(t) / "slot1.xgs"
            for number, name in ((0, "original"), (1, "enhanced"), (7, "number 7")):
                slot.write_bytes(self.state(number))
                self.assertEqual(cs.slot_engine(slot), name)
            slot.write_bytes(b"XGSTATE\0")
            self.assertEqual(cs.slot_engine(slot), "number -1")

    def test_a_writer_that_ran_the_other_engine_is_refused(self):
        """XG_ENGINE lost on the way to the game: the one executable runs the Original for its Enhanced
        configuration, saves, and would load its own slot back and agree with itself."""
        def game(exe, out, image, quit_at, env):
            self.assertEqual(env["XG_ENGINE"], "enhanced")
            put(Path(env["XG_STATE_DIR"]) / "slot1.xgs", self.state(0))
            put(out / "port.log", "state: saving slot1.xgs at vblank 1005\nstate: State saved (slot 1)\n")
            return 0

        with TemporaryDirectory() as t, patch.object(cs, "run_game", side_effect=game):
            case = cs.find_cases(["f2"], "us")[0]
            build = cs.Build("us", "enhanced", Path(t) / "xenogears", None, both=True)
            with self.assertRaisesRegex(cs.CorpusError, "us-enhanced/f2: the engine that saved the slot is original, "
                                                        "not the configuration's .XG_ENGINE=enhanced did not pick it"):
                cs.make_case(build, case, Path(t) / "work", None, verify=False)
            build = cs.Build("us", "enhanced", Path(t) / "xenogears", None)
            with patch.object(cs, "run_game", side_effect=lambda exe, out, image, quit_at, env: game(
                    exe, out, image, quit_at, {**env, "XG_ENGINE": "enhanced"})):
                with self.assertRaisesRegex(cs.CorpusError, "xenogears is not that engine's executable"):
                    cs.make_case(build, case, Path(t) / "work", None, verify=False)


class ImageIdTest(TestCase):
    """An executable's identity takes seconds to work out: the release cache keeps it, by the file's bytes."""

    def test_the_release_cache_keeps_it_by_the_file_s_bytes(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            one, copy, two = (put(root / name, data) for name, data in
                              (("a/xenogears", "one"), ("b/xenogears", "one"), ("c/xenogears", "two")))
            asked = []

            def identity(exe):
                asked.append(exe)
                return {"format": "elf", "id": hashlib.md5(exe.read_bytes()).hexdigest()}

            def ids(*files, cache=root / "cache"):
                """In a process of its own: nothing remembered but what the cache holds."""
                with patch.object(cs, "_ids", {}), patch.object(cs, "CACHE", cache), \
                        patch("state_schema.image_identity", side_effect=identity):
                    return [cs.image_id(f) for f in files]

            a, b = (hashlib.md5(x).hexdigest() for x in (b"one", b"two"))
            self.assertEqual((ids(one, one), asked), ([a, a], [one]))  # no release cache: only remembered in the run
            self.assertFalse((root / "cache").exists())
            (root / "cache").mkdir()
            asked.clear()
            self.assertEqual((ids(one, two), asked), ([a, b], [one, two]))
            asked.clear()
            self.assertEqual((ids(copy, two, one), asked), ([a, b, a], []))
            kept = sorted(p for p in (root / "cache").rglob("*") if p.is_file())
            self.assertEqual(sorted(p.name for p in kept), sorted((cs.sha256(one), cs.sha256(two))))
            for p in kept:
                p.write_text("half an answ")
            self.assertEqual((ids(one), asked), ([a], [one]))  # a broken one is worked out again
            asked.clear()
            put(root / "schema.py", "another way to work it out")
            import state_schema
            with patch.object(state_schema, "__file__", str(root / "schema.py")):
                self.assertEqual((ids(one), asked), ([a], [one]))
            put(root / "full/image-ids", "no folder: nothing can be kept here")
            asked.clear()
            self.assertEqual((ids(two, cache=root / "full"), asked), ([b], [two]))


class ManifestTest(TestCase):
    def test_reads_a_good_one(self):
        with TemporaryDirectory() as t:
            d = write_corpus(Path(t), "v2026.12.0", {"us-original": ("aa" * 16, ["field", "f2"])})
            m = cs.read_manifest(d)
            self.assertEqual([r["case"] for r in m["cases"]], ["field", "f2"])
            self.assertEqual(cs.check_corpus(d), [])

    def test_refusals(self):
        with TemporaryDirectory() as t:
            d = write_corpus(Path(t), "v2026.12.0", {"us-original": ("aa" * 16, ["field"])})
            good = json.loads((d / "manifest.json").read_text())
            for change, said in (({"kind": "other"}, "not a state corpus"), ({"format": 99}, "format 99"),
                                 ({"canonical": "yes"}, "no canonical"), ({"configs": []}, "no configs")):
                (d / "manifest.json").write_text(json.dumps({**good, **change}))
                with self.assertRaisesRegex(cs.CorpusError, said):
                    cs.read_manifest(d)
            for change, said in (({"config": "jp-original"}, "unlisted configuration"),
                                 ({"dir": "../../etc"}, "outside the corpus")):
                bad = {**good, "cases": [{**good["cases"][0], **change}]}
                (d / "manifest.json").write_text(json.dumps(bad))
                with self.assertRaisesRegex(cs.CorpusError, said):
                    cs.read_manifest(d)
            bad = {**good, "cases": [{k: v for k, v in good["cases"][0].items() if k != "vblank"}]}
            (d / "manifest.json").write_text(json.dumps(bad))
            with self.assertRaisesRegex(cs.CorpusError, "without vblank"):
                cs.read_manifest(d)

    @staticmethod
    def with_wrong_types(good: dict) -> list[tuple[dict, str]]:
        """A good manifest with a configuration, or a case's record of a log, that is no object: (it, what is said)."""
        case = good["cases"][0]
        return [({**good, "configs": {"us-original": entry}}, "configuration us-original is not an object")
                for entry in (None, "a string", ["a list"], 7)] + [
            ({**good, "cases": [{**case, what: record}]}, f"case us-original/field's {what} is not an object")
            for what in ("invariants", "sweep") for record in ("a string", "", ["a list"], 7)]

    def test_an_entry_that_is_no_object_is_refused(self):
        with TemporaryDirectory() as t:
            d = write_corpus(Path(t), "v2026.12.0", {"us-original": ("aa" * 16, ["field"])})
            path = d / "manifest.json"
            for bad, said in self.with_wrong_types(json.loads(path.read_text())):
                path.write_text(json.dumps(bad))
                with self.subTest(configs=bad["configs"], case=bad["cases"][0]):
                    with self.assertRaises(cs.CorpusError) as refused:
                        cs.read_manifest(d)
                    self.assertEqual(str(refused.exception), f"{path}: {said}")

    def test_check_gives_an_entry_that_is_no_object_as_its_one_problem(self):
        with TemporaryDirectory() as t:
            d = write_corpus(Path(t), "v2026.12.0", {"us-original": ("aa" * 16, ["field"])})
            path = d / "manifest.json"
            for bad, said in self.with_wrong_types(json.loads(path.read_text())):
                path.write_text(json.dumps(bad))
                with self.subTest(configs=bad["configs"], case=bad["cases"][0]):
                    self.assertEqual(cs.check_corpus(d), [f"{path}: {said}"])

    def test_a_case_without_a_record_of_its_logs_is_read_and_checked(self):
        with TemporaryDirectory() as t:
            d = write_corpus(Path(t), "v2026.12.0", {"us-original": ("aa" * 16, ["field"])})
            path = d / "manifest.json"
            good = json.loads(path.read_text())
            bare = {k: v for k, v in good["cases"][0].items() if k not in ("invariants", "sweep")}
            for records in ({}, {"invariants": None, "sweep": None}, {"invariants": {}, "sweep": {}}):
                for info in (good["configs"]["us-original"], {}):  # (an empty configuration is an object too)
                    manifest = {**good, "configs": {"us-original": info}, "cases": [{**bare, **records}]}
                    path.write_text(json.dumps(manifest))
                    with self.subTest(records=records, info=info):
                        self.assertEqual(cs.read_manifest(d), manifest)
                        self.assertEqual(cs.check_corpus(d), [])

    def test_a_case_or_a_kept_path_of_the_wrong_shape_is_refused(self):
        """A case that is no object, a case's dir or config that is no string, and a kept path with no first folder:
        read_manifest refuses each, and check_corpus gives the refusal as its one problem."""
        exe = f"{cs.KEPT}/us-original/bin/xenogears"
        with TemporaryDirectory() as t:
            d = write_corpus(Path(t), "v2026.12.0", {"us-original": ("aa" * 16, ["field"])})
            path = d / "manifest.json"
            good = json.loads(path.read_text())
            case, info = good["cases"][0], good["configs"]["us-original"]
            shapes = [({"cases": [case, entry]}, "a case is not an object")
                      for entry in (7, 0.5, True, None, "a string", ["a list"])]
            shapes += [({"cases": [{**case, key: value}]}, f"case us-original/field's {key} is not a string")
                       for key in ("dir", "config") for value in (7, None, ["us-original"], {"us-original": 1})]
            shapes += [({"configs": {"us-original": {**info, "executable": executable}}},
                        f"us-original's executable outside the corpus' {cs.KEPT}/")
                       for executable in ({"kind": "tarball", "kept": "."}, {"kind": "runtime", "kept": "."},
                                          {"kind": "kept", "path": "."}, {"kind": "kept", "path": "./"},
                                          {"kind": "kept", "path": exe, "schema": {"path": "."}})]
            for change, said in shapes:
                path.write_text(json.dumps({**good, **change}))
                with self.subTest(change=change, by="read_manifest"):
                    with self.assertRaises(cs.CorpusError) as refused:
                        cs.read_manifest(d)
                    self.assertEqual(str(refused.exception), f"{path}: {said}")
                with self.subTest(change=change, by="check_corpus"):
                    self.assertEqual(cs.check_corpus(d), [f"{path}: {said}"])

    def test_a_good_manifest_is_read_unchanged_with_every_kind_of_executable(self):
        kept, schema = f"{cs.KEPT}/us-original/bin/xenogears", f"{cs.KEPT}/us-original/share/xenogears.xgschema"
        with TemporaryDirectory() as t:
            d = write_corpus(Path(t), "v2026.12.0", {"us-original": ("aa" * 16, ["field", "f2"])})
            path = d / "manifest.json"
            good = json.loads(path.read_text())
            for rel in (kept, schema):
                (d / rel).parent.mkdir(parents=True, exist_ok=True)
                (d / rel).write_text(rel)
            digest = cs.sha256(d / kept)
            for executable in (good["configs"]["us-original"]["executable"],
                               {"kind": "tarball", "tag": "v2026.12.0", "path": "bin/xenogears", "sha256": digest},
                               {"kind": "tarball", "tag": "v2026.12.0", "path": "bin/xenogears", "sha256": digest,
                                "kept": kept},
                               {"kind": "runtime", "tag": "v2026.12.0", "sha256": digest, "kept": kept},
                               {"kind": "kept", "path": kept, "sha256": digest,
                                "schema": {"path": schema, "sha256": cs.sha256(d / schema)}}):
                info = {**good["configs"]["us-original"], "executable": executable}
                manifest = {**good, "configs": {"us-original": info}}
                path.write_text(json.dumps(manifest))
                with self.subTest(executable=executable):
                    self.assertEqual(cs.read_manifest(d), manifest)
                    self.assertEqual(cs.check_corpus(d), [])

    def test_check_finds_changed_and_missing_files(self):
        with TemporaryDirectory() as t:
            d = write_corpus(Path(t), "v2026.12.0", {"us-original": ("aa" * 16, ["field"])})
            (d / "us-original/field/slot1.xgs").write_bytes(b"other")
            (d / "us-original/schemas" / f"{'11' * 8}.xgschema").unlink()
            (d / "us-original/field/pad.txt").unlink()
            problems = cs.check_corpus(d)
            self.assertIn("us-original/field: slot1.xgs changed", problems)
            self.assertIn("us-original/field: no pad.txt", problems)
            self.assertTrue(any("schema" in p and "missing" in p for p in problems))

    def test_an_executable_record_says_when_its_executable_holds_both_engines(self):
        both = cs.Build("jp", "enhanced", Path("/x/bin/xenogears"), None, both=True)
        record = both.executable_record(kind="local", path="/x/bin/xenogears")
        self.assertEqual(record, {"kind": "local", "path": "/x/bin/xenogears", "engines": BOTH})
        back = cs.record_build({"region": "jp", "engine": "enhanced", "executable": record}, both.exe)
        self.assertEqual((back.config, back.exe, back.both, back.engine_env()),
                         ("jp-enhanced", both.exe, True, {"XG_ENGINE": "enhanced"}))
        # An executable of one engine, and every record written before the one executable: nothing said, and
        # nothing named to it.
        one = cs.Build("jp", "enhanced", Path("/x/bin/xenogears-enhanced"), None)
        record = one.executable_record(kind="tarball", tag="v2026.12.0", path="bin/xenogears-enhanced")
        self.assertEqual(record, {"kind": "tarball", "tag": "v2026.12.0", "path": "bin/xenogears-enhanced"})
        back = cs.record_build({"region": "jp", "engine": "enhanced", "executable": record}, one.exe)
        self.assertEqual((back.config, back.both, back.engine_env()), ("jp-enhanced", False, {}))
        with patch.object(cs, "run_game", return_value=0) as run:
            for legacy, expected in ((both, {"XG_ENGINE": "enhanced"}), (one, {})):
                with self.subTest(both=legacy.both):
                    record = legacy.executable_record(kind="local", path=str(legacy.exe))
                    self.assertNotIn("both_releases", record)
                    back = cs.record_build({"region": "jp", "engine": "enhanced", "executable": record}, legacy.exe)
                    self.assertEqual(back.play(Path("run"), Path("disc.cue"), 10, {}), 0)
                    run.assert_called_with(legacy.exe, Path("run"), Path("disc.cue"), 10, expected)

    def test_a_record_of_an_executable_without_its_configurations_engine_is_refused(self):
        with TemporaryDirectory() as t:
            d = write_corpus(Path(t), "v2026.12.0", {"us-enhanced": ("aa" * 16, ["field"])})
            good = json.loads((d / "manifest.json").read_text())

            def with_engines(engines) -> None:
                info = good["configs"]["us-enhanced"]
                info = {**info, "executable": {**info["executable"], "engines": engines}}
                (d / "manifest.json").write_text(json.dumps({**good, "configs": {"us-enhanced": info}}))

            with_engines(BOTH)
            self.assertEqual(cs.read_manifest(d)["configs"]["us-enhanced"]["executable"]["engines"], BOTH)
            for engines in ("both", ["original"], ["original", "enhanced", "third"], [{"enhanced": 1}]):
                with_engines(engines)
                with self.subTest(engines=engines), self.assertRaisesRegex(cs.CorpusError, "does not hold its engine"):
                    cs.read_manifest(d)


class CanonicalSetTest(TestCase):
    def test_required_release_history_detects_removed_corpora_and_cases(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            first, middle, latest = cs.FIRST_CANONICAL_RELEASE, "v2026.12.0", "v2026.12.1"
            configs = {c: ("aa" * 16, ["field"]) for c in cs.RELEASE_CONFIGS}
            with self.assertRaisesRegex(cs.CorpusError, first):
                cs.require_release_history(root)
            base = write_corpus(root, first, configs)
            cs.require_release_history(root)
            with self.assertRaisesRegex(cs.CorpusError, middle):
                cs.require_release_history(root, published={middle})
            write_corpus(root, middle, configs)
            last = write_corpus(root, latest, configs)
            path = last / "manifest.json"
            m = cs.read_manifest(last)
            m["gate"] = {"earlier": [first, middle]}
            cs.write_json(path, m)
            cs.require_release_history(root, published={latest})
            (root / middle / "manifest.json").unlink()
            with self.assertRaisesRegex(cs.CorpusError, middle):
                cs.require_release_history(root)
            write_corpus(root, middle, configs)
            m["cases"].pop()
            cs.write_json(path, m)
            with self.assertRaisesRegex(cs.CorpusError, "incomplete canonical release corpus"):
                cs.require_release_history(root)
            (base / "jp-enhanced/field/slot1.xgs").unlink()
            with self.assertRaisesRegex(cs.CorpusError, "no slot1.xgs"):
                cs.require_release_history(root, before=latest)

    def test_order_and_canonical_only(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            for rel in ("v2027.01.10", "v2027.01.9", "v2026.12.0"):
                write_corpus(root, rel, {"us-original": ("aa" * 16, ["field"])})
            write_corpus(root, "v2027.02.0", {"us-original": ("aa" * 16, ["field"])}, canonical=False)
            write_corpus(root, "standin", {"us-original": ("aa" * 16, ["field"])}, created="-".join(("2026", "11", "24")) + "T" + ":".join(("00",) * 3))  # built: the public scan refuses literal dates
            (root / ".rejected").mkdir()
            (root / "v2026.11.27").mkdir()  # a release before canonical states: no manifest
            names = [m["release"] for _, m in cs.corpora(root)]
            self.assertEqual(names, ["v2026.12.0", "v2027.01.9", "v2027.01.10", "standin"])

    def test_tags(self):
        self.assertLess(cs.release_order("v2026.12.3"), cs.release_order("v2027.01.0"))
        self.assertLess(cs.release_order("v2027.01.0"), cs.release_order("dev", "-".join(("2020", "01", "01"))))
        self.assertEqual(cs.tarball_name("v2026.12.0"), "xenogears-pc-2026.12.0-linux-x86_64.tar.gz")
        for bad in ("2026.12.0", "v2026.13.0", "v2026.12.01"):
            with self.assertRaises(cs.CorpusError):
                cs.tarball_name(bad)


def make_tarball(path: Path, top: str, files: dict, extra: list | None = None) -> None:
    with tarfile.open(path, "w:gz") as tar:
        for name, data in files.items():
            info = tarfile.TarInfo(f"{top}/{name}")
            info.size, info.mode = len(data), 0o755
            tar.addfile(info, io.BytesIO(data))
        for info in extra or []:
            tar.addfile(info)


class CacheTest(TestCase):
    TAG = "v2099.01.0"

    def test_published_history_uses_all_pages_and_ignores_drafts(self):
        page = [{"tag_name": f"v2027.01.{i}", "draft": False} for i in range(100)]
        with patch.object(cs.urllib.request, "urlopen",
                          side_effect=[io.StringIO(json.dumps(page)),
                                       io.StringIO(json.dumps([{"tag_name": self.TAG, "draft": True},
                                                               {"tag_name": "v2027.01.100", "draft": False}]))]):
            self.assertEqual(cs.ReleaseCache().published_tags(), {f"v2027.01.{i}" for i in range(101)})
        one = json.dumps([{"tag_name": self.TAG, "draft": False}])
        for tries, answers, asked in ((3, [OSError("no answer")] * 3, 3), (1, [OSError("no answer")], 1),
                                      (3, [OSError("no answer"), io.StringIO("{"), io.StringIO(one)], 3)):
            with (self.subTest(tries=tries), patch.object(cs.time, "sleep") as pause,
                  patch.object(cs.urllib.request, "urlopen", side_effect=answers) as ask):
                if isinstance(answers[-1], OSError):
                    with self.assertRaisesRegex(cs.CorpusError, "cannot verify published save-state history"):
                        cs.ReleaseCache().published_tags(tries)
                else:
                    self.assertEqual(cs.ReleaseCache().published_tags(tries), {self.TAG})
                self.assertEqual((ask.call_count, pause.call_count), (asked, asked - 1))

    def assets(self, root: Path, sum_text: str | None = "good", digest: str | None = "good") -> Path:
        name = cs.tarball_name(self.TAG)
        top = name.removesuffix(".tar.gz")
        d = root / "assets" / self.TAG
        d.mkdir(parents=True)
        make_tarball(d / name, top, {"bin/xenogears": b"\x7fELF original", "share/xenogears-pc/xenogears.xgschema": b"S"})
        real = hashlib.sha256((d / name).read_bytes()).hexdigest()
        if sum_text is not None:
            (d / f"{name}.sha256").write_text(f"{real if sum_text == 'good' else '0' * 64}  {name}\n")
        if digest is not None:
            (d / "digests.json").write_text(json.dumps({name: f"sha256:{real if digest == 'good' else '1' * 64}"}))
        return root / "assets"

    def test_fetch_verify_unpack_once(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            cache = cs.ReleaseCache(root / "cache", assets_from=self.assets(root))
            folder = cache.unpacked(self.TAG)
            self.assertEqual((folder / "bin/xenogears").read_bytes(), b"\x7fELF original")
            rec = json.loads((root / "cache" / self.TAG / "verified.json").read_text())
            self.assertEqual(rec["checked"], ["sha256 asset", "GitHub digest"])
            # Cached: the source going away changes nothing.
            name = cs.tarball_name(self.TAG)
            (root / "assets" / self.TAG / name).unlink()
            sentinel = folder / "keep-me"
            sentinel.write_text("cached")
            self.assertEqual(cache.unpacked(self.TAG), folder)
            self.assertEqual(cache.unpacked(self.TAG, expect=rec["sha256"]), folder)
            self.assertEqual(sentinel.read_text(), "cached")
            # A manifest that names other bytes: refetched and refused.
            with self.assertRaisesRegex(cs.CorpusError, "has no"):
                cache.unpacked(self.TAG, expect="2" * 64)

    def test_invalid_unpack_marker_rebuilds_stale_executable(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            cache = cs.ReleaseCache(root / "cache", assets_from=self.assets(root))
            tarball = cache.tarball(self.TAG)
            digest = cs.sha256(tarball)
            folder = cache.unpack(self.TAG, tarball, digest)
            marker = folder.parent / ".complete"
            exe = folder / "bin/xenogears"
            wrong_digest = digest[:-1] + ("0" if digest[-1] != "0" else "1")
            for invalid in (None, wrong_digest.encode() + b"\n", b"\xff"):
                with self.subTest(marker=invalid):
                    exe.write_bytes(b"stale executable")
                    if invalid is None:
                        marker.unlink()
                    else:
                        marker.write_bytes(invalid)
                    self.assertEqual(cache.unpack(self.TAG, tarball, digest), folder)
                    self.assertEqual(exe.read_bytes(), b"\x7fELF original")
                    self.assertEqual(marker.read_text(), digest + "\n")

    def test_invalid_verification_record_is_repaired(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            cache = cs.ReleaseCache(root / "cache", assets_from=self.assets(root))
            tarball = cache.tarball(self.TAG)
            record = tarball.with_name("verified.json")
            checked = json.loads(record.read_text())["checked"]
            for invalid in (b'{"sha256": "ab', b'[]', b'42', b'{}', b'{"sha256": 42}', b'\xff'):
                with self.subTest(record=invalid):
                    record.write_bytes(invalid)
                    self.assertEqual(cache.tarball(self.TAG), tarball)
                    repaired = json.loads(record.read_text())
                    self.assertEqual(repaired["sha256"], hashlib.sha256(tarball.read_bytes()).hexdigest())
                    self.assertEqual(repaired["checked"], checked)

    def test_malformed_verification_record_is_an_offline_miss(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            cache = cs.ReleaseCache(root / "cache", assets_from=self.assets(root))
            tarball = cache.tarball(self.TAG)
            tarball.with_name("verified.json").write_text('{"sha256": "ab')
            offline = cs.ReleaseCache(root / "cache", offline=True)
            with self.assertRaisesRegex(cs.CorpusError, "offline"):
                offline.tarball(self.TAG)

    def test_published_sum_mismatch(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            cache = cs.ReleaseCache(root / "cache", assets_from=self.assets(root, sum_text="bad"))
            with self.assertRaisesRegex(cs.CorpusError, "does not match its published"):
                cache.tarball(self.TAG)
            self.assertFalse((root / "cache" / self.TAG / cs.tarball_name(self.TAG)).exists())

    def test_local_sum_mismatch_names_input_paths(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            local = root / "renamed.tar.gz"
            make_tarball(local, cs.tarball_name(self.TAG).removesuffix(".tar.gz"), {"fixture": b"data"})
            sidecar = local.with_name(local.name + ".sha256")
            sidecar.write_text("malformed checksum\n")
            cache = cs.ReleaseCache(root / "cache", offline=True)
            with self.assertRaises(cs.CorpusError) as raised:
                cache.tarball(self.TAG, local=local)
            message = str(raised.exception)
            self.assertIn(f"{local} does not match", message)
            self.assertIn(str(sidecar), message)
            self.assertNotIn("published", message)

    def test_github_digest_mismatch(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            cache = cs.ReleaseCache(root / "cache", assets_from=self.assets(root, digest="bad"))
            with self.assertRaisesRegex(cs.CorpusError, "not the asset GitHub has"):
                cache.tarball(self.TAG)

    def test_malformed_fixture_digest_leaves_no_cached_archive(self):
        name = cs.tarball_name(self.TAG)
        invalid_digests = (
            b'{"digest":',
            b'[]',
            json.dumps({name: 42}).encode("utf-8"),
            b'\xff',
        )
        with TemporaryDirectory() as t:
            root = Path(t)
            assets = self.assets(root)
            cache = cs.ReleaseCache(root / "cache", assets_from=assets)
            folder = root / "cache" / self.TAG
            for invalid in invalid_digests:
                with self.subTest(digests=invalid):
                    (assets / self.TAG / "digests.json").write_bytes(invalid)
                    with self.assertRaisesRegex(cs.CorpusError, "digests[.]json") as raised:
                        cache.tarball(self.TAG)
                    self.assertIn(self.TAG, str(raised.exception))
                    self.assertFalse((folder / name).exists())
                    self.assertFalse((folder / "verified.json").exists())
                    self.assertEqual(list(folder.glob(".fetch-*")), [])

    def test_manifest_mismatch(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            cache = cs.ReleaseCache(root / "cache", assets_from=self.assets(root))
            with self.assertRaisesRegex(cs.CorpusError, "the corpus was made from"):
                cache.tarball(self.TAG, expect="3" * 64)

    def test_no_published_sum(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            cache = cs.ReleaseCache(root / "cache", assets_from=self.assets(root, sum_text=None, digest=None))
            cache.tarball(self.TAG)
            self.assertTrue(any("unverified" in n for n in cache.notes))

    def test_missing_asset_and_offline(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            (root / "assets" / self.TAG).mkdir(parents=True)
            with self.assertRaisesRegex(cs.CorpusError, "has no"):
                cs.ReleaseCache(root / "cache", assets_from=root / "assets").tarball(self.TAG)
            with self.assertRaisesRegex(cs.CorpusError, "offline"):
                cs.ReleaseCache(root / "cache2", offline=True).tarball(self.TAG)

    def test_local_tarball_with_sum(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            assets = self.assets(root, digest=None)
            local = assets / self.TAG / cs.tarball_name(self.TAG)
            cache = cs.ReleaseCache(root / "cache")
            self.assertTrue(cache.tarball(self.TAG, local=local).is_file())

    def test_rebuilt_local_tarball_supersedes_cached_tag(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            name = cs.tarball_name(self.TAG)
            local = self.assets(root, digest=None) / self.TAG / name
            cache = cs.ReleaseCache(root / "cache")
            self.assertEqual((cache.unpacked(self.TAG, local=local) / "bin/xenogears").read_bytes(), b"\x7fELF original")
            make_tarball(local, name.removesuffix(".tar.gz"), {"bin/xenogears": b"\x7fELF rebuilt"})
            with self.assertRaisesRegex(cs.CorpusError, "does not match"):
                cache.unpacked(self.TAG, local=local)
            local.with_name(name + ".sha256").write_text(f"{cs.sha256(local)}  {name}\n")
            self.assertEqual((cache.unpacked(self.TAG, local=local) / "bin/xenogears").read_bytes(), b"\x7fELF rebuilt")

    def test_unpack_requires_root_directory(self):
        name = cs.tarball_name(self.TAG)
        top = name.removesuffix(".tar.gz")
        for root_file in (False, True):
            with self.subTest(root_file=root_file), TemporaryDirectory() as t:
                root = Path(t)
                path = root / name
                with tarfile.open(path, "w:gz") as archive:
                    if root_file:
                        archive.addfile(tarfile.TarInfo(top))
                digest = cs.sha256(path)
                cache = cs.ReleaseCache(root / "cache")
                with self.assertRaisesRegex(cs.CorpusError, "missing root directory"):
                    cache.unpack(self.TAG, path, digest)
                cache_tag = root / "cache" / self.TAG
                self.assertFalse((cache_tag / f"unpacked-{digest[:16]}").exists())
                self.assertEqual(list(cache_tag.glob(".unpack-*")), [])

    def test_unpack_allows_implicit_directories(self):
        name = cs.tarball_name(self.TAG)
        top = name.removesuffix(".tar.gz")
        with TemporaryDirectory() as t:
            root = Path(t)
            path = root / name
            content = b"nested file"
            with tarfile.open(path, "w:gz") as archive:
                member = tarfile.TarInfo(f"{top}/a/b.txt")
                member.size = len(content)
                archive.addfile(member, io.BytesIO(content))
            cache = cs.ReleaseCache(root / "cache")
            folder = cache.unpack(self.TAG, path, cs.sha256(path))
            self.assertTrue(folder.is_dir())
            self.assertEqual((folder / "a/b.txt").read_bytes(), content)

    def test_unsafe_tarballs(self):
        top = cs.tarball_name(self.TAG).removesuffix(".tar.gz")
        link = tarfile.TarInfo(f"{top}/bin/link")
        link.type, link.linkname = tarfile.SYMTYPE, "/etc/passwd"
        outside = tarfile.TarInfo("elsewhere/file")
        dots = tarfile.TarInfo(f"{top}/../escape")
        for bad in (link, outside, dots):
            with TemporaryDirectory() as t:
                path = Path(t) / "x.tar.gz"
                make_tarball(path, top, {"bin/xenogears": b"x"}, [bad])
                with self.assertRaises(cs.CorpusError):
                    cs.safe_extract(path, Path(t) / "out", top)

    def test_executable_records(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            cache = cs.ReleaseCache(root / "cache", assets_from=self.assets(root))
            exe = cache.executable(self.TAG, {"kind": "tarball", "tag": self.TAG, "path": "bin/xenogears"})
            self.assertEqual(exe.name, "xenogears")
            with self.assertRaisesRegex(cs.CorpusError, "kind"):
                cache.executable(self.TAG, {"kind": "ftp"})
            with self.assertRaisesRegex(cs.CorpusError, "no "):
                cache.executable(self.TAG, {"kind": "local", "path": str(root / "missing")})


class LogsTest(TestCase):
    def test_rows_and_differences(self):
        with TemporaryDirectory() as t:
            p = Path(t) / "inv.log"
            p.write_text("c 0 0 63 aa\nv 999 m 1\nv 1000 m 1\nv 1001 m 1 p 1 10 20 30\nF 1600 x\nv 1601 m 1\n")
            rows = cs.log_rows(p, 1000, 1600)
            self.assertEqual(rows, ["v 1001 m 1 p 1 10 20 30", "F 1600 x"])
            self.assertIsNone(cs.first_difference(rows, list(rows)))
            self.assertIn("line 1 of 2/2", cs.first_difference(rows, ["v 1001 m 1 p 1 10 20 31", "F 1600 x"]))
            self.assertIsNone(cs.first_difference(rows, ["v 1001 m 1 p 1 10 20 31", "F 1600 x"], tolerate=2))
            self.assertIn("2 lines in the writer's, 1", cs.first_difference(rows, rows[:1]))
            self.assertEqual(cs.log_rows(Path(t) / "none.log", 0, 9), [])

    def test_spread(self):
        items = list(range(10))
        self.assertEqual(state_compat.spread(items, 0), items)
        self.assertEqual(state_compat.spread(items, 3), [0, 4, 9])  # first, middle, last
        self.assertEqual(state_compat.spread(items, 1), [0])
        self.assertEqual(state_compat.spread(items, 20), items)

    def test_widescreen_case_survives_sampling(self):
        cases = [case_rec("us-enhanced", name) for name in ("field", cs.WIDE_FIELD_CASE, "battle")]
        self.assertEqual(state_compat.sampled_cases(cases, 2), cases)
        self.assertEqual(state_compat.sampled_cases(cases[:1], 1), cases[:1])


class CheckLoadTest(TestCase):
    """check_load's verdicts, the game replaced by a fake that writes what a reader would."""

    def run_load(self, log: str, code: int = 0, inv: str | None = None, reader_id: str = "bb" * 16,
                 writer_image_id: str | None = None, runs: list[tuple[str, int, str | None]] | None = None,
                 same_install: bool = False, writer_sweep: str | None = None, reader_invariants: bool = True,
                 require_relocation: bool = False, engine: str = "original"):
        """runs: the game's (port log, exit code, sweep log) for each run in turn, instead of log and code.
        A sweep log of None means the reader never creates the file; reader_invariants False, the same of
        its invariants.log.
        self.filed: what each run found of the installation: (its key, the schema's .mac), or None."""
        runs = list(runs) if runs is not None else [(log, code, "F 1001 0\n")]
        self.runs = 0
        self.filed = []
        with TemporaryDirectory() as t:
            root = Path(t)
            corpus = write_corpus(root, "v2026.12.0", {"us-original": ("aa" * 16, ["field"])})
            rec = cs.read_manifest(corpus)["cases"][0]
            if writer_sweep is not None:
                (corpus / rec["dir"] / "sweep.log").write_text(writer_sweep)
            if writer_image_id is not None:
                rec["image_id"] = writer_image_id

            def fake(exe, out, image, quit_at, env):
                self.assertEqual(quit_at, 1601)
                self.assertEqual(env["XG_STATE_SLOT_LOAD"], "1")
                self.assertTrue((Path(env["XG_STATE_DIR"]) / "slot1.xgs").is_file())
                self.assertTrue((Path(env["XG_STATE_DIR"]) / "schemas" / f"{'11' * 8}.xgschema").is_file())
                self.assertFalse((out / "port.log").exists(), "a run again starts from a clean folder")
                schema = Path(env["XG_STATE_DIR"]) / "schemas" / f"{'11' * 8}.xgschema"
                mac = schema.with_name(schema.name + ".mac")
                if "XG_STATE_KEY" in env:
                    self.filed.append((Path(env["XG_STATE_KEY"]).read_bytes(), schema.read_bytes(), mac.read_bytes()))
                else:
                    self.assertFalse(mac.exists())
                    self.filed.append(None)
                run_log, run_code, sweep = runs[min(self.runs, len(runs) - 1)]
                self.runs += 1
                out.mkdir(parents=True, exist_ok=True)
                (out / "port.log").write_text(run_log)
                if reader_invariants:
                    (out / "invariants.log").write_text(inv if inv is not None else
                                                        "c 0 0 63 aa\nv 3 m 0\nv 1001 m 1 gs 1\nv 1002 m 1 gs 2\n")
                self.assertEqual((out / "invariants.log").exists(), reader_invariants)
                if sweep is not None:
                    (out / "sweep.log").write_text(sweep)
                return run_code

            with patch.object(cs, "run_game", side_effect=fake), patch.object(cs, "image_id", return_value=reader_id):
                reader = cs.Build("us", engine, Path("/x/xenogears"), None)
                return cs.check_load(reader, corpus, rec, root / "w", same_install=same_install,
                                     require_relocation=require_relocation)

    LOADED = "state: converting ...\nstate: Loaded slot 1 (Field 8), converted from another build of the port\n"
    # the quit watchdog's forced exit after XG_QUIT_AT (port/src/system/quit.c), as a starved run on a busy host
    # logs it (xg-er34): the sweep log's last buffered line is lost with it
    FORCED = LOADED + ("quit at: vblank 1601 (XG_QUIT_AT)\nxenogears: quit\n"
                       "xenogears: quit did not finish in time (stuck in: GPU shutdown), exiting now\n")

    def test_pass(self):
        got = self.run_load(self.LOADED)
        self.assertTrue(got.ok, got.problems)
        self.assertEqual((got.how, got.lines), ("converted", (2, 1)))

    def test_relocation_requires_the_same_image_a_nonzero_bias_and_conversion(self):
        image = "bb" * 16
        schema = f"state: schema 0123 (game.xgschema, image {image}, load bias ffffffffc0000000)\n"
        for log, error in (
            (schema + self.LOADED, None),
            (self.LOADED, "no schema line"),
            (schema.replace("ffffffffc0000000", "0000") + self.LOADED, "preferred base"),
            (schema.replace(image, "cc" * 16) + self.LOADED, "different image"),
            (schema + "state: Loaded slot 1 (Field 8)\n", "without converting"),
        ):
            with self.subTest(error=error):
                got = self.run_load(log, writer_image_id=image, require_relocation=True)
                self.assertEqual(got.ok, error is None, got.problems)
                if error:
                    self.assertIn(error, got.problems[0])

    def test_nonzero_exit_after_matching_load(self):
        control = self.run_load(self.LOADED, code=0)
        self.assertEqual(self.runs, 1)
        self.assertTrue(control.ok, control.problems)

        got = self.run_load(self.LOADED, code=1)
        self.assertEqual(self.runs, 1)
        self.assertFalse(got.ok)
        self.assertEqual(got.problems, ["exit 1"])

    def test_missing_sweep_after_successful_load(self):
        control = self.run_load(self.LOADED)
        self.assertTrue(control.ok, control.problems)

        got = self.run_load(self.LOADED, runs=[(self.LOADED, 0, None)])
        self.assertFalse(got.ok)
        self.assertEqual(got.problems, ["sweep: 1 lines in the writer's, 0 in the reader's (the first 0 equal)"])

    def test_missing_invariants_after_successful_load(self):
        # a reader that loads, exits 0 and sweeps as the writer did but leaves no invariants.log at all:
        # the comparison must still count the writer's rows against none (each run_load its own folder)
        for reader_invariants in (True, False):
            got = self.run_load(self.LOADED, runs=[(self.LOADED, 0, "F 1001 0\n")], writer_sweep="F 1001 0\n",
                                reader_invariants=reader_invariants)
            self.assertEqual(self.runs, 1)
            self.assertEqual((got.how, got.lines), ("converted", (2, 1)))
            if reader_invariants:
                self.assertTrue(got.ok, got.problems)
                self.assertEqual(got.problems, [])
            else:
                self.assertFalse(got.ok)
                self.assertEqual(got.problems,
                                 ["invariants: 2 lines in the writer's, 0 in the reader's (the first 0 equal)"])

    def test_sweep_content_mismatch_after_successful_load(self):
        got = self.run_load(self.LOADED, runs=[(self.LOADED, 0, "F 1001 0\nF 1002 9\n")],
                            writer_sweep="F 1001 0\nF 1002 1\n")
        self.assertFalse(got.ok)
        self.assertEqual((got.how, got.lines), ("converted", (2, 2)))
        self.assertEqual(got.problems, ["sweep: line 2 of 2/2: writer 'F 1002 1', reader 'F 1002 9'"])

    def test_continuation_resume_cutoff(self):
        reader_sweep = "F 1000 7\nF 1001 0\nF 1601 8\n"
        got = self.run_load(self.LOADED, runs=[(self.LOADED, 0, reader_sweep)])
        self.assertTrue(got.ok, got.problems)
        self.assertEqual(got.problems, [])
        self.assertEqual((got.how, got.lines), ("converted", (2, 1)))

        reader_sweep = reader_sweep.replace("F 1001 0", "F 1001 9")
        got = self.run_load(self.LOADED, runs=[(self.LOADED, 0, reader_sweep)])
        self.assertFalse(got.ok)
        self.assertEqual((got.how, got.lines), ("converted", (2, 1)))
        self.assertEqual(got.problems, ["sweep: line 1 of 1/1: writer 'F 1001 0', reader 'F 1001 9'"])

    def test_continuation_end_inclusive(self):
        # the comparison ends at frame 1600 inclusive: its row is compared, the one after it is not
        writer_sweep = "F 1001 0\nF 1600 1\n"
        reader_sweep = "F 1001 0\nF 1600 1\nF 1601 8\n"
        got = self.run_load(self.LOADED, runs=[(self.LOADED, 0, reader_sweep)], writer_sweep=writer_sweep)
        self.assertTrue(got.ok, got.problems)
        self.assertEqual(got.problems, [])
        self.assertEqual((got.how, got.lines), ("converted", (2, 2)))

        reader_sweep = reader_sweep.replace("F 1600 1", "F 1600 9")
        got = self.run_load(self.LOADED, runs=[(self.LOADED, 0, reader_sweep)], writer_sweep=writer_sweep)
        self.assertFalse(got.ok)
        self.assertEqual((got.how, got.lines), ("converted", (2, 2)))
        self.assertEqual(got.problems, ["sweep: line 2 of 2/2: writer 'F 1600 1', reader 'F 1600 9'"])

    def test_original_worldmap_w_rows_cross_release(self):
        # Older Original releases wrote no world map W rows (xg-htn.60.20.9): across two Original builds where
        # only one side has W rows, non-W rows are still compared; when both have W rows (or on Enhanced /
        # same-build), W rows are compared strictly so a camera distance drift fails.
        old_sweep = "F 1200 1\n"
        new_sweep = "W 1001 0 1 2621440\nF 1200 1\n"
        # Old Original writer (no W) -> new Original reader (with W): ok when F matches, fails when F differs.
        got = self.run_load(self.LOADED, runs=[(self.LOADED, 0, new_sweep)], writer_sweep=old_sweep)
        self.assertTrue(got.ok, got.problems)
        got = self.run_load(self.LOADED, runs=[(self.LOADED, 0, new_sweep.replace("F 1200 1", "F 1200 9"))],
                            writer_sweep=old_sweep)
        self.assertFalse(got.ok)
        self.assertEqual(got.problems, ["sweep: line 1 of 1/1: writer 'F 1200 1', reader 'F 1200 9'"])
        # New Original writer (with W) -> old Original reader (no W): ok when F matches.
        got = self.run_load(self.LOADED, runs=[(self.LOADED, 0, old_sweep)], writer_sweep=new_sweep)
        self.assertTrue(got.ok, got.problems)
        # Both sides have W rows: camera distance mismatch is caught.
        got = self.run_load(self.LOADED, runs=[(self.LOADED, 0, new_sweep.replace("2621440", "4000000"))],
                            writer_sweep=new_sweep)
        self.assertFalse(got.ok)
        self.assertIn("2621440", got.problems[0])
        # Same-build load: missing W row is NOT excused.
        got = self.run_load("state: Loaded slot 1 (World map)\n", runs=[("state: Loaded slot 1 (World map)\n", 0, old_sweep)],
                            writer_sweep=new_sweep, reader_id="aa" * 16)
        self.assertFalse(got.ok)
        self.assertTrue(any(p.startswith("sweep:") for p in got.problems))
        # Enhanced engine: missing W row is NOT excused across builds either.
        got = self.run_load(self.LOADED, runs=[(self.LOADED, 0, old_sweep)], writer_sweep=new_sweep, engine="enhanced")
        self.assertFalse(got.ok)
        self.assertTrue(any(p.startswith("sweep:") for p in got.problems))

    def test_relocation_replay_accepts_plain_same_build_log(self):
        # A PIE build loading its own MAC'd slot at a different ASLR load bias (xg-htn.60.20.11) logs
        # "state: converting ..." and the plain "Loaded slot 1 (...)" line without ", converted from ...".
        reloc_log = (
            f"state: schema 24ef9ea016cfdd2b (/x/xenogears.xgschema, image {'aa' * 16}, load bias 193fb7819000) read in 40 ms\n"
            "state: converting /x/slot1.xgs: saved by this build ...\n"
            "state: Loaded slot 1 (World map)\n"
        )
        got = self.run_load(reloc_log, reader_id="aa" * 16, writer_image_id="aa" * 16, require_relocation=True)
        self.assertTrue(got.ok, got.problems)
        self.assertEqual(got.how, "converted")

    def test_pass_from_a_release(self):
        # a release's slot read by another release names the writer's version (stateportable.c
        # statePortableWriter); the pre-flight of failed all 256 loads on this wording
        for line in ("Loaded slot 1 (Field 8), converted from version 2099.04.0",
                     "Loaded slot 1 (Battle), converted from version 2099.04.1: 8 values not carried (the log lists them)"):
            got = self.run_load(f"state: converting ...\nstate: {line}\n")
            self.assertTrue(got.ok, got.problems)
            self.assertEqual(got.how, "converted")

    def test_same_install_files_the_schema_with_a_key(self):
        # state_compat's backward loads: a newer build's slot in an older release, as one installation has it
        # (statefile.c schemaMacWrite): a key for XG_STATE_KEY and the schema's MAC by it; a key of its own per run
        got = self.run_load("", runs=[(self.FORCED, 1, "F 10"), (self.LOADED, 0, "F 1001 0\n")], same_install=True)
        self.assertTrue(got.ok, got.problems)
        self.assertEqual(len(self.filed), 2)
        for key, schema, mac in self.filed:
            self.assertEqual(len(key), 32)
            tag = hashlib.blake2b(b"xenogears-pc state schema 1\0" + schema, key=key, digest_size=32).digest()
            self.assertEqual(mac, b"XGSMAC\0\0" + struct.pack("<II", 1, 0) + tag)
        self.assertNotEqual(self.filed[0][0], self.filed[1][0])

    def test_forward_has_no_key(self):
        # without it (forward loads, another platform's slot) the reader has only its list of released schemas
        self.assertTrue(self.run_load(self.LOADED).ok)
        self.assertEqual(self.filed, [None])

    def test_refused(self):
        got = self.run_load("state: Cannot load slot 1: saved by version X, which this one cannot read\n")
        self.assertFalse(got.ok)
        self.assertIn("refused", got.problems[0])

    def test_crash(self):
        got = self.run_load(self.LOADED, code=-11, inv="v 1001 m 1 gs 1\n")
        self.assertIn("exit -11", got.problems)
        self.assertTrue(any(p.startswith("invariants: 2 lines in the writer's, 1") for p in got.problems))

    def test_startup_failures_keep_the_exit_and_never_retry(self):
        window = "SDL_CreateWindow: Couldn't create window: File not found."
        explorer = "0228:0200:err:win:get_desktop_window failed to start explorer 1\n"
        driver = ("0228:0200:err:winediag:nodrv_CreateWindow Application tried to create a window, "
                  "but no driver could be loaded.\n")
        cases = [
            ("release: test\n" + window + "\n", 1, window),
            (driver + window, 1, window + " (Wine could not load a display driver)"),
            (explorer + driver + window, 1, window + " (Wine could not start Explorer for the desktop)"),
            ("xenogears: entering kernelMain\n", 1, "game startup logged, no state messages"),
            ("hold: reservation none\n", -9876, "no game startup marker in log"),
        ]
        if os.name == "posix" and hasattr(signal, "SIGSYS"):
            cases.append(("hold: reservation none\ntimeout: the monitored command dumped core\n",
                          -signal.SIGSYS, "SIGSYS, no game startup marker in log"))
        for log, code, detail in cases:
            with self.subTest(code=code, detail=detail):
                got = self.run_load(log, code=code, require_relocation=True)
                self.assertFalse(got.ok)
                self.assertEqual(self.runs, 1)
                self.assertEqual(got.problems, [f"no load ({detail})", f"exit {code}"])

    def test_timeout(self):
        self.assertTrue(any("timed out" in p for p in self.run_load(self.LOADED, code=124).problems))

    def test_reader_kill_timeout_after_matching_load(self):
        """The timeout wrapper's SIGKILL after its grace (run_game: timeout -k, exit 137) passed through the real
        Build.play and run_game to check_load: a log, invariants and sweep that match the writer's do not make
        the load pass, and the exit is reported as a timeout. Only subprocess.run is replaced: no game, no
        signal, no wait."""
        with TemporaryDirectory() as t:
            root = Path(t)
            corpus = write_corpus(root, "v2026.12.0", {"us-original": ("aa" * 16, ["field"])})
            rec = cs.read_manifest(corpus)["cases"][0]
            calls = []

            def game(command, env, cwd, stdout, **_):
                calls.append(command)
                here = Path(cwd)
                stdout.write(self.LOADED)  # a complete-looking load, without the quit watchdog's marker
                (here / "invariants.log").write_text("v 1001 m 1 gs 1\nv 1002 m 1 gs 2\n")
                (here / "sweep.log").write_text("F 1001 0\n")
                return subprocess.CompletedProcess(command, 137)

            put(root / "discs" / Path(cs.sc.DISCS["us1"]).relative_to("bin"), b"cue")
            put(root / "discs" / Path(cs.sc.DISCS["us2"]).relative_to("bin"), b"cue")
            put(root / "bin" / "xenogears", b"\x7fELF")
            with patch.object(cs.subprocess, "run", side_effect=game), \
                    patch.object(cs, "image_id", return_value="bb" * 16):
                reader = cs.Build("us", "original", root / "bin" / "xenogears", None)
                got = cs.check_load(reader, corpus, rec, root / "w", discs=root / "discs")
        self.assertEqual(len(calls), 1)
        self.assertEqual(calls[0][:6], ["nice", "-n", "19", "ionice", "-c3", "timeout"])
        self.assertFalse(got.ok)
        self.assertEqual((got.how, got.lines), ("converted", (2, 1)))
        self.assertEqual(got.problems, ["exit 137 (timed out)"])

    def test_forced_out_at_quit_runs_again(self):
        got = self.run_load("", runs=[(self.FORCED, 1, "F 10"), (self.LOADED, 0, "F 1001 0\n")])
        self.assertTrue(got.ok, got.problems)
        self.assertEqual(self.runs, 2)
        self.assertEqual(got.notes, ["run twice: the first was forced out at its quit (stuck in: GPU shutdown)"])

    def test_forced_out_at_quit_twice_fails(self):
        got = self.run_load("", runs=[(self.FORCED, 1, "F 10")] * 2)
        self.assertFalse(got.ok)
        self.assertEqual(self.runs, 2)
        self.assertIn("exit 1", got.problems)
        self.assertTrue(any(p.startswith("sweep: ") for p in got.problems))

    def test_stuck_before_its_quit_is_not_run_again(self):
        # the watchdog's forced exit without "quit at": the run never reached its end (a stop asked by a signal,
        # a game that hung): a fault of the run itself
        stuck = self.LOADED + "xenogears: quit did not finish in time (stuck in: the game thread reaching a safe point), exiting now\n"
        got = self.run_load("", runs=[(stuck, 130, "F 10")])
        self.assertFalse(got.ok)
        self.assertEqual(self.runs, 1)
        self.assertEqual(cs.forced_at_quit(stuck), None)
        self.assertEqual(cs.forced_at_quit(self.FORCED), "GPU shutdown")

    def test_invariants_differ(self):
        got = self.run_load(self.LOADED, inv="v 1001 m 1 gs 1\nv 1002 m 1 gs 9\n")
        self.assertEqual(len(got.problems), 1)
        self.assertIn("invariants: line 2", got.problems[0])

    def test_retains_invariant_and_sweep_differences(self):
        # one load differing in both: neither diagnostic may be dropped by an early exit or an overwrite
        inv, sweep = "v 1001 m 1 gs 1\nv 1002 m 1 gs 2\n", "F 1001 0\n"
        control = self.run_load(self.LOADED, inv=inv, runs=[(self.LOADED, 0, sweep)])
        self.assertEqual(self.runs, 1)
        self.assertTrue(control.ok, control.problems)
        self.assertEqual(control.problems, [])
        self.assertEqual((control.how, control.lines), ("converted", (2, 1)))

        inv, sweep = inv.replace("v 1002 m 1 gs 2", "v 1002 m 1 gs 9"), sweep.replace("F 1001 0", "F 1001 9")
        got = self.run_load(self.LOADED, inv=inv, runs=[(self.LOADED, 0, sweep)])
        self.assertEqual(self.runs, 1)
        self.assertFalse(got.ok)
        self.assertEqual((got.how, got.lines), ("converted", (2, 1)))
        self.assertCountEqual(got.problems, [
            "invariants: line 2 of 2/2: writer 'v 1002 m 1 gs 2', reader 'v 1002 m 1 gs 9'",
            "sweep: line 1 of 1/1: writer 'F 1001 0', reader 'F 1001 9'",
        ])

    def test_own_build_raw_and_others_converted(self):
        raw = "state: Loaded slot 1 (Field 8)\n"
        self.assertTrue(self.run_load(raw, reader_id="aa" * 16).ok)
        self.assertIn("converted its slot", self.run_load(self.LOADED, reader_id="aa" * 16).problems[0])
        self.assertIn("without converting", self.run_load(raw).problems[0])

    def test_windows_raw_state_id_can_differ_from_the_image_id(self):
        raw = "state: Loaded slot 1 (Field 8)\n"
        self.assertTrue(self.run_load(raw, writer_image_id="bb" * 16).ok)
        self.assertTrue(self.run_load(self.LOADED, writer_image_id="bb" * 16).ok)
        self.assertFalse(self.run_load(raw, writer_image_id="cc" * 16).ok)

    def test_notes(self):
        got = self.run_load("state: converting x in 100 ms: 2 encode and 3 decode warnings\n" + self.LOADED
                            + "state: 4 values not carried\n")
        self.assertTrue(got.ok)
        self.assertEqual(got.notes, ["3 decode warnings", "4 values not carried"])

    def test_relative_paths_reach_the_game_from_its_own_folder(self):
        """The game runs in its own folder (run_game's cwd), and the gate gives the corpora relative to the tool's
        (gates.sh: --corpora work/state-corpus): every path a load hands the game must work from the game's
        folder. A relative pad script did not ('pad: cannot open work/state-corpus/...'), so every
        forward load ran without the writer's input and its continuation diverged."""
        with TemporaryDirectory() as t:
            root = Path(t)
            corpus = write_corpus(root, "v2026.12.0", {"us-original": ("aa" * 16, ["field", "battle"])})
            rec, sibling = cs.read_manifest(corpus)["cases"]
            selected_pad = corpus / rec["dir"] / "pad.txt"
            selected_pad_bytes = b"0 0010\n"
            selected_pad.write_bytes(selected_pad_bytes)
            (corpus / sibling["dir"] / "pad.txt").write_bytes(b"0 0020\n")
            seen = {}

            def game(command, env, cwd, stdout, **_):
                seen.update(command=command, env=env, cwd=cwd)
                here = Path(cwd).absolute()  # where the game is: every path it is handed is read from there
                for key in ("XG_PAD_SCRIPT", "XG_STATE_DIR", "XG_CARD_DIR", "TMPDIR"):
                    self.assertTrue((here / env[key]).exists(), f"{key}={env[key]} from {here}")
                self.assertNotEqual(here.resolve(), root.resolve())
                pad = (here / env["XG_PAD_SCRIPT"]).resolve()
                self.assertEqual(pad, selected_pad.resolve())
                self.assertEqual(pad.read_bytes(), selected_pad_bytes)
                self.assertTrue((here / env["XG_STATE_DIR"] / "slot1.xgs").is_file())
                stdout.write(self.LOADED)
                (here / "invariants.log").write_text("v 1001 m 1 gs 1\nv 1002 m 1 gs 2\n")
                (here / "sweep.log").write_text("F 1001 0\n")
                return subprocess.CompletedProcess(command, 0)

            put(root / "discs" / Path(cs.sc.DISCS["us1"]).relative_to("bin"), b"cue")
            put(root / "discs" / Path(cs.sc.DISCS["us2"]).relative_to("bin"), b"cue")
            put(root / "bin" / "xenogears", b"\x7fELF")
            # Every path relative to this process's folder, as gates.sh's are to the checkout's.
            with contextlib.chdir(root), patch.object(cs.subprocess, "run", side_effect=game), \
                    patch.object(cs, "image_id", return_value="bb" * 16):
                reader = cs.Build("us", "original", Path("bin/xenogears"), None)
                got = cs.check_load(reader, Path(corpus.name), rec, Path("w"), discs=Path("discs"))
            self.assertTrue(got.ok, got.problems)
            here = Path(seen["cwd"])
            self.assertTrue(here.is_absolute())
            self.assertTrue(Path(seen["env"]["XG_DISC2"]).is_absolute() and Path(seen["env"]["XG_DISC2"]).is_file())
            exe, image = seen["command"][-2:]  # (after nice, ionice and timeout)
            self.assertTrue(Path(exe).is_absolute() and os.path.samefile(exe, root / "bin" / "xenogears"))
            self.assertTrue(Path(image).is_absolute() and Path(image).is_file())


class PlatformGateTest(TestCase):
    OLD, CURRENT = "v2026.12.0", "v2026.12.1"

    def test_check_asset_requires_matching_sha256_sidecar(self):
        payload = b"synthetic platform artifact"
        digest = hashlib.sha256(payload).hexdigest()
        required = r"the artifact and its \.sha256 are required"
        with TemporaryDirectory() as t:
            artifact = Path(t) / "release.zip"
            sidecar = artifact.with_suffix(".zip.sha256")
            valid = f"{digest}  {artifact.name}\n"

            put(sidecar, valid)
            with self.subTest(case="missing artifact"):
                with self.assertRaisesRegex(cs.CorpusError, required):
                    sp.check_asset(artifact)

            put(artifact, payload)
            with self.subTest(case="valid sidecar"):
                self.assertEqual(sp.check_asset(artifact), digest)

            sidecar.unlink()
            with self.subTest(case="missing sidecar"):
                with self.assertRaisesRegex(cs.CorpusError, required):
                    sp.check_asset(artifact)

            wrong_digest = hashlib.sha256(b"different artifact").hexdigest()
            for case, contents in (
                ("wrong filename", f"{digest}  other.zip\n"),
                ("wrong digest", f"{wrong_digest}  {artifact.name}\n"),
            ):
                with self.subTest(case=case):
                    put(sidecar, contents)
                    with self.assertRaisesRegex(cs.CorpusError, "SHA-256 mismatch"):
                        sp.check_asset(artifact)

    def test_background_spellings_launch_worker(self):
        fingerprint = "ab" * 32
        tag = "v2026.12.0"
        for spelling in (["--background", fingerprint], [f"--background={fingerprint}"],
                         ["--back", fingerprint], [f"--backg={fingerprint}"]):
            with self.subTest(spelling=spelling), TemporaryDirectory() as t:
                before = ["--runners", "runners.json", "--work", t]
                after = ["--draft-assets=draft.json"]
                tail = []
                if spelling[0].startswith("--backg="):
                    tail = ["--", tag]
                else:
                    before.insert(0, tag)
                argv = [sp.__file__, *before, *spelling, *after, *tail]
                output = io.StringIO()
                with (patch.object(sys, "argv", argv),
                      patch.object(sp.subprocess, "run", side_effect=[
                          subprocess.CompletedProcess([], 0, "inactive\n"),
                          subprocess.CompletedProcess([], 0),
                      ]) as run, contextlib.redirect_stdout(output)):
                    self.assertEqual(sp.main(), 75)

                self.assertIn(f"{tag} runtime tests are running", output.getvalue())
                self.assertEqual([c.args[0][0] for c in run.call_args_list],
                                 ["systemctl", "systemd-run"])
                command = run.call_args_list[1].args[0]
                receipt = Path(t).resolve() / "jobs" / tag / fingerprint / "result.json"
                self.assertEqual(command[command.index(sys.executable) + 1:],
                                 [str(Path(sp.__file__).resolve()), *before, *after,
                                  "--result-file", str(receipt), *tail])

    def test_background_rejects_malformed_fingerprint_before_subprocess(self):
        for option in ("--background=malformed", "--background="):
            with self.subTest(option=option):
                argv = [sp.__file__, "v2026.12.0", "--runners", "runners.json", option]
                error = io.StringIO()
                with (patch.object(sys, "argv", argv), patch.object(sp.subprocess, "run") as run,
                      contextlib.redirect_stderr(error)):
                    self.assertEqual(sp.main(), 1)
                self.assertIn("expected the draft artifact fingerprint", error.getvalue())
                run.assert_not_called()

    @contextlib.contextmanager
    def background_job(self):
        fingerprint = "ab" * 32
        unit = f"xg-platform-gate-{self.CURRENT}-{fingerprint[:16]}"
        with (TemporaryDirectory() as t, patch.object(sp, "Platform"), patch.object(sp, "external_runner"),
              patch.object(sp, "wine_runner"), patch.object(cs, "ReleaseCache"), patch.object(sp, "wine_session")):
            root = Path(t).resolve()
            receipt = root / "work" / "jobs" / self.CURRENT / fingerprint / "result.json"
            argv = [sp.__file__, self.CURRENT, "--background", fingerprint, "--work", str(root / "work"),
                    "--runners", str(root / "runners.json"), "--archive", str(root / "archive"),
                    "--linux-corpora", str(root / "linux"), "--assets-from", str(root / "assets"),
                    "--draft-assets", str(root / "draft.json"), "--discs", str(root / "discs")]

            def poll(state, expected, *, reset=False, launch=False):
                output = io.StringIO()
                status = subprocess.CompletedProcess([], 0, state + "\n")
                with (patch.object(sys, "argv", argv), patch.object(sp.subprocess, "run", return_value=status) as run,
                      contextlib.redirect_stdout(output), contextlib.redirect_stderr(output)):
                    code = sp.main()
                self.assertIs(type(code), int)
                self.assertEqual(code, expected)
                self.assertNotIn("Traceback", output.getvalue())
                commands = [c.args[0] for c in run.call_args_list]
                self.assertEqual(commands[0], ["systemctl", "--user", "show", "--value", "--property=ActiveState", unit])
                if launch:
                    self.assertEqual([cmd[0] for cmd in commands[1:]], ["systemd-run"])
                    self.assertIn(f"--unit={unit}", commands[1])
                    self.assertEqual(commands[1][-2:], ["--result-file", str(receipt)])
                else:
                    self.assertEqual(commands[1:], [["systemctl", "--user", "reset-failed", unit]] if reset else [])
                return output.getvalue()

            yield receipt, poll

    def test_background_malformed_verdict_allows_retry(self):
        for data, problem in (
            (b'{"exit":', "invalid JSON"),
            (b'{"exit": 0, "note": "\xff"}', "utf-8"),
            (b"[]", "object"),
            (b"null", "object"),
            (b"{}", "missing exit"),
            (b'{"exit": false}', "integer"),
            (b'{"exit": true}', "integer"),
            (b'{"exit": null}', "integer"),
            (b'{"exit": "0"}', "integer"),
            (b'{"exit": 0.0}', "integer"),
            (b'{"exit": 256}', "wrap"),
            (b'{"exit": -256}', "wrap"),
        ):
            with self.subTest(data=data), self.background_job() as (receipt, poll):
                put(receipt, data)
                failed = receipt.with_name(f"failed-{receipt.stat().st_mtime_ns}.json")
                message = poll("inactive", 1)
                self.assertIn(str(receipt), message)
                self.assertIn(problem, message)
                self.assertIn(str(failed), message)
                self.assertFalse(receipt.exists())
                self.assertEqual(failed.read_bytes(), data)
                poll("inactive", 75, launch=True)

    def test_background_failed_unit_archives_verdict_and_resets(self):
        for data, code in ((b"{}", 1), (b'{"exit": 9}\n', 9), (b'{"exit": 257}', 257)):
            with self.subTest(data=data), self.background_job() as (receipt, poll):
                put(receipt, data)
                failed = receipt.with_name(f"failed-{receipt.stat().st_mtime_ns}.json")
                put(receipt.with_name("gate.log"), "worker log\n")
                self.assertIn("worker log", poll("failed", code, reset=True))
                self.assertFalse(receipt.exists())
                self.assertEqual(failed.read_bytes(), data)

    def test_background_retains_success(self):
        with self.background_job() as (receipt, poll):
            data = b'{"exit": 0}\n'
            put(receipt, data)
            for _ in range(2):
                poll("inactive", 0)
                self.assertEqual(receipt.read_bytes(), data)

    def test_background_without_verdict(self):
        with self.background_job() as (_, poll):
            poll("failed", 1, reset=True)
            poll("active", 75)

    @contextlib.contextmanager
    def platform_worker(self, backend="wine"):
        with TemporaryDirectory() as t:
            root = Path(t)
            receipt = root / "result.json"
            argv = [sp.__file__, self.CURRENT, "--full", "--work", str(root / "work"), "--archive", str(root / "archive"),
                    "--linux-corpora", str(root / "linux"), "--assets-from", str(root / "assets"),
                    "--runners", str(root / "runners.json"), "--draft-assets", str(root / "draft.json"),
                    "--discs", str(root / "discs"), "--result-file", str(receipt)]
            guest = {"ssh": ["ssh"], "work": str(root / "guest"), "discs": str(root / "discs")}
            windows = {"backend": backend, "command": ["runner"]}
            if backend == "wine":
                windows["prefix"] = str(root / "prefix")
            elif backend == "ssh-windows":
                windows = dict(guest, backend=backend, scp=["scp"], host="guest")
            card = {"image": str(put(root / "card")), "pad": str(put(root / "pad")), "field": "12", "quit_at": 30}
            runners = {"windows-x64": windows, "freebsd-amd64": dict(guest, backend="ssh-freebsd"),
                       **{target: {"backend": "adb", "serial": target} for target in sp.ABIS},
                       "memory_cards": {"us": card, "jp": card.copy()}, "extra": True}
            (root / "linux" / self.CURRENT).mkdir(parents=True)
            linux = write_corpus(root / "linux", self.CURRENT, {})
            tarball, digest = cs.tarball_name(self.CURRENT), "aa" * 32
            current = cs.read_manifest(linux)
            current.update(gate={"passed": True}, source={"tarball": tarball, "sha256": digest})
            cs.write_json(linux / "manifest.json", current)
            (root / "assets").mkdir()
            names = [tarball, *(sp.asset_name(self.CURRENT, target) for target in sp.TARGETS)]
            draft = {"tag": self.CURRENT, "digests": {name: "sha256:" + digest for name in names}, "extra": []}

            def run(*problems, runners=runners, draft=draft):
                for name, data in (("runners.json", runners), ("draft.json", draft)):
                    put(root / name, data if isinstance(data, bytes) else json.dumps(data))
                error = io.StringIO()
                with (patch.object(sys, "argv", argv), patch.object(sp.subprocess, "run") as proc,
                      patch.object(sp, "Platform") as platform, patch.object(sp, "external_runner"),
                      patch.object(sp, "wine_runner"), patch.object(sp, "wine_session") as wine,
                      patch.object(cs, "ReleaseCache") as cache, patch.object(cs, "require_release_history"),
                      patch.object(sp, "download") as download, patch.object(sp, "check_asset", return_value=digest),
                      patch.object(sp, "run_target", return_value=(None, linux, {})) as capture,
                      patch.object(sp, "replay_memory_cards", return_value={}),
                      patch.object(sp, "replay_matrix", return_value={}),
                      contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(error)):
                    code = sp.main()
                expected = 1 if problems else 0
                self.assertEqual(code, expected, error.getvalue())
                verdict = json.loads(receipt.read_text())
                self.assertEqual(verdict, {"exit": expected})
                self.assertIs(type(verdict["exit"]), int)
                self.assertNotIn("Traceback", error.getvalue())
                proc.assert_not_called()
                download.assert_not_called()
                if problems:
                    for text in ("state-platform: FAIL:", *problems):
                        self.assertIn(text, error.getvalue())
                    for step in (platform, cache, wine, capture):
                        step.assert_not_called()
                else:
                    wine.assert_called_once()
                    self.assertEqual(capture.call_count, len(sp.TARGETS))

            yield runners, draft, run

    def test_worker_bad_json_inputs(self):
        for name in ("runners", "draft"):
            for data, problem in ((None, "object"), ([], "object"), (b'{"key":', "JSON"), (b'"\xff"', "UTF-8")):
                with self.subTest(name=name, data=data), self.platform_worker() as (_, _, run):
                    run(name + ".json", problem, **{name: data})

    def test_worker_bad_runners(self):
        missing = object()
        for backend, field, values, problem in (
            ("wine", "android-arm64", (missing, None, []), "object"),
            ("wine", "android-arm64.backend", (missing, 1), "string"),
            ("wine", "android-arm64.backend", ("wine",), "unsupported runtime backend"),
            ("wine", "android-arm64.serial", (missing, []), "string"),
            ("wine", "android-x86_64.serial", ("android-arm64",), "separate dedicated device serials"),
            ("wine", "android-x86_64.adb", (None,), "string"),
            ("wine", "android-x86_64.timeout", ("bad",), "integer"),
            ("wine", "windows-x64.command", (missing, "runner", [], [1]), "list"),
            ("wine", "windows-x64.prefix", (missing, None), "string"),
            ("wine", "windows-x64.relocation_preload", (None,), "existing library"),
            ("command", "windows-x64.command", (missing, {}, ["runner", None]), "list"),
            ("command", "windows-x64.jobs", (None,), "integer"),
            ("command", "windows-x64.relocation_preload", (None,), "requires the Wine backend"),
            ("ssh-windows", "windows-x64.ssh", (missing, 1), "list"),
            ("ssh-windows", "windows-x64.scp", (missing, [None]), "list"),
            ("ssh-windows", "windows-x64.host", (missing, []), "string"),
            ("ssh-windows", "windows-x64.discs", (missing, None), "string"),
            ("ssh-windows", "windows-x64.work", (missing, 1), "string"),
            ("ssh-windows", "windows-x64.vulkan_driver", (1,), "string"),
            ("wine", "freebsd-amd64.ssh", (missing, None), "list"),
            ("wine", "freebsd-amd64.discs", (missing, {}), "string"),
            ("wine", "freebsd-amd64.work", (missing, []), "string"),
            ("wine", "freebsd-amd64.launcher", ([1],), "list"),
            ("wine", "memory_cards", (missing, None, []), "object"),
            ("wine", "memory_cards.jp", (missing, []), "object"),
            ("wine", "memory_cards.us.image", (missing, None), "string"),
            ("wine", "memory_cards.us.pad", (missing, []), "string"),
            ("wine", "memory_cards.jp.field", (missing, "bad", None), "integer"),
            ("wine", "memory_cards.jp.quit_at", (missing, {}, float("inf")), "integer"),
        ):
            for value in values:
                with (self.subTest(backend=backend, field=field, value=value),
                      self.platform_worker(backend) as (cfg, _, run)):
                    *parents, key = field.split(".")
                    for parent in parents:
                        cfg = cfg[parent]
                    if value is missing:
                        del cfg[key]
                    else:
                        cfg[key] = value
                    run("runners.json", field, problem)

    def test_worker_missing_fixture_file(self):
        for key in ("image", "pad"):
            with self.subTest(key=key), self.platform_worker() as (cfg, _, run):
                Path(cfg["memory_cards"]["us"][key]).unlink()
                run("runners.json", f"memory_cards.us.{key}", "missing US memory card fixture or pad script")

    def test_worker_bad_draft(self):
        missing = object()
        for key, values, problem in (("tag", (missing, 1), "string"), ("digests", (missing, None, []), "object")):
            for value in values:
                with self.subTest(key=key, value=value), self.platform_worker() as (_, draft, run):
                    if value is missing:
                        del draft[key]
                    else:
                        draft[key] = value
                    run("draft.json", key, problem)
        for value in (None, 1):
            with self.subTest(digest=value), self.platform_worker() as (_, draft, run):
                draft["digests"]["unused"] = value
                run("draft.json", "digests.unused", "string")

    def test_worker_draft_must_match(self):
        for value in (None, "sha256:" + "bb" * 32):
            with self.subTest(value=value), self.platform_worker() as (_, draft, run):
                name = cs.tarball_name(self.CURRENT)
                if value is None:
                    del draft["digests"][name]
                else:
                    draft["digests"][name] = value
                run("draft.json", f"digests.{name}: the tested SHA-256 does not match the draft")
        with self.platform_worker() as (_, draft, run):
            draft["tag"] = self.OLD
            run("draft.json", "tag", "the draft manifest names another release")

    def test_worker_valid_inputs(self):
        for backend in ("wine", "command", "ssh-windows"):
            with self.subTest(backend=backend), self.platform_worker(backend) as (_, _, run):
                run()
        with self.platform_worker() as (cfg, _, run):
            cfg["windows-x64"]["jobs"] = "2"
            cfg["freebsd-amd64"]["launcher"] = []
            cfg["android-arm64"]["timeout"] = "90"
            cfg["android-x86_64"] = {"backend": "command", "command": ["runner"]}
            cfg["memory_cards"]["jp"].update(field=12.0, quit_at="30")
            run()

    def test_wine_session_keeps_a_single_client_until_the_batch_ends(self):
        with TemporaryDirectory() as t:
            prefix = Path(t) / "prefix"
            client = put(Path(t) / "client.py", """\
import os, sys
from pathlib import Path
p = Path(os.environ["WINEPREFIX"])
assert sys.argv[1:-1] == ["cmd.exe", "/d", "/q", "/k", "echo"]
assert "helper.so" not in os.environ.get("LD_PRELOAD", "")
(p / "started").touch()
print(sys.argv[-1], flush=True)
assert sys.stdin.read() == ""
(p / "done").touch()
""")
            config = {"backend": "wine", "prefix": str(prefix), "command": [sys.executable, str(client)],
                      "relocation_preload": str(Path(t) / "helper.so")}
            with self.assertRaisesRegex(cs.CorpusError, "failed case"):
                with sr.wine_session(config):
                    self.assertTrue((prefix / "started").is_file())
                    self.assertFalse((prefix / "done").exists())
                    raise cs.CorpusError("failed case")
            self.assertTrue((prefix / "done").is_file())

    def test_wine_client_errors_fail_the_batch_and_other_backends_skip_the_client(self):
        with patch.object(sr.subprocess, "Popen") as popen:
            with sr.wine_session({"backend": "ssh-windows"}):
                popen.assert_not_called()
        with TemporaryDirectory() as t:
            config = {"backend": "wine", "prefix": t, "command": [sys.executable, "-c", "raise SystemExit(9)"]}
            with self.assertRaisesRegex(cs.CorpusError, r"before readiness \(9\)"):
                with sr.wine_session(config):
                    self.fail("a failed client must stop the run before capture")
            config["command"] = [sys.executable, "-c",
                                 "import sys; print(sys.argv[-1], flush=True); sys.stdin.read(); sys.exit(7)"]
            with self.assertRaisesRegex(cs.CorpusError, "client exited 7"):
                with sr.wine_session(config):
                    pass

    def test_wine_client_startup_timeout_reaps_only_its_client(self):
        with (TemporaryDirectory() as t, patch.object(sr.subprocess, "Popen") as popen,
              patch.object(sr.select, "select", return_value=([], [], []))):
            client = popen.return_value.__enter__.return_value
            client.wait.side_effect = [subprocess.TimeoutExpired("wine", 15), -9]
            with self.assertRaisesRegex(cs.CorpusError, "timed out starting"):
                with sr.wine_session({"backend": "wine", "prefix": t, "command": ["wine"]}):
                    self.fail("no client signalled readiness")
            popen.assert_called_once()
            client.stdin.close.assert_called_once()
            client.kill.assert_called_once()
            self.assertEqual(client.wait.call_args_list, [call(timeout=15), call()])

    def test_missing_runtime_case_rejects_historical_corpus(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            corpus = write_corpus(root, "v2026.12.0", {
                "us-original": ("aa" * 16, ["field"]), "us-enhanced": ("bb" * 16, ["field"]),
            })
            sp.validate_corpus(corpus, "windows-x64", ["field"])
            manifest = cs.read_manifest(corpus)
            manifest["cases"].pop()
            cs.write_json(corpus / "manifest.json", manifest)
            with self.assertRaisesRegex(cs.CorpusError, "incomplete runtime corpus"):
                sp.validate_corpus(corpus, "windows-x64", ["field"])

    @contextlib.contextmanager
    def historical_target(self, target):
        with (TemporaryDirectory() as t, patch.object(sp, "capture") as capture,
              patch.object(sp, "download") as download, patch.object(sp.subprocess, "run") as run):
            root = Path(t)
            archive = root / "archive"
            configs = {c: ("aa" * 16, [case.id for case in cs.all_cases(c.split("-")[0])])
                       for c in cs.RELEASE_CONFIGS if target != "windows-x64" or c.startswith("us-")}
            current = write_corpus(archive / target, self.CURRENT, configs)
            name = sp.asset_name(self.CURRENT, target)
            artifact = put(current / cs.KEPT / name, b"synthetic artifact")
            digest = cs.sha256(artifact)
            put(artifact.with_name(name + ".sha256"), f"{digest}  {name}\n")
            manifest = cs.read_manifest(current)
            for info in manifest["configs"].values():
                info["executable"] = {"kind": "runtime", "kept": f"{cs.KEPT}/{name}",
                                      "tag": self.CURRENT, "sha256": digest}
            cs.write_json(current / "manifest.json", manifest)
            builds = [SimpleNamespace(config=c) for c in configs]
            platform = SimpleNamespace(target=target, builds=lambda *_: builds)
            releases = [(self.OLD, {"cases": manifest["cases"]})]
            gate = functools.partial(sp.run_target, platform, self.CURRENT, artifact, archive, releases,
                                     root / "work", None, None)
            yield current, configs, gate
            capture.assert_not_called()
            download.assert_not_called()
            run.assert_not_called()

    def assert_history_refused(self, history, target, gate, difference):
        manifest = sp.validate_corpus(history, target, [])
        with self.assertRaises(cs.CorpusError) as refused:
            gate()
        message = str(refused.exception)
        self.assertIn(str(history), message)
        self.assertIn(self.OLD, message.replace(str(history), ""))
        self.assertIn(difference, message)
        self.assertEqual(cs.read_manifest(history), manifest)

    def test_noncanonical_history_is_refused(self):
        for target in sp.TARGETS:
            with self.subTest(target=target), self.historical_target(target) as (current, configs, gate):
                history = write_corpus(current.parent, self.OLD, configs, canonical=False)
                self.assert_history_refused(history, target, gate, "canonical=False")

    def test_current_corpus_in_history_is_refused(self):
        for target in sp.TARGETS:
            with self.subTest(target=target), self.historical_target(target) as (current, _, gate):
                history = shutil.copytree(current, current.parent / self.OLD)
                self.assert_history_refused(history, target, gate, self.CURRENT)
                # The release must match even when the order alone would admit the copy.
                manifest = cs.read_manifest(history)
                manifest["order"] = cs.release_order(self.OLD)
                cs.write_json(history / "manifest.json", manifest)
                self.assert_history_refused(history, target, gate, self.CURRENT)

    def test_history_with_current_order_is_refused(self):
        for target in sp.TARGETS:
            with self.subTest(target=target), self.historical_target(target) as (current, configs, gate):
                history = write_corpus(current.parent, self.OLD, configs)
                manifest = cs.read_manifest(history)
                manifest["order"] = cs.release_order(self.CURRENT)
                cs.write_json(history / "manifest.json", manifest)
                self.assert_history_refused(history, target, gate, "order")

    def test_valid_history_is_reused(self):
        for target in sp.TARGETS:
            with self.subTest(target=target), self.historical_target(target) as (current, configs, gate):
                history = write_corpus(current.parent, self.OLD, configs)
                manifest = cs.read_manifest(history)
                self.assertEqual(gate()[1], current)
                self.assertEqual(cs.read_manifest(history), manifest)

    def test_missing_freebsd_history_is_skipped(self):
        with self.historical_target("freebsd-amd64") as (current, _, gate):
            self.assertEqual(gate()[1], current)
            self.assertFalse((current.parent / self.OLD).exists())

    @contextlib.contextmanager
    def candidate_target(self, *, history=False):
        def make_case(build, case, work, discs, verify):
            rec = case_rec(build.config, case.id)
            for name in ("slot1.xgs", "pad.txt", "invariants.log", "sweep.log"):
                put(work / "out" / name, name)
            put(work / "schema" / f"{rec['schema']}.xgschema", "schema")
            return dict(rec, image_id=rec["build"])

        with (TemporaryDirectory() as t, patch.dict(os.environ, XG_CORPUS_WORK=t),
              patch.object(sp.subprocess, "run", side_effect=AssertionError("unexpected subprocess")),
              patch.object(sp.shutil, "which", return_value="runner"), patch.object(sp, "external_runner"),
              patch.object(cs, "git_rev", return_value=""), patch.object(cs, "image_id", return_value="aa" * 16),
              patch.object(cs, "find_cases", return_value=cs.find_cases(["field"], "us")),
              patch.object(cs, "make_case", make_case),
              patch.object(cs, "make_corpus", wraps=functools.partial(cs.make_corpus, quiet=True)) as make):
            root = Path(t)
            target = "windows-x64"
            archive, work, assets = root / "archive", root / "work", root / "assets"
            platform = sp.Platform(target, {"backend": "command", "command": ["runner"]}, work / target)

            def windows_asset(tag):
                artifact = put(assets / tag / sp.asset_name(tag, target))
                with zipfile.ZipFile(artifact, "w") as package:
                    for name in ("SDL3.dll", "release.txt", "xenogears.exe"):
                        package.writestr(f"{artifact.stem}/{name}", name)
                    for name in cs.ENGINES.values():
                        package.writestr(f"{artifact.stem}/{name}.xgschema", schema_of("us"))
                digest = cs.sha256(artifact)
                put(artifact.with_name(artifact.name + ".sha256"), f"{digest}  {artifact.name}\n")
                return artifact, digest

            releases = []
            if history:
                windows_asset(self.OLD)
                linux = write_corpus(root / "linux", self.OLD, {"us-original": ("aa" * 16, ["field"])})
                releases.append((self.OLD, cs.read_manifest(linux)))
            artifact, digest = windows_asset(self.CURRENT)
            candidate = archive / target / f".candidate-{self.CURRENT}-{digest}"
            gate = functools.partial(sp.run_target, platform, self.CURRENT, artifact, archive, releases,
                                     work, assets, root / "discs")
            yield SimpleNamespace(gate=gate, candidate=candidate, artifact=artifact, make=make, platform=platform)

    def check_failed_copy(self, suffix):
        with self.candidate_target() as target:
            copy = shutil.copy2

            def fail_copy(src, dest):
                if src.name == target.artifact.name + suffix:
                    raise OSError(errno.ENOSPC, "no space left", str(dest))
                return copy(src, dest)

            with patch.object(shutil, "copy2", fail_copy), self.assertRaises(OSError) as failed:
                target.gate()
            self.assertEqual(failed.exception.errno, errno.ENOSPC)
            target.make.assert_called_once()
            self.assertEqual(list(target.candidate.parent.iterdir()), [])

            platform, candidate, readers = target.gate()
            self.assertEqual(target.make.call_count, 2)
            self.assertEqual(candidate, target.candidate)
            self.assertEqual(list(candidate.parent.iterdir()), [candidate])
            manifest = sp.validate_corpus(candidate, platform.target, [])
            kept = candidate / cs.KEPT / target.artifact.name
            self.assertEqual(kept.read_bytes(), target.artifact.read_bytes())
            self.assertEqual(kept.with_suffix(".zip.sha256").read_bytes(),
                             target.artifact.with_suffix(".zip.sha256").read_bytes())
            self.assertGreater(manifest["bytes"], kept.stat().st_size)
            platform.extracted.clear()
            for config, info in manifest["configs"].items():
                self.assertEqual(platform.reader(self.CURRENT, info, candidate).config, readers[config].config)

    def test_artifact_copy_failure_recaptures(self):
        self.check_failed_copy("")

    def test_sidecar_copy_failure_recaptures(self):
        self.check_failed_copy(".sha256")

    def test_final_manifest_failure_leaves_no_candidate(self):
        with self.candidate_target() as target:
            write = cs.write_json

            def fail_final(path, manifest):
                if (path.parent / cs.KEPT).is_dir():
                    self.assertFalse(target.candidate.exists())
                    raise OSError(errno.ENOSPC, "no space left", str(path))
                write(path, manifest)

            with patch.object(cs, "write_json", fail_final), self.assertRaises(OSError) as failed:
                target.gate()
            self.assertEqual(failed.exception.errno, errno.ENOSPC)
            self.assertEqual(list(target.candidate.parent.iterdir()), [])

    def test_image_mismatch_leaves_no_candidate(self):
        with self.candidate_target() as target, patch.object(cs, "image_id", side_effect=["aa" * 16, "bb" * 16]):
            with self.assertRaises(cs.CorpusError) as refused:
                target.gate()
            self.assertEqual(str(refused.exception),
                             f"{target.artifact.name}: the runtime used a different us-enhanced executable")
            self.assertEqual(list(target.candidate.parent.iterdir()), [])

    def test_complete_candidate_is_reused(self):
        with self.candidate_target() as target:
            self.assertEqual(target.gate()[1], target.candidate)
            self.assertEqual(target.gate()[1], target.candidate)
            target.make.assert_called_once()

    def test_new_historical_capture_is_filed_with_its_artifact(self):
        with self.candidate_target(history=True) as target:
            platform, candidate, _ = target.gate()
            old = candidate.parent / self.OLD
            self.assertEqual(set(candidate.parent.iterdir()), {old, candidate})
            manifest = sp.validate_corpus(old, platform.target, ["field"], historical_release=self.OLD)
            platform.extracted.clear()
            reader = platform.reader(self.OLD, manifest["configs"]["us-original"], old)
            self.assertEqual(reader.config, "us-original")

    def test_existing_candidate_is_refused_before_capture(self):
        with self.candidate_target() as target:
            marker = put(target.candidate / "marker", "original")
            with self.assertRaisesRegex(cs.CorpusError, "exists"):
                target.gate()
            target.make.assert_not_called()
            self.assertFalse(target.platform.extracted)
            self.assertEqual(list(target.candidate.iterdir()), [marker])
            self.assertEqual(marker.read_text(), "original")

    def test_failed_case_keeps_diagnostics_outside_candidate(self):
        def fail_case(build, case, work, discs, verify):
            put(work / "log", "capture failed")
            raise cs.CorpusError("capture failed")

        with self.candidate_target() as target, patch.object(cs, "make_case", fail_case):
            with self.assertRaisesRegex(cs.CorpusError, "capture failed"):
                target.gate()
            failed = target.platform.work / "failed-captures" / self.CURRENT
            self.assertEqual((failed / "us-original" / "field" / "log").read_text(), "capture failed")
            self.assertEqual(list(target.candidate.parent.iterdir()), [])

    def test_retained_android_corpus_requires_the_target_release_asset(self):
        with TemporaryDirectory() as t:
            tag = "v2026.12.0"
            arm = "android-arm64"
            x86 = "android-x86_64"
            configs = {config: ("aa" * 16, ["field"]) for config in cs.RELEASE_CONFIGS}
            corpus = write_corpus(Path(t), tag, configs)
            kept = Path(cs.KEPT) / sp.asset_name(tag, arm)
            apk = put(corpus / kept, b"synthetic ARM64 APK")
            manifest = cs.read_manifest(corpus)
            for info in manifest["configs"].values():
                info["executable"] = {"kind": "runtime", "kept": kept.as_posix(),
                                      "sha256": cs.sha256(apk), "tag": tag}
            cs.write_json(corpus / "manifest.json", manifest)

            self.assertEqual(sp.validate_corpus(corpus, arm, ["field"]), manifest)
            with self.assertRaises(cs.CorpusError) as wrong_abi:
                sp.validate_corpus(corpus, x86, ["field"])
            self.assertIn(sp.asset_name(tag, x86), str(wrong_abi.exception))

            record = manifest["configs"]["us-enhanced"]["executable"]
            del record["tag"]
            cs.write_json(corpus / "manifest.json", manifest)
            self.assertEqual(sp.validate_corpus(corpus, arm, ["field"]), manifest)

            record["tag"] = "v2026.11.0"
            cs.write_json(corpus / "manifest.json", manifest)
            with self.assertRaises(cs.CorpusError) as wrong_tag:
                sp.validate_corpus(corpus, arm, ["field"])
            self.assertIn(f"{corpus}: us-enhanced", str(wrong_tag.exception))
            self.assertIn(sp.asset_name(tag, arm), str(wrong_tag.exception))

    @contextlib.contextmanager
    def card_replays(self, outcomes):
        output = io.StringIO()
        with (TemporaryDirectory() as t, contextlib.redirect_stdout(output),
              patch.object(sp.subprocess, "run", side_effect=AssertionError("unexpected subprocess")),
              patch.object(sp, "Platform"), patch.object(sp, "external_runner"), patch.object(sp, "wine_runner"),
              patch.object(cs, "ReleaseCache"), patch.object(sp, "wine_session")):
            root = Path(t)
            fixtures = {region: {"image": str(put(root / f"{region}.mcd", b"a" * (128 * 1024))),
                                 "pad": str(put(root / f"{region}.pad")), "field": 12, "quit_at": 30}
                        for region in ("us", "jp")}
            played = []

            def play(name, out, disc, end, env):
                played.append(name)
                outcome = outcomes.get(name)
                if isinstance(outcome, Exception):
                    raise outcome
                if outcome == "changed":
                    put(out / "cards" / "card1.mcd", b"b" * (128 * 1024))
                elif outcome == "missing":
                    (out / "cards" / "card1.mcd").unlink()
                field = 490 if outcome == "missed" else 12
                put(out / env["XG_SWEEP_LOG"], f"F 1 0 {field} 0\n")
                return 9 if outcome == "exit" else 0

            configs = {"windows-x64": ("us-original", "us-enhanced"),
                       "freebsd-amd64": ("us-original", "us-enhanced", "jp-original", "jp-enhanced"),
                       "android-arm64": ("jp-original",), "android-x86_64": ("us-enhanced",)}
            runtimes, expected = {}, []
            for target, keys in configs.items():
                builds = {}
                for key in keys:
                    name = f"{target}/{key}"
                    expected.append(name)
                    builds[key] = cs.Build(*key.split("-"), root / target, None, runner=functools.partial(play, name))
                runtimes[target] = (None, root / target, builds)
            replay = functools.partial(sp.replay_memory_cards, runtimes, fixtures, root / "work", root / "discs")
            yield SimpleNamespace(root=root, fixtures=fixtures, runtimes=runtimes, replay=replay,
                                  played=played, expected=expected, output=output)

    def test_memory_card_counts(self):
        with self.card_replays({}) as batch:
            self.assertEqual(batch.replay(), {"windows-x64": 2, "freebsd-amd64": 4,
                                              "android-arm64": 1, "android-x86_64": 1})
            self.assertEqual(batch.played, batch.expected)

    def test_memory_card_failed_results(self):
        failures = {"windows-x64/us-original": "exit", "freebsd-amd64/us-original": "missing",
                    "freebsd-amd64/us-enhanced": "changed", "freebsd-amd64/jp-original": "missed",
                    "android-arm64/jp-original": cs.CorpusError("run failed")}
        with self.card_replays(failures) as batch:
            with self.assertRaises(cs.CorpusError) as caught:
                batch.replay()
            self.assertEqual(batch.played, batch.expected)
            self.assertEqual(str(caught.exception), "memory card replay failed on " + ", ".join(failures))
            lines = [line for line in batch.output.getvalue().splitlines() if line.startswith("FAIL  ")]
            reasons = ("exit 9", "card1.mcd", "card changed", "did not reach field 12", "run failed")
            for name, reason, line in zip(failures, reasons, lines, strict=True):
                self.assertIn(f"FAIL  {name}: ", line)
                self.assertIn(reason, line)

    def test_memory_card_bad_fixtures(self):
        for problem in ("size", "field"):
            with self.subTest(problem=problem), self.card_replays({}) as batch:
                fixture = batch.fixtures["us"]
                image = Path(fixture["image"])
                if problem == "size":
                    put(image, b"short")
                else:
                    fixture["field"] = 490
                with self.assertRaises(cs.CorpusError) as caught:
                    batch.replay()
                self.assertEqual(str(caught.exception),
                                 f"{image.resolve()}: need a raw card that continues past the title screen")
                self.assertEqual(batch.played, [])

    def card_errors(self):
        return (cs.CorpusError("runner refused the card"), OSError("runner unavailable"),
                subprocess.TimeoutExpired(["runner"], 3))

    def test_memory_card_play_exceptions(self):
        name = "freebsd-amd64/us-enhanced"
        for error in self.card_errors():
            with self.subTest(error=error), self.card_replays({name: error}) as batch:
                with self.assertRaises(cs.CorpusError) as caught:
                    batch.replay()
                self.assertEqual(batch.played, batch.expected)
                self.assertEqual(str(caught.exception), f"memory card replay failed on {name}")
                self.assertIn(f"FAIL  {name}: {error}", batch.output.getvalue())

    def test_memory_card_programming_error_escapes(self):
        with self.card_replays({"freebsd-amd64/us-enhanced": TypeError("bad argument")}) as batch:
            with self.assertRaisesRegex(TypeError, "bad argument"):
                batch.replay()

    def test_gate_memory_card_play_exceptions(self):
        name = "freebsd-amd64/us-enhanced"
        for error in self.card_errors():
            with self.subTest(error=error), self.card_replays({name: error}) as batch:
                root = batch.root
                (root / "assets").mkdir()
                config = {target: {"backend": "command", "command": ["runner"]} for target in sp.TARGETS}
                config["memory_cards"] = batch.fixtures
                runners = put(root / "runners.json", json.dumps(config))
                argv = [sp.__file__, self.CURRENT, "--full", "--work", str(root / "work"), "--archive", str(root / "archive"),
                        "--linux-corpora", str(root / "linux"), "--assets-from", str(root / "assets"),
                        "--runners", str(runners), "--discs", str(root / "discs")]
                current = {"release": self.CURRENT, "canonical": True, "gate": {"passed": True}, "configs": {}}
                targets = [batch.runtimes[target] for target in sp.TARGETS]
                with (patch.object(sys, "argv", argv), patch.object(cs, "read_manifest", return_value=current),
                      patch.object(cs, "require_release_history"), patch.object(cs, "corpora", return_value=[]),
                      patch.object(sp, "check_asset"), patch.object(sp, "run_target", side_effect=targets),
                      patch.object(sp, "replay_matrix", return_value={}) as matrix,
                      contextlib.redirect_stderr(batch.output)):
                    self.assertEqual(sp.main(), 1)
                matrix.assert_called_once()
                self.assertEqual(batch.played, batch.expected)
                self.assertIn(f"FAIL  {name}: {error}", batch.output.getvalue())
                self.assertIn(f"state-platform: FAIL: memory card replay failed on {name}", batch.output.getvalue())

    def test_current_matrix_checks_each_platform_and_shared_region(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            candidate = "v2026.12.0"
            configs = {"us-original": ("aa" * 16, ["field"]), "jp-enhanced": ("aa" * 16, ["battle"])}
            linux = write_corpus(root / "linux", candidate, configs)
            windows = write_corpus(root / "win", candidate, {"us-original": configs["us-original"]})
            builds = {c: cs.Build(*c.split("-"), Path("linux"), None) for c in configs}
            win = {"us-original": cs.Build("us", "original", Path("wine"), None)}
            platform = SimpleNamespace(jobs=1, relocation_preload=None)
            with patch.object(cs, "check_load", return_value=cs.Loaded(True, [], [])) as check:
                result = sp.replay_matrix(candidate, {
                    "linux-x86_64": (None, linux, builds), "windows-x64": (platform, windows, win),
                }, root / "runs", None)
            self.assertEqual(result["windows-x64 to linux-x86_64"]["current"], 1)
            self.assertEqual(result["linux-x86_64 to windows-x64"]["current"], 1)
            self.assertEqual({c.args[0].exe.name for c in check.call_args_list}, {"linux", "wine"})

            failed = cs.Loaded(False, ["different continuation"], [])
            passed = cs.Loaded(True, [], [])
            with patch.object(cs, "check_load", side_effect=[failed, passed]) as check:
                with self.assertRaisesRegex(cs.CorpusError, "1 platform comparisons failed"):
                    sp.replay_matrix(candidate, {
                        "linux-x86_64": (None, linux, builds), "windows-x64": (platform, windows, win),
                    }, root / "failed", None)
            self.assertEqual(check.call_count, 2)
            report = json.loads((root / "failed" / "matrix-failures.json").read_text())
            self.assertTrue(report["windows-x64 to linux-x86_64"]["failures"])
            self.assertEqual(report["windows-x64 to linux-x86_64"]["current_problems"],
                             {"us-original/field": ["different continuation"]})
            self.assertEqual(report["linux-x86_64 to windows-x64"]["current"], 1)

    def test_wine_replays_its_own_slots_relocated_without_changing_other_readers(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            target, tag = "windows-x64", "v2026.12.0"
            exe, helper = put(root / "xenogears.exe"), put(root / "hold.so")
            cfg = {"backend": "wine", "command": ["wine"], "prefix": str(root / "prefix"),
                   "relocation_preload": str(helper)}
            cases = {"us-" + engine: ("aa" * 16, ["field"]) for engine in BOTH}
            corpus = write_corpus(root, tag, cases)
            # make_case records the image ID separately from the slot's build ID on Wine.
            manifest = cs.read_manifest(corpus)
            for rec in manifest["cases"]:
                rec["image_id"] = "bb" * 16
            cs.write_json(corpus / "manifest.json", manifest)
            readers = {f"us-{e}": cs.Build("us", e, exe, None, runner=sr.wine_runner(exe, cfg), both=True)
                       for e in BOTH}
            with patch.object(sp.shutil, "which", return_value="wine"):
                platform = sp.Platform(target, cfg, root)
            runs = []

            def game(command, env, cwd, stdout, **_):
                runs.append((command, env["XG_ENGINE"]))
                stdout.write(f"state: schema 0123 (game.xgschema, image {'bb' * 16}, load bias 1000)\n")
                if env["XG_ENGINE"] == "enhanced":
                    stdout.write("state: converting x in 3 ms: 2 encode and 1 decode warnings\n"
                                 "state:   decode 1 pointer to nothing known (not carried)\n"
                                 "state: 1 values not carried\n")
                stdout.write(CheckLoadTest.LOADED)
                put(cwd / "invariants.log", "v 1001 m 1 gs 1\nv 1002 m 1 gs 2\n")
                put(cwd / "sweep.log", "F 1001 0\n")
                return subprocess.CompletedProcess(command, 0)

            with (patch.object(cs.subprocess, "run", side_effect=game),
                  patch.object(cs, "image_id", return_value="bb" * 16)):
                totals = sp.replay_matrix(tag, {target: (platform, corpus, readers)}, root / "runs", None)
                readers["us-original"].play(root / "ordinary", Path("disc.cue"), 10, {})
            pair = totals["windows-x64 to windows-x64"]
            self.assertEqual(pair["current"], 2)
            self.assertTrue(pair["relocated"])
            self.assertEqual(pair["failures"], [])
            self.assertEqual(pair["current_notes"], {"us-enhanced/field": [
                "1 decode warning", "decode 1 pointer to nothing known (not carried)", "1 value not carried"]})
            self.assertEqual([e for _, e in runs], [*BOTH, "original"])
            for command, _ in runs[:2]:
                self.assertEqual(command[-6:-2], ["env", f"LD_PRELOAD={helper}", "XG_HOLD=140000000:100000", "wine"])
            self.assertNotIn(f"LD_PRELOAD={helper}", runs[-1][0])

    def test_configured_wine_relocation_needs_its_helper(self):
        with TemporaryDirectory() as t, patch.object(sp.shutil, "which", return_value="wine"):
            root = Path(t)
            cfg = {"backend": "wine", "command": ["wine"], "prefix": str(root / "prefix")}
            self.assertIsNone(sp.Platform("windows-x64", cfg, root).relocation_preload)
            with self.assertRaisesRegex(cs.CorpusError, "relocation_preload"):
                sp.Platform("windows-x64", dict(cfg, relocation_preload=str(root / "missing.so")), root)

    def test_draft_digest_must_match_the_tested_artifact(self):
        manifest = {"draft.apk": "sha256:" + "aa" * 32}
        sp.check_draft_asset(manifest, "draft.apk", "aa" * 32)
        with self.assertRaisesRegex(cs.CorpusError, "does not match the draft"):
            sp.check_draft_asset(manifest, "draft.apk", "bb" * 32)

    def test_replaced_draft_gets_a_new_corpus_and_preserves_the_prior_one(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            tag = "v2026.12.0"
            target = "windows-x64"
            configs = {"us-original": ("aa" * 16, ["field"])}
            prior = write_corpus(root / target, tag, configs)
            original = cs.read_manifest(prior)
            original["configs"]["us-original"]["executable"]["sha256"] = "bb" * 32
            cs.write_json(prior / "manifest.json", original)
            build = cs.Build("us", "original", Path("wine"), None)
            platform = type("Windows", (), {"target": target})()

            def capture(_platform, _tag, _asset, corpus, _cases, _discs):
                corpus.mkdir()
                manifest = cs.read_manifest(prior)
                manifest["configs"]["us-original"]["executable"]["sha256"] = "cc" * 32
                return [build], manifest

            args = (platform, tag, Path("windows.zip"), root, [], root / "runs", None, None)
            with (patch.object(sp, "check_asset", return_value="cc" * 32),
                  patch.object(sp, "validate_corpus", side_effect=lambda path, *_: cs.read_manifest(path)),
                  patch.object(sp, "capture", side_effect=capture) as make):
                with self.assertRaisesRegex(cs.CorpusError, "archived artifact differs"):
                    sp.run_target(*args)
                _, candidate, _ = sp.run_target(*args, replace_draft=True)
                make.assert_called_once()
            sp.file_corpus(candidate, prior, cs.read_manifest(candidate))
            self.assertNotEqual(cs.read_manifest(prior), original)
            backup, = prior.parent.glob(".superseded-*/corpus")
            self.assertEqual(cs.read_manifest(backup), original)

    def test_runtime_history_needs_both_directions(self):
        outcome = state_compat.Result(Path("corpus"), loads=[{"ok": True, "direction": "forward"}])
        with self.assertRaisesRegex(cs.CorpusError, "both directions"):
            sp.require_result(outcome)

    def test_runtime_history_uncovered_policy(self):
        for allowed_uncovered in (False, True):
            with self.subTest(allowed_uncovered=allowed_uncovered):
                outcome = state_compat.Result(
                    Path("corpus"),
                    earlier=["prior"],
                    loads=[{"ok": True, "direction": "forward"}, {"ok": True, "direction": "backward"}],
                    uncovered=["jp-original: no new build of it (forward and backward not run)"],
                )
                if allowed_uncovered:
                    stdout = io.StringIO()
                    with contextlib.redirect_stdout(stdout):
                        sp.require_result(outcome, allowed_uncovered=True)
                    self.assertEqual(stdout.getvalue(), "state-compat: 1 earlier canonical release (prior): "
                                     "1 forward and 1 backward loads, all pass (0 s)\n")
                    self.assertEqual(outcome.errors, [])
                else:
                    with self.assertRaisesRegex(cs.CorpusError, r"FAILED: .*jp-original"):
                        sp.require_result(outcome)


STATE_KEY_BYTES = bytes(range(32))
KEY_CASES = ("file", "absent", "none", "missing")


def state_key_options(out: Path, case: str) -> dict:
    # Even when unrequested, a sibling of states/ must not travel with the case.
    key = put(out / "state.key", STATE_KEY_BYTES)
    if case == "absent":
        return {}
    if case == "none":
        return {"XG_STATE_KEY": "none"}
    return {"XG_STATE_KEY": str(out / "missing.key" if case == "missing" else key)}


def state_key_uploads(files: dict[str, bytes]) -> list[str]:
    # Catch a stray copy under another name without including file contents in assertion failures.
    return [path for path, data in files.items() if Path(path).name == "state.key" or data == STATE_KEY_BYTES]


class PlatformPackagesTest(TestCase):
    """What the platform gate takes out of a desktop package: one executable with both engines and each engine's
    schema (a release's), or an executable per engine (the releases before it, whose packages the gate still
    reads); and that a run in the one executable names its engine, whatever the runner."""
    TAG = "v2099.01.0"
    ONE = ("xenogears", "xenogears.xgschema", "xenogears-enhanced.xgschema")
    TWO = (*ONE, "xenogears-enhanced")

    @staticmethod
    def platform(target: str, work: Path) -> sp.Platform:
        return sp.Platform(target, {"backend": "command", "command": ["true"]}, work)

    def windows(self, root: Path, names: tuple, extra_members: tuple[tuple[str, bytes], ...] = ()) -> Path:
        path = root / sp.asset_name(self.TAG, "windows-x64")
        with zipfile.ZipFile(path, "w") as archive:
            for name in ("SDL3.dll", "release.txt", *names):
                name += "" if "." in name else ".exe"
                archive.writestr(f"{path.name.removesuffix('.zip')}/{name}",
                                 schema_of("us") if name.endswith(".xgschema") else f"MZ {name}")
            for name, data in extra_members:
                archive.writestr(name, data)
        return path

    def freebsd(self, root: Path, names: tuple, extra_members: tuple[tuple[str, bytes], ...] = ()) -> Path:
        path = root / sp.asset_name(self.TAG, "freebsd-amd64")
        with tarfile.open(path, "w") as package:
            for region in ("us", "jp"):
                for name in names:
                    data = (schema_of(region) if name.endswith(".xgschema") else f"\x7fELF {region} {name}").encode()
                    info = tarfile.TarInfo(f"/usr/local/libexec/xenogears-pc/{region}/{name}")
                    info.size = len(data)
                    package.addfile(info, io.BytesIO(data))
            for name, data in extra_members:
                info = tarfile.TarInfo(name)
                info.size = len(data)
                package.addfile(info, io.BytesIO(data))
        return path

    @staticmethod
    def path_members(root: Path, prefix: str) -> tuple[tuple[str, bytes], ...]:
        return ((f"{prefix}/../parent-member.txt", b"parent-relative fixture payload"),
                (str(root / "absolute-member.txt"), b"absolute fixture payload"))

    def assert_path_members_absent(self, root: Path, artifact: Path, members: tuple[tuple[str, bytes], ...]):
        artifact.unlink()  # The input archive itself holds both payloads.
        for name, payload in members:
            member = Path(name)
            if member.is_absolute():
                self.assertFalse(member.exists())
            for path in root.rglob("*"):
                self.assertNotEqual(path.name, member.name, str(path))
                if path.is_file():
                    self.assertNotIn(payload, path.read_bytes(), str(path))

    @staticmethod
    def read(builds: list) -> list[tuple]:
        return [(b.config, b.exe.name, b.schema.name, b.both, b.source["executable"].get("engines")) for b in builds]

    def test_windows_zip_with_one_executable(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            platform = self.platform("windows-x64", root / "work")
            builds = platform.builds(self.TAG, self.windows(root, self.ONE), "d" * 64)
            self.assertEqual(self.read(builds), [
                ("us-original", "xenogears.exe", "xenogears.xgschema", True, BOTH),
                ("us-enhanced", "xenogears.exe", "xenogears-enhanced.xgschema", True, BOTH)])
            self.assertFalse((builds[0].exe.parent / "xenogears-enhanced.exe").exists())
            for b in builds:  # (the runner here: a command handed the case as JSON)
                self.assertEqual(b.play(root / "run" / b.engine, Path("disc.cue"), 10, {"XG_PAD_SCRIPT": "pad"}), 0)
                case = json.loads((root / "run" / b.engine / "runtime.json").read_text())
                self.assertEqual((case["executable"], case["engine"], case["env"]),
                                 (str(b.exe), b.engine, {"XG_PAD_SCRIPT": "pad", "XG_ENGINE": b.engine}))

    def test_windows_zip_of_a_release_with_two_executables(self):
        with TemporaryDirectory() as t:
            temp = Path(t).resolve()
            root = temp / "fixture"
            root.mkdir()
            stem = sp.asset_name(self.TAG, "windows-x64").removesuffix(".zip")
            members = self.path_members(temp, stem)
            artifact = self.windows(root, self.TWO, members)
            platform = self.platform("windows-x64", root / "work")
            builds = platform.builds(self.TAG, artifact, "d" * 64)
            self.assertEqual(self.read(builds), [
                ("us-original", "xenogears.exe", "xenogears.xgschema", False, None),
                ("us-enhanced", "xenogears-enhanced.exe", "xenogears-enhanced.xgschema", False, None)])
            for b in builds:
                b.play(root / "run" / b.engine, Path("disc.cue"), 10, {"XG_PAD_SCRIPT": "pad"})
                case = json.loads((root / "run" / b.engine / "runtime.json").read_text())
                self.assertEqual((case["executable"], case["env"]), (str(b.exe), {"XG_PAD_SCRIPT": "pad"}))
            self.assert_path_members_absent(temp, artifact, members)

    def test_a_package_without_the_enhanced_engine_is_refused(self):
        own, other = "xenogears.xgschema", "xenogears-enhanced.xgschema"
        for names, missing in ((("xenogears", own), other), (("xenogears", "xenogears-enhanced", own), other),
                               (("xenogears-enhanced", own, other), "xenogears.exe")):
            with self.subTest(names=names), TemporaryDirectory() as t:
                root = Path(t)
                with self.assertRaisesRegex(cs.CorpusError, rf"windows-x64\.zip: no {missing}$"):
                    self.platform("windows-x64", root / "work").builds(self.TAG, self.windows(root, names), "d" * 64)

    @skipUnless(shutil.which("bsdtar"), "the gate reads a FreeBSD package with bsdtar")
    def test_freebsd_package_with_one_executable_per_region(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            platform = self.platform("freebsd-amd64", root / "work")
            builds = platform.builds(self.TAG, self.freebsd(root, self.ONE), "d" * 64)
            self.assertEqual(self.read(builds), [
                (f"{region}-{engine}", "xenogears", f"{cs.ENGINES[engine]}.xgschema", True, BOTH)
                for region in ("us", "jp") for engine in BOTH])
            self.assertEqual([b.exe.read_text() for b in builds],
                             [f"\x7fELF {region} xenogears" for region in ("us", "us", "jp", "jp")])
            self.assertTrue(all(os.access(b.exe, os.X_OK) for b in builds))
            self.assertEqual([b.engine_env() for b in builds], [{"XG_ENGINE": engine} for engine in BOTH] * 2)

    @skipUnless(shutil.which("bsdtar"), "the gate reads a FreeBSD package with bsdtar")
    def test_freebsd_package_of_a_release_with_two_executables(self):
        with TemporaryDirectory() as t:
            temp = Path(t).resolve()
            root = temp / "fixture"
            root.mkdir()
            members = self.path_members(temp, "/usr/local/libexec/xenogears-pc/us")
            artifact = self.freebsd(root, self.TWO, members)
            platform = self.platform("freebsd-amd64", root / "work")
            builds = platform.builds(self.TAG, artifact, "d" * 64)
            self.assertEqual(self.read(builds), [
                (f"{region}-{engine}", cs.ENGINES[engine], f"{cs.ENGINES[engine]}.xgschema", False, None)
                for region in ("us", "jp") for engine in BOTH])
            self.assertTrue(all(os.access(b.exe, os.X_OK) for b in builds))
            self.assertEqual([b.engine_env() for b in builds], [{}] * 4)
            self.assert_path_members_absent(temp, artifact, members)
            lacking = self.freebsd(root, ("xenogears", "xenogears.xgschema"))
            with self.assertRaisesRegex(cs.CorpusError, "/xenogears-pc/us/: no xenogears-enhanced.xgschema"):
                self.platform("freebsd-amd64", root / "other").builds(self.TAG, lacking, "e" * 64)

    def test_wine_gets_the_engine_in_its_environment(self):
        seen = []

        def wine(command, env, **_):
            self.assertIn("err+winediag", env["WINEDEBUG"])
            self.assertIn("err+win", env["WINEDEBUG"])
            seen.append((command[-3:-1], env.get("XG_ENGINE"), env["WINEPREFIX"]))
            return subprocess.CompletedProcess(command, 0)

        with TemporaryDirectory() as t, patch.object(cs.subprocess, "run", side_effect=wine):
            exe = Path(t) / "xenogears.exe"
            runner = sr.wine_runner(exe, {"prefix": str(Path(t) / "prefix"), "command": ["wine"]})
            run = (Path(t) / "run", Path("disc.cue"), 10, {})
            for engine in BOTH:
                cs.Build("us", engine, exe, None, runner=runner, both=True).play(*run)
            cs.Build("us", "original", exe, None, runner=runner).play(*run)
            prefix = str((Path(t) / "prefix").resolve())
        self.assertEqual(seen, [(["wine", str(exe)], engine, prefix) for engine in (*BOTH, None)])

    def test_windows_guest_state_key(self):
        for case in KEY_CASES:
            with self.subTest(case=case), TemporaryDirectory() as t:
                out = Path(t) / "run"
                env = {"XG_STATE_DIR": str(out / "states"), "XG_PAD_SCRIPT": str(put(out / "pad.txt")),
                       "XG_DISC2": "/host/disc2.cue", **state_key_options(out, case)}
                inputs, scripts = [], []

                def powershell(script, **kwargs):
                    scripts.append(script)
                    return SimpleNamespace(stderr="", returncode=0)

                def transfer(source, dest):
                    if Path(source).name == "inputs.tar":
                        job = PureWindowsPath(dest.removeprefix("guest:")).parent
                        inputs.append((job, Path(source).read_bytes()))
                    else:
                        self.assertEqual(Path(dest).name, "outputs.tar")
                        with tarfile.open(dest, "w") as archive:
                            for name in ("states", "cards"):
                                archive.add(out / name, arcname=name)

                guest = object.__new__(sr.Windows)
                guest.root, guest.discs = PureWindowsPath("C:/work"), PureWindowsPath("D:/discs")
                guest.host, guest.vulkan_driver, guest.transfer = "guest", None, transfer
                guest.install = lambda *_: guest.root / "installed"
                guest.powershell = powershell
                args = (Path("game.zip"), "a" * 64, Path("game.exe"), out, Path("disc1.cue"), 10, env)
                if case == "missing":
                    with self.assertRaises(cs.CorpusError):
                        guest.play(*args)
                    self.assertEqual(len(inputs), 0)
                    continue
                self.assertEqual(guest.play(*args), 0)
                ((job, data),) = inputs
                self.assertEqual(job.parent, guest.root)
                self.assertIn(f"Remove-Item -Recurse -Force -LiteralPath {guest.literal(job)}", scripts)
                with tarfile.open(fileobj=io.BytesIO(data)) as archive:
                    files = {m.name: archive.extractfile(m).read() for m in archive if m.isfile()}
                options = json.loads(files["case.json"])["env"]
                self.assertNotIn(str(out / "state.key"), options.values())
                self.assertEqual(state_key_uploads(files), ["state.key"] if case == "file" else [])
                if case == "file":
                    self.assertTrue(files["state.key"] == STATE_KEY_BYTES)
                    self.assertEqual(options["XG_STATE_KEY"], str(job / "state.key"))
                elif case == "none":
                    self.assertEqual(options["XG_STATE_KEY"], "none")
                else:
                    self.assertNotIn("XG_STATE_KEY", options)

    @staticmethod
    def freebsd_guest():
        empty = io.BytesIO()
        tarfile.open(fileobj=empty, mode="w").close()
        sent, files = [], {}

        def ssh(*command, data=None, check=True, timeout=120):
            sent.append(command)
            if command[:2] == ("sh", "-c"):
                files[command[4]] = data
            out = {"mktemp": b"/guest/work/case.1\n", "tar": empty.getvalue()}.get(command[0], b"")
            return SimpleNamespace(stdout=out, stderr=b"", returncode=1 if command[0] in ("sha256", "cat") else 0)

        guest = object.__new__(sr.FreeBSD)
        guest.root, guest.discs, guest.ssh = Path("/guest/work"), Path("/guest/discs"), ssh
        guest.launcher = ["xvfb-run", "-a"]
        return guest, sent, files

    def test_freebsd_guest_state_key(self):
        for case in KEY_CASES:
            with self.subTest(case=case), TemporaryDirectory() as t:
                root = Path(t)
                out = root / "run"
                guest, sent, files = self.freebsd_guest()
                env = {"XG_STATE_DIR": str(out / "states"), "XG_PAD_SCRIPT": str(put(out / "pad.txt")),
                       "XG_DISC2": "/host/jp2/disc2.cue", **state_key_options(out, case)}
                args = (put(root / "game"), put(root / "game.xgschema"), out, Path("/host/jp1/disc1.cue"), 10, env)
                if case == "missing":
                    with self.assertRaises(cs.CorpusError):
                        guest.play(*args)
                    self.assertFalse(any(c[0] == "timeout" for c in sent))
                    continue
                self.assertEqual(guest.play(*args), 0)
                (game,) = [c for c in sent if c[0] == "timeout"]
                dest = "/guest/work/case.1/state.key"
                self.assertIn(("rm", "-rf", "/guest/work/case.1"), sent)
                self.assertNotIn(str(out / "state.key"), " ".join(game))
                keys = [arg for arg in game if arg.startswith("XG_STATE_KEY=")]
                self.assertEqual(state_key_uploads(files), [dest] if case == "file" else [])
                if case == "file":
                    self.assertTrue(files[dest] == STATE_KEY_BYTES)
                    self.assertEqual(keys, [f"XG_STATE_KEY={dest}"])
                    upload = next(i for i, cmd in enumerate(sent) if cmd[-1] == dest and cmd[0] == "sh")
                    self.assertIn(("chmod", "600", dest), sent[upload + 1:sent.index(game)])
                else:
                    self.assertEqual(keys, ["XG_STATE_KEY=none"] if case == "none" else [])

    def test_the_freebsd_guest_gets_the_engine_and_its_schema_beside_the_one_executable(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            exe = put(root / "jp/xenogears", b"\x7fELF jp both")
            schemas = {engine: put(root / "jp" / f"{name}.xgschema", schema_of("jp"))
                       for engine, name in cs.ENGINES.items()}
            pad = put(root / "pad.txt", "0 0000\n")
            guest, sent, _ = self.freebsd_guest()
            folder = f"/guest/work/{cs.sha256(exe)}"
            for engine in BOTH:
                sent.clear()
                build = cs.Build("jp", engine, exe, schemas[engine], both=True,
                                 runner=functools.partial(guest.play, exe, schemas[engine]))
                env = {"XG_STATE_DIR": str(root / "run" / engine / "states"), "XG_PAD_SCRIPT": str(pad),
                       "XG_DISC2": "/host/jp2/disc2.cue"}
                self.assertEqual(build.play(root / "run" / engine, Path("/host/jp1/disc1.cue"), 10, env), 0)
                uploads = [c[4] for c in sent if c[:2] == ("sh", "-c") and c[4].startswith(folder)]
                self.assertEqual(uploads, [f"{folder}/xenogears", f"{folder}/{cs.ENGINES[engine]}.xgschema"])
                (game,) = [c for c in sent if c[0] == "timeout"]
                self.assertIn(f"XG_ENGINE={engine}", game)
                self.assertEqual(game[-2:], (f"{folder}/xenogears", "/guest/discs/jp1/disc1.cue"))


class AndroidRunnerTest(TestCase):
    """The Android runner sets the app up as a release build allows (xg-89ft.61): the run's options, region and
    discs in xenogears.env in the app's own files folder, a start with no extras, the folder picker closed."""

    PICKER = "com.google.android.documentsui/com.android.documentsui.picker.PickActivity"
    LOG = ("loader: XG_DISC set\nloader: options from /storage/emulated/0/Android/data/io.github.etheraura.xgport/"
           "files/xenogears.env\nloader: libxenogears-enhanced-us.so at 0x200001000000\n"
           "quit at: vblank 10 (XG_QUIT_AT)\nloader: the game returned 0\n")

    def device(self, root: Path, log: str, *, pushed: dict | None = None):
        sent, envs, state = [], [], {"files": False, "picker": False}
        top = "  topResumedActivity=ActivityRecord{1a2b u0 %s t9}"

        def adb(*args, check=True, timeout=120):
            sent.append(args)
            if args[0] == "push" and pushed is not None and not Path(args[1]).is_dir():
                pushed[args[2]] = Path(args[1]).read_bytes()
            if args[0] == "push" and args[2].endswith("/xenogears.env"):
                envs.append(Path(args[1]).read_text())
            if args[0] != "shell":
                return ""
            command = args[1]
            if command.startswith("am start"):
                state["picker"] = True
                return "Starting: Intent { cmp=io.github.etheraura.xgport/.XgActivity }\nStatus: ok\n"
            if command == "input keyevent KEYCODE_BACK":
                state["picker"], state["files"] = False, True  # the game starts: SDL makes the folder
                return ""
            if "topResumedActivity" in command:
                return top % (self.PICKER if state["picker"] else f"{sr.ANDROID_PACKAGE}/.XgActivity")
            if command.startswith("stat -c %u:%g"):
                return "10123:1078\n" if state["files"] else "stat: No such file or directory\n"
            if command.startswith("dumpsys package"):
                return "    userId=10123\n    primaryCpuAbi=x86_64\n"
            if command.startswith("pidof"):
                return "4242\n"
            return ""

        def logcat(*args, check=True, timeout=120):
            return log if args[0] == "logcat" else adb(*args, check=check, timeout=timeout)

        android = object.__new__(sr.Android)
        android.abi, android.command, android.timeout = "x86_64", ["adb", "-s", "emulator-5600"], 5
        android.installed, android.discs = None, set()
        android.root = f"/data/user/0/{sr.ANDROID_PACKAGE}/files/xg-state-gate"
        android.adb = logcat
        for disc in ("us1", "us2"):
            put(root / disc / "disc.bin")
            put(root / disc / "disc.cue", 'FILE "disc.bin" BINARY\n  TRACK 01 MODE2/2352\n')
        env = {"XG_STATE_DIR": str(root / "run" / "states"), "XG_PAD_SCRIPT": str(put(root / "pad.txt", "0 0000\n")),
               "XG_DISC2": str(root / "us2" / "disc.cue"), "XG_FIELD": "13"}
        return android, sent, envs, env

    def test_android_guest_state_key(self):
        for case in KEY_CASES:
            with self.subTest(case=case), TemporaryDirectory() as t:
                root = Path(t)
                out = root / "run"
                pushed = {}
                android, sent, envs, env = self.device(root, self.LOG, pushed=pushed)
                env.update(state_key_options(out, case))
                # Cached discs do not trigger a second chown and restorecon.
                android.discs = {root / name / "disc.cue" for name in ("us1", "us2")}
                args = (put(root / "app.apk"), "us", "enhanced", out, root / "us1/disc.cue", 10, env)
                if case == "missing":
                    with self.assertRaises(cs.CorpusError):
                        android.play(*args)
                    self.assertFalse(envs)
                    continue
                self.assertEqual(android.play(*args), 0)
                (text,) = envs
                self.assertNotIn(str(out / "state.key"), text)
                options = dict(line.split("=", 1) for line in text.splitlines())
                raw = Path(options["XG_STATE_DIR"]).parent
                self.assertEqual(raw.parent, Path(android.root))
                self.assertIn(("shell", f"rm -rf {raw} {sr.ANDROID_FILES}/xenogears.env"), sent)
                dest = str(raw / "state.key")
                self.assertEqual(state_key_uploads(pushed), [dest] if case == "file" else [])
                if case == "file":
                    self.assertTrue(pushed[dest] == STATE_KEY_BYTES)
                    self.assertEqual(options["XG_STATE_KEY"], dest)
                    upload = sent.index(("push", str((out / "state.key").resolve()), dest))
                    launch = sent.index(("shell", f"am start -W -n {sr.ANDROID_ACTIVITY}"), upload)
                    setup = sent[upload + 1:launch]
                    self.assertIn(("shell", f"chmod 600 {dest}"), setup)
                    self.assertIn(("shell", f"chown -R 10123:10123 {android.root}"), setup)
                    self.assertIn(("shell", f"restorecon -RF {android.root}"), setup)
                elif case == "none":
                    self.assertEqual(options["XG_STATE_KEY"], "none")
                else:
                    self.assertNotIn("XG_STATE_KEY", options)

    def test_options_in_the_apps_own_folder_and_no_extras(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            android, sent, envs, env = self.device(root, self.LOG)
            code = android.play(put(root / "app.apk"), "us", "enhanced", root / "run", root / "us1" / "disc.cue", 10, env)
            self.assertEqual(code, 0)
            starts = [c[1] for c in sent if c[0] == "shell" and c[1].startswith("am start")]
            self.assertEqual(starts, [f"am start -W -n {sr.ANDROID_ACTIVITY}"] * 2)  # the folder made, then the run
            self.assertEqual(len(envs), 1)
            lines = dict(line.split("=", 1) for line in envs[0].splitlines())
            guest = f"{android.root}/discs"
            self.assertEqual({k: lines[k] for k in ("XG_ENGINE", "XG_REGION", "XG_DISC", "XG_DISC2", "XG_QUIT_AT",
                                                    "XG_FIELD", "XG_SETTINGS")},
                             {"XG_ENGINE": "enhanced", "XG_REGION": "us", "XG_DISC": f"{guest}/us1/disc.cue",
                              "XG_DISC2": f"{guest}/us2/disc.cue", "XG_QUIT_AT": "10", "XG_FIELD": "13",
                              "XG_SETTINGS": "none"})
            env_file = f"{sr.ANDROID_FILES}/xenogears.env"
            shells = [c[1] for c in sent if c[0] == "shell"]
            # The app's own: the folder's owner and SELinux context (Android 13 denies the app a pushed file).
            self.assertIn(sr.asc.adopt_command(sr.ANDROID_FILES, env_file), shells)
            self.assertTrue(any(s.startswith("rm -rf ") and s.endswith(env_file) for s in shells))
            # Back went to the picker only: as many presses as starts, each while the picker was in front.
            self.assertEqual(shells.count("input keyevent KEYCODE_BACK"), 2)

    def test_options_not_read(self):
        unread = "\n".join(line for line in self.LOG.splitlines() if "options from" not in line)
        self.assertTrue(sr.unread_options(unread))
        self.assertFalse(sr.unread_options(self.LOG))
        self.assertFalse(sr.unread_options(""))
        with TemporaryDirectory() as t:
            root = Path(t)
            android, _, _, env = self.device(root, unread)
            with self.assertRaisesRegex(cs.CorpusError, "did not read .*xenogears.env"):
                android.play(put(root / "app.apk"), "us", "enhanced", root / "run", root / "us1" / "disc.cue", 10, env)

    def test_an_option_the_loader_refuses_is_refused_before_the_run(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            android, sent, _, env = self.device(root, self.LOG)
            env["SDL_AUDIO_DRIVER"] = "dummy"
            with self.assertRaisesRegex(cs.CorpusError, "SDL_AUDIO_DRIVER: not an option"):
                android.play(put(root / "app.apk"), "us", "enhanced", root / "run", root / "us1" / "disc.cue", 10, env)
            self.assertEqual(len([c for c in sent if c[0] == "shell" and c[1].startswith("am start")]), 1)


class GateTest(TestCase):
    def test_heap_growth_even_when_no_case_uses_the_type(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            config = "jp-enhanced"
            builds = {config: cs.Build("jp", "enhanced", root / "game", root / "new.json")}

            def schema(tid, size):
                return json.dumps({"types": {tid: {"k": "struct", "size": size}},
                                   "heap_types": {"12345678": {"name": "MenuShop", "spec": {"tid": tid}},
                                                  "12345679": {"name": "Item*", "spec": "ptrs"}}}).encode()

            for tag, size in (("v2026.12.01.0", 16), ("v2026.12.02.0", 24)):
                d = write_corpus(root, tag, {config: ("aa" * 16, ["field"])})
                next((d / config / "schemas").glob("*")).write_bytes(cs.sc.schema_file(schema("a", size)))
            with patch.object(cs, "check_load", return_value=cs.Loaded(True, [], [], "converted")):
                for size in (24, 32):
                    builds[config].schema.write_bytes(schema("b", size))
                    result = state_compat.run(root, new_builds=builds, work=root / "runs", quiet=True,
                                              directions=("forward",), only=["field"])
                    self.assertEqual(result.passed, size == 24, result.line())
                for word in (config, "MenuShop", "24", "32", "v2026.12.02.0"):
                    self.assertIn(word, result.line())

    @staticmethod
    def heap_schema(types: dict[str, int], *, rules: dict | None = None) -> bytes:
        doc = {
            "types": {f"t{i}": {"k": "struct", "size": sz} for i, sz in enumerate(types.values())},
            "heap_types": {f"{0x10000000 + i:08x}": {"name": name, "spec": {"tid": f"t{i}"}}
                           for i, name in enumerate(types)},
        }
        if rules is not None:
            doc["rules"] = rules
        return json.dumps(doc).encode()

    def test_heap_growth_catches_type_rename(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            config = "us-original"
            d = write_corpus(root, "v2026.12.01.0", {config: ("aa" * 16, ["field"])})
            old_rules = {"revision": 1, "list": []}
            next((d / config / "schemas").glob("*")).write_bytes(
                cs.sc.schema_file(self.heap_schema({"MenuShop": 24}, rules=old_rules)))
            builds = {config: cs.Build("us", "original", root / "game", root / "new.json")}
            new_rules = {"revision": 2, "list": [{"kind": "was", "rev": 2, "typename": "ShopMenu", "old": "MenuShop"}]}
            with patch.object(cs, "check_load", return_value=cs.Loaded(True, [], [], "converted")):
                builds[config].schema.write_bytes(self.heap_schema({"ShopMenu": 24}, rules=new_rules))
                ok = state_compat.run(root, new_builds=builds, work=root / "runs", quiet=True,
                                      directions=("forward",), only=["field"])
                self.assertTrue(ok.passed, ok.line())
                for new_name in ("ShopMenu", "ShopMenu[1]"):
                    builds[config].schema.write_bytes(self.heap_schema({new_name: 32}, rules=new_rules))
                    bad = state_compat.run(root, new_builds=builds, work=root / "runs", quiet=True,
                                           directions=("forward",), only=["field"])
                    self.assertFalse(bad.passed, f"{new_name}: {bad.line()}")
                    for word in (config, "MenuShop", "ShopMenu", "24", "32", "v2026.12.01.0"):
                        self.assertIn(word, bad.line())

    def test_heap_growth_catches_single_object_allocation(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            config = "us-original"
            d = write_corpus(root, "v2026.12.01.0", {config: ("aa" * 16, ["field"])})
            builds = {config: cs.Build("us", "original", root / "game", root / "new.json")}
            with patch.object(cs, "check_load", return_value=cs.Loaded(True, [], [], "converted")):
                for old_name, new_name, new_size, want_pass in (
                    ("MenuShop", "MenuShop[1]", 32, False),
                    ("MenuShop[1]", "MenuShop", 32, False),
                    ("MenuShop", "MenuShop[1]", 24, True),
                ):
                    next((d / config / "schemas").glob("*")).write_bytes(
                        cs.sc.schema_file(self.heap_schema({old_name: 24})))
                    builds[config].schema.write_bytes(self.heap_schema({new_name: new_size}))
                    result = state_compat.run(root, new_builds=builds, work=root / "runs", quiet=True,
                                              directions=("forward",), only=["field"])
                    self.assertEqual(result.passed, want_pass, f"{old_name}->{new_name} ({new_size}): {result.line()}")

    def test_heap_growth_normalizes_struct_and_union_prefixes(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            config = "us-original"
            d = write_corpus(root, "v2026.12.01.0", {config: ("aa" * 16, ["field"])})
            builds = {config: cs.Build("us", "original", root / "game", root / "new.json")}
            old_rules = {"revision": 1, "list": []}
            rename_rules = {
                "revision": 2,
                "list": [{"kind": "was", "rev": 2, "typename": "NewContext_330", "old": "MenuContext_330"}],
            }
            with patch.object(cs, "check_load", return_value=cs.Loaded(True, [], [], "converted")):
                # Cleaned-up struct/union tag (100 -> 132) must be caught.
                for old_name, new_name in (
                    ("structMenuContext_330", "MenuContext_330"),
                    ("MenuContext_330", "structMenuContext_330"),
                    ("structMenuContext_330", "MenuContext_330[1]"),
                    ("unionBattleChoice", "BattleChoice"),
                ):
                    next((d / config / "schemas").glob("*")).write_bytes(
                        cs.sc.schema_file(self.heap_schema({old_name: 100}, rules=old_rules)))
                    builds[config].schema.write_bytes(self.heap_schema({new_name: 132}, rules=old_rules))
                    res = state_compat.run(root, new_builds=builds, work=root / "runs", quiet=True,
                                           directions=("forward",), only=["field"])
                    self.assertFalse(res.passed, f"{old_name}->{new_name}: {res.line()}")
                # Rename across PC_STATE_TYPE_WAS when heap_types carry the struct prefix.
                next((d / config / "schemas").glob("*")).write_bytes(
                    cs.sc.schema_file(self.heap_schema({"structMenuContext_330": 100}, rules=old_rules)))
                for new_name in ("structNewContext_330", "NewContext_330", "NewContext_330[1]"):
                    builds[config].schema.write_bytes(self.heap_schema({new_name: 132}, rules=rename_rules))
                    res = state_compat.run(root, new_builds=builds, work=root / "runs", quiet=True,
                                           directions=("forward",), only=["field"])
                    self.assertFalse(res.passed, f"rename {new_name}: {res.line()}")
                    self.assertIn("MenuContext_330", res.line())
                    self.assertIn("NewContext_330", res.line())
                # --allow-heap-growth matches regardless of struct prefix, spaces, or [1].
                builds[config].schema.write_bytes(self.heap_schema({"structMenuContext_330": 132}, rules=old_rules))
                for allow_name in ("MenuContext_330", "structMenuContext_330", "struct MenuContext_330", "MenuContext_330[1]"):
                    res = state_compat.run(root, new_builds=builds, work=root / "runs", quiet=True,
                                           directions=("forward",), only=["field"], allow_heap_growth=(allow_name,))
                    self.assertTrue(res.passed, f"allow {allow_name!r}: {res.line()}")

    def test_heap_growth_refuses_missing_candidate_schema(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            config = "us-original"
            d = write_corpus(root, "v2026.12.01.0", {config: ("aa" * 16, ["field"])})
            next((d / config / "schemas").glob("*")).write_bytes(
                cs.sc.schema_file(self.heap_schema({"MenuShop": 24})))
            builds = {config: cs.Build("us", "original", root / "missing" / "xenogears", None)}
            with patch.object(cs, "check_load", return_value=cs.Loaded(True, [], [], "converted")):
                result = state_compat.run(root, new_builds=builds, work=root / "runs", quiet=True,
                                          directions=("forward",), only=["field"])
            self.assertFalse(result.passed, result.line())
            self.assertIn(config, result.line())
            self.assertIn("no schema", result.line())

    def test_heap_growth_runs_loads_without_override_and_allows_named_override(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            config = "us-original"
            d = write_corpus(root, "v2026.12.01.0", {config: ("aa" * 16, ["field"])})
            next((d / config / "schemas").glob("*")).write_bytes(
                cs.sc.schema_file(self.heap_schema({"MenuShop": 24, "Other": 16})))
            builds = {config: cs.Build("us", "original", root / "game", root / "new.json")}
            builds[config].schema.write_bytes(self.heap_schema({"MenuShop": 32, "Other": 16}))
            loads_run = []

            def fake_load(*args, **kwargs):
                loads_run.append(args[2]["id"])
                return cs.Loaded(True, [], [], "converted")

            with patch.object(cs, "check_load", side_effect=fake_load):
                # Without override: still runs loads, but fails the gate.
                no_override = state_compat.run(root, new_builds=builds, work=root / "runs", quiet=True,
                                               directions=("forward",), only=["field"])
                self.assertFalse(no_override.passed, no_override.line())
                self.assertEqual(loads_run, ["us-original/field"])
                self.assertEqual(len(no_override.loads), 1)
                # Allowing another type still fails and still runs loads.
                loads_run.clear()
                wrong_override = state_compat.run(root, new_builds=builds, work=root / "runs", quiet=True,
                                                  directions=("forward",), only=["field"],
                                                  allow_heap_growth=("Other",))
                self.assertFalse(wrong_override.passed, wrong_override.line())
                self.assertEqual(loads_run, ["us-original/field"])
                # Allowing the growing type passes.
                loads_run.clear()
                allowed = state_compat.run(root, new_builds=builds, work=root / "runs", quiet=True,
                                           directions=("forward",), only=["field"],
                                           allow_heap_growth=("MenuShop",))
                self.assertTrue(allowed.passed, allowed.line())
                self.assertEqual(loads_run, ["us-original/field"])
                # CLI --allow-heap-growth forwards to run() and passes.
                loads_run.clear()
                with patch.object(sys, "argv", ["state_compat.py", "--corpora", str(root), "--new", str(root / "game"),
                                                "--work", str(root / "runs"), "--offline", "--forward-only",
                                                "--case", "field", "--allow-heap-growth", "MenuShop"]), \
                        patch.object(cs, "resolve_builds", return_value=list(builds.values())), \
                        patch("sys.stdout", new_callable=io.StringIO):
                    self.assertEqual(state_compat.main(), 0)
                self.assertEqual(loads_run, ["us-original/field"])

    def test_vacuous(self):
        with TemporaryDirectory() as t:
            r = state_compat.run(Path(t) / "none", new_builds={}, quiet=True)
            self.assertTrue(r.passed)
            self.assertIn("vacuous pass: no canonical release", r.line())
            write_corpus(Path(t), "v2027.01.0", {"us-original": ("aa" * 16, ["field"])})
            r = state_compat.run(Path(t), new_builds={}, new_release="v2026.12.0", quiet=True)
            self.assertIn("no canonical release before v2026.12.0", r.line())

    def test_directions_coverage_and_sampling(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            write_corpus(root / "corpora", "v2026.12.0", {"us-original": ("aa" * 16, ["field", "f2", "f4"]),
                                                         "jp-original": ("cc" * 16, ["field"])})
            new = write_corpus(root, "new", {"us-original": ("bb" * 16, ["field", "f2", "f4"]),
                                             "us-enhanced": ("dd" * 16, ["field"])})
            seen = []

            def fake(reader, corpus, rec, work, *a, same_install=False):
                seen.append((reader.exe.name, corpus.name, rec["id"]))
                # a backward load is the reader's own installation's (check_load same_install), a forward one not
                self.assertEqual(same_install, corpus.name == "new")
                return cs.Loaded(rec["case"] != "f4", [] if rec["case"] != "f4" else ["exit -11"], [], "converted")

            schema = empty_schema(root)
            builds = {"us-original": cs.Build("us", "original", Path("/new/xenogears"), schema),
                      "us-enhanced": cs.Build("us", "enhanced", Path("/new/xenogears-enhanced"), schema)}
            with patch.object(cs, "check_load", side_effect=fake), \
                    patch.object(cs.ReleaseCache, "executable", side_effect=lambda rel, e, *a: Path(e["path"])), \
                    patch.object(cs, "image_id", side_effect=lambda exe: {"us-original": "aa" * 16}.get(exe.name, "?")):
                r = state_compat.run(root / "corpora", new, builds, work=root / "w", quiet=True, jobs=2)
            fwd = sorted(x for x in seen if x[1] == "v2026.12.0")
            bwd = sorted(x for x in seen if x[1] == "new")
            self.assertEqual(fwd, [("xenogears", "v2026.12.0", f"us-original/{c}") for c in ("f2", "f4", "field")])
            self.assertEqual(bwd, [("us-original", "new", f"us-original/{c}") for c in ("f2", "f4", "field")])
            self.assertFalse(r.passed)
            self.assertEqual(sorted(x["what"] for x in r.loads if not x["ok"]),
                             ["new us-original/f4 -> v2026.12.0", "v2026.12.0 us-original/f4 -> new"])
            self.assertIn("2 FAILED", r.line())
            self.assertEqual(sorted(r.uncovered), [
                "jp-original: no new build of it (forward and backward not run)",
                "us-enhanced: v2026.12.0 has no executable of it (backward not run)"])
            seen.clear()
            with patch.object(cs, "check_load", side_effect=fake), \
                    patch.object(cs.ReleaseCache, "executable", side_effect=lambda rel, e, *a: Path(e["path"])), \
                    patch.object(cs, "image_id", side_effect=lambda exe: {"us-original": "aa" * 16}.get(exe.name, "?")):
                r = state_compat.run(root / "corpora", new, builds, work=root / "w", quiet=True, sample=1,
                                     directions=("forward",))
            self.assertEqual([x[2] for x in seen], ["us-original/field"])

    def test_sampling_dispatches_per_configuration_and_direction(self):
        with TemporaryDirectory(dir=Path.cwd()) as t:
            root = Path(t)
            corpora = root / "corpora"
            earlier = write_corpus(corpora, "v2026.12.0", {
                "us-original": ("aa" * 16, ["z", "wide-field", "x", "a"]),
                "jp-original": ("cc" * 16, ["wide-field", "z", "x", "a"]),
            })
            new = write_corpus(root, "new", {
                "us-original": ("bb" * 16, ["a", "x", "z", "wide-field"]),
                "jp-original": ("dd" * 16, ["a", "x", "wide-field", "z"]),
            })
            schema = empty_schema(root)
            builds = {
                "us-original": cs.Build("us", "original", root / "us" / "xenogears", schema),
                "jp-original": cs.Build("jp", "original", root / "jp" / "xenogears", schema),
            }
            image_ids = {"us-original": "aa" * 16, "jp-original": "cc" * 16}
            with patch.object(cs, "check_load", return_value=cs.Loaded(True, [], [], "converted")) as check_load, \
                    patch.object(cs.ReleaseCache, "executable", side_effect=lambda rel, e, *a: Path(e["path"])), \
                    patch.object(cs, "image_id", side_effect=lambda exe: image_ids.get(exe.name, "?")):
                result = state_compat.run(corpora, new, builds, work=root / "w", quiet=True, sample=2,
                                          directions=("forward", "backward"))

            self.assertTrue(result.passed, result.line())
            self.assertCountEqual([
                ("backward" if call.kwargs["same_install"] else "forward",
                 call.args[1], call.args[0].config, call.args[2]["id"])
                for call in check_load.call_args_list
            ], [
                ("forward", earlier, "us-original", "us-original/z"),
                ("forward", earlier, "us-original", "us-original/wide-field"),
                ("forward", earlier, "us-original", "us-original/a"),
                ("forward", earlier, "jp-original", "jp-original/wide-field"),
                ("forward", earlier, "jp-original", "jp-original/a"),
                ("backward", new, "us-original", "us-original/a"),
                ("backward", new, "us-original", "us-original/wide-field"),
                ("backward", new, "jp-original", "jp-original/a"),
                ("backward", new, "jp-original", "jp-original/wide-field"),
                ("backward", new, "jp-original", "jp-original/z"),
            ])

    def test_explicit_case_filter(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            corpora = root / "corpora"
            write_corpus(corpora, "v2026.12.0", {
                "us-original": ("aa" * 16, ["field", "f2"]),
                "jp-original": ("bb" * 16, ["field", "f2"]),
            })
            schema = empty_schema(root)
            builds = {
                "us-original": cs.Build("us", "original", root / "us" / "xenogears", schema),
                "jp-original": cs.Build("jp", "original", root / "jp" / "xenogears", schema),
            }
            with patch.object(cs, "check_load", return_value=cs.Loaded(True, [], [], "converted")) as check_load:
                result = state_compat.run(corpora, new_builds=builds, work=root / "w", quiet=True,
                                          directions=("forward",), only=["field", "us-original/f2"])

            self.assertTrue(result.passed, result.line())
            self.assertCountEqual([call.args[2]["id"] for call in check_load.call_args_list], [
                "us-original/field", "jp-original/field", "us-original/f2",
            ])

    def test_explicit_case_filter_no_match(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            corpora = root / "corpora"
            earlier = write_corpus(corpora, "v2026.12.0", {"us-original": ("aa" * 16, ["field"])})
            builds = {"us-original": cs.Build("us", "original", root / "xenogears", empty_schema(root))}
            with patch.object(cs, "check_load", return_value=cs.Loaded(True, [], [], "converted")) as check_load:
                result = state_compat.run(corpora, new_builds=builds, work=root / "w", quiet=True,
                                          directions=("forward",), only=["field"])
                # the same corpus and builds do dispatch when the selector matches
                self.assertTrue(result.passed, result.line())
                self.assertEqual([(call.args[1], call.args[2]["id"], call.kwargs["same_install"])
                                  for call in check_load.call_args_list],
                                 [(earlier, "us-original/field", False)])

                check_load.reset_mock()
                result = state_compat.run(corpora, new_builds=builds, work=root / "w", quiet=True,
                                          directions=("forward",), only=["battle"])

            # a selector that matches no record loads nothing and passes, neither falling back to every
            # case nor failing as an empty load
            check_load.assert_not_called()
            self.assertEqual(result.earlier, ["v2026.12.0"])
            self.assertEqual(result.loads, [])
            self.assertEqual(result.errors, [])
            summary = result.summary()
            self.assertIs(summary["passed"], True)
            self.assertEqual(summary["loads"], 0)
            self.assertTrue(result.line().startswith(
                "state-compat: 1 earlier canonical release (v2026.12.0): 0 forward and 0 backward loads, all pass ("),
                result.line())

    def test_mixed_completed_results_summary(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            write_corpus(root / "corpora", "v2026.12.0", {"us-original": ("aa" * 16, ["field", "battle"])})
            builds = {"us-original": cs.Build("us", "original", root / "xenogears", empty_schema(root))}
            comparisons = {
                "us-original/field": cs.Loaded(True, [], [], "converted"),
                "us-original/battle": cs.Loaded(False, ["invariants differ at vblank 1002"], [], "converted"),
            }

            def fake(reader, corpus, rec, work, *args, **kwargs):
                return comparisons[rec["id"]]

            with patch.object(cs, "check_load", side_effect=fake):
                result = state_compat.run(root / "corpora", new_builds=builds, work=root / "w", quiet=True,
                                          directions=("forward",))

            self.assertCountEqual([(row["case"], row["ok"], row["problems"]) for row in result.loads], [
                ("us-original/field", True, []),
                ("us-original/battle", False, ["invariants differ at vblank 1002"]),
            ])
            summary = result.summary()
            self.assertEqual(summary["loads"], 2)
            self.assertIs(summary["passed"], False)
            self.assertEqual(summary["failed"], ["v2026.12.0 us-original/battle -> new"])

    def test_full_first_and_latest(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            for rel in ("v2026.12.0", "v2026.12.1", "v2026.12.2", "v2026.12.3"):
                write_corpus(root / "corpora", rel, {"us-original": ("aa" * 16, ["field", "f2", "f4"])})
            seen = []

            def fake(reader, corpus, rec, work, *a, **k):
                seen.append(corpus.name)
                return cs.Loaded(True, [], [], "converted")

            builds = {"us-original": cs.Build("us", "original", Path("/new/xenogears"), empty_schema(root))}
            with patch.object(cs, "check_load", side_effect=fake):
                r = state_compat.run(root / "corpora", None, builds, work=root / "w", quiet=True, sample=1, full=1,
                                     directions=("forward",))
                every = state_compat.run(root / "corpora", None, builds, work=root / "w", quiet=True, sample=0, full=1,
                                         directions=("forward",))
            self.assertTrue(r.passed)
            counts = {rel: seen[:8].count(rel) for rel in sorted(set(seen))}
            self.assertEqual(counts, {"v2026.12.0": 3, "v2026.12.1": 1, "v2026.12.2": 1, "v2026.12.3": 3})
            # The verdict's line and the record say what was sampled, and nothing when nothing was.
            sampled = "1 case per configuration and direction of v2026.12.1 to v2026.12.2, every case of the other 2"
            self.assertEqual((r.sampled, r.summary()["sampled"]), (sampled, sampled))
            self.assertIn(f"8 forward and 0 backward loads ({sampled}), all pass", r.line())
            self.assertEqual((len(seen), every.sampled, every.summary()["sampled"]), (8 + 12, "", ""))
            self.assertIn("12 forward and 0 backward loads, all pass", every.line())

    def test_max_older_and_backward_recent_bound_history(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            rels = [f"v2026.12.{i}" for i in range(8)]
            for rel in rels:
                write_corpus(root / "corpora", rel, {"us-original": ("aa" * 16, ["field", "f2", "f4"])})
            new = write_corpus(root, "new", {"us-original": ("bb" * 16, ["field", "f2", "f4"])})
            builds = {"us-original": cs.Build("us", "original", Path("/new/xenogears"), empty_schema(root))}
            seen = []

            def fake(reader, corpus, rec, work, *a, same_install=False, **k):
                seen.append(("backward" if same_install else "forward",
                             work.parent.parent.name, rec["id"]))
                return cs.Loaded(True, [], [], "converted")

            with patch.object(cs, "check_load", side_effect=fake), \
                    patch.object(cs.ReleaseCache, "executable", side_effect=lambda rel, e, *a: Path(e["path"])), \
                    patch.object(cs, "image_id", return_value="aa" * 16):
                r = state_compat.run(root / "corpora", new, builds, work=root / "w", quiet=True,
                                     sample=1, full=2, max_older=2, backward_recent=1)
                fwd_only = state_compat.run(root / "corpora", None, builds, work=root / "w2", quiet=True,
                                            sample=1, full=2, max_older=2, backward_recent=0)
            self.assertTrue(r.passed, r.line())
            # Baseline (0), 2 evenly spaced middle releases (1, 5), and 2 newest (6, 7): 5 of 8 releases.
            self.assertEqual(r.earlier, ["v2026.12.0", "v2026.12.1", "v2026.12.5", "v2026.12.6", "v2026.12.7"])
            first_run = seen[:14]
            fwd = [rel for d, rel, _ in first_run if d == "forward"]
            bwd = [rel for d, rel, _ in first_run if d == "backward"]
            self.assertEqual({rel: fwd.count(rel) for rel in sorted(set(fwd))},
                             {"v2026.12.0": 3, "v2026.12.1": 1, "v2026.12.5": 1, "v2026.12.6": 3, "v2026.12.7": 3})
            self.assertEqual({rel: bwd.count(rel) for rel in sorted(set(bwd))}, {"v2026.12.7": 3})
            self.assertIn("5 of 8 earlier releases", r.sampled)
            self.assertIn("backward for the newest", r.sampled)
            # backward_recent=0 runs forward loads only and needs no new corpus.
            self.assertTrue(fwd_only.passed, fwd_only.line())
            self.assertFalse((root / "w2/new-corpus").exists())
            self.assertIn("no backward loads", fwd_only.sampled)
            self.assertEqual(len(fwd_only.loads), 11)

    def test_a_withdrawn_release_does_not_count(self):
        """Its corpus can still be there. It must not stand in for the newest release that players have."""
        with TemporaryDirectory() as t:
            root = Path(t)
            releases = [f"v2026.12.{i}" for i in range(4)]
            for release in releases:
                write_corpus(root / "corpora", release, {"us-original": ("aa" * 16, self.ROTATION_CASES)})
            for public in (releases[:3], releases):
                r, loads = self.night(root, backward_recent=1, published=set(public))
                self.assertTrue(r.passed, r.line())
                self.assertEqual(r.earlier, public)
                self.assertEqual({release for way, release, _ in loads if way == "backward"}, {public[-1]})

    def test_bounds_cli_validation(self):
        for bad in (("--max-older", "-1"), ("--backward-recent", "-2"),
                    ("--forward-only", "--backward-recent", "1"),
                    ("--backward-only", "--backward-recent", "0"),
                    ("--history", "latest", "--max-older", "2"),
                    ("--history", "representative", "--backward-recent", "1")):
            with self.subTest(bad=bad), patch.object(sys, "argv", ["state_compat.py", "--new", "/x", *bad]), \
                    self.assertRaises(SystemExit):
                state_compat.main()

    ROTATION_CASES = ["a", "b", "c", "d"]

    def night(self, root: Path, **options) -> tuple[state_compat.Result, set[tuple[str, str, str]]]:
        """A run against root's corpora, both ways into every release, one case sampled, the first release and
        the two newest in full: its result and its loads (direction, release, case)."""
        new = root / "new"
        if not new.exists():
            write_corpus(root, "new", {"us-original": ("bb" * 16, self.ROTATION_CASES)})
        builds = {"us-original": cs.Build("us", "original", Path("/new/xenogears"), empty_schema(root))}
        seen = []

        def fake(reader, corpus, rec, work, *a, same_install=False, **k):
            seen.append(("backward" if same_install else "forward", work.parent.parent.name, rec["case"]))
            return cs.Loaded(True, [], [], "converted")

        with patch.object(cs, "check_load", side_effect=fake), \
                patch.object(cs.ReleaseCache, "executable", side_effect=lambda rel, e, *a: Path(e["path"])), \
                patch.object(cs, "image_id", return_value="aa" * 16):
            r = state_compat.run(root / "corpora", new, builds, work=root / "w", quiet=True, sample=1, full=2,
                                 **options)
        self.assertTrue(r.passed, r.line())
        self.assertEqual(len(seen), len(set(seen)))  # no load twice
        return r, set(seen)

    def test_rotation_loads_every_case_in_n_nights(self):
        """A release is filed before every night, and once one between two older ones: any N nights in a row still
        load every case of every release there throughout, both ways, and no night leaves a release out."""
        for parts in (1, 2, 3, 5):
            with self.subTest(parts=parts), TemporaryDirectory() as t:
                root = Path(t)
                filed = [cs.FIRST_CANONICAL_RELEASE, "v2026.11.30", "v2026.11.40", "v2026.12.01.1", "v2026.12.01.2",
                         "v2026.12.03.1", "v2026.12.04.1"]
                corpus = {"us-original": ("aa" * 16, self.ROTATION_CASES)}
                for release in filed:
                    write_corpus(root / "corpora", release, corpus)
                start = datetime.datetime(2026, 12, 28, 23)  # the nights pass the end of a month and of a year
                nights = []  # (the releases there, the loads)
                rotated = set()  # loaded in full, being neither the first nor one of the two newest
                for i in range(2 * parts + 3):
                    more = [f"v2026.12.{5 + i:02}.1"] + (["v2026.12.02.1"] if i == parts else [])
                    for release in more:
                        write_corpus(root / "corpora", release, corpus)
                    filed = sorted(filed + more, key=cs.release_order)
                    part = state_compat.night_part(parts, start + datetime.timedelta(days=i))
                    r, loads = self.night(root, rotate=(part, parts))
                    self.assertEqual(r.earlier, filed)
                    in_full = [x for x in filed if all((d, x, c) in loads for d in ("forward", "backward")
                                                       for c in self.ROTATION_CASES)]
                    for x in filed:  # the others: the sample, both ways
                        self.assertEqual(sum(rel == x for _, rel, _ in loads), 8 if x in in_full else 2, x)
                    self.assertLessEqual({filed[0], *filed[-2:]}, set(in_full))
                    self.assertIn(f"(rotation part {part} of {parts}: every case of {', '.join(in_full)}"
                                  + (" and 1 case per configuration and direction of the other "
                                     f"{len(filed) - len(in_full)}" if len(in_full) < len(filed) else "") + ")",
                                  r.line())
                    self.assertEqual(len(in_full) == len(filed), parts == 1)
                    rotated |= set(in_full) - {filed[0], *filed[-2:]}
                    nights.append((filed, loads))
                for i in range(len(nights) - parts + 1):
                    window = nights[i:i + parts]
                    together = set().union(*(loads for _, loads in window))
                    self.assertLessEqual({(d, x, c) for d in ("forward", "backward") for x in window[0][0]
                                          for c in self.ROTATION_CASES}, together, f"nights {i} to {i + parts - 1}")
                # Filed before the first night, one of the newest then: the rotation reached it once it was not.
                self.assertIn("v2026.12.05.1", rotated)

    def test_rotation_with_backward_recent_bounds_only_the_backward_loads(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            releases = [f"v2026.12.{day:02}.1" for day in range(1, 9)]
            for release in releases:
                write_corpus(root / "corpora", release, {"us-original": ("aa" * 16, self.ROTATION_CASES)})
            both = [self.night(root, rotate=(part, 3), backward_recent=1) for part in (1, 2, 3)]
            together = set().union(*(loads for _, loads in both))
            self.assertEqual({(x, c) for d, x, c in together if d == "forward"},
                             {(x, c) for x in releases for c in self.ROTATION_CASES})
            self.assertEqual({x for d, x, _ in together if d == "backward"}, {releases[-1]})
            for r, _ in both:
                self.assertTrue(r.sampled.endswith("; backward for the newest"), r.sampled)

    def test_without_rotation_nothing_changes(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            releases = [f"v2026.12.{day:02}.1" for day in range(1, 9)]
            for release in releases:
                write_corpus(root / "corpora", release, {"us-original": ("aa" * 16, self.ROTATION_CASES)})
            full, between = [releases[0], *releases[-2:]], releases[1:-2]
            expected = {(d, x, c) for d in ("forward", "backward") for x in full for c in self.ROTATION_CASES}
            expected |= {(d, x, "a") for d in ("forward", "backward") for x in between}
            for options in ({}, {"rotate": None}):
                r, loads = self.night(root, **options)
                self.assertEqual(loads, expected)
                self.assertEqual(r.sampled, "1 case per configuration and direction of v2026.12.02.1 to v2026.12.06.1, "
                                            "every case of the other 3")
            r, loads = self.night(root, max_older=2, backward_recent=1)
            self.assertEqual(r.earlier, [releases[0], releases[1], releases[5], *releases[-2:]])
            self.assertEqual(r.sampled, "1 case per configuration and direction of v2026.12.02.1 to v2026.12.06.1, "
                                        "every case of the other 3; 5 of 8 earlier releases; backward for the newest")

    def test_rotation_part_is_the_releases_own(self):
        for parts in (1, 2, 5, 7):
            days = [state_compat.rotation_part(f"v2026.12.{day:02}.1", parts) for day in range(1, 29)]
            self.assertEqual(set(days), set(range(1, parts + 1)))
            sizes = [days.count(part) for part in range(1, parts + 1)]
            self.assertLessEqual(max(sizes) - min(sizes), 1)  # a release a day: even parts
            for name in ("v2026.11.0", "v2026.11.40", "v2027.02.31.99", "local"):  # any name a corpus can have
                self.assertIn(state_compat.rotation_part(name, parts), range(1, parts + 1))

    def test_night_part_takes_its_turn_each_night(self):
        at = datetime.datetime
        for parts in (1, 2, 5, 7):
            first = at(2026, 12, 29, 22)
            nights = [state_compat.night_part(parts, first + datetime.timedelta(days=i)) for i in range(3 * parts)]
            for i in range(2 * parts + 1):
                self.assertEqual(sorted(nights[i:i + parts]), list(range(1, parts + 1)))
        # The run starts a little before midnight one night, after it the next: still one part a night.
        nights = [state_compat.night_part(7, x) for x in (at(2026, 12, 30, 23, 55), at(2027, 1, 1, 0, 5),
                                                          at(2027, 1, 1, 23, 55))]
        self.assertEqual([(x - nights[0]) % 7 for x in nights], [0, 1, 2])

    def test_rotate_option(self):
        build = cs.Build("us", "original", Path("/new/xenogears"), None)

        def asked(*options: str) -> dict:
            with patch.object(sys, "argv", ["state_compat.py", "--new", "/new", "--offline", *options]), \
                    patch("sys.stdout", new_callable=io.StringIO), \
                    patch.object(cs, "resolve_builds", return_value=[build]), \
                    patch.object(state_compat, "night_part", side_effect=lambda parts: parts - 1), \
                    patch.object(state_compat, "run", return_value=state_compat.Result(Path("x"))) as run:
                self.assertEqual(state_compat.main(), 0)
            return run.call_args.kwargs

        self.assertIsNone(asked()["rotate"])
        self.assertIsNone(asked("--sample", "6", "--full", "2", "--max-older", "6")["rotate"])
        self.assertEqual(asked("--sample", "6", "--rotate", "7")["rotate"], (6, 7))  # tonight's
        self.assertEqual(asked("--sample", "6", "--rotate", "3/7", "--max-older", "0")["rotate"], (3, 7))

        number = "is neither a number of nights N"
        for bad, why in (*((("--sample", "6", f"--rotate={value}"), number)
                           for value in ("", "0", "-1", "x", "7.0", "0/7", "8/7", "3/", "/7", "3/0", "1/2/3", "7 ")),
                         (("--rotate", "7"), "--rotate needs --sample 1 or more"),
                         (("--sample", "0", "--rotate", "7"), "--rotate needs --sample 1 or more"),
                         (("--sample", "6", "--rotate", "7", "--max-older", "6"), "--rotate and --max-older exclude"),
                         (("--sample", "6", "--rotate", "7", "--history", "latest"), "--rotate and --history"),
                         (("--sample", "6", "--rotate", "7", "--history", "representative"), "--rotate and --history")):
            with self.subTest(bad=bad), patch("sys.stderr", new_callable=io.StringIO) as err:
                with self.assertRaises(SystemExit) as stop:
                    asked(*bad)
                self.assertEqual(stop.exception.code, 2)
                self.assertIn(why, err.getvalue().splitlines()[-1])  # the line gates.sh shows

    def test_run_refuses_a_rotation_that_would_leave_cases_out(self):
        with TemporaryDirectory() as t:
            write_corpus(Path(t), "v2026.12.01.1", {"us-original": ("aa" * 16, ["field"])})
            for options in ({"rotate": (0, 3), "sample": 1}, {"rotate": (4, 3), "sample": 1}, {"rotate": (1, 3)},
                            {"rotate": (1, 3), "sample": 1, "max_older": 2},
                            {"rotate": (1, 3), "sample": 1, "history": "latest"}):
                with self.subTest(options=options), patch.object(cs, "check_load") as check_load:
                    r = state_compat.run(Path(t), new_builds={}, quiet=True, **options)
                    self.assertFalse(r.passed)
                    self.assertIn("rotate must be a part", r.errors[0])
                    check_load.assert_not_called()

    CAP_START = datetime.datetime(2026, 12, 28, 23)  # the nights pass the end of a year

    def capped_night(self, root: Path, i: int, parts: int, cap: int, **options) \
            -> tuple[state_compat.Result, set[tuple[str, str, str]], list[str], list[str]]:
        """night() on the i-th night of a rotation, at most cap releases sampled: also its releases in full and
        those sampled, by the forward loads (every case of the one, one case of the other)."""
        now = self.CAP_START + datetime.timedelta(days=i)
        r, loads = self.night(root, rotate=(state_compat.night_part(parts, now), parts), max_sampled=cap, now=now,
                              **options)
        forward = [x for d, x, _ in loads if d == "forward"]
        self.assertEqual(set(r.earlier), set(forward))
        self.assertLessEqual({forward.count(x) for x in r.earlier}, {1, len(self.ROTATION_CASES)})
        return (r, loads, [x for x in r.earlier if forward.count(x) > 1],
                [x for x in r.earlier if forward.count(x) == 1])

    def test_max_sampled_bounds_a_night_and_each_release_has_its_turn(self):
        releases = [f"v2026.12.{day:02}.1" for day in range(1, 15)]
        with TemporaryDirectory() as t:
            root = Path(t)
            for release in releases:
                write_corpus(root / "corpora", release, {"us-original": ("aa" * 16, self.ROTATION_CASES)})
            always = {releases[0], *releases[-2:]}
            for parts, cap, nights in ((2, 1, 16), (2, 4, 4), (3, 2, 6), (5, 1, 20), (5, 3, 5)):
                with self.subTest(parts=parts, cap=cap):
                    turns = []
                    for i in range(nights):
                        r, loads, in_full, sampled = self.capped_night(root, i, parts, cap)
                        part = state_compat.night_part(parts, self.CAP_START + datetime.timedelta(days=i))
                        self.assertEqual(in_full, [x for x in releases if x in always  # as without the cap
                                                   or state_compat.rotation_part(x, parts) == part])
                        self.assertLessEqual(len(sampled), cap)
                        self.assertEqual(len(loads), 8 * len(in_full) + 2 * len(sampled))  # both ways
                        left = len(releases) - len(in_full) - len(sampled)
                        text = (f"rotation part {part} of {parts}: every case of {', '.join(in_full)}; {len(sampled)} "
                                f"other release{'s' if len(sampled) != 1 else ''} sampled (1 case per configuration "
                                f"and direction); {left} release{'s' if left != 1 else ''} not loaded tonight")
                        self.assertEqual((r.sampled, r.summary()["sampled"]), (text, text))
                        self.assertIn(f"({text}), all pass", r.line())
                        turns.append(sampled)
                    self.assertEqual({x for sampled in turns for x in sampled}, set(releases) - always)
                    self.assertGreater(len({tuple(x) for x in turns}), 1)

    def test_max_sampled_picks_the_same_releases_on_the_same_night(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            for release in (f"v2026.12.{day:02}.1" for day in range(1, 21)):
                write_corpus(root / "corpora", release, {"us-original": ("aa" * 16, self.ROTATION_CASES)})
            for i in range(6):
                evening = self.CAP_START + datetime.timedelta(days=i)
                part = state_compat.night_part(3, evening)
                first = self.night(root, rotate=(part, 3), max_sampled=2, now=evening)
                # Past midnight, and by its part (K/N) until the part's next night comes.
                for hours in (0, 4, 24, 48):
                    again = self.night(root, rotate=(part, 3), max_sampled=2,
                                       now=evening + datetime.timedelta(hours=hours))
                    self.assertEqual((again[0].earlier, again[1]), (first[0].earlier, first[1]))

    def test_max_sampled_still_loads_every_case_in_n_nights(self):
        """A release filed before every night, one between older ones and one removed: under the cap too, N nights
        in a row load every case of every release there throughout, both ways."""
        corpus = {"us-original": ("aa" * 16, self.ROTATION_CASES)}
        for parts in (1, 2, 3, 5):
            with self.subTest(parts=parts), TemporaryDirectory() as t:
                root = Path(t)
                filed = [f"v2026.12.{day:02}.1" for day in range(1, 11)]
                for release in filed:
                    write_corpus(root / "corpora", release, corpus)
                nights = []
                for i in range(2 * parts + 3):
                    more = [f"v2026.12.{11 + i:02}.1"] + (["v2026.12.02.2"] if i == parts else [])
                    for release in more:
                        write_corpus(root / "corpora", release, corpus)
                    filed = sorted(filed + more, key=cs.release_order)
                    if i == parts + 1:
                        shutil.rmtree(root / "corpora/v2026.12.04.1")
                        filed.remove("v2026.12.04.1")
                    _, loads, _, sampled = self.capped_night(root, i, parts, 2)
                    self.assertLessEqual(len(sampled), 2)
                    nights.append((set(filed), loads))
                for i in range(len(nights) - parts + 1):
                    window = nights[i:i + parts]
                    there = set.intersection(*(x for x, _ in window))
                    self.assertLessEqual({(d, x, c) for d in ("forward", "backward") for x in there
                                          for c in self.ROTATION_CASES}, set().union(*(x for _, x in window)))

    def test_sampling_order_takes_a_large_part_in_blocks(self):
        same = [f"v2026.12.{day:02}.1" for day in range(2, 25, 2)]  # every other day: one part of two
        part = 3 - state_compat.rotation_part(same[0], 2)
        for n, blocks in ((10, [0, 1, 2, 3, 4, 1, 2, 3]),  # five blocks: turns 6 to 8 are the lower half's again
                          (11, [0, 1, 2, 3, 4, 5, 2, 3]),  # one more filed: no other block moves
                          (4, [0, 1] * 4), (2, [0] * 8), (0, [0] * 8)):
            with self.subTest(n=n):
                older = dict(enumerate(same[:n]))
                for i, block in enumerate(blocks):
                    night = 2 * (8 * 1000 + i) + part - 1  # the part's nights, one after another
                    order = state_compat.sampling_order(older, 2, part, 2, night)
                    self.assertEqual(order[:2], [k for k in (2 * block, 2 * block + 1) if k < n]
                                     + ([0] if 2 * block + 1 == n else []))  # a short last block: the first ones too
                    self.assertEqual(sorted(order), sorted(older))
                self.assertEqual(state_compat.sampling_order(older, 2, 3 - part, 2, 2 * 8000 + 2 - part), [])

    def test_sampling_order_reaches_each_release_as_more_are_filed(self):
        """A release a night for 150 nights: each one is sampled again and again, none waiting for good."""
        first = datetime.date(2026, 12, 1)
        filed = [f"v{first + datetime.timedelta(days=day):%Y.%m.%d}.1" for day in range(170)]
        for parts, cap in ((2, 6), (4, 3), (7, 3)):
            with self.subTest(parts=parts, cap=cap):
                last = dict.fromkeys(range(20), 0)  # each release's latest night as one of the cap
                for night in range(1, 151):
                    last[19 + night] = night
                    part = (740000 + night) % parts + 1
                    order = state_compat.sampling_order(dict(enumerate(filed[:20 + night])), cap, part, parts,
                                                        740000 + night)
                    self.assertEqual(sorted(order), [k for k in range(20 + night)
                                                     if state_compat.rotation_part(filed[k], parts) != part])
                    last.update(dict.fromkeys(order[:cap], night))
                    # Within two rounds of the turns: the power of two that holds a part's blocks, a part a night.
                    blocks = -(-(20 + night) // parts // cap) + 1
                    self.assertLessEqual(night - min(last.values()), 2 * parts * 2 ** (blocks - 1).bit_length())

    def test_part_night_is_the_latest_night_of_the_part(self):
        for parts in (1, 2, 7):
            for i in range(parts + 1):
                now = self.CAP_START + datetime.timedelta(days=i)
                tonight = state_compat.night_number(now)
                self.assertEqual(state_compat.part_night(state_compat.night_part(parts, now), parts, now), tonight)
                for part in range(1, parts + 1):
                    night = state_compat.part_night(part, parts, now)
                    self.assertEqual(night % parts + 1, part)
                    self.assertIn(tonight - night, range(parts))

    def test_max_sampled_keeps_the_releases_asked_for_backward(self):
        releases = [f"v2026.12.{day:02}.1" for day in range(1, 13)]
        with TemporaryDirectory() as t:
            root = Path(t)
            for release in releases:
                write_corpus(root / "corpora", release, {"us-original": ("aa" * 16, self.ROTATION_CASES)})
            for recent, cap in ((4, 3), (4, 5), (2, 1), (1, 1), (0, 1)):
                with self.subTest(recent=recent, cap=cap):
                    asked, turns = set(releases[len(releases) - recent:]), set()
                    for i in range(24):
                        r, loads, in_full, sampled = self.capped_night(root, i, 3, cap, backward_recent=recent)
                        self.assertLessEqual(asked, set(r.earlier))
                        self.assertEqual({x for d, x, _ in loads if d == "backward"}, asked)
                        self.assertLessEqual(len(sampled), cap)
                        turns |= set(sampled)
                    self.assertLessEqual(set(releases[1:-2]) - asked, turns)  # the others have their turn too

    def test_without_a_cap_that_binds_a_rotation_is_as_before(self):
        releases = [f"v2026.12.{day:02}.1" for day in range(1, 11)]
        with TemporaryDirectory() as t:
            root = Path(t)
            for release in releases:
                write_corpus(root / "corpora", release, {"us-original": ("aa" * 16, self.ROTATION_CASES)})
            for part in (1, 2, 3):
                for recent in (-1, 4):
                    r, loads = self.night(root, rotate=(part, 3), backward_recent=recent)
                    self.assertEqual(r.earlier, releases)
                    self.assertNotIn("not loaded", r.line())
                    none = self.night(root, rotate=(part, 3), backward_recent=recent, max_sampled=0)
                    self.assertEqual((none[0].earlier, none[0].sampled, none[1]), (r.earlier, r.sampled, loads))
                    wide = self.night(root, rotate=(part, 3), backward_recent=recent, max_sampled=len(releases))
                    self.assertEqual((wide[0].earlier, wide[1]), (r.earlier, loads))
                    self.assertIn("; 0 releases not loaded tonight", wide[0].sampled)

    def test_max_sampled_option(self):
        build = cs.Build("us", "original", Path("/new/xenogears"), None)

        def asked(*options: str) -> int:
            with patch.object(sys, "argv", ["state_compat.py", "--new", "/new", "--offline", *options]), \
                    patch("sys.stdout", new_callable=io.StringIO), \
                    patch.object(cs, "resolve_builds", return_value=[build]), \
                    patch.object(state_compat, "run", return_value=state_compat.Result(Path("x"))) as run:
                self.assertEqual(state_compat.main(), 0)
            return run.call_args.kwargs["max_sampled"]

        rotate = ("--sample", "6", "--full", "2", "--rotate", "7")
        self.assertEqual((asked(), asked("--max-sampled", "0"), asked(*rotate)), (0, 0, 0))
        self.assertEqual(asked(*rotate, "--max-sampled", "0", "--backward-recent", "9"), 0)
        self.assertEqual(asked(*rotate, "--max-sampled", "4"), 4)
        self.assertEqual(asked(*rotate, "--max-sampled", "1", "--backward-recent", "2"), 1)
        self.assertEqual(asked(*rotate, "--max-sampled", "3", "--backward-recent", "4"), 3)
        for bad, why in ((("--max-sampled", "4"), "--max-sampled needs --rotate"),
                         (("--sample", "6", "--max-older", "6", "--max-sampled", "4"), "--max-sampled needs --rotate"),
                         ((*rotate, "--max-sampled", "-1"), "--max-sampled takes 0 or more"),
                         ((*rotate, "--max-sampled", "x"), "invalid int value"),
                         ((*rotate, "--max-sampled", "4", "--max-older", "6"), "--rotate and --max-older exclude"),
                         ((*rotate, "--max-sampled", "2", "--backward-recent", "4"), "must be more than 2")):
            with self.subTest(bad=bad), patch("sys.stderr", new_callable=io.StringIO) as err:
                with self.assertRaises(SystemExit) as stop:
                    asked(*bad)
                self.assertEqual(stop.exception.code, 2)
                self.assertIn(why, err.getvalue().splitlines()[-1])  # the line gates.sh shows

    def test_run_refuses_a_cap_without_its_rotation(self):
        with TemporaryDirectory() as t:
            write_corpus(Path(t), "v2026.12.01.1", {"us-original": ("aa" * 16, ["field"])})
            for options, why in (({"sample": 1, "max_sampled": 2}, "only with rotate"),
                                 ({"sample": 1, "rotate": (1, 3), "max_sampled": -1}, "0 or more"),
                                 ({"sample": 1, "rotate": (1, 3), "full": 2, "backward_recent": 4, "max_sampled": 2},
                                  "more than the releases backward_recent asks for")):
                with self.subTest(options=options), patch.object(cs, "check_load") as check_load:
                    r = state_compat.run(Path(t), new_builds={}, quiet=True, **options)
                    self.assertFalse(r.passed)
                    self.assertIn(why, r.errors[0])
                    check_load.assert_not_called()

    def test_full_sampling_dispatches_exact_cases_by_release(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            corpora = root / "corpora"
            for rel in ("v2026.12.0", "v2026.12.1"):
                write_corpus(corpora, rel, {
                    "us-original": ("aa" * 16, ["z", "x", "a"]),
                    "jp-original": ("bb" * 16, ["b", "y", "a"]),
                })
            for rel in ("v2026.12.2", "v2026.12.3"):
                write_corpus(corpora, rel, {
                    "us-original": ("aa" * 16, ["a", "z", "x"]),
                    "jp-original": ("bb" * 16, ["y", "a", "b"]),
                })
            schema = empty_schema(root)
            builds = {
                "us-original": cs.Build("us", "original", root / "us" / "xenogears", schema),
                "jp-original": cs.Build("jp", "original", root / "jp" / "xenogears", schema),
            }
            with patch.object(cs, "check_load", return_value=cs.Loaded(True, [], [], "converted")) as check_load:
                result = state_compat.run(corpora, new_builds=builds, work=root / "w", quiet=True,
                                          sample=1, full=1, directions=("forward",))

            self.assertTrue(result.passed, result.line())
            self.assertCountEqual([(call.args[1].name, call.args[2]["id"]) for call in check_load.call_args_list], [
                ("v2026.12.0", "us-original/z"),
                ("v2026.12.0", "us-original/x"),
                ("v2026.12.0", "us-original/a"),
                ("v2026.12.0", "jp-original/b"),
                ("v2026.12.0", "jp-original/y"),
                ("v2026.12.0", "jp-original/a"),
                ("v2026.12.1", "us-original/z"),
                ("v2026.12.1", "jp-original/b"),
                ("v2026.12.2", "us-original/a"),
                ("v2026.12.2", "jp-original/y"),
                ("v2026.12.3", "us-original/z"),
                ("v2026.12.3", "us-original/x"),
                ("v2026.12.3", "us-original/a"),
                ("v2026.12.3", "jp-original/b"),
                ("v2026.12.3", "jp-original/y"),
                ("v2026.12.3", "jp-original/a"),
            ])

    def test_release_executable_must_be_the_writer(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            write_corpus(root / "corpora", "v2026.12.0", {"us-original": ("aa" * 16, ["field"])})
            new = write_corpus(root, "new", {"us-original": ("bb" * 16, ["field"])})
            builds = {"us-original": cs.Build("us", "original", Path("/new/xenogears"), empty_schema(root))}
            with patch.object(cs, "check_load", return_value=cs.Loaded(True, [], [], "converted")), \
                    patch.object(cs.ReleaseCache, "executable", side_effect=lambda rel, e, *a: Path(e["path"])), \
                    patch.object(cs, "image_id", return_value="ee" * 16):
                r = state_compat.run(root / "corpora", new, builds, work=root / "w", quiet=True,
                                     directions=("backward",))
            self.assertFalse(r.passed)
            self.assertIn("not the build that wrote its corpus", r.errors[0])

    def test_each_side_runs_its_executable_as_what_it_is(self):
        """The new side and one earlier release have one executable with both engines, another earlier release
        an executable per engine: every load in the one executable names the configuration's engine, and no
        load in an executable of one engine names any."""
        with TemporaryDirectory() as t:
            root = Path(t)
            both = {"us-original": ("aa" * 16, ["field"]), "us-enhanced": ("aa" * 16, ["field"])}
            one = write_corpus(root / "corpora", "v2026.12.1", both)
            m = json.loads((one / "manifest.json").read_text())
            for info in m["configs"].values():
                info["executable"] = {"kind": "local", "path": "/one/bin/xenogears", "engines": BOTH}
            (one / "manifest.json").write_text(json.dumps(m))
            write_corpus(root / "corpora", "v2026.12.0", {"us-original": ("cc" * 16, ["field"]),
                                                         "us-enhanced": ("dd" * 16, ["field"])})
            new = write_corpus(root, "new", {c: ("bb" * 16, ["field"]) for c in both})
            schema = empty_schema(root)
            builds = {c: cs.Build("us", c.split("-")[1], Path("/new/xenogears"), schema, both=True) for c in both}
            seen = []

            def fake(reader, corpus, rec, work, *a, **k):
                seen.append((corpus.name, rec["config"], str(reader.exe), reader.engine_env().get("XG_ENGINE")))
                return cs.Loaded(True, [], [], "converted")

            ids = {"/one/bin/xenogears": "aa" * 16, "/nowhere/v2026.12.0/us-original": "cc" * 16,
                   "/nowhere/v2026.12.0/us-enhanced": "dd" * 16}
            with patch.object(cs, "check_load", side_effect=fake), \
                    patch.object(cs.ReleaseCache, "executable", side_effect=lambda rel, e, *a: Path(e["path"])), \
                    patch.object(cs, "image_id", side_effect=lambda exe: ids[str(exe)]):
                r = state_compat.run(root / "corpora", new, builds, work=root / "w", quiet=True)
            self.assertTrue(r.passed, r.line())
            self.assertEqual(sorted(x for x in seen if x[0] != "new"), sorted(
                (release, f"us-{engine}", "/new/xenogears", engine)
                for release in ("v2026.12.0", "v2026.12.1") for engine in BOTH))
            self.assertEqual(sorted(x for x in seen if x[0] == "new"), sorted(
                [("new", f"us-{engine}", "/one/bin/xenogears", engine) for engine in BOTH]
                + [("new", f"us-{engine}", f"/nowhere/v2026.12.0/us-{engine}", None) for engine in BOTH]))


class ReleaseGateTest(TestCase):
    FIRST = cs.FIRST_CANONICAL_RELEASE
    LATER = "v2026.12.02.1"

    def setUp(self):
        self.root = Path(self.enterContext(TemporaryDirectory(dir=Path.cwd())))
        self.history = self.root / "history"
        self.configs = {c: ("aa" * 16, ["field"]) for c in cs.RELEASE_CONFIGS}
        for tag in (self.FIRST, self.LATER):
            write_corpus(self.history, tag, self.configs)
        cs.require_release_history(self.history, published={self.LATER})

    def gate(self, tag, *options):
        report = self.root / "report.json"
        def fake_exe(rel, e, d):
            p = Path(e["path"])
            name = p.name
            exe_dir = self.root / "exes" / rel / name
            exe = put(exe_dir / "xenogears", b"")
            put(exe_dir / "xenogears.xgschema", EMPTY_SCHEMA_BYTES)
            return exe
        argv = ["state_compat.py", "--corpora", str(self.history), "--release", tag, "--offline",
                "--work", str(self.root / "runs"), "--jobs", "1", "--report", str(report), *options]
        with patch.object(sys, "argv", argv), patch("sys.stdout", new_callable=io.StringIO) as out, \
                patch.object(state_compat, "run", functools.partial(state_compat.run, out=out)), \
                patch.object(cs.ReleaseCache, "executable", side_effect=fake_exe), \
                patch.object(cs, "image_id", return_value="aa" * 16), \
                patch.object(cs, "check_load", return_value=cs.Loaded(True, [], [], "converted")) as load:
            code = state_compat.main()
        return code, out.getvalue(), json.loads(report.read_text()), load

    def test_wrong_release_fails_before_replay(self):
        wrong = str(self.history / self.FIRST)
        for history in (("--require-history",), ()):
            for direction in ((), ("--forward-only",), ("--backward-only",)):
                with self.subTest(history=history, direction=direction):
                    code, out, report, load = self.gate(self.LATER, "--new-corpus", wrong, *history, *direction)
                    load.assert_not_called()
                    self.assertEqual(code, 1, out)
                    self.assertIn("FAILED", out)
                    self.assertNotIn("vacuous pass", out)
                    self.assertIn(wrong, out)
                    self.assertIn(self.FIRST, out.replace(wrong, ""))
                    self.assertIn(self.LATER, out)
                    self.assertFalse(report["passed"])
                    self.assertTrue(report["errors"])
                    self.assertEqual(report["earlier"], [])
                    self.assertEqual(report["loads"], 0)

    def test_matching_release_loads_every_configuration_both_ways(self):
        own = self.history / self.LATER
        staged = shutil.copytree(own, self.root / "candidate")
        for options in ((), ("--new-corpus", str(own)), ("--new-corpus", str(staged))):
            with self.subTest(options=options):
                code, out, report, load = self.gate(self.LATER, "--require-history", *options)
                self.assertEqual(code, 0, out)
                self.assertEqual(report["earlier"], [self.FIRST])
                self.assertEqual(load.call_count, 8)
                self.assertCountEqual([(r["direction"], r["case"]) for r in report["results"]],
                                      [(d, f"{c}/field") for d in ("forward", "backward") for c in self.configs])

    def test_first_release_is_vacuous(self):
        code, out, report, load = self.gate(self.FIRST, "--require-history")
        self.assertEqual(code, 0, out)
        self.assertIn("vacuous pass", out)
        self.assertEqual(report["earlier"], [])
        load.assert_not_called()

    def test_stand_in_uses_its_corpus_creation_time(self):
        for name, created in (("older", "01"), ("local", "02"), ("newer", "03")):
            write_corpus(self.history, name, self.configs, created=created)
        code, out, report, _ = self.gate("local")
        self.assertEqual(code, 0, out)
        self.assertEqual(report["earlier"], [self.FIRST, self.LATER, "older"])


class CandidateGateTest(TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(TemporaryDirectory(dir=Path.cwd())))
        self.history = self.root / "history"
        self.work = self.root / "runs"
        self.candidate = self.work / "new-corpus"
        write_corpus(self.history, cs.FIRST_CANONICAL_RELEASE,
                     {c: ("aa" * 16, ["f2", "f4"]) for c in cs.RELEASE_CONFIGS})

    def gate(self, *options):
        build = cs.Build("us", "original", self.root / "xenogears", empty_schema(self.root))
        report = self.root / "report.json"
        report.unlink(missing_ok=True)
        argv = ["state_compat.py", "--corpora", str(self.history), "--new", str(build.exe), "--offline",
                "--work", str(self.work), "--jobs", "1", "--keep", "--report", str(report), *options]
        with patch.object(sys, "argv", argv), patch("sys.stdout", new_callable=io.StringIO) as out, \
                patch.object(state_compat, "run", functools.partial(state_compat.run, out=out)), \
                patch.object(cs, "resolve_builds", return_value=[build]), \
                patch.object(cs.ReleaseCache, "executable", side_effect=lambda rel, e, d: Path(e["path"])), \
                patch.object(cs, "image_id", return_value="aa" * 16), \
                patch.object(cs, "check_load", return_value=cs.Loaded(True, [], [], "converted")):
            code = state_compat.main()
        return code, json.loads(report.read_text())

    def test_self_check_failure_survives_reuse(self):
        def make(builds, out, release, ids, *args, **kwargs):
            self.assertEqual(ids, ["f2", "f4"])
            write_corpus(out.parent, out.name, {"us-original": ("aa" * 16, ["f2"])}, canonical=False)
            manifest = cs.read_manifest(out)
            manifest["failed"] = [{"id": "us-original/f4", "why": "us-original/f4: different continuation"}]
            cs.write_json(out / "manifest.json", manifest)
            return manifest

        omitted = ["us-original/f4 (the new build: different continuation)"]
        for history in ((), ("--require-history",), ("--history", "latest"), ("--history", "representative")):
            with patch.object(cs, "make_corpus", side_effect=make) as maker:
                for reuse in (False, True):
                    with self.subTest(history=history, reuse=reuse):
                        supplied = ("--new-corpus", str(self.candidate)) if reuse else ()
                        code, report = self.gate("--case", "f2", "--case", "f4", *history, *supplied)
                        maker.assert_called_once()
                        self.assertCountEqual([(r["direction"], r["case"]) for r in report["results"]],
                                              [("forward", "us-original/f2"), ("forward", "us-original/f4"),
                                               ("backward", "us-original/f2")])
                        self.assertEqual(report["failed"], [])
                        self.assertEqual(code, 1 if history else 0, report["line"])
                        self.assertIs(report["passed"], not history)
                        self.assertEqual(report["left_out"], omitted)
                        self.assertEqual(report["errors"], omitted if history else [])

    def test_reused_failures_follow_the_build_and_case_selection(self):
        path = write_corpus(self.work, "new-corpus", {"us-original": ("aa" * 16, ["f2"]),
                                                     "jp-original": ("aa" * 16, ["f4"])}, canonical=False)
        manifest = cs.read_manifest(path)
        manifest["failed"] = [{"id": "us-original/f4", "why": "different continuation"},
                              {"id": "jp-original/f2", "why": "refused"}]
        cs.write_json(path / "manifest.json", manifest)
        options = ("--history", "latest", "--new-corpus", str(path))
        code, report = self.gate(*options, "--case", "f2")
        self.assertEqual(code, 0, report["line"])
        self.assertEqual(report["left_out"], [])
        code, report = self.gate(*options)
        self.assertEqual(code, 1, report["line"])
        self.assertEqual(report["left_out"], ["us-original/f4 (the new build: different continuation)"])

    def test_reused_manifest_without_failed(self):
        path = write_corpus(self.work, "new-corpus", {"us-original": ("aa" * 16, ["f2"])}, canonical=False)
        manifest = cs.read_manifest(path)
        del manifest["failed"]
        cs.write_json(path / "manifest.json", manifest)
        code, report = self.gate("--require-history", "--new-corpus", str(path))
        self.assertEqual(code, 0, report["line"])
        self.assertEqual(report["left_out"], [])


class LogSelectionTest(TestCase):
    def setUp(self):
        root = Path(self.enterContext(TemporaryDirectory(dir=Path.cwd())))
        history = root / "history"
        write_corpus(history, cs.FIRST_CANONICAL_RELEASE, {c: ("aa" * 16, ["field"]) for c in cs.RELEASE_CONFIGS})
        build = cs.Build("us", "original", root / "xenogears", empty_schema(root))
        self.report = root / "report.json"
        self.argv = ["state_compat.py", "--corpora", str(history), "--require-history", "--new", str(build.exe),
                     "--forward-only", "--offline", "--work", str(root / "runs"), "--discs", str(root / "discs"),
                     "--jobs", "1", "--report", str(self.report)]
        self.resolve = self.enterContext(patch.object(cs, "resolve_builds", return_value=[build]))
        self.executable = self.enterContext(patch.object(cs.ReleaseCache, "executable"))
        self.enterContext(patch.object(cs, "image_id", return_value="bb" * 16))
        self.mode = 1
        self.game = self.enterContext(patch.object(cs, "run_game", side_effect=self.reader))

    def reader(self, exe, out, image, quit_at, env):
        (out / "port.log").write_text(CheckLoadTest.LOADED)
        (out / "invariants.log").write_text(f"v 1001 m 1 gs 1\nv 1002 m {self.mode} gs 2\n")
        (out / "sweep.log").write_text("F 1001 0\n")
        return 0

    def gate(self, *options):
        self.report.unlink(missing_ok=True)
        with patch.object(sys, "argv", [*self.argv, *options]), patch("sys.stdout", new_callable=io.StringIO) as out, \
                patch.object(state_compat, "run", functools.partial(state_compat.run, out=out)):
            code = state_compat.main()
        return code, json.loads(self.report.read_text())

    def test_invalid_logs_fail_before_replay(self):
        for logs in ("invariant", "", "invariant,sweep", ",,", "sweep,invariant"):
            with self.subTest(logs=logs), patch("sys.stderr", new_callable=io.StringIO) as err, \
                    patch.object(cs, "require_release_history", wraps=cs.require_release_history) as history, \
                    patch.object(cs, "check_load", wraps=cs.check_load) as load:
                with self.assertRaises(SystemExit) as caught:
                    self.gate("--logs", logs)
                self.assertEqual(caught.exception.code, 2)
                self.assertIn("--logs", err.getvalue())
                if "invariant" in logs:
                    self.assertRegex(err.getvalue(), r"\binvariant\b")
                history.assert_not_called()
                self.resolve.assert_not_called()
                self.executable.assert_not_called()
                load.assert_not_called()
                self.game.assert_not_called()

    def test_selected_logs_reach_check_load(self):
        for options, expected in (
            ((), ("invariants", "sweep")),
            (("--logs", "invariants"), ("invariants",)),
            (("--logs", "sweep"), ("sweep",)),
            (("--logs", "invariants,sweep"), ("invariants", "sweep")),
            (("--logs", ",sweep,"), ("sweep",)),
            (("--logs", "sweep,,invariants,sweep"), ("sweep", "invariants", "sweep")),
        ):
            with self.subTest(options=options), patch.object(cs, "check_load", wraps=cs.check_load) as load:
                code, report = self.gate(*options)
                self.assertEqual(code, 0, report["line"])
                load.assert_called_once()
                self.assertEqual(load.call_args.args[6], expected)

    def test_changed_mode_at_vblank_1002_fails_with_invariants(self):
        self.mode = 2
        for options in ((), ("--logs", "invariants")):
            with self.subTest(options=options):
                code, report = self.gate(*options)
                self.assertEqual(code, 1, report["line"])
                self.assertEqual(report["loads"], 1)
                problems = report["results"][0]["problems"]
                self.assertEqual(len(problems), 1)
                self.assertIn("invariants: line 2", problems[0])
                self.assertIn("v 1002 m 1", problems[0])
                self.assertIn("v 1002 m 2", problems[0])
        code, report = self.gate("--logs", "sweep")
        self.assertEqual(code, 0, report["line"])
        self.assertEqual(report["results"][0]["lines"], [1])


class ScopedGateTest(TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.history = self.root / "history"
        self.work = self.root / "runs"
        self.tags = [cs.FIRST_CANONICAL_RELEASE, "v2026.12.03.1", "v2026.12.03.2"]
        self.builds = {"us-original": cs.Build("us", "original", self.root / "xenogears", empty_schema(self.root))}
        for tag in self.tags:
            path = write_corpus(self.history, tag, {c: ("aa" * 16, ["field"]) for c in cs.RELEASE_CONFIGS})
            manifest = cs.read_manifest(path)
            manifest["gate"] = {"earlier": self.tags[:self.tags.index(tag)]}
            cs.write_json(path / "manifest.json", manifest)
        self.new = write_corpus(self.work, "new-corpus", {"us-original": ("aa" * 16, ["field"])}, canonical=False)
        self.new_manifest = cs.read_manifest(self.new)

    def gate(self, **options):
        with patch.object(cs, "check_load", return_value=cs.Loaded(True, [], [], "converted")), \
                patch.object(cs, "make_corpus", return_value=self.new_manifest), \
                patch.object(cs.ReleaseCache, "executable", side_effect=lambda _rel, e, _d: Path(e["path"])), \
                patch.object(cs, "image_id", return_value="aa" * 16):
            return state_compat.run(self.history, new_builds=self.builds, work=self.work, keep=True, quiet=True,
                                    **options)

    def test_development_scope_selects_tags_and_both_directions(self):
        for options, tags in (({}, self.tags), ({"history": "latest"}, self.tags[-1:]),
                              ({"history": "representative"}, [self.tags[0], self.tags[-1]])):
            with self.subTest(options=options):
                result = self.gate(**options)
                self.assertTrue(result.passed, result.errors)
                self.assertEqual(result.earlier, tags)
                self.assertEqual({item["what"] for item in result.loads},
                                 {form.format(tag) for tag in tags for form in
                                  ("{} us-original/field -> new", "new us-original/field -> {}")})
                self.assertEqual(len(result.uncovered), 3)

    def test_scoped_mode_checks_selected_files_and_requires_recorded_history(self):
        middle = self.history / self.tags[1]
        put(middle / "us-original/field/slot1.xgs", b"changed")
        self.assertTrue(self.gate(history="latest").passed)
        with self.assertRaisesRegex(cs.CorpusError, "slot1.xgs changed"):
            cs.require_release_history(self.history)
        latest = self.history / self.tags[-1]
        slot = latest / "us-original/field/slot1.xgs"
        original = slot.read_bytes()
        put(slot, b"changed")
        result = self.gate(history="latest")
        self.assertFalse(result.passed)
        self.assertIn("slot1.xgs changed", result.errors[0])
        put(slot, original)
        (middle / "manifest.json").unlink()
        result = self.gate(history="latest")
        self.assertFalse(result.passed)
        self.assertIn(self.tags[1], result.errors[0])

    def test_scoped_mode_rejects_a_missing_direction(self):
        result = self.gate(history="latest", only=["wide-field"])
        self.assertFalse(result.passed)
        self.assertIn("each replay direction", result.errors[0])

    def test_scoped_mode_requires_both_directions_per_shared_configuration(self):
        self.builds["jp-original"] = cs.Build("jp", "original", self.root / "jp" / "xenogears", empty_schema(self.root))
        result = self.gate(history="latest")
        self.assertFalse(result.passed)
        self.assertIn("each replay direction for jp-original", result.errors[0])

    def test_scoped_mode_checks_files_and_writer_on_a_supplied_corpus(self):
        options = {"history": "latest", "new_corpus": self.new, "only": ["field"]}
        self.assertTrue(self.gate(**options).passed)
        self.new_manifest["configs"]["us-original"]["image_id"] = "bb" * 16
        cs.write_json(self.new / "manifest.json", self.new_manifest)
        result = self.gate(**options)
        self.assertFalse(result.passed)
        self.assertIn("us-original was not written by its candidate build", result.errors[0])
        (self.new / "us-original/field/pad.txt").unlink()
        result = self.gate(**options)
        self.assertFalse(result.passed)
        self.assertIn("us-original/field: no pad.txt", result.errors[0])

    def test_scoped_mode_rejects_a_release_run_or_single_direction(self):
        for options in ({"new_release": "v2026.12.03.3"}, {"directions": ("forward",)}):
            with self.subTest(options=options):
                result = self.gate(history="latest", **options)
                self.assertFalse(result.passed)
                self.assertIn("requires development builds and both replay directions", result.errors[0])


class AslrTest(TestCase):
    """--aslr (xg-89ft.12): the new builds' runs at random addresses, and a randomised writer's corpus read by its
    image."""

    LINE = "state: schema 0123456789abcdef (/b/xenogears.xgschema, image {}, load bias {:x}) read in 40 ms\n"

    def test_every_run_has_a_bias_of_its_own(self):
        r = state_compat.Randomised()
        self.assertIn("no run of the new builds named its load bias", r.problems()[0])
        r.biases = [0x55D1F2A00000, 0x5612AB400000, 0x7F3A5C400000]
        self.assertEqual(r.problems(), [])
        self.assertIn("3 runs of the new builds at 3 load biases (0x55d1f2a00000 to 0x7f3a5c400000)", r.line())
        r.biases.append(0)
        self.assertIn("1 run of the new builds at the link address", r.problems()[0])
        r.biases = [0x555555554000] * 3
        self.assertEqual(r.problems(), ["--aslr: 2 runs of the new builds at an address another run had: "
                                        "randomisation is off"])

    def test_the_runner_notes_each_runs_bias(self):
        r = state_compat.Randomised()
        b = cs.Build("us", "original", Path("/new/xenogears"), None)
        b.runner = r.runner(b)
        biases = iter([0x55D1F2A00000, None])

        def fake_run(exe, out, image, quit_at, env, *a, **k):
            self.assertEqual(exe, Path("/new/xenogears"))
            self.assertNotIn("XG_FIXED_ADDRESSES", env)
            bias = next(biases)
            put(out / "port.log", "" if bias is None else self.LINE.format("ab" * 16, bias))
            return 0

        with TemporaryDirectory() as t, patch.object(cs, "run_game", side_effect=fake_run):
            self.assertEqual(b.play(Path(t) / "a", Path("/disc.cue"), 10, {}), 0)
            self.assertEqual(b.play(Path(t) / "b", Path("/disc.cue"), 10, {}), 0)
        self.assertEqual((r.biases, r.silent), ([0x55D1F2A00000], 1))

    def test_aslr_requires_a_bias_for_each_forward_load(self):
        reader_id = "bb" * 16

        def fake_run(exe, out, image, quit_at, env):
            bias = next(biases)
            schema = "" if bias is None else self.LINE.format(reader_id, bias)
            put(out / "port.log", schema + CheckLoadTest.LOADED)
            for name in ("invariants.log", "sweep.log"):
                shutil.copyfile(Path(env["XG_PAD_SCRIPT"]).with_name(name), out / name)
            return 0

        duplicate = "--aslr: 1 run of the new builds at an address another run had: randomisation is off"
        link = "of the new builds at the link address (not position-independent, or not randomised)"
        missing = "of the new builds did not report a load bias"
        for values, errors in (
            ((0x1000, None), [f"--aslr: 1 run {missing}"]),
            ((0x1000, 0x2000), []),
            ((0x1000, 0x1000), [duplicate]),
            ((0x1000, 0), [f"--aslr: 1 run {link}"]),
            ((None, None), ["--aslr: no run of the new builds named its load bias (no state schema read)"]),
            ((None, 0, None, 0), [f"--aslr: 2 runs {missing}", f"--aslr: 2 runs {link}", duplicate]),
        ):
            with self.subTest(biases=values), TemporaryDirectory(dir=Path.cwd()) as t:
                root = Path(t)
                biases = iter(values)
                cases = [f"case{i}" for i in range(len(values))]
                write_corpus(root / "corpora", "v2026.12.0", {"us-original": ("aa" * 16, cases)})
                put(root / "build/CMakeCache.txt", "XG_VERSION:STRING=US\n")
                put(root / "build/xenogears", struct.pack("<16sH", b"\x7fELF", state_compat.sc.ET_DYN))
                put(root / "build/xenogears.xgschema", EMPTY_SCHEMA_BYTES)
                report = root / "report.json"
                argv = ["state_compat.py", "--aslr", "--forward-only", "--offline", "--new", str(root / "build"),
                        "--corpora", str(root / "corpora"), "--work", str(root / "work"), "--jobs", "1",
                        "--discs", str(root / "discs"), "--report", str(report)]
                with patch.object(sys, "argv", argv), patch("sys.stdout", new_callable=io.StringIO) as out, \
                        patch.object(state_compat, "run", functools.partial(state_compat.run, out=out)), \
                        patch.object(state_compat.sc, "randomisation_off", return_value=None), \
                        patch.object(cs, "image_id", return_value=reader_id), \
                        patch.object(cs, "run_game", side_effect=fake_run):
                    code = state_compat.main()
                result = json.loads(report.read_text())
                self.assertEqual([(r["direction"], r["ok"]) for r in result["results"]],
                                 [("forward", True)] * len(values), result["results"])
                self.assertEqual(code, 1 if errors else 0, out.getvalue())
                self.assertIs(result["passed"], not errors)
                self.assertCountEqual(result["errors"], errors)

    def test_a_randomised_writers_corpus_is_read_by_its_image(self):
        """A corpus whose writer ran at a random address and recorded no image (state_corpus.py release of a
        position-independent tarball): its build id is that address's, its schemas name the image."""
        with TemporaryDirectory() as t:
            root = Path(t)
            d = write_corpus(root / "corpora", "v2026.12.0", {"us-original": ("77" * 16, ["field"])})
            m = json.loads((d / "manifest.json").read_text())
            self.assertEqual(state_compat.writer_image(d, m, "us-original"), "77" * 16)  # (no image in the schema)
            text = (b'{"version": "us", "exe": "xenogears", "types": {}, "heap_types": {}, '
                    b'"image": {"format": "elf", "id": "' + b"aa" * 16 + b'"}}')
            (d / "us-original" / "schemas" / f"{'11' * 8}.xgschema").write_bytes(cs.sc.schema_file(text))
            self.assertEqual(state_compat.writer_image(d, m, "us-original"), "aa" * 16)
            m["configs"]["us-original"]["image_id"] = "cc" * 16  # (its own record first)
            self.assertEqual(state_compat.writer_image(d, m, "us-original"), "cc" * 16)
            new = write_corpus(root, "new", {"us-original": ("bb" * 16, ["field"])})
            builds = {"us-original": cs.Build("us", "original", Path("/new/xenogears"), empty_schema(root))}
            with patch.object(cs, "check_load", return_value=cs.Loaded(True, [], [], "converted")), \
                    patch.object(cs.ReleaseCache, "executable", side_effect=lambda rel, e, *a: Path(e["path"])), \
                    patch.object(cs, "image_id", return_value="aa" * 16):
                r = state_compat.run(root / "corpora", new, builds, work=root / "w", quiet=True,
                                     directions=("backward",))
            self.assertTrue(r.passed, r.line())

    def test_a_writer_away_from_its_link_address_records_its_image(self):
        """make_case of a position-independent writer run the plain way, no runner (state_corpus.py release of a
        Linux tarball, the gate's builds): its slot's build id holds its load bias, so the case records the
        image the game read its schema for; a writer at its link address (bias 0) is known by its build id
        alone; a run of another image than the executable's, or one that names none, is refused."""
        def writer(bias: int, image: str | None):
            def game(exe, out, disc, quit_at, env):
                states = Path(env["XG_STATE_DIR"])
                put(states / "slot1.xgs", BothEnginesTest.state(0))
                put(states / "schemas" / f"{'11' * 8}.xgschema", b"XGSCHEMA")
                put(out / "invariants.log", "v 1006 m 1 gs 1\nv 1007 m 1 gs 2\n")
                put(out / "port.log", (self.LINE.format(image, bias) if image else "")
                    + "state: saving slot1.xgs at vblank 1005\nstate: State saved (slot 1)\n")
                return 0
            header = {"build": "77" * 16, "image": bias, "mode": 1, "place": 2, "label": "Lahan", "vblank": 1005}
            return (patch.object(cs, "run_game", side_effect=game),
                    patch.object(cs.sc, "read_state", return_value=(header, b"")))

        def make(bias: int, image: str | None) -> dict:
            run, state = writer(bias, image)
            with run, state, patch.object(cs.sc, "exact_section", return_value=None), \
                    patch.object(cs.sc, "read_trailer", return_value={"schemaHash": "11" * 8, "safePoint": 0x101,
                                                                      "strings": {}}), \
                    patch.object(cs, "image_id", return_value="aa" * 16):
                return cs.make_case(cs.Build("us", "original", Path(t) / "xenogears", None), case, Path(t) / "work",
                                    None, verify=False)

        case = cs.find_cases(["f2"], "us")[0]
        with TemporaryDirectory() as t:
            rec = make(0x55D1F2A00000, "aa" * 16)
            self.assertEqual((rec["build"], rec["image_id"]), ("77" * 16, "aa" * 16))
            self.assertNotIn("image_id", make(0, "aa" * 16))
            with self.assertRaisesRegex(cs.CorpusError, "us-original/f2: .* ran b{32}, xenogears is a{32}"):
                make(0x7F3A5C400000, "bb" * 16)
            with self.assertRaisesRegex(cs.CorpusError, "no schema line names it; load bias 0x7f3a5c400000"):
                make(0x7F3A5C400000, None)

    def test_writer_uses_reported_save_vblank(self):
        def game(exe, out, disc, quit_at, env):
            self.assertEqual(env["XG_STATE_SLOT_SAVE"], "1000:1")
            self.assertEqual(quit_at, 1842)
            states = Path(env["XG_STATE_DIR"])
            put(states / "slot1.xgs", BothEnginesTest.state(0))
            put(states / "schemas" / f"{'11' * 8}.xgschema", b"XGSCHEMA")
            put(out / "port.log", f"state: saving {line}\nstate: State saved (slot 1)\n")
            put(out / "invariants.log", "v 1011 m 1 gs 1\n")
            put(out / "sweep.log", "F 1010 0\nF 1011 1\n")
            return 0

        case = cs.find_cases(["f2"], "us")[0]
        header = {"build": "77" * 16, "image": 0, "mode": 1, "place": 2, "label": "Lahan", "vblank": 1010}
        trailer = {"schemaHash": "11" * 8, "safePoint": 0x101, "strings": {}}
        with TemporaryDirectory() as t, patch.object(cs, "run_game", side_effect=game), \
                patch.object(cs.sc, "exact_section", return_value=None), \
                patch.object(cs.sc, "read_trailer", return_value=trailer), \
                patch.object(cs.sc, "read_state", return_value=(header, b"")):
            root = Path(t)
            build = cs.Build("us", "original", root / "xenogears", None)
            work = root / "work dir"
            slot = work / "w" / "states" / "slot1.xgs"
            for line in (
                "slot1.xgs at vblank 1010",
                f"{slot.as_posix()} at vblank 1010 (audio dump frame 1234)",
                f"{PureWindowsPath(slot)} at vblank 1010 (audio dump frame 1234), with the safe point of vblank 1005",
            ):
                with self.subTest(line=line):
                    rec = cs.make_case(build, case, work, None, verify=False)
                    self.assertEqual((rec["asked"], rec["vblank"]), (1000, 1010))
                    self.assertEqual((work / "out" / "sweep.log").read_text().splitlines(), ["F 1011 1"])
            for line in (
                "otherslot1.xgs at vblank 1010",
                "states/otherslot1.xgs at vblank 1010",
                "states/\nslot1.xgs at vblank 1010",
                "work dir/\nstates/slot1.xgs at vblank 1010",
            ):
                with self.subTest(line=line), self.assertRaisesRegex(cs.CorpusError, r"no slot saved \(asked at 1000\)"):
                    cs.make_case(build, case, work, None, verify=False)

    def test_writer_reports_wine_desktop_failure_before_saving(self):
        def game(out, image, quit_at, env):
            put(out / "port.log", "0228:0200:err:win:get_desktop_window failed to start explorer 1\n"
                                  "SDL_CreateWindow: Couldn't create window: File not found.\n")
            return 1

        with TemporaryDirectory() as t:
            build = cs.Build("us", "original", Path(t) / "game.exe", None, runner=game)
            with self.assertRaisesRegex(cs.CorpusError, "writer exited 1 .*SDL_CreateWindow.*Wine could not start"):
                cs.make_case(build, cs.find_cases(["f2"], "us")[0], Path(t) / "work", None, verify=False)

    def test_writer_nonzero_exit_fails_case(self):
        """A writer that exits non-zero fails the case even when its slot, schema and logs all look usable: only
        the exit code differs between the two runs."""
        def writer(code: int):
            def game(exe, out, disc, quit_at, env):
                states = Path(env["XG_STATE_DIR"])
                put(states / "slot1.xgs", BothEnginesTest.state(0))
                put(states / "schemas" / f"{'11' * 8}.xgschema", b"XGSCHEMA")
                put(out / "port.log", "state: saving slot1.xgs at vblank 1010\nstate: State saved (slot 1)\n")
                put(out / "invariants.log", "v 1011 m 1 gs 1\n")
                put(out / "sweep.log", "F 1010 0\nF 1011 1\n")
                return code
            return game

        case = cs.find_cases(["f2"], "us")[0]
        header = {"build": "77" * 16, "image": 0, "mode": 1, "place": 2, "label": "Lahan", "vblank": 1010}
        trailer = {"schemaHash": "11" * 8, "safePoint": 0x101, "strings": {}}

        def make(root: Path, code: int) -> dict:
            with patch.object(cs, "run_game", side_effect=writer(code)), \
                    patch.object(cs.sc, "exact_section", return_value=None), \
                    patch.object(cs.sc, "read_trailer", return_value=trailer), \
                    patch.object(cs.sc, "read_state", return_value=(header, b"")):
                build = cs.Build("us", "original", root / "xenogears", None)
                return cs.make_case(build, case, root / "work", None, verify=False)

        with TemporaryDirectory() as t:
            rec = make(Path(t), 0)
            self.assertEqual(rec["vblank"], 1010)
        with TemporaryDirectory() as t:
            root = Path(t)
            with self.assertRaises(cs.CorpusError) as caught:
                make(root, 1)
            self.assertEqual(str(caught.exception), "us-original/f2: the writer exited 1 "
                             "(state: saving slot1.xgs at vblank 1010; state: State saved (slot 1))")
            self.assertFalse((root / "work" / "out" / "slot1.xgs").exists())

    def test_writer_forced_out_at_its_quit_runs_again(self):
        """A busy host's quit watchdog ends the writer with status 1 after its last vblank, as it does a reader
        (check_load): it runs once more from a clean folder, and a second time out fails the case and says so."""
        case = cs.find_cases(["f2"], "us")[0]
        header = {"build": "77" * 16, "image": 0, "mode": 1, "place": 2, "label": "Lahan", "vblank": 1010}
        trailer = {"schemaHash": "11" * 8, "safePoint": 0x101, "strings": {}}
        saved = "state: saving slot1.xgs at vblank 1010\nstate: State saved (slot 1)\n"
        forced = saved + ("quit at: vblank 1842 (XG_QUIT_AT)\nxenogears: quit\n"
                          "xenogears: quit did not finish in time (stuck in: GPU shutdown), exiting now\n")
        hung = saved + ("xenogears: quit did not finish in time (stuck in: the game thread reaching a safe point), "
                        "exiting now\n")

        def make(root: Path, *runs: tuple[int, str]) -> tuple[dict | None, str, int, str]:
            left = list(runs)

            def game(exe, out, disc, quit_at, env):
                self.assertTrue(Path(env["XG_PAD_SCRIPT"]).is_file())
                self.assertFalse((out / "port.log").exists() or Path(env["XG_STATE_DIR"]).exists(),
                                 "a run again starts from a clean folder")
                code, log = left.pop(0)
                put(Path(env["XG_STATE_DIR"]) / "slot1.xgs", BothEnginesTest.state(0))
                put(Path(env["XG_STATE_DIR"]) / "schemas" / f"{'11' * 8}.xgschema", b"XGSCHEMA")
                put(out / "port.log", log)
                put(out / "invariants.log", "v 1011 m 1 gs 1\n" + ("" if code else "v 1012 m 1 gs 2\n"))
                put(out / "sweep.log", "F 1011 1\n")
                return code

            said = io.StringIO()
            with patch.object(cs, "run_game", side_effect=game), contextlib.redirect_stdout(said), \
                    patch.object(cs.sc, "exact_section", return_value=None), \
                    patch.object(cs.sc, "read_trailer", return_value=trailer), \
                    patch.object(cs.sc, "read_state", return_value=(header, b"")):
                try:
                    rec, why = cs.make_case(cs.Build("us", "original", root / "xenogears", None), case, root / "work",
                                            None, verify=False), ""
                except cs.CorpusError as error:
                    rec, why = None, str(error)
            return rec, why, len(runs) - len(left), said.getvalue()

        with TemporaryDirectory() as t:
            rec, why, runs, said = make(Path(t), (1, forced), (0, saved))
            self.assertEqual((why, runs), ("", 2))
            self.assertEqual((rec["vblank"], rec["invariants"]["lines"]), (1010, 2), "the second run's logs")
            self.assertEqual(said, "again us-original/f2: forced out at its quit (stuck in: GPU shutdown), "
                                   "so it runs once more\n")
        with TemporaryDirectory() as t:
            self.assertEqual(make(Path(t), (1, forced), (1, forced))[:3], (
                None, "us-original/f2: the writer exited 1 (twice forced out at its quit, stuck in: GPU shutdown)", 2))
        for code, log in ((1, saved), (130, hung)):  # its own failure, and one that never reached its quit
            with self.subTest(code=code), TemporaryDirectory() as t:
                rec, why, runs, said = make(Path(t), (code, log), (0, saved))
                self.assertEqual((rec, runs, said), (None, 1, ""))
                self.assertIn(f"the writer exited {code} (state: saving slot1.xgs", why)

    def test_writer_preserves_case_pad_script(self):
        """The case directory keeps exactly the pad script the writer launched with: the reader replays that file,
        so a different path, seed or case, or a rewrite after launch, would replay other input."""
        case = cs.find_cases(["f2"], "us")[0]
        header = {"build": "77" * 16, "image": 0, "mode": 1, "place": 2, "label": "Lahan", "vblank": 1010}
        trailer = {"schemaHash": "11" * 8, "safePoint": 0x101, "strings": {}}
        launched = []
        with TemporaryDirectory() as t:
            root = Path(t)
            work = root / "work"
            expected_path = root / "expected" / "pad.txt"
            expected_path.parent.mkdir()
            cs.write_pad(case, expected_path)
            expected = expected_path.read_bytes()

            def game(exe, out, disc, quit_at, env):
                pad = Path(env["XG_PAD_SCRIPT"])
                self.assertTrue(pad.is_absolute())
                self.assertEqual(pad, work / "out" / "pad.txt")
                launched.append(pad.read_bytes())
                states = Path(env["XG_STATE_DIR"])
                put(states / "slot1.xgs", BothEnginesTest.state(0))
                put(states / "schemas" / f"{'11' * 8}.xgschema", b"XGSCHEMA")
                put(out / "port.log", "state: saving slot1.xgs at vblank 1010\nstate: State saved (slot 1)\n")
                put(out / "invariants.log", "v 1011 m 1 gs 1\n")
                put(out / "sweep.log", "F 1010 0\nF 1011 1\n")
                return 0

            with patch.object(cs, "run_game", side_effect=game) as run, \
                    patch.object(cs.sc, "exact_section", return_value=None), \
                    patch.object(cs.sc, "read_trailer", return_value=trailer), \
                    patch.object(cs.sc, "read_state", return_value=(header, b"")):
                build = cs.Build("us", "original", root / "xenogears", None)
                rec = cs.make_case(build, case, work, None, verify=False)
            self.assertEqual(run.call_count, 1)
            self.assertEqual(len(launched), 1)
            self.assertEqual((rec["asked"], rec["vblank"]), (1000, 1010))
            at_launch = launched[0]
            self.assertTrue(at_launch)
            rows = [line.split() for line in at_launch.decode().splitlines() if line.strip()]
            self.assertTrue(all(len(r) == 2 for r in rows), rows[:4])
            self.assertGreaterEqual(int(rows[0][0]), 400)
            self.assertTrue(any(b != "0000" for _, b in rows))
            self.assertTrue(any(b == "0000" for _, b in rows))
            self.assertEqual(at_launch, expected)
            self.assertEqual((work / "out" / "pad.txt").read_bytes(), at_launch)

    def test_the_mode_takes_only_position_independent_builds(self):
        with TemporaryDirectory() as t:
            exe = put(Path(t) / "b" / "xenogears", b"\x7fELF\x02\x01\x01" + bytes(9) + (2).to_bytes(2, "little")
                      + bytes(46))
            put(Path(t) / "b" / "state_schema.json", schema_of("us"))
            out = io.StringIO()
            with patch.object(sys, "argv", ["state_compat.py", "--aslr", "--new", str(exe.parent),
                                            "--corpora", str(Path(t) / "none")]), \
                    patch.object(state_compat.sc, "randomisation_off", return_value=None), \
                    patch("sys.stdout", out):
                self.assertEqual(state_compat.main(), 1)
            self.assertIn("is not position-independent", out.getvalue())


class CorpusReplacementTest(TestCase):
    TAG = "v2099.01.0"
    COMMANDS = ("make", "release", "pending")
    SLOTS = ("us-original/field/slot1.xgs", "us-original/menu/slot1.xgs")

    def existing(self, command: str) -> Path:
        root = Path(self.enterContext(TemporaryDirectory()))
        name = f".{self.TAG}.pending" if command == "pending" else self.TAG
        return write_corpus(root / "corpora", name, {"us-original": ("aa" * 16, ["field", "menu"])})

    @staticmethod
    def files(folder: Path) -> dict[str, bytes]:
        return {p.relative_to(folder).as_posix(): p.read_bytes() for p in folder.rglob("*") if p.is_file()}

    def replace(self, command: str, dest: Path) -> tuple[int, str]:
        """Run both commands through make_corpus with two synthetic cases and a passing gate."""
        root = dest.parent.parent
        folder = root / "build"
        exe = put(folder / "xenogears", "build")
        builds = [cs.Build(region, engine, exe, folder / "schema", both=True, both_releases=True)
                  for region in ("us", "jp") for engine in cs.ENGINES]
        if command == "make":
            args = [str(folder), str(dest)]
        else:
            cache = root / "cache"
            archive = put(cache / self.TAG / cs.tarball_name(self.TAG), "archive")
            cs.write_json(archive.parent / "verified.json", {"sha256": cs.sha256(archive)})
            args = ["release", self.TAG, "--corpora", str(dest.parent), "--cache", str(cache),
                    "--assets-from", str(root / "assets")]
            if command == "pending":
                args += ["--gate", "--defer-admission"]

        def make_case(build, case, work, discs, verify):
            rec = case_rec(build.config, case.id, build="bb" * 16)
            slot = put(work / "out" / "slot1.xgs", f"new {rec['id']}")
            for name in ("pad.txt", "invariants.log", "sweep.log"):
                put(slot.parent / name, f"new {name}")
            put(work / "schema" / f"{rec['schema']}.xgschema", "new schema")
            return {**rec, "label": "", "asked": 1000, "safe_point_hex": "0x100", "seconds": 0.0,
                    "slot_bytes": slot.stat().st_size, "slot_sha256": cs.sha256(slot),
                    "invariants": {"lines": 1}, "sweep": {"lines": 1}, "verified": {"how": "raw"}}

        with patch.dict(os.environ, XG_CORPUS_WORK=str(root)), \
                patch.object(cs.ReleaseCache, "unpacked", return_value=folder), \
                patch.object(cs, "resolve_builds", return_value=builds), \
                patch.object(cs, "find_cases", return_value=cs.find_cases(["field", "menu"])), \
                patch.object(cs, "make_case", make_case), patch.object(cs, "git_rev", return_value=""), \
                patch.object(state_compat, "run", return_value=state_compat.Result(root)), \
                patch("sys.stdout", new_callable=io.StringIO), patch("sys.stderr", new_callable=io.StringIO) as err:
            code = cs.main([*args, "--replace", "--jobs", "1"])
        return code, err.getvalue()

    def test_install_failure_restores_the_old_corpus(self):
        for command in self.COMMANDS:
            with self.subTest(command=command):
                dest = self.existing(command)
                old = self.files(dest)
                rename = Path.rename
                failed = False

                def fail_install(src, target):
                    nonlocal failed
                    if target == dest and not failed:
                        failed = True
                        raise OSError("install failed")
                    return rename(src, target)

                with patch.object(Path, "rename", fail_install):
                    code, err = self.replace(command, dest)
                self.assertEqual(code, 1, err)
                self.assertIn("state_corpus:", err)
                self.assertIn("install failed", err)
                self.assertNotIn("Traceback", err)
                self.assertEqual(self.files(dest), old)

    def test_cannot_move_the_old_corpus_aside(self):
        dest = self.existing("make")
        old = self.files(dest)
        rename = Path.rename

        def fail_aside(src, target):
            if src == dest:
                raise OSError("move aside failed")
            return rename(src, target)

        with patch.object(Path, "rename", fail_aside):
            code, err = self.replace("make", dest)
        self.assertEqual(code, 1, err)
        self.assertIn("state_corpus:", err)
        self.assertIn("move aside failed", err)
        self.assertEqual(self.files(dest), old)
        self.assertEqual(list(dest.parent.iterdir()), [dest])

    def test_failed_restore_names_the_intact_backup_and_spares_an_earlier_one(self):
        dest = self.existing("make")
        old = self.files(dest)
        earlier = dest.with_name(f".{dest.name}.old-0")
        earlier.mkdir()  # A rename could silently overwrite an empty directory.
        rename = Path.rename

        def fail_both(src, target):
            if target == dest:
                raise OSError("restore failed" if self.files(src) == old else "install failed")
            return rename(src, target)

        with patch.object(Path, "rename", fail_both):
            code, err = self.replace("make", dest)
        self.assertEqual(code, 1, err)
        self.assertIn("state_corpus:", err)
        self.assertIn("install failed", err)
        self.assertIn("restore failed", err)
        self.assertFalse(dest.exists())
        self.assertEqual(list(earlier.iterdir()), [])
        backup, = set(dest.parent.iterdir()) - {earlier}
        self.assertIn(str(backup), err)
        self.assertEqual(self.files(backup), old)
        self.assertEqual(cs.corpora(dest.parent), [])

    def test_interrupt_after_moving_the_old_corpus_restores_it(self):
        dest = self.existing("make")
        old = self.files(dest)
        rename = Path.rename

        def interrupt(src, target):
            result = rename(src, target)
            if src == dest:
                raise KeyboardInterrupt
            return result

        with patch.object(Path, "rename", interrupt), self.assertRaises(KeyboardInterrupt):
            self.replace("make", dest)
        self.assertEqual(self.files(dest), old)
        self.assertEqual(list(dest.parent.iterdir()), [dest])

    def test_new_corpus_survives_cleanup(self):
        for command in self.COMMANDS:
            for fail_cleanup in (False, True):
                with self.subTest(command=command, fail_cleanup=fail_cleanup):
                    dest = self.existing(command)
                    old = self.files(dest)
                    new = {}
                    rename, rmtree = Path.rename, shutil.rmtree

                    def install(src, target):
                        if target == dest:
                            new.update(self.files(src))
                        return rename(src, target)

                    def cleanup(path, *args, **kwargs):
                        slot = Path(path) / self.SLOTS[0]
                        if fail_cleanup and slot.is_file() and slot.read_bytes() == old[self.SLOTS[0]]:
                            slot.unlink()
                            raise OSError("cleanup failed")
                        return rmtree(path, *args, **kwargs)

                    with patch.object(Path, "rename", install), patch.object(shutil, "rmtree", cleanup):
                        code, err = self.replace(command, dest)
                    self.assertEqual(code, 0, err)
                    for name in ("manifest.json", *self.SLOTS):
                        self.assertNotEqual(new[name], old[name])
                    self.assertEqual(self.files(dest), new)
                    self.assertEqual(cs.check_corpus(dest), [])
                    self.assertEqual(list(dest.parent.parent.glob("state-corpus-*")), [])
                    leftovers = set(dest.parent.iterdir()) - {dest}
                    if fail_cleanup:
                        self.assertEqual(len(leftovers), 1)
                        leftover = leftovers.pop()
                        self.assertTrue(leftover.name.startswith("."))
                        self.assertEqual(self.files(leftover), {k: v for k, v in old.items() if k != self.SLOTS[0]})
                        self.assertIn("state_corpus:", err)
                        self.assertIn(str(leftover), err)
                        self.assertIn("cleanup failed", err)
                    else:
                        self.assertFalse(leftovers)
                        self.assertEqual(err, "")


class KeptExecutablesTest(TestCase):
    """Executables that are no asset (JP, for the gate only) live in their release's corpus:
    state_corpus.py release --build keeps them there, state_compat.py runs them from there."""
    TAG = "v2099.01.0"
    FOUR_PART_IMAGE = b"\x7fELF synthetic four-part archive image"

    def tarball(self, d: Path, region: str, off: bool = False, both: bool = True, enhanced_schema: bool = True) -> Path:
        """A region's release tarball: one executable with both engines and each engine's schema (both), or
        as the releases before it were, an executable per engine."""
        name = cs.tarball_name(self.TAG)
        d.mkdir(parents=True, exist_ok=True)
        exe = b"\x7fELF " + region.encode() + (cs.OFF_TEXT if off else b"")
        files = {"bin/xenogears": exe + (b" both" if both else b" original"),
                 "share/xenogears-pc/xenogears.xgschema": b"XGSCHEMA " + region.encode()}
        if not both:
            files["bin/xenogears-enhanced"] = exe + b" enhanced"
        if enhanced_schema:
            files["share/xenogears-pc/xenogears-enhanced.xgschema"] = b"XGSCHEMA " + region.encode()
        make_tarball(d / name, name.removesuffix(".tar.gz"), files)
        (d / f"{name}.sha256").write_text(f"{cs.sha256(d / name)}  {name}\n")
        return d / name

    def release(self, root: Path, *more: str, gate_passes: bool | None = None,
                rehearsal: bool = True) -> tuple[int, str]:
        """state_corpus.py release with the game left out: make_corpus writes a manifest of the builds it is given,
        the gate's verdict is given."""
        made = []

        def fake_make(builds, out, release, *a, **k):
            made.append([b.config for b in builds])
            out.mkdir(parents=True)
            m = {"format": cs.FORMAT, "kind": "xenogears-pc state corpus", "release": release, "canonical": False,
                 "created": "", "order": cs.release_order(release), "run": 600, "cases": [], "failed": [],
                 "configs": {b.config: {"region": b.region, "engine": b.engine, "build": "aa" * 16,
                                        "executable": b.source.get("executable")} for b in builds}}
            cs.write_json(out / "manifest.json", m)
            return {**m, "bytes": 0, "seconds": 0.0}

        verdict = state_compat.Result(root)
        if gate_passes is False:
            verdict.loads = [{"ok": False, "direction": "forward", "what": "x", "problems": ["exit -11"]}]
        else:
            verdict.vacuous = "no canonical release yet"
        schema_version = cs.schema_version

        def fixture_schema_version(path):
            data = path.read_bytes()
            if data.startswith(b"XGSCHEMA "):  # older fixtures use a text marker
                return "jp" if data.endswith(b"jp") else "us"
            return schema_version(path)

        with patch.object(cs, "schema_version", side_effect=fixture_schema_version), \
                patch.object(cs, "make_corpus", side_effect=fake_make), \
                patch.object(state_compat, "run", return_value=verdict) as gate, \
                patch("sys.stdout", new_callable=io.StringIO) as out, patch("sys.stderr", new_callable=io.StringIO) as err:
            source = ["--assets-from", str(root / "assets")] if rehearsal else [
                "--tarball", str(root / "assets" / self.TAG / cs.tarball_name(self.TAG))]
            code = cs.main(["release", self.TAG, *source, "--cache", str(root / "cache"),
                            "--corpora", str(root / "corpora"), *more, *(["--gate"] if gate_passes is not None else [])])
        self.made, self.gate = made, gate
        return code, out.getvalue() + err.getvalue()

    def four_part_tarball(self, d: Path, *, missing: str | None = None, wrong: str | None = None):
        name = cs.tarball_name(self.TAG)
        path = d / name
        path.parent.mkdir(parents=True)
        schemas = {}
        for region in ("us", "jp"):
            for engine, stem in cs.ENGINES.items():
                config = f"{region}-{engine}"
                suffix = "-jp" if region == "jp" else ""
                rel = f"share/{cs.PACKAGE}/{stem}{suffix}.xgschema"
                if config != missing:
                    version = "us" if config == wrong else region
                    schemas[config] = (rel, cs.sc.schema_file(json.dumps(
                        {"version": version, "engine": engine}).encode()))
        image = self.FOUR_PART_IMAGE
        make_tarball(path, name.removesuffix(".tar.gz"), {"bin/xenogears": image, **dict(schemas.values())})
        path.with_name(name + ".sha256").write_text(f"{cs.sha256(path)}  {name}\n")
        return path, image, schemas

    def test_one_four_part_tarball_is_kept_and_reopens_each_part(self):
        with TemporaryDirectory() as t, patch("state_schema.sections", return_value={
                "xgjodata_main": (1, 2), "xgjedata_main": (2, 3),
        }), patch.object(cs, "run_game", return_value=0) as run:
            root = Path(t)
            archive, image, schemas = self.four_part_tarball(root / "assets" / self.TAG)
            code, said = self.release(root, "--tarball", str(archive), gate_passes=True)
            self.assertEqual(code, 0, said)
            self.assertEqual(self.made, [list(schemas)])
            builds, files = cs.other_build(self.TAG, str(archive), cs.ReleaseCache(root / "extra-cache"))
            self.assertEqual([b.config for b in builds], list(schemas))
            self.assertEqual(len({b.exe for b in builds}), 1)
            self.assertEqual(len(files), 2)  # one archive and its checksum
            for build in builds:
                rel, data = schemas[build.config]
                self.assertEqual(build.schema, build.exe.parent.parent / rel)
                self.assertEqual(build.schema.read_bytes(), data)

            corpus = root / "corpora" / self.TAG
            configs = cs.read_manifest(corpus)["configs"]
            self.assertEqual(set(configs), set(schemas))
            self.assertEqual(cs.check_corpus(corpus), [])
            shutil.rmtree(root / "assets")
            shutil.rmtree(root / "cache")
            cache = cs.ReleaseCache(root / "reopen", offline=True)
            images = set()
            for config, info in configs.items():
                with self.subTest(config=config):
                    record = info["executable"]
                    self.assertEqual(record["kind"], "tarball")
                    exe = cache.executable(self.TAG, record, corpus)
                    images.add(exe)
                    self.assertEqual(exe.read_bytes(), image)
                    build = cs.record_build(info, exe)
                    rel, data = schemas[config]
                    self.assertEqual(build.schema, exe.parent.parent / rel)
                    self.assertEqual(build.schema.read_bytes(), data)
                    region, engine = config.split("-")
                    out, disc = root / "run", root / f"{region}.cue"
                    self.assertEqual(build.play(out, disc, 10, {}), 0)
                    run.assert_called_with(exe, out, disc, 10, {
                        "XG_ENGINE": engine, "XG_RELEASE_PICK": region, "XG_ENGINE_PICK": engine,
                    })
            self.assertEqual(len(images), 1)
            exe = images.pop()
            for region in ("us", "jp"):
                selected = cs.resolve_builds(exe, region=region)
                self.assertEqual([b.config for b in selected], [f"{region}-{engine}" for engine in BOTH])

    def test_four_part_tarball_cannot_supply_a_missing_or_wrong_region_schema(self):
        for defect in ("missing", "wrong"):
            with self.subTest(defect=defect), TemporaryDirectory() as t, patch("state_schema.sections", return_value={
                    "xgjodata_main": (1, 2), "xgjedata_main": (2, 3),
            }):
                root = Path(t)
                archive, _, _ = self.four_part_tarball(root / "assets" / self.TAG, **{defect: "jp-enhanced"})
                code, said = self.release(root, "--tarball", str(archive), gate_passes=True)
                self.assertEqual(code, 1, said)
                self.assertEqual(self.made, [])
                expected = "writes no portable slots" if defect == "missing" else "needs builds for jp-enhanced"
                self.assertIn(expected, said)

    def assert_duplicate_tarball(self, root: Path, supplemental: Path, duplicates: str, *primary: str):
        def fixture_sections(exe):
            if exe.read_bytes() == self.FOUR_PART_IMAGE:
                return {"xgjodata_main": (1, 2), "xgjedata_main": (2, 3)}
            return {}

        with patch("state_schema.sections", side_effect=fixture_sections), \
                patch.object(cs, "run_game", side_effect=AssertionError("unexpected game launch")) as run:
            code, said = self.release(root, *primary, "--build", str(supplemental), gate_passes=True)
        self.assertEqual(code, 1, said)
        self.assertIn(f"--build {supplemental}: two builds of one configuration: "
                      f"{duplicates}\n", said)
        self.assertEqual(self.made, [])
        run.assert_not_called()

    def test_four_part_primary_rejects_a_duplicate_region_tarball(self):
        for region in ("us", "jp"):
            with self.subTest(region=region), TemporaryDirectory() as t:
                root = Path(t)
                primary, _, _ = self.four_part_tarball(root / "assets" / self.TAG)
                supplemental = self.tarball(root / "local", region)
                self.assert_duplicate_tarball(root, supplemental, f"{region}-enhanced, {region}-original",
                                              "--tarball", str(primary))

    def test_legacy_us_primary_rejects_a_duplicate_four_part_tarball(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            self.tarball(root / "assets" / self.TAG, "us", both=False)
            supplemental, _, _ = self.four_part_tarball(root / "local")
            self.assert_duplicate_tarball(root, supplemental, "us-enhanced, us-original")

    def test_four_part_primary_rejects_a_duplicate_four_part_tarball(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            primary, _, _ = self.four_part_tarball(root / "assets" / self.TAG)
            supplemental, _, _ = self.four_part_tarball(root / "local")
            self.assert_duplicate_tarball(root, supplemental, "jp-enhanced, jp-original, us-enhanced, us-original",
                                          "--tarball", str(primary))

    def test_a_jp_tarball_is_kept_in_the_corpus_and_read_from_there(self):
        self.check_a_kept_jp_tarball(both=True)

    def test_a_jp_tarball_of_a_release_with_two_executables_is_kept_and_read_as_before(self):
        self.check_a_kept_jp_tarball(both=False)

    def check_a_kept_jp_tarball(self, both: bool):
        """both: each region's tarball has one executable with both engines, so a region's two configurations
        name the same file and say that it holds both; else an executable per engine, and nothing more said."""
        with TemporaryDirectory() as t:
            root = Path(t)
            self.tarball(root / "assets" / self.TAG, "us", both=both)
            jp = self.tarball(root / "local", "jp", both=both)
            code, said = self.release(root, "--build", str(jp), gate_passes=True)
            self.assertEqual(code, 0, said)
            self.assertEqual(self.made, [["us-original", "us-enhanced", "jp-original", "jp-enhanced"]])
            corpus = root / "corpora" / self.TAG
            kept = corpus / "executables" / "jp" / jp.name
            self.assertEqual(kept.read_bytes(), jp.read_bytes())
            self.assertEqual((corpus / "executables/jp" / f"{jp.name}.sha256").read_text(),
                             (root / "local" / f"{jp.name}.sha256").read_text())
            m = cs.read_manifest(corpus)
            self.assertTrue(m["canonical"])
            rec = m["configs"]["jp-enhanced"]["executable"]
            self.assertEqual((rec["kind"], rec["kept"], rec["path"], rec["sha256"], rec.get("engines")),
                             ("tarball", f"executables/jp/{jp.name}",
                              "bin/xenogears" if both else "bin/xenogears-enhanced", cs.sha256(jp), BOTH if both else None))
            us = m["configs"]["us-original"]["executable"]
            self.assertEqual((us["kept"], us["path"], us.get("engines")),
                             (f"executables/us/{jp.name}", "bin/xenogears", BOTH if both else None))
            self.assertEqual({c: info["executable"]["path"] for c, info in m["configs"].items()}, {
                f"{region}-{engine}": "bin/xenogears" if both or engine == "original" else "bin/xenogears-enhanced"
                for region in ("us", "jp") for engine in BOTH})
            self.assertEqual(cs.check_corpus(corpus), [])
            # A later release's backward run: from the corpus alone (the local build and the cache gone).
            shutil.rmtree(root / "local")
            shutil.rmtree(root / "cache")
            cache = cs.ReleaseCache(root / "cache2", offline=True)
            exe = cache.executable(self.TAG, rec, corpus)
            self.assertEqual(exe.read_bytes(), b"\x7fELF jp both" if both else b"\x7fELF jp enhanced")
            self.assertEqual(cs.record_build(m["configs"]["jp-enhanced"], exe).engine_env(),
                             {"XG_ENGINE": "enhanced"} if both else {})
            exe = cache.executable(self.TAG, us, corpus)
            self.assertEqual(exe.read_bytes(), b"\x7fELF us both" if both else b"\x7fELF us original")
            self.assertEqual(cs.record_build(m["configs"]["us-original"], exe).engine_env(),
                             {"XG_ENGINE": "original"} if both else {})
            with self.assertRaisesRegex(cs.CorpusError, "no corpus was named"):
                cache.executable(self.TAG, rec)
            kept.write_bytes(b"other")
            with self.assertRaisesRegex(cs.CorpusError, "changed since its corpus was made"):
                cache.executable(self.TAG, rec, corpus)
            self.assertIn(f"jp-enhanced: executables/jp/{jp.name} changed", cs.check_corpus(corpus))

    def test_a_failed_gate_rejects_the_corpus_with_its_executables(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            self.tarball(root / "assets" / self.TAG, "us")
            jp = self.tarball(root / "local", "jp")
            code, said = self.release(root, "--build", str(jp), gate_passes=False)
            self.assertEqual(code, 1)
            self.assertIn("FAILS state-compat", said)
            self.assertFalse((root / "corpora" / self.TAG).exists())
            rejected = list((root / "corpora" / ".rejected").iterdir())
            self.assertEqual(len(rejected), 1)
            self.assertTrue((rejected[0] / "executables/jp" / jp.name).is_file())
            self.assertFalse(cs.read_manifest(rejected[0])["canonical"])

    def test_the_gate_samples_the_earlier_releases_only_when_asked(self):
        for more, sample, full, max_older, bwd in (
            ((), 0, 3, 0, -1),
            (("--sample", "8"), 8, 3, 0, -1),
            (("--sample", "8", "--full", "5"), 8, 5, 0, -1),
            (("--sample", "4", "--full", "2", "--max-older", "4", "--backward-recent", "1"), 4, 2, 4, 1),
        ):
            with self.subTest(more=more), TemporaryDirectory() as t:
                root = Path(t)
                self.tarball(root / "assets" / self.TAG, "us")
                code, said = self.release(root, "--build", str(self.tarball(root / "local", "jp")), *more, gate_passes=True)
                self.assertEqual(code, 0, said)
                asked = self.gate.call_args.kwargs
                self.assertEqual((asked["sample"], asked["full"], asked["max_older"], asked["backward_recent"]),
                                 (sample, full, max_older, bwd))
                self.assertEqual(len(self.made[0]), 4)  # the release's own corpus: every configuration
        for gate, wrong in ((True, ("--sample", "-1")), (True, ("--sample", "8", "--full", "0")),
                            (True, ("--max-older", "-1")), (True, ("--backward-recent", "-2")),
                            (None, ("--sample", "8")), (None, ("--max-older", "4")),
                            (None, ("--backward-recent", "1"))):
            with self.subTest(wrong=wrong), TemporaryDirectory() as t, self.assertRaises(SystemExit):
                self.release(Path(t), *wrong, gate_passes=gate)

    def test_release_gate_requires_both_regions_and_every_case(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            self.tarball(root / "assets" / self.TAG, "us")
            code, said = self.release(root, gate_passes=True)
            self.assertEqual(code, 1, said)
            self.assertIn("needs builds for jp-enhanced, jp-original", said)
            self.assertEqual(self.made, [])
            code, said = self.release(root, "--case", "field", gate_passes=True)
            self.assertEqual(code, 1, said)
            self.assertIn("requires every corpus case", said)
            self.assertEqual(self.made, [])

    def test_release_gate_requires_both_engines_of_each_regions_executable(self):
        """One executable per region satisfies the gate with both of its schemas, and only with both: without its
        Enhanced schema it is the Original alone, and a release with an executable per engine needs both."""
        for us, jp, missing in (({}, {"enhanced_schema": False}, "jp-enhanced"),
                                ({"enhanced_schema": False}, {}, "us-enhanced"),
                                ({"both": False, "enhanced_schema": False}, {"both": False}, None)):
            with self.subTest(us=us, jp=jp), TemporaryDirectory() as t:
                root = Path(t)
                self.tarball(root / "assets" / self.TAG, "us", **us)
                code, said = self.release(root, "--build", str(self.tarball(root / "local", "jp", **jp)),
                                          gate_passes=True)
                self.assertEqual(code, 1, said)
                self.assertEqual(self.made, [])
                # (an Enhanced executable without its schema writes no portable slots: refused before the count)
                self.assertIn(f"needs builds for {missing}\n" if missing else
                              "xenogears-enhanced writes no portable slots", said)

    def test_production_gate_rejects_missing_published_history_before_recording(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            self.tarball(root / "assets" / self.TAG, "us")
            jp = self.tarball(root / "local", "jp")
            missing = "v2026.12.1"
            with patch.object(cs.ReleaseCache, "published_tags", return_value={missing}):
                code, said = self.release(root, "--build", str(jp), gate_passes=True, rehearsal=False)
            self.assertEqual(code, 1, said)
            self.assertIn("missing canonical release corpora", said)
            self.assertIn(missing, said)
            self.assertEqual(self.made, [])

    def test_production_gate_counts_only_public_releases(self):
        with TemporaryDirectory() as t:
            root, public = Path(t), {cs.FIRST_CANONICAL_RELEASE}
            self.tarball(root / "assets" / self.TAG, "us")
            jp = self.tarball(root / "local", "jp")
            for tag in (*public, "v2026.12.02.1"):
                write_corpus(root / "corpora", tag, {c: ("aa" * 16, ["field"]) for c in cs.RELEASE_CONFIGS})
            with patch.object(cs.ReleaseCache, "published_tags", return_value=public):
                code, said = self.release(root, "--build", str(jp), gate_passes=True, rehearsal=False)
            self.assertEqual(code, 0, said)
            self.assertEqual(self.gate.call_args.kwargs["published"], public)

    def test_production_gate_takes_a_list_of_the_public_releases(self):
        """The run before the tag has one list for all its checks: GitHub is not asked for another one in between."""
        with TemporaryDirectory() as t:
            root, public = Path(t), {cs.FIRST_CANONICAL_RELEASE}
            self.tarball(root / "assets" / self.TAG, "us")
            jp = self.tarball(root / "local", "jp")
            write_corpus(root / "corpora", cs.FIRST_CANONICAL_RELEASE, {c: ("aa" * 16, ["field"]) for c in cs.RELEASE_CONFIGS})
            (root / "public.json").write_text(json.dumps(sorted(public)))
            with patch.object(cs.ReleaseCache, "published_tags", side_effect=AssertionError("asked again")):
                code, said = self.release(root, "--build", str(jp), "--published", str(root / "public.json"), gate_passes=True,
                                          rehearsal=False)
            self.assertEqual(code, 0, said)
            self.assertEqual(self.gate.call_args.kwargs["published"], public)

    def test_what_a_build_given_must_be(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            self.tarball(root / "assets" / self.TAG, "us")
            jp = self.tarball(root / "local", "jp")
            other = root / "other" / cs.tarball_name("v2099.01.1")
            other.parent.mkdir()
            shutil.copyfile(jp, other)
            for args, said in ((["--build", str(other)], "not v2099.01.0's Linux tarball"),
                               (["--build", f"jp-original={jp}"], "give it alone"),
                               (["--build", str(root / "missing" / jp.name)], "no such tarball"),
                               (["--build", str(root / "assets" / self.TAG / jp.name)], "two builds of one configuration")):
                with self.subTest(args=args):
                    code, out = self.release(root, *args)
                    self.assertEqual(code, 1)
                    self.assertIn(said, out)
            (root / "local" / f"{jp.name}.sha256").write_text(f"{'0' * 64}  {jp.name}\n")
            code, out = self.release(root, "--build", str(jp))
            self.assertEqual((code, "does not match" in out), (1, True))
            off = self.tarball(root / "off", "jp", off=True)
            code, out = self.release(root, "--build", str(off))
            self.assertEqual((code, "writes no portable slots" in out), (1, True))
            self.assertFalse((root / "corpora" / self.TAG).exists())

    def test_a_build_folder_keeps_its_executable_and_schema(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            self.tarball(root / "assets" / self.TAG, "us")
            folder = root / "jp-build"
            folder.mkdir()
            (folder / "xenogears").write_bytes(b"\x7fELF jp dev build")
            (folder / "xenogears.xgschema").write_bytes(b"XGSCHEMA jp")
            code, said = self.release(root, "--build", f"jp-original={folder}")
            self.assertEqual(code, 0, said)
            corpus = root / "corpora" / self.TAG
            rec = cs.read_manifest(corpus)["configs"]["jp-original"]["executable"]
            self.assertEqual((rec["kind"], rec["path"]), ("kept", "executables/jp-original/bin/xenogears"))
            self.assertEqual((corpus / rec["schema"]["path"]).read_bytes(), b"XGSCHEMA jp")
            self.assertEqual(cs.check_corpus(corpus), [])
            exe = cs.ReleaseCache(root / "cache").executable(self.TAG, rec, corpus)
            self.assertEqual(exe, corpus / "executables/jp-original/bin/xenogears")
            self.assertEqual(exe.read_bytes(), b"\x7fELF jp dev build")
            self.assertEqual(cs.record_build(cs.read_manifest(corpus)["configs"]["jp-original"], exe).engine_env(), {})

    def test_a_build_folder_with_both_engines_keeps_each_configuration_taken(self):
        for taken, configs in (("", ["jp-original", "jp-enhanced"]), ("jp-enhanced=", ["jp-enhanced"])):
            with self.subTest(taken=taken), TemporaryDirectory() as t:
                root = Path(t)
                self.tarball(root / "assets" / self.TAG, "us")
                folder = root / "jp-build"
                put(folder / "CMakeCache.txt", "XG_VERSION:STRING=JP\nXG_ENGINE:STRING=both\n")
                put(folder / "xenogears", b"\x7fELF jp both engines")
                put(folder / "xenogears.xgschema", b"XGSCHEMA original jp")
                put(folder / "xenogears-enhanced.xgschema", b"XGSCHEMA enhanced jp")
                code, said = self.release(root, "--build", f"{taken}{folder}")
                self.assertEqual(code, 0, said)
                self.assertEqual(self.made, [["us-original", "us-enhanced", *configs]])
                corpus = root / "corpora" / self.TAG
                m = cs.read_manifest(corpus)
                self.assertEqual(cs.check_corpus(corpus), [])
                for config in configs:
                    engine = config.split("-")[1]
                    rec = m["configs"][config]["executable"]
                    # Under the configuration, as an install lays it out: the engine's schema under the name
                    # that engine looks for it by.
                    self.assertEqual((rec["kind"], rec["path"], rec["schema"]["path"], rec["engines"]), (
                        "kept", f"executables/{config}/bin/xenogears",
                        f"executables/{config}/share/xenogears-pc/{cs.ENGINES[engine]}.xgschema", BOTH))
                    self.assertEqual((corpus / rec["schema"]["path"]).read_bytes(), f"XGSCHEMA {engine} jp".encode())
                    exe = cs.ReleaseCache(root / "cache").executable(self.TAG, rec, corpus)
                    self.assertEqual(exe.read_bytes(), b"\x7fELF jp both engines")
                    self.assertEqual(cs.record_build(m["configs"][config], exe).engine_env(), {"XG_ENGINE": engine})
                self.assertEqual(sorted(p.name for p in (corpus / "executables").iterdir()), sorted(configs))

    def test_a_four_part_build_keeps_and_reopens_each_part(self):
        with TemporaryDirectory() as t, patch.object(cs, "run_game", return_value=0) as run:
            root = Path(t)
            folder = root / "build"
            put(folder / "CMakeCache.txt",
                "XG_VERSION:STRING=US\nXG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL=ON\n")
            image = b"\x7fELF synthetic four-part image"
            put(folder / "xenogears", image)
            schemas = {}
            for region in ("us", "jp"):
                for engine, stem in (("original", "xenogears"), ("enhanced", "xenogears-enhanced")):
                    name = stem + ("-jp" if region == "jp" else "") + ".xgschema"
                    data = cs.sc.schema_file(json.dumps({"version": region, "engine": engine}).encode())
                    put(folder / name, data)
                    schemas[f"{region}-{engine}"] = (name, data)

            cache = cs.ReleaseCache(root / "cache")
            builds, files = cs.other_build(self.TAG, str(folder), cache)
            corpus = root / "corpus"
            manifest = {
                "format": cs.FORMAT, "kind": "xenogears-pc state corpus", "release": self.TAG,
                "canonical": False, "order": cs.release_order(self.TAG), "cases": [],
                "configs": {b.config: {"region": b.region, "engine": b.engine, **b.source} for b in builds},
            }
            cs.keep_in_corpus(corpus, files, manifest)
            cs.write_json(corpus / "manifest.json", manifest)
            configs = cs.read_manifest(corpus)["configs"]
            self.assertEqual(set(configs), set(schemas))
            self.assertEqual(cs.check_corpus(corpus), [])
            for config, (name, data) in schemas.items():
                with self.subTest(config=config):
                    info = configs[config]
                    region, engine = config.split("-")
                    record = info["executable"]
                    exe = cache.executable(self.TAG, record, corpus)
                    self.assertEqual(exe.read_bytes(), image)
                    build = cs.record_build(info, exe)
                    out, disc = root / "run", root / f"{region}.cue"
                    self.assertEqual(build.play(out, disc, 10, {}), 0)
                    self.assertEqual(run.call_args.args[-1], {
                        "XG_ENGINE": engine, "XG_RELEASE_PICK": region, "XG_ENGINE_PICK": engine,
                    })
                with self.subTest(config=config, check="schema"):
                    expected = corpus / "executables" / config / "share" / cs.PACKAGE / name
                    self.assertEqual(corpus / record["schema"]["path"], expected)
                    self.assertEqual(build.schema, expected)
                    self.assertEqual(expected.read_bytes(), data)

    def test_a_kept_path_outside_the_corpus_is_refused(self):
        with TemporaryDirectory() as t:
            d = write_corpus(Path(t), "v2026.12.0", {"jp-original": ("aa" * 16, ["field"])})
            good = json.loads((d / "manifest.json").read_text())
            for executable in ({"kind": "kept", "path": "../../bin/sh", "sha256": "0"},
                               {"kind": "tarball", "tag": "v2026.12.0", "path": "bin/xenogears", "kept": "/etc/x.tar.gz"},
                               {"kind": "kept", "path": "jp-original/field/slot1.xgs"}):
                bad = {**good, "configs": {"jp-original": {**good["configs"]["jp-original"], "executable": executable}}}
                (d / "manifest.json").write_text(json.dumps(bad))
                with self.subTest(executable=executable), self.assertRaisesRegex(cs.CorpusError, "outside the corpus"):
                    cs.read_manifest(d)

    def test_the_gate_runs_an_earlier_release_from_its_corpus(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            earlier = write_corpus(root / "corpora", "v2026.12.0", {"jp-original": ("aa" * 16, ["field"])})
            m = json.loads((earlier / "manifest.json").read_text())
            m["configs"]["jp-original"]["executable"] = {"kind": "kept", "path": "executables/jp-original/bin/xenogears",
                                                        "sha256": "x"}
            (earlier / "manifest.json").write_text(json.dumps(m))
            new = write_corpus(root, "new", {"jp-original": ("bb" * 16, ["field"])})
            seen = []

            def executable(cache, rel, rec, corpus=None):
                seen.append(corpus)
                return Path("/kept/xenogears")

            builds = {"jp-original": cs.Build("jp", "original", Path("/new/xenogears"), empty_schema(root))}
            with patch.object(cs, "check_load", return_value=cs.Loaded(True, [], [], "converted")), \
                    patch.object(cs.ReleaseCache, "executable", executable), \
                    patch.object(cs, "image_id", return_value="aa" * 16):
                r = state_compat.run(root / "corpora", new, builds, work=root / "w", quiet=True,
                                     directions=("backward",))
            self.assertTrue(r.passed, r.line())
            self.assertEqual(seen, [earlier])


class FourPartGateTest(TestCase):
    """state_compat.py --new on a four-part build (XG_ENGINE=both, XG_BOTH_RELEASES=ON): every one of its four
    configurations is on the new side, and every run of it, and of an earlier four-part release, has its part
    picked (XG_RELEASE_PICK, XG_ENGINE_PICK). A one-region earlier release is asked only for its own region.
    Discovery, the corpus maker, the manifests' executable records and Build.play are the real ones; the game
    (run_game), a case's writer (make_case) and a load's comparison (check_load) are faked."""
    NEW = "bb" * 16
    FOUR = "aa" * 16  # the earlier four-part executable: one file, so one image for its four configurations
    ONE = "cc" * 16   # the earlier US-only executable with both engines
    CONFIGS = ["us-original", "us-enhanced", "jp-original", "jp-enhanced"]

    @staticmethod
    def picks(config: str) -> dict:
        region, engine = config.split("-")
        return {"XG_ENGINE": engine, "XG_RELEASE_PICK": region, "XG_ENGINE_PICK": engine}

    def test_new_four_part_build_covers_every_part_both_ways(self):
        with TemporaryDirectory() as t:
            root = Path(t)
            build = root / "build"
            put(build / "CMakeCache.txt", "XG_VERSION:STRING=US\nXG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL=ON\n")
            exe = put(build / "xenogears", b"\x7fELF synthetic four-part build")
            # Even this field-only run compares the heap tables of all four parts.
            def schema(region):
                return cs.sc.schema_file(json.dumps({"version": region, "heap_types": {}}).encode())

            for region, suffix in (("us", ""), ("jp", "-jp")):
                for name in cs.ENGINES.values():
                    put(build / f"{name}{suffix}.xgschema", schema(region))

            corpora = root / "corpora"
            one_exe, four_exe = Path("/earlier/us-only/bin/xenogears"), Path("/earlier/four-part/bin/xenogears")
            one = write_corpus(corpora, "v2099.01.0", {c: (self.ONE, ["field"]) for c in self.CONFIGS[:2]})
            four = write_corpus(corpora, "v2099.02.0", {c: (self.FOUR, ["field"]) for c in self.CONFIGS})
            for d, path, extra in ((one, one_exe, {}), (four, four_exe, {"both_releases": True})):
                m = json.loads((d / "manifest.json").read_text())
                for config, info in m["configs"].items():
                    next((d / config / "schemas").glob("*")).write_bytes(schema(info["region"]))
                    info["executable"] = {"kind": "local", "path": str(path), "engines": BOTH, **extra}
                (d / "manifest.json").write_text(json.dumps(m))

            runs = []  # (executable, environment) of every game run

            def run_game(exe, out, image, quit_at, env, *a, **k):
                runs.append((exe, env))
                return 0

            writers, loads = [], []

            def check_load(reader, corpus, rec, work, *a, same_install=False, **k):
                reader.play(work, root / "disc.cue", 1, {})  # (as check_load runs the reader)
                loads.append((corpus.name, same_install, reader.config, reader.exe, rec["id"], runs[-1][1]))
                return cs.Loaded(True, [], [], "converted")

            def make_case(b, case, work, discs, verify):
                """The writer's run and its self-check with the Build the corpus maker hands it (make_case's
                steps), and the files a case leaves."""
                work = Path(work)
                b.play(work / "w", root / "disc.cue", 1, {})
                writers.append((b.config, case.id, b.exe, runs[-1][1]))
                out = put(work / "out" / "slot1.xgs", b"slot").parent
                put(out / "pad.txt", "0 0000\n")
                put(out / "invariants.log", "v 1001 m 1 gs 1\n")
                put(out / "sweep.log", "F 1001 0\n")
                rec = {**case_rec(b.config, case.id, build=self.NEW), "label": "", "asked": 1000,
                       "safe_point_hex": "0x100", "slot_bytes": 4, "seconds": 0.0,
                       "slot_sha256": cs.sha256(out / "slot1.xgs"),
                       "invariants": {"lines": 1, "sha256": cs.sha256(out / "invariants.log")},
                       "sweep": {"lines": 1, "sha256": cs.sha256(out / "sweep.log")}}
                put(work / "schema" / f"{rec['schema']}.xgschema", b"XGSCHEMA")
                self.assertTrue(verify)
                got = cs.check_load(b, work / "corpus", rec, work / "v", discs)
                rec["verified"] = {"how": got.how, "seconds": 0.0}
                return rec

            images = {str(exe): self.NEW, str(one_exe): self.ONE, str(four_exe): self.FOUR}
            with patch.dict(os.environ, {"XG_CORPUS_WORK": str(root)}), \
                    patch.object(cs, "run_game", side_effect=run_game), \
                    patch.object(cs, "make_case", side_effect=make_case), \
                    patch.object(cs, "check_load", side_effect=check_load), \
                    patch.object(cs.ReleaseCache, "executable", side_effect=lambda rel, e, *a: Path(e["path"])), \
                    patch.object(cs, "image_id", side_effect=lambda path: images[str(path)]), \
                    patch.object(sys, "argv", ["state_compat.py", "--new", str(build), "--corpora", str(corpora),
                                               "--work", str(root / "w"), "--cache", str(root / "cache"),
                                               "--offline", "--case", "field", "--jobs", "1",
                                               "--report", str(root / "report.json")]), \
                    patch("sys.stdout", new_callable=io.StringIO) as said:
                code = state_compat.main()
            said = said.getvalue()
            self.assertEqual(code, 0, said)

            # 1. The new corpus: written by, and checked in, each of the four parts, that part picked.
            self.assertCountEqual(writers, [(c, "field", exe, self.picks(c)) for c in self.CONFIGS])
            self.assertCountEqual([x for x in loads if x[0] == "corpus"],
                                  [("corpus", False, c, exe, f"{c}/field", self.picks(c)) for c in self.CONFIGS])
            # 2. Forward: each earlier configuration loaded in the new build's same part, picked.
            self.assertCountEqual([x for x in loads if x[0].startswith("v") and not x[1]], [
                *[("v2099.01.0", False, c, exe, f"{c}/field", self.picks(c)) for c in self.CONFIGS[:2]],
                *[("v2099.02.0", False, c, exe, f"{c}/field", self.picks(c)) for c in self.CONFIGS]])
            # 3. Backward: the new states in the earlier four-part executable with their part picked, and in the
            # US-only one (run with its engine named, no release picked) only for US; JP listed as not covered.
            self.assertCountEqual([x for x in loads if x[1]], [
                *[("new-corpus", True, c, one_exe, f"{c}/field", {"XG_ENGINE": c.split("-")[1]})
                  for c in self.CONFIGS[:2]],
                *[("new-corpus", True, c, four_exe, f"{c}/field", self.picks(c)) for c in self.CONFIGS]])
            report = json.loads((root / "report.json").read_text())
            self.assertEqual(sorted(report["uncovered"]), [
                f"{c}: v2099.01.0 has no executable of it (backward not run)" for c in sorted(self.CONFIGS[2:])])
            self.assertIn("state-compat: 2 earlier canonical releases (v2099.01.0, v2099.02.0): "
                          "6 forward and 6 backward loads, all pass", said)


class ReleaseTest(TestCase):
    def test_raw_only_releases_are_allowed_before_the_canonical_baseline(self):
        for tag, expected in (("v2026.11.28", 0), (cs.FIRST_CANONICAL_RELEASE, 1), ("v2099.01.0", 1)):
            for both in (False, True):
                with self.subTest(tag=tag, both=both):
                    self.check_raw_only_release(tag, expected, both)

    def check_raw_only_release(self, tag: str, expected: int, both: bool):
        """both: the one executable has both engines (and both schemas): it is named once, for its two
        configurations."""
        with TemporaryDirectory() as t:
            root = Path(t)
            name = cs.tarball_name(tag)
            top = name.removesuffix(".tar.gz")
            (root / "assets" / tag).mkdir(parents=True)
            make_tarball(root / "assets" / tag / name, top, {
                "bin/xenogears": b"\x7fELF ..." + cs.OFF_TEXT + b"...",
                "share/xenogears-pc/xenogears.xgschema": b"XGSCHEMA",
                **({"share/xenogears-pc/xenogears-enhanced.xgschema": b"XGSCHEMA"} if both else {})})
            with patch.object(cs, "schema_version", return_value="us"), \
                    patch("sys.stdout", new_callable=io.StringIO) as out, patch("sys.stderr", new_callable=io.StringIO) as err:
                code = cs.main(["release", tag, "--assets-from", str(root / "assets"), "--cache", str(root / "cache"),
                                "--corpora", str(root / "corpora")])
            self.assertEqual(code, expected)
            self.assertIn(f"{tag}: xenogears writes no portable slots", out.getvalue() + err.getvalue())
            self.assertFalse((root / "corpora").exists())

    def test_the_reason_in_pieces_still_says_off(self):
        """The release builder's GCC copies stateportable.c's literal in pieces: its first 48 bytes from .rodata, the
        rest as immediates (an XG_DIST build of held "slots that other versions load come in a later r"
        and then other text). The start of it is enough; a build with portable slots has none of it."""
        with TemporaryDirectory() as t:
            exe = Path(t) / "xenogears"
            exe.write_bytes(b"\x7fELF ..." + cs.OFF_TEXT[:48] + b"there is no such ...")
            self.assertTrue(cs.portable_off(exe))
            exe.write_bytes(b"\x7fELF ... slots that other builds load ...")
            self.assertFalse(cs.portable_off(exe))


class SweepTest(TestCase):
    def test_repeat_only_named_cases(self):
        us, jp = [cs.Build(region, engine, Path("game"), Path("schema"))
                  for region, engine in (("us", "original"), ("jp", "enhanced"))]
        with (TemporaryDirectory() as t, patch.object(cs, "resolve_builds", return_value=[us, jp]),
              patch.object(cs, "disc_path", return_value=Path(__file__)),
              patch.object(sweep.sc, "randomisation_off", return_value=""),
              patch.object(sweep.sc, "position_independent", return_value=True),
              patch.object(cs.Build, "image_id"), patch.object(sweep.Randomised, "problems", return_value=[]),
              patch.object(sweep, "make_pack") as pack, patch.object(sweep, "replay", return_value="ok") as play,
              patch.object(sweep, "second_language", return_value="ok") as second,
              contextlib.redirect_stdout(io.StringIO()) as log, contextlib.redirect_stderr(io.StringIO()) as errors):
            argv = ["state_sweep.py", "build", "--work", t, "--jobs", "1", "--case", "pack/us-original/f240",
                    "--case", "second/jp-enhanced", "--case", "pack/us-original/f240"]
            with patch.object(sys, "argv", argv + ["--case", "other/jp-enhanced/no-such-case"]):
                self.assertEqual(sweep.main(), 1)
            self.assertIn("unknown sweep case: other/jp-enhanced/no-such-case", errors.getvalue())
            with patch.object(sys, "argv", argv):
                self.assertEqual(sweep.main(), 0)
            self.assertEqual([c.args[0] for c in pack.call_args_list], [us])
            self.assertEqual([c.args[0] for c in second.call_args_list], [jp])
            play.assert_called_once()
            build, case, profile, *_ = play.call_args.args
            self.assertEqual((build, case.id, profile), (us, "f240", "pack"))
            self.assertIn("ok   pack/us-original/f240:", log.getvalue())
            self.assertIn("ok   second/jp-enhanced:", log.getvalue())
            self.assertIn("2/2 after restart", log.getvalue())

    def test_text_sources_and_controls(self):
        for region, other in (("us", "jp"), ("jp", "us")):
            for profile, source in (("other", "other"), ("pack", f"pack:swap-{region}")):
                env = sweep.settings(profile, region, Path("packs"), None)
                for key in ("DIALOGUE", "NAMES", "BATTLE", "MENUS"):
                    self.assertEqual(env[f"XG_TEXT_{key}"], source)
                self.assertEqual(env["XG_TEXT_SECOND"], "disc")
                for d in "12":
                    self.assertEqual(env[f"XG_TEXT_OTHER_DISC{d}"], str(cs.disc_path(other, d)))
            extras = sweep.settings("extras", region, Path("packs"), None)
            self.assertNotIn("XG_TEXT_DIALOGUE", extras)
            self.assertEqual(extras["XG_REWIND"], "1")
            self.assertEqual("XG_JAPANESE_DISC2" in extras, region == "us")
            self.assertEqual({c.id for c in cs.find_cases(sweep.SAMPLE["other"], region)},
                             {"f4", "f406", "f423", "f389", "b-foot"})

    def test_pack_preserves_commands_and_window_headers(self):
        def export(out, image, quit_at, env):
            folder = Path(env["XG_PACK_DIR"]) / "test"
            put(folder / "pack.ini", "name=Test\nrelease=US\n")
            put(folder / "field.txt", "# Same\n@@ field/1/4/2 w=12 h=3\n<name 0> said <wait>あ\n")
            put(out / "port.log", "gametext: export done: 1 text\n")
            return 0

        with TemporaryDirectory() as t:
            work = Path(t)
            sweep.make_pack(SimpleNamespace(region="us", play=export), work, None)
            pack = work / "packs/swap-us"
            self.assertEqual((pack / "field.txt").read_text(),
                             "# Same\n@@ field/1/4/2 w=12 h=3\n<name 0> seod <wait>い\n")
            self.assertEqual((pack / "pack.ini").read_text(), "name=swap-us\nrelease=US\n")

    def test_slot_needs_the_requested_text(self):
        slot = Path("slot1.xgs")
        with patch.object(sweep.sc, "read_state", return_value=({"vblank": 753}, b"")), \
             patch.object(sweep.sc, "chunks") as chunks:
            chunks.return_value = [("gametext.bytes", 0, 0), ("gametextlines.entries", 0, 0)]
            with self.assertRaisesRegex(cs.CorpusError, "no translated text"):
                sweep.text_slot(slot, "pack")
            chunks.return_value = [("gametext.bytes", 0, 61), ("gametextlines.entries", 61, 0)]
            self.assertEqual(sweep.text_slot(slot, "pack"), 753)
            with self.assertRaisesRegex(cs.CorpusError, "unexpected saved lines"):
                sweep.text_slot(slot, "other")

    def test_raw_load_cannot_pass(self):
        with patch.object(cs, "make_case", return_value={"verified": {"how": "raw"}}) as make:
            with self.assertRaisesRegex(cs.CorpusError, "loaded raw"):
                sweep.replay(cs.Build("us", "original", Path("game"), None),
                             cs.find_cases(["f4"], "us")[0], "other", Path("work"), None)
            case = make.call_args.args[1]
            self.assertEqual(case.boot_env()["XG_FIELD"], "4")
            self.assertNotIn("XG_FIELD", case.reader_env())
            self.assertEqual(case.reader_env()["XG_TEXT_DIALOGUE"], "other")
            self.assertTrue(make.call_args.kwargs["verify"])


class CasesTest(TestCase):
    def test_cases(self):
        cases = cs.all_cases()
        for region in ("us", "jp"):
            ids = [c.id for c in cs.all_cases(region)]
            self.assertEqual(len(ids), len(set(ids)), region)  # one variant of each case per region
            self.assertEqual(len(ids), 35, region)
            self.assertEqual([c.id for c in cs.find_cases(["b-boss", "field"], region)], ["field", "b-boss"])
            self.assertEqual({c.region for c in cs.find_cases(["b-foot"], region)}, {region})
        ids = [c.id for c in cases]
        self.assertEqual(len({c.id for c in cs.FIELD_CASES}), 21)
        self.assertEqual({c.safe for c in cs.BATTLE_CASES}, {0x201})
        self.assertNotIn("movie", ids)
        for c in cases:
            self.assertFalse(set(dict(c.reader_env())) & set(cs.BOOT_KEYS))
        with self.assertRaisesRegex(cs.CorpusError, "unknown case"):
            cs.find_cases(["nope"])

    def test_battle_pad_waits_at_the_menu(self):
        with TemporaryDirectory() as t:
            c = cs.find_cases(["b-boss"], "us")[0]
            cs.write_pad(c, Path(t) / "pad.txt")
            presses = [line.split() for line in (Path(t) / "pad.txt").read_text().splitlines()]
            start = next(int(v) for v, b in presses if b == "0800")
            after = [int(v) for v, b in presses if int(v) > start + 8 and b != "0000"]
            self.assertGreaterEqual(after[0], c.asked)  # nothing pressed between Start and the save


if __name__ == "__main__":
    main()
