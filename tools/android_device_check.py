#!/usr/bin/env python3
"""A release candidate on a real phone (xg-guh35): scripted scenes, the screen recorded, and a
verdict on what an emulator cannot see (the GPU driver's own behaviour).

    python tools/android_device_check.py --apk APK [--serial SERIAL] [--scene f13 --scene b3:0:1 ...]
        [--upscale 1,4] [--engine original,enhanced] [--disc IMAGE] [--out DIR] [--no-validation]
        [--keep] [--late-max N]

APK is a debuggable test build of the commit under test with a package of its own
(tools/build_android.sh --abi arm64-v8a --id-suffix .devicecheck): it installs beside the player's
app and never touches its data; the check refuses the release package name. On the phone
(--serial, or the one arm64 phone connected; emulators are tools/android_start_check.py's):

- the US Disc 1 image (--disc, default bin/'s Redump image) is copied into the test app's own
  storage once, and each scene starts there (the debug extras discs-dir and env, XgActivity.java);
- each scene (tools/engine_diff.py's: fields fN, selector battles bFILE:SCENE[:GEAR], the
  named statecheck scenes; default f13 and b3:0:1) runs with each engine the APK carries (or
  --engine; XG_ENGINE) at each upscale (default 1 and 4) with
  its pad script, XG_CPU_TIMING=summary and XG_QUIT_AT at its end. The check waits up to 120
  seconds for "entering kernelMain" from the tested PID (a fresh install compiles its pipelines
  first). From there it waits 45% of the scene duration (at most 30 seconds) and records 8
  seconds of the screen (screenrecord). If the wait expires, the check skips the recording.
- Each scene then runs once more at the highest upscale under the Khronos validation layer
  (work/tools/vulkan-validation-layers-android-*/<abi>/, or --layer), put in the app's data
  folder and turned on for it alone, with synchronisation validation. The check saves the three
  global GPU debug settings and four debug.vulkan.khronos_validation.* properties before changing
  any of them and restores each one afterwards. The layer slows every Vulkan call, so these runs
  skip the picture and late-rate checks and do not require the start marker.
  --no-validation leaves them out.

Any run fails if it crashes (the crash buffer), exits before its timing summary or reports Vulkan
validation errors or synchronisation hazards. Performance warnings are only counted.
A failed command, including recording or decoding, fails that run and the remaining runs continue.
Validation runs may still pass without a recording if no command failed.
Validation fails if the phone cannot set validate_sync and read it back as true, or if the
tested process reports that the Vulkan validation layer is not installed.
The check also fails if it cannot read or restore any of these values, stop the app or
uninstall it (unless --keep was given).

Runs without the validation layer must also pass the following checks.
- The check must see the tested process's start marker within 120 seconds. A later timing
  summary cannot make up for a missing marker.
- The recording must exist, be nonempty and decode to at least one frame.
- At least half the frames must show a picture. More than one partly black frame or more than
  two black flickers fail the run. A dropped frame is darker than its neighbours on both sides
  in some vertical bands while others hold (the half-black frames of xg-1r9s4), or in every
  band (a black flicker). A camera pan, a fade or a cut to a dark scene darkens the neighbours
  too and is not a dropout.
- The log must give the late-vblank count. At most --late-max vblanks (default 10) per 1000 may
  be delivered over a frame late.

The phone must stay unlocked: the check waits (up to --wait-unlock seconds) for the lock screen
to go before each run. Everything is kept in --out (default build/device-check/<time>-<model>/):
each run's recording, log and numbers, and report.json. Exit 0 when every run passes.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import time
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

RELEASE_PACKAGE = "io.github.etheraura.xgport"
ACTIVITY = "io.github.etheraura.xgport.XgActivity"
DEFAULT_SCENES = ["f13", "b3:0:1"]
DEFAULT_DISC = ROOT / "bin/Xenogears (USA) (Disc 1)/Xenogears (USA) (Disc 1).bin"
LATE_LINE = re.compile(r"cpu: vblanks delivered late: (\d+) by more than 1 ms, (\d+) by more than a frame")
SUMMARY_LINE = re.compile(r"cpu: (\d+) vblanks, mean/worst ms per vblank")
VALIDATION_ERROR = re.compile(r"Validation Error|SYNC-HAZARD|\bVUID-")
VALIDATION_PERF = re.compile(r"Validation Performance Warning|BestPractices-")
LAYER_PROPS = {"validate_sync": "true", "validate_best_practices": "false", "report_flags": "error,warn",
               "duplicate_message_limit": "5"}
GPU_SETTINGS = ("enable_gpu_debug_layers", "gpu_debug_app", "gpu_debug_layers")
START_TIMEOUT = 120
RECORD_SECONDS = 8
BANDS = 8


# ---- the recording's frames -------------------------------------------------------------------

def band_means(raw: bytes, width: int, height: int, bands: int = BANDS) -> list[list[float]]:
    """Each grey frame (width x height bytes) as the mean of its `bands` vertical bands."""
    size = width * height
    step = width // bands
    frames = []
    for at in range(0, len(raw) - size + 1, size):
        frame = raw[at:at + size]
        frames.append([sum(frame[r * width + b * step + c] for r in range(height) for c in range(step))
                       / (height * step) for b in range(bands)])
    return frames


def broken_frames(frames: list[list[float]], dark: float = 0.25, lit: float = 0.6, floor: float = 6.0,
                  span: int = 3) -> dict:
    """Frames that drop out against the frames around them: some bands dark while others hold
    (partial, the half-black frames of xg-1r9s4), or every band dark (a black flicker).

    Each frame is measured against the per-band median of the `span` frames before it and the
    `span` after it, and must be darker than both: a camera pan, a fade or a cut to a dark scene
    darkens its neighbours too, a dropped frame does not. A band counts where that reference is
    above `floor`; dark is under `dark` of it, holding at least `lit` of it."""
    count = len(frames)
    if not count:
        return {"frames": 0, "partial": [], "flicker": []}
    bands = len(frames[0])
    if all(max(f) <= floor for f in frames):
        return {"frames": count, "partial": [], "flicker": [], "unusable": True}

    def median(rows, b):
        values = sorted(r[b] for r in rows)
        return values[len(values) // 2]

    partial, flicker = [], []
    lit_frames = sum(1 for f in frames if max(f) > floor)
    for i in range(1, count - 1):
        before, after = frames[max(0, i - span):i], frames[i + 1:i + 1 + span]
        ref = [min(median(before, b), median(after, b)) for b in range(bands)]
        usable = [b for b in range(bands) if ref[b] > floor]
        if not usable:
            continue
        darks = [b for b in usable if frames[i][b] < dark * ref[b]]
        lits = [b for b in usable if frames[i][b] >= lit * ref[b]]
        if darks and lits:
            partial.append(i)
        elif darks and len(darks) == len(usable):
            flicker.append(i)
    return {"frames": count, "partial": partial, "flicker": flicker, "lit": lit_frames}


def recording_frames(video: Path) -> list[list[float]]:
    """The recording's picture area (the 4:3 picture in a landscape frame, the touch controls at its
    sides left out) as band means, through ffmpeg."""
    w, h = 64, 36
    raw = subprocess.run(["ffmpeg", "-loglevel", "error", "-i", str(video), "-vf",
                          f"crop=iw*0.56:ih*0.84:iw*0.22:ih*0.08,scale={w}:{h},format=gray",
                          "-f", "rawvideo", "-"], capture_output=True, check=True, timeout=300).stdout
    return band_means(raw, w, h)


# ---- the game's log ---------------------------------------------------------------------------

def from_pid(line: str, pid: int) -> bool:
    """The third threadtime field is the PID. Zero means the process was not found."""
    fields = line.split(maxsplit=3)
    return pid != 0 and len(fields) == 4 and fields[2] == str(pid)


def wait_for_kernel_main(log_file: Path, pid: int) -> bool:
    deadline = time.time() + START_TIMEOUT
    while time.time() < deadline:
        lines = log_file.read_text(encoding="utf-8", errors="replace").splitlines()
        if any("entering kernelMain" in line and from_pid(line, pid) for line in lines):
            return True
        time.sleep(1)
    return False


def read_log(lines: list[str], pid: int) -> dict:
    """What one run's log lines (logcat -v threadtime, any process) say about process pid."""
    own = [line for line in lines if from_pid(line, pid)]
    out = {"lines": len(own), "summary": None, "late_frame": None, "late_ms": None, "validation_errors": [],
           "validation_warnings": 0, "missing_layer": False, "fatal": []}
    for line in own:
        if (m := SUMMARY_LINE.search(line)):
            out["summary"] = int(m.group(1))
        if (m := LATE_LINE.search(line)):
            out["late_ms"], out["late_frame"] = int(m.group(1)), int(m.group(2))
        if "XG_VK_VALIDATION set but the validation layer is not installed" in line:
            out["missing_layer"] = True
        if VALIDATION_ERROR.search(line):
            text = line.split(": ", 1)[-1].strip()
            if text not in out["validation_errors"]:
                out["validation_errors"].append(text)
        elif VALIDATION_PERF.search(line):
            out["validation_warnings"] += 1
        if " F DEBUG" in line or " F libc" in line:
            out["fatal"].append(line.strip())
    for line in lines:  # the crash dump's own lines carry the dumper's pid, and name the crashed one
        if pid and f"pid: {pid}," in line and "DEBUG" in line:
            out["fatal"].append(line.strip())
    return out


