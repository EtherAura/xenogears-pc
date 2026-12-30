#!/usr/bin/env python3
"""Replay every release save-state case with the actual desktop and Android artifacts.

What each artifact holds (Platform.builds): the Windows zip and, per region, the FreeBSD package have one
executable with both engines, xenogears, and each engine's schema beside it (xenogears.xgschema,
xenogears-enhanced.xgschema); each of its two configurations is run with its engine named (XG_ENGINE). The
packages of the releases before the one executable have xenogears-enhanced as well, an executable per engine,
and are read as that: run_target captures a release's history from the earlier Windows zips, and
replay_matrix runs an earlier corpus' loads in the package kept with that corpus, whichever platform's. The
APK has a library per region and engine.

The Wine runner keeps a client in its prefix for the batch so the desktop survives between games.
On a windows-x64 Wine runner, set "relocation_preload" in its runner configuration to the absolute path
of the XG_HOLD preload library (hold.so) to replay the current zip's own slots again away from its
preferred base. The ordinary capture, verification, card and cross-release runs use the normal launcher.

The sampled gate runs one platform after another. "place" in a platform's runner configuration names the computer
that its guest or emulator keeps busy: platforms of different places then run beside each other, one guest at a time
in each place (an adb runner reaches another computer's emulator through that computer's adb server). --wait lets it
run beside the checks before it: a place's guests start once the named file says ok, and the loads that need the
release's Linux corpus once --wait linux=FILE says so. A computer that may be off: "ready" is a command that says, before
anything starts, whether the platform can run there, and "otherwise" holds the fields that are different when it cannot.
Use the same place name for every way of running on one computer. Give each start command a matching stop command.
"""
from __future__ import annotations

import argparse
import concurrent.futures
import contextlib
import fcntl
import functools
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zipfile
from dataclasses import dataclass, field, replace
from pathlib import Path

import state_compat as compat
import state_corpus as cs
import statecheck as sc
from state_runtime import (Android, FreeBSD, Windows, external_runner, target_session,
                           wine_runner, wine_session)

ABIS = {"android-arm64": "arm64-v8a", "android-x86_64": "x86_64"}
TARGETS = ("windows-x64", "freebsd-amd64", *ABIS)
ALL_PLATFORMS = ("linux-x86_64", *TARGETS)
SCRATCH = Path("/mnt/Games/scratch/xg-platform-gate")
SAMPLE_BASE = ("field", "menu", "battle", "worldmap")
# state_corpus.RELEASE_CONFIGS is a set, whose order changes from run to run: the same release would get other pairs each time.
CONFIGS = tuple(f"{region}-{engine}" for region in ("us", "jp") for engine in cs.ENGINES)


def target_configs(target: str) -> tuple[str, ...]:
    """Ordered release configurations shipped by target."""
    return tuple(c for c in CONFIGS if target != "windows-x64" or c.startswith("us-"))


def shared_configs(writer: str, reader: str) -> tuple[str, ...]:
    """Configurations shared by both writer and reader targets."""
    rc = set(target_configs(reader))
    return tuple(c for c in target_configs(writer) if c in rc)


def sample_cases(tag: str) -> list[str]:
    """Five sampled cases for a release: the four core scenes plus one rotating extra case keyed by tag."""
    pool = [c.id for c in cs.find_cases([], "us") if c.id not in SAMPLE_BASE]
    idx = int.from_bytes(hashlib.sha256(tag.encode("utf-8")).digest()[:4], "little") % len(pool)
    return [*SAMPLE_BASE, pool[idx]]


@dataclass(frozen=True)
class CaptureSpec:
    target: str
    release: str
    config: str
    case: str


@dataclass(frozen=True)
class LoadSpec:
    part: int
    writer_target: str
    writer_release: str
    reader_target: str
    reader_release: str
    config: str
    case: str
    trust: str  # "same_install" | "accept_device" | "unaccepted"
    expect_refusal: bool = False

    @property
    def label(self) -> str:
        return (f"P{self.part} {self.writer_target}@{self.writer_release} -> "
                f"{self.reader_target}@{self.reader_release} {self.config}/{self.case} ({self.trust})")


@dataclass
class GatePlan:
    tag: str
    cases: list[str]
    captures: list[CaptureSpec] = field(default_factory=list)
    loads: list[LoadSpec] = field(default_factory=list)
    cards: list[tuple[str, str]] = field(default_factory=list)
    history_releases: dict[str, list[str]] = field(default_factory=dict)

    def counts(self) -> dict[str, int]:
        by_part = {p: sum(1 for x in self.loads if x.part == p) for p in (2, 3, 4, 5)}
        return {
            "part1_saves": len(self.captures),
            "part1_loads": len(self.captures),
            "part2_update": by_part[2],
            "part3_same_release": by_part[3],
            "part4_other_release": by_part[4],
            "part5_unaccepted": by_part[5],
            "part6_cards": len(self.cards),
            "total_loads": len(self.captures) + len(self.loads) + len(self.cards),
        }

    def summary_line(self) -> str:
        c = self.counts()
        return (f"state-platform plan ({self.tag}, cases={','.join(self.cases)}): "
                f"P1 own {c['part1_saves']} saves/{c['part1_loads']} loads, "
                f"P2 update {c['part2_update']}, P3 same-release {c['part3_same_release']}, "
                f"P4 other-release {c['part4_other_release']}, P5 unaccepted {c['part5_unaccepted']}, "
                f"P6 cards {c['part6_cards']} (total {c['total_loads']} loads)")


def _sorted_earlier(tag: str, releases: list[str]) -> list[str]:
    order = cs.release_order(tag)
    earlier = sorted({r for r in releases if r != tag and cs.release_order(r) < order}, key=cs.release_order)
    return earlier


def _pick_tag_index(tag: str, salt: str, n: int) -> int:
    digest = hashlib.sha256(f"{tag}:{salt}".encode("utf-8")).digest()
    return int.from_bytes(digest[:4], "little") % n


def build_plan(tag: str, history_by_target: dict[str, list[str]], *, cases: list[str] | None = None,
               targets: tuple[str, ...] = ALL_PLATFORMS,
               available_configs: dict[tuple[str, str], set[str]] | None = None,
               available_cases: dict[tuple[str, str], set[str]] | None = None) -> GatePlan:
    """Build the sampled multi-platform release plan (Parts 1-6) as pure data without running any game."""
    chosen = list(cases) if cases is not None else sample_cases(tag)
    if not chosen:
        raise cs.CorpusError("sample plan requires at least one case")
    non_linux = tuple(t for t in targets if t != "linux-x86_64")
    plan = GatePlan(tag=tag, cases=chosen)

    def has_cfg(t: str, rel: str, cfg: str) -> bool:
        if cfg not in target_configs(t):
            return False
        if available_configs is not None and (t, rel) in available_configs:
            return cfg in available_configs[(t, rel)]
        return True

    def writer_cases(t: str, rel: str, want: list[str], *, limit: int | None = None) -> list[str]:
        """Cases present in writer corpus (t, rel), preferring want, then rel's own sampled cases."""
        if available_cases is None or (t, rel) not in available_cases:
            return want[:limit] if limit is not None else list(want)
        avail = available_cases[(t, rel)]
        picked = [c for c in want if c in avail]
        target_len = limit if limit is not None else len(want)
        if len(picked) < target_len:
            rel_sample = sample_cases(rel) if cs.TAG.fullmatch(rel) else []
            for extra in (*rel_sample, *sorted(avail)):
                if extra in avail and extra not in picked:
                    picked.append(extra)
                    if len(picked) >= target_len:
                        break
        return picked[:target_len]

    # Part 1: own states on each non-Linux platform (5 cases x 14 configs = 70 saves, 70 raw loads).
    for target in non_linux:
        for cfg in target_configs(target):
            for case in chosen:
                plan.captures.append(CaptureSpec(target, tag, cfg, case))

    # Part 2: update in place on each non-Linux platform (same_install=True).
    # Newest earlier release gets all 5 cases both ways; first canonical release and one tag-selected middle
    # release get 1 case each both ways.
    needed_history: dict[str, list[str]] = {}
    base_pool = [c for c in SAMPLE_BASE if c in chosen] or list(chosen)
    for target in non_linux:
        earlier = _sorted_earlier(tag, history_by_target.get(target, []))
        if not earlier:
            needed_history[target] = []
            continue
        selected: list[tuple[str, list[str], list[str]]] = []
        newest = earlier[-1]
        selected.append((newest, writer_cases(target, newest, chosen, limit=len(chosen)), list(chosen)))
        kept = [newest]
        if len(earlier) >= 2:
            first = earlier[0]
            c_first = base_pool[_pick_tag_index(tag, f"p2-first:{target}", len(base_pool))]
            fwd_first = writer_cases(target, first, [c_first, *base_pool], limit=1)
            selected.append((first, fwd_first, [c_first]))
            kept.append(first)
        if len(earlier) >= 3:
            middle_pool = earlier[1:-1]
            mid = middle_pool[_pick_tag_index(tag, f"p2-mid:{target}", len(middle_pool))]
            c_mid = base_pool[_pick_tag_index(tag, f"p2-mid-case:{target}", len(base_pool))]
            fwd_mid = writer_cases(target, mid, [c_mid, *base_pool], limit=1)
            selected.append((mid, fwd_mid, [c_mid]))
            kept.append(mid)
        needed_history[target] = sorted(set(kept), key=cs.release_order)
        for old_rel, fwd_cases, bwd_cases in selected:
            for cfg in target_configs(target):
                if not has_cfg(target, old_rel, cfg):
                    continue
                for case in fwd_cases:
                    plan.loads.append(LoadSpec(2, target, old_rel, target, tag, cfg, case, "same_install"))
                for case in bwd_cases:
                    plan.loads.append(LoadSpec(2, target, tag, target, old_rel, cfg, case, "same_install"))
    # Include newest earlier release for Linux as well so Part 4 can cover linux-x86_64 pairs.
    if "linux-x86_64" in targets:
        linux_earlier = _sorted_earlier(tag, history_by_target.get("linux-x86_64", []))
        needed_history["linux-x86_64"] = [linux_earlier[-1]] if linux_earlier else []
    plan.history_releases = needed_history

    # Part 3: device to device, same release (every ordered pair W != R, 1 case per shared config = 64 loads).
    pairs = [(w, r) for w in targets for r in targets if w != r]
    for pair_idx, (writer, reader) in enumerate(pairs):
        shared = shared_configs(writer, reader)
        for cfg_idx, cfg in enumerate(shared):
            case = chosen[(pair_idx + cfg_idx) % len(chosen)]
            plan.loads.append(LoadSpec(3, writer, tag, reader, tag, cfg, case, "accept_device"))

    # Part 4: device to device, another release (every ordered pair W != R: newest earlier on W -> draft on R,
    # and draft on W -> newest earlier on R; 1 case each, up to 40 loads).
    for pair_idx, (writer, reader) in enumerate(pairs):
        shared = shared_configs(writer, reader)
        w_hist = needed_history.get(writer, [])
        r_hist = needed_history.get(reader, [])
        if w_hist:
            w_old = w_hist[-1]
            fwd_cfgs = [c for c in shared if has_cfg(writer, w_old, c)]
            if fwd_cfgs:
                cfg = fwd_cfgs[pair_idx % len(fwd_cfgs)]
                pref = base_pool[(pair_idx + 1) % len(base_pool)]
                fwd = writer_cases(writer, w_old, [pref, *base_pool], limit=1)
                if fwd:
                    plan.loads.append(LoadSpec(4, writer, w_old, reader, tag, cfg, fwd[0], "accept_device"))
        if r_hist:
            r_old = r_hist[-1]
            bwd_cfgs = [c for c in shared if has_cfg(reader, r_old, c)]
            if bwd_cfgs:
                cfg = bwd_cfgs[(pair_idx + 1) % len(bwd_cfgs)]
                case = chosen[(pair_idx + 2) % len(chosen)]
                plan.loads.append(LoadSpec(4, writer, tag, reader, r_old, cfg, case, "accept_device"))

    # Part 5: not accepted (once per platform: another device's state without accepted key must not load silently).
    for reader in targets:
        writer = "windows-x64" if reader == "linux-x86_64" else "linux-x86_64"
        if writer not in targets:
            writer = next((t for t in targets if t != reader), reader)
        if writer != reader:
            plan.loads.append(LoadSpec(5, writer, tag, reader, tag, "us-original", chosen[0], "unaccepted",
                                       expect_refusal=True))

    # Part 6: memory cards on every non-Linux platform configuration (14 runs).
    for target in non_linux:
        for cfg in target_configs(target):
            plan.cards.append((target, cfg))

    return plan


