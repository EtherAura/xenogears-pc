#!/usr/bin/env python3
"""The canonical save-state corpus of a build or a release (xg-htn.60.5; docs/CANONICAL_STATES.md 9.3, 17).

    tools/state_corpus.py BUILD [BUILD ...] OUT_DIR [--release NAME] [--case ID ...] [--jobs N] [--no-verify]
    tools/state_corpus.py list [--jp]
    tools/state_corpus.py check CORPUS
    tools/state_corpus.py release TAG [--tarball FILE] [--build FILE.tar.gz | [CONFIG=]DIR ...] [--gate] [--replace]
                                      [--sample N [--full K]]

A corpus is the portable slots one release saves, each with what a later or earlier release needs to load it
and to tell whether it went on as it should: per region (us, jp) and engine (original, enhanced), a
"configuration", every case below, saved as a player saves (XG_STATE_SLOT_SAVE: F7, which saves at the next
safe point, or at once with the last safe point's state when none is near: statefile.h STATE_FLAG_EXACT) in a
save folder of the case's own, so the slot carries its trailer and the folder its writer's schema
(schemas/<hash>.xgschema).

BUILD holds executables, and an executable its configurations (resolve_builds; holds_both tells the two kinds
apart, by the build's cache or by the files beside the executable):

  with both engines   What a release holds (port/CMakeLists.txt XG_ENGINE=both): one xenogears that is two
                      configurations, <region>-original and <region>-enhanced, each with its engine's schema
                      and each run with XG_ENGINE=<engine> in its environment, the writer's runs and every
                      reader's. As a CMake build folder whose CMakeCache.txt says XG_ENGINE:STRING=both (its
                      xenogears, xenogears.xgschema and xenogears-enhanced.xgschema, else state_schema.json
                      and enhanced/state_schema.json); as an installed prefix or an unpacked release tarball
                      with bin/xenogears, both schemas in share/xenogears-pc/ and no bin/xenogears-enhanced;
                      as an executable file named xenogears with both schemas beside it.
  of one engine       A development build (a CMake build folder: its xenogears or xenogears-enhanced and its
                      state_schema.json) and each of the two executables of a release before the one
                      executable (bin/xenogears, bin/xenogears-enhanced, share/xenogears-pc/): one
                      configuration, the engine the executable's name says, run with no XG_ENGINE.

An engine's schema has one name in every shape: xenogears.xgschema is the Original's, xenogears-enhanced.xgschema
the Enhanced's. The region comes from the schema ("version"). Each build's states must be portable: a build
without portable slots (a release before canonical states, XG_PORTABLE_SLOTS off) writes none, and its corpus
is refused.

Each case: the game runs from power-on to the case's moment through the existing scene machinery
(tools/statecheck.py SCENES, tools/engine_diff.py's ad-hoc fields and selector battles, the stepped clock
and a scripted pad), the slot save is asked at a vblank and lands at the next safe point V (a case saved
between safe points: at once, V the vblank asked, its file's state the safe point before; a reader of another
build starts there and is held to the writer from V on), and the run goes on to V + RUN (600) vblanks. Kept per case: the slot (slot1.xgs), the pad script (a reader replays it from
V on: the pad is indexed by the restored vblank count), and the writer's own continuation, its invariant log
(port/src/system/invariants.c) and sweep log (port/src/game/*/sweep.c) lines of vblanks V+1..V+RUN: the
reference every reader is held to (state_compat.py, check_load below). With verification (the default), the
writer's build loads its own slot raw and must give that same continuation, so a case that does not repeat
itself never enters a corpus.

The layout:

    OUT_DIR/manifest.json                        (format, release, canonical, configurations, cases)
    OUT_DIR/<config>/schemas/<hash>.xgschema     the writer's schema, as the game filed it
    OUT_DIR/<config>/<case>/slot1.xgs            the slot
    OUT_DIR/<config>/<case>/pad.txt              its input
    OUT_DIR/<config>/<case>/invariants.log       the reference continuation (V+1..V+RUN)
    OUT_DIR/<config>/<case>/sweep.log
    OUT_DIR/executables/...                      a release's executables that are no asset (below)

States hold game memory read from the disc: a corpus never leaves this host (work/state-corpus/<release>/).

A canonical release: one whose corpus manifest says "canonical": true. `release` writes that, and only
for a release whose executables write portable slots and, with --gate, pass state_compat.py both ways
against every earlier canonical release. The release gate requires every case for both engines and
regions (a region's one executable gives both of its engines, with both of its schemas; an executable without
its Enhanced schema gives the Original alone, and the gate then stops for want of the Enhanced). It checks the
public release history and the retained corpora for a real cut. Its loads grow with every release, 280 for
each earlier one, so --sample N --full K, state_compat.py's, take every case of the first canonical release
and the K newest and N cases per configuration and direction of those between. The corpus itself always has
every case; its manifest's gate record and the printed line say what was sampled. Every load of every release
is then for a run that nobody waits for: tools/gates.sh with XG_STATE_COMPAT_SAMPLE=0, each night.
Gated corpora keep the exact tarballs for both regions so later checks can run even if an asset is removed.
`release TAG` takes the release's Linux tarball (--tarball, as the release run made it,
before the upload; else downloaded from GitHub into the cache, checksum-verified), unpacks it in the cache
and makes the corpus of both engines for each region it holds, into work/state-corpus/TAG.

--build adds executables of the same release that are no asset: the JP ones (for the
gate only: the release run builds them, packaging/build_release.py --write-linux, and never publishes them).
Either that region's Linux tarball of the tag (FILE.tar.gz, FILE.sha256 beside it: both engines) or a folder
(a build folder, an install; CONFIG=DIR to take one configuration of it). The corpus keeps them, since no
later release can download them: the tarball and its .sha256 as executables/<region>/<name>, a folder's
executable and schema as executables/<config>/bin/ and share/ (an executable with both engines under each
configuration taken of it, with that engine's schema); the manifest's executable records name them
by their path in the corpus and their SHA-256, and state_compat.py runs them from there (the backward
direction of every later release).

A configuration's executable record says when its executable holds both engines ("engines": the two), and
whoever runs it from the record then names the configuration's engine in every run (record_build). A record
without it is an executable of that one engine: every corpus of the releases with two executables.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import datetime
import hashlib
import json
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
import urllib.error
import urllib.request
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import engine_diff as ed  # noqa: E402 (the scenes' pads, the logs' comparison)
import payloadcheck  # noqa: E402 (a build cache's options as CMake reads them)
import statecheck as sc  # noqa: E402 (the state format, the scenes, the discs)
import xgrun  # noqa: E402 (the headless run)

# packaging/ at a public tree's root; tools/publish/repo-port/packaging/ in the development repository
_PACKAGING = ROOT / "packaging"
if not (_PACKAGING / "release_version.py").is_file():
    _PACKAGING = ROOT / "tools" / "publish" / "repo-port" / "packaging"
sys.path.append(str(_PACKAGING))
import release_version as rv  # noqa: E402 (the release version's one definition)

FORMAT = 1
RUN = 600  # vblanks a loaded case runs (docs/CANONICAL_STATES.md 9: invariants hold for 600 vblanks)
WAIT = 120  # vblanks before the game reports a slot is still waiting for a safe point
CORPORA = ROOT / "work" / "state-corpus"
KEPT = "executables"  # a corpus' folder of the release's executables that are no asset (release --build)
CACHE = Path(os.environ.get("XG_RELEASE_CACHE", "/mnt/Games/scratch/xg-release-cache"))
REPO = "EtherAura/xenogears-pc"
PACKAGE = "xenogears-pc"
# A corpus is named by its release's tag, in either form of the release version (rv.shape): a made-up one too
# (a stand-in's, after the change-over or with no such day), which the release tools refuse.
TAG = re.compile(rf"v(?:{rv.COUNTER.pattern}|{rv.DAY.pattern})")
FIRST_CANONICAL_RELEASE = "v2026.11.29"
# Each engine's name in files. Its schema is <name>.xgschema wherever an executable holds the engine
# (port/src/system/stateportable.c XG_STATE_SCHEMA_NAME), and an executable of that engine alone is <name>:
# a development build's, and each of the two a release had before the one executable.
ENGINES = {"original": "xenogears", "enhanced": "xenogears-enhanced"}
# The executable with both engines (port/CMakeLists.txt XG_ENGINE=both): what a release holds. It has the name
# of an Original executable; holds_both tells them apart.
BOTH_EXECUTABLE = "xenogears"
# The engine that saved a state: its header's number at this offset (port/src/system/statefile.c H_ENGINE,
# system/engine.h ENGINE_ORIGINAL 0 and ENGINE_ENHANCED 1), in this order.
ENGINE_AT = 220
ENGINE_NUMBERS = ("original", "enhanced")
RELEASE_CONFIGS = {f"{region}-{engine}" for region in ("us", "jp") for engine in ENGINES}
# Start options (port/src/system/options.c): a reader boots the plain way and loads the slot at its first
# park, so only the load can give it the writer's moment; everything else (Speedup, battle speed) is a
# setting a player keeps, and the reader runs with it too.
BOOT_KEYS = ("XG_FIELD", "XG_BOOT_MODE", "XG_PARTY", "XG_PRESET", "XG_GAMESTATE")
# A run's environment starts from the host's without its XG_ variables but these (a caller's XG_STATE_SCHEMA,
# XG_STATE_DIR or dump folders must not reach a case). XG_ENGINE is not one of them: the host's never reaches a
# case (it would send an executable of one engine off to the other engine's), and an executable with both
# engines gets its configuration's from Build.play, in every run.
KEEP_ENV = ("XG_VK_DEVICE", "XG_YIELD_JOBS")
OFF_TEXT = b"slots that other versions load come in a later release"  # stateportable.c, XG_PORTABLE_SLOTS off
# What portable_off finds of it: its first 32 bytes. A compiler may copy the literal in pieces: the release builder's
# GCC (packaging/deb_ubuntu.Dockerfile) loads its first 48 bytes from .rodata in 16-byte chunks and stores the rest as
# immediates, so the whole sentence is in no XG_DIST image (every release would have looked canonical, and
# its corpus failed). The text is in that #ifdef alone: no build with portable slots holds its start. A build whose
# image holds less of it is taken for portable and its corpus fails (no portable slot): held, never passed.
OFF_MARK = OFF_TEXT[:32]
SAFE_NAMES = {1: "field", 2: "battle", 3: "world map", 4: "Battling", 5: "menu"}  # include/pc_state.h PC_SAFE_*
WIDE_FIELD_CASE = "wide-field"


class CorpusError(Exception):
    pass


# ---- cases ----------------------------------------------------------------------------------------------


@dataclass(frozen=True)
class Case:
    """One moment of the game: where a run starts (disc, start options), its input, the vblank its slot save is
    asked at, and the safe point it must land on (a mode, 1..5, or an exact id such as 0x201)."""
    id: str
    kind: str  # scene, field, battle
    disc: str  # "1" or "2"
    env: tuple  # start options and settings, as (key, value) pairs
    asked: int
    safe: int
    pad: tuple  # ("scene", name) | ("field", id) | ("battle", file, scene, gear, mash_from)
    why: str
    region: str = ""  # "": both; "us" or "jp": that region's variant of the case
    save_window: int = 2 * WAIT  # how long the harness runs before the continuation
    exact: bool = False  # asked between safe points: saved at once, the file's state the safe point before (`safe`)

    def boot_env(self) -> dict:
        return dict(self.env)

    def reader_env(self) -> dict:
        return {k: v for k, v in self.env if k not in BOOT_KEYS}


def scene_case(name: str, asked: int, safe: int, why: str) -> Case:
    s = sc.SCENES[name]
    return Case(name, "scene", s["disc"], tuple(sorted(s["env"].items())), asked, safe, ("scene", name), why)


def field_case(fid: int, why: str, disc: str = "1", asked: int = 1000, region: str = "") -> Case:
    env = {"XG_FIELD": str(fid), "XG_PARTY": "0", **({"XG_PRESET": "disc2"} if disc == "2" else {})}
    return Case(f"f{fid}", "field", disc, tuple(sorted(env.items())), asked, 1, ("field", fid), why, region)


SELECTOR_AT = 500  # the debug battle selector's first press (engine_diff.pad_selector's)


def battle_case(cid: str, file: int, scene: int, gear: int, asked: int, why: str, region: str = "") -> Case:
    """A battle from the debug selector (engine_diff.selector_presses), waiting at its first command menu
    (PC_SAFE_BATTLE_TURN, 0x201) when the save is asked: no input after Start until then, then the selector
    battles' mashing (Triangle, Cross)."""
    return Case(cid, "battle", "1", (("XG_BOOT_MODE", "2"),), asked, 0x201, ("battle", file, scene, gear, asked + 30),
                why, region)


