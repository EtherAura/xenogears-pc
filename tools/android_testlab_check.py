#!/usr/bin/env python3
"""A player's first start on real phones in Firebase Test Lab, one per GPU family (xg-c4lww).

    python tools/android_testlab_check.py --apk APP-arm64-v8a.apk [--project PROJECT]
        [--device MODEL,VERSION ...] [--work DIR] [--timeout SECONDS]
        [--gpu-tests | --gpu-defaults | --transition-tests]
        [--results gs://BUCKET/FOLDER/]

The emulators of tools/android_start_check.py draw in software (Lavapipe), so a GPU driver's own
behaviour never shows there: a release once lost the GPU at the setup screen on every phone with a
Mali-G715 (GitHub #16, xg-c4lww), and nothing had started it on one. This starts the arm64-v8a APK
on Test Lab's phones as a player's first start (Robo starts it from the launcher: no options, no
disc), and a Robo script (robo_script) presses Back on the system's folder picker the app opens,
then takes raw screenshots into /data/local/tmp (pulled into the results) SHOT_WAITS seconds apart
while the game runs. Each phone passes when:
  - the app saw the picker close without a choice (XgActivity's "disc folder: none chosen"), so
    the app was in front for the screenshots;
  - the game opened its window (port/src/gpu/present.c's "present: window ") and drew its setup
    screen (the menu's "ui: settings menu open");
  - the last screenshot is not black (android_start_check.lit_share at least LIT_MIN), as in the
    emulators' first start (xg-xkgl7);
  - the graphics device was not lost (vk.c's line) and the app did not crash
    (android_start_check.crashes) or show its crash report.
The seconds from the picker's close to the setup screen are reported for each phone: a first start
(no pipeline cache yet) compiles what the setup screen draws with before its first picture, under
the app's Preparing screen, and the rest beside it (port/src/gpu/vk.c, xg-kdpyg): measured at 2 to
3 s on these three phones, where compiling everything first had taken 11, 13 and 48 s; over SLOW
seconds is named slow, not failed. No disc is used: no game data leaves this machine.

The default phones (DEFAULT_DEVICES): a Mali-G715 (Pixel 10a), a current Adreno (Galaxy S22 Ultra)
and an older Adreno whose driver is below Vulkan 1.3 (Galaxy A23 5G: the path of vk_compat.c).
Each is one of the project's daily test runs (Spark: five physical a day per project). The project
is --project, else XG_FTL_PROJECT, else gcloud's own; gcloud's configuration chooses the account
(CLOUDSDK_ACTIVE_CONFIG_NAME). Logs, screenshots (PNG) and report.json go to --work (default
build/android/testlab/<time>). In report.json a model requested at one API level keeps its model
name as the key. For a model requested at several levels, each key is MODEL,VERSION as in --device.
Once collection starts, report.json records every requested phone and version. A missing results
folder is a judged failure ("no results" in problems). If a storage command fails, the affected
phones have collection_error in place of problems and are not judged. A failed listing affects
every phone. A failed copy affects only that phone and collection continues with the others.
To collect a completed run again, use --results with its Cloud Storage folder, the same APK,
phones and test mode. This reads the stored results without submitting another test. If the
watcher stopped, the "Raw results" link in gcloud.txt names the bucket and folder after /storage/browser/.

--gpu-tests runs the port's GPU tests on the phones instead (default: the Pixel 10a alone), from an
APK built with them (tools/build_android.sh --gpu-tests): Test Lab's game loop starts the app's
XgGpuTestActivity once per scenario (GPU_SCENARIOS), which runs each test program as from a shell
and logs its lines under the tag "xg-gputest". Scenario 1 turns robust buffer and image access off
(XG_VK_ROBUST=0), so a read past a buffer's end that the driver does not forgive faults there
(GitHub #16 on Mali); scenario 2 runs them with robust access as the game sets it. A phone passes
when both scenarios ran to their end, every test packed in the APK exited 0 and the device was
never lost. A test that fails with robust access off alone is named. No disc: the tests draw their own primitives.
--gpu-defaults runs every packed GPU test in scenario 2 alone, with the game's robust access setting.
Use the same flag with --results to check a saved scenario 2 run.
With tools/build_android.sh --gpu-tests=bench, find timings in report.json under each scenario's
renderbench, by program. Wall percentiles are milliseconds per offscreen frame including the fence.
GPU pass timing is optional. Neither timing measures game speed or display pacing.
--transition-tests runs just transitiontest on the Pixel 7 by default. Scenarios 3–8 compare
the game's default robust access against robust access off with several Vulkan paths and dump ranges.

The same phone model and Android API level can have different Vulkan versions. The summary and
report.json include the selected GPU's Vulkan API version, raw driver version and Android build ID
when logged. The driver's version encoding depends on its vendor.

Exit 0 when every phone passed, 1 when collection finished and a phone failed, 2 when the check
could not run (no gcloud, no APK, TEST_QUOTA_EXCEEDED or a failed submission) or collection
was incomplete, even if another phone failed. For a finished matrix (gcloud status 0, 10 or 15),
each phone's own results determine its verdict.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import time
import zipfile
from collections import Counter
from pathlib import Path
from uuid import uuid4

sys.path.insert(0, str(Path(__file__).resolve().parent))
import android_start_check as asc  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
GCLOUD_HOME = Path.home() / ".local" / "share" / "google-cloud-sdk" / "bin"
# gcloud finished the matrix with a pass (0), failed tests (10) or an inconclusive outcome (15).
FINISHED_MATRIX_STATUSES = (0, 10, 15)
# (model, Android API level): a GPU family each. Test Lab's catalog: gcloud firebase test android models list.
DEFAULT_DEVICES = (
    ("stallion", "36"),  # Pixel 10a: Mali-G715 (Tensor G4), the GPU of GitHub #16
    ("b0q", "36"),       # Galaxy S22 Ultra: Adreno 730, Vulkan 1.3
    ("a23xq", "34"),     # Galaxy A23 5G: Adreno 619, a driver below Vulkan 1.3
)
START_WAIT = 8       # seconds from Robo's start of the app to Back on the picker
SHOT_WAITS = (20, 40)  # seconds before each screenshot, the first counted from Back (the last is judged)
RUN_WAIT = 15        # seconds the game then runs on, watched for a lost device or a crash
TIMEOUT = 240        # seconds Test Lab gives each phone (Robo's steps wait for the app to idle; its own
                     # crawl fills what the script leaves)
SLOW = 20            # seconds from the picker's close to the setup screen above which a start is named slow
PULL_DIR = "/data/local/tmp/xgcheck"
SHOTS = tuple(f"shown-{i + 1}.raw" for i in range(len(SHOT_WAITS)))
PICKER_CLOSED = "disc folder: none chosen"  # XgActivity.onActivityResult, the picker closed with no choice
WINDOW = "present: window "
SETUP_SHOWN = "ui: settings menu open"  # the setup screen's first frame (port/src/ui/menu.cpp)
LOST = "the graphics device was lost"
REPORT_PROCESS = ":report"  # CrashReportActivity's process (AndroidManifest.xml): the app showed its crash report
# --gpu-tests (XgGpuTestActivity, port/android/app/src/gputests): the phones, the game loop's scenarios
# (1: robust access off, 2: as the game sets it) and the time Test Lab gives each phone for both.
GPU_TEST_DEVICES = (("stallion", "36"),)
GPU_SCENARIOS = (1, 2)
GPU_TEST_TIMEOUT = 1800
TRANSITION_DEVICES = (("panther", "33"),)
TRANSITION_SCENARIOS = (3, 4, 5, 6, 7, 8)
TRANSITION_TIMEOUT = 600
GPU_TAG = "xg-gputest"


def robo_script() -> list[dict]:
    """The Robo script, after Robo's own start of the app from the launcher: Back on the picker, the
    screenshot, the game left running. Each shell command is one event (Robo passes no shell: no ';'
    or '>')."""
    events = [
        {"eventType": "WAIT", "delayTime": START_WAIT * 1000},
        {"eventType": "PRESSED_BACK"},
        {"eventType": "ADB_SHELL_COMMAND", "command": f"mkdir -p {PULL_DIR}"},
    ]
    for wait, shot in zip(SHOT_WAITS, SHOTS):
        events.append({"eventType": "WAIT", "delayTime": wait * 1000})
        events.append({"eventType": "ADB_SHELL_COMMAND", "command": f"screencap {PULL_DIR}/{shot}"})
    events.append({"eventType": "WAIT", "delayTime": RUN_WAIT * 1000})
    return events


def parse_device(text: str) -> tuple[str, str]:
    model, _, version = text.partition(",")
    version = version.removeprefix("version=")
    if not model or not version.isdigit():
        raise asc.SetupError(f"--device {text}: MODEL,VERSION (an API level), e.g. stallion,36")
    return model, version


def results_url(output: str) -> str | None:
    """The results folder (gs://...) gcloud names in its output."""
    m = re.search(r"storage/browser/([^\s\]]+)", output)
    return "gs://" + m.group(1).rstrip("/") + "/" if m else None


def stamp(line: str) -> float | None:
    """A logcat line's time of day in seconds (threadtime: MM-DD HH:MM:SS.mmm)."""
    m = re.match(r"\S+\s+(\d+):(\d+):(\d+\.\d+)\s", line)
    return int(m.group(1)) * 3600 + int(m.group(2)) * 60 + float(m.group(3)) if m else None


def setup_markers(log: str) -> dict[str, float]:
    """First occurrence of each startup marker in the first game process, in log order.
    Robo can relaunch the app during a single test, or reopen a menu it already drew."""
    pid = None
    markers = {}
    for line in log.splitlines():
        for marker in (PICKER_CLOSED, WINDOW, SETUP_SHOWN):
            if marker in markers or marker not in line:
                continue
            match = asc.LINE.match(line)
            if not match or match[4] not in ("xenogears", "xgport") or marker not in match[5]:
                continue
            at = stamp(line)
            if at is None:
                continue
            if pid is None:
                pid = match[1]
            if match[1] == pid:
                markers[marker] = at
                if len(markers) == 3:
                    return markers
    return markers


def first_picture(log: str) -> float | None:
    """Seconds from picker close to the first setup frame, only if it came after close."""
    times = setup_markers(log)
    order = list(times)
    if PICKER_CLOSED not in times or SETUP_SHOWN not in times or order.index(SETUP_SHOWN) < order.index(PICKER_CLOSED):
        return None
    return (times[SETUP_SHOWN] - times[PICKER_CLOSED]) % 86400  # across midnight


def under_picker(log: str) -> float | None:
    """Seconds from window to first setup frame if the picker was still open."""
    order = []
    times = setup_markers(log)
    for marker in times:
        if marker == PICKER_CLOSED:
            break
        order.append(marker)
    if order != [WINDOW, SETUP_SHOWN]:
        return None
    return (times[SETUP_SHOWN] - times[WINDOW]) % 86400


def judge(log: str, package: str, lit: float | None) -> list[str]:
    """What failed on one phone, from its logcat and its last screenshot's lit share (None: no shot)."""
    problems = []
    pids = asc.app_pids(log, package)
    problems += asc.crashes(log, package, pids)
    if re.search(rf"Start proc \d+:{re.escape(package + REPORT_PROCESS)}/", log):
        problems.append("the app showed its crash report")
    if LOST in log:
        problems.append("the graphics device was lost")
    times = setup_markers(log)
    if PICKER_CLOSED not in times:
        problems.append("the app never saw the folder picker close (Back did not reach it, or the app was gone)")
    if WINDOW not in times:
        problems.append("the game did not open its window")
    elif SETUP_SHOWN not in times:
        problems.append("the setup screen never drew")
    if lit is None:
        problems.append("no screenshot")
    elif lit < asc.LIT_MIN:
        problems.append(f"the screen is black {sum(SHOT_WAITS)} s after Back on the picker ({lit:.1%} lit)")
    return problems


def gpu_programs(apk: Path, transitions: bool) -> set[str]:
    """Check the arm64 programs the activity can run before spending a phone run."""
    with zipfile.ZipFile(apk) as z:
        programs = {m[1] for path in z.namelist() if (m := re.fullmatch(r"lib/arm64-v8a/libxgtest_([^/]+)\.so", path))}
    if transitions:
        programs &= {"transitiontest"}
    if not programs:
        raise asc.SetupError(f"{apk.name} lacks the requested arm64 GPU tests (build with --gpu-tests)")
    return programs


def gpu_test_lines(log: str) -> list[str]:
    """XgGpuTestActivity's lines in a logcat, without logcat's prefix."""
    return [m.group(1) for m in re.finditer(rf"^.*\s[VDIWEF] {re.escape(GPU_TAG)}\s*: (.*)$", log, re.M)]


def graphics_info(log: str, tests: bool) -> dict[str, str]:
    """Match the selected GPU to its enumeration line. Device zero need not be the one in use."""
    if tests:
        lines = gpu_test_lines(log)
        messages = [t.partition(": ")[2] for t in lines]  # remove the test program's name
    else:
        lines = messages = [msg for _, tag, msg in asc.parse(log) if tag == "xenogears"]
    build = next((t.removeprefix("Android build ") for t in lines if t.startswith("Android build ")), "")
    if not build:
        # Stock APKs and older test builds can still identify the OS build in a crash dump.
        match = re.search(r"\bF DEBUG\s*: Build fingerprint: '[^'\n]+?:[^/\n]+/([^/'\s]+)/", log)
        build = match[1] if match else ""
    prefix = "vulkan: using "
    using = next((t for t in messages if t.startswith(prefix)), "")
    selected = using.removeprefix(prefix)
    # Only the selected device logs its driver. This can be the last line before
    # a failed vkCreateDevice, when there is no "using" line yet.
    drivers = {(m[1], m[2]) for t in messages
               if (m := re.fullmatch(r"vulkan: driver (0x[0-9a-f]{8}) for (.+)", t))
               and (not selected or selected == m[2] or selected.startswith(m[2] + ", "))}
    driver = ""
    if len(drivers) == 1:
        driver, name = drivers.pop()
        if not selected:
            selected = name
    versions = {m[2] for t in messages
                if (m := re.match(r"vulkan: device \d+: (.+), Vulkan (\d+\.\d+)\b", t))
                and (selected == m[1] or selected.startswith(m[1] + ", "))}
    # Keep the existing GPU field's format for readers of older reports.
    return {"gpu": selected if tests else using or selected,
            "vulkan_version": next(iter(versions)) if len(versions) == 1 else "",
            "driver_version": driver, "android_build": build}


def render_sample(text: str) -> dict | None:
    """One complete renderbench line. A missing timestamp is different from zero time."""
    m = re.fullmatch(
        r"renderbench pass=(\d+) scale=(\d+) frames=(\d+) hash=([0-9a-f]{8}) "
        r"wall_ms_mean=(\d+\.\d+) p50=(\d+\.\d+) p95=(\d+\.\d+) p99=(\d+\.\d+) "
        r"over_16ms67=(\d+) gpu_samples=(\d+)(?: gpu_pass_ms_mean=(\d+\.\d+))?(?: rgb=([0-9a-f]{8}))?", text)
    if not m:
        return None
    frames, over, valid = int(m[3]), int(m[9]), int(m[10])
    if not frames or max(over, valid) > frames or bool(valid) != bool(m[11]):
        return None
    return {"pass": int(m[1]), "scale": int(m[2]), "frames": frames, "hash": m[4], "rgb": m[12],
            "wall_ms_mean": float(m[5]), "wall_ms_p50": float(m[6]), "wall_ms_p95": float(m[7]),
            "wall_ms_p99": float(m[8]), "over_60hz_budget": over, "gpu_samples": valid,
            "gpu_pass_ms_mean": float(m[11]) if valid else None}


def gpu_tests(log: str) -> dict[int, dict]:
    """Each scenario's first attempt from logcat, with later attempts in "repeats" if any.
    Each attempt records robust access, tests by name, failure tails, done, lost and the summary
    if seen. On conflicting results, "conflicts" lists the outcomes by program in log order
    and "tests" and "tails" keep the first failure and its output."""
    scenarios: dict[int, dict] = {}
    current = None
    output: dict[str, list[str]] = {}
    for text in gpu_test_lines(log):
        m = re.match(r"scenario (\d+): robust access (.*)$", text)
        if m:
            number = int(m[1])
            current = {"robust": m[2], "tests": {}, "tails": {}, "done": False, "lost": False}
            if number in scenarios:
                scenarios[number].setdefault("repeats", []).append(current)
            else:
                scenarios[number] = current
            output = {}
            continue
        if current is None:
            continue
        m = re.match(r"scenario (\d+): (\d+) passed, (\d+) failed", text)
        if m:
            if int(m[1]) == number:
                current["done"] = True
                current["summary"] = {"passed": int(m[2]), "failed": int(m[3])}
            continue
        name, _, rest = text.partition(": ")
        if rest.startswith("renderbench pass="):
            samples = current.setdefault("renderbench", {}).setdefault(name, [])
            if (sample := render_sample(rest)) is not None:
                samples.append(sample)
        m = re.match(r"(exit -?\d+|timed out after \d+ s|not started: .*|interrupted) \(\d+\.\d s\)$", rest)
        if m:
            outcome = m[1]
            previous = current["tests"].get(name)
            tail = output.pop(name, [])[-5:]
            if previous is not None and previous != outcome:
                outcomes = current.setdefault("conflicts", {}).setdefault(name, [previous])
                if outcome not in outcomes:
                    outcomes.append(outcome)
            if previous is None or previous == "exit 0":
                current["tests"][name] = outcome
                if outcome != "exit 0":
                    current["tails"][name] = tail
            continue
        output.setdefault(name, []).append(rest)
        if LOST in rest:
            current["lost"] = True
    return scenarios


def gpu_attempts(scenarios: dict[int, dict], number: int) -> list[dict]:
    """All starts of one scenario in log order."""
    first = scenarios.get(number)
    return [first, *first.get("repeats", [])] if first is not None else []


def judge_gpu_tests(scenarios: dict[int, dict], expected: tuple[int, ...] = GPU_SCENARIOS,
                    programs: set[str] | None = None) -> list[str]:
    """What failed on one phone's GPU tests."""
    problems = []
    for number in expected:
        attempts = gpu_attempts(scenarios, number)
        if not attempts:
            problems.append(f"scenario {number} never started")
        if len(attempts) > 1:
            problems.append(f"scenario {number} was repeated")
        for sc in attempts:
            if not sc["tests"]:
                problems.append(f"scenario {number} ran no test (an APK without --gpu-tests?)")
            elif programs is not None:
                missing = programs - sc["tests"].keys()
                if missing:
                    problems.append(f"scenario {number} missing results for {', '.join(sorted(missing))}")
            for name, outcomes in sc.get("conflicts", {}).items():
                problems.append(f"scenario {number}: conflicting results for {name} ({', '.join(outcomes)})")
            failed = [f"{name} ({outcome})" for name, outcome in sc["tests"].items() if outcome != "exit 0"]
            if failed:
                problems.append(f"scenario {number} (robust access {sc['robust']}): failed {', '.join(failed)}")
            # A successful process exit can survive lost logcat lines. Require both sweeps,
            # without making the speed of this particular phone a correctness gate.
            timings = sc.get("renderbench", {})
            for name, outcome in sc["tests"].items():
                if outcome == "exit 0" and (name == "renderbench" or name in timings):
                    rows = timings.get(name, [])
                    order = [(r["pass"], r["scale"]) for r in rows]
                    if order != [(1, 1), (1, 2), (1, 4), (2, 4), (2, 2), (2, 1)]:
                        problems.append(f"scenario {number}: incomplete or repeated timings for {name}")
                    elif len({r["frames"] for r in rows}) != 1 or any(
                            (a["hash"], a["rgb"]) != (b["hash"], b["rgb"]) for a, b in zip(rows[:3], reversed(rows))):
                        problems.append(f"scenario {number}: inconsistent benchmark runs for {name}")
            if sc["lost"]:
                problems.append(f"scenario {number}: the graphics device was lost")
            if not sc["done"]:
                problems.append(f"scenario {number} did not finish (Test Lab's timeout, or the activity ended)")
            elif sc["summary"] != {"passed": len(sc["tests"]) - len(failed), "failed": len(failed)}:
                problems.append(f"scenario {number} summary disagrees with the logged test results")
    off, on = gpu_attempts(scenarios, 1), gpu_attempts(scenarios, 2)
    if 1 in expected and 2 in expected and off and on:
        failures = [name for sc in off for name, outcome in sc["tests"].items() if outcome != "exit 0"]
        only = [name for name in dict.fromkeys(failures) if all(sc["tests"].get(name) == "exit 0" for sc in on)]
        if only:
            problems.append(f"failed with robust access off alone: {', '.join(only)}")
    return problems


def device_folders(listing: list[str], devices: list[tuple[str, str]]) -> dict[tuple[str, str], str]:
    """Each phone's results folder (gs://.../<model>-<version>-<locale>-<orientation>/) among the
    objects `gcloud storage ls -r` lists."""
    found = {}
    for model, version in devices:
        pattern = re.compile(rf"^(gs://.*/{re.escape(model)}-{re.escape(version)}-[^/]+/)")
        for item in listing:
            m = pattern.match(item)
            if m:
                found[model, version] = m.group(1)
                break
    return found


def gcloud() -> str:
    found = shutil.which("gcloud") or (str(GCLOUD_HOME / "gcloud") if (GCLOUD_HOME / "gcloud").exists() else None)
    if found is None:
        raise asc.SetupError("no gcloud (the Google Cloud SDK)")
    return found


def run(cmd: list[str], timeout: float) -> subprocess.CompletedProcess:
    return subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=timeout)


