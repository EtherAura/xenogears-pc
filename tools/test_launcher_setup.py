#!/usr/bin/env python3
"""packaging/launcher_setup.py: the setup file a game launcher reads in the portable downloads.

The file names things of the game that its sources may change without it: environment switches, an exit status, files
in the save folder, the discs' serials. Each is looked up in the sources here. The packagers' own checks
(check_linux_release.py, check_windows_release.py) hold that the file is in their downloads."""

import json
import re
import subprocess
import sys
import unittest
from pathlib import Path

sys.dont_write_bytecode = True
root = Path(__file__).resolve().parents[1]
packaging = root / "packaging"
if not (packaging / "launcher_setup.py").is_file():
    packaging = root / "tools" / "publish" / "repo-port" / "packaging"
sys.path.insert(0, str(packaging))
import launcher_setup

EVERY = (("us",), ("jp",), ("us", "jp"))


def source(rel: str) -> str:
    return (root / rel).read_text(encoding="utf-8")


def setup(*releases: str) -> dict:
    return json.loads(launcher_setup.setup_file(releases))


class LauncherSetupTests(unittest.TestCase):
    def test_each_download_asks_for_the_discs_it_plays(self):
        serials = {"us": ("SLUS-00664", "SLUS-00669"), "jp": ("SLPS-01160", "SLPS-01161")}
        for releases in EVERY:
            with self.subTest(releases=releases):
                discs = setup(*releases)["inputs"]
                self.assertEqual([disc["id"] for disc in discs], ["disc1", "disc2"])
                for at, disc in enumerate(discs):
                    ids = [serials[release][at] for release in releases]
                    self.assertEqual(disc["check"]["ids"], ids)
                    self.assertEqual(disc["role"], "disc")
                    self.assertTrue(all(serial in disc["help"] for serial in ids), disc["help"])

    def test_the_first_disc_is_the_one_the_port_is_built_for(self):
        """SLUS_006.64 and SLPS_011.60 are the executables config/ splits."""
        for release in ("us", "jp"):
            serial = launcher_setup.RELEASES[release][1][0]
            name = f"{serial[:4]}_{serial[5:8]}.{serial[8:]}"
            self.assertIn(name, source(f"config/{release}/disc.yaml"))

    def test_a_label_names_the_kinds_the_launcher_would_otherwise_change(self):
        for disc in setup("us")["inputs"]:
            self.assertIn(".cue", disc["label"])
            self.assertIn(".chd", disc["label"])
            self.assertLessEqual({"cue", "bin", "chd"}, set(disc["formats"][0]["extensions"]))

    def test_the_game_reads_what_it_is_started_with(self):
        switches = {line.split()[0] for line in source("port/src/system/env_switches.txt").splitlines()
                    if line.startswith("XG_")}
        settings = re.search(r"^XG_<key> ", source("port/src/system/env_switches.txt"), re.M)
        self.assertIsNotNone(settings)
        start = setup("us")["start"]
        self.assertEqual(start["env"], {"XG_DATA_DIR": "{data}", "XG_DISC": "{input:disc1}",
                                        "XG_DISC2": "{input:disc2}"})
        self.assertIn("XG_DATA_DIR", switches)
        self.assertIn('SDL_getenv("XG_DATA_DIR")', source("port/src/system/settings.c"))
        for key in ("disc", "disc2"):  # settings, which XG_<KEY> overrides for a run
            self.assertRegex("".join(source(f"port/src/{name}") for name in ("main.c", "cd/swap.c")),
                             rf'settingsGet\("{key}"\)')
        self.assertEqual(start["program"], ["xenogears.exe", "bin/xenogears"])

    def test_play_opens_the_game_and_the_menu_is_optional(self):
        main = source("port/src/main.c")
        self.assertIn('SDL_strcmp(argv[1], "--menu")', main)
        self.assertIn('settingsBool("menu_on_startup", 0)', main)
        for releases in EVERY:
            with self.subTest(releases=releases):
                manifest = setup(*releases)
                self.assertEqual(manifest["start"]["opens"], "game")
                self.assertFalse(manifest["start"].get("args"))
                self.assertNotIn("config", manifest, "writing settings.ini can skip first-run setup")
                menu = next(row for row in manifest["settings"] if row["id"] == "startup_menu")
                self.assertEqual(menu["in"], "args")
                self.assertEqual([choice["args"] for choice in menu["choices"]], [[], ["--menu"]])

    def test_the_exit_status_it_explains_is_the_games(self):
        self.assertEqual(list(setup("us")["exit_codes"]), re.findall(r"^#define MAIN_EXPLAINED (\d+)$",
                                                                     source("port/src/main.c"), re.M))

    def test_the_saves_are_the_games_files(self):
        saves = setup("us")["saves"]
        # Backups are matched by position. Preserve the existing slots when adding new ones.
        self.assertEqual(saves[:6], ["{data}/card1.mcd", "{data}/card2.mcd", "{data}/settings.ini",
                                     "{data}/states", "{data}/bestiary*.txt", "{data}/settings.ini.bookmarks"])
        self.assertTrue(all(path.startswith("{data}/") and ".." not in path for path in saves), saves)
        held = "".join(source(f"port/src/{name}") for name in ("card/image.c", "system/settings.c", "system/statefile.c",
                                                               "extras/bestiary_record.c", "system/gameid.c",
                                                               "extras/shell.cpp"))
        for written in ("card%d.mcd", '"settings.ini"', '"states/', 'gameRecordPath("bestiary", id)', '"%s-%08x.txt"',
                        '".bookmarks"'):
            self.assertIn(written, held)
        self.assertNotIn("state.key", " ".join(saves), "the key is this copy's alone")

    def test_the_updater_knows_the_launcher(self):
        self.assertIn('SDL_getenv("RECOMPLAUNCHER")', source("port/src/update/update_check.c"))

    def test_it_prints_the_file(self):
        def run(*args):
            return subprocess.run([sys.executable, "-I", "-B", packaging / "launcher_setup.py", *args], capture_output=True)
        for releases in EVERY:
            self.assertEqual(run(*releases).stdout, launcher_setup.setup_file(releases))
        self.assertEqual(run("jp", "us").stdout, launcher_setup.setup_file(("us", "jp")))
        self.assertNotEqual(run().returncode, 0)
        self.assertNotEqual(run("eu").returncode, 0)


if __name__ == "__main__":
    unittest.main()
