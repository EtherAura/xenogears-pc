#!/usr/bin/env python3
"""Fixture unit tests for the sampled multi-platform release save-state gate (tools/state_platform_gate.py)."""
from __future__ import annotations

import argparse
import contextlib
import io
import shutil
import subprocess
import sys
import tempfile
import threading
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import state_corpus as cs  # noqa: E402
import state_platform_gate as sp  # noqa: E402
import state_runtime as sr  # noqa: E402


def make_synthetic_corpus(root: Path, release: str, target: str, cases: list[str],
                          *, canonical: bool = True) -> Path:
    corpus = root / release
    corpus.mkdir(parents=True, exist_ok=True)
    configs = list(sp.target_configs(target))
    manifest_configs = {}
    records = []
    artifact_name = sp.asset_name(release, target) if target in sp.TARGETS else f"xenogears-pc-{release.lstrip('v')}-linux-x86_64.tar.gz"
    kept_file = corpus / cs.KEPT / artifact_name
    kept_file.parent.mkdir(parents=True, exist_ok=True)
    kept_file.write_bytes(f"artifact-{target}-{release}".encode())
    digest = cs.sha256(kept_file)
    kept_file.with_name(kept_file.name + ".sha256").write_text(f"{digest}  {kept_file.name}\n")

    for cfg in configs:
        region, engine = cfg.split("-")
        schema_hash = f"{abs(hash((target, release, cfg))) & ((1 << 64) - 1):016x}"
        schema_file = corpus / cfg / "schemas" / f"{schema_hash}.xgschema"
        schema_file.parent.mkdir(parents=True, exist_ok=True)
        schema_file.write_bytes(b"XGSCHEMA" + (0).to_bytes(8, "little"))
        manifest_configs[cfg] = {
            "region": region, "engine": engine,
            "build": "0" * 32, "image_id": "1" * 32,
            "executable": {"kind": "runtime", "tag": release, "kept": f"{cs.KEPT}/{artifact_name}", "sha256": digest},
        }
        for case_id in cases:
            case_dir = corpus / cfg / case_id
            case_dir.mkdir(parents=True, exist_ok=True)
            (case_dir / "slot1.xgs").write_bytes(b"XGSTATE\0" + bytes(256))
            (case_dir / "pad.txt").write_text("# empty\n")
            (case_dir / "invariants.log").write_text("I 101 0\n")
            (case_dir / "sweep.log").write_text("F 101 0 14\n")
            records.append({
                "id": f"{cfg}/{case_id}", "config": cfg, "case": case_id,
                "region": region, "engine": engine, "disc": "1",
                "dir": f"{cfg}/{case_id}", "schema": schema_hash,
                "build": "0" * 32,
                "vblank": 100, "run": 600, "reader_env": {},
            })
    manifest = {
        "kind": "xenogears-pc state corpus",
        "format": cs.FORMAT,
        "release": release,
        "order": cs.release_order(release),
        "canonical": canonical,
        "configs": manifest_configs,
        "cases": records,
        "failed": [],
        "kept": {f"{cs.KEPT}/{artifact_name}": digest,
                 f"{cs.KEPT}/{artifact_name}.sha256": cs.sha256(kept_file.with_name(kept_file.name + ".sha256"))},
    }
    cs.write_json(corpus / "manifest.json", manifest)
    return corpus


class DraftLinuxTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.tag = 'v2026.12.26.0'
        self.canonical = make_synthetic_corpus(self.root, self.tag, 'linux-x86_64', ['field'])
        self.pending = self.canonical.rename(self.root / f'.{self.tag}.pending')
        self.manifest = cs.read_manifest(self.pending)
        name = 'xenogears-pc-2026.12.26.0-linux-x86_64.tar.gz'
        digest = cs.sha256(self.pending / cs.KEPT / name)
        self.manifest.update(gate={'passed': True}, source={'tarball': name, 'sha256': digest})
        cs.write_json(self.pending / 'manifest.json', self.manifest)
        self.draft = {name: 'sha256:' + digest}

    def read(self, draft):
        return sp.current_linux_corpus(self.root, self.tag, draft, self.root / 'draft.json')

    def test_pending_only_for_verified_draft(self):
        self.assertEqual(self.read(self.draft), (self.pending, self.manifest))
        self.assertEqual(cs.corpora(self.root), [])
        with self.assertRaises(cs.CorpusError):
            self.read(None)
        with self.assertRaisesRegex(cs.CorpusError, 'SHA-256'):
            self.read({next(iter(self.draft)): 'sha256:' + '0' * 64})
        self.pending.rename(self.canonical)
        self.assertEqual(self.read(None)[0], self.canonical)
        self.assertEqual(self.read(self.draft)[0], self.canonical)

    def test_pending_does_not_override_canonical(self):
        self.canonical.mkdir()
        with self.assertRaisesRegex(cs.CorpusError, 'ambiguous'):
            self.read(self.draft)

    def test_pending_must_be_same_release_and_have_passed(self):
        for bad in (dict(release='v2026.12.24.0'), dict(canonical=False),
                    dict(gate={'passed': False}), dict(gate={'passed': 'true'}), dict(gate={}),
                    dict(source={**self.manifest['source'], 'tarball': 'other.tar.gz'})):
            with self.subTest(bad=bad):
                cs.write_json(self.pending / 'manifest.json', {**self.manifest, **bad})
                with self.assertRaises(cs.CorpusError):
                    self.read(self.draft)