def asset_name(tag: str, target: str) -> str:
    suffix = {"windows-x64": "windows-x64.zip", "freebsd-amd64": "freebsd15-amd64.pkg",
              **{name: f"android-{abi}.apk" for name, abi in ABIS.items()}}
    return f"xenogears-pc-{tag.removeprefix('v')}-{suffix[target]}"


def check_asset(path: Path) -> str:
    sums = path.with_name(path.name + ".sha256")
    if not path.is_file() or not sums.is_file():
        raise cs.CorpusError(f"{path}: the artifact and its .sha256 are required")
    digest = cs.sha256(path)
    if sums.read_text().split() != [digest, path.name]:
        raise cs.CorpusError(f"{path}: SHA-256 mismatch")
    return digest


def check_draft_asset(draft: dict, name: str, digest: str, path: Path | None = None) -> None:
    if draft.get(name) != f"sha256:{digest}":
        where = f"{path}: digests." if path is not None else ""
        raise cs.CorpusError(f"{where}{name}: the tested SHA-256 does not match the draft")


def download(tag: str, names: list[str], dest: Path) -> None:
    dest.mkdir(parents=True, exist_ok=True)
    cmd = ["gh", "release", "download", tag, "--repo", cs.REPO, "--dir", str(dest)]
    for name in names:
        cmd += ["--pattern", name, "--pattern", name + ".sha256"]
    proc = subprocess.run(cmd, capture_output=True, text=True, timeout=600)
    if proc.returncode:
        raise cs.CorpusError(f"{tag}: could not get release artifacts: {proc.stderr.strip()}")


def extract_member(archive: zipfile.ZipFile, member: str, dest: Path) -> None:
    dest.parent.mkdir(parents=True, exist_ok=True)
    with archive.open(member) as source, dest.open("wb") as output:
        shutil.copyfileobj(source, output)


def package_files(artifact: Path) -> set[str]:
    """The names a FreeBSD package holds, without their leading slash."""
    proc = subprocess.run(["bsdtar", "-tf", str(artifact)], capture_output=True, text=True, timeout=120)
    if proc.returncode:
        raise cs.CorpusError(f"{artifact.name}: not a package ({proc.stderr.strip()[-300:]})")
    return {line.lstrip("/") for line in proc.stdout.splitlines()}


def desktop_files(held: set[str], ext: str, where: str) -> list[str]:
    """The game's files in one folder of a desktop package (the Windows zip's, a region's of the FreeBSD
    package), of the names it holds there. A release's package has one executable with both engines,
    xenogears, and each engine's schema beside it. The packages of the releases before it had an executable
    per engine, xenogears-enhanced too, with the same two schemas, and are still read: a release's history is
    captured from them, and an earlier corpus' loads run in the package kept with it. Either way the Enhanced
    engine is required, as its schema; a package without it is refused."""
    other = cs.ENGINES["enhanced"] + ext
    wanted = [cs.BOTH_EXECUTABLE + ext, *(f"{name}.xgschema" for name in cs.ENGINES.values()),
              *([other] if other in held else [])]
    missing = [name for name in wanted if name not in held]
    if missing:
        raise cs.CorpusError(f"{where}: no {', '.join(missing)}")
    return wanted


def relocation_preload(config: dict, where: str) -> Path | None:
    if "relocation_preload" not in config:
        return None
    if config["backend"] != "wine":
        raise cs.CorpusError(f"{where}.relocation_preload requires the Wine backend")
    # LD_PRELOAD treats spaces and colons as library separators.
    path = config["relocation_preload"]
    if (not isinstance(path, str) or re.search(r"[:\s]", path)
            or not Path(path).is_absolute() or not Path(path).is_file()):
        raise cs.CorpusError(f"{where}.relocation_preload must name one existing library by absolute path")
    return Path(path)


class Platform:
    def __init__(self, target: str, config: dict, work: Path, *, defer_connect: bool = False):
        self.target, self.config, self.work = target, config, work
        self.backend = config["backend"]
        self.android: Android | None = None
        self.freebsd: FreeBSD | None = None
        self.windows: Windows | None = None
        if self.backend == "adb" and target in ABIS:
            if not defer_connect:
                self.android = Android(config, ABIS[target])
        elif self.backend == "ssh-freebsd" and target == "freebsd-amd64":
            if not defer_connect:
                self.freebsd = FreeBSD(config)
        elif self.backend == "ssh-windows" and target == "windows-x64":
            if not defer_connect:
                self.windows = Windows(config)
        elif (self.backend == "wine" and target == "windows-x64") or self.backend == "command":
            if not config.get("command") or not shutil.which(config["command"][0]):
                raise cs.CorpusError(f"{target}: runtime command is unavailable")
        else:
            raise cs.CorpusError(f"{target}: unsupported runtime backend {self.backend}")
        self.relocation_preload = relocation_preload(config, target)
        self.jobs = 1 if self.backend in ("adb", "ssh-freebsd", "ssh-windows") else int(config.get("jobs", 1))
        self.extracted: dict[str, list[cs.Build]] = {}

    def connect(self) -> None:
        if self.backend == "adb" and self.android is None:
            self.android = Android(self.config, ABIS[self.target])
        elif self.backend == "ssh-freebsd" and self.freebsd is None:
            self.freebsd = FreeBSD(self.config)
        elif self.backend == "ssh-windows" and self.windows is None:
            self.windows = Windows(self.config)

    def disconnect(self) -> None:
        self.android = None
        self.freebsd = None
        self.windows = None
        self.extracted.clear()

    def builds(self, tag: str, artifact: Path, digest: str) -> list[cs.Build]:
        # Keep the original APK or package in the reader's closure even when two
        # different release versions contain byte-identical native code.
        if digest in self.extracted:
            return self.extracted[digest]
        folder = self.work / "images" / digest
        folder.mkdir(parents=True, exist_ok=True)
        builds = []
        if self.target == "windows-x64":
            with zipfile.ZipFile(artifact) as archive:
                stem = artifact.name.removesuffix(".zip")
                held = {name.removeprefix(f"{stem}/") for name in archive.namelist() if name.startswith(f"{stem}/")}
                for name in ("SDL3.dll", "release.txt", *desktop_files(held, ".exe", artifact.name)):
                    extract_member(archive, f"{stem}/{name}", folder / name)
            builds += self.desktop(tag, artifact, digest, "us", folder, ".exe")
        elif self.target in ABIS:
            abi = ABIS[self.target]
            with zipfile.ZipFile(artifact) as archive:
                for region in ("us", "jp"):
                    for engine, name in cs.ENGINES.items():
                        base = f"lib{name}-{region}"
                        exe = folder / (base + ".so")
                        schema = folder / (base + ".xgschema")
                        extract_member(archive, f"lib/{abi}/{exe.name}", exe)
                        extract_member(archive, f"assets/schemas/{abi}/{schema.name}", schema)
                        builds.append(self.build(tag, artifact, digest, region, engine, exe, schema))
        else:
            listed = package_files(artifact)
            for region in ("us", "jp"):
                at = f"usr/local/libexec/xenogears-pc/{region}/"
                held = {name.removeprefix(at) for name in listed if name.startswith(at)}
                (folder / region).mkdir(parents=True, exist_ok=True)
                for name in desktop_files(held, "", f"{artifact.name}: /{at}"):
                    path, member = folder / region / name, f"/{at}{name}"
                    with path.open("wb") as output:
                        proc = subprocess.run(["bsdtar", "-xOf", str(artifact), member],
                                              stdout=output, stderr=subprocess.PIPE, timeout=120)
                    if proc.returncode or not path.stat().st_size:
                        raise cs.CorpusError(f"{artifact.name}: no {member}")
                    if not name.endswith(".xgschema"):
                        path.chmod(0o755)
                builds += self.desktop(tag, artifact, digest, region, folder / region)
        self.extracted[digest] = builds
        return builds

    def desktop(self, tag: str, artifact: Path, digest: str, region: str, folder: Path,
                ext: str = "") -> list[cs.Build]:
        """A region's two configurations of a desktop package, from its files as extracted into folder
        (desktop_files): one executable with both engines, each configuration run with its engine named, or an
        executable per engine (state_corpus.holds_both: both schemas are there either way, so an
        xenogears-enhanced beside xenogears is what tells them apart)."""
        one = folder / (cs.BOTH_EXECUTABLE + ext)
        both = cs.holds_both(one)
        return [self.build(tag, artifact, digest, region, engine, one if both else folder / (name + ext),
                           folder / f"{name}.xgschema", both)
                for engine, name in cs.ENGINES.items()]

    def _play_adb(self, artifact: Path, region: str, engine: str, out: Path, image: Path, quit_at: int, env: dict) -> int:
        if self.android is None:
            raise cs.CorpusError(f"{self.target}: Android runner is not connected")
        return self.android.play(artifact, region, engine, out, image, quit_at, env)

    def _play_freebsd(self, exe: Path, schema: Path, out: Path, image: Path, quit_at: int, env: dict) -> int:
        if self.freebsd is None:
            raise cs.CorpusError(f"{self.target}: FreeBSD runner is not connected")
        return self.freebsd.play(exe, schema, out, image, quit_at, env)

    def _play_windows(self, artifact: Path, digest: str, exe: Path, out: Path, image: Path, quit_at: int, env: dict) -> int:
        if self.windows is None:
            raise cs.CorpusError(f"{self.target}: Windows runner is not connected")
        return self.windows.play(artifact, digest, exe, out, image, quit_at, env)

    def build(self, tag: str, artifact: Path, digest: str, region: str, engine: str,
              exe: Path, schema: Path, both: bool = False) -> cs.Build:
        if cs.schema_version(schema) != region or cs.portable_off(exe):
            raise cs.CorpusError(f"{artifact.name}: {region}-{engine} has no portable state schema")
        if self.backend == "adb":
            runner = functools.partial(self._play_adb, artifact, region, engine)
        elif self.backend == "ssh-freebsd":
            runner = functools.partial(self._play_freebsd, exe, schema)
        elif self.backend == "ssh-windows":
            runner = functools.partial(self._play_windows, artifact, digest, exe)
        elif self.backend == "wine":
            runner = wine_runner(exe, self.config)
        else:
            runner = external_runner(self.config["command"], artifact, exe, self.target, region, engine)
        # both: every run of this configuration names its engine to the one executable (Build.play, whatever the
        # runner). Android's libraries are one engine each, and its runner names the engine to the app's loader.
        build = cs.Build(region, engine, exe, schema, runner=runner, both=both)
        build.source = {"executable": build.executable_record(
            kind="runtime", tag=tag, kept=f"{cs.KEPT}/{artifact.name}", sha256=digest)}
        return build

    def reader(self, tag: str, info: dict, corpus: Path) -> cs.Build:
        rec = info["executable"]
        artifact = corpus / rec["kept"]
        digest = check_asset(artifact)
        if digest != rec["sha256"]:
            raise cs.CorpusError(f"{artifact}: differs from the artifact that wrote the corpus")
        return next(b for b in self.builds(tag, artifact, digest)
                    if (b.region, b.engine) == (info["region"], info["engine"]))


