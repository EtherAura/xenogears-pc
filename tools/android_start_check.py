#!/usr/bin/env python3
"""Start the Android app on emulators before it is handed out (xg-o1dx).

    python tools/android_start_check.py --apk APP-x86_64.apk [--twin APP-arm64-v8a.apk]
        --disc us=DISC1.bin [--disc jp=DISC1.bin] [--avd NAME=SYSTEM_IMAGE[=load|game] ...]
        [--runs us:original,jp:enhanced] [--quit-at N] [--validation] [--work DIR] [--end-with-parent PID]

A release's APK once died in its activity's onCreate on every device (xg-vei1), and nothing in the
release build had started it: the payload audit, the 16 KB alignment, the state schemas and the
signature all look at files. This installs the x86_64 APK on each Android Virtual Device (x86_64,
headless, on KVM) once the system has finished starting, and starts it:

  first start   as a player's: no options and nothing chosen yet (the app opens the system's folder
                picker). The app must still be running FIRST_WAIT seconds later, with no crash; then
                Back on the picker, and SHOWN_WAIT seconds later (within SHOWN_LIMIT on a slow machine) the
                screen must not be black (at least LIT_MIN of its pixels lit, a screenshot beside the
                log): the game thread starts behind the picker, and a start that made no window surface
                there drew nothing after Back for the whole run (xg-xkgl7), which its logs did not show.
  runs          region:engine (by default every one the APK carries, for the regions given a disc:
                us:original, us:enhanced, jp:original, jp:enhanced), no settings file, no BIOS, the
                update check off. On a "game" AVD with the region's Disc 1 in the app's own folder and
                XG_QUIT_AT: the loader must load that engine's library for the region, and the game must
                reach kernelMain and quit by itself at that vblank. On a "load" AVD, without a disc: the
                loader must load the library and the game open its window (on the Android 11 image, whose
                emulator plays the game too, a load run keeps the check short).
  Every start is the launcher's: no intent extras, which a release build does not take (XgActivity
  readDevExtras: a debuggable build's only). A run's options, its region and its disc go in
  xenogears.env in the app's own files folder (adb push; port/android/loader/xgloader.c reads it at
  every start, in every build), and the loader must have read it. The app opens the system's folder
  picker at each start, as no disc folder is ever chosen here; the check closes it with Back
  (close_picker), and the game then starts with the options' disc. A picker that stays in front after
  all the Back presses fails its start at once, whichever start it is: no game can begin behind it. The
  device's remaining runs are then not started (a line says so), the check fails, and the next device
  gets its runs. Android's own error and "not responding" boxes, which would take the Back presses, are
  turned off on the emulators; a crash or an ANR of the app is read from the log.
  Each run changes the theme while the game is up (a fabricated overlay of one system colour, turned
  on and off, as a new wallpaper's dynamic colours change the resource overlays): the game must go
  on. Not on Android 11 (THEME_SDK). Any run fails on a crash, and on the activity being made again
  in its process (a configuration change the manifest does not take), which ends an SDL app (xg-7xkb).

--safe-start adds three starts for the first run on each "game" AVD (xg-m4i71). With XG_VK_CRASH_IN_SETUP=1,
the game must log the switch during GPU setup, then take a fatal SIGSEGV or SIGABRT in the same process.
A relaunch or a nonzero exit status fails this step even if the signal is logged. The next start must
show the crash report (Back on it starts the game) and be a safe start (vk_safestart.c's "safe start: the last
start ended during GPU setup" line). The third must stay safe (its "kept" line). Both safe starts must quit at
XG_QUIT_AT's vblank. Only a test build has the switch (tools/build_android.sh --updater-test). A release build
ignores it, so the first start plays on and the sequence fails.

--state-restore adds, on each "game" AVD of a 16 KB page image (PS16K in its system image's name), a save state
taken and restored for the first run:

  page size     the booted system must say 16384 (getconf PAGE_SIZE); no answer fails as another size does, and
                the two starts below are then left out.
  state save    a start that saves one state at vblank STATE_SAVE_AT to STATE_FILE in the app's own files folder
                (XG_STATE_SAVE; an older file there is removed first) and quits at STATE_SAVE_QUIT.
  state restore only after a passed save, a new start that loads that file at the boot's first VSync
                (XG_STATE_LOAD) and quits at STATE_LOAD_QUIT: its log must say the state was loaded from that
                path, at the vblank the first start logged for it (the number in the file's header), then that the
                game's own vblank count stands there after the load (the counter it goes on with), and after that
                the end at XG_QUIT_AT's vblank.

The state is made on the emulator by the check and goes with the app. Both starts ask the loader for one fixed
address (XG_LOAD_ADDRESS, STATE_ADDRESS): a state saved to a file holds for the library at that address only, and
the system's choice moves between starts. A player's slot, which converts for another address, is not what this
restores. Under --validation each of the two is judged by the layer's messages too, as any game run. With no such
AVD among the chosen ones, or no run, the check cannot run (exit 2).

The default AVDs: xg-check-a11 (Android 11, the app's minimum: load), xg-check-a13 (Android 13, the
first with the typed extras and RECEIVER_NOT_EXPORTED the app takes from there on, and whose emulated GPU
offers Vulkan 1.1 only: game, the path below Vulkan 1.3, port/src/gpu/vk_compat.c) and xg-check-a16 (a
current Android with 16 KB pages: game).

--validation runs the game under the Khronos validation layer, so that a misuse of the Vulkan API is
caught before a release. The layer is the pinned Android build (tools/deps.json
vulkan-validation-android, found with tools/deps.py: python tools/deps.py fetch
vulkan-validation-android), pushed to /data/local/debug/vulkan, where Android's Vulkan loader takes
layers from on a debuggable system image (the google_apis ones are; labelled as an installed app's
code, LAYER_CONTEXT, for the app to load it with SELinux enforcing), and injected into the app's
processes alone (the global settings enable_gpu_debug_layers, gpu_debug_app and gpu_debug_layers),
the release APK included: the APK is not changed and the game is not asked for it. The layer's own
settings (system properties debug.vulkan.khronos_validation.*, LAYER_SETTINGS) turn on
synchronisation validation and best practices. Every load and game run, and each of --state-restore's
two starts, then also fails on an error of the layer's, or a synchronisation hazard (SYNC-HAZARD-*),
in the app's processes, each distinct one listed by its id and first message, unless VALIDATION_ALLOW
names it with the reason it is not the game's; and on the layer not being active in the game (its
status line at vkCreateInstance, with synchronisation validation on). Warnings, performance warnings
and best practices are reported, not failed. On a game AVD one more run plays the first region and
engine at 4x (XG_UPSCALE=4). Each run's messages, every distinct one with its count, go to --work
beside its log (*-validation.txt).
The layer and its settings are taken off again after the runs (and before them, in case an earlier
check was stopped before it could).

--twin names the arm64-v8a APK (an emulator here runs x86_64 only): its classes.dex,
AndroidManifest.xml and resources.arsc must be the x86_64 APK's byte for byte, so that starting one
covers the Java side of both.

An AVD that does not exist is made from its system image (avdmanager); a system image that is not
installed is an error naming the sdkmanager command. Each emulator is started for the check and
stopped after it (its own port; nothing else on the machine is touched). The package is uninstalled
before it is installed: these AVDs are the check's own. Logs go to --work (default
build/android/start-check), one per AVD and run.

SIGTERM or SIGHUP ends the check as a failure inside it would: the emulator it started, which is in a
session of its own and gets no signal sent to the check's process group, is stopped first. A SIGHUP
that was ignored when the check was started (nohup) stays ignored. --end-with-parent PID, for a script
that runs the check and may be killed alone (PID is the script's own, $$ in a shell), ends it in the
same way when that parent ends; without it the check goes on, as one left in the background should.

Exit 0 when every start passed, 1 when a start failed or the twins differed, 2 when the check could
not run (an unreadable APK, a setup tool that could not start or timed out, no SDK, image, KVM or
disc, or no AVD for --state-restore), 128 plus the signal's number when one ended it.
"""
from __future__ import annotations

import argparse
import contextlib
import ctypes
import grp
import os
import pwd
import re
import shlex
import shutil
import signal
import socket
import subprocess
import sys
import time
import zipfile
import zlib
from pathlib import Path
from typing import NamedTuple

import deps

ROOT = Path(__file__).resolve().parent.parent
SDK = Path(os.environ.get("ANDROID_HOME") or Path.home() / "Android" / "sdk")
BUILD_TOOLS = "36.1.0"
# (name, system image, mode): the Android 13 image's emulated Vulkan is 1.1, so its game runs take the
# path below Vulkan 1.3 (vk_compat.c; measured under the validation layer, both regions and
# engines and 4x: about 5 minutes with its boot). On the Android 11 one the libraries are loaded and the
# game's window opened, to keep the check short (its emulator plays the game: --avd NAME=IMAGE=game).
# The first is the app's minimum (port/android/app/build.gradle minSdk; test_android_start_check.py checks
# the two agree).
DEFAULT_AVDS = (
    ("xg-check-a11", "system-images;android-30;google_apis;x86_64", "load"),         # the app's minimum
    ("xg-check-a13", "system-images;android-33;google_apis;x86_64", "game"),          # Vulkan 1.1
    ("xg-check-a16", "system-images;android-36.1;google_apis_ps16k;x86_64", "game"),  # current, 16 KB pages
)
MODES = ("load", "game")
ENGINES = ("original", "enhanced")
AVD_CONFIG = {"hw.ramSize": "4096", "disk.dataPartition.size": "8G", "hw.cpu.ncore": "4"}
TWIN_ENTRIES = ("classes.dex", "AndroidManifest.xml", "resources.arsc")
THEME_OVERLAY = "com.android.shell:xgcheck"  # Emulator.make_theme_overlay
# The theme change from Android 12 (API 31): there a change of the system's resource overlays is a
# configuration change (assetsPaths, the global configuration's " as.N"), which the manifest takes, and
# overlays can be fabricated. Android 11 has neither: it makes every activity of every app again on such
# a change, whatever the manifest takes (ActivityThread.handleApplicationInfoChanged), and its global
# configuration names no assets sequence. There the runs make no theme change, and the settling after
# the boot only waits.
THEME_SDK = 31
FIRST_WAIT = 15      # seconds the first start must live
# The emulator's software renderer. Under its default one, SwiftShader (emulator 37.3.10), the wait for a finished
# picture ran out after 3 s ("Timeout when waiting for the Qsri fence" in the emulator's log) for whole rows of
# pictures, at random, so 300 vblanks took from 25 s to over 420; under Lavapipe they took 17 to 25 s on the same
# loaded machine, with none of those.
RENDERER = "lavapipe"
SCREEN_TIMEOUT = 20  # seconds for one screenshot (about 1 s; one on a machine out of memory took over 60)
SHOWN_WAIT = 5       # seconds after Back on the first start's picker before its first screenshot
SHOWN_LIMIT = 40     # seconds after that Back by which the screen must be lit: the graphics alone took 16 s to
                     # prepare on a loaded machine, and the picture came right after a screenshot at 5 s
LIT_LEVEL = 16       # a pixel is lit when a colour channel is above this (0..255)
LIT_MIN = 0.02       # of the screen's pixels at least, lit after that Back (xg-xkgl7: the setup screen
                     # lit about 57% of them, the black screen none)
