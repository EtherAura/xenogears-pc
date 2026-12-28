#!/usr/bin/env python3
"""Write the WinGet manifests for a Windows setup from its release tag and checksum.

    python packaging/winget_manifest.py --tag v<version> --sha256 <setup>.sha256 --out-dir <dir>

Use an empty or new directory for the version under manifests/e/EtherAura/XenogearsPC/.
The checksum must name that tag's x64 setup. Nothing is downloaded, installed or submitted.
"""
from __future__ import annotations

import argparse
import importlib.util
import re
import sys
from contextlib import ExitStack
from pathlib import Path

IDENTIFIER = "EtherAura.XenogearsPC"
PRODUCT_CODE = "xenogears-pc"
NAME = "Xenogears PC"
PUBLISHER = "xenogears-pc contributors"
OWNER_URL = "https://github.com/EtherAura"
REPO_URL = f"{OWNER_URL}/xenogears-pc"
SCHEMA = "1.28.0"
# sha256sum marks text with a space and binary with an asterisk.
CHECKSUM_LINE = re.compile(r"([0-9a-f]{64}) [ *]([^\s/\\]+)\n?")


class ManifestError(Exception):
    pass


class ManifestParser(argparse.ArgumentParser):
    def error(self, message: str) -> None:
        # Keep one diagnostic and status 1 even if a bad tag looks like an option.
        raise ManifestError(" ".join(message.splitlines()))


def load_release_version():
    """Load the shared tag rules beside this script under python -I without leaving bytecode."""
    path = Path(__file__).resolve().with_name("release_version.py")
    spec = importlib.util.spec_from_file_location("release_version", path)
    module = importlib.util.module_from_spec(spec)
    dont_write, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = dont_write
    return module


release_version = load_release_version()


def read_checksum(path: Path, setup: str) -> str:
    if not path.is_file():
        raise ManifestError(f"{str(path)!r}: no such checksum file")
    try:
        text = path.read_bytes().decode("ascii")
    except UnicodeDecodeError as error:
        raise ManifestError(f"{path.name!r}: checksum is not ASCII") from error
    match = CHECKSUM_LINE.fullmatch(text)
    if not match:
        raise ManifestError(f"{path.name!r}: expected one sha256sum line with a lowercase SHA-256 and {setup}")
    if match[2] != setup:
        raise ManifestError(f"{path.name!r}: checksum names {match[2]!r}, expected {setup}")
    return match[1].upper()


def manifests(tag: str, checksum: Path) -> dict[str, str]:
    version = release_version.version_of_tag(tag)
    if version is None:
        raise ManifestError(f"release tag {tag!r} is not {release_version.TAG_RULE}")
    setup = f"xenogears-pc-{version}-windows-x64-setup.exe"
    digest = read_checksum(checksum, setup)

    header = f'PackageIdentifier: {IDENTIFIER}\nPackageVersion: "{version}"\n'
    return {
        f"{IDENTIFIER}.installer.yaml": header + f"""InstallerType: nullsoft
Scope: machine
InstallModes:
  - interactive
  - silent
  - silentWithProgress
ElevationRequirement: elevationRequired
UpgradeBehavior: install
ProductCode: {PRODUCT_CODE}
AppsAndFeaturesEntries:
  - DisplayName: "{NAME}"
    Publisher: "{PUBLISHER}"
    DisplayVersion: "{version}"
    ProductCode: {PRODUCT_CODE}
ExpectedReturnCodes:
  - InstallerReturnCode: 2
    ReturnResponse: packageInUseByApplication
Installers:
  - Architecture: x64
    InstallerUrl: {REPO_URL}/releases/download/{tag}/{setup}
    InstallerSha256: "{digest}"
ManifestType: installer
ManifestVersion: {SCHEMA}
""",
        f"{IDENTIFIER}.locale.en-US.yaml": header + f"""PackageLocale: en-US
PackageName: {NAME}
Publisher: {PUBLISHER}
PublisherUrl: {OWNER_URL}
PublisherSupportUrl: {REPO_URL}/issues
PackageUrl: {REPO_URL}
License: GPL-3.0-or-later
LicenseUrl: {REPO_URL}/blob/{tag}/port/COPYING
ReleaseNotesUrl: {REPO_URL}/releases/tag/{tag}
ShortDescription: "A native PC port of Xenogears that requires the player's original game discs."
ManifestType: defaultLocale
ManifestVersion: {SCHEMA}
""",
        f"{IDENTIFIER}.yaml": header + f"""DefaultLocale: en-US
ManifestType: version
ManifestVersion: {SCHEMA}
""",
    }


def write_manifests(tag: str, checksum: Path, out_dir: Path) -> None:
    files = manifests(tag, checksum)
    if out_dir.exists():
        if not out_dir.is_dir():
            raise ManifestError(f"{str(out_dir)!r}: not a directory")
        if any(out_dir.iterdir()):
            raise ManifestError(f"{str(out_dir)!r}: output directory is not empty")
    else:
        out_dir.mkdir(parents=True)

    # Register each new file before writing so even a failed write or close is undone.
    with ExitStack() as rollback:
        for name, text in files.items():
            path = out_dir / name
            with path.open("xb") as stream:
                rollback.callback(path.unlink, missing_ok=True)
                stream.write(text.encode("utf-8"))
        rollback.pop_all()


def main() -> int:
    ap = ManifestParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--tag", required=True, help="the release tag, vYYYY.MM.N or vYYYY.MM.DD.R")
    ap.add_argument("--sha256", type=Path, required=True, help="the Windows setup's .sha256 file")
    ap.add_argument("--out-dir", type=Path, required=True, help="an empty or new folder for this version")
    try:
        args = ap.parse_args()
        write_manifests(args.tag, args.sha256, args.out_dir)
    except (ManifestError, OSError) as error:
        print(f"winget_manifest: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
