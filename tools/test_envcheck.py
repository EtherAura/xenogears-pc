#!/usr/bin/env python3
"""tools/envcheck.py's rules on small sources: what counts as a name, a read and a family, and
what fails. The repository's own sources are the gate's (tools/gates.sh envcheck), not these.

    python tools/test_envcheck.py
"""

from __future__ import annotations

import sys
import tempfile
import tokenize
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import envcheck  # noqa: E402

REGISTRY = """\
# a comment
XG_<key>          player    text   a setting's override
XG_ANDROID_NAME_<fd> handoff text  a descriptor's name
XG_FLAGGED        developer flag   a flag
XG_HOOK           test      flag   a test hook
XG_LEVELLED       developer level  a level
XG_NUMBERED       developer int    a number
XG_TOOLISH        tool      path   a tool's
XG_WORDS          developer text   some text
"""


def scan_of(files: dict[str, str], tools: dict[str, str] | None = None) -> envcheck.Scan:
    """A Scan of program C files (and tools' Python) given by path and text, as scan_tree makes it."""
    scan = envcheck.Scan()
    for path, text in files.items():
        envcheck.scan_c(path, text, scan, program=True)
        if envcheck.SETTINGS_CALL.search(text) and "/test/" not in path:
            scan.called_keys.update(envcheck.SETTINGS_KEY_ARG.findall(text))
            for _, lit in envcheck.c_tokens(text)[1]:
                if envcheck.KEY.fullmatch(lit):
                    scan.keys.add(lit)
    for path, text in (tools or {}).items():
        envcheck.scan_python(path, text, scan)
    return scan


def problems(files, tools=None, registry=REGISTRY, raw=None, *, full=False):
    rows, errors = envcheck.parse_registry(registry)
    return errors + envcheck.check(rows, scan_of(files, tools), full=full, raw_allowed=raw or {})


ENV = '#include "env.h"\n'


class Registry(unittest.TestCase):
    def test_parses(self):
        rows, errors = envcheck.parse_registry(REGISTRY)
        self.assertEqual(errors, [])
        self.assertEqual([r.name for r in rows][:2], ["XG_<key>", "XG_ANDROID_NAME_<fd>"])
        self.assertEqual(rows[1].prefix, "XG_ANDROID_NAME_")
        self.assertTrue(rows[0].settings)

    def test_refuses(self):
        _, errors = envcheck.parse_registry("XG_B developer flag b\nXG_A developer flag a\n"
                                            "XG_A developer flag again\nXG_C someone flag c\n"
                                            "XG_D developer bool d\nXG_E developer\nxg_f developer flag f\n")
        text = "\n".join(errors)
        for what in ("out of order", "listed twice", "class someone", "type bool", "expected NAME CLASS TYPE DOC",
                     "not an XG_ name"):
            self.assertIn(what, text)


class Names(unittest.TestCase):
    def names(self, s):
        return [(n, p) for _, n, p in envcheck.names_in(s)]

    def test_words(self):
        self.assertEqual(self.names("set XG_STATE_SAVE=12:a.xgs and XG_QUIT_AT"),
                         [("XG_STATE_SAVE", False), ("XG_QUIT_AT", False)])
        self.assertEqual(self.names("FAKE_XG_STATE XG_Mixed -DXG_DIST=ON set(XG_SOURCES a) #define XG_X 1"), [])

    def test_families(self):
        self.assertEqual(self.names("XG_ANDROID_NAME_%d"), [("XG_ANDROID_NAME_", True)])
        self.assertEqual(self.names("# XG_<KEY> overrides"), [("XG_", True)])
        self.assertEqual(self.names("XG_ANDROID_* and XG_"), [("XG_ANDROID_", True), ("XG_", True)])
        self.assertEqual(self.names("%XG_DISC% overrides"), [("XG_DISC", False)])


