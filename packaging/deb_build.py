#!/usr/bin/env python3
"""Build the Debian package of a release from a configured CMake build, then its companions.

    python packaging/deb_build.py --build-dir <cmake build> --tag v<YYYY>.<MM>.<N> --out-dir <dir>
    python packaging/deb_build.py ... --shlibdeps-private-dir <dir>   # repeatable, see below
    python packaging/deb_build.py ... --audit-source <source>   # Ubuntu release builder

The build folder must already be configured as the release ships it:

  cmake -S port -B <build> -G Ninja -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=US \\
      -DXG_ENGINE=both -DXG_EXTRAS=ON -DXG_PACKAGE_VERSION=<the tag without its v>

or the same with -DXG_BOTH_RELEASES=ON, the four-part build: its one
executable holds both engines of both releases, US and Japanese. The build's
CMakeCache.txt says which of the two it is (XG_BOTH_RELEASES, on or off as
CMake's if(<variable>) reads it; absent is off), and the package's state
schemas and the payload audit's heading must be that kind's.

Its CMakeCache.txt must say Release, US, XG_ENGINE both (the one executable
that holds both engines: a build of one engine, original or enhanced, is not a
release's package), XG_EXTRAS ON, XG_STATE_SCHEMA ON and the tag's version,
and its CPackConfig.cmake the DEB generator, the package xenogears-pc of that
version, amd64, the file name xenogears-pc_<version>_amd64.deb, the /usr
prefix, Depends from dpkg-shlibdeps and libvulkan1. Anything else is refused
before any command runs, as is an --out-dir that already holds one of the
three names below. The tag is checked by packaging/deb_assets.py's rule
(vYYYY.MM.N through v2026.11.40, or vYYYY.MM.DD.R from v2026.12.01.0).

The steps, each named in the failure message when it fails:

  tools      cmake, cpack, dpkg-deb and dpkg on PATH
  build      cmake --build <build> --config Release
  cpack      cpack -G DEB -C Release --config <build>/CPackConfig.cmake, its
             output in a temporary folder (never the build folder, so a
             package an earlier run left there is never taken)
  package    that folder's xenogears-pc_<version>_amd64.deb, by its exact
             name; dpkg-deb reads its Package, Version and Architecture, its
             folders must be mode 0755 and owned by root (cmake and cpack
             run with umask 022, whatever the caller's: a folder made with
             077 would be closed to every player), and
             its files must be exactly the one executable (/usr/bin/xenogears;
             mode 0755, owned by root), its desktop entry
             (/usr/share/applications/xenogears.desktop) and icon, the
             licences in /usr/share/doc/xenogears-pc (COPYING,
             LICENSE-Jukebox-font.txt, LICENSE-imgui.txt, LICENSE-libchdr.txt,
             LICENSE-rcheevos.txt, LICENSE-glslang.txt when glslang is linked,
             and LICENSE-dav1d.txt when dav1d is enabled and both its header
             and library are found),
             /usr/share/xenogears-pc/release.txt, exactly "version=<version>"
             and "kind=deb" (what the in-app updater reads), and the
             executable's state schemas, each in its packed form ("XGSCHEMA"):
             /usr/share/xenogears-pc/xenogears.xgschema and
             xenogears-enhanced.xgschema, one per engine, and of a four-part
             build also xenogears-jp.xgschema and
             xenogears-enhanced-jp.xgschema there, the Japanese release's
             (refused in the package of a build of one release). Nothing
             else: no /usr/bin/xenogears-enhanced and no desktop entry for one
  payload    with --audit-source, check the executable bytes taken from the .deb
             against the extracted retail modules (of a four-part build, both
             releases') with tools/payloadcheck.py --dist, once: its heading
             must say "US, both engines", or of a four-part build "US and JP,
             both engines of both releases". Then check each of the two or
             four state schemas against those executable bytes
             with tools/state_schema.py --verify --stripped (read from that
             image, no path of the build machine, the executable stripped),
             before making any release assets
  companions python -I packaging/deb_assets.py --deb <it> --tag <tag>
             --build-dir <build> --require-deps, into the temporary folder: it
             must write exactly <deb>.sha256 (the package's hash) and
             <deb>.cdx.json
  stage      the three files moved into --out-dir (created if missing), the
             .deb last

Exit status 0 only when every step passed; then --out-dir holds the .deb, its
.sha256 and its .cdx.json beside whatever it held before. On a failure the
exit status is 1, the step is named, and --out-dir is as it was (a staging
step that fails takes back what it moved). The temporary folder is the only
thing removed; the build folder and --out-dir are never deleted.

--shlibdeps-private-dir passes CPACK_DEBIAN_PACKAGE_SHLIBDEPS_PRIVATE_DIRS to
cpack, for a host whose dpkg-shlibdeps cannot place a library (a non-Debian
host's GCC runtime). It changes nothing that is checked.

Limits: Depends is what dpkg-shlibdeps on this host put there. --require-deps
checks that it declares libsdl3-0 and libc6 with minimum versions and
libvulkan1 (so a package built where dpkg knows none of the libraries, with
Depends libvulkan1 alone, is refused, never repaired); it does not prove the
constraints complete, the libraries ABI-compatible, or that the package
installs or starts anywhere. Only a run in the oldest target distribution
(an Ubuntu 26.04 container) gives the release's Depends: a run elsewhere
proves nothing about Ubuntu or Debian. Nothing is installed, launched,
downloaded or uploaded, no container is managed and no privilege is asked
for. Standard library only; needs deb_assets.py beside this file.
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import io
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path
from typing import NamedTuple

HERE = Path(__file__).resolve().parent
ASSETS = HERE / "deb_assets.py"
DOC = "usr/share/doc/xenogears-pc"
ICON = "usr/share/icons/hicolor/scalable/apps/xenogears.svg"
EXE = "usr/bin/xenogears"  # the one executable, which holds both engines (port/CMakeLists.txt XG_ENGINE=both)
DESKTOP = "usr/share/applications/xenogears.desktop"
LICENCES = ("COPYING", "LICENSE-Jukebox-font.txt", "LICENSE-imgui.txt", "LICENSE-libchdr.txt", "LICENSE-rcheevos.txt")
RELEASE = "usr/share/xenogears-pc/release.txt"  # port/cmake/deb.cmake: what the in-app updater reads
# port/cmake/deb.cmake: the US release's two state schemas, the Original engine's and the Enhanced engine's, and
# the Japanese release's two, which a four-part build (XG_BOTH_RELEASES) installs as well
SCHEMAS = ("usr/share/xenogears-pc/xenogears.xgschema", "usr/share/xenogears-pc/xenogears-enhanced.xgschema")
JP_SCHEMAS = ("usr/share/xenogears-pc/xenogears-jp.xgschema", "usr/share/xenogears-pc/xenogears-enhanced-jp.xgschema")
ENGINE = "both"  # the release's XG_ENGINE
# An executable of the Enhanced engine alone and a desktop entry for one: never in a release's package.
ENGINE_ALONE = ("usr/bin/xenogears-enhanced", "usr/share/applications/xenogears-enhanced.desktop")


class Holds(NamedTuple):
    """What a build's one executable holds, and so what its package and its payload audit must show."""
    releases: str  # tools/payloadcheck.py heads its audit "(<releases>, <engines>)"
    engines: str
    schemas: tuple[str, ...]  # its state schemas in the package, one per engine of each release
    schemas_text: str  # the same in a message


