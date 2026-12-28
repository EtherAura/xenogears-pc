#!/usr/bin/env python3
"""Run PS1 state unpacking, inspection and start tests for both releases under ASan and UBSan."""

import os
import subprocess
import sys
import tempfile
from pathlib import Path

from test_pngfast_fuzz import SANITIZE, SANITIZER_MARKS, compiler, sanitizer_env, sdl_flags
from test_state_parts import COMPILE_TIMEOUT, PORT, ROOT, Part, run


def main() -> int:
    cc = compiler()
    if cc is None:
        print("FAIL  no C compiler (CC, cc, gcc, clang)")
        return 2
    tests = [Part(PORT / "tests.d" / f"{name}.cmake") for name in ("ps1unpacktest", "ps1statetest", "ps1starttest")]
    cflags, libs = sdl_flags()
    flags = [cc, "-std=gnu11", "-O1", "-g", *SANITIZE, "-fno-strict-aliasing", "-DPLATFORM_PC",
             "-I", str(PORT / "src"), "-I", str(ROOT / "include"), *cflags]
    with tempfile.TemporaryDirectory(prefix="ps1unpack-", dir=os.getenv("TMPDIR") or ROOT) as tmp:
        # The two vendored readers are independent of the release. Instrument each once.
        readers = {}
        for test in tests:
            for source in test.sources:
                if PORT / "third_party" in source.parents and source not in readers:
                    obj = Path(tmp) / (source.stem + ".o")
                    subprocess.run([*flags, "-c", source, "-o", obj], check=True, timeout=COMPILE_TIMEOUT)
                    readers[source] = obj
        for version in ("US", "JP"):
            for test in tests:
                binary = Path(tmp) / f"{test.name}-{version}"
                inputs = [readers.get(s, s) for s in test.sources]
                cmd = [*flags, f"-DVERSION_{version}", *test.defines, *inputs, "-o", binary, *libs]
                subprocess.run(cmd, check=True, timeout=COMPILE_TIMEOUT)
                why, output = run(binary, 120)
                # As in test_ps1state_asan.py, retry only the known ptrace startup failure.
                if why == "exit 86" and "LeakSanitizer has encountered a fatal error." in output and "ptrace" in output:
                    print(f"{version} {test.name}: LeakSanitizer unavailable (ptrace), running ASan and UBSan")
                    env = sanitizer_env()
                    env["ASAN_OPTIONS"] = env["ASAN_OPTIONS"].replace("detect_leaks=1", "detect_leaks=0")
                    result = subprocess.run([binary], cwd=tmp, env=env, timeout=120, check=True,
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
