"""Guard against Pillow's ImageMath, which can crash Python on a crafted picture.

Up to Pillow 13.0.0, ImageMath's integer division and modulo crash the process
for the smallest 32-bit number and -1 (CVE-2026-137940, GHSA-rr9w-vmjp-9cg9).
Pillow is only used by our development tools, and none of them uses ImageMath.
This test keeps it that way.  Python files are checked through their syntax
tree (comments and prose strings do not count), shell scripts line by line.
"""

import ast
from pathlib import Path
import re
import subprocess
import unittest


REPO = Path(__file__).resolve().parents[1]
SELF = Path(__file__).resolve().relative_to(REPO).as_posix()
MODULES = ("PIL.ImageMath", "PIL._imagingmath")
NAMES = tuple(module.rpartition(".")[2] for module in MODULES)
SCRIPT_LINE = re.compile(r"\b(?:%s)\b" % "|".join(NAMES))


def in_module(name):
    return any(name == module or name.startswith(module + ".")
               for module in MODULES)


def python_uses(text):
    """The lines of a Python source that reach ImageMath."""
    lines = set()
    for node in ast.walk(ast.parse(text)):
        if isinstance(node, ast.Import):
            hit = any(in_module(alias.name) for alias in node.names)
        elif isinstance(node, ast.ImportFrom):
            source = node.module or ""
            hit = in_module(source) or any(
                in_module(f"{source}.{alias.name}") for alias in node.names)
        elif isinstance(node, ast.Attribute):
            hit = node.attr in NAMES
        elif isinstance(node, ast.Constant):
            # importlib.import_module("PIL.ImageMath"), getattr(PIL, "ImageMath")
            hit = isinstance(node.value, str) and (
                in_module(node.value) or node.value in NAMES)
        else:
            hit = False
        if hit:
            lines.add(node.lineno)
    return sorted(lines)


def script_uses(text):
    return [number for number, line in enumerate(text.splitlines(), 1)
            if not line.lstrip().startswith("#") and SCRIPT_LINE.search(line)]


def tracked(*patterns):
    out = subprocess.run(["git", "-C", str(REPO), "ls-files", "-z", "--", *patterns],
                         check=True, stdout=subprocess.PIPE).stdout
    names = [name for name in out.decode("utf-8", "surrogateescape").split("\0")
             if name and name != SELF]
    return [name for name in names if (REPO / name).is_file()]


class PillowImageMath(unittest.TestCase):
    def test_tools_never_use_it(self):
        found = []
        python = tracked("*.py")
        self.assertTrue(python, "no tracked Python file found")
        for uses, names in ((python_uses, python),
                            (script_uses, tracked("*.sh", "*.bash", "*.fish", "*.yml"))):
            for name in names:
                text = (REPO / name).read_text(encoding="utf-8")
                found += [f"{name}:{line}" for line in uses(text)]
        self.assertEqual(found, [], "ImageMath can crash on a crafted picture "
                                    "(CVE-2026-137940): use numpy instead")

    def test_every_way_in_is_seen(self):
        for source in ("from PIL import ImageMath",
                       "from PIL import Image, ImageMath as m",
                       "from PIL.ImageMath import lambda_eval",
                       "import PIL.ImageMath",
                       "import PIL.ImageMath as m",
                       "from PIL import _imagingmath",
                       "PIL.ImageMath.lambda_eval(f)",
                       "importlib.import_module('PIL.ImageMath')",
                       "getattr(PIL, 'ImageMath')"):
            with self.subTest(source):
                self.assertEqual(python_uses("x = 1\n" + source), [2])
        self.assertEqual(script_uses("true\npython3 -c 'from PIL import ImageMath'"), [2])

    def test_other_code_passes(self):
        for source in ("from PIL import Image, ImageChops",
                       "import PIL.Image",
                       "# from PIL import ImageMath",
                       "note = 'ImageMath is not used here'",
                       "from mathtools import ImageMaths"):
            with self.subTest(source):
                self.assertEqual(python_uses(source), [])
        self.assertEqual(script_uses("  # PIL.ImageMath"), [])


if __name__ == "__main__":
    unittest.main()
