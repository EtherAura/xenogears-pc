"""Guard against imports of http.cookies and references to its cookie types."""

import ast
import os
from pathlib import Path
import subprocess
import unittest


REPO = Path(__file__).resolve().parents[1]
MODULE = "http.cookies"
TYPES = {"Morsel", "SimpleCookie"}


def prohibited_references(source, filename):
    violations = set()
    for node in ast.walk(ast.parse(source, filename=filename)):
        if isinstance(node, ast.Import):
            for alias in node.names:
                if alias.name == MODULE:
                    violations.add((alias.lineno, f"import of {MODULE}"))
        elif isinstance(node, ast.ImportFrom):
            for alias in node.names:
                if node.level == 0 and (node.module == MODULE or
                                        (node.module == "http" and alias.name == "cookies")):
                    violations.add((alias.lineno, f"import of {MODULE}"))
                if alias.name in TYPES:
                    violations.add((alias.lineno, f"reference to {alias.name}"))
        elif isinstance(node, ast.Name) and node.id in TYPES:
            violations.add((node.lineno, f"reference to {node.id}"))
        elif isinstance(node, ast.Attribute) and node.attr in TYPES:
            violations.add((node.lineno, f"reference to {node.attr}"))
    return sorted(violations)


class HttpCookiesPolicyTests(unittest.TestCase):
    def assert_policy(self, sources):
        violations = [f"{path}:{line}: {reason}"
                      for path, source in sources
                      for line, reason in prohibited_references(source, path)]
        self.assertFalse(violations, "\n".join(violations))

    def test_tracked_python(self):
        paths = subprocess.check_output(
            ["git", "ls-files", "-z", "--deduplicate", "--", "*.py"], cwd=REPO
        ).split(b"\0")
        self.assertTrue(any(paths), "Git returned no tracked Python files")
        self.assert_policy((path, (REPO / path).read_bytes())
                           for path in map(os.fsdecode, filter(None, paths)))

    def test_prohibited_forms_fail_policy(self):
        cases = [
            ("import http.cookies", 2, "import of http.cookies"),
            ("import os, http.cookies as cookies", 2, "import of http.cookies"),
            ("from http import cookies", 2, "import of http.cookies"),
            ("from http import (\n    cookies as jar,\n)", 3, "import of http.cookies"),
            ("from http.cookies import BaseCookie", 2, "import of http.cookies"),
            ("from http.cookies import Morsel as CookiePart", 2, "reference to Morsel"),
            ("from http.cookies import SimpleCookie", 2, "reference to SimpleCookie"),
            ("from http.cookies import *", 2, "import of http.cookies"),
            ("cookie_type = Morsel", 2, "reference to Morsel"),
            ("cookie_type = SimpleCookie", 2, "reference to SimpleCookie"),
            ("cookie_type = http.cookies.Morsel", 2, "reference to Morsel"),
            ("cookie_type = jar.SimpleCookie", 2, "reference to SimpleCookie"),
        ]
        for source, line, reason in cases:
            with self.subTest(source=source):
                with self.assertRaises(AssertionError) as error:
                    self.assert_policy([("prohibited.py", "\n" + source)])
                self.assertIn(f"prohibited.py:{line}: {reason}", str(error.exception))

    def test_benign_source_passes_policy(self):
        source = """\
import http.client
from http import HTTPStatus
from .http import cookies
from other import cookies as jar
# import http.cookies
# Morsel or SimpleCookie
example = "http.cookies.Morsel and SimpleCookie"
status = HTTPStatus.OK
value = jar.SimpleCookieFactory()
"""
        self.assert_policy([("benign.py", source)])


if __name__ == "__main__":
    unittest.main()
