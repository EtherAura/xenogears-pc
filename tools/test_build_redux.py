"""Exercise the Capstone build in build_redux.sh without downloads."""

import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parent.parent
STEPS = ("configure", "build", "install")


class CapstoneBuildTest(unittest.TestCase):
    def run_build(self, fail_at=""):
        temp = tempfile.TemporaryDirectory(prefix="test-build-redux-", dir=ROOT)
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        fake_tools = root / "fake-tools"
        fake_tools.mkdir()
        source = root / "source"
        toolchain = root / "toolchain"
        calls = root / "cmake-calls"

        def fake(name, body):
            path = fake_tools / name
            path.write_text("#!/bin/bash\n" + body)
            path.chmod(0o755)

        for name in ("pkg-config", "tar"):
            fake(name, "exit 0\n")
        fake("sha256sum", "cat > /dev/null\n")
        for name in ("make", "g++", "convert"):
            fake(name, 'echo "unexpected tool: $0" >&2\nexit 98\n')
        fake("curl", 'printf "fake tarball\n" > "$5"\n')
        fake("git", 'echo "test stopped before PCSX-Redux fetch" >&2\nexit 99\n')
        fake(
            "cmake",
            """case "$1" in
    -S) step=configure ;;
    --build) step=build ;;
    --install) step=install ;;
    *) exit 98 ;;
esac
echo "$step" >> "$CMAKE_CALLS"
echo "fake cmake: $step"
[ "$step" != "$CMAKE_FAIL_AT" ]
""",
        )

        result = subprocess.run(
            ["bash", str(ROOT / "tools/build_redux.sh")],
            cwd=ROOT,
            env={
                "PATH": os.pathsep.join((str(fake_tools), os.defpath)),
                "REDUX_TC": str(toolchain),
                "REDUX_SRC": str(source),
                "JOBS": "1",
                "CMAKE_CALLS": str(calls),
                "CMAKE_FAIL_AT": fail_at,
            },
            capture_output=True,
            text=True,
            timeout=30,
        )
        return result, calls, source / "capstone-build.log", toolchain / ".stamp-redux-capstone"

    def test_cmake_failures_stop_capstone(self):
        for index, step in enumerate(STEPS):
            with self.subTest(step=step):
                result, calls, log, stamp = self.run_build(fail_at=step)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(f"capstone build failed; see {log}", result.stderr)
                self.assertEqual(calls.read_text().splitlines(), list(STEPS[: index + 1]))
                self.assertIn(f"fake cmake: {step}", log.read_text())
                self.assertFalse(stamp.exists())

    def test_successful_capstone_writes_stamp(self):
        result, calls, log, stamp = self.run_build()
        self.assertEqual(result.returncode, 99, result.stderr)
        self.assertIn("test stopped before PCSX-Redux fetch", result.stderr)
        self.assertEqual(calls.read_text().splitlines(), list(STEPS))
        self.assertEqual(log.read_text().splitlines(), [f"fake cmake: {step}" for step in STEPS])
        self.assertTrue(stamp.is_file())


if __name__ == "__main__":
    unittest.main()
