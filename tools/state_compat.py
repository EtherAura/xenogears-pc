#!/usr/bin/env python3
"""The state-compat gate (xg-htn.60.5; docs/CANONICAL_STATES.md 9.3, 17): save states load both ways between
releases. For the new build (a development build, or a release about to be published) and every earlier
canonical release E:

  forward   each state of E's corpus loads in the new build;
  backward  each state of the new build's corpus loads in E's executable, taken from the tarballs retained
            by E's corpus or the older published US tarball. The tarballs are checked against the corpus
            manifest's SHA-256 and unpacked into the cache.

Before sampling, the gate checks for growth of any heap type against the last release of that region and
engine. A new size needs review even if none of the recorded cases holds the type.

In both directions, a load is held to tools/state_corpus.py check_load: no refusal, no crash, and the invariant and
sweep logs of the 600 vblanks after the load equal the writer's own continuation, line for line.

    tools/state_compat.py --new BUILD [--new BUILD ...] [--corpora DIR]     a development build (the gate)
    tools/state_compat.py --release TAG [--corpora DIR]                     a release whose corpus is filed
    tools/state_compat.py --new BUILD --history latest                     replay the newest release both ways
    tools/state_compat.py ... [--new-corpus DIR] [--sample N] [--full K] [--max-older M] [--backward-recent B]
                              [--forward-only | --backward-only] [--jobs N]
    tools/state_compat.py --new BUILD --sample N --full K --rotate NIGHTS [--max-sampled M]
                                                                            every case, over that many nights
    tools/state_compat.py --aslr --new BUILD ...                              the new build at random addresses

BUILD as state_corpus.py takes it (a build folder, an install, an unpacked release): one configuration
(region and engine) for an executable of one engine, two for an executable with both engines. Such an
executable is run with XG_ENGINE naming the configuration's engine, on the new side and for every earlier
release whose corpus manifest says its executable holds both (state_corpus.py record_build); an executable
of one engine is run as it is. The new build's corpus is made in --work unless --new-corpus names one. The
canonical releases: every corpus under --corpora (work/state-corpus) whose manifest says "canonical": true
(state_corpus.py release writes it), earlier than the new one (a development build comes after them all).
With none the gate passes, saying so: the releases before the first canonical one wrote no portable slots
and are never in the set.

Development can select --history latest (newest recorded canonical tag) or representative (first and newest).
Both require the known release manifests and check the selected archives and both replay directions.

--rotate N is for a run each night whose time must not grow by a whole release with every release: beside the
releases --full names, those of one of N parts get every case, the next part the next night, and the others are
sampled. A release's part comes from its own tag (rotation_part), so any N nights in a row load every case of
every release that was there throughout, whatever is filed meanwhile. K/N names the part, for a second look at a
night's run. Backward loads go where --backward-recent says: only its -1 covers that direction too.

--max-sampled M bounds the sampled releases of such a night, which are otherwise one more with every release: at
most M of them are loaded, others the next night (sampling_order), and the rest not at all that night. The releases
that get every case stay the same, so any N nights in a row still load every case of every release. The releases
--backward-recent asks for are never left out: those that would be sampled come first and count in M, which has to
be more than they are. The choice is the date's: a second run on a night, or K/N for the latest night of that part,
samples the same releases while the same ones are filed. For each release to have its turn, what is left of M
beside those has to be at least twice the releases filed in a day.

--aslr (xg-89ft.12): the new builds are position-independent (XG_PIE, as every Linux release is) and run where
the system's address randomisation puts them, as players run them: each of their runs (the new corpus' writers,
its self-checks and the forward loads) reads its load bias from the game's log, and the gate fails unless every
one ran away from its link address and no two at the same place. The new corpus then records each case's image
(state_corpus.py make_case records it for every writer away from its link address, a nonzero load bias in the
slot's header, as for every run through a runner), since a randomised writer's build id holds its load bias. An
earlier corpus written that way without the record is read by the image its schemas name.

A configuration only one side has (the new build is US only, or a release's JP executables were not kept)
is listed as not covered. Prints one line per load and one summary line starting "state-compat:"; exit 0
when every load passed (or there was nothing to load), 1 otherwise.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import datetime
import json
import re
import shutil
import sys
import threading
import time
import zlib
from collections.abc import Callable, Collection
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import state_corpus as cs  # noqa: E402
import statecanon as cn  # noqa: E402
import statecheck as sc  # noqa: E402

SUPPORTED_LOGS = ("invariants", "sweep")


@dataclass
class Result:
    root: Path
    earlier: list[str] = field(default_factory=list)
    loads: list[dict] = field(default_factory=list)
    uncovered: list[str] = field(default_factory=list)
    left_out: list[str] = field(default_factory=list)  # cases their own build does not repeat
    sampled: str = ""  # the releases of which only some cases were loaded, when there are any
    errors: list[str] = field(default_factory=list)
    vacuous: str = ""
    seconds: float = 0.0

    @property
    def passed(self) -> bool:
        return not self.errors and all(x["ok"] for x in self.loads)

    def line(self) -> str:
        if self.vacuous:
            return f"state-compat: vacuous pass: {self.vacuous}"
        n = {d: [x for x in self.loads if x["direction"] == d] for d in ("forward", "backward")}
        bad = [x for x in self.loads if not x["ok"]]
        head = (f"state-compat: {len(self.earlier)} earlier canonical release{'s' if len(self.earlier) != 1 else ''} "
                f"({', '.join(self.earlier)}): {len(n['forward'])} forward and {len(n['backward'])} backward loads"
                + (f" ({self.sampled})" if self.sampled else ""))
        if self.errors:
            return f"{head}; FAILED: {'; '.join(self.errors)[:300]}"
        n = len(self.left_out)
        left = (f"; {n} case{'s' if n != 1 else ''} left out (not repeated by {'their' if n != 1 else 'its'} own "
                "build)" if n else "")
        if bad:
            return f"{head}; {len(bad)} FAILED (first: {bad[0]['what']}: {bad[0]['problems'][0][:160]}){left}"
        return f"{head}, all pass ({self.seconds:.0f} s){left}"

    def summary(self) -> dict:
        return {"passed": self.passed, "line": self.line(), "earlier": self.earlier, "loads": len(self.loads),
                "failed": [x["what"] for x in self.loads if not x["ok"]], "uncovered": self.uncovered,
                "left_out": self.left_out, "sampled": self.sampled,
                "errors": self.errors, "seconds": round(self.seconds, 1)}


class Randomised:
    """--aslr: the new builds' runs, each at the load bias its log names (statecheck.LOAD_BIAS)."""

    def __init__(self):
        self.biases: list[int] = []
        self.silent = 0  # runs whose log names no load bias
        self.lock = threading.Lock()

    def runner(self, build: cs.Build) -> Callable[[Path, Path, int, dict], int]:
        """A Build runner: the game run as state_corpus runs it (no XG_* of this process's environment, so no
        XG_FIXED_ADDRESSES), its load bias noted."""
        def run(out: Path, image: Path, quit_at: int, env: dict) -> int:
            code = cs.run_game(build.exe, out, image, quit_at, env)
            log = (out / "port.log").read_text(errors="replace") if (out / "port.log").exists() else ""
            m = sc.LOAD_BIAS.search(log)
            with self.lock:
                if m:
                    self.biases.append(int(m.group(2), 16))
                else:
                    self.silent += 1
            return code
        return run

    def problems(self) -> list[str]:
        out = []
        if not self.biases:
            return ["--aslr: no run of the new builds named its load bias (no state schema read)"]
        if self.silent:
            out.append(f"--aslr: {self.silent} run{'s' if self.silent != 1 else ''} of the new builds "
                       "did not report a load bias")
        at_link = self.biases.count(0)
        if at_link:
            out.append(f"--aslr: {at_link} run{'s' if at_link != 1 else ''} of the new builds at the link address "
                       "(not position-independent, or not randomised)")
        twice = len(self.biases) - len(set(self.biases))
        if twice:
            out.append(f"--aslr: {twice} run{'s' if twice != 1 else ''} of the new builds at an address another "
                       "run had: randomisation is off")
        return out

    def line(self) -> str:
        b = self.biases
        return (f"aslr: {len(b)} runs of the new builds at {len(set(b))} load biases"
                + (f" ({min(b):#x} to {max(b):#x})" if b else "")
                + (f"; {self.silent} without a schema line" if self.silent else ""))


