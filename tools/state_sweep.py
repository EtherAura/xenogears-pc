#!/usr/bin/env python3
"""Save, restart and load with translated text and optional settings.

    tools/yield.sh python tools/state_sweep.py build/pc/gates-pie* [--full]

Use position-independent builds. The short run covers four fields that save
during dialogue, a battle, a generated text pack, a field and battle with
the options on, and pictures before and while holding the second language.
--full repeats every state_corpus case with each setting.
--case replays a printed name, even one outside the short run. For example,
--case pack/us-original/f240 --case second/jp-enhanced.
These are same-build checks. Keep the temporary packs and slots out of the
release history, which is also read by versions predating these options.
"""
from __future__ import annotations

import argparse
import concurrent.futures
import re
import shutil
import sys
import tempfile
import time
from dataclasses import replace
from pathlib import Path

import state_corpus as cs
import statecheck as sc
from state_compat import Randomised

SAMPLE = {
    "other": ["f4", "f406", "f423", "f389", "b-foot"],
    "pack": ["f4"],
    "extras": ["f4", "b-foot"],
}
TEXT = ("DIALOGUE", "NAMES", "MENUS", "BATTLE")
PROFILES = [*SAMPLE, "second"]
EXTRAS = """
ASPECT=16:9 EXPANDED_VERTICAL=1 TURN_ORDER=2 ENEMY_INFO=always BATTLE_CAMERA=1 FREE_CAMERA=1
DEATHBLOW_HINTS=1 TEXT_SPEED=2 TEXT_AUTO_ADVANCE=3 ORIGINAL_BUG_FIXES=1 DIALOGUE_BACKLOG=1
AUTO_RUN=1 PARTY_CHANGE_ANYWHERE=1 UNINTERRUPTED_COMBOS=1 BATTLE_RETRY=1 EQUIP_PAGES=1
CHEST_MESSAGES=1 REWIND=1 DIFFICULTY=hard ENCOUNTER_RATE=200 ACHIEVEMENTS=casual
LIGHTING=strong SHADOWS=strong DEPTH_OF_FIELD=strong FOG=strong GLOW=strong REFLECTIONS=strong
LIGHT_SHAFTS=strong PARTICLES=strong PARTICLES_PLACE=on CLOUD_SHADOWS=strong LAMP_SHADOWS=strong
LEAF_SHADOWS=strong METAL_SHEEN=strong WATER_GLINTS=strong VIGNETTE=strong COLOR_GRADE=strong
MATTE_CHARACTERS=strong MATTE_ENVIRONMENTS=strong FIRST_PERSON_LOOK=1 CUTSCENE_SUBTITLES=1
EXP_MULTIPLIER=2 GOLD_MULTIPLIER=2
"""


def settings(profile: str, region: str, packs: Path, discs: Path | None) -> dict[str, str]:
    other = "jp" if region == "us" else "us"
    if profile == "extras":
        env = dict(("XG_" + item).split("=", 1) for item in EXTRAS.split())
        if region == "us":
            env.update(XG_JAPANESE_BATTLE_VOICES="1", XG_JAPANESE_CUTSCENE_AUDIO="1")
            for d in "12":
                env[f"XG_JAPANESE_DISC{d}"] = str(cs.disc_path("jp", d, discs))
        return env
    source = "other" if profile == "other" else f"pack:swap-{region}"
    env = {f"XG_TEXT_{category}": source for category in TEXT}
    env.update(XG_TEXT_SECOND="disc", XG_PACK_DIR=str(packs))
    for d in "12":
        env[f"XG_TEXT_OTHER_DISC{d}"] = str(cs.disc_path(other, d, discs))
    return env


def make_pack(build: cs.Build, work: Path, discs: Path | None) -> None:
    """Export the player's discs once per region. Swap letters, preserving
    lengths, command arguments and the keys and sizes of the windows."""
    region = build.region
    dest = work / "packs" / f"swap-{region}"
    if dest.exists():
        return
    out = work / f"export-{region}"
    source = out / "packs"
    source.mkdir(parents=True)
    env = {"XG_TEXT_EXPORT": "this", "XG_PACK_DIR": str(source),
           "XG_DISC2": str(cs.disc_path(region, "2", discs))}
    code = build.play(out, cs.disc_path(region, "1", discs), 500, env)
    log = (out / "port.log").read_text(errors="replace")
    files = list(source.glob("*/pack.ini"))
    if code or len(files) != 1 or "gametext: export done:" not in log:
        raise cs.CorpusError(f"{region} text export failed (exit {code}, see {out / 'port.log'})")
    dest.mkdir(parents=True)
    (dest / "pack.ini").write_text(re.sub(r"(?m)^name=.*", f"name=swap-{region}", files[0].read_text()))
    table = str.maketrans("aeioあいうえ", "eaoiいあえう")
    for path in files[0].parent.glob("*.txt"):
        lines = path.read_text().split("\n")
        for i, line in enumerate(lines):
            if not line.startswith(("@@", "#")):
                lines[i] = "".join(part if part.startswith("<") else part.translate(table)
                                   for part in re.split(r"(<[^>]*>)", line))
        (dest / path.name).write_text("\n".join(lines))
    if (dest / "field.txt").read_bytes() == (files[0].parent / "field.txt").read_bytes():
        raise cs.CorpusError(f"{region}: no dialogue changed in the generated pack")