# The statecheck scenes (tools/statecheck.py SCENES) whose moment a player can save portably. Left out: movie
# (no safe point during playback; a pending slot saves after it)
# and disc2swap (disc2's state; its swap is a load path of one build, statecheck run's).
SCENE_CASES = [
    scene_case("field", 700, 1, "field 8, walking (statecheck's field)"),
    scene_case("menu", 500, 5, "the menu mode's main menu (statecheck's menu; from about 600 its pad leaves for a field)"),
    scene_case("battle", 1600, 2, "a selector battle in progress (statecheck's battle; a Gear of 51998 HP)"),
    scene_case("worldmap", 700, 3, "the world map on foot (statecheck's worldmap; from about 900 it enters a field)"),
    scene_case("opening", 1550, 1, "the title screen's field 490 after the opening movie (statecheck's opening)"),
    Case("opening-wait", "scene", "1", (), 700, 1, ("scene", "opening"),
         "a slot requested during the opening movie and saved at the first field safe point", save_window=1200),
    Case("battle-event", "scene", "1", (("XG_BOOT_MODE", "2"),), 2500, 2, ("scene", "battle"),
         "a slot saved at once in a battle event, far from a safe point: the moment for its own build, the battle's "
         "last safe point for every other", exact=True, region="us"),
    # The battle's input confirms with Cross, which the JP game takes as cancel: with its own layout it never
    # leaves the command menu (a safe point) and the case would hold no moment of its own. JP plays it with the
    # US layout (us_controls_jp), which every release since the setting came in reads the same way.
    Case("battle-event", "scene", "1", (("XG_BOOT_MODE", "2"), ("XG_US_CONTROLS_JP", "1")), 2500, 2,
         ("scene", "battle"), "a slot saved at once in a battle event, far from a safe point, as the US case "
         "(the JP game played with the US button layout)", exact=True, region="jp"),
    scene_case("battling", 1300, 4, "the Battling arena (statecheck's battling)"),
    scene_case("disc2", 700, 1, "disc 2's field 616 (statecheck's disc2)"),
    scene_case("speedup", 1100, 2, "a battle with Speedup on (statecheck's speedup; its data load runs to about 1000)"),
    scene_case("battlespeed", 1500, 2, "a battle at 4x battle speed (statecheck's battlespeed)"),
]

# About 20 fields of the sweep (every field id, work/agents/PORT_M6/fields; names from
# port/src/extras/field_locations.cpp), each started cold (XG_FIELD, the default party) and walked with
# engine_diff's field pad: towns, interiors, dungeons, ships, cutscenes, Gear fields and disc 2.
FIELD_CASES = [
    Case(WIDE_FIELD_CASE, "field", "1",
         (("XG_ASPECT", "16:9"), ("XG_EXPANDED_VERTICAL", "1"), ("XG_FIELD", "14"), ("XG_PARTY", "0")),
         1000, 1, ("field", 14), "Field 14 at 16:9 with expanded vertical framing"),
    field_case(2, "town: Lahan village square (the night of the attack)"),
    field_case(29, "town: Dazil, the water pump"),
    field_case(102, "town: Bledavik southern market"),
    field_case(195, "town: Nortune A Block street"),
    field_case(389, "town: Zeboim, Kim's laboratory"),
    field_case(423, "town: Shevat city overview"),
    field_case(529, "town: Etrenank immigration desk (Solaris)"),
    field_case(23, "dungeon: Blackmoon Forest, large tree"),
    field_case(64, "dungeon: Stalactite Cavern entry"),
    field_case(240, "dungeon: Nortune sewers"),
    field_case(368, "dungeon: Zeboim ruins, first cross passage"),
    field_case(406, "dungeon: Babel Tower entry walkway"),
    field_case(162, "interior: Gebler headquarters", region="us"),
    field_case(162, "interior: Gebler headquarters (JP's script prompts at about 1100)", asked=1200, region="jp"),
    field_case(282, "ship: Yggdrasil, Maison's counter"),
    field_case(4, "cutscene: Lahan, the opening scene"),
    field_case(161, "cutscene: Ramsus' memories, Elru battlefield"),
    field_case(172, "Gear field: Aveh mountains lower cave (Weltall walks, field_mecha)"),
    field_case(184, "Gear field: Aveh Desert, a Gear deployed"),
    field_case(628, "disc 2 dungeon: Anima Relic 1", disc="2"),
    field_case(702, "disc 2: Merkava outer entry ring (from about 1000 it leaves for the world map)", disc="2", asked=700),
]

# Three battles at their first command menu (PC_SAFE_BATTLE_TURN): on foot, in Gears, a boss. The selector's
# battle files differ between the discs, so the ordinary fights have a variant per region; the boss is the one
# statecheck's battle scene starts (the same Gear in both), reached by its pad and left idle at the menu.
BOSS_AT = 1400
BATTLE_CASES = [
    battle_case("b-foot", 2, 4, 0, 1450, "on foot: four ordinary enemies (selector file 2, 14 HP each)", "us"),
    battle_case("b-gear", 3, 0, 1, 1700, "in Gears: the party in Gears against one Gear (selector file 3, 500 HP)",
                "us"),
    battle_case("b-foot", 0, 4, 0, 1450, "on foot: six ordinary enemies (selector file 0, 200 HP each)", "jp"),
    battle_case("b-gear", 1, 0, 1, 1700, "in Gears: the party in Gears against four Gears (selector file 1, 150 HP)",
                "jp"),
    Case("b-boss", "battle", "1", (("XG_BOOT_MODE", "2"),), BOSS_AT, 0x201, ("boss", BOSS_AT + 30),
         "a boss: the Gear of 52,000 HP statecheck's battle fights, at its first command menu"),
]


def all_cases(region: str | None = None) -> list[Case]:
    """Every case, or a region's (its own variant of a case where it has one)."""
    cases = SCENE_CASES + FIELD_CASES + BATTLE_CASES
    return [c for c in cases if region is None or c.region in ("", region)]


def find_cases(ids: list[str], region: str | None = None) -> list[Case]:
    """The cases of these ids (all when none) for a region; an id no region knows is an error, one only the
    other region has is left out."""
    every = {c.id for c in all_cases()}
    missing = [i for i in ids if i not in every]
    if missing:
        raise CorpusError(f"unknown case {', '.join(missing)} (state_corpus.py list)")
    return [c for c in all_cases(region) if not ids or c.id in ids]


def write_pad(case: Case, path: Path) -> None:
    kind = case.pad[0]
    if kind == "scene":
        spec = ed.scene_spec(case.pad[1], None)
        ed.write_pad(path.parent, spec)
        if path.name != "pad.txt":
            (path.parent / "pad.txt").rename(path)
    elif kind == "field":
        sc.pad_script(path, 7 + case.pad[1], start=400, buttons=["2000", "8000", "1000", "4000", "0040", "0010"])
    elif kind == "boss":
        sc.pad_battle(path)  # statecheck's selector presses up to Start (778), then its mashing from 1000
        lines = [ln for ln in path.read_text().splitlines() if int(ln.split()[0]) < 1000]
        v, k = case.pad[1], 0
        while v < 20000:
            lines += [f"{v} {ed.TRIANGLE if k % 2 == 0 else ed.CROSS:04x}", f"{v + 6} 0000"]
            v, k = v + 20, k + 1
        path.write_text("\n".join(lines) + "\n")
    elif kind == "battle":
        _, file, scene, gear, mash_from = case.pad
        lines, t = [], SELECTOR_AT
        # The file row by Cross alone: its Triangle (+10) does not register with this pad (engine_diff's
        # --battle FILE of 10 and more lands on FILE % 10).
        for b in ed.selector_presses(0, scene, gear) + [ed.CROSS] * file:
            lines += [f"{t} {b:04x}", f"{t + 6} 0000"]
            t += 12
        start = t + 30
        lines += [f"{start} {ed.START:04x}", f"{start + 8} 0000"]
        v, k = max(mash_from, start + 240), 0
        while v < 20000:
            lines += [f"{v} {ed.TRIANGLE if k % 2 == 0 else ed.CROSS:04x}", f"{v + 6} 0000"]
            v, k = v + 20, k + 1
        path.write_text("\n".join(lines) + "\n")
    else:
        raise CorpusError(f"{case.id}: unknown pad {kind}")


# ---- builds ---------------------------------------------------------------------------------------------


@dataclass
class Build:
    """One configuration: its executable, the schema that engine of it reads, and what a run of it is given.
    both: the executable holds both engines (holds_both), so it is the executable of two configurations and
    every run names this one's engine; an executable of one engine is run with no engine named."""
    region: str
    engine: str
    exe: Path
    schema: Path | None
    source: dict = field(default_factory=dict)
    runner: Callable[[Path, Path, int, dict], int] | None = None
    both: bool = False
    both_releases: bool = False

    @property
    def config(self) -> str:
        return f"{self.region}-{self.engine}"

    def image_id(self) -> str:
        return image_id(self.exe)

    def engine_env(self) -> dict:
        """What names this configuration's engine to its executable, in every run of it. An executable with
        both engines: XG_ENGINE, always (unset it would run the Original, and no setting is read:
        XG_SETTINGS=none). An executable of one engine: nothing, since it is that engine and, given another's
        name, would hand the run over to that engine's executable (port/src/system/engine.c)."""
        return {"XG_ENGINE": self.engine} if self.both else {}

    def executable_record(self, **record) -> dict:
        """This configuration's executable record for a corpus manifest: where the executable is, as given, and
        whether it holds both engines or both releases (record_build reads these back)."""
        if self.both:
            record["engines"] = list(ENGINES)
        if self.both_releases:
            record["both_releases"] = True
        return record

    def play(self, out: Path, image: Path, quit_at: int, env: dict) -> int:
        env = {**env, **self.engine_env()}
        if self.both_releases:
            env.update(XG_RELEASE_PICK=self.region, XG_ENGINE_PICK=self.engine)
        if self.runner is not None:
            return self.runner(out, image, quit_at, env)
        return run_game(self.exe, out, image, quit_at, env)


def record_build(info: dict, exe: Path) -> Build:
    """A corpus configuration's Build to read with: its manifest entry and its executable, found
    (ReleaseCache.executable). The entry's record says whether that executable holds both engines
    and whether it needs to select a release."""
    record = info.get("executable")
    engines = record.get("engines") if isinstance(record, dict) else None
    both_releases = isinstance(record, dict) and record.get("both_releases") is True
    region, engine = info["region"], info["engine"]
    schema = executable_schema(exe, engine, japanese_part=region == "jp") if both_releases else None
    return Build(region, engine, exe, schema, both=bool(engines) and len(engines) > 1, both_releases=both_releases)


_ids: dict = {}


def image_id(exe: Path) -> str:
    """An executable's image identity, the build id its states carry (statefile.c stateImageId at bias 0;
    stripping keeps it), once per file. It is a hash of the whole code in Python, seconds for each, and a gate
    asks for every earlier release's two: where there is a release cache, it keeps each answer in image-ids/,
    by the SHA-256 of the file and of the tool code that gave it."""
    st = exe.stat()
    key = (str(exe), st.st_mtime_ns, st.st_size)
    if key not in _ids:
        import state_schema  # (the identity, as the schema tool computes it from the file)
        kept = None
        if CACHE.is_dir():
            rule = hashlib.sha256(b"".join(Path(m.__file__).read_bytes() for m in (state_schema, sys.modules["statecanon"])))
            kept = CACHE / "image-ids" / rule.hexdigest()[:16] / sha256(exe)
            text = kept.read_text() if kept.is_file() else ""
            if re.fullmatch("[0-9a-f]{32}", text):
                _ids[key] = text
                return text
        _ids[key] = state_schema.image_identity(exe)["id"]
        if kept is not None:
            try:
                kept.parent.mkdir(parents=True, exist_ok=True)
                part = kept.with_name(f"{kept.name}.{os.getpid()}-{threading.get_ident()}")
                part.write_text(_ids[key])
                part.replace(kept)
            except OSError:
                pass  # only the next run's time
    return _ids[key]


