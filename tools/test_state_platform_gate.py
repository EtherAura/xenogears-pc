#!/usr/bin/env python3
"""Fixture unit tests for the sampled multi-platform release save-state gate (tools/state_platform_gate.py)."""
from __future__ import annotations

import subprocess
import sys
import tempfile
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
            make_synthetic_corpus(linux, "v2026.12.24.0", "linux-x86_64", ["field", "menu", "battle", "worldmap"])
            for t in sp.TARGETS:
                make_synthetic_corpus(archive / t, "v2026.12.24.0", t, ["field", "menu", "battle", "worldmap"])
            proc = subprocess.run(
                [sys.executable, str(ROOT / "tools/state_platform_gate.py"), "v2026.12.26.0",
                 "--linux-corpora", str(linux), "--archive", str(archive), "--plan"],
                capture_output=True, text=True, check=False,
            )
            self.assertEqual(proc.returncode, 0, proc.stderr)
            self.assertIn("state-platform plan (v2026.12.26.0", proc.stdout)
            self.assertIn("P3 same-release 64", proc.stdout)
            self.assertIn("P5 unaccepted 5", proc.stdout)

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


if __name__ == "__main__":
    unittest.main()
