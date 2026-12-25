#!/usr/bin/env python3
"""Unit tests of tools/android_start_check.py's judgement (no emulator): what in a logcat says the app
crashed, which processes are the app's, what a game run must have logged, and the twin APK check; and of how
the check ends when it is told to (Stopped: real processes, with scripts for adb and the emulator)."""
from __future__ import annotations

import errno
import os
import re
import shlex
import signal
import struct
import subprocess
import sys
import tempfile
import time
import types
import unittest
import zipfile
from contextlib import contextmanager
from pathlib import Path
from unittest import mock

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
import android_start_check as check

PKG = "io.github.etheraura.xgport"
FILES = f"/storage/emulated/0/Android/data/{PKG}/files"
PICKER = "com.google.android.documentsui/com.android.documentsui.picker.PickActivity"
APP = f"{PKG}/{PKG}.XgActivity"


def line(pid: int, tag: str, msg: str, level: str = "I", tid: int | None = None, at: str = "16:13:28.529") -> str:
    return f"11-25 {at} {pid:5d} {tid or pid:5d} {level} {tag}: {msg}"


START = line(517, "ActivityManager", f"Start proc 3564:{PKG}/u0a174 for next-top-activity {{{PKG}/{PKG}.XgActivity}}")
ONCREATE_CRASH = "\n".join([
    START,
    line(3564, "AndroidRuntime", "FATAL EXCEPTION: SDLActivity", "E"),
    line(3564, "AndroidRuntime", f"Process: {PKG}, PID: 3564", "E"),
    line(3564, "AndroidRuntime", "java.lang.SecurityException: Need to declare "
                                 "android.permission.REQUEST_INSTALL_PACKAGES to call this api", "E"),
])


class Judgement(unittest.TestCase):
    def test_oncreate_crash(self):
        self.assertEqual(check.app_pids(ONCREATE_CRASH, PKG), {3564})
        found = check.crashes(ONCREATE_CRASH, PKG, {3564})
        self.assertEqual(len(found), 2)
        self.assertIn("FATAL EXCEPTION", found[0])

    def test_named_without_pid(self):
        # The process died before it was seen and its Start proc line is gone: the name still counts.
        log = line(3564, "AndroidRuntime", f"Process: {PKG}, PID: 3564", "E")
        self.assertEqual(len(check.crashes(log, PKG, set())), 1)

    def test_other_package_with_the_same_prefix(self):
        log = "\n".join([
            line(517, "ActivityManager", f"Start proc 4000:{PKG}.dev/u0a175 for activity"),
            line(4000, "AndroidRuntime", "FATAL EXCEPTION: main", "E"),
            line(4000, "AndroidRuntime", f"Process: {PKG}.dev, PID: 4000", "E"),
            line(4100, "DEBUG", f">>> {PKG}.dev <<<", "F"),
            line(517, "ActivityManager", f"ANR in {PKG}.dev", "E"),
        ])
        self.assertEqual(check.app_pids(log, PKG), set())
        self.assertEqual(check.crashes(log, PKG, set()), [])

    def test_restart_process(self):
        log = "\n".join([
            line(517, "ActivityManager", f"Start proc 4200:{PKG}:restart/u0a174 for activity"),
            line(4200, "AndroidRuntime", f"Process: {PKG}:restart, PID: 4200", "E"),
        ])
        self.assertEqual(check.app_pids(log, PKG), {4200})
        self.assertEqual(len(check.crashes(log, PKG, {4200})), 1)

    def test_fatal_signal_only_in_ours(self):
        theirs = line(999, "libc", "Fatal signal 11 (SIGSEGV), code 1 in tid 999 (RenderThread)", "F")
        ours = line(3564, "libc", "Fatal signal 6 (SIGABRT), code -1 in tid 3600 (xenogears)", "F", 3600)
        self.assertEqual(check.crashes(theirs, PKG, {3564}), [])
        self.assertEqual(len(check.crashes(ours, PKG, {3564})), 1)
        dump = line(3700, "DEBUG", f">>> {PKG} <<<", "F")
        self.assertEqual(len(check.crashes(dump, PKG, set())), 1)

    def test_anr(self):
        log = line(517, "ActivityManager", f"ANR in {PKG} ({PKG}/.XgActivity)", "E")
        self.assertEqual(len(check.crashes(log, PKG, set())), 1)

    def test_own_ends(self):
        def ends(status, at, quit_at="16:13:28.529", pid=3564, quits=True):
            log = [line(3564, "xenogears", "xenogears: quit", at=quit_at)] if quits else []
            return check.own_ends("\n".join([*log, line(306, "Zygote", f"Process {pid} exited cleanly ({status})", at=at)]),
                                  {3564})
        self.assertEqual(ends(0, "16:13:29.000"), ([], []))
        self.assertEqual(ends(0, "16:13:31.700"), ([], []))
        # The quit's watchdog: status 1, 3 s after the quit, over midnight too.
        self.assertEqual(ends(1, "16:13:31.660"), ([], [3564]))
        self.assertEqual(ends(1, "00:00:01.100", "23:59:58.000"), ([], [3564]))
        # Any other status, one soon after the quit, and one without a quit are the app's failures.
        for bad in (ends(1, "16:13:29.500"), ends(3, "16:13:31.660"), ends(1, "16:13:31.660", quits=False)):
            self.assertEqual((len(bad[0]), bad[1]), (1, []))
        self.assertEqual(ends(1, "16:13:31.660", pid=999), ([], []))  # another app's

    def test_game_run_lines(self):
        lib = check.library("jp", "enhanced")
        self.assertEqual(lib, "libxenogears-enhanced-jp.so")
        self.assertEqual(check.library("us", "original"), "libxenogears-us.so")
        ok = "\n".join([
            line(3564, "xenogears", "loader: XG_DISC set"),
            line(3564, "xenogears", f"loader: options from {FILES}/xenogears.env"),
            line(3564, "xenogears", f"loader: {lib} at 0x5801000000"),
            line(3564, "xenogears", "xenogears: entering kernelMain"),
            line(3564, "xenogears", SAVE_END),
            line(3564, "xenogears", "xenogears: quit"),
        ])
        self.assertEqual(check.game_missing(ok, lib, {3564}, 300), [])
        self.assertEqual(len(check.game_missing(ok, "libxenogears-us.so", {3564}, 300)), 1)
        no_end = "no clean end at vblank 300 (XG_QUIT_AT)"
        for other in (END_301, FALLBACK_END):
            with self.subTest(other=other):
                log = ok.replace(SAVE_END, other)
                self.assertEqual(check.game_missing(log, lib, {3564}, 300), [f'{no_end}: "{other}"'])
        # Measured with the SDL template's configChanges on Android 16: a theme change destroyed the
        # activity, SDL's quit ended the game right after kernelMain, with the same "xenogears: quit".
        destroyed = "\n".join(l for l in ok.splitlines() if "quit at:" not in l)
        for pid, tag in ((999, "xenogears"), (3564, "SDL")):
            with self.subTest(pid=pid, tag=tag):
                log = destroyed + "\n" + line(pid, tag, SAVE_END)
                self.assertEqual(check.game_missing(log, lib, {3564}, 300), [no_end])
        self.assertEqual(check.game_missing(destroyed, lib, {3564}, 300), [no_end])
        # Lines the parser cannot read (logcat's own headers) count for nothing.
        self.assertEqual(len(check.game_missing("--------- beginning of main\nxenogears: quit", lib, {3564}, 300)), 4)
        # Without xenogears.env (not pushed, or not the app's to read) the game would start with no disc.
        unread = "\n".join(l for l in ok.splitlines() if "options from" not in l)
        self.assertEqual(check.game_missing(unread, lib, {3564}, 300), [check.OPTIONS_READ[1]])

    def test_relaunch(self):
        # Measured on the Android 13 image: a resource overlay change right after boot made the
        # activity again, and SDL ended the game ("activity finished" in the same process).
        log = "\n".join([
            START,
            line(512, "ActivityTaskManager", "Config changes=80000000 {1.0 310mcc260mnc [en_US]}"),
            line(3564, "SDL", "onDestroy()", "V"),
            line(3564, "SDL", "onCreate()", "V"),
            line(3564, "SDL", "activity finished", "V"),
        ])
        found = check.relaunched(log, check.app_pids(log, PKG))
        self.assertEqual(len(found), 1)
        self.assertIn("configuration change", found[0])
        self.assertEqual(check.relaunched(log, {9999}), [])
        self.assertEqual(check.crashes(log, PKG, {3564}), [])

    def test_load_run_lines(self):
        lib = check.library("us", "enhanced")
        ok = "\n".join([
            line(3564, "xenogears", f"loader: options from {FILES}/xenogears.env"),
            line(3564, "xenogears", f"loader: {lib} at 0x200001000000"),
            line(3564, "xenogears", "present: window 960x720 (2264x943 pixels, android), fullscreen"),
            line(3564, "xenogears", "vulkan: no usable device (needs Vulkan 1.3, R16_UINT storage images)"),
        ])
        self.assertEqual(check.missing(ok, check.load_wants(lib)), [])
        self.assertEqual(check.missing("\n".join(ok.splitlines()[:2]), check.load_wants(lib)),
                         ["the game did not open its window"])

    def test_assets_sequence(self):
        line_ = ("  mGlobalConfiguration={1.0 310mcc260mnc [en_US] ldltr sw411dp w914dp h411dp 420dpi nrml "
                 "long port finger -keyb/v/h -nav/h winConfig={ mBounds=Rect(0, 0 - 1080, 2400)} as.3 s.22}")
        self.assertEqual(check.assets_seq(line_), 3)
        self.assertIsNone(check.assets_seq("mGlobalConfiguration={1.0 ?mcc?mnc}"))

    def test_avd_argument(self):
        image = "system-images;android-33;google_apis;x86_64"
        self.assertEqual(check.parse_avd(f"a13={image}=load"), ("a13", image, "load"))
        self.assertEqual(check.parse_avd(f"a16={image}"), ("a16", image, "game"))
        self.assertEqual(check.parse_avd("old"), ("old", "", "game"))
        with self.assertRaises(check.SetupError):
            check.parse_avd(f"a13={image}=fast")

    def test_minimum_avd(self):
        """The first default AVD runs the app's minimum: Gradle's minSdk, the native libraries' API level."""
        gradle = (check.ROOT / "port/android/app/build.gradle").read_text(encoding="utf-8")
        script = (check.ROOT / "tools/build_android.sh").read_text(encoding="utf-8")
        min_sdk = int(re.search(r"^\s*minSdk = (\d+)", gradle, re.M).group(1))
        self.assertEqual(int(re.search(r"^API=(\d+)", script, re.M).group(1)), min_sdk)
        name, image, _ = check.DEFAULT_AVDS[0]
        self.assertEqual(int(re.search(r";android-(\d+);", image).group(1)), min_sdk, name)

    def test_twin(self):
        with tempfile.TemporaryDirectory() as tmp:
            def apk(name, dex, extra=b""):
                path = Path(tmp) / name
                with zipfile.ZipFile(path, "w") as z:
                    z.writestr("classes.dex", dex)
                    z.writestr("AndroidManifest.xml", b"manifest")
                    z.writestr("resources.arsc", b"arsc")
                    z.writestr("lib/x86_64/libxenogears-us.so", extra)
                return path
            a, b = apk("a.apk", b"dex", b"x86"), apk("b.apk", b"dex", b"arm")
            self.assertEqual(check.twin_differences(a, b), [])
            self.assertEqual(check.carried(a), {"libxenogears-us.so"})
            c = apk("c.apk", b"other dex")
            self.assertEqual(check.twin_differences(a, c), ["classes.dex"])


class Device:
    """A device whose activity in front follows a script of (seconds, component) from its start, on a
    clock that only sleep moves; each Back press is recorded with the component it went to."""

    def __init__(self, script, after_back=None):
        self.now, self.script, self.after_back, self.presses = 0.0, script, after_back, []

    def clock(self) -> float:
        return self.now

    def sleep(self, seconds: float) -> None:
        self.now += seconds

    def top(self) -> str | None:
        shown = None
        for at, component in self.script:
            if self.now >= at:
                shown = component
        return shown

    def back(self) -> None:
        self.presses.append(self.top())
        if self.after_back:
            self.script = self.script + [(self.now + delay, component)
                                         for delay, component in self.after_back(len(self.presses))]

    def close(self, **kw):
        return check.close_picker(self.top, self.back, PKG, sleep=self.sleep, clock=self.clock, **kw)


