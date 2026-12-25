#!/usr/bin/env python3
"""What the tools that run the PC port share (xg-89ft.53): the repository, a headless run's
environment, the disc images, the game's executable in a build, the GPU lock, and a test's checks.

    from xgrun import ROOT, DISCS, disc_image, headless_env, game_env, game_command, gpu_lock, Checks

ROOT          the repository: the folder above tools/
HEADLESS      a run with no window, no sound device and no settings file: XG_HEADLESS=1, SDL's
              offscreen video and dummy audio, XG_SETTINGS=none
headless_env  a run's environment: the caller's (or a given one) with HEADLESS over it and the
              keyword arguments over that; keep=(names) leaves only those XG_ variables of the base
game_env      a scripted game run in its own folder: headless_env, the stepped clock, the vblank it
              quits at, its memory cards and temporary files in that folder, the Vulkan device
              XG_VK_DEVICE names (else the one given: 1, the tools' usual)
DISCS         the disc images by key (us1, us2, jp1, jp2): Redump's names in bin/, relative to ROOT
disc_image    one of them as a path, by region (us, jp, USA, Japan) and disc number
game_executable, game_command
              the game in a build: the Original engine's xenogears or the Enhanced's
              xenogears-enhanced (port/CMakeLists.txt XG_ENGINE), or a Windows build's .exe, which
              game_command runs under Wine off Windows
gpu_lock      the Intel GPU lock every headless run on that GPU takes (tools/gpu_lock.sh, the art
              chapters' run.sh): XG_GPU_LOCK, else /tmp/xg-intel-gpu.lock. gpu_lock.held() holds it
              while any of this process's users does, and in a long batch lets other processes in every
              two minutes; gpu_locked() is that, and nothing on Windows
Checks        a test's checks: each call prints 'ok' or 'FAIL' and what was checked, and counts it
"""

from __future__ import annotations

import os
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
from pathlib import Path

try:
    import fcntl
except ImportError:  # Windows: no flock (the GPU lock is not taken there)
    fcntl = None

ROOT = Path(__file__).resolve().parent.parent

# ---- the headless run --------------------------------------------------------------------------------------

HEADLESS = {"XG_HEADLESS": "1", "SDL_VIDEO_DRIVER": "offscreen", "SDL_AUDIO_DRIVER": "dummy", "XG_SETTINGS": "none"}


def headless_env(base: dict | None = None, keep=None, **extra: str) -> dict:
    """base (default: this process's environment) with HEADLESS over it and extra over that. keep: when
    given, the XG_ variables of base that stay (every other XG_ one is left out; the rest of base stays)."""
    base = os.environ if base is None else base
    env = {k: v for k, v in base.items() if keep is None or not k.startswith("XG_") or k in keep}
    env.update(HEADLESS)
    env.update(extra)
    return env


def game_env(out: Path, quit_at: int, base: dict | None = None, keep=None, device: str = "1",
             **extra: str) -> dict:
    """A scripted run of the game whose folder is out: headless_env, XG_CLOCK=step, quitting at vblank
    quit_at (XG_QUIT_AT), memory cards in out/cards (XG_CARD_DIR), temporary files in out (TMPDIR), on
    the Vulkan device XG_VK_DEVICE names, else device; extra over all that."""
    env = headless_env(base, keep)
    env.update({"XG_CLOCK": "step", "XG_QUIT_AT": str(quit_at), "XG_CARD_DIR": str(Path(out) / "cards"),
                "XG_VK_DEVICE": env.get("XG_VK_DEVICE", device), "TMPDIR": str(out)})
    env.update(extra)
    return env


# ---- the disc images ---------------------------------------------------------------------------------------

REGIONS = {"us": "USA", "jp": "Japan"}


def disc_name(region: str, n: int | str) -> str:
    """Redump's name of a disc: region us or jp (or USA, Japan), disc 1 or 2."""
    return f"Xenogears ({REGIONS.get(region.lower(), region)}) (Disc {n})"


def disc_image(region: str, n: int | str, suffix: str = ".cue", root: Path | None = None) -> Path:
    """A disc's image in root's bin/ (default ROOT's), as tools/extract.py and the setup take it: its
    .cue (suffix=".bin": its track)."""
    name = disc_name(region, n)
    return (ROOT if root is None else root) / "bin" / name / f"{name}{suffix}"


# The four images by key, relative to the repository (statecheck.DISCS: tools look them up by key).
DISCS = {f"{r}{n}": disc_image(r, n).relative_to(ROOT).as_posix() for r in REGIONS for n in (1, 2)}

# ---- the executable ----------------------------------------------------------------------------------------

GAMES = ("xenogears", "xenogears-enhanced")  # the Original engine's (or both engines'), the Enhanced's


def game_executable(build: Path) -> Path:
    """The game in a build: xenogears or xenogears-enhanced, or either's .exe (a Windows build), the
    first that is there; build/xenogears when none is."""
    for name in GAMES:
        for path in (build / name, build / f"{name}.exe"):
            if path.exists():
                return path
    return build / GAMES[0]


def game_command(build: Path) -> list[str]:
    """The command that runs the build's game here: a Windows build's .exe under Wine off Windows."""
    exe = game_executable(build)
    return ["wine", str(exe)] if exe.suffix == ".exe" and os.name != "nt" else [str(exe)]


# ---- the GPU lock ------------------------------------------------------------------------------------------

# The Intel GPU lock every headless game run on that GPU shares (tools/gpu_lock.sh, the art chapters'
# run.sh): XG_GPU_LOCK, else this. Two jobs on the device at once from different processes can reset it
# (xg-dby).
GPU_LOCK = "/tmp/xg-intel-gpu.lock"


