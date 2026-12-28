#!/usr/bin/env python3
"""Build a release's FreeBSD package in the FreeBSD builder VM: what the release cutter's FreeBSD step runs.

    .venv/bin/python tools/freebsd_release_vm.py vVERSION --out DIR [--source TARBALL] [--overlay DIR]

The release's source archive (the draft's xenogears-pc-VERSION.tar.gz, checked against its .sha256, or
--source) goes into the guest, is unpacked beside the guest's prepared checkout (its .venv, its FreeBSD build
of the pinned PS1 toolchain and the extracted discs, linked in), and the archive's own
packaging/build-freebsd-release.sh builds, audits and packages the US and JP executables there. The package
and its .sha256 come back into --out, checked. --overlay lays a folder's files over the unpacked archive
before the build: for a release made before its archive had the FreeBSD packaging (the overlay is recorded
in the log, and it may hold only packaging files and the port's install and link rules, never its sources).

The guest is the libvirt domain xenogears-freebsd-builder (qemu:///system; its disk and definition in
/mnt/Games/vm/xenogears-freebsd-builder, its SSH key in ~/.local/share/xenogears-freebsd-builder). A guest that
was off is started and shut down again afterwards. One build at a time: while another holds the builder this
exits 75, which the cutter reads as "try again on a later run". Exit 1: no package, and why. A build stopped
part way (the cutter's timeout) is kept in the guest and goes on at the next run of the same source.

SIGTERM, SIGHUP or SIGINT stops the current step, cleans up as a failure would (a guest this run started is shut
down, --out holds the pair or nothing of this run's) and exits 128 plus the signal's number; more of them do not cut
the cleanup short. The guest is asked to shut down at once and stopped hard when it is not seen to be off 120 s later.
Even with every virsh call hanging this takes 170 s at most (20 s for the request, the 120 s, 20 s for the hard stop,
10 s for a look at the guest when that failed); the log says so when the guest may still be on. SIGKILL cannot be
handled and leaves the guest on, so a caller sends SIGTERM first and gives the cleanup 180 s before it. Only a virsh
start under way ends before the cleanup begins: it normally returns at once, but one that hangs adds up to its own limit
of 120 s, which takes 300 s to cover.

A virsh start that timed out or ended with an error may have taken effect all the same, or do so later (libvirt lost
after the request was sent). The cleanup then watches the guest for 60 s of its 170 s before it takes "shut off" for an
answer, asks a guest that came on after the request to shut down, and asks again every 20 s while it stays on: seconds
after its boot a guest may ignore a request. Only a guest seen to be off just before the start is taken for this run's
in this way. One that was on already, as that look or virsh's refusal to start it tells, is somebody else's and gets no
power command.
"""
from __future__ import annotations

import argparse
import fcntl
import hashlib
import io
import json
import os
import shlex
import shutil
import signal
import subprocess
import sys
import tarfile
import tempfile
import time
from pathlib import Path, PurePosixPath

ROOT = Path(__file__).resolve().parent.parent
REPO = "EtherAura/xenogears-pc"
KEYS = Path.home() / ".local/share/xenogears-freebsd-builder"
DEFAULTS = {
    "uri": "qemu:///system",
    "domain": "xenogears-freebsd-builder",
    "ssh": ["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=5", "-o", "StrictHostKeyChecking=yes",
            "-o", f"UserKnownHostsFile={KEYS / 'known_hosts'}", "-i", str(KEYS / "ssh_key"),
            "-p", "24326", "freebsd@127.0.0.1"],
    "retail": "/home/freebsd/audit/src/xg-matching",  # the guest's prepared checkout
    "work": "/home/freebsd/release-builds",
    "tools": "/usr/local/llvm19/bin",  # llvm-dwarfdump, for the state schemas
    "jobs": 4,
    "boot_timeout": 300,
    "build_timeout": 5 * 3600,
}
LOCK = Path.home() / ".cache/xenogears-freebsd-builder.lock"
BUSY = 75
# What an overlay may replace: packaging files and the port's install and link rules, never a source file.
OVERLAY_ALLOWED = ("packaging/", "port/cmake/deb.cmake", "port/CMakeLists.txt")
# How virsh and libvirt word the refusal to start a guest that is on ("Domain is already active", "domain is already
# running"). Matched loosely: a refusal taken for a lost start would shut down somebody else's guest.
ALREADY_ON = ("already active", "already running")
ASK_AGAIN = 20  # seconds between the shutdown requests to a guest whose start timed out or failed


