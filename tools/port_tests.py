#!/usr/bin/env python3
"""Build and run every PC port unit test with the arguments it needs.

    python tools/port_tests.py [--build build/pc/release] [--no-build]
                               [--no-gpu] [-k SUBSTR] [--list] [--jobs N]
                               [--test-load L]

The tests are the targets of port/tests.d (one file per test: a new test adds
its file there and its source) and port/tests.txt, together every test
executable port/CMakeLists.txt declares (its configuration stops when they
differ), each built and run as its line says (with -k, the ones it picks only,
and the game for one that plays it), plus the standalone SPU and CD loader
tests (port/src/spu/test/build.sh, port/src/cd/test/build.sh). Each runs headless
(XG_SETTINGS=none, XG_HEADLESS=1, SDL offscreen video and dummy audio) with
its own scratch directory under build/port_tests/. Only selected tests reset
their scratch. One invocation owns an output directory at a time; a second
fails immediately (use XG_PORT_TESTS_OUT for a separate run). Settings tests run their
'check' mode in one directory and 'write' then 'read' in another.

A test that takes arguments says its runs in its own port/tests.d file, a line
each, under its "# test: planned" (or "plain": it runs once without any too):

    # run: <name> [arguments...]

The line is split like a shell's (no shell runs it), and the run is reported
under <name>. In the arguments {scratch} is a scratch directory of the run's
own, {scratch:<group>} one that the file's runs naming that group share, in the
file's order (one writes it, the next reads it):

    # run: cardtest-write write {scratch:saved}/settings.ini
    # run: cardtest-read read {scratch:saved}/settings.ini

A run that needs more (an environment of its own, a timeout, a disc image, an
output to match) is planned in Runner.plan_own; a test that opens a Vulkan
device or depends on the real clock is named in GPU or CLOCK.

Some tests need things that are never committed: the disc images under bin/
(Redump names, as in config/<ver>/disc.yaml) or fixtures cut from them under
work/ (work/regional/button-vram-*.bin, work/issue-portraits/<ver>-d<n>/). Without them the test is skipped,
not failed. GPU tests need a Vulkan 1.3 device; --no-gpu skips them.

EXTRAS are scripted runs of `xenogears --extras` (XG_EXTRAS_SCRIPT) whose
output must match a pattern: they need the disc image and a Vulkan device.

--changed BASE runs only the tests that what changed since the branch or commit
BASE can affect (tools/changed.py: ninja's record of what each program was
compiled from; the game's own runs for a change in the game). The nightly run
leaves none out.

KNOWN lists failures already tracked: they print as 'known' and don't fail
the run.

--jobs N runs independent tests side by side (default: the CPU count, at
most 8; --jobs 1 runs every test one after another, in order). Tests that
share a scratch directory or an executable stay in their order, one at a time;
at most GPU_SLOTS (2) GPU tests share the Vulkan device; CLOCK tests (the wall
clock) and ALONE ones run with nothing else running. A test that fails while
sharing the host is rerun alone; if it then passes, its line says it failed
only when shared and later runs keep it alone (OUT/alone-only.txt; move it to
ALONE). A failed run whose output reports a lost Vulkan device ('vulkan: ...
failed (-4)', a host GPU reset) is rerun alone, with any --jobs, after a pause
of DEVICE_SETTLE seconds for the device to settle: at most DEVICE_RECOVERIES
(2) such reruns per test, the rerun alone of a run that lost it when shared
being the first. Passing one, the test is ok and its line says DEVICE LOST;
losing the device every time, it fails marked DEVICE LOST; failing some other
way, it fails as that failure, the loss told. No test that lost the device is
kept alone. Each rerun leaves the run before it in NAME.lostN.log.

--test-load L (a positive number; default: no cap) also caps the tests
running at once by the host's load, as ctest --test-load does: while at
least one test runs, no new one starts while the 1-minute load average
(plus one for each test the same scheduling pass has already started, which
the average cannot show yet) is at or above L; the scheduler
looks again every LOAD_POLL seconds or when a test ends. With nothing
running the next test always starts, so the run never stalls. CLOCK and
ALONE tests still run alone. --jobs 1 is unaffected.

GPU tests run holding the Intel GPU lock (/tmp/xg-intel-gpu.lock, or
XG_GPU_LOCK; flock, as tools/gpu_lock.sh and the art chapters' run.sh take
it), shared by this run's GPU tests and released whenever none is running, and
in a long run every two minutes, for those waiting (xgrun.GpuLock): another
process's GPU jobs never run beside one of them. Not on Windows.

Building takes the build folder's lock (tools/build_lock.py), as tools/gates.sh
does, so two runs on one build never build it at once; the standalone CD and SPU
test builds take their own folders' locks.

Prints one line per test, in the same order whatever --jobs is, and a summary
starting with 'port-tests'. Exit status: the number of failed tests; with -k, at
least 1 when no test name contains the pattern or every test it selects was
skipped (a filtered run that ran nothing proves nothing).
"""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack, contextmanager
import os
import queue
import re
import shlex
import shutil
import subprocess
import sys
import time
from pathlib import Path
from typing import NamedTuple

import changed
from build_lock import folder_lock
from xgrun import disc_image, game_executable, gpu_lock, gpu_lock_path, headless_env

try:
    import fcntl
except ImportError:  # Windows (the MinGW port runs this suite too): msvcrt's byte-range lock
    fcntl = None
    import msvcrt

ROOT = Path(__file__).resolve().parent.parent
# Logs and scratch: XG_PORT_TESTS_OUT, else XG_GATES_OUT's port_tests (parallel
# gate runs keep their own), else build/port_tests.
OUT = Path(os.environ.get("XG_PORT_TESTS_OUT") or
           (Path(os.environ["XG_GATES_OUT"]) / "port_tests" if os.environ.get("XG_GATES_OUT") else
            ROOT / "build" / "port_tests")).resolve()
TIMEOUT = 300
# --jobs: the default's cap, and the most a caller may ask for.
DEFAULT_JOBS_CAP = 8
MAX_JOBS = 64
# --test-load: how long the scheduler waits, holding new tests back for the
# load, before it looks at the load average again (or at a finished test).
LOAD_POLL = 1.0


def load_average() -> float:
    """The host's 1-minute load average (0 where the system reports none, as on Windows)."""
    try:
        return os.getloadavg()[0]
    except (AttributeError, OSError):
        return 0.0


class OutputBusy(Exception):
    pass


def try_lock(handle) -> bool:
    """Lock the open lock file without waiting; False if another run holds it."""
    if fcntl is not None:
        try:
            fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return False
        return True
    # Its first byte (beyond the end of the empty file is allowed); Windows,
    # like flock, drops the lock when the owning process exits.
    handle.seek(0)
    try:
        msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
    except OSError:
        return False
    return True


def unlock(handle) -> None:
    if fcntl is not None:
        fcntl.flock(handle, fcntl.LOCK_UN)
    else:
        handle.seek(0)
        msvcrt.locking(handle.fileno(), msvcrt.LK_UNLCK, 1)


@contextmanager
def output_lock():
    """Own logs and fixtures through build and execution; crashes release it.

    Keep the lock file: unlinking it would let a new invocation lock another
    inode while an existing invocation still owns this one.
    """
    OUT.mkdir(parents=True, exist_ok=True)
    with (OUT / ".lock").open("a+") as handle:
        if not try_lock(handle):
            raise OutputBusy(f"{display_path(OUT)} is in use by another port-tests run; "
                             "set XG_PORT_TESTS_OUT to a different directory")
        try:
            yield
        finally:
            unlock(handle)


def display_path(path: Path) -> Path:
    return path.relative_to(ROOT) if path.is_relative_to(ROOT) else path


# The GPU tests' hold of the Intel GPU lock is tools/xgrun.py's gpu_lock (GPU_LOCK, gpu_lock_path):
# taken while at least one of them runs, shared by those GPU_SLOTS lets run side by side, so another
# process's GPU job runs before the first or after the last of them; CPU-only tests never take it.

# GPU tests whose own children take the GPU lock (test_battle_speed.py runs the game
# under tools/gpu_lock.sh on the Intel GPU): holding it around them would deadlock.
SELF_LOCKED = {"battle-speed"}

# test -> a tracked failure; a failure prints as 'known' and doesn't count.
# (gputest's intermittent 2x resident texture/CLUT failures, xg-htn.35.83,
# were a wall-clock vblank switching the upscaled copy off mid-test; fixed in
# gputest's useScale.)
KNOWN: dict[str, str] = {}

# Tests that open a Vulkan device (xenogears: the extras' scripted checks).
GPU = {
    "celgputest",
    "scenepairgputest", "framesharetest", "widefiltertest",
    "orderedgputest", "cpueffecttest", "highrefreshtest", "autoresolutiontest", "interpolationgputest", "distortion-replay", "transitiontest",
    "distortiontest", "driverfiltergputest", "geometrytest", "glyphgputest", "gputest",
    "moviepacktest", "pipelinecachegputest", "preshadergputest", "presentfiltertest", "presenttest", "promptgputest", "scene_effects_offtest", "scene_lamptest", "slangtest", "texturefiltertest",
    "textureedgetest", "texturepackgputest", "portraitgputest", "texturetest", "verticaltest", "vulkandummytest",
    "xenogears",
}

# Tests whose result depends on the host's real clock (keyed by test name, or
# like GPU): netplaytest (loopback peers and wall-clock pauses), hostpolltest
# (a timer 4 ms ahead of the next vblank, XG_CLOCK unset), battlespeedtest
# (the hardware clock's rate against SDL's), high-refresh (its real and poll
# clocks: host samples against real deadlines, SDL_Delay gaps), battle-hw-pacing
# (highrefreshtest's real clock: vblanks due over a 25 ms delay), battle-speed
# (4x on the real clock: vblank spacing, the sound device never dry). Other
# load on the host could fail them.
CLOCK = {"netplaytest", "hostpolltest", "battlespeedtest", "high-refresh", "battle-hw-pacing", "battle-speed"}

