"""Exercise the untyped scan's engine selection without running the game."""

import gzip
import io
import json
import os
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager, redirect_stderr, redirect_stdout
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from unittest import TestCase, main
from unittest.mock import patch

import state_untyped as su


class EngineSelectionTest(TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)

    def build(self, folder, engine):
        folder.mkdir()
        exe = folder / ("xenogears-enhanced" if engine == "enhanced" else "xenogears")
        exe.write_bytes(b"\x7fELF\x02\x01\x01" + bytes(9) + b"\x03\x00" + bytes(46))
        (folder / "CMakeCache.txt").write_text(f"XG_ENGINE:STRING={engine}\nXG_VERSION:STRING=US\n")
        for name in ("original", "enhanced") if engine == "both" else (engine,):
            schema_dir = folder
            if engine == "both" and name == "enhanced":
                schema_dir = folder / "enhanced"
                schema_dir.mkdir()
            schema = {
                "version": "us", "exe": str(exe), "types": {}, "type_names": {name: "1"},
                "variables": [], "sections": {}, "regions": {}, "parts": [], "functions": [],
                "symbols": [["fixture", 1, 1, "t"]], "ro": [[1, 2, 0]],
            }
            (schema_dir / "state_schema.json").write_text(json.dumps(schema))
            (schema_dir / "state_schema.json.gz").write_bytes(gzip.compress(json.dumps(schema).encode()))
        return exe

    def scan(self, args, engine, executables, combined, error=None):
        work = self.root / "scan"
        report = self.root / "report.json"
        case = SimpleNamespace(id="fixture", disc="1", asked=2, boot_env=lambda: {})
        expected_env = engine if combined else None
        inherited_engine = "enhanced" if engine == "original" else "original"
        inherited_env = dict.fromkeys(("XG_ENGINE", "XG_ENGINE_PICK"), inherited_engine)
        # A real lock attempt must fail on the missing parent before it can wait.
        lock = self.root / "missing" / "gpu.lock"
        inherited_env["XG_GPU_LOCK"] = str(lock)
        launches, pairs, sources = [], [], []
        lock_events = []

        @contextmanager
        def gpu_locked():
            lock_events.append("enter")
            yield
            lock_events.append("exit")

        def child(command, *, env, stdout, cwd, **kwargs):
            lock_events.append("run")
            self.assertEqual(env.get("XG_ENGINE"), expected_env)
            self.assertNotIn("XG_ENGINE_PICK", env)
            self.assertEqual(Path(command[-2]), executables[cwd.parent.name])
            self.assertEqual(Path(command[-1]).name, Path(su.sc.DISCS["us1"]).name)
            launches.append(cwd.parent.name)
            states = Path(env["XG_STATE_DIR"])
            states.mkdir()
            (states / "slot1.xgs").touch()
            stdout.write("state: saving slot1.xgs at vblank 2\n")
            return SimpleNamespace(returncode=0)

        def pair(a, schema_a, b, schema_b, sites):
            for schema, side in ((schema_a, "a"), (schema_b, "b")):
                self.assertEqual(schema.type_names, {engine: "1"})
                self.assertEqual(schema.exe, executables[side])
            pairs.append(True)
            return SimpleNamespace(scan=lambda: [])

        def source(schema, roots):
            self.assertEqual(schema.type_names, {engine: "1"})
            self.assertEqual(roots[0], su.ROOT / ("engine/src" if engine == "enhanced" else "src"))
            sources.append(True)
            return []

        out = io.StringIO()
        with (
            patch.dict(os.environ, inherited_env),
            patch.dict(su._schemas, clear=True),
            patch.object(su.corpus, "find_cases", return_value=[case]),
            patch.object(su.corpus, "write_pad"),
            patch.object(su.sc, "read_trailer", return_value={"safePoint": 1}),
            patch.object(su.sc, "randomisation_off", return_value=None),
            patch.object(su.cn, "state_bias", side_effect=lambda p: 0x1000 if p.parents[1].name == "a" else 0x2000),
            patch.object(su.concurrent.futures, "ProcessPoolExecutor") as pool,
            patch.object(su.corpus.xgrun, "gpu_locked", gpu_locked),
            patch.object(su.subprocess, "run", side_effect=child),
            patch.object(su, "Pair", side_effect=pair),
            patch.object(su, "untyped_sites", side_effect=source),
            redirect_stdout(out),
        ):
            pool.side_effect = lambda workers, **kwargs: ThreadPoolExecutor(workers)
            status = su.main([*args, "--work", str(work), "--report", str(report), "--jobs", "1"])
            for name, value in inherited_env.items():
                self.assertEqual(os.environ[name], value)
        self.assertEqual(lock_events, ["enter", "run", "exit"] * len(launches))
        self.assertFalse(lock.parent.exists())
        if error:
            self.assertEqual(status, 1, out.getvalue())
            self.assertIn(error, out.getvalue())
            self.assertFalse(report.exists())
            self.assertEqual((launches, pairs, sources), ([], [], []))
        else:
            self.assertEqual(status, 0, out.getvalue())
            self.assertCountEqual(launches, ["a", "b"])
            self.assertEqual((len(pairs), len(sources)), (1, 1))
            result = json.loads(report.read_text())
            self.assertTrue(result["passed"])
            self.assertEqual(len(result["cases"]), 1)

    def fixed(self, engine, build_engine):
        executables = {side: self.build(self.root / side, build_engine) for side in ("a", "b")}
        config = f"us-{engine}"
        paths = tuple(exe.parent for exe in executables.values())
        with patch.dict(su.CONFIGS, {config: paths}):
            self.scan(["--config", config], engine, executables, build_engine == "both")

    def test_combined_original_fixed(self):
        self.fixed("original", "both")

    def test_combined_enhanced_fixed(self):
        self.fixed("enhanced", "both")

    def test_single_engine_default(self):
        self.fixed("enhanced", "enhanced")

    def test_fixed_config_rejects_engine_without_aslr(self):
        err = io.StringIO()
        with (
            patch.object(su, "site_findings") as scan,
            patch.object(su, "untyped_sites") as sites,
            patch.object(su.subprocess, "run") as launch,
            redirect_stderr(err),
        ):
            with self.assertRaises(SystemExit) as failure:
                su.main(["--config", "us-original", "--engine", "original"])
        self.assertEqual(failure.exception.code, 2)
        self.assertIn("give --engine once, with --aslr", err.getvalue())
        scan.assert_not_called()
        sites.assert_not_called()
        launch.assert_not_called()

    def test_combined_aslr_selection(self):
        exe = self.build(self.root / "pie", "both")
        self.scan(["--aslr", str(exe.parent), "--engine", "enhanced"], "enhanced", dict.fromkeys(("a", "b"), exe), True)

    def test_combined_aslr_missing_selection(self):
        exe = self.build(self.root / "pie", "both")
        self.scan(["--aslr", str(exe.parent)], None, {}, True, error="give --engine")

    def test_aslr_single_engine_mismatch(self):
        exe = self.build(self.root / "pie", "enhanced")
        with patch.object(su, "site_findings") as scan:
            self.scan(["--aslr", str(exe.parent), "--engine", "original"], "original", {}, False,
                      error="0 configurations match; --aslr needs exactly one")
        scan.assert_not_called()

    def test_combined_missing_selected_schema(self):
        exe = self.build(self.root / "pie", "both")
        (exe.parent / "enhanced" / "state_schema.json.gz").unlink()
        self.scan(["--aslr", str(exe.parent), "--engine", "enhanced"], "enhanced", {}, True,
                  error="no enhanced analysis schema")

    def sites_build(self, engine):
        exe = self.build(self.root / "sites", engine)
        exe.unlink()
        return exe.parent

    def scan_sites(self, build, args, engine):
        out = io.StringIO()
        with patch.object(su, "untyped_sites", return_value=[]) as scan, redirect_stdout(out):
            self.assertEqual(su.main(["sites", str(build), *args]), 0)
        scan.assert_called_once()
        schema, roots = scan.call_args.args
        self.assertEqual(schema.type_names, {engine: "1"})
        self.assertEqual(roots[0], su.ROOT / ("engine/src" if engine == "enhanced" else "src"))
        self.assertIn(f"({engine} engine)", out.getvalue())

    def sites_error(self, build, args, message):
        out, err = io.StringIO(), io.StringIO()
        with (
            patch.object(su, "untyped_sites", return_value=[]) as scan,
            redirect_stdout(out),
            redirect_stderr(err),
        ):
            with self.assertRaises(SystemExit) as failure:
                su.main(["sites", str(build), *args])
        self.assertEqual(failure.exception.code, 2)
        self.assertIn(message, err.getvalue())
        self.assertEqual(out.getvalue(), "")
        scan.assert_not_called()

    def test_sites_combined_selection(self):
        build = self.sites_build("both")
        for engine in ("original", "enhanced"):
            with self.subTest(engine=engine):
                self.scan_sites(build, ["--engine", engine], engine)

    def test_sites_combined_missing_selection(self):
        self.sites_error(self.sites_build("both"), [], "give --engine original or --engine enhanced")

    def test_sites_combined_missing_selected_schema(self):
        build = self.sites_build("both")
        (build / "enhanced" / "state_schema.json.gz").unlink()
        self.sites_error(build, ["--engine", "enhanced"], "no enhanced analysis schema")

    def test_sites_single_engine_default(self):
        self.scan_sites(self.sites_build("enhanced"), [], "enhanced")

    def test_sites_single_engine_mismatch(self):
        self.sites_error(self.sites_build("enhanced"), ["--engine", "original"], "build is configured for enhanced")

    def test_sites_direct_enhanced_sub_build(self):
        build = self.sites_build("both") / "enhanced"
        (build / "CMakeCache.txt").write_text("XG_ENGINE:STRING=enhanced\n")
        self.scan_sites(build, [], "enhanced")

    def test_sites_direct_enhanced_sub_build_without_engine_cache(self):
        # CMake emits the Original schema at the combined root and the Enhanced schema here.
        build = self.sites_build("both") / "enhanced"
        for args in ([], ["--engine", "enhanced"]):
            with self.subTest(args=args):
                self.scan_sites(build, args, "enhanced")
        self.sites_error(build, ["--engine", "original"], "build is configured for enhanced, requested original")

    def test_sites_direct_enhanced_sub_build_with_unreadable_cache(self):
        build = self.sites_build("both") / "enhanced"
        # A directory at the cache path makes the read fail regardless of process privileges.
        (build / "CMakeCache.txt").mkdir()
        self.scan_sites(build, [], "enhanced")

    def test_sites_direct_sub_build_prefers_local_engine(self):
        build = self.sites_build("both")
        child = build / "enhanced"
        (child / "CMakeCache.txt").write_text("XG_ENGINE:STRING=original\n")
        (child / "state_schema.json.gz").write_bytes((build / "state_schema.json.gz").read_bytes())
        self.scan_sites(child, [], "original")

    def test_sites_unrelated_enhanced_directory(self):
        build = self.sites_build("original")
        child = build / "enhanced"
        child.mkdir()
        (child / "state_schema.json.gz").write_bytes((build / "state_schema.json.gz").read_bytes())
        self.scan_sites(child, [], "original")


if __name__ == "__main__":
    main()