class Setup(unittest.TestCase):
    """The app set up over adb as a release build allows: xenogears.env, no extras, the picker closed."""

    def test_env_text(self):
        text = check.env_text({"XG_SETTINGS": "none", "XG_DISC": f"{FILES}/discs/us/Xenogears (USA) (Disc 1).bin",
                               "XG_QUIT_AT": 300})
        self.assertEqual(text, f"XG_SETTINGS=none\nXG_DISC={FILES}/discs/us/Xenogears (USA) (Disc 1).bin\n"
                               "XG_QUIT_AT=300\n")
        self.assertEqual(check.env_text({}), "")
        # What the loader refuses (xgloader.c optionKey, readEnvFile) is refused here, before a run.
        for bad in ({"XG_ANDROID_FILES": "/x"}, {"SDL_AUDIO_DRIVER": "dummy"}, {"xg_disc": "/x"}, {"XG_": "1"},
                    {"XG_PAD_SCRIPT": "a\nXG_ANDROID_BIOS_ASK=1"}, {"XG_DISC": "a\r"},
                    {"XG_" + "K" * 125: "1"}, {"XG_DISC": "/" * 2040}):
            with self.assertRaises(ValueError, msg=bad):
                check.env_text(bad)
        self.assertEqual(len(check.env_text({"XG_DISC": "/" * 2038})), 2047)  # 2046 and the newline

    def test_run_options_and_start(self):
        c = object.__new__(check.Check)
        c.package, c.activity, c.files = PKG, f"{PKG}.XgActivity", f"/sdcard/Android/data/{PKG}/files"
        c.discs = {"jp": Path("/discs/Xenogears (Japan) (Disc 1).bin")}
        self.assertEqual(c.start_command(), f"am start -n {PKG}/{PKG}.XgActivity")
        options = c.env("enhanced", "jp", XG_DISC=c.disc_path("jp"), XG_QUIT_AT="300")
        self.assertEqual(options, {"XG_SETTINGS": "none", "XG_BIOS": "none", "XG_UPDATE_CHECK": "off",
                                   "XG_ENGINE": "enhanced", "XG_REGION": "jp",
                                   "XG_DISC": f"{c.files}/discs/jp/Xenogears (Japan) (Disc 1).bin",
                                   "XG_QUIT_AT": "300"})
        check.env_text(options)

    def test_adopt_command(self):
        folder = f"/sdcard/Android/data/{PKG}/files"
        self.assertEqual(check.adopt_command(folder, f"{folder}/xenogears.env", f"{folder}/discs"),
                         f"chown -R $(stat -c %u:%g {folder}) {folder}/xenogears.env {folder}/discs && "
                         f"chcon -R $(stat -c %C {folder}) {folder}/xenogears.env {folder}/discs")
        self.assertIn("'/x y/disc 1.bin'", check.adopt_command("/x y", "/x y/disc 1.bin"))

    def test_top_activity(self):
        a13 = f"  topResumedActivity=ActivityRecord{{9c1f2a7 u0 {PICKER} t12}}\n"
        a16 = f"    topResumedActivity=ActivityRecord{{186235142 u0 {PKG}/.XgActivity t7}}"
        self.assertEqual(check.top_activity(a13), PICKER)
        self.assertEqual(check.top_activity(a16), f"{PKG}/.XgActivity")
        # Android 11 prints no topResumedActivity (measured on its image).
        a11 = (f"    mResumedActivity: ActivityRecord{{12b0636 u0 {PICKER} t19}}\n"
               f"  ResumedActivity: ActivityRecord{{12b0636 u0 {PICKER} t19}}\n")
        self.assertEqual(check.top_activity(a11), PICKER)
        self.assertEqual(check.top_activity(f"    mResumedActivity: ActivityRecord{{1 u0 {APP} t3}}\n" + a16), f"{PKG}/.XgActivity")
        self.assertIsNone(check.top_activity(""))
        self.assertIsNone(check.top_activity("  topResumedActivity=null"))
        self.assertTrue(check.is_picker(PICKER))
        self.assertTrue(check.is_picker("com.android.documentsui/.picker.PickActivity"))
        self.assertFalse(check.is_picker(APP))
        self.assertFalse(check.is_picker(None))
        # The crash report a start after a crash shows first (--safe-start), in a test build's package too.
        self.assertTrue(check.is_report(f"{PKG}/io.github.etheraura.xgport.CrashReportActivity"))
        self.assertTrue(check.is_report(f"{PKG}.safestart/io.github.etheraura.xgport.CrashReportActivity"))
        self.assertFalse(check.is_report(f"{PKG}/.XgActivity"))
        self.assertFalse(check.is_report(None))

    def test_picker_closed(self):
        dev = Device([(0, None), (1, APP), (3, PICKER)], after_back=lambda n: [(0.2, None), (1.0, APP)])
        self.assertEqual(dev.close(), (True, []))
        self.assertEqual(dev.presses, [PICKER])

    def test_back_only_on_the_picker(self):
        # The app in front the whole time (a folder already chosen): nothing pressed, nothing wrong.
        dev = Device([(0, APP)])
        self.assertEqual(dev.close(timeout=30), (False, []))
        self.assertEqual(dev.presses, [])
        self.assertGreaterEqual(dev.now, 30)

    def test_back_went_up_a_folder(self):
        # The first Back leaves the picker in front (a folder up); a second, GONE seconds later, closes it.
        dev = Device([(0, PICKER)], after_back=lambda n: [] if n == 1 else [(0.5, APP)])
        self.assertEqual(dev.close(gone=10), (True, []))
        self.assertEqual(dev.presses, [PICKER, PICKER])
        self.assertGreaterEqual(dev.now, 10)

    def test_picker_stays(self):
        dev = Device([(0, PICKER)])
        closed, problems = dev.close(presses=4)
        self.assertFalse(closed)
        self.assertEqual(len(dev.presses), 4)
        self.assertIn("still in front after Back 4 times", problems[0])

    def test_app_gone_behind_the_picker(self):
        launcher = "com.google.android.apps.nexuslauncher/.NexusLauncherActivity"
        dev = Device([(0, PICKER)], after_back=lambda n: [(0.5, launcher)])
        closed, problems = dev.close()
        self.assertTrue(closed)
        self.assertEqual(problems, [f"after Back on the folder picker, {launcher} is in front, not the app"])
        self.assertEqual(len(dev.presses), 1)

    def test_other_package_with_the_same_prefix_is_not_the_app(self):
        dev = Device([(0, PICKER)], after_back=lambda n: [(0.5, f"{PKG}.dev/{PKG}.XgActivity")])
        closed, problems = dev.close()
        self.assertTrue(closed)
        self.assertEqual(len(problems), 1)


# The layer's own lines, as logcat printed them on the Android 16 image (1.4.363.1, sync validation and best
# practices on): its status at vkCreateInstance, an info, a performance warning and a warning. The game's log
# carries a copy of each under its own tag (its standard output), which does not count twice.
GAME, LAYER_THREAD = 5360, 5398
ACTIVE = "\n".join([
    START.replace("3564", str(GAME)),
    line(GAME, "xenogears", "Validation Information: [ CURRENT-VALIDATION-ENABLED ] | MessageID = 0xfd7b2292", tid=5392),
    line(GAME, "VALIDATION", "Validation Information: [ CURRENT-VALIDATION-ENABLED ] | MessageID = 0xfd7b2292",
         tid=LAYER_THREAD),
    *(line(GAME, "VALIDATION", text, tid=LAYER_THREAD) for text in (
        "vkCreateInstance(): Current Validation Enabled:", "  - Core Checks", "  - Synchronization",
        "  - Stateless Parameter", "  - Object lifetime", "  - Thread Safety", "  - Handle Wrapping",
        "  - Best Practices", "", "Objects: 1", "    [0] VkInstance 0x7244cec52f30")),
    line(GAME, "VALIDATION", "Validation Information: [ WARNING-cache-file-error ] | MessageID = 0xb8515d13",
         tid=LAYER_THREAD),
    line(GAME, "VALIDATION", "vkCreateDevice(): Cannot open shader validation cache at "
                             "/tmp/shader_validation_cache-10223.bin for reading (it may not exist yet)", tid=LAYER_THREAD),
    line(GAME, "VALIDATION", "Validation Performance Warning: [ BestPractices-vkBindBufferMemory-small-dedicated-"
                             "allocation ] | MessageID = 0x10b59d4b", tid=LAYER_THREAD),
    line(GAME, "VALIDATION", "vkBindBufferMemory(): Trying to bind VkBuffer 0xc000000000c to a memory block which "
                             "is fully consumed by the buffer.", tid=LAYER_THREAD),
    line(GAME, "VALIDATION", "Validation Warning: [ BestPractices-Error-Result ] | MessageID = 0x53c1342f",
         tid=LAYER_THREAD),
    line(GAME, "VALIDATION", "vkGetPhysicalDeviceSurfaceCapabilitiesKHR(): Returned error VK_ERROR_SURFACE_LOST_KHR.",
         tid=LAYER_THREAD),
    line(GAME, "VALIDATION", "Objects: 1", tid=LAYER_THREAD),
    line(GAME, "VALIDATION", "    [0] VkPhysicalDevice 0x7244dec7e650", tid=LAYER_THREAD),
])
HAZARD = [
    "Validation Error: [ SYNC-HAZARD-WRITE-AFTER-READ ] | MessageID = 0x376bc9df",
    "vkCmdCopyBufferToImage(): WRITE_AFTER_READ hazard detected. vkCmdCopyBufferToImage writes to VkImage 0x1c5, "
    "which was previously read by vkCmdDraw.",
    "Objects: 2",
    "    [0] VkCommandBuffer 0x7244decbeb60",
    "    [1] VkImage 0x1c500000001c5",
]
ERROR = [
    "Validation Error: [ VUID-vkCmdDraw-None-08600 ] | MessageID = 0x4768cf39",
    "vkCmdDraw(): The VkPipeline 0x2a statically uses descriptor set 0, but it is not bound.",
    "The Vulkan spec states: For each set n that is statically used by a bound shader, a descriptor set must "
    "have been bound to n at the same pipeline bind point",
    "Objects: 1",
    "    [0] VkCommandBuffer 0x7244decbeb60",
]


def layer_lines(texts, pid=GAME, tid=LAYER_THREAD) -> str:
    return "\n".join(line(pid, "VALIDATION", text, tid=tid) for text in texts)


def screencap(width: int, height: int, pixels: list[bytes], header: int = 16) -> bytes:
    """A raw screencap: width, height, format 1 (RGBA_8888) and, with header 16, a colour space."""
    head = width.to_bytes(4, "little") + height.to_bytes(4, "little") + (1).to_bytes(4, "little")
    return head + (b"\0" * 4 if header == 16 else b"") + b"".join(pixels)


class Screen(unittest.TestCase):
    """The first start's screenshot after Back on the folder picker (xg-xkgl7)."""
    BLACK, DIM, LIT = b"\0\0\0\xff", b"\x10\x10\x10\xff", b"\0\0\x40\xff"

    def test_black(self):
        self.assertEqual(check.lit_share(screencap(4, 2, [self.BLACK] * 8)), 0.0)

    def test_share(self):
        # A channel above LIT_LEVEL lights a pixel; dim grey at the level does not, nor alpha alone.
        shot = screencap(4, 2, [self.LIT, self.DIM, b"\0\0\0\xff", b"\x11\0\0\0"] * 2)
        self.assertEqual(check.lit_share(shot), 0.5)

    def test_header_before_android_9(self):
        self.assertEqual(check.lit_share(screencap(2, 2, [self.LIT, self.BLACK] * 2, header=12)), 0.5)

    def test_not_a_screenshot(self):
        self.assertIsNone(check.lit_share(b""))
        self.assertIsNone(check.lit_share(screencap(4, 2, [self.LIT] * 6)))  # 8 bytes short of 4x2
        self.assertIsNone(check.png_of(b"error: no display"))

    def test_png(self):
        import zlib
        png = check.png_of(screencap(2, 2, [b"\x01\x02\x03\xff", b"\x04\x05\x06\xff"] * 2))
        self.assertTrue(png.startswith(b"\x89PNG\r\n\x1a\n"))
        self.assertEqual(png[16:24], (2).to_bytes(4, "big") * 2)
        start = png.index(b"IDAT") + 4
        size = int.from_bytes(png[start - 8:start - 4], "big")
        self.assertEqual(zlib.decompress(png[start:start + size]), b"\0\x01\x02\x03\x04\x05\x06" * 2)


class FirstPicture(unittest.TestCase):
    """The first start's screen after Back on the folder picker (Check.shown_after_back)."""

    def shown(self, lit_from: float, ends_at: float = 1e9) -> tuple[list[str], str, float]:
        clock, black, bright = Clock(), 4 * b"\x00", 4 * b"\xff"

        class Emu:
            top = back = None

            def screen(self):
                body = bright if clock.now >= lit_from else black
                return struct.pack("<4I", 10, 10, 1, 0) + 100 * body

            def pid(self, package):
                return 3564 if clock.now < ends_at else None

        with tempfile.TemporaryDirectory() as tmp, mock.patch.object(check, "time", clock), \
                mock.patch.object(check, "close_picker", lambda *args, **kw: (True, [])):
            c = object.__new__(check.Check)
            c.package, c.work = PKG, Path(tmp)
            problems, note = c.shown_after_back(Emu(), "xg-check-a13")
            self.assertTrue((Path(tmp) / "xg-check-a13-first-start-back.png").is_file())
        return problems, note, clock.now

    def test_lit_at_once(self):
        problems, note, took = self.shown(0)
        self.assertEqual((problems, took), ([], check.SHOWN_WAIT))
        self.assertIn("100% of the screen lit", note)

    def test_lit_late(self):
        problems, _, took = self.shown(16)
        self.assertEqual(problems, [])
        self.assertLess(took, 20)

    def test_never_lit(self):
        problems, _, took = self.shown(1e9)
        self.assertEqual(len(problems), 1)
        self.assertIn("the game drew nothing", problems[0])
        self.assertLessEqual(took, check.SHOWN_LIMIT + 2)

    def test_ended_while_black(self):
        problems, _, took = self.shown(1e9, ends_at=9)
        self.assertEqual(problems[0], "the app ended after Back on the folder picker")
        self.assertLess(took, 12)


class Start(unittest.TestCase):
    """Check.start: straight into the game, or through the crash report a late quit before it left."""

    def begun(self, before: str) -> tuple[int | None, list[str]]:
        clock, did = Clock(), []
        report = "exited cleanly (1)" in before

        class Emu:
            def log(self):
                return "" if "logcat" in did else before

            def shell(self, command, timeout=60):
                did.append(command.split()[1])

            def adb_run(self, *args, timeout=120):
                did.append(args[0])
                return subprocess.CompletedProcess(args, 0, "", "")

            def top(self):
                shown = report and "back" not in did and clock.now >= 1
                return f"{PKG}/{PKG}{check.REPORT_ACTIVITY}" if shown else f"{PKG}/{PKG}.XgActivity"

            def back(self):
                did.append("back")

            def pid(self, package):
                return 5489 if not report or "back" in did else 5469

        c = object.__new__(check.Check)
        c.package, c.activity = PKG, f"{PKG}.XgActivity"
        with mock.patch.object(check, "time", clock), mock.patch.object(check, "say", lambda text: None):
            return c.start(Emu()), did

    def test_straight(self):
        for before in ("", START + "\n" + line(3564, "xenogears", "xenogears: quit") + "\n"
                       + line(306, "Zygote", "Process 3564 exited cleanly (0)")):
            self.assertEqual(self.begun(before), (5489, ["force-stop", "logcat", "start"]))

    def test_after_a_late_quit(self):
        before = "\n".join([START, line(3564, "xenogears", "xenogears: quit"),
                            line(306, "Zygote", "Process 3564 exited cleanly (1)", at="16:13:31.660")])
        self.assertEqual(self.begun(before), (5489, ["force-stop", "logcat", "start", "back"]))