# Tests that failed only while sharing the host (the report says so, and the
# run lists them in OUT/ALONE_FILE so that later runs there keep them alone):
# move them here, by test name.
ALONE: set[str] = set()
ALONE_FILE = "alone-only.txt"

# The port's report of a lost Vulkan device before it aborts (port/src/gpu/vk.c's
# check: "vulkan: CALL failed (-4) at FILE:LINE"; -4 is VK_ERROR_DEVICE_LOST), on a
# line of its own. A host GPU reset makes every process on the device report it
# (xg-au4): a failed run with that line is marked with DEVICE_LOST_MARK and rerun
# with nothing else running, after settle(DEVICE_SETTLE), at most DEVICE_RECOVERIES
# times over the test's whole outcome (Runner.recover). Every rerun is judged as
# any run is (exit status, expected output); the line passes nothing, and in a
# passing run it changes nothing. No test that lost the device is written to
# ALONE_FILE.
DEVICE_LOST = re.compile(r"^vulkan: \S.* failed \(-4\)(?: at \S+)?$", re.M)
DEVICE_LOST_MARK = "DEVICE LOST"
DEVICE_RECOVERIES = 2
# Seconds before each recovery rerun: a guess at what the driver's reset takes (not
# measured). A test that keeps losing the device adds at most twice this.
DEVICE_SETTLE = 5.0


def device_lost(text: str) -> str | None:
    """The first line of a test's output reporting a lost Vulkan device, if any."""
    m = DEVICE_LOST.search(text)
    return m.group(0) if m else None


# A test's report that a process it started died of SIGABRT (xg-oevj): a line of its
# own, CHILD_ABORT_MARK, then which run it was, its exit status and the end of its
# log, all on that one line (tools/test_battle_speed.py's run writes it). run_job keeps
# every such line from every run of a test, passed or failed, reruns included
# (Job.child_aborts). The summary line carries them after its counts: of this suite's
# output, tools/gates.sh keeps only that line in its report. The report is a
# diagnostic only: no test's status, rerun or result depends on it.
CHILD_ABORT_MARK = "child abort (diagnostic, not a result): "
CHILD_ABORT = re.compile("^" + re.escape(CHILD_ABORT_MARK) + "(.*)$", re.M)
CHILD_ABORT_LINE = 500    # characters of one report the summary carries
CHILD_ABORT_REPORTS = 4   # reports the summary carries (the first ones; the rest are counted)
# What a child's text in a report must not be taken for: this suite's, the battle-speed
# script's and the gates' result, rerun and device-lost markers (lowercased, their
# spaces, colons and hyphens made '_'), and control or invisible characters ('?').
_MARKERS = re.compile(r"(?i)device[\s_-]*lost|failed only when shared|recovery rerun|lost again|child abort|"
                      r"port[\s_-]*tests:|battle[\s_-]*speed:|all gates pass|gate\(s\) failed|\bFAIL\b|"
                      r"\b\d+ (?:ok|failed|known|skipped|checks ok)\b")
_CONTROLS = re.compile(r"[\x00-\x1f\x7f-\x9f\u200b-\u200f\u2028-\u202e\u2060-\u206f\ufeff]")


def plain_line(text: str, limit: int) -> str:
    """text as one line of at most limit characters that passes for none of _MARKERS."""
    text = _CONTROLS.sub(lambda m: " " if m.group(0) == "\t" else "?", text)
    text = _MARKERS.sub(lambda m: re.sub(r"[\s:-]", "_", m.group(0).lower()), text)
    return text if len(text) <= limit else text[:limit - 3] + "..."


def child_abort_note(reports: list[tuple[str, str]]) -> str:
    """What the summary line appends for (test, report) pairs: the first CHILD_ABORT_REPORTS."""
    shown = [f"[{n}] {name}: {text}" for n, (name, text) in enumerate(reports[:CHILD_ABORT_REPORTS], 1)]
    more = len(reports) - len(shown)
    return (f"{len(reports)} child abort(s), diagnostics, not results: " + " ".join(shown) +
            (f" [and {more} more in the tests' logs]" if more else ""))


def settle(secs: float) -> None:
    """Wait for a reset device to settle: called with no test running and no GPU lock held."""
    time.sleep(secs)

# With --jobs > 1: CLOCK and ALONE tests run with nothing else running; at
# most GPU_SLOTS GPU tests share the Vulkan device at a time.
GPU_SLOTS = 2

# Scripted runs of the extras (xenogears --extras with XG_EXTRAS_SCRIPT): name
# -> (script, a regular expression its output must match).
EXTRAS = {
    # Home > Visuals > Gallery (xg-htn.35.91): the gallery opened from the
    # visual library lists the movies and scenes its disc scan finds.
    "extras-visuals-gallery": (
        "2 open visuals\n4 do section gallery\n6 do wait\n8 leave\n",
        r"extras: Gallery: [1-9]\d* movies, [1-9]\d* places the game plays them, [1-9]\d* scenes"),
    # The gallery with a gamepad (xg-htn.35.93): the cursor starts in the
    # movie list, Left there stays in the gallery, L1/R1 change its tabs
    # (wrapping) and Back returns to the library's index.
    "extras-gallery-gamepad": (
        "2 open visuals\n4 do section gallery\n6 do wait\n10 nav open\n12 pad left\n16 nav left\n"
        "18 pad r1\n24 nav r1\n26 pad l1\n30 pad l1\n36 nav l1l1\n38 pad b\n44 nav back\n46 leave\n",
        r"(?s)nav open: \w+ ##extras/##gmovies.*nav left: \w+ ##extras/##gmovies.*"
        r"nav r1: \w+ ##extras/##gpics.*nav l1l1: \w+ ##extras/##gscenes.*nav back: \w+ ##extras/##sections"),
    # The bestiary (xg-htn.35.25): the enemies, their battles and a row's details read from the disc.
    "extras-bestiary": (
        "2 open bestiary\n4 do wait\n6 do info\n8 do select #3\n10 do info\n12 leave\n",
        r"(?s)bestiary: [1-9]\d* entries .* from [1-9]\d* records, [1-9]\d* places.*bestiary: selected .*: [1-9]\d* records, [1-9]\d* places"),
    # The battle scene's moves (xg-htn.35.29/30): Fei's commands, a Weltall
    # deathblow against a Gear and an enemy's scripted turn each play their
    # native sequence to its end.
    "extras-battle-moves": (
        "2 open battle\n4 do setup 0 0 0\n6 do catalog\n8 do move 0 3 5 7 0 1\n10 do finish 3000\n"
        "12 do setup 0 0 2 1 0\n14 do catalog\n16 do move 0 3 5 3 0 1\n18 do finish 3000\n"
        "20 do move 3 0 6 0 0 1\n22 do finish 3000\n24 leave\n",
        r"(?s)battle catalog: actor 0 form 0 slot 0 enemy 0/0: 7 attacks, 13 deathblows, 0 infinity, 8 ethers.*"
        r"battle finish: actor 0 form 0 enemy 0/0 move 5 7 0: ended.*"
        r"battle catalog: actor 0 form 1 slot 0 enemy 2/0: 6 attacks, 9 deathblows, 3 infinity, 6 ethers.*"
        r"battle finish: actor 0 form 1 enemy 2/0 move 5 3 0: ended.*"
        r"battle finish: actor 0 form 1 enemy 2/0 move 6 0 0: ended"),
}

# The test targets: each target and its words, how this runner runs it (one of KINDS) and "extras" for one a
# build without the extras lacks. A test is a file of port/tests.d, <target>.cmake, with its words in the line
# "# test: <how> [extras]" (a new test adds that file and its source, and edits no list: port/CMakeLists.txt,
# "The port's unit tests"), or a line of port/tests.txt, whose header explains the words. port/CMakeLists.txt
# stops when its test targets and the two differ; tools/test_port_tests.py fails when the plan below and they do.
TESTS_LIST = ROOT / "port" / "tests.txt"
TESTS_DIR = ROOT / "port" / "tests.d"
KINDS = ("plain", "settings", "planned", "elsewhere")
# A port/tests.d file's line, as the end of port/CMakeLists.txt checks it, and its call.
TEST_LINE = re.compile(rf"# test:[ \t]+({'|'.join(KINDS)})([ \t]+extras)?[ \t]*")
TEST_CALL = re.compile(r"^[ \t]*xg_\w*test\s*\(\s*([^\s()]+)", re.M)  # xg_port_test(<target>, xg_gameplay_test(<target>
# Its runs with arguments, lines "# run: <name> [arguments...]" (the docstring above), and who may have them. A run's
# name is its log's and its {scratch}'s, a group's is part of its {scratch:<group>}'s: plain file names, both. Only
# this file reads these lines; to the configuration they are comments.
RUN_LINE = "# run:"
RUN_KINDS = ("plain", "planned")
RUN_NAME = re.compile(r"\w(?:[\w.-]*\w)?", re.ASCII)
RUN_SCRATCH = re.compile(r"\{scratch(?::([^{}]*))?\}")


class FileRun(NamedTuple):
    """A RUN_LINE line of a port/tests.d file: a run of the file's target."""
    file: Path
    target: str
    name: str
    args: tuple[str, ...]

    def scratch_name(self, group: str | None) -> str:
        """The directory of {scratch} (group None) or {scratch:<group>}. No run's or group's name has a '+' in it, so
        a group's directory is no run's own, no other file's, and inside neither."""
        return self.name if group is None else f"{self.target}+{group}"

    def scratches(self) -> list[str]:
        return [self.scratch_name(m[1]) for arg in self.args for m in RUN_SCRATCH.finditer(arg)]

    def arguments(self, dirs: dict[str, Path]) -> list[str]:
        """The arguments, the directories (by scratch_name) in their places."""
        return [RUN_SCRATCH.sub(lambda m: str(dirs[self.scratch_name(m[1])]), arg) for arg in self.args]