def storage(g: str, *args: str, out: Path | None = None) -> str:
    """Only a successful storage command can supply evidence for a phone."""
    operation = "gcloud storage " + " ".join(args)
    cmd = [g, "storage", *args]
    if out is not None:
        cmd.append(str(out))
    try:
        result = run(cmd, 300)
    except OSError as exc:
        raise asc.SetupError(f"{operation}: {exc}") from exc
    except subprocess.TimeoutExpired as exc:
        reason, detail = f"timed out after {exc.timeout} s", exc.stderr
    else:
        if result.returncode == 0:
            return result.stdout
        reason, detail = f"exit {result.returncode}", result.stderr or result.stdout
    if isinstance(detail, bytes):  # TimeoutExpired can carry bytes even in text mode.
        detail = detail.decode(errors="replace")
    tail = (detail or "").strip()[-300:]
    raise asc.SetupError(f"{operation}: {reason}" + (f": {tail}" if tail else ""))


def fetch(g: str, url: str, out: Path) -> Path:
    """Keep partial copies and files from a previous run in --work out of the judgement."""
    out.parent.mkdir(parents=True, exist_ok=True)
    part = out.with_name(f"{out.name}.{uuid4().hex}.part")
    try:
        storage(g, "cp", url, out=part)
        if not part.is_file():
            raise asc.SetupError(f"gcloud storage cp {url}: no file downloaded")
        return part.replace(out)
    finally:
        part.unlink(missing_ok=True)