class Reads(unittest.TestCase):
    def uses(self, text, path="port/src/a.c"):
        scan = envcheck.Scan()
        envcheck.scan_c(path, text, scan, program=True)
        return [(u.name, u.accessor) for u in scan.uses]

    def test_accessors(self):
        text = ENV + ('int a = envFlag("XG_FLAGGED"); long b = envIntOf(SDL_getenv("XG_NUMBERED"), 3);\n'
                      'const char* c = getenv("XG_WORDS"); /* getenv("XG_NOT_READ") */\n'
                      'puts("XG_WORDS: bad"); setenv("XG_FLAGGED", "1", 1);\n')
        self.assertEqual(self.uses(text), [("XG_FLAGGED", "envFlag"), ("XG_NUMBERED", "envInt"),
                                           ("XG_WORDS", "getenv"), ("XG_WORDS", ""), ("XG_FLAGGED", "")])

    def test_directive_message(self):
        """A compiler message's names (#error "XG_FIXTURES: ...") are the build's, not reads."""
        text = '#ifndef XG_FIXTURES\n#error "XG_FIXTURES: the fixtures\' folder"\n#endif\n' \
               '# warning "XG_OLD is gone"\nconst char* a = "XG_WORDS";\n'
        self.assertEqual(self.uses(text), [("XG_WORDS", "")])

    def test_own_function(self):
        """An accessor's name in a file without env.h is that file's own function: a direct read."""
        self.assertEqual(self.uses('static int envFlag(const char* n);\nint a = envFlag("XG_FLAGGED");\n'),
                         [("XG_FLAGGED", "getenv")])

    def test_commented_env_include(self):
        path = "port/src/a.c"
        call = 'int a = envFlag("XG_FLAGGED");\n'
        text = "/*\n" + ENV + "*/\n" + call
        self.assertEqual(self.uses(text, path), [("XG_FLAGGED", "getenv")])
        self.assertEqual(problems({path: text}, registry="XG_FLAGGED developer flag a flag\n"), [
            "port/src/a.c:4: XG_FLAGGED read with getenv: read it through env.h's accessor for a flag"])
        for header in ("env.h", "../env.h", "system/env.h", "../../system/env.h"):
            with self.subTest(header=header):
                self.assertEqual(self.uses(f'#include "{header}"\n' + text, path),
                                 [("XG_FLAGGED", "envFlag")])

    def test_python(self):
        scan = envcheck.Scan()
        envcheck.scan_python("tools/t.py", 'env = dict(os.environ, XG_WORDS="a")\nos.environ.get("XG_TOOLISH")\n'
                             'x = f"XG_ANDROID_NAME_{fd}"\nXG_MODULE = 1\n', scan)
        self.assertEqual([(u.name, u.prefix) for u in scan.uses],
                         [("XG_WORDS", False), ("XG_TOOLISH", False), ("XG_ANDROID_NAME_", True)])

    def test_python_fstring_families(self):
        scan = scan_of({}, {"tools/t.py": 'x = f"XG_ANDROID_NAME_{fd}"\ny = f"XG_TEXT_IMAGE{disc}"\n'})
        self.assertEqual([(u.name, u.prefix) for u in scan.uses],
                         [("XG_ANDROID_NAME_", True), ("XG_TEXT_IMAGE", True)])

    @unittest.skipUnless(hasattr(tokenize, "FSTRING_MIDDLE"), "requires separate f-string literal tokens")
    def test_python_fstring_escaped_brace(self):
        scan = scan_of({}, {"tools/t.py": 'x = f"XG_TOOLISH{{literal}}"\n'})
        self.assertEqual([(u.name, u.prefix) for u in scan.uses], [("XG_TOOLISH", False)])

    def test_lua_inline_comment(self):
        with tempfile.TemporaryDirectory(dir=envcheck.ROOT) as directory:
            root = Path(directory)
            tools = root / "tools"
            tools.mkdir()
            (tools / "a.lua").write_text(
                'local n = 1--XG_GHOST\nlocal flag = "-- XG_FLAGGED"; print("XG_WORDS")\n')
            (tools / "a.sh").write_text('echo foo#XG_TOOLISH # XG_SHELL_GHOST\n')
            with patch.object(envcheck, "ROOT", root):
                scan = envcheck.scan_tree()
        self.assertEqual([u.name for u in scan.uses], ["XG_FLAGGED", "XG_WORDS", "XG_TOOLISH"])


