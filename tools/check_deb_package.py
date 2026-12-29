#!/usr/bin/env python3
r"""Check the PC port's Debian package (port/cmake/deb.cmake) without game data.

    python tools/check_deb_package.py --ver us                  # configure, build, cpack, inspect
    python tools/check_deb_package.py --ver us --settings-only  # the CPack settings only (no build)
    python tools/check_deb_package.py --ver us --package-version 2026.11.1 --require-deps

1. Settings: a Release configure (the shipped options, docs/PORT_SETUP.md,
   with both engines in one executable, -DXG_ENGINE=both) in build/pc/deb-<ver>;
   CPackConfig.cmake must name the DEB generator, the package, its version and
   file name, amd64 (on x86_64), the /usr prefix, shlibdeps and libvulkan1
   (SDL3 opens the Vulkan loader at run time). A version that is not a Debian
   version (a tag's v kept) must be refused.
2. Install plan: cmake --install into a staging folder holds exactly the one
   executable, its desktop entry and icon, its state schemas, one per part
   (XG_STATE_SCHEMA, the default), and the licences (so no game data,
   and no executable or desktop entry of the Enhanced engine alone); each
   schema describes that executable (tools/state_schema.py --verify, one run
   per schema).
3. Package: cpack -G DEB, then dpkg-deb -c and -I on the .deb itself (its
   folders open to every user, its install script port/cmake/deb/postinst; without
   dpkg-deb, the staging folder and the settings stand in, and it says so);
   each packaged schema describes the packaged executable, which carries no
   debug information (CPack's strip; --verify --stripped).
4. Depends: proven only where dpkg knows which package holds each library the
   executable needs (a Debian or Ubuntu host); every one must be in Depends.
   Elsewhere it reports that Depends is unproven: --require-deps makes that a
   failure (for the release builder).

Nothing is installed or launched. Exit status 1 on any failure.

The desktop entry's ordinary Icon key must name the icon installed by CMake.
The first token of its ordinary Exec key must name the installed executable.

>>> from configparser import ConfigParser
>>> port = ROOT / "port"
>>> rules = (port / "cmake/deb.cmake").read_text(encoding="utf-8")
>>> desktop, = re.findall(
...     r'^\s*install\(FILES "\$\{CMAKE_CURRENT_SOURCE_DIR\}/([^"]+)"'
...     r'\s+DESTINATION share/applications\s*\)', rules, re.M)
>>> icon, = re.findall(
...     r'^\s*install\(FILES "\$\{CMAKE_CURRENT_SOURCE_DIR\}/([^"]+)"'
...     r'\s+DESTINATION share/icons/hicolor/scalable/apps\s*\)', rules, re.M)
>>> entry = ConfigParser(interpolation=None, delimiters=("=",), default_section="")
>>> entry.optionxform = str
>>> entry.read_string((port / desktop).read_text(encoding="utf-8"))
>>> assert entry["Desktop Entry"]["Icon"] == Path(icon).stem
>>> assert entry["Desktop Entry"]["Exec"].split()[0] == Path(EXE).name
"""
from __future__ import annotations

import argparse
import io
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

from build_lock import folder_lock
from xgrun import Checks

ROOT = Path(__file__).resolve().parent.parent
# packaging/ at a public tree's root; tools/publish/repo-port/packaging/ in the development repository
_PACKAGING = ROOT / "packaging"
if not (_PACKAGING / "release_version.py").is_file():
    _PACKAGING = ROOT / "tools" / "publish" / "repo-port" / "packaging"
sys.path.append(str(_PACKAGING))
import release_version  # noqa: E402 (the release version's one definition)

PACKAGE = "xenogears-pc"
DOC = "usr/share/doc/xenogears-pc"
ICON = "usr/share/icons/hicolor/scalable/apps/xenogears.svg"
EXE = "usr/bin/xenogears"  # the one executable, which holds both engines (port/CMakeLists.txt XG_ENGINE=both)
DESKTOP = "usr/share/applications/xenogears.desktop"
RELEASE = "usr/share/xenogears-pc/release.txt"
# The executable's two state schemas, the Original engine's and the Enhanced engine's (port/cmake/deb.cmake).
SCHEMAS = ("usr/share/xenogears-pc/xenogears.xgschema", "usr/share/xenogears-pc/xenogears-enhanced.xgschema")
JP_SCHEMAS = ("usr/share/xenogears-pc/xenogears-jp.xgschema", "usr/share/xenogears-pc/xenogears-enhanced-jp.xgschema")
LICENCES = {"COPYING", "LICENSE-Jukebox-font.txt", "LICENSE-imgui.txt", "LICENSE-libchdr.txt", "LICENSE-rcheevos.txt"}
OPTIONAL_LICENCES = {"LICENSE-glslang.txt": "glslang", "LICENSE-dav1d.txt": "dav1d"}
POSTINST = ROOT / "port/cmake/deb/postinst"  # the package's install script

check = Checks()


