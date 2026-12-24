#!/usr/bin/env python3
"""A release's update manifest and its signature: what the in-app updater reads.

    python packaging/update_manifest.py names
    python packaging/update_manifest.py make   --tag v<version> --assets DIR --out DIR [--updates off|on]
                                               [--date SECONDS] [--min VERSION]
    python packaging/update_manifest.py sign   --manifest FILE --key KEY.pem
    python packaging/update_manifest.py verify --manifest FILE [--sig FILE] --pubkey HEX [--pubkey HEX ...]
    python packaging/update_manifest.py keygen --out KEY.pem
    python packaging/update_manifest.py public --key KEY.pem

Every release carries two assets under fixed names, so that GitHub's
releases/latest/download/<name> always gives the latest release's:

  xenogears-pc-update.txt       the manifest (port/src/update/update_manifest.h has the format)
  xenogears-pc-update.txt.sig   its signature: lines of "ed25519 <key id> <base64>"

make writes the manifest from the release's assets in --assets: the Linux
tarball, the Steam Deck's (a tarball too, for a platform of its own: the
updaters made before it take it for one that is not theirs), the .deb, the
Windows .zip and setup.exe and the two APKs, each that is there, with its size
and SHA-512 (an asset's .sha256 beside it must agree).
The release is named as release_version.py's release_lines name it: version=
in the form the updaters of every release read (for a vYYYY.MM.DD.R release its
legacy YYYY.MM.N: the updaters of the earlier releases refuse a whole manifest
whose version= they cannot read), then release= the version itself, which the
later updaters read instead. Both are under the signature.
date= is when the manifest was made, in seconds since 1970 (UTC): now, or
--date. An updater keeps the newest date it has read and refuses an older
manifest, so a host cannot serve an earlier release's signed manifest again
once a later one was read; make manifests in release order, and never make
one for a release that a later one replaced. min= (--min, none unless given)
is the lowest release that may install this one: an updater older than it
refuses the manifest. Both are read only by the updaters made after them; the
earlier ones pass over keys they do not know.
--updates is the switch the app obeys, off unless given: off until a release's
save states load in every other canonical release's, both ways (xg-4oq.14.7).
sign signs it with the release's Ed25519 key, a PEM file (PKCS#8, encrypted or
not; the passphrase from XG_UPDATE_KEY_PASSPHRASE, never an argument), and
checks the signature it wrote. verify checks a manifest's .sig against public
keys (64 hex digits each): exit 0 when one line verifies with one of them.
keygen makes a new key, encrypted with XG_UPDATE_KEY_PASSPHRASE, and prints
its public half; public prints a key's public half and key id. The public
half is what port/src/update/update_manifest.c trusts.

The key id is the public key's first 8 bytes in hex. Ed25519 is RFC 8032's,
over the manifest's exact bytes. The signing and checking are OpenSSL's (3.0
or later, `openssl` on PATH or --openssl); this file uses only the standard
library otherwise. Nothing is overwritten: make, sign and keygen refuse an
existing output. Exit status 1, with nothing written, on any bad input.
"""
from __future__ import annotations

import argparse
import base64
import hashlib
import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))  # the release helpers beside this one (python -I adds no folder)

import linux_release  # noqa: E402
import release_version  # noqa: E402
import steamdeck_release  # noqa: E402
import windows_release  # noqa: E402

PACKAGE = "xenogears-pc"
MANIFEST = "xenogears-pc-update.txt"
SIGNATURE = MANIFEST + ".sig"
REPO = "https://github.com/EtherAura/xenogears-pc"
PASSPHRASE = "XG_UPDATE_KEY_PASSPHRASE"
ED25519_SPKI = bytes.fromhex("302a300506032b6570032100")  # SubjectPublicKeyInfo of an Ed25519 key, before its 32 bytes
ABIS = ("arm64-v8a", "x86_64")  # packaging/build-android-release.sh
HEX64 = re.compile(r"[0-9a-f]{64}")
SECONDS = re.compile(r"[1-9][0-9]{0,11}")  # date=: what port/src/update/update_manifest.c reads