class Validation(unittest.TestCase):
    """What the validation layer said in a run, and what of it fails the run."""

    def test_a_clean_run(self):
        pids = check.app_pids(ACTIVE, PKG)
        messages = check.validation_messages(ACTIVE, pids)
        self.assertEqual([(m.severity, m.id) for m in messages],
                         [("info", "CURRENT-VALIDATION-ENABLED"), ("info", "WARNING-cache-file-error"),
                          ("performance", "BestPractices-vkBindBufferMemory-small-dedicated-allocation"),
                          ("warning", "BestPractices-Error-Result")])
        verdict = check.validation_verdict(messages)
        self.assertTrue(verdict.active and verdict.sync)
        self.assertEqual(verdict.failing, [])
        self.assertEqual(verdict.reported, [
            ("performance BestPractices-vkBindBufferMemory-small-dedicated-allocation", 1,
             "vkBindBufferMemory(): Trying to bind VkBuffer 0xc000000000c to a memory block which is fully "
             "consumed by the buffer."),
            ("warning BestPractices-Error-Result", 1,
             "vkGetPhysicalDeviceSurfaceCapabilitiesKHR(): Returned error VK_ERROR_SURFACE_LOST_KHR.")])
        self.assertEqual(check.validation_problems(verdict), [])
        report = check.validation_report(messages, verdict)
        self.assertIn("info WARNING-cache-file-error (x1)", report)  # the info only there
        self.assertIn("layer active: True, synchronisation: True", report)

    def test_errors_and_hazards_fail_each_once(self):
        log = "\n".join([ACTIVE, layer_lines(HAZARD), layer_lines(ERROR), layer_lines(HAZARD)])
        verdict = check.validation_verdict(check.validation_messages(log, {GAME}))
        self.assertEqual([(vid, n) for vid, n, _ in verdict.failing],
                         [("SYNC-HAZARD-WRITE-AFTER-READ", 2), ("VUID-vkCmdDraw-None-08600", 1)])
        self.assertEqual(verdict.failing[0][2], HAZARD[1])  # the first message, without its objects
        self.assertTrue(verdict.failing[1][2].startswith("vkCmdDraw(): The VkPipeline 0x2a statically uses"))
        problems = check.validation_problems(verdict)
        self.assertEqual(len(problems), 2)
        self.assertTrue(problems[0].startswith("validation SYNC-HAZARD-WRITE-AFTER-READ (x2): vkCmdCopyBufferToImage"))

    def test_a_hazard_fails_whatever_its_severity(self):
        warned = [HAZARD[0].replace("Validation Error", "Validation Warning")] + HAZARD[1:]
        verdict = check.validation_verdict(check.validation_messages(ACTIVE + "\n" + layer_lines(warned), {GAME}))
        self.assertEqual([vid for vid, _, _ in verdict.failing], ["SYNC-HAZARD-WRITE-AFTER-READ"])

    def test_only_the_apps_processes(self):
        other = layer_lines(ERROR, pid=777, tid=778)
        self.assertEqual(check.validation_messages(other, {GAME}), [])
        # Another process's layer is not this game's: without the app's own status message nothing was checked.
        problems = check.validation_problems(check.validation_verdict(check.validation_messages(other, {GAME})))
        self.assertEqual(len(problems), 1)
        self.assertIn("not active", problems[0])

    def test_threads_are_kept_apart(self):
        # Two threads' messages interleaved: each line goes to its own thread's message.
        log = "\n".join([line(GAME, "VALIDATION", ERROR[0], tid=1), line(GAME, "VALIDATION", HAZARD[0], tid=2),
                         line(GAME, "VALIDATION", ERROR[1], tid=1), line(GAME, "VALIDATION", HAZARD[1], tid=2)])
        messages = check.validation_messages(log, {GAME})
        self.assertEqual([m.text.splitlines()[-1] for m in messages], [ERROR[1], HAZARD[1]])

    def test_without_sync_validation(self):
        log = ACTIVE.replace("  - Synchronization", "  - Shader Validation")
        problems = check.validation_problems(check.validation_verdict(check.validation_messages(log, {GAME})))
        self.assertEqual(problems, ["the validation layer was active without synchronisation validation (validate_sync)"])

    def test_allowlist(self):
        log = "\n".join([ACTIVE, layer_lines(ERROR), layer_lines(HAZARD)])
        messages = check.validation_messages(log, {GAME})
        allow = (("VUID-vkCmdDraw-None-08600", "statically uses descriptor set 0", "the emulator's fault, here why"),)
        verdict = check.validation_verdict(messages, allow)
        self.assertEqual(verdict.allowed, [("VUID-vkCmdDraw-None-08600", 1, "the emulator's fault, here why")])
        self.assertEqual([vid for vid, _, _ in verdict.failing], ["SYNC-HAZARD-WRITE-AFTER-READ"])
        # An entry names one message: the same id with another text still fails.
        other = (("VUID-vkCmdDraw-None-08600", "descriptor set 1", "why"),)
        self.assertEqual(len(check.validation_verdict(messages, other).failing), 2)
        # Every entry of the real list has its id, a part of its text and a reason.
        for entry in check.VALIDATION_ALLOW:
            self.assertEqual(len(entry), 3)
            self.assertTrue(entry[0] and entry[2], entry)

    def test_a_run_judged(self):
        printed = []
        with tempfile.TemporaryDirectory() as tmp, mock.patch.object(check, "say", printed.append):
            c = object.__new__(check.Check)
            c.work, c.findings, c.layer = Path(tmp), {}, None
            self.assertEqual(c.validated("xg-check-a16", "us:original", ACTIVE, {GAME}), ([], ""))
            self.assertEqual(list(Path(tmp).iterdir()), [])  # nothing without --validation
            c.layer = Path("/layer.zip")
            problems, note = c.validated("xg-check-a16", "us:original", ACTIVE, {GAME})
            self.assertEqual(problems, [])
            self.assertEqual(note, "validated: no errors or hazards, 2 other messages reported "
                                   "(xg-check-a16-us-original-validation.txt)")
            bad = "\n".join([ACTIVE, layer_lines(HAZARD)])
            problems, _ = c.validated("xg-check-a16", "us:original 4x", bad, {GAME})
            self.assertEqual(len(problems), 1)
            self.assertTrue((Path(tmp) / "xg-check-a16-us-original-4x-validation.txt").is_file())
            self.assertEqual(printed, [f"  xg-check-a16 us:original 4x: validation SYNC-HAZARD-WRITE-AFTER-READ (x1): "
                                       f"{HAZARD[1]}"])
            printed.clear()
            c.validation_summary()
        self.assertEqual(printed[0], "validation: 1 distinct errors or hazards (failed), 2 other distinct messages "
                                     "(reported, not failed)")
        self.assertTrue(printed[1].startswith("  FAIL error SYNC-HAZARD-WRITE-AFTER-READ (xg-check-a16 us:original 4x): "))
        self.assertTrue(printed[2].startswith("  warning BestPractices-Error-Result (xg-check-a16 us:original and 1 more "
                                             "runs): vkGetPhysicalDeviceSurfaceCapabilitiesKHR()"), printed[2])
        self.assertEqual(len(printed), 4)

    def test_first_line(self):
        self.assertEqual(check.first_line("| MessageID = 0x4768cf39\nvkCmdDraw(): a\n  b\nObjects: 1\n  [0] x"),
                         "vkCmdDraw(): a b")
        self.assertEqual(len(check.first_line("x" * 400)), 300)


class Shell:
    """An emulator's adb, faked: every command recorded, settings and properties kept, so that what
    layer_on sets reads back (or, with drop, a setting that does not take). Each entry in replies overrides
    one command once. The assets readings in sequences are independent of command success."""

    def __init__(self, drop: str = ""):
        self.commands, self.values, self.drop = [], {"ro.build.version.sdk": "33"}, drop
        self.replies, self.sequences = {}, []

    def shell(self, command: str, timeout: float = 60):
        self.commands.append(command)
        if command in self.replies:
            return subprocess.CompletedProcess(command, *self.replies.pop(command))
        words = shlex.split(command)
        out = ""
        if words[:3] == ["settings", "put", "global"] and words[3] != self.drop:
            self.values[words[3]] = words[4]
        elif words[:2] == ["settings", "get"]:
            out = self.values.get(words[3], "null")
        elif words[:3] == ["settings", "delete", "global"]:
            self.values.pop(words[3], None)
        elif words[0] == "setprop":
            self.values[words[1]] = words[2]
        elif words[0] == "getprop":
            out = self.values.get(words[1], "")
        elif command == "cmd overlay list android":
            out = check.THEME_OVERLAY
        elif words[:2] == ["dumpsys", "window"] and self.sequences:
            out = f"mGlobalConfiguration={{1.0 as.{self.sequences.pop(0)}}}"
        elif words[:2] == ["ls", "-dZ"] and self.drop != "label":
            out = " ".join(f"{check.LAYER_CONTEXT} {path}" for path in words[2:])
        return subprocess.CompletedProcess(command, 0, out + "\n", "")

    def adb_run(self, *args, timeout: float = 120):
        self.commands.append("adb " + " ".join(args))
        return subprocess.CompletedProcess(args, 0, "", "")


EMULATOR = check.Emulator  # the real class, while a test puts a fake in its place


def emulator(fake: Shell):
    emu = object.__new__(EMULATOR)
    emu.name, emu.shell, emu.adb_run = "xg-check-a16", fake.shell, fake.adb_run
    return emu


# Every command of layer_off, in its order.
LAYER_OFF = [
    "settings delete global enable_gpu_debug_layers",
    "settings delete global gpu_debug_app",
    "settings delete global gpu_debug_layers",
    "setprop debug.vulkan.khronos_validation.validate_sync ''",
    "setprop debug.vulkan.khronos_validation.validate_best_practices ''",
    "setprop debug.vulkan.khronos_validation.report_flags ''",
    "setprop debug.vulkan.khronos_validation.duplicate_message_limit ''",
    "rm -f /data/local/debug/vulkan/libVkLayer_khronos_validation.so; rmdir /data/local/debug/vulkan 2>/dev/null; true",
]


class Layer(unittest.TestCase):
    """--validation's set-up: the pinned layer's library, injected and taken off again."""

    def taken_off(self, takes: float, fails=None, signalled: bool = False) -> list[tuple[str, float]]:
        """layer_off's commands with their limits, each taking TAKES seconds of a clock of its own; FAILS: what
        starting the second one raises."""
        now, given = [0.0], []

        def run(cmd, timeout):
            self.assertEqual(cmd[:4], ["adb", "-s", "emulator-5600", "shell"])
            given.append((cmd[4], timeout))
            if fails is not None and len(given) == 2:
                raise fails
            now[0] += min(takes, timeout)
            if takes > timeout:
                raise subprocess.TimeoutExpired(cmd, timeout)
            return subprocess.CompletedProcess(cmd, 0, "", "")
        emu = object.__new__(EMULATOR)
        emu.adb, emu.serial = "adb", "emulator-5600"
        with mock.patch.object(check, "run", run), mock.patch.object(check.ENDING, "raised", signalled), \
                mock.patch.object(check, "time", types.SimpleNamespace(monotonic=lambda: now[0])):
            emu.layer_off()
        return given

    def test_off_without_a_signal(self):
        for takes in (1, 1000):  # one that hangs does not keep the next from being given
            self.assertEqual(self.taken_off(takes), [(command, 60) for command in LAYER_OFF])

    def test_off_after_a_signal(self):
        # Its commands share one limit, however long each takes.
        self.assertEqual(self.taken_off(1000, signalled=True), [(LAYER_OFF[0], 15)])
        self.assertEqual(self.taken_off(4, signalled=True), list(zip(LAYER_OFF, (15, 11, 7, 3))))
        self.assertEqual(self.taken_off(1, signalled=True), list(zip(LAYER_OFF, range(15, 7, -1))))
        # A command that cannot be started does not take the place of the exception that ends the check.
        failed = OSError(errno.ENOMEM, "Cannot allocate memory")
        self.assertEqual([command for command, _ in self.taken_off(1, fails=failed, signalled=True)], LAYER_OFF)

    def test_library_from_the_zip(self):
        with tempfile.TemporaryDirectory() as tmp:
            archive = Path(tmp) / "android-binaries-1.4.363.1.zip"
            with zipfile.ZipFile(archive, "w") as z:
                for abi in ("arm64-v8a", "x86_64"):
                    z.writestr(f"android-binaries-1.4.363.1/{abi}/{check.LAYER_FILE}", abi.encode())
            got = check.layer_library(archive, "x86_64", Path(tmp) / "layer")
            self.assertEqual(got.read_bytes(), b"x86_64")
            with self.assertRaisesRegex(check.SetupError, "has no x86/"):
                check.layer_library(archive, "x86", Path(tmp) / "layer")

    def test_the_pin(self):
        pin = check.deps.load()[check.LAYER_PIN]
        self.assertTrue(pin.get("on_demand"))
        self.assertIn(pin["version"], pin["url"])
        with tempfile.TemporaryDirectory() as tmp, mock.patch.dict(os.environ, {"XG_DEPS_CACHE": tmp}):
            (Path(tmp) / pin["file"]).write_bytes(b"not the layer")
            with self.assertRaisesRegex(check.SetupError, r"another SHA-256.*deps\.py fetch vulkan-validation-android"):
                check.layer_zip()

    def test_on_and_off(self):
        fake = Shell()
        emulator(fake).layer_on(PKG, Path("/work/layer/x86_64-libVkLayer_khronos_validation.so"))
        self.assertIn(f"adb push /work/layer/x86_64-libVkLayer_khronos_validation.so "
                      f"{check.LAYER_DIR}/{check.LAYER_FILE}", fake.commands)
        self.assertEqual({k: fake.values[k] for k in check.GPU_DEBUG},
                         {"enable_gpu_debug_layers": "1", "gpu_debug_app": PKG,
                          "gpu_debug_layers": "VK_LAYER_KHRONOS_validation"})
        self.assertEqual(fake.values["debug.vulkan.khronos_validation.validate_sync"], "true")
        self.assertIn("info", fake.values["debug.vulkan.khronos_validation.report_flags"])  # the status line
        self.assertIn(f"adb logcat -G {check.LOG_BUFFER}", fake.commands)
        emulator(fake).layer_off()
        self.assertFalse(any(k in fake.values for k in check.GPU_DEBUG))
        self.assertTrue(all(fake.values[check.LAYER_PROPERTY + k] == "" for k in check.LAYER_SETTINGS))
        self.assertIn(f"chcon {check.LAYER_CONTEXT} {check.LAYER_DIR} {check.LAYER_DIR}/{check.LAYER_FILE}",
                      fake.commands[2])
        self.assertTrue(any(c.startswith(f"rm -f {check.LAYER_DIR}/{check.LAYER_FILE}") for c in fake.commands))

    def test_a_setting_that_does_not_take(self):
        with self.assertRaisesRegex(check.SetupError, "gpu_debug_app"):
            emulator(Shell(drop="gpu_debug_app")).layer_on(PKG, Path("/x.so"))
        with self.assertRaisesRegex(check.SetupError, "labelled u:object_r:apk_data_file:s0"):
            emulator(Shell(drop="label")).layer_on(PKG, Path("/x.so"))