def writer_image(corpus: Path, manifest: dict, config: str) -> str:
    """The image that wrote a configuration of a corpus: its record (image_id), else the image its cases'
    schemas were read from, else its build id. A position-independent writer at a random address has a build id
    of that address alone, which only the first two name."""
    info = manifest["configs"][config]
    if info.get("image_id"):
        return info["image_id"]
    for r in manifest["cases"]:
        schema = corpus / config / "schemas" / f"{r['schema']}.xgschema"
        if r["config"] == config and schema.is_file():
            image = sc.schema_image_id(schema)
            if image:
                return image
    return info["build"]


def heap_type_name(name: str) -> str:
    """Normalise a heap_types entry or --allow-heap-growth name to match DWARF and PC_STATE_TYPE_WAS."""
    return re.sub(r"\s+", "", name).removesuffix("[1]").removeprefix("struct").removeprefix("union")


def heap_info(path: Path) -> tuple[dict[str, int], dict | None]:
    """Heap allocations named by the game (base type name -> size) and schema rules."""
    try:
        schema = json.loads(sc.schema_text(path.read_bytes()))
        sizes: dict[str, int] = {}
        for entry in schema["heap_types"].values():
            if isinstance(entry.get("spec"), dict):
                name = heap_type_name(entry["name"])
                size = schema["types"][entry["spec"]["tid"]]["size"]
                sizes[name] = max(sizes.get(name, 0), size)
        return sizes, schema.get("rules")
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as error:
        raise cs.CorpusError(f"{path}: cannot compare heap types: {error}") from error


