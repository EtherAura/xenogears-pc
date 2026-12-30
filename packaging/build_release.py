"""Build the audited desktop release assets from a public port checkout.

Two builders compile the game, each a root filesystem in the cache made from a
recipe beside this file that names its base image by digest and takes its
packages from one snapshot of its distribution's archive, so everyone who
builds gets the same compilers: deb_ubuntu.Dockerfile for Linux (GCC 15) and
mingw_debian.Dockerfile for Windows (MinGW-w64 GCC 16). Both run under
bubblewrap with no network.

A release holds one executable per platform, bin/xenogears and xenogears.exe,
with both engines in it (port/CMakeLists.txt XG_ENGINE=both), a state schema
per engine beside it, and link tables per engine. An executable of the Enhanced
engine alone (bin/xenogears-enhanced, xenogears-enhanced.exe, which the
releases with an executable per engine held) is refused wherever it turns up:
in a builder's stage and in a package.

With --discs, the player's US Disc 1 image: the Windows and Linux assets, each
executable through the payload audit before it is packaged, the Steam Deck's
archive (the Linux tarball's files and the two libraries the game loads, built
from pinned sources in a third builder, steamdeck_debian.Dockerfile:
packaging/steamdeck_release.py), and the release's link tables,
xenogears-pc-<version>-link-tables.tar.gz: what a checkout links from instead of
the disc (port/CMakeLists.txt XG_LINK_FROM), as addresses, sizes, offsets and
hashes, never game bytes. Both desktop builds write both engines' tables as they
build. Each platform's executable, audited and required to be the bytes just
packaged, is recorded with each engine's tables by its SHA-256, beside a digest
of the sources it was built from (executable.json). The names of the functions
in both executables, which the packaged ones no longer hold, stay in the cache's
crash-symbols folder for the newest 25 versions: tools/crash_symbols.py names a
crash report's calls from them.

With --discs and --both-releases, give both Disc 1 images. Each executable
plays the US and the Japanese discs and comes with a state schema and link
tables for each engine of each release. This is the US build. Leave out
--region, including with --write-tables or --write-linux.

With --discs and --write-tables DIR: those tables as files in DIR and nothing
else (for a checkout of one's own: DIR is its port/link-tables), for the US
release or, with --region jp and the JP Disc 1 image in --discs, the JP one.
With --both-releases, DIR holds both us/ and jp/.

With --discs and --write-linux DIR: one Linux tarball and its .sha256 in DIR
and nothing else. It holds one release (--region, default us) or, with
--both-releases, both. It is built in the Linux builder with the release's
configuration and packaged as the release's is (the one executable with both
engines, its payload audit, each engine's state schema checked against it).
It is no release asset. By default the release's Linux tarball is US. The
release run keeps a JP one beside its save-state corpus, so the state-compat
gate loads states both ways in JP too (tools/state_corpus.py release --build).

Without --discs, build the Linux and Windows executables in the same builders
from a release's link-tables.tar.gz (--tables FILE) or the checkout's own
port/link-tables. With both US and JP layouts, each executable plays both
releases. Otherwise the default is US. Use --region us or --region jp to
build one release. Use --only linux or --only windows to build one platform.
No disc is read. Without the images there is no payload audit or packaging.
The executables go into new folders of --out with their SHA-256 beside them,
and each is compared with the one every engine's tables record. For the same
releases and sources it must be the same bytes, which passed the audit when
the tables were made (a difference is a failure). With other sources or
releases there is nothing to compare, which --reproduce turns into a failure.
The default cache gets the builders (and for Windows the pinned library
sources) when it has none (Docker, network). A cache named with --cache is
never fetched into.
"""

from __future__ import annotations

import argparse
import datetime
import errno
import gzip
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
from collections.abc import Callable
from functools import partial
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))  # the shell entry point invokes Python with -I

import deb_assets
import linux_release
import release_inputs
import release_version
import steamdeck_release
import windows_release

BUILDER_RECIPE = HERE / "deb_ubuntu.Dockerfile"
MINGW_RECIPE = HERE / "mingw_debian.Dockerfile"
STEAMDECK_RECIPE = HERE / "steamdeck_debian.Dockerfile"  # builds no executable: the Steam Deck archive's libraries
# A builder's root is complete when it holds this regular file (Debian's x86_64-w64-mingw32-gcc is a symbolic link
# through /etc/alternatives, which only resolves inside it).
UBUNTU_MARK, MINGW_MARK = "usr/bin/makensis", "usr/bin/x86_64-w64-mingw32-gcc-posix"
STEAMDECK_MARK = "usr/bin/meson"
PYTHON_TOOLS = ("splat64[mips]", "spimdisasm", "rabbitizer", "pyyaml")
# Same pinned wheel as build-android-release.sh (CVE-2026-133949).
PIP_FLOOR = (26, 2, 2)
PIP_WHEEL_URL = ("https://files.pythonhosted.org/packages/3f/06/"
                 "3e4420302363fbb71be3c7f35ce042f54bfca330e3e66b3a2e3c4cca579f/pip-26.2.2-py3-none-any.whl")
PIP_WHEEL_SHA256 = "fd7f4dfa8190e014013b9f08f3e973f4e4c26ffd179a204895533a7254813a70"
DEFAULT_CACHE = Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache") / "xenogears-pc"
REGIONS = ("us", "jp")
PLATFORMS = ("linux", "windows")
# One executable per platform holds both engines (the build's XG_ENGINE=both), with a state schema per engine
# beside it (port/src/system/stateportable.c: each engine looks for its own) and link tables per engine.
ENGINES = ("original", "enhanced")
EXECUTABLE = {"linux": "bin/xenogears", "windows": "xenogears.exe"}  # what the build of both engines installs
SCHEMAS = {"linux": ("share/xenogears-pc/xenogears.xgschema", "share/xenogears-pc/xenogears-enhanced.xgschema"),
           "windows": ("xenogears.xgschema", "xenogears-enhanced.xgschema")}  # the Original's, the Enhanced's
JP_SCHEMAS = {"linux": linux_release.JP_SCHEMAS, "windows": windows_release.JP_SCHEMAS}
# An executable of the Enhanced engine alone and a desktop entry for one, which the releases with an executable
# per engine held: never in a release now, so a stage or a package that holds one is refused.
ENGINE_ALONE = {"linux": ("bin/xenogears-enhanced", "share/applications/xenogears-enhanced.desktop"),
                "windows": ("xenogears-enhanced.exe",)}
# port/CMakeLists.txt XG_TABLES_CONFIG, in the builders: one set of link tables per engine
TABLES_CONFIG = {"linux": "{engine}-linux-x86_64", "windows": "{engine}-windows-x86_64"}
LINUX_BUILD = "{region}-both"  # packaging/build-linux-executables.sh: the build of both engines, in /work/build
WINDOWS_BUILD = "win-{region}-dist"  # tools/build_windows.sh --dist --engine both: the same, in build/pc
ENHANCED = "enhanced"  # in a build of both engines, the build of the Enhanced engine inside it: <build>/enhanced
# In the US build around the four parts (XG_BOTH_RELEASES), the builds of the Japanese release's engines inside it
# (port/CMakeLists.txt; tools/link_tables.py JP_PARTS)
JP_PARTS = {"original": "jp", "enhanced": "jp-enhanced"}
RECORD = "executable.json"  # beside a configuration's tables: the executable a disc-backed build made of them
TABLES_ASSET = "{package}-{version}-link-tables.tar.gz"  # the release's link tables: one folder, link-tables/
TABLES_FOLDER = "link-tables"
AUDIT_OK = "payload ok: "
CRASH_SYMBOLS = "crash-symbols"  # in the cache: the functions' names of released executables, by version
CRASH_SYMBOLS_KEEP = 25  # versions
UNSTRIPPED = "unstripped.exe"  # in the work folder: the Windows executable as linked


class ReleaseError(Exception):
    pass


def run(*argv, **kwargs):
    return subprocess.run([str(part) for part in argv], stdin=subprocess.DEVNULL, check=True, **kwargs)


def python_pins() -> list[str]:
    # requirements.txt pins each package by hash: "name==version \" on its first line, "--hash=..." after.
    entries = dict(line.split()[0].split("==", 1) for line in (ROOT / "requirements.txt").read_text().splitlines()
                   if line[:1] not in ("#", " ", "") and "==" in line)
    if missing := set(PYTHON_TOOLS) - entries.keys():
        raise ReleaseError(f"requirements.txt lacks release tooling pins for {', '.join(sorted(missing))}")
    return [f"{name}=={entries[name]}" for name in PYTHON_TOOLS]