def verdict(log: dict, frames: dict | None, late_max: float, validated: bool = False, *,
            started: bool = True, interrupted: bool = False) -> list[str]:
    """Why a run failed (empty: it passed). All runs must finish with a timing summary and no
    crash or validation errors. Runs without validation also need a timely start marker, decoded
    frames and a late-vblank count to pass the picture and timing checks. If a command interrupted
    the run, keep errors seen in the log without blaming the game for missing evidence."""
    why = []
    if log["fatal"]:
        why.append(f"crashed: {log['fatal'][0][-160:]}")
    elif not interrupted and log["summary"] is None:
        why.append("ended without its timing summary (killed, hung or crashed)")
    if log["validation_errors"]:
        why.append(f"{len(log['validation_errors'])} validation error(s): {log['validation_errors'][0][:200]}")
    if validated:
        if log["missing_layer"]:
            why.append("the Vulkan validation layer is not installed")
        return why
    if not started:
        if not interrupted:
            why.append(f"no 'entering kernelMain' marker from the tested process within {START_TIMEOUT} s")
    elif frames is None:
        if not interrupted:
            why.append("no recording (screen.mp4 is missing or empty)")
    elif frames["frames"] == 0:
        why.append("the recording decoded to zero frames")
    else:
        if frames.get("unusable"):
            why.append("the recording shows no picture")
        elif frames.get("lit") is not None and frames["lit"] * 2 < frames["frames"]:
            why.append(f"the recording shows a picture in {frames['lit']} of {frames['frames']} frames only")
        if len(frames["partial"]) > 1:
            why.append(f"{len(frames['partial'])} of {frames['frames']} recorded frames partly black")
        if len(frames["flicker"]) > 2:
            why.append(f"{len(frames['flicker'])} of {frames['frames']} recorded frames flicker to black")
    if log["late_frame"] is None:
        if not interrupted and log["summary"] is not None and not log["fatal"]:
            why.append("missing late-vblank count")
    elif log["summary"] and log["late_frame"] * 1000 / log["summary"] > late_max:
        why.append(f"{log['late_frame']} of {log['summary']} vblanks over a frame late")
    return why