class Flow(unittest.TestCase):
    """Check.on's runs with and without --validation, the emulator and each run faked."""

    def check_on(self, layer, mode="game", fail_at=None, safe=False, **on):
        fake, calls = Shell(), []

        class Emu:
            def __init__(self, name, work):
                self.emu = emulator(fake)
                self.emu.abi = lambda: "x86_64"
                self.emu.serial = "emulator-5600"
                self.emu.sdk = 36
                self.emu.make_theme_overlay = lambda: None

            def __enter__(self):
                return self.emu

            def __exit__(self, *exc):
                calls.append("stop")

        c = object.__new__(check.Check)
        c.package, c.apk, c.work, c.layer, c.safe = PKG, Path("/app.apk"), Path("/work"), layer, safe
        c.runs, c.findings, c.failed = [("us", "original"), ("us", "enhanced")], {}, []

        def run(name):
            def go(*args, **kw):
                calls.append((name, *args[2:], *(f"{k}={v}" for k, v in kw.items())))
                if name == fail_at:
                    raise check.SetupError("stopped")
            return go
        c.first_start = run("first")
        c.ensure_files = c.push_discs = lambda *a: True
        c.game_run, c.load_run = run("game"), run("load")
        c.safe_start, c.state_restore = run("safe start"), run("state restore")
        fake.adb_run = lambda *args, timeout=120: subprocess.CompletedProcess(args, 0, "Success", "")
        with mock.patch.object(check, "Emulator", Emu), \
                mock.patch.object(check, "layer_library", lambda archive, abi, out: out / f"{abi}.so"), \
                mock.patch.object(check, "say", lambda text: None):
            try:
                c.on("xg-check-a16", mode, **on)
            except check.SetupError:
                calls.append("setup error")
        return calls, fake

    def test_without_validation(self):
        calls, fake = self.check_on(None)
        self.assertEqual(calls, [("first",), ("game", "us", "original"), ("game", "us", "enhanced"), "stop"])
        self.assertNotIn("enable_gpu_debug_layers", fake.values)
        # Still taken off: a layer an earlier stopped check left would otherwise be in these runs.
        self.assertIn("settings delete global gpu_debug_app", fake.commands)

    def test_with_validation(self):
        calls, fake = self.check_on(Path("/cache/android-binaries-1.4.363.1.zip"))
        self.assertEqual(calls, [("first",), ("game", "us", "original"), ("game", "us", "enhanced"),
                                 ("game", "us", "original", "upscale=4"), "stop"])
        self.assertNotIn("gpu_debug_app", fake.values)  # taken off after the runs
        put = fake.commands.index(f"settings put global gpu_debug_app {PKG}")
        self.assertLess(fake.commands.index("settings delete global gpu_debug_app"), put)
        self.assertGreater(len(fake.commands) - 1 - fake.commands[::-1].index("settings delete global gpu_debug_app"),
                           put)

    def test_load_avd_has_no_4x_run(self):
        calls, _ = self.check_on(Path("/layer.zip"), mode="load")
        self.assertEqual(calls, [("first",), ("load", "us", "original"), ("load", "us", "enhanced"), "stop"])

    def test_taken_off_when_a_run_stops_the_check(self):
        calls, fake = self.check_on(Path("/layer.zip"), fail_at="game")
        self.assertEqual(calls, [("first",), ("game", "us", "original"), "stop", "setup error"])
        self.assertNotIn("gpu_debug_app", fake.values)

    def test_state_restore_only_when_asked(self):
        games = [("first",), ("game", "us", "original"), ("game", "us", "enhanced")]
        self.assertEqual(self.check_on(None)[0], games + ["stop"])
        self.assertEqual(self.check_on(None, restore=False)[0], games + ["stop"])
        self.assertEqual(self.check_on(None, safe=True)[0], games + [("safe start", "us", "original"), "stop"])
        # Of the first run, after the game runs and before the safe start's crash.
        self.assertEqual(self.check_on(None, restore=True, safe=True)[0],
                         games + [("state restore", "us", "original"), ("safe start", "us", "original"), "stop"])


STATE = f"/sdcard/Android/data/{PKG}/files/{check.STATE_FILE}"
LOADED = f"state: loaded {STATE}: vblank 241 (audio dump frame 0)"  # the file's header's number
LIVE = "state: live vblank count after the load: 241"  # the running game's own counter
SAVE_END, RESTORE_END = "quit at: vblank 300 (XG_QUIT_AT)", "quit at: vblank 360 (XG_QUIT_AT)"


def played(*messages: str, pid: int = 3564) -> str:
    """The log of a start of us:original at the fixed address that reached kernelMain, then said messages."""
    return "\n".join([START.replace("3564", str(pid))] + [line(pid, "xenogears", text) for text in (
        f"loader: options from {FILES}/xenogears.env", "loader: libxenogears-us.so at 0x200001000000",
        "xenogears: entering kernelMain", *messages)])


# The lines of stateslots.c (stateWrite, finishJob), savestate.c (serveLoad) and quit_at.c (endEvent).
SAVED = played(f"state: saving {STATE} at vblank 241 (audio dump frame 0)",
               "state: State saved (start-check.xgs)", SAVE_END, "xenogears: quit")
RESTORED = played(f"state: {STATE} carries this installation's MAC: loaded as it is", LOADED, LIVE, RESTORE_END,
                  "xenogears: quit")
LAYER_CLEAN = ACTIVE.replace(str(GAME), "3564")  # what the validation layer says in any start of that process
LAYER_ERROR = LAYER_CLEAN + "\n" + layer_lines(ERROR, pid=3564)
NATIVE_CRASH = [line(3564, "libc", "Fatal signal 6 (SIGABRT), code -1 in tid 3600 (xenogears)", "F", 3600),
                line(3700, "DEBUG", f">>> {PKG} <<<", "F")]


class Clock:
    """The time module for the check: only sleep moves it."""

    def __init__(self):
        self.now = 0.0

    def time(self) -> float:
        return self.now

    def sleep(self, seconds: float) -> None:
        self.now += seconds


class StateDevice(Shell):
    """An emulator whose starts of the app each log the next of logs and then end (but for those of endless,
    by number), with the options each was given."""

    def __init__(self, *logs: str, page: str = "16384", endless=(), stale: bool = False):
        super().__init__()
        self.logs, self.page, self.endless, self.stale = logs, page, endless, stale
        self.options, self.starts, self.asked = [], 0, 0

    def shell(self, command: str, timeout: float = 60):
        out = None
        if command == "getconf PAGE_SIZE":
            out = self.page
        elif command.startswith("stat -c %u:%g "):
            out = "10174:1078"
        elif command.startswith("chown -R "):
            out = "adopted"
        elif command.startswith("rm -f ") and "test -e" in command:
            out = "" if self.stale else "gone"
        elif command.startswith("am start "):
            self.starts, self.asked, out = self.starts + 1, 0, ""
        elif command.startswith("pidof "):
            self.asked += 1
            out = "3564" if self.asked < 4 or self.starts in self.endless else ""
        if out is None:
            return super().shell(command, timeout)
        self.commands.append(command)
        return subprocess.CompletedProcess(command, 0, out + "\n", "")

    def adb_run(self, *args, timeout: float = 120):
        if args[0] == "push":
            text = Path(args[1]).read_text(encoding="utf-8")
            self.options.append(dict(item.split("=", 1) for item in text.splitlines()))
        if args[:2] == ("logcat", "-d"):
            return subprocess.CompletedProcess(args, 0, self.logs[self.starts - 1], "")
        return super().adb_run(*args, timeout=timeout)