def run(argv: list[str], cwd: Path = ROOT, quiet: bool = False) -> subprocess.CompletedProcess:
    print("$", " ".join(str(a) for a in argv), flush=True)
    # (umask 022, as packaging/deb_build.py: cpack makes the package's folders with it)
    result = subprocess.run([str(a) for a in argv], cwd=cwd, capture_output=True, text=True, umask=0o022)
    if not quiet and result.returncode != 0:
        print(result.stdout[-4000:], result.stderr[-4000:], sep="\n")
    return result


def configure(build: Path, ver: str, version: str | None, quiet: bool = False) -> subprocess.CompletedProcess:
    """The release's configure: both engines in one executable (the package holds no other)."""
    argv = ["cmake", "-S", ROOT / "port", "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
            f"-DXG_VERSION={ver.upper()}", "-DXG_ENGINE=both", "-DXG_EXTRAS=ON",
            f"-DPython3_EXECUTABLE={sys.executable}"]
    if version is not None:
        argv.append(f"-DXG_PACKAGE_VERSION={version}")
    return run(argv, quiet=quiet)


def cmake_sets(path: Path) -> dict[str, str]:
    """set(NAME "value") lines of a generated CMake file (CPackConfig.cmake, CMakeCache.txt)."""
    text = path.read_text()
    if path.name == "CMakeCache.txt":
        return {m[1]: m[2] for m in re.finditer(r"^([\w-]+):\w+=(.*)$", text, re.M)}
    return {m[1]: m[2] for m in re.finditer(r'^set\((\w+)\s+"(.*)"\)$', text, re.M)}


def matches_build_profile(build: Path, ver: str, version: str) -> bool:
    r"""Whether a gate can share this checkout's existing build folder.

    A new folder has no objects to share. When there is a cache, keep an
    alternate build profile separate. The normal configure and Ninja build
    still check source dependencies, compiler commands and generated files.

    >>> with tempfile.TemporaryDirectory() as tmp:
    ...     build = Path(tmp)
    ...     assert matches_build_profile(build, "us", "0~dev")
    ...     _ = (build / "CMakeCache.txt").write_text("XG_PACKAGE_VERSION:STRING=2026.11.0\n")
    ...     assert not matches_build_profile(build, "us", "0~dev")

    >>> development_cache = (
    ...     f"CMAKE_HOME_DIRECTORY:INTERNAL={str((ROOT / 'port').resolve())}\n"
    ...     "CMAKE_GENERATOR:INTERNAL=Ninja\n"
    ...     "CMAKE_BUILD_TYPE:STRING=Release\n"
    ...     "XG_VERSION:STRING=US\n"
    ...     "XG_ENGINE:STRING=both\n"
    ...     "XG_ENGINE_PART:BOOL=OFF\n"
    ...     "XG_EXTRAS:BOOL=ON\n"
    ...     "XG_BOTH_RELEASES:BOOL=OFF\n"
    ...     "XG_INSTALL_KIND:STRING=deb\n"
    ...     "XG_PACKAGE_VERSION:STRING=0~dev\n"
    ...     "XG_DIST:BOOL=OFF\n"
    ...     "XG_UPDATER:BOOL=OFF\n"
    ...     "XG_STATE_SCHEMA:BOOL=ON\n"
    ...     "XG_PORTABLE_SLOTS:BOOL=ON\n"
    ...     "XG_PIE:BOOL=OFF\n"
    ...     "XG_SHARED:BOOL=OFF\n"
    ...     "XG_TEST_HOOKS:BOOL=ON\n"
    ...     "XG_GLSLANG:BOOL=ON\n"
    ...     "XG_DAV1D:BOOL=ON\n"
    ...     "XG_LTO:BOOL=ON\n"
    ...     "XG_MARCH:STRING=\n"
    ...     "XG_HARDEN:BOOL=ON\n"
    ...     "XG_LINK_FROM:STRING=auto\n"
    ...     "XG_WRITE_LINK_TABLES:BOOL=OFF\n"
    ... )
    >>> with tempfile.TemporaryDirectory() as tmp:
    ...     build = Path(tmp)
    ...     cache_file = build / "CMakeCache.txt"
    ...     _ = cache_file.write_text(development_cache)
    ...     assert matches_build_profile(build, "us", "0~dev")
    ...     assert not matches_build_profile(build, "jp", "0~dev")
    ...     _ = cache_file.write_text(
    ...         development_cache.replace("XG_VERSION:STRING=US\n", "XG_VERSION:STRING=JP\n")
    ...     )
    ...     assert not matches_build_profile(build, "us", "0~dev")
    ...     _ = cache_file.write_text(development_cache + "CMAKE_TOOLCHAIN_FILE:FILEPATH=toolchain.cmake\n")
    ...     assert not matches_build_profile(build, "us", "0~dev")
    """
    cache_file = build / "CMakeCache.txt"
    if not cache_file.is_file():
        return True
    dist = "OFF" if version == "0~dev" else "ON"
    expected = {
        "CMAKE_HOME_DIRECTORY": str((ROOT / "port").resolve()),
        "CMAKE_GENERATOR": "Ninja",
        "CMAKE_BUILD_TYPE": "Release",
        "XG_VERSION": ver.upper(),
        "XG_ENGINE": "both",
        "XG_ENGINE_PART": "OFF",
        "XG_EXTRAS": "ON",
        "XG_BOTH_RELEASES": "OFF",
        "XG_INSTALL_KIND": "deb",
        "XG_PACKAGE_VERSION": version,
        "XG_DIST": dist,
        "XG_UPDATER": dist,
        "XG_STATE_SCHEMA": "ON",
        "XG_PORTABLE_SLOTS": "ON",
        "XG_PIE": "OFF",
        "XG_SHARED": "OFF",
        "XG_TEST_HOOKS": "ON",
        "XG_GLSLANG": "ON",
        "XG_DAV1D": "ON",
        "XG_LTO": "ON",
        "XG_MARCH": "",
        "XG_HARDEN": "ON",
        "XG_LINK_FROM": "auto",
        "XG_WRITE_LINK_TABLES": "OFF",
    }
    cache = cmake_sets(cache_file)
    return (all(cache.get(name) == value for name, value in expected.items())
            and not cache.get("CMAKE_TOOLCHAIN_FILE")
            and cache.get("XG_UPDATER_TEST", "OFF") == "OFF"
            and cache.get("XG_DIST_BUILD_NAME", "build") == "build")