BOOT_TIMEOUT = 300   # seconds for an emulator to boot
SETTLE_MIN = 30      # seconds after the boot before the app starts, at least
SETTLE_STABLE = 20   # seconds the resource overlays must stay unchanged before it starts
SETTLE_TIMEOUT = 150 # seconds at most for that
START_TIMEOUT = 30   # seconds for the app's process to appear
LOAD_TIMEOUT = 60    # seconds for a load run's lines
RUN_TIMEOUT = 420    # seconds for a game run to quit by itself
FILES_TIMEOUT = 60   # seconds for the app to make its own files folder
PICKER_TIMEOUT = 30  # seconds for the folder picker to come up in front of a start
PICKER_GONE = 10     # seconds for it to go after Back
PICKER_PRESSES = 4   # Back presses at most (one may go up a folder, or close its drawer, instead)
ENDING_LIMIT = 15    # seconds, once a signal ends the check, for all of layer_off, then for "emu kill": adb may hang
ENV_FILE = "xenogears.env"  # the start options, read by port/android/loader/xgloader.c (readEnvFile)
ENV_LINE_MAX = 2046  # characters of a line of it, its key and value (a longer one is refused whole)
ENV_KEY_MAX = 127    # characters of a key
# --validation: the Khronos validation layer, injected into the app's processes by Android's loader.
LAYER = "VK_LAYER_KHRONOS_validation"
LAYER_FILE = "libVkLayer_khronos_validation.so"
LAYER_PIN = "vulkan-validation-android"  # tools/deps.json: the layer's Android binaries, one folder per ABI
LAYER_DIR = "/data/local/debug/vulkan"   # where the loader takes layers from on a debuggable system
# What LAYER_DIR and the layer are labelled for the app to list the one and load the other (dlopen maps it
# executable): an installed app's code's context, which every app may read and run. Made by adb, they are
# system_data_file, which an app may not read ("failed to open layer directory ...: Permission denied", an avc
# denial of untrusted_app, measured on the Android 16 image); SELinux stays enforcing.
LAYER_CONTEXT = "u:object_r:apk_data_file:s0"
GPU_DEBUG = ("enable_gpu_debug_layers", "gpu_debug_app", "gpu_debug_layers")  # global settings
LAYER_PROPERTY = "debug.vulkan.khronos_validation."  # its settings as system properties (its JSON's keys)
LAYER_SETTINGS = {
    "validate_sync": "true",                 # synchronisation validation: SYNC-HAZARD-* reports
    "validate_best_practices": "true",       # reported, never failed
    "report_flags": "error,warn,perf,info",  # info: the status line that says the layer is active
    "duplicate_message_limit": "5",          # repeats of one message id logged at most
}
LOG_BUFFER = "16M"   # logcat's buffers under validation: a run's messages and its lines must all stay
UPSCALE = "4"        # the extra game run's XG_UPSCALE under validation
# --state-restore: a state saved by one start and loaded by the next, on a system with 16 KB pages.
PAGE_SIZE = 16384
PS16K = "ps16k"      # what names a 16 KB page system image (google_apis_ps16k)
STATE_FILE = "start-check.xgs"  # in the app's own files folder
# The vblanks. The save lies inside what every game run plays by default (--quit-at 300), so the game is known to
# get there, and far from the boot's first vblanks, where a start that loaded nothing would be as well. A save is
# served at the first VSync wait from its vblank on, and later still during a memory card access: 60 vblanks (a
# second) are left for it before the quit. The restoring start quits later than the saving one, so that the game
# plays on from the state for longer than the first start did and neither start's end line can stand for the
# other's. A start that ignores the load gets to that vblank too: the quit alone passes nothing, the state's own
# line must come before it (restore_problems).
STATE_SAVE_AT = 240
STATE_SAVE_QUIT = 300
STATE_LOAD_QUIT = 360
# The library's reservation in both starts (hexadecimal): the address port/android/loader/xgloader.c suggests for
# x86-64 (LOAD_RESERVE), the only ABI an emulator runs here. The loader checks it against the system's page size.
STATE_ADDRESS = "0x200000000000"


class SetupError(Exception):
    """The check cannot run here (exit 2), as opposed to a start that failed (exit 1)."""


class PickerStuck(Exception):
    """The folder picker stays in front of a start, which has failed for it (Check.past_picker): the device's
    remaining runs are not started (Check.on)."""


class Ended(SystemExit):
    """SIGTERM or SIGHUP came (Ending): raised wherever the check is, so that it unwinds and stops its emulator."""

    def __init__(self, signum: int):
        super().__init__(128 + signum)
        self.signum = signum


class Ending:
    """SIGTERM and SIGHUP while main runs (install to restore). The first raises Ended, once: a later one cannot
    cut short the unwinding it started. Never inside subprocess (held): that could leave the lock of a process
    taken, and the next wait for it would not see its end."""

    def __init__(self):
        self.signum, self.raised, self.holding = 0, False, False
        self.command: subprocess.Popen | None = None  # the one run waits for
        self.before: dict[int, object] = {}  # the handlers install replaced

    def install(self) -> None:
        self.__init__()  # nothing left of an earlier main's
        for signum in (signal.SIGTERM, signal.SIGHUP):
            if signum != signal.SIGHUP or signal.getsignal(signum) != signal.SIG_IGN:  # ignored: nohup's
                self.before[signum] = signal.signal(signum, self.came)

    def restore(self) -> None:
        for signum, handler in self.before.items():
            signal.signal(signum, handler)

    def came(self, signum: int, frame) -> None:
        self.signum = self.signum or signum
        if self.command is not None and not self.raised:
            self.command.kill()
        self.end()

    def end(self) -> None:
        if self.signum and not self.raised and not self.holding:
            self.raised = True
            raise Ended(self.signum)

    @contextlib.contextmanager
    def held(self):
        """A signal that comes inside raises Ended at the end of it. Not a blocked signal mask: a process started
        inside would inherit that, and SIGTERM would not end it."""
        self.holding = True
        try:
            yield
        finally:
            self.holding = False
            self.end()

    def run(self, cmd: list[str], timeout: float, input: str | None = None, **kw) -> subprocess.CompletedProcess:
        """subprocess.run with the output captured and a signal held: the first one kills the command, whatever
        its timeout, and raises Ended after it. The commands of the unwinding run to their end."""
        with self.held():
            with subprocess.Popen(cmd, stdin=None if input is None else subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.PIPE, **kw) as child:
                self.command = child
                try:
                    if self.signum and not self.raised:  # it came as the command started
                        child.kill()
                    out, err = child.communicate(input, timeout=timeout)
                except BaseException:
                    child.kill()
                    raise
                finally:
                    self.command = None
            done = subprocess.CompletedProcess(cmd, child.returncode, out, err)
            del child  # while held: an exception raised in its finalizer would be lost
        return done


ENDING = Ending()
PR_SET_PDEATHSIG = 1  # prctl(2)


def end_with_parent(parent: int) -> None:
    """SIGTERM to this process when PARENT, the process that started it, ends (Linux). A process this one starts
    does not inherit the setting. The kernel sends nothing for a parent that had ended before, whose place another
    process has taken by then: which one differs (init, or a service manager of the user's), so the caller names
    its own, and the signal is sent here."""
    libc = ctypes.CDLL(None, use_errno=True)
    if libc.prctl(PR_SET_PDEATHSIG, ctypes.c_ulong(signal.SIGTERM)) != 0:
        raise SetupError(f"--end-with-parent: {os.strerror(ctypes.get_errno())}")
    if os.getppid() != parent:
        with contextlib.suppress(OSError):  # who read this may have ended too
            say(f"--end-with-parent: the parent, {parent}, has ended already")
        os.kill(os.getpid(), signal.SIGTERM)


def say(text: str) -> None:
    print(f"android_start_check: {text}", flush=True)


def tool(*parts: str) -> Path:
    path = SDK.joinpath(*parts)
    if not path.exists():
        raise SetupError(f"no {path} (the Android SDK: ANDROID_HOME, default ~/Android/sdk)")
    return path


def run(cmd: list[str], timeout: float = 120, check: bool = False, **kw) -> subprocess.CompletedProcess:
    proc = ENDING.run(cmd, timeout, text=True, errors="replace", **kw)
    if check and proc.returncode != 0:
        raise SetupError(f"{shlex.join(cmd)}: exit {proc.returncode}: {(proc.stdout + proc.stderr).strip()[-300:]}")
    return proc


def setup_run(cmd: list[str], **kw) -> subprocess.CompletedProcess:
    """A command needed before the emulator can start."""
    try:
        return run(cmd, **kw)
    except subprocess.TimeoutExpired as exc:
        raise SetupError(f"{shlex.join(cmd)}: timed out after {exc.timeout} s") from exc
    except OSError as exc:
        raise SetupError(f"{shlex.join(cmd)}: {exc}") from exc


# ---- what the logs must and must not say (pure: tools/test_android_start_check.py) ----------------

LINE = re.compile(r"^\S+\s+\S+\s+(\d+)\s+(\d+)\s+([VDIWEF])\s+(.*?)\s*: (.*)$")  # logcat -v threadtime


def parse(log: str) -> list[tuple[int, str, str]]:
    """(pid, tag, message) of each logcat -v threadtime line."""
    out = []
    for line in log.splitlines():
        m = LINE.match(line)
        if m:
            out.append((int(m.group(1)), m.group(4), m.group(5)))
    return out


def screen_pixels(raw: bytes) -> tuple[int, int, bytes] | None:
    """(width, height, RGBA rows) of `adb exec-out screencap`'s raw picture: a header of width,
    height and format (32-bit little-endian), and from Android 9 its colour space too, then 4 bytes
    a pixel (RGBA_8888, RGBX_8888 or BGRA_8888: the fourth is alpha or unused). None when it is not
    one."""
    if len(raw) < 12:
        return None
    width, height = int.from_bytes(raw[0:4], "little"), int.from_bytes(raw[4:8], "little")
    header = len(raw) - width * height * 4
    if width <= 0 or height <= 0 or header not in (12, 16):
        return None
    return width, height, raw[header:]


def lit_share(raw: bytes, level: int = LIT_LEVEL) -> float | None:
    """The share of the screenshot's pixels with a colour channel above level, None when raw is no
    screenshot (screen_pixels)."""
    pixels = screen_pixels(raw)
    if pixels is None:
        return None
    width, height, data = pixels
    above = bytes(1 if v > level else 0 for v in range(256))
    lit = 0
    for channel in range(3):  # each pixel's byte 1 when that channel is lit, OR'd across the three
        lit |= int.from_bytes(data[channel::4].translate(above), "little")
    return lit.bit_count() / (width * height)


def png_of(raw: bytes) -> bytes | None:
    """The screenshot as a PNG (RGB), to keep beside the run's log; None when raw is no screenshot."""
    pixels = screen_pixels(raw)
    if pixels is None:
        return None
    width, height, data = pixels
    rgb = bytearray(width * 3)
    rows = bytearray()
    for y in range(height):
        row = data[y * width * 4:(y + 1) * width * 4]
        for c in range(3):
            rgb[c::3] = row[c::4]
        rows += b"\0" + rgb

    def chunk(kind: bytes, body: bytes) -> bytes:
        return len(body).to_bytes(4, "big") + kind + body + zlib.crc32(kind + body).to_bytes(4, "big")

    head = width.to_bytes(4, "big") + height.to_bytes(4, "big") + bytes([8, 2, 0, 0, 0])
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", head) + chunk(b"IDAT", zlib.compress(bytes(rows), 6)) + chunk(b"IEND", b"")


def app_pids(log: str, package: str) -> set[int]:
    """The app's processes as the system started them ("Start proc PID:PACKAGE/...")."""
    pids = set()
    for _, _, msg in parse(log):
        m = re.search(r"Start proc (\d+):" + re.escape(package) + r"(?:[/:]|\s|$)", msg)
        if m:
            pids.add(int(m.group(1)))
    return pids