def env_argument(env: dict) -> str:
    """The env extra: KEY=VALUE pairs joined by ';', escaped for adb's remote shell."""
    return "\\;".join(f"{k}={v}" for k, v in env.items())


# ---- the phone --------------------------------------------------------------------------------

class Phone:
    def __init__(self, serial: str):
        self.serial = serial
        sdk = Path(os.environ.get("ANDROID_HOME") or Path.home() / "Android/sdk")
        self.adb_path = shutil.which("adb") or str(sdk / "platform-tools/adb")

    def adb(self, *args, check=True, timeout=120, text=True, **kw):
        return subprocess.run([self.adb_path, "-s", self.serial, *args], capture_output=True, text=text,
                              check=check, timeout=timeout, **kw)

    def shell(self, command: str, check=False, timeout=120) -> str:
        return self.adb("shell", command, check=check, timeout=timeout).stdout.strip()

    def prop(self, name: str) -> str:
        return self.shell(f"getprop {shlex.quote(name)}")

    def locked(self) -> bool:
        return "isKeyguardShowing=true" in self.shell("dumpsys window", check=True) or \
            "mWakefulness=Awake" not in self.shell("dumpsys power", check=True)

    def wait_unlocked(self, seconds: int) -> bool:
        if not self.locked():
            return True
        model = self.prop("ro.product.model")
        print(f"  {model}: unlock it and keep the screen on (waiting up to {seconds} s)", flush=True)
        end = time.time() + seconds
        while time.time() < end:
            time.sleep(3)
            if not self.locked():
                return True
        return False

    def pid(self, package: str) -> int:
        out = self.shell(f"pidof {package}")
        return int(out.split()[0]) if out else 0

    def stop(self, package: str) -> None:
        for _ in range(6):
            self.shell(f"am force-stop {package}", check=True)
            if not self.pid(package):
                return
            time.sleep(0.5)