def settings(build: Path, version: str) -> tuple[dict[str, str], str]:
    cpack = cmake_sets(build / "CPackConfig.cmake")
    arch = cpack.get("CPACK_DEBIAN_PACKAGE_ARCHITECTURE", "")
    deb = f"{PACKAGE}_{version}_{arch}.deb"
    check(cpack.get("CPACK_GENERATOR") == "DEB", f"generator DEB ({cpack.get('CPACK_GENERATOR')!r})")
    check(cpack.get("CPACK_PACKAGE_NAME") == PACKAGE, f"package name {PACKAGE}")
    check(cpack.get("CPACK_DEBIAN_PACKAGE_VERSION") == version, f"version {version!r}")
    if platform.machine() in ("x86_64", "AMD64"):
        check(arch == "amd64", f"architecture amd64 ({arch!r})")
    check(cpack.get("CPACK_DEBIAN_FILE_NAME") == deb, f"file name {deb} ({cpack.get('CPACK_DEBIAN_FILE_NAME')!r})")
    check(cpack.get("CPACK_PACKAGING_INSTALL_PREFIX") == "/usr", "install prefix /usr")
    check(cpack.get("CPACK_DEBIAN_PACKAGE_SHLIBDEPS") == "ON", "Depends from dpkg-shlibdeps")
    check("libvulkan1" in re.split(r"[,\s]+", cpack.get("CPACK_DEBIAN_PACKAGE_DEPENDS", "")),
          "libvulkan1 in the extra Depends (the Vulkan loader, opened at run time)")
    cache = cmake_sets(build / "CMakeCache.txt")
    if cmake_flag_enabled(cache.get("XG_UPDATER", "OFF")):
        check("libcurl4t64" in re.split(r"[,\s|]+", cpack.get("CPACK_DEBIAN_PACKAGE_RECOMMENDS", "")),
              "libcurl4t64 in Recommends (the update check's fetcher, opened at run time)")
    check(cache.get("XG_ENGINE") == "both",
          f"a build of both engines in one executable (XG_ENGINE {cache.get('XG_ENGINE')!r})")
    return cpack, deb


def cmake_flag_enabled(value: str) -> bool:
    """Evaluate a cache value as a variable in a CMake if() condition."""
    if value == "NOTFOUND" or value.endswith("-NOTFOUND"):
        return False
    return not (value.isascii() and value.upper() in {"", "0", "OFF", "NO", "FALSE", "N", "IGNORE"})