def capture(platform: Platform, tag: str, artifact: Path, corpus: Path, case_ids: list[str],
            discs: Path | None) -> tuple[list[cs.Build], dict]:
    if os.path.lexists(corpus):
        raise cs.CorpusError(f"{corpus.absolute()} exists (--replace makes it again)")
    digest = check_asset(artifact)
    builds = platform.builds(tag, artifact, digest)
    # run_target can reuse a corpus as soon as its manifest is visible.
    corpus.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".capture-", dir=corpus.parent) as staging:
        staged = Path(staging) / "corpus"
        m = cs.make_corpus(builds, staged, tag, case_ids, platform.jobs, discs, verify=True,
                           failed_dir=platform.work / "failed-captures" / tag)
        for b in builds:
            if m["configs"][b.config]["image_id"] != b.image_id():
                raise cs.CorpusError(f"{artifact.name}: the runtime used a different {b.config} executable")
        keep = [(f"{cs.KEPT}/{f.name}", f) for f in (artifact, artifact.with_name(artifact.name + ".sha256"))]
        cs.keep_in_corpus(staged, keep, m)
        cs.write_json(staged / "manifest.json", m)
        staged.rename(corpus)
    return builds, m


def file_corpus(corpus: Path, dest: Path, manifest: dict):
    manifest["canonical"] = True
    cs.write_json(corpus / "manifest.json", manifest)
    if not dest.exists():
        corpus.rename(dest)
        return
    previous = Path(tempfile.mkdtemp(prefix=f".superseded-{dest.name}-", dir=dest.parent)) / "corpus"
    dest.rename(previous)
    try:
        corpus.rename(dest)
    except OSError:
        previous.rename(dest)
        raise


def require_result(result: compat.Result, *, allowed_uncovered: bool = False):
    if not allowed_uncovered:
        result.errors.extend(result.uncovered)
    result.errors.extend(result.left_out)
    directions = {x["direction"] for x in result.loads}
    if directions != {"forward", "backward"} and result.passed:
        raise cs.CorpusError("expected runtime compatibility replays in both directions")
    if not result.passed:
        raise cs.CorpusError(result.line() if result.loads or result.errors else "no runtime compatibility loads ran")
    print(result.line(), flush=True)


def validate_corpus(corpus: Path, target: str, cases: list[str], *, historical_release: str | None = None,
                    allow_superset: bool = False):
    manifest = cs.read_manifest(corpus)
    # Check history before using the manifest's release to name the expected Android asset.
    if historical_release is not None:
        order = cs.release_order(historical_release)
        if (not manifest["canonical"] or manifest["release"] != historical_release
                or manifest["order"] != order):
            raise cs.CorpusError(
                f"{corpus}: expected canonical release {historical_release} with order {order}, "
                f"found release {manifest['release']} (canonical={manifest['canonical']}, order={manifest['order']})"
            )
    configs = {c for c in cs.RELEASE_CONFIGS if target != "windows-x64" or c.startswith("us-")}
    recorded = [r["id"] for r in manifest["cases"]]
    if len(recorded) != len(set(recorded)) or manifest.get("failed"):
        raise cs.CorpusError(f"{corpus}: incomplete runtime corpus")
    if allow_superset:
        present_configs = set(manifest["configs"])
        if historical_release is None and present_configs != configs:
            raise cs.CorpusError(f"{corpus}: incomplete runtime corpus")
        if not present_configs or not present_configs.issubset(configs):
            raise cs.CorpusError(f"{corpus}: incomplete runtime corpus")
        expected = {f"{c}/{case.id}" for c in present_configs for case in cs.find_cases(cases, c.split("-")[0])}
        if not expected.issubset(set(recorded)):
            raise cs.CorpusError(f"{corpus}: incomplete runtime corpus")
    else:
        expected = {f"{c}/{case.id}" for c in configs for case in cs.find_cases(cases, c.split("-")[0])}
        if set(manifest["configs"]) != configs or set(recorded) != expected:
            raise cs.CorpusError(f"{corpus}: incomplete runtime corpus")
    problems = cs.check_corpus(corpus)
    if problems:
        raise cs.CorpusError(f"{corpus}: {problems[0]}")
    if target in ABIS:
        release = manifest["release"]
        name = asset_name(release, target)
        for config, info in manifest["configs"].items():
            record = info.get("executable")
            if isinstance(record, dict) and record.get("kind") == "runtime":
                if Path(record.get("kept", "")).name != name or record.get("tag", release) != release:
                    raise cs.CorpusError(
                        f"{corpus}: {config}: retained runtime artifact must carry the release asset name "
                        f"{name} and use release tag {release} if a tag is recorded"
                    )
    return manifest


def run_target(platform: Platform, tag: str, artifact: Path, archive: Path,
               releases: list[tuple[str, dict]], work: Path, assets_from: Path | None, discs: Path | None,
               *, replace_draft: bool = False, cases: list[str] | None = None, allow_superset: bool = False):
    target = platform.target
    history = archive / target
    history.mkdir(parents=True, exist_ok=True)
    draft_cases = list(cases) if cases is not None else []
    for old, linux_m in releases:
        dest = history / old
        if cases is not None:
            old_cases = sample_cases(old) if cs.TAG.fullmatch(old) else list(cases)
            validate_cases = list(SAMPLE_BASE)
        else:
            old_cases = sorted({rec["case"] for rec in linux_m["cases"]})
            validate_cases = old_cases
        if (dest / "manifest.json").is_file():
            if allow_superset:
                validate_corpus(dest, target, validate_cases, historical_release=old, allow_superset=True)
            else:
                validate_corpus(dest, target, validate_cases, historical_release=old)
            continue
        # FreeBSD's older standalone package predates portable slots. Its
        # first canonical package is compared to the full Linux history.
        if target == "freebsd-amd64":
            continue
        name = asset_name(old, target)
        if assets_from is None:
            old_assets = work / "assets" / old
            if not (old_assets / name).is_file():
                download(old, [name], old_assets)
        else:
            old_assets = assets_from / old
        with tempfile.TemporaryDirectory(prefix=".historical-", dir=history) as staging:
            corpus = Path(staging) / "corpus"
            _, m = capture(platform, old, old_assets / name, corpus, old_cases, discs)
            file_corpus(corpus, dest, m)

    digest = check_asset(artifact)
    retained = history / tag
    corpus = history / f".candidate-{tag}-{digest}"
    if retained.exists():
        m = (validate_corpus(retained, target, draft_cases, allow_superset=True) if allow_superset
             else validate_corpus(retained, target, draft_cases))
        if {c["executable"]["sha256"] for c in m["configs"].values()} == {digest}:
            corpus = retained
        elif not replace_draft:
            raise cs.CorpusError(f"{retained}: archived artifact differs from the supplied release")
    if (corpus / "manifest.json").is_file():
        m = (validate_corpus(corpus, target, draft_cases, allow_superset=True) if allow_superset
             else validate_corpus(corpus, target, draft_cases))
        builds = platform.builds(tag, artifact, digest)
        if any(m["configs"][b.config]["executable"]["sha256"] != digest for b in builds):
            raise cs.CorpusError(f"{corpus}: draft artifact changed")
    else:
        builds, m = capture(platform, tag, artifact, corpus, draft_cases, discs)
        if not (corpus / "manifest.json").is_file():
            cs.write_json(corpus / "manifest.json", m)
    return platform, corpus, {b.config: b for b in builds}


