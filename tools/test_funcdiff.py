"""Host tests for funcdiff's disassembly display."""

import subprocess
import unittest
from pathlib import Path
from unittest.mock import patch

import funcdiff


class DisasmTests(unittest.TestCase):
    def test_disasm_address_prefix_boundary(self):
        output = (
            "Disassembly of section .data:\n"
            "800ffff8:\t00000000 \tnop\n"
            "800ffffc <.data>:\n"
            "  800ffffc:\t00000000 \tnop  \n"
            "  80100000:\t03e00008 \tjr\tra\n"
            "  80100004:\t00000000 \tnop\n"
        )
        data = bytes(8)
        with (
            patch.object(Path, "write_bytes") as write_bytes,
            patch.object(funcdiff.subprocess, "run", return_value=subprocess.CompletedProcess(
                args=[], returncode=0, stdout=output,
            )),
        ):
            rows = funcdiff.disasm(data, 0x800FFFFC)

        self.assertEqual(rows, ["00000000 \tnop", "03e00008 \tjr\tra"])
        write_bytes.assert_called_once_with(data)


if __name__ == "__main__":
    unittest.main()