def layer_restore_commands(phone: Phone) -> tuple[dict[str, str], str | None]:
    """Prepare the restores only if every setting and property could be read."""
    restore = {}
    try:
        # Remove only the newline printed by the command. Spaces can be part of the value.
        for key in GPU_SETTINGS:
            value = phone.adb("shell", f"settings get global {key}", check=True).stdout.removesuffix("\n")
            if value == "null":
                restore[key] = f"settings delete global {key}"
            else:
                restore[key] = f"settings put global {key} {shlex.quote(value)}"
        for key in LAYER_PROPS:
            name = f"debug.vulkan.khronos_validation.{key}"
            value = phone.adb("shell", f"getprop {name}", check=True).stdout.removesuffix("\n")
            restore[key] = f"setprop {name} {shlex.quote(value)}"
    except (subprocess.SubprocessError, OSError):
        return {}, f"could not read {key} before validation"
    return restore, None


def set_layer_properties(phone: Phone) -> str | None:
    """Set the layer properties and say why synchronisation validation could not be confirmed."""
    for key, value in LAYER_PROPS.items():
        try:
            phone.shell(f"setprop debug.vulkan.khronos_validation.{key} {value}", check=key == "validate_sync")
        except subprocess.SubprocessError:
            return f"could not set {key} to {value}"
    try:
        sync = phone.shell("getprop debug.vulkan.khronos_validation.validate_sync", check=True)
    except subprocess.SubprocessError:
        return "could not read back validate_sync"
    if sync != "true":
        return f"validate_sync is {sync!r}, expected 'true'"
    return None


def connected_phones(adb: str) -> list[str]:
    """Serials of connected arm64 devices that are not emulators."""
    out = subprocess.run([adb, "devices"], capture_output=True, text=True, check=True).stdout
    serials = [line.split()[0] for line in out.splitlines()[1:] if line.endswith("\tdevice")]
    phones = []
    for serial in serials:
        if serial.startswith("emulator-"):
            continue
        abi = subprocess.run([adb, "-s", serial, "shell", "getprop ro.product.cpu.abi"], capture_output=True,
                             text=True).stdout.strip()
        if abi == "arm64-v8a":
            phones.append(serial)
    return phones


def apk_facts(apk: Path) -> dict:
    sdk = Path(os.environ.get("ANDROID_HOME") or Path.home() / "Android/sdk")
    tools = sorted((sdk / "build-tools").glob("*/aapt2"))
    if not tools:
        sys.exit(f"android_device_check.py: no aapt2 in {sdk / 'build-tools'}")
    out = subprocess.run([str(tools[-1]), "dump", "badging", str(apk)], capture_output=True, text=True,
                         check=True).stdout
    package = re.search(r"package: name='([^']+)'", out).group(1)
    abis = re.search(r"native-code: (.*)", out)
    with zipfile.ZipFile(apk) as z:
        enhanced = any(re.fullmatch(r"lib/[^/]+/libxenogears-enhanced-us\.so", n) for n in z.namelist())
    return {"package": package, "debuggable": "application-debuggable" in out,
            "abis": re.findall(r"'([^']+)'", abis.group(1)) if abis else [],
            "engines": ["original", "enhanced"] if enhanced else ["original"]}


# ---- one run ----------------------------------------------------------------------------------

class SceneFailure(Exception):
    """A failed step that ends this run, leaving the remaining runs to be tried."""


