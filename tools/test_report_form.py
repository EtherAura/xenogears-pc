#!/usr/bin/env python3
"""The bug report form (.github/ISSUE_TEMPLATE/bug_report.yml of the public repository), against what fills it in.

The game's Report a problem opens the form with an address that names its fields by their ids: the list in
port/src/ui/reportform.h. So does the Android app's Report form, with the game's address or, without one, its own
(CrashReportActivity.java). GitHub fills in text fields only, and says nothing of an id the form does not have or of
one that is a dropdown: the field stays empty, and nobody notices. So every id the two name has to be an input or a
textarea of the form. Its Files field has to take the ZIP and the logs the game saves. And GitHub shows no form at all
for a file with a type or a key it does not know, so those are held to its own list (its documentation's "Syntax for
GitHub's form schema" and "Syntax for issue forms").

    python tools/test_report_form.py
"""

from __future__ import annotations

import re
import subprocess
import sys
import unittest
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[1]
FORM = ".github/ISSUE_TEMPLATE/bug_report.yml"
# Where this repository keeps the form, and where the public tree has it.
FORMS = [ROOT / "tools/publish/repo-port" / FORM, ROOT / FORM]
HEADER = ROOT / "port/src/ui/reportform.h"
JAVA = ROOT / "port/android/app/src/main/java/io/github/etheraura/xgport/CrashReportActivity.java"

GITHUBS_OWN = {"template", "title"}  # parameters of any new issue's address, not fields of the form
TEXT_FIELDS = {"input", "textarea"}
# What GitHub takes: the form's own keys, and for each type of field the keys of its attributes and its validations.
FORM_KEYS = {"name", "description", "body", "assignees", "labels", "title", "type", "projects"}
FIELD_KEYS = {
    "markdown": ({"value"}, set()),
    "textarea": ({"label", "description", "placeholder", "value", "render"}, {"required", "min_length"}),
    "input": ({"label", "description", "placeholder", "value"}, {"required", "min_length"}),
    "dropdown": ({"label", "description", "multiple", "options", "default"}, {"required"}),
    "checkboxes": ({"label", "description", "options"}, {"required"}),
    "upload": ({"label", "description"}, {"required", "accept"}),
}

# A string or a character of C++ or Java code, or a comment.
STRING_OR_COMMENT = re.compile(r'("(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\')|//[^\n]*|/\*.*?\*/', re.S)
# Quoted words in braces, the commas between them optional. White space belongs to the brace, word or comma before it,
# never to the word after it: with two ways to match it, a list that does not close takes twice as long for each word.
WORD_LIST = re.compile(r'\{\s*((?:"\w+"\s*(?:,\s*)?)+)\}')


def code_of(path: Path) -> str:
    """A C++ or Java file without its comments: a name there opens nothing."""
    return STRING_OR_COMMENT.sub(lambda found: found[1] or " ", path.read_text(encoding="utf-8"))


def id_lists(code: str) -> list[list[str]]:
    """The code's lists of quoted words ({"commit", "version", ...})."""
    return [re.findall(r'"(\w+)"', words) for words in WORD_LIST.findall(code)]