def slot_signer_entry(slot_path: Path) -> tuple[bytes, int, str, str] | None:
    """Extract (pk, kind, app_version, today_utc) from a signed XGSIGN slot, or None if unsigned."""
    raw = slot_path.read_bytes()
    sg = sc.sign_section(raw)
    if sg is None:
        return None
    sec_off, _ = sg
    kind = struct.unpack_from("<I", raw, sec_off + 12)[0]
    pk = raw[sec_off + 16:sec_off + 48]
    ver_raw = raw[240:256].split(b"\0", 1)[0].decode("ascii", errors="ignore")
    ver = ver_raw if re.fullmatch(r"[0-9A-Za-z._-]{1,15}", ver_raw) else ""
    today = time.strftime("%Y-%m-%d", time.gmtime())
    return (pk, kind if kind < 8 else 0, ver, today)


def check_unaccepted_load(reader: cs.Build, corpus: Path, rec: dict, work: Path,
                          discs: Path | None = None) -> cs.Loaded:
    """Verify that a foreign state from an unaccepted device is refused headlessly without crashing."""
    corpus, work = Path(corpus).absolute(), Path(work).absolute()
    case_dir = corpus / rec["dir"]
    states = work / "states"
    schema = corpus / rec["config"] / "schemas" / f"{rec['schema']}.xgschema"
    region, disc = rec["region"], rec["disc"]
    shutil.rmtree(work, ignore_errors=True)
    (states / "schemas").mkdir(parents=True)
    shutil.copyfile(case_dir / "slot1.xgs", states / "slot1.xgs")
    if schema.is_file():
        shutil.copyfile(schema, states / "schemas" / schema.name)
    key_file = work / "state.key"
    reader_key = sc.test_key(key_file)
    cs.write_devices_file(work, reader_key, [])
    env = {**rec["reader_env"], "XG_PAD_SCRIPT": str(case_dir / "pad.txt"),
           "XG_INVARIANT_LOG": "invariants.log", "XG_SWEEP_LOG": "sweep.log",
           "XG_STATE_DIR": str(states), "XG_STATE_SLOT_LOAD": "1",
           "XG_STATE_KEY": str(key_file),
           "XG_DISC2": str(cs.disc_path(region, "2" if disc == "1" else "1", discs))}
    t0 = time.monotonic()
    quit_at = max(120, min(rec["vblank"] + 60, 1200))
    code = reader.play(work, cs.disc_path(region, disc, discs), quit_at, env)
    seconds = time.monotonic() - t0
    log = (work / "port.log").read_text(errors="replace") if (work / "port.log").exists() else ""
    loaded = re.search(r"state: Loaded slot 1[^\n]*", log)
    refused = re.search(r"state: Cannot load slot 1: [^\n]*", log)
    problems = []
    if loaded:
        problems.append(f"SECURITY: unaccepted foreign device state loaded silently ({loaded.group(0)})")
    elif not refused:
        problems.append(f"expected refusal of unaccepted state, got none ({cs.state_failure_detail(log, code)})")
    elif code != 0:
        problems.append(f"reader exited {code} after refusing unaccepted state")
    notes = [refused.group(0)] if refused else []
    return cs.Loaded(not problems, problems, notes, how="refused" if not problems else "unexpected", seconds=seconds)


def corpus_is_signed(corpus: Path) -> bool:
    """Whether a corpus' slots carry XGSIGN v1 (sharing-capable release)."""
    m = cs.read_manifest(corpus)
    for rec in m["cases"]:
        p = corpus / rec["dir"] / "slot1.xgs"
        if p.is_file():
            return sc.sign_section(p.read_bytes()) is not None
    return False


def execute_planned_load(spec: LoadSpec, writer_corpus: Path, reader_build: cs.Build,
                         reader_corpus: Path | None, work: Path, discs: Path | None) -> cs.Loaded:
    """Execute one LoadSpec (with one lone retry on failure, reporting both attempts)."""
    m = cs.read_manifest(writer_corpus)
    rec = next((r for r in m["cases"] if r["config"] == spec.config and r["case"] == spec.case), None)
    if rec is None:
        return cs.Loaded(False, [f"{writer_corpus}: missing case {spec.config}/{spec.case}"], [])

    def run_once(attempt_dir: Path) -> cs.Loaded:
        try:
            if spec.expect_refusal:
                return check_unaccepted_load(reader_build, writer_corpus, rec, attempt_dir, discs)
            if spec.trust == "same_install":
                return cs.check_load(reader_build, writer_corpus, rec, attempt_dir, discs, same_install=True)
            # Cross-device sharing (Parts 3 and 4).
            slot_path = writer_corpus / rec["dir"] / "slot1.xgs"
            signer = slot_signer_entry(slot_path)
            reader_signed = reader_corpus is not None and corpus_is_signed(reader_corpus)
            if spec.part == 4 and spec.reader_release != spec.writer_release and not reader_signed and (
                    cs.release_order(spec.reader_release) < cs.release_order(spec.writer_release)):
                # Pre-sharing older reader loading a newer device's state: refusal is the expected answer.
                return check_unaccepted_load(reader_build, writer_corpus, rec, attempt_dir, discs)
            if signer is not None and reader_signed:
                return cs.check_load(reader_build, writer_corpus, rec, attempt_dir, discs,
                                     accept_devices=[signer])
            # Pre-sharing writer or reader (before xg-htn.60.20.4): fall back to same_install.
            return cs.check_load(reader_build, writer_corpus, rec, attempt_dir, discs, same_install=True)
        except (cs.CorpusError, OSError, subprocess.SubprocessError) as error:
            return cs.Loaded(False, [str(error)], [])

    first = run_once(work / "try1")
    if first.ok:
        return first
    # PLAN.md rule: retry a failed run once more alone and report both results.
    second = run_once(work / "try2")
    first_msg = "; ".join(first.problems) if first.problems else "failed"
    if second.ok:
        notes = [*second.notes, f"retried alone after first failure ({first_msg}): passed on second try"]
        return cs.Loaded(True, [], notes, how=second.how, seconds=first.seconds + second.seconds, lines=second.lines)
    second_msg = "; ".join(second.problems) if second.problems else "failed"
    problems = [f"attempt 1: {first_msg}", f"attempt 2 (alone): {second_msg}"]
    return cs.Loaded(False, problems, second.notes, how=second.how, seconds=first.seconds + second.seconds)


def places(config: dict) -> list[tuple[str, ...]]:
    """The platforms in the groups that run beside each other. A runner's `place` names the computer (or the part of one) that
    its guest, emulator or Wine keeps busy: the platforms of one place run one after another in the usual order, the places
    beside each other. Platforms without a `place` share one, so settings without any run everything one after another."""
    groups: dict[str, list[str]] = {}
    for target in TARGETS:
        groups.setdefault(config[target].get("place", ""), []).append(target)
    return [tuple(group) for group in groups.values()]


def beside(groups: list[tuple[str, ...]], step, stopped=lambda: False, *, failed: threading.Event | None = None) -> None:
    """step(platform) for each: one after another in a group, the groups beside each other. After an error, or once stopped()
    says so, no further platform starts. Those at work finish first, so that their guests are shut down, and then the first
    error is raised."""
    if failed is None:
        failed = threading.Event()

    def walk(group: tuple[str, ...]) -> None:
        for target in group:
            if failed.is_set() or stopped():
                return
            try:
                step(target)
            except BaseException:
                failed.set()
                raise

    if len(groups) == 1:
        return walk(groups[0])
    with concurrent.futures.ThreadPoolExecutor(len(groups)) as workers:
        walks = [workers.submit(walk, group) for group in groups]
    errors = [error for done in walks if (error := done.exception()) is not None]
    if errors:
        raise next((e for e in errors if not isinstance(e, InterruptedWait)), errors[0])


class Session:
    """A place's guest or emulator, one at a time. use(target, keep=True) leaves it on for the next use of the same target,
    which saves a boot between a place's last platform in phase 1 and the same platform's loads in phase 2."""

    def __init__(self, config: dict):
        self.config, self.target, self.on = config, None, None

    @contextlib.contextmanager
    def use(self, target: str, keep: bool = False):
        if self.target != target:
            self.close()
            on = target_session(target, self.config[target])
            on.__enter__()
            self.target, self.on = target, on
        try:
            yield
        finally:
            if not keep:
                self.close()

    def close(self) -> None:
        on, self.target, self.on = self.on, None, None
        if on is not None:
            on.__exit__(None, None, None)


class WholeLines:
    """Standard output for several platforms at once: whole lines only, whichever thread prints them."""

    def __init__(self, out):
        self.out, self.parts, self.lock = out, threading.local(), threading.Lock()

    def write(self, text: str) -> int:
        lines = (getattr(self.parts, "rest", "") + text).split("\n")
        self.parts.rest = lines.pop()
        if lines:
            with self.lock:
                self.out.write("\n".join(lines) + "\n")
                self.out.flush()
        return len(text)

    def flush(self) -> None:
        """A line is written once it is whole."""

    def __getattr__(self, name: str):
        return getattr(self.out, name)


def mark_of(path: Path) -> str:
    """What the check that a --wait names has said: "" while it is at work, "ok", or why it failed."""
    try:
        return path.read_text(encoding="utf-8", errors="replace").strip()
    except FileNotFoundError:
        return ""


class InterruptedWait(cs.CorpusError):
    """A check beside this one was interrupted, so this gate had to stop too."""


def check_word(name: str, said: str) -> None:
    if said and said != "ok":
        error = InterruptedWait if said.startswith("interrupted: ") else cs.CorpusError
        raise error(f"the check that {name} waits for failed: {said[:300]}")


def check_marks(marks: dict[str, Path]) -> None:
    for name, path in marks.items():
        check_word(name, mark_of(path))


def waited(marks: dict[str, Path], name: str, limit: float = 3 * 3600, stopped=lambda: False) -> None:
    """Until the other check that --wait names for this place (or for the Linux corpus) has ended well."""
    if name not in marks:
        return
    end = time.monotonic() + limit
    while not (said := mark_of(marks[name])):
        check_marks(marks)
        if stopped():
            return
        if time.monotonic() > end:
            raise cs.CorpusError(f"{name}: no word in {marks[name]} for {limit / 3600:.0f} h")
        time.sleep(2)
    check_word(name, said)


def wait_option(text: str) -> tuple[str, Path]:
    name, equals, path = text.partition("=")
    if not (name and equals and path):
        raise argparse.ArgumentTypeError(f"{text}: expected NAME=FILE")
    return name, Path(path)