class SamplePlanTest(unittest.TestCase):
    HISTORY = {
        "linux-x86_64": ["v2026.11.29", "v2026.12.03.0", "v2026.12.10.0", "v2026.12.21.0", "v2026.12.24.0"],
        "windows-x64": ["v2026.11.29", "v2026.12.03.0", "v2026.12.10.0", "v2026.12.21.0", "v2026.12.24.0"],
        "freebsd-amd64": ["v2026.12.21.0", "v2026.12.24.0"],
        "android-arm64": ["v2026.11.29", "v2026.12.10.0", "v2026.12.21.0", "v2026.12.24.0"],
        "android-x86_64": ["v2026.11.29", "v2026.12.03.0", "v2026.12.21.0", "v2026.12.24.0"],
    }

    def test_sample_plan_coverage_and_bounds(self):
        plan = sp.build_plan("v2026.12.26.0", self.HISTORY)
        counts = plan.counts()

        self.assertEqual(len(plan.cases), 5)
        self.assertEqual(tuple(plan.cases[:4]), sp.SAMPLE_BASE)
        self.assertEqual(counts["part1_saves"], 70)
        self.assertEqual(counts["part1_loads"], 70)
        self.assertEqual(counts["part3_same_release"], 64)
        self.assertEqual(counts["part4_other_release"], 40)
        self.assertEqual(counts["part5_unaccepted"], 5)
        self.assertEqual(counts["part6_cards"], 14)
        self.assertLess(counts["total_loads"], 450)

        # Every ordered pair (W != R) appears in Part 3 and in both directions of Part 4.
        all_pairs = {(w, r) for w in sp.ALL_PLATFORMS for r in sp.ALL_PLATFORMS if w != r}
        p3_pairs = {(x.writer_target, x.reader_target) for x in plan.loads if x.part == 3}
        self.assertEqual(p3_pairs, all_pairs)
        for w, r in all_pairs:
            p3_cfgs = {x.config for x in plan.loads if x.part == 3 and x.writer_target == w and x.reader_target == r}
            self.assertEqual(p3_cfgs, set(sp.shared_configs(w, r)))
        p4_fwd = {(x.writer_target, x.reader_target) for x in plan.loads
                  if x.part == 4 and x.reader_release == "v2026.12.26.0"}
        p4_bwd = {(x.writer_target, x.reader_target) for x in plan.loads
                  if x.part == 4 and x.writer_release == "v2026.12.26.0"}
        self.assertEqual(p4_fwd, all_pairs)
        self.assertEqual(p4_bwd, all_pairs)

        # Every platform has a Part 5 fail-closed unaccepted check from another platform.
        p5 = [x for x in plan.loads if x.part == 5]
        self.assertEqual({x.reader_target for x in p5}, set(sp.ALL_PLATFORMS))
        for x in p5:
            self.assertNotEqual(x.writer_target, x.reader_target)
            self.assertTrue(x.expect_refusal)
            self.assertEqual(x.trust, "unaccepted")

        # No duplicate load specifications anywhere in the plan.
        keys = [(x.part, x.writer_target, x.writer_release, x.reader_target, x.reader_release, x.config, x.case)
                for x in plan.loads]
        self.assertEqual(len(keys), len(set(keys)))

        # Rotating 5th case varies across release tags.
        fifth = {sp.sample_cases(f"v2026.12.{d}.0")[4] for d in range(1, 20)}
        self.assertGreater(len(fifth), 5)

    def test_plan_cli_prints_without_runners(self):
        with tempfile.TemporaryDirectory(prefix="xg-plan-cli-") as td:
            root = Path(td)
            linux = root / "linux"
            archive = root / "platforms"
            old, withdrawn, tag = "v2026.12.24.0", "v2026.12.25.0", "v2026.12.26.0"
            mirror = root / "mirror"
            (mirror / old).mkdir(parents=True)
            for release in (old, withdrawn):
                for t in sp.ALL_PLATFORMS:
                    make_synthetic_corpus(archive / t if t in sp.TARGETS else linux, release, t, list(sp.SAMPLE_BASE))
            with patch.object(cs.ReleaseCache, "published_tags", return_value={old}):
                history, configs, cases = sp.discover_history(tag, linux, archive, None)
            self.assertEqual(history, {t: [old] for t in sp.ALL_PLATFORMS})
            for available in (configs, cases):
                self.assertEqual(set(available), {(t, old) for t in sp.ALL_PLATFORMS})
            proc = subprocess.run(
                [sys.executable, str(ROOT / "tools/state_platform_gate.py"), tag,
                 "--linux-corpora", str(linux), "--archive", str(archive), "--assets-from", str(mirror), "--plan"],
                capture_output=True, text=True, check=False,
            )
            self.assertEqual(proc.returncode, 0, proc.stderr)
            self.assertIn("state-platform plan (v2026.12.26.0", proc.stdout)
            self.assertIn("P3 same-release 64", proc.stdout)
            self.assertIn("P5 unaccepted 5", proc.stdout)
            for t in sp.ALL_PLATFORMS:
                self.assertIn(f"{t}@{old}", proc.stdout)
            self.assertNotIn(withdrawn, proc.stdout)

    def test_validate_sampled_and_superset_corpora(self):
        with tempfile.TemporaryDirectory(prefix="xg-val-sample-") as td:
            root = Path(td)
            cases5 = sp.sample_cases("v2026.12.26.0")
            c_sampled = make_synthetic_corpus(root / "win", "v2026.12.26.0", "windows-x64", cases5)
            # Sampled corpus validates with exact sampled case list and with allow_superset=True.
            sp.validate_corpus(c_sampled, "windows-x64", cases5, allow_superset=True)
            sp.validate_corpus(c_sampled, "windows-x64", cases5, allow_superset=False)

            # Fuller historical corpus (extra cases beyond the 5) validates with allow_superset=True.
            c_full = make_synthetic_corpus(root / "win", "v2026.12.24.0", "windows-x64", [*cases5, "opening", "disc2"])
            sp.validate_corpus(c_full, "windows-x64", cases5, historical_release="v2026.12.24.0", allow_superset=True)
            with self.assertRaises(cs.CorpusError):
                sp.validate_corpus(c_full, "windows-x64", cases5, historical_release="v2026.12.24.0", allow_superset=False)

            # Missing a required sampled case fails even with allow_superset=True.
            c_short = make_synthetic_corpus(root / "win", "v2026.12.21.0", "windows-x64", cases5[:3])
            with self.assertRaises(cs.CorpusError):
                sp.validate_corpus(c_short, "windows-x64", cases5, historical_release="v2026.12.21.0", allow_superset=True)

    def test_refused_load_retries_once_and_fails_gate(self):
        with tempfile.TemporaryDirectory(prefix="xg-retry-") as td:
            root = Path(td)
            cases5 = sp.sample_cases("v2026.12.26.0")
            corpus = make_synthetic_corpus(root, "v2026.12.26.0", "windows-x64", cases5)
            spec = sp.LoadSpec(3, "windows-x64", "v2026.12.26.0", "linux-x86_64", "v2026.12.26.0",
                               "us-original", "field", "accept_device")
            dummy_build = cs.Build("us", "original", root / "exe", root / "schema")
            calls = []

            def fail_both(*_args, **_kwargs):
                calls.append("run")
                return cs.Loaded(False, ["refused: Cannot load slot 1: boom"], [])

            with patch.object(cs, "check_load", side_effect=fail_both):
                res = sp.execute_planned_load(spec, corpus, dummy_build, corpus, root / "work", None)
            self.assertFalse(res.ok)
            self.assertEqual(len(calls), 2)
            self.assertTrue(any("attempt 1" in p for p in res.problems))
            self.assertTrue(any("attempt 2 (alone)" in p for p in res.problems))

            # Transient failure that passes on the lone retry succeeds and reports both attempts.
            outcomes = [cs.Loaded(False, ["transient flake"], []), cs.Loaded(True, [], [], how="converted")]
            with patch.object(cs, "check_load", side_effect=outcomes):
                res2 = sp.execute_planned_load(spec, corpus, dummy_build, corpus, root / "work2", None)
            self.assertTrue(res2.ok)
            self.assertTrue(any("retried alone" in n for n in res2.notes))

    def test_unaccepted_silent_load_fails_and_refusal_passes(self):
        with tempfile.TemporaryDirectory(prefix="xg-unacc-") as td:
            root = Path(td)
            corpus = make_synthetic_corpus(root, "v2026.12.26.0", "windows-x64", ["field"])
            rec = cs.read_manifest(corpus)["cases"][0]

            def silent_loader(out: Path, _img: Path, _quit: int, _env: dict) -> int:
                (out / "port.log").write_text("state: Loaded slot 1 (Field 14), converted from another device\n")
                return 0

            def proper_refuser(out: Path, _img: Path, _quit: int, _env: dict) -> int:
                (out / "port.log").write_text("state: Cannot load slot 1: untrusted save state from another device refused in headless mode\n")
                return 0

            with patch.object(cs, "disc_path", return_value=root / "disc.cue"):
                bad_build = cs.Build("us", "original", root / "exe", root / "schema", runner=silent_loader)
                bad = sp.check_unaccepted_load(bad_build, corpus, rec, root / "w1", None)
                self.assertFalse(bad.ok)
                self.assertTrue(any("SECURITY" in p for p in bad.problems))

                ok_build = cs.Build("us", "original", root / "exe", root / "schema", runner=proper_refuser)
                good = sp.check_unaccepted_load(ok_build, corpus, rec, root / "w2", None)
                self.assertTrue(good.ok)

    def test_runtime_helpers_devices_and_lifecycle(self):
        with tempfile.TemporaryDirectory(prefix="xg-rt-") as td:
            root = Path(td)
            key = root / "state.key"
            key.write_bytes(b"\x11" * 32)
            self.assertIsNone(sr.guest_devices_file(None))
            self.assertIsNone(sr.guest_devices_file(key))
            dev = root / "devices"
            dev.write_text("XGDEVICES 1\n")
            self.assertEqual(sr.guest_devices_file(key), dev)

            marker = root / "lifecycle.log"
            cfg = {
                "start": [sys.executable, "-c", f"open({str(marker)!r}, 'a').write('start\\n')"],
                "stop": [sys.executable, "-c", f"open({str(marker)!r}, 'a').write('stop\\n')"],
            }
            with self.assertRaises(RuntimeError):
                with sr.target_session("freebsd-amd64", cfg):
                    with marker.open("a") as fh:
                        fh.write("body\n")
                    raise RuntimeError("boom")
            self.assertEqual(marker.read_text().splitlines(), ["start", "body", "stop"])

    def test_a_hung_start_is_stopped_tried_once_more_and_stopped(self):
        cfg = {"start": ["start"], "stop": ["stop"]}
        hung = subprocess.TimeoutExpired("start", 1)
        ok = subprocess.CompletedProcess([], 0)
        with (patch.object(subprocess, "run", side_effect=[hung, ok, hung, ok]) as run,
              contextlib.redirect_stdout(io.StringIO()), self.assertRaises(subprocess.TimeoutExpired),
              sr.target_session("guest", cfg)):
            self.fail("the guest did not start")
        self.assertEqual([c.args[0][0] for c in run.call_args_list], ["start", "stop", "start", "stop"])

    def test_a_second_start_can_recover_but_only_after_a_stop(self):
        cfg = {"start": ["start"], "stop": ["stop"]}
        ok = subprocess.CompletedProcess([], 0)
        failed = subprocess.CompletedProcess([], 1, "", "no answer")
        with (patch.object(subprocess, "run", side_effect=[failed, ok, ok, ok]) as run,
              contextlib.redirect_stdout(io.StringIO()), sr.target_session("guest", cfg)):
            self.assertEqual([c.args[0][0] for c in run.call_args_list], ["start", "stop", "start"])
        self.assertEqual(run.call_args.args[0], ["stop"])

    def test_a_failed_stop_allows_no_second_start(self):
        cfg = {"start": ["start"], "stop": ["stop"]}
        ok = subprocess.CompletedProcess([], 0)
        bad = subprocess.CompletedProcess([], 1, "", "still running")
        for first, expected in ((ok, ["start", "stop"]), (bad, ["start", "stop", "stop"])):
            with (self.subTest(first=first), patch.object(subprocess, "run", side_effect=[first, bad, ok]) as run,
                  contextlib.redirect_stdout(io.StringIO()), self.assertRaisesRegex(cs.CorpusError, "stop command failed")):
                with sr.target_session("guest", cfg):
                    pass
            self.assertEqual([c.args[0][0] for c in run.call_args_list], expected)

    def test_rotating_fifth_case_across_releases(self):
        # Historical release captured with its own rotating 5th case (different from new tag's 5th case).
        old_tag = "v2026.12.24.0"
        new_tag = "v2026.12.26.0"
        old_cases = sp.sample_cases(old_tag)
        new_cases = sp.sample_cases(new_tag)
        self.assertNotEqual(old_cases[4], new_cases[4])
        avail_cases = {
            (t, old_tag): set(old_cases) for t in sp.ALL_PLATFORMS
        }
        plan = sp.build_plan(new_tag, {t: [old_tag] for t in sp.ALL_PLATFORMS},
                             available_cases=avail_cases)
        # Forward loads from old_tag must only ask for cases that exist in old_tag.
        for spec in plan.loads:
            if spec.writer_release == old_tag:
                self.assertIn(spec.case, old_cases)
            else:
                self.assertIn(spec.case, new_cases)
        # Newest earlier release still gets 5 forward + 5 backward loads per config in Part 2.
        p2_win_fwd = [x for x in plan.loads if x.part == 2 and x.writer_target == "windows-x64"
                      and x.writer_release == old_tag and x.config == "us-original"]
        p2_win_bwd = [x for x in plan.loads if x.part == 2 and x.reader_target == "windows-x64"
                      and x.reader_release == old_tag and x.config == "us-original"]
        self.assertEqual(len(p2_win_fwd), 5)
        self.assertEqual(len(p2_win_bwd), 5)

    def test_platform_disconnect_reconnect_uses_live_runtime(self):
        with tempfile.TemporaryDirectory(prefix="xg-reconn-") as td:
            root = Path(td)
            calls = []

            class FakeAndroid:
                def __init__(self, _cfg, _abi):
                    self.gen = len(calls) + 1

                def play(self, *_args):
                    calls.append(self.gen)
                    return 0

            with (patch.object(sp, "Android", side_effect=FakeAndroid),
                  patch.object(cs, "schema_version", return_value="us"),
                  patch.object(cs, "portable_off", return_value=False)):
                plat = sp.Platform("android-x86_64", {"backend": "adb", "serial": "emu-1"}, root, defer_connect=True)
                plat.connect()
                b = plat.build("v2026.12.26.0", root / "a.apk", "00" * 32, "us", "original",
                               root / "lib.so", root / "lib.xgschema")
                b.runner(root / "o1", root / "d.cue", 100, {})
                plat.disconnect()
                with self.assertRaises(cs.CorpusError):
                    b.runner(root / "o2", root / "d.cue", 100, {})
                plat.connect()
                b.runner(root / "o3", root / "d.cue", 100, {})
            self.assertEqual(calls, [1, 2])

    def test_android_fast_exit_before_finish_does_not_timeout(self):
        android = object.__new__(sr.Android)
        android.abi = "arm64-v8a"
        android.command = ["adb", "-s", "emulator-5662"]
        android.timeout = 5
        android._last_pid = "5025"

        def fake_adb(*args, check=True, timeout=120):
            if args[0] == "shell" and args[1].startswith("pidof"):
                return ""  # process already exited during close_picker
            if args[0] == "logcat":
                return "loader: options from xenogears.env\nquit at: vblank 700 (XG_QUIT_AT)\n"
            return ""

        android.adb = fake_adb
        with patch.object(sr.time, "sleep"):
            pid, log = android.finish()
        self.assertEqual(pid, "5025")
        self.assertIn("quit at: vblank 700", log)


