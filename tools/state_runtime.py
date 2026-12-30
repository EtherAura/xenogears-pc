"""Run release save-state cases on the platform that shipped the game.

Each runner here is a state_corpus.Build's (its `runner`), called by Build.play with the case's environment.
The Windows zip and the FreeBSD package hold one executable with both engines, so that environment names
the configuration's engine (XG_ENGINE, which Build.play adds for such an executable, in every run), and each
runner hands the whole of it to the game: Wine through the host's environment, the Windows and FreeBSD
guests and a native runner with the case's other options. For a package of the releases with an executable
per engine there is no XG_ENGINE to hand on, and the executable named is the engine. Android's app picks
one of its two libraries per region by XG_ENGINE, which its runner sets itself for every run. The app takes
a run's options, region and discs from xenogears.env in its own files folder, as any build does (a release
build takes none from the intent), and its runner closes the folder picker the app opens at each start.
"""
from __future__ import annotations

import base64
import functools
import json
import os
import re
import select
import shlex
import shutil
import subprocess
import tarfile
import tempfile
import time
import uuid
from contextlib import contextmanager
from pathlib import Path, PureWindowsPath

import android_start_check as asc
import state_corpus as cs

ANDROID_PACKAGE = "io.github.etheraura.xgport"
ANDROID_ACTIVITY = f"{ANDROID_PACKAGE}/.XgActivity"
# The app's own external files folder, which only it (and adb) can write: the loader reads xenogears.env there.
ANDROID_FILES = f"/sdcard/Android/data/{ANDROID_PACKAGE}/files"
ANDROID_FILES_TIMEOUT = 60  # seconds for the app to make that folder


def unread_options(log: str) -> bool:
    """The Android loader went on to the game library without xenogears.env (it says "options from" once it
    has read it): the run would play with no disc and none of its options."""
    return re.search(r"(?m)^loader: \S+\.so at ", log) is not None and "loader: options from " not in log


def wine_env(config: dict) -> dict[str, str]:
    prefix = Path(config["prefix"]).expanduser().resolve()
    prefix.mkdir(parents=True, exist_ok=True)
    # Preserve Wine's desktop startup errors behind SDL's generic "File not found".
    return {"WINEPREFIX": str(prefix), "WINEDEBUG": "-all,err+win,err+winediag",
            "WINEDLLOVERRIDES": "mscoree,mshtml="}