def expected_files(build: Path) -> tuple[str, set[str]]:
    r"""The executable's path and the files the package must hold (and nothing else): the one executable of a
    build of both engines, its desktop entry and icon, each part's state schema and the licences.

    A library-only dav1d cache accepts a payload without its licence. When the
    header is also found, that payload fails for the missing licence.

    >>> from contextlib import redirect_stdout
    >>> from unittest.mock import patch
    >>> licence = f"{DOC}/LICENSE-dav1d.txt"
    >>> payload = {EXE, ICON, DESKTOP, *SCHEMAS} | {f"{DOC}/{name}" for name in LICENCES}
    >>> library = "XG_DAV1D:BOOL=ON\nXG_DAV1D_LIBRARY:FILEPATH=/usr/lib/libdav1d.so\n"
    >>> with tempfile.TemporaryDirectory() as tmp:
    ...     build = Path(tmp)
    ...     for header, linked in (("", False),
    ...                            ("XG_DAV1D_INCLUDE:PATH=XG_DAV1D_INCLUDE-NOTFOUND\n", False),
    ...                            ("XG_DAV1D_INCLUDE:PATH=/usr/include\n", True)):
    ...         _ = (build / "CMakeCache.txt").write_text(library + header)
    ...         _, need = expected_files(build)
    ...         checks = Checks()
    ...         with patch.dict(plan_check.__globals__, check=checks), redirect_stdout(io.StringIO()):
    ...             plan_check(payload, need, need, "synthetic payload")
    ...         if linked:
    ...             assert len(checks.failures) == 1 and licence in checks.failures[0]
    ...         else:
    ...             assert not checks.failures

    With both dependencies found, the optional licences follow the switches
    even when disabled switches leave discovery records in the cache.

    >>> discovery = (
    ...     "XG_DAV1D_LIBRARY:FILEPATH=/usr/lib/libdav1d.so\n"
    ...     "XG_DAV1D_INCLUDE:PATH=/usr/include\n"
    ...     "glslang_DIR:PATH=/usr/lib/cmake/glslang\n"
    ... )
    >>> optional = {licence, f"{DOC}/LICENSE-glslang.txt"}
    >>> with tempfile.TemporaryDirectory() as tmp:
    ...     build = Path(tmp)
    ...     cache_file = build / "CMakeCache.txt"
    ...     _ = cache_file.write_text(discovery)
    ...     assert optional <= expected_files(build)[1]
    ...     for spelling in ("ON", "TRUE", "1", "on", "true"):
    ...         switches = f"XG_DAV1D:BOOL={spelling}\nXG_GLSLANG:BOOL={spelling}\n"
    ...         _ = cache_file.write_text(discovery + switches)
    ...         assert optional <= expected_files(build)[1], spelling
    ...     for spelling in ("OFF", "FALSE", "0", "NO"):
    ...         switches = f"XG_DAV1D:BOOL={spelling}\nXG_GLSLANG:BOOL={spelling}\n"
    ...         _ = cache_file.write_text(discovery + switches)
    ...         assert optional.isdisjoint(expected_files(build)[1]), spelling
    """
    cache = cmake_sets(build / "CMakeCache.txt")
    exe = EXE
    need = {exe, ICON, DESKTOP} | {f"{DOC}/{name}" for name in LICENCES}
    if cmake_flag_enabled(cache.get("XG_STATE_SCHEMA", "ON")):
        need.update(SCHEMAS)  # (XG_STATE_SCHEMA: on unless turned off; one schema per engine)
        if (cache.get("XG_INSTALL_KIND", "deb") == "deb"
                and cache.get("XG_ENGINE") == "both" and cmake_flag_enabled(cache.get("XG_BOTH_RELEASES", "OFF"))):
            need.update(JP_SCHEMAS)
    if release_version.valid(cache.get("XG_PACKAGE_VERSION", "")):
        need.add(RELEASE)  # a release's version: what the in-app updater reads (port/cmake/deb.cmake)
    dav1d_linked = cmake_flag_enabled(cache.get("XG_DAV1D", "ON")) and all(
        value and not value.endswith("NOTFOUND")
        for value in (cache.get("XG_DAV1D_LIBRARY"), cache.get("XG_DAV1D_INCLUDE"))
    )
    linked = {"glslang": not cache.get("glslang_DIR", "NOTFOUND").endswith("NOTFOUND")
              and cmake_flag_enabled(cache.get("XG_GLSLANG", "ON")),
              "dav1d": dav1d_linked}
    for name, lib in OPTIONAL_LICENCES.items():
        if linked[lib]:
            need.add(f"{DOC}/{name}")
    return exe, need


def plan_check(files: set[str], need: set[str], allowed: set[str], where: str) -> None:
    """Check that the payload contains all required paths and only allowed paths.

    >>> from contextlib import redirect_stdout
    >>> from unittest.mock import patch
    >>> executable = "usr/bin/example"
    >>> manual = "usr/share/doc/example/README"
    >>> extra = "usr/share/example/extra.txt"
    >>> complete = {executable, manual}

    >>> checks = Checks()
    >>> with patch.dict(plan_check.__globals__, check=checks), redirect_stdout(io.StringIO()):
    ...     plan_check(complete, complete, complete, "synthetic payload")
    >>> checks.failures
    []

    >>> checks = Checks()
    >>> with patch.dict(plan_check.__globals__, check=checks), redirect_stdout(io.StringIO()):
    ...     plan_check(complete - {manual}, complete, complete, "synthetic payload")
    >>> len(checks.failures) == 1 and manual in checks.failures[0]
    True

    >>> checks = Checks()
    >>> with patch.dict(plan_check.__globals__, check=checks), redirect_stdout(io.StringIO()):
    ...     plan_check(complete | {extra}, complete, complete, "synthetic payload")
    >>> len(checks.failures) == 1 and extra in checks.failures[0]
    True
    """
    check(need <= files, f"{where}: the one executable, its desktop entry and icon, the required state schemas and "
                         f"the licences ({sorted(need - files) or 'all there'})")
    check(files <= allowed, f"{where}: nothing else, so no game data and no executable of one engine alone "
                            f"({sorted(files - allowed) or 'nothing else'})")