class BuildError(Exception):
    pass


class Stopped(Exception):
    """A signal asked this run to end (Stop.check)."""


class Stop:
    """SIGTERM, SIGHUP and SIGINT while main works. The handler never raises: it notes the first signal and ends the
    command under way. Stopped comes from check alone, at places where a started guest, a linked name and a temporary
    folder are already known to the code that undoes them. Once closing is set (Guest.down) a signal is only noted."""

    def __init__(self):
        self.signum = 0
        self.closing = False
        self.child: subprocess.Popen | None = None  # the command a signal ends
        self.before: dict[int, object] = {}  # the handlers __enter__ replaced

    def __enter__(self) -> "Stop":
        self.__init__()  # nothing left of an earlier main's
        for signum in (signal.SIGTERM, signal.SIGHUP, signal.SIGINT):
            # One ignored from the start stays ignored (nohup, a shell's background job), but never SIGTERM.
            if signum == signal.SIGTERM or signal.getsignal(signum) != signal.SIG_IGN:
                self.before[signum] = signal.signal(signum, self.came)
        return self

    def __exit__(self, *exc) -> None:
        for signum, handler in self.before.items():
            signal.signal(signum, handler)

    def came(self, signum: int, frame) -> None:
        self.signum = self.signum or signum
        if self.child is not None and not self.closing:
            self.child.kill()

    def check(self) -> None:
        if self.signum and not self.closing:
            raise Stopped

    def run(self, command: list[str], timeout: float, data=None, whole: bool = False,
            **kw) -> subprocess.CompletedProcess:
        """subprocess.run, ended by a signal: the command is killed and Stopped raised. A WHOLE one runs to its end,
        and the next check raises."""
        self.check()
        with subprocess.Popen(command, stdin=None if data is None else subprocess.PIPE, **kw) as child:
            try:
                if not whole:
                    self.child = child
                    if self.signum and not self.closing:  # it came while the command was being started
                        child.kill()
                out, err = child.communicate(data, timeout=timeout)
            except BaseException:
                child.kill()
                raise
            finally:
                self.child = None
        if not whole:
            self.check()
        return subprocess.CompletedProcess(command, child.returncode, out, err)


STOP = Stop()


def names(tag: str) -> dict[str, str]:
    if not tag.startswith("v") or not tag[1:].replace(".", "").isdigit():
        raise BuildError(f"{tag}: not a release tag")
    version = tag[1:]
    pkg = f"xenogears-pc-{version}-freebsd15-amd64.pkg"
    return {"version": version, "source": f"xenogears-pc-{version}.tar.gz", "pkg": pkg, "sha256": f"{pkg}.sha256"}


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def check_sidecar(path: Path) -> str:
    sidecar = path.with_name(path.name + ".sha256")
    digest = sha256(path)
    if not sidecar.is_file() or sidecar.read_text().split() != [digest, path.name]:
        raise BuildError(f"{path.name}: its .sha256 is missing or names other bytes")
    return digest