def read_tests(path: Path = TESTS_LIST) -> dict[str, tuple[str, ...]]:
    tests: dict[str, tuple[str, ...]] = {}
    for n, line in enumerate(path.read_text().splitlines(), 1):
        words = line.split("#", 1)[0].split()
        if not words:
            continue
        name, *how = words
        if not how or how[0] not in KINDS or set(how[1:]) - {"extras"} or name in tests:
            raise ValueError(f"{path}:{n}: {line.strip()!r}: not '<target> {'|'.join(KINDS)} [extras]', "
                             "each target once")
        tests[name] = tuple(how)
    return tests


def read_runs(path: Path, how: str, text: str) -> list[FileRun]:
    """The runs a port/tests.d file, a test of the kind how, says itself, in its order."""
    runs = []
    for line in text.splitlines():
        if not line.startswith(RUN_LINE):
            continue
        where = f"{path}: {line!r}"
        if how not in RUN_KINDS:
            raise ValueError(f"{where}: only a {' or '.join(RUN_KINDS)} test says its runs, not one of '{how}'")
        try:
            words = shlex.split(line[len(RUN_LINE):])
        except ValueError as e:
            raise ValueError(f"{where}: {e}") from None
        if not words or line[len(RUN_LINE)] not in " \t":
            raise ValueError(f"{where}: not '{RUN_LINE} <name> [arguments...]'")
        name, *args = words
        groups = [m[1] for arg in args for m in RUN_SCRATCH.finditer(arg) if m[1] is not None]
        for word in (name, *groups):
            if not RUN_NAME.fullmatch(word):
                raise ValueError(f"{where}: {word!r} names no run or group: letters, digits and _, with . and - "
                                 "between them")
        if any(c in RUN_SCRATCH.sub("", arg) for arg in args for c in "{}"):
            raise ValueError(f"{where}: a placeholder other than {{scratch}} and {{scratch:<group>}}")
        runs.append(FileRun(path, path.stem, name, tuple(args)))
    return runs


def load_test_files(folder: Path) -> list[tuple[str, tuple[str, ...], list[FileRun]]]:
    """port/tests.d's tests, one file each, in their names' order whatever order the folder lists them in: each one's
    target, words and runs."""
    tests: list[tuple[str, tuple[str, ...], list[FileRun]]] = []
    named: dict[str, Path] = {}  # run -> its file
    for path in sorted(folder.glob("*.cmake"), key=lambda p: p.name):
        text = path.read_text(encoding="utf-8")
        lines = [x for x in text.splitlines() if x.startswith("# test:")]
        if len(lines) != 1 or not TEST_LINE.fullmatch(lines[0]):
            raise ValueError(f"{path}: needs one line '# test: {'|'.join(KINDS)} [extras]'")
        declared = sorted(set(TEST_CALL.findall(text)))
        if declared != [path.stem]:
            raise ValueError(f"{path}: declares {', '.join(declared) or 'no test'}: the file has its target's name, "
                             f"xg_port_test({path.stem} ...), and declares no other")
        how = tuple(lines[0].split()[2:])
        runs = read_runs(path, how[0], text)
        for run in runs:
            if run.name in named:
                raise ValueError(f"{path}: '{RUN_LINE} {run.name}': a run of {named[run.name]} has that name already")
            named[run.name] = path
        tests.append((path.stem, how, runs))
    return tests


def read_test_files(folder: Path = TESTS_DIR) -> dict[str, tuple[str, ...]]:
    """port/tests.d's tests and their words."""
    return {target: how for target, how, _ in load_test_files(folder)}


def read_test_runs(folder: Path = TESTS_DIR) -> dict[str, list[FileRun]]:
    """The runs port/tests.d's files say themselves, for each target with any."""
    return {target: runs for target, _, runs in load_test_files(folder) if runs}


def all_tests(path: Path = TESTS_LIST, folder: Path = TESTS_DIR) -> dict[str, tuple[str, ...]]:
    """port/tests.txt's tests in its order, then port/tests.d's in their names'."""
    tests = read_tests(path)
    for name, how in read_test_files(folder).items():
        if name in tests:
            raise ValueError(f"{folder / name}.cmake: {name} is a line of {path} too: keep one of the two")
        tests[name] = how
    return tests


TESTS = all_tests()
RUNS = read_test_runs()
# Tests that take no arguments (RUNS or plan_own() may run them with some as well).
PLAIN = [t for t, how in TESTS.items() if how[0] == "plain"]
# Settings tests: DIR check, then DIR write and DIR read in a fresh DIR.
SETTINGS = [t for t, how in TESTS.items() if how[0] == "settings"]

def disc(region: str, n: int) -> Path:
    return disc_image(region, n, root=ROOT)


def build_extras(build: Path) -> bool:
    cache = build / "CMakeCache.txt"
    text = cache.read_text(errors="replace") if cache.exists() else ""
    return re.search(r"^XG_EXTRAS:\w+=(OFF|0|FALSE|NO)$", text, re.M | re.I) is None


def build_version(build: Path) -> str:
    cache = build / "CMakeCache.txt"
    if cache.exists():
        m = re.search(r"^XG_VERSION:\w+=(\w+)", cache.read_text(errors="replace"), re.M)
        if m:
            return m.group(1).upper()
    return "US"


class Job:
    """One test subprocess: what to run and what it shares with other tests."""

    def __init__(self, name: str, argv: list[str], env: dict, timeout: int, expect: str | None,
                 key: str, resources: set, alone: bool = False):
        self.name, self.argv, self.env, self.timeout, self.expect = name, argv, env, timeout, expect
        self.key = key              # GPU, CLOCK and KNOWN's key: the target, else the executable
        self.gpu = key in GPU       # one of GPU_SLOTS on the device
        self.alone = alone or bool({name, key} & (CLOCK | ALONE))  # nothing else running
        self.resources = resources  # tests sharing one stay in order on one worker
        # Each failed run's device-lost line (run_job appends, on the thread running
        # it; one run at a time, read by the scheduler only once that run's result is in).
        self.device_lost: list[str] = []
        # Every run's CHILD_ABORT reports, passed or failed (run_job appends, as above;
        # read once every run has ended, for the summary).
        self.child_aborts: list[str] = []
        self.recoveries = 0        # recovery reruns so far, of DEVICE_RECOVERIES (the scheduler's thread)


class Test:
    """A line of the report: a skip or a failure known while planning, or a Job's result."""

    def __init__(self, name: str, job: Job | None = None, result: tuple[str, str] | None = None):
        self.name, self.job, self.result = name, job, result


def read_alone() -> set[str]:
    """The tests earlier runs in OUT found failing only when shared."""
    path = OUT / ALONE_FILE
    return {x.strip() for x in path.read_text().splitlines() if x.strip()} if path.exists() else set()


def run_job(job: Job) -> tuple[str, str]:
    """Run one test to its end (killed at its timeout); its status and detail.

    Touches only the job's own log; the worker threads call it. A GPU test
    runs holding the GPU lock (its timeout and time start once it has it).
    """
    log = OUT / f"{job.name}.log"
    log.parent.mkdir(parents=True, exist_ok=True)
    with ExitStack() as held:
        if job.gpu and job.name not in SELF_LOCKED and fcntl is not None:
            try:
                held.enter_context(gpu_lock.held())
            except OSError as e:  # the lock file cannot be opened or locked: the test did not run
                return "FAIL", f"GPU lock {gpu_lock_path()}: {e}"
        start = time.monotonic()
        try:
            with log.open("w") as f:
                p = subprocess.run(job.argv, env=job.env,
                                   stdout=f, stderr=subprocess.STDOUT, timeout=job.timeout,
                                   cwd=OUT)
            code = p.returncode
        except subprocess.TimeoutExpired:
            code = "timeout"
        secs = time.monotonic() - start
    text = log.read_text(errors="replace")
    job.child_aborts += [plain_line(m.group(1), CHILD_ABORT_LINE) for m in CHILD_ABORT.finditer(text)]
    lines = [x for x in text.splitlines() if x.strip()]
    last = lines[-1] if lines else "(no output)"
    if code == 0 and job.expect is not None:
        m = re.search(job.expect, text)
        if m is None:
            code = "no match"
        else:
            last = m.group(0)
    if code == 0:
        return "ok", f"{last[:90]} ({secs:.1f}s)"
    if job.key in KNOWN:
        return "known", f"{KNOWN[job.key]}: {last[:60]}"
    lost = device_lost(text)
    if lost is not None:
        job.device_lost.append(lost)
        return "FAIL", f"{DEVICE_LOST_MARK} ({lost[:90]}): exit {code}: {last[:90]} (log {display_path(log)})"
    return "FAIL", f"exit {code}: {last[:90]} (log {display_path(log)})"


def chains(tests: list[Test]) -> list[list[Test]]:
    """Group the tests that share a resource (transitively), each group in its order."""
    parent = list(range(len(tests)))

    def find(i: int) -> int:
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    owner: dict = {}
    for i, t in enumerate(tests):
        for r in sorted(t.job.resources):
            if r in owner:
                parent[find(i)] = find(owner[r])
            else:
                owner[r] = i
    groups: dict[int, list[Test]] = {}
    for i, t in enumerate(tests):
        groups.setdefault(find(i), []).append(t)
    return sorted(groups.values(), key=lambda g: tests.index(g[0]))