class ReportForm(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        path = next((path for path in FORMS if path.is_file()), None)
        if path is None:
            raise unittest.SkipTest("no bug report form in this tree")
        cls.name = path.name
        cls.form = yaml.safe_load(path.read_text(encoding="utf-8"))
        cls.body = cls.form["body"]
        cls.types = {field["id"]: field["type"] for field in cls.body if "id" in field}

    def check_filled_in(self, code: str, ids: set[str]) -> None:
        """The code opens this form, and each id is a field of it that GitHub fills in."""
        self.assertIn(self.name, re.findall(r"[\w-]+\.yml", code))
        self.assertIn("commit", ids, "no list of the ids it fills in")
        for name in sorted(ids - GITHUBS_OWN):
            with self.subTest(id=name):
                self.assertIn(self.types.get(name, "not a field of the form"), TEXT_FIELDS)

    def test_what_the_game_fills_in(self):
        if not HEADER.is_file():
            self.skipTest(f"no {HEADER.relative_to(ROOT)}: what the game fills in is not checked")
        code = code_of(HEADER)
        self.check_filled_in(code, {name for words in id_lists(code) if "commit" in words for name in words})
        # The app opens the game's address only when it starts as its own does.
        apps = re.search(r'BUG_FORM = "([^"]+)"', code_of(JAVA))[1]
        self.assertTrue(apps in code, f"{HEADER.name} does not have {JAVA.name}'s address, {apps}")

    def test_what_the_android_app_fills_in(self):
        code = code_of(JAVA)
        self.check_filled_in(code, set(re.findall(r'\.appendQueryParameter\("(\w+)"', code)))

    def test_files_field(self):
        taken = [field["validations"]["accept"].split(",") for field in self.body if field["type"] == "upload"]
        self.assertEqual(len(taken), 1)
        self.assertLessEqual({".zip", ".log", ".txt", ".png"}, set(taken[0]))

    def test_github_knows_every_key(self):
        self.assertLessEqual(set(self.form), FORM_KEYS)
        for field in self.body:
            with self.subTest(field=field.get("id", field["type"])):
                self.assertIn(field["type"], set(FIELD_KEYS))
                attributes, validations = FIELD_KEYS[field["type"]]
                self.assertLessEqual(set(field), {"type", "id", "attributes", "validations"})
                self.assertLessEqual(set(field["attributes"]), attributes)
                self.assertLessEqual(set(field.get("validations", {})), validations)

    def test_ids_and_labels(self):
        ids = [field["id"] for field in self.body if "id" in field]
        labels = [field["attributes"]["label"] for field in self.body if field["type"] != "markdown"]
        self.assertEqual(len(ids), len(set(ids)), "an id twice")
        self.assertEqual(len(labels), len(set(labels)), "a label twice")
        for name in ids:
            self.assertRegex(name, r"^[\w-]+$")


class WordLists(unittest.TestCase):
    """id_lists() by itself: it needs no form, so these run in a tree without one."""

    def test_lists(self):
        for code in ('{"a","b"}', '{"a", "b"}', '{"a" "b"}', '{"a""b"}', '{"a", "b",}', '{ "a" , "b" , }',
                     '{\n    "a",\n    "b",\n}', '{\t"a"\r\n"b"\n\n}', '{{"a", "b"}}', '{"c", {"a", "b"}'):
            with self.subTest(code=code):
                self.assertEqual(id_lists(code), [["a", "b"]])
        self.assertEqual(id_lists('{"a"}'), [["a"]])
        self.assertEqual(id_lists('x = {"a", "b"}; y = {}; z = { "c" };'), [["a", "b"], ["c"]])

    def test_not_lists(self):
        for code in ("", "{}", "{ }", "{,}", '{,"a"}', '{"a",,"b"}', '{"a", , "b"}', '{"a",,}', '{"a", b}', '{"a", 1}',
                     '{"a b"}', '{""}', '{"a}', '"a", "b"}', '{"a", "b"', '{"a", "b", ', '{"a", "b";}'):
            with self.subTest(code=code):
                self.assertEqual(id_lists(code), [])

    def test_a_long_list_that_does_not_close(self):
        # In a process of its own, which can be stopped: a search that never ends would hold up every other test.
        search = "import sys, test_report_form; print(test_report_form.id_lists(sys.stdin.read()))"
        done = subprocess.run([sys.executable, "-c", search], input='{"0"' + ' "0"' * 1000, capture_output=True,
                              text=True, timeout=60, cwd=Path(__file__).resolve().parent)
        self.assertEqual(done.stdout.strip(), "[]", done.stderr)


if __name__ == "__main__":
    unittest.main(verbosity=2)  # with the reason of a skipped test