def replay_reader(reader_target: str, specs: list[LoadSpec], session, corpora_by_key: dict[tuple[str, str], Path],
                  readers_by_key: dict[tuple[str, str], dict[str, cs.Build]], platforms: dict[str, Platform],
                  config: dict, work: Path, discs: Path | None) -> list[dict]:
    """One platform's planned loads (Parts 2-5), in its session."""
    is_linux = reader_target == "linux-x86_64"
    results = []
    with _noop_ctx() if is_linux else session:
        if not is_linux:
            platforms[reader_target].connect()
        try:
            wine = not is_linux and config[reader_target]["backend"] == "wine"
            with wine_session(config[reader_target]) if wine else _noop_ctx():
                t_reader = time.monotonic()
                try:
                    for idx, spec in enumerate(specs):
                        writer_corpus = corpora_by_key.get((spec.writer_target, spec.writer_release))
                        reader_corpus = corpora_by_key.get((spec.reader_target, spec.reader_release))
                        reader_map = readers_by_key.get((spec.reader_target, spec.reader_release), {})
                        reader_build = reader_map.get(spec.config)
                        if writer_corpus is None or reader_build is None:
                            loaded = cs.Loaded(False, [f"missing corpus or reader for {spec.label}"], [])
                        else:
                            run_dir = work / "sample" / f"p{spec.part}" / f"{idx:03d}-{spec.reader_target}"
                            loaded = execute_planned_load(spec, writer_corpus, reader_build, reader_corpus, run_dir, discs)
                        results.append({
                            "part": spec.part, "label": spec.label, "ok": loaded.ok,
                            "how": loaded.how, "seconds": round(loaded.seconds, 1),
                            "problems": loaded.problems, "notes": loaded.notes,
                        })
                        if loaded.notes:
                            print(f"NOTE  {spec.label}: {'; '.join(loaded.notes)}", flush=True)
                        if loaded.ok:
                            print(f"PASS  {spec.label} ({loaded.how}, {loaded.seconds:.1f}s)", flush=True)
                        else:
                            print(f"FAIL  {spec.label}: {'; '.join(loaded.problems)}", flush=True)
                finally:
                    print(f"state-platform: {reader_target} phase 2 ({len(specs)} loads) in "
                          f"{time.monotonic() - t_reader:.1f}s", flush=True)
        finally:
            if not is_linux:
                platforms[reader_target].disconnect()
    return results


def replay_sampled_plan(plan: GatePlan, corpora_by_key: dict[tuple[str, str], Path],
                        readers_by_key: dict[tuple[str, str], dict[str, cs.Build]],
                        platforms: dict[str, Platform], config: dict, work: Path,
                        discs: Path | None, sessions: dict[str, Session] | None = None,
                        marks: dict[str, Path] | None = None) -> dict:
    """Run all planned loads (Parts 2-5), grouped by reader_target so at most one guest/emulator runs at a time in a place."""
    by_reader: dict[str, list[LoadSpec]] = {}
    for spec in plan.loads:
        by_reader.setdefault(spec.reader_target, []).append(spec)
    found = {}
    groups = places(config)
    if sessions is None:
        sessions = {target: Session(config) for group in groups for target in group}

    def one(target: str) -> None:
        if target in by_reader:
            check_marks(marks or {})
            session = None if target == "linux-x86_64" else sessions[target].use(target)
            found[target] = replay_reader(target, by_reader[target], session, corpora_by_key, readers_by_key,
                                          platforms, config, work, discs)

    try:
        if len(groups) == 1:
            beside([ALL_PLATFORMS], one)
        else:   # each place's guest that is still on from phase 1 comes first; Linux needs no guest
            beside([("linux-x86_64",), *(tuple(reversed(group)) for group in groups)], one)
    except InterruptedWait:
        if not any(not rec["ok"] for batch in found.values() for rec in batch):
            raise
    results = [rec for target in ALL_PLATFORMS for rec in found.get(target, [])]
    failures = [rec for rec in results if not rec["ok"]]

    summary = {
        "mode": "sample",
        "cases": plan.cases,
        "counts": plan.counts(),
        "passed": len(failures) == 0,
        "loads": results,
    }
    if failures:
        work.mkdir(parents=True, exist_ok=True)
        cs.write_json(work / "sample-failures.json", summary)
        raise cs.CorpusError(f"{len(failures)} of {len(results)} sampled loads failed "
                             f"(first: {failures[0]['label']}: {'; '.join(failures[0]['problems'])})")
    return summary


def replay_current(writer: Path, readers: dict[str, cs.Build], work: Path, jobs: int, discs: Path | None,
                   *, relocated: bool = False):
    records = [rec for rec in cs.read_manifest(writer)["cases"] if rec["config"] in readers]
    if not records:
        raise cs.CorpusError(f"{writer}: no compatible region and engine")

    def one(rec):
        try:
            return cs.check_load(readers[rec["config"]], writer, rec, work / rec["id"], discs,
                                 require_relocation=relocated)
        except (cs.CorpusError, OSError, subprocess.SubprocessError) as error:
            return cs.Loaded(False, [str(error)], [])

    failures, notes = {}, {}
    with concurrent.futures.ThreadPoolExecutor(jobs) as workers:
        for rec, result in zip(records, workers.map(one, records)):
            case = rec["id"]
            if result.notes:
                notes[case] = result.notes
                print(f"NOTE  {writer}: {case}: {'; '.join(result.notes)}", flush=True)
            if not result.ok:
                failures[case] = result.problems
                print(f"FAIL  {writer}: {case}: {'; '.join(result.problems)}", flush=True)
    return len(records), failures, notes


def replay_matrix(tag: str, runtimes: dict, work: Path, discs: Path | None, *, use=None):
    # Compare every pair that shares a region and engine. Each historical
    # corpus has the platform's own slot, schema and continuation logs.
    totals = {}
    failures = []
    for reader, (platform, candidate, readers) in runtimes.items():
        jobs = platform.jobs if platform else cs.default_jobs()
        for writer, (source, corpus, _) in runtimes.items():
            if source is None and platform is None:
                continue  # Linux already passed the upstream gate.
            if use:
                use(reader)
            pair = f"{writer} to {reader}"
            at = work / "matrix" / reader / writer
            pair_failures = []
            new_loads = 0
            current_failures, current_notes = {}, {}
            relocated = writer == reader == "windows-x64" and platform.relocation_preload is not None
            mode = "relocated" if relocated else "current"
            if writer != reader or relocated:
                current_readers = readers
                if relocated:
                    # Use the zip's own slots even on a resumed gate. The history below still needs
                    # the unmodified runners, including for older releases with two executables.
                    current_readers = {
                        key: replace(b, runner=wine_runner(b.exe, platform.config,
                                                           relocation_preload=platform.relocation_preload))
                        for key, b in readers.items()
                    }
                new_loads, current_failures, current_notes = replay_current(
                    corpus, current_readers, at / "current", jobs, discs, relocated=relocated)
                if current_failures:
                    pair_failures.append(f"{len(current_failures)} of {new_loads} {mode} loads failed: "
                                         f"{', '.join(current_failures)} (logs in {at / 'current'})")
            history = corpus.parent
            previous = [(d, m) for d, m in cs.corpora(history) if m["order"] < cs.release_order(tag)]
            if previous:
                # Backward loads run on the writer's runner, forward loads on
                # the reader's. A dedicated mobile runner must stay serial.
                run = functools.partial(compat.run, history, new_corpus=candidate, new_builds=readers, new_release=tag,
                                        work=at / "history", reader_for=source.reader if source else None,
                                        discs=discs, jobs=min(jobs, source.jobs) if source else jobs)
                if use and reader != writer:
                    # A full comparison normally mixes the two directions. Finish with one guest before booting the other.
                    forward = run(directions=("forward",))
                    use(writer)
                    result = run(directions=("backward",))
                    if forward.earlier != result.earlier:
                        result.errors.append("the earlier releases changed between directions")
                    result.loads[:0] = forward.loads
                    result.errors[:0] = forward.errors
                    result.left_out.extend(x for x in forward.left_out if x not in result.left_out)
                    result.uncovered.extend(x for x in forward.uncovered if x not in result.uncovered)
                    result.seconds += forward.seconds
                else:
                    result = run()
                try:
                    require_result(result, allowed_uncovered="windows-x64" in (writer, reader))
                except cs.CorpusError as error:
                    pair_failures.append(str(error))
                counts = result.summary()
            else:
                counts = {"loads": 0, "earlier": []}
            totals[pair] = {"current": new_loads, **counts, "failures": pair_failures}
            if current_failures:
                totals[pair]["current_problems"] = current_failures
            if current_notes:
                totals[pair]["current_notes"] = current_notes
            if relocated:
                totals[pair]["relocated"] = True
            if pair_failures:
                failures.append(pair)
                print(f"FAIL  {pair}: {'; '.join(pair_failures)}", flush=True)
            else:
                print(f"state-platform: {pair}: {new_loads} {mode} and {counts['loads']} historical loads", flush=True)
    if failures:
        work.mkdir(parents=True, exist_ok=True)
        cs.write_json(work / "matrix-failures.json", totals)
        raise cs.CorpusError(f"{len(failures)} platform comparisons failed: {', '.join(failures)}")
    return totals