ONE_RELEASE = Holds("US", "both engines", SCHEMAS, "the two engines' state schemas")
FOUR_PART = Holds("US and JP", "both engines of both releases", SCHEMAS + JP_SCHEMAS,
                  "the four state schemas (one per engine of each release)")


def release_text(version: str) -> bytes:
    """The .deb's release.txt (port/src/system/release.h)."""
    return f"version={version}\nkind=deb\n".encode()
CACHE_WANT = {"CMAKE_BUILD_TYPE": "Release", "XG_VERSION": "US", "XG_ENGINE": ENGINE, "XG_EXTRAS": "ON",
              "XG_STATE_SCHEMA": "ON"}
TOOLS = ("cmake", "cpack", "dpkg-deb", "dpkg")


class StepError(Exception):
    def __init__(self, step: str, message: str):
        super().__init__(message)
        self.step = step


def load_assets():
    """packaging/deb_assets.py, for its tag rule and names (loaded by path: python -I adds no folder)."""
    if not ASSETS.is_file():
        raise StepError("inputs", f"{ASSETS.name} is not beside {Path(__file__).name}")
    spec = importlib.util.spec_from_file_location("deb_assets", ASSETS)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def cmake_sets(path: Path) -> dict[str, str]:
    """NAME:TYPE=value lines of CMakeCache.txt, or set(NAME "value") lines of CPackConfig.cmake."""
    text = path.read_text(errors="replace")
    if path.name == "CMakeCache.txt":
        return {m[1]: m[2] for m in re.finditer(r"^([\w-]+):\w+=(.*)$", text, re.M)}
    return {m[1]: m[2] for m in re.finditer(r'^set\((\w+)\s+"(.*)"\)$', text, re.M)}


