#!/usr/bin/env python3
"""Build and run the PS1 save state reader test under ASan and UBSan for both releases."""

import subprocess
import sys
import tempfile
from pathlib import Path

from test_pngfast_fuzz import SANITIZER_MARKS, compiler, sanitizer_env, sdl_flags
from test_state_parts import COMPILE_TIMEOUT, PORT, ROOT, Part, run


def main() -> int:
    cc = compiler()
    if cc is None:
        print("FAIL  no C compiler (CC, cc, gcc, clang)")
        return 2
    test = Part(PORT / "tests.d/ps1statetest.cmake")
    cflags, libs = sdl_flags()
    with tempfile.TemporaryDirectory(prefix="ps1state-", dir=ROOT) as tmp:
        for version in ("US", "JP"):
            binary = Path(tmp) / f"{test.name}-{version}"
            cmd = [cc, "-std=gnu11", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                   "-fno-omit-frame-pointer", "-DPLATFORM_PC", f"-DVERSION_{version}", *test.defines,
                   "-I", str(PORT / "src"), "-I", str(ROOT / "include"), *cflags, *map(str, test.sources),
                   "-o", str(binary), *libs]
            subprocess.run(cmd, check=True, timeout=COMPILE_TIMEOUT)
            why, output = run(binary, 120)
            # LeakSanitizer needs ptrace. Where it cannot start, still require
            # a full ASan and UBSan run (as in test_fieldwalkmesh_asan.py).
            if why == "exit 86" and "LeakSanitizer has encountered a fatal error." in output and "ptrace" in output:
                print(f"{version}: LeakSanitizer unavailable (ptrace), running ASan and UBSan")
                env = sanitizer_env()
                env["ASAN_OPTIONS"] = env["ASAN_OPTIONS"].replace("detect_leaks=1", "detect_leaks=0")
                result = subprocess.run([str(binary)], cwd=tmp, env=env, timeout=120, check=True,
                                        capture_output=True, text=True)
                output = result.stderr + result.stdout
                why = "sanitizer report" if any(mark in output for mark in SANITIZER_MARKS) else None
            print(f"{version}: {output.strip()}")
            if why:
                print(f"FAIL  {test.name}: {why}")
                return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