class StateRestore(unittest.TestCase):
    """--state-restore: the page size, a state saved by one start and restored by the next, on a faked device."""

    def sequence(self, device: StateDevice, layer: Path | None = None) -> tuple[list[str], list[str]]:
        """The failed checks, and what was printed, of the sequence on the device, under --validation with the
        LAYER given; the names of its *-validation.txt files in self.validations, its findings in self.findings."""
        printed = []
        with tempfile.TemporaryDirectory() as tmp, mock.patch.object(check, "say", printed.append), \
                mock.patch.object(check, "time", Clock()), \
                mock.patch.object(check, "close_picker", lambda *args, **kw: (True, [])):
            c = object.__new__(check.Check)
            c.package, c.activity, c.files = PKG, f"{PKG}.XgActivity", f"/sdcard/Android/data/{PKG}/files"
            c.discs, c.work, c.failed = {"us": Path("/discs/disc1.bin")}, Path(tmp), []
            c.layer, c.findings = layer, {}
            c.state_restore(emulator(device), "xg-check-a16", "us", "original")
            self.validations = sorted(path.name for path in Path(tmp).glob("*-validation.txt"))
        self.findings = c.findings
        return c.failed, printed

    def restore_fails(self, log: str, *says: str, **device) -> None:
        """The restore, and only it, fails on this log of its start, and its line says why."""
        failed, printed = self.sequence(StateDevice(SAVED, log, **device))
        self.assertEqual(failed, ["xg-check-a16 us:original state restore"], printed)
        for text in says:
            self.assertIn(text, printed[-1])

    def save_fails(self, log: str, *says: str, **device) -> None:
        """The save fails on this log of its start, its line says why, and the restore is not run."""
        fake = StateDevice(log, RESTORED, **device)
        failed, printed = self.sequence(fake)
        self.assertEqual(failed, ["xg-check-a16 us:original state save"], printed)
        self.assertEqual(fake.starts, 1)
        for text in says:
            self.assertIn(text, printed[-1])

    def test_saved_and_restored(self):
        device = StateDevice(SAVED, RESTORED)
        failed, printed = self.sequence(device)
        self.assertEqual(failed, [], printed)
        self.assertEqual(printed, [
            "pass xg-check-a16 page size: 16384 bytes",
            "pass xg-check-a16 us:original state save: saved at vblank 241, quit at vblank 300",
            "pass xg-check-a16 us:original state restore: loaded at vblank 241, quit at vblank 360"])
        save, restore = device.options
        self.assertEqual((save["XG_STATE_SAVE"], save["XG_QUIT_AT"]), (f"240:{STATE}", "300"))
        self.assertEqual((restore["XG_STATE_LOAD"], restore["XG_QUIT_AT"]), (STATE, "360"))
        self.assertNotIn("XG_STATE_LOAD", save)
        self.assertNotIn("XG_STATE_SAVE", restore)
        # The state holds at one address of the library only, so both starts ask for the same.
        self.assertEqual(save["XG_LOAD_ADDRESS"], restore["XG_LOAD_ADDRESS"])
        # A new process each time, and no older state when the first one starts.
        starts = [i for i, command in enumerate(device.commands) if command.startswith("am start ")]
        stops = [i for i, command in enumerate(device.commands) if command == f"am force-stop {PKG}"]
        self.assertEqual(len(starts), 2)
        self.assertTrue(any(starts[0] < stop < starts[1] for stop in stops))
        self.assertGreater(stops[-1], starts[1])
        self.assertLess(next(i for i, c in enumerate(device.commands) if c.startswith(f"rm -f {STATE};")), starts[0])

    def test_vblanks(self):
        self.assertLess(check.STATE_SAVE_AT, check.STATE_SAVE_QUIT)
        self.assertLess(check.STATE_SAVE_QUIT, check.STATE_LOAD_QUIT)

    def test_page_size(self):
        for page, says in (("4096", "pages of 4096 bytes, not 16384"), ("", "did not say its page size"),
                           ("getconf: not found", "did not say its page size")):
            device = StateDevice(SAVED, RESTORED, page=page)
            failed, printed = self.sequence(device)
            self.assertEqual(failed, ["xg-check-a16 page size"], page)
            self.assertIn(says, printed[-1])
            self.assertEqual(device.starts, 0)

    def test_crash_at_startup(self):
        self.save_fails(ONCREATE_CRASH, "FATAL EXCEPTION")
        self.restore_fails(ONCREATE_CRASH, "FATAL EXCEPTION", "did not load the state")

    def test_no_load_line(self):
        # A start that ignored the load plays from the boot to the same vblank and ends as cleanly.
        self.restore_fails(played(RESTORE_END, "xenogears: quit"), "the game did not load the state")
        # Another file's load is not this one's.
        self.restore_fails(RESTORED.replace(f"loaded {STATE}", "loaded /sdcard/other.xgs"), "did not load the state")

    def test_refused_load(self):
        why = "it was not saved by this installation, and it cannot be converted"
        self.restore_fails(played(f"state: Cannot load {STATE}: {why}", RESTORE_END), "refused the state", why)

    def test_wrong_vblank(self):
        self.restore_fails(RESTORED.replace("vblank 241 ", "vblank 2 "), "loaded at vblank 2, not at the 241")

    def test_live_count_missing(self):
        says = "no line after the load says where the restored game stands"
        self.restore_fails("\n".join(l for l in RESTORED.splitlines() if not l.endswith(LIVE)), says)
        # One that comes before the load's line is not that load's.
        self.restore_fails(played(LIVE, LOADED, RESTORE_END, "xenogears: quit"), says)

    def test_live_count_wrong(self):
        # The header's number is right, the game that runs stands elsewhere: the load's own line cannot tell.
        log = RESTORED.replace(LIVE, LIVE.replace("241", "2"))
        self.assertIn(LOADED, log)
        self.restore_fails(log, "FAIL xg-check-a16 us:original state restore: the restored game stands at vblank 2, "
                                "not at the 241 it was saved at (log ")

    def test_layer_judges_both_starts(self):
        layer, save, restore = Path("/layer.zip"), "xg-check-a16 us:original state save", \
            "xg-check-a16 us:original state restore"
        note = "validated: no errors or hazards, 2 other messages reported (xg-check-a16-us-original-state-{}-validation.txt)"
        files = [f"xg-check-a16-us-original-state-{start}-validation.txt" for start in ("restore", "save")]
        failed, printed = self.sequence(StateDevice(SAVED + "\n" + LAYER_CLEAN, RESTORED + "\n" + LAYER_CLEAN), layer)
        self.assertEqual((failed, self.validations), ([], files), printed)
        self.assertEqual(printed[1:], [
            f"pass {save}: saved at vblank 241, quit at vblank 300; {note.format('save')}",
            f"pass {restore}: loaded at vblank 241, quit at vblank 360; {note.format('restore')}"])
        for bad, logs, starts in ((save, (LAYER_ERROR, LAYER_CLEAN), 1), (restore, (LAYER_CLEAN, LAYER_ERROR), 2)):
            with self.subTest(bad):
                device = StateDevice(SAVED + "\n" + logs[0], RESTORED + "\n" + logs[1])
                failed, printed = self.sequence(device, layer)
                self.assertEqual((failed, device.starts), ([bad], starts), printed)
                self.assertIn(f"FAIL {bad}: validation VUID-vkCmdDraw-None-08600 (x1): vkCmdDraw()", printed[-1])
                # Judged once: one line for the error as it is found, one run in the summary's findings.
                self.assertEqual(sum(text.startswith(f"  {bad}: validation VUID-") for text in printed), 1)
                self.assertEqual(self.findings["VUID-vkCmdDraw-None-08600"][3], [bad])

    def test_layer_not_active_in_a_start(self):
        for bad, logs in (("save", (SAVED, RESTORED + "\n" + LAYER_CLEAN)), ("restore", (SAVED + "\n" + LAYER_CLEAN, RESTORED))):
            failed, printed = self.sequence(StateDevice(*logs), Path("/layer.zip"))
            self.assertEqual(failed, [f"xg-check-a16 us:original state {bad}"], printed)
            self.assertIn("the validation layer was not active in the game", printed[-1])

    def test_without_validation_the_layer_is_not_read(self):
        plain = self.sequence(StateDevice(SAVED, RESTORED))
        self.assertEqual(self.sequence(StateDevice(SAVED + "\n" + LAYER_ERROR, RESTORED + "\n" + LAYER_ERROR)), plain)
        self.assertEqual((plain[0], self.validations, self.findings), ([], [], {}))

    def test_load_failed_half_way(self):
        log = "\n".join([played("state: load failed half way (the state is cut short)"), *NATIVE_CRASH])
        self.restore_fails(log, "the load failed half way", "Fatal signal 6")

    def test_load_after_the_end(self):
        self.restore_fails(played(RESTORE_END, LOADED, LIVE), "loaded only after the end at vblank 360")

    def test_crash_after_the_load(self):
        self.restore_fails("\n".join([played(LOADED, LIVE), *NATIVE_CRASH]), "no clean end at vblank 360",
                           "Fatal signal 6")

    def test_no_clean_end(self):
        self.restore_fails(played(LOADED, LIVE, "xenogears: quit"), "restore: no clean end at vblank 360")
        # The saving start's vblank is not the restoring one's, nor is the fallback's quit a clean one.
        self.restore_fails(played(LOADED, LIVE, SAVE_END), f"no clean end at vblank 360 (XG_QUIT_AT): \"{SAVE_END}\"")
        self.restore_fails(played(LOADED, LIVE, "quit at: vblank 381 passed, asked by the fallback (XG_QUIT_AT)"),
                           "no clean end at vblank 360", "asked by the fallback")

    def test_never_ends(self):
        self.restore_fails(played(LOADED, LIVE), "still running after 420 s", endless=(2,))
        self.save_fails(played(), "still running after 420 s", endless=(1,))

    def test_relaunch(self):
        again = line(3564, "SDL", "activity finished", "V")
        self.restore_fails(RESTORED + "\n" + again, "the activity was made again")
        # Started again in another process: its end is not the end of the one that loaded the state.
        self.restore_fails(played(LOADED, LIVE) + "\n" + played(RESTORE_END, pid=3900), "started again in another process")

    def test_converted_and_other_forms(self):
        lines = [LOADED.replace(": vblank", " (converted): vblank"), LIVE, RESTORE_END]
        self.assertEqual(check.restore_problems(lines, STATE, 241, 360), [])
        # A slot's save between safe points names a second vblank: never the line of a state saved to a file.
        slot = f"state: saving {STATE} at vblank 241 (audio dump frame 0), with the safe point of vblank 200"
        self.assertIsNone(check.save_problems([slot, "state: State saved (start-check.xgs)", SAVE_END], STATE, 240,
                                              300)[0])

    def test_failed_save(self):
        self.save_fails(played(SAVE_END), "did not save the state")
        self.save_fails(SAVED.replace("State saved (start-check.xgs)", "State not saved (start-check.xgs): no space"),
                        "was not written", "no space")
        self.save_fails(SAVED.replace(SAVE_END, "xenogears: quit"), "no clean end at vblank 300")
        self.save_fails(SAVED.replace("at vblank 241", "at vblank 3"), "at vblank 3, before the 240 asked")
        self.save_fails("\n".join([SAVED, *NATIVE_CRASH]), "Fatal signal 6")

    def test_no_fixed_address(self):
        taken = "loader: no reservation at 0x200000000000 (File exists): the system's choice instead"
        self.save_fails(SAVED + "\n" + line(3564, "xenogears", taken), "not at the address both starts need", taken)

    def test_older_state_not_removed(self):
        device = StateDevice(SAVED, RESTORED, stale=True)
        failed, printed = self.sequence(device)
        self.assertEqual(failed, ["xg-check-a16 us:original state save"])
        self.assertIn("not removed", printed[-1])
        self.assertEqual(device.starts, 0)


class Preflight(unittest.TestCase):
    """main's exit code and diagnostic before an emulator starts."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.here = Path(folder.name)
        self.apk, self.twin = self.here / "app.apk", self.here / "twin.apk"
        self.write_apk(self.apk)
        self.write_apk(self.twin)

    def write_apk(self, path, dex=b"test code"):
        with zipfile.ZipFile(path, "w") as z:
            if dex is not None:
                z.writestr("classes.dex", dex)
            z.writestr("AndroidManifest.xml", b"manifest")
            z.writestr("resources.arsc", b"resources")

    def main(self, *options: str) -> tuple[int, str]:
        printed = []
        argv = ["android_start_check.py", "--apk", str(self.apk), "--work", str(self.here), *options]
        with mock.patch.object(sys, "argv", argv), mock.patch.multiple(
                check, say=printed.append, SDK=self.here, avd_home=lambda: self.here, ENDING=check.Ending()):
            code = check.main()
        return code, printed[-1]

    def cannot_run(self, what, cause, *options):
        code, line = self.main(*options)
        self.assertEqual(code, 2, line)
        self.assertTrue(line.startswith("cannot run: "), line)
        self.assertIn(what, line)
        self.assertIn(cause, line)

    def test_truncated_apk(self):
        self.apk.write_bytes(self.apk.read_bytes()[:12])
        self.cannot_run(self.apk.name, "not a zip file")

    def test_truncated_twin(self):
        self.twin.write_bytes(self.twin.read_bytes()[:12])
        self.cannot_run(self.twin.name, "not a zip file", "--twin", str(self.twin))

    def test_unreadable_apk(self):
        with mock.patch.object(zipfile, "ZipFile", side_effect=PermissionError(errno.EACCES, "Permission denied")):
            self.cannot_run(self.apk.name, "Permission denied")

    def test_damaged_entry_names_its_apk(self):
        for path in (self.apk, self.twin):
            with self.subTest(path.name):
                path.write_bytes(path.read_bytes().replace(b"test code", b"bad bytes"))
                self.cannot_run(path.name, "Bad CRC", "--twin", str(self.twin))
            self.write_apk(path)

    def test_different_or_missing_entry(self):
        for dex in (b"other code", None):
            with self.subTest(dex=dex):
                self.write_apk(self.twin, dex)
                code, line = self.main("--twin", str(self.twin))
                self.assertEqual(code, 1, line)
                self.assertIn("FAIL twin.apk: classes.dex not the same as in app.apk", line)

    def test_setup_commands(self):
        (self.here / "image").mkdir()
        (self.here / "ready.ini").touch()
        badging = f"package: name='{PKG}'\nlaunchable-activity: name='{PKG}.XgActivity'\n"
        for command, avd in (("aapt2", "ready"), ("avdmanager", "new=image"), ("adb devices", "ready")):
            before = [] if command == "aapt2" else [subprocess.CompletedProcess([], 0, badging, "")]
            for error, cause in ((subprocess.TimeoutExpired(command, 7), "timed out after 7 s"),
                                 (PermissionError(errno.EACCES, "Permission denied"), "Permission denied")):
                with self.subTest(command=command, error=error), \
                        mock.patch.object(check, "tool", lambda *parts: Path(parts[-1])), \
                        mock.patch.object(check, "run", side_effect=[*before, error]):
                    self.cannot_run(command, cause, "--avd", avd)


class StateRestoreOption(unittest.TestCase):
    """main's choice of the AVDs that run --state-restore's sequence."""
    PS16K = "system-images;android-36.1;google_apis_ps16k;x86_64"

    def main(self, *options: str, disc: bool = True) -> tuple[int, list, list[str]]:
        """main's exit code, its Check.on calls, and what it printed."""
        printed = []
        with tempfile.TemporaryDirectory() as tmp, mock.patch.object(check, "say", printed.append), \
                mock.patch.object(check, "ensure_avd"), mock.patch.object(check, "Check") as made:
            apk, image = Path(tmp) / "app.apk", Path(tmp) / "disc1.bin"
            with zipfile.ZipFile(apk, "w") as z:
                z.writestr("lib/x86_64/libxenogears-us.so", b"")
            image.write_bytes(b"")
            made.return_value.failed = []
            argv = ["android_start_check.py", "--apk", str(apk), "--work", str(Path(tmp) / "work"), *options]
            with mock.patch.object(sys, "argv", argv + (["--disc", f"us={image}"] if disc else [])):
                code = check.main()
        return code, made.return_value.on.call_args_list, printed

    def test_default_avds(self):
        def calls(restoring):
            return [mock.call(name, mode, restore=name == restoring) for name, _, mode in check.DEFAULT_AVDS]
        self.assertEqual(self.main()[:2], (0, calls(None)))
        self.assertEqual(self.main("--state-restore")[:2], (0, calls("xg-check-a16")))

    def test_no_fitting_avd_is_an_error(self):
        for avd in ("a13=system-images;android-33;google_apis;x86_64", f"a16={self.PS16K}=load", "a16"):
            code, calls, printed = self.main("--state-restore", "--avd", avd)
            self.assertEqual((code, calls), (2, []), avd)
            self.assertIn("--state-restore: no game AVD of a 16 KB page image", printed[-1])

    def test_no_run_is_an_error(self):
        for options, disc in ((("--runs", "none"), True), ((), False)):
            code, calls, printed = self.main("--state-restore", "--avd", f"a16={self.PS16K}", *options, disc=disc)
            self.assertEqual((code, calls), (2, []))
            self.assertIn("--state-restore: no run to save a state in", printed[-1])