def crashes(log: str, package: str, pids: set[int]) -> list[str]:
    """Lines that say the app crashed: a Java exception that ended one of its processes, a fatal
    signal in one, a native crash dump of one, or an ANR. Its processes are the package's own and
    its ":name" ones (RestartActivity's), never another package that only starts with its name."""
    name = re.escape(package) + r"(?::[\w.]+)?"
    named = re.compile(rf"Process: {name}, PID|>>> {name} <<<|ANR in {name}(?:\s|\(|$)")
    found = []
    for pid, tag, msg in parse(log):
        if named.search(msg) or ("FATAL EXCEPTION" in msg or "Fatal signal" in msg) and pid in pids:
            found.append(f"{tag}: {msg}")
    return found


def relaunched(log: str, pids: set[int]) -> list[str]:
    """SDL's word that its activity was made again in a process whose game had ended: Android
    destroyed the activity for a configuration change it does not take (resource overlays, for one,
    which no app can take), and SDL ends the game when its activity is destroyed."""
    return [f"{tag}: {msg} (the activity was made again after a configuration change; SDL ended the game)"
            for pid, tag, msg in parse(log) if tag == "SDL" and msg == "activity finished" and pid in pids]


# The end of a process of its own: Android's zygote names its status. quit.c's watchdog ends a quit that takes
# longer than QUIT_GRACE_MS with status 1, which the app's next start reports as a crash (CrashReport.java): an
# emulator's display can hold a frame for 3 s (its composer's fence wait), and one in the quit is enough.
QUIT_LATE = 2.8      # seconds from "xenogears: quit" to such an end, at least (the watchdog looks every 0.1 s)
STAMP = re.compile(r"^\S+\s+(\d+):(\d+):(\d+\.\d+)\s")
ENDED = re.compile(r"Process (\d+) exited cleanly \((\d+)\)$")


def own_ends(log: str, pids: set[int]) -> tuple[list[str], list[int]]:
    """The ends of these processes with a status other than 0: (problems, those the quit's watchdog ended:
    status 1, QUIT_LATE after the game's own "xenogears: quit")."""
    quits, problems, late = {}, [], []
    for line in log.splitlines():
        m, stamp = LINE.match(line), STAMP.match(line)
        if not m or not stamp:
            continue
        pid, tag, msg = int(m.group(1)), m.group(4), m.group(5)
        at = int(stamp.group(1)) * 3600 + int(stamp.group(2)) * 60 + float(stamp.group(3))
        if tag == GAME_TAG and msg == "xenogears: quit":
            quits[pid] = at
        end = ENDED.match(msg) if tag == "Zygote" else None
        if end is None or int(end.group(1)) not in pids or end.group(2) == "0":
            continue
        who, status = int(end.group(1)), end.group(2)
        if status == "1" and who in quits and (at - quits[who]) % 86400 >= QUIT_LATE:
            late.append(who)
        else:
            problems.append(f"{tag}: {msg} (the app ended with a status of its own, not a quit's 0)")
    return problems, late


def assets_seq(dumpsys: str) -> int | None:
    """The global configuration's assets sequence (" as.N" in dumpsys window's mGlobalConfiguration
    line): it grows each time the system's resource overlays change."""
    m = re.search(r" as\.(\d+)", dumpsys)
    return int(m.group(1)) if m else None


def missing(log: str, want: list[tuple[str, str]]) -> list[str]:
    text = "\n".join(msg for _, _, msg in parse(log))
    return [why for line, why in want if line not in text]


OPTIONS_READ = ("loader: options from ", f"the loader did not read {ENV_FILE} (the run's options)")


def load_wants(library: str) -> list[tuple[str, str]]:
    """What a load run must log: the loader's lines for the options file and the library, and
    port/src/gpu/present.c's for the window."""
    return [OPTIONS_READ, (f"loader: {library} at ", f"the loader did not load {library}"),
            ("present: window ", "the game did not open its window")]


def begin_wants(library: str) -> list[tuple[str, str]]:
    """What any start with a disc must log until the game plays: the loader's lines for the options file and
    the library, and port/src/main.c's."""
    return [OPTIONS_READ, (f"loader: {library} at ", f"the loader did not load {library}"),
            ("xenogears: entering kernelMain", "the game did not reach kernelMain")]


def game_missing(log: str, library: str, pids: set[int], quit_at: int) -> list[str]:
    """A game run or safe start needs begin_wants and quit_at.c's own line for the requested vblank.
    "xenogears: quit" alone is not enough. SDL's quit when Android destroys the activity prints it too (xg-7xkb)."""
    lines, _ = game_lines(log, pids)  # A safe start can span the crash report's process and the game's.
    return missing(log, begin_wants(library)) + end_problems(lines, quit_at)


# The safe start's sequence (--safe-start, port/src/gpu/vk_safestart.c).
CRASH_SWITCH_LINE = "vulkan: XG_VK_CRASH_IN_SETUP: a crash inside GPU setup"
SAFE_START_LINE = "vulkan: safe start: the last start ended during GPU setup"
SAFE_KEPT_LINE = "vulkan: safe start: level 1 kept"
REPORT_ACTIVITY = ".CrashReportActivity"  # what the app shows at the start after a crash (CrashReport.java)


def setup_crash_problems(log: str, pids: set[int]) -> list[str]:
    """safeStartCrashTest logs the switch before raising SIGSEGV, with abort() as a fallback."""
    switched = set()
    for pid, tag, msg in parse(log):
        if pid in pids and tag == GAME_TAG and msg.startswith(CRASH_SWITCH_LINE):
            switched.add(pid)
        elif pid in switched and msg.startswith(("Fatal signal 11 (SIGSEGV)", "Fatal signal 6 (SIGABRT)")):
            return []
    if not switched:
        return ["no XG_VK_CRASH_IN_SETUP line (a build without the test switches: "
                "tools/build_android.sh --updater-test)"]
    return ["no fatal SIGSEGV or SIGABRT after XG_VK_CRASH_IN_SETUP in the same process"]


def is_report(component: str | None) -> bool:
    return component is not None and component.endswith(REPORT_ACTIVITY)


# The state's sequence (--state-restore; port/src/system/stateslots.c, savestate.c and quit_at.c print the lines).
GAME_TAG = "xenogears"  # the logcat tag of the game's and the loader's output (xgloader.c TAG)
LIVE_COUNT = re.compile(r"state: live vblank count after the load: (\d+)")  # the running game's counter, not the file's


def restores_state(image: str, mode: str) -> bool:
    """Whether --state-restore's sequence runs on an AVD: a game one of a 16 KB page image."""
    return mode == "game" and PS16K in image


def page_size_problems(answer: str) -> list[str]:
    """What is wrong with the system's answer to getconf PAGE_SIZE."""
    answer = answer.strip()
    if not answer.isdecimal():
        return [f"the system did not say its page size (getconf PAGE_SIZE: {answer or 'no answer'})"]
    return [] if int(answer) == PAGE_SIZE else [f"the system has pages of {answer} bytes, not {PAGE_SIZE}"]


def game_lines(log: str, pids: set[int]) -> tuple[list[str], list[str]]:
    """The lines of the game and its loader in order, and a problem when more than one process wrote them:
    the app was started again, so one start's lines may not be read as another's."""
    said = [(pid, msg) for pid, tag, msg in parse(log) if tag == GAME_TAG and pid in pids]
    players = sorted({pid for pid, _ in said})
    return [msg for _, msg in said], ([f"the game was started again in another process ({players})"]
                                      if len(players) > 1 else [])


def address_problems(lines: list[str]) -> list[str]:
    """The loader's word that the library is not at STATE_ADDRESS (xgloader.c loadAddress, loadGame)."""
    return [f"not at the address both starts need: \"{line}\"" for line in lines
            if line.startswith("loader: no reservation at ") or re.match(r"loader: XG_LOAD_ADDRESS \S+ refused", line)]


def end_problems(lines: list[str], quit_at: int) -> list[str]:
    """A clean end at XG_QUIT_AT: quit_at.c's line for that very vblank. Its fallback's ("quit at: vblank N
    passed, asked by the fallback (XG_QUIT_AT)") is none."""
    if f"quit at: vblank {quit_at} (XG_QUIT_AT)" in lines:
        return []
    other = next((line for line in lines if line.startswith("quit at: ")), None)
    return [f"no clean end at vblank {quit_at} (XG_QUIT_AT)" + (f": \"{other}\"" if other else "")]


def save_problems(lines: list[str], path: str, asked: int, quit_at: int) -> tuple[int | None, list[str]]:
    """The vblank of the state the saving start wrote to path (None without its line), and what is wrong: it
    must log the save from vblank ASKED on, that the file was written, then its end. The save's line is the
    same for XG_STATE_SAVE and XG_STATE_SAVE_SAFE; the longer one of a slot saved between safe points (", with
    the safe point of vblank N") is never a file's."""
    saving = re.compile(rf"state: saving {re.escape(path)} at vblank (\d+) \(audio dump frame \d+\)")
    name = path.rsplit("/", 1)[-1]
    refused = next((line for line in lines if line.startswith(f"state: State not saved ({name}): ")), None)
    at = next((i for i, line in enumerate(lines) if saving.fullmatch(line)), None)
    if at is None:
        return None, [f"the game did not save the state (no \"state: saving {path} at vblank\" line)"
                      + (f": \"{refused}\"" if refused else "")] + end_problems(lines, quit_at)
    vblank = int(saving.fullmatch(lines[at]).group(1))
    problems = []
    if vblank < asked:
        problems.append(f"the state was saved at vblank {vblank}, before the {asked} asked")
    if f"state: State saved ({name})" not in lines[at:]:
        problems.append(f"the state was not written: \"{refused}\"" if refused
                        else f"no line says the state was written (\"state: State saved ({name})\")")
    return vblank, problems + end_problems(lines[at:], quit_at)


def restore_problems(lines: list[str], path: str, vblank: int, quit_at: int) -> list[str]:
    """What is wrong with the restoring start: it must log the state loaded from path at the vblank it was saved
    at, then that the game itself stands there, and after that its end. savestate.c (serveLoad) names the path,
    with " (converted)" after it when it converted, and the vblank of the file's header, which says nothing of the
    game that now runs; the next line, LIVE_COUNT, gives that game's own counter."""
    half = next((line for line in lines if line.startswith("state: load failed half way (")), None)
    if half:
        return [f"the load failed half way: \"{half}\""]
    refused = next((line for line in lines if line.startswith(f"state: Cannot load {path}: ")), None)
    if refused:
        return [f"the game refused the state: \"{refused}\""]
    loaded = re.compile(rf"state: loaded {re.escape(path)}(?: \(converted\))?: vblank (\d+) \(audio dump frame \d+\)")
    at = next((i for i, line in enumerate(lines) if loaded.fullmatch(line)), None)
    if at is None:
        return [f"the game did not load the state (no \"state: loaded {path}\" line)"] + end_problems(lines, quit_at)
    if not end_problems(lines[:at], quit_at):
        return [f"the state was loaded only after the end at vblank {quit_at} (XG_QUIT_AT)"]
    got = int(loaded.fullmatch(lines[at]).group(1))
    problems = [] if got == vblank else [f"the state was loaded at vblank {got}, not at the {vblank} it was saved at"]
    live = next((m for m in map(LIVE_COUNT.fullmatch, lines[at + 1:]) if m), None)
    if live is None:
        problems.append("no line after the load says where the restored game stands "
                        "(\"state: live vblank count after the load: N\")")
    elif int(live.group(1)) != vblank:
        problems.append(f"the restored game stands at vblank {live.group(1)}, not at the {vblank} it was saved at")
    return problems + end_problems(lines[at:], quit_at)


def open_apk(apk: Path) -> zipfile.ZipFile:
    try:
        return zipfile.ZipFile(apk)
    except (OSError, zipfile.BadZipFile, UnicodeDecodeError) as exc:
        raise SetupError(f"{apk}: {exc}") from exc