def text_slot(slot: Path, profile: str) -> int:
    """Require actual translated text. The second language has a stable line
    identity for the other disc, whereas a pack can reuse the same words."""
    header, body = sc.read_state(slot)
    sizes = {tag: n for tag, _, n in sc.chunks(body)}
    if not sizes.get("gametext.bytes"):
        raise cs.CorpusError("the slot contains no translated text")
    if "gametextlines.entries" not in sizes or bool(sizes["gametextlines.entries"]) != (profile == "other"):
        raise cs.CorpusError(f"unexpected saved lines for {profile} dialogue")
    return header["vblank"]


def replay(build: cs.Build, case: cs.Case, profile: str, work: Path, discs: Path | None) -> str:
    env = {**case.boot_env(), **settings(profile, build.region, work / "packs", discs)}
    folder = work / profile / build.config / case.id
    rec = cs.make_case(build, replace(case, env=tuple(env.items())), folder, discs, verify=True)
    if rec["verified"]["how"] != "converted":
        raise cs.CorpusError("loaded raw, the conversion guard did not run")
    if case.id == "f4" and profile != "extras":
        text_slot(folder / "out" / "slot1.xgs", profile)
    shutil.rmtree(folder)
    return f"converted at {rec['vblank']}, {rec['invariants']['lines']}+{rec['sweep']['lines']} lines"


