#!/usr/bin/env python3
"""The Android loader never unloads the game library: no file under port/android/loader uses dlclose.

One game library per process (the rule is written next to the android_dlopen_ext call in
port/android/loader/xgloader.c): unloading and reloading a native library inside one process risks
crashes when thread-local destructors run or worker threads are still alive, so a region change restarts
the app's process instead. This test fails, naming the file and line, when any file under the loader's
folder names dlclose outside a comment: a call, a function pointer to it, or a string that looks it up.
Comments may name it (the rule itself does). A self-check runs the scanner on small C snippets first, so
the test is shown able to fail.

    python tools/test_android_loader_dlclose.py
"""

from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LOADER = ROOT / "port/android/loader"
WORD = re.compile(r"\bdlclose\b")


def strip_comments(text: str) -> str:
    """C text with every comment's characters blanked (newlines kept, so line numbers hold).

    String and character literals are kept as they are, and a comment marker inside one is not a comment.
    """
    out = []
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        two = text[i:i + 2]
        if two == "/*":
            end = text.find("*/", i + 2)
            end = n if end < 0 else end + 2
            out.append(re.sub(r"[^\n]", " ", text[i:end]))
            i = end
        elif two == "//":
            end = i
            while end < n and text[end] != "\n":
                # a backslash before the newline continues a line comment
                if text[end] == "\\" and end + 1 < n and text[end + 1] == "\n":
                    end += 2
                    continue
                end += 1
            out.append(re.sub(r"[^\n]", " ", text[i:end]))
            i = end
        elif c in "\"'":
            end = i + 1
            while end < n and text[end] != c and text[end] != "\n":
                end += 2 if text[end] == "\\" else 1
            end = min(end + 1, n)
            out.append(text[i:end])
            i = end
        else:
            out.append(c)
            i += 1
    return "".join(out)


def find_uses(text: str) -> list[int]:
    """The 1-based lines that name dlclose outside a comment."""
    code = strip_comments(text)
    return sorted({code.count("\n", 0, m.start()) + 1 for m in WORD.finditer(code)})


def scan_loader(folder: Path = LOADER) -> list[str]:
    """Every use of dlclose under the folder, as 'path:line: text'."""
    problems = []
    for path in sorted(p for p in folder.rglob("*") if p.is_file()):
        text = path.read_text(encoding="utf-8", errors="replace")
        lines = text.splitlines()
        for line in find_uses(text):
            shown = lines[line - 1].strip() if line <= len(lines) else ""
            problems.append(f"{path.relative_to(ROOT)}:{line}: {shown}")
    return problems


class SelfCheck(unittest.TestCase):
    """The scanner catches a real use and lets a comment or a longer name pass."""

    def test_catches_a_call(self):
        self.assertEqual(find_uses("void f(void* h) {\n    dlclose(h);\n}\n"), [2])

    def test_catches_a_call_with_space_and_after_a_comment(self):
        self.assertEqual(find_uses("/* load once */ int r = dlclose (h);\n"), [1])

    def test_catches_a_pointer_and_a_lookup(self):
        self.assertEqual(find_uses("int (*u)(void*) = dlclose;\nvoid* p = dlsym(RTLD_DEFAULT, \"dlclose\");\n"),
                         [1, 2])

    def test_catches_a_call_after_a_comment_marker_in_a_string(self):
        self.assertEqual(find_uses("const char* s = \"/*\"; dlclose(h); // */\n"), [1])

    def test_passes_comments(self):
        text = ("/* nothing here calls dlclose(h) */\n"
                "// nor dlclose(h) here\n"
                "/*\n * dlclose(h)\n */\n"
                "void* h = android_dlopen_ext(name, RTLD_NOW, &info);\n")
        self.assertEqual(find_uses(text), [])

    def test_passes_longer_names(self):
        self.assertEqual(find_uses("my_dlclose(h);\ndlclosed = 1;\n"), [])


class Loader(unittest.TestCase):
    def test_loader_folder_exists(self):
        self.assertTrue((LOADER / "xgloader.c").is_file(), f"no {LOADER / 'xgloader.c'}")

    def test_rule_is_written_down(self):
        text = (LOADER / "xgloader.c").read_text(encoding="utf-8")
        self.assertIn("One game library per process", text)
        self.assertIn("restarts the app's", text)

    def test_loader_never_uses_dlclose(self):
        problems = scan_loader()
        self.assertEqual(problems, [], "the Android loader must never unload the game library "
                         "(one per process; a region change restarts the app):\n  " + "\n  ".join(problems))


if __name__ == "__main__":
    unittest.main()
