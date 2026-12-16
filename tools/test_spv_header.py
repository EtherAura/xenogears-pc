"""Test SPIR-V header linkage, word counts, and unchanged output timestamps."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().with_name("spv_header.py")


class SpvHeaderTests(unittest.TestCase):
    def assert_branches(self, header, basename, word_count):
        _, definitions = header.split("\n#ifdef XG_SPV_SHARED_DEFINITIONS\n")
        definitions, shared = definitions.split("\n#elif defined(XG_SHARED_DATA)\n")
        shared, local = shared.split("\n#else\n")
        local, _ = local.split("\n#endif\n")

        array = f"uint32_t xgSpv_fixture[{word_count}]"
        include = f'#include "{basename}"'
        self.assertEqual(definitions.splitlines(), [f"const {array} =", include, "    ;"])
        self.assertEqual(shared, f"extern const {array};")
        self.assertEqual(local.splitlines(), [f"static const {array} =", include, "    ;"])

    def test_linkage_and_regeneration(self):
        with tempfile.TemporaryDirectory(dir=".") as directory:
            inc = Path(directory) / "fixture.spv.inc"
            out = Path(directory) / "fixture.h"
            command = [sys.executable, str(SCRIPT), str(inc), "fixture", str(out)]
            inc.write_text("0x07230203, 0x00010000, 0x00080001,\n", encoding="ascii")

            subprocess.run(command, check=True)
            header = out.read_text(encoding="ascii")
            self.assert_branches(header, inc.name, 3)

            past = 1_000_000_000
            os.utime(out, (past, past))
            self.assertEqual(out.stat().st_mtime, past)
            subprocess.run(command, check=True)
            self.assertEqual(out.stat().st_mtime, past)
            self.assertEqual(out.read_text(encoding="ascii"), header)

            with inc.open("a", encoding="ascii") as words:
                words.write("0x00000004,\n")
            subprocess.run(command, check=True)
            self.assert_branches(out.read_text(encoding="ascii"), inc.name, 4)


if __name__ == "__main__":
    unittest.main()