def heap_sizes(path: Path) -> dict[str, int]:
    """Heap allocations named by the game, including types missing from all sampled scenes."""
    return heap_info(path)[0]


def heap_growth(earlier: list, builds: dict[str, cs.Build], allow: Collection[str] = ()) -> list[str]:
    """Compare each engine and region to its latest release before sampling, even for a forward-only run."""
    allowed = {heap_type_name(name) for name in allow}
    problems = []
    for config, build in builds.items():
        found = None
        for corpus, manifest in reversed(earlier):
            schemas = {r["schema"] for r in manifest["cases"] if r["config"] == config}
            if schemas:
                found = (corpus, manifest, schemas)
                break
        if found is None:
            continue
        corpus, manifest, schemas = found
        candidate = build.schema or cs.executable_schema(
            build.exe, build.engine if build.both else None, build.both_releases and build.region == "jp")
        if candidate is None:
            problems.append(f"{config}: no schema for the new build ({build.exe}); "
                            f"cannot check heap types against {manifest['release']}")
            continue
        current, cur_rules = heap_info(candidate)
        for name in sorted(schemas):
            old, old_rules = heap_info(corpus / config / "schemas" / f"{name}.xgschema")
            rules = cn.Rules(old_rules, cur_rules)
            for old_kind in sorted(old):
                cur_kind = rules.type_name(old_kind)
                if cur_kind is not None:
                    cur_kind = heap_type_name(cur_kind)
                if cur_kind is None or cur_kind not in current:
                    continue
                if current[cur_kind] > old[old_kind] and not ({old_kind, cur_kind} & allowed):
                    label = cur_kind if cur_kind == old_kind else f"{old_kind} (now {cur_kind})"
                    problems.append(f"{config}: heap type {label} grew from {old[old_kind]} bytes "
                                    f"in {manifest['release']} to {current[cur_kind]}. Check saves both ways.")
    return problems


def spread(items: list, n: int) -> list:
    """n items spread evenly over the list, its first and last kept (all of it when n is 0 or covers it)."""
    if n <= 0 or n >= len(items):
        return list(items)
    if n == 1:
        return [items[0]]
    return [items[round(i * (len(items) - 1) / (n - 1))] for i in range(n)]


def rotation_part(release: str, parts: int) -> int:
    """The part (1 to parts) of a rotation that a release is in, by its tag alone: no other release, filed or
    removed, moves it. Consecutive days (or counters) are in consecutive parts, so that a release a day fills
    the parts evenly; a name that is no tag (a local stand-in) has the part of its checksum."""
    stand_in, year, month, day, number = cs.release_order(release)
    if stand_in:
        return zlib.crc32(release.encode()) % parts + 1
    return (datetime.date(year, month, 1).toordinal() + day + int(number or 0)) % parts + 1


def night_number(now: datetime.datetime | None = None) -> int:
    """Tonight's number, one more each night. A night is from noon to noon, so that a run starting before midnight
    one night and after it the next neither skips a number nor has one twice."""
    return ((now or datetime.datetime.now()) - datetime.timedelta(hours=12)).toordinal()


def night_part(parts: int, now: datetime.datetime | None = None) -> int:
    """Tonight's part of a rotation: each in its turn, one a night (night_number)."""
    return night_number(now) % parts + 1


def part_night(part: int, parts: int, now: datetime.datetime | None = None) -> int:
    """The number of the latest night whose part this was: tonight's own when it is tonight's part."""
    tonight = night_number(now)
    return tonight - (tonight - (part - 1)) % parts