def cached_tools(cache: Path, pins: list[str]) -> tuple[Path, Path, Path]:
    """The cache's Python tools, Linux builder and Windows builder, each named by what it is made from."""
    pip_floor = ".".join(map(str, PIP_FLOOR))
    python_inputs = [sys.version, *pins, PIP_WHEEL_URL, PIP_WHEEL_SHA256, pip_floor]
    python_key = hashlib.sha256(b"\0".join(s.encode() for s in python_inputs)).hexdigest()[:16]
    ubuntu_key = hashlib.sha256(BUILDER_RECIPE.read_bytes()).hexdigest()[:16]
    mingw_key = hashlib.sha256(MINGW_RECIPE.read_bytes()).hexdigest()[:16]
    return cache / f"python-{python_key}", cache / f"ubuntu-{ubuntu_key}", cache / f"mingw-{mingw_key}"


def steamdeck_builder(cache: Path) -> Path:
    """The cache's builder of the Steam Deck archive's libraries, named by its recipe as the others are."""
    return cache / f"steamdeck-{hashlib.sha256(STEAMDECK_RECIPE.read_bytes()).hexdigest()[:16]}"


def cache_move(source: Path, dest: Path, marker: str) -> None:
    try:
        source.rename(dest)
    except OSError as error:
        if error.errno not in (errno.EEXIST, errno.ENOTEMPTY) or not (dest / marker).is_file():
            raise


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        return None


def bootstrap_pip(python: Path, staging: Path) -> None:
    wheel = staging / PIP_WHEEL_URL.rsplit("/", 1)[1]
    opener = urllib.request.build_opener(NoRedirect())
    with opener.open(PIP_WHEEL_URL, timeout=60) as response, wheel.open("xb") as output:
        shutil.copyfileobj(response, output)
    if hashlib.sha256(wheel.read_bytes()).hexdigest() != PIP_WHEEL_SHA256:
        raise ReleaseError("pinned pip wheel failed SHA-256 verification")

    pip = (python, "-I", "-m", "pip", "--isolated")
    run(*pip, "install", "--disable-pip-version-check", "--no-index", "--no-deps", "--force-reinstall", wheel,
        env={**os.environ, "PIP_CONFIG_FILE": os.devnull})
    version = run(*pip, "--version", capture_output=True, text=True).stdout.strip()
    match = re.fullmatch(r"pip ([0-9]+(?:\.[0-9]+){1,2}) from .+ \(python [0-9.]+\)", version)
    installed = tuple(map(int, match[1].split("."))) if match else ()
    if (installed + (0, 0, 0))[:3] < PIP_FLOOR:
        floor = ".".join(map(str, PIP_FLOOR))
        raise ReleaseError(f"expected a valid pip >= {floor} in {python} (got: {version})")


def fetch(cache: Path, pins: list[str], python: Path, ubuntu: Path, mingw: Path) -> None:
    """Prepare dependencies, with no disc path or release output."""
    cache.mkdir(parents=True, exist_ok=True)
    run(sys.executable, "-I", "-B", ROOT / "tools/deps.py", "fetch", "--cache", cache)
    if not (python / "bin/python3").is_file():
        with tempfile.TemporaryDirectory(prefix=".python-", dir=cache) as temp:
            env = Path(temp) / "env"
            run(sys.executable, "-I", "-m", "venv", env)
            bootstrap_pip(env / "bin/python3", Path(temp))
            run(env / "bin/python3", "-I", "-m", "pip", "--isolated", "install",
                "--disable-pip-version-check", "--no-cache-dir", *pins)
            cache_move(env, python, "bin/python3")
    fetch_image(cache, BUILDER_RECIPE, ubuntu, UBUNTU_MARK)
    fetch_image(cache, MINGW_RECIPE, mingw, MINGW_MARK)
    fetch_image(cache, STEAMDECK_RECIPE, steamdeck_builder(cache), STEAMDECK_MARK)


def fetch_free(cache: Path, ubuntu: Path, mingw: Path, platforms: tuple[str, ...]) -> None:
    """What a build without a disc needs: the builders of its platforms, and Windows's library sources."""
    cache.mkdir(parents=True, exist_ok=True)
    if "linux" in platforms:
        fetch_image(cache, BUILDER_RECIPE, ubuntu, UBUNTU_MARK)
    if "windows" in platforms:
        run(sys.executable, "-I", "-B", ROOT / "tools/deps.py", "fetch", "--cache", cache)
        fetch_image(cache, MINGW_RECIPE, mingw, MINGW_MARK)


def fetch_image(cache: Path, recipe: Path, dest: Path, marker: str) -> None:
    """A builder's root filesystem from its recipe, built by Docker from an empty folder and exported."""
    if (dest / marker).is_file():
        return
    kind = dest.name.split("-", 1)[0]
    with tempfile.TemporaryDirectory(prefix=f".{kind}-", dir=cache) as temp:
        temp = Path(temp)
        context = temp / "context"
        context.mkdir()
        image = f"xenogears-pc-{'deb' if kind == 'ubuntu' else kind}:{dest.name}"
        run("docker", "build", "--platform", "linux/amd64", "--file", recipe, "--tag", image, context)
        container = run("docker", "create", "--platform", "linux/amd64", "--pull", "never",
                        "--network", "none", image, capture_output=True, text=True).stdout.strip()
        archive = temp / "rootfs.tar"
        try:
            run("docker", "export", "--output", archive, container)
        finally:
            run("docker", "rm", container)
        rootfs = temp / "rootfs"
        rootfs.mkdir()
        run("tar", "--extract", "--file", archive, "--directory", rootfs, "--no-same-owner", "--no-overwrite-dir")
        if not (rootfs / marker).is_file():
            raise ReleaseError(f"the builder made from {recipe.name} does not contain {marker}")
        cache_move(rootfs, dest, marker)


def asset_names(tag: str) -> tuple[list[str], str]:
    windows = windows_release.package_names(windows_release.release_names(tag))
    linux = linux_release.release_names(tag)
    steamdeck = steamdeck_release.release_names(tag)
    version = deb_assets.version_from_tag(tag)
    deb = f"{deb_assets.PACKAGE}_{version}_{deb_assets.ARCH}.deb"
    tables = tables_asset(tag)
    return [*windows, linux["tarball"], linux["sha256"], steamdeck["tarball"], steamdeck["sha256"],
            deb, f"{deb}.sha256", f"{deb}.cdx.json", tables, f"{tables}.sha256"], deb


def tables_asset(tag: str) -> str:
    return TABLES_ASSET.format(package=linux_release.PACKAGE, version=linux_release.release_names(tag)["version"])


def check_out(out: Path, names: list[str]) -> None:
    if out.is_symlink() or (out.exists() and not out.is_dir()):
        raise ReleaseError(f"--out {out}: expected a directory")
    if collisions := [name for name in names if os.path.lexists(out / name)]:
        raise ReleaseError(f"--out {out} already holds {', '.join(collisions)}")


def host_sandbox(work: Path, cwd: Path, *inputs: Path) -> list[str]:
    # NSIS uses /tmp for its mapped compression buffer even with TMPDIR set.
    argv = ["bwrap", "--die-with-parent", "--unshare-net", "--unshare-ipc", "--ro-bind", "/", "/",
            "--dev-bind", "/dev", "/dev", "--proc", "/proc", "--tmpfs", "/tmp"]
    for folder in dict.fromkeys(inputs):
        if folder.is_relative_to("/tmp") and not folder.is_relative_to(work):
            argv.extend(("--ro-bind", str(folder), str(folder)))
    return [*argv, "--bind", str(work), str(work), "--setenv", "TMPDIR", str(work / "tmp"),
            "--chdir", str(cwd), "--"]


def extract_and_configure(work: Path, tree: Path, python: Path, images: dict[str, Path]) -> None:
    """Check and extract each Disc 1 image, then configure all the regions together."""
    command = [*host_sandbox(work, tree, python, *(image.parent for image in images.values())),
               python / "bin/python3", "-E", "-s", "-B"]
    for region, image in images.items():
        run(*command, "tools/extract.py", region, "--image", image, "--check-image")
    run(*command, "tools/configure.py", *images)


def build_windows(work: Path, tree: Path, cache: Path, python: Path, ubuntu: Path, mingw: Path,
                  discs: Path, tag: str, pending: Path, makensis: str | None, tables: Path,
                  both_releases: bool = False) -> None:
    """The Windows assets, built in the Windows builder; each engine's link tables into tables/<engine>/, each with
    the SHA-256 of the one executable's installed bytes; and that executable as it was linked, work/UNSTRIPPED."""
    env = dict(os.environ, PATH=os.pathsep.join([str(python / "bin"), os.environ.get("PATH", os.defpath)]))
    if makensis is None:
        env.update(NSISDIR=str(ubuntu / "usr/share/nsis"), NSISCONFDIR=str(ubuntu / "etc"))
        makensis = str(ubuntu / "usr/bin/makensis")
    run(*host_sandbox(work, tree, cache, discs, Path(makensis).parent),
        "bash", tree / "packaging/build-windows-zip.sh", "--installer",
        "--makensis", makensis, "--discs", discs, "--cache", cache, "--version", tag,
        "--out", pending, "--scratch", work, "--builder", mingw, "--tables-out", tables,
        "--unstripped", work / UNSTRIPPED, *(["--both-releases"] if both_releases else []), env=env)


