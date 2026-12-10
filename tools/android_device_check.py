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
  its pad script, XG_CPU_TIMING=summary and XG_QUIT_AT at its end, and 8 seconds of the screen
  are recorded (screenrecord) from 45% of the way into the scene, counted from the game's
  "entering kernelMain" (a fresh install compiles its pipelines first);
- then each scene runs once more at the highest upscale under the Khronos validation layer
  (work/tools/vulkan-validation-layers-android-*/<abi>/, or --layer), put in the app's data
  folder and turned on for it alone, with synchronisation validation (the global gpu_debug_*
  settings and debug.vulkan.khronos_validation.* properties, each put back as it was at the
  end). The layer slows every Vulkan call, so these runs are judged on crashes and validation
  errors alone. --no-validation leaves them out.

A run fails on any of:
- a crash or an exit before its timing summary (the crash buffer);
- Vulkan validation errors or synchronisation hazards (performance warnings are only counted);
- frames that drop out in the recording: a frame darker than both the frames before it and those
  after it in some vertical bands while others hold (the half-black frames of xg-1r9s4), or in
  every band (a black flicker); a camera pan, a fade or a cut to a dark scene darkens the
  neighbours too and is not one. A recording with a picture in under half its frames fails too;
- more than --late-max vblanks (default 10) per 1000 delivered over a frame late.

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

def read_log(lines: list[str], pid: int) -> dict:
    """What one run's log lines (logcat -v threadtime, any process) say about process pid."""
    own = [line for line in lines if len(line.split()) > 3 and line.split()[2] == str(pid)]
    out = {"lines": len(own), "summary": None, "late_frame": None, "late_ms": None, "validation_errors": [],
           "validation_warnings": 0, "fatal": []}
    for line in own:
        if (m := SUMMARY_LINE.search(line)):
            out["summary"] = int(m.group(1))
        if (m := LATE_LINE.search(line)):
            out["late_ms"], out["late_frame"] = int(m.group(1)), int(m.group(2))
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


def verdict(log: dict, frames: dict | None, late_max: float, validated: bool = False) -> list[str]:
    """Why a run failed (empty: it passed). A validated run (the layer slows every Vulkan call) is
    judged on crashes and validation errors alone; the others on their pictures and timing too."""
    why = []
    if log["fatal"]:
        why.append(f"crashed: {log['fatal'][0][-160:]}")
    elif log["summary"] is None:
        why.append("ended without its timing summary (killed, hung or crashed)")
    if log["validation_errors"]:
        why.append(f"{len(log['validation_errors'])} validation error(s): {log['validation_errors'][0][:200]}")
    if validated:
        return why
    if frames is not None:
        if frames.get("unusable"):
            why.append("the recording shows no picture")
        elif frames.get("lit") is not None and frames["lit"] * 2 < frames["frames"]:
            why.append(f"the recording shows a picture in {frames['lit']} of {frames['frames']} frames only")
        if len(frames["partial"]) > 1:
            why.append(f"{len(frames['partial'])} of {frames['frames']} recorded frames partly black")
        if len(frames["flicker"]) > 2:
            why.append(f"{len(frames['flicker'])} of {frames['frames']} recorded frames flicker to black")
    if log["summary"] and log["late_frame"] is not None and log["late_frame"] * 1000 / log["summary"] > late_max:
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
        return "isKeyguardShowing=true" in self.shell("dumpsys window") or \
            "mWakefulness=Awake" not in self.shell("dumpsys power")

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
            self.shell(f"am force-stop {package}")
            if not self.pid(package):
                return
            time.sleep(0.5)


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