def verify_schema(folder: Path, exe_rel: str, files: set[str], where: str, stripped: bool) -> None:
    """Verify each part's schema against the one staged or packaged executable."""
    for schema in SCHEMAS + JP_SCHEMAS:
        if schema not in files:
            continue
        argv = [sys.executable, ROOT / "tools/state_schema.py", "--verify", folder / schema, "--image", folder / exe_rel]
        result = run(argv + (["--stripped"] if stripped else []))
        check(result.returncode == 0, f"{where}: {schema} describes {exe_rel}"
              + (" and that has no debug information" if stripped else "")
              + f" ({(result.stdout + result.stderr).strip().splitlines()[-1:] or 'no output'})")


def needed_libraries(exe: Path) -> list[str]:
    result = run(["readelf", "-d", exe], quiet=True)
    if result.returncode != 0:
        check(False, f"readelf -d failed with exit code {result.returncode}")
    return re.findall(r"\(NEEDED\)\s+Shared library: \[(.+?)\]", result.stdout)


def owners(exe: Path, libs: list[str]) -> dict[str, str | None]:
    """Each needed library's package by dpkg's records (None: dpkg does not know it)."""
    result = run(["ldd", exe], quiet=True)
    if result.returncode != 0:
        check(False, f"ldd failed with exit code {result.returncode}")
    paths = dict(re.findall(r"^\s*(\S+) => (/\S+)", result.stdout, re.M))
    return {lib: dpkg_owner(paths[lib]) if lib in paths else None for lib in libs}


def dpkg_owner(path: str) -> str | None:
    """The package dpkg records for a file, under its /lib or /usr/lib name (merged /usr)."""
    if not shutil.which("dpkg"):
        return None
    names = [path, str(Path(path).resolve())]
    names += ["/usr" + n for n in names if n.startswith("/lib")]
    for name in dict.fromkeys(names):
        result = run(["dpkg", "-S", name], quiet=True)
        if result.returncode == 0:
            return result.stdout.split(":")[0].split(",")[0].strip()
    return None


def debian_host() -> bool:
    libc = run(["gcc", "-print-file-name=libc.so.6"], quiet=True).stdout.strip()
    return bool(libc) and dpkg_owner(libc) is not None


def control_files(package: Path) -> dict[str, tuple[int, bytes]] | None:
    """The .deb's control files, mode and contents by name; None when dpkg-deb cannot read them."""
    read = subprocess.run(["dpkg-deb", "--ctrl-tarfile", str(package)], capture_output=True)
    if read.returncode != 0:
        return None
    with tarfile.open(fileobj=io.BytesIO(read.stdout)) as tar:
        return {m.name.removeprefix("./"): (m.mode & 0o7777, tar.extractfile(m).read()) for m in tar if m.isfile()}


def control_fields(info: str) -> dict[str, str]:
    r"""Read top-level control fields from dpkg-deb -I output.

    >>> metadata = (" Package: example\n Version: 1.2.3\n"
    ...             " Architecture: amd64\n Depends: libvulkan1\n")
    >>> control_fields(metadata)
    {'Package': 'example', 'Version': '1.2.3', 'Architecture': 'amd64', 'Depends': 'libvulkan1'}
    >>> control_fields(metadata + " Description: Example package\n  Version: 9.9.9\n")["Version"]
    '1.2.3'
    """
    return dict(re.findall(r"^ ([\w-]+): (.*)$", info, re.M))


def matches_architecture(parsed: str | None, configured: str | None) -> bool:
    r"""Require a nonempty control Architecture that matches CPack.

    >>> cpack = {"CPACK_DEBIAN_PACKAGE_ARCHITECTURE": "amd64"}
    >>> key = "CPACK_DEBIAN_PACKAGE_ARCHITECTURE"
    >>> matches_architecture(control_fields(" Architecture: amd64\n").get("Architecture"), cpack.get(key))
    True
    >>> matches_architecture(control_fields(" Architecture: arm64\n").get("Architecture"), cpack.get(key))
    False
    >>> cpack = {}
    >>> matches_architecture(control_fields(" Package: example\n").get("Architecture"), cpack.get(key))
    False
    >>> cpack[key] = ""
    >>> matches_architecture(control_fields(" Architecture: \n").get("Architecture"), cpack.get(key))
    False
    """
    return bool(parsed) and parsed == configured


def depends_names(field: str) -> list[str]:
    r"""Return unconditional package names from a control Depends field.

    Skip groups with alternatives and strip versions and architecture qualifiers.

    >>> names = depends_names(control_fields(" Depends: libc6 (>= 2.38), libvulkan1, libsdl3-0\n").get("Depends", ""))
    >>> names
    ['libc6', 'libvulkan1', 'libsdl3-0']
    >>> depends_on_vulkan(names), "libc6" in names, "libc6 (>= 2.38)" in names
    (True, True, False)
    >>> names = depends_names(control_fields(" Depends: libvulkan1 (>= 1.3)\n").get("Depends", ""))
    >>> names, depends_on_vulkan(names)
    (['libvulkan1'], True)
    >>> names = depends_names(control_fields(" Package: example\n").get("Depends", ""))
    >>> names, depends_on_vulkan(names)
    ([], False)
    >>> names = depends_names(control_fields(" Depends: libvulkan1-dev, libvulkan10\n").get("Depends", ""))
    >>> names, depends_on_vulkan(names)
    (['libvulkan1-dev', 'libvulkan10'], False)
    """
    return [re.split(r"[:(]", group, maxsplit=1)[0].strip()
            for group in field.split(",") if group.strip() and "|" not in group]