def replay_memory_cards(runtimes: dict, fixtures: dict, work: Path, discs: Path | None,
                        *, retry: bool = False):
    counts = {}
    failures = []
    for target, (_, _, builds) in runtimes.items():
        for cfg, b in builds.items():
            fixture = fixtures[b.region]
            image = Path(fixture["image"]).expanduser().resolve()
            pad = Path(fixture["pad"]).expanduser().resolve()
            if image.stat().st_size != 128 * 1024 or int(fixture["field"]) == 490:
                raise cs.CorpusError(f"{image}: need a raw card that continues past the title screen")
            end, expected = int(fixture["quit_at"]), int(fixture["field"])
            field = re.compile(rf"^F \d+ \d+ {expected}\s")

            def run_card_once(out: Path) -> str | None:
                cards = out / "cards"
                cards.mkdir(parents=True, exist_ok=True)
                card = cards / "card1.mcd"
                shutil.copy2(image, card)
                env = {"XG_STATE_DIR": str(out / "states"), "XG_PAD_SCRIPT": str(pad),
                       "XG_INVARIANT_LOG": "invariants.log", "XG_SWEEP_LOG": "sweep.log",
                       "XG_DISC2": str(cs.disc_path(b.region, "2", discs))}
                try:
                    code = b.play(out, cs.disc_path(b.region, "1", discs), end, env)
                    if code:
                        return f"memory card did not resume the fixture intact (exit {code})"
                    if not any(field.match(row) for row in cs.log_rows(out / "sweep.log", 0, end)):
                        return f"memory card did not reach field {expected}"
                    if cs.sha256(card) != cs.sha256(image):
                        return "memory card changed during replay"
                except (cs.CorpusError, OSError, subprocess.SubprocessError) as error:
                    return str(error) or type(error).__name__
                return None

            base_out = work / "cards" / target / cfg
            problem = run_card_once(base_out)
            if problem is not None and retry:
                second = run_card_once(work / "cards" / target / f"{cfg}-retry")
                if second is None:
                    print(f"NOTE  {target}/{cfg}: memory card retried alone after ({problem}): passed on second try",
                          flush=True)
                    problem = None
                else:
                    problem = f"attempt 1: {problem}; attempt 2 (alone): {second}"
            if problem is not None:
                failures.append(f"{target}/{cfg}")
                print(f"FAIL  {target}/{cfg}: {problem}", flush=True)
                continue
            counts[target] = counts.get(target, 0) + 1
            print(f"state-platform: {target}/{cfg} continued from the portable memory card", flush=True)
    if failures:
        raise cs.CorpusError(f"memory card replay failed on {', '.join(failures)}")
    return counts


def background(args) -> int:
    if not re.fullmatch(r"[0-9a-f]{64}", args.background):
        raise cs.CorpusError("expected the draft artifact fingerprint")
    # The check before the tag can leave a sampled pass here for the very same files.
    suffix = "-full" if args.full else ""
    folder = (args.work / "jobs" / args.tag / (args.background + suffix)).resolve()
    folder.mkdir(parents=True, exist_ok=True)
    receipt, log = folder / "result.json", folder / "gate.log"
    unit = f"xg-platform-gate-{args.tag}-{args.background[:16]}{suffix}"
    status = subprocess.run(["systemctl", "--user", "show", "--value", "--property=ActiveState", unit],
                            capture_output=True, text=True, check=False).stdout.strip()
    if receipt.is_file():
        problem = None
        try:
            result = json.loads(receipt.read_text(encoding="utf-8"))
            if not isinstance(result, dict):
                raise ValueError("expected a JSON object")
            if "exit" not in result:
                raise ValueError("missing exit")
            code = result["exit"]
            if type(code) is not int:
                raise ValueError(f"exit must be an integer, got {type(code).__name__}")
            if code != 0 and code % 256 == 0:
                raise ValueError(f"exit {code} would wrap to status 0")
        except (ValueError, RecursionError) as error:
            problem = str(error)
            code = 1
        if code != 0:
            failed = receipt.rename(folder / f"failed-{receipt.stat().st_mtime_ns}.json")
            if problem:
                print(f"state-platform: FAIL: {receipt}: invalid JSON verdict ({problem}), kept at {failed}",
                      file=sys.stderr)
            if status == "failed":
                subprocess.run(["systemctl", "--user", "reset-failed", unit], check=True)
        if log.is_file():
            print("\n".join(log.read_text(errors="replace").splitlines()[-8:]))
        return code
    if status == "failed":
        subprocess.run(["systemctl", "--user", "reset-failed", unit], check=True)
        print(f"state-platform: {args.tag} runtime worker exited without a verdict, log {log}")
        return 1
    if status not in ("active", "activating", "deactivating"):
        forwarded = iter(sys.argv[1:])
        worker = []
        for token in forwarded:
            if token == "--":
                worker.extend(("--result-file", str(receipt), token, *forwarded))
                break
            option, equals, _ = token.partition("=")
            if option.startswith("--") and "--background".startswith(option):
                # argparse has already accepted this option and its value.
                if not equals:
                    next(forwarded)
            else:
                worker.append(token)
        else:
            worker.extend(("--result-file", str(receipt)))
        metadata = [f"--setenv={key}={os.environ[key]}" for key in
                    ("DISPLAY", "WAYLAND_DISPLAY", "XDG_RUNTIME_DIR", "SSH_AUTH_SOCK", "PATH",
                     "XG_VK_DEVICE", "VK_DRIVER_FILES", "VK_ICD_FILENAMES",
                     "__EGL_VENDOR_LIBRARY_FILENAMES", "__GLX_VENDOR_LIBRARY_NAME") if key in os.environ]
        subprocess.run(["systemd-run", "--user", "--quiet", f"--unit={unit}",
                        "--property=Nice=19", "--property=RuntimeMaxSec=48h", "--property=IOSchedulingClass=idle",
                        f"--property=StandardOutput=append:{log}", "--property=StandardError=inherit",
                        f"--working-directory={Path.cwd()}", *metadata,
                        sys.executable, str(Path(__file__).resolve()), *worker], check=True)
    print(f"state-platform: {args.tag} runtime tests are running, log {log}", flush=True)
    return 75


def read_config(path: Path) -> dict:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (ValueError, RecursionError) as error:
        raise cs.CorpusError(f"{path}: invalid UTF-8 JSON ({error})") from error
    if not isinstance(data, dict):
        raise cs.CorpusError(f"{path}: expected a JSON object")
    return data


def check_fields(where: str, data: dict, **fields: type) -> None:
    if not isinstance(data, dict):
        raise cs.CorpusError(f"{where}: expected an object")
    for key, kind in fields.items():
        value = data.get(key)
        if kind is int:
            try:
                int(value)
            except (TypeError, ValueError, OverflowError) as error:
                raise cs.CorpusError(f"{where}.{key}: expected a value convertible to an integer") from error
        elif kind is list:
            if not isinstance(value, list) or not all(isinstance(arg, str) for arg in value):
                raise cs.CorpusError(f"{where}.{key}: expected a list of strings")
            if not value and key != "launcher":
                raise cs.CorpusError(f"{where}.{key}: expected a nonempty command list")
        elif not isinstance(value, kind):
            expected = "an object" if kind is dict else "a string"
            raise cs.CorpusError(f"{where}.{key}: expected {expected}")


def check_runner(where: str, target: str, runner: dict) -> None:
    check_fields(where, runner, backend=str)
    backend = runner["backend"]
    if backend == "adb" and target in ABIS:
        check_fields(where, runner, serial=str)
        if "adb" in runner:
            check_fields(where, runner, adb=str)
        if "timeout" in runner:
            check_fields(where, runner, timeout=int)
        if "picker_gone" in runner:
            check_fields(where, runner, picker_gone=int)
    elif backend == "ssh-freebsd" and target == "freebsd-amd64":
        check_fields(where, runner, ssh=list, discs=str, work=str)
        if "launcher" in runner:
            check_fields(where, runner, launcher=list)
    elif backend == "ssh-windows" and target == "windows-x64":
        check_fields(where, runner, ssh=list, scp=list, host=str, discs=str, work=str)
        if runner.get("vulkan_driver"):
            check_fields(where, runner, vulkan_driver=str)
    elif (backend == "wine" and target == "windows-x64") or backend == "command":
        check_fields(where, runner, command=list)
        if backend == "wine":
            check_fields(where, runner, prefix=str)
        if "jobs" in runner:
            check_fields(where, runner, jobs=int)
    else:
        raise cs.CorpusError(f"{where}.backend: unsupported runtime backend {backend}")
    if "start" in runner:
        check_fields(where, runner, start=list, stop=list)
    elif "stop" in runner:
        check_fields(where, runner, stop=list)
    for key in ("start_timeout", "stop_timeout"):
        if key in runner:
            check_fields(where, runner, **{key: int})
            if int(runner[key]) <= 0:
                raise cs.CorpusError(f"{where}.{key}: expected a positive timeout")
    if "place" in runner:
        check_fields(where, runner, place=str)
        if not runner["place"] or runner["place"] != runner["place"].strip():
            raise cs.CorpusError(f"{where}.place: expected a name without leading or trailing spaces")
    relocation_preload(runner, where)


def otherwise(runner: dict) -> dict:
    """The runner for when its `ready` says no: its own fields, with those of `otherwise` in their place."""
    fields = {key: value for key, value in runner.items() if key not in ("ready", "otherwise")}
    return {**fields, **runner["otherwise"]}


def choices(runner: dict) -> tuple[dict, ...]:
    """Both ways a platform may run, without asking either computer to do anything."""
    return (runner, otherwise(runner)) if "otherwise" in runner else (runner,)


def read_runners(path: Path) -> dict:
    # The runner constructors can contact their guests immediately. Check all targets first.
    config = read_config(path)
    for target in TARGETS:
        if target not in config:
            raise cs.CorpusError(f"{path}: missing runtime configuration for {target} (expected an object)")
        runner = config[target]
        where = f"{path}: {target}"
        check_runner(where, target, runner)
        if "ready" in runner or "otherwise" in runner:   # one without the other would do nothing, or fail only on that day
            check_fields(where, runner, ready=list, otherwise=dict)
            if nested := runner["otherwise"].keys() & {"ready", "otherwise"}:
                raise cs.CorpusError(f"{where}.otherwise: {', '.join(sorted(nested))}: there is only one other way")
            if "place" in runner:   # else the other computer would seem to be as free as the one that is off
                check_fields(f"{where}.otherwise", runner["otherwise"], place=str)
            check_runner(f"{where}.otherwise", target, otherwise(runner))
    serials = [{r["serial"] for r in choices(config[t]) if r["backend"] == "adb"} for t in ABIS]
    if set.intersection(*serials):
        fields = ", ".join(f"{t}.serial" for t in ABIS)
        raise cs.CorpusError(f"{path}: {fields}: Android ABIs require separate dedicated device serials")
    cards = config.get("memory_cards")
    check_fields(f"{path}: memory_cards", cards, us=dict, jp=dict)
    for region in ("us", "jp"):
        fixture = cards[region]
        where = f"{path}: memory_cards.{region}"
        check_fields(where, fixture, image=str, pad=str, field=int, quit_at=int)
        for key in ("image", "pad"):
            if not Path(fixture[key]).expanduser().is_file():
                raise cs.CorpusError(f"{where}.{key}: missing {region.upper()} memory card fixture or pad script")
    return config