class Entered(unittest.TestCase):
    """What Emulator.__enter__ sets on the system it booted, and the theme checks at its API level."""
    SDK = "getprop ro.build.version.sdk"
    UNREADABLE = ((124, "", "timed out"), (1, "33\n", "failed"), (0, "", ""), (0, "unknown\n", ""))

    @contextmanager
    def boot(self, fake):
        with tempfile.TemporaryDirectory() as tmp, mock.patch.multiple(
                check, tool=lambda *parts: Path("/sdk", *parts), free_port=lambda adb: 5600,
                with_kvm=lambda cmd: cmd, time=Clock(), run=mock.DEFAULT), mock.patch.object(check.subprocess, "Popen"):
            emu = check.Emulator("a13", Path(tmp))
            emu.shell, emu.adb_run = fake.shell, fake.adb_run
            emu.wait_boot = lambda: fake.commands.append("booted")
            emu.wait_settled = lambda: fake.commands.append("settled")
            yield emu

    def test_settings(self):
        fake = Shell()
        with self.boot(fake) as emu:
            self.assertIs(emu.__enter__(), emu)
        self.assertIn("settings put secure immersive_mode_confirmations confirmed", fake.commands)
        # Android's own error and "not responding" boxes, which took the focus from the folder picker.
        self.assertEqual(fake.values.get("hide_error_dialogs"), "1")
        put = fake.commands.index("settings put global hide_error_dialogs 1")
        self.assertLess(len(fake.commands) - 1 - fake.commands[::-1].index("booted"), put)
        self.assertLess(put, fake.commands.index("settled"))

    def test_unreadable_sdk_stops_emulator(self):
        for reply in self.UNREADABLE:
            fake = Shell()
            fake.replies[self.SDK] = reply
            with self.subTest(reply=reply), self.boot(fake) as emu:
                with self.assertRaisesRegex(check.SetupError, "a13.*API level"):
                    emu.__enter__()
                check.run.assert_called_once_with([str(emu.adb), "-s", emu.serial, "emu", "kill"], timeout=30)
                self.assertIsNone(emu.proc)

    def main(self, device):
        printed = []
        with self.boot(device) as emu, mock.patch.multiple(
                check, say=printed.append, ensure_avd=mock.DEFAULT, Emulator=lambda name, work: emu,
                launcher_of=lambda apk: (PKG, f"{PKG}.XgActivity")), \
                mock.patch.object(check.Check, "shown_after_back", return_value=([], "")):
            apk = emu.work / "app.apk"
            zipfile.ZipFile(apk, "w").close()
            argv = ["android_start_check.py", "--apk", str(apk), "--work", str(emu.work), "--avd", f"{emu.name}=image"]
            with mock.patch.object(sys, "argv", argv):
                code = check.main()
            self.assertIsNone(emu.proc)
        return code, printed

    def test_unreadable_sdk_before_install(self):
        for reply in self.UNREADABLE:
            with self.subTest(reply=reply):
                device = PickerDevice()
                device.replies[self.SDK] = reply
                code, printed = self.main(device)
                self.assertEqual(code, 2, printed)
                self.assertRegex(printed[-1], "cannot run: a13.*API level")
                self.assertFalse(any(c.startswith("adb install ") for c in device.commands))
                self.assertEqual(device.starts, 0)

    def test_announced_api_is_the_one_read_at_boot(self):
        device = PickerDevice()
        code, printed = self.main(device)
        self.assertEqual(code, 0, printed)
        self.assertEqual(device.commands.count(self.SDK), 1)
        self.assertTrue(any("(API 33)" in s for s in printed), printed)
        self.assertTrue(any(c.startswith("cmd overlay fabricate ") for c in device.commands))

    def test_no_theme_on_api_30(self):
        fake = Shell()
        fake.values["ro.build.version.sdk"] = "30"
        with self.boot(fake) as emu, emu:
            self.assertEqual(emu.sdk, 30)
            emu.make_theme_overlay()
            self.assertEqual(emu.theme_change(), [])
        self.assertFalse(any(c.startswith("cmd overlay ") for c in fake.commands))

    def theme(self, fake, after=4):
        fake.sequences = [3, after]
        with self.boot(fake) as emu, emu:
            self.assertEqual(emu.sdk, 33)
            problems = emu.theme_change()
        self.assertEqual([c for c in fake.commands if c.startswith("cmd overlay ")],
                         [f"cmd overlay enable {check.THEME_OVERLAY}", f"cmd overlay disable {check.THEME_OVERLAY}"])
        self.assertEqual(fake.sequences, [])
        return problems

    def test_theme_on_api_33(self):
        self.assertEqual(self.theme(Shell()), [])

    def test_theme_command_failed_with_sequence_movement(self):
        for action in ("enable", "disable"):
            for code, error in ((1, ""), (124, "timed out")):
                with self.subTest(action=action, code=code):
                    fake = Shell()
                    fake.replies[f"cmd overlay {action} {check.THEME_OVERLAY}"] = (code, "", error)
                    problems = self.theme(fake)
                    self.assertEqual(len(problems), 1, problems)
                    self.assertIn(f"cmd overlay {action}", problems[0])
                    self.assertIn(f"exit {code}", problems[0])

    def test_theme_sequence_unchanged(self):
        problems = self.theme(Shell(), after=3)
        self.assertEqual(len(problems), 1, problems)
        self.assertIn("assets sequence 3 to 3", problems[0])


END_301 = "quit at: vblank 301 (XG_QUIT_AT)"
FALLBACK_END = "quit at: vblank 381 passed, asked by the fallback (XG_QUIT_AT)"

# A game start's log with both engines' libraries, its window, a clean end, and the validation layer's lines (which
# count under --validation only), so that it passes as any of the runs below.
PLAYED = "\n".join([played("loader: libxenogears-enhanced-us.so at 0x200001000000",
                           "present: window 960x720 (2264x943 pixels, android), fullscreen", SAVE_END, "xenogears: quit"),
                    ACTIVE.replace(str(GAME), "3564")])
CRASHED = "\n".join([played(check.CRASH_SWITCH_LINE), *NATIVE_CRASH])
SAFE = PLAYED + "\n" + line(3564, "xenogears", check.SAFE_START_LINE)
REPORT = f"{PKG}/{PKG}{check.REPORT_ACTIVITY}"
LAUNCHER = "com.google.android.apps.nexuslauncher/.NexusLauncherActivity"


class PickerDevice(StateDevice):
    """An emulator whose starts of the app open the folder picker, which Back closes; from the start numbered STUCK
    on it stays in front whatever is pressed, and the app lives on behind it with no game, logging START alone. The
    other starts log PLAYED; logs' entry for a start's number is its log instead. behind: what Back on the picker
    shows; picker: whether one comes at all; files: whether the app's own folder exists; report: the start that
    shows the crash report first. clear_errors gives the return code and stderr by start number for clears
    that fail and leave the previous start's lines in the buffer."""

    def __init__(self, stuck: int = 99, logs=None, behind: str = APP, picker: bool = True, files: bool = True,
                 report: int = 0, endless=()):
        super().__init__(endless=(*endless, *range(stuck, 100)))
        self.stuck, self.log_of, self.behind, self.picker = stuck, logs or {}, behind, picker
        self.files, self.report, self.front, self.clock, self.began = files, report, None, Clock(), 0.0
        self.buffer, self.clear_errors = [], {}

    def shell(self, command: str, timeout: float = 60):
        out = None
        if command.startswith("dumpsys activity activities"):
            out = f"  topResumedActivity=ActivityRecord{{1 u0 {self.front} t1}}" if self.front else ""
        elif command == "input keyevent KEYCODE_BACK":
            out = ""
            if self.front == REPORT:
                self.front = PICKER
            elif self.starts < self.stuck:
                self.front = self.behind
        elif command.startswith("stat -c %u:%g ") and not self.files:
            out = ""
        if out is None:
            done = super().shell(command, timeout)
            if command.startswith("am start "):
                self.began = self.clock.now
                self.front = REPORT if self.starts == self.report else PICKER if self.picker else APP
                self.buffer.append(self.log_of.get(self.starts, START if self.starts >= self.stuck else PLAYED))
            return done
        self.commands.append(command)
        return subprocess.CompletedProcess(command, 0, out + "\n", "")

    def adb_run(self, *args, timeout: float = 120):
        self.commands.append("adb " + " ".join(args))
        out = "Success" if args[0] == "install" else ""
        if args == ("logcat", "-b", "all", "-c"):
            if self.starts + 1 in self.clear_errors:
                code, error = self.clear_errors[self.starts + 1]
                return subprocess.CompletedProcess(args, code, "", error)
            self.buffer.clear()
        elif args[:2] == ("logcat", "-d"):
            out = "\n".join(self.buffer)
        return subprocess.CompletedProcess(args, 0, out, "")

    def after(self, command: str) -> list[str]:
        """The commands after the last one that starts with COMMAND."""
        last = max(i for i, c in enumerate(self.commands) if c.startswith(command))
        return self.commands[last + 1:]