def check_build(build: Path, version: str, package: str, arch: str) -> tuple[dict[str, str], str]:
    """The release contract of a configured build: its cache and CPack settings (the file name back)."""
    for name in ("CMakeCache.txt", "CPackConfig.cmake"):
        if not (build / name).is_file():
            raise StepError("inputs", f"--build-dir {build}: no {name} (configure it first)")
    cache = cmake_sets(build / "CMakeCache.txt")
    want = dict(CACHE_WANT, XG_PACKAGE_VERSION=version)
    notes = {"XG_ENGINE": " (a release's package holds the one executable with both engines, not a build of one "
                          f"engine: configure with -DXG_ENGINE={ENGINE})"}
    wrong = [f"{key} is {cache.get(key)!r}, not {value!r}{notes.get(key, '')}" for key, value in want.items()
             if cache.get(key) != value]
    deb = f"{package}_{version}_{arch}.deb"
    cpack = cmake_sets(build / "CPackConfig.cmake")
    for key, value in (("CPACK_GENERATOR", "DEB"), ("CPACK_PACKAGE_NAME", package),
                       ("CPACK_DEBIAN_PACKAGE_VERSION", version), ("CPACK_DEBIAN_PACKAGE_ARCHITECTURE", arch),
                       ("CPACK_DEBIAN_FILE_NAME", deb), ("CPACK_PACKAGING_INSTALL_PREFIX", "/usr"),
                       ("CPACK_DEBIAN_PACKAGE_SHLIBDEPS", "ON")):
        if cpack.get(key) != value:
            wrong.append(f"{key} is {cpack.get(key)!r}, not {value!r}")
    if "libvulkan1" not in re.split(r"[,\s]+", cpack.get("CPACK_DEBIAN_PACKAGE_DEPENDS", "")):
        wrong.append(f"CPACK_DEBIAN_PACKAGE_DEPENDS {cpack.get('CPACK_DEBIAN_PACKAGE_DEPENDS')!r} lacks libvulkan1")
    if wrong:
        raise StepError("inputs", f"--build-dir {build} is not the release's configuration: " + "; ".join(wrong))
    return cache, deb


def cmake_bool(value: str) -> bool:
    """Test a defined cache value as CMake does in if(OPTION)."""
    return (value.upper() not in {"", "0", "OFF", "NO", "FALSE", "N", "IGNORE"}
            and value != "NOTFOUND" and not value.endswith("-NOTFOUND"))


def executable_holds(cache: dict[str, str]) -> Holds:
    """One release or four parts, by the cache of a build check_build() passed (the US build of both engines)."""
    return FOUR_PART if cmake_bool(cache.get("XG_BOTH_RELEASES", "OFF")) else ONE_RELEASE


