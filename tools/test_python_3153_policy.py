"""Guard against http.cookiejar, socket.getaddrinfo and the archive module CLIs.

Python's http.cookiejar, socket.getaddrinfo() and the command-line interfaces
of tarfile, zipfile and gzip (`python -m tarfile ...`) are unused by our
tools.  This test keeps it that way, so a change in their behaviour between
Python releases cannot reach us unnoticed: Python files are checked through
their syntax tree (comments and prose strings do not count), and shell, CMake
and Ninja files by a tight match on an interpreter command line.
"""

import ast
import os
from pathlib import Path
import re
import subprocess
import unittest


REPO = Path(__file__).resolve().parents[1]
SELF = Path(__file__).resolve().relative_to(REPO).as_posix()
COOKIEJAR = "http.cookiejar"
GETADDRINFO = "getaddrinfo"
CLI_MODULES = ("tarfile", "zipfile", "gzip")
SCRIPT_PATTERNS = ("*.sh", "*.bash", "*.fish", "*.cmake", "*.cmake.in",
                   "*CMakeLists.txt", "*.ninja", "*.yml", "*.mk", "*Makefile")

# An interpreter, then any short options, then `-m <module>`:
# python, python3, python3.15, .venv/bin/python, python.exe, py -3,
# sys.executable (in f-strings), $PYTHON, ${PYTHON}, ${Python3_EXECUTABLE}.
INTERPRETER = (r"(?:(?<![\w.-])(?:python(?:3(?:\.\d+)?)?(?:\.exe)?|py)"
               r"|\bsys\.executable"
               r"|\$\{?\w*python\w*\}?)")
COMMAND = re.compile(
    INTERPRETER + r"""\}?["']?(?:\s+-(?!m)[A-Za-z]+)*\s+-m\s*(%s)\b"""
    % "|".join(CLI_MODULES), re.IGNORECASE)
MODULE_FLAG = re.compile(r"-m\s*(%s)" % "|".join(CLI_MODULES))


def cli_reason(module):
    return f"runs python -m {module}"


def string_value(node):
    """A string literal's text, with an f-string's fields as their source."""
    if isinstance(node, ast.Constant) and isinstance(node.value, str):
        return node.value
    if isinstance(node, ast.JoinedStr):
        parts = []
        for value in node.values:
            if isinstance(value, ast.Constant):
                parts.append(str(value.value))
            else:
                parts.append("{" + ast.unparse(value.value) + "}")
        return "".join(parts)
    return None


def argv_module(elements):
    """The archive module an argument list runs as `-m <module>`, if any."""
    texts = [string_value(element) for element in elements]
    for index, text in enumerate(texts):
        if text is None:
            continue
        match = MODULE_FLAG.fullmatch(text)
        if match and text != "-m":
            return match.group(1)
        if text == "-m" and index + 1 < len(texts) and texts[index + 1] in CLI_MODULES:
            return texts[index + 1]
    return None


def prohibited_python(source, filename):
    violations = set()
    for node in ast.walk(ast.parse(source, filename=filename)):
        if isinstance(node, ast.Import):
            for alias in node.names:
                if alias.name == COOKIEJAR or alias.name.startswith(COOKIEJAR + "."):
                    violations.add((alias.lineno, f"import of {COOKIEJAR}"))
        elif isinstance(node, ast.ImportFrom) and node.level == 0:
            for alias in node.names:
                if (node.module == COOKIEJAR or
                        (node.module or "").startswith(COOKIEJAR + ".") or
                        (node.module == "http" and alias.name == "cookiejar")):
                    violations.add((alias.lineno, f"import of {COOKIEJAR}"))
                if node.module in ("socket", "_socket") and alias.name == GETADDRINFO:
                    violations.add((alias.lineno, f"reference to {GETADDRINFO}"))
        elif isinstance(node, ast.Attribute):
            if node.attr == GETADDRINFO:
                violations.add((node.lineno, f"reference to {GETADDRINFO}"))
            elif (node.attr == "cookiejar" and isinstance(node.value, ast.Name)
                  and node.value.id == "http"):
                violations.add((node.lineno, f"reference to {COOKIEJAR}"))
        elif isinstance(node, (ast.List, ast.Tuple)):
            module = argv_module(node.elts)
            if module:
                violations.add((node.lineno, cli_reason(module)))
        elif isinstance(node, (ast.Constant, ast.JoinedStr)):
            text = string_value(node)
            if text is not None:
                match = COMMAND.search(text)
                if match:
                    violations.add((node.lineno, cli_reason(match.group(1).lower())))
    return sorted(violations)


def prohibited_script(text):
    """Archive module CLIs run from a shell, CMake or Ninja file."""
    violations = set()
    for lineno, line in enumerate(text.splitlines(), 1):
        if line.lstrip().startswith("#"):
            continue
        match = COMMAND.search(line)
        if match:
            violations.add((lineno, cli_reason(match.group(1).lower())))
    return sorted(violations)


def tracked(*patterns):
    paths = subprocess.check_output(
        ["git", "ls-files", "-z", "--deduplicate", "--", *patterns], cwd=REPO
    ).split(b"\0")
    return [path for path in map(os.fsdecode, filter(None, paths)) if path != SELF]


