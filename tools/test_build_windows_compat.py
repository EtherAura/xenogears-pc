"""Exercise the Windows build's final netplay summary with fixture headers."""

import subprocess
import tempfile
import unittest
from pathlib import Path


class WindowsCompatTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        script = Path(__file__).with_name("build_windows.sh").read_text()
        cls.summary = script.split("# BEGIN netplay compatibility summary\n", 1)[1].split(
            "# END netplay compatibility summary", 1
        )[0]

    def check_summary(self, engine, headers, stdout, failed_engine=None, relative=False):
        with tempfile.TemporaryDirectory(prefix="windows compat ", dir=Path.cwd()) as scratch:
            build = Path(scratch) / "fixture build"
            for subdir, contents in headers.items():
                header = build / subdir / "gen/netplay_compat.h"
                header.parent.mkdir(parents=True)
                header.write_text(contents)

            result = subprocess.run(
                ["bash", "-euo", "pipefail", "-c", 'ENGINE="$1"\nBUILD="$2"\n' + self.summary,
                 "windows-compat-test", engine, str(build.relative_to(scratch) if relative else build)],
                cwd=scratch,
                capture_output=True,
                text=True,
            )
            stderr = ""
            if failed_engine:
                subdir = "enhanced" if engine == "both" and failed_engine == "enhanced" else ""
                header = build / subdir / "gen/netplay_compat.h"
                stderr = f"warning: {failed_engine} netplay compat: no ID in {header}\n"
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stdout, stdout)
            self.assertEqual(result.stderr, stderr)

    def test_single_engine_valid(self):
        for engine in ("original", "enhanced"):
            with self.subTest(engine=engine):
                self.check_summary(engine, {"": "#define XG_NETPLAY_COMPAT 0xab12ull\n"},
                                   f"{engine} netplay compat: 0xab12ull\n")

    def test_both_engines_valid(self):
        self.check_summary(
            "both",
            {"": "#define XG_NETPLAY_COMPAT 0xab12ull\n",
             "enhanced": "#define XG_NETPLAY_COMPAT 0xcd34ull\n"},
            "original netplay compat: 0xab12ull\nenhanced netplay compat: 0xcd34ull\n",
        )

    def test_single_engine_missing_or_malformed(self):
        for engine in ("original", "enhanced"):
            for headers in ({}, {"": "#define XG_NETPLAY_COMPAT unavailable\n"}):
                with self.subTest(engine=engine, headers=headers):
                    self.check_summary(engine, headers, "", failed_engine=engine, relative=True)

    def test_both_engines_missing_or_malformed(self):
        for failed, valid, subdir in (("original", "enhanced", "enhanced"),
                                      ("enhanced", "original", "")):
            for malformed in (False, True):
                with self.subTest(failed=failed, malformed=malformed):
                    headers = {subdir: "#define XG_NETPLAY_COMPAT 0xab12ull\n"}
                    if malformed:
                        headers["" if subdir else "enhanced"] = "#define XG_NETPLAY_COMPAT 0xull\n"
                    self.check_summary("both", headers, f"{valid} netplay compat: 0xab12ull\n",
                                       failed_engine=failed)


if __name__ == "__main__":
    unittest.main()