def gpu_lock_path() -> str:
    return os.environ.get("XG_GPU_LOCK") or GPU_LOCK


class GpuLock:
    """This process's hold of the GPU lock: taken while at least one of its users holds it.

    The users (tools/port_tests.py's GPU tests, side by side) share one flock; another process using the
    GPU (an art capture) runs before the first or after the last of them, never beside one. Opened
    read-only, like tools/gpu_lock.sh: the file may belong to another account, and with
    fs.protected_regular an O_CREAT open of it in /tmp is refused. The descriptor is not inherited
    (O_CLOEXEC), so a user's own children never hold it. Needs flock (not on Windows).

    A long batch lets the others in (xg-h8en9): with several workers some run is always on, and one
    process kept the lock from its first run to its last (the save-state check over every release: two
    hours). Once this process has had it for SHARE seconds, whoever asks next waits for the running users
    to end, and the lock stays free for PAUSE seconds: those waiting in other processes take it first. A
    thread that holds the lock already never waits for that (its own hold would have to end first).
    """

    SHARE = 120.0  # seconds this process goes on taking new users in
    PAUSE = 1.0    # seconds the lock is free then: the kernel wakes those waiting, and one of them has it

    def __init__(self):
        self.door = threading.Lock()   # new users come in one at a time; held while waiting for the running ones
        self.mutex = threading.Lock()  # the fields below; held while waiting for the flock
        self.users = 0
        self.fd: int | None = None
        self.none = threading.Event()  # no users
        self.none.set()
        self.since = float("-inf")     # since when this process has the lock, but for gaps shorter than PAUSE
        self.left = float("-inf")      # when its last user let it go
        self.mine = threading.local()  # .holds: how often this thread holds it now

    @staticmethod
    def take(path: str) -> int:
        try:
            fd = os.open(path, os.O_RDONLY | os.O_CLOEXEC)
        except FileNotFoundError:  # the first user makes it (tools/gpu_lock.sh's mode)
            try:
                os.close(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_CLOEXEC, 0o644))
            except FileExistsError:
                pass
            fd = os.open(path, os.O_RDONLY | os.O_CLOEXEC)
        try:
            fcntl.flock(fd, fcntl.LOCK_EX)
        except BaseException:
            os.close(fd)
            raise
        return fd

    def let_others_in(self) -> None:
        """After SHARE seconds: the running users end, and the lock is free for PAUSE. Should they not end
        within SHARE seconds more (one of them may wait for the very thread that asks), it stays shared."""
        if time.monotonic() - self.since < self.SHARE:
            return
        if self.none.wait(self.SHARE):
            time.sleep(max(0.0, self.left + self.PAUSE - time.monotonic()))
        else:
            self.since = time.monotonic()

    def enter(self) -> None:
        with self.mutex:
            if self.users == 0:
                self.fd = self.take(gpu_lock_path())
                if time.monotonic() - self.left >= self.PAUSE:
                    self.since = time.monotonic()
                self.none.clear()
            self.users += 1

    def leave(self) -> None:
        with self.mutex:
            self.users -= 1
            if self.users == 0:
                fd, self.fd = self.fd, None
                try:
                    fcntl.flock(fd, fcntl.LOCK_UN)
                finally:
                    os.close(fd)
                    self.left = time.monotonic()
                    self.none.set()

    @contextmanager
    def held(self):
        holds = getattr(self.mine, "holds", 0)
        if holds:
            self.enter()
        else:
            with self.door:
                self.let_others_in()
                self.enter()
        self.mine.holds = holds + 1
        try:
            yield
        finally:
            self.mine.holds = holds
            self.leave()


gpu_lock = GpuLock()


@contextmanager
def gpu_locked(enabled: bool = True):
    """The GPU lock held for a block (shared with this process's other users); nothing when not
    enabled or where there is no flock (Windows)."""
    if not enabled or fcntl is None:
        yield
        return
    with gpu_lock.held():
        yield


# ---- a test's parts ----------------------------------------------------------------------------------------

def side_by_side(parts, each: int = 1) -> None:
    """A test's parts (functions of no arguments that share nothing: a folder, ports and runs of their own each),
    several at a time: as many as the budget of tools/yield.sh (XG_YIELD_JOBS; without one, a quarter of the CPUs)
    has room for with `each` processes a part, at least one. Every part ends before this returns; the first one's
    error, in their order, is then raised, and the others are printed."""
    budget = os.environ.get("XG_YIELD_JOBS", "")
    room = int(budget) if budget.isdigit() else (os.cpu_count() or 4) // 4
    with ThreadPoolExecutor(max_workers=max(1, room // each)) as pool:
        errors = [e for e in [run.exception() for run in [pool.submit(part) for part in parts]] if e is not None]
    for e in errors[1:]:
        print(f"{type(e).__name__}: {e}", flush=True)
    if errors:
        raise errors[0]


# ---- a test's checks ---------------------------------------------------------------------------------------

class Checks:
    """A test's checks. check = Checks(); check(ok, what[, detail]) prints 'ok    what' or 'FAIL  what'
    (the detail indented under a failure), keeps what failed in check.failures and returns ok."""

    def __init__(self):
        self.failures: list[str] = []

    def __call__(self, ok, what: str, detail: str = "") -> bool:
        ok = bool(ok)
        print(f"{'ok  ' if ok else 'FAIL'}  {what}" + (f"\n      {detail.strip()}" if not ok and detail.strip() else ""),
              flush=True)
        if not ok:
            self.failures.append(what)
        return ok