def twin_differences(apk: Path, twin: Path) -> list[str]:
    """TWIN_ENTRIES that are not byte for byte the same in both APKs."""
    def entry(z: zipfile.ZipFile, name: str) -> bytes:
        try:
            return z.read(name)
        except (OSError, zipfile.BadZipFile, UnicodeDecodeError, EOFError, zlib.error) as exc:
            raise SetupError(f"{z.filename}: {name}: {str(exc) or 'unexpected end of file'}") from exc

    diffs = []
    with open_apk(apk) as a, open_apk(twin) as b:
        for name in TWIN_ENTRIES:
            try:
                same = entry(a, name) == entry(b, name)
            except KeyError:
                same = False
            if not same:
                diffs.append(name)
    return diffs


# ---- what the validation layer said (--validation) --------------------------------------------

# Messages of the layer's that are not the game's fault, each by its id and a part of its text (empty: any text of
# that id), with the reason. Never a blanket filter: an entry names one message, and why.
VALIDATION_ALLOW: tuple[tuple[str, str, str], ...] = ()

VALIDATION_TAG = "VALIDATION"  # the layer's logcat tag
VALIDATION_HEAD = re.compile(r"^Validation ([A-Za-z ]+?): \[ (\S+) \]\s*(.*)$")
SEVERITIES = {"Error": "error", "Warning": "warning", "Performance Warning": "performance",
              "Information": "info", "Verbose": "verbose"}
# Its status message at vkCreateInstance (an info message: report_flags must have info), a line for each part
# that is on: "Validation Information: [ CURRENT-VALIDATION-ENABLED ] | MessageID = 0x...", "vkCreateInstance():
# Current Validation Enabled:", "  - Core Checks", "  - Synchronization", ...
LAYER_ACTIVE = "CURRENT-VALIDATION-ENABLED"
SYNC_ON = re.compile(r"^- Synchronization$", re.M)


class Message(NamedTuple):
    severity: str  # error, warning, performance, info, verbose
    id: str        # VUID-..., SYNC-HAZARD-..., BestPractices-..., UNASSIGNED-...
    text: str      # its lines, joined


def validation_messages(log: str, pids: set[int]) -> list[Message]:
    """The layer's messages from the app's processes: its VALIDATION lines in a logcat -v threadtime log.
    One message of several lines is logged as one entry, printed a line each under the same header: a
    head line ("Validation Error: [ ID ] ...") starts a message, and the next lines of that thread
    that are not a head belong to it."""
    out: list[Message] = []
    open_: dict[tuple[int, int], int] = {}  # (pid, tid): its message being read, an index in out
    for line in log.splitlines():
        m = LINE.match(line)
        if not m or m.group(4) != VALIDATION_TAG or int(m.group(1)) not in pids:
            continue
        thread, text = (int(m.group(1)), int(m.group(2))), m.group(5).rstrip()
        head = VALIDATION_HEAD.match(text)
        if head:
            severity = SEVERITIES.get(head.group(1), head.group(1).lower())
            open_[thread] = len(out)
            out.append(Message(severity, head.group(2), head.group(3).strip()))
        elif thread in open_ and text.strip():
            i = open_[thread]
            out[i] = out[i]._replace(text=(out[i].text + "\n" + text.strip()).strip())
    return out


def allowed(message: Message, allow=VALIDATION_ALLOW) -> str | None:
    """The reason the allowlist gives for this message, None when it names none."""
    return next((why for vid, part, why in allow if message.id == vid and part in message.text), None)


def fails(message: Message) -> bool:
    """An error of the layer's, or a synchronisation hazard whatever its severity."""
    return message.severity == "error" or message.id.startswith("SYNC-HAZARD")


def first_line(text: str, width: int = 300) -> str:
    """A message's text on one line, without its MessageID and its list of objects ("Objects: N" and a line
    each), cut to width."""
    parts = []
    for part in text.splitlines():
        part = part.strip()
        if re.fullmatch(r"Objects: \d+", part):
            break
        part = re.sub(r"\|?\s*MessageID = 0x[0-9a-f]+\s*\|?", "", part).strip()
        if part:
            parts.append(part)
    text = " ".join(parts)
    return text if len(text) <= width else text[:width - 3] + "..."


class Verdict(NamedTuple):
    failing: list[tuple[str, int, str]]   # (id, count, first message): errors and hazards, not allowed
    reported: list[tuple[str, int, str]]  # (severity id, count, first message): warnings and performance warnings
    allowed: list[tuple[str, int, str]]   # (id, count, reason)
    active: bool                          # the layer said it was active (its status line)
    sync: bool                            # with synchronisation validation on


def validation_verdict(messages: list[Message], allow=VALIDATION_ALLOW) -> Verdict:
    """The messages of one run, each distinct one (by id) once with its count and its first text."""
    counts: dict[str, int] = {}
    first: dict[str, Message] = {}
    active = sync = False
    for message in messages:
        if message.id == LAYER_ACTIVE:
            active = True
            sync = sync or SYNC_ON.search(message.text) is not None
            continue
        counts[message.id] = counts.get(message.id, 0) + 1
        first.setdefault(message.id, message)
    failing, reported, passed = [], [], []
    for vid, message in first.items():
        why = allowed(message, allow) if fails(message) else None
        if why is not None:
            passed.append((vid, counts[vid], why))
        elif fails(message):
            failing.append((vid, counts[vid], first_line(message.text)))
        elif message.severity not in ("info", "verbose"):  # those only in the run's *-validation.txt
            reported.append((f"{message.severity} {vid}", counts[vid], first_line(message.text)))
    return Verdict(failing, reported, passed, active, sync)


def validation_problems(verdict: Verdict) -> list[str]:
    """A run's failures from its verdict: each error or hazard, and a layer that was not active."""
    problems = [f"validation {vid} (x{count}): {text}" for vid, count, text in verdict.failing]
    if not verdict.active:
        problems.append(f"the validation layer was not active in the game (no {LAYER_ACTIVE} message of its "
                        f"processes): nothing was validated")
    elif not verdict.sync:
        problems.append("the validation layer was active without synchronisation validation (validate_sync)")
    return problems


def validation_report(messages: list[Message], verdict: Verdict) -> str:
    """The text of a run's *-validation.txt: every distinct message, its count and its whole first text."""
    out = [f"{len(messages)} messages; {len(verdict.failing)} failing, {len(verdict.allowed)} allowed, "
           f"{len(verdict.reported)} reported; layer active: {verdict.active}, synchronisation: {verdict.sync}", ""]
    seen: set[str] = set()
    for message in messages:
        if message.id in seen:
            continue
        seen.add(message.id)
        count = sum(1 for m in messages if m.id == message.id)
        out += [f"{message.severity} {message.id} (x{count})", message.text, ""]
    return "\n".join(out)


# ---- the app set up over adb: its options file and the folder picker (tools/state_runtime.py too) -

OPTION_KEY = re.compile(r"XG_[A-Z0-9_]+")


def env_text(options: dict[str, str]) -> str:
    """ENV_FILE's text for options, a KEY=VALUE line each. The loader takes XG_* keys only and never
    its own XG_ANDROID_*, and refuses an overlong key or line: one of those here is the caller's
    mistake (ValueError), not something to find out from a run that ignored it."""
    lines = []
    for key, value in options.items():
        value = str(value)
        if not OPTION_KEY.fullmatch(key) or key.startswith("XG_ANDROID_") or len(key) > ENV_KEY_MAX:
            raise ValueError(f"{key}: not an option the loader takes (XG_[A-Z0-9_]+, not XG_ANDROID_*, "
                             f"{ENV_KEY_MAX} characters at most)")
        if "\n" in value or "\r" in value or len(key) + 1 + len(value) > ENV_LINE_MAX:
            raise ValueError(f"{key}: its value must be one line, {ENV_LINE_MAX} characters at most with the key")
        lines.append(f"{key}={value}\n")
    return "".join(lines)


def adopt_command(folder: str, *paths: str) -> str:
    """A shell command (adb root) that gives paths adb put in the app's own folder that folder's owner and
    SELinux context, with the app's categories, as if the app had made them. Without the context the app may
    not read them: on Android 13 a pushed file is storage_file:s0, and its read was denied (avc, measured)."""
    where = shlex.quote(folder)
    what = " ".join(shlex.quote(path) for path in paths)
    return f"chown -R $(stat -c %u:%g {where}) {what} && chcon -R $(stat -c %C {where}) {what}"


def top_activity(dumpsys: str) -> str | None:
    """The activity in front, "package/class", from dumpsys activity activities' topResumedActivity
    line (ActivityRecord{HASH uUSER COMPONENT tTASK}), or on Android 11, which prints none, its
    ResumedActivity line; None when none is resumed."""
    m = (re.search(r"topResumedActivity=ActivityRecord\{([^}]*)\}", dumpsys)
         or re.search(r"ResumedActivity: ActivityRecord\{([^}]*)\}", dumpsys))
    return next((part for part in m.group(1).split() if "/" in part), None) if m else None


def is_picker(component: str | None) -> bool:
    """The system's document picker: DocumentsUI, Google's (com.google.android.documentsui) or AOSP's."""
    return component is not None and component.split("/", 1)[0].endswith(".documentsui")


def close_picker(top, back, package: str, *, timeout: float = PICKER_TIMEOUT, gone: float = PICKER_GONE,
                 presses: int = PICKER_PRESSES, sleep=time.sleep, clock=time.monotonic) -> tuple[bool, list[str]]:
    """Back on the system's folder picker, which XgActivity opens in front of every start until a disc
    folder has been chosen (never on a test device: the disc is xenogears.env's XG_DISC), so that the
    app comes to the front and its game starts. top() is the activity in front (top_activity), back()
    presses Back. Back is pressed only while the picker is in front: on the app it would end the
    activity before the game traps Back, and open the game's menu after. Once more only when the
    picker is still in front GONE seconds after a press (that Back went up a folder or closed the
    picker's drawer). (closed, problems); not closed and no problem when no picker came in TIMEOUT
    seconds (the app had a folder, or does not ask any more)."""
    start = clock()
    while not is_picker(top()):
        if clock() - start >= timeout:
            return False, []
        sleep(0.5)
    now = None
    for _ in range(presses):
        back()
        since = clock()
        while True:
            sleep(0.5)
            now = top()
            if now is not None and now.split("/", 1)[0] == package:
                return True, []
            if clock() - since >= gone:
                break
        if not is_picker(now):
            return True, [f"after Back on the folder picker, {now or 'no activity'} is in front, not the app"]
    return False, [f"the folder picker ({now}) is still in front after Back {presses} times"]


# ---- AVDs and emulators ---------------------------------------------------------------------

def avd_home() -> Path:
    if os.environ.get("ANDROID_AVD_HOME"):
        return Path(os.environ["ANDROID_AVD_HOME"])
    user = os.environ.get("ANDROID_USER_HOME") or os.environ.get("ANDROID_EMULATOR_HOME")
    return Path(user) / "avd" if user else Path.home() / ".android" / "avd"


def ensure_avd(name: str, image: str) -> None:
    """The AVD, made from its system image when it does not exist yet."""
    ini = avd_home() / f"{name}.ini"
    if ini.is_file():
        return
    if not SDK.joinpath(*image.split(";")).is_dir():
        raise SetupError(f"AVD {name}: system image {image} is not installed "
                         f"(sdkmanager --install '{image}')")
    say(f"AVD {name}: made from {image}")
    setup_run([str(tool("cmdline-tools", "latest", "bin", "avdmanager")), "create", "avd", "-n", name, "-k", image,
               "-d", "pixel_7"], input="no\n", timeout=300, check=True)
    folder = None
    for line in ini.read_text(encoding="utf-8").splitlines():
        if line.startswith("path="):
            folder = Path(line[5:])
    if folder is None or not (folder / "config.ini").is_file():
        raise SetupError(f"AVD {name}: avdmanager made no config.ini")
    lines = [line for line in (folder / "config.ini").read_text(encoding="utf-8").splitlines()
             if line.split("=", 1)[0] not in AVD_CONFIG]
    lines += [f"{key}={value}" for key, value in AVD_CONFIG.items()]
    (folder / "config.ini").write_text("\n".join(lines) + "\n", encoding="utf-8")


