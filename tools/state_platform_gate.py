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
"""
from __future__ import annotations

import argparse
import concurrent.futures
import fcntl
import functools
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile
from dataclasses import replace
from pathlib import Path

import state_compat as compat
import state_corpus as cs
from state_runtime import Android, FreeBSD, Windows, external_runner, wine_runner, wine_session

ABIS = {"android-arm64": "arm64-v8a", "android-x86_64": "x86_64"}
TARGETS = ("windows-x64", "freebsd-amd64", *ABIS)
SCRATCH = Path("/mnt/Games/scratch/xg-platform-gate")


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
    def __init__(self, target: str, config: dict, work: Path):
        self.target, self.config, self.work = target, config, work
        self.backend = config["backend"]
        if self.backend == "adb" and target in ABIS:
            self.android = Android(config, ABIS[target])
        elif self.backend == "ssh-freebsd" and target == "freebsd-amd64":
            self.freebsd = FreeBSD(config)
        elif self.backend == "ssh-windows" and target == "windows-x64":
            self.windows = Windows(config)
        elif (self.backend == "wine" and target == "windows-x64") or self.backend == "command":
            if not config.get("command") or not shutil.which(config["command"][0]):
                raise cs.CorpusError(f"{target}: runtime command is unavailable")
        else:
            raise cs.CorpusError(f"{target}: unsupported runtime backend {self.backend}")
        self.relocation_preload = relocation_preload(config, target)
        self.jobs = 1 if self.backend in ("adb", "ssh-freebsd", "ssh-windows") else int(config.get("jobs", 1))
        self.extracted: dict[str, list[cs.Build]] = {}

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

    def build(self, tag: str, artifact: Path, digest: str, region: str, engine: str,
              exe: Path, schema: Path, both: bool = False) -> cs.Build:
        if cs.schema_version(schema) != region or cs.portable_off(exe):
            raise cs.CorpusError(f"{artifact.name}: {region}-{engine} has no portable state schema")
        if self.backend == "adb":
            runner = functools.partial(self.android.play, artifact, region, engine)
        elif self.backend == "ssh-freebsd":
            runner = functools.partial(self.freebsd.play, exe, schema)
        elif self.backend == "ssh-windows":
            runner = functools.partial(self.windows.play, artifact, digest, exe)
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


def validate_corpus(corpus: Path, target: str, cases: list[str], *, historical_release: str | None = None):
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
    expected = {f"{c}/{case.id}" for c in configs for case in cs.find_cases(cases, c.split("-")[0])}
    recorded = [r["id"] for r in manifest["cases"]]
    if (set(manifest["configs"]) != configs or manifest.get("failed") or set(recorded) != expected
            or len(recorded) != len(expected)):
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
               *, replace_draft: bool = False):
    target = platform.target
    history = archive / target
    history.mkdir(parents=True, exist_ok=True)
    for old, linux_m in releases:
        dest = history / old
        cases = sorted({rec["case"] for rec in linux_m["cases"]})
        if (dest / "manifest.json").is_file():
            validate_corpus(dest, target, cases, historical_release=old)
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
            _, m = capture(platform, old, old_assets / name, corpus, cases, discs)
            file_corpus(corpus, dest, m)

    digest = check_asset(artifact)
    retained = history / tag
    corpus = history / f".candidate-{tag}-{digest}"
    if retained.exists():
        m = validate_corpus(retained, target, [])
        if {c["executable"]["sha256"] for c in m["configs"].values()} == {digest}:
            corpus = retained
        elif not replace_draft:
            raise cs.CorpusError(f"{retained}: archived artifact differs from the supplied release")
    if (corpus / "manifest.json").is_file():
        m = validate_corpus(corpus, target, [])
        builds = platform.builds(tag, artifact, digest)
        if any(m["configs"][b.config]["executable"]["sha256"] != digest for b in builds):
            raise cs.CorpusError(f"{corpus}: draft artifact changed")
    else:
        builds, m = capture(platform, tag, artifact, corpus, [], discs)
        if not (corpus / "manifest.json").is_file():
            cs.write_json(corpus / "manifest.json", m)
    return platform, corpus, {b.config: b for b in builds}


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


def replay_matrix(tag: str, runtimes: dict, work: Path, discs: Path | None):
    # Compare every pair that shares a region and engine. Each historical
    # corpus has the platform's own slot, schema and continuation logs.
    totals = {}
    failures = []
    for reader, (platform, candidate, readers) in runtimes.items():
        jobs = platform.jobs if platform else cs.default_jobs()
        for writer, (source, corpus, _) in runtimes.items():
            if source is None and platform is None:
                continue  # Linux already passed the upstream gate.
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
                result = compat.run(history, new_corpus=candidate, new_builds=readers, new_release=tag,
                                    work=at / "history", reader_for=source.reader if source else None,
                                    discs=discs, jobs=min(jobs, source.jobs) if source else jobs)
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


def replay_memory_cards(runtimes: dict, fixtures: dict, work: Path, discs: Path | None):
    counts = {}
    failures = []
    for target, (_, _, builds) in runtimes.items():
        for cfg, b in builds.items():
            fixture = fixtures[b.region]
            image = Path(fixture["image"]).expanduser().resolve()
            pad = Path(fixture["pad"]).expanduser().resolve()
            if image.stat().st_size != 128 * 1024 or int(fixture["field"]) == 490:
                raise cs.CorpusError(f"{image}: need a raw card that continues past the title screen")
            out = work / "cards" / target / cfg
            cards = out / "cards"
            cards.mkdir(parents=True, exist_ok=True)
            card = cards / "card1.mcd"
            shutil.copy2(image, card)
            env = {"XG_STATE_DIR": str(out / "states"), "XG_PAD_SCRIPT": str(pad),
                   "XG_INVARIANT_LOG": "invariants.log", "XG_SWEEP_LOG": "sweep.log",
                   "XG_DISC2": str(cs.disc_path(b.region, "2", discs))}
            end, expected = int(fixture["quit_at"]), int(fixture["field"])
            field = re.compile(rf"^F \d+ \d+ {expected}\s")
            problem = None
            try:
                code = b.play(out, cs.disc_path(b.region, "1", discs), end, env)
                if code:
                    problem = f"memory card did not resume the fixture intact (exit {code})"
                elif not any(field.match(row) for row in cs.log_rows(out / "sweep.log", 0, end)):
                    problem = f"memory card did not reach field {expected}"
                elif cs.sha256(card) != cs.sha256(image):
                    problem = "memory card changed during replay"
            except (cs.CorpusError, OSError, subprocess.SubprocessError) as error:
                problem = str(error) or type(error).__name__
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
    folder = (args.work / "jobs" / args.tag / args.background).resolve()
    folder.mkdir(parents=True, exist_ok=True)
    receipt, log = folder / "result.json", folder / "gate.log"
    unit = f"xg-platform-gate-{args.tag}-{args.background[:16]}"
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
                    ("DISPLAY", "WAYLAND_DISPLAY", "XDG_RUNTIME_DIR", "SSH_AUTH_SOCK", "PATH") if key in os.environ]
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


def read_runners(path: Path) -> dict:
    # The runner constructors can contact their guests immediately. Check all targets first.
    config = read_config(path)
    for target in TARGETS:
        if target not in config:
            raise cs.CorpusError(f"{path}: missing runtime configuration for {target} (expected an object)")
        runner = config[target]
        where = f"{path}: {target}"
        check_fields(where, runner, backend=str)
        backend = runner["backend"]
        if backend == "adb" and target in ABIS:
            check_fields(where, runner, serial=str)
            if "adb" in runner:
                check_fields(where, runner, adb=str)
            if "timeout" in runner:
                check_fields(where, runner, timeout=int)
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
        relocation_preload(runner, where)
    if (all(config[t]["backend"] == "adb" for t in ABIS)
            and len({config[t]["serial"] for t in ABIS}) != len(ABIS)):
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


def gate(args) -> int:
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
    current = cs.read_manifest(linux / args.tag)
    if not current["canonical"] or not (current.get("gate") or {}).get("passed"):
        raise cs.CorpusError(f"{args.tag}: its Linux release gate must pass first")
    if draft is not None:
        check_draft_asset(draft, current["source"]["tarball"], current["source"]["sha256"], args.draft_assets)
    published = cs.ReleaseCache().published_tags() if args.assets_from is None else {
        p.name for p in args.assets_from.iterdir() if p.is_dir()}
    cs.require_release_history(linux, before=args.tag, published=published)
    releases = [(m["release"], m) for _, m in cs.corpora(linux)
                if m["release"] in published and m["order"] < cs.release_order(args.tag)]
    work = Path(tempfile.mkdtemp(prefix=f"{args.tag}-", dir=args.work))
    try:
        platforms = {target: Platform(target, config[target], work / target) for target in TARGETS}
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
            exe = cache.executable(args.tag, info["executable"], linux / args.tag)
            # A position-independent release (every Linux one, xg-89ft.12) wrote its corpus at a random address:
            # its build id holds that load bias, and the corpus records the executable's image id beside it.
            if cs.image_id(exe) != info.get("image_id", info["build"]):
                raise cs.CorpusError(f"{args.tag}: wrong Linux executable for {key}")
            readers[key] = cs.record_build(info, exe)
        runtimes = {"linux-x86_64": (None, linux / args.tag, readers)}
        with wine_session(config["windows-x64"]):
            capture_failures = []
            for target in TARGETS:
                try:
                    runtimes[target] = run_target(platforms[target], args.tag, dest / asset_name(args.tag, target),
                                                  args.archive.resolve(), releases, work, args.assets_from, args.discs,
                                                  replace_draft=draft is not None and args.tag not in published)
                except cs.CorpusError as error:
                    capture_failures.append(target)
                    print(f"FAIL  {target}: {error}", flush=True)
            failures = [f"could not capture the complete corpus on {', '.join(capture_failures)}"] if capture_failures else []
            try:
                card_results = replay_memory_cards(runtimes, config["memory_cards"], work, args.discs)
            except cs.CorpusError as error:
                failures.append(str(error))
            try:
                results = replay_matrix(args.tag, runtimes, work, args.discs)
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
    ap.add_argument("--runners", required=True, type=Path)
    ap.add_argument("--linux-corpora", type=Path, default=cs.CORPORA)
    ap.add_argument("--archive", type=Path, default=cs.CORPORA / ".platforms")
    ap.add_argument("--work", type=Path, default=SCRATCH)
    ap.add_argument("--discs", type=Path)
    ap.add_argument("--assets-from", type=Path, help="test against a local mirror of the release assets")
    ap.add_argument("--draft-assets", type=Path, help="expected digests for the release draft's uploaded assets")
    ap.add_argument("--background", metavar="FINGERPRINT", help="run as a user service keyed to the draft artifacts")
    ap.add_argument("--result-file", type=Path, help=argparse.SUPPRESS)
    args = ap.parse_args()
    try:
        if not cs.TAG.fullmatch(args.tag):
            raise cs.CorpusError(f"invalid release tag: {args.tag}")
        if args.background is not None:
            result = background(args)
        else:
            args.work.mkdir(parents=True, exist_ok=True)
            with (args.work / "runner.lock").open("a") as lock:
                fcntl.flock(lock, fcntl.LOCK_EX)
                result = gate(args)
    except (cs.CorpusError, OSError, ValueError, KeyError, StopIteration, subprocess.SubprocessError,
            zipfile.BadZipFile) as error:
        print(f"state-platform: FAIL: {error}", file=sys.stderr)
        result = 1
    if args.result_file is not None:
        cs.write_json(args.result_file, {"exit": result})
    return result


if __name__ == "__main__":
    sys.exit(main())