def screenshots(g: str, listing: list[str], prefix: str, here: Path) -> list[float | None]:
    lits = []
    for shot in SHOTS:
        shot_url = next((p for p in listing if p.startswith(prefix) and p.endswith("/" + shot)), None)
        raw = fetch(g, shot_url, here / shot).read_bytes() if shot_url is not None else b""
        lits.append(asc.lit_share(raw))
        png = asc.png_of(raw)
        if png is not None:
            (here / shot.replace(".raw", ".png")).write_bytes(png)
    return lits


def results_folder(value: str) -> str:
    if not re.fullmatch(r"gs://[a-z0-9._-]+/[A-Za-z0-9._-]+(?:/[A-Za-z0-9._-]+)*/?", value):
        raise argparse.ArgumentTypeError("expected a results folder such as gs://bucket/xg-testlab-123/")
    return value.rstrip("/") + "/"


def submit(g: str, a: argparse.Namespace, devices: list[tuple[str, str]], expected: tuple[int, ...],
           run_id: str) -> str | None:
    cmd = [g, "firebase", "test", "android", "run", "--app", str(a.apk), "--timeout", f"{a.timeout}s", "--format", "json",
           "--results-dir", f"xg-testlab-{run_id}"]
    if expected:
        cmd += ["--type", "game-loop", "--scenario-numbers", ",".join(str(n) for n in expected)]
    else:
        script = a.work / "robo.json"
        script.write_text(json.dumps(robo_script(), indent=1))
        cmd += ["--type", "robo", "--robo-script", str(script), "--directories-to-pull", PULL_DIR]
    if a.project:
        cmd += ["--project", a.project]
    for model, version in devices:
        cmd += ["--device", f"model={model},version={version},locale=en,orientation=landscape"]
    # Keep the results link even if the client stops while the phones are still running.
    receipt = a.work / "gcloud.txt"
    asc.say(f"following the test in {receipt}")
    with receipt.open("w") as out:
        try:
            result = subprocess.run(cmd, stdout=out, stderr=subprocess.STDOUT, timeout=3600)
        except OSError as exc:
            asc.say(f"cannot run: could not start gcloud ({exc})")
            return None
        except subprocess.TimeoutExpired:
            asc.say(f"stopped waiting for Test Lab. Check {receipt} and use --results when the run finishes")
            return None
    output = receipt.read_text(errors="replace")
    if "TEST_QUOTA_EXCEEDED" in output:
        asc.say("cannot run: the project's daily Test Lab quota is spent (TEST_QUOTA_EXCEEDED)")
        return None
    url = results_url(output)
    tail = output.strip()[-300:]
    if result.returncode not in FINISHED_MATRIX_STATUSES:
        message = f"cannot run: gcloud exited with status {result.returncode}, see {receipt}"
        if tail:
            message += f"\n{tail}"
        if url:
            message += f"\nUse --results {url} to read any partial results."
        asc.say(message)
        return None
    if url is None:
        asc.say(f"cannot run: gcloud gave no results ({tail})")
        return None
    return url