def where_they_run(config: dict, limit: int = 120) -> dict:
    """The runners for this run: each `ready` is asked once, and a platform that cannot run in its place runs `otherwise`."""
    chosen = dict(config)
    for target in TARGETS:
        runner = config[target]
        if "ready" not in runner:
            continue
        try:
            asked = subprocess.run(runner["ready"], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                   text=True, errors="replace", timeout=limit)
            no = (asked.stdout.strip().splitlines() or [f"exit {asked.returncode}"])[-1] if asked.returncode else ""
        except (OSError, subprocess.TimeoutExpired) as error:
            no = str(error)
        if no:
            chosen[target] = otherwise(runner)
            print(f"{target}: not in its place {runner.get('place', '')!r} ({no[:200]}); this time in "
                  f"{chosen[target].get('place', '')!r}", flush=True)
    return chosen


def published_tags(assets_from: Path | None) -> set[str]:
    if assets_from is None:
        return cs.ReleaseCache().published_tags()
    return {p.name for p in assets_from.iterdir() if p.is_dir()}


def discover_history(tag: str, linux_corpora: Path, archive: Path, assets_from: Path | None,
                     published: set[str] | None = None
                     ) -> tuple[dict[str, list[str]], dict[tuple[str, str], set[str]], dict[tuple[str, str], set[str]]]:
    """A withdrawn release can still have canonical corpora in the archive. Only published releases count."""
    if published is None:
        published = published_tags(assets_from)
    history: dict[str, list[str]] = {}
    avail_cfgs: dict[tuple[str, str], set[str]] = {}
    avail_cases: dict[tuple[str, str], set[str]] = {}
    linux_tags = []
    if linux_corpora.is_dir():
        for d, m in cs.corpora(linux_corpora):
            rel = m["release"]
            if rel in published and cs.TAG.fullmatch(rel) and cs.release_order(rel) < cs.release_order(tag):
                linux_tags.append(rel)
                avail_cfgs[("linux-x86_64", rel)] = set(m["configs"])
                avail_cases[("linux-x86_64", rel)] = {r["case"] for r in m["cases"]}
    history["linux-x86_64"] = sorted(set(linux_tags), key=cs.release_order)
    for target in TARGETS:
        t_dir = archive / target
        found = []
        if t_dir.is_dir():
            for d, m in cs.corpora(t_dir):
                rel = m["release"]
                if rel in published and cs.TAG.fullmatch(rel) and cs.release_order(rel) < cs.release_order(tag):
                    found.append(rel)
                    avail_cfgs[(target, rel)] = set(m["configs"])
                    avail_cases[(target, rel)] = {r["case"] for r in m["cases"]}
        if not found and target != "freebsd-amd64":
            # Historical releases will be captured from assets_from or GitHub releases if absent in archive.
            if assets_from is not None and assets_from.is_dir():
                found = [r for r in history["linux-x86_64"] if (assets_from / r / asset_name(r, target)).is_file()]
            else:
                found = list(history["linux-x86_64"])
        history[target] = sorted(set(found), key=cs.release_order)
    return history, avail_cfgs, avail_cases


def print_plan(args) -> int:
    history, avail_cfgs, avail_cases = discover_history(
        args.tag, args.linux_corpora.resolve(), args.archive.resolve(),
        args.assets_from.resolve() if args.assets_from else None)
    plan = build_plan(args.tag, history, available_configs=avail_cfgs, available_cases=avail_cases)
    print(plan.summary_line())
    for spec in plan.loads:
        print(f"  {spec.label}")
    return 0


def current_linux_corpus(root: Path, tag: str, draft: dict | None, draft_path: Path | None) -> tuple[Path, dict]:
    """Only the current draft can use the Linux gate's pending corpus. History stays canonical."""
    current_dir = root / tag
    pending = root / f".{tag}.pending"
    if draft is not None and os.path.lexists(pending):
        if os.path.lexists(current_dir) or pending.is_symlink():
            raise cs.CorpusError(f"{tag}: ambiguous staged Linux corpus")
        current_dir = pending
    current = cs.read_manifest(current_dir)
    if current["release"] != tag:
        raise cs.CorpusError(f"{tag}: Linux corpus names another release")
    gate = current.get("gate")
    if not current["canonical"] or not isinstance(gate, dict) or gate.get("passed") is not True:
        raise cs.CorpusError(f"{tag}: its Linux release gate must pass first")
    if draft is not None:
        source = current["source"]
        if source["tarball"] != f"xenogears-pc-{tag[1:]}-linux-x86_64.tar.gz":
            raise cs.CorpusError(f"{tag}: unexpected Linux tarball")
        check_draft_asset(draft, source["tarball"], source["sha256"], draft_path)
    return current_dir, current


def gate_sampled(args) -> int:
    config = read_runners(args.runners.expanduser())
    draft = None
    if args.draft_assets is not None:
        assets = read_config(args.draft_assets)
        check_fields(f"{args.draft_assets}: draft", assets, tag=str, digests=dict)
        if assets["tag"] != args.tag:
            raise cs.CorpusError(f"{args.draft_assets}: tag: {args.tag}: the draft manifest names another release")
        draft = assets["digests"]
        for name, value in draft.items():
            if not isinstance(value, str):
                raise cs.CorpusError(f"{args.draft_assets}: digests.{name}: expected a string")
    linux = args.linux_corpora.resolve()
    archive = args.archive.resolve()
    waits = getattr(args, "wait", ())
    marks = dict(waits)
    if len(marks) != len(waits):
        raise cs.CorpusError("--wait: give only one file for each name")
    names = {runner.get("place") for t in TARGETS for runner in choices(config[t])}
    if "linux" in marks and "linux" in names:
        raise cs.CorpusError("--wait: linux names the Linux gate and cannot name a place too")
    if unknown := marks.keys() - {"linux"} - names:
        raise cs.CorpusError(f"--wait: {', '.join(sorted(unknown))}: no such place in {args.runners}")
    config = where_they_run(config)
    linux_now = None if "linux" in marks else current_linux_corpus(linux, args.tag, draft, args.draft_assets)
    published = published_tags(args.assets_from)
    cs.require_release_history(linux, before=args.tag, published=published)
    linux_by_rel = {m["release"]: (d, m) for d, m in cs.corpora(linux)
                    if m["release"] in published and m["order"] < cs.release_order(args.tag)}
    history, avail_cfgs, avail_cases = discover_history(
        args.tag, linux, archive, args.assets_from.resolve() if args.assets_from else None, published)
    plan = build_plan(args.tag, history, available_configs=avail_cfgs, available_cases=avail_cases)
    print(plan.summary_line(), flush=True)

    work = Path(tempfile.mkdtemp(prefix=f"{args.tag}-", dir=args.work))
    try:
        if args.assets_from is None:
            dest = work / "draft"
            download(args.tag, [asset_name(args.tag, t) for t in TARGETS], dest)
        else:
            dest = args.assets_from.resolve() / args.tag
        digests = {}
        for target in TARGETS:
            name = asset_name(args.tag, target)
            digest = check_asset(dest / name)
            if draft is not None:
                check_draft_asset(draft, name, digest, args.draft_assets)
            digests[target] = digest

        cache = cs.ReleaseCache()
        corpora_by_key: dict[tuple[str, str], Path] = {}
        readers_by_key: dict[tuple[str, str], dict[str, cs.Build]] = {}

        def take_linux(current_dir: Path, current: dict) -> None:
            linux_readers = {}
            for key, info in current["configs"].items():
                exe = cache.executable(args.tag, info["executable"], current_dir)
                if cs.image_id(exe) != info.get("image_id", info["build"]):
                    raise cs.CorpusError(f"{args.tag}: wrong Linux executable for {key}")
                linux_readers[key] = cs.record_build(info, exe)
            corpora_by_key[("linux-x86_64", args.tag)] = current_dir
            readers_by_key[("linux-x86_64", args.tag)] = linux_readers

        if linux_now is not None:
            take_linux(*linux_now)
        for old_rel in plan.history_releases.get("linux-x86_64", []):
            old_dir, old_m = linux_by_rel[old_rel]
            corpora_by_key[("linux-x86_64", old_rel)] = old_dir
            old_readers = {}
            for key, info in old_m["configs"].items():
                exe = cache.executable(old_rel, info["executable"], old_dir)
                old_readers[key] = cs.record_build(info, exe)
            readers_by_key[("linux-x86_64", old_rel)] = old_readers

        platforms = {target: Platform(target, config[target], work / target,
                                      defer_connect=bool(marks) or "start" in config[target]) for target in TARGETS}
        # Pre-validate all draft release artifacts and their schemas before booting any VM or emulator.
        for target in TARGETS:
            platforms[target].builds(args.tag, dest / asset_name(args.tag, target), digests[target])
        runtimes: dict[str, tuple[Platform | None, Path, dict[str, cs.Build]]] = {}
        capture_failures = []
        card_results: dict[str, int] = {}
        card_failures: list[str] = []
        groups = places(config)
        sessions = {target: session for group in groups for session in [Session(config)] for target in group}

        def phase_one(target: str) -> None:
            """A platform's draft and needed history captured, and its memory cards run."""
            waited(marks, config[target].get("place", ""), stopped=stopped)
            if stopped():
                return
            needed_rels = [(r, linux_by_rel[r][1]) for r in plan.history_releases.get(target, []) if r in linux_by_rel]
            t_phase1 = time.monotonic()
            last = len(groups) > 1 and any(group[-1] == target for group in groups)
            with sessions[target].use(target, keep=last):
                platforms[target].connect()
                with wine_session(config[target]) if config[target]["backend"] == "wine" else _noop_ctx():
                    try:
                        plat, corpus, builds = run_target(
                            platforms[target], args.tag, dest / asset_name(args.tag, target),
                            archive, needed_rels, work, args.assets_from, args.discs,
                            replace_draft=draft is not None and args.tag not in published,
                            cases=plan.cases, allow_superset=True)
                        runtimes[target] = (plat, corpus, builds)
                        corpora_by_key[(target, args.tag)] = corpus
                        readers_by_key[(target, args.tag)] = builds
                        for old_rel in plan.history_releases.get(target, []):
                            old_dir = archive / target / old_rel
                            if (old_dir / "manifest.json").is_file():
                                corpora_by_key[(target, old_rel)] = old_dir
                                old_m = cs.read_manifest(old_dir)
                                readers_by_key[(target, old_rel)] = {
                                    cfg: plat.reader(old_rel, info, old_dir) for cfg, info in old_m["configs"].items()
                                }
                        try:
                            one_cards = replay_memory_cards({target: (plat, corpus, builds)},
                                                            config["memory_cards"], work, args.discs, retry=True)
                            card_results.update(one_cards)
                        except cs.CorpusError as error:
                            card_failures.append(str(error))
                    except cs.CorpusError as error:
                        capture_failures.append(target)
                        print(f"FAIL  {target}: {error}", flush=True)
                    finally:
                        print(f"state-platform: {target} phase 1 (capture + cards) in "
                              f"{time.monotonic() - t_phase1:.1f}s", flush=True)
                        platforms[target].disconnect()

        failed = threading.Event()

        def stopped() -> bool:
            """No further platform starts: one could not be captured, or a check that this gate runs beside failed."""
            return failed.is_set() or bool(capture_failures) or any(mark_of(path) not in ("", "ok") for path in marks.values())

        def problems():
            errors = [f"could not capture the complete corpus on {', '.join(capture_failures)}"] if capture_failures else []
            return errors + card_failures

        results = {}
        try:
            with contextlib.redirect_stdout(WholeLines(sys.stdout)) if len(groups) > 1 else _noop_ctx():
                beside(groups, phase_one, stopped, failed=failed)
                failures = problems()
                if not capture_failures:
                    for name in marks:   # also one that failed while the platforms were at work
                        waited(marks, name)
                    if linux_now is None:
                        take_linux(*current_linux_corpus(linux, args.tag, draft, args.draft_assets))
                    # Refresh plan against exact available configs and cases of captured historical corpora.
                    actual_cfgs = {k: set(cs.read_manifest(p)["configs"]) for k, p in corpora_by_key.items()}
                    actual_cases = {k: {r["case"] for r in cs.read_manifest(p)["cases"]} for k, p in corpora_by_key.items()}
                    plan = build_plan(args.tag, {t: [r for (tt, r) in corpora_by_key if tt == t and r != args.tag]
                                                 for t in ALL_PLATFORMS},
                                      cases=plan.cases, available_configs=actual_cfgs, available_cases=actual_cases)
                    try:
                        results = replay_sampled_plan(plan, corpora_by_key, readers_by_key, platforms, config, work, args.discs,
                                                      sessions, marks)
                    except InterruptedWait:
                        raise
                    except cs.CorpusError as error:
                        failures.append(str(error))
                    if not failures:
                        check_marks(marks)
        except InterruptedWait:
            failures = problems()   # a machine going away cannot turn a known failure into a retry
            if not failures:
                raise
        finally:
            # One stop can time out. Give every other place its turn to stop too.
            with contextlib.ExitStack() as closing:
                for session in dict.fromkeys(sessions.values()):
                    closing.callback(session.close)
        if failures:
            raise cs.CorpusError("; ".join(failures))
        for target in TARGETS:
            _, corpus, _ = runtimes[target]
            manifest = cs.read_manifest(corpus)
            manifest["matrix"] = results
            manifest["memory_cards"] = card_results
            retained = corpus.parent / args.tag
            if corpus == retained:
                cs.write_json(retained / "manifest.json", manifest)
            else:
                file_corpus(corpus, retained, manifest)
    except Exception:
        print(f"state-platform: failed run files retained in {work}", file=sys.stderr)
        raise
    shutil.rmtree(work)
    print(f"state-platform: {args.tag} all runtime platforms passed (sampled)")
    return 0