def scene_step(step, action, *args, **kwargs):
    try:
        return action(*args, **kwargs)
    except subprocess.TimeoutExpired as exc:
        raise SceneFailure(f"timed out trying to {step}") from exc
    except (subprocess.SubprocessError, OSError) as exc:
        raise SceneFailure(f"could not {step}") from exc


def run_scene(phone: Phone, package: str, scene: str, upscale: int, out: Path, validation: bool,
              wait_unlock: int, late_max: float, engine: str = "original") -> dict:
    import engine_diff as ed  # the scenes and their pads (statecheck's), as tools/bench.py has them

    spec = ed.scene_spec(scene, None)
    name = f"{scene.replace(':', '-')}-{upscale}x" + (f"-{engine}" if engine != "original" else "") + \
        ("-validated" if validation else "")
    run = out / name
    run.mkdir(parents=True, exist_ok=True)
    result_file = run / "result.json"
    log_file = run / "logcat.txt"
    video = run / "screen.mp4"
    remote = "/data/local/tmp/xg-check.mp4"
    files = f"/data/data/{package}/files"
    vblanks = int(spec["m"])
    env = {"XG_BIOS": "none", **spec["env"], "XG_ENGINE": engine, "XG_UPSCALE": str(upscale),
           "XG_CPU_TIMING": "summary",
           "XG_QUIT_AT": str(vblanks), "XG_PAD_SCRIPT": f"{files}/pad.txt"}
    if validation:
        env["XG_VK_VALIDATION"] = "1"

    pid, started, still = 0, False, False
    logcat = frames = None
    failed = []

    def app_pid():
        return scene_step("read the app's PID", phone.pid, package)

    def finish(step, action, *args, **kwargs):
        # Cleanup and analysis must still run if an earlier step failed.
        try:
            return scene_step(step, action, *args, **kwargs)
        except SceneFailure as exc:
            failed.append(str(exc))

    try:
        scene_step("remove the previous result.json", result_file.unlink, missing_ok=True)
        scene_step("remove the previous screen.mp4", video.unlink, missing_ok=True)
        scene_step("write the pad script", ed.write_pad, run, spec)
        scene_step("copy the pad script", phone.adb, "push", str(run / "pad.txt"), "/data/local/tmp/xg-check-pad.txt")
        scene_step("copy the pad script", phone.shell,
                   f"run-as {package} cp /data/local/tmp/xg-check-pad.txt {files}/pad.txt", check=True)
        if not scene_step("check the lock", phone.wait_unlocked, wait_unlock):
            raise SceneFailure("the phone stayed locked")
        scene_step("stop the app", phone.stop, package)
        with log_file.open("w", encoding="utf-8", errors="replace") as fh:
            logcat = scene_step("start logcat", subprocess.Popen,
                                [phone.adb_path, "-s", phone.serial, "logcat", "-T", "1", "-v", "threadtime"],
                                stdout=fh, stderr=subprocess.STDOUT)
            try:
                scene_step("start the app", phone.shell,
                           f"am start -W -n {package}/{ACTIVITY} --es discs-dir {files}/discs "
                           f"--es env {env_argument(env)}", check=True)
                time.sleep(2)
                pid = app_pid()
                # From the game's own start (pipelines compiled, the disc read): its kernelMain line,
                # then into the scene, well before its last vblank.
                started = wait_for_kernel_main(log_file, pid)
                delay = min(30.0, vblanks / 60 * 0.45)
                if started:
                    time.sleep(delay)
                    scene_step("remove the previous recording", phone.shell, f"rm -f {remote}", check=True)
                    scene_step("record the screen", phone.shell,
                               f"screenrecord --time-limit {RECORD_SECONDS} --size 1200x540 {remote}",
                               check=True, timeout=RECORD_SECONDS + 30)
                    scene_step("pull the recording", phone.adb, "pull", remote, str(video))
                    scene_step("remove the recording", phone.shell, f"rm -f {remote}", check=True)
                end = time.time() + max(30.0, vblanks / 60 * 1.5)
                if not started:
                    # Keep the same time for a late summary or crash to reach logcat even without a recording.
                    end += delay + RECORD_SECONDS
                while time.time() < end and pid and app_pid() == pid:
                    time.sleep(2)
                still = bool(pid) and app_pid() == pid
                time.sleep(1.5)
            finally:
                finish("stop logcat", logcat.terminate)
                finish("wait for logcat", logcat.wait, timeout=10)
    except SceneFailure as exc:
        failed.insert(0, str(exc))

    # Read only this run's log, even when recording or pulling failed partway through.
    lines = log_file.read_text(encoding="utf-8", errors="replace").splitlines() if logcat is not None else []
    log = read_log(lines, pid)
    if not failed and started and video.exists() and video.stat().st_size:
        decoded = finish("decode the recording", recording_frames, video)
        if decoded is not None:
            frames = broken_frames(decoded)
    failed.extend(verdict(log, frames, late_max, validated=validation, started=started, interrupted=bool(failed)))
    if still:
        failed.insert(0, f"still running {int(max(30.0, vblanks / 60 * 1.5))} s after its last vblank")
        finish("stop the app", phone.stop, package)
    result = {"run": name, "scene": scene, "upscale": upscale, "engine": engine, "validated": validation,
              "pid": pid, "vblanks": log["summary"], "late_frame": log["late_frame"],
              "validation_errors": log["validation_errors"],
              "validation_warnings": log["validation_warnings"],
              "frames": frames and {k: (len(v) if isinstance(v, list) else v) for k, v in frames.items()},
              "failed": failed}
    finish("write the result", result_file.write_text, json.dumps(result, indent=1) + "\n", encoding="utf-8")
    return result


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--apk", type=Path, required=True)
    parser.add_argument("--serial", action="append", help="a phone (repeatable; default the one arm64 phone)")
    parser.add_argument("--scene", action="append", help="a scene as tools/bench.py takes it (repeatable)")
    parser.add_argument("--upscale", default="1,4", help="upscales to run each scene at (default 1,4)")
    parser.add_argument("--engine", help="original, enhanced or both, comma-separated (default every engine "
                        "the APK carries)")
    parser.add_argument("--disc", type=Path, default=DEFAULT_DISC, help="the US Disc 1 image")
    parser.add_argument("--layer", type=Path, help="libVkLayer_khronos_validation.so for the phone's ABI")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--no-validation", action="store_true")
    parser.add_argument("--keep", action="store_true", help="leave the test app (and its disc copy) installed")
    parser.add_argument("--late-max", type=float, default=10.0, help="vblanks over a frame late per 1000")
    parser.add_argument("--wait-unlock", type=int, default=180)
    args = parser.parse_args(argv)

    facts = apk_facts(args.apk)
    package = facts["package"]
    if package == RELEASE_PACKAGE:
        sys.exit(f"android_device_check.py: {args.apk} is the player's app ({package}); build a test copy "
                 "(tools/build_android.sh --id-suffix .devicecheck)")
    if not facts["debuggable"]:
        sys.exit(f"android_device_check.py: {args.apk} is not debuggable: the check copies the disc in with run-as")
    if not args.disc.is_file():
        sys.exit(f"android_device_check.py: no disc image {args.disc}")
    sdk = Path(os.environ.get("ANDROID_HOME") or Path.home() / "Android/sdk")
    adb = shutil.which("adb") or str(sdk / "platform-tools/adb")
    serials = args.serial or connected_phones(adb)
    if len(serials) != 1 and not args.serial:
        sys.exit(f"android_device_check.py: {len(serials)} arm64 phones connected ({', '.join(serials)}): "
                 "name the ones to use with --serial")
    scenes = args.scene or DEFAULT_SCENES
    engines = [e.strip() for e in args.engine.split(",")] if args.engine else facts["engines"]
    if any(e not in facts["engines"] for e in engines):
        sys.exit(f"android_device_check.py: {args.apk} carries {', '.join(facts['engines'])}, not {args.engine}")
    upscales = [int(x) for x in args.upscale.split(",") if x.strip()]
    if not args.no_validation:
        layers = sorted(ROOT.glob("work/tools/vulkan-validation-layers-android-*/arm64-v8a/"
                                  "libVkLayer_khronos_validation.so"))
        layer = args.layer or (layers[-1] if layers else None)
        if layer is None or not layer.is_file():
            sys.exit("android_device_check.py: no validation layer (--layer, or the Android binaries of "
                     "KhronosGroup/Vulkan-ValidationLayers in work/tools/vulkan-validation-layers-android-<version>); "
                     "--no-validation runs without")

    results, ok = [], True
    for serial in serials:
        phone = Phone(serial)
        model = phone.prop("ro.product.model")
        out = args.out or ROOT / "build/device-check" / f"{time.strftime('%Y%m%d-%H%M%S')}-{model.replace(' ', '_')}"
        out.mkdir(parents=True, exist_ok=True)
        print(f"{model} ({serial}), Android {phone.prop('ro.build.version.release')} "
              f"{phone.prop('ro.build.id')}: {package}, results in {out}", flush=True)
        phone.adb("install", "-r", str(args.apk), timeout=600)
        files = f"/data/data/{package}/files"
        size = args.disc.stat().st_size
        have = phone.shell(f"run-as {package} stat -c %s {files}/discs/us1.bin")
        if have != str(size):
            print("  copying the disc image into the test app", flush=True)
            phone.adb("push", str(args.disc), "/data/local/tmp/xg-check-disc.bin", timeout=1200)
            phone.shell(f"run-as {package} mkdir -p {files}/discs && run-as {package} cp "
                        f"/data/local/tmp/xg-check-disc.bin {files}/discs/us1.bin", check=True, timeout=600)
            phone.shell("rm -f /data/local/tmp/xg-check-disc.bin")
        restore = {}
        try:
            def report(result):
                nonlocal ok
                result["device"] = model
                results.append(result)
                frames = result.get("frames") or {}
                print(f"  {'FAIL' if result['failed'] else 'ok  '} {result['run']:22s} "
                      f"vblanks {result.get('vblanks')} late>frame {result.get('late_frame')} "
                      f"frames {frames.get('frames')} partial {frames.get('partial')} flicker "
                      f"{frames.get('flicker')} validation {len(result.get('validation_errors', []))} errors, "
                      f"{result.get('validation_warnings')} warnings", flush=True)
                for why in result["failed"]:
                    print(f"       {why}", flush=True)
                ok &= not result["failed"]

            # Pictures and timing without the layer, which slows every Vulkan call.
            for engine in engines:
                for scene in scenes:
                    for upscale in upscales:
                        report(run_scene(phone, package, scene, upscale, out, False, args.wait_unlock,
                                         args.late_max, engine))
            # Then each scene once more under the layer, at the highest upscale: errors and hazards.
            if not args.no_validation:
                phone.adb("push", str(layer), "/data/local/tmp/libVkLayer_khronos_validation.so")
                phone.shell(f"run-as {package} cp /data/local/tmp/libVkLayer_khronos_validation.so .", check=True)
                phone.shell("rm -f /data/local/tmp/libVkLayer_khronos_validation.so")
                restore, problem = layer_restore_commands(phone)
                if not problem:
                    phone.shell("settings put global enable_gpu_debug_layers 1")
                    phone.shell(f"settings put global gpu_debug_app {package}")
                    phone.shell("settings put global gpu_debug_layers VK_LAYER_KHRONOS_validation")
                    problem = set_layer_properties(phone)
                if problem:
                    report({"run": "validation-setup", "validated": True, "failed": [problem]})
                else:
                    for engine in engines:
                        for scene in scenes:
                            report(run_scene(phone, package, scene, max(upscales), out, True, args.wait_unlock,
                                             args.late_max, engine))
        finally:
            failures = []

            def cleanup(step, action, *args, **kwargs):
                try:
                    action(*args, **kwargs)
                except subprocess.TimeoutExpired:
                    failures.append(f"timed out trying to {step}")
                except (subprocess.SubprocessError, OSError):
                    failures.append(f"could not {step}")

            cleanup("stop the app", phone.stop, package)
            for key, command in restore.items():
                cleanup(f"restore {key}", phone.shell, command, check=True)
            if not args.keep:
                cleanup("uninstall the app", phone.adb, "uninstall", package, check=True)
            if failures:
                report({"run": "cleanup", "validated": False, "failed": failures})
            (out / "report.json").write_text(json.dumps(results, indent=1) + "\n", encoding="utf-8")
    print(f"android_device_check: {'ok' if ok else 'FAIL'}: {sum(1 for r in results if not r['failed'])} of "
          f"{len(results)} runs passed")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
