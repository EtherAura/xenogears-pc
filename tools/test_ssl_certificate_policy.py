"""Guard against direct calls to ssl.get_server_certificate in tracked Python."""

import ast
import os
from pathlib import Path
import subprocess
import unittest


REPO = Path(__file__).resolve().parents[1]
API = "get_server_certificate"


def prohibited_lines(source, filename):
    # Resolve explicit imports by spelling. Dynamic lookup, assignment aliases,
    # and scope-specific shadowing or rebinding are outside this check.
    nodes = list(ast.walk(ast.parse(source, filename=filename)))
    modules = set()
    functions = set()
    for node in nodes:
        if isinstance(node, ast.Import):
            modules.update(alias.asname or alias.name for alias in node.names
                           if alias.name == "ssl")
        elif isinstance(node, ast.ImportFrom) and node.level == 0 and node.module == "ssl":
            functions.update(alias.asname or alias.name for alias in node.names
                             if alias.name == API)

    lines = []
    for node in nodes:
        if isinstance(node, ast.Call):
            callee = node.func
            if isinstance(callee, ast.Name) and callee.id in functions:
                lines.append(node.lineno)
            elif (isinstance(callee, ast.Attribute) and callee.attr == API
                  and isinstance(callee.value, ast.Name) and callee.value.id in modules):
                lines.append(node.lineno)
    return sorted(lines)


class SslCertificatePolicyTests(unittest.TestCase):
    def assert_policy(self, sources):
        violations = [f"{path}:{line}: call to ssl.{API}"
                      for path, source in sources
                      for line in prohibited_lines(source, path)]
        self.assertFalse(violations, "\n".join(violations))

    def test_tracked_python(self):
        paths = subprocess.check_output(
            ["git", "ls-files", "-z", "--deduplicate", "--", "*.py"], cwd=REPO
        ).split(b"\0")
        self.assertTrue(any(paths), "Git returned no tracked Python files")
        self.assert_policy((path, (REPO / path).read_bytes())
                           for path in map(os.fsdecode, filter(None, paths)))

    def test_prohibited_calls_fail_policy(self):
        source = """\
import ssl, ssl as tls
from ssl import get_server_certificate, get_server_certificate as get_cert
ssl.get_server_certificate(endpoint)
tls.get_server_certificate(endpoint)
get_server_certificate(endpoint)
get_cert(endpoint)
"""
        with self.assertRaises(AssertionError) as error:
            self.assert_policy([("prohibited.py", source)])
        for line in range(3, 7):
            self.assertIn(f"prohibited.py:{line}: call to ssl.{API}", str(error.exception))

    def test_benign_source_passes_policy(self):
        source = """\
import ssl
import other as tls
from other import get_server_certificate
from .ssl import get_server_certificate as local_cert
# ssl.get_server_certificate(endpoint)
example = 'ssl.get_server_certificate(endpoint)'
reference = ssl.get_server_certificate
tls.get_server_certificate(endpoint)
get_server_certificate(endpoint)
local_cert(endpoint)
ssl.create_default_context()
"""
        self.assert_policy([("benign.py", source)])


if __name__ == "__main__":
    unittest.main()