class ManifestError(Exception):
    pass


def assets_of(tag: str) -> list[tuple[str, str, str]]:
    """(kind, platform, file name) of every asset the manifest can list, in its order."""
    linux = linux_release.release_names(tag)  # refuses a bad tag
    windows = windows_release.release_names(tag)
    version = linux["version"]
    out = [("tarball", "linux-x86_64", linux["tarball"]), ("deb", "linux-x86_64", f"{PACKAGE}_{version}_amd64.deb"),
           ("tarball", steamdeck_release.PLATFORM, steamdeck_release.release_names(tag)["tarball"]),
           ("zip", "windows-x64", windows["zip"]), ("setup", "windows-x64", windows["setup"])]
    out += [("android", f"android-{abi}", f"{PACKAGE}-{version}-android-{abi}.apk") for abi in ABIS]
    return out


def sidecar_agrees(path: Path, sha256: str) -> None:
    sidecar = path.with_name(path.name + ".sha256")
    try:
        mode = sidecar.lstat().st_mode
    except FileNotFoundError:
        return
    except OSError as error:
        raise ManifestError(f"cannot inspect {sidecar.name}: {error.strerror}; nothing written") from error
    if not stat.S_ISREG(mode):
        raise ManifestError(f"{sidecar.name} is not a regular file; nothing written")
    try:
        checksum = sidecar.read_text(errors="replace")
    except OSError as error:
        raise ManifestError(f"cannot read {sidecar.name}: {error.strerror}; nothing written") from error
    want = f"{sha256}  {path.name}\n"
    if checksum != want:
        raise ManifestError(f"{sidecar.name} is not the SHA-256 of {path.name}; nothing written")


def manifest_text(tag: str, assets: Path, updates: str, date: int | None = None, floor: str | None = None) -> bytes:
    """The manifest: made at date (seconds since 1970; None: now), for copies from floor on (None: any)."""
    if updates not in ("off", "on"):
        raise ManifestError(f"--updates {updates!r} is not off or on")
    date = int(time.time()) if date is None else date
    if not SECONDS.fullmatch(str(date)):
        raise ManifestError(f"--date {date!r} is not a time in seconds since 1970")
    if floor is not None and not release_version.valid(floor):
        raise ManifestError(f"--min {floor!r} is not {release_version.RULE}")
    if not assets.is_dir():
        raise ManifestError(f"--assets {assets}: not a folder")
    try:
        listed = assets_of(tag)
    except (linux_release.ReleaseError, windows_release.ReleaseError) as error:
        raise ManifestError(str(error)) from error
    if floor is not None and release_version.order(floor) > release_version.order(tag[1:]):
        raise ManifestError(f"--min {floor} is after the release itself ({tag[1:]})")
    lines = ["# xenogears-pc's update manifest: what the in-app updater reads (port/src/update/update_manifest.h).",
             "format=1", *release_version.release_lines(tag[1:]), f"date={date}",
             *([f"min={floor}"] if floor is not None else []), f"page={REPO}/releases/tag/{tag}",
             f"download={REPO}/releases/download/{tag}/", f"updates={updates}"]
    for kind, platform, name in listed:
        path = assets / name
        if path.is_symlink() or (path.exists() and not path.is_file()):
            raise ManifestError(f"{name} is not a regular file; nothing written")
        if not path.is_file():
            continue
        data = path.read_bytes()
        sidecar_agrees(path, hashlib.sha256(data).hexdigest())
        lines.append(f"asset={kind} {platform} {len(data)} {hashlib.sha512(data).hexdigest()} {name}")
    return ("\n".join(lines) + "\n").encode()