def depends_on_vulkan(names: list[str]) -> bool:
    """Whether the parsed Depends names include libvulkan1 exactly (check_package's Vulkan check)."""
    return "libvulkan1" in names


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--ver", choices=("us", "jp"), default="us")
    dirs = ap.add_mutually_exclusive_group()
    dirs.add_argument("--build", type=Path, help="build directory (default build/pc/deb-<ver>)")
    dirs.add_argument("--shared-development-build", type=Path,
                      help="share the gates' matching 0~dev build, with package outputs in build/pc/deb-<ver>")
    ap.add_argument("--package-version", help="XG_PACKAGE_VERSION (default: the build's, 0~dev when new)")
    ap.add_argument("--settings-only", action="store_true", help="the CPack settings only: no build or package")
    ap.add_argument("--require-deps", action="store_true",
                    help="fail when this host cannot prove Depends (no dpkg records of its libraries)")
    args = ap.parse_args()
    build = (args.build or ROOT / f"build/pc/deb-{args.ver}").resolve()
    if args.shared_development_build and args.package_version not in (None, "0~dev"):
        ap.error("--shared-development-build requires the 0~dev package version")
    with folder_lock(build):
        if args.shared_development_build:
            shared = args.shared_development_build.resolve()
            if shared == build:
                ap.error("--shared-development-build must differ from the package output folder")
            with folder_lock(shared):
                if matches_build_profile(shared, args.ver, "0~dev"):
                    print(f"shared development build: {shared}")
                    return check_package(shared, build, args, "0~dev")
            print(f"different build profile in {shared}; using {build}")
        return check_package(build, build, args, args.package_version)