class Python3153PolicyTests(unittest.TestCase):
    def assert_policy(self, sources):
        violations = []
        for path, source in sources:
            if path.endswith(".py"):
                found = prohibited_python(source, path)
            else:
                if isinstance(source, bytes):
                    source = source.decode("utf-8", "replace")
                found = prohibited_script(source)
            violations += [f"{path}:{line}: {reason}" for line, reason in found]
        self.assertFalse(violations, "\n".join(violations))

    def test_tracked_python(self):
        paths = tracked("*.py")
        self.assertTrue(paths, "Git returned no tracked Python files")
        self.assert_policy((path, (REPO / path).read_bytes()) for path in paths)

    def test_tracked_scripts(self):
        paths = tracked(*SCRIPT_PATTERNS)
        self.assertTrue(paths, "Git returned no tracked scripts")
        self.assert_policy((path, (REPO / path).read_bytes()) for path in paths)

    def test_prohibited_python_fails_policy(self):
        cases = [
            ("import http.cookiejar", 2, "import of http.cookiejar"),
            ("import os, http.cookiejar as jar", 2, "import of http.cookiejar"),
            ("from http import cookiejar", 2, "import of http.cookiejar"),
            ("from http import (\n    cookiejar as jar,\n)", 3, "import of http.cookiejar"),
            ("from http.cookiejar import CookieJar", 2, "import of http.cookiejar"),
            ("from http.cookiejar import *", 2, "import of http.cookiejar"),
            ("import http\njar = http.cookiejar.CookieJar()", 3,
             "reference to http.cookiejar"),
            ("socket.getaddrinfo('localhost', 80)", 2, "reference to getaddrinfo"),
            ("from socket import getaddrinfo", 2, "reference to getaddrinfo"),
            ("from socket import getaddrinfo as resolve", 2, "reference to getaddrinfo"),
            ("import socket as s\ns.getaddrinfo(host, None)", 3,
             "reference to getaddrinfo"),
            ("subprocess.run([sys.executable, '-m', 'zipfile', '-e', a, b])", 2,
             "runs python -m zipfile"),
            ("subprocess.run(('python3', '-I', '-m', 'tarfile', '-x', a))", 2,
             "runs python -m tarfile"),
            ("subprocess.run([sys.executable, '-mgzip', '-d', a])", 2,
             "runs python -m gzip"),
            ("subprocess.run('python3 -m tarfile -x a.tar', shell=True)", 2,
             "runs python -m tarfile"),
            ("os.system(f'{sys.executable} -m zipfile -l {path}')", 2,
             "runs python -m zipfile"),
            ("command = '.venv/bin/python -I -m gzip -d x.gz'", 2,
             "runs python -m gzip"),
        ]
        for source, line, reason in cases:
            with self.subTest(source=source):
                with self.assertRaises(AssertionError) as error:
                    self.assert_policy([("prohibited.py", "\n" + source)])
                self.assertIn(f"prohibited.py:{line}: {reason}", str(error.exception))

    def test_prohibited_scripts_fail_policy(self):
        cases = [
            ("run.sh", "python3 -m zipfile -e a.zip out/", "zipfile"),
            ("run.sh", "  python -m tarfile -x a.tar", "tarfile"),
            ("run.sh", 'x && "$PYTHON" -m gzip -d a.gz', "gzip"),
            ("run.sh", "${PYTHON} -I -m tarfile -l a.tar", "tarfile"),
            ("run.fish", "python3.15 -m gzip -d a.gz", "gzip"),
            ("CMakeLists.txt", "  COMMAND ${Python3_EXECUTABLE} -m zipfile -c out.zip x",
             "zipfile"),
            ("extract.cmake", 'execute_process(COMMAND "${Python3_EXECUTABLE}" -m tarfile -x a)',
             "tarfile"),
            ("build.ninja", "  command = python3 -m zipfile -e $in $out", "zipfile"),
        ]
        for path, source, module in cases:
            with self.subTest(source=source):
                with self.assertRaises(AssertionError) as error:
                    self.assert_policy([(path, "\n" + source)])
                self.assertIn(f"{path}:2: runs python -m {module}", str(error.exception))

    def test_benign_python_passes_policy(self):
        source = """\
import http.client
import http.cookies
import socket
import tarfile
import zipfile
import gzip
from http import HTTPStatus
from .http import cookiejar
from other import cookiejar as jar
from mysocket import getaddrinfo
# import http.cookiejar
# socket.getaddrinfo(host, port)
# python3 -m tarfile -x a.tar
example = "http.cookiejar and socket.getaddrinfo"
note = "the tarfile, zipfile and gzip modules (-m is not used)"
socket.gethostbyname
args = [sys.executable, "-m", "unittest", "tarfile"]
args = ["-m", "zipfile_helper"]
data = zipfile.ZipFile(path).read("a")
with tarfile.open(path) as archive:
    pass
gzip.decompress(data)
status = HTTPStatus.OK
"""
        self.assert_policy([("benign.py", source)])

    def test_benign_scripts_pass_policy(self):
        sources = [
            ("run.sh", "# python3 -m zipfile -e a.zip out/\n"
                       "python3 -m unittest tools/test_zipfile_x.py\n"
                       "echo tarfile zipfile gzip\n"
                       "gzip -d a.gz\n"
                       "tar -xf a.tar\n"),
            ("CMakeLists.txt", "  # ${Python3_EXECUTABLE} -m tarfile\n"
                               "  COMMAND ${Python3_EXECUTABLE} tools/zipfile_list.py -m x\n"
                               "  COMMAND ${CMAKE_COMMAND} -E tar xf a.tar\n"),
            ("build.ninja", "  command = python3 -m tools.gzipcheck $in\n"),
        ]
        self.assert_policy(sources)


if __name__ == "__main__":
    unittest.main()