def schema_version(path: Path) -> str | None:
    """A schema's "version" (the region: us or jp) from its first bytes, in either form (the packed one's
    first block alone is unpacked)."""
    data = path.read_bytes()[:1 << 21]
    if data[:8] == sc.SCHEMA_MAGIC:
        raw, packed = struct.unpack_from("<II", data, 16)
        block = data[24:24 + packed]
        data = block if packed == raw else sc.unpack_block(block, raw)
    m = re.search(rb'"version"\s*:\s*"(\w+)"', data[:4096])
    return m.group(1).decode() if m else None


def packed_schemas(exe: Path, name: str) -> tuple[Path, Path]:
    """Where the game looks for the schema of this name: beside the executable, then in its prefix' share/."""
    return exe.parent / f"{name}.xgschema", exe.parent.parent / "share" / PACKAGE / f"{name}.xgschema"


def holds_both(exe: Path) -> bool:
    """Whether an executable holds both engines (port/CMakeLists.txt XG_ENGINE=both) or is one engine, which a
    file named xenogears can be either way. By evidence:

    in a CMake build folder   the cache beside it says which was built: XG_ENGINE "both", or one engine. It
                              is asked first, since files of an earlier configuration can still lie there.
    anywhere else             the Enhanced engine's schema is where the game looks for it, and no
                              xenogears-enhanced is beside the executable. That is sound because the
                              Enhanced schema never comes with an Original executable of its own: a build
                              or an install of one engine writes that engine's schema alone, and a release
                              with two executables installed xenogears-enhanced.xgschema from the build
                              that installed xenogears-enhanced, so there the Enhanced executable is beside
                              it and each of the two is its own engine. An executable with both engines
                              that lacks its Enhanced schema is taken for the Original alone: that engine
                              is what it runs with no XG_ENGINE, the Enhanced could save no portable slot,
                              and a gate that needs the Enhanced configuration stops for want of it."""
    name = exe.name.removesuffix(".exe")
    if name != BOTH_EXECUTABLE:
        return False
    if (exe.parent / "CMakeCache.txt").is_file():
        return cache_value(exe.parent, "XG_ENGINE") == "both"
    other = exe.with_name(ENGINES["enhanced"] + exe.name[len(name):])
    return not other.is_file() and any(p.is_file() for p in packed_schemas(exe, ENGINES["enhanced"]))


def holds_both_releases(exe: Path) -> bool:
    """Use the build's configuration, or the Japanese parts' section tags in an installed image.

    The section tags identify the parts even if their schemas are missing.
    """
    if (exe.parent / "CMakeCache.txt").is_file():
        return holds_both(exe) and cache_flag(exe.parent, "XG_BOTH_RELEASES")
    import state_schema

    try:
        sections = state_schema.sections(exe)
    except FileNotFoundError as error:
        if error.filename != "readelf":
            raise
        raise CorpusError(f"{exe}: readelf is missing, so discovery cannot determine which regions are present "
                          "in the executable") from error
    for part, tag in state_schema.PART_TAGS.items():
        if part.endswith("-jp") and not any(
                name == f"xg{tag}data" or name.startswith((f"xg{tag}data_", f"xg{tag}bss_"))
                for name in sections):  # stripped PE section names can be truncated to eight bytes
            return False
    return True


def executable_schema(exe: Path, engine: str | None = None, japanese_part: bool = False) -> Path | None:
    """Match the runtime's lookup order, then a build folder's JSON. engine: for an executable with both engines,
    the engine whose schema this is (it has that engine's name: ENGINES; the Enhanced's JSON is in the build
    inside the build, enhanced/). None: an executable of one engine, whose schema has the executable's name
    (several of them can share a folder)."""
    name = ENGINES[engine] if engine else exe.name.removesuffix(".exe")
    build = exe.parent / "enhanced" if engine == "enhanced" else exe.parent
    if japanese_part:
        name += "-jp"
        build = exe.parent / ("jp-enhanced" if engine == "enhanced" else "jp")
    candidates = (*packed_schemas(exe, name), build / "state_schema.json")
    return next((candidate for candidate in candidates if candidate.is_file()), None)


def resolve_builds(path: Path, region: str | None = None, region_default: str | None = None) -> list[Build]:
    """The configurations a path holds: a build folder, an installed prefix or unpacked tarball, or an
    executable. Each executable of one engine is one configuration (a build folder's; the two in the bin/ of
    a release with two). A combined executable offers both engines of every release it holds. For a four-part
    executable, region selects one release. Otherwise the region comes from the argument, schema, cache or
    region_default, in that order."""
    path = path.absolute()
    if region and region not in ("us", "jp"):
        raise CorpusError(f"{path}: its region is not known (no schema: give --region)")
    found: list[Path] = []
    if path.is_file():
        found.append(path)
    elif (path / "bin").is_dir() and not (path / "CMakeCache.txt").exists():
        for name in ENGINES.values():
            exe = path / "bin" / name
            if exe.is_file():
                found.append(exe)
    else:
        if cache_flag(path, "XG_ENGINE_PART"):
            raise CorpusError(f"{path}: the Enhanced engine's half of a build with both engines, which has no "
                              f"executable to run: give the build around it ({path.parent})")
        for name in ENGINES.values():
            exe = path / name
            if exe.is_file():
                found.append(exe)
                break  # a build folder has one executable (XG_ENGINE: one engine's, or xenogears with both)
    if not found:
        raise CorpusError(f"{path}: no xenogears or xenogears-enhanced executable (a build folder, an installed "
                          "prefix or an unpacked release)")
    builds = []
    for exe in found:
        both_releases = exe.name.removesuffix(".exe") == BOTH_EXECUTABLE and holds_both_releases(exe)
        both = both_releases or holds_both(exe)
        engines = list(ENGINES) if both else ["enhanced" if exe.name.startswith(ENGINES["enhanced"]) else "original"]
        source = {"kind": "build", "path": str(path)}
        if both_releases:
            for reg in ("us", "jp"):
                if region and region != reg:
                    continue
                for engine in engines:
                    schema = executable_schema(exe, engine, japanese_part=reg == "jp")
                    if schema is not None:
                        try:
                            version = schema_version(schema)
                        except (struct.error, ValueError, IndexError, ZeroDivisionError):
                            # Leave unreadable packed metadata to the existing schema checks.
                            version = None
                        if version is not None and version != reg:
                            mismatch = (f"its {engine} {reg.upper()} schema is of a different region "
                                        f"({schema.name}: {version})")
                            if region:
                                raise CorpusError(f"{exe}: {mismatch}")
                            print(f"state_corpus: {exe}: skipping {reg}-{engine}: {mismatch}", file=sys.stderr)
                            continue
                    builds.append(Build(reg, engine, exe, schema, source.copy(), both=True, both_releases=True))
            continue
        held = []
        inferred_regions = set()
        for engine in engines:
            schema = executable_schema(exe, engine if both else None)
            inferred = None
            if not region or (both and region == "jp"):
                inferred = (schema_version(schema) if schema else None) or cache_region(exe.parent) or region_default
                inferred_regions.add(inferred)
            reg = region or inferred
            if reg not in ("us", "jp"):
                raise CorpusError(f"{exe}: its region is not known (no schema: give --region)")
            held.append(Build(reg, engine, exe, schema, source.copy(), both=both))
        if both and region == "jp" and (inferred_regions == {"us"} or cache_region(exe.parent) == "us"):
            raise CorpusError(f"{exe}: the US build has no JP parts")
        if len({b.region for b in held}) > 1:  # one executable is one region's game
            raise CorpusError(f"{exe}: its engines' schemas are of different regions ("
                              + ", ".join(f"{b.schema.name if b.schema else 'no schema'}: {b.region}" for b in held)
                              + ")")
        builds += held
    return builds


def cache_value(folder: Path, name: str) -> str | None:
    """An option of a CMake build folder, from its cache (None: no cache there, or no such option in it)."""
    cache = folder / "CMakeCache.txt"
    if cache.is_file():
        m = re.search(rf"^{re.escape(name)}:\w+=(\w+)$", cache.read_text(errors="replace"), re.M)
        if m:
            return m.group(1)
    return None


def cache_flag(folder: Path, name: str) -> bool:
    """Whether an on/off option of a CMake build folder is on. The cache keeps the text the option was given, so it
    is read whole and by CMake's if() rules (ON, TRUE, 1, yes ...). No cache there, or no such option in it: off."""
    return payloadcheck.cmake_flag_enabled(payloadcheck.cache_value(folder, name) or "")


def cache_region(path: Path) -> str | None:
    version = cache_value(path, "XG_VERSION")
    return version.lower() if version else None


def slot_engine(slot: Path) -> str:
    """The engine that saved a state, as its header says (ENGINE_AT); a number no engine has, as it is."""
    with open(slot, "rb") as f:
        data = f.read(ENGINE_AT + 4)
    number = struct.unpack_from("<I", data, ENGINE_AT)[0] if len(data) == ENGINE_AT + 4 else -1
    return ENGINE_NUMBERS[number] if 0 <= number < len(ENGINE_NUMBERS) else f"number {number}"


def portable_off(exe: Path) -> bool:
    """A build whose portable slots are switched off (port/CMakeLists.txt XG_PORTABLE_SLOTS=OFF, a release's
    until P5) carries stateportable.c's reason for it (OFF_MARK: its start)."""
    with open(exe, "rb") as f:
        data = f.read()
    return OFF_MARK in data


# ---- running the game -----------------------------------------------------------------------------------

_said = threading.Lock()


def disc_path(region: str, disc: str, discs: Path | None = None) -> Path:
    """A disc image's path, absolute (the game runs in its own folder: run_game)."""
    rel = Path(sc.DISCS[region + disc])
    return (discs.absolute() / rel.relative_to("bin")) if discs else ROOT / rel


def run_game(exe: Path, out: Path, image: Path, quit_at: int, env: dict, timeout: int = 300,
             launcher: tuple[str, ...] = (), host_env: dict | None = None) -> int:
    """statecheck.run_port's run, for one executable named outright (a release's bin/ can hold one per engine):
    headless, the stepped clock, no settings, cards of its own, no frame or sound dumps unless env asks. The
    engine of an executable with both is env's to name (Build.play does: call that, not this, for a Build); a
    run of one that names none is refused, since it would be the Original's whatever was meant.

    The game runs in out (its cwd), so a relative path it is handed would be read from there: the executable,
    out and the image are made absolute here, and the callers make absolute every path they put in env
    (check_load, make_case; a relative one there is meant to be in out: XG_INVARIANT_LOG's)."""
    exe, out, image = Path(exe).absolute(), Path(out).absolute(), Path(image).absolute()
    out.mkdir(parents=True, exist_ok=True)
    (out / "cards").mkdir(exist_ok=True)
    e = xgrun.game_env(out, quit_at, keep=KEEP_ENV)
    e.update(env)
    e.update(host_env or {})
    if "XG_ENGINE" not in e and holds_both(exe):
        raise CorpusError(f"{exe}: an executable with both engines, run with none named (XG_ENGINE): Build.play "
                          "names its configuration's")
    # Share the device among this batch's workers. Keep other GPU runs from running beside them (a long
    # batch lets those in between, xgrun.GpuLock) and start the game's timeout only after admission.
    with xgrun.gpu_locked(), open(out / "port.log", "w") as log:
        try:
            p = subprocess.run(["nice", "-n", "19", "ionice", "-c3", "timeout", "-s", "INT", "-k", "30", str(timeout),
                                *launcher, str(exe), str(image)], env=e, stdout=log, stderr=subprocess.STDOUT, cwd=out,
                               stdin=subprocess.DEVNULL)
        except OSError as error:
            log.write(f"state_corpus: cannot run {exe}: {error}\n")
            return 127
    if p.returncode != 0:
        lost = sc.DEVICE_LOST.search((out / "port.log").read_text(errors="replace"))
        if lost is not None:
            with _said:
                sys.stdout.write(lost.group(0) + "\n")
                sys.stdout.flush()
    return p.returncode


def log_rows(path: Path, lo: int, hi: int) -> list[str]:
    """A log's lines of vblanks lo+1..hi (every line's second token is its vblank: invariants.c, sweeplog.c)."""
    rows = []
    if not path.exists():
        return rows
    for line in path.read_text(errors="replace").splitlines():
        parts = line.split(None, 2)
        if len(parts) >= 2 and parts[1].isdigit() and lo < int(parts[1]) <= hi:
            rows.append(line)
    return rows


