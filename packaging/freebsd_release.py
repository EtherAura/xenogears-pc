#!/usr/bin/env python3
"""The FreeBSD release: one package of the US and Japanese builds, each one executable with both engines.

Runs on FreeBSD 15 amd64 (pkg create, readelf, ldd and pkg which, for the dependencies). Its input is, per
region, the stage that `cmake --install <build> --strip --prefix <stage>` writes for the port's FreeBSD
Release build of both engines (-DXG_ENGINE=both -DXG_PACKAGE_VERSION=<version>; on FreeBSD its release.txt
names the kind freebsd, port/cmake/deb.cmake), and that build's folder. Each region's stage gets the checks
of the Linux tarball's (packaging/linux_release.py): only what the port's install makes, the executable
through this checkout's payload audit against that region's module images, and both state schemas against
the executable's bytes. packaging/build-freebsd-release.sh builds the two and runs this.

The package installs under /usr/local:

  bin/xenogears-pc                                     starts the US executable, or with --jp the Japanese
  libexec/xenogears-pc/<us|jp>/xenogears               a region's executable with both engines, and beside it
  libexec/xenogears-pc/<us|jp>/xenogears.xgschema      each engine's state schema, under the name that engine
  libexec/xenogears-pc/<us|jp>/xenogears-enhanced.xgschema  looks for (port/src/system/stateportable.c)
  libexec/xenogears-pc/share/xenogears-pc/release.txt  bin/.. of both executables (port/src/system/release.h)
  share/applications/xenogears.desktop                 the port's entry, starting xenogears-pc (its setup
                                                       screen action, xenogears-pc --setup)
  share/icons/hicolor/scalable/apps/xenogears.svg
  share/doc/xenogears-pc/                              the licences

Its dependencies are the packages of the libraries the executables link, and vulkan-loader, which SDL opens
at run time. The update check opens libcurl at run time too; without the curl package there is no check.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path, PurePosixPath

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))  # build-freebsd-release.sh runs this with python -I

import linux_release  # noqa: E402

PACKAGE = linux_release.PACKAGE
PREFIX = PurePosixPath("/usr/local")
REGIONS = ("us", "jp")
LIBEXEC = PurePosixPath("libexec") / PACKAGE
LAUNCHER = PurePosixPath("bin") / PACKAGE
KIND = "freebsd"
ABI = "FreeBSD:15:amd64"
ELFOSABI_FREEBSD = 9
# SDL opens the Vulkan loader with dlopen, so no NEEDED entry names it.
RUN_TIME = ("vulkan-loader",)
INSTALL_MESSAGE = (
    "Vulkan requires a graphics driver. For AMD and Intel GPUs, install drm-kmod and mesa-dri. "
    "For NVIDIA GPUs, install nvidia-driver."
)
LAUNCHER_TEXT = f"""#!/bin/sh
# Xenogears PC: the US build, or with --jp the Japanese one. The other arguments go to the game.
region=us
case "${{1-}}" in
    --us|--jp) region=${{1#--}}; shift ;;
esac
exec {PREFIX}/{LIBEXEC}/"$region"/xenogears "$@"
"""
COMMENT = "Native Xenogears PC port for owner-provided discs"
DESCRIPTION = ("US and Japanese builds, each with the Original and Enhanced engines. It needs a driver with "
               "Vulkan 1.1 or later and the player's own disc images; none is included.")
SCHEMA_NAMES = tuple(PurePosixPath(s).name for s in linux_release.SCHEMAS)


class ReleaseError(Exception):
    pass


def release_names(tag: str) -> dict[str, str]:
    """The version and the asset names of a release tag."""
    try:
        version = linux_release.release_names(tag)["version"]  # its tag rules are the release's
    except linux_release.ReleaseError as error:
        raise ReleaseError(str(error)) from error
    pkg = f"{PACKAGE}-{version}-freebsd15-amd64.pkg"
    return {"version": version, "pkg": pkg, "sha256": f"{pkg}.sha256"}


def release_text(version: str) -> bytes:
    return f"version={version}\nkind={KIND}\n".encode()


def check_freebsd_elf(data: bytes, rel: str) -> None:
    if len(data) < 64 or data[:4] != b"\x7fELF" or data[7] != ELFOSABI_FREEBSD:
        raise ReleaseError(f"{rel}: not a FreeBSD ELF executable (EI_OSABI {data[7] if len(data) > 7 else '?'}); "
                           "build it on FreeBSD")


def desktop_entry(data: bytes) -> bytes:
    """The port's desktop entry, starting the launcher instead of an executable in bin/: the game's Exec line
    and each action's (the setup screen's, xenogears --setup), with their options."""
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError as error:
        raise ReleaseError(f"{linux_release.DESKTOP}: not valid UTF-8") from error
    lines = text.splitlines(keepends=True)
    execs = [i for i, line in enumerate(lines) if line.startswith("Exec=")]
    commands = [lines[i].rstrip("\n") for i in execs]
    if not commands or commands[0] != "Exec=xenogears" or any(
            c != "Exec=xenogears" and not c.startswith("Exec=xenogears --") for c in commands):
        raise ReleaseError(f"{linux_release.DESKTOP}: expected Exec lines that start xenogears, the first with no "
                           "option")
    for i in execs:
        lines[i] = f"Exec={PACKAGE}" + lines[i][len("Exec=xenogears"):]
    return "".join(lines).encode()


def region_files(files: list[dict], region: str, version: str) -> dict[str, dict]:
    """One region's checked stage as package paths (under the prefix): {path: {"data", "mode"}}."""
    out = {}
    want = release_text(version)
    for f in files:
        rel = f["rel"]
        if rel == linux_release.EXECUTABLE:
            check_freebsd_elf(f["data"], rel)
            path = LIBEXEC / region / "xenogears"
        elif rel in linux_release.SCHEMAS:
            path = LIBEXEC / region / PurePosixPath(rel).name
        elif rel == linux_release.RELEASE:
            if f["data"] != want:
                raise ReleaseError(f"{region} stage: {rel} is {f['data'][:80]!r}, not {want!r} (configure the build "
                                   f"with -DXG_PACKAGE_VERSION={version}, on FreeBSD)")
            path = LIBEXEC / linux_release.RELEASE
        elif rel == linux_release.DESKTOP:
            out[rel] = {"data": desktop_entry(f["data"]), "mode": linux_release.FILE_MODE}
            continue
        else:
            path = PurePosixPath(rel)
        out[path.as_posix()] = {"data": f["data"], "mode": f["mode"]}
    if (LIBEXEC / linux_release.RELEASE).as_posix() not in out:
        raise ReleaseError(f"{region} stage: no {linux_release.RELEASE} (configure the build with "
                           f"-DXG_PACKAGE_VERSION={version})")
    return out


def merge(regions: dict[str, dict[str, dict]]) -> dict[str, dict]:
    """The package's files: each region's, the files they share the same bytes in both."""
    out: dict[str, dict] = {}
    for region, files in regions.items():
        for path, f in files.items():
            if path in out and out[path]["data"] != f["data"]:
                raise ReleaseError(f"{path}: the {region} stage's differs from the other region's")
            out[path] = f
    out[LAUNCHER.as_posix()] = {"data": LAUNCHER_TEXT.encode(), "mode": linux_release.EXE_MODE}
    return dict(sorted(out.items()))


def output(*command: str) -> str:
    return subprocess.check_output(command, text=True, stdin=subprocess.DEVNULL).strip()


def runtime_packages(executables: list[Path]) -> dict[str, dict[str, str]]:
    """The packages of the libraries the executables link (outside the base system), and RUN_TIME's."""
    names = set(RUN_TIME)
    for executable in executables:
        needed = re.findall(r"\(NEEDED\).*?\[([^]]+)\]", output("readelf", "-d", str(executable)))
        paths = dict(line.split("\t", 1) for line in output("ldd", "-f", r"%o\t%p\n", str(executable)).splitlines()
                     if "\t" in line)
        for name in needed:
            path = Path(paths.get(name, ""))
            if not path.is_absolute() or not path.is_file():
                raise ReleaseError(f"{executable.name}: no installed library for {name}")
            if path.is_relative_to("/lib") or path.is_relative_to("/usr/lib"):
                continue  # the base system's
            names.add(output("pkg", "which", "-q", str(path)))
    deps = {}
    for name in sorted(names):
        found = output("pkg", "query", r"%n\t%o\t%v", name).split("\t")
        if len(found) != 3:
            raise ReleaseError(f"pkg query {name}: not one installed package")
        deps[found[0]] = {"origin": found[1], "version": found[2]}
    return deps


def manifest(version: str, deps: dict) -> dict:
    return {"name": PACKAGE, "version": version, "origin": f"games/{PACKAGE}", "comment": COMMENT,
            "desc": DESCRIPTION, "maintainer": "EtherAura", "www": "https://github.com/EtherAura/xenogears-pc",
            "prefix": str(PREFIX), "abi": ABI, "categories": ["games"], "licenses": ["GPLv3+"],
            "licenselogic": "single", "deps": deps}


def checked_stage(stage: Path, build: Path, region: str) -> tuple[list[dict], list[str]]:
    """A region's stage, read and checked as the Linux tarball's is: (its files, the verdicts)."""
    try:
        files = linux_release.read_stage(stage)
        build = linux_release.audit_build(build, region)
        verdicts = linux_release.audit(files, build, region) + linux_release.check_schemas(files)
        linux_release.unchanged(stage, files)
    except linux_release.ReleaseError as error:
        raise ReleaseError(f"{region}: {error}") from error
    return files, verdicts


def package(tag: str, stages: dict[str, tuple[Path, Path]], out_dir: Path) -> dict:
    """The package and its .sha256, written into out_dir as new files once both regions passed their checks."""
    names = release_names(tag)
    version = names["version"]
    if sorted(stages) != sorted(REGIONS):
        raise ReleaseError(f"a stage and a build of each of {', '.join(REGIONS)} are needed")
    abi = output("pkg", "config", "ABI")
    if abi != ABI:
        raise ReleaseError(f"this system's package ABI is {abi}, not {ABI}")
    final = [out_dir / names["pkg"], out_dir / names["sha256"]]
    taken = [p.name for p in final if os.path.lexists(p)]
    if taken:
        raise ReleaseError(f"--out-dir {out_dir} already holds {', '.join(taken)}; nothing is overwritten")
    read, verdicts = {}, []
    for region in REGIONS:
        files, said = checked_stage(*stages[region], region)
        read[region] = files
        verdicts += [f"{region}: {line}" for line in said]
    files = merge({region: region_files(read[region], region, version) for region in REGIONS})
    out_dir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".freebsd-release-", dir=out_dir) as temporary:
        scratch = Path(temporary)
        root = scratch / "root"
        top = root / PREFIX.relative_to("/")
        executables = []
        for path, f in files.items():
            dest = top / path
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(f["data"])
            dest.chmod(f["mode"])
            if PurePosixPath(path).parent.parent == LIBEXEC and PurePosixPath(path).name == "xenogears":
                executables.append(dest)
        metadata = scratch / "metadata"
        metadata.mkdir()
        (metadata / "+MANIFEST").write_text(json.dumps(manifest(version, runtime_packages(executables)), indent=2)
                                            + "\n")
        (metadata / "+DISPLAY").write_text(
            json.dumps([{"type": "install", "message": INSTALL_MESSAGE}], indent=2) + "\n",
            encoding="utf-8",
        )
        plist = metadata / "plist"
        plist.write_text("".join(f"{path}\n" for path in files))
        made = scratch / "made"
        made.mkdir()
        subprocess.run(["pkg", "create", "-r", str(root), "-m", str(metadata), "-p", str(plist), "-o", str(made)],
                       check=True, stdin=subprocess.DEVNULL)
        built = made / f"{PACKAGE}-{version}.pkg"
        listed = {line.lstrip("/") for line in output("tar", "-tf", str(built)).splitlines()
                  if not line.startswith("+")}
        if listed != {(PREFIX.relative_to("/") / p).as_posix() for p in files}:
            raise ReleaseError(f"{built.name}: pkg create packaged other files than the plist names")
        digest = hashlib.sha256(built.read_bytes()).hexdigest()
        line = scratch / names["sha256"]
        line.write_text(f"{digest}  {names['pkg']}\n")
        written: list[Path] = []
        try:
            linux_release.publish(built, final[0], written)
            linux_release.publish(line, final[1], written)
        except (OSError, linux_release.ReleaseError) as error:
            for path in written:
                path.unlink(missing_ok=True)
            raise ReleaseError(str(error)) from error
    return {"pkg": str(final[0]), "sha256": str(final[1]), "digest": digest, "check": verdicts}


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = ap.add_subparsers(dest="command", required=True)
    p = sub.add_parser("names", help="the version and asset names of a tag")
    p.add_argument("--tag", required=True, help="the release tag, vYYYY.MM.N or vYYYY.MM.DD.R")
    p = sub.add_parser("package", help="the package and its .sha256 from the US and JP stages")
    p.add_argument("--tag", required=True, help="the release tag, vYYYY.MM.N or vYYYY.MM.DD.R")
    for region in REGIONS:
        p.add_argument(f"--{region}-stage", type=Path, required=True,
                       help=f"what cmake --install --strip --prefix wrote for the {region.upper()} build (only read)")
        p.add_argument(f"--{region}-build", type=Path, required=True,
                       help=f"the {region.upper()} build folder, -DXG_ENGINE=both (only read)")
    p.add_argument("--out-dir", type=Path, required=True, help="where the two assets go (made if missing)")
    args = ap.parse_args(argv)
    try:
        if args.command == "names":
            for key, value in release_names(args.tag).items():
                print(f"{key}={value}")
            return 0
        if not sys.platform.startswith("freebsd"):
            raise ReleaseError("run it on FreeBSD 15 amd64: pkg create and the dependencies are that system's")
        stages = {r: (getattr(args, f"{r}_stage"), getattr(args, f"{r}_build")) for r in REGIONS}
        result = package(args.tag, stages, args.out_dir)
        for key, value in result.items():
            for item in value if isinstance(value, list) else [value]:
                print(f"{key}={item}")
    except (ReleaseError, OSError, subprocess.CalledProcessError) as error:
        print(f"freebsd_release: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