class Runner:
    def __init__(self, build: Path, gpu: bool, pattern: str | None, listing: bool, jobs: int = 1,
                 test_load: float | None = None):
        self.build = build
        self.gpu = gpu
        self.pattern = pattern
        self.chosen: set[str] | None = None  # --changed: the tests the change can affect
        self.listing = listing
        self.jobs = jobs
        self.test_load = test_load  # --test-load: None, no cap
        self.results: list[tuple[str, str, str]] = []  # name, status, detail
        self.tests: list[Test] = []    # every report line, in the order planned
        self.printed = 0               # tests[:printed] are in results and printed
        self.scratches: list[Path] = []
        self.alone_only = read_alone()  # ALONE_FILE's tests, run alone like ALONE's
        # The scheduler's decisions, in order (main thread): ("start" | "alone" | "retry" |
        # "recover", test, the tests running then).
        self.trace: list[tuple[str, str, frozenset]] = []
        self.env = headless_env()

    def scratch(self, name: str, *tests: str) -> Path:
        """Reset a fixture only if one of its consumers is selected.

        Some fixtures have multiple consumers (write then read); prepare them
        once per group, preserving their contents between subprocesses.
        Planning resets them all before any test runs; the tests naming one
        run in order on one worker.
        """
        d = OUT / "scratch" / name
        if not self.listing and any(self.wanted(t) for t in (tests or (name,))):
            shutil.rmtree(d, ignore_errors=True)
            d.mkdir(parents=True)
        self.scratches.append(d)
        return d

    def wanted(self, name: str) -> bool:
        return (self.pattern is None or self.pattern in name) and (self.chosen is None or name in self.chosen)

    def record(self, name: str, status: str, detail: str) -> None:
        self.tests.append(Test(name, result=(status, detail)))
        self.flush()

    def flush(self) -> None:
        """Print the finished tests at the head of the plan (on the main thread only)."""
        while self.printed < len(self.tests) and self.tests[self.printed].result is not None:
            t = self.tests[self.printed]
            status, detail = t.result
            self.results.append((t.name, status, detail))
            print(f"  {status:5} {t.name:34} {detail}", flush=True)
            self.printed += 1

    def skip(self, name: str, why: str) -> None:
        if self.wanted(name):
            self.record(name, "skip", why)

    def run(self, name: str, exe: Path, *args, env: dict | None = None,
            target: str | None = None, expect: str | None = None, timeout: int = TIMEOUT) -> None:
        """Plan a test; execute() runs it."""
        if not self.wanted(name):
            return
        if self.listing:
            print(f"  {name:34} {exe.name} {' '.join(map(str, args))}")
            return
        key = target or exe.name
        if key in GPU and not self.gpu:
            self.record(name, "skip", "--no-gpu")
            return
        if not exe.exists():
            self.record(name, "FAIL", f"not built: {exe}")
            return
        argv = [str(exe), *map(str, args)]
        env = env or self.env
        # Runs of one executable stay in order (a test may keep files beside
        # its scratch, in OUT); the interpreter's scripts are told apart by name.
        resources = {("exe", name if target is None and exe == Path(sys.executable) else key)}
        values = [*argv[1:], *env.values()]
        for d in map(str, self.scratches):
            if any(v == d or v.startswith(d + os.sep) for v in values):
                resources.add(("scratch", d))
        self.tests.append(Test(name, Job(name, argv, env, timeout, expect, key, resources,
                                         alone=name in self.alone_only)))

    def all(self) -> None:
        self.plan()
        self.execute()

    def execute(self) -> None:
        """Run the planned tests and report them in their planned order.

        --jobs 1: one after another on this thread. Otherwise run_parallel().
        """
        pending = [t for t in self.tests if t.result is None]
        for t in pending:  # an earlier invocation's lost runs are not this one's
            for n in range(1, DEVICE_RECOVERIES + 1):
                (OUT / f"{t.name}.lost{n}.log").unlink(missing_ok=True)
        if self.jobs == 1:
            for t in pending:
                t.result = self.run_alone(t)
                self.flush()
        elif pending:
            self.run_parallel(chains(pending))
        lost = [t.name for t in self.tests if t.result is None]
        if lost or self.printed != len(self.tests):
            raise RuntimeError(f"port-tests: no result for {' '.join(lost) or '?'}")

    def run_parallel(self, groups: list[list[Test]]) -> None:
        """Run the resource chains side by side, each in its order.

        This thread owns every decision and all the state: which tests run
        (running, and so the GPU slots), which shared the host, the retries,
        the results and the report. Workers only run one test's subprocess
        (run_job) and hand back its result or exception; a test leaves running
        (its slot free) when that arrives, an exception included.

        With --test-load L, a test that could start while another runs is held
        (traced "held") while the load average plus the tests this pass has
        started is at or above L; the wait for a result is then LOAD_POLL
        long, so the load is read again at that pace, never in a busy loop.

        CLOCK and ALONE tests, and the reruns, run on this thread only when
        nothing is running, and nothing starts until they end: then no other
        test subprocess exists. While one waits, no new test starts. A test
        that fails having shared the host (another test running at some point
        during it) is rerun alone: still failing, it fails; passing, the report
        says it failed only when shared and ALONE_FILE keeps it alone from then
        on. A worker's run that lost the Vulkan device waits the same way,
        shared or not, for its recovery reruns (recover): from the moment its
        result arrives no test starts, the running ones run to their end, and
        only then, every worker's result in and so no child, open log or GPU
        lock hold of this run left, does this thread pause and rerun it.
        A worker's exception stops new tests from starting and is raised
        here once every running test (each ended by its timeout at worst) has
        finished.
        """
        done: queue.SimpleQueue = queue.SimpleQueue()  # (test, result, exception), from the workers
        heads = [0] * len(groups)          # groups[i][heads[i]] is the group's next test
        running: dict[Test, int] = {}      # test -> its group
        shared: set[Test] = set()          # ran while another test ran
        retries: list[tuple[Test, int, tuple[str, str]]] = []  # failed shared or lost the device, to rerun alone
        error: BaseException | None = None

        def work(t: Test) -> None:
            try:
                done.put((t, run_job(t.job), None))
            except BaseException as e:
                done.put((t, None, e))

        def finished(i: int, t: Test, result: tuple[str, str]) -> None:
            t.result = result
            heads[i] += 1
            self.flush()

        def left(i: int) -> int:  # the group's remaining time limits: the longest first
            return sum(t.job.timeout for t in groups[i][heads[i]:])

        with ThreadPoolExecutor(max_workers=self.jobs, thread_name_prefix="port-tests") as pool:
            while True:
                waiting = {i for _, i, _ in retries}
                idle = [i for i, g in enumerate(groups)
                        if heads[i] < len(g) and i not in waiting and i not in running.values()]
                alone = [i for i in idle if groups[i][heads[i]].job.alone]
                if error is None and not running and retries:
                    t, i, first = retries.pop(0)
                    if t in shared:
                        self.trace.append(("retry", t.name, frozenset()))
                        finished(i, t, self.rerun_alone(t, first))
                    else:  # it ran with nothing else running, and lost the device
                        finished(i, t, self.recover(t, first, []))
                    continue
                if error is None and not running and alone:
                    t = groups[alone[0]][heads[alone[0]]]
                    self.trace.append(("alone", t.name, frozenset()))
                    finished(alone[0], t, self.run_alone(t))
                    continue
                held = False
                if error is None and not retries and not alone:
                    gpu = sum(t.job.gpu for t in running)
                    load, started = None, 0  # read once a pass, when a start would share the host
                    for i in sorted(idle, key=lambda i: (not groups[i][heads[i]].job.gpu, -left(i), i)):
                        t = groups[i][heads[i]]
                        if len(running) >= self.jobs:
                            break
                        if t.job.gpu and gpu >= GPU_SLOTS:
                            continue
                        if self.test_load is not None and running:
                            if load is None:
                                load = load_average()
                            if load + started >= self.test_load:
                                self.trace.append(("held", t.name, frozenset(r.name for r in running)))
                                held = True
                                break
                        started += 1
                        self.trace.append(("start", t.name, frozenset(r.name for r in running)))
                        if running:
                            shared.add(t)
                            shared.update(running)
                        running[t] = i
                        gpu += t.job.gpu
                        pool.submit(work, t)
                if not running:
                    if error is not None:
                        raise error
                    if not retries and all(h == len(g) for h, g in zip(heads, groups)):
                        return
                    continue
                try:
                    t, result, e = done.get(timeout=LOAD_POLL if held else 1)
                except queue.Empty:
                    continue
                i = running.pop(t)
                if e is not None or error is not None:
                    error = error or e
                elif result[0] == "FAIL" and (t in shared or t.job.device_lost):
                    # (A worker's run is the job's first: any device_lost entry is this run's.)
                    retries.append((t, i, result))
                else:
                    finished(i, t, result)

    # The four below run on the scheduler's thread only, with no other test running
    # and none starting until they return (--jobs 1: between two tests; run_parallel:
    # once running is empty).

    @staticmethod
    def run_once(job: Job) -> tuple[tuple[str, str], bool]:
        """Run the job; its result, and whether this run lost the Vulkan device."""
        before = len(job.device_lost)
        result = run_job(job)
        return result, len(job.device_lost) > before

    def run_alone(self, t: Test) -> tuple[str, str]:
        """Run a test's first run here; its result, after its recovery reruns if it lost the device."""
        result, lost = self.run_once(t.job)
        return self.recover(t, result, []) if lost else result

    @staticmethod
    def keep_log(name: str, suffix: str, detail: str) -> str:
        """Move the last run's log to NAME.SUFFIX.log; its detail, naming the log there."""
        log, kept = OUT / f"{name}.log", OUT / f"{name}.{suffix}.log"
        if log.exists():
            os.replace(log, kept)
        return detail.replace(str(display_path(log)), str(display_path(kept)))

    def recovery_rerun(self, t: Test) -> tuple[tuple[str, str], bool]:
        """One of the test's DEVICE_RECOVERIES reruns: the pause, then run_once()."""
        t.job.recoveries += 1
        self.trace.append(("recover", t.name, frozenset()))
        settle(DEVICE_SETTLE)  # outside run_job: this run holds no GPU lock now
        return self.run_once(t.job)

    def recover(self, t: Test, result: tuple[str, str], earlier: list[str],
                lost: bool = True) -> tuple[str, str]:
        """The result of a test one of whose runs lost the Vulkan device.

        result is its last run's and lost whether that one lost the device;
        earlier describes the runs before it. While the last run lost the
        device and the test has recovery reruns left, it is rerun after a
        pause (recovery_rerun), the run before kept as NAME.lostN.log. Every
        rerun is a whole run_job(): its own log, GPU lock hold, timeout and
        judgment. The test is never written to ALONE_FILE.
        """
        job = t.job
        while lost and job.recoveries < DEVICE_RECOVERIES:
            earlier.append("lost " + self.keep_log(t.name, f"lost{job.recoveries + 1}", result[1]))
            result, lost = self.recovery_rerun(t)
        status, detail = result
        count, runs = f"{job.recoveries} of {DEVICE_RECOVERIES}", "; ".join(earlier)
        if status == "ok":
            return status, (f"{DEVICE_LOST_MARK}, passed on recovery rerun {count} alone; not kept alone (a host "
                            f"GPU reset is not a sharing failure): {runs}; then {detail}")
        if lost:
            return status, f"{detail}; lost again on every recovery rerun alone ({count}): {runs}"
        return status, (f"{detail}; after {DEVICE_LOST_MARK} (not a sharing failure; recovery reruns alone: "
                        f"{count}): {runs}")

    def rerun_alone(self, t: Test, first: tuple[str, str]) -> tuple[str, str]:
        """Rerun a test that failed while shared, nothing else running; its result.

        The shared run's log is kept beside the new one as NAME.shared.log. If
        the shared run lost the Vulkan device (DEVICE_LOST) this rerun is the
        first of its recovery reruns, after the pause; if this rerun loses it,
        the recovery reruns follow. Either way the result is recover()'s and
        the test is not written to ALONE_FILE: a host GPU reset is no sign of
        a test failing only when shared.
        """
        when_shared = self.keep_log(t.name, "shared", first[1])
        lost_shared = bool(t.job.device_lost)  # the shared run's: no run of it is going on now
        (status, detail), lost = self.recovery_rerun(t) if lost_shared else self.run_once(t.job)
        if lost_shared or lost:
            return self.recover(t, (status, detail), ["shared " + when_shared], lost)
        if status != "ok":
            return status, f"{detail}; shared too: {when_shared}"
        if t.name not in self.alone_only:
            self.alone_only.add(t.name)
            with (OUT / ALONE_FILE).open("a") as f:
                f.write(t.name + "\n")
        return status, (f"FAILED ONLY WHEN SHARED, alone from now on (add it to ALONE; "
                        f"{display_path(OUT / ALONE_FILE)}): shared {when_shared}; alone {detail}")

    def plan(self) -> None:
        """Plan every test: the runs said here, then the ones port/tests.d's files say themselves."""
        self.check_files()
        self.plan_own()
        self.plan_files()

    def check_files(self) -> None:
        """Refuse a run of RUNS with the name of one plan_own() has, or the scratch directory of one. That plan is only
        read, and whole whatever -k picks, before anything is reset or built for this one."""
        own = Picked(self.build, None)
        own.plan_own()
        dirs = {d.relative_to(OUT / "scratch").parts[0] for d in own.scratches}
        for run in (run for runs in RUNS.values() for run in runs):
            where = f"{run.file}: '{RUN_LINE} {run.name}'"
            if run.name in own.names:
                raise ValueError(f"{where}: tools/port_tests.py plans a run of that name itself")
            if dirs.intersection(run.scratches()):
                raise ValueError(f"{where}: tools/port_tests.py uses the scratch directory of that name itself")

    def plan_files(self) -> None:
        """Plan RUNS, in the files' order and each file's own."""
        extras = build_extras(self.build)
        for target, runs in RUNS.items():
            if "extras" in TESTS[target] and not extras:
                for run in runs:
                    self.skip(run.name, "a build without the extras (XG_EXTRAS=OFF)")
                continue
            users: dict[str, list[str]] = {}  # scratch directory -> the runs that use it
            for run in runs:
                for name in run.scratches():
                    users.setdefault(name, []).append(run.name)
            dirs = {name: self.scratch(name, *names) for name, names in users.items()}
            for run in runs:
                self.run(run.name, self.build / target, *run.arguments(dirs), target=target)

    def plan_own(self) -> None:
        """Plan the runs said here: the plain and settings tests', and each that needs more than a RUN_LINE says."""
        b = self.build

        extras = build_extras(b)
        for t in PLAIN:
            name = "field-compass" if t == "fieldcompasstest" else t
            if "extras" in TESTS[t] and not extras:
                self.skip(name, "a build without the extras (XG_EXTRAS=OFF)")
            else:
                self.run(name, b / t)
        self.run("speedup-reset-order", b / "battlepacingtest", "speedup-reset-order", target="battlepacingtest")
        self.run("ui_skintest-unit", b / "ui_skintest", "unit", target="ui_skintest")
        self.run("ui_skintest-toggle-settings", b / "ui_skintest", "toggle-settings",
                 self.scratch("ui_skintest-toggle-settings"), target="ui_skintest")
        self.run("ui_skintest-scale-settings", b / "ui_skintest", "scale-settings",
                 self.scratch("ui_skintest-scale-settings"), target="ui_skintest")
        self.run("gamedatatest", b / "gamedatatest", self.scratch("gamedata", "gamedatatest"))
        self.run("gamedata_noticetest", b / "gamedata_noticetest", self.scratch("gamedata_noticetest"))
        self.run("card_savechecktest", b / "card_savechecktest", self.scratch("card_savecheck", "card_savechecktest"))

        self.run("rewindpacktest-sync", b / "rewindpacktest", "sync", target="rewindpacktest")

        self.run("transitiontest", b / "transitiontest", self.scratch("transition-replay", "transitiontest"))
        self.run("transitiontest-reported", b / "transitiontest", self.scratch("transition-reported", "transitiontest-reported"), "--reported")
        # Five actual-wave families, each with the original 60 display cases.
        self.run("distortion-replay", b / "distortiontest", self.scratch("distortion-replay"), timeout=5*TIMEOUT)
        self.run("interpolationgputest", b / "interpolationgputest", self.scratch("interpolation-gpu", "interpolationgputest"))
        self.run("high-refresh", Path(sys.executable), ROOT / "tools/test_high_refresh.py", b,
                 self.scratch("high-refresh"), target="highrefreshtest")
        for clock in ("pacing", "pacing-step"):
            name = "battle-hw-" + clock
            self.run(name, b / "highrefreshtest", "0", self.scratch(name), clock, target="highrefreshtest")

        d = self.scratch("cpu-effect-settings", "cpueffect-write", "cpueffect-reload") / "settings.ini"
        self.run("cpueffect-write", b / "cpueffecttest", "write", d, target="cpueffecttest")
        self.run("cpueffect-reload", b / "cpueffecttest", "read", d, target="cpueffecttest")

        modes = ("write-on", "read-on", "write-off", "read-off")
        d = self.scratch("statepad-settings", *(f"statepadtest-{mode}" for mode in modes)) / "settings.ini"
        for mode in modes:
            self.run(f"statepadtest-{mode}", b / "statepadtest", mode, d, target="statepadtest")

        d = self.scratch("autoresolution-settings", "autoresolution-write", "autoresolution-reload") / "settings.ini"
        self.run("autoresolution-write", b / "autoresolutiontest", "write", d, target="autoresolutiontest")
        self.run("autoresolution-reload", b / "autoresolutiontest", "read", d, target="autoresolutiontest")
        self.run("autoresolution-policy", b / "autoresolutiontest", "--policy", self.scratch("autoresolution-policy"), target="autoresolutiontest")

        d = self.scratch("fit-resolution-settings", "fit-resolution-write", "fit-resolution-reload") / "settings.ini"
        self.run("fit-resolution-write", b / "autoresolutiontest", "write-fit", d, target="autoresolutiontest")
        self.run("fit-resolution-reload", b / "autoresolutiontest", "read-fit", d, target="autoresolutiontest")

        for t in SETTINGS:
            self.run(f"{t}-check", b / t, self.scratch(f"{t}/check", f"{t}-check"), "check", target=t)
            d = self.scratch(f"{t}/persist", f"{t}-write", f"{t}-read")
            self.run(f"{t}-write", b / t, d, "write", target=t)
            self.run(f"{t}-read", b / t, d, "read", target=t)

        d = self.scratch("pad", *(f"pad_profiletest-{mode}" for mode in ("write", "read", "script", "script2")))
        for mode in ("write", "read", "script", "script2"):
            self.run(f"pad_profiletest-{mode}", b / "pad_profiletest", d, mode, target="pad_profiletest")
        d = self.scratch("pad_script_delayed", "pad_profiletest-script-delayed")
        self.run("pad_profiletest-script-delayed", b / "pad_profiletest", d, "script-delayed", target="pad_profiletest")
        d = self.scratch("pad_script_hotkeys", "pad_profiletest-script-hotkeys")
        self.run("pad_profiletest-script-hotkeys", b / "pad_profiletest", d, "script-hotkeys", target="pad_profiletest")
        d = self.scratch("pad_script_comment", "pad_profiletest-script-comment")
        self.run("pad_profiletest-script-comment", b / "pad_profiletest", d, "script-comment", target="pad_profiletest")
        d = self.scratch("pad_script_malformed_mask", "padtest-script-malformed-mask")
        self.run("padtest-script-malformed-mask", b / "pad_profiletest", d, "script-malformed-mask",
                 target="pad_profiletest")
        for mode in ("script-port2-only", "script-empty", "script-eof-complete", "script-eof-incomplete",
                     "touch-restore", "touch-sampling", "log-state-restore", "log-first-poll"):
            name = f"padtest-{mode}"
            self.run(name, b / "pad_profiletest", self.scratch(name, name), mode, target="pad_profiletest")
        d = self.scratch("pad_replay_missed", "pad_profiletest-replay-missed")
        self.run("pad_profiletest-replay-missed", b / "pad_profiletest", d, "replay-missed", target="pad_profiletest")
        d = self.scratch("pad_replay_live", "pad_profiletest-replay-live")
        self.run("pad_profiletest-replay-live", b / "pad_profiletest", d, "replay-live", target="pad_profiletest")
        d = self.scratch("pad_script_replay", "pad_profiletest-script-replay")
        self.run("pad_profiletest-script-replay", b / "pad_profiletest", d, "script-replay", target="pad_profiletest")
        d = self.scratch("pad_state_restore", "pad_profiletest-state-restore")
        self.run("pad_profiletest-state-restore", b / "pad_profiletest", d, "state-restore", target="pad_profiletest")
        d = self.scratch("pad_ini", "pad_profiletest-ini")
        self.run("pad_profiletest-ini", b / "pad_profiletest", d, "ini", target="pad_profiletest")
        d = self.scratch("pad_camera", "pad_profiletest-camera")
        self.run("pad_profiletest-camera", b / "pad_profiletest", d, "camera", target="pad_profiletest")
        for mode in ("stick", "script-stick"):
            name = f"pad_profiletest-{mode}"
            self.run(name, b / "pad_profiletest", self.scratch(name, name), mode, target="pad_profiletest")
        d = self.scratch("pad_field_camera", "pad_profiletest-field-camera")
        self.run("pad_profiletest-field-camera", b / "pad_profiletest", d, "field-camera", target="pad_profiletest")
        d = self.scratch("pad_mouse_wheel", "pad_profiletest-mouse-wheel")
        self.run("pad_profiletest-mouse-wheel", b / "pad_profiletest", d, "mouse-wheel", target="pad_profiletest")
        d = self.scratch("pad_mouse_field_exit", "pad_profiletest-mouse-field-exit")
        self.run("pad_profiletest-mouse-field-exit", b / "pad_profiletest", d, "mouse-field-exit",
                 target="pad_profiletest")
        d = self.scratch("pad_mouse_stale_wait", "pad_profiletest-mouse-stale-wait")
        self.run("pad_profiletest-mouse-stale-wait", b / "pad_profiletest", d, "mouse-stale-wait",
                 target="pad_profiletest")
        d = self.scratch("pad_mouse_drag_threshold", "pad_profiletest-mouse-drag-threshold")
        self.run("pad_profiletest-mouse-drag-threshold", b / "pad_profiletest", d, "mouse-drag-threshold",
                 target="pad_profiletest")
        d = self.scratch("pad_mouse_world_drag", "pad_profiletest-mouse-world-drag")
        self.run("pad_profiletest-mouse-world-drag", b / "pad_profiletest", d, "mouse-world-drag",
                 target="pad_profiletest")
        d = self.scratch("pad_mouse_battle_confirm", "pad_profiletest-mouse-battle-confirm")
        self.run("pad_profiletest-mouse-battle-confirm", b / "pad_profiletest", d, "mouse-battle-confirm",
                 target="pad_profiletest")
        d = self.scratch("pad_mouse_confirm_timeout", "pad_profiletest-mouse-confirm-timeout")
        self.run("pad_profiletest-mouse-confirm-timeout", b / "pad_profiletest", d, "mouse-confirm-timeout",
                 target="pad_profiletest")
        d = self.scratch("pad_mouse_state_load", "pad_profiletest-mouse-state-load")
        self.run("pad_profiletest-mouse-state-load", b / "pad_profiletest", d, "mouse-state-load",
                 target="pad_profiletest")
        # Pad 1 follows the controller played last, outside two-player play (xenogears-pc #17); the log names it by
        # its kind and USB ids, not by its own name.
        d = self.scratch("pad_follow", "pad_profiletest-follow")
        self.run("pad_profiletest-follow", b / "pad_profiletest", d, "follow", target="pad_profiletest",
                 expect=r"pad: port 1 is xboxone \(c0de:0002\), played last")
        d = self.scratch("pad_keyboard", "pad_profiletest-keyboard")
        self.run("pad_profiletest-keyboard", b / "pad_profiletest", d, "keyboard", target="pad_profiletest")
        for case in ("single", "pair", "transfer", "keypad-comma-single", "keypad-comma-pair",
                     "keypad-comma-lowercase"):
            modes = ("keyboard-persist-write", "keyboard-persist-read")
            d = self.scratch(f"pad_keyboard_persist_{case}", *(f"pad_profiletest-{mode}-{case}" for mode in modes))
            for mode in modes:
                self.run(f"pad_profiletest-{mode}-{case}", b / "pad_profiletest", d, mode, case, target="pad_profiletest")

        for t in ("texturepacktest", "glyphtest", "portraitpacktest", "celgputest"):
            d = self.scratch(t, t, f"{t}-reload")
            self.run(t, b / t, d, f"{d}/settings.ini")
            self.run(f"{t}-reload", b / t, d, f"{d}/settings.ini", "read", target=t)

        # Beetle PSX HW packs (xg-mrj.1): upload names and ownership, palettes, the folder's rules,
        # one-image and composite samples, precedence against the texture pack, the A/B; no GPU.
        d = self.scratch("beetlepacktest")
        self.run("beetlepacktest", b / "beetlepacktest", d, d / "settings.ini")

        # Legacy texture options kept exactly by the menu's first appearance
        # change, then after a restart (xg-j85.9); no GPU work.
        for case in ("1", "2", "3"):
            name = f"texturefilter-legacy{case}"
            d = self.scratch(name, name, f"{name}-restart")
            self.run(name, b / "texturefiltertest", d / "settings.ini", "legacy", case, target="texturefiltertest")
            self.run(f"{name}-restart", b / "texturefiltertest", d / "settings.ini", "legacy", case, "restart",
                     target="texturefiltertest")
        # Cel HUD libraries without a GPU: sprites.txt from other systems, the
        # artwork budget and the status's outcome counts (xg-j85.14/.20/.40).
        self.run("celpacktest", b / "celpacktest", self.scratch("celpacktest"))
        # The art tools' own tests, where the art tools are present (the public
        # port repository leaves the HD art pipeline out).
        if (ROOT / "tools" / "ui_cel_pack.py").exists():
            # The cel HUD packager's native reads at VRAM's edges (xg-j85.25).
            self.run("ui-cel-pack", Path(sys.executable), ROOT / "tools" / "test_ui_cel_pack.py", target="test_ui_cel_pack")
            # The battle HUD's texture classes (wheel parts, submenu text, damage digits). The other
            # test_*_metadata.py files test the link tools and run in tools/tool_tests.py.
            self.run("battle-ui-metadata", Path(sys.executable), "-m", "unittest", "test_battle_ui_metadata",
                     "test_damage_glyph_metadata", env=dict(self.env, PYTHONPATH=str(ROOT / "tools")))
            # Portrait registration (Perfect Works art to the sprite's framing) and the
            # faithfulness gate for redrawn portraits (synthetic sprites, no disc).
            self.run("portrait-tools", Path(sys.executable), ROOT / "tools" / "test_portrait_tools.py")
            # The NB3 glyph stroke helper's masks, outline and reset option (synthetic masks, no art).
            self.run("glyph-stroke-nb3", Path(sys.executable), ROOT / "tools" / "test_glyph_stroke_nb3.py")

        for t in ("glyphgputest", "texturepackgputest", "portraitgputest", "gputest", "card_biostest", "slangtest", "moviepacktest",
                  "presentfiltertest", "pipelinecachegputest", "driverfiltergputest"):
            self.run(t, b / t, self.scratch(t))
        # A device below Vulkan 1.3 (port/src/gpu/vk_compat.c, xg-mrj.3.5), on any GPU: the primitives and the
        # shader presets again through render passes and Vulkan 1.0's barriers, every shader said in SPIR-V 1.3.
        for t in ("gputest", "slangtest"):
            self.run(f"{t}-vk11", b / t, self.scratch(f"{t}-vk11"), env=dict(self.env, XG_VK_COMPAT="legacy"), target=t)
        # ... and as a Vulkan 1.1 phone without the demotion to a helper invocation (xg-8tzb0: the Galaxy S20's
        # Adreno 650) takes them: each discard ending the invocation, without interlock (the direct passes, whose
        # shaders discard), the native draws direct too.
        self.run("gputest-nodemote", b / "gputest", self.scratch("gputest-nodemote"),
                 env=dict(self.env, XG_VK_COMPAT="legacy", XG_VK_NO_DEMOTE="1", XG_VK_NO_INTERLOCK="1",
                          XG_VK_NATIVE_DIRECT="1"), target="gputest")

        d = self.scratch("card_history", "card_historytest", "card_historytest-restart") / "cards"
        self.run("card_historytest", b / "card_historytest", d)
        self.run("card_historytest-restart", b / "card_historytest", d, "restart",
                 target="card_historytest")
        # The start with one image in both slots: cardImagesInit works once per process, so a run of its own.
        d = self.scratch("card_historytest-start") / "cards"
        self.run("card_historytest-start", b / "card_historytest", d, "start", target="card_historytest")

        d = self.scratch("card_speedup", "card_speeduptest", "card_speeduptest-read", "card_speeduptest-off")
        self.run("card_speeduptest", b / "card_speeduptest", d, "write")
        self.run("card_speeduptest-read", b / "card_speeduptest", d, "read", target="card_speeduptest")
        self.run("card_speeduptest-off", b / "card_speeduptest", d, "off", target="card_speeduptest")

        for mode, saved in (("pin", "2"), ("override", "0")):
            prefix = f"field-speed-store-choice-{mode}"
            seed, select, read = (f"{prefix}-{step}" for step in ("seed", "select", "read"))
            ini = self.scratch(prefix, seed, select, read) / "settings.ini"
            env = dict(self.env, XG_SETTINGS=str(ini))
            env.pop("XG_FIELD_SPEED", None)
            env.pop("XG_FIELD_SPEED_LAST_FAST", None)
            select_env = dict(env, XG_FIELD_SPEED="4") if mode == "override" else env
            self.run(seed, b / "fieldspeedtest", "--seed-field-choice", env=env, target="fieldspeedtest")
            self.run(select, b / "fieldspeedtest", "--select-field-off", mode, env=select_env, target="fieldspeedtest")
            self.run(read, b / "fieldspeedtest", "--expect-field", saved, "2", env=env, target="fieldspeedtest")

        name = "transition-speed-settings-cache"
        ini = self.scratch(name) / "settings.ini"
        env = dict(self.env, XG_SETTINGS=str(ini))
        env.pop("XG_SPEEDUP_TRANSITIONS", None)
        self.run(name, b / "fieldspeedtest", "--transition-settings-cache", env=env, target="fieldspeedtest")

        # The game's text from other sources (xg-htn.35.22); with disc 1 images, a pack's round trip
        # (the JP one after the US one: every JP glyph has its character).
        us1, jp1 = disc("USA", 1), disc("Japan", 1)
        self.run("sjistest", b / "sjistest", *([jp1] if jp1.exists() else []))
        self.run("gametexttest", b / "gametexttest", self.scratch("gametext", "gametexttest"),
                 *([us1] if us1.exists() else []), *([jp1] if us1.exists() and jp1.exists() else []))

        # Hard's curated exceptions (system/gameplay.c hardPercent, xg-htn.35.7.2) key the same
        # enemies in the JP set files as in the US ones, on each disc both releases have here.
        pairs = [p for n in (1, 2) for p in (disc("USA", n), disc("Japan", n))
                 if disc("USA", n).exists() and disc("Japan", n).exists()]
        if pairs or self.listing:
            self.run("hard-profile-ids", Path(sys.executable), ROOT / "tools" / "test_hard_profile_ids.py",
                     *(p.with_suffix(".bin") for p in pairs))
        else:
            self.skip("hard-profile-ids", "needs a US and a JP disc image of one disc in bin/")

        env = dict(self.env, XG_DUMP_PRESENT=str(self.scratch("present", "presenttest")), XG_ASPECT="4:3", XG_SCALE="fit")
        self.run("presenttest", b / "presenttest", env=env)

        for reg in ("USA", "Japan"):
            for kind in ("menu", "battle"):
                name = f"promptgputest-{reg}-{kind}"
                vram = ROOT / f"work/regional/button-vram-{reg}-{kind}.bin"
                if vram.exists() or self.listing:
                    self.run(name, b / "promptgputest", vram, kind, "jp" if reg == "Japan" else "us",
                             target="promptgputest")
                else:
                    self.skip(name, f"no fixture {vram.relative_to(ROOT)}")

        for cut in ("us-d1", "us-d2", "jp-d1", "jp-d2"):
            portraits = ROOT / "work/issue-portraits" / cut
            name = f"gameplay_portraittest-{cut}"
            if (portraits / "portrait-mapping.bin").exists() or self.listing:
                self.run(name, b / "gameplay_portraittest", portraits, target="gameplay_portraittest")
            else:
                self.skip(name, f"no fixture {portraits.relative_to(ROOT)}/portrait-mapping.bin")

        # The first-launch voice rows save independently. Read back in a new process.
        write = "regional_audiotest-settings-write"
        read = "regional_audiotest-settings-read"
        settings = self.scratch("regional_audio_settings", write, read) / "settings.ini"
        self.run(write, b / "regional_audiotest", "settings-write", settings, target="regional_audiotest")
        self.run(read, b / "regional_audiotest", "settings-read", settings, target="regional_audiotest")

        discs = [disc(r, n) for r in ("USA", "Japan") for n in (1, 2)]
        for mode in range(5):
            name = f"regional_audiotest-{mode}"
            if all(x.exists() for x in discs) or self.listing:
                self.run(name, b / "regional_audiotest", *discs, mode, target="regional_audiotest")
            else:
                self.skip(name, "needs all four US and JP disc images in bin/")
        # The movies' video from another image (cd/movievideo.c): each US disc as its own source, every
        # sector unchanged. The translation patches' copies are private: work/ notes of xg-ga3x.
        for n in (1, 2):
            name = f"movievideotest-us{n}"
            if disc("USA", n).exists() or self.listing:
                self.run(name, b / "movievideotest", disc("USA", n), disc("USA", n), target="movievideotest")
            else:
                self.skip(name, f"needs US Disc {n} in bin/")
        if all(x.exists() for x in discs) or self.listing:
            self.run("mdectest-retail", b / "mdectest", *discs, target="mdectest", expect=r"with retail frames")
        else:
            self.skip("mdectest-retail", "needs all four US and JP disc images in bin/")
        # Ready-made heroes from the game's own files (card/heroes_game.c): both discs of the build's release
        # give the same ones; the other release's disc, where it is here, gives none.
        own, other = ("Japan", "USA") if build_version(b) == "JP" else ("USA", "Japan")
        pair, foreign = [disc(own, n) for n in (1, 2)], disc(other, 1)
        if all(x.exists() for x in pair) or self.listing:
            self.run("heroesdisctest", b / "heroesdisctest", *pair, *([foreign] if foreign.exists() else []))
        else:
            self.skip("heroesdisctest", f"needs both {own} disc images in bin/")
        # The gallery's movie captions (xg-5r34, port/src/extras/test/gallery_subtitles.py): scripted
        # runs of the extras on both releases' discs; each caption, its movie and frame against the images.
        if not build_extras(b):
            self.skip("gallery-subtitles", "a build without the extras (XG_EXTRAS=OFF)")
        elif all(x.exists() for x in discs) or self.listing:
            self.run("gallery-subtitles", Path(sys.executable), ROOT / "port/src/extras/test/gallery_subtitles.py",
                     game_executable(b), self.scratch("gallery-subtitles"), *discs, target="xenogears", timeout=3 * TIMEOUT)
        else:
            self.skip("gallery-subtitles", "needs all four US and JP disc images in bin/")

        # Save states (xg-htn.34.10, tools/statecheck.py): saving changes nothing, and a load goes on exactly
        # (the frames, the sound and the whole state after it), in a field and a movie.
        jp = build_version(b) == "JP"
        if disc("Japan" if jp else "USA", 1).exists() or self.listing:
            self.run("text-wordwrap", Path(sys.executable), ROOT / "tools" / "test_gametext_layout.py", b,
                     self.scratch("text-wordwrap"), *(["--jp"] if jp else []), target="xenogears")
            self.run("state-equivalence", Path(sys.executable), ROOT / "tools" / "statecheck.py", "run", b,
                     self.scratch("states", "state-equivalence"), "--scene", "field", "--scene", "movie", *(["--jp"] if jp else []),
                     target="xenogears")
        else:
            self.skip("text-wordwrap", "needs the disc 1 image in bin/")
            self.skip("state-equivalence", "needs the disc 1 image in bin/")
        # Battle speed (xg-mrj.2, tools/test_battle_speed.py): a scripted battle at 1x, 2x and 4x reaches
        # the original's states in the same order, the music at its tempo; 4x on the real clock never
        # runs the sound device dry.
        if disc("Japan" if jp else "USA", 1).exists() or self.listing:
            self.run("battle-speed", Path(sys.executable), ROOT / "tools" / "test_battle_speed.py", b,
                     self.scratch("battle-speed"), *(["--jp"] if jp else []), target="xenogears", timeout=3 * TIMEOUT)
        else:
            self.skip("battle-speed", "needs the disc 1 image in bin/")
        # Rewind (xg-htn.34.10): on and unused it changes nothing; going back and playing on reaches the same
        # frames, sound and state as never going back (a field, and Battling with its coroutine).
        if disc("Japan" if jp else "USA", 1).exists() or self.listing:
            self.run("state-rewind", Path(sys.executable), ROOT / "tools" / "statecheck.py", "rewind", b,
                     self.scratch("rewind", "state-rewind"), "--scene", "field", "--scene", "battling", *(["--jp"] if jp else []),
                     target="xenogears")
        else:
            self.skip("state-rewind", "needs the disc 1 image in bin/")
        # The anchor (xg-mnkt): taken its own way (chunks copied together by several threads, the device's
        # pixels later), each equals a plain capture at the same park.
        if disc("Japan" if jp else "USA", 1).exists() or self.listing:
            self.run("state-anchors", Path(sys.executable), ROOT / "tools" / "statecheck.py", "anchors", b,
                     self.scratch("anchors", "state-anchors"), *(["--jp"] if jp else []), target="xenogears")
        else:
            self.skip("state-anchors", "needs the disc 1 image in bin/")

        first = disc("Japan" if build_version(b) == "JP" else "USA", 1)
        # No sound device (xg-bh74o): an audio driver SDL lacks, as a machine or VM without a sound card
        # has none; the game starts and plays its first seconds silent instead of quitting at SDL_Init.
        if first.exists() or self.listing:
            d = self.scratch("no-audio-device")
            env = dict(self.env, XG_CLOCK="step", XG_QUIT_AT="300", XG_CARD_DIR=str(d), TMPDIR=str(d),
                       XG_BIOS="none", SDL_AUDIO_DRIVER="no-such-driver")
            self.run("no-audio-device", game_executable(b), first, env=env, target="xenogears",
                     expect=r"audio: no sound device .*: playing without sound")
        else:
            self.skip("no-audio-device", f"no disc image {first.relative_to(ROOT)}")
        for name, (script, expect) in EXTRAS.items():
            if not self.wanted(name):
                continue
            if not build_extras(b):
                self.skip(name, "a build without the extras (XG_EXTRAS=OFF)")
                continue
            if not (first.exists() or self.listing):
                self.skip(name, f"no disc image {first.relative_to(ROOT)}")
                continue
            path = self.scratch(name) / "extras.txt"
            if not self.listing:
                path.write_text(script)
            # No real gamepad (a player's, connected now) reaches the script.
            env = dict(self.env, XG_EXTRAS_SCRIPT=str(path), XG_CLOCK="step", SDL_JOYSTICK_HIDAPI="0",
                       SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT="0x0000/0x0000")
            self.run(name, game_executable(b), "--extras", first, env=env, target="xenogears", expect=expect)

        # The CD layer under the game's own loader (standalone, like spu_test):
        # the boot's loads from US Disc 1, then cdcheck.py compares them with
        # the image read by tools/xenofs.py.
        us1 = disc("USA", 1)
        if not (us1.exists() or self.listing):
            self.skip("cdtest", f"no disc image {us1.relative_to(ROOT)}")
        else:
            built = True
            if self.wanted("cdtest") and not self.listing:
                with folder_lock(ROOT / "build/pc/cdtest", "port-tests"):
                    p = subprocess.run(["sh", str(ROOT / "port/src/cd/test/build.sh")],
                                       capture_output=True, text=True)
                if p.returncode != 0:
                    self.record("cdtest", "FAIL", "build: " + (p.stderr.strip().splitlines() or ["?"])[-1])
                    built = False
            if built:
                d = self.scratch("cdtest", "cdtest", "cdtest-check")
                self.run("cdtest", ROOT / "build/pc/cdtest/cdtest", us1, d)
                self.run("cdtest-check", Path(sys.executable), ROOT / "port/src/cd/test/cdcheck.py",
                         us1.with_suffix(".bin"), d, target="cdcheck")

        spu = ROOT / "build/pc/spu-test/spu_test"
        if self.wanted("spu_test") and not self.listing:
            with folder_lock(spu.parent, "port-tests"):
                p = subprocess.run(["sh", str(ROOT / "port/src/spu/test/build.sh")],
                                   capture_output=True, text=True)
            if p.returncode != 0:
                self.record("spu_test", "FAIL", "build: " + (p.stderr.strip().splitlines() or ["?"])[-1])
                return
        self.run("spu_test", spu)