def write_new(path: Path, data: bytes, mode: int = 0o644) -> None:
    """A new file of these bytes, never over an existing one."""
    if os.path.lexists(path):
        raise ManifestError(f"{path} already exists; nothing is overwritten")
    fd, tmp = tempfile.mkstemp(dir=path.parent, prefix=f".{path.name}.")
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
        os.chmod(tmp, mode)
        os.link(tmp, path)  # fails if the name appeared meanwhile
    finally:
        os.unlink(tmp)


def openssl(tool: str, *args, data: bytes | None = None) -> bytes:
    env = {"PATH": os.environ.get("PATH", "/usr/bin:/bin")}
    if PASSPHRASE in os.environ:
        env[PASSPHRASE] = os.environ[PASSPHRASE]
    try:
        r = subprocess.run([tool, *[str(a) for a in args]], input=data, capture_output=True, env=env, timeout=120)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise ManifestError(f"openssl ({tool}) could not run: {error}") from error
    if r.returncode != 0:
        detail = " ".join(r.stderr.decode(errors="replace").split())[:300]
        raise ManifestError(f"openssl {args[0]} failed: {detail}")
    return r.stdout


def find_openssl(given: str | None) -> str:
    tool = given or shutil.which("openssl")
    if not tool:
        raise ManifestError("no openssl on PATH (give --openssl)")
    return tool


def passin(key: Path) -> list[str]:
    """OpenSSL's passphrase argument for a key: from the environment when the key is encrypted."""
    text = key.read_text(errors="replace")
    if "ENCRYPTED PRIVATE KEY" not in text:
        return []
    if not os.environ.get(PASSPHRASE):
        raise ManifestError(f"{key.name} is encrypted: set {PASSPHRASE}")
    return ["-passin", f"env:{PASSPHRASE}"]


def public_key(tool: str, key: Path) -> bytes:
    der = openssl(tool, "pkey", "-in", key, *passin(key), "-pubout", "-outform", "DER")
    if len(der) != 44 or der[:12] != ED25519_SPKI:
        raise ManifestError(f"{key.name} is not an Ed25519 key")
    return der[12:]


def check_line(tool: str, text: bytes, line: str, keys: list[bytes]) -> bool:
    parts = line.split()
    if len(parts) != 3 or parts[0] != "ed25519" or not re.fullmatch(r"[0-9a-f]{16}", parts[1]):
        return False
    try:
        signature = base64.b64decode(parts[2], validate=True)
    except ValueError:
        return False
    if len(signature) != 64:
        return False
    for key in keys:
        if key[:8].hex() != parts[1]:
            continue
        with tempfile.TemporaryDirectory(prefix="xg-update-verify-") as work:
            w = Path(work)
            (w / "key.der").write_bytes(ED25519_SPKI + key)
            (w / "data").write_bytes(text)
            (w / "sig").write_bytes(signature)
            try:
                out = openssl(tool, "pkeyutl", "-verify", "-pubin", "-keyform", "DER", "-inkey", w / "key.der",
                              "-rawin", "-in", w / "data", "-sigfile", w / "sig")
            except ManifestError:
                continue
            if b"Signature Verified Successfully" in out:
                return True
    return False


def verify(tool: str, manifest: Path, sig: Path, keys: list[bytes]) -> str:
    text = manifest.read_bytes()
    lines = [l for l in sig.read_text(errors="replace").splitlines() if l.strip()]
    for line in lines:
        if check_line(tool, text, line, keys):
            return line.split()[1]
    raise ManifestError(f"{sig.name}: no line verifies {manifest.name} with the given keys ({len(lines)} lines)")


