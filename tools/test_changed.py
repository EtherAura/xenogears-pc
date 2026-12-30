#!/usr/bin/env python3
"""tools/changed.py: the files a change touches, and the gates, port tests and tool tests that follow from them. A
small repository, a stand-in for ninja, and this repository's own rules; no build, disc or game."""

import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import changed  # noqa: E402


class Tree(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        for name, value in (("ROOT", self.root), ("TOOLS", self.root / "tools")):
            p = patch.object(changed, name, value)
            p.start()
            self.addCleanup(p.stop)

    def write(self, name: str, text: str = "") -> Path:
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        return path


class FileTests(Tree):
    def git(self, *args):
        subprocess.run(["git", "-c", "user.name=t", "-c", "user.email=t@example.invalid", "-c", "commit.gpgsign=false",
                        "-c", "core.hooksPath=/dev/null", *args], cwd=self.root, check=True, capture_output=True)

    def test_committed_staged_unstaged_and_new_files_since_the_fork(self):
        self.git("init", "-q", "-b", "main")
        for name in ("kept", "edited", "staged", "gone", "a name"):
            self.write(name, "1\n")
        self.git("add", "-A")
        self.git("commit", "-qm", "one")
        self.git("checkout", "-qb", "work")
        self.write("a name", "2\n")
        self.git("commit", "-qam", "two")
        self.git("checkout", "-q", "main")
        self.write("elsewhere", "1\n")  # main moves on: no part of this change
        self.git("add", "-A")
        self.git("commit", "-qm", "three")
        self.git("checkout", "-q", "work")
        self.write("edited", "2\n")
        self.write("staged", "2\n")
        self.git("add", "staged")
        self.write("new", "1\n")
        (self.root / "gone").unlink()
        self.assertEqual(changed.changed_files("main"), ["a name", "edited", "gone", "new", "staged"])
        with self.assertRaisesRegex(SystemExit, "merge-base HEAD nowhere"):
            changed.changed_files("nowhere")


class DependsTests(Tree):
    def test_a_tool_depends_on_what_it_imports_and_names_but_not_on_what_it_talks_about(self):
        tool = self.write("tools/a.py", '"""Like tools/talked.py."""\nimport b\n# as other.py does\nNAMES = "read.txt"\n')
        self.write("tools/b.py", "from c import x\nPATH = 'port/src/system/env.h'\n")
        self.write("tools/c.py", "x = 1\n")
        for f, on in (("tools/a.py", True), ("tools/b.py", True), ("tools/c.py", True), ("tools/read.txt", True),
                      ("port/src/system/env.h", True), ("tools/talked.py", False), ("tools/other.py", False),
                      ("tools/unread.txt", False), ("port/src/ui/env.h", False)):
            with self.subTest(file=f):
                self.assertEqual(changed.depends(tool, ["src/x.c", f]), f if on else None)

    def test_a_shell_tool_by_its_lines_without_the_comments(self):
        tool = self.write("tools/a.sh", "# see tools/talked.py\npython tools/run.py\n")
        self.assertIsNone(changed.depends(tool, ["tools/talked.py"]))
        self.assertEqual(changed.depends(tool, ["tools/run.py"]), "tools/run.py")


class PortTestTests(Tree):
    RUNS = {"menu": ("menutest", []), "menu-again": ("menutest", []), "sound": ("soundtest", []), "new": ("newtest", []),
            "unknown": ("nothing", []), "script": ("", ["tools/test_script.py"]), "played": ("xenogears", ["tools/play.py"]),
            "battle-speed": ("xenogears", [])}
    NINJA = """#!/bin/sh
case "$4 $5" in
"deps ") printf 'menu.o: #deps 2, deps mtime 1 (VALID)\\n    ../port/src/ui/menu.cpp\\n    ../port/src/ui/menu.h\\n\\n'
         printf 'sound.o: #deps 1, deps mtime 1 (VALID)\\n    ../port/src/spu/spu.c\\n    /usr/include/math.h\\n' ;;
"inputs menutest") printf 'menu.o\\n../port/src/ui/test/menutest.cpp\\n' ;;
"inputs soundtest") printf 'sound.o\\n' ;;
"inputs newtest") printf 'never-compiled.o\\n' ;;
*) exit 1 ;;
esac
"""

    def chosen(self, *files):
        ninja = self.write("bin/ninja", self.NINJA)
        ninja.chmod(0o755)
        for tool in ("test_script", "play"):
            self.write(f"tools/{tool}.py")
        with patch.dict(os.environ, {"PATH": f"{ninja.parent}:{os.environ['PATH']}"}):
            return changed.port_tests(self.root / "build", self.RUNS, list(files)) - {"new", "unknown"}

    def test_by_what_each_program_was_compiled_from(self):
        self.assertEqual(self.chosen("port/src/ui/test/menutest.cpp"), {"menu", "menu-again"})
        self.assertEqual(self.chosen("port/src/ui/menu.h"), {"menu", "menu-again", "played"})
        self.assertEqual(self.chosen("port/src/spu/spu.c"), {"sound", "played", "battle-speed"})
        self.assertEqual(self.chosen("engine/src/battle/x.c", "docs/x.md"), set())
        self.assertEqual(self.chosen("tools/test_script.py"), {"script"})
        self.assertEqual(self.chosen("tools/play.py"), {"played"})

    def test_a_program_ninja_does_not_know_always_runs_and_the_build_files_run_everything(self):
        self.chosen()
        with patch.dict(os.environ, {"PATH": f"{self.root / 'bin'}:{os.environ['PATH']}"}):
            self.assertEqual(changed.port_tests(self.root / "build", self.RUNS, ["docs/x.md"]), {"new", "unknown"})
            self.assertEqual(changed.port_tests(self.root / "build", self.RUNS, ["port/CMakeLists.txt"]), set(self.RUNS))


class RuleTests(unittest.TestCase):
    """The rules against this repository's own gates.sh and files."""

    def test_every_gate_named_is_one_of_gates_sh(self):
        text = (changed.TOOLS / "gates.sh").read_text()
        known = {re.sub(r"-(\$ver|us|jp)$", "", n) for n in
                 re.findall(r'(?:^|[ ;&|])(?:private_)?(?:gate|record|skip) "?([a-z][\w$-]*)', text, re.M)}
        named = " ".join([changed.ALWAYS, *changed.NIGHTLY, *(names for _, names in changed.RULES)]).split()
        self.assertEqual({n for n in named if re.sub(r"-(us|jp)$", "", n) not in known}, set())
        self.assertIn("port-tests", changed.gate_scripts())
        self.assertEqual(changed.gate_scripts('    gate "hostcheck-$ver" "$PY" tools/hostcheck.py --ver "$ver"\n'),
                         {"hostcheck": {changed.TOOLS / "hostcheck.py"}})

    def test_every_file_here_has_a_rule(self):
        p = subprocess.run(["git", "-C", str(changed.ROOT), "ls-files"], capture_output=True, text=True)
        if p.returncode != 0:
            self.skipTest("not a git checkout")
        without = {f for f in p.stdout.splitlines() if not any(re.match(r, f) for r, _ in changed.RULES)}
        self.assertLessEqual(without, {"requirements.txt"})  # (every tool runs on those packages: every gate)

    def test_a_change_runs_what_it_can_affect(self):
        chosen, left = changed.gates(["src/field/x.c"])
        self.assertLessEqual({"ninja", "check_bss", "port-tests", "port-jp", "both-engines", "fork-drift"}, set(chosen))
        self.assertFalse({"state-compat", "updater", "deb-package", "tool-tests"} & set(chosen))
        self.assertIn("state-compat", left)
        chosen, left = changed.gates(["port/src/system/savestate.c"])
        self.assertIn("state-compat", chosen)
        self.assertNotIn("state-compat", left)
        self.assertNotIn("ninja", chosen)
        chosen, _ = changed.gates(["port/src/ui/test/menutest.cpp"])
        self.assertEqual(set(chosen), {"envcheck", "port-tests", *changed.ALWAYS.split()})

    def test_the_full_attack_viewer_survey_is_nightly(self):
        for path in ("port/src/game/battle/preview.c", "port/src/extras/battle.cpp", "tools/state_corpus.py"):
            chosen, left = changed.gates([path])
            self.assertNotIn("attack-viewer", chosen)
            self.assertIn("attack-viewer", left)
        self.assertIn("attack-viewer", changed.gates(["tools/check_attack_viewer.py"])[0])

    def test_japanese_fights(self):
        for path in ("src/battle/b_800B3E04.c", "engine/src/battle/b_800B3E04.c", "include/battle/battle.h",
                     "engine/src/main/sprite.c", "include/pc_pad.h", "src/battle_debug_selector/s.c",
                     "config/jp/symbols/battle.txt", "port/src/extras/battle.cpp", "port/src/extras/battle_preview.c",
                     "port/src/game/battle/sweep.c", "port/src/system/pad.c", "tools/check_jp_fights.py",
                     "tools/state_corpus.py"):
            with self.subTest(path=path):
                self.assertIn("jp-fights", changed.gates([path])[0])
        for path in ("src/battling/b.c", "src/field/f.c", "port/src/ui/menu.cpp"):
            self.assertNotIn("jp-fights", changed.gates([path])[0])

    def test_text_and_state_changes_run_the_restart_check(self):
        for path in ("port/src/system/stateconvert.c", "port/src/system/gametext_font.c",
                     "port/src/system/secondtext.c", "port/src/ui/options.cpp",
                     "tools/state_corpus.py", "tools/state_sweep.py"):
            with self.subTest(path=path):
                self.assertIn("state-sweep", changed.gates([path])[0])

    def test_windows_program_and_build_inputs_run_windows_syntax(self):
        for name in ("port/src/system/a.c", "port/src/ui/b.cpp", "port/src/update/a.c",
                     "engine/include/a.h", "include/a.h",
                     "port/src/game/field/a.h", "port/third_party/lib/b.hpp", "port/cmake/mingw-w64-x86_64.cmake",
                     "port/CMakeLists.txt", "tools/build_windows.sh", "tools/windows_syntax.py"):
            self.assertIn("windows-syntax", changed.gates([name])[0], name)
        for name in ("port/src/ui/test/a.cpp", "port/third_party/lib/a.cpp", "src/main/a.c"):
            self.assertNotIn("windows-syntax", changed.gates([name])[0], name)

    def test_darwin_module_inputs_run_their_checks(self):
        for path in ("port/src/game/field/partychange.c", "port/src/game/battle/new.c",
                     "port/src/system/test/macos_modules/us-original/field.json"):
            with self.subTest(path=path):
                self.assertLessEqual({"darwin-plans", "darwin-link"}, set(changed.gates([path])[0]))
        for path in ("port/src/system/memory.c", "port/src/system/savestate.h",
                     "port/src/system/portmodules.h", "tools/darwin/sdk/libSystem.tbd"):
            with self.subTest(path=path):
                self.assertIn("darwin-link", changed.gates([path])[0])

    def test_a_tool_runs_its_gate_and_its_tests(self):
        chosen, _ = changed.gates(["tools/busywait.py"])
        self.assertLessEqual({"busywait", "tool-tests"}, set(chosen))
        self.assertFalse({"ninja", "port-tests", "hostcheck", "uninit"} & set(chosen))
        self.assertEqual(changed.tool_tests(["tools/busywait.py"]), {"test_busywait": "tools/busywait.py"})
        self.assertIn("uninit", changed.gates(["tools/uninit_allow.txt"])[0])

    def test_the_shared_checker_alone_does_not_request_a_four_part_build(self):
        for tool in ("tools/check_both_engines.py", "tools/xgrun.py"):
            with self.subTest(tool=tool):
                chosen, left = changed.gates([tool])
                self.assertIn("both-engines", chosen)
                self.assertNotIn("four-part-start", chosen)
                self.assertEqual(left["four-part-start"], tool)
        for tool in ("tools/state_compat.py", "tools/state_corpus.py"):
            with self.subTest(tool=tool):
                chosen, left = changed.gates([tool])
                self.assertIn("state-compat", chosen)
                self.assertNotIn("state-compat-four-part", chosen)
                self.assertEqual(left["state-compat-four-part"], tool)
        chosen, left = changed.gates(["tools/engine_part.py"])
        for gate in ("payload-four-part", "four-part-start", "state-compat-four-part"):
            self.assertIn(gate, chosen)
            self.assertNotIn(gate, left)

    def test_an_unknown_file_and_the_gates_themselves_run_everything(self):
        self.assertEqual(changed.gates(["busywait.md", "somewhere/new.c"]), (None, {"somewhere/new.c": "no rule in tools/changed.py"}))
        self.assertIsNone(changed.gates(["tools/gates.sh"])[0])
        self.assertEqual(changed.gates([]), ({}, {}))


if __name__ == "__main__":
    unittest.main()