def with_kvm(cmd: list[str]) -> list[str]:
    """The emulator needs /dev/kvm: as it is when this process may open it, else through sg kvm when the
    user is in the kvm group without this session having it (a group added after login)."""
    if os.access("/dev/kvm", os.R_OK | os.W_OK):
        return cmd
    user = pwd.getpwuid(os.getuid()).pw_name
    try:
        members = grp.getgrnam("kvm").gr_mem
    except KeyError:
        members = []
    if user in members and shutil.which("sg"):
        return ["sg", "kvm", "-c", shlex.join(cmd)]
    raise SetupError("no access to /dev/kvm (the emulator needs KVM: the kvm group)")


def free_port(adb: Path) -> int:
    """An even console port from 5600 on that no emulator uses and nothing listens on (the port and the
    next, adb's)."""
    listed = setup_run([str(adb), "devices"], timeout=30).stdout
    for port in range(5600, 5682, 2):
        if f"emulator-{port}" in listed:
            continue
        try:
            for p in (port, port + 1):
                with socket.socket() as s:
                    s.bind(("127.0.0.1", p))
        except OSError:
            continue
        return port
    raise SetupError("no free emulator port in 5600-5681")


class Emulator:
    """One headless emulator of an AVD, started for the check and always stopped after it."""

    def __init__(self, name: str, work: Path):
        self.name, self.work = name, work
        self.adb = tool("platform-tools", "adb")
        self.port = free_port(self.adb)
        self.serial = f"emulator-{self.port}"
        self.proc: subprocess.Popen | None = None
        self.sdk = 0  # the system's API level, read once it has booted

    def __enter__(self) -> "Emulator":
        cmd = [str(tool("emulator", "emulator")), "-avd", self.name, "-port", str(self.port), "-no-window",
               "-no-audio", "-no-snapshot", "-no-boot-anim", "-no-metrics", "-gpu", RENDERER]
        try:
            # Held: a signal between the emulator's start and self.proc would leave one that stop does not know.
            with open(self.work / f"{self.name}-emulator.log", "wb") as log, ENDING.held():
                self.proc = subprocess.Popen(with_kvm(cmd), stdout=log, stderr=subprocess.STDOUT,
                                             stdin=subprocess.DEVNULL, start_new_session=True)
            self.wait_boot()
            self.adb_run("root", timeout=60)
            self.adb_run("wait-for-device", timeout=60)
            self.wait_boot()
            prop = self.shell("getprop ro.build.version.sdk", timeout=15)
            sdk = prop.stdout.strip()
            if prop.returncode != 0 or not sdk.isdecimal():
                reason = f"exit {prop.returncode}" if prop.returncode else "expected a number"
                raise SetupError(f"{self.name}: could not read the API level (getprop ro.build.version.sdk: {reason})")
            self.sdk = int(sdk)
            # The system's "Viewing full screen" hint over an app's first full-screen window: a lit panel
            # of a quarter to a third of the screen (Android 13 and 16), which would light a black game
            # screen past LIT_MIN. Taken as seen already, for every app.
            self.shell("settings put secure immersive_mode_confirmations confirmed", timeout=30)
            # No error or "not responding" box of the system's: on a machine short of memory System UI's own
            # took the focus, and Back never reached the folder picker. The app's crashes and ANRs are read
            # from the log (crashes), not from a box.
            self.shell("settings put global hide_error_dialogs 1", timeout=30)
            self.wait_settled()
        except BaseException:
            self.stop()
            raise
        return self

    def __exit__(self, *exc) -> None:
        self.stop()

    def wait_boot(self) -> None:
        start = time.time()
        while time.time() - start < BOOT_TIMEOUT:
            if self.proc is not None and self.ended(0):
                raise SetupError(f"the emulator of {self.name} ended (exit {self.proc.returncode}): "
                                 f"{self.work / (self.name + '-emulator.log')}")
            if self.shell("getprop sys.boot_completed", timeout=15).stdout.strip() == "1":
                return
            time.sleep(3)
        raise SetupError(f"the emulator of {self.name} did not boot in {BOOT_TIMEOUT} s")

    def wait_settled(self) -> None:
        """Until the system's resource overlays have stopped changing after the boot: the global
        configuration's assets sequence (dumpsys window, " as.N") the same for SETTLE_STABLE seconds,
        and SETTLE_MIN seconds at least. While they change, Android makes every activity again; both
        images change them a few seconds after BOOT_COMPLETED (Config changes=80000000), and on the
        Android 13 one the app's activity was made again 3 s after its start, so SDL ended the game.
        Android 11 names no sequence (THEME_SDK): there SETTLE_MIN seconds."""
        start = since = time.time()
        last = None
        while time.time() - start < SETTLE_TIMEOUT:
            seq = self.assets()
            if seq != last:
                last, since = seq, time.time()
            elif ((seq is not None or self.sdk < THEME_SDK) and time.time() - start >= SETTLE_MIN
                  and time.time() - since >= SETTLE_STABLE):
                return
            time.sleep(2)
        say(f"{self.name}: the resource overlays still changed {SETTLE_TIMEOUT} s after the boot; going on "
            f"(a relaunch fails a run)")

    def assets(self) -> int | None:
        return assets_seq(self.shell("dumpsys window | grep -m1 mGlobalConfiguration", timeout=30).stdout)

    def make_theme_overlay(self) -> None:
        """A fabricated overlay of one system colour (THEME_OVERLAY, disabled; needs adb root): turned on
        and off, it changes the resource overlays as a dynamic-colour theme does (a new wallpaper's
        colours), which made Android recreate the activity and SDL end the game (xg-7xkb). None on
        Android 11 (THEME_SDK)."""
        if self.sdk < THEME_SDK:
            return
        self.shell(shlex.join(["cmd", "overlay", "fabricate", "--target", "android", "--name",
                               THEME_OVERLAY.split(":")[1], "android:color/system_accent1_100", "0x1c",
                               "0xff336699"]))
        self.shell(f"cmd overlay disable {THEME_OVERLAY}")
        if THEME_OVERLAY not in self.shell("cmd overlay list android").stdout:
            raise SetupError(f"{self.name}: could not make the theme overlay (cmd overlay fabricate)")

    def theme_change(self) -> list[str]:
        """The theme overlay turned on and off while the game runs: two changes of the resource
        overlays. Both commands must succeed and the system's assets sequence must advance.
        None on Android 11 (THEME_SDK)."""
        if self.sdk < THEME_SDK:
            return []
        before = self.assets()
        problems = []
        # Even a timed-out enable may have taken effect, so always try the disable.
        for action in ("enable", "disable"):
            done = self.shell(f"cmd overlay {action} {THEME_OVERLAY}")
            if done.returncode != 0:
                error = (done.stderr or "").strip()[-200:]
                problems.append(f"cmd overlay {action} failed (exit {done.returncode})"
                                + (f": {error}" if error else ""))
            time.sleep(2)
        after = self.assets()
        if before is None or after is None or after <= before:
            problems.append(f"the theme change did not happen (assets sequence {before} to {after})")
        return problems

    def abi(self) -> str:
        return self.shell("getprop ro.product.cpu.abi", timeout=15).stdout.strip()

    def layer_on(self, package: str, library: Path) -> None:
        """The validation layer (library, this emulator's ABI's) in LAYER_DIR, injected by the loader into
        package's processes, with LAYER_SETTINGS; logcat's buffers made LOG_BUFFER. Needs adb root and a
        debuggable system image: SetupError when a step did not take."""
        target = f"{LAYER_DIR}/{LAYER_FILE}"
        self.shell(f"mkdir -p {LAYER_DIR}")
        push = self.adb_run("push", str(library), target, timeout=120)
        if push.returncode != 0:
            raise SetupError(f"{self.name}: adb push {library.name}: {(push.stdout + push.stderr).strip()[-200:]}")
        self.shell(f"chmod 755 {LAYER_DIR} && chmod 644 {target} && chcon {LAYER_CONTEXT} {LAYER_DIR} {target}")
        values = {"enable_gpu_debug_layers": "1", "gpu_debug_app": package, "gpu_debug_layers": LAYER}
        for key, value in values.items():
            self.shell(shlex.join(["settings", "put", "global", key, value]))
        for key, value in LAYER_SETTINGS.items():
            self.shell(shlex.join(["setprop", LAYER_PROPERTY + key, value]))
        self.adb_run("logcat", "-G", LOG_BUFFER, timeout=30)
        wrong = [key for key, value in values.items()
                 if self.shell(f"settings get global {key}").stdout.strip() != value]
        wrong += [key for key, value in LAYER_SETTINGS.items()
                  if self.shell(f"getprop {LAYER_PROPERTY}{key}").stdout.strip() != value]
        labels = self.shell(f"ls -dZ {LAYER_DIR} {target}").stdout.split()
        if labels.count(LAYER_CONTEXT) != 2:
            wrong.append(f"{target} labelled {LAYER_CONTEXT}")
        if wrong:
            raise SetupError(f"{self.name}: the validation layer could not be put on ({', '.join(wrong)})")

    def layer_off(self) -> None:
        """No layer injected any more, its settings and its library gone (layer_on undone; harmless when
        nothing is there). The settings outlive the emulator: its data partition is kept. After a signal the
        commands share ENDING_LIMIT, as the emulator is stopped only after them; what that cuts short, the AVD's
        next check mends, which calls this before its runs (Check.on)."""
        commands = [f"settings delete global {key}" for key in GPU_DEBUG]
        commands += [shlex.join(["setprop", LAYER_PROPERTY + key, ""]) for key in LAYER_SETTINGS]
        commands.append(f"rm -f {LAYER_DIR}/{LAYER_FILE}; rmdir {LAYER_DIR} 2>/dev/null; true")
        if not ENDING.raised:
            for command in commands:
                self.shell(command)
            return
        end = time.monotonic() + ENDING_LIMIT
        for command in commands:
            left = end - time.monotonic()
            if left <= 0:
                return
            with contextlib.suppress(OSError):  # adb could not be started: Ended goes on, with its exit code
                self.shell(command, timeout=left)

    def ended(self, timeout: float) -> bool:
        """Whether the emulator's process ends within timeout seconds."""
        with ENDING.held():
            try:
                self.proc.wait(timeout=timeout)
                return True
            except subprocess.TimeoutExpired:
                return False

    def stop(self) -> None:
        """The emulator told to end over adb, and killed when it does not, or when adb hangs or cannot run. One
        that lives on after that is named in the output: nothing is raised, which would take Ended's place."""
        if self.proc is None:
            return
        try:
            run([str(self.adb), "-s", self.serial, "emu", "kill"], timeout=ENDING_LIMIT if ENDING.raised else 30)
            asked = True
        except (OSError, subprocess.TimeoutExpired):
            asked = False
        if not (asked and self.ended(60)):
            for sig in (signal.SIGTERM, signal.SIGKILL):
                with contextlib.suppress(ProcessLookupError, PermissionError):  # ended says whether it lives
                    os.killpg(self.proc.pid, sig)
                if self.ended(20):
                    break
            else:
                with contextlib.suppress(OSError):  # who read this may have ended too
                    say(f"the emulator of {self.name} (process {self.proc.pid}) still runs after SIGTERM and SIGKILL")
        self.proc = None

    def adb_run(self, *args: str, timeout: float = 120) -> subprocess.CompletedProcess:
        try:
            return run([str(self.adb), "-s", self.serial, *args], timeout=timeout)
        except subprocess.TimeoutExpired:
            return subprocess.CompletedProcess(args, 124, "", "timed out")

    def shell(self, command: str, timeout: float = 60) -> subprocess.CompletedProcess:
        return self.adb_run("shell", command, timeout=timeout)

    def pid(self, package: str) -> int | None:
        out = self.shell(f"pidof {shlex.quote(package)}", timeout=15).stdout.split()
        return int(out[0]) if out and out[0].isdigit() else None

    def log(self) -> str:
        return self.adb_run("logcat", "-d", "-b", "main,system,crash", "-v", "threadtime", timeout=60).stdout

    def top(self) -> str | None:
        return top_activity(self.shell("dumpsys activity activities | grep -E 'topResumedActivity=|ResumedActivity: '",
                                       timeout=30).stdout)

    def back(self) -> None:
        self.shell("input keyevent KEYCODE_BACK", timeout=30)

    def screen(self) -> bytes:
        """The screen as `screencap` gives it raw (screen_pixels), empty when it did not."""
        try:
            proc = ENDING.run([str(self.adb), "-s", self.serial, "exec-out", "screencap"], SCREEN_TIMEOUT)
        except subprocess.TimeoutExpired:
            return b""
        return proc.stdout if proc.returncode == 0 else b""