def first_difference(ref: list[str], got: list[str], tolerate: int = 0) -> str | None:
    for i, (x, y) in enumerate(zip(ref, got)):
        if not ed.lines_equal(x, y, tolerate):
            cut = lambda s: s[:160] + ("..." if len(s) > 160 else "")  # noqa: E731
            return f"line {i + 1} of {len(ref)}/{len(got)}: writer {cut(x)!r}, reader {cut(y)!r}"
    if len(ref) != len(got):
        return f"{len(ref)} lines in the writer's, {len(got)} in the reader's (the first {min(len(ref), len(got))} equal)"
    return None


def state_lines(log: str) -> list[str]:
    return [line for line in log.splitlines() if line.startswith("state:")]


def state_failure_detail(log: str, code: int) -> str:
    """Keep the game's last state messages, or the startup failure that preceded them."""
    lines = state_lines(log)
    if lines:
        return "; ".join(lines[-3:])
    error = re.search(r"(?m)^SDL_(?:Init|CreateWindow): .+", log)
    if error:
        if ":err:win:get_desktop_window failed to start explorer" in log:
            return f"{error[0]} (Wine could not start Explorer for the desktop)"
        if ":err:winediag:nodrv_CreateWindow " in log:
            return f"{error[0]} (Wine could not load a display driver)"
        return error[0]
    started = re.search(r"(?m)^(?:release|present|vulkan|xenogears): ", log)
    detail = "game startup logged, no state messages" if started else "no game startup marker in log"
    if os.name == "posix" and code < 0:
        try:
            return f"{signal.Signals(-code).name}, {detail}"
        except ValueError:
            pass  # An unfamiliar runner status still gets its numeric exit below.
    return detail


@dataclass
class Loaded:
    """What a reader made of a corpus case (check_load)."""
    ok: bool
    problems: list[str]
    notes: list[str]
    how: str = ""  # "raw" or "converted"
    seconds: float = 0.0
    lines: tuple = (0, 0)


def forced_at_quit(log: str) -> str | None:
    """What a run was stuck in when the quit watchdog (port/src/system/quit.c, QUIT_GRACE_MS) forced it out after
    it had reached its XG_QUIT_AT ("quit at: vblank N", then "quit did not finish in time (stuck in: STEP)"); None
    for any other run. Its game ran to the end, but its shutdown took longer than the grace (a starved run on a
    loaded host: GPU shutdown, xg-er34), and the forced exit lost the logs' last buffered line. Every release since
    the first canonical one prints both lines."""
    at = log.find("quit at: vblank ")
    m = re.search(r"quit did not finish in time \(stuck in: ([^)\n]*)\)", log[at:]) if at >= 0 else None
    return m.group(1) if m else None


SCHEMA_MAC_DOMAIN = b"xenogears-pc state schema 1\0"   # statefile.c MAC_SCHEMA, with its NUL


def file_schema_mac(key_file: Path, schema: Path) -> Path:
    """A new installation key in key_file and schema's MAC by it beside the schema, as statefile.c
    schemaMacWrite files a schema: "XGSMAC\\0\\0", u32 1, u32 0, keyed BLAKE2b-256 over the domain and
    the schema file's bytes. Returns key_file (for XG_STATE_KEY)."""
    key = os.urandom(32)
    key_file.write_bytes(key)
    key_file.chmod(0o600)
    if schema.is_file():
        h = hashlib.blake2b(key=key, digest_size=32)
        h.update(SCHEMA_MAC_DOMAIN)
        h.update(schema.read_bytes())
        schema.with_name(schema.name + ".mac").write_bytes(b"XGSMAC\0\0" + struct.pack("<II", 1, 0) + h.digest())
    return key_file


def write_devices_file(dir_path: Path, reader_key: bytes,
                       entries: list[tuple[bytes, int, str, str]]) -> Path:
    """Write a MAC-authenticated devices file beside state.key for cross-device compatibility checks."""
    return sc.write_devices_file(dir_path, reader_key, entries)


def check_load(reader: Build, corpus: Path, rec: dict, work: Path, discs: Path | None = None,
               tolerate: int = 0, logs: tuple = ("invariants", "sweep"), keep: bool = False,
               same_install: bool = False, *, require_relocation: bool = False,
               accept_devices: list[tuple[bytes, int, str, str]] | None = None) -> Loaded:
    """Load one corpus case in a reader and hold it to the writer's continuation. The definition of "the
    invariants hold for 600 vblanks" (docs/CANONICAL_STATES.md 9.3) used by the corpus' own verification
    and by the state-compat gate:

      no refusal  the reader's log says "state: Loaded slot 1" and no "Cannot load slot"; a reader of
                  another build than the writer's must have converted it (", converted from <writer>":
                  "version X" when both builds carry a release version and they differ, else "another build
                  of the port"; stateportable.c statePortableWriter), the writer's own build loads it raw;
      no crash    the run exits 0 at XG_QUIT_AT = V + 600 (V: the vblank the slot was saved at; the count a
                  load restores), within the time limit; a run the quit watchdog forced out after XG_QUIT_AT
                  (forced_at_quit: its shutdown slower than the grace, the host too busy) runs once more,
                  and that run is held to all of this (a note says so);
      invariants  the reader's invariant log (invariants.c: per vblank the screen kind, a hash of gameState,
                  of the field variables and the leader's position, the world map's entries; every memory
                  card frame written) and its sweep log (the field's and the battle's per-frame state: the
                  random seed, every actor's position, script position and animation, every battle
                  entity's HP, fuel and status, the turn, AP, the camera) for vblanks V+1..V+600 equal the
                  writer's own continuation recorded in the corpus, line for line (engine_diff.py's
                  comparison; --tolerate N lets positions differ by N units, as engine_diff's does).

    Frames and sound are not compared: releases may draw and mix differently on purpose (the Enhanced
    engine above all); the game's state may not change.

    same_install: the slot as another build of the reader's own installation left it, the writer's schema
    filed with that installation's MAC (statefile.c: a key in the settings folder, XG_STATE_KEY here, and
    <hash>.xgschema.mac beside the schema). A newer build's slot loaded in an older release (state_compat's
    backward direction) is only ever that: no release lists a later build's schema (stateschemas_released.h),
    so a release that checks schemas takes one only by its installation's MAC. Without it (the forward
    direction, another platform's slot) the reader has only its list of published releases' schemas.

    require_relocation: replay the same image at a different address. Require its own schema line to
    confirm a nonzero load bias and a converted load, even when the launcher exits successfully.

    corpus and work may be relative (gates.sh passes --corpora work/state-corpus): they are made absolute
    before the game, which runs in its own folder, is handed paths in them (its pad script above all: one it
    cannot open leaves the reader without the writer's input, and its continuation diverges)."""
    corpus, work = Path(corpus).absolute(), Path(work).absolute()
    case_dir = corpus / rec["dir"]
    v, end = rec["vblank"], rec["vblank"] + rec["run"]
    states = work / "states"
    schema = corpus / rec["config"] / "schemas" / f"{rec['schema']}.xgschema"
    region, disc = rec["region"], rec["disc"]
    env = {**rec["reader_env"], "XG_PAD_SCRIPT": str(case_dir / "pad.txt"), "XG_INVARIANT_LOG": "invariants.log",
           "XG_SWEEP_LOG": "sweep.log", "XG_STATE_DIR": str(states), "XG_STATE_SLOT_LOAD": "1",
           "XG_DISC2": str(disc_path(region, "2" if disc == "1" else "1", discs))}
    forced = None  # what the first run was stuck in, when the quit watchdog forced it out
    for attempt in (1, 2):
        shutil.rmtree(work, ignore_errors=True)
        (states / "schemas").mkdir(parents=True)
        slot_dst = states / "slot1.xgs"
        shutil.copyfile(case_dir / "slot1.xgs", slot_dst)
        if schema.is_file():
            shutil.copyfile(schema, states / "schemas" / schema.name)
        if accept_devices is not None:
            key_file = work / "state.key"
            reader_key = sc.test_key(key_file)
            write_devices_file(work, reader_key, accept_devices)
            env["XG_STATE_KEY"] = str(key_file)
        elif same_install:
            key_file = file_schema_mac(work / "state.key", states / "schemas" / schema.name)
            env["XG_STATE_KEY"] = str(key_file)
            raw = slot_dst.read_bytes()
            if raw[:8] == b"XGSTATE\0" and len(raw) >= sc.HEADER_SIZE and (
                    sc.sign_section(raw) is None or sc.mac_section(raw) is not None):
                slot_dst.write_bytes(sc.sign(raw, key_file.read_bytes()))
        else:
            raw = slot_dst.read_bytes()
            if raw[:8] == b"XGSTATE\0" and len(raw) >= sc.HEADER_SIZE and (
                    sc.sign_section(raw) is None or sc.mac_section(raw) is not None):
                # Same-device upgrade from a published release: slot1.xgs carries this installation's
                # XGMAC, while the writer's schema stays un-MAC'd so stateschemas_released.h is verified.
                key_file = work / "state.key"
                key = sc.test_key(key_file)
                slot_dst.write_bytes(sc.sign(raw, key))
                env["XG_STATE_KEY"] = str(key_file)
        t0 = time.monotonic()
        # Quit one vblank later: XG_QUIT_AT ends the run right after that vblank's handlers, before its park
        # writes the vblank's log lines.
        code = reader.play(work, disc_path(region, disc, discs), end + 1, env)
        seconds = time.monotonic() - t0
        log = (work / "port.log").read_text(errors="replace") if (work / "port.log").exists() else ""
        stuck = forced_at_quit(log) if code != 0 else None
        if stuck is None or attempt == 2:
            break
        forced = stuck
    problems, notes = [], []
    if forced is not None:
        notes.append(f"run twice: the first was forced out at its quit (stuck in: {forced})")
    refused = re.search(r"state: Cannot load slot 1: [^\n]*", log)
    loaded = re.search(r"state: Loaded slot 1[^\n]*", log)
    how = ""
    same = False
    if refused:
        problems.append("refused: " + refused.group(0)[len("state: "):])
    elif not loaded:
        problems.append(f"no load ({state_failure_detail(log, code)})")
    else:
        how = "converted" if (", converted from " in loaded.group(0) or re.search(r"(?m)^state: converting ", log)) else "raw"
        image_id = reader.image_id()
        same = image_id == rec.get("image_id", rec["build"])
        if same and how != "raw" and "image_id" not in rec:
            problems.append("the writer's own build converted its slot instead of loading it raw")
        elif not same and how != "converted":
            problems.append("another build loaded the slot without converting it")
        if require_relocation:
            match = sc.LOAD_BIAS.search(log)
            if not match:
                problems.append("no schema line confirms the reader's load bias")
            elif not same or match[1] != image_id:
                problems.append("relocation replay ran a different image")
            elif not int(match[2], 16):
                problems.append("relocation replay ran at the preferred base")
            elif how != "converted":
                problems.append("relocation replay loaded the slot without converting it")
        warn = re.search(r"in \d+ ms: (\d+) encode and (\d+) decode warnings", log)
        if warn and int(warn.group(2)):
            count = int(warn.group(2))
            notes.append(f"{count} decode warning{'s' if count != 1 else ''}")
            # A passing load normally discards port.log. Keep the converter's reasons with the counts.
            notes.extend(re.findall(r"(?m)^state: +(decode \d+ .+)", log))
        carried = re.search(r"(\d+) values? not carried", log)
        if carried:
            count = int(carried.group(1))
            notes.append(f"{count} value{'s' if count != 1 else ''} not carried")
    if code != 0:
        problems.append(f"exit {code}" + (" (timed out)" if code in (124, 137) else ""))
    counts = []
    for what in logs:
        ref = (case_dir / f"{what}.log").read_text().splitlines() if (case_dir / f"{what}.log").exists() else []
        got = log_rows(work / f"{what}.log", v, end)
        counts.append(len(ref))
        if loaded and not refused:
            if what == "sweep" and not same and reader.engine == "original":
                # Releases up to v2026.12.24.0 wrote no world map W rows in the Original engine
                # (xg-htn.60.20.9). Across two Original builds where only one side writes W rows,
                # compare the remaining sweep rows; when both write W rows, compare every row.
                ref_w = any(line.startswith("W ") for line in ref)
                got_w = any(line.startswith("W ") for line in got)
                if ref_w != got_w:
                    ref = [line for line in ref if not line.startswith("W ")]
                    got = [line for line in got if not line.startswith("W ")]
            d = first_difference(ref, got, tolerate)
            if d:
                problems.append(f"{what}: {d}")
    if not problems and not keep:
        shutil.rmtree(work, ignore_errors=True)
    return Loaded(not problems, problems, notes, how, seconds, tuple(counts))