class Picked(Runner):
    """The plan only read, for what the tests -k picks need of the build: each one's own program, and the game for
    one that plays it. A script's is its `target`. And for every test's name, picked or not (check_files)."""

    def __init__(self, build: Path, pattern: str | None):
        super().__init__(build, gpu=True, pattern=pattern, listing=True)
        self.needs: set[str] = set()
        self.names: set[str] = set()
        self.runs: dict[str, tuple[str, list[str]]] = {}  # each run's program and scripts (tools/changed.py port_tests)

    def run(self, name: str, exe: Path, *args, target: str | None = None, **how) -> None:
        self.names.add(name)
        script = exe == Path(sys.executable)
        paths = [Path(x) for x in args if isinstance(x, (str, Path)) and str(x).endswith(".py")]
        modules = [ROOT / "tools" / f"{x}.py" for x in args if isinstance(x, str) and x.startswith("test_")] if script else []
        self.runs[name] = (target or ("" if script else exe.name),
                           [p.relative_to(ROOT).as_posix() for p in [*paths, *modules] if p.is_relative_to(ROOT)])
        if self.wanted(name):
            self.needs.add(target or exe.name)

    def skip(self, name: str, why: str) -> None:
        self.names.add(name)


def affected(build: Path, base: str, make: bool) -> set[str]:
    """--changed: the tests that what changed since BASE can affect (tools/changed.py). Every test's program is built
    first (make), but not the game: what each is made of is what ninja recorded when it compiled it. (One that does
    not compile is chosen, and the build of the chosen says so.)"""
    files = changed.changed_files(base)
    every = Picked(build, None)
    every.plan()
    if make and any(f.startswith(("port/", "include/", "src/", "config/")) for f in files):
        build_targets(build, [t for t in targets(build) if t != "xenogears"])
    return changed.port_tests(build, every.runs, files)