class StuckPicker(unittest.TestCase):
    """The whole check (main) on faked devices whose folder picker does not close: everything is the check's own but
    the emulator, the clock and the APK."""
    PS16K = StateRestoreOption.PS16K
    # Seconds a start may take when its picker stays: the Back presses, and no FILES_, LOAD_ or RUN_TIMEOUT after.
    AT_ONCE = check.PICKER_PRESSES * check.PICKER_GONE + 5

    def main(self, *devices: PickerDevice, mode: str = "game", options=(), regions=("us",)) -> int:
        """main's exit code with an AVD (a1, a2...) for each device; its lines in self.printed, its logs' names in
        self.logs, its *-validation.txt files' texts by name in self.validations."""
        clock, waiting, self.printed = Clock(), list(devices), []
        close_picker, lit = check.close_picker, screencap(2, 2, [Screen.LIT] * 4)

        class Emu:
            def __init__(self, name, work):
                self.device = waiting.pop(0)
                self.emu = emulator(self.device)
                self.emu.name, self.emu.serial, self.emu.sdk = name, "emulator-5600", 30
                self.emu.abi, self.emu.screen, self.device.clock = lambda: "x86_64", lambda: lit, clock

            def __enter__(self):
                return self.emu

            def __exit__(self, *exc):
                self.device.commands.append("stop")
                self.device.took = clock.now - self.device.began

        with tempfile.TemporaryDirectory() as tmp, mock.patch.multiple(
                check, say=self.printed.append, time=clock, Emulator=Emu, ensure_avd=mock.DEFAULT,
                launcher_of=lambda apk: (PKG, f"{PKG}.XgActivity"), layer_zip=lambda: Path("/layer.zip"),
                layer_library=lambda archive, abi, out: out / f"{abi}.so",
                close_picker=lambda *args: close_picker(*args, sleep=clock.sleep, clock=clock.time)):
            apk, disc, work = Path(tmp) / "app.apk", Path(tmp) / "disc1.bin", Path(tmp) / "work"
            argv = ["android_start_check.py", "--apk", str(apk), "--work", str(work)]
            with zipfile.ZipFile(apk, "w") as z:
                for region in regions:
                    argv += ["--disc", f"{region}={disc}"]
                    for engine in check.ENGINES:
                        z.writestr(f"lib/x86_64/{check.library(region, engine)}", b"")
            disc.write_bytes(b"")
            argv += options
            for n in range(len(devices)):
                argv += ["--avd", f"a{n + 1}={self.PS16K}={mode}"]
            with mock.patch.object(sys, "argv", argv):
                code = check.main()
            self.logs = {path.name for path in work.glob("*.log")}
            self.validations = {path.name: path.read_text(encoding="utf-8") for path in work.glob("*-validation.txt")}
        return code

    def stuck_at(self, what: str, device: PickerDevice, mode: str = "game", options=(), wait: float = 0) -> None:
        """The check fails for the picker at WHAT, the device's start numbered device.stuck: at once (after WAIT
        seconds of the start's own), as its only failure, with no later start."""
        with self.subTest(what):
            code = self.main(device, mode=mode, options=options)
            failures = [text for text in self.printed if text.startswith("FAIL ")]
            self.assertEqual(device.starts, device.stuck, self.printed)
            self.assertLessEqual(device.took, self.AT_ONCE + wait)
            self.assertEqual(code, 1)
            self.assertEqual(len(failures), 1, self.printed)
            self.assertTrue(failures[0].startswith(
                f"FAIL a1 {what}: the folder picker ({PICKER}) is still in front after Back 4 times"), failures[0])
            self.assertEqual(self.printed[-2:], [
                "a1: its remaining runs were not started, because the folder picker could not be closed",
                f"1 failed: a1 {what}"])
            self.assertIn(f"a1-{what.replace(':', '-').replace(' ', '-')}.log", self.logs)
            after = device.after("am start ")
            self.assertIn(f"am force-stop {PKG}", after)
            self.assertEqual(after[-2:], [f"adb uninstall {PKG}", "stop"])

    def test_first_start(self):
        self.stuck_at("first start", PickerDevice(1), wait=check.FIRST_WAIT)
        self.stuck_at("first start", PickerDevice(1), mode="load", wait=check.FIRST_WAIT)

    def test_files(self):
        self.stuck_at("files", PickerDevice(2, files=False))

    def test_load_run(self):
        self.stuck_at("us:original", PickerDevice(2), mode="load")

    def test_game_run(self):
        self.stuck_at("us:original", PickerDevice(2))
        self.stuck_at("us:enhanced", PickerDevice(3))

    def clear_fails(self, start: int, previous: str, logs, options, regions=("us",), report=0) -> None:
        """The clear before START fails after PREVIOUS passed. No retry or start, and the layer comes off."""
        clear = "adb logcat -b all -c"
        for code, error in ((124, "timed out"), (1, "failed to clear 'system' log: Permission denied")):
            with self.subTest(clear=code):
                device = PickerDevice(logs=logs, report=report)
                device.clear_errors[start] = (code, error)
                self.assertEqual(self.main(device, options=options, regions=regions), 2, self.printed[-1])
                self.assertTrue(self.printed[-2].startswith(f"pass a1 {previous}: "), self.printed)
                self.assertEqual(self.printed[-1],
                                 f"cannot run: a1: logcat could not be cleared (exit {code}): {error}")
                self.assertEqual(device.commands.count(clear), start)
                self.assertEqual(device.starts, start - 1)
                self.assertEqual(device.buffer, [logs[start - 1]])
                after = device.after(clear)
                self.assertFalse(any(c.startswith("am start ") for c in after), after)
                self.assertIn("settings put global gpu_debug_app " + PKG, device.commands)
                self.assertFalse(any(key in device.values for key in check.GPU_DEBUG))
                self.assertTrue(all(device.values[check.LAYER_PROPERTY + k] == "" for k in check.LAYER_SETTINGS))
                self.assertEqual(after[-1], "stop")

    def test_clear_before_4x(self):
        # The previous process's quit and layer status would let this 4x run pass if its clear failed.
        jp = PLAYED.replace("-us.so", "-jp.so").replace("3564", str(GAME))
        incomplete = "\n".join(l for l in PLAYED.splitlines() if SAVE_END not in l and check.LAYER_ACTIVE not in l)
        options = ("--validation", "--runs", "us:original,jp:enhanced")
        regions = ("us", "jp")
        self.clear_fails(4, "jp:enhanced", {3: jp, 4: incomplete}, options, regions=regions)
        for log, code in ((incomplete, 1), (PLAYED, 0)):
            with self.subTest(code=code):
                device = PickerDevice(logs={3: jp, 4: log})
                self.assertEqual(self.main(device, options=options, regions=regions), code, self.printed)
                self.assertEqual(device.buffer, [log])
                if code:
                    self.assertEqual(self.printed[-1], "1 failed: a1 us:original 4x")
                    failure = next(text for text in self.printed if text.startswith("FAIL "))
                    self.assertIn("no clean end at vblank 300", failure)
                    self.assertIn("the validation layer was not active", failure)

    def test_clear_before_safe_start(self):
        options = ("--validation", "--runs", "us:original", "--safe-start")
        self.clear_fails(5, "us:original crash in setup", {4: CRASHED}, options, report=5)

    def test_quit_at(self):
        # Back on the report starts the game in a second process.
        report = line(517, "ActivityManager", f"Start proc 3900:{PKG}/u0a174 for activity {REPORT}")
        safe = "\n".join([report, line(3900, "xenogears", "crash report"), SAFE])
        kept = PLAYED + "\n" + line(3564, "xenogears", check.SAFE_KEPT_LINE)
        starts = {2: PLAYED, 3: PLAYED, 4: CRASHED, 5: safe, 6: kept}
        runs = {2: "us:original", 3: "us:original 4x", 5: "us:original safe start", 6: "us:original safe start kept"}
        for quit_at, end, wrong in ((300, SAVE_END, (END_301, FALLBACK_END, "")), (301, END_301, (SAVE_END,))):
            options = ("--runs", "us:original", "--validation", "--safe-start", "--quit-at", str(quit_at))
            logs = {n: log.replace(SAVE_END, end) for n, log in starts.items()}
            with self.subTest(quit_at=quit_at):
                self.assertEqual(self.main(PickerDevice(logs=logs, report=5), options=options), 0, self.printed)
                for what in runs.values():
                    self.assertTrue(any(text.startswith(f"pass a1 {what}: ") and f"quit at vblank {quit_at}" in text
                                        for text in self.printed), self.printed)
            for n, what in runs.items():
                for other in wrong:
                    with self.subTest(quit_at=quit_at, what=what, other=other):
                        bad = {**logs, n: logs[n].replace(end, other)}
                        self.assertEqual(self.main(PickerDevice(logs=bad, report=5), options=options), 1)
                        self.assertEqual(self.printed[-1], f"1 failed: a1 {what}")
                        failure = next(text for text in self.printed if text.startswith("FAIL "))
                        why = f"no clean end at vblank {quit_at} (XG_QUIT_AT)" + (f': "{other}"' if other else "")
                        self.assertTrue(failure.startswith(f"FAIL a1 {what}: {why} (log "), failure)

    def safe_start_sequence(self, crash: str) -> tuple[int, int]:
        """The exit code and number of starts with this log for the crash and two passing safe starts ready."""
        kept = PLAYED + "\n" + line(3564, "xenogears", check.SAFE_KEPT_LINE)
        device = PickerDevice(logs={3: crash, 4: SAFE, 5: kept}, report=4)
        code = self.main(device, options=("--runs", "us:original", "--safe-start"))
        return code, device.starts

    def test_safe_start_crash(self):
        switch = played(check.CRASH_SWITCH_LINE + " (safe start level 0)")
        segv = line(3564, "libc", "Fatal signal 11 (SIGSEGV), code -6 in tid 3600 (xenogears)", "F", 3600)
        for name, log in (("SIGSEGV", switch + "\n" + segv), ("SIGABRT", CRASHED)):
            with self.subTest(signal=name):
                self.assertEqual(self.safe_start_sequence(log), (0, 5), self.printed)
                for what in ("crash in setup", "safe start", "safe start kept"):
                    self.assertTrue(any(text.startswith(f"pass a1 us:original {what}: ") for text in self.printed),
                                    self.printed)

    def test_safe_start_crash_required(self):
        switch = played(check.CRASH_SWITCH_LINE)
        again = line(3564, "SDL", "activity finished", "V")
        ended = line(306, "Zygote", "Process 3564 exited cleanly (1)")
        late = line(3564, "xenogears", "xenogears: quit", at="16:13:25.529") + "\n" + ended
        anr = line(517, "ActivityManager", f"ANR in {PKG} ({PKG}/.XgActivity)", "E")
        java = line(3564, "AndroidRuntime", "FATAL EXCEPTION: main", "E")
        fatal, dump = NATIVE_CRASH
        reversed_log = "\n".join([played(), fatal, line(3564, "xenogears", check.CRASH_SWITCH_LINE)])
        sibling = "\n".join([line(517, "ActivityManager", f"Start proc 4200:{PKG}:restart/u0a174 for activity"),
                             line(4200, "libc", "Fatal signal 11 (SIGSEGV), code 1 in tid 4200", "F")])
        no_signal = "after XG_VK_CRASH_IN_SETUP in the same process"
        no_switch = "no XG_VK_CRASH_IN_SETUP line"
        for case, log, why in (
                ("relaunch", switch + "\n" + again, "the activity was made again"),
                ("nonzero exit", switch + "\n" + ended, "exited cleanly (1)"),
                ("ANR", switch + "\n" + anr, no_signal),
                ("signal before switch", reversed_log, no_signal),
                ("sibling crash", switch + "\n" + sibling, no_signal),
                ("dump alone", switch + "\n" + dump, no_signal),
                ("Java exception", switch + "\n" + java, no_signal),
                ("other signal", switch + "\n" + line(3564, "libc", "Fatal signal 7 (SIGBUS)", "F"), no_signal),
                ("wrong tag", "\n".join([played(), line(3564, "SDL", check.CRASH_SWITCH_LINE), fatal]), no_switch),
                ("other app", "\n".join([played(), line(999, "xenogears", check.CRASH_SWITCH_LINE),
                                         line(999, "libc", "Fatal signal 11 (SIGSEGV)", "F"), dump]), no_switch),
                ("crash and relaunch", CRASHED + "\n" + again, "the activity was made again"),
                ("crash and new game", CRASHED + "\n" + played(pid=3900), "started again in another process"),
                ("crash and nonzero exit", CRASHED + "\n" + ended, "exited cleanly (1)"),
                ("crash and late quit", CRASHED + "\n" + late, "watchdog")):
            with self.subTest(case=case):
                self.assertEqual(self.safe_start_sequence(log), (1, 3), self.printed)
                self.assertEqual(self.printed[-1], "1 failed: a1 us:original crash in setup")
                failure = next(text for text in self.printed if text.startswith("FAIL "))
                self.assertIn(why, failure)

    def test_safe_start_runs(self):
        safe = ("--runs", "us:original", "--safe-start")
        self.stuck_at("us:original crash in setup", PickerDevice(3), options=safe)
        self.stuck_at("us:original safe start", PickerDevice(4, logs={3: CRASHED}, report=4), options=safe)
        self.stuck_at("us:original safe start kept", PickerDevice(5, logs={3: CRASHED, 4: SAFE}, report=4), options=safe)

    def test_state_runs(self):
        state = ("--runs", "us:original", "--state-restore")
        self.stuck_at("us:original state save", PickerDevice(3), options=state)
        self.stuck_at("us:original state restore", PickerDevice(4, logs={3: SAVED}), options=state)

    def test_what_else_went_wrong_is_kept(self):
        # No crash report came before the picker that stays: both are the run's problems, the picker's first.
        self.main(PickerDevice(4, logs={3: CRASHED}), options=("--runs", "us:original", "--safe-start"))
        failure = next(text for text in self.printed if text.startswith("FAIL "))
        self.assertRegex(failure, "a1 us:original safe start: the folder picker .* no crash report in front")

    def test_validated_as_any_run(self):
        # The layer's messages of a run the picker ended: kept beside its log, judged, and in the summary.
        log = "\n".join([ACTIVE.replace(str(GAME), "3564"), layer_lines(HAZARD, pid=3564)])
        for options, validated in ((("--validation",), True), ((), False)):
            with self.subTest(validated=validated):
                self.assertEqual(self.main(PickerDevice(2, logs={2: log}), options=options), 1)
                self.assertEqual(self.printed[-1], "1 failed: a1 us:original")
                failure = next(text for text in self.printed if text.startswith("FAIL "))
                self.assertIn("a1 us:original: the folder picker ", failure)
                self.assertEqual("; validation SYNC-HAZARD-WRITE-AFTER-READ (x1): " in failure, validated, failure)
                self.assertEqual([name for name in self.validations], ["a1-us-original-validation.txt"] * validated)
                self.assertEqual(sum(text.startswith("  FAIL error SYNC-HAZARD-WRITE-AFTER-READ (a1 us:original): ")
                                     for text in self.printed), validated)
                for text in self.validations.values():
                    self.assertIn("error SYNC-HAZARD-WRITE-AFTER-READ (x1)", text)

    def test_state_starts_validated(self):
        # Under --validation the 4x run comes before the state's starts, the fourth and the fifth.
        options = ("--runs", "us:original", "--state-restore", "--validation")
        logs = {4: SAVED + "\n" + LAYER_CLEAN, 5: RESTORED + "\n" + LAYER_CLEAN}
        self.assertEqual(self.main(PickerDevice(logs=logs), options=options), 0, self.printed)
        # One the picker ended is judged there, and not a second time.
        self.assertEqual(self.main(PickerDevice(5, logs={**logs, 5: LAYER_ERROR}), options=options), 1)
        self.assertEqual(self.printed[-1], "1 failed: a1 us:original state restore")
        failure = next(text for text in self.printed if text.startswith("FAIL "))
        self.assertRegex(failure, "a1 us:original state restore: the folder picker .*; validation VUID-vkCmdDraw-None-08600")
        self.assertEqual(sum("a1 us:original state restore: validation VUID-" in text for text in self.printed), 1)

    def test_layer_off_and_the_next_device(self):
        first, second = PickerDevice(2), PickerDevice()
        self.assertEqual(self.main(first, second, options=("--validation",)), 1)
        self.assertEqual(self.printed[-1], "1 failed: a1 us:original")
        self.assertEqual((first.starts, second.starts), (2, 4))  # the second's: first, both engines, 4x
        self.assertEqual(sum("remaining runs were not started" in text for text in self.printed), 1)
        for what in ("first start", "us:original", "us:enhanced", "us:original 4x"):
            self.assertTrue(any(text.startswith(f"pass a2 {what}: ") for text in self.printed), what)
        for device in (first, second):
            self.assertIn("settings put global gpu_debug_app " + PKG, device.commands)
            self.assertFalse(any(key in device.values for key in check.GPU_DEBUG))
            after = device.after("am start ")
            self.assertIn("settings delete global gpu_debug_app", after)
            self.assertEqual(after[-2:], [f"adb uninstall {PKG}", "stop"])

    def test_no_picker_goes_on(self):
        # No picker at all is the first start's failure as ever, and the runs are played.
        device = PickerDevice(picker=False)
        self.assertEqual(self.main(device), 1)
        self.assertEqual(self.printed[-1], "1 failed: a1 first start")
        self.assertTrue(any("no folder picker in front of the first start" in text for text in self.printed))
        self.assertEqual(device.starts, 3)
        self.assertNotIn("input keyevent KEYCODE_BACK", device.commands)
        self.assertFalse(any("remaining runs" in text for text in self.printed))

    def test_another_activity_goes_on(self):
        # The picker went, but not to the app: each run says so and is judged to its end, and the next one starts.
        device = PickerDevice(behind=LAUNCHER)
        self.assertEqual(self.main(device), 1)
        self.assertEqual(self.printed[-1], "3 failed: a1 first start, a1 us:original, a1 us:enhanced")
        self.assertEqual(sum(f"{LAUNCHER} is in front, not the app" in text for text in self.printed), 3)
        self.assertEqual(device.starts, 3)
        self.assertFalse(any("remaining runs" in text for text in self.printed))

    def test_every_start_passes(self):
        # The device with nothing wrong: what fails above fails for its picker alone.
        self.assertEqual(self.main(PickerDevice()), 0, self.printed)
        self.assertEqual(self.main(PickerDevice(endless=range(100)), mode="load"), 0, self.printed)


# The check in a process of its own: its real main, Check.on and Emulator, on the scripts below. Arguments: the
# tools' folder, the test's folder, then main's options. main's result is also written to the folder (code): a
# process whose parent has ended has nobody to give it to. EXTRA: a test's own lines.
HELPER = """
import os, signal, subprocess, sys, time, types
from pathlib import Path
sys.dont_write_bytecode = True
sys.path.insert(0, sys.argv[1])
import android_start_check as check
here = Path(sys.argv[2])
(here / "helper.pid").write_text(str(os.getpid()))
check.tool = lambda *parts: here / parts[-1]
check.free_port, check.with_kvm, check.ensure_avd = lambda adb: 5600, lambda cmd: cmd, lambda name, image: None
check.launcher_of = lambda apk: ("fixture.app", "fixture.app.Activity")
check.time = types.SimpleNamespace(time=time.time, monotonic=time.monotonic, sleep=lambda seconds: time.sleep(0.02))
check.SETTLE_MIN = check.SETTLE_STABLE = 0
EXTRA
sys.argv = ["android_start_check.py", "--apk", str(here / "app.apk"), "--work", str(here / "work"), "--runs", "none",
            "--avd", "a1=image", *sys.argv[3:]]
code = check.main()
(here / "code").write_text(str(code))
sys.exit(code)
"""
# The emulator: it sleeps, in the session the check gives it, until it is killed.
EMULATOR_SCRIPT = """#!/bin/sh
echo $$ > "$0.pid"
exec sleep 120
"""
# adb: each command noted in adb.log. The system has booted when the file "boots" is there; the check then stays in
# its uninstall command, unless "passes" is there. "emu kill" waits while "hold" is there, then ends the emulator.
# With "installs" the first start begins, and stays at pidof, which finds nothing. With "hangs" every command hangs.
ADB_SCRIPT = """#!/bin/sh
here=${0%/*}
echo "$*" >> "$here/adb.log"
[ ! -e "$here/hangs" ] || exec sleep 120
case "$*" in
*" emu kill")
    while [ -e "$here/hold" ]; do sleep 0.02; done
    kill "$(cat "$here/emulator.pid")" ;;
*sys.boot_completed*) [ ! -e "$here/boots" ] || echo 1 ;;
*ro.build.version.sdk*) echo 30 ;;
*" uninstall "*) [ -e "$here/passes" ] || exec sleep 120 ;;
*" install "*) [ ! -e "$here/installs" ] || echo Success ;;
esac
"""


