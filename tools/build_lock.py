#!/usr/bin/env python3
"""One build of a build folder at a time: an advisory lock on DIR/.build.lock, held around a command.

    python tools/build_lock.py DIR CMD...      # run CMD holding DIR's lock; exits with CMD's status
    from build_lock import folder_lock          # with folder_lock(DIR): ... (the same lock, in Python)

tools/gates.sh and tools/port_tests.py configure and build shared folders (build/pc/gates, -jp, -updater,
-enhanced, the standalone test builds); two runs at once (parallel agents, each with its own XG_GATES_OUT)
would otherwise run two cmake --build or two configures in one folder. A second holder waits, saying so on
stderr, until the first is done. The lock dies with its holder (flock; msvcrt's byte lock on Windows), so
a killed build leaves nothing to clean up, and the file itself is kept: unlinking it would let a new holder
lock another inode while an old one still holds this one.

A command run here sees XG_BUILD_LOCKS (the folders its parents hold, os.pathsep-separated): a nested
folder_lock() or build_lock.py of one of them is a no-op instead of a wait on its own parent.
"""

from __future__ import annotations

import os
import subprocess
import sys
import time
from contextlib import contextmanager
from pathlib import Path

try:
    import fcntl
except ImportError:  # Windows (the MinGW port runs tools/port_tests.py too)
    fcntl = None
    import msvcrt

LOCK_NAME = ".build.lock"
HELD = "XG_BUILD_LOCKS"


def held() -> list[str]:
    return [x for x in os.environ.get(HELD, "").split(os.pathsep) if x]


def _try(handle) -> bool:
    if fcntl is not None:
        try:
            fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return False
        return True
    handle.seek(0)
    try:
        msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
    except OSError:
        return False
    return True


def _wait(handle) -> None:
    if fcntl is not None:
        fcntl.flock(handle, fcntl.LOCK_EX)
        return
    while not _try(handle):
        time.sleep(1)


def _unlock(handle) -> None:
    if fcntl is not None:
        fcntl.flock(handle, fcntl.LOCK_UN)
    else:
        handle.seek(0)
        msvcrt.locking(handle.fileno(), msvcrt.LK_UNLCK, 1)


@contextmanager
def folder_lock(folder: Path | str, who: str = "build_lock"):
    """Hold the folder's build lock (made, with the folder, if missing) for the block; wait for another holder."""
    folder = Path(folder).resolve()
    if str(folder) in held():
        yield
        return
    folder.mkdir(parents=True, exist_ok=True)
    with (folder / LOCK_NAME).open("a+") as handle:
        if not _try(handle):
            print(f"{who}: waiting for {folder} (another build of that folder is running)", file=sys.stderr, flush=True)
            _wait(handle)
        try:
            yield
        finally:
            _unlock(handle)


def run_locked(folder: Path | str, argv: list[str], **kw) -> subprocess.CompletedProcess:
    """subprocess.run(argv, **kw) holding the folder's lock; the command's own children see it held."""
    folder = Path(folder).resolve()
    supplied_env = kw.pop("env", None)
    env = dict(os.environ if supplied_env is None else supplied_env)
    env[HELD] = os.pathsep.join([*held(), str(folder)])
    with folder_lock(folder):
        return subprocess.run(argv, env=env, **kw)


def main() -> int:
    if len(sys.argv) < 3 or sys.argv[1] in ("-h", "--help"):
        print(__doc__.split("\n\n")[1].rstrip(), file=sys.stderr)
        return 2
    try:
        returncode = run_locked(sys.argv[1], sys.argv[2:]).returncode
    except FileNotFoundError as e:
        print(f"build_lock: {e}", file=sys.stderr)
        return 127

    return 128 - returncode if returncode < 0 else returncode


if __name__ == "__main__":
    sys.exit(main())