def run_scene(phone: Phone, package: str, scene: str, upscale: int, out: Path, validation: bool,
              wait_unlock: int, late_max: float, engine: str = "original") -> dict:
    import engine_diff as ed  # the scenes and their pads (statecheck's), as tools/bench.py has them

    spec = ed.scene_spec(scene, None)
    name = f"{scene.replace(':', '-')}-{upscale}x" + (f"-{engine}" if engine != "original" else "") + \
        ("-validated" if validation else "")
    run = out / name
    run.mkdir(parents=True, exist_ok=True)
    ed.write_pad(run, spec)
    files = f"/data/data/{package}/files"
    phone.adb("push", str(run / "pad.txt"), "/data/local/tmp/xg-check-pad.txt")
    phone.shell(f"run-as {package} cp /data/local/tmp/xg-check-pad.txt {files}/pad.txt", check=True)
    vblanks = int(spec["m"])
    env = {"XG_BIOS": "none", **spec["env"], "XG_ENGINE": engine, "XG_UPSCALE": str(upscale),
           "XG_CPU_TIMING": "summary",
           "XG_QUIT_AT": str(vblanks), "XG_PAD_SCRIPT": f"{files}/pad.txt"}
    if validation:
        env["XG_VK_VALIDATION"] = "1"
    if not phone.wait_unlocked(wait_unlock):
        return {"run": name, "failed": ["the phone stayed locked"]}
    phone.stop(package)
    log_file = run / "logcat.txt"
    video = run / "screen.mp4"
    pid, still = 0, False
    with open(log_file, "w", encoding="utf-8", errors="replace") as fh:
        logcat = subprocess.Popen([phone.adb_path, "-s", phone.serial, "logcat", "-T", "1", "-v", "threadtime"],
                                  stdout=fh, stderr=subprocess.STDOUT)
        try:
            phone.shell(f"am start -W -n {package}/{ACTIVITY} --es discs-dir {files}/discs "
                        f"--es env {env_argument(env)}", check=True)
            time.sleep(2)
            pid = phone.pid(package)
            # From the game's own start (pipelines compiled, the disc read): its kernelMain line,
            # then into the scene, well before its last vblank.
            started = time.time() + 120
            while time.time() < started and "entering kernelMain" not in log_file.read_text(errors="replace"):
                time.sleep(1)
            time.sleep(min(30.0, vblanks / 60 * 0.45))
            phone.shell(f"screenrecord --time-limit {RECORD_SECONDS} --size 1200x540 /data/local/tmp/xg-check.mp4",
                        timeout=RECORD_SECONDS + 30)
            phone.adb("pull", "/data/local/tmp/xg-check.mp4", str(video))
            phone.shell("rm -f /data/local/tmp/xg-check.mp4")
            end = time.time() + max(30.0, vblanks / 60 * 1.5)
            while time.time() < end and pid and phone.pid(package) == pid:
                time.sleep(2)
            still = bool(pid) and phone.pid(package) == pid
            time.sleep(1.5)
        finally:
            logcat.terminate()
            logcat.wait(timeout=10)
    lines = log_file.read_text(encoding="utf-8", errors="replace").splitlines()
    log = read_log(lines, pid)
    frames = broken_frames(recording_frames(video)) if video.exists() and video.stat().st_size else None
    failed = verdict(log, frames, late_max, validated=validation)
    if still:
        failed.insert(0, f"still running {int(max(30.0, vblanks / 60 * 1.5))} s after its last vblank")
        phone.stop(package)
    result = {"run": name, "scene": scene, "upscale": upscale, "engine": engine, "validated": validation, "pid": pid, "vblanks": log["summary"],
              "late_frame": log["late_frame"], "validation_errors": log["validation_errors"],
              "validation_warnings": log["validation_warnings"],
              "frames": frames and {k: (len(v) if isinstance(v, list) else v) for k, v in frames.items()},
              "failed": failed}
    (run / "result.json").write_text(json.dumps(result, indent=1) + "\n", encoding="utf-8")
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
        saved_settings = {k: phone.shell(f"settings get global {k}") for k in GPU_SETTINGS}
        saved_props = {k: phone.prop(f"debug.vulkan.khronos_validation.{k}") for k in LAYER_PROPS}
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
                phone.shell("settings put global enable_gpu_debug_layers 1")
                phone.shell(f"settings put global gpu_debug_app {package}")
                phone.shell("settings put global gpu_debug_layers VK_LAYER_KHRONOS_validation")
                for key, value in LAYER_PROPS.items():
                    phone.shell(f"setprop debug.vulkan.khronos_validation.{key} {value}")
                for engine in engines:
                    for scene in scenes:
                        report(run_scene(phone, package, scene, max(upscales), out, True, args.wait_unlock,
                                         args.late_max, engine))
        finally:
            phone.stop(package)
            for key, value in saved_settings.items():
                if value in ("", "null"):
                    phone.shell(f"settings delete global {key}")
                else:
                    phone.shell(f"settings put global {key} {shlex.quote(value)}")
            for key, value in saved_props.items():
                phone.shell(f"setprop debug.vulkan.khronos_validation.{key} {shlex.quote(value) if value else chr(39) * 2}")
            if not args.keep:
                phone.adb("uninstall", package, check=False)
        (out / "report.json").write_text(json.dumps(results, indent=1) + "\n", encoding="utf-8")
    print(f"android_device_check: {'ok' if ok else 'FAIL'}: {sum(1 for r in results if not r['failed'])} of "
          f"{len(results)} runs passed")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