def check_package(build: Path, output: Path, args: argparse.Namespace, package_version: str | None) -> int:
    r"""Check a configured release and probe invalid versions in a disposable directory.

    >>> from contextlib import redirect_stdout
    >>> from unittest.mock import patch
    >>> args = argparse.Namespace(ver="us", settings_only=True)
    >>> success = subprocess.CompletedProcess([], 0, "", "")
    >>> message = "a version with the tag's v is refused at configure time"
    >>> def fake_configure(folder, ver, version, quiet=False):
    ...     if version == "0~dev":
    ...         assert folder == output
    ...         return success
    ...     assert ver == args.ver and version == "v2026.11.0" and quiet
    ...     assert folder != sibling and folder.is_dir() and not list(folder.iterdir())
    ...     probes.append(folder)
    ...     _ = (folder / "CMakeCache.txt").write_text("probe output")
    ...     return subprocess.CompletedProcess([], returncode, "", diagnostic)
    >>> with tempfile.TemporaryDirectory() as tmp:
    ...     output = Path(tmp) / "build"
    ...     output.mkdir()
    ...     sibling = output.with_name(output.name + "-badversion")
    ...     sibling.mkdir()
    ...     sentinel = sibling / "sentinel"
    ...     _ = sentinel.write_text("keep this build")
    ...     _ = (output / "CMakeCache.txt").write_text("XG_PACKAGE_VERSION:STRING=0~dev")
    ...     for returncode, diagnostic, expected in (
    ...         (1, "is not a Debian version", 0),
    ...         (0, "is not a Debian version", 1),
    ...         (1, "unrelated configure error", 1),
    ...     ):
    ...         probes = []
    ...         checks = Checks()
    ...         with patch.dict(check_package.__globals__, check=checks, configure=fake_configure,
    ...                         run=lambda *args, **kwargs: success, settings=lambda *_: ({}, "")), \
    ...              redirect_stdout(io.StringIO()) as log:
    ...             result = check_package(output, output, args, "0~dev")
    ...         assert result == expected
    ...         assert checks.failures == ([message] if expected else [])
    ...         assert ("FAIL  " if expected else "ok    ") + message in log.getvalue()
    ...         probe, = probes
    ...         assert not probe.exists()
    ...         assert sentinel.read_text() == "keep this build"

    Even complete inspection output is unusable when dpkg-deb fails.

    >>> args = argparse.Namespace(ver="us", settings_only=False, require_deps=True)
    >>> exe_rel = "usr/bin/example"
    >>> deb = "example.deb"
    >>> inspection = {
    ...     "-c": f"-rwxr-xr-x root/root 1 {2000}-01-01 00:00 ./{exe_rel}\n",
    ...     "-I": (f" Package: {PACKAGE}\n Version: 0~dev\n"
    ...            " Architecture: amd64\n Depends: libvulkan1\n"),
    ... }
    >>> def mock_run(argv, **kwargs):
    ...     match argv:
    ...         case [tool, script] if tool == sys.executable and script.name == "pc_sources.py":
    ...             return success
    ...         case ["cmake", "--build", _]:
    ...             return success
    ...         case ["cmake", "--install", _, "--prefix", prefix]:
    ...             exe = prefix.parent / exe_rel
    ...             exe.parent.mkdir(parents=True)
    ...             exe.touch()
    ...             return success
    ...         case ["cpack", "-G", "DEB"]:
    ...             (output / deb).touch()
    ...             return success
    ...         case ["dpkg-deb", option, _] if option in inspection:
    ...             return subprocess.CompletedProcess(argv, int(option == failed), inspection[option], "")
    ...     raise AssertionError(argv)
    >>> with tempfile.TemporaryDirectory() as tmp:
    ...     output = Path(tmp)
    ...     _ = (output / "CMakeCache.txt").write_text("XG_PACKAGE_VERSION:STRING=0~dev")
    ...     archive = io.BytesIO()
    ...     with tarfile.open(fileobj=archive, mode="w"):
    ...         pass
    ...     for failed in (None, "-c", "-I"):
    ...         checks = Checks()
    ...         with patch.dict(check_package.__globals__, check=checks, run=mock_run,
    ...                         configure=lambda folder, ver, version, quiet=False:
    ...                             subprocess.CompletedProcess([], 1, "", "is not a Debian version")
    ...                             if quiet else success,
    ...                         settings=lambda *_: ({"CPACK_DEBIAN_PACKAGE_ARCHITECTURE": "amd64"}, deb),
    ...                         expected_files=lambda _: (exe_rel, {exe_rel}),
    ...                         verify_schema=lambda *args, **kwargs: None,
    ...                         control_files=lambda _: {"postinst": (0o755, POSTINST.read_bytes())},
    ...                         debian_host=lambda: True,
    ...                         needed_libraries=lambda _: ["libvulkan.so.1"],
    ...                         owners=lambda *_: {"libvulkan.so.1": "libvulkan1"}), \
    ...              patch.object(shutil, "which", return_value="dpkg-deb"), \
    ...              patch.object(subprocess, "run", return_value=subprocess.CompletedProcess(
    ...                  [], 0, archive.getvalue(), b"")), \
    ...              redirect_stdout(io.StringIO()) as log:
    ...             result = check_package(output, output, args, "0~dev")
    ...         assert result == int(failed is not None)
    ...         assert checks.failures == ([f"dpkg-deb {failed}"] if failed else [])
    ...         if failed:
    ...             assert f"FAIL  dpkg-deb {failed}" in log.getvalue()
    """
    if run([sys.executable, ROOT / "tools/pc_sources.py"], quiet=False).returncode != 0:
        return check(False, "tools/pc_sources.py") or 1
    if not check(configure(build, args.ver, package_version).returncode == 0, f"Release configure in {build}"):
        return 1
    version = cmake_sets(build / "CMakeCache.txt").get("XG_PACKAGE_VERSION", "")
    if package_version is not None and version != package_version:
        check(False, f"package version mismatch (requested {package_version!r}, configured {version!r})")
        return report(dependencies_proven=None)
    print(f"package version {version!r}")
    cpack, deb = settings(build, version)

    with tempfile.TemporaryDirectory(prefix="deb-version-probe-", dir=output.parent) as bad:
        refused = configure(Path(bad), args.ver, "v2026.11.0", quiet=True)
        check(refused.returncode != 0 and "is not a Debian version" in refused.stdout + refused.stderr,
              "a version with the tag's v is refused at configure time")

    if args.settings_only:
        print("settings only: no build, install plan or package checked")
        return report(dependencies_proven=None)

    if not check(run(["cmake", "--build", build]).returncode == 0, "Release build"):
        return report(dependencies_proven=None)
    exe_rel, need = expected_files(build)
    allowed = need

    stage = output / "deb-stage"
    shutil.rmtree(stage, ignore_errors=True)
    if check(run(["cmake", "--install", build, "--prefix", stage / "usr"]).returncode == 0, "cmake --install"):
        staged = {p.relative_to(stage).as_posix() for p in stage.rglob("*") if not p.is_dir()}
        plan_check(staged, need, allowed, "install plan")
        verify_schema(stage, exe_rel, staged, "install plan", stripped=False)
    shutil.rmtree(stage, ignore_errors=True)

    debian = debian_host()
    cpack_argv = ["cpack", "-G", "DEB"]
    if output != build:
        cpack_argv += ["-B", output]
    if not debian:
        # dpkg-shlibdeps refuses libraries it cannot place; here the GCC runtime
        # lives in a versioned folder outside the linker's search paths.
        gcc_dirs = sorted({str(Path(run(["gcc", f"-print-file-name={lib}"], quiet=True).stdout.strip()).parent)
                           for lib in ("libstdc++.so.6", "libgcc_s.so.1")})
        cpack_argv += ["-D", "CPACK_DEBIAN_PACKAGE_SHLIBDEPS_PRIVATE_DIRS=" + ";".join(gcc_dirs)]
    package = output / deb
    package.unlink(missing_ok=True)
    packed = run(cpack_argv, cwd=build)
    print(packed.stdout[-2000:], packed.stderr[-2000:], sep="\n")
    if not check(packed.returncode == 0 and package.is_file(), f"cpack -G DEB made {deb}"):
        return report(dependencies_proven=None)

    depends: list[str] = []
    if shutil.which("dpkg-deb"):
        listing = run(["dpkg-deb", "-c", package])
        info = run(["dpkg-deb", "-I", package])
        print(listing.stdout, info.stdout, sep="\n")
        listing_ok = check(listing.returncode == 0, "dpkg-deb -c")
        info_ok = check(info.returncode == 0, "dpkg-deb -I")
        if not (listing_ok and info_ok):
            return report(dependencies_proven=None)
        entries = {}
        closed = []
        for line in listing.stdout.splitlines():
            fields = line.split(None, 5)
            if len(fields) == 6 and fields[0].startswith("d"):
                # (a build below a setgid folder, g+s, hands that down: packaging/deb_build.py takes it too)
                if fields[0].replace("s", "x") != "drwxr-xr-x" or fields[1] != "root/root":
                    closed.append(f"{fields[0]} {fields[1]} {fields[5]}")
            elif len(fields) == 6:
                path = fields[5].removeprefix("./")
                if path in entries:
                    check(False, f"dpkg-deb -c: duplicate path {path}")
                    continue
                entries[path] = (fields[0], fields[1])
        plan_check(set(entries), need, allowed, "dpkg-deb -c")
        check(entries.get(exe_rel) == ("-rwxr-xr-x", "root/root"), f"/{exe_rel} rwxr-xr-x root/root")
        check(not closed, f"every folder rwxr-xr-x root/root ({closed or 'none closed'})")
        held = control_files(package)
        if check(held is not None, "dpkg-deb --ctrl-tarfile"):
            check(held.get("postinst") == (0o755, POSTINST.read_bytes()), "postinst is port/cmake/deb's, 0755")
            check(set(held) <= {"control", "md5sums", "postinst"}, f"control files {sorted(held)}")
        tree = subprocess.run(["dpkg-deb", "--fsys-tarfile", str(package)], capture_output=True)
        with tempfile.TemporaryDirectory(prefix="check-deb-package-") as unpacked:
            if check(tree.returncode == 0, "dpkg-deb --fsys-tarfile"):
                with tarfile.open(fileobj=io.BytesIO(tree.stdout)) as tar:
                    tar.extractall(unpacked, filter="data")
                verify_schema(Path(unpacked), exe_rel, set(entries), "the .deb", stripped=True)
        control = control_fields(info.stdout)
        check(control.get("Package") == PACKAGE, f"Package: {control.get('Package')}")
        check(control.get("Version") == version, f"Version: {control.get('Version')}")
        check(matches_architecture(control.get("Architecture"), cpack.get("CPACK_DEBIAN_PACKAGE_ARCHITECTURE")),
              f"Architecture: {control.get('Architecture')}")
        depends = depends_names(control.get("Depends", ""))
        check(depends_on_vulkan(depends), f"Depends: {control.get('Depends')}")
        cache = cmake_sets(build / "CMakeCache.txt")
        if cmake_flag_enabled(cache.get("XG_UPDATER", "OFF")):
            check("libcurl4t64" in re.split(r"[,\s|]+", control.get("Recommends", "")),
                  f"Recommends: {control.get('Recommends')}")
    else:
        print("LIMITATION  no dpkg-deb: the .deb's contents and control fields are not read; "
              "the install plan and the CPack settings above stand in")

    exe = build / Path(exe_rel).name
    libs = needed_libraries(exe)
    if not check(bool(libs), f"the executable's shared libraries (readelf -d): {', '.join(libs)}"):
        return report(dependencies_proven=None)
    if not debian or not depends:
        print("LIMITATION  Depends is NOT proven here: " + ("this host's dpkg has no record of its libraries "
              "(not Debian or Ubuntu), so dpkg-shlibdeps adds nothing for them" if not debian else
              "the control fields were not read") + f"; Depends is {depends or 'unread'}")
        return report(dependencies_proven=False, required=args.require_deps)
    for lib, package in owners(exe, libs).items():
        if check(package is not None, f"dpkg knows {lib}'s package ({package})"):
            check(package in depends, f"{lib}: {package} in Depends")
    return report(dependencies_proven=True)


def report(dependencies_proven: bool | None, required: bool = False) -> int:
    if dependencies_proven is False and required:
        check(False, "--require-deps: Depends proven on this host")
    if check.failures:
        print(f"check_deb_package: {len(check.failures)} check(s) failed")
        return 1
    note = {True: "Depends proven", False: "Depends NOT proven on this host", None: "Depends not checked"}
    print(f"check_deb_package: all checks pass ({note[dependencies_proven]})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