def sampling_order(older: dict[int, str], cap: int, part: int, parts: int, night: int) -> list[int]:
    """The keys of older (its releases, earliest first) that are not in the night's part, in the order in which
    the night samples them: the first cap are its turn. First comes the part half a rotation away, so that a
    release is sampled midway between its nights in full, then the parts after that one.

    A part of more than cap releases takes its turns in blocks of cap, another block each time the part comes
    first. The turns are counted in a power of two, and one past the last block is a block of the lower half
    again: a release filed at the end moves no block, and (unlike with a remainder by the number of blocks, which
    changes as releases are filed) none is passed over for good, provided that cap is at least twice the releases
    filed in a night. With a smaller one the turns can fall behind the releases filed."""
    order = []
    for step in range(parts):
        away = (parts // 2 + step) % parts
        if away == 0:
            continue  # the night's own part, in full
        group = [k for k, release in older.items() if rotation_part(release, parts) == (part - 1 + away) % parts + 1]
        blocks = -(-len(group) // cap)
        turns = 1
        while turns < blocks:
            turns *= 2
        turn = night // parts % turns  # the part comes first once in parts nights
        if turn >= blocks:
            turn -= turns // 2
        order += group[turn * cap:] + group[:turn * cap]
    return order


def asked_beyond_full(backward_recent: int, full: int) -> int:
    """How many of the newest releases backward_recent asks for beside the most recent ones that full names."""
    return max(0, backward_recent - max(0, full))


def matches(rec: dict, only: list[str]) -> bool:
    return not only or rec["case"] in only or rec["id"] in only


def sampled_cases(records: list[dict], n: int) -> list[dict]:
    """Include widescreen coverage even when the ordinary cases are sampled."""
    sampled = {r["id"] for r in spread(records, n)}
    return [r for r in records if r["id"] in sampled or r["case"] == cs.WIDE_FIELD_CASE]


def run(corpora_root: Path, new_corpus: Path | None = None, new_builds: dict | None = None,
        new_release: str | None = None, cache: cs.ReleaseCache | None = None, jobs: int = 4,
        discs: Path | None = None, work: Path | None = None, sample: int = 0, only: list[str] | None = None,
        directions: tuple = ("forward", "backward"), tolerate: int = 0, logs: tuple = SUPPORTED_LOGS,
        keep: bool = False, quiet: bool = False, out=sys.stdout, full: int = -1,
        reader_for: Callable[[str, dict, Path], cs.Build] | None = None, *, history: str = "all",
        max_older: int = 0, backward_recent: int = -1, rotate: tuple[int, int] | None = None,
        max_sampled: int = 0, now: datetime.datetime | None = None,
        published: set[str] | None = None, allow_heap_growth: Collection[str] = ()) -> Result:
    """The gate. new_builds: configuration -> state_corpus.Build of the new side; new_corpus: its corpus (made
    in work when None and the backward direction is asked). sample: cases per release, configuration and
    direction (0: all); with full >= 0 only the releases between the first canonical one and the full most
    recent are sampled, those get every case. max_older: at most M evenly spaced releases between the anchors
    (0: every earlier release). backward_recent: backward loads only into the B newest releases (-1: every
    checked release, 0: none). history: development-only release selection. rotate (part, parts): the releases
    of that part (rotation_part) get every case too, beside those of full; it takes a sample for the others, and
    leaves none out, so no max_older. max_sampled: with rotate, at most M of those others are sampled, the ones
    backward_recent asks for first and then by turns (sampling_order), and the rest not loaded (0: every one is
    sampled). now: the time that says which night it is, for max_sampled (the clock's when None). published:
    only these releases count (a withdrawn one can still have its corpus)."""
    t0 = time.monotonic()
    result = Result(corpora_root)
    scoped = history != "all"
    cache = cache or cs.ReleaseCache()
    only = only or []
    new_builds = dict(new_builds or {})
    work = (work or Path("/mnt/Games/scratch/xg-state-compat")).absolute()
    say_lock = threading.Lock()

    def say(text: str) -> None:
        if not quiet:
            with say_lock:
                print(text, file=out, flush=True)

    try:
        if max_older < 0 or backward_recent < -1:
            raise cs.CorpusError("max_older must be 0 or more and backward_recent -1 or more")
        if rotate is not None and (not 1 <= rotate[0] <= rotate[1] or sample < 1 or max_older > 0 or scoped):
            raise cs.CorpusError("rotate must be a part from 1 to its parts, with a sample, no max_older and the "
                                 "whole history")
        if max_sampled < 0 or (max_sampled > 0 and rotate is None):
            raise cs.CorpusError("max_sampled must be 0 or more, and more than 0 only with rotate")
        if 0 < max_sampled <= asked_beyond_full(backward_recent if "backward" in directions else 0, full):
            raise cs.CorpusError("max_sampled must be more than the releases backward_recent asks for beside those "
                                 "of full")
        everything = [(d, m) for d, m in cs.corpora(corpora_root) if published is None or m["release"] in published]
        if scoped:
            if (history not in ("latest", "representative") or new_release or set(directions) != {"forward", "backward"}
                    or max_older > 0 or backward_recent >= 0):
                raise cs.CorpusError("scoped history requires development builds and both replay directions")
            first = cs.release_order(cs.FIRST_CANONICAL_RELEASE)
            canonical = [(d, m) for d, m in everything if cs.TAG.fullmatch(m["release"])
                         and cs.release_order(m["release"]) >= first]
            canonical.sort(key=lambda entry: cs.release_order(entry[1]["release"]))
            if len({m["release"] for _, m in canonical}) != len(canonical):
                raise cs.CorpusError(f"{corpora_root}: duplicate canonical release tags")
            earlier = canonical[-1:]
            if history == "representative" and len(canonical) > 1:
                earlier.insert(0, canonical[0])
            cs.require_release_history(corpora_root, file_tags={m["release"] for _, m in earlier})
        elif new_release:
            order = cs.release_order(new_release)
            if new_corpus is not None and (new_corpus / "manifest.json").is_file():
                manifest = cs.read_manifest(new_corpus)
                if not cs.TAG.fullmatch(new_release):
                    order = manifest["order"]  # a stand-in sorts by the time its corpus was made
                elif manifest["release"] != new_release:
                    raise cs.CorpusError(f"expected {new_release}, found {manifest['release']} in {new_corpus}")
            earlier = [(d, m) for d, m in everything if m["release"] != new_release and m["order"] < order]
        else:
            earlier = everything
    except cs.CorpusError as error:
        result.errors.append(str(error))
        return result
    if not earlier:
        result.vacuous = (f"no canonical release in {corpora_root} yet" if not everything else
                          f"no canonical release before {new_release} in {corpora_root}")
        result.seconds = time.monotonic() - t0
        return result

    try:
        result.errors.extend(heap_growth(earlier, new_builds, allow=allow_heap_growth))
    except cs.CorpusError as error:
        result.errors.append(str(error))

    total_earlier = len(earlier)
    if scoped:
        full_idx = {i for i, (_, m) in enumerate(earlier)
                    if full >= 0 and (m["release"] == cs.FIRST_CANONICAL_RELEASE or i >= total_earlier - full)}
    elif full >= 0:
        full_idx = {0} | set(range(max(0, total_earlier - full), total_earlier))
    else:
        full_idx = set()
    want_backward = "backward" in directions and backward_recent != 0
    recent_backward = (set(range(max(0, total_earlier - backward_recent), total_earlier))
                       if want_backward and backward_recent > 0 else set())
    if rotate is not None:
        part, of_parts = rotate
        always = full_idx | recent_backward  # checked every night
        full_idx |= {i for i, (_, m) in enumerate(earlier) if rotation_part(m["release"], of_parts) == part}
    if max_sampled > 0:
        older = {i: m["release"] for i, (_, m) in enumerate(earlier) if i not in always}
        by_turns = sampling_order(older, max_sampled - asked_beyond_full(len(recent_backward), full), part, of_parts,
                                  part_night(part, of_parts, now))
        keep_idx = full_idx | always | set(by_turns[:max_sampled - len(always - full_idx)])
        omitted_middle = 0
    elif max_older > 0:
        anchor_idx = (full_idx if full >= 0 else {0}) | recent_backward
        middle_idx = [i for i in range(total_earlier) if i not in anchor_idx]
        chosen_middle = set(spread(middle_idx, max_older))
        keep_idx = anchor_idx | chosen_middle
        omitted_middle = len(middle_idx) - len(chosen_middle)
    else:
        keep_idx = set(range(total_earlier))
        omitted_middle = 0
    checked = [(i, d, m) for i, (d, m) in enumerate(earlier) if i in keep_idx]
    if want_backward and backward_recent > 0:
        backward_idx = recent_backward & keep_idx
    elif want_backward:
        backward_idx = set(keep_idx)
    else:
        backward_idx = set()
    result.earlier = [m["release"] for _, _, m in checked]

    configs_earlier = {c for _, _, m in checked for c in m["configs"]}
    for c in sorted(configs_earlier - set(new_builds)):
        result.uncovered.append(f"{c}: no new build of it (forward and backward not run)")
    new_m = None
    made_here = False
    wanted = {c: b for c, b in new_builds.items() if c in configs_earlier}
    if want_backward:
        ids = sorted({c.id for c in cs.all_cases() if c.id in only or any(o.endswith("/" + c.id) for o in only)})
        if scoped and (not wanted or (only and not ids)):
            result.errors.append("scoped history requires a shared build configuration and at least one known case")
            return result
        if new_corpus is None and wanted:
            new_corpus = work / "new-corpus"
            made_here = True
            say(f"making the new build's corpus ({', '.join(wanted)}) in {new_corpus}")
            try:
                # Verified, and the cases the new build does not repeat itself left out (listed): the gate
                # judges loads between builds, a same-build fault is statecheck's.
                cs.make_corpus(list(wanted.values()), new_corpus, new_release or "new", ids, jobs, discs,
                               verify=True, source={"kind": "builds"}, keep_going=True, replace=True, quiet=quiet)
            except cs.CorpusError as error:
                result.errors.append(f"the new build's corpus: {error}")
        if new_corpus is not None and not result.errors:
            try:
                new_m = cs.read_manifest(new_corpus)
                if scoped and not made_here:
                    problems = cs.check_corpus(new_corpus)
                    if problems:
                        raise cs.CorpusError(f"{new_corpus}: {problems[0]}")
                    for config, build in wanted.items():
                        if (config not in new_m["configs"]
                                or writer_image(new_corpus, new_m, config) != build.image_id()):
                            raise cs.CorpusError(f"{new_corpus}: {config} was not written by its candidate build")
                # A kept corpus can cover more builds and cases than make_corpus would try this time.
                for failure in new_m.get("failed", []):
                    config, _, case = failure["id"].partition("/")
                    if config in wanted and (not ids or case in ids):
                        why = failure["why"].split(": ", 1)[-1]
                        result.left_out.append(f"{failure['id']} (the new build: {why})")
            except (cs.CorpusError, OSError) as error:
                result.errors.append(str(error))
                if scoped:
                    return result

    tasks = []  # (direction, what, reader Build, corpus dir, record, work dir)
    between = []  # the releases sampled
    for i, d, m in checked:
        rel = m["release"]
        start = len(tasks)
        n = 0 if i in full_idx else sample
        if n > 0:
            between.append(rel)
        if "forward" in directions:
            for config in m["configs"]:
                if config not in new_builds:
                    continue
                recs = [r for r in m["cases"] if r["config"] == config and matches(r, only)]
                for r in sampled_cases(recs, n):
                    tasks.append(("forward", f"{rel} {r['id']} -> new", new_builds[config], d, r,
                                  work / "forward" / rel / r["id"]))
        if i in backward_idx and new_m is not None:
            for config, info in m["configs"].items():
                if config not in new_m["configs"] or (scoped and config not in wanted):
                    continue
                try:
                    if reader_for is None:
                        exe = cache.executable(rel, info["executable"], d)
                        reader = cs.record_build(info, exe)
                    else:
                        reader = reader_for(rel, info, d)
                except (cs.CorpusError, KeyError) as error:
                    result.errors.append(f"{rel} {config}: its executable: {error}")
                    continue
                expected_image = writer_image(d, m, config)
                if reader.image_id() != expected_image:
                    result.errors.append(f"{rel} {config}: {reader.exe} is not the build that wrote its corpus "
                                         f"({reader.image_id()}, the corpus says {expected_image})")
                    continue
                recs = [r for r in new_m["cases"] if r["config"] == config and matches(r, only)]
                for r in sampled_cases(recs, n):
                    tasks.append(("backward", f"new {r['id']} -> {rel}", reader, new_corpus, r,
                                  work / "backward" / rel / r["id"]))
            for config in sorted(set(new_m["configs"]) - set(m["configs"])):
                result.uncovered.append(f"{config}: {rel} has no executable of it (backward not run)")
        if scoped:
            shared = wanted.keys() & m["configs"].keys()
            if only:
                shared = {c for c in shared if any(case.id in only or f"{c}/{case.id}" in only
                                                  for case in cs.all_cases(wanted[c].region))}
            scheduled = {(task[4]["config"], task[0]) for task in tasks[start:]}
            missing = sorted(c for c in shared if any((c, d) not in scheduled for d in directions))
            if not shared or missing:
                detail = f" for {', '.join(missing)}" if missing else " for the requested cases"
                result.errors.append(f"{rel}: scoped history requires at least one case in each replay direction{detail}")

    parts = []
    if rotate is not None:  # the sampled releases are no range then: the ones in full are named
        in_full = [m["release"] for i, _, m in checked if i in full_idx]
        every = f"rotation part {part} of {of_parts}: every case of {', '.join(in_full) or 'no release'}"
        cases = f"{sample} case{'s' if sample != 1 else ''} per configuration and direction"
        if max_sampled > 0:
            unloaded = total_earlier - len(checked)
            parts += [every, f"{len(between)} other release{'s' if len(between) != 1 else ''} sampled ({cases})",
                      f"{unloaded} release{'s' if unloaded != 1 else ''} not loaded tonight"]
        else:
            parts.append(every + (f" and {cases} of the other {len(between)}" if between else ""))
    elif between:
        parts.append(f"{sample} case{'s' if sample != 1 else ''} per configuration and direction of "
                     f"{between[0]}{f' to {between[-1]}' if len(between) > 1 else ''}, every case of the "
                     f"other {len(checked) - len(between)}")
    if omitted_middle > 0:
        parts.append(f"{len(checked)} of {total_earlier} earlier releases")
    if "backward" in directions and 0 <= backward_recent < len(checked):
        parts.append("no backward loads" if backward_recent == 0 else
                     "backward for the newest" if backward_recent == 1 else
                     f"backward for the {backward_recent} newest")
    result.sampled = "; ".join(parts)

    def one(task):
        direction, what, reader, corpus, rec, wdir = task
        try:
            got = cs.check_load(reader, corpus, rec, wdir, discs, tolerate, logs, keep,
                                same_install=direction == "backward")
        except Exception as error:  # noqa: BLE001 (a load that could not be run is a failed load)
            got = cs.Loaded(False, [f"could not run: {error}"], [])
        entry = {"direction": direction, "what": what, "case": rec["id"], "ok": got.ok, "problems": got.problems,
                 "notes": got.notes, "how": got.how, "seconds": round(got.seconds, 1), "lines": list(got.lines)}
        say(f"{'PASS' if got.ok else 'FAIL'}  {direction:8}  {what}: "
            + (f"{got.how}, {'+'.join(map(str, got.lines))} lines equal" if got.ok else "; ".join(got.problems))
            + (f" [{'; '.join(got.notes)}]" if got.notes else "") + f" ({got.seconds:.1f} s)")
        return entry

    with concurrent.futures.ThreadPoolExecutor(max(1, jobs)) as pool:
        result.loads = list(pool.map(one, tasks))
    for _, d, m in checked:
        result.left_out += [f"{x['id']} ({m['release']}: {x['why'].split(': ', 1)[-1]})" for x in m.get("failed", [])]
    if scoped:
        result.errors.extend(result.left_out)
    if made_here and result.passed and not keep:
        shutil.rmtree(new_corpus, ignore_errors=True)  # (the gate's own: 100-300 MB a run)
    for u in result.uncovered:
        say(f"not covered: {u}")
    for x in result.left_out:
        say(f"left out: {x}")
    for n in cache.notes:
        say(f"note: {n}")
    result.seconds = time.monotonic() - t0
    return result


def parse_logs(value: str) -> tuple[str, ...]:
    logs = tuple(name for name in value.split(",") if name)
    if not logs:
        raise argparse.ArgumentTypeError("select at least one log")
    for name in logs:
        if name not in SUPPORTED_LOGS:
            raise argparse.ArgumentTypeError(f"unknown log {name!r} (choose from {', '.join(SUPPORTED_LOGS)})")
    return logs


def parse_rotate(value: str) -> tuple[int, int]:
    """--rotate's N (tonight's part of N) or K/N (part K) as (part, parts)."""
    m = re.fullmatch(r"(?:([0-9]{1,4})/)?([0-9]{1,4})", value)
    parts = int(m[2]) if m else 0
    if parts < 1 or (m[1] and not 1 <= int(m[1]) <= parts):
        raise argparse.ArgumentTypeError(f"{value!r} is neither a number of nights N (1 or more) nor a part K/N of "
                                         "them (K from 1 to N)")
    return (int(m[1]) if m[1] else night_part(parts)), parts


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--corpora", type=Path, default=cs.CORPORA, help="the canonical releases' corpora")
    ap.add_argument("--require-history", action="store_true",
                    help="fail if the canonical baseline or any recorded release corpus is missing or incomplete")
    ap.add_argument("--history", choices=("all", "latest", "representative"), default="all",
                    help="development release coverage: all, newest only, or first and newest (default all)")
    ap.add_argument("--new", action="append", default=[], type=Path, metavar="BUILD", help="the new build (one or more)")
    ap.add_argument("--new-corpus", type=Path,
                    help="the new build's corpus, already made (its manifest must match a calendar --release tag)")
    ap.add_argument("--release", help="the new side is this release: its corpus is CORPORA/TAG, its executables "
                    "are its manifest's")
    ap.add_argument("--work", type=Path, help="scratch for the runs (default /mnt/Games/scratch/xg-state-compat)")
    ap.add_argument("--cache", type=Path, default=cs.CACHE, help="the releases' tarballs")
    ap.add_argument("--assets-from", type=Path, help="a local stand-in of the GitHub release assets: DIR/<tag>/<asset>")
    ap.add_argument("--offline", action="store_true", help="never download: only what the cache holds")
    ap.add_argument("--jobs", type=int, default=cs.default_jobs())
    ap.add_argument("--sample", type=int, default=0, metavar="N",
                    help="N cases per release, configuration and direction, spread over the corpus (0: all)")
    ap.add_argument("--full", type=int, default=-1, metavar="K",
                    help="with --sample: the first canonical release and the K most recent get every case, only "
                         "those between are sampled")
    ap.add_argument("--rotate", type=parse_rotate, metavar="N",
                    help="with --sample: one of N parts of the releases gets every case too, another part each night "
                         "(from the date; K/N: part K), so that N nights in a row load every case; not with "
                         "--max-older")
    ap.add_argument("--max-sampled", type=int, default=0, metavar="M",
                    help="with --rotate: at most M releases are sampled in one night, others the next night, and the "
                         "rest not loaded that night; those --backward-recent asks for always are, and count in M "
                         "(0: every release that does not get every case is sampled)")
    ap.add_argument("--max-older", type=int, default=0, metavar="M",
                    help="at most M evenly spaced releases between the first canonical release and the --full most "
                         "recent (0: every earlier release)")
    ap.add_argument("--backward-recent", type=int, default=-1, metavar="B",
                    help="run backward loads only into the B newest earlier releases (-1: every checked release, "
                         "0: forward only)")
    ap.add_argument("--case", action="append", default=[], help="only this case (field, us-original/field)")
    ap.add_argument("--forward-only", action="store_true")
    ap.add_argument("--backward-only", action="store_true")
    ap.add_argument("--tolerate", type=int, default=0, metavar="N", help="positions may differ by N units")
    ap.add_argument("--logs", type=parse_logs, default=SUPPORTED_LOGS,
                    help=f"comma-separated logs to compare (default {','.join(SUPPORTED_LOGS)})")
    ap.add_argument("--discs", type=Path)
    ap.add_argument("--report", type=Path, help="the per-load results as JSON")
    ap.add_argument("--keep", action="store_true", help="keep every run's folder (failed ones are always kept)")
    ap.add_argument("--aslr", action="store_true", help="the new builds are position-independent: every run of "
                    "them at an address of its own, checked (xg-89ft.12)")
    ap.add_argument("--allow-heap-growth", action="append", default=[], metavar="TYPE",
                    help="acknowledge intentional growth of this heap type after checking saves both ways")
    args = ap.parse_args()
    if args.forward_only and args.backward_only:
        ap.error("--forward-only and --backward-only exclude each other")
    if args.max_older < 0:
        ap.error("--max-older takes 0 or more")
    if args.backward_recent < -1:
        ap.error("--backward-recent takes -1 or more")
    if args.forward_only and args.backward_recent >= 0:
        ap.error("--forward-only and --backward-recent exclude each other")
    if args.backward_only and args.backward_recent == 0:
        ap.error("--backward-only and --backward-recent 0 exclude each other")
    if args.history != "all" and (args.release or args.forward_only or args.backward_only
                                  or args.max_older > 0 or args.backward_recent >= 0):
        ap.error("--history latest/representative requires --new and both replay directions")
    if args.rotate and args.history != "all":
        ap.error("--rotate and --history latest/representative exclude each other")
    if args.rotate and args.max_older > 0:
        ap.error("--rotate and --max-older exclude each other: a rotation leaves no release out")
    if args.rotate and args.sample < 1:
        ap.error("--rotate needs --sample 1 or more: without a sample every release gets every case each night")
    if args.max_sampled < 0:
        ap.error("--max-sampled takes 0 or more")
    if args.max_sampled > 0 and not args.rotate:
        ap.error("--max-sampled needs --rotate: only a rotation still loads the releases it leaves out")
    beyond = asked_beyond_full(args.backward_recent, args.full)
    if 0 < args.max_sampled <= beyond:
        ap.error(f"--max-sampled must be more than {beyond}, the releases --backward-recent asks for beside the --full "
                 "ones: they count in it, and the others would have no turn")
    directions = ("forward",) if args.forward_only else ("backward",) if args.backward_only else ("forward", "backward")
    cache = cs.ReleaseCache(args.cache, assets_from=args.assets_from, offline=args.offline)
    try:
        if args.require_history and args.history == "all":
            cs.require_release_history(args.corpora, before=args.release)
        new_builds, new_corpus = {}, args.new_corpus
        if args.release:
            d = args.corpora / args.release
            m = cs.read_manifest(d)
            new_corpus = new_corpus or d
            for config, info in m["configs"].items():
                exe = cache.executable(args.release, info["executable"], d)
                new_builds[config] = cs.record_build(info, exe)
        for path in args.new:
            for b in cs.resolve_builds(path):
                if b.config in new_builds:
                    raise cs.CorpusError(f"two new builds of {b.config}")
                new_builds[b.config] = b
        if not new_builds and not args.release:
            ap.error("give --new BUILD or --release TAG")
        randomised = None
        if args.aslr:
            why = sc.randomisation_off()
            if why:
                raise cs.CorpusError(f"--aslr: {why}")
            randomised = Randomised()
            for b in new_builds.values():
                if not sc.position_independent(b.exe):
                    raise cs.CorpusError(f"--aslr: {b.exe} is not position-independent (configure it with "
                                         "-DXG_PIE=ON, or -DXG_DIST=ON on Linux)")
                if b.runner is not None:
                    raise cs.CorpusError(f"--aslr: {b.config} already runs another way ({b.exe})")
                b.runner = randomised.runner(b)
    except cs.CorpusError as error:
        print(f"state-compat: FAILED: {error}")
        return 1
    result = run(args.corpora, new_corpus, new_builds, args.release, cache, args.jobs, args.discs, args.work,
                 args.sample, args.case, directions, args.tolerate, args.logs, args.keep, full=args.full,
                 history=args.history, max_older=args.max_older, backward_recent=args.backward_recent,
                 rotate=args.rotate, max_sampled=args.max_sampled, allow_heap_growth=args.allow_heap_growth)
    if args.require_history and args.history == "all":
        result.errors.extend(result.left_out)
    if randomised is not None and not result.vacuous:
        print(randomised.line())
        result.errors.extend(randomised.problems())
    if args.report:
        args.report.write_text(json.dumps({**result.summary(), "results": result.loads}, indent=1) + "\n")
    print(result.line())
    return 0 if result.passed else 1


if __name__ == "__main__":
    sys.exit(main())
