#!/usr/bin/env python3
"""The port calls SDL's event pump off the game's stack only.

SDL's pump runs Java on Android, on the calling thread, and CheckJNI refuses that from a stack other than the
thread's: the game's own (port/src/system/gamestack.h). So SDL's poll and wait are called in pad.c's helpers
alone, which gameStackOnHost runs (padPollEvent and padWaitEvent, port/src/system/pad.h), and the bare pump in
quit.c's gameStackForJava(SDL_PumpEvents) alone. This reads the sources under port/src outside the test
directories, comments and strings left out, and names every other use; samples show that it finds them.

    python tools/test_event_poll_stack.py
"""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCES = ROOT / "port/src"
SUFFIXES = {".c", ".cc", ".cpp", ".h", ".hpp", ".inc", ".m", ".mm"}

PAD = "port/src/system/pad.c"
QUIT = "port/src/system/quit.c"
# pad.c's helpers: the function gameStackOnHost runs, and the one SDL call in it
HELPERS = {"pollNow": "SDL_PollEvent", "waitNow": "SDL_WaitEventTimeout"}

PUMP = re.compile(r"\bSDL_(?:PollEvent|WaitEventTimeout|WaitEvent|PumpEvents)\b")
QUIT_PUMP = re.compile(r"\bgameStackForJava\s*\(\s*SDL_PumpEvents\s*\)")

# What a quote or a slash can stand in, in the order they are tried: names and numbers are matched to be passed
# over (a number's ' separates digits, a name's last letter is no string's prefix).
TOKEN = re.compile(r"""
    (?P<drop>
        //(?:\\\r?\n|[^\n])*
      | /\*.*?(?:\*/|\Z)
      | (?:u8|[uUL])?R"(?P<mark>[^()\\\s]{0,16})\(.*?\)(?P=mark)"
      | "(?:\\.|[^"\\\n])*"?
      | '(?:\\.|[^'\\\n])*'?
    )
  | \.?\d(?:'?\w|\.)*
  | [A-Za-z_]\w*
""", re.S | re.X)


def code(text):
    """text with its comments, strings and characters blanked: every offset and line stays."""
    return TOKEN.sub(lambda m: re.sub(r"[^\n]", " ", m[0]) if m["drop"] is not None else m[0], text)


def definition(source, name):
    """The span of `static void name(void) { ... }` in source as code() gives it, None without exactly one."""
    heads = list(re.finditer(r"\bstatic\s+void\s+%s\s*\(\s*void\s*\)\s*\{" % name, source))
    if len(heads) != 1:
        return None
    depth = 0
    for at in range(heads[0].end() - 1, len(source)):
        depth += {"{": 1, "}": -1}.get(source[at], 0)
        if depth == 0:
            return heads[0].start(), at + 1
    return None


def helper_uses(source, found):
    """pad.c's helpers: the offsets of their SDL calls, which are allowed; what is wrong with one goes to found."""
    allowed = set()
    for name, call in HELPERS.items():
        span = definition(source, name)
        if span is None:
            found.append(f"{PAD}: no single static void {name}(void), the helper that calls {call}")
            continue
        calls = [m.start() for m in re.finditer(r"\b%s\s*\(" % call, source) if span[0] <= m.start() < span[1]]
        if len(calls) != 1:
            found.append(f"{PAD}: {name} calls {call} {len(calls)} times, not once")
        allowed.update(calls)
        hosted = {m.start(1) for m in re.finditer(r"\bgameStackOnHost\s*\(\s*(%s)\s*\)" % name, source)}
        if not hosted:
            found.append(f"{PAD}: gameStackOnHost never runs {name}")
        for m in re.finditer(r"\b%s\b" % name, source):
            if not span[0] <= m.start() < span[1] and m.start() not in hosted:
                found.append(f"{PAD}:{line(source, m.start())}: {name} used other than by gameStackOnHost")
    return allowed


def line(source, at):
    return source.count("\n", 0, at) + 1


def problems(files):
    """What is wrong in files ({path from the root: text}), as lines to print."""
    found = []
    for path, text in sorted(files.items()):
        if path not in (PAD, QUIT) and PUMP.search(text) is None:
            continue  # no name to tell apart from a comment's
        source = code(text)
        allowed = set()
        if path == PAD:
            allowed = helper_uses(source, found)
        elif path == QUIT:
            allowed = {m.start() + m[0].index("SDL_") for m in QUIT_PUMP.finditer(source)}
        for m in PUMP.finditer(source):
            if m.start() not in allowed:
                found.append(f"{path}:{line(source, m.start())}: {m[0]} may run on the game's stack: "
                             "use padPollEvent or padWaitEvent (port/src/system/pad.h)")
    return found


def scanned(path):
    """Whether a path (from port/src) is one of the program's sources: a test's may pump as it likes."""
    return path.suffix in SUFFIXES and "test" not in path.parts[:-1]


def sources():
    return {path.relative_to(ROOT).as_posix(): path.read_text(encoding="utf-8", errors="replace")
            for path in SOURCES.rglob("*") if scanned(path.relative_to(SOURCES)) and path.is_file()}


GOOD_PAD = """
static void pollNow(void) {
#if XG_TEST_HOOKS
    if (pollCall.probe != NULL) { pollCall.probe(); }
#endif
    pollCall.got = SDL_PollEvent(pollCall.event); /* } */
}
bool padPollEvent(SDL_Event* e) { gameStackOnHost(pollNow); return pollCall.got; }
static void waitNow(void) { waitCall.got = SDL_WaitEventTimeout(NULL, waitCall.timeoutMs); }
bool padWaitEvent(Sint32 ms) { gameStackOnHost(waitNow); return waitCall.got; }
"""