def windows_builder(mingw: Path, work: Path, cache: Path, *command) -> None:
    """Run a command in the Windows builder: work at /work/w (its tree at /work/w/tree), the cache read-only at
    /work/cache, no network, as packaging/build-windows-zip.sh --builder does."""
    run("bwrap", "--die-with-parent", "--unshare-net", "--unshare-ipc", "--clearenv", "--ro-bind", mingw, "/",
        "--dev", "/dev", "--proc", "/proc", "--tmpfs", "/tmp", "--tmpfs", "/work", "--bind", work, "/work/w",
        "--ro-bind", cache, "/work/cache", "--setenv", "HOME", "/tmp", "--setenv", "PATH", "/usr/bin:/bin",
        "--setenv", "LC_ALL", "C.UTF-8", "--setenv", "SOURCE_DATE_EPOCH", os.environ.get("SOURCE_DATE_EPOCH") or "0",
        "--setenv", "XG_DEPS_CACHE", "/work/cache",
        "--setenv", "TMPDIR", "/work/w/tmp", "--setenv", "PYTHONDONTWRITEBYTECODE", "1",
        "--setenv", "GIT_CEILING_DIRECTORIES", "/work/w", "--chdir", "/work/w/tree", "--", *command)


def windows_executable(work: Path, mingw: Path, cache: Path, region: str, tag: str, *, audit: bool, tables: bool,
                       both_releases: bool = False) -> Path:
    """The Windows executable of the release tag with both engines, built in work/tree by tools/build_windows.sh
    --dist --engine both in the Windows builder (with the payload audit, or without for a tree that has no disc
    images; with each engine's link tables written, or not), installed into work/windows-stage; that folder, which
    must hold the executable and each engine's state schema, and no executable of one engine."""
    options = [*(["--jp"] if region == "jp" else []), "--dist", "--release", tag[1:], *([] if audit else ["--no-audit"]),
               *(["--write-tables"] if tables else []), "--engine", "both"]
    if both_releases:
        options.append("--both-releases")
    windows_builder(mingw, work, cache, "bash", "/work/w/tree/tools/build_windows.sh", *options, "/work/w/windows-stage")
    stage = work / "windows-stage"
    # A build for its tables can hold four parts. Read its cache before checking the stage, as linux_tables does.
    folder = work / "tree/build/pc" / WINDOWS_BUILD.format(region=region)
    four_part = four_part_build(folder)
    if both_releases or not tables:
        check_releases("Windows", both_releases, four_part)
    staged_executable(stage, "windows", four_part=four_part)
    return stage


def check_releases(platform: str, both_releases: bool, four_part: bool) -> None:
    if both_releases and not four_part:
        raise ReleaseError(f"--both-releases requested but the {platform} build does not hold all four parts")
    if four_part and not both_releases:
        raise ReleaseError(f"the {platform} build holds all four parts without --both-releases")


def build_linux(work: Path, tree: Path, python: Path, ubuntu: Path, images: dict[str, Path], tag: str,
                deb: str, pending: Path, digest: str, both_releases: bool = False) -> Path:
    """Record both engines' tables against the audited DEB and tarball executable."""
    extract_and_configure(work, tree, python, images)
    count = sum(release_inputs.module_count(tree, region) for region in images)
    print(f"Linux release: {count} checked module images", flush=True)
    build = work / "linux"
    build.mkdir()
    builder(ubuntu, tree, build, "/bin/bash", "/work/source/packaging/build-linux-release.sh", tag, deb,
            *(["--both-releases"] if both_releases else []), out=pending)
    folder = build / "both"
    four_part = four_part_build(folder)
    check_releases("Linux", both_releases, four_part)
    installed = sha256(staged_executable(build / "us-stage", four_part=four_part))
    tarball = pending / linux_release.release_names(tag)["tarball"]
    if (sha256(staged_executable(build / "stage/usr", four_part=four_part)) != installed
            or packaged_executable(tarball, four_part=four_part) != installed):
        raise ReleaseError(f"the Linux build's {EXECUTABLE['linux']} differs from the bytes packaged in "
                           f"{deb} or {tarball.name}")
    record_tables(engine_folders(folder, four_part), "linux", "us", installed, digest, four_part)
    print(f"Link tables: us linux {installed} ({count} module images; the audited package executable)", flush=True)
    return folder


def build_steamdeck(work: Path, tree: Path, cache: Path, root: Path, tag: str, pending: Path,
                    four_part: bool = False) -> None:
    """The Steam Deck's archive and its .sha256 into pending: the Linux tarball just made there, and SDL3 and dav1d
    built in their own builder (packaging/build-steamdeck-libs.sh: the pinned sources from the cache, no network)."""
    build = work / "steamdeck"
    build.mkdir()
    run("bwrap", "--die-with-parent", "--unshare-net", "--unshare-ipc", "--clearenv", "--ro-bind", root, "/",
        "--dev", "/dev", "--proc", "/proc", "--tmpfs", "/tmp", "--tmpfs", "/work", "--ro-bind", tree, "/work/source",
        "--bind", build, "/work/build", "--ro-bind", cache, "/work/cache", "--setenv", "HOME", "/tmp",
        "--setenv", "PATH", "/usr/bin:/bin", "--setenv", "LC_ALL", "C.UTF-8", "--setenv", "SOURCE_DATE_EPOCH", "0",
        "--setenv", "XG_DEPS_CACHE", "/work/cache", "--setenv", "PYTHONDONTWRITEBYTECODE", "1", "--chdir", "/work",
        "--", "/bin/bash", "/work/source/packaging/build-steamdeck-libs.sh")
    linux = pending / linux_release.release_names(tag)["tarball"]
    made = steamdeck_release.package(tag, linux, build / "libs", pending)
    deck = Path(made["tarball"])
    if packaged_executable(deck, four_part=four_part) != packaged_executable(linux, four_part=four_part):
        raise ReleaseError(f"{deck.name} holds another executable than {linux.name}")
    for line in made["program"]:
        print(f"Steam Deck: {line}", flush=True)


def builder_argv(ubuntu: Path, tree: Path, build: Path, out: Path | None = None, writable: bool = False) -> list:
    """The command prefix that runs inside the cached Ubuntu root filesystem: the tree read-only unless
    writable (/work/source), the build folder (/work/build), no network."""
    binds = ["--bind" if writable else "--ro-bind", tree, "/work/source", "--bind", build, "/work/build"]
    if out is not None:
        binds += ["--bind", out, "/work/out"]
    return ["bwrap", "--die-with-parent", "--unshare-net", "--unshare-ipc", "--clearenv",
            "--ro-bind", ubuntu, "/", "--dev", "/dev", "--proc", "/proc", "--tmpfs", "/tmp", *binds,
            "--setenv", "HOME", "/tmp", "--setenv", "PATH", "/usr/bin:/bin", "--setenv", "LC_ALL", "C.UTF-8",
            "--setenv", "SOURCE_DATE_EPOCH", "0", "--setenv", "PYTHONDONTWRITEBYTECODE", "1", "--chdir", "/work",
            "--"]


def builder(ubuntu: Path, tree: Path, build: Path, *command, out: Path | None = None, writable: bool = False) -> None:
    run(*builder_argv(ubuntu, tree, build, out, writable), *command)