def expected_files(cache: dict[str, str], schemas: tuple[str, ...]) -> set[str]:
    """Every file the package must hold (port/cmake/deb.cmake's install rules for a build of both engines): the one
    executable, its desktop entry and icon, the release file, its state schemas (as given) and the licences."""
    need = {EXE, ICON, DESKTOP, RELEASE, *schemas} | {f"{DOC}/{name}" for name in LICENCES}
    if cmake_bool(cache.get("XG_GLSLANG", "ON")) and not cache.get("glslang_DIR", "NOTFOUND").endswith("NOTFOUND"):
        need.add(f"{DOC}/LICENSE-glslang.txt")
    if cmake_bool(cache.get("XG_DAV1D", "ON")) and all(
        value and not value.endswith("NOTFOUND")
        for value in (cache.get("XG_DAV1D_LIBRARY"), cache.get("XG_DAV1D_INCLUDE"))
    ):
        need.add(f"{DOC}/LICENSE-dav1d.txt")
    return need


def run(step: str, argv: list, cwd: Path | None = None, name: str | None = None) -> None:
    """One step's command, with umask 022: the package's folders are made with it (mkdir), and nobody but root
    could read those made with 077."""
    name = name or Path(str(argv[0])).name
    print("$", " ".join(str(a) for a in argv), flush=True)
    try:
        result = subprocess.run([str(a) for a in argv], cwd=cwd, capture_output=True, text=True, umask=0o022)
    except OSError as error:
        raise StepError(step, f"{name} could not run ({error})") from error
    if result.returncode != 0:
        tails = (result.stdout[-3000:].strip(), result.stderr[-3000:].strip())
        tail = "\n".join(part for part in tails if part)
        raise StepError(step, f"{name} exit status {result.returncode}" + (f":\n{tail}" if tail else ""))


def dpkg_deb(dpkg_deb_tool: str, *args) -> bytes:
    result = subprocess.run([dpkg_deb_tool, *[str(a) for a in args]], capture_output=True)
    if result.returncode != 0:
        raise StepError("package", f"dpkg-deb {args[0]} failed: " + " ".join(result.stderr.decode(errors="replace").split()))
    return result.stdout


def unexpected(path: str) -> str:
    """A file the package must not hold, and why where that is known."""
    if path in ENGINE_ALONE:
        return (f"unexpected {path} (of an executable of the Enhanced engine alone: the package holds one "
                f"executable, {EXE}, with both engines in it)")
    if path in JP_SCHEMAS:  # (expected of a four-part build, so this is a build of one release)
        return (f"unexpected {path} (of the Japanese release: this build's executable holds the US release alone, "
                "its XG_BOTH_RELEASES is not on)")
    return f"unexpected {path}"