def main() -> int:
    run_id = time.strftime("%Y%m%d-%H%M%S") + "-" + uuid4().hex[:8]
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--apk", required=True, type=Path, help="the arm64-v8a APK")
    ap.add_argument("--project", default=os.environ.get("XG_FTL_PROJECT"),
                    help="the Firebase project (default XG_FTL_PROJECT, else gcloud's)")
    ap.add_argument("--device", action="append", default=[], metavar="MODEL,VERSION",
                    help="a phone and its API level (repeatable; default: "
                         + " ".join(f"{m},{v}" for m, v in DEFAULT_DEVICES) + ")")
    ap.add_argument("--work", type=Path, default=ROOT / "build" / "android" / "testlab" / run_id)
    ap.add_argument("--results", type=results_folder, metavar="gs://BUCKET/FOLDER/",
                    help="read an existing Test Lab run without submitting a new one")
    ap.add_argument("--timeout", type=int, help=f"seconds Test Lab gives each phone (default {TIMEOUT}; "
                                               f"{GPU_TEST_TIMEOUT} for the GPU suite, {TRANSITION_TIMEOUT} for transitions)")
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--gpu-tests", dest="gpu_scenarios", action="store_const", const=GPU_SCENARIOS,
                      help="run all tests in a tools/build_android.sh --gpu-tests APK with robust access off "
                           "and with the game's settings (scenarios 1 and 2)")
    mode.add_argument("--gpu-defaults", dest="gpu_scenarios", action="store_const", const=(2,),
                      help="run all GPU tests with the game's settings alone (scenario 2)")
    mode.add_argument("--transition-tests", action="store_true",
                      help="run just the transition test with different Vulkan paths from the same GPU-test APK")
    a = ap.parse_args()
    if a.transition_tests:
        default_devices, expected, default_timeout = TRANSITION_DEVICES, TRANSITION_SCENARIOS, TRANSITION_TIMEOUT
    elif a.gpu_scenarios:
        default_devices, expected, default_timeout = GPU_TEST_DEVICES, a.gpu_scenarios, GPU_TEST_TIMEOUT
    else:
        default_devices, expected, default_timeout = DEFAULT_DEVICES, (), TIMEOUT
    if a.timeout is None:
        a.timeout = default_timeout
    try:
        if not a.apk.is_file():
            raise asc.SetupError(f"no APK {a.apk}")
        devices = [parse_device(d) for d in a.device] or list(default_devices)
        package, _ = asc.launcher_of(a.apk)
        programs = gpu_programs(a.apk, a.transition_tests) if expected else None
        g = gcloud()
    except asc.SetupError as exc:
        asc.say(f"cannot run: {exc}")
        return 2
    a.work.mkdir(parents=True, exist_ok=True)
    asc.say(f"{a.apk.name} ({package}) on {', '.join(f'{m} (API {v})' for m, v in devices)}")
    if a.results:
        url = a.results
        asc.say(f"reading existing results from {url}")
    else:
        url = submit(g, a, devices, expected, run_id)
        if url is None:
            return 2
    listing_error = None
    try:
        listing = storage(g, "ls", "-r", url).split()
    except asc.SetupError as exc:
        listing_error = str(exc)
        asc.say(f"cannot collect results: {exc}")
        listing = []
    folders = device_folders(listing, devices)
    levels_per_model = Counter(model for model, _ in set(devices))
    report, failed, incomplete = {}, [], []
    for model, version in devices:
        key = f"{model},{version}" if levels_per_model[model] > 1 else model
        label = f"{model} (API {version})"
        if listing_error:
            incomplete.append(label)
            report[key] = {"version": version, "collection_error": listing_error}
            continue
        prefix = folders.get((model, version))
        if prefix is None:
            failed.append(label)
            asc.say(f"FAIL {label}: no results in {url}")
            report[key] = {"version": version, "problems": ["no results"]}
            continue
        here = a.work / prefix.rstrip("/").rsplit("/", 1)[-1]
        log_url = prefix + "logcat"
        try:
            log = fetch(g, log_url, here / "logcat").read_text(errors="replace") if log_url in listing else ""
            lits = [] if expected else screenshots(g, listing, prefix, here)
        except (asc.SetupError, OSError) as exc:
            incomplete.append(label)
            asc.say(f"cannot collect {label}: {exc}")
            report[key] = {"version": version, "collection_error": str(exc)}
            continue
        info = graphics_info(log, bool(expected))
        details = [f"API {version}"]
        if info["android_build"]:
            details.append(f"build {info['android_build']}")
        if info["vulkan_version"]:
            details.append(f"Vulkan {info['vulkan_version']}")
        if info["driver_version"]:
            details.append(f"driver {info['driver_version']}")
        phone = f"{model} ({', '.join(details)})"
        gpu = info["gpu"] or "GPU not named"
        if expected:
            scenarios = gpu_tests(log)
            problems = judge_gpu_tests(scenarios, expected, programs)
            report[key] = {"version": version, "problems": problems, **info,
                           "scenarios": {str(n): sc for n, sc in scenarios.items()}}
            counts = "; ".join(f"scenario {n}: {sum(o == 'exit 0' for o in sc['tests'].values())} of {len(sc['tests'])} passed"
                               for n, sc in sorted(scenarios.items()) if n in expected)
            if problems:
                failed.append(label)
                asc.say(f"FAIL {phone}: {'; '.join(problems[:4])} ({here})")
                for n in sorted(expected):
                    for sc in gpu_attempts(scenarios, n):
                        for name, tail in sc["tails"].items():
                            asc.say(f"  scenario {n} {name}: " + " | ".join(tail))
            else:
                asc.say(f"pass {phone}: {gpu}; {counts}")
            continue
        problems = judge(log, package, lits[-1])
        took = first_picture(log)
        under = under_picker(log) if took is None else None
        report[key] = {"version": version, "problems": problems, "lit": lits, "first_picture": took,
                       "under_picker": under, **info}
        if took is not None:
            speed = f"the setup screen {took:.0f} s after the picker closed" + (" (slow)" if took > SLOW else "")
        elif under is not None:
            speed = (f"the setup screen drawn under the picker, {under:.0f} s after the window opened"
                     + (" (slow)" if under > SLOW else ""))
        else:
            speed = "the setup screen not seen"
        if problems:
            failed.append(label)
            asc.say(f"FAIL {phone}: {'; '.join(problems[:4])}; {speed} ({here})")
        else:
            asc.say(f"pass {phone}: {gpu}; {speed}; {lits[-1]:.0%} of the "
                    f"screen lit at the end")
    (a.work / "report.json").write_text(json.dumps(report, indent=1))
    summary = []
    if failed:
        summary.append(f"{len(failed)} failed: {', '.join(failed)}")
    if incomplete:
        summary.append(f"collection incomplete for {', '.join(incomplete)}")
    if summary:
        asc.say(f"{' | '.join(summary)} (results {url})")
        return 2 if incomplete else 1
    asc.say("every phone passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
