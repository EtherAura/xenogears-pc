#!/usr/bin/env python3
"""recomplauncher.json, the setup file at the top of the portable downloads.

    python packaging/launcher_setup.py [us] [jp]    prints the file for a download of those releases

RecompLauncher (https://github.com/elripalda/RecompLauncher) installs and updates games from their release
downloads. With this file in the Windows .zip, the Linux tarball and the Steam Deck's archive, it asks the player
for their discs, checks each by its serial, starts the game with them, keeps everything the game writes in the
folder it gives it, and knows which of those files to back up. The file is only read by that launcher: the game
never opens it, and a download unpacked by hand plays as it does without it. The installer, the .deb and the other
packages hold none; the launcher does not take them.

What the file relies on in the game:

  XG_DATA_DIR        the save folder of a run (port/src/system/settings.h userFolder), here the launcher's {data}
  XG_DISC, XG_DISC2  the discs of a run (port/src/cd/swap.c)
  exit status 3      the game showed why the graphics card could not start (port/src/main.c MAIN_EXPLAINED)

The launcher also sets RECOMPLAUNCHER=1, and the game's own updater then stays out of its way
(port/src/update/update_check.h updateByLauncher).

The file's rules are in the launcher's developer guide and its JSON schema, which "$schema" names. Two of them are
easy to break: an entry of "saves" that moves must stay at its place in the list, since the launcher matches a
player's backups to it by position; and a disc label must name .cue and .chd, or the game gets a .cue's first .bin
and a .chd is unpacked first.

state.key is not in "saves" on purpose: it lets this copy load its own save states as they are, and is meant for
nobody else (port/src/system/statefile.c). Without it a restored save state is converted as it loads.

Pass the menu choice as an argument. Writing settings.ini before the first run can make the game think the
player has already been through setup. No argument leaves the player's in-game choice in effect.
"""
from __future__ import annotations

import json
import sys

NAME = "recomplauncher.json"
RELEASES = {"us": ("the USA release", ("SLUS-00664", "SLUS-00669")),
            "jp": ("the Japanese release", ("SLPS-01160", "SLPS-01161"))}


def disc(number: int, releases: tuple[str, ...]) -> dict:
    """What the launcher asks for as disc number (1 or 2)."""
    held = [(RELEASES[release][0], RELEASES[release][1][number - 1]) for release in releases]
    return {"id": f"disc{number}", "label": f"Disc {number} (.cue, .bin or .chd)", "role": "disc",
            "help": f"Your image of Xenogears disc {number}: "
                    + " or ".join(f"{name} ({serial})" for name, serial in held) + ".",
            "formats": [{"type": "file", "extensions": ["cue", "bin", "iso", "img", "chd"]}],
            "check": {"ids": [serial for _, serial in held]}}


def setup_file(releases: tuple[str, ...]) -> bytes:
    """The file's bytes for a download whose executable plays these releases ("us", "jp" or both)."""
    return (json.dumps({
        "$schema": "https://recomplauncher.com/schema/recomplauncher.json",
        "format": 1,
        "repo": "EtherAura/xenogears-pc",
        "inputs": [disc(1, releases), disc(2, releases)],
        "start": {
            "program": ["xenogears.exe", "bin/xenogears"],
            "opens": "game",
            "env": {"XG_DATA_DIR": "{data}", "XG_DISC": "{input:disc1}", "XG_DISC2": "{input:disc2}"},
        },
        "settings": [{
            "id": "startup_menu", "label": "Pre-game menu", "in": "args",
            "help": "Open the game's menu before playing to choose a preset, engine or other settings.",
            "choices": [{"label": "Use the game's setting", "args": []},
                        {"label": "Always show", "args": ["--menu"]}],
        }],
        "folders": {"logs": [{"path": "{data}"}]},
        "exit_codes": {"3": "Xenogears could not start with this graphics card or its driver. It needs a Vulkan "
                            "driver: updating the graphics driver often helps."},
        "saves": ["{data}/card1.mcd", "{data}/card2.mcd", "{data}/settings.ini", "{data}/states",
                  "{data}/bestiary*.txt", "{data}/settings.ini.bookmarks"],
    }, indent=2) + "\n").encode()


if __name__ == "__main__":
    if not sys.argv[1:] or any(release not in RELEASES for release in sys.argv[1:]):
        sys.exit("usage: launcher_setup.py [us] [jp]")
    sys.stdout.write(setup_file(tuple(release for release in RELEASES if release in sys.argv[1:])).decode())