def check_package(tool: str, deb: Path, package: str, version: str, arch: str,
                  need: set[str], holds: Holds) -> tuple[bytes, dict[str, bytes]]:
    """The package's fields and files; the executable's bytes and each state schema's, by its path."""
    fields = {}
    for line in dpkg_deb(tool, "-f", deb).decode(errors="replace").splitlines():
        if ":" in line and line[:1] not in (" ", "\t"):
            name, value = line.split(":", 1)
            fields[name] = value.strip()
    for field, want in (("Package", package), ("Version", version), ("Architecture", arch)):
        if fields.get(field) != want:
            raise StepError("package", f"{deb.name}: {field} is {fields.get(field)!r}, not {want!r}")
    members = {}
    folders = []
    payload = release = b""
    schemas: dict[str, bytes] = {}
    try:
        with tarfile.open(fileobj=io.BytesIO(dpkg_deb(tool, "--fsys-tarfile", deb)), mode="r:") as tar:
            for member in tar:
                if member.isdir():
                    # (g+s, which a build below a setgid folder hands down, closes a folder to nobody)
                    if member.mode & 0o5777 != 0o755 or member.uid != 0 or member.gid != 0:
                        folders.append(f"folder /{member.name.removeprefix('.').strip('/')} is mode "
                                       f"{member.mode & 0o7777:04o} owner {member.uid}:{member.gid}, not 0755 root")
                else:
                    path = member.name.removeprefix("./")
                    if path in members:
                        raise StepError("package", f"{deb.name} repeats the archive member {path}")
                    members[path] = member
                    if path == EXE and member.isfile():
                        payload = tar.extractfile(member).read()
                    if path == RELEASE and member.isfile():
                        release = tar.extractfile(member).read()
                    if path in holds.schemas and member.isfile():
                        schemas[path] = tar.extractfile(member).read()
    except tarfile.TarError as error:
        raise StepError("package", f"{deb.name}: its file archive cannot be read ({error})") from error
    problems = [f"missing {path}" for path in sorted(need - set(members))]
    problems += [unexpected(path) for path in sorted(set(members) - need)]
    problems += [f"{path} is not a regular file" for path in sorted(need & set(members)) if not members[path].isfile()]
    binary = members.get(EXE)
    if binary is not None and binary.isfile() and (binary.mode & 0o7777 != 0o755 or binary.uid != 0 or binary.gid != 0):
        problems.append(f"{EXE} is mode {binary.mode & 0o7777:04o} owner {binary.uid}:{binary.gid}, not 0755 root")
    if RELEASE in members and members[RELEASE].isfile() and release != release_text(version):
        problems.append(f"{RELEASE} is {release[:80]!r}, not {release_text(version)!r}")
    for path in holds.schemas:
        if path in schemas and schemas[path][:8] != b"XGSCHEMA":
            problems.append(f"{path} is not a state schema in its packed form (XGSCHEMA)")
    if folders:
        raise StepError("package", f"{deb.name}: a player could not read what it installs: " + "; ".join(folders))
    if problems:
        raise StepError("package", f"{deb.name} does not hold the one executable ({holds.engines} in it), its desktop "
                        f"entry and icon, the licences, the release file and {holds.schemas_text} alone: "
                        + "; ".join(problems))
    return payload, schemas


def audit_executable(source: Path, work: Path, build: Path, payload: bytes, holds: Holds) -> None:
    """The packaged executable through the source tree's payload audit, once: build is the build of both engines,
    whose objects (its own and those of the other parts' builds inside it: enhanced/, and of a four-part build
    jp/ and jp-enhanced/) the auditor reads. It is the US build of either kind, so --ver is us."""
    auditor = source / "tools" / "payloadcheck.py"
    if not auditor.is_file():
        raise StepError("payload", "the source tree lacks tools/payloadcheck.py")
    if not payload.startswith(b"\x7fELF\x02\x01"):
        raise StepError("payload", "the packaged executable must be a little-endian ELF64 image")
    candidate = work / Path(EXE).name
    candidate.write_bytes(payload)
    candidate.chmod(0o500)
    try:
        checked = subprocess.run([sys.executable, "-E", "-s", "-B", str(auditor), "--dist", "--ver", "us",
                                  "--build", str(build), "--exe", str(candidate)],
                                 capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=3600)
    except OSError as error:
        raise StepError("payload", "could not start tools/payloadcheck.py") from error
    except subprocess.TimeoutExpired as error:
        raise StepError("payload", "payloadcheck --dist timed out") from error
    if candidate.read_bytes() != payload:
        raise StepError("payload", "the extracted executable changed during its audit")
    lines = checked.stdout.splitlines()
    # (the auditor's heading says what it audited the executable as: both engines, of one release or of both)
    heading = f"retail module data in {candidate} ({holds.releases}, {holds.engines}): "
    if checked.returncode or len(lines) != 2 or not lines[0].startswith(heading) or not lines[1].startswith("payload ok:"):
        summary = next((line for line in reversed(lines) if line.startswith("payload FAIL:")), "")
        detail = f" ({summary})" if summary else ""
        if not checked.returncode and len(lines) == 2 and lines[1].startswith("payload ok:"):
            detail = (f" (its heading is not that of this executable, {holds.releases}, audited with "
                      f"{holds.engines})")
        raise StepError("payload", f"packaged {Path(EXE).name} did not pass payloadcheck --dist (exit "
                                  f"{checked.returncode}){detail}")
    print(f"{Path(EXE).name} in the .deb: {lines[1]}", flush=True)