def targets(build: Path, pattern: str | None = None, chosen: set[str] | None = None) -> list[str]:
    """The CMake targets this runner builds: every test of TESTS (the extras' in a build with
    them), the ones other tools run too, and the game; with -k's pattern or --changed's choice, what the tests
    picked run."""
    extras = build_extras(build)
    names = {t for t, how in TESTS.items() if extras or "extras" not in how}
    help_ = subprocess.run(["cmake", "--build", str(build), "--target", "help"],
                           capture_output=True, text=True).stdout
    known = set(re.findall(r"^(\w+):", help_, re.M))
    missing = sorted(names - known)
    if missing:
        print("port-tests: port/tests.txt and port/tests.d name targets the build lacks (configure it again): " +
              " ".join(missing))
    # The game itself, for the EXTRAS runs (a default target, so 'help' leaves it out).
    if pattern is None and chosen is None:
        return sorted(names & known) + ["xenogears"]
    picked = Picked(build, pattern)
    picked.chosen = chosen
    picked.plan()
    return sorted(names & known & picked.needs) + (["xenogears"] if "xenogears" in picked.needs else [])


def default_jobs() -> int:
    """The CPUs this process may use, at most DEFAULT_JOBS_CAP (or tools/yield.sh's XG_YIELD_JOBS)."""
    if hasattr(os, "process_cpu_count"):
        cpus = os.process_cpu_count()
    elif hasattr(os, "sched_getaffinity"):
        cpus = len(os.sched_getaffinity(0))
    else:
        cpus = os.cpu_count()
    try:
        cap = int(os.environ.get("XG_YIELD_JOBS") or DEFAULT_JOBS_CAP)
    except ValueError:
        cap = DEFAULT_JOBS_CAP
    return max(1, min(cap, DEFAULT_JOBS_CAP, cpus or 1))