def sha256(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def required_files(platform: str, paths, four_part: bool, found: str) -> tuple[str, ...]:
    """Refuse a second executable and any schemas of a release the executable doesn't hold. On Windows the
    same name in another case is the same file. Return the files the stage or package must hold."""
    fold = str.casefold if platform == "windows" else str
    alone, unexpected = [], []
    for path in paths:
        name = fold(path)
        if name in ENGINE_ALONE[platform]:
            alone.append(path)
        if not four_part and name in JP_SCHEMAS[platform]:
            unexpected.append(path)
    if alone:
        raise ReleaseError(f"{found} {', '.join(sorted(alone))}: a release holds one executable with both engines")
    if unexpected:
        raise ReleaseError(f"{found} {', '.join(sorted(unexpected))}: Japanese schemas are for a four-part build")
    return (EXECUTABLE[platform], *SCHEMAS[platform], *(JP_SCHEMAS[platform] if four_part else ()))


def staged_executable(stage: Path, platform: str = "linux", four_part: bool = False) -> Path:
    """The one executable in a builder's stage. Each engine's state schema must be there with it, and a stage
    that holds an executable of one engine is refused: a release holds the one executable and no other."""
    who = "the Windows builder" if platform == "windows" else "the builder"
    paths = (path.relative_to(stage).as_posix() for path in stage.rglob("*"))
    for rel in required_files(platform, paths, four_part, f"{who} left"):
        path = stage / rel
        if path.is_symlink() or not path.is_file() or not path.stat().st_size:
            raise ReleaseError(f"{who} left no {rel}")
    return stage / EXECUTABLE[platform]


def audit(ubuntu: Path, tree: Path, build: Path, region: str, count: int, four_part: bool = False) -> str:
    """tools/payloadcheck.py --dist on the installed executable, in the builder (the auditor reads the
    libraries the link took, and both engines' objects from the build of both): its "payload ok" line, or
    ReleaseError. The auditor's heading must say it audited an executable with both engines, each engine's half
    against that engine's own objects: audited as an executable of one engine, it has not passed. With four_part
    (the US build around the four parts) it must say both engines of both releases, read against both discs'
    module images (count: the US disc's and the JP's)."""
    if four_part and region != "us":
        raise ReleaseError(f"an executable of four parts for {region}: the build around the four parts is the US build")
    rel = EXECUTABLE["linux"]
    exe = build / f"{region}-stage" / rel
    before = sha256(exe)
    argv = [*builder_argv(ubuntu, tree, build), "python3", "-E", "-s", "-B", "/work/source/tools/payloadcheck.py",
            "--exe", f"/work/build/{region}-stage/{rel}", "--build", f"/work/build/{LINUX_BUILD.format(region=region)}",
            "--ver", region, "--dist"]
    result = subprocess.run([str(part) for part in argv], stdin=subprocess.DEVNULL, capture_output=True, text=True)
    lines = result.stdout.splitlines()
    held = "US and JP, both engines of both releases" if four_part else f"{region.upper()}, both engines"
    heading = f"({held}): {count} module images"
    if (result.returncode != 0 or len(lines) != 2 or heading not in lines[0]
            or not lines[1].startswith(AUDIT_OK) or sha256(exe) != before):
        said = "".join(f"\n    | {line[:200]}" for line in lines[-20:] + result.stderr.splitlines()[-5:])
        raise ReleaseError(f"payload audit of the {region} {exe.name} FAILED (exit {result.returncode}){said}")
    return lines[1]


def record(folder: Path, file: str, digest_: str, sources: str, four_part: bool = False) -> None:
    """executable.json beside a build's link tables: the executable it made of them, audited."""
    entry = {"version": 1, "file": file, "sha256": digest_, "sources": sources}
    if four_part:
        entry["releases"] = REGIONS
    (folder / "link-tables" / RECORD).write_text(json.dumps(entry, sort_keys=True) + "\n")


def jp_part(engine: str) -> str:
    """The key of the Japanese release's engine among a four-part build's folders (engine_folders)."""
    return f"jp-{engine}"


def engine_folders(build: Path, four_part: bool = False) -> dict[str, Path]:
    """Where a build of both engines keeps each engine's link tables (in link-tables/ there): the Original's in
    the build itself, the Enhanced's in the build of that engine inside it. With four_part (the US build around
    the four parts, XG_BOTH_RELEASES) the Japanese release's two besides, in the builds inside it
    (port/CMakeLists.txt: <build>/jp, <build>/jp-enhanced), keyed jp_part(engine)."""
    folders = {"original": build, "enhanced": build / ENHANCED}
    if four_part:
        folders.update({jp_part(engine): build / JP_PARTS[engine] for engine in ENGINES})
    return folders


def cmake_true(value: str) -> bool:
    """A cache value as a variable in a CMake if() condition (tools/payloadcheck.py cmake_flag_enabled)."""
    if value == "NOTFOUND" or value.endswith("-NOTFOUND"):
        return False
    return not (value.isascii() and value.upper() in {"", "0", "OFF", "NO", "FALSE", "N", "IGNORE"})


def four_part_build(build: Path) -> bool:
    """Whether a build is the one around the four parts: both engines (XG_ENGINE=both) of both releases
    (XG_BOTH_RELEASES true) in its CMakeCache.txt. A folder with no cache, or a cache without the option, is not;
    packaging/build-windows-zip.sh table_sets reads a build the same way."""
    try:
        text = (build / "CMakeCache.txt").read_text(encoding="utf-8", errors="replace")
    except OSError:
        return False
    values = {}
    for key in ("XG_ENGINE", "XG_BOTH_RELEASES"):
        found = re.search(rf"^{key}:\w+=(.*?)\s*$", text, re.M)
        values[key] = found.group(1) if found else None
    return values["XG_ENGINE"] == "both" and cmake_true(values["XG_BOTH_RELEASES"] or "OFF")


def windows_table_sets(tables: Path) -> tuple[dict[str, tuple[Path, str]], bool]:
    """What packaging/build-windows-zip.sh --tables-out wrote: a folder per set of tables, each with its
    link-tables/ and installed.sha256 (the SHA-256 of the one executable's installed bytes), keyed as
    engine_folders() keys them: original/ and enhanced/, and from the build around the four parts the Japanese
    release's jp-original/ and jp-enhanced/ besides. (found as windows_tables() takes it, four_part): four parts
    when a Japanese set is there, and then both must be."""
    japanese = [jp_part(engine) for engine in ENGINES]
    present = [key for key in japanese if (tables / key).exists()]
    four_part = bool(present)
    if four_part and len(present) != len(japanese):
        missing = [key for key in japanese if key not in present]
        raise ReleaseError(f"the Windows build's link tables hold {', '.join(present)} but no {', '.join(missing)}: "
                           "an executable of both releases links from all four sets, us and jp")
    found = {}
    for key, _, _, what in table_parts("us", four_part):
        try:
            found[key] = (tables / key, (tables / key / "installed.sha256").read_text().strip())
        except OSError:
            raise ReleaseError(f"the Windows build gave no SHA-256 of its executable with the link tables of the "
                               f"{what} engine") from None
    return found, four_part


def same_parts(linux: bool, windows: bool) -> bool:
    """Whether a release's builds hold four parts (both releases): the Linux build and the Windows build must agree,
    the release's link tables being both platforms' of the same regions."""
    if linux != windows:
        which = "Windows" if windows else "Linux"
        raise ReleaseError(f"only the {which} build holds both releases (four parts): a release's Linux and Windows "
                           "executables hold the same parts")
    return linux


def table_parts(region: str, four_part: bool) -> list[tuple[str, str, str, str]]:
    """(key among the folders, region, engine, how a message names it) of each set of tables an executable links
    from: the region's two engines, and with four_part the Japanese release's two besides."""
    if four_part and region != "us":
        raise ReleaseError(f"link tables of four parts for {region}: the build around the four parts is the US build")
    parts = [(engine, region, engine, engine) for engine in ENGINES]
    if four_part:
        parts += [(jp_part(engine), "jp", engine, f"jp {engine}") for engine in ENGINES]
    return parts


def record_tables(folders: dict[str, Path], platform: str, region: str, made: str, digest: str,
                  four_part: bool = False) -> None:
    """The one executable (its SHA-256) recorded with each engine's link tables (engine: the folder holding its
    link-tables/). Both engines' tables are required, each saying it is that engine's for this region and
    platform (config.txt, as port/CMakeLists.txt writes it): the executable links from both. With four_part
    (engine_folders(build, four_part=True)) the Japanese release's two are required and recorded as well, each
    saying jp and its engine and platform: the one executable links from all four."""
    parts = table_parts(region, four_part)
    for key, part_region, engine, what in parts:
        want = f"{part_region} {TABLES_CONFIG[platform].format(engine=engine)}"
        try:
            got = " ".join((folders[key] / "link-tables" / "config.txt").read_text().split())
        except (OSError, KeyError):
            raise ReleaseError(f"the {platform.title()} build wrote no link tables of the {what} engine") from None
        if got != want:
            raise ReleaseError(f"the {platform.title()} build's link tables of the {what} engine are {got!r}, "
                               f"not {want!r}")
    for key, *_ in parts:
        record(folders[key], EXECUTABLE[platform], made, digest, four_part=four_part)


def linux_tables(work: Path, tree: Path, ubuntu: Path, tag: str, digest: str, region: str = "us",
                 both_releases: bool = False) -> list[Path]:
    """The Linux executable built for its link tables, audited and recorded with each engine's tables.
    Return its build folder, from which tools/link_tables.py takes all the sets."""
    count = release_inputs.module_count(tree, region)
    build = work / "tables"
    build.mkdir()
    builder(ubuntu, tree, build, "/bin/bash", "/work/source/packaging/build-linux-executables.sh", region, tag,
            "--write-tables", *(["--both-releases"] if both_releases else []))
    folder = build / LINUX_BUILD.format(region=region)
    # The build around the four parts (its cache says XG_BOTH_RELEASES) holds the Japanese release's engines too: it
    # is audited against both discs' images, and its tables are all four sets.
    four_part = four_part_build(folder)
    if both_releases:
        check_releases("Linux", both_releases, four_part)
    exe = staged_executable(build / f"{region}-stage", four_part=four_part)
    if four_part:
        count = sum(release_inputs.module_count(tree, part) for part in REGIONS)
    verdict = audit(ubuntu, tree, build, region, count, four_part)
    made = sha256(exe)
    print(f"Link tables: {region} linux {made} ({count} module images; {verdict})", flush=True)
    record_tables(engine_folders(folder, four_part), "linux", region, made, digest, four_part)
    return [folder]


def windows_tables(found: dict[str, tuple[Path, str]], region: str, digest: str,
                   packaged: str | None = None, archive: str = "", four_part: bool = False) -> None:
    """The Windows executable's link tables, a set per engine (engine: (folder holding its link-tables/, the
    SHA-256 of the executable's installed bytes as given with that set)), recorded. Both sets are required and
    both must name the same bytes, the one executable; with archive, the release's .zip, the bytes packaged in
    it (packaged: their SHA-256). With four_part the Japanese release's two sets as well (keyed jp_part(engine)),
    all four naming the same bytes."""
    name = EXECUTABLE["windows"]
    parts = table_parts(region, four_part)
    if missing := [what for key, _, _, what in parts if key not in found]:
        raise ReleaseError(f"the Windows build wrote no link tables of the {missing[0]} engine")
    sums = {key: found[key][1] for key, *_ in parts}
    made = sums["original"]
    if len(set(sums.values())) != 1:
        if four_part:
            other = ", ".join(f"the {what} engine's {sums[key]}" for key, _, _, what in parts if sums[key] != made)
            raise ReleaseError(f"the Windows build's link tables name more than one executable ({other}, not the "
                               f"original engine's {made}): all four parts, us and jp, are in the one {name}")
        raise ReleaseError(f"the Windows build's link tables name two executables ({', '.join(sums.values())}): "
                           f"both engines are in the one {name}")
    if archive and packaged != made:
        raise ReleaseError(f"the Windows build's {name} is not the bytes packaged in {archive}")
    record_tables({key: found[key][0] for key, *_ in parts}, "windows", region, made, digest, four_part)
    print(f"Link tables: {region} windows {made}", flush=True)


def gather_tables(work: Path, tree: Path, python: Path, builds: list[Path], region: str,
                  four_part: bool = False) -> Path:
    """The builds' tables gathered and scanned for retail bytes (tools/link_tables.py: a build of both engines
    gives both of its sets); their folder, made afresh (nothing left from an earlier run). It must hold both
    engines' tables for Linux and for Windows, each with the record of its executable: an executable links from
    both engines' tables or not at all. With four_part (the US build around the four parts, XG_BOTH_RELEASES:
    tools/link_tables.py gives the Japanese release's two under jp/ besides) the same is required of jp/ too;
    otherwise tables of any region but the one asked for are refused."""
    if four_part and region != "us":
        raise ReleaseError(f"link tables of four parts for {region}: the build around the four parts is the US build")
    regions = ("us", "jp") if four_part else (region,)
    staged = work / TABLES_FOLDER
    if staged.exists():
        shutil.rmtree(staged)
    run(*host_sandbox(work, tree, python), python / "bin/python3", "-E", "-s", "-B", tree / "tools/link_tables.py",
        *builds, "--dest", staged)
    if other := sorted(path.name for path in staged.iterdir() if path.name not in regions):
        raise ReleaseError(f"the gathered link tables hold tables of {', '.join(other)} too, not only "
                           f"{' and '.join(regions)}")
    for want in regions:
        for platform in PLATFORMS:
            for engine in ENGINES:
                config = staged / want / TABLES_CONFIG[platform].format(engine=engine)
                if not all((config / name).is_file() for name in ("facts.json", RECORD)):
                    raise ReleaseError(f"the gathered link tables hold no {want} {config.name} with its "
                                       "executable's record")
    return staged


def check_package(name: str, platform: str, entries: set[str], files: set[str], four_part: bool = False) -> None:
    """What a package holds under its one folder (entries: every path there; files: the regular files among
    them): the executable and each engine's state schema, and no executable or desktop entry of one engine."""
    required = required_files(platform, entries, four_part, f"{name} holds")
    if missing := [rel for rel in required if rel not in files]:
        raise ReleaseError(f"{name} holds no {', '.join(missing)}")


def packaged_windows(archive: Path, tag: str, four_part: bool = False) -> str:
    """SHA-256 of the executable in the release's .zip, by its name under the one folder; the .zip must hold each
    engine's state schema with it and no second executable (check_package)."""
    import zipfile
    top = windows_release.release_names(tag)["folder"]
    try:
        with zipfile.ZipFile(archive) as packed:
            listed = {name.removeprefix(f"{top}/") for name in packed.namelist() if name.startswith(f"{top}/")}
            check_package(archive.name, "windows", {name.rstrip("/") for name in listed},
                          {name for name in listed if not name.endswith("/")}, four_part=four_part)
            return hashlib.sha256(packed.read(f"{top}/{EXECUTABLE['windows']}")).hexdigest()
    except (zipfile.BadZipFile, KeyError) as error:
        raise ReleaseError(f"could not read {archive.name}: {error}") from error


def pack_tables(staged: Path, pending: Path, tag: str) -> None:
    """The gathered tables as the release's asset and its .sha256: one folder, fixed order, times and owners,
    so the same tables give the same bytes. Written beside and then moved into place: a failure leaves the asset
    and .sha256 already there as they were, and no partial one."""
    name = tables_asset(tag)
    paths = sorted(path for path in staged.rglob("*") if path.is_dir() or path.is_file())
    part, sums = pending / f".{name}.part", pending / f".{name}.sha256.part"
    try:
        with part.open("wb") as stream, \
                gzip.GzipFile(filename="", mode="wb", fileobj=stream, compresslevel=9, mtime=0) as packed, \
                tarfile.open(fileobj=packed, mode="w", format=tarfile.PAX_FORMAT) as archive:
            for path in [staged, *paths]:
                info = tarfile.TarInfo((Path(TABLES_FOLDER) / path.relative_to(staged)).as_posix())
                info.uid = info.gid = info.mtime = 0
                info.uname = info.gname = ""
                if path.is_dir():
                    info.type, info.mode = tarfile.DIRTYPE, 0o755
                    archive.addfile(info)
                else:
                    data = path.read_bytes()
                    info.size, info.mode = len(data), 0o644
                    archive.addfile(info, io.BytesIO(data))
        sums.write_text(f"{sha256(part)}  {name}\n")
        os.replace(part, pending / name)
        os.replace(sums, pending / f"{name}.sha256")
    finally:
        part.unlink(missing_ok=True)
        sums.unlink(missing_ok=True)


def table_layouts(asset: Path | None) -> set[str]:
    """Find the layouts for choosing output names. Only unpack_tables validates and extracts an archive."""
    if asset is None:
        return {region for region in REGIONS if (ROOT / release_inputs.TABLES / region / "asm-layout.json").is_file()}
    if not asset.is_file():
        raise ReleaseError(f"--tables {asset}: no such file")
    try:
        with tarfile.open(asset) as archive:
            names = {Path(member.name) for member in archive if member.isfile()}
    except (tarfile.TarError, EOFError, OSError) as error:
        raise ReleaseError(f"--tables {asset}: not a link tables archive ({error})") from error
    return {region for region in REGIONS if Path(TABLES_FOLDER) / region / "asm-layout.json" in names}


def unpack_tables(asset: Path, tree: Path) -> None:
    """A release's link tables into the private copy's port/link-tables, in place of any it has. Only folders and
    regular files under link-tables/ are taken; anything else in the archive is a refusal."""
    try:
        with tarfile.open(asset) as archive:
            members = archive.getmembers()
            for member in members:
                parts = Path(member.name).parts
                if (not (member.isdir() or member.isfile()) or not parts or parts[0] != TABLES_FOLDER
                        or ".." in parts or Path(member.name).is_absolute()):
                    raise ReleaseError(f"--tables {asset}: {member.name!r} is not a file or folder under {TABLES_FOLDER}/")
            dest = tree / release_inputs.TABLES
            if dest.exists():
                shutil.rmtree(dest)
            archive.extractall(dest.parent, members=members, filter="data")
    except (tarfile.TarError, EOFError) as error:
        raise ReleaseError(f"--tables {asset}: not a link tables archive ({error})") from error


def packaged_executable(tarball: Path, four_part: bool = False) -> str:
    """SHA-256 of the executable in the Linux tarball, by its name under the one folder; the tarball must hold
    each engine's state schema with it and no executable or desktop entry of one engine (check_package)."""
    entries, files, found = set(), set(), None
    top = None
    try:
        with tarfile.open(tarball) as archive:
            for member in archive:
                folder, slash, rel = member.name.rstrip("/").partition("/")
                if (folder in ("", ".", "..") or (top is not None and folder != top)
                        or (not slash and not member.isdir())):
                    raise ReleaseError(f"{tarball.name}: stray archive member {member.name!r}; expected one top-level folder")
                top = folder
                entries.add(rel)
                if member.isfile():
                    files.add(rel)
                    if rel == EXECUTABLE["linux"]:
                        found = hashlib.file_digest(archive.extractfile(member), "sha256").hexdigest()
    except (tarfile.TarError, EOFError) as error:
        raise ReleaseError(f"could not read {tarball.name}: {error}") from error
    check_package(tarball.name, "linux", entries, files, four_part=four_part)
    return found


def install_tables(staged: Path, dest: Path) -> None:
    """The gathered tables into dest: each region's layout and the configurations made, others left as they are."""
    regions = sorted(path for path in staged.iterdir() if path.is_dir())
    if not regions:
        return
    created = []

    def ensure_folder(folder: Path) -> None:
        if not folder.is_dir():
            ensure_folder(folder.parent)
            folder.mkdir()
            created.append(folder)

    work = None
    replacements = []
    undo = []
    try:
        ensure_folder(dest)
        work = Path(tempfile.mkdtemp(prefix=".tables-", dir=dest))
        # Finish every region on the destination filesystem before moving any installed entry.
        for region in regions:
            ready, old = work / "new" / region.name, work / "old" / region.name
            ready.mkdir(parents=True)
            old.mkdir(parents=True)
            for entry in sorted(region.iterdir()):
                new, target = ready / entry.name, dest / region.name / entry.name
                if entry.is_dir():
                    shutil.copytree(entry, new)
                else:
                    shutil.copyfile(entry, new)
                    if target.is_file():
                        shutil.copymode(target, new)  # copyfile used to overwrite the file in place
                replacements.append((new, target, old / entry.name))

        for region in regions:
            ensure_folder(dest / region.name)
        for new, target, backup in replacements:
            if os.path.lexists(target):
                os.replace(target, backup)
                undo.append((backup, target))
            os.replace(new, target)
            undo.append((target, new))
    except BaseException as error:
        failed = []
        for source, target in reversed(undo):
            try:
                os.replace(source, target)
            except OSError as restore:
                failed.append(f"{source} to {target} ({restore})")
        if work is not None and not failed:
            shutil.rmtree(work, ignore_errors=True)
        for folder in reversed(created):
            try:
                folder.rmdir()
            except OSError:
                pass  # Never remove a nonempty folder or mask the installation error.
        if failed:
            # Keep the backups and include their paths in str(error), which the command prints.
            detail = "could not restore " + ", ".join(failed)
            if isinstance(error, OSError) and error.strerror is not None:
                error.strerror = f"{error.strerror} ({detail})"
            else:
                error.args = (f"{error} ({detail})",)
        raise
    shutil.rmtree(work)
    for _, target, _ in replacements:
        print(target)


def compare(got: str, tables: Path, digest: str, reproduce: bool, what: str, platform: str = "linux",
            four_part: bool = False) -> list[str]:
    """Compare the executable with every set it links from. tables is the selected region's folder,
    us/ beside jp/ for a four-part build. With reproduce, each set must have a comparable record."""
    name = EXECUTABLE[platform]
    lines, failures = [], []
    for _, region, engine, label in table_parts("us", four_part):
        folder = tables.parent / region if four_part else tables
        try:
            recorded = json.loads((folder / TABLES_CONFIG[platform].format(engine=engine) / RECORD).read_text())
            want, sources, file = recorded["sha256"], recorded["sources"], recorded["file"]
            both = "releases" in recorded
            if both and recorded["releases"] != list(REGIONS):
                raise ValueError("invalid releases in executable record")
        except (OSError, ValueError, KeyError, TypeError):
            want = sources = file = None
        else:
            if both != four_part:
                held = "both releases" if both else "one release"
                line = f"{name} {got} ({label} engine): nothing to compare (the tables record an executable of {held})"
                if reproduce:
                    failures.append(f"--reproduce: {line}")
                else:
                    lines.append(line)
                continue
        if sources != digest:
            lines.append(f"{name} {got}: nothing to compare (the {label} engine's tables record "
                         + ("no executable)" if sources is None else "an executable of other sources)"))
            if reproduce:
                failures.append(f"--reproduce: the {label} engine's tables record no {name} built from these "
                                "sources")
        elif file != name:
            failures.append(f"the {label} engine's tables record {file} for these same sources, not {name}")
        elif want == got:
            lines.append(f"{name} {got}: the bytes of the disc-backed build the {label} engine's tables were made "
                         "with (payload audit passed there)")
        else:
            failures.append(f"{name} is {got}, but the {label} engine's tables record {want} for these same "
                            f"sources: {what}")
    if failures:
        raise ReleaseError("; ".join(failures))
    return lines


def promote(pending: Path, out: Path, names: list[str]) -> None:
    if {path.name for path in pending.iterdir()} != set(names):
        raise ReleaseError("the builders did not produce the complete release bundle")
    for name in names:
        path = pending / name
        if not path.is_file() or path.is_symlink() or not path.stat().st_size:
            raise ReleaseError(f"{name}: expected a regular, nonempty release asset")
        if name.endswith(".sha256"):
            asset = name.removesuffix(".sha256")
            if asset not in names:
                raise ReleaseError(f"{name}: missing companion asset")
            with (pending / asset).open("rb") as stream:
                digest = hashlib.file_digest(stream, "sha256").hexdigest()
            if path.read_text() != f"{digest}  {asset}\n":
                raise ReleaseError(f"{name}: SHA-256 does not match {asset}")
    check_out(out, names)
    missing = []
    folder = out
    while not folder.exists():
        missing.append(folder)
        folder = folder.parent
    created = []
    written = []
    try:
        for folder in reversed(missing):
            try:
                folder.mkdir()
            except FileExistsError:
                if not folder.is_dir() or folder.is_symlink():
                    raise
            else:
                created.insert(0, folder)
        for name in names:
            windows_release.copy_new(pending / name, out / name, written)
    except (OSError, windows_release.ReleaseError) as error:
        raise ReleaseError(f"promoting the release bundle: {error}; "
                           + windows_release.undo(written, created, out, pending)) from error
    for path in written:
        print(path)


def build_free(args, cache: Path, ubuntu: Path, mingw: Path, tag: str) -> None:
    """Build from link tables for both releases when available, unless a single region was requested."""
    layouts = table_layouts(args.tables)
    four_part = args.region is None and layouts == set(REGIONS)
    region = args.region or "us"
    platforms = (args.only,) if args.only else PLATFORMS
    folders = {"linux": linux_release.release_names(tag)["folder"], "windows": windows_release.release_names(tag)["folder"]}
    suffix = "" if four_part else f"-{region}"
    sums = f"{linux_release.PACKAGE}-{linux_release.release_names(tag)['version']}{suffix}-executables.sha256"
    names = [folders[platform] for platform in platforms] + [sums]
    out = args.out.absolute()
    check_out(out, names)
    if out.resolve().is_relative_to(cache) or cache.is_relative_to(out.resolve()):
        raise ReleaseError(f"--out {out} overlaps {cache}")
    if ROOT.is_relative_to(out.resolve()):
        raise ReleaseError(f"--out {out} contains the source checkout")
    if args.tables is None and region not in layouts:
        raise ReleaseError(f"this checkout has no link tables for {region} ({release_inputs.TABLES}): give a "
                           f"release's with --tables ({tables_asset(tag)} of the release this checkout is), "
                           "or build from your disc (--discs)")
    if "linux" in platforms and not (ubuntu / UBUNTU_MARK).is_file():
        raise ReleaseError(f"the build cache has no Linux builder. Run bash build-release.sh --fetch-only --cache {cache}")
    if "windows" in platforms:
        if not (mingw / MINGW_MARK).is_file():
            raise ReleaseError(f"the build cache has no Windows builder. Run bash build-release.sh --fetch-only "
                               f"--cache {cache}")
        run(sys.executable, "-I", "-B", ROOT / "tools/deps.py", "check", "--cache", cache)
    if not shutil.which("bwrap"):
        raise ReleaseError("the build needs bubblewrap")
    print(f"No disc: the {' and '.join(platforms)} executables from the link tables, not audited here and not "
          "packaged.", flush=True)

    scratch = args.scratch or next(parent for parent in out.parents if parent.is_dir())
    with tempfile.TemporaryDirectory(prefix=".xenogears-release-", dir=scratch) as temp:
        work = Path(temp)
        tree, build_dir = work / "tree", work / "linux"
        build_dir.mkdir()
        (work / "tmp").mkdir()
        release_inputs.copy_tree(ROOT, tree, work, cache, out)
        digest = release_inputs.tree_digest(tree)
        if args.tables is not None:
            unpack_tables(args.tables.resolve(), tree)
            for part_region in REGIONS if four_part else (region,):
                if not (tree / release_inputs.TABLES / part_region / "asm-layout.json").is_file():
                    raise ReleaseError(f"--tables {args.tables}: it holds no tables for {part_region}")
        tables = tree / release_inputs.TABLES / region
        stages, verdicts, lines = {}, [], []
        if "linux" in platforms:
            builder(ubuntu, tree, build_dir, "python3", "-I", "-B", "/work/source/tools/pc_sources.py", writable=True)
            builder(ubuntu, tree, build_dir, "/bin/bash", "/work/source/packaging/build-linux-executables.sh",
                    region, tag, *(["--both-releases"] if four_part else []))
            stages["linux"] = build_dir / f"{region}-stage"
            made = sha256(staged_executable(stages["linux"], four_part=four_part))
            verdicts += compare(made, tables, digest, args.reproduce,
                                "the build is not reproduced (another builder image?)", four_part=four_part)
            lines.append(f"{made}  {folders['linux']}/{EXECUTABLE['linux']}\n")
        if "windows" in platforms:
            for _, part_region, engine, _ in table_parts(region, four_part):
                config = TABLES_CONFIG["windows"].format(engine=engine)
                if not (tables.parent / part_region / config / "facts.json").is_file():
                    missing = f" ({config}/facts.json)" if four_part else ""
                    raise ReleaseError(f"the tables hold no Windows tables for {part_region}{missing} "
                                       "(--only linux builds Linux alone)")
            stages["windows"] = windows_executable(work, mingw, cache, region, tag, audit=False, tables=False,
                                                   both_releases=four_part)
            made = sha256(stages["windows"] / EXECUTABLE["windows"])
            verdicts += compare(made, tables, digest, args.reproduce,
                                "the build is not reproduced (another builder image?)", platform="windows",
                                four_part=four_part)
            lines.append(f"{made}  {folders['windows']}/{EXECUTABLE['windows']}\n")
        check_out(out, names)
        out.mkdir(parents=True, exist_ok=True)
        written = []
        try:
            for platform, stage in stages.items():
                folder = out / folders[platform]
                folder.mkdir()
                written.append(folder)
                shutil.copytree(stage, folder, dirs_exist_ok=True)
            with (out / sums).open("x") as stream:
                written.append(out / sums)
                stream.write("".join(lines))
        except OSError as error:
            for path in written:
                shutil.rmtree(path) if path.is_dir() else path.unlink(missing_ok=True)
            raise ReleaseError(f"writing into --out {out}: {error}") from error
    for line in verdicts:
        print(line)
    for path in written:
        print(path)


def prepare_disc_inputs(discs: Path, region: str, both_releases: bool,
                        fetch_tools: Callable[[], None] | None) -> dict[str, Path]:
    """Find the requested Disc 1 images, then fill the default cache if the fetch was deferred."""
    images = {region: release_inputs.disc_image(ROOT, discs, region)}
    if both_releases:
        try:
            images["jp"] = release_inputs.disc_image(ROOT, discs, "jp")
        except release_inputs.InputError as error:
            raise ReleaseError(f"--both-releases needs the Japanese Disc 1 image: {error}") from error
    if fetch_tools is not None:
        fetch_tools()
    return images


def build_tables(args, cache: Path, python: Path, ubuntu: Path, mingw: Path, tag: str, *,
                 fetch_tools: Callable[[], None] | None = None) -> None:
    """The link tables of the Linux and Windows executables from disc, into --write-tables. No asset."""
    discs = args.discs.resolve()
    images = prepare_disc_inputs(discs, args.region, args.both_releases, fetch_tools)
    dest = args.write_tables.absolute()
    if dest.is_symlink() or (dest.exists() and not dest.is_dir()):
        raise ReleaseError(f"--write-tables {dest}: expected a folder")
    for folder in (discs, cache):
        if dest.resolve().is_relative_to(folder) or folder.is_relative_to(dest.resolve()):
            raise ReleaseError(f"--write-tables {dest} overlaps {folder}")
    if not all(path.is_file() for path in (python / "bin/python3", ubuntu / UBUNTU_MARK, mingw / MINGW_MARK)):
        raise ReleaseError(f"the build cache is incomplete. Run bash build-release.sh --fetch-only --cache {cache}")
    if not shutil.which("bwrap"):
        raise ReleaseError("the build needs bubblewrap")
    run(sys.executable, "-I", "-B", ROOT / "tools/deps.py", "check", "--cache", cache)
    scratch = args.scratch or next(folder for folder in dest.parents if folder.is_dir())
    with tempfile.TemporaryDirectory(prefix=".xenogears-release-", dir=scratch) as temp:
        work = Path(temp)
        tree = work / "tree"
        (work / "tmp").mkdir()
        release_inputs.copy_tree(ROOT, tree, work, cache, discs)
        digest = release_inputs.tree_digest(tree)
        extract_and_configure(work, tree, python, images)
        builds = linux_tables(work, tree, ubuntu, tag, digest, region=args.region, both_releases=args.both_releases)
        stage = windows_executable(work, mingw, cache, args.region, tag, audit=True, tables=True,
                                   both_releases=args.both_releases)
        folder = tree / "build/pc" / WINDOWS_BUILD.format(region=args.region)
        made = sha256(stage / EXECUTABLE["windows"])
        four_part = same_parts(four_part_build(builds[0]), four_part_build(folder))
        windows_tables({key: (part, made) for key, part in engine_folders(folder, four_part).items()}, args.region,
                       digest, four_part=four_part)
        builds.append(folder)  # tools/link_tables.py takes all the sets from each build
        install_tables(gather_tables(work, tree, python, builds, args.region, four_part=four_part), dest)


def build_linux_tarball(args, cache: Path, python: Path, ubuntu: Path, tag: str, *,
                        fetch_tools: Callable[[], None] | None = None) -> None:
    """One Linux tarball and its .sha256 from disc, into --write-linux. Build the executable as for the link
    tables, then package it with linux_release.py as for a release, with the payload audit and each engine's
    state schema checked against the executable. No release asset."""
    region = args.region
    discs = args.discs.resolve()
    images = prepare_disc_inputs(discs, region, args.both_releases, fetch_tools)
    dest = args.write_linux.absolute()
    names = [linux_release.release_names(tag)[key] for key in ("tarball", "sha256")]
    check_out(dest, names)
    for folder in (discs, cache):
        if dest.resolve().is_relative_to(folder) or folder.is_relative_to(dest.resolve()):
            raise ReleaseError(f"--write-linux {dest} overlaps {folder}")
    if ROOT.is_relative_to(dest.resolve()):
        raise ReleaseError(f"--write-linux {dest} contains the source checkout")
    if not all(path.is_file() for path in (python / "bin/python3", ubuntu / UBUNTU_MARK)):
        raise ReleaseError(f"the build cache is incomplete. Run bash build-release.sh --fetch-only --cache {cache}")
    if not shutil.which("bwrap"):
        raise ReleaseError("the build needs bubblewrap")
    scratch = args.scratch or next(folder for folder in dest.parents if folder.is_dir())
    with tempfile.TemporaryDirectory(prefix=".xenogears-release-", dir=scratch) as temp:
        work = Path(temp)
        tree, pending, build_dir = work / "tree", work / "pending", work / "linux"
        for folder in (pending, build_dir, work / "tmp"):
            folder.mkdir()
        release_inputs.copy_tree(ROOT, tree, work, cache, discs, dest)
        extract_and_configure(work, tree, python, images)
        count = sum(release_inputs.module_count(tree, part) for part in images)
        what = "tarball for both releases (US and JP)" if args.both_releases else f"{region} tarball"
        print(f"Linux {what}: {count} checked module images", flush=True)
        builder(ubuntu, tree, build_dir, "/bin/bash", "/work/source/packaging/build-linux-executables.sh", region, tag,
                *(["--both-releases"] if args.both_releases else []))
        folder = LINUX_BUILD.format(region=region)
        four_part = four_part_build(build_dir / folder)
        check_releases("Linux", args.both_releases, four_part)
        staged_executable(build_dir / f"{region}-stage", four_part=four_part)
        builder(ubuntu, tree, build_dir, "python3", "-I", "-B", "/work/source/packaging/linux_release.py", "package",
                "--tag", tag, "--stage", f"/work/build/{region}-stage", "--out-dir", "/work/out", "--ver", region,
                "--build", f"/work/build/{folder}", out=pending)
        promote(pending, dest, names)


def keep_crash_symbols(cache: Path, tag: str, linux: Path, windows: Path) -> None:
    """The names of the functions in the release's executables (as linked, before their strip), kept in the cache for
    its crash reports. The assets are out by now: names that could not be kept are reported, and that is all."""
    tool = (sys.executable, "-I", "-B", ROOT / "tools/crash_symbols.py")
    try:
        run(*tool, "keep", "--version", tag, "--into", cache / CRASH_SYMBOLS, "--linux", linux, "--windows", windows)
        run(*tool, "prune", cache / CRASH_SYMBOLS, "--keep", CRASH_SYMBOLS_KEEP)
    except (OSError, subprocess.SubprocessError) as error:
        print(f"build-release.sh: warning: the functions' names of {tag} were not kept ({error}); the calls in its "
              "crash reports stay unnamed", file=sys.stderr)


def build(args, cache: Path, python: Path, ubuntu: Path, mingw: Path, tag: str, *,
          fetch_tools: Callable[[], None] | None = None) -> None:
    names, deb = asset_names(tag)
    discs = args.discs.resolve()
    images = prepare_disc_inputs(discs, "us", args.both_releases, fetch_tools)
    out = args.out.absolute()
    check_out(out, names)
    for folder in (discs, cache):
        if out.resolve().is_relative_to(folder) or folder.is_relative_to(out.resolve()):
            raise ReleaseError(f"--out {out} overlaps {folder}")
    if ROOT.is_relative_to(out.resolve()):
        raise ReleaseError(f"--out {out} contains the source checkout")
    steamdeck = steamdeck_builder(cache)
    if not all(path.is_file() for path in (python / "bin/python3", ubuntu / UBUNTU_MARK, mingw / MINGW_MARK,
                                           steamdeck / STEAMDECK_MARK)):
        raise ReleaseError(f"the build cache is incomplete. Run bash build-release.sh --fetch-only --cache {cache}")
    if not shutil.which("bwrap"):
        raise ReleaseError("the build needs bubblewrap")
    makensis = windows_release.find_makensis(args.makensis) if args.makensis else None
    run(sys.executable, "-I", "-B", ROOT / "tools/deps.py", "check", "--cache", cache)

    scratch = args.scratch or next(folder for folder in out.parents if folder.is_dir())
    with tempfile.TemporaryDirectory(prefix=".xenogears-release-", dir=scratch) as temp:
        work = Path(temp)
        tree, pending = work / "tree", work / "pending"
        pending.mkdir()
        (work / "tmp").mkdir()
        release_inputs.copy_tree(ROOT, tree, work, cache, discs, out)
        digest = release_inputs.tree_digest(tree)
        windows = work / "windows-tables"
        windows.mkdir()
        build_windows(work, tree, cache, python, ubuntu, mingw, discs, tag, pending, makensis, windows,
                      both_releases=args.both_releases)
        linux = build_linux(work, tree, python, ubuntu, images, tag, deb, pending, digest,
                            both_releases=args.both_releases)
        build_steamdeck(work, tree, cache, steamdeck, tag, pending, four_part=args.both_releases)
        builds = [linux]
        archive = windows_release.release_names(tag)["zip"]
        # packaging/build-windows-zip.sh --tables-out: each engine's tables in a folder of its own, each with the
        # SHA-256 of the one executable's installed bytes; from a build of both releases the Japanese pair besides
        found, four_part = windows_table_sets(windows)
        packaged = packaged_windows(pending / archive, tag, four_part=four_part)
        four_part = same_parts(four_part_build(builds[0]), four_part)
        check_releases("Windows", args.both_releases, four_part)
        windows_tables(found, "us", digest, packaged, archive, four_part=four_part)
        builds += [folder for folder, _ in found.values()]
        pack_tables(gather_tables(work, tree, python, builds, "us", four_part=four_part), pending, tag)
        promote(pending, out, names)
        keep_crash_symbols(cache, tag, linux / "xenogears", work / UNSTRIPPED)


def main() -> int:
    parser = argparse.ArgumentParser(prog="build-release.sh", description=__doc__)
    parser.add_argument("--fetch-only", action="store_true", help="prepare the cache without disc input")
    parser.add_argument("--cache", type=Path, help=f"dependency cache (default {DEFAULT_CACHE})")
    parser.add_argument("--discs", type=Path, help="folder holding the US Disc 1 image or both Disc 1 images "
                        "with --both-releases. For the JP release alone, give the JP Disc 1 image with --region jp "
                        "for --write-tables or --write-linux. Without --discs, build Linux and Windows executables "
                        "from link tables (use --only to select one platform). Nothing is packaged in this mode.")
    parser.add_argument("--both-releases", action="store_true",
                        help="with --discs: executables that play the US and the Japanese discs "
                        "(needs both Disc 1 images). Also works with --write-tables or --write-linux. "
                        "Leave out --region.")
    parser.add_argument("--write-tables", type=Path, metavar="DIR",
                        help="with --discs: write Linux and Windows link tables as files into DIR (a checkout's "
                        "port/link-tables) and build no asset. With --both-releases, write both us/ and jp/.")
    parser.add_argument("--write-linux", type=Path, metavar="DIR",
                        help="with --discs: build one Linux tarball and its .sha256 into DIR, packaged as the "
                        "release's, and no asset. With --both-releases, the one tarball holds both releases.")
    parser.add_argument("--tables", type=Path, metavar="FILE",
                        help="without --discs: a release's link-tables.tar.gz to link from, in place of the "
                        "checkout's port/link-tables")
    parser.add_argument("--region", choices=REGIONS,
                        help="build one release. Without --discs the default is both releases when both layouts "
                        "are present, otherwise us. With --write-tables or --write-linux the default is us.")
    parser.add_argument("--only", choices=PLATFORMS, help="without --discs: build this platform's executables alone")
    parser.add_argument("--reproduce", action="store_true",
                        help="without --discs: fail unless each executable is the one the tables record")
    parser.add_argument("--version",
                        help="release version, with optional leading v (packaging/release_version.py: YYYY.MM.N, "
                        "then YYYY.MM.DD.R); default today's first, YYYY.MM.DD.0")
    parser.add_argument("--out", type=Path, help="new or existing output folder (default ./release)")
    parser.add_argument("--scratch", type=Path, help="existing scratch parent (default output's parent)")
    parser.add_argument("--makensis", help="use this compiler instead of the cached one")
    args = parser.parse_args()
    if args.both_releases:
        if args.fetch_only:
            parser.error("--both-releases cannot be used with --fetch-only")
        if not args.discs:
            parser.error("--both-releases needs --discs with both Disc 1 images")
        if args.region:
            parser.error("--both-releases cannot be used with --region")
    version = None
    if args.version is not None:
        version = args.version.removeprefix("v")
        if not release_version.valid(version):
            parser.error(f"invalid release version {args.version!r}; expected {release_version.RULE} "
                         "with an optional leading v")
    if args.fetch_only and any((args.discs, args.version, args.out, args.scratch, args.makensis)):
        parser.error("--fetch-only accepts only --cache")
    if args.fetch_only and any((args.write_tables, args.write_linux, args.tables, args.region, args.reproduce,
                                args.only)):
        parser.error("--fetch-only accepts only --cache")
    if args.discs and (args.tables or args.reproduce or args.only
                       or (args.region and not (args.write_tables or args.write_linux))):
        parser.error("--tables, --only and --reproduce are for a build without --discs, --region for one or for "
                     "--write-tables or --write-linux")
    if not args.discs and (args.write_tables or args.write_linux or args.makensis):
        parser.error("--write-tables, --write-linux and --makensis need --discs")
    if args.write_tables and any((args.version, args.out, args.makensis, args.write_linux)):
        parser.error("--write-tables makes the tables only: it takes --discs, --region or --both-releases, "
                     "--cache and --scratch")
    if args.write_linux and any((args.out, args.makensis)):
        parser.error("--write-linux makes the Linux tarball only: it takes --discs, --region or --both-releases, "
                     "--cache, --version and --scratch")
    try:
        cache = (args.cache or DEFAULT_CACHE).expanduser().resolve()
        pins = python_pins()
        python, ubuntu, mingw = cached_tools(cache, pins)
        if args.fetch_only:
            fetch(cache, pins, python, ubuntu, mingw)
        else:
            implicit = args.cache is None and args.version is None and args.out is None
            args.out = args.out or Path("release")
            if version is None:
                now = datetime.datetime.now(datetime.timezone.utc)
                if (now.year, now.month, now.day) >= release_version.FIRST_DAY:
                    version = now.strftime("%Y.%m.%d.0")
                else:
                    version = now.strftime("%Y.%m.0")
            tag = f"v{version}"
            if args.discs:
                # With both releases, find both images before fetching anything for the build.
                fetch_tools = partial(fetch, cache, pins, python, ubuntu, mingw) if implicit else None
                if fetch_tools and not args.both_releases:
                    fetch_tools()
                    fetch_tools = None
                args.region = args.region or "us"
                if args.write_tables:
                    build_tables(args, cache, python, ubuntu, mingw, tag, fetch_tools=fetch_tools)
                elif args.write_linux:
                    build_linux_tarball(args, cache, python, ubuntu, tag, fetch_tools=fetch_tools)
                else:
                    build(args, cache, python, ubuntu, mingw, tag, fetch_tools=fetch_tools)
            else:
                if args.cache is None:  # the default cache gets what it lacks; a named one is never fetched into
                    fetch_free(cache, ubuntu, mingw, (args.only,) if args.only else PLATFORMS)
                build_free(args, cache, ubuntu, mingw, tag)
    except (OSError, subprocess.CalledProcessError, ReleaseError, release_inputs.InputError,
            windows_release.ReleaseError, linux_release.ReleaseError, deb_assets.AssetError) as error:
        print(f"build-release: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