def check_schema(source: Path, work: Path, path: str, payload: bytes, schema: bytes) -> None:
    """One packaged state schema (its path in the package) against the packaged executable:
    tools/state_schema.py --verify --stripped, on copies of its own."""
    tool = source / "tools" / "state_schema.py"
    if not tool.is_file():
        raise StepError("payload", "the source tree lacks tools/state_schema.py")
    folder = work / f"schema-{Path(path).stem}"
    folder.mkdir()
    image, packed = folder / Path(EXE).name, folder / Path(path).name
    image.write_bytes(payload)
    packed.write_bytes(schema)
    try:
        checked = subprocess.run([sys.executable, "-E", "-s", "-B", str(tool), "--verify", str(packed), "--image",
                                  str(image), "--stripped"], capture_output=True, text=True, stdin=subprocess.DEVNULL,
                                 timeout=600)
    except OSError as error:
        raise StepError("payload", "could not start tools/state_schema.py") from error
    except subprocess.TimeoutExpired as error:
        raise StepError("payload", "state_schema.py --verify timed out") from error
    said = (checked.stdout + checked.stderr).replace(str(folder) + "/", "").strip()
    if checked.returncode or image.read_bytes() != payload or packed.read_bytes() != schema:
        raise StepError("payload", f"the packaged state schema {packed.name} did not pass state_schema.py --verify "
                                   f"--stripped (exit {checked.returncode}): {said[-600:]}")
    print(f"{packed.name} in the .deb: {said.splitlines()[-1] if said else 'verified'}", flush=True)


def companions(work: Path, deb: Path, tag: str, build: Path) -> list[Path]:
    out = work / "assets"
    run("companions", [sys.executable, "-I", ASSETS, "--deb", deb, "--tag", tag, "--build-dir", build,
                       "--out-dir", out, "--require-deps"], name=ASSETS.name)
    names = sorted(p.name for p in out.iterdir()) if out.is_dir() else []
    sidecar, bom = out / f"{deb.name}.sha256", out / f"{deb.name}.cdx.json"
    if names != sorted([sidecar.name, bom.name]):
        raise StepError("companions", f"deb_assets.py wrote {names}, not {[sidecar.name, bom.name]}")
    digest = hashlib.sha256(deb.read_bytes()).hexdigest()
    if sidecar.read_text() != f"{digest}  {deb.name}\n":
        raise StepError("companions", f"{sidecar.name} does not hold {deb.name}'s SHA-256")
    return [sidecar, bom]


def stage(files: list[Path], out_dir: Path) -> None:
    """Publish the set into out_dir, the .deb last; roll back published entries on error."""
    created = False
    published: list[Path] = []
    try:
        try:
            out_dir.mkdir(parents=True)
            created = True
        except FileExistsError:
            if not out_dir.is_dir():
                raise
        holding = Path(tempfile.mkdtemp(prefix=".deb_build-", dir=out_dir))
        try:
            for path in files:  # the holding directory shares the output file system
                shutil.copy2(path, holding / path.name)
            for path in files:
                target = out_dir / path.name
                try:
                    os.link(holding / path.name, target)
                except FileExistsError as error:
                    raise StepError("stage", f"{target} already exists") from error
                published.append(target)
        finally:
            shutil.rmtree(holding, ignore_errors=True)
    except (OSError, StepError) as error:
        for target in published:
            target.unlink(missing_ok=True)
        if created and out_dir.is_dir() and not any(out_dir.iterdir()):
            out_dir.rmdir()
        raise error if isinstance(error, StepError) else StepError("stage", f"{out_dir}: {error}") from error