@contextlib.contextmanager
def _noop_ctx():
    yield


def gate(args) -> int:
    if not getattr(args, "full", False):
        return gate_sampled(args)
    config = where_they_run(read_runners(args.runners.expanduser()))
    draft = None
    if args.draft_assets is not None:
        assets = read_config(args.draft_assets)
        check_fields(f"{args.draft_assets}: draft", assets, tag=str, digests=dict)
        if assets["tag"] != args.tag:
            raise cs.CorpusError(f"{args.draft_assets}: tag: {args.tag}: the draft manifest names another release")
        draft = assets["digests"]
        for name, value in draft.items():
            if not isinstance(value, str):
                raise cs.CorpusError(f"{args.draft_assets}: digests.{name}: expected a string")
    linux = args.linux_corpora.resolve()
    current_dir, current = current_linux_corpus(linux, args.tag, draft, args.draft_assets)
    published = published_tags(args.assets_from)
    cs.require_release_history(linux, before=args.tag, published=published)
    releases = [(m["release"], m) for _, m in cs.corpora(linux)
                if m["release"] in published and m["order"] < cs.release_order(args.tag)]
    work = Path(tempfile.mkdtemp(prefix=f"{args.tag}-", dir=args.work))
    try:
        managed = any("start" in config[t] or "stop" in config[t] for t in TARGETS)
        platforms = {target: Platform(target, config[target], work / target, defer_connect=managed) for target in TARGETS}
        if args.assets_from is None:
            # Every platform's artifact is the draft's: the FreeBSD package too, which the release cutter's
            # FreeBSD step built (tools/freebsd_release_vm.py) and uploaded before this gate runs.
            dest = work / "draft"
            download(args.tag, [asset_name(args.tag, t) for t in TARGETS], dest)
        else:
            dest = args.assets_from.resolve() / args.tag
        for target in TARGETS:
            name = asset_name(args.tag, target)
            digest = check_asset(dest / name)
            if draft is not None:
                check_draft_asset(draft, name, digest, args.draft_assets)
        cache = cs.ReleaseCache()
        readers = {}
        for key, info in current["configs"].items():
            exe = cache.executable(args.tag, info["executable"], current_dir)
            # A position-independent release (every Linux one, xg-89ft.12) wrote its corpus at a random address:
            # its build id holds that load bias, and the corpus records the executable's image id beside it.
            if cs.image_id(exe) != info.get("image_id", info["build"]):
                raise cs.CorpusError(f"{args.tag}: wrong Linux executable for {key}")
            readers[key] = cs.record_build(info, exe)
        runtimes = {"linux-x86_64": (None, current_dir, readers)}
        with contextlib.ExitStack() as running:
            current_target = None

            def use(target):
                """The full gate runs one guest at a time, including when the second choice is this computer."""
                nonlocal current_target
                if not managed or current_target == target:
                    return
                running.close()
                if target in platforms:
                    running.enter_context(target_session(target, config[target]))
                    platforms[target].connect()
                    running.callback(platforms[target].disconnect)
                    if config[target]["backend"] == "wine":
                        running.enter_context(wine_session(config[target]))
                current_target = target

            if not managed:
                running.enter_context(wine_session(config["windows-x64"]))
            capture_failures = []
            for target in TARGETS:
                use(target)
                try:
                    runtimes[target] = run_target(platforms[target], args.tag, dest / asset_name(args.tag, target),
                                                  args.archive.resolve(), releases, work, args.assets_from, args.discs,
                                                  replace_draft=draft is not None and args.tag not in published)
                except cs.CorpusError as error:
                    capture_failures.append(target)
                    print(f"FAIL  {target}: {error}", flush=True)
            failures = [f"could not capture the complete corpus on {', '.join(capture_failures)}"] if capture_failures else []
            card_results = {}
            batches = [{t: runtime} for t, runtime in runtimes.items()] if managed else [runtimes]
            for batch in batches:
                use(next(iter(batch)))
                try:
                    card_results.update(replay_memory_cards(batch, config["memory_cards"], work, args.discs))
                except cs.CorpusError as error:
                    failures.append(str(error))
            try:
                results = replay_matrix(args.tag, runtimes, work, args.discs, use=use if managed else None)
            except cs.CorpusError as error:
                failures.append(str(error))
            if failures:
                raise cs.CorpusError("; ".join(failures))
        for target in TARGETS:
            _, corpus, _ = runtimes[target]
            manifest = cs.read_manifest(corpus)
            manifest["matrix"] = results
            manifest["memory_cards"] = card_results
            retained = corpus.parent / args.tag
            if corpus == retained:
                cs.write_json(retained / "manifest.json", manifest)
            else:
                file_corpus(corpus, retained, manifest)
    except Exception:
        print(f"state-platform: failed run files retained in {work}", file=sys.stderr)
        raise
    shutil.rmtree(work)
    print(f"state-platform: {args.tag} all runtime platforms passed")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("tag")
    ap.add_argument("--runners", type=Path)
    ap.add_argument("--linux-corpora", type=Path, default=cs.CORPORA)
    ap.add_argument("--archive", type=Path, default=cs.CORPORA / ".platforms")
    ap.add_argument("--work", type=Path, default=SCRATCH)
    ap.add_argument("--discs", type=Path)
    ap.add_argument("--assets-from", type=Path, help="test against a local mirror of the release assets")
    ap.add_argument("--draft-assets", type=Path, help="expected digests for the release draft's uploaded assets")
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--sample", action="store_true", help="sampled cross-platform gate (~370 loads; default)")
    mode.add_argument("--full", action="store_true", help="full cartesian cross-platform matrix")
    ap.add_argument("--wait", metavar="NAME=FILE", type=wait_option, action="append", default=[],
                    help="run beside another check: this place's guests (its name in the runners file), or for `linux` the loads "
                         "that need the Linux corpus, start once FILE says ok; any other word in it fails this gate")
    ap.add_argument("--plan", action="store_true", help="print the planned sampled schedule and exit without running")
    ap.add_argument("--background", metavar="FINGERPRINT", help="run as a user service keyed to the draft artifacts")
    ap.add_argument("--result-file", type=Path, help=argparse.SUPPRESS)
    args = ap.parse_args()
    try:
        if not cs.TAG.fullmatch(args.tag):
            raise cs.CorpusError(f"invalid release tag: {args.tag}")
        if args.full and args.wait:
            raise cs.CorpusError("--wait goes with the sampled gate only")
        if args.plan:
            result = print_plan(args)
        elif args.runners is None:
            raise cs.CorpusError("--runners is required unless --plan is set")
        elif args.background is not None:
            result = background(args)
        else:
            args.work.mkdir(parents=True, exist_ok=True)
            with (args.work / "runner.lock").open("a") as lock:
                fcntl.flock(lock, fcntl.LOCK_EX)
                result = gate(args)
    except (cs.CorpusError, OSError, ValueError, KeyError, StopIteration, subprocess.SubprocessError,
            zipfile.BadZipFile) as error:
        print(f"state-platform: FAIL: {error}", file=sys.stderr)
        result = os.EX_TEMPFAIL if isinstance(error, InterruptedWait) else 1
    if args.result_file is not None:
        cs.write_json(args.result_file, {"exit": result})
    return result


if __name__ == "__main__":
    sys.exit(main())
