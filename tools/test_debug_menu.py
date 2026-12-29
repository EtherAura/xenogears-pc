#!/usr/bin/env python3
"""Check the debug picker and the heroes' menu after a load.

Arguments: build, new output directory, optional previous US build to save with.
"""

import json
import struct
import sys
from pathlib import Path

import statecheck


def save_modes(build, out, key):
    states = out / "states"
    states.mkdir(parents=True)
    env = dict(XG_FIELD="2", XG_PARTY="0", XG_STATE_DIR=str(states), XG_STATE_KEY=str(key),
               XG_STATE_SLOT_SAVE="980:1", XG_DUMP_RANGE="2000-2001")
    if statecheck.run_port(build, out, "us1", 1050, env):
        raise RuntimeError(f"Field did not start, see {out / 'port.log'}")
    schema = json.loads(statecheck.schema_text(next((states / "schemas").glob("*.xgschema")).read_bytes()))
    header, body = statecheck.read_state(states / "slot1.xgs")
    start = next(i for tag, i, size in statecheck.chunks(body) if tag == "mem.main.data")
    table = next(v for v in schema["variables"] if v["name"] == "gameModes")
    start += table["addr"] - schema["sections"]["main.data"][0]
    functions = {f["addr"]: f["name"] for f in schema["functions"]}
    modes = [functions[struct.unpack_from("<Q", body, start + i * (table["size"] // 7))[0] - header["image"]]
             for i in range(7)]
    return states, modes


def heroes(build, out, previous):
    key = out / "state.key"
    statecheck.test_key(key)
    states, modes = save_modes(build, out / "current", key)
    if previous:
        states, old_modes = save_modes(previous, out / "previous", key)
        if old_modes != modes:
            raise AssertionError(f"Saved mode functions changed from {old_modes} to {modes}")
    if modes[5] != "enterMenu":
        raise AssertionError(f"Older readers expect enterMenu in gameModes[5], found {modes[5]}")
    pad = out / "heroes.pad"
    pad.write_text("1550 0020\n1556 0000\n1670 0020\n1676 0000\n")
    env = dict(XG_STATE_DIR=str(states), XG_STATE_KEY=str(key), XG_STATE_SLOT_LOAD="1",
               XG_HERO_MENU="1100:62.2.4.1", XG_ARENA_LOG="1", XG_PAD_SCRIPT=str(pad),
               XG_DUMP_RANGE="2200-2201")
    result = statecheck.run_port(build, out / "load", "us1", 2100, env)
    log = (out / "load" / "port.log").read_text(errors="replace")
    if result or "Loaded slot 1" not in log or "heroes' menu: the kept game is back" not in log:
        raise AssertionError(f"Heroes did not return to the loaded game, see {out / 'load' / 'port.log'}")


def main(build, out, previous=None):
    out.mkdir(parents=True, exist_ok=False)
    pad = out / "picker.pad"
    pad.write_text("460 2000\n466 0000\n520 8000\n526 0000\n")
    frames = (440, 500, 560)
    env = dict(XG_BOOT_MODE="5", XG_PAD_SCRIPT=str(pad), XG_DUMP_PRESENT=str(out),
               XG_DUMP_RANGE=",".join(f"{n}-{n}" for n in frames))
    if statecheck.run_port(build, out, "us1", 565, env):
        raise RuntimeError(f"Menu did not start, see {out / 'port.log'}")
    first, next_choice, back = (statecheck.png_pixels_hash(out / f"present_{n:06}.png") for n in frames)
    if first == next_choice or back != first:
        raise AssertionError("Right and Left should show another menu name and then the first one again")
    heroes(build, out, previous)


if __name__ == "__main__":
    main(*(Path(arg).resolve() for arg in sys.argv[1:]))