def job_count(text: str) -> int:
    try:
        n = int(text)
    except ValueError:
        n = 0
    if not 1 <= n <= MAX_JOBS:
        raise argparse.ArgumentTypeError(f"--jobs takes a whole number from 1 to {MAX_JOBS}, not {text!r}")
    return n


def load_cap(text: str) -> float:
    try:
        n = float(text)
    except ValueError:
        n = 0.0
    if not 0 < n < float("inf"):  # (NaN fails it too)
        raise argparse.ArgumentTypeError(f"--test-load takes a positive number, not {text!r}")
    return n


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--jobs", "-j", type=job_count, default=default_jobs(),
                    help=f"tests run side by side (default: the CPU count, at most {DEFAULT_JOBS_CAP}; "
                         "1 runs them one after another)")
    ap.add_argument("--test-load", type=load_cap, default=None, metavar="L",
                    help="while a test runs, start no other while the 1-minute load average is at or "
                         "above L (default: no cap; nothing running, the next test always starts)")
    ap.add_argument("--build", default="build/pc/release", help="configured CMake build directory")
    ap.add_argument("--no-build", action="store_true", help="don't build the test targets first")
    ap.add_argument("--no-gpu", action="store_true", help="skip tests that need a Vulkan device")
    ap.add_argument("-k", dest="pattern", help="only tests whose name contains this (and only their programs built)")
    ap.add_argument("--changed", metavar="BASE", help="only tests that what changed since BASE (main, a commit) can affect")
    ap.add_argument("--list", action="store_true", help="print the test commands and exit")
    a = ap.parse_args()

    build = (ROOT / a.build).resolve() if not Path(a.build).is_absolute() else Path(a.build)
    if not (build / "CMakeCache.txt").exists():
        print(f"port-tests: {build} is not a configured build (see docs/PORT_SETUP.md)")
        return 1
    if a.list:
        return run_tests(build, a)
    try:
        with output_lock():
            return run_tests(build, a)
    except OutputBusy as e:
        print(f"port-tests: {e}", file=sys.stderr)
        return 1