class PortSources(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.files = sources()

    def test_only_the_helpers_pump(self):
        self.assertEqual(problems(self.files), [])

    def test_the_callers_are_read(self):
        for path in (PAD, QUIT, "port/src/extras/shell.cpp", "port/src/ui/menu.cpp"):
            self.assertIn(path, self.files)
        self.assertEqual([path for path in self.files if "/test/" in path], [])

    def test_a_direct_call_at_the_end_of_any_file_is_found(self):
        # No quote or comment before it hides the rest of a file.
        for path, text in self.files.items():
            with self.subTest(path=path):
                call = "\nvoid f(void) { SDL_PumpEvents(); }\n"
                at = text.count("\n") + 2
                self.assertTrue(any(p.startswith(f"{path}:{at}: SDL_PumpEvents ")
                                    for p in problems({path: text + call})))


class Samples(unittest.TestCase):
    def lines(self, text, path="port/src/ui/a.cpp"):
        """The lines a sample is found on, with the name found there."""
        return [tuple(p.split(": ")[0].split(":")[1:]) + (p.split(": ")[1].split(" ")[0],)
                for p in problems({path: text})]

    def test_direct_calls_are_found(self):
        self.assertEqual(self.lines("void pump() {\n    SDL_Event e;\n    while (SDL_PollEvent(&e)) {}\n}\n"),
                         [("3", "SDL_PollEvent")])
        self.assertEqual(self.lines("SDL_WaitEvent(&e);\nSDL_WaitEventTimeout(NULL, 50);\nSDL_PumpEvents ();\n"),
                         [("1", "SDL_WaitEvent"), ("2", "SDL_WaitEventTimeout"), ("3", "SDL_PumpEvents")])

    def test_a_pointer_or_a_macro_is_found(self):
        self.assertEqual(self.lines("auto poll = SDL_PollEvent;\n#define PUMP SDL_PumpEvents\n"),
                         [("1", "SDL_PollEvent"), ("2", "SDL_PumpEvents")])

    def test_other_names_are_not(self):
        self.assertEqual(self.lines("padPollEvent(&e); padWaitEvent(50); MY_SDL_PollEvent(); SDL_PollEvents();\n"), [])

    def test_comments_and_strings_are_not(self):
        for text in ("// SDL_PollEvent(&e)\n", "// a \\\nSDL_PollEvent(&e)\n", "/* SDL_PollEvent(&e)\n * SDL_WaitEvent */\n",
                     'puts("SDL_PollEvent(&e)");\n', 'puts("\\"SDL_PumpEvents()");\n',
                     'auto s = R"x(" )" SDL_PumpEvents() )x";\n'):
            with self.subTest(text=text):
                self.assertEqual(self.lines(text), [])

    def test_a_call_beside_them_is(self):
        for text in ("/* a */ SDL_PollEvent(&e); // b\n", 'puts("//"); SDL_PollEvent(&e);\n',
                     "int c = '\"'; SDL_PollEvent(&e); c = '\"';\n", "int n = 1'000; SDL_PollEvent(&e); n = 2'000;\n",
                     'auto s = R"(\\)"; SDL_PollEvent(&e); s = "";\n', "int q = a /b; SDL_PollEvent(&e); /**/\n"):
            with self.subTest(text=text):
                self.assertEqual(self.lines(text), [("1", "SDL_PollEvent")])

    def test_the_helpers_pass_in_pad_c_only(self):
        self.assertEqual(problems({PAD: GOOD_PAD}), [])
        self.assertEqual([name for _, name in self.lines(GOOD_PAD)], ["SDL_PollEvent", "SDL_WaitEventTimeout"])

    def test_pad_c_is_held_to_its_helpers(self):
        for old, new, expected in (
                ("return pollCall.got;", "return SDL_PollEvent(e);", "SDL_PollEvent may run on the game's stack"),
                ("SDL_WaitEventTimeout(NULL", "SDL_WaitEvent(NULL", "SDL_WaitEvent may run on the game's stack"),
                ("SDL_WaitEventTimeout(NULL", "SDL_WaitEvent(NULL", "waitNow calls SDL_WaitEventTimeout 0 times"),
                ("gameStackOnHost(pollNow)", "pollNow()", "gameStackOnHost never runs pollNow"),
                ("gameStackOnHost(waitNow)", "gameStackOnHost(waitNow); waitNow()", "waitNow used other than by"),
                ("static void waitNow", "static void waitLater", "no single static void waitNow(void)")):
            with self.subTest(new=new, expected=expected):
                self.assertIn(old, GOOD_PAD)
                self.assertIn(expected, "\n".join(problems({PAD: GOOD_PAD.replace(old, new)})))

    def test_quit_c_pumps_through_gameStackForJava_only(self):
        through = "void quitPoll(int pump) { gameStackForJava(SDL_PumpEvents); }\n"
        self.assertEqual(self.lines(through, QUIT), [])
        self.assertEqual(self.lines(through), [("1", "SDL_PumpEvents")])
        self.assertEqual(self.lines("void quitPoll(int pump) { SDL_PumpEvents(); }\n", QUIT), [("1", "SDL_PumpEvents")])
        self.assertEqual(self.lines("gameStackForJava(poll); SDL_PollEvent(&e);\n", QUIT), [("1", "SDL_PollEvent")])

    def test_test_directories_are_left_out(self):
        self.assertTrue(scanned(Path("ui/menu.cpp")))
        self.assertTrue(scanned(Path("ui/test.cpp")))
        self.assertFalse(scanned(Path("ui/test/searchtest.cpp")))
        self.assertFalse(scanned(Path("ui/lang/ja.po")))


if __name__ == "__main__":
    unittest.main()