# ---- the check ------------------------------------------------------------------------------

def layer_zip() -> Path:
    """The pinned layer's zip (tools/deps.json LAYER_PIN) in the dependency cache, its sum checked."""
    try:
        return deps.find(LAYER_PIN, deps.load()[LAYER_PIN], deps.cache_dir(None))
    except (deps.DepsError, KeyError) as exc:
        raise SetupError(f"--validation: {exc}") from exc


def layer_library(archive: Path, abi: str, out: Path) -> Path:
    """The layer's library for abi, from its zip (<top folder>/<abi>/LAYER_FILE) into out."""
    with zipfile.ZipFile(archive) as z:
        name = next((n for n in z.namelist() if n.endswith(f"/{abi}/{LAYER_FILE}") or n == f"{abi}/{LAYER_FILE}"),
                    None)
        if name is None:
            raise SetupError(f"{archive.name} has no {abi}/{LAYER_FILE}")
        out.mkdir(parents=True, exist_ok=True)
        path = out / f"{abi}-{LAYER_FILE}"
        path.write_bytes(z.read(name))
    return path


def launcher_of(apk: Path) -> tuple[str, str]:
    """The package and its launcher activity's class, by name: a test build's package has a suffix
    (tools/build_android.sh --id-suffix) that its classes do not, so "PACKAGE/.XgActivity" names
    no class there."""
    out = setup_run([str(tool("build-tools", BUILD_TOOLS, "aapt2")), "dump", "badging", str(apk)], check=True).stdout
    package = re.search(r"^package: name='([^']+)'", out, re.M)
    activity = re.search(r"^launchable-activity: name='([^']+)'", out, re.M)
    if not package or not activity:
        raise SetupError(f"{apk.name}: aapt2 names no package or no launcher activity")
    return package.group(1), activity.group(1)


def carried(apk: Path) -> set[str]:
    """The game libraries the APK carries (libxenogears[-enhanced]-<region>.so)."""
    with open_apk(apk) as z:
        return {Path(n).name for n in z.namelist() if re.fullmatch(r"lib/[^/]+/libxenogears-.*\.so", n)}


def library(region: str, engine: str) -> str:
    return f"libxenogears-{'enhanced-' if engine == 'enhanced' else ''}{region}.so"