class Guest:
    def __init__(self, config: dict, log):
        self.config = config
        self.log = log
        self.booted = False  # this run started the guest, or may have
        # How a start ended that may have taken effect or not ("timed out", "failed"): the guest may be off, and come
        # on later. Empty after a start that returned normally.
        self.unsure = ""

    def virsh(self, *args: str, whole: bool = False, timeout: float = 120) -> subprocess.CompletedProcess:
        # In a session of its own: a signal to the driver's process group must not end a power command. Untranslated:
        # the states are compared as words.
        proc = STOP.run(["virsh", "-c", self.config["uri"], *args], timeout=timeout, whole=whole, text=True,
                        stdout=subprocess.PIPE, stderr=subprocess.PIPE, start_new_session=True,
                        env={**os.environ, "LC_ALL": "C"})
        if proc.returncode:
            raise BuildError(f"virsh {' '.join(args)}: {proc.stderr.strip()[-300:]}")
        return proc

    def ssh(self, command: str, data: bytes | None = None, check: bool = True, timeout: int = 300,
            stdout=None) -> subprocess.CompletedProcess:
        proc = STOP.run([*self.config["ssh"], command], timeout=timeout, data=data,
                        stdout=stdout if stdout is not None else subprocess.PIPE,
                        stderr=subprocess.STDOUT if stdout is not None else subprocess.PIPE)
        if check and proc.returncode:
            said = (proc.stderr or b"").decode(errors="replace").strip()[-600:] if stdout is None else ""
            raise BuildError(f"guest: {command[:120]}: exit {proc.returncode} {said}")
        return proc

    def reachable(self) -> bool:
        try:
            return self.ssh("uname -sm", check=False, timeout=30).stdout.decode().strip() == "FreeBSD amd64"
        except subprocess.TimeoutExpired:
            return False

    def up(self) -> None:
        if not self.reachable():
            domain = self.config["domain"]
            state = self.virsh("domstate", domain).stdout.strip()
            if state != "running":
                # Not cut short by a signal: the guest could come on with nobody to shut it down.
                try:
                    self.virsh("start", domain, whole=True)
                except (BuildError, subprocess.TimeoutExpired) as error:
                    # It may still have taken effect, or do so later: virsh may have lost libvirt after the request.
                    # Not so when the guest was on before it, as the look above or virsh's refusal tells: then it is
                    # somebody else's. (An OSError is not caught: virsh could not be run, and nothing was started.)
                    if state == "shut off" and not any(words in str(error).lower() for words in ALREADY_ON):
                        self.booted = True
                        self.unsure = "timed out" if isinstance(error, subprocess.TimeoutExpired) else "failed"
                    raise
                self.booted = True
                self.log(f"started the guest {domain} (it was {state})")
            deadline = time.monotonic() + self.config["boot_timeout"]
            while not self.reachable():
                if time.monotonic() > deadline:
                    raise BuildError(f"the guest {domain} gave no SSH in {self.config['boot_timeout']} s")
                for _ in range(5):
                    STOP.check()
                    time.sleep(1)
        if self.ssh("uname -r").stdout.decode().split(".", 1)[0] != "15":
            raise BuildError("the guest is not FreeBSD 15")

    def attempt(self, action: str, limit: float) -> tuple[str, str]:
        """A virsh call of the cleanup, which goes on whatever comes of it: what it printed, and why it failed."""
        try:
            return self.virsh(action, self.config["domain"], timeout=limit).stdout.strip(), ""
        except (BuildError, OSError, subprocess.SubprocessError) as error:
            return "", str(error)

    def down(self) -> None:
        """Shut down a guest this run started or may have started, within 170 s whatever virsh does (the docstring
        above). Only the state "shut off" counts as off. Nothing is logged before the hard stop: a log that fails must
        not prevent it."""
        STOP.closing = True
        if not self.booted:
            return
        begun = time.monotonic()
        end = begun + 170
        # A start that timed out or failed may still take effect after a look that says "shut off": only a look from
        # here on settles it. 60 s are half of the wait below: a guest that comes on at the end of them still has the
        # other half to shut down in before the hard stop. Such a guest may be seen on seconds after its boot, too early
        # to heed a request, so it is asked again every ASK_AGAIN seconds of the wait. After an ordinary start one
        # request is enough.
        settled = begun + (60 if self.unsure else 0)
        _, refused = self.attempt("shutdown", 20)  # the guest may have got a request that failed: it has its time too
        asked = last = time.monotonic()  # the first request the guest was on for, as far as is known, and the latest
        wait = min(asked + 120, end - 30)
        missed = self.unsure and bool(refused)  # the guest may have been off when it was asked
        seen_on = False
        read, found = "", "the guest's state could not be read"
        while (left := wait - (now := time.monotonic())) > 0:
            state, error = self.attempt("domstate", min(10, left))
            if state == "shut off" and now >= settled:
                self.log(f"the guest is off: its start {self.unsure}, and it was not seen on after that"
                         if self.unsure and not seen_on else "shut the guest down again")
                return
            if state:
                read = found = f"the guest's state was \"{state}\" {now - begun:.0f} s into the cleanup"
                if state == "shut off":
                    missed = True
                else:
                    seen_on = True
                    if missed or self.unsure and time.monotonic() - last >= ASK_AGAIN:
                        _, refused = self.attempt("shutdown", min(20, max(wait - time.monotonic(), 0)))
                        last = time.monotonic()
                        asked = last if missed else asked
                        missed = False
                    found = (f"the guest did not shut down in {round(wait - asked)} s"
                             + (f" ({refused})" if refused else ""))
            else:
                # The last look has only what is left of the wait: its failure does not undo what was read before.
                found = (f"{read} and could not be read after that" if read else "the guest's state could not be read")
                found += f" ({error or 'virsh domstate said nothing'})"
            time.sleep(2)
        # 10 s are kept for a look after a hard stop that failed. 20 and 5: should this process have been held up.
        _, error = self.attempt("destroy", max(end - 10 - time.monotonic(), 20))
        if not error:
            self.log(f"{found}: stopped it")
            return
        state, _ = self.attempt("domstate", max(end - time.monotonic(), 5))  # it may have gone off by itself
        if state == "shut off":
            self.log(f"{found}, and the hard stop failed ({error}), but the guest is off")
        else:
            self.log(f"{found}, and the hard stop failed ({error}): the guest may still be on")