class SideBySide(unittest.TestCase):
    """Platforms of different places at the same time (a runner's `place`), and the gate beside other checks (--wait)."""

    OLD, NEW = "v2026.12.26.0", "v2026.12.28.0"

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="xg-beside-")
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def test_platforms_without_a_place_share_one(self):
        config = {t: {} for t in sp.TARGETS}
        self.assertEqual(sp.places(config), [sp.TARGETS])
        config["windows-x64"]["place"] = "wine"
        config["android-x86_64"]["place"] = "second computer"
        self.assertEqual(sp.places(config), [("windows-x64",), ("freebsd-amd64", "android-arm64"), ("android-x86_64",)])

    def test_the_same_release_gets_the_same_plan_in_every_run(self):
        self.assertEqual(sp.target_configs("windows-x64"), ("us-original", "us-enhanced"))
        self.assertEqual(sp.target_configs("android-arm64"), ("us-original", "us-enhanced", "jp-original", "jp-enhanced"))
        self.assertEqual(set(sp.CONFIGS), set(cs.RELEASE_CONFIGS))

    def test_groups_run_beside_each_other_each_in_its_order(self):
        both, order = threading.Barrier(2, timeout=30), []

        def step(name):
            if name in ("a1", "b1"):
                both.wait()     # breaks unless both are at work at the same time
            order.append(name)

        sp.beside([("a1", "a2"), ("b1", "b2")], step)
        self.assertEqual(sorted(order), ["a1", "a2", "b1", "b2"])
        self.assertLess(order.index("a1"), order.index("a2"))
        self.assertLess(order.index("b1"), order.index("b2"))

    def test_an_error_starts_nothing_more_but_lets_the_others_end(self):
        both, ran, first = threading.Barrier(2, timeout=30), [], []

        def step(name):
            ran.append(name)
            if name == "a1":
                first.append(threading.current_thread())
                both.wait()
                raise cs.CorpusError("a1 broke")
            both.wait()
            first[0].join(30)   # until a1 has ended with its error
            ran.append(f"{name} ended")

        with self.assertRaisesRegex(cs.CorpusError, "a1 broke"):
            sp.beside([("a1", "a2"), ("b1", "b2")], step)
        self.assertEqual(sorted(ran), ["a1", "b1", "b1 ended"])
        ran.clear()
        sp.beside([("a1", "a2")], ran.append, stopped=lambda: bool(ran))
        self.assertEqual(ran, ["a1"])

    def test_a_guest_left_on_is_used_again_and_gives_way_to_another(self):
        events = []
        with patch.object(sp, "target_session", self.guests(events)):
            session = sp.Session({t: {} for t in sp.TARGETS})
            with session.use("freebsd-amd64"):
                events.append("work")
            with session.use("android-arm64", keep=True):
                events.append("work")
            with session.use("android-arm64", keep=True):
                events.append("work")
            with session.use("freebsd-amd64", keep=True):
                events.append("work")
            session.close()
            session.close()
        self.assertEqual(events, ["on freebsd-amd64", "work", "off freebsd-amd64", "on android-arm64", "work", "work",
                                  "off android-arm64", "on freebsd-amd64", "work", "off freebsd-amd64"])

    def test_an_interrupted_wait_does_not_hide_another_places_failure(self):
        both = threading.Barrier(2, timeout=30)

        def step(target):
            both.wait()
            if target == "here":
                raise sp.InterruptedWait("Linux stopped")
            raise cs.CorpusError("the remote guest failed")

        with self.assertRaisesRegex(cs.CorpusError, "remote guest failed"):
            sp.beside([("here",), ("there",)], step)

    def test_a_guest_is_shut_down_after_an_error(self):
        events = []
        with patch.object(sp, "target_session", self.guests(events)):
            with self.assertRaises(cs.CorpusError), sp.Session({"android-arm64": {}}).use("android-arm64"):
                raise cs.CorpusError("load failed")
        self.assertEqual(events, ["on android-arm64", "off android-arm64"])

    def test_a_hung_stop_does_not_leave_the_other_places_on(self):
        self.linux_corpus()
        config = {t: {"backend": "adb", "start": ["mock"], "place": t} for t in sp.TARGETS}
        events = []
        close = sp.Session.close

        def stop(session):
            target = session.target
            close(session)
            if target and sum(e.startswith("off ") for e in events) == 1:
                raise subprocess.TimeoutExpired("stop", 1)

        with (patch.object(sp, "replay_sampled_plan", side_effect=cs.CorpusError("failed")),
              patch.object(sp.Session, "close", stop), contextlib.redirect_stderr(io.StringIO()),
              self.assertRaises(subprocess.TimeoutExpired)):
            self.gate(config, events)
        self.assertCountEqual([e[4:] for e in events if e.startswith("off ")], sp.TARGETS)

    def test_lines_of_several_platforms_stay_whole(self):
        out = io.StringIO()
        lines, both = sp.WholeLines(out), threading.Barrier(2, timeout=30)

        def say(name):
            for part in (f"{name} ", "says", " it\n"):
                both.wait()
                lines.write(part)

        threads = [threading.Thread(target=say, args=(name,)) for name in ("one", "two")]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join()
        self.assertEqual(sorted(out.getvalue().splitlines()), ["one says it", "two says it"])

    def test_waits_for_a_check_until_it_says_ok(self):
        mark = self.root / "mark"
        sp.waited({}, "linux")                          # nothing to wait for
        with patch.object(sp.time, "sleep", side_effect=lambda _s: mark.write_text("ok\n")) as slept:
            sp.waited({"linux": mark}, "linux")
        slept.assert_called_once()
        mark.write_text("failed: 3 loads\n")
        with self.assertRaisesRegex(cs.CorpusError, "linux waits for failed: failed: 3 loads"):
            sp.waited({"linux": mark}, "linux")
        with (patch.object(sp.time, "sleep", side_effect=AssertionError("waited after a failure")),
              self.assertRaisesRegex(cs.CorpusError, "failed: 3 loads")):
            sp.waited({"here": self.root / "missing", "linux": mark}, "here")
        mark.write_text("interrupted: service stopped")
        argv = [sp.__file__, self.NEW, "--runners", "mock", "--work", str(self.root)]
        with (patch.object(sys, "argv", argv), patch.object(sp, "gate", side_effect=lambda _: sp.waited({"here": mark}, "here")),
              contextlib.redirect_stderr(io.StringIO())):
            self.assertEqual(sp.main(), 75)
        mark.unlink()
        with patch.object(sp.time, "sleep"), self.assertRaisesRegex(cs.CorpusError, "no word in"):
            sp.waited({"linux": mark}, "linux", limit=-1)
        self.assertEqual(sp.wait_option("here=/a=b"), ("here", Path("/a=b")))
        for text in ("here", "here=", "=/a"):
            with self.assertRaises(argparse.ArgumentTypeError):
                sp.wait_option(text)

    def guests(self, events):
        @contextlib.contextmanager
        def guest(target, _config):
            events.append(f"on {target}")
            try:
                yield
            finally:
                events.append(f"off {target}")

        def held(target, config):
            """Kept in a list: one that nobody ends must not be ended by the garbage collector."""
            self.held = [*getattr(self, "held", []), guest(target, config)]
            return self.held[-1]
        return held

    def gate(self, config, events, *, wait=(), on_capture=lambda _target: None, full=False, on_cards=lambda _target: None):
        """The gate with stand-ins for the guests and the game: every load passes."""
        linux, archive, assets = self.root / "linux", self.root / "archive", self.root / "assets"
        for folder in (linux, archive, assets / self.OLD, assets / self.NEW, self.root / "work"):
            folder.mkdir(parents=True, exist_ok=True)
        for target in sp.TARGETS:
            path = assets / self.NEW / sp.asset_name(self.NEW, target)
            path.write_bytes(target.encode())
            path.with_name(path.name + ".sha256").write_text(f"{cs.sha256(path)}  {path.name}\n")
        make_synthetic_corpus(linux, self.OLD, "linux-x86_64", sp.sample_cases(self.OLD))
        for target in sp.TARGETS:
            make_synthetic_corpus(archive / target, self.OLD, target, sp.sample_cases(self.OLD))
        loads = []

        class Stand:
            jobs, relocation_preload = 1, None

            def __init__(self, target, _config, _work, defer_connect=False):
                self.target = target
                assert defer_connect == (full or bool(wait) or "start" in _config)

            def connect(self):
                events.append(f"connect {self.target}")

            def disconnect(self):
                pass

            def builds(self, *_args):
                return {}

            def reader(self, _tag, info, _corpus):
                return info

        def run_target(platform, tag, *_args, **_named):
            events.append(f"capture {platform.target}")
            on_capture(platform.target)
            corpus = make_synthetic_corpus(self.root / "new" / platform.target, tag, platform.target, sp.sample_cases(tag))
            corpus = corpus.rename(archive / platform.target / f".candidate-{tag}")
            return platform, corpus, dict.fromkeys(sp.target_configs(platform.target), "build")

        def load(spec, *_args):
            loads.append(spec)
            events.append(f"load {spec.reader_target}")
            return cs.Loaded(True, [], [], how="portable", seconds=1.0)

        def cards(runtimes, *_args, **_kwargs):
            for target in runtimes:
                on_cards(target)
            return dict.fromkeys(runtimes, 4)

        args = argparse.Namespace(tag=self.NEW, runners=self.root / "runners.json", draft_assets=None, linux_corpora=linux,
                                  archive=archive, assets_from=assets, work=self.root / "work", discs=None, wait=list(wait), full=full)
        with (patch.object(sp, "read_runners", return_value={**config, "memory_cards": {}}),
              patch.object(sp, "Platform", Stand), patch.object(sp, "run_target", run_target),
              patch.object(sp, "target_session", self.guests(events)), patch.object(sp, "wine_session", return_value=contextlib.nullcontext()),
              patch.object(sp, "execute_planned_load", load),
              patch.object(sp, "replay_memory_cards", cards), patch.object(cs, "default_jobs", return_value=1),
              patch.object(cs, "require_release_history"), patch.object(cs, "ReleaseCache"),
              patch.object(cs, "image_id", return_value="1" * 32), patch.object(cs, "record_build", return_value="build"),
              contextlib.redirect_stdout(io.StringIO()) as said):
            code = sp.gate(args)
        return code, loads, said.getvalue()

    def linux_corpus(self):
        corpus = make_synthetic_corpus(self.root / "linux", self.NEW, "linux-x86_64", sp.sample_cases(self.NEW))
        manifest = cs.read_manifest(corpus)
        cs.write_json(corpus / "manifest.json", {**manifest, "gate": {"passed": True}})

    def results(self):
        return [cs.read_manifest(self.root / "archive" / t / self.NEW)["matrix"]["loads"] for t in sp.TARGETS]

    def test_one_place_keeps_the_order_of_before(self):
        config = {t: {"backend": "adb", "start": ["true"]} for t in sp.TARGETS}
        self.linux_corpus()
        events = []
        code, loads, _ = self.gate(config, events)
        self.assertEqual(code, 0)
        steps = [e for e in dict.fromkeys(events) if not e.startswith(("connect", "off"))]
        self.assertEqual(steps, [step for t in sp.TARGETS for step in (f"on {t}", f"capture {t}")]
                         + [f"load {t}" for t in sp.ALL_PLATFORMS])
        turns = [e for e in events if e.startswith(("on ", "off "))]
        self.assertEqual(turns, [f"{word} {t}" for _ in "12" for t in sp.TARGETS for word in ("on", "off")])
        self.assertLess(events.index(f"off {sp.TARGETS[-1]}"), events.index("load linux-x86_64"))
        self.assertEqual([x["label"] for x in self.results()[0]], [spec.label for spec in loads])

    def test_two_places_beside_the_linux_gate(self):
        """The second computer's platform is captured while the Linux gate and this computer's other test are at work; every
        load is made, the results are filed in the usual order, and each place boots its last platform once."""
        config = {t: {"backend": "adb", "start": ["true"], "place": "here"} for t in sp.TARGETS}
        config["android-x86_64"]["place"] = "there"
        linux, here = self.root / "linux.mark", self.root / "here.mark"
        events = []

        def other_checks(target):
            if target == "android-x86_64":
                self.assertEqual([e for e in events if e.startswith("on ")], ["on android-x86_64"])
                here.write_text("ok\n")
            elif target == "android-arm64":
                self.linux_corpus()
                linux.write_text("ok\n")

        pause = threading.Event()
        with patch.object(sp.time, "sleep", lambda _s: pause.wait(0.005)):
            code, loads, said = self.gate(config, events, wait=[("linux", linux), ("here", here)], on_capture=other_checks)
        self.assertEqual(code, 0)
        for target, boots in (("windows-x64", 2), ("freebsd-amd64", 2), ("android-arm64", 1), ("android-x86_64", 1)):
            self.assertEqual((events.count(f"on {target}"), events.count(f"off {target}")), (boots, boots), target)
        captures = [i for i, e in enumerate(events) if e.startswith("capture ")]
        self.assertEqual(len(captures), 4)
        self.assertLess(max(captures), min(i for i, e in enumerate(events) if e.startswith("load ")))
        filed = self.results()
        self.assertTrue(all(one == filed[0] for one in filed))
        plan = sp.build_plan(self.NEW, {t: [self.OLD] for t in sp.ALL_PLATFORMS},
                             available_cases={(t, r): set(sp.sample_cases(r)) for t in sp.ALL_PLATFORMS for r in (self.OLD, self.NEW)})
        self.assertEqual([x["label"] for x in filed[0]],
                         [spec.label for t in sp.ALL_PLATFORMS for spec in plan.loads if spec.reader_target == t])
        self.assertEqual(sorted(spec.label for spec in loads), sorted(spec.label for spec in plan.loads))
        self.assertIn("all runtime platforms passed", said)

    def test_a_computer_that_is_off_leaves_its_platform_to_this_one(self):
        """`ready` is asked before anything starts. Off: the platform runs here, in its usual turn and with the settings for here."""
        for there in ("on", "off"):
            config = {t: {"backend": "adb", "start": ["true"], "place": "here"} for t in sp.TARGETS}
            config["android-x86_64"].update(place="there", serial="far", ready=["sh", "-c", f"echo it is {there}; test {there} = on"],
                                            otherwise={"place": "here", "serial": "near"})
            self.linux_corpus()
            events, used = [], {}
            guests = self.guests(events)

            def session(target, runner):
                used[target] = runner
                return guests(target, runner)

            with self.subTest(there), patch.object(self, "guests", lambda e: session if e is events else guests):
                code, loads, said = self.gate(config, events)
                self.assertEqual(code, 0)
                self.assertEqual(len(loads), len(self.results()[0]))
                self.assertEqual(config["android-x86_64"]["serial"], "far")   # the settings that were read stay as they are
                self.assertEqual(used["android-x86_64"], {"backend": "adb", "start": ["true"], "place": "here", "serial": "near"}
                                 if there == "off" else config["android-x86_64"])
                self.assertEqual("android-x86_64: not in its place 'there' (it is off); this time in 'here'" in said, there == "off")
                turns = [e for e in events if e.startswith(("on ", "off "))]
                if there == "off":   # one guest at a time, as without a second computer
                    self.assertEqual(turns, [f"{word} {t}" for _ in "12" for t in sp.TARGETS for word in ("on", "off")])
                else:
                    self.assertEqual(turns.count("on android-x86_64"), 1)
            shutil.rmtree(self.root / "archive")
            shutil.rmtree(self.root / "new", ignore_errors=True)

    def test_a_computer_that_says_nothing_is_off(self):
        here = {"backend": "adb", "serial": "near", "place": "here"}
        config = {t: dict(here) for t in sp.TARGETS}
        for ready, why in ((["sleep", "60"], "timed out"), (["/no/such/program"], "No such file"), (["false"], "exit 1"),
                           (["sh", "-c", "echo; echo no route; echo; exit 7"], "no route")):
            config["android-arm64"] = {**here, "place": "there", "ready": ready, "otherwise": {"place": "here"}}
            with self.subTest(ready), contextlib.redirect_stdout(io.StringIO()) as said:
                self.assertEqual(sp.where_they_run(config, limit=1)["android-arm64"], here)
                self.assertEqual(config["android-arm64"]["place"], "there")
                self.assertIn(why, said.getvalue())
        config["android-arm64"]["ready"] = ["true"]
        self.assertIs(sp.where_they_run(config)["android-arm64"], config["android-arm64"])

    def test_the_full_gate_does_not_take_a_sampled_pass(self):
        key = "a" * 64
        folder = self.root / "jobs" / self.NEW / key
        folder.mkdir(parents=True)
        cs.write_json(folder / "result.json", {"exit": 0})
        argv = [sp.__file__, self.NEW, "--background", key, "--runners", "unused", "--work", str(self.root)]
        with (patch.object(sys, "argv", argv), contextlib.redirect_stdout(io.StringIO()),
              patch.object(sp.subprocess, "run", return_value=subprocess.CompletedProcess([], 0, "inactive")) as run):
            self.assertEqual(sp.main(), 0)
            argv.append("--full")
            self.assertEqual(sp.main(), 75)
            self.assertNotEqual(run.call_args.args[0][-1], str(folder / "result.json"))
            self.assertEqual(run.call_args.args[0][0], "systemd-run")

    def test_the_full_gate_runs_one_guest_at_a_time_in_both_directions(self):
        config = {t: {"backend": "adb", "start": ["mock"], "stop": ["end"], "place": "here"} for t in sp.TARGETS}
        config[sp.TARGETS[-1]].update(place="away", ready=["false"], otherwise={"place": "here"})
        self.linux_corpus()
        events, seen = [], set()

        def using(target):
            for t in sp.TARGETS:
                self.assertEqual(events.count("on " + t) - events.count("off " + t), int(t == target))

        def history(root, *, work, directions=("forward", "backward"), **_):
            reader, writer = work.parts[-3:-1]
            for direction in directions:
                using(reader if direction == "forward" else writer)
                seen.add((reader, writer, direction))
            return sp.compat.Result(root, loads=[{"direction": d, "ok": True} for d in directions])

        with (patch.object(sp, "replay_current", return_value=(1, {}, {})), patch.object(sp.compat, "run", history)):
            code, _, said = self.gate(config, events, full=True, on_capture=using, on_cards=using)
        self.assertEqual(code, 0)
        self.assertIn("this time in 'here'", said)
        self.assertEqual(len(seen), 2 * (len(sp.ALL_PLATFORMS) ** 2 - 1))
        turns = [e.split()[0] for e in events if e.startswith(("on ", "off "))]
        self.assertEqual(turns, ["on", "off"] * (len(turns) // 2))
        using(None)

    def test_a_wait_can_name_the_other_place(self):
        config = {t: {"backend": "adb", "start": ["mock"], "place": "there"} for t in sp.TARGETS}
        here = self.root / "here"
        config[sp.TARGETS[0]].update(ready=["false"], otherwise={"place": "here"})
        self.linux_corpus()
        events = []

        def captured(target):
            if target == sp.TARGETS[0]:
                self.assertEqual(here.read_text(), "ok")

        with patch.object(sp.time, "sleep", side_effect=lambda _: here.write_text("ok")):
            self.assertEqual(self.gate(config, events, wait=[("here", here)], on_capture=captured)[0], 0)
        self.assertIn("capture " + sp.TARGETS[0], events)

    def test_a_computer_lost_after_ready_ends_the_wait_without_starting_here(self):
        config = {t: {"backend": "adb", "start": ["mock"], "stop": ["end"], "place": "here"} for t in sp.TARGETS}
        far = sp.TARGETS[-1]
        config[far].update(place="away", ready=["true"], otherwise={"place": "here"})
        self.linux_corpus()
        here = self.root / "here"
        both, remote, events = threading.Barrier(2, timeout=30), [], []

        def capture(target):
            if target == far:
                remote.append(threading.current_thread())
                both.wait()
                raise subprocess.TimeoutExpired("away", 1)

        def waiting(_):
            both.wait()
            remote[0].join()   # its failure is known by the time Windows is off
            here.write_text("ok")

        with (patch.object(sp.time, "sleep", waiting), contextlib.redirect_stderr(io.StringIO()),
              self.assertRaises(subprocess.TimeoutExpired)):
            self.gate(config, events, wait=[("here", here)], on_capture=capture)
        self.assertEqual([e for e in events if e.startswith(("on ", "off "))], ["on " + far, "off " + far])

    def test_the_linux_wait_cannot_be_another_place(self):
        config = {t: {"backend": "adb", "start": ["mock"], "place": "there"} for t in sp.TARGETS}
        config[sp.TARGETS[0]].update(ready=["false"], otherwise={"place": "linux"})
        self.linux_corpus()
        (self.root / "linux.mark").write_text("ok")
        with self.assertRaisesRegex(cs.CorpusError, "cannot name a place"):
            self.gate(config, [], wait=[("linux", self.root / "linux.mark")])

    def test_the_other_way_is_checked_when_the_settings_are_read(self):
        """A mistake in it would otherwise show on the one day the computer is off, in the middle of a release."""
        card = self.root / "card"
        card.write_bytes(b"card")
        cards = {"image": str(card), "pad": str(card), "field": 14, "quit_at": 30}
        guest = {"backend": "ssh-freebsd", "ssh": ["ssh"], "discs": "/d", "work": "/w", "place": "here"}

        def read(**change):
            config = {"windows-x64": {"backend": "wine", "command": ["wine"], "prefix": "/p"}, "freebsd-amd64": guest,
                      "android-arm64": {"backend": "adb", "serial": "one", "place": "here"},
                      "android-x86_64": {"backend": "adb", "serial": "two", "place": "there", "ready": ["true"],
                                         "otherwise": {"serial": "three", "place": "here"}},
                      "memory_cards": {"us": cards, "jp": cards}}
            config["android-x86_64"].update(change)
            for key in [key for key, value in change.items() if value is None]:
                del config["android-x86_64"][key]
            cs.write_json(self.root / "runners.json", config)
            return sp.read_runners(self.root / "runners.json")

        self.assertEqual(sp.otherwise(read()["android-x86_64"]), {"backend": "adb", "serial": "three", "place": "here"})
        self.assertNotIn("ready", read(ready=None, otherwise=None)["android-x86_64"])
        command = {"backend": "command", "command": ["test"]}
        with self.assertRaisesRegex(cs.CorpusError, "separate dedicated"):
            read(**command, otherwise={"backend": "adb", "serial": "one", "place": "here"})
        read(otherwise={**command, "place": "here", "serial": "one"})
        with self.assertRaisesRegex(cs.CorpusError, "stop"):
            read(otherwise={"place": "here", "start": ["run"]})
        with self.assertRaisesRegex(cs.CorpusError, "stop_timeout"):
            read(start=["run"], stop=["end"], stop_timeout="never")
        for change, problem in (({"ready": None}, "ready: expected a list"), ({"otherwise": None}, "otherwise: expected an object"),
                                ({"ready": "true"}, "ready: expected a list"), ({"ready": []}, "nonempty command list"),
                                ({"otherwise": {"serial": "three"}}, "otherwise.place: expected a string"),
                                ({"otherwise": {"place": "here "}}, "otherwise.place: expected a name"),
                                ({"otherwise": {"serial": 3, "place": "here"}}, "otherwise.serial: expected a string"),
                                ({"otherwise": {"start": "x", "place": "here"}}, "otherwise.start: expected a list"),
                                ({"otherwise": {"place": "here", "ready": ["true"]}}, "otherwise: ready: there is only one other way"),
                                ({"otherwise": {"serial": "one", "place": "here"}}, "separate dedicated device serials")):
            with self.subTest(change), self.assertRaisesRegex(cs.CorpusError, problem):
                read(**change)

    def test_a_failed_load_beside_others_prevents_filing(self):
        config = {t: {"backend": "adb", "start": ["mock"], "place": t} for t in sp.TARGETS}
        self.linux_corpus()
        replay = sp.replay_reader

        def one_failure(target, *args, **kwargs):
            results = replay(target, *args, **kwargs)
            if target == "windows-x64":
                results[0].update(ok=False, problems=["could not load"])
            return results

        with (patch.object(sp, "replay_reader", one_failure), contextlib.redirect_stderr(io.StringIO()),
              self.assertRaisesRegex(cs.CorpusError, "could not load")):
            self.gate(config, [])
        self.assertFalse(any((self.root / "archive" / t / self.NEW).exists() for t in sp.TARGETS))

    def test_a_failure_already_seen_survives_an_interruption(self):
        config = {t: {"backend": "adb", "place": "here", "start": ["mock"]} for t in sp.TARGETS}
        self.linux_corpus()
        mark = self.root / "here"
        replay = sp.replay_reader

        def cards(_target):
            if step == "card":
                mark.write_text("interrupted: Linux stopped")
                raise cs.CorpusError("bad card")

        def reader(*args):
            results = replay(*args)
            results[0].update(ok=False, problems=["bad load"])
            mark.write_text("interrupted: Linux stopped")
            return results

        for step in ("card", "load"):
            mark.write_text("ok")
            with (self.subTest(step), patch.object(sp, "replay_reader", reader), contextlib.redirect_stderr(io.StringIO()),
                  self.assertRaisesRegex(cs.CorpusError, "bad " + step)):
                self.gate(config, [], wait=[("here", mark)], on_cards=cards)
            shutil.rmtree(self.root / "archive")

    def test_a_failed_check_beside_it_fails_the_gate(self):
        """The other check's failure is the gate's, also when it comes before a place has begun."""
        config = {t: {"backend": "adb", "place": "here"} for t in sp.TARGETS}   # even a runner without start must wait to connect
        config["android-x86_64"]["place"] = "there"
        here = self.root / "here.mark"
        self.linux_corpus()
        for says in ("before", "meanwhile"):
            here.unlink(missing_ok=True)
            if says == "before":
                here.write_text("failed: the update did not start\n")
            events = []
            with (self.subTest(says), patch.object(sp.time, "sleep"), contextlib.redirect_stderr(io.StringIO()),
                  self.assertRaisesRegex(cs.CorpusError, "here waits for failed: failed: the update did not start")):
                self.gate(config, events, wait=[("here", here)],
                          on_capture=lambda _t: here.write_text("failed: the update did not start\n"))
            self.assertFalse([e for e in events if e.startswith("load ") or e == "on windows-x64"])
            self.assertEqual(events.count("on android-x86_64"), events.count("off android-x86_64"))
        with self.assertRaisesRegex(cs.CorpusError, "elsewhere: no such place"):
            self.gate(config, [], wait=[("elsewhere", here)])

    def test_a_repeated_wait_name_cannot_overwrite_a_failure(self):
        self.linux_corpus()
        config = {t: {"backend": "adb", "place": "here"} for t in sp.TARGETS}
        here = self.root / "here"
        here.write_text("failed")
        ok = self.root / "ok"
        ok.write_text("ok")
        with self.assertRaisesRegex(cs.CorpusError, "only one file"):
            self.gate(config, [], wait=[("here", here), ("here", ok)])

    def test_a_late_hold_stops_the_next_reader_and_prevents_filing(self):
        self.linux_corpus()
        config = {t: {"backend": "adb", "place": "here"} for t in sp.TARGETS}
        mark, replay = self.root / "here", sp.replay_reader

        def late(target, *args):
            result = replay(target, *args)
            if target == after:
                mark.write_text("public failed")
            return result

        for after in (sp.TARGETS[0], sp.TARGETS[-1]):
            mark.write_text("ok")
            events = []
            with (self.subTest(after), patch.object(sp, "replay_reader", late), contextlib.redirect_stderr(io.StringIO()),
                  self.assertRaisesRegex(cs.CorpusError, "public failed")):
                self.gate(config, events, wait=[("here", mark)])
            self.assertEqual(events.count("on " + sp.TARGETS[1]), 1 if after == sp.TARGETS[0] else 2)
            self.assertFalse(any((self.root / "archive" / t / self.NEW).exists() for t in sp.TARGETS))
            shutil.rmtree(self.root / "archive")


if __name__ == "__main__":
    unittest.main()