# ---- making a case --------------------------------------------------------------------------------------


def sha256(path: Path) -> str:
    with open(path, "rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def make_case(build: Build, case: Case, work: Path, discs: Path | None, verify: bool) -> dict:
    """Run the writer to the case's moment and on to V + RUN; the record and its files in work/out, or
    CorpusError with why. A run the quit watchdog forced out after XG_QUIT_AT (forced_at_quit: the host too
    busy) is made once more, as a reader's is. work may be relative: made absolute before the game, in its
    own folder, gets paths in it (check_load)."""
    work = Path(work).absolute()
    shutil.rmtree(work, ignore_errors=True)
    out = work / "out"
    out.mkdir(parents=True)
    write_pad(case, out / "pad.txt")
    states = work / "w" / "states"
    other = "2" if case.disc == "1" else "1"
    env = {**case.boot_env(), "XG_PAD_SCRIPT": str(out / "pad.txt"), "XG_INVARIANT_LOG": "invariants.log",
           "XG_SWEEP_LOG": "sweep.log", "XG_STATE_DIR": str(states), "XG_STATE_SLOT_SAVE": f"{case.asked}:1",
           "XG_DISC2": str(disc_path(build.region, other, discs))}
    quit_at = case.asked + case.save_window + RUN + 2
    where = f"{build.config}/{case.id}"
    for attempt in (1, 2):
        shutil.rmtree(work / "w", ignore_errors=True)
        t0 = time.monotonic()
        code = build.play(work / "w", disc_path(build.region, case.disc, discs), quit_at, env)
        seconds = time.monotonic() - t0
        log = (work / "w" / "port.log").read_text(errors="replace")
        stuck = forced_at_quit(log) if code != 0 else None
        if stuck is None or attempt == 2:
            break
        with _said:
            print(f"again {where}: forced out at its quit (stuck in: {stuck}), so it runs once more", flush=True)
    if code != 0:
        raise CorpusError(f"{where}: the writer exited {code} ("
                          + (f"twice forced out at its quit, stuck in: {stuck}" if stuck else
                             state_failure_detail(log, code)) + ")")
    saved = re.search(r"state: saving (?:[^\r\n]*[/\\])?slot1\.xgs at vblank (\d+)", log)
    slot = states / "slot1.xgs"
    if not saved or not slot.is_file() or "State saved (slot 1)" not in log:
        reason = next((line.removeprefix("state: ") for line in reversed(state_lines(log))
                       if "State not saved" in line or "waiting for a safe point" in line), "")
        raise CorpusError(f"{where}: no slot saved (asked at {case.asked})" + (f": {reason}" if reason else ""))
    # The engine that ran is the configuration's: the slot says which saved it. Nothing else would tell when an
    # executable with both engines ran the Original for its Enhanced configuration (XG_ENGINE lost on the way
    # to the game), since a reader run the same way would load that slot and agree with it.
    wrote = slot_engine(slot)
    if wrote != build.engine:
        raise CorpusError(f"{where}: the engine that saved the slot is {wrote}, not the configuration's "
                          + (f"(XG_ENGINE={build.engine} did not pick it in {build.exe.name})" if build.both else
                             f"({build.exe.name} is not that engine's executable)"))
    v = int(saved.group(1))
    if v + RUN >= quit_at:
        raise CorpusError(f"{where}: saved at {v}, too late for {RUN} vblanks of continuation (asked at {case.asked})")
    moment = sc.exact_section(slot.read_bytes())
    if case.exact and moment is None:
        raise CorpusError(f"{where}: saved at vblank {v} at a safe point, not between two (asked at {case.asked}): "
                          "the case holds no moment of its own")
    if case.exact and v - case.asked > 8:
        raise CorpusError(f"{where}: asked at {case.asked} between safe points and saved only at {v}")
    trailer = sc.read_trailer(slot)
    if trailer is None:
        why = re.search(r"state: [^\n]*(this version only|not canonical)[^\n]*", log)
        raise CorpusError(f"{where}: the slot saved at {v} is not portable"
                          + (f" ({why.group(0)[7:]})" if why else " (no safe point came, or the build writes none)"))
    schema = states / "schemas" / f"{trailer['schemaHash']}.xgschema"
    if not schema.is_file():
        raise CorpusError(f"{where}: the writer's schema {trailer['schemaHash']} is not filed in the save folder")
    safe = trailer["safePoint"]
    want = case.safe
    if (want > 0xFF and safe != want) or (want <= 0xFF and safe >> 8 != want):
        raise CorpusError(f"{where}: saved at vblank {v} at safe point {safe:#x} ({SAFE_NAMES.get(safe >> 8, '?')}), "
                          f"not the case's {want:#x}" if want > 0xFF else
                          f"{where}: saved at vblank {v} at safe point {safe:#x}, not a {SAFE_NAMES[want]} one")
    # The memory cards are host files, not state: a card frame the writer wrote before its save would be
    # missing from a reader's fresh cards.
    early = [r for r in log_rows(work / "w" / "invariants.log", 0, v) if r.startswith("c ")]
    if early:
        raise CorpusError(f"{where}: the game wrote {len(early)} memory card frames before the save (cards are "
                          "not in a state)")
    for what in ("invariants", "sweep"):
        rows = log_rows(work / "w" / f"{what}.log", v, v + RUN)
        (out / f"{what}.log").write_text("".join(r + "\n" for r in rows))
    inv = (out / "invariants.log").read_text().splitlines()
    if not inv:
        raise CorpusError(f"{where}: no invariant line after the save")
    shutil.copyfile(slot, out / "slot1.xgs")
    header, body = sc.read_state(slot)
    if case.id == WIDE_FIELD_CASE and not any(tag == "wide.wide.target" and size for tag, _, size in sc.chunks(body)):
        raise CorpusError(f"{where}: the slot did not capture a widescreen target")
    rec = {
        "id": where, "config": build.config, "case": case.id, "kind": case.kind, "why": case.why,
        "region": build.region, "engine": build.engine, "disc": case.disc,
        "boot_env": case.boot_env(), "reader_env": case.reader_env(), "pad_kind": list(case.pad),
        "asked": case.asked, "vblank": v, "run": RUN, "safe_point": safe, "safe_point_hex": f"{safe:#x}",
        # saved between safe points: the file's state is the safe point of vblank `anchor`, before `vblank`
        **({"exact": True, "anchor": header["vblank"]} if moment is not None else {}),
        "mode": header["mode"], "place": header["place"], "label": header["label"], "build": header["build"],
        "schema": trailer["schemaHash"], "strings": len(trailer["strings"]),
        "strings_bytes": sum(len(s) for s in trailer["strings"].values()),
        "dir": f"{build.config}/{case.id}", "slot_bytes": slot.stat().st_size, "body_bytes": len(body),
        "slot_sha256": sha256(slot),
        "invariants": {"lines": len(inv), "sha256": sha256(out / "invariants.log")},
        "sweep": {"lines": len((out / "sweep.log").read_text().splitlines()), "sha256": sha256(out / "sweep.log")},
        "seconds": round(seconds, 1),
    }
    if build.runner is not None or header["image"]:
        # The slot's build id holds the writer's load bias (statefile.c stateImageId; on Windows also a
        # different set of PE fields): a position-independent writer (XG_PIE: every Linux release, xg-89ft.12)
        # runs at a new address at every start. So the record names the image the game read its schema for,
        # checked against the executable: the writer's own build at another address knows the slot for its own
        # (check_load), and state_compat.py the corpus for its executable's (writer_image). A run another way
        # (a runner: a package on its platform) is always recorded so.
        match = re.search(r"(?m)^state: schema .*\bimage ([0-9a-f]{32}), load bias ", log)
        if match is None or match[1] != build.image_id():
            raise CorpusError(f"{where}: the runtime did not use the expected packaged image ("
                              + (f"it ran {match[1]}, {build.exe.name} is {build.image_id()}" if match else
                                 f"no schema line names it; load bias {header['image']:#x}") + ")")
        rec["image_id"] = match[1]
    (work / "schema").mkdir()
    shutil.copyfile(schema, work / "schema" / schema.name)
    if verify:
        # The writer's build loads its own slot raw and must give its own continuation.
        tmp = work / "corpus"
        (tmp / build.config / "schemas").mkdir(parents=True)
        shutil.copytree(out, tmp / rec["dir"])
        shutil.copyfile(schema, tmp / build.config / "schemas" / schema.name)
        got = check_load(build, tmp, rec, work / "v", discs)
        if not got.ok:
            raise CorpusError(f"{where}: its own build does not repeat it: " + "; ".join(got.problems))
        rec["verified"] = {"how": got.how, "seconds": round(got.seconds, 1)}
        shutil.rmtree(tmp, ignore_errors=True)
    shutil.rmtree(work / "w", ignore_errors=True)
    return rec


# ---- the corpus -----------------------------------------------------------------------------------------


def release_order(name: str, created: str = "") -> list:
    """Sort key of a release: a calendar tag by its numbers, anything else (a local stand-in) after them by
    the time its corpus was made. A vYYYY.MM.N key stays [0, year, month, N, ""], which is what corpora
    already store. A vYYYY.MM.DD.R key ends with the release number as a string, so the two can be ordered
    together."""
    v = rv.shape(name[1:]) if TAG.fullmatch(name) else None
    if v is None:
        return [1, 0, 0, 0, created]
    if v.counter is not None:
        return [0, v.year, v.month, v.counter, ""]
    return [0, v.year, v.month, v.day, f"{v.release:08d}"]


def install_corpus(stage: Path, dest: Path) -> None:
    """Keep the old corpus intact beside the new one until the new one is in place."""
    old = None
    try:
        if dest.exists():
            # corpora() skips hidden names. Leave earlier backups, even empty ones, alone.
            n = 0
            while True:
                candidate = dest.with_name(f".{dest.name}.old-{n}")
                try:
                    candidate.lstat()
                except FileNotFoundError:
                    old = candidate
                    break
                n += 1
            dest.rename(old)
        stage.rename(dest)
    except (OSError, KeyboardInterrupt) as error:
        # An interrupt can arrive just as either rename returns.
        if old is not None:
            try:
                if not dest.exists():
                    old.rename(dest)
            except OSError as restore:
                raise CorpusError(f"cannot install {dest}: {error}; cannot restore it: {restore}; "
                                  f"old corpus kept in {old}") from restore
        if isinstance(error, KeyboardInterrupt):
            raise
        raise CorpusError(f"cannot install {dest}: {error}") from error
    if old is not None:
        try:
            shutil.rmtree(old)
        except OSError as error:
            print(f"state_corpus: warning: could not remove {old}: {error}", file=sys.stderr)


def make_corpus(builds: list[Build], out: Path, release: str, case_ids: list[str] | None = None, jobs: int = 4,
                discs: Path | None = None, verify: bool = True, canonical: bool = False, source: dict | None = None,
                keep_going: bool = False, replace: bool = False, quiet: bool = False,
                failed_dir: Path | None = None) -> dict:
    """Every case (of case_ids; all when empty) of every build, each build's region's variant, into a new
    corpus folder out (made beside it, then moved in place)."""
    out = out.absolute()
    if out.exists() and not replace:
        raise CorpusError(f"{out} exists (--replace makes it again)")
    configs = [b.config for b in builds]
    if len(set(configs)) != len(configs):
        raise CorpusError(f"two builds of one configuration: {', '.join(configs)}")
    for b in builds:
        if b.schema is None:
            raise CorpusError(f"{b.exe}: no state schema beside it"
                              + (f" for its {b.engine} engine" if b.both else "") + ": its slots would not be portable")
        if portable_off(b.exe):
            raise CorpusError(f"{b.exe}: portable slots are off in this build (XG_PORTABLE_SLOTS): it writes no "
                              "canonical state")
    out.parent.mkdir(parents=True, exist_ok=True)
    stage = Path(tempfile.mkdtemp(prefix=f".{out.name}.partial-", dir=out.parent))
    base = Path(os.environ.get("XG_CORPUS_WORK", "/mnt/Games/scratch"))
    work = Path(tempfile.mkdtemp(prefix="state-corpus-", dir=base if base.is_dir() else out.parent))
    t0 = time.monotonic()
    records, failed = [], []
    lock = threading.Lock()

    def one(b: Build, c: Case):
        rec = make_case(b, c, work / b.config / c.id, discs, verify)
        with lock:
            shutil.copytree(work / b.config / c.id / "out", stage / rec["dir"])
            (stage / b.config / "schemas").mkdir(parents=True, exist_ok=True)
            for s in (work / b.config / c.id / "schema").iterdir():
                if not (stage / b.config / "schemas" / s.name).exists():
                    shutil.copyfile(s, stage / b.config / "schemas" / s.name)
        shutil.rmtree(work / b.config / c.id, ignore_errors=True)
        return rec

    try:
        with concurrent.futures.ThreadPoolExecutor(max(1, jobs)) as pool:
            futures = {pool.submit(one, b, c): (b, c) for b in builds for c in find_cases(case_ids or [], b.region)}
            for f in concurrent.futures.as_completed(futures):
                b, c = futures[f]
                try:
                    rec = f.result()
                except CorpusError as error:
                    failed.append({"id": f"{b.config}/{c.id}", "why": str(error)})
                    case_work = work / b.config / c.id
                    if failed_dir is not None and case_work.is_dir():
                        shutil.copytree(case_work, failed_dir / b.config / c.id, dirs_exist_ok=True)
                    if not quiet:
                        print(f"FAIL {error}", flush=True)
                    continue
                records.append(rec)
                if not quiet:
                    print(f"ok   {rec['id']}: {rec['label'] or '-'}, saved at {rec['vblank']} (asked {rec['asked']}) at "
                          f"{rec['safe_point_hex']}, {rec['slot_bytes']} bytes, {rec['invariants']['lines']}+"
                          f"{rec['sweep']['lines']} lines" + (f", verified {rec['verified']['how']}" if verify else "")
                          + f" ({rec['seconds']} s)", flush=True)
        empty = [b.config for b in builds if not any(r["config"] == b.config for r in records)]
        if empty:
            raise CorpusError(f"no state of {', '.join(empty)} made it into the corpus: "
                              + "; ".join(x["why"] for x in failed[:2]))
        if failed and not keep_going:
            raise CorpusError(f"{len(failed)} of {len(failed) + len(records)} cases failed: "
                              + "; ".join(x["why"] for x in failed[:3]) + (" ..." if len(failed) > 3 else ""))
        order = list(dict.fromkeys(c.id for c in all_cases()))
        records.sort(key=lambda r: (configs.index(r["config"]), order.index(r["case"])))
        manifest = {
            "format": FORMAT, "kind": "xenogears-pc state corpus", "release": release,
            "canonical": canonical, "created": datetime.datetime.now(datetime.timezone.utc).isoformat(timespec="seconds"),
            "run": RUN, "source": source or {},
            "tool": {"git": git_rev(), "cases": sorted(case_ids or [])},
            "configs": {},
            "cases": records, "failed": failed,
        }
        manifest["order"] = release_order(release, manifest["created"])
        for b in builds:
            recs = [r for r in records if r["config"] == b.config]
            manifest["configs"][b.config] = {
                "region": b.region, "engine": b.engine, "build": recs[0]["build"] if recs else b.image_id(),
                "schemas": sorted({r["schema"] for r in recs}), "executable": b.source.get("executable")
                or b.executable_record(kind="local", path=str(b.exe)), "cases": len(recs),
            }
            if recs and "image_id" in recs[0]:
                manifest["configs"][b.config]["image_id"] = recs[0]["image_id"]
        manifest["bytes"] = sum(p.stat().st_size for p in stage.rglob("*") if p.is_file())
        manifest["seconds"] = round(time.monotonic() - t0, 1)
        write_json(stage / "manifest.json", manifest)
        install_corpus(stage, out)
        return manifest
    finally:
        shutil.rmtree(work, ignore_errors=True)
        if stage.exists():
            shutil.rmtree(stage, ignore_errors=True)


def git_rev() -> str:
    p = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--short", "HEAD"], capture_output=True, text=True)
    return p.stdout.strip()


def write_json(path: Path, data: dict) -> None:
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(json.dumps(data, indent=1, sort_keys=True) + "\n")
    tmp.replace(path)


def read_manifest(corpus: Path) -> dict:
    """A corpus' manifest, checked for what the readers rely on (CorpusError otherwise)."""
    path = corpus / "manifest.json"
    try:
        m = json.loads(path.read_text())
    except (OSError, ValueError) as error:
        raise CorpusError(f"{path}: {error}") from error
    if not isinstance(m, dict) or m.get("kind") != "xenogears-pc state corpus":
        raise CorpusError(f"{path}: not a state corpus manifest")
    if m.get("format") != FORMAT:
        raise CorpusError(f"{path}: format {m.get('format')} (this tool reads {FORMAT})")
    for key, kind in (("release", str), ("canonical", bool), ("configs", dict), ("cases", list), ("order", list)):
        if not isinstance(m.get(key), kind):
            raise CorpusError(f"{path}: no {key}")
    need = ("id", "config", "dir", "region", "disc", "vblank", "run", "schema", "build", "reader_env")
    for r in m["cases"]:
        if not isinstance(r, dict):
            raise CorpusError(f"{path}: a case is not an object")
        if any(k not in r for k in need):
            raise CorpusError(f"{path}: a case without {', '.join(k for k in need if k not in r)}")
        for key in ("config", "dir"):
            if not isinstance(r[key], str):
                raise CorpusError(f"{path}: case {r['id']}'s {key} is not a string")
        if r["config"] not in m["configs"]:
            raise CorpusError(f"{path}: case {r['id']} of an unlisted configuration {r['config']}")
        if ".." in Path(r["dir"]).parts or Path(r["dir"]).is_absolute():
            raise CorpusError(f"{path}: case {r['id']} outside the corpus")
        for what in ("invariants", "sweep"):  # (check_corpus: a case may have no record of a log)
            if not isinstance(r.get(what), dict | None):
                raise CorpusError(f"{path}: case {r['id']}'s {what} is not an object")
    for config, info in m["configs"].items():
        if not isinstance(info, dict):
            raise CorpusError(f"{path}: configuration {config} is not an object")
        record = info.get("executable")
        for rel, _ in kept_files(record):
            # (the path "." has no parts)
            if ".." in Path(rel).parts or Path(rel).is_absolute() or Path(rel).parts[:1] != (KEPT,):
                raise CorpusError(f"{path}: {config}'s executable outside the corpus' {KEPT}/")
        # (record_build: the engines an executable with both holds, the configuration's own among them)
        engines = record.get("engines") if isinstance(record, dict) else None
        if engines is not None and (not isinstance(engines, list) or any(e not in list(ENGINES) for e in engines)
                                    or info.get("engine") not in engines):
            raise CorpusError(f"{path}: {config}'s executable does not hold its engine ({engines!r})")
    return m


def kept_files(executable: dict | None) -> list[tuple[str, str | None]]:
    """The files a configuration's executable record keeps in the corpus (release --build), as (path in the corpus,
    SHA-256): a kind "tarball" record with "kept" (the tarball), a kind "kept" one (the executable and its schema)."""
    if not isinstance(executable, dict):
        return []
    if executable.get("kind") in ("tarball", "runtime") and "kept" in executable:
        return [(str(executable["kept"]), executable.get("sha256"))]
    if executable.get("kind") == "kept":
        schema = executable.get("schema") if isinstance(executable.get("schema"), dict) else None
        return [(str(executable.get("path") or ""), executable.get("sha256"))] + (
            [(str(schema.get("path") or ""), schema.get("sha256"))] if schema else [])
    return []


def check_corpus(corpus: Path) -> list[str]:
    """What is wrong with a corpus on disk: its manifest, every file it names, their hashes."""
    try:
        m = read_manifest(corpus)
    except CorpusError as error:
        return [str(error)]
    problems = []
    for r in m["cases"]:
        d = corpus / r["dir"]
        for name in ("slot1.xgs", "pad.txt", "invariants.log", "sweep.log"):
            if not (d / name).is_file():
                problems.append(f"{r['id']}: no {name}")
        if (d / "slot1.xgs").is_file() and r.get("slot_sha256") and sha256(d / "slot1.xgs") != r["slot_sha256"]:
            problems.append(f"{r['id']}: slot1.xgs changed")
        for what in ("invariants", "sweep"):
            want = (r.get(what) or {}).get("sha256")
            if want and (d / f"{what}.log").is_file() and sha256(d / f"{what}.log") != want:
                problems.append(f"{r['id']}: {what}.log changed")
        if not (corpus / r["config"] / "schemas" / f"{r['schema']}.xgschema").is_file():
            problems.append(f"{r['id']}: its writer's schema {r['schema']} is missing")
    for config, info in m["configs"].items():
        for rel, digest in kept_files(info.get("executable")):
            if not (corpus / rel).is_file():
                problems.append(f"{config}: no {rel} (kept in the corpus: the release has no such asset)")
            elif not digest or sha256(corpus / rel) != digest:
                problems.append(f"{config}: {rel} changed")
    return problems


def corpora(root: Path) -> list[tuple[Path, dict]]:
    """Every canonical corpus under root, earliest release first. A folder without a manifest, or whose
    manifest does not say canonical, is not a canonical release's (a release before canonical states, a
    rejected or unfinished one, a stand-in)."""
    found = []
    if not root.is_dir():
        return found
    for d in sorted(root.iterdir()):
        if d.name.startswith(".") or not (d / "manifest.json").is_file():
            continue
        m = read_manifest(d)
        if m["canonical"]:
            found.append((d, m))
    found.sort(key=lambda x: x[1]["order"])
    return found


def require_release_history(root: Path, before: str | None = None, published: set[str] | None = None,
                            *, file_tags: set[str] | None = None) -> None:
    """Require the baseline and all known releases. Check every corpus' files unless scoped to file_tags."""
    first = release_order(FIRST_CANONICAL_RELEASE)
    cutoff = release_order(before) if before else None

    def in_range(tag: str) -> bool:
        order = release_order(tag)
        return TAG.fullmatch(tag) is not None and order >= first and (cutoff is None or order < cutoff)

    history = {m["release"]: (d, m) for d, m in corpora(root) if in_range(m["release"])}
    required = {FIRST_CANONICAL_RELEASE, *(published or ())}
    for _, m in history.values():
        required.update(m.get("gate", {}).get("earlier", []))
    missing = sorted({tag for tag in required if in_range(tag)} - history.keys(), key=release_order)
    if missing:
        raise CorpusError(f"missing canonical release corpora in {root}: {', '.join(missing)}")
    for tag, (d, m) in history.items():
        counts = {c: sum(r["config"] == c for r in m["cases"]) for c in m["configs"]}
        if (d.name != tag or counts.keys() != RELEASE_CONFIGS or not all(counts.values()) or m.get("failed")
                or m.get("tool", {}).get("cases")
                or any(counts[c] != m["configs"][c].get("cases") for c in counts)
                or len({r["id"] for r in m["cases"]}) != len(m["cases"])):
            raise CorpusError(f"{d}: incomplete canonical release corpus")
        if file_tags is None or tag in file_tags:
            problems = check_corpus(d)
            if problems:
                raise CorpusError(f"{d}: {problems[0]}")


# ---- release tarballs: the cache -------------------------------------------------------------------------


def tarball_name(tag: str) -> str:
    if not TAG.fullmatch(tag):
        raise CorpusError(f"release tag {tag!r} is not vYYYY.MM.N or vYYYY.MM.DD.R")
    return f"{PACKAGE}-{tag[1:]}-linux-x86_64.tar.gz"


class ReleaseCache:
    """Each release's Linux tarball, downloaded once (or copied from a local stand-in of the release assets,
    assets_from/<tag>/<asset>) into root/<tag>/, checked against the release's published SHA-256 (its .sha256
    asset, GitHub's digest of the asset when it gives one, and the corpus manifest's record), and unpacked
    beside it. A tarball whose sums disagree is never used; one with no published sum is used with a note."""

    def __init__(self, root: Path = CACHE, repo: str = REPO, assets_from: Path | None = None, offline: bool = False):
        self.root, self.repo, self.assets_from, self.offline = root, repo, assets_from, offline
        self.notes: list[str] = []
        self.lock = threading.Lock()

    def published_tags(self, tries: int = 3) -> set[str]:
        """The public release list, independently of the local corpus. GitHub is asked `tries` times, ten seconds apart: one
        answer that does not come must not end a check of two hours."""
        for left in reversed(range(tries)):
            try:
                return self._published_tags()
            except CorpusError:
                if not left:
                    raise
                time.sleep(10)
        raise ValueError("tries: 1 or more")

    def _published_tags(self) -> set[str]:
        tags = set()
        page = 1
        while True:
            url = f"https://api.github.com/repos/{self.repo}/releases?per_page=100&page={page}"
            req = urllib.request.Request(url, headers={"User-Agent": "xenogears-state-compat",
                                                       "Accept": "application/vnd.github+json"})
            try:
                with urllib.request.urlopen(req, timeout=30) as response:
                    rows = json.load(response)
                if not isinstance(rows, list):
                    raise ValueError("expected a list of releases")
                tags.update(row["tag_name"] for row in rows if not row["draft"])
            except (OSError, ValueError, KeyError, TypeError) as error:
                raise CorpusError(f"cannot verify published save-state history: {error}") from error
            if len(rows) < 100:
                return tags
            page += 1

    def _fetch(self, tag: str, name: str, dest: Path) -> bool:
        """One asset into dest; False when the release has no such asset."""
        if self.assets_from is not None:
            src = self.assets_from / tag / name
            if not src.is_file():
                return False
            shutil.copyfile(src, dest)
            return True
        if self.offline:
            raise CorpusError(f"{tag}: {name} is not in the cache and the cache is offline")
        url = f"https://github.com/{self.repo}/releases/download/{tag}/{name}"
        req = urllib.request.Request(url, headers={"User-Agent": "xenogears-state-compat"})
        try:
            with urllib.request.urlopen(req, timeout=120) as r, open(dest, "wb") as f:
                shutil.copyfileobj(r, f)
        except urllib.error.HTTPError as error:
            if error.code == 404:
                return False
            raise CorpusError(f"{tag}: downloading {name}: {error}") from error
        except (urllib.error.URLError, OSError) as error:
            raise CorpusError(f"{tag}: downloading {name}: {error}") from error
        return True

    def _api_digest(self, tag: str, name: str) -> str | None:
        """GitHub's own SHA-256 of a release asset (the API's "digest"), when it gives one."""
        if self.assets_from is not None:
            d = self.assets_from / tag / "digests.json"
            if d.is_file():
                try:
                    digests = json.loads(d.read_text(encoding="utf-8"))
                except (UnicodeDecodeError, json.JSONDecodeError) as error:
                    raise CorpusError(f"{tag}: {d.name} is not valid UTF-8 JSON") from error
                if not isinstance(digests, dict):
                    raise CorpusError(f"{tag}: {d.name} must contain a JSON object")
                digest = digests.get(name, "")
                if not isinstance(digest, str):
                    raise CorpusError(f"{tag}: {d.name} digest for {name} must be a string")
                return digest.removeprefix("sha256:") or None
            return None
        if self.offline:
            return None
        url = f"https://api.github.com/repos/{self.repo}/releases/tags/{tag}"
        req = urllib.request.Request(url, headers={"User-Agent": "xenogears-state-compat",
                                                   "Accept": "application/vnd.github+json"})
        try:
            with urllib.request.urlopen(req, timeout=60) as r:
                data = json.load(r)
        except (urllib.error.URLError, OSError, ValueError):
            return None
        for a in data.get("assets") or []:
            if a.get("name") == name and str(a.get("digest") or "").startswith("sha256:"):
                return a["digest"][7:]
        return None

    def tarball(self, tag: str, expect: str | None = None, local: Path | None = None) -> Path:
        """The verified tarball of a release (local: a file to take it from, with FILE.sha256 beside it)."""
        name = tarball_name(tag)
        folder = self.root / tag
        path = folder / name
        with self.lock:
            record = folder / "verified.json"
            if local is None and path.is_file():
                try:
                    done = json.loads(record.read_text()) if record.is_file() else None
                except (OSError, UnicodeDecodeError, json.JSONDecodeError):
                    done = None
                digest = done.get("sha256") if isinstance(done, dict) else None
                if isinstance(digest, str) and digest == sha256(path) and (expect is None or digest == expect):
                    return path
            folder.mkdir(parents=True, exist_ok=True)
            tmp = Path(tempfile.mkdtemp(prefix=".fetch-", dir=folder))
            try:
                if local is not None:
                    shutil.copyfile(local, tmp / name)
                    side = local.with_name(local.name + ".sha256")
                    has_sum = side.is_file()
                    if has_sum:
                        shutil.copyfile(side, tmp / f"{name}.sha256")
                    api = None
                else:
                    if not self._fetch(tag, name, tmp / name):
                        raise CorpusError(f"{tag}: the release has no {name}")
                    has_sum = self._fetch(tag, f"{name}.sha256", tmp / f"{name}.sha256")
                    api = self._api_digest(tag, name)
                got = sha256(tmp / name)
                checks = []
                if has_sum:
                    text = (tmp / f"{name}.sha256").read_text()
                    if text != f"{got}  {name}\n":
                        if local is not None:
                            raise CorpusError(f"{tag}: {local} does not match {side}")
                        raise CorpusError(f"{tag}: {name} does not match its published {name}.sha256")
                    checks.append("sha256 asset")
                if api is not None:
                    if api != got:
                        raise CorpusError(f"{tag}: {name} is not the asset GitHub has (digest {api[:12]}...)")
                    checks.append("GitHub digest")
                if expect is not None:
                    if expect != got:
                        raise CorpusError(f"{tag}: {name} is {got[:12]}..., the corpus was made from {expect[:12]}...")
                    checks.append("corpus manifest")
                if not checks:
                    self.notes.append(f"{tag}: {name} has no published SHA-256: used unverified")
                for f in tmp.iterdir():
                    f.replace(folder / f.name)
                write_json(record, {"sha256": got, "checked": checks, "asset": name})
                return path
            finally:
                shutil.rmtree(tmp, ignore_errors=True)

    def unpacked(self, tag: str, expect: str | None = None, local: Path | None = None) -> Path:
        """The release's folder, unpacked from its verified tarball (again when the tarball changed)."""
        path = self.tarball(tag, expect, local)
        digest = json.loads((self.root / tag / "verified.json").read_text())["sha256"]
        return self.unpack(tag, path, digest)

    def unpack(self, tag: str, path: Path, digest: str) -> Path:
        """A verified tarball of the release (its digest given) unpacked once into the cache, by its digest: the
        published one, or one the release kept in its corpus (release --build: another region's, of the same
        name)."""
        top = self.root / tag / f"unpacked-{digest[:16]}"
        folder = top / tarball_name(tag).removesuffix(".tar.gz")
        with self.lock:
            marker = top / ".complete"
            try:
                if folder.is_dir() and marker.is_file() and marker.read_text().strip() == digest:
                    return folder
            except (OSError, UnicodeDecodeError):
                pass
            shutil.rmtree(top, ignore_errors=True)
            (self.root / tag).mkdir(parents=True, exist_ok=True)
            tmp = Path(tempfile.mkdtemp(prefix=".unpack-", dir=self.root / tag))
            try:
                safe_extract(path, tmp, folder.name)
                (tmp / ".complete").write_text(digest + "\n")
                tmp.rename(top)
            finally:
                shutil.rmtree(tmp, ignore_errors=True)
        return folder

    def executable(self, release: str, executable: dict, corpus: Path | None = None) -> Path:
        """A corpus configuration's executable from its manifest record (corpus: the corpus' folder, where
        release --build kept the executables that are no asset)."""
        kind = executable.get("kind")
        kept = kept_files(executable)
        if kept and corpus is None:
            raise CorpusError(f"{release}: its executable is kept in its corpus, and no corpus was named")
        for rel, digest in kept:
            if not (corpus / rel).is_file():
                raise CorpusError(f"{release}: no {corpus / rel} (kept in its corpus: no asset has it)")
            if not digest or sha256(corpus / rel) != digest:
                raise CorpusError(f"{release}: {corpus / rel} changed since its corpus was made")
        if kind == "tarball" and kept:
            folder = self.unpack(executable["tag"], corpus / kept[0][0], kept[0][1])
            exe = folder / executable["path"]
        elif kind == "tarball":
            folder = self.unpacked(executable["tag"], executable.get("sha256"))
            exe = folder / executable["path"]
        elif kind == "kept":
            exe = corpus / kept[0][0]
        elif kind == "local":
            exe = Path(executable["path"])
        else:
            raise CorpusError(f"{release}: an executable of kind {kind!r}")
        if not exe.is_file():
            raise CorpusError(f"{release}: no {exe}")
        return exe


def safe_extract(tarball: Path, dest: Path, top: str) -> None:
    """A release tarball: one folder (top), folders and regular files only, no name outside it."""
    try:
        with tarfile.open(tarball) as archive:
            members = archive.getmembers()
            for m in members:
                parts = Path(m.name).parts
                if (not (m.isdir() or m.isfile()) or not parts or parts[0] != top or ".." in parts
                        or Path(m.name).is_absolute()):
                    raise CorpusError(f"{tarball.name}: {m.name!r} is not a file or folder under {top}/")
            archive.extractall(dest, members=members, filter="data")
    except (tarfile.TarError, EOFError) as error:
        raise CorpusError(f"{tarball.name}: not a release tarball ({error})") from error
    if not (dest / top).is_dir():
        raise CorpusError(f"{tarball.name}: missing root directory {top}/")


# ---- commands -------------------------------------------------------------------------------------------


def default_jobs() -> int:
    return max(1, int(os.environ.get("XG_YIELD_JOBS") or max(2, (os.cpu_count() or 4) // 4)))


def cmd_make(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(prog="state_corpus.py", description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("paths", nargs="+", type=Path, help="BUILD [BUILD ...] OUT_DIR")
    ap.add_argument("--release", help="the corpus' release name (default: OUT_DIR's name)")
    ap.add_argument("--canonical", action="store_true",
                    help="mark it a canonical release's (`release` does this for a release that passed the gate; "
                         "for a local stand-in of one)")
    ap.add_argument("--case", action="append", default=[], help="only this case (state_corpus.py list)")
    ap.add_argument("--jobs", type=int, default=default_jobs())
    ap.add_argument("--no-verify", action="store_true", help="do not load each slot back in its own build")
    ap.add_argument("--keep-going", action="store_true", help="file the cases that worked, list the others")
    ap.add_argument("--replace", action="store_true")
    ap.add_argument("--discs", type=Path, help="the folder holding the disc images (default bin/)")
    ap.add_argument("--region", choices=("us", "jp"), help="for a build without a schema to tell it")
    args = ap.parse_args(argv)
    if len(args.paths) < 2:
        ap.error("give BUILD [BUILD ...] OUT_DIR")
    out = args.paths[-1]
    try:
        builds = [b for p in args.paths[:-1] for b in resolve_builds(p, args.region)]
        find_cases(args.case)
        m = make_corpus(builds, out, args.release or out.name, args.case, args.jobs, args.discs, not args.no_verify,
                        args.canonical, {"kind": "builds", "paths": [str(p.absolute()) for p in args.paths[:-1]]},
                        args.keep_going, args.replace)
    except CorpusError as error:
        print(f"state_corpus: {error}", file=sys.stderr)
        return 1
    print(f"state_corpus: {len(m['cases'])} cases of {', '.join(m['configs'])} in {out} "
          f"({m['bytes'] / 1e6:.1f} MB, {m['seconds']} s)" + (f"; {len(m['failed'])} failed" if m["failed"] else ""))
    return 0


def cmd_list(argv: list[str]) -> int:
    for c in all_cases():
        safe = f"{c.safe:#x}" if c.safe > 0xFF else SAFE_NAMES[c.safe]
        region = f"[{c.region}] " if c.region else ""
        env = " ".join(f"{k}={v}" for k, v in c.env)
        print(f"{c.id:12} disc {c.disc}  save at {c.asked:5}  {safe:10}  {env:40}  {region}{c.why}")
    return 0


def cmd_check(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(prog="state_corpus.py check")
    ap.add_argument("corpus", type=Path)
    args = ap.parse_args(argv)
    problems = check_corpus(args.corpus)
    for p in problems:
        print(p)
    if not problems:
        m = read_manifest(args.corpus)
        print(f"state_corpus: {args.corpus}: {len(m['cases'])} cases of {', '.join(m['configs'])}, release "
              f"{m['release']}{' (canonical)' if m['canonical'] else ''}: intact")
    return 1 if problems else 0


def four_part_archive(builds: list[Build]) -> bool:
    """Whether the archive's selections all come from one four-part executable."""
    return len({b.exe for b in builds}) == 1 and all(b.both_releases for b in builds)


def other_build(tag: str, spec: str, cache: ReleaseCache) -> tuple[list[Build], list[tuple[str, Path | bytes]]]:
    """One --build of `release`: executables of the release that are no asset, and what its corpus keeps of them.

    FILE.tar.gz: the tag's Linux tarball (packaging/build_release.py --write-linux), its FILE.sha256 beside it
    and matching; unpacked in the cache by its digest; both engines; kept as executables/<region>/FILE
    (executables/us-jp/ for a four-part image) and FILE.sha256. [CONFIG=]DIR: a build folder, an install or an
    unpacked tarball
    (CONFIG: only that configuration of it); each configuration's executable and schema kept as
    executables/<config>/bin/ and share/xenogears-pc/, as an install lays them out: an executable with both
    engines under each configuration taken of it, with that engine's schema under that engine's name, where a
    run from there finds it. Every one must write portable slots."""
    config, eq, path = spec.partition("=")
    if not eq:
        config, path = "", spec
    given = Path(path)
    files: list[tuple[str, Path | bytes]] = []
    if given.name.endswith(".tar.gz"):
        if config:
            raise CorpusError(f"--build {spec}: a tarball supplies all its configurations: give it alone")
        if given.name != tarball_name(tag):
            raise CorpusError(f"--build {spec}: not {tag}'s Linux tarball ({tarball_name(tag)})")
        side = given.with_name(given.name + ".sha256")
        if not given.is_file() or not side.is_file():
            raise CorpusError(f"--build {spec}: no such tarball, or no {side.name} beside it")
        digest = sha256(given)
        if side.read_text() != f"{digest}  {given.name}\n":
            raise CorpusError(f"--build {spec}: it does not match its {side.name}")
        folder = cache.unpack(tag, given, digest)
        more = resolve_builds(folder)
        regions = sorted({b.region for b in more})
        four_part = four_part_archive(more)
        if len(regions) != 1 and not four_part:
            raise CorpusError(f"--build {spec}: engines of {' and '.join(regions)} in one tarball")
        kept_region = "us-jp" if four_part else regions[0]
        kept = f"{KEPT}/{kept_region}/{given.name}"
        for b in more:
            b.source = {"executable": b.executable_record(kind="tarball", tag=tag, sha256=digest, kept=kept,
                                                          path=str(b.exe.relative_to(folder)))}
        files += [(kept, given), (kept + ".sha256", side)]
    else:
        more = resolve_builds(given)
        if config:
            more = [b for b in more if b.config == config]
            if not more:
                raise CorpusError(f"--build {spec}: that folder holds {', '.join(b.config for b in resolve_builds(given))}")
        for b in more:
            if b.schema is None:
                raise CorpusError(f"--build {spec}: {b.exe} has no state schema beside it")
            data = b.schema.read_bytes()
            packed = sc.schema_file(data) if b.schema.name.endswith(".json") else data
            rel = f"{KEPT}/{b.config}"
            name = ENGINES[b.engine] if b.both else b.exe.name  # (the name its engine looks for its schema under)
            if b.both_releases and b.region == "jp":
                name += "-jp"
            exe, schema = f"{rel}/bin/{b.exe.name}", f"{rel}/share/{PACKAGE}/{name}.xgschema"
            b.source = {"executable": b.executable_record(
                kind="kept", path=exe, sha256=sha256(b.exe),
                schema={"path": schema, "sha256": hashlib.sha256(packed).hexdigest()})}
            files += [(exe, b.exe), (schema, packed)]
    for b in more:
        if portable_off(b.exe) or b.schema is None:
            raise CorpusError(f"--build {spec}: {b.exe.name} ({b.config}) writes no portable slots")
    return more, files


def keep_in_corpus(corpus: Path, keep: list[tuple[str, Path | bytes]], manifest: dict) -> None:
    """Keep the release binaries with the corpus and verify them against the manifest."""
    for rel, source in keep:
        dest = corpus / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        if isinstance(source, bytes):
            dest.write_bytes(source)
        else:
            shutil.copy2(source, dest)
    for config, info in manifest["configs"].items():
        for rel, digest in kept_files(info.get("executable")):
            if not (corpus / rel).is_file() or sha256(corpus / rel) != digest:
                raise CorpusError(f"{config}: {rel} is not what was given")
    manifest["bytes"] = sum(p.stat().st_size for p in corpus.rglob("*") if p.is_file())


def cmd_release(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(prog="state_corpus.py release",
                                 description="A release's corpus into CORPORA/TAG, from its Linux tarball; "
                                             "nothing for a release without portable slots.")
    ap.add_argument("tag")
    ap.add_argument("--tarball", type=Path, help="the release's Linux tarball (FILE.sha256 beside it), as the release "
                    "run made it; default: the published one, downloaded into the cache")
    ap.add_argument("--build", action="append", default=[], metavar="FILE.tar.gz|[CONFIG=]DIR",
                    help="more executables of the same release that are no asset, kept in its corpus: the tag's "
                         "Linux tarball (FILE.sha256 beside it), or a "
                         "folder (CONFIG=DIR: one configuration of it)")
    ap.add_argument("--corpora", type=Path, default=CORPORA)
    ap.add_argument("--cache", type=Path, default=CACHE)
    ap.add_argument("--assets-from", type=Path, help="rehearse with local release assets in DIR/<tag>/<asset>")
    ap.add_argument("--gate", action="store_true", help="file it only if state_compat.py passes both ways against "
                    "every earlier canonical release (exit 1 otherwise; the corpus goes to CORPORA/.rejected)")
    ap.add_argument("--sample", type=int, default=0, metavar="N", help="with --gate: only N cases per configuration "
                    "and direction of the releases between the first canonical one and the --full newest "
                    "(0: every case of every release)")
    ap.add_argument("--full", type=int, default=3, metavar="K", help="with --sample: how many of the newest releases "
                    "are loaded in full, as the first canonical one is (at least 1; default 3)")
    ap.add_argument("--max-older", type=int, default=0, metavar="M", help="with --gate: at most M evenly spaced "
                    "releases between the first canonical one and the --full newest (0: every earlier release)")
    ap.add_argument("--backward-recent", type=int, default=-1, metavar="B", help="with --gate: load the new release's "
                    "states backward only into the B newest earlier releases (-1: every checked release, 0: none)")
    ap.add_argument("--published", type=Path, metavar="FILE", help="with --gate: the tags of the public releases, a JSON "
                    "list, in place of asking GitHub")
    ap.add_argument("--defer-admission", action="store_true",
                    help="stage a passed release corpus until the published schemas have been registered")
    ap.add_argument("--case", action="append", default=[])
    ap.add_argument("--jobs", type=int, default=default_jobs())
    ap.add_argument("--discs", type=Path)
    ap.add_argument("--replace", action="store_true")
    ap.add_argument("--strict", action="store_true", help="fail when a case does not repeat in its own build "
                    "(default: left out of the corpus and listed in its manifest's failed)")
    args = ap.parse_args(argv)
    if args.defer_admission and not args.gate:
        ap.error("--defer-admission requires --gate")
    if (args.sample or args.max_older or args.backward_recent >= 0) and not args.gate:
        ap.error("--sample, --max-older and --backward-recent require --gate")
    if args.sample < 0 or args.full < 1 or args.max_older < 0 or args.backward_recent < -1:
        ap.error("--sample and --max-older take 0 or more, --full 1 or more, --backward-recent -1 or more")
    try:
        if args.gate and args.case:
            raise CorpusError("the release gate requires every corpus case")
        if args.gate and args.tarball and not args.tarball.with_name(args.tarball.name + ".sha256").is_file():
            raise CorpusError(f"the release gate requires {args.tarball.name}.sha256 beside the tarball")
        cache = ReleaseCache(args.cache, assets_from=args.assets_from)
        folder = cache.unpacked(args.tag, local=args.tarball)
        digest = json.loads((args.cache / args.tag / "verified.json").read_text())["sha256"]
        builds = resolve_builds(folder, region_default="us")
        four_part = four_part_archive(builds)
        if not four_part and (not builds or any(b.region != "us" for b in builds)):
            raise CorpusError(f"{args.tag}: the primary release tarball must contain US builds")
        name = tarball_name(args.tag)
        kept_region = "us-jp" if four_part else "us"
        kept_tarball = f"{KEPT}/{kept_region}/{name}"
        keep: list[tuple[str, Path | bytes]] = []
        if args.gate:
            keep.append((kept_tarball, args.cache / args.tag / name))
        for b in builds:
            b.source = {"executable": b.executable_record(kind="tarball", tag=args.tag, sha256=digest,
                                                          path=str(b.exe.relative_to(folder)))}
            if args.gate:
                b.source["executable"]["kept"] = kept_tarball
        off = [b for b in builds if portable_off(b.exe) or b.schema is None]
        if off:
            names = list(dict.fromkeys(b.exe.name for b in off))  # (an executable with both engines: named once)
            why = (f"{args.tag}: {', '.join(names)} "
                   f"write{'s' if len(names) == 1 else ''} no portable slots (XG_PORTABLE_SLOTS off, or no state schema)")
            if release_order(args.tag) >= release_order(FIRST_CANONICAL_RELEASE):
                raise CorpusError(why)
            print(f"state_corpus: {why}: no corpus written")
            return 0
        for spec in args.build:
            more, files = other_build(args.tag, spec, cache)
            twice = sorted({b.config for b in more} & {b.config for b in builds})
            if twice:
                raise CorpusError(f"--build {spec}: two builds of one configuration: {', '.join(twice)}")
            builds += more
            keep += files
        if args.gate:
            missing = RELEASE_CONFIGS - {b.config for b in builds}
            if missing:
                raise CorpusError(f"{args.tag}: the release gate needs builds for {', '.join(sorted(missing))}")
            published = (set(json.loads(args.published.read_text(encoding="utf-8"))) if args.published else
                         cache.published_tags() if args.assets_from is None else None)
            if published is not None:
                require_release_history(args.corpora, before=args.tag, published=published)
        dest = args.corpora / (f".{args.tag}.pending" if args.defer_admission else args.tag)
        if dest.exists() and not args.replace:
            raise CorpusError(f"{dest} exists (--replace makes it again)")
        staged = args.corpora / f".{args.tag}.made"
        shutil.rmtree(staged, ignore_errors=True)
        find_cases(args.case)
        m = make_corpus(builds, staged, args.tag, args.case, args.jobs, args.discs, True, False,
                        {"kind": "release", "tag": args.tag, "tarball": tarball_name(args.tag), "sha256": digest},
                        keep_going=not (args.gate or args.strict))
        keep_in_corpus(staged, keep, m)
        gate = None
        if args.gate:
            import state_compat
            gate = state_compat.run(args.corpora, new_corpus=staged, new_builds={b.config: b for b in builds},
                                    new_release=args.tag, cache=cache, jobs=args.jobs, discs=args.discs,
                                    work=args.cache / args.tag / "gate", sample=args.sample, full=args.full,
                                    max_older=args.max_older, backward_recent=args.backward_recent, published=published)
            gate.errors.extend(gate.uncovered + gate.left_out)
            m["gate"] = gate.summary()
            print(gate.line())
            if not gate.passed:
                m["canonical"] = False
                write_json(staged / "manifest.json", m)
                rejected = args.corpora / ".rejected" / f"{args.tag}-{int(time.time())}"
                rejected.parent.mkdir(parents=True, exist_ok=True)
                staged.rename(rejected)
                print(f"state_corpus: {args.tag} FAILS state-compat: corpus kept in {rejected}, not filed")
                return 1
        m["canonical"] = True
        write_json(staged / "manifest.json", m)
        install_corpus(staged, dest)
    except CorpusError as error:
        print(f"state_corpus: {error}", file=sys.stderr)
        return 1
    for n in cache.notes:
        print(f"state_corpus: note: {n}")
    for x in m["failed"]:
        print(f"state_corpus: left out: {x['why']}")
    status = "staged for admission" if args.defer_admission else "canonical"
    print(f"state_corpus: {args.tag}: {status}; {len(m['cases'])} cases of {', '.join(m['configs'])} in {dest} "
          f"({m['bytes'] / 1e6:.1f} MB, {m['seconds']} s)" + (f"; {len(m['failed'])} left out" if m["failed"] else "")
          + (f"; gate: {m['gate']['line']}" if gate else ""))
    return 0


def main(argv: list[str] | None = None) -> int:
    argv = sys.argv[1:] if argv is None else argv
    commands = {"list": cmd_list, "check": cmd_check, "release": cmd_release}
    if argv and argv[0] in commands:
        return commands[argv[0]](argv[1:])
    return cmd_make(argv)


if __name__ == "__main__":
    sys.exit(main())