def build_targets(build: Path, names: list[str]) -> bool:
    p = subprocess.run(["cmake", "--build", str(build), "--target", *names],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True) if names else None
    (OUT / "build.log").write_text(p.stdout if p else "")
    return p is None or p.returncode == 0


def run_tests(build: Path, a: argparse.Namespace) -> int:
    chosen = None
    base = getattr(a, "changed", None)
    if not a.no_build and not a.list:
        with folder_lock(build, "port-tests"):  # tools/gates.sh's lock of the same folder
            if base:
                chosen = affected(build, base, True)
            if not build_targets(build, targets(build, a.pattern, chosen)):
                print(f"port-tests: building the tests failed (see {display_path(OUT / 'build.log')})")
                return 1
    elif base:
        chosen = affected(build, base, False)

    r = Runner(build, gpu=not a.no_gpu, pattern=a.pattern, listing=a.list, jobs=a.jobs,
               test_load=getattr(a, "test_load", None))  # (a caller's own Namespace may lack it: no cap)
    r.chosen = chosen
    print(f"port tests ({display_path(build)}, "
          f"{build_version(build)}; logs in {display_path(OUT)}/):")
    r.all()
    if a.list:
        return 0
    count = {s: sum(1 for _, st, _ in r.results if st == s) for s in ("ok", "FAIL", "known", "skip")}
    aborts = [(t.name, x) for t in r.tests if t.job is not None for x in t.job.child_aborts]
    empty = ""
    if base and not r.results:
        print(f"port-tests: skipped: nothing changed since {base} is in a test or its program")
        return 0
    if a.pattern is not None and not count["ok"] + count["FAIL"] + count["known"]:
        empty = (f"; -k {a.pattern!r} ran nothing: " +
                 ("no test name contains it" if not r.results else "every test it selects was skipped"))
    print(f"port-tests: {count['ok']} ok, {count['FAIL']} failed, {count['known']} known, "
          f"{count['skip']} skipped" + (f" (those the change since {base} can affect)" if base else "") + empty + (f"; {child_abort_note(aborts)}" if aborts else ""))
    return count["FAIL"] or (1 if empty else 0)


if __name__ == "__main__":
    sys.exit(main())