class Checks(unittest.TestCase):
    every = {"port/src/all.c": ENV + 'int a = envFlag("XG_FLAGGED") + envTestFlag("XG_HOOK") + envLevel("XG_LEVELLED")'
                                     ' + (int)envInt("XG_NUMBERED", 0) + (envText("XG_WORDS") != 0);\n'
                                     'void f(int fd) { printf("XG_ANDROID_NAME_%d", fd); }\n'}

    def test_clean(self):
        self.assertEqual(problems(self.every), [])

    def test_full_tool_row_requires_tools_use(self):
        registry = "XG_TOOLISH tool path a tool's path\n"
        files = {"port/src/a.c": 'puts("XG_TOOLISH");\n'}
        self.assertEqual(problems(files, registry=registry, full=True), [
            "port/src/system/env_switches.txt:1: XG_TOOLISH (tool): nothing in tools/ names it"])
        self.assertEqual(problems(files, tools={"tools/t.py": 'os.environ.get("XG_TOOLISH")\n'},
                                  registry=registry, full=True), [])
        self.assertEqual(problems(files, registry=registry, full=False), [])

    def test_full_tool_row_at_fstring_end(self):
        registry = "XG_TOOLISH tool path a tool's path\n"
        tools = {"tools/t.py": 'x = f"{v} XG_TOOLISH"\n'}
        scan = scan_of({}, tools)
        self.assertEqual([(u.name, u.prefix) for u in scan.uses], [("XG_TOOLISH", False)])
        self.assertEqual(problems({}, tools, registry=registry, full=True), [])

    def test_unregistered(self):
        files = dict(self.every, **{"port/src/b.c": ENV + 'int b = envFlag("XG_NOWHERE");\n'})
        self.assertEqual(problems(files), ["port/src/b.c:2: XG_NOWHERE is not in port/src/system/env_switches.txt"])

    def test_wildcard_names_family(self):
        registry = "XG_ANDROID_NAME_<fd> handoff text a descriptor's name\n"
        path = "port/src/a.c"
        files = {path: 'puts("XG_ANDROID_*");\nputs("XG_ANDROID_NAME_");\n'}
        self.assertEqual(problems(files, registry=registry), [])

        families, errors = envcheck.parse_registry(registry)
        self.assertEqual(errors, [])
        scan = scan_of(files)
        wildcard, exact = scan.uses
        self.assertEqual(envcheck.resolve(wildcard, {}, families, scan), "named")
        self.assertIs(envcheck.resolve(exact, {}, families, scan), families[0])

        self.assertEqual(problems({path: 'puts("XG_NOSUCH_*");\n'}, registry=registry),
                         ["port/src/a.c:1: XG_NOSUCH_... is not in port/src/system/env_switches.txt"])

    def test_types_and_hooks(self):
        files = dict(self.every, **{"port/src/b.c": ENV + 'int b = envFlag("XG_NUMBERED") + envFlag("XG_HOOK")'
                                                          ' + envTestFlag("XG_FLAGGED");\n'})
        text = "\n".join(problems(files))
        self.assertIn("XG_NUMBERED is a int: envFlag reads a flag", text)
        self.assertIn("XG_HOOK is class test: a test hook is read with envTest", text)
        self.assertIn("XG_FLAGGED is class developer: envTestFlag is for test hooks only", text)

    def test_direct_reads(self):
        files = dict(self.every, **{"port/src/b.c": 'const char* b = getenv("XG_WORDS");\n',
                                    "port/src/test/t.c": 'const char* t = getenv("XG_WORDS");\n',
                                    "port/src/raw/r.c": 'const char* r = SDL_getenv("XG_WORDS");\n'})
        self.assertEqual(problems(files, raw={"port/src/raw/": "why", "port/src/gone.c": "why"}), [
            "port/src/b.c:1: XG_WORDS read with getenv: read it through env.h's accessor for a text",
            "tools/envcheck.py RAW: port/src/gone.c reads no switch directly any more: take it off the list"])

    def test_raw_file_requires_exact_path(self):
        files = dict(self.every, **{"port/src/raw.cpp": 'const char* r = getenv("XG_WORDS");\n'})
        self.assertEqual(problems(files, raw={"port/src/raw.c": "why"}), [
            "port/src/raw.cpp:1: XG_WORDS read with getenv: read it through env.h's accessor for a text",
            "tools/envcheck.py RAW: port/src/raw.c reads no switch directly any more: take it off the list"])

    def test_settings(self):
        """XG_<KEY> covers a settings key's override; reading one as a switch, or listing one, fails."""
        files = dict(self.every, **{"port/src/s.c": ENV + 'int s = settingsInt("window_width", 1) + settingsBool("words", 0);\n'
                                                          'int t = envFlag("XG_WINDOW_WIDTH");\n'})
        text = "\n".join(problems(files, tools={"tools/t.py": 'env = {"XG_WINDOW_WIDTH": "640"}\n'}))
        self.assertIn("port/src/s.c:3: XG_WINDOW_WIDTH is setting window_width's override", text)
        self.assertIn("XG_WORDS is also setting words's override", text)
        self.assertNotIn("tools/t.py", text)

    def scan_settings(self, source):
        with tempfile.TemporaryDirectory(dir=envcheck.ROOT) as directory:
            root = Path(directory)
            path = root / "port/src/a.c"
            path.parent.mkdir(parents=True)
            path.write_text(ENV + 'void f(void) {\n    envText("XG_WORDS");\n    ' + source + '\n}\n')
            with patch.object(envcheck, "ROOT", root):
                scan = envcheck.scan_tree()
        rows, errors = envcheck.parse_registry("XG_WORDS developer text some text\n")
        self.assertEqual(errors, [])
        return scan, envcheck.check(rows, scan, full=False, raw_allowed={})

    def test_commented_settings_calls(self):
        for comment in ('// settingsGet("words");', '/* settingsGet("words"); */'):
            with self.subTest(comment=comment):
                scan, errors = self.scan_settings('puts("label"); ' + comment)
                self.assertEqual(scan.called_keys, set())
                self.assertEqual(scan.keys, set())  # No call to make "label" a candidate key.
                self.assertEqual(errors, [])

                scan, errors = self.scan_settings('settingsGet("other"); ' + comment)
                self.assertEqual(scan.called_keys, {"other"})
                self.assertEqual(errors, [])

    def test_real_settings_calls(self):
        for prefix in ('', 'puts("//"); ', 'puts("/*"); '):
            with self.subTest(prefix=prefix):
                scan, errors = self.scan_settings(prefix + 'settingsGet("words");')
                self.assertEqual(scan.called_keys, {"words"})
                self.assertEqual(errors, [
                    "port/src/system/env_switches.txt:1: XG_WORDS is also setting words's override: one name, two readers"])

    def test_stale(self):
        registry = REGISTRY.replace("XG_WORDS ", "XG_UNREAD         developer text   nothing reads it\nXG_WORDS ")
        self.assertEqual(problems(self.every, registry=registry),
                         ["port/src/system/env_switches.txt:9: XG_UNREAD (developer): no program source names it"])


if __name__ == "__main__":
    unittest.main()