class Check:
    def __init__(self, apk: Path, discs: dict[str, Path], runs: list[tuple[str, str]], quit_at: int, work: Path,
                 safe: bool = False, layer: Path | None = None):
        """safe: --safe-start's sequence after the game runs; layer: the validation layer's zip
        (layer_zip) for --validation, None without it."""
        self.apk, self.discs, self.runs, self.quit_at, self.work = apk, discs, runs, quit_at, work
        self.safe = safe
        self.package, self.activity = launcher_of(apk)
        self.files = f"/sdcard/Android/data/{self.package}/files"
        self.failed: list[str] = []
        self.layer = layer
        self.emulator: Emulator | None = None  # the last one started (on)
        # Every distinct validation message of every run: id -> (failing, severity or reason, first text, runs)
        self.findings: dict[str, tuple[bool, str, str, list[str]]] = {}

    def result(self, avd: str, what: str, problems: list[str], log: str, note: str = "") -> None:
        name = f"{avd}-{what.replace(':', '-').replace(' ', '-')}.log"
        (self.work / name).write_text(log, encoding="utf-8")
        if problems:
            self.failed.append(f"{avd} {what}")
            say(f"FAIL {avd} {what}: {'; '.join(problems[:4])} (log {self.work / name})")
        else:
            say(f"pass {avd} {what}{': ' + note if note else ''}")

    def start_command(self) -> str:
        """The launcher's start: no extras (a release build takes none but region; the options are
        ENV_FILE's)."""
        return shlex.join(["am", "start", "-n", f"{self.package}/{self.activity}"])

    def launch(self, emu: Emulator) -> None:
        """Stop the app and start it with a fresh log. An earlier run's lines could let this one pass."""
        emu.shell(f"am force-stop {self.package}")
        clear = emu.adb_run("logcat", "-b", "all", "-c")
        if clear.returncode != 0:
            error = (clear.stderr or clear.stdout or "").strip()[-200:]
            raise SetupError(f"{emu.name}: logcat could not be cleared (exit {clear.returncode})"
                             + (f": {error}" if error else ""))
        emu.shell(self.start_command())

    def start(self, emu: Emulator) -> int | None:
        """The app started: its process, None when none came. After a run whose quit the watchdog ended
        (own_ends), the start shows the crash report first: Back on it, and the game's own process."""
        before = emu.log()
        late = own_ends(before, app_pids(before, self.package))[1]
        self.launch(emu)
        start = time.time()
        if late:
            say(f"  the quit before took over {QUIT_LATE} s and the watchdog ended it: Back on the crash report first")
            while not is_report(emu.top()) and time.time() - start < START_TIMEOUT:
                time.sleep(0.5)
            if is_report(emu.top()):
                emu.back()
                start = time.time()
        while time.time() - start < START_TIMEOUT:
            pid = emu.pid(self.package)
            if pid is not None:
                return pid
            time.sleep(0.5)
        return None

    def past_picker(self, emu: Emulator, avd: str, what: str, pid: int | None,
                    earlier: list[str] | None = None) -> tuple[bool, list[str]]:
        """Back on the folder picker in front of WHAT's start, whose process is PID: close_picker's answer when
        the picker went or none came. One still in front after every Back ends the run here, failed with that
        (and with what went wrong EARLIER in it), and the device's runs with it (PickerStuck)."""
        closed, problems = close_picker(emu.top, emu.back, self.package)
        if closed or not problems:
            return closed, problems
        log = emu.log()
        judged, pids = self.judge(log, {pid, emu.pid(self.package)})
        layer, note = self.validated(avd, what, log, pids)
        self.result(avd, what, problems + (earlier or []) + self.gone(pid, pids) + judged + layer, log, note)
        emu.shell(f"am force-stop {self.package}")
        raise PickerStuck(problems[0])

    def judge(self, log: str, seen: set[int]) -> tuple[list[str], set[int]]:
        """Crashes, relaunches and ends with a status of their own of the app's processes (those the system
        started, and those seen)."""
        pids = app_pids(log, self.package) | {p for p in seen if p}
        return crashes(log, self.package, pids) + relaunched(log, pids) + own_ends(log, pids)[0], pids

    def validated(self, avd: str, what: str, log: str, pids: set[int]) -> tuple[list[str], str]:
        """Under --validation: the run's failures from the layer's messages (each distinct error and
        hazard printed whole), and a note of what was reported; its messages kept in *-validation.txt.
        Nothing without --validation."""
        if self.layer is None:
            return [], ""
        messages = validation_messages(log, pids)
        verdict = validation_verdict(messages)
        name = f"{avd}-{what.replace(':', '-').replace(' ', '-')}-validation.txt"
        (self.work / name).write_text(validation_report(messages, verdict), encoding="utf-8")
        run = f"{avd} {what}"
        for vid, count, text in verdict.failing:
            say(f"  {run}: validation {vid} (x{count}): {text}")
            self.findings.setdefault(vid, (True, "error", text, []))[3].append(run)
        for vid, count, why in verdict.allowed:
            self.findings.setdefault(vid, (False, f"allowed: {why}", "", []))[3].append(run)
        for kind, count, text in verdict.reported:
            severity, vid = kind.split(" ", 1)
            self.findings.setdefault(vid, (False, severity, text, []))[3].append(run)
        note = (f"validated: no errors or hazards"
                + (f", {len(verdict.allowed)} allowed" if verdict.allowed else "")
                + (f", {len(verdict.reported)} other messages reported" if verdict.reported else "")
                + f" ({name})")
        return validation_problems(verdict), note

    def validation_summary(self) -> None:
        """Every distinct validation message of the check, once: failing ones first."""
        if self.layer is None:
            return
        failing = sum(1 for f in self.findings.values() if f[0])
        say(f"validation: {failing} distinct errors or hazards (failed), "
            f"{len(self.findings) - failing} other distinct messages (reported, not failed)")
        for vid, (fail, kind, text, runs) in sorted(self.findings.items(), key=lambda item: (not item[1][0], item[0])):
            where = runs[0] + (f" and {len(runs) - 1} more runs" if len(runs) > 1 else "")
            say(f"  {'FAIL ' if fail else ''}{kind} {vid} ({where}){': ' + text if text else ''}")

    def gone(self, pid: int | None, pids: set[int]) -> list[str]:
        if pid is not None:
            return []
        return ["the app's process ended at once" if pids else "the app's process never appeared"]

    def env(self, engine: str, region: str, **more: str) -> dict[str, str]:
        """A run's options (ENV_FILE): no settings file, no BIOS, the update check off, the engine and
        the region (the loader's XG_REGION, as the region extra would)."""
        return {"XG_SETTINGS": "none", "XG_BIOS": "none", "XG_UPDATE_CHECK": "off", "XG_ENGINE": engine,
                "XG_REGION": region, **more}

    def owner(self, emu: Emulator) -> str | None:
        """UID:GID of the app's own files folder, None while it does not exist."""
        owner = emu.shell(f"stat -c %u:%g {self.files}").stdout.strip()
        return owner if re.fullmatch(r"\d+:\d+", owner) else None

    def ensure_files(self, emu: Emulator, avd: str) -> bool:
        """The app's own files folder (Android/data/<package>/files), made by the app so that it reads
        what adb puts there (a folder adb makes is not the app's): a start with no options and the
        folder picker closed, until the loader has asked SDL for the folder (its first step), then
        stopped. A failure is the AVD's ("files")."""
        if self.owner(emu) is not None:
            return True
        pid = self.start(emu)
        _, problems = self.past_picker(emu, avd, "files", pid)
        start = time.time()
        while self.owner(emu) is None and time.time() - start < FILES_TIMEOUT and emu.pid(self.package) is not None:
            time.sleep(1)
        log = emu.log()
        emu.shell(f"am force-stop {self.package}")
        if self.owner(emu) is not None:
            return True
        crashed, _ = self.judge(log, {pid})
        self.result(avd, "files", problems + crashed + [f"the app made no {self.files}"], log)
        return False

    def options(self, emu: Emulator, avd: str, what: str, options: dict[str, str]) -> bool:
        """The run's options as ENV_FILE in the app's own files folder, made the app's; the local copy
        is kept beside the logs. A failure is the run's."""
        local = self.work / f"{avd}-{what.replace(':', '-').replace(' ', '-')}.env"
        local.write_text(env_text(options), encoding="utf-8")
        if self.owner(emu) is None:
            self.result(avd, what, [f"{ENV_FILE} not written: no {self.files}"], "")
            return False
        push = emu.adb_run("push", str(local), f"{self.files}/{ENV_FILE}", timeout=60)
        if push.returncode != 0:
            self.result(avd, what, [f"{ENV_FILE} not written: {(push.stdout + push.stderr).strip()[-200:]}"], "")
            return False
        return self.adopt(emu, avd, what, f"{self.files}/{ENV_FILE}")

    def adopt(self, emu: Emulator, avd: str, what: str, path: str) -> bool:
        """What adb put in the app's own folder made the app's (adopt_command). A failure is WHAT's."""
        done = emu.shell(adopt_command(self.files, path) + " && echo adopted")
        if done.stdout.strip().endswith("adopted"):
            return True
        self.result(avd, what, [f"{path} not made the app's: {(done.stdout + done.stderr).strip()[-200:]}"], "")
        return False

    def first_start(self, emu: Emulator, avd: str) -> None:
        pid = self.start(emu)
        time.sleep(FIRST_WAIT)
        alive = emu.pid(self.package)
        top = emu.top()
        problems, note = [], f"running after {FIRST_WAIT} s ({top or '?'} in front)"
        if alive is not None:
            shown, note_shown = self.shown_after_back(emu, avd, pid)
            problems += shown
            note += f"; {note_shown}"
        log = emu.log()
        judged, pids = self.judge(log, {pid, alive, emu.pid(self.package)})
        problems = self.gone(pid, pids) + judged + problems
        if pid is not None and alive is None:
            problems.append(f"the app is not running {FIRST_WAIT} s after its start")
        self.result(avd, "first start", problems, log, note)
        emu.shell(f"am force-stop {self.package}")

    def shown_after_back(self, emu: Emulator, avd: str, pid: int | None = None) -> tuple[list[str], str]:
        """Back on the folder picker of the first start (its process PID), then the screen SHOWN_WAIT seconds
        later: at least LIT_MIN of it lit, the app still running (xg-xkgl7). The screenshot goes beside the
        log. (problems, note)."""
        closed, problems = self.past_picker(emu, avd, "first start", pid)
        if not closed:
            return ["no folder picker in front of the first start"], "no Back on the picker"
        back = time.time()
        time.sleep(SHOWN_WAIT)
        raw = emu.screen()
        lit = lit_share(raw)
        while (lit is None or lit < LIT_MIN) and time.time() - back < SHOWN_LIMIT and emu.pid(self.package) is not None:
            time.sleep(2)
            raw = emu.screen()
            lit = lit_share(raw)
        took = time.time() - back
        png = png_of(raw)
        shot = self.work / f"{avd}-first-start-back.png"
        if png is not None:
            shot.write_bytes(png)
        if lit is None:
            return problems + [f"no screenshot after Back on the folder picker ({len(raw)} bytes)"], ""
        if emu.pid(self.package) is None:
            problems.append("the app ended after Back on the folder picker")
        if lit < LIT_MIN:
            problems.append(f"the screen is black {took:.0f} s after Back on the folder picker ({lit:.1%} of it "
                            f"lit, at least {LIT_MIN:.0%} wanted; {shot.name}): the game drew nothing")
        return problems, f"{lit:.0%} of the screen lit after Back on the picker"

    def until_window(self, emu: Emulator, pid: int | None, seen: set, timeout: float) -> str:
        """The log once the game's window is open (present.c's line), or the app crashed or ended,
        or the time is up."""
        start, log = time.time(), ""
        while pid is not None and time.time() - start < timeout:
            time.sleep(1)
            seen.add(emu.pid(self.package))
            log = emu.log()
            if "present: window " in log or self.judge(log, seen)[0] or emu.pid(self.package) is None:
                break
        return log

    def load_run(self, emu: Emulator, avd: str, region: str, engine: str) -> None:
        """The region's engine library loaded and the game's window open, without a disc (the game
        then waits on its setup screen, or on its message that there is no Vulkan device), and the
        game still there after a theme change."""
        lib = library(region, engine)
        if not self.options(emu, avd, f"{region}:{engine}", self.env(engine, region)):
            return
        pid = self.start(emu)
        seen: set = {pid}
        _, picker = self.past_picker(emu, avd, f"{region}:{engine}", pid)
        log = self.until_window(emu, pid, seen, LOAD_TIMEOUT)
        theme = []
        if "present: window " in log and emu.pid(self.package) is not None:
            theme = emu.theme_change()
            time.sleep(3)  # a crash or a relaunch after it
        alive = emu.pid(self.package)
        seen.add(alive)
        log = emu.log()
        problems, pids = self.judge(log, seen)
        problems = self.gone(pid, pids) + problems + picker + missing(log, load_wants(lib)) + theme
        if pid is not None and alive is None:
            problems.append("the app ended")
        layer, note = self.validated(avd, f"{region}:{engine}", log, pids)
        self.result(avd, f"{region}:{engine}", problems + layer, log,
                    f"{lib} loaded, the window open" + (", a theme change kept" if emu.sdk >= THEME_SDK else "")
                    + (f"; {note}" if note else ""))
        emu.shell(f"am force-stop {self.package}")

    def disc_path(self, region: str) -> str:
        """Where the region's Disc 1 is in the app's own folder (push_discs): the run's XG_DISC."""
        return f"{self.files}/discs/{region}/{self.discs[region].name}"

    def push_discs(self, emu: Emulator, avd: str) -> bool:
        """Each region's Disc 1 into the app's own folder (files/discs/<region>), made the app's."""
        if self.owner(emu) is None:
            self.result(avd, "discs", [f"the app made no {self.files}"], "")
            return False
        for region, disc in self.discs.items():
            folder = f"{self.files}/discs/{region}"
            emu.shell(f"mkdir -p {folder}")
            push = emu.adb_run("push", str(disc), f"{folder}/{disc.name}", timeout=900)
            if push.returncode != 0:
                self.result(avd, "discs", [f"adb push {disc.name}: {(push.stdout + push.stderr).strip()[-200:]}"], "")
                return False
        return self.adopt(emu, avd, "discs", f"{self.files}/discs")

    def game_run(self, emu: Emulator, avd: str, region: str, engine: str, upscale: str | None = None) -> None:
        """The region's engine plays to XG_QUIT_AT's vblank and quits by itself, a theme change on the way;
        at upscale times the PS1's resolution when given (XG_UPSCALE)."""
        what = f"{region}:{engine}" + (f" {upscale}x" if upscale else "")
        options = self.env(engine, region, XG_DISC=self.disc_path(region), XG_QUIT_AT=str(self.quit_at),
                           **({"XG_UPSCALE": upscale} if upscale else {}))
        if not self.options(emu, avd, what, options):
            return
        pid = self.start(emu)
        start, seen = time.time(), {pid}
        _, picker = self.past_picker(emu, avd, what, pid)
        # A theme change while the game plays (xg-7xkb): it must go on and still quit by itself.
        theme = ["the game's window never opened, so no theme change"]
        if "present: window " in self.until_window(emu, pid, seen, LOAD_TIMEOUT) and emu.pid(self.package):
            theme = emu.theme_change()
        while pid is not None and time.time() - start < RUN_TIMEOUT:
            time.sleep(2)
            now = emu.pid(self.package)
            if now is None:
                break
            seen.add(now)
        running = emu.pid(self.package) is not None
        log = emu.log()
        problems, pids = self.judge(log, seen)
        problems = self.gone(pid, pids) + problems + picker
        problems += game_missing(log, library(region, engine), pids, self.quit_at) + theme
        if running:
            problems.append(f"still running after {RUN_TIMEOUT} s")
        took = time.time() - start
        layer, note = self.validated(avd, what, log, pids)
        self.result(avd, what, problems + layer, log, ("a theme change kept, " if emu.sdk >= THEME_SDK else "")
                    + f"quit at vblank {self.quit_at} after {took:.0f} s" + (f"; {note}" if note else ""))
        emu.shell(f"am force-stop {self.package}")

    def until_quit(self, emu: Emulator, pid: int | None, seen: set, start: float) -> bool:
        """Waits for the game to end (XG_QUIT_AT); whether it is still running after RUN_TIMEOUT."""
        while pid is not None and time.time() - start < RUN_TIMEOUT:
            time.sleep(2)
            now = emu.pid(self.package)
            if now is None:
                break
            seen.add(now)
        return emu.pid(self.package) is not None

    def crash_run(self, emu: Emulator, avd: str, region: str, engine: str) -> bool:
        """The process that logs XG_VK_CRASH_IN_SETUP must then crash in GPU setup without a relaunch."""
        what = f"{region}:{engine} crash in setup"
        options = self.env(engine, region, XG_DISC=self.disc_path(region), XG_QUIT_AT=str(self.quit_at),
                           XG_VK_CRASH_IN_SETUP="1")
        if not self.options(emu, avd, what, options):
            return False
        pid = self.start(emu)
        start, seen = time.time(), {pid}
        _, picker = self.past_picker(emu, avd, what, pid)
        running = self.until_quit(emu, pid, seen, start)
        log = emu.log()
        pids = app_pids(log, self.package) | {p for p in seen if p}
        _, again = game_lines(log, pids)
        ends, late = own_ends(log, pids)
        problems = self.gone(pid, pids) + picker + missing(log, [OPTIONS_READ])
        problems += setup_crash_problems(log, pids) + relaunched(log, pids) + again + ends
        problems += [f"the quit watchdog ended process {p} with status 1" for p in late]
        if running:
            problems.append(f"still running after {RUN_TIMEOUT} s")
        self.result(avd, what, problems, log, "crashed inside the GPU's setup")
        emu.shell(f"am force-stop {self.package}")
        return not problems

    def safe_run(self, emu: Emulator, avd: str, region: str, engine: str, report: bool, line: str,
                 what: str) -> None:
        """A start after the crash in setup: through the crash report when one is owed (Back on it starts
        the game in a new process), then a game run that logs LINE and quits at XG_QUIT_AT's vblank."""
        options = self.env(engine, region, XG_DISC=self.disc_path(region), XG_QUIT_AT=str(self.quit_at))
        if not self.options(emu, avd, what, options):
            return
        self.launch(emu)
        start, problems = time.time(), []
        if report:
            while not is_report(emu.top()) and time.time() - start < START_TIMEOUT:
                time.sleep(0.5)
            if is_report(emu.top()):
                emu.back()
            else:
                problems.append(f"no crash report in front within {START_TIMEOUT} s of the start after the crash")
        pid = None
        while pid is None and time.time() - start < 2 * START_TIMEOUT:
            time.sleep(0.5)
            pid = emu.pid(self.package)
        seen = {pid}
        _, picker = self.past_picker(emu, avd, what, pid, problems)
        running = self.until_quit(emu, pid, seen, start)
        log = emu.log()
        crashed, pids = self.judge(log, seen)
        problems += self.gone(pid, pids) + crashed + picker
        problems += game_missing(log, library(region, engine), pids, self.quit_at)
        problems += missing(log, [(line, f"no line \"{line}\"")])
        if running:
            problems.append(f"still running after {RUN_TIMEOUT} s")
        self.result(avd, what, problems, log, f"{line[len('vulkan: '):]}, quit at vblank {self.quit_at}")
        emu.shell(f"am force-stop {self.package}")

    def safe_start(self, emu: Emulator, avd: str, region: str, engine: str) -> None:
        if self.crash_run(emu, avd, region, engine):
            self.safe_run(emu, avd, region, engine, True, SAFE_START_LINE, f"{region}:{engine} safe start")
            self.safe_run(emu, avd, region, engine, False, SAFE_KEPT_LINE, f"{region}:{engine} safe start kept")

    def page_size(self, emu: Emulator, avd: str) -> bool:
        """The booted system's page size, which must be PAGE_SIZE: another, or no answer, is a failure."""
        done = emu.shell("getconf PAGE_SIZE", timeout=15)
        problems = page_size_problems(done.stdout)
        self.result(avd, "page size", problems, done.stdout + done.stderr, f"{PAGE_SIZE} bytes")
        return not problems

    def state_run(self, emu: Emulator, avd: str, region: str, engine: str, what: str, quit_at: int,
                  **more: str) -> tuple[str, list[str], list[str], str] | None:
        """One start of the state's sequence, at STATE_ADDRESS, to its end: its log, the game's lines, what went
        wrong whatever the start was for (the validation layer's errors with it, under --validation), and the
        layer's note. None when its options were not written (WHAT's failure)."""
        options = self.env(engine, region, XG_DISC=self.disc_path(region), XG_QUIT_AT=str(quit_at),
                           XG_LOAD_ADDRESS=STATE_ADDRESS, **more)
        if not self.options(emu, avd, what, options):
            return None
        pid = self.start(emu)
        start, seen = time.time(), {pid}
        _, picker = self.past_picker(emu, avd, what, pid)
        running = self.until_quit(emu, pid, seen, start)
        log = emu.log()
        emu.shell(f"am force-stop {self.package}")
        crashed, pids = self.judge(log, seen)
        lines, again = game_lines(log, pids)
        problems = self.gone(pid, pids) + crashed + again
        if running:
            problems.append(f"still running after {RUN_TIMEOUT} s")
        problems += address_problems(lines) + picker + missing(log, begin_wants(library(region, engine)))
        layer, note = self.validated(avd, what, log, pids)
        return log, lines, problems + layer, note

    def save_run(self, emu: Emulator, avd: str, region: str, engine: str, path: str) -> int | None:
        """The start that saves the state to path, where nothing may be left of an earlier one: the vblank it
        was saved at, None when the run failed."""
        what = f"{region}:{engine} state save"
        cleared = emu.shell(f"rm -f {path}; test -e {path} || echo gone")
        if cleared.stdout.strip() != "gone":
            self.result(avd, what, [f"an older {path} not removed: {(cleared.stdout + cleared.stderr).strip()[-200:]}"],
                        "")
            return None
        ran = self.state_run(emu, avd, region, engine, what, STATE_SAVE_QUIT, XG_STATE_SAVE=f"{STATE_SAVE_AT}:{path}")
        if ran is None:
            return None
        log, lines, others, note = ran
        vblank, problems = save_problems(lines, path, STATE_SAVE_AT, STATE_SAVE_QUIT)
        problems += others
        self.result(avd, what, problems, log, f"saved at vblank {vblank}, quit at vblank {STATE_SAVE_QUIT}"
                    + (f"; {note}" if note else ""))
        return None if problems else vblank

    def restore_run(self, emu: Emulator, avd: str, region: str, engine: str, path: str, vblank: int) -> None:
        """The start, a new process, that loads the state saved to path at vblank."""
        what = f"{region}:{engine} state restore"
        ran = self.state_run(emu, avd, region, engine, what, STATE_LOAD_QUIT, XG_STATE_LOAD=path)
        if ran is None:
            return
        log, lines, others, note = ran
        self.result(avd, what, restore_problems(lines, path, vblank, STATE_LOAD_QUIT) + others, log,
                    f"loaded at vblank {vblank}, quit at vblank {STATE_LOAD_QUIT}" + (f"; {note}" if note else ""))

    def state_restore(self, emu: Emulator, avd: str, region: str, engine: str) -> None:
        if not self.page_size(emu, avd):
            return
        path = f"{self.files}/{STATE_FILE}"
        vblank = self.save_run(emu, avd, region, engine, path)
        if vblank is not None:
            self.restore_run(emu, avd, region, engine, path, vblank)

    def on(self, avd: str, mode: str, restore: bool = False) -> None:
        """The AVD's runs; restore: --state-restore's sequence after the game runs."""
        say(f"{avd}: booting")
        self.emulator = Emulator(avd, self.work)
        with self.emulator as emu:
            release = emu.shell("getprop ro.build.version.release").stdout.strip()
            say(f"{avd}: Android {release} (API {emu.sdk}), {emu.serial}, {mode} runs")
            emu.adb_run("uninstall", self.package, timeout=120)
            inst = emu.adb_run("install", "--no-incremental", str(self.apk), timeout=600)
            if "Success" not in inst.stdout:
                self.result(avd, "install", [(inst.stdout + inst.stderr).strip()[-300:]], "")
                return
            emu.make_theme_overlay()
            emu.layer_off()  # none left by an earlier check that was stopped before it took it off
            try:
                if self.layer is not None:
                    emu.layer_on(self.package, layer_library(self.layer, emu.abi(), self.work / "layer"))
                    say(f"{avd}: the validation layer injected into {self.package}, with "
                        + ", ".join(f"{k}={v}" for k, v in LAYER_SETTINGS.items()))
                self.first_start(emu, avd)
                if self.runs and self.ensure_files(emu, avd):
                    if mode == "load":
                        for region, engine in self.runs:
                            self.load_run(emu, avd, region, engine)
                    elif self.push_discs(emu, avd):
                        for region, engine in self.runs:
                            self.game_run(emu, avd, region, engine)
                        if self.layer is not None:
                            self.game_run(emu, avd, *self.runs[0], upscale=UPSCALE)
                        if restore:  # before the safe start's crash, after which every start is a safe one
                            self.state_restore(emu, avd, *self.runs[0])
                        if self.safe:
                            self.safe_start(emu, avd, *self.runs[0])
            except PickerStuck:  # that start has failed (past_picker), so the check has too
                say(f"{avd}: its remaining runs were not started, because the folder picker could not be closed")
            finally:
                emu.layer_off()
            emu.adb_run("uninstall", self.package, timeout=120)