def build_package(build: Path, tag: str, out_dir: Path, private_dirs: list[Path],
                  audit_source: Path | None = None) -> list[Path]:
    assets = load_assets()
    try:
        version = assets.version_from_tag(tag)
    except assets.AssetError as error:
        raise StepError("inputs", str(error)) from error
    if not build.is_dir():
        raise StepError("inputs", f"--build-dir {build}: no such folder")
    cache, name = check_build(build, version, assets.PACKAGE, assets.ARCH)
    names = [name, f"{name}.sha256", f"{name}.cdx.json"]
    if out_dir.exists() and not out_dir.is_dir():
        raise StepError("inputs", f"--out-dir {out_dir} is not a folder")
    taken = [n for n in names if (out_dir / n).exists() or (out_dir / n).is_symlink()]
    if taken:
        raise StepError("inputs", f"--out-dir {out_dir} already holds {', '.join(taken)} (remove it or choose another)")
    tools = {tool: shutil.which(tool) for tool in TOOLS}
    if missing := [tool for tool, path in tools.items() if path is None]:
        raise StepError("tools", f"not on PATH: {', '.join(missing)}")
    holds = executable_holds(cache)
    need = expected_files(cache, holds.schemas)

    with tempfile.TemporaryDirectory(prefix="deb_build-") as tmp:
        work = Path(tmp)
        run("build", [tools["cmake"], "--build", build, "--config", "Release"])
        cpack_argv = [tools["cpack"], "-G", "DEB", "-C", "Release", "--config", build / "CPackConfig.cmake",
                      "-B", work / "cpack"]
        if private_dirs:
            cpack_argv += ["-D", "CPACK_DEBIAN_PACKAGE_SHLIBDEPS_PRIVATE_DIRS=" + ";".join(str(d) for d in private_dirs)]
        run("cpack", cpack_argv, cwd=build)
        deb = work / "cpack" / name
        if not deb.is_file() or deb.is_symlink():
            made = sorted(p.name for p in (work / "cpack").glob("*.deb")) if (work / "cpack").is_dir() else []
            raise StepError("cpack", f"cpack did not make {name} (it made {made or 'no package'})")
        payload, schemas = check_package(tools["dpkg-deb"], deb, assets.PACKAGE, version, assets.ARCH, need, holds)
        if audit_source is not None:
            audit_executable(audit_source, work, build, payload, holds)
            for path in holds.schemas:  # one run per schema, two or four, each against the one executable
                check_schema(audit_source, work, path, payload, schemas[path])
        files = companions(work, deb, tag, build) + [deb]
        stage(files, out_dir)
    return [out_dir / path.name for path in files]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--build-dir", type=Path, required=True,
                    help="the configured Release build of both engines, -DXG_ENGINE=both, of the US release or, with "
                         "-DXG_BOTH_RELEASES=ON, of both releases (CMakeCache.txt)")
    ap.add_argument("--tag", required=True, help="the release tag, vYYYY.MM.N or vYYYY.MM.DD.R")
    ap.add_argument("--out-dir", type=Path, required=True, help="where the .deb and its companions go")
    ap.add_argument("--audit-source", type=Path,
                    help="audit the packaged executable using this source tree's auditor and retail modules")
    ap.add_argument("--shlibdeps-private-dir", type=Path, action="append", default=[],
                    help="a folder dpkg-shlibdeps may search for the executable's libraries (repeatable)")
    args = ap.parse_args()
    try:
        staged = build_package(args.build_dir.resolve(), args.tag, args.out_dir.resolve(),
                               args.shlibdeps_private_dir, args.audit_source.resolve() if args.audit_source else None)
    except StepError as error:
        print(f"deb_build: FAILED at step {error.step}: {error}", file=sys.stderr)
        print("deb_build: nothing staged; this is not a release package set", file=sys.stderr)
        return 1
    for path in staged:
        print(path)
    print("deb_build: staged the package and its two companions (Depends as this host's dpkg-shlibdeps gave it; "
          "nothing installed or started)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