def sign(tool: str, manifest: Path, key: Path) -> Path:
    sig = manifest.with_name(manifest.name + ".sig")
    if os.path.lexists(sig):
        raise ManifestError(f"{sig} already exists; nothing is overwritten")
    pub = public_key(tool, key)
    with tempfile.TemporaryDirectory(prefix="xg-update-sign-") as work:
        out = Path(work) / "sig"
        openssl(tool, "pkeyutl", "-sign", "-inkey", key, *passin(key), "-rawin", "-in", manifest, "-out", out)
        signature = out.read_bytes()
    if len(signature) != 64:
        raise ManifestError(f"openssl wrote a signature of {len(signature)} bytes, not 64")
    line = f"ed25519 {pub[:8].hex()} {base64.b64encode(signature).decode()}\n"
    if not check_line(tool, manifest.read_bytes(), line, [pub]):
        raise ManifestError("the new signature does not verify; nothing written")
    write_new(sig, line.encode())
    return sig


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = ap.add_subparsers(dest="command", required=True)
    sub.add_parser("names")
    p = sub.add_parser("make")
    p.add_argument("--tag", required=True)
    p.add_argument("--assets", required=True, type=Path)
    p.add_argument("--out", required=True, type=Path)
    p.add_argument("--updates", metavar="off|on", default="off", help="in-app update switch (default: %(default)s)")
    p.add_argument("--date", help="when it is made, in seconds since 1970 (default: now)")
    p.add_argument("--min", help="the lowest release that may install it (default: any)")
    for name in ("sign", "verify", "keygen", "public"):
        p = sub.add_parser(name)
        p.add_argument("--openssl")
        if name in ("sign", "verify"):
            p.add_argument("--manifest", required=True, type=Path)
        if name in ("sign", "public"):
            p.add_argument("--key", required=True, type=Path)
        if name == "verify":
            p.add_argument("--sig", type=Path, metavar="FILE",
                           help="signature file (defaults to the adjacent <manifest>.sig file)")
            p.add_argument("--pubkey", action="append", required=True)
        if name == "keygen":
            p.add_argument("--out", required=True, type=Path)
    a = ap.parse_args(argv)
    try:
        if a.command == "names":
            print(MANIFEST, SIGNATURE, sep="\n")
        elif a.command == "make":
            if not a.out.is_dir():
                raise ManifestError(f"--out {a.out}: not a folder")
            if a.date is not None and not SECONDS.fullmatch(a.date):
                raise ManifestError(f"--date {a.date!r} is not a time in seconds since 1970")
            text = manifest_text(a.tag, a.assets, a.updates, None if a.date is None else int(a.date), a.min)
            write_new(a.out / MANIFEST, text)
            print(a.out / MANIFEST)
        elif a.command == "sign":
            print(sign(find_openssl(a.openssl), a.manifest, a.key))
        elif a.command == "verify":
            keys = []
            for k in a.pubkey:
                if not HEX64.fullmatch(k):
                    raise ManifestError(f"--pubkey {k!r} is not 64 lower-case hex digits")
                keys.append(bytes.fromhex(k))
            sig = a.sig or a.manifest.with_name(a.manifest.name + ".sig")
            print(f"verified: key {verify(find_openssl(a.openssl), a.manifest, sig, keys)}")
        elif a.command == "keygen":
            if not os.environ.get(PASSPHRASE):
                raise ManifestError(f"set {PASSPHRASE}: the new key is encrypted with it")
            if os.path.lexists(a.out):
                raise ManifestError(f"{a.out} already exists; nothing is overwritten")
            tool = find_openssl(a.openssl)
            with tempfile.TemporaryDirectory(prefix="xg-update-keygen-", dir=a.out.parent) as work:
                tmp = Path(work) / "key.pem"
                openssl(tool, "genpkey", "-algorithm", "ed25519", "-aes-256-cbc", "-pass", f"env:{PASSPHRASE}",
                        "-out", tmp)
                os.chmod(tmp, 0o600)
                pub = public_key(tool, tmp)
                os.link(tmp, a.out)
            print(f"public key {pub.hex()} (key id {pub[:8].hex()})")
        elif a.command == "public":
            pub = public_key(find_openssl(a.openssl), a.key)
            print(f"public key {pub.hex()} (key id {pub[:8].hex()})")
    except (ManifestError, OSError) as error:
        print(f"update_manifest: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