@contextmanager
def wine_session(config: dict):
    """Keep the Wine desktop alive between games, including across the capture and replay steps."""
    if config["backend"] != "wine":
        yield
        return
    # A persistent wineserver alone still lets Explorer exit with the last client. A quiet cmd
    # waiting on our private pipe keeps a client attached. /d disables AutoRun. EOF releases it
    # without shutting down other users of the prefix. Only the game gets the relocation helper.
    marker = "XG_WINE_READY"
    command = [*config["command"], "cmd.exe", "/d", "/q", "/k", "echo", marker]
    with subprocess.Popen(command, env={**os.environ, **wine_env(config)},
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as client:
        try:
            deadline = time.monotonic() + 120
            banner = b""
            while marker.encode() not in banner:
                remaining = max(0, deadline - time.monotonic())
                if not remaining or not select.select([client.stdout], [], [], remaining)[0]:
                    raise cs.CorpusError("Wine desktop client timed out starting")
                chunk = client.stdout.read1(1024)
                if not chunk:
                    raise cs.CorpusError(f"Wine desktop client exited before readiness ({client.wait(timeout=5)})")
                banner = banner[-len(marker):] + chunk
            yield
            if client.poll() is not None:
                raise cs.CorpusError(f"Wine desktop client exited early ({client.returncode})")
        finally:
            client.stdin.close()
            try:
                code = client.wait(timeout=15)
            except subprocess.TimeoutExpired:
                client.kill()
                code = client.wait()
        if code:
            raise cs.CorpusError(f"Wine desktop client exited {code}")


def wine_runner(exe: Path, config: dict, *, relocation_preload: Path | None = None):
    launcher = tuple(config["command"])
    if relocation_preload is not None:
        # Reserve the first MiB at the Windows image's preferred base. Set these after
        # run_game's nice, ionice and timeout so only the Wine launch gets the helper.
        launcher = ("env", f"LD_PRELOAD={relocation_preload}", "XG_HOLD=140000000:100000", *launcher)
    return functools.partial(cs.run_game, exe, launcher=launcher, host_env=wine_env(config))


def external_runner(command: list[str], artifact: Path, exe: Path, runtime: str, region: str, engine: str):
    """Pass a case as JSON to a native runner, with paths on the gate host."""
    def play(out: Path, image: Path, quit_at: int, env: dict) -> int:
        out.mkdir(parents=True, exist_ok=True)
        request = out / "runtime.json"
        cs.write_json(request, {"runtime": runtime, "artifact": str(artifact), "executable": str(exe),
                                "region": region, "engine": engine, "output": str(out),
                                "disc": str(image), "quit_at": quit_at, "env": env})
        with (out / "runner.log").open("w") as log:
            try:
                return subprocess.run([*command, str(request)], stdout=log, stderr=subprocess.STDOUT,
                                      check=False, timeout=1800).returncode
            except (OSError, subprocess.TimeoutExpired) as error:
                log.write(f"{error}\n")
                return 124 if isinstance(error, subprocess.TimeoutExpired) else 127
    return play


def guest_state_key(env: dict, destination: str) -> tuple[dict, Path | None]:
    """Return the guest environment and the host file to send beside states/, if this replay has one."""
    value = env.get("XG_STATE_KEY")
    if value is None or value == "none":
        return env, None
    source = Path(value).resolve()  # The Windows tar must contain the file even if named through a symlink.
    if not source.is_file():
        raise cs.CorpusError(f"{source}: expected a state key file")
    return {**env, "XG_STATE_KEY": destination}, source


def guest_devices_file(key: Path | None) -> Path | None:
    """Return the sibling MAC-authenticated devices file beside state.key when present."""
    if key is None:
        return None
    devices = key.with_name("devices")
    return devices if devices.is_file() else None


@contextmanager
def target_session(target: str, config: dict):
    """Run optional per-target start/stop lifecycle commands so only one guest or emulator runs at a time."""
    start_cmd = config.get("start")
    stop_cmd = config.get("stop")

    def run(command, action, timeout):
        proc = subprocess.run(command, capture_output=True, text=True,
                              timeout=int(config.get(f"{action}_timeout", timeout)), check=False)
        if proc.returncode:
            detail = (proc.stderr or proc.stdout).strip()[-600:]
            raise cs.CorpusError(f"{target}: {action} command failed ({proc.returncode}): {detail}")

    try:
        if start_cmd:
            try:
                run(start_cmd, "start", 600)
            except (cs.CorpusError, subprocess.TimeoutExpired) as error:   # one that hangs at its start holds up no release
                print(f"{target}: {error}; it is started again", flush=True)
                if stop_cmd:
                    run(stop_cmd, "stop", 180)
                run(start_cmd, "start", 600)
        yield
    finally:
        if stop_cmd:   # even a start that timed out can have left the guest on
            run(stop_cmd, "stop", 180)


class Windows:
    """Run the unmodified Windows ZIP in a Windows x64 guest over OpenSSH."""

    def __init__(self, config: dict):
        self.ssh = config["ssh"]
        self.scp = config["scp"]
        self.host = config["host"]
        self.root = PureWindowsPath(config["work"])
        self.discs = PureWindowsPath(config["discs"])
        self.vulkan_driver = config.get("vulkan_driver")
        if not self.root.is_absolute() or not self.discs.is_absolute():
            raise cs.CorpusError("Windows guest discs and work directories must be absolute")
        if self.powershell("$env:OS; $env:PROCESSOR_ARCHITECTURE").stdout.split() != ["Windows_NT", "AMD64"]:
            raise cs.CorpusError("the Windows runner is not a Windows x64 guest")
        self.powershell(f"New-Item -Force -ItemType Directory -Path {self.literal(self.root)} | Out-Null")
        self.installed: set[str] = set()

    @staticmethod
    def literal(path: PureWindowsPath) -> str:
        return "'" + str(path).replace("'", "''") + "'"

    def powershell(self, script: str, *, timeout: int = 120, check: bool = True):
        encoded = base64.b64encode(("$ErrorActionPreference='Stop'\n" + script).encode("utf-16-le")).decode("ascii")
        proc = subprocess.run([*self.ssh, self.host, "powershell.exe", "-NoProfile", "-NonInteractive",
                               "-EncodedCommand", encoded], capture_output=True, text=True, timeout=timeout)
        if check and proc.returncode:
            raise cs.CorpusError(f"Windows: {proc.stderr.strip()[-800:]}")
        return proc

    def transfer(self, source: str, dest: str):
        proc = subprocess.run([*self.scp, source, dest], capture_output=True, text=True, timeout=300)
        if proc.returncode:
            raise cs.CorpusError(f"Windows scp: {proc.stderr.strip()[-800:]}")

    def remote(self, path: PureWindowsPath) -> str:
        return f"{self.host}:{path.as_posix()}"

    def install(self, artifact: Path, digest: str) -> PureWindowsPath:
        folder = self.root / digest
        archive = folder / artifact.name
        if digest not in self.installed:
            self.powershell(f"New-Item -Force -ItemType Directory -Path {self.literal(folder)} | Out-Null")
            self.transfer(str(artifact), self.remote(archive))
            self.powershell(f"""
if ((Get-FileHash -Algorithm SHA256 -LiteralPath {self.literal(archive)}).Hash -ne '{digest}') {{
    throw 'Windows ZIP checksum mismatch'
}}
Expand-Archive -Force -LiteralPath {self.literal(archive)} -DestinationPath {self.literal(folder)}
""", timeout=300)
            self.installed.add(digest)
        return folder / artifact.stem

    def play(self, artifact: Path, digest: str, exe: Path, out: Path, image: Path, quit_at: int, env: dict) -> int:
        install = self.install(artifact, digest)
        out.mkdir(parents=True, exist_ok=True)
        states, cards = Path(env["XG_STATE_DIR"]), out / "cards"
        for path in (states, cards):
            path.mkdir(parents=True, exist_ok=True)
        job = self.root / f"case-{uuid.uuid4().hex}"
        env, key = guest_state_key(env, str(job / "state.key"))
        pad, first, second = Path(env["XG_PAD_SCRIPT"]), image, Path(env["XG_DISC2"])
        options = {**env, "XG_HEADLESS": "1", "SDL_VIDEO_DRIVER": "windows", "SDL_AUDIO_DRIVER": "dummy",
                   "XG_SETTINGS": "none", "XG_CLOCK": "step", "XG_QUIT_AT": str(quit_at),
                   "XG_CARD_DIR": str(job / "cards"), "XG_STATE_DIR": str(job / "states"),
                   "XG_PAD_SCRIPT": str(job / "pad.txt"), "XG_INVARIANT_LOG": str(job / "invariants.log"),
                   "XG_SWEEP_LOG": str(job / "sweep.log"), "XG_DISC2": str(self.discs / second.name)}
        if self.vulkan_driver:
            options["VK_DRIVER_FILES"] = self.vulkan_driver
        self.powershell(f"New-Item -ItemType Directory -Path {self.literal(job)} | Out-Null")
        try:
            with tempfile.TemporaryDirectory(dir=out) as temp:
                stage = Path(temp)
                request = stage / "case.json"
                cs.write_json(request, {"exe": str(install / exe.name), "disc": str(self.discs / first.name), "env": options})
                inputs = stage / "inputs.tar"
                with tarfile.open(inputs, "w") as archive:
                    for path, name in ((states, "states"), (cards, "cards"), (pad, "pad.txt"), (request, "case.json"),
                                       (Path(__file__).with_name("state_windows_run.ps1"), "run.ps1")):
                        archive.add(path, arcname=name)
                    if key is not None:
                        archive.add(key, arcname="state.key")
                        devices = guest_devices_file(key)
                        if devices is not None:
                            archive.add(devices, arcname="devices")
                self.transfer(str(inputs), self.remote(job / "inputs.tar"))
                result = self.powershell(f"""
Set-Location -LiteralPath {self.literal(job)}
tar.exe -xf inputs.tar
if ($LASTEXITCODE -ne 0) {{ exit $LASTEXITCODE }}
powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File ./run.ps1
exit $LASTEXITCODE
""", timeout=660, check=False)
                if result.stderr:
                    (out / "runner.log").write_text(result.stderr)
                outputs = stage / "outputs.tar"
                self.transfer(self.remote(job / "outputs.tar"), str(outputs))
                with tarfile.open(outputs) as archive:
                    archive.extractall(stage, filter="data")
                for path in (states, cards):
                    shutil.copytree(stage / path.name, path, dirs_exist_ok=True)
                for name in ("port.log", "invariants.log", "sweep.log"):
                    if (stage / name).is_file():
                        shutil.copyfile(stage / name, out / name)
                return result.returncode
        finally:
            self.powershell(f"Remove-Item -Recurse -Force -LiteralPath {self.literal(job)}", check=False)


class FreeBSD:
    """Run the exact packaged ELF on a dedicated FreeBSD amd64 SSH runner."""

    def __init__(self, config: dict):
        self.command = config["ssh"]
        self.discs = Path(config["discs"])
        self.root = Path(config["work"])
        self.launcher = config.get("launcher", ["xvfb-run", "-a"])
        if not self.discs.is_absolute() or not self.root.is_absolute():
            raise cs.CorpusError("FreeBSD guest discs and work directories must be absolute")
        if self.ssh("uname", "-sm").stdout.decode().strip() != "FreeBSD amd64":
            raise cs.CorpusError("the FreeBSD runner is not a FreeBSD amd64 guest")
        if self.ssh("uname", "-r").stdout.decode().split(".", 1)[0] != "15":
            raise cs.CorpusError("the FreeBSD runner needs FreeBSD 15")
        self.ssh("mkdir", "-p", str(self.root))

    def ssh(self, *command: str, data: bytes | None = None, check: bool = True,
            timeout: int = 120) -> subprocess.CompletedProcess:
        proc = subprocess.run([*self.command, shlex.join(command)], input=data, capture_output=True, timeout=timeout)
        if check and proc.returncode:
            raise cs.CorpusError(f"FreeBSD: {command[0]}: {proc.stderr.decode(errors='replace').strip()[-600:]}")
        return proc

    def play(self, exe: Path, schema: Path, out: Path, image: Path, quit_at: int, env: dict) -> int:
        out.mkdir(parents=True, exist_ok=True)
        states = Path(env["XG_STATE_DIR"])
        states.mkdir(parents=True, exist_ok=True)
        cards = out / "cards"
        cards.mkdir(exist_ok=True)
        ident = cs.sha256(exe)
        binaries = self.root / ident
        self.ssh("mkdir", "-p", str(binaries))
        guest_exe = binaries / exe.name
        # The schema is adjacent to the ELF, just as it is in the package: the schema of the engine this run
        # is of, under that engine's name. An ELF with both engines is the same file for both of its
        # configurations, so they share this folder and each brings its own schema to it.
        for source in (exe, schema):
            dest = str(binaries / source.name)
            digest = self.ssh("sha256", "-q", dest, check=False)
            if digest.stdout.decode().strip() != cs.sha256(source):
                self.ssh("sh", "-c", 'cat > "$1"', "sh", dest, data=source.read_bytes())
        self.ssh("chmod", "700", str(guest_exe))
        job = Path(self.ssh("mktemp", "-d", str(self.root / "case.XXXXXXXX")).stdout.decode().strip())
        try:
            self.ssh("mkdir", "-p", str(job / "cards"), str(job / "states"))
            for path in (states, cards):
                inputs = subprocess.run(["tar", "-cf", "-", "-C", str(path), "."], capture_output=True, check=True)
                self.ssh("tar", "-xf", "-", "-C", str(job / path.name), data=inputs.stdout)
            self.ssh("sh", "-c", 'cat > "$1"', "sh", str(job / "pad.txt"), data=Path(env["XG_PAD_SCRIPT"]).read_bytes())
            env, key = guest_state_key(env, str(job / "state.key"))
            if key is not None:
                self.ssh("sh", "-c", 'cat > "$1"', "sh", env["XG_STATE_KEY"], data=key.read_bytes())
                self.ssh("chmod", "600", env["XG_STATE_KEY"])
                devices = guest_devices_file(key)
                if devices is not None:
                    self.ssh("sh", "-c", 'cat > "$1"', "sh", str(job / "devices"), data=devices.read_bytes())
                    self.ssh("chmod", "600", str(job / "devices"))
            disc2 = Path(env["XG_DISC2"])
            options = {**env, "XG_HEADLESS": "1", "XG_CLOCK": "step", "XG_SETTINGS": "none",
                       "XG_QUIT_AT": str(quit_at), "XG_CARD_DIR": str(job / "cards"), "SDL_AUDIO_DRIVER": "dummy",
                       "XG_STATE_DIR": str(job / "states"), "XG_PAD_SCRIPT": str(job / "pad.txt"),
                       "XG_INVARIANT_LOG": str(job / "invariants.log"), "XG_SWEEP_LOG": str(job / "sweep.log"),
                       "XG_DISC2": str(self.discs / disc2.parent.name / disc2.name)}
            run = self.ssh("timeout", "600", *self.launcher, "env", *[f"{k}={v}" for k, v in options.items()],
                           str(guest_exe), str(self.discs / image.parent.name / image.name), check=False, timeout=630)
            (out / "port.log").write_bytes(run.stdout + run.stderr)
            for what in ("invariants.log", "sweep.log"):
                pulled = self.ssh("cat", str(job / what), check=False)
                if not pulled.returncode:
                    (out / what).write_bytes(pulled.stdout)
            for path in (states, cards):
                with tempfile.TemporaryDirectory(dir=out) as temp:
                    response = self.ssh("tar", "-cf", "-", "-C", str(job / path.name), ".")
                    subprocess.run(["tar", "-xf", "-", "-C", temp], input=response.stdout, check=True)
                    shutil.copytree(temp, path, dirs_exist_ok=True)
            return run.returncode
        finally:
            self.ssh("rm", "-rf", str(job), check=False)


class Android:
    """A dedicated debuggable Android test system capable of running the release ABI."""

    def __init__(self, config: dict, abi: str):
        self.abi = abi
        default_adb = str(Path(os.environ.get("ANDROID_HOME") or Path.home() / "Android/sdk") / "platform-tools/adb")
        self.command = [str(Path(config.get("adb", default_adb)).expanduser()),
                        "-s", config["serial"]]
        self.timeout = int(config.get("timeout", 900))
        self.picker_gone = float(config["picker_gone"]) if "picker_gone" in config else None
        self.installed: Path | None = None
        self.discs: set[Path] = set()
        self.root = f"/data/user/0/{ANDROID_PACKAGE}/files/xg-state-gate"
        if self.shell("getprop ro.debuggable").strip() != "1":
            raise cs.CorpusError(f"{self.command[-1]}: the Android runner needs a dedicated debuggable device")
        abis = self.shell("getprop ro.product.cpu.abilist").strip().split(",")
        if self.abi not in abis:
            raise cs.CorpusError(f"{self.command[-1]}: Android supports {', '.join(abis)}, requires {self.abi}")
        if int(self.shell("getprop ro.build.version.sdk").strip()) < 33:
            raise cs.CorpusError(f"{self.command[-1]}: the Android runner needs Android 13 or later")
        self.adb("root")
        self.adb("wait-for-device")
        if self.shell("id -u").strip() != "0" or self.shell("getprop sys.boot_completed").strip() != "1":
            raise cs.CorpusError(f"{self.command[-1]}: Android must be booted and allow adb root")

    def adb(self, *args: str, check: bool = True, timeout: int = 120) -> str:
        try:
            p = subprocess.run([*self.command, *args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                               text=True, errors="replace", timeout=timeout)
        except (OSError, subprocess.TimeoutExpired) as error:
            raise cs.CorpusError(f"{self.command[-1]}: adb {args[0]}: {error}") from error
        if check and p.returncode:
            raise cs.CorpusError(f"{self.command[-1]}: adb {args[0]}: {p.stdout.strip()[-600:]}")
        return p.stdout

    def shell(self, *args: str, check: bool = True) -> str:
        return self.adb("shell", shlex.join(args) if len(args) > 1 else args[0], check=check)

    def install(self, apk: Path):
        if self.installed == apk:
            return
        self.shell("am", "force-stop", ANDROID_PACKAGE)
        try:
            self.adb("install", "--no-incremental", "--abi", self.abi, "-r", "-d", str(apk), timeout=300)
        except cs.CorpusError as error:
            if "INSTALL_FAILED_UPDATE_INCOMPATIBLE" not in str(error):
                raise
            self.adb("uninstall", ANDROID_PACKAGE, check=False)
            self.adb("install", "--no-incremental", "--abi", self.abi, "-r", "-d", str(apk), timeout=300)
        details = self.shell("dumpsys", "package", ANDROID_PACKAGE)
        abi = re.search(r"(?m)^\s*primaryCpuAbi=(\S+)", details)
        uid = re.search(r"(?m)^\s*(?:userId|appId)=(\d+)", details)
        if abi is None or abi[1] != self.abi or uid is None:
            raise cs.CorpusError(f"{apk}: installed package did not report the {self.abi} ABI and app UID")
        self.uid = uid[1]
        self.ensure_files()
        self.installed = apk

    def top(self) -> str | None:
        return asc.top_activity(self.shell("dumpsys activity activities | grep -m1 topResumedActivity", check=False))

    def back(self):
        self.shell("input", "keyevent", "KEYCODE_BACK", check=False)

    def launch(self):
        """The app started as the launcher starts it, with no extras (a release build takes none but region:
        the run's options are xenogears.env's), and the system's folder picker it opens at each start (no disc
        folder is ever chosen on this device) closed with Back, so that the game starts."""
        picker_gone = getattr(self, "picker_gone", None)
        kw = {"gone": picker_gone, "timeout": max(6.0, picker_gone + 2.0)} if picker_gone is not None else {}
        for attempt in (1, 2):
            self._last_pid = ""
            launched = self.shell("am", "start", "-W", "-n", ANDROID_ACTIVITY)
            if "Status: ok" not in launched and "Status: timeout" not in launched:
                raise cs.CorpusError(f"{self.command[-1]}: Android did not launch: {launched.strip()}")
            started = self.shell("pidof", ANDROID_PACKAGE, check=False).strip().split()
            if started and started[0].isdecimal():
                self._last_pid = started[0]
            _, problems = asc.close_picker(self.top, self.back, ANDROID_PACKAGE, **kw)
            # Not in front because the game has already ended (a short case) is for finish to judge, not a setup fault.
            if not problems or not self.shell("pidof", ANDROID_PACKAGE, check=False).strip():
                return
            if attempt == 2:
                raise cs.CorpusError(f"{self.command[-1]}: {'; '.join(problems)}")
            self.shell("am", "force-stop", ANDROID_PACKAGE, check=False)
            time.sleep(2)

    def files_owner(self) -> str | None:
        """UID:GID of the app's own files folder (ANDROID_FILES), None while it does not exist."""
        owner = self.shell(f"stat -c %u:%g {ANDROID_FILES}", check=False).strip()
        return owner if re.fullmatch(r"\d+:\d+", owner) else None

    def ensure_files(self):
        """ANDROID_FILES, made by the app so that it reads what adb puts there (a folder adb makes is not the
        app's): one start with no options, until the loader has asked SDL for the folder, then stopped."""
        if self.files_owner() is not None:
            return
        self.shell("am", "force-stop", ANDROID_PACKAGE)
        try:
            self.launch()
            deadline = time.monotonic() + ANDROID_FILES_TIMEOUT
            while self.files_owner() is None and time.monotonic() < deadline:
                time.sleep(1)
        finally:
            self.shell("am", "force-stop", ANDROID_PACKAGE, check=False)
        if self.files_owner() is None:
            raise cs.CorpusError(f"{self.command[-1]}: the app made no {ANDROID_FILES}")

    def write_env(self, options: dict, stage: Path):
        """The run's options as xenogears.env in the app's own files folder, made the app's (its owner and
        SELinux context: android_start_check.adopt_command)."""
        local = stage / asc.ENV_FILE
        try:
            local.write_text(asc.env_text(options))
        except ValueError as error:
            raise cs.CorpusError(f"{asc.ENV_FILE}: {error}") from error
        if self.files_owner() is None:
            raise cs.CorpusError(f"{self.command[-1]}: no {ANDROID_FILES} for {asc.ENV_FILE}")
        self.adb("push", str(local), f"{ANDROID_FILES}/{asc.ENV_FILE}")
        self.shell(asc.adopt_command(ANDROID_FILES, f"{ANDROID_FILES}/{asc.ENV_FILE}"))

    def disc(self, cue: Path) -> str:
        guest = f"{self.root}/discs/{cue.parent.name}"
        if cue not in self.discs:
            self.shell("mkdir", "-p", guest)
            tracks = re.findall(r'(?mi)^\s*FILE\s+"([^"]+)"', cue.read_text())
            if not tracks or any(Path(track).name != track for track in tracks):
                raise cs.CorpusError(f"{cue}: expected quoted disc tracks beside the cue")
            for name in [cue.name, *dict.fromkeys(tracks)]:
                self.adb("push", str(cue.parent / name), f"{guest}/{name}", timeout=300)
            self.prepare_guest_files()
            self.discs.add(cue)
        return guest + "/" + cue.name

    def prepare_guest_files(self):
        self.shell("chown", "-R", f"{self.uid}:{self.uid}", self.root)
        self.shell("restorecon", "-RF", self.root)

    def play(self, apk: Path, region: str, engine: str, out: Path, image: Path, quit_at: int, env: dict) -> int:
        self.install(apk)
        out.mkdir(parents=True, exist_ok=True)
        local_states = Path(env["XG_STATE_DIR"])
        local_states.mkdir(parents=True, exist_ok=True)
        local_cards = out / "cards"
        local_cards.mkdir(exist_ok=True)
        # A single runner owns the device. Each case gets its own paths and the
        # Android loader reads the same launch environment as an ordinary app:
        # xenogears.env in the app's own files folder, in every build.
        with tempfile.TemporaryDirectory(prefix="xg-android-", dir=out) as temporary:
            name = Path(temporary).name
            raw = f"{self.root}/{name}"
            self.shell("mkdir", "-p", f"{raw}/cards", f"{raw}/states")
            try:
                self.adb("push", str(local_states) + "/.", f"{raw}/states")
                self.adb("push", str(local_cards) + "/.", f"{raw}/cards")
                self.adb("push", env["XG_PAD_SCRIPT"], f"{raw}/pad.txt")
                env, key = guest_state_key(env, f"{raw}/state.key")
                if key is not None:
                    self.adb("push", str(key), env["XG_STATE_KEY"])
                    self.shell("chmod", "600", env["XG_STATE_KEY"])
                    devices = guest_devices_file(key)
                    if devices is not None:
                        self.adb("push", str(devices), f"{raw}/devices")
                        self.shell("chmod", "600", f"{raw}/devices")
                self.prepare_guest_files()
                options = {**env, "XG_ENGINE": engine, "XG_REGION": region, "XG_HEADLESS": "1", "XG_CLOCK": "step",
                           "XG_SETTINGS": "none", "XG_QUIT_AT": str(quit_at), "XG_BIOS": "none",
                           "XG_STATE_DIR": f"{raw}/states", "XG_CARD_DIR": f"{raw}/cards",
                           "XG_PAD_SCRIPT": f"{raw}/pad.txt", "XG_INVARIANT_LOG": f"{raw}/invariants.log",
                           "XG_SWEEP_LOG": f"{raw}/sweep.log", "XG_DISC": self.disc(image),
                           "XG_DISC2": self.disc(Path(env["XG_DISC2"]))}
                self.write_env(options, Path(temporary))
                self.shell("am", "force-stop", ANDROID_PACKAGE)
                self.adb("logcat", "-c", check=False)
                self.launch()
                pid, log = self.finish()
                (out / "port.log").write_text(log)
                if unread_options(log):
                    raise cs.CorpusError(f"{apk}: the app did not read {ANDROID_FILES}/{asc.ENV_FILE} (port.log)")
                for what in ("invariants.log", "sweep.log"):
                    self.adb("pull", f"{raw}/{what}", str(out / what), check=False)
                self.adb("pull", f"{raw}/states/.", str(local_states))
                self.adb("pull", f"{raw}/cards/.", str(local_cards))
                quit_at_target = re.search(rf"(?m)^quit at: vblank {quit_at}\b", log) is not None
                match = re.search(r"(?m)^loader: the game returned (\d+)", log)
                if match:
                    return int(match[1]) if quit_at_target else 1
                if not pid:
                    return 124
                # Packaged apps exit from the game library after draining
                # logcat. The loader never sees that return.
                for _ in range(5):
                    exits = self.shell("dumpsys", "activity", "exit-info", ANDROID_PACKAGE)
                    record = next((s for s in exits.split("ApplicationExitInfo")
                                   if re.search(rf"\bpid={pid}\b", s)), "")
                    if record:
                        (out / "android-exit.log").write_text(record)
                        clean_exit = re.search(r"reason=1 \(EXIT_SELF\).*\bstatus=0\b", record) is not None
                        return 0 if quit_at_target and clean_exit else 1
                    time.sleep(1)
                return 124
            finally:
                self.shell("am", "force-stop", ANDROID_PACKAGE, check=False)
                self.shell("rm", "-rf", raw, f"{ANDROID_FILES}/{asc.ENV_FILE}", check=False)

    def finish(self) -> tuple[str, str]:
        deadline = time.monotonic() + self.timeout
        pid = getattr(self, "_last_pid", "")
        log = ""
        while time.monotonic() < deadline:
            active = self.shell("pidof", ANDROID_PACKAGE, check=False).strip().split()
            active_pid = active[0] if active and active[0].isdecimal() else ""
            if active_pid and not pid:
                pid = active_pid
            if not pid and not active_pid:
                # A fast run can finish before pidof is polled; recover its PID from logcat since logcat -c.
                brief = self.adb("logcat", "-d", "-v", "brief", "-s", "xenogears:V", check=False)
                pids = re.findall(r"xenogears\(\s*(\d+)\):", brief)
                if pids:
                    pid = pids[-1]
            if pid:
                log = self.adb("logcat", "-d", "--pid", pid, "-v", "raw", "-s", "xenogears:V")
                if "loader: the game returned " in log or unread_options(log):
                    return pid, log
                if active_pid != pid:
                    # The library can exit before the final buffered log
                    # messages are visible to the logcat reader.
                    time.sleep(0.5)
                    log = self.adb("logcat", "-d", "--pid", pid, "-v", "raw", "-s", "xenogears:V")
                    return pid, log
            time.sleep(2)
        return pid, log