class Stopped(unittest.TestCase):
    """The check told to end by a signal, or by the end of the shell that started it: whenever that comes, the
    emulator it started ends too, and its exit code is 128 and the signal's number."""
    LIMIT = 20  # seconds for whatever is waited for here (each takes well under one)

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.here = Path(folder.name).resolve()
        for name, text in (("emulator", EMULATOR_SCRIPT), ("adb", ADB_SCRIPT)):
            (self.here / name).write_text(text)
            (self.here / name).chmod(0o755)
        zipfile.ZipFile(self.here / "app.apk", "w").close()
        self.addCleanup(self.end_all)

    def living(self) -> list[int]:
        """This test's processes that have not ended: every one is started in its folder, and stays there."""
        found = []
        for entry in Path("/proc").iterdir():
            try:
                if entry.name.isdigit() and os.readlink(entry / "cwd") == str(self.here):
                    found.append(int(entry.name))
            except OSError:  # it has ended, or is another user's
                pass
        return found

    def end_all(self) -> None:
        end = time.monotonic() + self.LIMIT
        while (left := self.living()) and time.monotonic() < end:
            for pid in left:
                try:
                    os.kill(pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
            time.sleep(0.01)

    def text(self, name: str) -> str:
        path = self.here / name
        return path.read_text() if path.is_file() else ""

    def until(self, what: str, ready) -> None:
        end = time.monotonic() + self.LIMIT
        while not ready():
            if time.monotonic() > end:
                self.fail(f"{what}: not within {self.LIMIT} s; living: {self.living()}; adb: "
                          f"{self.text('adb.log')[-300:]!r}; the check: {self.text('output')[-600:]!r}")
            time.sleep(0.01)

    def begin(self, *options: str, extra: str = "", shell: str = "", files=()) -> subprocess.Popen:
        """The check started with options (HELPER), by itself or by a shell that runs SHELL, where "$@" is it;
        files: the scripts' switches."""
        for name in ("emulator.pid", "adb.log", "code"):  # an earlier one's
            (self.here / name).unlink(missing_ok=True)
        for name in files:
            (self.here / name).touch()
        command = [sys.executable, "-B", "-c", HELPER.replace("EXTRA", extra), str(Path(check.__file__).parent),
                   str(self.here), *options]
        if shell:
            command = ["sh", "-c", shell, "sh", *command]
        with open(self.here / "output", "wb") as output:
            proc = subprocess.Popen(command, cwd=self.here, stdin=subprocess.DEVNULL, stdout=output,
                                    stderr=subprocess.STDOUT, start_new_session=True)
        self.addCleanup(proc.wait)  # after end_all, which runs again first
        self.addCleanup(self.end_all)
        return proc

    def until_asked(self, command: str, times: int = 1) -> None:
        """Until the emulator runs and adb was given COMMAND (TIMES more than it was)."""
        self.until("the emulator", lambda: self.text("emulator.pid").endswith("\n"))
        before = self.text("adb.log").count(command) if times > 1 else 0
        self.until(f"adb {command}", lambda: self.text("adb.log").count(command) >= before + times)

    def assert_ended(self, proc: subprocess.Popen, signum: int) -> None:
        """The check, started by itself, ends with the signal's code, and nothing it started is left."""
        code = proc.wait(timeout=self.LIMIT)
        self.assertEqual((code, self.living()), (128 + signum, []), self.text("output"))

    def test_while_it_boots(self):
        for signum in (signal.SIGTERM, signal.SIGHUP):
            with self.subTest(signum.name):
                proc = self.begin()
                self.until_asked("sys.boot_completed")
                proc.send_signal(signum)
                self.assert_ended(proc, signum)

    def test_during_a_run(self):
        for signum in (signal.SIGTERM, signal.SIGHUP):
            with self.subTest(signum.name):
                proc = self.begin(files=["boots"])
                self.until_asked(" uninstall ")
                proc.send_signal(signum)
                self.assert_ended(proc, signum)

    def test_the_whole_group(self):
        proc = self.begin(files=["boots"])
        self.until_asked(" uninstall ")
        os.killpg(proc.pid, signal.SIGTERM)  # the adb command that runs ends by it as well, the emulator does not
        self.assert_ended(proc, signal.SIGTERM)

    def test_as_the_emulator_starts(self):
        # The signal comes when the emulator runs and Emulator does not have its process yet.
        proc = self.begin(extra="""
started = subprocess.Popen
def popen(command, **kw):
    proc = started(command, **kw)
    if kw.get("start_new_session"):
        while not (here / "emulator.pid").is_file() or not (here / "emulator.pid").read_text():
            time.sleep(0.01)
        os.kill(os.getpid(), signal.SIGTERM)
    return proc
subprocess.Popen = popen
""")
        self.assert_ended(proc, signal.SIGTERM)
        self.assertTrue(self.text("emulator.pid"))

    def test_inside_subprocess(self):
        # The signal comes while the check waits for a process of adb's or for the emulator's. An exception raised
        # there could leave the process's lock taken, so none is: the check ends once the call has returned.
        for name in ("adb", "emulator"):
            with self.subTest(name):
                proc = self.begin(extra=f"""
wait = subprocess.Popen.wait
def signalled(self, timeout=None):
    if self.args[0].endswith("/{name}") and (here / "emulator.pid").is_file() and (here / "emulator.pid").read_text():
        try:
            os.kill(os.getpid(), signal.SIGTERM)
        except BaseException as exc:
            (here / "raised").write_text(repr(exc))
            raise
    return wait(self, timeout)
subprocess.Popen.wait = signalled
""")
                self.assert_ended(proc, signal.SIGTERM)
                self.assertTrue(self.text("emulator.pid"))
                self.assertEqual(self.text("raised"), "")

    def test_as_the_runs_end(self):
        # The signal comes after the AVD's runs, before the emulator is stopped.
        proc = self.begin(files=["boots", "passes"], extra="""
leave = check.Emulator.__exit__
def interrupted(self, *exc):
    os.kill(os.getpid(), signal.SIGTERM)
    return leave(self, *exc)
check.Emulator.__exit__ = interrupted
""")
        self.assert_ended(proc, signal.SIGTERM)
        self.assertTrue(self.text("emulator.pid"))

    def test_more_signals_while_it_ends(self):
        proc = self.begin(files=["boots", "hold"])
        self.until_asked(" uninstall ")
        proc.send_signal(signal.SIGTERM)
        self.until_asked(" emu kill")
        for signum in (signal.SIGTERM, signal.SIGHUP, signal.SIGTERM):
            proc.send_signal(signum)
        (self.here / "hold").unlink()
        self.assert_ended(proc, signal.SIGTERM)  # the first one's code
        self.assertEqual(self.text("adb.log").count(" emu kill"), 1)  # not cut short and begun again

    def test_hangup_ignored_by_the_starter(self):
        # As nohup does for a command that is to outlive its terminal.
        proc = self.begin(shell='trap "" HUP; exec "$@"')
        self.until_asked("sys.boot_completed")
        proc.send_signal(signal.SIGHUP)
        self.until_asked("sys.boot_completed", times=3)
        proc.send_signal(signal.SIGTERM)
        self.assert_ended(proc, signal.SIGTERM)

    def test_with_its_parent(self):
        shell = self.begin(shell='"$@" --end-with-parent "$$"; exit $?', files=["boots"])
        self.until_asked(" uninstall ")
        shell.kill()
        self.until("the end of the check and of its emulator", lambda: not self.living())
        self.assertEqual(self.text("code"), str(128 + signal.SIGTERM))

    def test_not_with_its_parent_unless_asked(self):
        shell = self.begin(shell='"$@"; exit $?')
        self.until_asked("sys.boot_completed")
        shell.kill()
        shell.wait(timeout=self.LIMIT)
        self.until_asked("sys.boot_completed", times=3)  # it goes on
        self.assertEqual(self.text("code"), "")
        os.kill(int(self.text("helper.pid")), signal.SIGTERM)
        self.until("the end of the check and of its emulator", lambda: not self.living())
        self.assertEqual(self.text("code"), str(128 + signal.SIGTERM))

    def test_a_parent_that_had_ended(self):
        gone = subprocess.Popen(["true"])
        gone.wait(timeout=self.LIMIT)
        self.assert_ended(self.begin("--end-with-parent", str(gone.pid)), signal.SIGTERM)
        self.assertEqual(self.text("emulator.pid"), "")  # nothing was started

    def test_handlers_only_while_main_runs(self):
        def handlers():
            return [signal.getsignal(signum) for signum in (signal.SIGTERM, signal.SIGHUP)]

        def launcher_of(apk):
            during.extend(handlers())
            raise check.SetupError("far enough")
        before, during = handlers(), []
        argv = ["android_start_check.py", "--apk", str(self.here / "app.apk"), "--work", str(self.here), "--runs", "none"]
        with mock.patch.object(check, "launcher_of", launcher_of), mock.patch.object(sys, "argv", argv), \
                mock.patch.object(check, "say", lambda text: None):
            self.assertEqual(check.main(), 2)
        self.assertEqual(handlers(), before)
        self.assertEqual(len(during), 2)
        self.assertFalse(set(during) & set(before))

    def test_stop_without_adb(self):
        # adb hangs, or is not there: the emulator is killed all the same.
        (self.here / "adb").write_text("#!/bin/sh\nexec sleep 120\n")
        run = check.run
        for adb in ("adb", "no-adb"):
            with self.subTest(adb), mock.patch.object(check, "run", lambda cmd, timeout: run(cmd, timeout=0.2)):
                proc = subprocess.Popen(["sleep", "120"], cwd=self.here, start_new_session=True)
                self.addCleanup(proc.wait)
                self.addCleanup(self.end_all)
                emu = object.__new__(check.Emulator)
                emu.adb, emu.serial, emu.proc = self.here / adb, "emulator-5600", proc
                emu.stop()
                self.assertEqual((proc.returncode, emu.proc), (-signal.SIGTERM, None))

    def given_after_the_run(self) -> list[str]:
        """The adb commands after the last of the first start's (pidof), without the device's name."""
        lines = self.text("adb.log").splitlines()
        last = max(i for i, line in enumerate(lines) if " pidof " in line)
        return [line.removeprefix("-s emulator-5600 ") for line in lines[last + 1:]]

    def test_layer_taken_off_after_the_signal(self):
        proc = self.begin(files=["boots", "passes", "installs"])
        self.until_asked(" pidof ")
        proc.send_signal(signal.SIGTERM)
        self.assert_ended(proc, signal.SIGTERM)
        self.assertEqual(self.given_after_the_run(), [f"shell {command}" for command in LAYER_OFF] + ["emu kill"])

    def test_adb_hangs_after_the_signal(self):
        proc = self.begin(files=["boots", "passes", "installs"], extra="check.ENDING_LIMIT = 2")
        self.until_asked(" pidof ")
        (self.here / "hangs").touch()
        came = time.monotonic()
        proc.send_signal(signal.SIGTERM)
        self.until_asked(" emu kill")
        took = time.monotonic() - came
        self.assert_ended(proc, signal.SIGTERM)
        # The first command had all of layer_off's time; the same limit for each would have taken 16 s.
        self.assertEqual(self.given_after_the_run(), [f"shell {LAYER_OFF[0]}", "emu kill"])
        self.assertLess(took, 8)

    def stop_refused(self, *refused: int, say=None) -> tuple[subprocess.Popen, list[int]]:
        """Emulator.stop without adb, for a process that may not be sent the signals REFUSED: the process, and the
        signals that were tried."""
        proc = subprocess.Popen(["sleep", "120"], cwd=self.here, start_new_session=True)
        self.addCleanup(proc.wait)
        self.addCleanup(self.end_all)
        killpg, tried = os.killpg, []

        def kill(group, signum):
            tried.append(signum)
            if signum in refused:
                raise PermissionError(errno.EPERM, "Operation not permitted")
            killpg(group, signum)
        emu = object.__new__(check.Emulator)
        emu.name, emu.adb, emu.serial, emu.proc = "a1", self.here / "no-adb", "emulator-5600", proc
        emu.ended = lambda timeout: check.Emulator.ended(emu, 0.1 if tried[-1] in refused else timeout)
        with mock.patch.object(os, "killpg", kill), mock.patch.object(check, "say", say or self.fail):
            emu.stop()
        self.assertIsNone(emu.proc)
        return proc, tried

    def test_stop_when_sigterm_is_refused(self):
        proc, tried = self.stop_refused(signal.SIGTERM)
        self.assertEqual((proc.returncode, tried), (-signal.SIGKILL, [signal.SIGTERM, signal.SIGKILL]))

    def test_stop_when_both_are_refused(self):
        said = []

        def closed(text):  # who read the output may have ended
            said.append(text)
            raise BrokenPipeError(errno.EPIPE, "Broken pipe")
        for say in (said.append, closed):
            said.clear()
            proc, tried = self.stop_refused(signal.SIGTERM, signal.SIGKILL, say=say)
            self.assertEqual((proc.poll(), tried), (None, [signal.SIGTERM, signal.SIGKILL]))
            self.assertEqual(said, [f"the emulator of a1 (process {proc.pid}) still runs after SIGTERM and SIGKILL"])

    def test_refused_after_the_signal(self):
        # The check's exit code stays the signal's, and its output names the emulator that is left.
        proc = self.begin(extra="""
def refused(group, signum):
    raise PermissionError(1, "Operation not permitted")
ended = check.Emulator.ended
check.Emulator.ended = lambda self, timeout: ended(self, min(timeout, 0.1))
os.killpg, check.ENDING_LIMIT = refused, 0.2
""")
        self.until_asked("sys.boot_completed")
        (self.here / "hangs").touch()
        proc.send_signal(signal.SIGTERM)
        self.assertEqual(proc.wait(timeout=self.LIMIT), 128 + signal.SIGTERM, self.text("output"))
        left = int(self.text("emulator.pid"))
        self.assertEqual(self.living(), [left])
        self.assertEqual(self.text("output").count(f"(process {left}) still runs"), 1, self.text("output"))


if __name__ == "__main__":
    unittest.main()