def source_archive(tag: str, given: Path | None, scratch: Path) -> Path:
    n = names(tag)
    if given is not None:
        if given.name != n["source"]:
            raise BuildError(f"--source {given}: the release's source archive is named {n['source']}")
        check_sidecar(given)
        return given
    proc = STOP.run(["gh", "release", "download", tag, "--repo", REPO, "--dir", str(scratch),
                     "--pattern", n["source"], "--pattern", n["source"] + ".sha256"],
                    timeout=600, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if proc.returncode:
        raise BuildError(f"{tag}: could not download {n['source']}: {proc.stderr.strip()[-300:]}")
    path = scratch / n["source"]
    check_sidecar(path)
    return path


def overlay_tar(folder: Path) -> tuple[bytes, list[str]]:
    """A tar of the overlay folder's files, after checking each may be overlaid."""
    if not folder.exists():
        raise BuildError(f"--overlay {folder}: does not exist")
    if not folder.is_dir():
        raise BuildError(f"--overlay {folder}: not a directory")
    files = []
    for path in sorted(folder.rglob("*")):
        if "__pycache__" in path.parts:
            continue
        if path.is_symlink():
            raise BuildError(f"--overlay: symbolic link {path.relative_to(folder)} is not allowed")
        if path.is_file():
            files.append(path)
    if not files:
        raise BuildError(f"--overlay {folder}: no files outside __pycache__")
    rels = [p.relative_to(folder).as_posix() for p in files]
    refused = [r for r in rels if not any(r == a or (a.endswith("/") and r.startswith(a)) for a in OVERLAY_ALLOWED)]
    if refused:
        raise BuildError(f"--overlay: only packaging and install files may be overlaid, not {', '.join(refused[:5])}")
    buf = io.BytesIO()
    records = []
    # Store hard-linked names as separate files and hash the same bytes we put in the tar.
    with tarfile.open(fileobj=buf, mode="w", dereference=True) as tar:
        for path, rel in zip(files, rels):
            with path.open("rb") as f:
                info = tar.gettarinfo(fileobj=f, arcname=rel)
                data = f.read()
            info.size = len(data)
            tar.addfile(info, io.BytesIO(data))
            records.append(f"{rel} {hashlib.sha256(data).hexdigest()}")
    return buf.getvalue(), records


def check_package(pkg: Path, version: str) -> None:
    """The package as it came back: its manifest's name and version, and only the expected paths."""
    listed = STOP.run(["bsdtar", "-tf", str(pkg)], timeout=120, text=True, stdout=subprocess.PIPE,
                      stderr=subprocess.PIPE)
    if listed.returncode:
        raise BuildError(f"{pkg.name}: not a package ({listed.stderr.strip()[-200:]})")
    meta = STOP.run(["bsdtar", "-xOf", str(pkg), "+MANIFEST"], timeout=120, stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE)
    if meta.returncode:
        tail = meta.stderr.decode(errors="replace").strip()[-200:]
        raise BuildError(f"{pkg.name}: could not extract +MANIFEST (exit {meta.returncode}): {tail}")
    try:
        manifest = json.loads(meta.stdout)
    except UnicodeDecodeError as error:
        raise BuildError(f"{pkg.name}: cannot decode +MANIFEST ({error})") from error
    except json.JSONDecodeError as error:
        raise BuildError(f"{pkg.name}: invalid JSON in +MANIFEST ({error})") from error
    if not isinstance(manifest, dict):
        raise BuildError(f"{pkg.name}: +MANIFEST is not a JSON object")
    if manifest.get("name") != "xenogears-pc" or manifest.get("version") != version:
        raise BuildError(f"{pkg.name}: its manifest names {manifest.get('name')} {manifest.get('version')}")
    paths = {line.lstrip("/") for line in listed.stdout.splitlines() if not line.startswith("+")}
    need = {f"usr/local/libexec/xenogears-pc/{r}/{f}" for r in ("us", "jp")
            for f in ("xenogears", "xenogears.xgschema", "xenogears-enhanced.xgschema")}
    need |= {"usr/local/bin/xenogears-pc", "usr/local/libexec/xenogears-pc/share/xenogears-pc/release.txt"}
    if not need <= paths or any(PurePosixPath(p).name == "xenogears-enhanced" for p in paths):
        raise BuildError(f"{pkg.name}: missing {sorted(need - paths)} or holds an executable of one engine")


def build(args, config: dict, log) -> None:
    n = names(args.tag)
    out = args.out.resolve()
    final = [out / n["pkg"], out / n["sha256"]]
    if any(os.path.lexists(p) for p in final):
        raise BuildError(f"{out} already holds the package or its .sha256; nothing is overwritten")
    guest = Guest(config, log)
    with tempfile.TemporaryDirectory(prefix="freebsd-release-") as temporary:
        scratch = Path(temporary)
        source = source_archive(args.tag, args.source, scratch)
        digest = sha256(source)
        overlay = overlay_tar(args.overlay.resolve()) if args.overlay else None
        try:
            guest.up()
            work = PurePosixPath(config["work"]) / f"{args.tag}-{digest[:16]}"
            tree, built = work / "tree", work / "out"
            q = shlex.quote
            # A run the cutter stopped (its timeout) may have left the build going: stop it before this one.
            # (A bracket in the pattern, so that it does not match the shell that runs pkill.)
            guest.ssh(f"pkill -U freebsd -f {q(f'{work.parent}/[{work.name[0]}]{work.name[1:]}')}", check=False)
            # The same source and overlay as a stopped run's: its tree and build folders are kept, so ninja goes on
            # where that run stopped. Anything else starts over. The folder goes once its package is fetched.
            stamp = hashlib.sha256((digest + "\n" + "\n".join(overlay[1] if overlay else [])).encode()).hexdigest()
            kept = guest.ssh(f"cat {q(str(work / 'stamp'))}", check=False).stdout.decode().strip()
            if kept == stamp:
                log(f"resuming the build kept in the guest's {work}")
                guest.ssh(f"rm -rf {q(str(built))} && mkdir -p {q(str(built))}")
            else:
                # The stamp first: a folder half removed when a signal stops this must not be resumed.
                guest.ssh(f"rm -rf {q(str(work / 'stamp'))} {q(str(work))} && "
                          f"mkdir -p {q(str(tree))} {q(str(built))}")
                guest.ssh(f"cat > {q(str(work / n['source']))}", data=source.read_bytes(), timeout=900)
                if guest.ssh(f"sha256 -q {q(str(work / n['source']))}").stdout.decode().strip() != digest:
                    raise BuildError("the source archive changed on its way into the guest")
                retail = config["retail"]
                guest.ssh(f"cd {q(str(tree))} && tar -xzf ../{q(n['source'])} --strip-components 1 && "
                          f"rm -rf .venv tools/toolchain disc && ln -s {q(retail + '/.venv')} .venv && "
                          f"ln -s {q(retail + '/tools/toolchain')} tools/toolchain && "
                          f"ln -s {q(retail + '/disc')} disc", timeout=900)
                if overlay is not None:
                    guest.ssh(f"tar -xf - -C {q(str(tree))}", data=overlay[0])
                guest.ssh(f"printf '%s\\n' {stamp} > {q(str(work / 'stamp'))}")
            for line in overlay[1] if overlay else []:
                log(f"overlay: {line}")
            command = (f"cd {q(str(tree))} && PATH={q(config['tools'])}:/usr/local/bin:/usr/local/sbin:/usr/bin:"
                       f"/usr/sbin:/bin:/sbin PYTHON={q(str(tree / '.venv/bin/python'))} nice -n 19 sh "
                       f"packaging/build-freebsd-release.sh --version {q(n['version'])} --out {q(str(built))} "
                       f"--build-root {q(str(work / 'build'))} --jobs {int(config['jobs'])}")
            log(f"building {args.tag} from {n['source']} ({digest}) in the guest")
            with args.log.open("ab") as output:
                proc = guest.ssh(command, check=False, timeout=config["build_timeout"], stdout=output)
            if proc.returncode:
                tail = "\n".join(args.log.read_text(errors="replace").splitlines()[-15:])
                raise BuildError(f"the build failed in the guest (exit {proc.returncode}); log {args.log}:\n{tail}")
            out.mkdir(parents=True, exist_ok=True)
            # Fetched into a folder of --out's own (one file system, so the names are linked, not copied), and
            # given their names only once both are checked: --out then holds the two files and nothing else.
            pending = Path(tempfile.mkdtemp(prefix=".freebsd-fetch-", dir=out))
            linked = []
            try:
                for name in (n["pkg"], n["sha256"]):
                    (pending / name).write_bytes(guest.ssh(f"cat {q(str(built / name))}", timeout=900).stdout)
                check_sidecar(pending / n["pkg"])
                check_package(pending / n["pkg"], n["version"])
                for target in final:
                    STOP.check()
                    os.link(pending / target.name, target)
                    linked.append(target)
            except (OSError, Stopped):
                for target in linked:
                    try:
                        target.unlink(missing_ok=True)
                    except OSError as error:
                        log(f"could not remove {target}: {error}")
                raise
            finally:
                shutil.rmtree(pending, ignore_errors=True)
            # This build's folder, and any other release's a stopped run left behind. The stamps first, as above.
            guest.ssh(f"rm -f {q(config['work'])}/v*/stamp", check=False)
            guest.ssh(f"rm -rf {q(config['work'])}/v*", check=False, timeout=900)
        finally:
            guest.down()
    log(f"{n['pkg']} {sha256(final[0])}")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("tag", help="the release tag, vVERSION")
    ap.add_argument("--out", type=Path, required=True, help="where the package and its .sha256 go")
    ap.add_argument("--source", type=Path, help="the release's source archive (default: the release's, downloaded)")
    ap.add_argument("--overlay", type=Path, help="packaging files laid over the unpacked archive (see above)")
    ap.add_argument("--config", type=Path, help="JSON object overriding the builder's settings (see DEFAULTS)")
    ap.add_argument("--log", type=Path, help="the build's log (default: freebsd-build.log beside --out)")
    args = ap.parse_args()
    args.log = (args.log or args.out.resolve().parent / f"freebsd-build-{args.tag}.log").resolve()
    args.log.parent.mkdir(parents=True, exist_ok=True)

    def log(line: str) -> None:
        try:
            print(f"freebsd-release: {line}", flush=True)
        except OSError:
            if not STOP.signum:
                raise
            # The terminal or the caller went with the signal: what is printed goes nowhere from here on.
            os.dup2(os.open(os.devnull, os.O_WRONLY), sys.stdout.fileno())
        with args.log.open("a") as f:
            f.write(f"freebsd-release: {line}\n")

    def fail(message: str) -> int:
        log(f"FAILED: {message}")
        return 1

    config = dict(DEFAULTS)
    if args.config:
        try:
            overrides = json.loads(args.config.read_text(encoding="utf-8"))
        except OSError as error:
            return fail(f"--config {args.config}: cannot read file ({error.strerror or error})")
        except UnicodeDecodeError as error:
            return fail(f"--config {args.config}: cannot decode as UTF-8 ({error})")
        except json.JSONDecodeError as error:
            return fail(f"--config {args.config}: invalid JSON ({error})")
        if not isinstance(overrides, dict):
            return fail(f"--config {args.config}: expected a JSON object")
        config.update(overrides)

    LOCK.parent.mkdir(parents=True, exist_ok=True)
    status = 0
    with LOCK.open("w") as lock, STOP:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            print("freebsd-release: another build holds the FreeBSD builder; try again later", flush=True)
            status = BUSY
        else:
            try:
                build(args, config, log)
            except Stopped:
                pass  # said below, as is a signal that came during the cleanup
            except (BuildError, OSError, subprocess.SubprocessError, json.JSONDecodeError) as error:
                status = fail(str(error))
    if STOP.signum:
        log(f"stopped by {signal.Signals(STOP.signum).name}")
        return 128 + STOP.signum
    return status


if __name__ == "__main__":
    sys.exit(main())