def second_language(build: cs.Build, work: Path, discs: Path | None) -> str:
    """Save while two windows are printing in field 40. Hold T to see the
    disc's words now and again after the windows have advanced."""
    from PIL import Image

    folder = work / "second" / build.config
    states = folder / "states"
    states.mkdir(parents=True)
    key = folder / "state.key"
    sc.test_key(key)
    # While printing, sample on the four-vblank cadence shared by both
    # releases. JP Original does not present a picture at 785.
    frames = (756, 768, 776, 784, 796, 939, 970)
    script = folder / "ui.txt"
    script.write_text("v786 hold T 60\nv940 hold T 60\n20 shot held\n80 shot later\n")
    env = settings("other", build.region, work / "packs", discs)
    env.update(XG_STATE_DIR=str(states), XG_STATE_KEY=str(key), XG_STATE_LOG="1",
               XG_TEXT_LOG="1", XG_RUN_LOG="1", XG_UI_SCRIPT=str(script), XG_UI_LANGUAGE="en",
               XG_US_CONTROLS_JP="1", XG_DISC2=str(cs.disc_path(build.region, "2", discs)),
               XG_DUMP_RANGE=",".join(f"{v}-{v}" for v in frames))

    def pictures(label: str, **slot: str) -> dict:
        out = folder / label
        dump = out / "dump"
        dump.mkdir(parents=True)
        code = build.play(out, cs.disc_path(build.region, "1", discs), 1000,
                          {**env, **slot, "XG_DUMP_PRESENT": str(dump)})
        log = (out / "port.log").read_text(errors="replace")
        if code or "xenogears: quit" not in log:
            raise cs.CorpusError(f"{label} exited {code}: {cs.state_failure_detail(log, code)}")
        if label == "whole":
            saved = states / "slot1.xgs"
            if "State saved (slot 1)" not in log or not saved.is_file() or cs.slot_engine(saved) != build.engine:
                raise cs.CorpusError("no save by the requested engine")
            if not 752 <= text_slot(saved, "other") < frames[0]:
                raise cs.CorpusError("the two windows were not saved while printing")
        elif not re.search(r"(?m)^state: Loaded slot 1", log) or not re.search(
                r", converted from |^state: converting ", log, re.M):
            raise cs.CorpusError("no converted load of slot 1")
        opens = re.findall(r"second language's line open \(vblank (\d+)", log)
        if opens != ["787", "941"]:
            raise cs.CorpusError(f"{label}: the second language opened at {opens}, expected 787 and 941")
        result = {}
        for name in [*(f"present_{v:06d}" for v in frames), "held", "later"]:
            path = dump / f"{name}.png"
            if not path.is_file():
                raise cs.CorpusError(f"{label}: missing {path.name}")
            with Image.open(path) as pic:
                # The wall-clock save/load notices in the top left differ.
                image = pic.convert("RGB")
                image.paste(0, (0, 0, pic.width * 360 // 960, pic.height * 110 // 720))
                image.paste(0, (0, 0, pic.width, pic.height * 36 // 720))
                result[name] = image.size, image.tobytes()
        return result

    whole = pictures("whole", XG_FIELD="40", XG_STATE_SLOT_SAVE="752:1")
    again = pictures("again", XG_STATE_SLOT_LOAD="0:1")
    if whole["held"] == whole["present_000784"] or whole["later"] == whole["present_000939"]:
        raise cs.CorpusError("holding T did not change the picture")
    different = [name for name in whole if whole[name] != again[name]]
    if different:
        raise cs.CorpusError(f"pictures differ after a load: {', '.join(different)}")
    shutil.rmtree(folder)
    return f"second language opened twice, {len(whole)} pictures identical"


def run(args, work: Path) -> int:
    started = time.monotonic()
    builds = [b for path in args.build for b in cs.resolve_builds(path)]
    if not builds:
        raise cs.CorpusError("no build selected")
    if len({b.config for b in builds}) != len(builds):
        raise cs.CorpusError("two builds of one configuration")
    # Check every name before exporting a pack or starting any game.
    selected = {}
    for profile in args.profile:
        for b in builds:
            if profile == "second":
                selected[f"second/{b.config}"] = (b, profile, None)
                continue
            for case in cs.find_cases([] if args.full or args.case else SAMPLE[profile], b.region):
                selected[f"{profile}/{b.config}/{case.id}"] = (b, profile, case)
    if args.case:
        missing = set(args.case) - selected.keys()
        if missing:
            raise cs.CorpusError(f"unknown sweep case: {', '.join(sorted(missing))}")
        selected = {name: selected[name] for name in args.case}
    if why := sc.randomisation_off():
        raise cs.CorpusError(f"address randomisation off: {why}")
    for region in ("us", "jp"):
        for d in "12":
            image = cs.disc_path(region, d, args.discs)
            if not image.is_file():
                raise cs.CorpusError(f"missing disc: {image}")
    randomised = Randomised()
    for build in builds:
        profiles = {p for b, p, _ in selected.values() if b is build}
        if not profiles:
            continue
        if not build.schema or not sc.position_independent(build.exe):
            raise cs.CorpusError(f"{build.config} needs its schema and a position-independent executable (XG_PIE=ON)")
        if "pack" in profiles:
            make_pack(build, work, args.discs)
        build.runner = randomised.runner(build)
        build.image_id()
    failed = 0
    tasks = {}
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        for name, (b, profile, case) in selected.items():
            if case is None:
                tasks[pool.submit(second_language, b, work, args.discs)] = name
            else:
                tasks[pool.submit(replay, b, case, profile, work, args.discs)] = name
        for task in concurrent.futures.as_completed(tasks):
            try:
                detail = task.result()
                print(f"ok   {tasks[task]}: {detail}", flush=True)
            except cs.CorpusError as error:
                print(f"FAIL {tasks[task]}: {error}", flush=True)
                failed += 1
    total = len(tasks)
    print(randomised.line())
    problems = randomised.problems()
    for problem in problems:
        print(f"FAIL {problem}")
    print(f"state-sweep: {total - failed}/{total} after restart, {len(problems)} address errors "
          f"({time.monotonic() - started:.1f} s)")
    return int(bool(failed or problems))


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("build", type=Path, nargs="+")
    ap.add_argument("--discs", type=Path, help="folder holding the disc images (default bin/)")
    ap.add_argument("--work", type=Path, default=cs.ROOT / "build" / "state-sweep")
    ap.add_argument("--jobs", type=int, default=cs.default_jobs())
    ap.add_argument("--profile", action="append", choices=PROFILES, help="only this set (repeatable)")
    ap.add_argument("--full", action="store_true", help="every corpus scene in each set")
    ap.add_argument("--case", action="append", help="only this printed SET/CONFIG/CASE or second/CONFIG (repeatable)")
    args = ap.parse_args()
    args.profile = list(dict.fromkeys(args.profile or PROFILES))
    if args.jobs < 1:
        ap.error("--jobs must be positive")
    args.work.mkdir(parents=True, exist_ok=True)
    work = Path(tempfile.mkdtemp(dir=args.work.absolute()))
    try:
        status = run(args, work)
    except cs.CorpusError as error:
        print(f"state-sweep: FAIL {error}", file=sys.stderr)
        status = 1
    if status:
        print(f"state-sweep: kept failed runs under {work}", file=sys.stderr)
    else:
        shutil.rmtree(work)
    return status


if __name__ == "__main__":
    sys.exit(main())