def parse_avd(text: str) -> tuple[str, str, str]:
    """NAME, NAME=SYSTEM_IMAGE or NAME=SYSTEM_IMAGE=MODE (load or game; default game)."""
    name, image, mode = (text.split("=", 2) + ["", ""])[:3]
    mode = mode or "game"
    if not name or mode not in MODES:
        raise SetupError(f"--avd {text}: NAME[=SYSTEM_IMAGE[=load|game]]")
    return name, image, mode


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--apk", required=True, type=Path, help="the x86_64 APK")
    ap.add_argument("--twin", type=Path, help="the arm64-v8a APK: its Java and manifest must be the x86_64 APK's")
    ap.add_argument("--disc", action="append", default=[], metavar="REGION=IMAGE",
                    help="a region's Disc 1 image (.bin), us or jp")
    ap.add_argument("--avd", action="append", default=[], metavar="NAME=SYSTEM_IMAGE[=load|game]",
                    help="an AVD, the system image it is made from when missing, and its runs (default: "
                         + ", ".join(f"{n}={i}={m}" for n, i, m in DEFAULT_AVDS) + ")")
    ap.add_argument("--runs", help="region:engine pairs, comma separated (default: every engine the APK carries "
                                   "for every region given a disc; 'none' for the first start only)")
    ap.add_argument("--quit-at", type=int, default=300, help="the vblank each game run quits at (XG_QUIT_AT)")
    ap.add_argument("--validation", action="store_true",
                    help="run the game under the Khronos validation layer (tools/deps.json " + LAYER_PIN + "): "
                         "fail on its errors and synchronisation hazards; one more game run at 4x")
    ap.add_argument("--work", type=Path, default=ROOT / "build" / "android" / "start-check")
    ap.add_argument("--safe-start", action="store_true",
                    help="on game AVDs, the first run's crash in GPU setup, then its safe starts (a test build)")
    ap.add_argument("--state-restore", action="store_true",
                    help="on game AVDs of a 16 KB page image, the system's page size, then a state saved by one start "
                         "of the first run and restored by the next")
    ap.add_argument("--end-with-parent", type=int, metavar="PID",
                    help="end, the emulator stopped, when the process PID that started the check ends ($$ in a shell)")
    a = ap.parse_args()
    check = None
    try:
        ENDING.install()
        if a.end_with_parent is not None:
            end_with_parent(a.end_with_parent)
        if not a.apk.is_file():
            raise SetupError(f"no APK {a.apk}")
        if a.twin is not None:
            if not a.twin.is_file():
                raise SetupError(f"no APK {a.twin}")
            diffs = twin_differences(a.apk, a.twin)
            if diffs:
                say(f"FAIL {a.twin.name}: {', '.join(diffs)} not the same as in {a.apk.name}: the start of "
                    f"the x86_64 APK does not cover it")
                return 1
            say(f"pass {a.twin.name}: {', '.join(TWIN_ENTRIES)} the same as {a.apk.name}'s")
        discs: dict[str, Path] = {}
        for item in a.disc:
            region, _, image = item.partition("=")
            if region not in ("us", "jp") or not image:
                raise SetupError(f"--disc {item}: REGION=IMAGE, us or jp")
            if not Path(image).is_file():
                raise SetupError(f"--disc {item}: no such file")
            discs[region] = Path(image).resolve()
        libs = carried(a.apk)
        if a.runs is None:
            runs = [(r, e) for r in discs for e in ENGINES if library(r, e) in libs]
        elif a.runs == "none":
            runs = []
        else:
            runs = []
            for pair in a.runs.split(","):
                region, _, engine = pair.strip().partition(":")
                if region not in discs or engine not in ENGINES:
                    raise SetupError(f"--runs {pair}: REGION:ENGINE with a --disc for the region, engine "
                                     f"original or enhanced")
                if library(region, engine) not in libs:
                    raise SetupError(f"--runs {pair}: {a.apk.name} has no {library(region, engine)}")
                runs.append((region, engine))
        discs = {r: d for r, d in discs.items() if any(r == region for region, _ in runs)}
        avds = [parse_avd(x) for x in a.avd] or list(DEFAULT_AVDS)
        restoring = [name for name, image, mode in avds if a.state_restore and restores_state(image, mode)]
        if a.state_restore and not (restoring and runs):
            raise SetupError(f"--state-restore: "
                             + (f"no game AVD of a 16 KB page image among {', '.join(n for n, _, _ in avds)} (one is "
                                f"NAME=SYSTEM_IMAGE with {PS16K} in the image's name)" if not restoring
                                else "no run to save a state in (a --disc, and --runs not none)"))
        layer = layer_zip() if a.validation else None
        a.work.mkdir(parents=True, exist_ok=True)
        check = Check(a.apk.resolve(), discs, runs, a.quit_at, a.work.resolve(), safe=a.safe_start, layer=layer)
        say(f"{a.apk.name} ({check.package}): first start, then "
            f"{', '.join(f'{r}:{e}' for r, e in runs) or 'no runs'}, on "
            f"{', '.join(f'{n} ({m})' for n, _, m in avds)}"
            + (f"; under the validation layer ({layer.name}), and {runs[0][0]}:{runs[0][1]} at {UPSCALE}x "
               f"on a game AVD" if layer is not None and runs else "")
            + (f"; a state of {runs[0][0]}:{runs[0][1]} saved and restored on {', '.join(restoring)}"
               if restoring else ""))
        for name, image, _ in avds:
            if image:
                ensure_avd(name, image)
            elif not (avd_home() / f"{name}.ini").is_file():
                raise SetupError(f"no AVD {name} (give it as NAME=SYSTEM_IMAGE to make it)")
        for name, _, mode in avds:
            check.on(name, mode, restore=name in restoring)
    except SetupError as exc:
        say(f"cannot run: {exc}")
        return 2
    except Ended as exc:
        # Stopped by the unwinding already, unless the signal came as Emulator.stop was called or while it ran.
        if check is not None and check.emulator is not None:
            check.emulator.stop()
        with contextlib.suppress(OSError):  # who read this may have ended too
            say(f"ended by {signal.Signals(exc.signum).name}")
        return exc.code
    finally:
        ENDING.restore()
    check.validation_summary()
    if check.failed:
        say(f"{len(check.failed)} failed: {', '.join(check.failed)}")
        return 1
    say("every start passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
